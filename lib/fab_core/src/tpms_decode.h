// Portable TPMS RF packet decoder (host-testable, no hardware dependencies).
// Supports:
//   - Ford TPMS (315 / 433.92 MHz 2-FSK ~19.2 kBaud Manchester: Motorcraft TPMS-35,
//     F2GT-1A180-AB, Continental/VDO S180084730Z — OEM on 2017 Ford Fusion Sport & CGEA 1.3)
//   - Schrader OOK/FSK 64-bit / 68-bit CRC-8 (MRXGG4 / universal programmable sensors)
//   - Schrader EG53MA4 / SMD3MA4 OOK 80-bit additive checksum (older Ford / GM 315 MHz)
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
};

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

// Scan a raw demodulated half-bit stream (MSB-first per byte, as clocked out of CC1101 RX FIFO
// with MANCHESTER_EN=0) across all bit alignments and both FSK/OOK polarities.
// `isFsk` prioritizes FSK protocols (Ford, PMV, Schrader-FSK); when false, tries OOK Schrader
// protocols first and then FSK as fallback.
bool tpms_decode_bitstream(const uint8_t* rawBytes, size_t nBytes, bool isFsk, TpmsPacket& out);

// Encode helpers (used by host unit tests and bench demo mode to synthesize genuine bitstreams).
// Writes raw half-bits (with alternating preamble + sync word + Manchester-encoded payload)
// into `outBuf` (must be >= 28 bytes); returns number of bytes written.
size_t tpms_encode_ford_test_frame(uint32_t id, float psi, int tempC, uint8_t flags,
                                   bool invertPolarity, uint8_t bitShift, uint8_t* outBuf, size_t cap);
size_t tpms_encode_schrader_test_frame(uint32_t id28, float kpa, int tempC, uint8_t flags,
                                       uint8_t bitShift, uint8_t* outBuf, size_t cap);
