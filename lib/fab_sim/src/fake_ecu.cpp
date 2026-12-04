#include "fake_ecu.h"
#include "ford_seedkey.h"
#include "fab_platform.h"
#include <string.h>

FakeEcu* FakeCar::find(uint16_t addr) {
  for (auto& e : ecus)
    if (e.addr == addr) return &e;
  return nullptr;
}

void FakeCar::push(uint16_t id, const uint8_t* d, int n) {
  CanFrame f;
  f.id = id;
  f.dlc = 8;
  memset(f.data, 0, 8);
  memcpy(f.data, d, n);
  q_.push_back(f);
  log.push_back(f);
}

void FakeCar::respond(FakeEcu& e, const std::vector<uint8_t>& resp) {
  uint16_t id = e.addr + 8;
  uint8_t b[8];
  if (resp.size() <= 7) {
    b[0] = (uint8_t)resp.size();
    memcpy(b + 1, resp.data(), resp.size());
    push(id, b, (int)resp.size() + 1);
    return;
  }
  b[0] = 0x10 | (uint8_t)(resp.size() >> 8);
  b[1] = (uint8_t)resp.size();
  memcpy(b + 2, resp.data(), 6);
  push(id, b, 8);
  e.tx = resp;
  e.txPos = 6;
  e.txSn = 1;
}

void FakeCar::handle(FakeEcu& e, const std::vector<uint8_t>& req) {
  for (int i = 0; i < e.pendingBeforeAnswer; i++) respond(e, {0x7F, req[0], 0x78});
  uint8_t sid = req[0];
  auto nrc = [&](uint8_t code) { respond(e, {0x7F, sid, code}); };
  if (sid == 0x10 && req.size() == 2) {
    e.session = req[1];
    respond(e, {0x50, req[1], 0x00, 0x19, 0x01, 0xF4});
  } else if (sid == 0x3E) {
    respond(e, {0x7E, 0x00});
  } else if (sid == 0x11 && req.size() == 2) {
    e.resets++;
    e.session = 1;
    e.unlocked = false;
    respond(e, {0x51, req[1]});
  } else if (sid == 0x22 && req.size() == 3) {
    uint16_t did = (uint16_t)(req[1] << 8 | req[2]);
    auto it = e.dids.find(did);
    if (it == e.dids.end()) return nrc(0x31);
    std::vector<uint8_t> r = {0x62, req[1], req[2]};
    r.insert(r.end(), it->second.begin(), it->second.end());
    respond(e, r);
  } else if (sid == 0x27 && req.size() >= 2) {
    uint8_t level = req[1];
    if (level & 1) {  // odd sub-function = requestSeed
      std::vector<uint8_t> r = {0x67, level};
      for (int i = 0; i < e.secSeedLen; i++) { e.lastSeed[i] = (uint8_t)(0x11 * (i + 1) + level); r.push_back(e.lastSeed[i]); }
      respond(e, r);
    } else {          // even sub-function = sendKey
      uint8_t expect[16];
      size_t klen = ford_seed_to_key((uint8_t)(level - 1), e.lastSeed, e.secSeedLen, expect, sizeof(expect));
      bool ok = klen && (req.size() - 2 == klen) && memcmp(req.data() + 2, expect, klen) == 0;
      if (ok) { e.unlocked = true; respond(e, {(uint8_t)0x67, level}); }
      else respond(e, {0x7F, sid, 0x35});  // invalidKey
    }
  } else if (sid == 0x2E && req.size() > 3) {
    uint16_t did = (uint16_t)(req[1] << 8 | req[2]);
    auto it = e.dids.find(did);
    if (it == e.dids.end()) return nrc(0x31);
    if (e.needExtendedForWrite && e.session != 3) return nrc(0x7F);
    if (e.needSecurityForWrite && !e.unlocked) return nrc(0x33);
    if (e.denyWrites) return nrc(0x33);
    if (req.size() - 3 != it->second.size()) return nrc(0x13);
    it->second.assign(req.begin() + 3, req.end());
    if (e.corruptWrites) it->second[0] ^= 0x01;
    respond(e, {0x6E, req[1], req[2]});
  } else if (sid == 0x19 && req.size() >= 2) {   // ReadDTCInformation
    if (req[1] == 0x02) {                        // reportDTCByStatusMask
      uint8_t mask = req.size() >= 3 ? req[2] : 0xFF;
      std::vector<uint8_t> r = {0x59, 0x02, 0xFF};  // 0xFF = statusAvailabilityMask
      for (auto& d : e.dtcs)
        if (d[3] & mask) { r.push_back(d[0]); r.push_back(d[1]); r.push_back(d[2]); r.push_back(d[3]); }
      respond(e, r);
    } else {
      nrc(0x12);  // sub-function not supported
    }
  } else if (sid == 0x14) {                      // ClearDiagnosticInformation
    e.dtcs.clear();
    respond(e, {0x54});
  } else if (sid == 0x31 && req.size() >= 4) {   // RoutineControl (start/stop/results)
    respond(e, {0x71, req[1], req[2], req[3]});
  } else if (sid == 0x01 && req.size() == 2) {   // OBD-II Mode 01 (current data) - PCM only
    static int tick = 0; tick++;
    uint8_t pid = req[1];
    switch (pid) {
      case 0x0C: { int v = (820 + (tick % 7) * 11) * 4; respond(e, {0x41, 0x0C, (uint8_t)(v >> 8), (uint8_t)v}); break; }  // RPM
      case 0x0D: respond(e, {0x41, 0x0D, 0x00}); break;                                   // speed 0 km/h
      case 0x05: respond(e, {0x41, 0x05, (uint8_t)(90 + 40)}); break;                     // coolant 90 C
      case 0x0F: respond(e, {0x41, 0x0F, (uint8_t)(28 + 40)}); break;                     // intake 28 C
      case 0x0B: respond(e, {0x41, 0x0B, (uint8_t)(34 + (tick % 5))}); break;             // MAP ~34 kPa (idle vacuum)
      case 0x11: respond(e, {0x41, 0x11, (uint8_t)(0x20 + (tick % 5))}); break;           // throttle ~13%
      default: nrc(0x31); break;
    }
  } else if (sid == 0x09 && req.size() == 2 && req[1] == 0x02) {
    auto it = e.dids.find(0xF190);
    if (it == e.dids.end()) return nrc(0x31);
    std::vector<uint8_t> r = {0x49, 0x02, 0x01};
    r.insert(r.end(), it->second.begin(), it->second.end());
    respond(e, r);
  } else {
    nrc(0x11);
  }
}

