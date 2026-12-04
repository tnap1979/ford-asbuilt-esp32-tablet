// An ELM327-compatible adapter emulator sitting on a simulated CAN bus (the demo car), for
// host tests and the simulators. It speaks the AT command set the engine uses and prints
// replies the way real adapters do (headers on, optional spaces, '>' prompt).
//   kind Elm  : genuine-style ELM327 v1.5 - CAN auto-format can't send messages > 7 bytes
//   kind Clone: cheap clone - like Elm, plus no ATCRA (receive filter) support
//   kind Stn  : OBDLink/STN - answers STI and sends long messages itself
#pragma once
#include "bridge.h"
#include "can_bus.h"
#include <deque>
#include <string>
#include <vector>

class FakeElm : public IByteStream {
 public:
  enum Kind { Elm, Clone, Stn };
  FakeElm(ICanBus& bus, Kind k) : bus_(bus), kind_(k) {}
  bool write(const uint8_t* d, size_t n) override;
  int read(uint8_t* d, size_t cap, uint32_t timeoutMs) override;
  bool dead = false;            // adapter unplugged
  int commands = 0;             // command lines processed
 private:
  void handle(const std::string& line);
  void out(const std::string& s) { for (char c : s) outq_.push_back((uint8_t)c); }
  void frames_out(uint32_t windowMs);
  std::string hexline(const CanFrame& f) const;
  bool send_sf_or_multi(const std::vector<uint8_t>& data);
  ICanBus& bus_;
  Kind kind_;
  std::string in_;
  std::deque<uint8_t> outq_;
  bool echo_ = true, spaces_ = true, headers_ = false, caf_ = true, cfc_ = true;
  uint16_t sh_ = 0x7DF, cra_ = 0;
  uint16_t cf_ = 0, cm_ = 0;
  uint8_t st_ = 0x32;
  std::string last_;
};
