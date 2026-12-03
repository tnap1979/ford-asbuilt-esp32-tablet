// CC1101 TPMS receiver & 4-corner sensor manager for the LilyGO T-Embed CC1101.
// Shares SPI2_HOST with ST7789 and microSD via ESP-IDF spi_master (never Arduino SPI).
// Strictly passive RX only — never transmits.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "tpms_decode.h"

enum class TpmsRfMode : uint8_t {
  Ford315Fsk = 0,      // 315.00 MHz 2-FSK 19.24 kBaud (2017 Fusion Sport OEM TPMS-35 / F2GT-1A180-AB)
  Ford433Fsk = 1,      // 433.92 MHz 2-FSK 19.24 kBaud (EU / import Ford & PMV)
  Schrader315Ook = 2,  // 315.00 MHz ASK/OOK 8.18 kBaud (Schrader EG53MA4 / SMD3MA4 / MRXGG4)
  AutoScan = 3,        // Hops 315 FSK -> 315 OOK -> 433 FSK -> 433 OOK
};

// Standard Ford TPMS corner order: 0 = LF, 1 = RF, 2 = RR, 3 = LR.
static constexpr int TPMS_CORNERS = 4;
static constexpr int TPMS_MAX_HEARD = 12;
static constexpr int TPMS_SETS = 2;   // 0 = Summer set, 1 = Winter set

struct TpmsSensorEntry {
  bool used = false;
  uint32_t id = 0;
  uint8_t idHexDigits = 8;
  TpmsProto proto = TpmsProto::None;
  float psi = 0.0f;
  float kpa = 0.0f;
  float tempC = 0.0f;
  int rssiDbm = -128;
  uint32_t freqKhz = 315000;
  uint8_t flags = 0;
  bool batteryLow = false;
  bool moving = false;
  bool learn = false;
  uint32_t count = 0;
  uint32_t lastMs = 0;       // millis() when last received
  uint8_t raw[10] = {0};
  uint8_t rawLen = 0;
  bool simulated = false;    // true if injected by bench self-test
};

struct TpmsRadioStatus {
  bool hwChecked = false;
  bool hwPresent = false;    // CC1101 answered on SPI2 (VERSION == 0x14 or 0x04)
  uint8_t partnum = 0;
  uint8_t version = 0;
  uint8_t marcstate = 0;
  bool scanning = false;
  bool bgScan = false;       // keep listening when leaving the TPMS screen
  TpmsRfMode mode = TpmsRfMode::Ford315Fsk;
  uint32_t activeFreqKhz = 315000;
  bool activeFsk = true;
  int liveRssiDbm = -110;
  int peakRssiDbm = -120;
  uint32_t fifoCaptures = 0; // raw sync captures inspected
  uint32_t validPackets = 0; // checksum/CRC-verified TPMS packets decoded
  uint8_t activeSet = 0;     // 0 = Summer, 1 = Winter
  bool tempFahrenheit = false;
  bool unitKpa = false;
  // Walk-around learn state: -1 = off, 0=LF, 1=RF, 2=RR, 3=LR, 4=complete
  int8_t learnStep = -1;
  uint32_t slotIds[TPMS_SETS][TPMS_CORNERS] = {{0}};
  char lastSummary[72] = "";
};

const char* tpms_mode_name(TpmsRfMode m);
const char* tpms_corner_short(int corner);   // "LF", "RF", "RR", "LR"
const char* tpms_corner_long(int corner);    // "Front Left", "Front Right", "Rear Right", "Rear Left"
const char* tpms_set_name(uint8_t setIdx);   // "Summer", "Winter"

bool tpms_radio_begin();
void tpms_radio_set_scanning(bool on);
void tpms_radio_set_bg_scan(bool on);
void tpms_radio_set_mode(TpmsRfMode m);
void tpms_radio_sleep();                     // power down CC1101 (e.g. before OTA flash or ship-mode)
void tpms_radio_poll();                      // call from main loop()

const TpmsRadioStatus& tpms_radio_status();
int tpms_heard_count();
const TpmsSensorEntry* tpms_heard_get(int idx);
const TpmsSensorEntry* tpms_find_by_id(uint32_t id);
const TpmsSensorEntry* tpms_corner_sensor(int corner);  // returns live data if heard, or nullptr
int tpms_corner_of_id(uint32_t id);                     // 0..3 if assigned in activeSet, else -1

// Tire set & assignment management (persisted in NVS + mirrored to SD).
void tpms_set_active_set(uint8_t setIdx);
void tpms_assign_corner(int corner, uint32_t id);
void tpms_clear_set(uint8_t setIdx);
void tpms_clear_heard();
void tpms_set_units(bool kpa, bool fahrenheit);

// Walk-around 4-corner learning wizard (LF -> RF -> RR -> LR).
void tpms_learn_start();
void tpms_learn_skip_step();
void tpms_learn_stop();

// Save human-readable TPMS snapshot report to SD (/reports/tpms_rf_NNN.txt).
bool tpms_save_report(char* pathOut, size_t cap);

// Bench self-test: encodes 4 genuine Ford FSK Manchester bitstreams and feeds them through
// the real bit-level decoder so the full pipeline + UI can be verified indoors on the bench.
void tpms_inject_demo_tires();