#include "tpms_decode.h"
#include <string.h>

const char* tpms_proto_name(TpmsProto p) {
  switch (p) {
    case TpmsProto::Ford: return "Ford FSK";
    case TpmsProto::Schrader: return "Schrader";
    case TpmsProto::SchraderOok: return "Schrader OOK";
    case TpmsProto::Pmv: return "PMV FSK";
    default: return "Unknown";
  }
}

uint8_t tpms_crc8(const uint8_t* data, size_t len, uint8_t poly, uint8_t init) {
  uint8_t crc = init;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int b = 0; b < 8; b++) {
      crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ poly) : (uint8_t)(crc << 1);
    }
  }
  return crc;
}

static inline uint8_t get_bit(const uint8_t* buf, size_t bitIdx) {
  return (uint8_t)((buf[bitIdx >> 3] >> (7 - (bitIdx & 7))) & 1u);
}

static inline void set_bit(uint8_t* buf, size_t bitIdx, uint8_t v) {
  if (v) buf[bitIdx >> 3] |= (uint8_t)(1u << (7 - (bitIdx & 7)));
  else buf[bitIdx >> 3] &= (uint8_t)~(1u << (7 - (bitIdx & 7)));
}

// IEEE 802.3 Manchester: 10 -> 0, 01 -> 1 (matches rtl_433 bitbuffer_manchester_decode).
// If `invert` is true, raw bits are inverted before decoding (01 -> 0, 10 -> 1).
static size_t manchester_decode(const uint8_t* raw, size_t totalBits, size_t startBit,
                                bool invert, uint8_t* outBytes, size_t maxOutBytes) {
  memset(outBytes, 0, maxOutBytes);
  size_t outBits = 0;
  const size_t maxBits = maxOutBytes * 8;
  for (size_t pos = startBit; pos + 1 < totalBits && outBits < maxBits; pos += 2) {
    uint8_t b0 = get_bit(raw, pos) ^ (invert ? 1u : 0u);
    uint8_t b1 = get_bit(raw, pos + 1) ^ (invert ? 1u : 0u);
    if (b0 == b1) break;   // Manchester violation -> end of frame
    // b0=1,b1=0 -> 0; b0=0,b1=1 -> 1
    set_bit(outBytes, outBits, b1);
    outBits++;
  }
  return outBits;
}

// Differential Manchester (PMV-C210): clock transition between bit cells; transition inside cell = 0, no transition = 1 (or inverted).
static size_t diff_manchester_decode(const uint8_t* raw, size_t totalBits, size_t startBit,
                                     bool invertLogic, uint8_t* outBytes, size_t maxOutBytes) {
  memset(outBytes, 0, maxOutBytes);
  if (startBit == 0) return 0;
  size_t outBits = 0;
  const size_t maxBits = maxOutBytes * 8;
  uint8_t prev = get_bit(raw, startBit - 1);
  for (size_t pos = startBit; pos + 1 < totalBits && outBits < maxBits; pos += 2) {
    uint8_t b0 = get_bit(raw, pos);
    uint8_t b1 = get_bit(raw, pos + 1);
    if (b0 == prev) break;   // missing clock transition at cell boundary
    uint8_t bit = (b0 == b1) ? 1u : 0u;
    if (invertLogic) bit ^= 1u;
    set_bit(outBytes, outBits, bit);
    outBits++;
    prev = b1;
  }
  return outBits;
}

bool tpms_parse_ford_bytes(const uint8_t b[8], TpmsPacket& out) {
  uint8_t sum = 0;
  for (int i = 0; i < 7; i++) sum = (uint8_t)(sum + b[i]);
  if (sum != b[7]) return false;
  const uint32_t id = ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
  if (id == 0 || id == 0xFFFFFFFFu) return false;
  // Sanity-check reserved flag bits in Ford Continental/Motorcraft protocol:
  // bits 0x80 and 0x10 are unused/0 in real captures; PSI <= 125 psi; temp -50..+125 C.
  const uint16_t rawP = (uint16_t)(((b[6] & 0x20) ? 0x100u : 0u) | b[4]);
  const float psi = rawP * 0.25f;
  const float tempC = (float)((int)b[5] - 56);
  if (psi > 130.0f || tempC < -55.0f || tempC > 135.0f) return false;

  out = TpmsPacket{};
  out.proto = TpmsProto::Ford;
  out.id = id;
  out.idHexDigits = 8;
  out.psi = psi;
  out.kpa = psi * 6.894757f;
  out.tempC = tempC;
  out.flags = b[6];
  out.moving = (b[6] & 0x44u) != 0;
  out.learn = (b[6] & 0x08u) != 0;
  out.batteryLow = false;
  memcpy(out.raw, b, 8);
  out.rawLen = 8;
  return true;
}

