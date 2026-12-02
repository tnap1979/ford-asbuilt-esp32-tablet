// Whole-vehicle reports (tablet build 1040):
//   - Factory comparison: every module's live as-built vs the factory .ab for this VIN,
//     each difference decoded to plain English from the CyanLabs feature databases.
//   - Health report: all modules' part numbers, fault codes, as-built backups, odometer
//     agreement across modules and battery state, saved to SD as one readable report.
//   - Fault-code history: every scan appended to /dtc/history.csv with a timestamp.
// Portable (worker-thread) code: talks UDS through IUdsTransport and files through plat_*.
#pragma once
#include "asbuilt.h"
#include "fabdb.h"
#include <memory>
#include <string>
#include <vector>

struct DiffLine {
  uint16_t addr;
  uint8_t block, line;
  uint8_t live[AB_LINE_BYTES], fact[AB_LINE_BYTES];
  uint8_t len;
  std::string meaning;        // decoded features that differ ("" if not in the database)
};

struct DiffModule {
  uint16_t addr;
  const char* tag;
  const char* name;
  bool readOk = false;        // live read worked
  int lines = 0;              // lines compared
  std::shared_ptr<AbModule> live;   // as read (for revert)
  std::shared_ptr<AbModule> fact;   // factory, parsed from the .ab
};

struct DiffResult {
  bool ok = false;
  std::string error;
  std::string factoryFile;
  std::vector<DiffModule> modules;
  std::vector<DiffLine> lines;
  std::string reportPath;     // text report saved on SD ("" if not saved)
};

typedef void (*ReportProgress)(int pct, const char* text);

// Locate the factory .ab for `vin` on SD (/factory/<VIN>.ab, /asbuilt/<VIN>.ab, any
// *.ab containing the VIN). Returns "" if none.
std::string report_find_factory(const char* vin);

void report_factory_diff(IUdsTransport& t, const char* vin, uint16_t year, const AbDbIndexRow* dbRows,
                         int dbCount, ReportProgress prog, DiffResult& out);

struct HealthResult {
  bool ok = false;
  std::string error;
  std::string reportPath;
  int modules = 0, faults = 0, backups = 0;
  bool odoAgree = true;
  std::string summary;        // one-line summary for the toast / card
};
// `batteryNote` is filled by the caller from the dongle status ("12.6 V, OBD supply").
void report_health(IUdsTransport& t, const char* vin, const char* vehicle, const char* batteryNote,
                   ReportProgress prog, HealthResult& out);

// Append one scan's fault codes to /dtc/history.csv.
void report_history_append(const char* vin, uint16_t addr, const char* tag, const char* code, uint8_t status,
                           const char* desc);
