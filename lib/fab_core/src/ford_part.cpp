#include "ford_part.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>

namespace {
struct BaseName { const char* base; const char* name; };
// Hardware (the physical box) and software (strategy / calibration) base numbers.
const BaseName kBases[] = {
  // Engine / transmission
  {"12A650", "Engine computer"},          {"14C204", "Engine computer software"},
  {"12B565", "Transmission computer"},    {"14C337", "Transmission software"},
  {"7E096",  "Transmission range module"},{"14G172", "Transmission range software"},
  {"7P155",  "Gear shift dial"},          {"14G395", "Gear shift dial software"},
  // Instrument cluster
  {"10849",  "Instrument cluster"},       {"14C026", "Instrument cluster software"},
  {"14C088", "Instrument cluster graphics/calibration"},
  // Body
  {"14B476", "Body control module"},      {"14C184", "Body control software"},
  {"14C636", "Body control calibration"},
  {"14B531", "Driver door module"},       {"14C064", "Driver door software"},
  {"14C637", "Driver door calibration"},
  {"14B533", "Passenger door module"},    {"14C108", "Passenger door software"},
  {"14C639", "Passenger door calibration"},
  {"14C708", "Seat module"},              {"14C030", "Seat module software"},
  {"14G490", "Seat module"},              {"14G499", "Seat module software"},
  {"14C144", "Seat climate software"},
  {"14B561", "Heated steering wheel module"}, {"14F376", "Heated steering wheel software"},
  {"15K619", "Key fob / tire pressure receiver"}, {"14G090", "Key fob / tire pressure receiver software"},
  {"14F642", "Gateway module"},           {"14F530", "Gateway software"},
  {"14F535", "Gateway calibration"},
  // Chassis / safety
  {"2C219",  "ABS / stability control"},  {"2D053",  "ABS / stability control software"},
  {"14C602", "ABS / stability control calibration"},
  {"14B321", "Airbag control module"},    {"14C028", "Airbag control software"},
  {"14C098", "Airbag control calibration"},
  {"603B16", "Passenger seat occupancy sensor"}, {"14F595", "Occupancy sensor software"},
  {"14F596", "Occupancy sensor calibration"},
  {"3F964",  "Power steering control"},   {"14D003", "Power steering software"},
  {"14D007", "Power steering calibration"},
  {"3F944",  "Steering column controls"}, {"14C579", "Steering column controls software"},
  {"18B008", "Adaptive suspension control"}, {"14C542", "Adaptive suspension software"},
  {"14C648", "Adaptive suspension calibration"},
  // Driver assist
  {"9G768",  "Adaptive cruise radar"},    {"14D049", "Adaptive cruise radar software"},
  {"14D050", "Adaptive cruise radar calibration"},
  {"17E678", "Lane-keeping camera"},      {"14G019", "Lane-keeping camera software"},
  {"14G024", "Lane-keeping camera calibration"},
  {"14C689", "Blind spot sensor"},        {"14D368", "Blind spot sensor software"},
  {"15K866", "Parking sensor module"},    {"14C090", "Parking sensor software"},
  {"14C647", "Parking sensor calibration"},
  {"19G468", "Head-up collision warning display"}, {"14F230", "Head-up display software"},
  // Infotainment / connectivity
  {"14G371", "SYNC module"},              {"14G374", "SYNC software"},
  {"14G375", "SYNC calibration"},         {"14D212", "SYNC module"},
  {"19C107", "Radio"},                    {"14D099", "Radio software"},
  {"14F539", "Digital audio control (DACMC) software"},
  {"18B849", "Amplifier (sound processor)"}, {"14C589", "Amplifier software"},
  {"14C656", "Amplifier calibration"},
  {"18E245", "Center stack controls"},    {"14G121", "Center stack controls software"},
  {"14G126", "Center stack controls calibration"},
  {"14G087", "FordPass modem"},           {"14G139", "FordPass modem software"},
  {"14G144", "FordPass modem calibration"},
  {"19H464", "GPS module"},
};

// Second and third prefix characters: the vehicle line the part was designed for.
struct Line { const char* code; const char* name; };
const Line kLines[] = {
  {"S7", "Fusion/Mondeo"}, {"G9", "Fusion/MKZ"}, {"P5", "Lincoln MKZ"},
  {"B5", "Explorer"},      {"U5", "Explorer"},   {"J5", "Escape"},
  {"L3", "F-150"},         {"C3", "Super Duty"}, {"R3", "Mustang"},
  {"2G", "Edge"},
};

int year_of(char c) {
  // Design-year letter; Ford skips I, O and Q.
  static const char* kLetters = "ABCDEFGHJKLMNPRST";
  const char* p = strchr(kLetters, c);
  return (c && p) ? 2010 + (int)(p - kLetters) : 0;
}

const char* group_of(char c) {
  switch (c) {
    case 'A': return "engine";
    case 'P': return "transmission";
    case 'C': return "chassis";
    case 'T': return "electrical";
    case 'B': return "body";
    default:  return nullptr;
  }
}

// Split "PREFIX-BASE-SUFFIX" (trailing spaces/padding ignored).
bool split(const char* pn, char* pre, char* base, char* suf) {
  if (!pn) return false;
  const char* d1 = strchr(pn, '-');
  if (!d1) return false;
  const char* d2 = strchr(d1 + 1, '-');
  if (!d2) return false;
  size_t lp = (size_t)(d1 - pn), lb = (size_t)(d2 - d1 - 1);
  if (lp != 4 || lb < 4 || lb > 7) return false;
  memcpy(pre, pn, lp); pre[lp] = 0;
  memcpy(base, d1 + 1, lb); base[lb] = 0;
  size_t ls = 0;
  for (const char* s = d2 + 1; *s && isalnum((unsigned char)*s) && ls < 7; s++) suf[ls++] = *s;
  suf[ls] = 0;
  return true;
}
}  // namespace

const char* ford_part_base_name(const char* pn) {
  char pre[8], base[8], suf[8];
  if (!split(pn, pre, base, suf)) return nullptr;
  for (const auto& b : kBases)
    if (!strcmp(b.base, base)) return b.name;
  return nullptr;
}

bool ford_part_describe(const char* pn, char* out, size_t cap) {
  if (!out || !cap) return false;
  out[0] = 0;
  char pre[8], base[8], suf[8];
  if (!split(pn, pre, base, suf)) return false;
  const char* what = ford_part_base_name(pn);
  const int year = year_of(pre[0]);
  const char* line = nullptr;
  for (const auto& l : kLines)
    if (pre[1] == l.code[0] && pre[2] == l.code[1]) { line = l.name; break; }
  const char* grp = group_of(pre[3]);

  char origin[48] = "";
  if (year && line) snprintf(origin, sizeof(origin), "%d %s", year, line);
  else if (year)    snprintf(origin, sizeof(origin), "%d design", year);
  else if (line)    snprintf(origin, sizeof(origin), "%s", line);

  char whatBuf[64];
  if (what) snprintf(whatBuf, sizeof(whatBuf), "%s", what);
  else if (grp) snprintf(whatBuf, sizeof(whatBuf), "Ford %s part %s", grp, base);
  else snprintf(whatBuf, sizeof(whatBuf), "Ford part %s", base);

  if (origin[0]) snprintf(out, cap, "%s - %s%s%s", whatBuf, origin, suf[0] ? " - rev " : "", suf);
  else snprintf(out, cap, "%s%s%s", whatBuf, suf[0] ? " - rev " : "", suf);
  return true;
}
