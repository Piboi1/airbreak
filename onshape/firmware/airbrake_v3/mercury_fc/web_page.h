// web_page.h - the phone page served by the Mercury (http://192.168.4.1). Heights in feet like the Pnut.
#pragma once
static const char PAGE_HTML[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Airbrake FC</title>
<style>
:root{--bg:#f4f5f7;--card:#fff;--ink:#1d2330;--mute:#677086;--line:#dde1e8;--ok:#13804b;--bad:#c62828;--warn:#b26a00;--acc:#2457c5}
@media(prefers-color-scheme:dark){:root{--bg:#12151b;--card:#1b2029;--ink:#e8ebf1;--mute:#9aa3b5;--line:#2c3340;--ok:#3ccf83;--bad:#ff6b6b;--warn:#f0b14a;--acc:#7aa2ff}}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--ink);font:15px/1.4 -apple-system,system-ui,sans-serif}
main{max-width:560px;margin:0 auto;padding:12px 16px 40px}
.card{background:var(--card);border:1px solid var(--line);border-radius:12px;padding:14px;margin:10px 0}
h2{font-size:13px;text-transform:uppercase;letter-spacing:.06em;color:var(--mute);margin:0 0 8px}
.big{font-size:34px;font-weight:700;letter-spacing:.02em}.row{display:flex;gap:8px;flex-wrap:wrap;align-items:center}
.grid{display:grid;grid-template-columns:1fr 1fr;gap:6px 14px}.grid div span{color:var(--mute);font-size:12px;display:block}
.grid div b{font-size:18px;font-variant-numeric:tabular-nums}
button{font:inherit;font-weight:600;border:0;border-radius:10px;padding:12px 16px;background:var(--acc);color:#fff;flex:1;min-width:120px}
button.sec{background:transparent;color:var(--acc);border:1px solid var(--line)}button.red{background:var(--bad)}button.green{background:var(--ok)}
button:disabled{opacity:.4}
label{display:block;font-size:13px;color:var(--mute);margin-top:8px}input,select{font:inherit;width:100%;padding:9px;border:1px solid var(--line);border-radius:8px;background:var(--bg);color:var(--ink)}
.ok{color:var(--ok)}.bad{color:var(--bad)}.warn{color:var(--warn)}.mute{color:var(--mute);font-size:13px}
#msg{min-height:20px;font-weight:600}.pill{display:inline-block;padding:2px 9px;border-radius:99px;border:1px solid var(--line);font-size:13px}
table{width:100%;border-collapse:collapse;font-size:14px}td{padding:6px 2px;border-top:1px solid var(--line)}a{color:var(--acc)}
details summary{cursor:pointer;color:var(--acc);margin-top:10px}
</style></head><body><main>
<div class="card"><div class="row" style="justify-content:space-between"><div class="big" id="state">…</div><div id="pills"></div></div>
<div id="sub" class="mute"></div><div id="msg"></div>
<div class="row" style="margin-top:10px"><button id="arm" class="green" onclick="post('/arm')">ARM</button>
<button id="disarm" class="sec" onclick="post('/disarm')">Disarm</button><button id="safe" class="sec" onclick="post('/safe')">Back to SAFE</button></div></div>

<div class="card"><h2>Live</h2><div class="grid">
<div><span>height</span><b id="h">–</b></div><div><span>vertical speed</span><b id="v">–</b></div>
<div><span>max height</span><b id="hmax">–</b></div><div><span>accel</span><b id="acc">–</b></div>
<div><span>apogee if no release</span><b id="pc">–</b></div><div><span>apogee if released now</span><b id="po">–</b></div>
<div><span>drag k (learned)</span><b id="k">–</b></div><div><span>time since liftoff</span><b id="tl">–</b></div>
</div><div id="flight" class="mute" style="margin-top:8px"></div></div>

<div class="card"><h2>Servo board (XIAO)</h2><div id="sv" style="font-weight:600">–</div><div id="sv2" class="mute"></div>
<div class="row" style="margin-top:10px"><button id="btest" class="red" onclick="if(confirm('Release the fins now? (ground test)'))post('/test','confirm=yes')">Test release</button>
<button id="brelock" class="sec" onclick="if(confirm('Fins back in and latch ready? Relock now.'))post('/relock')">Relock</button></div>
<details><summary>Servo angles</summary><div class="row"><div style="flex:1"><label>locked (deg)</label><input id="alock" type="number"></div>
<div style="flex:1"><label>released (deg)</label><input id="arel" type="number"></div></div>
<button class="sec" style="margin-top:8px" onclick="post('/angles','lock='+alock.value+'&rel='+arel.value)">Save angles</button></details></div>

<div class="card"><h2>Settings for this flight</h2><div id="cfglock" class="mute"></div>
<label>Mode</label><select id="mode" onchange="showMode()"><option value="1">TIMER: release at a fixed time after liftoff</option>
<option value="2">PREDICT: release to hit a target apogee</option><option value="0">LOG ONLY: never release, just record</option></select>
<div id="mTimer"><label>Release time after liftoff (s). Flight 8 opened at 3.6 s</label><input id="timer" type="number" step="0.05"></div>
<div id="mPred"><label>Target apogee (ft above pad)</label><input id="target_ft" type="number" step="1">
<label>Backup: servo releases by itself at this time after liftoff if the radio is lost (s, 0 = off)</label><input id="backup" type="number" step="0.1">
<details><summary>Drag model (from flights 7 and 8)</summary>
<label>k with fins in (x 1e-3 per m). Flights 7/8: 1.6-1.9</label><input id="k" type="number" step="0.01">
<label>Drag multiplier when the fins open. Flight 8: 3.5-6.4. Each flight's log measures it</label><input id="mult" type="number" step="0.1">
<label>Delay from decision to fins out (s)</label><input id="delay" type="number" step="0.01">
<label>Margin (ft): release when the predicted apogee is within this of the target</label><input id="margin_ft" type="number" step="1"></details></div>
<details><summary>Safety limits and launch detection</summary>
<label>Earliest release after liftoff (s)</label><input id="mins" type="number" step="0.1">
<label>Lowest release height (ft)</label><input id="minalt_ft" type="number" step="1">
<label>Launch: height above pad (ft)</label><input id="lalt_ft" type="number" step="1">
<label>Launch: upward speed (m/s)</label><input id="lv" type="number" step="0.5">
<label>Launch: accelerometer (g)</label><input id="lg" type="number" step="0.1">
<label>Longest motor burn (s)</label><input id="maxburn" type="number" step="0.1"></details>
<button id="savecfg" style="margin-top:12px;width:100%" onclick="saveCfg()">Save settings</button></div>

<div class="card"><h2>Flights</h2><div id="save" class="mute"></div><table id="fl"></table>
<button class="sec" style="margin-top:8px;width:100%" onclick="loadFlights()">Refresh list</button></div>

<div class="card"><h2>Bench test</h2><div class="mute">Runs a pretend flight through the real code: liftoff 2 s after pressing,
the servo really releases when the brain decides. Needs SAFE and the same checks as arming. Saved as a flight marked SIM.</div>
<button class="sec" style="margin-top:8px;width:100%" onclick="if(confirm('Start a simulated flight? The servo WILL move.'))post('/sim','confirm=yes')">Simulated flight</button>
<div id="fw" class="mute" style="margin-top:8px"></div></div>
</main><script>
const $=id=>document.getElementById(id);const F=['mode','timer','target_ft','backup','k','mult','delay','margin_ft','mins','minalt_ft','lalt_ft','lv','lg','maxburn'];
let lastSave=null,lastStn=0,cfgLoaded=false,lastOk=0,editing=false;
document.addEventListener('focusin',e=>{if(e.target.tagName=='INPUT'||e.target.tagName=='SELECT')editing=true});
function f(x,d=0,u=''){return x==null?'–':Number(x).toFixed(d)+u}
function msg(t,c){$('msg').textContent=t;$('msg').className=c||''}
async function post(u,b){try{const r=await fetch(u,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:b||''});msg(await r.text());poll()}catch(e){msg('no connection to the flight computer','bad')}}
function showMode(){const m=$('mode').value;$('mTimer').style.display=m=='1'?'':'none';$('mPred').style.display=m=='2'?'':'none'}
function saveCfg(){post('/cfg',F.map(n=>n+'='+encodeURIComponent($(n).value)).join('&'));editing=false;cfgLoaded=false}
const WHY=['','Mercury command','BACKUP timer','ground test','Serial','(from before reboot)'];
let s0={};async function poll(){try{const r=await fetch('/s',{cache:'no-store'});const s=await r.json();s0=s;lastOk=Date.now();lastStn=s.stn;
 if(s.save!==lastSave){lastSave=s.save;loadFlights()}
 $('state').textContent=s.state+(s.sim?' (SIM)':'');$('state').className='big '+(s.stn==1?'ok':s.stn>=2&&s.stn<=4?'warn':'');
 const modes=['LOG ONLY','TIMER '+s.cfg.timer+' s','PREDICT '+s.cfg.target_ft+' ft'];
 $('pills').innerHTML='<span class="pill">'+modes[s.mode]+'</span>';
 let sub=s.stn==0?(s.arm_problem?'<span class="bad">Cannot arm: '+s.arm_problem+'</span>':'<span class="ok">Ready to arm</span>'):
  s.stn==1?'ARMED - waiting for liftoff. Disarm before touching the rocket.'+(s.wifi_off_in?' <b>Phone Wi-Fi turns off in '+s.wifi_off_in+' s.</b>':'')+(s.resumed?' <b class="warn">Resumed after a reboot.</b>':''):s.stn==5?'Landed. Download the log, then Back to SAFE.':'IN FLIGHT';
 sub+=' &middot; battery '+f(s.vbat,2,' V')+' &middot; pressure '+(s.baro_ok?'<span class="ok">'+s.baro+'</span>':'<span class="bad">FAIL</span>')+' &middot; accel '+(s.imu_ok?'<span class="ok">ok</span>':'<span class="warn">none</span>');
 $('sub').innerHTML=sub;$('arm').disabled=s.stn!=0||!!s.arm_problem;$('disarm').disabled=s.stn!=1;$('safe').disabled=s.stn!=5;
 $('h').textContent=f(s.h,1,' ft');$('v').textContent=f(s.v,1,' ft/s');$('hmax').textContent=f(s.hmax,1,' ft');$('acc').textContent=f(s.acc,2,' g');
 $('pc').textContent=f(s.pc,1,' ft');$('po').textContent=f(s.po,1,' ft');$('k').textContent=f(s.k,2,'e-3');$('tl').textContent=s.tl>=0?f(s.tl,2,' s'):'–';
 let fl='';if(s.stn>=2){fl='burnout '+f(s.burnt,2,' s')+' &middot; release: '+(s.release?'<b>'+f(s.relt,2,' s')+'</b> at '+f(s.relh,0,' ft')+', '+f(s.relv,0,' ft/s')+' ('+s.reason+')':'none')+
  ' &middot; apogee '+(s.apot!=null?f(s.hmax,1,' ft')+' at '+f(s.apot,2,' s'):'…')+(s.mult_meas!=null?' &middot; measured open drag multiplier <b>'+f(s.mult_meas,2)+'</b>':'')+' &middot; peak '+f(s.accpk,1,' g');}
 $('flight').innerHTML=fl;
 $('sv').innerHTML=!s.sv_link?'<span class="bad">NOT HEARD'+(s.sv_age>0?' for '+(s.sv_age/1000).toFixed(1)+' s':'')+'</span>':
  (!s.sv_hears?'<span class="bad">ONE-WAY LINK: it cannot hear the Mercury</span> &middot; ':'')+(s.sv_rel?'<span class="warn">RELEASED</span> ('+WHY[s.sv_why]+')':'<span class="ok">LOCKED</span>')+' &middot; signal '+s.sv_rssi+' dBm'+(s.sv_rssi<-75?' <span class="warn">(weak: check the XIAO antenna)</span>':'');
 $('sv2').textContent='angles: locked '+s.sv_lock+' / released '+s.sv_relang+(s.sv_backup?' · backup timer running':'');
 const gnd=(s.stn==0||s.stn==5)&&s.sv_link&&s.sv_hears;$('btest').disabled=!gnd||s.sv_rel;$('brelock').disabled=!gnd;
 $('cfglock').textContent=s.stn==0?'':'Settings are locked while armed / in flight.';$('savecfg').disabled=s.stn!=0;
 if(!cfgLoaded&&!editing){F.forEach(n=>$(n).value=s.cfg[n]);$('alock').value=s.sv_lock||'';$('arel').value=s.sv_relang||'';showMode();cfgLoaded=true}
 $('save').textContent=s.save+' · RAM log '+s.log_n+'/'+s.log_cap;$('fw').textContent=s.fw;
}catch(e){if(Date.now()-lastOk>3000){$('state').textContent=lastStn==1?'ARMED, Wi-Fi off':'NO LINK';$('sub').textContent=lastStn==1?'Normal: the phone Wi-Fi turns off after arming to save battery. The Mercury was armed when last seen; green blinking LEDs mean it still is. To get this page back, hold the BOOT button 2 s, then rejoin AIRBRAKE-FC.':'Phone is not connected to AIRBRAKE-FC (the flight computer keeps working on its own).'}}}
async function loadFlights(){try{const r=await fetch('/flights');const l=await r.json();l.sort((a,b)=>b.no-a.no);
 $('fl').innerHTML=l.length?l.map(x=>{const s=x.summary;const d=s?((s.sim?'SIM · ':'')+s.mode+' · apogee '+f(s.apogee_ft,0,' ft')+(s.released?' · release '+f(s.release_s,2,' s'):' · no release')):(s0.stn>=2&&s0.stn<=4?'(recording…)':'(no summary: the Mercury lost power before it finished)');
 return '<tr><td>#'+x.no+'</td><td>'+d+'</td><td><a href="/log?n='+x.no+'">CSV</a></td><td><a href="#" onclick="if(confirm(\'Delete flight '+x.no+'?\'))post(\'/del\',\'n='+x.no+'\').then(loadFlights);return false">del</a></td></tr>'}).join(''):'<tr><td class="mute">no flights saved yet</td></tr>'}catch(e){}}
poll();loadFlights();setInterval(poll,500);
</script></body></html>)HTML";
