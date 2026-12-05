// Car controls: picking a learned button from a dongle capture, persistence, wire format.
#include "../../src/app/controls.h"
#include <stdio.h>
#include <string.h>
static int fails = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); } } while (0)
int main() {
  // capture: a noisy message (lots of bits) and a button message (1 bit) - dongle sorts fewest first
  LearnHit h[3];
  h[0].id = 0x3B2; h[0].count = 50; h[0].mask[2] = 0x08; h[0].first[2] = 0x00; h[0].alt[2] = 0x08; h[0].alt[0] = 0x55;
  h[1].id = 0x201; h[1].count = 500; memset(h[1].mask, 0xFF, 4);
  CtrlButton b;
  char why[128];
  CHECK(ctrl_pick(h, 2, 5000, b, why, sizeof(why)));
  CHECK(b.id == 0x3B2 && b.mask[2] == 0x08 && b.value[2] == 0x08 && b.value[0] == 0 && b.bits == 1);
  CHECK(b.intervalMs == 100);
  CHECK(strstr(why, "3B2") != nullptr);
  // nothing pressed
  CHECK(!ctrl_pick(h, 0, 5000, b, why, sizeof(why)) && strstr(why, "Nothing changed"));
  // only noise (> 16 bits) -> refuse
  CHECK(!ctrl_pick(h + 1, 1, 5000, b, why, sizeof(why)));
  // multi-bit encoded button (e.g. a 4-bit code = 0x3)
  LearnHit m; m.id = 0x2A4; m.count = 25; m.mask[5] = 0x0F; m.alt[5] = 0x93;
  CHECK(ctrl_pick(&m, 1, 5000, b, why, sizeof(why)) && b.value[5] == 0x03 && b.intervalMs == 200);
  // persistence round trip
  CtrlButton set[32];
  set[0] = b;
  set[ctrl_slot_index("temp_up")] = b;
  std::string t = ctrl_serialize(set, 32);
  CtrlButton back[32];
  ctrl_parse(t.c_str(), back, 32);
  CHECK(back[0].learned && back[0].id == 0x2A4 && back[0].mask[5] == 0x0F && back[0].value[5] == 0x03);
  CHECK(back[ctrl_slot_index("temp_up")].learned && !back[1].learned);
  // wire format of a BR_LEARN fetch reply
  uint8_t p[2 + 30];
  memset(p, 0, sizeof(p));
  p[0] = 0; p[1] = 1;
  p[2] = 0xB2; p[3] = 0x03; p[4] = 50; p[5] = 0; p[6] = 8;
  p[2 + 5 + 8 + 2] = 0x08;      // alt[2]
  p[2 + 5 + 16 + 2] = 0x08;     // mask[2]
  p[2 + 29] = 3;                // edges (presses)
  LearnHit got[4];
  uint8_t ph = 9;
  CHECK(bridge_parse_learn(p, sizeof(p), got, 4, &ph) == 1 && ph == 0);
  CHECK(got[0].id == 0x3B2 && got[0].count == 50 && got[0].mask[2] == 0x08 && got[0].alt[2] == 0x08 && got[0].edges == 3);
  CHECK(bridge_parse_learn(p, 10, got, 4, &ph) == -1);   // truncated
  // safety: no driving controls among the slots
  for (int i = 0; i < kCtrlSlotCount; i++) {
    const char* k = kCtrlSlots[i].key;
    CHECK(!strstr(k, "cruise") && !strstr(k, "lane") && !strstr(k, "brake") && !strstr(k, "steer"));
  }
  // BR_CAPTURE fetch wire format: {running,ovf,totalLo,totalHi,n, n x [id2,dlc,data8,t2]}
  {
    uint8_t cp[5 + 13 * 2];
    memset(cp, 0, sizeof(cp));
    cp[0] = 1; cp[1] = 0; cp[2] = 2; cp[3] = 0; cp[4] = 2;   // running, no ovf, total 2, 2 here
    cp[5] = 0xB3; cp[6] = 0x03; cp[7] = 8; cp[5 + 3] = 0x40; cp[5 + 11] = 0xA0; cp[5 + 12] = 0x04;  // 0x3B3, t=0x4A0
    cp[18] = 0xC4; cp[19] = 0x03; cp[20] = 8;                 // 0x3C4
    CaptureFrame cf[4];
    bool run = false, ov = true; int tot = 0;
    int cn = bridge_parse_capture(cp, sizeof(cp), cf, 4, &run, &ov, &tot);
    CHECK(cn == 2 && run && !ov && tot == 2);
    CHECK(cf[0].id == 0x3B3 && cf[0].dlc == 8 && cf[0].data[0] == 0x40 && cf[0].tRelMs == 0x04A0);
    CHECK(cf[1].id == 0x3C4);
    CHECK(bridge_parse_capture(cp, 3, cf, 4, &run, &ov, &tot) == -1);   // truncated header
  }
  printf("test_controls: %d checks, %d failed\n", checks, fails);
  return fails ? 1 : 0;
}
