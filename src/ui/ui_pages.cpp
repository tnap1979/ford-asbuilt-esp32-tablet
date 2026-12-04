#include "ford_part.h"
#include "fab_platform.h"
#include "../app/reports.h"
#include "../app/ab_explain.h"
#include "ui_internal.h"
#include "../app/fab_log.h"
#include "vin.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

static void req_cb(lv_event_t* e) { app_request((JobKind)(intptr_t)lv_event_get_user_data(e)); }
static void related_guides_row(lv_obj_t* parent, uint16_t addr);  // defined with the Resources tool

static lv_obj_t* empty_state(lv_obj_t* parent, const char* title, const char* text) {
  lv_obj_t* c = ui_card(parent);
  ui_label(c, title, F20, pal().text);
  ui_wrap_label(c, text, F14, pal().text2);
  return c;
}

// ================================================================= Vehicle ==
static const char* kVinChars = "0123456789ABCDEFGHJKLMNPRSTUVWXYZabcdefghjklmnprstuvwxyz";

static void vin_live(const char* text, lv_obj_t* status, void*) {
  char vin[18];
  vin_normalize(text, vin);
  size_t n = strlen(vin);
  char msg[160];
  if (n < 17) {
    snprintf(msg, sizeof(msg), "%d of 17 characters", (int)n);
    lv_obj_set_style_text_color(status, pal().text2, 0);
  } else {
    VinInfo vi = vin_decode(vin);
    if (vi.northAmerica && !vi.checkDigitOk) {
      snprintf(msg, sizeof(msg), "Check digit does not match (position 9 should be %c). Re-check the characters.", vin_check_digit(vin));
      lv_obj_set_style_text_color(status, pal().red, 0);
    } else {
      snprintf(msg, sizeof(msg), "%s%d %s%s%s", vi.northAmerica ? "Check digit OK  -  " : "", vi.year,
               vi.isFordFamily ? vi.make : "Not a Ford / Lincoln / Mercury VIN", vi.region[0] ? ", built in " : "", vi.region);
      lv_obj_set_style_text_color(status, vi.isFordFamily ? pal().gold : pal().red, 0);
    }
  }
  lv_label_set_text(status, msg);
}

static void vin_done(const char* text, void*) {
  char vin[18];
  vin_normalize(text, vin);
  VinInfo vi = vin_decode(vin);
  if (!vi.lengthOk) return ui_toast("A VIN has 17 characters", true);
  if (vi.northAmerica && !vi.checkDigitOk) return ui_toast("VIN check digit does not match - not saved", true);
  app_set_vehicle_vin(vin, VehSource::VinTyped);
  ui_refresh();
}

static void vin_enter_cb(lv_event_t*) {
  ui_text_modal("Enter VIN", g_app.vin, 17, kVinChars, true, false, vin_live, vin_done, nullptr);
}

// Manual make / model / year / trim picker
static lv_obj_t *s_ddMake, *s_ddModel, *s_ddYear, *s_ddTrim;
static char s_opts[1024];

static void dd_text(lv_obj_t* dd, char* out, size_t cap) { lv_dropdown_get_selected_str(dd, out, (uint32_t)cap); }

static void manual_fill(int level) {
  char make[16], model[28], year[8];
  if (level <= 0) {
    vehicle_list_makes(s_opts, sizeof(s_opts));
    lv_dropdown_set_options(s_ddMake, s_opts);
    if (g_app.veh.make[0]) {
      int32_t i = lv_dropdown_get_option_index(s_ddMake, g_app.veh.make);
      if (i >= 0) lv_dropdown_set_selected(s_ddMake, (uint16_t)i);
    }
  }
  dd_text(s_ddMake, make, sizeof(make));
  if (level <= 1) {
    vehicle_list_models(make, s_opts, sizeof(s_opts));
    lv_dropdown_set_options(s_ddModel, s_opts);
    if (level == 0 && g_app.veh.model[0]) {
      int32_t i = lv_dropdown_get_option_index(s_ddModel, g_app.veh.model);
      if (i >= 0) lv_dropdown_set_selected(s_ddModel, (uint16_t)i);
    }
  }
  dd_text(s_ddModel, model, sizeof(model));
  if (level <= 2) {
    vehicle_list_years(make, model, s_opts, sizeof(s_opts));
    lv_dropdown_set_options(s_ddYear, s_opts);
    if (level == 0 && g_app.veh.year) {
      snprintf(year, sizeof(year), "%d", g_app.veh.year);
      int32_t i = lv_dropdown_get_option_index(s_ddYear, year);
      if (i >= 0) lv_dropdown_set_selected(s_ddYear, (uint16_t)i);
    }
  }
  dd_text(s_ddYear, year, sizeof(year));
  vehicle_list_trims(make, model, (uint16_t)atoi(year), s_opts, sizeof(s_opts));
  lv_dropdown_set_options(s_ddTrim, s_opts);
  if (level == 0 && g_app.veh.trim[0]) {
    int32_t i = lv_dropdown_get_option_index(s_ddTrim, g_app.veh.trim);
    if (i >= 0) lv_dropdown_set_selected(s_ddTrim, (uint16_t)i);
  }
}

static void manual_changed_cb(lv_event_t* e) { manual_fill((int)(intptr_t)lv_event_get_user_data(e)); }

static void manual_apply_cb(lv_event_t*) {
  char make[16], model[28], year[8], trim[28];
  dd_text(s_ddMake, make, sizeof(make));
  dd_text(s_ddModel, model, sizeof(model));
  dd_text(s_ddYear, year, sizeof(year));
  dd_text(s_ddTrim, trim, sizeof(trim));
  ui_modal_close();
  app_set_vehicle_manual(make, model, (uint16_t)atoi(year), trim);
  ui_refresh();
}

static void modal_close_cb(lv_event_t*) { ui_modal_close(); }

