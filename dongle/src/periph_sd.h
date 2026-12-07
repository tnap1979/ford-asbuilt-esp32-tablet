#pragma once
#include <Arduino.h>

// MicroSD (SPI) storage for the dongle. Dedicated SPI bus - nothing else is on
// it. This is the dongle's backend for the shared record store (CAN traces,
// heard sensors, logs) so it can be a first-class peer in the device fleet.
//
// Pins (overridable at build time): SCK 18, MISO 19, MOSI 23, CS 25.
#ifndef SD_SCK_PIN
#define SD_SCK_PIN  18
#endif
#ifndef SD_MISO_PIN
#define SD_MISO_PIN 19
#endif
#ifndef SD_MOSI_PIN
#define SD_MOSI_PIN 23
#endif
#ifndef SD_CS_PIN
#define SD_CS_PIN   13   // D25/D27 are taken by the MrDIY shield; 13 is free
#endif

bool     sdp_begin();                 // init SPI + card; true if a card mounted
bool     sdp_ok();
uint64_t sdp_size_mb();               // card capacity in MB (0 if none)
bool     sdp_append(const char* path, const char* line);   // append line + '\n'
bool     sdp_append_block(const char* path, const char* buf, size_t len);  // append a raw block in ONE open (bulk)
int      sdp_read(const char* path, char* buf, int cap);    // read up to cap bytes; -1 if absent
