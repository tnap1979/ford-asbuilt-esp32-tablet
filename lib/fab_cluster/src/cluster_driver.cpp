#include "cluster_driver.h"

// --- CGEA profile -----------------------------------------------------------
static void cgea_emit(const CgeaFrameDef& f, const C2SimState& st, uint32_t now, ClusterSendFn send, void* user) {
  uint8_t buf[8];
  if (f.build_t) f.build_t(st, now, buf);
  else f.build(st, buf);
  send(f.id, buf, 8, user);
}

static void cgea_tick(ClusterDriver& d, C2SimState& st, uint32_t now, ClusterSendFn send, void* user) {
  int n;
  const CgeaFrameDef* tbl = cgea_frame_table(n);
  bool b10 = (now - d.t10) >= 10, b20 = (now - d.t20) >= 20, b50 = (now - d.t50) >= 50, b100 = (now - d.t100) >= 100;
  bool b1000 = (now - d.t1000) >= 1000;
  for (int i = 0; i < n; i++) {
    bool due = false;
    switch (tbl[i].rate) {
      case CGEA_10MS: due = b10; break;
      case CGEA_20MS: due = b20; break;
      case CGEA_50MS: due = b50; break;
      case CGEA_100MS: due = b100; break;
      case CGEA_1000MS: due = b1000; break;
    }
    if (due) cgea_emit(tbl[i], st, now, send, user);
  }
  if (b10) d.t10 = now;
  if (b20) d.t20 = now;
  if (b50) d.t50 = now;
  if (b100) d.t100 = now;
  if (b1000) d.t1000 = now;
}

// --- C2 profile: faithful reproduction of the ROM-verified schedule ---------
#define S(id, call) do { call; send(id, f, 8, user); } while (0)

static void c2_tick(ClusterDriver& d, C2SimState& st, uint32_t now, ClusterSendFn send, void* user) {
  uint8_t f[8], f4[8];
  if ((now - d.t10) >= 10) {
    d.t10 = now;
    S(0x3B2, build_c2_0x3b2(st, now, f));
    S(0x3B3, build_c2_0x3b3(st, now, f));
    S(0x3B4, build_c2_0x3b4(f));
    S(0x077, build_c2_0x077(f));
    S(0x07E, build_c2_0x07e(st, f));
    S(0x167, build_c2_0x167(st, f));
    S(0x204, build_c2_0x204(st, f));
  }
  if ((now - d.t20) >= 20) {
    d.t20 = now;
    S(0x048, build_c2_0x048(f));
    S(0x080, build_c2_0x080(f));
    S(0x085, build_c2_0x085(st, f));
    S(0x044, build_c2_0x044(f));
    S(0x202, build_c2_0x202(st, f));
    S(0x415, build_c2_0x415(st, f));
    S(0x08B, build_c2_0x08b(f));
    S(0x215, build_c2_0x215(st, d.epb++, f));
    S(0x217, build_c2_0x217(f));
    S(0x201, build_c2_0x201(st, f));
    S(0x108, build_c2_0x108(st, f));
    S(0x109, build_c2_0x109(st, f));
    S(0x191, build_c2_0x191(f));
    S(0x20C, build_c2_0x20c(f));
    S(0x0F8, build_c2_0x0f8(st, f));
    S(0x213, build_c2_0x213(st, f));
    S(0x230, build_c2_0x230(st, f));
    S(0x165, build_c2_0x165(st, f));
    S(0x186, build_c2_0x186(f));
    S(0x187, build_c2_0x187(d.c187++, f));
    build_c2_0x262(st, f4); send(0x262, f4, 4, user);
    S(0x42D, build_c2_0x42d(f));
  }
  if ((now - d.t30) >= 30) {
    d.t30 = now;
    S(0x171, build_c2_0x171(st, f));
    S(0x3CC, build_c2_0x3cc(d.c3cc++, f));
  }
  if ((now - d.t50) >= 50) {
    d.t50 = now;
    build_c2_0x081(st, now, f);
    send(0x081, f, 8, user);
    send(0x082, f, 8, user);
    send(0x129, f, 8, user);
    S(0x083, build_c2_0x083(st, f));
    S(0x3CA, build_c2_0x3ca(f));
    S(0x3D0, build_c2_0x3d0(st, f));
    S(0x3D7, build_c2_0x3d7(f));
    S(0x484, build_c2_0x484(f));
    S(0x3D8, build_c2_0x3d8(f));
  }
  if ((now - d.t100) >= 100) {
    d.t100 = now;
    S(0x38A, build_c2_0x38a(f));
    S(0x38D, build_c2_0x38d(f));
    S(0x43D, build_c2_0x43d(f));
    S(0x3C3, build_c2_0x3c3(st, f));
    S(0x3B5, build_c2_0x3b5(st, f));
    S(0x156, build_c2_0x156(st, f));
    S(0x178, build_c2_0x178(st, f));
    S(0x179, build_c2_0x179(st, f));
    S(0x242, build_c2_0x242(f));
    S(0x261, build_c2_0x261(st, f));
    S(0x263, build_c2_0x263(st, f));
    S(0x345, build_c2_0x345(f));
    S(0x416, build_c2_0x416(st, f));
    S(0x420, build_c2_0x420(st, now, f));
    S(0x421, build_c2_0x421(st, f));
    S(0x422, build_c2_0x422(f));
    S(0x424, build_c2_0x424(st, f));
    S(0x42F, build_c2_0x42f(st, f));
    S(0x43E, build_c2_0x43e(st, f));
    S(0x44E, build_c2_0x44e(f));
    { uint8_t f6[6]; build_c2_0x46a(f6); send(0x46A, f6, 6, user); }
    S(0x4A2, build_c2_0x4a2(st, f));
  }
  if ((now - d.t200) >= 200) {
    d.t200 = now;
    bool waking = (now - st.power_change_ms) < 3000U;
    S(0x59E, build_c2_0x59e(waking, f));
    S(0x581, build_osek_0x581(f));
    S(0x5B5, build_c2_0x5b5(f));
    S(0x500, build_c2_nm_node(0x00, f));
    S(0x516, build_c2_nm_node(0x16, f));
    S(0x580, build_c2_nm_node(0x80, f));
    S(0x5A0, build_c2_nm_node(0xA0, f));
    S(0x5B0, build_c2_nm_node(0xB0, f));
    S(0x5C4, build_c2_nm_node(0xC4, f));
    S(0x5C5, build_c2_nm_node(0xC5, f));
    S(0x5E0, build_c2_nm_node(0xE0, f));
    S(0x04C, build_c2_0x04c(st, f));
    S(0x18A, build_c2_0x18a(d.c18a++, f));
    S(0x3A6, build_c2_0x3a6(st, f));
    S(0x3A7, build_c2_0x3a7(st, f));
  }
  if ((now - d.t1000) >= 1000) {
    d.t1000 = now;
    S(0x41E, build_c2_0x41e(st, f));
  }
}

