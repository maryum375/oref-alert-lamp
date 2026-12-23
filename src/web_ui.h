#pragma once

#include <Arduino.h>

// ──────────────────────────────────────────────
// The lamp's web UI: one page with three tabs (status / areas / settings) plus
// first-time setup. Served by BOTH web servers. No external resources: it must
// work on the lamp's own hotspot, which has no internet.
// Device/user text is inserted with textContent only (SSIDs are untrusted).
// ──────────────────────────────────────────────

const char UI_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="he" dir="rtl"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>מנורת התרעה</title>
<link rel="stylesheet" href="/app.css">
</head><body>
<main id="view"></main>
<nav id="nav" aria-label="ניווט ראשי" hidden>
<a href="#home">מצב</a><a href="#areas">אזורים</a><a href="#settings">הגדרות</a>
</nav>
<script src="/app.js"></script>
</body></html>)HTML";

const char UI_CSS[] PROGMEM = R"CSS(*{box-sizing:border-box}
[hidden]{display:none!important}
body{margin:0;min-height:100vh;display:flex;flex-direction:column;background:#F1F4F6;color:#14202B;font:16px/1.4 system-ui,"Segoe UI",Arial,sans-serif}
main{flex:1;width:100%;max-width:480px;margin:0 auto;padding:24px 20px 96px;display:flex;flex-direction:column;gap:16px}
h1{margin:0;font-size:24px}h1.small{font-size:17px;font-weight:600}h2{margin:0;font-size:17px}
button,input{font:inherit;color:inherit}
button,.btn{min-height:48px;padding:0 16px;border:1px solid #B9C4CC;border-radius:12px;background:#fff;font-weight:600;cursor:pointer}
button:disabled{opacity:.5;cursor:default}
:focus-visible{outline:3px solid #1F5FBF;outline-offset:2px}
button.main{border:0;background:#1F5FBF;color:#fff}
button.danger{border-color:#B3121D;color:#B3121D}
button.link{border:0;background:none;color:#1F5FBF;min-height:44px;padding:0 8px}
button.add{border:2px dashed #1F5FBF;background:none;color:#1F5FBF;min-height:56px}
label.f{display:flex;flex-direction:column;gap:6px;font-size:15px;font-weight:600}
input[type=text],input[type=search],input[type=password],input[type=number]{width:100%;min-height:48px;padding:0 14px;border:1px solid #8996A0;border-radius:12px;background:#fff;font-weight:400;font-size:16px}
input[type=range]{width:100%;height:44px;margin:0;accent-color:#1F5FBF}
label.chk{display:flex;align-items:center;gap:10px;min-height:44px}
label.chk input{width:22px;height:22px;margin:0;accent-color:#1F5FBF}
.card{background:#fff;border-radius:14px;padding:16px;display:flex;flex-direction:column;gap:12px}
.row{display:flex;align-items:center;justify-content:space-between;gap:10px}
.row>.grow{flex:1;min-width:0;display:flex;flex-direction:column}
.muted{color:#4A5965;font-size:15px}.ok{color:#0B6B5D;font-weight:600}
.err{color:#B3121D;font-weight:600}
.item{background:#fff;border-radius:12px;padding:6px 14px}
.item button{min-height:44px;padding:0 12px;border-color:#8996A0;font-weight:400;font-size:15px;border-radius:10px}
.item button.link{font-size:15px;color:#4A5965}
button.p{background:#B3121D;border-color:#B3121D!important;color:#fff}
button.s{background:#8A4B00;border-color:#8A4B00!important;color:#fff}
button.n{background:#4A5965;border-color:#4A5965!important;color:#fff}
.lv-p{color:#B3121D}.lv-s{color:#8A4B00}.lv-n{color:#4A5965}
.zones,.letters,.three,.regions{display:grid;gap:6px}
.zones{grid-template-columns:repeat(5,minmax(0,1fr));gap:4px}
.letters{grid-template-columns:repeat(7,minmax(0,1fr))}
.three{grid-template-columns:repeat(3,minmax(0,1fr))}
.regions{grid-template-columns:repeat(2,minmax(0,1fr));gap:10px}
.zones button,.letters button{border:0;padding:0;min-height:44px}
button.on{background:#1F5FBF;color:#fff}
.regions button{min-height:72px;text-align:right;border:2px solid #fff;display:flex;flex-direction:column;justify-content:center}
.regions button.rp{border-color:#B3121D}.regions button.rs{border-color:#8A4B00}
.regions span{font-weight:400;font-size:14px;color:#4A5965}
.net{width:100%;min-height:56px;border:2px solid #D8DFE4;display:flex;align-items:center;justify-content:space-between;overflow-wrap:anywhere;text-align:right}
.net.sel{border-color:#1F5FBF}.net span{font-weight:400;color:#4A5965}
.hero{display:flex;flex-direction:column;align-items:center;gap:16px;padding:16px 0;text-align:center}
.hero svg{width:208px;height:208px;max-width:60vw}
.hero .big{font-size:34px;font-weight:700;line-height:1.2}
.bar{position:sticky;bottom:72px;display:flex;align-items:center;justify-content:space-between;gap:12px;padding:10px 0;background:#F1F4F6}
.two,.four{display:grid;gap:6px}.two{grid-template-columns:repeat(2,minmax(0,1fr))}.four{grid-template-columns:repeat(4,minmax(0,1fr))}
.four button{padding:0}
.kv{padding:6px 0;border-bottom:1px solid #EEF1F3}.kv:last-child{border-bottom:0}.kv b{text-align:left;overflow-wrap:anywhere}
pre.log{margin:0;height:300px;overflow:auto;padding:10px;border-radius:10px;background:#14202B;color:#E8EDF1;font:12px/1.5 ui-monospace,Consolas,monospace;white-space:pre-wrap;overflow-wrap:anywhere;text-align:left}
details summary{min-height:44px;display:flex;align-items:center;cursor:pointer;color:#1F5FBF;font-weight:600}
details pre.log{height:auto;max-height:300px}
a.btn{display:flex;align-items:center;justify-content:center;text-decoration:none;color:#14202B}
a.back{min-height:44px;display:flex;align-items:center;color:#1F5FBF;font-weight:600}
.conn{display:flex;align-items:center;justify-content:center;gap:10px;font-weight:600}
.conn .dot{width:14px;height:14px;border-radius:50%;flex:0 0 auto}
.conn.good{color:#0B6B5D}.conn.good .dot{background:#0B6B5D}
.conn.bad{color:#B3121D}.conn.bad .dot{background:#B3121D}
nav{position:fixed;bottom:0;left:0;right:0;display:grid;grid-template-columns:repeat(3,minmax(0,1fr));background:#fff;border-top:1px solid #D8DFE4}
nav a{padding:22px 0;text-align:center;text-decoration:none;color:#14202B}
nav a[aria-current]{font-weight:700;color:#1F5FBF}
body.p{background:#B3121D;color:#fff}
body.s{background:#8A4B00;color:#fff}
body.p .muted,body.s .muted{color:#fff}
body.x .big{color:#7A4300}
)CSS";

const char DEV_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="he" dir="rtl"><head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>מנורת התרעה · פיתוח</title>
<link rel="stylesheet" href="/app.css">
</head><body>
<main>
<div class="row"><h1>כלי פיתוח</h1><a class="back" href="/">לעמוד הראשי</a></div>
<div class="muted">עמוד פנימי לבדיקות ותחזוקה. שינויים כאן משפיעים על המנורה מיד.</div>

<section class="card" aria-labelledby="h-st">
<h2 id="h-st">מצב</h2>
<div id="kv"></div>
<details><summary>כל הנתונים (JSON)</summary><pre id="raw" class="log" dir="ltr"></pre></details>
</section>

<section class="card" aria-labelledby="h-led">
<h2 id="h-led">נורית</h2>
<div class="three">
<label class="f">GPIO<input id="pin" type="number" inputmode="numeric" min="0" max="30"></label>
<label class="f">פיקסלים<input id="count" type="number" inputmode="numeric" min="1" max="1024"></label>
<label class="f">בהירות %<input id="bri" type="number" inputmode="numeric" min="1" max="100"></label>
</div>
<div class="muted">הבדיקה משתמשת בערכים שבשדות לכמה שניות, ואז חוזרת להגדרה השמורה.</div>
<div class="two">
<button type="button" class="p" data-test="primary">דפוס ראשי</button>
<button type="button" class="s" data-test="secondary">דפוס משני</button>
<button type="button" data-test="pixels">פיקסלים</button>
<button type="button" data-test="off">כבוי</button>
</div>
<button type="button" class="main" id="saveLed">שמירת הגדרות הנורית</button>
<div class="muted" role="status" id="ledMsg"></div>
</section>

<section class="card" aria-labelledby="h-sim">
<h2 id="h-sim">דימוי התרעה</h2>
<div class="muted">מזריק התרעה דרך קוד ההתאמה האמיתי ל־12 שניות. בזמן הזה המנורה לא בודקת התרעות אמיתיות.</div>
<div class="three">
<button type="button" class="p" data-sim="p">ראשית</button>
<button type="button" class="s" data-sim="s">משנית</button>
<button type="button" data-sim="c">ניקוי</button>
</div>
<div class="muted" role="status" id="simMsg"></div>
</section>

<section class="card" aria-labelledby="h-wev">
<h2 id="h-wev">היסטוריית WiFi</h2>
<div class="muted">20 האירועים האחרונים מאז ההפעלה. נמחקת בהפעלה מחדש.</div>
<div id="wev"></div>
</section>

<section class="card" aria-labelledby="h-wifi">
<h2 id="h-wifi">חיסכון בחשמל ב־WiFi</h2>
<div class="f" id="wsLabel">כבוי: הרדיו ער תמיד וצורך יותר חשמל. לבדיקת ניתוקים בלבד.</div>
<div class="two" role="group" aria-labelledby="wsLabel" id="ws"></div>
<div class="muted" role="status" id="wsMsg"></div>
</section>

<section class="card" aria-labelledby="h-upd">
<h2 id="h-upd">עדכוני קושחה</h2>
<label class="f">תדירות בדיקה לעדכונים<select id="upd">
<option value="120">כל 2 דקות (פיתוח)</option>
<option value="600">כל 10 דקות</option>
<option value="1800">כל 30 דקות (מומלץ)</option>
<option value="3600">כל שעה</option>
<option value="21600">כל 6 שעות</option>
<option value="0">כבוי (בדיקה ידנית בלבד)</option>
</select></label>
<div class="two">
<button type="button" id="saveUpd">שמירה</button>
<button type="button" id="checkUpd">בדיקה עכשיו</button>
</div>
<div class="muted" role="status" id="updMsg"></div>
</section>

<section class="card" aria-labelledby="h-log">
<h2 id="h-log">לוג חי</h2>
<div class="f" id="lvlLabel">רמת תיעוד (נשמרת במכשיר)</div>
<div class="four" role="group" aria-labelledby="lvlLabel" id="lvl"></div>
<pre class="log" id="log" dir="ltr" tabindex="0" aria-label="לוג"></pre>
<div class="muted" role="status" id="logMsg"></div>
<div class="three">
<button type="button" id="pause">השהיה</button>
<button type="button" id="clear">ניקוי</button>
<a class="btn" href="/logs.txt" download="alert-lamp.log">הורדה</a>
</div>
</section>

<section class="card" aria-labelledby="h-act">
<h2 id="h-act">פעולות</h2>
<button type="button" id="restart">הפעלה מחדש</button>
<button type="button" class="danger" id="reset">איפוס מוחלט</button>
<div class="muted" role="status" id="actMsg"></div>
</section>
</main>
<script src="/dev.js"></script>
</body></html>)HTML";

const char DEV_JS[] PROGMEM = R"JS('use strict';
const $=id=>document.getElementById(id),sleep=ms=>new Promise(r=>setTimeout(r,ms));
async function req(u,body,ms){const c=new AbortController(),t=setTimeout(()=>c.abort(),ms||9000);
  try{return await fetch(u,body?{method:'POST',body:new URLSearchParams(body),signal:c.signal}:{cache:'no-store',signal:c.signal});}finally{clearTimeout(t);}}
async function post(u,body,msg,okText){
  try{const r=await req(u,body);msg.textContent=r.ok?okText:((await r.text())||'נכשל');return r.ok;}
  catch(e){msg.textContent='אין תשובה מהמנורה';return false;}}
// two taps instead of a browser dialog, as on the settings page
function twoTap(b,second,run){const first=b.textContent;let armed=0;
  b.onclick=()=>{if(!armed){armed=1;b.textContent=second;setTimeout(()=>{armed=0;b.textContent=first;},5000);return;}armed=0;b.textContent=first;run();};}
// fields the user has touched are never overwritten by the status refresh
const edited=new Set();
for(const id of['pin','count','bri','upd'])$(id).addEventListener(id==='upd'?'change':'input',()=>edited.add(id));
const fill=(id,v)=>{if(!edited.has(id)&&document.activeElement!==$(id))$(id).value=v;};
const LV=['ERROR','WARN','INFO','DEBUG'];let st=null,lvl=-1,ws=-1;
function ago(ms){const s=Math.round(ms/1000);return s<60?s+' שניות':s<3600?Math.round(s/60)+' דקות':Math.round(s/3600)+' שעות';}
function up(s){const d=Math.floor(s/86400),h=Math.floor(s%86400/3600),m=Math.floor(s%3600/60);return (d?d+' ימים ':'')+h+' שעות '+m+' דקות';}
function row(k,v,cls){const r=document.createElement('div');r.className='row kv';const a=document.createElement('span');a.className='muted';a.textContent=k;
  const b=document.createElement('b');b.textContent=v;if(cls)b.className=cls;b.dir='auto';r.append(a,b);return r;}
async function refresh(){
  try{st=await (await req('/status')).json();}catch(e){$('kv').replaceChildren(row('מצב','אין תשובה מהמנורה','err'));return;}
  const a=st.alerts||{},o=st.ota||{},wd=st.wifi_diag||{};
  const alert=a.primary?'התרעה ראשית':a.secondary?'התרעה משנית':a.prewarning?'התרעה מקדימה':'אין';
  $('kv').replaceChildren(
    row('גרסה',st.version),row('זמן פעולה',up(st.uptime_s)),row('מצב עבודה',st.mode==='portal'?'נקודת גישה פתוחה':'רגיל'),
    row('WiFi',st.wifi_status===3?st.sta_ssid:'לא מחובר',st.wifi_status===3?'':'err'),row('עוצמת אות',st.rssi+' dBm'),row('כתובת',st.ip),
    row('נתונים מפיקוד העורף',a.data_ok?'תקין · לפני '+ago(a.last_success_ms_ago):'אין נתונים',a.data_ok?'ok':'err'),
    row('בדיקות / כשלים',a.polls+' / '+a.fails+' · HTTP '+a.http),row('התרעה',alert+(a.sim?' (בדיקה)':''),a.primary||a.secondary||a.prewarning?'err':''),
    row('עדכון',o.updating?'מתקין '+o.latest:o.last_error?'שגיאה: '+o.last_error:(o.latest||'?')+(o.latest&&o.latest!==o.current?' זמין':' · מעודכן'),o.last_error?'err':''),
    row('חתימת עדכונים',(o.sig_selftest?'בדיקה עצמית תקינה':'הבדיקה העצמית נכשלה')+(o.trial?' · גרסה בתקופת ניסיון':'')+(o.last_verify?' · '+o.last_verify:''),o.sig_selftest?'':'err'),
    row('נקודת גישה',wd.bssid?wd.bssid+' · ערוץ '+wd.channel+(wd.ap_changes?' · החלפות '+wd.ap_changes:''):'-'),
    row('ניתוקי WiFi',(wd.disconnects||0)+' (יציאות יזומות '+(wd.leaves||0)+')'+(wd.last_reason?' · אחרון: '+wd.last_reason_name+' לפני '+ago(wd.last_disconnect_ms_ago):'')+' · beacon timeouts '+(wd.beacon_timeouts||0),wd.disconnects||wd.beacon_timeouts?'err':''),
    row('זיכרון פנוי',Math.round(st.heap/1024)+' KB'));
  $('raw').textContent=JSON.stringify(st,null,1);
  const KN={disconnect:'ניתוק',associated:'התחברות',beacon_timeout:'אבדו אותות',ap_change:'החלפת נקודת גישה'};
  const ev=(wd.events||[]).slice().reverse();
  $('wev').replaceChildren(...(ev.length?ev.map(e=>row(KN[e.kind]||e.kind,
    'לפני '+ago(e.ago_ms)+(e.reason_name?' · '+e.reason_name:'')+(e.channel?' · ערוץ '+e.channel:'')+(e.rssi?' · '+e.rssi+' dBm':'')+(e.bssid?' · '+e.bssid:''),
    e.kind==='disconnect'||e.kind==='beacon_timeout'?'err':'')):[row('אין אירועים','')]));
  fill('pin',st.led_pin);fill('count',st.led_count);fill('bri',st.led_bri);{const u=$('upd'),v=String(st.update_interval);if(![...u.options].some(o=>o.value===v)){const o=document.createElement('option');o.value=v;o.textContent='כל '+v+' שניות';u.append(o);}fill('upd',v);}
  if(st.log_level!==lvl){lvl=st.log_level;drawLvl();}
  const w=st.wifi_sleep?1:0;if(w!==ws){ws=w;drawWs();}
}
function drawLvl(){$('lvl').replaceChildren(...LV.map((n,i)=>{const b=document.createElement('button');b.type='button';b.textContent=n;
  b.setAttribute('aria-pressed',i===lvl);if(i===lvl)b.className='on';
  b.onclick=async()=>{if(await post('/savedev',{loglevel:i},$('logMsg'),'רמת התיעוד נשמרה: '+n)){lvl=i;drawLvl();}};return b;}));}
function drawWs(){$('ws').replaceChildren(...[['פועל',1],['כבוי',0]].map(([n,v])=>{const b=document.createElement('button');b.type='button';b.textContent=n;
  b.setAttribute('aria-pressed',v===ws);if(v===ws)b.className='on';
  b.onclick=async()=>{if(await post('/savedev',{wsleep:v},$('wsMsg'),'חיסכון בחשמל: '+n)){ws=v;drawWs();}};return b;}));}
const led=()=>({pin:$('pin').value,count:$('count').value,bri:$('bri').value});
document.querySelectorAll('[data-test]').forEach(b=>b.onclick=()=>post('/test?'+new URLSearchParams({m:b.dataset.test,...led()}),null,$('ledMsg'),'בודק: '+b.textContent));
$('saveLed').onclick=async()=>{const v=led();
  if(st&&+v.pin!==st.led_pin&&!confirm('לשנות את ה־GPIO ל־'+v.pin+'? אם הנורית לא מחוברת אליו, היא לא תאיר בהתרעות.'))return;
  if(await post('/savedev',v,$('ledMsg'),'נשמר: GPIO '+v.pin+' · '+v.count+' פיקסלים · '+v.bri+'%')){['pin','count','bri'].forEach(i=>edited.delete(i));refresh();}};
document.querySelectorAll('[data-sim]').forEach(b=>b.onclick=()=>post('/sim',{m:b.dataset.sim},$('simMsg'),b.dataset.sim==='c'?'הדימוי נוקה':'מוזרקת התרעה '+b.textContent+' ל־12 שניות'));
$('saveUpd').onclick=async()=>{if(await post('/savedev',{upd_int:$('upd').value},$('updMsg'),'נשמר')){edited.delete('upd');refresh();}};
$('checkUpd').onclick=async e=>{const b=e.target,m=$('updMsg'),c0=((st||{}).ota||{}).checks||0;b.disabled=true;m.textContent='בודק…';
  try{if(!(await req('/updcheck',{x:1})).ok)throw 0;let done=0;
    for(let i=0;i<45&&!done;i++){await sleep(1000);let s;try{s=await (await req('/status')).json();}catch(e){m.textContent='ייתכן שמתקין עדכון. אל תנתקו את החשמל.';continue;}
      const o=s.ota;if(o.checks>c0&&(!o.busy||o.updating)){done=1;m.textContent=o.updating?'מתקין גרסה '+o.latest+'…':o.last_error?'שגיאה: '+o.last_error:o.latest===o.current?'הגרסה מעודכנת':'זמינה גרסה '+o.latest;}}
    if(!done)m.textContent='הבדיקה לא הסתיימה בזמן';}catch(e){m.textContent='הבדיקה נכשלה';}b.disabled=false;};
// live log: 1 s short-poll of /logs.json?since=<seq>
let seq=0,paused=false;
async function pollLog(){if(paused)return;let d;try{d=await (await req('/logs.json?since='+seq)).json();}catch(e){return;}
  const v=$('log'),bottom=v.scrollTop+v.clientHeight>=v.scrollHeight-4;
  if(d.dropped>0)v.append('… '+d.dropped+' lines dropped …\n');
  for(const l of d.lines||[])v.append('['+l.t+'ms] '+l.lv+' '+(l.tag?l.tag+': ':'')+l.msg+'\n');
  while(v.childNodes.length>300)v.firstChild.remove();
  if(typeof d.seq==='number')seq=d.seq;if(bottom)v.scrollTop=v.scrollHeight;}
$('pause').onclick=e=>{paused=!paused;e.target.textContent=paused?'המשך':'השהיה';e.target.setAttribute('aria-pressed',paused);if(!paused)pollLog();};
$('clear').onclick=async()=>{if(await post('/logclear',{x:1},$('logMsg'),'הלוג נוקה')){$('log').textContent='';}};
twoTap($('restart'),'לחצו שוב להפעלה מחדש',()=>post('/restart',{x:1},$('actMsg'),'מופעל מחדש…'));
twoTap($('reset'),'לחצו שוב כדי למחוק הכול',()=>post('/reset',{x:1},$('actMsg'),'נמחק. המנורה מופעלת מחדש…'));
refresh();setInterval(()=>{if(!document.hidden)refresh();},3000);
pollLog();setInterval(()=>{if(!document.hidden)pollLog();},1000);
)JS";

const char UI_JS[] PROGMEM = R"JS('use strict';
const view=document.getElementById('view'),nav=document.getElementById('nav');
const NATION=['כל הארץ','ברחבי הארץ','בחלק מהאזורים בארץ'];
const ZONES=[['צפון',['גולן','קצרין','גליל עליון','גליל תחתון','קו העימות','תבור','בקעת בית שאן']],['חיפה',['חיפה','קריות','חוף הכרמל','יערות הכרמל','ואדי ערה','מנשה']],['מרכז',['דן','ירקון','שרון','חפר','השפלה','דרום השפלה']],['מזרח',['ירושלים','בית שמש','יהודה','שומרון','בקעה','ים המלח']],['דרום',['לכיש','מערב לכיש','עוטף עזה','מערב הנגב','מרכז הנגב','דרום הנגב','ערבה','אילת']]];
const LV={p:'ראשי',s:'משני','':'ללא התרעה'};
let st=null,misses=0,areas=null,draft=null,dirty=false,saveMsg='',saving=false;
let av={view:'mine',q:'',zone:0,region:'',letter:''};
let setup={step:1,ssid:'',pass:''};
// first setup exists only on the hotspot: /connect and /save are not served otherwise
const isSetup=()=>!!st&&st.mode==='portal'&&!st.complete;

// el('button.main',{onclick:f},'text',child…): text always goes through textContent
function el(sel,props,...kids){
  const [t,...c]=sel.split('.');const e=document.createElement(t||'div');if(c.length)e.className=c.join(' ');
  for(const k in props||{}){if(k.startsWith('on'))e[k]=props[k];else if(k in e&&k!=='list')e[k]=props[k];else e.setAttribute(k,props[k]);}
  for(const k of kids)if(k!=null&&k!==false)e.append(k);
  return e;
}
const btn=(sel,text,f,extra)=>el('button'+sel,Object.assign({type:'button',onclick:f},extra||{}),text);
async function req(u,body,ms){
  const c=new AbortController(),t=setTimeout(()=>c.abort(),ms||9000);
  try{return await fetch(u,body?{method:'POST',body:new URLSearchParams(body),signal:c.signal}:{cache:'no-store',signal:c.signal});}
  finally{clearTimeout(t);}
}
const getj=async u=>{const r=await req(u);if(!r.ok)throw new Error(r.status);return r.json();};
const sleep=ms=>new Promise(r=>setTimeout(r,ms));

// ── status ──
async function refresh(){
  try{st=await getj('/status');misses=0;}catch(e){misses++;}
  if(isSetup()){nav.hidden=true;return;}
  if(tab()==='home')drawHome();
}
const RING='<svg aria-hidden="true" viewBox="0 0 208 208" fill="none" stroke="currentColor" stroke-linecap="round" stroke-linejoin="round">';
const DOTS='<circle cx="104" cy="104" r="88" stroke-width="14" stroke-dasharray="0 34.56"/>';
const ART={calm:RING+DOTS+'<path d="M72 106l22 22 44-46" stroke-width="12"/></svg>',
 alert:RING+DOTS+'<path d="M104 58v56" stroke-width="16"/><path d="M104 146v.1" stroke-width="20"/></svg>',
 off:RING+'<circle cx="104" cy="104" r="88" stroke-width="3" stroke-dasharray="10 10"/><path d="M76 76l56 56M132 76l-56 56" stroke-width="12"/></svg>'};
// Anything that is not proven to be working must never look calm.
function state(){
  const a=(st&&st.alerts)||{},sim=a.sim?' (בדיקה)':'';
  if(!st||misses>=2)return{k:'x',art:'off',big:'אין קשר למנורה',a:'העמוד לא מקבל תשובה מהמנורה',b:'ודאו שהמנורה מחוברת לחשמל ולרשת'};
  if(a.primary)return{k:'p',art:'alert',big:'התרעה באזור ראשי'+sim,a:a.primary_area,b:'פעלו לפי הנחיות פיקוד העורף'};
  if(a.secondary)return{k:'s',art:'alert',big:'התרעה באזור משני'+sim,a:a.secondary_area,b:'פעלו לפי הנחיות פיקוד העורף'};
  if(a.prewarning)return{k:'s',art:'alert',big:'צפויות התרעות'+sim,a:a.primary_area||a.secondary_area,b:'פעלו לפי הנחיות פיקוד העורף'};
  if(!st.has_areas)return{k:'x',art:'off',big:'לא נבחרו אזורים',a:'המנורה לא תתריע',b:'בחרו אזורים בלשונית אזורים'};
  if(!a.data_ok){
    if(!a.ever_ok&&st.uptime_s<30)return{k:'',art:'off',big:'מתחבר…',a:'ממתין לנתונים מפיקוד העורף',b:''};
    return{k:'x',art:'off',big:'אין נתונים',a:'המנורה לא תתריע עד שהחיבור יחזור',b:'עד אז השתמשו באפליקציית פיקוד העורף.'};
  }
  return{k:'',art:'calm',big:'רגוע',a:'אין התרעות באזורים שלך',b:'',ok:1};
}
function choices(){
  const o=[];if(!st)return o;
  for(const r of st.region_p||[])o.push(['כל '+r,'p']);for(const a of st.primary||[])o.push([a,'p']);
  for(const r of st.region_s||[])o.push(['כל '+r,'s']);for(const a of st.secondary||[])o.push([a,'s']);
  return o.filter(([l])=>!NATION.includes(l));
}
let homeKey='';
function drawHome(){
  const s=state();document.body.className=s.k;
  const key=JSON.stringify([s,choices()]);if(key===homeKey&&view.dataset.tab==='home')return;homeKey=key;
  const hero=el('section.hero',{role:s.k?'alert':'status'});
  const art=el('div');art.innerHTML=ART[s.art];if(!s.k&&s.ok)art.style.color='#0B6B5D';if(s.k==='x')art.style.color='#7A4300';
  hero.append(art,el('div.big',{},s.big),el('div',{},s.a||''));
  if(s.b)hero.append(el('div.muted',{},s.b));
  const kids=[el('h1.small',{},'מנורת התרעה'),hero];
  // green only for data actually received; nothing while still starting up
  if(st&&misses<2&&s.k!=='p'&&s.k!=='s'&&s.big!=='מתחבר…'){
    const fresh=!!(st.alerts&&st.alerts.data_ok);
    kids.push(el('div.conn'+(fresh?'.good':'.bad'),{},el('span.dot',{'aria-hidden':'true'}),fresh?'מחובר לפיקוד העורף':'תקלה בחיבור לפיקוד העורף'));
  }
  if(s.k!=='p'&&s.k!=='s'){
    const c=choices();
    if(c.length){const card=el('section.card');c.slice(0,4).forEach(([l,v])=>card.append(el('div.row',{},el('span.muted',{},LV[v]),el('b',{},l))));
      if(c.length>4)card.append(el('div.muted',{},'ועוד '+(c.length-4)));kids.push(card);}
    const m=el('div.muted',{role:'status'});
    kids.push(btn('','בדיקת הנורית',async()=>{try{const r=await req('/test?m=primary');m.textContent=r.ok?'הנורית מהבהבת באדום ל־6 שניות (בדיקה)':'הבדיקה נכשלה';}catch(e){m.textContent='אין תשובה מהמנורה';}}),m);
  }
  view.dataset.tab='home';view.replaceChildren(...kids);
}

// ── areas ──
async function loadAreas(){
  if(!areas){
    const j=await getj('/areas.json');areas={byRegion:{},region:{}};
    j.d.forEach(d=>areas.byRegion[d]=[]);
    j.a.forEach(([d,l])=>{const r=j.d[d];areas.region[l]=r;if(!NATION.includes(l))areas.byRegion[r].push(l);});
    const known=ZONES.flatMap(z=>z[1]);const extra=Object.keys(areas.byRegion).filter(r=>!known.includes(r));
    areas.zones=ZONES.map(([n,rs])=>[n,rs.filter(r=>areas.byRegion[r])]);
    if(extra.length)areas.zones.push(['אחר',extra]);   // a region missing from ZONES stays selectable
  }
  if(!draft){draft=new Map();
    for(const r of st.region_p)draft.set('r:'+r,'p');for(const r of st.region_s)draft.set('r:'+r,'s');
    for(const a of st.primary)draft.set('a:'+a,'p');for(const a of st.secondary)draft.set('a:'+a,'s');
    for(const a of st.excluded)draft.set('a:'+a,'');
    for(const n of NATION)draft.delete('a:'+n);}
}
const regionLv=r=>draft.get('r:'+r)||'';
const areaLv=a=>draft.has('a:'+a)?draft.get('a:'+a):regionLv(areas.region[a]);
function put(k,v){if(v==null)draft.delete(k);else draft.set(k,v);dirty=true;saveMsg='';drawAreas();}
function setRegion(r,v){
  // a "none" exception only means something under a selected region
  if(!v)for(const a of areas.byRegion[r])if(draft.get('a:'+a)==='')draft.delete('a:'+a);
  put('r:'+r,v||null);
}
function tapArea(a,k){const want=areaLv(a)===k?'':k,inh=regionLv(areas.region[a]);put('a:'+a,want===inh?null:want);}
function pair(lv,tap,name){return ['p','s'].map(k=>btn(lv===k?'.'+k:'',LV[k],()=>tap(k),{'aria-pressed':lv===k,'aria-label':name+' '+LV[k]}));}
function areaRow(a,sub){return el('div.item.row',{},el('div.grow',{},el('b',{},a),sub?el('span.muted',{},sub):null),...pair(areaLv(a),k=>tapArea(a,k),a));}
function drawAreas(){
  const keep=document.activeElement&&document.activeElement.id==='q',k=[];
  const go=v=>()=>{av.view=v;av.q='';drawAreas();scrollTo(0,0);};
  if(av.view==='mine'){
    k.push(el('h1',{},'האזורים שלי'));
    for(const [key,v] of draft){const l=key.slice(2),isR=key[0]==='r',n=isR&&areas.byRegion[l]?areas.byRegion[l].length:0;
      const known=isR?areas.byRegion[l]:areas.region[l];
      k.push(el('div.item.row',{},el('div.grow',{},el('b',{},isR?'כל '+l:l),el(known?'span.muted':'span.err',{},!known?'לא מופיע ברשימה הרשמית':isR?'מחוז שלם · '+n+' אזורים':v===''?'חריג מהמחוז':'אזור')),el('b.lv-'+(v||'n'),{},LV[v]),btn('.link','הסרה',()=>isR?setRegion(l,''):put(key,null),{'aria-label':'הסרת '+l})));}
    if(!draft.size)k.push(el('div',{},'עדיין לא נבחרו אזורים, והמנורה לא תתריע.'));
    k.push(btn('.add','הוספת מחוז או אזור',go('add')));
  }else if(av.view==='add'){
    k.push(el('div.row',{},el('h1',{},'הוספה'),btn('.link','חזרה',go('mine'))));
    k.push(el('label.f',{},'חיפוש מחוז או אזור',el('input',{type:'search',id:'q',value:av.q,placeholder:'למשל: באר שבע',oninput:e=>{av.q=e.target.value;drawAreas();}})));
    const q=av.q.trim();
    if(q){
      const rs=Object.keys(areas.byRegion).filter(r=>r.includes(q)),as=Object.keys(areas.region).filter(a=>a.includes(q)&&!NATION.includes(a));
      as.sort((a,b)=>b.startsWith(q)-a.startsWith(q));
      const hits=[...rs.map(r=>['r',r]),...as.map(a=>['a',a])];
      for(const [t,l] of hits.slice(0,5))k.push(t==='a'?areaRow(l,'מחוז '+areas.region[l]):el('div.item.row',{},el('div.grow',{},el('b',{},'כל '+l),el('span.muted',{},'מחוז · '+areas.byRegion[l].length+' אזורים')),...pair(regionLv(l),x=>setRegion(l,regionLv(l)===x?'':x),'כל '+l)));
      k.push(el('div.muted',{role:'status'},!hits.length?'לא נמצאו תוצאות. נסו חלק מהשם.':hits.length>5?'עוד '+(hits.length-5)+' תוצאות. הקלידו עוד כדי לצמצם.':''));
    }else{
      const z=el('div.zones',{role:'group','aria-label':'חלק הארץ'});z.style.gridTemplateColumns='repeat('+areas.zones.length+',minmax(0,1fr))';
      areas.zones.forEach(([n],i)=>z.append(btn(i===av.zone?'.on':'',n,()=>{av.zone=i;drawAreas();},{'aria-pressed':i===av.zone})));k.push(z);
      const g=el('div.regions');
      for(const r of areas.zones[av.zone][1]){const v=regionLv(r),own=areas.byRegion[r].filter(a=>draft.has('a:'+a)&&draft.get('a:'+a)).length;
        g.append(el('button'+(v?'.r'+v:''),{type:'button',onclick:()=>{av.region=r;av.letter=(areas.byRegion[r][0]||'')[0];go('region')();}},el('b',{},r),el('span',{},v?'כל המחוז · '+LV[v]:own?own+' נבחרו':areas.byRegion[r].length+' אזורים')));}
      k.push(g);
    }
  }else{
    const r=av.region,list=areas.byRegion[r];
    k.push(el('div.row',{},el('h1',{},r),btn('.link','לכל המחוזות',go('add'))));
    const three=el('div.three');for(const [n,v,c] of [['ללא','','n'],['ראשי','p','p'],['משני','s','s']])three.append(btn(regionLv(r)===v?'.'+c:'',n,()=>setRegion(r,v),{'aria-pressed':regionLv(r)===v}));
    k.push(el('div.card',{},el('h2',{},'כל המחוז · '+list.length+' אזורים'),three),el('div.muted',{},'או בחרו אזור מסוים לפי האות הראשונה:'));
    const ls=el('div.letters',{role:'group','aria-label':'אות ראשונה'});
    for(const ch of new Set(list.map(a=>a[0])))ls.append(btn(ch===av.letter?'.on':'',ch,()=>{av.letter=ch;drawAreas();},{'aria-pressed':ch===av.letter}));
    k.push(ls,...list.filter(a=>a[0]===av.letter).map(a=>areaRow(a)));
  }
  const n=draft.size,setupMode=isSetup();
  k.push(el('div.bar',{},el('span'+(saveMsg?'.err':''),{role:'status'},saveMsg||(dirty?'יש שינויים שלא נשמרו':n===1?'בחירה אחת':n+' בחירות')),
    btn('.main',saving?'שומר…':setupMode?'שמירה והפעלה':dirty?'שמירה':'נשמר',saveAreas,{disabled:saving||(!dirty&&!setupMode)})));
  view.dataset.tab='areas';view.replaceChildren(...k);
  if(keep){const i=document.getElementById('q');if(i){i.focus();i.setSelectionRange(i.value.length,i.value.length);}}
}
function payload(){
  const o={p:[],s:[],rp:[],rs:[],x:[]};
  for(const [k,v] of draft){const l=k.slice(2);if(k[0]==='r'){if(v)o['r'+v].push(l);}else o[v||'x'].push(l);}
  return JSON.stringify(o);
}
async function saveAreas(){
  if(![...draft.values()].some(Boolean)&&!confirm('לא נבחרו אזורים, והמנורה לא תתריע. לשמור בכל זאת?'))return;
  saving=true;drawAreas();
  const sent=payload();
  try{
    const b={areas:sent};let u='/saveareas';
    if(isSetup()){u='/save';b.ssid=setup.ssid;b.pass=setup.pass;if(setup.open)b.clearpass='1';}
    const r=await req(u,b);
    if(!r.ok)saveMsg=(await r.text())||'השמירה נכשלה';
    else{saveMsg='';if(payload()===sent)dirty=false;
      if(u==='/save'){view.replaceChildren(el('h1',{},'ההגדרות נשמרו'),el('div',{},'המנורה מופעלת מחדש ומתחברת לרשת. חברו את הטלפון לרשת הביתית ופתחו את http://alertlamp.local'));return;}
      await refresh();}
  }catch(e){saveMsg='אין תשובה מהמנורה. השינויים לא אושרו, נסו שוב.';}
  finally{saving=false;}
  if(tab()==='areas'||isSetup())drawAreas();
}

// ── wifi form (first setup and "change network") ──
function wifiForm(onDone){
  const box=el('div.card'),list=el('div',{role:'group','aria-label':'רשתות שנמצאו'}),m=el('div.muted',{role:'status'});
  list.style.cssText='display:flex;flex-direction:column;gap:8px';
  let nets=[];
  const ssid=el('input',{type:'text',autocomplete:'off',value:setup.ssid}),pass=el('input',{type:'password',autocomplete:'off'});
  const open=el('input',{type:'checkbox'});
  const mark=()=>[...list.children].forEach((b,i)=>b.classList.toggle('sel',nets[i].ssid===ssid.value));
  ssid.oninput=mark;
  async function scan(){
    sb.disabled=true;m.textContent='סורק רשתות…';
    try{
      let r;for(let i=0;i<15;i++){r=await req('/scan.json');if(r.status!==202)break;await sleep(1000);}
      if(r.status!==200)throw 0;
      nets=(await r.json()).filter((n,i,a)=>n.ssid&&a.findIndex(x=>x.ssid===n.ssid)===i);
      list.replaceChildren(...nets.slice(0,12).map(n=>el('button.net',{type:'button',onclick:()=>{ssid.value=n.ssid;open.checked=!n.sec;mark();pass.focus();}},el('b',{},n.ssid),el('span',{},n.rssi>-60?'אות חזק':n.rssi>-75?'אות בינוני':'אות חלש'))));
      nets=nets.slice(0,12);mark();m.textContent=nets.length?'':'לא נמצאו רשתות';
    }catch(e){m.textContent='הסריקה נכשלה. נסו שוב.';}
    sb.disabled=false;
  }
  const sb=btn('','סריקת רשתות',scan);
  const goBtn=btn('.main',!isSetup()?'שמירה והפעלה מחדש':'התחברות והמשך לבחירת אזורים',async()=>{
    const s=ssid.value.trim(),same=st.hasPass&&s===st.ssid;
    if(!s){m.textContent='הזינו שם רשת';return;}
    if(!pass.value&&!open.checked&&!same){m.textContent='הזינו סיסמה, או סמנו שהרשת פתוחה';return;}
    setup.ssid=s;setup.pass=open.checked?'':pass.value;setup.open=open.checked;
    goBtn.disabled=true;try{await onDone(m);}catch(e){m.textContent='אין תשובה מהמנורה. נסו שוב.';}goBtn.disabled=false;
  });
  box.append(sb,list,el('div.muted',{},'הרשת לא מופיעה? המנורה תומכת רק ברשתות 2.4GHz.'),
    el('label.f',{},'שם הרשת',ssid),el('label.f',{},!isSetup()?'סיסמה (ריק: ללא שינוי, באותה רשת)':'סיסמה',pass),
    el('label.chk',{},el('input',{type:'checkbox',onchange:e=>pass.type=e.target.checked?'text':'password'}),'הצגת הסיסמה'),
    el('label.chk',{},open,'רשת פתוחה, ללא סיסמה'),goBtn,m);
  return box;
}
// try the credentials while the hotspot stays up (setup / portal only)
async function tryConnect(m){
  const b={ssid:setup.ssid,pass:setup.pass};if(setup.open)b.clearpass='1';
  const r=await req('/connect',b);if(!r.ok){m.textContent=await r.text();return false;}
  m.textContent='מתחבר אל '+setup.ssid+'…';
  for(let i=0;i<25;i++){
    await sleep(1000);let s;try{s=await getj('/status');}catch(e){continue;}
    if(s.wifi_status===3&&s.sta_ssid===setup.ssid){st=s;return true;}
    if(i>3&&s.wifi_status===4){m.textContent='החיבור נכשל. בדקו את הסיסמה.';return false;}
    if(i>8&&s.wifi_status===1){m.textContent='הרשת לא נמצאה.';return false;}
  }
  m.textContent='לא התחבר תוך 25 שניות.';return false;
}
function drawSetup(){
  document.body.className='';nav.hidden=true;view.dataset.tab='setup';
  if(!setup.ssid)setup.ssid=st.ssid||'';
  view.replaceChildren(el('div.muted',{},'שלב 1 מתוך 2'),el('h1',{},'לאיזו רשת להתחבר?'),wifiForm(async m=>{
    if(!await tryConnect(m))return;
    await loadAreas();setup.step=2;av.view='add';drawAreas();scrollTo(0,0);
  }));
}

// ── settings ──
function drawSettings(){
  document.body.className='';view.dataset.tab='settings';
  const lab=el('span',{},'בהירות: '+st.led_bri+'%'),bm=el('div.muted',{role:'status'});
  const r=el('input',{type:'range',min:1,max:100,value:st.led_bri,oninput:()=>lab.textContent='בהירות: '+r.value+'%'});
  r.value=st.led_bri;
  const bri=el('section.card',{},el('label.f',{},lab,r),btn('','שמירת הבהירות',async()=>{
    try{const x=await req('/saveled',{bri:r.value});bm.textContent=x.ok?'נשמר':(await x.text())||'השמירה נכשלה';if(x.ok)st.led_bri=+r.value;}catch(e){bm.textContent='אין תשובה מהמנורה';}}),bm);
  const slot=el('div');
  const wifi=el('section.card',{},el('h2',{},'רשת WiFi'),el('div.row',{},el('span.muted',{},'רשת שמורה'),el('b',{},st.ssid||'')),el('div.row',{},el('span.muted',{},'כתובת'),el('b',{dir:'ltr'},st.ip)),
    btn('','החלפת רשת',e=>{e.target.hidden=true;setup.ssid=st.ssid;slot.replaceChildren(wifiForm(async m=>{
      if(st.mode==='portal'){if(!await tryConnect(m))return;}
      else if(!confirm('המנורה תופעל מחדש ותתחבר לרשת החדשה. אם החיבור ייכשל, היא תפתח נקודת גישה להגדרה. להמשיך?'))return;
      const b={ssid:setup.ssid,pass:setup.pass};if(setup.open)b.clearpass='1';
      const x=await req('/savenet',b);m.textContent=x.ok?'נשמר. המנורה מופעלת מחדש…':await x.text();}));}),slot);
  const um=el('div.muted',{role:'status'}),o=st.ota||{};
  const ver=el('section.card',{},el('h2',{},'גרסה'),el('div.row',{},el('span.muted',{},'מותקנת'),el('b',{dir:'ltr'},st.version)),btn('','בדיקת עדכון',async e=>{
    e.target.disabled=true;um.textContent='בודק…';const c0=(st.ota||{}).checks||0;
    try{const x=await req('/updcheck',{x:1});if(!x.ok)throw 0;
      let done=false;for(let i=0;i<45&&!done;i++){await sleep(1000);let s;try{s=await getj('/status');}catch(e){um.textContent='ייתכן שמתקין עדכון. נתקו את החשמל רק לאחר שהנורית תחזור לפעול.';continue;}
        const n=s.ota;if(n.checks>c0){st=s;done=true;um.textContent=n.updating?'מתקין גרסה '+n.latest+'…':n.last_error?'שגיאה: '+n.last_error:n.latest===n.current?'הגרסה מעודכנת':'הגרסה האחרונה: '+n.latest;}}
    }catch(e){um.textContent='הבדיקה נכשלה';}e.target.disabled=false;}),um);
  let armed=0;const rm=el('div.muted',{role:'status'});
  const rst=btn('.danger','איפוס מוחלט',async()=>{
    if(!armed){armed=1;rst.textContent='לחצו שוב כדי למחוק הכול';setTimeout(()=>{armed=0;rst.textContent='איפוס מוחלט';},5000);return;}
    try{const x=await req('/reset',{x:1});rm.textContent=x.ok?'נמחק. המנורה מופעלת מחדש…':'האיפוס נכשל';}catch(e){rm.textContent='אין תשובה מהמנורה';}});
  const head=st.wifi_status===3?el('div.ok',{},'המנורה ממשיכה להתריע גם כשהעמוד הזה פתוח'):el('div.err',{},'המנורה לא מחוברת לרשת ולא תתריע');
  view.replaceChildren(el('h1',{},'הגדרות'),head,bri,wifi,ver,el('section.card',{},el('h2',{},'איפוס המכשיר'),el('div.muted',{},'מוחק את הרשת, האזורים וכל ההגדרות.'),rst,rm));
}

// ── routing ──
const tab=()=>{if(isSetup())return 'setup';const t=location.hash.slice(1);return t==='areas'||t==='settings'?t:'home';};
async function route(){
  const t=tab();nav.hidden=t==='setup';
  for(const a of nav.children)if(a.hash==='#'+t)a.setAttribute('aria-current','page');else a.removeAttribute('aria-current');
  if(!st){drawHome();return;}
  if(t==='setup'){if(setup.step===1)drawSetup();return;}
  if(t==='home'){view.dataset.tab='';drawHome();}
  else if(t==='settings'){drawSettings();}
  else{document.body.className='';
    try{await loadAreas();if(tab()==='areas')drawAreas();}
    catch(e){if(tab()==='areas'){view.dataset.tab='areas';view.replaceChildren(el('h1',{},'אזורים'),el('div.err',{},'טעינת האזורים נכשלה'),btn('','ניסיון נוסף',route));}}}
}
window.addEventListener('hashchange',()=>{scrollTo(0,0);route();});
window.addEventListener('beforeunload',e=>{if(dirty&&!isSetup())e.preventDefault();});
(async()=>{await refresh();await route();(async function loop(){for(;;){await sleep(3000);const had=!!st;if(!document.hidden)await refresh();if(!had&&st)await route();}})();})();
)JS";
