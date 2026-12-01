#include "isotp.h"
#include "fab_platform.h"
#include <string.h>

const char* fab_err_text(int err) {
  switch (err) {
    case FAB_ERR_TIMEOUT: return "No response from module";
    case FAB_ERR_BUS: return "CAN transmit failed";
    case FAB_ERR_PROTOCOL: return "Protocol error";
    case FAB_ERR_OVERFLOW: return "Response too large";
    case FAB_ERR_LINK: return "Not connected";
    case FAB_ERR_NRC: return "Module refused the request";
    case FAB_ERR_VERIFY: return "Read-back did not match";
    default: return err >= 0 ? "OK" : "Unknown error";
  }
}

static bool send_padded(ICanBus& bus, uint32_t id, const uint8_t* d, uint8_t n) {
  CanFrame f;
  f.id = id;
  f.dlc = 8;  // Ford modules expect full-length, zero-padded frames
  memset(f.data, 0x00, 8);
  memcpy(f.data, d, n);
  return bus.send(f, 100);
}

static bool wait_frame(ICanBus& bus, uint32_t rxId, CanFrame& f, uint32_t timeoutMs) {
  uint32_t start = fab_millis();
  for (;;) {
    uint32_t el = fab_millis() - start;
    if (el >= timeoutMs) return false;
    if (bus.receive(f, timeoutMs - el) && f.id == rxId && f.dlc >= 1) return true;
  }
}

int isotp_send(ICanBus& bus, uint32_t txId, uint32_t rxId, const uint8_t* data, size_t len, uint32_t timeoutMs) {
  if (len == 0 || len > 4095) return FAB_ERR_PROTOCOL;
  uint8_t b[8];
  if (len <= 7) {
    b[0] = (uint8_t)len;
    memcpy(b + 1, data, len);
    return send_padded(bus, txId, b, (uint8_t)(len + 1)) ? 0 : FAB_ERR_BUS;
  }
  b[0] = 0x10 | (uint8_t)(len >> 8);
  b[1] = (uint8_t)len;
  memcpy(b + 2, data, 6);
  if (!send_padded(bus, txId, b, 8)) return FAB_ERR_BUS;
  size_t pos = 6;
  uint8_t sn = 1;
  while (pos < len) {
    // Wait for flow control
    CanFrame fc;
    uint8_t waits = 0;
    for (;;) {
      if (!wait_frame(bus, rxId, fc, timeoutMs)) return FAB_ERR_TIMEOUT;
      if ((fc.data[0] & 0xF0) != 0x30) continue;  // not a flow-control frame
      uint8_t fs = fc.data[0] & 0x0F;
      if (fs == 0) break;                          // clear to send
      if (fs == 1 && ++waits < 20) continue;       // wait
      return fs == 2 ? FAB_ERR_OVERFLOW : FAB_ERR_PROTOCOL;
    }
    uint8_t bs = fc.dlc > 1 ? fc.data[1] : 0;
    uint8_t st = fc.dlc > 2 ? fc.data[2] : 0;
    uint32_t stMs = st <= 0x7F ? st : 1;  // 0xF1..0xF9 are sub-millisecond: round up to 1 ms
    uint32_t sent = 0;
    while (pos < len && (bs == 0 || sent < bs)) {
      if (stMs) fab_delay_ms(stMs);
      size_t n = len - pos > 7 ? 7 : len - pos;
      b[0] = 0x20 | (sn & 0x0F);
      memcpy(b + 1, data + pos, n);
      if (!send_padded(bus, txId, b, (uint8_t)(n + 1))) return FAB_ERR_BUS;
      pos += n;
      sn++;
      sent++;
    }
  }
  return 0;
}

int isotp_recv(ICanBus& bus, uint32_t fcId, uint32_t rxId, uint8_t* out, size_t cap, uint32_t timeoutMs) {
  CanFrame f;
  for (;;) {
    if (!wait_frame(bus, rxId, f, timeoutMs)) return FAB_ERR_TIMEOUT;
    uint8_t type = f.data[0] & 0xF0;
    if (type == 0x00) {  // single frame
      uint8_t n = f.data[0] & 0x0F;
      if (n == 0 || n > 7 || n > f.dlc - 1) return FAB_ERR_PROTOCOL;
      if (n > cap) return FAB_ERR_OVERFLOW;
      memcpy(out, f.data + 1, n);
      return n;
    }
    if (type == 0x10) break;  // first frame
    // stray consecutive / flow-control frame from an earlier exchange: ignore
  }
  if (f.dlc < 8) return FAB_ERR_PROTOCOL;
  size_t total = ((size_t)(f.data[0] & 0x0F) << 8) | f.data[1];
  if (total < 8) return FAB_ERR_PROTOCOL;
  if (total > cap) {
    uint8_t ovf[3] = {0x32, 0, 0};
    send_padded(bus, fcId, ovf, 3);
    return FAB_ERR_OVERFLOW;
  }
  memcpy(out, f.data + 2, 6);
  size_t pos = 6;
  uint8_t fc[3] = {0x30, 0x00, 0x00};  // clear to send, no block limit, no separation time
  if (!send_padded(bus, fcId, fc, 3)) return FAB_ERR_BUS;
  uint8_t sn = 1;
  while (pos < total) {
    if (!wait_frame(bus, rxId, f, timeoutMs < 1000 ? 1000 : timeoutMs)) return FAB_ERR_TIMEOUT;
    if ((f.data[0] & 0xF0) != 0x20) continue;
    if ((f.data[0] & 0x0F) != (sn & 0x0F)) return FAB_ERR_PROTOCOL;
    size_t n = total - pos > 7 ? 7 : total - pos;
    if (f.dlc < n + 1) return FAB_ERR_PROTOCOL;
    memcpy(out + pos, f.data + 1, n);
    pos += n;
    sn++;
  }
  return (int)total;
}
