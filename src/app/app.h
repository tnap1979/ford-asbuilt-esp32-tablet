// Application model shared by the tablet firmware and the host simulator.
// Everything here is portable; hardware access goes through the plat_* hooks.
#pragma once
#include "asbuilt.h"
#include "fabdb.h"
#include "uds.h"
#include "vehicle_db.h"
#include "autofix.h"
#include "controls.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

#define FAB_VERSION "1.0.0"
// What this unit calls itself on screen, on the network and to the dongle.
#if defined(FAB_PHONE)
#define DEV_NAME "phone"
#define DEV_NAME_CAP "Phone"
#define DEV_BLE_NAME "FAB-Phone"
#define DEV_HOSTNAME "fab-phone"
#define DEV_KIND 3
#elif defined(BOARD_TEMBED)
#define DEV_NAME "portable"
#define DEV_NAME_CAP "Portable"
#define DEV_BLE_NAME "FAB-Portable"
#define DEV_HOSTNAME "fab-portable"
#define DEV_KIND 2
#else
#define DEV_NAME "tablet"
#define DEV_NAME_CAP "Tablet"
#define DEV_BLE_NAME "FAB-Tablet"
#define DEV_HOSTNAME "fab-tablet"
#define DEV_KIND 1
#endif
// Incremental build number. BUMP THIS BY 1 ON EVERY FIRMWARE FLASH. It is shown on the boot
// splash, on the Settings/About line, and in the /stat endpoint, so the running build can be
// confirmed at a glance -- if the number on screen isn't the one just flashed, the flash didn't take.
#define FW_BUILD 1080
#define FAB_VERSION_FULL FAB_VERSION "  (build " FW_BUILD_STR ")"
#define FW_BUILD_STR2(x) #x
#define FW_BUILD_STR1(x) FW_BUILD_STR2(x)
#define FW_BUILD_STR FW_BUILD_STR1(FW_BUILD)
#define FW_SETUP_VERSION 1   // bump to re-run the first-boot setup wizard after a firmware change
#define MAX_MODULES 40
#define MAX_DBS 80
#define MAX_DTC_PER_MOD 20
#define WIFI_MAX_PROFILES 6

// A remembered WiFi network (name + password) for one-tap reconnect.
struct WifiProfile {
  char ssid[33] = "";
  char pass[65] = "";
};

// ElmBle / ElmWifi / ElmBt: generic ELM327-type adapters (ELM327, clones, OBDLink/STN, Vgate,
// Veepeak ...). ElmBt (classic Bluetooth serial) exists on the phone only: the ESP32-S3 has no
// classic Bluetooth. Appended after Demo so stored settings keep their meaning.
enum class LinkKind : uint8_t { None, DirectCan, WifiDongle, BleDongle, Demo, ElmBle, ElmWifi, ElmBt };
inline bool link_is_generic(LinkKind k) { return k == LinkKind::ElmBle || k == LinkKind::ElmWifi || k == LinkKind::ElmBt; }
inline bool link_is_our_dongle(LinkKind k) { return k == LinkKind::BleDongle || k == LinkKind::WifiDongle; }
enum class LinkStatus : uint8_t { Disconnected, Connecting, Connected, Error };
enum class Page : uint8_t { Vehicle, Modules, AsBuilt, Dtc, Tools, Link, Settings, Setup };
enum class VehSource : uint8_t { None, VinRead, VinTyped, Manual };

struct ModuleEntry {
  uint16_t addr;
  const char* tag;
  const char* name;
  char part[26];  // software (strategy) part number, F188
  char hw[26];    // hardware part number, F113 (or F111)
  bool present;   // answered during the last scan
  bool critical;
};

// Latest firmware published by CI (fw-latest/manifest.txt).
struct FwManifest {
  int tabletBuild = 0;
  uint32_t tabletSize = 0;
  char tabletMd5[33] = "";
  char dongleVersion[12] = "";
  uint32_t dongleSize = 0;
  char commit[12] = "";
  char date[24] = "";
  char tabletUrl[160] = "";    // commit-pinned image URLs (immutable -> always match the MD5)
  char dongleUrl[160] = "";
};

