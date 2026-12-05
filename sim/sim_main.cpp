// Host simulator: runs the real UI and application code against a simulated car
// and writes screenshots (PPM) of a scripted walk-through.
//   sim/run_sim.sh <outdir> [real .abt files to load into the simulated car]
#include "../src/app/app.h"
#include "../src/app/ab_explain.h"
#include "../src/ui/ui.h"
#include "../src/ui/ui_internal.h"
#include "bridge.h"
#include "fab_platform.h"
#include "fake_ecu.h"
#include "lvgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

#ifdef SIM_EMBED
#define W 320
#define H 170
uint32_t sim_millis();
#else
#define W 800
#define H 480
#endif
static lv_color_t s_fb[W * H];
static uint32_t s_tick = 0;
extern "C" uint32_t fab_lv_tick(void) { return s_tick; }
uint32_t sim_millis() { return s_tick; }

static FakeCar s_car;
static IsoTpUds s_uds(s_car);
static bool s_linked = false;
static std::string s_outdir = ".";
static std::vector<std::string> s_saved;
static bool g_noToast = true;  // wait for toasts to expire before each screenshot

// ---- platform hooks ----
IUdsTransport* plat_transport() { return s_linked ? &s_uds : nullptr; }
bool plat_link_connect(LinkKind kind, uint16_t kbps, char* detail, size_t cap) {
  s_linked = true;
  snprintf(detail, cap, "%s, %d kbit/s", kind == LinkKind::Demo ? "Simulated vehicle" : "Simulator link", kbps);
  return true;
}
void plat_link_disconnect() { s_linked = false; }
void plat_enqueue(const Job& job) {
  if (job.kind == JobKind::LiveData) { g_app.liveActive = false; return; }  // host sim runs jobs
  app_run_job(job);                                                         // synchronously; no live loop
}
void plat_post_ui(std::function<void()> fn) { fn(); }
bool plat_save_file(const char* name, const char* text, size_t len, char* pathOut, size_t cap) {
  std::string path = s_outdir + "/" + name + ".abt";
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) return false;
  fwrite(text, 1, len, f);
  fclose(f);
  snprintf(pathOut, cap, "/backup/%s.abt", name);
  s_saved.push_back(path);
  return true;
}
char* plat_read_file(const char* path) {
  std::string p = strncmp(path, "/db/", 4) == 0 ? std::string("data") + path : std::string(path);
  FILE* f = fopen(p.c_str(), "rb");
  if (!f) return nullptr;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  char* b = (char*)malloc(n + 1);
  if (fread(b, 1, n, f) != (size_t)n) n = 0;
  b[n] = 0;
  fclose(f);
  return b;
}
int plat_list_backups(uint16_t, char* out, size_t cap) {
  size_t o = 0;
  out[0] = 0;
  for (auto& s : s_saved) o += snprintf(out + o, cap - o, "%s%s", o ? "\n" : "", s.c_str());
  return (int)s_saved.size();
}
bool plat_vin_online(const char*, VehicleId&, char* err, size_t cap) { snprintf(err, cap, "No internet in the simulator"); return false; }
void plat_inhibit_sleep(bool) {}
bool plat_save_log_sd(char* pathOut, size_t cap) { if (pathOut && cap) pathOut[0] = 0; return false; }
bool plat_dongle_bench_mode(bool, bool, bool*, uint8_t*, uint8_t*) { return false; }
bool plat_dongle_status(BridgeStatus*) { return false; }
bool plat_sd_exists(const char*) { return false; }
bool plat_dongle_batt(uint8_t, BridgeBatt*) { return false; }
bool plat_write_sd(const char*, const char*, size_t) { return false; }
bool plat_append_sd(const char*, const char*, size_t) { return false; }
int plat_list_sd(const char*, const char*, char* out, size_t cap) { if (cap) out[0] = 0; return 0; }
bool plat_time_str(char* out, size_t cap) { snprintf(out, cap, "2026-12-02 18:30"); return true; }
bool plat_flag_get(const char*, bool def) { return def; }
void plat_flag_set(const char*, bool) {}
bool plat_kv_get(const char*, char*, size_t) { return false; }
void plat_kv_set(const char*, const char*) {}
bool plat_fw_check(FwManifest*, char* err, size_t cap) { snprintf(err, cap, "simulator"); return false; }
bool plat_fw_download_tablet(const FwManifest&, void (*)(int, const char*), char* err, size_t cap) { snprintf(err, cap, "simulator"); return false; }
void plat_fw_install_tablet() {}
int plat_dongle_fota(uint8_t, char*, size_t) { return -1; }
BridgeClient* plat_dongle_bridge() { return nullptr; }
const char* plat_dongle_fw() { return ""; }
void plat_wifi_info(WifiInfo* w) { snprintf(w->mode, sizeof(w->mode), "Station"); w->connected = true; snprintf(w->ssid, sizeof(w->ssid), "WestleaHouseW6");
  snprintf(w->ip, sizeof(w->ip), "10.10.107.246"); snprintf(w->mask, sizeof(w->mask), "255.255.255.0"); snprintf(w->gateway, sizeof(w->gateway), "10.10.107.1");
  snprintf(w->dns1, sizeof(w->dns1), "10.10.107.1"); snprintf(w->dns2, sizeof(w->dns2), "0.0.0.0"); snprintf(w->mac, sizeof(w->mac), "34:85:18:AA:BB:CC");
  snprintf(w->bssid, sizeof(w->bssid), "60:22:32:11:22:33"); snprintf(w->hostname, sizeof(w->hostname), "fab-tablet"); w->rssi = -61; w->channel = 6; w->txPowerDbm = 15; }
