// Ford as-built programmer - tablet firmware (Waveshare ESP32-S3-Touch-LCD-7).
#include "../app/app.h"
#include "../ui/ui.h"
#include "../ui/ui_internal.h"
#include "board.h"
#include "hal.h"
#include "ota.h"
#include "lvgl.h"
#include <Arduino.h>
#include <Wire.h>
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "mbedtls/platform.h"
#if defined(BOARD_TEMBED)
#include "../embed/embed.h"
#include "../embed/encoder.h"
#include "../embed/tpms_radio.h"
#endif

// HTTPS (GitHub updates, online VIN lookup) needs ~40 KB for mbedTLS, and this core build
// forces it into internal RAM - which BLE + WiFi + the display leave too little of
// ("Could not reach GitHub"). Route the big TLS buffers (records, certs) to PSRAM and keep
// small allocations internal.
static void* tls_calloc(size_t n, size_t size) {
  const size_t total = n * size;
  void* p = nullptr;
  // Everything goes to PSRAM: with BLE + WiFi + the panel up, even the handshake's many
  // small allocations exhausted internal RAM (2 KB threshold still failed with BLE linked).
  (void)total;
  p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) p = heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!p) p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p;
}
static void tls_free(void* p) { heap_caps_free(p); }

// ---- Crash capture -----------------------------------------------------------------
// The last 24 log lines are mirrored into RTC memory, which survives a panic, watchdog
// or brownout reset. If the previous run ended that way, they're saved to SD as
// /logs/crash_<build>_NNN.txt and served at /crash, so a crash explains itself.
#include "esp_core_dump.h"
#define CRASH_LINES 24
#define CRASH_W 112
struct CrashRing { uint32_t magic; uint32_t head; char lines[CRASH_LINES][CRASH_W]; };
RTC_NOINIT_ATTR static CrashRing s_crash;
char* g_crashText = nullptr;          // previous run's tail (PSRAM), or nullptr
static void crash_mirror(const char* line) {
  strncpy(s_crash.lines[s_crash.head % CRASH_LINES], line, CRASH_W - 1);
  s_crash.lines[s_crash.head % CRASH_LINES][CRASH_W - 1] = 0;
  s_crash.head++;
}
static void crash_collect(uint32_t reason) {
  const bool crashed = reason == ESP_RST_PANIC || reason == ESP_RST_INT_WDT || reason == ESP_RST_TASK_WDT ||
                       reason == ESP_RST_WDT || reason == ESP_RST_BROWNOUT;
  if (crashed && s_crash.magic == 0xC4A5F00Du && s_crash.head) {
    g_crashText = (char*)heap_caps_malloc(CRASH_LINES * CRASH_W + 900, MALLOC_CAP_SPIRAM);
    if (g_crashText) {
      static const char* names[] = {"?", "power-on", "external", "software", "PANIC (crash)", "interrupt watchdog",
                                    "task watchdog", "watchdog", "deep sleep", "BROWNOUT (low power)", "SDIO"};
      const int cap = CRASH_LINES * CRASH_W + 900;
      int o = snprintf(g_crashText, 160, "# previous run ended by: %s (reset reason %u), build %d\n",
                       reason < 11 ? names[reason] : "?", (unsigned)reason, (int)FW_BUILD);
      // Where it died: the panic handler writes a core dump to the coredump partition. Its summary
      // names the task and gives the backtrace; decode with
      //   xtensa-esp32s3-elf-addr2line -pfiaC -e firmware.elf <addresses>
      esp_core_dump_summary_t* sum = (esp_core_dump_summary_t*)heap_caps_malloc(sizeof(esp_core_dump_summary_t), MALLOC_CAP_SPIRAM);
      if (sum && esp_core_dump_image_check() == ESP_OK && esp_core_dump_get_summary(sum) == ESP_OK) {
        o += snprintf(g_crashText + o, cap - o, "# crashed task: %s  PC 0x%08lx  cause %lu  addr 0x%08lx\n# backtrace:",
                      sum->exc_task, (unsigned long)sum->exc_pc, (unsigned long)sum->ex_info.exc_cause,
                      (unsigned long)sum->ex_info.exc_vaddr);
        for (uint32_t i = 0; i < sum->exc_bt_info.depth && i < 16; i++)
          o += snprintf(g_crashText + o, cap - o, " 0x%08lx", (unsigned long)sum->exc_bt_info.bt[i]);
        o += snprintf(g_crashText + o, cap - o, "%s\n", sum->exc_bt_info.corrupted ? " (corrupted)" : "");
      }
      if (sum) heap_caps_free(sum);
      uint32_t n = s_crash.head < CRASH_LINES ? s_crash.head : CRASH_LINES;
      for (uint32_t i = s_crash.head - n; i < s_crash.head; i++)
        o += snprintf(g_crashText + o, cap - o, "%s\n", s_crash.lines[i % CRASH_LINES]);
    }
  }
  memset(&s_crash, 0, sizeof(s_crash));
  s_crash.magic = 0xC4A5F00Du;
  esp_core_dump_image_erase();   // so an old dump is never reported against a later crash
}
#include "esp_heap_caps.h"
#include "../app/fab_log.h"

