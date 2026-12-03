#pragma once
#if defined(BOARD_TEMBED)
#include "../embed/board_tembed.h"
#else
// Board configuration: Waveshare ESP32-S3-Touch-LCD-7 (800x480) + ADXL345 on the
// I2C header. Everything you may need to adapt to your wiring is in this file.
#pragma once

// ---- Display: 800x480 RGB565 parallel panel --------------------------------
#define LCD_H_RES 800
#define LCD_V_RES 480
#define LCD_PCLK_HZ (14 * 1000 * 1000)  // 14MHz - stable; higher clocks tear/corrupt on this panel
#define LCD_PIN_PCLK 7
#define LCD_PIN_VSYNC 3
#define LCD_PIN_HSYNC 46
#define LCD_PIN_DE 5
// Order: B3 B4 B5 B6 B7  G2 G3 G4 G5 G6 G7  R3 R4 R5 R6 R7
#define LCD_DATA_PINS {14, 38, 18, 17, 10, 39, 0, 45, 48, 47, 21, 1, 2, 42, 41, 40}
#define LCD_HSYNC_PULSE 4
#define LCD_HSYNC_BACK 8
#define LCD_HSYNC_FRONT 8
#define LCD_VSYNC_PULSE 4
#define LCD_VSYNC_BACK 8
#define LCD_VSYNC_FRONT 8

// ---- I2C bus shared by touch, IO expander and the ADXL345 --------------------
#define I2C_SDA 8
#define I2C_SCL 9
#define I2C_HZ 400000
#define TOUCH_PIN_IRQ 4

// ---- CH422G IO expander outputs (bit numbers) ---------------------------------
#define EXIO_TP_RST 1
#define EXIO_BACKLIGHT 2
#define EXIO_LCD_RST 3
#define EXIO_SD_CS 4
// The SD chip-select is the expander pin above; the Arduino SD library still wants
// a GPIO number, so we give it an unused one (GPIO6 is not wired on this board).
#define SD_DUMMY_CS 6
#define EXIO_USB_SEL 5   // HIGH = GPIO19/20 go to the CAN transceiver, LOW = native USB

// ---- On-board CAN transceiver (direct link to the OBD-II port) ---------------
#define CAN_PIN_TX 20
#define CAN_PIN_RX 19

// ---- ADXL345 accelerometer ------------------------------------------------------
// Address is 0x53 with SDO low (most breakouts) or 0x1D with SDO high; both are tried.
// Mounting: the defaults assume the sensor's +X points to the screen's right edge and
// +Y to the screen's top edge when the tablet is held in its normal landscape position.
// If the picture turns the wrong way, change these three and nothing else.
#define ADXL_SWAP_XY 0
#define ADXL_INVERT_X 0
#define ADXL_INVERT_Y 0
#define ROTATE_HOLD_MS 500        // orientation must be stable this long before the UI turns
#define MOTION_THRESHOLD_G 0.06f  // change in acceleration that counts as "being moved"

// ---- Dongle link ---------------------------------------------------------------------
#define DONGLE_WIFI_SSID "FAB-Dongle"
#define DONGLE_WIFI_PASS "fordasbuilt"
#define DONGLE_IP "192.168.4.1"
#endif  // BOARD_TEMBED