bool plat_bt_info(char* o, size_t oc, char* p, size_t pc, int* r, int* m) { snprintf(o, oc, "34:85:18:AA:BB:CE"); snprintf(p, pc, "e0:5a:1b:22:33:44"); *r = -58; *m = 247; return true; }
#ifndef _MSC_VER
void dbg_crumb(uint32_t) {}
#endif
void plat_fota_start() { ui_toast("FOTA hotspot would start on the tablet", false); }
void plat_sd_status(char* out, size_t cap) { snprintf(out, cap, "Simulated card - 2 themes from /themes"); }
bool plat_sd_present() { return false; }  // sim uses the bundled internal databases
int plat_wifi_scan(char* out, size_t cap) { snprintf(out, cap, "HomeNet\nShopFloor\nTinkerHaus-5G"); return 3; }
const char* plat_ota_ip() { return ""; }
const char* plat_wifi_status() { return ""; }
int plat_wifi_level() { return -1; }
int plat_setup_version() { return 999; }  // never show the wizard in the sim
void plat_setup_mark_done() {}
void plat_load_sd_extras() {
  // Demo SD themes so the gallery shows the card-loaded path.
  ui_theme_add_json("{\"name\":\"Nardo\",\"group\":\"SD Card\",\"dark\":true,"
    "\"bg\":\"17181A\",\"surf\":\"202225\",\"surf2\":\"2C2F33\",\"text\":\"EDEEF0\",\"text2\":\"9A9EA4\","
    "\"border\":\"34373C\",\"accent\":\"9AA0A6\",\"accentSoft\":\"2A2D31\",\"danger\":\"E5324B\",\"dangerSoft\":\"331620\",\"onAccent\":\"141518\"}");
  ui_theme_add_json("{\"name\":\"Lime Night\",\"group\":\"SD Card\",\"dark\":true,"
    "\"bg\":\"0D1110\",\"surf\":\"141A18\",\"surf2\":\"1E2622\",\"text\":\"EAF3EE\",\"text2\":\"8DA69A\","
    "\"border\":\"26322C\",\"accent\":\"9BE600\",\"accentSoft\":\"1C2A12\",\"danger\":\"E5324B\",\"dangerSoft\":\"331620\",\"onAccent\":\"0D1110\"}");
}
void plat_settings_changed() {
  static const lv_disp_rot_t rots[] = {LV_DISP_ROT_NONE, LV_DISP_ROT_90, LV_DISP_ROT_180, LV_DISP_ROT_270};
  lv_disp_set_rotation(lv_disp_get_default(), rots[g_app.set.rotation & 3]);
}
void plat_wifi_apply() {}
void plat_wifi_profiles_load() {}
void plat_wifi_profiles_save() {}

