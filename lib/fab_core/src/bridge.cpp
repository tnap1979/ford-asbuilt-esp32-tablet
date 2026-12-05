#include "bridge.h"
#include "fab_platform.h"
#include <string.h>

uint8_t bridge_crc8(const uint8_t* d, size_t n) {
  uint8_t c = 0;
  for (size_t i = 0; i < n; i++) {
    c ^= d[i];
    for (int b = 0; b < 8; b++) c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x07) : (uint8_t)(c << 1);
  }
  return c;
}

size_t bridge_build(uint8_t type, uint8_t seq, const uint8_t* payload, size_t len, uint8_t* out) {
  out[0] = BRIDGE_SOF;
  out[1] = type;
  out[2] = seq;
  out[3] = (uint8_t)len;
  out[4] = (uint8_t)(len >> 8);
  if (len) memcpy(out + 5, payload, len);
  out[5 + len] = bridge_crc8(out + 1, 4 + len);
  return len + 6;
}

bool BridgeParser::feed(uint8_t b) {
  switch (state_) {
    case 0: if (b == BRIDGE_SOF) state_ = 1; return false;
    case 1: type = b; state_ = 2; return false;
    case 2: seq = b; state_ = 3; return false;
    case 3: len = b; state_ = 4; return false;
    case 4:
      len |= (uint16_t)(b << 8);
      pos_ = 0;
      if (len > BRIDGE_MAX_PAYLOAD) { state_ = 0; return false; }
      state_ = len ? 5 : 6;
      return false;
    case 5:
      payload[pos_++] = b;
      if (pos_ >= len) state_ = 6;
      return false;
    default: {
      state_ = 0;
      uint8_t hdr[4] = {type, seq, (uint8_t)len, (uint8_t)(len >> 8)};
      uint8_t c = 0;
      // CRC over header then payload, same as bridge_build
      uint8_t tmp[4 + BRIDGE_MAX_PAYLOAD];
      memcpy(tmp, hdr, 4);
      memcpy(tmp + 4, payload, len);
      c = bridge_crc8(tmp, 4 + len);
      return c == b;
    }
  }
}

int BridgeClient::exchange(uint8_t type, const uint8_t* payload, size_t len, uint32_t timeoutMs) {
  static uint8_t frame[BRIDGE_MAX_PAYLOAD + 6];
  uint8_t seq = ++seq_;
  size_t n = bridge_build(type, seq, payload, len, frame);
  if (!s_.write(frame, n)) return FAB_ERR_LINK;
  uint32_t start = fab_millis();
  for (;;) {
    uint32_t el = fab_millis() - start;
    if (el >= timeoutMs) return FAB_ERR_TIMEOUT;
    uint8_t buf[128];
    int r = s_.read(buf, sizeof(buf), timeoutMs - el);
    if (r < 0) return FAB_ERR_LINK;
    for (int i = 0; i < r; i++) {
      if (parser_.feed(buf[i]) && parser_.type == (type | 0x80) && parser_.seq == seq) return parser_.len;
    }
  }
}

bool BridgeClient::hello(uint8_t info[5], uint8_t clientKind) {
  uint8_t p[1] = {clientKind};
  int n = exchange(BR_HELLO, p, 1, 1500);
  if (n < 5) return false;
  memcpy(info, parser_.payload, 5);
  return info[0] == BRIDGE_PROTO_VERSION;
}

bool BridgeClient::setBitrate(uint16_t kbps) {
  uint8_t p[2] = {(uint8_t)kbps, (uint8_t)(kbps >> 8)};
  int n = exchange(BR_CAN_CFG, p, 2, 3000);
  return n >= 1 && parser_.payload[0] == 0;
}

bool BridgeClient::benchMode(bool on, bool set, bool* result, uint8_t* blockReason, uint8_t* hits) {
  uint8_t p[1] = { (uint8_t)(on ? 1 : 0) };
  int n = exchange(BR_MODE, p, set ? 1 : 0, 3000);
  if (n < 1) return false;
  if (result) *result = (parser_.payload[0] != 0);
  if (blockReason) *blockReason = n >= 2 ? parser_.payload[1] : 0;
  if (hits) *hits = n >= 3 ? parser_.payload[2] : 0;
  return true;
}

bool BridgeClient::status(BridgeStatus& st) {
  int n = exchange(BR_STATUS, nullptr, 0, 1500);
  if (n < 9) return false;
  const uint8_t* p = parser_.payload;
  st.supplyValid = p[0] & 1;
  st.battValid = p[0] & 2;
  st.bus2On = p[0] & 4;
  st.bench = p[0] & 8;
  st.usbOnly = p[0] & 16;
  st.supplyV = (uint16_t)(p[1] | (p[2] << 8)) / 1000.0f;
  st.battV = (uint16_t)(p[3] | (p[4] << 8)) / 1000.0f;
  st.bus2Kbps = (uint16_t)(p[5] | (p[6] << 8));
  st.bus2Mods = p[7];
  st.canBus = p[8];
  if (n >= 11) { st.fotaState = p[9]; st.fotaPct = p[10]; }
  return true;
}