// WiFi details for the WiFi info popup.
struct WifiInfo {
  bool connected = false;
  char mode[12] = "";          // "Station", "Access point", "Off"
  char ssid[33] = "", bssid[20] = "", mac[20] = "", hostname[33] = "";
  char ip[16] = "", mask[16] = "", gateway[16] = "", dns1[16] = "", dns2[16] = "";
  int rssi = 0, channel = 0, txPowerDbm = 0;
  char status[96] = "";        // human status when not connected
};

struct Settings {
  bool dark = false;          // legacy; theme now carries light/dark
  uint8_t themeId = 1;        // index into the theme registry (default: Gold Dark)
  bool autoRotate = false;     // off by default: pick orientation manually below (smoother, simpler)
  uint8_t rotation = 0;        // 0..3 = 0/90/180/270 degrees
  uint16_t sleepSec = 150;     // 0 = never
  bool expert = false;         // allow writes to safety/powertrain modules
  bool autoLink = true;        // auto-connect to the BLE dongle whenever it's in range (no manual pairing)
  bool autoScan = true;        // on connect, auto-read VIN + scan modules (like FORScan)
  bool resetAfterWrite = true;
  uint16_t canKbps = 500;
  LinkKind lastLink = LinkKind::BleDongle;  // BLE keeps the WiFi radio free for OTA
  char wifiSsid[33] = "";
  char wifiPass[65] = "";
};

// Live OBD-II readings for the gauges tool. Sentinels mark "not read yet".
struct LiveData {
  int rpm = -1;
  int speedKph = -1;
  int coolantC = -1000;
  int intakeC = -1000;
  int mapKpa = -1;       // intake manifold absolute pressure
  int throttlePct = -1;
  int baroKpa = -1;      // barometric pressure (for true boost)
  float timingDeg = -999; // ignition timing advance
  float ecuVolts = -1;   // control module voltage (OBD 0x42)
  bool valid = false;
};

// Performance timer (Tools > Performance Timer): PCM speed, ~10 Hz.
struct PerfRun {
  uint8_t state = 0;       // 0 off, 1 waiting for a stop, 2 armed (stopped), 3 running, 4 done
  float t60 = 0, t100 = 0; // seconds to 60 mph / 100 km/h (0 = not reached)
  float qtrTime = 0, qtrTrapKph = 0;
  float distM = 0, elapsed = 0;
  int speedKph = 0;
};

// PATS / immobilizer status read from the body control module's as-built config.
// These bits are readable without security access; key *programming* is not (see
// app_pats_program and the manual wizard).
struct PatsStatus {
  bool read = false;
  bool securityAccessAllowed = false;  // 726-39-01 "PATS Timed Security Access Feature"
  bool keyReadFeature = false;         // 726-47-01 "PATS Key Read Feature"
  int  immobilizerType = -1;           // 726-41-01 transceiver type cfg (-1 = unread)
  char note[80] = "";
};

// Trouble codes read from one module.
struct ModuleDtcs {
  uint16_t addr = 0;
  const char* tag = "";
  const char* name = "";
  bool supported = false;   // module answered ReadDTCInformation (0x19)
  uint8_t count = 0;        // codes stored (capped at MAX_DTC_PER_MOD)
  DtcCode codes[MAX_DTC_PER_MOD];
};