// ---- display ----
static void flush_cb(lv_disp_drv_t* drv, const lv_area_t* a, lv_color_t* px) {
  for (int y = a->y1; y <= a->y2; y++)
    for (int x = a->x1; x <= a->x2; x++) s_fb[y * W + x] = *px++;
  lv_disp_flush_ready(drv);
}

static void pump(int ms) {
  for (int i = 0; i < ms; i += 5) {
    s_tick += 5;
    lv_timer_handler();
  }
}

// Writes the framebuffer as the user would see it (un-rotated back to upright).
static void shot(const char* name) {
  pump(g_noToast ? 6500 : 400);
  lv_obj_invalidate(lv_scr_act());
  lv_refr_now(NULL);
  int rot = g_app.set.rotation & 3;
  int ow = (rot & 1) ? H : W, oh = (rot & 1) ? W : H;
  std::string path = s_outdir + "/" + name + ".ppm";
  FILE* f = fopen(path.c_str(), "wb");
  fprintf(f, "P6\n%d %d\n255\n", ow, oh);
  for (int y = 0; y < oh; y++)
    for (int x = 0; x < ow; x++) {
      int px, py;  // physical panel coordinates of logical pixel (x, y)
      switch (rot) {
        case 1: px = y; py = H - 1 - x; break;
        case 2: px = W - 1 - x; py = H - 1 - y; break;
        case 3: px = W - 1 - y; py = x; break;
        default: px = x; py = y;
      }
      lv_color32_t c;
      c.full = lv_color_to32(s_fb[py * W + px]);
      fputc(c.ch.red, f); fputc(c.ch.green, f); fputc(c.ch.blue, f);
    }
  fclose(f);
  printf("  wrote %s (%dx%d)\n", path.c_str(), ow, oh);
}

// Finds a visible label containing `text` and clicks its nearest clickable ancestor.
static lv_obj_t* find_label(lv_obj_t* root, const char* text) {
  if (lv_obj_has_flag(root, LV_OBJ_FLAG_HIDDEN)) return nullptr;
  if (lv_obj_check_type(root, &lv_label_class) && strstr(lv_label_get_text(root), text)) return root;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(root); i++) {
    lv_obj_t* r = find_label(lv_obj_get_child(root, i), text);
    if (r) return r;
  }
  return nullptr;
}
static bool click(const char* text) {
  lv_obj_t* l = find_label(lv_layer_top(), text);
  if (!l) l = find_label(lv_scr_act(), text);
  if (!l) { printf("  !! no widget with text '%s'\n", text); return false; }
  lv_obj_t* o = l;
  while (o && !lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) o = lv_obj_get_parent(o);
  if (!o) return false;
  lv_event_send(o, LV_EVENT_CLICKED, nullptr);
  pump(100);
  return true;
}

static void load_abt_into_car(const char* path) {
  char* text = plat_read_file(path);
  if (!text) return;
  AbModule* m = new AbModule();
  if (ab_import(text, *m, false) > 0) {
    FakeEcu* e = s_car.find(m->addr);
    if (e) {
      for (auto it = e->dids.begin(); it != e->dids.end();) it = ((it->first & 0xFF00) == 0xDE00) ? e->dids.erase(it) : std::next(it);
      for (int i = 0; i < m->count; i++)
        e->dids[ab_did_for_block(m->blocks[i].block)] = std::vector<uint8_t>(m->blocks[i].data, m->blocks[i].data + m->blocks[i].len);
      printf("  simulated %03X now holds %d blocks from %s\n", m->addr, m->count, path);
    }
  }
  delete m;
  free(text);
}

