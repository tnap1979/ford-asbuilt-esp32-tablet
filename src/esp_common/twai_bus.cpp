#include "twai_bus.h"
#include "driver/twai.h"
#include "freertos/FreeRTOS.h"
#include <string.h>

bool TwaiBus::begin(int txPin, int rxPin, uint16_t kbps) {
  end();
  twai_general_config_t g = TWAI_GENERAL_CONFIG_DEFAULT((gpio_num_t)txPin, (gpio_num_t)rxPin, TWAI_MODE_NORMAL);
  g.rx_queue_len = 64;
  g.tx_queue_len = 16;
  twai_timing_config_t t;
  switch (kbps) {
    case 125: t = (twai_timing_config_t)TWAI_TIMING_CONFIG_125KBITS(); break;
    case 250: t = (twai_timing_config_t)TWAI_TIMING_CONFIG_250KBITS(); break;
    case 500: t = (twai_timing_config_t)TWAI_TIMING_CONFIG_500KBITS(); break;
    default: return false;
  }
  // Only 0x700-0x7FF reach the receive queue: every Ford diagnostic request and
  // response lives there, and normal vehicle traffic would only flood the queue.
  twai_filter_config_t f;
  f.acceptance_code = 0x700u << 21;
  f.acceptance_mask = ~(0x700u << 21);
  f.single_filter = true;
  if (twai_driver_install(&g, &t, &f) != ESP_OK) return false;
  if (twai_start() != ESP_OK) {
    twai_driver_uninstall();
    return false;
  }
  tx_ = txPin;
  rx_ = rxPin;
  kbps_ = kbps;
  running_ = true;
  return true;
}

void TwaiBus::end() {
  if (!running_) return;
  twai_stop();
  twai_driver_uninstall();
  running_ = false;
}

bool TwaiBus::recover() {
  int tx = tx_, rx = rx_;
  uint16_t k = kbps_;
  end();
  return begin(tx, rx, k);
}

bool TwaiBus::send(const CanFrame& f, uint32_t timeoutMs) {
  if (!running_) return false;
  twai_status_info_t st;
  if (twai_get_status_info(&st) == ESP_OK && st.state != TWAI_STATE_RUNNING) {
    if (!recover()) return false;  // bus-off: restart the controller
  }
  twai_message_t m;
  memset(&m, 0, sizeof(m));
  m.identifier = f.id;
  m.data_length_code = f.dlc;
  memcpy(m.data, f.data, f.dlc);
  return twai_transmit(&m, pdMS_TO_TICKS(timeoutMs ? timeoutMs : 1)) == ESP_OK;
}

bool TwaiBus::receive(CanFrame& f, uint32_t timeoutMs) {
  if (!running_) return false;
  twai_message_t m;
  if (twai_receive(&m, pdMS_TO_TICKS(timeoutMs)) != ESP_OK) return false;
  if (m.extd || m.rtr) return false;  // Ford diagnostics use 11-bit data frames only
  f.id = m.identifier;
  f.dlc = m.data_length_code > 8 ? 8 : m.data_length_code;
  memcpy(f.data, m.data, f.dlc);
  return true;
}
