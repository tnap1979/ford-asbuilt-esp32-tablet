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
  BR_LEARN = 0x08,    // button learning (v1.03): {1,msLo,msHi} baseline, {2,msLo,msHi} press, {3} fetch
  BR_BTNMODE = 0x09,  // {on} set / {} query -> {enabled}; button emulation, off at every boot (v1.03)
  BR_TX = 0x0A,       // {idLo,idHi, mask[8], value[8], repeat, intLo, intHi} -> {0 ok | 1 emulation off | 2 bad}
  BR_CAPTURE = 0x0B,  // change-triggered bus logger (v1.04): {1,msLo,msHi} start, {2,startLo,startHi} fetch, {3} stop
};

// One change-event from the bus capture (BR_CAPTURE fetch): a frame whose payload
// differed from the last one seen for that ID, with a timestamp relative to start.
struct CaptureFrame {
  uint16_t id = 0;
  uint8_t dlc = 0;
  uint8_t data[8] = {0};
  uint16_t tRelMs = 0;
};
// Parse a BR_CAPTURE fetch payload: header {running,ovf,totalLo,totalHi,n} then n frames.
// Returns the number of frames in this page (or -1 if malformed); sets the out flags/total.
int bridge_parse_capture(const uint8_t* p, size_t n, CaptureFrame* out, int cap,
                         bool* running, bool* overflow, int* total);

// One message ID whose bits changed during a learn "press" capture (BR_LEARN fetch).
struct LearnHit {
  uint16_t id = 0;
  uint16_t count = 0;   // frames seen during the capture
  uint8_t dlc = 8;
  uint8_t first[8] = {0}, alt[8] = {0}, mask[8] = {0};   // released frame, pressed frame, changed bits
  uint8_t edges = 0;    // rising edges on the button bits during the press phase (~= presses)
};
// Parse a BR_LEARN fetch payload. Returns the number of hits (or -1 if malformed).
int bridge_parse_learn(const uint8_t* p, size_t n, LearnHit* out, int cap, uint8_t* phaseNow);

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
  // *result = resulting bench state. When enabling is refused because a live
  // vehicle is on the bus, *result=false, *blockReason=1 and *hits = how many
  // sim IDs were already live. Older firmware leaves reason/hits 0.
  bool benchMode(bool on, bool set, bool* result, uint8_t* blockReason = nullptr, uint8_t* hits = nullptr);
  // Power + bus status. False if the dongle doesn't answer (older firmware).
  bool status(BridgeStatus& st);
  // Dongle self-update. cmd 1 = check (text = latest version), 2 = start. Returns 0 ok,
  // 1 = dongle refused (text = reason), <0 = no answer.
  int fota(uint8_t cmd, char* text, size_t cap);
  bool batt(uint8_t cmd, BridgeBatt& out);
  // Button learning / emulation (dongle v1.03+)
  bool learnStart(uint8_t phase, uint16_t ms);                 // 1 baseline, 2 press
  int learnFetch(LearnHit* out, int cap, uint8_t* phaseNow);   // -1 = not supported / failed
  bool buttonMode(bool on, bool set, bool* result);
  int sendButton(uint16_t id, const uint8_t mask[8], const uint8_t value[8], uint8_t repeat, uint16_t intervalMs);
  // Change-triggered bus capture (dongle v1.04+), for recording a fob / button sequence.
  bool captureStart(uint16_t ms);                               // begin a capture window
  bool captureStop();                                           // stop early
  // Fetch one page from index `start`; returns frames in the page, -1 on failure.
  int captureFetch(CaptureFrame* out, int cap, int start, bool* running, bool* overflow, int* total);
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
