// Plain-English as-built explanations: prints real examples and checks the basics.
#include "../../src/app/ab_explain.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)
static char* slurp(const char* p) {
  FILE* f = fopen(p, "rb"); if (!f) return nullptr;
  fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
  char* b = (char*)malloc(n + 1); size_t g = fread(b, 1, n, f); b[g] = 0; fclose(f); return b;
}
int main(int argc, char** argv) {
  bool verbose = argc > 1;
  CHECK(ab_plain_title("PA Trailer Connect Cfg") == "Perimeter alarm Trailer Connect");
  CHECK(ab_plain_title("BBS Vehicle Horn Sound Cfg") == "Battery-backed siren Vehicle Horn Sound");
  CHECK(ab_plain_title("Tire Pressure Monitor") == "Tire Pressure Monitor");
  CHECK(ab_plain_category("Battery_Management_System") == "Battery management system");
  AbDb db;
  CHECK(db.load(slurp("data/db/bcm-database-2017-cgea-1-3.fabdb")));
  // 726-01-01 and 726-08-01 from the 2017 Fusion
  AbBlock b1{}; b1.block = 1; b1.len = 10;
  const uint8_t d1[10] = {0x01, 0x11, 0x01, 0x01, 0x10, 0x00, 0x10, 0x10, 0x00, 0x00};
  memcpy(b1.data, d1, 10); memcpy(b1.orig, d1, 10);
  int crash = -1, alarm = -1;
  for (size_t i = 0; i < db.features().size(); i++) {
    const AbFeature& f = db.features()[i];
    if (f.block == 1 && f.line == 1 && f.startNib == 3) crash = (int)i;
    if (f.block == 1 && f.line == 1 && f.startNib == 1) alarm = (int)i;
  }
  CHECK(crash >= 0 && alarm >= 0);
  CHECK(ab_feature_kind(db, db.features()[crash]) == AbKind::OnOff);
  CHECK(ab_feature_kind(db, db.features()[alarm]) == AbKind::Choice);
  std::string e = ab_explain(db, db.features()[crash], b1, 0x726);
  CHECK(e.find("on/off") != std::string::npos);
  CHECK(e.find("726-01-01, digit 4") != std::string::npos);
  // change a digit -> explanation mentions the old value
  ab_digit_set(b1, 1, 3, 0);
  CHECK(ab_digit_get(b1, 1, 3) == 0 && ab_digit_get(b1, 1, 3, true) == 1);
  std::string e2 = ab_explain(db, db.features()[crash], b1, 0x726);
  CHECK(e2.find("When read from the car it was: Enabled") != std::string::npos);
  CHECK(ab_digit_try(db, b1, 1, 3, 1) == "Enabled");
  CHECK(ab_features_at(db, 1, 1, 3).size() == 1);
  std::string de = ab_digit_explain(db, b1, 0x726, 1, 3);
  CHECK(de.find("Digit 4 of 726-01-01 is 0 (was 1") != std::string::npos);
  CHECK(ab_digit_explain(db, b1, 0x726, 1, 0).find("No database entry") != std::string::npos);
  if (verbose) {
    printf("--- %s\n%s\n\n--- %s\n%s\n\n--- digit\n%s\n\n", db.features()[alarm].title, ab_explain(db, db.features()[alarm], b1, 0x726).c_str(),
           db.features()[crash].title, e2.c_str(), de.c_str());
    int shown = 0;
    for (size_t i = 0; i < db.features().size() && shown < 25; i += 19, shown++)
      printf("%-40s -> %s\n", db.features()[i].title, ab_plain_title(db.features()[i].title).c_str());
  }
  printf("test_explain: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
