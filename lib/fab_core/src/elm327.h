// UDS through a generic ELM327-compatible OBD-II adapter (ELM327 and its clones, OBDLink /
// STN chips, Vgate, Veepeak, ...), over any byte stream: Bluetooth LE, WiFi (TCP) or the
// phone's classic Bluetooth serial port.
//
// How it works
//  - Setup: ATZ, echo/linefeeds/spaces off, headers ON (so every reply line carries its CAN ID
//    and ISO-TP header and we can reassemble frames ourselves), protocol 6 = ISO 15765-4
//    CAN 11-bit 500 kbit/s (Ford HS-CAN on pins 6/14).
//  - Requests up to 7 bytes: the adapter adds the ISO-TP header (CAN auto-formatting on).
//  - Longer requests (as-built writes): OBDLink/STN chips send them natively. Plain ELM327
//    chips can't, so we switch auto-formatting off and send the First Frame, wait for the
//    module's Flow Control, then send each Consecutive Frame ourselves.
//  - Replies are reassembled from the raw frame lines; "response pending" (0x78) is followed.
//
// Limits (documented to the user): HS-CAN only (no MS-CAN switching), no raw sniffing for
// button learning, slower than our own dongle.
#pragma once
#include "bridge.h"   // IByteStream
#include "uds.h"
#include <stdint.h>
#include <string>

class ElmTransport : public IUdsTransport {
 public:
  explicit ElmTransport(IByteStream& s) : s_(s) {}
  // Reset + configure the adapter. Fills `detail` with what was found ("OBDLink CX (STN2255
  // v5.6)" / "ELM327 v1.5"), or why it failed.
  bool init(char* detail, size_t cap);
  int request(uint16_t txId, uint16_t rxId, const uint8_t* req, size_t reqLen,
              uint8_t* resp, size_t respCap, uint32_t timeoutMs) override;

  const std::string& identity() const { return ident_; }
  bool isStn() const { return stn_; }
  // Supply voltage the adapter measures on pin 16 (ATRV), or <0.
  float voltage();
  // Optional trace of every command/reply line (for the diagnostic log).
  void setTrace(void (*fn)(const char* line)) { trace_ = fn; }

  // Low level: send one command line, collect the reply until the '>' prompt.
  // Returns false if the prompt never came (adapter gone / hung).
  bool command(const char* cmd, std::string& reply, uint32_t timeoutMs);

 private:
  bool at(const char* cmd, uint32_t timeoutMs = 1500);          // expects "OK"
  bool setHeaders(uint16_t tx, uint16_t rx);
  bool setTimeout(uint8_t st);                                   // ATST, 4 ms units
  bool setAutoFormat(bool on);
  int sendMultiRaw(uint16_t tx, uint16_t rx, const uint8_t* req, size_t len, std::string& reply);
  int parse(const std::string& reply, uint16_t rx, uint8_t* resp, size_t cap, bool* pending);

  IByteStream& s_;
  std::string ident_;
  std::string rxbuf_;
  bool stn_ = false;
  bool craOk_ = true;      // ATCRA supported (receive filter)
  bool caf_ = true;
  uint16_t curTx_ = 0, curRx_ = 0;
  int curSt_ = -1;
  void (*trace_)(const char*) = nullptr;
};
