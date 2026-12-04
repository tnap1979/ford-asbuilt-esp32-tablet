// Android platform layer for the shared FAB engine (src/app + lib/fab_core).
//
// The phone app runs the exact same engine as the tablet and the portable. This file supplies
// what the engine needs from a platform (the plat_* hooks), the ui_* callbacks, and a small
// JNI surface for the Kotlin app:
//   Kotlin -> native : nativeInit / nativeState / nativeAbJson / nativeAction / nativeDrainUi /
//                      nativeBleRx / nativeBleLost
//   native -> Kotlin : FabNative.onUiPost / onRefresh / onBusy / onToast / onLive /
//                      bleConnect / bleWrite / bleDisconnect / bleInfo / httpGet
//
// Threads: every g_app mutation and every app_* call happens on the Android main thread
// (nativeAction / nativeDrainUi). Jobs run on one worker thread, exactly like the tablet's
// FreeRTOS worker. Files live under the app's external files folder ("root"), which plays
// the part of the tablet's SD card: /asbuilt, /reports, /logs, /factory, /dtc, /config, /db.
#include <jni.h>
#include <android/log.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "app.h"
#include "ab_explain.h"
#include "autofix.h"
#include "bridge.h"
#include "elm327.h"
#include "fab_log.h"
#include "fab_platform.h"
#include "fake_ecu.h"
#include "reports.h"
#include "vin.h"

#define PHONE_KIND 3   // HELLO client kind: the dongle shows "FAB PHONE"
#define TAG "FAB"

// ------------------------------------------------------------------ JNI plumbing
static JavaVM* s_vm = nullptr;
static jclass s_cls = nullptr;   // com.tinkerhaus.fab.FabNative (global ref)
static jmethodID m_onUiPost, m_onRefresh, m_onBusy, m_onToast, m_onLive, m_bleConnect, m_bleWrite,
    m_bleDisconnect, m_bleInfo, m_httpGet;

struct Env {   // attaches worker threads to the JVM for the duration of a call
  JNIEnv* e = nullptr;
  bool attached = false;
  Env() {
    if (!s_vm) return;
    if (s_vm->GetEnv((void**)&e, JNI_VERSION_1_6) == JNI_EDETACHED) {
#if defined(__ANDROID__)
      if (s_vm->AttachCurrentThread(&e, nullptr) == 0) attached = true; else e = nullptr;   // NDK: JNIEnv**
#else
      if (s_vm->AttachCurrentThread((void**)&e, nullptr) == 0) attached = true; else e = nullptr;   // desktop JDK: void**
#endif
    }
  }
  ~Env() { if (attached) s_vm->DetachCurrentThread(); }
};

static std::string jstr(JNIEnv* e, jstring s) {
  if (!s) return "";
  const char* c = e->GetStringUTFChars(s, nullptr);
  std::string r = c ? c : "";
  if (c) e->ReleaseStringUTFChars(s, c);
  return r;
}
// Modified-UTF8 safe: replace anything outside printable ASCII (module data is ASCII anyway).
static jstring mkstr(JNIEnv* e, const std::string& s) {
  std::string t;
  t.reserve(s.size());
  for (unsigned char c : s) t += (c == '\n' || c == '\r' || c == '\t' || (c >= 32 && c < 127)) ? (char)c : '?';
  return e->NewStringUTF(t.c_str());
}
static void call_void(jmethodID m) {
  Env env;
  if (env.e && s_cls) env.e->CallStaticVoidMethod(s_cls, m);
}

// ------------------------------------------------------------------ files ("SD card")
static std::string s_root;   // e.g. /storage/emulated/0/Android/data/com.tinkerhaus.fab/files
static std::string full(const char* p) {
  std::string r = s_root;
  if (p[0] != '/') r += '/';
  return r + p;
}
static void mkdirs_for(const std::string& f) {
  for (size_t i = s_root.size() + 1; i < f.size(); i++)
    if (f[i] == '/') mkdir(f.substr(0, i).c_str(), 0775);
}
static char* read_all(const std::string& f) {
  FILE* fp = fopen(f.c_str(), "rb");
  if (!fp) return nullptr;
  fseek(fp, 0, SEEK_END);
  long n = ftell(fp);
  fseek(fp, 0, SEEK_SET);
  if (n < 0) { fclose(fp); return nullptr; }
  char* b = (char*)malloc(n + 1);
  if (!b) { fclose(fp); return nullptr; }
  size_t got = fread(b, 1, n, fp);
  b[got] = 0;
  fclose(fp);
  return b;
}
static bool put_file(const char* path, const char* data, size_t len, const char* mode) {
  std::string f = full(path);
  mkdirs_for(f);
  FILE* fp = fopen(f.c_str(), mode);
  if (!fp) return false;
  size_t w = fwrite(data, 1, len, fp);
  fclose(fp);
  return w == len;
}

bool plat_sd_present() { return !s_root.empty(); }
bool plat_sd_exists(const char* path) { struct stat st; return stat(full(path).c_str(), &st) == 0; }
bool plat_write_sd(const char* path, const char* data, size_t len) { return put_file(path, data, len, "wb"); }
bool plat_append_sd(const char* path, const char* data, size_t len) { return put_file(path, data, len, "ab"); }
int plat_list_sd(const char* dir, const char* exts, char* out, size_t cap) {
  if (cap) out[0] = 0;
  DIR* d = opendir(full(dir).c_str());
  if (!d) return 0;
  size_t o = 0;
  int n = 0;
  while (dirent* e = readdir(d)) {
    if (e->d_name[0] == '.') continue;
    const char* nm = e->d_name;
    size_t nl = strlen(nm);
    bool match = false;
    for (const char* x = exts; *x;) {
      const char* comma = strchr(x, ',');
      size_t el = comma ? (size_t)(comma - x) : strlen(x);
      if (el && nl >= el && strncasecmp(nm + nl - el, x, el) == 0) match = true;
      x = comma ? comma + 1 : x + el;
    }
    if (!match) continue;
    int need = snprintf(nullptr, 0, "%s%s/%s", o ? "\n" : "", dir, nm);
    if (o + need + 1 > cap) break;
    o += snprintf(out + o, cap - o, "%s%s/%s", o ? "\n" : "", dir, nm);
    n++;
  }
  closedir(d);
  return n;
}
// "/sd/x" -> root/x ; "/db/x" -> root/db/x (bundled databases are copied there by the app).
char* plat_read_file(const char* path) {
  if (strncmp(path, "/sd/", 4) == 0) return read_all(full(path + 3));
  return read_all(full(path));
}
bool plat_save_file(const char* name, const char* text, size_t len, char* pathOut, size_t cap) {
  char p[128];
  for (int n = 1; n < 1000; n++) {   // never overwrite an earlier backup
    snprintf(p, sizeof(p), "/asbuilt/%s_%03d.abt", name, n);
    if (!plat_sd_exists(p)) break;
  }
  if (!plat_write_sd(p, text, len)) return false;
  snprintf(pathOut, cap, "%s", p);
  return true;
}
bool plat_save_log_sd(char* pathOut, size_t cap) {
  const size_t bufcap = 256 * 1024;
  std::unique_ptr<char[]> buf(new char[bufcap]);
  int hn = snprintf(buf.get(), 200, "# fab phone log  app=%d  lines=%u/%u\n", (int)FW_BUILD, (unsigned)fab_log_held(),
                    (unsigned)fab_log_total());
  size_t n = fab_log_dump(buf.get() + hn, bufcap - hn);
  char path[64];
  for (int i = 1; i < 1000; i++) {
    snprintf(path, sizeof(path), "/logs/log_phone_%03d.txt", i);
    if (!plat_sd_exists(path)) break;
  }
  bool ok = plat_write_sd(path, buf.get(), hn + n);
  if (ok && pathOut) snprintf(pathOut, cap, "%s", path);
  return ok;
}
void plat_load_sd_extras() {
  char* idx = plat_read_file("/db/index.txt");
  g_app.dbCount = idx ? fabdb_parse_index(idx, g_app.dbIndex, MAX_DBS) : 0;
  free(idx);
  for (int i = 0; i < g_app.dbCount; i++) g_app.dbIndex[i].source = 0;   // "/db/<slug>.fabdb" under root
}
void plat_sd_status(char* out, size_t cap) { snprintf(out, cap, "Phone storage: %s", s_root.c_str()); }
bool plat_time_str(char* out, size_t cap) {
  time_t t = time(nullptr);
  struct tm tmv;
  localtime_r(&t, &tmv);
  strftime(out, cap, "%Y-%m-%d %H:%M", &tmv);
  return true;
}

