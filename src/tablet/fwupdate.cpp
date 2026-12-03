// Firmware self-update from GitHub (tablet build 1035).
//
// CI force-pushes the latest app images + manifest.txt to the repo's `fw-latest` branch.
// The tablet:
//   1. downloads manifest.txt (verified HTTPS, ESP-IDF certificate bundle),
//   2. downloads tablet_app.bin into PSRAM with the screen still running (progress bar),
//      resuming with an HTTP Range request if the connection drops,
//   3. checks size + MD5 and that it really is an app image,
//   4. only then stops the panel's PSRAM DMA and writes the image to the OTA slot
//      (a few seconds), and reboots.
// A failed or interrupted download never touches flash.
#include "../app/app.h"
#include "../app/fab_log.h"
#include "hal.h"
#include "links.h"
#include "bridge.h"
#include "fw_image.h"
#include <Arduino.h>
#include <WiFi.h>
#include <Update.h>
#include <MD5Builder.h>
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"

#define FW_BASE_URL "https://raw.githubusercontent.com/tnap1979/ford-asbuilt-esp32-tablet/fw-latest/"

static uint8_t* s_img = nullptr;     // verified tablet image in PSRAM, ready to install
// "Dark download": the RGB panel's framebuffer DMA saturates the PSRAM bus that TLS, the
// WiFi buffers and the image all live on, so with the screen running the download crawled
// at ~2-3 KB/s. The worker asks the main loop to stop the panel (s_darkReq), downloads with
// the screen off, then installs and reboots - success or failure - into a fresh screen.
static volatile bool s_darkReq = false, s_dark = false;
bool fw_dark_requested() { return s_darkReq && !s_dark; }
void fw_go_dark() { display_stop(); s_dark = true; }
bool fw_dark() { return s_dark; }
static bool dark_fail(char* err) {
  if (s_dark) {          // no screen to show the error on: log it and start over clean
    LOGE("FW", "dark download failed: %s - rebooting into the current build", err);
    delay(500);
    ESP.restart();
  }
  return false;
}
static uint32_t s_imgLen = 0;

static char s_netErr[80] = "";   // detail of the last connection failure

