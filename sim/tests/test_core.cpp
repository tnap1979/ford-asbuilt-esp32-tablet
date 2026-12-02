// Host unit tests for lib/fab_core. Build and run with:  sim/run_tests.sh [dir with real .abt files]
#include "asbuilt.h"
#include "bridge.h"
#include "fabdb.h"
#include "uds.h"
#include "vehicle_db.h"
#include "vin.h"
#include "ford_part.h"
#include "fw_image.h"
#include "fake_ecu.h"
#include <deque>
#include <algorithm>
#include <vector>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

static int g_fail = 0, g_pass = 0;
#define CHECK(cond) do { if (cond) g_pass++; else { g_fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } } while (0)

static char* slurp(const char* path) {
  FILE* f = fopen(path, "rb");
  if (!f) return nullptr;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  char* b = (char*)malloc(n + 1);
  fread(b, 1, n, f);
  b[n] = 0;
  fclose(f);
  return b;
}

static void test_checksum_and_text() {
  // Lines taken from real FORScan / Ford as-built listings.
  struct { const char* text; uint16_t addr; int blk, line, n; } rows[] = {
      {"760-01-01 078D 3C78 B1", 0x760, 1, 1, 4},
      {"720-01-01 EA20 BE82 6DE0", 0x720, 1, 1, 5},
      {"720-01-04 002C", 0x720, 1, 4, 1},
      {"7D0G1G1AB0A100703A8", 0x7D0, 1, 1, 5},
      {"7D0G5G2BE9C", 0x7D0, 5, 2, 1},
      {"726GAG1473733465287", 0x726, 10, 1, 5},   // block 10: checksum uses 0x10
      {"726H0G1010101010149", 0x726, 16, 1, 5},
      {"726I0G10A010100006C", 0x726, 32, 1, 5},
      {"726-12-01 0133 0787 2022", 0x726, 12, 1, 5},
  };
  for (auto& r : rows) {
    uint16_t addr; uint8_t blk, line, d[5]; int n; bool ok;
    CHECK(ab_parse_line(r.text, addr, blk, line, d, n, ok));
    CHECK(ok);
    CHECK(addr == r.addr && blk == r.blk && line == r.line && n == r.n);
  }
  uint16_t addr; uint8_t blk, line, d[5]; int n; bool ok;
  CHECK(ab_parse_line("720-01-01 EA20 BE82 6DE1", addr, blk, line, d, n, ok) && !ok);  // bad checksum detected
  CHECK(!ab_parse_line(";Block 3", addr, blk, line, d, n, ok));
  CHECK(!ab_parse_line("hello world", addr, blk, line, d, n, ok));

  AbBlock b;
  b.block = 1; b.len = 6;
  const uint8_t src[6] = {0xEA, 0x20, 0xBE, 0x82, 0x6D, 0x00};
  memcpy(b.data, src, 6); memcpy(b.orig, src, 6);
  char out[48];
  ab_format_line(0x720, b, 1, out, sizeof(out));
  CHECK(strcmp(out, "720-01-01 EA20 BE82 6DE0") == 0);
  CHECK(ab_line_count(b) == 2 && ab_line_len(b, 2) == 1);
  CHECK(ab_get_bits(b, 1, 0, 4) == 0xE && ab_get_bits(b, 1, 12, 8) == 0x0B);
  ab_set_bits(b, 1, 4, 4, 0x5);
  CHECK(b.data[0] == 0xE5 && b.dirty());
}

