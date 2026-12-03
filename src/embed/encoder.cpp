#include "encoder.h"
#include "board_tembed.h"
#include <Arduino.h>
#include "soc/gpio_reg.h"
#include "soc/soc.h"
#include "esp_timer.h"

// Gray-code transition table: index = (prev << 2) | cur, value = -1 / 0 / +1.
// 0 for "no change" and for the impossible double transitions (both pins changed =
// a missed edge or noise), which are counted as rejected and ignored.
static const int8_t kTrans[16] = {0, +1, -1, 0, -1, 0, 0, +1, +1, 0, 0, -1, 0, -1, +1, 0};

static volatile uint8_t s_state = 0;      // last valid AB state
static volatile int8_t s_acc = 0;         // edges since the last detent
static volatile int32_t s_detents = 0;    // reported steps (consumed by enc_take)
static volatile uint32_t s_edges = 0, s_rejected = 0, s_bounced = 0;
static volatile uint32_t s_activity = 0;
static volatile uint8_t s_restState = 0;  // the detent state for 4-edge encoders
static uint8_t s_epd = 2;                  // edges per detent
static bool s_invert = false;
static int32_t s_taken = 0;

static inline uint8_t read_ab() { return (uint8_t)((digitalRead(ENC_PIN_A) << 1) | digitalRead(ENC_PIN_B)); }

static void IRAM_ATTR on_edge() {
  const uint32_t in = REG_READ(GPIO_IN_REG);   // both pins in one read (GPIO4/5 < 32), IRAM-safe
  const uint8_t cur = (uint8_t)((((in >> ENC_PIN_A) & 1u) << 1) | ((in >> ENC_PIN_B) & 1u));
  const uint8_t prev = s_state;
  if (cur == prev) return;                      // the other pin's edge already handled it
  const int8_t d = kTrans[(prev << 2) | cur];
  if (d == 0) { s_rejected++; s_state = cur; return; }  // jumped two states: resync, no step
  s_state = cur;
  s_edges++;
  s_acc += d;
  // Detent check: 2 edges/detent -> both 00 and 11 are rest positions; 4 -> only the
  // state the knob rested in at power-up.
  const bool atRest = (s_epd == 1) ? true : (s_epd == 2) ? (cur == 0 || cur == 3) : (cur == s_restState);
  if (!atRest) return;
  if (s_acc >= (int8_t)s_epd) s_detents++;
  else if (s_acc <= -(int8_t)s_epd) s_detents--;
  else if (s_acc != 0) s_bounced++;               // wiggled and came back: not a step
  s_acc = 0;
  s_activity = (uint32_t)(esp_timer_get_time() / 1000);
}

void enc_begin() {
  pinMode(ENC_PIN_A, INPUT_PULLUP);
  pinMode(ENC_PIN_B, INPUT_PULLUP);
  pinMode(ENC_PIN_KEY, INPUT_PULLUP);
  pinMode(USER_KEY, INPUT_PULLUP);
  delay(2);
  s_state = read_ab();
  s_restState = s_state;
  attachInterrupt(digitalPinToInterrupt(ENC_PIN_A), on_edge, CHANGE);
  attachInterrupt(digitalPinToInterrupt(ENC_PIN_B), on_edge, CHANGE);
  s_activity = millis();
}

void enc_config(uint8_t edgesPerDetent, bool invert) {
  s_epd = (edgesPerDetent == 4) ? 4 : (edgesPerDetent == 1) ? 1 : 2;
  s_invert = invert;
  noInterrupts();
  s_acc = 0;
  s_restState = read_ab();
  interrupts();
}
uint8_t enc_edges_per_detent() { return s_epd; }
bool enc_inverted() { return s_invert; }

int enc_take() {
  noInterrupts();
  int32_t now = s_detents;
  interrupts();
  int d = (int)(now - s_taken);
  s_taken = now;
  return s_invert ? -d : d;
}

// Buttons: a level must hold for 25 ms before it counts (kills press/release chatter).
struct Debounce { bool stable = false, last = false; uint32_t since = 0; };
static bool debounce(Debounce& b, bool raw) {
  const uint32_t now = millis();
  if (raw != b.last) { b.last = raw; b.since = now; }
  else if (raw != b.stable && now - b.since >= 25) {
    b.stable = raw;
    s_activity = now;
  }
  return b.stable;
}
static Debounce s_key, s_back;
bool enc_key_down() { return debounce(s_key, digitalRead(ENC_PIN_KEY) == LOW); }
bool back_key_down() { return debounce(s_back, digitalRead(USER_KEY) == LOW); }
uint32_t enc_last_activity() { return s_activity; }

EncStats enc_stats() {
  EncStats st;
  noInterrupts();
  st.detents = s_detents;
  st.edges = s_edges;
  st.rejected = s_rejected;
  st.bounced = s_bounced;
  st.state = s_state;
  interrupts();
  return st;
}
