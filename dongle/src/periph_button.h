#pragma once
#include <Arduino.h>

// Programmable button + LED on the MrDIY shield's spare GPIOs.
//   GPIO25 = shield push button (pull-up)   -> short / long press events
//   GPIO27 = shield LED                      -> status + script-driven patterns
//
// The button runs an action script read from /fab/button.cfg on the SD card, so
// what it does is editable at will without reflashing. The script vocabulary maps
// to real dongle capabilities (UDS requests, ECU reset, capture, sim, SD marks),
// so you can, e.g., bind a long-press to a sequence that writes as-built DIDs and
// reboots the module, blinking the LED when done.
#ifndef BTN_PIN
#define BTN_PIN  25
#endif
#ifndef LED2_PIN
#define LED2_PIN 27
#endif

// ---- LED -----------------------------------------------------------------
enum LedPat : uint8_t { LED_OFF, LED_ON, LED_HEARTBEAT, LED_BLINK, LED_FAST, LED_MOTION, LED_DONE };
void led2_begin();
void led2_set(LedPat p);     // set the active pattern
LedPat led2_get();
void led2_service();         // call every loop (non-blocking)

// ---- Button --------------------------------------------------------------
enum BtnEvent : uint8_t { BTN_NONE, BTN_SHORT, BTN_LONG };
void   btn_begin();
BtnEvent btn_poll();         // call every loop; returns an event once per press

// ---- Action script -------------------------------------------------------
enum BtnOp : uint8_t { OP_NOP, OP_LED, OP_WAIT, OP_MARK, OP_UDS, OP_RESET, OP_SIM, OP_CAP, OP_LIN };
struct BtnStep {
    uint8_t  op;
    uint32_t a;          // numeric arg: wait ms, UDS/reset tx id, led pattern, sim/cap on/off
    uint8_t  data[16];   // UDS request bytes
    uint8_t  dlen;
    char     text[24];   // mark text
};
#define BTN_MAX_STEPS 24

// Parse a config into step lists for the two triggers. Returns total step count.
// Privileged ops (uds/reset/sim-on) placed under [short] are dropped - only
// [long] may modify the vehicle. Pure/testable: no hardware calls.
int btncfg_parse(const char* cfg, BtnStep* shortSteps, int* nShort,
                 BtnStep* longSteps, int* nLong);

// The built-in default config written to the card when none exists.
const char* btncfg_default();