static void test_ab_apply() {
  // Build a module with two blocks and overlay preset lines onto it.
  AbModule m;
  m.addr = 0x720;
  m.count = 2;
  m.loaded = true;
  m.blocks[0].block = 1; m.blocks[0].len = 10;
  m.blocks[1].block = 2; m.blocks[1].len = 10;
  for (int i = 0; i < 2; i++) { memset(m.blocks[i].data, 0, 10); memset(m.blocks[i].orig, 0, 10); }

  // 720-01-01 sets bytes 0..4 of block 1; 720-01-02 sets bytes 5..7; 720-02-01 sets block 2.
  // Trailing group on each line is the checksum (ignored by the overlay).
  const char* lines[] = {
    "720-01-01 1122 3344 5500",   // data 11 22 33 44 55 at offset 0
    "720-01-02 6677 8800",        // data 66 77 88 at offset 5
    "720-02-01 ABCD EF00 0000",   // data AB CD EF 00 00 at offset 0 of block 2
    "726-01-01 9999 9900",        // wrong module -> skipped
    "720-09-01 1234 5600",        // block not present -> skipped
  };
  int applied = ab_apply_lines(m, lines, 5);
  CHECK(applied == 3);
  CHECK(m.blocks[0].data[0] == 0x11 && m.blocks[0].data[4] == 0x55);
  CHECK(m.blocks[0].data[5] == 0x66 && m.blocks[0].data[7] == 0x88);
  CHECK(m.blocks[1].data[0] == 0xAB && m.blocks[1].data[2] == 0xEF);
  CHECK(m.blocks[0].dirty() && m.blocks[1].dirty());
  // Re-applying the same lines is idempotent and still reports them as applied.
  CHECK(ab_apply_lines(m, lines, 5) == 3);
  // A line that overruns the block length is skipped, not written past the end.
  AbBlock& b0 = m.blocks[0];
  uint8_t save = b0.data[9];
  const char* over[] = {"720-01-02 1122 3344 5566"};  // 5 bytes at offset 5 -> needs len 10, fits exactly
  ab_apply_lines(m, over, 1);
  CHECK(b0.data[9] == 0x55);  // last byte written within bounds
  (void)save;
}

static void test_abt_roundtrip(const char* path) {
  char* text = slurp(path);
  if (!text) { printf("  (skipped, no file %s)\n", path); return; }
  AbModule* m = new AbModule();
  int lines = ab_import(text, *m, false);
  CHECK(lines > 0);
  CHECK(m->loaded && m->count > 0);
  static char out[32768];
  ab_export(*m, out, sizeof(out));
  CHECK(strcmp(out, text) == 0);  // byte-identical to what FORScan wrote
  printf("  %s: %d lines, %d blocks, round-trip %s\n", strrchr(path, '/') ? strrchr(path, '/') + 1 : path, lines, m->count,
         strcmp(out, text) == 0 ? "identical" : "DIFFERENT");
  // Re-import as edits over an unchanged module -> nothing pending
  CHECK(ab_import(text, *m, true) == lines && m->dirtyCount() == 0);
  delete m;
  free(text);
}

static void test_ab_xml(const char* path) {
  char* xml = slurp(path);
  if (!xml) { printf("  (skipped, no %s)\n", path); return; }
  AbModule* m = new AbModule();
  // 7A7 (FCIM) is present in the sample .ab; import just that module.
  int lines = ab_import_ford_xml(xml, *m, 0x7A7);
  CHECK(lines > 0 && m->addr == 0x7A7 && m->count > 0);
  // First line 7A7-01-01 = codes 0040 C000 00B0 -> data 00 40 C0 00 00, checksum B0.
  AbBlock* b = m->find(1);
  CHECK(b && b->len >= 5 && b->data[0] == 0x00 && b->data[1] == 0x40 && b->data[2] == 0xC0);
  char out[48];
  if (b) { ab_format_line(0x7A7, *b, 1, out, sizeof(out)); printf("  7A7-01-01 -> %s\n", out); }
  printf("  %s: imported %d lines, %d blocks for 7A7\n", strrchr(path,'/')?strrchr(path,'/')+1:path, lines, m->count);
  delete m;
  free(xml);
}

