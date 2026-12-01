#pragma once
#include "../app/app.h"
#include "lvgl.h"
#include "ui.h"

struct Pal {
  lv_color_t bg, surf, surf2, text, text2, border, gold, goldSoft, red, redSoft, onGold;
};
const Pal& pal();

// Theme registry (defined in ui_core.cpp).
int ui_theme_count();
const char* ui_theme_name(int i);
const char* ui_theme_group(int i);
bool ui_theme_dark(int i);
Pal ui_theme_pal(int i);
void ui_open_theme_picker();
bool ui_theme_add_json(const char* json);   // register an SD theme from JSON text
void ui_themes_clear_sd();

// Two-stage boot sequence (logo -> animated splash). Blocks ~3 s, pumping LVGL.
void ui_boot_sequence();
void ui_boot_draw_logo();            // stage 1, static (for capture)
void ui_boot_draw_splash(int sweepPct);  // stage 2 at a given needle position

#define F12 (&lv_font_montserrat_12)
#define F14 (&lv_font_montserrat_14)
#define F16 (&lv_font_montserrat_16)
#define F20 (&lv_font_montserrat_20)
#define F24 (&lv_font_montserrat_24)
#define F28 (&lv_font_montserrat_28)

enum BtnKind { BTN_GOLD, BTN_OUTLINE, BTN_RED, BTN_GHOST };

bool ui_landscape();
lv_obj_t* ui_box(lv_obj_t* parent);                 // invisible, non-scrolling container
lv_obj_t* ui_row(lv_obj_t* parent, int gap = 10);   // flex row, wraps, content height
lv_obj_t* ui_col(lv_obj_t* parent, int gap = 8);    // flex column, full width, content height
lv_obj_t* ui_card(lv_obj_t* parent);
lv_obj_t* ui_label(lv_obj_t* parent, const char* text, const lv_font_t* font, lv_color_t color);
lv_obj_t* ui_wrap_label(lv_obj_t* parent, const char* text, const lv_font_t* font, lv_color_t color);
lv_obj_t* ui_button(lv_obj_t* parent, const char* text, BtnKind kind, lv_event_cb_t cb, void* user = nullptr);
lv_obj_t* ui_chip(lv_obj_t* parent, const char* text, lv_color_t bg, lv_color_t fg);
void ui_set_enabled(lv_obj_t* btn, bool enabled);

// Modals (live on the top layer)
lv_obj_t* ui_modal_open(const char* title, bool fullScreen);  // returns the body column
void ui_modal_close();
typedef void (*TextDoneFn)(const char* text, void* ctx);
typedef void (*TextLiveFn)(const char* text, lv_obj_t* statusLabel, void* ctx);
void ui_text_modal(const char* title, const char* initial, int maxLen, const char* accepted, bool upper,
                   bool password, TextLiveFn live, TextDoneFn done, void* ctx);
void ui_hex_modal(const char* title, const char* initial, int digits, TextLiveFn live, TextDoneFn done, void* ctx);

// Pages
void page_vehicle(lv_obj_t* parent);
void page_modules(lv_obj_t* parent);
void page_asbuilt(lv_obj_t* parent);
void page_dtc(lv_obj_t* parent);
void page_tools(lv_obj_t* parent);
void ui_live_reset();   // null the live-gauge label pointers (called at the start of ui_rebuild)
void page_link(lv_obj_t* parent);
void page_settings(lv_obj_t* parent);
void page_setup(lv_obj_t* parent);
void ui_goto(Page p);

// Extra platform hook used by the restore dialog: newline-separated backup file
// paths for a module address (newest first). Returns the count.
int plat_list_backups(uint16_t addr, char* out, size_t cap);
