/*
 * ESP32-C3 | DHT22 + Web Server + NTP + LED + Admin Panel
 *
 * Пины по умолчанию:
 *   GPIO5  — DHT22 data
 *   GPIO12 — LED WiFi (горит при подключении)
 *   GPIO13 — LED TX  (моргает при HTTP-запросе)
 *
 * HTTP API (включается в кабинете, по умолчанию выключен):
 *   GET /api/sensor              — {"label":"..","temperature":..,"humidity":..,"uptime":..}
 *   GET /api/sensor/temperature  — только температура (text/plain)
 *   GET /api/sensor/humidity     — только влажность   (text/plain)
 *   GET /api/sensor/uptime       — только аптайм, сек (text/plain)
 *   Пароль (необязателен): заголовок X-API-Key или Authorization: Bearer, либо ?key=
 *
 * Устройства (реле на GPIO) с триггерами по температуре, влажности и времени;
 * время их включения рисуется отрезками на графике главной страницы.
 *
 * Зависимости (Library Manager):
 *   - ESPAsyncWebServer   by me-no-dev
 *   - AsyncTCP            by me-no-dev
 *   Preferences, WiFiClientSecure, HTTPClient — встроены в ESP32 Arduino core 3.x
 *   Библиотека DHT не нужна: датчик читается напрямую.
 *   Схема разделов: «Huge APP» (прошивка не помещается в стандартные 1.3 МБ).
 */

#include <WiFi.h>
#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <driver/gpio.h>
#include <esp_timer.h>
#include <Preferences.h>
#include <ESPmDNS.h>
#include <time.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "secrets.h"
#include "notify.h"
#include "triggers.h"

// ── Типы данных: должны стоять выше любой функции/макроса-функции, иначе автопрототипы Arduino их не увидят ──
#define MAX_DEVICES     16
#define DEV_NAME_LEN    32

// Хранится в NVS как есть (ключ "devN"). Размер и порядок полей менять нельзя —
// иначе устройства, сохранённые прежней прошивкой, перестанут читаться.
struct Device {
  char     name[DEV_NAME_LEN];
  uint8_t  pin;
  bool     state;   // true = Вкл
  bool     used;    // true = слот занят
};

// Расширение устройства (ключ "exN"): цвет на графике и триггеры. Лежит отдельно от Device,
// чтобы устройства без этой записи читались и получали цвет по умолчанию и пустой список триггеров.
#define DEV_EXT_VER 1
#define DEVF_ACTIVE_LOW 0x01   // устройство включается НИЗКИМ уровнем на GPIO (PNP, P-MOSFET, реле-модули с инверсной логикой)
struct DeviceExt {
  uint8_t ver;
  uint8_t color[3];            // R, G, B линии устройства на графике
  uint8_t nTrig;
  uint8_t flags;               // DEVF_*; раньше был байтом-заполнителем (всегда 0) — у ранее сохранённых устройств это «включение высоким уровнем»
  Trigger trig[MAX_TRIGGERS];
};

// Типы вынесены выше первой функции: автогенерируемые прототипы Arduino вставляются перед ней
struct DevChange { Device snap; uint8_t idx; const char* why; };
struct BfEntry { uint32_t ip; uint32_t lastFail; uint32_t lockUntil; uint8_t fails; };


// TLS-рукопожатие уведомлений выполняется в loop() — стандартных 8 КБ стека может не хватить
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

// ════════════════════════════════════════════════════════
//  ▸ НАСТРОЙКИ — измените под свою сеть
// ════════════════════════════════════════════════════════
static char adminPassword[33]   = "admin123";   // пароль личного кабинета
const long  GMT_OFFSET_SEC      = 3 * 3600;     // UTC+3 (Москва)
const int   DAYLIGHT_OFFSET_SEC = 0;

static float tempOffset = 0.0f;

// Настройки батареи и индикации
static float batMax   = 4.2f;
static float batMin   = 3.0f;
static float batR1    = 230000.0f;   // верхний резистор делителя (Ом)
static float batR2    = 1033000.0f;  // нижний резистор делителя (Ом)
static float batCalib = 1.0f;        // калибровочный коэффициент (для компенсации нелинейности ADC)
static bool ledWifiEn = true;
static bool ledTxEn = true;

static char siteLabel[32] = "ESP32-C3 Monitor";  // подпись слева сверху на главной странице
static char hostName[32] = "webserver";           // сетевое имя (mDNS): http://<hostName>.local
static volatile bool mdnsRestartReq = false;      // запрос на перезапуск mDNS (ставит веб-обработчик)
static bool mdnsRunning = false;
static unsigned long lastMdnsTry = 0;            // время последней неудачной попытки запуска mDNS

// Внешний API (GET /api/sensor): выключен по умолчанию, пароль необязателен (пусто — без пароля)
static bool apiEnabled        = false;
static char apiPassword[33]   = "";

static char wifiSSID[65]     = "";
static char wifiPassword[65] = "";

// Настройки IP-адреса: DHCP (по умолчанию) или статический
static bool staticIpEnabled   = false;
static char staticIp[16]      = "";              // напр. 192.168.1.50
static char staticGateway[16] = "";               // напр. 192.168.1.1
static char staticSubnet[16]  = "255.255.255.0";
static char staticDns1[16]    = "";
static char staticDns2[16]    = "";

// Переменные подключения WiFi
static int wifiAttemptCount = 0;
static unsigned long lastWifiAttemptTime = 0;
static int wifiReconnectCount = 0;
static bool lastDhtReadFailed = false;
static bool wasConnected = false;

// ── Хардовый реинит WiFi-стека ──────────────────────────
// Если соединение не восстанавливается дольше WIFI_HARD_REINIT_MS,
// выполняется WiFi.disconnect(true) + WiFi.begin() — полный сброс стека.
#define WIFI_HARD_REINIT_MS  (5UL * 60 * 1000)   // 5 минут без связи
#define WIFI_HARD_REINIT_INTERVAL_MS (2UL * 60 * 1000) // не чаще раза в 2 мин

static unsigned long wifiDisconnectedSince  = 0;   // millis() момента потери связи
static unsigned long lastHardReinitTime     = 0;   // millis() последнего хард-реинита
static int           hardReinitCount        = 0;   // статистика
// ────────────────────────────────────────────────────────

// Переменные актуальности данных DHT и очереди ошибок
static unsigned long lastDhtSuccessTime = 0;
static bool dhtSuccessValid = false;

#define MAX_QUEUED_ERRORS 16
#define ERROR_MSG_LEN     128
static char errorQueue[MAX_QUEUED_ERRORS][ERROR_MSG_LEN];
static int errorQueueCount = 0;

// Состояние настройки через Serial
enum SerialState {
  STATE_IDLE,
  STATE_WIFI_SSID,
  STATE_WIFI_PASS,
  STATE_ADMIN_PASS
};
static SerialState serialState = STATE_IDLE;
static char newSsid[65]          = "";
static char newPass[65]          = "";
static unsigned long lastSerialTime = 0;
static char serialInputBuffer[129] = "";

// ════════════════════════════════════════════════════════
//  ▸ ПИНЫ
// ════════════════════════════════════════════════════════
#define DHT_PIN     5
#define LED_WIFI    12
#define LED_TX      13
#define BATTERY_PIN 2
#define DHT_TYPE    DHT22

// ════════════════════════════════════════════════════════
//  ▸ ПАРАМЕТРЫ ИСТОРИИ
//    Количество точек и период между ними задаются в кабинете
//    (хранятся в NVS). Здесь — лимиты и значения по умолчанию.
// ════════════════════════════════════════════════════════
#define HISTORY_MAX_POINTS  1400                // размер кольцевого буфера = максимум точек на графике
#define HISTORY_MIN_POINTS  10
#define HISTORY_DEF_POINTS  144                 // 24 ч при периоде 10 мин
#define HIST_PERIOD_MIN_S   10UL                // минимальное время между точками, сек
#define HIST_PERIOD_MAX_S   86400UL             // максимальное (сутки)
#define HIST_PERIOD_DEF_S   600UL               // 10 мин
#define DHT_READ_MS         (50UL * 1000)       // максимальный интервал опроса DHT (раз в 50 сек)

static uint16_t          histPoints    = HISTORY_DEF_POINTS;   // сколько точек показывать (меняется под dataMutex)
static volatile uint32_t histPeriodSec = HIST_PERIOD_DEF_S;    // время между точками, сек
static volatile bool     histResetReq  = false;                // период изменён — loop() очистит историю

// ════════════════════════════════════════════════════════
//  ▸ УСТРОЙСТВА (хранятся в NVS через Preferences)
// ════════════════════════════════════════════════════════
// Интервал опроса датчика: не реже 2 замеров на одно окно, но не чаще DHT_READ_MS
static inline unsigned long dhtReadIntervalMs() {
  unsigned long half = (unsigned long)histPeriodSec * 500UL;
  return half < DHT_READ_MS ? half : DHT_READ_MS;
}

static Device    devices[MAX_DEVICES];
static DeviceExt devExt[MAX_DEVICES];
static int8_t    trState[MAX_DEVICES][MAX_TRIGGERS];   // состояние условий порогового триггера (только в ОЗУ)
static uint32_t  devOnSince[MAX_DEVICES];              // unix-время включения; 0 — выключено или время ещё не известно
static Preferences prefs;

// Preferences — один общий объект, а писать в NVS приходится и из async_tcp (веб), и из loop (триггеры, Serial).
// Без блокировки одновременный begin() отклоняется, и сохранение молча теряется.
static SemaphoreHandle_t prefsMutex = nullptr;
struct PrefsGuard {
  PrefsGuard()  { if (prefsMutex) xSemaphoreTake(prefsMutex, portMAX_DELAY); }
  ~PrefsGuard() { if (prefsMutex) xSemaphoreGive(prefsMutex); }
};

// Цвета по умолчанию (не совпадают с оранжевой температурой и голубой влажностью)
static const uint8_t DEV_PALETTE[][3] = {
  {0x22,0xc5,0x5e}, {0xa8,0x55,0xf7}, {0xf4,0x3f,0x5e}, {0xea,0xb3,0x08},
  {0x14,0xb8,0xa6}, {0xec,0x48,0x99}, {0x84,0xcc,0x16}, {0x81,0x8c,0xf8}
};
#define DEV_PALETTE_N 8

static void devDefaultExt(int idx, DeviceExt& e) {
  memset(&e, 0, sizeof(e));
  e.ver = DEV_EXT_VER;
  memcpy(e.color, DEV_PALETTE[idx % DEV_PALETTE_N], 3);
}

// Зарезервированные пины — нельзя назначать устройствам
static bool isPinReserved(uint8_t p) {
  return p == DHT_PIN || p == LED_WIFI || p == LED_TX || p == BATTERY_PIN;
}
static inline bool devPinUsable(uint8_t p) { return p <= 21 && !isPinReserved(p); }

// Физический уровень на GPIO для логического состояния устройства.
// Обычное устройство: Вкл = HIGH. Устройство с флагом «низкий уровень»: Вкл = LOW.
static inline bool devActiveLow(int i) { return (devExt[i].flags & DEVF_ACTIVE_LOW) != 0; }
static inline uint8_t devLevel(int i, bool on) { return (on != devActiveLow(i)) ? HIGH : LOW; }

// Сначала уровень, потом режим OUTPUT — иначе у включённого реле на миг появляется неверный уровень
static void setPinOutput(uint8_t pin, uint8_t level) {
  digitalWrite(pin, level);
  pinMode(pin, OUTPUT);
  digitalWrite(pin, level);
}
// Освобождение пина: сначала уровень «выключено», затем вход. Для устройства с включением по LOW
// вход подтягивается к питанию, иначе «плавающая» линия могла бы случайно включить нагрузку.
static void releasePin(uint8_t pin, bool wasActiveLow) {
  if (!devPinUsable(pin)) return;
  digitalWrite(pin, wasActiveLow ? HIGH : LOW);
  pinMode(pin, wasActiveLow ? INPUT_PULLUP : INPUT);
}

// Допустимое сетевое имя: 1–31 символ, a-z, 0-9 и дефис, дефис не в начале/конце (RFC 1123)
static bool isValidHostName(const char* s) {
  size_t n = strlen(s);
  if (n == 0 || n > 31) return false;
  if (s[0] == '-' || s[n - 1] == '-') return false;
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
  }
  return true;
}

void loadDevices() {
  PrefsGuard g;
  prefs.begin("devices", true);  // read-only
  for (int i = 0; i < MAX_DEVICES; i++) {
    char key[12];
    memset(&devices[i], 0, sizeof(Device));
    devDefaultExt(i, devExt[i]);
    for (int k = 0; k < MAX_TRIGGERS; k++) trState[i][k] = -1;
    devOnSince[i] = 0;

    snprintf(key, sizeof(key), "dev%d", i);
    if (!prefs.isKey(key) || prefs.getBytesLength(key) != sizeof(Device)) continue;
    prefs.getBytes(key, &devices[i], sizeof(Device));
    devices[i].name[DEV_NAME_LEN - 1] = 0;
    if (!devices[i].used) continue;

    // Цвет, уровень включения и триггеры; битая или отсутствующая запись — значения по умолчанию
    snprintf(key, sizeof(key), "ex%d", i);
    if (prefs.isKey(key) && prefs.getBytesLength(key) == sizeof(DeviceExt)) {
      DeviceExt tmp;
      prefs.getBytes(key, &tmp, sizeof(DeviceExt));
      if (tmp.ver == DEV_EXT_VER) {
        memcpy(devExt[i].color, tmp.color, 3);
        devExt[i].flags = tmp.flags & DEVF_ACTIVE_LOW;
        int n = 0;
        for (int k = 0; k < tmp.nTrig && k < MAX_TRIGGERS; k++) {
          if (!trigValidate(tmp.trig[k])) devExt[i].trig[n++] = tmp.trig[k];
        }
        devExt[i].nTrig = (uint8_t)n;
      }
    }

    // Восстанавливаем физическое состояние пина (с учётом уровня включения) с валидацией его номера
    if (devPinUsable(devices[i].pin)) setPinOutput(devices[i].pin, devLevel(i, devices[i].state));
  }
  prefs.end();
}

// Записывает устройство в NVS. e == nullptr — только Device (состояние), иначе ещё и цвет с триггерами.
// Вызывать БЕЗ удержания dataMutex: запись во флеш может занять десятки миллисекунд.
static void persistDevice(int idx, const Device& d, const DeviceExt* e) {
  if (idx < 0 || idx >= MAX_DEVICES) return;
  PrefsGuard g;
  prefs.begin("devices", false);  // read-write
  char key[12];
  snprintf(key, sizeof(key), "dev%d", idx);
  prefs.putBytes(key, &d, sizeof(Device));
  if (e) {
    snprintf(key, sizeof(key), "ex%d", idx);
    prefs.putBytes(key, e, sizeof(DeviceExt));
  }
  prefs.end();
}

void deleteDeviceFromNVS(int idx) {
  if (idx < 0 || idx >= MAX_DEVICES) return;
  PrefsGuard g;
  prefs.begin("devices", false);
  char key[12];
  snprintf(key, sizeof(key), "dev%d", idx);
  prefs.remove(key);
  snprintf(key, sizeof(key), "ex%d", idx);
  prefs.remove(key);
  prefs.end();
}

