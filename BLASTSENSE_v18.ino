// BLASTSENSE v18 — بلاست سينس: نظام مراقبة الأثر العصبي للتعرض للانفجار
// v18 = v17 + تحليل الحركة لجلسات المتابعة (من شغل سمر): المتوسط والتذبذب وأعلى القراءات مقارنة بخط أساس الحركة
// + /bridge: عدّاد خاص لبرامج سمر على اللابتوب، عشان تشتغل مع صفحة الخوذة بدون ما تسحب قراءاتها
// + لوحة المتابعة (تصميم رند) داخل الجهاز: http://192.168.4.1/dashboard
// رصد التعرض + سجل + فحص حركي ووظيفي مقارنة بخط الأساس + تقرير للفريق الطبي
#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>
#include <Preferences.h>

const int CAND[] = {13, 27, 14, 21, 22};  // أسلاك المستشعر (لقيناه على D13 و D27)
const int NC = 5;
const int MOTOR_PINS[] = {25, 26};        // D25 الهزاز + D26 لمبة حمراء (إذا ركبتيها)
const int NM = 2;
const int BUZZER_PIN = 32;                // الصفارة (+) على صف السلك الأخضر الطالع من D32
bool soundOn = true;                       // تقدرين تطفين الصوت من الصفحة
bool buzzing = false;
bool wifiOk = false;

// ===== الفحص الوظيفي العصبي =====
Preferences prefs;
float baseSway = 0, baseRt = 0;            // خط الأساس الشخصي (محفوظ في الجهاز حتى لو انطفى)
const int SWAY_SKIP = 50;                  // نتجاهل أول ثانية (يستقر الشخص)
const int SWAY_N = 500;                    // 10 ثواني × 50 قراءة في الثانية
float sxv[SWAY_N], syv[SWAY_N], szv[SWAY_N];
int swayCount = 0, swayTick = 0;
bool swayRunning = false;
float swayResult = -1;

// ===== تحليل الحركة لجلسات المتابعة (طريقة سمر) =====
const int MS_N = 150;                      // 30 ثانية × 5 قراءات (أعلى قراءة كل 0.2 ثانية)
float msv[MS_N];
int msCount = 0;
bool msRunning = false;
float msPeak = 0;
unsigned long msNext = 0;
float msRms = -1, msSd = -1, msP95 = -1;   // نتيجة آخر جلسة
float mbRms = 0, mbSd = 0, mbP95 = 0;      // خط أساس الحركة (محفوظ في الجهاز)

// ===== سجل التعرض =====
const int LOG_N = 20;
unsigned long evT[LOG_N];
float evP[LOG_N];
int evCount = 0;

// ===== سجل الفحوص بعد خط الأساس + قراءة لوحة المتابعة =====
const int CHK_N = 10;
unsigned long chkT[CHK_N];
float chkS[CHK_N], chkR[CHK_N];
int chkCount = 0;
float dashPeak = 0;
float bridgePeak = 0;       // لبرامج سمر على اللابتوب (عدّاد ثالث منفصل)
float shakeMax = 0;
bool shakeOk = false;
int sdaPin = -1, sclPin = -1;

WebServer server(80);
uint8_t mpuAddr = 0;
bool mpuOk = false;
float thr = 20.0;            // عتبة تجريبية (م/ث²) - ليست حد خطر
float lastM = 0, peakM = 0;
unsigned long motorUntil = 0, coolUntil = 0;
bool mpuInit();

