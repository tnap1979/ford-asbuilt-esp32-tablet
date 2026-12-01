// Platform hooks the portable core needs. Implemented once per target
// (tablet, dongle, host simulator/tests).
#pragma once
#include <stdint.h>
#include <stddef.h>
uint32_t fab_millis();
void fab_delay_ms(uint32_t ms);
