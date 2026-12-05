#include "tpms_radio.h"
#include "../app/app.h"
#include "../app/fab_log.h"
#include "../tablet/hal.h"
#include "../tablet/sdcard.h"
#include "board_tembed.h"
#include "embed.h"
#include <Arduino.h>
#include <Preferences.h>
#include <stdio.h>
#include <string.h>
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "soc/gpio_reg.h"
#include "soc/soc.h"

#define CC_IOCFG2   0x00
#define CC_IOCFG0   0x02
#define CC_FIFOTHR  0x03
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

#define CC_SRES     0x30
#define CC_SRX      0x34
#define CC_SIDLE    0x36
#define CC_SPWD     0x39
#define CC_SFRX     0x3A

#define CC_PARTNUM   0x30
#define CC_VERSION   0x31
#define CC_RSSI      0x34
#define CC_MARCSTATE 0x35

static constexpr int BURST_RING = 6;
static constexpr int MAX_BURST_PULSES = 448;
static constexpr int MIN_BURST_PULSES = 38;

struct RfBurst {
  volatile uint8_t ready;
  uint16_t count;
  uint32_t freqKhz;
  bool isFsk;
  int16_t rssiDbm;
  uint16_t pulses[MAX_BURST_PULSES];
};

static DRAM_ATTR RfBurst s_ring[BURST_RING];
static DRAM_ATTR uint16_t s_workPulses[MAX_BURST_PULSES];
// Diagnostic: keep the most recent STRONG unrecognized burst so it can be read
// out raw (pulse timings) over /api/tpms_raw for off-device protocol RE.
static uint16_t s_rawBurst[MAX_BURST_PULSES]; static uint16_t s_rawBurstN = 0;
static int s_rawBurstRssi = -127; static uint16_t s_rawBurstHalf = 0; static bool s_rawBurstFsk = false;
// Sniffer: when on, every strong unrecognized burst is appended to SD as raw
// pulses, so unknown sensors can always be captured and reverse-engineered later.
static bool s_sniffOn = false; static uint32_t s_sniffCount = 0;
static volatile DRAM_ATTR uint16_t s_workCount = 0;
static volatile DRAM_ATTR bool s_csActive = false;
static volatile DRAM_ATTR uint32_t s_lastEdgeUs = 0;
static volatile DRAM_ATTR uint8_t s_lastLvl = 0;
static volatile DRAM_ATTR uint8_t s_ringWr = 0;
static volatile DRAM_ATTR uint32_t s_curFreqKhz = 315000;
static volatile DRAM_ATTR bool s_curFsk = true;
static volatile DRAM_ATTR int16_t s_curRssiDbm = -100;
static bool s_isrAttached = false;

static inline uint8_t IRAM_ATTR fast_read_gdo0() {
  return (uint8_t)((REG_READ(GPIO_IN_REG) >> CC1101_GDO0) & 1u);
}

static inline uint8_t IRAM_ATTR fast_read_gdo2() {
  return (uint8_t)((REG_READ(GPIO_IN1_REG) >> (CC1101_GDO2 - 32)) & 1u);
}

static void IRAM_ATTR commit_work_burst() {
  const uint16_t n = s_workCount;
  s_workCount = 0;
  if (n < MIN_BURST_PULSES) return;
  const uint8_t base = s_ringWr;
  for (int tries = 0; tries < BURST_RING; tries++) {
    uint8_t idx = (uint8_t)((base + tries) % BURST_RING);
    if (s_ring[idx].ready == 0) {
      s_ring[idx].count = n;
      s_ring[idx].freqKhz = s_curFreqKhz;
      s_ring[idx].isFsk = s_curFsk;
      s_ring[idx].rssiDbm = s_curRssiDbm;
      for (uint16_t i = 0; i < n; i++) s_ring[idx].pulses[i] = s_workPulses[i];
      s_ring[idx].ready = 1;
      s_ringWr = (uint8_t)((idx + 1) % BURST_RING);
      return;
    }
  }
}

