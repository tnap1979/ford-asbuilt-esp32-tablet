// CH422G, GT911 and ADXL345 drivers (I2C).
#include "board.h"
#include "hal.h"
#include <Arduino.h>
#include <Wire.h>

// ------------------------------------------------------------------ CH422G --
// The CH422G has no register pointer: each function has its own I2C address.
#define CH422G_ADDR_MODE 0x24
#define CH422G_ADDR_OUT 0x38
static uint8_t s_exio = 0;

static bool i2c_write_raw(uint8_t addr, uint8_t value) {
  Wire.beginTransmission(addr);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

bool exio_begin() {
  // push-pull outputs enabled; touch reset low, backlight off, LCD out of reset,
  // SD card deselected, GPIO19/20 routed to the CAN transceiver
  s_exio = (1 << EXIO_LCD_RST) | (1 << EXIO_SD_CS) | (1 << EXIO_USB_SEL);
  return i2c_write_raw(CH422G_ADDR_MODE, 0x01) && i2c_write_raw(CH422G_ADDR_OUT, s_exio);
}

void exio_set(uint8_t bit, bool high) {
  if (high) s_exio |= (1 << bit);
  else s_exio &= ~(1 << bit);
  i2c_write_raw(CH422G_ADDR_OUT, s_exio);
}

// ------------------------------------------------------------------- GT911 --
static uint8_t s_gtAddr = 0;

static bool gt_read(uint16_t reg, uint8_t* buf, size_t n) {
  Wire.beginTransmission(s_gtAddr);
  Wire.write((uint8_t)(reg >> 8));
  Wire.write((uint8_t)reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)s_gtAddr, (int)n) != (int)n) return false;
  for (size_t i = 0; i < n; i++) buf[i] = Wire.read();
  return true;
}

static void gt_write(uint16_t reg, uint8_t v) {
  Wire.beginTransmission(s_gtAddr);
  Wire.write((uint8_t)(reg >> 8));
  Wire.write((uint8_t)reg);
  Wire.write(v);
  Wire.endTransmission();
}

bool touch_begin() {
  // INT low while reset is released selects I2C address 0x5D
  pinMode(TOUCH_PIN_IRQ, OUTPUT);
  digitalWrite(TOUCH_PIN_IRQ, LOW);
  exio_set(EXIO_TP_RST, false);
  delay(20);
  exio_set(EXIO_TP_RST, true);
  delay(60);
  pinMode(TOUCH_PIN_IRQ, INPUT);
  delay(60);
  for (uint8_t addr : {(uint8_t)0x5D, (uint8_t)0x14}) {
    s_gtAddr = addr;
    uint8_t id[4];
    if (gt_read(0x8140, id, 4) && id[0] == '9') return true;  // product ID "911"
  }
  s_gtAddr = 0;
  return false;
}

bool touch_read(int16_t& x, int16_t& y) {
  static bool down = false;
  static int16_t lx = 0, ly = 0;
  if (!s_gtAddr) return false;
  uint8_t st;
  if (!gt_read(0x814E, &st, 1)) return false;
  if (st & 0x80) {  // new data ready
    uint8_t n = st & 0x0F;
    if (n >= 1 && n <= 5) {
      uint8_t p[4];
      if (gt_read(0x8150, p, 4)) {
        lx = (int16_t)(p[0] | (p[1] << 8));
        ly = (int16_t)(p[2] | (p[3] << 8));
        down = true;
      }
    } else {
      down = false;
    }
    gt_write(0x814E, 0);
  }
  x = lx;
  y = ly;
  return down;
}

// ----------------------------------------------------------------- ADXL345 --
static uint8_t s_adxl = 0;

static bool reg_write(uint8_t addr, uint8_t reg, uint8_t v) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(v);
  return Wire.endTransmission() == 0;
}

static bool reg_read(uint8_t addr, uint8_t reg, uint8_t* buf, size_t n) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)addr, (int)n) != (int)n) return false;
  for (size_t i = 0; i < n; i++) buf[i] = Wire.read();
  return true;
}

bool adxl_begin() {
  for (uint8_t addr : {(uint8_t)0x53, (uint8_t)0x1D}) {
    uint8_t id = 0;
    if (reg_read(addr, 0x00, &id, 1) && id == 0xE5) {
      s_adxl = addr;
      reg_write(addr, 0x2D, 0x00);  // standby while configuring
      reg_write(addr, 0x31, 0x08);  // full resolution, +/-2 g (3.9 mg per LSB)
      reg_write(addr, 0x2C, 0x09);  // 50 Hz output rate
      reg_write(addr, 0x2D, 0x08);  // measure
      return true;
    }
  }
  return false;
}

bool adxl_read(float& gx, float& gy, float& gz) {
  uint8_t b[6];
  if (!s_adxl || !reg_read(s_adxl, 0x32, b, 6)) return false;
  const float k = 0.0039f;
  gx = (int16_t)(b[0] | (b[1] << 8)) * k;
  gy = (int16_t)(b[2] | (b[3] << 8)) * k;
  gz = (int16_t)(b[4] | (b[5] << 8)) * k;
  return true;
}
