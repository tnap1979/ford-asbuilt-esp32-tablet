// CC1101 Continuous Async TPMS receiver & 4-corner sensor manager for LilyGO T-Embed CC1101.
// Uses CC1101 Async Serial Mode (PKTCTRL0=0x32, continuous RX with 0 ms blind time) +
// Hardware Carrier Sense on GDO2 (GPIO 38) + IRAM edge-timestamp capture on GDO0 (GPIO 3).
// Shares SPI2_HOST safely with ST7789 and microSD via ESP-IDF spi_master.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "tpms_decode.h"

enum class TpmsRfMode : uint8_t {
  Auto315 = 0,         // DEFAULT: 315.00 MHz fast dual FSK + OOK (catches ALL North American Ford & winter sensors!)
  Ford315Fsk = 1,      // 315.00 MHz 100% continuous 2-FSK (OEM TPMS-35 / F2GT-1A180-AB / Continental / Autel)
  Schrader315Ook = 2,  // 315.00 MHz 100% continuous ASK/OOK (Schrader DE8T / EG53MA4 / SMD3MA4 / MRXGG4)
  Auto315_433 = 3,     // Sweeps 315 FSK -> 315 OOK -> 433.92 FSK -> 433.92 OOK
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
  uint32_t lastMs = 0;
  uint8_t raw[10] = {0};
  uint8_t rawLen = 0;
  bool simulated = false;
};

struct TpmsRadioStatus {
  bool hwChecked = false;
  bool hwPresent = false;      // CC1101 answered on SPI2 (VERSION == 0x14 or 0x04)
  uint8_t partnum = 0;
  uint8_t version = 0;
  uint8_t marcstate = 0;
  bool scanning = false;
  bool bgScan = false;
  TpmsRfMode mode = TpmsRfMode::Auto315;
  uint8_t antOverride = 0;     // 0=Auto by freq, 1=Force 315(1/0), 2=Force 433(1/1), 3=Force 915(0/1)
  uint32_t activeFreqKhz = 315000;
  bool activeFsk = true;
  int liveRssiDbm = -110;
  int peakRssiDbm = -120;
  uint32_t fifoCaptures = 0;   // total Carrier-Sense RF bursts captured
  uint32_t validPackets = 0;   // checksum/CRC-verified TPMS packets decoded
  uint16_t lastPulseCount = 0; // pulses in last RF burst
  uint16_t lastHalfBitUs = 0;  // measured half-bit width (us) of last RF burst
  uint8_t activeSet = 0;       // 0 = Summer, 1 = Winter
  bool tempFahrenheit = false;
  bool unitKpa = false;
  int8_t learnStep = -1;       // -1 = off, 0=LF, 1=RF, 2=RR, 3=LR, 4=complete
  uint32_t slotIds[TPMS_SETS][TPMS_CORNERS] = {{0}};
  char lastSummary[76] = "";
};

const char* tpms_mode_name(TpmsRfMode m);
const char* tpms_ant_name(uint8_t antOverride);
const char* tpms_corner_short(int corner);
const char* tpms_corner_long(int corner);
const char* tpms_set_name(uint8_t setIdx);

bool tpms_radio_begin();
void tpms_radio_set_scanning(bool on);
void tpms_radio_set_bg_scan(bool on);
void tpms_radio_set_mode(TpmsRfMode m);
void tpms_radio_set_ant_override(uint8_t ant);
void tpms_radio_sleep();
void tpms_radio_poll();

const TpmsRadioStatus& tpms_radio_status();
int tpms_heard_count();
const TpmsSensorEntry* tpms_heard_get(int idx);
const TpmsSensorEntry* tpms_find_by_id(uint32_t id);
const TpmsSensorEntry* tpms_corner_sensor(int corner);
int tpms_corner_of_id(uint32_t id);

void tpms_set_active_set(uint8_t setIdx);
void tpms_assign_corner(int corner, uint32_t id);
void tpms_clear_set(uint8_t setIdx);
void tpms_clear_heard();
void tpms_set_units(bool kpa, bool fahrenheit);

void tpms_learn_start();
void tpms_learn_skip_step();
void tpms_learn_stop();

bool tpms_save_report(char* pathOut, size_t cap);
void tpms_inject_demo_tires();
// Diagnostic raw-burst readout (last strong unrecognized burst) for protocol RE.
int tpms_copy_raw_burst(uint16_t* out, int cap, int* rssi, uint16_t* halfUs, bool* isFsk);
void tpms_sniffer_enable(bool on);   // auto-log strong unrecognized bursts to SD
bool tpms_sniffer_on();
uint32_t tpms_sniffer_count();
bool tpms_sniffer_clear();  // erase /tpms/sniff.csv and reset the session counter