static esp_http_client_handle_t open_url(const char* url, uint32_t from, int* status) {
  s_netErr[0] = 0;
  esp_http_client_config_t cfg = {};
  cfg.url = url;
  cfg.timeout_ms = 15000;
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.buffer_size = 4096;
  esp_http_client_handle_t c = esp_http_client_init(&cfg);
  if (!c) return nullptr;
  if (from) {
    char r[40];
    snprintf(r, sizeof(r), "bytes=%u-", (unsigned)from);
    esp_http_client_set_header(c, "Range", r);
  }
  esp_err_t e = esp_http_client_open(c, 0);
  if (e != ESP_OK) {
    snprintf(s_netErr, sizeof(s_netErr), "%s, internal RAM %u KB free (largest %u KB)", esp_err_to_name(e),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
    LOGW("FW", "connect failed: %s", s_netErr);
    esp_http_client_cleanup(c);
    return nullptr;
  }
  esp_http_client_fetch_headers(c);
  *status = esp_http_client_get_status_code(c);
  return c;
}

static void close_url(esp_http_client_handle_t c) {
  if (!c) return;
  esp_http_client_close(c);
  esp_http_client_cleanup(c);
}

static void kv(const char* text, const char* key, char* out, size_t cap) {
  out[0] = 0;
  char k[32];
  snprintf(k, sizeof(k), "%s=", key);
  const char* p = strstr(text, k);
  if (!p) return;
  p += strlen(k);
  size_t i = 0;
  while (p[i] && p[i] != '\n' && p[i] != '\r' && i + 1 < cap) { out[i] = p[i]; i++; }
  out[i] = 0;
}

bool plat_fw_check(FwManifest* m, char* err, size_t cap) {
  if (!plat_ota_ip()[0]) { snprintf(err, cap, DEV_NAME_CAP " is not on WiFi (Settings)"); return false; }
  int st = 0;
  esp_http_client_handle_t c = nullptr;
  for (int attempt = 0; attempt < 3 && !c; attempt++) {   // DNS/TLS can hiccup right after WiFi joins
    if (attempt) delay(1500);
    c = open_url(FW_BASE_URL "manifest.txt", 0, &st);
  }
  if (!c) { snprintf(err, cap, "Could not reach GitHub: %s", s_netErr); return false; }
  if (st != 200) { close_url(c); snprintf(err, cap, "GitHub answered HTTP %d", st); return false; }
  char buf[1024];
  int n = 0, r;
  while (n < (int)sizeof(buf) - 1 && (r = esp_http_client_read(c, buf + n, sizeof(buf) - 1 - n)) > 0) n += r;
  buf[n] = 0;
  close_url(c);
  char v[40];
// The T-Embed reads its own image from the same manifest (embed_*), into the same fields.
#if defined(BOARD_TEMBED)
#define FWK(x) "embed_" x
#define FW_DEFAULT_BIN "embed_app.bin"
#else
#define FWK(x) "tablet_" x
#define FW_DEFAULT_BIN "tablet_app.bin"
#endif
  kv(buf, FWK("build"), v, sizeof(v));   m->tabletBuild = atoi(v);
  kv(buf, FWK("size"), v, sizeof(v));    m->tabletSize = (uint32_t)atol(v);
  kv(buf, FWK("md5"), m->tabletMd5, sizeof(m->tabletMd5));
  kv(buf, "dongle_version", m->dongleVersion, sizeof(m->dongleVersion));
  kv(buf, "dongle_size", v, sizeof(v));    m->dongleSize = (uint32_t)atol(v);
  kv(buf, "commit", m->commit, sizeof(m->commit));
  kv(buf, "date", m->date, sizeof(m->date));
  kv(buf, FWK("url"), m->tabletUrl, sizeof(m->tabletUrl));
  kv(buf, "dongle_url", m->dongleUrl, sizeof(m->dongleUrl));
  if (!m->tabletBuild || !m->tabletSize || strlen(m->tabletMd5) != 32) {
    snprintf(err, cap, "Update manifest incomplete");
    return false;
  }
  return true;
}

bool plat_fw_download_tablet(const FwManifest& m, void (*progress)(int pct, const char* text),
                             char* err, size_t cap) {
  if (s_img) { heap_caps_free(s_img); s_img = nullptr; s_imgLen = 0; }
  s_img = (uint8_t*)heap_caps_malloc(m.tabletSize, MALLOC_CAP_SPIRAM);
  if (!s_img) { snprintf(err, cap, "Not enough PSRAM for the image"); return false; }
  if (progress) progress(4, "Screen turns OFF while it downloads (about a minute), then it reboots by itself");
  delay(2500);
  s_darkReq = true;
  for (int i = 0; i < 40 && !s_dark; i++) delay(50);   // main loop stops the panel
  link_ble_release();     // whole radio + its RAM for WiFi (we reboot afterwards anyway)
  WiFi.setSleep(false);   // full-speed radio for the download (power-save makes it crawl)
  LOGI("FW", "download starting, screen %s, WiFi %d dBm", s_dark ? "off" : "still on", (int)WiFi.RSSI());
  const uint32_t t0 = millis();
  uint32_t got = 0;
  int retries = 0, fails = 0;          // fails = consecutive attempts that made no progress
  while (got < m.tabletSize) {
    if (fails > 10) { snprintf(err, cap, "Download kept dropping (10 tries without progress at %u%%)", (unsigned)((uint64_t)got * 100 / m.tabletSize)); break; }
    const uint32_t before = got;
    int st = 0;
    esp_http_client_handle_t c = open_url(m.tabletUrl[0] ? m.tabletUrl : FW_BASE_URL FW_DEFAULT_BIN, got, &st);
    if (!c || (st != 200 && st != 206)) {
      close_url(c);
      retries++; fails++;
      LOGW("FW", "download HTTP %d at %u, retry %d", st, (unsigned)got, retries);
      if (progress) {
        char t[72];
        snprintf(t, sizeof(t), "Reconnecting to GitHub (try %d)...  %u%%", fails, (unsigned)((uint64_t)got * 100 / m.tabletSize));
        progress((int)(5 + (uint64_t)got * 85 / m.tabletSize), t);
      }
      delay(3000);
      continue;
    }
    uint32_t skip = (got && st == 200) ? got : 0;   // server ignored Range: discard prefix
    uint32_t lastPct = 101;
    for (;;) {
      static char tmp[4096];
      int r = esp_http_client_read(c, tmp, sizeof(tmp));
      if (r <= 0) break;                             // 0 = end/closed, <0 = error
      int off = 0;
      if (skip) { int k = (uint32_t)r < skip ? r : (int)skip; skip -= k; off = k; }
      uint32_t n = (uint32_t)(r - off);
      if (got + n > m.tabletSize) n = m.tabletSize - got;
      memcpy(s_img + got, tmp + off, n);
      got += n;
      uint32_t pct = (uint64_t)got * 100 / m.tabletSize;
      if (pct != lastPct && progress) {
        lastPct = pct;
        char t[64];
        snprintf(t, sizeof(t), "Downloading " DEV_NAME " build %d...  %u%%%s", m.tabletBuild, (unsigned)pct,
                 retries ? "  (resumed)" : "");
        progress((int)(5 + pct * 85 / 100), t);
      }
      if (got >= m.tabletSize) break;
    }
    close_url(c);
    if (got > before) fails = 0; else fails++;
    if (got < m.tabletSize) { retries++; LOGW("FW", "dropped at %u/%u (WiFi %d dBm, RAM %u KB), resuming", (unsigned)got, (unsigned)m.tabletSize,
                                         (int)WiFi.RSSI(), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024)); delay(1500); }
  }
  if (got < m.tabletSize) { heap_caps_free(s_img); s_img = nullptr; return dark_fail(err); }
  LOGI("FW", "downloaded %u bytes in %u s", (unsigned)got, (unsigned)((millis() - t0) / 1000));

  if (progress) progress(92, "Verifying download...");
  MD5Builder md5;
  md5.begin();
  md5.add(s_img, m.tabletSize);
  md5.calculate();
  if (strcasecmp(md5.toString().c_str(), m.tabletMd5) != 0) {
    snprintf(err, cap, "Download corrupted (MD5 mismatch) - nothing was installed");
    heap_caps_free(s_img); s_img = nullptr;
    return dark_fail(err);
  }
  if (!FwImageFilter::is_app(s_img)) {
    snprintf(err, cap, "Downloaded file is not a firmware image for this device");
    heap_caps_free(s_img); s_img = nullptr;
    return dark_fail(err);
  }
  s_imgLen = m.tabletSize;
  LOGI("FW", DEV_NAME " build %d downloaded + verified (%u bytes)", m.tabletBuild, (unsigned)s_imgLen);
  return true;
}

// UI thread. Writes the verified PSRAM image to the OTA slot and reboots. Returns only on
// failure (after restoring nothing: the panel is down, so it reboots into the old build).
void plat_fw_install_tablet() {
  if (!s_img || !s_imgLen) return;
  LOGI("FW", "installing " DEV_NAME " image (%u bytes)", (unsigned)s_imgLen);
  display_stop();                 // free the PSRAM bus for flash writes (see ota.cpp)
  bool ok = Update.begin(s_imgLen);
  for (uint32_t off = 0; ok && off < s_imgLen; off += 4096) {
    size_t n = (s_imgLen - off) < 4096 ? (s_imgLen - off) : 4096;
    ok = Update.write(s_img + off, n) == n;
  }
  ok = ok && Update.end(true);
  if (!ok) { LOGE("FW", "install failed: %s", Update.errorString()); Update.abort(); }
  delay(300);
  ESP.restart();                  // success -> new build; failure -> old build is still intact
}

// ---- dongle self-update over the bridge ----
int plat_dongle_fota(uint8_t cmd, char* text, size_t cap) { return link_dongle_fota(cmd, text, cap); }
