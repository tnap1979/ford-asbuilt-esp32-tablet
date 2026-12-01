// VIN validation and offline decoding (make, model year, best-guess model line).
#pragma once
#include <stdint.h>
#include <stddef.h>

struct VinInfo {
  bool lengthOk = false;      // 17 characters, legal alphabet (no I, O, Q)
  bool checkDigitOk = false;  // position 9 (North American VINs only)
  bool northAmerica = false;  // WMI starts with 1-5
  uint16_t year = 0;          // model year from position 10 (0 = unknown)
  const char* make = "";      // "Ford", "Lincoln", "Mercury" or ""
  const char* region = "";    // plant region from the WMI
  bool isFordFamily = false;
};

// Uppercases and strips separators/illegal characters; result is at most 17 chars.
void vin_normalize(const char* in, char out[18]);
char vin_check_digit(const char* vin17);
VinInfo vin_decode(const char* vin);