static void IRAM_ATTR on_cs_edge() {
  const uint32_t nowUs = (uint32_t)esp_timer_get_time();
  const uint8_t cs = fast_read_gdo2();
  if (cs) {
    if (!s_csActive) {
      s_csActive = true;
      s_workCount = 0;
      s_lastEdgeUs = nowUs;
      s_lastLvl = fast_read_gdo0();
    }
  } else {
    if (s_csActive) {
      uint32_t dt = nowUs - s_lastEdgeUs;
      uint16_t wc = s_workCount;
      if (dt >= 18 && dt <= 1200 && wc < MAX_BURST_PULSES) {
        s_workPulses[wc] = (uint16_t)((s_lastLvl ? TPMS_PULSE_HIGH : 0u) | (uint16_t)dt);
        s_workCount = (uint16_t)(wc + 1);
      }
      commit_work_burst();
      s_csActive = false;
    }
  }
}

static void IRAM_ATTR on_gdo0_edge() {
  if (!s_csActive) {
    if (!fast_read_gdo2()) return;
    s_csActive = true;
    s_workCount = 0;
    s_lastEdgeUs = (uint32_t)esp_timer_get_time();
    s_lastLvl = fast_read_gdo0();
    return;
  }
  const uint32_t nowUs = (uint32_t)esp_timer_get_time();
  const uint8_t curLvl = fast_read_gdo0();
  if (curLvl == s_lastLvl) return;
  const uint32_t dt = nowUs - s_lastEdgeUs;
  if (dt < 16) return;
  s_lastEdgeUs = nowUs;
  const uint8_t prevLvl = s_lastLvl;
  s_lastLvl = curLvl;

  if (dt > 1200) {
    commit_work_burst();
    return;
  }

  uint16_t idx = s_workCount;
  if (idx < MAX_BURST_PULSES) {
    s_workPulses[idx] = (uint16_t)((prevLvl ? TPMS_PULSE_HIGH : 0u) | (uint16_t)dt);
    idx = (uint16_t)(idx + 1);
    s_workCount = idx;
    if (idx >= MAX_BURST_PULSES) commit_work_burst();
  }
}

static void attach_rx_isrs(bool on) {
  if (on && !s_isrAttached) {
    noInterrupts();
    s_csActive = fast_read_gdo2() != 0;
    s_workCount = 0;
    s_lastEdgeUs = (uint32_t)esp_timer_get_time();
    s_lastLvl = fast_read_gdo0();
    interrupts();
    attachInterrupt(digitalPinToInterrupt(CC1101_GDO2), on_cs_edge, CHANGE);
    attachInterrupt(digitalPinToInterrupt(CC1101_GDO0), on_gdo0_edge, CHANGE);
    s_isrAttached = true;
  } else if (!on && s_isrAttached) {
    detachInterrupt(digitalPinToInterrupt(CC1101_GDO0));
    detachInterrupt(digitalPinToInterrupt(CC1101_GDO2));
    s_csActive = false;
    s_workCount = 0;
    s_isrAttached = false;
  }
}

static spi_device_handle_t s_spi = nullptr;
static WORD_ALIGNED_ATTR DRAM_ATTR uint8_t s_txBuf[16];
static WORD_ALIGNED_ATTR DRAM_ATTR uint8_t s_rxBuf[16];

static TpmsRadioStatus s_st;
static TpmsSensorEntry s_heard[TPMS_MAX_HEARD];
static int s_heardCount = 0;
static uint8_t s_hopIdx = 0;
static uint32_t s_lastHopMs = 0;
static uint32_t s_lastRssiMs = 0;
static bool s_prefsLoaded = false;

const char* tpms_mode_name(TpmsRfMode m) {
  switch (m) {
    case TpmsRfMode::Auto315: return "Auto 315";
    case TpmsRfMode::Ford315Fsk: return "315 FSK";
    case TpmsRfMode::Schrader315Ook: return "315 OOK";
    case TpmsRfMode::Auto315_433: return "315+433";
  }
  return "?";
}

