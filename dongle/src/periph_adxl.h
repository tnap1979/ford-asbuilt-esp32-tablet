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
