// Two-stage boot sequence, drawn with LVGL primitives (no image assets; crisp at
// any size/rotation):
//   Stage 1 (~1.3 s): "The TinkerHaus" - an original mark (a house roofline with
//                     a wrench support over a circuit trace). Tech/tinker, simple.
//   Stage 2 (~2.0 s): performance splash - a tachometer needle sweeps to redline
//                     and back while "AsBuilt Data Editor" sits under the title.
//                     Motorsport styling, no marque logos.
// The drawing is split out so the host simulator can capture still frames; the
// device runs ui_boot_sequence() which animates them. Timing uses the portable
// clock (fab_millis/fab_delay_ms), so it advances on real hardware; LVGL's own
// tick drives the needle animation on device.
#include "ui_internal.h"
#include "fab_platform.h"

static lv_obj_t* s_arc = nullptr;
static lv_obj_t* s_needle = nullptr;
static lv_color_t s_needleBuf[6 * 90];
static lv_img_dsc_t s_needleDsc;

// --- original wrench/house mark for "The TinkerHaus" ------------------------
void ui_boot_draw_logo() {
  const Pal& p = pal();
  lv_obj_t* scr = lv_scr_act();
  lv_obj_clean(scr);
  lv_obj_set_style_bg_color(scr, p.bg, 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_opa(scr, LV_OPA_COVER, 0);

  lv_obj_t* wrap = ui_box(scr);
  lv_obj_set_size(wrap, 200, 170);
  lv_obj_align(wrap, LV_ALIGN_CENTER, 0, -30);

  // House outline: roof peak + walls.
  static lv_point_t house[] = {{6, 92}, {6, 44}, {70, 6}, {134, 44}, {134, 92}, {6, 92}, {6, 44}};
  lv_obj_t* h = lv_line_create(wrap);
  lv_line_set_points(h, house, 7);
  lv_obj_set_style_line_width(h, 6, 0);
  lv_obj_set_style_line_color(h, p.text, 0);
  lv_obj_set_style_line_rounded(h, true, 0);
  lv_obj_center(h);

  // Wrench support: shaft + open-end head rising through the roof.
  lv_obj_t* shaft = ui_box(wrap);
  lv_obj_set_size(shaft, 12, 58);
  lv_obj_set_style_bg_color(shaft, p.gold, 0);
  lv_obj_set_style_bg_opa(shaft, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(shaft, 3, 0);
  lv_obj_align_to(shaft, h, LV_ALIGN_CENTER, 0, 10);
  lv_obj_t* head = ui_box(wrap);
  lv_obj_set_size(head, 28, 24);
  lv_obj_set_style_radius(head, 8, 0);
  lv_obj_set_style_bg_opa(head, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(head, 6, 0);
  lv_obj_set_style_border_color(head, p.gold, 0);
  lv_obj_align_to(head, shaft, LV_ALIGN_TOP_MID, 0, -16);
  lv_obj_t* notch = ui_box(wrap);  // open-end gap
  lv_obj_set_size(notch, 10, 8);
  lv_obj_set_style_bg_color(notch, p.bg, 0);
  lv_obj_set_style_bg_opa(notch, LV_OPA_COVER, 0);
  lv_obj_align_to(notch, head, LV_ALIGN_TOP_MID, 0, -3);

  // Circuit trace + node (the "tinker" nod).
  lv_obj_t* node = ui_box(wrap);
  lv_obj_set_size(node, 12, 12);
  lv_obj_set_style_radius(node, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(node, p.gold, 0);
  lv_obj_set_style_bg_opa(node, LV_OPA_COVER, 0);
  lv_obj_align_to(node, h, LV_ALIGN_BOTTOM_LEFT, 92, 20);
  lv_obj_t* trace = ui_box(wrap);
  lv_obj_set_size(trace, 74, 4);
  lv_obj_set_style_bg_color(trace, p.text2, 0);
  lv_obj_set_style_bg_opa(trace, LV_OPA_COVER, 0);
  lv_obj_align_to(trace, node, LV_ALIGN_LEFT_MID, -72, 0);

  lv_obj_t* name = ui_label(scr, "THE TINKERHAUS", F28, p.text);
  lv_obj_set_style_text_letter_space(name, 4, 0);
  lv_obj_align(name, LV_ALIGN_CENTER, 0, 78);
  lv_obj_t* tag = ui_label(scr, "build  .  tinker  .  tune", F14, p.text2);
  lv_obj_set_style_text_letter_space(tag, 2, 0);
  lv_obj_align(tag, LV_ALIGN_CENTER, 0, 110);
}

// --- performance splash; sweepPct 0..100 positions the needle ---------------
void ui_boot_draw_splash(int sweepPct) {
  const Pal& p = pal();
  lv_obj_t* scr = lv_scr_act();
  lv_obj_clean(scr);
  lv_obj_set_style_bg_color(scr, lv_color_hex(0x0d0d10), 0);  // splash always dark for contrast
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_set_style_opa(scr, LV_OPA_COVER, 0);

  s_arc = lv_arc_create(scr);
  lv_obj_set_size(s_arc, 206, 206);
  lv_arc_set_rotation(s_arc, 135);
  lv_arc_set_bg_angles(s_arc, 0, 270);
  lv_arc_set_range(s_arc, 0, 100);
  lv_arc_set_value(s_arc, sweepPct);
  lv_obj_remove_style(s_arc, NULL, LV_PART_KNOB);
  lv_obj_clear_flag(s_arc, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_width(s_arc, 9, LV_PART_MAIN);
  lv_obj_set_style_arc_color(s_arc, lv_color_hex(0x2a2a30), LV_PART_MAIN);
  lv_obj_set_style_arc_width(s_arc, 9, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(s_arc, p.gold, LV_PART_INDICATOR);
  lv_obj_align(s_arc, LV_ALIGN_CENTER, 0, -26);

  // needle as a rotatable thin bar
  for (int i = 0; i < 6 * 90; i++) s_needleBuf[i] = p.red;
  s_needleDsc.header.always_zero = 0;
  s_needleDsc.header.w = 6;
  s_needleDsc.header.h = 90;
  s_needleDsc.header.cf = LV_IMG_CF_TRUE_COLOR;
  s_needleDsc.data_size = sizeof(s_needleBuf);
  s_needleDsc.data = (const uint8_t*)s_needleBuf;
  s_needle = lv_img_create(scr);
  lv_img_set_src(s_needle, &s_needleDsc);
  lv_img_set_pivot(s_needle, 3, 86);
  lv_img_set_angle(s_needle, (int16_t)(-1350 + sweepPct * 2700 / 100));
  // Align so the PIVOT (image y=86), not the image centre (y=45), sits on the dial hub.
  // Offset the image up by (86 - 90/2) = 41 px; otherwise the needle rotates around a point
  // 41 px below the centre dot.
  lv_obj_align_to(s_needle, s_arc, LV_ALIGN_CENTER, 0, -41);

  lv_obj_t* hub = ui_box(scr);
  lv_obj_set_size(hub, 20, 20);
  lv_obj_set_style_radius(hub, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(hub, p.gold, 0);
  lv_obj_set_style_bg_opa(hub, LV_OPA_COVER, 0);
  lv_obj_align_to(hub, s_arc, LV_ALIGN_CENTER, 0, 0);

  lv_obj_t* main = ui_label(scr, "FORD PERFORMANCE", F28, lv_color_white());
  lv_obj_set_style_text_letter_space(main, 3, 0);
  lv_obj_align(main, LV_ALIGN_BOTTOM_MID, 0, -70);
  lv_obj_t* sub = ui_label(scr, "AsBuilt Data Editor", F20, p.gold);
  lv_obj_align(sub, LV_ALIGN_BOTTOM_MID, 0, -38);
  lv_obj_t* by = ui_label(scr, "by The TinkerHaus", F12, lv_color_hex(0x8b8b92));
  lv_obj_align(by, LV_ALIGN_BOTTOM_MID, 0, -14);

  // Build number, top-right corner -- confirms at a glance which firmware is actually running.
  char bld[24];
  snprintf(bld, sizeof(bld), "build %d", (int)FW_BUILD);
  lv_obj_t* bv = ui_label(scr, bld, F14, p.gold);
  lv_obj_align(bv, LV_ALIGN_TOP_RIGHT, -16, 12);
}

static void pump(uint32_t ms) {
  uint32_t t0 = fab_millis();
  do { lv_timer_handler(); fab_delay_ms(5); } while (fab_millis() - t0 < ms);
}
static void sweep_cb(void* a, int32_t v) {
  lv_arc_set_value((lv_obj_t*)a, v);
  lv_img_set_angle(s_needle, (int16_t)(-1350 + v * 2700 / 100));
}

void ui_boot_sequence() {
  ui_boot_draw_logo();
  pump(1800);                       // logo ~0.5s longer
  ui_boot_draw_splash(0);
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, s_arc);
  lv_anim_set_exec_cb(&a, sweep_cb);
  lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
  lv_anim_set_values(&a, 0, 100);
  lv_anim_set_time(&a, 1050);       // slower sweep up
  lv_anim_start(&a);
  pump(1200);
  lv_anim_set_values(&a, 100, 12);
  lv_anim_set_time(&a, 850);        // slower settle
  lv_anim_start(&a);
  pump(1150);                       // splash ~0.5s longer overall
  lv_obj_clean(lv_scr_act());
}
