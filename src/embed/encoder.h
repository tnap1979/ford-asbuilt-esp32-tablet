// Rotary encoder + buttons for the T-Embed.
//
// Why a custom decoder: polling the A/B pins (or counting every edge) lets contact bounce
// through as extra or reversed steps - the "glitchy and too fast" knob. Here both pins
// interrupt on every edge, each edge is checked against the Gray-code transition table
// (a bounce produces an invalid or immediately reversed transition and cancels itself),
// and a step is only reported when the knob comes to rest in a detent with a full,
// consistent movement since the last one. Result: exactly one step per click, any speed.
#pragma once
#include <stdint.h>

void enc_begin();
int enc_take();                 // detent steps since the last call (+ = clockwise)
bool enc_key_down();            // knob pressed (debounced)
bool back_key_down();           // side key pressed (debounced)
uint32_t enc_last_activity();   // millis() of the last turn or press

// Tuning (Settings > Knob): 1, 2 or 4 Gray-code edges per detent (the T-Embed's 24-detent /
// 12-pulse encoder is 2), and direction.
void enc_config(uint8_t edgesPerDetent, bool invert);
uint8_t enc_edges_per_detent();
bool enc_inverted();
// Raw diagnostics for the Knob Test screen.
struct EncStats { int32_t detents; uint32_t edges, rejected, bounced; uint8_t state; };
EncStats enc_stats();