const char PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html lang="ar" dir="rtl"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>BLASTSENSE</title>
<style>
body{font-family:system-ui,sans-serif;margin:0;padding:16px;background:#0f1720;color:#e8eef5;text-align:center}
h1{font-size:24px;margin:6px 0}
.sub{color:#8aa0b5;font-size:14px}
.card{background:#18232f;border-radius:14px;padding:14px;margin:12px auto;max-width:520px}
#val{font-size:60px;font-weight:700}
#alert{display:none;background:#c0392b;color:#fff;font-size:24px;font-weight:700}
canvas{width:100%;height:160px;background:#0b1118;border-radius:10px}
input[type=range]{width:100%}
.note{font-size:12px;color:#8aa0b5;line-height:1.7;max-width:520px;margin:auto}
h2{font-size:20px;margin:4px 0 6px}
button{font:inherit;font-size:17px;font-weight:700;border:0;border-radius:10px;padding:10px 18px;background:#027F73;color:#fff;margin:6px 4px}
button:disabled{opacity:.5}
button.ghost{background:transparent;border:1px solid #3a5466;color:#8aa0b5}
.test{background:#0f1720;border-radius:12px;padding:12px;margin:10px 0}
.out{display:block;font-size:20px;font-weight:700;margin-top:6px}
#rtBox{height:120px;border-radius:12px;background:#2c3e50;display:flex;align-items:center;justify-content:center;font-size:20px;font-weight:700;margin-top:8px;user-select:none;-webkit-user-select:none;touch-action:manipulation;cursor:pointer}
.res{border-radius:12px;padding:12px;margin:10px 0;line-height:1.8;background:#0f1720}
.res.ok{background:#14532d}
.res.bad{background:#7c2d12}
.res.mid{background:#78350f}
@media print{body{background:#fff;color:#000}body>*:not(#rep){display:none!important}#rep{background:#fff;color:#000;max-width:none}#rep button{display:none}#rep .res{background:#fff!important;color:#000;border:1px solid #999}}
#hint{display:none;background:#b45309;color:#fff;border-radius:12px;padding:10px;font-weight:700;margin:8px 0}
</style></head><body>
<h1>BLASTSENSE</h1>
<div class="sub">نظام مراقبة الأثر العصبي للتعرض للانفجار</div>
<a href="/dashboard" style="display:inline-block;margin-top:10px;background:#13294b;border:1px solid #25456f;color:#7fdcd3;font-weight:700;padding:10px 16px;border-radius:10px;text-decoration:none">📊 لوحة المتابعة للفريق الطبي</a>
<div class="card"><div id="src" class="sub">...</div>
<div id="val">0.0</div><div class="sub">م/ث² (تغيّر التسارع)</div></div>
<div id="alert" class="card">⚠️ تجاوز العتبة</div>
<div class="card"><canvas id="c" width="500" height="160"></canvas></div>
<div class="card">العتبة: <b id="thrv">20</b> م/ث²
<input type="range" id="thr" min="1" max="160" step="1" value="20">
<label style="display:block;margin-top:10px"><input type="checkbox" id="snd" checked> 🔊 صوت الصفارة</label></div>
<div class="card">
<h2>الفحص الحركي والوظيفي</h2>
<div class="sub">يُسجَّل خط الأساس في بداية التدريب، ويُعاد الفحص بعد أي صدمة للمقارنة</div>
<div id="hint">⚠️ تم رصد صدمة: يُنصح بإجراء الفحص الوظيفي الآن</div>
<div class="test"><b>١. اختبار التوازن · حركي (10 ثوانٍ)</b>
<div class="sub">قف ثابتًا والقدمان متلاصقتان والعينان مغمضتان، والخوذة على الرأس</div>
<button id="bSway">ابدأ</button><span class="out" id="swayOut">—</span></div>
<div class="test"><b>٢. اختبار سرعة رد الفعل · وظيفي (5 محاولات)</b>
<div class="sub">عندما يصبح المربع أخضر، المسه بأسرع ما يمكن</div>
<div id="rtBox">المس هنا للبدء</div><span class="out" id="rtOut">—</span></div>
<div class="res" id="cmp">...</div>
<button id="bSave">حفظ النتائج كخط أساس</button><button id="bClear" class="ghost">مسح خط الأساس</button>
</div>
<div class="card">
<h2>تحليل الحركة لجلسات المتابعة</h2>
<div class="sub">جلسة 30 ثانية بنفس المهمة كل مرة (مثل الوقوف ثابتًا). يحسب الجهاز متوسط الحركة وتذبذبها وأعلى قراءاتها، ويقارنها بخط أساس الحركة</div>
<button id="bMs">ابدأ (30 ثانية)</button><span class="out" id="msOut">—</span>
<div class="res" id="msCmp">...</div>
<button id="bMsSave">حفظ كخط أساس للحركة</button><button id="bMsClear" class="ghost">مسح خط أساس الحركة</button>
</div>
<div class="card" id="rep">
<h2>تقرير BLASTSENSE للفريق الطبي</h2>
<div class="res" id="repBody" style="text-align:right">...</div>
<button id="bRep">تحديث التقرير</button><button id="bPrint" class="ghost">طباعة / حفظ PDF</button>
</div>
<p class="note">نموذج للعرض: يرصد الصدمات ويقارن الفحص الوظيفي بخط الأساس الشخصي كمؤشر مساند لقرار المسؤول الصحي، وليس تشخيصًا طبيًا. حد التنبيه وحدود المقارنة تجريبية.</p>
<script>
const $=id=>document.getElementById(id);
const c=$('c'),x=c.getContext('2d');let pts=[],thr=20,until=0;
function draw(){const w=c.width,h=c.height,mx=Math.max(thr*1.3,5,...pts);
x.clearRect(0,0,w,h);x.lineWidth=2;
x.strokeStyle='#e74c3c';x.setLineDash([6,6]);x.beginPath();
const ty=h-thr/mx*h;x.moveTo(0,ty);x.lineTo(w,ty);x.stroke();x.setLineDash([]);
x.strokeStyle='#4fc3f7';x.beginPath();
pts.forEach((v,i)=>{const px=i*w/99,py=h-v/mx*h;i?x.lineTo(px,py):x.moveTo(px,py);});x.stroke();}
$('thr').addEventListener('input',()=>{thr=+$('thr').value;$('thrv').textContent=thr;draw();fetch('/thr?v='+thr);});
async function tick(){try{const r=await fetch('/data');const d=await r.json();
pts.push(d.m);if(pts.length>100)pts.shift();
$('val').textContent=d.m.toFixed(1);
$('src').textContent=d.src=='mpu'?'المستشعر متصل ✅':'المستشعر غير متصل - بيانات تجريبية';
if(d.m>thr){until=Date.now()+2000;if(d.src=='mpu'){impact=true;$('hint').style.display='block';if(!repPend){repPend=true;setTimeout(()=>{repPend=false;buildReport();},1800);}}}
$('alert').style.display=Date.now()<until?'block':'none';draw();}catch(e){}
setTimeout(tick,150);}
$('snd').addEventListener('change',()=>fetch('/snd?v='+($('snd').checked?1:0)));
let fx={sway:null,rt:null,bs:0,br:0,swNew:false,rtNew:false},impact=false,lastCmp=null,lastFlag=false,lastMod=false,repPend=false;
function pct(v,b){const p=(v-b)/b*100;return (p>=0?'+':'')+p.toFixed(0)+'%';}
function showCmp(){const c=$('cmp');$('hint').style.display=impact?'block':'none';
 if(!(fx.bs>0&&fx.br>0)){c.className='res';c.innerHTML='لا يوجد خط أساس محفوظ.<br>أجرِ الاختبارين ثم اضغط «حفظ النتائج كخط أساس».';return;}
 let h='خط الأساس: التمايل '+fx.bs.toFixed(2)+'° · رد الفعل '+Math.round(fx.br)+' ms';
 let parts=[],flag=false,mod=false;
 if(fx.sway!=null){parts.push('التمايل '+pct(fx.sway,fx.bs));if(fx.sway>fx.bs*1.5)flag=true;else if(fx.sway>fx.bs*1.2)mod=true;}
 if(fx.rt!=null){parts.push('رد الفعل '+pct(fx.rt,fx.br));if(fx.rt>fx.br*1.2)flag=true;else if(fx.rt>fx.br*1.1)mod=true;}
 if(parts.length){lastCmp=parts.join(' · ');lastFlag=flag;lastMod=!flag&&mod;h+='<br>الفحص الحالي مقارنة بخط الأساس: '+parts.join(' · ')+'<br><b>'+(flag?'⚠️ تغيّر واضح عن خط الأساس: يُنصح بالتقييم الطبي':mod?'🟡 تغيّر بسيط عن خط الأساس: يُنصح بإعادة الفحص لاحقًا':'✅ ضمن خط الأساس')+'</b>';c.className='res '+(flag?'bad':mod?'mid':'ok');}
 else {c.className='res';lastCmp=null;lastFlag=false;lastMod=false;}
 c.innerHTML=h;}
function maybeChk(){if(fx.swNew&&fx.rtNew&&fx.bs>0&&fx.br>0&&fx.sway!=null&&fx.rt!=null){fx.swNew=false;fx.rtNew=false;fetch('/chk?s='+fx.sway.toFixed(3)+'&r='+fx.rt.toFixed(0)).catch(()=>{});}}
async function fxStatus(){try{const d=await (await fetch('/fxs')).json();fx.bs=d.bs;fx.br=d.br;showCmp();return d;}catch(e){return null;}}
$('bSway').addEventListener('click',async()=>{
 let d;try{d=await (await fetch('/sway')).json();}catch(e){return;}
 if(d.err){$('swayOut').textContent='الحساس غير متصل';return;}
 $('bSway').disabled=true;$('swayOut').textContent='استعد...';
 const iv=setInterval(async()=>{const s=await fxStatus();if(!s)return;
  if(s.running){$('swayOut').textContent='جاري القياس... '+s.left+' ث';}
  else{clearInterval(iv);$('bSway').disabled=false;
   if(s.sway<0){$('swayOut').textContent='تعذر القياس، أعد المحاولة';return;}
   fx.sway=s.sway;fx.swNew=true;impact=false;$('swayOut').textContent='التمايل: '+s.sway.toFixed(2)+'°';showCmp();maybeChk();buildReport();}},500);});
let rtState='idle',rtT0=0,rtTimer=null,rtList=[];const box=$('rtBox');
function rtNext(){rtState='wait';box.style.background='#7f1d1d';box.textContent='انتظر... ('+(rtList.length+1)+'/5)';
 rtTimer=setTimeout(()=>{rtState='go';box.style.background='#15803d';box.textContent='المس الآن!';rtT0=performance.now();},1500+Math.random()*2500);}
box.addEventListener('pointerdown',e=>{e.preventDefault();
 if(rtState=='idle'){rtList=[];rtNext();}
 else if(rtState=='wait'){clearTimeout(rtTimer);rtState='pause';box.style.background='#2c3e50';box.textContent='مبكر! نعيد المحاولة';setTimeout(rtNext,1000);}
 else if(rtState=='go'){const t=performance.now()-rtT0;rtList.push(t);
  if(rtList.length<5){rtState='pause';box.style.background='#2c3e50';box.textContent=Math.round(t)+' ms';setTimeout(rtNext,900);}
  else{const s=[...rtList].sort((a,b)=>a-b);fx.rt=s[2];impact=false;rtState='idle';box.style.background='#2c3e50';
   box.textContent='انتهى. المس لإعادة الاختبار';fx.rtNew=true;$('rtOut').textContent='زمن رد الفعل: '+Math.round(fx.rt)+' ms';showCmp();maybeChk();buildReport();}}});
$('bSave').addEventListener('click',async()=>{if(fx.sway==null||fx.rt==null){$('cmp').className='res';$('cmp').textContent='أجرِ الاختبارين أولًا ثم احفظ.';return;}
 try{await fetch('/base?s='+fx.sway.toFixed(3)+'&r='+fx.rt.toFixed(0));}catch(e){}
 fx.sway=null;fx.rt=null;fx.swNew=false;fx.rtNew=false;$('swayOut').textContent='—';$('rtOut').textContent='—';await fxStatus();buildReport();});
$('bClear').addEventListener('click',async()=>{try{await fetch('/base?clear=1');}catch(e){}await fxStatus();buildReport();});
let ms={rms:null,sd:null,p95:null,br:0,bs:0,bp:0},msLast=null,msLvl=0;
const f2=v=>(+v).toFixed(2);
function msTxt(a,b,p){return 'المتوسط '+f2(a)+' · التذبذب '+f2(b)+' · أعلى القراءات '+f2(p)+' م/ث²';}
function msBand(v,b){if(!(b>0.01))return -1;const x=Math.abs(v/b-1);return x<=0.10?0:x<=0.25?1:2;}
function showMs(){const c=$('msCmp');const hasB=ms.br>0.01&&ms.bs>0.01&&ms.bp>0.01;
 if(!hasB){c.className='res';msLast=null;msLvl=0;c.innerHTML='لا يوجد خط أساس للحركة.<br>أجرِ الجلسة ثم اضغط «حفظ كخط أساس للحركة».'+(ms.rms!=null?'<br>الجلسة الحالية: '+msTxt(ms.rms,ms.sd,ms.p95):'');return;}
 let h='خط أساس الحركة: '+msTxt(ms.br,ms.bs,ms.bp);
 if(ms.rms!=null){const L=[msBand(ms.rms,ms.br),msBand(ms.sd,ms.bs),msBand(ms.p95,ms.bp)],w=Math.max(...L);
  const avg=(Math.abs(ms.rms/ms.br-1)+Math.abs(ms.sd/ms.bs-1)+Math.abs(ms.p95/ms.bp-1))/3*100;
  msLast='المتوسط '+pct(ms.rms,ms.br)+' · التذبذب '+pct(ms.sd,ms.bs)+' · أعلى القراءات '+pct(ms.p95,ms.bp);msLvl=w;
  h+='<br>الجلسة الحالية مقارنة بخط الأساس: '+msLast+'<br>متوسط التغيّر: '+avg.toFixed(0)+'%<br><b>'+(w>=2?'⚠️ تغيّر كبير (أكثر من 25%)':w==1?'🟡 تغيّر متوسط (10–25%)':'✅ ضمن المدى (±10%)')+'</b> · <span class="sub">حدود تجريبية</span>';
  c.className='res '+(w>=2?'bad':w==1?'mid':'ok');}
 else{c.className='res';msLast=null;msLvl=0;}
 c.innerHTML=h;}
async function msStatus(){try{const d=await (await fetch('/mstat')).json();ms.br=d.br;ms.bs=d.bs;ms.bp=d.bp;showMs();return d;}catch(e){return null;}}
$('bMs').addEventListener('click',async()=>{let d;try{d=await (await fetch('/mstart')).json();}catch(e){return;}
 if(d.err){$('msOut').textContent='الحساس غير متصل';return;}
 $('bMs').disabled=true;$('msOut').textContent='جاري التسجيل... 0/30 ث';
 const iv=setInterval(async()=>{const s=await msStatus();if(!s)return;
  if(s.run){$('msOut').textContent='جاري التسجيل... '+Math.floor(s.n/5)+'/30 ث';}
  else{clearInterval(iv);$('bMs').disabled=false;
   if(s.rms<0){$('msOut').textContent='تعذر القياس، أعد المحاولة';return;}
   ms.rms=s.rms;ms.sd=s.sd;ms.p95=s.p95;$('msOut').textContent='تم: '+msTxt(s.rms,s.sd,s.p95);showMs();buildReport();}},500);});
$('bMsSave').addEventListener('click',async()=>{if(ms.rms==null){$('msCmp').className='res';$('msCmp').textContent='أجرِ جلسة الحركة أولًا ثم احفظ.';return;}
 try{await fetch('/mbase');}catch(e){}ms.rms=null;ms.sd=null;ms.p95=null;$('msOut').textContent='—';await msStatus();buildReport();});
$('bMsClear').addEventListener('click',async()=>{try{await fetch('/mbase?clear=1');}catch(e){}await msStatus();buildReport();});
const LOC='ar-SA-u-nu-latn';
async function buildReport(){let d;try{d=await (await fetch('/log')).json();}catch(e){return;}
 const now=Date.now(),f=t=>new Date(now-t*1000).toLocaleTimeString(LOC,{hour:'2-digit',minute:'2-digit'});
 let h='<b>عدد مرات التعرض المسجلة:</b> '+d.total;
 if(d.ev.length){const mx=Math.max(...d.ev.map(e=>e[1]));
  h+='<br><b>أعلى قوة صدمة:</b> '+mx.toFixed(1)+' م/ث²<br><b>آخر تعرض:</b> الساعة '+f(d.ev[0][0]);
  h+='<br><b>السجل (الأحدث أولًا):</b><br>'+d.ev.slice(0,10).map((e,i)=>(i+1)+'. الساعة '+f(e[0])+' · '+e[1].toFixed(1)+' م/ث²').join('<br>');}
 h+='<br><b>خط الأساس الشخصي:</b> '+(fx.bs>0&&fx.br>0?('التمايل '+fx.bs.toFixed(2)+'° · رد الفعل '+Math.round(fx.br)+' ms'):'غير مسجل');
 if(lastCmp)h+='<br><b>آخر فحص مقارنة بخط الأساس:</b> '+lastCmp;
 if(ms.br>0.01)h+='<br><b>خط أساس الحركة:</b> '+msTxt(ms.br,ms.bs,ms.bp);
 if(msLast)h+='<br><b>آخر جلسة حركة مقارنة بخط الأساس:</b> '+msLast+' (مؤشر إضافي للمتابعة)';
 let pr='منخفضة',cls='ok';
 if(lastFlag){pr='عالية: تغيّر واضح عن خط الأساس';cls='bad';}
 else if(lastMod){pr='متوسطة: تغيّر بسيط عن خط الأساس، يُنصح بإعادة الفحص';cls='';}
 else if(d.total>0&&(impact||!lastCmp)){pr='متوسطة: يُنصح بإجراء الفحص الحركي والوظيفي';cls='';}
 h+='<br><b>أولوية المراجعة:</b> '+pr+'<br><span class="sub">'+new Date().toLocaleString(LOC)+' · مؤشر مساند وليس تشخيصًا</span>';
 $('repBody').className='res '+cls;$('repBody').innerHTML=h;}
$('bRep').addEventListener('click',buildReport);
$('bPrint').addEventListener('click',async()=>{await buildReport();window.print();});
buildReport();
fxStatus();
msStatus();
fetch('/thr?v='+thr);tick();
</script></body></html>
)rawliteral";

const char DASH[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>BLASTSENSE Monitoring Dashboard</title>
<style>
:root{--navy:#0b2545;--ink:#0f1c2e;--panel:#13294b;--line:#25456f;--teal:#13a89e;--teal2:#7fdcd3;--red:#c0392b;--amber:#e0a030;--txt:#e8eef5;--mut:#8fa6bf}
*{box-sizing:border-box}
body{margin:0;padding:14px;background:var(--ink);color:var(--txt);font:16px/1.4 -apple-system,"Helvetica Neue",Arial,sans-serif}
header{display:flex;flex-wrap:wrap;gap:10px;align-items:center;justify-content:space-between;margin-bottom:10px}
h1{margin:0;font-size:24px;letter-spacing:.5px}h1 span{color:var(--teal2);font-weight:400}
#banner{background:var(--red);padding:8px 14px;border-radius:6px;font-weight:700;font-size:14px}
#banner.rec{background:#8a5a00}
.bar{display:flex;flex-wrap:wrap;gap:8px;align-items:center;background:var(--panel);border:1px solid var(--line);border-radius:10px;padding:10px;margin-bottom:12px}
.bar label,.bar span{font-size:14px;color:var(--mut)}
button,select,input[type=text]{min-height:44px;border-radius:8px;border:1px solid var(--line);background:var(--navy);color:var(--txt);padding:0 14px;font-size:15px}
button{cursor:pointer;background:var(--teal);border-color:var(--teal);color:#042;font-weight:700}
button.alt{background:var(--navy);color:var(--txt);border-color:var(--line)}
input[type=file]{display:none}input[type=text]{width:140px}
input[type=range]{width:160px;min-height:44px}
.kpis{display:grid;grid-template-columns:repeat(4,1fr);gap:10px;margin-bottom:12px}
.kpi,.card{background:var(--panel);border:1px solid var(--line);border-radius:10px;padding:12px}
.kpi b{display:block;font-size:30px}.kpi small{color:var(--mut)}
.grid{display:grid;grid-template-columns:1fr 1fr;gap:12px}
.wide{grid-column:1/-1}
h2{margin:0 0 8px;font-size:16px;color:var(--teal2)}
canvas{width:100%;height:210px;display:block}
table{width:100%;border-collapse:collapse;font-size:15px}
th{text-align:left;color:var(--mut);font-weight:600;border-bottom:1px solid var(--line);padding:6px 4px}
td{padding:8px 4px;border-bottom:1px solid #1b3558}
.pill{display:inline-block;padding:2px 10px;border-radius:12px;font-size:13px;font-weight:700}
.ok{background:var(--teal);color:#042}.warn{background:var(--amber);color:#2a1b00}.bad{background:var(--red);color:#fff}.na{background:#3b4f69;color:#dbe6f2}
.q{display:flex;justify-content:space-between;align-items:center;padding:7px 0;border-bottom:1px solid #1b3558}
#alertbox{display:none;background:var(--red);border-radius:10px;padding:12px;margin-bottom:12px;font-weight:700}
.note{color:var(--mut);font-size:13px;margin-top:12px;text-align:center}
@media(max-width:820px){.grid{grid-template-columns:1fr}.kpis{grid-template-columns:1fr 1fr}}
</style></head><body>
<header><h1>BLASTSENSE <span>| Monitoring dashboard</span></h1><a id="back" href="/" style="display:none;color:#7fdcd3;font-size:15px;font-weight:700">&larr; Device page</a><div id="banner">SIMULATED DATA: ILLUSTRATIVE</div></header>

<div class="bar">
 <label class="alt"><button class="alt" onclick="$('f').click()">Load CSV files</button></label>
 <input type="file" id="f" accept=".csv,text/csv" multiple>
 <button class="alt" onclick="useSample()">Use sample data</button>
 <span>Session</span><select id="sess"></select>
 <span>Threshold <b id="tv">20</b> m/s²</span><input type="range" id="thr" min="1" max="160" value="20">
 <input type="text" id="ip" value="192.168.4.1" aria-label="ESP32 address">
 <button id="lv" onclick="toggleLive()">Start live</button>
 <span id="msg"></span>
</div>

<div id="alertbox">Motion went above the test threshold. Refer for clinical review. This is not a diagnosis.</div>

<div class="kpis">
 <div class="kpi"><small>Latest motion (m/s²)</small><b id="k1">-</b></div>
 <div class="kpi"><small>Peak motion (m/s²)</small><b id="k2">-</b></div>
 <div class="kpi"><small>Exposure events</small><b id="k3">-</b></div>
 <div class="kpi"><small>Baseline deviation (latest session)</small><b id="k4">-</b><span id="k4b" class="pill na">no data</span></div>
</div>

<div class="grid">
 <div class="card wide"><h2>Motion trace and threshold</h2><canvas id="cm"></canvas></div>
 <div class="card"><h2>A. Exposure records</h2><table><thead><tr><th>Event</th><th>Time</th><th>Peak</th><th>Level</th><th>Logged</th></tr></thead><tbody id="ev"></tbody></table></div>
 <div class="card"><h2>B. Baseline comparison (index, 1.0 = personal baseline)</h2><canvas id="cb"></canvas></div>
 <div class="card"><h2>C. Follow-up timeline (mean deviation index)</h2><canvas id="ct"></canvas></div>
 <div class="card"><h2>D. Data quality</h2><div id="dq"></div></div>
</div>
<p class="note">Monitoring and decision-support concept, not a diagnostic device. Alerts are referrals for clinical review. A normal reading is not a clearance. No blast or clinical testing has been done.</p>

<script>
const $=id=>document.getElementById(id);
const SAMPLE_R=`timestamp_s,motion_ms2,source
0.0,0.70,sim
0.2,0.72,sim
0.4,0.94,sim
0.6,0.83,sim
0.8,1.02,sim
1.0,1.02,sim
1.2,0.97,sim
1.4,1.13,sim
1.6,1.01,sim
1.8,1.13,sim
2.0,1.01,sim
2.2,0.99,sim
2.4,1.06,sim
2.6,1.14,sim
2.8,0.87,sim
3.0,0.84,sim
3.2,0.89,sim
3.4,0.92,sim
3.6,0.73,sim
3.8,0.61,sim
4.0,0.72,sim
4.2,0.38,sim
4.4,0.57,sim
4.6,0.35,sim
4.8,0.27,sim
5.0,0.24,sim
5.2,0.29,sim
5.4,0.45,sim
5.6,0.28,sim
5.8,0.42,sim
6.0,0.48,sim
6.2,0.45,sim
6.4,0.56,sim
6.6,0.48,sim
6.8,0.55,sim
7.0,0.67,sim
7.2,0.88,sim
7.4,0.88,sim
7.6,0.91,sim
7.8,1.04,sim
8.0,1.05,sim
8.2,1.05,sim
8.4,1.22,sim
8.6,1.21,sim
8.8,1.07,sim
9.0,1.16,sim
9.2,1.12,sim
9.4,1.19,sim
9.6,1.10,sim
9.8,0.91,sim
10.0,1.06,sim
10.2,0.73,sim
10.4,0.75,sim
10.6,0.78,sim
10.8,0.53,sim
11.0,0.56,sim
11.2,0.37,sim
11.4,0.50,sim
11.6,0.49,sim
11.8,0.40,sim
12.0,0.47,sim
12.2,0.29,sim
12.4,0.41,sim
12.6,0.40,sim
12.8,0.43,sim
13.0,0.43,sim
13.2,0.60,sim
13.4,0.69,sim
13.6,0.61,sim
13.8,0.74,sim
14.0,0.63,sim
14.2,0.90,sim
14.4,0.95,sim
14.6,1.12,sim
14.8,1.12,sim
15.0,1.01,sim
15.2,1.07,sim
15.4,1.19,sim
15.6,1.00,sim
15.8,1.14,sim
16.0,1.04,sim
16.2,1.00,sim
16.4,0.94,sim
16.6,1.11,sim
16.8,0.86,sim
17.0,0.83,sim
17.2,0.81,sim
17.4,0.88,sim
17.6,0.57,sim
17.8,0.61,sim
18.0,0.58,sim
18.2,32.62,sim
18.4,24.54,sim
18.6,0.52,sim
18.8,0.31,sim
19.0,0.33,sim
19.2,0.31,sim
19.4,0.47,sim
19.6,0.51,sim
19.8,0.30,sim
20.0,0.35,sim
20.2,0.42,sim
20.4,0.48,sim
20.6,0.62,sim
20.8,0.73,sim
21.0,0.70,sim
21.2,0.69,sim
21.4,0.89,sim
21.6,0.93,sim
21.8,1.05,sim
22.0,1.21,sim
22.2,1.17,sim
22.4,1.14,sim
22.6,1.18,sim
22.8,1.20,sim
23.0,1.00,sim
23.2,1.23,sim
23.4,1.15,sim
23.6,1.14,sim
23.8,1.06,sim
24.0,0.87,sim
24.2,0.80,sim
24.4,0.64,sim
24.6,0.73,sim
24.8,0.49,sim
25.0,0.43,sim
25.2,0.41,sim
25.4,0.34,sim
25.6,0.36,sim
25.8,0.24,sim
26.0,0.21,sim
26.2,0.25,sim
26.4,0.24,sim
26.6,0.34,sim
26.8,0.27,sim
27.0,0.57,sim
27.2,0.54,sim
27.4,0.46,sim
27.6,0.56,sim
27.8,0.66,sim
28.0,0.74,sim
28.2,0.73,sim
28.4,1.02,sim
28.6,1.13,sim
28.8,1.02,sim
29.0,1.07,sim
29.2,0.99,sim
29.4,1.02,sim
29.6,1.10,sim
29.8,1.08,sim
30.0,1.23,sim
30.2,1.00,sim
30.4,0.92,sim
30.6,1.15,sim
30.8,0.97,sim
31.0,0.79,sim
31.2,0.84,sim
31.4,0.61,sim
31.6,0.69,sim
31.8,0.76,sim
32.0,0.66,sim
32.2,0.55,sim
32.4,0.37,sim
32.6,0.36,sim
32.8,0.27,sim
33.0,0.44,sim
33.2,0.36,sim
33.4,0.44,sim
33.6,0.33,sim
33.8,0.33,sim
34.0,0.55,sim
34.2,0.66,sim
34.4,0.68,sim
34.6,0.73,sim
34.8,0.81,sim
35.0,0.86,sim
35.2,0.77,sim
35.4,0.93,sim
35.6,0.94,sim
35.8,0.90,sim
36.0,0.94,sim
36.2,1.05,sim
36.4,1.07,sim
36.6,1.21,sim
36.8,1.28,sim
37.0,1.11,sim
37.2,1.23,sim
37.4,1.21,sim
37.6,1.15,sim
37.8,0.91,sim
38.0,0.81,sim
38.2,0.74,sim
38.4,0.66,sim
38.6,0.59,sim
38.8,0.65,sim
39.0,0.66,sim
39.2,0.59,sim
39.4,0.43,sim
39.6,0.44,sim
39.8,0.46,sim
40.0,0.23,sim
40.2,0.40,sim
40.4,0.48,sim
40.6,0.47,sim
40.8,0.49,sim
41.0,46.46,sim
41.2,31.42,sim
41.4,0.67,sim
41.6,0.60,sim
41.8,0.81,sim
42.0,0.93,sim
42.2,0.83,sim
42.4,0.90,sim
42.6,1.12,sim
42.8,1.11,sim
43.0,0.99,sim
43.2,1.01,sim
43.4,1.04,sim
43.6,1.27,sim
43.8,1.24,sim
44.0,1.02,sim
44.2,1.20,sim
44.4,1.20,sim
44.6,1.06,sim
44.8,0.90,sim
45.0,0.90,sim
45.2,0.70,sim
45.4,0.60,sim
45.6,0.81,sim
45.8,0.65,sim
46.0,0.55,sim
46.2,0.61,sim
46.4,0.41,sim
46.6,0.51,sim
46.8,0.46,sim
47.0,0.27,sim
47.2,0.28,sim
47.4,17.30,sim
47.6,0.31,sim
47.8,0.45,sim
48.0,0.40,sim
48.2,0.50,sim
48.4,0.48,sim
48.6,0.78,sim
48.8,0.68,sim
49.0,0.78,sim
49.2,0.89,sim
49.4,1.06,sim
49.6,0.97,sim
49.8,1.17,sim
50.0,1.09,sim
50.2,1.13,sim
50.4,1.15,sim
50.6,1.01,sim
50.8,1.13,sim
51.0,1.03,sim
51.2,0.95,sim
51.4,1.14,sim
51.6,0.90,sim
51.8,0.94,sim
52.0,0.94,sim
52.2,0.82,sim
52.4,0.68,sim
52.6,0.67,sim
52.8,0.61,sim
53.0,0.62,sim
53.2,0.36,sim
53.4,0.45,sim
53.6,0.32,sim
53.8,0.30,sim
54.0,0.43,sim
54.2,0.35,sim
54.4,0.38,sim
54.6,0.47,sim
54.8,0.55,sim
55.0,0.46,sim
55.2,0.56,sim
55.4,0.59,sim
55.6,0.66,sim
55.8,0.79,sim
56.0,0.79,sim
56.2,0.88,sim
56.4,0.93,sim
56.6,1.13,sim
56.8,1.11,sim
57.0,1.21,sim
57.2,1.26,sim
57.4,1.07,sim
57.6,1.17,sim
57.8,1.28,sim
58.0,1.23,sim
58.2,0.98,sim
58.4,0.94,sim
58.6,0.98,sim
58.8,0.81,sim
59.0,0.79,sim
59.2,0.67,sim
59.4,0.78,sim
59.6,0.74,sim
59.8,0.71,sim`, SAMPLE_A=`session_id,day,metric,baseline,current,deviation_index,alert_level
S0,0,reaction_time,0.42,0.420,1.00,Within baseline
S0,0,balance_sway,1.8,1.818,1.01,Within baseline
S1,1,reaction_time,0.42,0.529,1.26,Large deviation
S1,1,balance_sway,1.8,2.250,1.25,Moderate deviation
S2,3,reaction_time,0.42,0.483,1.15,Moderate deviation
S2,3,balance_sway,1.8,2.034,1.13,Within baseline
S3,7,reaction_time,0.42,0.449,1.07,Within baseline
S3,7,balance_sway,1.8,1.908,1.06,Within baseline
S4,14,reaction_time,0.42,0.428,1.02,Within baseline
S4,14,balance_sway,1.8,1.836,1.02,Within baseline
S5,28,reaction_time,0.42,0.416,0.99,Within baseline
S5,28,balance_sway,1.8,1.800,1.00,Within baseline`;
const BAND=0.1, WARN=0.25;
const ON_DEVICE=location.protocol==='http:'&&/^\d+\.\d+\.\d+\.\d+$/.test(location.hostname);
const MB={reaction_time:[0.10,0.20],balance_sway:[0.20,0.50]};   // per-metric bands (placeholders)
let LOG=null,HIST=null,side=null,thrSynced=false,lastChk=-1;
let R=[],A=[],thr=20,src='sample',live=null,t0=0;

function parse(t){const L=t.trim().split(/\r?\n/).filter(Boolean);if(L.length<2)return[];
 const h=L[0].split(',').map(s=>s.trim());
 return L.slice(1).map(l=>{const c=l.split(',');const o={};h.forEach((k,i)=>{const v=(c[i]||'').trim();o[k]=v!==''&&!isNaN(v)?+v:v});return o})}
function setReadings(rows,s){R=rows.map(r=>({t:+r.timestamp_s,m:+r.motion_ms2,s:r.source||''})).filter(r=>!isNaN(r.t)&&!isNaN(r.m));src=s;render()}
function setAnalysis(rows){A=rows.filter(r=>r.session_id!==undefined&&!isNaN(+r.deviation_index));
 const ids=[...new Set(A.map(r=>r.session_id))];
 $('sess').innerHTML=ids.map(i=>`<option>${i}</option>`).join('');if(ids.length)$('sess').value=ids[ids.length-1];render()}
function useSample(){stopLive();setReadings(parse(SAMPLE_R),'sample');setAnalysis(parse(SAMPLE_A));if(A.some(r=>r.session_id==='S1')){$('sess').value='S1';render()}$('msg').textContent='Sample data loaded'}
$('f').addEventListener('change',e=>{[...e.target.files].forEach(f=>{const rd=new FileReader();rd.onload=()=>{
 const rows=parse(rd.result);if(!rows.length){$('msg').textContent='Empty file: '+f.name;return}
 if('motion_ms2' in rows[0]){stopLive();setReadings(rows,rows.some(r=>r.source==='mpu')?'mpu':'sim');$('msg').textContent='Loaded '+f.name}
 else if('deviation_index' in rows[0]){setAnalysis(rows);$('msg').textContent='Loaded '+f.name}
 else $('msg').textContent='Unknown columns in '+f.name};rd.readAsText(f)});e.target.value=''});
$('thr').addEventListener('input',e=>{thr=+e.target.value;$('tv').textContent=thr;if(ON_DEVICE)fetch('/thr?v='+thr).catch(()=>{});render()});
$('sess').addEventListener('change',render);

function toggleLive(){live?stopLive():startLive()}
function startLive(){if(location.protocol==='https:'){$('msg').textContent='Live works only when opened from the device: http://192.168.4.1/dashboard';return}R=[];src='live';t0=Date.now();$('lv').textContent='Stop live';$('msg').textContent='Connecting...';
 live=setInterval(async()=>{try{const r=await fetch(ON_DEVICE?'/live':'http://'+$('ip').value+'/data');const d=await r.json();
  R.push({t:(Date.now()-t0)/1000,m:d.m,s:d.src==='mpu'?'mpu':'sim'});if(R.length>300)R.shift();
  src=d.src==='mpu'?'live-mpu':'live-sim';$('msg').textContent='Live';render()}catch(e){$('msg').textContent='No link to '+$('ip').value}},300);if(ON_DEVICE){pollSide();side=setInterval(pollSide,2000)}}
function stopLive(){if(live){clearInterval(live);live=null}if(side){clearInterval(side);side=null}LOG=null;$('lv').textContent='Start live'}

async function pollSide(){try{LOG=await (await fetch('/log')).json();HIST=await (await fetch('/hist')).json();
 if(!thrSynced&&HIST.thr>0){thr=HIST.thr;$('thr').value=thr;$('tv').textContent=thr;thrSynced=true}
 setAnalysisLive();render()}catch(e){}}
function setAnalysisLive(){const h=HIST;A=[];
 if(!(h.bs>0&&h.br>0)){$('sess').innerHTML='';lastChk=-1;return}
 const row=(id,day,m,b,c)=>{const v=c/b;return{session_id:id,day:day,metric:m,baseline:b,current:c,deviation_index:+v.toFixed(2),alert_level:lvl(v,m)[0]}};
 A.push(row('BASE',0,'reaction_time',h.br,h.br),row('BASE',0,'balance_sway',h.bs,h.bs));
 h.chk.forEach((c,i)=>A.push(row('C'+(i+1),i+1,'reaction_time',h.br,c[2]),row('C'+(i+1),i+1,'balance_sway',h.bs,c[1])));
 const ids=[...new Set(A.map(r=>r.session_id))];
 if(ids.length!==lastChk||!ids.includes($('sess').value)){$('sess').innerHTML=ids.map(i=>`<option>${i}</option>`).join('');$('sess').value=ids[ids.length-1];lastChk=ids.length}}
function events(){
 if(LOG&&src.startsWith('live')){const n=LOG.ev.length,now=Date.now();
  return LOG.ev.slice().reverse().map((e,i)=>({id:'EV-'+String(LOG.total-n+i+1).padStart(2,'0'),t:0,tl:new Date(now-e[0]*1000).toLocaleTimeString('en-GB'),peak:e[1],lvl:e[1]>=2*thr?'High':e[1]>=1.3*thr?'Medium':'Low'}))}
 const E=[];let cur=null;
 R.forEach(r=>{if(r.m>thr){if(cur&&r.t-cur.end<=1){cur.end=r.t;cur.peak=Math.max(cur.peak,r.m)}else{cur={start:r.t,end:r.t,peak:r.m};E.push(cur)}}});
 return E.map((e,i)=>({id:'EV-'+String(i+1).padStart(2,'0'),t:e.start,peak:e.peak,lvl:e.peak>=2*thr?'High':e.peak>=1.3*thr?'Medium':'Low'}))}
function lvl(d,m){const b=MB[m]||[BAND,WARN],x=MB[m]?d-1:Math.abs(d-1);   // reaction/sway: only a worsening counts
 return x<=b[0]?['Within baseline','ok']:x<=b[1]?['Moderate deviation','warn']:['Large deviation','bad']}
const mmss=s=>String(Math.floor(s/60)).padStart(2,'0')+':'+String(Math.floor(s%60)).padStart(2,'0');
const WL=[['Within baseline','ok'],['Moderate deviation','warn'],['Large deviation','bad']];
function sessions(){const m={};A.forEach(r=>{const s=(m[r.session_id]=m[r.session_id]||{id:r.session_id,day:+r.day,v:[],w:0});s.v.push(+r.deviation_index);const c=lvl(+r.deviation_index,r.metric)[1],k=c==='bad'?2:c==='warn'?1:0;if(k>s.w)s.w=k});
 return Object.values(m).map(s=>({id:s.id,day:s.day,mean:s.v.reduce((a,b)=>a+b,0)/s.v.length,w:s.w})).sort((a,b)=>a.day-b.day)}
function fit(c){const d=devicePixelRatio||1,w=c.clientWidth,h=c.clientHeight;c.width=w*d;c.height=h*d;const x=c.getContext('2d');x.setTransform(d,0,0,d,0,0);x.clearRect(0,0,w,h);x.font='12px sans-serif';return[x,w,h]}
function pill(t,c){return `<span class="pill ${c}">${t}</span>`}

function render(){
 const simulated=['sample','sim','live-sim'].includes(src);
 $('banner').textContent=simulated?'SIMULATED DATA: ILLUSTRATIVE':'BENCH DATA: NOT CLINICAL';$('banner').className=simulated?'':'rec';
 const E=events(),last=R.length?R[R.length-1].m:null,peak=R.length?Math.max(...R.map(r=>r.m)):null;
 $('k1').textContent=last===null?'-':last.toFixed(1);$('k2').textContent=peak===null?'-':peak.toFixed(1);$('k3').textContent=(LOG&&src.startsWith('live'))?LOG.total:(R.length?E.length:'-');
 $('alertbox').style.display=last!==null&&last>thr?'block':'none';
 $('ev').innerHTML=E.length?E.map(e=>`<tr><td>${e.id}</td><td>${e.tl||mmss(e.t)}</td><td>${e.peak.toFixed(1)}</td><td>${pill(e.lvl,e.lvl==='High'?'bad':e.lvl==='Medium'?'warn':'ok')}</td><td>${e.lvl==='High'?'Pending review':'Yes'}</td></tr>`).join(''):'<tr><td colspan="5">No events above the threshold</td></tr>';
 const S=sessions();
 if(S.length){const l=S[S.length-1],a=WL[l.w];$('k4').textContent=l.mean.toFixed(2);$('k4b').textContent=a[0];$('k4b').className='pill '+a[1]}
 else{$('k4').textContent='-';$('k4b').textContent='no data';$('k4b').className='pill na'}
 // quality
 let q=[];
 if(R.length){const dts=R.slice(1).map((r,i)=>r.t-R[i].t).sort((a,b)=>a-b),med=dts[Math.floor(dts.length/2)]||0,gaps=med?dts.filter(d=>d>2.5*med).length:0;
  q.push(['Samples',R.length+' ('+mmss(R[R.length-1].t-R[0].t)+')','ok']);
  q.push(['Data source',simulated?'Simulated':'Sensor','ok']);
  q.push(['Missing samples',gaps?gaps+' gaps':'None',gaps?'warn':'ok']);
  q.push(['Signal quality',peak>=0&&last>=0?'OK':'Check',peak>=0?'ok':'warn'])}
 else q.push(['Readings','Not loaded','na']);
 q.push(['Baseline age',S.length?(HIST&&src.startsWith('live')?'Latest: '+S[S.length-1].id:'Latest: day '+S[S.length-1].day):'Not loaded',S.length?'ok':'na']);
 q.push(['Battery / phone sync','Not logged','na']);
 $('dq').innerHTML=q.map(r=>`<div class="q"><span>${r[0]}</span>${pill(r[1],r[2])}</div>`).join('');
 drawMotion();drawBars();drawTL(S)}

function drawMotion(){const[x,w,h]=fit($('cm'));if(R.length<2){x.fillStyle='#8fa6bf';x.fillText('Load readings.csv or press Start live',14,24);return}
 const P=34,t0=R[0].t,t1=R[R.length-1].t,mx=Math.max(thr*1.3,...R.map(r=>r.m));
 const X=t=>P+(t-t0)/((t1-t0)||1)*(w-P-8),Y=v=>h-20-v/mx*(h-30);
 x.strokeStyle='#25456f';x.fillStyle='#8fa6bf';x.lineWidth=1;x.beginPath();x.moveTo(P,8);x.lineTo(P,h-20);x.lineTo(w-8,h-20);x.stroke();
 x.fillText(mx.toFixed(0),2,16);x.fillText('0',20,h-22);x.fillText(mmss(t0),P,h-5);x.fillText(mmss(t1),w-40,h-5);
 x.strokeStyle='#e0574a';x.setLineDash([6,5]);x.lineWidth=2;x.beginPath();x.moveTo(P,Y(thr));x.lineTo(w-8,Y(thr));x.stroke();x.setLineDash([]);
 x.fillStyle='#e0574a';x.fillText('threshold '+thr,P+6,Y(thr)-5);
 x.strokeStyle='#7fdcd3';x.lineWidth=2;x.beginPath();R.forEach((r,i)=>i?x.lineTo(X(r.t),Y(r.m)):x.moveTo(X(r.t),Y(r.m)));x.stroke();
 x.fillStyle='#e0574a';R.forEach(r=>{if(r.m>thr){x.beginPath();x.arc(X(r.t),Y(r.m),3.5,0,7);x.fill()}})}

function drawBars(){const[x,w,h]=fit($('cb')),sid=$('sess').value,rows=A.filter(r=>r.session_id===sid);
 if(!rows.length){x.fillStyle='#8fa6bf';x.fillText('Load analysis.csv',14,24);return}
 const P=30,mx=Math.max(1.5,...rows.map(r=>+r.deviation_index*1.15)),Y=v=>h-34-v/mx*(h-50),gw=(w-P-8)/rows.length,bw=Math.min(40,gw/3);
 x.strokeStyle='#25456f';x.beginPath();x.moveTo(P,8);x.lineTo(P,h-34);x.lineTo(w-8,h-34);x.stroke();
 x.fillStyle='#8fa6bf';x.fillText('1.0',4,Y(1)+4);x.fillText('0',14,h-31);
 rows.forEach((r,i)=>{const cx=P+gw*(i+.5),d=+r.deviation_index,a=lvl(d,r.metric)[1];
  x.fillStyle='#13a89e';x.fillRect(cx-bw-2,Y(1),bw,h-34-Y(1));
  x.fillStyle=a==='bad'?'#c0392b':a==='warn'?'#e0a030':'#e8eef5';x.fillRect(cx+2,Y(d),bw,h-34-Y(d));
  x.fillStyle='#e8eef5';x.textAlign='center';x.fillText(d.toFixed(2),cx+2+bw/2,Y(d)-4);x.fillStyle='#8fa6bf';x.fillText(String(r.metric).replace(/_/g,' '),cx,h-14);x.textAlign='left'});
 x.fillStyle='#13a89e';x.fillRect(w-150,8,10,10);x.fillStyle='#8fa6bf';x.fillText('baseline',w-136,17);x.fillStyle='#e8eef5';x.fillRect(w-80,8,10,10);x.fillStyle='#8fa6bf';x.fillText('current',w-66,17)}

function drawTL(S){const[x,w,h]=fit($('ct'));if(!S.length){x.fillStyle='#8fa6bf';x.fillText('Load analysis.csv',14,24);return}
 const P=34,d0=S[0].day,d1=S[S.length-1].day,lo=Math.min(.7,...S.map(s=>s.mean-.05)),hi=Math.max(1.3,...S.map(s=>s.mean+.05));
 const X=d=>P+(d-d0)/((d1-d0)||1)*(w-P-16),Y=v=>h-38-(v-lo)/(hi-lo)*(h-48);
 x.fillStyle='rgba(19,168,158,.22)';x.fillRect(P,Y(1+BAND),w-P-8,Y(1-BAND)-Y(1+BAND));
 x.strokeStyle='#25456f';x.beginPath();x.moveTo(P,8);x.lineTo(P,h-38);x.lineTo(w-8,h-38);x.stroke();
 x.fillStyle='#8fa6bf';x.fillText(hi.toFixed(1),2,16);x.fillText(lo.toFixed(1),2,h-40);x.fillText('1.0',8,Y(1)+4);x.fillText('personal baseline band',w-150,Y(1-BAND)-5);
 const LV=HIST&&src.startsWith('live');x.fillText(LV?'follow-up checks (live device)':'days after exposure (simulated)',w/2-70,h-3);
 x.strokeStyle='#7fdcd3';x.lineWidth=2;x.beginPath();S.forEach((s,i)=>i?x.lineTo(X(s.day),Y(s.mean)):x.moveTo(X(s.day),Y(s.mean)));x.stroke();
 S.forEach(s=>{const c=WL[s.w][1];x.fillStyle=c==='bad'?'#c0392b':c==='warn'?'#e0a030':'#7fdcd3';x.beginPath();x.arc(X(s.day),Y(s.mean),5,0,7);x.fill();x.fillStyle='#8fa6bf';x.fillText(LV?(s.day?'C'+s.day:'B'):'d'+s.day,X(s.day)-8,h-22)})}

addEventListener('resize',render);
if(ON_DEVICE){$('ip').value=location.hostname;$('back').style.display='inline';startLive()}else useSample();
</script></body></html>
)rawliteral";

void motor(bool on) {
  for (int i = 0; i < NM; i++) {
    int p = MOTOR_PINS[i];
    if (p == sdaPin || p == sclPin) continue;
    digitalWrite(p, on ? HIGH : LOW);
  }
}

void buzzer(bool on) {
  if (on && soundOn && !buzzing) { tone(BUZZER_PIN, 2500); buzzing = true; }
  if ((!on || !soundOn) && buzzing) { noTone(BUZZER_PIN); buzzing = false; }
}

// ===== فحص أسلاك المستشعر =====
void rel(int p) { pinMode(p, INPUT_PULLUP); }
void low(int p) { pinMode(p, OUTPUT); digitalWrite(p, LOW); }

// الدبوس الموصول بالمستشعر يقرأ HIGH حتى مع السحب لتحت (لأن المستشعر فيه مقاومات سحب لفوق)
bool sensed(int p) {
  pinMode(p, INPUT_PULLDOWN);
  delayMicroseconds(200);
  return digitalRead(p) == HIGH;
}

void busRecover(int sda, int scl) {
  rel(sda); rel(scl); delayMicroseconds(20);
  for (int k = 0; k < 9; k++) { low(scl); delayMicroseconds(10); rel(scl); delayMicroseconds(10); }
  low(sda); delayMicroseconds(10); rel(sda); delayMicroseconds(20);
}

bool probe(int sda, int scl, uint8_t addr) {
  busRecover(sda, scl);
  if (digitalRead(sda) == LOW || digitalRead(scl) == LOW) return false;
  low(sda); delayMicroseconds(10); low(scl); delayMicroseconds(10);
  uint8_t b = addr << 1;
  for (int i = 7; i >= 0; i--) {
    if (b & (1 << i)) rel(sda); else low(sda);
    delayMicroseconds(10); rel(scl); delayMicroseconds(10); low(scl);
  }
  rel(sda); delayMicroseconds(10); rel(scl); delayMicroseconds(10);
  bool ack = (digitalRead(sda) == LOW);
  low(scl); delayMicroseconds(10);
  low(sda); delayMicroseconds(10); rel(scl); delayMicroseconds(10); rel(sda);
  delayMicroseconds(50);
  return ack;
}

void setMotorPins() {
  for (int i = 0; i < NM; i++) {
    int p = MOTOR_PINS[i];
    if (p == sdaPin || p == sclPin) continue;
    pinMode(p, OUTPUT);
    digitalWrite(p, LOW);
  }
}

bool tryConnect() {
  int lines[NC]; int n = 0;
  for (int i = 0; i < NC; i++) if (sensed(CAND[i])) lines[n++] = CAND[i];
  Serial.print("Sensor lines on:");
  if (n == 0) Serial.print(" none -> check white/grey wires + solder");
  for (int i = 0; i < n; i++) Serial.printf(" D%d", lines[i]);
  Serial.println();
  bool ok = false;
  for (int i = 0; i < n && !ok; i++)
    for (int j = 0; j < n && !ok; j++) {
      if (i == j) continue;
      if (probe(lines[i], lines[j], 0x68) || probe(lines[i], lines[j], 0x69)) {
        sdaPin = lines[i]; sclPin = lines[j]; ok = true;
      }
    }
  if (ok) {
    Wire.begin(sdaPin, sclPin);
    Wire.setClock(100000);
    mpuOk = mpuInit();
    if (mpuOk) Serial.printf("MPU6050 FOUND  SDA=D%d  SCL=D%d\n", sdaPin, sclPin);
  } else if (n == 1) {
    Serial.println("Only ONE line works -> the other wire is loose");
  } else if (n >= 2) {
    Serial.println("Lines OK but sensor not answering");
  }
  setMotorPins();
  return mpuOk;
}

bool writeReg(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(mpuAddr);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

bool mpuInit() {
  uint8_t addrs[2] = {0x68, 0x69};
  for (int i = 0; i < 2; i++) {
    Wire.beginTransmission(addrs[i]);
    if (Wire.endTransmission() == 0) { mpuAddr = addrs[i]; break; }
  }
  if (mpuAddr == 0) return false;
  writeReg(0x6B, 0x00);   // تشغيل
  delay(50);
  writeReg(0x1C, 0x18);   // ±16g
  writeReg(0x1A, 0x03);   // فلتر
  return true;
}

bool readAxes(float &ax, float &ay, float &az) {   // التسارع بوحدة g
  Wire.beginTransmission(mpuAddr);
  Wire.write((uint8_t)0x3B);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)mpuAddr, 6) != 6) return false;
  uint8_t b[6];
  for (int i = 0; i < 6; i++) b[i] = Wire.read();
  ax = (int16_t)((b[0] << 8) | b[1]) / 2048.0;
  ay = (int16_t)((b[2] << 8) | b[3]) / 2048.0;
  az = (int16_t)((b[4] << 8) | b[5]) / 2048.0;
  return true;
}

float readG() {   // مقدار التسارع بوحدة g (المفروض 1 وهو ساكن)
  float ax, ay, az;
  if (!readAxes(ax, ay, az)) return -1;
  return sqrt(ax * ax + ay * ay + az * az);
}

// نتيجة اختبار التوازن: متوسط ميلان الرأس عن وضعه المعتاد (بالدرجات)
void finishSway() {
  swayRunning = false;
  int n = swayCount;
  if (n < 50) { swayResult = -1; return; }
  double mx = 0, my = 0, mz = 0;
  for (int i = 0; i < n; i++) { mx += sxv[i]; my += syv[i]; mz += szv[i]; }
  double mn = sqrt(mx * mx + my * my + mz * mz);
  if (mn < 1e-6) { swayResult = -1; return; }
  mx /= mn; my /= mn; mz /= mn;
  double sum = 0; int cnt = 0;
  for (int i = 2; i < n - 2; i++) {
    double x = 0, y = 0, z = 0;
    for (int k = -2; k <= 2; k++) { x += sxv[i + k]; y += syv[i + k]; z += szv[i + k]; }
    double nn = sqrt(x * x + y * y + z * z);
    if (nn < 1e-6) continue;
    double c = (x * mx + y * my + z * mz) / nn;
    if (c > 1) c = 1;
    if (c < -1) c = -1;
    double a = acos(c) * 57.29578;
    sum += a * a; cnt++;
  }
  swayResult = cnt ? sqrt(sum / cnt) : -1;
  Serial.printf("Balance test done: sway = %.2f deg\n", swayResult);
}

float restG = 0;

void printCheck() {
  Serial.println();
  Serial.println("============ BLASTSENSE CHECK ============");
  if (mpuOk) {
    bool g_ok = restG > 0.7 && restG < 1.3;
    Serial.printf("1) Sensor ....... %s  (SDA=D%d SCL=D%d, %.2f g)\n",
                  g_ok ? "OK" : "CHECK (reading looks odd)", sdaPin, sclPin, restG);
  } else {
    Serial.println("1) Sensor ....... FAIL  -> check white/grey wires + sensor power");
  }
  Serial.println("2) Motor+LED+Buzzer ... 3 times at start -> did you feel/see/hear them?");
  Serial.printf("3) WiFi page .... %s  (BLASTSENSE-TEST / 192.168.4.1)\n", wifiOk ? "OK" : "FAIL");
  if (!mpuOk)        Serial.println("4) Shake test ... waiting for sensor");
  else if (shakeOk)  Serial.printf("4) Shake test ... OK  (max %.1f m/s2)\n", shakeMax);
  else               Serial.println("4) Shake test ... SHAKE THE SENSOR NOW!");
  Serial.printf("6) Exposures .... %d recorded\n", evCount);
  Serial.printf("5) Baseline ..... %s\n", (baseSway > 0 && baseRt > 0) ? "saved" : "not saved yet (use the page)");
  if (mpuOk && wifiOk && shakeOk) Serial.println(">>> ALL GOOD - system ready <<<");
  Serial.println("==========================================");
  Serial.println();
}

float simValue() {
  static float t = 0;
  t += 0.15;
  float v = 0.6 + 0.4 * sin(t) + random(0, 30) / 100.0;
  if (random(0, 150) == 0) v += random(15, 40);
  return v;
}

void handleData() {
  String j = "{\"m\":";
  j += String(peakM, 2);
  j += ",\"src\":\"";
  j += mpuOk ? "mpu" : "sim";
  j += "\"}";
  peakM = 0;
  server.send(200, "application/json", j);
}

void handleSway() {
  if (!mpuOk) { server.send(200, "application/json", "{\"err\":1}"); return; }
  swayCount = 0; swayTick = 0; swayResult = -1; swayRunning = true;
  server.send(200, "application/json", "{\"ok\":1}");
}

void handleFxs() {
  int left = swayRunning ? (SWAY_N + SWAY_SKIP - swayTick) / 50 + 1 : 0;
  if (left > 10) left = 10;
  String j = "{\"running\":";
  j += swayRunning ? "true" : "false";
  j += ",\"left\":";  j += String(left);
  j += ",\"sway\":";  j += String(swayResult, 3);
  j += ",\"bs\":";    j += String(baseSway, 3);
  j += ",\"br\":";    j += String(baseRt, 0);
  j += "}";
  server.send(200, "application/json", j);
}

void handleBase() {
  if (server.hasArg("clear")) { baseSway = 0; baseRt = 0; }
  else {
    if (server.hasArg("s")) baseSway = server.arg("s").toFloat();
    if (server.hasArg("r")) baseRt = server.arg("r").toFloat();
  }
  chkCount = 0;   // خط أساس جديد: نبدأ سجل فحوص جديد
  prefs.putFloat("bs", baseSway);
  prefs.putFloat("br", baseRt);
  Serial.printf("Baseline saved: sway %.2f deg, reaction %.0f ms\n", baseSway, baseRt);
  server.send(200, "text/plain", "ok");
}

void handleLive() {   // للوحة المتابعة (عدّاد منفصل عن الصفحة الرئيسية)
  String j = "{\"m\":";
  j += String(dashPeak, 2);
  j += ",\"src\":\"";
  j += mpuOk ? "mpu" : "sim";
  j += "\"}";
  dashPeak = 0;
  server.send(200, "application/json", j);
}

void handleChk() {   // فحص متابعة جديد (توازن + رد فعل) بعد خط الأساس
  if (server.hasArg("s") && server.hasArg("r")) {
    if (chkCount == CHK_N) {
      for (int i = 1; i < CHK_N; i++) { chkT[i - 1] = chkT[i]; chkS[i - 1] = chkS[i]; chkR[i - 1] = chkR[i]; }
      chkCount--;
    }
    chkT[chkCount] = millis();
    chkS[chkCount] = server.arg("s").toFloat();
    chkR[chkCount] = server.arg("r").toFloat();
    chkCount++;
    Serial.printf("Follow-up check #%d saved\n", chkCount);
  }
  server.send(200, "text/plain", "ok");
}

void handleHist() {
  unsigned long now = millis();
  String j = "{\"bs\":";
  j += String(baseSway, 3);
  j += ",\"br\":";  j += String(baseRt, 0);
  j += ",\"thr\":"; j += String(thr, 0);
  j += ",\"chk\":[";
  for (int i = 0; i < chkCount; i++) {
    if (i) j += ",";
    j += "[";
    j += String((int)((now - chkT[i]) / 1000));
    j += ",";
    j += String(chkS[i], 3);
    j += ",";
    j += String(chkR[i], 0);
    j += "]";
  }
  j += "]}";
  server.send(200, "application/json", j);
}

void handleLog() {
  unsigned long now = millis();
  String j = "{\"total\":";
  j += String(evCount);
  j += ",\"ev\":[";
  int n = evCount < LOG_N ? evCount : LOG_N;
  for (int i = 0; i < n; i++) {
    int k = (evCount - 1 - i) % LOG_N;   // الأحدث أولًا
    if (i) j += ",";
    j += "[";
    j += String((int)((now - evT[k]) / 1000));
    j += ",";
    j += String(evP[k], 1);
    j += "]";
  }
  j += "]}";
  server.send(200, "application/json", j);
}

void handleSnd() {
  if (server.hasArg("v")) soundOn = server.arg("v").toInt() == 1;
  if (!soundOn) buzzer(false);
  server.send(200, "text/plain", "ok");
}

void handleThr() {
  if (server.hasArg("v")) thr = server.arg("v").toFloat();
  server.send(200, "text/plain", "ok");
}

// ===== تحليل الحركة لجلسات المتابعة =====
void finishMs() {
  msRunning = false;
  int n = msCount;
  if (n < 10) { msRms = -1; msSd = -1; msP95 = -1; return; }
  double s = 0, s2 = 0;
  for (int i = 0; i < n; i++) { s += msv[i]; s2 += (double)msv[i] * msv[i]; }
  double mean = s / n;
  msRms = sqrt(s2 / n);
  double v = 0;
  for (int i = 0; i < n; i++) { double d = msv[i] - mean; v += d * d; }
  msSd = sqrt(v / n);                       // الانحراف المعياري للمجتمع
  static float t[MS_N];
  for (int i = 0; i < n; i++) t[i] = msv[i];
  for (int i = 1; i < n; i++) { float k = t[i]; int j = i - 1; while (j >= 0 && t[j] > k) { t[j + 1] = t[j]; j--; } t[j + 1] = k; }
  int r = (int)ceil(0.95 * n); if (r < 1) r = 1;
  msP95 = t[r - 1];                         // المئين 95 (أقرب رتبة)
  Serial.printf("Motion session done: rms %.3f  sd %.3f  p95 %.3f\n", msRms, msSd, msP95);
}

void sendMStat() {
  String j = "{\"run\":";
  j += msRunning ? "1" : "0";
  j += ",\"n\":";   j += String(msCount);
  j += ",\"rms\":"; j += String(msRms, 3);
  j += ",\"sd\":";  j += String(msSd, 3);
  j += ",\"p95\":"; j += String(msP95, 3);
  j += ",\"br\":";  j += String(mbRms, 3);
  j += ",\"bs\":";  j += String(mbSd, 3);
  j += ",\"bp\":";  j += String(mbP95, 3);
  j += "}";
  server.send(200, "application/json", j);
}

void handleMStart() {
  if (!mpuOk) { server.send(200, "application/json", "{\"err\":1}"); return; }
  msCount = 0; msPeak = 0; msNext = millis() + 200;
  msRms = -1; msSd = -1; msP95 = -1;
  msRunning = true;
  server.send(200, "application/json", "{\"ok\":1}");
}

void handleMStat() { sendMStat(); }

void handleBridge() {   // لبرامج سمر على اللابتوب: نفس شكل /data بس بعدّاد منفصل
  String j = "{\"m\":";
  j += String(bridgePeak, 2);
  j += ",\"src\":\"";
  j += mpuOk ? "mpu" : "sim";
  j += "\"}";
  bridgePeak = 0;
  server.send(200, "application/json", j);
}

void handleMBase() {
  if (server.hasArg("clear")) { mbRms = 0; mbSd = 0; mbP95 = 0; }
  else if (msRms > 0) { mbRms = msRms; mbSd = msSd; mbP95 = msP95; }
  prefs.putFloat("mr", mbRms);
  prefs.putFloat("md", mbSd);
  prefs.putFloat("mp", mbP95);
  sendMStat();
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n\nBLASTSENSE self-check starting...");
  prefs.begin("blast", false);
  baseSway = prefs.getFloat("bs", 0);
  baseRt = prefs.getFloat("br", 0);
  mbRms = prefs.getFloat("mr", 0);
  mbSd = prefs.getFloat("md", 0);
  mbP95 = prefs.getFloat("mp", 0);
  tryConnect();
  if (!mpuOk) Serial.println("MPU6050 NOT found yet (sim data) - retrying every 2s");
  if (mpuOk) {   // قراءة وهو ساكن
    float sum = 0; int n = 0;
    for (int i = 0; i < 20; i++) { float g = readG(); if (g >= 0) { sum += g; n++; } delay(10); }
    restG = n ? sum / n : 0;
  }

  for (int i = 0; i < 3; i++) {   // اختبار الهزاز واللمبة والصفارة
    motor(true);  buzzer(true);  delay(300);
    motor(false); buzzer(false); delay(300);
  }

  wifiOk = WiFi.softAP("BLASTSENSE-TEST", "blast12345");
  Serial.print("Open: http://");
  Serial.println(WiFi.softAPIP());
  Serial.println("Dashboard: http://192.168.4.1/dashboard");
  server.on("/", []() { server.send(200, "text/html; charset=utf-8", PAGE); });
  server.on("/data", handleData);
  server.on("/thr", handleThr);
  server.on("/snd", handleSnd);
  server.on("/sway", handleSway);
  server.on("/fxs", handleFxs);
  server.on("/base", handleBase);
  server.on("/log", handleLog);
  server.on("/live", handleLive);
  server.on("/chk", handleChk);
  server.on("/hist", handleHist);
  server.on("/mstart", handleMStart);
  server.on("/mstat", handleMStat);
  server.on("/mbase", handleMBase);
  server.on("/bridge", handleBridge);
  server.on("/dashboard", []() { server.send(200, "text/html; charset=utf-8", DASH); });
  server.begin();
  printCheck();
}

void loop() {
  server.handleClient();
  static unsigned long tRead = 0, tPrint = 0, tRetry = 0;
  unsigned long now = millis();
  if (!mpuOk && now - tRetry >= 2000) {   // يعيد المحاولة لين يلقى المستشعر
    tRetry = now;
    if (tryConnect()) {
      float sum = 0; int n = 0;
      for (int i = 0; i < 20; i++) { float g = readG(); if (g >= 0) { sum += g; n++; } delay(10); }
      restG = n ? sum / n : 0;
      printCheck();
    }
  }
  if (now - tRead >= 20) {
    tRead = now;
    float m;
    if (mpuOk) {
      float ax, ay, az;
      if (readAxes(ax, ay, az)) {
        m = fabs(sqrt(ax * ax + ay * ay + az * az) - 1.0) * 9.81;
        if (swayRunning) {   // اختبار التوازن شغال: نسجل القراءات
          if (swayTick >= SWAY_SKIP && swayCount < SWAY_N) {
            sxv[swayCount] = ax; syv[swayCount] = ay; szv[swayCount] = az; swayCount++;
          }
          swayTick++;
          if (swayCount >= SWAY_N) finishSway();
        }
      } else {
        m = -1;
      }
    } else {
      m = simValue();
    }
    if (m >= 0) {
      lastM = m;
      if (msRunning && mpuOk) {   // جلسة تحليل الحركة: أعلى قراءة في كل 0.2 ثانية
        if (m > msPeak) msPeak = m;
        if (now >= msNext) {
          msv[msCount++] = msPeak; msPeak = 0; msNext += 200;
          if (msCount >= MS_N) finishMs();
        }
      }
      if (m > peakM) peakM = m;
      if (m > dashPeak) dashPeak = m;
      if (m > bridgePeak) bridgePeak = m;
      if (mpuOk && m > shakeMax) shakeMax = m;
      if (mpuOk && !shakeOk && m > 5) { shakeOk = true; printCheck(); }
      if (mpuOk && m > thr && now > coolUntil) {   // تعرض جديد
        motorUntil = now + 600;
        coolUntil = now + 1500;
        int k = evCount % LOG_N;
        evT[k] = now; evP[k] = m; evCount++;
        Serial.printf("EXPOSURE #%d: %.1f m/s2\n", evCount, m);
      } else if (mpuOk && m > thr && evCount > 0) {   // نفس التعرض: نحدّث أعلى قيمة
        int k = (evCount - 1) % LOG_N;
        if (now - evT[k] < 1500 && m > evP[k]) evP[k] = m;
      }
    }
  }
  motor(now < motorUntil);
  buzzer(now < motorUntil);
  static unsigned long tCheck = 0;
  if (now - tCheck >= 15000) { tCheck = now; printCheck(); }
  if (mpuOk && now - tPrint >= 500) {
    tPrint = now;
    Serial.printf("m=%.2f %s\n", lastM, mpuOk ? "mpu" : "sim");
  }
}
// ===== نهاية الكود (لازم يكون هذا آخر سطر) =====
