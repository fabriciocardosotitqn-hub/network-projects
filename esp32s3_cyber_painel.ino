/* Placa no Arduino IDE: "ESP32S3 Dev Module"
 *   (Tools > USB CDC On Boot: Enabled, para ver o Serial)
 *
 * LED integrado: DevKitC-1 v1.0 usa GPIO 48, v1.1 usa GPIO 38.
 * Se a cor não mudar, troque LED_PIN abaixo.
 *
 * Acesso: http://<IP mostrado no Serial>  ou  http://esp32-painel.local
 */

#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include "lwip/tcpip.h"
#include "lwip/netif.h"
#include "lwip/etharp.h"
#include "lwip/stats.h"

// ======================= CONFIGURAÇÃO =======================
const char* WIFI_SSID = "seuwifi";
const char* WIFI_PASS = "senhadowifi";
const char* HOSTNAME  = "esp32-painel";

#ifdef RGB_BUILTIN
  #define LED_PIN RGB_BUILTIN
#else
  #define LED_PIN 48          // 48 (DevKitC v1.0) ou 38 (v1.1)
#endif

#define SCAN_DELAY_MS   25      // espera pela resposta ARP de cada IP
#define SCAN_PAUSE_MS   5000    // pausa entre varreduras completas
#define HOST_TTL_MS     180000  // dispositivo some da lista após 3 min sem resposta
// ============================================================

#ifdef LOCK_TCPIP_CORE
  #define NET_LOCK()   LOCK_TCPIP_CORE()
  #define NET_UNLOCK() UNLOCK_TCPIP_CORE()
#else
  #define NET_LOCK()
  #define NET_UNLOCK()
#endif

WebServer server(80);

// ---------- estado ----------
uint8_t  ledR = 255, ledG = 0, ledB = 200;
uint32_t httpResponses = 0;
uint32_t httpBytes = 0;

uint32_t lastSeen[256] = {0};
uint8_t  macTable[256][6];
SemaphoreHandle_t hostMutex;
volatile bool scanning = false;

// ---------- LED ----------
void setLed(uint8_t r, uint8_t g, uint8_t b) {
  ledR = r; ledG = g; ledB = b;
  neopixelWrite(LED_PIN, r, g, b);
}

// ---------- pacotes enviados ----------
// Se o lwIP estiver compilado com estatísticas, usa o contador real de
// quadros transmitidos; senão, usa respostas HTTP enviadas por este servidor.
uint32_t txPackets(bool &real) {
#if defined(LWIP_STATS) && LWIP_STATS && defined(LINK_STATS) && LINK_STATS
  real = true;
  return (uint32_t)lwip_stats.link.xmit;
#else
  real = false;
  return httpResponses;
#endif
}

// ---------- varredura ARP (dispositivos na rede) ----------
void scanTask(void *) {
  for (;;) {
    if (WiFi.status() == WL_CONNECTED && netif_default != nullptr) {
      scanning = true;
      IPAddress me = WiFi.localIP();
      for (int i = 1; i <= 254; i++) {
        if (WiFi.status() != WL_CONNECTED) break;
        if (i == me[3]) continue;

        ip4_addr_t target;
        IP4_ADDR(&target, me[0], me[1], me[2], i);

        NET_LOCK();
        etharp_request(netif_default, &target);
        NET_UNLOCK();

        vTaskDelay(pdMS_TO_TICKS(SCAN_DELAY_MS));

        struct eth_addr *eth = nullptr;
        const ip4_addr_t *ipRet = nullptr;
        NET_LOCK();
        int idx = etharp_find_addr(netif_default, &target, &eth, &ipRet);
        if (idx >= 0 && eth != nullptr) {
          xSemaphoreTake(hostMutex, portMAX_DELAY);
          memcpy(macTable[i], eth->addr, 6);
          lastSeen[i] = millis() ? millis() : 1;
          xSemaphoreGive(hostMutex);
        }
        NET_UNLOCK();
      }
      scanning = false;
    }
    vTaskDelay(pdMS_TO_TICKS(SCAN_PAUSE_MS));
  }
}

