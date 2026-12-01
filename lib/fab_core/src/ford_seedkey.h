// Ford UDS SecurityAccess (service 0x27) seed-to-key computation.
//
// This is the standard unlock handshake that FORScan, Ford IDS/FJDS and every
// as-built tool perform before a module will accept configuration writes (0x2E)
// or a protected routine. Without it a write answers NRC 0x33 (securityAccessDenied).
// Use only on modules you own or are authorised to service.
//
// Two families are supported:
//   - C2 / FNV IPC (and relatives): 16-byte seed, key = HMAC-SHA1(secret, "zaCK"||seed)[4..19]
//     for request levels 0x01 and 0x03; a separate arithmetic mixer for level 0x61.
//   - Legacy CGEA modules: 3-byte seed, 24-bit LFSR key.
// The module decides which it wants by the seed length it returns.
#pragma once
#include <stddef.h>
#include <stdint.h>

// Computes the key for a seed of `seedLen` bytes at request `level` (the 0x27
// sub-function used to ask for the seed; the key is sent with level+1).
// Writes the key to `key` and returns its length, or 0 if the seed length/level
// is not recognised. keyCap must be >= seedLen.
size_t ford_seed_to_key(uint8_t level, const uint8_t* seed, size_t seedLen, uint8_t* key, size_t keyCap);

// True when a returned seed is all-zero, i.e. the module is already unlocked.
bool ford_seed_is_zero(const uint8_t* seed, size_t seedLen);