bool platform_begin();
void platform_load_settings();
void platform_drain_ui();
bool fw_dark_requested();
void fw_go_dark();
bool fw_dark();
void platform_console_poll();

// The Arduino loop task runs setup(), lv_timer_handler(), and our deferred page
// rebuilds. Selecting a module runs the database load AND a full LVGL page rebuild
// (flex layout recurses) on this stack; 16 KB overflowed the canary there. The DBs
// now live on the SD card instead of internal RAM, so there is headroom to raise this
// to 24 KB -- enough for the rebuild without starving the WiFi/BLE stacks or LCD DMA.
SET_LOOP_TASK_STACK_SIZE(24 * 1024);

// Progress breadcrumb in RTC memory: survives a watchdog/panic reset so /stat can
// report the last stage reached before a crash. Numbers: 10-13 app_select_db stages,
// 20 before page rebuild, 21 after, 9 idle in loop.
RTC_NOINIT_ATTR uint32_t g_dbgCrumb;
RTC_NOINIT_ATTR uint32_t g_lastCrumb;   // crumb value frozen at the previous reset
RTC_NOINIT_ATTR uint32_t g_lastReset;   // esp_reset_reason() of the previous boot
void dbg_crumb(uint32_t c) { g_dbgCrumb = c; }

void setup() {
  // Snapshot the breadcrumb that survived the last reset BEFORE the loop overwrites it,
  // so /stat can report where a watchdog/panic crash actually froze.
  mbedtls_platform_set_calloc_free(tls_calloc, tls_free);   // before anything uses TLS
  g_lastReset = (uint32_t)esp_reset_reason();
  g_lastCrumb = g_dbgCrumb;
  Serial.begin(115200);
  Serial.println("\n[fab] Ford as-built programmer " FAB_VERSION);
  // Diagnostic logger: a 48 KB ring buffer in PSRAM (keeps internal RAM free). Captures
  // toasts, navigation, jobs and link activity; pull it from /log, Save-to-SD, or the
  // on-screen Diagnostics viewer. Falls back silently if PSRAM is unavailable.
  {
    const size_t kLogBytes = 48 * 1024;
    void* logbuf = heap_caps_malloc(kLogBytes, MALLOC_CAP_SPIRAM);
    if (logbuf) fab_log_init(logbuf, kLogBytes);
    crash_collect(g_lastReset);
    fab_log_set_mirror(crash_mirror);
    LOGI("BOOT", "fw=%d reset=%u lastcrumb=%u " FAB_VERSION,
         (int)FW_BUILD, (unsigned)g_lastReset, (unsigned)g_lastCrumb);
  }
  Wire.begin(I2C_SDA, I2C_SCL, I2C_HZ);
  if (!exio_begin()) Serial.println("[fab] IO expander not found");
#if defined(BOARD_TEMBED)
  power_begin();
  leds_begin();
  leds_status(212, 175, 55, 1);   // gold breathing while it boots
#endif
  bool fs = platform_begin();
  platform_load_settings();
  if (g_crashText) {                      // save the previous run's crash trail to SD
    char path[64];
    if (plat_sd_present()) {
      for (int n = 1; n < 1000; n++) {
        snprintf(path, sizeof(path), "/logs/crash_%d_%03d.txt", (int)FW_BUILD, n);
        if (!plat_sd_exists(path)) break;
      }
      plat_write_sd(path, g_crashText, strlen(g_crashText));
      LOGW("BOOT", "previous run crashed - trail saved to %s (also at /crash)", path);
    }
  }
  plat_wifi_profiles_load();   // remembered networks (stored separately from settings)
  if (!display_begin()) {
    Serial.println("[fab] display init failed");
    for (;;) delay(1000);
  }
  if (!touch_begin()) Serial.println("[fab] touch controller not found");
#if defined(BOARD_TEMBED)
  enc_config(plat_flag_get("enc4", false) ? 4 : plat_flag_get("enc1", false) ? 1 : 2, plat_flag_get("encinv", false));
  beep_enable(plat_flag_get("beep", true));
  tpms_radio_begin();
#endif
  motion_begin();
  if (!g_app.set.autoRotate) display_set_rotation(g_app.set.rotation);
  else g_app.set.rotation = 0;
  app_init();
#if defined(BOARD_TEMBED)
  if (!g_app.set.wifiSsid[0]) ota_setup_ap_start();   // no keyboard: phone sets the network
#endif
  // First boot after a (new) firmware: land on the setup wizard instead of the app.
  if (plat_setup_version() < FW_SETUP_VERSION) g_app.page = Page::Setup;
  display_backlight(true);
  ui_boot_sequence();        // TinkerHaus logo -> performance splash
  ui_init();
  lv_timer_handler();
  ota_begin_wifi();  // join the saved WiFi in the background; run the OTA server once up
  if (!fs) ui_toast("Storage could not be mounted - backups unavailable", true);
#if !defined(BOARD_TEMBED)   // the pocket UI has no as-built editor, so it doesn't need them
  else if (g_app.dbCount == 0) ui_toast("No feature databases found. Upload the filesystem image (see README).", true);
#endif
}

