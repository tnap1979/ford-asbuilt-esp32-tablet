// Generic ELM327-type adapters: the engine's UDS path through the adapter emulator on the
// demo car, for a genuine-style ELM327, a cheap clone and an OBDLink/STN chip.
#include "elm327.h"
#include "fake_ecu.h"
#include "fake_elm.h"
#include "uds.h"
#include <stdio.h>
#include <string.h>

static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)

static void run(FakeElm::Kind kind, const char* name) {
  FakeCar car;
  fake_car_build_demo(car, "3FA6P0VP8HR345192");
  FakeElm elm(car, kind);
  ElmTransport t(elm);
  char detail[96];
  bool up = t.init(detail, sizeof(detail));
  CHECK(up);
  printf("  %-6s init: %s\n", name, detail);
  CHECK(t.isStn() == (kind == FakeElm::Stn));

  // VIN (multi-frame reply from the PCM, assembled from raw frames)
  char vin[18] = "";
  CHECK(uds_read_vin(t, vin));
  CHECK(!strcmp(vin, "3FA6P0VP8HR345192"));

  // As-built block 1 of the BCM: multi-frame reply
  uint8_t ab[64];
  UdsReply r = uds_read_did(t, 0x726, 0xDE00, ab, sizeof(ab));
  CHECK(r.ok() && r.len >= 10);
  // Write it back with one digit changed: a 13-byte request = multi-frame TX
  uint8_t nb[64];
  memcpy(nb, ab, r.len);
  nb[1] ^= 0x10;
  CHECK(uds_unlock_for_write(t, 0x726));
  UdsReply w = uds_write_did(t, 0x726, 0xDE00, nb, r.len);
  CHECK(w.ok());
  uint8_t back[64];
  UdsReply rb = uds_read_did(t, 0x726, 0xDE00, back, sizeof(back));
  CHECK(rb.ok() && rb.len == r.len && !memcmp(back, nb, r.len));

  // Fault codes
  DtcCode codes[32];
  int n = uds_read_dtcs(t, 0x726, 0xFF, codes, 32);
  CHECK(n >= 0);

  // A module that isn't on the bus: clean timeout, no hang
  uint8_t x[16];
  UdsReply none = uds_read_did(t, 0x7A1, 0xF188, x, sizeof(x), 200);
  CHECK(!none.ok());

  // Response pending (0x78) before the real answer
  FakeEcu* bcm = car.find(0x726);
  if (bcm) bcm->pendingBeforeAnswer = 2;
  UdsReply pr = uds_read_did(t, 0x726, 0xDE00, back, sizeof(back));
  CHECK(pr.ok() && pr.len == r.len);
  if (bcm) bcm->pendingBeforeAnswer = 0;

  // Adapter unplugged mid-session
  elm.dead = true;
  UdsReply gone = uds_read_did(t, 0x726, 0xDE00, back, sizeof(back));
  CHECK(!gone.ok());
  printf("  %-6s adapter commands used: %d\n", name, elm.commands);
}

int main() {
  run(FakeElm::Elm, "ELM327");
  run(FakeElm::Clone, "clone");
  run(FakeElm::Stn, "STN");
  printf("test_elm: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
