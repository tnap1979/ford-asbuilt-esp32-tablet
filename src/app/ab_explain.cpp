#include "ab_explain.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

// Ford as-built shorthand seen across the 55 CyanLabs databases. Whole words, case-insensitive.
// Empty replacement = drop the word ("Cfg" adds nothing a person needs).
struct Abbr { const char* k; const char* v; };
static const Abbr kAbbr[] = {
  {"Cfg", ""}, {"Config", ""}, {"Configuration", ""}, {"Noit", "Not"},
  {"PA", "Perimeter alarm"}, {"BBS", "battery-backed siren"}, {"RTM", "key-fob/tire-sensor receiver"},
  {"TPMS", "tire pressure monitoring"}, {"DRL", "daytime running lights"}, {"BMS", "battery monitoring"},
  {"IPC", "instrument cluster"}, {"APIM", "SYNC"}, {"HVAC", "climate control"}, {"PATS", "anti-theft key"},
  {"RKE", "remote keyless entry"}, {"PEPS", "keyless entry / push-button start"}, {"EPB", "electric parking brake"},
  {"BLIS", "blind-spot monitoring"}, {"BSM", "blind-spot monitoring"}, {"CTA", "cross-traffic alert"},
  {"ACC", "adaptive cruise"}, {"LKA", "lane keeping"}, {"LKS", "lane keeping"}, {"AHB", "automatic high beams"},
  {"HID", "HID (xenon)"}, {"FRT", "front"}, {"Frnt", "front"}, {"RR", "right-rear"}, {"Rr", "rear"}, {"LF", "left-front"}, {"RF", "right-front"},
  {"LR", "left-rear"}, {"LH", "left"},
  {"RH", "right"}, {"Lmp", "lamp"}, {"Lmps", "lamps"}, {"Ind", "indicator"}, {"Sts", "status"}, {"Disp", "display"},
  {"Msg", "message"}, {"Spd", "speed"}, {"Veh", "vehicle"}, {"Eng", "engine"}, {"Trans", "transmission"},
  {"Temp", "temperature"}, {"Pwr", "power"}, {"Wndw", "window"}, {"Wndws", "windows"}, {"Mirr", "mirror"},
  {"Htd", "heated"}, {"Strg", "steering"}, {"Whl", "wheel"}, {"Accy", "accessory"}, {"Ign", "ignition"},
  {"Lck", "lock"}, {"Unlck", "unlock"}, {"Dr", "door"}, {"Drs", "doors"}, {"Trnk", "trunk"}, {"Lftg", "liftgate"},
  {"Wpr", "wiper"}, {"Wprs", "wipers"}, {"Wshr", "washer"}, {"Hdlmp", "headlamp"}, {"Hdlmps", "headlamps"},
  {"Illum", "illumination"}, {"Tmr", "timer"}, {"Dly", "delay"}, {"Num", "number of"}, {"Qty", "quantity"},
  {"Cnt", "count"}, {"Sec", "seconds"}, {"Min", "minimum"}, {"Max", "maximum"}, {"EOL", "factory end-of-line"},
  {"Hw", "hardware"}, {"Sw", "switch"}, {"Enbl", "enable"}, {"Ena", "enable"}, {"Dis", "disable"},
  {"Sns", "sensor"}, {"Snsr", "sensor"}, {"Sensr", "sensor"}, {"Ctrl", "control"}, {"Cntrl", "control"},
  {"Mod", "module"}, {"Pos", "position"}, {"Fdbk", "feedback"}, {"Aux", "auxiliary"}, {"Batt", "battery"},
  {"Prk", "park"}, {"Park_Aid", "parking sensors"}, {"PAM", "parking sensors"}, {"SAPP", "active park assist"},
  {"TRL", "trailer"}, {"Trlr", "trailer"}, {"BCM", "body module"}, {"PCM", "engine computer"}, {"ABS", "ABS brakes"},
  {"RCM", "airbag module"}, {"PSCM", "power steering"}, {"GWM", "gateway"}, {"TCU", "modem"}, {"ACM", "radio"},
  {"FCIM", "front controls"}, {"DSP", "amplifier"}, {"CCM", "cruise radar"}, {"IPMA", "front camera"},
  {"SOC", "state of charge"}, {"InCar", "in-car"}, {"FeatLst", "feature list"}, {"Feat", "feature"},
  {"InitVal", "initial value"}, {"Init", "initial"}, {"Val", "value"}, {"Ckt", "circuit"}, {"Ckts", "circuits"},
  {"Nav", "navigation"}, {"Info", "information"}, {"Lang", "language"}, {"Freq", "frequency"},
};

static bool is_word_char(char c) { return isalnum((unsigned char)c) || c == '_'; }

