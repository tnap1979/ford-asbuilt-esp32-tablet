// Auto-rotation and sleep/wake from the ADXL345.
//
// Rotation: gravity along the screen's X/Y axes picks one of four orientations.
// Lying flat (gravity mostly through the screen) keeps the current one, and a
// new orientation has to be held for ROTATE_HOLD_MS before the UI turns.
//
// Sleep: when neither motion nor touch has been seen for the configured time,
// the backlight is switched off and LVGL stops drawing. Movement or a touch
// wakes it. Sleep is held off while a vehicle job is running.
#include "../app/app.h"
#include "../ui/ui.h"
#include "board.h"
#include "hal.h"
#include "lvgl.h"
#include <Arduino.h>
#include <math.h>

static bool s_haveAdxl = false;
static bool s_asleep = false;
static int s_inhibit = 0;
static uint32_t s_lastActivity = 0;
static uint32_t s_lastPoll = 0;
static float s_lpx = 0, s_lpy = 0, s_lpz = 0;  // slow average = gravity
static bool s_lpInit = false;
static int s_candidate = -1;
static uint32_t s_candidateSince = 0;
static bool s_swallow = false;

void motion_begin() {
  s_haveAdxl = adxl_begin();
  s_lastActivity = millis();
  Serial.printf("[motion] ADXL345 %s\n", s_haveAdxl ? "found" : "NOT found - auto-rotate off, sleep uses touch only");
}

bool motion_asleep() { return s_asleep; }
void motion_inhibit_sleep(bool on) {
  s_inhibit += on ? 1 : -1;
  if (s_inhibit < 0) s_inhibit = 0;
  s_lastActivity = millis();
}
void motion_note_activity() { s_lastActivity = millis(); }
bool motion_swallow_touch() { return s_swallow; }

static void wake() {
  if (!s_asleep) return;
  s_asleep = false;
  s_lastActivity = millis();
  lv_obj_invalidate(lv_scr_act());
  display_backlight(true);
  Serial.println("[motion] wake");
}

static void sleep_now() {
  s_asleep = true;
  display_backlight(false);
  Serial.println("[motion] sleep");
}

// 0..3 quarter turns, or -1 when the tablet is too flat to tell
static int orientation_from(float gx, float gy, float gz) {
#if ADXL_SWAP_XY
  float t = gx; gx = gy; gy = t;
#endif
#if ADXL_INVERT_X
  gx = -gx;
#endif
#if ADXL_INVERT_Y
  gy = -gy;
#endif
  float ax = fabsf(gx), ay = fabsf(gy);
  if (fabsf(gz) > 0.80f || (ax < 0.45f && ay < 0.45f)) return -1;
  // An axis that points up reads about +1 g.
  if (ay > ax * 1.6f) return gy > 0 ? 0 : 2;  // screen top up = normal landscape, else upside down
  if (ax > ay * 1.6f) return gx > 0 ? 1 : 3;  // right edge up / left edge up (flip ADXL_INVERT_X if reversed)
  return -1;  // near a diagonal: wait
}

void motion_poll() {
  uint32_t now = millis();
  if (now - s_lastPoll < (s_asleep ? 100u : 50u)) return;
  s_lastPoll = now;

  float gx, gy, gz;
  if (s_haveAdxl && adxl_read(gx, gy, gz)) {
    if (!s_lpInit) { s_lpx = gx; s_lpy = gy; s_lpz = gz; s_lpInit = true; }
    bool moved = fabsf(gx - s_lpx) > MOTION_THRESHOLD_G || fabsf(gy - s_lpy) > MOTION_THRESHOLD_G || fabsf(gz - s_lpz) > MOTION_THRESHOLD_G;
    s_lpx += (gx - s_lpx) * 0.2f;
    s_lpy += (gy - s_lpy) * 0.2f;
    s_lpz += (gz - s_lpz) * 0.2f;
    if (moved) {
      s_lastActivity = now;
      wake();
    }
    if (!s_asleep && g_app.set.autoRotate) {
      int o = orientation_from(s_lpx, s_lpy, s_lpz);
      if (o < 0 || o == g_app.set.rotation) {
        s_candidate = -1;
      } else if (o != s_candidate) {
        s_candidate = o;
        s_candidateSince = now;
      } else if (now - s_candidateSince >= ROTATE_HOLD_MS) {
        g_app.set.rotation = (uint8_t)o;
        s_candidate = -1;
        display_set_rotation(g_app.set.rotation);
        ui_rebuild();
      }
    }
  }

  if (s_asleep) {
    int16_t x, y;
    if (touch_read(x, y)) {  // LVGL is paused while asleep, so poll the touch panel here
      s_swallow = true;
      wake();
    }
  } else {
    if (s_swallow) {
      int16_t x, y;
      if (!touch_read(x, y)) s_swallow = false;
    }
    uint32_t limit = (uint32_t)g_app.set.sleepSec * 1000u;
    if (limit && s_inhibit == 0 && now - s_lastActivity > limit) sleep_now();
  }
}