void loadSettings() {
  prefs.begin("settings", true);
  tempOffset = prefs.getFloat("tempOffset", 0.0f);
  // Читаем строки как байты; если ключа нет — оставляем дефолт
  if (prefs.isKey("adminPw")) prefs.getBytes("adminPw", adminPassword, sizeof(adminPassword));
  else strncpy(adminPassword, "admin123", sizeof(adminPassword) - 1);
  if (prefs.isKey("wifiSSID")) prefs.getBytes("wifiSSID", wifiSSID, sizeof(wifiSSID));
  else strncpy(wifiSSID, WIFI_SSID, sizeof(wifiSSID) - 1);
  if (prefs.isKey("wifiPW"))   prefs.getBytes("wifiPW",   wifiPassword, sizeof(wifiPassword));
  else strncpy(wifiPassword, WIFI_PASSWORD, sizeof(wifiPassword) - 1);
  staticIpEnabled = prefs.getBool("ipStatic", false);
  if (prefs.isKey("ipAddr")) prefs.getBytes("ipAddr", staticIp, sizeof(staticIp));
  if (prefs.isKey("ipGw"))   prefs.getBytes("ipGw",   staticGateway, sizeof(staticGateway));
  if (prefs.isKey("ipMask")) prefs.getBytes("ipMask", staticSubnet, sizeof(staticSubnet));
  else strncpy(staticSubnet, "255.255.255.0", sizeof(staticSubnet) - 1);
  if (prefs.isKey("ipDns1")) prefs.getBytes("ipDns1", staticDns1, sizeof(staticDns1));
  if (prefs.isKey("ipDns2")) prefs.getBytes("ipDns2", staticDns2, sizeof(staticDns2));
  batMax   = prefs.getFloat("batMax",   4.2f);
  batMin   = prefs.getFloat("batMin",   3.0f);
  batR1    = prefs.getFloat("batR1",    230000.0f);
  batR2    = prefs.getFloat("batR2",    1033000.0f);
  batCalib = prefs.getFloat("batCalib", 1.0f);
  ledWifiEn = prefs.getBool("ledWifiEn", true);
  ledTxEn = prefs.getBool("ledTxEn", true);
  if (prefs.isKey("siteLabel")) prefs.getBytes("siteLabel", siteLabel, sizeof(siteLabel));
  else strncpy(siteLabel, "ESP32-C3 Monitor", sizeof(siteLabel) - 1);
  if (prefs.isKey("hostName")) prefs.getBytes("hostName", hostName, sizeof(hostName));
  hostName[sizeof(hostName) - 1] = 0;
  if (!isValidHostName(hostName)) strncpy(hostName, "webserver", sizeof(hostName) - 1);
  apiEnabled = prefs.getBool("apiEn", false);
  if (prefs.isKey("apiPw")) prefs.getBytes("apiPw", apiPassword, sizeof(apiPassword));
  apiPassword[sizeof(apiPassword) - 1] = 0;
  histPoints    = prefs.getUShort("histPts", HISTORY_DEF_POINTS);
  histPeriodSec = prefs.getUInt("histPer", HIST_PERIOD_DEF_S);
  if (histPoints < HISTORY_MIN_POINTS || histPoints > HISTORY_MAX_POINTS) histPoints = HISTORY_DEF_POINTS;
  if (histPeriodSec < HIST_PERIOD_MIN_S || histPeriodSec > HIST_PERIOD_MAX_S) histPeriodSec = HIST_PERIOD_DEF_S;
  prefs.end();
}

void saveSettings() {
  PrefsGuard g;
  prefs.begin("settings", false);
  prefs.putFloat("tempOffset", tempOffset);
  prefs.putBytes("adminPw",  adminPassword, strlen(adminPassword) + 1);
  prefs.putBytes("wifiSSID", wifiSSID,      strlen(wifiSSID)      + 1);
  prefs.putBytes("wifiPW",   wifiPassword,  strlen(wifiPassword)  + 1);
  prefs.putBool("ipStatic",  staticIpEnabled);
  prefs.putBytes("ipAddr",   staticIp,       strlen(staticIp)      + 1);
  prefs.putBytes("ipGw",     staticGateway,  strlen(staticGateway) + 1);
  prefs.putBytes("ipMask",   staticSubnet,   strlen(staticSubnet)  + 1);
  prefs.putBytes("ipDns1",   staticDns1,     strlen(staticDns1)    + 1);
  prefs.putBytes("ipDns2",   staticDns2,     strlen(staticDns2)    + 1);
  prefs.putFloat("batMax",   batMax);
  prefs.putFloat("batMin",   batMin);
  prefs.putFloat("batR1",    batR1);
  prefs.putFloat("batR2",    batR2);
  prefs.putFloat("batCalib", batCalib);
  prefs.putBool("ledWifiEn", ledWifiEn);
  prefs.putBool("ledTxEn", ledTxEn);
  prefs.putBytes("siteLabel", siteLabel, strlen(siteLabel) + 1);
  prefs.putBytes("hostName", hostName, strlen(hostName) + 1);
  prefs.putBool("apiEn", apiEnabled);
  prefs.putBytes("apiPw", apiPassword, strlen(apiPassword) + 1);
  prefs.putUShort("histPts", histPoints);
  prefs.putUInt("histPer", histPeriodSec);
  prefs.end();
}

// ════════════════════════════════════════════════════════
//  ▸ НАСТРОЙКИ УВЕДОМЛЕНИЙ (NVS namespace "notify")
//    Изменяются из async_tcp, читаются из loop() — доступ под dataMutex
// ════════════════════════════════════════════════════════
static NotifyConfig notifyCfg;

static void loadNotifyStr(const char* key, char* dst, size_t len) {
  if (prefs.isKey(key)) prefs.getString(key, dst, len);
}

void loadNotifySettings() {
  memset(&notifyCfg, 0, sizeof(notifyCfg));
  prefs.begin("notify", true);
  notifyCfg.tempEn    = prefs.getBool("tempEn", false);
  notifyCfg.tempMin   = prefs.getFloat("tempMin", 15.0f);
  notifyCfg.tempMax   = prefs.getFloat("tempMax", 30.0f);
  notifyCfg.humEn     = prefs.getBool("humEn", false);
  notifyCfg.humMin    = prefs.getFloat("humMin", 30.0f);
  notifyCfg.humMax    = prefs.getFloat("humMax", 70.0f);
  notifyCfg.repeatMin = prefs.getUShort("repeatMin", 60);
  notifyCfg.tgEn      = prefs.getBool("tgEn", false);
  loadNotifyStr("tgToken", notifyCfg.tgToken, sizeof(notifyCfg.tgToken));
  loadNotifyStr("tgChat",  notifyCfg.tgChatId, sizeof(notifyCfg.tgChatId));
  notifyCfg.mailEn    = prefs.getBool("mailEn", false);
  loadNotifyStr("smtpHost", notifyCfg.smtpHost, sizeof(notifyCfg.smtpHost));
  notifyCfg.smtpPort  = prefs.getUShort("smtpPort", 465);
  loadNotifyStr("smtpUser", notifyCfg.smtpUser, sizeof(notifyCfg.smtpUser));
  loadNotifyStr("smtpPass", notifyCfg.smtpPass, sizeof(notifyCfg.smtpPass));
  loadNotifyStr("mailTo",   notifyCfg.mailTo,   sizeof(notifyCfg.mailTo));
  prefs.end();
}

void saveNotifySettings(const NotifyConfig& c) {
  PrefsGuard g;
  prefs.begin("notify", false);
  prefs.putBool("tempEn", c.tempEn);
  prefs.putFloat("tempMin", c.tempMin);
  prefs.putFloat("tempMax", c.tempMax);
  prefs.putBool("humEn", c.humEn);
  prefs.putFloat("humMin", c.humMin);
  prefs.putFloat("humMax", c.humMax);
  prefs.putUShort("repeatMin", c.repeatMin);
  prefs.putBool("tgEn", c.tgEn);
  prefs.putString("tgToken", c.tgToken);
  prefs.putString("tgChat", c.tgChatId);
  prefs.putBool("mailEn", c.mailEn);
  prefs.putString("smtpHost", c.smtpHost);
  prefs.putUShort("smtpPort", c.smtpPort);
  prefs.putString("smtpUser", c.smtpUser);
  prefs.putString("smtpPass", c.smtpPass);
  prefs.putString("mailTo", c.mailTo);
  prefs.end();
}

// ════════════════════════════════════════════════════════
//  ▸ IP-КОНФИГУРАЦИЯ (DHCP / статический адрес)
//    Вызывается перед каждым WiFi.begin() — WiFi.disconnect(true)
//    сбрасывает предыдущий WiFi.config(), поэтому применяем заново.
// ════════════════════════════════════════════════════════
static void applyIpConfig() {
  WiFi.setHostname(hostName);   // имя в DHCP (виден в списке клиентов роутера)
  if (!staticIpEnabled) {
    // (0,0,0,0) возвращает интерфейс в режим DHCP
    WiFi.config(IPAddress((uint32_t)0), IPAddress((uint32_t)0), IPAddress((uint32_t)0));
    return;
  }
  IPAddress ip, gw, sn, d1, d2;
  bool ok = ip.fromString(staticIp) && gw.fromString(staticGateway) && sn.fromString(staticSubnet);
  if (staticDns1[0] != 0 && !d1.fromString(staticDns1)) ok = false;
  if (staticDns2[0] != 0 && !d2.fromString(staticDns2)) ok = false;
  if (!ok) {
    Serial.println("[WiFi] Некорректный статический IP в настройках, используется DHCP.");
    WiFi.config(IPAddress((uint32_t)0), IPAddress((uint32_t)0), IPAddress((uint32_t)0));
    return;
  }
  WiFi.config(ip, gw, sn, d1, d2);
}

// ════════════════════════════════════════════════════════
//  ▸ mDNS — доступ по имени http://<hostName>.local
// ════════════════════════════════════════════════════════
static void startMdns() {
  MDNS.end();
  WiFi.setHostname(hostName);
  if (MDNS.begin(hostName)) {
    MDNS.addService("http", "tcp", 80);
    mdnsRunning = true;
    Serial.printf("[mDNS] Доступно по адресу: http://%s.local\n", hostName);
  } else {
    mdnsRunning = false;
    lastMdnsTry = millis();
    Serial.println("[mDNS] Не удалось запустить mDNS, повтор через 30 с");
  }
}

// ════════════════════════════════════════════════════════
//  ▸ СЕССИЯ (простой токен в памяти)
//    Один активный токен — один залогиненный клиент.
// ════════════════════════════════════════════════════════
static char sessionToken[33] = {0};  // 32 hex-символа + \0

static void generateToken() {
  uint32_t r1 = esp_random();
  uint32_t r2 = esp_random();
  uint32_t r3 = esp_random();
  uint32_t r4 = esp_random();
  snprintf(sessionToken, sizeof(sessionToken),
           "%08x%08x%08x%08x", r1, r2, r3, r4);
}

static bool isAuthorized(AsyncWebServerRequest* req) {
  if (sessionToken[0] == 0) return false;
  if (!req->hasHeader("Cookie")) return false;
  // Сравниваем без heap-аллокаций: ищем подстроку "esp_sess=<token>" в заголовке Cookie
  const String& cookies = req->header("Cookie");
  char needle[64];
  snprintf(needle, sizeof(needle), "esp_sess=%s", sessionToken);
  return strstr(cookies.c_str(), needle) != nullptr;
}

// ════════════════════════════════════════════════════════
//  ▸ КОЛЬЦЕВОЙ БУФЕР ИСТОРИИ
// ════════════════════════════════════════════════════════
//    В кольце лежат только закрытые точки (12 байт каждая); текущее окно
//    копит суммы отдельно и попадает в кольцо при закрытии.
struct HistPoint {
  uint32_t ts;     // начало окна (unix-время)
  float    temp;   // среднее за окно; NAN — замеров в окне не было
  float    hum;
};

static HistPoint history[HISTORY_MAX_POINTS];
static int  historyHead  = 0;   // куда ляжет следующая закрытая точка
static int  historyCount = 0;

// Накопитель текущего (ещё не закрытого) окна
static bool     slotOpen    = false;
static uint32_t slotTs      = 0;
static float    slotTempSum = 0.0f;
static float    slotHumSum  = 0.0f;
static uint16_t slotCount   = 0;

static float curTemp = NAN;
static float curHum  = NAN;

// ════════════════════════════════════════════════════════
//  ▸ МЬЮТЕКС (защита history/curTemp/curHum)
// ════════════════════════════════════════════════════════
static SemaphoreHandle_t dataMutex = nullptr;
static volatile uint32_t mutexTimeoutCount = 0;

static inline BaseType_t mutexTake() {
  BaseType_t r = xSemaphoreTake(dataMutex, pdMS_TO_TICKS(50));
  if (r != pdTRUE) {
    mutexTimeoutCount++;
    // Serial потокобезопасен на ESP32 — логируем без мьютекса
    Serial.printf("[MUTEX] TIMEOUT #%lu ctx=%s\n",
                  (unsigned long)mutexTimeoutCount,
                  pcTaskGetName(nullptr));
  }
  return r;
}
#define MUTEX_TAKE()  mutexTake()
#define MUTEX_GIVE()  xSemaphoreGive(dataMutex)

static void pushError(const char* err) {
  if (MUTEX_TAKE() == pdTRUE) {
    if (errorQueueCount < MAX_QUEUED_ERRORS) {
      strncpy(errorQueue[errorQueueCount], err, ERROR_MSG_LEN - 1);
      errorQueue[errorQueueCount][ERROR_MSG_LEN - 1] = 0;
      errorQueueCount++;
    } else {
      // Сдвигаем влево при переполнении
      for (int i = 1; i < MAX_QUEUED_ERRORS; i++) {
        memcpy(errorQueue[i - 1], errorQueue[i], ERROR_MSG_LEN);
      }
      strncpy(errorQueue[MAX_QUEUED_ERRORS - 1], err, ERROR_MSG_LEN - 1);
      errorQueue[MAX_QUEUED_ERRORS - 1][ERROR_MSG_LEN - 1] = 0;
    }
    MUTEX_GIVE();
  }
}

// ════════════════════════════════════════════════════════
//  ▸ ЖУРНАЛ ВКЛЮЧЕНИЙ УСТРОЙСТВ И ТРИГГЕРЫ
//    Журнал хранится в ОЗУ (как и история графика) и сбрасывается при перезагрузке.
//    В кольцо попадают только ЗАКРЫТЫЕ отрезки «устройство было включено»; текущий
//    (ещё идущий) отрезок описывается devOnSince[] — его нельзя вытеснить из кольца.
//    Всё ниже, что названо *_locked, вызывается под dataMutex.
// ════════════════════════════════════════════════════════
#define TIME_VALID_MIN  1704067200UL   // 2024-01-01: всё, что раньше, считаем «время не синхронизировано»
#define ACT_MAX         384

struct ActSeg { uint32_t start; uint32_t end; uint8_t dev; };
static ActSeg actLog[ACT_MAX];
static int    actHead  = 0;
static int    actCount = 0;

// Текущее unix-время или 0, если NTP ещё не синхронизирован
static inline uint32_t nowUnix() {
  time_t t; time(&t);
  return t >= (time_t)TIME_VALID_MIN ? (uint32_t)t : 0;
}

static void actPush_locked(uint8_t dev, uint32_t start, uint32_t end) {
  if (end <= start) return;                 // нулевой отрезок или скачок времени назад
  actLog[actHead].start = start;
  actLog[actHead].end   = end;
  actLog[actHead].dev   = dev;
  actHead = (actHead + 1) % ACT_MAX;
  if (actCount < ACT_MAX) actCount++;
}

// Единственное место, где меняется состояние устройства (веб, триггеры, удаление):
// состояние + пин + журнал. true — состояние действительно изменилось.
static bool devApplyState_locked(int i, bool on) {
  Device& d = devices[i];
  if (!d.used || d.state == on) return false;
  d.state = on;
  if (devPinUsable(d.pin)) digitalWrite(d.pin, devLevel(i, on));
  const uint32_t t = nowUnix();
  if (on) {
    devOnSince[i] = t;                      // 0 — время ещё не синхронизировано, отметим позже (devStampOnSince)
  } else {
    if (devOnSince[i]) actPush_locked((uint8_t)i, devOnSince[i], t);
    devOnSince[i] = 0;
  }
  return true;
}

