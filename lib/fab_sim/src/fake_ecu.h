// A simulated vehicle for host tests and the GUI simulator: a CAN bus with a few
// ECUs that speak ISO-TP + the UDS services the tool uses. The ISO-TP server here
// is written independently of lib/fab_core/isotp.cpp so the two check each other.
#pragma once
#include "can_bus.h"
#include <array>
#include <deque>
#include <map>
#include <vector>

struct FakeEcu {
  uint16_t addr = 0;
  std::map<uint16_t, std::vector<uint8_t>> dids;  // readable DIDs
  std::vector<std::array<uint8_t, 4>> dtcs;       // trouble codes: {b0, b1, b2, status}
  bool needExtendedForWrite = true;
  bool denyWrites = false;        // answer 0x33 securityAccessDenied until unlocked
  bool needSecurityForWrite = false;  // writes need a completed 0x27 seed/key first
  uint8_t secSeedLen = 3;         // 3 = legacy LFSR seed, 16 = C2 HMAC seed
  bool unlocked = false;          // set once the right key arrives
  uint8_t lastSeed[16] = {0};
  bool corruptWrites = false;     // accept but store flipped data (verify must catch)
  int pendingBeforeAnswer = 0;    // number of 0x78 responsePending replies before the real one
  uint8_t blockSize = 0;          // flow-control BS the ECU asks for when receiving
  uint8_t stMin = 0;
  // state
  uint8_t session = 1;
  int resets = 0;
  std::vector<uint8_t> rx;        // multi-frame request being assembled
  size_t rxExpected = 0;
  uint8_t rxSn = 0, rxInBlock = 0;
  std::vector<uint8_t> tx;        // multi-frame response waiting for flow control
  size_t txPos = 0;
  uint8_t txSn = 0;
};

class FakeCar : public ICanBus {
 public:
  std::vector<FakeEcu> ecus;
  std::vector<CanFrame> log;      // every frame seen on the bus
  bool dead = false;              // nothing answers
  bool send(const CanFrame& f, uint32_t) override;
  bool receive(CanFrame& f, uint32_t timeoutMs) override;
  FakeEcu* find(uint16_t addr);
 private:
  void handle(FakeEcu& e, const std::vector<uint8_t>& req);
  void respond(FakeEcu& e, const std::vector<uint8_t>& resp);
  void push(uint16_t id, const uint8_t* d, int n);
  std::deque<CanFrame> q_;
};

// A car loosely modelled on a CGEA 1.3 sedan, used by the simulator and tests.
void fake_car_build_demo(FakeCar& car, const char* vin);