struct AppState {
  Page page = Page::Vehicle;
  LinkKind linkKind = LinkKind::None;
  LinkStatus linkStatus = LinkStatus::Disconnected;
  char linkDetail[96] = "";
  // Generic ELM327-type adapter settings (persisted with plat_kv_*).
  struct {
    char ssid[33] = "";            // adapter's WiFi network ("" = find one named like an OBD adapter)
    char pass[65] = "";
    char host[40] = "192.168.0.10";
    uint16_t port = 35000;
    char bleAddr[24] = "";         // last generic BLE adapter used (preferred next time)
    char ident[48] = "";           // "OBDLink CX (STN2255 v5.6)" / "ELM327 v1.5" of the connected adapter
  } elm;
  char vin[18] = "";
  VehSource vehSource = VehSource::None;
  VehicleId veh;
  ModuleEntry modules[MAX_MODULES];
  int moduleCount = 0;
  bool scanned = false;
  int selModule = -1;
  int pendingModule = -1;      // a module tap to process in loop() (deep DB load must not run in the LVGL event stack)
  int pendingRotation = -1;    // a rotation pick to apply in loop() (rebuilding inside the dropdown event hangs)
  bool pendingWifiApply = false;  // SSID/pass changed: (re)connect WiFi from loop(), never inside the LVGL event (crashes)
  AbModule ab;                 // as-built of the selected module
  bool backedUp = false;       // original of `ab` saved since it was read
  AbDbIndexRow dbIndex[MAX_DBS];
  int dbCount = 0;
  int selDb = -1;              // index into dbIndex for the loaded g_db
  bool busy = false;
  bool autoLinking = false;    // a quiet background dongle search is running
  char busyText[64] = "";
  int busyPct = 0;
  // Diagnostic trouble codes
  ModuleDtcs dtc[MAX_MODULES];
  int dtcModCount = 0;        // modules that answered 0x19 during the last DTC scan
  int dtcTotal = 0;          // total stored/pending codes across all modules
  bool dtcScanned = false;
  int dtcSelMod = -1;        // module whose codes are shown (-1 = the module summary)
  // Odometer (instrument cluster)
  long odoKm = -1;           // last reading in km, or -1 if not read
  uint16_t odoDid = 0;       // the DID that answered (identifies the cluster family)
  uint8_t odoScale = 0;      // cluster raw units per km (1 or 10), 0 = not confirmed
  int toolSel = -1;          // Tools tab: -1 = launcher menu, else the selected tool
  int resSel = -1;           // Resources tool: -1 = guide list, else the open guide index
  WifiProfile wifiProfiles[WIFI_MAX_PROFILES];  // remembered networks (persisted separately)
  int wifiProfileCount = 0;
  PatsStatus pats;           // last PATS/immobilizer read
  bool dongleBench = false;      // dongle bench-sim broadcast ON (true) vs vehicle-safe/passive (false)
  bool dongleBenchKnown = false; // have we queried the dongle's mode since connecting?
  // Dongle power status (polled quietly every 5 s while linked; see app_poll_dongle_status).
  bool dstatKnown = false;        // dongle answered a status request
  bool dstatSupplyValid = false, dstatBattValid = false, dstatBus2 = false;
  bool dstatUsbOnly = false;      // dongle measures its supply and there's no OBD 12 V (USB only)
  float dstatSupplyV = 0, dstatBattV = 0;
  uint16_t dstatBus2Kbps = 0;
  uint8_t dstatBus2Mods = 0;
  uint32_t dstatMs = 0;           // fab_millis() of the last good reply
  bool dstatPending = false;
  uint8_t dstatFotaState = 0, dstatFotaPct = 0;
  // Firmware updates (Settings > Firmware updates)
  FwManifest fw;
  bool fwChecked = false;
  // Reports (Tools > Factory comparison / Health report / Reports & history)
  std::shared_ptr<struct DiffResult> diff;   // last factory comparison
  char healthSummary[128] = "";
  char lastReportPath[80] = "";
  bool shopMode = false;          // locked-down customer mode (persisted as a flag)
  // Battery tests (Tools > Battery Tests), via the dongle
  uint8_t battState = 0, battKind = 0;
  float battRest = 0, battMin = 0, battAvg = 0, battDrainVph = 0;
  uint8_t battDrainN = 0;
  char battVerdict[64] = "";
  bool battKnown = false;
  // Live gauge recording + performance timer + TPMS probe
  bool liveRec = false;
  char liveRecPath[64] = "";
  PerfRun perf;
  volatile bool perfActive = false;
  char tpms[4][48] = {"", "", "", ""};   // probe results per wheel (raw + decode)
  bool tpmsRead = false;
  // Module swap assistant
  int swapStep = 0;
  uint16_t swapAddr = 0;
  std::shared_ptr<AbModule> swapOld, swapNew;
  char swapOldSw[28] = "", swapOldHw[28] = "", swapNewSw[28] = "", swapNewHw[28] = "";
  char swapBackup[96] = "";
  char fwMsg[112] = "";
  // Auto-Fix
  int fixSel = 0;
  std::shared_ptr<std::string> fixReport;   // last check/fix result (plain text)
  char fixSummary[128] = "";
  // Car controls (learned steering-wheel / audio / climate buttons), per VIN
  CtrlButton ctrl[FAB_CTRL_MAX];
  char ctrlVin[18] = "";           // VIN the loaded set belongs to
  bool ctrlEnabled = false;        // button emulation switched on (dongle side too); off at connect
  bool capturing = false;          // a manual bus capture is running on the dongle
  char ctrlMsg[128] = "";
  int fixPending = -1;       // changes found by the last check (-1 = not checked)
  bool fixLastApply = false; // last run wrote (true) or only checked (false)
  // Factory restore (all modules)
  std::shared_ptr<std::vector<FrModule>> frPlan;
  char frMsg[200] = "";
  bool frVinOk = false;
  LiveData live;             // latest OBD-II gauge readings
  volatile bool liveActive = false;  // true while the gauges tool polls (worker loops on it)
  Settings set;
};
extern AppState g_app;
extern AbDb g_db;