// После первой синхронизации времени: включённым до неё устройствам ставим начало отрезка
static void devStampOnSince() {
  if (MUTEX_TAKE() != pdTRUE) return;
  const uint32_t t = nowUnix();
  if (t) for (int i = 0; i < MAX_DEVICES; i++) {
    if (devices[i].used && devices[i].state && devOnSince[i] == 0) devOnSince[i] = t;
  }
  MUTEX_GIVE();
}

// Результат прохода движка: что поменялось (чтобы сохранить в NVS и записать в Serial уже без мьютекса)

static void flushDevChanges(const DevChange* ch, int n) {
  for (int k = 0; k < n; k++) {
    Serial.printf("[Device] «%s» (GPIO%u): %s — %s\n", ch[k].snap.name, ch[k].snap.pin,
                  ch[k].snap.state ? "ВКЛ" : "ВЫКЛ", ch[k].why);
    persistDevice(ch[k].idx, ch[k].snap, nullptr);
  }
}

// Вызывается после каждого успешного чтения датчика (t — уже с коррекцией, °C; h — %)
static void runSensorTriggers(float t, float h) {
  const int tt = (int)lroundf(t * 10.0f), ht = (int)lroundf(h * 10.0f);
  DevChange ch[MAX_DEVICES];
  int nCh = 0;
  if (MUTEX_TAKE() != pdTRUE) return;       // следующий замер через ≤50 с
  for (int i = 0; i < MAX_DEVICES; i++) {
    if (!devices[i].used) continue;
    const DeviceExt& e = devExt[i];
    bool changed = false;
    const char* why = "";
    for (int k = 0; k < e.nTrig; k++) {
      const Trigger& tr = e.trig[k];
      if (tr.kind != TRG_TEMP && tr.kind != TRG_HUM) continue;
      const int8_t prev = trState[i][k];
      const int8_t cur  = trigEvalThreshold(tr, tr.kind == TRG_TEMP ? tt : ht, prev);
      trState[i][k] = cur;
      if (cur == 1 && prev != 1 && devApplyState_locked(i, tr.action != 0)) {
        changed = true;
        why = (tr.kind == TRG_TEMP) ? "триггер по температуре" : "триггер по влажности";
      }
    }
    if (changed) { ch[nCh].snap = devices[i]; ch[nCh].idx = (uint8_t)i; ch[nCh].why = why; nCh++; }
  }
  MUTEX_GIVE();
  flushDevChanges(ch, nCh);
}

// Раз в секунду из loop(): срабатывание триггеров по времени. Часы устройства — по часовому поясу GMT_OFFSET_SEC.
// Если цикл «подвис» (повтор чтения датчика, TLS), пропущенные минуты (до 5) догоняются;
// при скачке времени (первая синхронизация NTP, большая поправка) старые минуты не воспроизводятся.
static void runTimeTriggers() {
  static uint32_t lastMin = 0;              // последняя обработанная минута (unix / 60)
  const uint32_t nowT = nowUnix();
  if (!nowT) return;
  const uint32_t m = nowT / 60;
  if (lastMin == 0 || m < lastMin || m - lastMin > 5) lastMin = m - 1;
  if (m == lastMin) return;

  DevChange ch[MAX_DEVICES];
  bool changed[MAX_DEVICES] = {false};
  int nCh = 0;
  if (MUTEX_TAKE() != pdTRUE) return;       // lastMin не сдвигаем — повторим на следующем проходе
  for (uint32_t mm = lastMin + 1; mm <= m; mm++) {
    const time_t tt = (time_t)mm * 60;
    struct tm lt;
    localtime_r(&tt, &lt);
    const int minuteOfDay = lt.tm_hour * 60 + lt.tm_min;
    for (int i = 0; i < MAX_DEVICES; i++) {
      if (!devices[i].used) continue;
      const DeviceExt& e = devExt[i];
      for (int k = 0; k < e.nTrig; k++) {
        if (trigTimeDue(e.trig[k], minuteOfDay, lt.tm_wday) && devApplyState_locked(i, e.trig[k].action != 0))
          changed[i] = true;
      }
    }
  }
  for (int i = 0; i < MAX_DEVICES; i++) {
    if (changed[i]) { ch[nCh].snap = devices[i]; ch[nCh].idx = (uint8_t)i; ch[nCh].why = "триггер по времени"; nCh++; }
  }
  MUTEX_GIVE();
  lastMin = m;
  flushDevChanges(ch, nCh);
}

// ════════════════════════════════════════════════════════
//  ▸ ОБЪЕКТЫ
// ════════════════════════════════════════════════════════
// Функция для прямого чтения датчика DHT22 (без digitalRead, который вызывает WDT-панику)
static bool readDHT22(float &temp, float &hum) {
  uint8_t data[5] = {0};
  
  // 1. Посылаем сигнал запуска
  pinMode(DHT_PIN, OUTPUT);
  digitalWrite(DHT_PIN, LOW);
  delay(20); // Держим линию в LOW 20 мс
  
  // Переводим пин на OUTPUT HIGH для крутого фронта, затем INPUT_PULLUP
  pinMode(DHT_PIN, OUTPUT);
  digitalWrite(DHT_PIN, HIGH);
  delayMicroseconds(40);
  pinMode(DHT_PIN, INPUT_PULLUP);
  delayMicroseconds(10);
  
  // Входим в критическую секцию для точного замера длительности импульсов
  static portMUX_TYPE myMutex = portMUX_INITIALIZER_UNLOCKED;
  portENTER_CRITICAL(&myMutex);
  
  // Ожидание ответа датчика (линия должна уйти в LOW, затем в HIGH, затем снова в LOW)
  #define WaitPin(level, timeout_us) { \
    int64_t start = esp_timer_get_time(); \
    while (gpio_get_level((gpio_num_t)DHT_PIN) == level) { \
        if ((esp_timer_get_time() - start) > timeout_us) { \
        portEXIT_CRITICAL(&myMutex); \
        return false; \
      } \
    } \
  }
  
  // Ожидаем окончания HIGH, датчик притянет линию к LOW
  WaitPin(HIGH, 100);
  // Датчик держит LOW 80 мкс
  WaitPin(LOW, 100);
  // Датчик держит HIGH 80 мкс
  WaitPin(HIGH, 100);
  
  // Считываем 40 бит данных
  for (int i = 0; i < 40; i++) {
    // Ждем окончания низкого уровня (около 50 мкс)
    WaitPin(LOW, 100);
    
    // Линия ушла в HIGH. Засекаем время
    uint64_t startHigh = esp_timer_get_time();
    // Ждем окончания высокого уровня
    WaitPin(HIGH, 100);
    uint64_t duration = esp_timer_get_time() - startHigh;
    
    int byteIdx = i / 8;
    data[byteIdx] <<= 1;
    // Если импульс длиннее 40 мкс, то это "1", иначе "0"
    if (duration > 40) {
      data[byteIdx] |= 1;
    }
  }
  
  portEXIT_CRITICAL(&myMutex);
  
  // Проверка контрольной суммы
  uint8_t checksum = (data[0] + data[1] + data[2] + data[3]) & 0xFF;
  if (data[4] != checksum) {
    return false;
  }
  
  // Декодируем влажность
  float h = ((data[0] << 8) | data[1]) * 0.1f;
  
  // Декодируем температуру (учитывая знаковый бит)
  int16_t rawTemp = ((data[2] & 0x7F) << 8) | data[3];
  if (data[2] & 0x80) {
    rawTemp = -rawTemp;
  }
  float t = rawTemp * 0.1f;
  
  if (h < 0.0f || h > 100.0f || t < -40.0f || t > 80.0f) {
    return false;
  }
  
  temp = t;
  hum = h;
  return true;
}

static AsyncWebServer server(80);

// ════════════════════════════════════════════════════════
//  ▸ LED TX — неблокирующий
// ════════════════════════════════════════════════════════
static volatile unsigned long ledTxOffAt = 0;
static void blinkTx() {
  if (!ledTxEn) return;
  digitalWrite(LED_TX, HIGH);
  ledTxOffAt = millis() + 80;
}

// ════════════════════════════════════════════════════════
//  ▸ ИСТОРИЯ — функции (вызывать под мьютексом)
// ════════════════════════════════════════════════════════
static void initHistory() {
  memset(history, 0, sizeof(history));
  historyHead = historyCount = 0;
  slotOpen = false;
  slotTs = 0; slotTempSum = slotHumSum = 0.0f; slotCount = 0;
}
static void openNewSlot(time_t t) {
  slotOpen    = true;
  slotTs      = (uint32_t)t;
  slotTempSum = slotHumSum = 0.0f;
  slotCount   = 0;
}
static void closeCurrentSlot() {
  if (!slotOpen) return;
  HistPoint& p = history[historyHead];
  p.ts   = slotTs;
  p.temp = slotCount ? slotTempSum / slotCount : NAN;
  p.hum  = slotCount ? slotHumSum  / slotCount : NAN;
  historyHead = (historyHead + 1) % HISTORY_MAX_POINTS;
  if (historyCount < HISTORY_MAX_POINTS) historyCount++;
  slotOpen = false;
}
static void addSampleToSlot(float t, float h) {
  if (!slotOpen || isnan(t) || isnan(h)) return;
  slotTempSum += t;
  slotHumSum  += h;
  if (slotCount < 0xFFFF) slotCount++;
}

static float filteredBatVolts = -1.0f;

static float getBatteryVoltage() {
  // Усредняем несколько отсчётов для уменьшения шума ADC
  uint32_t sum = 0;
  const int SAMPLES = 8;
  for (int i = 0; i < SAMPLES; i++) {
    sum += analogReadMilliVolts(BATTERY_PIN);
    delayMicroseconds(100);
  }
  float vAdc = (sum / (float)SAMPLES) / 1000.0f;
  // Восстанавливаем напряжение батареи по делителю: Vbat = Vadc * (R1+R2)/R2
  float ratio = (batR2 > 0.0f) ? (batR1 + batR2) / batR2 : 1.0f;
  return vAdc * ratio * batCalib;
}

// ════════════════════════════════════════════════════════
//  ▸ JSON /api/data  (статический буфер — нет heap alloc)
// ════════════════════════════════════════════════════════
// Размер с запасом под худший случай: шапка + очередь ошибок (с экранированием) + 14 байт на точку графика
// + отрезки устройств (по 24 байта: два 10-значных времени со скобками и запятой) + заголовки устройств
#define JSON_BUF_SIZE (1024 + MAX_QUEUED_ERRORS * (ERROR_MSG_LEN * 2 + 4) + HISTORY_MAX_POINTS * 14 \
                       + (ACT_MAX + MAX_DEVICES) * 24 + MAX_DEVICES * (DEV_NAME_LEN * 6 + 80))
static char jsonBuf[JSON_BUF_SIZE];

// Безопасный макрос для добавления в буфер JSON без риска переполнения
#define APPEND_JSON(...) do { \
  int n = snprintf(p, end - p, __VA_ARGS__); \
  if (n > 0 && n < (end - p)) p += n; \
  else p = end; \
} while(0)

// Число с одним знаком после запятой (или null для NAN) без printf с плавающей точкой:
// на ESP32-C3 нет FPU, а чисел в ответе до 2800 (2 × HISTORY_MAX_POINTS) — так заметно быстрее.
static void appendTenths(char*& p, char* end, float v) {
  if (end - p < 16) { p = end; return; }
  if (isnan(v)) { memcpy(p, "null", 4); p += 4; return; }
  long t = lroundf(v * 10.0f);
  if (t < 0) { *p++ = '-'; t = -t; }
  p += snprintf(p, end - p, "%ld.%ld", t / 10, t % 10);
}

