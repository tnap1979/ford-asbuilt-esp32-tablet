#include "ford_seedkey.h"
#include <string.h>

// --- SHA-1 -------------------------------------------------------------------
static inline uint32_t rotl32(uint32_t x, uint8_t n) { return (x << n) | (x >> (32U - n)); }
static inline uint32_t rotr32(uint32_t x, uint8_t n) { return (x >> n) | (x << (32U - n)); }

static void sha1_block(uint32_t state[5], const uint8_t block[64]) {
  uint32_t w[80];
  for (int i = 0; i < 16; ++i)
    w[i] = ((uint32_t)block[4 * i] << 24) | ((uint32_t)block[4 * i + 1] << 16) | ((uint32_t)block[4 * i + 2] << 8) | block[4 * i + 3];
  for (int i = 16; i < 80; ++i) w[i] = rotl32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
  uint32_t a = state[0], b = state[1], c = state[2], d = state[3], e = state[4];
  for (int i = 0; i < 80; ++i) {
    uint32_t f, k;
    if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999U; }
    else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1U; }
    else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCU; }
    else { f = b ^ c ^ d; k = 0xCA62C1D6U; }
    uint32_t t = rotl32(a, 5) + f + e + k + w[i];
    e = d; d = c; c = rotl32(b, 30); b = a; a = t;
  }
  state[0] += a; state[1] += b; state[2] += c; state[3] += d; state[4] += e;
}

// SHA-1 of exactly one 64-byte prefix block followed by a short (<56 byte) message.
static void sha1_prefix_msg(const uint8_t b0[64], const uint8_t* msg, size_t msgLen, uint8_t out[20]) {
  uint32_t state[5] = {0x67452301U, 0xEFCDAB89U, 0x98BADCFEU, 0x10325476U, 0xC3D2E1F0U};
  sha1_block(state, b0);
  uint8_t b1[64];
  memset(b1, 0, sizeof(b1));
  memcpy(b1, msg, msgLen);
  b1[msgLen] = 0x80U;
  uint32_t bits = (uint32_t)((64U + msgLen) * 8U);
  b1[60] = (uint8_t)(bits >> 24);
  b1[61] = (uint8_t)(bits >> 16);
  b1[62] = (uint8_t)(bits >> 8);
  b1[63] = (uint8_t)bits;
  sha1_block(state, b1);
  for (int i = 0; i < 5; ++i) {
    out[4 * i] = (uint8_t)(state[i] >> 24);
    out[4 * i + 1] = (uint8_t)(state[i] >> 16);
    out[4 * i + 2] = (uint8_t)(state[i] >> 8);
    out[4 * i + 3] = (uint8_t)state[i];
  }
}

// --- Per-module secrets (from the IPC ROM; same values FORScan-class tools use) --
static const uint8_t kSecL1[12]  = {0xE5, 0xC4, 0xF6, 0x28, 0x43, 0x8C, 0xFB, 0x4E, 0xE0, 0x0D, 0x6A, 0x3D};
static const uint8_t kSecL3[12]  = {0xB2, 0x17, 0xF1, 0xA0, 0x1C, 0xC5, 0xA1, 0x5B, 0x37, 0x7B, 0xCF, 0x6A};
static const uint8_t kSecL61[12] = {0xE1, 0xDC, 0xC9, 0x0E, 0x06, 0x2D, 0x1B, 0xD7, 0x44, 0x64, 0x16, 0x60};

static void c2_key16(const uint8_t seed[16], uint8_t level, uint8_t key[16]) {
  if (level == 0x61) {  // arithmetic/rotate mixer
    uint32_t S[4], K[4];
    for (int i = 0; i < 4; ++i) {
      S[i] = ((uint32_t)seed[4 * i] << 24) | ((uint32_t)seed[4 * i + 1] << 16) | ((uint32_t)seed[4 * i + 2] << 8) | seed[4 * i + 3];
      K[i] = ((uint32_t)kSecL61[3 * i] << 16) | ((uint32_t)kSecL61[3 * i + 1] << 8) | kSecL61[3 * i + 2];
    }
    uint32_t v0 = rotl32(S[0] * K[0], 10), v1 = rotr32(S[1] % K[1], 9), v2 = rotl32(S[2] | K[2], 5), v3 = rotr32(S[3] - K[3], 14);
    uint32_t E[4];
    E[0] = (v0 ^ v1) + (v2 & v3);
    E[1] = (v0 + v1) & (v2 ^ v3);
    E[2] = (v0 * v1) | (v3 ? (v2 % v3) : 0U);
    E[3] = (v0 - v1) ^ (v2 * v3);
    for (int i = 0; i < 4; ++i) {
      key[4 * i] = (uint8_t)(E[i] >> 24);
      key[4 * i + 1] = (uint8_t)(E[i] >> 16);
      key[4 * i + 2] = (uint8_t)(E[i] >> 8);
      key[4 * i + 3] = (uint8_t)E[i];
    }
    return;
  }
  // Levels 1 and 3: HMAC-SHA1(secret, "zaCK" || seed), take bytes 4..19 of the digest.
  const uint8_t* sec = (level == 0x01) ? kSecL1 : kSecL3;
  uint8_t msg[20] = {0x7A, 0x61, 0x43, 0x4B};  // "zaCK"
  memcpy(msg + 4, seed, 16);
  uint8_t ipad[64], opad[64];
  memset(ipad, 0x36, 64);
  memset(opad, 0x5C, 64);
  for (int i = 0; i < 12; ++i) { ipad[i] ^= sec[i]; opad[i] ^= sec[i]; }
  uint8_t inner[20], outer[20];
  sha1_prefix_msg(ipad, msg, 20, inner);
  sha1_prefix_msg(opad, inner, 20, outer);
  memcpy(key, outer + 4, 16);
}

static uint32_t lfsr24(uint32_t seed) {
  if (seed == 0) return 0;
  uint32_t k = seed;
  for (int i = 0; i < 32; ++i) k = (k & 0x800000U) ? (((k << 1) ^ 0x109028U) & 0xFFFFFFU) : ((k << 1) & 0xFFFFFFU);
  return (k ^ 0xC541A9U) & 0xFFFFFFU;
}

bool ford_seed_is_zero(const uint8_t* seed, size_t seedLen) {
  for (size_t i = 0; i < seedLen; ++i)
    if (seed[i]) return false;
  return true;
}

size_t ford_seed_to_key(uint8_t level, const uint8_t* seed, size_t seedLen, uint8_t* key, size_t keyCap) {
  if (seedLen == 16 && keyCap >= 16) {
    c2_key16(seed, level, key);
    return 16;
  }
  if (seedLen == 3 && keyCap >= 3) {
    uint32_t s = ((uint32_t)seed[0] << 16) | ((uint32_t)seed[1] << 8) | seed[2];
    uint32_t k = lfsr24(s);
    key[0] = (uint8_t)(k >> 16);
    key[1] = (uint8_t)(k >> 8);
    key[2] = (uint8_t)k;
    return 3;
  }
  return 0;
}
