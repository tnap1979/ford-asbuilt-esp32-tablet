#include "ui_internal.h"
#include "../app/fab_log.h"
#include "fab_platform.h"
#include <stdlib.h>
#include <string>
#include <vector>
#include <stdio.h>
#include <string.h>

static const char* page_name(Page p) {
  switch (p) {
    case Page::Vehicle:  return "Vehicle";
    case Page::Modules:  return "Modules";
    case Page::AsBuilt:  return "AsBuilt";
    case Page::Dtc:      return "DTCs";
    case Page::Tools:    return "Tools";
    case Page::Link:     return "Link";
    case Page::Settings: return "Settings";
    case Page::Setup:    return "Setup";
  }
  return "?";
}

// ----------------------------------------------------------------- palette --
// --- theme registry ---------------------------------------------------------
// Each theme is 11 colours in Pal order:
//   bg, surf, surf2, text, text2, border, accent, accentSoft, danger, dangerSoft, onAccent
// Brand themes match each marque's colour language (not their logos). `dark`
// tells the LVGL base theme and some contrast choices which way to lean.
struct ThemeDef {
  const char* group;
  const char* name;
  bool dark;
  uint32_t c[11];
};
static const ThemeDef kThemes[] = {
    {"Workshop", "Gold Light", false,
     {0xF3F0E9, 0xFFFFFF, 0xEAE6DC, 0x17171A, 0x6B6860, 0xDDD8CC, 0xB08A24, 0xF4EACB, 0xC8102E, 0xFBE3E7, 0xFFFFFF}},
    {"Workshop", "Gold Dark", true,
     {0x0F0F11, 0x1A1A1E, 0x26262B, 0xF2EFE8, 0x9D998F, 0x303036, 0xD4AF37, 0x3A3218, 0xE5324B, 0x3D151B, 0x141416}},
    {"McLaren", "Papaya", true,
     {0x0E0F12, 0x16181D, 0x24272E, 0xF5F2EC, 0x9BA2AB, 0x2E323B, 0xFF6A13, 0x3A2414, 0x00A9C7, 0x0A2A30, 0x141008}},
    {"Ford", "Performance Blue", true,
     {0x0A0E15, 0x121826, 0x1E2838, 0xEDF3FB, 0x8795A8, 0x273347, 0x1E74E6, 0x112843, 0xE23140, 0x3A1620, 0xFFFFFF}},
    {"Ford", "Grabber Light", false,
     {0xEEF2F7, 0xFFFFFF, 0xDEE7F1, 0x0C1522, 0x5A6675, 0xC8D4E1, 0x0063D1, 0xD3E3F7, 0xC8102E, 0xFBE3E7, 0xFFFFFF}},
    {"BMW", "M Sport", true,
     {0x0C0E12, 0x15181E, 0x20242C, 0xF2F4F7, 0x949AA4, 0x2A2F38, 0x2E86DE, 0x2A2250, 0xE62229, 0x33141A, 0xFFFFFF}},
    {"BMW", "M Light", false,
     {0xF0F2F5, 0xFFFFFF, 0xE2E6EC, 0x111418, 0x5C636E, 0xCDD3DB, 0x1C69C5, 0xDCE7F4, 0xE62229, 0xFBE1E2, 0xFFFFFF}},
    {"Neutral", "Carbon", true,
     {0x101113, 0x1A1C1F, 0x26292D, 0xECEEF0, 0x90959B, 0x303337, 0xC7CDD4, 0x2C2F33, 0xE5324B, 0x331620, 0x15171A}},
};
static const int kThemeCount = (int)(sizeof(kThemes) / sizeof(kThemes[0]));

static Pal theme_to_pal(const ThemeDef& t) {
  const uint32_t* c = t.c;
  return {lv_color_hex(c[0]), lv_color_hex(c[1]), lv_color_hex(c[2]), lv_color_hex(c[3]),
          lv_color_hex(c[4]), lv_color_hex(c[5]), lv_color_hex(c[6]), lv_color_hex(c[7]),
          lv_color_hex(c[8]), lv_color_hex(c[9]), lv_color_hex(c[10])};
}

// Extra themes loaded from the SD card at boot (own their strings).
struct SdTheme {
  std::string group, name;
  bool dark;
  uint32_t c[11];
};
static std::vector<SdTheme> s_sdThemes;

int ui_theme_count() { return kThemeCount + (int)s_sdThemes.size(); }
const char* ui_theme_name(int i) {
  if (i >= kThemeCount && i < ui_theme_count()) return s_sdThemes[i - kThemeCount].name.c_str();
  return kThemes[i < 0 || i >= kThemeCount ? 0 : i].name;
}
const char* ui_theme_group(int i) {
  if (i >= kThemeCount && i < ui_theme_count()) return s_sdThemes[i - kThemeCount].group.c_str();
  return kThemes[i < 0 || i >= kThemeCount ? 0 : i].group;
}
bool ui_theme_dark(int i) {
  if (i >= kThemeCount && i < ui_theme_count()) return s_sdThemes[i - kThemeCount].dark;
  return kThemes[i < 0 || i >= kThemeCount ? 0 : i].dark;
}
Pal ui_theme_pal(int i) {
  if (i >= kThemeCount && i < ui_theme_count()) {
    ThemeDef t;
    t.dark = s_sdThemes[i - kThemeCount].dark;
    memcpy(t.c, s_sdThemes[i - kThemeCount].c, sizeof(t.c));
    return theme_to_pal(t);
  }
  return theme_to_pal(kThemes[i < 0 || i >= kThemeCount ? 0 : i]);
}

void ui_themes_clear_sd() { s_sdThemes.clear(); }

// Parses one JSON theme object and appends it. Colours are hex strings (with or
// without 0x / #). Missing colours fall back to the Gold Dark defaults. Returns
// true when at least a name and one colour were present.
static bool json_str(const char* j, const char* key, char* out, size_t cap) {
  char pat[32];
  snprintf(pat, sizeof(pat), "\"%s\"", key);
  const char* p = strstr(j, pat);
  if (!p) return false;
  p = strchr(p + strlen(pat), ':');
  if (!p) return false;
  p++;
  while (*p == ' ' || *p == '\t') p++;
  if (*p != '"') return false;
  p++;
  size_t o = 0;
  while (*p && *p != '"' && o + 1 < cap) out[o++] = *p++;
  out[o] = 0;
  return o > 0;
}
static bool json_bool(const char* j, const char* key, bool def) {
  char pat[32];
  snprintf(pat, sizeof(pat), "\"%s\"", key);
  const char* p = strstr(j, pat);
  if (!p) return def;
  p = strchr(p + strlen(pat), ':');
  if (!p) return def;
  return strstr(p, "true") && (strstr(p, "true") < (strchr(p, ',') ? strchr(p, ',') : p + 8));
}
static uint32_t json_hex(const char* j, const char* key, uint32_t def) {
  char v[16];
  if (!json_str(j, key, v, sizeof(v))) return def;
  const char* h = v;
  if (h[0] == '#') h++;
  else if (h[0] == '0' && (h[1] == 'x' || h[1] == 'X')) h += 2;
  return (uint32_t)strtoul(h, nullptr, 16);
}

