// T-Embed user interface: 320x170, driven entirely by the knob (turn = move, press = select)
// and the side key (Back). Every screen is a vertical menu of rows; value rows (brightness,
// sleep...) enter an edit mode where the knob changes the value and a press confirms.
// Same app layer as the tablet: every job, report and fix is shared code.
#include "../app/app.h"
#include "../app/autofix.h"
#include "../app/ab_explain.h"
#include "../app/fab_log.h"
#include "../app/reports.h"
#include "../embed/embed.h"
#include "../embed/encoder.h"
#include "../embed/board_tembed.h"
#include "../embed/tpms_radio.h"
#include "../tablet/hal.h"
#include "../tablet/ota.h"
#include <Preferences.h>
#include "../ui/ui.h"
#include "ford_part.h"
#include "lvgl.h"
#include "uds.h"
#include <Arduino.h>
#include <functional>
#include <string>
#include <vector>

// ------------------------------------------------------------------ look
// Themes: every colour on screen comes from the active palette (Settings > Theme).
struct EPal { const char* name; uint32_t bg, panel, focus, accent, text, dim, red, green, blue, bar; };
static const EPal kThemes[] = {
    {"Gold Dark",   0x0B0B0D, 0x17171B, 0x2A2614, 0xD4AF37, 0xEDEDED, 0x8A8A90, 0xE5484D, 0x3CCB7F, 0x4EA1FF, 0x000000},
    {"Ford Blue",   0x07101F, 0x0F1D33, 0x14325A, 0x4EA1FF, 0xEAF2FF, 0x8193AE, 0xFF5A5F, 0x3CCB7F, 0x9CC8FF, 0x020812},
    {"Red Line",    0x0E0A0A, 0x1C1313, 0x3A1414, 0xFF3B30, 0xF2E9E9, 0x9C8A8A, 0xFF6B60, 0x3CCB7F, 0x4EA1FF, 0x050303},
    {"Night Green", 0x07100B, 0x0F1D15, 0x163A22, 0x3CE07A, 0xE6F5EC, 0x7F9C8A, 0xFF5A5F, 0x3CE07A, 0x4EA1FF, 0x020704},
    {"Amber",       0x100B04, 0x1E160A, 0x3A2A0C, 0xFFB000, 0xFFF1D6, 0xA8946E, 0xFF5A3C, 0x9BE15D, 0x6FB7FF, 0x060402},
    {"Purple",      0x0D0A14, 0x1A1426, 0x2E2148, 0xB48CFF, 0xF0EAFF, 0x9488AE, 0xFF5A7A, 0x3CCB7F, 0x6FB7FF, 0x05030A},
    {"Mono Light",  0xF2F2F4, 0xFFFFFF, 0xFFF1C4, 0x9A7400, 0x111114, 0x5E5E66, 0xC8222A, 0x14894A, 0x1D63C9, 0xE3E3E8},
    {"High Contrast", 0x000000, 0x000000, 0x003A66, 0xFFFF00, 0xFFFFFF, 0xC8C8C8, 0xFF3030, 0x00FF66, 0x40A0FF, 0x000000},
};
static const int kThemeCount = (int)(sizeof(kThemes) / sizeof(kThemes[0]));
static const EPal* s_pal = &kThemes[0];
#define C_BG lv_color_hex(s_pal->bg)
#define C_PANEL lv_color_hex(s_pal->panel)
#define C_FOCUS lv_color_hex(s_pal->focus)
#define C_GOLD lv_color_hex(s_pal->accent)
#define C_TEXT lv_color_hex(s_pal->text)
#define C_DIM lv_color_hex(s_pal->dim)
#define C_RED lv_color_hex(s_pal->red)
#define C_GREEN lv_color_hex(s_pal->green)
#define C_BLUE lv_color_hex(s_pal->blue)
#define C_BAR lv_color_hex(s_pal->bar)
static const int BAR_H = 20;

enum class Scr : uint8_t {
  Home, Vehicle, Modules, Module, Dtcs, DtcMod, Tools, AutoFix, Recipe, Tpms,
  TpmsRf, TpmsLearn, TpmsHeard, TpmsSensor, TpmsDiag, TpmsSniff,
  Gauges, BattTest, Factory, Odometer, OdoEdit, Controls, CtrlSlot, Privacy,
  AbCats, AbFeats, AbFeat, AbLines, AbDigits, AbDigitVal,
  Reports, Text, Settings, Brightness, Sleep, LedLevel, Capacity, Knob, KnobTest, KnobCal, Theme, ColorTest, Wifi,
  Firmware, About, Confirm,
};
struct Frame { Scr s; int focus; int arg; };
static std::vector<Frame> s_stack;

static lv_obj_t* s_root = nullptr;
static lv_obj_t* s_bar = nullptr;
static lv_obj_t* s_title = nullptr;
static lv_obj_t* s_stat = nullptr;      // right side of the bar: link, volts, wifi, battery
static lv_obj_t* s_body = nullptr;
static lv_obj_t* s_toast = nullptr;
static lv_obj_t* s_busy = nullptr;
static lv_obj_t* s_busyLbl = nullptr;
static lv_obj_t* s_busyBar = nullptr;
static lv_group_t* s_group = nullptr;
static std::vector<std::function<void()>> s_actions;
static std::vector<lv_obj_t*> s_rows;
static uint32_t s_toastUntil = 0;
static bool s_rebuildPending = false;

// Text viewer / confirm / generic state
static std::string s_text, s_textTitle;
static std::string s_confirmText;
static std::function<void()> s_confirmYes;
static lv_obj_t* s_scroll = nullptr;      // scrollable body for text screens
static lv_obj_t* s_valueLbl = nullptr;    // live value on edit screens
static lv_obj_t* s_gauge[8] = {nullptr};
static lv_obj_t* s_tpmsTop[4] = {nullptr};
static lv_obj_t* s_tpmsSub[4] = {nullptr};
static lv_obj_t* s_tpmsVal[4] = {nullptr};
static lv_obj_t* s_tpmsTag[4] = {nullptr};
static lv_obj_t* s_tpmsTile[4] = {nullptr};
static lv_obj_t* s_tpmsScanVal = nullptr;
static lv_obj_t* s_tpmsDiagLbl = nullptr;
static lv_obj_t* s_knobLbl = nullptr;

static bool is_tpms_rf_scr(Scr sc) {
  return sc == Scr::TpmsRf || sc == Scr::TpmsLearn || sc == Scr::TpmsHeard ||
         sc == Scr::TpmsSensor || sc == Scr::TpmsDiag || sc == Scr::TpmsSniff;
}
static int s_editVal = 0;
static char s_reportList[2048];

static Frame& top() { return s_stack.back(); }

// Small numbers (brightness, LED level, battery size) live in their own NVS namespace.
static int plat_kv_get_int(const char* k, int def) {
  Preferences p;
  if (!p.begin("embed", true)) return def;
  int v = p.getInt(k, def);
  p.end();
  return v;
}
static void plat_kv_set_int(const char* k, int v) {
  Preferences p;
  if (!p.begin("embed", false)) return;
  p.putInt(k, v);
  p.end();
}
static void rebuild();
static void push(Scr s, int arg = 0) {
  if (!s_stack.empty()) {
    lv_obj_t* f = lv_group_get_focused(s_group);
    for (size_t i = 0; i < s_rows.size(); i++) if (s_rows[i] == f) top().focus = (int)i;
  }
  s_stack.push_back({s, -1, arg});
  beep(2400, 8);
  s_rebuildPending = true;   // never delete the clicked row inside its own event; ui_tick rebuilds
}
static void back() {
  if (s_stack.size() <= 1) return;
  const Scr leaving = top().s;
  if (leaving == Scr::Gauges) app_stop_live();
  if (leaving == Scr::TpmsLearn) tpms_learn_stop();
  s_stack.pop_back();
  if (is_tpms_rf_scr(leaving) && !is_tpms_rf_scr(top().s)) {
    plat_inhibit_sleep(false);
    if (!tpms_radio_status().bgScan) tpms_radio_set_scanning(false);
  }
  beep(1600, 8);
  s_rebuildPending = true;
}

// ------------------------------------------------------------------ widgets
static lv_obj_t* label(lv_obj_t* parent, const char* t, const lv_font_t* f, lv_color_t c) {
  lv_obj_t* l = lv_label_create(parent);
  lv_label_set_text(l, t);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, c, 0);
  return l;
}

static void row_event(lv_event_t* e) {
  const lv_event_code_t code = lv_event_get_code(e);
  const int i = (int)(intptr_t)lv_event_get_user_data(e);
  if (code == LV_EVENT_CLICKED) {
    if (i >= 0 && i < (int)s_actions.size() && s_actions[i]) {
      beep(2400, 8);
      auto fn = s_actions[i];   // copy: the action may rebuild the screen
      fn();
    }
  } else if (code == LV_EVENT_FOCUSED) {
    if (!s_stack.empty() && top().s == Scr::TpmsRf && i == 0)
      lv_obj_scroll_to_y(s_body, 0, LV_ANIM_OFF);   // keep the 2x2 tire grid visible at top row!
    else
      lv_obj_scroll_to_view(lv_event_get_target(e), LV_ANIM_OFF);   // instant: the row is where the knob says
  }
}

// A menu row: icon + text (+ optional right-hand value). Returns the row.
static lv_obj_t* row(const char* icon, const char* text, std::function<void()> fn, const char* value = nullptr,
                     lv_color_t valColor = C_DIM) {
  lv_obj_t* r = lv_obj_create(s_body);
  lv_obj_remove_style_all(r);
  lv_obj_set_size(r, LV_PCT(100), 30);
  lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(r, C_PANEL, 0);
  lv_obj_set_style_radius(r, 6, 0);
  lv_obj_set_style_pad_hor(r, 8, 0);
  lv_obj_set_style_bg_color(r, C_FOCUS, LV_STATE_FOCUSED);
  lv_obj_set_style_border_width(r, 2, LV_STATE_FOCUSED);
  lv_obj_set_style_border_color(r, C_GOLD, LV_STATE_FOCUSED);
  lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
  char t[96];
  snprintf(t, sizeof(t), "%s%s%s", icon ? icon : "", icon ? "  " : "", text);
  lv_obj_t* l = label(r, t, &lv_font_montserrat_16, C_TEXT);
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
  lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
  lv_obj_set_size(l, value ? 190 : 290, 20);   // one line; long names end in "..."
  if (value) {
    lv_obj_t* v = label(r, value, &lv_font_montserrat_14, valColor);
    lv_obj_align(v, LV_ALIGN_RIGHT_MID, 0, 0);
  }
  const int idx = (int)s_actions.size();
  s_actions.push_back(fn);
  s_rows.push_back(r);
  lv_obj_add_event_cb(r, row_event, LV_EVENT_ALL, (void*)(intptr_t)idx);
  lv_group_add_obj(s_group, r);
  return r;
}
static void back_row() { row(LV_SYMBOL_LEFT, "Back", back); }

// Plain text block in the menu (not focusable).
static lv_obj_t* note(const char* text, lv_color_t c = C_DIM, const lv_font_t* f = &lv_font_montserrat_14) {
  lv_obj_t* l = label(s_body, text, f, c);
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(l, LV_PCT(100));
  return l;
}

static void open_text(const char* title, const std::string& text) {
  s_textTitle = title;
  s_text = text;
  push(Scr::Text);
}
static void confirm(const char* text, std::function<void()> yes) {
  s_confirmText = text;
  s_confirmYes = yes;
  push(Scr::Confirm);
}
static bool need_link() {
  if (g_app.linkStatus == LinkStatus::Connected) return true;
  ui_toast("Connect to the dongle first", true);
  return false;
}

// ------------------------------------------------------------------ screens
static const char* link_text() {
  if (g_app.autoLinking) return "Searching...";
  switch (g_app.linkStatus) {
    case LinkStatus::Connected: return "Connected";
    case LinkStatus::Connecting: return "Connecting...";
    case LinkStatus::Error: return "Failed";
    default: return "Not connected";
  }
}

static void scr_home() {
  const bool up = g_app.linkStatus == LinkStatus::Connected;
  if (ota_setup_ap_active()) row(LV_SYMBOL_WIFI, "Set up WiFi", []() { push(Scr::Wifi); }, "phone", C_GOLD);
  row(LV_SYMBOL_BLUETOOTH, up ? "Disconnect" : "Connect to dongle",
      [up]() { app_request(up ? JobKind::Disconnect : JobKind::Connect, up ? LinkKind::None : LinkKind::BleDongle); },
      link_text(), up ? C_GREEN : C_DIM);
  if (!up) {
    row(LV_SYMBOL_BLUETOOTH, "Generic OBD (BLE)", []() { app_request(JobKind::Connect, LinkKind::ElmBle); }, "ELM327");
    row(LV_SYMBOL_WIFI, "Generic OBD (WiFi)", []() { app_request(JobKind::Connect, LinkKind::ElmWifi); }, "ELM327");
    row(LV_SYMBOL_PLAY, "Demo car", []() { app_request(JobKind::Connect, LinkKind::Demo); });
  }
  char v[40];
  snprintf(v, sizeof(v), "%s", g_app.vin[0] ? g_app.vin + 9 : "-");
  row(LV_SYMBOL_HOME, "Vehicle", []() { push(Scr::Vehicle); }, v);
  int present = 0;
  for (int i = 0; i < g_app.moduleCount; i++) present += g_app.modules[i].present;
  snprintf(v, sizeof(v), "%d", present);
  row(LV_SYMBOL_LIST, "Modules", []() { push(Scr::Modules); }, g_app.scanned ? v : nullptr);
  snprintf(v, sizeof(v), "%d", g_app.dtcTotal);
  row(LV_SYMBOL_WARNING, "Trouble codes", []() { push(Scr::Dtcs); }, g_app.dtcScanned ? v : nullptr,
      g_app.dtcTotal ? C_RED : C_GREEN);
  {
    // TPMS sensor reader stays on home - it's the headline feature.
    char tv[16];
    const TpmsRadioStatus& ts = tpms_radio_status();
    const int hc = tpms_heard_count();
    if (hc > 0) snprintf(tv, sizeof(tv), "%d tire%s", hc, hc == 1 ? "" : "s");
    else snprintf(tv, sizeof(tv), "%s", ts.scanning ? "SCAN" : "315/433");
    row(LV_SYMBOL_WIFI, "TPMS Sensors", []() {
      plat_inhibit_sleep(true);
      tpms_radio_set_scanning(true);
      push(Scr::TpmsRf);
    }, tv, hc > 0 ? C_GREEN : (ts.scanning ? C_BLUE : C_GOLD));
  }
  row(LV_SYMBOL_SETTINGS, "Tools", []() { push(Scr::Tools); }, "all tools", C_GOLD);
  row(LV_SYMBOL_FILE, "Reports", []() { push(Scr::Reports); });
  row(LV_SYMBOL_SETTINGS, "Settings", []() { push(Scr::Settings); });
  row(LV_SYMBOL_DUMMY "i", "About", []() { push(Scr::About); });
}

