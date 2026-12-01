// Offline vehicle catalogue: models, year ranges, electrical architecture and
// the Ford module directory. Used for manual selection and to pre-fill a VIN.
#pragma once
#include <stdint.h>
#include <stddef.h>

enum class Arch : uint8_t {
  Unknown,
  Legacy,   // pre-gateway: HS-CAN on OBD pins 6/14, MS-CAN on pins 3/11
  Cgea12,   // CGEA 1.2: HS-CAN 6/14 + MS-CAN 3/11, no gateway
  Cgea13,   // CGEA 1.3 / C2: gateway module, every module reachable on pins 6/14
  Fnv2,     // FNV2/FNV3: gateway, most configuration writes need security access
};
const char* arch_name(Arch a);
const char* arch_note(Arch a);

struct ModelDef {
  const char* make;
  const char* model;
  uint16_t yearFrom, yearTo;
  Arch arch;          // best estimate; the module scan is the ground truth
  const char* vds;    // VIN positions 5-6 prefixes that suggest this model ("P0,P1"), may be ""
  const char* trims;  // newline separated
};
extern const ModelDef kModels[];
extern const int kModelCount;

struct VehicleId {
  char make[16] = "";
  char model[28] = "";
  uint16_t year = 0;
  char trim[28] = "";
  Arch arch = Arch::Unknown;
  bool modelGuessed = false;  // model came from the VIN prefix table, not confirmed
};

// Fills make/year from the VIN and suggests a model line when the prefix is known.
bool vehicle_from_vin(const char* vin, VehicleId& out);
// Catalogue row for make/model/year, or nullptr.
const ModelDef* vehicle_find(const char* make, const char* model, uint16_t year);
// Builds newline-separated option lists for the manual pickers. Return item count.
int vehicle_list_makes(char* out, size_t cap);
int vehicle_list_models(const char* make, char* out, size_t cap);
int vehicle_list_years(const char* make, const char* model, char* out, size_t cap);
int vehicle_list_trims(const char* make, const char* model, uint16_t year, char* out, size_t cap);

struct ModuleDef {
  uint16_t addr;
  const char* tag;
  const char* name;
  bool critical;  // safety / powertrain: writes need Expert mode
};
extern const ModuleDef kModuleDefs[];
extern const int kModuleDefCount;
const ModuleDef* module_find(uint16_t addr);
