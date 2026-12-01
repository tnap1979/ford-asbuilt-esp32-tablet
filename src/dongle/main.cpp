// Ford as-built programmer - dual-mode dongle firmware (ESP32 + CAN transceiver,
// e.g. the MrDIY ESP32 CAN shield).
//
// Two jobs on one bus:
//   1. UDS BRIDGE for the tablet (WiFi/BLE) - unchanged protocol in bridge.h.
//   2. CLUSTER BENCH - drives a Ford digital cluster from sim telemetry
//      (Forza / BeamNG / Project CARS 2 / USB serial) and hosts a web control
//      panel, for both the 2020+ C2 12.3" and the older CGEA (Fusion/MKZ/Mondeo)
//      clusters.
//
// The two coexist: while the tablet runs a UDS transaction through the bridge,
// periodic cluster traffic is held off so ISO-TP flow control is not disturbed.
#include <Arduino.h>
#include <Network.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <Update.h>
#include <NimBLEDevice.h>
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"

#include "../esp_common/twai_bus.h"
#include "../../lib/fab_core/src/bridge.h"
#include "../../lib/fab_core/src/uds.h"
#include "../../lib/fab_core/src/asbuilt.h"
#include "cluster_bench.h"
#include "web_ui.h"

#define FW_MAJOR 1
#define FW_MINOR 0

// ---- hardware (MrDIY ESP32 CAN shield; override with -D if your board differs) --
#ifndef DONGLE_CAN_TX
#define DONGLE_CAN_TX 5
#endif
#ifndef DONGLE_CAN_RX
#define DONGLE_CAN_RX 4
#endif
#ifndef DONGLE_LED
#define DONGLE_LED 2
#endif
#define AP_SSID "FAB-Dongle"
#define AP_PASS "fordasbuilt"

// ---- globals ---------------------------------------------------------------
static TwaiBus       s_can;
static IsoTpUds      s_uds(s_can);         // one ISO-TP engine, shared by bridge + web
static C2SimState    s_sim;
static ClusterDriver s_driver;
static BenchProfile  s_profile = BENCH_C2;
static uint8_t       s_simProfile = SIM_PROFILE_AUTO;
static Preferences   s_prefs;
static WebServer     s_http(80);
static DNSServer     s_dns;
static WiFiUDP       s_udpForza, s_udpBeamng, s_udpPcars;
static WiFiServer    s_bridgeTcp(BRIDGE_TCP_PORT);
static WiFiClient    s_bridgeClient;
static BridgeParser  s_tcpParser, s_bleParser;
static volatile bool s_busQuiet = false;   // held true during tablet/web UDS work
static uint32_t      s_lastTele = 0, s_fpsCount = 0, s_lastFps = 0, s_fps = 0;
static const char*   s_simFmt = "None";
static bool          s_otaActive = false;

// BLE bridge (tablet side writes here; we notify back)
static NimBLECharacteristic* s_bleTx = nullptr;
static StreamBufferHandle_t  s_bleIn = nullptr;
static volatile bool s_bleConnected = false;
static volatile uint16_t s_bleMtu = 23;
static uint8_t s_outFrame[BRIDGE_MAX_PAYLOAD + 6];

static inline void led(bool on) { if (DONGLE_LED >= 0) digitalWrite(DONGLE_LED, on ? HIGH : LOW); }

// ---- CAN send callback for the cluster driver ------------------------------
static void can_send(uint32_t id, const uint8_t* data, uint8_t len, void*) {
  if (s_otaActive) return;
  CanFrame f;
  f.id = id;
  f.dlc = len;
  memcpy(f.data, data, len > 8 ? 8 : len);
  s_can.send(f, 0);  // never block the loop
}