#ifdef SIM_EMBED
#include "../src/app/autofix.h"
#include "../src/embed/tpms_radio.h"
static void scroll_to(const char* text) {   // focus the row so it scrolls into view, like turning the knob
  lv_obj_t* l = find_label(lv_scr_act(), text);
  lv_obj_t* o = l;
  while (o && !lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) o = lv_obj_get_parent(o);
  if (o) { lv_group_focus_obj(o); lv_obj_scroll_to_view(o, LV_ANIM_OFF); }
}
void ui_side_key();
static int embed_script() {
  g_noToast = true;
  ui_init();
  shot("e01_home");
  click("Set up WiFi"); shot("e01b_wifi_setup");
  ui_side_key(); pump(100);
  click("Connect to dongle");
  app_request(JobKind::Connect, LinkKind::Demo);
  app_request(JobKind::ReadVin);
  ui_refresh();
  shot("e02_home_connected");
  click("Vehicle"); shot("e03_vehicle");
  click("Back");
  app_request(JobKind::Scan);
  click("Modules"); shot("e04_modules");
  scroll_to("IPC"); click("IPC"); shot("e05_module");
  click("Back"); click("Back");
  app_request(JobKind::ScanDtcs);
  click("Trouble codes"); shot("e06_dtcs");
  click("Back");
  click("Auto-Fix"); click("Parking sensors"); app_autofix(0, false); ui_refresh(); shot("e07_autofix_check");
  click("Back"); click("Back");
  scroll_to("TPMS on"); click("TPMS on"); app_autofix(autofix_find("TPMS OFF"), false); ui_refresh(); shot("e08_tpms");
  click("TPMS OFF"); shot("e09_confirm");
  click("Cancel"); click("Back");
  scroll_to("Live gauges"); click("Live gauges");
  g_app.live.rpm = 2450; g_app.live.speedKph = 72; g_app.live.coolantC = 91; g_app.live.mapKpa = 168; g_app.live.baroKpa = 99;
  g_app.live.throttlePct = 38; g_app.live.ecuVolts = 14.2f; ui_live_update(); shot("e10_gauges");
  click("Back");
  scroll_to("Settings"); click("Settings"); shot("e11_settings");
  scroll_to("Knob"); click("Knob"); shot("e12_knob");
  click("Calibrate"); shot("e13_knob_cal");
  ui_side_key(); pump(100);
  click("Knob test"); shot("e14_knob_test");
  ui_side_key(); pump(100); ui_side_key(); pump(100);
  scroll_to("Theme"); click("Theme"); shot("e15_themes");
  click("Ford Blue"); pump(200); shot("e16_theme_blue");
  click("Colour test"); shot("e17_color_test");
  ui_side_key(); pump(100);
  scroll_to("Mono Light"); click("Mono Light"); pump(200); shot("e18_theme_light");
  ui_side_key(); pump(100); ui_side_key(); pump(100); shot("e19_home_light");
  // Switch back to Gold Dark and exercise the new CC1101 TPMS Radio screens!
  scroll_to("Settings"); click("Settings"); scroll_to("Theme"); click("Theme"); click("Gold Dark"); pump(200);
  ui_side_key(); pump(100); ui_side_key(); pump(100);
  scroll_to("Tools"); click("Tools"); shot("e20a_tools");
  scroll_to("Odometer"); click("Odometer"); app_request(JobKind::ReadOdo); ui_refresh(); shot("e26_odometer");
  click("Program"); shot("e27_odo_edit");
  ui_side_key(); pump(100); ui_side_key(); pump(100);
  scroll_to("TPMS Sensors");
  click("TPMS Sensors"); shot("e20_tpms_rf_empty");
  tpms_inject_demo_tires(); pump(200); shot("e21_tpms_rf_4tires");
  scroll_to("Learn 4 tires"); click("Learn 4 tires"); shot("e22_tpms_learn");
  ui_side_key(); pump(100);
  scroll_to("Heard list"); click("Heard list"); shot("e23_tpms_heard");
  click("0A3F91C1"); shot("e24_tpms_sensor_detail");
  ui_side_key(); pump(100); ui_side_key(); pump(100);
  scroll_to("RF status"); click("RF status"); shot("e25_tpms_diag");
  ui_side_key(); pump(100);
  scroll_to("RF sniffer"); click("RF sniffer"); shot("e26_tpms_sniff");
  ui_side_key(); pump(100);
  // As-built editor (knob): BCM from the demo car
  for (int k = 0; k < 6; k++) { ui_side_key(); pump(100); }
  scroll_to("Modules"); click("Modules");
  { int bcm = -1; for (int k = 0; k < g_app.moduleCount; k++) if (g_app.modules[k].addr == 0x726) bcm = k;
    app_select_module(bcm); }
  scroll_to("BCM"); click("BCM"); app_request(JobKind::ReadAb); ui_refresh(); shot("e30_module_editor");
  click("Settings by name"); shot("e31_ab_categories");
  click("Alarms"); shot("e32_ab_settings");
  click("Crash Enable"); shot("e33_ab_setting");
  click("Explain this setting"); shot("e34_ab_explain");
  ui_side_key(); pump(100);
  click("Disabled"); pump(200); shot("e35_ab_after_change");
  ui_side_key(); pump(100); ui_side_key(); pump(100); shot("e36_module_dirty");
  click("Edit digits by line"); shot("e37_ab_lines");
  click("01-01"); shot("e38_ab_digits");
  { lv_obj_t* f = lv_group_get_focused(lv_group_get_default()); (void)f; }
  for (int k = 0; k < 8; k++) { ui_side_key(); pump(100); }
  scroll_to("Tools"); click("Tools"); click("Car controls"); shot("e40_controls");
  click("Learn mode"); scroll_to("Volume +"); click("Volume +"); shot("e41_ctrl_slot");
  click("Learn now"); pump(100); shot("e42_ctrl_learned");
  ui_side_key(); pump(100); click("Learn mode"); click("Emulation"); scroll_to("Volume +"); shot("e43_controls_on");
  for (int k=0;k<8;k++){ ui_side_key(); pump(80);} scroll_to("Tools"); click("Tools");
  scroll_to("Privacy"); click("Privacy / Ford tracking"); shot("e44_privacy_read");
  { int tcu=-1; for (int i=0;i<g_app.moduleCount;i++) if (g_app.modules[i].addr==0x754) tcu=i;
    if (tcu>=0){ app_select_module(tcu); app_request(JobKind::ReadAb);} } ui_refresh(); shot("e45_privacy_list");
  return 0;
}
#endif

