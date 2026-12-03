// Host unit tests for CC1101 TPMS multi-protocol bit-stream decoders.
#include "tpms_decode.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int g_checks = 0;
#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); return 1; } g_checks++; } while (0)

int main() {
  // 1. Ford FSK (2017 Fusion Sport OEM TPMS-35 / F2GT-1A180-AB) across normal & inverted FSK polarity
  //    and across ALL bit alignments 0..7!
  for (int inv = 0; inv < 2; inv++) {
    for (int shift = 0; shift < 8; shift++) {
      uint8_t raw[32];
      size_t n = tpms_encode_ford_test_frame(0x0A3F91C4u, 35.25f, 21, 0x08u, inv != 0, (uint8_t)shift, raw, sizeof(raw));
      CHECK(n >= 20);
      TpmsPacket pkt;
      CHECK(tpms_decode_bitstream(raw, n, true, pkt));
      CHECK(pkt.proto == TpmsProto::Ford);
      CHECK(pkt.id == 0x0A3F91C4u);
      CHECK(fabsf(pkt.psi - 35.25f) < 0.01f);
      CHECK(fabsf(pkt.tempC - 21.0f) < 0.01f);
      CHECK(pkt.learn == true);
      CHECK(pkt.moving == false);
    }
  }

  // 2. Verify exact CC1101 hardware FIFO sync behavior:
  //    Suppose CC1101 matches SYNC1=0x55, SYNC0=0x55 at the latest possible preamble bit
  //    on BOTH normal (55 55 55 56) and inverted (AA AA AA A9) Ford FSK bursts, and our driver
  //    prepends {0x55, 0x55} to the captured FIFO bytes!
  for (int inv = 0; inv < 2; inv++) {
    uint8_t air[32];
    size_t n = tpms_encode_ford_test_frame(0xDEADBEEFu, 38.0f, -12, 0x44u, inv != 0, 0, air, sizeof(air));
    CHECK(n >= 20);
    // Simulate CC1101 consuming up to the first 3 bytes (24 bits) or 29 bits (inverted) of preamble
    // and prepending {0x55, 0x55}:
    uint8_t fifoSim[32] = {0};
    fifoSim[0] = 0x55;
    fifoSim[1] = 0x55;
    if (!inv) {
      // CC1101 matched bytes 1..2 (0x55, 0x55), so FIFO starts right at byte 3 (0x56 + payload)
      memcpy(fifoSim + 2, air + 3, n - 3);
      TpmsPacket pkt;
      CHECK(tpms_decode_bitstream(fifoSim, n - 1, true, pkt));
      CHECK(pkt.id == 0xDEADBEEFu);
      CHECK(fabsf(pkt.psi - 38.0f) < 0.01f);
      CHECK(fabsf(pkt.tempC - (-12.0f)) < 0.01f);
      CHECK(pkt.moving == true);
    } else {
      // Inverted air starts with AA AA AA A9 = 10101010 10101010 10101010 10101001 ...
      // Last 0x5555 match ends at bit 28; FIFO starts at bit 29!
      size_t outBit = 16;
      for (size_t b = 29; b < n * 8; b++, outBit++) {
        uint8_t bit = (air[b >> 3] >> (7 - (b & 7))) & 1u;
        if (bit) fifoSim[outBit >> 3] |= (uint8_t)(1u << (7 - (outBit & 7)));
      }
      TpmsPacket pkt;
      CHECK(tpms_decode_bitstream(fifoSim, (outBit + 7) / 8, true, pkt));
      CHECK(pkt.id == 0xDEADBEEFu);
      CHECK(fabsf(pkt.psi - 38.0f) < 0.01f);
      CHECK(fabsf(pkt.tempC - (-12.0f)) < 0.01f);
      CHECK(pkt.moving == true);
    }
  }

  // 3. Ford Transit high-pressure 9th bit (flags 0x20 -> 75.5 psi)
  {
    uint8_t raw[32];
    size_t n = tpms_encode_ford_test_frame(0x12345678u, 75.5f, 35, 0x02u, false, 3, raw, sizeof(raw));
    TpmsPacket pkt;
    CHECK(tpms_decode_bitstream(raw, n, true, pkt));
    CHECK(fabsf(pkt.psi - 75.5f) < 0.01f);
  }

  // 4. Schrader CRC-8 (MRXGG4 / universal aftermarket) across all bit alignments 0..7
  for (int shift = 0; shift < 8; shift++) {
    uint8_t raw[32];
    size_t n = tpms_encode_schrader_test_frame(0x07654321u, 240.0f, 22, 0x81u, (uint8_t)shift, raw, sizeof(raw));
    TpmsPacket pkt;
    CHECK(tpms_decode_bitstream(raw, n, false, pkt));
    CHECK(pkt.proto == TpmsProto::Schrader);
    CHECK(pkt.id == 0x07654321u);
    CHECK(fabsf(pkt.kpa - 240.0f) < 0.01f);
    CHECK(fabsf(pkt.tempC - 22.0f) < 0.01f);
    CHECK(pkt.batteryLow == true);
    CHECK(pkt.learn == true);
  }

  // 5. Schrader EG53MA4 / SMD3MA4 OOK 10-byte payload parser
  {
    uint8_t b[10] = {0x04, 0x21, 0x00, 0x01, 0xAB, 0xCD, 0xEF, 96, 68, 0};
    uint8_t sum = 0;
    for (int i = 0; i < 9; i++) sum = (uint8_t)(sum + b[i]);
    b[9] = sum;
    TpmsPacket pkt;
    CHECK(tpms_parse_schrader_ook_bytes(b, pkt));
    CHECK(pkt.proto == TpmsProto::SchraderOok);
    CHECK(pkt.id == 0xABCDEFu);
    CHECK(fabsf(pkt.kpa - 240.0f) < 0.01f);
    CHECK(fabsf(pkt.tempC - 20.0f) < 0.01f);
  }

  // 6. Pacific / Toyota PMV-C210 9-byte payload parser
  {
    // ID = 0xCAFE1234, rawP = 168 ((168*0.25)-7 = 35.0 psi), rawT = 60 (20 C), batLow = 0
    uint8_t b[9] = {0};
    b[0] = 0xCA; b[1] = 0xFE; b[2] = 0x12; b[3] = 0x34;
    uint8_t rawP = 168, rawT = 60;
    b[4] = (uint8_t)((rawP >> 1) & 0x7Fu);
    b[5] = (uint8_t)(((rawP & 1u) << 7) | ((rawT >> 1) & 0x7Fu));
    b[6] = (uint8_t)((rawT & 1u) << 7);
    b[7] = (uint8_t)(rawP ^ 0xFFu);
    b[8] = tpms_crc8(b, 8, 0x07, 0x80);
    TpmsPacket pkt;
    CHECK(tpms_parse_pmv_bytes(b, pkt));
    CHECK(pkt.proto == TpmsProto::Pmv);
    CHECK(pkt.id == 0xCAFE1234u);
    CHECK(fabsf(pkt.psi - 35.0f) < 0.01f);
    CHECK(fabsf(pkt.tempC - 20.0f) < 0.01f);
  }

  // 7. Reject corrupted checksums & thermal noise
  {
    uint8_t noise[30];
    for (int i = 0; i < 30; i++) noise[i] = (uint8_t)(i * 73 + 19);
    TpmsPacket pkt;
    CHECK(!tpms_decode_bitstream(noise, sizeof(noise), true, pkt));
    CHECK(!tpms_decode_bitstream(noise, sizeof(noise), false, pkt));

    uint8_t badFord[8] = {0x0A, 0x3F, 0x91, 0xC4, 140, 76, 0x02, 0x00};
    CHECK(!tpms_parse_ford_bytes(badFord, pkt));
  }

  printf("test_tpms: %d checks passed\n", g_checks);
  return 0;
}