// Всё, что обновляется на главной странице, отдаётся одним запросом:
// показания, батарея, ОЗУ, аптайм, подпись платы, очередь ошибок и график.
// nullptr — не удалось взять мьютекс (вызывающий отвечает 503: страница повторит запрос, а не сочтёт ответ данными)
static const char* buildApiJson() {
  struct DevView { char name[DEV_NAME_LEN]; uint8_t color[3]; uint32_t since; bool used; };
  static char localErrors[MAX_QUEUED_ERRORS][ERROR_MSG_LEN];
  static HistPoint snap[HISTORY_MAX_POINTS];   // снимок последних histPoints точек (старые → новые)
  static ActSeg    segSnap[ACT_MAX];           // снимок журнала включений (старые → новые)
  static DevView   devSnap[MAX_DEVICES];
  int localErrorCount = 0;

  if (MUTEX_TAKE() != pdTRUE) return nullptr;
  float lt = curTemp, lh = curHum;
  float vBatSnap = filteredBatVolts;  // снимок под мьютексом — защита от гонки с loop()

  // Проверка актуальности данных за последнюю минуту
  if (!dhtSuccessValid || (millis() - lastDhtSuccessTime > 60000)) {
    lt = NAN;
    lh = NAN;
  }

  time_t nowT; time(&nowT);

  // Берём только последние histPoints точек; старые остаются в кольце
  // и снова появятся, если пользователь увеличит количество точек.
  int nPts = historyCount < (int)histPoints ? historyCount : (int)histPoints;
  uint32_t step = histPeriodSec;
  int start = (historyHead - nPts + HISTORY_MAX_POINTS) % HISTORY_MAX_POINTS;
  for (int i = 0; i < nPts; i++) snap[i] = history[(start + i) % HISTORY_MAX_POINTS];

  // Снимок журнала включений и устройств (для отрезков на графике)
  const int nSeg = actCount;
  const int segStart = (actHead - actCount + ACT_MAX) % ACT_MAX;
  for (int i = 0; i < nSeg; i++) segSnap[i] = actLog[(segStart + i) % ACT_MAX];
  for (int i = 0; i < MAX_DEVICES; i++) {
    devSnap[i].used = devices[i].used;
    if (!devices[i].used) continue;
    memcpy(devSnap[i].name, devices[i].name, DEV_NAME_LEN);
    memcpy(devSnap[i].color, devExt[i].color, 3);
    devSnap[i].since = devOnSince[i];
  }

  // Копируем и очищаем очередь ошибок
  localErrorCount = errorQueueCount;
  for (int i = 0; i < localErrorCount; i++) {
    memcpy(localErrors[i], errorQueue[i], ERROR_MSG_LEN);
  }
  errorQueueCount = 0;

  MUTEX_GIVE();

  float vBat = vBatSnap;
  int batLvl = -1;
  if (vBat >= 0.5f) {
    if (vBat >= batMax) {
      batLvl = 100;
    } else if (vBat <= batMin) {
      batLvl = 0;
    } else {
      batLvl = (int)roundf((vBat - batMin) / (batMax - batMin) * 100.0f);
    }
  }

  char lbl[sizeof(siteLabel) * 2];
  jsonEscape(lbl, sizeof(lbl), siteLabel);

  char* p = jsonBuf, *end = jsonBuf + JSON_BUF_SIZE - 1;
  unsigned long uptime = (unsigned long)(esp_timer_get_time() / 1000000LL);   // 64-битный счётчик: millis() обнуляется через 49 суток
  APPEND_JSON("{\"unixSec\":%lu,\"uptime\":%lu,\"batVolts\":%.2f,\"batLevel\":%d,\"dhtError\":%s,\"wifiRecon\":%d,\"mutexTO\":%lu,"
              "\"heapFree\":%lu,\"heapTotal\":%lu,\"label\":\"%s\",\"errors\":[",
              (unsigned long)nowT, uptime, vBat, batLvl,
              lastDhtReadFailed ? "true" : "false", wifiReconnectCount,
              (unsigned long)mutexTimeoutCount,
              (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getHeapSize(), lbl);

  for (int i = 0; i < localErrorCount; i++) {
    // Экранируем кавычки в сообщении об ошибке без heap-аллокаций
    char escaped[ERROR_MSG_LEN * 2];
    int ei = 0;
    for (int k = 0; localErrors[i][k] && ei < (int)sizeof(escaped) - 2; k++) {
      if (localErrors[i][k] == '"' || localErrors[i][k] == '\\') escaped[ei++] = '\\';
      escaped[ei++] = localErrors[i][k];
    }
    escaped[ei] = 0;
    APPEND_JSON("%s\"%s\"", i == 0 ? "" : ",", escaped);
  }
  APPEND_JSON("],");
  if (isnan(lt)) APPEND_JSON("\"temp\":null,");
  else           APPEND_JSON("\"temp\":%.1f,", lt);
  if (isnan(lh)) APPEND_JSON("\"hum\":null,");
  else           APPEND_JSON("\"hum\":%.1f,",  lh);

  // График: времена отдельным массивом не шлём — окна идут строго с шагом step,
  // страница восстанавливает время каждой точки от last (время самой новой).
  APPEND_JSON("\"chart\":{\"step\":%lu,\"last\":%lu,\"temp\":[",
              (unsigned long)step, (unsigned long)(nPts > 0 ? snap[nPts - 1].ts : 0));
  for (int i = 0; i < nPts; i++) {
    if (i && p < end) *p++ = ',';
    appendTenths(p, end, snap[i].temp);
  }
  APPEND_JSON("],\"hum\":[");
  for (int i = 0; i < nPts; i++) {
    if (i && p < end) *p++ = ',';
    appendTenths(p, end, snap[i].hum);
  }

  // Отрезки «устройство включено»: devs[{id,name,color,seg:[[начало,конец],...]}], конец 0 — включено до сих пор.
  // Берём только устройства, у которых есть отрезок в видимом окне графика; их линии страница рисует
  // каждую в своей строке, поэтому отрезки разных устройств не пересекаются.
  APPEND_JSON("],\"devs\":[");
  if (nPts >= 2) {
    const uint32_t windowStart = snap[nPts - 1].ts - (uint32_t)(nPts - 1) * step;   // время самой старой точки, как её восстановит страница
    bool firstDev = true;
    for (int d = 0; d < MAX_DEVICES; d++) {
      if (!devSnap[d].used) continue;
      char nm[DEV_NAME_LEN * 6 + 8];
      jsonEscape(nm, sizeof(nm), devSnap[d].name);
      int emitted = 0;
      for (int sIdx = 0; sIdx <= nSeg; sIdx++) {
        uint32_t a, b;
        if (sIdx < nSeg) {
          if (segSnap[sIdx].dev != d) continue;
          a = segSnap[sIdx].start; b = segSnap[sIdx].end;
          if (b <= windowStart) continue;           // закончился до начала графика
        } else {
          if (!devSnap[d].since) continue;          // сейчас выключено (или время неизвестно)
          a = devSnap[d].since; b = 0;
        }
        if (a > (uint32_t)nowT) continue;           // защита от скачка часов назад
        if (!emitted) {
          APPEND_JSON("%s{\"id\":%d,\"name\":\"%s\",\"color\":\"#%02x%02x%02x\",\"seg\":[",
                      firstDev ? "" : ",", d, nm, devSnap[d].color[0], devSnap[d].color[1], devSnap[d].color[2]);
          firstDev = false;
        }
        APPEND_JSON("%s[%lu,%lu]", emitted ? "," : "", (unsigned long)a, (unsigned long)b);
        emitted++;
      }
      if (emitted) APPEND_JSON("]}");
    }
  }
  APPEND_JSON("]}}");
  *p = 0;
  return jsonBuf;
}

// ════════════════════════════════════════════════════════
//  ▸ JSON /api/devices
//    {"time":"HH:MM","tz":<сек>,"maxTrig":8,"devices":[{id,name,pin,state,low,color,trg:[{k,a,c,v,d}]}]}
//    low — true, если устройство включается низким уровнем на GPIO
//    k — тип (1 темп., 2 влажн., 3 время), a — действие (1 вкл), c — сравнение (1 «>=»),
//    v — порог в десятых долях или минута суток, d — маска дней недели (бит 0 = воскресенье)
// ════════════════════════════════════════════════════════
#define DEV_JSON_SIZE (160 + MAX_DEVICES * (DEV_NAME_LEN * 6 + 112 + MAX_TRIGGERS * 44))
static char devJsonBuf[DEV_JSON_SIZE];

// nullptr — не удалось взять мьютекс (отвечаем 503, страница оставит прежний список)
static const char* buildDevicesJson() {
  // Снимок под мьютексом — защита от гонки с триггерами (loop) и другими запросами
  static Device    snapDev[MAX_DEVICES];
  static DeviceExt snapExt[MAX_DEVICES];
  if (MUTEX_TAKE() != pdTRUE) return nullptr;
  memcpy(snapDev, devices, sizeof(devices));
  memcpy(snapExt, devExt, sizeof(devExt));
  MUTEX_GIVE();

  char hhmm[8] = "";
  const uint32_t t = nowUnix();
  if (t) {
    const time_t tt = (time_t)t;
    struct tm lt;
    localtime_r(&tt, &lt);
    snprintf(hhmm, sizeof(hhmm), "%02d:%02d", lt.tm_hour, lt.tm_min);
  }

  char* p = devJsonBuf, *end = devJsonBuf + DEV_JSON_SIZE - 1;
  APPEND_JSON("{\"time\":\"%s\",\"tz\":%ld,\"maxTrig\":%d,\"devices\":[", hhmm, (long)(GMT_OFFSET_SEC + DAYLIGHT_OFFSET_SEC), MAX_TRIGGERS);
  bool first = true;
  for (int i = 0; i < MAX_DEVICES; i++) {
    if (!snapDev[i].used) continue;
    char safeName[DEV_NAME_LEN * 6 + 8];
    jsonEscape(safeName, sizeof(safeName), snapDev[i].name);
    const DeviceExt& e = snapExt[i];
    APPEND_JSON("%s{\"id\":%d,\"name\":\"%s\",\"pin\":%d,\"state\":%s,\"low\":%s,\"color\":\"#%02x%02x%02x\",\"trg\":[",
                first ? "" : ",", i, safeName, snapDev[i].pin, snapDev[i].state ? "true" : "false",
                (e.flags & DEVF_ACTIVE_LOW) ? "true" : "false",
                e.color[0], e.color[1], e.color[2]);
    for (int k = 0; k < e.nTrig && k < MAX_TRIGGERS; k++) {
      APPEND_JSON("%s{\"k\":%d,\"a\":%d,\"c\":%d,\"v\":%d,\"d\":%d}", k ? "," : "",
                  e.trig[k].kind, e.trig[k].action, e.trig[k].cmp, e.trig[k].value, e.trig[k].days);
    }
    APPEND_JSON("]}");
    first = false;
  }
  APPEND_JSON("]}");
  *p = 0;
  return devJsonBuf;
}

// ════════════════════════════════════════════════════════
//  ▸ УВЕДОМЛЕНИЯ — контроль границ и тестовая отправка
// ════════════════════════════════════════════════════════
#define TEMP_HYST 0.5f   // возврат в норму только после отхода от границы на гистерезис,
#define HUM_HYST  2.0f   // чтобы шум датчика у границы не порождал поток сообщений

static int8_t        tempAlertState = 0;   // -1 ниже нормы, 0 норма, 1 выше нормы
static int8_t        humAlertState  = 0;
static unsigned long lastAlertSent  = 0;

// Тестовая отправка: запрос ставит веб-обработчик, выполняет loop()
enum NotifyChannel : uint8_t { NOTIFY_CH_NONE = 0, NOTIFY_CH_TG = 1, NOTIFY_CH_MAIL = 2 };
enum NotifyTestState : uint8_t { TEST_IDLE, TEST_PENDING, TEST_OK, TEST_ERROR };
static volatile uint8_t notifyTestReq   = NOTIFY_CH_NONE;
static volatile uint8_t notifyTestState = TEST_IDLE;
static char             notifyTestMsg[160] = "";

static bool snapshotNotifyCfg(NotifyConfig& out) {
  if (MUTEX_TAKE() != pdTRUE) return false;
  out = notifyCfg;
  MUTEX_GIVE();
  return true;
}

static int8_t evalRange(float v, float lo, float hi, float hyst, int8_t prev) {
  if (v > hi) return 1;
  if (v < lo) return -1;
  if (prev == 1  && v > hi - hyst) return 1;
  if (prev == -1 && v < lo + hyst) return -1;
  return 0;
}

// Отправка во все включённые каналы; ошибки попадают в очередь ошибок веб-интерфейса
// (pushError обрезает сообщение до ERROR_MSG_LEN)
static void notifyAll(const NotifyConfig& c, const char* subject, const char* text) {
  char err[128];
  char msg[sizeof(err) + 64];
  if (c.tgEn && !sendTelegram(c, text, err, sizeof(err))) {
    Serial.printf("[Notify] Telegram: %s\n", err);
    snprintf(msg, sizeof(msg), "Уведомление Telegram не отправлено: %s", err);
    pushError(msg);
  }
  if (c.mailEn && !sendEmail(c, subject, text, err, sizeof(err))) {
    Serial.printf("[Notify] E-mail: %s\n", err);
    snprintf(msg, sizeof(msg), "Уведомление e-mail не отправлено: %s", err);
    pushError(msg);
  }
}

static const char* rangeWord(int8_t s) { return s > 0 ? "выше нормы" : "ниже нормы"; }

// Вызывается после каждого успешного чтения DHT22
static void checkAlerts(float t, float h) {
  NotifyConfig c;
  if (!snapshotNotifyCfg(c)) return;
  if (!c.tgEn && !c.mailEn) { tempAlertState = humAlertState = 0; return; }

  int8_t ts = c.tempEn ? evalRange(t, c.tempMin, c.tempMax, TEMP_HYST, tempAlertState) : 0;
  int8_t hs = c.humEn  ? evalRange(h, c.humMin,  c.humMax,  HUM_HYST,  humAlertState)  : 0;
  bool changed = (ts != tempAlertState) || (hs != humAlertState);
  bool remind  = !changed && (ts || hs) && c.repeatMin > 0 &&
                 millis() - lastAlertSent >= c.repeatMin * 60000UL;
  if (!changed && !remind) return;
  // Без сети состояние не фиксируем — попробуем при следующем опросе датчика
  if (WiFi.status() != WL_CONNECTED) return;

  char text[512];
  char* p = text, *end = text + sizeof(text) - 1;
  bool hasLines = false;
  APPEND_JSON("%s ESP32-C3 Monitor%s\n", (ts || hs) ? "⚠️" : "✅", remind ? " — напоминание" : "");
  if (ts) {
    APPEND_JSON("🌡 Температура %.1f °C — %s (%.1f…%.1f °C)\n", t, rangeWord(ts), c.tempMin, c.tempMax);
    hasLines = true;
  } else if (tempAlertState && c.tempEn) {
    APPEND_JSON("🌡 Температура %.1f °C — снова в норме\n", t);
    hasLines = true;
  }
  if (hs) {
    APPEND_JSON("💧 Влажность %.1f %% — %s (%.0f…%.0f %%)\n", h, rangeWord(hs), c.humMin, c.humMax);
    hasLines = true;
  } else if (humAlertState && c.humEn) {
    APPEND_JSON("💧 Влажность %.1f %% — снова в норме\n", h);
    hasLines = true;
  }
  APPEND_JSON("Сейчас: %.1f °C, %.1f %%", t, h);

  tempAlertState = ts;
  humAlertState  = hs;
  lastAlertSent  = millis();
  if (!hasLines) return;   // контроль параметра выключили — сообщать нечего

  const char* subject = (ts || hs) ? "ESP32-C3: выход за границы" : "ESP32-C3: показания в норме";
  Serial.printf("[Notify] %s\n", subject);
  notifyAll(c, subject, text);
}

static void setTestResult(uint8_t state, const char* msg) {
  if (MUTEX_TAKE() == pdTRUE) {
    strncpy(notifyTestMsg, msg, sizeof(notifyTestMsg) - 1);
    notifyTestMsg[sizeof(notifyTestMsg) - 1] = 0;
    MUTEX_GIVE();
  }
  notifyTestState = state;
}

// Выполнение запрошенной тестовой отправки (из loop)
static void processNotifyTest() {
  uint8_t ch = notifyTestReq;
  if (ch == NOTIFY_CH_NONE) return;
  notifyTestReq = NOTIFY_CH_NONE;

  NotifyConfig c;
  if (!snapshotNotifyCfg(c)) { setTestResult(TEST_ERROR, "Устройство занято, повторите попытку"); return; }
  if (WiFi.status() != WL_CONNECTED) { setTestResult(TEST_ERROR, "Нет подключения к WiFi"); return; }

  float lt = NAN, lh = NAN;
  if (MUTEX_TAKE() == pdTRUE) {
    if (dhtSuccessValid && millis() - lastDhtSuccessTime <= 60000) { lt = curTemp; lh = curHum; }
    MUTEX_GIVE();
  }
  char text[256];
  if (isnan(lt)) {
    snprintf(text, sizeof(text), "🔔 Тестовое уведомление ESP32-C3 Monitor\nДанные датчика пока недоступны.");
  } else {
    snprintf(text, sizeof(text), "🔔 Тестовое уведомление ESP32-C3 Monitor\n🌡 Температура: %.1f °C\n💧 Влажность: %.1f %%", lt, lh);
  }

  char err[128];
  bool ok = (ch == NOTIFY_CH_TG)
          ? sendTelegram(c, text, err, sizeof(err))
          : sendEmail(c, "ESP32-C3: тестовое уведомление", text, err, sizeof(err));
  const char* chName = (ch == NOTIFY_CH_TG) ? "Telegram" : "E-mail";
  char msg[sizeof(notifyTestMsg)];
  if (ok) snprintf(msg, sizeof(msg), "%s: тестовое сообщение отправлено", chName);
  else    snprintf(msg, sizeof(msg), "%s: %s", chName, err);
  Serial.printf("[Notify] Тест — %s\n", msg);
  setTestResult(ok ? TEST_OK : TEST_ERROR, msg);
}

// JSON настроек уведомлений (секреты не отдаются — только признак, что они заданы)
static char notifyJsonBuf[1024];
static const char* buildNotifyJson() {
  NotifyConfig c;
  if (!snapshotNotifyCfg(c)) return "{\"error\":\"busy\"}";
  char chat[sizeof(c.tgChatId) * 2], host[sizeof(c.smtpHost) * 2], user[sizeof(c.smtpUser) * 2], to[sizeof(c.mailTo) * 2];
  jsonEscape(chat, sizeof(chat), c.tgChatId);
  jsonEscape(host, sizeof(host), c.smtpHost);
  jsonEscape(user, sizeof(user), c.smtpUser);
  jsonEscape(to,   sizeof(to),   c.mailTo);
  snprintf(notifyJsonBuf, sizeof(notifyJsonBuf),
           "{\"tempEn\":%s,\"tempMin\":%.1f,\"tempMax\":%.1f,\"humEn\":%s,\"humMin\":%.1f,\"humMax\":%.1f,"
           "\"repeatMin\":%u,\"tgEn\":%s,\"tgTokenSet\":%s,\"tgChatId\":\"%s\","
           "\"mailEn\":%s,\"smtpHost\":\"%s\",\"smtpPort\":%u,\"smtpUser\":\"%s\",\"smtpPassSet\":%s,\"mailTo\":\"%s\"}",
           c.tempEn ? "true" : "false", c.tempMin, c.tempMax,
           c.humEn ? "true" : "false", c.humMin, c.humMax, c.repeatMin,
           c.tgEn ? "true" : "false", c.tgToken[0] ? "true" : "false", chat,
           c.mailEn ? "true" : "false", host, c.smtpPort, user, c.smtpPass[0] ? "true" : "false", to);
  return notifyJsonBuf;
}

// Копирует строковый POST-параметр с обрезкой пробелов; false — если длина превышает буфер
static bool copyParam(AsyncWebServerRequest* req, const char* name, char* dst, size_t len) {
  if (!req->hasParam(name, true)) return true;
  String v = req->getParam(name, true)->value();
  v.trim();
  if (v.length() >= len) return false;
  strncpy(dst, v.c_str(), len - 1);
  dst[len - 1] = 0;
  return true;
}

// ════════════════════════════════════════════════════════
//  ▸ ЗАЩИТА ОТ ПЕРЕБОРА ПАРОЛЕЙ (вход в кабинет и ключ внешнего API)
//    Неудачные попытки считаются по IP-адресу клиента. После BF_FREE_TRIES подряд
//    неверных паролей адрес блокируется на 30 с; каждая следующая ошибка удваивает срок
//    (до 15 мин). Во время блокировки пароль не проверяется вообще — даже верный.
//    Дополнительно общий предохранитель от перебора с разных адресов: BF_GLOBAL_MAX
//    ошибок за минуту — и вход закрывается для всех до конца этой минуты.
//    Все обработчики выполняются в одной задаче async_tcp, поэтому мьютекс не нужен.
// ════════════════════════════════════════════════════════
#define BF_FREE_TRIES    5          // столько неверных попыток подряд — и включается блокировка
#define BF_BASE_LOCK_S   30UL       // первая блокировка, сек (дальше ×2 за каждую ошибку)
#define BF_MAX_LOCK_S    900UL      // максимум блокировки — 15 мин
#define BF_FORGET_S      1800UL     // без ошибок столько секунд — счётчик адреса обнуляется (больше BF_MAX_LOCK_S, иначе отсидевший блокировку получал бы свежие попытки)
#define BF_TABLE_SIZE    8          // сколько адресов отслеживаем одновременно
#define BF_GLOBAL_MAX    15         // общий предел ошибок за окно (все адреса вместе)
#define BF_GLOBAL_WIN_S  60UL       // окно общего предела, сек

static BfEntry  bfTable[BF_TABLE_SIZE];     // ip == 0 — строка свободна
static uint32_t bfGlobalStart = 0, bfGlobalUntil = 0;
static uint16_t bfGlobalCount = 0;

static inline uint32_t bfNow() { return (uint32_t)(esp_timer_get_time() / 1000000LL); }   // сек с запуска, без переполнения

static uint32_t bfClientIp(AsyncWebServerRequest* req) {
  uint32_t ip = (uint32_t)IPAddress(req->client()->remoteIP());   // работает и с uint32_t, и с IPAddress в разных версиях AsyncTCP
  return ip ? ip : 1;
}

static BfEntry* bfFind(uint32_t ip, bool create) {
  BfEntry* oldest = &bfTable[0];
  for (int i = 0; i < BF_TABLE_SIZE; i++) {
    if (bfTable[i].ip == ip) return &bfTable[i];
    if (bfTable[i].ip == 0) { oldest = &bfTable[i]; oldest->lastFail = 0; }
    else if (oldest->ip != 0 && bfTable[i].lastFail < oldest->lastFail) oldest = &bfTable[i];
  }
  if (!create) return nullptr;
  memset(oldest, 0, sizeof(BfEntry));   // свободная строка или самая давняя запись
  oldest->ip = ip;
  return oldest;
}

// Сколько секунд клиенту ещё ждать (0 — пробовать можно)
static uint32_t bfRetryAfter(uint32_t ip) {
  const uint32_t now = bfNow();
  uint32_t wait = (bfGlobalUntil > now) ? bfGlobalUntil - now : 0;
  BfEntry* e = bfFind(ip, false);
  if (e) {
    if (e->lockUntil > now) { uint32_t w = e->lockUntil - now; if (w > wait) wait = w; }
    else if (now - e->lastFail > BF_FORGET_S) memset(e, 0, sizeof(BfEntry));   // давно не ошибался — забываем
  }
  return wait;
}

static void bfFail(uint32_t ip) {
  const uint32_t now = bfNow();
  BfEntry* e = bfFind(ip, true);
  if (e->fails && now - e->lastFail > BF_FORGET_S) e->fails = 0;
  if (e->fails < 255) e->fails++;
  e->lastFail = now;
  if (e->fails >= BF_FREE_TRIES) {
    uint32_t lock = BF_BASE_LOCK_S;
    for (int i = BF_FREE_TRIES; i < e->fails && lock < BF_MAX_LOCK_S; i++) lock *= 2;
    if (lock > BF_MAX_LOCK_S) lock = BF_MAX_LOCK_S;
    e->lockUntil = now + lock;
    Serial.printf("[Security] Подбор пароля? %u.%u.%u.%u: ошибок подряд %u, блокировка %lu с\n",
                  (unsigned)(ip & 0xFF), (unsigned)((ip >> 8) & 0xFF), (unsigned)((ip >> 16) & 0xFF), (unsigned)(ip >> 24),
                  (unsigned)e->fails, (unsigned long)lock);
  }
  // Общий предохранитель
  if (now - bfGlobalStart > BF_GLOBAL_WIN_S) { bfGlobalStart = now; bfGlobalCount = 0; }
  if (++bfGlobalCount >= BF_GLOBAL_MAX && bfGlobalUntil <= now) {
    bfGlobalUntil = bfGlobalStart + BF_GLOBAL_WIN_S;
    Serial.printf("[Security] Слишком много неверных паролей за минуту (%u), вход закрыт до конца окна\n", (unsigned)bfGlobalCount);
  }
}

static void bfSuccess(uint32_t ip) {
  BfEntry* e = bfFind(ip, false);
  if (e) memset(e, 0, sizeof(BfEntry));
}

// Ответ 429; forApi — формат для внешнего API, иначе формат страницы входа ({"ok":false,"wait":N})
static void bfReject(AsyncWebServerRequest* req, uint32_t wait, bool forApi) {
  char body[80];
  if (forApi) snprintf(body, sizeof(body), "{\"error\":\"too many attempts\",\"retryAfter\":%lu}", (unsigned long)wait);
  else        snprintf(body, sizeof(body), "{\"ok\":false,\"wait\":%lu}", (unsigned long)wait);
  AsyncWebServerResponse* resp = req->beginResponse(429, "application/json", body);
  char ra[12];
  snprintf(ra, sizeof(ra), "%lu", (unsigned long)wait);
  resp->addHeader("Retry-After", ra);
  req->send(resp);
}

// ════════════════════════════════════════════════════════
//  ▸ ВНЕШНИЙ API (/api/sensor) — включается и защищается паролем в кабинете
//    Работает независимо от сессии кабинета (cookie не нужен).
// ════════════════════════════════════════════════════════
// Сравнение без раннего выхода — время ответа не зависит от числа совпавших символов
static bool apiKeyEquals(const char* a, const char* b) {
  size_t la = strlen(a), lb = strlen(b);
  uint8_t diff = (la != lb);
  for (size_t i = 0; i < la && i < lb; i++) diff |= (uint8_t)(a[i] ^ b[i]);
  return diff == 0;
}

// Пароль API: 4–32 печатных ASCII-символа без пробелов (он передаётся в HTTP-заголовке или URL)
static bool isValidApiPassword(const String& s) {
  if (s.length() < 4 || s.length() > 32) return false;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c < 0x21 || c > 0x7E) return false;
  }
  return true;
}

