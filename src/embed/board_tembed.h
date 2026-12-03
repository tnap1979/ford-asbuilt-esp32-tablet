// Board configuration: LilyGO T-Embed CC1101 (ESP32-S3-WROOM-1 N16R8).
// 1.9" ST7789 170x320 (used landscape 320x170), rotary encoder + click, user key,
// 8x WS2812 ring, CC1101 sub-GHz, PN532 NFC, BQ25896 charger + BQ27220 gauge, microSD.
// Pin map from LilyGO's T-Embed-CC1101 repository (examples/utilities.h).
#pragma once

// ---- Power ---------------------------------------------------------------------
#define BOARD_PWR_EN 15        // HIGH = peripherals (display, CC1101, SD, LEDs...) powered

// ---- Display: ST7789V 170x320, SPI (shared bus) ---------------------------------
#define LCD_H_RES 320           // used in landscape
#define LCD_V_RES 170
#define LCD_PANEL_W 170         // native (portrait) size of the panel
#define LCD_PANEL_H 320
#define LCD_GAP 35              // the 170-px panel sits at column 35 of the controller's 240
#define LCD_PIN_BL 21
#define LCD_PIN_CS 41
#define LCD_PIN_DC 16
#define LCD_PIN_RST -1
#define LCD_SPI_HZ (40 * 1000 * 1000)

// ---- Shared SPI bus (display, SD, CC1101, NRF24 header) -------------------------------
#define SPI_SCK 11
#define SPI_MOSI 9
#define SPI_MISO 10
#define SD_CS 13
#define CC1101_CS 12
#define CC1101_GDO0 3
#define CC1101_GDO2 38
#define CC1101_SW0 48           // RF switch: selects the 315 / 433 / 868-915 MHz matching path
#define CC1101_SW1 47
#define NRF24_CS 44

// ---- Input ---------------------------------------------------------------------------
#define ENC_PIN_A 4
#define ENC_PIN_B 5
#define ENC_PIN_KEY 0           // encoder push (also BOOT)
#define USER_KEY 6              // side key = Back

// ---- LEDs / audio ---------------------------------------------------------------------
#define LED_PIN 14
#define LED_COUNT 8
#define I2S_BCLK 46
#define I2S_LRCLK 40
#define I2S_DOUT 7

// ---- I2C: BQ27220 gauge (0x55), BQ25896 charger (0x6B), PN532 (0x24) ---------------------
#define I2C_SDA 8
#define I2C_SCL 18
#define I2C_HZ 400000
#define BQ27220_ADDR 0x55
#define BQ25896_ADDR 0x6B

// ---- No on-board CAN transceiver: the dongle does the vehicle side -----------------
#define CAN_PIN_TX -1
#define CAN_PIN_RX -1

// ---- Dongle link ---------------------------------------------------------------------
#define DONGLE_WIFI_SSID "FAB-Dongle"
#define DONGLE_WIFI_PASS "fordasbuilt"
#define DONGLE_IP "192.168.4.1"