bool FakeCar::send(const CanFrame& f, uint32_t) {
  log.push_back(f);
  if (dead) return true;
  for (auto& e : ecus) {
    bool functional = f.id == 0x7DF && e.addr == 0x7E0;
    if (f.id != e.addr && !functional) continue;
    uint8_t type = f.data[0] & 0xF0;
    if (type == 0x00) {
      uint8_t n = f.data[0] & 0x0F;
      handle(e, std::vector<uint8_t>(f.data + 1, f.data + 1 + n));
    } else if (type == 0x10) {
      e.rxExpected = ((size_t)(f.data[0] & 0x0F) << 8) | f.data[1];
      e.rx.assign(f.data + 2, f.data + 8);
      e.rxSn = 1;
      e.rxInBlock = 0;
      uint8_t fc[3] = {0x30, e.blockSize, e.stMin};
      push(e.addr + 8, fc, 3);
    } else if (type == 0x20 && e.rxExpected) {
      if ((f.data[0] & 0x0F) != (e.rxSn & 0x0F)) { e.rxExpected = 0; continue; }  // sequence error: drop
      e.rxSn++;
      size_t n = e.rxExpected - e.rx.size();
      if (n > 7) n = 7;
      e.rx.insert(e.rx.end(), f.data + 1, f.data + 1 + n);
      if (e.rx.size() >= e.rxExpected) {
        e.rxExpected = 0;
        handle(e, e.rx);
      } else if (e.blockSize && ++e.rxInBlock >= e.blockSize) {
        e.rxInBlock = 0;
        uint8_t fc[3] = {0x30, e.blockSize, e.stMin};
        push(e.addr + 8, fc, 3);
      }
    } else if (type == 0x30 && !e.tx.empty()) {
      while (e.txPos < e.tx.size()) {
        uint8_t b[8];
        size_t n = e.tx.size() - e.txPos;
        if (n > 7) n = 7;
        b[0] = 0x20 | (e.txSn++ & 0x0F);
        memcpy(b + 1, e.tx.data() + e.txPos, n);
        push(e.addr + 8, b, (int)n + 1);
        e.txPos += n;
      }
      e.tx.clear();
    }
  }
  return true;
}