bool tpms_parse_schrader_bytes(const uint8_t b[8], TpmsPacket& out) {
  if ((b[0] >> 4) != 0x0Fu) return false;
  if (tpms_crc8(b, 7, 0x07, 0xF0) != b[7]) return false;
  const uint32_t id = ((uint32_t)(b[1] & 0x0Fu) << 24) | ((uint32_t)b[2] << 16) |
                      ((uint32_t)b[3] << 8) | b[4];
  if (id == 0 || id == 0x0FFFFFFFu) return false;
  const float kpa = b[5] * 2.5f;
  const float psi = kpa * 0.1450377f;
  const float tempC = (float)((int)b[6] - 50);
  if (psi > 110.0f || tempC < -50.0f || tempC > 130.0f) return false;

  out = TpmsPacket{};
  out.proto = TpmsProto::Schrader;
  out.id = id;
  out.idHexDigits = 7;
  out.psi = psi;
  out.kpa = kpa;
  out.tempC = tempC;
  out.flags = (uint8_t)(((b[0] & 0x0Fu) << 4) | (b[1] >> 4));
  out.batteryLow = (out.flags & 0x80u) != 0;
  out.learn = (out.flags & 0x03u) == 0x01u;
  memcpy(out.raw, b, 8);
  out.rawLen = 8;
  return true;
}

bool tpms_parse_schrader_ook_bytes(const uint8_t b[10], TpmsPacket& out) {
  uint8_t sum = 0;
  uint8_t nonZero = 0;
  for (int i = 0; i < 9; i++) { sum = (uint8_t)(sum + b[i]); nonZero |= b[i]; }
  if (!nonZero || sum != b[9]) return false;
  // EG53MA4/SMD3MA4 header flags b[0..3] have known structure (not random noise):
  // require non-trivial ID and realistic tire temperature (-30F..+212F => b[8] <= 215) & pressure.
  const uint32_t id = ((uint32_t)b[4] << 16) | ((uint32_t)b[5] << 8) | b[6];
  if (id == 0 || id == 0xFFFFFFu) return false;
  // Require standard Schrader OOK preamble/header signature in b[0] (typically 0x04/0x03/0x43..0x4F)
  // or non-zero flags so pure zero/noise blocks don't collide on an 8-bit sum.
  if (b[0] == 0x00 && b[1] == 0x00 && b[2] == 0x00 && b[3] == 0x00) return false;
  if (b[0] == 0xFF && b[1] == 0xFF) return false;
  const float kpa = b[7] * 2.5f;
  const float psi = kpa * 0.1450377f;
  const float tempF = (float)b[8];
  const float tempC = (tempF - 32.0f) * (5.0f / 9.0f);
  if (psi > 100.0f || tempF > 215.0f) return false;

  out = TpmsPacket{};
  out.proto = TpmsProto::SchraderOok;
  out.id = id;
  out.idHexDigits = 6;
  out.psi = psi;
  out.kpa = kpa;
  out.tempC = tempC;
  out.flags = b[3];
  memcpy(out.raw, b, 10);
  out.rawLen = 10;
  return true;
}

bool tpms_parse_pmv_bytes(const uint8_t b[9], TpmsPacket& out) {
  if (tpms_crc8(b, 8, 0x07, 0x80) != b[8]) return false;
  const uint32_t id = ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
  if (id == 0 || id == 0xFFFFFFFFu) return false;
  const uint8_t status = (uint8_t)(((b[4] & 0x80u) >> 1) | (b[6] & 0x3Fu));
  const uint8_t rawP = (uint8_t)(((b[4] & 0x7Fu) << 1) | (b[5] >> 7));
  const uint8_t rawT = (uint8_t)(((b[5] & 0x7Fu) << 1) | (b[6] >> 7));
  // Check inverted pressure verify byte (~rawP == b[7]) used by Toyota/Pacific PMV-C210!
  if ((uint8_t)(rawP ^ 0xFFu) != b[7]) return false;
  const float psi = rawP * 0.25f - 7.0f;
  const float tempC = (float)((int)rawT - 40);
  if (psi < -2.0f || psi > 110.0f || tempC < -45.0f || tempC > 130.0f) return false;
  const float clampedPsi = psi < 0.0f ? 0.0f : psi;

  out = TpmsPacket{};
  out.proto = TpmsProto::Pmv;
  out.id = id;
  out.idHexDigits = 8;
  out.psi = clampedPsi;
  out.kpa = clampedPsi * 6.894757f;
  out.tempC = tempC;
  out.flags = status;
  out.batteryLow = (b[4] & 0x80u) != 0;
  memcpy(out.raw, b, 9);
  out.rawLen = 9;
  return true;
}

