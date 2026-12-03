// T-Embed board services: shared SPI bus, microSD (ESP-IDF sdspi + FAT), the tablet HAL
// entry points the shared code calls (IO expander, touch, motion/sleep), LED ring, speaker.
#include "../app/app.h"
#include "../tablet/hal.h"
#include "../tablet/sdcard.h"
#include "board_tembed.h"
#include "embed.h"
#include "encoder.h"
#include <Arduino.h>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "driver/i2s_std.h"
#include "driver/ledc.h"
#include "driver/rmt_tx.h"
#include "driver/sdspi_host.h"
#include "esp_heap_caps.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"

// ---------------------------------------------------------------- shared SPI bus
static bool s_spiUp = false;
// ---------------------------------------------------------------- shared-bus lock
static SemaphoreHandle_t s_bus = nullptr;
static TaskHandle_t s_busOwner = nullptr;
static int s_busDepth = 0;
static volatile bool s_busDisplay = false;      // held by an in-flight display DMA flush

static void bus_init() {
  if (!s_bus) { s_bus = xSemaphoreCreateBinary(); xSemaphoreGive(s_bus); }
}
void embed_bus_lock() {
  bus_init();
  TaskHandle_t me = xTaskGetCurrentTaskHandle();
  if (s_busOwner == me) { s_busDepth++; return; }
  // 2 s is far longer than any single SD/radio/display operation; if it ever expires we proceed
  // rather than freeze the UI (and log it), but every normal path gets exclusive access.
  if (xSemaphoreTake(s_bus, pdMS_TO_TICKS(2000)) != pdTRUE) {
    Serial.println("[bus] lock timeout - proceeding");   // not holding it: unlock() won't give
    return;
  }
  s_busOwner = me;
  s_busDepth = 1;
}
void embed_bus_unlock() {
  if (!s_bus || s_busOwner != xTaskGetCurrentTaskHandle()) return;
  if (--s_busDepth > 0) return;
  s_busOwner = nullptr;
  xSemaphoreGive(s_bus);
}
bool embed_bus_lock_for_display() {
  bus_init();
  if (s_busOwner == xTaskGetCurrentTaskHandle()) return false;   // this task is mid SD/radio op
  if (xSemaphoreTake(s_bus, pdMS_TO_TICKS(250)) != pdTRUE) return false;
  s_busDisplay = true;
  return true;
}
void IRAM_ATTR embed_bus_release_from_isr() {
  if (!s_busDisplay) return;
  s_busDisplay = false;
  BaseType_t woken = pdFALSE;
  if (xPortInIsrContext()) { xSemaphoreGiveFromISR(s_bus, &woken); if (woken) portYIELD_FROM_ISR(); }
  else xSemaphoreGive(s_bus);
}

bool embed_spi_begin() {
  if (s_spiUp) return true;
  // Deselect every device on the bus before the first transaction.
  const int cs[] = {LCD_PIN_CS, SD_CS, CC1101_CS, NRF24_CS};
  for (int p : cs) { pinMode(p, OUTPUT); digitalWrite(p, HIGH); }
  spi_bus_config_t b = {};
  b.sclk_io_num = SPI_SCK;
  b.mosi_io_num = SPI_MOSI;
  b.miso_io_num = SPI_MISO;
  b.quadwp_io_num = -1;
  b.quadhd_io_num = -1;
  b.max_transfer_sz = LCD_H_RES * 40 * 2;
  s_spiUp = spi_bus_initialize(EMBED_SPI_HOST, &b, SPI_DMA_CH_AUTO) == ESP_OK;
  return s_spiUp;
}

// ---------------------------------------------------------------- "IO expander" / touch / IMU
// The tablet HAL has a CH422G expander, a touch panel and an accelerometer. On the T-Embed the
// "expander" is just the peripheral power switch, input is the knob, and there is no IMU.
bool exio_begin() {
  pinMode(BOARD_PWR_EN, OUTPUT);
  digitalWrite(BOARD_PWR_EN, HIGH);   // display, SD, radios, LEDs
  delay(20);
  return true;
}
void exio_set(uint8_t, bool) {}
bool touch_begin() { enc_begin(); return true; }
bool touch_read(int16_t&, int16_t&) { return false; }
bool adxl_begin() { return false; }
bool adxl_read(float&, float&, float&) { return false; }

