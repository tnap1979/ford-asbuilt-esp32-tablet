// Host tests for the ported cluster driver, telemetry ingest, seed/key, and the
// security-access unlock path through ab_write_module.
#include "asbuilt.h"
#include "cluster_driver.h"
#include "ford_seedkey.h"
#include "sim_ingest.h"
#include "uds.h"
#include "../../lib/fab_sim/src/fake_ecu.h"
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>

static int g_fail = 0, g_pass = 0;
#define CHECK(c) do{ if(c) g_pass++; else {g_fail++; printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#c);} }while(0)

struct Cap { std::map<uint32_t, std::vector<uint8_t>> last; int n = 0; };
static void cap(uint32_t id, const uint8_t* d, uint8_t len, void* u) {
  Cap* c = (Cap*)u; c->last[id] = std::vector<uint8_t>(d, d + len); c->n++;
}

static C2SimState mkstate() {
  C2SimState st; memset(&st, 0, sizeof(st));
  st.power_state = POWER_RUN; st.power_change_ms = 0;
  st.rpm = 3000; st.speed_kph_x100 = 6000; st.gear = 4; st.fuel_pct = 75;
  st.coolant_temp_c = 90; st.boost_kpa_x10 = 1500; st.theme = C2_THEME_SPORT;
  st.dimmer_lvl = 18; st.day_night_mode = 1;
  return st;
}

static void test_seedkey() {
  // LFSR is deterministic; a second run of the same seed gives the same key.
  uint8_t s3[3] = {0x12, 0x34, 0x56}, k1[3], k2[3];
  CHECK(ford_seed_to_key(1, s3, 3, k1, 3) == 3);
  CHECK(ford_seed_to_key(1, s3, 3, k2, 3) == 3);
  CHECK(memcmp(k1, k2, 3) == 0);
  // 16-byte HMAC key, levels 1 and 3 differ (different secrets).
  uint8_t s16[16]; for (int i = 0; i < 16; i++) s16[i] = i * 7 + 3;
  uint8_t ka[16], kb[16];
  CHECK(ford_seed_to_key(0x01, s16, 16, ka, 16) == 16);
  CHECK(ford_seed_to_key(0x03, s16, 16, kb, 16) == 16);
  CHECK(memcmp(ka, kb, 16) != 0);
  CHECK(ford_seed_is_zero((const uint8_t*)"\0\0\0", 3));
  uint8_t bad[8]; CHECK(ford_seed_to_key(1, s3, 8, bad, 8) == 0);  // unknown seed length
}

static void progress(int, const char*, void*) {}

static void test_unlock() {
  // A module that requires security access (16-byte C2 seed) for writes.
  FakeCar car;
  FakeEcu e; e.addr = 0x720;
  e.dids[0xF188] = std::vector<uint8_t>{'J','S','7','T'};
  for (int b = 0; b < 4; b++) e.dids[(uint16_t)(0xDE00 + b)] = std::vector<uint8_t>(8, (uint8_t)(b + 1));
  e.needSecurityForWrite = true; e.secSeedLen = 16;
  car.ecus.push_back(e);
  IsoTpUds t(car);

  // Direct security access returns ok and leaves the module unlocked.
  CHECK(uds_security_access(t, 0x720, 0x03).ok());
  CHECK(car.find(0x720)->unlocked);
  car.find(0x720)->unlocked = false;

  // Full write flow: ab_write_module must unlock, then the write sticks.
  AbModule* m = new AbModule();
  CHECK(ab_read_module(t, 0x720, *m, progress, nullptr) == 4);
  m->blocks[0].data[0] ^= 0xFF;
  AbWriteResult w = ab_write_module(t, *m, false, progress, nullptr);
  CHECK(w.written == 1 && w.failedBlock == 0);
  CHECK(car.find(0x720)->dids[0xDE00][0] == m->blocks[0].data[0]);

  // Legacy 3-byte LFSR seed path also unlocks.
  car.find(0x720)->unlocked = false;
  car.find(0x720)->secSeedLen = 3;
  CHECK(uds_unlock_for_write(t, 0x720));

  // Wrong algorithm (module wants 16B but we only know 3B) -> stays locked, write fails 0x33.
  car.find(0x720)->unlocked = false;
  car.find(0x720)->secSeedLen = 7;  // length neither 3 nor 16: key unknown
  CHECK(!uds_unlock_for_write(t, 0x720));
  delete m;
}