// true — доступ разрешён; иначе ответ (403/401) уже отправлен
static bool checkApiAccess(AsyncWebServerRequest* req) {
  if (!apiEnabled) {
    req->send(403, "application/json", "{\"error\":\"api disabled\"}");
    return false;
  }
  if (apiPassword[0] == 0) return true;   // пароль не задан — API открыт

  // Защита от перебора: заблокированному адресу ключ не проверяется
  const uint32_t ip = bfClientIp(req);
  const uint32_t wait = bfRetryAfter(ip);
  if (wait) { bfReject(req, wait, true); return false; }

  bool ok = false, keyGiven = false;   // keyGiven — ключ передан (запрос без ключа за попытку не считается)
  if (req->hasHeader("X-API-Key")) {
    keyGiven = true;
    String v = req->header("X-API-Key");
    v.trim();
    ok = apiKeyEquals(v.c_str(), apiPassword);
  }
  if (!ok && req->hasHeader("Authorization")) {
    String a = req->header("Authorization");
    a.trim();
    if (a.startsWith("Bearer ")) { keyGiven = true; ok = apiKeyEquals(a.c_str() + 7, apiPassword); }
  }
  if (!ok && req->hasParam("key")) {
    keyGiven = true;
    ok = apiKeyEquals(req->getParam("key")->value().c_str(), apiPassword);
  }
  if (ok) { bfSuccess(ip); return true; }
  if (keyGiven) {
    bfFail(ip);
    const uint32_t w2 = bfRetryAfter(ip);   // эта ошибка могла включить блокировку
    if (w2) { bfReject(req, w2, true); return false; }
  }

  AsyncWebServerResponse* resp = req->beginResponse(401, "application/json", "{\"error\":\"unauthorized\"}");
  resp->addHeader("WWW-Authenticate", "Bearer");
  req->send(resp);
  return false;
}

// Показания для API: NAN, если датчик не отвечал дольше минуты (как и в /api/data).
// false — не удалось взять мьютекс.
static bool apiSnapshot(float& t, float& h) {
  t = h = NAN;
  if (MUTEX_TAKE() != pdTRUE) return false;
  if (dhtSuccessValid && millis() - lastDhtSuccessTime <= 60000) { t = curTemp; h = curHum; }
  MUTEX_GIVE();
  return true;
}

// what: 'a' — всё в JSON, 't' — температура, 'h' — влажность, 'u' — аптайм (три последних — text/plain)
static void apiSensorHandler(AsyncWebServerRequest* req, char what) {
  blinkTx();
  // Маршрут /api/sensor совпадает и по префиксу (/api/sensor/что-угодно) — лишнее отсекаем
  if (what == 'a' && req->url() != "/api/sensor") { req->send(404, "text/plain", "Not found"); return; }
  if (!checkApiAccess(req)) return;

  float t, h;
  if (!apiSnapshot(t, h)) { req->send(503, "application/json", "{\"error\":\"busy\"}"); return; }
  // 64-битный счётчик: в отличие от millis() не обнуляется через 49 суток
  unsigned long uptime = (unsigned long)(esp_timer_get_time() / 1000000LL);

  char buf[256];
  if (what == 'a') {
    char ts[16], hs[16];
    char lbl[sizeof(siteLabel) * 2];
    jsonEscape(lbl, sizeof(lbl), siteLabel);   // подпись устройства из настроек
    if (isnan(t)) strcpy(ts, "null"); else snprintf(ts, sizeof(ts), "%.1f", t);
    if (isnan(h)) strcpy(hs, "null"); else snprintf(hs, sizeof(hs), "%.1f", h);
    snprintf(buf, sizeof(buf), "{\"label\":\"%s\",\"temperature\":%s,\"humidity\":%s,\"uptime\":%lu}", lbl, ts, hs, uptime);
    req->send(200, "application/json", buf);
    return;
  }
  if (what == 'u') {
    snprintf(buf, sizeof(buf), "%lu", uptime);
    req->send(200, "text/plain", buf);
    return;
  }
  float v = (what == 't') ? t : h;
  if (isnan(v)) { req->send(503, "text/plain", "unavailable"); return; }
  snprintf(buf, sizeof(buf), "%.1f", v);
  req->send(200, "text/plain", buf);
}

// ════════════════════════════════════════════════════════
//  ▸ HTML / JS ресурсы (вынесены в web_pages.h)
// ════════════════════════════════════════════════════════
#include "web_pages.h"

// Отдача больших HTML-страниц из флеша чанками. send_P() на длинных ответах (30–55 КБ) на связке
// AsyncTCP/ESPAsyncWebServer + ядро ESP32 3.x может отдать страницу с повторами или оборвать её.
static void sendPage(AsyncWebServerRequest* req, const char* page, size_t total) {
  AsyncWebServerResponse* r = req->beginChunkedResponse("text/html; charset=utf-8",
    [page, total](uint8_t* buf, size_t maxLen, size_t index) -> size_t {
      if (index >= total) return 0;
      size_t n = total - index;
      if (n > maxLen) n = maxLen;
      memcpy(buf, page + index, n);
      return n;
    });
  req->send(r);
}

// "rrggbb" → три байта; false, если это не ровно 6 шестнадцатеричных цифр
static bool parseHexColor(const char* s, uint8_t out[3]) {
  if (strlen(s) != 6) return false;
  for (int i = 0; i < 6; i++) if (!isxdigit((unsigned char)s[i])) return false;
  const unsigned long v = strtoul(s, nullptr, 16);
  out[0] = (v >> 16) & 0xFF; out[1] = (v >> 8) & 0xFF; out[2] = v & 0xFF;
  return true;
}