// ---------- página ----------
const char INDEX_HTML[] PROGMEM = R"rawliteral(<!DOCTYPE html>
<html lang="pt-BR">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>NEON//PAINEL</title>
<link rel="preconnect" href="https://fonts.googleapis.com">
<link href="https://fonts.googleapis.com/css2?family=Orbitron:wght@500;700;900&family=Share+Tech+Mono&display=swap" rel="stylesheet">
<style>
:root{
  --bg1:#12002b; --bg2:#2a0a4a; --pink:#ff2bd6; --cyan:#00f0ff;
  --purple:#9d4dff; --yellow:#ffe14d; --text:#e9d9ff; --dim:#9a82c7;
  --card:rgba(22,6,48,.72);
}
*{box-sizing:border-box;margin:0;padding:0}
html,body{min-height:100%}
body{
  font-family:'Share Tech Mono',ui-monospace,Menlo,Consolas,monospace;
  color:var(--text);
  background:linear-gradient(180deg,#0a0020 0%,var(--bg1) 35%,var(--bg2) 60%,#3a0f5e 100%) fixed;
  overflow-x:hidden;
}
/* sol vaporwave */
.sun{
  position:fixed;left:50%;top:9vh;width:min(46vw,380px);aspect-ratio:1;transform:translateX(-50%);
  border-radius:50%;z-index:0;opacity:.85;
  background:linear-gradient(180deg,#ffe14d 0%,#ff7a59 40%,#ff2bd6 75%,#9d4dff 100%);
  -webkit-mask-image:repeating-linear-gradient(180deg,#000 0 10px,transparent 10px 14px);
          mask-image:repeating-linear-gradient(180deg,#000 0 10px,transparent 10px 14px);
  filter:drop-shadow(0 0 40px rgba(255,43,214,.6));
}
/* chão em perspectiva */
.floor{
  position:fixed;left:-50%;right:-50%;bottom:0;height:42vh;z-index:0;
  transform:perspective(380px) rotateX(62deg);transform-origin:50% 100%;
  background-image:
    linear-gradient(var(--pink) 1px,transparent 1px),
    linear-gradient(90deg,var(--pink) 1px,transparent 1px);
  background-size:60px 60px;
  animation:move 1.4s linear infinite;
  opacity:.35;
  -webkit-mask-image:linear-gradient(180deg,transparent,#000 60%);
          mask-image:linear-gradient(180deg,transparent,#000 60%);
}
@keyframes move{to{background-position:0 60px}}
/* scanlines */
.scan{position:fixed;inset:0;pointer-events:none;z-index:50;
  background:repeating-linear-gradient(180deg,rgba(0,0,0,.18) 0 1px,transparent 1px 3px);
  mix-blend-mode:multiply}

.wrap{position:relative;z-index:2;max-width:1100px;margin:0 auto;padding:22px 16px 60px}
header{display:flex;align-items:center;justify-content:space-between;gap:12px;flex-wrap:wrap;margin-bottom:22px}
h1{
  font-family:Orbitron,sans-serif;font-weight:900;letter-spacing:.12em;font-size:clamp(22px,5vw,38px);
  color:#fff;position:relative;
  text-shadow:0 0 6px var(--cyan),0 0 18px var(--cyan),3px 0 var(--pink),-3px 0 var(--cyan);
  animation:glitch 4s infinite steps(1);
}
h1 small{display:block;font-family:'Share Tech Mono',monospace;font-size:12px;letter-spacing:.35em;color:var(--pink);
  text-shadow:0 0 8px var(--pink);margin-top:4px}
@keyframes glitch{
  0%,92%,100%{transform:none}
  93%{transform:translate(2px,-1px) skewX(6deg)}
  95%{transform:translate(-3px,1px)}
  97%{transform:translate(1px,0) skewX(-5deg)}
}
.status{display:flex;align-items:center;gap:8px;font-size:13px;letter-spacing:.2em;color:var(--cyan)}
.dot{width:10px;height:10px;border-radius:50%;background:var(--cyan);box-shadow:0 0 10px var(--cyan);animation:blink 1.2s infinite}
.status.off{color:#ff4d6d}.status.off .dot{background:#ff4d6d;box-shadow:0 0 10px #ff4d6d}
@keyframes blink{50%{opacity:.3}}

.grid{display:grid;gap:16px;grid-template-columns:repeat(12,1fr)}
.card{
  grid-column:span 12;background:var(--card);backdrop-filter:blur(6px);
  border:1px solid rgba(0,240,255,.45);border-radius:4px;padding:16px 18px;position:relative;
  box-shadow:0 0 18px rgba(0,240,255,.18),inset 0 0 22px rgba(157,77,255,.15);
  clip-path:polygon(0 0,calc(100% - 16px) 0,100% 16px,100% 100%,16px 100%,0 calc(100% - 16px));
}
.card::before{content:"";position:absolute;left:0;top:0;width:60px;height:2px;background:var(--pink);box-shadow:0 0 10px var(--pink)}
.card h2{font-family:Orbitron,sans-serif;font-weight:700;font-size:12px;letter-spacing:.3em;color:var(--pink);
  text-shadow:0 0 8px var(--pink);margin-bottom:12px;text-transform:uppercase}
@media(min-width:760px){
  .c-rssi{grid-column:span 8}.c-dev{grid-column:span 4}
  .c-pk{grid-column:span 4}.c-led{grid-column:span 4}.c-sys{grid-column:span 4}
}
.big{font-family:Orbitron,sans-serif;font-weight:900;font-size:clamp(34px,7vw,54px);color:#fff;
  text-shadow:0 0 10px var(--cyan),0 0 26px var(--cyan);line-height:1}
.big em{font-style:normal;font-size:.4em;color:var(--cyan);margin-left:6px;letter-spacing:.1em}
.row{display:flex;align-items:flex-end;justify-content:space-between;gap:10px;flex-wrap:wrap;margin-bottom:10px}
.q{font-size:13px;letter-spacing:.25em;text-transform:uppercase}
.bars{display:flex;gap:4px;align-items:flex-end;height:26px}
.bars i{width:7px;background:rgba(255,255,255,.14);border-radius:1px;transition:background .4s,box-shadow .4s}
.bars i:nth-child(1){height:20%}.bars i:nth-child(2){height:40%}.bars i:nth-child(3){height:60%}
.bars i:nth-child(4){height:80%}.bars i:nth-child(5){height:100%}
.bars i.on{background:var(--cyan);box-shadow:0 0 8px var(--cyan)}
canvas#chart{width:100%;height:210px;display:block;border:1px solid rgba(255,43,214,.35);background:rgba(8,0,24,.55)}
.cap{color:var(--dim);font-size:12px;margin-top:8px;letter-spacing:.08em}
.flash{animation:fl .5s}
@keyframes fl{0%{color:var(--yellow);text-shadow:0 0 18px var(--yellow)}}

.dev{list-style:none;margin-top:12px;max-height:190px;overflow:auto;font-size:13px}
.dev li{display:flex;justify-content:space-between;gap:8px;padding:5px 0;border-bottom:1px dashed rgba(157,77,255,.4)}
.dev li span:last-child{color:var(--dim)}
.tag{color:var(--yellow);font-size:10px;letter-spacing:.15em;margin-left:6px}

/* LED */
.preview{height:54px;border-radius:3px;margin-bottom:14px;border:1px solid rgba(255,255,255,.3);transition:background .15s,box-shadow .15s}
label.sl{display:block;font-size:11px;letter-spacing:.25em;color:var(--dim);margin:10px 0 6px}
input[type=range]{-webkit-appearance:none;appearance:none;width:100%;height:14px;border-radius:7px;outline:none;border:1px solid rgba(255,255,255,.3)}
input[type=range]::-webkit-slider-thumb{-webkit-appearance:none;width:22px;height:22px;border-radius:50%;background:#fff;border:2px solid var(--pink);box-shadow:0 0 12px var(--pink);cursor:pointer}
input[type=range]::-moz-range-thumb{width:20px;height:20px;border-radius:50%;background:#fff;border:2px solid var(--pink);box-shadow:0 0 12px var(--pink);cursor:pointer}
#hue{background:linear-gradient(90deg,#f00,#ff0,#0f0,#0ff,#00f,#f0f,#f00)}
#val{background:linear-gradient(90deg,#000,#fff)}
.sw{display:flex;gap:8px;flex-wrap:wrap;margin-top:14px}
.sw button{width:34px;height:34px;border-radius:3px;border:1px solid rgba(255,255,255,.5);cursor:pointer;transition:transform .15s}
.sw button:hover{transform:scale(1.15)}
.hex{margin-top:12px;font-size:13px;letter-spacing:.2em;color:var(--cyan)}

.kv{display:grid;grid-template-columns:auto 1fr;gap:7px 14px;font-size:14px}
.kv span:nth-child(odd){color:var(--dim);letter-spacing:.15em;font-size:12px;align-self:center}
.kv span:nth-child(even){text-align:right;color:#fff;word-break:break-all}
</style>
</head>
<body>
<div class="sun"></div><div class="floor"></div><div class="scan"></div>
<div class="wrap">
  <header>
    <h1>NEON//PAINEL<small>ESP32-S3 :: NODE ONLINE</small></h1>
    <div class="status" id="st"><span class="dot"></span><span id="stx">CONECTANDO</span></div>
  </header>

  <div class="grid">
    <section class="card c-rssi">
      <h2>Sinal Wi-Fi // RSSI</h2>
      <div class="row">
        <div class="big"><span id="rssi">--</span><em>dBm</em></div>
        <div>
          <div class="bars" id="bars"><i></i><i></i><i></i><i></i><i></i></div>
          <div class="q" id="qual" style="margin-top:6px;color:var(--cyan)">--</div>
        </div>
      </div>
      <canvas id="chart"></canvas>
      <div class="cap">ÚLTIMOS 60 SEGUNDOS &middot; MIN <span id="rmin">--</span> &middot; MÁX <span id="rmax">--</span> &middot; MÉDIA <span id="ravg">--</span></div>
    </section>

    <section class="card c-dev">
      <h2>Dispositivos na rede</h2>
      <div class="big"><span id="cli">0</span><em id="scan"></em></div>
      <ul class="dev" id="devs"></ul>
      <div class="cap">VARREDURA ARP NA SUB-REDE /24</div>
    </section>

    <section class="card c-pk">
      <h2>Pacotes enviados</h2>
      <div class="big"><span id="tx">0</span></div>
      <div class="cap" id="txsrc">--</div>
      <div class="cap">TRÁFEGO SERVIDO: <span id="kb">0</span> KB</div>
    </section>

    <section class="card c-led">
      <h2>LED RGB // Cor</h2>
      <div class="preview" id="prev"></div>
      <label class="sl">MATIZ</label>
      <input type="range" id="hue" min="0" max="360" value="310">
      <label class="sl">BRILHO</label>
      <input type="range" id="val" min="0" max="100" value="100">
      <div class="sw" id="sw"></div>
      <div class="hex" id="hex">#FF00C8</div>
    </section>

    <section class="card c-sys">
      <h2>Sistema</h2>
      <div class="kv">
        <span>REDE</span><span id="ssid">--</span>
        <span>IP</span><span id="ip">--</span>
        <span>CANAL</span><span id="ch">--</span>
        <span>UPTIME</span><span id="up">--</span>
        <span>HEAP LIVRE</span><span id="heap">--</span>
      </div>
    </section>
  </div>
</div>

<script>
(function(){
const $=id=>document.getElementById(id);
const POLL=1000, MAXPTS=60;
let hist=[], lastSample=performance.now(), firstLed=true;

/* ---------- helpers ---------- */
function setText(id,v){
  const e=$(id); const s=String(v);
  if(e.textContent!==s){e.textContent=s;e.classList.remove('flash');void e.offsetWidth;e.classList.add('flash');}
}
function fmtUp(s){
  const d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60),x=s%60;
  return (d?d+'d ':'')+String(h).padStart(2,'0')+':'+String(m).padStart(2,'0')+':'+String(x).padStart(2,'0');
}
function quality(r){
  if(r>=-55)return['EXCELENTE',5];
  if(r>=-65)return['MUITO BOM',4];
  if(r>=-72)return['BOM',3];
  if(r>=-80)return['FRACO',2];
  return['CRÍTICO',1];
}
const hex2=n=>n.toString(16).padStart(2,'0').toUpperCase();

/* ---------- atualização do painel (sem reload) ---------- */
function update(j){
  $('st').classList.remove('off'); $('stx').textContent='ONLINE';
  setText('rssi',j.rssi);
  const [q,n]=quality(j.rssi);
  $('qual').textContent=q;
  [...$('bars').children].forEach((b,i)=>b.classList.toggle('on',i<n));
  hist.push(j.rssi); if(hist.length>MAXPTS+2)hist.shift();
  lastSample=performance.now();
  const a=hist.slice(-MAXPTS);
  $('rmin').textContent=Math.min(...a); $('rmax').textContent=Math.max(...a);
  $('ravg').textContent=Math.round(a.reduce((x,y)=>x+y,0)/a.length);

  setText('tx',j.tx.toLocaleString('pt-BR'));
  $('txsrc').textContent=j.real?'CONTADOR REAL DE QUADROS (LWIP)':'RESPOSTAS HTTP ENVIADAS PELO ESP32';
  $('kb').textContent=(j.bytes/1024).toFixed(1);

  setText('cli',j.clients);
  $('scan').textContent=j.scanning?'SCAN…':'';
  const sig=JSON.stringify(j.devices);
  if($('devs').dataset.sig!==sig){
    $('devs').dataset.sig=sig;
    $('devs').innerHTML=j.devices.map(d=>
      '<li><span>'+d.ip+(d.gw?'<b class="tag">GATEWAY</b>':'')+'</span><span>'+d.mac+'</span></li>').join('');
  }
  $('ssid').textContent=j.ssid; $('ip').textContent=j.ip; $('ch').textContent=j.ch;
  $('up').textContent=fmtUp(j.up); $('heap').textContent=(j.heap/1024).toFixed(0)+' KB';

  if(firstLed){firstLed=false; setFromRGB(j.led[0],j.led[1],j.led[2],false);}
}
function offline(){$('st').classList.add('off');$('stx').textContent='SEM SINAL';}

async function poll(){
  try{
    const r=await fetch('/api/status',{cache:'no-store'});
    update(await r.json());
  }catch(e){offline();}
  setTimeout(poll,POLL);
}

/* ---------- gráfico RSSI ---------- */
const cv=$('chart'),ctx=cv.getContext('2d');
const RMIN=-100,RMAX=-30;
function resize(){
  const d=window.devicePixelRatio||1,w=cv.clientWidth,h=cv.clientHeight;
  cv.width=w*d;cv.height=h*d;ctx.setTransform(d,0,0,d,0,0);
}
window.addEventListener('resize',resize);resize();

function draw(){
  const w=cv.clientWidth,h=cv.clientHeight,padL=36,padR=8,padT=10,padB=10;
  const gw=w-padL-padR,gh=h-padT-padB;
  ctx.clearRect(0,0,w,h);
  const Y=v=>padT+(1-(Math.max(RMIN,Math.min(RMAX,v))-RMIN)/(RMAX-RMIN))*gh;

  // grade
  ctx.font='10px "Share Tech Mono",monospace';ctx.textBaseline='middle';
  for(let v=-30;v>=-100;v-=10){
    const y=Y(v);
    ctx.strokeStyle='rgba(157,77,255,.28)';ctx.lineWidth=1;
    ctx.beginPath();ctx.moveTo(padL,y);ctx.lineTo(w-padR,y);ctx.stroke();
    ctx.fillStyle='rgba(200,170,255,.75)';ctx.fillText(v,4,y);
  }
  const step=gw/(MAXPTS-1);
  const t=Math.min(1,(performance.now()-lastSample)/POLL);
  const off=(1-t)*step;
  const n=hist.length;
  if(n>1){
    const pts=hist.map((v,i)=>({x:padL+gw-(n-1-i)*step+off,y:Y(v)}));
    ctx.save();ctx.beginPath();ctx.rect(padL,0,gw+padR,h);ctx.clip();
    // área
    const g=ctx.createLinearGradient(0,padT,0,padT+gh);
    g.addColorStop(0,'rgba(0,240,255,.45)');g.addColorStop(1,'rgba(255,43,214,.02)');
    ctx.beginPath();ctx.moveTo(pts[0].x,padT+gh);ctx.lineTo(pts[0].x,pts[0].y);
    for(let i=1;i<n;i++){const mx=(pts[i-1].x+pts[i].x)/2,my=(pts[i-1].y+pts[i].y)/2;ctx.quadraticCurveTo(pts[i-1].x,pts[i-1].y,mx,my);}
    ctx.lineTo(pts[n-1].x,pts[n-1].y);ctx.lineTo(pts[n-1].x,padT+gh);ctx.closePath();
    ctx.fillStyle=g;ctx.fill();
    // linha neon
    const lg=ctx.createLinearGradient(padL,0,w,0);
    lg.addColorStop(0,'#ff2bd6');lg.addColorStop(1,'#00f0ff');
    ctx.beginPath();ctx.moveTo(pts[0].x,pts[0].y);
    for(let i=1;i<n;i++){const mx=(pts[i-1].x+pts[i].x)/2,my=(pts[i-1].y+pts[i].y)/2;ctx.quadraticCurveTo(pts[i-1].x,pts[i-1].y,mx,my);}
    ctx.lineTo(pts[n-1].x,pts[n-1].y);
    ctx.lineJoin='round';ctx.strokeStyle=lg;ctx.lineWidth=2.5;
    ctx.shadowColor='#00f0ff';ctx.shadowBlur=14;ctx.stroke();
    // ponto atual
    const p=pts[n-1];ctx.shadowBlur=18;ctx.fillStyle='#fff';
    ctx.beginPath();ctx.arc(p.x,p.y,4,0,7);ctx.fill();
    ctx.restore();
  }
  requestAnimationFrame(draw);
}
requestAnimationFrame(draw);

/* ---------- LED ---------- */
function hsv2rgb(h,s,v){
  const f=n=>{const k=(n+h/60)%6;return v-v*s*Math.max(0,Math.min(k,4-k,1));};
  return[Math.round(f(5)*255),Math.round(f(3)*255),Math.round(f(1)*255)];
}
function rgb2hsv(r,g,b){
  r/=255;g/=255;b/=255;
  const mx=Math.max(r,g,b),mn=Math.min(r,g,b),d=mx-mn;
  let h=0;
  if(d){ if(mx===r)h=((g-b)/d)%6; else if(mx===g)h=(b-r)/d+2; else h=(r-g)/d+4; h*=60; if(h<0)h+=360; }
  return[h,mx?d/mx:0,mx];
}
let sendTimer=null,pending=null,lastSend=0;
function sendLed(rgb){
  pending=rgb;
  if(sendTimer)return;
  const wait=Math.max(0,90-(performance.now()-lastSend));
  sendTimer=setTimeout(()=>{
    sendTimer=null;lastSend=performance.now();
    const p=pending;pending=null;
    fetch('/api/led?r='+p[0]+'&g='+p[1]+'&b='+p[2],{cache:'no-store'}).catch(()=>{});
  },wait);
}
function paint(rgb){
  const c='rgb('+rgb.join(',')+')';
  $('prev').style.background=c;
  $('prev').style.boxShadow='0 0 28px '+c+',0 0 60px '+c;
  $('hex').textContent='#'+rgb.map(hex2).join('');
}
function fromSliders(){
  const rgb=hsv2rgb(+$('hue').value,1,+$('val').value/100);
  paint(rgb);sendLed(rgb);
}
function setFromRGB(r,g,b,send){
  const [h,s,v]=rgb2hsv(r,g,b);
  if(s>0.02||v===0)$('hue').value=Math.round(h);
  $('val').value=Math.round(v*100);
  paint([r,g,b]);
  if(send)sendLed([r,g,b]);
}
$('hue').addEventListener('input',fromSliders);
$('val').addEventListener('input',fromSliders);
[['#ff2bd6',[255,43,214]],['#00f0ff',[0,240,255]],['#9d4dff',[157,77,255]],
 ['#ffe14d',[255,225,77]],['#39ff14',[57,255,20]],['#ff3b3b',[255,59,59]],
 ['#ffffff',[255,255,255]],['#000000',[0,0,0]]].forEach(([c,rgb])=>{
  const b=document.createElement('button');
  b.style.background=c;b.title=c;
  b.onclick=()=>{
    if(rgb[0]===0&&rgb[1]===0&&rgb[2]===0){$('val').value=0;paint(rgb);sendLed(rgb);}
    else setFromRGB(rgb[0],rgb[1],rgb[2],true);
  };
  $('sw').appendChild(b);
});

poll();
})();
</script>
</body>
</html>)rawliteral";

// ---------- handlers ----------
String jsonEscape(const String &s) {
  String o; o.reserve(s.length() + 4);
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') { o += '\\'; o += c; }
    else if ((uint8_t)c >= 0x20) o += c;
  }
  return o;
}

void sendJson(const String &body) {
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", body);
  httpResponses++;
  httpBytes += body.length();
}

void handleRoot() {
  server.sendHeader("Cache-Control", "no-cache");
  server.send_P(200, "text/html", INDEX_HTML);
  httpResponses++;
  httpBytes += sizeof(INDEX_HTML);
}

void handleStatus() {
  IPAddress me = WiFi.localIP();
  IPAddress gw = WiFi.gatewayIP();
  uint32_t now = millis();

  String devs = "[";
  int clients = 0;
  bool first = true;

  xSemaphoreTake(hostMutex, portMAX_DELAY);
  for (int i = 1; i <= 254; i++) {
    if (lastSeen[i] == 0 || (now - lastSeen[i]) > HOST_TTL_MS) continue;
    bool isGw = (me[0] == gw[0] && me[1] == gw[1] && me[2] == gw[2] && gw[3] == i);
    char mac[18];
    snprintf(mac, sizeof(mac), "%02X:%02X:%02X:%02X:%02X:%02X",
             macTable[i][0], macTable[i][1], macTable[i][2],
             macTable[i][3], macTable[i][4], macTable[i][5]);
    if (!first) devs += ",";
    first = false;
    devs += "{\"ip\":\"" + String(me[0]) + "." + String(me[1]) + "." + String(me[2]) + "." + String(i) +
            "\",\"mac\":\"" + mac + "\",\"gw\":" + (isGw ? "true" : "false") + "}";
    if (!isGw) clients++;
  }
  xSemaphoreGive(hostMutex);
  devs += "]";

  bool real;
  uint32_t tx = txPackets(real);

  String j = "{";
  j += "\"ssid\":\"" + jsonEscape(WiFi.SSID()) + "\",";
  j += "\"ip\":\"" + me.toString() + "\",";
  j += "\"rssi\":" + String(WiFi.RSSI()) + ",";
  j += "\"ch\":" + String(WiFi.channel()) + ",";
  j += "\"tx\":" + String(tx) + ",";
  j += "\"real\":" + String(real ? "true" : "false") + ",";
  j += "\"bytes\":" + String(httpBytes) + ",";
  j += "\"clients\":" + String(clients) + ",";
  j += "\"scanning\":" + String(scanning ? "true" : "false") + ",";
  j += "\"devices\":" + devs + ",";
  j += "\"up\":" + String(now / 1000) + ",";
  j += "\"heap\":" + String(ESP.getFreeHeap()) + ",";
  j += "\"led\":[" + String(ledR) + "," + String(ledG) + "," + String(ledB) + "]";
  j += "}";
  sendJson(j);
}

void handleLed() {
  int r = constrain(server.arg("r").toInt(), 0, 255);
  int g = constrain(server.arg("g").toInt(), 0, 255);
  int b = constrain(server.arg("b").toInt(), 0, 255);
  setLed(r, g, b);
  sendJson("{\"ok\":true}");
}

void handleNotFound() {
  server.send(404, "text/plain", "404 :: sinal perdido");
}

// ---------- setup / loop ----------
void setup() {
  Serial.begin(115200);
  delay(300);
  hostMutex = xSemaphoreCreateMutex();

  setLed(ledR, ledG, ledB);

  WiFi.mode(WIFI_STA);
  WiFi.setHostname(HOSTNAME);
  WiFi.setSleep(false);               // menor latência e RSSI mais estável
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  Serial.print("Conectando");
  uint8_t blink = 0;
  while (WiFi.status() != WL_CONNECTED) {
    setLed(0, 0, (blink++ & 1) ? 60 : 0);   // azul piscando enquanto conecta
    delay(300);
    Serial.print(".");
  }
  Serial.println();
  Serial.print("Conectado! IP: ");
  Serial.println(WiFi.localIP());

  setLed(255, 0, 200);

  if (MDNS.begin(HOSTNAME)) {
    MDNS.addService("http", "tcp", 80);
    Serial.printf("Também em: http://%s.local\n", HOSTNAME);
  }

  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/led", HTTP_GET, handleLed);
  server.onNotFound(handleNotFound);
  server.begin();

  xTaskCreatePinnedToCore(scanTask, "arpscan", 4096, nullptr, 1, nullptr, 0);
}

void loop() {
  server.handleClient();
  delay(1);
}
