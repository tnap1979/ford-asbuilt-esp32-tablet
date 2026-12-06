// T-Embed board services used by the embed UI and the shared platform layer.
#pragma once
#include <stdint.h>
#include "lvgl.h"
#ifndef SIM_EMBED
#include "driver/spi_common.h"
#define EMBED_SPI_HOST SPI2_HOST
#endif

bool embed_spi_begin();               // shared SPI bus (display, SD, CC1101); safe to call twice
// One user of the shared SPI bus at a time. The screen's DMA flush (main loop, core 1), the SD
// card (background jobs on core 0, and the web server) and the CC1101 all sit on SPI2; without
// this they collided and the portable panicked (Auto-Fix / Health Report reading the SD card).
// Re-entrant per task. The display takes it in flush_cb and the DMA-done ISR releases it.
void embed_bus_lock();
void embed_bus_unlock();
bool embed_bus_lock_for_display();    // flush_cb: false if the bus stayed busy (skip this flush)
void embed_bus_release_from_isr();    // DMA done / flush timeout
struct EmbedBusGuard { EmbedBusGuard() { embed_bus_lock(); } ~EmbedBusGuard() { embed_bus_unlock(); } };
lv_indev_t* embed_encoder_indev();
void embed_set_brightness(uint8_t level);   // 10..255
uint8_t embed_brightness();

// Power: BQ27220 fuel gauge + BQ25896 charger.
struct BattInfo {
  bool gauge = false;        // BQ27220 answered
  bool charger = false;      // BQ25896 answered
  int pct = -1;              // state of charge, %
  int mv = 0;                // cell voltage
  int ma = 0;                // + charging / - discharging
  int designMah = 0;         // what the gauge thinks the battery is
  int fullMah = 0;
  bool usb = false;          // external power present
  bool charging = false;
  bool full = false;
  float tempC = 0;
  bool estimated = false;    // pct came from the voltage curve, not the gauge's SoC
  int gaugeSoc = -1;         // raw SoC the gauge reported (before any fallback)
};
void power_begin();                       // PWR_EN on, charger set up (no watchdog, sane current)
void power_poll();                        // ~1 Hz
const BattInfo& power_info();
bool power_set_capacity(uint16_t mah);    // write design/full capacity into the gauge (unseal + CFG update)
void power_off();                         // ship mode: battery disconnected until USB is plugged in

// RGB ring around the knob.
void leds_begin();
void leds_status(uint8_t r, uint8_t g, uint8_t b, uint8_t mode);   // mode: 0 solid, 1 breathe, 2 spin
void leds_progress(int pct, uint8_t r, uint8_t g, uint8_t b);
void leds_off();
void leds_tick();                          // animation, from loop()
void leds_set_level(uint8_t level);        // global brightness 0..255 (0 = ring off)

// Speaker
void beep(uint16_t hz, uint16_t ms);       // non-blocking click/beep
void beep_enable(bool on);
