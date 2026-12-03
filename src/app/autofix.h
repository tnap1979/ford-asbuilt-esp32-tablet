// One-tap "Auto-Fix" recipes: known-bad as-built settings that break a feature, and the
// exact digits that put it right. The tablet reads the modules, checks every rule, shows
// what is wrong in plain English, backs up, writes only the digits that need changing,
// resets the modules, clears the configuration fault codes and re-checks.
#pragma once
#include <stdint.h>
#include <string>
#include <vector>
#include "asbuilt.h"

enum FixSrc : uint8_t {
  FIX_FIXED = 0,            // (cur & ~mask) | (val & mask)
  FIX_FACTORY_ELSE_FIXED,   // factory digit (from <VIN>.ab) under mask if known, else FIX_FIXED
  FIX_FACTORY_ONLY,         // factory digit under mask; skipped when there is no factory file
  FIX_FACTORY_MODULE,       // whole module: every line that differs from the factory file is restored
  FIX_SAVED_ELSE_FIXED,     // the value remembered by the paired "off" recipe (saveKey), else FIX_FIXED
};
enum FixCond : uint8_t {
  FIX_ALWAYS = 0,
  FIX_IF_PRESENT,           // only when module condAddr answered the scan
  FIX_IF_MODERN_CLUSTER,    // only on 2018+ digital-cluster software (J-year or later strategy)
};

struct FixRule {
  uint16_t addr;
  uint8_t block, line, nib;  // 1-based block/line, 0-based digit within the line
  uint8_t mask, val;         // which bits of that digit, and their correct value
  uint8_t src, cond;
  uint16_t condAddr;
  const char* what;          // plain English for the correct state
};

struct FixRecipe {
  const char* title;
  const char* desc;
  const FixRule* rules;
  int count;
  const uint16_t* dtcAddrs;  // modules whose fault codes are reported (and cleared after a fix)
  int dtcCount;
  const char* saveKey = nullptr;  // "off" recipe: remember the digits it changes under this key;
                                  // "on" recipe (FIX_SAVED_ELSE_FIXED): put them back
  bool hidden = false;            // not listed on the Auto-Fix page (has its own tool page)
};

struct FixCtx {
  bool modernCluster = false;
  // Remembered digits for saveKey recipes: "720-04-01.2" -> old value (0-15).
  std::vector<std::pair<std::string, uint8_t>>* saved = nullptr;    // read (on)
  std::vector<std::pair<std::string, uint8_t>>* saveOut = nullptr;  // written (off)
  bool (*present)(uint16_t addr, void* user) = nullptr;
  void* user = nullptr;
};

extern const FixRecipe kFixRecipes[];
extern const int kFixRecipeCount;

// Distinct module addresses a recipe touches, in rule order.
std::vector<uint16_t> autofix_modules(const FixRecipe& r);

// Checks every rule of `r` that targets `addr` against `live` (as read from the car) and
// edits `live` in memory to the correct values. `fact` is the factory module (or null).
// Appends one plain-English finding per change. Returns the number of changes made.
int autofix_eval(const FixRecipe& r, uint16_t addr, AbModule& live, const AbModule* fact,
                 const FixCtx& ctx, std::vector<std::string>& findings);

// True for cluster strategy part numbers of the 2018+ digital-cluster generation
// (year letter J or later: JS7T, KS7T, LS7T, LP5T, LJ6T...).
bool autofix_modern_cluster(const char* f188);
int autofix_find(const char* title);   // index into kFixRecipes, -1 if none
// Remembered-digit file: one "key=value" per line.
std::string autofix_saved_serialize(const std::vector<std::pair<std::string, uint8_t>>& v);
void autofix_saved_parse(const char* text, std::vector<std::pair<std::string, uint8_t>>& v);

// ---- Factory restore (all modules) ------------------------------------------------------
// Plan for one module: compares what the car holds with the factory file.
struct FrModule {
  uint16_t addr = 0;
  const char* tag = "";
  const char* name = "";
  bool present = false;     // answered on the bus
  bool readOk = false;
  bool layoutOk = false;    // every factory block exists on the module with the same length
  int lines = 0;            // factory lines compared
  int diff = 0;             // lines that differ
  bool include = false;     // will be restored
  bool forceable = false;   // skipped by default but the user may include it
  std::string reason;       // why skipped / what will happen
};

// The VIN inside a Ford .ab file (<VIN>...</VIN>). Returns false if there is none.
bool ab_xml_vin(const char* xml, char vin[18]);
// Fills layoutOk/lines/diff and decides include/reason. `critical` modules need `expert`.
void factory_plan_module(const AbModule& live, const AbModule& fact, bool critical, bool expert, FrModule& out);
// Copies every factory line into `live` (only blocks/lines that exist with the same layout).
// Returns lines changed.
int factory_apply(AbModule& live, const AbModule& fact);
