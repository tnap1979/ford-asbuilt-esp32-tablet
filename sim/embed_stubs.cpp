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
