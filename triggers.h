#pragma once
// ════════════════════════════════════════════════════════
//  Триггеры устройств: структуры, проверка условий, разбор строки с формы.
//  Файл не зависит от Arduino/ESP-IDF — логику можно прогнать юнит-тестами на ПК.
// ════════════════════════════════════════════════════════
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define MAX_TRIGGERS 8

enum TrigKind : uint8_t {
  TRG_NONE = 0,
  TRG_TEMP = 1,   // по температуре
  TRG_HUM  = 2,   // по влажности
  TRG_TIME = 3    // по времени суток (и дням недели)
};

// Один триггер: «когда <условие> — <включить/выключить> устройство»
struct Trigger {
  uint8_t kind;    // TrigKind
  uint8_t action;  // 1 — включить, 0 — выключить
  uint8_t cmp;     // TEMP/HUM: 0 — значение <= порога, 1 — значение >= порога
  uint8_t days;    // TIME: маска дней недели, бит 0 = воскресенье (как tm_wday), бит 6 = суббота
  int16_t value;   // TEMP/HUM: порог в десятых долях (25.5 °C → 255); TIME: минута суток 0..1439
};

// Гистерезис «возврата» условия (в десятых долей): после срабатывания триггер сможет
// сработать снова, только когда значение отойдёт от порога на эту величину.
// Он защищает реле от «дребезга» при шуме датчика у самой границы.
#define TRIG_TEMP_HYST_T  5     // 0.5 °C
#define TRIG_HUM_HYST_T   20    // 2.0 %

#define TRIG_TEMP_MIN_T   (-400)
#define TRIG_TEMP_MAX_T   800
#define TRIG_HUM_MIN_T    0
#define TRIG_HUM_MAX_T    1000

// Проверка одного триггера. nullptr — всё в порядке, иначе текст ошибки для интерфейса.
static inline const char* trigValidate(const Trigger& t) {
  if (t.action > 1) return "Триггер: действие должно быть «включить» или «выключить»";
  switch (t.kind) {
    case TRG_TEMP:
      if (t.cmp > 1) return "Триггер: неверное условие сравнения";
      if (t.value < TRIG_TEMP_MIN_T || t.value > TRIG_TEMP_MAX_T) return "Температура в триггере: от -40 до 80 °C";
      return nullptr;
    case TRG_HUM:
      if (t.cmp > 1) return "Триггер: неверное условие сравнения";
      if (t.value < TRIG_HUM_MIN_T || t.value > TRIG_HUM_MAX_T) return "Влажность в триггере: от 0 до 100 %";
      return nullptr;
    case TRG_TIME:
      if (t.value < 0 || t.value > 1439) return "Время в триггере: от 00:00 до 23:59";
      if ((t.days & 0x7F) == 0 || (t.days & 0x80)) return "Триггер по времени: выберите хотя бы один день недели";
      return nullptr;
    default:
      return "Триггер: неизвестный тип";
  }
}

// Приводит неиспользуемые поля к нулю, чтобы в NVS и в JSON не было «мусора».
static inline void trigNormalize(Trigger& t) {
  if (t.kind == TRG_TIME) t.cmp = 0;
  else                    t.days = 0;
}

// Состояние условия порогового триггера: -1 — ещё не вычислялось, 0 — не выполнено, 1 — выполнено.
// vt — текущее значение в десятых долей. Триггер срабатывает на переходе в «выполнено»
// (prev != 1 → 1), поэтому ручное переключение реле не перебивается на каждом замере.
static inline int8_t trigEvalThreshold(const Trigger& t, int vt, int8_t prev) {
  const int hyst = (t.kind == TRG_TEMP) ? TRIG_TEMP_HYST_T : TRIG_HUM_HYST_T;
  if (t.cmp == 0) {                       // значение <= порога
    if (vt <= t.value) return 1;
    if (prev == 1 && vt <= t.value + hyst) return 1;
  } else {                                // значение >= порога
    if (vt >= t.value) return 1;
    if (prev == 1 && vt >= t.value - hyst) return 1;
  }
  return 0;
}

// Наступило ли время срабатывания триггера по времени (minuteOfDay 0..1439, wday 0..6, 0 = воскресенье)
static inline bool trigTimeDue(const Trigger& t, int minuteOfDay, int wday) {
  return t.kind == TRG_TIME && t.value == minuteOfDay && (t.days & (1 << wday)) != 0;
}

// ── Разбор строки с веб-формы ───────────────────────────
// Формат: "kind,action,cmp,value,days;kind,action,cmp,value,days;..."
// Пустая строка — триггеров нет. Возвращает nullptr или текст ошибки; n — число разобранных триггеров.
static inline const char* trigParseList(const char* s, Trigger* out, int& n) {
  n = 0;
  if (!s) return nullptr;
  while (*s == ' ') s++;
  if (*s == 0) return nullptr;
  if (strlen(s) > 256) return "Слишком длинный список триггеров";

  const char* p = s;
  while (*p) {
    long f[5];
    for (int i = 0; i < 5; i++) {
      char* e = nullptr;
      f[i] = strtol(p, &e, 10);
      if (e == p) return "Некорректный формат списка триггеров";
      p = e;
      const char sep = (i < 4) ? ',' : ';';
      if (i < 4) {
        if (*p != sep) return "Некорректный формат списка триггеров";
        p++;
      } else {
        if (*p == ';') p++;
        else if (*p != 0) return "Некорректный формат списка триггеров";
      }
    }
    if (n >= MAX_TRIGGERS) return "Слишком много триггеров (максимум 8)";
    if (f[0] < 0 || f[0] > 255 || f[1] < 0 || f[1] > 255 || f[2] < 0 || f[2] > 255 ||
        f[3] < -32768 || f[3] > 32767 || f[4] < 0 || f[4] > 255)
      return "Некорректные значения триггера";
    Trigger t;
    t.kind = (uint8_t)f[0]; t.action = (uint8_t)f[1]; t.cmp = (uint8_t)f[2];
    t.value = (int16_t)f[3]; t.days = (uint8_t)f[4];
    const char* err = trigValidate(t);
    if (err) return err;
    trigNormalize(t);
    out[n++] = t;
    while (*p == ' ') p++;
  }
  return nullptr;
}
