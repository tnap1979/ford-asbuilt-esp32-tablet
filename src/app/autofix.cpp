#include "autofix.h"
#include <stdio.h>
#include <string.h>

// ---- Recipe: parking sensors (no beeps, no SYNC/cluster display) -----------------------
// Decoded from the CyanLabs CGEA 1.3 databases:
//  720-02-02 digit 1, bits 0-1 = Park Aid Ctrl Front / Rear (2019-20 digital cluster layout).
//    A Mondeo/MKZ digital-cluster conversion commonly leaves "2A80" = front only, rear OFF.
//  7D0-01-01 digit 1 bit 3 = Smart DSP (Sony amp) present; digit 2 bit 3 = park sensor display.
//  7D0-02-01 digit 9 = SDLC present (bit 3) / B-car vehicle settings OFF (bit 2).
//  736 = parking aid module itself: restored line-for-line from the factory file.
static const FixRule kParkAidRules[] = {
    {0x720, 2, 2, 0, 0x3, 0x3, FIX_FIXED, FIX_IF_MODERN_CLUSTER, 0,
     "Cluster: front AND rear park aid enabled"},
    {0x7D0, 1, 1, 1, 0x8, 0x8, FIX_FACTORY_ELSE_FIXED, FIX_ALWAYS, 0,
     "SYNC: parking sensor display enabled"},
    {0x7D0, 1, 1, 0, 0x8, 0x8, FIX_FACTORY_ELSE_FIXED, FIX_IF_PRESENT, 0x783,
     "SYNC: Sony DSP amplifier enabled (park aid tones play through it)"},
    {0x7D0, 2, 1, 8, 0x8, 0x8, FIX_FACTORY_ONLY, FIX_ALWAYS, 0,
     "SYNC: Smart Data Link connector back to factory"},
    {0x7D0, 2, 1, 8, 0x4, 0x4, FIX_FACTORY_ELSE_FIXED, FIX_ALWAYS, 0,
     "SYNC: full-size car settings (small-car 'B-car' mode off)"},
    // Found on 3FA6P0VP8HR345192 (Dec 2026): 736-03-01 "0700" = flank guard, front AND rear park
    // aid all DISABLED inside the parking aid module itself (factory "0000" = all enabled).
    {0x736, 3, 1, 1, 0xF, 0x0, FIX_FACTORY_ELSE_FIXED, FIX_ALWAYS, 0,
     "Parking aid module: front, rear and side (flank guard) sensors ENABLED"},
    {0x736, 0, 0, 0, 0, 0, FIX_FACTORY_MODULE, FIX_ALWAYS, 0,
     "Parking aid module back to factory configuration"},
};
static const uint16_t kParkAidDtc[] = {0x736, 0x720, 0x7D0};

const FixRecipe kFixRecipes[] = {
    {"Parking sensors (beeps + display)",
     "No reverse beeps, no park-aid picture on SYNC or the cluster. Checks the cluster, SYNC and the "
     "parking aid module for the settings that switch it off, and puts them right.",
     kParkAidRules, (int)(sizeof(kParkAidRules) / sizeof(kParkAidRules[0])),
     kParkAidDtc, (int)(sizeof(kParkAidDtc) / sizeof(kParkAidDtc[0]))},
};
const int kFixRecipeCount = (int)(sizeof(kFixRecipes) / sizeof(kFixRecipes[0]));

bool autofix_modern_cluster(const char* p) {
  if (!p || !p[0]) return false;
  char c = p[0];
  if (c >= 'a' && c <= 'z') c = (char)(c - 32);
  // Ford year letters: H = 2017, J = 2018, K = 2019, L = 2020 ... (I and O are never used).
  return c >= 'J' && c <= 'Z';
}

std::vector<uint16_t> autofix_modules(const FixRecipe& r) {
  std::vector<uint16_t> out;
  for (int i = 0; i < r.count; i++) {
    bool seen = false;
    for (uint16_t a : out) seen |= a == r.rules[i].addr;
    if (!seen) out.push_back(r.rules[i].addr);
  }
  return out;
}

static int line_offset(int line) { return (line - 1) * AB_LINE_BYTES; }

