#include "sdcard.h"
#include "board.h"
#include "hal.h"
#include <Arduino.h>
#include <FS.h>
#include <SD.h>
#include <SPI.h>
#include "esp_heap_caps.h"

static SPIClass s_spi(FSPI);
static bool s_ok = false;

bool sd_begin() {
  if (s_ok) { SD.end(); s_ok = false; }
  // Hold the expander chip-select low (active-low) for the whole session.
  exio_set(EXIO_SD_CS, false);
  s_spi.begin(12 /*SCK*/, 13 /*MISO*/, 11 /*MOSI*/, -1);
  // CS is handled by the expander, so the pin passed here is a harmless unused one.
  for (uint32_t hz : {20000000u, 10000000u, 4000000u}) {
    if (SD.begin(SD_DUMMY_CS, s_spi, hz)) {
      s_ok = SD.cardType() != CARD_NONE;
      if (s_ok) {
        Serial.printf("[sd] mounted, %llu MB\n", (unsigned long long)sd_size_mb());
        return true;
      }
      SD.end();
    }
  }
  Serial.println("[sd] no card / mount failed");
  return false;
}

bool sd_present() { return s_ok; }
bool sd_exists(const char* path) { return s_ok && SD.exists(path); }
uint64_t sd_size_mb() { return s_ok ? SD.cardSize() / (1024ULL * 1024ULL) : 0; }

long sd_file_size(const char* path) {
  if (!s_ok) return -1;
  File f = SD.open(path, FILE_READ);
  if (!f || f.isDirectory()) return -1;
  long n = (long)f.size();
  f.close();
  return n;
}

char* sd_read(const char* path) {
  if (!s_ok) return nullptr;
  File f = SD.open(path, FILE_READ);
  if (!f || f.isDirectory()) return nullptr;
  size_t n = f.size();
  char* buf = (char*)heap_caps_malloc(n + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!buf) { f.close(); return nullptr; }
  // Stage through internal RAM before copying into PSRAM (see plat_read_file).
  uint8_t tmp[512];
  size_t off = 0;
  while (off < n) {
    size_t want = n - off;
    if (want > sizeof(tmp)) want = sizeof(tmp);
    size_t got = f.read(tmp, want);
    if ((int)got <= 0) break;
    memcpy(buf + off, tmp, got);
    off += got;
  }
  buf[off] = 0;
  f.close();
  return buf;
}

static void ensure_dir(const char* path) {
  char d[128];
  snprintf(d, sizeof(d), "%s", path);
  char* slash = strrchr(d, '/');
  if (!slash || slash == d) return;
  *slash = 0;
  if (!SD.exists(d)) {
    for (char* p = d + 1; *p; p++)
      if (*p == '/') { *p = 0; if (!SD.exists(d)) SD.mkdir(d); *p = '/'; }
    SD.mkdir(d);
  }
}

bool sd_write(const char* path, const char* data, size_t len) {
  if (!s_ok) return false;
  ensure_dir(path);
  File f = SD.open(path, FILE_WRITE);
  if (!f) return false;
  size_t w = f.write((const uint8_t*)data, len);
  f.close();
  return w == len;
}

bool sd_append(const char* path, const char* data, size_t len) {
  if (!s_ok) return false;
  ensure_dir(path);
  File f = SD.open(path, FILE_APPEND);
  if (!f) return false;
  size_t w = f.write((const uint8_t*)data, len);
  f.close();
  return w == len;
}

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
  if (!s_ok) return 0;
  File d = SD.open(dir);
  if (!d || !d.isDirectory()) return 0;
  size_t o = 0;
  int n = 0;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    if (f.isDirectory()) continue;
    const char* nm = f.name();
    const char* base = strrchr(nm, '/');
    base = base ? base + 1 : nm;
    if (!ext_match(base, exts)) continue;
    int need = snprintf(nullptr, 0, "%s%s/%s", o ? "\n" : "", dir, base);
    if (o + need + 1 > cap) break;
    o += snprintf(out + o, cap - o, "%s%s/%s", o ? "\n" : "", dir, base);
    n++;
  }
  return n;
}