enum class JobKind : uint8_t { Connect, Disconnect, ReadVin, Scan, ReadAb, WriteAb, SaveBackup, VinOnline,
                               ScanDtcs, ClearDtcs, ReadOdo, WriteOdo, LiveData,
                               ApplyAbPreset, ApplyAbBits, PatsRead, SetDongleMode, NetworkProbe,
                               DongleStatus, FwCheck, FwUpdateTablet, FwUpdateDongle,
                               FactoryDiff, HealthReport, BattTest, PerfTimer, TpmsProbe,
                               SwapRead, AutoFix, FactoryPlan, FactoryRestore,
                               CtrlLearn, CtrlPress, CtrlMode, CtrlCapture, };
struct Job {
  JobKind kind;
  LinkKind link = LinkKind::None;
  uint16_t kbps = 500;
  uint16_t addr = 0;
  bool resetAfter = true;
  bool needBackup = false;
  bool autoScan = true;           // Connect: auto-provision (VIN + module scan) on success
  char vin[18] = "";
  uint32_t odoKm = 0;             // target mileage for WriteOdo
  // Reports
  uint16_t year = 0;
  const AbDbIndexRow* dbRows = nullptr;
  int dbCount = 0;
  char vehicle[64] = "";
  char battery[64] = "";
  uint8_t battCmd = 0;
  bool swapOld = false;
  int fixRecipe = 0;               // AutoFix: index into kFixRecipes
  bool fixApply = false;           // AutoFix: false = check only, true = check + write
  int ctrlSlot = -1;               // CtrlLearn / CtrlPress: index into kCtrlSlots
  bool ctrlOn = false;             // CtrlMode
  CtrlButton ctrlBtn;              // CtrlPress: the learned button
  std::shared_ptr<std::vector<uint16_t>> present;  // modules that answered the last scan
  std::shared_ptr<std::vector<uint16_t>> restoreAddrs;  // FactoryRestore: modules the user approved
  bool expert = false;
  std::shared_ptr<AbModule> ab;   // snapshot for WriteAb / SaveBackup
  // ApplyAbPreset: a set of FORScan-form lines to read-modify-write onto job.addr.
  // The pointer must outlive the job (static preset tables or a shared_ptr-held buffer).
  const char* const* presetLines = nullptr;
  int presetCount = 0;
  std::shared_ptr<std::vector<std::string>> presetOwned;  // keeps dynamic presets alive
  const char* presetWhat = "configuration";               // shown in the result toast
  // ApplyAbBits: surgically set one bit-field of one as-built line (read-modify-write),
  // leaving every other bit of that module untouched.
  uint8_t bitBlock = 0, bitLine = 0;
  uint8_t bitStart = 0, bitN = 0;
  uint32_t bitVal = 0;
  // SetDongleMode: enable (true) or disable (false) the dongle's bench-sim broadcast.
  bool modeOn = false;
};