// ------------------------------------------------------------------ settings + flags
// key=value text in /config/phone_settings.txt (readable, survives app updates).
static std::mutex s_flagMu;
static std::vector<std::pair<std::string, std::string>> s_kv;
static void kv_save() {
  std::string o;
  for (auto& p : s_kv) o += p.first + "=" + p.second + "\n";
  plat_write_sd("/config/phone_settings.txt", o.data(), o.size());
}
static std::string kv_get(const char* k, const char* def) {
  std::lock_guard<std::mutex> g(s_flagMu);
  for (auto& p : s_kv) if (p.first == k) return p.second;
  return def;
}
static void kv_set(const char* k, const std::string& v) {
  std::lock_guard<std::mutex> g(s_flagMu);
  for (auto& p : s_kv) if (p.first == k) { p.second = v; kv_save(); return; }
  s_kv.push_back({k, v});
  kv_save();
}
static void kv_load() {
  char* t = plat_read_file("/config/phone_settings.txt");
  if (!t) return;
  for (char* line = strtok(t, "\n"); line; line = strtok(nullptr, "\n")) {
    char* eq = strchr(line, '=');
    if (eq) { *eq = 0; s_kv.push_back({line, eq + 1}); }
  }
  free(t);
}
bool plat_flag_get(const char* key, bool def) { return kv_get(key, def ? "1" : "0") == "1"; }
bool plat_kv_get(const char* key, char* out, size_t cap) {
  std::string v = kv_get(key, "\x01");
  if (v == "\x01") return false;
  snprintf(out, cap, "%s", v.c_str());
  return true;
}
void plat_kv_set(const char* key, const char* val) { kv_set(key, val ? val : ""); }
void plat_flag_set(const char* key, bool on) { kv_set(key, on ? "1" : "0"); }
void plat_settings_changed() {
  Settings& s = g_app.set;
  kv_set("expert", s.expert ? "1" : "0");
  kv_set("autoLink", s.autoLink ? "1" : "0");
  kv_set("autoScan", s.autoScan ? "1" : "0");
  kv_set("resetAfterWrite", s.resetAfterWrite ? "1" : "0");
}
static void settings_load() {
  Settings& s = g_app.set;
  s.expert = kv_get("expert", "0") == "1";
  s.autoLink = kv_get("autoLink", "1") == "1";
  s.autoScan = kv_get("autoScan", "1") == "1";
  s.resetAfterWrite = kv_get("resetAfterWrite", "1") == "1";
  s.lastLink = LinkKind::BleDongle;
  s.canKbps = 500;
  g_app.shopMode = plat_flag_get("shop", false);
}
// WiFi / setup / OTA hooks: the phone manages its own WiFi and updates.
void plat_wifi_apply() {}
void plat_wifi_profiles_load() {}
void plat_wifi_profiles_save() {}
void plat_wifi_info(WifiInfo* w) { snprintf(w->mode, sizeof(w->mode), "Phone"); snprintf(w->status, sizeof(w->status), "Managed by Android"); }
int plat_wifi_scan(char* out, size_t cap) { if (cap) out[0] = 0; return 0; }
const char* plat_ota_ip() { return ""; }
const char* plat_wifi_status() { return "Managed by Android"; }
int plat_wifi_level() { return -1; }
int plat_setup_version() { return FW_SETUP_VERSION; }
void plat_setup_mark_done() {}
void plat_inhibit_sleep(bool) {}
void plat_fota_start() {}
void dbg_crumb(uint32_t) {}
uint32_t fab_millis() {
  static auto t0 = std::chrono::steady_clock::now();
  return (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
}
void fab_delay_ms(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// ------------------------------------------------------------------ HTTP (via Kotlin)
static bool http_get(const char* url, std::string& out, int timeoutMs) {
  Env env;
  if (!env.e) return false;
  jstring ju = env.e->NewStringUTF(url);
  jstring r = (jstring)env.e->CallStaticObjectMethod(s_cls, m_httpGet, ju, (jint)timeoutMs);
  env.e->DeleteLocalRef(ju);
  if (!r) return false;
  out = jstr(env.e, r);
  env.e->DeleteLocalRef(r);
  return true;
}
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
bool plat_vin_online(const char* vin, VehicleId& out, char* err, size_t cap) {
  char url[128];
  snprintf(url, sizeof(url), "https://vpic.nhtsa.dot.gov/api/vehicles/DecodeVinValues/%s?format=json", vin);
  std::string body;
  if (!http_get(url, body, 15000)) { snprintf(err, cap, "NHTSA lookup failed (no internet?)"); return false; }
  char make[24] = "", model[40] = "", year[8] = "", trim[40] = "";
  json_field(body.c_str(), "Make", make, sizeof(make));
  json_field(body.c_str(), "Model", model, sizeof(model));
  json_field(body.c_str(), "ModelYear", year, sizeof(year));
  if (!json_field(body.c_str(), "Trim", trim, sizeof(trim))) json_field(body.c_str(), "Series", trim, sizeof(trim));
  if (!make[0] || !model[0]) { snprintf(err, cap, "NHTSA does not know this VIN"); return false; }
  bool start = true;
  for (char* s = make; *s; s++) { *s = start ? toupper((unsigned char)*s) : tolower((unsigned char)*s); start = *s == ' ' || *s == '-'; }
  out = VehicleId();
  snprintf(out.make, sizeof(out.make), "%s", make);
  snprintf(out.model, sizeof(out.model), "%s", model);
  snprintf(out.trim, sizeof(out.trim), "%s", trim);
  out.year = (uint16_t)atoi(year);
  return true;
}
// The manifest gives the dongle's latest version (for the dongle update card). The app itself
// is updated by the Kotlin side (it downloads the APK and hands it to the Android installer).
static void kv_parse(const std::string& t, const char* key, char* out, size_t cap) {
  out[0] = 0;
  std::string k = std::string(key) + "=";
  size_t p = t.find(k);
  if (p == std::string::npos) return;
  p += k.size();
  size_t e = t.find_first_of("\r\n", p);
  snprintf(out, cap, "%s", t.substr(p, e == std::string::npos ? std::string::npos : e - p).c_str());
}
bool plat_fw_check(FwManifest* m, char* err, size_t cap) {
  std::string t;
  if (!http_get("https://raw.githubusercontent.com/tnap1979/ford-asbuilt-esp32-tablet/fw-latest/manifest.txt", t, 15000)) {
    snprintf(err, cap, "Could not reach GitHub");
    return false;
  }
  char v[40];
  kv_parse(t, "android_build", v, sizeof(v)); m->tabletBuild = atoi(v);
  kv_parse(t, "dongle_version", m->dongleVersion, sizeof(m->dongleVersion));
  kv_parse(t, "dongle_size", v, sizeof(v)); m->dongleSize = (uint32_t)atol(v);
  kv_parse(t, "commit", m->commit, sizeof(m->commit));
  kv_parse(t, "date", m->date, sizeof(m->date));
  kv_parse(t, "android_url", m->tabletUrl, sizeof(m->tabletUrl));
  return true;
}
bool plat_fw_download_tablet(const FwManifest&, void (*)(int, const char*), char* err, size_t cap) {
  snprintf(err, cap, "Use Settings > App update");
  return false;
}
void plat_fw_install_tablet() {}

// ------------------------------------------------------------------ BLE link (via Kotlin)
class PhoneBleStream : public IByteStream {
 public:
  std::mutex mu;
  std::condition_variable cv;
  std::deque<uint8_t> inbox;
  std::atomic<bool> up{false};
  bool write(const uint8_t* d, size_t n) override {
    if (!up) return false;
    Env env;
    if (!env.e) return false;
    jbyteArray a = env.e->NewByteArray((jsize)n);
    env.e->SetByteArrayRegion(a, 0, (jsize)n, (const jbyte*)d);
    jboolean ok = env.e->CallStaticBooleanMethod(s_cls, m_bleWrite, a);
    env.e->DeleteLocalRef(a);
    return ok;
  }
  int read(uint8_t* d, size_t cap, uint32_t timeoutMs) override {
    std::unique_lock<std::mutex> lk(mu);
    if (!cv.wait_for(lk, std::chrono::milliseconds(timeoutMs), [&] { return !inbox.empty() || !up; })) return 0;
    if (inbox.empty()) return -1;   // link lost
    size_t n = 0;
    while (n < cap && !inbox.empty()) { d[n++] = inbox.front(); inbox.pop_front(); }
    return (int)n;
  }
  void push(const uint8_t* d, size_t n) {
    { std::lock_guard<std::mutex> g(mu); for (size_t i = 0; i < n; i++) inbox.push_back(d[i]); }
    cv.notify_all();
  }
  void lost() { up = false; cv.notify_all(); }
  void reset() { std::lock_guard<std::mutex> g(mu); inbox.clear(); }
};
static PhoneBleStream s_ble;          // the active byte link (dongle BLE, or a generic adapter)
static BridgeClient s_bridge(s_ble);
static ElmTransport s_elm(s_ble);
static FakeCar* s_car = nullptr;
static IsoTpUds* s_demoUds = nullptr;
static LinkKind s_kind = LinkKind::None;
static IUdsTransport* s_transport = nullptr;
static char s_dongleFw[12] = "";

IUdsTransport* plat_transport() { return s_transport; }
const char* plat_dongle_fw() { return s_dongleFw; }
static BridgeClient* bridge() { return s_kind == LinkKind::BleDongle ? &s_bridge : nullptr; }
bool plat_dongle_bench_mode(bool on, bool set, bool* result, uint8_t* reason, uint8_t* hits) { BridgeClient* b = bridge(); return b && b->benchMode(on, set, result, reason, hits); }
bool plat_dongle_status(BridgeStatus* st) { BridgeClient* b = bridge(); return b && st && b->status(*st); }
bool plat_dongle_batt(uint8_t cmd, BridgeBatt* bt) { BridgeClient* b = bridge(); return b && bt && b->batt(cmd, *bt); }
int plat_dongle_fota(uint8_t cmd, char* text, size_t cap) { BridgeClient* b = bridge(); return b ? b->fota(cmd, text, cap) : -1; }
BridgeClient* plat_dongle_bridge() { return bridge(); }
bool plat_bt_info(char* ownMac, size_t ocap, char* peer, size_t pcap, int* rssi, int* mtu) {
  if (s_kind != LinkKind::BleDongle) return false;
  Env env;
  if (!env.e) return false;
  jstring r = (jstring)env.e->CallStaticObjectMethod(s_cls, m_bleInfo);
  std::string s = jstr(env.e, r);
  if (r) env.e->DeleteLocalRef(r);
  char p[40] = "";
  int rs = 0, mt = 0;
  if (sscanf(s.c_str(), "%39[^|]|%d|%d", p, &rs, &mt) < 1) return false;
  snprintf(ownMac, ocap, "phone");
  snprintf(peer, pcap, "%s", p);
  *rssi = rs;
  *mtu = mt;
  return true;
}
void plat_link_disconnect() {
  if (s_kind == LinkKind::BleDongle || link_is_generic(s_kind)) { s_ble.lost(); call_void(m_bleDisconnect); }
  s_kind = LinkKind::None;
  s_transport = nullptr;
}
bool plat_link_connect(LinkKind kind, uint16_t kbps, char* detail, size_t cap) {
  plat_link_disconnect();
  if (kind == LinkKind::Demo) {
    if (!s_car) { s_car = new FakeCar(); s_demoUds = new IsoTpUds(*s_car); }
    fake_car_build_demo(*s_car, "3FA6P0VP8HR345192");
    snprintf(detail, cap, "Simulated vehicle - nothing is sent to a real car");
    s_transport = s_demoUds;
    s_kind = kind;
    return true;
  }
  if (kind != LinkKind::BleDongle && !link_is_generic(kind)) { snprintf(detail, cap, "Not available on the phone"); return false; }
  std::string err;
  {
    Env env;
    if (!env.e) { snprintf(detail, cap, "Internal error (no JVM)"); return false; }
    s_ble.reset();
    jstring r = (jstring)env.e->CallStaticObjectMethod(s_cls, m_bleConnect, (jint)kind, (jint)12000);
    err = jstr(env.e, r);
    if (r) env.e->DeleteLocalRef(r);
  }
  if (!err.empty()) { snprintf(detail, cap, "%s", err.c_str()); return false; }
  s_ble.up = true;
  if (link_is_generic(kind)) {   // ELM327-type adapter: AT-command setup, then UDS through it
    char d[96];
    s_kind = kind;
    s_elm.setTrace([](const char* l) { fab_log(LogLvl::Info, "ELM", "%s", l); });
    if (!s_elm.init(d, sizeof(d))) { snprintf(detail, cap, "%s", d); plat_link_disconnect(); return false; }
    snprintf(g_app.elm.ident, sizeof(g_app.elm.ident), "%s", s_elm.identity().c_str());
    const char* via = kind == LinkKind::ElmBle ? "Bluetooth LE" : kind == LinkKind::ElmWifi ? "WiFi" : "Bluetooth";
    snprintf(detail, cap, "%s over %s", d, via);
    s_transport = &s_elm;
    s_dongleFw[0] = 0;
    return true;
  }
  s_kind = LinkKind::BleDongle;
  s_transport = &s_bridge;
  uint8_t info[5];
  if (!s_bridge.hello(info, PHONE_KIND)) { snprintf(detail, cap, "Dongle did not answer. Firmware mismatch?"); plat_link_disconnect(); return false; }
  if (!s_bridge.setBitrate(kbps)) { snprintf(detail, cap, "Dongle could not start CAN at %d kbit/s", kbps); plat_link_disconnect(); return false; }
  snprintf(detail, cap, "Dongle v%d.%02d over Bluetooth, CAN %d kbit/s", info[1], info[2], kbps);
  snprintf(s_dongleFw, sizeof(s_dongleFw), "%d.%02d", info[1], info[2]);
  return true;
}

// ------------------------------------------------------------------ worker + UI queue
static std::mutex s_jobMu;
static std::condition_variable s_jobCv;
static std::deque<Job> s_jobs;
static std::mutex s_uiMu;
static std::vector<std::function<void()>> s_uiQueue;
static std::atomic<bool> s_started{false};

void plat_enqueue(const Job& job) {
  { std::lock_guard<std::mutex> g(s_jobMu); s_jobs.push_back(job); }
  s_jobCv.notify_one();
}
void plat_post_ui(std::function<void()> fn) {
  { std::lock_guard<std::mutex> g(s_uiMu); s_uiQueue.push_back(std::move(fn)); }
  call_void(m_onUiPost);   // Kotlin posts nativeDrainUi() to the main thread
}
static void worker() {
  Env env;   // stay attached for the worker's lifetime (BLE + HTTP callbacks)
  for (;;) {
    Job job;
    {
      std::unique_lock<std::mutex> lk(s_jobMu);
      s_jobCv.wait(lk, [] { return !s_jobs.empty(); });
      job = s_jobs.front();
      s_jobs.pop_front();
    }
    app_run_job(job);
  }
}

// ------------------------------------------------------------------ ui_* (main thread)
void ui_refresh() { call_void(m_onRefresh); }
void ui_busy_changed() { call_void(m_onBusy); }
void ui_live_update() { call_void(m_onLive); }
void ui_toast(const char* text, bool error) {
  LOGI("TOAST", "%s", text);
  Env env;
  if (!env.e) return;
  jstring t = mkstr(env.e, text ? text : "");
  env.e->CallStaticVoidMethod(s_cls, m_onToast, t, (jboolean)error);
  env.e->DeleteLocalRef(t);
}

// ------------------------------------------------------------------ JSON state
struct J {
  std::string s;
  bool first = true;
  void raw(const char* t) { s += t; }
  void sep() { if (!first) s += ','; first = false; }
  void key(const char* k) { sep(); s += '"'; s += k; s += "\":"; first = true; }
  void str(const char* v) {
    s += '"';
    for (const char* p = v ? v : ""; *p; p++) {
      unsigned char c = *p;
      if (c == '"' || c == '\\') { s += '\\'; s += (char)c; }
      else if (c == '\n') s += "\\n";
      else if (c == '\r') {}
      else if (c == '\t') s += "\\t";
      else if (c < 32 || c > 126) s += '?';
      else s += (char)c;
    }
    s += '"';
    first = false;
  }
  void kstr(const char* k, const char* v) { key(k); str(v); }
  void kint(const char* k, long v) { key(k); s += std::to_string(v); first = false; }
  void kflt(const char* k, double v) { key(k); char b[32]; snprintf(b, sizeof(b), "%.3f", v); s += b; first = false; }
  void kbool(const char* k, bool v) { key(k); s += v ? "true" : "false"; first = false; }
  void obj() { sep(); s += '{'; first = true; }
  void kobj(const char* k) { key(k); s += '{'; first = true; }
  void end() { s += '}'; first = false; }
  void arr(const char* k) { key(k); s += '['; first = true; }
  void aend() { s += ']'; first = false; }
};

static const char* link_status_name() {
  switch (g_app.linkStatus) {
    case LinkStatus::Connected: return "connected";
    case LinkStatus::Connecting: return "connecting";
    case LinkStatus::Error: return "error";
    default: return "disconnected";
  }
}

static std::string state_json() {
  J j;
  j.raw("{");
  j.kint("build", FW_BUILD);
  j.kstr("version", FAB_VERSION);
  j.kstr("root", s_root.c_str());
  j.kobj("link");
  j.kstr("status", link_status_name());
  j.kint("kind", (int)g_app.linkKind);
  j.kstr("detail", g_app.linkDetail);
  j.kstr("dongleFw", s_dongleFw);
  j.kbool("auto", g_app.autoLinking);
  j.kbool("generic", link_is_generic(g_app.linkKind));
  j.end();
  j.kobj("elm");
  j.kstr("host", g_app.elm.host); j.kint("port", g_app.elm.port); j.kstr("ident", g_app.elm.ident);
  j.kstr("bleAddr", g_app.elm.bleAddr);
  j.end();
  j.kbool("busy", g_app.busy);
  j.kstr("busyText", g_app.busyText);
  j.kint("busyPct", g_app.busyPct);
  // Vehicle
  j.kstr("vin", g_app.vin);
  j.kobj("veh");
  j.kstr("make", g_app.veh.make); j.kstr("model", g_app.veh.model); j.kint("year", g_app.veh.year); j.kstr("trim", g_app.veh.trim);
  j.end();
  // Modules
  j.kbool("scanned", g_app.scanned);
  j.kint("selModule", g_app.selModule);
  j.arr("modules");
  for (int i = 0; i < g_app.moduleCount; i++) {
    const ModuleEntry& m = g_app.modules[i];
    j.obj();
    j.kint("i", i); j.kint("addr", m.addr); j.kstr("tag", m.tag); j.kstr("name", m.name);
    j.kstr("part", m.part); j.kstr("hw", m.hw); j.kbool("present", m.present); j.kbool("critical", m.critical);
    j.end();
  }
  j.aend();
  // Selected module as-built summary (detail in nativeAbJson)
  j.kobj("ab");
  j.kbool("loaded", g_app.ab.loaded); j.kint("addr", g_app.ab.addr); j.kint("dirty", g_app.ab.dirtyCount());
  j.kint("blocks", g_app.ab.count); j.kbool("backedUp", g_app.backedUp);
  const char* wb = app_write_blocker();
  j.kstr("writeBlocker", wb ? wb : "");
  j.kint("selDb", g_app.selDb);
  j.kstr("dbTitle", g_db.loaded() ? g_db.title() : "");
  j.end();
  // DTCs
  j.kobj("dtc");
  j.kbool("scanned", g_app.dtcScanned); j.kint("total", g_app.dtcTotal); j.kint("sel", g_app.dtcSelMod);
  j.arr("mods");
  for (int i = 0; i < g_app.dtcModCount; i++) {
    const ModuleDtcs& d = g_app.dtc[i];
    j.obj();
    j.kint("i", i); j.kint("addr", d.addr); j.kstr("tag", d.tag); j.kstr("name", d.name); j.kbool("supported", d.supported);
    j.arr("codes");
    for (int k = 0; k < d.count; k++) {
      char c[16];
      dtc_format(d.codes[k], c, sizeof(c));
      uint8_t st = d.codes[k].status;
      j.obj();
      j.kstr("code", c); j.kstr("desc", dtc_describe(d.codes[k]));
      j.kbool("confirmed", dtc_confirmed(st)); j.kbool("pending", dtc_pending(st)); j.kbool("mil", dtc_mil_on(st));
      j.kbool("active", dtc_test_failed(st));
      j.end();
    }
    j.aend();
    j.end();
  }
  j.aend();
  j.end();
  // Car controls
  j.kobj("ctrl");
  j.kbool("on", g_app.ctrlEnabled); j.kbool("capturing", g_app.capturing); j.kstr("msg", g_app.ctrlMsg);
  j.arr("slots");
  for (int i = 0; i < kCtrlSlotCount; i++) {
    j.obj();
    j.kint("i", i); j.kstr("label", kCtrlSlots[i].label); j.kstr("group", kCtrlSlots[i].group);
    j.kbool("learned", g_app.ctrl[i].learned);
    if (g_app.ctrl[i].learned) { char t[8]; snprintf(t, sizeof(t), "%03X", g_app.ctrl[i].id); j.kstr("id", t); j.kint("bits", g_app.ctrl[i].bits); }
    j.end();
  }
  j.aend();
  j.end();
  // Odometer
  j.kobj("odo");
  j.kint("km", g_app.odoKm); j.kint("did", g_app.odoDid); j.kbool("pcm", g_app.odoDid == FAB_DID_TOTAL_DISTANCE);
  j.end();
  // Live gauges
  const LiveData& L = g_app.live;
  j.kobj("live");
  j.kbool("active", g_app.liveActive); j.kbool("rec", g_app.liveRec); j.kstr("recPath", g_app.liveRecPath);
  j.kint("rpm", L.rpm); j.kint("kph", L.speedKph); j.kint("coolant", L.coolantC); j.kint("intake", L.intakeC);
  j.kint("map", L.mapKpa); j.kint("baro", L.baroKpa); j.kint("throttle", L.throttlePct);
  j.kflt("timing", L.timingDeg); j.kflt("volts", L.ecuVolts);
  j.end();
  j.kobj("perf");
  const PerfRun& P = g_app.perf;
  j.kint("state", P.state); j.kflt("t60", P.t60); j.kflt("t100", P.t100); j.kflt("qtr", P.qtrTime); j.kflt("trap", P.qtrTrapKph);
  j.kflt("dist", P.distM); j.kflt("elapsed", P.elapsed); j.kint("kph", P.speedKph);
  j.end();
  // TPMS (BCM read)
  j.kbool("tpmsRead", g_app.tpmsRead);
  j.arr("tpms");
  for (int i = 0; i < 4; i++) { j.sep(); j.str(g_app.tpms[i]); }
  j.aend();
  // Dongle status + battery tests
  j.kobj("dongle");
  j.kbool("known", g_app.dstatKnown); j.kbool("supplyValid", g_app.dstatSupplyValid); j.kflt("supplyV", g_app.dstatSupplyV);
  j.kbool("battValid", g_app.dstatBattValid); j.kflt("battV", g_app.dstatBattV); j.kbool("usbOnly", g_app.dstatUsbOnly);
  j.kbool("bench", g_app.dongleBench); j.kbool("benchKnown", g_app.dongleBenchKnown);
  j.kbool("bus2", g_app.dstatBus2); j.kint("bus2Kbps", g_app.dstatBus2Kbps);
  j.end();
  j.kobj("batt");
  j.kbool("known", g_app.battKnown); j.kint("state", g_app.battState); j.kint("kind", g_app.battKind);
  j.kflt("rest", g_app.battRest); j.kflt("min", g_app.battMin); j.kflt("avg", g_app.battAvg);
  j.kflt("drainVph", g_app.battDrainVph); j.kint("drainN", g_app.battDrainN); j.kstr("verdict", g_app.battVerdict);
  j.end();
  // PATS
  j.kobj("pats");
  j.kbool("read", g_app.pats.read); j.kbool("secAccess", g_app.pats.securityAccessAllowed);
  j.kbool("keyRead", g_app.pats.keyReadFeature); j.kint("type", g_app.pats.immobilizerType); j.kstr("note", g_app.pats.note);
  j.end();
  // Reports
  j.kstr("healthSummary", g_app.healthSummary);
  j.kstr("lastReport", g_app.lastReportPath);
  j.kobj("diff");
  if (g_app.diff) {
    const DiffResult& d = *g_app.diff;
    j.kbool("have", true); j.kbool("ok", d.ok); j.kstr("error", d.error.c_str()); j.kstr("file", d.factoryFile.c_str());
    j.kstr("report", d.reportPath.c_str());
    j.arr("lines");
    for (size_t i = 0; i < d.lines.size() && i < 400; i++) {
      const DiffLine& l = d.lines[i];
      char a[24], lv[16] = "", fv[16] = "";
      ab_format_addr(l.addr, l.block, l.line, a, sizeof(a));
      for (int k = 0; k < l.len; k++) { snprintf(lv + 2 * k, 3, "%02X", l.live[k]); snprintf(fv + 2 * k, 3, "%02X", l.fact[k]); }
      j.obj();
      j.kint("i", (long)i); j.kint("addr", l.addr); j.kstr("at", a); j.kstr("live", lv); j.kstr("fact", fv); j.kstr("meaning", l.meaning.c_str());
      j.end();
    }
    j.aend();
  } else j.kbool("have", false);
  j.end();
  // Auto-Fix
  j.kobj("fix");
  j.kint("sel", g_app.fixSel); j.kstr("summary", g_app.fixSummary); j.kint("pending", g_app.fixPending);
  j.kbool("lastApply", g_app.fixLastApply); j.kstr("report", g_app.fixReport ? g_app.fixReport->c_str() : "");
  j.arr("recipes");
  for (int i = 0; i < kFixRecipeCount; i++) {
    j.obj(); j.kint("i", i); j.kstr("title", kFixRecipes[i].title); j.kstr("desc", kFixRecipes[i].desc);
    j.kbool("hidden", kFixRecipes[i].hidden); j.end();
  }
  j.aend();
  j.kint("tpmsOff", autofix_find("TPMS OFF")); j.kint("tpmsOn", autofix_find("TPMS ON"));
  j.end();
  // Factory restore
  j.kobj("fr");
  j.kbool("vinOk", g_app.frVinOk); j.kstr("msg", g_app.frMsg);
  j.arr("plan");
  if (g_app.frPlan)
    for (size_t i = 0; i < g_app.frPlan->size(); i++) {
      const FrModule& f = (*g_app.frPlan)[i];
      j.obj();
      j.kint("i", (long)i); j.kint("addr", f.addr); j.kstr("tag", f.tag); j.kstr("name", f.name); j.kbool("present", f.present);
      j.kbool("readOk", f.readOk); j.kbool("layoutOk", f.layoutOk); j.kint("lines", f.lines); j.kint("diff", f.diff);
      j.kbool("include", f.include); j.kbool("forceable", f.forceable); j.kstr("reason", f.reason.c_str());
      j.end();
    }
  j.aend();
  j.end();
  // Module swap assistant
  j.kobj("swap");
  j.kint("step", g_app.swapStep); j.kint("addr", g_app.swapAddr);
  j.kstr("oldSw", g_app.swapOldSw); j.kstr("oldHw", g_app.swapOldHw); j.kstr("newSw", g_app.swapNewSw); j.kstr("newHw", g_app.swapNewHw);
  j.kstr("backup", g_app.swapBackup); j.kbool("haveOld", (bool)g_app.swapOld); j.kbool("haveNew", (bool)g_app.swapNew);
  j.end();
  // Firmware (dongle)
  j.kobj("fw");
  j.kbool("checked", g_app.fwChecked); j.kstr("msg", g_app.fwMsg); j.kstr("dongleLatest", g_app.fw.dongleVersion);
  j.kint("appLatest", g_app.fw.tabletBuild); j.kstr("appUrl", g_app.fw.tabletUrl);
  j.end();
  // Settings
  j.kobj("set");
  j.kbool("expert", g_app.set.expert); j.kbool("autoLink", g_app.set.autoLink); j.kbool("autoScan", g_app.set.autoScan);
  j.kbool("resetAfterWrite", g_app.set.resetAfterWrite); j.kbool("shop", g_app.shopMode);
  j.kbool("autoUpdate", plat_flag_get("autoupd", true));
  j.end();
  j.raw("}");
  return j.s;
}

// The selected module's as-built lines + decoded features (only built when that screen is open).
static std::string ab_json() {
  J j;
  j.raw("{");
  const AbModule& m = g_app.ab;
  j.kbool("loaded", m.loaded);
  j.kint("addr", m.addr);
  j.arr("blocks");
  for (int bi = 0; bi < m.count; bi++) {
    const AbBlock& b = m.blocks[bi];
    j.obj();
    j.kint("block", b.block);
    j.kbool("dirty", b.dirty());
    j.arr("lines");
    for (int ln = 1; ln <= ab_line_count(b); ln++) {
      char t[64];
      ab_format_line(m.addr, b, ln, t, sizeof(t));
      int off = (ln - 1) * AB_LINE_BYTES, n = ab_line_len(b, ln);
      bool d = memcmp(b.data + off, b.orig + off, n) != 0;
      std::string dg, og;
      for (int k = 0; k < ab_digit_count(b, ln); k++) {
        char c[2];
        snprintf(c, 2, "%X", ab_digit_get(b, ln, k)); dg += c;
        snprintf(c, 2, "%X", ab_digit_get(b, ln, k, true)); og += c;
      }
      j.obj(); j.kint("n", ln); j.kint("block", b.block); j.kstr("text", t); j.kbool("dirty", d);
      j.kstr("digits", dg.c_str()); j.kstr("orig", og.c_str()); j.end();
    }
    j.aend();
    j.end();
  }
  j.aend();
  // Feature databases for this module address (picker) + the loaded one's decoded fields.
  j.arr("dbs");
  for (int i = 0; i < g_app.dbCount; i++)
    if (g_app.dbIndex[i].addr == m.addr) {
      j.obj(); j.kint("i", i); j.kstr("title", g_app.dbIndex[i].title); j.kint("from", g_app.dbIndex[i].yearFrom);
      j.kint("to", g_app.dbIndex[i].yearTo); j.kint("count", g_app.dbIndex[i].count); j.end();
    }
  j.aend();
  j.kint("selDb", g_app.selDb);
  j.arr("features");
  if (g_db.loaded() && m.loaded) {
    const FeatVec& fv = g_db.features();
    for (size_t fi = 0; fi < fv.size(); fi++) {
      const AbFeature& f = fv[fi];
      AbBlock* b = const_cast<AbModule&>(m).find(f.block);
      if (!b) continue;
      char cur[16] = "";
      ab_field_hex(*b, f, cur, sizeof(cur));
      if (!cur[0]) continue;
      const char* lab = g_db.currentLabel(f, *b);
      j.obj();
      j.kint("i", (long)fi); j.kint("b", f.block); j.kint("l", f.line); j.kint("sn", f.startNib); j.kint("nn", f.nNib);
      j.kstr("cat", ab_plain_category(f.category).c_str()); j.kstr("title", ab_plain_title(f.title).c_str());
      j.kstr("raw", f.title); j.kstr("notes", f.notes ? f.notes : "");
      j.kstr("where", ab_where(m.addr, f).c_str()); j.kint("kind", (int)ab_feature_kind(g_db, f));
      {
        bool chg = false;
        for (int n = f.startNib; n < f.startNib + f.nNib && n < ab_digit_count(*b, f.line); n++)
          chg |= ab_digit_get(*b, f.line, n) != ab_digit_get(*b, f.line, n, true);
        j.kbool("changed", chg);
      }
      j.kstr("cur", cur); j.kstr("curLabel", lab ? lab : "");
      j.arr("vals");
      for (int vi = 0; vi < f.valCount && vi < 64; vi++) {
        const AbValue& v = g_db.value(f, vi);
        j.obj(); j.kstr("k", v.key); j.kstr("l", v.label); j.end();
      }
      j.aend();
      j.end();
    }
  }
  j.aend();
  j.raw("}");
  return j.s;
}

// ------------------------------------------------------------------ actions (main thread)
static std::vector<std::string> split(const std::string& s, char c, int max = 64) {
  std::vector<std::string> out;
  size_t p = 0;
  while ((int)out.size() < max - 1) {
    size_t q = s.find(c, p);
    if (q == std::string::npos) break;
    out.push_back(s.substr(p, q - p));
    p = q + 1;
  }
  out.push_back(s.substr(p));
  return out;
}

static std::string do_action(const std::string& cmd, const std::string& arg) {
  auto I = [&](int def = 0) { return arg.empty() ? def : atoi(arg.c_str()); };
  if (cmd == "connect") { app_request(JobKind::Connect, LinkKind::BleDongle); return ""; }
  if (cmd == "demo") { app_request(JobKind::Connect, LinkKind::Demo); return ""; }
  if (cmd == "connectGeneric") {   // "ble" | "wifi" | "bt"
    LinkKind k = arg == "wifi" ? LinkKind::ElmWifi : arg == "bt" ? LinkKind::ElmBt : LinkKind::ElmBle;
    app_request(JobKind::Connect, k);
    return "";
  }
  if (cmd == "elmSet") {   // "host|port|ssid"
    auto p = split(arg, '|');
    if (p.size() > 0 && !p[0].empty()) snprintf(g_app.elm.host, sizeof(g_app.elm.host), "%s", p[0].c_str());
    if (p.size() > 1 && atoi(p[1].c_str()) > 0) g_app.elm.port = (uint16_t)atoi(p[1].c_str());
    app_elm_save();
    ui_refresh();
    return "";
  }
  if (cmd == "autoConnect") { if (g_app.linkStatus != LinkStatus::Connected && !g_app.busy) app_auto_connect(); return ""; }
  if (cmd == "disconnect") { app_request(JobKind::Disconnect); return ""; }
  if (cmd == "readVin") { app_request(JobKind::ReadVin); return ""; }
  if (cmd == "vinTyped") { app_set_vehicle_vin(arg.c_str(), VehSource::VinTyped); ui_refresh(); return ""; }
  if (cmd == "vinOnline") { app_request(JobKind::VinOnline); return ""; }
  if (cmd == "scan") { app_request(JobKind::Scan); return ""; }
  if (cmd == "selectModule") { app_select_module(I(-1)); ui_refresh(); return ""; }
  if (cmd == "selectDb") { app_select_db(I(-1)); ui_refresh(); return ""; }
  if (cmd == "readAb") { app_request(JobKind::ReadAb); return ""; }
  if (cmd == "writeAb") { app_request(JobKind::WriteAb); return ""; }
  if (cmd == "saveBackup") { app_request(JobKind::SaveBackup); return ""; }
  if (cmd == "revertEdits") { g_app.ab.revert(); ui_refresh(); return ""; }
  if (cmd == "setField" || cmd == "setFieldVal") {   // "fi|hex" or "fi|valueIndex"
    auto p = split(arg, '|');
    if (p.size() < 2 || !g_db.loaded()) return "error";
    size_t fi = (size_t)atoi(p[0].c_str());
    if (fi >= g_db.features().size()) return "error";
    const AbFeature& f = g_db.features()[fi];
    AbBlock* b = g_app.ab.find(f.block);
    const char* hex = p[1].c_str();
    if (cmd == "setFieldVal") {
      int vi = atoi(hex);
      if (vi < 0 || vi >= f.valCount) return "error";
      hex = g_db.value(f, vi).key;
    }
    if (!b || !ab_field_set_hex(*b, f, hex)) { ui_toast("That field is outside the data this module returned", true); return "error"; }
    ui_refresh();
    return "";
  }
  if (cmd == "setLine") {   // a full "720-01-01 xxxx xxxx xx" line typed by the user
    uint16_t a; uint8_t bl, ln, d[AB_LINE_BYTES]; int n; bool ck;
    if (!ab_parse_line(arg.c_str(), a, bl, ln, d, n, ck) || a != g_app.ab.addr) { ui_toast("Not a line for this module", true); return "error"; }
    AbBlock* b = g_app.ab.find(bl);
    if (!b || ln < 1 || ln > ab_line_count(*b) || n != ab_line_len(*b, ln)) { ui_toast("That line doesn't exist on this module", true); return "error"; }
    memcpy(b->data + (ln - 1) * AB_LINE_BYTES, d, n);
    ui_refresh();
    return "";
  }
  if (cmd == "explain") {   // plain-English explanation of feature fi
    size_t fi = (size_t)atoi(arg.c_str());
    if (!g_db.loaded() || fi >= g_db.features().size()) return "";
    const AbFeature& f = g_db.features()[fi];
    AbBlock* b = g_app.ab.find(f.block);
    return b ? ab_explain(g_db, f, *b, g_app.ab.addr) : "";
  }
  if (cmd == "featRevert") {   // put feature fi back to the value read from the car
    size_t fi = (size_t)atoi(arg.c_str());
    if (!g_db.loaded() || fi >= g_db.features().size()) return "error";
    const AbFeature& f = g_db.features()[fi];
    AbBlock* b = g_app.ab.find(f.block);
    if (b) for (int n = f.startNib; n < f.startNib + f.nNib; n++) ab_digit_set(*b, f.line, n, ab_digit_get(*b, f.line, n, true));
    ui_refresh();
    return "";
  }
  if (cmd == "digitExplain" || cmd == "digitSet" || cmd == "digitTry") {   // "block|line|nib[|value]"
    auto p = split(arg, '|');
    if (p.size() < 3) return "";
    AbBlock* b = g_app.ab.find((uint8_t)atoi(p[0].c_str()));
    int ln = atoi(p[1].c_str()), nib = atoi(p[2].c_str());
    if (!b || ln < 1 || ln > ab_line_count(*b) || nib < 0 || nib >= ab_digit_count(*b, ln)) return "";
    if (cmd == "digitExplain") return ab_digit_explain(g_db, *b, g_app.ab.addr, ln, nib);
    uint8_t v = (uint8_t)strtoul(p.size() > 3 ? p[3].c_str() : "0", nullptr, 16);
    if (cmd == "digitTry") return ab_digit_try(g_db, *b, ln, nib, v);
    ab_digit_set(*b, ln, nib, v);
    ui_refresh();
    return "";
  }
  if (cmd == "importBackup") {
    char err[96] = "";
    if (!app_import_backup_text(arg.c_str(), err, sizeof(err))) { ui_toast(err, true); return "error"; }
    ui_toast("Backup loaded as pending changes - review, then Write");
    ui_refresh();
    return "";
  }
  if (cmd == "scanDtcs") { app_request(JobKind::ScanDtcs); return ""; }
  if (cmd == "dtcSel") { g_app.dtcSelMod = I(-1); ui_refresh(); return ""; }
  if (cmd == "clearDtcs") { g_app.dtcSelMod = I(-1); app_request(JobKind::ClearDtcs); return ""; }
  if (cmd == "ctrlLoad") { app_ctrl_load(); return ""; }
  if (cmd == "ctrlPress") { app_ctrl_press(atoi(arg.c_str())); return ""; }
  if (cmd == "ctrlLearn") { app_ctrl_learn(atoi(arg.c_str())); return ""; }
  if (cmd == "ctrlForget") { app_ctrl_forget(atoi(arg.c_str())); return ""; }
  if (cmd == "ctrlEnable") { app_ctrl_enable(arg == "1"); return ""; }
  if (cmd == "ctrlCapture") { app_ctrl_capture_toggle(); return ""; }
  if (cmd == "readOdo") { app_request(JobKind::ReadOdo); return ""; }
  if (cmd == "writeOdo") { app_write_odometer((uint32_t)strtoul(arg.c_str(), nullptr, 10)); return ""; }
  if (cmd == "liveStart") { app_start_live(); return ""; }
  if (cmd == "liveStop") { app_stop_live(); return ""; }
  if (cmd == "liveRecord") { app_live_record(I() != 0); ui_refresh(); return ""; }
  if (cmd == "perfStart") { app_perf_start(); return ""; }
  if (cmd == "perfStop") { app_perf_stop(); return ""; }
  if (cmd == "autofix") { auto p = split(arg, '|'); app_autofix(atoi(p[0].c_str()), p.size() > 1 && p[1] == "1"); return ""; }
  if (cmd == "factoryPlan") { app_factory_plan(); return ""; }
  if (cmd == "frToggle") {
    int i = I(-1);
    if (g_app.frPlan && i >= 0 && i < (int)g_app.frPlan->size()) {
      FrModule& f = (*g_app.frPlan)[i];
      if (f.include || f.forceable || f.layoutOk) f.include = !f.include;
    }
    ui_refresh();
    return "";
  }
  if (cmd == "factoryRestore") { app_factory_restore(); return ""; }
  if (cmd == "factoryDiff") { app_factory_diff(); return ""; }
  if (cmd == "revertFactory") { auto p = split(arg, '|'); app_revert_to_factory((uint16_t)atoi(p[0].c_str()), p.size() > 1 ? atoi(p[1].c_str()) : -1); return ""; }
  if (cmd == "health") { app_health_report(); return ""; }
  if (cmd == "batt") { app_battery_test((uint8_t)I(3)); return ""; }
  if (cmd == "tpmsProbe") { app_tpms_probe(); return ""; }
  if (cmd == "pats") { app_pats_read(); return ""; }
  if (cmd == "swapStart") { g_app.swapAddr = (uint16_t)I(); g_app.swapOld.reset(); g_app.swapNew.reset(); g_app.swapStep = 1; ui_refresh(); return ""; }
  if (cmd == "swapRead") { app_swap_read(I() != 0); return ""; }
  if (cmd == "swapRestore") { app_swap_restore(); return ""; }
  if (cmd == "swapReset") { g_app.swapStep = 0; g_app.swapAddr = 0; g_app.swapOld.reset(); g_app.swapNew.reset(); ui_refresh(); return ""; }
  if (cmd == "dongleMode") { app_set_dongle_mode(I() != 0); return ""; }
  if (cmd == "dongleStatus") { app_poll_dongle_status(true); return ""; }
  if (cmd == "fwCheck") { app_fw_check(); return ""; }
  if (cmd == "dongleUpdate") { app_fw_update_dongle(); return ""; }
  if (cmd == "networkProbe") { app_network_probe(); return ""; }
  if (cmd == "shop") { app_set_shop_mode(I() != 0); ui_refresh(); return ""; }
  if (cmd == "setting") {   // "name|0/1"
    auto p = split(arg, '|');
    bool on = p.size() > 1 && p[1] == "1";
    if (p[0] == "expert") g_app.set.expert = on;
    else if (p[0] == "autoLink") g_app.set.autoLink = on;
    else if (p[0] == "autoScan") g_app.set.autoScan = on;
    else if (p[0] == "resetAfterWrite") g_app.set.resetAfterWrite = on;
    else if (p[0] == "autoUpdate") plat_flag_set("autoupd", on);
    plat_settings_changed();
    ui_refresh();
    return "";
  }
  if (cmd == "log") {   // the diagnostic log as text
    std::unique_ptr<char[]> b(new char[256 * 1024]);
    size_t n = fab_log_dump(b.get(), 256 * 1024);
    return std::string(b.get(), n);
  }
  if (cmd == "saveLog") { char p[80] = ""; return plat_save_log_sd(p, sizeof(p)) ? std::string(p) : std::string(""); }
  if (cmd == "mark") { fab_log_mark(arg.c_str()); return ""; }
  if (cmd == "readFile") {   // a file under root (reports, backups) as text
    char* t = plat_read_file(("/sd" + arg).c_str());
    std::string r = t ? t : "";
    free(t);
    return r;
  }
  if (cmd == "listFiles") {   // "dir|exts"
    auto p = split(arg, '|');
    std::unique_ptr<char[]> b(new char[16384]);
    plat_list_sd(p[0].c_str(), p.size() > 1 ? p[1].c_str() : ".txt", b.get(), 16384);
    return b.get();
  }
  return "unknown";
}

// ------------------------------------------------------------------ JNI exports
#define JFN(name) Java_com_tinkerhaus_fab_FabNative_##name

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void*) {
  s_vm = vm;
  return JNI_VERSION_1_6;
}

extern "C" JNIEXPORT void JNICALL JFN(nativeInit)(JNIEnv* e, jclass cls, jstring root) {
  if (s_started.exchange(true)) return;   // engine is process-wide; activity re-creation reuses it
  s_cls = (jclass)e->NewGlobalRef(cls);
  m_onUiPost = e->GetStaticMethodID(cls, "onUiPost", "()V");
  m_onRefresh = e->GetStaticMethodID(cls, "onRefresh", "()V");
  m_onBusy = e->GetStaticMethodID(cls, "onBusy", "()V");
  m_onLive = e->GetStaticMethodID(cls, "onLive", "()V");
  m_onToast = e->GetStaticMethodID(cls, "onToast", "(Ljava/lang/String;Z)V");
  m_bleConnect = e->GetStaticMethodID(cls, "bleConnect", "(II)Ljava/lang/String;");
  m_bleWrite = e->GetStaticMethodID(cls, "bleWrite", "([B)Z");
  m_bleDisconnect = e->GetStaticMethodID(cls, "bleDisconnect", "()V");
  m_bleInfo = e->GetStaticMethodID(cls, "bleInfo", "()Ljava/lang/String;");
  m_httpGet = e->GetStaticMethodID(cls, "httpGet", "(Ljava/lang/String;I)Ljava/lang/String;");
  s_root = jstr(e, root);
  static char* logStore = (char*)malloc(512 * 1024);
  fab_log_init(logStore, 512 * 1024);
  LOGI("BOOT", "phone app %d (%s), files at %s", FW_BUILD, FAB_VERSION, s_root.c_str());
  kv_load();
  settings_load();
  app_init();
  std::thread(worker).detach();
  __android_log_print(ANDROID_LOG_INFO, TAG, "engine up, %d databases", g_app.dbCount);
}

extern "C" JNIEXPORT jstring JNICALL JFN(nativeState)(JNIEnv* e, jclass) { return mkstr(e, state_json()); }
extern "C" JNIEXPORT jstring JNICALL JFN(nativeAbJson)(JNIEnv* e, jclass) { return mkstr(e, ab_json()); }
extern "C" JNIEXPORT jstring JNICALL JFN(nativeAction)(JNIEnv* e, jclass, jstring cmd, jstring arg) {
  return mkstr(e, do_action(jstr(e, cmd), jstr(e, arg)));
}
extern "C" JNIEXPORT void JNICALL JFN(nativeDrainUi)(JNIEnv*, jclass) {
  std::vector<std::function<void()>> q;
  { std::lock_guard<std::mutex> g(s_uiMu); q.swap(s_uiQueue); }
  for (auto& fn : q) fn();
}
extern "C" JNIEXPORT void JNICALL JFN(nativeBleRx)(JNIEnv* e, jclass, jbyteArray data) {
  jsize n = e->GetArrayLength(data);
  std::vector<uint8_t> b(n);
  e->GetByteArrayRegion(data, 0, n, (jbyte*)b.data());
  s_ble.push(b.data(), b.size());
}
extern "C" JNIEXPORT void JNICALL JFN(nativeBleLost)(JNIEnv*, jclass) {
  s_ble.lost();
  if ((g_app.linkKind == LinkKind::BleDongle || link_is_generic(g_app.linkKind)) && g_app.linkStatus == LinkStatus::Connected) {
    plat_post_ui([]() {
      g_app.linkStatus = LinkStatus::Disconnected;
      snprintf(g_app.linkDetail, sizeof(g_app.linkDetail), "%s", link_is_generic(g_app.linkKind) ? "Link to the OBD adapter dropped" : "Bluetooth link to the dongle dropped");
      s_kind = LinkKind::None;
      s_transport = nullptr;
      ui_toast(link_is_generic(g_app.linkKind) ? "Adapter disconnected" : "Dongle disconnected", true);
      ui_refresh();
    });
  }
}
