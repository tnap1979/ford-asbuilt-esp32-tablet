#include "vehicle_db.h"
#include "vin.h"
#include <stdio.h>
#include <string.h>

const char* arch_name(Arch a) {
  switch (a) {
    case Arch::Legacy: return "Legacy HS/MS CAN";
    case Arch::Cgea12: return "CGEA 1.2";
    case Arch::Cgea13: return "CGEA 1.3";
    case Arch::Fnv2: return "FNV2";
    default: return "Unknown";
  }
}
const char* arch_note(Arch a) {
  switch (a) {
    case Arch::Legacy:
    case Arch::Cgea12: return "Body modules sit on MS-CAN (OBD pins 3/11, 125 kbit/s). HS-CAN on pins 6/14 reaches powertrain, ABS and cluster only.";
    case Arch::Cgea13: return "Gateway vehicle: all modules are reachable on HS-CAN, OBD pins 6/14, 500 kbit/s.";
    case Arch::Fnv2: return "Gateway vehicle. Many modules refuse configuration writes without security access, which this tool does not perform.";
    default: return "Architecture unknown. Run a module scan to see what answers.";
  }
}

// Year ranges and architectures are best estimates for North American models.
// They only pre-select defaults: the module scan decides what is really there.
#define T_F150 "XL\nXLT\nLariat\nKing Ranch\nPlatinum\nLimited\nRaptor\nTremor"
#define T_SD "XL\nXLT\nLariat\nKing Ranch\nPlatinum\nLimited"
const ModelDef kModels[] = {
    {"Ford", "F-150", 2011, 2014, Arch::Cgea12, "", "XL\nSTX\nXLT\nFX2\nFX4\nLariat\nKing Ranch\nPlatinum\nLimited\nSVT Raptor"},
    {"Ford", "F-150", 2015, 2020, Arch::Cgea13, "F1,X1,W1", T_F150},
    {"Ford", "F-150", 2021, 2026, Arch::Fnv2, "F1,X1,W1", T_F150},
    {"Ford", "Super Duty F-250/350", 2011, 2016, Arch::Cgea12, "", T_SD},
    {"Ford", "Super Duty F-250/350", 2017, 2022, Arch::Cgea13, "F2,X2,W2,F3,X3,W3", T_SD},
    {"Ford", "Super Duty F-250/350", 2023, 2026, Arch::Fnv2, "F2,X2,W2,F3,X3,W3", T_SD},
    {"Ford", "Fusion", 2010, 2012, Arch::Legacy, "", "S\nSE\nSEL\nSport\nHybrid"},
    {"Ford", "Fusion", 2013, 2020, Arch::Cgea13, "P0", "S\nSE\nSEL\nTitanium\nSport\nPlatinum\nHybrid\nEnergi"},
    {"Ford", "Mustang", 2010, 2014, Arch::Legacy, "", "V6\nGT\nBoss 302\nShelby GT500"},
    {"Ford", "Mustang", 2015, 2023, Arch::Cgea13, "P8", "EcoBoost\nEcoBoost Premium\nGT\nGT Premium\nBullitt\nMach 1\nShelby GT350\nShelby GT500"},
    {"Ford", "Mustang", 2024, 2026, Arch::Fnv2, "P8", "EcoBoost\nEcoBoost Premium\nGT\nGT Premium\nDark Horse"},
    {"Ford", "Focus", 2012, 2018, Arch::Cgea12, "P3", "S\nSE\nSEL\nTitanium\nST\nRS\nElectric"},
    {"Ford", "Fiesta", 2011, 2019, Arch::Cgea12, "P4", "S\nSE\nTitanium\nST"},
    {"Ford", "Taurus", 2013, 2019, Arch::Cgea12, "P2", "SE\nSEL\nLimited\nSHO\nPolice Interceptor"},
    {"Ford", "Escape", 2013, 2019, Arch::Cgea12, "U0,U9", "S\nSE\nSEL\nTitanium"},
    {"Ford", "Escape", 2020, 2026, Arch::Cgea13, "U0,U9", "S\nSE\nSEL\nTitanium\nST-Line\nPlatinum"},
    {"Ford", "Edge", 2011, 2014, Arch::Cgea12, "", "SE\nSEL\nLimited\nSport"},
    {"Ford", "Edge", 2015, 2024, Arch::Cgea13, "K3,K4", "SE\nSEL\nTitanium\nSport\nST\nST-Line"},
    {"Ford", "Explorer", 2011, 2015, Arch::Cgea12, "", "Base\nXLT\nLimited\nSport"},
    {"Ford", "Explorer", 2016, 2019, Arch::Cgea13, "K7,K8", "Base\nXLT\nLimited\nSport\nPlatinum"},
    {"Ford", "Explorer", 2020, 2026, Arch::Cgea13, "K7,K8", "Base\nXLT\nLimited\nST\nPlatinum\nKing Ranch\nTimberline"},
    {"Ford", "Expedition", 2015, 2017, Arch::Cgea12, "", "XL\nXLT\nLimited\nKing Ranch\nPlatinum"},
    {"Ford", "Expedition", 2018, 2021, Arch::Cgea13, "U1,J1", "XL\nXLT\nLimited\nKing Ranch\nPlatinum"},
    {"Ford", "Expedition", 2022, 2026, Arch::Fnv2, "U1,J1", "XL\nXLT\nLimited\nKing Ranch\nPlatinum\nTimberline"},
    {"Ford", "Ranger", 2019, 2023, Arch::Cgea13, "", "XL\nXLT\nLariat"},
    {"Ford", "Ranger", 2024, 2026, Arch::Fnv2, "", "XL\nXLT\nLariat\nRaptor"},
    {"Ford", "Bronco", 2021, 2026, Arch::Cgea13, "", "Base\nBig Bend\nBlack Diamond\nOuter Banks\nBadlands\nWildtrak\nRaptor"},
    {"Ford", "Bronco Sport", 2021, 2026, Arch::Cgea13, "R9", "Base\nBig Bend\nOuter Banks\nBadlands"},
    {"Ford", "Maverick", 2022, 2026, Arch::Cgea13, "W8", "XL\nXLT\nLariat\nTremor"},
    {"Ford", "Transit", 2015, 2019, Arch::Cgea12, "", "Cargo Van\nPassenger Wagon\nChassis Cab"},
    {"Ford", "Transit", 2020, 2026, Arch::Cgea13, "", "Cargo Van\nPassenger Wagon\nChassis Cab"},
    {"Ford", "Mustang Mach-E", 2021, 2026, Arch::Fnv2, "", "Select\nPremium\nCalifornia Route 1\nGT"},
    {"Lincoln", "MKZ", 2013, 2020, Arch::Cgea13, "", "Base\nSelect\nReserve\nBlack Label\nHybrid"},
    {"Lincoln", "MKC", 2015, 2019, Arch::Cgea12, "", "Premiere\nSelect\nReserve\nBlack Label"},
    {"Lincoln", "MKX / Nautilus", 2016, 2023, Arch::Cgea13, "", "Premiere\nSelect\nReserve\nBlack Label"},
    {"Lincoln", "Continental", 2017, 2020, Arch::Cgea13, "", "Premiere\nSelect\nReserve\nBlack Label"},
    {"Lincoln", "Navigator", 2018, 2021, Arch::Cgea13, "", "Premiere\nSelect\nReserve\nBlack Label"},
    {"Lincoln", "Navigator", 2022, 2026, Arch::Fnv2, "", "Premiere\nReserve\nBlack Label"},
    {"Lincoln", "Aviator", 2020, 2026, Arch::Cgea13, "", "Standard\nReserve\nGrand Touring\nBlack Label"},
    {"Lincoln", "Corsair", 2020, 2026, Arch::Cgea13, "", "Standard\nReserve\nGrand Touring"},
};
const int kModelCount = (int)(sizeof(kModels) / sizeof(kModels[0]));

