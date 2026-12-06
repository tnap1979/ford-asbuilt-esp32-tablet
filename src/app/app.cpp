#include "bridge.h"
#include "reports.h"
#include "app.h"
#include "autofix.h"
#include "fab_platform.h"
#include "fab_log.h"
#include "vin.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

AppState g_app;
AbDb g_db;
// While a write runs, every UDS request/response is also copied here so the saved report
// shows exactly what the module answered (worker thread only).
static std::string* s_traceCapture = nullptr;

static void elm_load() {
  char v[72];
  if (plat_kv_get("elm_ssid", v, sizeof(v))) snprintf(g_app.elm.ssid, sizeof(g_app.elm.ssid), "%s", v);
  if (plat_kv_get("elm_pass", v, sizeof(v))) snprintf(g_app.elm.pass, sizeof(g_app.elm.pass), "%s", v);
  if (plat_kv_get("elm_host", v, sizeof(v)) && v[0]) snprintf(g_app.elm.host, sizeof(g_app.elm.host), "%s", v);
  if (plat_kv_get("elm_port", v, sizeof(v)) && atoi(v) > 0) g_app.elm.port = (uint16_t)atoi(v);
  if (plat_kv_get("elm_ble", v, sizeof(v))) snprintf(g_app.elm.bleAddr, sizeof(g_app.elm.bleAddr), "%s", v);
}
void app_elm_save() {
  char p[8];
  snprintf(p, sizeof(p), "%u", (unsigned)g_app.elm.port);
  plat_kv_set("elm_ssid", g_app.elm.ssid);
  plat_kv_set("elm_pass", g_app.elm.pass);
  plat_kv_set("elm_host", g_app.elm.host);
  plat_kv_set("elm_port", p);
  plat_kv_set("elm_ble", g_app.elm.bleAddr);
}

void app_init() {
  elm_load();
  // Route every UDS transaction into the diagnostic log (no-op until fab_log_init()).
  uds_set_trace([](const char* line) {
    fab_log(LogLvl::Info, "UDS", "%s", line);
    if (s_traceCapture && s_traceCapture->size() < 12000) { *s_traceCapture += "    "; *s_traceCapture += line; *s_traceCapture += "\r\n"; }
  });
  g_app.moduleCount = 0;
  for (int i = 0; i < kModuleDefCount && i < MAX_MODULES; i++) {
    ModuleEntry& m = g_app.modules[g_app.moduleCount++];
    m.addr = kModuleDefs[i].addr;
    m.tag = kModuleDefs[i].tag;
    m.name = kModuleDefs[i].name;
    m.part[0] = 0;
    m.hw[0] = 0;
    m.present = false;
    m.critical = kModuleDefs[i].critical;
  }
  // With an SD card present, read every database (and theme) FROM the card and mark
  // them SD-resident, so all runtime storage stays off internal flash -- that is what
  // lets the display run its smooth, buffered mode without faulting the shared cache.
  // Without a card, fall back to the databases baked into internal flash.
  if (plat_sd_present()) {
    plat_load_sd_extras();  // SD themes + all SD databases (marked source = SD)
  } else {
    char* idx = plat_read_file("/db/index.txt");
    g_app.dbCount = idx ? fabdb_parse_index(idx, g_app.dbIndex, MAX_DBS) : 0;
    free(idx);
  }
}

const ModuleEntry* app_sel_module() {
  return (g_app.selModule >= 0 && g_app.selModule < g_app.moduleCount) ? &g_app.modules[g_app.selModule] : nullptr;
}

const char* app_write_blocker() {
  const ModuleEntry* m = app_sel_module();
  if (g_app.shopMode) return "Shop mode is on - programming is locked (turn it off in Settings).";
  if (!m || !g_app.ab.loaded) return "Read the module first.";
  if (g_app.ab.dirtyCount() == 0) return "No changes to write.";
  if (g_app.linkStatus != LinkStatus::Connected) return "Not connected to the vehicle.";
  if (m->critical && !g_app.set.expert) return "This is a safety or powertrain module. Enable Expert mode in Settings to write to it.";
  return nullptr;
}

void app_set_vehicle_vin(const char* vin, VehSource src) {
  VehicleId id;
  if (!vehicle_from_vin(vin, id)) return;
  snprintf(g_app.vin, sizeof(g_app.vin), "%s", vin);
  g_app.veh = id;
  g_app.vehSource = src;
}

void app_set_vehicle_manual(const char* make, const char* model, uint16_t year, const char* trim) {
  VehicleId id;
  snprintf(id.make, sizeof(id.make), "%s", make);
  snprintf(id.model, sizeof(id.model), "%s", model);
  snprintf(id.trim, sizeof(id.trim), "%s", trim);
  id.year = year;
  const ModelDef* def = vehicle_find(make, model, year);
  id.arch = def ? def->arch : Arch::Unknown;
  // Keep a VIN that was already read/typed if it does not contradict the choice.
  VinInfo vi = vin_decode(g_app.vin);
  if (!(vi.lengthOk && vi.year == year && !strcmp(vi.make, make))) g_app.vin[0] = 0;
  g_app.veh = id;
  g_app.vehSource = g_app.vin[0] ? g_app.vehSource : VehSource::Manual;
}

void app_select_db(int idx) {
  dbg_crumb(10);
  g_db.clear();
  g_app.selDb = -1;
  if (idx < 0 || idx >= g_app.dbCount) { dbg_crumb(15); return; }
  char path[96];
  dbg_crumb(1000u + (uint32_t)idx);   // encode idx so a crash here reveals which entry
  const char* slug = g_app.dbIndex[idx].slug;
  dbg_crumb(2000u + (uint32_t)(slug ? strnlen(slug, 200) : 9999));  // encode slug length (runaway if huge)
  snprintf(path, sizeof(path), "%s/db/%s.fabdb", g_app.dbIndex[idx].source ? "/sd" : "", slug);
  dbg_crumb(11);
  char* blob = plat_read_file(path);
  dbg_crumb(12);
  if (blob && g_db.load(blob)) g_app.selDb = idx;
  else if (!blob) ui_toast("Feature database file missing", true);
  dbg_crumb(13);
}

void app_select_module(int idx) {
  if (idx < 0 || idx >= g_app.moduleCount) return;
  bool changed = idx != g_app.selModule;
  g_app.selModule = idx;
  if (changed) {
    // Reset in place. `g_app.ab = AbModule()` built a ~23.4 KB temporary on the stack
    // (AbModule is 99 blocks), which overflowed the loop task stack and crashed module
    // selection. AbModule is plain data, so zeroing it is an equivalent reset.
    memset(&g_app.ab, 0, sizeof(g_app.ab));
    g_app.ab.addr = g_app.modules[idx].addr;
    g_app.backedUp = false;
    app_select_db(fabdb_pick(g_app.dbIndex, g_app.dbCount, g_app.modules[idx].addr, g_app.veh.year));
  }
}

bool app_import_backup_text(const char* text, char* err, size_t cap) {
  if (!g_app.ab.loaded) { snprintf(err, cap, "Read the module first"); return false; }
  // A Ford .ab (XML) file: convert this module's lines to FORScan form first, so
  // the same checksum-validating, keep-original import path handles both formats.
  const char* p = text;
  while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') p++;
  std::unique_ptr<char[]> converted;
  if (*p == '<' || strstr(text, "AS_BUILT_DATA")) {
    std::unique_ptr<AbModule> x(new AbModule());
    x->addr = g_app.ab.addr;
    if (ab_import_ford_xml(text, *x, g_app.ab.addr) <= 0) {
      snprintf(err, cap, "No %03X lines in this .ab file", g_app.ab.addr);
      return false;
    }
    converted.reset(new char[AB_EXPORT_MAX]);
    ab_export(*x, converted.get(), AB_EXPORT_MAX);
    text = converted.get();
  }
  AbModule* tmp = new AbModule(g_app.ab);
  int r = ab_import(text, *tmp, true);
  if (r > 0) g_app.ab = *tmp;
  delete tmp;
  if (r == -2) snprintf(err, cap, "Backup has a bad checksum");
  else if (r == -3) snprintf(err, cap, "Backup is for a different module");
  else if (r == -4) snprintf(err, cap, "Backup layout does not match this module");
  else if (r <= 0) snprintf(err, cap, "No as-built lines found");
  return r > 0;
}

// Background auto-link to the dongle: no busy overlay and no pop-ups while it searches (it
// retries every few seconds, so the old toasts/overlay made the screen unusable). Only a
// successful link shows anything: the normal progress for the VIN read + module scan.
void app_auto_connect() {
  if (g_app.busy || g_app.autoLinking) return;
  Job job;
  job.kind = JobKind::Connect;
  job.link = LinkKind::BleDongle;
  job.kbps = g_app.set.canKbps;
  job.autoScan = g_app.set.autoScan;
  job.modeOn = true;   // quiet
  g_app.autoLinking = true;
  plat_enqueue(job);
}

void app_request(JobKind kind, LinkKind link) {
  if (g_app.busy) { ui_toast("Busy, please wait"); return; }
  Job job;
  job.kind = kind;
  job.link = link;
  job.kbps = g_app.set.canKbps;
  job.resetAfter = g_app.set.resetAfterWrite;
  job.autoScan = g_app.set.autoScan;
  snprintf(job.vin, sizeof(job.vin), "%s", g_app.vin);
  const ModuleEntry* m = app_sel_module();
  if (m) job.addr = m->addr;
  // Clear DTCs targets the module being viewed (0 = every module, from the summary view).
  if (kind == JobKind::ClearDtcs)
    job.addr = (g_app.dtcSelMod >= 0 && g_app.dtcSelMod < g_app.dtcModCount) ? g_app.dtc[g_app.dtcSelMod].addr : 0;
  bool needLink = kind == JobKind::ReadVin || kind == JobKind::Scan || kind == JobKind::ReadAb ||
                  kind == JobKind::WriteAb || kind == JobKind::ScanDtcs || kind == JobKind::ClearDtcs ||
                  kind == JobKind::ReadOdo || kind == JobKind::WriteOdo;
  if (needLink && g_app.linkStatus != LinkStatus::Connected) { ui_toast("Connect to the vehicle first (Link tab)", true); return; }
  if (g_app.shopMode && (kind == JobKind::ClearDtcs || kind == JobKind::WriteOdo)) {
    ui_toast("Shop mode is on - clearing codes and programming are locked", true);
    return;
  }
  if ((kind == JobKind::ReadAb || kind == JobKind::WriteAb || kind == JobKind::SaveBackup) && !m) { ui_toast("Select a module first", true); return; }
  if (kind == JobKind::WriteAb) {
    const char* why = app_write_blocker();
    if (why) { ui_toast(why, true); return; }
  }
  if (kind == JobKind::WriteAb || kind == JobKind::SaveBackup) {
    if (!g_app.ab.loaded) { ui_toast("Read the module first", true); return; }
    job.ab = std::make_shared<AbModule>(g_app.ab);
    job.needBackup = !g_app.backedUp;
  }
  if (kind == JobKind::Connect) {
    g_app.linkKind = link;
    g_app.linkStatus = LinkStatus::Connecting;
    g_app.linkDetail[0] = 0;
  }
  g_app.busy = true;
  g_app.busyPct = 0;
  snprintf(g_app.busyText, sizeof(g_app.busyText), "Working...");
  plat_inhibit_sleep(true);
  ui_refresh();
  plat_enqueue(job);
}

void app_start_live() {
  if (g_app.liveActive) return;
  if (g_app.linkStatus != LinkStatus::Connected) { ui_toast("Connect to the vehicle first (Link tab)", true); return; }
  g_app.live = LiveData();   // clear stale values
  g_app.liveActive = true;
  Job job;
  job.kind = JobKind::LiveData;
  plat_enqueue(job);         // runs on the worker; does not set the busy overlay
}
void app_stop_live() { g_app.liveActive = false; }

void app_write_odometer(uint32_t km) {
  if (g_app.busy) { ui_toast("Busy, please wait"); return; }
  if (g_app.shopMode) { ui_toast("Shop mode is on - programming is locked", true); return; }
  if (g_app.linkStatus != LinkStatus::Connected) { ui_toast("Connect to the vehicle first (Link tab)", true); return; }
  Job job;
  job.kind = JobKind::WriteOdo;
  job.kbps = g_app.set.canKbps;
  job.resetAfter = g_app.set.resetAfterWrite;
  job.odoKm = km;
  g_app.busy = true;
  g_app.busyPct = 0;
  snprintf(g_app.busyText, sizeof(g_app.busyText), "Working...");
  plat_inhibit_sleep(true);
  ui_refresh();
  plat_enqueue(job);
}

// True if the module at `addr` is a safety/powertrain module per the scan table.
static bool module_addr_critical(uint16_t addr) {
  for (int i = 0; i < kModuleDefCount; i++)
    if (kModuleDefs[i].addr == addr) return kModuleDefs[i].critical;
  return false;
}

void app_apply_ab_preset(uint16_t addr, const char* const* lines, int count, const char* what,
                         std::shared_ptr<std::vector<std::string>> owned) {
  if (g_app.busy) { ui_toast("Busy, please wait"); return; }
  if (g_app.shopMode) { ui_toast("Shop mode is on - programming is locked", true); return; }
  if (g_app.linkStatus != LinkStatus::Connected) { ui_toast("Connect to the vehicle first (Link tab)", true); return; }
  if (count <= 0 || (!lines && !owned)) { ui_toast("Nothing to apply", true); return; }
  if (module_addr_critical(addr) && !g_app.set.expert) {
    ui_toast("This is a safety or powertrain module. Enable Expert mode in Settings to write to it.", true);
    return;
  }
  Job job;
  job.kind = JobKind::ApplyAbPreset;
  job.kbps = g_app.set.canKbps;
  job.addr = addr;
  job.resetAfter = g_app.set.resetAfterWrite;
  job.presetLines = lines;
  job.presetCount = count;
  job.presetOwned = owned;
  job.presetWhat = what ? what : "configuration";
  snprintf(job.vin, sizeof(job.vin), "%s", g_app.vin);
  g_app.busy = true;
  g_app.busyPct = 0;
  snprintf(g_app.busyText, sizeof(g_app.busyText), "Working...");
  plat_inhibit_sleep(true);
  ui_refresh();
  plat_enqueue(job);
}