// ════════════════════════════════════════════════════════
//  ▸ setup
// ════════════════════════════════════════════════════════
void setup() {
  Serial.begin(115200);
  delay(400);
  Serial.println("\n[Boot] ESP32-C3 DHT22 Monitor v3");

  pinMode(LED_WIFI, OUTPUT);
  pinMode(LED_TX,   OUTPUT);
  pinMode(BATTERY_PIN, INPUT);
  digitalWrite(LED_WIFI, LOW);
  digitalWrite(LED_TX,   LOW);

  dataMutex = xSemaphoreCreateMutex();
  configASSERT(dataMutex);
  prefsMutex = xSemaphoreCreateMutex();
  configASSERT(prefsMutex);

  pinMode(DHT_PIN, INPUT_PULLUP);
  initHistory();
  loadSettings();
  loadNotifySettings();
  loadDevices();  // загружаем устройства из NVS и восстанавливаем состояние пинов

  // WiFi — один WiFi.begin(), ждём до 20 сек
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
  Serial.printf("[WiFi] Подключение к: %s\n", wifiSSID);
  applyIpConfig();
  WiFi.begin(wifiSSID, wifiPassword);
  {
    unsigned long t0 = millis();
    while (millis() - t0 < 20000 && WiFi.status() != WL_CONNECTED) {
      delay(200);
    }
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("[WiFi] Подключено! IP: %s\n", WiFi.localIP().toString().c_str());
    wifiAttemptCount = 0;
    wasConnected = true;
  } else {
    Serial.println("[WiFi] Не удалось подключиться. Повтор в фоне.");
    wifiAttemptCount = 1;
    wasConnected = false;
  }
  lastWifiAttemptTime = millis();

  // NTP
  configTime(GMT_OFFSET_SEC, DAYLIGHT_OFFSET_SEC, "pool.ntp.org", "time.nist.gov");
  Serial.println("[NTP] Запущена фоновая синхронизация времени.");

  // ── Маршруты ──────────────────────────────────────────

  // Главная
  server.on("/", HTTP_GET, [](AsyncWebServerRequest* req) {
    blinkTx();
    sendPage(req, HTML_MAIN, sizeof(HTML_MAIN) - 1);
  });

  // Всё обновляемое на главной (показания, батарея, ОЗУ, аптайм, подпись платы, график) — одним запросом
  server.on("/api/data", HTTP_GET, [](AsyncWebServerRequest* req) {
    blinkTx();
    const char* j = buildApiJson();
    if (!j) { req->send(503, "application/json", "{\"error\":\"busy\"}"); return; }
    req->send(200, "application/json", j);
  });

  // Внешний API. Подпути регистрируются раньше /api/sensor: маршруты сопоставляются по префиксу.
  server.on("/api/sensor/temperature", HTTP_GET, [](AsyncWebServerRequest* req) { apiSensorHandler(req, 't'); });
  server.on("/api/sensor/humidity",    HTTP_GET, [](AsyncWebServerRequest* req) { apiSensorHandler(req, 'h'); });
  server.on("/api/sensor/uptime",      HTTP_GET, [](AsyncWebServerRequest* req) { apiSensorHandler(req, 'u'); });
  server.on("/api/sensor",             HTTP_GET, [](AsyncWebServerRequest* req) { apiSensorHandler(req, 'a'); });

  // Страница входа
  server.on("/login", HTTP_GET, [](AsyncWebServerRequest* req) {
    blinkTx();
    if (isAuthorized(req)) { req->redirect("/admin"); return; }
    sendPage(req, HTML_LOGIN, sizeof(HTML_LOGIN) - 1);
  });

  // POST /api/login — проверка пароля
  server.on("/api/login", HTTP_POST, [](AsyncWebServerRequest* req) {
    blinkTx();
    const uint32_t ip = bfClientIp(req);
    uint32_t wait = bfRetryAfter(ip);
    if (wait) { bfReject(req, wait, false); return; }   // идёт блокировка: пароль не проверяем
    if (req->hasParam("pw", true)) {
      const String& pw = req->getParam("pw", true)->value();
      if (apiKeyEquals(pw.c_str(), adminPassword)) {   // сравнение без раннего выхода
        bfSuccess(ip);
        generateToken();
        AsyncWebServerResponse* resp = req->beginResponse(200, "application/json", "{\"ok\":true}");
        char cookie[112];
        snprintf(cookie, sizeof(cookie), "esp_sess=%s; Path=/; HttpOnly; SameSite=Strict", sessionToken);
        resp->addHeader("Set-Cookie", cookie);
        req->send(resp);
        return;
      }
    }
    bfFail(ip);
    wait = bfRetryAfter(ip);   // эта ошибка могла включить блокировку
    if (wait) { bfReject(req, wait, false); return; }
    req->send(200, "application/json", "{\"ok\":false}");
  });

  // Выход
  server.on("/logout", HTTP_GET, [](AsyncWebServerRequest* req) {
    blinkTx();
    sessionToken[0] = 0;  // инвалидируем токен
    AsyncWebServerResponse* resp = req->beginResponse(302, "text/plain", "");
    resp->addHeader("Location", "/login");
    resp->addHeader("Set-Cookie", "esp_sess=; Path=/; Max-Age=0");
    req->send(resp);
  });

  // Страница кабинета
  server.on("/admin", HTTP_GET, [](AsyncWebServerRequest* req) {
    blinkTx();
    if (!isAuthorized(req)) { req->redirect("/login"); return; }
    sendPage(req, HTML_ADMIN, sizeof(HTML_ADMIN) - 1);
  });

  // GET /api/devices — список устройств с цветом и триггерами (только авторизованным)
  server.on("/api/devices", HTTP_GET, [](AsyncWebServerRequest* req) {
    blinkTx();
    if (!isAuthorized(req)) { req->send(403, "application/json", "{\"error\":\"forbidden\"}"); return; }
    const char* j = buildDevicesJson();
    if (!j) { req->send(503, "application/json", "{\"error\":\"busy\"}"); return; }
    req->send(200, "application/json", j);
  });

  // POST /api/device/save — добавить (id = -1 или не передан) или изменить устройство.
  // Параметры: name, pin, color (rrggbb), trg (список триггеров, см. trigParseList), state (только при создании).
  // color и trg необязательны: не переданные остаются как были (у нового — цвет из палитры, без триггеров).
  server.on("/api/device/save", HTTP_POST, [](AsyncWebServerRequest* req) {
    blinkTx();
    if (!isAuthorized(req)) { req->send(403, "application/json", "{\"error\":\"forbidden\"}"); return; }

    auto fail = [req](const char* msg) {
      char esc[256], buf[300];
      jsonEscape(esc, sizeof(esc), msg);
      snprintf(buf, sizeof(buf), "{\"ok\":false,\"err\":\"%s\"}", esc);
      req->send(200, "application/json", buf);
    };

    if (!req->hasParam("name", true) || !req->hasParam("pin", true)) { fail("missing params"); return; }
    const int id = req->hasParam("id", true) ? req->getParam("id", true)->value().toInt() : -1;
    String nameStr = req->getParam("name", true)->value();
    nameStr.trim();
    const int pin = req->getParam("pin", true)->value().toInt();

    // Валидация. Длина названия — в байтах (буфер 32 байта, русская буква занимает 2)
    if (nameStr.length() == 0 || nameStr.length() > DEV_NAME_LEN - 1) {
      fail("Название: от 1 до 31 байта (русская буква занимает 2 байта)"); return;
    }
    if (pin < 0 || pin > 21) { fail("GPIO должен быть от 0 до 21"); return; }
    if (isPinReserved((uint8_t)pin)) { fail("Этот GPIO занят под датчик, светодиоды или батарею"); return; }

    uint8_t color[3] = {0, 0, 0};
    const bool haveColor = req->hasParam("color", true);
    if (haveColor) {
      String c = req->getParam("color", true)->value();
      c.trim();
      if (c.startsWith("#")) c.remove(0, 1);
      if (!parseHexColor(c.c_str(), color)) { fail("Цвет: формат #rrggbb"); return; }
    }

    Trigger newTrig[MAX_TRIGGERS];
    int nNew = 0;
    const bool haveTrg = req->hasParam("trg", true);
    if (haveTrg) {
      const char* err = trigParseList(req->getParam("trg", true)->value().c_str(), newTrig, nNew);
      if (err) { fail(err); return; }
    }
    const bool wantOn = req->hasParam("state", true) && req->getParam("state", true)->value().toInt() != 0;

    // Уровень включения: low=1 — устройство включается LOW, low=0 — HIGH. Не передан — у существующего не меняется, у нового HIGH
    const bool haveLow = req->hasParam("low", true);
    bool wantLow = false;
    if (haveLow) {
      String lv = req->getParam("low", true)->value();
      lv.trim();
      if (lv != "0" && lv != "1") { fail("Уровень включения: HIGH или LOW"); return; }
      wantLow = (lv == "1");
    }

    if (MUTEX_TAKE() != pdTRUE) { fail("Устройство занято, повторите попытку"); return; }
    const bool isNew = (id < 0);
    int slot = -1;
    char errBuf[96] = "";
    if (isNew) {
      for (int i = 0; i < MAX_DEVICES; i++) if (!devices[i].used) { slot = i; break; }
      if (slot < 0) snprintf(errBuf, sizeof(errBuf), "Достигнут предел: %d устройств", MAX_DEVICES);
    } else if (id >= MAX_DEVICES || !devices[id].used) {
      snprintf(errBuf, sizeof(errBuf), "Устройство не найдено (возможно, оно уже удалено)");
    } else {
      slot = id;
    }
    // Один GPIO — одно устройство: иначе два реле дрались бы за один пин
    if (!errBuf[0]) {
      for (int j = 0; j < MAX_DEVICES; j++) {
        if (j != slot && devices[j].used && devices[j].pin == (uint8_t)pin) {
          snprintf(errBuf, sizeof(errBuf), "GPIO %d уже используется устройством «%s»", pin, devices[j].name);
          break;
        }
      }
    }
    if (errBuf[0]) { MUTEX_GIVE(); fail(errBuf); return; }

    Device& d = devices[slot];
    if (isNew) {
      memset(&d, 0, sizeof(d));
      devDefaultExt(slot, devExt[slot]);
      for (int k = 0; k < MAX_TRIGGERS; k++) trState[slot][k] = -1;
      devOnSince[slot] = 0;
      d.used = true;                         // state = false: включим ниже через общий путь, чтобы попало в журнал
    } else if (d.pin != (uint8_t)pin) {
      releasePin(d.pin, devActiveLow(slot)); // старый пин отпускаем в «выключено» (по его прежнему уровню), затем вход
    }
    if (haveLow) {
      if (wantLow) devExt[slot].flags |= DEVF_ACTIVE_LOW;
      else         devExt[slot].flags &= (uint8_t)~DEVF_ACTIVE_LOW;
    }
    strncpy(d.name, nameStr.c_str(), DEV_NAME_LEN - 1);
    d.name[DEV_NAME_LEN - 1] = 0;
    d.pin = (uint8_t)pin;
    setPinOutput(d.pin, devLevel(slot, d.state));   // логическое состояние сохраняется, при смене уровня физический уровень инвертируется
    if (isNew && wantOn) devApplyState_locked(slot, true);

    if (haveColor) memcpy(devExt[slot].color, color, 3);
    if (haveTrg) {
      // Память «условие уже выполнено» сохраняем только у неизменившихся триггеров: переименование
      // или смена цвета не должны заново запускать триггер и перебивать ручное переключение.
      DeviceExt& e = devExt[slot];
      int8_t keep[MAX_TRIGGERS];
      for (int k = 0; k < MAX_TRIGGERS; k++) {
        keep[k] = (k < nNew && k < e.nTrig && memcmp(&e.trig[k], &newTrig[k], sizeof(Trigger)) == 0) ? trState[slot][k] : (int8_t)-1;
      }
      memset(e.trig, 0, sizeof(e.trig));
      for (int k = 0; k < nNew; k++) e.trig[k] = newTrig[k];
      e.nTrig = (uint8_t)nNew;
      for (int k = 0; k < MAX_TRIGGERS; k++) trState[slot][k] = keep[k];
    }
    const Device    dSave = d;
    const DeviceExt eSave = devExt[slot];
    MUTEX_GIVE();
    persistDevice(slot, dSave, &eSave);

    char ok[40];
    snprintf(ok, sizeof(ok), "{\"ok\":true,\"id\":%d}", slot);
    req->send(200, "application/json", ok);
  });

  // POST /api/device/delete
  server.on("/api/device/delete", HTTP_POST, [](AsyncWebServerRequest* req) {
    blinkTx();
    if (!isAuthorized(req)) { req->send(403, "application/json", "{\"error\":\"forbidden\"}"); return; }
    if (!req->hasParam("id", true)) { req->send(200, "application/json", "{\"ok\":false}"); return; }

    const int id = req->getParam("id", true)->value().toInt();
    if (MUTEX_TAKE() != pdTRUE) { req->send(200, "application/json", "{\"ok\":false,\"err\":\"Устройство занято, повторите попытку\"}"); return; }
    if (id < 0 || id >= MAX_DEVICES || !devices[id].used) {
      MUTEX_GIVE();
      req->send(200, "application/json", "{\"ok\":false,\"err\":\"not found\"}"); return;
    }
    devApplyState_locked(id, false);         // гасит пин и закрывает отрезок на графике
    releasePin(devices[id].pin, devActiveLow(id));
    memset(&devices[id], 0, sizeof(Device));
    devDefaultExt(id, devExt[id]);
    for (int k = 0; k < MAX_TRIGGERS; k++) trState[id][k] = -1;
    devOnSince[id] = 0;
    MUTEX_GIVE();
    deleteDeviceFromNVS(id);
    req->send(200, "application/json", "{\"ok\":true}");
  });

  // GET /api/settings
  server.on("/api/settings", HTTP_GET, [](AsyncWebServerRequest* req) {
    blinkTx();
    if (!isAuthorized(req)) { req->send(403, "application/json", "{\"error\":\"forbidden\"}"); return; }
    char lbl[sizeof(siteLabel) * 2];
    jsonEscape(lbl, sizeof(lbl), siteLabel);
    char ssid[sizeof(wifiSSID) * 2];
    jsonEscape(ssid, sizeof(ssid), wifiSSID);
    char buf[1100 + sizeof(ssid)];
    snprintf(buf, sizeof(buf),
             "{\"tempOffset\":%.2f,\"batMax\":%.2f,\"batMin\":%.2f,\"batR1\":%.1f,\"batR2\":%.1f,\"batCalib\":%.4f,\"ledWifiEn\":%s,\"ledTxEn\":%s,\"siteLabel\":\"%s\",\"wifiSSID\":\"%s\","
             "\"ipMode\":\"%s\",\"ip\":\"%s\",\"gateway\":\"%s\",\"subnet\":\"%s\",\"dns1\":\"%s\",\"dns2\":\"%s\",\"currentIp\":\"%s\",\"hostName\":\"%s\","
             "\"histPoints\":%u,\"histPeriodSec\":%lu,\"histMinPoints\":%d,\"histMaxPoints\":%d,\"histMinPeriod\":%lu,\"histMaxPeriod\":%lu,\"apiEn\":%s,\"apiPwSet\":%s}",
             tempOffset, batMax, batMin, batR1, batR2, batCalib,
             ledWifiEn ? "true" : "false", ledTxEn ? "true" : "false", lbl, ssid,
             staticIpEnabled ? "static" : "dhcp", staticIp, staticGateway, staticSubnet, staticDns1, staticDns2,
             WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "", hostName,
             (unsigned)histPoints, (unsigned long)histPeriodSec, HISTORY_MIN_POINTS, HISTORY_MAX_POINTS,
             (unsigned long)HIST_PERIOD_MIN_S, (unsigned long)HIST_PERIOD_MAX_S,
             apiEnabled ? "true" : "false", apiPassword[0] ? "true" : "false");
    req->send(200, "application/json", buf);
  });

  // POST /api/settings/save
  server.on("/api/settings/save", HTTP_POST, [](AsyncWebServerRequest* req) {
    blinkTx();
    if (!isAuthorized(req)) { req->send(403, "application/json", "{\"error\":\"forbidden\"}"); return; }
    // Параметры графика проверяем и применяем первыми, до остальных настроек:
    // при ошибке (или занятом мьютексе) ничего не окажется изменённым наполовину.
    bool changed = false;
    if (req->hasParam("histPoints", true) || req->hasParam("histPeriodSec", true)) {
      long newPts = histPoints;
      long newPer = (long)histPeriodSec;
      if (req->hasParam("histPoints", true))    newPts = req->getParam("histPoints", true)->value().toInt();
      if (req->hasParam("histPeriodSec", true)) newPer = req->getParam("histPeriodSec", true)->value().toInt();
      if (newPts < HISTORY_MIN_POINTS || newPts > HISTORY_MAX_POINTS) {
        char msg[120];
        snprintf(msg, sizeof(msg), "{\"ok\":false,\"err\":\"Количество точек на графике: от %d до %d\"}", HISTORY_MIN_POINTS, HISTORY_MAX_POINTS);
        req->send(200, "application/json", msg);
        return;
      }
      if (newPer < (long)HIST_PERIOD_MIN_S || newPer > (long)HIST_PERIOD_MAX_S) {
        req->send(200, "application/json", "{\"ok\":false,\"err\":\"Период замеров: от 10 секунд до 24 часов\"}");
        return;
      }
      if (MUTEX_TAKE() != pdTRUE) {
        req->send(200, "application/json", "{\"ok\":false,\"err\":\"Устройство занято, повторите попытку\"}");
        return;
      }
      histPoints = (uint16_t)newPts;
      if ((uint32_t)newPer != histPeriodSec) {
        histPeriodSec = (uint32_t)newPer;
        histResetReq  = true;   // окна разной длины несопоставимы — loop() начнёт историю заново
      }
      MUTEX_GIVE();
      changed = true;
    }
    // Параметры API проверяем сразу, а применяем в конце — при ошибке ничего не окажется изменённым наполовину.
    // Пароль API: пустое поле = «не менять», apiPwClear=1 = удалить (API без пароля).
    bool apiChange = false;
    bool newApiEn  = apiEnabled;
    char newApiPw[sizeof(apiPassword)];
    strcpy(newApiPw, apiPassword);
    if (req->hasParam("apiEn", true)) {
      newApiEn = req->getParam("apiEn", true)->value().toInt() != 0;
      apiChange = true;
    }
    if (req->hasParam("apiPwClear", true) && req->getParam("apiPwClear", true)->value().toInt() != 0) {
      newApiPw[0] = 0;
      apiChange = true;
    }
    if (req->hasParam("apiPw", true)) {
      const String& v = req->getParam("apiPw", true)->value();
      if (v.length() > 0) {
        if (!isValidApiPassword(v)) {
          req->send(200, "application/json", "{\"ok\":false,\"err\":\"Пароль API: 4–32 символа, латиница, цифры и знаки без пробелов\"}");
          return;
        }
        strcpy(newApiPw, v.c_str());
        apiChange = true;
      }
    }
    if (req->hasParam("tempOffset", true)) {
      tempOffset = req->getParam("tempOffset", true)->value().toFloat();
      changed = true;
    }
    if (req->hasParam("batMax", true)) {
      batMax = req->getParam("batMax", true)->value().toFloat();
      changed = true;
    }
    if (req->hasParam("batMin", true)) {
      batMin = req->getParam("batMin", true)->value().toFloat();
      changed = true;
    }
    if (req->hasParam("batR1", true)) {
      batR1 = req->getParam("batR1", true)->value().toFloat();
      changed = true;
    }
    if (req->hasParam("batR2", true)) {
      batR2 = req->getParam("batR2", true)->value().toFloat();
      changed = true;
    }
    if (req->hasParam("batCalib", true)) {
      batCalib = req->getParam("batCalib", true)->value().toFloat();
      if (batCalib < 0.5f) batCalib = 0.5f;  // защита от некорректных значений
      if (batCalib > 2.0f) batCalib = 2.0f;
      changed = true;
    }
    if (req->hasParam("ledWifiEn", true)) {
      ledWifiEn = req->getParam("ledWifiEn", true)->value().toInt() != 0;
      changed = true;
    }
    if (req->hasParam("ledTxEn", true)) {
      ledTxEn = req->getParam("ledTxEn", true)->value().toInt() != 0;
      changed = true;
    }
    if (req->hasParam("siteLabel", true)) {
      String v = req->getParam("siteLabel", true)->value();
      v.trim();
      if (v.length() == 0 || v.length() >= sizeof(siteLabel)) {
        req->send(200, "application/json", "{\"ok\":false,\"err\":\"Подпись должна быть от 1 до 31 символа\"}");
        return;
      }
      strncpy(siteLabel, v.c_str(), sizeof(siteLabel) - 1);
      siteLabel[sizeof(siteLabel) - 1] = 0;
      changed = true;
    }
    if (apiChange) {
      apiEnabled = newApiEn;
      strcpy(apiPassword, newApiPw);
      changed = true;
    }
    if (changed) {
      saveSettings();
      if (!ledWifiEn) {
        digitalWrite(LED_WIFI, LOW);
      } else {
        digitalWrite(LED_WIFI, WiFi.status() == WL_CONNECTED ? HIGH : LOW);
      }
      if (!ledTxEn) {
        digitalWrite(LED_TX, LOW);
      }
      req->send(200, "application/json", "{\"ok\":true}");
    } else {
      req->send(200, "application/json", "{\"ok\":false,\"err\":\"no settings changed\"}");
    }
  });

  // POST /api/settings/wifi — смена SSID/пароля WiFi из веб-интерфейса.
  // Пустой newPassword оставляет сохранённый пароль без изменений (аналогично tgToken/smtpPass).
  server.on("/api/settings/wifi", HTTP_POST, [](AsyncWebServerRequest* req) {
    blinkTx();
    if (!isAuthorized(req)) { req->send(403, "application/json", "{\"error\":\"forbidden\"}"); return; }
    if (!req->hasParam("ssid", true)) {
      req->send(200, "application/json", "{\"ok\":false,\"err\":\"missing ssid\"}"); return;
    }
    String ssidStr = req->getParam("ssid", true)->value();
    ssidStr.trim();
    if (ssidStr.length() == 0 || ssidStr.length() >= sizeof(wifiSSID)) {
      req->send(200, "application/json", "{\"ok\":false,\"err\":\"SSID должен быть от 1 до 64 символов\"}"); return;
    }
    String passStr = req->hasParam("password", true) ? req->getParam("password", true)->value() : "";
    // Непустой пароль должен быть либо 0 (открытая сеть), либо 8-63 символа (требование WPA/WPA2)
    if (passStr.length() > 0 && (passStr.length() < 8 || passStr.length() >= sizeof(wifiPassword))) {
      req->send(200, "application/json", "{\"ok\":false,\"err\":\"Пароль WiFi: 8-63 символа или пусто для открытой сети\"}"); return;
    }

    // ── IP-адрес: DHCP или статический ──────────────────
    String ipModeStr = req->hasParam("ipMode", true) ? req->getParam("ipMode", true)->value() : "dhcp";
    bool wantStatic = (ipModeStr == "static");
    IPAddress tmpIp, tmpGw, tmpSn, tmpD1, tmpD2;
    String ipStr, gwStr, snStr, d1Str, d2Str;
    if (wantStatic) {
      ipStr = req->hasParam("ip", true) ? req->getParam("ip", true)->value() : "";
      gwStr = req->hasParam("gateway", true) ? req->getParam("gateway", true)->value() : "";
      snStr = req->hasParam("subnet", true) ? req->getParam("subnet", true)->value() : "";
      d1Str = req->hasParam("dns1", true) ? req->getParam("dns1", true)->value() : "";
      d2Str = req->hasParam("dns2", true) ? req->getParam("dns2", true)->value() : "";
      ipStr.trim(); gwStr.trim(); snStr.trim(); d1Str.trim(); d2Str.trim();
      if (!tmpIp.fromString(ipStr) || !tmpGw.fromString(gwStr) || !tmpSn.fromString(snStr)) {
        req->send(200, "application/json", "{\"ok\":false,\"err\":\"Некорректный IP-адрес, шлюз или маска подсети\"}"); return;
      }
      if (d1Str.length() > 0 && !tmpD1.fromString(d1Str)) {
        req->send(200, "application/json", "{\"ok\":false,\"err\":\"Некорректный DNS 1\"}"); return;
      }
      if (d2Str.length() > 0 && !tmpD2.fromString(d2Str)) {
        req->send(200, "application/json", "{\"ok\":false,\"err\":\"Некорректный DNS 2\"}"); return;
      }
      if (ipStr.length() >= sizeof(staticIp) || gwStr.length() >= sizeof(staticGateway) ||
          snStr.length() >= sizeof(staticSubnet) || d1Str.length() >= sizeof(staticDns1) ||
          d2Str.length() >= sizeof(staticDns2)) {
        req->send(200, "application/json", "{\"ok\":false,\"err\":\"Слишком длинное значение IP-поля\"}"); return;
      }
    }

    // ── Сетевое имя (mDNS): допускается ввод как "webserver" и как "webserver.local" ──
    String hnStr = req->hasParam("hostName", true) ? req->getParam("hostName", true)->value() : String(hostName);
    hnStr.trim();
    hnStr.toLowerCase();
    if (hnStr.endsWith(".local")) hnStr.remove(hnStr.length() - 6);
    if (!isValidHostName(hnStr.c_str())) {
      req->send(200, "application/json", "{\"ok\":false,\"err\":\"Сетевое имя: 1-31 символ, латиница a-z, цифры и дефис (не в начале/конце)\"}"); return;
    }

    strncpy(wifiSSID, ssidStr.c_str(), sizeof(wifiSSID) - 1);
    wifiSSID[sizeof(wifiSSID) - 1] = 0;
    strncpy(hostName, hnStr.c_str(), sizeof(hostName) - 1);
    hostName[sizeof(hostName) - 1] = 0;
    mdnsRestartReq = true;
    // Пустой пароль в форме = "оставить как есть" ТОЛЬКО если явно передан флаг keepPassword;
    // иначе (в т.ч. явно очищенное поле) сохраняем как открытую сеть.
    bool keepPassword = req->hasParam("keepPassword", true) && req->getParam("keepPassword", true)->value() == "1";
    if (!keepPassword) {
      strncpy(wifiPassword, passStr.c_str(), sizeof(wifiPassword) - 1);
      wifiPassword[sizeof(wifiPassword) - 1] = 0;
    }

    staticIpEnabled = wantStatic;
    if (wantStatic) {
      strncpy(staticIp,      ipStr.c_str(), sizeof(staticIp)      - 1); staticIp[sizeof(staticIp)-1] = 0;
      strncpy(staticGateway, gwStr.c_str(), sizeof(staticGateway) - 1); staticGateway[sizeof(staticGateway)-1] = 0;
      strncpy(staticSubnet,  snStr.c_str(), sizeof(staticSubnet)  - 1); staticSubnet[sizeof(staticSubnet)-1] = 0;
      strncpy(staticDns1,    d1Str.c_str(), sizeof(staticDns1)    - 1); staticDns1[sizeof(staticDns1)-1] = 0;
      strncpy(staticDns2,    d2Str.c_str(), sizeof(staticDns2)    - 1); staticDns2[sizeof(staticDns2)-1] = 0;
    }
    saveSettings();

    Serial.printf("[WiFi] Настройки сети изменены через веб-интерфейс. SSID: '%s', IP: %s\n",
                  wifiSSID, staticIpEnabled ? staticIp : "DHCP");

    // Сбрасываем счётчики и переподключаемся к новой сети
    wifiAttemptCount = 1;
    lastWifiAttemptTime = millis();
    wifiDisconnectedSince = 0;
    WiFi.disconnect();
    applyIpConfig();
    WiFi.begin(wifiSSID, wifiPassword);

    req->send(200, "application/json", "{\"ok\":true}");
  });

  // POST /api/settings/password
  server.on("/api/settings/password", HTTP_POST, [](AsyncWebServerRequest* req) {
    blinkTx();
    if (!isAuthorized(req)) { req->send(403, "application/json", "{\"error\":\"forbidden\"}"); return; }
    if (req->hasParam("newPassword", true)) {
      const String& newPwStr = req->getParam("newPassword", true)->value();
      // trim: находим начало и конец без пробелов (без heap-аллокации)
      int pStart = 0, pEnd = (int)newPwStr.length() - 1;
      while (pStart <= pEnd && newPwStr[pStart] == ' ') pStart++;
      while (pEnd >= pStart && newPwStr[pEnd] == ' ')  pEnd--;
      int pLen = pEnd - pStart + 1;
      if (pLen < 4 || pLen > 32) {
        req->send(200, "application/json", "{\"ok\":false,\"err\":\"Длина пароля должна быть от 4 до 32 символов\"}");
        return;
      }
      strncpy(adminPassword, newPwStr.c_str() + pStart, pLen);
      adminPassword[pLen] = 0;
      saveSettings();
      req->send(200, "application/json", "{\"ok\":true}");
    } else {
      req->send(200, "application/json", "{\"ok\":false,\"err\":\"missing newPassword\"}");
    }
  });

  // GET /api/notify/config — настройки уведомлений
  // (не "/api/notify": AsyncWebServer сопоставляет по префиксу и перехватил бы /api/notify/status)
  server.on("/api/notify/config", HTTP_GET, [](AsyncWebServerRequest* req) {
    blinkTx();
    if (!isAuthorized(req)) { req->send(403, "application/json", "{\"error\":\"forbidden\"}"); return; }
    req->send(200, "application/json", buildNotifyJson());
  });

  // POST /api/notify/save — пустые tgToken/smtpPass оставляют сохранённые значения
  server.on("/api/notify/save", HTTP_POST, [](AsyncWebServerRequest* req) {
    blinkTx();
    if (!isAuthorized(req)) { req->send(403, "application/json", "{\"error\":\"forbidden\"}"); return; }
    NotifyConfig c;
    if (!snapshotNotifyCfg(c)) { req->send(200, "application/json", "{\"ok\":false,\"err\":\"Устройство занято, повторите попытку\"}"); return; }

    auto flag = [req](const char* n, bool& dst) {
      if (req->hasParam(n, true)) dst = req->getParam(n, true)->value().toInt() != 0;
    };
    auto num = [req](const char* n, float& dst) {
      if (req->hasParam(n, true)) dst = req->getParam(n, true)->value().toFloat();
    };
    flag("tempEn", c.tempEn);  num("tempMin", c.tempMin); num("tempMax", c.tempMax);
    flag("humEn",  c.humEn);   num("humMin",  c.humMin);  num("humMax",  c.humMax);
    flag("tgEn",   c.tgEn);
    flag("mailEn", c.mailEn);
    if (req->hasParam("repeatMin", true)) {
      long v = req->getParam("repeatMin", true)->value().toInt();
      if (v < 0 || v > 1440) { req->send(200, "application/json", "{\"ok\":false,\"err\":\"Интервал повтора: 0–1440 мин\"}"); return; }
      c.repeatMin = (uint16_t)v;
    }
    if (req->hasParam("smtpPort", true)) {
      long v = req->getParam("smtpPort", true)->value().toInt();
      if (v < 1 || v > 65535) { req->send(200, "application/json", "{\"ok\":false,\"err\":\"Некорректный порт SMTP\"}"); return; }
      c.smtpPort = (uint16_t)v;
    }

    char tgToken[sizeof(c.tgToken)] = "", smtpPass[sizeof(c.smtpPass)] = "";
    bool lenOk = copyParam(req, "tgToken",  tgToken,    sizeof(tgToken))
              && copyParam(req, "tgChatId", c.tgChatId, sizeof(c.tgChatId))
              && copyParam(req, "smtpHost", c.smtpHost, sizeof(c.smtpHost))
              && copyParam(req, "smtpUser", c.smtpUser, sizeof(c.smtpUser))
              && copyParam(req, "smtpPass", smtpPass,   sizeof(smtpPass))
              && copyParam(req, "mailTo",   c.mailTo,   sizeof(c.mailTo));
    if (!lenOk) { req->send(200, "application/json", "{\"ok\":false,\"err\":\"Слишком длинное значение в настройках уведомлений\"}"); return; }
    if (tgToken[0])  strcpy(c.tgToken,  tgToken);
    if (smtpPass[0]) strcpy(c.smtpPass, smtpPass);

    if (c.tempMin >= c.tempMax || c.tempMin < -40 || c.tempMax > 80) {
      req->send(200, "application/json", "{\"ok\":false,\"err\":\"Границы температуры: от -40 до 80 °C, минимум меньше максимума\"}"); return;
    }
    if (c.humMin >= c.humMax || c.humMin < 0 || c.humMax > 100) {
      req->send(200, "application/json", "{\"ok\":false,\"err\":\"Границы влажности: от 0 до 100 %, минимум меньше максимума\"}"); return;
    }

    if (MUTEX_TAKE() != pdTRUE) { req->send(200, "application/json", "{\"ok\":false,\"err\":\"Устройство занято, повторите попытку\"}"); return; }
    notifyCfg = c;
    MUTEX_GIVE();
    saveNotifySettings(c);
    req->send(200, "application/json", "{\"ok\":true}");
  });

  // POST /api/notify/test — ставит тестовую отправку в очередь (выполняется в loop)
  server.on("/api/notify/test", HTTP_POST, [](AsyncWebServerRequest* req) {
    blinkTx();
    if (!isAuthorized(req)) { req->send(403, "application/json", "{\"error\":\"forbidden\"}"); return; }
    const char* ch = req->hasParam("ch", true) ? req->getParam("ch", true)->value().c_str() : "";
    uint8_t chan = strcmp(ch, "tg") == 0 ? NOTIFY_CH_TG : strcmp(ch, "mail") == 0 ? NOTIFY_CH_MAIL : NOTIFY_CH_NONE;
    if (chan == NOTIFY_CH_NONE) { req->send(200, "application/json", "{\"ok\":false,\"err\":\"unknown channel\"}"); return; }
    if (notifyTestState == TEST_PENDING) { req->send(200, "application/json", "{\"ok\":false,\"err\":\"Предыдущая отправка ещё выполняется\"}"); return; }
    notifyTestState = TEST_PENDING;
    notifyTestReq   = chan;
    req->send(200, "application/json", "{\"ok\":true}");
  });

  // GET /api/notify/status — результат тестовой отправки
  server.on("/api/notify/status", HTTP_GET, [](AsyncWebServerRequest* req) {
    blinkTx();
    if (!isAuthorized(req)) { req->send(403, "application/json", "{\"error\":\"forbidden\"}"); return; }
    static const char* names[] = {"idle", "pending", "ok", "error"};
    char msg[sizeof(notifyTestMsg) * 2] = "";
    if (MUTEX_TAKE() == pdTRUE) {
      jsonEscape(msg, sizeof(msg), notifyTestMsg);
      MUTEX_GIVE();
    }
    char buf[sizeof(msg) + 48];
    snprintf(buf, sizeof(buf), "{\"state\":\"%s\",\"msg\":\"%s\"}", names[notifyTestState], msg);
    req->send(200, "application/json", buf);
  });

  // POST /api/device/toggle
  server.on("/api/device/toggle", HTTP_POST, [](AsyncWebServerRequest* req) {
    blinkTx();
    if (!isAuthorized(req)) { req->send(403, "application/json", "{\"error\":\"forbidden\"}"); return; }
    if (!req->hasParam("id", true)) { req->send(200, "application/json", "{\"ok\":false}"); return; }

    const int id = req->getParam("id", true)->value().toInt();
    if (MUTEX_TAKE() != pdTRUE) { req->send(200, "application/json", "{\"ok\":false,\"err\":\"Устройство занято, повторите попытку\"}"); return; }
    if (id < 0 || id >= MAX_DEVICES || !devices[id].used) {
      MUTEX_GIVE();
      req->send(200, "application/json", "{\"ok\":false,\"err\":\"not found\"}"); return;
    }
    devApplyState_locked(id, !devices[id].state);   // триггеры при этом не трогаем: ручное переключение действует до следующего срабатывания
    const Device dSave = devices[id];
    MUTEX_GIVE();
    persistDevice(id, dSave, nullptr);
    req->send(200, "application/json", "{\"ok\":true}");
  });

  server.onNotFound([](AsyncWebServerRequest* req) {
    req->send(404, "text/plain", "Not found");
  });

  server.begin();
  Serial.println("[HTTP] Сервер запущен.");
}