// ---------------------------------------------------------------- screen sleep
// No IMU: the screen dims after a while without knob/key use and turns off after the sleep
// time; any input wakes it (and that input is swallowed). Never while a job runs.
static bool s_asleep = false, s_dim = false, s_inhibit = false, s_swallow = false;
static uint32_t s_lastAct = 0;
bool motion_asleep() { return s_asleep; }
void motion_begin() { s_lastAct = millis(); }
void motion_inhibit_sleep(bool on) { s_inhibit = on; if (on) s_lastAct = millis(); }
void motion_note_activity() {
  s_lastAct = millis();
  if (s_asleep || s_dim) {
    if (s_asleep) s_swallow = true;
    s_asleep = s_dim = false;
    display_backlight(true);
  }
}
bool motion_swallow_touch() {
  if (!s_swallow) return false;
  if (!enc_key_down()) s_swallow = false;   // released: stop swallowing
  return true;
}
void motion_poll() {
  // While asleep LVGL is paused, so poll the inputs here.
  if (s_asleep) {
    if (enc_take() != 0 || enc_key_down() || back_key_down()) motion_note_activity();
    return;
  }
  if (back_key_down()) s_lastAct = millis();
  const uint32_t idle = millis() - s_lastAct;
  if (s_inhibit || g_app.busy || g_app.set.sleepSec == 0) return;
  const uint32_t limit = (uint32_t)g_app.set.sleepSec * 1000u;
  if (!s_dim && idle > limit / 2) {
    s_dim = true;
    ledc_set_duty_and_update(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_7, embed_brightness() / 6 + 4, 0);
  }
  if (idle > limit) {
    s_asleep = true;
    display_backlight(false);
    leds_off();
  }
}

// ---------------------------------------------------------------- microSD (FAT via sdspi)
#define MNT "/sdcard"
static bool s_sd = false;
static sdmmc_card_t* s_card = nullptr;

static void full(const char* p, char* out, size_t cap) { snprintf(out, cap, MNT "%s%s", p[0] == '/' ? "" : "/", p); }

bool sd_begin() {
  if (s_sd) return true;
  if (!embed_spi_begin()) return false;
  sdmmc_host_t host = SDSPI_HOST_DEFAULT();
  host.slot = EMBED_SPI_HOST;
  host.max_freq_khz = 20000;
  sdspi_device_config_t dev = SDSPI_DEVICE_CONFIG_DEFAULT();
  dev.gpio_cs = (gpio_num_t)SD_CS;
  dev.host_id = EMBED_SPI_HOST;
  esp_vfs_fat_sdmmc_mount_config_t mc = {};
  mc.format_if_mount_failed = false;
  mc.max_files = 6;
  mc.allocation_unit_size = 16 * 1024;
  EmbedBusGuard g;
  s_sd = esp_vfs_fat_sdspi_mount(MNT, &host, &dev, &mc, &s_card) == ESP_OK;
  Serial.printf("[sd] %s\n", s_sd ? "mounted" : "no card / mount failed");
  return s_sd;
}
bool sd_present() { return s_sd; }
bool sd_exists(const char* path) {
  if (!s_sd) return false;
  EmbedBusGuard g;
  char f[160]; full(path, f, sizeof(f));
  struct stat st;
  return stat(f, &st) == 0;
}
uint64_t sd_size_mb() { return s_card ? ((uint64_t)s_card->csd.capacity * s_card->csd.sector_size) / (1024ULL * 1024ULL) : 0; }
long sd_file_size(const char* path) {
  if (!s_sd) return -1;
  EmbedBusGuard g;
  char f[160]; full(path, f, sizeof(f));
  struct stat st;
  if (stat(f, &st) != 0 || S_ISDIR(st.st_mode)) return -1;
  return (long)st.st_size;
}
char* sd_read(const char* path) {
  EmbedBusGuard g;
  long n = sd_file_size(path);
  if (n < 0) return nullptr;
  char f[160]; full(path, f, sizeof(f));
  FILE* fp = fopen(f, "rb");
  if (!fp) return nullptr;
  char* buf = (char*)heap_caps_malloc(n + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!buf) { fclose(fp); return nullptr; }
  size_t got = fread(buf, 1, n, fp);
  buf[got] = 0;
  fclose(fp);
  return buf;
}
static void ensure_dir(const char* full_path) {
  char d[160];
  snprintf(d, sizeof(d), "%s", full_path);
  for (char* p = d + strlen(MNT) + 1; *p; p++)
    if (*p == '/') { *p = 0; mkdir(d, 0777); *p = '/'; }
}
static bool put(const char* path, const char* data, size_t len, const char* mode) {
  if (!s_sd) return false;
  EmbedBusGuard g;
  char f[160]; full(path, f, sizeof(f));
  ensure_dir(f);
  FILE* fp = fopen(f, mode);
  if (!fp) return false;
  size_t w = fwrite(data, 1, len, fp);
  fclose(fp);
  return w == len;
}
bool sd_write(const char* path, const char* data, size_t len) { return put(path, data, len, "wb"); }
bool sd_append(const char* path, const char* data, size_t len) { return put(path, data, len, "ab"); }
static bool ext_match(const char* name, const char* exts) {
  size_t nl = strlen(name);
  const char* e = exts;
  while (*e) {
    const char* comma = strchr(e, ',');
    size_t el = comma ? (size_t)(comma - e) : strlen(e);
    if (el && nl >= el && strncasecmp(name + nl - el, e, el) == 0) return true;
    e = comma ? comma + 1 : e + el;
  }
  return false;
}
int sd_list(const char* dir, const char* exts, char* out, size_t cap) {
  out[0] = 0;
  if (!s_sd) return 0;
  EmbedBusGuard g;
  char f[160]; full(dir, f, sizeof(f));
  DIR* d = opendir(f);
  if (!d) return 0;
  size_t o = 0;
  int n = 0;
  while (struct dirent* e = readdir(d)) {
    if (e->d_type == DT_DIR) continue;
    if (!ext_match(e->d_name, exts)) continue;
    int need = snprintf(nullptr, 0, "%s%s/%s", o ? "\n" : "", dir, e->d_name);
    if (o + need + 1 > cap) break;
    o += snprintf(out + o, cap - o, "%s%s/%s", o ? "\n" : "", dir, e->d_name);
    n++;
  }
  closedir(d);
  return n;
}

