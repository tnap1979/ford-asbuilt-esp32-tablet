// Dongle control panel (served from PROGMEM). White/gold/red to match the tablet.
// Talks to the firmware's /api/* endpoints; keep this in step with main.cpp.
#pragma once
#include <Arduino.h>

static const char WEB_UI_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Ford Cluster Bench</title><style>
:root{--bg:#f3f0e9;--surf:#fff;--surf2:#eae6dc;--tx:#17171a;--t2:#6b6860;--bd:#ddd8cc;--gold:#b08a24;--red:#c8102e;--ok:#2e7d32}
@media(prefers-color-scheme:dark){:root{--bg:#0f0f11;--surf:#1a1a1e;--surf2:#26262b;--tx:#f2efe8;--t2:#9d998f;--bd:#303036;--gold:#d4af37;--red:#e5324b}}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--tx);font:15px system-ui,Segoe UI,Roboto,sans-serif}
header{position:sticky;top:0;background:var(--surf);border-bottom:2px solid var(--gold);padding:12px 16px;display:flex;align-items:center;gap:12px;flex-wrap:wrap}
h1{font-size:16px;letter-spacing:3px;margin:0;font-weight:700}.pill{font-size:12px;padding:4px 10px;border-radius:12px;background:var(--surf2);color:var(--t2)}
.pill.ok{background:var(--gold);color:#fff}.pill.bad{background:var(--red);color:#fff}
main{max-width:860px;margin:0 auto;padding:16px;display:grid;gap:14px}
.card{background:var(--surf);border:1px solid var(--bd);border-radius:14px;padding:16px}
.card h2{font-size:12px;letter-spacing:2px;color:var(--gold);margin:0 0 12px}
.row{display:flex;gap:8px;flex-wrap:wrap;align-items:center}
button{font:15px system-ui;border:0;border-radius:22px;padding:11px 18px;background:var(--surf2);color:var(--tx);cursor:pointer}
button:active{opacity:.7}button.gold{background:var(--gold);color:#fff}button.red{background:var(--red);color:#fff}
button.sel{outline:2px solid var(--gold)}
.g{display:grid;grid-template-columns:repeat(auto-fit,minmax(90px,1fr));gap:8px}
.stat{background:var(--surf2);border-radius:10px;padding:10px;text-align:center}.stat b{display:block;font-size:22px}.stat span{font-size:11px;color:var(--t2)}
input[type=range]{width:100%}input[type=text],input[type=number],input[type=password]{background:var(--bg);border:1px solid var(--bd);color:var(--tx);border-radius:8px;padding:9px;width:100%}
label{font-size:12px;color:var(--t2)}.dpad{display:grid;grid-template-columns:repeat(3,56px);gap:6px;justify-content:center}
.mono{font-family:ui-monospace,Menlo,monospace;font-size:13px;white-space:pre-wrap;background:var(--bg);border-radius:8px;padding:10px;max-height:160px;overflow:auto}
small{color:var(--t2)}.warn{color:var(--red)}
</style></head><body>
<header><h1>FORD CLUSTER BENCH</h1><span class="pill" id="can">CAN ?</span><span class="pill" id="prof">?</span><span class="pill" id="ip"></span><span class="pill" id="fps"></span></header>
<main>
<div class="card"><h2>IGNITION</h2><div class="row">
<button class="gold" onclick="pw('run')">START / RUN</button><button onclick="pw('acc')">ACC</button><button class="red" onclick="pw('off')">OFF</button>
<button onclick="api('/api/control?sweep=1')">Needle sweep</button></div></div>

<div class="card"><h2>LIVE</h2><div class="g" id="live">
<div class="stat"><b id="v_spd">0</b><span>MPH</span></div><div class="stat"><b id="v_rpm">0</b><span>RPM</span></div>
<div class="stat"><b id="v_gear">P</b><span>GEAR</span></div><div class="stat"><b id="v_boost">0</b><span>PSI</span></div>
<div class="stat"><b id="v_fuel">0</b><span>FUEL %</span></div><div class="stat"><b id="v_tq">0</b><span>REAR Nm</span></div></div></div>

<div class="card"><h2>DRIVE MODE</h2><div class="row" id="modes">
<button data-m="0" onclick="mode(0)">Normal</button><button data-m="1" onclick="mode(1)">Sport</button>
<button data-m="2" onclick="mode(2)">Eco</button><button data-m="3" onclick="mode(3)">Slippery</button><button data-m="4" onclick="mode(4)">Snow/Sand</button></div></div>

<div class="card"><h2>CLUSTER PROFILE</h2><div class="row">
<button data-p="0" onclick="setprof(0)">C2 12.3&quot; (2020+)</button><button data-p="1" onclick="setprof(1)">CGEA (Fusion/MKZ/Mondeo)</button></div>
<small>Switches the broadcast frame set. Change with the cluster powered so it re-wakes.</small></div>

<div class="card"><h2>TELLTALES</h2><div class="row" id="tt">
<button data-t="left">◀ Left</button><button data-t="right">Right ▶</button><button data-t="hazard">⚠ Hazard</button>
<button data-t="highbeam">High beam</button><button data-t="parkbrake">(P) Brake</button><button data-t="mil">Check engine</button>
<button data-t="oil">Oil</button><button data-t="abs">ABS</button><button data-t="door_fl">Door</button></div></div>

<div class="card"><h2>STEERING WHEEL MENU (0x081)</h2><div class="dpad">
<span></span><button onmousedown="btn('up')">▲</button><span></span>
<button onmousedown="btn('left')">◀</button><button onmousedown="btn('ok')">OK</button><button onmousedown="btn('right')">▶</button>
<span></span><button onmousedown="btn('down')">▼</button><span></span></div>
<div class="row" style="margin-top:8px"><button onmousedown="btn('menu')">Menu</button><button onmousedown="btn('back')">Back</button><button onmousedown="btn('view')">View</button></div></div>

<div class="card"><h2>SIM SOURCE</h2><div class="row" id="simp">
<button data-s="0" onclick="sim(0)">Auto</button><button data-s="1" onclick="sim(1)">Forza</button>
<button data-s="2" onclick="sim(2)">BeamNG</button><button data-s="3" onclick="sim(3)">PCARS2/AMS2</button></div>
<small>Forza Data Out: UDP, Dash format, this IP, port 5300. BeamNG OutGauge 4444, PCARS2 5606.</small></div>

<div class="card"><h2>AS-BUILT (module config)</h2>
<div class="row"><input id="ab_addr" type="text" placeholder="module 720" value="720" style="max-width:110px">
<input id="ab_did" type="text" placeholder="DID DE00" value="DE00" style="max-width:120px">
<button onclick="abread()">Read</button></div>
<div class="row" style="margin-top:8px"><input id="ab_data" type="text" placeholder="new hex e.g. 0101010100">
<button class="red" onclick="abwrite()">Write (unlocks)</button></div>
<div class="mono" id="ab_out">Reads/writes module configuration over UDS. Security access is unlocked automatically.</div></div>

<div class="card"><h2>ODOMETER</h2>
<div class="row"><button onclick="odo('read')">Read</button>
<input id="odo_mi" type="number" placeholder="true miles" style="max-width:150px">
<button class="red" onclick="odo('write')">Program</button></div>
<small class="warn">Cluster firmware allows increase only. Use the vehicle&#39;s true mileage — e.g. the reading carried from the original cluster in a swap.</small>
<div class="mono" id="odo_out"></div></div>

<div class="card"><h2>UDS CONSOLE</h2><div class="row"><input id="uds_in" type="text" placeholder="22 F1 90" value="22 F1 90">
<button onclick="uds()">Send to 0x720</button></div><div class="mono" id="uds_out"></div></div>

<div class="card"><h2>HOME WI-FI (optional)</h2><div class="row"><input id="ssid" placeholder="SSID" style="max-width:200px">
<input id="pass" type="password" placeholder="password" style="max-width:200px"><button onclick="wifi()">Save</button></div>
<small>Lets the dongle join your sim PC&#39;s network (AP+STA). Reboots after saving.</small></div>

<div class="card"><h2>FIRMWARE UPDATE</h2><input type="file" id="fw" accept=".bin">
<button class="gold" onclick="ota()">Upload &amp; flash</button><div class="mono" id="ota_out"></div></div>
</main>
<script>
const $=id=>document.getElementById(id);let held={};
async function api(u){try{const r=await fetch(u);return await r.json()}catch(e){return{ok:false,msg:e.message}}}
function pw(s){api('/api/power?state='+s)}
function mode(m){api('/api/theme?mode='+m);document.querySelectorAll('#modes button').forEach(b=>b.classList.toggle('sel',+b.dataset.m===m))}
function setprof(p){api('/api/control?profile='+p)}
function sim(s){api('/api/sim_profile?profile='+s);document.querySelectorAll('#simp button').forEach(b=>b.classList.toggle('sel',+b.dataset.s===s))}
function btn(k){api('/api/btn?key='+k)}
document.querySelectorAll('#tt button').forEach(b=>b.onclick=()=>{b.classList.toggle('sel');api('/api/telltale?name='+b.dataset.t+'&on='+(b.classList.contains('sel')?1:0))});
async function abread(){$('ab_out').textContent='...';const j=await api('/api/asbuilt/read?addr='+$('ab_addr').value+'&did='+$('ab_did').value);$('ab_out').textContent=j.ok?(j.addr+'  '+j.data):('ERR: '+j.msg)}
async function abwrite(){if(!confirm('Write module config? Back up first.'))return;$('ab_out').textContent='...';const j=await api('/api/asbuilt/write?addr='+$('ab_addr').value+'&did='+$('ab_did').value+'&data='+$('ab_data').value);$('ab_out').textContent=j.ok?('OK '+(j.msg||'written')):('ERR: '+j.msg)}
async function odo(a){$('odo_out').textContent='...';let u='/api/odometer?action='+a;if(a==='write')u+='&miles='+$('odo_mi').value;const j=await api(u);$('odo_out').textContent=j.ok?(a==='read'?(j.nvm_mi+' mi ('+j.nvm_km+' km)'):j.msg):('ERR: '+j.msg)}
async function uds(){$('uds_out').textContent='...';const j=await api('/api/uds?raw='+encodeURIComponent($('uds_in').value));$('uds_out').textContent=j.ok?('TX '+j.tx+'\nRX '+j.rx+'\n'+j.desc):('ERR: '+(j.msg||j.desc||'fail'))}
function wifi(){api('/api/wifi?ssid='+encodeURIComponent($('ssid').value)+'&pass='+encodeURIComponent($('pass').value)).then(j=>alert(j.msg||'saved'))}
function ota(){const f=$('fw').files[0];if(!f)return alert('pick a .bin');const fd=new FormData();fd.append('f',f);const x=new XMLHttpRequest();x.open('POST','/update');x.upload.onprogress=e=>$('ota_out').textContent='Uploading '+Math.round(e.loaded/e.total*100)+'%';x.onload=()=>{$('ota_out').textContent=x.responseText;};x.send(fd)}
async function poll(){const j=await api('/api/status');if(!j)return;
$('can').textContent='CAN '+(j.can||'?');$('can').className='pill '+(j.can==='OK'?'ok':'bad');
$('prof').textContent=j.profile;$('ip').textContent=j.ip||'';$('fps').textContent=(j.fps||0)+' fps';
$('v_spd').textContent=j.mph||0;$('v_rpm').textContent=j.rpm||0;$('v_gear').textContent=j.gear||'P';
$('v_boost').textContent=j.psi||0;$('v_fuel').textContent=j.fuel||0;$('v_tq').textContent=j.rear_tq||0;
document.querySelectorAll('#modes button').forEach(b=>b.classList.toggle('sel',+b.dataset.m===j.mode));
document.querySelectorAll('#simp button').forEach(b=>b.classList.toggle('sel',+b.dataset.s===j.sim));}
setInterval(poll,500);poll();
</script></body></html>)HTML";