static void processSerialCommand(char* cmd) {
  // trim in-place
  int len = strlen(cmd);
  while (len > 0 && (cmd[len-1] == ' ' || cmd[len-1] == '\r' || cmd[len-1] == '\n')) cmd[--len] = 0;
  char* start = cmd;
  while (*start == ' ') start++;
  if (*start == 0) return;

  if (serialState == STATE_IDLE) {
    if (strcasecmp(start, "help") == 0) {
      Serial.println("\n=== Доступные команды ===");
      Serial.println("  wifi     - Настройка подключения к WiFi");
      Serial.println("  password - Изменение пароля администратора");
      Serial.println("  status   - Текущий статус системы");
      Serial.println("  help     - Показать это сообщение");
    } else if (strcasecmp(start, "wifi") == 0) {
      Serial.println("\n[WiFi] Введите SSID сети:");
      serialState = STATE_WIFI_SSID;
    } else if (strcasecmp(start, "password") == 0) {
      Serial.println("\n[Admin] Введите новый пароль администратора (от 4 до 32 символов):");
      serialState = STATE_ADMIN_PASS;
    } else if (strcasecmp(start, "status") == 0) {
      Serial.println("\n=== Статус системы ===");
      Serial.printf("  WiFi SSID: %s\n", WiFi.SSID().c_str());
      Serial.printf("  IP адрес: %s\n", WiFi.localIP().toString().c_str());
      Serial.printf("  WiFi статус: %s\n", WiFi.status() == WL_CONNECTED ? "Подключен" : "Отключен");
      Serial.printf("  Реконнектов: %d, хард-реинитов: %d\n", wifiReconnectCount, hardReinitCount);
      Serial.printf("  Таймаутов мьютекса: %lu\n", (unsigned long)mutexTimeoutCount);
      if (WiFi.status() != WL_CONNECTED && wifiDisconnectedSince > 0) {
        Serial.printf("  Нет связи: %lu сек\n", (millis() - wifiDisconnectedSince) / 1000UL);
      }
      Serial.printf("  API: %s, пароль %s\n", apiEnabled ? "включён" : "выключен", apiPassword[0] ? "задан" : "не задан");
      Serial.printf("  Температура: %.1f °C\n", curTemp);
      Serial.printf("  Влажность: %.1f %%\n", curHum);
      float vBat = filteredBatVolts;  // читаем из основного потока, гонки нет
      if (vBat >= 0.5f) {
        Serial.printf("  Батарея: %.2f В\n", vBat);
      } else {
        Serial.println("  Батарея: нет сигнала");
      }
    } else {
      Serial.println("Неизвестная команда. Введите 'help' для списка команд.");
    }
  } else if (serialState == STATE_WIFI_SSID) {
    strncpy(newSsid, start, sizeof(newSsid) - 1);
    newSsid[sizeof(newSsid) - 1] = 0;
    Serial.println("[WiFi] Введите пароль сети:");
    serialState = STATE_WIFI_PASS;
  } else if (serialState == STATE_WIFI_PASS) {
    strncpy(newPass, start, sizeof(newPass) - 1);
    newPass[sizeof(newPass) - 1] = 0;
    Serial.printf("[WiFi] Подключение к '%s' с паролем '%s'...\n", newSsid, newPass);

    strncpy(wifiSSID,     newSsid, sizeof(wifiSSID)     - 1); wifiSSID[sizeof(wifiSSID)-1] = 0;
    strncpy(wifiPassword, newPass, sizeof(wifiPassword) - 1); wifiPassword[sizeof(wifiPassword)-1] = 0;
    saveSettings();

    // Переподключаемся
    WiFi.disconnect();
    applyIpConfig();
    WiFi.begin(wifiSSID, wifiPassword);

    // Сбрасываем счетчик попыток подключения
    wifiAttemptCount = 1;
    lastWifiAttemptTime = millis();

    serialState = STATE_IDLE;
  } else if (serialState == STATE_ADMIN_PASS) {
    int plen = strlen(start);
    if (plen < 4 || plen > 32) {
      Serial.println("[Ошибка] Пароль должен быть от 4 до 32 символов. Введите заново:");
    } else {
      strncpy(adminPassword, start, sizeof(adminPassword) - 1);
      adminPassword[sizeof(adminPassword) - 1] = 0;
      saveSettings();
      Serial.println("[Admin] Пароль администратора успешно изменен!");
      serialState = STATE_IDLE;
    }
  }
}