const ModuleDef kModuleDefs[] = {
    {0x7E0, "PCM", "Powertrain Control Module", true},
    {0x7E1, "TCM", "Transmission Control Module", true},
    {0x760, "ABS", "Anti-Lock Brake / Stability Control", true},
    {0x737, "RCM", "Restraints Control Module", true},
    {0x730, "PSCM", "Power Steering Control Module", true},
    {0x726, "BCM", "Body Control Module", false},
    {0x720, "IPC", "Instrument Panel Cluster", false},
    {0x7D0, "APIM", "SYNC Accessory Protocol Interface", false},
    {0x727, "ACM", "Audio Control Module", false},
    {0x783, "DSP", "Audio Digital Signal Processor", false},
    {0x7A7, "FCIM", "Front Controls Interface Module", false},
    {0x733, "HVAC", "Heating, Ventilation & A/C", false},
    {0x716, "GWM", "Gateway Module", false},
    {0x724, "SCCM", "Steering Column Control Module", false},
    {0x706, "IPMA", "Image Processing Module A", false},
    {0x7B1, "IPMB", "Image Processing Module B", false},
    {0x736, "PAM", "Parking Aid Module", false},
    {0x764, "CCM", "Cruise Control Module", true},
    {0x721, "VDM", "Vehicle Dynamics Module", true},
    {0x754, "TCU", "Telematics Control Unit", false},
    {0x740, "DDM", "Driver Door Module", false},
    {0x741, "PDM", "Passenger Door Module", false},
    {0x744, "DSM", "Driver Seat Module", false},
    {0x751, "RTM", "Radio Transceiver Module", false},
    {0x714, "HSWM", "Heated Steering Wheel Module", false},
    // Added from the 2017 Fusion Sport factory module record (31 nodes) - these were
    // never polled before build 1028.
    {0x711, "TRCM", "Transmission Range Control (shift-by-wire)", true},
    {0x723, "SCMG", "Passenger Seat Module", false},
    {0x732, "GSM", "Gear Shift Module", true},
    {0x765, "OCS", "Occupant Classification (passenger airbag)", true},
    {0x776, "SCME", "Front Seat Climate Module", false},
    {0x7B2, "HUD", "Head-Up Display (collision warning lights)", false},
    {0x7C4, "SODL", "Blind Spot Sensor Left", false},
    {0x7C6, "SODR", "Blind Spot Sensor Right", false},
    {0x7D5, "DACMC", "Digital Audio Control Module C (noise cancellation)", false},
};
const int kModuleDefCount = (int)(sizeof(kModuleDefs) / sizeof(kModuleDefs[0]));

