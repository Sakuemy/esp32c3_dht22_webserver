#pragma once
#include <pgmspace.h>

// ════════════════════════════════════════════════════════
//  ▸ HTML главной страницы
// ════════════════════════════════════════════════════════
static const char HTML_MAIN[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="ru">
<head>
<meta charset="UTF-8">
<script>document.documentElement.style.fontSize=(localStorage.getItem('fontSize')||'16')+'px';</script>
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32-C3 Monitor</title>
<style>
*{box-sizing:border-box;margin:0;padding:0}
html,body{width:100%;height:100%;overflow:hidden;background:#0f172a;color:#e2e8f0;font-family:system-ui,sans-serif}
body{display:flex;flex-direction:column;padding:10px;gap:8px}
.hdr{display:flex;align-items:center;justify-content:space-between;flex-shrink:0}
.logo{font-size:1.1rem;font-weight:700;color:#7dd3fc}
.hdr-r{display:flex;align-items:center;justify-content:flex-end;flex-wrap:wrap;gap:6px 14px;font-size:.82rem;color:#94a3b8}
#clock{font-variant-numeric:tabular-nums}
.dot{width:10px;height:10px;border-radius:50%;display:inline-block;margin-right:4px;vertical-align:middle}
.on-dot{background:#22c55e;box-shadow:0 0 6px #22c55e}
.off-dot{background:#ef4444;box-shadow:0 0 6px #ef4444}
#stTxt.on{color:#22c55e} #stTxt.off{color:#ef4444}
a.admin-link{color:#7dd3fc;text-decoration:none;font-size:.78rem;border:1px solid #334155;padding:2px 8px;border-radius:5px}
a.admin-link:hover{background:#1e3a5f}
.cards{display:flex;gap:8px;flex-shrink:0}
.card{flex:1;background:#1e293b;border-radius:10px;padding:10px 14px;border:1px solid #334155}
.card-lbl{font-size:.72rem;color:#64748b;text-transform:uppercase;letter-spacing:.05em}
.card-val{font-size:2rem;font-weight:700;margin-top:2px}
.card-val.temp{color:#fb923c} .card-val.hum{color:#38bdf8}
.chart-box{flex:1;background:#1e293b;border-radius:10px;border:1px solid #334155;padding:10px;min-height:0;display:flex;flex-direction:column;position:relative}
.chart-ttl{font-size:.75rem;color:#64748b;margin-bottom:4px;flex-shrink:0}
canvas{flex:1;width:100%!important;min-height:0;display:block;cursor:crosshair}
#tip{position:absolute;background:#1e3a5f;border:1px solid #38bdf8;border-radius:6px;padding:5px 9px;font-size:.78rem;pointer-events:none;display:none;white-space:nowrap;color:#e2e8f0;z-index:10}
</style>
</head>
<body>
<div class="hdr">
  <span class="logo" id="siteLogo">ESP32-C3 Monitor</span>
  <div class="hdr-r">
    <div id="bat-container" style="display:flex;align-items:center;gap:6px;font-size:.82rem;color:#94a3b8">
      <svg id="bat-svg" width="22" height="12" viewBox="0 0 22 12" fill="none" xmlns="http://www.w3.org/2000/svg" style="vertical-align:middle">
        <rect x="0.75" y="0.75" width="17.5" height="10.5" rx="1.75" stroke="#94a3b8" stroke-width="1.5"/>
        <path d="M20 4V8" stroke="#94a3b8" stroke-width="1.5" stroke-linecap="round"/>
        <rect id="bat-fill" x="2.5" y="2.5" width="14" height="7" rx="0.75" fill="#22c55e"/>
        <line id="bat-cross" x1="1" y1="11" x2="20" y2="1" stroke="#ef4444" stroke-width="1.5" style="display:none;"/>
      </svg>
      <span id="bat-text">--% (--.-- В)</span>
    </div>
    <span id="ram-text" title="Свободно / всего внутренней оперативной памяти (heap)">ОЗУ: -- из -- КБ</span>
    <span id="clock">--:--:--</span>
    <span id="uptime" style="font-size:.82rem;color:#64748b">Аптайм: --</span>
    <span><span class="dot off-dot" id="stDot"></span><span id="stTxt" class="off">Offline</span></span>
    <a class="admin-link" href="/admin">Кабинет</a>
  </div>
</div>
<div class="cards">
  <div class="card"><div class="card-lbl">Температура</div><div class="card-val temp" id="tV">--.- °C</div></div>
  <div class="card"><div class="card-lbl">Влажность</div><div class="card-val hum" id="hV">--.- %</div></div>
</div>
<div class="chart-box">
  <div class="chart-ttl" id="chartTtl">Температура и влажность</div>
  <canvas id="chart"></canvas>
  <div id="tip"></div>
</div>
<!-- Контейнер для всплывающих уведомлений -->
<div id="toast-container" style="position:fixed;bottom:20px;right:20px;display:flex;flex-direction:column;gap:8px;z-index:9999;pointer-events:none;"></div>
<script>
// Функция всплывающих уведомлений
function showToast(msg, type = 'error') {
  const container = document.getElementById('toast-container');
  const toast = document.createElement('div');
  toast.style.pointerEvents = 'auto';
  toast.style.padding = '10px 16px';
  toast.style.borderRadius = '8px';
  toast.style.fontSize = '0.85rem';
  toast.style.color = '#fff';
  toast.style.boxShadow = '0 4px 12px rgba(0,0,0,0.4)';
  toast.style.display = 'flex';
  toast.style.alignItems = 'center';
  toast.style.gap = '8px';
  toast.style.opacity = '0';
  toast.style.transform = 'translateY(15px)';
  toast.style.transition = 'all 0.3s ease';
  toast.style.fontFamily = 'system-ui, sans-serif';
  
  if (type === 'error') {
    toast.style.background = '#7f1d1d';
    toast.style.border = '1px solid #ef4444';
  } else if (type === 'warning') {
    toast.style.background = '#78350f';
    toast.style.border = '1px solid #f59e0b';
  } else {
    toast.style.background = '#14532d';
    toast.style.border = '1px solid #22c55e';
  }

  const content = document.createElement('span');
  content.innerHTML = (type === 'error' || type === 'warning' ? '⚠️ ' : '✅ ') + msg;
  toast.appendChild(content);

  const closeBtn = document.createElement('span');
  closeBtn.innerHTML = '&times;';
  closeBtn.style.cursor = 'pointer';
  closeBtn.style.marginLeft = '12px';
  closeBtn.style.fontWeight = 'bold';
  closeBtn.style.fontSize = '1.2rem';
  closeBtn.style.lineHeight = '1';
  closeBtn.style.opacity = '0.7';
  closeBtn.style.transition = 'opacity 0.2s';
  closeBtn.onmouseover = () => closeBtn.style.opacity = '1';
  closeBtn.onmouseout = () => closeBtn.style.opacity = '0.7';
  closeBtn.onclick = () => {
    toast.style.opacity = '0';
    toast.style.transform = 'translateY(-15px)';
    setTimeout(() => toast.remove(), 300);
  };
  toast.appendChild(closeBtn);
  
  container.appendChild(toast);
  setTimeout(() => {
    toast.style.opacity = '1';
    toast.style.transform = 'translateY(0)';
  }, 10);
  
  if (type !== 'error') {
    setTimeout(() => {
      toast.style.opacity = '0';
      toast.style.transform = 'translateY(-15px)';
      setTimeout(() => toast.remove(), 300);
    }, 6000);
  }
}

(function(){
  const cv=document.getElementById('chart'),ctx=cv.getContext('2d'),tip=document.getElementById('tip');
  const DPR=window.devicePixelRatio||1;
  // devs: [{id,name,color,segs:[{s,e,open}]}] — отрезки «устройство включено» (время unix, e — конец; open — включено до сих пор)
  let data={step:60,times:[],temp:[],hum:[],devs:[]};
  // Параметры последней отрисовки: нужны tooltip'у и поиску отрезка под курсором
  let lastDraw={N:0,PL:0,PW:0,PT:0,PH:0,CW:0,CH:0,laneH:0,laneGap:0,lanes:[]};
  // Индекс точки под курсором (-1 — нет) и отрезок устройства под курсором ({di,si}), для подсветки на графике
  let hoverIdx=-1,hoverSeg=null;
  const escHtml=s=>String(s).replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;').replace(/"/g,'&quot;');
  function hideTip(){
    tip.style.display='none';
    if(hoverIdx!==-1||hoverSeg){hoverIdx=-1;hoverSeg=null;draw();}
  }
  // Скруглённый прямоугольник (ctx.roundRect есть не во всех браузерах)
  function rr(x,y,w,h,r){
    r=Math.max(0,Math.min(r,w/2,h/2));
    ctx.beginPath();ctx.moveTo(x+r,y);
    ctx.arcTo(x+w,y,x+w,y+h,r);ctx.arcTo(x+w,y+h,x,y+h,r);
    ctx.arcTo(x,y+h,x,y,r);ctx.arcTo(x,y,x+w,y,r);ctx.closePath();
  }
  function fmtFull(ts){
    const d=new Date(ts*1000);
    return p2(d.getDate())+'.'+p2(d.getMonth()+1)+'.'+d.getFullYear()+' '+p2(d.getHours())+':'+p2(d.getMinutes())+':'+p2(d.getSeconds());
  }
  const shortName=s=>s.length>24?s.slice(0,23)+'…':s;

  function resize(){
    // Размер битмапа берём от реального CSS-размера canvas (а не контейнера),
    // иначе картинка растягивается и координаты мыши не совпадают с точками
    const w=cv.clientWidth,h=cv.clientHeight;
    if(!w||!h)return;
    cv.width=Math.round(w*DPR);
    cv.height=Math.round(h*DPR);
    draw();
  }

  function draw(){
    const CW=cv.width/DPR,CH=cv.height/DPR;
    ctx.setTransform(DPR,0,0,DPR,0,0);
    ctx.clearRect(0,0,CW,CH);
    lastDraw={N:0,PL:0,PW:0,PT:0,PH:0,CW:CW,CH:CH,laneH:0,laneGap:0,lanes:[]};   // пока ничего не нарисовано — tooltip не должен брать старые данные
    const TMS=data.times||[],TMP=data.temp||[],HUM=data.hum||[],N=TMS.length;
    if(N<2){
      ctx.fillStyle='#475569';ctx.font='26px system-ui';ctx.textAlign='center';
      ctx.fillText('Накапливаю данные… (нужно минимум 2 точки)',CW/2,CH/2);
      return;
    }
    const vT=TMP.filter(v=>v!==null&&!isNaN(v));
    if(!vT.length)return;
    const tMn=Math.min(...vT)-1,tMx=Math.max(...vT)+1;
    const devs=data.devs||[];

    // ── Раскладка. Сверху вниз: график, дорожки устройств, подписи оси X, легенда ──
    const PL=64,PR=64,PT=14;
    ctx.font='18px system-ui';
    // Легенда: температура, влажность и по одному элементу на устройство; при нехватке ширины переносится на новую строку
    const legend=[{t:'line',c:'#fb923c',tc:'#fb923c',label:'Температура'},{t:'line',c:'#38bdf8',tc:'#38bdf8',label:'Влажность'}];
    devs.forEach(d=>legend.push({t:'bar',c:d.color,tc:'#cbd5e1',label:shortName(d.name)}));
    let lgX=0,lgRows=1;
    const lgMax=CW-PL-10;
    legend.forEach(it=>{
      it.w=23+ctx.measureText(it.label).width+26;
      if(lgX+it.w>lgMax&&lgX>0){lgRows++;lgX=0;}
      it.x=lgX;it.r=lgRows-1;lgX+=it.w;
    });
    // Дорожки: у каждого устройства своя строка, поэтому отрезки разных устройств никогда не пересекаются.
    // Если устройств много, дорожки сжимаются (не выше ~28% высоты холста)
    const nL=devs.length;
    let laneH=11,laneGap=5;
    const maxBand=Math.max(40,CH*0.28);
    if(nL&&nL*(laneH+laneGap)>maxBand){laneH=Math.max(4,Math.floor(maxBand/nL)-2);laneGap=2;}
    const band=nL?nL*(laneH+laneGap)+4:0;
    const PB=band+26+24*lgRows;
    const PW=CW-PL-PR,PH=Math.max(40,CH-PT-PB);
    const laneY0=PT+PH+4;
    const t0=TMS[0],t1=TMS[N-1];

    const xOf=i=>PL+(i/(N-1))*PW;
    const xT=t=>PL+(t-t0)/(t1-t0)*PW;
    const yT=v=>PT+PH-((v-tMn)/(tMx-tMn))*PH;
    const yH=v=>PT+PH-(v/100)*PH;

    // Геометрия отрезков (используется и для рисования, и для поиска под курсором)
    const lanes=[];
    devs.forEach((d,di)=>{
      const L={k:di,d:d,y:laneY0+di*(laneH+laneGap),segs:[]};
      d.segs.forEach((sg,si)=>{
        if(sg.e<=t0||sg.s>sg.e)return;                 // целиком левее графика
        let x1=xT(Math.max(sg.s,t0)),x2=xT(Math.min(sg.e,t1));
        if(sg.s>=t1)x1=x2=PL+PW;                       // начался после последней точки — метка у правого края
        if(x2<x1)x2=x1;
        if(x2-x1<4){                                   // минимальная ширина: короткий отрезок должен быть виден и доступен курсору
          const m=(x1+x2)/2;x1=m-2;x2=m+2;
          if(x2>PL+PW){x2=PL+PW;x1=x2-4;}
          if(x1<PL){x1=PL;x2=PL+4;}
        }
        L.segs.push({si:si,sg:sg,x1:x1,x2:x2});
      });
      lanes.push(L);
    });
    lastDraw={N,PL,PW,PT,PH,CW,CH,laneH,laneGap,lanes};

    // Сетка
    ctx.strokeStyle='#334155';ctx.lineWidth=0.5;
    for(let g=0;g<=4;g++){const y=PT+(g/4)*PH;ctx.beginPath();ctx.moveTo(PL,y);ctx.lineTo(PL+PW,y);ctx.stroke();}

    // Разделители: день — пунктир, неделя (понедельник) — сплошная линия
    ctx.save();
    ctx.font='16px system-ui';ctx.textAlign='left';
    for(let i=1;i<N;i++){
      const ta=TMS[i-1],tb=TMS[i];
      if(tb<=ta)continue;
      const a=new Date(ta*1000);
      let m=new Date(a.getFullYear(),a.getMonth(),a.getDate()+1); // ближайшая полночь после ta
      while(m.getTime()/1000<=tb){
        const tm=m.getTime()/1000;
        const x=xOf(i-1)+(tm-ta)/(tb-ta)*(xOf(i)-xOf(i-1));
        const isWeek=m.getDay()===1; // понедельник
        ctx.beginPath();
        if(isWeek){ctx.setLineDash([]);ctx.strokeStyle='#94a3b8';ctx.lineWidth=1.5;}
        else{ctx.setLineDash([5,5]);ctx.strokeStyle='#64748b';ctx.lineWidth=1;}
        ctx.moveTo(x,PT);ctx.lineTo(x,PT+PH);ctx.stroke();
        ctx.setLineDash([]);
        ctx.fillStyle=isWeek?'#94a3b8':'#64748b';
        ctx.fillText(p2(m.getDate())+'.'+p2(m.getMonth()+1),x+4,PT+14);
        m=new Date(m.getFullYear(),m.getMonth(),m.getDate()+1);
      }
    }
    ctx.restore();

    // Ось Y слева — температура
    ctx.fillStyle='#fb923c';ctx.font='20px system-ui';ctx.textAlign='right';
    for(let g=0;g<=4;g++){
      const v=tMn+((4-g)/4)*(tMx-tMn);
      ctx.fillText(v.toFixed(1),PL-6,PT+(g/4)*PH+7);
    }
    ctx.save();ctx.fillStyle='#fb923c88';ctx.font='18px system-ui';ctx.textAlign='center';
    ctx.translate(14,PT+PH/2);ctx.rotate(-Math.PI/2);ctx.fillText('°C',0,0);ctx.restore();

    // Ось Y справа — влажность
    ctx.fillStyle='#38bdf8';ctx.textAlign='left';
    for(let g=0;g<=4;g++){
      const v=100-(g/4)*100;
      ctx.fillText(v.toFixed(0)+'%',PL+PW+7,PT+(g/4)*PH+7);
    }

    // Формат подписи оси X зависит от периода и охвата: секунды — при шаге < 1 мин, дата — при охвате от суток
    const STEP=data.step||60,spanSec=(N-1)*STEP;
    const formatTime=ts=>{
      const d=new Date(ts*1000);
      let s=p2(d.getHours())+':'+p2(d.getMinutes());
      if(STEP<60)s+=':'+p2(d.getSeconds());
      if(spanSec>=86400)s=p2(d.getDate())+'.'+p2(d.getMonth()+1)+' '+s;
      return s;
    };

    // Метки X: идём от самой новой точки влево, число меток подбираем по ширине подписи
    ctx.fillStyle='#64748b';ctx.textAlign='center';ctx.font='20px system-ui';
    const lw=ctx.measureText(formatTime(TMS[N-1])).width+24;
    const maxL=Math.max(2,Math.floor(PW/lw));
    const st=Math.max(1,Math.ceil((N-1)/(maxL-1)));
    for(let i=N-1;i>=0;i-=st)ctx.fillText(formatTime(TMS[i]),xOf(i),PT+PH+band+26);

    // Линия температуры
    ctx.strokeStyle='#fb923c';ctx.lineWidth=2.5;ctx.lineJoin='round';
    ctx.beginPath();let pen=false;
    for(let i=0;i<N;i++){
      if(TMP[i]===null||isNaN(TMP[i])){pen=false;continue;}
      pen?ctx.lineTo(xOf(i),yT(TMP[i])):ctx.moveTo(xOf(i),yT(TMP[i]));pen=true;
    }
    ctx.stroke();

    // Линия влажности
    ctx.strokeStyle='#38bdf8';ctx.lineWidth=2.5;
    ctx.beginPath();pen=false;
    for(let i=0;i<N;i++){
      if(HUM[i]===null||isNaN(HUM[i])){pen=false;continue;}
      pen?ctx.lineTo(xOf(i),yH(HUM[i])):ctx.moveTo(xOf(i),yH(HUM[i]));pen=true;
    }
    ctx.stroke();

    // Маркеры точек — только если между ними достаточно места
    const showDots=PW/(N-1)>=9;

    // Точки на кривой температуры (полые круги)
    for(let i=0;showDots&&i<N;i++){
      if(TMP[i]===null||isNaN(TMP[i]))continue;
      ctx.beginPath();ctx.arc(xOf(i),yT(TMP[i]),4.5,0,2*Math.PI);ctx.fillStyle='#fb923c';ctx.fill();
      ctx.beginPath();ctx.arc(xOf(i),yT(TMP[i]),2.5,0,2*Math.PI);ctx.fillStyle='#1e293b';ctx.fill();
    }

    // Точки на кривой влажности (полые круги)
    for(let i=0;showDots&&i<N;i++){
      if(HUM[i]===null||isNaN(HUM[i]))continue;
      ctx.beginPath();ctx.arc(xOf(i),yH(HUM[i]),4.5,0,2*Math.PI);ctx.fillStyle='#38bdf8';ctx.fill();
      ctx.beginPath();ctx.arc(xOf(i),yH(HUM[i]),2.5,0,2*Math.PI);ctx.fillStyle='#1e293b';ctx.fill();
    }

    // Подсветка точки под курсором
    if(hoverIdx>=0&&hoverIdx<N){
      const hx=xOf(hoverIdx);
      ctx.save();
      ctx.setLineDash([]);
      ctx.strokeStyle='#e2e8f0';ctx.globalAlpha=0.35;ctx.lineWidth=1;
      ctx.beginPath();ctx.moveTo(hx,PT);ctx.lineTo(hx,PT+PH);ctx.stroke();
      ctx.globalAlpha=1;
      [[TMP,yT,'#fb923c'],[HUM,yH,'#38bdf8']].forEach(([arr,yf,col])=>{
        const v=arr[hoverIdx];
        if(v===null||v===undefined||isNaN(v))return;
        const y=yf(v);
        ctx.beginPath();ctx.arc(hx,y,10,0,2*Math.PI);ctx.fillStyle=col+'44';ctx.fill();
        ctx.beginPath();ctx.arc(hx,y,6.5,0,2*Math.PI);ctx.fillStyle=col;ctx.fill();
        ctx.lineWidth=2;ctx.strokeStyle='#f8fafc';ctx.stroke();
        ctx.beginPath();ctx.arc(hx,y,2.5,0,2*Math.PI);ctx.fillStyle='#1e293b';ctx.fill();
      });
      ctx.restore();
    }

    // Дорожки устройств: серая «рельса» на всю ширину и цветные отрезки поверх неё
    ctx.save();
    lanes.forEach(L=>{
      ctx.fillStyle='rgba(148,163,184,0.10)';rr(PL,L.y,PW,laneH,laneH/2);ctx.fill();
      L.segs.forEach(g=>{
        ctx.fillStyle=L.d.color;rr(g.x1,L.y,g.x2-g.x1,laneH,laneH/2);ctx.fill();
        if(hoverSeg&&hoverSeg.di===L.k&&hoverSeg.si===g.si){ctx.strokeStyle='#f8fafc';ctx.lineWidth=1.5;ctx.stroke();}
      });
    });
    ctx.restore();

    // Легенда
    ctx.font='18px system-ui';ctx.textAlign='left';
    legend.forEach(it=>{
      const cy=CH-12-(lgRows-1-it.r)*24,x=PL+it.x;
      if(it.t==='line'){
        ctx.lineWidth=2.5;ctx.strokeStyle=it.c;ctx.beginPath();ctx.moveTo(x,cy);ctx.lineTo(x+20,cy);ctx.stroke();
      }else{
        ctx.fillStyle=it.c;rr(x,cy-5,20,10,5);ctx.fill();
      }
      ctx.fillStyle=it.tc;ctx.fillText(it.label,x+23,cy+6);
    });
  }

  // ── Tooltip при наведении ──────────────────────────────
  function placeTip(px,py,rect){
    // Позиционируем рядом с курсором, не выходя за края
    tip.style.display='block';
    const bw=tip.offsetWidth||110,bh=tip.offsetHeight||60;
    const cw=rect.width;
    // #tip позиционируется относительно .chart-box, поэтому добавляем смещение canvas внутри него
    let tx=px+14,ty=py-bh-8;
    if(tx+bw>cw)tx=px-bw-14;
    if(tx<0)tx=0;
    if(ty<0)ty=py+14;
    tx+=cv.offsetLeft;ty+=cv.offsetTop;
    tip.style.left=tx+'px';tip.style.top=ty+'px';
  }

  function segTipHtml(d,sg){
    return '<b><span style="color:'+d.color+'">●</span> Устройство «'+escHtml(d.name)+'» включено</b><br>'
      +'с '+fmtFull(sg.s)+'<br>'
      +(sg.open?'включено до сих пор':'до '+fmtFull(sg.e))+'<br>'
      +'длительность: '+fmtDur(sg.e-sg.s);
  }

  cv.addEventListener('mousemove',function(e){
    const L=lastDraw;
    if(L.N<2){hideTip();return;}
    const rect=cv.getBoundingClientRect();
    const px=e.clientX-rect.left;   // позиция мыши в CSS-пикселях canvas
    const py=e.clientY-rect.top;
    // Переводим в логические координаты рисования (на случай расхождения CSS-размера и битмапа)
    const mx=px*(L.CW/rect.width),my=py*(L.CH/rect.height);

    // 1) Курсор над отрезком включения устройства
    let hit=null;
    const ty=Math.min(2,L.laneGap/2);
    for(const ln of L.lanes){
      if(my<ln.y-ty||my>ln.y+L.laneH+ty)continue;
      for(const g of ln.segs){
        if(mx>=g.x1-2&&mx<=g.x2+2){hit={di:ln.k,si:g.si,d:ln.d,sg:g.sg};break;}
      }
      break;
    }
    if(hit){
      if(!hoverSeg||hoverSeg.di!==hit.di||hoverSeg.si!==hit.si||hoverIdx!==-1){
        hoverSeg={di:hit.di,si:hit.si};hoverIdx=-1;draw();
      }
      tip.innerHTML=segTipHtml(hit.d,hit.sg);
      placeTip(px,py,rect);
      return;
    }
    if(hoverSeg){hoverSeg=null;draw();}

    // 2) Курсор над графиком — ближайшая точка по X
    const frac=(mx-L.PL)/L.PW;
    if(frac<0||frac>1){hideTip();return;}
    const idx=Math.round(frac*(L.N-1));
    if(idx<0||idx>=L.N){hideTip();return;}
    if(hoverIdx!==idx){hoverIdx=idx;draw();}
    const T=data.temp[idx],H=data.hum[idx],ts=data.times[idx];
    const tStr=T!==null&&!isNaN(T)?T.toFixed(1)+' °C':'—';
    const hStr=H!==null&&!isNaN(H)?H.toFixed(1)+' %':'—';

    const d=new Date(ts*1000);
    const dateStr=p2(d.getDate())+'.'+p2(d.getMonth()+1)+'.'+d.getFullYear();
    const timeStr=p2(d.getHours())+':'+p2(d.getMinutes())+((data.step||60)<60?':'+p2(d.getSeconds()):'');

    // Какие устройства были включены в интервале этой точки и сколько времени
    let devHtml='';
    const we=ts+(data.step||60);
    (data.devs||[]).forEach(dv=>{
      let ov=0;
      dv.segs.forEach(sg=>{ov+=Math.max(0,Math.min(sg.e,we)-Math.max(sg.s,ts));});
      if(ov>0)devHtml+='<br><span style="color:'+dv.color+'">●</span> '+escHtml(dv.name)+' — включено '+fmtDur(ov);
    });

    tip.innerHTML='<b>'+dateStr+' '+timeStr+'</b><br>🌡 '+tStr+'<br>💧 '+hStr+devHtml;
    placeTip(px,py,rect);
  });
  cv.addEventListener('mouseleave',hideTip);

  // c = {step, last, temp[], hum[], devs[]}: время i-й точки восстанавливаем от последней, окна идут строго с шагом step.
  // now — текущее время устройства: конец отрезка у устройства, которое включено до сих пор
  window._chartUpdate=function(c,now){
    const n=(c.temp||[]).length,times=new Array(n);
    for(let i=0;i<n;i++)times[i]=c.last-(n-1-i)*c.step;
    const devs=(c.devs||[]).map(d=>({
      id:d.id,name:String(d.name),color:/^#[0-9a-f]{6}$/i.test(d.color)?d.color:'#22c55e',
      segs:(d.seg||[]).map(s=>({s:s[0],e:s[1]===0?Math.max(now,s[0]):s[1],open:s[1]===0}))
    })).filter(d=>d.segs.length);
    data={step:c.step,times:times,temp:c.temp||[],hum:c.hum||[],devs:devs};
    hoverSeg=null;   // индексы отрезков могли сместиться — подсветка пересчитается при следующем движении мыши
    draw();
  };
  window.addEventListener('resize',resize);
  resize();
})();

// Часы
const p2=n=>String(n).padStart(2,'0');
let tsOff=0;
function tick(){const d=new Date(Date.now()+tsOff);document.getElementById('clock').textContent=p2(d.getHours())+':'+p2(d.getMinutes())+':'+p2(d.getSeconds());}
setInterval(tick,1000);tick();

// Статус
let online=false;
function setSt(on){
  if(online===on)return;online=on;
  document.getElementById('stDot').className='dot '+(on?'on-dot':'off-dot');
  const t=document.getElementById('stTxt');t.className=on?'on':'off';t.textContent=on?'Online':'Offline';
}

// Форматирование аптайма
function formatUptime(sec) {
  const d = Math.floor(sec / (24 * 3600));
  sec %= (24 * 3600);
  const h = Math.floor(sec / 3600);
  sec %= 3600;
  const m = Math.floor(sec / 60);
  const s = sec % 60;
  
  let res = '';
  if (d > 0) res += d + ' д. ';
  if (d > 0 || h > 0) res += h + ' ч. ';
  if (d > 0 || h > 0 || m > 0) res += m + ' мин. ';
  res += s + ' сек.';
  return res;
}

// Длительность в виде «24 ч», «1 ч 40 мин», «3 сут. 2 ч»
function fmtDur(sec) {
  sec = Math.round(sec);
  if (sec >= 172800) {
    const d = Math.floor(sec / 86400), h = Math.round((sec % 86400) / 3600);
    return d + ' сут.' + (h ? ' ' + h + ' ч' : '');
  }
  const h = Math.floor(sec / 3600), m = Math.floor((sec % 3600) / 60), s = sec % 60;
  return [h && h + ' ч', m && m + ' мин', s && s + ' сек'].filter(Boolean).join(' ') || '0 сек';
}

// Переменные состояния для уведомлений
let lastDhtError = false;
let lastWifiReconCount = null;

// Polling с таймаутом и 3 попытками
let failedCount = 0;
let pollTmr = null;
let pollMs = 60000;      // период опроса: равен периоду точек графика, но в пределах 5…60 с
let lastLabel = null;

function poll() {
  const controller = new AbortController();
  const timeoutId = setTimeout(() => controller.abort(), 6000); // 6 секунд таймаут

  fetch('/api/data', { cache: 'no-store', signal: controller.signal })
    .then(r => r.ok ? r.json() : Promise.reject())
    .then(d => {
      clearTimeout(timeoutId);
      failedCount = 0;
      setSt(true);
      tsOff = d.unixSec * 1000 - Date.now();
      document.getElementById('tV').textContent = d.temp != null ? d.temp.toFixed(1) + ' °C' : '';
      document.getElementById('hV').textContent = d.hum != null ? d.hum.toFixed(1) + ' %' : '';
      document.getElementById('uptime').textContent = 'Аптайм: ' + formatUptime(d.uptime);

      // Подпись платы (и название вкладки) приходит в этом же ответе
      if (d.label && d.label !== lastLabel) {
        lastLabel = d.label;
        document.getElementById('siteLogo').textContent = d.label;
        document.title = d.label;
      }

      // Оперативная память: свободно из всего
      if (d.heapTotal > 0) {
        document.getElementById('ram-text').textContent =
          'ОЗУ: ' + Math.round(d.heapFree / 1024) + ' из ' + Math.round(d.heapTotal / 1024) + ' КБ';
      }
      
      // Считывание и отрисовка батареи
      const batFill = document.getElementById('bat-fill');
      const batCross = document.getElementById('bat-cross');
      const batText = document.getElementById('bat-text');
      if (d.batLevel === -1 || d.batLevel === null) {
        batFill.style.display = 'none';
        batCross.style.display = 'block';
        batText.textContent = '— (—.—— В)';
      } else {
        batFill.style.display = 'block';
        batCross.style.display = 'none';
        const w = Math.round((d.batLevel / 100) * 14);
        batFill.setAttribute('width', w);
        if (d.batLevel > 50) {
          batFill.setAttribute('fill', '#22c55e');
        } else if (d.batLevel > 20) {
          batFill.setAttribute('fill', '#eab308');
        } else {
          batFill.setAttribute('fill', '#ef4444');
        }
        batText.textContent = d.batLevel + '% (' + d.batVolts.toFixed(2) + ' В)';
      }

      // Проверка ошибок из очереди
      if (d.errors && Array.isArray(d.errors)) {
        d.errors.forEach(err => {
          showToast(err, 'error');
        });
      }

      // Проверка восстановления связи с DHT22
      if (d.dhtError !== undefined) {
        if (!d.dhtError && lastDhtError) {
          showToast('Связь с DHT22 восстановлена', 'success');
        }
        lastDhtError = d.dhtError;
      }

      // Проверка реконнектов WiFi
      if (d.wifiRecon !== undefined) {
        if (lastWifiReconCount !== null && d.wifiRecon > lastWifiReconCount) {
          showToast(`Зафиксировано переподключение к WiFi (всего: ${d.wifiRecon})`, 'warning');
        }
        lastWifiReconCount = d.wifiRecon;
      }

      const c = d.chart;
      if (c && Array.isArray(c.temp)) {
        // Ошибка отрисовки графика не должна выглядеть как потеря связи с устройством
        try {
          window._chartUpdate(c, d.unixSec);
          const n = c.temp.length;
          document.getElementById('chartTtl').textContent = n > 0
            ? 'Температура и влажность — последние ' + fmtDur(n * c.step) + ' · ' + n + ' точ. (среднее за ' + fmtDur(c.step) + ')'
            : 'Температура и влажность — среднее за ' + fmtDur(c.step);
        } catch (e) { console.error('chart', e); }
        pollMs = Math.min(60000, Math.max(5000, c.step * 1000));
      }
      scheduleNextPoll(pollMs);
    })
    .catch(() => {
      clearTimeout(timeoutId);
      failedCount++;
      if (failedCount >= 3) {
        setSt(false);
      }
      if (failedCount < 3) {
        setTimeout(poll, 1500); // Быстрая перепопытка через 1.5 сек
      } else {
        scheduleNextPoll(pollMs); // Регулярный опрос
      }
    });
}

function scheduleNextPoll(ms) {
  clearTimeout(pollTmr);
  pollTmr = setTimeout(poll, ms);
}

poll();
</script>
</body>
</html>
)rawliteral";

// ════════════════════════════════════════════════════════
//  ▸ HTML страницы входа
// ════════════════════════════════════════════════════════
static const char HTML_LOGIN[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="ru">
<head>
<meta charset="UTF-8">
<script>document.documentElement.style.fontSize=(localStorage.getItem('fontSize')||'16')+'px';</script>
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Вход — ESP32-C3</title>
<style>
*{box-sizing:border-box;margin:0;padding:0}
html,body{height:100%;background:#0f172a;color:#e2e8f0;font-family:system-ui,sans-serif;display:flex;align-items:center;justify-content:center}
.box{background:#1e293b;border:1px solid #334155;border-radius:14px;padding:32px 28px;width:320px;text-align:center}
h2{color:#7dd3fc;margin-bottom:24px;font-size:1.2rem}
input{width:100%;background:#0f172a;border:1px solid #334155;border-radius:8px;color:#e2e8f0;padding:10px 12px;font-size:1rem;margin-bottom:14px;outline:none}
input:focus{border-color:#7dd3fc}
button{width:100%;background:#2563eb;color:#fff;border:none;border-radius:8px;padding:11px;font-size:1rem;cursor:pointer}
button:hover{background:#1d4ed8}
.err{color:#ef4444;font-size:.85rem;margin-top:10px;min-height:1.2em}
.back{margin-top:16px;font-size:.8rem;color:#64748b}
.back a{color:#7dd3fc;text-decoration:none}
</style>
</head>
<body>
<div class="box">
  <h2>Личный кабинет</h2>
  <input type="password" id="pw" placeholder="Пароль" onkeydown="if(event.key==='Enter')login()">
  <button onclick="login()">Войти</button>
  <div class="err" id="err"></div>
  <div class="back"><a href="/">← На главную</a></div>
</div>
<script>
function login(){
  fetch('/api/login',{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},
    body:'pw='+encodeURIComponent(document.getElementById('pw').value)})
  .then(r=>r.json()).then(d=>{
    if(d.ok)window.location.href='/admin';
    else if(d.wait)document.getElementById('err').textContent='Слишком много попыток. Повторите через '+d.wait+' с';
    else document.getElementById('err').textContent='Неверный пароль';
  }).catch(()=>document.getElementById('err').textContent='Ошибка соединения');
}
</script>
</body>
</html>
)rawliteral";

// ════════════════════════════════════════════════════════
//  ▸ HTML личного кабинета
// ════════════════════════════════════════════════════════
static const char HTML_ADMIN[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="ru">
<head>
<meta charset="UTF-8">
<script>document.documentElement.style.fontSize=(localStorage.getItem('fontSize')||'16')+'px';</script>
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Кабинет — ESP32-C3</title>
<style>
*{box-sizing:border-box;margin:0;padding:0}
body{background:#0f172a;color:#e2e8f0;font-family:system-ui,sans-serif;padding:16px;min-height:100vh}
.hdr{display:flex;align-items:center;justify-content:space-between;margin-bottom:20px}
.hdr h1{font-size:1.1rem;color:#7dd3fc}
.hdr-r{display:flex;gap:10px}
a.btn,button.btn{display:inline-block;padding:6px 14px;border-radius:7px;border:none;cursor:pointer;font-size:.85rem;text-decoration:none}
.btn-sec{background:#1e293b;color:#94a3b8;border:1px solid #334155}.btn-sec:hover{background:#334155;color:#e2e8f0}
.btn-pri{background:#2563eb;color:#fff}.btn-pri:hover{background:#1d4ed8}
.btn-dan{background:#7f1d1d;color:#fca5a5;border:1px solid #ef4444}.btn-dan:hover{background:#991b1b}
.btn-sm{padding:4px 10px;font-size:.78rem}
table{width:100%;border-collapse:collapse;margin-top:8px}
th{text-align:left;padding:8px 10px;font-size:.75rem;color:#64748b;text-transform:uppercase;border-bottom:1px solid #334155}
td{padding:9px 10px;border-bottom:1px solid #1e293b;font-size:.9rem;vertical-align:middle}
tr:hover td{background:#1e293b}
.badge{display:inline-block;padding:2px 9px;border-radius:99px;font-size:.75rem;font-weight:600}
.badge-on{background:#14532d;color:#4ade80}
.badge-off{background:#3b0764;color:#c084fc}

/* Tabs */
.tabs-nav {display:flex;gap:10px;border-bottom:2px solid #334155;margin-bottom:20px}
.tab-btn {background:none;border:none;color:#94a3b8;font-size:1rem;font-weight:600;padding:10px 16px;cursor:pointer;border-bottom:2px solid transparent;margin-bottom:-2px;transition:all .2s ease}
.tab-btn:hover {color:#e2e8f0}
.tab-btn.active {color:#7dd3fc;border-bottom-color:#38bdf8}
.tab-content {display:none}
.tab-content.active {display:block}

/* Settings Grid */
.settings-grid {display:grid;grid-template-columns:repeat(auto-fit,minmax(280px,1fr));gap:16px;margin-bottom:20px}
.sett-card {background:#1e293b;border:1px solid #334155;border-radius:12px;padding:16px}
.sett-card h3 {color:#7dd3fc;font-size:0.95rem;margin-bottom:12px;border-bottom:1px solid #334155;padding-bottom:6px}
.sett-group {margin-bottom:12px}
.sett-group:last-child {margin-bottom:0}
.sett-group-row {margin-bottom:12px;display:flex;align-items:center}
.switch-label {display:flex;align-items:center;gap:8px;cursor:pointer;font-size:0.85rem;color:#e2e8f0;user-select:none}
.switch-label input[type=checkbox] {width:16px;height:16px;accent-color:#38bdf8;cursor:pointer}
.sett-actions {display:flex;align-items:center;gap:12px;margin-top:20px}
.sett-msg {font-size:0.85rem}
.err-msg {color:#ef4444}
.ok-msg {color:#22c55e}
.sett-row {display:flex;gap:8px}
.sett-row > div {flex:1;min-width:0}
.hint {font-size:.75rem;color:#64748b;margin-top:4px}
.test-row {display:flex;align-items:center;gap:10px;flex-wrap:wrap;margin-top:14px}

/* Модалка */
.overlay{position:fixed;inset:0;background:#00000088;display:flex;align-items:center;justify-content:center;z-index:100;display:none}
.overlay.open{display:flex}
.modal{background:#1e293b;border:1px solid #334155;border-radius:14px;padding:28px;width:340px;max-width:95vw}
.modal h3{color:#7dd3fc;margin-bottom:18px;font-size:1rem}
label{display:block;font-size:.8rem;color:#94a3b8;margin-bottom:4px;margin-top:12px}
label:first-of-type{margin-top:0}
input[type=text],input[type=number],input[type=password],select{width:100%;background:#0f172a;border:1px solid #334155;border-radius:7px;color:#e2e8f0;padding:8px 10px;font-size:.9rem;outline:none}
input:focus,select:focus{border-color:#7dd3fc}
select option{background:#1e293b}
.modal-foot{display:flex;gap:8px;margin-top:18px;justify-content:flex-end}
.empty{color:#475569;font-size:.9rem;padding:20px 10px}

/* Устройства: цвет, триггеры */
.cdot{display:inline-block;width:12px;height:12px;border-radius:50%;margin-right:8px;vertical-align:-1px;border:1px solid #ffffff33}
.acts{display:flex;gap:6px;flex-wrap:wrap}
.trg-cell{font-size:.8rem;color:#94a3b8;line-height:1.5}
.modal-wide{width:620px;max-height:92vh;overflow-y:auto}
.color-row{display:flex;align-items:center;gap:10px;flex-wrap:wrap}
input[type=color]{width:46px;height:34px;padding:2px;background:#0f172a;border:1px solid #334155;border-radius:7px;cursor:pointer}
.swatches{display:flex;gap:6px;flex-wrap:wrap}
.sw{width:22px;height:22px;border-radius:50%;border:2px solid transparent;cursor:pointer;padding:0}
.sw:hover{border-color:#e2e8f0}
.trg-head{display:flex;align-items:baseline;justify-content:space-between;gap:10px;flex-wrap:wrap;margin-top:18px;border-top:1px solid #334155;padding-top:14px}
.trg-head h4{color:#7dd3fc;font-size:.9rem}
.trg-head .hint{margin-top:0}
.trg-row{display:flex;flex-wrap:wrap;align-items:center;gap:6px;background:#0f172a;border:1px solid #334155;border-radius:8px;padding:8px;margin-top:8px}
.trg-row select,.trg-row input[type=number],.trg-row input[type=time]{width:auto;padding:5px 8px;font-size:.85rem}
.trg-row input[type=number]{width:88px}
input[type=time]{background:#0f172a;border:1px solid #334155;border-radius:7px;color:#e2e8f0;outline:none;color-scheme:dark}
.t-unit{font-size:.85rem;color:#94a3b8}
.days{display:flex;gap:4px;flex-wrap:wrap}
.day{padding:3px 7px;border-radius:6px;border:1px solid #334155;background:#1e293b;color:#94a3b8;font-size:.75rem;cursor:pointer}
.day.on{background:#2563eb;border-color:#2563eb;color:#fff}
.trg-del{margin-left:auto}
button:disabled{opacity:.5;cursor:not-allowed}
</style>
</head>
<body>
<div class="hdr">
  <h1 id="page-title">Панель управления</h1>
  <div class="hdr-r">
    <button id="btn-add-dev" class="btn btn-pri" onclick="openModal()">+ Добавить</button>
    <a class="btn btn-sec" href="/logout">Выйти</a>
    <a class="btn btn-sec" href="/">← Главная</a>
  </div>
</div>

<div class="tabs-nav">
  <button id="tab-btn-devices" class="tab-btn active" onclick="switchTab('devices')">Устройства</button>
  <button id="tab-btn-settings" class="tab-btn" onclick="switchTab('settings')">Настройки</button>
</div>

<!-- Вкладка: Устройства -->
<div id="tab-devices" class="tab-content active">
  <table id="tbl">
    <thead><tr><th>Название</th><th>GPIO</th><th>Статус</th><th>Триггеры</th><th>Действия</th></tr></thead>
    <tbody id="tbody"></tbody>
  </table>
</div>

<!-- Вкладка: Настройки -->
<div id="tab-settings" class="tab-content">
  <div class="settings-grid">
    <!-- Категория 1: Основные -->
    <div class="sett-card">
      <h3>Основные настройки</h3>
      <div class="sett-group">
        <label for="setSiteLabel">Подпись слева сверху на главной странице</label>
        <input type="text" id="setSiteLabel" maxlength="31" placeholder="ESP32-C3 Monitor">
      </div>
      <div class="sett-group">
        <label for="setfontSize">Размер шрифта интерфейса</label>
        <select id="setfontSize" onchange="changefontSize(this.value)">
          <option value="14">Мелкий (14px)</option>
          <option value="16">Средний (16px)</option>
          <option value="18">Крупный (18px)</option>
          <option value="20">Очень крупный (20px)</option>
        </select>
      </div>
      <div class="sett-group">
        <label for="setTempOffset">Коррекция датчика температуры (°C)</label>
        <input type="number" id="setTempOffset" step="0.1" placeholder="0.0">
      </div>
    </div>

    <!-- Категория: График -->
    <div class="sett-card">
      <h3>График температуры и влажности</h3>
      <div class="sett-group">
        <label for="setHistPoints">Количество точек на графике</label>
        <input type="number" id="setHistPoints" min="10" max="1400" step="1" placeholder="144" oninput="updateHistHint()">
      </div>
      <div class="sett-group">
        <label for="setHistPeriod">Период замеров (время между точками)</label>
        <div class="sett-row">
          <div style="flex:2"><input type="number" id="setHistPeriod" min="1" step="1" placeholder="10" oninput="updateHistHint()"></div>
          <div>
            <select id="setHistUnit" onchange="updateHistHint()">
              <option value="1">сек</option>
              <option value="60">мин</option>
              <option value="3600">ч</option>
            </select>
          </div>
        </div>
        <div id="histHint" class="hint"></div>
      </div>
      <div class="hint">Каждая точка — среднее по всем замерам датчика за период. Период: от 10 секунд до 24 часов, точек: от 10 до 1400. При смене периода накопленная история очищается; изменение числа точек историю не стирает. История хранится в ОЗУ и сбрасывается при перезагрузке.</div>
    </div>

    <!-- Категория Wi-Fi -->
    <div class="sett-card">
      <h3>Wi-Fi сеть</h3>
      <div class="sett-group">
        <label for="setWifiSsid">Имя сети (SSID)</label>
        <input type="text" id="setWifiSsid" maxlength="64" placeholder="MyHomeWiFi">
      </div>
      <div class="sett-group">
        <label for="setWifiPass">Пароль сети</label>
        <input type="password" id="setWifiPass" maxlength="63" placeholder="оставьте пустым, чтобы не менять">
      </div>
      <div class="sett-group">
        <label for="setIpMode">IP-адрес</label>
        <select id="setIpMode" onchange="toggleIpFields()">
          <option value="dhcp">Автоматически (DHCP)</option>
          <option value="static">Статический</option>
        </select>
      </div>
      <div id="staticIpFields" style="display:none">
        <div class="sett-group">
          <label for="setIpAddr">IP-адрес устройства</label>
          <input type="text" id="setIpAddr" placeholder="192.168.1.50">
        </div>
        <div class="sett-group">
          <label for="setIpGw">Шлюз</label>
          <input type="text" id="setIpGw" placeholder="192.168.1.1">
        </div>
        <div class="sett-group">
          <label for="setIpMask">Маска подсети</label>
          <input type="text" id="setIpMask" placeholder="255.255.255.0">
        </div>
        <div class="sett-group sett-row">
          <div><label for="setIpDns1">DNS 1</label><input type="text" id="setIpDns1" placeholder="8.8.8.8"></div>
          <div><label for="setIpDns2">DNS 2 (необязательно)</label><input type="text" id="setIpDns2" placeholder="8.8.4.4"></div>
        </div>
      </div>
      <div class="sett-group">
        <label for="setHostName">Сетевое имя устройства</label>
        <input type="text" id="setHostName" maxlength="37" placeholder="webserver" autocapitalize="none" autocorrect="off" spellcheck="false" oninput="updateHostHint()">
        <div id="hostNameHint" style="font-size:.75rem;color:#64748b;margin-top:4px"></div>
      </div>
      <div id="wifiCurrentIp" style="font-size:.75rem;color:#64748b;margin-bottom:8px"></div>
      <div style="font-size:.75rem;color:#64748b;margin-top:-4px;margin-bottom:8px">
        После сохранения устройство переподключится к указанной сети. Если данные неверны, устройство станет недоступно по текущему адресу — потребуется сброс через Serial.
      </div>
      <button class="btn btn-pri" onclick="saveWifi()">Сохранить Wi-Fi</button>
      <span id="setWifiErr" class="sett-msg err-msg"></span>
      <span id="setWifiOk" class="sett-msg ok-msg"></span>
    </div>

    <!-- Категория 2: Батарея -->
    <div class="sett-card">
      <h3>Параметры батареи</h3>
      <div class="sett-group">
        <label for="setBatMax">Заряженная батарея (В)</label>
        <input type="number" id="setBatMax" step="0.05" placeholder="4.20">
      </div>
      <div class="sett-group">
        <label for="setBatMin">Разряженная батарея (В)</label>
        <input type="number" id="setBatMin" step="0.05" placeholder="3.00">
      </div>
      <div class="sett-group">
        <label for="setBatR1">Резистор R1 — верхний (Ом)</label>
        <input type="number" id="setBatR1" placeholder="230000">
      </div>
      <div class="sett-group">
        <label for="setBatR2">Резистор R2 — нижний к GND (Ом)</label>
        <input type="number" id="setBatR2" placeholder="1033000">
      </div>
      <div class="sett-group">
        <label for="setBatCalib">Калибровочный коэффициент ADC</label>
        <input type="number" id="setBatCalib" step="0.001" min="0.5" max="2.0" placeholder="1.000">
        <div style="font-size:.75rem;color:#64748b;margin-top:4px">Умножается на расчётное напряжение. Увеличьте если показания занижены, уменьшите если завышены.</div>
      </div>
    </div>

    <!-- Категория 3: Индикация -->
    <div class="sett-card">
      <h3>Индикация</h3>
      <div class="sett-group-row">
        <label class="switch-label">
          <input type="checkbox" id="setLedWifi">
          <span class="switch-text">Индикация WiFi (светодиод WiFi)</span>
        </label>
      </div>
      <div class="sett-group-row">
        <label class="switch-label">
          <input type="checkbox" id="setLedTx">
          <span class="switch-text">Индикация передачи (светодиод TX)</span>
        </label>
      </div>
    </div>

    <!-- Категория 4: Безопасность -->
    <div class="sett-card">
      <h3>Безопасность</h3>
      <div class="sett-group">
        <label for="setNewPassword">Новый пароль администратора</label>
        <input type="password" id="setNewPassword" placeholder="Оставьте пустым для сохранения текущего">
      </div>
    </div>

    <!-- Категория: API -->
    <div class="sett-card">
      <h3>API</h3>
      <div class="sett-group-row">
        <label class="switch-label">
          <input type="checkbox" id="setApiEn">
          <span class="switch-text">Включить API (имя устройства, температура, влажность, аптайм)</span>
        </label>
      </div>
      <div class="sett-group">
        <label for="setApiPw">Пароль API</label>
        <input type="password" id="setApiPw" maxlength="32" autocomplete="new-password">
      </div>
      <div class="sett-group-row" id="apiPwClearRow" style="display:none">
        <label class="switch-label">
          <input type="checkbox" id="setApiPwClear" onchange="refreshApiUi()">
          <span class="switch-text">Удалить пароль (API станет открытым)</span>
        </label>
      </div>
      <div class="hint" id="apiHint"></div>
    </div>

    <!-- Категория 5: Уведомления — границы -->
    <div class="sett-card">
      <h3>Уведомления: границы</h3>
      <div class="sett-group-row">
        <label class="switch-label">
          <input type="checkbox" id="setTempEn">
          <span class="switch-text">Контролировать температуру</span>
        </label>
      </div>
      <div class="sett-group sett-row">
        <div><label for="setTempMin">Мин. (°C)</label><input type="number" id="setTempMin" step="0.5"></div>
        <div><label for="setTempMax">Макс. (°C)</label><input type="number" id="setTempMax" step="0.5"></div>
      </div>
      <div class="sett-group-row">
        <label class="switch-label">
          <input type="checkbox" id="setHumEn">
          <span class="switch-text">Контролировать влажность</span>
        </label>
      </div>
      <div class="sett-group sett-row">
        <div><label for="setHumMin">Мин. (%)</label><input type="number" id="setHumMin" step="1" min="0" max="100"></div>
        <div><label for="setHumMax">Макс. (%)</label><input type="number" id="setHumMax" step="1" min="0" max="100"></div>
      </div>
      <div class="sett-group">
        <label for="setRepeatMin">Повторять напоминание каждые (мин)</label>
        <input type="number" id="setRepeatMin" step="1" min="0" max="1440">
        <div class="hint">0 — не повторять. Сообщение отправляется при выходе за границы и при возврате в норму.</div>
      </div>
    </div>

    <!-- Категория 6: Уведомления — Telegram -->
    <div class="sett-card">
      <h3>Уведомления: Telegram</h3>
      <div class="sett-group-row">
        <label class="switch-label">
          <input type="checkbox" id="setTgEn">
          <span class="switch-text">Отправлять в Telegram</span>
        </label>
      </div>
      <div class="sett-group">
        <label for="setTgToken">Токен бота</label>
        <input type="password" id="setTgToken" maxlength="63" autocomplete="off" placeholder="123456789:AA...">
      </div>
      <div class="sett-group">
        <label for="setTgChatId">Chat ID</label>
        <input type="text" id="setTgChatId" maxlength="39" placeholder="123456789">
        <div class="hint">Создайте бота у @BotFather и напишите ему /start. Свой Chat ID можно узнать у @userinfobot.</div>
      </div>
      <div class="test-row">
        <button class="btn btn-sec" id="btnTestTg" onclick="testNotify('tg')">Отправить тест</button>
        <span id="tgTestMsg" class="sett-msg"></span>
      </div>
    </div>

    <!-- Категория 7: Уведомления — E-mail -->
    <div class="sett-card">
      <h3>Уведомления: E-mail</h3>
      <div class="sett-group-row">
        <label class="switch-label">
          <input type="checkbox" id="setMailEn">
          <span class="switch-text">Отправлять на почту</span>
        </label>
      </div>
      <div class="sett-group sett-row">
        <div style="flex:3"><label for="setSmtpHost">SMTP-сервер</label><input type="text" id="setSmtpHost" maxlength="63" placeholder="smtp.gmail.com"></div>
        <div><label for="setSmtpPort">Порт</label><input type="number" id="setSmtpPort" min="1" max="65535" placeholder="465"></div>
      </div>
      <div class="sett-group">
        <label for="setSmtpUser">Логин (адрес отправителя)</label>
        <input type="text" id="setSmtpUser" maxlength="63" autocomplete="off" placeholder="sensor@gmail.com">
      </div>
      <div class="sett-group">
        <label for="setSmtpPass">Пароль</label>
        <input type="password" id="setSmtpPass" maxlength="63" autocomplete="new-password">
        <div class="hint">Для Gmail, Яндекс и Mail.ru нужен пароль приложения. Порт 465 — SSL/TLS, 587 — STARTTLS.</div>
      </div>
      <div class="sett-group">
        <label for="setMailTo">Получатель</label>
        <input type="text" id="setMailTo" maxlength="127" placeholder="me@example.com, other@example.com">
      </div>
      <div class="test-row">
        <button class="btn btn-sec" id="btnTestMail" onclick="testNotify('mail')">Отправить тест</button>
        <span id="mailTestMsg" class="sett-msg"></span>
      </div>
    </div>
  </div>

  <div class="sett-actions">
    <button class="btn btn-pri" onclick="saveAllSettings()">Сохранить все настройки</button>
    <span id="setErr" class="sett-msg err-msg"></span>
    <span id="setOk" class="sett-msg ok-msg"></span>
  </div>
</div>

<!-- Модалка добавления/редактирования -->
<div class="overlay" id="modal">
  <div class="modal modal-wide">
    <h3 id="mTitle">Добавить устройство</h3>
    <input type="hidden" id="mId" value="-1">
    <label for="mName">Название</label>
    <input type="text" id="mName" maxlength="31" placeholder="Реле 1">
    <div class="sett-row" style="margin-top:12px">
      <div><label for="mPin">GPIO пин</label><input type="number" id="mPin" min="0" max="21" placeholder="5"></div>
      <div id="mStateWrap">
        <label for="mState">Начальное состояние</label>
        <select id="mState">
          <option value="0">Выкл</option>
          <option value="1">Вкл</option>
        </select>
      </div>
    </div>
    <label for="mLvl" style="margin-top:12px">Уровень на GPIO, при котором устройство включено</label>
    <select id="mLvl">
      <option value="0">Высокий (HIGH) — NPN, N-MOSFET, обычный модуль реле</option>
      <option value="1">Низкий (LOW) — PNP, P-MOSFET, реле-модуль с инверсией</option>
    </select>
    <div class="hint">При смене уровня у существующего устройства его состояние «Вкл/Выкл» не меняется — инвертируется только сигнал на пине.</div>
    <label for="mColor" style="margin-top:12px">Цвет линии устройства на графике</label>
    <div class="color-row">
      <input type="color" id="mColor" value="#22c55e">
      <div class="swatches" id="mSwatches"></div>
    </div>
    <div class="trg-head">
      <h4>Триггеры</h4>
      <span class="hint" id="mTime"></span>
    </div>
    <div id="mTrg"></div>
    <div style="margin-top:10px"><button type="button" class="btn btn-sec btn-sm" id="mAddTrg" onclick="addTrg()">+ Добавить триггер</button></div>
    <div class="hint" style="margin-top:8px">
      Триггер по температуре или влажности срабатывает в момент, когда условие становится выполненным, — ручное
      переключение не перебивается на каждом замере. Повторно он сработает, когда значение отойдёт от порога
      (на 0.5 °C или 2 %) и затем снова его достигнет. При сбое датчика реле остаются в текущем состоянии.
    </div>
    <div class="modal-foot">
      <button class="btn btn-sec" onclick="closeModal()">Отмена</button>
      <button class="btn btn-pri" id="mSave" onclick="saveDevice()">Сохранить</button>
    </div>
    <div id="mErr" style="color:#ef4444;font-size:.8rem;margin-top:8px"></div>
  </div>
</div>

<script>
let devices=[];
let devInfo={time:'',tz:0,maxTrig:8};
const PALETTE=['#22c55e','#a855f7','#f43f5e','#eab308','#14b8a6','#ec4899','#84cc16','#818cf8'];
const DAY_NAMES=['Вс','Пн','Вт','Ср','Чт','Пт','Сб'];   // индекс = tm_wday устройства (0 — воскресенье)
const DAY_ORDER=[1,2,3,4,5,6,0];                          // порядок кнопок в форме: Пн … Вс

function load(){
  return fetch('/api/devices').then(r=>{
    if(r.status===403){location.href='/login';return null;}
    return r.ok?r.json():null;       // 503 (устройство занято) — оставляем прежний список
  }).then(j=>{
    if(!j)return;
    devInfo={time:j.time||'',tz:j.tz||0,maxTrig:j.maxTrig||8};
    devices=j.devices||[];
    render();
  }).catch(()=>{});
}

// ── Текстовое описание триггера ───────────────────────────
function hhmm(v){return String(Math.floor(v/60)).padStart(2,'0')+':'+String(v%60).padStart(2,'0');}
function daysText(m){
  if(m===127)return 'каждый день';
  if(m===62)return 'по будням';
  if(m===65)return 'по выходным';
  return DAY_ORDER.filter(d=>m&(1<<d)).map(d=>DAY_NAMES[d]).join(', ');
}
function trigText(t){
  const act=t.a?'Включить':'Выключить';
  if(t.k===3)return act+' в '+hhmm(t.v)+', '+daysText(t.d);
  return act+', когда '+(t.k===1?'температура':'влажность')+(t.c?' ≥ ':' ≤ ')+(t.v/10).toFixed(1)+(t.k===1?' °C':' %');
}
function tzText(sec){
  const sign=sec<0?'-':'+',a=Math.abs(sec),h=Math.floor(a/3600),m=Math.floor(a%3600/60);
  return 'UTC'+sign+h+(m?':'+String(m).padStart(2,'0'):'');
}

function render(){
  const tb=document.getElementById('tbody');
  if(!devices.length){
    tb.innerHTML='<tr><td colspan="5" class="empty">Устройств пока нет. Нажмите «+ Добавить».</td></tr>';
    return;
  }
  tb.innerHTML=devices.map(d=>`
    <tr>
      <td><span class="cdot" style="background:${esc(d.color)}"></span>${esc(d.name)}</td>
      <td>GPIO ${d.pin}<div class="hint">вкл = ${d.low?'LOW':'HIGH'}</div></td>
      <td><span class="badge ${d.state?'badge-on':'badge-off'}">${d.state?'Вкл':'Выкл'}</span></td>
      <td class="trg-cell">${d.trg&&d.trg.length?d.trg.map(t=>esc(trigText(t))).join('<br>'):'—'}</td>
      <td><div class="acts">
        <button class="btn btn-sec btn-sm" onclick="toggleDev(${d.id})">${d.state?'Выключить':'Включить'}</button>
        <button class="btn btn-sec btn-sm" onclick="editDev(${d.id})">Изменить</button>
        <button class="btn btn-dan btn-sm" onclick="deleteDev(${d.id})">Удалить</button>
      </div></td>
    </tr>`).join('');
}

function esc(s){return String(s).replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;').replace(/"/g,'&quot;');}

// ── Редактор триггеров в модалке ──────────────────────────
// Источник истины — сами поля формы (readTrg); при добавлении, удалении и смене типа строки перерисовываются из прочитанного.
function defTrg(k,a){
  if(k===1)return {k:1,a:a,c:1,v:250,d:0};      // температура ≥ 25.0
  if(k===2)return {k:2,a:a,c:0,v:400,d:0};      // влажность ≤ 40.0
  return {k:3,a:a,c:0,v:480,d:127};             // 08:00 каждый день
}
function trgRowHtml(t,i){
  const sel=(v,cur)=>v===cur?' selected':'';
  let h='<div class="trg-row" data-i="'+i+'">'
    +'<select class="t-act" aria-label="Действие"><option value="1"'+sel(1,t.a)+'>Включить</option><option value="0"'+sel(0,t.a)+'>Выключить</option></select>'
    +'<select class="t-kind" aria-label="Тип условия" onchange="trgKind('+i+',this.value)">'
    +'<option value="1"'+sel(1,t.k)+'>при температуре</option><option value="2"'+sel(2,t.k)+'>при влажности</option><option value="3"'+sel(3,t.k)+'>по времени</option></select>';
  if(t.k===3){
    const tv=(t.v>=0&&t.v<=1439)?hhmm(t.v):'';
    h+='<input type="time" class="t-time" value="'+tv+'" aria-label="Время">'
      +'<div class="days">'+DAY_ORDER.map(d=>'<button type="button" class="day'+((t.d&(1<<d))?' on':'')+'" data-d="'+d+'" onclick="this.classList.toggle(\'on\')">'+DAY_NAMES[d]+'</button>').join('')+'</div>';
  }else{
    const val=isNaN(t.v)?'':(t.v/10).toFixed(1);
    h+='<select class="t-cmp" aria-label="Условие"><option value="0"'+sel(0,t.c)+'>≤ упала до</option><option value="1"'+sel(1,t.c)+'>≥ поднялась до</option></select>'
      +'<input type="number" class="t-val" step="0.1" value="'+val+'" aria-label="Порог">'
      +'<span class="t-unit">'+(t.k===1?'°C':'%')+'</span>';
  }
  return h+'<button type="button" class="btn btn-dan btn-sm trg-del" onclick="delTrg('+i+')" aria-label="Удалить триггер">×</button></div>';
}
function renderTrg(list){
  document.getElementById('mTrg').innerHTML=list.length?list.map(trgRowHtml).join(''):'<div class="hint" style="margin-top:8px">Триггеров нет — устройство управляется только вручную.</div>';
  document.getElementById('mAddTrg').disabled=list.length>=devInfo.maxTrig;
}
function readTrg(){
  return Array.from(document.querySelectorAll('#mTrg .trg-row')).map(r=>{
    const k=parseInt(r.querySelector('.t-kind').value,10),a=parseInt(r.querySelector('.t-act').value,10);
    if(k===3){
      const m=/^(\d{1,2}):(\d{2})$/.exec(r.querySelector('.t-time').value);
      let d=0;r.querySelectorAll('.day.on').forEach(el=>{d|=1<<parseInt(el.dataset.d,10);});
      return {k:3,a:a,c:0,v:m?parseInt(m[1],10)*60+parseInt(m[2],10):NaN,d:d};
    }
    const raw=parseFloat(r.querySelector('.t-val').value);
    return {k:k,a:a,c:parseInt(r.querySelector('.t-cmp').value,10),v:isNaN(raw)?NaN:Math.round(raw*10),d:0};
  });
}
function addTrg(){
  const l=readTrg();
  if(l.length>=devInfo.maxTrig)return;
  l.push(defTrg(l.length&&l[l.length-1].k===1?2:1,1));
  renderTrg(l);
}
function delTrg(i){const l=readTrg();l.splice(i,1);renderTrg(l);}
function trgKind(i,k){const l=readTrg();l[i]=defTrg(parseInt(k,10),l[i].a);renderTrg(l);}
function validateTrg(l){
  for(let i=0;i<l.length;i++){
    const t=l[i],n='Триггер '+(i+1)+': ';
    if(isNaN(t.v))return n+(t.k===3?'укажите время':'укажите число');
    if(t.k===1&&(t.v<-400||t.v>800))return n+'температура от -40 до 80 °C';
    if(t.k===2&&(t.v<0||t.v>1000))return n+'влажность от 0 до 100 %';
    if(t.k===3&&t.d===0)return n+'выберите хотя бы один день недели';
  }
  return null;
}

function openModal(id){
  document.getElementById('mErr').textContent='';
  document.getElementById('mSave').disabled=false;
  const isNew=(id==null);
  document.getElementById('mStateWrap').style.display=isNew?'':'none';   // у существующего устройства состояние меняет кнопка в списке
  let list=[];
  if(isNew){
    document.getElementById('mTitle').textContent='Добавить устройство';
    document.getElementById('mId').value='-1';
    document.getElementById('mName').value='';
    document.getElementById('mPin').value='';
    document.getElementById('mState').value='0';
    document.getElementById('mLvl').value='0';
    const used=devices.map(d=>d.color.toLowerCase());
    document.getElementById('mColor').value=PALETTE.find(c=>!used.includes(c))||PALETTE[devices.length%PALETTE.length];
  } else {
    const d=devices.find(x=>x.id===id);if(!d)return;
    document.getElementById('mTitle').textContent='Изменить устройство';
    document.getElementById('mId').value=d.id;
    document.getElementById('mName').value=d.name;
    document.getElementById('mPin').value=d.pin;
    document.getElementById('mLvl').value=d.low?'1':'0';
    document.getElementById('mColor').value=d.color;
    list=(d.trg||[]).map(t=>({k:t.k,a:t.a,c:t.c,v:t.v,d:t.d}));
  }
  document.getElementById('mSwatches').innerHTML=PALETTE.map(c=>'<button type="button" class="sw" style="background:'+c+'" title="'+c+'" onclick="document.getElementById(\'mColor\').value=\''+c+'\'"></button>').join('');
  document.getElementById('mTime').textContent=devInfo.time
    ?'Время срабатывания — по часам устройства: сейчас '+devInfo.time+' ('+tzText(devInfo.tz)+')'
    :'Часы устройства ещё не синхронизированы — триггеры по времени не сработают';
  renderTrg(list);
  document.getElementById('modal').classList.add('open');
  setTimeout(()=>document.getElementById('mName').focus(),50);
}
function closeModal(){document.getElementById('modal').classList.remove('open');}

function editDev(id){openModal(id);}

// POST с обработкой истёкшей сессии; возвращает разобранный JSON
function postForm(url,body){
  return fetch(url,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:body}).then(r=>{
    if(r.status===403){location.href='/login';throw new Error('Сессия истекла, войдите заново');}
    return r.json();
  });
}

function saveDevice(){
  const err=document.getElementById('mErr');
  const id=parseInt(document.getElementById('mId').value,10);
  const name=document.getElementById('mName').value.trim();
  const pinStr=document.getElementById('mPin').value.trim();
  const pin=parseInt(pinStr,10);
  const color=document.getElementById('mColor').value;
  err.textContent='';
  if(!name){err.textContent='Введите название';return;}
  if(new TextEncoder().encode(name).length>31){err.textContent='Название слишком длинное: максимум 31 байт (русская буква занимает 2 байта)';return;}
  if(!/^\d{1,2}$/.test(pinStr)||pin<0||pin>21){err.textContent='GPIO должен быть числом 0–21';return;}
  if(!/^#[0-9a-fA-F]{6}$/.test(color)){err.textContent='Выберите цвет линии устройства';return;}
  const list=readTrg();
  const terr=validateTrg(list);
  if(terr){err.textContent=terr;return;}

  const p=new URLSearchParams({id:id,name:name,pin:pin,low:document.getElementById('mLvl').value,color:color.slice(1),
    trg:list.map(t=>[t.k,t.a,t.k===3?0:t.c,t.v,t.k===3?t.d:0].join(',')).join(';')});
  if(id<0)p.set('state',document.getElementById('mState').value);
  const btn=document.getElementById('mSave');
  btn.disabled=true;   // защита от двойного клика: иначе создались бы два устройства
  postForm('/api/device/save',p.toString()).then(d=>{
    if(d.ok){closeModal();load();}
    else{err.textContent=d.err||'Ошибка';btn.disabled=false;}
  }).catch(e=>{err.textContent=e.message||'Ошибка соединения';btn.disabled=false;});
}

function deleteDev(id){
  const d=devices.find(x=>x.id===id);
  if(!confirm('Удалить устройство'+(d?' «'+d.name+'»':'')+'? Выход GPIO будет выключен.'))return;
  postForm('/api/device/delete','id='+id).then(r=>{if(!r.ok)alert(r.err||'Не удалось удалить');load();}).catch(()=>{});
}

function toggleDev(id){
  postForm('/api/device/toggle','id='+id).then(r=>{if(!r.ok)alert(r.err||'Не удалось переключить');load();}).catch(()=>{});
}

document.getElementById('modal').addEventListener('click',function(e){if(e.target===this)closeModal();});

// Состояние устройств меняют и триггеры — обновляем список, пока открыта вкладка и не редактируется устройство
setInterval(()=>{
  if(document.hidden||document.getElementById('modal').classList.contains('open'))return;
  if(!document.getElementById('tab-devices').classList.contains('active'))return;
  load();
},5000);

function loadConfig() {
  const currentSize = localStorage.getItem('fontSize') || '16';
  document.getElementById('setfontSize').value = currentSize;
  
  fetch('/api/settings')
    .then(r => r.json())
    .then(d => {
      document.getElementById('setSiteLabel').value = d.siteLabel !== undefined ? d.siteLabel : '';
      document.getElementById('setWifiSsid').value = d.wifiSSID !== undefined ? d.wifiSSID : '';
      document.getElementById('setWifiPass').value = '';
      document.getElementById('setIpMode').value = d.ipMode === 'static' ? 'static' : 'dhcp';
      document.getElementById('setIpAddr').value = d.ip || '';
      document.getElementById('setIpGw').value = d.gateway || '';
      document.getElementById('setIpMask').value = d.subnet || '255.255.255.0';
      document.getElementById('setIpDns1').value = d.dns1 || '';
      document.getElementById('setIpDns2').value = d.dns2 || '';
      document.getElementById('wifiCurrentIp').textContent = d.currentIp ? ('Текущий IP: ' + d.currentIp) : '';
      document.getElementById('setHostName').value = d.hostName || 'webserver';
      updateHostHint();
      toggleIpFields();
      document.getElementById('setTempOffset').value = d.tempOffset;
      document.getElementById('setBatMax').value = d.batMax;
      document.getElementById('setBatMin').value = d.batMin;
      document.getElementById('setBatR1').value = d.batR1;
      document.getElementById('setBatR2').value = d.batR2;
      document.getElementById('setBatCalib').value = d.batCalib !== undefined ? d.batCalib : 1.0;
      document.getElementById('setLedWifi').checked = d.ledWifiEn;
      document.getElementById('setLedTx').checked = d.ledTxEn;
      document.getElementById('setApiEn').checked = !!d.apiEn;
      document.getElementById('setApiPw').value = '';
      document.getElementById('setApiPwClear').checked = false;
      apiPwSet = !!d.apiPwSet;
      refreshApiUi();
      if (d.histPoints !== undefined) {
        document.getElementById('setHistPoints').value = d.histPoints;
        // Показываем период в самой крупной единице, на которую он делится без остатка (600 с → 10 мин)
        const per = d.histPeriodSec;
        const unit = per % 3600 === 0 ? 3600 : (per % 60 === 0 ? 60 : 1);
        document.getElementById('setHistUnit').value = unit;
        document.getElementById('setHistPeriod').value = per / unit;
        histLoaded = { sec: per };
        histLimits = { minP: d.histMinPoints, maxP: d.histMaxPoints, minS: d.histMinPeriod, maxS: d.histMaxPeriod };
        updateHistHint();
      }
    })
    .catch(() => {});
  loadNotify();
}

const $ = id => document.getElementById(id);

// ── API: состояние поля пароля и подсказка ────────────────
let apiPwSet = false;   // на устройстве уже задан пароль API (сам пароль не передаётся)
function refreshApiUi() {
  const clr = $('setApiPwClear').checked;
  $('setApiPw').disabled = clr;
  if (clr) $('setApiPw').value = '';
  $('setApiPw').placeholder = apiPwSet ? 'сохранён — оставьте пустым, чтобы не менять' : 'не задан — API без пароля';
  $('apiPwClearRow').style.display = apiPwSet ? '' : 'none';
  $('apiHint').textContent = 'GET ' + location.origin + '/api/sensor → {"label":"..","temperature":..,"humidity":..,"uptime":..}. ' +
    'В поле label передаётся имя устройства — то, что указано в поле «Подпись слева сверху на главной странице». ' +
    'Отдельно: /api/sensor/temperature, /humidity, /uptime — только значение, без имени. Пароль — заголовком X-API-Key или Authorization: Bearer, ' +
    'либо параметром ?key=. Соединение не шифруется (HTTP).';
}

// ── График: период и число точек ─────────────────────────
let histLoaded = null;   // период, с которым открыта страница (чтобы предупредить о сбросе истории)
let histLimits = { minP: 10, maxP: 1400, minS: 10, maxS: 86400 };

function histPeriodSec() {
  return Math.round(parseFloat(document.getElementById('setHistPeriod').value) * parseInt(document.getElementById('setHistUnit').value, 10));
}
function histDur(sec) {
  if (sec >= 172800) { const d = Math.floor(sec / 86400), h = Math.round((sec % 86400) / 3600); return d + ' сут.' + (h ? ' ' + h + ' ч' : ''); }
  const h = Math.floor(sec / 3600), m = Math.floor((sec % 3600) / 60), x = sec % 60;
  return [h && h + ' ч', m && m + ' мин', x && x + ' сек'].filter(Boolean).join(' ') || '0 сек';
}
function updateHistHint() {
  const pts = parseInt(document.getElementById('setHistPoints').value, 10);
  const per = histPeriodSec();
  const el = document.getElementById('histHint');
  el.textContent = (pts > 0 && per > 0) ? 'График охватит последние ' + histDur(pts * per) : '';
}
const FORM_HDR = { 'Content-Type': 'application/x-www-form-urlencoded' };

function loadNotify() {
  fetch('/api/notify/config')
    .then(r => r.json())
    .then(d => {
      $('setTempEn').checked = d.tempEn;
      $('setTempMin').value = d.tempMin;
      $('setTempMax').value = d.tempMax;
      $('setHumEn').checked = d.humEn;
      $('setHumMin').value = d.humMin;
      $('setHumMax').value = d.humMax;
      $('setRepeatMin').value = d.repeatMin;
      $('setTgEn').checked = d.tgEn;
      $('setTgToken').value = '';
      $('setTgToken').placeholder = d.tgTokenSet ? 'сохранён — оставьте пустым, чтобы не менять' : '123456789:AA...';
      $('setTgChatId').value = d.tgChatId;
      $('setMailEn').checked = d.mailEn;
      $('setSmtpHost').value = d.smtpHost;
      $('setSmtpPort').value = d.smtpPort;
      $('setSmtpUser').value = d.smtpUser;
      $('setSmtpPass').value = '';
      $('setSmtpPass').placeholder = d.smtpPassSet ? 'сохранён — оставьте пустым, чтобы не менять' : '';
      $('setMailTo').value = d.mailTo;
    })
    .catch(() => {});
}

// Сохраняет настройки уведомлений; возвращает Promise, отклоняемый с текстом ошибки
function saveNotify() {
  const n = id => parseFloat($(id).value);
  const tMin = n('setTempMin'), tMax = n('setTempMax'), hMin = n('setHumMin'), hMax = n('setHumMax');
  const rep = parseInt($('setRepeatMin').value), port = parseInt($('setSmtpPort').value);
  if ([tMin, tMax, hMin, hMax, rep, port].some(isNaN)) return Promise.reject(new Error('Заполните числовые поля уведомлений'));
  if (tMin >= tMax) return Promise.reject(new Error('Мин. температура должна быть меньше максимальной'));
  if (hMin >= hMax) return Promise.reject(new Error('Мин. влажность должна быть меньше максимальной'));
  const p = new URLSearchParams({
    tempEn: $('setTempEn').checked ? 1 : 0, tempMin: tMin, tempMax: tMax,
    humEn: $('setHumEn').checked ? 1 : 0, humMin: hMin, humMax: hMax, repeatMin: rep,
    tgEn: $('setTgEn').checked ? 1 : 0, tgToken: $('setTgToken').value.trim(), tgChatId: $('setTgChatId').value.trim(),
    mailEn: $('setMailEn').checked ? 1 : 0, smtpHost: $('setSmtpHost').value.trim(), smtpPort: port,
    smtpUser: $('setSmtpUser').value.trim(), smtpPass: $('setSmtpPass').value, mailTo: $('setMailTo').value.trim()
  });
  return fetch('/api/notify/save', { method: 'POST', headers: FORM_HDR, body: p.toString() })
    .then(r => r.json())
    .then(d => {
      if (!d.ok) throw new Error(d.err || 'Ошибка при сохранении уведомлений');
      loadNotify();
    });
}

// Тест: сохраняет настройки, ставит отправку в очередь и опрашивает результат
function testNotify(ch) {
  const msg = $(ch === 'tg' ? 'tgTestMsg' : 'mailTestMsg');
  const btn = $(ch === 'tg' ? 'btnTestTg' : 'btnTestMail');
  const show = (text, cls) => { msg.className = 'sett-msg ' + (cls || ''); msg.textContent = text; };
  btn.disabled = true;
  show('Сохранение настроек…');
  saveNotify()
    .then(() => {
      show('Отправка…');
      return fetch('/api/notify/test', { method: 'POST', headers: FORM_HDR, body: 'ch=' + ch }).then(r => r.json());
    })
    .then(d => {
      if (!d.ok) throw new Error(d.err || 'Ошибка');
      return new Promise((resolve, reject) => {
        let tries = 0;
        const poll = () => fetch('/api/notify/status').then(r => r.json()).then(s => {
          if (s.state === 'pending') {
            if (++tries > 45) return reject(new Error('Нет ответа от устройства'));
            return setTimeout(poll, 1000);
          }
          if (s.state === 'ok') resolve(s.msg); else reject(new Error(s.msg || 'Ошибка отправки'));
        }).catch(() => {
          if (++tries > 45) reject(new Error('Нет ответа от устройства'));
          else setTimeout(poll, 1000);
        });
        setTimeout(poll, 1000);
      });
    })
    .then(text => show(text, 'ok-msg'))
    .catch(e => show(e.message || 'Ошибка соединения', 'err-msg'))
    .finally(() => { btn.disabled = false; });
}

function changefontSize(size) {
  localStorage.setItem('fontSize', size);
  document.documentElement.style.fontSize = size + 'px';
}

function switchTab(tab) {
  document.querySelectorAll('.tab-btn').forEach(b => b.classList.remove('active'));
  document.querySelectorAll('.tab-content').forEach(c => c.classList.remove('active'));
  if (tab === 'devices') {
    document.getElementById('tab-btn-devices').classList.add('active');
    document.getElementById('tab-devices').classList.add('active');
    document.getElementById('btn-add-dev').style.display = 'inline-block';
  } else {
    document.getElementById('tab-btn-settings').classList.add('active');
    document.getElementById('tab-settings').classList.add('active');
    document.getElementById('btn-add-dev').style.display = 'none';
  }
}

function isValidIPv4(s) {
  const m = /^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$/.exec(s);
  if (!m) return false;
  return m.slice(1).every(o => Number(o) >= 0 && Number(o) <= 255);
}

function normHostName(s) {
  s = s.trim().toLowerCase();
  if (s.endsWith('.local')) s = s.slice(0, -6);
  return s;
}

function isValidHostName(s) {
  return /^[a-z0-9]([a-z0-9-]{0,29}[a-z0-9])?$/.test(s);
}

function updateHostHint() {
  const h = normHostName(document.getElementById('setHostName').value);
  document.getElementById('hostNameHint').textContent =
    isValidHostName(h) ? ('Адрес в сети: http://' + h + '.local') : 'Только a-z, 0-9 и дефис (не в начале и не в конце), до 31 символа';
}

function toggleIpFields() {
  document.getElementById('staticIpFields').style.display =
    document.getElementById('setIpMode').value === 'static' ? 'block' : 'none';
}

function saveWifi() {
  const errDiv = document.getElementById('setWifiErr');
  const okDiv = document.getElementById('setWifiOk');
  errDiv.textContent = '';
  okDiv.textContent = '';

  const ssid = document.getElementById('setWifiSsid').value.trim();
  const pass = document.getElementById('setWifiPass').value;
  const ipMode = document.getElementById('setIpMode').value;

  if (!ssid) {
    errDiv.textContent = 'Введите имя сети (SSID)';
    return;
  }
  const hostName = normHostName(document.getElementById('setHostName').value);
  if (!isValidHostName(hostName)) {
    errDiv.textContent = 'Сетевое имя: только a-z, 0-9 и дефис (не в начале и не в конце), до 31 символа';
    return;
  }
  if (pass && pass.length < 8) {
    errDiv.textContent = 'Пароль WiFi должен быть не короче 8 символов (или пустой для открытой сети)';
    return;
  }

  let ip = '', gw = '', mask = '', dns1 = '', dns2 = '';
  if (ipMode === 'static') {
    ip = document.getElementById('setIpAddr').value.trim();
    gw = document.getElementById('setIpGw').value.trim();
    mask = document.getElementById('setIpMask').value.trim();
    dns1 = document.getElementById('setIpDns1').value.trim();
    dns2 = document.getElementById('setIpDns2').value.trim();
    if (!isValidIPv4(ip) || !isValidIPv4(gw) || !isValidIPv4(mask)) {
      errDiv.textContent = 'Проверьте IP-адрес, шлюз и маску подсети (формат: 192.168.1.50)';
      return;
    }
    if (dns1 && !isValidIPv4(dns1)) { errDiv.textContent = 'Некорректный DNS 1'; return; }
    if (dns2 && !isValidIPv4(dns2)) { errDiv.textContent = 'Некорректный DNS 2'; return; }
  }

  const warnMsg = 'Устройство переподключится к сети "' + ssid + '"' +
    (ipMode === 'static' ? (' со статическим IP ' + ip) : ' по DHCP') +
    '. Если данные введены неверно, панель станет недоступна по текущему адресу. Продолжить?';
  if (!confirm(warnMsg)) {
    return;
  }

  // Пустое поле пароля = оставить сохранённый пароль без изменений
  const keepPassword = pass === '' ? 1 : 0;

  const p = new URLSearchParams({
    ssid, password: pass, keepPassword, ipMode, hostName,
    ip, gateway: gw, subnet: mask, dns1, dns2
  });
  fetch('/api/settings/wifi', {
    method: 'POST',
    headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
    body: p.toString()
  })
    .then(r => r.json())
    .then(d => {
      if (!d.ok) throw new Error(d.err || 'Ошибка при сохранении WiFi');
      document.getElementById('setWifiPass').value = '';
      okDiv.textContent = 'Настройки сохранены, переподключение... Адрес: http://' + hostName + '.local';
    })
    .catch(err => {
      errDiv.textContent = err.message || 'Ошибка соединения';
    });
}

function saveAllSettings() {
  const errDiv = document.getElementById('setErr');
  const okDiv = document.getElementById('setOk');
  errDiv.textContent = '';
  okDiv.textContent = '';
  
  const siteLabel = document.getElementById('setSiteLabel').value.trim();
  const offset = parseFloat(document.getElementById('setTempOffset').value);
  const batMax = parseFloat(document.getElementById('setBatMax').value);
  const batMin = parseFloat(document.getElementById('setBatMin').value);
  const batR1 = parseFloat(document.getElementById('setBatR1').value);
  const batR2 = parseFloat(document.getElementById('setBatR2').value);
  const batCalib = parseFloat(document.getElementById('setBatCalib').value);
  const ledWifi = document.getElementById('setLedWifi').checked ? 1 : 0;
  const ledTx = document.getElementById('setLedTx').checked ? 1 : 0;
  const pw = document.getElementById('setNewPassword').value.trim();
  const apiEn = $('setApiEn').checked ? 1 : 0;
  const apiClr = $('setApiPwClear').checked;
  const apiPw = apiClr ? '' : $('setApiPw').value;
  
  if (isNaN(offset) || isNaN(batMax) || isNaN(batMin) || isNaN(batR1) || isNaN(batR2) || isNaN(batCalib)) {
    errDiv.textContent = 'Заполните все числовые поля корректно';
    return;
  }
  if (!siteLabel) {
    errDiv.textContent = 'Введите подпись для главной страницы';
    return;
  }

  if (apiPw && !/^[\x21-\x7E]{4,32}$/.test(apiPw)) {
    errDiv.textContent = 'Пароль API: 4–32 символа, латиница, цифры и знаки без пробелов';
    return;
  }

  const histPts = parseInt(document.getElementById('setHistPoints').value, 10);
  const histPer = histPeriodSec();
  if (!(histPts >= histLimits.minP && histPts <= histLimits.maxP)) {
    errDiv.textContent = 'Количество точек на графике: от ' + histLimits.minP + ' до ' + histLimits.maxP;
    return;
  }
  if (!(histPer >= histLimits.minS && histPer <= histLimits.maxS)) {
    errDiv.textContent = 'Период замеров: от ' + histDur(histLimits.minS) + ' до ' + histDur(histLimits.maxS);
    return;
  }
  if (histLoaded && histPer !== histLoaded.sec &&
      !confirm('Период замеров изменён: накопленная история графика будет очищена. Продолжить?')) {
    return;
  }
  
  const body = `histPoints=${histPts}&histPeriodSec=${histPer}&siteLabel=${encodeURIComponent(siteLabel)}&tempOffset=${encodeURIComponent(offset)}&batMax=${encodeURIComponent(batMax)}&batMin=${encodeURIComponent(batMin)}&batR1=${encodeURIComponent(batR1)}&batR2=${encodeURIComponent(batR2)}&batCalib=${encodeURIComponent(batCalib)}&ledWifiEn=${ledWifi}&ledTxEn=${ledTx}&apiEn=${apiEn}`
    + (apiClr ? '&apiPwClear=1' : '') + (apiPw ? '&apiPw=' + encodeURIComponent(apiPw) : '');
  
  fetch('/api/settings/save', {
    method: 'POST',
    headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
    body: body
  })
    .then(r => r.json())
    .then(d => {
      if (!d.ok) {
        throw new Error(d.err || 'Ошибка при сохранении настроек');
      }
      histLoaded = { sec: histPer };
      if (apiClr) apiPwSet = false; else if (apiPw) apiPwSet = true;
      $('setApiPw').value = '';
      $('setApiPwClear').checked = false;
      refreshApiUi();
      return saveNotify();
    })
    .then(() => {
      if (pw) {
        if (pw.length < 4 || pw.length > 32) {
          throw new Error('Пароль должен быть от 4 до 32 символов');
        }
        return fetch('/api/settings/password', {
          method: 'POST',
          headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
          body: 'newPassword=' + encodeURIComponent(pw)
        }).then(r => r.json()).then(pd => {
          if (pd.ok) {
            document.getElementById('setNewPassword').value = '';
            okDiv.textContent = 'Настройки и новый пароль успешно сохранены';
          } else {
            throw new Error(pd.err || 'Ошибка при изменении пароля');
          }
        });
      } else {
        okDiv.textContent = 'Настройки успешно сохранены';
      }
    })
    .catch(err => {
      errDiv.textContent = err.message || 'Ошибка соединения';
    });
}

load();
loadConfig();
</script>
</body>
</html>
)rawliteral";