static void scr_vehicle() {
  back_row();
  char t[160];
  snprintf(t, sizeof(t), "%s %s %s\nVIN %s\n%s", g_app.veh.year ? String(g_app.veh.year).c_str() : "", g_app.veh.make,
           g_app.veh.model, g_app.vin[0] ? g_app.vin : "(not read)", g_app.linkDetail);
  note(t, C_TEXT);
  if (g_app.dstatKnown && g_app.dstatSupplyValid) {
    snprintf(t, sizeof(t), "Dongle supply %.2f V%s", g_app.dstatSupplyV, g_app.dstatUsbOnly ? " (USB only)" : "");
    note(t);
  }
  row(LV_SYMBOL_DOWNLOAD, "Read VIN", []() { if (need_link()) app_request(JobKind::ReadVin); });
  row(LV_SYMBOL_REFRESH, "Scan modules", []() { if (need_link()) app_request(JobKind::Scan); });
  row(LV_SYMBOL_OK, "Health report", []() { if (need_link()) app_health_report(); });
  if (g_app.healthSummary[0]) note(g_app.healthSummary);
}

static void scr_modules() {
  back_row();
  row(LV_SYMBOL_REFRESH, "Scan modules", []() { if (need_link()) app_request(JobKind::Scan); });
  if (!g_app.scanned) { note("Not scanned yet."); return; }
  for (int i = 0; i < g_app.moduleCount; i++) {
    const ModuleEntry& m = g_app.modules[i];
    if (!m.present) continue;
    char t[48], a[8];
    snprintf(t, sizeof(t), "%s  %s", m.tag, m.name);
    snprintf(a, sizeof(a), "%03X", m.addr);
    row(nullptr, t, [i]() { g_app.pendingModule = i; push(Scr::Module, i); }, a);
  }
}

// ------------------------------------------------------------------ as-built editor
// Plain-words editor for the knob: settings by name (from the CyanLabs databases, explained by
// ab_explain), or digit-by-digit along a line with the meaning of each digit shown live.
static std::string s_abCat;             // category being browsed ("" = changed settings)
static int s_abFeat = -1;               // feature index (AbFeat)
static int s_abBlk = 0, s_abLn = 1;     // block index + line (AbDigits)
static int s_abNib = 0;                 // digit being edited (0-based)
static int s_abVal = 0;                 // AbDigitVal value
static lv_obj_t* s_abLineLbl = nullptr;
static lv_obj_t* s_abExplLbl = nullptr;

static bool ab_ready_for(int modIdx) {
  return g_app.selModule == modIdx && g_app.ab.loaded && g_app.ab.addr == g_app.modules[modIdx].addr;
}
static bool feat_changed(const AbFeature& f) {
  AbBlock* b = g_app.ab.find(f.block);
  if (!b) return false;
  for (int n = f.startNib; n < f.startNib + f.nNib; n++)
    if (n < ab_digit_count(*b, f.line) && ab_digit_get(*b, f.line, n) != ab_digit_get(*b, f.line, n, true)) return true;
  return false;
}
static bool feat_usable(const AbFeature& f) {
  AbBlock* b = g_app.ab.find(f.block);
  return b && f.line >= 1 && f.line <= ab_line_count(*b) && f.startNib + f.nNib <= ab_digit_count(*b, f.line);
}
static std::string short_text(const std::string& t, size_t n = 14) {
  return t.size() <= n ? t : t.substr(0, n - 2) + "..";
}

static void ab_module_rows(int i) {
  if (g_app.selModule != i) return;
  if (!ab_ready_for(i)) {
    row(LV_SYMBOL_DOWNLOAD, "Read as-built", []() { if (need_link()) app_request(JobKind::ReadAb); }, "editor", C_GOLD);
    return;
  }
  char v[24];
  const int dirty = g_app.ab.dirtyCount();
  if (g_db.loaded()) {
    int n = 0;
    for (const AbFeature& f : g_db.features()) n += feat_usable(f);
    snprintf(v, sizeof(v), "%d", n);
    row(LV_SYMBOL_LIST, "Settings by name", []() { push(Scr::AbCats); }, v, C_GOLD);
  } else {
    note("No feature database for this module - use Edit digits.", C_GOLD);
  }
  row(LV_SYMBOL_EDIT, "Edit digits by line", []() { push(Scr::AbLines); });
  if (dirty) {
    snprintf(v, sizeof(v), "%d block%s", dirty, dirty == 1 ? "" : "s");
    row(LV_SYMBOL_UPLOAD, "Write changes", []() {
      const char* why = app_write_blocker();
      if (why) { ui_toast(why, true); return; }
      confirm("Write your changes to this module?\nThe original is backed up first and every block is read back.",
              []() { app_request(JobKind::WriteAb); });
    }, v, C_RED);
    row(LV_SYMBOL_CLOSE, "Undo my edits", []() { g_app.ab.revert(); ui_toast("Edits undone"); ui_refresh(); });
    const char* why = app_write_blocker();
    if (why) note(why, C_GOLD);
  }
  row(LV_SYMBOL_SAVE, "Save backup", []() { app_request(JobKind::SaveBackup); });
  row(LV_SYMBOL_REFRESH, "Read again", []() { if (need_link()) app_request(JobKind::ReadAb); });
}

static void scr_ab_cats() {
  back_row();
  if (!g_app.ab.loaded || !g_db.loaded()) { note("Read the module first."); return; }
  int changed = 0;
  std::vector<std::pair<std::string, int>> cats;
  for (const AbFeature& f : g_db.features()) {
    if (!feat_usable(f)) continue;
    changed += feat_changed(f);
    bool found = false;
    for (auto& c : cats) if (c.first == f.category) { c.second++; found = true; break; }
    if (!found) cats.push_back({f.category, 1});
  }
  char v[16];
  if (changed) {
    snprintf(v, sizeof(v), "%d", changed);
    row(LV_SYMBOL_WARNING, "Changed (not written)", []() { s_abCat = ""; push(Scr::AbFeats); }, v, C_GOLD);
  }
  for (auto& c : cats) {
    snprintf(v, sizeof(v), "%d", c.second);
    std::string cat = c.first;
    row(nullptr, ab_plain_category(cat.c_str()).c_str(), [cat]() { s_abCat = cat; push(Scr::AbFeats); }, v);
  }
}

static void scr_ab_feats() {
  back_row();
  const int page = top().arg, per = 40;
  int idx = 0, shown = 0;
  const FeatVec& fs = g_db.features();
  for (size_t fi = 0; fi < fs.size(); fi++) {
    const AbFeature& f = fs[fi];
    if (!feat_usable(f)) continue;
    const bool chg = feat_changed(f);
    if (s_abCat.empty() ? !chg : s_abCat != f.category) continue;
    if (idx++ < page * per) continue;
    if (shown == per) {
      row(LV_SYMBOL_RIGHT, "More...", [page]() { push(Scr::AbFeats, page + 1); });
      break;
    }
    AbBlock* b = g_app.ab.find(f.block);
    std::string val = ab_value_text(g_db, f, *b);
    if (val.empty()) { char h[12]; ab_field_hex(*b, f, h, sizeof(h)); val = h; }
    const int fidx = (int)fi;
    row(nullptr, ab_plain_title(f.title).c_str(), [fidx]() { s_abFeat = fidx; push(Scr::AbFeat); },
        short_text(val).c_str(), chg ? C_GOLD : C_DIM);
    shown++;
  }
  if (!shown && page == 0) note(s_abCat.empty() ? "Nothing changed yet." : "No settings here.");
}

static void scr_ab_feat() {
  back_row();
  if (s_abFeat < 0 || s_abFeat >= (int)g_db.features().size()) return;
  const AbFeature& f = g_db.features()[s_abFeat];
  AbBlock* b = g_app.ab.find(f.block);
  if (!b) return;
  const std::string title = ab_plain_title(f.title);
  std::string now = ab_value_text(g_db, f, *b);
  char h[12];
  ab_field_hex(*b, f, h, sizeof(h));
  std::string head = title + "\nNow: " + (now.empty() ? std::string("value ") + h : now) + "   (" + ab_where(g_app.ab.addr, f) + ")";
  note(head.c_str(), feat_changed(f) ? C_GOLD : C_TEXT);
  const int fidx = s_abFeat;
  row(LV_SYMBOL_EYE_OPEN, "Explain this setting", [fidx]() {
    const AbFeature& ff = g_db.features()[fidx];
    AbBlock* bb = g_app.ab.find(ff.block);
    if (bb) open_text(ab_plain_title(ff.title).c_str(), ab_explain(g_db, ff, *bb, g_app.ab.addr));
  });
  for (int vi = 0; vi < f.valCount; vi++) {
    const AbValue& v = g_db.value(f, vi);
    const bool cur = !strcasecmp(v.key, h);
    row(cur ? LV_SYMBOL_OK : nullptr, v.label, [fidx, vi]() {
      const AbFeature& ff = g_db.features()[fidx];
      AbBlock* bb = g_app.ab.find(ff.block);
      if (bb && ab_field_set_hex(*bb, ff, g_db.value(ff, vi).key)) ui_toast("Changed - not written until you Write");
      back();
    }, cur ? "now" : nullptr, C_GOLD);
  }
  if (feat_changed(f))
    row(LV_SYMBOL_LOOP, "Put back as it was", [fidx]() {
      const AbFeature& ff = g_db.features()[fidx];
      AbBlock* bb = g_app.ab.find(ff.block);
      if (bb) for (int n = ff.startNib; n < ff.startNib + ff.nNib; n++) ab_digit_set(*bb, ff.line, n, ab_digit_get(*bb, ff.line, n, true));
      ui_refresh();
    });
  row(LV_SYMBOL_EDIT, "Set digits by hand", [fidx]() {
    const AbFeature& ff = g_db.features()[fidx];
    for (int bi = 0; bi < g_app.ab.count; bi++)
      if (g_app.ab.blocks[bi].block == ff.block) { s_abBlk = bi; break; }
    s_abLn = ff.line;
    s_abNib = ff.startNib;
    push(Scr::AbDigits);
  });
}

static void scr_ab_lines() {
  back_row();
  if (!g_app.ab.loaded) { note("Read the module first."); return; }
  note("Pick a line, then walk its digits with the knob.");
  for (int bi = 0; bi < g_app.ab.count; bi++) {
    const AbBlock& b = g_app.ab.blocks[bi];
    for (int ln = 1; ln <= ab_line_count(b); ln++) {
      char t[48];
      int o = snprintf(t, sizeof(t), "%02d-%02d  ", b.block, ln);
      const int nd = ab_digit_count(b, ln);
      bool chg = false;
      for (int n = 0; n < nd; n++) {
        o += snprintf(t + o, sizeof(t) - o, "%X%s", ab_digit_get(b, ln, n), (n % 4 == 3) ? " " : "");
        chg |= ab_digit_get(b, ln, n) != ab_digit_get(b, ln, n, true);
      }
      row(nullptr, t, [bi, ln]() { s_abBlk = bi; s_abLn = ln; s_abNib = 0; push(Scr::AbDigits); }, chg ? "changed" : nullptr, C_GOLD);
    }
  }
}

