// Host test for the Auto-Fix engine using the real factory file for 3FA6P0VP8HR345192 and
// the as-built values written during the Mondeo digital-cluster conversion (Oct 2026).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include "asbuilt.h"
#include "../../src/app/autofix.h"

static int g_fail = 0, g_ok = 0;
#define CHECK(c, ...) do { if (c) g_ok++; else { g_fail++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static char* slurp(const char* p) {
  FILE* f = fopen(p, "rb"); if (!f) return nullptr;
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  char* b = (char*)malloc(n + 1); size_t r = fread(b, 1, n, f); b[r] = 0; fclose(f); return b;
}
static std::string line(uint16_t a, AbModule& m, int blk, int ln) {
  char o[64]; ab_format_line(a, *m.find(blk), ln, o, sizeof(o)); return o;
}
static bool present783(uint16_t a, void*) { return a == 0x783; }

int main(int argc, char** argv) {
  if (argc < 2) { printf("usage: test_autofix <factory.ab>\n"); return 2; }
  char* xml = slurp(argv[1]);
  if (!xml) { printf("SKIP: no factory file\n"); return 0; }
  const FixRecipe& R = kFixRecipes[0];
  FixCtx ctx; ctx.modernCluster = true; ctx.present = present783;

  // Cluster: digital conversion left 2A80 FF (front only). Factory file must NOT be used for 720.
  AbModule f720, l720;
  CHECK(ab_import_ford_xml(xml, f720, 0x720) > 0, "factory 720");
  CHECK(ab_import_ford_xml(xml, l720, 0x720) > 0, "live 720");
  const char* bad720[] = {"720-02-02 2A80 FFD4"};
  CHECK(ab_apply_lines(l720, bad720, 1) == 1, "apply bad 720");
  std::vector<std::string> fnd;
  int n = autofix_eval(R, 0x720, l720, &f720, ctx, fnd);
  CHECK(n == 1, "720 changes %d", n);
  CHECK(line(0x720, l720, 2, 2).find("3A80 FFE4") != std::string::npos, "720 got %s", line(0x720, l720, 2, 2).c_str());
  // Original-style cluster: rule is skipped.
  FixCtx old = ctx; old.modernCluster = false;
  AbModule l720b; ab_import_ford_xml(xml, l720b, 0x720); ab_apply_lines(l720b, bad720, 1);
  fnd.clear();
  CHECK(autofix_eval(R, 0x720, l720b, &f720, old, fnd) == 0, "old cluster skipped");

  // SYNC: DSP off (2A2A), B-car on / SDLC removed (0060). Climate digit (06) must be kept.
  AbModule f7d0, l7d0;
  ab_import_ford_xml(xml, f7d0, 0x7D0); ab_import_ford_xml(xml, l7d0, 0x7D0);
  const char* bad7d0[] = {"7D0-01-01 2A2A 0503 063B", "7D0-02-01 4341 0101 0060"};
  CHECK(ab_apply_lines(l7d0, bad7d0, 2) == 2, "apply bad 7D0");
  fnd.clear();
  n = autofix_eval(R, 0x7D0, l7d0, &f7d0, ctx, fnd);
  CHECK(n == 3, "7D0 changes %d", n);
  CHECK(line(0x7D0, l7d0, 1, 1).find("AA2A 0503 06BB") != std::string::npos, "7D0-01-01 got %s", line(0x7D0, l7d0, 1, 1).c_str());
  CHECK(line(0x7D0, l7d0, 2, 1).find("4341 0101 C020") != std::string::npos, "7D0-02-01 got %s", line(0x7D0, l7d0, 2, 1).c_str());
  // Without a factory file: DSP + display + B-car-off still fixed, SDLC left alone.
  AbModule l7d0b; ab_import_ford_xml(xml, l7d0b, 0x7D0); ab_apply_lines(l7d0b, bad7d0, 2);
  fnd.clear();
  n = autofix_eval(R, 0x7D0, l7d0b, nullptr, ctx, fnd);
  CHECK(n == 2, "7D0 no-factory changes %d", n);
  CHECK(line(0x7D0, l7d0b, 2, 1).find("4341 0101 40A0") != std::string::npos, "no-factory 7D0-02-01 got %s", line(0x7D0, l7d0b, 2, 1).c_str());

  // PAM: one line altered -> restored from factory; untouched PAM -> no change.
  AbModule f736, l736;
  ab_import_ford_xml(xml, f736, 0x736); ab_import_ford_xml(xml, l736, 0x736);
  fnd.clear();
  CHECK(autofix_eval(R, 0x736, l736, &f736, ctx, fnd) == 0, "clean PAM untouched");
  const char* bad736[] = {"736-03-01 0F00 4218 00"};
  ab_apply_lines(l736, bad736, 1);
  fnd.clear();
  CHECK(autofix_eval(R, 0x736, l736, &f736, ctx, fnd) == 1, "PAM restored");
  // The real car (Dec 2026): 736-03-01 0700 (all park aid off) + 736-04-01 0760.
  AbModule car736; ab_import_ford_xml(xml, car736, 0x736);
  const char* car[] = {"736-03-01 0700 4218 A2", "736-04-01 0760 2000 C9"};
  ab_apply_lines(car736, car, 2);
  std::vector<std::string> f2;
  CHECK(autofix_eval(R, 0x736, car736, &f736, ctx, f2) == 2, "car PAM fixes");
  CHECK(line(0x736, car736, 3, 1).find("0000 4218 9B") != std::string::npos && line(0x736, car736, 4, 1).find("0740 2000 A9") != std::string::npos, "car PAM lines");
  for (auto& s2 : f2) printf("%s\n", s2.c_str());
  CHECK(line(0x736, l736, 3, 1).find("0000 4218 9B") != std::string::npos, "736 got %s", line(0x736, l736, 3, 1).c_str());
  for (auto& s : fnd) printf("%s\n", s.c_str());

  // ---- Factory restore planning ----
  char vin[18];
  CHECK(ab_xml_vin(xml, vin) && !strcmp(vin, "3FA6P0VP8HR345192"), "xml vin %s", vin);
  CHECK(!ab_xml_vin("<AS_BUILT_DATA></AS_BUILT_DATA>", vin), "no vin");
  // Converted Mondeo cluster: most lines differ -> skipped by default, user may include.
  AbModule mond; ab_import_ford_xml(xml, mond, 0x720);
  const char* conv[] = {"720-01-01 CF27 7E68 F6FB", "720-01-02 0E1F 9920", "720-02-01 79B4 3C55 1E0C", "720-02-02 2A80 FFD4",
                        "720-03-02 888C 2868", "720-04-01 E280 03C0 0051", "720-04-02 4341 02B3", "720-05-01 C038 0100 0026",
                        "720-05-02 7000 009E", "720-06-01 69B7 8000 A06E", "720-06-02 4C00 007B", "720-07-01 0001 0054 40C4",
                        "720-07-02 B100 8364"};
  ab_apply_lines(mond, conv, 13);
  FrModule fm;
  factory_plan_module(mond, f720, false, false, fm);
  CHECK(fm.layoutOk && !fm.include && fm.forceable && fm.diff >= 10, "converted cluster plan diff=%d inc=%d", fm.diff, fm.include);
  // PAM with one wrong line -> included.
  FrModule pm;
  AbModule p2; ab_import_ford_xml(xml, p2, 0x736); ab_apply_lines(p2, bad736, 1);
  factory_plan_module(p2, f736, false, false, pm);
  CHECK(pm.include && pm.diff == 1, "pam plan diff=%d", pm.diff);
  CHECK(factory_apply(p2, f736) == 1 && line(0x736, p2, 3, 1).find("0000 4218 9B") != std::string::npos, "factory_apply");
  // Critical module without expert -> not included.
  FrModule cm;
  AbModule p3; ab_import_ford_xml(xml, p3, 0x736); ab_apply_lines(p3, bad736, 1);
  factory_plan_module(p3, f736, true, false, cm);
  CHECK(!cm.include, "critical needs expert");
  // Different layout (block missing) -> never touched.
  AbModule empty; empty.addr = 0x736;
  FrModule em;
  factory_plan_module(empty, f736, false, true, em);
  CHECK(!em.layoutOk && !em.include && !em.forceable, "layout mismatch");

  // ---- TPMS off / on with the car's real lines ----
  {
    int offI = autofix_find("TPMS OFF"), onI = autofix_find("TPMS ON");
    CHECK(offI >= 0 && onI >= 0, "tpms recipes");
    AbModule bcm; ab_import_ford_xml(xml, bcm, 0x726);
    AbModule ipc; ab_import_ford_xml(xml, ipc, 0x720);
    AbModule sync; ab_import_ford_xml(xml, sync, 0x7D0);
    const char* ipcCar[] = {"720-04-01 2495 03C0 01A9"};
    const char* syncCar[] = {"7D0-08-01 60C4 0280 73F9"};
    ab_apply_lines(ipc, ipcCar, 1); ab_apply_lines(sync, syncCar, 1);
    std::string b0 = line(0x726, bcm, 8, 1), i0 = line(0x720, ipc, 4, 1), s0 = line(0x7D0, sync, 8, 1);
    std::vector<std::pair<std::string, uint8_t>> mem;
    FixCtx off = ctx; off.saveOut = &mem;
    std::vector<std::string> f;
    int n = autofix_eval(kFixRecipes[offI], 0x726, bcm, nullptr, off, f) + autofix_eval(kFixRecipes[offI], 0x720, ipc, nullptr, off, f) +
            autofix_eval(kFixRecipes[offI], 0x7D0, sync, nullptr, off, f);
    CHECK(n == 4, "tpms off changes %d", n);
    CHECK(line(0x726, bcm, 8, 1).find("0001 0000") != std::string::npos, "bcm off %s", line(0x726, bcm, 8, 1).c_str());
    CHECK(line(0x720, ipc, 4, 1).find("2015 03C0") != std::string::npos, "ipc off %s", line(0x720, ipc, 4, 1).c_str());
    CHECK(line(0x7D0, sync, 8, 1).find("6084 0280") != std::string::npos, "sync off %s", line(0x7D0, sync, 8, 1).c_str());
    // Round trip through the saved file.
    std::string txt = autofix_saved_serialize(mem);
    std::vector<std::pair<std::string, uint8_t>> back;
    autofix_saved_parse(txt.c_str(), back);
    CHECK(back.size() == mem.size(), "saved roundtrip");
    FixCtx on = ctx; on.saved = &back;
    f.clear();
    n = autofix_eval(kFixRecipes[onI], 0x726, bcm, nullptr, on, f) + autofix_eval(kFixRecipes[onI], 0x720, ipc, nullptr, on, f) +
        autofix_eval(kFixRecipes[onI], 0x7D0, sync, nullptr, on, f);
    CHECK(n == 4, "tpms on changes %d", n);
    CHECK(line(0x726, bcm, 8, 1) == b0 && line(0x720, ipc, 4, 1) == i0 && line(0x7D0, sync, 8, 1) == s0, "tpms restored exactly");
    // Second OFF on an already-off car changes nothing.
    autofix_eval(kFixRecipes[offI], 0x726, bcm, nullptr, off, f);
    AbModule bcm2 = bcm; const char* offl[] = {"726-08-01 0001 0000 37"};
    ab_apply_lines(bcm2, offl, 1); f.clear();
    CHECK(autofix_eval(kFixRecipes[offI], 0x726, bcm2, nullptr, ctx, f) == 0, "already off");
    printf("TPMS: %s | %s | %s\n", b0.c_str(), i0.c_str(), s0.c_str());
  }

  printf("autofix: %d ok, %d failed\n", g_ok, g_fail);
  free(xml);
  return g_fail ? 1 : 0;
}
