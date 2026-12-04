// Car controls: learn the car's own steering-wheel / audio / climate button messages, then
// replay them from the tablet, the portable or the phone (through the FAB dongle).
//
// Comfort controls only. There are deliberately no slots for cruise control, lane keeping,
// drive modes, lights, wipers, locks or anything that steers, brakes or drives: replaying
// those on a live bus could matter for safety, and they aren't what this page is for.
#pragma once
#include "bridge.h"
#include <stdint.h>
#include <string>

struct CtrlSlot {
  const char* key;     // stored name ("vol_up")
  const char* label;   // shown ("Volume +")
  const char* group;   // "Audio", "Phone", "Cluster menu", "Climate"
};
extern const CtrlSlot kCtrlSlots[];
extern const int kCtrlSlotCount;

// Fixed capacity for the per-car button store. Must be >= kCtrlSlotCount
// (a static_assert in controls.cpp enforces it). Bump if more slots are added.
#define FAB_CTRL_MAX 96

struct CtrlButton {
  bool learned = false;
  uint16_t id = 0;
  uint8_t mask[8] = {0};
  uint8_t value[8] = {0};
  uint16_t intervalMs = 100;   // the message's own repeat rate
  uint8_t bits = 0;            // number of changed bits (for display)
};

// Choose the button from a press capture (hits sorted fewest-changed-bits first by the dongle).
// Returns false with a plain reason when nothing usable changed.
bool ctrl_pick(const LearnHit* hits, int n, uint32_t captureMs, CtrlButton& out, char* why, size_t cap);
// "vol_up 3B2 0000100000000000 0000100000000000 100" lines.
std::string ctrl_serialize(const CtrlButton* btns, int n);
void ctrl_parse(const char* text, CtrlButton* btns, int n);
int ctrl_slot_index(const char* key);