bool FakeCar::receive(CanFrame& f, uint32_t timeoutMs) {
  if (q_.empty()) {
    if (timeoutMs) fab_delay_ms(timeoutMs > 20 ? 20 : timeoutMs);  // keep simulated timeouts short
    return false;
  }
  f = q_.front();
  q_.pop_front();
  return true;
}

static std::vector<uint8_t> ascii(const char* s) { return std::vector<uint8_t>((const uint8_t*)s, (const uint8_t*)s + strlen(s)); }

void fake_car_build_demo(FakeCar& car, const char* vin) {
  car.ecus.clear();
  struct Spec { uint16_t addr; const char* part; int blocks; };
  const Spec specs[] = {{0x7E0, "HS7A-12A650-AJB", 0}, {0x726, "HU5T-15604-FAB", 12}, {0x720, "JS7T-10849-BJA", 6},
                        {0x7D0, "JL7T-14G371-FDA", 8}, {0x727, "HS7T-19C107-EB", 3}, {0x760, "HG9C-2C219-AB", 2},
                        {0x737, "HS73-14B321-AB", 3}, {0x7A7, "HS7T-18K811-AA", 2}, {0x716, "HG9T-14F642-AB", 1},
                        {0x754, "JL3T-14G229-AAB", 20}};
  uint32_t seed = 0x1234567;
  for (const Spec& s : specs) {
    FakeEcu e;
    e.addr = s.addr;
    e.dids[0xF188] = ascii(s.part);
    e.dids[0xF113] = ascii(s.part);
    if (s.addr == 0x7E0) e.dids[0xF190] = ascii(vin);
    if (s.addr == 0x720) e.dids[0x404C] = {0x01, 0xE2, 0x40};  // C2 odometer DID = 123456 km
    for (int b = 0; b < s.blocks; b++) {
      int len = (b % 3 == 2) ? 6 : 10;
      std::vector<uint8_t> d(len);
      for (auto& x : d) {
        seed = seed * 1103515245u + 12345u;
        x = (uint8_t)((seed >> 16) & ((b % 2) ? 0x1F : 0xFF));
      }
      e.dids[(uint16_t)(0xDE00 + b)] = d;
    }
    if (s.addr == 0x726) {
      // PATS-related as-built lines the PATS tool reads (blocks 39, 41, 47).
      e.dids[0xDE26] = {0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};  // block 39: sec access allowed
      e.dids[0xDE28] = {0x00, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00};  // block 41: transceiver type 2
      e.dids[0xDE2E] = {0x01, 0x00, 0x00, 0x00, 0x00};                                // block 47: key read on
    }
    if (s.addr == 0x737) e.denyWrites = true;
    car.ecus.push_back(e);
  }

  // Seed a spread of demo trouble codes so the DTC tab has something to show on Demo.
  // Each entry is {b0, b1, FTB, status}. Status bits: 0x01 testFailed, 0x04 pending,
  // 0x08 confirmed, 0x80 MIL/warning requested.
  auto addDtc = [&car](uint16_t addr, std::array<uint8_t, 4> d) {
    if (FakeEcu* e = car.find(addr)) e->dtcs.push_back(d);
  };
  addDtc(0x7E0, {0x04, 0x20, 0x00, 0x89});  // P0420 catalyst efficiency - confirmed + MIL
  addDtc(0x7E0, {0x01, 0x71, 0x00, 0x08});  // P0171 system too lean      - confirmed
  addDtc(0x726, {0xC1, 0x00, 0x00, 0x08});  // U0100 lost comms with PCM  - confirmed
  addDtc(0x760, {0x40, 0x51, 0x00, 0x04});  // C0051 steering angle sensor - pending
}
