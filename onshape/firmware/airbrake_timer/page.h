#pragma once
// Phone page served at http://192.168.4.1. Self-contained: the XIAO network has no internet.
const char kPage[] PROGMEM = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Airbrake timer</title>
<style>
:root{--bg:#f4f5f7;--card:#fff;--ink:#16181d;--sub:#5d6470;--line:#dde1e6;--good:#127a3e;--warn:#b25b00;--bad:#c0262d;--accent:#1f5fd1}
@media (prefers-color-scheme:dark){:root{--bg:#111316;--card:#1b1e23;--ink:#eef0f3;--sub:#9aa2ad;--line:#2c3138;--good:#3cc274;--warn:#f0a13a;--bad:#ff6168;--accent:#6f9dff}}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--ink);font:16px/1.4 system-ui,-apple-system,Segoe UI,Roboto,sans-serif}
main{max-width:460px;margin:0 auto;padding:16px}
h1{font-size:1.1rem;margin:4px 0 12px}
.card{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:16px;margin-bottom:12px}
.chip{display:inline-block;font-weight:700;letter-spacing:.06em;padding:4px 10px;border-radius:99px;border:2px solid currentColor;font-size:.85rem}
.locked{color:var(--good)}.armed{color:var(--warn)}.released{color:var(--accent)}.fault,.offline{color:var(--bad)}
#count{font:700 4.2rem/1 ui-monospace,SFMono-Regular,Menlo,monospace;text-align:center;margin:18px 0 6px;font-variant-numeric:tabular-nums}
#sub{text-align:center;color:var(--sub);min-height:1.4em}
#conn{font-size:.85rem;color:var(--sub);float:right;margin-top:6px}
label{display:block;color:var(--sub);font-size:.9rem;margin-bottom:6px}
input{width:100%;font-size:1.4rem;padding:10px;border:1px solid var(--line);border-radius:10px;background:var(--bg);color:var(--ink)}
.row{display:flex;gap:8px;margin-top:8px}.row>*{flex:1}
button{width:100%;font-size:1.05rem;font-weight:600;padding:14px;border-radius:12px;border:1px solid var(--line);background:var(--bg);color:var(--ink);margin-top:10px}
button.quick{padding:10px;margin-top:0}
button.go{background:var(--warn);border-color:var(--warn);color:#fff}
button.stop{background:var(--bad);border-color:var(--bad);color:#fff}
button:disabled{opacity:.35}
#msg{color:var(--bad);min-height:1.3em;margin-top:8px}
details summary{cursor:pointer;font-weight:600}
.small{font-size:.85rem;color:var(--sub)}
</style></head><body><main>
<h1>Airbrake timer <span id="conn">connecting…</span></h1>

<div class="card">
  <span id="chip" class="chip offline">…</span>
  <div id="count">--</div>
  <div id="sub"></div>
</div>

<div class="card" id="armCard">
  <label for="secs">Open the fins this many seconds after I press Arm</label>
  <input id="secs" type="number" inputmode="decimal" min="1" max="900" step="0.1" value="30">
  <div class="row" style="margin-top:10px">
    <button class="quick" data-s="10">10 s</button><button class="quick" data-s="20">20 s</button>
    <button class="quick" data-s="30">30 s</button><button class="quick" data-s="60">60 s</button>
  </div>
  <button id="arm" class="go">Arm timer</button>
  <button id="cancel" class="stop">Cancel timer</button>
  <div id="msg"></div>
</div>

<div class="card">
  <details><summary>Servo test and angles</summary>
    <p class="small">Only while LOCKED with no timer running. The servo never moves back by itself.</p>
    <button id="test">Test release now</button>
    <button id="relock">Relock</button>
    <div class="row">
      <div><label for="la">Locked °</label><input id="la" type="number" min="0" max="180"></div>
      <div><label for="ra">Released °</label><input id="ra" type="number" min="0" max="180"></div>
    </div>
    <button id="angles">Save angles</button>
    <p class="small">After changing angles, check by hand that the fins are held firmly.</p>
  </details>
</div>
</main>
<script>
const $=id=>document.getElementById(id);
let st=null,deadline=0,lastOk=0,anglesFilled=false;
function fmt(ms){const t=Math.ceil(ms/100)/10;return t>=60?Math.floor(t/60)+':'+(t%60).toFixed(1).padStart(4,'0'):t.toFixed(1)}
function apply(s){st=s;lastOk=performance.now();if(s.state==='armed')deadline=performance.now()+s.remaining;
  if(!anglesFilled){$('la').value=s.locked;$('ra').value=s.released;anglesFilled=true}}
async function poll(){const c=new AbortController(),t=setTimeout(()=>c.abort(),1500);
  try{const r=await fetch('/status',{signal:c.signal,cache:'no-store'});apply(await r.json())}catch(e){}finally{clearTimeout(t)}}
async function post(path,body){$('msg').textContent='';
  try{const r=await fetch(path,{method:'POST',headers:{'Content-Type':'application/x-www-form-urlencoded'},body:new URLSearchParams(body||{})});
    const text=await r.text();if(!r.ok)throw new Error(text||('Error '+r.status));apply(JSON.parse(text))}
  catch(e){$('msg').textContent=e.message||'No connection to the board.'}}
function render(){
  const now=performance.now(),online=now-lastOk<2500;
  $('conn').textContent=online?'connected':'disconnected';
  if(!st){requestAnimationFrame(render);return}
  const s=st.state;let chip=s.toUpperCase(),count='--',sub='';
  if(s==='locked'){count=fmt(Math.round(parseFloat($('secs').value||0)*1000)||0);sub='Fins locked. Ready to arm.'}
  if(s==='armed'){const rem=Math.max(0,deadline-now);count=fmt(rem);
    sub=online?'Counting down on the board.':(rem>0?'Phone disconnected. The board is still counting (estimate shown).':'The board should have released.')}
  if(s==='released'){count='OPEN';sub='Fins released. Press Relock (in Servo test) to reset.'}
  if(s==='fault'){count='!';sub='Servo fault. Check wiring and restart the board.'}
  $('chip').textContent=online?chip:chip+' (last known)';$('chip').className='chip '+(online?s:'offline');
  $('count').textContent=count;$('sub').textContent=sub;
  const locked=s==='locked'&&online;
  $('arm').disabled=!locked;$('cancel').disabled=!(s==='armed'&&online);
  $('test').disabled=!locked;$('angles').disabled=!locked;$('relock').disabled=!(online&&(s==='released'||s==='fault'));
  for(const b of document.querySelectorAll('.quick'))b.disabled=s==='armed';
  $('secs').disabled=s==='armed';
  requestAnimationFrame(render)}
for(const b of document.querySelectorAll('.quick'))b.onclick=()=>{$('secs').value=b.dataset.s};
$('arm').onclick=()=>{const s=parseFloat($('secs').value);
  if(!(s>=1&&s<=900)){$('msg').textContent='Choose 1 to 900 seconds.';return}
  if(confirm('The fins will open '+s+' s after you press OK.\nThe timer keeps running if your phone disconnects.'))post('/arm',{seconds:s})};
$('cancel').onclick=()=>post('/cancel');
$('test').onclick=()=>{if(confirm('Release the fins NOW?'))post('/test',{confirm:'yes'})};
$('relock').onclick=()=>{if(confirm('Move the servo back to the locked angle?'))post('/relock')};
$('angles').onclick=()=>post('/angles',{locked:$('la').value,released:$('ra').value});
poll();setInterval(poll,500);requestAnimationFrame(render);
</script></body></html>)HTML";