int autofix_eval(const FixRecipe& r, uint16_t addr, AbModule& live, const AbModule* fact,
                 const FixCtx& ctx, std::vector<std::string>& findings) {
  int changes = 0;
  char la[24], before[48], after[48], msg[200];
  for (int i = 0; i < r.count; i++) {
    const FixRule& fr = r.rules[i];
    if (fr.addr != addr) continue;

    if (fr.src == FIX_FACTORY_MODULE) {
      if (!fact || !fact->count) {
        findings.push_back(std::string("  (no factory file - skipped: ") + fr.what + ")");
        continue;
      }
      int n = 0;
      for (int k = 0; k < fact->count; k++) {
        const AbBlock& fb = fact->blocks[k];
        AbBlock* lb = live.find(fb.block);
        if (!lb) continue;
        int lines = ab_line_count(fb);
        for (int ln = 1; ln <= lines; ln++) {
          int off = line_offset(ln), len = ab_line_len(fb, ln);
          if (off + len > lb->len) continue;
          if (memcmp(lb->data + off, fb.data + off, len) == 0) continue;
          ab_format_line(addr, *lb, ln, before, sizeof(before));
          memcpy(lb->data + off, fb.data + off, len);
          ab_format_line(addr, *lb, ln, after, sizeof(after));
          snprintf(msg, sizeof(msg), "       %s\n    -> %s", before, after);
          findings.push_back(msg);
          n++;
        }
      }
      if (n) {
        snprintf(msg, sizeof(msg), "FIX  %s (%d line%s differed)", fr.what, n, n == 1 ? "" : "s");
        findings.insert(findings.end() - n, msg);
        changes += n;
      } else {
        findings.push_back(std::string("OK   ") + fr.what + " - matches factory");
      }
      continue;
    }

    AbBlock* lb = live.find(fr.block);
    ab_format_addr(addr, fr.block, fr.line, la, sizeof(la));
    if (!lb || line_offset(fr.line) + (fr.nib / 2) >= lb->len) {
      snprintf(msg, sizeof(msg), "  %s not on this module - skipped (%s)", la, fr.what);
      findings.push_back(msg);
      continue;
    }
    const int bit = fr.nib * 4;
    const uint8_t cur = (uint8_t)ab_get_bits(*lb, fr.line, bit, 4);

    // Where the correct value comes from.
    bool haveFact = false;
    uint8_t fv = 0;
    if (fact && (fr.src == FIX_FACTORY_ELSE_FIXED || fr.src == FIX_FACTORY_ONLY)) {
      const AbBlock* fb = const_cast<AbModule*>(fact)->find(fr.block);
      if (fb && line_offset(fr.line) + (fr.nib / 2) < fb->len) {
        fv = (uint8_t)ab_get_bits(*fb, fr.line, bit, 4);
        haveFact = true;
      }
    }
    if (fr.src == FIX_FACTORY_ONLY && !haveFact) continue;
    if (!haveFact) {
      if (fr.cond == FIX_IF_MODERN_CLUSTER && !ctx.modernCluster) {
        snprintf(msg, sizeof(msg), "  %s skipped: original-style cluster (%s)", la, fr.what);
        findings.push_back(msg);
        continue;
      }
      if (fr.cond == FIX_IF_PRESENT && !(ctx.present && ctx.present(fr.condAddr, ctx.user))) continue;
    }
    const uint8_t want = (uint8_t)((cur & ~fr.mask) | ((haveFact ? fv : fr.val) & fr.mask));
    if (want == cur) {
      snprintf(msg, sizeof(msg), "OK   %s", fr.what);
      findings.push_back(msg);
      continue;
    }
    ab_format_line(addr, *lb, fr.line, before, sizeof(before));
    ab_set_bits(*lb, fr.line, bit, 4, want);
    ab_format_line(addr, *lb, fr.line, after, sizeof(after));
    snprintf(msg, sizeof(msg), "FIX  %s\n       digit %d: %X -> %X%s\n       %s\n    -> %s", fr.what, fr.nib + 1, cur, want,
             haveFact ? " (factory value)" : "", before, after);
    findings.push_back(msg);
    changes++;
  }
  return changes;
}

// ---- Factory restore helpers ---------------------------------------------------------------
bool ab_xml_vin(const char* xml, char vin[18]) {
  vin[0] = 0;
  if (!xml) return false;
  const char* p = strstr(xml, "<VIN>");
  if (!p) return false;
  p += 5;
  int n = 0;
  while (p[n] && p[n] != '<' && n < 17) { vin[n] = p[n]; n++; }
  vin[n] = 0;
  return n == 17;
}

void factory_plan_module(const AbModule& live, const AbModule& fact, bool critical, bool expert, FrModule& out) {
  out.layoutOk = fact.count > 0;
  out.lines = out.diff = 0;
  for (int k = 0; k < fact.count; k++) {
    const AbBlock& fb = fact.blocks[k];
    const AbBlock* lb = const_cast<AbModule&>(live).find(fb.block);
    if (!lb || lb->len < fb.len) { out.layoutOk = false; continue; }
    int lines = ab_line_count(fb);
    for (int ln = 1; ln <= lines; ln++) {
      int off = (ln - 1) * AB_LINE_BYTES, len = ab_line_len(fb, ln);
      out.lines++;
      if (memcmp(lb->data + off, fb.data + off, len) != 0) out.diff++;
    }
  }
  out.include = false;
  out.forceable = false;
  char b[128];
  if (!out.layoutOk) {
    out.reason = "Different block layout than factory - this is not the original module type. Not touched.";
  } else if (out.diff == 0) {
    out.reason = "Already factory";
  } else if (critical && !expert) {
    snprintf(b, sizeof(b), "%d of %d lines differ. Safety/powertrain module - turn on Expert mode to include it.", out.diff, out.lines);
    out.reason = b;
  } else if (out.lines >= 4 && out.diff * 100 / out.lines > 60) {
    snprintf(b, sizeof(b), "%d of %d lines differ - looks like a swapped/converted module. Skipped unless you include it.",
             out.diff, out.lines);
    out.reason = b;
    out.forceable = true;
  } else {
    snprintf(b, sizeof(b), "%d of %d line%s will go back to factory", out.diff, out.lines, out.lines == 1 ? "" : "s");
    out.reason = b;
    out.include = true;
    out.forceable = true;
  }
}

int factory_apply(AbModule& live, const AbModule& fact) {
  int n = 0;
  for (int k = 0; k < fact.count; k++) {
    const AbBlock& fb = fact.blocks[k];
    AbBlock* lb = live.find(fb.block);
    if (!lb || lb->len < fb.len) continue;
    int lines = ab_line_count(fb);
    for (int ln = 1; ln <= lines; ln++) {
      int off = (ln - 1) * AB_LINE_BYTES, len = ab_line_len(fb, ln);
      if (memcmp(lb->data + off, fb.data + off, len) == 0) continue;
      memcpy(lb->data + off, fb.data + off, len);
      n++;
    }
  }
  return n;
}
