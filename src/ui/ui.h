// LVGL 8.4 user interface. Portable: runs on the tablet and in the host simulator.
#pragma once
void ui_init();      // after lv_init(), display/indev registration and app_init()
void ui_rebuild();   // rebuild everything (rotation or theme changed)
// ui_refresh / ui_busy_changed / ui_toast are declared in app/app.h