static void ab_digits_show() {
  if (!s_abLineLbl || s_abBlk >= g_app.ab.count) return;
  const AbBlock& b = g_app.ab.blocks[s_abBlk];
  const int nd = ab_digit_count(b, s_abLn);
  char t[200], a[16];
  ab_format_addr(g_app.ab.addr, b.block, (uint8_t)s_abLn, a, sizeof(a));
  int o = snprintf(t, sizeof(t), "%s  ", a + 4);
  for (int n = 0; n < nd; n++) {
    const uint8_t v = ab_digit_get(b, s_abLn, n);
    const bool chg = v != ab_digit_get(b, s_abLn, n, true);
    if (n == s_abNib) o += snprintf(t + o, sizeof(t) - o, "#d4af37 [%X]#", v);
    else if (chg) o += snprintf(t + o, sizeof(t) - o, "#e5484d %X#", v);
    else o += snprintf(t + o, sizeof(t) - o, "%X", v);
    if (n % 4 == 3 && n + 1 < nd) o += snprintf(t + o, sizeof(t) - o, " ");
  }
  lv_label_set_text(s_abLineLbl, t);
  lv_label_set_text(s_abExplLbl, ab_digit_explain(g_db, b, g_app.ab.addr, s_abLn, s_abNib).c_str());
}
static void ab_digits_key(lv_event_t* e) {
  const uint32_t k = lv_event_get_key(e);
  const int d = (k == LV_KEY_RIGHT || k == LV_KEY_UP) ? 1 : (k == LV_KEY_LEFT || k == LV_KEY_DOWN) ? -1 : 0;
  if (!d || s_abBlk >= g_app.ab.count) return;
  const int nd = ab_digit_count(g_app.ab.blocks[s_abBlk], s_abLn);
  s_abNib = (s_abNib + d + nd) % nd;
  ab_digits_show();
  beep(3000, 4);
}
static void ab_digits_click(lv_event_t*) {
  if (s_abBlk >= g_app.ab.count) return;
  s_abVal = ab_digit_get(g_app.ab.blocks[s_abBlk], s_abLn, s_abNib);
  push(Scr::AbDigitVal);
}
static lv_obj_t* knob_box(int h, lv_event_cb_t key, lv_event_cb_t click) {
  lv_obj_t* box = lv_obj_create(s_body);
  lv_obj_remove_style_all(box);
  lv_obj_set_size(box, LV_PCT(100), h);
  lv_obj_add_event_cb(box, key, LV_EVENT_KEY, nullptr);
  lv_obj_add_event_cb(box, click, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
  lv_group_add_obj(s_group, box);
  lv_group_focus_obj(box);
  lv_group_set_editing(s_group, true);
  return box;
}
static void scr_ab_digits() {
  lv_obj_t* box = knob_box(34, ab_digits_key, ab_digits_click);
  s_abLineLbl = label(box, "", &lv_font_montserrat_20, C_TEXT);
  lv_label_set_recolor(s_abLineLbl, true);
  lv_obj_align(s_abLineLbl, LV_ALIGN_LEFT_MID, 0, 0);
  s_abExplLbl = note("", C_TEXT, &lv_font_montserrat_14);
  note("Turn = move along the digits, press = change this digit, side key = done.", C_DIM, &lv_font_montserrat_12);
  ab_digits_show();
}

static void ab_val_show() {
  if (!s_valueLbl || s_abBlk >= g_app.ab.count) return;
  const AbBlock& b = g_app.ab.blocks[s_abBlk];
  const uint8_t was = ab_digit_get(b, s_abLn, s_abNib, true);
  char t[64];
  snprintf(t, sizeof(t), "Digit %d = %X%s", s_abNib + 1, s_abVal, s_abVal == was ? "" : "  (changed)");
  lv_label_set_text(s_valueLbl, t);
  std::string m = ab_digit_try(g_db, b, s_abLn, s_abNib, (uint8_t)s_abVal);
  if (m.empty()) m = "No setting is described for this digit.";
  else m = "Setting would be: " + m;
  char w[24];
  snprintf(w, sizeof(w), "\n(as read: %X)", was);
  lv_label_set_text(s_abExplLbl, (m + w).c_str());
}
static void ab_val_key(lv_event_t* e) {
  const uint32_t k = lv_event_get_key(e);
  const int d = (k == LV_KEY_RIGHT || k == LV_KEY_UP) ? 1 : (k == LV_KEY_LEFT || k == LV_KEY_DOWN) ? -1 : 0;
  if (!d) return;
  s_abVal = (s_abVal + d + 16) % 16;
  ab_val_show();
  beep(3000, 4);
}
static void ab_val_click(lv_event_t*) {
  if (s_abBlk < g_app.ab.count) {
    AbBlock& b = g_app.ab.blocks[s_abBlk];
    if (ab_digit_get(b, s_abLn, s_abNib) != s_abVal) {
      ab_digit_set(b, s_abLn, s_abNib, (uint8_t)s_abVal);
      ui_toast("Changed - not written until you Write");
    }
  }
  back();
}
static void scr_ab_digit_val() {
  lv_obj_t* box = knob_box(40, ab_val_key, ab_val_click);
  s_valueLbl = label(box, "", &lv_font_montserrat_28, C_GOLD);
  lv_obj_center(s_valueLbl);
  s_abExplLbl = note("", C_TEXT, &lv_font_montserrat_14);
  note("Turn = 0-9, A-F. Press = keep it. Side key = cancel.", C_DIM, &lv_font_montserrat_12);
  ab_val_show();
}

static void scr_module() {
  back_row();
  const int i = top().arg;
  if (i < 0 || i >= g_app.moduleCount) return;
  const ModuleEntry& m = g_app.modules[i];
  char t[320], d1[96] = "", d2[96] = "";
  if (m.part[0]) ford_part_describe(m.part, d1, sizeof(d1));
  if (m.hw[0]) ford_part_describe(m.hw, d2, sizeof(d2));
  snprintf(t, sizeof(t), "%s (%03X)\n%s\nSoftware: %s\n  %s\nHardware: %s\n  %s", m.tag, m.addr, m.name,
           m.part[0] ? m.part : "-", d1, m.hw[0] ? m.hw : "-", d2);
  note(t, C_TEXT);
  ab_module_rows(i);
  if (g_app.dtcScanned)
    for (int k = 0; k < g_app.dtcModCount; k++)
      if (g_app.dtc[k].addr == m.addr) {
        char c[32];
        snprintf(c, sizeof(c), "%d code%s", g_app.dtc[k].count, g_app.dtc[k].count == 1 ? "" : "s");
        row(LV_SYMBOL_WARNING, "Trouble codes", [k]() { push(Scr::DtcMod, k); }, c,
            g_app.dtc[k].count ? C_RED : C_GREEN);
      }
}

static void scr_dtcs() {
  back_row();
  row(LV_SYMBOL_REFRESH, "Scan all modules", []() { if (need_link()) app_request(JobKind::ScanDtcs); });
  row(LV_SYMBOL_TRASH, "Clear all codes", []() {
    if (!need_link()) return;
    confirm("Clear the fault codes in every module?", []() { g_app.dtcSelMod = -1; app_request(JobKind::ClearDtcs); });
  });
  if (!g_app.dtcScanned) { note("Not scanned yet."); return; }
  char t[64];
  snprintf(t, sizeof(t), "%d code%s in %d modules", g_app.dtcTotal, g_app.dtcTotal == 1 ? "" : "s", g_app.dtcModCount);
  note(t, g_app.dtcTotal ? C_RED : C_GREEN);
  for (int k = 0; k < g_app.dtcModCount; k++) {
    const ModuleDtcs& m = g_app.dtc[k];
    if (!m.count) continue;
    char n[48], c[8];
    snprintf(n, sizeof(n), "%s  %s", m.tag, m.name);
    snprintf(c, sizeof(c), "%d", m.count);
    row(nullptr, n, [k]() { push(Scr::DtcMod, k); }, c, C_RED);
  }
}

static void scr_dtc_mod() {
  back_row();
  const int k = top().arg;
  if (k < 0 || k >= g_app.dtcModCount) return;
  const ModuleDtcs& m = g_app.dtc[k];
  char t[64];
  snprintf(t, sizeof(t), "%s (%03X)", m.name, m.addr);
  note(t, C_TEXT);
  for (int i = 0; i < m.count; i++) {
    char code[16], line[160];
    dtc_format(m.codes[i], code, sizeof(code));
    snprintf(line, sizeof(line), "%s%s  %s", code, dtc_confirmed(m.codes[i].status) ? "" : " (pending)", dtc_describe(m.codes[i]));
    note(line, dtc_confirmed(m.codes[i].status) ? C_RED : C_GOLD);
  }
  row(LV_SYMBOL_TRASH, "Clear this module", [k]() {
    if (!need_link()) return;
    confirm("Clear this module's codes?", [k]() { g_app.dtcSelMod = k; app_request(JobKind::ClearDtcs); });
  });
}

static void scr_tools() {
  back_row();
  {
    char tv[16];
    const TpmsRadioStatus& ts = tpms_radio_status();
    const int hc = tpms_heard_count();
    if (hc > 0) snprintf(tv, sizeof(tv), "%d tire%s", hc, hc == 1 ? "" : "s");
    else snprintf(tv, sizeof(tv), "%s", ts.scanning ? "SCAN" : "CC1101");
    row(LV_SYMBOL_WIFI, "TPMS Sensors", []() {
      plat_inhibit_sleep(true);
      tpms_radio_set_scanning(true);
      push(Scr::TpmsRf);
    }, tv, hc > 0 ? C_GREEN : C_GOLD);
  }
  row(LV_SYMBOL_POWER, "TPMS On / Off & BCM", []() { push(Scr::Tpms); });
  row(LV_SYMBOL_AUDIO, "Car controls", []() { push(Scr::Controls); });
  row(LV_SYMBOL_CHARGE, "Auto-Fix", []() { push(Scr::AutoFix); });
  row(LV_SYMBOL_GPS, "Odometer", []() { push(Scr::Odometer); });
  row(LV_SYMBOL_EYE_CLOSE, "Privacy / Ford tracking", []() { push(Scr::Privacy); });
  row(LV_SYMBOL_EYE_OPEN, "Live gauges", []() { push(Scr::Gauges); });
  row(LV_SYMBOL_BATTERY_FULL, "Car battery test", []() { push(Scr::BattTest); });
  row(LV_SYMBOL_UPLOAD, "Factory restore", []() { push(Scr::Factory); });
  row(LV_SYMBOL_SHUFFLE, "Factory comparison", []() { if (need_link()) app_factory_diff(); });
  row(LV_SYMBOL_OK, "Health report", []() { if (need_link()) app_health_report(); });
  row(LV_SYMBOL_FILE, "Reports", []() { push(Scr::Reports); });
}

// ---- Privacy / Ford tracking: curated TCU telematics settings (reuses AbFeat picker) ----
static bool emb_ci_has(const char* hay, const char* n) {
  if (!hay) return false; size_t nl = strlen(n);
  for (const char* p = hay; *p; p++) if (!strncasecmp(p, n, nl)) return true;
  return false;
}
static bool emb_priv_911(const char* t) { return emb_ci_has(t, "ECALL") || emb_ci_has(t, "eCall") || emb_ci_has(t, "Emergency"); }
static bool emb_priv_track(const char* t) {
  return emb_ci_has(t,"Telematics")||emb_ci_has(t,"Connectivity")||emb_ci_has(t,"Data Usage")||
         emb_ci_has(t,"Health Monitor")||emb_ci_has(t,"Data Monitoring")||emb_ci_has(t,"Tracking and Blocking")||emb_ci_has(t,"Fleet Telematics");
}
static void scr_privacy() {
  back_row();
  int tcu = -1;
  for (int i = 0; i < g_app.moduleCount; i++) if (g_app.modules[i].addr == 0x754) tcu = i;
  if (tcu < 0) {
    note("No telematics module (TCU 754) found. Scan modules first - no TCU means nothing is uploading to Ford.");
    row(LV_SYMBOL_REFRESH, "Scan modules", []() { if (need_link()) app_request(JobKind::Scan); });
    return;
  }
  const bool ready = g_app.ab.loaded && g_app.ab.addr == 0x754 && g_db.loaded() && g_db.addr() == 0x754;
  if (!ready) {
    if (g_app.selModule != tcu) app_select_module(tcu);
    note("Read the TCU to see what Ford tracking is on. Nothing changes until you pick a value and write - backup saved first.");
    row(LV_SYMBOL_DOWNLOAD, "Read the TCU", []() { if (need_link()) app_request(JobKind::ReadAb); }, "", C_GOLD);
    return;
  }
  const FeatVec& fs = g_db.features();
  note("Data & tracking", C_GOLD);
  for (size_t i = 0; i < fs.size(); i++) {
    const AbFeature& f = fs[i]; if (!f.title || !f.block) continue;
    if (emb_priv_911(f.title) || !emb_priv_track(f.title)) continue;
    AbBlock* b = g_app.ab.find(f.block); if (!b) continue;
    const char* cur = g_db.currentLabel(f, *b);
    int fidx = (int)i;
    row(nullptr, ab_plain_title(f.title).c_str(), [fidx]() { s_abFeat = fidx; push(Scr::AbFeat); }, cur && strlen(cur) < 10 ? cur : "", C_GOLD);
  }
  note("911 Assist / eCALL - kept separate. On this module eCALL may share a field with tracking; pick the value that keeps 911 on.", C_RED);
  for (size_t i = 0; i < fs.size(); i++) {
    const AbFeature& f = fs[i]; if (!f.title || !f.block) continue;
    if (!emb_priv_911(f.title)) continue;
    AbBlock* b = g_app.ab.find(f.block); if (!b) continue;
    const char* cur = g_db.currentLabel(f, *b);
    int fidx = (int)i;
    row(nullptr, ab_plain_title(f.title).c_str(), [fidx]() { s_abFeat = fidx; push(Scr::AbFeat); }, cur && strlen(cur) < 10 ? cur : "", C_GOLD);
  }
  const int dirty = g_app.ab.dirtyCount();
  if (dirty) {
    row(LV_SYMBOL_UPLOAD, "Back up & write to TCU", []() {
      const char* why = app_write_blocker();
      if (why) { ui_toast(why, true); return; }
      confirm("Write your privacy changes to the TCU?\nThe original is backed up first and read back.", []() { app_request(JobKind::WriteAb); });
    }, nullptr, C_RED);
    row(LV_SYMBOL_CLOSE, "Undo my edits", []() { g_app.ab.revert(); ui_toast("Edits undone"); ui_refresh(); });
  }
  row(LV_SYMBOL_REFRESH, "Read again (undo)", []() { if (need_link()) app_request(JobKind::ReadAb); });
}

// ---- Car controls (same as the tablet): press learned steering-wheel / audio / climate buttons.
static bool s_ctrlLearn = false;
static void scr_controls() {
  back_row();
  app_ctrl_load();
  row(LV_SYMBOL_POWER, "Emulation", []() { app_ctrl_enable(!g_app.ctrlEnabled); },
      g_app.ctrlEnabled ? "ON" : "OFF", g_app.ctrlEnabled ? C_GREEN : C_DIM);
  row(LV_SYMBOL_EDIT, "Learn mode", []() { s_ctrlLearn = !s_ctrlLearn; ui_refresh(); },
      s_ctrlLearn ? "ON" : "OFF", s_ctrlLearn ? C_GOLD : C_DIM);
  row(g_app.capturing ? LV_SYMBOL_STOP : LV_SYMBOL_DOWNLOAD, g_app.capturing ? "Stop & save capture" : "Capture (fob/button)", []() { if (g_app.capturing || need_link()) app_ctrl_capture_toggle(); }, g_app.capturing ? "REC" : "", g_app.capturing ? C_RED : C_DIM);
  if (g_app.ctrlMsg[0]) note(g_app.ctrlMsg, C_GOLD);
  if (s_ctrlLearn) note("Pick a button, hands off for 2 s, then press it on the car 3 times. Needs the FAB dongle.");
  const char* last = "";
  for (int i = 0; i < kCtrlSlotCount; i++) {
    if (strcmp(kCtrlSlots[i].group, last)) { last = kCtrlSlots[i].group; note(last, C_GOLD); }
    const bool l = g_app.ctrl[i].learned;
    row(l ? LV_SYMBOL_PLAY : LV_SYMBOL_MINUS, kCtrlSlots[i].label, [i]() {
      if (s_ctrlLearn) push(Scr::CtrlSlot, i);
      else if (g_app.ctrl[i].learned) app_ctrl_press(i);
      else ui_toast("Not learned - turn Learn mode on");
    }, l ? "" : "--", l ? C_GREEN : C_DIM);
  }
  note("Comfort controls only - nothing here steers, brakes or drives.");
}
static void scr_ctrl_slot() {
  back_row();
  const int i = top().arg;
  if (i < 0 || i >= kCtrlSlotCount) return;
  note(kCtrlSlots[i].label, C_GOLD, &lv_font_montserrat_20);
  const CtrlButton& b = g_app.ctrl[i];
  if (b.learned) {
    char t[64];
    snprintf(t, sizeof(t), "Learned: message %03X, %u bit%s", b.id, b.bits, b.bits == 1 ? "" : "s");
    note(t);
  }
  row(LV_SYMBOL_REFRESH, b.learned ? "Learn again" : "Learn now", [i]() { app_ctrl_learn(i); });
  if (b.learned) {
    row(LV_SYMBOL_PLAY, "Test press", [i]() { app_ctrl_press(i); });
    row(LV_SYMBOL_TRASH, "Forget", [i]() { app_ctrl_forget(i); back(); });
  }
}

// ---- Odometer (same tool as the tablet): read the cluster mileage, or program it for a swap.
static uint32_t s_odoKm = 0;       // value being entered (km)
static int s_odoDigit = 0;         // 0 = millions ... 6 = ones
static lv_obj_t* s_odoLbl = nullptr;

static void scr_odometer() {
  back_row();
  char v[48];
  if (g_app.odoKm >= 0) {
    snprintf(v, sizeof(v), "%ld km  (%ld mi)", g_app.odoKm, (long)(g_app.odoKm * 0.621371f + 0.5f));
    note(v, C_GOLD, &lv_font_montserrat_20);
    if (g_app.odoDid == FAB_DID_TOTAL_DISTANCE)
      note("Read from the PCM/BCM total distance - the cluster isn't on this bus. Programming needs the cluster.");
  }
  row(LV_SYMBOL_DOWNLOAD, "Read mileage", []() { if (need_link()) app_request(JobKind::ReadOdo); });
  if (g_app.odoDid != FAB_DID_TOTAL_DISTANCE)
    row(LV_SYMBOL_UPLOAD, "Program (cluster swap)...", []() {
      if (!need_link()) return;
      s_odoKm = g_app.odoKm > 0 ? (uint32_t)g_app.odoKm : 0;
      s_odoDigit = 0;
      push(Scr::OdoEdit);
    });
  note("The cluster accepts increases only. Use the TRUE mileage - for matching a replacement cluster you own.");
}

static uint32_t odo_pow10(int d) { uint32_t p = 1; for (int i = 0; i < 6 - d; i++) p *= 10; return p; }
static void odo_show() {
  if (!s_odoLbl) return;
  char digits[8], t[96];
  snprintf(digits, sizeof(digits), "%07lu", (unsigned long)s_odoKm);
  int o = 0;
  for (int i = 0; i < 7; i++)
    o += snprintf(t + o, sizeof(t) - o, i == s_odoDigit ? "#d4af37 [%c]#" : " %c ", digits[i]);
  lv_label_set_text(s_odoLbl, t);
}
static void odo_key(lv_event_t* e) {
  const uint32_t k = lv_event_get_key(e);
  int d = (k == LV_KEY_RIGHT || k == LV_KEY_UP) ? 1 : (k == LV_KEY_LEFT || k == LV_KEY_DOWN) ? -1 : 0;
  if (!d) return;
  const uint32_t p = odo_pow10(s_odoDigit);
  int dig = (int)((s_odoKm / p) % 10);
  int nd = (dig + d + 10) % 10;                       // each digit wraps 0..9 on its own
  s_odoKm = s_odoKm - (uint32_t)dig * p + (uint32_t)nd * p;
  odo_show();
  beep(3000, 4);
}
static void odo_click(lv_event_t*) {
  if (s_odoDigit < 6) { s_odoDigit++; odo_show(); return; }   // press = next digit
  if (s_odoKm == 0 || s_odoKm > 2000000U) { ui_toast("Enter 1 to 2,000,000 km", true); s_odoDigit = 0; odo_show(); return; }
  static char msg[200];
  snprintf(msg, sizeof(msg), "Program the cluster to %lu km (%lu mi)?\nIncreases only - it can't be lowered.\nIgnition ON, engine OFF.",
           (unsigned long)s_odoKm, (unsigned long)(s_odoKm * 0.621371f + 0.5f));
  const uint32_t km = s_odoKm;
  back();
  confirm(msg, [km]() { app_write_odometer(km); });
}
static void scr_odo_edit() {
  note("Turn = change digit, press = next digit. Press on the last digit to finish. Side key cancels.", C_DIM);
  lv_obj_t* box = lv_obj_create(s_body);
  lv_obj_remove_style_all(box);
  lv_obj_set_size(box, LV_PCT(100), 56);
  s_odoLbl = label(box, "", &lv_font_montserrat_28, C_TEXT);
  lv_label_set_recolor(s_odoLbl, true);
  lv_obj_center(s_odoLbl);
  odo_show();
  note("km", C_DIM);
  lv_obj_add_event_cb(box, odo_key, LV_EVENT_KEY, nullptr);
  lv_obj_add_event_cb(box, odo_click, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
  lv_group_add_obj(s_group, box);
  lv_group_focus_obj(box);
  lv_group_set_editing(s_group, true);
}

static void scr_autofix() {
  back_row();
  for (int i = 0; i < kFixRecipeCount; i++) {
    if (kFixRecipes[i].hidden) continue;
    row(LV_SYMBOL_CHARGE, kFixRecipes[i].title, [i]() { push(Scr::Recipe, i); });
  }
}

static void result_block(int idx) {
  if (!g_app.fixReport || g_app.fixSel != idx) return;
  note(g_app.fixSummary, g_app.fixPending > 0 ? C_GOLD : C_TEXT, &lv_font_montserrat_16);
  auto rep = g_app.fixReport;
  row(LV_SYMBOL_FILE, "Full report", [rep]() { open_text("Report", *rep); });
}

static void scr_recipe() {
  back_row();
  const int i = top().arg;
  note(kFixRecipes[i].desc);
  row(LV_SYMBOL_EYE_OPEN, "Check only", [i]() { if (need_link()) app_autofix(i, false); });
  row(LV_SYMBOL_CHARGE, "Fix it", [i]() { if (need_link()) app_autofix(i, true); });
  result_block(i);
}

static void tpms_format_temp(float tempC, bool degF, char* out, size_t cap) {
  if (degF) snprintf(out, cap, "%.0fF", tempC * 1.8f + 32.0f);
  else snprintf(out, cap, "%.0fC", tempC);
}

static void tpms_format_press(float psi, float kpa, bool useKpa, char* out, size_t cap) {
  if (useKpa) snprintf(out, cap, "%.0f kPa", kpa);
  else snprintf(out, cap, "%.1f psi", psi);
}

static void tpms_tile_refresh() {
  const TpmsRadioStatus& st = tpms_radio_status();
  const uint32_t now = millis();
  static const int kGridCorner[4] = {0, 1, 3, 2};
  for (int g = 0; g < 4; g++) {
    if (!s_tpmsVal[g]) continue;
    const int c = kGridCorner[g];
    const TpmsSensorEntry* e = tpms_corner_sensor(c);
    const uint32_t sid = st.slotIds[st.activeSet][c];
    char topL[20], subR[24], valL[20], tagR[16];
    if (sid) snprintf(topL, sizeof(topL), "%s %04lX", tpms_corner_short(c), (unsigned long)(sid & 0xFFFFu));
    else if (e) snprintf(topL, sizeof(topL), "%s*%04lX", tpms_corner_short(c), (unsigned long)(e->id & 0xFFFFu));
    else snprintf(topL, sizeof(topL), "%s", tpms_corner_short(c));

    lv_color_t vc = C_DIM;
    lv_color_t bc = lv_color_hex(s_pal->panel);
    if (e) {
      tpms_format_press(e->psi, e->kpa, st.unitKpa, valL, sizeof(valL));
      char tStr[10];
      tpms_format_temp(e->tempC, st.tempFahrenheit, tStr, sizeof(tStr));
      snprintf(subR, sizeof(subR), "%s %ddB", tStr, e->rssiDbm);
      const uint32_t ageS = (now - e->lastMs) / 1000u;
      if (e->batteryLow) snprintf(tagR, sizeof(tagR), "BAT!");
      else if (e->learn) snprintf(tagR, sizeof(tagR), "LRN");
      else if (ageS < 60) snprintf(tagR, sizeof(tagR), "%lus", (unsigned long)ageS);
      else snprintf(tagR, sizeof(tagR), "%lum", (unsigned long)(ageS / 60u));

      const bool alert = e->psi < 26.0f || e->psi > 48.0f || e->batteryLow;
      const bool warn = !alert && (e->psi < 28.0f || e->psi > 44.0f);
      vc = alert ? C_RED : (warn ? C_GOLD : C_GREEN);
      if (alert) bc = C_RED;
    } else {
      snprintf(valL, sizeof(valL), st.unitKpa ? "--- kPa" : "--.- psi");
      snprintf(subR, sizeof(subR), "%s", sid ? "saved" : "waiting");
      tagR[0] = 0;
    }
    lv_label_set_text(s_tpmsTop[g], topL);
    lv_label_set_text(s_tpmsSub[g], subR);
    lv_label_set_text(s_tpmsVal[g], valL);
    lv_obj_set_style_text_color(s_tpmsVal[g], vc, 0);
    lv_label_set_text(s_tpmsTag[g], tagR);
    lv_obj_set_style_text_color(s_tpmsTag[g], (e && e->batteryLow) ? C_RED : C_GOLD, 0);
    if (s_tpmsTile[g]) {
      const bool alert = e && (e->psi < 26.0f || e->psi > 48.0f || e->batteryLow);
      lv_obj_set_style_border_width(s_tpmsTile[g], alert ? 1 : 0, 0);
      if (alert) lv_obj_set_style_border_color(s_tpmsTile[g], bc, 0);
    }
  }
  if (s_tpmsScanVal) {
    char sv[24];
    if (!st.hwPresent) snprintf(sv, sizeof(sv), "no CC1101");
    else if (st.scanning) snprintf(sv, sizeof(sv), "%d dBm", st.liveRssiDbm);
    else snprintf(sv, sizeof(sv), "paused");
    lv_label_set_text(s_tpmsScanVal, sv);
    lv_obj_set_style_text_color(s_tpmsScanVal, !st.hwPresent ? C_RED : (st.scanning ? C_GREEN : C_DIM), 0);
  }
}

static void scr_tpms_rf() {
  const TpmsRadioStatus& st = tpms_radio_status();
  lv_obj_t* grid = lv_obj_create(s_body);
  lv_obj_remove_style_all(grid);
  lv_obj_set_size(grid, LV_PCT(100), 98);
  lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_style_pad_gap(grid, 4, 0);
  lv_obj_clear_flag(grid, LV_OBJ_FLAG_SCROLLABLE);

  for (int g = 0; g < 4; g++) {
    lv_obj_t* c = lv_obj_create(grid);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, 154, 47);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, C_PANEL, 0);
    lv_obj_set_style_radius(c, 6, 0);
    lv_obj_clear_flag(c, LV_OBJ_FLAG_SCROLLABLE);
    s_tpmsTile[g] = c;

    s_tpmsTop[g] = label(c, "", &lv_font_montserrat_12, C_GOLD);
    lv_obj_align(s_tpmsTop[g], LV_ALIGN_TOP_LEFT, 6, 3);

    s_tpmsSub[g] = label(c, "", &lv_font_montserrat_12, C_DIM);
    lv_obj_align(s_tpmsSub[g], LV_ALIGN_TOP_RIGHT, -6, 3);

    s_tpmsVal[g] = label(c, "", &lv_font_montserrat_20, C_DIM);
    lv_obj_align(s_tpmsVal[g], LV_ALIGN_BOTTOM_LEFT, 6, -3);

    s_tpmsTag[g] = label(c, "", &lv_font_montserrat_12, C_GOLD);
    lv_obj_align(s_tpmsTag[g], LV_ALIGN_BOTTOM_RIGHT, -6, -4);
  }

  lv_obj_t* sr = row(st.scanning ? LV_SYMBOL_REFRESH : LV_SYMBOL_PLAY, st.scanning ? "RF Scanner" : "Start Scan", []() {
    tpms_radio_set_scanning(!tpms_radio_status().scanning);
    ui_refresh();
  }, "...");
  if (lv_obj_get_child_cnt(sr) >= 2) s_tpmsScanVal = lv_obj_get_child(sr, 1);

  tpms_tile_refresh();

  char hcStr[16];
  snprintf(hcStr, sizeof(hcStr), "%d", tpms_heard_count());
  row(LV_SYMBOL_GPS, "Learn 4 tires", []() {
    tpms_learn_start();
    push(Scr::TpmsLearn);
  }, "LF-RF-RR-LR", C_GOLD);
  row(LV_SYMBOL_LIST, "Heard list", []() { push(Scr::TpmsHeard); }, hcStr,
      tpms_heard_count() ? C_GREEN : C_DIM);
  row(LV_SYMBOL_LOOP, "Wheel set", []() {
    tpms_set_active_set(tpms_radio_status().activeSet ^ 1u);
    ui_refresh();
  }, tpms_set_name(st.activeSet), C_GOLD);
  row(LV_SYMBOL_WIFI, "Radio mode", []() {
    uint8_t next = ((uint8_t)tpms_radio_status().mode + 1u) & 3u;
    tpms_radio_set_mode((TpmsRfMode)next);
    ui_refresh();
  }, tpms_mode_name(st.mode));

  char unitStr[16];
  snprintf(unitStr, sizeof(unitStr), "%s / %s", st.unitKpa ? "kPa" : "psi", st.tempFahrenheit ? "F" : "C");
  row(LV_SYMBOL_SETTINGS, "Units", []() {
    const TpmsRadioStatus& cur = tpms_radio_status();
    if (!cur.unitKpa && !cur.tempFahrenheit) tpms_set_units(false, true);
    else if (!cur.unitKpa && cur.tempFahrenheit) tpms_set_units(true, false);
    else tpms_set_units(false, false);
    ui_refresh();
  }, unitStr);

  row(LV_SYMBOL_EYE_OPEN, "Keep scanning", []() {
    tpms_radio_set_bg_scan(!tpms_radio_status().bgScan);
    ui_refresh();
  }, st.bgScan ? "on" : "off", st.bgScan ? C_GREEN : C_DIM);

  row(LV_SYMBOL_CHARGE, "RF status & self-test", []() { push(Scr::TpmsDiag); });
  row(LV_SYMBOL_DOWNLOAD, "RF sniffer (raw log)", []() { push(Scr::TpmsSniff); },
      tpms_sniffer_on() ? "REC" : "", tpms_sniffer_on() ? C_RED : C_DIM);
  row(LV_SYMBOL_POWER, "TPMS ON/OFF & BCM", []() { push(Scr::Tpms); });
  back_row();
}