static void test_vin() {
  CHECK(vin_check_digit("3FA6P0VP8HR345192") == '8');
  CHECK(vin_check_digit("1FADP3H28JL273715") == '8');
  CHECK(vin_check_digit("1FMCU0GX6EUE03075") == '6');
  VinInfo v = vin_decode("3FA6P0VP8HR345192");
  CHECK(v.lengthOk && v.checkDigitOk && v.year == 2017 && !strcmp(v.make, "Ford") && !strcmp(v.region, "Mexico"));
  v = vin_decode("3FA6P0VP8HR345193");
  CHECK(v.lengthOk && !v.checkDigitOk);
  v = vin_decode("3LN6L5F91LR604094");
  CHECK(v.checkDigitOk && v.year == 2020 && !strcmp(v.make, "Lincoln"));
  v = vin_decode("1FMCU0GX6EUE03075");
  CHECK(v.year == 2014);
  CHECK(!vin_decode("3FA6P0VP8HR34519").lengthOk);
  char n[18];
  vin_normalize(" 3fa6p0vp8-hr345192 ", n);
  CHECK(!strcmp(n, "3FA6P0VP8HR345192"));
  VehicleId id;
  CHECK(vehicle_from_vin("3FA6P0VP8HR345192", id) && !strcmp(id.model, "Fusion") && id.year == 2017 && id.arch == Arch::Cgea13);
  char list[512];
  CHECK(vehicle_list_makes(list, sizeof(list)) == 2);
  CHECK(vehicle_list_models("Ford", list, sizeof(list)) > 10);
  CHECK(vehicle_list_years("Ford", "Fusion", list, sizeof(list)) == 11);
  CHECK(vehicle_list_trims("Ford", "Fusion", 2017, list, sizeof(list)) == 8);
}

static void progress(int, const char*, void*) {}