// Remember the active network so it can be re-selected with one tap later. Dedups by
// SSID (updates the stored password) and keeps the most recent at the top.
void app_wifi_save_current() {
  if (!g_app.set.wifiSsid[0]) return;
  int at = -1;
  for (int i = 0; i < g_app.wifiProfileCount; i++)
    if (strcmp(g_app.wifiProfiles[i].ssid, g_app.set.wifiSsid) == 0) { at = i; break; }
  if (at < 0) {  // new network: make room at the front
    int n = g_app.wifiProfileCount < WIFI_MAX_PROFILES ? g_app.wifiProfileCount + 1 : WIFI_MAX_PROFILES;
    for (int i = n - 1; i > 0; i--) g_app.wifiProfiles[i] = g_app.wifiProfiles[i - 1];
    g_app.wifiProfileCount = n;
    at = 0;
  }
  snprintf(g_app.wifiProfiles[at].ssid, sizeof(g_app.wifiProfiles[at].ssid), "%s", g_app.set.wifiSsid);
  snprintf(g_app.wifiProfiles[at].pass, sizeof(g_app.wifiProfiles[at].pass), "%s", g_app.set.wifiPass);
  plat_wifi_profiles_save();
}

void app_wifi_use_profile(int i) {
  if (i < 0 || i >= g_app.wifiProfileCount) return;
  snprintf(g_app.set.wifiSsid, sizeof(g_app.set.wifiSsid), "%s", g_app.wifiProfiles[i].ssid);
  snprintf(g_app.set.wifiPass, sizeof(g_app.set.wifiPass), "%s", g_app.wifiProfiles[i].pass);
  plat_settings_changed();
  g_app.pendingWifiApply = true;   // reconnect from loop(), never inside the UI event
  ui_toast("Switching network...");
}

void app_wifi_forget_profile(int i) {
  if (i < 0 || i >= g_app.wifiProfileCount) return;
  for (int j = i; j < g_app.wifiProfileCount - 1; j++) g_app.wifiProfiles[j] = g_app.wifiProfiles[j + 1];
  g_app.wifiProfileCount--;
  plat_wifi_profiles_save();
}

void app_apply_ab_bits(uint16_t addr, uint8_t block, uint8_t line, uint8_t startBit, uint8_t nbits,
                       uint32_t val, const char* what) {
  if (g_app.busy) { ui_toast("Busy, please wait"); return; }
  if (g_app.linkStatus != LinkStatus::Connected) { ui_toast("Connect to the vehicle first (Link tab)", true); return; }
  if (module_addr_critical(addr) && !g_app.set.expert) {
    ui_toast("This is a safety or powertrain module. Enable Expert mode in Settings to write to it.", true);
    return;
  }
  Job job;
  job.kind = JobKind::ApplyAbBits;
  job.kbps = g_app.set.canKbps;
  job.addr = addr;
  job.resetAfter = g_app.set.resetAfterWrite;
  job.bitBlock = block;
  job.bitLine = line;
  job.bitStart = startBit;
  job.bitN = nbits;
  job.bitVal = val;
  job.presetWhat = what ? what : "setting";
  snprintf(job.vin, sizeof(job.vin), "%s", g_app.vin);
  g_app.busy = true;
  g_app.busyPct = 0;
  snprintf(g_app.busyText, sizeof(g_app.busyText), "Working...");
  plat_inhibit_sleep(true);
  ui_refresh();
  plat_enqueue(job);
}

void app_pats_read() {
  if (g_app.busy) { ui_toast("Busy, please wait"); return; }
  if (g_app.linkStatus != LinkStatus::Connected) { ui_toast("Connect to the vehicle first (Link tab)", true); return; }
  Job job;
  job.kind = JobKind::PatsRead;
  job.kbps = g_app.set.canKbps;
  job.addr = 0x726;   // body control module holds the PATS config
  g_app.busy = true;
  g_app.busyPct = 0;
  snprintf(g_app.busyText, sizeof(g_app.busyText), "Working...");
  plat_inhibit_sleep(true);
  ui_refresh();
  plat_enqueue(job);
}

void app_set_dongle_mode(bool benchOn) {
  if (g_app.busy) { ui_toast("Busy, please wait"); return; }
  if (g_app.linkStatus != LinkStatus::Connected ||
      (g_app.linkKind != LinkKind::BleDongle && g_app.linkKind != LinkKind::WifiDongle)) {
    ui_toast("Connect to the dongle first (Link tab)", true);
    return;
  }
  Job job;
  job.kind = JobKind::SetDongleMode;
  job.modeOn = benchOn;
  g_app.busy = true;
  g_app.busyPct = 0;
  snprintf(g_app.busyText, sizeof(g_app.busyText), "Switching dongle mode...");
  plat_inhibit_sleep(true);
  ui_refresh();
  plat_enqueue(job);
}

// Quiet status poll: no busy bar, no toast. Only when linked to a dongle and idle, so it
// never delays a user job (the worker runs jobs in order).
void app_poll_dongle_status(bool force) {
  const bool dongle = g_app.linkStatus == LinkStatus::Connected &&
                      (g_app.linkKind == LinkKind::BleDongle || g_app.linkKind == LinkKind::WifiDongle);
  if (!dongle) { g_app.dstatKnown = false; return; }
  if (g_app.busy || g_app.dstatPending) return;
  static uint32_t s_last = 0;
  if (!force && fab_millis() - s_last < 5000U) return;
  s_last = fab_millis();
  Job job;
  job.kind = JobKind::DongleStatus;
  g_app.dstatPending = true;
  plat_enqueue(job);
}

static bool fw_start(JobKind k, const char* text) {
  if (g_app.busy) { ui_toast("Busy, please wait"); return false; }
  Job job;
  job.kind = k;
  g_app.busy = true;
  g_app.busyPct = 0;
  snprintf(g_app.busyText, sizeof(g_app.busyText), "%s", text);
  plat_inhibit_sleep(true);
  ui_refresh();
  plat_enqueue(job);
  return true;
}
// ---- Reports ----
static bool report_start(JobKind k, const char* text) {
  if (g_app.busy) { ui_toast("Busy, please wait"); return false; }
  if (g_app.linkStatus != LinkStatus::Connected) { ui_toast("Connect to the vehicle first (Link tab)", true); return false; }
  if (!plat_sd_present()) { ui_toast("Insert an SD card - reports are saved there", true); return false; }
  Job job;
  job.kind = k;
  snprintf(job.vin, sizeof(job.vin), "%s", g_app.vin);
  job.year = g_app.veh.year;
  job.dbRows = g_app.dbIndex;
  job.dbCount = g_app.dbCount;
  snprintf(job.vehicle, sizeof(job.vehicle), "%d %s %s %s", g_app.veh.year, g_app.veh.make, g_app.veh.model, g_app.veh.trim);
  if (g_app.dstatKnown && g_app.dstatSupplyValid) snprintf(job.battery, sizeof(job.battery), "%.2f V at the OBD port", g_app.dstatSupplyV);
  else if (g_app.dstatKnown && g_app.dstatBattValid) snprintf(job.battery, sizeof(job.battery), "%.2f V (reported by the PCM)", g_app.dstatBattV);
  else snprintf(job.battery, sizeof(job.battery), "not measured");
  g_app.busy = true;
  g_app.busyPct = 0;
  snprintf(g_app.busyText, sizeof(g_app.busyText), "%s", text);
  plat_inhibit_sleep(true);
  ui_refresh();
  plat_enqueue(job);
  return true;
}
void app_factory_diff() { report_start(JobKind::FactoryDiff, "Comparing every module with the factory as-built..."); }
void app_health_report() { report_start(JobKind::HealthReport, "Building the vehicle health report..."); }

void app_battery_test(uint8_t kind) {
  if (g_app.linkStatus != LinkStatus::Connected ||
      (g_app.linkKind != LinkKind::BleDongle && g_app.linkKind != LinkKind::WifiDongle)) {
    ui_toast("Connect to the dongle first (Link tab)", true);
    return;
  }
  if (g_app.busy) { ui_toast("Busy, please wait"); return; }
  Job job;
  job.kind = JobKind::BattTest;
  job.battCmd = kind;
  if (kind == 1 || kind == 2) {
    g_app.busy = true;
    g_app.busyPct = 0;
    snprintf(g_app.busyText, sizeof(g_app.busyText), "%s", kind == 1 ? "Crank test: START THE ENGINE NOW (30 s)" : "Charging test: measuring for 10 s...");
    plat_inhibit_sleep(true);
    ui_refresh();
  }
  plat_enqueue(job);
}

void app_live_record(bool on) {
  if (on && !plat_sd_present()) { ui_toast("Insert an SD card to record", true); return; }
  g_app.liveRec = on;
  if (on) {
    char when[32];
    plat_time_str(when, sizeof(when));
    for (char* c = when; *c; c++) if (*c == ' ' || *c == ':') *c = '_';
    snprintf(g_app.liveRecPath, sizeof(g_app.liveRecPath), "/logs/live_%s.csv", when);
    const char* hdr = "time_ms,rpm,speed_kph,boost_psi,timing_deg,coolant_c,intake_c,throttle_pct,volts\r\n";
    plat_write_sd(g_app.liveRecPath, hdr, strlen(hdr));
    ui_toast("Recording live data to SD");
  } else {
    ui_toast("Recording saved");
  }
}

void app_perf_start() {
  if (g_app.linkStatus != LinkStatus::Connected) { ui_toast("Connect to the vehicle first (Link tab)", true); return; }
  if (g_app.perfActive) return;
  app_stop_live();
  g_app.perf = PerfRun();
  g_app.perf.state = 1;
  g_app.perfActive = true;
  Job job;
  job.kind = JobKind::PerfTimer;
  plat_enqueue(job);
}
void app_perf_stop() { g_app.perfActive = false; }

void app_tpms_probe() {
  if (g_app.busy) { ui_toast("Busy, please wait"); return; }
  if (g_app.linkStatus != LinkStatus::Connected) { ui_toast("Connect to the vehicle first (Link tab)", true); return; }
  fw_start(JobKind::TpmsProbe, "Reading tire pressures from the body module...");
}

// ------------------------------------------------------------------ car controls
static std::string ctrl_path(const char* vin) { return std::string("/config/controls_") + (vin[0] ? vin : "NOVIN") + ".txt"; }

void app_ctrl_load() {
  if (!strcmp(g_app.ctrlVin, g_app.vin) && g_app.ctrlVin[0]) return;
  std::string p = "/sd" + ctrl_path(g_app.vin);
  char* t = plat_read_file(p.c_str());
  ctrl_parse(t, g_app.ctrl, FAB_CTRL_MAX);
  free(t);
  snprintf(g_app.ctrlVin, sizeof(g_app.ctrlVin), "%s", g_app.vin);
}
static void ctrl_save() {
  std::string t = ctrl_serialize(g_app.ctrl, FAB_CTRL_MAX);
  plat_write_sd(ctrl_path(g_app.vin).c_str(), t.data(), t.size());
}
static bool ctrl_link_ok(bool learning) {
  if (g_app.busy) { ui_toast("Busy, please wait"); return false; }
  if (g_app.linkStatus != LinkStatus::Connected) { ui_toast("Connect to the car first", true); return false; }
  if (g_app.linkKind == LinkKind::Demo) return true;
  if (!link_is_our_dongle(g_app.linkKind)) {
    ui_toast(learning ? "Learning buttons needs the FAB dongle (generic adapters can't listen to the bus)"
                      : "Button emulation needs the FAB dongle", true);
    return false;
  }
  return true;
}
void app_ctrl_learn(int slot) {
  if (slot < 0 || slot >= kCtrlSlotCount || !ctrl_link_ok(true)) return;
  app_ctrl_load();
  Job job;
  job.kind = JobKind::CtrlLearn;
  job.ctrlSlot = slot;
  g_app.busy = true;
  g_app.busyPct = 0;
  snprintf(g_app.busyText, sizeof(g_app.busyText), "Learning %s...", kCtrlSlots[slot].label);
  plat_inhibit_sleep(true);
  ui_busy_changed();
  plat_enqueue(job);
}
void app_ctrl_press(int slot) {
  if (slot < 0 || slot >= kCtrlSlotCount) return;
  app_ctrl_load();
  if (!g_app.ctrl[slot].learned) { ui_toast("Not learned yet - long-press / Learn it first", true); return; }
  if (!g_app.ctrlEnabled) { ui_toast("Turn on button emulation first", true); return; }
  if (g_app.busy) return;   // presses are quick; just skip while another job runs
  if (g_app.linkStatus != LinkStatus::Connected) { ui_toast("Connect to the car first", true); return; }
  Job job;
  job.kind = JobKind::CtrlPress;
  job.ctrlSlot = slot;
  job.ctrlBtn = g_app.ctrl[slot];
  plat_enqueue(job);
}
void app_ctrl_enable(bool on) {
  if (on && !ctrl_link_ok(false)) return;
  if (!on && g_app.linkStatus != LinkStatus::Connected) { g_app.ctrlEnabled = false; ui_refresh(); return; }
  Job job;
  job.kind = JobKind::CtrlMode;
  job.ctrlOn = on;
  plat_enqueue(job);
}
void app_ctrl_forget(int slot) {
  if (slot < 0 || slot >= kCtrlSlotCount) return;
  app_ctrl_load();
  g_app.ctrl[slot] = CtrlButton();
  ctrl_save();
  ui_refresh();
}

// Manual bus capture: start recording, do the fob / button sequence (the car can be
// off and locked - the dongle stays powered from the OBD port), then stop to save.
void app_ctrl_capture_toggle() {
  if (g_app.busy) { ui_toast("Busy, please wait"); return; }
  if (!g_app.capturing) {
    if (g_app.linkStatus != LinkStatus::Connected) { ui_toast("Connect to the car first", true); return; }
    if (g_app.linkKind != LinkKind::Demo && !link_is_our_dongle(g_app.linkKind)) {
      ui_toast("Capture needs the FAB dongle (generic adapters can't log the whole bus)", true);
      return;
    }
  }
  Job job;
  job.kind = JobKind::CtrlCapture;
  job.ctrlOn = !g_app.capturing;   // true = start, false = stop & save
  job.ctrlSlot = 60000;            // safety cap; the user normally stops sooner
  g_app.busy = true;
  g_app.busyPct = 0;
  snprintf(g_app.busyText, sizeof(g_app.busyText), job.ctrlOn ? "Starting capture..." : "Saving capture...");
  plat_inhibit_sleep(true);
  ui_busy_changed();
  plat_enqueue(job);
}

