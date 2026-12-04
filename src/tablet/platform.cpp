#include "bridge.h"
// plat_* hooks for the tablet: worker task, UI-thread queue, storage, settings,
// online VIN lookup.
#include "../app/app.h"
#include "../app/fab_log.h"
#include "../ui/ui.h"
#include "../ui/ui_internal.h"
#include "hal.h"
#include "ota.h"
#include "fota.h"
#include "sdcard.h"
#include "fabdb.h"
#include "links.h"
#include "vin.h"
#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <Network.h>
#include <WiFi.h>
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_mac.h"
#include "esp_http_client.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include <vector>

static QueueHandle_t s_jobs;
static SemaphoreHandle_t s_uiLock;
static std::vector<std::function<void()>> s_uiQueue;
static Preferences s_prefs;

// ------------------------------------------------------------------ worker --
static void worker(void*) {
  for (;;) {
    Job* job = nullptr;
    if (xQueueReceive(s_jobs, &job, portMAX_DELAY) == pdTRUE && job) {
      app_run_job(*job);
      delete job;
    }
  }
}

void plat_enqueue(const Job& job) {
  Job* copy = new Job(job);
  if (xQueueSend(s_jobs, &copy, 0) != pdTRUE) delete copy;
}

void plat_post_ui(std::function<void()> fn) {
  xSemaphoreTake(s_uiLock, portMAX_DELAY);
  s_uiQueue.push_back(std::move(fn));
  xSemaphoreGive(s_uiLock);
}

void platform_drain_ui() {
  std::vector<std::function<void()>> run;
  xSemaphoreTake(s_uiLock, portMAX_DELAY);
  run.swap(s_uiQueue);
  xSemaphoreGive(s_uiLock);
  for (auto& fn : run) fn();
}

IUdsTransport* plat_transport() { return link_transport(); }
bool plat_dongle_bench_mode(bool on, bool set, bool* result, uint8_t* reason, uint8_t* hits) { return link_bench_mode(on, set, result, reason, hits); }
bool plat_dongle_status(BridgeStatus* st) { return link_dongle_status(st); }
const char* plat_dongle_fw() { return link_dongle_fw(); }
bool plat_dongle_batt(uint8_t cmd, BridgeBatt* b) { return link_dongle_batt(cmd, b); }
BridgeClient* plat_dongle_bridge() { return link_bridge(); }

void plat_wifi_info(WifiInfo* w) {
  wifi_mode_t m = WiFi.getMode();
  snprintf(w->mode, sizeof(w->mode), "%s", (m & WIFI_AP) && (m & WIFI_STA) ? "STA + AP" : (m & WIFI_AP) ? "Access point" : (m & WIFI_STA) ? "Station" : "Off");
  snprintf(w->mac, sizeof(w->mac), "%s", WiFi.macAddress().c_str());
  snprintf(w->hostname, sizeof(w->hostname), "%s", WiFi.getHostname() ? WiFi.getHostname() : "");
  w->connected = WiFi.status() == WL_CONNECTED;
  const char* st = plat_wifi_status();
  snprintf(w->status, sizeof(w->status), "%s", st ? st : "");
  if (!w->connected) { snprintf(w->ssid, sizeof(w->ssid), "%s", g_app.set.wifiSsid); return; }
  snprintf(w->ssid, sizeof(w->ssid), "%s", WiFi.SSID().c_str());
  snprintf(w->bssid, sizeof(w->bssid), "%s", WiFi.BSSIDstr().c_str());
  w->rssi = WiFi.RSSI();
  w->channel = WiFi.channel();
  w->txPowerDbm = (int)WiFi.getTxPower() / 4;     // API reports quarter-dBm units
  snprintf(w->ip, sizeof(w->ip), "%s", WiFi.localIP().toString().c_str());
  snprintf(w->mask, sizeof(w->mask), "%s", WiFi.subnetMask().toString().c_str());
  snprintf(w->gateway, sizeof(w->gateway), "%s", WiFi.gatewayIP().toString().c_str());
  snprintf(w->dns1, sizeof(w->dns1), "%s", WiFi.dnsIP(0).toString().c_str());
  snprintf(w->dns2, sizeof(w->dns2), "%s", WiFi.dnsIP(1).toString().c_str());
}