bool ui_theme_add_json(const char* json) {
  char name[24];
  if (!json_str(json, "name", name, sizeof(name))) return false;
  if ((int)s_sdThemes.size() >= 24) return false;  // keep the picker sane
  SdTheme t;
  t.name = name;
  char grp[16];
  t.group = json_str(json, "group", grp, sizeof(grp)) ? grp : "SD Card";
  t.dark = json_bool(json, "dark", true);
  static const char* keys[11] = {"bg", "surf", "surf2", "text", "text2", "border",
                                 "accent", "accentSoft", "danger", "dangerSoft", "onAccent"};
  const uint32_t* def = kThemes[1].c;  // Gold Dark fallback
  for (int i = 0; i < 11; i++) t.c[i] = json_hex(json, keys[i], def[i]);
  s_sdThemes.push_back(t);
  return true;
}

const Pal& pal() {
  static Pal s_active;
  static int s_built = -1;
  int id = g_app.set.themeId < ui_theme_count() ? g_app.set.themeId : 0;
  if (s_built != id) {
    s_active = ui_theme_pal(id);
    s_built = id;
  }
  return s_active;
}

bool ui_landscape() { return lv_disp_get_hor_res(NULL) > lv_disp_get_ver_res(NULL); }

// ----------------------------------------------------------------- helpers --
lv_obj_t* ui_box(lv_obj_t* parent) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

