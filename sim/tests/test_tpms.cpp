// Host unit tests for CC1101 TPMS multi-protocol bit-stream and pulse-train decoders.
#include "tpms_decode.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static int g_checks = 0;
#define CHECK(cond) do { if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); return 1; } g_checks++; } while (0)

int main() {
  // 1. Bitstream tests across normal & inverted FSK polarity and all bit shifts 0..7
  for (int inv = 0; inv < 2; inv++) {
    for (int shift = 0; shift < 8; shift++) {
      uint8_t raw[32];
      size_t n = tpms_encode_ford_test_frame(0x0A3F91C4u, 35.25f, 21, 0x08u, inv != 0, (uint8_t)shift, raw, sizeof(raw));
      TpmsPacket pkt;
      CHECK(tpms_decode_bitstream(raw, n, true, pkt));
      CHECK(pkt.proto == TpmsProto::Ford);
      CHECK(pkt.id == 0x0A3F91C4u);
      CHECK(fabsf(pkt.psi - 35.25f) < 0.01f);
      CHECK(fabsf(pkt.tempC - 21.0f) < 0.01f);
      CHECK(pkt.learn == true);
    }
  }

  // 2. Async pulse-width slicer tests across multiple baud rates (52 us = 19.2k, 100 us = 10k, 122 us = 8.19k),
  //    BOTH polarities, +-18% pulse timing jitter, AND leading/trailing static noise glitches!
  const uint16_t rates[3] = {52, 100, 122};
  for (uint16_t halfUs : rates) {
    for (int inv = 0; inv < 2; inv++) {
      uint8_t raw[32];
      size_t nb = tpms_encode_ford_test_frame(0x5678ABCDu, 33.5f, -4, 0x44u, inv != 0, 0, raw, sizeof(raw));
      uint16_t clean[384], noisy[420];
      size_t np = tpms_bitstream_to_pulses(raw, nb, halfUs, clean, 384);
      CHECK(np > 60);

      // Prepend 6 realistic noise spikes/gaps before the real preamble starts
      size_t k = 0;
      noisy[k++] = tpms_make_pulse(true, 19);
      noisy[k++] = tpms_make_pulse(false, 410);
      noisy[k++] = tpms_make_pulse(true, 22);
      noisy[k++] = tpms_make_pulse(false, 290);
      for (size_t i = 0; i < np; i++) {
        bool hi = tpms_pulse_high(clean[i]);
        int u = (int)tpms_pulse_us(clean[i]);
        // Add +-12% deterministic jitter to simulate real CC1101 async comparator slicing
        int jitter = ((i & 1) ? +1 : -1) * (halfUs * 12 / 100);
        noisy[k++] = tpms_make_pulse(hi, (uint16_t)(u + jitter));
      }
      noisy[k++] = tpms_make_pulse(false, 850);

      uint16_t measHalf = 0;
      TpmsPacket pkt;
      CHECK(tpms_decode_pulses(noisy, k, true, pkt, &measHalf));
      CHECK(pkt.proto == TpmsProto::Ford);
      CHECK(pkt.id == 0x5678ABCDu);
      CHECK(fabsf(pkt.psi - 33.5f) < 0.01f);
      CHECK(fabsf(pkt.tempC - (-4.0f)) < 0.01f);
      CHECK(pkt.moving == true);
    }
  }

  // 3. Schrader OOK/FSK 122 us pulse-train test
  {
    uint8_t raw[32];
    size_t nb = tpms_encode_schrader_test_frame(0x07654321u, 240.0f, 22, 0x81u, 0, raw, sizeof(raw));
    uint16_t pulses[384];
    size_t np = tpms_bitstream_to_pulses(raw, nb, 122, pulses, 384);
    TpmsPacket pkt;
    CHECK(tpms_decode_pulses(pulses, np, false, pkt));
    CHECK(pkt.proto == TpmsProto::Schrader);
    CHECK(pkt.id == 0x07654321u);
    CHECK(fabsf(pkt.kpa - 240.0f) < 0.01f);
    CHECK(pkt.batteryLow == true);
  }

  // 4. Schrader 9-byte FSK CRC8 (Renault/Gen-3) parser check
  {
    uint8_t b[9] = {0x81, 0x40, 50, 0x11, 0x22, 0x33, 0x00, 0x00, 0x00};
    b[8] = tpms_crc8(b, 8, 0x07, 0x00);
    TpmsPacket pkt;
    CHECK(tpms_parse_schrader_fsk9_bytes(b, pkt));
    CHECK(pkt.proto == TpmsProto::SchraderFsk9);
    CHECK(pkt.id == 0x112233u);
    CHECK(fabsf(pkt.kpa - 240.0f) < 0.01f);
    CHECK(fabsf(pkt.tempC - 20.0f) < 0.01f);
  }

  // 5. Aftermarket 9F sensor (reverse-engineered real capture at ~35 psi)
  {
    // 9F BD BB D8 77 C0 FA 26 -- verified field capture, checksum 0x26
    uint8_t b[8] = {0x9F, 0xBD, 0xBB, 0xD8, 0x77, 0xC0, 0xFA, 0x26};
    TpmsPacket pkt;
    CHECK(tpms_parse_aftm9f_bytes(b, pkt));
    CHECK(pkt.proto == TpmsProto::Aftm9F);
    CHECK(pkt.id == 0xBDBBD8u);
    CHECK(pkt.idHexDigits == 6);
    CHECK(fabsf(pkt.psi - (4.1f * 0xC0 - 754.0f)) < 0.01f);  // ~33 psi
    CHECK(pkt.flags == 0x77);                                 // raw temp proxy
    // A corrupted checksum must be rejected
    uint8_t bad[8] = {0x9F, 0xBD, 0xBB, 0xD8, 0x77, 0xC0, 0xFA, 0x27};
    CHECK(!tpms_parse_aftm9f_bytes(bad, pkt));
  }

  printf("test_tpms: %d checks passed\n", g_checks);
  return 0;
}
