// T-Embed: ST7789 over SPI (esp_lcd) + LVGL + the rotary encoder as an LVGL encoder device.
// The SPI bus is shared with the SD card and the CC1101, so everything on it goes through
// the ESP-IDF SPI master driver (embed_spi_begin) - no Arduino SPI.
#include "../app/app.h"
#include "../tablet/hal.h"
#include "board_tembed.h"
#include "embed.h"
#include "encoder.h"
#include "tpms_radio.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "lvgl.h"
#include <Arduino.h>

extern "C" uint32_t fab_lv_tick(void) { return millis(); }

static esp_lcd_panel_io_handle_t s_io = nullptr;
static esp_lcd_panel_handle_t s_panel = nullptr;
static lv_disp_drv_t s_drv;
static lv_disp_draw_buf_t s_draw;
static lv_indev_drv_t s_encDrv;
static lv_indev_t* s_encIndev = nullptr;
static uint8_t s_rot = 0;
static uint8_t s_bright = 200;
static volatile uint32_t s_flushStart = 0;   // millis() when the current SPI flush began
static lv_color_t* b1 = nullptr;
static lv_color_t* b2 = nullptr;             // draw buffers (internal DMA RAM)

static bool on_flush_done(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t*, void* ctx) {
  s_flushStart = 0;
  embed_bus_release_from_isr();
  lv_disp_flush_ready((lv_disp_drv_t*)ctx);
  return false;
}

// While LVGL waits for the SPI DMA to finish, yield instead of spinning: a spinning loop task
// starved the idle task (task-watchdog reset). If a transfer never reports done (bus
// contention with the SD card), give up after 300 ms instead of hanging forever.
static void wait_cb(lv_disp_drv_t* drv) {
  vTaskDelay(1);
  if (s_flushStart && millis() - s_flushStart > 300) { s_flushStart = 0; embed_bus_release_from_isr(); lv_disp_flush_ready(drv); }
}

static void flush_cb(lv_disp_drv_t* drv, const lv_area_t* a, lv_color_t* px) {
  s_flushStart = millis();
  if (!s_panel) { lv_disp_flush_ready(drv); return; }
  // Wait for the SD card / radio to finish with the shared bus. If it stays busy, drop this
  // strip (LVGL redraws it next frame) rather than collide with the other transfer.
  if (!embed_bus_lock_for_display()) { s_flushStart = 0; lv_disp_flush_ready(drv); return; }
  esp_lcd_panel_draw_bitmap(s_panel, a->x1, a->y1, a->x2 + 1, a->y2 + 1, px);   // DMA; ready in callback
}

// Knob as an LVGL encoder: turn = focus next/prev (or change a value in edit mode),
// press = click. Waking the screen swallows that first input.
static void enc_read_cb(lv_indev_drv_t*, lv_indev_data_t* d) {
  int diff = enc_take();
  bool key = enc_key_down();
  if (diff || key) motion_note_activity();
  if (motion_swallow_touch()) { diff = 0; key = false; }
  if (diff) beep(3200, 3);   // soft tick only for a real knob step (not for screen refreshes)
  d->enc_diff = (int16_t)diff;
  d->state = key ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;
}

lv_indev_t* embed_encoder_indev() { return s_encIndev; }

static void apply_orientation() {
  if (!s_panel) return;
  // Landscape: swap X/Y. rotation 0 = knob on the right, 2 = flipped (knob on the left).
  const bool flip = (s_rot == 2);
  esp_lcd_panel_swap_xy(s_panel, true);
  esp_lcd_panel_mirror(s_panel, flip, !flip);   // LilyGO factory rotation 3 = MV|MY; flipped = 1 = MV|MX
  esp_lcd_panel_set_gap(s_panel, 0, LCD_GAP);
}