void app_autofix(int idx, bool apply) {
  if (idx < 0 || idx >= kFixRecipeCount) return;
  if (g_app.busy) { ui_toast("Busy, please wait"); return; }
  if (g_app.linkStatus != LinkStatus::Connected) { ui_toast("Connect to the vehicle first (Link tab)", true); return; }
  // NOTE: not app_write_blocker() - that one is for the As-Built editor's own pending edits
  // ("Read the module first" / "No changes to write") and wrongly blocked this tool in 1043.
  if (apply && g_app.shopMode) { ui_toast("Shop mode is on - programming is locked (Settings)", true); return; }
  Job job;
  job.kind = JobKind::AutoFix;
  job.kbps = g_app.set.canKbps;
  job.fixRecipe = idx;
  job.fixApply = apply;
  job.present = std::make_shared<std::vector<uint16_t>>();
  for (int i = 0; i < g_app.moduleCount; i++)
    if (g_app.modules[i].present) job.present->push_back(g_app.modules[i].addr);
  snprintf(job.vin, sizeof(job.vin), "%s", g_app.vin);
  g_app.busy = true;
  g_app.busyPct = 0;
  snprintf(g_app.busyText, sizeof(g_app.busyText), "%s", apply ? "Fixing..." : "Checking...");
  plat_inhibit_sleep(true);
  ui_refresh();
  plat_enqueue(job);
}

static bool fr_start(JobKind k, const char* text) {
  if (g_app.busy) { ui_toast("Busy, please wait"); return false; }
  if (g_app.linkStatus != LinkStatus::Connected) { ui_toast("Connect to the vehicle first (Link tab)", true); return false; }
  Job job;
  job.kind = k;
  job.kbps = g_app.set.canKbps;
  job.expert = g_app.set.expert;
  snprintf(job.vin, sizeof(job.vin), "%s", g_app.vin);
  if (k == JobKind::FactoryRestore) {
    job.restoreAddrs = std::make_shared<std::vector<uint16_t>>();
    if (g_app.frPlan)
      for (auto& m : *g_app.frPlan) if (m.include) job.restoreAddrs->push_back(m.addr);
  }
  g_app.busy = true;
  g_app.busyPct = 0;
  snprintf(g_app.busyText, sizeof(g_app.busyText), "%s", text);
  plat_inhibit_sleep(true);
  ui_refresh();
  plat_enqueue(job);
  return true;
}
void app_factory_plan() { fr_start(JobKind::FactoryPlan, "Checking VIN and factory file..."); }
void app_factory_restore() {
  if (g_app.shopMode) { ui_toast("Shop mode is on - programming is locked (Settings)", true); return; }
  if (!g_app.frPlan || !g_app.frVinOk) { ui_toast("Run the check first", true); return; }
  int n = 0;
  for (auto& m : *g_app.frPlan) n += m.include;
  if (!n) { ui_toast("Nothing selected to restore", true); return; }
  fr_start(JobKind::FactoryRestore, "Restoring factory as-built...");
}

void app_swap_read(bool oldModule) {
  if (g_app.busy) { ui_toast("Busy, please wait"); return; }
  if (g_app.linkStatus != LinkStatus::Connected) { ui_toast("Connect to the vehicle first (Link tab)", true); return; }
  if (!g_app.swapAddr) { ui_toast("Pick the module first", true); return; }
  Job job;
  job.kind = JobKind::SwapRead;
  job.addr = g_app.swapAddr;
  job.swapOld = oldModule;
  snprintf(job.vin, sizeof(job.vin), "%s", g_app.vin);
  g_app.busy = true;
  g_app.busyPct = 0;
  snprintf(g_app.busyText, sizeof(g_app.busyText), "%s", oldModule ? "Backing up the old module..." : "Reading the new module...");
  plat_inhibit_sleep(true);
  ui_refresh();
  plat_enqueue(job);
}

void app_swap_restore() {
  if (g_app.shopMode) { ui_toast("Shop mode is on - writes are locked", true); return; }
  if (g_app.busy) { ui_toast("Busy, please wait"); return; }
  if (!g_app.swapOld || !g_app.swapNew) { ui_toast("Back up the old module and read the new one first", true); return; }
  if (module_addr_critical(g_app.swapAddr) && !g_app.set.expert) {
    ui_toast("Safety/powertrain module - turn on Expert mode in Settings to write it", true);
    return;
  }
  auto m = std::make_shared<AbModule>(*g_app.swapNew);   // orig = new module as read
  int blocks = 0;
  for (int i = 0; i < g_app.swapOld->count; i++) {
    const AbBlock& ob = g_app.swapOld->blocks[i];
    AbBlock* nb = m->find(ob.block);
    if (!nb || nb->len != ob.len) continue;               // only identical layouts are copied
    if (memcmp(nb->data, ob.data, ob.len)) { memcpy(nb->data, ob.data, ob.len); blocks++; }
  }
  if (!blocks) { ui_toast("The new module already has the old configuration"); return; }
  Job job;
  job.kind = JobKind::WriteAb;
  job.addr = g_app.swapAddr;
  job.ab = m;
  job.needBackup = true;
  job.resetAfter = g_app.set.resetAfterWrite;
  g_app.busy = true;
  g_app.busyPct = 0;
  snprintf(g_app.busyText, sizeof(g_app.busyText), "Restoring %d block%s onto the new module...", blocks, blocks == 1 ? "" : "s");
  plat_inhibit_sleep(true);
  ui_refresh();
  plat_enqueue(job);
}

void app_set_shop_mode(bool on) {
  g_app.shopMode = on;
  plat_flag_set("shop", on);
  ui_toast(on ? "Shop mode ON - writes and resets are locked" : "Shop mode OFF");
}

void app_revert_to_factory(uint16_t addr, int lineIndex) {
  if (g_app.shopMode) { ui_toast("Shop mode is on - writes are locked", true); return; }
  if (g_app.busy) { ui_toast("Busy, please wait"); return; }
  auto d = g_app.diff;
  if (!d) return;
  const DiffModule* mod = nullptr;
  for (auto& m : d->modules) if (m.addr == addr && m.readOk) mod = &m;
  if (!mod) { ui_toast("Run the comparison again first", true); return; }
  if (module_addr_critical(addr) && !g_app.set.expert) {
    ui_toast("Safety/powertrain module - turn on Expert mode in Settings to write it", true);
    return;
  }
  auto m = std::make_shared<AbModule>(*mod->live);   // orig = as read, data = with reverts
  int changed = 0;
  for (int i = 0; i < (int)d->lines.size(); i++) {
    const DiffLine& l = d->lines[i];
    if (l.addr != addr || (lineIndex >= 0 && i != lineIndex)) continue;
    AbBlock* b = m->find(l.block);
    if (!b) continue;
    memcpy(b->data + (l.line - 1) * AB_LINE_BYTES, l.fact, l.len);
    changed++;
  }
  if (!changed) return;
  Job job;
  job.kind = JobKind::WriteAb;
  job.addr = addr;
  job.ab = m;
  snprintf(job.vin, sizeof(job.vin), "%s", g_app.vin);   // backups were named NOVIN_... without this
  job.needBackup = true;              // the as-read original is always saved first
  job.resetAfter = g_app.set.resetAfterWrite;
  g_app.busy = true;
  g_app.busyPct = 0;
  snprintf(g_app.busyText, sizeof(g_app.busyText), "Restoring %d line%s to factory...", changed, changed == 1 ? "" : "s");
  plat_inhibit_sleep(true);
  ui_refresh();
  plat_enqueue(job);
}

// Called every second from the status timer. While the tablet is idle on WiFi and NOT
// connected to a car, checks GitHub every 20 min and installs a newer tablet build by
// itself (setting flag "autoupd", default on).
void app_auto_update_tick() {
  static uint32_t next = 90000;   // first check ~90 s after boot
  const uint32_t now = fab_millis();
  if ((int32_t)(now - next) < 0) return;
  next = now + 20u * 60u * 1000u;
  if (!plat_flag_get("autoupd", true)) return;
  WifiInfo w;
  plat_wifi_info(&w);
  if (g_app.busy || g_app.linkStatus == LinkStatus::Connected || g_app.liveActive || !w.connected) {
    next = now + 60000;            // try again in a minute
    return;
  }
  Job job;
  job.kind = JobKind::FwCheck;
  job.modeOn = true;               // silent
  plat_enqueue(job);
}

void app_fw_check() { fw_start(JobKind::FwCheck, "Checking GitHub for firmware updates..."); }
void app_fw_update_tablet() {
  fw_start(JobKind::FwUpdateTablet, "Downloading " DEV_NAME " firmware...");
}
void app_fw_update_dongle() {
  if (g_app.linkStatus != LinkStatus::Connected ||
      (g_app.linkKind != LinkKind::BleDongle && g_app.linkKind != LinkKind::WifiDongle)) {
    ui_toast("Connect to the dongle first (Link tab)", true);
    return;
  }
  fw_start(JobKind::FwUpdateDongle, "Asking the dongle to update itself...");
}

void app_network_probe() {
  if (g_app.busy) { ui_toast("Busy, please wait"); return; }
  if (g_app.linkStatus != LinkStatus::Connected) { ui_toast("Connect to the vehicle first (Link tab)", true); return; }
  Job job;
  job.kind = JobKind::NetworkProbe;
  job.kbps = g_app.set.canKbps;
  g_app.busy = true;
  g_app.busyPct = 0;
  snprintf(g_app.busyText, sizeof(g_app.busyText), "Running network probe...");
  plat_inhibit_sleep(true);
  ui_refresh();
  plat_enqueue(job);
}

// ---------------------------------------------------------------------------------
// Worker side. Nothing below touches g_app directly: results are posted to the UI.
// ---------------------------------------------------------------------------------
static void post_progress(int pct, const char* text, void*) {
  std::string t = text;
  plat_post_ui([pct, t]() {
    g_app.busyPct = pct;
    snprintf(g_app.busyText, sizeof(g_app.busyText), "%s", t.c_str());
    ui_busy_changed();
  });
}

static void finish(std::function<void()> fn) {
  plat_post_ui([fn]() {
    g_app.busy = false;
    plat_inhibit_sleep(false);
    if (fn) fn();
    ui_refresh();
  });
}

static void fail(const char* what, int err) {
  char msg[96];
  snprintf(msg, sizeof(msg), "%s: %s", what, fab_err_text(err));
  LOGE("JOB", "%s (err=%d)", msg, err);
  std::string m = msg;
  finish([m]() { ui_toast(m.c_str(), true); });
}

// Saves the module's *original* data (what was read) as a FORScan-compatible file.
static bool save_backup(const Job& job, bool original, char* pathOut, size_t cap) {
  std::unique_ptr<AbModule> copy(new AbModule(*job.ab));
  if (original) copy->revert();
  // Heap (PSRAM on the tablet), sized for the worst case: a fixed 6 KB buffer silently
  // truncated large backups (e.g. a PCM with 128-byte blocks) into an incomplete file.
  std::unique_ptr<char[]> text(new char[AB_EXPORT_MAX]);
  size_t n = ab_export(*copy, text.get(), AB_EXPORT_MAX);
  char name[64];
  snprintf(name, sizeof(name), "%s_%03X_%s", job.vin[0] ? job.vin : "NOVIN", job.addr, original ? "orig" : "edit");
  return plat_save_file(name, text.get(), n, pathOut, cap);
}

// Module scan shared by the Scan job and by auto-scan-on-connect.
struct ScanFound { uint16_t addr; char part[26]; char hw[26]; };
static int run_module_scan(IUdsTransport& t, std::vector<ScanFound>& out, int pctBase, int pctSpan) {
  for (int i = 0; i < kModuleDefCount; i++) {
    const ModuleDef& d = kModuleDefs[i];
    char msg[48];
    snprintf(msg, sizeof(msg), "Looking for %s (%03X)", d.tag, d.addr);
    post_progress(pctBase + i * pctSpan / kModuleDefCount, msg, nullptr);
    UdsReply r = uds_tester_present(t, d.addr, 150);
    if (r.len == FAB_ERR_LINK || r.len == FAB_ERR_BUS) return r.len;  // hard bus error: stop
    if (!r.ok() && r.len != FAB_ERR_NRC) continue;                    // not fitted / not on this bus
    ScanFound f;
    f.addr = d.addr;
    f.part[0] = 0;
    f.hw[0] = 0;
    uds_read_ascii(t, d.addr, 0xF188, f.part, sizeof(f.part));   // software (strategy)
    if (!uds_read_ascii(t, d.addr, 0xF113, f.hw, sizeof(f.hw)))   // hardware
      uds_read_ascii(t, d.addr, 0xF111, f.hw, sizeof(f.hw));
    if (!f.part[0] && f.hw[0]) { snprintf(f.part, sizeof(f.part), "%s", f.hw); f.hw[0] = 0; }
    out.push_back(f);
  }
  return 0;
}
static void apply_scan_results(const std::vector<ScanFound>& found) {
  for (int i = 0; i < g_app.moduleCount; i++) {
    ModuleEntry& m = g_app.modules[i];
    m.present = false;
    m.part[0] = 0;
    m.hw[0] = 0;
    for (auto& f : found)
      if (f.addr == m.addr) {
        m.present = true;
        snprintf(m.part, sizeof(m.part), "%s", f.part);
        snprintf(m.hw, sizeof(m.hw), "%s", f.hw);
      }
  }
  g_app.scanned = true;
}