// ---------------------------------------------------------------- WS2812 ring (RMT)
static rmt_channel_handle_t s_rmt = nullptr;
static rmt_encoder_handle_t s_copy = nullptr;
static uint8_t s_ledLevel = 60;
static uint8_t s_r = 0, s_g = 0, s_b = 0, s_mode = 0;
static int s_progress = -1;
static rmt_symbol_word_t s_sym[LED_COUNT * 24 + 1];

static void led_write(const uint8_t* grb) {
  if (!s_rmt) return;
  // 10 MHz resolution: 0 = 0.3us high / 0.9us low, 1 = 0.9 / 0.3, then a reset gap.
  int k = 0;
  for (int i = 0; i < LED_COUNT * 3; i++)
    for (int bit = 7; bit >= 0; bit--) {
      bool one = (grb[i] >> bit) & 1;
      s_sym[k].level0 = 1; s_sym[k].duration0 = one ? 9 : 3;
      s_sym[k].level1 = 0; s_sym[k].duration1 = one ? 3 : 9;
      k++;
    }
  s_sym[k].level0 = 0; s_sym[k].duration0 = 400; s_sym[k].level1 = 0; s_sym[k].duration1 = 400;
  rmt_transmit_config_t tc = {};
  rmt_transmit(s_rmt, s_copy, s_sym, sizeof(rmt_symbol_word_t) * (k + 1), &tc);
  rmt_tx_wait_all_done(s_rmt, 20);
}