static uint16_t read_u16_bits(const uint8_t* raw, size_t bitPos) {
  uint16_t v = 0;
  for (int i = 0; i < 16; i++) v = (uint16_t)((v << 1) | get_bit(raw, bitPos + i));
  return v;
}

static bool try_fsk_protocols(const uint8_t* raw, size_t totalBits, TpmsPacket& out) {
  uint8_t dec[12];
  // 1. Ford FSK: look for 16-bit sync tail 0x5556 (normal) or 0xAAA9 (inverted),
  //    followed by >= 128 Manchester half-bits (64 decoded bits = 8 bytes).
  for (size_t pos = 0; pos + 16 + 128 <= totalBits; pos++) {
    const uint16_t w = read_u16_bits(raw, pos);
    if (w == 0x5556u || w == 0xAAA9u) {
      const bool inv = (w == 0xAAA9u);
      if (manchester_decode(raw, totalBits, pos + 16, inv, dec, 8) >= 64) {
        if (tpms_parse_ford_bytes(dec, out)) return true;
      }
    }
    // 2. Pacific / Toyota PMV-C210: sync tail 0x55A6 / 0xAA59 + 144 diff-Manchester half-bits (9 bytes).
    if (pos + 16 + 144 <= totalBits && (w == 0x55A6u || w == 0xAA59u || w == 0xA9A6u || w == 0x5659u)) {
      for (int inv = 0; inv < 2; inv++) {
        if (diff_manchester_decode(raw, totalBits, pos + 16, inv != 0, dec, 9) >= 72) {
          if (tpms_parse_pmv_bytes(dec, out)) return true;
        }
      }
    }
  }
  // 3. Schrader CRC-8 (also used in FSK & OOK universal sensors): Manchester stream containing 0xF nibble + 7 bytes + CRC8.
  for (size_t pos = 0; pos + 128 <= totalBits; pos++) {
    for (int inv = 0; inv < 2; inv++) {
      if (manchester_decode(raw, totalBits, pos, inv != 0, dec, 8) >= 64) {
        if ((dec[0] >> 4) == 0x0Fu && tpms_parse_schrader_bytes(dec, out)) return true;
      }
    }
  }
  return false;
}

static bool try_ook_protocols(const uint8_t* raw, size_t totalBits, TpmsPacket& out) {
  uint8_t dec[12];
  // 1. Schrader standard 68-bit / 64-bit CRC8 (strongest check: CRC-8 + 0xF nibble).
  for (size_t pos = 0; pos + 128 <= totalBits; pos++) {
    for (int inv = 0; inv < 2; inv++) {
      if (manchester_decode(raw, totalBits, pos, inv != 0, dec, 8) >= 64) {
        if ((dec[0] >> 4) == 0x0Fu && tpms_parse_schrader_bytes(dec, out)) return true;
      }
    }
  }
  // 2. Schrader EG53MA4 / SMD3MA4 OOK: preceded by >= 16 alternating preamble bits (0x5555 / 0xAAAA)
  //    then 160 Manchester half-bits (10 bytes). Require preceding alternating sync to avoid random sum8 hits.
  for (size_t pos = 16; pos + 160 <= totalBits; pos++) {
    const uint16_t pre = read_u16_bits(raw, pos - 16);
    if (pre != 0x5555u && pre != 0xAAAAu && pre != 0x5556u && pre != 0xAAA9u) continue;
    for (int inv = 0; inv < 2; inv++) {
      if (manchester_decode(raw, totalBits, pos, inv != 0, dec, 10) >= 80) {
        if (tpms_parse_schrader_ook_bytes(dec, out)) return true;
      }
    }
  }
  return false;
}

bool tpms_decode_bitstream(const uint8_t* rawBytes, size_t nBytes, bool isFsk, TpmsPacket& out) {
  if (!rawBytes || nBytes < 18) return false;
  const size_t totalBits = nBytes * 8;
  if (isFsk) {
    if (try_fsk_protocols(rawBytes, totalBits, out)) return true;
    return try_ook_protocols(rawBytes, totalBits, out);
  } else {
    if (try_ook_protocols(rawBytes, totalBits, out)) return true;
    return try_fsk_protocols(rawBytes, totalBits, out);
  }
}

