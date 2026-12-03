// Tablet <-> dongle bridge. The dongle runs ISO-TP locally (flow-control timing
// is too tight to do over WiFi/BLE) and exposes "send this UDS request, give me
// the response" over a byte stream. The same framing is used on TCP and on BLE.
//
//   frame   = 0xFA type seq lenLo lenHi payload... crc8
//   crc8    = CRC-8 (poly 0x07) over type..payload
#pragma once
#include "uds.h"

#define BRIDGE_SOF 0xFA
#define BRIDGE_MAX_PAYLOAD 600
#define BRIDGE_PROTO_VERSION 1
#define BRIDGE_TCP_PORT 35000
// BLE GATT (Nordic-UART style, private UUIDs)
#define BRIDGE_BLE_SERVICE "fab10001-5a3e-4c1b-9f0d-6f0a7c2e1b01"
#define BRIDGE_BLE_RX_CHAR "fab10002-5a3e-4c1b-9f0d-6f0a7c2e1b01"  // tablet -> dongle (write)
#define BRIDGE_BLE_TX_CHAR "fab10003-5a3e-4c1b-9f0d-6f0a7c2e1b01"  // dongle -> tablet (notify)

enum BridgeType : uint8_t {
  BR_HELLO = 0x01,    // -> BR_HELLO|0x80 {proto, fwMajor, fwMinor, canKbpsLo, canKbpsHi}
  BR_CAN_CFG = 0x02,  // {kbpsLo, kbpsHi} -> {status}
  BR_UDS = 0x03,      // {txLo,txHi,rxLo,rxHi,toLo,toHi, request...} -> {status(int8), response...}
  BR_MODE = 0x04,     // {on} set (or empty to query) -> {benchBroadcast(0/1)}  dongle bench-sim broadcast toggle
  BR_STATUS = 0x05,   // {} -> {flags, supply_mV(2), batt_mV(2), bus2Kbps(2), bus2Mods, canBus, [fotaState, fotaPct]}
  BR_BATT = 0x07,     // {1}=crank test, {2}=charging test, {3}=result -> see BridgeBatt (v0.48+)
  BR_FOTA = 0x06,     // {1}=check -> {0, latestVersion} | {2}=start -> {0,"started"} ; {1, error} on failure (v0.45+)
};

// Battery test state + overnight drain (BR_BATT reply).
struct BridgeBatt {
  uint8_t state = 0;     // 0 idle, 1 waiting for crank, 2 charging test, 3 done, 4 failed
  uint8_t kind = 0;      // 1 crank, 2 charging
  float rest = 0, min = 0, avg = 0;
  float drainVph = 0;    // volts per hour lost while parked (positive = draining)
  uint8_t drainSamples = 0;
  char verdict[64] = "";
  bool ok = true;
};

// Dongle power / bus status (BR_STATUS reply).
struct BridgeStatus {
  bool supplyValid = false;  // dongle measured its own OBD supply (ADC jumper fitted + calibrated)
  bool battValid = false;    // PCM reported the battery voltage recently
  bool bus2On = false;       // second CAN bus detected / enabled
  bool bench = false;        // bench-sim broadcast mode
  bool usbOnly = false;      // dongle supply sensing says no OBD 12 V (running from USB)
  float supplyV = 0, battV = 0;
  uint16_t bus2Kbps = 0;
  uint8_t bus2Mods = 0, canBus = 1;
  uint8_t fotaState = 0, fotaPct = 0;   // 0 idle, 1 checking, 2 downloading, 3 done, 4 failed
};

uint8_t bridge_crc8(const uint8_t* d, size_t n);
// Builds a frame into out (cap >= len + 6). Returns frame length.
size_t bridge_build(uint8_t type, uint8_t seq, const uint8_t* payload, size_t len, uint8_t* out);

class BridgeParser {
 public:
  // Feed one byte; returns true when a complete, CRC-valid frame is available.
  bool feed(uint8_t b);
  uint8_t type = 0, seq = 0;
  uint16_t len = 0;
  uint8_t payload[BRIDGE_MAX_PAYLOAD];
 private:
  int state_ = 0;
  uint16_t pos_ = 0;
};

class IByteStream {
 public:
  virtual ~IByteStream() {}
  virtual bool write(const uint8_t* d, size_t n) = 0;
  virtual int read(uint8_t* d, size_t cap, uint32_t timeoutMs) = 0;  // bytes read, 0 on timeout, <0 link lost
};

// Tablet side: a UDS transport that forwards requests to the dongle.
class BridgeClient : public IUdsTransport {
 public:
  explicit BridgeClient(IByteStream& s) : s_(s) {}
  // clientKind tells the dongle what connected (1 = tablet, 2 = portable); older dongles ignore it.
  bool hello(uint8_t info[5], uint8_t clientKind = 1);
  bool setBitrate(uint16_t kbps);
  // Set (or query, with set=false) the dongle's bench-sim broadcast mode.
  // Returns true on a valid reply; *result (if given) = resulting broadcast state.
  bool benchMode(bool on, bool set, bool* result);
  // Power + bus status. False if the dongle doesn't answer (older firmware).
  bool status(BridgeStatus& st);
  // Dongle self-update. cmd 1 = check (text = latest version), 2 = start. Returns 0 ok,
  // 1 = dongle refused (text = reason), <0 = no answer.
  int fota(uint8_t cmd, char* text, size_t cap);
  bool batt(uint8_t cmd, BridgeBatt& out);
  int request(uint16_t txId, uint16_t rxId, const uint8_t* req, size_t reqLen,
              uint8_t* resp, size_t respCap, uint32_t timeoutMs) override;
 private:
  int exchange(uint8_t type, const uint8_t* payload, size_t len, uint32_t timeoutMs);
  IByteStream& s_;
  BridgeParser parser_;
  uint8_t seq_ = 0;
};

// Dongle side: executes one received frame and writes the reply frame to `out`
// (cap >= BRIDGE_MAX_PAYLOAD + 6). Returns reply length, 0 for no reply.
struct BridgeServerHooks {
  IUdsTransport* uds;
  bool (*setBitrate)(uint16_t kbps);
  uint16_t (*getBitrate)();
  uint8_t fwMajor, fwMinor;
};
size_t bridge_serve(const BridgeParser& in, const BridgeServerHooks& hooks, uint8_t* out);
