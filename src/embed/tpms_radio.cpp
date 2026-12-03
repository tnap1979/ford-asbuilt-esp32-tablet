#include "tpms_radio.h"
#include "../app/app.h"
#include "../app/fab_log.h"
#include "../tablet/hal.h"
#include "board_tembed.h"
#include "embed.h"
#include <Arduino.h>
#include <Preferences.h>
#include <stdio.h>
#include <string.h>
#include "driver/spi_master.h"
#include "esp_attr.h"

// ---- CC1101 registers & strobes (TI SWRS061I) ----------------------------------------
#define CC_IOCFG2   0x00
#define CC_IOCFG0   0x02
#define CC_FIFOTHR  0x03
#define CC_SYNC1    0x04
#define CC_SYNC0    0x05
#define CC_PKTLEN   0x06
#define CC_PKTCTRL1 0x07
#define CC_PKTCTRL0 0x08
#define CC_FSCTRL1  0x0B
#define CC_FSCTRL0  0x0C
#define CC_FREQ2    0x0D
#define CC_FREQ1    0x0E
#define CC_FREQ0    0x0F
#define CC_MDMCFG4  0x10
#define CC_MDMCFG3  0x11
#define CC_MDMCFG2  0x12
#define CC_MDMCFG1  0x13
#define CC_MDMCFG0  0x14
#define CC_DEVIATN  0x15
#define CC_MCSM1    0x17
#define CC_MCSM0    0x18
#define CC_FOCCFG   0x19
#define CC_BSCFG    0x1A
#define CC_AGCCTRL2 0x1B
#define CC_AGCCTRL1 0x1C
#define CC_AGCCTRL0 0x1D
#define CC_FREND1   0x21
#define CC_FREND0   0x22
#define CC_FSCAL3   0x23
#define CC_FSCAL2   0x24
#define CC_FSCAL1   0x25
#define CC_FSCAL0   0x26
#define CC_TEST2    0x2C
#define CC_TEST1    0x2D
#define CC_TEST0    0x2E
#define CC_PATABLE  0x3E
#define CC_FIFO     0x3F

// Command strobes
#define CC_SRES     0x30
#define CC_SRX      0x34
#define CC_SIDLE    0x36
#define CC_SPWD     0x39
#define CC_SFRX     0x3A

// Status registers (read with burst bit 0xC0)
#define CC_PARTNUM   0x30
#define CC_VERSION   0x31
#define CC_RSSI      0x34
#define CC_MARCSTATE 0x35
#define CC_PKTSTATUS 0x38
#define CC_RXBYTES   0x3B

static constexpr uint8_t CAPTURE_LEN = 28;   // 224 raw half-bits per capture (> 160 needed for longest frame)

static spi_device_handle_t s_spi = nullptr;
static WORD_ALIGNED_ATTR DRAM_ATTR uint8_t s_txBuf[68];
static WORD_ALIGNED_ATTR DRAM_ATTR uint8_t s_rxBuf[68];

static TpmsRadioStatus s_st;
static TpmsSensorEntry s_heard[TPMS_MAX_HEARD];
static int s_heardCount = 0;
static uint8_t s_hopIdx = 0;
static uint32_t s_lastHopMs = 0;
static uint32_t s_lastRssiMs = 0;
static bool s_prefsLoaded = false;

