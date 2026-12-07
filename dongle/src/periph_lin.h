#pragma once
#include <Arduino.h>

// LIN bus master + sniffer on UART1 via an eletechsup LINTTL3 (TTL<->LIN).
//   ESP32 TX = GPIO15 -> module RX ; ESP32 RX = GPIO14 <- module TX
//   module VIN = 12V (bus side), SLP tied awake.
// Ford hangs LIN sub-buses off peripheral modules (BCM, HVAC, doors, seats,
// steering column) - this lets the dongle master-poll and sniff them on the bench.
#ifndef LIN_TX_PIN
#define LIN_TX_PIN 15
#endif
#ifndef LIN_RX_PIN
#define LIN_RX_PIN 14
#endif
// Transceiver sleep control, for later power management. GPIO12 is the only
// free output pin left, and it is a boot strapping pin (MTDI) - it MUST read LOW
// at reset or the board mis-selects flash voltage, so wire a 10k pull-down to GND
// on this line. Firmware drives the "awake" level after boot.
#ifndef LIN_SLP_PIN
#define LIN_SLP_PIN 12
#endif
// Level that keeps the transceiver awake. Default LOW matches the pull-down (no
// boot glitch); if LIN comms don't work, flip this to HIGH - the LINTTL3's SLP
// polarity isn't confirmed yet.
#ifndef LIN_SLP_AWAKE
#define LIN_SLP_AWAKE LOW
#endif

void lin_begin(uint32_t baud = 19200);
void lin_sleep(bool sleep);     // transceiver power management (true=sleep)
bool lin_ready();
uint32_t lin_baud();
void lin_set_baud(uint32_t baud);

// ---- Frame helpers (pure, host-testable) ----
uint8_t lin_pid(uint8_t id);                                        // 6-bit id -> protected id
uint8_t lin_checksum(uint8_t pid, const uint8_t* d, uint8_t n, bool enhanced);

// ---- Master ----
// Master-TX: send a full frame (break+sync+PID+data+checksum). enhanced checksum
// (LIN 2.x) unless the id is a diagnostic frame 0x3C/0x3D (classic, auto-selected).
void lin_master_tx(uint8_t id, const uint8_t* data, uint8_t len);
// Master-RX: send the header, read the slave's response. Returns data length
// (checksum-validated) or -1 on timeout/bad checksum. 'buf' gets the data bytes.
int  lin_master_rx(uint8_t id, uint8_t* buf, uint8_t expect, uint32_t timeout_ms = 50);

// ---- Sniffer ----
// Non-blocking; call every loop. Decodes passively-observed frames using inter-
// byte gap timing. Returns true when a new complete frame was decoded, filling
// *id (6-bit), data[8], *len, *csOk.
bool lin_sniff_poll(uint8_t* id, uint8_t* data, uint8_t* len, bool* csOk);
uint32_t lin_sniff_count();
