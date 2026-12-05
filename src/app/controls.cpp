#include "controls.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const CtrlSlot kCtrlSlots[] = {
    // Steering-wheel audio / phone / voice (SCCM 724 -> ACM/APIM)
    {"vol_up", "Volume +", "Audio"},        {"vol_dn", "Volume -", "Audio"},
    {"mute", "Mute", "Audio"},              {"seek_up", "Next / seek +", "Audio"},
    {"seek_dn", "Previous / seek -", "Audio"}, {"source", "Source / mode", "Audio"},
    {"phone_ans", "Phone answer", "Phone"}, {"phone_end", "Phone hang up", "Phone"},
    {"voice", "Voice command", "Phone"},
    // Front-panel / FCIM (7A7) + APIM (7D0) hard keys
    {"sync_home", "Home", "SYNC / FCIM"},   {"sync_back", "Back", "SYNC / FCIM"},
    {"sync_audio", "Audio screen", "SYNC / FCIM"}, {"sync_phone", "Phone screen", "SYNC / FCIM"},
    {"sync_nav", "Nav screen", "SYNC / FCIM"}, {"sync_apps", "Apps / settings", "SYNC / FCIM"},
    {"sync_eject", "Eject", "SYNC / FCIM"},  {"sync_tune_up", "Tune / preset +", "SYNC / FCIM"},
    {"sync_tune_dn", "Tune / preset -", "SYNC / FCIM"},
    // Steering-wheel left menu / cluster (SCCM 724 -> IPC 720)
    {"menu_up", "Menu up", "Cluster menu"}, {"menu_dn", "Menu down", "Cluster menu"},
    {"menu_left", "Menu left", "Cluster menu"}, {"menu_right", "Menu right", "Cluster menu"},
    {"menu_ok", "Menu OK", "Cluster menu"}, {"menu_back", "Menu back", "Cluster menu"},
    {"trip_reset", "Trip reset", "Cluster menu"},
    // Climate (HVAC 733 / FCIM 7A7)
    {"temp_up", "Temperature +", "Climate"}, {"temp_dn", "Temperature -", "Climate"},
    {"temp_up_r", "Temperature + (pass)", "Climate"}, {"temp_dn_r", "Temperature - (pass)", "Climate"},
    {"fan_up", "Fan +", "Climate"},         {"fan_dn", "Fan -", "Climate"},
    {"ac", "A/C on/off", "Climate"},        {"recirc", "Recirculate", "Climate"},
    {"auto", "Climate AUTO", "Climate"},    {"climate_off", "Climate off", "Climate"},
    {"dual", "Dual zone", "Climate"},       {"mode_cycle", "Air direction", "Climate"},
    {"defrost_f", "Front defrost", "Climate"}, {"defrost_r", "Rear defrost / heated glass", "Climate"},
    {"heat_seat_l", "Heated seat left", "Climate"}, {"heat_seat_r", "Heated seat right", "Climate"},
    {"cool_seat_l", "Cooled seat left", "Climate"}, {"cool_seat_r", "Cooled seat right", "Climate"},
    {"heat_wheel", "Heated steering wheel", "Climate"},
    // Seats incl. memory (DSM 744)
    {"seat_fwd", "Seat forward", "Seats"},  {"seat_back", "Seat back", "Seats"},
    {"seat_up", "Seat up", "Seats"},        {"seat_down", "Seat down", "Seats"},
    {"seat_recline_f", "Recline forward", "Seats"}, {"seat_recline_b", "Recline back", "Seats"},
    {"lumbar_in", "Lumbar in", "Seats"},    {"lumbar_out", "Lumbar out", "Seats"},
    {"mem_set", "Memory SET", "Seats"},     {"mem_1", "Memory 1", "Seats"},
    {"mem_2", "Memory 2", "Seats"},         {"mem_3", "Memory 3", "Seats"},
    // Windows (DDM 740 / PDM 741) - factory anti-pinch stays in the door module
    {"win_dl_dn", "Driver window down", "Windows"}, {"win_dl_up", "Driver window up", "Windows"},
    {"win_pf_dn", "Passenger down", "Windows"}, {"win_pf_up", "Passenger up", "Windows"},
    {"win_rl_dn", "Rear-left down", "Windows"}, {"win_rl_up", "Rear-left up", "Windows"},
    {"win_rr_dn", "Rear-right down", "Windows"}, {"win_rr_up", "Rear-right up", "Windows"},
    {"win_all_dn", "All windows down", "Windows"}, {"win_all_up", "All windows up", "Windows"},
    // Locks / mirrors (BCM 726 / door modules)
    {"lock", "Lock", "Locks & mirrors"},    {"unlock", "Unlock", "Locks & mirrors"},
    {"trunk", "Trunk / decklid", "Locks & mirrors"}, {"mirror_fold", "Fold mirrors", "Locks & mirrors"},
    {"mirror_heat", "Mirror / glass heat", "Locks & mirrors"},
    // Body outputs - mostly for bench-testing the BCM
    {"dome", "Interior / dome light", "Body (bench)"}, {"hazard", "Hazards", "Body (bench)"},
    {"horn_chirp", "Horn chirp", "Body (bench)"}, {"headlamp", "Headlamps on/off", "Body (bench)"},
    {"wiper", "Wipers", "Body (bench)"},
};
const int kCtrlSlotCount = (int)(sizeof(kCtrlSlots) / sizeof(kCtrlSlots[0]));
static_assert(sizeof(kCtrlSlots) / sizeof(kCtrlSlots[0]) <= FAB_CTRL_MAX,
              "kCtrlSlots exceeds FAB_CTRL_MAX - bump FAB_CTRL_MAX in controls.h");