lv_obj_t* ui_row(lv_obj_t* parent, int gap) {
  lv_obj_t* o = ui_box(parent);
  lv_obj_set_size(o, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_column(o, gap, 0);
  lv_obj_set_style_pad_row(o, gap, 0);
  return o;
}

lv_obj_t* ui_col(lv_obj_t* parent, int gap) {
  lv_obj_t* o = ui_box(parent);
  lv_obj_set_size(o, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(o, gap, 0);
  return o;
}

lv_obj_t* ui_card(lv_obj_t* parent) {
  lv_obj_t* o = ui_col(parent, 8);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(o, pal().surf, 0);
  lv_obj_set_style_radius(o, 14, 0);
  lv_obj_set_style_border_width(o, 1, 0);
  lv_obj_set_style_border_color(o, pal().border, 0);
  lv_obj_set_style_pad_all(o, 16, 0);
  return o;
}

lv_obj_t* ui_label(lv_obj_t* parent, const char* text, const lv_font_t* font, lv_color_t color) {
  lv_obj_t* l = lv_label_create(parent);
  lv_label_set_text(l, text);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, color, 0);
  return l;
}

lv_obj_t* ui_wrap_label(lv_obj_t* parent, const char* text, const lv_font_t* font, lv_color_t color) {
  lv_obj_t* l = ui_label(parent, text, font, color);
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(l, lv_pct(100));
  return l;
}

lv_obj_t* ui_button(lv_obj_t* parent, const char* text, BtnKind kind, lv_event_cb_t cb, void* user) {
  const Pal& p = pal();
  lv_obj_t* b = lv_btn_create(parent);
  lv_obj_set_height(b, 44);
  lv_obj_set_style_radius(b, 22, 0);
  lv_obj_set_style_pad_hor(b, 15, 0);
  lv_obj_set_style_shadow_width(b, 0, 0);
  lv_obj_set_style_border_width(b, kind == BTN_OUTLINE ? 2 : 0, 0);
  lv_obj_set_style_border_color(b, p.gold, 0);
  lv_color_t bg = kind == BTN_GOLD ? p.gold : kind == BTN_RED ? p.red : p.surf;
  lv_color_t fg = kind == BTN_GOLD ? p.onGold : kind == BTN_RED ? lv_color_white() : kind == BTN_OUTLINE ? p.text : p.text2;
  lv_obj_set_style_bg_color(b, bg, 0);
  lv_obj_set_style_bg_opa(b, kind == BTN_GHOST || kind == BTN_OUTLINE ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(b, p.surf2, LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(b, kind == BTN_GHOST || kind == BTN_OUTLINE ? LV_OPA_COVER : LV_OPA_80, LV_STATE_PRESSED);
  // Disabled: flat grey with readable text (the label inherits the button's text colour)
  lv_obj_set_style_bg_color(b, p.surf2, LV_STATE_DISABLED);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_DISABLED);
  lv_obj_set_style_border_width(b, 0, LV_STATE_DISABLED);
  lv_obj_set_style_text_color(b, fg, 0);
  lv_obj_set_style_text_color(b, p.text2, LV_STATE_DISABLED);
  lv_obj_set_style_text_font(b, F16, 0);
  lv_obj_t* l = lv_label_create(b);
  lv_label_set_text(l, text);
  lv_obj_center(l);
  if (cb) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
  return b;
}

void ui_set_enabled(lv_obj_t* btn, bool enabled) {
  if (enabled) lv_obj_clear_state(btn, LV_STATE_DISABLED);
  else lv_obj_add_state(btn, LV_STATE_DISABLED);
}

lv_obj_t* ui_chip(lv_obj_t* parent, const char* text, lv_color_t bg, lv_color_t fg) {
  lv_obj_t* l = ui_label(parent, text, F12, fg);
  lv_obj_set_style_bg_color(l, bg, 0);
  lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(l, 10, 0);
  lv_obj_set_style_pad_hor(l, 10, 0);
  lv_obj_set_style_pad_ver(l, 4, 0);
  return l;
}

// ------------------------------------------------------------------- shell --
static lv_obj_t* s_content = nullptr;
static lv_obj_t* s_busy = nullptr;
static lv_obj_t* s_busyLabel = nullptr;
static lv_obj_t* s_busyBar = nullptr;
static lv_obj_t* s_toast = nullptr;

struct NavItem { Page page; const char* icon; const char* text; };
static const NavItem kNav[] = {
    {Page::Vehicle, LV_SYMBOL_HOME, "Vehicle"},   {Page::Modules, LV_SYMBOL_LIST, "Modules"},
    {Page::AsBuilt, LV_SYMBOL_EDIT, "As-Built"}, {Page::Dtc, LV_SYMBOL_WARNING, "DTCs"},
    {Page::Tools, LV_SYMBOL_GPS, "Tools"},       {Page::Link, LV_SYMBOL_SHUFFLE, "Link"},
    {Page::Settings, LV_SYMBOL_SETTINGS, "Settings"},
};

static void nav_cb(lv_event_t* e) { ui_goto((Page)(intptr_t)lv_event_get_user_data(e)); }

void ui_goto(Page p) {
  if (p != g_app.page) LOGI("NAV", "page -> %s", page_name(p));
  g_app.page = p;
  ui_refresh();
}

static void build_nav(lv_obj_t* parent, bool rail) {
  const Pal& p = pal();
  lv_obj_t* nav = ui_box(parent);
  lv_obj_set_style_bg_color(nav, p.surf, 0);
  lv_obj_set_style_bg_opa(nav, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(nav, p.border, 0);
  lv_obj_set_style_border_width(nav, 1, 0);
  lv_obj_set_style_border_side(nav, rail ? LV_BORDER_SIDE_RIGHT : LV_BORDER_SIDE_TOP, 0);
  if (rail) {
    lv_obj_set_size(nav, 96, lv_pct(100));
    lv_obj_set_flex_flow(nav, LV_FLEX_FLOW_COLUMN);
  } else {
    lv_obj_set_size(nav, lv_pct(100), 70);
    lv_obj_set_flex_flow(nav, LV_FLEX_FLOW_ROW);
  }
  lv_obj_set_flex_align(nav, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  const int navCount = (int)(sizeof(kNav) / sizeof(kNav[0]));
  for (const NavItem& it : kNav) {
    bool active = g_app.page == it.page;
    lv_obj_t* b = ui_box(nav);
    // Shrink the rail buttons a little once there are many tabs, so they all fit the
    // rail height without clipping (the nav never scrolls).
    lv_obj_set_size(b, rail ? 84 : 86, rail ? (navCount > 6 ? 54 : 68) : 60);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_style_bg_color(b, p.goldSoft, 0);
    lv_obj_set_style_bg_opa(b, active ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(b, p.surf2, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(b, 4, 0);
    ui_label(b, it.icon, F20, active ? p.gold : p.text2);
    ui_label(b, it.text, F12, active ? p.text : p.text2);
    lv_obj_add_event_cb(b, nav_cb, LV_EVENT_CLICKED, (void*)(intptr_t)it.page);
  }
}

static lv_obj_t* s_ipLabel = nullptr;
static lv_obj_t* s_wifiBars = nullptr;
static lv_obj_t* s_btIcon = nullptr;
static lv_obj_t* s_canIcon = nullptr;
static lv_obj_t* s_voltBox = nullptr;    // status-bar power readout (tap -> power popup)
static lv_obj_t* s_voltIcon = nullptr;
static lv_obj_t* s_voltLabel = nullptr;
static lv_obj_t* s_infoBody = nullptr;   // open info popup body (refreshed live), or nullptr
enum class InfoKind : uint8_t { Power, Wifi, Bt };
static InfoKind s_infoKind = InfoKind::Power;

static void goto_link_cb(lv_event_t*) { g_app.page = Page::Link; ui_rebuild(); }

// Previous status values. update_status runs every second; touching an LVGL object
// invalidates it and (in full-refresh double buffering) forces a whole-screen redraw +
// buffer swap -- which shows as a once-a-second flash. So only touch an object when its
// value actually changed. These reset in ui_rebuild so a fresh top bar repaints once.
static int s_stLevel = -2, s_stBt = -1, s_stCan = -1;
static int s_stVolt = -2;   // last shown voltage in 0.1 V, -1 = none
static char s_stIp[20] = "\x01";

// Best voltage to show: the dongle's own OBD supply if it measures it, else the car
// battery reported by the PCM. Returns false if neither is known / fresh (15 s).
static bool power_volts(float* v, bool* fromSupply) {
  if (!g_app.dstatKnown || fab_millis() - g_app.dstatMs > 15000U) return false;
  if (g_app.dstatSupplyValid) { *v = g_app.dstatSupplyV; *fromSupply = true; return true; }
  if (g_app.dstatBattValid)   { *v = g_app.dstatBattV;   *fromSupply = false; return true; }
  return false;
}
static lv_color_t volt_color(float v) {
  const Pal& p = pal();
  if (v < 11.8f) return p.red;           // low: engine-off drain / weak battery
  if (v > 15.0f) return p.red;           // over-voltage
  return p.gold;
}
static const char* volt_verdict(float v) {
  if (v < 11.8f) return "LOW - charge or start the engine";
  if (v < 12.4f) return "OK (engine off, partly charged)";
  if (v < 13.2f) return "GOOD (engine off)";
  if (v <= 14.8f) return "CHARGING (engine running)";
  return "HIGH - check the charging system";
}

static void fill_power_popup() {
  if (!s_infoBody) return;
  const Pal& p = pal();
  lv_obj_clean(s_infoBody);
  const bool linked = g_app.linkStatus == LinkStatus::Connected &&
                      (g_app.linkKind == LinkKind::BleDongle || g_app.linkKind == LinkKind::WifiDongle);
  char t[96];
  if (!linked) {
    ui_wrap_label(s_infoBody, "Not connected to the dongle. Connect on the Link tab to see the "
                             "OBD supply and battery voltage.", F16, p.text2);
    return;
  }
  if (!g_app.dstatKnown) {
    ui_wrap_label(s_infoBody, "Waiting for the dongle... (needs dongle firmware v0.44 or newer)", F16, p.text2);
    return;
  }
  float v = 0; bool sup = false;
  if (g_app.dstatUsbOnly && !g_app.dstatBattValid) {
    ui_label(s_infoBody, LV_SYMBOL_USB "  USB power", F28, p.text2);
    ui_label(s_infoBody, "No 12 V from the OBD port - the dongle is running on USB", F16, p.text2);
  } else if (power_volts(&v, &sup)) {
    snprintf(t, sizeof(t), LV_SYMBOL_CHARGE "  %.1f V", v);
    ui_label(s_infoBody, t, F28, volt_color(v));
    ui_label(s_infoBody, volt_verdict(v), F16, volt_color(v));
  } else {
    ui_label(s_infoBody, LV_SYMBOL_CHARGE "  -- V", F28, p.text2);
  }
  if (g_app.dstatUsbOnly) snprintf(t, sizeof(t), "Dongle OBD supply:  none (USB only)");
  else if (g_app.dstatSupplyValid) snprintf(t, sizeof(t), "Dongle OBD supply (pin 16):  %.2f V", g_app.dstatSupplyV);
  else snprintf(t, sizeof(t), "Dongle OBD supply:  not measured (ADC D32 jumper)");
  ui_label(s_infoBody, t, F16, p.text);
  if (g_app.dstatBattValid) snprintf(t, sizeof(t), "Car battery (reported by PCM):  %.2f V", g_app.dstatBattV);
  else snprintf(t, sizeof(t), "Car battery (PCM):  no reading - ignition on?");
  ui_label(s_infoBody, t, F16, p.text);
  if (g_app.dstatBus2) snprintf(t, sizeof(t), "Second CAN bus:  %u kbit/s, %u module%s", g_app.dstatBus2Kbps,
                                g_app.dstatBus2Mods, g_app.dstatBus2Mods == 1 ? "" : "s");
  else snprintf(t, sizeof(t), "Second CAN bus:  not detected");
  ui_label(s_infoBody, t, F14, p.text2);
  snprintf(t, sizeof(t), "Dongle mode:  %s", g_app.dongleBench ? "BENCH SIM (broadcasting)" : "Vehicle-safe (passive)");
  ui_label(s_infoBody, t, F14, g_app.dongleBench ? p.red : p.text2);
  snprintf(t, sizeof(t), "Updated %lu s ago", (unsigned long)((fab_millis() - g_app.dstatMs) / 1000));
  ui_label(s_infoBody, t, F12, p.text2);
}
// "Label:  value" line in an info popup.
static void info_row(lv_obj_t* parent, const char* label, const char* value, lv_color_t vc) {
  const Pal& p = pal();
  lv_obj_t* r = ui_box(parent);
  lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(r, 10, 0);
  lv_obj_t* l = ui_label(r, label, F14, p.text2);
  lv_obj_set_width(l, 150);
  lv_obj_t* v = ui_label(r, value && value[0] ? value : "-", F14, vc);
  lv_obj_set_flex_grow(v, 1);
  lv_label_set_long_mode(v, LV_LABEL_LONG_DOT);
}

static int rssi_quality(int rssi) {           // -100 dBm -> 0 %, -50 dBm -> 100 %
  int q = 2 * (rssi + 100);
  return q < 0 ? 0 : q > 100 ? 100 : q;
}
static const char* rssi_verdict(int rssi) {
  return rssi >= -55 ? "Excellent" : rssi >= -65 ? "Good" : rssi >= -75 ? "Fair" : rssi >= -85 ? "Weak" : "Very weak";
}

static void fill_wifi_popup() {
  const Pal& p = pal();
  lv_obj_clean(s_infoBody);
  WifiInfo w;
  plat_wifi_info(&w);
  char t[96];
  if (w.connected) {
    snprintf(t, sizeof(t), LV_SYMBOL_WIFI "  %d dBm  -  %d%%", w.rssi, rssi_quality(w.rssi));
    ui_label(s_infoBody, t, F28, w.rssi >= -75 ? p.gold : p.red);
    snprintf(t, sizeof(t), "%s signal on \"%s\"", rssi_verdict(w.rssi), w.ssid);
    ui_label(s_infoBody, t, F16, p.text);
  } else {
    ui_label(s_infoBody, LV_SYMBOL_WIFI "  Not connected", F28, p.text2);
    ui_wrap_label(s_infoBody, w.status[0] ? w.status : "No WiFi network set", F14, p.text2);
  }
  lv_obj_t* cols = ui_box(s_infoBody);
  lv_obj_set_size(cols, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(cols, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(cols, 3, 0);
  info_row(cols, "Mode", w.mode, p.text);
  info_row(cols, "Network (SSID)", w.ssid, p.text);
  if (w.connected) {
    info_row(cols, "Router (BSSID)", w.bssid, p.text);
    snprintf(t, sizeof(t), "%d  (2.4 GHz)", w.channel);
    info_row(cols, "Channel", t, p.text);
    info_row(cols, "Tablet IP", w.ip, p.gold);
    info_row(cols, "Subnet mask", w.mask, p.text);
    info_row(cols, "Gateway", w.gateway, p.text);
    snprintf(t, sizeof(t), "%s   %s", w.dns1, strcmp(w.dns2, "0.0.0.0") ? w.dns2 : "");
    info_row(cols, "DNS", t, p.text);
    snprintf(t, sizeof(t), "%d dBm", w.txPowerDbm);
    info_row(cols, "Transmit power", t, p.text);
    snprintf(t, sizeof(t), "http://%s/   (logs, files, updates)", w.ip);
    info_row(cols, "Web page", t, p.text);
  }
  info_row(cols, "Tablet MAC", w.mac, p.text);
  info_row(cols, "Hostname", w.hostname, p.text);
}

static void fill_bt_popup() {
  const Pal& p = pal();
  lv_obj_clean(s_infoBody);
  char own[24] = "", peer[24] = "", t[96];
  int rssi = 0, mtu = 0;
  const bool ble = plat_bt_info(own, sizeof(own), peer, sizeof(peer), &rssi, &mtu);
  const bool linked = g_app.linkStatus == LinkStatus::Connected;
  const char* kind = g_app.linkKind == LinkKind::ElmBle ? "Generic adapter (Bluetooth LE)"
                   : g_app.linkKind == LinkKind::ElmWifi ? "Generic adapter (WiFi)"
                   : g_app.linkKind == LinkKind::BleDongle ? "Bluetooth LE dongle"
                   : g_app.linkKind == LinkKind::WifiDongle ? "WiFi dongle"
                   : g_app.linkKind == LinkKind::DirectCan ? "Direct CAN cable"
                   : g_app.linkKind == LinkKind::None ? "None" : "Demo vehicle";
  if (ble) {
    snprintf(t, sizeof(t), LV_SYMBOL_BLUETOOTH "  Connected  %d dBm", rssi);
    ui_label(s_infoBody, t, F28, rssi >= -80 ? p.gold : p.red);
    snprintf(t, sizeof(t), "%s signal to FAB-Dongle", rssi_verdict(rssi));
    ui_label(s_infoBody, t, F16, p.text);
  } else {
    ui_label(s_infoBody, LV_SYMBOL_BLUETOOTH "  Not connected", F28, p.text2);
    ui_wrap_label(s_infoBody, linked ? "The vehicle link is not using Bluetooth."
                                     : "Open the Link tab to connect to the dongle.", F14, p.text2);
  }
  lv_obj_t* cols = ui_box(s_infoBody);
  lv_obj_set_size(cols, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(cols, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(cols, 3, 0);
  snprintf(t, sizeof(t), "%s%s", kind, linked ? "  (connected)" : "");
  info_row(cols, "Vehicle link", t, linked ? p.gold : p.text);
  if (ble) {
    info_row(cols, "Connected to", "FAB-Dongle", p.text);
    info_row(cols, "Dongle address", peer, p.text);
    snprintf(t, sizeof(t), "%d bytes", mtu);
    info_row(cols, "Packet size (MTU)", t, p.text);
  }
  const char* fw = plat_dongle_fw();
  if (fw && fw[0]) { snprintf(t, sizeof(t), "v%s", fw); info_row(cols, "Dongle firmware", t, p.text); }
  if (g_app.dongleBenchKnown)
    info_row(cols, "Dongle mode", g_app.dongleBench ? "BENCH SIM (broadcasting)" : "Vehicle-safe (passive)",
             g_app.dongleBench ? p.red : p.text);
  if (g_app.dstatKnown) {
    if (g_app.dstatBus2) snprintf(t, sizeof(t), "%u kbit/s, %u module%s", g_app.dstatBus2Kbps, g_app.dstatBus2Mods,
                                  g_app.dstatBus2Mods == 1 ? "" : "s");
    else snprintf(t, sizeof(t), "not detected");
    info_row(cols, "Second CAN bus", t, p.text);
  }
  info_row(cols, "Tablet name", "FAB-Tablet", p.text);
  info_row(cols, "Tablet BT MAC", own, p.text);
}

static void fill_info_popup() {
  if (!s_infoBody) return;
  if (s_infoKind == InfoKind::Wifi) fill_wifi_popup();
  else if (s_infoKind == InfoKind::Bt) fill_bt_popup();
  else fill_power_popup();
}

static void info_close_cb(lv_event_t*) { s_infoBody = nullptr; ui_modal_close(); }
static void info_refresh_cb(lv_event_t*) { app_poll_dongle_status(true); fill_info_popup(); }
static void info_settings_cb(lv_event_t*) { s_infoBody = nullptr; ui_modal_close(); g_app.page = Page::Settings; ui_rebuild(); }
static void info_link_cb(lv_event_t*) { s_infoBody = nullptr; ui_modal_close(); g_app.page = Page::Link; ui_rebuild(); }

static void info_open(InfoKind k) {
  const char* title = k == InfoKind::Wifi ? LV_SYMBOL_WIFI "  WiFi" : k == InfoKind::Bt ? LV_SYMBOL_BLUETOOTH "  Bluetooth"
                                                                                       : LV_SYMBOL_CHARGE "  Power";
  lv_obj_t* body = ui_modal_open(title, false);
  // Close (X) top-right of the panel, plus action / Refresh / Close buttons at the bottom.
  lv_obj_t* x = ui_button(lv_obj_get_parent(body), LV_SYMBOL_CLOSE, BTN_GHOST, info_close_cb);
  lv_obj_add_flag(x, LV_OBJ_FLAG_FLOATING);
  lv_obj_align(x, LV_ALIGN_TOP_RIGHT, 0, -6);
  s_infoKind = k;
  s_infoBody = ui_col(body, 6);
  lv_obj_set_flex_grow(s_infoBody, 1);
  lv_obj_t* btns = ui_row(body, 10);
  lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  if (k == InfoKind::Wifi) ui_button(btns, LV_SYMBOL_SETTINGS "  WiFi settings", BTN_OUTLINE, info_settings_cb);
  if (k == InfoKind::Bt) ui_button(btns, LV_SYMBOL_BLUETOOTH "  Link page", BTN_OUTLINE, info_link_cb);
  ui_button(btns, LV_SYMBOL_REFRESH "  Refresh", BTN_OUTLINE, info_refresh_cb);
  ui_button(btns, LV_SYMBOL_CLOSE "  Close", BTN_GOLD, info_close_cb);
  app_poll_dongle_status(true);
  fill_info_popup();
}
static void power_open_cb(lv_event_t*) { info_open(InfoKind::Power); }
static void wifi_open_cb(lv_event_t*) { info_open(InfoKind::Wifi); }
static void bt_open_cb(lv_event_t*) { info_open(InfoKind::Bt); }

static void update_status() {
  const Pal& p = pal();
  app_poll_dongle_status(false);
  app_auto_update_tick();
  if (s_voltLabel) {
    float v = 0; bool sup = false;
    int tenths = power_volts(&v, &sup) ? (int)(v * 10.0f + 0.5f) : -1;
    if (tenths != s_stVolt) {
      s_stVolt = tenths;
      char t[12];
      if (tenths >= 0) snprintf(t, sizeof(t), "%d.%dV", tenths / 10, tenths % 10);
      else snprintf(t, sizeof(t), "--V");
      lv_label_set_text(s_voltLabel, t);
      lv_color_t c = tenths >= 0 ? volt_color(v) : p.text2;
      lv_obj_set_style_text_color(s_voltLabel, c, 0);
      lv_obj_set_style_text_color(s_voltIcon, c, 0);
    }
  }
  if (s_infoBody) fill_info_popup();
  if (s_wifiBars) {
    int level = plat_wifi_level();  // -1 = not connected, else 0..4
    if (level != s_stLevel) {
      s_stLevel = level;
      uint32_t n = lv_obj_get_child_cnt(s_wifiBars);
      for (uint32_t i = 0; i < n; i++)
        lv_obj_set_style_bg_color(lv_obj_get_child(s_wifiBars, i),
                                  (level >= 0 && (int)i < level) ? p.gold : p.surf2, 0);
    }
  }
  if (s_ipLabel) {
    const char* ip = plat_ota_ip();
    if (!ip) ip = "";
    if (strcmp(ip, s_stIp) != 0) {
      snprintf(s_stIp, sizeof(s_stIp), "%s", ip);
      if (ip[0]) { lv_label_set_text(s_ipLabel, ip); lv_obj_clear_flag(s_ipLabel, LV_OBJ_FLAG_HIDDEN); }
      else lv_obj_add_flag(s_ipLabel, LV_OBJ_FLAG_HIDDEN);
    }
  }
  int bt = (g_app.linkKind == LinkKind::BleDongle && g_app.linkStatus == LinkStatus::Connected) ? 1 : 0;
  if (s_btIcon && bt != s_stBt) {
    s_stBt = bt;
    lv_obj_set_style_text_color(s_btIcon, bt ? p.gold : p.text2, 0);
  }
  int can = (g_app.linkKind == LinkKind::DirectCan && g_app.linkStatus == LinkStatus::Connected) ? 1 : 0;
  if (s_canIcon && can != s_stCan) {
    s_stCan = can;
    lv_obj_set_style_text_color(s_canIcon, can ? p.gold : p.text2, 0);
  }
}

static void build_topbar(lv_obj_t* parent) {
  const Pal& p = pal();
  lv_obj_t* bar = ui_box(parent);
  lv_obj_set_size(bar, lv_pct(100), 50);
  lv_obj_set_style_bg_color(bar, p.surf, 0);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(bar, p.gold, 0);
  lv_obj_set_style_border_width(bar, 2, 0);
  lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_pad_hor(bar, 16, 0);
  lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  lv_obj_t* title = ui_label(bar, "AS-BUILT", F16, p.text);
  lv_obj_set_style_text_letter_space(title, 3, 0);

  if (ui_landscape()) {
    char veh[64] = "No vehicle";
    if (g_app.veh.year || g_app.veh.model[0])
      snprintf(veh, sizeof(veh), "%d %s %s", g_app.veh.year, g_app.veh.make, g_app.veh.model);
    lv_obj_t* vl = ui_label(bar, veh, F14, p.text2);
    lv_obj_set_style_pad_left(vl, 24, 0);
  }

  lv_obj_t* st = ui_box(bar);
  // Take all remaining width and right-align the icons. A content-sized cluster was laid
  // out before its labels were filled in and came out too narrow, clipping the IP / WiFi
  // bars on the left.
  lv_obj_set_height(st, LV_SIZE_CONTENT);
  lv_obj_set_flex_grow(st, 1);
  lv_obj_set_flex_flow(st, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(st, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(st, 12, 0);

  // The OTA address, visible whenever we're on WiFi, so you always know where to upload.
  s_ipLabel = ui_label(st, "", F14, p.gold);

  // WiFi signal bars (phone style) -> tap opens WiFi settings
  s_wifiBars = ui_box(st);
  lv_obj_set_size(s_wifiBars, 26, 20);
  lv_obj_set_flex_flow(s_wifiBars, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(s_wifiBars, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lv_obj_set_style_pad_column(s_wifiBars, 2, 0);
  for (int i = 0; i < 4; i++) {
    lv_obj_t* b = ui_box(s_wifiBars);
    lv_obj_set_size(b, 4, 6 + i * 4);
    lv_obj_set_style_radius(b, 1, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, p.surf2, 0);
  }
  lv_obj_add_flag(s_wifiBars, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(s_wifiBars, 10);
  lv_obj_add_event_cb(s_wifiBars, wifi_open_cb, LV_EVENT_CLICKED, nullptr);

  // Power: car / OBD voltage from the dongle -> tap opens the power popup
  s_voltBox = ui_box(st);
  // Fixed size: a content-sized box nested in the content-sized status cluster measures as
  // zero on the first layout, which squeezed the cluster and pushed the WiFi bars off-screen.
  lv_obj_set_size(s_voltBox, 70, 26);
  lv_obj_set_flex_flow(s_voltBox, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(s_voltBox, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(s_voltBox, 4, 0);
  s_voltIcon = ui_label(s_voltBox, LV_SYMBOL_CHARGE, F20, p.text2);
  s_voltLabel = ui_label(s_voltBox, "--V", F16, p.text2);
  lv_obj_clear_flag(s_voltIcon, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(s_voltLabel, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(s_voltBox, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(s_voltBox, 12);
  lv_obj_add_event_cb(s_voltBox, power_open_cb, LV_EVENT_CLICKED, nullptr);

  // Bluetooth -> tap opens the Link screen (BLE dongle lives there)
  s_btIcon = ui_label(st, LV_SYMBOL_BLUETOOTH, F20, p.text2);
  lv_obj_add_flag(s_btIcon, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(s_btIcon, 10);
  lv_obj_add_event_cb(s_btIcon, bt_open_cb, LV_EVENT_CLICKED, nullptr);

  // Direct-CAN cable -> tap opens the Link screen
  s_canIcon = ui_label(st, LV_SYMBOL_USB, F20, p.text2);
  lv_obj_add_flag(s_canIcon, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(s_canIcon, 10);
  lv_obj_add_event_cb(s_canIcon, goto_link_cb, LV_EVENT_CLICKED, nullptr);

  update_status();
}

static void build_busy(lv_obj_t* parent) {
  const Pal& p = pal();
  s_busy = ui_box(parent);
  lv_obj_set_size(s_busy, lv_pct(100), 44);
  lv_obj_set_style_bg_color(s_busy, p.goldSoft, 0);
  lv_obj_set_style_bg_opa(s_busy, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_hor(s_busy, 16, 0);
  lv_obj_set_flex_flow(s_busy, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(s_busy, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(s_busy, 14, 0);
  s_busyLabel = ui_label(s_busy, "", F14, p.text);
  lv_obj_set_flex_grow(s_busyLabel, 1);
  lv_label_set_long_mode(s_busyLabel, LV_LABEL_LONG_DOT);
  s_busyBar = lv_bar_create(s_busy);
  lv_obj_set_size(s_busyBar, 180, 8);
  lv_obj_set_style_bg_color(s_busyBar, p.surf, 0);
  lv_obj_set_style_bg_opa(s_busyBar, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(s_busyBar, p.gold, LV_PART_INDICATOR);
  ui_busy_changed();
}

void ui_busy_changed() {
  if (!s_busy) return;
  if (g_app.busy) {
    lv_obj_clear_flag(s_busy, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(s_busyLabel, g_app.busyText);
    lv_bar_set_value(s_busyBar, g_app.busyPct, LV_ANIM_OFF);
  } else {
    lv_obj_add_flag(s_busy, LV_OBJ_FLAG_HIDDEN);
  }
}

static void build_page() {
  dbg_crumb(50);
  lv_obj_clean(s_content);
  dbg_crumb(51);
  switch (g_app.page) {
    case Page::Vehicle: page_vehicle(s_content); break;
    case Page::Modules: page_modules(s_content); break;
    case Page::AsBuilt: dbg_crumb(53); page_asbuilt(s_content); break;
    case Page::Dtc: page_dtc(s_content); break;
    case Page::Tools: page_tools(s_content); break;
    case Page::Link: page_link(s_content); break;
    case Page::Settings: page_settings(s_content); break;
    case Page::Setup: page_setup(s_content); break;
  }
  dbg_crumb(59);
}

void ui_rebuild() {
  ui_live_reset();   // the old gauge labels are about to be freed; drop their pointers first
  if (g_app.page != Page::Tools) app_stop_live();  // leaving Tools entirely stops the live poll
  const Pal& p = pal();
  lv_disp_t* d = lv_disp_get_default();
  lv_theme_t* th = lv_theme_default_init(d, p.gold, p.red, ui_theme_dark(g_app.set.themeId), F16);
  lv_disp_set_theme(d, th);
  ui_modal_close();
  lv_obj_t* scr = lv_scr_act();
  lv_obj_clean(scr);
  s_busy = nullptr;
  s_ipLabel = s_wifiBars = s_btIcon = s_canIcon = nullptr;  // recreated by build_topbar below
  s_voltBox = s_voltIcon = s_voltLabel = nullptr;
  s_infoBody = nullptr;
  s_stVolt = -2;
  s_stLevel = -2; s_stBt = -1; s_stCan = -1; s_stIp[0] = '\x01'; s_stIp[1] = 0;  // force one repaint
  lv_obj_set_style_bg_color(scr, p.bg, 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(scr, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_all(scr, 0, 0);
  lv_obj_set_style_pad_row(scr, 0, 0);

  build_topbar(scr);
  bool rail = ui_landscape();
  lv_obj_t* mid = ui_box(scr);
  lv_obj_set_width(mid, lv_pct(100));
  lv_obj_set_flex_grow(mid, 1);
  lv_obj_set_flex_flow(mid, rail ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
  if (rail) build_nav(mid, true);

  lv_obj_t* right = ui_box(mid);
  lv_obj_set_flex_grow(right, 1);
  if (rail) lv_obj_set_height(right, lv_pct(100));
  else lv_obj_set_width(right, lv_pct(100));
  lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);

  s_content = ui_box(right);
  lv_obj_set_width(s_content, lv_pct(100));
  lv_obj_set_flex_grow(s_content, 1);
  lv_obj_set_flex_flow(s_content, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_all(s_content, 14, 0);
  lv_obj_set_style_pad_row(s_content, 12, 0);
  lv_obj_add_flag(s_content, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(s_content, LV_DIR_VER);
  build_busy(right);
  if (!rail) build_nav(mid, false);
  build_page();
}

// Rebuilds are deferred to the next LVGL timer run so that a widget's own event
// handler never deletes the widget it is running on. Multiple requests coalesce.
static bool s_refreshPending = false;
static void refresh_async(void*) {
  s_refreshPending = false;
  ui_rebuild();
}
void ui_refresh() {
  if (!s_content || s_refreshPending) return;
  s_refreshPending = true;
  lv_async_call(refresh_async, nullptr);
}

void ui_init() {
  ui_rebuild();
  static lv_timer_t* statusTimer = nullptr;
  if (!statusTimer) statusTimer = lv_timer_create([](lv_timer_t*) { update_status(); }, 1000, nullptr);
}

// ------------------------------------------------------------------- toast --
static void toast_deleted(lv_event_t* e) {
  if (lv_event_get_target(e) == s_toast) s_toast = nullptr;
}

void ui_toast(const char* text, bool error) {
  fab_log(error ? LogLvl::Err : LogLvl::Info, "TOAST", "%s", text ? text : "");
  const Pal& p = pal();
  if (s_toast) lv_obj_del(s_toast);
  s_toast = lv_label_create(lv_layer_sys());
  lv_label_set_long_mode(s_toast, LV_LABEL_LONG_WRAP);
  lv_label_set_text(s_toast, text);
  lv_obj_set_style_text_font(s_toast, F16, 0);
  lv_obj_set_style_max_width(s_toast, lv_disp_get_hor_res(NULL) - 60, 0);
  lv_obj_set_style_text_color(s_toast, error ? lv_color_white() : p.bg, 0);
  lv_obj_set_style_bg_color(s_toast, error ? p.red : p.text, 0);
  lv_obj_set_style_bg_opa(s_toast, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(s_toast, 12, 0);
  lv_obj_set_style_pad_hor(s_toast, 18, 0);
  lv_obj_set_style_pad_ver(s_toast, 12, 0);
  lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, ui_landscape() ? -20 : -90);
  lv_obj_add_event_cb(s_toast, toast_deleted, LV_EVENT_DELETE, nullptr);
  lv_obj_del_delayed(s_toast, error ? 6000 : 3500);
}

// ------------------------------------------------------------------ modals --
static lv_obj_t* s_modal = nullptr;

void ui_modal_close() {
  s_infoBody = nullptr;   // the power popup's body dies with any modal
  if (s_modal) {
    lv_obj_del(s_modal);
    s_modal = nullptr;
  }
}

static void modal_cancel_cb(lv_event_t*) { ui_modal_close(); }

lv_obj_t* ui_modal_open(const char* title, bool fullScreen) {
  const Pal& p = pal();
  ui_modal_close();
  s_modal = ui_box(lv_layer_top());
  lv_obj_set_size(s_modal, lv_pct(100), lv_pct(100));
  lv_obj_set_style_bg_color(s_modal, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(s_modal, fullScreen ? LV_OPA_COVER : LV_OPA_60, 0);
  lv_obj_add_flag(s_modal, LV_OBJ_FLAG_CLICKABLE);  // swallow touches behind the dialog

  lv_obj_t* panel = ui_box(s_modal);
  lv_obj_set_style_bg_color(panel, fullScreen ? p.bg : p.surf, 0);
  lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
  if (fullScreen) {
    lv_obj_set_size(panel, lv_pct(100), lv_pct(100));
  } else {
    lv_coord_t w = lv_disp_get_hor_res(NULL) - 60, h = lv_disp_get_ver_res(NULL) - 50;
    lv_obj_set_size(panel, w > 620 ? 620 : w, h);
    lv_obj_set_style_radius(panel, 16, 0);
    lv_obj_set_style_border_width(panel, 1, 0);
    lv_obj_set_style_border_color(panel, p.border, 0);
    lv_obj_center(panel);
  }
  lv_obj_set_style_pad_all(panel, 16, 0);
  lv_obj_set_style_pad_row(panel, 10, 0);
  lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
  lv_obj_t* t = ui_label(panel, title, F20, p.text);
  lv_obj_set_width(t, lv_pct(100));
  lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
  lv_obj_t* body = ui_box(panel);
  lv_obj_set_width(body, lv_pct(100));
  lv_obj_set_flex_grow(body, 1);
  lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(body, 10, 0);
  return body;
}

// Shared context for the two text-entry dialogs (only one can be open).
static struct {
  lv_obj_t* ta;
  lv_obj_t* status;
  TextLiveFn live;
  TextDoneFn done;
  void* ctx;
  int digits;
} s_txt;

static void text_changed_cb(lv_event_t*) {
  if (s_txt.live) s_txt.live(lv_textarea_get_text(s_txt.ta), s_txt.status, s_txt.ctx);
}

static void text_finish(bool ok) {
  TextDoneFn done = s_txt.done;
  void* ctx = s_txt.ctx;
  char buf[96];
  snprintf(buf, sizeof(buf), "%s", lv_textarea_get_text(s_txt.ta));
  ui_modal_close();
  if (ok && done) done(buf, ctx);
}

static void kb_event_cb(lv_event_t* e) {
  lv_event_code_t c = lv_event_get_code(e);
  if (c == LV_EVENT_READY) text_finish(true);
  else if (c == LV_EVENT_CANCEL) text_finish(false);
}

static lv_obj_t* make_textarea(lv_obj_t* parent, const char* initial, int maxLen, const char* accepted, bool password) {
  const Pal& p = pal();
  lv_obj_t* ta = lv_textarea_create(parent);
  lv_textarea_set_one_line(ta, true);
  lv_textarea_set_max_length(ta, maxLen);
  if (accepted) lv_textarea_set_accepted_chars(ta, accepted);
  lv_textarea_set_password_mode(ta, password);
  lv_textarea_set_text(ta, initial ? initial : "");
  lv_obj_set_width(ta, lv_pct(100));
  lv_obj_set_style_text_font(ta, F24, 0);
  lv_obj_set_style_text_letter_space(ta, 2, 0);
  lv_obj_set_style_border_color(ta, p.gold, LV_STATE_FOCUSED);
  lv_obj_set_style_border_width(ta, 2, 0);
  lv_obj_add_state(ta, LV_STATE_FOCUSED);
  lv_obj_add_event_cb(ta, text_changed_cb, LV_EVENT_VALUE_CHANGED, nullptr);
  return ta;
}

void ui_text_modal(const char* title, const char* initial, int maxLen, const char* accepted, bool upper,
                   bool password, TextLiveFn live, TextDoneFn done, void* ctx) {
  lv_obj_t* body = ui_modal_open(title, true);
  s_txt = {nullptr, nullptr, live, done, ctx, 0};
  s_txt.ta = make_textarea(body, initial, maxLen, accepted, password);
  s_txt.status = ui_wrap_label(body, "", F16, pal().text2);
  lv_obj_t* spacer = ui_box(body);
  lv_obj_set_flex_grow(spacer, 1);
  lv_obj_t* kb = lv_keyboard_create(body);
  lv_obj_set_size(kb, lv_pct(100), lv_pct(ui_landscape() ? 58 : 42));
  lv_keyboard_set_mode(kb, upper ? LV_KEYBOARD_MODE_TEXT_UPPER : LV_KEYBOARD_MODE_TEXT_LOWER);
  lv_keyboard_set_textarea(kb, s_txt.ta);
  lv_obj_add_event_cb(kb, kb_event_cb, LV_EVENT_READY, nullptr);
  lv_obj_add_event_cb(kb, kb_event_cb, LV_EVENT_CANCEL, nullptr);
  text_changed_cb(nullptr);
}

static const char* kHexMap[] = {"1", "2", "3", "A", "\n", "4", "5", "6", "B", "\n", "7", "8", "9", "C", "\n",
                                "0", "D", "E", "F", "\n", LV_SYMBOL_BACKSPACE, "Cancel", "OK", ""};

static void hex_key_cb(lv_event_t* e) {
  lv_obj_t* m = lv_event_get_target(e);
  const char* txt = lv_btnmatrix_get_btn_text(m, lv_btnmatrix_get_selected_btn(m));
  if (!txt) return;
  if (!strcmp(txt, "OK")) {
    if ((int)strlen(lv_textarea_get_text(s_txt.ta)) != s_txt.digits) {
      char msg[40];
      snprintf(msg, sizeof(msg), "Enter exactly %d hex digits", s_txt.digits);
      ui_toast(msg, true);
      return;
    }
    text_finish(true);
  } else if (!strcmp(txt, "Cancel")) {
    text_finish(false);
  } else if (!strcmp(txt, LV_SYMBOL_BACKSPACE)) {
    lv_textarea_del_char(s_txt.ta);
  } else {
    lv_textarea_add_text(s_txt.ta, txt);
  }
}

void ui_hex_modal(const char* title, const char* initial, int digits, TextLiveFn live, TextDoneFn done, void* ctx) {
  const Pal& p = pal();
  lv_obj_t* body = ui_modal_open(title, false);
  s_txt = {nullptr, nullptr, live, done, ctx, digits};
  s_txt.ta = make_textarea(body, initial, digits, "0123456789ABCDEF", false);
  s_txt.status = ui_wrap_label(body, "", F14, p.text2);
  lv_obj_t* m = lv_btnmatrix_create(body);
  lv_btnmatrix_set_map(m, kHexMap);
  lv_obj_set_width(m, lv_pct(100));
  lv_obj_set_flex_grow(m, 1);
  lv_obj_set_style_bg_opa(m, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(m, 0, 0);
  lv_obj_set_style_pad_all(m, 0, 0);
  lv_obj_set_style_text_font(m, F20, LV_PART_ITEMS);
  lv_obj_set_style_radius(m, 10, LV_PART_ITEMS);
  lv_obj_add_event_cb(m, hex_key_cb, LV_EVENT_VALUE_CHANGED, nullptr);
  text_changed_cb(nullptr);
  (void)modal_cancel_cb;
}