void app_run_job(const Job& job) {
  IUdsTransport* t = plat_transport();
  LOGI("JOB", "run kind=%d addr=%03X link=%d", (int)job.kind, job.addr, (int)job.link);
  switch (job.kind) {
    case JobKind::Connect: {
      char detail[96] = "";
      const bool quiet = job.modeOn;
      if (!quiet) post_progress(10, "Connecting...", nullptr);
      bool ok = plat_link_connect(job.link, job.kbps, detail, sizeof(detail));
      std::string d = detail;
      LinkKind kind = job.link;
      fab_log(ok ? LogLvl::Info : LogLvl::Err, "LINK", "connect kind=%d -> %s (%s)",
              (int)kind, ok ? "ok" : "FAIL", d.c_str());
      if (!ok) {
        finish([d, kind, quiet]() {
          g_app.autoLinking = false;
          g_app.linkKind = kind;
          g_app.linkStatus = quiet ? LinkStatus::Disconnected : LinkStatus::Error;
          snprintf(g_app.linkDetail, sizeof(g_app.linkDetail), "%s", d.c_str());
          if (!quiet) ui_toast("Connection failed", true);
        });
        break;
      }
      if (quiet) plat_post_ui([]() { g_app.autoLinking = false; g_app.busy = true; ui_busy_changed(); });
      // Query the dongle's bench-sim broadcast mode so Settings reflects it (dongle links only).
      bool benchKnown = false, benchOn = false;
      if (kind == LinkKind::BleDongle || kind == LinkKind::WifiDongle)
        benchKnown = plat_dongle_bench_mode(false, false, &benchOn);
      // Connected. Auto-provision like FORScan: read the VIN, then scan every module, so the
      // Modules and As-Built tabs are ready to use without a separate manual scan.
      // `t` was captured before this job linked (it is null on a first connect, or the
      // torn-down transport on a reconnect), so fetch the live transport now. Without this
      // auto-scan silently never ran: no VIN, "No vehicle", and NOVIN backup names.
      t = plat_transport();
      bool autoScan = job.autoScan && t;
      LOGI("LINK", "auto-provision %s", autoScan ? "on (VIN + module scan)" : "off");
      char vinbuf[18] = "";
      bool haveVin = false;
      auto found = std::make_shared<std::vector<ScanFound>>();
      if (autoScan) {
        post_progress(18, "Reading VIN...", nullptr);
        if (uds_read_vin(*t, vinbuf)) haveVin = true;
        run_module_scan(*t, *found, 25, 72);  // bus errors leave the list short; link stays up
      }
      std::string v = vinbuf;
      finish([d, kind, autoScan, haveVin, v, found, benchKnown, benchOn]() {
        g_app.linkKind = kind;
        g_app.linkStatus = LinkStatus::Connected;
        g_app.ctrlEnabled = false;   // the dongle resets button emulation on every new session
        snprintf(g_app.linkDetail, sizeof(g_app.linkDetail), "%s", d.c_str());
        if (!link_is_generic(kind)) g_app.set.lastLink = kind;
        g_app.dongleBenchKnown = benchKnown;
        g_app.dongleBench = benchOn;
        if (autoScan) {
          if (haveVin) app_set_vehicle_vin(v.c_str(), VehSource::VinRead);
          apply_scan_results(*found);
          char msg[64];
          snprintf(msg, sizeof(msg), "Connected - %d module%s found", (int)found->size(),
                   found->size() == 1 ? "" : "s");
          ui_toast(msg, found->empty());
        } else {
          ui_toast("Link ready");
        }
      });
      break;
    }
    case JobKind::Disconnect:
      LOGI("LINK", "disconnect");
      plat_link_disconnect();
      finish([]() {
        g_app.linkStatus = LinkStatus::Disconnected;
        g_app.linkKind = LinkKind::None;
        g_app.linkDetail[0] = 0;
      });
      break;
    case JobKind::ReadVin: {
      if (!t) return fail("Read VIN", FAB_ERR_LINK);
      post_progress(30, "Reading VIN...", nullptr);
      char vin[18];
      if (!uds_read_vin(*t, vin)) return fail("Read VIN", FAB_ERR_TIMEOUT);
      std::string v = vin;
      finish([v]() {
        app_set_vehicle_vin(v.c_str(), VehSource::VinRead);
        ui_toast("VIN read from vehicle");
      });
      break;
    }
    case JobKind::Scan: {
      if (!t) return fail("Scan", FAB_ERR_LINK);
      auto found = std::make_shared<std::vector<ScanFound>>();
      int err = run_module_scan(*t, *found, 0, 100);
      if (err) return fail("Scan", err);
      finish([found]() {
        apply_scan_results(*found);
        char msg[48];
        snprintf(msg, sizeof(msg), "%d modules answered", (int)found->size());
        ui_toast(msg, found->empty());
      });
      break;
    }
    case JobKind::ScanDtcs: {
      if (!t) return fail("Scan DTCs", FAB_ERR_LINK);
      auto results = std::make_shared<std::vector<ModuleDtcs>>();
      int total = 0;
      for (int i = 0; i < kModuleDefCount; i++) {
        const ModuleDef& d = kModuleDefs[i];
        char msg[48];
        snprintf(msg, sizeof(msg), "Reading codes: %s (%03X)", d.tag, d.addr);
        post_progress(i * 100 / kModuleDefCount, msg, nullptr);
        UdsReply pr = uds_tester_present(*t, d.addr, 150);
        if (pr.len == FAB_ERR_LINK || pr.len == FAB_ERR_BUS) return fail("Scan DTCs", pr.len);
        if (!pr.ok() && pr.len != FAB_ERR_NRC) continue;  // module not present / not on this bus
        ModuleDtcs md;
        md.addr = d.addr; md.tag = d.tag; md.name = d.name;
        DtcCode codes[MAX_DTC_PER_MOD];
        int n = uds_read_dtcs(*t, d.addr, 0xFF, codes, MAX_DTC_PER_MOD);  // 0xFF: any status bit
        if (n < 0) { md.supported = false; md.count = 0; }  // present but 0x19 errored; still list it
        else {
          md.supported = true;
          md.count = (uint8_t)n;
          for (int k = 0; k < n; k++) {
            md.codes[k] = codes[k];
            char cs[16];
            dtc_format(codes[k], cs, sizeof(cs));
            LOGI("DTC", "%03X %s %s status=%02X  %s", d.addr, d.tag, cs, codes[k].status, dtc_describe(codes[k]));
            report_history_append(job.vin, d.addr, d.tag, cs, codes[k].status, dtc_describe(codes[k]));
          }
          total += n;
        }
        results->push_back(md);
      }
      finish([results, total]() {
        g_app.dtcModCount = 0;
        g_app.dtcTotal = total;
        for (auto& md : *results)
          if (g_app.dtcModCount < MAX_MODULES) g_app.dtc[g_app.dtcModCount++] = md;
        g_app.dtcScanned = true;
        g_app.dtcSelMod = -1;
        char msg[64];
        snprintf(msg, sizeof(msg), "%d code%s across %d module%s", total, total == 1 ? "" : "s",
                 g_app.dtcModCount, g_app.dtcModCount == 1 ? "" : "s");
        ui_toast(msg, false);
      });
      break;
    }
    case JobKind::ClearDtcs: {
      if (!t) return fail("Clear DTCs", FAB_ERR_LINK);
      uint16_t only = job.addr;  // 0 = every present module
      int cleared = 0, failed = 0;
      for (int i = 0; i < kModuleDefCount; i++) {
        const ModuleDef& d = kModuleDefs[i];
        if (only && d.addr != only) continue;
        if (!only) {
          UdsReply pr = uds_tester_present(*t, d.addr, 150);
          if (pr.len == FAB_ERR_LINK || pr.len == FAB_ERR_BUS) return fail("Clear DTCs", pr.len);
          if (!pr.ok() && pr.len != FAB_ERR_NRC) continue;
        }
        char msg[48];
        snprintf(msg, sizeof(msg), "Clearing %s (%03X)", d.tag, d.addr);
        post_progress(50, msg, nullptr);
        UdsReply r = uds_clear_dtcs(*t, d.addr);
        if (r.ok()) cleared++; else failed++;
        if (only) break;
      }
      finish([cleared, failed]() {
        for (int i = 0; i < g_app.dtcModCount; i++) g_app.dtc[i].count = 0;
        g_app.dtcTotal = 0;
        g_app.dtcSelMod = -1;
        char msg[72];
        if (failed == 0) snprintf(msg, sizeof(msg), "Cleared codes on %d module%s - re-scan to confirm", cleared, cleared == 1 ? "" : "s");
        else snprintf(msg, sizeof(msg), "Cleared %d, %d module(s) refused", cleared, failed);
        ui_toast(msg, failed > 0 && cleared == 0);
      });
      break;
    }
    case JobKind::ReadOdo: {
      if (!t) return fail("Read odometer", FAB_ERR_LINK);
      post_progress(40, "Reading odometer...", nullptr);
      uint16_t did = 0;
      uint8_t scale = 0;
      long km = uds_read_odometer_km(*t, &did, 1000, &scale);
      if (km < 0) return fail("Read odometer", km == FAB_ERR_NRC ? FAB_ERR_NRC : (int)km);
      LOGI("JOB", "odometer %ld km did=%04X scale=%u", km, did, scale);
      finish([km, did, scale]() {
        g_app.odoKm = km;
        g_app.odoDid = did;
        g_app.odoScale = scale;
        char msg[72];
        snprintf(msg, sizeof(msg), "Odometer: %ld km (%ld mi)%s", km, (long)(km * 0.621371f + 0.5f),
                 did == FAB_DID_TOTAL_DISTANCE ? " via PCM/BCM" : "");
        ui_toast(msg);
      });
      break;
    }
    case JobKind::WriteOdo: {
      if (!t) return fail("Write odometer", FAB_ERR_LINK);
      uint16_t did = g_app.odoDid;
      uint8_t scale = g_app.odoScale;
      if (!did || !scale) {  // not read yet: detect the cluster's DID and unit
        long km = uds_read_odometer_km(*t, &did, 1000, &scale);
        if (km < 0 || !did) return fail("Write odometer", FAB_ERR_NRC);
      }
      // Programming only ever targets the cluster's own odometer DIDs. A value read via the
      // PCM/BCM fallback (DD01) means the cluster is not reachable on this bus - refuse.
      if (did != 0x404C && did != 0x1E00) {
        LOGW("JOB", "odometer program refused: cluster not reachable (did=%04X)", did);
        finish([]() {
          ui_toast("Programming needs the instrument cluster, which isn't reachable on this "
                   "bus (only the PCM/BCM answered).", true);
        });
        break;
      }
      if (scale != 1 && scale != 10) {
        LOGW("JOB", "odometer program refused: unit not confirmed against PCM");
        finish([]() {
          ui_toast("Can't confirm the cluster's odometer units against the PCM, so programming "
                   "is blocked to avoid a wrong mileage.", true);
        });
        break;
      }
      post_progress(40, "Programming odometer...", nullptr);
      UdsReply r = uds_write_odometer_km(*t, job.odoKm, did, 3000, scale);
      if (!r.ok()) {
        int code = r.len;
        uint8_t nrc = r.nrc;
        finish([code, nrc]() {
          const char* why = (code == FAB_ERR_NRC && nrc == 0x31) ? "Cluster allows increase only (value is not above the stored mileage)"
                            : (code == FAB_ERR_NRC && nrc == 0x33) ? "Security access denied"
                            : (code == FAB_ERR_NRC && nrc == 0x22) ? "Conditions not correct (ignition on, engine off, and try again)"
                                                                   : "Odometer write was rejected";
          ui_toast(why, true);
        });
        return;
      }
      if (job.resetAfter) { post_progress(80, "Resetting cluster...", nullptr); uds_ecu_reset(*t, 0x720); }
      uint32_t wrote = job.odoKm;
      finish([wrote]() {
        g_app.odoKm = (long)wrote;
        char msg[64];
        snprintf(msg, sizeof(msg), "Programmed to %lu km (%lu mi)", (unsigned long)wrote, (unsigned long)(wrote * 0.621371f + 0.5f));
        ui_toast(msg);
      });
      break;
    }
    case JobKind::LiveData: {
      if (!t) { g_app.liveActive = false; return; }
      while (g_app.liveActive) {
        ::LiveData d;
        uint8_t b[8];
        int n;
        n = obd_read_pid(*t, 0x0C, b, sizeof(b)); if (n >= 2) d.rpm = (b[0] * 256 + b[1]) / 4;
        if (!g_app.liveActive) break;
        n = obd_read_pid(*t, 0x0D, b, sizeof(b)); if (n >= 1) d.speedKph = b[0];
        n = obd_read_pid(*t, 0x05, b, sizeof(b)); if (n >= 1) d.coolantC = (int)b[0] - 40;
        n = obd_read_pid(*t, 0x0F, b, sizeof(b)); if (n >= 1) d.intakeC = (int)b[0] - 40;
        n = obd_read_pid(*t, 0x0B, b, sizeof(b)); if (n >= 1) d.mapKpa = b[0];
        n = obd_read_pid(*t, 0x11, b, sizeof(b)); if (n >= 1) d.throttlePct = (int)b[0] * 100 / 255;
        n = obd_read_pid(*t, 0x0E, b, sizeof(b)); if (n >= 1) d.timingDeg = b[0] / 2.0f - 64.0f;
        n = obd_read_pid(*t, 0x42, b, sizeof(b)); if (n >= 2) d.ecuVolts = (b[0] * 256 + b[1]) / 1000.0f;
        static int s_baro = -1, s_baroAge = 0;
        if (s_baro < 0 || ++s_baroAge > 25) {   // barometric pressure changes slowly: every ~5 s
          s_baroAge = 0;
          n = obd_read_pid(*t, 0x33, b, sizeof(b)); if (n >= 1) s_baro = b[0];
        }
        d.baroKpa = s_baro;
        d.valid = true;
        plat_post_ui([d]() { g_app.live = d; ui_live_update(); });
        for (int i = 0; i < 8 && g_app.liveActive; i++) fab_delay_ms(25);  // ~200 ms, quick to stop
      }
      return;  // live mode has no completion toast
    }
    case JobKind::ReadAb: {
      if (!t) return fail("Read", FAB_ERR_LINK);
      auto m = std::make_shared<AbModule>();
      int r = ab_read_module(*t, job.addr, *m, post_progress, nullptr);
      if (r < 0) return fail(r == FAB_ERR_NRC ? "Module has no readable as-built blocks" : "Read as-built", r);
      uint16_t addr = job.addr;
      finish([m, addr]() {
        const ModuleEntry* sel = app_sel_module();
        if (!sel || sel->addr != addr) return;  // user moved on
        g_app.ab = *m;
        g_app.backedUp = false;
        char msg[48];
        snprintf(msg, sizeof(msg), "Read %d blocks", m->count);
        ui_toast(msg);
      });
      break;
    }
    case JobKind::SaveBackup: {
      char path[96] = "";
      bool ok = save_backup(job, job.ab->dirtyCount() == 0, path, sizeof(path));
      std::string p = path;
      finish([ok, p]() {
        if (ok) g_app.backedUp = g_app.backedUp || g_app.ab.dirtyCount() == 0;
        ui_toast(ok ? (std::string("Saved ") + p).c_str() : "Could not save backup", !ok);
      });
      break;
    }
    case JobKind::WriteAb: {
      if (!t) return fail("Write", FAB_ERR_LINK);
      if (job.needBackup) {  // never write before the original is safely stored
        char path[96];
        post_progress(0, "Saving backup of original...", nullptr);
        if (!save_backup(job, true, path, sizeof(path))) {
          finish([]() { ui_toast("Backup failed - nothing was written", true); });
          return;
        }
      }
      AbWriteResult res = ab_write_module(*t, *job.ab, job.resetAfter, post_progress, nullptr);
      { char lp[64]; plat_save_log_sd(lp, sizeof(lp)); }   // every write leaves its UDS conversation on SD
      auto m = job.ab;
      uint16_t addr = job.addr;
      finish([res, m, addr]() {
        const ModuleEntry* sel = app_sel_module();
        if (sel && sel->addr == addr) {
          g_app.ab = *m;
          g_app.backedUp = true;
        }
        char msg[128];
        if (res.failedBlock == 0) {
          snprintf(msg, sizeof(msg), "Wrote and verified %d block%s", res.written, res.written == 1 ? "" : "s");
          ui_toast(msg);
        } else {
          char why[64];
          uds_describe(res.error, why, sizeof(why));
          if (res.failedBlock < 0) snprintf(msg, sizeof(msg), "Module refused programming session: %s", why);
          else snprintf(msg, sizeof(msg), "Block %02d failed: %s. %d block%s written before it.", res.failedBlock, why, res.written, res.written == 1 ? "" : "s");
          ui_toast(msg, true);
        }
      });
      break;
    }
    case JobKind::ApplyAbPreset: {
      if (!t) return fail("Apply", FAB_ERR_LINK);
      // Build the line pointer array (static table, or the copy we were handed).
      std::vector<const char*> ptrs;
      const char* const* lines = job.presetLines;
      int count = job.presetCount;
      if (!lines && job.presetOwned) {
        for (auto& s : *job.presetOwned) ptrs.push_back(s.c_str());
        lines = ptrs.data();
        count = (int)ptrs.size();
      }
      post_progress(5, "Reading current configuration...", nullptr);
      auto m = std::make_shared<AbModule>();
      int r = ab_read_module(*t, job.addr, *m, post_progress, nullptr);
      if (r < 0) return fail(r == FAB_ERR_NRC ? "Module has no readable as-built blocks" : "Read as-built", r);
      int applied = ab_apply_lines(*m, lines, count);
      int dirty = m->dirtyCount();
      std::string what = job.presetWhat ? job.presetWhat : "configuration";
      if (applied == 0) {
        finish([what]() { ui_toast((std::string("None of the ") + what + " lines matched this module's blocks").c_str(), true); });
        return;
      }
      if (dirty == 0) {
        finish([what, applied]() {
          char msg[96];
          snprintf(msg, sizeof(msg), "Already set: %s matches (%d line%s)", what.c_str(), applied, applied == 1 ? "" : "s");
          ui_toast(msg);
        });
        return;
      }
      // Back up the untouched original before writing anything.
      {
        Job bj = job;
        bj.ab = std::make_shared<AbModule>(*m);
        bj.ab->revert();   // save what the module currently holds, not the edits
        char path[96];
        post_progress(35, "Saving backup of original...", nullptr);
        if (!save_backup(bj, true, path, sizeof(path))) {
          finish([]() { ui_toast("Backup failed - nothing was written", true); });
          return;
        }
      }
      post_progress(55, "Writing changes...", nullptr);
      AbWriteResult res = ab_write_module(*t, *m, job.resetAfter, post_progress, nullptr);
      uint16_t addr = job.addr;
      finish([res, m, addr, what, applied]() {
        const ModuleEntry* sel = app_sel_module();
        if (sel && sel->addr == addr) { g_app.ab = *m; g_app.backedUp = true; }
        char msg[160];
        if (res.failedBlock == 0) {
          snprintf(msg, sizeof(msg), "%s applied on-device: %d block%s written & verified (no FORScan needed)",
                   what.c_str(), res.written, res.written == 1 ? "" : "s");
          ui_toast(msg);
        } else {
          char why[64];
          uds_describe(res.error, why, sizeof(why));
          if (res.failedBlock < 0) snprintf(msg, sizeof(msg), "Module refused programming session: %s", why);
          else snprintf(msg, sizeof(msg), "Block %02d failed: %s. %d written before it (original backed up).", res.failedBlock, why, res.written);
          ui_toast(msg, true);
        }
      });
      break;
    }
    case JobKind::ApplyAbBits: {
      if (!t) return fail("Apply", FAB_ERR_LINK);
      post_progress(5, "Reading current configuration...", nullptr);
      auto m = std::make_shared<AbModule>();
      int r = ab_read_module(*t, job.addr, *m, post_progress, nullptr);
      if (r < 0) return fail(r == FAB_ERR_NRC ? "Module has no readable as-built blocks" : "Read as-built", r);
      AbBlock* b = m->find(job.bitBlock);
      std::string what = job.presetWhat ? job.presetWhat : "setting";
      if (!b) { finish([what]() { ui_toast((std::string("This module has no block for ") + what).c_str(), true); }); return; }
      uint32_t cur = ab_get_bits(*b, job.bitLine, job.bitStart, job.bitN);
      if (cur == job.bitVal) {
        finish([what]() { ui_toast((what + " is already set").c_str()); });
        return;
      }
      ab_set_bits(*b, job.bitLine, job.bitStart, job.bitN, job.bitVal);
      if (m->dirtyCount() == 0) { finish([what]() { ui_toast((std::string("No change needed for ") + what).c_str()); }); return; }
      {
        Job bj = job;
        bj.ab = std::make_shared<AbModule>(*m);
        bj.ab->revert();
        char path[96];
        post_progress(35, "Saving backup of original...", nullptr);
        if (!save_backup(bj, true, path, sizeof(path))) {
          finish([]() { ui_toast("Backup failed - nothing was written", true); });
          return;
        }
      }
      post_progress(55, "Writing change...", nullptr);
      AbWriteResult res = ab_write_module(*t, *m, job.resetAfter, post_progress, nullptr);
      uint16_t addr = job.addr;
      finish([res, m, addr, what]() {
        const ModuleEntry* sel = app_sel_module();
        if (sel && sel->addr == addr) { g_app.ab = *m; g_app.backedUp = true; }
        char msg[128];
        if (res.failedBlock == 0) snprintf(msg, sizeof(msg), "%s applied on-device & verified (no FORScan)", what.c_str());
        else {
          char why[64]; uds_describe(res.error, why, sizeof(why));
          snprintf(msg, sizeof(msg), "Write failed: %s (original backed up)", why);
        }
        ui_toast(msg, res.failedBlock != 0);
      });
      break;
    }
    case JobKind::PatsRead: {
      if (!t) return fail("PATS read", FAB_ERR_LINK);
      post_progress(20, "Reading immobilizer config...", nullptr);
      PatsStatus ps;
      uint8_t buf[AB_MAX_BLOCK_LEN];
      // 726-39-01 bit "xxx*" : byte1 low nibble -> timed security access allowed
      UdsReply a = uds_read_did(*t, 0x726, ab_did_for_block(39), buf, sizeof(buf));
      if (a.ok() && a.len >= 2) ps.securityAccessAllowed = (buf[1] & 0x0F) == 1;
      post_progress(50, "Reading key config...", nullptr);
      // 726-47-01 bit "x*xx" : byte0 low nibble -> key read feature
      UdsReply b = uds_read_did(*t, 0x726, ab_did_for_block(47), buf, sizeof(buf));
      if (b.ok() && b.len >= 1) ps.keyReadFeature = (buf[0] & 0x0F) == 1;
      post_progress(75, "Reading transceiver type...", nullptr);
      // 726-41-01 bit "...x*xx" : byte4 high nibble -> immobilizer transceiver type
      UdsReply c = uds_read_did(*t, 0x726, ab_did_for_block(41), buf, sizeof(buf));
      if (c.ok() && c.len >= 5) ps.immobilizerType = (buf[4] >> 4) & 0x0F;
      ps.read = a.ok() || b.ok() || c.ok();
      if (!ps.read) return fail("PATS read", a.len);
      snprintf(ps.note, sizeof(ps.note), "Config read from BCM 726");
      finish([ps]() { g_app.pats = ps; ui_toast("PATS / immobilizer config read"); });
      break;
    }
    case JobKind::PerfTimer: {
      if (!t) { g_app.perfActive = false; return; }
      PerfRun r;
      r.state = 1;
      uint32_t tStart = 0, tPrev = 0;
      int prevKph = 0;
      while (g_app.perfActive) {
        uint8_t b[4];
        int n = obd_read_pid(*t, 0x0D, b, sizeof(b), 300);
        uint32_t now = fab_millis();
        if (n >= 1) {
          int kph = b[0];
          r.speedKph = kph;
          if (r.state == 1 && kph == 0) r.state = 2;                 // stopped: armed
          else if (r.state == 2 && kph > 0) {                         // launch
            r.state = 3;
            // back-date the start by the time since the last 0 reading, assuming linear accel
            tStart = tPrev ? tPrev + (now - tPrev) / 2 : now;
            r.distM = 0;
          } else if (r.state == 3) {
            const float dt = (now - tPrev) / 1000.0f;
            r.distM += (prevKph + kph) / 2.0f / 3.6f * dt;            // trapezoid
            r.elapsed = (now - tStart) / 1000.0f;
            auto cross = [&](float target) {                          // interpolate the crossing time
              return (tPrev - tStart) / 1000.0f + dt * (target - prevKph) / (float)(kph - prevKph);
            };
            if (!r.t60 && kph >= 96.56f && prevKph < 96.56f && kph != prevKph) r.t60 = cross(96.56f);
            if (!r.t100 && kph >= 100 && prevKph < 100 && kph != prevKph) r.t100 = cross(100.0f);
            if (!r.qtrTime && r.distM >= 402.34f) { r.qtrTime = r.elapsed; r.qtrTrapKph = kph; r.state = 4; }
            if (kph == 0 && r.elapsed > 2) r.state = 4;                // aborted / stopped
          }
          prevKph = kph;
          tPrev = now;
          plat_post_ui([r]() { g_app.perf = r; ui_live_update(); });
          if (r.state == 4) break;
        }
        fab_delay_ms(20);
      }
      g_app.perfActive = false;
      if (r.state == 4 && (r.t60 || r.qtrTime)) {
        char when[32], line[160];
        plat_time_str(when, sizeof(when));
        if (!plat_sd_exists("/reports/performance.csv")) {
          const char* h = "time,0_60mph_s,0_100kmh_s,quarter_s,trap_kph\r\n";
          plat_write_sd("/reports/performance.csv", h, strlen(h));
        }
        snprintf(line, sizeof(line), "%s,%.2f,%.2f,%.2f,%.0f\r\n", when, r.t60, r.t100, r.qtrTime, r.qtrTrapKph);
        plat_append_sd("/reports/performance.csv", line, strlen(line));
      }
      plat_post_ui([r]() { g_app.perf = r; ui_refresh(); });
      return;
    }
    case JobKind::SwapRead: {
      if (!t) return fail("Swap assistant", FAB_ERR_LINK);
      auto m = std::make_shared<AbModule>();
      char sw[28] = "", hw[28] = "", path[96] = "";
      uds_read_ascii(*t, job.addr, 0xF188, sw, sizeof(sw));
      if (!uds_read_ascii(*t, job.addr, 0xF113, hw, sizeof(hw))) uds_read_ascii(*t, job.addr, 0xF111, hw, sizeof(hw));
      int r = ab_read_module(*t, job.addr, *m, post_progress, nullptr);
      if (r < 0) return fail("Read the module's as-built", r);
      if (job.swapOld) {
        std::unique_ptr<char[]> buf(new char[AB_EXPORT_MAX]);
        size_t len = ab_export(*m, buf.get(), AB_EXPORT_MAX);
        char name[48];
        snprintf(name, sizeof(name), "%s_%03X_swap_old", job.vin[0] ? job.vin : "NOVIN", job.addr);
        if (!len || !plat_save_file(name, buf.get(), len, path, sizeof(path)))
          return finish([]() { ui_toast("Could not save the backup - nothing else was done", true); });
      }
      std::string sws = sw, hws = hw, ps = path;
      bool old = job.swapOld;
      finish([m, sws, hws, ps, old]() {
        if (old) {
          g_app.swapOld = m;
          snprintf(g_app.swapOldSw, sizeof(g_app.swapOldSw), "%s", sws.c_str());
          snprintf(g_app.swapOldHw, sizeof(g_app.swapOldHw), "%s", hws.c_str());
          snprintf(g_app.swapBackup, sizeof(g_app.swapBackup), "%s", ps.c_str());
          g_app.swapStep = 2;
          ui_toast(("Old module backed up: " + ps).c_str());
        } else {
          g_app.swapNew = m;
          snprintf(g_app.swapNewSw, sizeof(g_app.swapNewSw), "%s", sws.c_str());
          snprintf(g_app.swapNewHw, sizeof(g_app.swapNewHw), "%s", hws.c_str());
          g_app.swapStep = 4;
          ui_toast("New module read");
        }
      });
      break;
    }
    case JobKind::FactoryPlan:
    case JobKind::FactoryRestore: {
      const bool restore = job.kind == JobKind::FactoryRestore;
      if (!t) return fail("Factory restore", FAB_ERR_LINK);
      // 1. The car's own VIN, read live - never the typed one.
      post_progress(3, "Reading the VIN from the car...", nullptr);
      char carVin[18] = "";
      if (!uds_read_vin(*t, carVin) || strlen(carVin) != 17) {
        finish([]() { snprintf(g_app.frMsg, sizeof(g_app.frMsg), "Could not read the VIN from the car - ignition ON?");
                      g_app.frVinOk = false; ui_toast(g_app.frMsg, true); });
        return;
      }
      // 2. The factory file for that VIN, and the VIN written inside it.
      std::string fpath = report_find_factory(carVin);
      char* xml = nullptr;
      if (!fpath.empty()) { char sdp[96]; snprintf(sdp, sizeof(sdp), "/sd%s", fpath.c_str()); xml = plat_read_file(sdp); }
      char fileVin[18] = "";
      std::string err;
      if (!xml) err = std::string("No factory file for ") + carVin + " - put " + carVin + ".ab in /factory on the SD card";
      else if (!ab_xml_vin(xml, fileVin)) err = "The factory file has no VIN inside - refusing to use it";
      else if (strcmp(fileVin, carVin) != 0) err = std::string("VIN MISMATCH: car ") + carVin + ", file " + fileVin + " - nothing will be written";
      else if (job.vin[0] && strcmp(job.vin, carVin) != 0) err = std::string("The " DEV_NAME "'s vehicle (") + job.vin + ") is not this car (" + carVin + ") - reconnect / rescan first";
      if (!err.empty()) {
        free(xml);
        finish([err]() { snprintf(g_app.frMsg, sizeof(g_app.frMsg), "%s", err.c_str()); g_app.frVinOk = false;
                         g_app.frPlan.reset(); ui_toast(err.c_str(), true); });
        return;
      }
      auto plan = std::make_shared<std::vector<FrModule>>();
      std::string rep;
      char b[240], when[32] = "";
      plat_time_str(when, sizeof(when));
      snprintf(b, sizeof(b), "FACTORY AS-BUILT %s\r\nVIN (car): %s\r\nVIN (file): %s  -  MATCH\r\nFile: %s\r\nDate: %s\r\n\r\n",
               restore ? "RESTORE" : "CHECK", carVin, fileVin, fpath.c_str(), when);
      rep += b;
      int restored = 0, failedMods = 0, linesDone = 0;
      std::vector<uint16_t> touched;
      for (int i = 0; i < kModuleDefCount; i++) {
        const ModuleDef& d = kModuleDefs[i];
        if (restore) {
          bool want = false;
          for (uint16_t a : *job.restoreAddrs) want |= a == d.addr;
          if (!want) continue;
        }
        std::unique_ptr<AbModule> fact(new AbModule());
        if (ab_import_ford_xml(xml, *fact, d.addr) <= 0 || !fact->count) continue;   // no factory data
        FrModule fm;
        fm.addr = d.addr; fm.tag = d.tag; fm.name = d.name;
        snprintf(b, sizeof(b), "%s %s (%03X)...", restore ? "Restoring" : "Checking", d.tag, d.addr);
        post_progress(5 + i * 85 / kModuleDefCount, b, nullptr);
        UdsReply pr = uds_tester_present(*t, d.addr, 200);
        if (pr.len == FAB_ERR_LINK) { free(xml); return fail("Factory restore", FAB_ERR_LINK); }
        fm.present = pr.ok() || pr.len == FAB_ERR_NRC;
        auto live = std::make_shared<AbModule>();
        if (fm.present) fm.readOk = ab_read_module(*t, d.addr, *live, nullptr, nullptr) > 0;
        if (!fm.present) fm.reason = "Not answering (not fitted, or on another bus)";
        else if (!fm.readOk) fm.reason = "Could not read its as-built";
        else factory_plan_module(*live, *fact, d.critical, job.expert, fm);
        if (restore && fm.readOk && fm.layoutOk && fm.diff > 0 && (!d.critical || job.expert)) {
          // The user approved this module; re-verified fresh read + layout just now.
          Job bj = job;
          bj.addr = d.addr;
          char path[96] = "";
          int n = factory_apply(*live, *fact);
          bj.ab = std::make_shared<AbModule>(*live);   // save_backup reverts to the original read
          if (!save_backup(bj, true, path, sizeof(path))) {
            fm.reason = "Backup failed - not written";
            failedMods++;
          } else {
            std::string trace;
            s_traceCapture = &trace;
            AbWriteResult wr = ab_write_module(*t, *live, true, nullptr, nullptr);
            s_traceCapture = nullptr;
            if (!trace.empty()) rep += "  " + std::string(d.tag) + " module conversation:\r\n" + trace;
            if (wr.failedBlock == 0) {
              snprintf(b, sizeof(b), "RESTORED %d line%s, verified, module reset (backup %s)", n, n == 1 ? "" : "s", path);
              fm.reason = b; restored++; linesDone += n; touched.push_back(d.addr);
            } else {
              char why[64];
              uds_describe(wr.error, why, sizeof(why));
              snprintf(b, sizeof(b), "WRITE FAILED at block %d: %s (backup %s)", wr.failedBlock, why, path);
              fm.reason = b; failedMods++;
            }
          }
        } else if (restore && fm.readOk && !(fm.layoutOk && fm.diff > 0)) {
          fm.reason = "Not written: " + fm.reason;
        }
        snprintf(b, sizeof(b), "%-5s %03X  %s\r\n", d.tag, d.addr, fm.reason.c_str());
        rep += b;
        plan->push_back(fm);
      }
      free(xml);
      if (restore && !touched.empty()) {
        post_progress(92, "Clearing configuration fault codes...", nullptr);
        fab_delay_ms(4000);
        for (uint16_t a : touched) uds_clear_dtcs(*t, a);
      }
      int todo = 0, forceable = 0;
      for (auto& m : *plan) { todo += m.include; forceable += (!m.include && m.forceable); }
      std::string msg;
      if (restore) snprintf(b, sizeof(b), "Restored %d module%s (%d lines)%s", restored, restored == 1 ? "" : "s", linesDone,
                            failedMods ? " - some failed, see report" : " - cycle the key");
      else snprintf(b, sizeof(b), "VIN %s matches the factory file. %d module%s to restore%s", carVin, todo, todo == 1 ? "" : "s",
                    forceable ? ", some skipped (tap to include)" : "");
      msg = b;
      rep += "\r\n" + msg + "\r\n";
      char path[80];
      for (int n = 1; n < 1000; n++) {
        snprintf(path, sizeof(path), "/reports/factory_restore_%s_%03d.txt", carVin, n);
        if (!plat_sd_exists(path)) break;
      }
      std::string ps = plat_write_sd(path, rep.c_str(), rep.size()) ? path : "";
      bool bad = failedMods > 0;
      finish([plan, msg, ps, bad, restore]() {
        g_app.frVinOk = !restore;   // after a restore, a fresh check is needed before writing again
        g_app.frPlan = plan;
        snprintf(g_app.frMsg, sizeof(g_app.frMsg), "%s", msg.c_str());
        if (!ps.empty()) snprintf(g_app.lastReportPath, sizeof(g_app.lastReportPath), "%s", ps.c_str());
        ui_toast(msg.c_str(), bad);
      });
      break;
    }
    case JobKind::CtrlMode: {
      BridgeClient* b = plat_dongle_bridge();
      bool res = false, ok = g_app.linkKind == LinkKind::Demo ? (res = job.ctrlOn, true) : (b && b->buttonMode(job.ctrlOn, true, &res));
      finish([ok, res]() {
        g_app.ctrlEnabled = ok && res;
        if (!ok) ui_toast("The dongle didn't answer - update it to v1.03 or newer", true);
        else ui_toast(res ? "Button emulation ON - the dongle may now send learned buttons" : "Button emulation off");
      });
      break;
    }
    case JobKind::CtrlPress: {
      const CtrlButton& c = job.ctrlBtn;
      int r = 0;
      if (g_app.linkKind != LinkKind::Demo) {
        BridgeClient* b = plat_dongle_bridge();
        uint32_t reps = 250 / (c.intervalMs ? c.intervalMs : 100);   // hold ~250 ms like a real press
        if (reps < 3) reps = 3;
        if (reps > 20) reps = 20;
        r = b ? b->sendButton(c.id, c.mask, c.value, (uint8_t)reps, c.intervalMs) : -1;
      }
      fab_log(LogLvl::Info, "CTRL", "press %s -> id %03X result %d", kCtrlSlots[job.ctrlSlot].key, c.id, r);
      if (r != 0) {
        plat_post_ui([r]() {
          if (r == 1) { g_app.ctrlEnabled = false; ui_toast("Button emulation is off on the dongle - turn it on again", true); }
          else ui_toast("The dongle couldn't send that button", true);
          ui_refresh();
        });
      }
      break;
    }
    case JobKind::CtrlCapture: {
      const bool demo = g_app.linkKind == LinkKind::Demo;
      BridgeClient* b = plat_dongle_bridge();
      // START: begin recording and return (non-blocking). The car can be off/locked.
      if (job.ctrlOn) {
        bool started = demo || (b && b->captureStart((uint16_t)job.ctrlSlot));
        finish([started, b]() {
          (void)b;
          g_app.capturing = started;
          if (!started) ui_toast(plat_dongle_bridge() ? "The dongle didn't answer - update it to v1.05 or newer" : "Not connected to the FAB dongle", true);
          else { snprintf(g_app.ctrlMsg, sizeof(g_app.ctrlMsg), "Recording - do the fob / button sequence, then tap Stop"); ui_toast(g_app.ctrlMsg); }
          if (started) plat_inhibit_sleep(true);
          ui_refresh();
        });
        break;
      }
      // STOP: fetch what was captured and save a log.
      std::vector<CaptureFrame> frames;
      char msg[128] = "";
      bool ok = false;
      if (demo) {
        auto mk = [&](uint16_t id, uint16_t t, std::initializer_list<uint8_t> d) {
          CaptureFrame f; f.id = id; f.dlc = 8; f.tRelMs = t; int i = 0; for (uint8_t v : d) f.data[i++] = v; frames.push_back(f); };
        mk(0x3B3, 40, {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00});
        mk(0x3B3, 1180, {0x40,0x00,0x00,0x00,0x00,0x00,0x00,0x00});   // remote-start request bit
        mk(0x3C4, 1240, {0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00});   // BCM ack
        mk(0x171, 1300, {0x00,0x00,0x20,0x00,0x00,0x00,0x00,0x00});   // ignition/accessory state
        mk(0x3B3, 1800, {0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00});
        ok = true;
      } else if (b) {
        b->captureStop();
        int start = 0, total = 0;
        bool running = false, ovf = false;
        for (int guard = 0; guard < 64; guard++) {
          CaptureFrame page[48];
          int n = b->captureFetch(page, 48, start, &running, &ovf, &total);
          if (n < 0) break;
          for (int i = 0; i < n; i++) frames.push_back(page[i]);
          start += n;
          if (n == 0 || start >= total) { ok = true; break; }
        }
        if (ok && ovf) snprintf(msg, sizeof(msg), "(buffer was full - some later frames dropped) ");
      } else {
        snprintf(msg, sizeof(msg), "Not connected to the FAB dongle");
      }
      g_app.capturing = false;
      if (ok) {
        // Build a decodable text log and save it.
        std::string log = "FAB bus capture (change-triggered)\nVIN: ";
        log += g_app.vin[0] ? g_app.vin : "unknown";
        log += demo ? "\nSource: demo car\n" : "\nSource: FAB dongle, HS-CAN 500k\n";
        char head[96];
        snprintf(head, sizeof(head), "Frames: %d (change-triggered)\n\n", (int)frames.size());
        log += head;
        log += "t(ms)   ID     DLC  data\n";
        for (const auto& f : frames) {
          char line[80];
          int o = snprintf(line, sizeof(line), "%6u  0x%03X  %d   ", f.tRelMs, f.id, f.dlc);
          for (int k = 0; k < f.dlc && k < 8; k++) o += snprintf(line + o, sizeof(line) - o, "%02X ", f.data[k]);
          log += line; log += "\n";
        }
        char name[48], path[96];
        static int capN = 0;
        snprintf(name, sizeof(name), "capture_%s_%d", g_app.vin[0] ? g_app.vin : "car", ++capN);
        bool saved = plat_save_file(name, log.data(), log.size(), path, sizeof(path));
        snprintf(msg + strlen(msg), sizeof(msg) - strlen(msg), "%d changed frames%s%s",
                 (int)frames.size(), saved ? " saved to " : " captured", saved ? path : "");
      } else if (!msg[0]) {
        snprintf(msg, sizeof(msg), "Capture failed");
      }
      std::string m = msg;
      finish([m]() {
        snprintf(g_app.ctrlMsg, sizeof(g_app.ctrlMsg), "%s", m.c_str());
        ui_toast(g_app.ctrlMsg);
      });
      break;
    }
    case JobKind::CtrlLearn: {
      const int slot = job.ctrlSlot;
      const char* label = kCtrlSlots[slot].label;
      BridgeClient* b = plat_dongle_bridge();
      const bool demo = g_app.linkKind == LinkKind::Demo;
      char msg[128] = "";
      CtrlButton got;
      bool ok = false;
      if (!demo && !b) { snprintf(msg, sizeof(msg), "Not connected to the FAB dongle"); }
      else {
        post_progress(10, "Hands off every control for 2 seconds...", nullptr);
        if (!demo && !b->learnStart(1, 3000)) snprintf(msg, sizeof(msg), "The dongle didn't answer - update it to v1.03 or newer");
        else {
          fab_delay_ms(3200);
          if (!demo && !b->learnStart(2, 5000)) snprintf(msg, sizeof(msg), "The dongle stopped answering");
          else {
            for (int sec = 5; sec > 0; sec--) {
              char t[96];
              snprintf(t, sizeof(t), "NOW press %s 3 times (%d s)", label, sec);
              post_progress(20 + (5 - sec) * 15, t, nullptr);
              fab_delay_ms(1000);
            }
            fab_delay_ms(250);
            LearnHit hits[24];
            int n = 0;
            if (demo) {   // simulated car: pretend the press flipped one bit of a made-up message
              n = 1;
              hits[0] = LearnHit();
              hits[0].id = (uint16_t)(0x2A0 + slot);
              hits[0].count = 50;
              hits[0].mask[1] = (uint8_t)(1 << (slot % 8));
              hits[0].alt[1] = hits[0].mask[1];
            } else {
              uint8_t ph = 0;
              n = b->learnFetch(hits, 24, &ph);
            }
            if (n < 0) snprintf(msg, sizeof(msg), "Couldn't read the capture from the dongle");
            else {
              ok = ctrl_pick(hits, n, 5000, got, msg, sizeof(msg));
              for (int i = 0; i < n && i < 6; i++)
                fab_log(LogLvl::Info, "CTRL", "learn %s hit %03X count %u", kCtrlSlots[slot].key, hits[i].id, hits[i].count);
            }
          }
        }
      }
      std::string m = msg;
      finish([ok, got, slot, m, demo]() {
        if (ok) {
          g_app.ctrl[slot] = got;
          ctrl_save();
        }
        snprintf(g_app.ctrlMsg, sizeof(g_app.ctrlMsg), "%s: %s%s", kCtrlSlots[slot].label, m.c_str(), demo && ok ? " (demo car)" : "");
        ui_toast(g_app.ctrlMsg, !ok);
      });
      break;
    }
    case JobKind::AutoFix: {
      if (!t) return fail("Auto-Fix", FAB_ERR_LINK);
      const FixRecipe& R = kFixRecipes[job.fixRecipe];
      std::string rep;
      char b[200], when[32] = "";
      plat_time_str(when, sizeof(when));
      snprintf(b, sizeof(b), "AUTO-FIX: %s\r\nVIN: %s\r\nDate: %s\r\nMode: %s\r\n\r\n", R.title,
               job.vin[0] ? job.vin : "unknown", when, job.fixApply ? "CHECK + FIX" : "CHECK ONLY");
      rep += b;
      // Factory file (optional: improves every rule that knows the factory value).
      std::string fpath = report_find_factory(job.vin);
      char* xml = nullptr;
      if (!fpath.empty()) {
        char sdp[96];
        snprintf(sdp, sizeof(sdp), "/sd%s", fpath.c_str());
        xml = plat_read_file(sdp);
      }
      rep += xml ? "Factory file: " + fpath + "\r\n\r\n" : std::string("Factory file: none (put <VIN>.ab in /factory for exact factory values)\r\n\r\n");
      struct PresentCtx { std::shared_ptr<std::vector<uint16_t>> v; };
      PresentCtx pc{job.present};
      FixCtx ctx;
      ctx.user = &pc;
      ctx.present = [](uint16_t a, void* u) {
        auto* p = (PresentCtx*)u;
        if (!p->v) return false;
        for (uint16_t x : *p->v) if (x == a) return true;
        return false;
      };
      // Remembered digits (TPMS off/on): /config/<key>_<VIN>.txt on the SD card.
      std::vector<std::pair<std::string, uint8_t>> saved, saveOut;
      char savePath[80] = "";
      bool restoring = false;
      for (int i = 0; i < R.count; i++) restoring |= R.rules[i].src == FIX_SAVED_ELSE_FIXED;
      if (R.saveKey) {
        snprintf(savePath, sizeof(savePath), "/config/%s_%s.txt", R.saveKey, job.vin[0] ? job.vin : "NOVIN");
        char sdp[96];
        snprintf(sdp, sizeof(sdp), "/sd%s", savePath);
        char* txt = plat_read_file(sdp);
        autofix_saved_parse(txt, saved);
        free(txt);
        ctx.saved = &saved;
        if (!restoring) ctx.saveOut = &saveOut;
        snprintf(b, sizeof(b), "Remembered settings: %s (%d entr%s)\r\n\r\n", savePath, (int)saved.size(), saved.size() == 1 ? "y" : "ies");
        rep += b;
      }
      auto mods = autofix_modules(R);
      int found = 0, fixed = 0, failed = 0, step = 0;
      for (uint16_t addr : mods) {
        const char* tag = "";
        for (int i = 0; i < kModuleDefCount; i++) if (kModuleDefs[i].addr == addr) tag = kModuleDefs[i].tag;
        int base = 5 + step++ * 70 / (int)mods.size();
        snprintf(b, sizeof(b), "Checking %s (%03X)...", tag, addr);
        post_progress(base, b, nullptr);
        snprintf(b, sizeof(b), "== %s (%03X) ==\r\n", tag, addr);
        rep += b;
        UdsReply pr = uds_tester_present(*t, addr, 250);
        if (pr.len == FAB_ERR_LINK) { free(xml); return fail("Auto-Fix", FAB_ERR_LINK); }
        if (!pr.ok() && pr.len != FAB_ERR_NRC) { rep += "  Module not answering - is the ignition ON?\r\n\r\n"; continue; }
        if (addr == 0x720) {
          char sw[28] = "";
          uds_read_ascii(*t, addr, 0xF188, sw, sizeof(sw));
          ctx.modernCluster = autofix_modern_cluster(sw);
          snprintf(b, sizeof(b), "  Cluster software %s (%s)\r\n", sw[0] ? sw : "?",
                   ctx.modernCluster ? "2018+ digital-cluster layout" : "original layout");
          rep += b;
        }
        auto m = std::make_shared<AbModule>();
        int r = ab_read_module(*t, addr, *m, nullptr, nullptr);
        if (r < 0) { rep += std::string("  Could not read as-built: ") + fab_err_text(r) + "\r\n\r\n"; failed++; continue; }
        std::unique_ptr<AbModule> fact;
        if (xml) {
          fact.reset(new AbModule());
          if (ab_import_ford_xml(xml, *fact, addr) <= 0 || !fact->count) fact.reset();
        }
        std::vector<std::string> fnd;
        int n = autofix_eval(R, addr, *m, fact.get(), ctx, fnd);
        for (auto& f : fnd) {
          std::string x = f;
          for (size_t k = 0; (k = x.find('\n', k)) != std::string::npos; k += 2) x.replace(k, 1, "\r\n");
          rep += x + "\r\n";
        }
        found += n;
        if (n && job.fixApply) {
          Job bj = job;
          bj.addr = addr;
          bj.ab = std::make_shared<AbModule>(*m);
          char path[96] = "";
          post_progress(base + 5, "Backing up the original...", nullptr);
          if (!save_backup(bj, true, path, sizeof(path))) {
            rep += "  Backup FAILED - nothing written to this module\r\n\r\n";
            failed++;
            continue;
          }
          rep += std::string("  Backup: ") + path + "\r\n";
          snprintf(b, sizeof(b), "Writing %s...", tag);
          post_progress(base + 10, b, nullptr);
          std::string trace;
          s_traceCapture = &trace;
          AbWriteResult wr = ab_write_module(*t, *m, true, nullptr, nullptr);
          s_traceCapture = nullptr;
          if (wr.failedBlock == 0) {
            snprintf(b, sizeof(b), "  WRITTEN + VERIFIED (%d block%s), module reset\r\n", wr.written, wr.written == 1 ? "" : "s");
            fixed += n;
          } else {
            char why[64];
            uds_describe(wr.error, why, sizeof(why));
            snprintf(b, sizeof(b), "  WRITE FAILED at block %d: %s (original is backed up)\r\n", wr.failedBlock, why);
            failed++;
          }
          rep += b;
          rep += "  Module conversation:\r\n" + trace;
        }
        rep += "\r\n";
      }
      free(xml);
      // "Off" recipe: remember what it changed (merged by key) so "On" restores it exactly.
      if (R.saveKey && !restoring && job.fixApply && fixed && !saveOut.empty()) {
        for (auto& kv : saveOut) {
          bool rep2 = false;
          for (auto& old : saved) if (old.first == kv.first) { old.second = kv.second; rep2 = true; }
          if (!rep2) saved.push_back(kv);
        }
        std::string txt = autofix_saved_serialize(saved);
        rep += plat_write_sd(savePath, txt.c_str(), txt.size()) ? std::string("Saved the previous values to ") + savePath + "\r\n\r\n"
                                                               : std::string("WARNING: could not save the previous values\r\n\r\n");
      }
      // Fault codes: after a fix, let the modules come back, clear the config codes, then re-read.
      if (job.fixApply && fixed) {
        post_progress(80, "Letting the modules restart...", nullptr);
        fab_delay_ms(4000);
        for (int i = 0; i < R.dtcCount; i++) uds_clear_dtcs(*t, R.dtcAddrs[i]);
        fab_delay_ms(2500);
      }
      rep += "FAULT CODES\r\n";
      int codes = 0;
      for (int i = 0; i < R.dtcCount; i++) {
        post_progress(85 + i * 10 / R.dtcCount, "Reading fault codes...", nullptr);
        DtcCode d[24];
        int n = uds_read_dtcs(*t, R.dtcAddrs[i], 0xFF, d, 24);
        if (n < 0) { snprintf(b, sizeof(b), "  %03X: no answer\r\n", R.dtcAddrs[i]); rep += b; continue; }
        for (int k = 0; k < n; k++) {
          char code[12];
          dtc_format(d[k], code, sizeof(code));
          snprintf(b, sizeof(b), "  %03X  %s  %s%s\r\n", R.dtcAddrs[i], code, dtc_describe(d[k]),
                   dtc_confirmed(d[k].status) ? "" : " (pending)");
          rep += b;
          codes++;
        }
      }
      if (!codes) rep += "  None\r\n";
      std::string summary;
      if (!job.fixApply) {
        snprintf(b, sizeof(b), found ? "%d setting%s wrong - tap Fix it" : "Nothing wrong found in the settings", found, found == 1 ? "" : "s");
      } else if (failed) {
        snprintf(b, sizeof(b), "Fixed %d, %d problem%s - see the report", fixed, failed, failed == 1 ? "" : "s");
      } else {
        snprintf(b, sizeof(b), fixed ? "Fixed %d setting%s - cycle the key and test in reverse" : "Nothing needed changing", fixed, fixed == 1 ? "" : "s");
      }
      summary = b;
      if (R.saveKey && job.fixApply && !failed)   // toggle recipes (TPMS): say the resulting state
        summary = std::string(R.title[5] == 'O' && R.title[6] == 'N' ? "TPMS is now ON" : "TPMS is now OFF") +
                  (fixed ? " - turn the key off for 30 s, then back on" : " (it already was)");
      if (codes) { snprintf(b, sizeof(b), " | %d fault code%s", codes, codes == 1 ? "" : "s"); summary += b; }
      rep += "\r\nRESULT: " + summary + "\r\n";
      char path[80];
      for (int n = 1; n < 1000; n++) {
        snprintf(path, sizeof(path), "/reports/autofix_%s_%03d.txt", job.vin[0] ? job.vin : "NOVIN", n);
        if (!plat_sd_exists(path)) break;
      }
      bool repSaved = plat_write_sd(path, rep.c_str(), rep.size());
      auto rp = std::make_shared<std::string>(rep);
      std::string ps = repSaved ? path : "";
      int pend = job.fixApply ? 0 : found;
      bool bad = failed > 0 || (!job.fixApply && found > 0 && !R.hidden);
      const bool applied = job.fixApply;
      const int sel = job.fixRecipe;
      finish([rp, summary, ps, pend, bad, applied, sel]() {
        g_app.fixLastApply = applied;
        g_app.fixSel = sel;
        g_app.fixReport = rp;
        g_app.fixPending = pend;
        snprintf(g_app.fixSummary, sizeof(g_app.fixSummary), "%s", summary.c_str());
        if (!ps.empty()) snprintf(g_app.lastReportPath, sizeof(g_app.lastReportPath), "%s", ps.c_str());
        ui_toast(summary.c_str(), bad);
      });
      break;
    }
    case JobKind::TpmsProbe: {
      if (!t) return fail("Tire pressures", FAB_ERR_LINK);
      // Ford CGEA 1.3 BCM (726) tire pressure DIDs 2813..2816 (LF, RF, RR, LR):
      // kPa = ((256*A + B) + 22) / 3, psi = kPa * 0.1450377 (~150 psi = 0xFFFF failsafe / no sensor).
      static const uint16_t kDid[4] = {0x2813, 0x2814, 0x2815, 0x2816};
      static const char* kWheel[4] = {"LF", "RF", "RR", "LR"};
      std::vector<std::string> out;
      for (int i = 0; i < 4; i++) {
        uint8_t b[8];
        UdsReply r = uds_read_did(*t, 0x726, kDid[i], b, sizeof(b), 600);
        char s[48];
        if (r.ok() && r.len >= 2) {
          uint16_t raw = (uint16_t)((b[0] << 8) | b[1]);
          float kpa = ((float)raw + 22.0f) / 3.0f;
          float psi = kpa * 0.1450377f;
          if (raw == 0xFFFFu || psi >= 145.0f)
            snprintf(s, sizeof(s), "%s: no sensor data (raw %04X)", kWheel[i], raw);
          else
            snprintf(s, sizeof(s), "%s: %.1f psi (%.0f kPa)", kWheel[i], psi, kpa);
        } else if (r.ok() && r.len == 1) {
          float kpa = b[0] * 2.5f;
          snprintf(s, sizeof(s), "%s: %.1f psi (%.0f kPa)", kWheel[i], kpa * 0.1450377f, kpa);
        } else snprintf(s, sizeof(s), "%s: no answer (DID %04X)", kWheel[i], kDid[i]);
        out.push_back(s);
        LOGI("TPMS", "%s", s);
      }
      finish([out]() {
        for (int i = 0; i < 4; i++) snprintf(g_app.tpms[i], sizeof(g_app.tpms[i]), "%s", out[i].c_str());
        g_app.tpmsRead = true;
      });
      break;
    }
    case JobKind::BattTest: {
      BridgeBatt b;
      const bool running = job.battCmd == 1 || job.battCmd == 2;
      bool ok = plat_dongle_batt(job.battCmd, &b);
      if (ok && running && b.ok) {
        for (int i = 0; i < 40 && (b.state == 1 || b.state == 2); i++) {   // follow the test
          fab_delay_ms(1000);
          if (!plat_dongle_batt(3, &b)) { ok = false; break; }
          char t[64];
          snprintf(t, sizeof(t), b.state == 1 ? "Crank test: START THE ENGINE NOW (%d s left)" : "Charging test: measuring... %d", 30 - i);
          post_progress(i * 100 / 30, t, nullptr);
        }
      }
      auto apply = [ok, b, running]() {
        if (running) { g_app.busy = false; plat_inhibit_sleep(false); }
        if (!ok) { ui_toast("Dongle did not answer (needs dongle v0.48+)", true); ui_refresh(); return; }
        g_app.battKnown = true;
        g_app.battState = b.state; g_app.battKind = b.kind;
        g_app.battRest = b.rest; g_app.battMin = b.min; g_app.battAvg = b.avg;
        g_app.battDrainVph = b.drainVph; g_app.battDrainN = b.drainSamples;
        snprintf(g_app.battVerdict, sizeof(g_app.battVerdict), "%s", b.verdict);
        if (running && !b.ok) ui_toast(b.verdict, true);
        else if (running) ui_toast(b.verdict, b.state == 4);
        ui_refresh();
      };
      plat_post_ui(apply);
      break;
    }
    case JobKind::FactoryDiff: {
      if (!t) return fail("Factory comparison", FAB_ERR_LINK);
      auto res = std::make_shared<DiffResult>();
      report_factory_diff(*t, job.vin, job.year, job.dbRows, job.dbCount,
                          [](int pct, const char* txt) { post_progress(pct, txt, nullptr); }, *res);
      finish([res]() {
        if (!res->ok) { ui_toast(res->error.c_str(), true); return; }
        g_app.diff = res;
        snprintf(g_app.lastReportPath, sizeof(g_app.lastReportPath), "%s", res->reportPath.c_str());
        char m[96];
        snprintf(m, sizeof(m), "%d line%s differ from factory", (int)res->lines.size(), res->lines.size() == 1 ? "" : "s");
        ui_toast(m, false);
      });
      break;
    }
    case JobKind::HealthReport: {
      if (!t) return fail("Health report", FAB_ERR_LINK);
      auto res = std::make_shared<HealthResult>();
      report_health(*t, job.vin, job.vehicle, job.battery,
                    [](int pct, const char* txt) { post_progress(pct, txt, nullptr); }, *res);
      finish([res]() {
        if (!res->ok) { ui_toast(res->error.c_str(), true); return; }
        snprintf(g_app.healthSummary, sizeof(g_app.healthSummary), "%s", res->summary.c_str());
        snprintf(g_app.lastReportPath, sizeof(g_app.lastReportPath), "%s", res->reportPath.c_str());
        ui_toast(("Report saved: " + res->summary).c_str(), !res->odoAgree || res->faults > 0);
      });
      break;
    }
    case JobKind::FwCheck: {
      FwManifest m;
      char err[96] = "";
      if (job.modeOn) {   // silent background auto-update check (app_auto_update_tick)
        if (!plat_fw_check(&m, err, sizeof(err))) { LOGW("FW", "auto-check: %s", err); break; }
        LOGI("FW", "auto-check: latest " DEV_NAME " %d (running %d)", m.tabletBuild, FW_BUILD);
        plat_post_ui([m]() {
          g_app.fw = m;
          g_app.fwChecked = true;
          if (m.tabletBuild > FW_BUILD && !g_app.busy && g_app.linkStatus != LinkStatus::Connected) {
            ui_toast("New " DEV_NAME " firmware - installing automatically");
            app_fw_update_tablet();
          }
        });
        break;
      }
      if (!plat_fw_check(&m, err, sizeof(err))) {
        std::string e = err;
        finish([e]() { snprintf(g_app.fwMsg, sizeof(g_app.fwMsg), "%s", e.c_str()); ui_toast(e.c_str(), true); });
        break;
      }
      finish([m]() {
        g_app.fw = m;
        g_app.fwChecked = true;
        const bool tNew = m.tabletBuild > FW_BUILD;
        snprintf(g_app.fwMsg, sizeof(g_app.fwMsg), "Latest: " DEV_NAME " build %d, dongle v%s  (published %s, %s)",
                 m.tabletBuild, m.dongleVersion, m.date, m.commit);
        ui_toast(tNew ? DEV_NAME_CAP " update available" : DEV_NAME_CAP " is up to date");
      });
      break;
    }
    case JobKind::FwUpdateTablet: {
      FwManifest m;
      char err[96] = "";
      // Bluetooth to the dongle shares the radio and ~40 KB of internal RAM with WiFi/TLS:
      // with it up, the download crawled (~3 KB/s), kept dropping and then could not even
      // reconnect (ESP_ERR_HTTP_CONNECT, 27 KB largest block). Drop the link first.
      if (job.link != LinkKind::None || plat_transport()) {
        post_progress(2, "Disconnecting the dongle for a fast download...", nullptr);
        LOGI("FW", "dropping the vehicle link for the download");
        plat_link_disconnect();
        plat_post_ui([]() { g_app.linkStatus = LinkStatus::Disconnected; g_app.linkKind = LinkKind::None; g_app.linkDetail[0] = 0; });
        fab_delay_ms(1500);
      }
      if (!plat_fw_check(&m, err, sizeof(err)) ||
          !plat_fw_download_tablet(m, [](int pct, const char* t) { post_progress(pct, t, nullptr); }, err, sizeof(err))) {
        std::string e = err;
        LOGE("FW", DEV_NAME " update failed: %s", err);
        finish([e]() { snprintf(g_app.fwMsg, sizeof(g_app.fwMsg), "Update failed: %s", e.c_str()); ui_toast(e.c_str(), true); });
        break;
      }
      post_progress(96, "Installing - the screen goes dark for ~10 s, then reboots", nullptr);
      plat_post_ui([]() { plat_fw_install_tablet(); });   // UI thread; reboots
      break;
    }
    case JobKind::FwUpdateDongle: {
      char txt[72] = "";
      int r = plat_dongle_fota(2, txt, sizeof(txt));
      if (r != 0) {
        std::string e = r < 0 ? std::string("Dongle did not answer (needs dongle firmware v0.45+ - flash once by USB)")
                              : std::string("Dongle: ") + txt;
        finish([e]() { snprintf(g_app.fwMsg, sizeof(g_app.fwMsg), "%s", e.c_str()); ui_toast(e.c_str(), true); });
        break;
      }
      // Follow progress through BR_STATUS until the dongle reboots into the new build.
      int lastState = 0, misses = 0;
      for (int i = 0; i < 600; i++) {               // up to ~10 min
        BridgeStatus st;
        if (plat_dongle_status(&st)) {
          misses = 0;
          lastState = st.fotaState;
          char t[64];
          if (st.fotaState == 1) snprintf(t, sizeof(t), "Dongle: checking GitHub...");
          else if (st.fotaState == 2) snprintf(t, sizeof(t), "Dongle downloading...  %u%%", st.fotaPct);
          else if (st.fotaState == 3) snprintf(t, sizeof(t), "Dongle verified - rebooting...");
          else snprintf(t, sizeof(t), "Dongle update state %u", st.fotaState);
          post_progress(st.fotaState == 2 ? st.fotaPct : (st.fotaState == 3 ? 100 : 2), t, nullptr);
          if (st.fotaState == 4) break;
        } else if (++misses >= 4) {
          break;                                     // link gone: normally the reboot
        }
        fab_delay_ms(1000);
      }
      const bool ok = lastState == 3 || (lastState == 2 && misses >= 4);
      finish([ok]() {
        snprintf(g_app.fwMsg, sizeof(g_app.fwMsg), ok ? "Dongle updated and rebooted - reconnect on the Link tab"
                                                      : "Dongle update failed - see the dongle's screen or web page");
        ui_toast(g_app.fwMsg, !ok);
      });
      break;
    }
    case JobKind::DongleStatus: {
      BridgeStatus st;
      bool ok = plat_dongle_status(&st);
      plat_post_ui([ok, st]() {           // silent: doesn't touch busy or show toasts
        g_app.dstatPending = false;
        if (!ok) return;
        g_app.dstatKnown = true;
        g_app.dstatSupplyValid = st.supplyValid;
        g_app.dstatUsbOnly = st.usbOnly;
        g_app.dstatBattValid = st.battValid;
        g_app.dstatBus2 = st.bus2On;
        g_app.dstatSupplyV = st.supplyV;
        g_app.dstatBattV = st.battV;
        g_app.dstatBus2Kbps = st.bus2Kbps;
        g_app.dstatBus2Mods = st.bus2Mods;
        g_app.dstatMs = fab_millis();
        g_app.dongleBench = st.bench;
        g_app.dongleBenchKnown = true;
        g_app.dstatFotaState = st.fotaState;
        g_app.dstatFotaPct = st.fotaPct;
      });
      break;
    }
    case JobKind::SetDongleMode: {
      bool res = false;
      uint8_t reason = 0, hits = 0;
      if (!plat_dongle_bench_mode(job.modeOn, true, &res, &reason, &hits)) return fail("Dongle mode", FAB_ERR_LINK);
      finish([res, reason, hits, job]() {
        g_app.dongleBench = res;
        g_app.dongleBenchKnown = true;
        if (job.modeOn && !res && reason == 2) {
          ui_toast("BLOCKED: the dongle's motion sensor feels the vehicle moving. "
                   "Bench sim can't run in a moving car - test on the bench, powered externally.", true);
        } else if (job.modeOn && !res && reason == 1) {
          char m[160];
          snprintf(m, sizeof(m),
                   "BLOCKED: the dongle sees a live vehicle (%d of its sim frames are already on the bus). "
                   "Bench sim can't run plugged into a car - unplug from the OBD port and power the dongle externally.",
                   hits);
          ui_toast(m, true);
        } else {
          ui_toast(res ? "Dongle: BENCH SIM broadcast ON (bench only!)"
                       : "Dongle: VEHICLE-SAFE (passive)", res);
        }
      });
      break;
    }
    case JobKind::NetworkProbe: {
      // Automated diagnostic battery to crack gateway routing / unreachable modules.
      // Every request below is auto-traced (uds_set_trace -> log) with its raw bytes;
      // the PROBE lines add readable context. Saved to SD at the end so it survives a
      // reboot and can be read back in the house.
      if (!t) return fail("Network probe", FAB_ERR_LINK);
      uint8_t buf[64];
      LOGI("PROBE", "==== network probe start (fw build in /stat) ====");
      LOGI("PROBE", "Tip: run with ignition in RUN so sub-bus modules are awake.");

      // Phase 1 - direct tester-present to every known module (baseline reachability).
      LOGI("PROBE", "-- phase 1: direct tester-present (3E 00) --");
      for (int i = 0; i < kModuleDefCount; i++) {
        post_progress(5 + i * 35 / kModuleDefCount, "Probe: direct reachability...", nullptr);
        UdsReply r = uds_tester_present(*t, kModuleDefs[i].addr, 150);
        LOGI("PROBE", "direct %03X %-5s -> %s", kModuleDefs[i].addr, kModuleDefs[i].tag,
             r.ok() ? "OK" : (r.len == FAB_ERR_NRC ? "NRC" : "no-response"));
      }

      // Phase 2 - functional wake (10 03 then 3E on 7DF), then re-probe. Tests whether a
      // broadcast session wakes/opens sub-bus modules behind the gateway.
      LOGI("PROBE", "-- phase 2: functional wake 7DF then re-probe --");
      { uint8_t s[2] = {0x10, 0x03}; t->request(0x7DF, 0x7E8, s, 2, buf, sizeof(buf), 300); }
      { uint8_t s[2] = {0x3E, 0x00}; t->request(0x7DF, 0x7E8, s, 2, buf, sizeof(buf), 300); }
      for (int i = 0; i < kModuleDefCount; i++) {
        post_progress(40 + i * 35 / kModuleDefCount, "Probe: after functional wake...", nullptr);
        UdsReply r = uds_tester_present(*t, kModuleDefs[i].addr, 150);
        LOGI("PROBE", "wake   %03X %-5s -> %s", kModuleDefs[i].addr, kModuleDefs[i].tag,
             r.ok() ? "OK" : (r.len == FAB_ERR_NRC ? "NRC" : "no-response"));
      }

      // Phase 3 - gateway (716) interrogation, then retry the cluster (720) to see if
      // addressing/opening the gateway enables routing to its sub-bus.
      LOGI("PROBE", "-- phase 3: gateway 716 + cluster 720 retry --");
      post_progress(78, "Probe: gateway...", nullptr);
      uds_tester_present(*t, 0x716, 300);
      uds_session(*t, 0x716, 0x03);
      uds_tester_present(*t, 0x720, 300);
      uds_read_did(*t, 0x716, 0xF190, buf, sizeof(buf), 400);  // gateway VIN/ident, if any

      // Phase 4 - targeted reads we care about (raw bytes captured by the trace).
      LOGI("PROBE", "-- phase 4: VIN + odometer DIDs --");
      post_progress(88, "Probe: VIN + odometer...", nullptr);
      uds_read_did(*t, 0x7E0, 0xF190, buf, sizeof(buf), 600);  // VIN @ PCM
      uds_read_did(*t, 0x726, 0xF190, buf, sizeof(buf), 600);  // VIN @ BCM
      uds_read_did(*t, 0x720, 0x404C, buf, sizeof(buf), 600);  // odometer (C2)
      uds_read_did(*t, 0x720, 0x1E00, buf, sizeof(buf), 600);  // odometer (CGEA)
      uds_read_did(*t, 0x7E0, FAB_DID_TOTAL_DISTANCE, buf, sizeof(buf), 600);  // total distance @ PCM
      uds_read_did(*t, 0x726, FAB_DID_TOTAL_DISTANCE, buf, sizeof(buf), 600);  // total distance @ BCM

      LOGI("PROBE", "==== network probe done ====");
      char path[64] = "";
      bool saved = plat_save_log_sd(path, sizeof(path));
      std::string p = path;
      finish([saved, p]() {
        if (saved) { std::string m = "Probe saved to " + p; ui_toast(m.c_str()); }
        else ui_toast("Probe done (SD save failed - pull /log instead)", true);
      });
      break;
    }
    case JobKind::VinOnline: {
      VehicleId id;
      char err[64] = "";
      post_progress(30, "Asking NHTSA vPIC...", nullptr);
      bool ok = plat_vin_online(job.vin, id, err, sizeof(err));
      std::string e = err;
      finish([ok, id, e]() {
        if (!ok) { ui_toast(e.empty() ? "Online lookup failed" : e.c_str(), true); return; }
        VehicleId merged = id;
        const ModelDef* def = vehicle_find(merged.make, merged.model, merged.year);
        merged.arch = def ? def->arch : g_app.veh.arch;
        g_app.veh = merged;
        ui_toast("Vehicle details updated from NHTSA");
      });
      break;
    }
  }
}