// ---- bench defaults --------------------------------------------------------
static void sim_defaults() {
  memset(&s_sim, 0, sizeof(s_sim));
  s_sim.power_state = POWER_RUN;
  s_sim.power_change_ms = millis();
  s_sim.rpm = 800;
  s_sim.gear = 15;             // Park
  s_sim.fuel_pct = 75;
  s_sim.coolant_temp_c = 90;
  s_sim.boost_kpa_x10 = 1013;
  s_sim.theme = C2_THEME_SPORT;
  s_sim.dimmer_lvl = s_profile == BENCH_C2 ? 18 : 99;
  s_sim.day_night_mode = 1;
  s_sim.ambient_temp_c = 21;
  s_sim.race_active = true;
}

// ---- UDS helpers that pause cluster traffic --------------------------------
// Runs fn() with periodic cluster TX suppressed and the RX queue drained first.
template <typename F>
static auto with_bus_quiet(F fn) -> decltype(fn()) {
  s_busQuiet = true;
  s_can.flushRx();
  auto r = fn();
  s_busQuiet = false;
  return r;
}

// ---------------------------------------------------------------------------
// HTTP handlers
// ---------------------------------------------------------------------------
static const char* gear_str(uint8_t g) {
  static char b[4];
  if (g == 15) return "P";
  if (g == 0) return "R";
  if (g == 11) return "N";
  if (g == 13) return "D";
  snprintf(b, sizeof(b), "%u", g);
  return b;
}

static void send_json(int code, const String& body) {
  s_http.sendHeader("Cache-Control", "no-store");
  s_http.send(code, "application/json", body);
}

static void h_root() { s_http.send_P(200, "text/html", WEB_UI_HTML); }

static void h_status() {
  if (s_can.running()) s_can.send(CanFrame{}, 0);  // keep status fresh (no-op frame id 0 harmless? avoid) 
  const char* cans = s_can.running() ? "OK" : "OFF";
  uint32_t mph = (uint32_t)((s_sim.speed_kph_x100 / 100.0f) * 0.621371f + 0.5f);
  int psi = (int)((s_sim.boost_kpa_x10 / 10.0f - 101.3f) * 0.145038f + 0.5f);
  if (psi < 0) psi = 0;
  String ip = WiFi.softAPIP().toString();
  if (WiFi.status() == WL_CONNECTED) ip += " / " + WiFi.localIP().toString();
  char buf[420];
  snprintf(buf, sizeof(buf),
           "{\"can\":\"%s\",\"profile\":\"%s\",\"ip\":\"%s\",\"fps\":%u,\"rpm\":%u,\"mph\":%u,\"gear\":\"%s\","
           "\"psi\":%d,\"fuel\":%u,\"rear_tq\":%u,\"mode\":%u,\"sim\":%u}",
           cans, s_profile == BENCH_C2 ? "C2" : "CGEA", ip.c_str(), (unsigned)s_fps,
           s_sim.rpm, mph, gear_str(s_sim.gear), psi, s_sim.fuel_pct, s_sim.awd_rear_tq_nm,
           s_sim.theme, s_simProfile);
  send_json(200, buf);
}

static void h_power() {
  String st = s_http.arg("state");
  if (st == "run") {
    s_sim.power_state = POWER_RUN;
    s_sim.power_change_ms = millis();
    s_sim.needle_sweep_active = true;
    s_sim.needle_sweep_start_ms = millis();
    cluster_wake_burst(s_driver, s_sim, millis(), can_send, nullptr);
  } else if (st == "acc") {
    s_sim.power_state = POWER_ACC;
    s_sim.power_change_ms = millis();
  } else {
    s_sim.power_state = POWER_OFF;
    s_sim.power_change_ms = millis();
  }
  send_json(200, "{\"ok\":true}");
}

static void h_theme() {
  int m = s_http.arg("mode").toInt();
  if (m >= 0 && m < C2_THEME_COUNT) { s_sim.theme = (uint8_t)m; s_sim.manual_override = false; }
  send_json(200, "{\"ok\":true}");
}

