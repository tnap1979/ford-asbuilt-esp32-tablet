#include "controls.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const CtrlSlot kCtrlSlots[] = {
    {"vol_up", "Volume +", "Audio"},        {"vol_dn", "Volume -", "Audio"},
    {"mute", "Mute", "Audio"},              {"seek_up", "Next / seek +", "Audio"},
    {"seek_dn", "Previous / seek -", "Audio"}, {"source", "Source / mode", "Audio"},
    {"phone_ans", "Phone answer", "Phone"}, {"phone_end", "Phone hang up", "Phone"},
    {"voice", "Voice command", "Phone"},
    {"menu_up", "Menu up", "Cluster menu"}, {"menu_dn", "Menu down", "Cluster menu"},
    {"menu_left", "Menu left", "Cluster menu"}, {"menu_right", "Menu right", "Cluster menu"},
    {"menu_ok", "Menu OK", "Cluster menu"},
    {"temp_up", "Temperature +", "Climate"}, {"temp_dn", "Temperature -", "Climate"},
    {"fan_up", "Fan +", "Climate"},         {"fan_dn", "Fan -", "Climate"},
    {"ac", "A/C on/off", "Climate"},        {"recirc", "Recirculate", "Climate"},
    {"auto", "Climate AUTO", "Climate"},    {"defrost_f", "Front defrost", "Climate"},
    {"defrost_r", "Rear defrost", "Climate"}, {"seat_l", "Heated seat left", "Climate"},
    {"seat_r", "Heated seat right", "Climate"},
};
const int kCtrlSlotCount = (int)(sizeof(kCtrlSlots) / sizeof(kCtrlSlots[0]));

int ctrl_slot_index(const char* key) {
  for (int i = 0; i < kCtrlSlotCount; i++) if (!strcmp(kCtrlSlots[i].key, key)) return i;
  return -1;
}

static int popc(uint8_t v) { int c = 0; while (v) { c += v & 1; v >>= 1; } return c; }

bool ctrl_pick(const LearnHit* hits, int n, uint32_t captureMs, CtrlButton& out, char* why, size_t cap) {
  // Buttons flip a few bits in one message; anything that flips dozens is still noise
  // (e.g. a sensor that happened to move). Take the message with the fewest changed bits.
  for (int i = 0; i < n; i++) {
    const LearnHit& h = hits[i];
    int bits = 0;
    for (int b = 0; b < 8; b++) bits += popc(h.mask[b]);
    if (bits == 0 || bits > 16 || h.count < 2) continue;
    out = CtrlButton();
    out.learned = true;
    out.id = h.id;
    out.bits = (uint8_t)bits;
    for (int b = 0; b < 8; b++) { out.mask[b] = h.mask[b]; out.value[b] = h.alt[b] & h.mask[b]; }
    uint32_t iv = h.count ? captureMs / h.count : 100;
    out.intervalMs = (uint16_t)(iv < 20 ? 20 : iv > 500 ? 500 : iv);
    if (why && cap) {
      int others = 0;
      for (int k = 0; k < n; k++) if (k != i && hits[k].count >= 2) others++;
      snprintf(why, cap, "Learned: message %03X, %d bit%s%s", h.id, bits, bits == 1 ? "" : "s",
               others ? " (other changes were ignored as noise)" : "");
    }
    return true;
  }
  if (why && cap)
    snprintf(why, cap, n ? "Too many things changed at once - try again and press only that button"
                         : "Nothing changed - press the button firmly a few times while it's listening "
                           "(ignition on; some buttons only send with the radio/climate on)");
  return false;
}

std::string ctrl_serialize(const CtrlButton* btns, int n) {
  std::string s = "# FAB car controls: slot id mask value intervalMs\n";
  for (int i = 0; i < n && i < kCtrlSlotCount; i++) {
    if (!btns[i].learned) continue;
    char l[96];
    int o = snprintf(l, sizeof(l), "%s %03X ", kCtrlSlots[i].key, btns[i].id);
    for (int b = 0; b < 8; b++) o += snprintf(l + o, sizeof(l) - o, "%02X", btns[i].mask[b]);
    o += snprintf(l + o, sizeof(l) - o, " ");
    for (int b = 0; b < 8; b++) o += snprintf(l + o, sizeof(l) - o, "%02X", btns[i].value[b]);
    snprintf(l + o, sizeof(l) - o, " %u\n", (unsigned)btns[i].intervalMs);
    s += l;
  }
  return s;
}

void ctrl_parse(const char* text, CtrlButton* btns, int n) {
  for (int i = 0; i < n; i++) btns[i] = CtrlButton();
  if (!text) return;
  const char* p = text;
  while (*p) {
    const char* e = strchr(p, '\n');
    std::string line(p, e ? (size_t)(e - p) : strlen(p));
    p = e ? e + 1 : p + strlen(p);
    if (line.empty() || line[0] == '#') continue;
    char key[24], mask[20], val[20];
    unsigned id = 0, iv = 100;
    if (sscanf(line.c_str(), "%23s %x %19s %19s %u", key, &id, mask, val, &iv) < 4) continue;
    int k = ctrl_slot_index(key);
    if (k < 0 || k >= n || strlen(mask) != 16 || strlen(val) != 16 || id >= 0x700) continue;
    CtrlButton& b = btns[k];
    b.learned = true;
    b.id = (uint16_t)id;
    b.intervalMs = (uint16_t)iv;
    b.bits = 0;
    for (int j = 0; j < 8; j++) {
      char h[3] = {mask[2 * j], mask[2 * j + 1], 0}, v[3] = {val[2 * j], val[2 * j + 1], 0};
      b.mask[j] = (uint8_t)strtoul(h, nullptr, 16);
      b.value[j] = (uint8_t)strtoul(v, nullptr, 16) & b.mask[j];
      b.bits += (uint8_t)popc(b.mask[j]);
    }
  }
}
