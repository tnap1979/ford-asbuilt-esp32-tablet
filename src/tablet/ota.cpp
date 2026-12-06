#include "ota.h"
#include "../app/app.h"
#include "../app/fab_log.h"
#include "sdcard.h"
#include "hal.h"
#include "links.h"
#if defined(BOARD_TEMBED)
#include "../embed/tpms_radio.h"
#include "../embed/embed.h"
#endif
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Update.h>
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "fw_image.h"
#include <memory>
#include <string.h>

static FwImageFilter s_filter;   // accepts app / update_0xe000 / full_0x0 images

// ---- WiFi setup hotspot --------------------------------------------------------------------
// For devices without a keyboard (the T-Embed) - or any time no network is set: the device
// opens its own network "FAB-Pocket-XXXX"; joining it pops up a page (captive portal) that
// lists nearby networks and takes the password. Saving switches to the home network.
static bool s_ap = false;
static DNSServer* s_dns = nullptr;
static char s_apSsid[24] = "";
static const char* kApPass = "fordasbuilt";
static const char SETUP_PAGE_HEAD[] PROGMEM = R"HTML(<!DOCTYPE html><html><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1"><title>WiFi setup</title><style>
body{font:16px system-ui;background:#111;color:#eee;margin:0;padding:18px}h1{font-size:18px;color:#d4af37;letter-spacing:2px}
label{display:block;margin:14px 0 6px;color:#aaa}select,input{width:100%;box-sizing:border-box;font:17px system-ui;padding:12px;
border-radius:10px;border:1px solid #444;background:#1c1c20;color:#eee}button{margin-top:18px;width:100%;padding:14px;border:0;
border-radius:24px;background:#d4af37;color:#111;font:bold 17px system-ui}small{color:#888}</style></head><body>
<h1>FORD AS-BUILT &middot; WIFI SETUP</h1><form method=post action=/setup/save><label>Network</label><select name=s
onchange="document.getElementById('m').value=this.value">)HTML";
static const char SETUP_PAGE_TAIL[] PROGMEM = R"HTML(</select><label>...or type the name</label><input id=m name=m
placeholder="network name (2.4 GHz)"><label>Password</label><input name=p type=password autocomplete=off>
<button>Save &amp; connect</button></form><p><small>The device leaves this hotspot and joins your network.
Its screen then shows its new address.</small></p></body></html>)HTML";

static volatile int s_lastReason = 0;      // last STA disconnect reason (esp_wifi wifi_err_reason_t)
static bool s_everJoined = false;
static bool s_evtHooked = false;
static const char* reason_text(int r) {
  switch (r) {
    case 0: return "";
    case 201: return "Network not found - it must be 2.4 GHz and in range";
    case 15: case 204: case 2: case 202: return "Wrong password (the network rejected it)";
    case 203: return "The router refused the connection";
    case 200: case 205: return "Lost the signal - move closer to the router";
    default: return "Could not join (router said no)";
  }
}
static void hook_events() {
  if (s_evtHooked) return;
  s_evtHooked = true;
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t info) {
    s_lastReason = info.wifi_sta_disconnected.reason;
  }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t) { s_lastReason = 0; s_everJoined = true; }, ARDUINO_EVENT_WIFI_STA_GOT_IP);
}
const char* ota_last_wifi_error() { return reason_text(s_lastReason); }

bool ota_setup_ap_active() { return s_ap; }
const char* ota_setup_ap_ssid() { return s_apSsid; }
const char* ota_setup_ap_pass() { return kApPass; }
extern char* g_crashText;        // main.cpp: previous run's crash trail, or nullptr

// Only these SD folders are readable / writable over the web.
static bool web_path_ok(const String& p, bool write) {
  if (p.indexOf("..") >= 0 || p.length() > 90) return false;
  if (write) return p.startsWith("/factory/");
  return p.startsWith("/reports/") || p.startsWith("/logs/") || p.startsWith("/dtc/") || p.startsWith("/asbuilt/") ||
         p.startsWith("/factory/");
}