static void h_telltale() {
  String n = s_http.arg("name");
  bool on = s_http.arg("on").toInt() != 0;
  if (n == "left") s_sim.left_turn = on;
  else if (n == "right") s_sim.right_turn = on;
  else if (n == "hazard") s_sim.hazard = on;
  else if (n == "highbeam") s_sim.high_beam = on;
  else if (n == "parkbrake") { s_sim.manual_handbrake = on; s_sim.handbrake = on; }
  else if (n == "mil") s_sim.mil_icon = on;
  else if (n == "oil") s_sim.oil_warn_icon = on;
  else if (n == "abs") s_sim.abs_icon = on;
  else if (n == "door_fl") s_sim.door_fl = on;
  send_json(200, "{\"ok\":true}");
}

static void h_btn() {
  String k = s_http.arg("key");
  uint32_t until = millis() + 180;  // edge pulse
  if (k == "up") s_sim.btn_up_until_ms = until;
  else if (k == "down") s_sim.btn_down_until_ms = until;
  else if (k == "left") s_sim.btn_left_until_ms = until;
  else if (k == "right") s_sim.btn_right_until_ms = until;
  else if (k == "ok") s_sim.btn_ok_until_ms = until;
  else if (k == "back") s_sim.btn_back_until_ms = until;
  else if (k == "menu") s_sim.btn_menu_until_ms = until;
  else if (k == "view") s_sim.btn_view_until_ms = until;
  send_json(200, "{\"ok\":true}");
}

static void h_control() {
  if (s_http.hasArg("sweep")) {
    s_sim.needle_sweep_active = true;
    s_sim.needle_sweep_start_ms = millis();
    s_sim.manual_override = true;
  }
  if (s_http.hasArg("profile")) {
    int p = s_http.arg("profile").toInt();
    s_profile = (p == 1) ? BENCH_CGEA : BENCH_C2;
    s_driver.profile = (s_profile == BENCH_CGEA) ? CLUSTER_CGEA : CLUSTER_C2;
    s_prefs.begin("fab_dongle", false);
    s_prefs.putUChar("profile", s_profile);
    s_prefs.end();
    cluster_wake_burst(s_driver, s_sim, millis(), can_send, nullptr);
  }
  send_json(200, "{\"ok\":true}");
}

static void h_sim_profile() {
  int p = s_http.arg("profile").toInt();
  if (p >= 0 && p < SIM_PROFILE_COUNT) {
    s_simProfile = (uint8_t)p;
    s_prefs.begin("fab_dongle", false);
    s_prefs.putUChar("sim", s_simProfile);
    s_prefs.end();
  }
  send_json(200, "{\"ok\":true}");
}

