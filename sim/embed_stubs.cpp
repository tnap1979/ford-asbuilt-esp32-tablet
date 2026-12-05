// Host stand-ins for the T-Embed board services (knob, power, LEDs, speaker, backlight).
#include "../src/embed/embed.h"
#include "../src/embed/encoder.h"
#include "../src/tablet/hal.h"
static uint8_t s_bright = 204;
static BattInfo s_bi = [] { BattInfo b; b.gauge = b.charger = true; b.pct = 87; b.mv = 4080; b.ma = 420; b.designMah = 4500;
  b.fullMah = 4380; b.usb = true; b.charging = true; b.tempC = 24.5f; return b; }();
int enc_take() { return 0; }
bool enc_key_down() { return false; }
bool back_key_down() { return false; }
uint32_t enc_last_activity() { return 0; }
void enc_config(uint8_t, bool) {}
uint8_t enc_edges_per_detent() { return 2; }
bool enc_inverted() { return false; }
EncStats enc_stats() { return EncStats{148, 296, 0, 3, 3}; }
lv_indev_t* embed_encoder_indev() { return nullptr; }
void embed_set_brightness(uint8_t l) { s_bright = l; }
uint8_t embed_brightness() { return s_bright; }
const BattInfo& power_info() { return s_bi; }
bool power_set_capacity(uint16_t m) { s_bi.designMah = m; return true; }
void power_off() {}
void leds_status(uint8_t, uint8_t, uint8_t, uint8_t) {}
void leds_progress(int, uint8_t, uint8_t, uint8_t) {}
void leds_off() {}
void leds_set_level(uint8_t) {}
void beep(uint16_t, uint16_t) {}
void beep_enable(bool) {}
void display_backlight(bool) {}
void display_set_rotation(uint8_t) {}
void motion_note_activity() {}
bool motion_swallow_touch() { return false; }
bool ota_setup_ap_active() { return true; }
const char* ota_setup_ap_ssid() { return "FAB-Pocket-3A7C"; }
const char* ota_setup_ap_pass() { return "fordasbuilt"; }
void ota_setup_ap_start() {}
const char* ota_status() { return "Connecting..."; }
const char* ota_last_wifi_error() { return ""; }

#include "../src/embed/tpms_radio.h"
#include "../src/app/app.h"
#include <string.h>
#include <stdio.h>
extern uint32_t sim_millis();

static TpmsRadioStatus s_tpmsSt = [] {
  TpmsRadioStatus st;
  st.hwChecked = true;
  st.hwPresent = true;
  st.partnum = 0x00;
  st.version = 0x14;
  st.marcstate = 0x0D;
  st.liveRssiDbm = -97;
  st.peakRssiDbm = -54;
  st.fifoCaptures = 18;
  st.validPackets = 4;
  snprintf(st.lastSummary, sizeof(st.lastSummary), "CC1101 ready (v0x14)");
  return st;
}();
static TpmsSensorEntry s_tpmsHeard[TPMS_MAX_HEARD];
static int s_tpmsHeardN = 0;

