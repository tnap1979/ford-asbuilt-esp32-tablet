// T-Embed power: BQ25896 charger (0x6B) + BQ27220 fuel gauge (0x55), both on I2C 8/18.
// The gauge ships configured for LilyGO's 1300 mAh pouch cell; Settings > Battery writes the
// real capacity (e.g. a Molicel P45 21700 = 4500 mAh) so the percentage means something.
#include "../app/app.h"
#include "../app/fab_log.h"
#include "board_tembed.h"
#include "embed.h"
#include <Arduino.h>
#include <Wire.h>

static BattInfo s_bi;

static bool rd(uint8_t addr, uint8_t reg, uint8_t* buf, size_t n) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)addr, (int)n) != (int)n) return false;
  for (size_t i = 0; i < n; i++) buf[i] = Wire.read();
  return true;
}
static bool wr(uint8_t addr, uint8_t reg, const uint8_t* buf, size_t n) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  for (size_t i = 0; i < n; i++) Wire.write(buf[i]);
  return Wire.endTransmission() == 0;
}
static int rd8(uint8_t addr, uint8_t reg) { uint8_t v; return rd(addr, reg, &v, 1) ? v : -1; }
static bool wr8(uint8_t addr, uint8_t reg, uint8_t v) { return wr(addr, reg, &v, 1); }
static int rd16(uint8_t reg) { uint8_t b[2]; return rd(BQ27220_ADDR, reg, b, 2) ? (b[0] | (b[1] << 8)) : -1; }
static bool ctl(uint16_t sub) { uint8_t b[2] = {(uint8_t)sub, (uint8_t)(sub >> 8)}; return wr(BQ27220_ADDR, 0x00, b, 2); }

// ---- BQ25896 ---------------------------------------------------------------------
static void charger_setup() {
  int r = rd8(BQ25896_ADDR, 0x14);           // REG14: part number in bits 5:3
  s_bi.charger = r >= 0;
  if (!s_bi.charger) return;
  int r7 = rd8(BQ25896_ADDR, 0x07);
  if (r7 >= 0) wr8(BQ25896_ADDR, 0x07, (uint8_t)(r7 & ~0x30));    // I2C watchdog off (else it resets our settings)
  int r4 = rd8(BQ25896_ADDR, 0x04);
  if (r4 >= 0) wr8(BQ25896_ADDR, 0x04, (uint8_t)((r4 & 0x80) | (1536 / 64)));  // fast charge 1.5 A
  int r2 = rd8(BQ25896_ADDR, 0x02);
  if (r2 >= 0) wr8(BQ25896_ADDR, 0x02, (uint8_t)(r2 | 0x40));     // ADC continuous (VBUS/VBAT readings)
}

void power_begin() {
  charger_setup();
  s_bi.gauge = rd16(0x08) > 0;
  LOGI("PWR", "charger %s, gauge %s", s_bi.charger ? "BQ25896 ok" : "missing", s_bi.gauge ? "BQ27220 ok" : "missing");
  power_poll();
}

// Approximate state of charge of a single Li-ion cell from its resting voltage.
// Load-dependent and only a rough guide, but it is the honest answer when the
// coulomb-counting gauge has not learned the pack and latches its SoC to 0/100.
static int vbat_pct(int mv) {
  struct { int mv, pct; } c[] = {
      {3250, 0}, {3350, 5}, {3500, 15}, {3650, 35}, {3750, 50},
      {3850, 65}, {3950, 78}, {4050, 90}, {4150, 97}, {4200, 100}};
  if (mv <= c[0].mv) return 0;
  const int n = sizeof(c) / sizeof(c[0]);
  if (mv >= c[n - 1].mv) return 100;
  for (int i = 1; i < n; i++)
    if (mv < c[i].mv)
      return c[i - 1].pct + (mv - c[i - 1].mv) * (c[i].pct - c[i - 1].pct) / (c[i].mv - c[i - 1].mv);
  return 100;
}