// hex helpers
static int hexbyte(char a, char b) {
  auto v = [](char c) -> int { if (c >= '0' && c <= '9') return c - '0'; c |= 32; return (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1; };
  int h = v(a), l = v(b);
  return (h < 0 || l < 0) ? -1 : (h << 4 | l);
}
static size_t parse_hex(String s, uint8_t* out, size_t cap) {
  s.replace("0x", ""); s.replace(" ", ""); s.replace("-", ""); s.replace(":", "");
  size_t n = 0;
  for (size_t i = 0; i + 1 < (size_t)s.length() && n < cap; i += 2) {
    int b = hexbyte(s[i], s[i + 1]);
    if (b < 0) return 0;
    out[n++] = (uint8_t)b;
  }
  return n;
}

static void h_uds() {
  if (!s_can.running()) { send_json(503, "{\"ok\":false,\"msg\":\"CAN offline\"}"); return; }
  uint8_t req[32];
  size_t n = parse_hex(s_http.arg("raw"), req, sizeof(req));
  if (n == 0) { send_json(400, "{\"ok\":false,\"msg\":\"bad hex\"}"); return; }
  uint8_t resp[256];
  int r = with_bus_quiet([&]() { return s_uds.request(0x720, 0x728, req, n, resp, sizeof(resp), 600); });
  String tx;
  for (size_t i = 0; i < n; i++) { char h[4]; snprintf(h, 4, "%02X ", req[i]); tx += h; }
  if (r < 0) { send_json(200, String("{\"ok\":false,\"tx\":\"") + tx + "\",\"desc\":\"" + fab_err_text(r) + "\"}"); return; }
  String rx;
  for (int i = 0; i < r; i++) { char h[4]; snprintf(h, 4, "%02X ", resp[i]); rx += h; }
  const char* desc = resp[0] == 0x7F ? "Negative response" : "Positive response";
  send_json(200, String("{\"ok\":true,\"tx\":\"") + tx + "\",\"rx\":\"" + rx + "\",\"desc\":\"" + desc + "\"}");
}

static void h_asbuilt_read() {
  if (!s_can.running()) { send_json(503, "{\"ok\":false,\"msg\":\"CAN offline\"}"); return; }
  uint16_t addr = (uint16_t)strtoul(s_http.arg("addr").c_str(), nullptr, 16);
  uint16_t did = (uint16_t)strtoul(s_http.arg("did").c_str(), nullptr, 16);
  if (!addr) addr = 0x720;
  uint8_t buf[AB_MAX_BLOCK_LEN];
  UdsReply rep = with_bus_quiet([&]() { return uds_read_did(s_uds, addr, did, buf, sizeof(buf)); });
  if (!rep.ok()) {
    char w[80]; uds_describe(rep, w, sizeof(w));
    send_json(200, String("{\"ok\":false,\"msg\":\"") + w + "\"}");
    return;
  }
  String hex;
  for (int i = 0; i < rep.len; i++) { char h[3]; snprintf(h, 3, "%02X", buf[i]); hex += h; }
  char a[16]; snprintf(a, sizeof(a), "%03X %04X", addr, did);
  send_json(200, String("{\"ok\":true,\"addr\":\"") + a + "\",\"data\":\"" + hex + "\"}");
}

static void h_asbuilt_write() {
  if (!s_can.running()) { send_json(503, "{\"ok\":false,\"msg\":\"CAN offline\"}"); return; }
  uint16_t addr = (uint16_t)strtoul(s_http.arg("addr").c_str(), nullptr, 16);
  uint16_t did = (uint16_t)strtoul(s_http.arg("did").c_str(), nullptr, 16);
  if (!addr) addr = 0x720;
  uint8_t data[AB_MAX_BLOCK_LEN];
  size_t n = parse_hex(s_http.arg("data"), data, sizeof(data));
  if (n == 0) { send_json(400, "{\"ok\":false,\"msg\":\"bad data hex\"}"); return; }
  UdsReply rep = with_bus_quiet([&]() -> UdsReply {
    uds_session(s_uds, addr, 0x03);
    bool unlocked = uds_unlock_for_write(s_uds, addr);
    UdsReply w = uds_write_did(s_uds, addr, did, data, n);
    if (w.len == FAB_ERR_NRC && w.nrc == 0x33 && !unlocked) {
      if (uds_unlock_for_write(s_uds, addr)) w = uds_write_did(s_uds, addr, did, data, n);
    }
    return w;
  });
  if (!rep.ok()) {
    char wd[80]; uds_describe(rep, wd, sizeof(wd));
    send_json(200, String("{\"ok\":false,\"msg\":\"") + wd + "\"}");
    return;
  }
  send_json(200, "{\"ok\":true,\"msg\":\"written & accepted\"}");
}

static void h_odometer() {
  if (!s_can.running()) { send_json(503, "{\"ok\":false,\"msg\":\"CAN offline\"}"); return; }
  ClusterTarget tgt = cluster_target(s_profile);
  String action = s_http.hasArg("action") ? s_http.arg("action") : "read";
  if (action == "read") {
    uint8_t buf[16];
    UdsReply rep = with_bus_quiet([&]() { return uds_read_did(s_uds, tgt.reqId, tgt.odoDid, buf, sizeof(buf)); });
    if (!rep.ok() || rep.len < tgt.odoBytes) { send_json(200, "{\"ok\":false,\"msg\":\"cluster rejected odometer read\"}"); return; }
    uint32_t km = 0;
    for (int i = 0; i < tgt.odoBytes; i++) km = (km << 8) | buf[i];
    uint32_t mi = (uint32_t)(km * 0.621371f + 0.5f);
    char b[160]; snprintf(b, sizeof(b), "{\"ok\":true,\"nvm_km\":%lu,\"nvm_mi\":%lu}", (unsigned long)km, (unsigned long)mi);
    send_json(200, b);
    return;
  }
  // write: value must be the vehicle's TRUE mileage. The cluster ROM only accepts
  // increases (NRC 0x31 RequestOutOfRange on any decrease) - that is the anti-rollback guard.
  uint32_t km = 0;
  if (s_http.hasArg("km")) km = (uint32_t)strtoul(s_http.arg("km").c_str(), nullptr, 10);
  else if (s_http.hasArg("miles")) km = (uint32_t)(s_http.arg("miles").toFloat() * 1.609344f + 0.5f);
  if (km == 0 || km > 2000000U) { send_json(400, "{\"ok\":false,\"msg\":\"value out of range (1..2,000,000 km)\"}"); return; }
  // KOEO: force idle/park so the cluster accepts the write (NRC 0x22 otherwise).
  s_sim.rpm = 0; s_sim.speed_kph_x100 = 0; s_sim.gear = 15; s_sim.throttle_pct = 0; s_sim.manual_override = true;
  UdsReply rep = with_bus_quiet([&]() -> UdsReply {
    uds_session(s_uds, tgt.reqId, 0x03);
    uds_unlock_for_write(s_uds, tgt.reqId);
    uint8_t val[4];
    for (int i = 0; i < tgt.odoBytes; i++) val[i] = (uint8_t)(km >> (8 * (tgt.odoBytes - 1 - i)));
    return uds_write_did(s_uds, tgt.reqId, tgt.odoDid, val, tgt.odoBytes);
  });
  if (!rep.ok()) {
    const char* why = (rep.len == FAB_ERR_NRC && rep.nrc == 0x31) ? "cluster allows increase only (value not above stored mileage)"
                      : (rep.len == FAB_ERR_NRC && rep.nrc == 0x33) ? "security access denied"
                      : fab_err_text(rep.len == FAB_ERR_NRC ? 0 : rep.len);
    send_json(200, String("{\"ok\":false,\"msg\":\"") + why + "\"}");
    return;
  }
  with_bus_quiet([&]() { uds_ecu_reset(s_uds, tgt.reqId); return 0; });
  uint32_t mi = (uint32_t)(km * 0.621371f + 0.5f);
  char b[200]; snprintf(b, sizeof(b), "{\"ok\":true,\"msg\":\"programmed to %lu km (%lu mi) & cluster reset\"}", (unsigned long)km, (unsigned long)mi);
  send_json(200, b);
}

static void h_wifi() {
  s_prefs.begin("fab_dongle", false);
  s_prefs.putString("ssid", s_http.arg("ssid"));
  s_prefs.putString("pass", s_http.arg("pass"));
  s_prefs.end();
  send_json(200, "{\"ok\":true,\"msg\":\"saved - rebooting\"}");
  delay(300);
  ESP.restart();
}

static void h_ota_upload() {
  HTTPUpload& up = s_http.upload();
  if (up.status == UPLOAD_FILE_START) {
    s_otaActive = true;
    Update.begin(UPDATE_SIZE_UNKNOWN);
  } else if (up.status == UPLOAD_FILE_WRITE) {
    Update.write(up.buf, up.currentSize);
  } else if (up.status == UPLOAD_FILE_END) {
    Update.end(true);
  }
}
static void h_ota_done() {
  bool ok = !Update.hasError();
  s_http.send(200, "text/plain", ok ? "Update OK - rebooting" : ("Update failed: " + String(Update.getError())));
  s_otaActive = false;
  if (ok) { delay(400); ESP.restart(); }
}

// ---- BLE bridge glue -------------------------------------------------------
class SrvCb : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer*, NimBLEConnInfo&) override { s_bleConnected = true; }
  void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int) override { s_bleConnected = false; s_bleMtu = 23; NimBLEDevice::startAdvertising(); }
  void onMTUChange(uint16_t m, NimBLEConnInfo&) override { s_bleMtu = m; }
};
class RxCb : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* c, NimBLEConnInfo&) override {
    NimBLEAttValue v = c->getValue();
    xStreamBufferSend(s_bleIn, v.data(), v.size(), 0);
  }
};
static void ble_send(const uint8_t* d, size_t n) {
  size_t chunk = s_bleMtu > 23 ? s_bleMtu - 3 : 20;
  for (size_t off = 0; off < n && s_bleConnected; off += chunk) {
    size_t len = n - off < chunk ? n - off : chunk;
    s_bleTx->setValue(d + off, len);
    s_bleTx->notify();
    delay(3);
  }
}
static void ble_begin() {
  s_bleIn = xStreamBufferCreate(2048, 1);
  NimBLEDevice::init(AP_SSID);
  NimBLEDevice::setMTU(247);
  NimBLEServer* srv = NimBLEDevice::createServer();
  srv->setCallbacks(new SrvCb());
  NimBLEService* svc = srv->createService(BRIDGE_BLE_SERVICE);
  NimBLECharacteristic* rx = svc->createCharacteristic(BRIDGE_BLE_RX_CHAR, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  rx->setCallbacks(new RxCb());
  s_bleTx = svc->createCharacteristic(BRIDGE_BLE_TX_CHAR, NIMBLE_PROPERTY::NOTIFY);
  svc->start();
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->addServiceUUID(BRIDGE_BLE_SERVICE);
  adv->enableScanResponse(true);
  adv->setName(AP_SSID);
  adv->start();
}

// bridge hooks (shared by TCP and BLE)
static bool hook_set_bitrate(uint16_t k) { return s_can.begin(DONGLE_CAN_TX, DONGLE_CAN_RX, k); }
static uint16_t hook_get_bitrate() { return s_can.running() ? s_can.kbps() : 0; }
static BridgeServerHooks s_hooks;

// A bridged UDS frame coordinates with the cluster scheduler via bus-quiet.
static void serve_bridge(const BridgeParser& p, void (*reply)(const uint8_t*, size_t)) {
  bool uds = (p.type == BR_UDS);
  if (uds) { s_busQuiet = true; s_can.flushRx(); }
  size_t n = bridge_serve(p, s_hooks, s_outFrame);
  if (uds) s_busQuiet = false;
  if (n) reply(s_outFrame, n);
}
static void tcp_reply(const uint8_t* d, size_t n) { if (s_bridgeClient && s_bridgeClient.connected()) s_bridgeClient.write(d, n); }
static void ble_reply(const uint8_t* d, size_t n) { ble_send(d, n); }

// ---------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  if (DONGLE_LED >= 0) pinMode(DONGLE_LED, OUTPUT);
  Serial.printf("\n[dongle] Ford dual-mode bridge + cluster bench v%d.%d\n", FW_MAJOR, FW_MINOR);

  s_prefs.begin("fab_dongle", true);
  s_profile = (BenchProfile)s_prefs.getUChar("profile", BENCH_C2);
  s_simProfile = s_prefs.getUChar("sim", SIM_PROFILE_AUTO);
  String ssid = s_prefs.getString("ssid", "");
  String pass = s_prefs.getString("pass", "");
  s_prefs.end();
  s_driver.profile = (s_profile == BENCH_CGEA) ? CLUSTER_CGEA : CLUSTER_C2;

  bool can = s_can.begin(DONGLE_CAN_TX, DONGLE_CAN_RX, 500);
  Serial.printf("[dongle] CAN %s (TX=%d RX=%d @500k)\n", can ? "up" : "FAILED", DONGLE_CAN_TX, DONGLE_CAN_RX);

  WiFi.mode(ssid.length() ? WIFI_AP_STA : WIFI_AP);
  WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1), IPAddress(255, 255, 255, 0));
  WiFi.softAP(AP_SSID, AP_PASS, 6, 0, 4);
  if (ssid.length()) {
    WiFi.begin(ssid.c_str(), pass.c_str());
    for (int i = 0; i < 60 && WiFi.status() != WL_CONNECTED; i++) delay(100);
  }
  s_dns.start(53, "*", IPAddress(192, 168, 4, 1));
  if (MDNS.begin("forzac2")) MDNS.addService("http", "tcp", 80);

  s_http.on("/", h_root);
  s_http.on("/api/status", h_status);
  s_http.on("/api/power", h_power);
  s_http.on("/api/theme", h_theme);
  s_http.on("/api/telltale", h_telltale);
  s_http.on("/api/btn", h_btn);
  s_http.on("/api/control", h_control);
  s_http.on("/api/sim_profile", h_sim_profile);
  s_http.on("/api/uds", h_uds);
  s_http.on("/api/asbuilt/read", h_asbuilt_read);
  s_http.on("/api/asbuilt/write", h_asbuilt_write);
  s_http.on("/api/odometer", h_odometer);
  s_http.on("/api/wifi", h_wifi);
  s_http.on("/update", HTTP_POST, h_ota_done, h_ota_upload);
  s_http.onNotFound(h_root);  // captive-portal style
  s_http.begin();

  s_bridgeTcp.begin();
  s_bridgeTcp.setNoDelay(true);
  s_udpForza.begin(UDP_PORT_FORZA);
  s_udpBeamng.begin(UDP_PORT_BEAMNG);
  s_udpPcars.begin(UDP_PORT_PCARS2);

  s_hooks = BridgeServerHooks{&s_uds, hook_set_bitrate, hook_get_bitrate, FW_MAJOR, FW_MINOR};
  ble_begin();

  sim_defaults();
  cluster_wake_burst(s_driver, s_sim, millis(), can_send, nullptr);
  Serial.printf("[dongle] ready: AP \"%s\" http://192.168.4.1  (bridge + cluster '%s')\n",
                AP_SSID, s_profile == BENCH_C2 ? "C2" : "CGEA");
}