// ════════════════════════════════════════════════════════
//  ▸ loop
// ════════════════════════════════════════════════════════
void loop() {
  const unsigned long now = millis();

  // 1. LED TX
  if (ledTxOffAt > 0 && now >= ledTxOffAt) {
    digitalWrite(LED_TX, LOW);
    ledTxOffAt = 0;
  }

  // 2. Опрос DHT (раз в 50 с, чаще — если период точек короче 100 с) с 3 попытками чтения; применяем TEMP_OFFSET
  static unsigned long lastDht = 0;
  static bool firstDhtRead = true;
  if (firstDhtRead || now - lastDht >= dhtReadIntervalMs()) {
    firstDhtRead = false;
    lastDht = now;
    float t = NAN;
    float h = NAN;
    bool success = false;
    
    for (int attempt = 1; attempt <= 3; attempt++) {
      if (readDHT22(t, h)) {
        success = true;
        break;
      }
      Serial.printf("[Sensor] Попытка %d чтения DHT22 не удалась\n", attempt);
      if (attempt < 3) {
        // Неблокирующая пауза 2 с: уступаем CPU, не блокируем TWDT
        unsigned long pauseStart = millis();
        while (millis() - pauseStart < 2000UL) {
          delay(1);
        }
      }
    }
    
    if (success) {
      t += tempOffset;   // ← калибровка
      lastDhtReadFailed = false;
      lastDhtSuccessTime = millis();
      dhtSuccessValid = true;
      if (MUTEX_TAKE() == pdTRUE) {
        curTemp = t;
        curHum  = h;
        addSampleToSlot(t, h);
        MUTEX_GIVE();
      }
      runSensorTriggers(t, h);   // реле реагируют сразу, до (блокирующей) отправки уведомлений
      checkAlerts(t, h);
    } else {
      lastDhtReadFailed = true;
      pushError("Ошибка чтения датчика DHT22!");
      Serial.println("[Sensor] Ошибка чтения DHT22: все 3 попытки завершились неудачей");
    }
  }

  // 3. Окна истории (длительность окна = период из настроек)
  static unsigned long lastSlotOpen = 0;
  static bool          ntpSynced    = false;
  if (histResetReq) {   // период сменили в кабинете: чистим историю и начинаем новое окно
    if (MUTEX_TAKE() == pdTRUE) {
      histResetReq = false;
      initHistory();
      if (ntpSynced) { time_t t; time(&t); openNewSlot(t); lastSlotOpen = now; }
      MUTEX_GIVE();
      Serial.printf("[History] Период изменён: %lu с. История очищена.\n", (unsigned long)histPeriodSec);
    }
  }
  const unsigned long slotMs = (unsigned long)histPeriodSec * 1000UL;
  if (!ntpSynced) {
    time_t t; time(&t);
    if (t > 1704067200UL) {
      ntpSynced = true; lastSlotOpen = now;
      if (MUTEX_TAKE() == pdTRUE) { openNewSlot(t); MUTEX_GIVE(); }
      devStampOnSince();   // устройствам, включённым до синхронизации времени, ставим начало отрезка
      Serial.println("[History] Первое окно открыто.");
    }
  } else if (now - lastSlotOpen >= slotMs) {
    lastSlotOpen += slotMs;
    time_t t; time(&t);
    if (MUTEX_TAKE() == pdTRUE) { closeCurrentSlot(); openNewSlot(t); MUTEX_GIVE(); }
  }

  // 3a. Триггеры устройств по времени суток — проверка раз в секунду
  static unsigned long lastTimeTrig = 0;
  if (now - lastTimeTrig >= 1000) {
    lastTimeTrig = now;
    runTimeTriggers();
  }

  // 4. Опрос батареи раз в 60 сек
  static unsigned long lastBatteryRead = 0;
  if (filteredBatVolts < 0.0f || now - lastBatteryRead >= 60000) {
    lastBatteryRead = now;
    float v = getBatteryVoltage();
    // Атомарно обновляем под мьютексом, чтобы исключить гонку с HTTP-задачей
    if (MUTEX_TAKE() == pdTRUE) {
      filteredBatVolts = v;
      MUTEX_GIVE();
    }
  }

  // 5. WiFi Reconnection & status LED
  if (WiFi.status() == WL_CONNECTED) {
    // Сбрасываем таймер отключения при успешном коннекте
    wifiDisconnectedSince = 0;

    if (!wasConnected) {
      wasConnected = true;
      wifiReconnectCount++;
      Serial.printf("[WiFi] Реконнект зафиксирован. Всего реконнектов: %d\n", wifiReconnectCount);
    }
    if (wifiAttemptCount > 0) {
      Serial.println("\n[WiFi] Подключено!");
      Serial.printf("[WiFi] IP: %s\n", WiFi.localIP().toString().c_str());
      wifiAttemptCount = 0;
      lastWifiAttemptTime = 0;
    }

    // mDNS: запускаем после подключения, перезапускаем при смене имени
    if (mdnsRestartReq) { mdnsRestartReq = false; mdnsRunning = false; lastMdnsTry = 0; }
    if (!mdnsRunning && (lastMdnsTry == 0 || now - lastMdnsTry >= 30000UL)) {
      startMdns();   // при неудаче сам выставит lastMdnsTry — повтор не чаще раза в 30 с
    }

    // LED WiFi (if enabled)
    static unsigned long lastLed = 0;
    if (now - lastLed >= 1000) {
      lastLed = now;
      digitalWrite(LED_WIFI, ledWifiEn ? HIGH : LOW);
    }
  } else {
    mdnsRunning = false;   // после реконнекта (возможно, с новым IP) mDNS стартует заново
    // Фиксируем момент начала отключения
    if (wasConnected) {
      wasConnected = false;
      wifiDisconnectedSince = now;
      pushError("Потеряно соединение с WiFi!");
    }
    if (wifiDisconnectedSince == 0) {
      wifiDisconnectedSince = now;   // инициализация при старте без связи
    }

    // ── Хардовый реинит WiFi-стека ──────────────────────
    // Если обычные WiFi.begin() не помогают дольше WIFI_HARD_REINIT_MS,
    // сбрасываем весь стек: disconnect(true) очищает внутренние структуры
    // драйвера, после чего WiFi.begin() стартует с чистого листа.
    unsigned long disconnectedFor = now - wifiDisconnectedSince;
    bool hardReinitDue =
        (disconnectedFor >= WIFI_HARD_REINIT_MS) &&
        (lastHardReinitTime == 0 ||
         now - lastHardReinitTime >= WIFI_HARD_REINIT_INTERVAL_MS);

    if (hardReinitDue) {
      hardReinitCount++;
      lastHardReinitTime    = now;
      lastWifiAttemptTime   = now;   // не даём мягкому реконнекту сразу перебить
      wifiAttemptCount      = 1;

      Serial.printf("\n[WiFi] ХАРД-РЕИНИТ #%d — нет связи %lu сек, сброс стека...\n",
                    hardReinitCount, disconnectedFor / 1000UL);

      // Полный сброс: wifiOff убирает и внутренние структуры драйвера
      WiFi.disconnect(true /*wifioff*/);
      delay(200);                    // даём стеку время освободить ресурсы
      WiFi.mode(WIFI_STA);
      delay(100);
      applyIpConfig();
      WiFi.begin(wifiSSID, wifiPassword);

      pushError("WiFi: выполнен хардовый реинит стека.");
      Serial.println("[WiFi] Хард-реинит выполнен, ожидаем подключения...");

    } else {
      // Обычный мягкий реконнект: раз в 10 с (первые 6 попыток), затем раз в 60 с
      unsigned long interval = (wifiAttemptCount < 6) ? 10000UL : 60000UL;
      if (lastWifiAttemptTime == 0 || now - lastWifiAttemptTime >= interval) {
        wifiAttemptCount++;
        lastWifiAttemptTime = now;
        Serial.printf("\n[WiFi] Попытка подключения %d... (SSID: %s, нет связи %lu сек)\n",
                      wifiAttemptCount, wifiSSID, disconnectedFor / 1000UL);
        WiFi.disconnect();
        applyIpConfig();
        WiFi.begin(wifiSSID, wifiPassword);
      }
    }
    // ────────────────────────────────────────────────────

    static unsigned long lastLed = 0;
    if (now - lastLed >= 1000) {
      lastLed = now;
      digitalWrite(LED_WIFI, LOW);
    }
  }

  // 6. Чтение и парсинг команд из Serial (кабель)
  while (Serial.available() > 0) {
    char c = Serial.read();
    lastSerialTime = now;
    if (c == '\n' || c == '\r') {
      if (serialInputBuffer[0] != 0) {
        processSerialCommand(serialInputBuffer);
        serialInputBuffer[0] = 0;
      }
    } else {
      int slen = strlen(serialInputBuffer);
      if (slen < 128) {
        serialInputBuffer[slen]     = c;
        serialInputBuffer[slen + 1] = 0;
      }
    }
  }

  // Сброс состояния Serial при неактивности (таймаут 1 минута)
  if (serialState != STATE_IDLE && now - lastSerialTime > 60000) {
    Serial.println("\n[Serial] Тайм-аут настройки. Возврат в обычный режим.");
    serialState = STATE_IDLE;
    serialInputBuffer[0] = 0;
  }

  // 7. Тестовая отправка уведомления, запрошенная из веб-интерфейса
  processNotifyTest();

  // 8. Уступаем CPU (TWDT)
  delay(1);
}
