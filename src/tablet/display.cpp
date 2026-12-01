// RGB panel (esp_lcd) + LVGL display and touch input.
#include "../app/app.h"
#include "board.h"
#include "hal.h"
#include "sdcard.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "lvgl.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <Arduino.h>

extern "C" uint32_t fab_lv_tick(void) { return millis(); }

static esp_lcd_panel_handle_t s_panel = nullptr;
static lv_disp_drv_t s_drv;
static lv_disp_draw_buf_t s_draw;
static lv_indev_drv_t s_indev;
// Two-semaphore vsync handshake (the Espressif-documented tear-free double-buffer method):
// the GUI signals a finished frame, then blocks until the panel reaches vertical blanking,
// and only THEN swaps framebuffers -- so the swap always lands in the blanking interval.
static SemaphoreHandle_t s_vsyncEnd = nullptr;   // given by the ISR once the GUI is ready
static SemaphoreHandle_t s_guiReady = nullptr;   // given by flush when a frame is finished

static IRAM_ATTR bool on_vsync_cb(esp_lcd_panel_handle_t, const esp_lcd_rgb_panel_event_data_t*, void*) {
  BaseType_t hp = pdFALSE;
  if (s_guiReady && s_vsyncEnd && xSemaphoreTakeFromISR(s_guiReady, &hp) == pdTRUE)
    xSemaphoreGiveFromISR(s_vsyncEnd, &hp);
  return hp == pdTRUE;
}

static void flush_cb(lv_disp_drv_t* drv, const lv_area_t* area, lv_color_t* color_map) {
  // One scanned framebuffer + a SEPARATE off-screen draw buffer. LVGL renders the dirty region
  // into the draw buffer (never into the live buffer, so there is no in-place render-vs-scan
  // race -> no bottom-band corruption), then we copy just that region into the framebuffer the
  // panel scans. With num_fbs==1, draw_bitmap is a plain memcpy into the active buffer -- no
  // buffer swap, so the driver never restarts the panel DMA -> no flash/"graphical reset".
  // Worst case on a redraw is a one-frame tear inside the copied rectangle, then it is clean.
  esp_lcd_panel_draw_bitmap(s_panel, area->x1, area->y1, area->x2 + 1, area->y2 + 1, color_map);
  lv_disp_flush_ready(drv);
}

static void touch_cb(lv_indev_drv_t*, lv_indev_data_t* data) {
  int16_t x, y;
  bool down = touch_read(x, y);
  if (down) motion_note_activity();
  if (down && motion_swallow_touch()) down = false;  // the touch that woke the screen does nothing else
  data->point.x = x;
  data->point.y = y;
  data->state = down ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;
}