// --- called by the UI (UI thread) --------------------------------------------
void app_init();
void app_request(JobKind kind, LinkKind link = LinkKind::None);
void app_auto_connect();               // quiet background BLE dongle link attempt (no overlay / toasts)
void app_set_vehicle_vin(const char* vin, VehSource src);
void app_set_vehicle_manual(const char* make, const char* model, uint16_t year, const char* trim);
void app_select_module(int idx);
void app_select_db(int idx);           // loads the feature database for the selected module
void app_write_odometer(uint32_t km);  // program the cluster odometer to a true-mileage value (km)
// Read-modify-write a set of as-built lines onto one module on-device (no FORScan).
// Reads the module fresh, overlays the lines, backs up the original, writes & verifies.
// `lines`/`count` must stay valid until the job runs (use a static table), or pass the
// same data via `owned` (copied, kept alive for you). `what` labels the result toast.
void app_apply_ab_preset(uint16_t addr, const char* const* lines, int count, const char* what,
                         std::shared_ptr<std::vector<std::string>> owned = nullptr);
void app_pats_read();                  // read PATS/immobilizer config from the body control module
void app_set_dongle_mode(bool benchOn); // toggle dongle bench-sim broadcast (vehicle-safe when off) over the link
void app_network_probe();               // run an automated diagnostic probe battery; raw results logged + saved to SD
// Surgically change one as-built bit-field on a module (read-modify-write-verify, backed up
// first). block/line are 1-based; startBit is the bit offset within the line (nibble i -> 4*i),
// nbits the field width, val the new value. Used for safe single-setting changes like SYNC nav.
void app_apply_ab_bits(uint16_t addr, uint8_t block, uint8_t line, uint8_t startBit, uint8_t nbits,
                       uint32_t val, const char* what);
void app_wifi_save_current();          // remember the active SSID/password as a profile (dedup by SSID)
void app_wifi_use_profile(int i);      // load profile i into the active network and reconnect
void app_wifi_forget_profile(int i);   // delete profile i
void app_start_live();                 // begin polling OBD-II gauge data (while the gauges tool is open)
void app_stop_live();                  // stop the gauge poll
void dbg_crumb(uint32_t c);            // record a progress breadcrumb (RTC-backed on tablet)
bool app_import_backup_text(const char* text, char* err, size_t cap);
const ModuleEntry* app_sel_module();
// Why writing is not allowed right now, or nullptr when it is.
const char* app_write_blocker();

// --- executed on the worker ----------------------------------------------------
void app_run_job(const Job& job);

