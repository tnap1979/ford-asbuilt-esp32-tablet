#pragma once

#include <stdint.h>
#include <string.h>

// ============================================================================
// Ford / Vector DBC Motorola Big-Endian (@0+) Bitfield Engine
// ============================================================================
static inline uint64_t ford_load_be64(const uint8_t *buf) {
    uint64_t raw = 0;
    memcpy(&raw, buf, sizeof(raw));
    return __builtin_bswap64(raw);
}

static inline void ford_store_be64(uint8_t *buf, uint64_t word) {
    uint64_t raw = __builtin_bswap64(word);
    memcpy(buf, &raw, sizeof(raw));
}

static inline uint64_t get_be_bits(const uint8_t *buf, uint8_t start_bit, uint8_t bit_len) {
    if (bit_len == 0 || bit_len > 64) {
        return 0;
    }
    const uint8_t msb_pos = static_cast<uint8_t>(start_bit ^ 0x38U);
    if (bit_len > static_cast<uint8_t>(msb_pos + 1U)) {
        return 0;
    }
    const uint8_t lsb_pos = static_cast<uint8_t>(msb_pos + 1U - bit_len);
    const uint64_t word   = ford_load_be64(buf);
    const uint64_t mask   = (bit_len == 64U) ? ~0ULL : ((1ULL << bit_len) - 1ULL);
    return (word >> lsb_pos) & mask;
}

static inline void set_be_bits(uint8_t *buf, uint8_t start_bit, uint8_t bit_len, uint64_t val) {
    if (bit_len == 0 || bit_len > 64) {
        return;
    }
    const uint8_t msb_pos = static_cast<uint8_t>(start_bit ^ 0x38U);
    if (bit_len > static_cast<uint8_t>(msb_pos + 1U)) {
        return;
    }
    const uint8_t  lsb_pos = static_cast<uint8_t>(msb_pos + 1U - bit_len);
    const uint64_t mask    = (bit_len == 64U) ? ~0ULL : ((1ULL << bit_len) - 1ULL);
    uint64_t       word    = ford_load_be64(buf);
    word = (word & ~(mask << lsb_pos)) | ((val & mask) << lsb_pos);
    ford_store_be64(buf, word);
}

// ============================================================================
// Ford Signal-Group 8-bit Complement Checksums (_No_Cs)
// ============================================================================
static inline uint8_t ford_checksum_complement8(const uint8_t *buf, uint8_t dlc, uint8_t cs_byte_idx) {
    uint32_t sum = 0;
    for (uint8_t i = 0; i < dlc && i < 8U; ++i) {
        if (i != cs_byte_idx) {
            sum += buf[i];
        }
    }
    return static_cast<uint8_t>((~sum) & 0xFFU);
}

// 0x204 ApedPosPcActl_No_Cs: protects Bytes 0..1
static inline uint8_t ford_cs_0x204_aped(const uint8_t *buf) {
    const uint32_t sum = static_cast<uint32_t>(buf[0]) + static_cast<uint32_t>(buf[1]);
    return static_cast<uint8_t>((~sum) & 0xFFU);
}

// 0x415 VehVActlBrk_No_Cs: protects Bytes 0..1 and Byte 2 & 0xFC
static inline uint8_t ford_cs_0x415_veh_v_brk(const uint8_t *buf) {
    const uint32_t sum = static_cast<uint32_t>(buf[0]) +
                         static_cast<uint32_t>(buf[1]) +
                         static_cast<uint32_t>(buf[2] & 0xFCU);
    return static_cast<uint8_t>((~sum) & 0xFFU);
}

// 0x202 VehVActlEng_No_Cs: protects Bytes 6..7, Byte 4 bits 6..5, Byte 2 bits 6..3
static inline uint8_t ford_cs_0x202_veh_v_eng(const uint8_t *buf) {
    const uint32_t sum = static_cast<uint32_t>(buf[2] & 0x78U) +
                         static_cast<uint32_t>(buf[4] & 0x60U) +
                         static_cast<uint32_t>(buf[6]) +
                         static_cast<uint32_t>(buf[7]);
    return static_cast<uint8_t>((~sum) & 0xFFU);
}