static lv_obj_t* picker(lv_obj_t* parent, const char* caption, int level) {
  lv_obj_t* col = ui_box(parent);
  lv_obj_set_size(col, ui_landscape() ? lv_pct(48) : lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(col, 4, 0);
  ui_label(col, caption, F12, pal().text2);
  lv_obj_t* dd = lv_dropdown_create(col);
  lv_obj_set_width(dd, lv_pct(100));
  lv_obj_add_event_cb(dd, manual_changed_cb, LV_EVENT_VALUE_CHANGED, (void*)(intptr_t)level);
  return dd;
}

static void manual_open_cb(lv_event_t*) {
  lv_obj_t* body = ui_modal_open("Select vehicle", false);
  lv_obj_t* grid = ui_row(body, 12);
  lv_obj_set_flex_grow(grid, 1);
  lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  s_ddMake = picker(grid, "MAKE", 1);
  s_ddModel = picker(grid, "MODEL", 2);
  s_ddYear = picker(grid, "MODEL YEAR", 3);
  s_ddTrim = picker(grid, "TRIM", 4);
  manual_fill(0);
  lv_obj_t* btns = ui_row(body);
  lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_button(btns, "Cancel", BTN_GHOST, modal_close_cb);
  ui_button(btns, "Use this vehicle", BTN_GOLD, manual_apply_cb);
}

void page_vehicle(lv_obj_t* parent) {
  const Pal& p = pal();
  const VehicleId& v = g_app.veh;
  bool have = v.year || v.model[0] || g_app.vin[0];
  lv_obj_t* c = ui_card(parent);
  ui_label(c, "VEHICLE", F12, p.gold);
  if (!have) {
    ui_label(c, "No vehicle selected", F28, p.text);
    ui_wrap_label(c, "Read the VIN from the vehicle, type it in, or pick the make, model, year and trim by hand.", F14, p.text2);
  } else {
    char t[80];
    snprintf(t, sizeof(t), "%d %s %s", v.year, v.make, v.model[0] ? v.model : "(model not set)");
    ui_wrap_label(c, t, F28, p.text);
    if (v.trim[0]) ui_label(c, v.trim, F16, p.text2);
    if (g_app.vin[0]) {
      lv_obj_t* l = ui_label(c, g_app.vin, F20, p.text);
      lv_obj_set_style_text_letter_space(l, 2, 0);
    }
    lv_obj_t* chips = ui_row(c, 8);
    static const char* kSrc[] = {"", "VIN read from vehicle", "VIN typed in", "Selected manually"};
    if (g_app.vehSource != VehSource::None) ui_chip(chips, kSrc[(int)g_app.vehSource], p.goldSoft, p.text);
    ui_chip(chips, arch_name(v.arch), p.surf2, p.text);
    if (v.modelGuessed) ui_chip(chips, "Model guessed from VIN - confirm", p.redSoft, p.red);
    ui_wrap_label(c, arch_note(v.arch), F14, p.text2);
  }
  lv_obj_t* row = ui_row(parent);
  ui_button(row, LV_SYMBOL_DOWNLOAD "  Read VIN from vehicle", BTN_GOLD, req_cb, (void*)(intptr_t)JobKind::ReadVin);
  ui_button(row, LV_SYMBOL_KEYBOARD "  Enter VIN", BTN_OUTLINE, vin_enter_cb);
  ui_button(row, LV_SYMBOL_LIST "  Select manually", BTN_OUTLINE, manual_open_cb);
  if (g_app.vin[0]) ui_button(row, LV_SYMBOL_REFRESH "  Look up online", BTN_GHOST, req_cb, (void*)(intptr_t)JobKind::VinOnline);

  lv_obj_t* h = ui_card(parent);
  ui_label(h, "HOW IT WORKS", F12, p.gold);
  ui_wrap_label(h,
                "1.  Link: connect to the car directly or through the dongle.\n"
                "2.  Modules: scan to see which modules answer.\n"
                "3.  As-Built: read a module, change features, review, then write.\n"
                "The original data of a module is saved before anything is written to it.",
                F14, p.text);
}

// ================================================================= Modules ==
static void module_cb(lv_event_t* e) {
  // Just record the tap. The heavy work (loading + parsing the feature database and
  // rebuilding the page) runs in loop(), not here: doing it inside the LVGL event
  // stack overflows the loop-task stack and tears down the widget tree that is
  // currently dispatching this very event.
  g_app.pendingModule = (int)(intptr_t)lv_event_get_user_data(e);
}

static int s_modPage = 0, s_modPages = 1;
static void mod_prev_cb(lv_event_t*) { if (s_modPage > 0) { s_modPage--; ui_refresh(); } }
static void mod_next_cb(lv_event_t*) { if (s_modPage + 1 < s_modPages) { s_modPage++; ui_refresh(); } }

void page_modules(lv_obj_t* parent) {
  const Pal& p = pal();
  lv_obj_clear_flag(parent, LV_OBJ_FLAG_SCROLLABLE);  // paged: one screenful at a time, never scrolls

  lv_obj_t* head = ui_row(parent);
  lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  int present = 0;
  for (int i = 0; i < g_app.moduleCount; i++) present += g_app.modules[i].present;
  char t[64];
  if (g_app.scanned) snprintf(t, sizeof(t), "%d modules answered", present);
  else snprintf(t, sizeof(t), "Module directory (not scanned)");
  ui_label(head, t, F20, p.text);
  ui_button(head, LV_SYMBOL_REFRESH "  Scan modules", BTN_GOLD, req_cb, (void*)(intptr_t)JobKind::Scan);

  // Build the list of modules to show (respecting the scanned/present filter), then page it.
  int vis[96];
  int nvis = 0;
  for (int i = 0; i < g_app.moduleCount && nvis < 96; i++)
    if (!(g_app.scanned && !g_app.modules[i].present)) vis[nvis++] = i;

  const int perPage = ui_landscape() ? 4 : 8;
  s_modPages = (nvis + perPage - 1) / perPage;
  if (s_modPages < 1) s_modPages = 1;
  if (s_modPage >= s_modPages) s_modPage = s_modPages - 1;
  if (s_modPage < 0) s_modPage = 0;
  int startK = s_modPage * perPage;
  int endK = startK + perPage;
  if (endK > nvis) endK = nvis;

  for (int k = startK; k < endK; k++) {
    int i = vis[k];
    const ModuleEntry& m = g_app.modules[i];
    lv_obj_t* r = ui_box(parent);
    lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(r, p.surf, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(r, p.goldSoft, LV_STATE_PRESSED);
    lv_obj_set_style_radius(r, 12, 0);
    lv_obj_set_style_border_width(r, i == g_app.selModule ? 2 : 1, 0);
    lv_obj_set_style_border_color(r, i == g_app.selModule ? p.gold : p.border, 0);
    lv_obj_set_style_pad_hor(r, 14, 0);
    lv_obj_set_style_pad_ver(r, 10, 0);
    lv_obj_set_style_pad_column(r, 12, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, module_cb, LV_EVENT_CLICKED, (void*)(intptr_t)i);
    lv_obj_t* tag = ui_label(r, m.tag, F20, g_app.scanned ? p.gold : p.text2);
    lv_obj_set_width(tag, 72);
    lv_obj_t* mid = ui_box(r);
    lv_obj_set_height(mid, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(mid, 1);
    lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(mid, 2, 0);
    lv_obj_clear_flag(mid, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t* nm = ui_label(mid, m.name, F16, p.text);
    lv_obj_set_width(nm, lv_pct(100));
    lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
    // Line 2: address + software and hardware numbers. Line 3: what those numbers mean.
    char sub[96];
    if (m.part[0] && m.hw[0]) snprintf(sub, sizeof(sub), "%03X   Software %s   Hardware %s", m.addr, m.part, m.hw);
    else snprintf(sub, sizeof(sub), "%03X%s%s", m.addr, m.part[0] ? "   " : "", m.part);
    lv_obj_t* sl = ui_label(mid, sub, F12, p.text2);
    lv_obj_set_width(sl, lv_pct(100));
    lv_label_set_long_mode(sl, LV_LABEL_LONG_DOT);
    char dec[96];
    if (ford_part_describe(m.hw[0] ? m.hw : m.part, dec, sizeof(dec))) {
      lv_obj_t* dl = ui_label(mid, dec, F12, p.gold);
      lv_obj_set_width(dl, lv_pct(100));
      lv_label_set_long_mode(dl, LV_LABEL_LONG_DOT);
    }
    if (m.critical) ui_chip(r, "SAFETY", p.redSoft, p.red);
    ui_label(r, LV_SYMBOL_RIGHT, F16, p.text2);
  }
  if (g_app.scanned && present == 0)
    empty_state(parent, "Nothing answered", "Check the ignition is on, the bitrate on the Link tab matches the bus you are plugged into, and try again.");

  // Page controls (no scrolling): Prev | page x/y | Next
  if (s_modPages > 1) {
    lv_obj_t* pager = ui_row(parent);
    lv_obj_set_flex_align(pager, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_top(pager, 6, 0);
    lv_obj_t* prev = ui_button(pager, LV_SYMBOL_LEFT "   PREV", BTN_GOLD, mod_prev_cb);
    ui_set_enabled(prev, s_modPage > 0);
    char pg[24];
    snprintf(pg, sizeof(pg), "Page %d / %d", s_modPage + 1, s_modPages);
    ui_label(pager, pg, F20, p.gold);
    lv_obj_t* next = ui_button(pager, "NEXT   " LV_SYMBOL_RIGHT, BTN_GOLD, mod_next_cb);
    ui_set_enabled(next, s_modPage + 1 < s_modPages);
  }
}

// ================================================================ As-Built ==
static int s_selBlock = 0, s_selLine = 1;  // block index into g_app.ab.blocks, 1-based line
static lv_obj_t* s_featPane = nullptr;
static lv_obj_t* s_writeBtn = nullptr;
static lv_obj_t* s_writeLabel = nullptr;
static std::vector<lv_obj_t*> s_rows;
static int s_dbMap[MAX_DBS];
static uint16_t s_abAddr = 0;

static inline int row_block(lv_obj_t* r) { return (int)((intptr_t)lv_obj_get_user_data(r) >> 8); }
static inline int row_line(lv_obj_t* r) { return (int)((intptr_t)lv_obj_get_user_data(r) & 0xFF); }

static bool line_changed(const AbBlock& b, int line) {
  int off = (line - 1) * AB_LINE_BYTES;
  return memcmp(b.data + off, b.orig + off, ab_line_len(b, line)) != 0;
}

// "0133 0787 20" + dimmed checksum, using label recolor
static void line_hex(uint16_t addr, const AbBlock& b, int line, bool orig, char* out, size_t cap) {
  int n = ab_line_len(b, line);
  const uint8_t* d = (orig ? b.orig : b.data) + (line - 1) * AB_LINE_BYTES;
  size_t o = 0;
  for (int i = 0; i < n; i++) o += snprintf(out + o, cap - o, "%02X%s", d[i], (i % 2 == 1) ? " " : "");
  lv_color32_t c;
  c.full = lv_color_to32(pal().text2);
  snprintf(out + o, cap - o, "#%02X%02X%02X %02X#", c.ch.red, c.ch.green, c.ch.blue, ab_checksum(addr, b.block, (uint8_t)line, d, n));
}

static void style_row(lv_obj_t* r) {
  const Pal& p = pal();
  const AbBlock& b = g_app.ab.blocks[row_block(r)];
  int line = row_line(r);
  bool sel = row_block(r) == s_selBlock && line == s_selLine;
  bool chg = line_changed(b, line);
  lv_obj_set_style_bg_color(r, chg ? p.goldSoft : p.surf, 0);
  lv_obj_set_style_border_color(r, sel ? p.gold : (chg ? p.goldSoft : p.surf), 0);
  char hex[64];
  line_hex(g_app.ab.addr, b, line, false, hex, sizeof(hex));
  lv_label_set_text(lv_obj_get_child(r, 1), hex);
  lv_obj_set_style_text_color(lv_obj_get_child(r, 0), chg ? p.red : p.text2, 0);
}

static void build_features();

static void asbuilt_soft_refresh() {
  for (lv_obj_t* r : s_rows) style_row(r);
  build_features();
  int n = g_app.ab.dirtyCount();
  char t[40];
  if (n) snprintf(t, sizeof(t), LV_SYMBOL_UPLOAD "  Write %d block%s", n, n == 1 ? "" : "s");
  else snprintf(t, sizeof(t), LV_SYMBOL_UPLOAD "  Write");
  lv_label_set_text(s_writeLabel, t);
  ui_set_enabled(s_writeBtn, n > 0);
}

static void row_cb(lv_event_t* e) {
  lv_obj_t* r = lv_event_get_target(e);
  s_selBlock = row_block(r);
  s_selLine = row_line(r);
  asbuilt_soft_refresh();
}

// --- feature value editing ---
static void field_hex_done(const char* text, void* ctx) {
  const AbFeature& f = g_db.features()[(size_t)(intptr_t)ctx];
  AbBlock* b = g_app.ab.find(f.block);
  if (!b || !ab_field_set_hex(*b, f, text)) ui_toast("That field is outside the data this module returned", true);
  asbuilt_soft_refresh();
}

static void field_hex_open(int featIdx) {
  const AbFeature& f = g_db.features()[featIdx];
  AbBlock* b = g_app.ab.find(f.block);
  if (!b) return;
  char cur[12], title[80];
  ab_field_hex(*b, f, cur, sizeof(cur));
  snprintf(title, sizeof(title), "%.60s (hex)", f.title);
  ui_hex_modal(title, cur, f.nNib, nullptr, field_hex_done, (void*)(intptr_t)featIdx);
}

// --- digit-by-digit editor: tap a digit to see what it means, tap 0-F to set it ---
static int s_dBlk = 0, s_dLine = 1, s_dNib = 0;   // block index, line, digit (0-based)
static void digits_open();
static void digit_pick_cb(lv_event_t* e) { s_dNib = (int)(intptr_t)lv_event_get_user_data(e); ui_modal_close(); digits_open(); }
static void digit_val_cb(lv_event_t* e) {
  if (s_dBlk < g_app.ab.count) ab_digit_set(g_app.ab.blocks[s_dBlk], s_dLine, s_dNib, (uint8_t)(intptr_t)lv_event_get_user_data(e));
  ui_modal_close();
  asbuilt_soft_refresh();
  digits_open();
}
static void digit_undo_cb(lv_event_t*) {
  if (s_dBlk < g_app.ab.count) {
    AbBlock& b = g_app.ab.blocks[s_dBlk];
    for (int n = 0; n < ab_digit_count(b, s_dLine); n++) ab_digit_set(b, s_dLine, n, ab_digit_get(b, s_dLine, n, true));
  }
  ui_modal_close();
  asbuilt_soft_refresh();
  digits_open();
}
static void digits_done_cb(lv_event_t*) { ui_modal_close(); asbuilt_soft_refresh(); }
static void digits_open() {
  const Pal& p = pal();
  if (!g_app.ab.loaded || s_dBlk >= g_app.ab.count) return;
  const AbBlock& b = g_app.ab.blocks[s_dBlk];
  const int nd = ab_digit_count(b, s_dLine);
  if (s_dNib >= nd) s_dNib = 0;
  char a[16], t[48];
  ab_format_addr(g_app.ab.addr, b.block, (uint8_t)s_dLine, a, sizeof(a));
  snprintf(t, sizeof(t), "Edit digits  %s", a);
  lv_obj_t* body = ui_modal_open(t, false);
  lv_obj_t* digs = ui_row(body, 6);
  bool anyChg = false;
  for (int n = 0; n < nd; n++) {
    const uint8_t v = ab_digit_get(b, s_dLine, n);
    const bool chg = v != ab_digit_get(b, s_dLine, n, true);
    anyChg |= chg;
    char d[16];
    snprintf(d, sizeof(d), "%X\n%d", v, n + 1);
    lv_obj_t* btn = ui_button(digs, d, n == s_dNib ? BTN_GOLD : BTN_OUTLINE, digit_pick_cb, (void*)(intptr_t)n);
    if (chg && n != s_dNib) lv_obj_set_style_text_color(lv_obj_get_child(btn, 0), p.red, 0);
  }
  ui_wrap_label(body, ab_digit_explain(g_db, b, g_app.ab.addr, s_dLine, s_dNib).c_str(), F16, p.text);
  snprintf(t, sizeof(t), "Set digit %d to:", s_dNib + 1);
  ui_label(body, t, F14, p.gold);
  lv_obj_t* vals = ui_row(body, 6);
  const uint8_t cur = ab_digit_get(b, s_dLine, s_dNib);
  for (int v = 0; v < 16; v++) {
    char h[4];
    snprintf(h, sizeof(h), "%X", v);
    ui_button(vals, h, v == cur ? BTN_GOLD : BTN_OUTLINE, digit_val_cb, (void*)(intptr_t)v);
  }
  ui_wrap_label(body, "Changes stay here until you press Write. Red digits differ from what the car had.", F14, p.text2);
  lv_obj_t* btns = ui_row(body);
  lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  if (anyChg) ui_button(btns, "Undo this line", BTN_GHOST, digit_undo_cb);
  ui_button(btns, "Done", BTN_GOLD, digits_done_cb);
}
static void edit_digits_cb(lv_event_t*) {
  if (!g_app.ab.loaded || s_selBlock >= g_app.ab.count) return;
  s_dBlk = s_selBlock; s_dLine = s_selLine; s_dNib = 0;
  digits_open();
}
static void feat_digits_cb(lv_event_t* e) {
  const AbFeature& f = g_db.features()[(size_t)(intptr_t)lv_event_get_user_data(e)];
  for (int i = 0; i < g_app.ab.count; i++) if (g_app.ab.blocks[i].block == f.block) s_dBlk = i;
  s_dLine = f.line; s_dNib = f.startNib;
  ui_modal_close();
  digits_open();
}
static void feat_revert_cb(lv_event_t* e) {
  const AbFeature& f = g_db.features()[(size_t)(intptr_t)lv_event_get_user_data(e)];
  AbBlock* b = g_app.ab.find(f.block);
  if (b) for (int n = f.startNib; n < f.startNib + f.nNib; n++) ab_digit_set(*b, f.line, n, ab_digit_get(*b, f.line, n, true));
  ui_modal_close();
  asbuilt_soft_refresh();
}

static void value_pick_cb(lv_event_t* e) {
  intptr_t ud = (intptr_t)lv_event_get_user_data(e);
  int featIdx = (int)(ud >> 16), valIdx = (int)(ud & 0xFFFF);
  const AbFeature& f = g_db.features()[featIdx];
  if (valIdx == 0xFFFF) return field_hex_open(featIdx);
  AbBlock* b = g_app.ab.find(f.block);
  ui_modal_close();
  if (!b || !ab_field_set_hex(*b, f, g_db.value(f, valIdx).key)) ui_toast("That field is outside the data this module returned", true);
  asbuilt_soft_refresh();
}

static void feature_cb(lv_event_t* e) {
  const Pal& p = pal();
  int featIdx = (int)(intptr_t)lv_event_get_user_data(e);
  const AbFeature& f = g_db.features()[featIdx];
  AbBlock* b = g_app.ab.find(f.block);
  if (!b) return;
  char cur[12];
  ab_field_hex(*b, f, cur, sizeof(cur));
  const std::string plain = ab_plain_title(f.title);
  lv_obj_t* body = ui_modal_open(plain.c_str(), false);
  lv_obj_t* list = ui_box(body);
  lv_obj_set_width(list, lv_pct(100));
  lv_obj_set_flex_grow(list, 1);
  lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(list, 6, 0);
  lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  ui_wrap_label(list, ab_explain(g_db, f, *b, g_app.ab.addr).c_str(), F14, p.text);
  if (f.valCount) ui_label(list, "Choose:", F14, p.gold);
  for (int i = 0; i < f.valCount; i++) {
    const AbValue& v = g_db.value(f, i);
    bool isCur = !strcasecmp(v.key, cur);
    lv_obj_t* o = ui_box(list);
    lv_obj_set_size(o, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_radius(o, 10, 0);
    lv_obj_set_style_bg_color(o, isCur ? p.goldSoft : p.bg, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, p.surf2, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(o, isCur ? 2 : 0, 0);
    lv_obj_set_style_border_color(o, p.gold, 0);
    lv_obj_set_style_pad_all(o, 12, 0);
    lv_obj_set_style_pad_column(o, 12, 0);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, value_pick_cb, LV_EVENT_CLICKED, (void*)(((intptr_t)featIdx << 16) | i));
    ui_label(o, v.key, F16, p.gold);
    lv_obj_t* l = ui_label(o, v.label, F14, p.text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_flex_grow(l, 1);
  }
  lv_obj_t* btns = ui_row(body);
  lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  {
    bool chg = false;
    for (int n = f.startNib; n < f.startNib + f.nNib; n++) chg |= ab_digit_get(*b, f.line, n) != ab_digit_get(*b, f.line, n, true);
    if (chg) ui_button(btns, "Put back as it was", BTN_GHOST, feat_revert_cb, (void*)(intptr_t)featIdx);
  }
  ui_button(btns, "Set digits by hand", BTN_OUTLINE, feat_digits_cb, (void*)(intptr_t)featIdx);
  ui_button(btns, "Type hex value", BTN_GHOST, value_pick_cb, (void*)(((intptr_t)featIdx << 16) | 0xFFFF));
  ui_button(btns, "Close", BTN_GHOST, modal_close_cb);
}

static void build_features() {
  const Pal& p = pal();
  if (!s_featPane) return;
  lv_obj_clean(s_featPane);
  if (!g_app.ab.loaded || s_selBlock >= g_app.ab.count) return;
  const AbBlock& b = g_app.ab.blocks[s_selBlock];
  char addr[16];
  ab_format_addr(g_app.ab.addr, b.block, (uint8_t)s_selLine, addr, sizeof(addr));
  ui_label(s_featPane, addr, F20, p.text);
  if (line_changed(b, s_selLine)) {
    char was[64], t[96];
    line_hex(g_app.ab.addr, b, s_selLine, true, was, sizeof(was));
    snprintf(t, sizeof(t), "was  %s", was);
    lv_obj_t* l = ui_label(s_featPane, t, F14, p.red);
    lv_label_set_recolor(l, true);
  }
  int shown = 0;
  if (g_db.loaded()) {
    const FeatVec& fs = g_db.features();
    for (size_t i = 0; i < fs.size(); i++) {
      const AbFeature& f = fs[i];
      if (f.block != b.block || f.line != s_selLine) continue;
      shown++;
      lv_obj_t* o = ui_box(s_featPane);
      lv_obj_set_size(o, lv_pct(100), LV_SIZE_CONTENT);
      lv_obj_set_style_bg_color(o, p.surf, 0);
      lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
      lv_obj_set_style_bg_color(o, p.goldSoft, LV_STATE_PRESSED);
      lv_obj_set_style_radius(o, 10, 0);
      lv_obj_set_style_border_width(o, 1, 0);
      lv_obj_set_style_border_color(o, p.border, 0);
      lv_obj_set_style_pad_all(o, 10, 0);
      lv_obj_set_style_pad_row(o, 4, 0);
      lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
      lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_add_event_cb(o, feature_cb, LV_EVENT_CLICKED, (void*)(intptr_t)i);
      ui_wrap_label(o, ab_plain_title(f.title).c_str(), F14, p.text);
      char cur[12], val[200];
      ab_field_hex(b, f, cur, sizeof(cur));
      const char* lab = g_db.currentLabel(f, b);
      uint32_t now = ab_get_bits(b, f.line, f.startNib * 4, f.nNib * 4);
      AbBlock ob = b;
      memcpy(ob.data, b.orig, b.len);
      bool chg = now != ab_get_bits(ob, f.line, f.startNib * 4, f.nNib * 4);
      snprintf(val, sizeof(val), "%s   %.170s", cur, lab ? lab : (f.valCount ? "(not a listed value)" : ""));
      ui_wrap_label(o, val, F14, chg ? p.red : p.gold);
    }
  }
  if (!shown)
    ui_wrap_label(s_featPane, g_db.loaded() ? "The selected database has no entries for this line. Use Edit digits to change it digit by digit."
                                            : "No feature database loaded for this module. Use Edit digits to change this line digit by digit.",
                  F14, p.text2);
}

// --- line hex editing ---
static void line_live(const char* text, lv_obj_t* status, void*) {
  const AbBlock& b = g_app.ab.blocks[s_selBlock];
  int n = ab_line_len(b, s_selLine);
  if ((int)strlen(text) != n * 2) {
    lv_label_set_text_fmt(status, "%d of %d hex digits. The checksum is calculated for you.", (int)strlen(text), n * 2);
    return;
  }
  uint8_t d[AB_LINE_BYTES];
  for (int i = 0; i < n; i++) {
    char byte[3] = {text[2 * i], text[2 * i + 1], 0};
    d[i] = (uint8_t)strtoul(byte, nullptr, 16);
  }
  lv_label_set_text_fmt(status, "Checksum will be %02X", ab_checksum(g_app.ab.addr, b.block, (uint8_t)s_selLine, d, n));
}

static void line_done(const char* text, void*) {
  AbBlock& b = g_app.ab.blocks[s_selBlock];
  int n = ab_line_len(b, s_selLine);
  for (int i = 0; i < n; i++) {
    char byte[3] = {text[2 * i], text[2 * i + 1], 0};
    b.data[(s_selLine - 1) * AB_LINE_BYTES + i] = (uint8_t)strtoul(byte, nullptr, 16);
  }
  asbuilt_soft_refresh();
}

static void edit_hex_cb(lv_event_t*) {
  if (!g_app.ab.loaded || s_selBlock >= g_app.ab.count) return;
  const AbBlock& b = g_app.ab.blocks[s_selBlock];
  int n = ab_line_len(b, s_selLine);
  char cur[2 * AB_LINE_BYTES + 1] = "", title[40], addr[16];
  for (int i = 0; i < n; i++) snprintf(cur + 2 * i, 3, "%02X", b.data[(s_selLine - 1) * AB_LINE_BYTES + i]);
  ab_format_addr(g_app.ab.addr, b.block, (uint8_t)s_selLine, addr, sizeof(addr));
  snprintf(title, sizeof(title), "Edit %s", addr);
  ui_hex_modal(title, cur, n * 2, line_live, line_done, nullptr);
}

static void revert_cb(lv_event_t*) {
  g_app.ab.revert();
  asbuilt_soft_refresh();
}

// --- restore from backup ---
static char s_backupList[1024];
static void restore_pick_cb(lv_event_t* e) {
  const char* path = (const char*)lv_event_get_user_data(e);
  char* text = plat_read_file(path);
  ui_modal_close();
  char err[64] = "Could not read the backup file";
  if (text && app_import_backup_text(text, err, sizeof(err))) {
    int n = g_app.ab.dirtyCount();
    char msg[80];
    if (n) snprintf(msg, sizeof(msg), "Backup loaded: %d block%s differ. Review, then Write.", n, n == 1 ? "" : "s");
    else snprintf(msg, sizeof(msg), "Backup matches the module - nothing to restore");
    ui_toast(msg);
  } else {
    ui_toast(err, true);
  }
  free(text);
  asbuilt_soft_refresh();
}

static void restore_cb(lv_event_t*) {
  if (!g_app.ab.loaded) return ui_toast("Read the module first", true);
  int n = plat_list_backups(g_app.ab.addr, s_backupList, sizeof(s_backupList));
  if (n == 0) return ui_toast("No backups stored for this module yet");
  lv_obj_t* body = ui_modal_open("Restore from backup", false);
  lv_obj_t* list = ui_col(body, 6);
  lv_obj_set_flex_grow(list, 1);
  lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
  for (char* p = s_backupList; p && *p;) {
    char* e = strchr(p, '\n');
    if (e) *e = 0;
    lv_obj_t* b = ui_button(list, strrchr(p, '/') ? strrchr(p, '/') + 1 : p, BTN_OUTLINE, restore_pick_cb, p);
    lv_obj_set_width(b, lv_pct(100));
    p = e ? e + 1 : nullptr;
  }
  lv_obj_t* btns = ui_row(body);
  lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_button(btns, "Cancel", BTN_GHOST, modal_close_cb);
}

// --- write confirmation ---
static void write_go_cb(lv_event_t*) {
  ui_modal_close();
  app_request(JobKind::WriteAb);
}

static void write_cb(lv_event_t*) {
  const Pal& p = pal();
  const char* why = app_write_blocker();
  if (why) return ui_toast(why, true);
  const ModuleEntry* m = app_sel_module();
  char title[64];
  snprintf(title, sizeof(title), "Write to %s (%03X)?", m->tag, m->addr);
  lv_obj_t* body = ui_modal_open(title, false);
  lv_obj_t* list = ui_col(body, 6);
  lv_obj_set_flex_grow(list, 1);
  lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  for (int i = 0; i < g_app.ab.count; i++) {
    const AbBlock& b = g_app.ab.blocks[i];
    for (int l = 1; l <= ab_line_count(b); l++) {
      if (!line_changed(b, l)) continue;
      char addr[16], was[64], now[64], t[200];
      ab_format_addr(g_app.ab.addr, b.block, (uint8_t)l, addr, sizeof(addr));
      line_hex(g_app.ab.addr, b, l, true, was, sizeof(was));
      line_hex(g_app.ab.addr, b, l, false, now, sizeof(now));
      snprintf(t, sizeof(t), "%s\n%s  " LV_SYMBOL_RIGHT "  %s", addr, was, now);
      lv_obj_t* lab = ui_wrap_label(list, t, F16, p.text);
      lv_label_set_recolor(lab, true);
    }
  }
  ui_wrap_label(list,
                "Before writing: ignition ON, engine OFF, battery healthy or on a charger. Do not unplug or switch off until it finishes.\n"
                "The original data is saved to a backup file first, and every block is read back to confirm it.",
                F14, p.text2);
  if (m->critical) ui_wrap_label(list, "This is a safety or powertrain module. A wrong value can disable airbags, ABS or steering assist.", F14, p.red);
  lv_obj_t* btns = ui_row(body);
  lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_button(btns, "Cancel", BTN_GHOST, modal_close_cb);
  ui_button(btns, LV_SYMBOL_UPLOAD "  Write to module", BTN_RED, write_go_cb);
}

static void db_changed_cb(lv_event_t* e) {
  int sel = lv_dropdown_get_selected(lv_event_get_target(e));
  app_select_db(s_dbMap[sel]);
  build_features();
}

void page_asbuilt(lv_obj_t* parent) {
  dbg_crumb(60);
  const Pal& p = pal();
  s_rows.clear();
  s_featPane = nullptr;
  const ModuleEntry* m = app_sel_module();
  if (!m) {
    empty_state(parent, "No module selected", "Pick a module on the Modules tab to read and edit its as-built data.");
    return;
  }
  if (s_abAddr != m->addr || s_selBlock >= g_app.ab.count) {
    s_abAddr = m->addr;
    s_selBlock = 0;
    s_selLine = 1;
  }
  lv_obj_clear_flag(parent, LV_OBJ_FLAG_SCROLLABLE);  // the two panes scroll, not the page

  // Header: module + database selector
  lv_obj_t* head = ui_row(parent, 12);
  char t[80];
  snprintf(t, sizeof(t), "%s  %03X", m->tag, m->addr);
  ui_label(head, t, F20, p.gold);
  lv_obj_t* dd = lv_dropdown_create(head);
  lv_obj_set_flex_grow(dd, 1);
  lv_obj_set_style_min_width(dd, 220, 0);
  static char opts[MAX_DBS * 66];
  size_t o = 0;
  int n = 0, selOpt = 0;
  opts[0] = 0;
  for (int i = 0; i < g_app.dbCount; i++) {
    if (g_app.dbIndex[i].addr != m->addr) continue;
    if (i == g_app.selDb) selOpt = n;
    s_dbMap[n++] = i;
    o += snprintf(opts + o, sizeof(opts) - o, "%s%s", o ? "\n" : "", g_app.dbIndex[i].title);
  }
  if (g_app.selDb < 0) selOpt = n;
  s_dbMap[n] = -1;
  snprintf(opts + o, sizeof(opts) - o, "%sNo feature database", o ? "\n" : "");
  dbg_crumb(61);
  lv_dropdown_set_options_static(dd, opts);
  lv_dropdown_set_selected(dd, (uint16_t)selOpt);
  lv_obj_add_event_cb(dd, db_changed_cb, LV_EVENT_VALUE_CHANGED, nullptr);
  dbg_crumb(62);

  // Actions
  lv_obj_t* acts = ui_row(parent, 6);
  ui_button(acts, LV_SYMBOL_DOWNLOAD "  Read", BTN_GOLD, req_cb, (void*)(intptr_t)JobKind::ReadAb);
  ui_button(acts, LV_SYMBOL_SAVE "  Backup", BTN_OUTLINE, req_cb, (void*)(intptr_t)JobKind::SaveBackup);
  ui_button(acts, "Restore", BTN_OUTLINE, restore_cb);
  ui_button(acts, "Edit digits", BTN_OUTLINE, edit_digits_cb);
  ui_button(acts, "Type line", BTN_GHOST, edit_hex_cb);
  ui_button(acts, "Revert", BTN_GHOST, revert_cb);
  s_writeBtn = ui_button(acts, "", BTN_RED, write_cb);
  s_writeLabel = lv_obj_get_child(s_writeBtn, 0);
  related_guides_row(parent, m->addr);   // retrofit how-tos that touch this module

  if (!g_app.ab.loaded) {
    dbg_crumb(63);
    empty_state(parent, "Not read yet", g_app.linkStatus == LinkStatus::Connected
                                            ? "Press Read to load this module's as-built data."
                                            : "Connect on the Link tab, then press Read to load this module's as-built data.");
    dbg_crumb(64);
    asbuilt_soft_refresh();
    dbg_crumb(65);
    return;
  }

  bool land = ui_landscape();
  lv_obj_t* panes = ui_box(parent);
  lv_obj_set_width(panes, lv_pct(100));
  lv_obj_set_flex_grow(panes, 1);
  lv_obj_set_flex_flow(panes, land ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_column(panes, 12, 0);
  lv_obj_set_style_pad_row(panes, 12, 0);

  lv_obj_t* lines = ui_box(panes);
  if (land) lv_obj_set_size(lines, 300, lv_pct(100));
  else lv_obj_set_size(lines, lv_pct(100), lv_pct(42));
  lv_obj_set_flex_flow(lines, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(lines, 4, 0);
  lv_obj_add_flag(lines, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(lines, LV_DIR_VER);
  for (int i = 0; i < g_app.ab.count; i++) {
    const AbBlock& b = g_app.ab.blocks[i];
    for (int l = 1; l <= ab_line_count(b); l++) {
      lv_obj_t* r = ui_box(lines);
      lv_obj_set_size(r, lv_pct(100), 40);
      lv_obj_set_user_data(r, (void*)(intptr_t)((i << 8) | l));
      lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
      lv_obj_set_style_radius(r, 8, 0);
      lv_obj_set_style_border_width(r, 2, 0);
      lv_obj_set_style_pad_hor(r, 8, 0);
      lv_obj_set_style_pad_column(r, 10, 0);
      lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_add_event_cb(r, row_cb, LV_EVENT_CLICKED, nullptr);
      char addr[16];
      ab_format_addr(g_app.ab.addr, b.block, (uint8_t)l, addr, sizeof(addr));
      ui_label(r, addr, F14, p.text2);
      lv_obj_t* hx = ui_label(r, "", F16, p.text);
      lv_label_set_recolor(hx, true);
      s_rows.push_back(r);
    }
  }

  s_featPane = ui_box(panes);
  lv_obj_set_flex_grow(s_featPane, 1);
  if (land) lv_obj_set_height(s_featPane, lv_pct(100));
  else lv_obj_set_width(s_featPane, lv_pct(100));
  lv_obj_set_flex_flow(s_featPane, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(s_featPane, 6, 0);
  lv_obj_add_flag(s_featPane, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(s_featPane, LV_DIR_VER);
  asbuilt_soft_refresh();
  // keep the selected line in view after a rebuild
  for (lv_obj_t* r : s_rows)
    if (row_block(r) == s_selBlock && row_line(r) == s_selLine) lv_obj_scroll_to_view(r, LV_ANIM_OFF);
}

// ==================================================================== Link ==
static LinkKind s_linkSel = LinkKind::None;

static void link_sel_cb(lv_event_t* e) {
  s_linkSel = (LinkKind)(intptr_t)lv_event_get_user_data(e);
  ui_refresh();
}
static void link_connect_cb(lv_event_t*) { app_request(JobKind::Connect, s_linkSel); }
static void link_disconnect_cb(lv_event_t*) { app_request(JobKind::Disconnect); }
static void kbps_cb(lv_event_t* e) {
  static const uint16_t k[] = {500, 125, 250};
  g_app.set.canKbps = k[lv_dropdown_get_selected(lv_event_get_target(e))];
  plat_settings_changed();
}

// ==================================================================== DTCs ==
static int s_dtcPage = 0, s_dtcPages = 1;
static void dtc_prev_cb(lv_event_t*) { if (s_dtcPage > 0) { s_dtcPage--; ui_refresh(); } }
static void dtc_next_cb(lv_event_t*) { if (s_dtcPage + 1 < s_dtcPages) { s_dtcPage++; ui_refresh(); } }
static void dtc_open_cb(lv_event_t* e) {
  g_app.dtcSelMod = (int)(intptr_t)lv_event_get_user_data(e);
  s_dtcPage = 0;
  ui_refresh();
}
static void dtc_back_cb(lv_event_t*) { g_app.dtcSelMod = -1; s_dtcPage = 0; ui_refresh(); }

// Tap a code to see what it means, why it happens, and how to fix it.
static void dtc_code_cb(lv_event_t* e) {
  const Pal& p = pal();
  int idx = (int)(intptr_t)lv_event_get_user_data(e);
  if (g_app.dtcSelMod < 0 || g_app.dtcSelMod >= g_app.dtcModCount) return;
  const ModuleDtcs& md = g_app.dtc[g_app.dtcSelMod];
  if (idx < 0 || idx >= md.count) return;
  const DtcCode& c = md.codes[idx];
  char code[16];
  dtc_format(c, code, sizeof(code));
  char title[72];
  snprintf(title, sizeof(title), "%s  -  %s", code, md.tag);
  lv_obj_t* body = ui_modal_open(title, false);
  lv_obj_t* list = ui_col(body, 8);
  lv_obj_set_flex_grow(list, 1);
  lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  lv_obj_t* chips = ui_row(list, 8);
  if (dtc_mil_on(c.status)) ui_chip(chips, "MIL on", p.redSoft, p.red);
  if (dtc_confirmed(c.status)) ui_chip(chips, "Stored", p.redSoft, p.red);
  else if (dtc_pending(c.status)) ui_chip(chips, "Pending", p.goldSoft, p.gold);
  DtcDetail d = dtc_detail(c);
  ui_wrap_label(list, d.summary, F16, p.text);
  ui_label(list, "Common causes", F16, p.gold);
  ui_wrap_label(list, d.causes, F14, p.text2);
  ui_label(list, "How to diagnose / fix", F16, p.gold);
  ui_wrap_label(list, d.fixes, F14, p.text2);
  ui_wrap_label(list, "Guidance is general - always confirm with live data before replacing parts.", F12, p.text2);
  lv_obj_t* btns = ui_row(body);
  lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_button(btns, "Close", BTN_GOLD, modal_close_cb);
}

static void dtc_clear_go_cb(lv_event_t*) {
  ui_modal_close();
  app_request(JobKind::ClearDtcs);
}
static void dtc_clear_cb(lv_event_t*) {
  const Pal& p = pal();
  bool one = g_app.dtcSelMod >= 0 && g_app.dtcSelMod < g_app.dtcModCount;
  char title[64];
  if (one) snprintf(title, sizeof(title), "Clear codes on %s?", g_app.dtc[g_app.dtcSelMod].tag);
  else snprintf(title, sizeof(title), "Clear all trouble codes?");
  lv_obj_t* body = ui_modal_open(title, false);
  ui_wrap_label(body,
                one ? "This erases stored and pending codes from this module."
                    : "This erases stored and pending codes from every module that answers.",
                F16, p.text);
  ui_wrap_label(body,
                "Clearing codes does not fix the underlying fault - if the condition is still present, "
                "the code returns. Emissions readiness monitors reset and must re-run before an emissions test.",
                F14, p.text2);
  lv_obj_t* btns = ui_row(body);
  lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_button(btns, "Cancel", BTN_GHOST, modal_close_cb);
  ui_button(btns, LV_SYMBOL_TRASH "  Clear codes", BTN_RED, dtc_clear_go_cb);
}

// footer pager shared by both DTC views
static void dtc_pager(lv_obj_t* parent) {
  if (s_dtcPages <= 1) return;
  const Pal& p = pal();
  lv_obj_t* pager = ui_row(parent);
  lv_obj_set_flex_align(pager, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_top(pager, 6, 0);
  lv_obj_t* prev = ui_button(pager, LV_SYMBOL_LEFT "   PREV", BTN_GOLD, dtc_prev_cb);
  ui_set_enabled(prev, s_dtcPage > 0);
  char pg[24];
  snprintf(pg, sizeof(pg), "Page %d / %d", s_dtcPage + 1, s_dtcPages);
  ui_label(pager, pg, F20, p.gold);
  lv_obj_t* next = ui_button(pager, "NEXT   " LV_SYMBOL_RIGHT, BTN_GOLD, dtc_next_cb);
  ui_set_enabled(next, s_dtcPage + 1 < s_dtcPages);
}

static void dtc_page_summary(lv_obj_t* parent) {
  const Pal& p = pal();
  lv_obj_t* head = ui_row(parent);
  lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  char t[64];
  if (!g_app.dtcScanned) snprintf(t, sizeof(t), "Trouble Codes");
  else snprintf(t, sizeof(t), "%d code%s on %d module%s", g_app.dtcTotal, g_app.dtcTotal == 1 ? "" : "s",
                g_app.dtcModCount, g_app.dtcModCount == 1 ? "" : "s");
  ui_label(head, t, F20, p.text);
  ui_button(head, LV_SYMBOL_REFRESH "  Scan all", BTN_GOLD, req_cb, (void*)(intptr_t)JobKind::ScanDtcs);

  if (!g_app.dtcScanned) {
    empty_state(parent, "Scan for trouble codes",
                "Connect to the vehicle (Link tab), then Scan all. Every module that answers is checked for "
                "stored and pending codes. Use the Demo link to see it with sample codes.");
    return;
  }
  if (g_app.dtcTotal == 0) {
    empty_state(parent, "No codes - all clear",
                "No stored or pending trouble codes on any module that answered.");
    return;
  }

  // page the module list
  const int perPage = ui_landscape() ? 4 : 7;
  s_dtcPages = (g_app.dtcModCount + perPage - 1) / perPage;
  if (s_dtcPages < 1) s_dtcPages = 1;
  if (s_dtcPage >= s_dtcPages) s_dtcPage = s_dtcPages - 1;
  if (s_dtcPage < 0) s_dtcPage = 0;
  int start = s_dtcPage * perPage, end = start + perPage;
  if (end > g_app.dtcModCount) end = g_app.dtcModCount;

  for (int i = start; i < end; i++) {
    const ModuleDtcs& md = g_app.dtc[i];
    lv_obj_t* r = ui_box(parent);
    lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(r, p.surf, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    if (md.count) lv_obj_set_style_bg_color(r, p.goldSoft, LV_STATE_PRESSED);
    lv_obj_set_style_radius(r, 12, 0);
    lv_obj_set_style_border_width(r, 1, 0);
    lv_obj_set_style_border_color(r, md.count ? p.red : p.border, 0);
    lv_obj_set_style_pad_hor(r, 14, 0);
    lv_obj_set_style_pad_ver(r, 10, 0);
    lv_obj_set_style_pad_column(r, 12, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    if (md.count) {
      lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_add_event_cb(r, dtc_open_cb, LV_EVENT_CLICKED, (void*)(intptr_t)i);
    }
    lv_obj_t* tag = ui_label(r, md.tag, F20, md.count ? p.gold : p.text2);
    lv_obj_set_width(tag, 72);
    lv_obj_t* nm = ui_label(r, md.name, F16, p.text);
    lv_obj_set_flex_grow(nm, 1);
    lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
    char c[20];
    if (md.count) { snprintf(c, sizeof(c), "%d", md.count); ui_chip(r, c, p.redSoft, p.red); ui_label(r, LV_SYMBOL_RIGHT, F16, p.text2); }
    else ui_chip(r, "OK", p.goldSoft, p.text2);
  }

  lv_obj_t* foot = ui_row(parent);
  lv_obj_set_flex_align(foot, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_button(foot, LV_SYMBOL_TRASH "  Clear all codes", BTN_RED, dtc_clear_cb);
  dtc_pager(parent);
}

static void dtc_page_module(lv_obj_t* parent) {
  const Pal& p = pal();
  const ModuleDtcs& md = g_app.dtc[g_app.dtcSelMod];
  lv_obj_t* head = ui_row(parent);
  lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_t* left = ui_row(head, 10);
  lv_obj_set_flex_align(left, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_button(left, LV_SYMBOL_LEFT "  Back", BTN_GHOST, dtc_back_cb);
  char t[64];
  snprintf(t, sizeof(t), "%s - %d code%s", md.tag, md.count, md.count == 1 ? "" : "s");
  ui_label(left, t, F20, p.gold);
  ui_button(head, LV_SYMBOL_TRASH "  Clear", BTN_RED, dtc_clear_cb);

  const int perPage = ui_landscape() ? 3 : 5;
  s_dtcPages = (md.count + perPage - 1) / perPage;
  if (s_dtcPages < 1) s_dtcPages = 1;
  if (s_dtcPage >= s_dtcPages) s_dtcPage = s_dtcPages - 1;
  if (s_dtcPage < 0) s_dtcPage = 0;
  int start = s_dtcPage * perPage, end = start + perPage;
  if (end > md.count) end = md.count;

  for (int i = start; i < end; i++) {
    const DtcCode& c = md.codes[i];
    lv_obj_t* r = ui_box(parent);
    lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(r, p.surf, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(r, 12, 0);
    lv_obj_set_style_border_width(r, 1, 0);
    lv_obj_set_style_border_color(r, p.border, 0);
    lv_obj_set_style_pad_all(r, 12, 0);
    lv_obj_set_style_pad_row(r, 4, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_color(r, p.goldSoft, LV_STATE_PRESSED);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, dtc_code_cb, LV_EVENT_CLICKED, (void*)(intptr_t)i);

    lv_obj_t* top = ui_row(r, 10);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(top, LV_OBJ_FLAG_CLICKABLE);  // let taps fall through to the row
    char code[16];
    dtc_format(c, code, sizeof(code));
    lv_obj_t* cl = ui_label(top, code, F20, p.gold);
    lv_obj_set_width(cl, 110);
    if (dtc_mil_on(c.status)) ui_chip(top, "MIL", p.redSoft, p.red);
    if (dtc_confirmed(c.status)) ui_chip(top, "STORED", p.redSoft, p.red);
    else if (dtc_pending(c.status)) ui_chip(top, "PENDING", p.goldSoft, p.gold);
    lv_obj_t* sp = ui_box(top);
    lv_obj_set_flex_grow(sp, 1);
    lv_obj_set_height(sp, 1);
    lv_obj_clear_flag(sp, LV_OBJ_FLAG_CLICKABLE);
    ui_label(top, LV_SYMBOL_RIGHT, F16, p.text2);
    lv_obj_t* desc = ui_wrap_label(r, dtc_describe(c), F16, p.text);
    lv_obj_clear_flag(desc, LV_OBJ_FLAG_CLICKABLE);
  }
  dtc_pager(parent);
}

void page_dtc(lv_obj_t* parent) {
  lv_obj_clear_flag(parent, LV_OBJ_FLAG_SCROLLABLE);  // paged, never scrolls
  if (g_app.dtcSelMod >= 0 && g_app.dtcSelMod < g_app.dtcModCount && g_app.dtc[g_app.dtcSelMod].count > 0)
    dtc_page_module(parent);
  else {
    g_app.dtcSelMod = -1;
    dtc_page_summary(parent);
  }
}

// =================================================================== Tools ==
static uint32_t s_odoPendingKm = 0;
static void odo_read_cb(lv_event_t*) { app_request(JobKind::ReadOdo); }
static void odo_write_go_cb(lv_event_t*) { ui_modal_close(); app_write_odometer(s_odoPendingKm); }
static void odo_entry_done(const char* text, void*) {
  uint32_t km = (uint32_t)strtoul(text, nullptr, 10);
  if (km == 0 || km > 2000000U) { ui_toast("Enter 1 to 2,000,000 km", true); return; }
  s_odoPendingKm = km;
  const Pal& p = pal();
  lv_obj_t* body = ui_modal_open("Program odometer?", false);  // text modal already closed
  char line[96];
  snprintf(line, sizeof(line), "Set the cluster to %lu km  (%lu mi).", (unsigned long)km,
           (unsigned long)(km * 0.621371f + 0.5f));
  ui_wrap_label(body, line, F20, p.gold);
  ui_wrap_label(body,
                "Enter the vehicle's TRUE mileage - normally the value carried over from the original cluster in a swap. "
                "The cluster accepts increases only and cannot be lowered. Misrepresenting a vehicle's mileage is illegal; "
                "this is for mileage-matching on a cluster you own.",
                F14, p.text2);
  ui_wrap_label(body, "Ignition ON, engine OFF. The cluster resets after programming.", F14, p.text2);
  lv_obj_t* btns = ui_row(body);
  lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_button(btns, "Cancel", BTN_GHOST, modal_close_cb);
  ui_button(btns, LV_SYMBOL_UPLOAD "  Program", BTN_RED, odo_write_go_cb);
}
static void odo_entry_live(const char* text, lv_obj_t* status, void*) {
  uint32_t km = (uint32_t)strtoul(text, nullptr, 10);
  char s[48];
  if (km == 0) snprintf(s, sizeof(s), "Enter the true mileage in km");
  else snprintf(s, sizeof(s), "%lu km  =  %lu mi", (unsigned long)km, (unsigned long)(km * 0.621371f + 0.5f));
  lv_label_set_text(status, s);
}
static void odo_write_cb(lv_event_t*) {
  char init[12] = "";
  if (g_app.odoKm > 0) snprintf(init, sizeof(init), "%ld", g_app.odoKm);
  ui_text_modal("Program odometer (km)", init, 7, "0123456789", false, false, odo_entry_live, odo_entry_done, nullptr);
}

// Tool launcher: -1 = menu; 0 = Odometer, 1 = BMS reset, 2 = Cluster-swap wizard.
static void tool_open_cb(lv_event_t* e) { g_app.toolSel = (int)(intptr_t)lv_event_get_user_data(e); ui_refresh(); }
static void tool_back_cb(lv_event_t*) { g_app.toolSel = -1; g_app.resSel = -1; ui_refresh(); }

static lv_obj_t* tool_header(lv_obj_t* parent, const char* icon, const char* title) {
  const Pal& p = pal();
  lv_obj_t* head = ui_row(parent);
  lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_button(head, LV_SYMBOL_LEFT "  Tools", BTN_GHOST, tool_back_cb);
  char t[48];
  snprintf(t, sizeof(t), "%s  %s", icon, title);
  ui_label(head, t, F20, p.gold);
  return head;
}

// Scrollable body column for text-heavy tools.
static lv_obj_t* tool_body(lv_obj_t* parent) {
  lv_obj_t* col = ui_col(parent, 10);
  lv_obj_set_flex_grow(col, 1);
  lv_obj_add_flag(col, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(col, LV_DIR_VER);
  return col;
}

// ---- Tool: Odometer ----
static void tool_odometer(lv_obj_t* parent) {
  const Pal& p = pal();
  lv_obj_t* head = tool_header(parent, LV_SYMBOL_GPS, "Odometer");
  const bool viaPcm = g_app.odoDid == FAB_DID_TOTAL_DISTANCE;
  if (g_app.odoDid)
    ui_chip(head, g_app.odoDid == 0x404C ? "C2" : g_app.odoDid == 0x1E00 ? "CGEA" : "PCM/BCM", p.goldSoft, p.text2);
  lv_obj_t* body = tool_body(parent);
  if (g_app.odoKm >= 0) {
    char v[64];
    snprintf(v, sizeof(v), "%ld km   (%ld mi)", g_app.odoKm, (long)(g_app.odoKm * 0.621371f + 0.5f));
    ui_label(body, v, F28, p.text);
    if (viaPcm)
      ui_wrap_label(body, "Read from the PCM/BCM total-distance value - the cluster isn't on this bus. "
                          "Check it against the dash; programming needs the cluster itself.", F12, p.text2);
  } else {
    ui_wrap_label(body, "Read the cluster's stored mileage, or program it for a cluster swap.", F16, p.text2);
  }
  lv_obj_t* btns = ui_row(body);
  lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_button(btns, LV_SYMBOL_DOWNLOAD "  Read", BTN_GOLD, odo_read_cb);
  lv_obj_t* prog = ui_button(btns, LV_SYMBOL_UPLOAD "  Program...", BTN_OUTLINE, odo_write_cb);
  if (viaPcm) lv_obj_add_state(prog, LV_STATE_DISABLED);
  ui_wrap_label(body,
                "The cluster accepts increases only (anti-rollback). Use the vehicle's TRUE mileage. "
                "Misrepresenting mileage is illegal - for mileage-matching on a cluster you own.",
                F12, p.text2);
}

// ---- Tool: BMS (battery monitoring) reset ----
static void tool_bms(lv_obj_t* parent) {
  const Pal& p = pal();
  tool_header(parent, LV_SYMBOL_CHARGE, "Battery (BMS) Reset");
  lv_obj_t* body = tool_body(parent);
  ui_wrap_label(body,
                "After replacing or long-disconnecting the battery, the Body Control Module must be told a "
                "new battery is fitted so it resets the time-in-service counter and relearns state of charge. "
                "Skip it and the BCM keeps the old battery's parameters and may undercharge the new one.",
                F16, p.text);
  ui_label(body, "Manual procedure (works on many Fords built 2011+)", F16, p.gold);
  ui_wrap_label(body,
                "Within 10 seconds, with everything off:\n"
                "1.  Ignition ON, engine OFF.\n"
                "2.  Flash the high beams 5 times.\n"
                "3.  Press the brake pedal 3 times.\n"
                "The battery warning light blinks rapidly to confirm the reset.",
                F14, p.text2);
  ui_label(body, "One-tap module reset", F16, p.gold);
  ui_wrap_label(body,
                "Resetting the BMS over the bus is a Ford service routine whose exact command FORScan/IDS "
                "don't publish. Rather than send an unverified command to your BCM, I've left this for a "
                "confirmed capture: run a BMS reset in FORScan with logging on, send me the CAN trace, and "
                "I'll wire a verified one-tap reset for your model. The RoutineControl plumbing is already in.",
                F14, p.text2);
}

// ---- Tool: Cluster-swap wizard (Fusion Sport -> Mondeo/MKZ digital cluster) ----
// Verified module-720 as-built for a 2017 Fusion Sport 2.7TT AWD running the LP5T-10849-CA
// digital cluster. Template for other CGEA models - the values differ where the options
// (fuel tank, drive, country, features) differ. The on-device "Apply" button writes these.
static const char* const kClusterTargets720[] = {
  "720-01-01  CF27 7E68 F6FB", "720-01-02  0E1F 99F0",
  "720-02-01  79B4 3C55 1E0C", "720-02-02  2A80 FFD4",
  "720-03-01  E002 AA00 00B7", "720-03-02  888C 2868",
  "720-04-01  E280 03C0 0051", "720-04-02  4341 02B3",
  "720-05-01  C038 0100 0026", "720-05-02  7000 009E",
  "720-06-01  69B7 8000 A06E", "720-06-02  4C00 007B",
  "720-07-01  0001 0054 40C4", "720-07-02  B100 8364",
};
static const int kClusterTargets720N = (int)(sizeof(kClusterTargets720) / sizeof(kClusterTargets720[0]));

static void cluster_apply_go_cb(lv_event_t*) {
  ui_modal_close();
  app_apply_ab_preset(0x720, kClusterTargets720, kClusterTargets720N, "Fusion Sport cluster as-built");
}
static void cluster_apply_cb(lv_event_t*) {
  const Pal& p = pal();
  lv_obj_t* body = ui_modal_open("Apply cluster as-built now?", false);
  lv_obj_t* list = ui_col(body, 6);
  lv_obj_set_flex_grow(list, 1);
  lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  ui_wrap_label(list,
                "This reads module 720 now, overlays the verified Fusion Sport AWD values, saves the "
                "original to a backup file, then writes and reads back every changed block to confirm it - "
                "right here on the device, no FORScan.", F16, p.text);
  ui_wrap_label(list,
                "Apply this only on a 2017 Fusion Sport 2.7 AWD, or a car you've confirmed uses the same "
                "values. On any other model, use the list as a template and set your own values in the "
                "As-Built tab instead - wrong fuel/tank bits will double or dead the fuel gauge.", F14, p.red);
  ui_wrap_label(list, "Ignition ON, engine OFF, battery healthy. Don't power anything off until it finishes.", F14, p.text2);
  lv_obj_t* btns = ui_row(body);
  lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_button(btns, "Cancel", BTN_GHOST, modal_close_cb);
  ui_button(btns, LV_SYMBOL_UPLOAD "  Apply now", BTN_RED, cluster_apply_go_cb);
}

static int s_wizStep = 0;
static const int kWizSteps = 6;
static void wiz_prev_cb(lv_event_t*) { if (s_wizStep > 0) { s_wizStep--; ui_refresh(); } }
static void wiz_next_cb(lv_event_t*) { if (s_wizStep + 1 < kWizSteps) { s_wizStep++; ui_refresh(); } }

static void tool_cluster_wizard(lv_obj_t* parent) {
  const Pal& p = pal();
  lv_obj_t* head = tool_header(parent, LV_SYMBOL_LIST, "Cluster-Swap Wizard");
  char sp[16];
  snprintf(sp, sizeof(sp), "Step %d / %d", s_wizStep + 1, kWizSteps);
  ui_chip(head, sp, p.goldSoft, p.gold);
  lv_obj_t* body = tool_body(parent);

  switch (s_wizStep) {
    case 0:
      ui_label(body, "CGEA digital cluster retrofit", F20, p.text);
      ui_wrap_label(body,
                    "Guides fitting the Mondeo / Lincoln MKZ full-digital cluster (LP5T-10849-CA) to any CGEA 1.3 "
                    "vehicle - Fusion and Fusion Sport, MKZ, MKC, Edge, Explorer, Mondeo. It carries your true "
                    "mileage across and sets the IPC as-built so the theme works and the fuel gauge reads right "
                    "for YOUR car. For a cluster you own.",
                    F16, p.text2);
      ui_wrap_label(body, "The method is the same for every model; the exact as-built values differ by car "
                          "(fuel tank, drive, options) - step 5 shows how to get yours. Not for C2 clusters.",
                    F14, p.text2);
      ui_wrap_label(body, "You'll need: the donor digital cluster, this tablet connected to the car, and (for "
                          "the fuel-sender firmware fix on saddle-tank cars) FORScan on a PC.", F14, p.text2);
      break;
    case 1:
      ui_label(body, "1. Back up the original cluster", F20, p.text);
      ui_wrap_label(body,
                    "With the ORIGINAL cluster still fitted: open the As-Built tab, read module 720 (IPC), and "
                    "press Backup. This saves the factory configuration so you can always return to it.",
                    F16, p.text2);
      break;
    case 2: {
      ui_label(body, "2. Record the true mileage", F20, p.text);
      ui_wrap_label(body, "Read the original cluster's odometer now and write the number down - this is the "
                          "value you'll program into the new cluster.", F16, p.text2);
      if (g_app.odoKm >= 0) {
        char v[64];
        snprintf(v, sizeof(v), "%ld km   (%ld mi)", g_app.odoKm, (long)(g_app.odoKm * 0.621371f + 0.5f));
        ui_label(body, v, F28, p.gold);
      }
      ui_button(body, LV_SYMBOL_DOWNLOAD "  Read odometer", BTN_GOLD, odo_read_cb);
      break;
    }
    case 3:
      ui_label(body, "3. Fit the donor cluster", F20, p.text);
      ui_wrap_label(body,
                    "Ignition off. Swap in the LP5T-10849-CA digital cluster. Seat both connectors fully and "
                    "refit any screws/trim. Then turn the ignition on (engine off) and reconnect the tablet.",
                    F16, p.text2);
      ui_wrap_label(body, "The new cluster may show a wrong mileage, double fuel, or MKZ/Mondeo theming at this "
                          "point - the next steps fix that.", F14, p.text2);
      break;
    case 4:
      ui_label(body, "4. Program the mileage", F20, p.text);
      ui_wrap_label(body,
                    "Program the new cluster's odometer to the value you recorded in step 2. Remember it accepts "
                    "increases only - if the donor already reads higher, it cannot be lowered.",
                    F16, p.text2);
      ui_button(body, LV_SYMBOL_UPLOAD "  Program odometer...", BTN_GOLD, odo_write_cb);
      break;
    case 5: {
      ui_label(body, "5. As-Built + firmware", F20, p.text);
      ui_wrap_label(body,
                    "Set the new cluster's module-720 as-built for YOUR car. The reliable way: open the As-Built "
                    "tab, read 720, and compare it against your step-1 backup of the original cluster. Keep the "
                    "bits that are specific to your car and change only what the digital cluster needs:",
                    F16, p.text2);
      ui_wrap_label(body,
                    "- Fuel sender / tank type - must match your car. Single-tank (FWD) vs dual-sender saddle "
                    "tank (AWD) is what causes a doubled fuel reading if it's wrong.\n"
                    "- Country / units (e.g. 4341 = Canada, metric).\n"
                    "- Theme & speedometer scaling for the digital layout.\n"
                    "- Enable only the driver-assist / digital features your car actually has.",
                    F14, p.text2);
      ui_label(body, "Worked example - 2017 Fusion Sport AWD", F16, p.gold);
      ui_wrap_label(body, "For this specific car these 720 values are verified. Use them as a template; your "
                          "model's correct values will differ where the options above differ.", F12, p.text2);
      for (auto* s : kClusterTargets720) ui_label(body, s, F14, p.text);
      ui_button(body, LV_SYMBOL_UPLOAD "  Apply these to the cluster now", BTN_GOLD, cluster_apply_cb);
      ui_wrap_label(body,
                    "Writes the values above straight to module 720 on this device (reads it, backs up the "
                    "original, writes, verifies) - no FORScan. Fusion Sport AWD template only; see the dialog.",
                    F12, p.text2);
      ui_label(body, "Firmware (saddle-tank / AWD cars)", F16, p.gold);
      ui_wrap_label(body,
                    "If your car has a dual-sender saddle tank (most AWD), the donor's FWD strategy "
                    "(JS7T-14C026-AJA) sums both senders and doubles the fuel reading. Flash the AWD strategy "
                    "JS7T-14C026-BJA + calibration JS7T-14C088-BJB with FORScan on a PC to fix it. Single-tank "
                    "(FWD) cars generally don't have this issue.",
                    F14, p.text2);
      break;
    }
  }

  lv_obj_t* pager = ui_row(body);
  lv_obj_set_flex_align(pager, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_top(pager, 6, 0);
  lv_obj_t* prev = ui_button(pager, LV_SYMBOL_LEFT "  Back", BTN_OUTLINE, wiz_prev_cb);
  ui_set_enabled(prev, s_wizStep > 0);
  if (s_wizStep + 1 < kWizSteps) ui_button(pager, "Next  " LV_SYMBOL_RIGHT, BTN_GOLD, wiz_next_cb);
  else ui_button(pager, LV_SYMBOL_OK "  Done", BTN_GOLD, tool_back_cb);
}

// ---- Tool: Live gauges ----
// Value-label pointers, updated in place by the live poll (no full rebuilds).
static lv_obj_t* s_gRpm = nullptr;
static lv_obj_t* s_gSpeed = nullptr;
static lv_obj_t* s_gCoolant = nullptr;
static lv_obj_t* s_gIntake = nullptr;
static lv_obj_t* s_gBoost = nullptr;
static lv_obj_t* s_gThrottle = nullptr;
static lv_obj_t* s_gTiming = nullptr;
static lv_obj_t* s_gVolts = nullptr;
static lv_obj_t* s_gMax[8] = {nullptr};       // "min / max" sub-labels, same order as kG*
static lv_obj_t* s_perfLbl[6] = {nullptr};     // performance timer readouts
enum { kGRpm, kGSpeed, kGBoost, kGTiming, kGCoolant, kGIntake, kGThrottle, kGVolts };
static float s_min[8], s_max[8];
static bool s_mmInit = false;

// Called at the top of every ui_rebuild so stale (freed) label pointers are never touched.
void ui_live_reset() {
  s_gRpm = s_gSpeed = s_gCoolant = s_gIntake = s_gBoost = s_gThrottle = s_gTiming = s_gVolts = nullptr;
  for (auto& l : s_gMax) l = nullptr;
  for (auto& l : s_perfLbl) l = nullptr;
}

static void mm_reset() { for (int i = 0; i < 8; i++) { s_min[i] = 1e9f; s_max[i] = -1e9f; } s_mmInit = true; }
static void mm_note(int i, bool have, float v) {
  if (!s_mmInit) mm_reset();
  if (!have) return;
  if (v < s_min[i]) s_min[i] = v;
  if (v > s_max[i]) s_max[i] = v;
  if (s_gMax[i]) {
    char t[40];
    snprintf(t, sizeof(t), (i == kGBoost || i == kGTiming || i == kGVolts) ? "min %.1f  max %.1f" : "min %.0f  max %.0f", s_min[i], s_max[i]);
    lv_label_set_text(s_gMax[i], t);
  }
}
static void set_gauge_f(lv_obj_t* lab, bool have, float v) {
  if (!lab) return;
  char s[16];
  if (!have) snprintf(s, sizeof(s), "--"); else snprintf(s, sizeof(s), "%.1f", v);
  lv_label_set_text(lab, s);
}

static void set_gauge(lv_obj_t* lab, bool have, const char* fmt, int v) {
  if (!lab) return;
  if (!have) { lv_label_set_text(lab, "--"); return; }
  char s[16];
  snprintf(s, sizeof(s), fmt, v);
  lv_label_set_text(lab, s);
}
void ui_live_update() {
  // Performance timer readouts (Tools > Performance Timer)
  if (s_perfLbl[0]) {
    const PerfRun& r = g_app.perf;
    static const char* st[] = {"Off", "Come to a full stop...", "ARMED - launch when ready", "RUNNING", "Finished"};
    char t[64];
    lv_label_set_text(s_perfLbl[0], st[r.state < 5 ? r.state : 0]);
    snprintf(t, sizeof(t), "%d km/h  (%.0f mph)", r.speedKph, r.speedKph * 0.621371f); lv_label_set_text(s_perfLbl[1], t);
    if (r.t60) snprintf(t, sizeof(t), "%.2f s", r.t60); else snprintf(t, sizeof(t), "--"); lv_label_set_text(s_perfLbl[2], t);
    if (r.t100) snprintf(t, sizeof(t), "%.2f s", r.t100); else snprintf(t, sizeof(t), "--"); lv_label_set_text(s_perfLbl[3], t);
    if (r.qtrTime) snprintf(t, sizeof(t), "%.2f s @ %.0f km/h", r.qtrTime, r.qtrTrapKph);
    else snprintf(t, sizeof(t), "%.0f m of 402", r.distM);
    lv_label_set_text(s_perfLbl[4], t);
    snprintf(t, sizeof(t), "%.2f s", r.elapsed); lv_label_set_text(s_perfLbl[5], t);
  }
  const LiveData& d = g_app.live;
  const bool boostOk = d.mapKpa >= 0;
  const float boost = boostOk ? (d.mapKpa - (d.baroKpa > 0 ? d.baroKpa : 101.3f)) * 0.145038f : 0;
  set_gauge(s_gRpm, d.rpm >= 0, "%d", d.rpm);                      mm_note(kGRpm, d.rpm >= 0, d.rpm);
  set_gauge(s_gSpeed, d.speedKph >= 0, "%d", d.speedKph);          mm_note(kGSpeed, d.speedKph >= 0, d.speedKph);
  set_gauge_f(s_gBoost, boostOk, boost);                           mm_note(kGBoost, boostOk, boost);
  set_gauge_f(s_gTiming, d.timingDeg > -500, d.timingDeg);         mm_note(kGTiming, d.timingDeg > -500, d.timingDeg);
  set_gauge(s_gCoolant, d.coolantC > -500, "%d", d.coolantC);      mm_note(kGCoolant, d.coolantC > -500, d.coolantC);
  set_gauge(s_gIntake, d.intakeC > -500, "%d", d.intakeC);         mm_note(kGIntake, d.intakeC > -500, d.intakeC);
  set_gauge(s_gThrottle, d.throttlePct >= 0, "%d", d.throttlePct); mm_note(kGThrottle, d.throttlePct >= 0, d.throttlePct);
  set_gauge_f(s_gVolts, d.ecuVolts > 0, d.ecuVolts);               mm_note(kGVolts, d.ecuVolts > 0, d.ecuVolts);
  // CSV recording (buffered: one SD append per ~2 s)
  if (g_app.liveRec && d.valid) {
    static std::string buf;
    static int rows = 0;
    char line[160];
    snprintf(line, sizeof(line), "%lu,%d,%d,%.1f,%.1f,%d,%d,%d,%.2f\r\n", (unsigned long)fab_millis(), d.rpm, d.speedKph,
             boost, d.timingDeg, d.coolantC, d.intakeC, d.throttlePct, d.ecuVolts);
    buf += line;
    if (++rows >= 10) { plat_append_sd(g_app.liveRecPath, buf.data(), buf.size()); buf.clear(); rows = 0; }
  }
}

static lv_obj_t* gauge_tile(lv_obj_t* parent, const char* name, const char* unit, lv_obj_t** valOut, lv_obj_t** mmOut = nullptr) {
  const Pal& p = pal();
  lv_obj_t* t = ui_box(parent);
  lv_obj_set_size(t, lv_pct(24), LV_SIZE_CONTENT);
  lv_obj_set_style_bg_color(t, p.surf, 0);
  lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(t, 12, 0);
  lv_obj_set_style_border_width(t, 1, 0);
  lv_obj_set_style_border_color(t, p.border, 0);
  lv_obj_set_style_pad_all(t, 10, 0);
  lv_obj_set_style_pad_row(t, 2, 0);
  lv_obj_set_flex_flow(t, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(t, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_label(t, name, F12, p.text2);
  *valOut = ui_label(t, "--", F28, p.gold);
  ui_label(t, unit, F12, p.text2);
  if (mmOut) *mmOut = ui_label(t, "", F12, p.text2);
  return t;
}

static void tool_gauges(lv_obj_t* parent) {
  const Pal& p = pal();
  tool_header(parent, LV_SYMBOL_EYE_OPEN, "Live Gauges");
  if (g_app.linkStatus != LinkStatus::Connected) {
    empty_state(parent, "Not connected",
                "Connect to the vehicle on the Link tab (or use the Demo link) to see live data.");
    return;
  }
  lv_obj_t* grid = ui_row(parent, 10);
  lv_obj_set_width(grid, lv_pct(100));
  lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START);
  gauge_tile(grid, "ENGINE", "rpm", &s_gRpm, &s_gMax[kGRpm]);
  gauge_tile(grid, "SPEED", "km/h", &s_gSpeed, &s_gMax[kGSpeed]);
  gauge_tile(grid, "BOOST", "psi", &s_gBoost, &s_gMax[kGBoost]);
  gauge_tile(grid, "TIMING", "deg", &s_gTiming, &s_gMax[kGTiming]);
  gauge_tile(grid, "COOLANT", "\xC2\xB0""C", &s_gCoolant, &s_gMax[kGCoolant]);
  gauge_tile(grid, "INTAKE AIR", "\xC2\xB0""C", &s_gIntake, &s_gMax[kGIntake]);
  gauge_tile(grid, "THROTTLE", "%", &s_gThrottle, &s_gMax[kGThrottle]);
  gauge_tile(grid, "BATTERY", "V", &s_gVolts, &s_gMax[kGVolts]);
  lv_obj_t* ctl = ui_row(parent, 10);
  ui_button(ctl, g_app.liveRec ? LV_SYMBOL_STOP "  Stop recording" : LV_SYMBOL_SD_CARD "  Record to SD",
            g_app.liveRec ? BTN_GOLD : BTN_OUTLINE, [](lv_event_t*) { app_live_record(!g_app.liveRec); ui_refresh(); });
  ui_button(ctl, LV_SYMBOL_REFRESH "  Reset min/max", BTN_GHOST, [](lv_event_t*) { mm_reset(); ui_live_update(); });
  if (g_app.liveRec) ui_label(ctl, g_app.liveRecPath, F12, p.text2);
  ui_live_update();  // paint whatever we have immediately
  app_start_live();  // begin / continue polling (no-op if already running)
}

// ---- Tool: PATS / key programming ----
static void pats_read_cb(lv_event_t*) { app_pats_read(); }

static void tool_pats(lv_obj_t* parent) {
  const Pal& p = pal();
  tool_header(parent, LV_SYMBOL_SETTINGS, "PATS / Keys");
  lv_obj_t* body = tool_body(parent);
  ui_wrap_label(body,
                "PATS is Ford's passive anti-theft (immobilizer). This reads how keys and PATS are set up on "
                "your car and walks the key-add methods. Legal on vehicles you own - the same job FORScan and "
                "your Autel KM100 do.", F16, p.text);

  ui_label(body, "Immobilizer configuration", F16, p.gold);
  if (g_app.pats.read) {
    ui_label(body, g_app.pats.securityAccessAllowed ? LV_SYMBOL_OK "  Timed security access: Allowed"
                                                     : LV_SYMBOL_CLOSE "  Timed security access: Not allowed",
             F14, p.text2);
    ui_label(body, g_app.pats.keyReadFeature ? LV_SYMBOL_OK "  Key read feature: On"
                                             : LV_SYMBOL_CLOSE "  Key read feature: Off", F14, p.text2);
    if (g_app.pats.immobilizerType >= 0) {
      char s[48];
      snprintf(s, sizeof(s), LV_SYMBOL_LIST "  Transceiver type cfg: %d", g_app.pats.immobilizerType);
      ui_label(body, s, F14, p.text2);
    }
  } else {
    ui_wrap_label(body, "Read the body control module to see how PATS is configured on this car.", F14, p.text2);
  }
  ui_button(body, LV_SYMBOL_DOWNLOAD "  Read PATS config", BTN_GOLD, pats_read_cb);

  ui_label(body, "Add a key - manual method (needs 2 working keys)", F16, p.gold);
  ui_wrap_label(body,
                "Ford's published owner procedure - no tool, no codes:\n"
                "1.  Insert the 1st already-programmed key, turn to ON (engine off), then OFF. Remove it.\n"
                "2.  Within ~5 s insert the 2nd already-programmed key, ON, then OFF. Remove it.\n"
                "3.  Within ~10 s insert the NEW key and turn ON. The theft light glows a few seconds then "
                "goes out - the key is programmed.\n"
                "Repeat for each extra key (most Fords hold up to 8).", F14, p.text2);

  ui_label(body, "Erase all / add with one or no keys", F16, p.gold);
  ui_wrap_label(body,
                "That path needs PATS security access: the module gives a seed (outcode) and you enter the "
                "matching incode. Your KM100 / FORScan already compute that incode, so the device just relays "
                "it - it doesn't need Ford's algorithm, and I won't reproduce that algorithm in open firmware "
                "(that's the part that would turn any dongle into a theft tool).", F14, p.text2);
  ui_wrap_label(body,
                "The seed level and erase/program routine differ per platform, and I won't send a guessed "
                "routine to your immobilizer. Run a key-add in FORScan or the KM100 with CAN logging on your "
                "Fusion / F-150 / Focus, send me the trace, and I'll wire the exact verified sequence here - "
                "the UDS plumbing (session, 0x27 security access, 0x31 routines) is already in place.",
                F12, p.text2);
}

// ---- Tool: SYNC 1/2 -> SYNC 3 retrofit wizard ----
static int s_syncStep = 0;
static const int kSyncSteps = 5;
static void sync_prev_cb(lv_event_t*) { if (s_syncStep > 0) { s_syncStep--; ui_refresh(); } }
static void sync_next_cb(lv_event_t*) { if (s_syncStep + 1 < kSyncSteps) { s_syncStep++; ui_refresh(); } }
// Jump to the As-Built tab preset to the APIM so the user can load/edit/write 7D0 there.
static void sync_open_asbuilt_cb(lv_event_t*) {
  for (int i = 0; i < g_app.moduleCount; i++)
    if (g_app.modules[i].addr == 0x7D0) { app_select_module(i); break; }
  g_app.page = Page::AsBuilt;
  ui_refresh();
}

// SYNC 3 navigation lives in as-built 7D0-01-02, the 2nd nibble (block 1, line 2, startBit 4,
// 4 bits). 0 = nav off, 2 = Telenav Common HMI (SYNC 3.0), 4 = NNG External HMI (SYNC 3.4).
static void sync_nav_go_cb(lv_event_t* e) {
  ui_modal_close();
  app_apply_ab_bits(0x7D0, 1, 2, 4, 4, (uint32_t)(intptr_t)lv_event_get_user_data(e), "Navigation");
}
static void sync_nav_cb(lv_event_t* e) {
  int v = (int)(intptr_t)lv_event_get_user_data(e);
  const Pal& p = pal();
  lv_obj_t* body = ui_modal_open(v == 0 ? "Turn navigation OFF?" : "Enable navigation?", false);
  lv_obj_t* list = ui_col(body, 6);
  lv_obj_set_flex_grow(list, 1);
  lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  ui_wrap_label(list,
                "Reads APIM 7D0 now and changes only the navigation setting (one nibble of 7D0-01-02) - "
                "everything else is left exactly as it is. The original is backed up first, then written "
                "and read back to verify. No FORScan.", F16, p.text);
  if (v != 0) ui_wrap_label(list,
                "Nav only works on a nav-capable APIM. Use Telenav for SYNC 3.0 APIMs and NNG for SYNC 3.4 - "
                "wrong provider just means the nav app won't load, switch and re-apply.", F14, p.text2);
  lv_obj_t* btns = ui_row(body);
  lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_button(btns, "Cancel", BTN_GHOST, modal_close_cb);
  ui_button(btns, LV_SYMBOL_UPLOAD "  Apply", BTN_RED, sync_nav_go_cb, (void*)(intptr_t)v);
}

static void tool_sync3(lv_obj_t* parent) {
  const Pal& p = pal();
  lv_obj_t* head = tool_header(parent, LV_SYMBOL_AUDIO, "SYNC 3 Retrofit");
  char sp[16];
  snprintf(sp, sizeof(sp), "Step %d / %d", s_syncStep + 1, kSyncSteps);
  ui_chip(head, sp, p.goldSoft, p.gold);
  lv_obj_t* body = tool_body(parent);

  switch (s_syncStep) {
    case 0:
      ui_label(body, "SYNC 1 / 2 -> SYNC 3 retrofit", F20, p.text);
      ui_wrap_label(body,
                    "Guides swapping an older SYNC (or MyFord Touch) head unit to SYNC 3 on CGEA cars. You "
                    "supply the SYNC 3 APIM (7D0), screen and the right harness/USB hub for your car; this "
                    "tablet does the as-built so the APIM boots as YOUR vehicle - no FORScan.", F16, p.text2);
      ui_wrap_label(body,
                    "You need: a SYNC 3 APIM with a part/version that suits your car, the matching touchscreen, "
                    "the correct APIM connector/harness and USB hub, and this tablet on the car. Keep your old "
                    "APIM until it all works.", F14, p.text2);
      break;
    case 1:
      ui_label(body, "1. Back up the current APIM", F20, p.text);
      ui_wrap_label(body,
                    "With the ORIGINAL head unit still fitted: open the As-Built tab, read module 7D0 (APIM) "
                    "and press Backup. That stores the factory config so you can always go back.", F16, p.text2);
      ui_button(body, LV_SYMBOL_LIST "  Open As-Built (7D0)", BTN_OUTLINE, sync_open_asbuilt_cb);
      break;
    case 2:
      ui_label(body, "2. Fit the SYNC 3 hardware", F20, p.text);
      ui_wrap_label(body,
                    "Ignition off. Fit the SYNC 3 APIM, touchscreen and USB hub with the correct harness for "
                    "your car. Seat every connector. Then ignition ON (engine off) and reconnect the tablet.",
                    F16, p.text2);
      ui_wrap_label(body,
                    "At first boot SYNC 3 may show a wrong variant, no nav, missing steering-wheel audio, or "
                    "set U-codes until the as-built and gateway config match your car - the next step fixes it.",
                    F14, p.text2);
      break;
    case 3:
      ui_label(body, "3. Apply the APIM as-built (on-device)", F20, p.text);
      ui_wrap_label(body,
                    "Set module 7D0 for YOUR car and write it here - no FORScan. Pick a source:", F16, p.text2);
      ui_wrap_label(body,
                    "- From a file: generate your SYNC 3 APIM config (e.g. CyanLabs), copy it to the SD card, "
                    "then in the As-Built tab use Restore to load it and Write to apply.\n"
                    "- By hand: in the As-Built tab read 7D0 and edit the lines (variant, nav on/off, "
                    "steering-wheel controls, bezel type, cameras) to match your car, then Write.",
                    F14, p.text2);
      ui_button(body, LV_SYMBOL_LIST "  Open As-Built (7D0)", BTN_GOLD, sync_open_asbuilt_cb);
      ui_label(body, "Navigation - one-tap (surgical)", F16, p.gold);
      ui_wrap_label(body,
                    "Flips only the nav setting in 7D0-01-02 and writes it back (backed up + verified). "
                    "Pick the provider that matches the APIM's SYNC version:", F14, p.text2);
      {
        lv_obj_t* navrow = ui_row(body);
        lv_obj_set_flex_align(navrow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        ui_button(navrow, "Telenav (3.0)", BTN_GOLD, sync_nav_cb, (void*)(intptr_t)2);
        ui_button(navrow, "NNG (3.4)", BTN_GOLD, sync_nav_cb, (void*)(intptr_t)4);
        ui_button(navrow, "Off", BTN_OUTLINE, sync_nav_cb, (void*)(intptr_t)0);
      }
      ui_wrap_label(body,
                    "Known APIMs: JM5T-14G370-HKC = MY18, nav-capable, SYNC 3.0 -> Telenav. "
                    "LN1T-14G371-NCB = MY20, SYNC 3.4 -> NNG. Enabling nav on a non-nav APIM just errors.",
                    F12, p.text2);
      break;
    case 4:
      ui_label(body, "4. Finish & master reset", F20, p.text);
      ui_wrap_label(body,
                    "After the as-built takes: do a SYNC 3 Master Reset (Settings > General), set clock, units "
                    "and language, and confirm steering-wheel audio, reverse camera and USB all work. If a "
                    "gateway/VIN mismatch throws U-codes, set the VIN/config as-built on the gateway too, then "
                    "clear codes from the DTCs tab.", F16, p.text2);
      break;
  }

  lv_obj_t* pager = ui_row(body);
  lv_obj_set_flex_align(pager, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_top(pager, 6, 0);
  lv_obj_t* prev = ui_button(pager, LV_SYMBOL_LEFT "  Back", BTN_OUTLINE, sync_prev_cb);
  ui_set_enabled(prev, s_syncStep > 0);
  if (s_syncStep + 1 < kSyncSteps) ui_button(pager, "Next  " LV_SYMBOL_RIGHT, BTN_GOLD, sync_next_cb);
  else ui_button(pager, LV_SYMBOL_OK "  Done", BTN_GOLD, tool_back_cb);
}

// ---- Tool: Resources (retrofit how-tos, cross-linked to modules) ----
// On-device quick reference. The full detail lives in docs/ford_retrofit_compendium.md.
// `mods` lists related module addresses (0-terminated) so a module's As-Built page can link
// straight to the guides that touch it.
struct RetrofitGuide {
  const char* title;
  const char* summary;
  const char* body;
  uint16_t mods[6];
};
static const RetrofitGuide kGuides[] = {
  { "SYNC 1/2 -> SYNC 3", "Swap an older head unit to SYNC 3 (APIM 7D0).",
    "Hardware: SYNC 3 APIM + screen, USB hub + conversion harness, GPS antenna (nav), bezel.\n"
    "NAV vs non-NAV is HARDWARE - as-built can't add nav to a non-nav APIM.\n\n"
    "Pull a donor as-built from a same-year SYNC-3 car (motorcraftservice.com/AsBuilt), diff, apply.\n\n"
    "Key 7D0 lines:\n"
    "- 7D0-01-02 nibble 2 = Navigation: 0 off, 2 Telenav (3.0), 4 NNG (3.4).\n"
    "- 7D0-07-xx = GPS/antenna; wrong = GPS wandering (the classic gotcha).\n"
    "- 7D0-01-01 = audio + reverse camera / parking-sensor display.\n"
    "- 7D0-02-01 / 7D0-03-01 = SYNC theme / brand UI.\n"
    "Use the SYNC 3 Retrofit wizard for the guided version.",
    { 0x7D0, 0x727, 0x716, 0 } },
  { "Reverse camera", "Enable the backup camera on SYNC 3.",
    "- 7D0-01-01 enables Reverse View Camera + parking-sensor display.\n"
    "  Example (MY16 SYNC3): 2330 6105 C052.\n"
    "- Camera won't auto-switch on reverse? 7D0-01-02 nibble often 8 -> 9, and confirm the\n"
    "  IPC/BCM is broadcasting reverse gear.\n"
    "- Park assist on C1-via-CGEA cars: BCMii 726-01-06  1 -> 9.\n"
    "Always load a donor APIM as-built first; these are deltas on top of it.",
    { 0x7D0, 0x726, 0x706, 0 } },
  { "360 / split-view camera", "Add surround-view (needs image processors).",
    "Requires the IPMA (706) and IPMB (7B1) image processors fitted - as-built alone won't add it.\n\n"
    "IPMA lines seen on platforms with 360: 706-01-01, 706-01-02, 706-02-02, 706-16-01.\n"
    "Front-camera-on-sensor fix: 706-16-01, if value 0-7 add 8 hex (3 -> B).\n"
    "Match a donor that has the exact camera package for your model/year.",
    { 0x706, 0x7B1, 0x7D0, 0 } },
  { "TCU / FordPass", "Add SYNC Connect modem + FordPass (TCU 754).",
    "Modem base 14G087 = 14G229 (interchangeable). US and CA TCUs differ in Block 5 - not\n"
    "cross-compatible. 3G->4G needs a 4G TCU + antenna kit.\n\n"
    "As-built change-set:\n"
    "- APIM TCU present: 7D0-02-02 xxxx *xxx xxxx,  8 -> 9.\n"
    "- APIM hotspot capable: 7D0-02-03 *xxx,  0 -> 4.\n"
    "- BCM remote start (if equipped): 726-22-02 xxx1  (older 726-19-01 0148=on/0047=off).\n"
    "- IPC remote-start menu: 720-02-02 xxxx Axxx.\n"
    "- GWM (716): update firmware + match the donor TCU's vehicle as-built, or auth fails\n"
    "  (U0198 / no modem ESN / U2100).\n"
    "Activation: remove the car from FordPass + clear app cache the day before, then re-auth.",
    { 0x754, 0x7D0, 0x726, 0x720, 0x716, 0 } },
  { "Analog -> digital cluster", "Retrofit a digital IPC (720).",
    "Some IPC blocks can't be written live (720-07-01 is REJECTED). Best path: order the cluster\n"
    "pre-programmed to your VIN + mileage, or load a donor VIN's as-built.\n\n"
    "Odometer is INCREASE-ONLY (anti-rollback). Use the Odometer tool; match true mileage.\n\n"
    "- 720-02-02 xxxx **zz: 00 off, AA on, FD +climate, FE +climate+heated wheel.\n"
    "- 720-01-03 (11-15MY): climate-seat/HSW variant (e.g. FC27).\n"
    "CGEA Fusion/MKZ: use the Cluster-Swap wizard (verified Fusion Sport AWD set built in).",
    { 0x720, 0x724, 0 } },
  { "Remote start", "Enable factory remote start + cluster menu.",
    "Car must be equipped and programmed for factory remote start.\n"
    "- BCM: 726-22-02 xxx1 xxxx xxxx  (enable).  Older: 726-19-01 0148=on / 0047=off.\n"
    "- IPC remote-start menu: 720-02-02 xxxx Axxx.\n"
    "Pairs with the TCU/FordPass retrofit for app-based remote start.",
    { 0x726, 0x720, 0 } },
  { "Ambient lighting / units", "Interior lighting menu + measurement units.",
    "Lives in APIM 7D0-01-02 nibble 4 (ECALL region + miles/feet vs miles/yards + ambient-light\n"
    "availability + door-keypad menu). The ambient-light setting only shows the control screen in\n"
    "SYNC; the LEDs must be physically fitted.",
    { 0x7D0, 0x726, 0 } },
  { "PATS / keys", "Immobilizer config + key programming.",
    "Readable config (BCM 726): 726-39-01 timed security access, 726-47-01 key read, 726-41-01\n"
    "transceiver type. See the PATS / Keys tool.\n\n"
    "- Add a key with 2 working keys: manual owner's-manual ignition sequence, no tool.\n"
    "- Erase-all / add with <2 keys: needs PATS security access (seed -> incode from your\n"
    "  licensed source; the device relays it).",
    { 0x726, 0x7E0, 0 } },
  { "Adaptive cruise (ACC)", "Add radar cruise - hardware + as-built + calibration.",
    "Needs the radar sensor fitted. The Cruise Control Module (CCM 764) must be configured AND\n"
    "the radar aligned/calibrated (FORScan 'Calibrate Cruise Control Sensor', on a level surface,\n"
    "or a dealer). As-built alone is not enough.\n\n"
    "- Load a donor VIN's CCM as-built. Several 764-02-xx lines must duplicate the ABS (760) VIN\n"
    "  hex, e.g. 764-01-01 ~ 0918 0101 0292, 764-01-02 ~ 016F (values vary by model - use a donor).\n"
    "- Set cruise type to ADAPTIVE in the IPC (720) and BCM (726).\n"
    "- IPMA (706-01-01) also changes for ACC / lane-keep.\n"
    "- Important: start FORScan with a NEW profile so it detects the just-added CCM.\n"
    "- U0401 / U2100 persist until the PCM/CCM as-built matches a factory-ACC donor.",
    { 0x764, 0x760, 0x720, 0x726, 0x706, 0x7E0 } },
  { "Blind spot (BLIS / CTA)", "Add blind-spot + cross-traffic alert.",
    "Needs BLIS mirrors (or the lens + wiring) and the two Side Object Detection modules\n"
    "(SODL / SODR, the radar units in the rear corners).\n\n"
    "Program to match a BLIS-equipped donor across: IPC (720), DDM (740), PDM (741), SODL, SODR.\n"
    "- DDM/PDM 740/741-04-01 drive the mirror BLIS LEDs (e.g. F400).\n"
    "- A new SOD module needs PMI + as-built match, then a module reset.\n"
    "- Some Super Duty / newer need an FDRS 'Enable BLIS' routine in addition to as-built.",
    { 0x726, 0x720, 0x740, 0x741 } },
};
static const int kGuideCount = (int)(sizeof(kGuides) / sizeof(kGuides[0]));

static int res_guides_for(uint16_t addr, int* out, int maxN) {
  int n = 0;
  for (int i = 0; i < kGuideCount && n < maxN; i++)
    for (int j = 0; j < 6 && kGuides[i].mods[j]; j++)
      if (kGuides[i].mods[j] == addr) { out[n++] = i; break; }
  return n;
}
// Jump from anywhere (e.g. a module's As-Built page) straight to a guide.
static void open_resource(int i) { g_app.page = Page::Tools; g_app.toolSel = 6; g_app.resSel = i; ui_refresh(); }

static void res_open_cb(lv_event_t* e) { g_app.resSel = (int)(intptr_t)lv_event_get_user_data(e); ui_refresh(); }
static void res_back_cb(lv_event_t*) { g_app.resSel = -1; ui_refresh(); }
static void res_link_cb(lv_event_t* e) { open_resource((int)(intptr_t)lv_event_get_user_data(e)); }

static void related_guides_row(lv_obj_t* parent, uint16_t addr) {
  int idx[8];
  int n = res_guides_for(addr, idx, 8);
  if (n == 0) return;
  lv_obj_t* row = ui_row(parent, 6);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_label(row, LV_SYMBOL_FILE "  Guides:", F12, pal().text2);
  for (int k = 0; k < n; k++)
    ui_button(row, kGuides[idx[k]].title, BTN_OUTLINE, res_link_cb, (void*)(intptr_t)idx[k]);
}

static void tool_resources(lv_obj_t* parent) {
  const Pal& p = pal();
  if (g_app.resSel >= 0 && g_app.resSel < kGuideCount) {
    const RetrofitGuide& g = kGuides[g_app.resSel];
    lv_obj_t* head = ui_row(parent);
    lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    ui_button(head, LV_SYMBOL_LEFT "  Guides", BTN_GHOST, res_back_cb);
    ui_label(head, g.title, F20, p.gold);
    lv_obj_t* body = tool_body(parent);
    ui_wrap_label(body, g.summary, F16, p.text);
    ui_wrap_label(body, g.body, F14, p.text2);
    // Related modules - open As-Built on that module.
    lv_obj_t* mrow = ui_row(body);
    lv_obj_set_flex_align(mrow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    ui_label(mrow, "Modules:", F12, p.text2);
    for (int j = 0; j < 6 && g.mods[j]; j++) {
      char t[8];
      snprintf(t, sizeof(t), "%03X", g.mods[j]);
      ui_chip(mrow, t, p.goldSoft, p.gold);
    }
    return;
  }
  tool_header(parent, LV_SYMBOL_FILE, "Resources");
  lv_obj_t* body = tool_body(parent);
  ui_wrap_label(body, "Retrofit how-tos and the as-built changes each one needs. A quick on-device "
                      "reference - the full compendium is in the project docs.", F14, p.text2);
  for (int i = 0; i < kGuideCount; i++) {
    lv_obj_t* r = ui_card(body);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_bg_color(r, p.goldSoft, LV_STATE_PRESSED);
    lv_obj_add_event_cb(r, res_open_cb, LV_EVENT_CLICKED, (void*)(intptr_t)i);
    ui_label(r, kGuides[i].title, F16, p.text);
    lv_obj_t* d = ui_wrap_label(r, kGuides[i].summary, F12, p.text2);
    lv_obj_set_width(d, lv_pct(100));
  }
}

// Launcher card
// ============================================================ Diagnostics ==
static void diag_mark_cb(lv_event_t*) { fab_log_mark("user mark from Diagnostics"); ui_toast("Marked in log"); ui_refresh(); }
static void diag_probe_cb(lv_event_t*) { app_network_probe(); }
static void diag_clear_cb(lv_event_t*) { fab_log_clear(); ui_toast("Log cleared"); ui_refresh(); }
static void diag_save_cb(lv_event_t*) {
  char path[64] = "";
  if (plat_save_log_sd(path, sizeof(path))) { char m[96]; snprintf(m, sizeof(m), "Saved log to %s", path); ui_toast(m); }
  else ui_toast("Save failed - no SD card?", true);
}
static void diag_append_line(const char* line, void* ud) {
  std::string* s = (std::string*)ud;
  *s += line; *s += '\n';
}

static void tool_diagnostics(lv_obj_t* parent) {
  const Pal& p = pal();
  tool_header(parent, LV_SYMBOL_LIST, "Diagnostics Log");
  lv_obj_t* c = ui_card(parent);
  char head[96];
  snprintf(head, sizeof(head), "Diagnostic Log  (%u lines, %u total)",
           (unsigned)fab_log_held(), (unsigned)fab_log_total());
  ui_label(c, head, F16, p.gold);

  const char* ip = plat_ota_ip();
  char url[80];
  if (ip && ip[0]) snprintf(url, sizeof(url), "Pull full log from a browser:  http://%s/log", ip);
  else snprintf(url, sizeof(url), "Connect WiFi (Settings) to pull the log at  http://<tablet-ip>/log");
  ui_wrap_label(c, url, F12, p.text2);

  lv_obj_t* btns = ui_row(c, 10);
  ui_button(btns, LV_SYMBOL_PLUS "  Mark event", BTN_GOLD, diag_mark_cb);
  ui_button(btns, LV_SYMBOL_SD_CARD "  Save to SD", BTN_OUTLINE, diag_save_cb);
  ui_button(btns, LV_SYMBOL_TRASH "  Clear", BTN_GHOST, diag_clear_cb);

  // One-tap automated probe: runs the whole diagnostic battery and saves raw results
  // to SD, so it can be run in the car and read back later. Needs a live link.
  lv_obj_t* pc = ui_card(parent);
  ui_label(pc, "Network Probe", F16, p.gold);
  ui_wrap_label(pc, "Runs reachability + functional-wake + gateway + VIN/odometer probes and "
                    "saves the raw results to SD. Connect to the car (ignition in RUN) and tap - "
                    "then bring the unit inside and the capture is on the card.", F12, p.text2);
  bool linked = g_app.linkStatus == LinkStatus::Connected;
  lv_obj_t* pb = ui_button(pc, LV_SYMBOL_GPS "  Run Network Probe \xE2\x86\x92 SD", BTN_GOLD, diag_probe_cb);
  if (!linked) lv_obj_add_state(pb, LV_STATE_DISABLED);

  // Recent lines, newest first, in a scrollable mono-ish view.
  lv_obj_t* box = ui_card(parent);
  lv_obj_set_flex_grow(box, 1);
  lv_obj_set_width(box, lv_pct(100));
  lv_obj_add_flag(box, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(box, LV_DIR_VER);
  std::string txt;
  int shown = fab_log_each_recent(80, diag_append_line, &txt);
  if (shown == 0) txt = "(log is empty - walk the menus and errors will be captured here)";
  lv_obj_t* lbl = lv_label_create(box);
  lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(lbl, lv_pct(100));
  lv_obj_set_style_text_font(lbl, F12, 0);
  lv_obj_set_style_text_color(lbl, p.text, 0);
  lv_label_set_text(lbl, txt.c_str());
}

static void tool_card(lv_obj_t* parent, int idx, const char* icon, const char* title, const char* desc,
                      bool enabled) {
  const Pal& p = pal();
  lv_obj_t* r = ui_box(parent);
  lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_style_bg_color(r, p.surf, 0);
  lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
  if (enabled) lv_obj_set_style_bg_color(r, p.goldSoft, LV_STATE_PRESSED);
  lv_obj_set_style_radius(r, 12, 0);
  lv_obj_set_style_border_width(r, 1, 0);
  lv_obj_set_style_border_color(r, p.border, 0);
  lv_obj_set_style_pad_hor(r, 14, 0);
  lv_obj_set_style_pad_ver(r, 12, 0);
  lv_obj_set_style_pad_column(r, 12, 0);
  lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  if (enabled) {
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, tool_open_cb, LV_EVENT_CLICKED, (void*)(intptr_t)idx);
  }
  ui_label(r, icon, F24, enabled ? p.gold : p.text2);
  lv_obj_t* mid = ui_box(r);
  lv_obj_set_height(mid, LV_SIZE_CONTENT);
  lv_obj_set_flex_grow(mid, 1);
  lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(mid, 2, 0);
  lv_obj_clear_flag(mid, LV_OBJ_FLAG_CLICKABLE);
  ui_label(mid, title, F20, enabled ? p.text : p.text2);
  lv_obj_t* d = ui_wrap_label(mid, desc, F12, p.text2);
  lv_obj_set_width(d, lv_pct(100));
  if (enabled) ui_label(r, LV_SYMBOL_RIGHT, F16, p.text2);
  else ui_chip(r, "soon", p.goldSoft, p.text2);
}

// ================================================================ Reports tools (1040) ==
// Full-screen read-only text viewer for a report / log file on SD.
static void viewer_close_cb(lv_event_t*) { ui_modal_close(); }
static void open_text_viewer(const char* title, const char* sdPath) {
  const Pal& p = pal();
  char full[96];
  snprintf(full, sizeof(full), "/sd%s", sdPath);
  char* text = plat_read_file(full);
  lv_obj_t* body = ui_modal_open(title, true);
  lv_obj_t* scroll = ui_col(body, 0);
  lv_obj_set_flex_grow(scroll, 1);
  lv_obj_add_flag(scroll, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(scroll, LV_DIR_VER);
  if (text && strlen(text) > 60000) text[60000] = 0;   // keep the label sane
  ui_wrap_label(scroll, text ? text : "(could not read the file)", F14, p.text);
  if (text) free(text);
  lv_obj_t* btns = ui_row(body, 10);
  lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_button(btns, LV_SYMBOL_CLOSE "  Close", BTN_GOLD, viewer_close_cb);
}

// QR code that opens a report on a phone (tablet's web server), when on WiFi.
static void report_qr(lv_obj_t* parent, const char* path) {
#if LV_USE_QRCODE
  const char* ip = plat_ota_ip();
  if (!ip || !ip[0] || !path || !path[0]) return;
  char url[128];
  snprintf(url, sizeof(url), "http://%s/report?f=%s", ip, path);
  lv_obj_t* row = ui_row(parent, 14);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_t* qr = lv_qrcode_create(row, 130, lv_color_black(), lv_color_white());
  lv_qrcode_update(qr, url, strlen(url));
  lv_obj_set_style_border_color(qr, lv_color_white(), 0);
  lv_obj_set_style_border_width(qr, 6, 0);
  lv_obj_t* l = ui_wrap_label(row, "Scan with a phone on the same WiFi to open this report.", F14, pal().text2);
  lv_obj_set_flex_grow(l, 1);
#else
  (void)parent; (void)path;
#endif
}

static void diff_revert_mod_cb(lv_event_t* e) { app_revert_to_factory((uint16_t)(intptr_t)lv_event_get_user_data(e), -1); }
static void diff_revert_line_cb(lv_event_t* e) {
  int i = (int)(intptr_t)lv_event_get_user_data(e);
  if (g_app.diff && i >= 0 && i < (int)g_app.diff->lines.size()) app_revert_to_factory(g_app.diff->lines[i].addr, i);
}
static void tool_factory(lv_obj_t* parent);
static void tool_health(lv_obj_t* parent);
static void tool_reports(lv_obj_t* parent);
static void tool_battery(lv_obj_t* parent);
static void tool_perf(lv_obj_t* parent);
static void tool_tpms(lv_obj_t* parent);
static void tool_swap(lv_obj_t* parent);
static void tool_autofix(lv_obj_t* parent);
static void tool_factory_restore(lv_obj_t* parent);
static void tool_tpms_toggle(lv_obj_t* parent);
static void tool_controls(lv_obj_t* parent);
static void tool_privacy(lv_obj_t* parent);

void page_tools(lv_obj_t* parent) {
  lv_obj_clear_flag(parent, LV_OBJ_FLAG_SCROLLABLE);  // fixed header; the tool body scrolls itself
  if (g_app.toolSel != 3) app_stop_live();            // any non-gauge view stops the live poll
  if (g_app.toolSel != 12) app_perf_stop();
  if (g_app.toolSel == 0) { tool_odometer(parent); return; }
  if (g_app.toolSel == 1) { tool_bms(parent); return; }
  if (g_app.toolSel == 2) { if (s_wizStep < 0 || s_wizStep >= kWizSteps) s_wizStep = 0; tool_cluster_wizard(parent); return; }
  if (g_app.toolSel == 3) { tool_gauges(parent); return; }
  if (g_app.toolSel == 4) { tool_pats(parent); return; }
  if (g_app.toolSel == 5) { if (s_syncStep < 0 || s_syncStep >= kSyncSteps) s_syncStep = 0; tool_sync3(parent); return; }
  if (g_app.toolSel == 6) { tool_resources(parent); return; }
  if (g_app.toolSel == 7) { tool_diagnostics(parent); return; }
  if (g_app.toolSel == 8) { tool_factory(parent); return; }
  if (g_app.toolSel == 9) { tool_health(parent); return; }
  if (g_app.toolSel == 10) { tool_reports(parent); return; }
  if (g_app.toolSel == 11) { tool_battery(parent); return; }
  if (g_app.toolSel == 12) { tool_perf(parent); return; }
  if (g_app.toolSel == 13) { tool_tpms(parent); return; }
  if (g_app.toolSel == 14) { tool_swap(parent); return; }
  if (g_app.toolSel == 15) { tool_autofix(parent); return; }
  if (g_app.toolSel == 16) { tool_factory_restore(parent); return; }
  if (g_app.toolSel == 17) { tool_tpms_toggle(parent); return; }
  if (g_app.toolSel == 18) { tool_controls(parent); return; }
  if (g_app.toolSel == 19) { tool_privacy(parent); return; }
  g_app.toolSel = -1;

  const Pal& p = pal();
  ui_label(parent, "Tools", F20, p.text);
  // The card list scrolls on its own so every tool is reachable on the 800x480 panel.
  lv_obj_t* list = ui_col(parent, 10);
  lv_obj_set_width(list, lv_pct(100));
  lv_obj_set_flex_grow(list, 1);
  lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  tool_card(list, 19, LV_SYMBOL_EYE_CLOSE, "Privacy / Ford tracking", "Turn Ford's telematics data upload and vehicle tracking off (or back on) in the TCU - 911 Assist kept separate.", true);
  tool_card(list, 18, LV_SYMBOL_AUDIO, "Car Controls", "Steering-wheel, volume and climate buttons on screen - learned from your own car (needs the FAB dongle).", true);
  tool_card(list, 17, LV_SYMBOL_POWER, "TPMS On / Off", "Winter wheels without sensors? Turn tire pressure monitoring off (and back on) in one tap.", true);
  tool_card(list, 15, LV_SYMBOL_CHARGE, "Auto-Fix", "One tap: finds the settings that broke a feature (parking sensors...) and fixes them.", true);
  tool_card(list, 16, LV_SYMBOL_UPLOAD, "Factory Restore (all modules)", "Checks the car's VIN against its factory file, then puts every module back to factory in one go.", true);
  tool_card(list, 9, LV_SYMBOL_OK, "Health Report", "One tap: every module, fault codes, backups, odometer check - saved to SD.", true);
  tool_card(list, 8, LV_SYMBOL_SHUFFLE, "Factory Comparison", "What changed from factory, in plain English - with one-tap revert.", true);
  tool_card(list, 11, LV_SYMBOL_BATTERY_FULL, "Battery Tests", "Crank test, charging test and overnight battery drain (via the dongle).", true);
  tool_card(list, 14, LV_SYMBOL_LOOP, "Module Swap Assistant", "Back up, swap, read the new module, restore the old configuration.", true);
  tool_card(list, 12, LV_SYMBOL_GPS, "Performance Timer", "0-60 mph, 0-100 km/h and quarter mile from the PCM's speed.", true);
  tool_card(list, 13, LV_SYMBOL_WIFI, "Tire Pressures (BCM)", "Reads all 4 wheel pressures (LF, RF, RR, LR) from BCM 726 DIDs 2813-2816.", true);
  tool_card(list, 10, LV_SYMBOL_DIRECTORY, "Reports & History", "Saved reports, fault-code history and crash logs on the SD card.", true);
  tool_card(list, 0, LV_SYMBOL_GPS, "Odometer", "Read the cluster mileage, or program it for a swap.", true);
  tool_card(list, 1, LV_SYMBOL_CHARGE, "Battery (BMS) Reset", "After a battery change - reset the monitoring system.", true);
  tool_card(list, 2, LV_SYMBOL_LIST, "Cluster-Swap Wizard", "Guided CGEA digital-cluster retrofit.", true);
  tool_card(list, 3, LV_SYMBOL_EYE_OPEN, "Live Gauges", "Real-time RPM, boost, temps and throttle.", true);
  tool_card(list, 4, LV_SYMBOL_SETTINGS, "PATS / Keys", "Immobilizer config and key-programming methods.", true);
  tool_card(list, 5, LV_SYMBOL_AUDIO, "SYNC 3 Retrofit", "Guided SYNC 1/2 -> SYNC 3 swap with on-device as-built.", true);
  tool_card(list, 6, LV_SYMBOL_FILE, "Resources", "Retrofit how-tos + the as-built changes each needs.", true);
  tool_card(list, 7, LV_SYMBOL_WARNING, "Diagnostics Log", "Capture errors as you test; view, mark, save to SD, or pull via /log.", true);
}

void page_link(lv_obj_t* parent) {
  const Pal& p = pal();
  if (s_linkSel == LinkKind::None) s_linkSel = g_app.linkKind != LinkKind::None ? g_app.linkKind : g_app.set.lastLink;
  struct Opt { LinkKind k; const char* icon; const char* title; const char* sub; };
  static const Opt opts[] = {
      {LinkKind::DirectCan, LV_SYMBOL_USB, "Direct CAN", "Built-in transceiver, cable to the OBD-II port"},
      {LinkKind::BleDongle, LV_SYMBOL_BLUETOOTH, "Bluetooth dongle", "ESP32 OBD-II dongle over Bluetooth LE"},
      {LinkKind::Demo, LV_SYMBOL_PLAY, "Demo vehicle", "Simulated car for trying the tool, no hardware"},
      {LinkKind::ElmBle, LV_SYMBOL_BLUETOOTH, "Generic OBD adapter - Bluetooth LE", "ELM327 / OBDLink CX / Vgate iCar Pro BLE / Veepeak BLE..."},
      {LinkKind::ElmWifi, LV_SYMBOL_WIFI, "Generic OBD adapter - WiFi", "ELM327 WiFi / V-LINK / OBDLink MX WiFi - joins the adapter's network"},
  };
  bool up = g_app.linkStatus == LinkStatus::Connected;
  lv_obj_t* grid = ui_row(parent, 10);
  lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  for (const Opt& o : opts) {
    bool sel = s_linkSel == o.k;
    lv_obj_t* c = ui_box(grid);
    lv_obj_set_size(c, ui_landscape() ? lv_pct(49) : lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(c, sel ? p.goldSoft : p.surf, 0);
    lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(c, 14, 0);
    lv_obj_set_style_border_width(c, sel ? 2 : 1, 0);
    lv_obj_set_style_border_color(c, sel ? p.gold : p.border, 0);
    lv_obj_set_style_pad_all(c, 14, 0);
    lv_obj_set_style_pad_column(c, 14, 0);
    lv_obj_set_flex_flow(c, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(c, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_flag(c, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(c, link_sel_cb, LV_EVENT_CLICKED, (void*)(intptr_t)o.k);
    ui_label(c, o.icon, F24, sel ? p.gold : p.text2);
    lv_obj_t* col = ui_box(c);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 2, 0);
    lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);
    ui_label(col, o.title, F16, p.text);
    ui_wrap_label(col, o.sub, F12, p.text2);
    if (up && g_app.linkKind == o.k) ui_chip(c, "CONNECTED", p.gold, p.onGold);
  }

  lv_obj_t* c = ui_card(parent);
  lv_obj_t* row = ui_row(c, 12);
  ui_label(row, "CAN bus", F14, p.text2);
  lv_obj_t* dd = lv_dropdown_create(row);
  lv_obj_set_flex_grow(dd, 1);
  lv_dropdown_set_options_static(dd, "500 kbit/s  -  HS-CAN, OBD pins 6 + 14\n125 kbit/s  -  MS-CAN, OBD pins 3 + 11\n250 kbit/s");
  lv_dropdown_set_selected(dd, g_app.set.canKbps == 125 ? 1 : g_app.set.canKbps == 250 ? 2 : 0);
  lv_obj_add_event_cb(dd, kbps_cb, LV_EVENT_VALUE_CHANGED, nullptr);
  if (up) ui_button(row, "Disconnect", BTN_OUTLINE, link_disconnect_cb);
  ui_button(row, up ? "Reconnect" : "Connect", BTN_GOLD, link_connect_cb);
  if (g_app.linkDetail[0]) ui_wrap_label(c, g_app.linkDetail, F14, g_app.linkStatus == LinkStatus::Error ? p.red : p.text);
  ui_wrap_label(c, arch_note(g_app.veh.arch), F12, p.text2);
  if (link_is_generic(s_linkSel)) {
    lv_obj_t* g = ui_card(parent);
    ui_label(g, "Generic adapter", F16, p.gold);
    ui_wrap_label(g, "Works for reading, scanning, codes, as-built read/write, Auto-Fix and reports on the main CAN bus "
                     "(OBD pins 6 + 14). Battery tests, power readings and button learning need the FAB dongle. "
                     "Cheap clones can be slow; every write is still backed up first and read back.", F12, p.text2);
    if (s_linkSel == LinkKind::ElmWifi) {
      char t[120];
      snprintf(t, sizeof(t), "Adapter WiFi: %s   Address: %s:%u", g_app.elm.ssid[0] ? g_app.elm.ssid : "(find automatically)",
               g_app.elm.host, (unsigned)g_app.elm.port);
      ui_wrap_label(g, t, F14, p.text);
      lv_obj_t* r = ui_row(g, 8);
      ui_button(r, "Adapter WiFi name", BTN_OUTLINE, [](lv_event_t*) {
        ui_text_modal("Adapter WiFi name (blank = automatic)", g_app.elm.ssid, 32, nullptr, false, false, nullptr,
                      [](const char* t, void*) { snprintf(g_app.elm.ssid, sizeof(g_app.elm.ssid), "%s", t); app_elm_save(); ui_refresh(); }, nullptr);
      });
      ui_button(r, "Password", BTN_GHOST, [](lv_event_t*) {
        ui_text_modal("Adapter WiFi password (most have none)", g_app.elm.pass, 64, nullptr, false, true, nullptr,
                      [](const char* t, void*) { snprintf(g_app.elm.pass, sizeof(g_app.elm.pass), "%s", t); app_elm_save(); }, nullptr);
      });
      ui_button(r, "IP address", BTN_GHOST, [](lv_event_t*) {
        ui_text_modal("Adapter IP address", g_app.elm.host, 39, "0123456789.", false, false, nullptr,
                      [](const char* t, void*) { if (t[0]) snprintf(g_app.elm.host, sizeof(g_app.elm.host), "%s", t); app_elm_save(); ui_refresh(); }, nullptr);
      });
      ui_button(r, "Port", BTN_GHOST, [](lv_event_t*) {
        char v[8];
        snprintf(v, sizeof(v), "%u", (unsigned)g_app.elm.port);
        ui_text_modal("Adapter port", v, 5, "0123456789", false, false, nullptr,
                      [](const char* t, void*) { if (atoi(t) > 0) g_app.elm.port = (uint16_t)atoi(t); app_elm_save(); ui_refresh(); }, nullptr);
      });
    } else {
      ui_wrap_label(g, g_app.elm.bleAddr[0] ? "Remembers the last adapter used; finds any other OBD-named adapter nearby."
                                            : "Finds an adapter named like OBDII / Vgate / OBDLink / V-LINK nearby. "
                                              "If it's paired to a phone, unpair it there first.", F12, p.text2);
    }
  }
}

// ============================================================ Theme picker ==
// A grid of live preview cards: each renders a mini mockup in its own palette so
// you see every theme at once, without applying it. Tap a card to apply.
static void theme_pick_cb(lv_event_t* e) {
  int id = (int)(intptr_t)lv_event_get_user_data(e);
  g_app.set.themeId = (uint8_t)id;
  g_app.set.dark = ui_theme_dark(id);
  plat_settings_changed();
  ui_modal_close();
  ui_refresh();  // whole UI redraws in the new palette
}

// One preview card drawn entirely in theme `id`'s colours.
static void theme_preview_card(lv_obj_t* parent, int id) {
  Pal tp = ui_theme_pal(id);
  bool sel = id == g_app.set.themeId;
  lv_obj_t* card = ui_box(parent);
  lv_obj_set_size(card, ui_landscape() ? lv_pct(31) : lv_pct(48), 118);
  lv_obj_set_style_bg_color(card, tp.bg, 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(card, 12, 0);
  lv_obj_set_style_border_width(card, sel ? 3 : 1, 0);
  lv_obj_set_style_border_color(card, sel ? tp.gold : tp.border, 0);
  lv_obj_set_style_pad_all(card, 0, 0);
  lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(card, theme_pick_cb, LV_EVENT_CLICKED, (void*)(intptr_t)id);

  // top accent bar with a title block, like the real app chrome
  lv_obj_t* bar = ui_box(card);
  lv_obj_set_size(bar, lv_pct(100), 26);
  lv_obj_set_pos(bar, 0, 0);
  lv_obj_set_style_bg_color(bar, tp.surf, 0);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(bar, 12, 0);
  lv_obj_set_style_border_width(bar, 2, 0);
  lv_obj_set_style_border_color(bar, tp.gold, 0);
  lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_t* t = ui_label(bar, "AS-BUILT", F12, tp.text);
  lv_obj_align(t, LV_ALIGN_LEFT_MID, 8, 0);
  lv_obj_set_style_text_letter_space(t, 2, 0);
  lv_obj_t* dot = ui_box(bar);
  lv_obj_set_size(dot, 8, 8);
  lv_obj_align(dot, LV_ALIGN_RIGHT_MID, -8, 0);
  lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(dot, tp.gold, 0);
  lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);

  // a surface "card" with two mock buttons (accent + danger)
  lv_obj_t* surf = ui_box(card);
  lv_obj_set_size(surf, lv_pct(86), 34);
  lv_obj_set_pos(surf, lv_pct(7), 36);
  lv_obj_set_style_bg_color(surf, tp.surf, 0);
  lv_obj_set_style_bg_opa(surf, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(surf, 8, 0);
  lv_obj_set_style_border_width(surf, 1, 0);
  lv_obj_set_style_border_color(surf, tp.border, 0);
  lv_obj_t* b1 = ui_box(surf);
  lv_obj_set_size(b1, 48, 18);
  lv_obj_align(b1, LV_ALIGN_LEFT_MID, 8, 0);
  lv_obj_set_style_radius(b1, 9, 0);
  lv_obj_set_style_bg_color(b1, tp.gold, 0);
  lv_obj_set_style_bg_opa(b1, LV_OPA_COVER, 0);
  lv_obj_t* b2 = ui_box(surf);
  lv_obj_set_size(b2, 40, 18);
  lv_obj_align(b2, LV_ALIGN_LEFT_MID, 62, 0);
  lv_obj_set_style_radius(b2, 9, 0);
  lv_obj_set_style_bg_color(b2, tp.red, 0);
  lv_obj_set_style_bg_opa(b2, LV_OPA_COVER, 0);

  // name + group
  lv_obj_t* nm = ui_label(card, ui_theme_name(id), F16, tp.text);
  lv_obj_set_pos(nm, 10, 78);
  lv_obj_t* grp = ui_label(card, ui_theme_group(id), F12, tp.text2);
  lv_obj_set_pos(grp, 10, 98);
  if (sel) {
    lv_obj_t* ck = ui_label(card, LV_SYMBOL_OK, F16, tp.gold);
    lv_obj_align(ck, LV_ALIGN_BOTTOM_RIGHT, -10, -8);
  }
}

void ui_open_theme_picker() {
  lv_obj_t* body = ui_modal_open("Theme", false);
  lv_obj_t* grid = ui_row(body, 10);
  lv_obj_set_flex_grow(grid, 1);
  lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_add_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(grid, LV_DIR_VER);
  for (int i = 0; i < ui_theme_count(); i++) theme_preview_card(grid, i);
  lv_obj_t* btns = ui_row(body);
  lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_button(btns, "Close", BTN_GHOST, modal_close_cb);
}

// ================================================================ Settings ==
enum { SET_DARK, SET_RESET, SET_EXPERT, SET_AUTOSCAN, SET_AUTOLINK, SET_DONGLEMODE, SET_SHOP };

static void theme_open_cb(lv_event_t*) { ui_open_theme_picker(); }

static void switch_cb(lv_event_t* e) {
  bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
  int which = (int)(intptr_t)lv_event_get_user_data(e);
  if (which == SET_SHOP) { app_set_shop_mode(on); ui_refresh(); return; }
  if (which == SET_DONGLEMODE) {
    // Not a stored setting: send the mode change to the dongle over the live link.
    // Turning OFF (back to vehicle-safe) is always allowed immediately.
    // Turning ON asks for an explicit "not in a vehicle" confirmation first; the
    // dongle also refuses on its own if it sees a live vehicle on the bus.
    if (!on) { app_set_dongle_mode(false); return; }
    lv_obj_add_state(lv_event_get_target(e), LV_STATE_CHECKED);   // hold the visual until confirmed/applied
    lv_obj_clear_state(lv_event_get_target(e), LV_STATE_CHECKED);
    lv_obj_t* body = ui_modal_open("Enable bench simulation?", false);
    const Pal& p = pal();
    ui_wrap_label(body, LV_SYMBOL_WARNING "  Bench simulation makes the dongle broadcast fake cluster, "
                        "powertrain and body frames so modules on a bench think they're in a car.", F16, p.text);
    ui_wrap_label(body, "NEVER run this with the dongle plugged into a real vehicle - the fake frames fight the "
                        "car's real modules on the bus. Unplug it from the OBD port and power it externally first.", F14, p.gold);
    ui_wrap_label(body, "The dongle will also refuse on its own if it still sees live vehicle traffic.", F12, p.text2);
    lv_obj_t* btns = ui_row(body);
    lv_obj_set_flex_align(btns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    ui_button(btns, "Cancel", BTN_GHOST, modal_close_cb);
    ui_button(btns, LV_SYMBOL_OK "  It's NOT in a vehicle - enable", BTN_RED,
              [](lv_event_t*) { ui_modal_close(); app_set_dongle_mode(true); });
    return;
  }
  switch (which) {
    case SET_DARK: g_app.set.dark = on; break;
    case SET_RESET: g_app.set.resetAfterWrite = on; break;
    case SET_EXPERT: g_app.set.expert = on; break;
    case SET_AUTOSCAN: g_app.set.autoScan = on; break;
    case SET_AUTOLINK: g_app.set.autoLink = on; break;
  }
  plat_settings_changed();
  ui_refresh();
}
static const uint16_t kSleep[] = {120, 180, 300, 0};
static void sleep_cb(lv_event_t* e) {
  g_app.set.sleepSec = kSleep[lv_dropdown_get_selected(lv_event_get_target(e))];
  plat_settings_changed();
}
// NOTE: the persist + WiFi (re)connect are deferred to loop() via pendingWifiApply.
// Doing them here, inside the text-modal's own LVGL event dispatch, re-inits the WiFi
// stack re-entrantly and crash-reboots the device (same hazard as the rotation apply).
static void ssid_done(const char* t, void*) {
  snprintf(g_app.set.wifiSsid, sizeof(g_app.set.wifiSsid), "%s", t);
  g_app.pendingWifiApply = true;   // network changed - reconnect from loop()
  ui_refresh();
}
static void pass_done(const char* t, void*) {
  snprintf(g_app.set.wifiPass, sizeof(g_app.set.wifiPass), "%s", t);
  g_app.pendingWifiApply = true;   // password changed - reconnect from loop()
  ui_refresh();
}
static void ssid_cb(lv_event_t*) { ui_text_modal("WiFi network name", g_app.set.wifiSsid, 32, nullptr, false, false, nullptr, ssid_done, nullptr); }
static void pass_cb(lv_event_t*) { ui_text_modal("WiFi password", g_app.set.wifiPass, 63, nullptr, false, true, nullptr, pass_done, nullptr); }
static void wifi_profile_use_cb(lv_event_t* e) { app_wifi_use_profile((int)(intptr_t)lv_event_get_user_data(e)); ui_refresh(); }
static void wifi_profile_forget_cb(lv_event_t* e) { app_wifi_forget_profile((int)(intptr_t)lv_event_get_user_data(e)); ui_refresh(); }

static char s_wifiScan[1024];
static void wifi_pick_cb(lv_event_t* e) {
  snprintf(g_app.set.wifiSsid, sizeof(g_app.set.wifiSsid), "%s", (const char*)lv_event_get_user_data(e));
  plat_settings_changed();
  ui_modal_close();
  ui_refresh();
}
static void wifi_scan_cb(lv_event_t*) {
  int n = plat_wifi_scan(s_wifiScan, sizeof(s_wifiScan));  // blocks a few seconds while scanning
  lv_obj_t* body = ui_modal_open("Select WiFi network", false);
  if (n <= 0) {
    ui_label(body, n < 0 ? "Disconnect the WiFi dongle first" : "No networks found", F16, pal().text2);
    return;
  }
  for (char* p = s_wifiScan; *p;) {
    char* e = strchr(p, '\n');
    if (e) *e = 0;
    ui_button(body, p, BTN_OUTLINE, wifi_pick_cb, (void*)p);  // p stays valid in s_wifiScan until the next scan
    if (!e) break;
    p = e + 1;
  }
}

static lv_obj_t* setting_row(lv_obj_t* card, const char* title, const char* sub, bool danger = false) {
  lv_obj_t* r = ui_box(card);
  lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(r, 12, 0);
  lv_obj_set_style_pad_ver(r, 4, 0);
  lv_obj_t* col = ui_box(r);
  lv_obj_set_height(col, LV_SIZE_CONTENT);
  lv_obj_set_flex_grow(col, 1);
  lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(col, 2, 0);
  ui_label(col, title, F16, danger ? pal().red : pal().text);
  if (sub) ui_wrap_label(col, sub, F12, pal().text2);
  return r;
}

// Renders the saved-network list (if any) into a settings card. Defined here so it can
// use setting_row above.
static void wifi_profiles_rows(lv_obj_t* c) {
  if (g_app.wifiProfileCount <= 0) return;
  const Pal& p = pal();
  ui_label(c, "Saved networks", F12, p.text2);
  for (int i = 0; i < g_app.wifiProfileCount; i++) {
    bool active = strcmp(g_app.wifiProfiles[i].ssid, g_app.set.wifiSsid) == 0;
    lv_obj_t* row = setting_row(c, g_app.wifiProfiles[i].ssid, active ? "In use" : nullptr);
    if (!active) ui_button(row, LV_SYMBOL_WIFI "  Use", BTN_GOLD, wifi_profile_use_cb, (void*)(intptr_t)i);
    ui_button(row, LV_SYMBOL_TRASH, BTN_GHOST, wifi_profile_forget_cb, (void*)(intptr_t)i);
  }
}

static void add_switch(lv_obj_t* row, bool on, int id, bool danger = false) {
  lv_obj_t* sw = lv_switch_create(row);
  lv_obj_set_size(sw, 60, 32);
  if (on) lv_obj_add_state(sw, LV_STATE_CHECKED);
  lv_obj_set_style_bg_color(sw, danger ? pal().red : pal().gold, (lv_style_selector_t)LV_PART_INDICATOR | (lv_style_selector_t)LV_STATE_CHECKED);
  lv_obj_add_event_cb(sw, switch_cb, LV_EVENT_VALUE_CHANGED, (void*)(intptr_t)id);
}

void page_settings(lv_obj_t* parent) {
  const Pal& p = pal();
  lv_obj_t* c = ui_card(parent);
  ui_label(c, "DISPLAY", F12, p.gold);
  { char sub[48];
    snprintf(sub, sizeof(sub), "%s - %s", ui_theme_group(g_app.set.themeId), ui_theme_name(g_app.set.themeId));
    ui_button(setting_row(c, "Theme", sub), "Change", BTN_OUTLINE, theme_open_cb); }
  // Screen rotation is intentionally not offered: the single-framebuffer display pipeline
  // doesn't rotate, so the control did nothing. Removed rather than shown as a dead option.
  lv_obj_t* dd = lv_dropdown_create(setting_row(c, "Sleep when still", "Screen off after no motion and no touch"));
  lv_obj_set_width(dd, 150);
  lv_dropdown_set_options_static(dd, "2 minutes\n3 minutes\n5 minutes\nNever");
  int si = 0;
  for (int i = 0; i < 4; i++)
    if (kSleep[i] == g_app.set.sleepSec) si = i;
  lv_dropdown_set_selected(dd, (uint16_t)si);
  lv_obj_add_event_cb(dd, sleep_cb, LV_EVENT_VALUE_CHANGED, nullptr);

  c = ui_card(parent);
  ui_label(c, "PROGRAMMING", F12, p.gold);
  add_switch(setting_row(c, "Auto-link dongle", "Connect to the Bluetooth dongle automatically whenever it's in range"), g_app.set.autoLink, SET_AUTOLINK);
  add_switch(setting_row(c, "Auto-scan on connect", "Read VIN and scan all modules the moment the vehicle links"), g_app.set.autoScan, SET_AUTOSCAN);
  add_switch(setting_row(c, "Reset module after write", "Modules apply new configuration after a reset"), g_app.set.resetAfterWrite, SET_RESET);
  add_switch(setting_row(c, "Expert mode", "Allow writes to airbag, ABS, steering and powertrain modules", true), g_app.set.expert, SET_EXPERT, true);
  add_switch(setting_row(c, "Shop mode", "Customer-safe: reports and scans only - programming, clearing codes and odometer are locked"),
             g_app.shopMode, SET_SHOP);

  c = ui_card(parent);
  ui_label(c, "DONGLE BUS MODE", F12, p.gold);
  {
    const char* desc = g_app.dongleBenchKnown
      ? (g_app.dongleBench
           ? "BENCH SIM: broadcasting cluster frames \xE2\x80\x94 bench only, do NOT use in a vehicle"
           : "VEHICLE-SAFE: passive, UDS requests only \xE2\x80\x94 safe to plug into a car")
      : "Connect to the dongle to read or change its bus behaviour";
    add_switch(setting_row(c, "Bench simulation broadcast", desc, true), g_app.dongleBench, SET_DONGLEMODE, true);
    if (g_app.dongleBench)
      ui_wrap_label(c, LV_SYMBOL_WARNING "  SIM MODE ACTIVE - do NOT connect the dongle to a vehicle", F14, lv_palette_main(LV_PALETTE_RED));
  }

  c = ui_card(parent);
  ui_label(c, "ONLINE VIN LOOKUP", F12, p.gold);
  {
    lv_obj_t* wrow = setting_row(c, "WiFi network", g_app.set.wifiSsid[0] ? g_app.set.wifiSsid : "Not set");
    ui_button(wrow, LV_SYMBOL_WIFI "  Scan", BTN_GOLD, wifi_scan_cb);
    ui_button(wrow, "Change", BTN_OUTLINE, ssid_cb);
  }
  ui_button(setting_row(c, "WiFi password", g_app.set.wifiPass[0] ? "Saved" : "Not set"), "Change", BTN_OUTLINE, pass_cb);
  wifi_profiles_rows(c);
  {
    const char* ip = plat_ota_ip();
    const char* st = plat_wifi_status();
    char sub[96];
    if (ip[0]) snprintf(sub, sizeof(sub), "Connected - update the tablet at  http://%s/", ip);
    else if (st && st[0]) snprintf(sub, sizeof(sub), "%s", st);
    else snprintf(sub, sizeof(sub), g_app.set.wifiSsid[0] ? "Joining the network... (reopen Settings to refresh)"
                                                          : "Set a WiFi network above to enable wireless updates");
    setting_row(c, "Wireless update (OTA)", sub);
  }

  c = ui_card(parent);
  ui_label(c, "FIRMWARE UPDATES", F12, p.gold);
  {
    char sub[112];
    // Tablet
    if (g_app.fwChecked)
      snprintf(sub, sizeof(sub), "Installed build %d  -  latest %d%s", (int)FW_BUILD, g_app.fw.tabletBuild,
               g_app.fw.tabletBuild > FW_BUILD ? "  (update available)" : "  (up to date)");
    else snprintf(sub, sizeof(sub), "Installed build %d", (int)FW_BUILD);
    lv_obj_t* tr = setting_row(c, "Tablet", sub);
    ui_button(tr, LV_SYMBOL_DOWNLOAD "  Update", g_app.fwChecked && g_app.fw.tabletBuild > FW_BUILD ? BTN_GOLD : BTN_OUTLINE,
              [](lv_event_t*) { app_fw_update_tablet(); });
    // Dongle
    const char* dfw = plat_dongle_fw();
    if (dfw && dfw[0] && g_app.fwChecked)
      snprintf(sub, sizeof(sub), "Installed v%s  -  latest v%s", dfw, g_app.fw.dongleVersion);
    else if (dfw && dfw[0]) snprintf(sub, sizeof(sub), "Installed v%s", dfw);
    else snprintf(sub, sizeof(sub), "Connect to the dongle to see its version");
    lv_obj_t* dr = setting_row(c, "Dongle", sub);
    ui_button(dr, LV_SYMBOL_DOWNLOAD "  Update", BTN_OUTLINE, [](lv_event_t*) { app_fw_update_dongle(); });
    lv_obj_t* cr = ui_row(c, 10);
    ui_button(cr, LV_SYMBOL_REFRESH "  Check for updates", BTN_GOLD, [](lv_event_t*) { app_fw_check(); });
    ui_wrap_label(c, g_app.fwMsg[0] ? g_app.fwMsg
                                    : "Downloads the latest build from GitHub over WiFi. The tablet downloads and "
                                      "verifies the whole image before installing; the dongle resumes if WiFi drops "
                                      "(it needs its own internet WiFi).", F12, p.text2);
  }

  c = ui_card(parent);
  ui_label(c, "SD CARD", F12, p.gold);
  { char st[96]; plat_sd_status(st, sizeof(st));
    ui_wrap_label(c, st, F14, p.text); }
  ui_wrap_label(c, "Drop themes in /themes, databases in /db, and as-built files in /asbuilt. "
                   "Backups you make are mirrored to the card for FORScan.", F12, p.text2);

  char about[112];
  snprintf(about, sizeof(about), "Version %s  -  build %d  -  %d databases installed", FAB_VERSION, (int)FW_BUILD, g_app.dbCount);
  ui_label(parent, about, F12, p.text2);
}

// ================================================================ First-boot setup ==
static void finish_setup_cb(lv_event_t*) {
  plat_setup_mark_done();            // remember the wizard is complete (SD marker)
  plat_settings_changed();           // save + kick off the WiFi/OTA connect
  g_app.page = Page::Vehicle;
  ui_rebuild();
}

void page_setup(lv_obj_t* parent) {
  const Pal& p = pal();
  lv_obj_t* hero = ui_card(parent);
  ui_label(hero, "WELCOME", F12, p.gold);
  ui_label(hero, "Let's set up your tablet", F24, p.text);
  ui_wrap_label(hero, "Just two quick things and you're ready. These are saved to the SD card, so you only do this once.", F14, p.text2);

  // 1) Theme
  lv_obj_t* c = ui_card(parent);
  ui_label(c, "1.  THEME", F12, p.gold);
  { char sub[48];
    snprintf(sub, sizeof(sub), "%s - %s", ui_theme_group(g_app.set.themeId), ui_theme_name(g_app.set.themeId));
    ui_button(setting_row(c, "Pick a look", sub), "Change", BTN_OUTLINE, theme_open_cb); }

  // 2) WiFi (enables wireless firmware updates)
  c = ui_card(parent);
  ui_label(c, "2.  WI-FI  (enables wireless updates)", F12, p.gold);
  {
    lv_obj_t* wrow = setting_row(c, "Network", g_app.set.wifiSsid[0] ? g_app.set.wifiSsid : "Not set");
    ui_button(wrow, LV_SYMBOL_WIFI "  Scan", BTN_GOLD, wifi_scan_cb);
    ui_button(wrow, "Change", BTN_OUTLINE, ssid_cb);
  }
  ui_button(setting_row(c, "Password", g_app.set.wifiPass[0] ? "Saved" : "Not set"), "Change", BTN_OUTLINE, pass_cb);
  ui_wrap_label(c, "You can skip WiFi for now and set it later in Settings.", F12, p.text2);

  // Finish
  c = ui_card(parent);
  ui_button(c, LV_SYMBOL_OK "  Finish setup", BTN_GOLD, finish_setup_cb);
}


// ---- Tool: Factory comparison ----
static void tool_factory(lv_obj_t* parent) {
  const Pal& p = pal();
  tool_header(parent, LV_SYMBOL_SHUFFLE, "Factory Comparison");
  lv_obj_t* body = tool_body(parent);
  lv_obj_t* c = ui_card(body);
  std::string f = report_find_factory(g_app.vin);
  char t[200];
  if (f.empty())
    snprintf(t, sizeof(t), "Needs the factory as-built file for %s on the SD card at /factory/%s.ab "
                           "(download it free from motorcraftservice.com > As-Built Data).",
             g_app.vin[0] ? g_app.vin : "this VIN", g_app.vin[0] ? g_app.vin : "<VIN>");
  else snprintf(t, sizeof(t), "Factory file: %s. Reads every module and lists each setting that differs.", f.c_str());
  ui_wrap_label(c, t, F14, f.empty() ? p.red : p.text2);
  lv_obj_t* row = ui_row(c, 10);
  lv_obj_t* go = ui_button(row, LV_SYMBOL_REFRESH "  Compare now", BTN_GOLD, [](lv_event_t*) { app_factory_diff(); });
  ui_set_enabled(go, !f.empty());
  auto d = g_app.diff;
  if (!d) return;
  int read = 0;
  for (auto& m : d->modules) read += m.readOk;
  snprintf(t, sizeof(t), "%d line%s differ across %d modules compared (%d with factory data).%s%s",
           (int)d->lines.size(), d->lines.size() == 1 ? "" : "s", read, (int)d->modules.size(),
           d->reportPath.empty() ? "" : "  Saved: ", d->reportPath.c_str());
  ui_wrap_label(c, t, F14, p.gold);
  if (!d->reportPath.empty())
    ui_button(c, LV_SYMBOL_FILE "  Open report", BTN_OUTLINE,
              [](lv_event_t*) { if (g_app.diff) open_text_viewer("Factory comparison", g_app.diff->reportPath.c_str()); });
  int shown = 0;
  for (auto& m : d->modules) {
    int n = 0;
    for (auto& l : d->lines) n += l.addr == m.addr;
    if (!m.readOk || !n) continue;
    lv_obj_t* mc = ui_card(body);
    lv_obj_t* hr = ui_row(mc, 10);
    lv_obj_set_flex_align(hr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    snprintf(t, sizeof(t), "%03X %s - %s:  %d line%s differ", m.addr, m.tag, m.name, n, n == 1 ? "" : "s");
    ui_label(hr, t, F16, p.gold);
    lv_obj_t* rb = ui_button(hr, LV_SYMBOL_LOOP "  Revert module", BTN_OUTLINE, diff_revert_mod_cb, (void*)(intptr_t)m.addr);
    ui_set_enabled(rb, !g_app.shopMode);
    for (int i = 0; i < (int)d->lines.size() && shown < 80; i++) {
      const DiffLine& l = d->lines[i];
      if (l.addr != m.addr) continue;
      shown++;
      char a[24];
      ab_format_addr(l.addr, l.block, l.line, a, sizeof(a));
      char lv[24] = "", fv[24] = "";
      for (int k = 0, o = 0; k < l.len; k++) o += snprintf(lv + o, sizeof(lv) - o, "%s%02X", (k && k % 2 == 0) ? " " : "", l.live[k]);
      for (int k = 0, o = 0; k < l.len; k++) o += snprintf(fv + o, sizeof(fv) - o, "%s%02X", (k && k % 2 == 0) ? " " : "", l.fact[k]);
      lv_obj_t* lr = ui_row(mc, 10);
      lv_obj_set_flex_align(lr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_t* col = ui_col(lr, 2);
      lv_obj_set_flex_grow(col, 1);
      snprintf(t, sizeof(t), "%s    now %s    factory %s", a, lv, fv);
      ui_label(col, t, F14, p.text);
      ui_wrap_label(col, l.meaning.empty() ? "(not in the feature database - raw difference)" : l.meaning.c_str(),
                    F12, l.meaning.empty() ? p.text2 : p.text);
      lv_obj_t* b = ui_button(lr, "Revert", BTN_GHOST, diff_revert_line_cb, (void*)(intptr_t)i);
      ui_set_enabled(b, !g_app.shopMode);
    }
  }
}

// ---- Tool: Health report ----
static void tool_health(lv_obj_t* parent) {
  const Pal& p = pal();
  tool_header(parent, LV_SYMBOL_OK, "Health Report");
  lv_obj_t* body = tool_body(parent);
  lv_obj_t* c = ui_card(body);
  ui_wrap_label(c, "Checks every module: part numbers, fault codes (logged to history), a full as-built backup "
                   "of each, mileage agreement between the cluster, engine computer, body module and ABS, and the "
                   "battery voltage. Takes a few minutes; saved to /reports on the SD card.", F14, p.text2);
  ui_button(c, LV_SYMBOL_PLAY "  Run health report", BTN_GOLD, [](lv_event_t*) { app_health_report(); });
  if (g_app.healthSummary[0]) {
    lv_obj_t* r = ui_card(body);
    ui_label(r, "LAST REPORT", F12, p.gold);
    ui_wrap_label(r, g_app.healthSummary, F16, p.text);
    ui_label(r, g_app.lastReportPath, F12, p.text2);
    ui_button(r, LV_SYMBOL_FILE "  Open report", BTN_OUTLINE,
              [](lv_event_t*) { open_text_viewer("Health report", g_app.lastReportPath); });
    report_qr(r, g_app.lastReportPath);
  }
}

// ---- Tool: Reports & history ----
static std::vector<std::string> s_repFiles;
static void rep_open_cb(lv_event_t* e) {
  int i = (int)(intptr_t)lv_event_get_user_data(e);
  if (i >= 0 && i < (int)s_repFiles.size()) {
    const char* base = strrchr(s_repFiles[i].c_str(), '/');
    open_text_viewer(base ? base + 1 : s_repFiles[i].c_str(), s_repFiles[i].c_str());
  }
}
static void tool_reports(lv_obj_t* parent) {
  const Pal& p = pal();
  tool_header(parent, LV_SYMBOL_DIRECTORY, "Reports & History");
  lv_obj_t* body = tool_body(parent);
  s_repFiles.clear();
  if (!plat_sd_present()) { ui_wrap_label(body, "No SD card.", F16, p.text2); return; }
  // Fault-code history summary: first/last seen per code.
  {
    lv_obj_t* c = ui_card(body);
    ui_label(c, "FAULT-CODE HISTORY", F12, p.gold);
    char* csv = plat_read_file("/sd/dtc/history.csv");
    if (!csv) ui_wrap_label(c, "No history yet - every DTC scan and health report adds to it.", F14, p.text2);
    else {
      struct Row { std::string key, first, last; int n; };
      std::vector<Row> rows;
      char* save = nullptr;
      for (char* line = strtok_r(csv, "\r\n", &save); line; line = strtok_r(nullptr, "\r\n", &save)) {
        if (!strncmp(line, "time,", 5)) continue;
        // time,vin,module,tag,code,status,confirmed,"desc"
        char* f[8] = {0};
        int nf = 0;
        for (char* q = line; nf < 8 && q; ) { f[nf++] = q; char* cm = strchr(q, ','); if (!cm || nf == 8) break; *cm = 0; q = cm + 1; }
        if (nf < 5) continue;
        std::string key = std::string(f[3]) + " " + f[4] + (nf >= 8 && f[7] ? std::string("  ") + f[7] : "");
        Row* r = nullptr;
        for (auto& x : rows) if (x.key == key) r = &x;
        if (!r) { rows.push_back({key, f[0], f[0], 0}); r = &rows.back(); }
        r->last = f[0];
        r->n++;
      }
      free(csv);
      if (rows.empty()) ui_wrap_label(c, "No codes recorded.", F14, p.text2);
      for (size_t i = 0; i < rows.size() && i < 40; i++) {
        char t[220];
        snprintf(t, sizeof(t), "%s\n      seen %d time%s  -  first %s  -  last %s", rows[i].key.c_str(), rows[i].n,
                 rows[i].n == 1 ? "" : "s", rows[i].first.c_str(), rows[i].last.c_str());
        ui_wrap_label(c, t, F14, p.text);
      }
      ui_button(c, LV_SYMBOL_FILE "  Raw history file", BTN_GHOST,
                [](lv_event_t*) { open_text_viewer("history.csv", "/dtc/history.csv"); });
    }
  }
  // Files
  lv_obj_t* c = ui_card(body);
  ui_label(c, "SAVED REPORTS AND CRASH LOGS", F12, p.gold);
  std::unique_ptr<char[]> listBuf(new char[6144]);   // PSRAM, not internal .bss
  char* list = listBuf.get();
  const char* dirs[2] = {"/reports", "/logs"};
  for (const char* d : dirs) {
    if (plat_list_sd(d, ".txt", list, 6144) <= 0) continue;
    char* save = nullptr;
    for (char* line = strtok_r(list, "\n", &save); line; line = strtok_r(nullptr, "\n", &save)) {
      if (!strcmp(d, "/logs") && !strstr(line, "crash_")) continue;   // only crash trails from /logs
      s_repFiles.push_back(line);
    }
  }
  if (s_repFiles.empty()) ui_wrap_label(c, "Nothing saved yet.", F14, p.text2);
  for (int i = (int)s_repFiles.size() - 1, shown = 0; i >= 0 && shown < 40; i--, shown++)
    ui_button(c, s_repFiles[i].c_str(), BTN_GHOST, rep_open_cb, (void*)(intptr_t)i);
}


// ---- Tool: Battery tests (dongle measures its OBD supply at 200 Hz) ----
static void tool_battery(lv_obj_t* parent) {
  const Pal& p = pal();
  tool_header(parent, LV_SYMBOL_BATTERY_FULL, "Battery Tests");
  lv_obj_t* body = tool_body(parent);
  static uint32_t s_asked = 0;
  if (!g_app.busy && fab_millis() - s_asked > 3000) { s_asked = fab_millis(); app_battery_test(3); }   // refresh results
  lv_obj_t* c = ui_card(body);
  ui_label(c, "CRANK TEST", F12, p.gold);
  ui_wrap_label(c, "Engine off. Tap Start, then start the engine within 30 seconds. The dongle records the "
                   "lowest voltage while cranking: 10.0 V or more is a healthy battery.", F14, p.text2);
  ui_button(c, LV_SYMBOL_PLAY "  Start crank test", BTN_GOLD, [](lv_event_t*) { app_battery_test(1); });
  if (g_app.battKnown && g_app.battKind == 1 && g_app.battState >= 3) {
    char t[128];
    snprintf(t, sizeof(t), "Resting %.2f V  -  lowest while cranking %.2f V", g_app.battRest, g_app.battMin);
    ui_label(c, t, F16, p.text);
    ui_wrap_label(c, g_app.battVerdict, F16, g_app.battMin >= 10.0f && g_app.battState == 3 ? p.gold : p.red);
  }
  c = ui_card(body);
  ui_label(c, "CHARGING TEST", F12, p.gold);
  ui_wrap_label(c, "Engine running. Measures the charging voltage for 10 seconds: 13.6 - 14.8 V is normal.", F14, p.text2);
  ui_button(c, LV_SYMBOL_PLAY "  Start charging test", BTN_GOLD, [](lv_event_t*) { app_battery_test(2); });
  if (g_app.battKnown && g_app.battKind == 2 && g_app.battState >= 3) {
    char t[96];
    snprintf(t, sizeof(t), "Average %.2f V  (lowest %.2f V)", g_app.battAvg, g_app.battMin);
    ui_label(c, t, F16, p.text);
    ui_wrap_label(c, g_app.battVerdict, F16, g_app.battAvg >= 13.0f && g_app.battAvg <= 14.9f ? p.gold : p.red);
  }
  c = ui_card(body);
  ui_label(c, "PARKED BATTERY DRAIN", F12, p.gold);
  if (!g_app.battKnown || g_app.battDrainN < 3)
    ui_wrap_label(c, "While the car is off the dongle naps and logs the battery every 30 minutes. Leave it plugged "
                     "in overnight; the drain rate shows here next time.", F14, p.text2);
  else {
    char t[160];
    snprintf(t, sizeof(t), "%d samples over %.1f hours: %.0f mV per hour  -  %s", g_app.battDrainN,
             (g_app.battDrainN - 1) * 0.5f, g_app.battDrainVph * 1000.0f,
             g_app.battDrainVph > 0.05f ? "HIGH: something is draining the battery" : "normal");
    ui_wrap_label(c, t, F16, g_app.battDrainVph > 0.05f ? p.red : p.text);
  }
}


// ---- Tool: Performance timer ----
static void tool_perf(lv_obj_t* parent) {
  const Pal& p = pal();
  tool_header(parent, LV_SYMBOL_GPS, "Performance Timer");
  lv_obj_t* body = tool_body(parent);
  lv_obj_t* c = ui_card(body);
  ui_wrap_label(c, "Uses the engine computer's speed (about 10 readings a second, accurate to roughly +/-0.2 s). "
                   "Come to a full stop, tap Arm, then launch. Only on a closed course or track.", F14, p.text2);
  lv_obj_t* row = ui_row(c, 10);
  ui_button(row, LV_SYMBOL_PLAY "  Arm", BTN_GOLD, [](lv_event_t*) { app_perf_start(); ui_refresh(); });
  ui_button(row, LV_SYMBOL_STOP "  Stop", BTN_OUTLINE, [](lv_event_t*) { app_perf_stop(); });
  lv_obj_t* g = ui_card(body);
  const char* names[6] = {"STATUS", "SPEED", "0 - 60 MPH", "0 - 100 KM/H", "QUARTER MILE", "ELAPSED"};
  for (int i = 0; i < 6; i++) {
    lv_obj_t* r = ui_row(g, 10);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    ui_label(r, names[i], F14, p.text2);
    s_perfLbl[i] = ui_label(r, "--", i >= 2 && i <= 4 ? F24 : F16, i >= 2 && i <= 4 ? p.gold : p.text);
  }
  ui_live_update();
  ui_wrap_label(body, "Results are added to /reports/performance.csv on the SD card.", F12, p.text2);
}

// ---- Tool: TPMS on/off ----
static void tool_tpms_toggle(lv_obj_t* parent) {
  const Pal& p = pal();
  tool_header(parent, LV_SYMBOL_POWER, "TPMS On / Off");
  lv_obj_t* body = tool_body(parent);
  const int offIdx = autofix_find("TPMS OFF"), onIdx = autofix_find("TPMS ON");
  lv_obj_t* c = ui_card(body);
  ui_wrap_label(c, "For wheels without TPMS sensors (winter set, spare set). OFF turns tire pressure monitoring off in the "
                   "body module (no warning light, no 'TPMS fault'), and hides the tire screens on the cluster and SYNC. "
                   "ON puts back exactly what was there. Each module is backed up first. Ignition ON.", F14, p.text2);
  lv_obj_t* row = ui_row(c, 14);
  lv_obj_t* off = ui_button(row, LV_SYMBOL_CLOSE "  TPMS OFF", BTN_RED,
                            [](lv_event_t* e) { app_autofix((int)(intptr_t)lv_event_get_user_data(e), true); }, (void*)(intptr_t)offIdx);
  lv_obj_t* on = ui_button(row, LV_SYMBOL_OK "  TPMS ON", BTN_GOLD,
                           [](lv_event_t* e) { app_autofix((int)(intptr_t)lv_event_get_user_data(e), true); }, (void*)(intptr_t)onIdx);
  lv_obj_set_height(off, 64);
  lv_obj_set_height(on, 64);
  lv_obj_set_flex_grow(off, 1);
  lv_obj_set_flex_grow(on, 1);
  ui_button(c, LV_SYMBOL_EYE_OPEN "  Which is it now?", BTN_OUTLINE,
            [](lv_event_t* e) { app_autofix((int)(intptr_t)lv_event_get_user_data(e), false); }, (void*)(intptr_t)offIdx);
  ui_wrap_label(c, "Keep sensors fitted whenever you can - this is for sensor-less wheels only. Turn it back ON when the "
                   "sensor wheels go back on.", F12, p.text2);

  if (g_app.fixReport && (g_app.fixSel == offIdx || g_app.fixSel == onIdx)) {
    lv_obj_t* r = ui_card(body);
    const char* state = nullptr;
    if (!g_app.fixLastApply && g_app.fixSel == offIdx)
      state = g_app.fixPending > 0 ? "TPMS is currently ON" : "TPMS is currently OFF";
    if (state) ui_label(r, state, F20, g_app.fixPending > 0 ? p.text : p.gold);
    else ui_label(r, g_app.fixSummary, F16, p.text);
    ui_wrap_label(r, g_app.fixReport->c_str(), F12, p.text2);
  }
}

// ---- Tool: Factory restore (all modules) ----
static void fr_toggle_cb(lv_event_t* e) {
  int i = (int)(intptr_t)lv_event_get_user_data(e);
  lv_obj_t* sw = lv_event_get_target(e);
  if (g_app.frPlan && i >= 0 && i < (int)g_app.frPlan->size()) (*g_app.frPlan)[i].include = lv_obj_has_state(sw, LV_STATE_CHECKED);
  ui_refresh();
}
static void fr_confirm_cb(lv_event_t*) {
  ui_modal_close();
  app_factory_restore();
}
static void fr_restore_cb(lv_event_t*) {
  const Pal& p = pal();
  int n = 0;
  std::string list;
  if (g_app.frPlan) for (auto& m : *g_app.frPlan) if (m.include) { n++; list += std::string(m.tag) + " "; }
  if (!n) { ui_toast("Nothing selected to restore", true); return; }
  lv_obj_t* body = ui_modal_open("Restore to factory?", false);
  char t[200];
  snprintf(t, sizeof(t), "%d module%s will be written back to the factory as-built for %s:\n%s\n\nEach one is backed up to SD first.",
           n, n == 1 ? "" : "s", g_app.vin, list.c_str());
  ui_wrap_label(body, t, F16, p.text);
  lv_obj_t* row = ui_row(body, 10);
  ui_button(row, "Cancel", BTN_OUTLINE, [](lv_event_t*) { ui_modal_close(); });
  ui_button(row, LV_SYMBOL_UPLOAD "  Restore now", BTN_RED, fr_confirm_cb);
}
static void tool_factory_restore(lv_obj_t* parent) {
  const Pal& p = pal();
  tool_header(parent, LV_SYMBOL_UPLOAD, "Factory Restore (all modules)");
  lv_obj_t* body = tool_body(parent);
  lv_obj_t* c = ui_card(body);
  ui_wrap_label(c, "1. Check: reads the VIN from the car and only continues if it matches the VIN inside the factory "
                   "file (/factory/<VIN>.ab). Every module is read and compared.\n"
                   "2. Restore: writes the selected modules back to factory - backed up first, verified, reset, codes cleared.\n"
                   "Modules with a different layout are never touched. Modules that look swapped/converted (like an "
                   "aftermarket digital cluster) are skipped unless you switch them on.", F14, p.text2);
  lv_obj_t* row = ui_row(c, 10);
  ui_button(row, LV_SYMBOL_REFRESH "  Check VIN + modules", BTN_GOLD, [](lv_event_t*) { app_factory_plan(); });
  if (g_app.frPlan && g_app.frVinOk) ui_button(row, LV_SYMBOL_UPLOAD "  Restore selected", BTN_RED, fr_restore_cb);
  if (g_app.frMsg[0]) ui_wrap_label(c, g_app.frMsg, F16, g_app.frVinOk ? p.gold : p.red);
  if (!g_app.frPlan) return;
  for (size_t i = 0; i < g_app.frPlan->size(); i++) {
    const FrModule& m = (*g_app.frPlan)[i];
    lv_obj_t* r = ui_card(body);
    lv_obj_t* top = ui_row(r, 10);
    char t[96];
    snprintf(t, sizeof(t), "%s  %03X  %s", m.tag, m.addr, m.name);
    lv_obj_t* l = ui_label(top, t, F16, p.text);
    lv_obj_set_flex_grow(l, 1);
    if (g_app.frVinOk && (m.forceable || m.include)) {
      lv_obj_t* sw = lv_switch_create(top);
      lv_obj_set_size(sw, 60, 32);
      if (m.include) lv_obj_add_state(sw, LV_STATE_CHECKED);
      lv_obj_add_event_cb(sw, fr_toggle_cb, LV_EVENT_VALUE_CHANGED, (void*)(intptr_t)i);
    }
    ui_wrap_label(r, m.reason.c_str(), F12, m.include ? p.gold : p.text2);
  }
  if (g_app.lastReportPath[0])
    ui_button(body, LV_SYMBOL_FILE "  Open saved report", BTN_GHOST, [](lv_event_t*) { open_text_viewer("Factory restore", g_app.lastReportPath); });
}

// ---- Tool: Auto-Fix ----
static void tool_autofix(lv_obj_t* parent) {
  const Pal& p = pal();
  tool_header(parent, LV_SYMBOL_CHARGE, "Auto-Fix");
  lv_obj_t* body = tool_body(parent);
  if (g_app.fixSel < 0 || g_app.fixSel >= kFixRecipeCount) g_app.fixSel = 0;
  for (int i = 0; i < kFixRecipeCount; i++) {
    const FixRecipe& r = kFixRecipes[i];
    if (r.hidden) continue;
    lv_obj_t* c = ui_card(body);
    ui_label(c, r.title, F20, p.text);
    ui_wrap_label(c, r.desc, F14, p.text2);
    lv_obj_t* row = ui_row(c, 10);
    ui_button(row, LV_SYMBOL_CHARGE "  Fix it", BTN_GOLD,
              [](lv_event_t* e) { int k = (int)(intptr_t)lv_event_get_user_data(e); g_app.fixSel = k; app_autofix(k, true); },
              (void*)(intptr_t)i);
    ui_button(row, LV_SYMBOL_EYE_OPEN "  Check only", BTN_OUTLINE,
              [](lv_event_t* e) { int k = (int)(intptr_t)lv_event_get_user_data(e); g_app.fixSel = k; app_autofix(k, false); },
              (void*)(intptr_t)i);
  }
  lv_obj_t* c = ui_card(body);
  ui_wrap_label(c, "Fix it reads each module, writes ONLY the digits that are wrong (each module is backed up to SD "
                   "first), resets the modules, clears their configuration fault codes and re-reads them. Needs the "
                   "ignition ON. With your factory file in /factory the exact factory values are used.", F12, p.text2);
  if (g_app.fixReport && !kFixRecipes[g_app.fixSel].hidden) {
    lv_obj_t* r = ui_card(body);
    ui_label(r, g_app.fixSummary, F16, g_app.fixPending > 0 ? p.gold : p.text);
    ui_wrap_label(r, g_app.fixReport->c_str(), F12, p.text);
    if (g_app.lastReportPath[0])
      ui_button(r, LV_SYMBOL_FILE "  Open saved report", BTN_GHOST, [](lv_event_t*) { open_text_viewer("Auto-Fix", g_app.lastReportPath); });
  }
}

// ---- Tool: Tire pressures (probe) ----
static void tool_tpms(lv_obj_t* parent) {
  const Pal& p = pal();
  tool_header(parent, LV_SYMBOL_WIFI, "Tire Pressures (BCM)");
  lv_obj_t* body = tool_body(parent);
  lv_obj_t* c = ui_card(body);
  ui_wrap_label(c, "Reads the 4 wheel tire pressures stored in the Body Control Module (BCM 726, DIDs 2813-2816: "
                   "LF, RF, RR, LR). On the Portable (T-Embed CC1101), Tools -> TPMS Sensor System also reads live "
                   "315 / 433.92 MHz sensor packets directly over the air with no OBD link needed.", F14, p.text2);
  ui_button(c, LV_SYMBOL_REFRESH "  Read BCM tire pressures", BTN_GOLD, [](lv_event_t*) { app_tpms_probe(); });
  if (g_app.tpmsRead) {
    lv_obj_t* r = ui_card(body);
    for (int i = 0; i < 4; i++) ui_label(r, g_app.tpms[i], F16, p.text);
  }
}

// ---- Tool: Module swap assistant ----
static void swap_pick_cb(lv_event_t* e) {
  g_app.swapAddr = (uint16_t)(intptr_t)lv_event_get_user_data(e);
  g_app.swapOld.reset(); g_app.swapNew.reset();
  g_app.swapStep = 1;
  ui_refresh();
}
static const char* swap_notes(uint16_t a) {
  switch (a) {
    case 0x720: return "Cluster: the odometer is stored here - check it with Tools > Odometer (program it if the new "
                       "cluster reads differently). Some clusters need a PATS parameter reset.";
    case 0x726: return "Body module: PATS keys must be programmed again (Tools > PATS / Keys), and the tire-pressure "
                       "sensors relearned. Run a BMS reset if the battery monitor complains.";
    case 0x7E0: return "Engine computer: needs a dealer / FORScan PCM programming (VID + PATS) - restoring as-built is "
                       "not enough on its own.";
    case 0x760: return "ABS: do a steering-angle sensor calibration and check the brake bleed procedure if the unit "
                       "was replaced with the hydraulics.";
    case 0x730: return "Power steering: run the steering-angle / end-stop relearn (drive straight, full lock each way).";
    case 0x7D0: return "SYNC: after restoring, a Master Reset may be needed for the screen to pick up the configuration.";
    default:    return "After restoring, cycle the ignition and run a fault-code scan; clear any 'configuration' codes.";
  }
}
static void tool_swap(lv_obj_t* parent) {
  const Pal& p = pal();
  tool_header(parent, LV_SYMBOL_LOOP, "Module Swap Assistant");
  lv_obj_t* body = tool_body(parent);
  char t[160];
  // Step 1: pick
  lv_obj_t* c = ui_card(body);
  ui_label(c, "1. WHICH MODULE ARE YOU REPLACING?", F12, p.gold);
  lv_obj_t* grid = ui_row(c, 8);
  for (int i = 0; i < g_app.moduleCount; i++) {
    const ModuleEntry& m = g_app.modules[i];
    if (g_app.scanned && !m.present) continue;
    snprintf(t, sizeof(t), "%s %03X", m.tag, m.addr);
    ui_button(grid, t, m.addr == g_app.swapAddr ? BTN_GOLD : BTN_OUTLINE, swap_pick_cb, (void*)(intptr_t)m.addr);
  }
  if (!g_app.swapAddr) return;
  // Step 2: back up old
  c = ui_card(body);
  ui_label(c, "2. BACK UP THE OLD MODULE (still installed)", F12, p.gold);
  ui_button(c, LV_SYMBOL_DOWNLOAD "  Read + back up old module", g_app.swapOld ? BTN_OUTLINE : BTN_GOLD,
            [](lv_event_t*) { app_swap_read(true); });
  if (g_app.swapOld) {
    snprintf(t, sizeof(t), "Old: software %s, hardware %s - %d blocks saved to %s", g_app.swapOldSw, g_app.swapOldHw,
             g_app.swapOld->count, g_app.swapBackup);
    ui_wrap_label(c, t, F14, p.text);
  }
  if (!g_app.swapOld) return;
  // Step 3: swap
  c = ui_card(body);
  ui_label(c, "3. SWAP IT", F12, p.gold);
  ui_wrap_label(c, "Ignition off, disconnect the battery, swap the module, reconnect, ignition ON. Reconnect the "
                   "tablet on the Link tab if the link dropped.", F14, p.text);
  // Step 4: read new
  c = ui_card(body);
  ui_label(c, "4. READ THE NEW MODULE", F12, p.gold);
  ui_button(c, LV_SYMBOL_REFRESH "  Read new module", g_app.swapNew ? BTN_OUTLINE : BTN_GOLD,
            [](lv_event_t*) { app_swap_read(false); });
  if (g_app.swapNew) {
    snprintf(t, sizeof(t), "New: software %s, hardware %s%s", g_app.swapNewSw, g_app.swapNewHw,
             strcmp(g_app.swapNewHw, g_app.swapOldHw) ? "  (different hardware - check it's compatible)" : "  (same hardware)");
    ui_wrap_label(c, t, F14, strcmp(g_app.swapNewHw, g_app.swapOldHw) ? p.red : p.text);
  }
  if (!g_app.swapNew) return;
  // Step 5: restore
  c = ui_card(body);
  ui_label(c, "5. RESTORE THE OLD CONFIGURATION", F12, p.gold);
  ui_wrap_label(c, "Copies every as-built block with the same layout from the old module onto the new one. The new "
                   "module's own configuration is backed up first.", F14, p.text2);
  lv_obj_t* rb = ui_button(c, LV_SYMBOL_UPLOAD "  Restore configuration", BTN_GOLD, [](lv_event_t*) { app_swap_restore(); });
  ui_set_enabled(rb, !g_app.shopMode);
  // Step 6: notes
  c = ui_card(body);
  ui_label(c, "6. FINISHING UP", F12, p.gold);
  ui_wrap_label(c, swap_notes(g_app.swapAddr), F14, p.text);
}

// ---- Tool: Car Controls (learned steering-wheel / audio / climate buttons) ----
static bool s_ctrlLearnMode = false;
static void tool_controls(lv_obj_t* parent) {
  const Pal& p = pal();
  app_ctrl_load();
  lv_obj_t* head = tool_header(parent, LV_SYMBOL_AUDIO, "Car Controls");
  lv_obj_t* on = ui_button(head, g_app.ctrlEnabled ? LV_SYMBOL_OK "  Emulation ON" : LV_SYMBOL_POWER "  Turn emulation on",
                           g_app.ctrlEnabled ? BTN_GOLD : BTN_OUTLINE, [](lv_event_t*) { app_ctrl_enable(!g_app.ctrlEnabled); });
  (void)on;
  ui_button(head, s_ctrlLearnMode ? LV_SYMBOL_OK "  Done learning" : LV_SYMBOL_EDIT "  Learn buttons",
            s_ctrlLearnMode ? BTN_GOLD : BTN_GHOST, [](lv_event_t*) { s_ctrlLearnMode = !s_ctrlLearnMode; ui_refresh(); });
  ui_button(head, g_app.capturing ? LV_SYMBOL_STOP "  Stop & save" : LV_SYMBOL_DOWNLOAD "  Capture (fob/button)", g_app.capturing ? BTN_RED : BTN_GHOST, [](lv_event_t*) { app_ctrl_capture_toggle(); });
  lv_obj_t* body = tool_body(parent);
  int learned = 0;
  for (int i = 0; i < kCtrlSlotCount; i++) learned += g_app.ctrl[i].learned;
  {
    lv_obj_t* c = ui_card(body);
    char t[400];
    if (s_ctrlLearnMode)
      snprintf(t, sizeof(t), "LEARN MODE: tap a button below, keep hands off everything for 2 seconds, then press that same "
                             "button on the car 3 times when asked. Hold a learned button here to forget it. Ignition ON, "
                             "FAB dongle connected.");
    else
      snprintf(t, sizeof(t), "%d of %d buttons learned for this car. Turn emulation on, then tap a gold button to press it. "
                             "Grey buttons aren't learned yet - use Learn buttons. Comfort controls only: nothing here "
                             "steers, brakes or drives. Emulation switches itself off whenever the dongle reconnects.",
               learned, kCtrlSlotCount);
    ui_wrap_label(c, t, F14, s_ctrlLearnMode ? p.gold : p.text2);
    if (g_app.ctrlMsg[0]) ui_wrap_label(c, g_app.ctrlMsg, F12, p.text);
  }
  const char* lastGroup = "";
  lv_obj_t* row = nullptr;
  for (int i = 0; i < kCtrlSlotCount; i++) {
    const CtrlSlot& s = kCtrlSlots[i];
    if (strcmp(s.group, lastGroup)) {
      lastGroup = s.group;
      lv_obj_t* c = ui_card(body);
      ui_label(c, s.group, F16, p.gold);
      row = ui_row(c, 10);
    }
    const bool l = g_app.ctrl[i].learned;
    char t[48];
    snprintf(t, sizeof(t), "%s%s", s.label, s_ctrlLearnMode && l ? "  " LV_SYMBOL_OK : "");
    lv_obj_t* b = ui_button(row, t, s_ctrlLearnMode ? BTN_OUTLINE : (l ? BTN_GOLD : BTN_GHOST), nullptr);
    lv_obj_add_event_cb(b, [](lv_event_t* e) {   // SHORT_CLICKED so a long-press (forget) doesn't also learn
                              int i = (int)(intptr_t)lv_event_get_user_data(e);
                              if (s_ctrlLearnMode) app_ctrl_learn(i);
                              else if (g_app.ctrl[i].learned) app_ctrl_press(i);
                              else ui_toast("Not learned yet - tap Learn buttons first");
                            }, LV_EVENT_SHORT_CLICKED, (void*)(intptr_t)i);
    lv_obj_set_style_min_width(b, 150, 0);
    if (s_ctrlLearnMode && l)
      lv_obj_add_event_cb(b, [](lv_event_t* e) {
        app_ctrl_forget((int)(intptr_t)lv_event_get_user_data(e));
        ui_toast("Forgotten");
      }, LV_EVENT_LONG_PRESSED, (void*)(intptr_t)i);
  }
}

// ---- Tool: Privacy / Ford tracking (curated TCU telematics settings) ----
static bool ci_has(const char* hay, const char* needle) {
  if (!hay) return false;
  size_t nl = strlen(needle);
  for (const char* p = hay; *p; p++) if (!strncasecmp(p, needle, nl)) return true;
  return false;
}
// Reuses the standard as-built value picker (feature_cb) and the Read/Write path,
// so backup, read-back verify and restore all behave exactly like the editor.
static bool privacy_is_911(const char* title) {
  return ci_has(title, "ECALL") || ci_has(title, "eCall") || ci_has(title, "Emergency");
}
static bool privacy_is_tracking(const char* title) {
  return ci_has(title, "Telematics") || ci_has(title, "Connectivity") ||
         ci_has(title, "Data Usage") || ci_has(title, "Health Monitor") ||
         ci_has(title, "Data Monitoring") || ci_has(title, "Tracking and Blocking") ||
         ci_has(title, "Fleet Telematics");
}
static void privacy_rows(lv_obj_t* parent, bool group911) {
  const Pal& p = pal();
  const FeatVec& fs = g_db.features();
  int shown = 0;
  for (size_t i = 0; i < fs.size(); i++) {
    const AbFeature& f = fs[i];
    if (!f.title || !f.block) continue;
    bool is911 = privacy_is_911(f.title), isTrack = privacy_is_tracking(f.title);
    if (group911 ? !is911 : (is911 || !isTrack)) continue;   // 911 group: eCALL fields; data group: tracking but not eCALL
    AbBlock* b = g_app.ab.find(f.block);
    if (!b) continue;
    const char* cur = g_db.currentLabel(f, *b);
    lv_obj_t* r = ui_box(parent);
    lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_style_bg_color(r, p.surf, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(r, p.goldSoft, LV_STATE_PRESSED);
    lv_obj_set_style_radius(r, 10, 0);
    lv_obj_set_style_pad_all(r, 12, 0);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(r, 3, 0);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, feature_cb, LV_EVENT_CLICKED, (void*)(intptr_t)i);
    ui_label(r, ab_plain_title(f.title).c_str(), F16, p.text);
    char sub[96];
    snprintf(sub, sizeof(sub), "Now: %s", cur ? cur : "(custom value)");
    ui_wrap_label(r, sub, F12, p.text2);
    shown++;
  }
  if (!shown) ui_wrap_label(parent, "Nothing matched in this TCU's database.", F14, p.text2);
}
static void tool_privacy(lv_obj_t* parent) {
  const Pal& p = pal();
  tool_header(parent, LV_SYMBOL_EYE_CLOSE, "Privacy / Ford tracking");
  lv_obj_t* body = tool_body(parent);

  int tcu = -1;
  for (int i = 0; i < g_app.moduleCount; i++) if (g_app.modules[i].addr == 0x754) tcu = i;
  if (tcu < 0) {
    lv_obj_t* c = ui_card(body);
    ui_wrap_label(c, "No telematics module (TCU, 754) found. Scan the vehicle's modules first - if your car has no TCU, there's nothing uploading data to Ford.", F16, p.text);
    ui_button(c, LV_SYMBOL_REFRESH "  Scan modules", BTN_GOLD, req_cb, (void*)(intptr_t)JobKind::Scan);
    return;
  }
  const bool ready = g_app.ab.loaded && g_app.ab.addr == 0x754 && g_db.loaded() && g_db.addr() == 0x754;
  if (!ready) {
    if (g_app.selModule != tcu) app_select_module(tcu);
    lv_obj_t* c = ui_card(body);
    ui_wrap_label(c, "Read the telematics module (TCU) to see what's on. Nothing is changed until you choose a new value and write it back - and a backup is saved first.", F16, p.text);
    ui_button(c, LV_SYMBOL_DOWNLOAD "  Read the TCU", BTN_GOLD, req_cb, (void*)(intptr_t)JobKind::ReadAb);
    return;
  }

  lv_obj_t* intro = ui_card(body);
  ui_wrap_label(intro, "These are the TCU settings that control what your car reports to Ford. Tap one to see its options in plain words and pick a value. A backup is saved before any write, and you can restore it or read again to undo.", F14, p.text2);

  lv_obj_t* g1 = ui_card(body);
  ui_label(g1, "DATA & TRACKING", F14, p.gold);
  ui_wrap_label(g1, "Online telematics, data-usage uploads, health monitoring and stolen-vehicle tracking.", F12, p.text2);
  privacy_rows(g1, false);

  lv_obj_t* g2 = ui_card(body);
  ui_label(g2, "911 ASSIST / EMERGENCY (eCALL)", F14, p.gold);
  ui_wrap_label(g2, "Automatic crash emergency calling. Kept separate so you can leave it ON. Note: on this module eCALL can share a field with tracking/blocking - the value list shows each combination, so pick the one that keeps 911 on if you want it.", F12, lv_palette_main(LV_PALETTE_RED));
  privacy_rows(g2, true);

  lv_obj_t* act = ui_card(body);
  int dirty = g_app.ab.dirtyCount();
  char st[64];
  snprintf(st, sizeof(st), dirty ? "%d change(s) ready to write" : "No changes yet", dirty);
  ui_label(act, st, F14, dirty ? p.gold : p.text2);
  lv_obj_t* row = ui_row(act, 12);
  if (dirty) ui_button(row, LV_SYMBOL_UPLOAD "  Back up & write to TCU", BTN_GOLD, req_cb, (void*)(intptr_t)JobKind::WriteAb);
  ui_button(row, LV_SYMBOL_DOWNLOAD "  Read again (undo)", BTN_OUTLINE, req_cb, (void*)(intptr_t)JobKind::ReadAb);
}