const char* tpms_ant_name(uint8_t a) {
  switch (a & 3u) {
    case 0: return "Auto";
    case 1: return "315 (1/0)";
    case 2: return "433 (1/1)";
    case 3: return "915 (0/1)";
  }
  return "Auto";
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

static void cc_write_burst(uint8_t reg, const uint8_t* data, size_t n) {
  if (!s_spi || n == 0 || n > 12) return;
  s_txBuf[0] = (uint8_t)((reg & 0x3Fu) | 0x40u);
  memcpy(s_txBuf + 1, data, n);
  spi_transaction_t t = {};
  t.length = (n + 1) * 8;
  t.tx_buffer = s_txBuf;
  t.rx_buffer = s_rxBuf;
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

static int rssi_raw_to_dbm(uint8_t raw) {
  return (raw >= 128) ? ((int)raw - 256) / 2 - 74 : (int)raw / 2 - 74;
}

static void set_rf_switch(uint32_t freqKhz) {
  if (s_st.antOverride == 1) {
    digitalWrite(CC1101_SW1, HIGH); digitalWrite(CC1101_SW0, LOW);  return;
  } else if (s_st.antOverride == 2) {
    digitalWrite(CC1101_SW1, HIGH); digitalWrite(CC1101_SW0, HIGH); return;
  } else if (s_st.antOverride == 3) {
    digitalWrite(CC1101_SW1, LOW);  digitalWrite(CC1101_SW0, HIGH); return;
  }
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
  noInterrupts();
  if (s_csActive && s_workCount >= MIN_BURST_PULSES) commit_work_burst();
  s_csActive = false;
  s_workCount = 0;
  interrupts();

  cc_strobe(CC_SIDLE);
  cc_strobe(CC_SFRX);
  set_rf_switch(freqKhz);

  cc_write_reg(CC_IOCFG2, 0x0E);     // GDO2 = Carrier Sense
  cc_write_reg(CC_IOCFG0, 0x0D);     // GDO0 = Async Serial Data Output
  cc_write_reg(CC_FIFOTHR, 0x47);
  cc_write_reg(CC_PKTCTRL1, 0x00);
  cc_write_reg(CC_PKTCTRL0, 0x32);   // Async serial mode, CRC off

  if (freqKhz == 315000) {
    cc_write_reg(CC_FREQ2, 0x0C);
    cc_write_reg(CC_FREQ1, 0x1D);
    cc_write_reg(CC_FREQ0, 0x85);    // 315.000 MHz
  } else {
    cc_write_reg(CC_FREQ2, 0x10);
    cc_write_reg(CC_FREQ1, 0xB0);
    cc_write_reg(CC_FREQ0, 0x76);    // 433.920 MHz
  }

  cc_write_reg(CC_FSCTRL1, 0x08);    // IF = 203.1 kHz
  cc_write_reg(CC_FSCTRL0, 0x00);

  if (isFsk) {
    cc_write_reg(CC_MDMCFG4, 0x79);  // RX BW = 232.1 kHz, DRATE_E=9
    cc_write_reg(CC_MDMCFG3, 0x84);  // 19.24 kBaud filter reference
    cc_write_reg(CC_MDMCFG2, 0x00);  // 2-FSK continuous async
    cc_write_reg(CC_DEVIATN, 0x44);  // +-38.08 kHz deviation
    cc_write_reg(CC_FOCCFG, 0x17);   // +-58 kHz carrier offset tracking
    cc_write_reg(CC_BSCFG, 0x6C);
    cc_write_reg(CC_AGCCTRL2, 0x43);
    cc_write_reg(CC_AGCCTRL1, 0x58); // Relative Carrier Sense = +6 dB jump above floor
    cc_write_reg(CC_AGCCTRL0, 0x91);
    cc_write_reg(CC_FREND1, 0xB6);
    cc_write_reg(CC_FREND0, 0x10);
    static const uint8_t kPaFsk[2] = {0xC0, 0x00};
    cc_write_burst(CC_PATABLE, kPaFsk, 2);
  } else {
    cc_write_reg(CC_MDMCFG4, 0x78);  // RX BW = 232.1 kHz, DRATE_E=8
    cc_write_reg(CC_MDMCFG3, 0x4A);  // 8.18 kBaud OOK filter reference
    cc_write_reg(CC_MDMCFG2, 0x30);  // ASK/OOK continuous async
    cc_write_reg(CC_DEVIATN, 0x00);
    cc_write_reg(CC_FOCCFG, 0x14);
    cc_write_reg(CC_BSCFG, 0x6C);
    cc_write_reg(CC_AGCCTRL2, 0x07);
    cc_write_reg(CC_AGCCTRL1, 0x58); // Relative Carrier Sense = +6 dB jump above floor
    cc_write_reg(CC_AGCCTRL0, 0x91);
    cc_write_reg(CC_FREND1, 0xB6);
    cc_write_reg(CC_FREND0, 0x11);
    static const uint8_t kPaOok[2] = {0x00, 0xC0};
    cc_write_burst(CC_PATABLE, kPaOok, 2);
  }

  cc_write_reg(CC_MDMCFG1, 0x22);
  cc_write_reg(CC_MDMCFG0, 0xF8);
  cc_write_reg(CC_MCSM1, 0x0C);      // STAY IN RX FOREVER (0 ms blind time!)
  cc_write_reg(CC_MCSM0, 0x18);
  cc_write_reg(CC_FSCAL3, 0xE9);
  cc_write_reg(CC_FSCAL2, 0x2A);
  cc_write_reg(CC_FSCAL1, 0x00);
  cc_write_reg(CC_FSCAL0, 0x1F);
  cc_write_reg(CC_TEST2, 0x81);
  cc_write_reg(CC_TEST1, 0x35);
  cc_write_reg(CC_TEST0, 0x09);

  s_st.activeFreqKhz = freqKhz;
  s_st.activeFsk = isFsk;
  s_curFreqKhz = freqKhz;
  s_curFsk = isFsk;
  cc_strobe(CC_SRX);
}

static void apply_current_mode() {
  switch (s_st.mode) {
    case TpmsRfMode::Auto315:
      apply_rf_profile(315000, (s_hopIdx & 1u) == 0);
      s_lastHopMs = millis();
      break;
    case TpmsRfMode::Ford315Fsk:
      apply_rf_profile(315000, true);
      break;
    case TpmsRfMode::Schrader315Ook:
      apply_rf_profile(315000, false);
      break;
    case TpmsRfMode::Auto315_433: {
      static const uint32_t kFreq[4] = {315000, 315000, 433920, 433920};
      static const bool kFsk[4] = {true, false, true, false};
      apply_rf_profile(kFreq[s_hopIdx & 3u], kFsk[s_hopIdx & 3u]);
      s_lastHopMs = millis();
      break;
    }
  }
}

static void save_prefs() {
  Preferences p;
  if (p.begin("tpmsrf", false)) {
    p.putUChar("mode2", (uint8_t)s_st.mode);
    p.putUChar("ant", s_st.antOverride);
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
    uint8_t m = p.getUChar("mode2", 0);
    s_st.mode = (m <= 3) ? (TpmsRfMode)m : TpmsRfMode::Auto315;
    s_st.antOverride = p.getUChar("ant", 0) & 3u;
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
  dc.clock_speed_hz = 4 * 1000 * 1000;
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

  cc_strobe(CC_SIDLE);
  delay(1);
  cc_strobe(CC_SRES);
  delay(3);
  cc_strobe(CC_SIDLE);
  delay(1);

  s_st.partnum = cc_read_status(CC_PARTNUM);
  s_st.version = cc_read_status(CC_VERSION);
  s_st.hwPresent = (s_st.version == 0x14 || s_st.version == 0x04 || s_st.version == 0x03) && s_st.version != 0xFF;
  LOGI("TPMS", "CC1101 %s (part=0x%02X ver=0x%02X)", s_st.hwPresent ? "READY" : "NOT FOUND",
       s_st.partnum, s_st.version);

  if (!s_st.hwPresent) {
    snprintf(s_st.lastSummary, sizeof(s_st.lastSummary), "CC1101 not detected (ver 0x%02X)", s_st.version);
    return false;
  }
  snprintf(s_st.lastSummary, sizeof(s_st.lastSummary), "Ready (v0x%02X) - waiting for RF bursts", s_st.version);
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
    for (int i = 0; i < BURST_RING; i++) s_ring[i].ready = 0;
    apply_current_mode();
    attach_rx_isrs(true);
    LOGI("TPMS", "Async RX started (%s, ant=%s)", tpms_mode_name(s_st.mode), tpms_ant_name(s_st.antOverride));
  } else {
    attach_rx_isrs(false);
    cc_strobe(CC_SIDLE);
    cc_strobe(CC_SFRX);
    cc_strobe(CC_SPWD);
    LOGI("TPMS", "Async RX stopped (CC1101 sleep)");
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

void tpms_radio_set_ant_override(uint8_t ant) {
  s_st.antOverride = ant & 3u;
  save_prefs();
  if (s_st.scanning) set_rf_switch(s_st.activeFreqKhz);
}

void tpms_radio_sleep() {
  attach_rx_isrs(false);
  if (s_st.hwPresent && s_spi) {
    s_st.scanning = false;
    cc_strobe(CC_SIDLE);
    cc_strobe(CC_SPWD);
  }
}

static void record_packet(const TpmsPacket& pkt, bool simulated) {
  int slot = -1;
  for (int i = 0; i < s_heardCount; i++) {
    if (s_heard[i].used && s_heard[i].id == pkt.id) { slot = i; break; }
  }
  if (slot < 0) {
    if (s_heardCount < TPMS_MAX_HEARD) {
      slot = s_heardCount++;
    } else {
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

  snprintf(s_st.lastSummary, sizeof(s_st.lastSummary), "%0*lX %.1fpsi %.0fC %ddB (%s)",
           (int)e.idHexDigits, (unsigned long)e.id, e.psi, e.tempC, e.rssiDbm, tpms_proto_name(e.proto));
  LOGI("TPMS", "RX %s id=%0*lX %.2f psi (%.1f kPa) %.1f C rssi=%d dBm T=%uus flags=0x%02X%s%s",
       tpms_proto_name(e.proto), (int)e.idHexDigits, (unsigned long)e.id, e.psi, e.kpa, e.tempC,
       e.rssiDbm, (unsigned)pkt.halfBitUs, e.flags, e.learn ? " LEARN" : "", simulated ? " [SIM]" : "");

  motion_note_activity();

  if (s_st.learnStep >= 0 && s_st.learnStep < 4 && !simulated) {
    bool dupEarlier = false;
    for (int c = 0; c < s_st.learnStep; c++)
      if (s_st.slotIds[s_st.activeSet][c] == e.id) dupEarlier = true;
    if (!dupEarlier && (e.learn || e.rssiDbm >= -90)) {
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

  if (s_csActive) {
    const uint32_t nowUs = (uint32_t)esp_timer_get_time();
    if ((uint32_t)(nowUs - s_lastEdgeUs) > 2000 && s_workCount >= MIN_BURST_PULSES) {
      noInterrupts();
      commit_work_burst();
      interrupts();
    }
  }

  static uint16_t s_localPulses[MAX_BURST_PULSES];
  for (int i = 0; i < BURST_RING; i++) {
    if (!s_ring[i].ready) continue;
    const uint16_t cnt = s_ring[i].count;
    const uint32_t fKhz = s_ring[i].freqKhz;
    const bool isFsk = s_ring[i].isFsk;
    int rssi = s_ring[i].rssiDbm;
    memcpy(s_localPulses, (const void*)s_ring[i].pulses, cnt * sizeof(uint16_t));
    s_ring[i].ready = 0;

    s_st.fifoCaptures++;
    s_st.lastPulseCount = cnt;

    uint16_t halfUs = 0;
    uint8_t preview[8] = {0};
    size_t previewLen = 0;
    TpmsPacket pkt;
    if (tpms_decode_pulses(s_localPulses, cnt, isFsk, pkt, &halfUs, preview, &previewLen)) {
      s_st.lastHalfBitUs = pkt.halfBitUs ? pkt.halfBitUs : halfUs;
      pkt.rssiDbm = (rssi > -115) ? rssi : s_st.peakRssiDbm;
      pkt.freqKhz = fKhz;
      record_packet(pkt, false);
    } else {
      if (halfUs) s_st.lastHalfBitUs = halfUs;
      if (previewLen >= 4) {
        char hx[32] = "";
        int ho = 0;
        for (size_t k = 0; k < previewLen && ho + 3 < (int)sizeof(hx); k++)
          ho += snprintf(hx + ho, sizeof(hx) - ho, "%02X", preview[k]);
        snprintf(s_st.lastSummary, sizeof(s_st.lastSummary), "Raw %s %uus %ddB: %s",
                 isFsk ? "FSK" : "OOK", (unsigned)halfUs, rssi, hx);
        LOGI("TPMS", "Unrecognized Manchester burst (%s %lu kHz, %u pulses, T=%u us, %d dBm): %s",
             isFsk ? "FSK" : "OOK", (unsigned long)fKhz, (unsigned)cnt, (unsigned)halfUs, rssi, hx);
        if (rssi >= -68 && cnt <= MAX_BURST_PULSES) {   // keep the latest strong burst for raw readout
          memcpy(s_rawBurst, s_localPulses, cnt * sizeof(uint16_t));
          s_rawBurstN = cnt; s_rawBurstRssi = rssi; s_rawBurstHalf = halfUs; s_rawBurstFsk = isFsk;
          if (s_sniffOn) {   // persist to SD for later decoding
            static char line[1400];
            int o = snprintf(line, sizeof(line), "# t=%lu rssi=%d half=%u fsk=%d n=%u prev=%s\n",
                             (unsigned long)millis(), rssi, (unsigned)halfUs, isFsk ? 1 : 0, (unsigned)cnt, hx);
            for (uint16_t k = 0; k < cnt && o < (int)sizeof(line) - 10; k++) {
              int w = (int)tpms_pulse_us(s_localPulses[k]);
              if (!tpms_pulse_high(s_localPulses[k])) w = -w;
              o += snprintf(line + o, sizeof(line) - o, "%d%s", w, k + 1 < cnt ? "," : "\n");
            }
            if (sd_append("/tpms/sniff.csv", line, strlen(line))) s_sniffCount++;
          }
        }
      } else if (halfUs >= 35 && cnt >= 55) {
        snprintf(s_st.lastSummary, sizeof(s_st.lastSummary), "Burst %u pulses (%uus, %s, %ddB)",
                 (unsigned)cnt, (unsigned)halfUs, isFsk ? "FSK" : "OOK", rssi);
      }
    }
  }

  const uint32_t rssiPeriod = (s_csActive || fast_read_gdo2()) ? 8 : 75;
  if (now - s_lastRssiMs >= rssiPeriod) {
    s_lastRssiMs = now;
    s_st.marcstate = cc_read_status(CC_MARCSTATE) & 0x1Fu;
    if (s_st.marcstate == 0x0D) {
      int r = rssi_raw_to_dbm(cc_read_status(CC_RSSI));
      s_st.liveRssiDbm = r;
      s_curRssiDbm = (int16_t)r;
      if (r > s_st.peakRssiDbm) s_st.peakRssiDbm = r;
    } else if (s_st.marcstate == 0x01 || s_st.marcstate == 0x11) {
      cc_strobe(CC_SIDLE);
      cc_strobe(CC_SFRX);
      cc_strobe(CC_SRX);
    }
  }

  if (s_st.mode == TpmsRfMode::Auto315) {
    const uint32_t dwell = s_st.activeFsk ? 260u : 180u;
    if (now - s_lastHopMs >= dwell && (!fast_read_gdo2() || now - s_lastHopMs >= 700u)) {
      s_hopIdx = (uint8_t)((s_hopIdx + 1u) & 1u);
      apply_current_mode();
    }
  } else if (s_st.mode == TpmsRfMode::Auto315_433) {
    if (now - s_lastHopMs >= 260u && (!fast_read_gdo2() || now - s_lastHopMs >= 700u)) {
      s_hopIdx = (uint8_t)((s_hopIdx + 1u) & 3u);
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
                   "Active wheel set: %s  |  Radio mode: %s (CC1101 v0x%02X, ant=%s)\n\n"
                   "== 4-CORNER SUMMARY ==\n",
                   ts, g_app.veh.year, g_app.veh.make, g_app.veh.model,
                   g_app.vin[0] ? g_app.vin : "-", tpms_set_name(s_st.activeSet),
                   tpms_mode_name(s_st.mode), s_st.version, tpms_ant_name(s_st.antOverride));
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
  static const struct { uint32_t id; float psi; int tempC; int rssi; uint8_t flags; bool inv; uint16_t halfUs; } kDemo[4] = {
      {0x0A3F91C1u, 35.0f, 18, -54, 0x02, false, 52},
      {0x0A3F92D8u, 34.75f, 19, -58, 0x02, true, 52},
      {0x0A3F9412u, 32.5f, 17, -63, 0x02, false, 100},
      {0x0A3F98E7u, 24.5f, 16, -61, 0x08, true, 52},
  };
  uint8_t raw[32];
  uint16_t pulses[384];
  for (int i = 0; i < 4; i++) {
    size_t nb = tpms_encode_ford_test_frame(kDemo[i].id, kDemo[i].psi, kDemo[i].tempC, kDemo[i].flags,
                                            kDemo[i].inv, 0, raw, sizeof(raw));
    size_t np = tpms_bitstream_to_pulses(raw, nb, kDemo[i].halfUs, pulses, 384);
    TpmsPacket pkt;
    if (tpms_decode_pulses(pulses, np, true, pkt)) {
      pkt.rssiDbm = kDemo[i].rssi;
      pkt.freqKhz = 315000;
      record_packet(pkt, true);
    }
  }
}

// Diagnostic: copy out the last strong unrecognized burst (raw pulse train) for RE.
int tpms_copy_raw_burst(uint16_t* out, int cap, int* rssi, uint16_t* halfUs, bool* isFsk) {
  int n = s_rawBurstN < cap ? s_rawBurstN : cap;
  if (out && n > 0) memcpy(out, s_rawBurst, n * sizeof(uint16_t));
  if (rssi) *rssi = s_rawBurstRssi;
  if (halfUs) *halfUs = s_rawBurstHalf;
  if (isFsk) *isFsk = s_rawBurstFsk;
  return n;
}

void tpms_sniffer_enable(bool on) { s_sniffOn = on; }
bool tpms_sniffer_on() { return s_sniffOn; }
uint32_t tpms_sniffer_count() { return s_sniffCount; }

// Erase the on-card sniff log and reset the session burst counter. Returns true
// if the file was truncated (or was already absent). Does not change ON/OFF state.
bool tpms_sniffer_clear() {
  s_sniffCount = 0;
  if (!sd_exists("/tpms/sniff.csv")) return true;
  return sd_write("/tpms/sniff.csv", "", 0);
}
