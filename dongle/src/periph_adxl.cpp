#include "periph_adxl.h"
#include <Wire.h>
#include <math.h>

#define ADXL_ADDR   0x53
#define REG_DEVID   0x00   // -> 0xE5
#define REG_BW_RATE 0x2C
#define REG_PWR_CTL 0x2D
#define REG_INT_EN  0x2E
#define REG_DATA_FMT 0x31
#define REG_DATAX0  0x32
#define LSB_PER_G   256.0f  // full-resolution mode: 3.9 mg/LSB on every range

static bool  s_present = false;
static float s_x = 0, s_y = 0, s_z = 1.0f;
static float s_baseline = 1.0f;   // slow EMA of |a| (tracks gravity + static tilt)
static float s_acLevel = 0.0f;    // EMA of |mag - baseline| (the "motion" level)
static uint32_t s_lastPoll = 0;
static uint32_t s_motionUntil = 0;

static bool wr(uint8_t reg, uint8_t val) {
    Wire.beginTransmission(ADXL_ADDR);
    Wire.write(reg); Wire.write(val);
    return Wire.endTransmission() == 0;
}

static int rd(uint8_t reg) {
    Wire.beginTransmission(ADXL_ADDR);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return -1;
    if (Wire.requestFrom(ADXL_ADDR, 1) != 1) return -1;
    return Wire.read();
}

bool adxl_begin() {
    if (rd(REG_DEVID) != 0xE5) { s_present = false; return false; }
    wr(REG_DATA_FMT, 0x08);   // FULL_RES, +/-2g
    wr(REG_BW_RATE, 0x0A);    // 100 Hz output data rate
    wr(REG_INT_EN, 0x00);     // polling; no interrupts enabled for now
    wr(REG_PWR_CTL, 0x08);    // MEASURE on
    s_present = true;
    return true;
}

bool adxl_present() { return s_present; }

void adxl_poll() {
    if (!s_present) return;
    uint32_t now = millis();
    if (now - s_lastPoll < 20) return;   // ~50 Hz, well under the 100 Hz ODR
    s_lastPoll = now;

    Wire.beginTransmission(ADXL_ADDR);
    Wire.write(REG_DATAX0);
    if (Wire.endTransmission(false) != 0) return;
    if (Wire.requestFrom(ADXL_ADDR, 6) != 6) return;
    int16_t rx = (int16_t)(Wire.read() | (Wire.read() << 8));
    int16_t ry = (int16_t)(Wire.read() | (Wire.read() << 8));
    int16_t rz = (int16_t)(Wire.read() | (Wire.read() << 8));
    s_x = rx / LSB_PER_G;
    s_y = ry / LSB_PER_G;
    s_z = rz / LSB_PER_G;

    float mag = sqrtf(s_x * s_x + s_y * s_y + s_z * s_z);
    // Slow baseline follows gravity/tilt; fast AC level captures vibration/accel.
    s_baseline += (mag - s_baseline) * 0.01f;          // ~ seconds time constant
    float dev = fabsf(mag - s_baseline);
    s_acLevel += (dev - s_acLevel) * 0.10f;            // ~ 200 ms time constant

    // Sustained AC > 0.12 g = real vehicle motion (bench noise is < 0.03 g).
    if (s_acLevel > 0.12f) s_motionUntil = now + 2000;  // hold 2 s after it settles
}

void adxl_read_g(float* x, float* y, float* z) {
    if (x) *x = s_x; if (y) *y = s_y; if (z) *z = s_z;
}

float adxl_mag_g() { return sqrtf(s_x * s_x + s_y * s_y + s_z * s_z); }

bool adxl_in_motion() { return s_present && millis() < s_motionUntil; }

float adxl_motion_level() { return s_acLevel; }