bool plat_bt_info(char* ownMac, size_t ocap, char* peer, size_t pcap, int* rssi, int* mtu) {
  uint8_t mac[6];
  esp_read_mac(mac, ESP_MAC_BT);
  snprintf(ownMac, ocap, "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return link_ble_info(peer, pcap, rssi, mtu);
}
bool plat_link_connect(LinkKind kind, uint16_t kbps, char* detail, size_t cap) { return link_connect(kind, kbps, detail, cap); }
void plat_link_disconnect() { link_disconnect(); }
void plat_inhibit_sleep(bool on) { motion_inhibit_sleep(on); }
void plat_fota_start() { fota_start(); }
void plat_sd_status(char* out, size_t cap) {
  if (!sd_present()) { snprintf(out, cap, "No card inserted"); return; }
  int sdThemes = ui_theme_count() - 8;  // 8 built-in themes
  int sdDbs = 0;
  for (int i = 0; i < g_app.dbCount; i++) sdDbs += g_app.dbIndex[i].source ? 1 : 0;
  snprintf(out, cap, "%llu MB  -  %d themes, %d databases from card",
           (unsigned long long)sd_size_mb(), sdThemes < 0 ? 0 : sdThemes, sdDbs);
}

// ----------------------------------------------------------------- storage --
char* plat_read_file(const char* path) {
  if (strncmp(path, "/sd/", 4) == 0) return sd_read(path + 3);  // "/sd/db/x" -> "/db/x" on the card
  File f = LittleFS.open(path, "r");
  if (!f || f.isDirectory()) return nullptr;
  size_t n = f.size();
  char* buf = (char*)heap_caps_malloc(n + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!buf) { f.close(); return nullptr; }
  // ESP32-S3 shares one cache between flash and PSRAM. A LittleFS (flash) read
  // disables that cache, so it must NOT copy straight into a PSRAM buffer or the
  // CPU faults ("Cache disabled but cached memory region accessed"). Stage each
  // chunk in internal RAM, then copy it into PSRAM with the cache enabled.
  uint8_t tmp[512];
  size_t off = 0;
  while (off < n) {
    size_t want = n - off;
    if (want > sizeof(tmp)) want = sizeof(tmp);
    size_t got = f.readBytes((char*)tmp, want);
    if (got == 0) break;
    memcpy(buf + off, tmp, got);
    off += got;
  }
  buf[off] = 0;
  f.close();
  return buf;
}

bool plat_save_file(const char* name, const char* text, size_t len, char* pathOut, size_t cap) {
  // Prefer the SD card. Writing internal flash (LittleFS) while the panel runs its
  // buffered display faults the shared cache, so with a card present we only touch
  // SD. Backups on the card also pull straight into FORScan.
  if (sd_present()) {
    char sdpath[112];
    for (int n = 1; n < 1000; n++) {  // never overwrite an earlier backup
      snprintf(sdpath, sizeof(sdpath), "/asbuilt/%s_%03d.abt", name, n);
      if (!sd_exists(sdpath)) break;
    }
    if (!sd_write(sdpath, text, len)) return false;
    snprintf(pathOut, cap, "%s", sdpath);
    return true;
  }
  LittleFS.mkdir("/backup");
  char path[96];
  for (int n = 1; n < 1000; n++) {  // never overwrite an earlier backup
    snprintf(path, sizeof(path), "/backup/%s_%03d.abt", name, n);
    if (!LittleFS.exists(path)) break;
  }
  File f = LittleFS.open(path, "w");
  if (!f) return false;
  size_t w = f.write((const uint8_t*)text, len);
  f.close();
  if (w != len) {
    LittleFS.remove(path);
    return false;
  }
  snprintf(pathOut, cap, "%s", path);
  return true;
}

bool plat_save_log_sd(char* pathOut, size_t cap) {
  if (!sd_present()) { if (pathOut && cap) pathOut[0] = 0; return false; }
  const size_t bufcap = 64 * 1024;
  char* buf = (char*)heap_caps_malloc(bufcap, MALLOC_CAP_SPIRAM);
  if (!buf) return false;
  char hdr[160];
  int hn = snprintf(hdr, sizeof(hdr), "# fab " DEV_NAME " log  fw=%d  lines=%u/%u\n",
                    (int)FW_BUILD, (unsigned)fab_log_held(), (unsigned)fab_log_total());
  memcpy(buf, hdr, hn);
  size_t n = fab_log_dump(buf + hn, bufcap - hn);
  char path[64];
  for (int i = 1; i < 1000; i++) {
    snprintf(path, sizeof(path), "/logs/log_%d_%03d.txt", (int)FW_BUILD, i);
    if (!sd_exists(path)) break;
  }
  bool ok = sd_write(path, buf, hn + n);
  free(buf);
  if (ok && pathOut) snprintf(pathOut, cap, "%s", path);
  return ok;
}

int plat_list_backups(uint16_t addr, char* out, size_t cap) {
  char tag[8];
  snprintf(tag, sizeof(tag), "_%03X_", addr);
  std::vector<String> names;
  File dir = LittleFS.open("/backup");
  if (dir && dir.isDirectory()) {
    for (File f = dir.openNextFile(); f; f = dir.openNextFile()) {
      String n = f.name();
      if (n.indexOf(tag) >= 0) names.push_back(n);
    }
  }
  size_t o = 0;
  int count = 0;
  out[0] = 0;
  for (int i = (int)names.size() - 1; i >= 0; i--) {
    int need = snprintf(nullptr, 0, "%s/backup/%s", o ? "\n" : "", names[i].c_str());
    if (o + need + 1 > cap) break;
    o += snprintf(out + o, cap - o, "%s/backup/%s", o ? "\n" : "", names[i].c_str());
    count++;
  }
  // Also offer any .abt/.ab files sitting in /asbuilt/ on the SD card.
  if (sd_present() && o + 2 < cap) {
    char sd[1024];
    int n = sd_list("/asbuilt", ".abt,.ab", sd, sizeof(sd));
    for (char* p = sd; n && *p;) {
      char* e = strchr(p, '\n');
      size_t len = e ? (size_t)(e - p) : strlen(p);
      if (o + len + 5 < cap) {
        if (o) out[o++] = '\n';
        memcpy(out + o, "/sd", 3); o += 3;  // mark as SD path for plat_read_file
        memcpy(out + o, p, len); o += len;
        out[o] = 0;
        count++;
      }
      if (!e) break;
      p = e + 1;
    }
  }
  return count;
}

// ---------------------------------------------------------------- settings --
#define SETTINGS_MAGIC 0xFAB10002u
struct StoredSettings {
  uint32_t magic;
  Settings s;
};

bool plat_sd_present() { return sd_present(); }
bool plat_sd_exists(const char* path) { return sd_exists(path); }
bool plat_write_sd(const char* path, const char* data, size_t len) { return sd_write(path, data, len); }
bool plat_append_sd(const char* path, const char* data, size_t len) { return sd_append(path, data, len); }
int plat_list_sd(const char* dir, const char* exts, char* out, size_t cap) { return sd_list(dir, exts, out, cap); }
bool plat_time_str(char* out, size_t cap) {
  time_t now = time(nullptr);
  if (now > 1700000000) {
    struct tm t;
    localtime_r(&now, &t);
    strftime(out, cap, "%Y-%m-%d %H:%M", &t);
    return true;
  }
  uint32_t s = millis() / 1000;
  snprintf(out, cap, "uptime %02lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
  return false;
}
bool plat_flag_get(const char* key, bool def) {
  Preferences p;
  if (!p.begin("fabflags", true)) return def;
  bool v = p.getBool(key, def);
  p.end();
  return v;
}
void plat_flag_set(const char* key, bool on) {
  Preferences p;
  p.begin("fabflags", false);
  p.putBool(key, on);
  p.end();
}
bool plat_kv_get(const char* key, char* out, size_t cap) {
  Preferences p;
  if (!p.begin("fabkv", true)) return false;
  bool have = p.isKey(key);
  if (have) p.getString(key, out, cap);
  p.end();
  return have;
}
void plat_kv_set(const char* key, const char* val) {
  Preferences p;
  p.begin("fabkv", false);
  p.putString(key, val ? val : "");
  p.end();
}
const char* plat_ota_ip() { return ota_ip(); }
const char* plat_wifi_status() { return ota_status(); }

int plat_wifi_level() {
  if (!ota_wifi_connected()) return -1;
  int r = WiFi.RSSI();  // dBm, typically -30 (great) .. -90 (poor)
  if (r >= -55) return 4;
  if (r >= -65) return 3;
  if (r >= -75) return 2;
  if (r >= -85) return 1;
  return 0;
}

int plat_setup_version() {
  if (!sd_present()) return FW_SETUP_VERSION;  // no card -> don't force the wizard
  char* b = sd_read("/setup.dat");
  int v = (b && b[0] >= '0' && b[0] <= '9') ? b[0] - '0' : 0;
  if (b) free(b);
  return v;
}
void plat_setup_mark_done() {
  if (!sd_present()) return;
  char s[4];
  snprintf(s, sizeof(s), "%d", FW_SETUP_VERSION);
  sd_write("/setup.dat", s, strlen(s));
}

int plat_wifi_scan(char* out, size_t cap) {
  out[0] = 0;
  if (link_wifi_in_use()) return -1;  // the dongle is using the radio
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(false);
  int n = WiFi.scanNetworks();  // blocking (~2-4s)
  size_t o = 0;
  for (int i = 0; i < n && o + 2 < cap; i++) {
    String s = WiFi.SSID(i);
    if (s.length() == 0) continue;  // skip hidden SSIDs
    int w = snprintf(out + o, cap - o, "%s%s", o ? "\n" : "", s.c_str());
    if (w > 0) o += (size_t)w;
  }
  WiFi.scanDelete();
  return n < 0 ? 0 : n;
}

// Settings are stored as a raw struct blob. When the struct layout changed (e.g. the
// autoLink/autoScan fields), an older blob loaded misaligned: canKbps picked up the old
// lastLink byte + the first SSID character (0x5704 = "22276 kbit/s"). Clamp every field
// to a valid value after loading so a stale or damaged blob can never yield nonsense.
// Returns true if anything had to be corrected.
static bool sanitize_settings(Settings& s) {
  bool fixed = false;
  if (s.canKbps != 125 && s.canKbps != 250 && s.canKbps != 500) { s.canKbps = 500; fixed = true; }
  if (s.rotation > 3) { s.rotation = 0; fixed = true; }
  if ((uint8_t)s.lastLink > (uint8_t)LinkKind::ElmBt || link_is_generic(s.lastLink)) { s.lastLink = LinkKind::BleDongle; fixed = true; }
  if (s.sleepSec != 0 && s.sleepSec != 120 && s.sleepSec != 150 && s.sleepSec != 180 && s.sleepSec != 300) {
    s.sleepSec = 150; fixed = true;
  }
  s.wifiSsid[sizeof(s.wifiSsid) - 1] = 0;
  s.wifiPass[sizeof(s.wifiPass) - 1] = 0;
  return fixed;
}

// Persist the settings blob without plat_settings_changed()'s display/WiFi side effects
// (used during boot, before the display exists).
static void store_settings_blob() {
  StoredSettings st;
  st.magic = SETTINGS_MAGIC;
  st.s = g_app.set;
  if (sd_present()) sd_write("/settings.dat", (const char*)&st, sizeof(st));
  else { s_prefs.begin("fab", false); s_prefs.putBytes("set", &st, sizeof(st)); }
}

void platform_load_settings() {
  g_app.shopMode = plat_flag_get("shop", false);
  // When a card is present, settings live on it (/settings.dat) so that SAVING them
  // later never writes internal flash while the RGB panel's buffering is active.
  if (sd_present()) {
    long sz = sd_file_size("/settings.dat");
    char* blob = sz > 0 ? sd_read("/settings.dat") : nullptr;
    if (blob) {
      StoredSettings st;  // defaults for any bytes the file doesn't cover
      st.magic = 0;       // a truncated file must never match by chance
      // Copy only what the file actually holds - never read past the allocation.
      size_t n = (size_t)sz < sizeof(st) ? (size_t)sz : sizeof(st);
      memcpy(&st, blob, n);
      free(blob);
      if (st.magic == SETTINGS_MAGIC) {
        g_app.set = st.s;
        g_app.set.expert = false;
        if (sanitize_settings(g_app.set)) store_settings_blob();
        return;
      }
    }
    // no settings file on the card yet: fall through to read any legacy NVS copy
  }
  s_prefs.begin("fab", false);
  StoredSettings st;
  if (s_prefs.getBytes("set", &st, sizeof(st)) == sizeof(st) && st.magic == SETTINGS_MAGIC) {
    g_app.set = st.s;
    g_app.set.expert = false;  // Expert mode never survives a restart
    if (sanitize_settings(g_app.set)) store_settings_blob();
  }
}

void plat_settings_changed() {
  StoredSettings st;
  st.magic = SETTINGS_MAGIC;
  st.s = g_app.set;
  if (sd_present()) sd_write("/settings.dat", (const char*)&st, sizeof(st));
  else s_prefs.putBytes("set", &st, sizeof(st));
  if (!g_app.set.autoRotate) display_set_rotation(g_app.set.rotation);
  // NOTE: no WiFi work here. Re-initialising WiFi while the OTA server is live corrupts
  // the stack and panics - and it was firing on every settings change (rotation, theme...).
  // WiFi is now re-applied only from plat_wifi_apply(), called when the SSID/password changes.
}

// Called only when the WiFi network name or password actually changes.
void plat_wifi_apply() {
  ota_begin_wifi();
}

// Remembered WiFi networks are stored separately from Settings (own file/key) so that
// adding them never changes the Settings blob size and wipes the active network.
#define WIFIPROF_MAGIC 0x57494650u  // 'WIFP'
struct StoredWifiProfiles {
  uint32_t magic;
  int count;
  WifiProfile p[WIFI_MAX_PROFILES];
};

void plat_wifi_profiles_load() {
  StoredWifiProfiles w;
  bool got = false;
  if (sd_present()) {
    char* blob = sd_read("/wifiprof.dat");
    if (blob) { memcpy(&w, blob, sizeof(w)); free(blob); got = (w.magic == WIFIPROF_MAGIC); }
  }
  if (!got) {
    s_prefs.begin("fab", false);
    got = (s_prefs.getBytes("wifiprof", &w, sizeof(w)) == sizeof(w) && w.magic == WIFIPROF_MAGIC);
  }
  if (!got) return;
  int c = w.count < 0 ? 0 : (w.count > WIFI_MAX_PROFILES ? WIFI_MAX_PROFILES : w.count);
  g_app.wifiProfileCount = c;
  for (int i = 0; i < c; i++) g_app.wifiProfiles[i] = w.p[i];
}

void plat_wifi_profiles_save() {
  StoredWifiProfiles w;
  w.magic = WIFIPROF_MAGIC;
  w.count = g_app.wifiProfileCount;
  for (int i = 0; i < WIFI_MAX_PROFILES; i++) w.p[i] = g_app.wifiProfiles[i];
  if (sd_present()) sd_write("/wifiprof.dat", (const char*)&w, sizeof(w));
  else { s_prefs.begin("fab", false); s_prefs.putBytes("wifiprof", &w, sizeof(w)); }
}

// ------------------------------------------------------- online VIN lookup --
// NHTSA vPIC (https://vpic.nhtsa.dot.gov/api/), a free public decoder. Needs the
// home WiFi set in Settings; TLS is verified against the built-in CA bundle.
struct HttpBuf { char* data; size_t len, cap; };

static esp_err_t http_event(esp_http_client_event_t* e) {
  if (e->event_id == HTTP_EVENT_ON_DATA) {
    HttpBuf* b = (HttpBuf*)e->user_data;
    size_t n = e->data_len;
    if (b->len + n >= b->cap) n = b->cap - b->len - 1;
    memcpy(b->data + b->len, e->data, n);
    b->len += n;
    b->data[b->len] = 0;
  }
  return ESP_OK;
}

// Extracts "Key":"value" from the flat vPIC JSON object.
static bool json_field(const char* json, const char* key, char* out, size_t cap) {
  char pat[48];
  snprintf(pat, sizeof(pat), "\"%s\":\"", key);
  const char* p = strstr(json, pat);
  if (!p) return false;
  p += strlen(pat);
  size_t o = 0;
  while (*p && *p != '"' && o + 1 < cap) out[o++] = *p++;
  out[o] = 0;
  return o > 0;
}

static void title_case(char* s) {
  bool start = true;
  for (; *s; s++) {
    *s = start ? toupper((unsigned char)*s) : tolower((unsigned char)*s);
    start = *s == ' ' || *s == '-';
  }
}

bool plat_vin_online(const char* vin, VehicleId& out, char* err, size_t cap) {
  if (link_wifi_in_use()) { snprintf(err, cap, "Disconnect the WiFi dongle first"); return false; }
  if (!g_app.set.wifiSsid[0]) { snprintf(err, cap, "Set a WiFi network in Settings first"); return false; }
  // The OTA service normally keeps WiFi connected already; reuse that link. Only bring the
  // radio up ourselves if it's down. Never tear it down afterwards - the OTA server (running
  // on the main loop) shares this radio, and turning it off here crashed the device.
  if (WiFi.status() != WL_CONNECTED) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(g_app.set.wifiSsid, g_app.set.wifiPass);
    uint32_t start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) delay(100);
  }
  bool ok = false;
  if (WiFi.status() != WL_CONNECTED) {
    snprintf(err, cap, "Could not join WiFi \"%s\"", g_app.set.wifiSsid);
  } else {
    HttpBuf buf;
    buf.cap = 16384;
    buf.len = 0;
    buf.data = (char*)heap_caps_malloc(buf.cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    char url[128];
    snprintf(url, sizeof(url), "https://vpic.nhtsa.dot.gov/api/vehicles/DecodeVinValues/%s?format=json", vin);
    esp_http_client_config_t cfg = {};
    cfg.url = url;
    cfg.timeout_ms = 15000;
    cfg.event_handler = http_event;
    cfg.user_data = &buf;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    esp_http_client_handle_t c = buf.data ? esp_http_client_init(&cfg) : nullptr;
    if (c && esp_http_client_perform(c) == ESP_OK && esp_http_client_get_status_code(c) == 200) {
      char make[24] = "", model[40] = "", year[8] = "", trim[40] = "";
      json_field(buf.data, "Make", make, sizeof(make));
      json_field(buf.data, "Model", model, sizeof(model));
      json_field(buf.data, "ModelYear", year, sizeof(year));
      if (!json_field(buf.data, "Trim", trim, sizeof(trim))) json_field(buf.data, "Series", trim, sizeof(trim));
      if (make[0] && model[0]) {
        title_case(make);
        out = VehicleId();
        snprintf(out.make, sizeof(out.make), "%s", make);
        snprintf(out.model, sizeof(out.model), "%s", model);
        snprintf(out.trim, sizeof(out.trim), "%s", trim);
        out.year = (uint16_t)atoi(year);
        ok = true;
      } else {
        snprintf(err, cap, "NHTSA does not know this VIN");
      }
    } else {
      snprintf(err, cap, "NHTSA lookup failed (no internet?)");
    }
    if (c) esp_http_client_cleanup(c);
    free(buf.data);
  }
  // Leave WiFi up - the OTA server shares it. (Previously this turned the radio off,
  // which killed the OTA connection and could crash the WebServer mid-request.)
  return ok;
}

// -------------------------------------------------------------------- init --
// Merge SD-card themes (/themes/*.json) and databases (/db/*.fabdb) at startup.
void plat_load_sd_extras() {
  if (!sd_present()) return;
  // Themes
  char list[1024];
  int nt = sd_list("/themes", ".json", list, sizeof(list));
  int added = 0;
  for (char* p = list; nt && *p;) {
    char* e = strchr(p, '\n');
    if (e) *e = 0;
    char sdp[128];
    snprintf(sdp, sizeof(sdp), "/sd%s", p);
    char* js = plat_read_file(sdp);
    if (js) { if (ui_theme_add_json(js)) added++; free(js); }
    if (!e) break;
    p = e + 1;
  }
  // Databases: prefer an index.txt, else parse each .fabdb header.
  int before = g_app.dbCount;
  char* idx = sd_read("/db/index.txt");
  if (idx) {
    static AbDbIndexRow rows[MAX_DBS];
    int n = fabdb_parse_index(idx, rows, MAX_DBS);
    for (int i = 0; i < n && g_app.dbCount < MAX_DBS; i++) {
      rows[i].source = 1;
      g_app.dbIndex[g_app.dbCount++] = rows[i];
    }
    free(idx);
  } else {
    char dbs[1536];
    int nd = sd_list("/db", ".fabdb", dbs, sizeof(dbs));
    for (char* p = dbs; nd && *p && g_app.dbCount < MAX_DBS;) {
      char* e = strchr(p, '\n');
      if (e) *e = 0;
      char sdp[128];
      snprintf(sdp, sizeof(sdp), "/sd%s", p);
      char* blob = plat_read_file(sdp);
      if (blob) {
        // header line: D|slug|title|ADDR
        AbDbIndexRow& r = g_app.dbIndex[g_app.dbCount];
        if (blob[0] == 'D' && blob[1] == '|') {
          char* f1 = blob + 2; char* f2 = strchr(f1, '|'); char* f3 = f2 ? strchr(f2 + 1, '|') : nullptr;
          char* f4 = f3 ? strchr(f3 + 1, '|') : nullptr; char* nl = strchr(blob, '\n');
          if (f2 && f3 && f4 && nl) {
            snprintf(r.slug, sizeof(r.slug), "%.*s", (int)(f2 - f1), f1);
            snprintf(r.title, sizeof(r.title), "%.*s", (int)(f3 - f2 - 1), f2 + 1);
            r.addr = (uint16_t)strtoul(f3 + 1, nullptr, 16);
            int cnt = 0; for (char* c = nl; *c; c++) if (c[0] == '\n' && c[1] == 'F' && c[2] == '|') cnt++;
            r.count = (uint16_t)cnt; r.yearFrom = r.yearTo = 0; r.source = 1;
            g_app.dbCount++;
          }
        }
        free(blob);
      }
      if (!e) break;
      p = e + 1;
    }
  }
  Serial.printf("[sd] +%d themes, +%d databases\n", added, g_app.dbCount - before);
}

bool platform_begin() {
  s_uiLock = xSemaphoreCreateMutex();
  s_jobs = xQueueCreate(4, sizeof(Job*));
  bool fs = LittleFS.begin(false);
  if (!fs) fs = LittleFS.begin(true);  // first boot without a filesystem image: create an empty one
  sd_begin();  // optional microSD for themes, extra databases and backup mirroring
  xTaskCreatePinnedToCore(worker, "fab_worker", 16384, nullptr, 3, nullptr, 0);
  return fs;
}

// Serial console for getting backups off the device: "ls" and "cat <path>".
void platform_console_poll() {
  static String line;
  while (Serial.available()) {
    char c = (char)Serial.read();
    if (c != '\n' && c != '\r') {
      if (line.length() < 120) line += c;
      continue;
    }
    line.trim();
    if (line == "ls") {
      for (const char* d : {"/backup", "/db"}) {
        File dir = LittleFS.open(d);
        for (File f = dir.openNextFile(); f; f = dir.openNextFile()) Serial.printf("%s/%s  %u\n", d, f.name(), (unsigned)f.size());
      }
    } else if (line.startsWith("cat ")) {
      File f = LittleFS.open(line.substring(4), "r");
      if (!f) Serial.println("not found");
      while (f && f.available()) Serial.write(f.read());
      Serial.println();
    } else if (line.length()) {
      Serial.println("commands: ls | cat <path>");
    }
    line = "";
  }
}