void power_poll() {
  if (s_bi.gauge) {
    int soc = rd16(0x2C), mv = rd16(0x08), ma = rd16(0x0C), dc = rd16(0x3C), fc = rd16(0x12), t = rd16(0x06);
    if (soc >= 0 && soc <= 100) s_bi.gaugeSoc = soc;
    if (mv > 0) s_bi.mv = mv;
    // Trust the gauge's SoC only when it roughly AGREES with the cell voltage.
    // An un-learned gauge reads nonsense (e.g. 4% on a 4.0 V cell) and only
    // crawls back toward the truth; believing it the instant it crosses some
    // threshold makes the % lurch. So while the gauge disagrees with the voltage
    // curve by a wide margin, keep showing the voltage estimate until it catches
    // up, then hand back seamlessly once the two converge.
    const int vp = s_bi.mv > 0 ? vbat_pct(s_bi.mv) : -1;
    // 15-point window: a working gauge sags only a little from the voltage curve
    // under normal load, but an un-learned one (e.g. 62% on a 4.08 V ~90% cell)
    // is far outside it and stays rejected until it genuinely converges.
    const bool gaugeOk = soc >= 1 && soc <= 100 && vp >= 0 && abs(soc - vp) <= 15;
    if (gaugeOk) {
      s_bi.pct = soc;
      s_bi.estimated = false;
    } else if (vp >= 0) {
      s_bi.pct = vp;
      s_bi.estimated = true;
    } else if (soc >= 0 && soc <= 100) {
      s_bi.pct = soc;
      s_bi.estimated = false;
    }
    if (ma >= 0) s_bi.ma = (int16_t)ma;
    if (dc > 0) s_bi.designMah = dc;
    if (fc > 0) s_bi.fullMah = fc;
    if (t > 0) s_bi.tempC = t / 10.0f - 273.15f;
  }
  if (s_bi.charger) {
    int st = rd8(BQ25896_ADDR, 0x0B);
    if (st >= 0) {
      s_bi.usb = (st & 0x04) != 0;                    // PG_STAT: power good
      const int chg = (st >> 3) & 3;
      s_bi.charging = chg == 1 || chg == 2;
      s_bi.full = chg == 3;
    }
  }
  if (!s_bi.gauge && s_bi.mv == 0 && s_bi.charger) {   // no gauge: estimate from the charger's ADC
    int v = rd8(BQ25896_ADDR, 0x0E);
    if (v >= 0) {
      s_bi.mv = 2304 + (v & 0x7F) * 20;
      s_bi.pct = vbat_pct(s_bi.mv);
      s_bi.estimated = true;
    }
  }
}

const BattInfo& power_info() { return s_bi; }

// ---- BQ27220 capacity -----------------------------------------------------------------
static int op_status() { return rd16(0x3A); }
static bool wait_cfg(bool want, uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 5) {
    int s = op_status();
    if (s >= 0 && (((s >> 10) & 1) != 0) == want) return true;
    delay(5);
  }
  return false;
}
static bool dm_write16(uint16_t addr, uint16_t v) {
  uint8_t b[4] = {(uint8_t)addr, (uint8_t)(addr >> 8), (uint8_t)(v >> 8), (uint8_t)v};   // data is big-endian
  if (!wr(BQ27220_ADDR, 0x3E, b, 4)) return false;
  delayMicroseconds(250);
  uint8_t sum = 0;
  for (uint8_t x : b) sum += x;
  uint8_t cs[2] = {(uint8_t)(0xFF - sum), 6};                 // checksum, length (2 addr + 2 data + 2)
  if (!wr(BQ27220_ADDR, 0x60, cs, 2)) return false;
  delay(10);
  return true;
}

bool power_set_capacity(uint16_t mah) {
  if (!s_bi.gauge || mah < 500 || mah > 10000) return false;
  LOGI("PWR", "setting gauge capacity %u mAh (was %d)", mah, s_bi.designMah);
  int s = op_status();
  if (s < 0) return false;
  if (((s >> 1) & 3) == 3) {            // sealed -> unseal with the default keys
    ctl(0x0414); delay(5);
    ctl(0x3672); delay(5);
    s = op_status();
    if (((s >> 1) & 3) == 3) { LOGW("PWR", "gauge stays sealed"); return false; }
  }
  uint8_t enter[2] = {0x90, 0x00};      // ENTER_CFG_UPDATE
  wr(BQ27220_ADDR, 0x3E, enter, 2);
  if (!wait_cfg(true, 2000)) { LOGW("PWR", "gauge did not enter config mode"); return false; }
  bool ok = dm_write16(0x929D, mah) && dm_write16(0x929F, mah);   // full-charge + design capacity
  ctl(0x0091);                          // EXIT_CFG_UPDATE_REINIT
  delay(200);
  wait_cfg(false, 3000);
  ctl(0x0030);                          // seal again
  power_poll();
  LOGI("PWR", "gauge capacity now %d mAh (%s)", s_bi.designMah, ok ? "ok" : "write failed");
  return ok && s_bi.designMah == mah;
}

void power_off() {
  // BQ25896 REG09: BATFET_DLY (bit3) + BATFET_DIS (bit5) -> battery disconnected after ~10 s.
  int r9 = rd8(BQ25896_ADDR, 0x09);
  if (r9 >= 0) wr8(BQ25896_ADDR, 0x09, (uint8_t)(r9 | 0x28));
}