static const char UI_PAGE[] PROGMEM = R"HTML(<!DOCTYPE html><html><head><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1">)HTML" "<title>FAB " DEV_NAME_CAP "</title>" R"HTML(<style>
body{font:15px system-ui;background:#111;color:#eee;margin:0;padding:14px}h1{font-size:16px;letter-spacing:2px;color:#d4af37;margin:4px 0 12px}
.c{background:#1c1c1c;border:1px solid #333;border-radius:12px;padding:12px;margin-bottom:12px}.t{color:#d4af37;font-size:12px;letter-spacing:1px;margin-bottom:6px}
table{width:100%;border-collapse:collapse;font-size:13px}td{padding:4px 6px;border-bottom:1px solid #2a2a2a;vertical-align:top}
.d{color:#999}.r{color:#ff6b6b}.g{color:#4ade80}a{color:#d4af37}button.b{background:#2a2a30;color:#eee;border:1px solid #444;border-radius:8px;padding:6px 10px;margin:2px;font-size:12px;cursor:pointer}</style></head><body><h1>FAB AS-BUILT )HTML" DEV_NAME_CAP R"HTML(</h1>
<div class=c><div class=t>VEHICLE</div><div id=veh>...</div></div>
<div class=c><div class=t>LINK &amp; POWER</div><div id=link>...</div></div>
<div class=c id=tpms_box style=display:none><div class=t>TPMS RADIO (CC1101)</div><div id=tpms>...</div></div>
<div class=c><div class=t>FAULT CODES (last scan)</div><div id=dtc>...</div></div>
<div class=c><div class=t>MODULES</div><table id=mods></table></div>
<div class=c><div class=t>REPORTS</div><div id=reps>...</div></div>
<div class=c><div class=t>MORE</div><a href=/log>Diagnostic log</a> &middot; <a href=/crash>Last crash</a> &middot; <a href=/sd>SD files</a> &middot; <a href=/fw>Firmware</a></div>
<script>
async function go(){try{const s=await (await fetch('/api/state')).json();
document.getElementById('veh').innerHTML=(s.vehicle||'Unknown')+'<br><span class=d>VIN '+(s.vin||'-')+'</span>'+(s.odo>0?'<br>Odometer '+s.odo+' km':'');
document.getElementById('link').innerHTML=s.link+(s.volts?' &middot; <b class='+(s.volts<11.8?'r':'g')+'>'+s.volts.toFixed(1)+' V</b>':'')+
 )HTML" "'<br><span class=d>" DEV_NAME " build '" R"HTML(+s.build+(s.dongle?' &middot; dongle v'+s.dongle:'')+(s.shop?' &middot; SHOP MODE':'')+'</span>';
let d='';for(const m of s.dtc){for(const c of m.codes)d+='<div><b>'+m.tag+'</b> '+c.code+' <span class=d>'+c.desc+'</span></div>'}
document.getElementById('dtc').innerHTML=s.dtcScanned?(d||'<span class=g>No fault codes</span>'):'<span class=d>Not scanned yet</span>';
let t='';for(const m of s.modules)if(m.present)t+='<tr><td><b>'+m.tag+'</b><br><span class=d>'+m.addr+'</span></td><td>'+m.name+'<br><span class=d>'+m.sw+' '+m.hw+'</span></td></tr>';
document.getElementById('mods').innerHTML=t||'<tr><td class=d>Not scanned yet</td></tr>';
const r=await (await fetch('/api/reports')).text();let h='';for(const f of r.split('
'))if(f)h+='<div><a href="/report?f='+f+'">'+f.split('/').pop()+'</a></div>';
document.getElementById('reps').innerHTML=h||'<span class=d>None yet</span>';}catch(e){}
try{const tr=await fetch('/api/tpms');if(tr.ok){const tp=await tr.json();document.getElementById('tpms_box').style.display='block';
let th='<div style="margin-bottom:8px">'+(tp.hw?'<span class=g>CC1101 OK (v0x'+tp.ver+')</span>':'<span class=r>CC1101 missing</span>')+
' &middot; <b>'+tp.mode+'</b> &middot; '+(tp.scanning?'<span class=g>SCANNING ('+tp.rssi+' dBm)</span>':'<span class=d>Paused</span>')+
' &middot; Set: <b>'+tp.set+'</b></div><div style="display:grid;grid-template-columns:1fr 1fr;gap:6px;margin-bottom:8px">';
const order=[0,1,3,2];for(const ci of order){const c=tp.corners[ci];const bad=c.valid&&(c.psi<26||c.psi>48||c.lowBat);
th+='<div style="background:#141418;border:1px solid '+(bad?'#ff6b6b':'#333')+';border-radius:8px;padding:6px 8px"><div class=d style="font-size:11px"><b>'+c.pos+'</b> &middot; '+(c.id||'unassigned')+'</div>'+
'<div style="font-size:18px;font-weight:bold;color:'+(c.valid?(bad?'#ff6b6b':'#4ade80'):'#777')+'">'+(c.valid?c.psi.toFixed(1)+' psi':'--.-')+'</div>'+
'<div class=d style="font-size:11px">'+(c.valid?c.tempC.toFixed(0)+'&deg;C &middot; '+c.rssi+' dBm &middot; '+c.age+'s':'waiting')+'</div></div>';}
th+='</div><div><button class=b onclick="tcmd(\'scan='+(tp.scanning?0:1)+'\')">'+(tp.scanning?'Pause Scan':'Start Scan')+'</button>'+
'<button class=b onclick="tcmd(\'mode='+((tp.modeId+1)%4)+'\')">Mode</button>'+
'<button class=b onclick="tcmd(\'set='+(tp.setId^1)+'\')">Summer/Winter</button></div>';
if(tp.heard.length){th+='<div class=d style="margin-top:6px;font-size:12px">Heard ('+tp.heard.length+'): ';
for(const x of tp.heard)th+='<span style="margin-right:8px"><code>'+x.id+'</code> '+x.psi.toFixed(1)+'psi ('+x.proto+')</span>';th+='</div>';}
document.getElementById('tpms').innerHTML=th;}}catch(e){}}
async function tcmd(q){await fetch('/api/tpms?'+q);go();}
go();setInterval(go,3000);</script></body></html>)HTML";

static void json_esc(String& o, const char* s) {
  for (; s && *s; s++) {
    if (*s == '"' || *s == '\\') { o += '\\'; o += *s; }
    else if ((uint8_t)*s < 0x20) o += ' ';
    else o += *s;
  }
}

static WebServer* s_srv = nullptr;
static bool s_connecting = false;
static bool s_serverUp = false;
static uint32_t s_nextTry = 0;
static char s_ip[20] = "";
static volatile bool s_done = false, s_ok = false;
static volatile bool s_flashing = false;
static int s_tries = 0;              // failed association attempts since ota_begin_wifi

bool ota_flashing() { return s_flashing; }

static const char OTA_PAGE[] PROGMEM =
    "<!DOCTYPE html><html><head><meta charset=utf-8><meta name=viewport content='width=device-width,initial-scale=1'>"
    "<title>" DEV_NAME_CAP " Update</title><style>body{font:16px system-ui;background:#111;color:#eee;margin:0;padding:24px;text-align:center}"
    "h1{font-size:18px;letter-spacing:2px;color:#d4af37}input[type=file]{margin:16px 0}"
    "button{font:16px system-ui;border:0;border-radius:22px;padding:12px 22px;background:#d4af37;color:#111}"
    "#p{height:10px;background:#333;border-radius:5px;margin-top:16px;overflow:hidden}#b{height:100%;width:0;background:#d4af37}"
    "small{color:#999}</style></head><body><h1>FORD AS-BUILT " DEV_NAME_CAP "</h1><p>Select a " DEV_NAME " .bin (app, update_0xe000 or full) and upload.<br><small>Or update straight from GitHub: <a href=/fw?update=self style=color:#d4af37>/fw?update=self</a></small></p>"
    "<input type=file id=f accept='.bin'><br><button onclick=up()>Upload &amp; flash</button>"
    "<div id=p><div id=b></div></div><p id=s><small>Do not close until it reboots.</small></p>"
    "<script>function up(){var f=document.getElementById('f').files[0];if(!f)return alert('pick a .bin');"
    "var fd=new FormData();fd.append('u',f);var x=new XMLHttpRequest();x.open('POST','/do');"
    "x.upload.onprogress=function(e){document.getElementById('b').style.width=Math.round(e.loaded/e.total*100)+'%'};"
    "x.onload=function(){document.getElementById('s').textContent=x.responseText};x.send(fd)}</script></body></html>";

static uint32_t s_flashStart = 0;  // millis() when the current upload began

static void on_upload() {
  HTTPUpload& up = s_srv->upload();
  if (up.status == UPLOAD_FILE_START) {
    // Stop the panel's PSRAM DMA first so the flash writes below aren't starved by it
    // (shared S3 memory bus). Without this the upload stalls after ~96 KB.
    s_flashing = true;
    s_flashStart = millis();
    display_stop();
    s_filter.reset();
    s_ok = Update.begin(UPDATE_SIZE_UNKNOWN);
  } else if (up.status == UPLOAD_FILE_WRITE) {
    // Any of our tablet images works: the filter writes only the app part.
    if (s_filter.state() != FwImageFilter::Failed)
      s_filter.feed(up.buf, up.currentSize, [](const uint8_t* d, size_t n) {
        return Update.write(const_cast<uint8_t*>(d), n) == n;
      });
    s_flashStart = millis();  // keep the watchdog alive while bytes are still arriving
  } else if (up.status == UPLOAD_FILE_END) {
    s_ok = s_ok && s_filter.ok() && Update.end(true);
    if (!s_ok) Update.abort();
    s_done = true;
  }
}

static void start_server() {
  if (s_srv) return;
  s_srv = new WebServer(80);
  s_srv->on("/", [] { s_srv->send_P(200, "text/html", OTA_PAGE); });
  s_srv->on("/stat", [] {
    extern uint32_t g_dbgCrumb, g_lastCrumb, g_lastReset;
    char b[300];
    snprintf(b, sizeof(b), "fw=%d built=\"%s %s\" reset=%u lastcrumb=%u live=%u int_free=%u int_min=%u int_largest=%u psram=%u",
             (int)FW_BUILD, __DATE__, __TIME__,
             (unsigned)g_lastReset, (unsigned)g_lastCrumb, (unsigned)g_dbgCrumb,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    s_srv->send(200, "text/plain", b);
  });
  s_srv->on("/log", [] {
    // Dump the diagnostic ring buffer as plain text. Buffer lives in PSRAM so a
    // large dump never pressures internal RAM.
    const size_t cap = 48 * 1024;
    char* buf = (char*)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
    if (!buf) { s_srv->send(500, "text/plain", "log: out of memory"); return; }
    char hdr[160];
    snprintf(hdr, sizeof(hdr), "# fab " DEV_NAME " log  fw=%d  lines=%u/%u\n",
             (int)FW_BUILD, (unsigned)fab_log_held(), (unsigned)fab_log_total());
    size_t hn = strlen(hdr);
    memcpy(buf, hdr, hn);
    fab_log_dump(buf + hn, cap - hn);
    s_srv->send(200, "text/plain", buf);
    free(buf);
  });
  // Firmware updates from GitHub: GET /fw (status), /fw?check=1, /fw?update=tablet|dongle
  s_srv->on("/fw", [] {
    if (s_srv->hasArg("check")) app_fw_check();
    if (s_srv->hasArg("update")) {
      if (s_srv->arg("update") == "tablet" || s_srv->arg("update") == "portable" || s_srv->arg("update") == "self") app_fw_update_tablet();   // re-checks the manifest itself
      else if (s_srv->arg("update") == "dongle") app_fw_update_dongle();
    }
    char b[480];
    snprintf(b, sizeof(b),
             DEV_NAME "_build=%d\nlatest_" DEV_NAME "_build=%d\ndongle_fw=%s\nlatest_dongle=%s\nchecked=%d\n"
             "busy=%d\nprogress=%d\nstatus=%s\nmessage=%s\n",
             (int)FW_BUILD, g_app.fw.tabletBuild, plat_dongle_fw(), g_app.fw.dongleVersion, g_app.fwChecked ? 1 : 0,
             g_app.busy ? 1 : 0, g_app.busyPct, g_app.busy ? g_app.busyText : "", g_app.fwMsg);
    s_srv->send(200, "text/plain", b);
  });
  s_srv->on("/ui", [] { s_srv->send_P(200, "text/html", UI_PAGE); });
  s_srv->on("/setup", [] {
    int n = WiFi.scanNetworks(false, false);
    String page = FPSTR(SETUP_PAGE_HEAD);
    page.replace("<form", String(g_app.set.wifiSsid[0] ? String("<p style='color:#d4af37'>") +
                 (WiFi.status() == WL_CONNECTED ? "Connected to " : "Trying ") + g_app.set.wifiSsid +
                 (s_lastReason ? String(": ") + reason_text(s_lastReason) : String("")) + "</p>" : String("")) + "<form");
    page += "<option value=''>-- pick --</option>";
    for (int i = 0; i < n && i < 30; i++) {
      String ss = WiFi.SSID(i);
      if (!ss.length()) continue;
      ss.replace("\"", "&quot;");
      ss.replace("<", "&lt;");
      page += "<option value=\"" + ss + "\">" + ss + "  (" + String(WiFi.RSSI(i)) + " dBm)</option>";
    }
    WiFi.scanDelete();
    page += FPSTR(SETUP_PAGE_TAIL);
    s_srv->send(200, "text/html", page);
  });
  s_srv->on("/setup/save", HTTP_POST, [] {
    String ss = s_srv->arg("m");
    if (!ss.length()) ss = s_srv->arg("s");
    String pw = s_srv->arg("p");
    if (!ss.length() || ss.length() > 32 || pw.length() > 64) {
      s_srv->send(400, "text/html", "<meta name=viewport content='width=device-width'><p>Pick or type a network name.</p><a href=/setup>Back</a>");
      return;
    }
    snprintf(g_app.set.wifiSsid, sizeof(g_app.set.wifiSsid), "%s", ss.c_str());
    snprintf(g_app.set.wifiPass, sizeof(g_app.set.wifiPass), "%s", pw.c_str());
    s_srv->send(200, "text/html", "<meta name=viewport content='width=device-width,initial-scale=1'><body style='font:17px system-ui;"
                "background:#111;color:#eee;padding:20px'><h2 style='color:#d4af37'>Saved</h2><p>Joining <b>" + ss +
                "</b> now. This hotspot closes; reconnect your phone to your home WiFi. The device shows its new address on screen.</p>");
    LOGI("WIFI", "setup portal: network set to \"%s\"", ss.c_str());
    g_app.pendingWifiApply = true;   // main loop saves + joins (after this reply has gone out)
  });
  s_srv->on("/api/state", [] {
    String o;
    o.reserve(6000);
    char b[200];
    snprintf(b, sizeof(b), "{\"build\":%d,\"shop\":%s,\"vin\":\"%s\",\"vehicle\":\"", (int)FW_BUILD,
             g_app.shopMode ? "true" : "false", g_app.vin);
    o += b;
    snprintf(b, sizeof(b), "%d %s %s %s", g_app.veh.year, g_app.veh.make, g_app.veh.model, g_app.veh.trim);
    json_esc(o, b);
    const char* lk = g_app.linkStatus == LinkStatus::Connected
                         ? (g_app.linkKind == LinkKind::BleDongle ? "Connected - Bluetooth dongle"
                            : g_app.linkKind == LinkKind::DirectCan ? "Connected - direct CAN" : "Connected")
                         : "Not connected";
    float v = g_app.dstatKnown ? (g_app.dstatSupplyValid ? g_app.dstatSupplyV : (g_app.dstatBattValid ? g_app.dstatBattV : 0)) : 0;
    snprintf(b, sizeof(b), "\",\"link\":\"%s\",\"volts\":%.2f,\"odo\":%ld,\"dongle\":\"%s\",\"dtcScanned\":%s,\"modules\":[",
             lk, v, g_app.odoKm, plat_dongle_fw(), g_app.dtcScanned ? "true" : "false");
    o += b;
    for (int i = 0; i < g_app.moduleCount; i++) {
      const ModuleEntry& m = g_app.modules[i];
      snprintf(b, sizeof(b), "%s{\"addr\":\"%03X\",\"tag\":\"%s\",\"present\":%s,\"name\":\"", i ? "," : "", m.addr, m.tag,
               m.present ? "true" : "false");
      o += b; json_esc(o, m.name); o += "\",\"sw\":\""; json_esc(o, m.part); o += "\",\"hw\":\""; json_esc(o, m.hw); o += "\"}";
    }
    o += "],\"dtc\":[";
    for (int i = 0; i < g_app.dtcModCount; i++) {
      const ModuleDtcs& md = g_app.dtc[i];
      snprintf(b, sizeof(b), "%s{\"tag\":\"%s\",\"codes\":[", i ? "," : "", md.tag);
      o += b;
      for (int k = 0; k < md.count; k++) {
        char cs[16];
        dtc_format(md.codes[k], cs, sizeof(cs));
        snprintf(b, sizeof(b), "%s{\"code\":\"%s\",\"desc\":\"", k ? "," : "", cs);
        o += b; json_esc(o, dtc_describe(md.codes[k])); o += "\"}";
      }
      o += "]}";
    }
    o += "]}";
    s_srv->send(200, "application/json", o);
  });
#if defined(BOARD_TEMBED)
  s_srv->on("/api/tpms", [] {
    if (s_srv->hasArg("scan")) tpms_radio_set_scanning(s_srv->arg("scan").toInt() != 0);
    if (s_srv->hasArg("mode")) tpms_radio_set_mode((TpmsRfMode)(s_srv->arg("mode").toInt() & 3));
    if (s_srv->hasArg("set")) tpms_set_active_set((uint8_t)(s_srv->arg("set").toInt() & 1));
    if (s_srv->hasArg("demo")) tpms_inject_demo_tires();
    if (s_srv->hasArg("clear")) tpms_clear_heard();
    const TpmsRadioStatus& st = tpms_radio_status();
    const uint32_t now = millis();
    String o;
    o.reserve(1536);
    char b[192];
    snprintf(b, sizeof(b),
             "{\"hw\":%s,\"ver\":\"%02X\",\"scanning\":%s,\"modeId\":%d,\"mode\":\"%s\","
             "\"freqKhz\":%lu,\"rssi\":%d,\"peakRssi\":%d,\"validPkts\":%lu,"
             "\"setId\":%d,\"set\":\"%s\",\"learnStep\":%d,\"corners\":[",
             st.hwPresent ? "true" : "false", st.version, st.scanning ? "true" : "false",
             (int)st.mode, tpms_mode_name(st.mode), (unsigned long)st.activeFreqKhz,
             st.liveRssiDbm, st.peakRssiDbm, (unsigned long)st.validPackets,
             (int)st.activeSet, tpms_set_name(st.activeSet), (int)st.learnStep);
    o += b;
    for (int c = 0; c < TPMS_CORNERS; c++) {
      const TpmsSensorEntry* e = tpms_corner_sensor(c);
      uint32_t sid = st.slotIds[st.activeSet][c];
      if (e) {
        snprintf(b, sizeof(b),
                 "%s{\"pos\":\"%s\",\"valid\":true,\"id\":\"%0*lX\",\"psi\":%.2f,\"kpa\":%.1f,"
                 "\"tempC\":%.1f,\"rssi\":%d,\"age\":%lu,\"lowBat\":%s,\"proto\":\"%s\"}",
                 c ? "," : "", tpms_corner_short(c), (int)e->idHexDigits, (unsigned long)e->id,
                 e->psi, e->kpa, e->tempC, e->rssiDbm, (unsigned long)((now - e->lastMs) / 1000),
                 e->batteryLow ? "true" : "false", tpms_proto_name(e->proto));
      } else {
        char idStr[12] = "";
        if (sid) snprintf(idStr, sizeof(idStr), "%08lX", (unsigned long)sid);
        snprintf(b, sizeof(b), "%s{\"pos\":\"%s\",\"valid\":false,\"id\":\"%s\"}",
                 c ? "," : "", tpms_corner_short(c), idStr);
      }
      o += b;
    }
    o += "],\"heard\":[";
    int hc = tpms_heard_count();
    for (int i = 0; i < hc; i++) {
      const TpmsSensorEntry* e = tpms_heard_get(i);
      if (!e) continue;
      snprintf(b, sizeof(b),
               "%s{\"id\":\"%0*lX\",\"psi\":%.2f,\"tempC\":%.1f,\"rssi\":%d,\"age\":%lu,\"proto\":\"%s\"}",
               i ? "," : "", (int)e->idHexDigits, (unsigned long)e->id, e->psi, e->tempC,
               e->rssiDbm, (unsigned long)((now - e->lastMs) / 1000), tpms_proto_name(e->proto));
      o += b;
    }
    o += "]}";
    s_srv->send(200, "application/json", o);
  });
  // Diagnostic: raw pulse train of the last strong unrecognized burst, for off-device
  // protocol reverse-engineering. CSV: "# n=.. rssi=.. half=.. fsk=.." then one signed
  // int per pulse (+microseconds = HIGH level, -microseconds = LOW level).
  s_srv->on("/api/tpms_raw", [] {
    static uint16_t pr[512];
    int rssi = 0; uint16_t half = 0; bool fsk = false;
    int n = tpms_copy_raw_burst(pr, 512, &rssi, &half, &fsk);
    String o; o.reserve((unsigned)(n * 6 + 64));
    char hdr[80];
    snprintf(hdr, sizeof(hdr), "# n=%d rssi=%d half=%u fsk=%d\n", n, rssi, (unsigned)half, fsk ? 1 : 0);
    o += hdr;
    for (int i = 0; i < n; i++) {
      int w = (int)tpms_pulse_us(pr[i]);
      if (!tpms_pulse_high(pr[i])) w = -w;
      char c[10]; snprintf(c, sizeof(c), "%d%s", w, i + 1 < n ? "," : "\n");
      o += c;
    }
    s_srv->send(200, "text/plain", o);
  });
  // RF sniffer: ?on=1/0 toggles auto-logging unknown bursts to SD; ?clear=1 wipes the
  // log; no args returns /tpms/sniff.csv so unknown sensors can be reverse-engineered.
  s_srv->on("/api/tpms_sniff", [] {
    if (s_srv->hasArg("on")) tpms_sniffer_enable(s_srv->arg("on").toInt() != 0);
    if (s_srv->hasArg("clear")) tpms_sniffer_clear();
    char* data = sd_read("/tpms/sniff.csv");
    String o;
    char hdr[64];
    snprintf(hdr, sizeof(hdr), "# sniffer %s, %lu saved\n", tpms_sniffer_on() ? "ON" : "OFF",
             (unsigned long)tpms_sniffer_count());
    o += hdr;
    if (data) { o += data; free(data); }
    s_srv->send(200, "text/plain", o);
  });
  // Battery / power debug: live gauge + charger readings, incl. raw gauge SoC
  // vs. the voltage-curve estimate, so a stuck fuel gauge is easy to spot.
  s_srv->on("/api/power", [] {
    const BattInfo& b = power_info();
    char o[400];
    snprintf(o, sizeof(o),
             "{\"gauge\":%s,\"charger\":%s,\"pct\":%d,\"estimated\":%s,\"gaugeSoc\":%d,"
             "\"mv\":%d,\"ma\":%d,\"designMah\":%d,\"fullMah\":%d,\"tempC\":%.1f,"
             "\"usb\":%s,\"charging\":%s,\"full\":%s}",
             b.gauge ? "true" : "false", b.charger ? "true" : "false", b.pct,
             b.estimated ? "true" : "false", b.gaugeSoc, b.mv, b.ma, b.designMah,
             b.fullMah, b.tempC, b.usb ? "true" : "false", b.charging ? "true" : "false",
             b.full ? "true" : "false");
    s_srv->send(200, "application/json", o);
  });
#endif
  s_srv->on("/api/reports", [] {
    std::unique_ptr<char[]> buf(new char[6144]);
    String o;
    const char* dirs[] = {"/reports", "/logs"};
    for (const char* d : dirs)
      if (sd_list(d, ".txt", buf.get(), 6144) > 0) {
        for (char* l = strtok(buf.get(), "\n"); l; l = strtok(nullptr, "\n"))
          if (!strcmp(d, "/reports") || strstr(l, "crash_")) { o += l; o += "\n"; }
      }
    s_srv->send(200, "text/plain", o);
  });
  s_srv->on("/report", [] {
    String p = s_srv->arg("f");
    if (!web_path_ok(p, false)) { s_srv->send(403, "text/plain", "not allowed"); return; }
    char* data = sd_read(p.c_str());
    if (!data) { s_srv->send(404, "text/plain", "not found"); return; }
    s_srv->send(200, "text/plain; charset=utf-8", data);
    free(data);
  });
  s_srv->on("/crash", [] {
    s_srv->send(200, "text/plain", g_crashText ? g_crashText : "No crash recorded since the last clean start.\n");
  });
  // Upload a file to SD (factory .ab): POST multipart to /sdput?path=/factory/<VIN>.ab
  s_srv->on("/sdput", HTTP_POST, [] { s_srv->send(200, "text/plain", "saved"); }, [] {
    HTTPUpload& up = s_srv->upload();
    static bool ok = false;
    String p = s_srv->arg("path");
    if (up.status == UPLOAD_FILE_START) ok = web_path_ok(p, true) && sd_write(p.c_str(), "", 0);
    else if (up.status == UPLOAD_FILE_WRITE && ok) ok = sd_append(p.c_str(), (const char*)up.buf, up.currentSize);
  });
  s_srv->on("/log/clear", [] { fab_log_clear(); s_srv->send(200, "text/plain", "log cleared"); });
  // Browse/read SD files (as-built backups in /asbuilt, saved logs in /logs). GET /sd lists;
  // GET /sd?path=/asbuilt/NAME.abt returns one file.
  s_srv->on("/sd", [] {
    if (!sd_present()) { s_srv->send(200, "text/plain", "no SD card mounted"); return; }
    if (s_srv->hasArg("path")) {
      String path = s_srv->arg("path");
      char* data = sd_read(path.c_str());
      if (!data) { s_srv->send(404, "text/plain", "not found"); return; }
      s_srv->send(200, "text/plain", data);
      free(data);
      return;
    }
    char out[6144];
    int w = snprintf(out, sizeof(out), "# SD files (GET /sd?path=... to read one)\n[/asbuilt]\n");
    int n = sd_list("/asbuilt", ".abt", out + w, sizeof(out) - w);
    if (n <= 0) w += snprintf(out + w, sizeof(out) - w, "(none)\n"); else w += strlen(out + w);
    w += snprintf(out + w, sizeof(out) - w, "[/logs]\n");
    if (sd_list("/logs", ".txt", out + w, sizeof(out) - w) <= 0) snprintf(out + w, sizeof(out) - w, "(none)\n");
    s_srv->send(200, "text/plain", out);
  });
  s_srv->on("/do", HTTP_POST,
            [] { s_srv->send(200, "text/plain", s_ok ? "Update OK - " DEV_NAME " is rebooting" : "Update FAILED"); },
            on_upload);
  s_srv->onNotFound([] {
    if (s_ap) {   // captive portal: every phone "is there internet?" probe lands on the setup page
      s_srv->sendHeader("Location", "http://192.168.4.1/setup", true);
      s_srv->send(302, "text/plain", "");
      return;
    }
    s_srv->send_P(200, "text/html", OTA_PAGE);
  });
  s_srv->begin();
  s_serverUp = true;
}

static void setup_ap_stop() {
  if (!s_ap) return;
  if (s_dns) { s_dns->stop(); delete s_dns; s_dns = nullptr; }
  WiFi.softAPdisconnect(true);
  s_ap = false;
  LOGI("WIFI", "setup hotspot closed");
}

void ota_setup_ap_start() {
  if (s_ap) return;
  uint8_t mac[6];
  WiFi.macAddress(mac);
  snprintf(s_apSsid, sizeof(s_apSsid), "FAB-Pocket-%02X%02X", mac[4], mac[5]);
  hook_events();
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(s_apSsid, kApPass);
  delay(100);
  if (!s_dns) s_dns = new DNSServer();
  s_dns->start(53, "*", WiFi.softAPIP());
  s_ap = true;
  start_server();
  LOGI("WIFI", "setup hotspot %s up at %s", s_apSsid, WiFi.softAPIP().toString().c_str());
}

void ota_begin_wifi() {
  if (!g_app.set.wifiSsid[0]) return;        // no network configured
  hook_events();
  s_lastReason = 0;
  // If the setup hotspot is up, keep it up while joining (AP+STA) so the phone can still see
  // the result at 192.168.4.1/setup; it closes once the home network gives us an address.
  if (link_wifi_in_use()) return;            // the WiFi dongle owns the radio
  WiFi.setHostname(DEV_HOSTNAME);
  if (s_ap) WiFi.disconnect(false, false);
  WiFi.mode(s_ap ? WIFI_AP_STA : WIFI_STA);
  WiFi.setSleep(false);   // no modem-sleep: steady radio instead of periodic wake bursts
                          // that steal the memory bus and glitch the single-FB panel
  // Cap transmit power. At full power the WiFi TX current spikes brown out this board
  // (panel + PSRAM + radio off one rail), which showed up as the screen blinking and
  // random resets while a connection was still being negotiated. 15 dBm keeps good range.
  WiFi.setTxPower(WIFI_POWER_15dBm);
  WiFi.setAutoReconnect(true);
  WiFi.begin(g_app.set.wifiSsid, g_app.set.wifiPass);
  configTzTime("EST5EDT,M3.2.0,M11.1.0", "pool.ntp.org", "time.nist.gov");  // clock for reports / history
  s_connecting = true;
  s_tries = 0;
  s_nextTry = millis() + 20000;
}

// A short, human status line for the Settings screen. Empty while healthily connected
// (the caller shows the IP instead).
const char* ota_status() {
  if (link_wifi_in_use()) return "WiFi radio is in use by the OBD dongle";
  if (!g_app.set.wifiSsid[0]) return "No WiFi network set";
  if (s_serverUp && WiFi.status() == WL_CONNECTED) return "";
  if (s_lastReason) return reason_text(s_lastReason);
  wl_status_t w = WiFi.status();
  if (w == WL_NO_SSID_AVAIL) return "Network not found - must be 2.4 GHz and in range";
  if (w == WL_CONNECT_FAILED) return "Wrong password - couldn't authenticate";
  if (s_tries >= 4) return "Still trying - check the password, and that it's a 2.4 GHz network";
  return "Connecting...";
}

void ota_loop() {
  // Manage the connection: once associated, stand the server up; if the WiFi dongle
  // takes the radio, stay out of the way.
  if (s_connecting && !link_wifi_in_use()) {
    if (WiFi.status() == WL_CONNECTED) {
      snprintf(s_ip, sizeof(s_ip), "%s", WiFi.localIP().toString().c_str());
      start_server();
      s_connecting = false;
      LOGI("WIFI", "joined %s, ip %s", g_app.set.wifiSsid, s_ip);
      if (s_ap) setup_ap_stop();
      // Closing the hotspot changes the WiFi mode, which quietly turns modem power-save back
      // on: big downloads then crawl at a few KB/s and stall (seen on the portable). Off again.
      WiFi.setSleep(false);
    } else if ((int32_t)(millis() - s_nextTry) > 0) {
      // Gentle retry: re-arm without an explicit disconnect (less radio churn / fewer
      // bus-contention glitches on the panel), and back off to 30 s between attempts.
      s_tries++;
      LOGW("WIFI", "join %s failed (reason %d), retry %d", g_app.set.wifiSsid, (int)s_lastReason, s_tries);
#if defined(BOARD_TEMBED)
      // No keyboard: if the saved network has never worked this boot, bring the setup
      // hotspot back so the phone can fix it.
      if (!s_everJoined && s_tries >= 3 && !s_ap) ota_setup_ap_start();
#endif
      WiFi.begin(g_app.set.wifiSsid, g_app.set.wifiPass);
      s_nextTry = millis() + 20000;
    }
  }
  if (s_ap && s_dns) s_dns->processNextRequest();
  if (s_serverUp) {
    if (WiFi.status() != WL_CONNECTED) { s_ip[0] = 0; }      // dropped; localIP refreshed on reconnect
    else if (!s_ip[0]) snprintf(s_ip, sizeof(s_ip), "%s", WiFi.localIP().toString().c_str());
    s_srv->handleClient();
    // Reboot ONLY once the upload has fully finished (success boots the new image, a failed
    // Update restores the display). Do NOT reboot merely because an upload has *started* --
    // the web server streams a large upload across several handleClient() passes, so an early
    // reboot would abort the transfer partway (this was truncating big builds at ~8%).
    if (s_done) {
      delay(600);
      ESP.restart();
    } else if (s_flashing && (int32_t)(millis() - s_flashStart) > 15000) {
      // Upload began but no bytes for 15 s -> the client died with the panel torn down.
      // Reboot to restore a usable screen rather than sitting black.
      ESP.restart();
    }
  }
}

bool ota_wifi_connected() { return s_serverUp && WiFi.status() == WL_CONNECTED; }
const char* ota_ip() { return s_ip; }