static void ingest_udp() {
  uint8_t buf[512];
  auto pump = [&](WiFiUDP& u, SimIngestResult (*fn)(const uint8_t*, int, C2SimState&)) {
    int ps = u.parsePacket();
    while (ps > 0) {
      int len = u.read(buf, sizeof(buf));
      if (len > 0) {
        SimIngestResult r = fn(buf, len, s_sim);
        if (r.applied) { s_lastTele = millis(); s_fpsCount++; s_simFmt = r.format; }
      }
      ps = u.parsePacket();
    }
  };
  if (s_simProfile == SIM_PROFILE_AUTO || s_simProfile == SIM_PROFILE_FORZA) pump(s_udpForza, sim_apply_forza);
  if (s_simProfile == SIM_PROFILE_AUTO || s_simProfile == SIM_PROFILE_BEAMNG) pump(s_udpBeamng, sim_apply_beamng);
  if (s_simProfile == SIM_PROFILE_AUTO || s_simProfile == SIM_PROFILE_PCARS2) pump(s_udpPcars, sim_apply_pcars2);
}

static void ingest_serial() {
  static uint8_t buf[sizeof(SimTelemetryFrame)];
  static uint8_t idx = 0;
  while (Serial.available()) {
    uint8_t b = (uint8_t)Serial.read();
    if (idx == 0 && b != SIM_PROTO_MAGIC_0) continue;
    if (idx == 1 && b != SIM_PROTO_MAGIC_1) { idx = 0; continue; }
    buf[idx++] = b;
    if (idx >= sizeof(SimTelemetryFrame)) {
      idx = 0;
      SimIngestResult r = sim_apply_serial(*reinterpret_cast<SimTelemetryFrame*>(buf), s_sim);
      if (r.applied) { s_lastTele = millis(); s_fpsCount++; s_simFmt = r.format; }
    }
  }
}

