// Portable TPMS RF packet & pulse-train decoder (host-testable, no hardware dependencies).
// Supports:
//   - Ford TPMS (315 / 433.92 MHz 2-FSK ~19.2 kBaud or ~9.6-10 kBaud Manchester:
//     Motorcraft TPMS-35, F2GT-1A180-AB, Continental/VDO — OEM on 2015-2020 Ford Fusion & CGEA 1.3)
//   - Schrader CRC-8 64/68-bit OOK & FSK (MRXGG4 / MRXAG2SZ3 / universal programmable sensors)
//   - Schrader / Renault 9-byte FSK CRC-8 (poly 0x07, init 0x00)
//   - Schrader EG53MA4 / SMD3MA4 OOK 80-bit additive checksum (Ford DE8T / GM 315 MHz)
//   - Pacific / Toyota PMV-C210 2-FSK Differential Manchester CRC-8
#pragma once
#include <stddef.h>
#include <stdint.h>

enum class TpmsProto : uint8_t {
  None = 0,
  Ford = 1,          // Ford 8-byte FSK Manchester (ID32, PSI*4, T-56C, flags, sum8)
  Schrader = 2,      // Schrader 8-byte sync 0xF + ID28 + 2.5kPa + T-50C + CRC8(0x07,0xF0)
  SchraderOok = 3,   // Schrader EG53MA4/SMD3MA4 10-byte OOK (flags32, ID24, 2.5kPa, F, sum8)
  Pmv = 4,           // Pacific / Toyota PMV-C210 9-byte Diff-Manchester CRC8(0x07,0x80)
  SchraderFsk9 = 5,  // Schrader Gen-3 / Renault 9-byte FSK CRC8(0x07,0x00)
  Aftm9F = 6,        // Aftermarket 8-byte FSK Manchester: 9F + ID24 + temp + press(coarse) + 0xFA + sum8+6
};

// Pulse encoding for tpms_decode_pulses: MSB (0x8000) = level (1=HIGH, 0=LOW), bits 14:0 = width in us.
static constexpr uint16_t TPMS_PULSE_HIGH = 0x8000u;
static inline uint16_t tpms_make_pulse(bool high, uint16_t us) {
  if (us > 0x7FFFu) us = 0x7FFFu;
  return (uint16_t)((high ? TPMS_PULSE_HIGH : 0u) | us);
}
static inline bool tpms_pulse_high(uint16_t p) { return (p & TPMS_PULSE_HIGH) != 0; }
static inline uint16_t tpms_pulse_us(uint16_t p) { return (uint16_t)(p & 0x7FFFu); }

struct TpmsPacket {
  TpmsProto proto = TpmsProto::None;
  uint32_t id = 0;          // sensor serial ID (24/28/32-bit depending on protocol)
  uint8_t idHexDigits = 8;  // 6, 7, or 8 hex digits for display
  float psi = 0.0f;         // gauge pressure in PSI
  float kpa = 0.0f;         // gauge pressure in kPa
  float tempC = 0.0f;       // sensor temperature in Celsius
  uint8_t flags = 0;        // protocol status flags
  bool batteryLow = false;  // low sensor battery flag (when protocol carries it)
  bool moving = false;      // wheel rotating / moving flag
  bool learn = false;       // LF trigger / rapid-deflation learn burst
  uint8_t raw[10] = {0};    // decoded payload bytes
  uint8_t rawLen = 0;
  uint16_t halfBitUs = 0;   // measured half-bit duration in us (e.g. 52, 100, 122)
  int rssiDbm = -128;       // filled by radio layer
  uint32_t freqKhz = 0;     // 315000 or 433920, filled by radio layer
};

const char* tpms_proto_name(TpmsProto p);

// CRC-8 helper (MSB-first).
uint8_t tpms_crc8(const uint8_t* data, size_t len, uint8_t poly, uint8_t init);

// Direct payload decoders (from already-Manchester-decoded bytes).
bool tpms_parse_ford_bytes(const uint8_t b[8], TpmsPacket& out);
bool tpms_parse_schrader_bytes(const uint8_t b[8], TpmsPacket& out);
bool tpms_parse_schrader_ook_bytes(const uint8_t b[10], TpmsPacket& out);
bool tpms_parse_pmv_bytes(const uint8_t b[9], TpmsPacket& out);
bool tpms_parse_schrader_fsk9_bytes(const uint8_t b[9], TpmsPacket& out);
bool tpms_parse_aftm9f_bytes(const uint8_t b[8], TpmsPacket& out);

// Scan a raw demodulated half-bit stream across all bit alignments and both polarities.
bool tpms_decode_bitstream(const uint8_t* rawBytes, size_t nBytes, bool isFsk, TpmsPacket& out);

// Decode directly from a raw async demodulator pulse train (any baud rate: ~8.2k, ~9.6k, ~10k, ~19.2k, ~20k!).
// Also optionally outputs `measuredHalfUs` and up to 8 raw Manchester-decoded bytes into `rawPreview`
// if a clean Manchester preamble+body was heard even from an unknown vendor protocol.
bool tpms_decode_pulses(const uint16_t* pulses, size_t pulseCount, bool isFsk, TpmsPacket& out,
                        uint16_t* measuredHalfUs = nullptr, uint8_t* rawPreview = nullptr, size_t* rawPreviewLen = nullptr);

// Test frame generators (host unit tests & bench self-test).
size_t tpms_encode_ford_test_frame(uint32_t id, float psi, int tempC, uint8_t flags,
                                   bool invertPolarity, uint8_t bitShift, uint8_t* outBuf, size_t cap);
size_t tpms_encode_schrader_test_frame(uint32_t id28, float kpa, int tempC, uint8_t flags,
                                       uint8_t bitShift, uint8_t* outBuf, size_t cap);
size_t tpms_bitstream_to_pulses(const uint8_t* rawBytes, size_t nBytes, uint16_t halfBitUs,
                                uint16_t* outPulses, size_t maxPulses);
