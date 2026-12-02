// In-RAM ring-buffer diagnostic logger.
//
// Always-on: captures toasts, page navigation, job + link activity and user
// "marks" into a fixed ring of recent lines, so a tester can walk the menus,
// hit bugs, and then pull the whole trail afterwards instead of writing issues
// down by hand. Retrieve it three ways:
//   - GET /log on the tablet's web server (plaintext, grab from any browser)
//   - Settings/Tools -> Diagnostics -> Save to SD
//   - the on-screen Diagnostics viewer
//
// Portable on purpose (std::chrono + std::mutex, no Arduino/FreeRTOS) so the
// same code links in the PC simulator. The backing store is caller-provided so
// the tablet can place it in PSRAM; until fab_log_init() is called, logging is a
// safe no-op (the simulator simply never inits it).
#pragma once
#include <cstdarg>
#include <cstddef>
#include <cstdint>

enum class LogLvl : uint8_t { Info = 0, Warn = 1, Err = 2, Mark = 3 };

// Give the logger its backing store once at startup (e.g. a PSRAM block). The
// buffer is divided into fixed-size line slots; bigger buffer = more history.
void   fab_log_init(void* storage, size_t bytes);
bool   fab_log_ready();

// Optional mirror: called (under the log lock) with every finished line. The tablet uses
// it to copy recent lines into RTC memory that survives a crash/watchdog reset.
void   fab_log_set_mirror(void (*fn)(const char* line));

// Append one formatted line. Thread-safe. No-op until fab_log_init().
void   fab_log(LogLvl lvl, const char* tag, const char* fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 3, 4)))
#endif
    ;
void   fab_logv(LogLvl lvl, const char* tag, const char* fmt, va_list ap);

// Insert a user marker (e.g. "the tester just saw a bug"). Returns its number.
int    fab_log_mark(const char* note);

// Serialise the whole buffer oldest->newest into out (NUL-terminated, truncated
// to cap). Returns bytes written excluding the NUL.
size_t fab_log_dump(char* out, size_t cap);

// Visit up to `maxLines` lines newest-first, for an on-screen viewer. Returns
// the number visited.
int    fab_log_each_recent(int maxLines, void (*fn)(const char* line, void* ud), void* ud);

size_t fab_log_total();   // total lines ever appended (monotonic)
size_t fab_log_held();    // lines currently retained in the ring
void   fab_log_clear();

#define LOGI(tag, ...) fab_log(LogLvl::Info, tag, __VA_ARGS__)
#define LOGW(tag, ...) fab_log(LogLvl::Warn, tag, __VA_ARGS__)
#define LOGE(tag, ...) fab_log(LogLvl::Err,  tag, __VA_ARGS__)