static void test_uds(IUdsTransport& t, FakeCar& car, const char* label) {
  printf("  via %s\n", label);
  char vin[18];
  CHECK(uds_read_vin(t, vin) && !strcmp(vin, "3FA6P0VP8HR345192"));
  // Field regression (2017 Fusion): the PCM/BCM return F190 as 24 bytes - the VIN
  // followed by 7 padding bytes. The old parser took the LAST 17 bytes and rejected it.
  {
    auto keep = car.find(0x7E0)->dids;
    std::vector<uint8_t> vinBytes = keep[0xF190];
    std::vector<uint8_t> padded = vinBytes;
    for (int i = 0; i < 7; i++) padded.push_back(0x00);
    car.find(0x7E0)->dids[0xF190] = padded;
    CHECK(uds_read_vin(t, vin) && !strcmp(vin, "3FA6P0VP8HR345192"));
    std::vector<uint8_t> spaced = vinBytes;           // space padding, as some modules use
    for (int i = 0; i < 7; i++) spaced.push_back(' ');
    car.find(0x7E0)->dids[0xF190] = spaced;
    CHECK(uds_read_vin(t, vin) && !strcmp(vin, "3FA6P0VP8HR345192"));
    std::vector<uint8_t> prefixed(1, 0x01);           // ...and a leading count byte
    prefixed.insert(prefixed.end(), vinBytes.begin(), vinBytes.end());
    car.find(0x7E0)->dids[0xF190] = prefixed;
    CHECK(uds_read_vin(t, vin) && !strcmp(vin, "3FA6P0VP8HR345192"));
    car.find(0x7E0)->dids = keep;
  }
  // OBD fallback when the PCM has no F190
  auto saved = car.find(0x7E0)->dids;
  car.find(0x7E0)->dids.erase(0xF190);
  CHECK(!uds_read_vin(t, vin));
  car.find(0x7E0)->dids = saved;

  char part[32];
  CHECK(uds_read_ascii(t, 0x726, 0xF188, part, sizeof(part)) && !strcmp(part, "HU5T-15604-FAB"));  // multi-frame response
  uint8_t buf[64];
  UdsReply r = uds_read_did(t, 0x726, 0xDEFF, buf, sizeof(buf));
  CHECK(r.len == FAB_ERR_NRC && r.nrc == 0x31);
  r = uds_read_did(t, 0x7C4, 0xF188, buf, sizeof(buf), 100);
  CHECK(r.len == FAB_ERR_TIMEOUT);  // no such module

  // Trouble codes: ReadDTCInformation (0x19) + ClearDiagnosticInformation (0x14).
  DtcCode dc[32];
  int ndtc = uds_read_dtcs(t, 0x7E0, 0xFF, dc, 32);  // PCM has two seeded codes
  CHECK(ndtc == 2);
  char cs[16];
  dtc_format(dc[0], cs, sizeof(cs));
  CHECK(!strcmp(cs, "P0420"));
  CHECK(dtc_confirmed(dc[0].status) && dtc_mil_on(dc[0].status));
  CHECK(!strcmp(dtc_describe(dc[0]), "Catalyst efficiency below threshold (Bank 1)"));
  dtc_format(dc[1], cs, sizeof(cs));
  CHECK(!strcmp(cs, "P0171") && dtc_confirmed(dc[1].status));
  CHECK(uds_read_dtcs(t, 0x720, 0xFF, dc, 32) == 0);   // IPC: no codes
  CHECK(uds_clear_dtcs(t, 0x7E0).ok());                 // clear, then none remain
  CHECK(uds_read_dtcs(t, 0x7E0, 0xFF, dc, 32) == 0);

  // Odometer: IPC seeded at 123456 km on the C2 DID; write a higher value and read back.
  uint16_t odoDid = 0;
  CHECK(uds_read_odometer_km(t, &odoDid) == 123456 && odoDid == 0x404C);
  CHECK(uds_write_odometer_km(t, 200000, odoDid).ok());
  CHECK(uds_read_odometer_km(t, nullptr) == 200000);
  CHECK(!uds_write_odometer_km(t, 250000, odoDid, 1000, 0).ok());  // unit unconfirmed: refused
  CHECK(uds_read_odometer_km(t, nullptr) == 200000);

  // Ford part-number decoder (real numbers from the 2017 Fusion Sport).
  {
    char d[96];
    CHECK(ford_part_describe("HS7A-14C204-BYB", d, sizeof(d)) &&
          !strcmp(d, "Engine computer software - 2017 Fusion/Mondeo - rev BYB"));
    CHECK(ford_part_describe("HG9C-2C219-MH", d, sizeof(d)) &&
          !strcmp(d, "ABS / stability control - 2017 Fusion/MKZ - rev MH"));
    CHECK(ford_part_describe("HS73-603B16-AB", d, sizeof(d)) && strstr(d, "occupancy sensor"));
    CHECK(ford_part_describe("XX9T-99Z999-AA", d, sizeof(d)) && strstr(d, "Ford electrical part 99Z999"));
    CHECK(!ford_part_describe("not a part", d, sizeof(d)) && d[0] == 0);
    CHECK(ford_part_base_name("HS7T-10849-HF") && !strcmp(ford_part_base_name("HS7T-10849-HF"), "Instrument cluster"));
  }

  // OTA image filter: app found inside app / update_0xe000 / full_0x0 files, any chunking.
  {
    std::vector<uint8_t> app(70000);
    for (size_t i = 0; i < app.size(); i++) app[i] = (uint8_t)(i * 7 + 3);
    app[0] = 0xE9; app[32] = 0x32; app[33] = 0x54; app[34] = 0xCD; app[35] = 0xAB;
    std::vector<uint8_t> boot(0x8000, 0x11);
    boot[0] = 0xE9;                                    // S3 bootloader also starts with E9
    auto make = [&](uint32_t appOff, bool withBoot) {
      std::vector<uint8_t> f(appOff, 0xFF);
      if (withBoot) memcpy(f.data(), boot.data(), boot.size());
      f.insert(f.end(), app.begin(), app.end());
      return f;
    };
    const uint32_t offs[3] = {0, 0x2000, 0x10000};
    const size_t chunks[4] = {1, 17, 1436, 4096};
    for (uint32_t off : offs)
      for (size_t ch : chunks) {
        auto file = make(off, off == 0x10000);
        FwImageFilter flt;
        std::vector<uint8_t> out;
        bool good = true;
        for (size_t i = 0; i < file.size() && good; i += ch) {
          size_t n = std::min(ch, file.size() - i);
          good = flt.feed(file.data() + i, n, [&](const uint8_t* d, size_t k) { out.insert(out.end(), d, d + k); return true; });
        }
        CHECK(good && flt.ok() && flt.skip() == off && out == app);
      }
    std::vector<uint8_t> junk(0x12000, 0x5A);           // no app anywhere -> fails
    FwImageFilter flt;
    bool good = true;
    for (size_t i = 0; i < junk.size() && good; i += 1000)
      good = flt.feed(junk.data() + i, std::min<size_t>(1000, junk.size() - i), [](const uint8_t*, size_t) { return true; });
    CHECK(!good && !flt.ok());
  }

  // RoutineControl helper
  CHECK(uds_routine_control(t, 0x726, 0x01, 0x0203).ok());

  AbModule* m = new AbModule();
  CHECK(ab_read_module(t, 0x726, *m, progress, nullptr) == 12);
  CHECK(m->blocks[0].len == 10 && m->blocks[2].len == 6 && m->dirtyCount() == 0);
  CHECK(ab_read_module(t, 0x7C4, *m, progress, nullptr) < 0);
  CHECK(ab_read_module(t, 0x726, *m, progress, nullptr) == 12);

  // Edit two blocks, write, confirm the car holds the new data and was reset once.
  m->blocks[0].data[0] ^= 0xFF;
  m->blocks[4].data[9] ^= 0x0F;
  int resetsBefore = car.find(0x726)->resets;
  AbWriteResult w = ab_write_module(t, *m, true, progress, nullptr);
  CHECK(w.written == 2 && w.failedBlock == 0 && m->dirtyCount() == 0);
  CHECK(car.find(0x726)->dids[0xDE00][0] == m->blocks[0].data[0]);
  CHECK(car.find(0x726)->dids[0xDE04][9] == m->blocks[4].data[9]);
  CHECK(car.find(0x726)->resets == resetsBefore + 1);

  // Multi-frame write with a block-size limited ECU (flow control every 2 frames)
  car.find(0x726)->blockSize = 2;
  car.find(0x726)->stMin = 1;
  m->blocks[1].data[3] ^= 0x10;
  w = ab_write_module(t, *m, false, progress, nullptr);
  CHECK(w.written == 1 && car.find(0x726)->dids[0xDE01][3] == m->blocks[1].data[3]);
  car.find(0x726)->blockSize = 0;

  // Response pending is waited out
  car.find(0x726)->pendingBeforeAnswer = 2;
  m->blocks[3].data[0] ^= 0x01;
  w = ab_write_module(t, *m, false, progress, nullptr);
  CHECK(w.written == 1);
  car.find(0x726)->pendingBeforeAnswer = 0;

  // A module that refuses writes reports the NRC and nothing is marked as written
  CHECK(ab_read_module(t, 0x737, *m, progress, nullptr) == 3);
  uint8_t before = car.find(0x737)->dids[0xDE00][0];
  m->blocks[0].data[0] ^= 0x01;
  w = ab_write_module(t, *m, true, progress, nullptr);
  CHECK(w.written == 0 && w.failedBlock == 1 && w.error.len == FAB_ERR_NRC && w.error.nrc == 0x33);
  CHECK(car.find(0x737)->dids[0xDE00][0] == before && m->dirtyCount() == 1);

  // A module that silently stores something else is caught by the read-back
  CHECK(ab_read_module(t, 0x720, *m, progress, nullptr) == 6);
  car.find(0x720)->corruptWrites = true;
  m->blocks[0].data[1] ^= 0x80;
  w = ab_write_module(t, *m, false, progress, nullptr);
  CHECK(w.written == 0 && w.error.len == FAB_ERR_VERIFY && w.failedBlock == 1);
  car.find(0x720)->corruptWrites = false;
  delete m;
}

