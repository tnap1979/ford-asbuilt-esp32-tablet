#include "fab_platform.h"
#include <Arduino.h>
uint32_t fab_millis() { return millis(); }
void fab_delay_ms(uint32_t ms) { delay(ms); }