static void backlight_init() {
  ledc_timer_config_t t = {};
  t.speed_mode = LEDC_LOW_SPEED_MODE;
  t.duty_resolution = LEDC_TIMER_8_BIT;
  t.timer_num = LEDC_TIMER_1;
  t.freq_hz = 20000;
  t.clk_cfg = LEDC_AUTO_CLK;
  ledc_timer_config(&t);
  ledc_channel_config_t c = {};
  c.gpio_num = LCD_PIN_BL;
  c.speed_mode = LEDC_LOW_SPEED_MODE;
  c.channel = LEDC_CHANNEL_7;
  c.timer_sel = LEDC_TIMER_1;
  c.duty = 0;
  ledc_channel_config(&c);
}

void embed_set_brightness(uint8_t level) {
  s_bright = level < 10 ? 10 : level;
  ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_7, s_bright);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_7);
}
uint8_t embed_brightness() { return s_bright; }

void display_backlight(bool on) {
  ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_7, on ? s_bright : 0);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_7);
}

bool display_begin() {
  if (!embed_spi_begin()) return false;
  backlight_init();

  esp_lcd_panel_io_spi_config_t io = {};
  io.cs_gpio_num = LCD_PIN_CS;
  io.dc_gpio_num = LCD_PIN_DC;
  io.spi_mode = 0;
  io.pclk_hz = LCD_SPI_HZ;
  io.trans_queue_depth = 4;
  io.lcd_cmd_bits = 8;
  io.lcd_param_bits = 8;
  io.on_color_trans_done = on_flush_done;
  io.user_ctx = &s_drv;
  if (esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)EMBED_SPI_HOST, &io, &s_io) != ESP_OK) return false;

  esp_lcd_panel_dev_config_t pc = {};
  pc.reset_gpio_num = LCD_PIN_RST;
  pc.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
  pc.bits_per_pixel = 16;
  if (esp_lcd_new_panel_st7789(s_io, &pc, &s_panel) != ESP_OK) return false;
  esp_lcd_panel_reset(s_panel);
  esp_lcd_panel_init(s_panel);
  esp_lcd_panel_invert_color(s_panel, true);   // IPS panel
  apply_orientation();
  esp_lcd_panel_disp_on_off(s_panel, true);

  // Two small DMA-capable draw buffers in internal RAM (SPI DMA can't read PSRAM fast enough).
  const size_t lines = 20, px = (size_t)LCD_H_RES * lines;
  b1 = (lv_color_t*)heap_caps_malloc(px * sizeof(lv_color_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  b2 = (lv_color_t*)heap_caps_malloc(px * sizeof(lv_color_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  if (!b1) return false;

  lv_init();
  lv_disp_draw_buf_init(&s_draw, b1, b2, px);
  lv_disp_drv_init(&s_drv);
  s_drv.hor_res = LCD_H_RES;
  s_drv.ver_res = LCD_V_RES;
  s_drv.flush_cb = flush_cb;
  s_drv.wait_cb = wait_cb;
  s_drv.draw_buf = &s_draw;
  lv_disp_drv_register(&s_drv);

  lv_indev_drv_init(&s_encDrv);
  s_encDrv.type = LV_INDEV_TYPE_ENCODER;
  s_encDrv.read_cb = enc_read_cb;
  s_encIndev = lv_indev_drv_register(&s_encDrv);
  return true;
}

void display_stop() {
  tpms_radio_sleep();
  // Only used right before a firmware download/install, which always ends in a reboot:
  // also hand the ~25 KB of internal DMA draw buffers back to WiFi/TLS.
  display_backlight(false);
  if (s_panel) {
    esp_lcd_panel_disp_on_off(s_panel, false);
    esp_lcd_panel_del(s_panel);
    s_panel = nullptr;
    if (b2) { heap_caps_free(b2); b2 = nullptr; }
    if (b1) { heap_caps_free(b1); b1 = nullptr; }
  }
}

void display_set_rotation(uint8_t q) {
  s_rot = (q == 2) ? 2 : 0;
  apply_orientation();
  lv_obj_invalidate(lv_scr_act());
}
