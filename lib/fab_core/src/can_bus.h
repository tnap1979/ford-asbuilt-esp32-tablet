#pragma once
#include <stdint.h>
struct CanFrame {
  uint32_t id = 0;
  uint8_t dlc = 0;
  uint8_t data[8] = {0};
};
// Minimal classic-CAN interface (11-bit IDs are all Ford diagnostics need).
class ICanBus {
 public:
  virtual ~ICanBus() {}
  virtual bool send(const CanFrame& f, uint32_t timeoutMs) = 0;
  virtual bool receive(CanFrame& f, uint32_t timeoutMs) = 0;
  virtual void flushRx() {
    CanFrame f;
    while (receive(f, 0)) {}
  }
};
