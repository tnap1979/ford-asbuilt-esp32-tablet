// LVGL heap. On the tablet, widgets live in PSRAM so the internal heap stays free
// for WiFi and Bluetooth; on a PC this is plain malloc.
#pragma once
#include <stdlib.h>
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
static inline void* fab_lv_malloc(size_t n) { return heap_caps_malloc_prefer(n, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_8BIT); }
static inline void* fab_lv_realloc(void* p, size_t n) { return heap_caps_realloc_prefer(p, n, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, MALLOC_CAP_8BIT); }
static inline void fab_lv_free(void* p) { heap_caps_free(p); }
#else
static inline void* fab_lv_malloc(size_t n) { return malloc(n); }
static inline void* fab_lv_realloc(void* p, size_t n) { return realloc(p, n); }
static inline void fab_lv_free(void* p) { free(p); }
#endif
