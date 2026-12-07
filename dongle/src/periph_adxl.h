#pragma once
#include <Arduino.h>

// Minimal ADXL345 driver (I2C, shares the OLED bus at 0x53). No external lib.
// Used as a motion-proof signal for the bench-sim safety interlock and for
// g-force / drive-cycle logging alongside CAN traces.

// Call after Wire.begin(). Returns true if the ADXL345 (DEVID 0xE5) answered.
bool adxl_begin();
bool adxl_present();

// Poll once (cheap, ~6-byte I2C read). Call every loop; it rate-limits itself.
void adxl_poll();

// Latest reading in g.
void adxl_read_g(float* x, float* y, float* z);
float adxl_mag_g();        // vector magnitude (~1.0 at rest)

// True while the sensor is seeing sustained real motion (road vibration /
// acceleration) rather than bench stillness. Has a short release hold so a
// momentary dip doesn't un-block safety instantly.
bool adxl_in_motion();
float adxl_motion_level();  // current AC deviation in g (for diagnostics)

// True once after the ADXL's hardware tap engine sees a double-tap (self-clearing).
// Poll it every loop; used to toggle the autolog session.
bool adxl_double_tap();

// ---- Calibration (built-in offset registers) ----
void adxl_read_raw(int16_t* x, int16_t* y, int16_t* z);   // raw counts (256/g)
// Single-point calibration for the current (resting) orientation: zeroes the two
// minor axes and sets the dominant axis to exactly 1 g, so |a| reads ~1.00 at
// rest. Writes the ADXL offset registers and returns the bytes written so the
// caller can persist them. Keep the sensor still while this runs (~0.4 s).
bool adxl_calibrate(int8_t* ox, int8_t* oy, int8_t* oz);
void adxl_set_offsets(int8_t ox, int8_t oy, int8_t oz);   // restore saved offsets
void adxl_get_offsets(int8_t* ox, int8_t* oy, int8_t* oz);
