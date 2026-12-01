// ISO 15765-2 (ISO-TP) single request/response exchange on classic CAN.
#pragma once
#include "can_bus.h"
#include <stddef.h>

enum FabErr : int {
  FAB_ERR_TIMEOUT = -1,   // no answer from the module
  FAB_ERR_BUS = -2,       // could not transmit on CAN
  FAB_ERR_PROTOCOL = -3,  // malformed / unexpected frame
  FAB_ERR_OVERFLOW = -4,  // response larger than buffer
  FAB_ERR_LINK = -5,      // no link to vehicle / dongle
  FAB_ERR_NRC = -6,       // module answered with a negative response
  FAB_ERR_VERIFY = -7,    // read-back after write did not match
};
const char* fab_err_text(int err);

// txId: request ID, rxId: response ID, fcId: ID used for our flow-control frames
// (differs from txId only when the request was sent to the functional ID 0x7DF).
int isotp_send(ICanBus& bus, uint32_t txId, uint32_t rxId, const uint8_t* data, size_t len, uint32_t timeoutMs);
int isotp_recv(ICanBus& bus, uint32_t fcId, uint32_t rxId, uint8_t* out, size_t cap, uint32_t timeoutMs);