bool BridgeClient::batt(uint8_t cmd, BridgeBatt& b) {
  uint8_t p[1] = {cmd};
  int n = exchange(BR_BATT, p, 1, 3000);
  if (n < 13) return false;
  const uint8_t* q = parser_.payload;
  b.ok = q[0] == 0;
  b.state = q[1]; b.kind = q[2];
  b.rest = (uint16_t)(q[3] | (q[4] << 8)) / 1000.0f;
  b.min = (uint16_t)(q[5] | (q[6] << 8)) / 1000.0f;
  b.avg = (uint16_t)(q[7] | (q[8] << 8)) / 1000.0f;
  b.drainVph = (int16_t)(q[9] | (q[10] << 8)) / 1000.0f;
  b.drainSamples = q[11];
  size_t tl = q[12];
  if (tl > (size_t)(n - 13)) tl = (size_t)(n - 13);
  if (tl >= sizeof(b.verdict)) tl = sizeof(b.verdict) - 1;
  memcpy(b.verdict, q + 13, tl);
  b.verdict[tl] = 0;
  return true;
}

int bridge_parse_learn(const uint8_t* p, size_t n, LearnHit* out, int cap, uint8_t* phaseNow) {
  if (n < 2) return -1;
  if (phaseNow) *phaseNow = p[0];
  int cnt = p[1];
  size_t o = 2;
  int k = 0;
  for (int i = 0; i < cnt; i++) {
    if (o + 30 > n) return -1;
    if (k < cap) {
      LearnHit& h = out[k++];
      h.id = (uint16_t)(p[o] | (p[o + 1] << 8));
      h.count = (uint16_t)(p[o + 2] | (p[o + 3] << 8));
      h.dlc = p[o + 4];
      memcpy(h.first, p + o + 5, 8);
      memcpy(h.alt, p + o + 13, 8);
      memcpy(h.mask, p + o + 21, 8);
      h.edges = p[o + 29];
    }
    o += 30;
  }
  return k;
}

bool BridgeClient::learnStart(uint8_t phase, uint16_t ms) {
  uint8_t p[3] = {phase, (uint8_t)ms, (uint8_t)(ms >> 8)};
  int n = exchange(BR_LEARN, p, 3, 2000);
  return n >= 1 && parser_.payload[0] == 0;
}

int BridgeClient::learnFetch(LearnHit* out, int cap, uint8_t* phaseNow) {
  uint8_t p[1] = {3};
  int n = exchange(BR_LEARN, p, 1, 3000);
  if (n < 2) return -1;
  return bridge_parse_learn(parser_.payload, (size_t)n, out, cap, phaseNow);
}

bool BridgeClient::buttonMode(bool on, bool set, bool* result) {
  uint8_t p[1] = {(uint8_t)(on ? 1 : 0)};
  int n = exchange(BR_BTNMODE, p, set ? 1 : 0, 1500);
  if (n < 1) return false;
  if (result) *result = parser_.payload[0] != 0;
  return true;
}

int BridgeClient::sendButton(uint16_t id, const uint8_t mask[8], const uint8_t value[8], uint8_t repeat, uint16_t intervalMs) {
  uint8_t p[21];
  p[0] = (uint8_t)id; p[1] = (uint8_t)(id >> 8);
  memcpy(p + 2, mask, 8);
  memcpy(p + 10, value, 8);
  p[18] = repeat;
  p[19] = (uint8_t)intervalMs; p[20] = (uint8_t)(intervalMs >> 8);
  int n = exchange(BR_TX, p, sizeof(p), 1500);
  return n >= 1 ? parser_.payload[0] : -1;
}

int bridge_parse_capture(const uint8_t* p, size_t n, CaptureFrame* out, int cap,
                         bool* running, bool* overflow, int* total) {
  if (n < 5) return -1;
  if (running) *running = p[0] != 0;
  if (overflow) *overflow = p[1] != 0;
  if (total) *total = (int)(p[2] | (p[3] << 8));
  int cnt = p[4];
  size_t o = 5;
  int k = 0;
  for (int i = 0; i < cnt; i++) {
    if (o + 13 > n) return -1;
    if (k < cap) {
      CaptureFrame& f = out[k++];
      f.id = (uint16_t)(p[o] | (p[o + 1] << 8));
      f.dlc = p[o + 2];
      memcpy(f.data, p + o + 3, 8);
      f.tRelMs = (uint16_t)(p[o + 11] | (p[o + 12] << 8));
    }
    o += 13;
  }
  return k;
}

