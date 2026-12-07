#pragma once

#include <Arduino.h>

// ============================================================================
// Modern Dark-Mode Automotive Web GUI (Embedded in PROGMEM)
// ============================================================================
// Provides full interactive control:
//   - Push-to-Start Button (Engine Start / Stop with pulsing halo)
//   - Physical Ignition Mode Switch (OFF / ACC / RUN)
//   - Dedicated Ford C2 Drive Mode Buttons (Normal, Sport, Eco, Slippery, Sand)
//   - Steering Wheel Cluster Menu Controls (0x081: Up, Down, OK/Hold, Back, Menu, View)
//   - Real-Time Live Gauges (RPM, Speed, Gear, Boost, Throttle/Brake, AWD Torque)
//   - Telltale Controls (Handbrake, Hazard, Turn Signals, High Beam)

static const char PAGE_INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0, maximum-scale=1.0, user-scalable=no">
<title id="pageTitle">Ford C2 Cluster Sim Controller v0.29</title>
<style>
:root {
  --bg-color: #0b0e14;
  --card-bg: #151a23;
  --card-border: #242c3d;
  --text-main: #f0f3f6;
  --text-muted: #8b949e;
  --accent-blue: #00d2ff;
  --accent-red: #ff1744;
  --accent-green: #00e676;
  --accent-yellow: #ffd600;
  --accent-orange: #ff9100;
  --accent-purple: #d500f9;
}
* { box-sizing: border-box; margin: 0; padding: 0; font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, Helvetica, Arial, sans-serif; user-select: none; }
body { background: var(--bg-color); color: var(--text-main); min-height: 100vh; padding: 16px; display: flex; flex-direction: column; align-items: center; }
.container { width: 100%; max-width: 900px; display: flex; flex-direction: column; gap: 16px; }

/* Top Header */
.header { display: flex; justify-content: space-between; align-items: center; background: var(--card-bg); padding: 14px 20px; border-radius: 12px; border: 1px solid var(--card-border); }
.header h1 { font-size: 1.15rem; font-weight: 700; letter-spacing: 1px; text-transform: uppercase; color: var(--accent-blue); }
.status-pill { display: flex; align-items: center; gap: 8px; font-size: 0.8rem; font-weight: 600; padding: 4px 12px; border-radius: 20px; background: rgba(0,230,118,0.1); color: var(--accent-green); border: 1px solid rgba(0,230,118,0.3); }
.status-pill.offline { background: rgba(255,23,68,0.1); color: var(--accent-red); border-color: rgba(255,23,68,0.3); }
.status-dot { width: 8px; height: 8px; border-radius: 50%; background: currentColor; }

/* Main Control Grid */
.control-grid { display: grid; grid-template-columns: 1fr 1fr; gap: 16px; }
@media (max-width: 700px) { .control-grid { grid-template-columns: 1fr; } }

.card { background: var(--card-bg); border: 1px solid var(--card-border); border-radius: 14px; padding: 20px; display: flex; flex-direction: column; gap: 14px; position: relative; }
.card-title { font-size: 0.85rem; font-weight: 700; text-transform: uppercase; letter-spacing: 1.2px; color: var(--text-muted); }