static void scr_tpms_learn() {
  const TpmsRadioStatus& st = tpms_radio_status();
  if (st.learnStep >= 0 && st.learnStep < 4) {
    char hdr[64];
    snprintf(hdr, sizeof(hdr), "Step %d of 4: %s (%s)", st.learnStep + 1,
             tpms_corner_long(st.learnStep), tpms_corner_short(st.learnStep));
    note(hdr, C_GOLD, &lv_font_montserrat_16);
    s_tpmsDiagLbl = label(s_body, "", &lv_font_montserrat_14, C_TEXT);
    lv_label_set_long_mode(s_tpmsDiagLbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s_tpmsDiagLbl, LV_PCT(100));
    row(LV_SYMBOL_NEXT, "Skip this corner", []() { tpms_learn_skip_step(); ui_refresh(); });
    row(LV_SYMBOL_CLOSE, "Cancel", []() { tpms_learn_stop(); back(); });
  } else {
    char msg[128];
    snprintf(msg, sizeof(msg), "All 4 %s wheels configured!\nSaved to flash & SD card.",
             tpms_set_name(st.activeSet));
    note(msg, C_GREEN, &lv_font_montserrat_16);
    row(LV_SYMBOL_OK, "Done", []() { tpms_learn_stop(); back(); });
  }
}

