#include "fab_log.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace {

constexpr size_t kSlot = 128;  // bytes per line (incl. prefix + NUL)

char*   g_buf = nullptr;       // caller-provided storage, carved into slots
size_t  g_slots = 0;           // number of line slots
size_t  g_head = 0;            // next slot to write (ring)
size_t  g_held = 0;            // slots currently in use (<= g_slots)
std::atomic<size_t> g_total{0};
std::atomic<int>    g_marks{0};
std::mutex g_mu;

uint32_t uptime_ms() {
  using namespace std::chrono;
  static const steady_clock::time_point t0 = steady_clock::now();
  return (uint32_t)duration_cast<milliseconds>(steady_clock::now() - t0).count();
}

char lvl_char(LogLvl l) {
  switch (l) {
    case LogLvl::Info: return 'I';
    case LogLvl::Warn: return 'W';
    case LogLvl::Err:  return 'E';
    case LogLvl::Mark: return '*';
  }
  return '?';
}

char* slot(size_t i) { return g_buf + (i % g_slots) * kSlot; }

}  // namespace

void fab_log_init(void* storage, size_t bytes) {
  std::lock_guard<std::mutex> lk(g_mu);
  g_buf   = static_cast<char*>(storage);
  g_slots = g_buf ? (bytes / kSlot) : 0;
  g_head = 0;
  g_held = 0;
  g_total.store(0);
  g_marks.store(0);
}

bool fab_log_ready() { return g_buf != nullptr && g_slots > 0; }

static void (*g_mirror)(const char*) = nullptr;
void fab_log_set_mirror(void (*fn)(const char* line)) { g_mirror = fn; }

void fab_logv(LogLvl lvl, const char* tag, const char* fmt, va_list ap) {
  if (!fab_log_ready()) return;

  // Format the message body first (bounded), then the full line with a prefix.
  char body[kSlot];
  if (fmt) {
    vsnprintf(body, sizeof(body), fmt, ap);
  } else {
    body[0] = '\0';
  }

  uint32_t ms = uptime_ms();
  unsigned s  = ms / 1000u, mm = s / 60u, ss = s % 60u, mmm = ms % 1000u;

  std::lock_guard<std::mutex> lk(g_mu);
  if (!g_buf || g_slots == 0) return;
  char* dst = slot(g_head);
  // [+MM:SS.mmm] L tag: message  — a long tag+message is deliberately truncated to the slot.
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
#endif
  snprintf(dst, kSlot, "[+%02u:%02u.%03u] %c %s: %s",
           mm, ss, mmm, lvl_char(lvl), tag ? tag : "-", body);
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
  if (g_mirror) g_mirror(dst);
  g_head = (g_head + 1) % g_slots;
  if (g_held < g_slots) g_held++;
  g_total.fetch_add(1);
}

void fab_log(LogLvl lvl, const char* tag, const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  fab_logv(lvl, tag, fmt, ap);
  va_end(ap);
}

int fab_log_mark(const char* note) {
  int n = g_marks.fetch_add(1) + 1;
  fab_log(LogLvl::Mark, "MARK", "#%d %s", n, note && *note ? note : "(marked)");
  return n;
}

size_t fab_log_dump(char* out, size_t cap) {
  if (!out || cap == 0) return 0;
  out[0] = '\0';
  std::lock_guard<std::mutex> lk(g_mu);
  if (!g_buf || g_held == 0) return 0;
  size_t start = (g_head + g_slots - g_held) % g_slots;  // oldest
  size_t w = 0;
  for (size_t i = 0; i < g_held; i++) {
    const char* line = slot(start + i);
    size_t len = strlen(line);
    if (w + len + 1 >= cap) break;          // leave room for '\n' and NUL
    memcpy(out + w, line, len); w += len;
    out[w++] = '\n';
  }
  out[w] = '\0';
  return w;
}

int fab_log_each_recent(int maxLines, void (*fn)(const char*, void*), void* ud) {
  if (!fn || maxLines <= 0) return 0;
  std::lock_guard<std::mutex> lk(g_mu);
  if (!g_buf || g_held == 0) return 0;
  int want = (size_t)maxLines < g_held ? maxLines : (int)g_held;
  int shown = 0;
  for (int i = 0; i < want; i++) {
    size_t idx = (g_head + g_slots - 1 - (size_t)i) % g_slots;  // newest-first
    fn(slot(idx), ud);
    shown++;
  }
  return shown;
}

size_t fab_log_total() { return g_total.load(); }

size_t fab_log_held() {
  std::lock_guard<std::mutex> lk(g_mu);
  return g_held;
}

void fab_log_clear() {
  std::lock_guard<std::mutex> lk(g_mu);
  g_head = 0;
  g_held = 0;
}