const char* tpms_mode_name(TpmsRfMode m) {
  switch (m) {
    case TpmsRfMode::Ford315Fsk: return "Ford 315 FSK";
    case TpmsRfMode::Ford433Fsk: return "Ford 433 FSK";
    case TpmsRfMode::Schrader315Ook: return "Schrader 315 OOK";
    case TpmsRfMode::AutoScan: return "Auto 315/433";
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

const char* tpms_set_name(uint8_t s) { return (s & 1) ? "Winter" : "Summer"; }

// ---- Low-level SPI2 helpers (ESP-IDF spi_master, queued safely alongside ST7789 & SD) ----
static uint8_t cc_strobe(uint8_t cmd) {
  if (!s_spi) return 0xFF;
  spi_transaction_t t = {};
  t.flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA;
  t.length = 8;
  t.tx_data[0] = cmd;
  if (spi_device_transmit(s_spi, &t) != ESP_OK) return 0xFF;
  return t.rx_data[0];
}

static void cc_write_reg(uint8_t reg, uint8_t val) {
  if (!s_spi) return;
  spi_transaction_t t = {};
  t.flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA;
  t.length = 16;
  t.tx_data[0] = reg & 0x3Fu;
  t.tx_data[1] = val;
  spi_device_transmit(s_spi, &t);
}

static uint8_t cc_read_status(uint8_t reg) {
  if (!s_spi) return 0;
  spi_transaction_t t = {};
  t.flags = SPI_TRANS_USE_TXDATA | SPI_TRANS_USE_RXDATA;
  t.length = 16;
  t.tx_data[0] = (uint8_t)(reg | 0xC0u);
  t.tx_data[1] = 0;
  if (spi_device_transmit(s_spi, &t) != ESP_OK) return 0;
  return t.rx_data[1];
}

static bool cc_read_burst(uint8_t reg, uint8_t* out, size_t n) {
  if (!s_spi || n == 0 || n > 64) return false;
  memset(s_txBuf, 0, n + 1);
  s_txBuf[0] = (uint8_t)(reg | 0xC0u);
  spi_transaction_t t = {};
  t.length = (n + 1) * 8;
  t.tx_buffer = s_txBuf;
  t.rx_buffer = s_rxBuf;
  if (spi_device_transmit(s_spi, &t) != ESP_OK) return false;
  memcpy(out, s_rxBuf + 1, n);
  return true;
}

static int rssi_raw_to_dbm(uint8_t raw) {
  int d = (raw >= 128) ? ((int)raw - 256) / 2 - 74 : (int)raw / 2 - 74;
  return d;
}

// ---- LilyGO T-Embed CC1101 RF antenna matching network switch ------------------------
// Per LilyGO T-Embed-CC1101 schematic & utilities.h:
//   315 MHz:     SW1 (GPIO 47) = 1, SW0 (GPIO 48) = 0
//   433.92 MHz:  SW1 (GPIO 47) = 1, SW0 (GPIO 48) = 1
//   868/915 MHz: SW1 (GPIO 47) = 0, SW0 (GPIO 48) = 1
static void set_rf_switch(uint32_t freqKhz) {
  if (freqKhz < 380000) {
    digitalWrite(CC1101_SW1, HIGH);
    digitalWrite(CC1101_SW0, LOW);
  } else if (freqKhz < 600000) {
    digitalWrite(CC1101_SW1, HIGH);
    digitalWrite(CC1101_SW0, HIGH);
  } else {
    digitalWrite(CC1101_SW1, LOW);
    digitalWrite(CC1101_SW0, HIGH);
  }
}

static void apply_rf_profile(uint32_t freqKhz, bool isFsk) {
  if (!s_st.hwPresent) return;
  cc_strobe(CC_SIDLE);
  cc_strobe(CC_SFRX);
  set_rf_switch(freqKhz);

  // GDO2 (GPIO 38): 0x01 = asserts HIGH when RX FIFO >= FIFOTHR (28 bytes ready!).
  // GDO0 (GPIO 3):  0x0E = Carrier Sense (instant GPIO check during auto-hop).
  cc_write_reg(CC_IOCFG2, 0x01);
  cc_write_reg(CC_IOCFG0, 0x0E);
  cc_write_reg(CC_FIFOTHR, 0x46);    // ADC_RETENTION=1, RX FIFO threshold = 28 bytes
  cc_write_reg(CC_SYNC1, 0x55);      // Alternating preamble sync (matches both 55..56 and 1-bit-shifted AA..A9!)
  cc_write_reg(CC_SYNC0, 0x55);
  cc_write_reg(CC_PKTLEN, CAPTURE_LEN);
  cc_write_reg(CC_PKTCTRL1, 0x04);   // Append RSSI + LQI status bytes
  cc_write_reg(CC_PKTCTRL0, 0x00);   // Fixed packet length, CRC off, whitening off

  // Frequency word (26.000 MHz crystal)
  if (freqKhz == 315000) {
    cc_write_reg(CC_FREQ2, 0x0C);
    cc_write_reg(CC_FREQ1, 0x1D);
    cc_write_reg(CC_FREQ0, 0x85);    // 315.000 MHz
  } else {
    cc_write_reg(CC_FREQ2, 0x10);
    cc_write_reg(CC_FREQ1, 0xB0);
    cc_write_reg(CC_FREQ0, 0x76);    // 433.920 MHz
  }

  cc_write_reg(CC_FSCTRL1, 0x06);    // IF = 152.3 kHz
  cc_write_reg(CC_FSCTRL0, 0x00);

  if (isFsk) {
    // 2-FSK, 19.24 kBaud (51.97 us half-bit), RX BW = 135.4 kHz, Dev = +-25.4 kHz
    cc_write_reg(CC_MDMCFG4, 0xA9);  // CHANBW_E=2, CHANBW_M=2 (135 kHz), DRATE_E=9
    cc_write_reg(CC_MDMCFG3, 0x84);  // DRATE_M=132 -> 19.241 kBaud
    cc_write_reg(CC_MDMCFG2, 0x02);  // 2-FSK, MANCHESTER_EN=0 (software), 16/16 sync word bits
    cc_write_reg(CC_DEVIATN, 0x40);  // +-25.39 kHz deviation
    cc_write_reg(CC_FOCCFG, 0x16);   // FOC +-BW/4 pre-sync, +-BW/8 post-sync (handles cold tire drift)
    cc_write_reg(CC_BSCFG, 0x6C);
    cc_write_reg(CC_AGCCTRL2, 0x43);
    cc_write_reg(CC_AGCCTRL1, 0x40);
    cc_write_reg(CC_AGCCTRL0, 0x91);
    cc_write_reg(CC_FREND1, 0x56);
    cc_write_reg(CC_FREND0, 0x10);
  } else {
    // ASK/OOK, 8.18 kBaud (122.2 us half-bit), RX BW = 162.5 kHz (TI DN022 OOK settings)
    cc_write_reg(CC_MDMCFG4, 0x98);  // CHANBW_E=2, CHANBW_M=1 (162.5 kHz), DRATE_E=8
    cc_write_reg(CC_MDMCFG3, 0x4A);  // DRATE_M=74 -> 8.182 kBaud
    cc_write_reg(CC_MDMCFG2, 0x32);  // ASK/OOK, MANCHESTER_EN=0, 16/16 sync word bits
    cc_write_reg(CC_DEVIATN, 0x00);
    cc_write_reg(CC_FOCCFG, 0x14);
    cc_write_reg(CC_BSCFG, 0x6C);
    cc_write_reg(CC_AGCCTRL2, 0x07); // MAGN_TARGET 42 dB for OOK
    cc_write_reg(CC_AGCCTRL1, 0x00);
    cc_write_reg(CC_AGCCTRL0, 0x91); // OOK decision boundary 8 dB
    cc_write_reg(CC_FREND1, 0x56);
    cc_write_reg(CC_FREND0, 0x11);
  }

  cc_write_reg(CC_MDMCFG1, 0x22);
  cc_write_reg(CC_MDMCFG0, 0xF8);
  cc_write_reg(CC_MCSM1, 0x00);      // Return to IDLE after 28-byte packet so FIFO never Corrupts
  cc_write_reg(CC_MCSM0, 0x18);      // Auto-calibrate synthesizer when going IDLE -> RX
  cc_write_reg(CC_FSCAL3, 0xE9);
  cc_write_reg(CC_FSCAL2, 0x2A);
  cc_write_reg(CC_FSCAL1, 0x00);
  cc_write_reg(CC_FSCAL0, 0x1F);
  cc_write_reg(CC_TEST2, 0x81);
  cc_write_reg(CC_TEST1, 0x35);
  cc_write_reg(CC_TEST0, 0x09);

  s_st.activeFreqKhz = freqKhz;
  s_st.activeFsk = isFsk;
  cc_strobe(CC_SRX);
}

static void apply_current_mode() {
  switch (s_st.mode) {
    case TpmsRfMode::Ford315Fsk: apply_rf_profile(315000, true); break;
    case TpmsRfMode::Ford433Fsk: apply_rf_profile(433920, true); break;
    case TpmsRfMode::Schrader315Ook: apply_rf_profile(315000, false); break;
    case TpmsRfMode::AutoScan: {
      static const uint32_t kFreq[4] = {315000, 315000, 433920, 433920};
      static const bool kFsk[4] = {true, false, true, false};
      apply_rf_profile(kFreq[s_hopIdx & 3], kFsk[s_hopIdx & 3]);
      s_lastHopMs = millis();
      break;
    }
  }
}

// ---- Persistence (NVS + SD mirror) ---------------------------------------------------
static void save_prefs() {
  Preferences p;
  if (p.begin("tpmsrf", false)) {
    p.putUChar("mode", (uint8_t)s_st.mode);
    p.putUChar("set", s_st.activeSet);
    p.putBool("bg", s_st.bgScan);
    p.putBool("kpa", s_st.unitKpa);
    p.putBool("degf", s_st.tempFahrenheit);
    p.putBytes("slots", s_st.slotIds, sizeof(s_st.slotIds));
    p.end();
  }
  if (plat_sd_present()) {
    char txt[384];
    int o = snprintf(txt, sizeof(txt), "# FAB Portable TPMS RF Learned Sensor Sets\nactive_set=%s\n",
                     tpms_set_name(s_st.activeSet));
    for (int s = 0; s < TPMS_SETS; s++) {
      o += snprintf(txt + o, sizeof(txt) - o, "[%s]\n", tpms_set_name((uint8_t)s));
      for (int c = 0; c < TPMS_CORNERS; c++)
        o += snprintf(txt + o, sizeof(txt) - o, "%s=%08lX\n", tpms_corner_short(c), (unsigned long)s_st.slotIds[s][c]);
    }
    plat_write_sd("/config/tpms_rf.txt", txt, strlen(txt));
  }
}

static void load_prefs() {
  if (s_prefsLoaded) return;
  s_prefsLoaded = true;
  Preferences p;
  if (p.begin("tpmsrf", true)) {
    uint8_t m = p.getUChar("mode", 0);
    s_st.mode = (m <= 3) ? (TpmsRfMode)m : TpmsRfMode::Ford315Fsk;
    s_st.activeSet = p.getUChar("set", 0) & 1u;
    s_st.bgScan = p.getBool("bg", false);
    s_st.unitKpa = p.getBool("kpa", false);
    s_st.tempFahrenheit = p.getBool("degf", false);
    if (p.getBytesLength("slots") == sizeof(s_st.slotIds))
      p.getBytes("slots", s_st.slotIds, sizeof(s_st.slotIds));
    p.end();
  }
}

bool tpms_radio_begin() {
  load_prefs();
  if (s_st.hwChecked) return s_st.hwPresent;
  s_st.hwChecked = true;

  pinMode(CC1101_SW0, OUTPUT);
  pinMode(CC1101_SW1, OUTPUT);
  pinMode(CC1101_GDO0, INPUT);
  pinMode(CC1101_GDO2, INPUT);
  set_rf_switch(315000);

  if (!embed_spi_begin()) {
    LOGW("TPMS", "SPI2 bus unavailable");
    return false;
  }

  spi_device_interface_config_t dc = {};
  dc.clock_speed_hz = 4 * 1000 * 1000;   // 4 MHz (well within CC1101's 6.5 MHz burst max)
  dc.mode = 0;
  dc.spics_io_num = CC1101_CS;
  dc.queue_size = 2;
  dc.cs_ena_pretrans = 2;
  dc.cs_ena_posttrans = 1;
  if (spi_bus_add_device(EMBED_SPI_HOST, &dc, &s_spi) != ESP_OK) {
    s_spi = nullptr;
    LOGW("TPMS", "spi_bus_add_device failed");
    return false;
  }

  // Wake & reset CC1101
  cc_strobe(CC_SIDLE);
  delay(1);
  cc_strobe(CC_SRES);
  delay(3);
  cc_strobe(CC_SIDLE);
  delay(1);

  s_st.partnum = cc_read_status(CC_PARTNUM);
  s_st.version = cc_read_status(CC_VERSION);
  // Genuine TI CC1101 reports PARTNUM=0x00 and VERSION=0x14 (or 0x04 / 0x03 on older silicon).
  s_st.hwPresent = (s_st.version == 0x14 || s_st.version == 0x04 || s_st.version == 0x03) && s_st.version != 0xFF;
  LOGI("TPMS", "CC1101 %s (part=0x%02X ver=0x%02X)", s_st.hwPresent ? "READY" : "NOT FOUND",
       s_st.partnum, s_st.version);

  if (!s_st.hwPresent) {
    snprintf(s_st.lastSummary, sizeof(s_st.lastSummary), "CC1101 not detected (ver 0x%02X)", s_st.version);
    return false;
  }
  snprintf(s_st.lastSummary, sizeof(s_st.lastSummary), "CC1101 ready (v0x%02X) - waiting for tires", s_st.version);
  if (s_st.bgScan) tpms_radio_set_scanning(true);
  else cc_strobe(CC_SPWD);
  return true;
}

void tpms_radio_set_scanning(bool on) {
  if (!s_st.hwChecked) tpms_radio_begin();
  if (!s_st.hwPresent) { s_st.scanning = false; return; }
  if (on == s_st.scanning) return;
  s_st.scanning = on;
  if (on) {
    s_st.peakRssiDbm = -120;
    apply_current_mode();
    LOGI("TPMS", "RX started (%s, %lu kHz)", tpms_mode_name(s_st.mode), (unsigned long)s_st.activeFreqKhz);
  } else {
    cc_strobe(CC_SIDLE);
    cc_strobe(CC_SFRX);
    cc_strobe(CC_SPWD);
    LOGI("TPMS", "RX stopped (CC1101 sleep)");
  }
}

void tpms_radio_set_bg_scan(bool on) {
  s_st.bgScan = on;
  save_prefs();
}

void tpms_radio_set_mode(TpmsRfMode m) {
  s_st.mode = m;
  s_hopIdx = 0;
  save_prefs();
  if (s_st.scanning) apply_current_mode();
}

void tpms_radio_sleep() {
  if (s_st.hwPresent && s_spi) {
    s_st.scanning = false;
    cc_strobe(CC_SIDLE);
    cc_strobe(CC_SPWD);
  }
}

static void record_packet(const TpmsPacket& pkt, bool simulated) {
  // Upsert into s_heard[]
  int slot = -1;
  for (int i = 0; i < s_heardCount; i++) {
    if (s_heard[i].used && s_heard[i].id == pkt.id) { slot = i; break; }
  }
  if (slot < 0) {
    if (s_heardCount < TPMS_MAX_HEARD) {
      slot = s_heardCount++;
    } else {
      // Evict oldest unassigned entry
      uint32_t oldestAge = 0;
      slot = TPMS_MAX_HEARD - 1;
      const uint32_t now = millis();
      for (int i = 0; i < TPMS_MAX_HEARD; i++) {
        if (tpms_corner_of_id(s_heard[i].id) >= 0) continue;
        uint32_t age = now - s_heard[i].lastMs;
        if (age >= oldestAge) { oldestAge = age; slot = i; }
      }
    }
    s_heard[slot] = TpmsSensorEntry{};
  }

  TpmsSensorEntry& e = s_heard[slot];
  e.used = true;
  e.id = pkt.id;
  e.idHexDigits = pkt.idHexDigits;
  e.proto = pkt.proto;
  e.psi = pkt.psi;
  e.kpa = pkt.kpa;
  e.tempC = pkt.tempC;
  e.rssiDbm = pkt.rssiDbm;
  e.freqKhz = pkt.freqKhz;
  e.flags = pkt.flags;
  e.batteryLow = pkt.batteryLow;
  e.moving = pkt.moving;
  e.learn = pkt.learn;
  e.count++;
  e.lastMs = millis();
  memcpy(e.raw, pkt.raw, pkt.rawLen);
  e.rawLen = pkt.rawLen;
  e.simulated = simulated;

  if (!simulated) s_st.validPackets++;

  snprintf(s_st.lastSummary, sizeof(s_st.lastSummary), "%0*lX  %.1f psi  %.0fC  %ddBm (%s)",
           (int)e.idHexDigits, (unsigned long)e.id, e.psi, e.tempC, e.rssiDbm, tpms_proto_name(e.proto));
  LOGI("TPMS", "RX %s id=%0*lX %.2f psi (%.1f kPa) %.1f C rssi=%d dBm flags=0x%02X%s%s",
       tpms_proto_name(e.proto), (int)e.idHexDigits, (unsigned long)e.id, e.psi, e.kpa, e.tempC,
       e.rssiDbm, e.flags, e.learn ? " LEARN" : "", simulated ? " [SIM]" : "");

  motion_note_activity();

  // Walk-around 4-corner learn wizard!
  if (s_st.learnStep >= 0 && s_st.learnStep < 4 && !simulated) {
    bool dupEarlier = false;
    for (int c = 0; c < s_st.learnStep; c++)
      if (s_st.slotIds[s_st.activeSet][c] == e.id) dupEarlier = true;
    // Accept when close/strong (rssi >= -82 dBm) or learn-triggered, and not a duplicate of an earlier wheel
    if (!dupEarlier && (e.learn || e.rssiDbm >= -85)) {
      const int c = s_st.learnStep;
      s_st.slotIds[s_st.activeSet][c] = e.id;
      s_st.learnStep++;
      save_prefs();
      beep((uint16_t)(2200 + c * 350), 80);
      leds_status(60, 220, 110, 0);
      char msg[72];
      snprintf(msg, sizeof(msg), "Learned %s: %0*lX (%.1f psi)",
               tpms_corner_short(c), (int)e.idHexDigits, (unsigned long)e.id, e.psi);
      ui_toast(msg, false);
      ui_refresh();
      return;
    }
  }

  beep(2650, 30);
  ui_refresh();
}

void tpms_radio_poll() {
  if (!s_st.scanning || !s_st.hwPresent || !s_spi) return;
  const uint32_t now = millis();

  // 1. Check if a 28-byte raw preamble-synced capture is waiting in CC1101 RX FIFO.
  // Fast check: GDO2 (GPIO 38) goes HIGH when RX FIFO >= 28 bytes, or check every 80 ms via SPI.
  const bool gdoReady = digitalRead(CC1101_GDO2) == HIGH;
  if (gdoReady || (now - s_lastRssiMs >= 80)) {
    s_lastRssiMs = now;
    uint8_t rxBytes = cc_read_status(CC_RXBYTES);

    if (rxBytes & 0x80u) {
      // RX FIFO overflow -> flush & restart RX
      cc_strobe(CC_SIDLE);
      cc_strobe(CC_SFRX);
      cc_strobe(CC_SRX);
      return;
    }

    const uint8_t avail = rxBytes & 0x7Fu;
    if (avail >= CAPTURE_LEN) {
      const uint8_t toRead = avail > 60 ? 60 : avail;
      uint8_t fifo[62];
      if (cc_read_burst(CC_FIFO, fifo, toRead)) {
        // When PKTCTRL1.APPEND_STATUS=1 and PKTLEN=28, CC1101 appends [RSSI, LQI] at bytes 28..29.
        int pktRssi = s_st.liveRssiDbm;
        uint8_t dataBytes = toRead;
        if (toRead >= CAPTURE_LEN + 2) {
          pktRssi = rssi_raw_to_dbm(fifo[CAPTURE_LEN]);
          dataBytes = CAPTURE_LEN;
        }
        // Immediately re-arm RX so back-to-back tire bursts (sensors repeat 3-6 frames per wake!) are caught
        cc_strobe(CC_SIDLE);
        cc_strobe(CC_SFRX);
        cc_strobe(CC_SRX);

        s_st.fifoCaptures++;
        // Prepend the matched 0x55, 0x55 sync word so both normal (55 56) and 1-bit-shifted
        // inverted (AA A9) sync headers are 100% intact for tpms_decode_bitstream!
        uint8_t raw[64];
        raw[0] = 0x55;
        raw[1] = 0x55;
        memcpy(raw + 2, fifo, dataBytes);

        TpmsPacket pkt;
        if (tpms_decode_bitstream(raw, (size_t)dataBytes + 2, s_st.activeFsk, pkt)) {
          pkt.rssiDbm = pktRssi;
          pkt.freqKhz = s_st.activeFreqKhz;
          record_packet(pkt, false);
        }
      } else {
        cc_strobe(CC_SIDLE);
        cc_strobe(CC_SFRX);
        cc_strobe(CC_SRX);
      }
      return;
    }

    // Update live RSSI & verify CC1101 is still in RX state
    s_st.marcstate = cc_read_status(CC_MARCSTATE) & 0x1Fu;
    if (s_st.marcstate == 0x0D) {   // 0x0D = RX
      int r = rssi_raw_to_dbm(cc_read_status(CC_RSSI));
      s_st.liveRssiDbm = r;
      if (r > s_st.peakRssiDbm) s_st.peakRssiDbm = r;
    } else if (s_st.marcstate == 0x01 || s_st.marcstate == 0x11) {   // IDLE or RXFIFO_OVERFLOW
      cc_strobe(CC_SIDLE);
      cc_strobe(CC_SFRX);
      cc_strobe(CC_SRX);
    }
  }

  // 2. AutoScan channel/modulation hopper (350 ms dwell; holds longer if Carrier Sense GDO0 is active)
  if (s_st.mode == TpmsRfMode::AutoScan && (now - s_lastHopMs >= 350)) {
    const bool carrierActive = digitalRead(CC1101_GDO0) == HIGH;
    if (!carrierActive || (now - s_lastHopMs >= 800)) {
      s_hopIdx = (uint8_t)((s_hopIdx + 1) & 3u);
      apply_current_mode();
    }
  }
}

const TpmsRadioStatus& tpms_radio_status() { return s_st; }
int tpms_heard_count() { return s_heardCount; }
const TpmsSensorEntry* tpms_heard_get(int idx) {
  return (idx >= 0 && idx < s_heardCount && s_heard[idx].used) ? &s_heard[idx] : nullptr;
}

const TpmsSensorEntry* tpms_find_by_id(uint32_t id) {
  if (!id) return nullptr;
  for (int i = 0; i < s_heardCount; i++)
    if (s_heard[i].used && s_heard[i].id == id) return &s_heard[i];
  return nullptr;
}

int tpms_corner_of_id(uint32_t id) {
  if (!id) return -1;
  for (int c = 0; c < TPMS_CORNERS; c++)
    if (s_st.slotIds[s_st.activeSet][c] == id) return c;
  return -1;
}

const TpmsSensorEntry* tpms_corner_sensor(int corner) {
  if (corner < 0 || corner >= TPMS_CORNERS) return nullptr;
  uint32_t id = s_st.slotIds[s_st.activeSet][corner];
  if (id) return tpms_find_by_id(id);
  // If no sensor IDs have been assigned to any corner in this set yet, auto-preview the first 4 heard sensors!
  bool anyAssigned = false;
  for (int c = 0; c < TPMS_CORNERS; c++)
    if (s_st.slotIds[s_st.activeSet][c] != 0) anyAssigned = true;
  if (!anyAssigned && corner < s_heardCount) return &s_heard[corner];
  return nullptr;
}

void tpms_set_active_set(uint8_t setIdx) {
  s_st.activeSet = setIdx & 1u;
  save_prefs();
}

void tpms_assign_corner(int corner, uint32_t id) {
  if (corner < 0 || corner >= TPMS_CORNERS) return;
  // Remove duplicate if this ID was on another corner in the same set
  for (int c = 0; c < TPMS_CORNERS; c++)
    if (s_st.slotIds[s_st.activeSet][c] == id) s_st.slotIds[s_st.activeSet][c] = 0;
  s_st.slotIds[s_st.activeSet][corner] = id;
  save_prefs();
}

void tpms_clear_set(uint8_t setIdx) {
  memset(s_st.slotIds[setIdx & 1u], 0, sizeof(s_st.slotIds[0]));
  save_prefs();
}

void tpms_clear_heard() {
  s_heardCount = 0;
  memset(s_heard, 0, sizeof(s_heard));
  s_st.peakRssiDbm = -120;
}

void tpms_set_units(bool kpa, bool fahrenheit) {
  s_st.unitKpa = kpa;
  s_st.tempFahrenheit = fahrenheit;
  save_prefs();
}

void tpms_learn_start() {
  if (!s_st.scanning) tpms_radio_set_scanning(true);
  s_st.learnStep = 0;
}

void tpms_learn_skip_step() {
  if (s_st.learnStep >= 0 && s_st.learnStep < 4) s_st.learnStep++;
}

void tpms_learn_stop() {
  s_st.learnStep = -1;
}

bool tpms_save_report(char* pathOut, size_t cap) {
  if (pathOut && cap) pathOut[0] = 0;
  if (!plat_sd_present()) return false;
  char ts[40] = "";
  plat_time_str(ts, sizeof(ts));
  char body[2048];
  int o = snprintf(body, sizeof(body),
                   "FORD AS-BUILT PORTABLE — CC1101 TPMS RF REPORT\n"
                   "Time: %s\n"
                   "Vehicle: %d %s %s  VIN: %s\n"
                   "Active wheel set: %s  |  Radio mode: %s (CC1101 v0x%02X)\n\n"
                   "== 4-CORNER SUMMARY ==\n",
                   ts, g_app.veh.year, g_app.veh.make, g_app.veh.model,
                   g_app.vin[0] ? g_app.vin : "-", tpms_set_name(s_st.activeSet),
                   tpms_mode_name(s_st.mode), s_st.version);
  const uint32_t now = millis();
  for (int c = 0; c < TPMS_CORNERS; c++) {
    uint32_t sid = s_st.slotIds[s_st.activeSet][c];
    const TpmsSensorEntry* e = tpms_corner_sensor(c);
    if (e) {
      o += snprintf(body + o, sizeof(body) - o,
                    "  %-2s (%-11s): ID %0*lX  %5.1f psi (%5.1f kPa)  %5.1f C  %4d dBm  [%s, %lus ago%s]\n",
                    tpms_corner_short(c), tpms_corner_long(c), (int)e->idHexDigits, (unsigned long)e->id,
                    e->psi, e->kpa, e->tempC, e->rssiDbm, tpms_proto_name(e->proto),
                    (unsigned long)((now - e->lastMs) / 1000), e->simulated ? ", SIM" : "");
    } else if (sid) {
      o += snprintf(body + o, sizeof(body) - o, "  %-2s (%-11s): ID %08lX  (not heard yet this session)\n",
                    tpms_corner_short(c), tpms_corner_long(c), (unsigned long)sid);
    } else {
      o += snprintf(body + o, sizeof(body) - o, "  %-2s (%-11s): (unassigned)\n",
                    tpms_corner_short(c), tpms_corner_long(c));
    }
  }
  o += snprintf(body + o, sizeof(body) - o, "\n== ALL HEARD SENSORS (%d) ==\n", s_heardCount);
  for (int i = 0; i < s_heardCount; i++) {
    const TpmsSensorEntry& e = s_heard[i];
    o += snprintf(body + o, sizeof(body) - o,
                  "  #%d  ID %0*lX  %.2f psi  %.1f C  %d dBm  %lu kHz  %s  hits=%lu\n",
                  i + 1, (int)e.idHexDigits, (unsigned long)e.id, e.psi, e.tempC, e.rssiDbm,
                  (unsigned long)e.freqKhz, tpms_proto_name(e.proto), (unsigned long)e.count);
  }

  char path[64];
  for (int n = 1; n < 1000; n++) {
    snprintf(path, sizeof(path), "/reports/tpms_rf_%03d.txt", n);
    if (!plat_sd_exists(path)) break;
  }
  if (!plat_write_sd(path, body, strlen(body))) return false;
  if (pathOut && cap) snprintf(pathOut, cap, "%s", path);
  return true;
}

void tpms_inject_demo_tires() {
  static const struct { uint32_t id; float psi; int tempC; int rssi; uint8_t flags; bool inv; } kDemo[4] = {
      {0x0A3F91C1u, 35.0f, 18, -54, 0x02, false},
      {0x0A3F92D8u, 34.75f, 19, -58, 0x02, true},
      {0x0A3F9412u, 32.5f, 17, -63, 0x02, false},
      {0x0A3F98E7u, 24.5f, 16, -61, 0x08, true},   // low tire + learn flag so alert coloring shows!
  };
  uint8_t raw[32];
  for (int i = 0; i < 4; i++) {
    size_t n = tpms_encode_ford_test_frame(kDemo[i].id, kDemo[i].psi, kDemo[i].tempC, kDemo[i].flags,
                                           kDemo[i].inv, (uint8_t)(i & 3), raw, sizeof(raw));
    TpmsPacket pkt;
    if (tpms_decode_bitstream(raw, n, true, pkt)) {
      pkt.rssiDbm = kDemo[i].rssi;
      pkt.freqKhz = 315000;
      record_packet(pkt, true);
    }
  }
}