static void scr_tpms_heard() {
  back_row();
  const TpmsRadioStatus& st = tpms_radio_status();
  const int n = tpms_heard_count();
  if (n <= 0) {
    note("No TPMS packets received yet.\nDrive briefly, use a 125 kHz LF trigger tool, or run RF status & self-test -> Simulate burst.");
    return;
  }
  for (int i = 0; i < n; i++) {
    const TpmsSensorEntry* e = tpms_heard_get(i);
    if (!e) continue;
    const int c = tpms_corner_of_id(e->id);
    char l[56], r[28], pStr[16], tStr[10];
    tpms_format_press(e->psi, e->kpa, st.unitKpa, pStr, sizeof(pStr));
    tpms_format_temp(e->tempC, st.tempFahrenheit, tStr, sizeof(tStr));
    if (c >= 0)
      snprintf(l, sizeof(l), "[%s] %0*lX  %s", tpms_corner_short(c), (int)e->idHexDigits, (unsigned long)e->id, pStr);
    else
      snprintf(l, sizeof(l), "%0*lX  %s", (int)e->idHexDigits, (unsigned long)e->id, pStr);
    snprintf(r, sizeof(r), "%s %ddB", tStr, e->rssiDbm);
    row(nullptr, l, [i]() { push(Scr::TpmsSensor, i); }, r, c >= 0 ? C_GOLD : C_DIM);
  }
}

static void scr_tpms_sensor() {
  back_row();
  const int idx = top().arg;
  const TpmsSensorEntry* e = tpms_heard_get(idx);
  if (!e) { note("Sensor entry expired."); return; }
  char rawHex[36] = "";
  int ro = 0;
  for (int i = 0; i < e->rawLen && ro + 4 < (int)sizeof(rawHex); i++)
    ro += snprintf(rawHex + ro, sizeof(rawHex) - ro, "%s%02X", i ? " " : "", e->raw[i]);

  const uint32_t ageS = (millis() - e->lastMs) / 1000u;
  char info[320];
  snprintf(info, sizeof(info),
           "ID: %0*lX  (%s, %.2f MHz)%s\n"
           "Pressure: %.2f psi  (%.1f kPa)\n"
           "Temp: %.1f C  (%.1f F)   RSSI: %d dBm\n"
           "Hits: %lu   Age: %lus   Flags: 0x%02X%s%s\n"
           "Raw: %s",
           (int)e->idHexDigits, (unsigned long)e->id, tpms_proto_name(e->proto), e->freqKhz / 1000.0f,
           e->simulated ? " [SIM]" : "",
           e->psi, e->kpa, e->tempC, e->tempC * 1.8f + 32.0f, e->rssiDbm,
           (unsigned long)e->count, (unsigned long)ageS, e->flags,
           e->learn ? " LEARN" : "", e->batteryLow ? " LOW-BAT" : "", rawHex);
  note(info, C_TEXT, &lv_font_montserrat_12);

  const uint32_t sid = e->id;
  for (int c = 0; c < TPMS_CORNERS; c++) {
    const bool cur = tpms_corner_of_id(sid) == c;
    char lbl[48];
    snprintf(lbl, sizeof(lbl), "Assign to %s (%s)", tpms_corner_long(c), tpms_corner_short(c));
    row(cur ? LV_SYMBOL_OK : LV_SYMBOL_PLUS, lbl, [c, sid]() {
      tpms_assign_corner(c, sid);
      char m[48];
      snprintf(m, sizeof(m), "Saved %08lX -> %s (%s)", (unsigned long)sid,
               tpms_corner_short(c), tpms_set_name(tpms_radio_status().activeSet));
      ui_toast(m);
      ui_refresh();
    }, cur ? "assigned" : nullptr, C_GOLD);
  }
}

static void tpms_diag_refresh() {
  if (!s_tpmsDiagLbl) return;
  const TpmsRadioStatus& st = tpms_radio_status();
  if (top().s == Scr::TpmsLearn) {
    char t[160];
    snprintf(t, sizeof(t),
             "Hold portable near %s tire stem & wake sensor.\n"
             "Live RF: %d dBm  (%s, %.2f MHz)",
             st.learnStep >= 0 && st.learnStep < 4 ? tpms_corner_short(st.learnStep) : "-",
             st.liveRssiDbm, st.activeFsk ? "FSK" : "OOK", st.activeFreqKhz / 1000.0f);
    lv_label_set_text(s_tpmsDiagLbl, t);
    return;
  }
  char t[260];
  snprintf(t, sizeof(t),
           "CC1101: %s (part 0x%02X, ver 0x%02X, state 0x%02X)\n"
           "Active: %.2f MHz %s  |  RF switch: %s\n"
           "Live RSSI: %d dBm  (peak %d dBm)\n"
           "Sync captures: %lu  |  Valid packets: %lu\n"
           "Last: %s",
           st.hwPresent ? "READY" : "NOT DETECTED", st.partnum, st.version, st.marcstate,
           st.activeFreqKhz / 1000.0f, st.activeFsk ? "2-FSK" : "ASK/OOK",
           st.activeFreqKhz < 380000 ? "315M (SW1=1,SW0=0)" : "433M (SW1=1,SW0=1)",
           st.liveRssiDbm, st.peakRssiDbm,
           (unsigned long)st.fifoCaptures, (unsigned long)st.validPackets,
           st.lastSummary[0] ? st.lastSummary : "-");
  lv_label_set_text(s_tpmsDiagLbl, t);
}

static void scr_tpms_sniff() {
  back_row();
  const bool on = tpms_sniffer_on();
  { char t[200];
    snprintf(t, sizeof(t),
             "Logs the raw pulses of every strong sensor burst the decoder does NOT recognize, "
             "to /tpms/sniff.csv on the SD card. Use it to capture an unknown sensor so its "
             "protocol can be added later. %lu burst(s) saved this session.",
             (unsigned long)tpms_sniffer_count());
    note(t, on ? C_GOLD : C_DIM); }
  row(LV_SYMBOL_POWER, "Raw sniffer logging", []() { tpms_sniffer_enable(!tpms_sniffer_on()); ui_refresh(); },
      on ? "ON" : "OFF", on ? C_GREEN : C_DIM);
  {
    const uint32_t saved = tpms_sniffer_count();
    char cv[16]; snprintf(cv, sizeof(cv), "%lu saved", (unsigned long)saved);
    row(LV_SYMBOL_TRASH, "Clear sniff log", []() {
      confirm("Erase the raw sniffer log?\nThis deletes every captured burst on the SD card.",
              []() { tpms_sniffer_clear(); });
    }, saved ? cv : "empty", saved ? C_GOLD : C_DIM);
  }
  if (!tpms_radio_status().scanning)
    note("Turn TPMS scanning on (TPMS Radio screen) so the sniffer has bursts to catch.", C_DIM);
  {
    uint16_t pr[8]; int rssi = 0; uint16_t half = 0; bool fsk = false;
    int n = tpms_copy_raw_burst(pr, 8, &rssi, &half, &fsk);
    char t[96];
    if (n > 0) snprintf(t, sizeof(t), "Last strong burst: %d dBm, %u us half-bit, %s", rssi, (unsigned)half, fsk ? "FSK" : "OOK");
    else snprintf(t, sizeof(t), "No strong unknown burst captured yet.");
    note(t);
  }
  note("Pull the log from http://<device-ip>/api/tpms_sniff on the same WiFi.", C_DIM);
}
static void scr_tpms_diag() {
  back_row();
  s_tpmsDiagLbl = label(s_body, "", &lv_font_montserrat_12, C_TEXT);
  lv_label_set_long_mode(s_tpmsDiagLbl, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(s_tpmsDiagLbl, LV_PCT(100));
  tpms_diag_refresh();

  row(LV_SYMBOL_CHARGE, "Simulate 4-tire test burst", []() {
    tpms_inject_demo_tires();
    ui_toast("Decoded 4 test Ford FSK frames");
    back();
  });
  row(LV_SYMBOL_SAVE, "Save TPMS report to SD", []() {
    char p[64];
    if (tpms_save_report(p, sizeof(p))) {
      char m[80];
      snprintf(m, sizeof(m), "Saved %s", p);
      ui_toast(m);
    } else ui_toast("No SD card mounted", true);
  });
  row(LV_SYMBOL_TRASH, "Clear heard sensors", []() {
    tpms_clear_heard();
    ui_toast("Cleared heard list");
    ui_refresh();
  });
  row(LV_SYMBOL_CLOSE, "Clear learned wheel IDs", []() {
    confirm("Clear all 4 learned sensor IDs in the active wheel set?", []() {
      tpms_clear_set(tpms_radio_status().activeSet);
      ui_toast("Cleared wheel set");
    });
  });
}

static void scr_tpms() {
  back_row();
  row(LV_SYMBOL_WIFI, "Open TPMS radio (CC1101)", []() {
    plat_inhibit_sleep(true);
    tpms_radio_set_scanning(true);
    push(Scr::TpmsRf);
  }, "315/433", C_GOLD);
  const int off = autofix_find("TPMS OFF"), on = autofix_find("TPMS ON");
  row(LV_SYMBOL_CLOSE, "TPMS OFF (no-sensor wheels)", [off]() {
    if (!need_link()) return;
    confirm("Turn tire pressure monitoring OFF?\nUse it only for wheels without sensors.", [off]() { app_autofix(off, true); });
  });
  row(LV_SYMBOL_OK, "TPMS ON", [on]() { if (need_link()) app_autofix(on, true); });
  row(LV_SYMBOL_EYE_OPEN, "Which is it now?", [off]() { if (need_link()) app_autofix(off, false); });
  row(LV_SYMBOL_DOWNLOAD, "Read BCM tire pressures (OBD)", []() { if (need_link()) app_tpms_probe(); });
  if (g_app.tpmsRead) {
    char bcm[220];
    snprintf(bcm, sizeof(bcm), "%s\n%s\n%s\n%s", g_app.tpms[0], g_app.tpms[1], g_app.tpms[2], g_app.tpms[3]);
    note(bcm, C_TEXT, &lv_font_montserrat_14);
  }
  if (g_app.fixReport && (g_app.fixSel == off || g_app.fixSel == on)) {
    if (!g_app.fixLastApply && g_app.fixSel == off)
      note(g_app.fixPending > 0 ? "TPMS is currently ON" : "TPMS is currently OFF", C_GOLD, &lv_font_montserrat_20);
    else note(g_app.fixSummary, C_TEXT, &lv_font_montserrat_16);
    auto rep = g_app.fixReport;
    row(LV_SYMBOL_FILE, "Full report", [rep]() { open_text("TPMS", *rep); });
  }
}

static void gauge_text(int i, char* out, size_t cap) {
  const LiveData& d = g_app.live;
  switch (i) {
    case 0: snprintf(out, cap, d.rpm >= 0 ? "%d" : "--", d.rpm); break;
    case 1: snprintf(out, cap, d.speedKph >= 0 ? "%d" : "--", d.speedKph); break;
    case 2: if (d.coolantC > -1000) snprintf(out, cap, "%d", d.coolantC); else snprintf(out, cap, "--"); break;
    case 3:
      if (d.mapKpa >= 0) snprintf(out, cap, "%.1f", (d.mapKpa - (d.baroKpa > 0 ? d.baroKpa : 101)) * 0.145f);
      else snprintf(out, cap, "--");
      break;
    case 4: snprintf(out, cap, d.throttlePct >= 0 ? "%d" : "--", d.throttlePct); break;
    case 5: if (d.ecuVolts > 0) snprintf(out, cap, "%.1f", d.ecuVolts); else snprintf(out, cap, "--"); break;
  }
}
static void scr_gauges() {
  static const char* names[6] = {"RPM", "km/h", "Coolant C", "Boost psi", "Throttle %", "Volts"};
  lv_obj_t* grid = lv_obj_create(s_body);
  lv_obj_remove_style_all(grid);
  lv_obj_set_size(grid, LV_PCT(100), 112);
  lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_style_pad_gap(grid, 4, 0);
  for (int i = 0; i < 6; i++) {
    lv_obj_t* c = lv_obj_create(grid);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, 98, 54);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, C_PANEL, 0);
    lv_obj_set_style_radius(c, 6, 0);
    lv_obj_t* n = label(c, names[i], &lv_font_montserrat_12, C_DIM);
    lv_obj_align(n, LV_ALIGN_TOP_MID, 0, 2);
    char v[16];
    gauge_text(i, v, sizeof(v));
    s_gauge[i] = label(c, v, &lv_font_montserrat_24, C_GOLD);
    lv_obj_align(s_gauge[i], LV_ALIGN_BOTTOM_MID, 0, -3);
  }
  if (g_app.linkStatus == LinkStatus::Connected && !g_app.liveActive) app_start_live();
  // Focus sink so Back works by knob press too.
  row(LV_SYMBOL_LEFT, "Back", back);
}