std::string ab_plain_title(const char* title) {
  if (!title) return "";
  std::string out;
  const char* p = title;
  while (*p) {
    if (!is_word_char(*p)) { out += *p == '_' ? ' ' : *p; p++; continue; }
    const char* s = p;
    while (*p && is_word_char(*p)) p++;
    std::string w(s, p - s);
    const char* rep = nullptr;
    for (const Abbr& a : kAbbr)
      if (strcasecmp(w.c_str(), a.k) == 0) { rep = a.v; break; }
    if (rep) out += rep; else out += w;
  }
  // tidy: underscores -> spaces, collapse spaces, trim, drop a dangling "-"
  std::string t;
  for (char c : out) {
    if (c == '_') c = ' ';
    if (c == ' ' && (t.empty() || t.back() == ' ')) continue;
    t += c;
  }
  while (!t.empty() && (t.back() == ' ' || t.back() == '-' || t.back() == ':')) t.pop_back();
  for (size_t i; (i = t.find(" :")) != std::string::npos;) t.erase(i, 1);
  if (t.empty()) t = title;
  if (!t.empty()) t[0] = (char)toupper((unsigned char)t[0]);
  return t;
}

std::string ab_plain_category(const char* cat) {
  std::string t = ab_plain_title(cat);
  for (size_t i = 1; i < t.size(); i++)   // "Battery Management System" -> "Battery management system"
    if (isupper((unsigned char)t[i]) && i + 1 < t.size() && islower((unsigned char)t[i + 1]) && t[i - 1] == ' ')
      t[i] = (char)tolower((unsigned char)t[i]);
  return t;
}

static bool lab_is(const char* l, const char* a) { return l && strcasecmp(l, a) == 0; }

AbKind ab_feature_kind(const AbDb& db, const AbFeature& f) {
  if (f.valCount == 2) {
    const char* a = db.value(f, 0).label;
    const char* b = db.value(f, 1).label;
    auto pair = [&](const char* x, const char* y) { return (lab_is(a, x) && lab_is(b, y)) || (lab_is(a, y) && lab_is(b, x)); };
    if (pair("Disabled", "Enabled") || pair("Off", "On") || pair("Disable", "Enable") || pair("Inactive", "Active"))
      return AbKind::OnOff;
    if (pair("Absent", "Present") || pair("Not Present", "Present") || pair("No", "Yes") || pair("Not Fitted", "Fitted") ||
        pair("Not Equipped", "Equipped"))
      return AbKind::Fitted;
  }
  if (f.valCount > 0) return AbKind::Choice;
  if (f.notes && f.notes[0] == '(') return AbKind::Number;   // "(count)", "(sec)", "(min)" ...
  return AbKind::Raw;
}

std::string ab_value_text(const AbDb& db, const AbFeature& f, const AbBlock& b, bool original) {
  if (original) {
    AbBlock o = b;
    memcpy(o.data, b.orig, b.len);
    const char* l = db.currentLabel(f, o);
    return l ? l : "";
  }
  const char* l = db.currentLabel(f, b);
  return l ? l : "";
}

std::string ab_where(uint16_t addr, const AbFeature& f) {
  char a[16], t[64];
  ab_format_addr(addr, f.block, f.line, a, sizeof(a));
  if (f.nNib <= 1) snprintf(t, sizeof(t), "%s, digit %d", a, f.startNib + 1);
  else snprintf(t, sizeof(t), "%s, digits %d-%d", a, f.startNib + 1, f.startNib + f.nNib);
  return t;
}

static std::string field_hex(const AbBlock& b, const AbFeature& f, bool original) {
  char h[16] = "";
  if (original) {
    AbBlock o = b;
    memcpy(o.data, b.orig, b.len);
    ab_field_hex(o, f, h, sizeof(h));
  } else ab_field_hex(b, f, h, sizeof(h));
  return h;
}