void leds_begin() {
  rmt_tx_channel_config_t c = {};
  c.gpio_num = (gpio_num_t)LED_PIN;
  c.clk_src = RMT_CLK_SRC_DEFAULT;
  c.resolution_hz = 10 * 1000 * 1000;
  c.mem_block_symbols = 64;
  c.trans_queue_depth = 2;
  if (rmt_new_tx_channel(&c, &s_rmt) != ESP_OK) { s_rmt = nullptr; return; }
  rmt_copy_encoder_config_t ec = {};
  rmt_new_copy_encoder(&ec, &s_copy);
  rmt_enable(s_rmt);
  leds_off();
}
void leds_set_level(uint8_t level) { s_ledLevel = level; }
void leds_status(uint8_t r, uint8_t g, uint8_t b, uint8_t mode) { s_r = r; s_g = g; s_b = b; s_mode = mode; s_progress = -1; }
void leds_progress(int pct, uint8_t r, uint8_t g, uint8_t b) { s_progress = pct; s_r = r; s_g = g; s_b = b; }
void leds_off() {
  s_r = s_g = s_b = 0; s_progress = -1;
  uint8_t z[LED_COUNT * 3] = {0};
  led_write(z);
}
void leds_tick() {
  static uint32_t last = 0;
  const uint32_t now = millis();
  if (now - last < 40 || !s_rmt) return;
  last = now;
  uint8_t px[LED_COUNT * 3] = {0};
  auto set = [&](int i, uint16_t scale) {   // scale 0..256
    const uint16_t lv = (uint16_t)s_ledLevel * scale / 256;
    px[i * 3 + 0] = (uint8_t)(s_g * lv / 255);
    px[i * 3 + 1] = (uint8_t)(s_r * lv / 255);
    px[i * 3 + 2] = (uint8_t)(s_b * lv / 255);
  };
  if (motion_asleep() || s_ledLevel == 0) { led_write(px); return; }
  if (s_progress >= 0) {
    const int lit = (s_progress * LED_COUNT + 99) / 100;
    for (int i = 0; i < LED_COUNT; i++) set(i, i < lit ? 256 : 20);
  } else if (s_mode == 1) {
    const uint16_t ph = (now / 8) % 512, sc = ph < 256 ? ph : 511 - ph;
    for (int i = 0; i < LED_COUNT; i++) set(i, 24 + sc * 232 / 256);
  } else if (s_mode == 2) {
    const int head = (now / 90) % LED_COUNT;
    for (int i = 0; i < LED_COUNT; i++) {
      int dist = (head - i + LED_COUNT) % LED_COUNT;
      set(i, dist == 0 ? 256 : dist == 1 ? 90 : dist == 2 ? 30 : 0);
    }
  } else {
    for (int i = 0; i < LED_COUNT; i++) set(i, 256);
  }
  led_write(px);
}

// ---------------------------------------------------------------- speaker (I2S square wave)
static i2s_chan_handle_t s_i2s = nullptr;
static bool s_beepOn = true;
static volatile uint16_t s_hz = 0, s_ms = 0;
void beep_enable(bool on) {
  s_beepOn = on;
  if (!on && s_i2s) { i2s_channel_disable(s_i2s); i2s_channel_enable(s_i2s); }   // cut anything still playing
}
static void beep_task(void*) {
  int16_t buf[256];
  for (;;) {
    if (!s_hz || !s_i2s) { vTaskDelay(pdMS_TO_TICKS(10)); continue; }
    const uint32_t rate = 16000, total = rate * s_ms / 1000, half = rate / (2 * s_hz);
    uint32_t done = 0, ph = 0;
    while (done < total) {
      size_t n = 0;
      for (; n < 128 && done < total; n++, done++, ph++) {
        int16_t v = ((ph / half) & 1) ? 2500 : -2500;
        buf[n * 2] = buf[n * 2 + 1] = v;
      }
      size_t w;
      i2s_channel_write(s_i2s, buf, n * 4, &w, 50);
    }
    memset(buf, 0, sizeof(buf));
    size_t w;
    i2s_channel_write(s_i2s, buf, sizeof(buf), &w, 50);   // flush silence (no pop)
    s_hz = 0;
  }
}
void beep(uint16_t hz, uint16_t ms) {
  if (!s_beepOn) return;
  if (!s_i2s) {
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    cc.auto_clear = true;   // without this the DMA replays the last tone forever (endless beeping)
    if (i2s_new_channel(&cc, &s_i2s, nullptr) != ESP_OK) { s_i2s = nullptr; return; }
    i2s_std_config_t sc = {};
    sc.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000);
    sc.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
    sc.gpio_cfg.mclk = I2S_GPIO_UNUSED;
    sc.gpio_cfg.bclk = (gpio_num_t)I2S_BCLK;
    sc.gpio_cfg.ws = (gpio_num_t)I2S_LRCLK;
    sc.gpio_cfg.dout = (gpio_num_t)I2S_DOUT;
    sc.gpio_cfg.din = I2S_GPIO_UNUSED;
    i2s_channel_init_std_mode(s_i2s, &sc);
    i2s_channel_enable(s_i2s);
    xTaskCreatePinnedToCore(beep_task, "beep", 3072, nullptr, 2, nullptr, 0);
  }
  if (s_hz) return;   // one at a time
  s_ms = ms;
  s_hz = hz;
}

// The legacy hotspot-upload screen is a tablet thing; the T-Embed updates from GitHub or
// through its web page.
void fota_start() {}