static void scr_batt() {
  back_row();
  row(LV_SYMBOL_POWER, "Cranking test", []() { if (need_link()) app_battery_test(1); });
  row(LV_SYMBOL_CHARGE, "Charging test", []() { if (need_link()) app_battery_test(2); });
  if (g_app.battKnown) {
    char t[200];
    snprintf(t, sizeof(t), "Rest %.2f V  Min %.2f V  Avg %.2f V\n%s", g_app.battRest, g_app.battMin, g_app.battAvg,
             g_app.battVerdict);
    note(t, C_TEXT);
  } else {
    note("Cranking: run it, then start the engine.\nCharging: engine running.");
  }
}

static void scr_factory() {
  back_row();
  row(LV_SYMBOL_REFRESH, "Check VIN + modules", []() { if (need_link()) app_factory_plan(); });
  if (g_app.frMsg[0]) note(g_app.frMsg, g_app.frVinOk ? C_GOLD : C_RED);
  if (!g_app.frPlan) return;
  if (g_app.frVinOk) {
    row(LV_SYMBOL_UPLOAD, "Restore selected", []() {
      int n = 0;
      for (auto& m : *g_app.frPlan) n += m.include;
      char t[96];
      snprintf(t, sizeof(t), "Write %d module%s back to factory?\nEach one is backed up first.", n, n == 1 ? "" : "s");
      confirm(t, []() { app_factory_restore(); });
    });
  }
  for (size_t i = 0; i < g_app.frPlan->size(); i++) {
    const FrModule& m = (*g_app.frPlan)[i];
    char t[48];
    snprintf(t, sizeof(t), "%s %03X", m.tag, m.addr);
    const bool can = g_app.frVinOk && (m.forceable || m.include);
    row(m.include ? LV_SYMBOL_OK : LV_SYMBOL_MINUS, t, [i, can]() {
      if (!can || !g_app.frPlan) return;
      (*g_app.frPlan)[i].include = !(*g_app.frPlan)[i].include;
      ui_refresh();
    }, m.include ? "restore" : (m.diff ? "skip" : "ok"), m.include ? C_GOLD : C_DIM);
  }
}

static void scr_reports() {
  back_row();
  int n = plat_list_sd("/reports", ".txt", s_reportList, sizeof(s_reportList));
  if (n <= 0) { note("No reports on the SD card yet."); return; }
  // Newest last on the card: list in reverse.
  std::vector<std::string> files;
  for (char* p = s_reportList; *p;) {
    char* e = strchr(p, '\n');
    files.push_back(e ? std::string(p, e - p) : std::string(p));
    if (!e) break;
    p = e + 1;
  }
  for (int i = (int)files.size() - 1; i >= 0; i--) {
    const std::string path = files[i];
    const char* base = strrchr(path.c_str(), '/');
    row(LV_SYMBOL_FILE, base ? base + 1 : path.c_str(), [path]() {
      char sdp[112];
      snprintf(sdp, sizeof(sdp), "/sd%s", path.c_str());
      char* t = plat_read_file(sdp);
      if (!t) { ui_toast("Could not read it", true); return; }
      std::string s(t);
      free(t);
      if (s.size() > 12000) s.resize(12000);
      open_text("Report", s);
    });
  }
}

// Text viewer: the knob scrolls (the scroll box is in edit mode), press or Back leaves.
static void text_key(lv_event_t* e) {
  const uint32_t k = lv_event_get_key(e);
  if (!s_scroll) return;
  if (k == LV_KEY_RIGHT || k == LV_KEY_DOWN) lv_obj_scroll_by_bounded(s_scroll, 0, -40, LV_ANIM_ON);
  else if (k == LV_KEY_LEFT || k == LV_KEY_UP) lv_obj_scroll_by_bounded(s_scroll, 0, 40, LV_ANIM_ON);
}
static void text_click(lv_event_t*) { back(); }
static void scr_text() {
  s_scroll = lv_obj_create(s_body);
  lv_obj_remove_style_all(s_scroll);
  lv_obj_set_size(s_scroll, LV_PCT(100), LV_PCT(100));
  lv_obj_set_scroll_dir(s_scroll, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(s_scroll, LV_SCROLLBAR_MODE_ON);
  lv_obj_t* l = label(s_scroll, s_text.c_str(), &lv_font_montserrat_12, C_TEXT);
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(l, 300);
  lv_obj_add_event_cb(s_scroll, text_key, LV_EVENT_KEY, nullptr);
  lv_obj_add_event_cb(s_scroll, text_click, LV_EVENT_CLICKED, nullptr);
  lv_group_add_obj(s_group, s_scroll);
  lv_group_focus_obj(s_scroll);
  lv_group_set_editing(s_group, true);
}

// Value editor: knob changes, press saves.
struct ValueEdit { const char* title; int lo, hi, step; const char* unit; std::function<void(int)> live, save; };
static ValueEdit s_ve;
static void value_show() {
  if (!s_valueLbl) return;
  char t[32];
  const bool sleep = s_ve.unit && !strcmp(s_ve.unit, "sleep");
  if (sleep && s_editVal == 0) snprintf(t, sizeof(t), "Never");
  else snprintf(t, sizeof(t), "%d%s", s_editVal, sleep ? " s" : (s_ve.unit ? s_ve.unit : ""));
  lv_label_set_text(s_valueLbl, t);
}
static void value_key(lv_event_t* e) {
  const uint32_t k = lv_event_get_key(e);
  int d = (k == LV_KEY_RIGHT || k == LV_KEY_UP) ? 1 : (k == LV_KEY_LEFT || k == LV_KEY_DOWN) ? -1 : 0;
  if (!d) return;
  s_editVal = constrain(s_editVal + d * s_ve.step, s_ve.lo, s_ve.hi);
  if (s_ve.live) s_ve.live(s_editVal);
  value_show();
  beep(3000, 4);
}
static void value_click(lv_event_t*) {
  if (s_ve.save) s_ve.save(s_editVal);
  ui_toast("Saved");
  back();
}
static void scr_value(const ValueEdit& ve, int cur) {
  s_ve = ve;
  s_editVal = cur;
  note(ve.title, C_DIM, &lv_font_montserrat_16);
  lv_obj_t* box = lv_obj_create(s_body);
  lv_obj_remove_style_all(box);
  lv_obj_set_size(box, LV_PCT(100), 80);
  s_valueLbl = label(box, "", &lv_font_montserrat_28, C_GOLD);
  lv_obj_center(s_valueLbl);
  value_show();
  note("Turn to change, press to save, side key to cancel.");
  lv_obj_add_event_cb(box, value_key, LV_EVENT_KEY, nullptr);
  lv_obj_add_event_cb(box, value_click, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
  lv_group_add_obj(s_group, box);
  lv_group_focus_obj(box);
  lv_group_set_editing(s_group, true);
}

static void scr_settings() {
  back_row();
  char v[32];
  snprintf(v, sizeof(v), "%d%%", embed_brightness() * 100 / 255);
  row(LV_SYMBOL_IMAGE, "Brightness", []() { push(Scr::Brightness); }, v);
  if (g_app.set.sleepSec) snprintf(v, sizeof(v), "%d s", g_app.set.sleepSec); else snprintf(v, sizeof(v), "never");
  row(LV_SYMBOL_EYE_CLOSE, "Screen off after", []() { push(Scr::Sleep); }, v);
  row(LV_SYMBOL_BLUETOOTH, "Auto-connect", []() {
    g_app.set.autoLink = !g_app.set.autoLink; plat_settings_changed(); ui_refresh(); }, g_app.set.autoLink ? "on" : "off");
  row(LV_SYMBOL_AUDIO, "Beeps", []() {
    bool on = !plat_flag_get("beep", true); plat_flag_set("beep", on); beep_enable(on); ui_refresh(); },
      plat_flag_get("beep", true) ? "on" : "off");
  snprintf(v, sizeof(v), "%d", plat_flag_get("ledoff", false) ? 0 : 1);
  row(LV_SYMBOL_TINT, "LED ring", []() { push(Scr::LedLevel); }, plat_flag_get("ledoff", false) ? "off" : "on");
  row(LV_SYMBOL_IMAGE, "Theme", []() { push(Scr::Theme); }, s_pal->name);
  row(LV_SYMBOL_REFRESH, "Knob", []() { push(Scr::Knob); });
  row(LV_SYMBOL_LOOP, "Flip screen", []() {
    g_app.set.rotation = g_app.set.rotation == 2 ? 0 : 2; plat_settings_changed(); display_set_rotation(g_app.set.rotation); },
      g_app.set.rotation == 2 ? "flipped" : "normal");
  {
    const BattInfo& b = power_info();
    char cv[40];
    if (b.mv > 0)
      snprintf(cv, sizeof(cv), "%.2fV  %d%%%s", b.mv / 1000.0f, b.pct < 0 ? 0 : b.pct,
               b.estimated ? " est" : "");
    else
      snprintf(cv, sizeof(cv), "%s", b.charging ? "charging" : "--");
    row(LV_SYMBOL_BATTERY_FULL, "Cell", nullptr, cv,
        b.estimated ? C_GOLD : (b.gauge ? C_GREEN : C_DIM));
  }
  snprintf(v, sizeof(v), "%d mAh", power_info().designMah);
  row(LV_SYMBOL_BATTERY_3, "Battery size", []() { push(Scr::Capacity); }, power_info().gauge ? v : "-");
  row(LV_SYMBOL_DOWNLOAD, "Firmware updates", []() { push(Scr::Firmware); });
  row(LV_SYMBOL_WARNING, "Shop mode (no writes)", []() { app_set_shop_mode(!g_app.shopMode); ui_refresh(); },
      g_app.shopMode ? "ON" : "off", g_app.shopMode ? C_GOLD : C_DIM);
  row(LV_SYMBOL_EDIT, "Expert mode", []() {
    g_app.set.expert = !g_app.set.expert; plat_settings_changed(); ui_refresh(); }, g_app.set.expert ? "ON" : "off",
      g_app.set.expert ? C_RED : C_DIM);
  WifiInfo w;
  plat_wifi_info(&w);
  if (w.connected) snprintf(v, sizeof(v), "%s", w.ip);
  row(LV_SYMBOL_WIFI, "WiFi", []() { push(Scr::Wifi); },
      ota_setup_ap_active() ? "setup" : w.connected ? v : (g_app.set.wifiSsid[0] ? "not joined" : "not set"));
  row(LV_SYMBOL_POWER, "Power off", []() {
    confirm("Turn the T-Embed off?\nPlug in USB to turn it back on.", []() { tpms_radio_sleep(); leds_off(); display_backlight(false); power_off(); });
  });
}

static void set_epd(uint8_t e) {
  plat_flag_set("enc4", e == 4);
  plat_flag_set("enc1", e == 1);
  enc_config(e, enc_inverted());
}
static void scr_knob() {
  back_row();
  row(LV_SYMBOL_GPS, "Calibrate (10 clicks)", []() { push(Scr::KnobCal); });
  row(LV_SYMBOL_SHUFFLE, "Direction", []() {
    bool inv = !enc_inverted(); plat_flag_set("encinv", inv); enc_config(enc_edges_per_detent(), inv); ui_refresh(); },
      enc_inverted() ? "reversed" : "normal");
  char v[24];
  snprintf(v, sizeof(v), "%d edge%s", enc_edges_per_detent(), enc_edges_per_detent() == 1 ? "" : "s");
  row(LV_SYMBOL_SETTINGS, "Edges per click", []() {
    uint8_t e = enc_edges_per_detent();
    set_epd(e == 1 ? 2 : e == 2 ? 4 : 1);
    ui_refresh();
  }, v);
  row(LV_SYMBOL_EYE_OPEN, "Knob test", []() { push(Scr::KnobTest); });
  note("Calibrate measures your knob: one click = exactly one row. Turn it 10 clicks one way and press.");
}

// Calibration: count raw edges over 10 felt clicks, then pick 1 / 2 / 4 edges per click.
static uint32_t s_calBase = 0;
static void cal_click(lv_event_t*) {
  const EncStats st = enc_stats();
  const uint32_t edges = st.edges - s_calBase;
  if (edges < 8) { ui_toast("Turn it 10 clicks first, then press"); return; }
  const float per = edges / 10.0f;
  const uint8_t e = per < 1.5f ? 1 : per < 3.0f ? 2 : 4;
  set_epd(e);
  char t[96];
  snprintf(t, sizeof(t), "%lu edges / 10 clicks = %.1f -> %d per click. Saved.", (unsigned long)edges, per, e);
  ui_toast(t);
  back();
}
static void scr_knob_cal() {
  s_calBase = enc_stats().edges;
  s_knobLbl = label(s_body, "", &lv_font_montserrat_20, C_GOLD);
  note("Turn the knob exactly 10 clicks in one direction (any speed), then press it.", C_TEXT, &lv_font_montserrat_16);
  lv_obj_t* sink = lv_obj_create(s_body);
  lv_obj_remove_style_all(sink);
  lv_obj_set_size(sink, 1, 1);
  lv_obj_add_flag(sink, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(sink, cal_click, LV_EVENT_CLICKED, nullptr);
  lv_group_add_obj(s_group, sink);
  lv_group_focus_obj(sink);
  lv_group_set_editing(s_group, true);
}

// Themes + a colour test card.
static int s_pendingTheme = -1;
static void scr_theme() {
  back_row();
  row(LV_SYMBOL_IMAGE, "Colour test card", []() { push(Scr::ColorTest); });
  for (int i = 0; i < kThemeCount; i++) {
    char sw[48];
    snprintf(sw, sizeof(sw), "#%06lX " LV_SYMBOL_STOP "##%06lX " LV_SYMBOL_STOP "#%s", (unsigned long)kThemes[i].accent,
             (unsigned long)kThemes[i].panel, &kThemes[i] == s_pal ? "  " LV_SYMBOL_OK : "");
    lv_obj_t* r = row(nullptr, kThemes[i].name, [i]() { s_pendingTheme = i; });
    lv_obj_t* v = label(r, sw, &lv_font_montserrat_16, C_TEXT);
    lv_label_set_recolor(v, true);
    lv_obj_align(v, LV_ALIGN_RIGHT_MID, 0, 0);
  }
}
static void scr_color_test() {
  // Pure primaries + white/grey steps + a hue strip: red/blue swaps or washed-out greys show at once.
  lv_obj_t* box = lv_obj_create(s_body);
  lv_obj_remove_style_all(box);
  lv_obj_set_size(box, LV_PCT(100), 112);
  static const uint32_t prim[] = {0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00, 0x00FFFF, 0xFF00FF, 0xFFFFFF, 0x000000};
  static const char* names[] = {"R", "G", "B", "Y", "C", "M", "W", "K"};
  for (int i = 0; i < 8; i++) {
    lv_obj_t* c = lv_obj_create(box);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, 38, 34);
    lv_obj_set_pos(c, i * 39, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, lv_color_hex(prim[i]), 0);
    lv_obj_t* l = label(c, names[i], &lv_font_montserrat_14, lv_color_hex(i == 6 || i == 3 || i == 4 ? 0x000000 : 0xFFFFFF));
    lv_obj_center(l);
  }
  for (int i = 0; i < 16; i++) {   // grey ramp
    lv_obj_t* c = lv_obj_create(box);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, 19, 22);
    lv_obj_set_pos(c, i * 19 + 4, 38);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, lv_color_make(i * 17, i * 17, i * 17), 0);
  }
  for (int i = 0; i < 32; i++) {   // hue strip
    lv_obj_t* c = lv_obj_create(box);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, 10, 22);
    lv_obj_set_pos(c, i * 10, 64);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(c, lv_color_hsv_to_rgb(i * 360 / 32, 100, 100), 0);
  }
  lv_obj_t* t = label(box, "Red Green Blue - text 14 px", &lv_font_montserrat_14, C_TEXT);
  lv_obj_set_pos(t, 4, 90);
  row(LV_SYMBOL_LEFT, "Back  (left box must be RED)", back);
}