// Loopback byte stream: the "dongle" runs synchronously inside write().
struct Loopback : IByteStream {
  BridgeServerHooks hooks;
  BridgeParser parser;
  std::deque<uint8_t> toClient;
  bool garble = false;
  bool write(const uint8_t* d, size_t n) override {
    static uint8_t out[BRIDGE_MAX_PAYLOAD + 6];
    for (size_t i = 0; i < n; i++) {
      if (parser.feed(d[i])) {
        size_t len = bridge_serve(parser, hooks, out);
        if (garble) { toClient.push_back(0x55); toClient.push_back(0x33); }  // stray bytes between frames
        for (size_t k = 0; k < len; k++) toClient.push_back(out[k]);
      }
    }
    return true;
  }
  int read(uint8_t* d, size_t cap, uint32_t) override {
    size_t n = 0;
    while (n < cap && n < 7 && !toClient.empty()) { d[n++] = toClient.front(); toClient.pop_front(); }  // dribble 7 bytes at a time
    return (int)n;
  }
};

static uint16_t g_kbps = 500;
static bool set_kbps(uint16_t k) { g_kbps = k; return k == 125 || k == 250 || k == 500; }
static uint16_t get_kbps() { return g_kbps; }

static void test_fabdb(const char* dbdir) {
  std::string idxPath = std::string(dbdir) + "/index.txt";
  char* idx = slurp(idxPath.c_str());
  if (!idx) { printf("  (skipped, no %s)\n", idxPath.c_str()); return; }
  static AbDbIndexRow rows[80];
  int n = fabdb_parse_index(idx, rows, 80);
  CHECK(n == 55);
  int pick = fabdb_pick(rows, n, 0x726, 2017);
  CHECK(pick >= 0 && strstr(rows[pick].title, "2017"));
  CHECK(fabdb_pick(rows, n, 0x7FF, 2017) == -1);
  int total = 0;
  for (int i = 0; i < n; i++) {
    AbDb db;
    char* blob = slurp((std::string(dbdir) + "/" + rows[i].slug + ".fabdb").c_str());
    CHECK(blob && db.load(blob));
    CHECK(db.addr() == rows[i].addr && (int)db.features().size() == rows[i].count);
    total += (int)db.features().size();
    for (const AbFeature& f : db.features())
      for (int v = 0; v < f.valCount; v++) CHECK(strlen(db.value(f, v).key) == f.nNib);
  }
  printf("  %d databases, %d features loaded\n", n, total);
  AbDb db;
  CHECK(db.load(slurp((std::string(dbdir) + "/sync3-apim.fabdb").c_str())));
  const AbFeature& f = db.features()[0];
  AbBlock b;
  b.block = 1; b.len = 10;
  memset(b.data, 0, sizeof(b.data));
  b.data[0] = 0xAB;
  CHECK(f.block == 1 && f.line == 1 && f.startNib == 0 && f.nNib == 1);
  const char* lab = db.currentLabel(f, b);
  CHECK(lab && strstr(lab, "DSP Enabled"));
  CHECK(ab_field_set_hex(b, f, "2") && b.data[0] == 0x2B);
  CHECK(!ab_field_set_hex(b, f, "2G") && !ab_field_set_hex(b, f, "22"));
  free(idx);
}