static void manchester_encode_bytes(const uint8_t* src, size_t nBytes, bool invert,
                                    uint8_t* dst, size_t dstBitOffset) {
  size_t outPos = dstBitOffset;
  for (size_t i = 0; i < nBytes; i++) {
    for (int b = 7; b >= 0; b--) {
      const uint8_t bit = (src[i] >> b) & 1u;
      // IEEE 802.3: 0 -> 10, 1 -> 01
      uint8_t h0 = bit ? 0u : 1u;
      uint8_t h1 = bit ? 1u : 0u;
      if (invert) { h0 ^= 1u; h1 ^= 1u; }
      set_bit(dst, outPos++, h0);
      set_bit(dst, outPos++, h1);
    }
  }
}

size_t tpms_encode_ford_test_frame(uint32_t id, float psi, int tempC, uint8_t flags,
                                   bool invertPolarity, uint8_t bitShift, uint8_t* outBuf, size_t cap) {
  if (!outBuf || cap < 24) return 0;
  memset(outBuf, 0, cap);
  uint16_t rawP = (uint16_t)(psi * 4.0f + 0.5f);
  if (rawP > 0x1FFu) rawP = 0x1FFu;
  int rawT = tempC + 56;
  if (rawT < 0) rawT = 0;
  if (rawT > 255) rawT = 255;
  uint8_t payload[8];
  payload[0] = (uint8_t)(id >> 24);
  payload[1] = (uint8_t)(id >> 16);
  payload[2] = (uint8_t)(id >> 8);
  payload[3] = (uint8_t)(id);
  payload[4] = (uint8_t)(rawP & 0xFFu);
  payload[5] = (uint8_t)rawT;
  payload[6] = (uint8_t)((flags & ~0x20u) | ((rawP & 0x100u) ? 0x20u : 0u));
  uint8_t sum = 0;
  for (int i = 0; i < 7; i++) sum = (uint8_t)(sum + payload[i]);
  payload[7] = sum;

  const uint8_t sync[4] = {
      invertPolarity ? (uint8_t)0xAA : (uint8_t)0x55,
      invertPolarity ? (uint8_t)0xAA : (uint8_t)0x55,
      invertPolarity ? (uint8_t)0xAA : (uint8_t)0x55,
      invertPolarity ? (uint8_t)0xA9 : (uint8_t)0x56,
  };
  size_t pos = bitShift & 7u;
  for (int i = 0; i < 4; i++)
    for (int b = 7; b >= 0; b--)
      set_bit(outBuf, pos++, (sync[i] >> b) & 1u);
  manchester_encode_bytes(payload, 8, invertPolarity, outBuf, pos);
  pos += 128;
  return (pos + 7) / 8;
}

size_t tpms_encode_schrader_test_frame(uint32_t id28, float kpa, int tempC, uint8_t flags,
                                       uint8_t bitShift, uint8_t* outBuf, size_t cap) {
  if (!outBuf || cap < 22) return 0;
  memset(outBuf, 0, cap);
  uint8_t payload[8];
  payload[0] = (uint8_t)(0xF0u | ((flags >> 4) & 0x0Fu));
  payload[1] = (uint8_t)(((flags & 0x0Fu) << 4) | ((id28 >> 24) & 0x0Fu));
  payload[2] = (uint8_t)(id28 >> 16);
  payload[3] = (uint8_t)(id28 >> 8);
  payload[4] = (uint8_t)(id28);
  int rawP = (int)(kpa / 2.5f + 0.5f);
  if (rawP < 0) rawP = 0;
  if (rawP > 255) rawP = 255;
  int rawT = tempC + 50;
  if (rawT < 0) rawT = 0;
  if (rawT > 255) rawT = 255;
  payload[5] = (uint8_t)rawP;
  payload[6] = (uint8_t)rawT;
  payload[7] = tpms_crc8(payload, 7, 0x07, 0xF0);

  size_t pos = bitShift & 7u;
  // 2 bytes alternating preamble + Manchester payload
  for (int i = 0; i < 16; i++) set_bit(outBuf, pos++, (i & 1) ? 1u : 0u);
  manchester_encode_bytes(payload, 8, false, outBuf, pos);
  pos += 128;
  return (pos + 7) / 8;
}