const char* tpms_mode_name(TpmsRfMode m) {
  switch (m) {
    case TpmsRfMode::Auto315: return "Auto 315";
    case TpmsRfMode::Ford315Fsk: return "315 FSK";
    case TpmsRfMode::Schrader315Ook: return "315 OOK";
    case TpmsRfMode::Auto315_433: return "315+433";
  }
  return "?";
}
const char* tpms_corner_short(int c) {
  static const char* k[4] = {"LF", "RF", "RR", "LR"};
  return (c >= 0 && c < 4) ? k[c] : "?";
}
const char* tpms_corner_long(int c) {
  static const char* k[4] = {"Front Left", "Front Right", "Rear Right", "Rear Left"};
  return (c >= 0 && c < 4) ? k[c] : "?";
}
const char* tpms_ant_name(uint8_t a) { static const char* k[4]={"Auto","315 (1/0)","433 (1/1)","915 (0/1)"}; return k[a&3]; }
void tpms_radio_set_ant_override(uint8_t a) { s_tpmsSt.antOverride = a & 3u; }
const char* tpms_set_name(uint8_t s) { return (s & 1) ? "Winter" : "Summer"; }
bool tpms_radio_begin() { return true; }
void tpms_radio_set_scanning(bool on) { s_tpmsSt.scanning = on; }
void tpms_radio_set_bg_scan(bool on) { s_tpmsSt.bgScan = on; }
void tpms_radio_set_mode(TpmsRfMode m) {
  s_tpmsSt.mode = m;
  s_tpmsSt.activeFreqKhz = 315000;
  s_tpmsSt.activeFsk = (m != TpmsRfMode::Schrader315Ook);
}
void tpms_radio_sleep() { s_tpmsSt.scanning = false; }
void tpms_radio_poll() {}
const TpmsRadioStatus& tpms_radio_status() { return s_tpmsSt; }
int tpms_heard_count() { return s_tpmsHeardN; }
const TpmsSensorEntry* tpms_heard_get(int idx) { return (idx >= 0 && idx < s_tpmsHeardN) ? &s_tpmsHeard[idx] : nullptr; }
const TpmsSensorEntry* tpms_find_by_id(uint32_t id) {
  for (int i = 0; i < s_tpmsHeardN; i++) if (s_tpmsHeard[i].id == id) return &s_tpmsHeard[i];
  return nullptr;
}
int tpms_corner_of_id(uint32_t id) {
  if (!id) return -1;
  for (int c = 0; c < 4; c++) if (s_tpmsSt.slotIds[s_tpmsSt.activeSet][c] == id) return c;
  return -1;
}
const TpmsSensorEntry* tpms_corner_sensor(int corner) {
  if (corner < 0 || corner >= 4) return nullptr;
  uint32_t id = s_tpmsSt.slotIds[s_tpmsSt.activeSet][corner];
  if (id) return tpms_find_by_id(id);
  bool any = false;
  for (int c = 0; c < 4; c++) if (s_tpmsSt.slotIds[s_tpmsSt.activeSet][c]) any = true;
  return (!any && corner < s_tpmsHeardN) ? &s_tpmsHeard[corner] : nullptr;
}
void tpms_set_active_set(uint8_t s) { s_tpmsSt.activeSet = s & 1u; }
void tpms_assign_corner(int c, uint32_t id) {
  if (c >= 0 && c < 4) s_tpmsSt.slotIds[s_tpmsSt.activeSet][c] = id;
}
void tpms_clear_set(uint8_t s) { memset(s_tpmsSt.slotIds[s & 1u], 0, sizeof(s_tpmsSt.slotIds[0])); }
void tpms_clear_heard() { s_tpmsHeardN = 0; }
void tpms_set_units(bool kpa, bool f) { s_tpmsSt.unitKpa = kpa; s_tpmsSt.tempFahrenheit = f; }
void tpms_learn_start() { s_tpmsSt.learnStep = 0; s_tpmsSt.scanning = true; }
void tpms_learn_skip_step() { if (s_tpmsSt.learnStep >= 0 && s_tpmsSt.learnStep < 4) s_tpmsSt.learnStep++; }
void tpms_learn_stop() { s_tpmsSt.learnStep = -1; }
bool tpms_save_report(char* p, size_t cap) { if (p && cap) snprintf(p, cap, "/reports/tpms_rf_001.txt"); return true; }
static bool s_sniff=false;
void tpms_sniffer_enable(bool on){s_sniff=on;}
bool tpms_sniffer_on(){return s_sniff;}
uint32_t tpms_sniffer_count(){return 0;}
bool tpms_sniffer_clear(){return true;}
int tpms_copy_raw_burst(uint16_t*,int,int* r,uint16_t* h,bool* f){if(r)*r=-99;if(h)*h=52;if(f)*f=true;return 0;}
void tpms_inject_demo_tires() {
  static const struct { uint32_t id; float psi; int tempC; int rssi; uint8_t flags; bool inv; } kDemo[4] = {
      {0x0A3F91C1u, 35.0f, 18, -54, 0x02, false},
      {0x0A3F92D8u, 34.75f, 19, -58, 0x02, true},
      {0x0A3F9412u, 32.5f, 17, -63, 0x02, false},
      {0x0A3F98E7u, 24.5f, 16, -61, 0x08, true},
  };
  s_tpmsHeardN = 0;
  uint8_t raw[32];
  for (int i = 0; i < 4; i++) {
    size_t n = tpms_encode_ford_test_frame(kDemo[i].id, kDemo[i].psi, kDemo[i].tempC, kDemo[i].flags,
                                           kDemo[i].inv, (uint8_t)(i & 3), raw, sizeof(raw));
    TpmsPacket pkt;
    if (tpms_decode_bitstream(raw, n, true, pkt)) {
      TpmsSensorEntry& e = s_tpmsHeard[s_tpmsHeardN++];
      e.used = true; e.id = pkt.id; e.idHexDigits = pkt.idHexDigits; e.proto = pkt.proto;
      e.psi = pkt.psi; e.kpa = pkt.kpa; e.tempC = pkt.tempC;
      e.rssiDbm = kDemo[i].rssi; e.freqKhz = 315000; e.flags = pkt.flags;
      e.learn = pkt.learn; e.moving = pkt.moving; e.count = 3; e.lastMs = sim_millis();
      memcpy(e.raw, pkt.raw, pkt.rawLen); e.rawLen = pkt.rawLen; e.simulated = true;
      s_tpmsSt.slotIds[s_tpmsSt.activeSet][i] = pkt.id;
    }
  }
  ui_refresh();
}