int main(int argc, char** argv) {
  if (argc > 1) s_outdir = argv[1];
  const char* vin = argc > 2 ? argv[2] : "3FA6P0VP8HR345192";
  fake_car_build_demo(s_car, vin);
  for (int i = 3; i < argc; i++) load_abt_into_car(argv[i]);

  lv_init();
  static lv_disp_draw_buf_t db;
  static lv_color_t buf[W * 60];
  lv_disp_draw_buf_init(&db, buf, nullptr, W * 60);
  static lv_disp_drv_t drv;
  lv_disp_drv_init(&drv);
  drv.hor_res = W;
  drv.ver_res = H;
  drv.flush_cb = flush_cb;
  drv.draw_buf = &db;
  drv.sw_rotate = 1;
  lv_disp_drv_register(&drv);

  app_init();
#ifdef SIM_EMBED
  return embed_script();
#endif
  ui_init();
  printf("%d feature databases indexed\n", g_app.dbCount);

  // Boot sequence stills
  ui_boot_draw_logo();     shot("00a_boot_logo");
  ui_boot_draw_splash(100); shot("00b_boot_splash");
  ui_rebuild();

  shot("01_vehicle_empty");
  g_app.page = Page::Link;
  ui_refresh();
  shot("02_link");
  app_request(JobKind::Connect, LinkKind::Demo);
  g_app.page = Page::Vehicle;
  app_request(JobKind::ReadVin);
  shot("03_vehicle_identified");
  click("Enter VIN");
  shot("04_vin_entry");
  ui_rebuild();  // closes the dialog
  click("Select manually");
  shot("05_manual_select");
  click("Cancel");

  g_app.page = Page::Modules;
  app_request(JobKind::Scan);
  shot("06_modules");
  click("Body Control Module");
  if (g_app.pendingModule >= 0) {   // the firmware's loop() does this step
    app_select_module(g_app.pendingModule);
    g_app.pendingModule = -1;
    g_app.page = Page::AsBuilt;
    app_request(JobKind::ReadAb);
    ui_rebuild();
  }
  shot("07_asbuilt_bcm");

  // change the first feature of the selected line through the real value dialog
  if (g_db.loaded() && !g_db.features().empty()) {
    const AbFeature& f = g_db.features()[0];
    printf("  first feature: %s @ block %d line %d\n", f.title, f.block, f.line);
    click(ab_plain_title(f.title).c_str());
    shot("08_value_picker");
    if (f.valCount > 1) {
      AbBlock* b = g_app.ab.find(f.block);
      const char* cur = g_db.currentLabel(f, *b);
      for (int i = 0; i < f.valCount; i++)
        if (!cur || strcmp(g_db.value(f, i).label, cur)) { click(g_db.value(f, i).label); break; }
    }
  }
  shot("09_asbuilt_changed");
  click("Edit digits");
  shot("10_digit_edit");
  click("Done");
  click("Write 1 block");
  shot("11_write_confirm");
  click("Write to module");
  shot("12_after_write");
  printf("  pending after write: %d, backups saved: %d\n", g_app.ab.dirtyCount(), (int)s_saved.size());

  // dark theme + portrait
  g_app.set.dark = true;
  ui_rebuild();
  shot("13_asbuilt_dark");
  g_app.page = Page::Settings;
  ui_rebuild();
  shot("14_settings_dark");
  g_app.set.autoRotate = false;
  g_app.set.rotation = 1;
  plat_settings_changed();
  g_app.page = Page::AsBuilt;
  ui_rebuild();
  shot("15_asbuilt_portrait_dark");
  g_app.set.dark = false;
  g_app.page = Page::Vehicle;
  ui_rebuild();
  shot("16_vehicle_portrait");
  g_app.page = Page::Modules;
  ui_rebuild();
  shot("17_modules_portrait");
  g_app.page = Page::Settings;
  ui_rebuild();
  shot("18_settings_portrait");
  // Theme gallery: open picker, then apply a few brand palettes.
  g_app.set.themeId = 1; g_app.set.autoRotate = true; g_app.set.rotation = 0;
  g_app.page = Page::Settings; ui_rebuild();
  ui_open_theme_picker(); shot("19_theme_picker");
  struct { int id; const char* nm; Page pg; } picks[] = {
    {2,"20_mclaren_papaya",Page::AsBuilt},{3,"21_ford_perf_blue",Page::Modules},
    {5,"22_bmw_msport",Page::Vehicle},{7,"23_carbon",Page::Settings},
    {8,"24_sd_nardo",Page::Modules},{9,"25_sd_lime",Page::Settings}};
  for (auto& pk : picks) { g_app.set.themeId=pk.id; g_app.set.dark=ui_theme_dark(pk.id); g_app.page=pk.pg; ui_rebuild(); shot(pk.nm); }

  // New tools: Auto-Fix + Factory Restore (sample results).
  ui_modal_close();
  g_app.set.themeId = 1; g_app.set.dark = ui_theme_dark(1);
  g_app.set.autoRotate = false; g_app.set.rotation = 0;   // the tablet UI is landscape
  plat_settings_changed();
  g_app.page = Page::Tools; g_app.toolSel = -1; ui_rebuild(); shot("26_tools_list");
  g_app.toolSel = 15;
  g_app.fixReport = std::make_shared<std::string>(
      "AUTO-FIX: Parking sensors (beeps + display)\nMode: CHECK ONLY\n\n== IPC (720) ==\n  Cluster software JS7T-14C026-AJA (2018+ digital-cluster layout)\n"
      "FIX  Cluster: front AND rear park aid enabled\n       digit 1: 2 -> 3\n       720-02-02 2A80 FFD4\n    -> 720-02-02 3A80 FFE4\n\n"
      "== APIM (7D0) ==\nFIX  SYNC: Sony DSP amplifier enabled (park aid tones play through it)\n       digit 1: 2 -> A (factory value)\n"
      "OK   SYNC: parking sensor display enabled\n\n== PAM (736) ==\nOK   Parking aid module back to factory configuration - matches factory\n");
  snprintf(g_app.fixSummary, sizeof(g_app.fixSummary), "4 settings wrong - tap Fix it");
  g_app.fixPending = 4;
  ui_rebuild(); shot("27_autofix");
  g_app.toolSel = 16;
  g_app.frVinOk = true;
  snprintf(g_app.frMsg, sizeof(g_app.frMsg), "VIN 3FA6P0VP8HR345192 matches the factory file. 2 modules to restore, some skipped (tap to include)");
  g_app.frPlan = std::make_shared<std::vector<FrModule>>();
  { FrModule a; a.addr=0x720; a.tag="IPC"; a.name="Instrument Panel Cluster"; a.forceable=true; a.reason="11 of 14 lines differ - looks like a swapped/converted module. Skipped unless you include it."; g_app.frPlan->push_back(a); }
  { FrModule a; a.addr=0x7D0; a.tag="APIM"; a.name="SYNC Accessory Protocol Interface"; a.include=true; a.forceable=true; a.reason="3 of 15 lines will go back to factory"; g_app.frPlan->push_back(a); }
  { FrModule a; a.addr=0x736; a.tag="PAM"; a.name="Parking Aid Module"; a.reason="Already factory"; g_app.frPlan->push_back(a); }
  ui_rebuild(); shot("28_factory_restore");
  g_app.toolSel = 17;
  g_app.fixSel = autofix_find("TPMS OFF"); g_app.fixLastApply = false; g_app.fixPending = 4;
  g_app.fixReport = std::make_shared<std::string>("AUTO-FIX: TPMS OFF\nMode: CHECK ONLY\n\n== BCM (726) ==\nFIX  BCM: tire pressure monitoring OFF\n       digit 2: 1 -> 0\n");
  ui_rebuild(); shot("29_tpms_toggle");
  // Car controls: empty, learn two buttons on the demo car, emulation on.
  g_app.toolSel = 18; ui_rebuild(); shot("30_controls_empty");
  click("Learn buttons"); shot("31_controls_learn_mode");
  app_ctrl_learn(ctrl_slot_index("vol_up")); app_ctrl_learn(ctrl_slot_index("temp_up")); app_ctrl_learn(ctrl_slot_index("menu_ok"));
  ui_rebuild(); shot("32_controls_learned");
  click("Done learning"); click("Turn emulation on"); app_ctrl_press(ctrl_slot_index("vol_up")); ui_rebuild(); shot("33_controls_on");
  // Privacy / Ford tracking tool
  g_app.toolSel = -1; ui_rebuild();
  g_app.toolSel = 19; ui_rebuild(); shot("34_privacy_intro");
  { int tcu=-1; for (int i=0;i<g_app.moduleCount;i++) if (g_app.modules[i].addr==0x754) tcu=i;
    if (tcu>=0){ app_select_module(tcu); app_request(JobKind::ReadAb); } }
  ui_rebuild(); shot("35_privacy_list");

  return 0;
}
