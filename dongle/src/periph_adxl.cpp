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

// ---- calibration ----
#define REG_OFSX 0x1E
#define REG_OFSY 0x1F
#define REG_OFSZ 0x20

static void read_raw(int16_t* x, int16_t* y, int16_t* z) {
    Wire.beginTransmission(ADXL_ADDR);
    Wire.write(REG_DATAX0);
    if (Wire.endTransmission(false) != 0) { *x = *y = *z = 0; return; }
    if (Wire.requestFrom(ADXL_ADDR, 6) != 6) { *x = *y = *z = 0; return; }
    *x = (int16_t)(Wire.read() | (Wire.read() << 8));
    *y = (int16_t)(Wire.read() | (Wire.read() << 8));
    *z = (int16_t)(Wire.read() | (Wire.read() << 8));
}

void adxl_read_raw(int16_t* x, int16_t* y, int16_t* z) { read_raw(x, y, z); }

static int8_t clamp8(int v) { return (int8_t)(v > 127 ? 127 : (v < -128 ? -128 : v)); }

void adxl_set_offsets(int8_t ox, int8_t oy, int8_t oz) {
    if (!s_present) return;
    wr(REG_OFSX, (uint8_t)ox);
    wr(REG_OFSY, (uint8_t)oy);
    wr(REG_OFSZ, (uint8_t)oz);
}

void adxl_get_offsets(int8_t* ox, int8_t* oy, int8_t* oz) {
    if (ox) *ox = (int8_t)rd(REG_OFSX);
    if (oy) *oy = (int8_t)rd(REG_OFSY);
    if (oz) *oz = (int8_t)rd(REG_OFSZ);
}

bool adxl_calibrate(int8_t* ox, int8_t* oy, int8_t* oz) {
    if (!s_present) return false;
    adxl_set_offsets(0, 0, 0);          // measure with no offset applied
    delay(20);
    long sx = 0, sy = 0, sz = 0;
    const int N = 64;
    for (int i = 0; i < N; i++) {
        int16_t rx, ry, rz; read_raw(&rx, &ry, &rz);
        sx += rx; sy += ry; sz += rz; delay(5);
    }
    int ax = sx / N, ay = sy / N, az = sz / N;         // avg raw counts (256 = 1 g)
    int axx = abs(ax), ayy = abs(ay), azz = abs(az);
    int tx = 0, ty = 0, tz = 0;                         // targets: dominant axis = +/-1 g
    if (azz >= axx && azz >= ayy)      tz = (az > 0 ? 256 : -256);
    else if (axx >= ayy)               tx = (ax > 0 ? 256 : -256);
    else                               ty = (ay > 0 ? 256 : -256);
    // offset register LSB = 15.6 mg = 4 data counts; reg = -(avg - target)/4
    int8_t cx = clamp8(-(ax - tx) / 4), cy = clamp8(-(ay - ty) / 4), cz = clamp8(-(az - tz) / 4);
    adxl_set_offsets(cx, cy, cz);
    s_baseline = 1.0f; s_acLevel = 0; s_motionUntil = 0;   // re-settle motion detector
    if (ox) *ox = cx; if (oy) *oy = cy; if (oz) *oz = cz;
    return true;
}