const ModuleDef* module_find(uint16_t addr) {
  for (int i = 0; i < kModuleDefCount; i++)
    if (kModuleDefs[i].addr == addr) return &kModuleDefs[i];
  return nullptr;
}

static bool vds_match(const char* list, const char* vin) {
  for (const char* p = list; *p;) {
    if (p[0] == vin[4] && p[1] == vin[5]) return true;
    p += 2;
    if (*p == ',') p++;
  }
  return false;
}

const ModelDef* vehicle_find(const char* make, const char* model, uint16_t year) {
  const ModelDef* nearest = nullptr;
  for (int i = 0; i < kModelCount; i++) {
    const ModelDef& m = kModels[i];
    if (strcmp(m.make, make) || strcmp(m.model, model)) continue;
    if (year >= m.yearFrom && year <= m.yearTo) return &m;
    if (!nearest) nearest = &m;
  }
  return year == 0 ? nearest : nullptr;
}

bool vehicle_from_vin(const char* vin, VehicleId& out) {
  VinInfo vi = vin_decode(vin);
  if (!vi.lengthOk) return false;
  out = VehicleId();
  snprintf(out.make, sizeof(out.make), "%s", vi.make);
  out.year = vi.year;
  if (vi.isFordFamily && vi.northAmerica) {
    for (int i = 0; i < kModelCount; i++) {
      const ModelDef& m = kModels[i];
      if (strcmp(m.make, vi.make) || !m.vds[0]) continue;
      if (vi.year < m.yearFrom || vi.year > m.yearTo) continue;
      if (vds_match(m.vds, vin)) {
        snprintf(out.model, sizeof(out.model), "%s", m.model);
        out.arch = m.arch;
        out.modelGuessed = true;
        break;
      }
    }
  }
  return true;
}

static int add_unique(char* out, size_t cap, const char* item, int count) {
  size_t len = strlen(out), il = strlen(item);
  // already present as a whole line?
  for (const char* p = out; *p;) {
    const char* e = strchr(p, '\n');
    size_t l = e ? (size_t)(e - p) : strlen(p);
    if (l == il && strncmp(p, item, il) == 0) return count;
    if (!e) break;
    p = e + 1;
  }
  if (len + il + 2 > cap) return count;
  if (len) out[len++] = '\n';
  memcpy(out + len, item, il + 1);
  return count + 1;
}

int vehicle_list_makes(char* out, size_t cap) {
  int n = 0;
  out[0] = 0;
  for (int i = 0; i < kModelCount; i++) n = add_unique(out, cap, kModels[i].make, n);
  return n;
}
int vehicle_list_models(const char* make, char* out, size_t cap) {
  int n = 0;
  out[0] = 0;
  for (int i = 0; i < kModelCount; i++)
    if (!strcmp(kModels[i].make, make)) n = add_unique(out, cap, kModels[i].model, n);
  return n;
}
int vehicle_list_years(const char* make, const char* model, char* out, size_t cap) {
  int n = 0;
  out[0] = 0;
  for (int y = 2026; y >= 2010; y--) {
    if (!vehicle_find(make, model, (uint16_t)y)) continue;
    char s[12];
    snprintf(s, sizeof(s), "%d", y);
    n = add_unique(out, cap, s, n);
  }
  return n;
}
int vehicle_list_trims(const char* make, const char* model, uint16_t year, char* out, size_t cap) {
  out[0] = 0;
  const ModelDef* m = vehicle_find(make, model, year);
  if (!m) return 0;
  snprintf(out, cap, "%s", m->trims);
  int n = 1;
  for (const char* p = out; *p; p++) n += *p == '\n';
  return n;
}