std::string ab_explain(const AbDb& db, const AbFeature& f, const AbBlock& b, uint16_t addr) {
  const std::string name = ab_plain_title(f.title);
  std::string s;
  switch (ab_feature_kind(db, f)) {
    case AbKind::OnOff:  s = "An on/off switch: turns \"" + name + "\" on or off."; break;
    case AbKind::Fitted: s = "Tells this module whether \"" + name + "\" is fitted to the car. Set it to match the hardware actually on the car."; break;
    case AbKind::Number: {
      std::string unit = f.notes ? std::string(f.notes) : "";
      if (unit.size() > 2 && unit.front() == '(' && unit.back() == ')') unit = unit.substr(1, unit.size() - 2);
      s = "A number setting" + (unit.empty() ? std::string("") : " (" + unit + ")") +
          ". The digits hold the value in hexadecimal (0-9 then A-F for 10-15).";
      break;
    }
    case AbKind::Choice: {
      char t[48];
      snprintf(t, sizeof(t), "Pick one of %d options", f.valCount);
      s = std::string(t) + " for \"" + name + "\".";
      break;
    }
    default: s = "\"" + name + "\" - the database lists no named choices, so it is set by its digits directly."; break;
  }
  s += "\nWhere: " + ab_where(addr, f) + " (category: " + ab_plain_category(f.category) + ").";
  const std::string now = ab_value_text(db, f, b), was = ab_value_text(db, f, b, true);
  const std::string nowHex = field_hex(b, f, false), wasHex = field_hex(b, f, true);
  s += "\nNow: " + (now.empty() ? std::string("value ") + nowHex + " (not one of the listed choices)" : now + " (" + nowHex + ")") + ".";
  if (nowHex != wasHex)
    s += "\nWhen read from the car it was: " + (was.empty() ? std::string("value ") + wasHex : was + " (" + wasHex + ")") +
         ". This change isn't written until you press Write.";
  if (f.notes && f.notes[0] && f.notes[0] != '(' && strcasecmp(f.notes, "Not Used") != 0)
    s += std::string("\nNote: ") + f.notes;
  if (strcasecmp(f.notes ? f.notes : "", "Not Used") == 0 || strstr(f.title, "Not Defined") || strstr(f.title, "Noit Defined"))
    s += "\nThis position isn't used by the module - leave it as it is.";
  return s;
}

int ab_digit_count(const AbBlock& b, int line) { return ab_line_len(b, line) * 2; }

uint8_t ab_digit_get(const AbBlock& b, int line, int nib, bool original) {
  const uint8_t* d = (original ? b.orig : b.data) + (line - 1) * AB_LINE_BYTES;
  uint8_t byte = d[nib / 2];
  return (nib & 1) ? (byte & 0x0F) : (byte >> 4);
}

void ab_digit_set(AbBlock& b, int line, int nib, uint8_t v) {
  if (nib < 0 || nib >= ab_digit_count(b, line)) return;
  uint8_t& byte = b.data[(line - 1) * AB_LINE_BYTES + nib / 2];
  byte = (nib & 1) ? (uint8_t)((byte & 0xF0) | (v & 0x0F)) : (uint8_t)((byte & 0x0F) | ((v & 0x0F) << 4));
}

std::vector<int> ab_features_at(const AbDb& db, uint8_t block, uint8_t line, int nib) {
  std::vector<int> r;
  if (!db.loaded()) return r;
  const FeatVec& fs = db.features();
  for (size_t i = 0; i < fs.size(); i++) {
    const AbFeature& f = fs[i];
    if (f.block == block && f.line == line && nib >= f.startNib && nib < f.startNib + f.nNib) r.push_back((int)i);
  }
  return r;
}

std::string ab_digit_explain(const AbDb& db, const AbBlock& b, uint16_t addr, int line, int nib) {
  char a[16], t[96];
  ab_format_addr(addr, b.block, (uint8_t)line, a, sizeof(a));
  const uint8_t v = ab_digit_get(b, line, nib), o = ab_digit_get(b, line, nib, true);
  snprintf(t, sizeof(t), "Digit %d of %s is %X", nib + 1, a, v);
  std::string s = t;
  if (v != o) { snprintf(t, sizeof(t), " (was %X when read)", o); s += t; }
  s += ".";
  std::vector<int> fs = ab_features_at(db, b.block, (uint8_t)line, nib);
  if (fs.empty()) {
    s += db.loaded() ? "\nNo database entry describes this digit. Change it only if a guide tells you exactly what to set."
                     : "\nNo feature database is loaded for this module, so its meaning isn't known.";
    return s;
  }
  for (int fi : fs) {
    const AbFeature& f = db.features()[fi];
    std::string now = ab_value_text(db, f, b);
    s += "\nPart of: " + ab_plain_title(f.title);
    if (f.nNib > 1) { snprintf(t, sizeof(t), " (digits %d-%d)", f.startNib + 1, f.startNib + f.nNib); s += t; }
    s += ". Set to: " + (now.empty() ? std::string("a value that isn't one of the listed choices") : now) + ".";
  }
  return s;
}

std::string ab_digit_try(const AbDb& db, const AbBlock& b, int line, int nib, uint8_t v) {
  std::vector<int> fs = ab_features_at(db, b.block, (uint8_t)line, nib);
  if (fs.empty()) return "";
  AbBlock t = b;
  ab_digit_set(t, line, nib, v);
  const AbFeature& f = db.features()[fs[0]];
  std::string l = ab_value_text(db, f, t);
  if (!l.empty()) return l;
  char h[16];
  ab_field_hex(t, f, h, sizeof(h));
  return std::string(ab_feature_kind(db, f) == AbKind::Number ? "value " : "unlisted value ") + h;
}
