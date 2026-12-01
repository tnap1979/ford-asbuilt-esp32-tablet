// Small drivers for the tablet's I2C devices and its display. All I2C access
// happens on the UI thread (Arduino loop), so no locking is needed.
#pragma once
#include <stdint.h>

// CH422G IO expander
bool exio_begin();
void exio_set(uint8_t bit, bool high);

// GT911 capacitive touch
bool touch_begin();
bool touch_read(int16_t& x, int16_t& y);  // true while a finger is down

// ADXL345 accelerometer
bool adxl_begin();
bool adxl_read(float& gx, float& gy, float& gz);  // in g

// Display + LVGL glue
bool display_begin();            // panel, LVGL display and touch input device
void display_backlight(bool on);
void display_stop();             // tear down the RGB panel's PSRAM DMA (for OTA flashing)
void display_set_rotation(uint8_t quarterTurns);

// Rotation + sleep manager
void motion_begin();
void motion_poll();              // call from loop()
bool motion_asleep();
void motion_inhibit_sleep(bool on);
void motion_note_activity();     // touch or other user activity
bool motion_swallow_touch();     // true while the wake-up touch is still held