bool display_begin() {
  esp_lcd_rgb_panel_config_t cfg = {};
  cfg.clk_src = LCD_CLK_SRC_DEFAULT;
  cfg.timings.pclk_hz = LCD_PCLK_HZ;
  cfg.timings.h_res = LCD_H_RES;
  cfg.timings.v_res = LCD_V_RES;
  cfg.timings.hsync_pulse_width = LCD_HSYNC_PULSE;
  cfg.timings.hsync_back_porch = LCD_HSYNC_BACK;
  cfg.timings.hsync_front_porch = LCD_HSYNC_FRONT;
  cfg.timings.vsync_pulse_width = LCD_VSYNC_PULSE;
  cfg.timings.vsync_back_porch = LCD_VSYNC_BACK;
  cfg.timings.vsync_front_porch = LCD_VSYNC_FRONT;
  cfg.timings.flags.pclk_active_neg = 1;
  cfg.data_width = 16;
  cfg.bits_per_pixel = 16;
  // One framebuffer, no swap -> the driver never restarts the panel DMA, so the screen never
  // blanks/resets on a change. Safe to scroll-shear-free because the UI is paged, not scrolled.
  // One framebuffer (see flush_cb): the panel scans it continuously and it is never swapped,
  // so there is no DMA restart and no flash. LVGL draws into a separate off-screen buffer, so
  // it never writes the live buffer mid-scan. Bounce buffers were tried and smear repeated
  // lines down the screen (refill can't keep up); 2-FB swap is clean but flashes on every
  // redraw. This single-FB + off-screen-draw path avoids both.
  cfg.num_fbs = 1;
  cfg.bounce_buffer_size_px = 0;
  cfg.hsync_gpio_num = LCD_PIN_HSYNC;
  cfg.vsync_gpio_num = LCD_PIN_VSYNC;
  cfg.de_gpio_num = LCD_PIN_DE;
  cfg.pclk_gpio_num = LCD_PIN_PCLK;
  cfg.disp_gpio_num = -1;
  const int pins[16] = LCD_DATA_PINS;
  for (int i = 0; i < 16; i++) cfg.data_gpio_nums[i] = pins[i];
  cfg.flags.fb_in_psram = 1;
  if (esp_lcd_new_rgb_panel(&cfg, &s_panel) != ESP_OK) return false;
  s_vsyncEnd = xSemaphoreCreateBinary();
  s_guiReady = xSemaphoreCreateBinary();
  esp_lcd_rgb_panel_event_callbacks_t cbs = {};
  cbs.on_vsync = on_vsync_cb;
  esp_lcd_rgb_panel_register_event_callbacks(s_panel, &cbs, nullptr);
  if (esp_lcd_panel_reset(s_panel) != ESP_OK || esp_lcd_panel_init(s_panel) != ESP_OK) return false;
  delay(120);  // let the panel scan a few frames before the first buffer swap (avoids a
               // cold-boot panic when the very first draw_bitmap swaps an unsettled DMA)

  // Off-screen LVGL draw buffer, SEPARATE from the scanned framebuffer. Prefer a band in fast
  // internal RAM (less render lag); fall back to a full-screen buffer in PSRAM if internal RAM
  // is too fragmented to serve it. Either way LVGL renders here, then flush_cb copies into the FB.
  static lv_color_t* s_drawbuf = nullptr;
  size_t bufPx = (size_t)LCD_H_RES * 10;  // ~10 lines (~20KB) -- small enough to leave a big
                                          // contiguous internal block free for the 24KB AbModule
                                          // and LVGL, which avoids low-memory panics.
  s_drawbuf = (lv_color_t*)heap_caps_malloc(bufPx * sizeof(lv_color_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!s_drawbuf) {
    bufPx = (size_t)LCD_H_RES * LCD_V_RES;  // full screen in PSRAM
    s_drawbuf = (lv_color_t*)heap_caps_malloc(bufPx * sizeof(lv_color_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  }
  if (!s_drawbuf) return false;

  lv_init();
  lv_disp_drv_init(&s_drv);
  lv_disp_draw_buf_init(&s_draw, s_drawbuf, nullptr, bufPx);
  s_drv.hor_res = LCD_H_RES;
  s_drv.ver_res = LCD_V_RES;
  s_drv.flush_cb = flush_cb;
  s_drv.draw_buf = &s_draw;
  // Partial mode: direct_mode and full_refresh both OFF (s_drv is zero-initialised). LVGL
  // renders only dirty areas into s_drawbuf; flush_cb copies each into the single framebuffer.
  // No sw_rotate in direct mode (it needs a separate buffer). Orientation is the
  // panel's native scan; the manual rotation setting is handled in display_set_rotation.
  lv_disp_drv_register(&s_drv);

  lv_indev_drv_init(&s_indev);
  s_indev.type = LV_INDEV_TYPE_POINTER;
  s_indev.read_cb = touch_cb;
  lv_indev_drv_register(&s_indev);
  return true;
}

void display_backlight(bool on) { exio_set(EXIO_BACKLIGHT, on); }

void display_stop() {
  // Tear the RGB panel down so its continuous framebuffer DMA out of PSRAM stops.
  // Flash and PSRAM share the ESP32-S3 memory controller: while the panel is scanning,
  // firmware flash writes (OTA) are starved and the upload stalls. The firmware always
  // reboots right after an OTA attempt, so losing the live panel here is harmless.
  if (s_panel) {
    esp_lcd_panel_del(s_panel);
    s_panel = nullptr;
  }
  display_backlight(false);
}

void display_set_rotation(uint8_t) {
  // Direct-mode rendering draws straight into the framebuffer, so LVGL software
  // rotation isn't available. Orientation is the panel's native scan for now; if it
  // needs flipping we'll revisit with a rotation that works in this mode.
}
