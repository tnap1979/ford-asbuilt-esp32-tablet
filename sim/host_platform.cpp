// fab_platform hooks for host builds (simulator and unit tests).
#include "fab_platform.h"
#include <chrono>
#include <thread>
uint32_t fab_millis() {
  static auto t0 = std::chrono::steady_clock::now();
  return (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
}
void fab_delay_ms(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
