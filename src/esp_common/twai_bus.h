// ICanBus on the ESP32 TWAI (CAN) controller. Used by the tablet (direct link)
// and by the dongle.
#pragma once
#include "can_bus.h"

class TwaiBus : public ICanBus {
 public:
  bool begin(int txPin, int rxPin, uint16_t kbps);
  void end();
  bool running() const { return running_; }
  uint16_t kbps() const { return kbps_; }
  bool send(const CanFrame& f, uint32_t timeoutMs) override;
  bool receive(CanFrame& f, uint32_t timeoutMs) override;
 private:
  bool recover();
  int tx_ = -1, rx_ = -1;
  uint16_t kbps_ = 0;
  bool running_ = false;
};