void cluster_tick(ClusterDriver& d, C2SimState& st, uint32_t now, bool quiet, ClusterSendFn send, void* user) {
  if (quiet) return;
  if (d.profile == CLUSTER_CGEA) cgea_tick(d, st, now, send, user);
  else c2_tick(d, st, now, send, user);
}

void cluster_wake_burst(ClusterDriver& d, C2SimState& st, uint32_t now, ClusterSendFn send, void* user) {
  uint8_t f[8], f4[8];
  if (d.profile == CLUSTER_CGEA) {
    // Two fast passes of the whole CGEA set to bring the cluster up.
    int n;
    const CgeaFrameDef* tbl = cgea_frame_table(n);
    for (int pass = 0; pass < 2; pass++)
      for (int i = 0; i < n; i++) cgea_emit(tbl[i], st, now, send, user);
    return;
  }
  S(0x59E, build_c2_0x59e(true, f));
  S(0x581, build_osek_0x581(f));
  S(0x5B5, build_c2_0x5b5(f));
  S(0x500, build_c2_nm_node(0x00, f));
  S(0x516, build_c2_nm_node(0x16, f));
  S(0x580, build_c2_nm_node(0x80, f));
  S(0x5A0, build_c2_nm_node(0xA0, f));
  S(0x5B0, build_c2_nm_node(0xB0, f));
  S(0x5E0, build_c2_nm_node(0xE0, f));
  S(0x048, build_c2_0x048(f));
  S(0x080, build_c2_0x080(f));
  S(0x044, build_c2_0x044(f));
  S(0x3B2, build_c2_0x3b2(st, now, f));
  S(0x3B3, build_c2_0x3b3(st, now, f));
  S(0x3B4, build_c2_0x3b4(f));
  S(0x38A, build_c2_0x38a(f));
  S(0x38D, build_c2_0x38d(f));
  S(0x43D, build_c2_0x43d(f));
  S(0x167, build_c2_0x167(st, f));
  S(0x201, build_c2_0x201(st, f));
  S(0x108, build_c2_0x108(st, f));
  S(0x109, build_c2_0x109(st, f));
  S(0x191, build_c2_0x191(f));
  S(0x20C, build_c2_0x20c(f));
  S(0x0F8, build_c2_0x0f8(st, f));
  S(0x204, build_c2_0x204(st, f));
  S(0x202, build_c2_0x202(st, f));
  S(0x3C3, build_c2_0x3c3(st, f));
  S(0x484, build_c2_0x484(f));
  S(0x04C, build_c2_0x04c(st, f));
  S(0x077, build_c2_0x077(f));
  S(0x07E, build_c2_0x07e(st, f));
  S(0x08B, build_c2_0x08b(f));
  build_c2_0x081(st, now, f);
  send(0x081, f, 8, user);
  send(0x082, f, 8, user);
  send(0x129, f, 8, user);
  S(0x3CA, build_c2_0x3ca(f));
  S(0x3D0, build_c2_0x3d0(st, f));
  S(0x215, build_c2_0x215(st, d.epb++, f));
  S(0x217, build_c2_0x217(f));
  S(0x171, build_c2_0x171(st, f));
  S(0x230, build_c2_0x230(st, f));
  S(0x165, build_c2_0x165(st, f));
  S(0x345, build_c2_0x345(f));
  S(0x3D7, build_c2_0x3d7(f));
  S(0x44E, build_c2_0x44e(f));
  S(0x261, build_c2_0x261(st, f));
  build_c2_0x262(st, f4); send(0x262, f4, 4, user);
  S(0x42D, build_c2_0x42d(f));
  S(0x424, build_c2_0x424(st, f));
  S(0x156, build_c2_0x156(st, f));
}