bool BridgeClient::captureStart(uint16_t ms) {
  uint8_t p[3] = {1, (uint8_t)ms, (uint8_t)(ms >> 8)};
  int n = exchange(BR_CAPTURE, p, 3, 2000);
  return n >= 1 && parser_.payload[0] == 0;
}

bool BridgeClient::captureStop() {
  uint8_t p[1] = {3};
  int n = exchange(BR_CAPTURE, p, 1, 1500);
  return n >= 1 && parser_.payload[0] == 0;
}

int BridgeClient::captureFetch(CaptureFrame* out, int cap, int start, bool* running, bool* overflow, int* total) {
  uint8_t p[3] = {2, (uint8_t)start, (uint8_t)(start >> 8)};
  int n = exchange(BR_CAPTURE, p, 3, 3000);
  if (n < 5) return -1;
  return bridge_parse_capture(parser_.payload, (size_t)n, out, cap, running, overflow, total);
}

int BridgeClient::fota(uint8_t cmd, char* text, size_t cap) {
  uint8_t p[1] = {cmd};
  int n = exchange(BR_FOTA, p, 1, cmd == 2 ? 20000 : 15000);   // dongle does an HTTPS fetch first
  if (n < 1) return -1;
  size_t tl = (size_t)(n - 1);
  if (text && cap) {
    if (tl >= cap) tl = cap - 1;
    memcpy(text, parser_.payload + 1, tl);
    text[tl] = 0;
  }
  return parser_.payload[0] == 0 ? 0 : 1;
}

int BridgeClient::request(uint16_t txId, uint16_t rxId, const uint8_t* req, size_t reqLen,
                          uint8_t* resp, size_t respCap, uint32_t timeoutMs) {
  if (reqLen + 6 > BRIDGE_MAX_PAYLOAD) return FAB_ERR_OVERFLOW;
  uint8_t p[BRIDGE_MAX_PAYLOAD];
  p[0] = (uint8_t)txId; p[1] = (uint8_t)(txId >> 8);
  p[2] = (uint8_t)rxId; p[3] = (uint8_t)(rxId >> 8);
  p[4] = (uint8_t)timeoutMs; p[5] = (uint8_t)(timeoutMs >> 8);
  memcpy(p + 6, req, reqLen);
  // The dongle may legitimately wait through "response pending" answers, so allow
  // generous extra time on top of the module timeout before declaring the link dead.
  int n = exchange(BR_UDS, p, 6 + reqLen, timeoutMs + 12000);
  if (n < 0) return n;
  if (n < 1) return FAB_ERR_PROTOCOL;
  int8_t status = (int8_t)parser_.payload[0];
  if (status < 0) return status;
  size_t len = (size_t)n - 1;
  if (len > respCap) return FAB_ERR_OVERFLOW;
  memcpy(resp, parser_.payload + 1, len);
  return (int)len;
}

size_t bridge_serve(const BridgeParser& in, const BridgeServerHooks& hooks, uint8_t* out) {
  static uint8_t p[BRIDGE_MAX_PAYLOAD];
  switch (in.type) {
    case BR_HELLO: {
      uint16_t k = hooks.getBitrate ? hooks.getBitrate() : 0;
      p[0] = BRIDGE_PROTO_VERSION; p[1] = hooks.fwMajor; p[2] = hooks.fwMinor;
      p[3] = (uint8_t)k; p[4] = (uint8_t)(k >> 8);
      return bridge_build(BR_HELLO | 0x80, in.seq, p, 5, out);
    }
    case BR_CAN_CFG: {
      bool ok = in.len >= 2 && hooks.setBitrate && hooks.setBitrate((uint16_t)(in.payload[0] | (in.payload[1] << 8)));
      p[0] = ok ? 0 : 1;
      return bridge_build(BR_CAN_CFG | 0x80, in.seq, p, 1, out);
    }
    case BR_UDS: {
      if (in.len < 7) { p[0] = (uint8_t)FAB_ERR_PROTOCOL; return bridge_build(BR_UDS | 0x80, in.seq, p, 1, out); }
      uint16_t tx = (uint16_t)(in.payload[0] | (in.payload[1] << 8));
      uint16_t rx = (uint16_t)(in.payload[2] | (in.payload[3] << 8));
      uint16_t to = (uint16_t)(in.payload[4] | (in.payload[5] << 8));
      int r = hooks.uds->request(tx, rx, in.payload + 6, in.len - 6, p + 1, BRIDGE_MAX_PAYLOAD - 1, to);
      if (r < 0) { p[0] = (uint8_t)(int8_t)r; return bridge_build(BR_UDS | 0x80, in.seq, p, 1, out); }
      p[0] = 0;
      return bridge_build(BR_UDS | 0x80, in.seq, p, (size_t)r + 1, out);
    }
    default: return 0;
  }
}