int ctrl_slot_index(const char* key) {
  for (int i = 0; i < kCtrlSlotCount; i++) if (!strcmp(kCtrlSlots[i].key, key)) return i;
  return -1;
}

static int popc(uint8_t v) { int c = 0; while (v) { c += v & 1; v >>= 1; } return c; }

bool ctrl_pick(const LearnHit* hits, int n, uint32_t captureMs, CtrlButton& out, char* why, size_t cap) {
  // Buttons flip a few bits in one message; anything that flips dozens is still noise
  // (e.g. a sensor that happened to move). Take the message with the fewest changed bits.
  // The dongle has already dropped counter / live-data bits: it keeps only bits that
  // toggled a button-like number of times during the press phase, and sends hits
  // fewest-bits first with the press-edge count. So take the first clean one.
  for (int i = 0; i < n; i++) {
    const LearnHit& h = hits[i];
    int bits = 0;
    for (int b = 0; b < 8; b++) bits += popc(h.mask[b]);
    if (bits == 0 || bits > 16) continue;
    out = CtrlButton();
    out.learned = true;
    out.id = h.id;
    out.bits = (uint8_t)bits;
    for (int b = 0; b < 8; b++) { out.mask[b] = h.mask[b]; out.value[b] = h.alt[b] & h.mask[b]; }
    uint32_t iv = h.count ? captureMs / h.count : 100;   // natural broadcast period, for the TX repeat rate
    out.intervalMs = (uint16_t)(iv < 20 ? 20 : iv > 500 ? 500 : iv);
    if (why && cap) {
      int others = 0;
      for (int k = 0; k < n; k++) if (k != i) others++;
      snprintf(why, cap, "Learned: message %03X, %d bit%s, %d press%s seen%s", h.id, bits, bits == 1 ? "" : "s",
               h.edges, h.edges == 1 ? "" : "es", others ? " (noise filtered out)" : "");
    }
    return true;
  }
  if (why && cap)
    snprintf(why, cap, n ? "Only noise got through the filter - press that ONE button firmly ~3 times while it listens"
                         : "Nothing changed - press the button firmly ~3 times while it's listening "
                           "(the module/bus must be powered; some buttons only send with the radio/climate on)");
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