/* Start/Stop Push Button */
.starter-container { display: flex; flex-direction: column; align-items: center; justify-content: center; padding: 10px 0; gap: 16px; }
.start-button {
  width: 140px; height: 140px; border-radius: 50%;
  background: radial-gradient(circle, #2a313d 0%, #151a21 70%, #0d1117 100%);
  border: 4px solid #3d4756;
  color: #fff; display: flex; flex-direction: column; align-items: center; justify-content: center;
  box-shadow: 0 0 25px rgba(0,0,0,0.8), inset 0 2px 4px rgba(255,255,255,0.2);
  cursor: pointer; transition: all 0.2s cubic-bezier(0.4, 0, 0.2, 1);
  position: relative; outline: none;
}
.start-button:active { transform: scale(0.95); box-shadow: 0 0 10px rgba(0,0,0,0.9); }
.start-button.run {
  border-color: var(--accent-green);
  box-shadow: 0 0 35px rgba(0,230,118,0.4), inset 0 0 15px rgba(0,230,118,0.2);
}
.start-button.acc {
  border-color: var(--accent-yellow);
  box-shadow: 0 0 30px rgba(255,214,0,0.3);
}
.start-led {
  width: 32px; height: 6px; border-radius: 3px; background: #3d4756; margin-bottom: 6px;
  transition: all 0.3s;
}
.start-button.run .start-led { background: var(--accent-green); box-shadow: 0 0 10px var(--accent-green); }
.start-button.acc .start-led { background: var(--accent-yellow); box-shadow: 0 0 10px var(--accent-yellow); }
.btn-txt-top { font-size: 0.75rem; font-weight: 800; letter-spacing: 2px; color: #a0aec0; }
.btn-txt-mid { font-size: 1.15rem; font-weight: 900; letter-spacing: 2.5px; margin: 2px 0; }
.btn-txt-bot { font-size: 0.75rem; font-weight: 800; letter-spacing: 2px; color: #a0aec0; }

.ign-switch-row { display: flex; gap: 8px; width: 100%; }
.ign-btn {
  flex: 1; padding: 10px; border-radius: 8px; border: 1px solid var(--card-border);
  background: #1c2331; color: var(--text-muted); font-size: 0.8rem; font-weight: 700;
  text-align: center; cursor: pointer; transition: all 0.2s;
}
.ign-btn.active { background: #2b3648; color: #fff; border-color: var(--accent-blue); }
.ign-btn.active.run { color: var(--accent-green); border-color: var(--accent-green); }
.ign-btn.active.acc { color: var(--accent-yellow); border-color: var(--accent-yellow); }

/* Dedicated Drive Modes */
.modes-grid { display: grid; grid-template-columns: 1fr; gap: 10px; }
.mode-btn {
  display: flex; align-items: center; justify-content: space-between; padding: 14px 18px;
  border-radius: 10px; border: 1px solid var(--card-border); background: #19212d;
  color: var(--text-main); font-size: 0.95rem; font-weight: 700; cursor: pointer;
  transition: all 0.2s cubic-bezier(0.4, 0, 0.2, 1);
}
.mode-btn:hover { background: #222b3a; }
.mode-btn .badge { font-size: 0.75rem; font-weight: 800; padding: 4px 10px; border-radius: 6px; background: rgba(255,255,255,0.08); }

.mode-btn.active.normal { border-color: var(--accent-blue); background: rgba(0,210,255,0.12); color: var(--accent-blue); box-shadow: 0 0 15px rgba(0,210,255,0.2); }
.mode-btn.active.sport  { border-color: var(--accent-red);  background: rgba(255,23,68,0.15);  color: var(--accent-red);  box-shadow: 0 0 18px rgba(255,23,68,0.3); }
.mode-btn.active.eco    { border-color: var(--accent-green); background: rgba(0,230,118,0.15); color: var(--accent-green); box-shadow: 0 0 15px rgba(0,230,118,0.2); }
.mode-btn.active.slip   { border-color: #2979ff;            background: rgba(41,121,255,0.15); color: #2979ff;           box-shadow: 0 0 15px rgba(41,121,255,0.2); }
.mode-btn.active.sand   { border-color: var(--accent-orange); background: rgba(255,145,0,0.15); color: var(--accent-orange); box-shadow: 0 0 15px rgba(255,145,0,0.2); }

/* Live Telemetry Display Card */
.tele-strip { display: grid; grid-template-columns: repeat(4, 1fr); gap: 12px; }
@media (max-width: 600px) { .tele-strip { grid-template-columns: repeat(2, 1fr); } }
.tele-box { background: #1a222f; border: 1px solid var(--card-border); border-radius: 10px; padding: 12px; text-align: center; }
.tele-val { font-size: 1.45rem; font-weight: 800; color: var(--text-main); margin-top: 4px; }
.tele-lbl { font-size: 0.7rem; font-weight: 700; color: var(--text-muted); text-transform: uppercase; }

/* Progress Bars */
.bar-wrap { display: flex; flex-direction: column; gap: 8px; }
.bar-row { display: flex; align-items: center; gap: 10px; font-size: 0.75rem; font-weight: 700; color: var(--text-muted); }
.bar-track { flex: 1; height: 10px; border-radius: 5px; background: #242c3d; overflow: hidden; position: relative; }
.bar-fill { height: 100%; border-radius: 5px; background: var(--accent-blue); width: 0%; transition: width 0.1s linear; }
.bar-fill.thr { background: var(--accent-green); }
.bar-fill.brk { background: var(--accent-red); }
.bar-fill.bst { background: var(--accent-yellow); }
.bar-fill.awd { background: var(--accent-purple); }

/* Telltale Switches */
.telltale-row { display: grid; grid-template-columns: repeat(5, 1fr); gap: 10px; }
.tt-btn {
  padding: 12px 6px; border-radius: 10px; border: 1px solid var(--card-border);
  background: #19212d; color: var(--text-muted); font-size: 0.85rem; font-weight: 800;
  text-align: center; cursor: pointer; transition: all 0.2s; display: flex; flex-direction: column; align-items: center; gap: 4px;
}
.tt-btn.active { color: #fff; }
.tt-btn.active.prk { border-color: var(--accent-red); color: var(--accent-red); background: rgba(255,23,68,0.15); box-shadow: 0 0 10px rgba(255,23,68,0.2); }
.tt-btn.active.turn { border-color: var(--accent-green); color: var(--accent-green); background: rgba(0,230,118,0.15); }
.tt-btn.active.beam { border-color: var(--accent-blue); color: var(--accent-blue); background: rgba(0,210,255,0.15); }

/* Steering Wheel Menu Controls (0x081) */
.steer-wrap { display: grid; grid-template-columns: 1.2fr 0.8fr; gap: 16px; align-items: center; }
@media (max-width: 600px) { .steer-wrap { grid-template-columns: 1fr; } }
.dpad-grid {
  display: grid; grid-template-columns: repeat(3, 1fr); gap: 8px;
  max-width: 300px; width: 100%; margin: 0 auto;
}
.sw-btn {
  padding: 14px 8px; border-radius: 12px; border: 1px solid var(--card-border);
  background: #19212d; color: var(--text-main); font-size: 0.85rem; font-weight: 800;
  text-align: center; cursor: pointer; touch-action: none; transition: all 0.1s ease;
  display: flex; flex-direction: column; align-items: center; justify-content: center; gap: 3px;
}
.sw-btn:hover { background: #222b3a; }
.sw-btn.pressed {
  transform: scale(0.94); border-color: var(--accent-blue);
  background: rgba(0,210,255,0.18); color: var(--accent-blue);
  box-shadow: 0 0 14px rgba(0,210,255,0.3);
}
.sw-btn.ok-btn {
  border-radius: 50%; aspect-ratio: 1 / 1; background: radial-gradient(circle, #283344 0%, #171e29 85%);
  border: 2px solid #39485e;
}
.sw-btn.ok-btn.pressed {
  border-color: var(--accent-green); color: var(--accent-green);
  background: rgba(0,230,118,0.18); box-shadow: 0 0 16px rgba(0,230,118,0.35);
}
.sw-sub { font-size: 0.62rem; font-weight: 700; color: var(--text-muted); letter-spacing: 0.5px; }
.sw-side-stack { display: flex; flex-direction: column; gap: 10px; }
.sw-hint { font-size: 0.72rem; color: var(--text-muted); text-align: center; margin-top: 2px; }

/* Header Pills & System/FOTA Card */
.pill-row { display: flex; flex-wrap: wrap; gap: 8px; justify-content: flex-end; }
.status-pill.warn { background: rgba(255,214,0,0.12); color: var(--accent-yellow); border-color: rgba(255,214,0,0.35); }
.setup-grid { display: grid; grid-template-columns: 1fr 1fr; gap: 16px; }
@media (max-width: 700px) { .setup-grid { grid-template-columns: 1fr; } .header { flex-direction: column; align-items: flex-start; gap: 10px; } }
.sys-box { background: #19212d; border: 1px solid var(--card-border); border-radius: 10px; padding: 14px; display: flex; flex-direction: column; gap: 10px; }
.sys-lbl { font-size: 0.78rem; font-weight: 700; color: var(--text-main); text-transform: uppercase; letter-spacing: 0.8px; }
.field-in { width: 100%; padding: 10px 12px; border-radius: 8px; border: 1px solid var(--card-border); background: #0f141d; color: var(--text-main); font-size: 0.88rem; outline: none; }
.field-in:focus { border-color: var(--accent-blue); }
.act-btn { padding: 10px 14px; border-radius: 8px; border: 1px solid var(--accent-blue); background: rgba(0,210,255,0.15); color: var(--accent-blue); font-size: 0.82rem; font-weight: 800; cursor: pointer; text-align: center; }
.act-btn:hover { background: rgba(0,210,255,0.25); }
.act-btn.sec { border-color: var(--card-border); background: #222b3a; color: var(--text-muted); }
.ota-msg { font-size: 0.78rem; color: var(--text-muted); min-height: 1.1em; }

/* Bench Simulation Sliders */
.slider-grid { display: grid; grid-template-columns: 1fr 1fr; gap: 12px; }
@media (max-width: 650px) { .slider-grid { grid-template-columns: 1fr; } }
.slider-box { display: flex; flex-direction: column; gap: 6px; background: rgba(0,0,0,0.25); border: 1px solid var(--card-border); border-radius: 10px; padding: 10px 14px; }
.slider-hdr { display: flex; justify-content: space-between; align-items: center; font-size: 0.78rem; font-weight: 700; color: var(--text-muted); text-transform: uppercase; }
.slider-val { font-family: monospace; font-size: 0.85rem; font-weight: 800; color: var(--accent-blue); }
.slider-ctrl { -webkit-appearance: none; width: 100%; height: 6px; border-radius: 3px; background: #242c3d; outline: none; cursor: pointer; }
.slider-ctrl::-webkit-slider-thumb { -webkit-appearance: none; appearance: none; width: 18px; height: 18px; border-radius: 50%; background: var(--accent-blue); cursor: pointer; box-shadow: 0 0 8px rgba(0,210,255,0.6); }

/* Gear Selector Bar */
.gear-bar { display: flex; gap: 6px; overflow-x: auto; padding: 4px 0; }
.gear-btn { flex: 1; min-width: 44px; padding: 10px 4px; border-radius: 8px; border: 1px solid var(--card-border); background: #19212d; color: var(--text-muted); font-family: monospace; font-size: 0.9rem; font-weight: 800; text-align: center; cursor: pointer; transition: all 0.15s; }
.gear-btn:hover { background: #222b3a; }
.gear-btn.active { border-color: var(--accent-blue); color: #fff; background: rgba(0,210,255,0.25); box-shadow: 0 0 10px rgba(0,210,255,0.3); }

/* Telltale Button Variants */
.tt-btn.active.warn { border-color: var(--accent-orange); color: var(--accent-orange); background: rgba(255,145,0,0.18); box-shadow: 0 0 10px rgba(255,145,0,0.25); }
.tt-btn.active.yel  { border-color: var(--accent-yellow); color: var(--accent-yellow); background: rgba(255,214,0,0.18); box-shadow: 0 0 10px rgba(255,214,0,0.25); }
.tt-btn.active.fog  { border-color: #00e676; color: #00e676; background: rgba(0,230,118,0.15); box-shadow: 0 0 10px rgba(0,230,118,0.25); }
.tt-btn.active.door { border-color: var(--accent-red); color: var(--accent-red); background: rgba(255,23,68,0.15); box-shadow: 0 0 10px rgba(255,23,68,0.25); }

</style>
</head>
<body>
<div class="container">

  <!-- Header -->
  <div class="header">
    <div>
      <h1>Ford C2 12.3" Cluster Controller <span id="fwVersion" style="font-size:0.75rem; color:var(--accent-blue);">v0.33 [MEDIA LATENCY FIX & RDAP ACK]</span></h1>
      <div id="netInfo" style="font-size:0.75rem; color:var(--text-muted); margin-top:2px;">Mr. DIY ESP32 &bull; AP 192.168.4.1</div>
    </div>
    <div class="pill-row">
      <div id="canPill" class="status-pill warn">
        <div class="status-dot"></div>
        <span id="canTxt">CAN INIT</span>
      </div>
      <div id="statusPill" class="status-pill offline">
        <div class="status-dot"></div>
        <span id="statusTxt">STANDBY</span>
      </div>
      <div id="modePill" class="status-pill" onclick="toggleBenchMode()" style="cursor:pointer;" title="One-touch Vehicle-Safe (passive, BLE on) <-> Bench Sim (broadcast, BLE off). Always boots Vehicle-Safe.">
        <div class="status-dot"></div>
        <span id="modeTxt">MODE&hellip;</span>
      </div>
      <div id="logPill" class="status-pill" onclick="toggleLogging()" style="cursor:pointer;" title="Manual recording of all CAN traffic + sensors to the SD card (for diagnosis / tracking). Off by default; works in either mode. Tap to start/stop.">
        <div class="status-dot"></div>
        <span id="logTxt">LOG OFF</span>
      </div>
      <div id="bus2Pill" class="status-pill" onclick="cycleBus2()" style="cursor:pointer;" title="Second CAN bus (Waveshare transceiver on GPIO17/16). Auto-detects the second OBD pair (listen-only). Tap to switch AUTO / OFF.">
        <div class="status-dot"></div>
        <span id="bus2Txt">BUS2&hellip;</span>
      </div>
    </div>
  </div>

  <!-- Tab bar (groups the cards below; assignment is by card title in JS) -->
  <div class="tabbar" id="tabbar">
    <button class="tabbtn active" data-tab="cluster" onclick="showTab('cluster')">Cluster / Sim</button>
    <button class="tabbtn" data-tab="asbuilt" onclick="showTab('asbuilt')">As-Built</button>
    <button class="tabbtn" data-tab="diag" onclick="showTab('diag')">Diagnostics</button>
    <button class="tabbtn" data-tab="system" onclick="showTab('system')">System</button>
    <button class="tabbtn carmode" onclick="toCarMode()" title="Reboot into Car mode: Bluetooth on for the apps. ~6s.">&larr; Car Mode</button>
  </div>
  <style>
  .tabbar{display:flex;gap:6px;flex-wrap:wrap;margin:16px 0 2px}
  .tabbtn{padding:9px 18px;border:1px solid #30363d;border-radius:8px 8px 0 0;background:#0d1117;color:#8b949e;font-weight:700;font-size:.85rem;cursor:pointer;border-bottom:2px solid transparent}
  .tabbtn.active{color:#58a6ff;border-bottom:2px solid #58a6ff;background:#161b22}
  .tabbtn.carmode{margin-left:auto;color:#3fb950;border-color:#238636}
  </style>
  <script>
  async function toCarMode(){if(!confirm('Reboot into CAR mode? Bluetooth comes back on for the tablet/portable/phone. The dongle reboots (~6s).'))return;try{await fetch('/api/mode?set=car')}catch(e){};document.body.innerHTML='<p style="color:#e6edf3;font-family:system-ui;padding:24px">Rebooting into Car mode... reconnect to the dongle in a few seconds.</p>';}
  </script>

  <!-- Primary Controls Grid -->
  <div class="control-grid">

    <!-- Card 1: Ignition & Push-to-Start -->
    <div class="card">
      <div class="card-title">Engine Start & Ignition Mode</div>
      <div class="starter-container">
        <button id="startBtn" class="start-button" onclick="toggleEngineStart()">
          <div class="start-led"></div>
          <div class="btn-txt-top">ENGINE</div>
          <div class="btn-txt-mid">START</div>
          <div class="btn-txt-bot">STOP</div>
        </button>
      </div>
      <div class="ign-switch-row">
        <div id="ignOff" class="ign-btn active" onclick="setIgnition('off')">OFF</div>
        <div id="ignAcc" class="ign-btn" onclick="setIgnition('acc')">ACC</div>
        <div id="ignRun" class="ign-btn" onclick="setIgnition('run')">RUN</div>
      </div>
    </div>

    <!-- Card 2: Dedicated Drive Modes -->
    <div class="card">
      <div class="card-title">Dedicated Drive Modes (Manual Lock)</div>
      <div class="modes-grid">
        <div id="mode0" class="mode-btn active normal" onclick="setMode(0)">
          <span>NORMAL</span>
          <span class="badge">DEFAULT</span>
        </div>
        <div id="mode1" class="mode-btn sport" onclick="setMode(1)">
          <span>SPORT</span>
          <span class="badge">RED 3D</span>
        </div>
        <div id="mode2" class="mode-btn eco" onclick="setMode(2)">
          <span>ECO</span>
          <span class="badge">GREEN</span>
        </div>
        <div id="mode3" class="mode-btn slip" onclick="setMode(3)">
          <span>SLIPPERY</span>
          <span class="badge">ICE/RAIN</span>
        </div>
        <div id="mode4" class="mode-btn sand" onclick="setMode(4)">
          <span>DEEP SNOW / SAND</span>
          <span class="badge">OFF-ROAD</span>
        </div>
      </div>
    </div>

  </div>

  <!-- Live Telemetry Monitor Card -->
  <div class="card">
    <div style="display:flex; justify-content:space-between; align-items:center; flex-wrap:wrap; gap:8px; margin-bottom:10px;">
      <div class="card-title" style="margin:0;">Live Simulator Dynamics</div>
      <div style="display:flex; align-items:center; gap:8px; background:#0d1117; padding:4px 10px; border-radius:6px; border:1px solid var(--card-border);">
        <span id="teleLed" style="display:inline-block; width:10px; height:10px; border-radius:50%; background:#484f58;"></span>
        <span id="teleStatus" style="font-size:0.75rem; font-weight:700; color:#8b949e;">WAITING FOR SIM TELEMETRY...</span>
      </div>
    </div>

    <!-- Sim Telemetry Profile Selector -->
    <div style="display:flex; justify-content:space-between; align-items:center; flex-wrap:wrap; gap:8px; background:#121820; padding:8px 12px; border-radius:6px; margin-bottom:10px; border:1px solid #30363d;">
      <div style="display:flex; align-items:center; gap:8px;">
        <span style="font-size:0.8rem; font-weight:700; color:#58a6ff;">🎮 SIM PROFILE:</span>
        <select id="selSimProfile" onchange="changeSimProfile(this.value)" style="background:#0d1117; color:#f0f6fc; border:1px solid #30363d; border-radius:4px; padding:4px 8px; font-size:0.8rem; font-weight:600; cursor:pointer;">
          <option value="0">Auto-Detect Multi-Sim (All Ports)</option>
          <option value="1">Forza Horizon / Motorsport (UDP 5300)</option>
          <option value="2">BeamNG.drive OutGauge (UDP 4444)</option>
          <option value="3">Project CARS 2 / AMS2 (UDP 5606)</option>
        </select>
      </div>
      <div style="font-size:0.75rem; color:#8b949e;">
        Active Ports: <span style="color:#3fb950; font-family:monospace; font-weight:700;">5300 &bull; 4444 &bull; 5606</span>
      </div>
    </div>

    <!-- Live Protocol Details Banner -->
    <div style="display:flex; justify-content:space-between; align-items:center; flex-wrap:wrap; gap:8px; font-size:0.75rem; color:#8b949e; background:#161b22; padding:6px 12px; border-radius:6px; margin-bottom:10px;">
      <div>Detected: <b id="teleFmt" style="color:var(--accent-blue);">--</b></div>
      <div>Packet Size: <b id="teleLen" style="color:var(--accent-green);">--</b></div>
      <div>Ingest Rate: <b id="teleFps" style="color:var(--accent-yellow);">0.0 FPS</b></div>
      <div>Total Packets: <b id="telePkts" style="color:#f0f6fc;">0</b></div>
    </div>
    <div class="tele-strip">
      <div class="tele-box">
        <div class="tele-lbl">Speed</div>
        <div id="spdVal" class="tele-val">0.0 <span style="font-size:0.8rem;color:var(--text-muted);">MPH</span></div>
      </div>
      <div class="tele-box">
        <div class="tele-lbl">Engine RPM</div>
        <div id="rpmVal" class="tele-val" style="color:var(--accent-blue);">0</div>
      </div>
      <div class="tele-box">
        <div class="tele-lbl">Gear</div>
        <div id="gearVal" class="tele-val" style="color:var(--accent-yellow);">P</div>
      </div>
      <div class="tele-box">
        <div class="tele-lbl">Turbo Boost</div>
        <div id="boostVal" class="tele-val">0.0 <span style="font-size:0.8rem;color:var(--text-muted);">PSI</span></div>
      </div>
    </div>

    <!-- Input Meters -->
    <div class="bar-wrap" style="margin-top:10px;">
      <div class="bar-row">
        <span style="width:75px;">THROTTLE</span>
        <div class="bar-track"><div id="thrBar" class="bar-fill thr"></div></div>
        <span id="thrVal" style="width:40px; text-align:right;">0%</span>
      </div>
      <div class="bar-row">
        <span style="width:75px;">BRAKE</span>
        <div class="bar-track"><div id="brkBar" class="bar-fill brk"></div></div>
        <span id="brkVal" style="width:40px; text-align:right;">0%</span>
      </div>
      <div class="bar-row">
        <span style="width:75px;">BOOST BAR</span>
        <div class="bar-track"><div id="bstBar" class="bar-fill bst"></div></div>
        <span id="bstVal" style="width:40px; text-align:right;">0 psi</span>
      </div>
      <div class="bar-row">
        <span style="width:75px;">AWD REAR</span>
        <div class="bar-track"><div id="awdBar" class="bar-fill awd"></div></div>
        <span id="awdVal" style="width:40px; text-align:right;">0 Nm</span>
      </div>
    </div>
  </div>

  <!-- Live "Now Playing" Audio & Windows Media Sync Card -->
  <div class="card" style="border-left: 3px solid #1db954;">
    <div style="display:flex; justify-content:space-between; align-items:center; flex-wrap:wrap; gap:8px; margin-bottom:12px;">
      <div style="display:flex; align-items:center; gap:8px;">
        <span style="font-size:1.2rem;">🎵</span>
        <div class="card-title" style="margin:0;">Now Playing (Windows Media &amp; Spotify Sync)</div>
      </div>
      <div style="display:flex; align-items:center; gap:8px;">
        <span id="mediaAppBadge" style="background:#161b22; color:#58a6ff; border:1px solid #30363d; border-radius:4px; padding:3px 8px; font-size:0.75rem; font-weight:700;">Windows Media</span>
        <span id="mediaPlayBadge" style="background:rgba(29,185,84,0.15); color:#1db954; border:1px solid #1db954; border-radius:4px; padding:3px 8px; font-size:0.75rem; font-weight:700;">STANDBY</span>
      </div>
    </div>

    <!-- Active Track Banner -->
    <div style="background:#0d1117; border:1px solid #30363d; border-radius:6px; padding:12px 16px; margin-bottom:12px; display:flex; justify-content:space-between; align-items:center; flex-wrap:wrap; gap:10px;">
      <div style="min-width:200px;">
        <div style="font-size:0.75rem; color:#8b949e; text-transform:uppercase; letter-spacing:0.5px;">ACTIVE CLUSTER METADATA</div>
        <div id="mediaTitleTxt" style="font-size:1.15rem; font-weight:800; color:#ffd600; margin-top:2px;">No Track Active</div>
        <div id="mediaArtistTxt" style="font-size:0.85rem; color:#8b949e; margin-top:2px;">Waiting for Spotify / Windows Media stream...</div>
      </div>
      <div style="display:flex; gap:8px; flex-wrap:wrap;">
        <button onclick="switchClusterToAudioTab()" class="act-btn" style="width:auto; padding:6px 14px; font-size:0.75rem; font-weight:700; border-color:#58a6ff; background:rgba(88,166,255,0.15); color:#58a6ff;" title="Navigates right steering wheel pod to Audio page">
          📺 Open Cluster Audio Tab
        </button>
      </div>
    </div>

    <!-- Manual Test Sender & Bridge Controls -->
    <div style="display:grid; grid-template-columns: repeat(auto-fit, minmax(200px, 1fr)); gap:10px; align-items:end;">
      <div>
        <label style="font-size:0.75rem; color:#8b949e; display:block; margin-bottom:4px;">Custom Track Title</label>
        <input type="text" id="manualTrackTitle" placeholder="e.g. Blinding Lights" style="width:100%; background:#161b22; border:1px solid #30363d; border-radius:4px; color:#f0f6fc; padding:6px 10px; font-size:0.8rem;">
      </div>
      <div>
        <label style="font-size:0.75rem; color:#8b949e; display:block; margin-bottom:4px;">Custom Artist / Source</label>
        <input type="text" id="manualTrackArtist" placeholder="e.g. The Weeknd" style="width:100%; background:#161b22; border:1px solid #30363d; border-radius:4px; color:#f0f6fc; padding:6px 10px; font-size:0.8rem;">
      </div>
      <div style="display:flex; gap:8px;">
        <button onclick="sendManualMedia(true)" class="act-btn" style="flex:1; padding:7px 12px; font-size:0.8rem; font-weight:700; border-color:#1db954; background:rgba(29,185,84,0.15); color:#1db954;">
          ▶ Send Play
        </button>
        <button onclick="sendManualMedia(false)" class="act-btn" style="flex:1; padding:7px 12px; font-size:0.8rem; font-weight:700; border-color:#8b949e; background:rgba(139,148,158,0.15); color:#8b949e;">
          ⏸ Send Pause
        </button>
      </div>
    </div>
  </div>

  
  <!-- Bench Simulation Controls & Needle Sweep -->
  <div class="card">
    <div style="display:flex; justify-content:space-between; align-items:center; flex-wrap:wrap; gap:8px;">
      <div class="card-title">Bench Simulation Controls &amp; Needle Sweep</div>
      <div style="display:flex; align-items:center; gap:10px;">
        <label style="display:flex; align-items:center; gap:6px; font-size:0.8rem; font-weight:700; color:var(--text-muted); cursor:pointer;">
          <input type="checkbox" id="chkManualOverride" onchange="toggleManualOverride(this.checked)" style="width:16px; height:16px; cursor:pointer;">
          <span>MANUAL SLIDERS OVERRIDE</span>
        </label>
        <button class="act-btn" onclick="triggerNeedleSweep()" style="width:auto; padding:8px 18px; font-size:0.8rem; font-weight:800; border-color:var(--accent-orange); background:rgba(255,145,0,0.2); color:var(--accent-orange);">
          &#128640; NEEDLE SWEEP PROVE-OUT
        </button>
      </div>
    </div>

    <!-- Rotary / Shifter Gear Bar -->
    <div class="sys-lbl" style="margin:2px 0 0 0;">Automatic / Manual Transmission Gear Selector</div>
    <div class="gear-bar">
      <div id="gearP" class="gear-btn active" onclick="setSimGear(15)">P</div>
      <div id="gearR" class="gear-btn" onclick="setSimGear(0)">R</div>
      <div id="gearN" class="gear-btn" onclick="setSimGear(11)">N</div>
      <div id="gearD" class="gear-btn" onclick="setSimGear(13)">D</div>
      <div id="gearS" class="gear-btn" onclick="setSimGear(14)">S</div>
      <div id="gearM1" class="gear-btn" onclick="setSimGear(1)">M1</div>
      <div id="gearM2" class="gear-btn" onclick="setSimGear(2)">M2</div>
      <div id="gearM3" class="gear-btn" onclick="setSimGear(3)">M3</div>
      <div id="gearM4" class="gear-btn" onclick="setSimGear(4)">M4</div>
      <div id="gearM5" class="gear-btn" onclick="setSimGear(5)">M5</div>
      <div id="gearM6" class="gear-btn" onclick="setSimGear(6)">M6</div>
      <div id="gearM7" class="gear-btn" onclick="setSimGear(7)">M7</div>
      <div id="gearM8" class="gear-btn" onclick="setSimGear(8)">M8</div>
    </div>

    <!-- Sliders Grid -->
    <div class="slider-grid">
      <!-- RPM Slider -->
      <div class="slider-box">
        <div class="slider-hdr">
          <span>Engine Tachometer (RPM)</span>
          <span id="sldRpmVal" class="slider-val">800 RPM</span>
        </div>
        <input id="sldRpm" class="slider-ctrl" type="range" min="0" max="8000" step="50" value="800" oninput="onSliderChange('rpm', this.value)">
      </div>

      <!-- Speed Slider -->
      <div class="slider-box">
        <div class="slider-hdr">
          <span>Speedometer</span>
          <span id="sldSpdVal" class="slider-val">0 km/h (0 mph)</span>
        </div>
        <input id="sldSpd" class="slider-ctrl" type="range" min="0" max="260" step="1" value="0" oninput="onSliderChange('speed', this.value)">
      </div>

      <!-- Fuel Level Slider -->
      <div class="slider-box">
        <div class="slider-hdr">
          <span>Fuel Level Adjuster</span>
          <span id="sldFuelVal" class="slider-val">75 %</span>
        </div>
        <input id="sldFuel" class="slider-ctrl" type="range" min="0" max="100" step="1" value="75" oninput="onSliderChange('fuel', this.value)">
      </div>

      <!-- Engine Coolant Temp Slider -->
      <div class="slider-box">
        <div class="slider-hdr">
          <span>Coolant Temp Adjuster</span>
          <span id="sldTempVal" class="slider-val">90 &deg;C (194 &deg;F)</span>
        </div>
        <input id="sldTemp" class="slider-ctrl" type="range" min="40" max="130" step="1" value="90" oninput="onSliderChange('temp', this.value)">
      </div>

      <!-- Turbo Boost Slider -->
      <div class="slider-box">
        <div class="slider-hdr">
          <span>Turbo Boost (PSI)</span>
          <span id="sldBstVal" class="slider-val">0.0 PSI</span>
        </div>
        <input id="sldBst" class="slider-ctrl" type="range" min="0" max="30" step="0.5" value="0" oninput="onSliderChange('boost', this.value)">
      </div>

      <!-- AWD Rear Torque Slider -->
      <div class="slider-box">
        <div class="slider-hdr">
          <span>AWD Rear Axle Torque</span>
          <span id="sldAwdVal" class="slider-val">0 Nm</span>
        </div>
        <input id="sldAwd" class="slider-ctrl" type="range" min="0" max="1800" step="25" value="0" oninput="onSliderChange('awd', this.value)">
      </div>

      <!-- Ambient Outside Temp Slider -->
      <div class="slider-box">
        <div class="slider-hdr">
          <span>Outside Ambient Temp</span>
          <span id="sldAmbVal" class="slider-val">22 &deg;C (72 &deg;F)</span>
        </div>
        <input id="sldAmb" class="slider-ctrl" type="range" min="-40" max="50" step="1" value="22" oninput="onSliderChange('amb_temp', this.value)">
      </div>

      <!-- Backlight Dimmer & Day/Night -->
      <div class="slider-box">
        <div class="slider-hdr">
          <span>Backlight Dimmer &amp; Theme</span>
          <span id="sldDimVal" class="slider-val">18 (Day Mode)</span>
        </div>
        <div style="display:flex; align-items:center; gap:8px;">
          <input id="sldDim" class="slider-ctrl" type="range" min="1" max="18" step="1" value="18" style="flex:1;" oninput="onSliderChange('dimmer', this.value)">
          <button id="btnDayNight" class="act-btn sec" style="width:auto; padding:4px 10px; font-size:0.75rem;" onclick="toggleDayNight()">NIGHT</button>
        </div>
      </div>

      <!-- Oil Life % Slider -->
      <div class="slider-box">
        <div class="slider-hdr">
          <span>Engine Oil Life</span>
          <span id="sldOilVal" class="slider-val">88 %</span>
        </div>
        <input id="sldOil" class="slider-ctrl" type="range" min="0" max="100" step="1" value="88" oninput="onSliderChange('oil_life', this.value)">
      </div>

      <!-- TPMS Tire Pressure Slider -->
      <div class="slider-box">
        <div class="slider-hdr">
          <span>Tire Pressure (TPMS)</span>
          <span id="sldTpmsVal" class="slider-val">240 kPa (~35 psi)</span>
        </div>
        <input id="sldTpms" class="slider-ctrl" type="range" min="120" max="350" step="5" value="240" oninput="onSliderChange('tpms', this.value)">
      </div>
    </div>
  </div>

  <!-- Steering Wheel Cluster Menu Controls (0x081 & 0x082) -->
  <div class="card">
    <div style="display:flex; justify-content:space-between; align-items:center; flex-wrap:wrap; gap:8px;">
      <div class="card-title">Steering Wheel Controls (0x081 &amp; 0x082 Right Pod)</div>
      <div style="display:flex; gap:6px;">
        <button class="sw-btn" data-key="ok" style="padding:6px 14px; background:rgba(0,230,118,0.2); border-color:var(--accent-green); color:var(--accent-green); font-size:0.75rem; font-weight:800; border-radius:8px;">
          DISMISS POPUP (OK)
        </button>
        <button class="act-btn" onclick="dismissAllPopups()" style="width:auto; padding:6px 14px; background:rgba(0,229,255,0.15); border-color:var(--accent-cyan); color:var(--accent-cyan); font-size:0.75rem; font-weight:800; border-radius:8px;">
          &#9889; CLEAR ALL POPUPS (6x OK)
        </button>
      </div>
    </div>
    <div class="steer-wrap">
      <div class="dpad-grid">
        <div></div>
        <button id="btnUp" class="sw-btn" data-key="up">
          <span style="font-size:1.1rem;">&#9650;</span>
          <span>UP</span>
        </button>
        <div></div>

        <button id="btnLeft" class="sw-btn" data-key="left">
          <span style="font-size:1.1rem;">&#9664;</span>
          <span>LEFT</span>
        </button>
        <button id="btnOk" class="sw-btn ok-btn" data-key="ok">
          <span style="font-size:1.05rem;">OK</span>
          <span class="sw-sub">HOLD RST</span>
        </button>
        <button id="btnRight" class="sw-btn" data-key="right">
          <span style="font-size:1.1rem;">&#9654;</span>
          <span>RIGHT</span>
        </button>

        <div></div>
        <button id="btnDown" class="sw-btn" data-key="down">
          <span style="font-size:1.1rem;">&#9660;</span>
          <span>DOWN</span>
        </button>
        <div></div>
      </div>

      <div class="sw-side-stack">
        <div style="display:grid; grid-template-columns:1fr 1fr; gap:8px;">
          <button id="btnBack" class="sw-btn" data-key="back">
            <span style="font-size:1rem;">&#8617;</span>
            <span>BACK</span>
          </button>
          <button id="btnMenu" class="sw-btn" data-key="menu">
            <span style="font-size:1rem;">&#9776;</span>
            <span>MENU</span>
          </button>
        </div>
        <button id="btnView" class="sw-btn" data-key="view">
          <span>VIEW / CALM SCREEN</span>
          <span class="sw-sub">CYCLE CLUSTER VIEW</span>
        </button>
        <div class="sw-hint">Tap arrows/OK/BACK/MENU to navigate &bull; Hold OK (~2s) to reset trip/alerts</div>
      </div>
    </div>
  </div>

<!-- Cluster Telltale, Lighting & Doors Overrides -->
  <div class="card">
    <div class="card-title">Cluster Telltale, Lighting &amp; Doors Overrides</div>

    <!-- Exterior Lighting -->
    <div class="sys-lbl" style="margin:0;">Exterior Lighting Controls</div>
    <div class="telltale-row">
      <div id="ttFogF" class="tt-btn fog" onclick="toggleTelltale('fog_front')">
        <span style="font-size:1.1rem;">&#9729;</span>
        <span>FRONT FOG</span>
      </div>
      <div id="ttFogR" class="tt-btn warn" onclick="toggleTelltale('fog_rear')">
        <span style="font-size:1.1rem;">&#9729;</span>
        <span>REAR FOG</span>
      </div>
      <div id="ttDrl" class="tt-btn beam" onclick="toggleTelltale('drl')">
        <span style="font-size:1.1rem;">&#9788;</span>
        <span>DRL</span>
      </div>
      <div id="ttLow" class="tt-btn beam" onclick="toggleTelltale('low_beam')">
        <span style="font-size:1.1rem;">&#128161;</span>
        <span>LOW BEAM</span>
      </div>
      <div id="ttHi" class="tt-btn beam" onclick="toggleTelltale('hibeam')">
        <span style="font-size:1.1rem;">&#128161;</span>
        <span>HIGH BEAM</span>
      </div>
      <div id="ttL" class="tt-btn turn" onclick="toggleTelltale('left')">
        <span style="font-size:1.1rem;">&#9664;</span>
        <span>LEFT</span>
      </div>
      <div id="ttHaz" class="tt-btn prk" onclick="toggleTelltale('hazard')">
        <span style="font-size:1.1rem;">&#9888;</span>
        <span>HAZARD</span>
      </div>
      <div id="ttR" class="tt-btn turn" onclick="toggleTelltale('right')">
        <span style="font-size:1.1rem;">&#9654;</span>
        <span>RIGHT</span>
      </div>
    </div>

    <!-- Cluster Telltales & Fault Indicators (Default all OFF) -->
    <div class="sys-lbl" style="margin:4px 0 0 0;">Warning &amp; Fault Indicators (All Default OFF for 100% Clean Bench Display)</div>
    <div class="telltale-row" style="grid-template-columns: repeat(auto-fit, minmax(80px, 1fr));">
      <div id="ttPrk" class="tt-btn prk" onclick="toggleTelltale('handbrake')">
        <span style="font-size:1.1rem;">( P )</span>
        <span>PARK</span>
      </div>
      <div id="ttWrench" class="tt-btn warn" onclick="toggleTelltale('wrench')">
        <span style="font-size:1.1rem;">&#128295;</span>
        <span>WRENCH</span>
      </div>
      <div id="ttBlis" class="tt-btn warn" onclick="toggleTelltale('blis')">
        <span style="font-size:1.1rem;">&#128065;</span>
        <span>SIDE DETECT</span>
      </div>
      <div id="ttMil" class="tt-btn yel" onclick="toggleTelltale('mil')">
        <span style="font-size:1.1rem;">&#128295;</span>
        <span>CHECK ENG</span>
      </div>
      <div id="ttOil" class="tt-btn prk" onclick="toggleTelltale('oil_warn')">
        <span style="font-size:1.1rem;">&#128718;</span>
        <span>OIL PRESS</span>
      </div>
      <div id="ttAbs" class="tt-btn yel" onclick="toggleTelltale('abs')">
        <span style="font-size:1.1rem;">(ABS)</span>
        <span>ABS</span>
      </div>
      <div id="ttEsc" class="tt-btn yel" onclick="toggleTelltale('esc')">
        <span style="font-size:1.1rem;">&#9951;</span>
        <span>ESC/TC</span>
      </div>
      <div id="ttEscOff" class="tt-btn yel" onclick="toggleTelltale('esc_off')">
        <span style="font-size:1.1rem;">&#9951;</span>
        <span>ESC OFF</span>
      </div>
      <div id="ttAirbag" class="tt-btn prk" onclick="toggleTelltale('airbag')">
        <span style="font-size:1.1rem;">&#9881;</span>
        <span>AIRBAG</span>
      </div>
      <div id="ttSeatbelt" class="tt-btn prk" onclick="toggleTelltale('seatbelt')">
        <span style="font-size:1.1rem;">&#9767;</span>
        <span>SEATBELT</span>
      </div>
    </div>

    <!-- Door / Hood / Trunk Ajar Toggles -->
    <div class="sys-lbl" style="margin:4px 0 0 0;">Door, Hood &amp; Trunk Ajar Simulator</div>
    <div class="telltale-row">
      <div id="ttDoorFL" class="tt-btn door" onclick="toggleTelltale('door_fl')">
        <span style="font-size:1.1rem;">&#128663;</span>
        <span>DRV (FL)</span>
      </div>
      <div id="ttDoorFR" class="tt-btn door" onclick="toggleTelltale('door_fr')">
        <span style="font-size:1.1rem;">&#128663;</span>
        <span>PASS (FR)</span>
      </div>
      <div id="ttDoorRL" class="tt-btn door" onclick="toggleTelltale('door_rl')">
        <span style="font-size:1.1rem;">&#128663;</span>
        <span>REAR L</span>
      </div>
      <div id="ttDoorRR" class="tt-btn door" onclick="toggleTelltale('door_rr')">
        <span style="font-size:1.1rem;">&#128663;</span>
        <span>REAR R</span>
      </div>
      <div id="ttHood" class="tt-btn door" onclick="toggleTelltale('hood')">
        <span style="font-size:1.1rem;">&#128663;</span>
        <span>HOOD</span>
      </div>
      <div id="ttTrunk" class="tt-btn door" onclick="toggleTelltale('trunk')">
        <span style="font-size:1.1rem;">&#128663;</span>
        <span>TRUNK</span>
      </div>
    </div>
  </div>

  <!-- Digital Cluster Odometer Reader & Programmer (UDS 0x404C & Live 0x430) -->
  <div class="card">
    <div style="display:flex; justify-content:space-between; align-items:center; flex-wrap:wrap; gap:8px;">
      <div class="card-title">Digital Cluster Odometer (UDS DID 0x404C &amp; Live 0x430)</div>
      <div id="liveOdoBadge" class="status-pill" style="font-size:0.75rem; padding:3px 10px;">
        Cluster Broadcast: -- km (-- mi)
      </div>
    </div>

    <div style="display:grid; grid-template-columns:1fr 1fr; gap:16px;">
      <!-- Read NVM Odometer -->
      <div class="sys-box">
        <div class="sys-lbl">Read Stored Cluster Odometer (NVM EEPROM)</div>
        <button class="act-btn sec" style="width:100%; padding:10px;" onclick="readStoredOdometer()">
          &#128269; READ STORED ODOMETER (UDS 0x404C)
        </button>
        <div style="margin-top:8px; padding:10px; background:rgba(0,0,0,0.3); border-radius:8px; border:1px solid var(--card-border); text-align:center;">
          <div style="font-size:0.75rem; color:var(--text-muted); text-transform:uppercase;">Stored Cluster Mileage</div>
          <div id="storedOdoKm" style="font-size:1.3rem; font-weight:800; color:var(--accent-blue); font-family:monospace; margin-top:2px;">-- km</div>
          <div id="storedOdoMi" style="font-size:0.85rem; font-weight:700; color:var(--text-muted); font-family:monospace;">-- miles</div>
        </div>
      </div>

      <!-- Write Target Odometer -->
      <div class="sys-box">
        <div class="sys-lbl">Program New Odometer Mileage</div>
        <div style="display:flex; gap:8px;">
          <input id="odoInput" class="field-in" type="number" placeholder="e.g. 270000" style="flex:1; font-family:monospace; font-size:1rem; font-weight:700;">
          <button id="btnOdoUnit" class="act-btn sec" style="width:auto; padding:0 14px; font-size:0.8rem;" onclick="toggleOdoUnit()">KM</button>
        </div>
        <button id="btnWriteOdo" class="act-btn" style="width:100%; margin-top:8px; padding:10px; border-color:var(--accent-yellow); color:#0b0e14; background:var(--accent-yellow); font-weight:800;" onclick="writeOdometer()">
          &#9889; PROGRAM ODOMETER (UDS 0x2E 0x404C)
        </button>
        <div style="font-size:0.72rem; color:var(--text-muted); margin-top:6px; line-height:1.3;">
          * Unlocks Security Access Level 3 (<code style="color:var(--accent-blue);">zaCK</code> HMAC-SHA1). Per Ford IPC factory safety checks, odometer can only be increased, not decreased (same rule as FORScan).
        </div>
      </div>
    </div>

    <!-- Odometer Log Box -->
    <div id="odoLog" style="background:#090c10; border:1px solid #21262d; border-radius:8px; padding:8px 12px; font-family:monospace; font-size:0.75rem; color:#8b949e; min-height:40px; display:flex; align-items:center;">
      Ready to read or program odometer via UDS DID 0x404C.
    </div>
  </div>


  <!-- Ford IPC (720) Live AsBuilt Studio & EEPROM Programmer -->
  <div class="card asbuilt-card">
    <div class="card-title" style="display:flex; justify-content:space-between; align-items:center;">
      <span>Ford IPC (720) Live AsBuilt Studio &amp; EEPROM Programmer</span>
      <span class="status-pill" style="font-size:0.7rem; padding:2px 8px;">UDS 0x720 / 0x728</span>
    </div>

    <!-- 1-Click CAN Fuel Fix Header Banner -->
    <div style="background:linear-gradient(135deg, rgba(0,230,118,0.15) 0%, rgba(0,210,255,0.1) 100%); border:1px solid var(--accent-green); border-radius:10px; padding:12px 16px; display:flex; flex-direction:column; gap:8px;">
      <div style="display:flex; justify-content:space-between; align-items:center; flex-wrap:wrap; gap:8px;">
        <div style="flex:1; min-width:240px;">
          <strong style="color:var(--accent-green); font-size:0.95rem;">&#9889; 1-CLICK FIX: PROGRAM CAN FUEL &amp; BENCH ASBUILT (720-09-01 / DE08)</strong>
          <div style="color:var(--text-muted); font-size:0.75rem; margin-top:2px;">
            Unlocks 16-byte C2 Security Level 3, rewrites 720-09-01 (DID 0xDE08: FuelLvl PCM = CAN 0x424, ESA = Off) &amp; 720-01-01, clears DTCs, and reboots cluster.
          </div>
        </div>
        <button class="act-btn" style="width:auto; padding:10px 20px; font-size:0.85rem; font-weight:800; border-color:var(--accent-green); background:#00e676; color:#0b0e14;" onclick="quickProgramCanFuel()">
          &#128293; BURN CAN FUEL FIX
        </button>
      </div>
    </div>

    <!-- Plain-Text AsBuilt Feature Configurator (Dropdowns) -->
    <div style="background:rgba(20,30,45,0.7); border:1px solid var(--accent-blue); border-radius:10px; padding:14px; display:flex; flex-direction:column; gap:12px; margin-top:8px;">
      <div style="display:flex; justify-content:space-between; align-items:center; flex-wrap:wrap; gap:8px;">
        <div>
          <strong style="color:var(--accent-blue); font-size:0.95rem;">&#9881; PLAIN-TEXT ASBUILT FEATURE CONFIGURATOR (C2 12.3")</strong>
          <div style="color:var(--text-muted); font-size:0.75rem; margin-top:2px;">
            Select features in plain English. No hex or checksum math required &mdash; automatic Level 3 unlock, bitmask patching, and cluster reboot.
          </div>
        </div>
        <div style="display:flex; gap:8px;">
          <button class="act-btn sec" style="width:auto; padding:8px 16px; font-size:0.75rem;" onclick="readClusterConfig()">
            &#128260; READ CLUSTER CONFIG
          </button>
          <button class="act-btn" style="width:auto; padding:8px 18px; font-size:0.75rem; font-weight:800; border-color:var(--accent-green); background:#00e676; color:#0b0e14;" onclick="burnClusterConfig()">
            &#128293; APPLY &amp; BURN TO CLUSTER
          </button>
        </div>
      </div>

      <div style="display:grid; grid-template-columns:repeat(auto-fit, minmax(280px, 1fr)); gap:10px;">
        <!-- SST Gear Numbers -->
        <div style="background:rgba(0,0,0,0.3); border:1px solid var(--card-border); border-radius:8px; padding:8px 12px;">
          <div style="display:flex; justify-content:space-between; align-items:center; margin-bottom:4px;">
            <span style="font-weight:700; font-size:0.8rem; color:#fff;">Gear Number Display (SST)</span>
            <span style="font-family:monospace; font-size:0.65rem; color:var(--text-muted);">720-02-01 (DE01)</span>
          </div>
          <select id="cfg_sst" class="field-in" style="width:100%; font-size:0.75rem;">
            <option value="4">Enabled - SelectShift (Gears 1..10 / M1..M10)</option>
            <option value="0">Disabled - Standard PRNDS Only (No Numbers)</option>
          </select>
          <div style="font-size:0.65rem; color:var(--text-muted); margin-top:3px;">Shows live gear numbers next to PRND mode.</div>
        </div>

        <!-- Shift Indication -->
        <div style="background:rgba(0,0,0,0.3); border:1px solid var(--card-border); border-radius:8px; padding:8px 12px;">
          <div style="display:flex; justify-content:space-between; align-items:center; margin-bottom:4px;">
            <span style="font-weight:700; font-size:0.8rem; color:#fff;">Shift Indication (SI)</span>
            <span style="font-family:monospace; font-size:0.65rem; color:var(--text-muted);">720-04-01 (DE03)</span>
          </div>
          <select id="cfg_si" class="field-in" style="width:100%; font-size:0.75rem;">
            <option value="2">Enabled - Live Gear Change Updates</option>
            <option value="0">Disabled - Static Display</option>
          </select>
          <div style="font-size:0.65rem; color:var(--text-muted); margin-top:3px;">Enables real-time gear changes on cluster screen.</div>
        </div>

        <!-- Fuel Telemetry Source -->
        <div style="background:rgba(0,0,0,0.3); border:1px solid var(--card-border); border-radius:8px; padding:8px 12px;">
          <div style="display:flex; justify-content:space-between; align-items:center; margin-bottom:4px;">
            <span style="font-weight:700; font-size:0.8rem; color:#fff;">Fuel Level Source (FLP)</span>
            <span style="font-family:monospace; font-size:0.65rem; color:var(--text-muted);">720-09-01 (DE08)</span>
          </div>
          <select id="cfg_flp" class="field-in" style="width:100%; font-size:0.75rem;">
            <option value="40">PCM CAN 0x424 (Digital Telemetry / Simulator)</option>
            <option value="00">IPC Analog Pins (Physical Tank Sender)</option>
          </select>
          <div style="font-size:0.65rem; color:var(--text-muted); margin-top:3px;">Prevents low fuel alert &amp; DTE 0 km on bench.</div>
        </div>

        <!-- Turbo Boost & DGI -->
        <div style="background:rgba(0,0,0,0.3); border:1px solid var(--card-border); border-radius:8px; padding:8px 12px;">
          <div style="display:flex; justify-content:space-between; align-items:center; margin-bottom:4px;">
            <span style="font-weight:700; font-size:0.8rem; color:#fff;">Turbo Boost &amp; DGI Ingest</span>
            <span style="font-family:monospace; font-size:0.65rem; color:var(--text-muted);">720-07-01 (DE06)</span>
          </div>
          <select id="cfg_tb" class="field-in" style="width:100%; font-size:0.75rem;">
            <option value="6">Turbo Boost YES + Digital Gauge Interface YES</option>
            <option value="4">Turbo Boost YES + Digital Gauge Interface NO</option>
            <option value="0">Turbo Boost Disabled</option>
          </select>
          <div style="font-size:0.65rem; color:var(--text-muted); margin-top:3px;">Activates CAN 0x43E MAP/Boost telemetry decode.</div>
        </div>

        <!-- Virtual Gauges -->
        <div style="background:rgba(0,0,0,0.3); border:1px solid var(--card-border); border-radius:8px; padding:8px 12px;">
          <div style="display:flex; justify-content:space-between; align-items:center; margin-bottom:4px;">
            <span style="font-weight:700; font-size:0.8rem; color:#fff;">Virtual Gauges &amp; Boost/Vac</span>
            <span style="font-family:monospace; font-size:0.65rem; color:var(--text-muted);">720-06-01 (DE05)</span>
          </div>
          <select id="cfg_vg" class="field-in" style="width:100%; font-size:0.75rem;">
            <option value="9">Virtual Gauges + Boost/Vac Screen Enabled</option>
            <option value="8">Virtual Gauges Enabled (No Boost/Vac)</option>
            <option value="0">Virtual Gauges Disabled</option>
          </select>
          <div style="font-size:0.65rem; color:var(--text-muted); margin-top:3px;">Enables secondary digital gauge screens.</div>
        </div>

        <!-- AWD Power Flow -->
        <div style="background:rgba(0,0,0,0.3); border:1px solid var(--card-border); border-radius:8px; padding:8px 12px;">
          <div style="display:flex; justify-content:space-between; align-items:center; margin-bottom:4px;">
            <span style="font-weight:700; font-size:0.8rem; color:#fff;">Intelligent AWD / Power Flow</span>
            <span style="font-family:monospace; font-size:0.65rem; color:var(--text-muted);">720-07-01 (DE06)</span>
          </div>
          <select id="cfg_pdgf" class="field-in" style="width:100%; font-size:0.75rem;">
            <option value="8">AWD Torque Bar Graph Enabled</option>
            <option value="0">AWD Torque Bar Graph Disabled</option>
          </select>
          <div style="font-size:0.65rem; color:var(--text-muted); margin-top:3px;">Drives 4-wheel torque split display on cluster.</div>
        </div>

        <!-- TPMS Format -->
        <div style="background:rgba(0,0,0,0.3); border:1px solid var(--card-border); border-radius:8px; padding:8px 12px;">
          <div style="display:flex; justify-content:space-between; align-items:center; margin-bottom:4px;">
            <span style="font-weight:700; font-size:0.8rem; color:#fff;">TPMS Tire Pressure Units</span>
            <span style="font-family:monospace; font-size:0.65rem; color:var(--text-muted);">720-07-01 (DE06)</span>
          </div>
          <select id="cfg_tpms" class="field-in" style="width:100%; font-size:0.75rem;">
            <option value="2">PSI (US Units)</option>
            <option value="4">kPa (Metric Units)</option>
            <option value="6">Bar (European Units)</option>
            <option value="0">TPMS Display Disabled</option>
          </select>
          <div style="font-size:0.65rem; color:var(--text-muted); margin-top:3px;">4-wheel pressure readout format.</div>
        </div>

        <!-- Shifter Type -->
        <div style="background:rgba(0,0,0,0.3); border:1px solid var(--card-border); border-radius:8px; padding:8px 12px;">
          <div style="display:flex; justify-content:space-between; align-items:center; margin-bottom:4px;">
            <span style="font-weight:700; font-size:0.8rem; color:#fff;">Shifter Hardware Mechanism</span>
            <span style="font-family:monospace; font-size:0.65rem; color:var(--text-muted);">720-09-01 (DE08)</span>
          </div>
          <select id="cfg_sbw" class="field-in" style="width:100%; font-size:0.75rem;">
            <option value="2">Rotary Dial Shifter (Escape / Explorer / C2)</option>
            <option value="0">Push Button Console (Lincoln Style)</option>
          </select>
          <div style="font-size:0.65rem; color:var(--text-muted); margin-top:3px;">Shift-By-Wire control type.</div>
        </div>

        <!-- Transmission Type -->
        <div style="background:rgba(0,0,0,0.3); border:1px solid var(--card-border); border-radius:8px; padding:8px 12px;">
          <div style="display:flex; justify-content:space-between; align-items:center; margin-bottom:4px;">
            <span style="font-weight:700; font-size:0.8rem; color:#fff;">Transmission Type</span>
            <span style="font-family:monospace; font-size:0.65rem; color:var(--text-muted);">720-03-02 (DE02)</span>
          </div>
          <select id="cfg_tt" class="field-in" style="width:100%; font-size:0.75rem;">
            <option value="0">Automatic Transmission (PRNDS)</option>
            <option value="2">Manual Transmission</option>
          </select>
          <div style="font-size:0.65rem; color:var(--text-muted); margin-top:3px;">Vehicle transmission configuration.</div>
        </div>

        <!-- Digital Speedometer -->
        <div style="background:rgba(0,0,0,0.3); border:1px solid var(--card-border); border-radius:8px; padding:8px 12px;">
          <div style="display:flex; justify-content:space-between; align-items:center; margin-bottom:4px;">
            <span style="font-weight:700; font-size:0.8rem; color:#fff;">Center Digital Speedometer</span>
            <span style="font-family:monospace; font-size:0.65rem; color:var(--text-muted);">720-07-01 (DE06)</span>
          </div>
          <select id="cfg_dsf" class="field-in" style="width:100%; font-size:0.75rem;">
            <option value="1">Enabled (Center Large Digital Readout)</option>
            <option value="0">Disabled (Gauges Only)</option>
          </select>
          <div style="font-size:0.65rem; color:var(--text-muted); margin-top:3px;">Center LCD digital MPH/KPH gauge.</div>
        </div>
      </div>
    </div>

    <!-- Read All / Action Bar -->
    <div style="display:flex; justify-content:space-between; align-items:center; flex-wrap:wrap; gap:8px; margin-top:4px;">
      <div class="sys-lbl" style="margin:0;">Live Cluster AsBuilt Configuration Table</div>
      <button class="act-btn sec" style="width:auto; padding:6px 16px; font-size:0.75rem;" onclick="readAllAsbuiltLines()">
        &#128260; READ ALL FROM CLUSTER (CAN)
      </button>
    </div>

    <!-- Live AsBuilt Table -->
    <div style="overflow-x:auto; background:rgba(0,0,0,0.25); border:1px solid var(--card-border); border-radius:8px; padding:4px;">
      <table style="width:100%; border-collapse:collapse; font-size:0.75rem; font-family:monospace;">
        <thead>
          <tr style="border-bottom:1px solid var(--card-border); color:var(--text-muted); text-align:left;">
            <th style="padding:6px 8px; width:95px;">Address</th>
            <th style="padding:6px 8px;">Function / Description</th>
            <th style="padding:6px 8px;">Data Hex (Without CS)</th>
            <th style="padding:6px 8px; text-align:center; width:65px;">CS</th>
            <th style="padding:6px 8px; text-align:right; width:120px;">Action</th>
          </tr>
        </thead>
        <tbody id="abTableBody">
          <!-- Populated by JS -->
        </tbody>
      </table>
    </div>

    <!-- Live Checksum Calculator & Custom Editor -->
    <div class="sys-box" style="margin-top:6px;">
      <div class="sys-lbl" style="display:flex; justify-content:space-between;">
        <span>Custom AsBuilt Line Editor &amp; Modulo-256 Checksum Calculator</span>
        <span id="csBadge" style="color:var(--accent-green); font-family:monospace; font-weight:700;">CS: [ -- ]</span>
      </div>
      <div style="display:flex; gap:8px; margin-bottom:8px;">
        <input id="abAddr" class="field-in" type="text" value="720-01-01" placeholder="720-01-01" style="width:130px; font-family:monospace; text-align:center;" oninput="onAsbuiltInput()">
        <input id="abData" class="field-in" type="text" value="0401 0000 00" placeholder="0401 0000 00" style="flex:1; font-family:monospace;" oninput="onAsbuiltInput()">
      </div>
      <div style="display:flex; align-items:center; justify-content:space-between; background:rgba(0,0,0,0.4); padding:8px 12px; border-radius:8px; border:1px solid var(--card-border); font-family:monospace; font-size:0.85rem;">
        <div id="abFullLine" style="color:var(--accent-blue); font-weight:700;">720-01-01 0401 0000 002E</div>
        <div style="display:flex; gap:8px;">
          <button class="act-btn sec" style="width:auto; padding:4px 12px; font-size:0.75rem;" onclick="copyAsbuiltLine()">COPY</button>
          <button class="act-btn" style="width:auto; padding:4px 12px; font-size:0.75rem; border-color:var(--accent-green);" onclick="burnCustomAsbuiltLine()">BURN TO CLUSTER</button>
        </div>
      </div>
      <div id="abPresetNotes" style="font-size:0.75rem; color:var(--text-muted); margin-top:6px; font-style:italic;">
        Stock C2 CAN Fuel (Escape/Kuga default: CAN Fuel broadcast active, clears low fuel alert on bench).
      </div>
    </div>

    <!-- Diagnostic UDS Action Buttons -->
    <div class="sys-lbl" style="margin-top:4px;">Diagnostic UDS Services (0x720 &rarr; 0x728)</div>
    <div style="display:flex; flex-wrap:wrap; gap:8px;">
      <button class="act-btn" style="flex:1; min-width:130px; font-size:0.75rem;" onclick="sendUdsCmd('1003', 'DiagnosticSession: Extended')">&#128279; Extended Session (10 03)</button>
      <button class="act-btn" style="flex:1; min-width:130px; font-size:0.75rem;" onclick="sendUdsCmd('1101', 'ECUReset: Hard Reset')">&#128260; Reboot Cluster (11 01)</button>
      <button class="act-btn sec" style="flex:1; min-width:130px; font-size:0.75rem;" onclick="sendUdsCmd('190209', 'ReadDTCs: Active Faults')">&#128065; Read DTCs (19 02)</button>
      <button class="act-btn sec" style="flex:1; min-width:130px; font-size:0.75rem;" onclick="sendUdsCmd('14FFFFFF', 'ClearDTCs: Reset All')">&#129529; Clear DTCs (14 FF)</button>
    </div>

    <!-- Raw UDS Console Input & Response Terminal -->
    <div class="sys-box" style="margin-top:4px;">
      <div class="sys-lbl">Raw UDS Hex Request &amp; Response Terminal</div>
      <div style="display:flex; gap:8px; margin-bottom:8px;">
        <input id="rawUdsInput" class="field-in" type="text" placeholder="e.g. 10 03 or 22 DE 00" style="flex:1; font-family:monospace;" onkeydown="if(event.key==='Enter') sendCustomUds()">
        <button id="btnSendUds" class="act-btn" style="width:auto; padding:8px 16px; font-size:0.75rem;" onclick="sendCustomUds()">SEND UDS</button>
      </div>
      <div id="udsTerminal" style="background:#090c10; border:1px solid #21262d; border-radius:8px; padding:10px; font-family:monospace; font-size:0.75rem; color:#8b949e; max-height:140px; overflow-y:auto; display:flex; flex-direction:column; gap:4px;">
        <div style="color:#58a6ff;">[UDS READY] Target: Ford IPC (Req 0x720, Resp 0x728) &bull; ISO-TP 500 kbps</div>
      </div>
    </div>
  </div>

  <!-- Phone tools (v0.48): fault codes, battery tests, bus capture, sleep -->
  <div class="card">
    <div class="card-title">Phone Tools</div>
    <div class="setup-grid">
      <div class="sys-box">
        <div class="sys-lbl">Fault codes (all modules)</div>
        <button class="act-btn" onclick="dtcScan()">SCAN ALL MODULES</button>
        <button class="act-btn" style="margin-top:6px;" onclick="dtcClear()">CLEAR ALL CODES</button>
        <div id="dtcOut" class="ota-msg">Reads every module (about 15 s).</div>
      </div>
      <div class="sys-box">
        <div class="sys-lbl">Battery tests</div>
        <button class="act-btn" onclick="batTest('crank')">CRANK TEST</button>
        <button class="act-btn" style="margin-top:6px;" onclick="batTest('charge')">CHARGING TEST</button>
        <div id="batOut" class="ota-msg">Crank: tap, then start the engine within 30 s. Charging: engine running.</div>
        <div id="drainOut" class="ota-msg"></div>
      </div>
      <div class="sys-box">
        <div class="sys-lbl">Bus capture (SavvyCAN CSV)</div>
        <a class="act-btn" style="display:block;text-align:center;text-decoration:none;" href="/api/capture?secs=10&bus=1">CAPTURE BUS 1 (10 s)</a>
        <a class="act-btn" style="display:block;text-align:center;text-decoration:none;margin-top:6px;" href="/api/capture?secs=10&bus=2">CAPTURE BUS 2 (10 s)</a>
        <div class="ota-msg">Downloads a .csv you can open in SavvyCAN. Receive-only.</div>
      </div>
      <div class="sys-box">
        <div class="sys-lbl">Auto-sleep</div>
        <button id="sleepBtn" class="act-btn" onclick="toggleSleep()">AUTO-SLEEP: ...</button>
        <div class="ota-msg">Naps when the car is off and nobody is connected; wakes with the car or the BOOT button.</div>
      </div>
    </div>
  </div>

  <!-- FOTA Firmware Update & Optional Home Wi-Fi -->
  <div class="card">
    <div class="card-title">Firmware Over-The-Air (FOTA) &amp; Wi-Fi Link</div>
    <div class="setup-grid">
      <div class="sys-box">
        <div class="sys-lbl">Update from GitHub (no file needed)</div>
        <div id="ghVer" class="ota-msg">Installed: ...</div>
        <button class="act-btn" onclick="ghCheck()">CHECK FOR UPDATE</button>
        <button id="ghBtn" class="act-btn" onclick="ghStart()" style="margin-top:6px;">UPDATE NOW</button>
        <div class="bar-track"><div id="ghBar" class="bar-fill"></div></div>
        <div id="ghMsg" class="ota-msg">Downloads the latest build and resumes if WiFi drops.</div>
      </div>
      <div class="sys-box">
        <div class="sys-lbl">Browser Firmware Update (.bin)</div>
        <input id="otaFile" class="field-in" type="file" accept=".bin">
        <button id="otaBtn" class="act-btn" onclick="uploadFirmware()">UPLOAD &amp; FLASH OTA</button>
        <div class="bar-track"><div id="otaBar" class="bar-fill"></div></div>
        <div id="otaMsg" class="ota-msg">Any dongle .bin works (app, update_0xe000 or full)</div>
      </div>
      <div class="sys-box">
        <div style="display:flex; justify-content:space-between; align-items:center; margin-bottom:8px;">
          <div class="sys-lbl" style="margin:0;">Wi-Fi Operation Mode</div>
          <span id="wifiModeBadge" class="status-pill">BENCH AP</span>
        </div>

        <!-- Mode Selection Buttons -->
        <div style="display:grid; grid-template-columns:1fr 1fr; gap:8px; margin-bottom:10px;">
          <button id="btnModeAP" class="act-btn" onclick="switchToBenchAP()" title="Standalone AP (192.168.4.1) for bench testing">
            <div>&#128225; Bench AP Mode</div>
            <div style="font-size:0.65rem; font-weight:normal; opacity:0.8; margin-top:2px;">192.168.4.1 (Direct)</div>
          </button>
          <button id="btnModeSTA" class="act-btn sec" onclick="switchToSimRouter()" title="Connects to home router for PC sim telemetry">
            <div>&#128246; Sim Router Mode</div>
            <div style="font-size:0.65rem; font-weight:normal; opacity:0.8; margin-top:2px;">Home LAN / Sim PC</div>
          </button>
        </div>

        <!-- Router Credentials Section -->
        <input id="wifiSsid" class="field-in" type="text" placeholder="Home Wi-Fi Router SSID">
        <input id="wifiPass" class="field-in" type="password" placeholder="Home Wi-Fi Password">
        <div style="display:flex; gap:8px; margin-top:6px;">
          <button class="act-btn" style="flex:1;" onclick="saveAndConnectRouter()">CONNECT TO ROUTER</button>
          <button class="act-btn sec" title="Clear saved router credentials and reset to AP Bench Mode" onclick="clearWifi()">RESET TO AP</button>
        </div>

        <div id="wifiMsg" class="ota-msg" style="margin-top:8px;">
          Toggle between Standalone Bench AP (192.168.4.1) and Home Router LAN (forzac2.local).
        </div>
      </div>
    </div>
  </div>

</div>

<script>
let currentIgn = 'off';
let currentMode = 0;
let telltales = { handbrake: false, left: false, right: false, hazard: false, hibeam: false };

// One-touch Vehicle-Safe <-> Bench Sim toggle (mirrors GET /api/benchmode)
async function toggleBenchMode() {
  const modeTxt = document.getElementById('modeTxt');
  const currentlyBench = modeTxt && modeTxt.textContent.indexOf('BENCH') !== -1;
  const turnOn = currentlyBench ? 0 : 1;
  if (turnOn === 1) {
    if (!confirm('Enable BENCH SIM broadcast?\n\nThe dongle will transmit cluster/telemetry frames onto the CAN bus. Use this ONLY on a bench cluster - NEVER while plugged into a real vehicle. Broadcast always boots OFF.')) return;
  }
  try {
    const r = await fetch('/api/benchmode?on=' + turnOn);
    const j = await r.json();
    if (modeTxt) modeTxt.textContent = j.bench_broadcast ? 'BENCH SIM' : 'VEHICLE-SAFE';
  } catch (e) {
    alert('Mode switch failed: ' + e);
  }
}

// Manual logging on/off (mirrors GET /api/log). Records all CAN + sensors to SD.
async function toggleLogging() {
  const logTxt = document.getElementById('logTxt');
  const on = logTxt && logTxt.textContent.indexOf('ON') !== -1;
  try {
    const r = await fetch('/api/log?on=' + (on ? 0 : 1));
    const j = await r.json();
    paintLog(j.logging);
  } catch (e) { alert('Logging switch failed: ' + e); }
}
function paintLog(on) {
  const p = document.getElementById('logPill'), t = document.getElementById('logTxt');
  if (!p || !t) return;
  t.textContent = on ? 'LOG REC' : 'LOG OFF';
  const c = on ? '#ff6b6b' : '#9ca3af';
  p.style.background = on ? 'rgba(255,90,90,0.16)' : 'rgba(156,163,175,0.12)';
  p.style.color = c; p.style.borderColor = c;
}

// Second CAN bus: AUTO <-> OFF (mirrors GET /api/bus2?cycle=1)
// Give the dongle the time (it has no clock of its own) for its OLED status screen.
fetch('/api/time?epoch=' + Math.floor(Date.now() / 1000)).catch(() => {});

async function cycleBus2() {
  try {
    const r = await fetch('/api/bus2?cycle=1');
    const j = await r.json();
    paintBus2(j.bus2_enabled, j.bus2_kbps, (j.routes||[]).length, j.bus2_auto);
  } catch (e) { alert('Bus 2 switch failed: ' + e); }
}
function paintBus2(en, kbps, routes, auto) {
  const p = document.getElementById('bus2Pill'), t = document.getElementById('bus2Txt');
  if (!p || !t) return;
  t.textContent = en ? ('BUS2 ' + kbps + 'K' + (routes ? ' \u00b7 ' + routes : '')) : (auto ? 'BUS2 AUTO\u2026' : 'BUS2 OFF');
  const c = en ? '#60a5fa' : '#9ca3af';
  p.style.background = en ? 'rgba(96,165,250,0.16)' : 'rgba(156,163,175,0.12)';
  p.style.color = c; p.style.borderColor = c;
}

// --- Tabs: each .card is assigned to a tab by matching keywords in its title ---
var TAB_MAP = {
  cluster: ['ignition','drive mode','simulator dynamics','now playing','bench sim','steering wheel','telltale'],
  asbuilt: ['odometer','asbuilt','eeprom'],
  diag:    ['phone tools','fault','battery','capture','diagnostic'],
  system:  ['firmware','wi-fi','fota','ota','network']
};
function cardTab(card) {
  var dt = card.getAttribute('data-tab'); if (dt) return dt;   // explicit override
  var e = card.querySelector('.card-title');
  var t = (e ? e.textContent : '').toLowerCase();
  for (var k in TAB_MAP) { for (var i = 0; i < TAB_MAP[k].length; i++) { if (t.indexOf(TAB_MAP[k][i]) >= 0) return k; } }
  return 'cluster';
}
function showTab(tab) {
  document.querySelectorAll('.card').forEach(function (c) { c.style.display = (cardTab(c) === tab) ? '' : 'none'; });
  // Hide the 2-col grid wrapper when none of its cards are on this tab (avoids an empty gap).
  document.querySelectorAll('.control-grid').forEach(function (g) {
    var any = Array.prototype.some.call(g.querySelectorAll('.card'), function (c) { return c.style.display !== 'none'; });
    g.style.display = any ? '' : 'none';
  });
  document.querySelectorAll('.tabbtn').forEach(function (b) { b.classList.toggle('active', b.getAttribute('data-tab') === tab); });
}
window.addEventListener('load', function () { try { showTab('cluster'); } catch (e) {} });

function updateUI(data) {
  if (typeof data.bus2_enabled !== 'undefined') paintBus2(data.bus2_enabled, data.bus2_kbps, data.bus_routes, data.bus2_auto);
  if (typeof data.logging !== 'undefined') paintLog(data.logging);
  // Update Header & Page Title dynamically from FW version
  if (data.version) {
    const verEl = document.getElementById('fwVersion');
    if (verEl) verEl.textContent = data.version;
    const shortVer = data.version.split(' ')[0];
    document.title = 'Ford C2 Cluster Sim Controller ' + shortVer;
  }

  // Bench-broadcast mode pill (green = Vehicle-Safe/passive, red = Bench Sim/broadcasting)
  const modePill = document.getElementById('modePill');
  const modeTxt  = document.getElementById('modeTxt');
  if (modePill && modeTxt && typeof data.bench_broadcast !== 'undefined') {
    if (data.bench_broadcast) {
      modeTxt.textContent = 'BENCH SIM';
      modePill.style.background  = 'rgba(255,90,90,0.16)';
      modePill.style.color       = '#ff6b6b';
      modePill.style.borderColor = '#ff6b6b';
    } else {
      modeTxt.textContent = 'VEHICLE-SAFE';
      modePill.style.background  = 'rgba(74,222,128,0.16)';
      modePill.style.color       = '#4ade80';
      modePill.style.borderColor = '#4ade80';
    }
  }

  // Update ignition states
  const startBtn = document.getElementById('startBtn');
  const ignOff = document.getElementById('ignOff');
  const ignAcc = document.getElementById('ignAcc');
  const ignRun = document.getElementById('ignRun');
  const btnTxtMid = document.querySelector('#startBtn .btn-txt-mid');
  const btnTxtBot = document.querySelector('#startBtn .btn-txt-bot');

  startBtn.className = 'start-button';
  ignOff.className = 'ign-btn';
  ignAcc.className = 'ign-btn';
  ignRun.className = 'ign-btn';

  if (data.ign === 2) {
    currentIgn = 'run';
    startBtn.classList.add('run');
    ignRun.classList.add('active', 'run');
    if (btnTxtMid) btnTxtMid.textContent = 'RUNNING';
    if (btnTxtBot) btnTxtBot.textContent = 'RE-WAKE';
  } else if (data.ign === 1) {
    currentIgn = 'acc';
    startBtn.classList.add('acc');
    ignAcc.classList.add('active', 'acc');
    if (btnTxtMid) btnTxtMid.textContent = 'ACC';
    if (btnTxtBot) btnTxtBot.textContent = 'TAP RUN';
  } else {
    currentIgn = 'off';
    ignOff.classList.add('active');
    if (btnTxtMid) btnTxtMid.textContent = 'START';
    if (btnTxtBot) btnTxtBot.textContent = 'WAKE';
  }

  // Update Drive Modes
  currentMode = data.mode;
  for (let i = 0; i < 5; i++) {
    const el = document.getElementById('mode' + i);
    if (el) {
      if (i === currentMode) {
        el.classList.add('active');
      } else {
        el.classList.remove('active');
      }
    }
  }

  // Update Status Pill
  const pill = document.getElementById('statusPill');
  const txt = document.getElementById('statusTxt');
  if (data.forza_online) {
    pill.className = 'status-pill';
    let simName = 'SIM';
    if (data.udp_fmt) {
      if (data.udp_fmt.indexOf('BeamNG') !== -1) simName = 'BEAMNG';
      else if (data.udp_fmt.indexOf('Project CARS') !== -1 || data.udp_fmt.indexOf('AMS2') !== -1) simName = 'PCARS2';
      else if (data.udp_fmt.indexOf('Forza') !== -1) simName = 'FORZA';
      else if (data.udp_fmt !== 'None') simName = data.udp_fmt.split(' ')[0].toUpperCase();
    }
    const hzStr = (data.fps !== undefined && data.fps > 0) ? (' ' + data.fps.toFixed(0) + ' HZ') : ' LIVE';
    txt.textContent = simName + hzStr;
  } else {
    pill.className = 'status-pill offline';
    txt.textContent = (currentIgn === 'run') ? 'ENGINE IDLE' : 'STANDBY';
  }

  // Update Live Telemetry Diagnostics Banner
  const teleLed = document.getElementById('teleLed');
  const teleStat = document.getElementById('teleStatus');
  const teleFmt = document.getElementById('teleFmt');
  const telePkts = document.getElementById('telePkts');
  const teleFps = document.getElementById('teleFps');
  const teleLen = document.getElementById('teleLen');

  if (telePkts) telePkts.textContent = (data.udp_pkts || 0).toLocaleString();
  if (teleFps) teleFps.textContent = (data.fps || 0).toFixed(1) + ' FPS';
  if (teleLen) teleLen.textContent = data.udp_len ? (data.udp_len + ' bytes') : '--';
  if (teleFmt) teleFmt.textContent = data.udp_fmt || '--';

  const selProf = document.getElementById('selSimProfile');
  if (selProf && document.activeElement !== selProf && data.sim_profile !== undefined) {
    selProf.value = data.sim_profile;
  }

  if (data.forza_online) {
    if (teleLed) { teleLed.style.background = '#3fb950'; teleLed.style.boxShadow = '0 0 8px #3fb950'; }
    if (teleStat) {
      teleStat.style.color = '#3fb950';
      teleStat.textContent = (data.udp_race === 1) ? 'ACTIVE (Driving)' : 'STREAMING (Menu / Standby)';
    }
  } else {
    if (teleLed) { teleLed.style.background = '#484f58'; teleLed.style.boxShadow = 'none'; }
    if (teleStat) {
      teleStat.style.color = '#8b949e';
      teleStat.textContent = (data.udp_pkts > 0) ? 'SIGNAL PAUSED (>2s)' : 'WAITING FOR SIM TELEMETRY...';
    }
  }

  // Update Live "Now Playing" Media Card
  const mTitle = document.getElementById('mediaTitleTxt');
  const mArtist = document.getElementById('mediaArtistTxt');
  const mApp = document.getElementById('mediaAppBadge');
  const mPlay = document.getElementById('mediaPlayBadge');

  if (mTitle && data.media_title) mTitle.textContent = data.media_title;
  if (mArtist && data.media_artist) mArtist.textContent = data.media_artist + (data.media_album ? (' • ' + data.media_album) : '');
  if (mApp && data.media_app) mApp.textContent = data.media_app;
  if (mPlay) {
    if (data.media_playing) {
      mPlay.textContent = '▶ PLAYING';
      mPlay.style.color = '#1db954';
      mPlay.style.borderColor = '#1db954';
      mPlay.style.background = 'rgba(29,185,84,0.2)';
    } else {
      mPlay.textContent = '⏸ PAUSED';
      mPlay.style.color = '#8b949e';
      mPlay.style.borderColor = '#30363d';
      mPlay.style.background = 'rgba(139,148,158,0.1)';
    }
  }

  // Telemetry Values
  document.getElementById('spdVal').innerHTML = data.spd_mph.toFixed(1) + ' <span style="font-size:0.8rem;color:var(--text-muted);">MPH</span>';
  document.getElementById('rpmVal').textContent = data.rpm;
  
  let gearStr = data.gear;
  if (data.gear === 0) gearStr = 'R';
  else if (data.gear === 11) gearStr = 'N';
  else if (data.gear === 15) gearStr = 'P';
  else if (data.gear === 13) gearStr = 'D';
  else if (data.gear === 14) gearStr = 'S';
  else if (data.gear >= 1 && data.gear <= 10) gearStr = 'M' + data.gear;
  document.getElementById('gearVal').textContent = gearStr;

  document.getElementById('boostVal').innerHTML = data.boost_psi.toFixed(1) + ' <span style="font-size:0.8rem;color:var(--text-muted);">PSI</span>';

  // Progress Bars
  document.getElementById('thrBar').style.width = data.throttle + '%';
  document.getElementById('thrVal').textContent = data.throttle + '%';
  document.getElementById('brkBar').style.width = data.brake + '%';
  document.getElementById('brkVal').textContent = data.brake + '%';

  const bstPct = Math.max(0, Math.min(100, (data.boost_psi / 25.0) * 100));
  document.getElementById('bstBar').style.width = bstPct + '%';
  document.getElementById('bstVal').textContent = data.boost_psi.toFixed(1) + ' psi';

  const awdPct = Math.max(0, Math.min(100, (data.awd_tq / 1800.0) * 100));
  document.getElementById('awdBar').style.width = awdPct + '%';
  document.getElementById('awdVal').textContent = data.awd_tq + ' Nm';

  // Telltales
  document.getElementById('ttPrk').classList.toggle('active', data.tt_prk);
  document.getElementById('ttL').classList.toggle('active', data.tt_left);
  document.getElementById('ttR').classList.toggle('active', data.tt_right);
  document.getElementById('ttHaz').classList.toggle('active', data.tt_haz);
  document.getElementById('ttHi').classList.toggle('active', data.tt_hi);

  // Extended Telltales & Lighting
  const setElClass = (id, base, active, actClass) => {
    const el = document.getElementById(id);
    if (el) el.className = base + (active ? (' active ' + (actClass || '')) : '');
  };
  setElClass('ttFogF', 'tt-btn fog', data.fog_front, 'fog');
  setElClass('ttFogR', 'tt-btn warn', data.fog_rear, 'warn');
  setElClass('ttDrl', 'tt-btn beam', data.drl, 'beam');
  setElClass('ttLow', 'tt-btn beam', data.low_beam, 'beam');
  setElClass('ttWrench', 'tt-btn warn', data.wrench, 'warn');
  setElClass('ttBlis', 'tt-btn warn', data.blis, 'warn');
  setElClass('ttMil', 'tt-btn yel', data.mil, 'yel');
  setElClass('ttOil', 'tt-btn prk', data.oil_warn, 'prk');
  setElClass('ttAbs', 'tt-btn yel', data.abs, 'yel');
  setElClass('ttEsc', 'tt-btn yel', data.esc, 'yel');
  setElClass('ttEscOff', 'tt-btn yel', data.esc_off, 'yel');
  setElClass('ttAirbag', 'tt-btn prk', data.airbag, 'prk');
  setElClass('ttSeatbelt', 'tt-btn prk', data.seatbelt, 'prk');
  setElClass('ttDoorFL', 'tt-btn door', data.door_fl, 'door');
  setElClass('ttDoorFR', 'tt-btn door', data.door_fr, 'door');
  setElClass('ttDoorRL', 'tt-btn door', data.door_rl, 'door');
  setElClass('ttDoorRR', 'tt-btn door', data.door_rr, 'door');
  setElClass('ttHood', 'tt-btn door', data.hood, 'door');
  setElClass('ttTrunk', 'tt-btn door', data.trunk, 'door');

  // Gear selector bar active highlight
  const gearMap = {0:'gearR', 11:'gearN', 15:'gearP', 13:'gearD', 14:'gearS', 1:'gearM1', 2:'gearM2', 3:'gearM3', 4:'gearM4', 5:'gearM5', 6:'gearM6', 7:'gearM7', 8:'gearM8'};
  for (let k in gearMap) {
    const el = document.getElementById(gearMap[k]);
    if (el) el.classList.toggle('active', data.gear === parseInt(k));
  }

  // Live Cluster Odometer broadcast
  if (data.cluster_odo_km !== undefined && data.cluster_odo_km > 0) {
    const b = document.getElementById('liveOdoBadge');
    if (b) b.textContent = 'Cluster Broadcast (0x430): ' + data.cluster_odo_km + ' km (' + data.cluster_odo_mi + ' mi)';
  }

  // Sync sliders if user is not actively dragging them
  if (!userDraggingSlider) {
    const chk = document.getElementById('chkManualOverride');
    if (chk) chk.checked = !!data.manual;

    const sRpm = document.getElementById('sldRpm'); if (sRpm) sRpm.value = data.rpm;
    const vRpm = document.getElementById('sldRpmVal'); if (vRpm) vRpm.textContent = data.rpm + ' RPM';

    const sSpd = document.getElementById('sldSpd'); if (sSpd) sSpd.value = Math.round(data.spd_kph);
    const vSpd = document.getElementById('sldSpdVal'); if (vSpd) vSpd.textContent = Math.round(data.spd_kph) + ' km/h (' + Math.round(data.spd_mph) + ' mph)';

    if (data.fuel_pct !== undefined) {
      const sFuel = document.getElementById('sldFuel'); if (sFuel) sFuel.value = data.fuel_pct;
      const vFuel = document.getElementById('sldFuelVal'); if (vFuel) vFuel.textContent = data.fuel_pct + ' %';
    }
    if (data.temp_c !== undefined) {
      const sTemp = document.getElementById('sldTemp'); if (sTemp) sTemp.value = data.temp_c;
      const vTemp = document.getElementById('sldTempVal'); if (vTemp) vTemp.textContent = data.temp_c + ' °C (' + Math.round(data.temp_c * 1.8 + 32) + ' °F)';
    }
    const sBst = document.getElementById('sldBst'); if (sBst) sBst.value = data.boost_psi.toFixed(1);
    const vBst = document.getElementById('sldBstVal'); if (vBst) vBst.textContent = data.boost_psi.toFixed(1) + ' PSI';

    const sAwd = document.getElementById('sldAwd'); if (sAwd) sAwd.value = data.awd_tq;
    const vAwd = document.getElementById('sldAwdVal'); if (vAwd) vAwd.textContent = data.awd_tq + ' Nm';

    if (data.amb_temp !== undefined) {
      const sAmb = document.getElementById('sldAmb'); if (sAmb) sAmb.value = data.amb_temp;
      const vAmb = document.getElementById('sldAmbVal'); if (vAmb) vAmb.textContent = data.amb_temp + ' °C (' + Math.round(data.amb_temp * 1.8 + 32) + ' °F)';
    }
    if (data.dimmer !== undefined) {
      const sDim = document.getElementById('sldDim'); if (sDim) sDim.value = data.dimmer;
      const vDim = document.getElementById('sldDimVal'); if (vDim) vDim.textContent = data.dimmer + (data.day_night === 2 ? ' (Night)' : ' (Day)');
    }
    if (data.oil_life !== undefined) {
      const sOil = document.getElementById('sldOil'); if (sOil) sOil.value = data.oil_life;
      const vOil = document.getElementById('sldOilVal'); if (vOil) vOil.textContent = data.oil_life + ' %';
    }
    if (data.tpms !== undefined) {
      const sTpms = document.getElementById('sldTpms'); if (sTpms) sTpms.value = data.tpms;
      const vTpms = document.getElementById('sldTpmsVal'); if (vTpms) vTpms.textContent = data.tpms + ' kPa (~' + Math.round(data.tpms * 0.145038) + ' psi)';
    }
  }


  // CAN & Network Badges
  const canPill = document.getElementById('canPill');
  const canTxt = document.getElementById('canTxt');
  if (data.can_state === 'OK') {
    canPill.className = 'status-pill';
    canTxt.textContent = 'CAN OK (' + data.can_tx + ')';
  } else if (data.can_state === 'NO_ACK') {
    canPill.className = 'status-pill warn';
    canTxt.textContent = 'CAN NO ACK';
  } else {
    canPill.className = 'status-pill offline';
    canTxt.textContent = 'CAN ' + (data.can_state || 'ERR');
  }
  const net = document.getElementById('netInfo');
  const badge = document.getElementById('wifiModeBadge');
  const btnAP = document.getElementById('btnModeAP');
  const btnSTA = document.getElementById('btnModeSTA');
  const ssidIn = document.getElementById('wifiSsid');

  if (data.sta_ssid && ssidIn && !ssidIn.value && document.activeElement !== ssidIn) {
    ssidIn.value = data.sta_ssid;
  }

  if (data.wifi_mode === 1) {
    if (btnSTA) btnSTA.className = 'act-btn';
    if (btnAP) btnAP.className = 'act-btn sec';
    if (data.wifi_fallback) {
      if (badge) { badge.className = 'status-pill offline'; badge.textContent = 'ROUTER FAILED (FALLBACK AP)'; }
      if (net) net.textContent = 'FALLBACK AP 192.168.4.1 (Router unreachable)';
    } else if (data.sta_ok) {
      if (badge) { badge.className = 'status-pill'; badge.textContent = 'ROUTER ONLINE (' + data.sta_ip + ')'; }
      if (net) net.textContent = 'LAN ' + data.sta_ip + ' | forzac2.local';
    } else {
      if (badge) { badge.className = 'status-pill warn'; badge.textContent = 'CONNECTING...'; }
      if (net) net.textContent = 'Connecting to ' + (data.sta_ssid || 'Router') + '...';
    }
  } else {
    if (btnAP) btnAP.className = 'act-btn';
    if (btnSTA) btnSTA.className = 'act-btn sec';
    if (badge) { badge.className = 'status-pill'; badge.textContent = 'BENCH AP (192.168.4.1)'; }
    if (net) net.textContent = 'AP 192.168.4.1 (Bench Mode)';
  }
}

let pollBusy = false;
let pollFail = 0;

function pollStatus() {
  if (pollBusy) return;
  pollBusy = true;
  const ctrl = (typeof AbortController !== 'undefined') ? new AbortController() : null;
  const timer = ctrl ? setTimeout(() => ctrl.abort(), 1500) : null;
  const opts = ctrl ? { signal: ctrl.signal, cache: 'no-store' } : { cache: 'no-store' };

  fetch('/api/status', opts)
    .then(r => r.json())
    .then(data => {
      pollFail = 0;
      updateUI(data);
    })
    .catch(() => {
      pollFail++;
      if (pollFail >= 4) {
        document.getElementById('statusPill').className = 'status-pill offline';
        document.getElementById('statusTxt').textContent = 'RECONNECTING...';
      }
    })
    .finally(() => {
      if (timer) clearTimeout(timer);
      pollBusy = false;
    });
}

function toggleEngineStart() {
  // PUSHING START ALWAYS ENFORCES RUN & SENDS WAKE BURST!
  // NEVER shuts off the cluster from this main button!
  setIgnition('run');
}

function setIgnition(state) {
  fetch('/api/battery?state=' + state, { method: 'POST', cache: 'no-store' })
    .then(() => { pollBusy = false; pollStatus(); })
    .catch(() => {});
}

function setMode(modeId) {
  fetch('/api/theme?id=' + modeId, { method: 'POST', cache: 'no-store' })
    .then(() => { pollBusy = false; pollStatus(); })
    .catch(() => {});
}

function changeSimProfile(val) {
  fetch('/api/sim_profile?profile=' + val, { method: 'POST', cache: 'no-store' })
    .then(r => r.json())
    .then(d => {
      pollBusy = false;
      pollStatus();
    })
    .catch(() => {});
}

function sendManualMedia(isPlaying) {
  const t = document.getElementById('manualTrackTitle').value.trim() || 'Custom Track';
  const a = document.getElementById('manualTrackArtist').value.trim() || 'Custom Artist';
  const status = isPlaying ? 'playing' : 'paused';
  fetch('/api/media?title=' + encodeURIComponent(t) + '&artist=' + encodeURIComponent(a) + '&status=' + status + '&app=WebGUI', { method: 'POST', cache: 'no-store' })
    .then(r => r.json())
    .then(() => { pollBusy = false; pollStatus(); })
    .catch(() => {});
}

function switchClusterToAudioTab() {
  // Pulse Menu -> Down -> OK to navigate directly to Audio tab on 12.3" cluster
  fetch('/api/btn?key=menu&action=press', { method: 'POST', cache: 'no-store' })
    .then(() => {
      setTimeout(() => {
        fetch('/api/btn?key=down&action=press', { method: 'POST', cache: 'no-store' })
          .then(() => {
            setTimeout(() => {
              fetch('/api/btn?key=ok&action=press', { method: 'POST', cache: 'no-store' });
            }, 300);
          });
      }, 300);
    });
}


// Bench Interactive Controls & Sliders State
let userDraggingSlider = false;
let odoUnitIsKm = true;
let simSliderDebounceTimer = null;

function onSliderChange(name, val) {
  userDraggingSlider = true;
  // Update local display text immediately
  if (name === 'rpm') document.getElementById('sldRpmVal').textContent = val + ' RPM';
  else if (name === 'speed') {
    const kph = parseFloat(val);
    const mph = (kph * 0.621371).toFixed(0);
    document.getElementById('sldSpdVal').textContent = kph + ' km/h (' + mph + ' mph)';
  }
  else if (name === 'fuel') document.getElementById('sldFuelVal').textContent = val + ' %';
  else if (name === 'temp') {
    const c = parseInt(val);
    const f = Math.round(c * 1.8 + 32);
    document.getElementById('sldTempVal').textContent = c + ' °C (' + f + ' °F)';
  }
  else if (name === 'boost') document.getElementById('sldBstVal').textContent = parseFloat(val).toFixed(1) + ' PSI';
  else if (name === 'awd') document.getElementById('sldAwdVal').textContent = val + ' Nm';
  else if (name === 'amb_temp') {
    const c = parseInt(val);
    const f = Math.round(c * 1.8 + 32);
    document.getElementById('sldAmbVal').textContent = c + ' °C (' + f + ' °F)';
  }
  else if (name === 'dimmer') {
    const d = parseInt(val);
    document.getElementById('sldDimVal').textContent = d + (d >= 18 ? ' (Max Day)' : '');
  }
  else if (name === 'oil_life') document.getElementById('sldOilVal').textContent = val + ' %';
  else if (name === 'tpms') {
    const kpa = parseInt(val);
    const psi = Math.round(kpa * 0.145038);
    document.getElementById('sldTpmsVal').textContent = kpa + ' kPa (~' + psi + ' psi)';
  }

  // Ensure manual override is checked
  const chk = document.getElementById('chkManualOverride');
  if (chk && !chk.checked) {
    chk.checked = true;
  }

  // Debounced API dispatch
  if (simSliderDebounceTimer) clearTimeout(simSliderDebounceTimer);
  simSliderDebounceTimer = setTimeout(() => {
    fetch('/api/control?' + encodeURIComponent(name) + '=' + encodeURIComponent(val) + '&manual=1', { method: 'POST', cache: 'no-store' })
      .finally(() => { setTimeout(() => { userDraggingSlider = false; }, 300); });
  }, 40);
}

function toggleManualOverride(checked) {
  fetch('/api/control?manual=' + (checked ? '1' : '0'), { method: 'POST', cache: 'no-store' })
    .then(() => { pollBusy = false; pollStatus(); });
}

function triggerNeedleSweep() {
  const chk = document.getElementById('chkManualOverride');
  if (chk) chk.checked = true;
  userDraggingSlider = true;
  const startMs = Date.now();
  const sweepTimer = setInterval(() => {
    const elapsed = Date.now() - startMs;
    const total = 3800;
    if (elapsed >= total) {
      clearInterval(sweepTimer);
      userDraggingSlider = false;
      return;
    }
    let t = 0;
    if (elapsed < 1600) {
      t = 0.5 * (1 - Math.cos((elapsed / 1600) * Math.PI));
    } else if (elapsed < 2200) {
      t = 1.0;
    } else {
      const frac = (elapsed - 2200) / 1600;
      t = 0.5 * (1 + Math.cos(frac * Math.PI));
    }
    const curRpm = Math.round(800 + t * 6200);
    const curSpd = Math.round(t * 240);
    const sR = document.getElementById('sldRpm'); if (sR) sR.value = curRpm;
    const vR = document.getElementById('sldRpmVal'); if (vR) vR.textContent = curRpm + ' RPM';
    const sS = document.getElementById('sldSpd'); if (sS) sS.value = curSpd;
    const vS = document.getElementById('sldSpdVal'); if (vS) vS.textContent = curSpd + ' km/h (' + Math.round(curSpd * 0.621371) + ' mph)';
    const rV = document.getElementById('rpmVal'); if (rV) rV.textContent = curRpm;
    const sV = document.getElementById('spdVal'); if (sV) sV.innerHTML = Math.round(curSpd * 0.621371) + ' <span style="font-size:0.8rem;color:var(--text-muted);">MPH</span>';
  }, 50);

  fetch('/api/control?action=needle_sweep', { method: 'POST', cache: 'no-store' })
    .then(() => { pollBusy = false; pollStatus(); });
}

function setSimGear(g) {
  const chk = document.getElementById('chkManualOverride');
  if (chk) chk.checked = true;
  fetch('/api/control?gear=' + g + '&manual=1', { method: 'POST', cache: 'no-store' })
    .then(() => { pollBusy = false; pollStatus(); });
}

let isNightTheme = false;
function toggleDayNight() {
  isNightTheme = !isNightTheme;
  const btn = document.getElementById('btnDayNight');
  btn.textContent = isNightTheme ? 'DAY' : 'NIGHT';
  const val = isNightTheme ? 2 : 1;
  fetch('/api/control?day_night=' + val, { method: 'POST', cache: 'no-store' })
    .then(() => { pollBusy = false; pollStatus(); });
}

function toggleOdoUnit() {
  odoUnitIsKm = !odoUnitIsKm;
  document.getElementById('btnOdoUnit').textContent = odoUnitIsKm ? 'KM' : 'MILES';
}

function readStoredOdometer() {
  const log = document.getElementById('odoLog');
  log.textContent = '[UDS 0x404C] Reading stored odometer from cluster NVM EEPROM...';
  fetch('/api/odometer?action=read', { method: 'POST', cache: 'no-store' })
    .then(r => r.json())
    .then(d => {
      if (d.ok) {
        document.getElementById('storedOdoKm').textContent = d.nvm_km + ' km';
        document.getElementById('storedOdoMi').textContent = d.nvm_mi + ' miles';
        log.textContent = '[UDS OK] Cluster Stored Odometer: ' + d.nvm_km + ' km (' + d.nvm_mi + ' miles)';
      } else {
        log.textContent = '[UDS ERR] ' + (d.msg || 'Failed to read odometer DID 0x404C');
      }
    })
    .catch(e => { log.textContent = '[UDS ERR] Network error reading odometer'; });
}

function writeOdometer() {
  const inp = document.getElementById('odoInput');
  const val = parseInt(inp.value);
  const log = document.getElementById('odoLog');
  if (!val || val <= 0) {
    alert('Please enter a valid target odometer mileage!');
    return;
  }
  const unit = odoUnitIsKm ? 'km' : 'miles';
  if (!confirm('Program cluster odometer to ' + val + ' ' + unit + ' via UDS DID 0x404C?\n\nNOTE: Cluster requires Security Access Level 3 (zaCK HMAC-SHA1). Odometer can only be increased.')) {
    return;
  }

  log.textContent = '[UDS 0x404C] Unlocking Security Level 3 & programming ' + val + ' ' + unit + '...';
  fetch('/api/odometer?action=write&' + unit + '=' + val, { method: 'POST', cache: 'no-store' })
    .then(r => r.json())
    .then(d => {
      if (d.ok) {
        log.textContent = '[UDS 0x404C SUCCESS] ' + (d.msg || 'Odometer programmed successfully!') + ' (' + d.km + ' km / ' + d.miles + ' mi)';
        document.getElementById('storedOdoKm').textContent = d.km + ' km';
        document.getElementById('storedOdoMi').textContent = d.miles + ' miles';
        pollBusy = false; pollStatus();
      } else {
        log.textContent = '[UDS 0x404C ERROR] ' + (d.msg || 'Write failed');
        alert('Odometer write error: ' + (d.msg || 'Unknown error'));
      }
    })
    .catch(e => { log.textContent = '[UDS ERR] Network request failed'; });
}

function toggleTelltale(name) {
  fetch('/api/telltale?name=' + name, { method: 'POST', cache: 'no-store' })
    .then(() => { pollBusy = false; pollStatus(); })
    .catch(() => {});
}

function sendSteerBtn(key, action) {
  fetch('/api/btn?key=' + encodeURIComponent(key) + '&action=' + action, { method: 'POST', cache: 'no-store' })
    .catch(() => {});
}

// ---- Phone tools ----
async function dtcScan() {
  const o = document.getElementById('dtcOut'); o.textContent = 'Scanning every module...';
  try {
    const j = await (await fetch('/api/dtcscan')).json();
    let h = j.present + ' modules answered, ' + j.faults + ' fault code' + (j.faults == 1 ? '' : 's') + '.';
    for (const m of j.modules) for (const c of m.codes) h += '<br><b>' + m.tag + '</b> ' + c.code + (c.stored ? ' (stored)' : ' (pending)');
    o.innerHTML = h;
  } catch (e) { o.textContent = 'Scan failed: ' + e; }
}
async function dtcClear() {
  if (!confirm('Clear fault codes in EVERY module?')) return;
  const o = document.getElementById('dtcOut'); o.textContent = 'Clearing...';
  try { const j = await (await fetch('/api/dtcclear?addr=all')).json(); o.textContent = 'Cleared ' + j.cleared + ' modules. Scan again to confirm.'; }
  catch (e) { o.textContent = 'Clear failed: ' + e; }
}
function paintPower(j) {
  const b = document.getElementById('sleepBtn'); if (b) b.textContent = 'AUTO-SLEEP: ' + (j.sleep ? 'ON' : 'OFF');
  const o = document.getElementById('batOut'), t = j.test;
  if (o && t) {
    if (t.state === 'crank_wait') o.textContent = 'Waiting for the crank... start the engine now. (rest ' + t.rest.toFixed(2) + ' V)';
    else if (t.state === 'charging_test') o.textContent = 'Measuring charging voltage (10 s)...';
    else if (t.state === 'done' || t.state === 'failed')
      o.textContent = (t.kind == 1 ? 'Crank: rest ' + t.rest.toFixed(2) + ' V, lowest ' + t.min.toFixed(2) + ' V. '
                                   : 'Charging: ' + t.avg.toFixed(2) + ' V average. ') + t.verdict;
  }
  const d = document.getElementById('drainOut');
  if (d && j.drain) d.textContent = j.drain.mv.length > 2 ? ('Overnight log: ' + j.drain.mv.length + ' samples, ' +
      (j.drain.rate_vph * 1000).toFixed(0) + ' mV/hour ' + (j.drain.rate_vph > 0.05 ? '(HIGH drain)' : '(normal)')) : '';
}
async function powerPoll() { try { const j = await (await fetch('/api/battery')).json(); paintPower(j);
  if (j.test.state === 'crank_wait' || j.test.state === 'charging_test') setTimeout(powerPoll, 1000); } catch (e) {} }
async function batTest(k) { try { const j = await (await fetch('/api/battery?test=' + k)).json(); if (!j.ok) alert(j.err); paintPower(j); setTimeout(powerPoll, 800); } catch (e) {} }
async function toggleSleep() { try { const cur = document.getElementById('sleepBtn').textContent.indexOf('ON') > 0;
  paintPower(await (await fetch('/api/battery?sleep=' + (cur ? 0 : 1))).json()); } catch (e) {} }
powerPoll();

// ---- GitHub self-update ----
let ghTimer = null;
function ghPaint(j) {
  const v = document.getElementById('ghVer'), m = document.getElementById('ghMsg'), b = document.getElementById('ghBar');
  if (v) v.textContent = 'Installed v' + j.local + (j.remote ? ('   |   Latest v' + j.remote + (j.update_available ? '  (update available)' : '  (up to date)')) : '');
  if (b) b.style.width = (j.pct || 0) + '%';
  if (!m) return;
  if (j.state === 'downloading') m.textContent = 'Downloading ' + j.pct + '%  (' + Math.round(j.bytes / 1024) + ' KB' + (j.retries ? ', resumed ' + j.retries + 'x' : '') + ')';
  else if (j.state === 'checking') m.textContent = 'Checking GitHub...';
  else if (j.state === 'done') m.textContent = 'Verified - rebooting into the new firmware...';
  else if (j.state === 'failed') m.textContent = 'Failed: ' + j.last_error;
  else if (!j.ok && j.err) m.textContent = j.err;
}
async function ghPoll() {
  try {
    const j = await (await fetch('/api/fota')).json();
    ghPaint(j);
    if (j.state === 'checking' || j.state === 'downloading' || j.state === 'done') ghTimer = setTimeout(ghPoll, 1000);
  } catch (e) { const m = document.getElementById('ghMsg'); if (m) m.textContent = 'Dongle rebooting... reload in a few seconds.'; }
}
async function ghCheck() {
  try { ghPaint(await (await fetch('/api/fota?check=1')).json()); } catch (e) {}
}
async function ghStart() {
  if (!confirm('Download and install the latest dongle firmware from GitHub now?')) return;
  try { const j = await (await fetch('/api/fota?start=1')).json(); ghPaint(j); if (j.ok) ghPoll(); } catch (e) {}
}
fetch('/api/fota').then(r => r.json()).then(ghPaint).catch(() => {});

function uploadFirmware() {
  const inp = document.getElementById('otaFile');
  const msg = document.getElementById('otaMsg');
  const bar = document.getElementById('otaBar');
  const btn = document.getElementById('otaBtn');
  if (!inp.files || !inp.files.length) {
    msg.textContent = 'Pick a .bin file first (*_APP_0x10000.bin)';
    return;
  }
  const file = inp.files[0];
  const fd = new FormData();
  fd.append('firmware', file, file.name);
  const xhr = new XMLHttpRequest();
  btn.disabled = true;
  msg.textContent = 'Uploading ' + file.name + '...';
  bar.style.width = '0%';

  xhr.upload.onprogress = e => {
    if (e.lengthComputable) {
      const pct = Math.round((e.loaded / e.total) * 100);
      bar.style.width = pct + '%';
      msg.textContent = 'Flashing OTA: ' + pct + '%';
    }
  };
  xhr.onload = () => {
    btn.disabled = false;
    try {
      const res = JSON.parse(xhr.responseText);
      if (xhr.status === 200 && res.ok) {
        bar.style.width = '100%';
        msg.textContent = res.msg + ' Reloading in 5s...';
        setTimeout(() => location.reload(), 5000);
      } else {
        msg.textContent = 'Error: ' + (res.err || xhr.responseText);
      }
    } catch (_) {
      msg.textContent = 'HTTP ' + xhr.status + ': ' + xhr.responseText;
    }
  };
  xhr.onerror = () => {
    btn.disabled = false;
    msg.textContent = 'Upload failed (connection lost)';
  };
  xhr.open('POST', '/update', true);
  xhr.send(fd);
}

function switchToBenchAP() {
  const msg = document.getElementById('wifiMsg');
  if (!confirm('Switch to Standalone Bench AP Mode (192.168.4.1)?\n\nThe dongle will reboot into SoftAP mode.')) return;
  if (msg) msg.textContent = 'Switching to Bench AP Mode & rebooting...';
  fetch('/api/wifi?mode=0', { method: 'POST', cache: 'no-store' })
    .then(r => r.json())
    .then(d => {
      if (msg) msg.innerHTML = '<span style="color:#58a6ff;">' + (d.msg || 'Rebooting into AP Mode...') + '<br>Connect device to Wi-Fi <b>Forza-C2-Cluster</b> (pass: <b>12345678</b>) and open <b>http://192.168.4.1/</b> in 5s.</span>';
    })
    .catch(() => {
      if (msg) msg.innerHTML = '<span style="color:#58a6ff;">Rebooting into AP Mode... Connect to <b>Forza-C2-Cluster</b> (pass: 12345678) and open <b>http://192.168.4.1/</b></span>';
    });
}

function switchToSimRouter() {
  const ssidIn = document.getElementById('wifiSsid');
  const ssid = ssidIn ? ssidIn.value.trim() : '';
  const msg = document.getElementById('wifiMsg');
  if (!ssid) {
    if (msg) msg.textContent = 'Enter your Home Wi-Fi Router SSID below, then click "CONNECT TO ROUTER".';
    if (ssidIn) ssidIn.focus();
    return;
  }
  saveAndConnectRouter();
}

function saveAndConnectRouter() {
  const ssidIn = document.getElementById('wifiSsid');
  const passIn = document.getElementById('wifiPass');
  const ssid = ssidIn ? ssidIn.value.trim() : '';
  const pass = passIn ? passIn.value : '';
  const msg = document.getElementById('wifiMsg');
  if (!ssid) { if (msg) msg.textContent = 'Enter Home Wi-Fi SSID first!'; return; }
  if (msg) msg.textContent = 'Saving credentials and switching to Sim Router Mode...';
  fetch('/api/wifi?mode=1&ssid=' + encodeURIComponent(ssid) + '&pass=' + encodeURIComponent(pass), { method: 'POST', cache: 'no-store' })
    .then(r => r.json())
    .then(d => {
      if (msg) {
        msg.innerHTML = '<span style="color:#3fb950;">' + (d.msg || 'Rebooting...') + '<br>Reconnect your PC/phone to your home Wi-Fi and open <b>http://forzac2.local/</b> in ~10s.</span>';
      }
    })
    .catch(() => {
      if (msg) {
        msg.innerHTML = '<span style="color:#3fb950;">Rebooting... Reconnect device to home Wi-Fi and open <b>http://forzac2.local/</b> in ~10s.</span>';
      }
    });
}

function saveWifi() { saveAndConnectRouter(); }

function clearWifi() {
  const msg = document.getElementById('wifiMsg');
  if (!confirm('Clear saved Wi-Fi router credentials and reset to Standalone Bench AP Mode?')) return;
  if (msg) msg.textContent = 'Clearing saved Wi-Fi & rebooting into Bench AP...';
  fetch('/api/wifi?clear=1', { method: 'POST', cache: 'no-store' })
    .then(r => r.json())
    .then(d => { if (msg) msg.textContent = d.msg || 'Reset complete. Rebooting into AP Mode...'; })
    .catch(() => { if (msg) msg.textContent = 'Rebooting into AP Mode... Connect to Forza-C2-Cluster'; });
}

let activeSteerEl = null;
document.querySelectorAll('.sw-btn[data-key]').forEach(el => {
  const key = el.getAttribute('data-key');
  const release = () => {
    if (el.classList.contains('pressed')) {
      el.classList.remove('pressed');
      if (activeSteerEl === el) activeSteerEl = null;
      sendSteerBtn(key, 'up');
    }
  };
  el.addEventListener('pointerdown', e => {
    e.preventDefault();
    if (activeSteerEl && activeSteerEl !== el) {
      activeSteerEl.classList.remove('pressed');
    }
    activeSteerEl = el;
    el.classList.add('pressed');
    try { el.setPointerCapture(e.pointerId); } catch (_) {}
    sendSteerBtn(key, 'down');
  });
  el.addEventListener('pointerup', release);
  el.addEventListener('pointercancel', release);
});
window.addEventListener('blur', () => {
  if (activeSteerEl) {
    activeSteerEl.classList.remove('pressed');
    activeSteerEl = null;
    sendSteerBtn('all', 'up');
  }
});

// AsBuilt Checksum Calculator (Modulo-256 Sum of Module + Block + Line + Data Bytes)
function calcFordAsbuiltCs(addr, hexData) {
  const m = addr.trim().match(/^([0-9A-Fa-f]{3})-([0-9A-Fa-f]{2})-([0-9A-Fa-f]{2})$/);
  if (!m) return '--';
  const modHi = parseInt(m[1].substr(0, 1), 16);
  const modLo = parseInt(m[1].substr(1, 2), 16);
  const blk = parseInt(m[2], 16);
  const line = parseInt(m[3], 16);
  let total = modHi + modLo + blk + line;
  const cleanHex = hexData.replace(/[^0-9A-Fa-f]/g, '');
  if (cleanHex.length % 2 !== 0) return '..';
  for (let i = 0; i < cleanHex.length; i += 2) {
    total += parseInt(cleanHex.substr(i, 2), 16);
  }
  return (total & 0xFF).toString(16).toUpperCase().padStart(2, '0');
}

const ASBUILT_ROWS = [
  { addr: '720-01-01', did: 'DE00', line: 1, desc: 'Fuel Tank / AWD / Chimes', data: '0401 0000 00' },
  { addr: '720-01-02', did: 'DE00', line: 2, desc: 'Units / Screen Layout / Cruise Menu', data: '0E1F 00' },
  { addr: '720-02-01', did: 'DE01', line: 1, desc: 'DRL / Eco Mode / Key-In Chime', data: '4D55 0000 00' },
  { addr: '720-02-02', did: 'DE01', line: 2, desc: 'Trip Computer / Seatbelt Reminder', data: '0000 00' },
  { addr: '720-03-01', did: 'DE02', line: 1, desc: 'Compass / TPMS Placard / Oil Life', data: '0000 0000 00' },
  { addr: '720-03-02', did: 'DE02', line: 2, desc: 'TPMS Thresholds / Trailer', data: '0000 00' },
  { addr: '720-04-01', did: 'DE03', line: 1, desc: 'AFE Bias / Turn Signal / Country', data: '0000 0000 00' },
  { addr: '720-04-02', did: 'DE03', line: 2, desc: 'Country Code / Fleet Mode', data: '5553 00' },
  { addr: '720-05-01', did: 'DE04', line: 1, desc: 'Menu Toggles / Chime Routing', data: '0000 0000 00' },
  { addr: '720-05-02', did: 'DE04', line: 2, desc: 'Secondary Cluster Features', data: '0020 00' },
  { addr: '720-06-01', did: 'DE05', line: 1, desc: 'Virtual Turbo Boost Gauge / AWD', data: '0010 0000 00' },
  { addr: '720-06-02', did: 'DE05', line: 2, desc: 'Gauge Scale / Performance View', data: '0000 00' },
  { addr: '720-07-01', did: 'DE06', line: 1, desc: 'Intelligent AWD / Nav / Temp Gauge', data: '0000 0001 00' },
  { addr: '720-07-02', did: 'DE06', line: 2, desc: 'Wheel Arch / Digital Speedometer', data: '0000 00' },
  { addr: '720-08-01', did: 'DE07', line: 1, desc: 'Driver Assist / LKA / Pre-Collision', data: '0000 0000 00' },
  { addr: '720-08-02', did: 'DE07', line: 2, desc: 'Cross Traffic / BLIS / Park Aid', data: '0000 0000 00' },
  { addr: '720-09-01', did: 'DE08', line: 1, desc: '★ FLP Fuel Source (Bit6: 4=CAN PCM, 0=Pins) & ESA', data: '0040 0000 00' },
  { addr: '720-09-02', did: 'DE08', line: 2, desc: 'Drive Mode Themes / Hybrid / EV', data: '0000 00' },
  { addr: '720-10-01', did: 'DE09', line: 1, desc: 'C2 12.3" LCD Theme & Calm Screen', data: '0000 0000 00' },
  { addr: '720-10-02', did: 'DE09', line: 2, desc: 'Extended C2 Display Config', data: '0000 00' },
  { addr: '720-11-01', did: 'DE0A', line: 1, desc: 'C2 Chassis / Suspension / Tow', data: '0000 0000 00' },
  { addr: '720-11-02', did: 'DE0A', line: 2, desc: 'Extended C2 Feature Flags', data: '0000 00' }
];

function formatHexGroups(hexStr) {
  const clean = hexStr.replace(/[^0-9A-Fa-f]/g, '').toUpperCase();
  let out = '';
  for (let i = 0; i < clean.length; i += 4) {
    out += clean.substr(i, 4) + ' ';
  }
  return out.trim();
}

function renderAsbuiltTable() {
  const tbody = document.getElementById('abTableBody');
  if (!tbody) return;
  tbody.innerHTML = '';
  ASBUILT_ROWS.forEach((r, idx) => {
    const cs = calcFordAsbuiltCs(r.addr, r.data);
    const tr = document.createElement('tr');
    const isFuelRow = (r.addr === '720-09-01');
    tr.style.borderBottom = '1px solid rgba(255,255,255,0.05)';
    if (isFuelRow) tr.style.background = 'rgba(0,230,118,0.08)';
    tr.innerHTML = `
      <td style="padding:6px 8px; font-weight:700; color:${isFuelRow ? 'var(--accent-green)' : 'var(--accent-blue)'};">${r.addr}</td>
      <td style="padding:6px 8px; color:${isFuelRow ? '#fff' : 'var(--text-muted)'}; font-size:0.7rem;">${r.desc}</td>
      <td style="padding:6px 8px;">
        <input id="rowIn_${idx}" class="field-in" type="text" value="${r.data}" style="padding:4px 8px; font-family:monospace; font-size:0.75rem; width:100%;" oninput="onRowDataChange(${idx})">
      </td>
      <td id="rowCs_${idx}" style="padding:6px 8px; text-align:center; font-weight:700; color:var(--accent-green);">${cs}</td>
      <td style="padding:6px 8px; text-align:right;">
        <div style="display:flex; gap:4px; justify-content:flex-end;">
          <button class="act-btn sec" style="width:auto; padding:2px 8px; font-size:0.7rem;" onclick="readRowAsbuilt(${idx})">READ</button>
          <button class="act-btn" style="width:auto; padding:2px 8px; font-size:0.7rem; border-color:var(--accent-green);" onclick="burnRowAsbuilt(${idx})">BURN</button>
        </div>
      </td>
    `;
    tbody.appendChild(tr);
  });
}

function onRowDataChange(idx) {
  const r = ASBUILT_ROWS[idx];
  const inp = document.getElementById('rowIn_' + idx);
  const csEl = document.getElementById('rowCs_' + idx);
  r.data = inp.value;
  const cs = calcFordAsbuiltCs(r.addr, r.data);
  csEl.textContent = cs;
}

function quickProgramCanFuel() {
  logUds('[ACTION] Unlocking Level 3 Security & burning 720-09-01 (DE08: FLP=PCM CAN 0x424, ESA=Off)...', '#ffd600');
  fetch('/api/asbuilt/quick_fuel', { method: 'POST', cache: 'no-store' })
    .then(r => r.json())
    .then(d => {
      if (d.ok) {
        logUds('[SUCCESS] ' + d.msg, '#00e676');
        alert(d.msg);
        setTimeout(readAllAsbuiltLines, 2500);
      } else {
        logUds('[WARN] ' + d.msg, '#ff9100');
        alert(d.msg);
      }
    })
    .catch(err => {
      logUds('[ERR] Request error: ' + err, '#ff1744');
    });
}

function readRowAsbuilt(idx) {
  const r = ASBUILT_ROWS[idx];
  logUds('[UDS READ] Fetching ' + r.addr + ' (DID 0x' + r.did + ')...', '#00d2ff');
  return fetch('/api/asbuilt/read?did=' + encodeURIComponent(r.did), { cache: 'no-store' })
    .then(res => res.json())
    .then(d => {
      if (d.ok && d.raw) {
        logUds('[UDS RX 0x728] DID 0x' + d.did + ' (' + d.len + 'B): ' + d.raw, '#00e676');
        const hex = d.raw.replace(/[^0-9A-Fa-f]/g, '').toUpperCase();
        if (hex.length >= 10) {
          ASBUILT_ROWS.forEach((row, rIdx) => {
            if (row.did === r.did) {
              const part = (row.line === 1) ? hex.substr(0, 10) : hex.substr(10);
              if (part.length > 0) {
                row.data = formatHexGroups(part);
                const inp = document.getElementById('rowIn_' + rIdx);
                if (inp) inp.value = row.data;
                onRowDataChange(rIdx);
              }
            }
          });
        }
      } else {
        logUds('[ERR] ' + (d.msg || 'Failed to read AsBuilt'), '#ff1744');
      }
    })
    .catch(err => {
      logUds('[ERR] Read error: ' + err, '#ff1744');
    });
}

function burnRowAsbuilt(idx) {
  const r = ASBUILT_ROWS[idx];
  const cs = calcFordAsbuiltCs(r.addr, r.data);
  const cleanHex = r.data.replace(/[^0-9A-Fa-f]/g, '').toUpperCase();
  logUds('[UDS WRITE] Writing ' + r.addr + ' (DID 0x' + r.did + ') Data: ' + cleanHex + ' (CS: ' + cs + ')', '#ffd600');
  fetch('/api/asbuilt/write?did=' + encodeURIComponent(r.did) + '&data=' + encodeURIComponent(cleanHex) + '&addr=' + encodeURIComponent(r.addr), { method: 'POST', cache: 'no-store' })
    .then(res => res.json())
    .then(d => {
      if (d.ok) {
        logUds('[SUCCESS] ' + d.msg, '#00e676');
        setTimeout(() => readRowAsbuilt(idx), 2200);
      } else {
        logUds('[ERR] ' + d.msg, '#ff1744');
        alert(d.msg);
      }
    })
    .catch(err => {
      logUds('[ERR] Write error: ' + err, '#ff1744');
    });
}

function addrToDid(addr) {
  const m = addr.trim().match(/^720-([0-9A-Fa-f]{2})/);
  if (!m) return 'DE00';
  const blk = parseInt(m[1], 10);
  if (blk >= 1 && blk <= 11) {
    return 'DE' + (blk - 1).toString(16).toUpperCase().padStart(2, '0');
  }
  return 'DE00';
}

function burnCustomAsbuiltLine() {
  const addr = document.getElementById('abAddr').value.trim();
  const data = document.getElementById('abData').value.trim();
  const cs = calcFordAsbuiltCs(addr, data);
  const cleanHex = data.replace(/[^0-9A-Fa-f]/g, '').toUpperCase();
  const did = addrToDid(addr);
  logUds('[UDS WRITE] Writing ' + addr + ' (DID 0x' + did + ') Data: ' + cleanHex + ' (CS: ' + cs + ')', '#ffd600');
  fetch('/api/asbuilt/write?did=' + encodeURIComponent(did) + '&data=' + encodeURIComponent(cleanHex) + '&addr=' + encodeURIComponent(addr), { method: 'POST', cache: 'no-store' })
    .then(res => res.json())
    .then(d => {
      if (d.ok) {
        logUds('[SUCCESS] ' + d.msg, '#00e676');
      } else {
        logUds('[ERR] ' + d.msg, '#ff1744');
        alert(d.msg);
      }
    })
    .catch(err => {
      logUds('[ERR] Write error: ' + err, '#ff1744');
    });
}

function readAllAsbuiltLines() {
  logUds('[ACTION] Reading all AsBuilt blocks (DE00..DE0A) from cluster over CAN...', '#00d2ff');
  let p = Promise.resolve();
  ASBUILT_ROWS.forEach((r, idx) => {
    if (r.line === 1) {
      p = p.then(() => readRowAsbuilt(idx)).then(() => new Promise(res => setTimeout(res, 150)));
    }
  });
}

function onAsbuiltInput() {
  const addrEl = document.getElementById('abAddr');
  const dataEl = document.getElementById('abData');
  const badgeEl = document.getElementById('csBadge');
  const lineEl = document.getElementById('abFullLine');
  const cs = calcFordAsbuiltCs(addrEl.value, dataEl.value);
  badgeEl.textContent = 'CS: [ ' + cs + ' ]';

  const cleanHex = dataEl.value.replace(/[^0-9A-Fa-f]/g, '').toUpperCase();
  let fullHex = cleanHex + (cs !== '--' && cs !== '..' ? cs : '');
  let groups = [];
  for (let i = 0; i < fullHex.length; i += 4) {
    groups.push(fullHex.substr(i, 4));
  }
  lineEl.textContent = addrEl.value.trim().toUpperCase() + ' ' + groups.join(' ');
}

function copyAsbuiltLine() {
  const line = document.getElementById('abFullLine').textContent;
  navigator.clipboard.writeText(line).then(() => {
    const badge = document.getElementById('csBadge');
    const old = badge.textContent;
    badge.textContent = 'COPIED!';
    badge.style.color = '#00e676';
    setTimeout(() => { badge.textContent = old; badge.style.color = ''; }, 1500);
  }).catch(() => {});
}

function logUds(msg, color) {
  const term = document.getElementById('udsTerminal');
  if (!term) return;
  const div = document.createElement('div');
  div.style.color = color || '#8b949e';
  div.textContent = msg;
  term.appendChild(div);
  term.scrollTop = term.scrollHeight;
}

function sendUdsCmd(rawHex, label) {
  logUds('[TX -> 0x720] ' + (label ? label + ': ' : '') + rawHex, '#00d2ff');
  if (rawHex.toUpperCase().indexOf('14') === 0) {
    logUds('[INFO] Clearing DTCs: ECU is actively erasing flash memory partition. Awaiting 0x54...', '#ffd600');
  }
  fetch('/api/uds?raw=' + encodeURIComponent(rawHex), { method: 'POST', cache: 'no-store' })
    .then(r => r.json())
    .then(d => {
      if (d.ok) {
        logUds('[RX <- 0x728] ' + d.rx + ' (' + d.desc + ')', '#00e676');
      } else {
        logUds('[ERR] ' + (d.msg || 'No response / timeout'), '#ff1744');
      }
    })
    .catch(err => {
      logUds('[ERR] Network/fetch error: ' + err, '#ff1744');
    });
}

function dismissAllPopups() {
  logUds('[ACTION] Dismissing cluster modal warnings (3x OK pulse train)...', '#00e5ff');
  fetch('/api/btn?key=dismiss_all', { method: 'POST', cache: 'no-store' })
    .then(r => r.json())
    .then(d => {
      if (d.msg) logUds('[HMI] ' + d.msg, '#00e676');
    })
    .catch(() => {});
}

function sendCustomUds() {
  const inp = document.getElementById('rawUdsInput');
  const val = inp.value.trim();
  if (!val) return;
  sendUdsCmd(val, 'User Request');
}

let g_clusterAsbuiltCache = {};

function readClusterConfig() {
  logUds('[ACTION] Reading cluster configuration blocks over CAN...', '#00d2ff');
  const dids = ['DE01', 'DE02', 'DE03', 'DE05', 'DE06', 'DE08'];
  let p = Promise.resolve();
  dids.forEach(did => {
    p = p.then(() => {
      return fetch('/api/asbuilt/read?did=' + did, { cache: 'no-store' })
        .then(r => r.json())
        .then(d => {
          if (d.ok && d.raw) {
            g_clusterAsbuiltCache[did] = d.raw.toUpperCase();
            logUds('[READ] DID 0x' + did + ': ' + d.raw, '#00e676');
          }
        })
        .then(() => new Promise(res => setTimeout(res, 120)));
    });
  });

  p.then(() => {
    updateConfigDropdownsFromCache();
    logUds('[SUCCESS] Plain-text options populated from live cluster!', '#00e676');
  }).catch(err => {
    logUds('[ERR] Failed reading cluster: ' + err, '#ff1744');
  });
}

function updateConfigDropdownsFromCache() {
  if (g_clusterAsbuiltCache['DE01']) {
    const raw = g_clusterAsbuiltCache['DE01'];
    const b0 = parseInt(raw.substr(0, 2), 16) || 0;
    const sst = (b0 & 0x40) ? '4' : '0';
    const el = document.getElementById('cfg_sst');
    if (el) el.value = sst;
  }
  if (g_clusterAsbuiltCache['DE03']) {
    const raw = g_clusterAsbuiltCache['DE03'];
    const b2 = parseInt(raw.substr(4, 2), 16) || 0;
    const si = (b2 & 0x02) ? '2' : '0';
    const el = document.getElementById('cfg_si');
    if (el) el.value = si;
  }
  if (g_clusterAsbuiltCache['DE08']) {
    const raw = g_clusterAsbuiltCache['DE08'];
    const b0 = parseInt(raw.substr(0, 2), 16) || 0;
    const b1 = parseInt(raw.substr(2, 2), 16) || 0;
    const flp = (b1 & 0x40) ? '40' : '00';
    const sbw = ((b0 >> 4) & 0x02) ? '2' : '0';
    const elFlp = document.getElementById('cfg_flp');
    if (elFlp) elFlp.value = flp;
    const elSbw = document.getElementById('cfg_sbw');
    if (elSbw) elSbw.value = sbw;
  }
  if (g_clusterAsbuiltCache['DE05']) {
    const raw = g_clusterAsbuiltCache['DE05'];
    const b1 = parseInt(raw.substr(2, 2), 16) || 0;
    const n = (b1 >> 4) & 0x0F;
    const vg = (n === 9) ? '9' : ((n >= 8) ? '8' : '0');
    const el = document.getElementById('cfg_vg');
    if (el) el.value = vg;
  }
  if (g_clusterAsbuiltCache['DE06']) {
    const raw = g_clusterAsbuiltCache['DE06'];
    const b1 = parseInt(raw.substr(2, 2), 16) || 0;
    const b2 = parseInt(raw.substr(4, 2), 16) || 0;
    const dsf = (b1 & 0x01) ? '1' : '0';
    const tbVal = b2 & 0x0F;
    const tb = (tbVal >= 6) ? '6' : ((tbVal >= 4) ? '4' : '0');
    const pdgf = (b2 & 0x80) ? '8' : '0';
    const tpmsN = (b2 >> 4) & 0x07;
    let tpms = '0';
    if (tpmsN === 2 || tpmsN === 3) tpms = '2';
    else if (tpmsN === 4 || tpmsN === 5) tpms = '4';
    else if (tpmsN === 6 || tpmsN === 7) tpms = '6';

    const elDsf = document.getElementById('cfg_dsf');
    if (elDsf) elDsf.value = dsf;
    const elTb = document.getElementById('cfg_tb');
    if (elTb) elTb.value = tb;
    const elPdgf = document.getElementById('cfg_pdgf');
    if (elPdgf) elPdgf.value = pdgf;
    const elTpms = document.getElementById('cfg_tpms');
    if (elTpms) elTpms.value = tpms;
  }
  if (g_clusterAsbuiltCache['DE02']) {
    const raw = g_clusterAsbuiltCache['DE02'];
    const b5 = parseInt(raw.substr(10, 2), 16) || 0;
    const tt = (b5 & 0x02) ? '2' : '0';
    const el = document.getElementById('cfg_tt');
    if (el) el.value = tt;
  }
}

function burnClusterConfig() {
  if (!confirm('Apply and burn selected plain-text configuration options to cluster EEPROM over CAN?')) return;
  logUds('[ACTION] Preparing AsBuilt patch from selected dropdowns...', '#ffd600');

  const ensureDid = (did) => {
    if (g_clusterAsbuiltCache[did] && g_clusterAsbuiltCache[did].length >= 16) {
      return Promise.resolve(g_clusterAsbuiltCache[did]);
    }
    return fetch('/api/asbuilt/read?did=' + did, { cache: 'no-store' })
      .then(r => r.json())
      .then(d => {
        g_clusterAsbuiltCache[did] = (d.ok && d.raw) ? d.raw.toUpperCase() : '0000000000000000';
        return g_clusterAsbuiltCache[did];
      });
  };

  const didsToBurn = {};

  Promise.all(['DE01', 'DE02', 'DE03', 'DE05', 'DE06', 'DE08'].map(ensureDid))
    .then(() => {
      // 1. DE01: SST
      let d1 = g_clusterAsbuiltCache['DE01'];
      let b0 = parseInt(d1.substr(0, 2), 16) || 0;
      if (document.getElementById('cfg_sst').value === '4') b0 |= 0x40;
      else b0 &= ~0x40;
      let d1_arr = d1.split('');
      d1_arr[0] = ((b0 >> 4) & 0x0F).toString(16).toUpperCase();
      d1_arr[1] = (b0 & 0x0F).toString(16).toUpperCase();
      didsToBurn['DE01'] = d1_arr.join('');

      // 2. DE03: SI
      let d3 = g_clusterAsbuiltCache['DE03'];
      let b2_d3 = parseInt(d3.substr(4, 2), 16) || 0;
      if (document.getElementById('cfg_si').value === '2') b2_d3 |= 0x02;
      else b2_d3 &= ~0x02;
      let d3_arr = d3.split('');
      d3_arr[4] = ((b2_d3 >> 4) & 0x0F).toString(16).toUpperCase();
      d3_arr[5] = (b2_d3 & 0x0F).toString(16).toUpperCase();
      didsToBurn['DE03'] = d3_arr.join('');

      // 3. DE08: FLP & SBW
      let d8 = g_clusterAsbuiltCache['DE08'];
      let b0_d8 = parseInt(d8.substr(0, 2), 16) || 0;
      let b1_d8 = parseInt(d8.substr(2, 2), 16) || 0;
      if (document.getElementById('cfg_sbw').value === '2') b0_d8 = (b0_d8 & 0x0F) | 0x20;
      else b0_d8 = (b0_d8 & 0x0F);
      if (document.getElementById('cfg_flp').value === '40') b1_d8 |= 0x40;
      else b1_d8 &= ~0x40;
      let d8_arr = d8.split('');
      d8_arr[0] = ((b0_d8 >> 4) & 0x0F).toString(16).toUpperCase();
      d8_arr[1] = (b0_d8 & 0x0F).toString(16).toUpperCase();
      d8_arr[2] = ((b1_d8 >> 4) & 0x0F).toString(16).toUpperCase();
      d8_arr[3] = (b1_d8 & 0x0F).toString(16).toUpperCase();
      didsToBurn['DE08'] = d8_arr.join('');

      // 4. DE05: VG
      let d5 = g_clusterAsbuiltCache['DE05'];
      let b1_d5 = parseInt(d5.substr(2, 2), 16) || 0;
      let vgVal = parseInt(document.getElementById('cfg_vg').value, 10);
      b1_d5 = (b1_d5 & 0x0F) | ((vgVal & 0x0F) << 4);
      let d5_arr = d5.split('');
      d5_arr[2] = ((b1_d5 >> 4) & 0x0F).toString(16).toUpperCase();
      d5_arr[3] = (b1_d5 & 0x0F).toString(16).toUpperCase();
      didsToBurn['DE05'] = d5_arr.join('');

      // 5. DE06: TB, DGI, PDGF, TPMS, DSF
      let d6 = g_clusterAsbuiltCache['DE06'];
      let b1_d6 = parseInt(d6.substr(2, 2), 16) || 0;
      let b2_d6 = parseInt(d6.substr(4, 2), 16) || 0;
      if (document.getElementById('cfg_dsf').value === '1') b1_d6 |= 0x01;
      else b1_d6 &= ~0x01;
      let tbVal = parseInt(document.getElementById('cfg_tb').value, 10);
      let pdgfVal = parseInt(document.getElementById('cfg_pdgf').value, 10);
      let tpmsVal = parseInt(document.getElementById('cfg_tpms').value, 10);
      let highNib = (pdgfVal ? 0x08 : 0x00) | (tpmsVal & 0x07);
      b2_d6 = (highNib << 4) | (tbVal & 0x0F);
      let d6_arr = d6.split('');
      d6_arr[2] = ((b1_d6 >> 4) & 0x0F).toString(16).toUpperCase();
      d6_arr[3] = (b1_d6 & 0x0F).toString(16).toUpperCase();
      d6_arr[4] = ((b2_d6 >> 4) & 0x0F).toString(16).toUpperCase();
      d6_arr[5] = (b2_d6 & 0x0F).toString(16).toUpperCase();
      didsToBurn['DE06'] = d6_arr.join('');

      // 6. DE02: TT
      let d2 = g_clusterAsbuiltCache['DE02'];
      let b5_d2 = parseInt(d2.substr(10, 2), 16) || 0;
      if (document.getElementById('cfg_tt').value === '2') b5_d2 |= 0x02;
      else b5_d2 &= ~0x02;
      let d2_arr = d2.split('');
      d2_arr[10] = ((b5_d2 >> 4) & 0x0F).toString(16).toUpperCase();
      d2_arr[11] = (b5_d2 & 0x0F).toString(16).toUpperCase();
      didsToBurn['DE02'] = d2_arr.join('');

      let writeChain = Promise.resolve();
      Object.keys(didsToBurn).forEach(did => {
        writeChain = writeChain.then(() => {
          logUds('[BURN] Writing DID 0x' + did + ': ' + didsToBurn[did] + '...', '#ffd600');
          return fetch('/api/asbuilt/write?did=' + did + '&data=' + encodeURIComponent(didsToBurn[did]), { method: 'POST', cache: 'no-store' })
            .then(r => r.json())
            .then(res => {
              if (res.ok) {
                logUds('[SUCCESS] Burned DID 0x' + did, '#00e676');
                g_clusterAsbuiltCache[did] = didsToBurn[did];
              } else {
                logUds('[FAIL] DID 0x' + did + ': ' + res.msg, '#ff1744');
              }
            })
            .then(() => new Promise(res => setTimeout(res, 350)));
        });
      });

      return writeChain.then(() => {
        logUds('[SUCCESS] All options written! Clearing DTCs & rebooting cluster...', '#00e676');
        alert('AsBuilt options successfully written to cluster EEPROM! Rebooting cluster now...');
        sendUdsCmd('1101', 'ECUReset');
        setTimeout(readClusterConfig, 3000);
      });
    })
    .catch(err => {
      logUds('[ERR] Burn error: ' + err, '#ff1744');
    });
}

renderAsbuiltTable();
onAsbuiltInput();
setTimeout(readClusterConfig, 800);

setInterval(pollStatus, 300);
pollStatus();
</script>
</body>
</html>
)rawliteral";