// --- platform hooks ---------------------------------------------------------------
IUdsTransport* plat_transport();
// Set (set=true) or query (set=false) the dongle's bench-sim broadcast over the active
// dongle link. Returns true on a valid reply; *result = resulting broadcast state.
// Returns false when the active link is not a dongle (direct CAN / demo).
bool plat_dongle_bench_mode(bool on, bool set, bool* result, uint8_t* blockReason = nullptr, uint8_t* hits = nullptr);
struct BridgeStatus;
bool plat_dongle_status(BridgeStatus* st);
void app_poll_dongle_status(bool force);   // quiet background poll (UI timer calls it)
// Firmware updates from GitHub (fw-latest)
void app_factory_diff();
void app_health_report();
void app_revert_to_factory(uint16_t addr, int lineIndex);   // lineIndex = index in diff->lines, -1 = whole module
void app_set_shop_mode(bool on);
void app_elm_save();   // persist g_app.elm
// Car controls
void app_ctrl_load();                 // load the learned buttons for the current VIN
void app_ctrl_learn(int slot);        // listen for the real button (needs the FAB dongle)
void app_ctrl_press(int slot);        // replay a learned button (needs emulation on)
void app_ctrl_enable(bool on);        // switch button emulation on/off on the dongle
void app_ctrl_forget(int slot);
void app_ctrl_capture_toggle();   // start/stop a manual bus capture (car may be off+locked)
void app_battery_test(uint8_t kind);       // 1 crank, 2 charging, 3 = just refresh results
void app_live_record(bool on);
void app_perf_start();
void app_perf_stop();
void app_tpms_probe();
void app_swap_read(bool oldModule);        // read part numbers + as-built of the module being swapped
void app_swap_restore();                   // write the old configuration onto the new module
// Auto-Fix: run recipe `idx` (kFixRecipes). apply=false only checks and explains; apply=true
// also backs up, writes the corrected digits, resets the modules, clears config codes, re-checks.
void app_autofix(int idx, bool apply);
// Factory as-built restore: plan() verifies the car's VIN == the factory file's VIN and lists
// what each module would get; restore() writes the approved modules back to factory.
void app_factory_plan();
void app_factory_restore();
struct BridgeBatt;
bool plat_dongle_batt(uint8_t cmd, BridgeBatt* b);
void app_fw_check();
void app_auto_update_tick();   // status timer: silent GitHub check + self-install when idle (not in a car session)
void app_fw_update_tablet();
void app_fw_update_dongle();
bool plat_fw_check(FwManifest* m, char* err, size_t cap);
bool plat_fw_download_tablet(const FwManifest& m, void (*progress)(int pct, const char* text), char* err, size_t cap);
void plat_fw_install_tablet();             // UI thread: write the verified image + reboot
int plat_dongle_fota(uint8_t cmd, char* text, size_t cap);
class BridgeClient;
BridgeClient* plat_dongle_bridge();   // the FAB dongle's bridge when connected to it, else nullptr
const char* plat_dongle_fw();              // dongle firmware "0.45" (empty if unknown)
void plat_wifi_info(WifiInfo* w);
// Bluetooth details: tablet's own BT MAC, and the link to the dongle if connected.
bool plat_bt_info(char* ownMac, size_t ocap, char* peer, size_t pcap, int* rssi, int* mtu);
bool plat_link_connect(LinkKind kind, uint16_t kbps, char* detail, size_t cap);
void plat_link_disconnect();
void plat_enqueue(const Job& job);
void plat_post_ui(std::function<void()> fn);
bool plat_save_file(const char* name, const char* text, size_t len, char* pathOut, size_t cap);
bool plat_save_log_sd(char* pathOut, size_t cap);   // dump the diagnostic log to /logs on SD
char* plat_read_file(const char* path);      // malloc'ed, NUL-terminated, or nullptr
bool plat_vin_online(const char* vin, VehicleId& out, char* err, size_t cap);
int plat_wifi_scan(char* out, size_t cap);    // newline-separated SSIDs; returns count, -1 if busy
const char* plat_ota_ip();                     // tablet IP while the WiFi OTA server is up, else ""
const char* plat_wifi_status();                // short human WiFi status line for Settings
int plat_wifi_level();                         // WiFi signal as 0..4 bars, or -1 when not connected
int plat_setup_version();                      // setup-wizard version already completed (0 if never)
void plat_setup_mark_done();                   // record that the wizard finished for this firmware
void plat_settings_changed();                // persist settings (no WiFi side-effects)
void plat_wifi_apply();                       // (re)connect WiFi - call only when SSID/password changes
void plat_wifi_profiles_load();              // load remembered networks into g_app (separate store)
void plat_wifi_profiles_save();              // persist g_app's remembered networks
void plat_inhibit_sleep(bool on);
void plat_fota_start();                       // bring up the firmware-update hotspot
void plat_load_sd_extras();                   // merge SD themes + databases at startup
void plat_sd_status(char* out, size_t cap);   // one-line SD card status for Settings
bool plat_sd_present();                        // a usable SD card is mounted
bool plat_sd_exists(const char* path);
bool plat_write_sd(const char* path, const char* data, size_t len);     // create/overwrite
bool plat_append_sd(const char* path, const char* data, size_t len);    // append (creates)
int  plat_list_sd(const char* dir, const char* exts, char* out, size_t cap);  // '\n'-separated paths
// Wall-clock "2026-12-02 18:20" (NTP once on WiFi); "uptime 00:12:34" until then.
bool plat_time_str(char* out, size_t cap);
// Small persistent flags kept apart from Settings (changing Settings' layout resets it).
bool plat_flag_get(const char* key, bool def);
void plat_flag_set(const char* key, bool on);
// Small string settings (generic adapter address etc.); key <= 15 chars.
bool plat_kv_get(const char* key, char* out, size_t cap);
void plat_kv_set(const char* key, const char* val);

// --- implemented by the UI ----------------------------------------------------
void ui_refresh();                           // state changed: rebuild the current page
void ui_busy_changed();                      // only busy text / progress changed
void ui_toast(const char* text, bool error = false);
void ui_live_update();                       // refresh the live gauge tiles in place (no rebuild)