static void knob_test_key(lv_event_t*) {}

static void scr_wifi() {
  back_row();
  WifiInfo w;
  plat_wifi_info(&w);
  if (ota_setup_ap_active()) {
    lv_obj_t* box = lv_obj_create(s_body);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, LV_PCT(100), 112);
    char qr[96];
    snprintf(qr, sizeof(qr), "WIFI:T:WPA;S:%s;P:%s;;", ota_setup_ap_ssid(), ota_setup_ap_pass());
    lv_obj_t* q = lv_qrcode_create(box, 104, lv_color_hex(0x000000), lv_color_hex(0xFFFFFF));
    lv_qrcode_update(q, qr, strlen(qr));
    lv_obj_set_style_border_width(q, 4, 0);
    lv_obj_set_style_border_color(q, lv_color_hex(0xFFFFFF), 0);
    lv_obj_align(q, LV_ALIGN_LEFT_MID, 2, 0);
    char t[200];
    snprintf(t, sizeof(t), "Scan with your phone camera, or join:\n%s\npassword %s\nA setup page opens (or go to 192.168.4.1).",
             ota_setup_ap_ssid(), ota_setup_ap_pass());
    lv_obj_t* l = label(box, t, &lv_font_montserrat_14, C_TEXT);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, 190);
    lv_obj_align(l, LV_ALIGN_RIGHT_MID, 0, 0);
    if (g_app.set.wifiSsid[0]) {
      char st[160];
      const char* e = ota_last_wifi_error();
      snprintf(st, sizeof(st), "Joining \"%s\": %s", g_app.set.wifiSsid, e[0] ? e : (w.connected ? "connected" : "trying..."));
      note(st, e[0] ? C_RED : C_GOLD, &lv_font_montserrat_14);
    }
  } else {
    char t[200];
    if (w.connected) snprintf(t, sizeof(t), "Connected to %s\nIP %s   %d dBm\nWeb page: http://%s/ui", w.ssid, w.ip, w.rssi, w.ip);
    else if (g_app.set.wifiSsid[0]) snprintf(t, sizeof(t), "Trying to join \"%s\"...\n%s", g_app.set.wifiSsid, ota_status());
    else snprintf(t, sizeof(t), "No network set yet.");
    note(t, C_TEXT, &lv_font_montserrat_14);
    row(LV_SYMBOL_WIFI, w.connected ? "Change network (hotspot)" : "Set up with phone (hotspot)",
        []() { ota_setup_ap_start(); ui_refresh(); });
  }
}
static void scr_knob_test() {
  s_knobLbl = label(s_body, "", &lv_font_montserrat_16, C_TEXT);
  lv_label_set_long_mode(s_knobLbl, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(s_knobLbl, LV_PCT(100));
  note("Turn slowly, then fast. 'clicks' must match what you feel. Press or side key = back.");
  lv_obj_t* sink = lv_obj_create(s_body);
  lv_obj_remove_style_all(sink);
  lv_obj_set_size(sink, 1, 1);
  lv_obj_add_flag(sink, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(sink, knob_test_key, LV_EVENT_KEY, nullptr);
  lv_obj_add_event_cb(sink, text_click, LV_EVENT_CLICKED, nullptr);
  lv_group_add_obj(s_group, sink);
  lv_group_focus_obj(sink);
  lv_group_set_editing(s_group, true);
}

static void scr_firmware() {
  back_row();
  char v[48];
  snprintf(v, sizeof(v), "build %d", FW_BUILD);
  row(LV_SYMBOL_REFRESH, "Check GitHub", []() { app_fw_check(); }, v);
  if (g_app.fwChecked) {
    snprintf(v, sizeof(v), "latest %d", g_app.fw.tabletBuild);
    row(LV_SYMBOL_DOWNLOAD, "Update this device", []() {
      if (g_app.fw.tabletBuild <= FW_BUILD) { ui_toast("Already up to date"); return; }
      app_fw_update_tablet();
    }, v, g_app.fw.tabletBuild > FW_BUILD ? C_GOLD : C_DIM);
    snprintf(v, sizeof(v), "%s -> %s", plat_dongle_fw()[0] ? plat_dongle_fw() : "?", g_app.fw.dongleVersion);
    row(LV_SYMBOL_DOWNLOAD, "Update dongle", []() { if (need_link()) app_fw_update_dongle(); }, v);
  }
  if (g_app.fwMsg[0]) note(g_app.fwMsg);
  note("Updates also install by themselves while idle on WiFi (not connected to a car).");
}

static void scr_about() {
  back_row();
  const BattInfo& b = power_info();
  WifiInfo w;
  plat_wifi_info(&w);
  char t[420];
  const TpmsRadioStatus& tr = tpms_radio_status();
  snprintf(t, sizeof(t),
           "Ford As-Built Portable  v" FAB_VERSION "  (build %d)\nLilyGO T-Embed CC1101  |  RF: %s (v0x%02X)\n\nBattery: %d%%%s  %.2f V  %+d mA\n"
           "Capacity %d / %d mAh  %s%s\nWiFi: %s  %s\nDongle: %s",
           FW_BUILD, tr.hwPresent ? "CC1101 OK" : "no CC1101", tr.version,
           b.pct, b.estimated ? " est" : "", b.mv / 1000.0f, b.ma, b.fullMah, b.designMah, b.usb ? "USB " : "",
           b.charging ? "charging" : b.full ? "full" : "", w.connected ? w.ssid : "off", w.connected ? w.ip : "",
           plat_dongle_fw()[0] ? plat_dongle_fw() : "-");
  note(t, C_TEXT, &lv_font_montserrat_12);
}

static void scr_confirm() {
  note(s_confirmText.c_str(), C_TEXT, &lv_font_montserrat_16);
  row(LV_SYMBOL_CLOSE, "Cancel", back);
  row(LV_SYMBOL_OK, "Yes, do it", []() {
    auto fn = s_confirmYes;
    back();
    if (fn) fn();
  });
}

// ------------------------------------------------------------------ frame
static const char* title_of(Scr s) {
  switch (s) {
    case Scr::Home: return "AS-BUILT";
    case Scr::Vehicle: return "Vehicle";
    case Scr::Modules: case Scr::Module: return "Modules";
    case Scr::Dtcs: case Scr::DtcMod: return "Trouble codes";
    case Scr::Tools: return "Tools";
    case Scr::AutoFix: case Scr::Recipe: return "Auto-Fix";
    case Scr::Tpms: return "TPMS";
    case Scr::TpmsRf: return "TPMS Radio";
    case Scr::TpmsSniff: return "RF Sniffer";
    case Scr::TpmsLearn: return "Learn Tires";
    case Scr::TpmsHeard: return "Heard Sensors";
    case Scr::TpmsSensor: return "TPMS Sensor";
    case Scr::TpmsDiag: return "CC1101 RF";
    case Scr::Gauges: return "Live";
    case Scr::Odometer: return "Odometer";
    case Scr::Controls: return "Car Controls";
    case Scr::Privacy: return "Privacy";
    case Scr::CtrlSlot: return "Button";
    case Scr::AbCats: return "Settings";
    case Scr::AbFeats: return s_abCat.empty() ? "Changed" : "Settings";
    case Scr::AbFeat: return "Setting";
    case Scr::AbLines: return "Lines";
    case Scr::AbDigits: return "Digits";
    case Scr::AbDigitVal: return "Set digit";
    case Scr::OdoEdit: return "Program km";
    case Scr::BattTest: return "Car battery";
    case Scr::Factory: return "Factory restore";
    case Scr::Reports: return "Reports";
    case Scr::Text: return s_textTitle.c_str();
    case Scr::Settings: case Scr::Brightness: case Scr::Sleep: case Scr::LedLevel: case Scr::Capacity: return "Settings";
    case Scr::Knob: case Scr::KnobTest: case Scr::KnobCal: return "Knob";
    case Scr::Theme: case Scr::ColorTest: return "Theme";
    case Scr::Wifi: return "WiFi";
    case Scr::Firmware: return "Updates";
    case Scr::About: return "About";
    case Scr::Confirm: return "Are you sure?";
  }
  return "";
}

static void rebuild() {
  s_rebuildPending = false;
  if (!s_body) return;
  lv_group_remove_all_objs(s_group);
  lv_group_set_editing(s_group, false);
  lv_obj_clean(s_body);
  s_actions.clear();
  s_rows.clear();
  s_scroll = nullptr;
  s_valueLbl = nullptr;
  s_odoLbl = nullptr;
  s_abLineLbl = nullptr;
  s_abExplLbl = nullptr;
  s_knobLbl = nullptr;
  for (auto& g : s_gauge) g = nullptr;
  for (int i = 0; i < 4; i++) s_tpmsTop[i] = s_tpmsSub[i] = s_tpmsVal[i] = s_tpmsTag[i] = s_tpmsTile[i] = nullptr;
  s_tpmsScanVal = nullptr;
  s_tpmsDiagLbl = nullptr;
  lv_obj_scroll_to_y(s_body, 0, LV_ANIM_OFF);
  lv_label_set_text(s_title, title_of(top().s));
  switch (top().s) {
    case Scr::Home: scr_home(); break;
    case Scr::Vehicle: scr_vehicle(); break;
    case Scr::Modules: scr_modules(); break;
    case Scr::Module: scr_module(); break;
    case Scr::Dtcs: scr_dtcs(); break;
    case Scr::DtcMod: scr_dtc_mod(); break;
    case Scr::Tools: scr_tools(); break;
    case Scr::AutoFix: scr_autofix(); break;
    case Scr::Recipe: scr_recipe(); break;
    case Scr::Tpms: scr_tpms(); break;
    case Scr::TpmsRf: scr_tpms_rf(); break;
    case Scr::TpmsLearn: scr_tpms_learn(); break;
    case Scr::TpmsHeard: scr_tpms_heard(); break;
    case Scr::TpmsSensor: scr_tpms_sensor(); break;
    case Scr::TpmsDiag: scr_tpms_diag(); break;
    case Scr::TpmsSniff: scr_tpms_sniff(); break;
    case Scr::Gauges: scr_gauges(); break;
    case Scr::Odometer: scr_odometer(); break;
    case Scr::Controls: scr_controls(); break;
    case Scr::Privacy: scr_privacy(); break;
    case Scr::CtrlSlot: scr_ctrl_slot(); break;
    case Scr::AbCats: scr_ab_cats(); break;
    case Scr::AbFeats: scr_ab_feats(); break;
    case Scr::AbFeat: scr_ab_feat(); break;
    case Scr::AbLines: scr_ab_lines(); break;
    case Scr::AbDigits: scr_ab_digits(); break;
    case Scr::AbDigitVal: scr_ab_digit_val(); break;
    case Scr::OdoEdit: scr_odo_edit(); break;
    case Scr::BattTest: scr_batt(); break;
    case Scr::Factory: scr_factory(); break;
    case Scr::Reports: scr_reports(); break;
    case Scr::Text: scr_text(); break;
    case Scr::Settings: scr_settings(); break;
    case Scr::Brightness:
      scr_value({"Screen brightness", 10, 100, 5, "%", [](int v) { embed_set_brightness(v * 255 / 100); },
                 [](int v) { plat_kv_set_int("brightness", v); }},
                embed_brightness() * 100 / 255);
      break;
    case Scr::Sleep:
      scr_value({"Screen off after (0 = never)", 0, 600, 15, "sleep", nullptr,
                 [](int v) { g_app.set.sleepSec = v; plat_settings_changed(); }}, g_app.set.sleepSec);
      break;
    case Scr::LedLevel:
      scr_value({"LED ring brightness (0 = off)", 0, 100, 10, "%", [](int v) { leds_set_level(v * 255 / 100); leds_status(212, 175, 55, 0); },
                 [](int v) { plat_flag_set("ledoff", v == 0); plat_kv_set_int("ledlevel", v); }},
                plat_kv_get_int("ledlevel", 25));
      break;
    case Scr::Capacity:
      scr_value({"Battery capacity (Molicel P45 = 4500)", 1000, 6000, 100, " mAh", nullptr,
                 [](int v) {
                   plat_kv_set_int("battmah", v);
                   ui_toast(power_set_capacity((uint16_t)v) ? "Battery gauge updated" : "Gauge did not accept it", false);
                 }},
                power_info().designMah > 0 ? power_info().designMah : 4500);
      break;
    case Scr::Knob: scr_knob(); break;
    case Scr::KnobTest: scr_knob_test(); break;
    case Scr::KnobCal: scr_knob_cal(); break;
    case Scr::Theme: scr_theme(); break;
    case Scr::Wifi: scr_wifi(); break;
    case Scr::ColorTest: scr_color_test(); break;
    case Scr::Firmware: scr_firmware(); break;
    case Scr::About: scr_about(); break;
    case Scr::Confirm: scr_confirm(); break;
  }
  // Restore focus (first real row by default; skip "Back").
  if (!s_rows.empty() && !lv_group_get_editing(s_group)) {
    int f = top().focus;
    if (f < 0 || f >= (int)s_rows.size()) f = (s_rows.size() > 1 && top().s != Scr::Home && top().s != Scr::Confirm && top().s != Scr::TpmsRf && top().s != Scr::TpmsLearn) ? 1 : 0;
    lv_group_focus_obj(s_rows[f]);
  }
}

// ------------------------------------------------------------------ status bar + timers
static void update_status() {
  char t[96];
  const BattInfo& b = power_info();
  const char* batt = b.pct >= 80 ? LV_SYMBOL_BATTERY_FULL : b.pct >= 55 ? LV_SYMBOL_BATTERY_3 : b.pct >= 30 ? LV_SYMBOL_BATTERY_2
                     : b.pct >= 10 ? LV_SYMBOL_BATTERY_1 : LV_SYMBOL_BATTERY_EMPTY;
  WifiInfo w;
  plat_wifi_info(&w);
  char volts[12] = "";
  if (g_app.linkStatus == LinkStatus::Connected && g_app.dstatKnown && g_app.dstatSupplyValid && !g_app.dstatUsbOnly)
    snprintf(volts, sizeof(volts), "%.1fV ", g_app.dstatSupplyV);
  char bt[24];
  snprintf(bt, sizeof(bt), "#%06lX " LV_SYMBOL_BLUETOOTH "# ",
           (unsigned long)(g_app.linkStatus == LinkStatus::Connected ? s_pal->green : g_app.autoLinking ? s_pal->blue : s_pal->dim));
  snprintf(t, sizeof(t), "%s%s%s %s%s%d%%%s", volts, bt,
           w.connected ? LV_SYMBOL_WIFI " " : "", b.charging ? LV_SYMBOL_CHARGE : "", batt, b.pct < 0 ? 0 : b.pct,
           b.estimated ? "~" : "");
  lv_label_set_text(s_stat, t);
}

static void apply_theme(int i);
static void ui_tick(lv_timer_t*) {
  static bool lastBack = false;
  const bool bk = back_key_down();
  if (bk && !lastBack) {
    motion_note_activity();
    if (g_app.busy) ui_toast("Busy - please wait");
    else back();
  }
  lastBack = bk;
  if (s_toast && s_toastUntil && millis() > s_toastUntil) {
    lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
    s_toastUntil = 0;
  }
  if (s_knobLbl && top().s == Scr::KnobCal) {
    char t[64];
    snprintf(t, sizeof(t), "edges counted: %lu", (unsigned long)(enc_stats().edges - s_calBase));
    lv_label_set_text(s_knobLbl, t);
  } else if (s_knobLbl) {
    EncStats st = enc_stats();
    char t[160];
    snprintf(t, sizeof(t), "clicks %ld   edges %lu\nignored bounce %lu   bad edges %lu\nA/B now %d%d   %d steps/click%s",
             (long)st.detents, (unsigned long)st.edges, (unsigned long)st.bounced, (unsigned long)st.rejected,
             (st.state >> 1) & 1, st.state & 1, enc_edges_per_detent(), enc_inverted() ? "  reversed" : "");
    lv_label_set_text(s_knobLbl, t);
  }
  if (s_tpmsDiagLbl && (top().s == Scr::TpmsDiag || top().s == Scr::TpmsLearn)) tpms_diag_refresh();
  if (s_pendingTheme >= 0) { int t = s_pendingTheme; s_pendingTheme = -1; apply_theme(t); return; }
  if (s_rebuildPending) rebuild();
}

static void status_tick(lv_timer_t*) {
  update_status();
  static int n = 0;
  if (top().s == Scr::TpmsRf) tpms_tile_refresh();
  if ((top().s == Scr::Wifi || top().s == Scr::About) && ++n % 3 == 0) ui_refresh();   // live join progress / battery
  app_poll_dongle_status(false);
  app_auto_update_tick();
  // LED ring: link state when idle.
  if (!g_app.busy && !plat_flag_get("ledoff", false)) {
    if (g_app.linkStatus == LinkStatus::Connected) leds_status(60, 200, 120, 0);
    else if (g_app.linkStatus == LinkStatus::Connecting) leds_status(78, 161, 255, 2);
    else leds_status(212, 175, 55, 1);
  }
}

// ------------------------------------------------------------------ public UI API
static void build_chrome() {
  lv_obj_t* scr = lv_scr_act();
  lv_obj_clean(scr);
  lv_obj_set_style_bg_color(scr, C_BG, 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  s_bar = lv_obj_create(scr);
  lv_obj_remove_style_all(s_bar);
  lv_obj_set_size(s_bar, LCD_H_RES, BAR_H);
  lv_obj_set_style_bg_opa(s_bar, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(s_bar, C_BAR, 0);
  lv_obj_set_style_border_side(s_bar, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_border_width(s_bar, 1, 0);
  lv_obj_set_style_border_color(s_bar, C_GOLD, 0);
  s_title = label(s_bar, "AS-BUILT", &lv_font_montserrat_14, C_GOLD);
  lv_obj_align(s_title, LV_ALIGN_LEFT_MID, 6, 0);
  s_stat = label(s_bar, "", &lv_font_montserrat_14, C_TEXT);
  lv_label_set_recolor(s_stat, true);
  lv_obj_align(s_stat, LV_ALIGN_RIGHT_MID, -6, 0);

  s_body = lv_obj_create(scr);
  lv_obj_remove_style_all(s_body);
  lv_obj_set_pos(s_body, 0, BAR_H + 1);
  lv_obj_set_size(s_body, LCD_H_RES, LCD_V_RES - BAR_H - 1);
  lv_obj_set_style_pad_all(s_body, 4, 0);
  lv_obj_set_style_pad_row(s_body, 4, 0);
  lv_obj_set_flex_flow(s_body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_scroll_dir(s_body, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(s_body, LV_SCROLLBAR_MODE_ACTIVE);

  s_toast = lv_label_create(scr);
  lv_obj_set_style_bg_opa(s_toast, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(s_toast, C_PANEL, 0);
  lv_obj_set_style_border_width(s_toast, 1, 0);
  lv_obj_set_style_border_color(s_toast, C_GOLD, 0);
  lv_obj_set_style_radius(s_toast, 6, 0);
  lv_obj_set_style_pad_all(s_toast, 6, 0);
  lv_obj_set_style_text_font(s_toast, &lv_font_montserrat_14, 0);
  lv_obj_set_style_text_color(s_toast, C_TEXT, 0);
  lv_obj_set_width(s_toast, 300);
  lv_label_set_long_mode(s_toast, LV_LABEL_LONG_WRAP);
  lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, -4);
  lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);

  s_busy = lv_obj_create(scr);
  lv_obj_remove_style_all(s_busy);
  lv_obj_set_size(s_busy, 300, 74);
  lv_obj_center(s_busy);
  lv_obj_set_style_bg_opa(s_busy, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(s_busy, C_PANEL, 0);
  lv_obj_set_style_border_width(s_busy, 2, 0);
  lv_obj_set_style_border_color(s_busy, C_GOLD, 0);
  lv_obj_set_style_radius(s_busy, 8, 0);
  s_busyLbl = label(s_busy, "", &lv_font_montserrat_16, C_TEXT);
  lv_obj_set_width(s_busyLbl, 280);
  lv_label_set_long_mode(s_busyLbl, LV_LABEL_LONG_DOT);
  lv_obj_align(s_busyLbl, LV_ALIGN_TOP_MID, 0, 12);
  s_busyBar = lv_bar_create(s_busy);
  lv_obj_set_size(s_busyBar, 270, 10);
  lv_obj_align(s_busyBar, LV_ALIGN_BOTTOM_MID, 0, -14);
  lv_obj_set_style_bg_color(s_busyBar, C_FOCUS, 0);
  lv_obj_set_style_bg_color(s_busyBar, C_GOLD, LV_PART_INDICATOR);
  lv_obj_add_flag(s_busy, LV_OBJ_FLAG_HIDDEN);

}

static void apply_theme(int i) {
  if (i < 0 || i >= kThemeCount) i = 0;
  s_pal = &kThemes[i];
  plat_kv_set_int("theme", i);
  lv_group_remove_all_objs(s_group);
  s_body = nullptr;
  build_chrome();
  if (!s_stack.empty()) top().focus = -1;
  rebuild();
  update_status();
}

void ui_init() {
  s_root = lv_scr_act();
  s_pal = &kThemes[constrain(plat_kv_get_int("theme", 0), 0, kThemeCount - 1)];
  s_group = lv_group_create();
  lv_group_set_wrap(s_group, false);
  if (embed_encoder_indev()) lv_indev_set_group(embed_encoder_indev(), s_group);

  build_chrome();

  int b = plat_kv_get_int("brightness", 80);
  embed_set_brightness((uint8_t)(b * 255 / 100));
  int ll = plat_kv_get_int("ledlevel", 25);
  leds_set_level(plat_flag_get("ledoff", false) ? 0 : (uint8_t)(ll * 255 / 100));
  if (power_info().gauge && power_info().designMah > 0) {   // apply the remembered battery size once
    int want = plat_kv_get_int("battmah", 0);
    if (want && want != power_info().designMah) power_set_capacity((uint16_t)want);
  }

  s_stack.clear();
  s_stack.push_back({Scr::Home, 0, 0});
  rebuild();
  update_status();
  lv_timer_create(ui_tick, 30, nullptr);
  lv_timer_create(status_tick, 1000, nullptr);
}

void ui_rebuild() { s_rebuildPending = true; }

void ui_refresh() {
  if (!s_body) return;
  ui_busy_changed();   // a finished job clears busy and only calls ui_refresh
  // Keep the focused row across the rebuild.
  lv_obj_t* f = lv_group_get_focused(s_group);
  for (size_t i = 0; i < s_rows.size(); i++) if (s_rows[i] == f) top().focus = (int)i;
  if (top().s == Scr::Text || lv_group_get_editing(s_group)) { update_status(); return; }   // don't yank an open viewer/editor
  s_rebuildPending = true;
}

void ui_busy_changed() {
  if (!s_busy) return;
  if (g_app.busy) {
    lv_label_set_text(s_busyLbl, g_app.busyText);
    lv_bar_set_value(s_busyBar, g_app.busyPct, LV_ANIM_OFF);
    lv_obj_clear_flag(s_busy, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(s_busy);
    if (!plat_flag_get("ledoff", false)) {
      if (g_app.busyPct > 0) leds_progress(g_app.busyPct, 212, 175, 55);
      else leds_status(212, 175, 55, 2);
    }
  } else {
    lv_obj_add_flag(s_busy, LV_OBJ_FLAG_HIDDEN);
  }
}

void ui_toast(const char* text, bool error) {
  LOGI("TOAST", "%s", text);
  if (!s_toast) return;
  lv_label_set_text(s_toast, text);
  lv_obj_set_style_border_color(s_toast, error ? C_RED : C_GOLD, 0);
  lv_obj_clear_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(s_toast);
  s_toastUntil = millis() + (error ? 4000 : 2500);
  if (error) beep(600, 120);
  motion_note_activity();
}

void ui_live_update() {
  if (top().s != Scr::Gauges) return;
  for (int i = 0; i < 6; i++)
    if (s_gauge[i]) {
      char v[16];
      gauge_text(i, v, sizeof(v));
      lv_label_set_text(s_gauge[i], v);
    }
}

void ui_boot_sequence() {
  lv_obj_t* scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, C_BG, 0);
  lv_obj_t* a = label(scr, "FORD AS-BUILT", &lv_font_montserrat_28, C_GOLD);
  lv_obj_align(a, LV_ALIGN_CENTER, 0, -14);
  lv_obj_t* b = label(scr, "portable  -  TinkerHaus", &lv_font_montserrat_14, C_DIM);
  lv_obj_align(b, LV_ALIGN_CENTER, 0, 18);
  for (int i = 0; i < 40; i++) { lv_timer_handler(); delay(25); }
  lv_obj_del(a);
  lv_obj_del(b);
}

int ui_theme_count() { return 8; }
bool ui_theme_add_json(const char*) { return false; }
void ui_side_key() { back(); }   // same as the side key (used by the host simulator)
