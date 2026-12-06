#include "tpms_decode.h"
#include <string.h>

const char* tpms_proto_name(TpmsProto p) {
  switch (p) {
    case TpmsProto::Ford: return "Ford FSK";
    case TpmsProto::Schrader: return "Schrader";
    case TpmsProto::SchraderOok: return "Schrader OOK";
    case TpmsProto::Pmv: return "PMV FSK";
    case TpmsProto::SchraderFsk9: return "Schrader FSK";
    case TpmsProto::Aftm9F: return "Aftermarket";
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

static size_t manchester_decode(const uint8_t* raw, size_t totalBits, size_t startBit,
                                bool invert, uint8_t* outBytes, size_t maxOutBytes) {
  memset(outBytes, 0, maxOutBytes);
  size_t outBits = 0;
  const size_t maxBits = maxOutBytes * 8;
  for (size_t pos = startBit; pos + 1 < totalBits && outBits < maxBits; pos += 2) {
    uint8_t b0 = get_bit(raw, pos) ^ (invert ? 1u : 0u);
    uint8_t b1 = get_bit(raw, pos + 1) ^ (invert ? 1u : 0u);
    if (b0 == b1) break;
    set_bit(outBytes, outBits, b1);
    outBits++;
  }
  return outBits;
}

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
    if (b0 == prev) break;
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
  uint8_t sum = 0, nonZero = 0;
  for (int i = 0; i < 9; i++) { sum = (uint8_t)(sum + b[i]); nonZero |= b[i]; }
  if (!nonZero || sum != b[9]) return false;
  const uint32_t id = ((uint32_t)b[4] << 16) | ((uint32_t)b[5] << 8) | b[6];
  if (id == 0 || id == 0xFFFFFFu) return false;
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

// Schrader Gen-3 / Renault / Ford aftermarket 9-byte FSK (CRC-8 poly 0x07, init 0x00)
bool tpms_parse_schrader_fsk9_bytes(const uint8_t b[9], TpmsPacket& out) {
  if (tpms_crc8(b, 8, 0x07, 0x00) != b[8]) return false;
  // Layout: b[0]=flags, b[1..2]=pressure(10 bits in 0.75 kPa) or b[1..3]/b[4..6] ID
  const uint32_t id = ((uint32_t)b[3] << 16) | ((uint32_t)b[4] << 8) | b[5];
  if (id == 0 || id == 0xFFFFFFu || (b[6] == 0 && b[7] == 0 && b[0] == 0)) return false;
  // Require reserved trailing bytes b[6..7] == 0x0000 or 0xFFFF in standard 9-byte Renault/Schrader frame
  if (!((b[6] == 0x00 && b[7] == 0x00) || (b[6] == 0xFF && b[7] == 0xFF))) return false;
  const uint16_t rawP = (uint16_t)(((b[0] & 0x03u) << 8) | b[1]);
  const float kpa = rawP * 0.75f;
  const float psi = kpa * 0.1450377f;
  const float tempC = (float)((int)b[2] - 30);
  if (psi > 110.0f || tempC < -45.0f || tempC > 130.0f) return false;

  out = TpmsPacket{};
  out.proto = TpmsProto::SchraderFsk9;
  out.id = id;
  out.idHexDigits = 6;
  out.psi = psi;
  out.kpa = kpa;
  out.tempC = tempC;
  out.flags = (uint8_t)(b[0] >> 2);
  memcpy(out.raw, b, 9);
  out.rawLen = 9;
  return true;
}

// Aftermarket 8-byte FSK Manchester sensor (reverse-engineered on a 2017 Fusion
// summer-tire set). Frame: 9F | ID[3] | temp | press | FA | checksum
//   checksum = (sum(b[0..6]) + 6) & 0xFF
// Pressure (b[5]) is COARSE on this sensor - it only moves ~1 count per ~4 psi,
// so the scale below is a best-fit from three field captures (18/30/35 psi) and
// is only accurate to a few psi. Temperature (b[4]) is a raw, uncalibrated proxy
// (it swings hard with the gas temperature); the raw byte is kept in out.raw[4].
bool tpms_parse_aftm9f_bytes(const uint8_t b[8], TpmsPacket& out) {
  if (b[0] != 0x9F || b[6] != 0xFA) return false;
  uint8_t sum = 6;
  for (int i = 0; i < 7; i++) sum = (uint8_t)(sum + b[i]);
  if (sum != b[7]) return false;
  const uint32_t id = ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
  if (id == 0 || id == 0xFFFFFFu) return false;

  // psi ~= 4.1 * b[5] - 754  (coarse, ~4 psi / count)
  float psi = 4.1f * (float)b[5] - 754.0f;
  if (psi < 0.0f) psi = 0.0f;
  if (psi > 120.0f) return false;

  out = TpmsPacket{};
  out.proto = TpmsProto::Aftm9F;
  out.id = id;
  out.idHexDigits = 6;
  out.psi = psi;
  out.kpa = psi / 0.1450377f;
  out.tempC = 0.0f;   // uncalibrated on this sensor; raw temp proxy is out.raw[4]
  out.flags = b[4];   // raw temperature proxy
  memcpy(out.raw, b, 8);
  out.rawLen = 8;
  return true;
}

static uint16_t read_u16_bits(const uint8_t* raw, size_t bitPos) {
  uint16_t v = 0;
  for (int i = 0; i < 16; i++) v = (uint16_t)((v << 1) | get_bit(raw, bitPos + i));
  return v;
}

static uint16_t read_u12_bits(const uint8_t* raw, size_t bitPos) {
  uint16_t v = 0;
  for (int i = 0; i < 12; i++) v = (uint16_t)((v << 1) | get_bit(raw, bitPos + i));
  return v;
}

static bool try_fsk_protocols(const uint8_t* raw, size_t totalBits, TpmsPacket& out) {
  uint8_t dec[12];
  // 1. Ford FSK & Schrader 9-byte FSK: match full 16-bit sync 0x5556 / 0xAAA9 OR short 12-bit 0x556 / 0xAA9
  //    (in case AGC clipped early preamble bits on a fast wake burst!).
  for (size_t pos = 0; pos + 12 + 128 <= totalBits; pos++) {
    const uint16_t w12 = read_u12_bits(raw, pos);
    if (w12 == 0x556u || w12 == 0xAA9u) {
      const bool inv = (w12 == 0xAA9u);
      const size_t nBits = manchester_decode(raw, totalBits, pos + 12, inv, dec, 9);
      if (nBits >= 64 && tpms_parse_ford_bytes(dec, out)) return true;
      if (nBits >= 72 && tpms_parse_schrader_fsk9_bytes(dec, out)) return true;
      if (nBits >= 64 && tpms_parse_aftm9f_bytes(dec, out)) return true;
    }
    if (pos + 16 + 144 <= totalBits) {
      const uint16_t w16 = read_u16_bits(raw, pos);
      if (w16 == 0x55A6u || w16 == 0xAA59u || w16 == 0xA9A6u || w16 == 0x5659u) {
        for (int inv = 0; inv < 2; inv++) {
          if (diff_manchester_decode(raw, totalBits, pos + 16, inv != 0, dec, 9) >= 72) {
            if (tpms_parse_pmv_bytes(dec, out)) return true;
          }
        }
      }
    }
  }
  // 2. Schrader CRC-8 (0xF nibble + 7 bytes + CRC8)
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
  for (size_t pos = 0; pos + 128 <= totalBits; pos++) {
    for (int inv = 0; inv < 2; inv++) {
      if (manchester_decode(raw, totalBits, pos, inv != 0, dec, 8) >= 64) {
        if ((dec[0] >> 4) == 0x0Fu && tpms_parse_schrader_bytes(dec, out)) return true;
      }
    }
  }
  for (size_t pos = 12; pos + 160 <= totalBits; pos++) {
    const uint16_t pre = read_u12_bits(raw, pos - 12);
    if (pre != 0x555u && pre != 0xAAAu && pre != 0x556u && pre != 0xAA9u) continue;
    for (int inv = 0; inv < 2; inv++) {
      if (manchester_decode(raw, totalBits, pos, inv != 0, dec, 10) >= 80) {
        if (tpms_parse_schrader_ook_bytes(dec, out)) return true;
      }
    }
  }
  return false;
}

bool tpms_decode_bitstream(const uint8_t* rawBytes, size_t nBytes, bool isFsk, TpmsPacket& out) {
  if (!rawBytes || nBytes < 17) return false;
  const size_t totalBits = nBytes * 8;
  if (isFsk) {
    if (try_fsk_protocols(rawBytes, totalBits, out)) return true;
    return try_ook_protocols(rawBytes, totalBits, out);
  } else {
    if (try_ook_protocols(rawBytes, totalBits, out)) return true;
    return try_fsk_protocols(rawBytes, totalBits, out);
  }
}

// ---- Baud-independent microsecond pulse-width slicer ----------------------------------
static uint16_t detect_preamble_half_us(const uint16_t* pulses, size_t count) {
  uint16_t bestMean = 0;
  size_t bestRun = 0;
  size_t i = 0;
  while (i + 8 <= count) {
    uint16_t ref = tpms_pulse_us(pulses[i]);
    if (ref < 32 || ref > 165) { i++; continue; }
    uint32_t sum = ref;
    size_t run = 1;
    for (size_t j = i + 1; j < count; j++) {
      uint16_t u = tpms_pulse_us(pulses[j]);
      uint16_t avg = (uint16_t)(sum / run);
      uint16_t tol = (uint16_t)(avg * 38 / 100 + 6);
      if (u + tol < avg || u > avg + tol) break;
      sum += u;
      run++;
    }
    if (run >= 8 && run > bestRun) {
      bestRun = run;
      bestMean = (uint16_t)(sum / run);
    }
    i += run;
  }
  return bestMean;
}

// Extract raw Manchester bytes after a sync pattern for live RF diagnostics when vendor CRC differs.
static void try_extract_preview(const uint8_t* rawBits, size_t nBits, uint8_t* preview, size_t* previewLen) {
  if (!preview || !previewLen || *previewLen > 0) return;
  uint8_t dec[8];
  for (size_t pos = 0; pos + 12 + 96 <= nBits; pos++) {
    uint16_t w12 = read_u12_bits(rawBits, pos);
    if (w12 == 0x556u || w12 == 0xAA9u) {
      size_t got = manchester_decode(rawBits, nBits, pos + 12, w12 == 0xAA9u, dec, 8);
      if (got >= 48) {
        size_t nb = got / 8;
        if (nb > 8) nb = 8;
        memcpy(preview, dec, nb);
        *previewLen = nb;
        return;
      }
    }
  }
}

static bool slice_and_decode_at_rate(const uint16_t* pulses, size_t count, uint16_t halfUs, bool isFsk,
                                     TpmsPacket& out, uint8_t* preview, size_t* previewLen) {
  if (halfUs < 25 || halfUs > 200) return false;
  const uint16_t min1 = (uint16_t)(halfUs * 38 / 100);     // 0.38 T
  const uint16_t max1 = (uint16_t)(halfUs * 148 / 100);    // 1.48 T -> 1 half-bit
  const uint16_t max2 = (uint16_t)(halfUs * 275 / 100);    // 2.75 T -> 2 half-bits
  const uint16_t max3 = (uint16_t)(halfUs * 385 / 100);    // 3.85 T -> 3 half-bits (sync violation)

  uint8_t bitBuf[96];
  memset(bitBuf, 0, sizeof(bitBuf));
  size_t nBits = 0;
  const size_t maxBits = sizeof(bitBuf) * 8;

  auto flush_segment = [&]() -> bool {
    if (nBits >= 136) {
      try_extract_preview(bitBuf, nBits, preview, previewLen);
      if (tpms_decode_bitstream(bitBuf, (nBits + 7) / 8, isFsk, out)) {
        out.halfBitUs = halfUs;
        return true;
      }
    }
    nBits = 0;
    memset(bitBuf, 0, sizeof(bitBuf));
    return false;
  };

  for (size_t i = 0; i < count; i++) {
    const uint8_t lvl = tpms_pulse_high(pulses[i]) ? 1u : 0u;
    const uint16_t u = tpms_pulse_us(pulses[i]);
    int emit = 0;
    if (u >= min1 && u <= max1) emit = 1;
    else if (u > max1 && u <= max2) emit = 2;
    else if (u > max2 && u <= max3) emit = 3;
    else {
      if (flush_segment()) return true;
      continue;
    }
    for (int k = 0; k < emit; k++) {
      if (nBits < maxBits) set_bit(bitBuf, nBits++, lvl);
    }
    if (nBits >= maxBits) {
      if (flush_segment()) return true;
    }
  }
  return flush_segment();
}

bool tpms_decode_pulses(const uint16_t* pulses, size_t pulseCount, bool isFsk, TpmsPacket& out,
                        uint16_t* measuredHalfUs, uint8_t* rawPreview, size_t* rawPreviewLen) {
  if (rawPreviewLen) *rawPreviewLen = 0;
  if (!pulses || pulseCount < 40) return false;

  const uint16_t autoHalf = detect_preamble_half_us(pulses, pulseCount);
  if (measuredHalfUs) *measuredHalfUs = autoHalf;

  // Candidate half-bit durations (us): auto-detected preamble rate first, then all standard TPMS rates:
  //   52 us = 19.23 kBaud (Ford Continental/Motorcraft FSK, PMV-C210)
  //   50 us = 20.00 kBaud (Schrader FSK, Autel)
  //  100 us = 10.00 kBaud / 9.6 kBaud (Ford/Schrader medium-rate FSK/OOK)
  //  122 us =  8.19 kBaud (Schrader OOK EG53MA4 / SMD3MA4 / MRXGG4)
  const uint16_t cands[5] = {autoHalf, 52, 50, 100, 122};
  for (int i = 0; i < 5; i++) {
    uint16_t h = cands[i];
    if (!h) continue;
    bool dup = false;
    for (int j = 0; j < i; j++)
      if (cands[j] && (h > cands[j] ? h - cands[j] : cands[j] - h) <= 4) dup = true;
    if (dup) continue;
    if (slice_and_decode_at_rate(pulses, pulseCount, h, isFsk, out, rawPreview, rawPreviewLen)) {
      if (measuredHalfUs && !*measuredHalfUs) *measuredHalfUs = h;
      return true;
    }
  }
  return false;
}

static void manchester_encode_bytes(const uint8_t* src, size_t nBytes, bool invert,
                                    uint8_t* dst, size_t dstBitOffset) {
  size_t outPos = dstBitOffset;
  for (size_t i = 0; i < nBytes; i++) {
    for (int b = 7; b >= 0; b--) {
      const uint8_t bit = (src[i] >> b) & 1u;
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
  for (int i = 0; i < 16; i++) set_bit(outBuf, pos++, (i & 1) ? 1u : 0u);
  manchester_encode_bytes(payload, 8, false, outBuf, pos);
  pos += 128;
  return (pos + 7) / 8;
}

size_t tpms_bitstream_to_pulses(const uint8_t* rawBytes, size_t nBytes, uint16_t halfBitUs,
                                uint16_t* outPulses, size_t maxPulses) {
  if (!rawBytes || !nBytes || !outPulses || !maxPulses) return 0;
  const size_t totalBits = nBytes * 8;
  size_t outN = 0;
  uint8_t curLvl = get_bit(rawBytes, 0);
  uint16_t curUs = halfBitUs;
  for (size_t i = 1; i < totalBits; i++) {
    uint8_t b = get_bit(rawBytes, i);
    if (b == curLvl) {
      curUs = (uint16_t)(curUs + halfBitUs);
    } else {
      if (outN < maxPulses) outPulses[outN++] = tpms_make_pulse(curLvl != 0, curUs);
      curLvl = b;
      curUs = halfBitUs;
    }
  }
  if (outN < maxPulses) outPulses[outN++] = tpms_make_pulse(curLvl != 0, curUs);
  return outN;
}