void loop() {
  // While a firmware upload is in flight, do NOTHING but service the web server, back to back,
  // with no delay and no other work. Otherwise the per-loop delay + UI/motion polling starve
  // handleClient(), the TCP receive window backs up, and the upload stalls partway (~7%).
  if (ota_flashing()) {
    dbg_crumb(36);
    ota_loop();
    return;
  }
  // Firmware download with the screen off (see fwupdate.cpp): stop the panel when asked,
  // then only keep WiFi + the job queue moving - no LVGL rendering until the reboot.
  if (fw_dark_requested()) fw_go_dark();
  if (fw_dark()) {
    ota_loop();
    platform_drain_ui();   // carries the "install now" hand-off from the worker
    delay(2);
    return;
  }

  // Auto-link to the BLE dongle whenever it's powered and in range - no manual pairing,
  // works with or without a vehicle connected. Retries on a cooldown while unlinked and
  // stops once connected. The user can still pick Demo/Direct manually (we don't override
  // a Demo session), and auto-link can be turned off in Settings.
  if (g_app.set.autoLink && !g_app.busy && !g_app.autoLinking && g_app.linkKind != LinkKind::Demo &&
      (g_app.linkStatus == LinkStatus::Disconnected || g_app.linkStatus == LinkStatus::Error)) {
    static uint32_t s_nextAutoLink = 3000;  // first attempt ~3s after boot
    if (millis() >= s_nextAutoLink) {
      s_nextAutoLink = millis() + 12000;    // quiet retry every ~12 s until it links
      app_auto_connect();
    }
  }

  // Process a deferred module tap here, at the top of the loop stack (not nested in
  // LVGL's event dispatch), so the database load + page rebuild has the full stack.
  if (g_app.pendingModule >= 0) {
    int idx = g_app.pendingModule;
    g_app.pendingModule = -1;
    app_select_module(idx);
    g_app.page = Page::AsBuilt;
    dbg_crumb(20);
    if (g_app.linkStatus == LinkStatus::Connected && !g_app.ab.loaded && !g_app.busy) app_request(JobKind::ReadAb);
    else ui_refresh();
    dbg_crumb(21);
  }
  if (g_app.pendingRotation >= 0) {
    dbg_crumb(40);
    g_app.set.rotation = (uint8_t)g_app.pendingRotation;
    g_app.pendingRotation = -1;
    dbg_crumb(41);
    plat_settings_changed();                   // persist only (no WiFi side-effects now)
    dbg_crumb(42);
    display_set_rotation(g_app.set.rotation);  // no-op in this display mode; real rotation is a follow-up
    dbg_crumb(43);
    // No ui_rebuild: rotation doesn't change the layout yet, and a full rebuild here is what
    // was hanging the render. Nothing else to repaint.
  }
  if (g_app.pendingWifiApply) {
    dbg_crumb(44);
    g_app.pendingWifiApply = false;
    plat_settings_changed();   // persist the new SSID/password
    dbg_crumb(45);
    plat_wifi_apply();         // (re)connect here, outside the LVGL event dispatch (doing it there crashes)
    app_wifi_save_current();   // remember this network for one-tap reconnect
    dbg_crumb(46);
  }
  // While an upload is being flashed the panel is torn down: don't run posted UI work
  // (page rebuilds) against it - that tripped the interrupt watchdog before the clean reboot.
  dbg_crumb(30); if (!ota_flashing()) platform_drain_ui();
  dbg_crumb(31); motion_poll();
  dbg_crumb(32); platform_console_poll();
  dbg_crumb(33); ota_loop();  // keep WiFi up and serve firmware uploads
  dbg_crumb(34); if (!motion_asleep() && !ota_flashing()) lv_timer_handler();
  dbg_crumb(35);
#if defined(BOARD_TEMBED)
  leds_tick();
  { EmbedBusGuard g; tpms_radio_poll(); }   // shared SPI bus with the SD card and screen
  static uint32_t s_nextPwr = 0;
  if (millis() >= s_nextPwr) { s_nextPwr = millis() + 2000; power_poll(); }
#endif
  delay(motion_asleep() ? 20 : 5);
}