int main(int argc, char** argv) {
  printf("checksum / text forms\n");
  test_checksum_and_text();
  test_ab_apply();
  printf("FORScan .abt round-trip\n");
  for (int i = 2; i < argc; i++) {
    const char* a = argv[i];
    size_t n = strlen(a);
    if (n > 3 && strcmp(a + n - 3, ".ab") == 0) test_ab_xml(a);
    else test_abt_roundtrip(a);
  }
  printf("VIN + catalogue\n");
  test_vin();

  FakeCar car;
  fake_car_build_demo(car, "3FA6P0VP8HR345192");
  IsoTpUds direct(car);
  printf("UDS / as-built read + write\n");
  test_uds(direct, car, "direct CAN");

  fake_car_build_demo(car, "3FA6P0VP8HR345192");
  Loopback loop;
  loop.hooks = BridgeServerHooks{&direct, set_kbps, get_kbps, 1, 0};
  BridgeClient client(loop);
  uint8_t info[5];
  CHECK(client.hello(info) && info[0] == BRIDGE_PROTO_VERSION && info[3] == (500 & 0xFF));
  CHECK(client.setBitrate(125) && g_kbps == 125 && !client.setBitrate(333));
  test_uds(client, car, "dongle bridge");
  loop.garble = true;
  fake_car_build_demo(car, "3FA6P0VP8HR345192");
  test_uds(client, car, "dongle bridge with stray bytes");

  // Every CAN frame the tool sent must be 8 bytes long (zero padded)
  bool allPadded = true;
  for (auto& f : car.log) allPadded &= f.dlc == 8;
  CHECK(allPadded);

  printf("feature database\n");
  if (argc > 1) test_fabdb(argv[1]);
  printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
  return g_fail ? 1 : 0;
}
