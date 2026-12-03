// Minimal Arduino shim so the T-Embed UI compiles in the host simulator.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
uint32_t sim_millis();
inline uint32_t millis() { return sim_millis(); }
inline void delay(uint32_t) {}
template <class T, class L, class H> inline T constrain(T v, L lo, H hi) { return v < (T)lo ? (T)lo : v > (T)hi ? (T)hi : v; }
struct String {
  std::string s;
  String(int v) : s(std::to_string(v)) {}
  const char* c_str() const { return s.c_str(); }
};