static void test_ingest() {
  C2SimState st = mkstate();
  st.power_state = POWER_RUN;
  // Build a 324-byte Forza Horizon packet with known fields.
  uint8_t pkt[324]; memset(pkt, 0, sizeof(pkt));
  int32_t race = 1; memcpy(pkt + 0, &race, 4);
  float rpm = 4500; memcpy(pkt + 16, &rpm, 4);
  float spd = 30.0f; memcpy(pkt + 256, &spd, 4);   // 30 m/s
  float boost = 10.0f; memcpy(pkt + 284, &boost, 4);
  float fuel = 0.5f; memcpy(pkt + 288, &fuel, 4);
  pkt[315] = 255; pkt[319] = 3;                     // full throttle, gear 3
  SimIngestResult r = sim_apply_forza(pkt, 324, st);
  CHECK(r.applied);
  CHECK(st.rpm == 4500);
  CHECK(st.speed_kph_x100 == (uint16_t)(30.0f * 360.0f));  // 10800
  CHECK(st.gear == 3 && st.throttle_pct == 100 && st.fuel_pct == 50);
  CHECK(st.boost_kpa_x10 > 1013);  // boosted above atmospheric

  // Serial frame round-trips through the checksum.
  SimTelemetryFrame f; memset(&f, 0, sizeof(f));
  f.magic0 = SIM_PROTO_MAGIC_0; f.magic1 = SIM_PROTO_MAGIC_1; f.msg_type = SIM_MSG_TELEMETRY; f.len = 24;
  f.data.rpm = 2200; f.data.speed_kph_x10 = 500; f.data.gear = 5; f.data.fuel_pct = 60;
  f.tail0 = SIM_PROTO_TAIL_0; f.tail1 = SIM_PROTO_TAIL_1;
  f.checksum = sim_calc_checksum((const uint8_t*)&f.data, sizeof(SimTelemetryPayload));
  CHECK(sim_apply_serial(f, st).applied);
  CHECK(st.rpm == 2200 && st.speed_kph_x100 == 5000 && st.gear == 5);
  f.checksum ^= 0xFF;  // corrupt -> rejected
  CHECK(!sim_apply_serial(f, st).applied);
}

static void test_drivers() {
  C2SimState st = mkstate();
  ClusterDriver c2; c2.profile = CLUSTER_C2;
  Cap a; cluster_tick(c2, st, 1000, false, cap, &a);  // t=1000 fires every bucket
  // Core gauge frames must be present and RPM/speed must be encoded.
  CHECK(a.last.count(0x201) && a.last.count(0x204) && a.last.count(0x230) && a.last.count(0x420) && a.last.count(0x424));
  CHECK(get_be_bits(a.last[0x201].data(), 7, 13) == 1500);  // 3000 rpm / 2
  Cap q; cluster_tick(c2, st, 1100, true, cap, &q);  // bus-quiet suppresses everything
  CHECK(q.n == 0);

  ClusterDriver cg; cg.profile = CLUSTER_CGEA;
  Cap b; cluster_tick(cg, st, 1000, false, cap, &b);
  CHECK(b.last.count(0x201) && b.last.count(0x230) && b.last.count(0x156) && b.last.count(0x433) && b.last.count(0x3B3));
  CHECK(get_be_bits(b.last[0x201].data(), 7, 13) == 1500);          // RPM
  CHECK(get_be_bits(b.last[0x201].data(), 23, 16) == 6000);         // speed x100
  // coolant 90C -> raw 150 at 7|8 (offset -60)
  CHECK(get_be_bits(b.last[0x156].data(), 7, 8) == 150);
  // ignition RUN -> 3 at 7|4
  CHECK(get_be_bits(b.last[0x3B3].data(), 7, 4) == 3);
  // fuel 75% -> raw ~ (75+5.22)/0.108696 = 738
  uint32_t fr = (uint32_t)get_be_bits(b.last[0x433].data(), 7, 10);
  CHECK(fr >= 735 && fr <= 741);

  // Power OFF: a bench frame set zeroes the moving gauges.
  st.power_state = POWER_OFF;
  Cap c; cluster_tick(cg, st, 2000, false, cap, &c);
  CHECK(get_be_bits(c.last[0x201].data(), 7, 13) == 0);
}

int main() {
  printf("seed/key\n"); test_seedkey();
  printf("security unlock + write flow\n"); test_unlock();
  printf("telemetry ingest\n"); test_ingest();
  printf("cluster drivers (C2 + CGEA)\n"); test_drivers();
  printf("\n%d passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
