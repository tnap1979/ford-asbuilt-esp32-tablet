#include "ota.h"
#include "../app/app.h"
#include "hal.h"
#include "links.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Update.h>
#include "esp_heap_caps.h"
#include "esp_system.h"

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
    "<title>Tablet Update</title><style>body{font:16px system-ui;background:#111;color:#eee;margin:0;padding:24px;text-align:center}"
    "h1{font-size:18px;letter-spacing:2px;color:#d4af37}input[type=file]{margin:16px 0}"
    "button{font:16px system-ui;border:0;border-radius:22px;padding:12px 22px;background:#d4af37;color:#111}"
    "#p{height:10px;background:#333;border-radius:5px;margin-top:16px;overflow:hidden}#b{height:100%;width:0;background:#d4af37}"
    "small{color:#999}</style></head><body><h1>FORD AS-BUILT TABLET</h1><p>Select a firmware .bin and upload.</p>"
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
    Update.begin(UPDATE_SIZE_UNKNOWN);
  } else if (up.status == UPLOAD_FILE_WRITE) {
    Update.write(up.buf, up.currentSize);
    s_flashStart = millis();  // keep the watchdog alive while bytes are still arriving
  } else if (up.status == UPLOAD_FILE_END) {
    s_ok = Update.end(true);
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
  s_srv->on("/do", HTTP_POST,
            [] { s_srv->send(200, "text/plain", s_ok ? "Update OK - tablet is rebooting" : "Update FAILED"); },
            on_upload);
  s_srv->onNotFound([] { s_srv->send_P(200, "text/html", OTA_PAGE); });
  s_srv->begin();
  s_serverUp = true;
}

void ota_begin_wifi() {
  if (!g_app.set.wifiSsid[0]) return;        // no network configured
  if (link_wifi_in_use()) return;            // the WiFi dongle owns the radio
  WiFi.setHostname("fab-tablet");
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);   // no modem-sleep: steady radio instead of periodic wake bursts
                          // that steal the memory bus and glitch the single-FB panel
  // Cap transmit power. At full power the WiFi TX current spikes brown out this board
  // (panel + PSRAM + radio off one rail), which showed up as the screen blinking and
  // random resets while a connection was still being negotiated. 15 dBm keeps good range.
  WiFi.setTxPower(WIFI_POWER_15dBm);
  WiFi.setAutoReconnect(true);
  WiFi.begin(g_app.set.wifiSsid, g_app.set.wifiPass);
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
    } else if ((int32_t)(millis() - s_nextTry) > 0) {
      // Gentle retry: re-arm without an explicit disconnect (less radio churn / fewer
      // bus-contention glitches on the panel), and back off to 30 s between attempts.
      s_tries++;
      WiFi.begin(g_app.set.wifiSsid, g_app.set.wifiPass);
      s_nextTry = millis() + 30000;
    }
  }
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
