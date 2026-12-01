#include "fabdb.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Breadcrumb hook: the tablet build (main.cpp) and sim (sim_main.cpp) provide strong
// definitions that override this weak no-op; the bare test harness links the no-op.
__attribute__((weak)) void dbg_crumb(uint32_t) {}

void AbDb::clear() {
  dbg_crumb(80);
  free(blob_);
  dbg_crumb(81);
  blob_ = nullptr;
  feats_.clear();
  dbg_crumb(82);
  vals_.clear();
  dbg_crumb(83);
  title_ = slug_ = "";
  addr_ = 0;
}

// Splits `line` at '|' into up to maxParts fields (the last keeps any further '|').
static int split(char* line, char** parts, int maxParts) {
  int n = 0;
  parts[n++] = line;
  for (char* p = line; *p && n < maxParts; p++) {
    if (*p == '|') {
      *p = 0;
      parts[n++] = p + 1;
    }
  }
  return n;
}

bool AbDb::load(char* blob) {
  clear();
  dbg_crumb(84);   // past load's internal clear -> now parsing
  blob_ = blob;
  char* p = blob;
  while (*p) {
    char* e = strchr(p, '\n');
    if (e) *e = 0;
    size_t len = strlen(p);
    if (len && p[len - 1] == '\r') p[len - 1] = 0;
    char* parts[7];
    if (p[0] && p[1] == '|') {
      char type = p[0];
      if (type == 'D') {
        if (split(p + 2, parts, 3) == 3) {
          slug_ = parts[0];
          title_ = parts[1];
          addr_ = (uint16_t)strtoul(parts[2], nullptr, 16);
        }
      } else if (type == 'F') {
        if (split(p + 2, parts, 6) == 6) {
          AbFeature f;
          f.block = (uint8_t)atoi(parts[0]);
          f.line = (uint8_t)atoi(parts[1]);
          f.startNib = (uint8_t)atoi(parts[2]);
          f.nNib = (uint8_t)atoi(parts[3]);
          f.category = parts[4];
          f.title = parts[5];
          f.notes = "";
          f.firstVal = (uint32_t)vals_.size();
          f.valCount = 0;
          if (f.block && f.line && f.nNib && f.nNib <= 8 && f.startNib + f.nNib <= AB_LINE_BYTES * 2) feats_.push_back(f);
          else feats_.push_back(AbFeature{0, 0, 0, 0, "", "", "", (uint32_t)vals_.size(), 0});  // placeholder keeps V/N rows attached
        }
      } else if (type == 'V' && !feats_.empty()) {
        if (split(p + 2, parts, 2) == 2) {
          vals_.push_back(AbValue{parts[0], parts[1]});
          feats_.back().valCount++;
        }
      } else if (type == 'N' && !feats_.empty()) {
        feats_.back().notes = p + 2;
      }
    }
    if (!e) break;
    p = e + 1;
  }
  dbg_crumb(85);   // parse loop done -> dropping placeholders
  // drop placeholders
  size_t w = 0;
  for (size_t i = 0; i < feats_.size(); i++)
    if (feats_[i].block) feats_[w++] = feats_[i];
  feats_.resize(w);
  dbg_crumb(86);   // load complete
  return addr_ != 0;
}

void ab_field_hex(const AbBlock& b, const AbFeature& f, char* out, size_t cap) {
  uint32_t v = ab_get_bits(b, f.line, f.startNib * 4, f.nNib * 4);
  snprintf(out, cap, "%0*X", f.nNib, (unsigned)v);
}

bool ab_field_set_hex(AbBlock& b, const AbFeature& f, const char* hex) {
  if (strlen(hex) != f.nNib) return false;
  for (const char* p = hex; *p; p++)
    if (!isxdigit((unsigned char)*p)) return false;
  int off = (f.line - 1) * AB_LINE_BYTES * 8 + f.startNib * 4 + f.nNib * 4;
  if (off > b.len * 8) return false;  // field lies outside what the module returned
  ab_set_bits(b, f.line, f.startNib * 4, f.nNib * 4, (uint32_t)strtoul(hex, nullptr, 16));
  return true;
}

static bool hex_equal(const char* a, const char* b) {
  for (; *a && *b; a++, b++)
    if (toupper((unsigned char)*a) != toupper((unsigned char)*b)) return false;
  return *a == *b;
}

const char* AbDb::currentLabel(const AbFeature& f, const AbBlock& b) const {
  char cur[12];
  ab_field_hex(b, f, cur, sizeof(cur));
  for (int i = 0; i < f.valCount; i++)
    if (hex_equal(vals_[f.firstVal + i].key, cur)) return vals_[f.firstVal + i].label;
  return nullptr;
}

int fabdb_parse_index(const char* text, AbDbIndexRow* rows, int maxRows) {
  int n = 0;
  const char* p = text;
  while (*p && n < maxRows) {
    const char* e = strchr(p, '\n');
    size_t len = e ? (size_t)(e - p) : strlen(p);
    char row[200];
    if (len > 3 && len < sizeof(row) && p[0] != '#') {
      memcpy(row, p, len);
      row[len] = 0;
      char* parts[6];
      if (split(row, parts, 6) == 6) {
        AbDbIndexRow& r = rows[n++];
        snprintf(r.slug, sizeof(r.slug), "%s", parts[0]);
        snprintf(r.title, sizeof(r.title), "%s", parts[1]);
        r.addr = (uint16_t)strtoul(parts[2], nullptr, 16);
        r.count = (uint16_t)atoi(parts[3]);
        r.yearFrom = (uint16_t)atoi(parts[4]);
        r.yearTo = (uint16_t)atoi(parts[5]);
        r.source = 0;
      }
    }
    if (!e) break;
    p = e + 1;
  }
  return n;
}

int fabdb_pick(const AbDbIndexRow* rows, int n, uint16_t addr, uint16_t year) {
  int first = -1, best = -1, bestSpan = 0;
  for (int i = 0; i < n; i++) {
    if (rows[i].addr != addr) continue;
    if (first < 0) first = i;
    if (!year || !rows[i].yearFrom || year < rows[i].yearFrom || year > rows[i].yearTo) continue;
    int span = rows[i].yearTo - rows[i].yearFrom;
    if (best < 0 || span < bestSpan) {  // the most specific year range wins
      best = i;
      bestSpan = span;
    }
  }
  return best >= 0 ? best : first;
}
