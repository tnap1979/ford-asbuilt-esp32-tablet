#include "fota.h"
#include "../app/app.h"
#include "../ui/ui.h"
#include "../ui/ui_internal.h"
#include "hal.h"
#include "lvgl.h"
#include <Arduino.h>
#include <Network.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Update.h>

#define FOTA_SSID "FAB-Tablet-Update"
#define FOTA_PASS "fordasbuilt"

static WebServer* s_srv = nullptr;
static lv_obj_t* s_bar = nullptr;
static lv_obj_t* s_msg = nullptr;
static volatile int s_pct = 0;
static volatile bool s_done = false, s_ok = false, s_cancel = false;

static const char FOTA_PAGE[] PROGMEM =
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

static void draw_screen(const char* ip) {
  const Pal& p = pal();
  lv_obj_t* scr = lv_scr_act();
  lv_obj_clean(scr);
  lv_obj_set_style_bg_color(scr, p.bg, 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_t* box = ui_box(scr);
  lv_obj_set_size(box, lv_pct(86), LV_SIZE_CONTENT);
  lv_obj_center(box);
  lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(box, 14, 0);
  lv_obj_t* t = ui_label(box, LV_SYMBOL_UPLOAD "  FIRMWARE UPDATE", F24, p.text);
  lv_obj_set_style_text_letter_space(t, 2, 0);
  char l1[80];
  snprintf(l1, sizeof(l1), "1. Join WiFi  \"%s\"  (pass: %s)", FOTA_SSID, FOTA_PASS);
  ui_wrap_label(box, l1, F16, p.text);
  char l2[80];
  snprintf(l2, sizeof(l2), "2. Open  http://%s/  in a browser", ip);
  ui_wrap_label(box, l2, F16, p.text);
  ui_wrap_label(box, "3. Upload the firmware .bin", F16, p.text);
  s_bar = lv_bar_create(box);
  lv_obj_set_size(s_bar, lv_pct(100), 12);
  lv_obj_set_style_bg_color(s_bar, p.surf2, 0);
  lv_obj_set_style_bg_color(s_bar, p.gold, LV_PART_INDICATOR);
  lv_bar_set_value(s_bar, 0, LV_ANIM_OFF);
  s_msg = ui_label(box, "Waiting for upload...", F14, p.text2);
  ui_button(box, "Cancel / reboot", BTN_OUTLINE, [](lv_event_t*) { s_cancel = true; });
}

static void on_upload() {
  HTTPUpload& up = s_srv->upload();
  if (up.status == UPLOAD_FILE_START) {
    Update.begin(UPDATE_SIZE_UNKNOWN);
    s_pct = 0;
  } else if (up.status == UPLOAD_FILE_WRITE) {
    Update.write(up.buf, up.currentSize);
    if (Update.size()) s_pct = (int)(Update.progress() * 100 / Update.size());
  } else if (up.status == UPLOAD_FILE_END) {
    s_ok = Update.end(true);
    s_done = true;
  }
}

void fota_start() {
  plat_inhibit_sleep(true);
  motion_note_activity();
  WiFi.mode(WIFI_AP);
  WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1), IPAddress(255, 255, 255, 0));
  WiFi.softAP(FOTA_SSID, FOTA_PASS, 6, 0, 2);
  String ip = WiFi.softAPIP().toString();

  s_srv = new WebServer(80);
  s_srv->on("/", [] { s_srv->send_P(200, "text/html", FOTA_PAGE); });
  s_srv->on("/do", HTTP_POST,
            [] { s_srv->send(200, "text/plain", s_ok ? "Update OK - rebooting" : "Update failed"); },
            on_upload);
  s_srv->onNotFound([] { s_srv->send_P(200, "text/html", FOTA_PAGE); });
  s_srv->begin();

  draw_screen(ip.c_str());

  while (!s_cancel) {
    s_srv->handleClient();
    if (s_bar) lv_bar_set_value(s_bar, s_pct, LV_ANIM_OFF);
    if (s_done) {
      lv_label_set_text(s_msg, s_ok ? "Update complete - rebooting..." : "Update FAILED - rebooting...");
      lv_bar_set_value(s_bar, 100, LV_ANIM_OFF);
      lv_timer_handler();
      delay(1200);
      ESP.restart();
    }
    lv_timer_handler();
    delay(5);
  }
  // cancelled
  s_srv->stop();
  delete s_srv;
  s_srv = nullptr;
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
  plat_inhibit_sleep(false);
  ESP.restart();  // clean restart back into the app
}