void loop() {
  const uint32_t now = millis();
  s_dns.processNextRequest();
  s_http.handleClient();

  // --- UDS bridge: TCP ---
  if (!s_bridgeClient || !s_bridgeClient.connected()) {
    WiFiClient c = s_bridgeTcp.accept();
    if (c) { s_bridgeClient = c; s_bridgeClient.setNoDelay(true); s_tcpParser = BridgeParser(); }
  }
  while (s_bridgeClient && s_bridgeClient.connected() && s_bridgeClient.available())
    if (s_tcpParser.feed((uint8_t)s_bridgeClient.read())) { led(true); serve_bridge(s_tcpParser, tcp_reply); led(false); }

  // --- UDS bridge: BLE ---
  uint8_t bb[64];
  size_t got = xStreamBufferReceive(s_bleIn, bb, sizeof(bb), 0);
  for (size_t i = 0; i < got; i++)
    if (s_bleParser.feed(bb[i])) { led(true); serve_bridge(s_bleParser, ble_reply); led(false); }

  // --- telemetry in ---
  if (!s_otaActive) { ingest_udp(); ingest_serial(); }

  // FPS
  if (now - s_lastFps >= 1000) { s_fps = s_fpsCount; s_fpsCount = 0; s_lastFps = now; }

  // Idle keepalive: no telemetry for >2s -> settle to idle in Park.
  if (s_sim.power_state == POWER_RUN && !s_sim.manual_override && !s_sim.needle_sweep_active &&
      s_lastTele && (now - s_lastTele) > 2000) {
    s_sim.rpm = 800; s_sim.speed_kph_x100 = 0; s_sim.throttle_pct = 0; s_sim.brake_pct = 0;
    s_sim.boost_kpa_x10 = 1013; s_sim.gear = 15;
    s_sim.awd_front_tq_nm = s_sim.awd_rear_tq_nm = 0;
  }

  // Needle sweep animation on START.
  if (s_sim.needle_sweep_active) {
    uint32_t e = now - s_sim.needle_sweep_start_ms;
    const uint32_t UP = 1600, HOLD = 600, DOWN = 1600, TOT = UP + HOLD + DOWN;
    float t = 0;
    if (e < UP) t = 0.5f * (1 - cosf((float)e / UP * 3.14159f));
    else if (e < UP + HOLD) t = 1;
    else if (e < TOT) t = 0.5f * (1 + cosf((float)(e - UP - HOLD) / DOWN * 3.14159f));
    else { s_sim.needle_sweep_active = false; s_sim.manual_override = false; t = 0; s_sim.rpm = 800; s_sim.speed_kph_x100 = 0; }
    if (s_sim.needle_sweep_active) {
      s_sim.rpm = (uint16_t)(800 + t * 6200);
      s_sim.speed_kph_x100 = (uint16_t)(t * 24000);
      s_sim.boost_kpa_x10 = (uint16_t)(1013 + t * 1487);
    }
  }

  // --- drive the cluster ---
  if (s_sim.power_state == POWER_OFF) { led(false); }
  else cluster_tick(s_driver, s_sim, now, s_busQuiet, can_send, nullptr);

  // bus recovery
  if (s_can.running()) { CanFrame tmp; while (s_can.receive(tmp, 0)) {} }  // drain RX so it can't overflow
  if (!got && !(s_bridgeClient && s_bridgeClient.connected())) delay(1);
}
