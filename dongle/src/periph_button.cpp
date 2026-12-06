#include "periph_button.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

// ---- LED -------------------------------------------------------------------
static LedPat   s_pat = LED_HEARTBEAT;
static uint32_t s_doneUntil = 0;

void led2_begin() { pinMode(LED2_PIN, OUTPUT); digitalWrite(LED2_PIN, LOW); }
void led2_set(LedPat p) { s_pat = p; if (p == LED_DONE) s_doneUntil = millis() + 1200; }
LedPat led2_get() { return s_pat; }

void led2_service() {
    uint32_t t = millis();
    LedPat p = s_pat;
    if (p == LED_DONE && t >= s_doneUntil) { p = s_pat = LED_HEARTBEAT; }
    bool on = false;
    switch (p) {
        case LED_OFF:       on = false; break;
        case LED_ON:        on = true;  break;
        case LED_HEARTBEAT: on = (t % 2000) < 60; break;            // brief pulse / 2 s = alive
        case LED_MOTION:    on = ((t % 600) < 80) || ((t % 600) >= 160 && (t % 600) < 240); break; // double-blink
        case LED_BLINK:     on = (t % 1000) < 500; break;
        case LED_FAST:      on = (t % 160) < 80; break;             // working
        case LED_DONE:      on = (t % 200) < 100; break;            // rapid flash = finished
    }
    digitalWrite(LED2_PIN, on ? HIGH : LOW);
}

// ---- Button ----------------------------------------------------------------
#define BTN_DEBOUNCE_MS 30
#define BTN_LONG_MS     1500
static bool     s_init = false;
static bool     s_prevUp = true;
static uint32_t s_downAt = 0;
static uint32_t s_lastEdge = 0;
static bool     s_longFired = false;

void btn_begin() { pinMode(BTN_PIN, INPUT_PULLUP); s_init = true; }

BtnEvent btn_poll() {
    if (!s_init) btn_begin();
    uint32_t now = millis();
    bool up = digitalRead(BTN_PIN);   // pull-up: HIGH = released, LOW = pressed
    if (up == s_prevUp) {
        // held down: fire LONG once the threshold passes (release later = no SHORT)
        if (!up && !s_longFired && (now - s_downAt) >= BTN_LONG_MS) { s_longFired = true; return BTN_LONG; }
        return BTN_NONE;
    }
    if (now - s_lastEdge < BTN_DEBOUNCE_MS) return BTN_NONE;   // debounce
    s_lastEdge = now;
    s_prevUp = up;
    if (!up) { s_downAt = now; s_longFired = false; return BTN_NONE; }   // just pressed
    // just released: SHORT only if LONG did not already fire
    if (!s_longFired && (now - s_downAt) < BTN_LONG_MS) return BTN_SHORT;
    return BTN_NONE;
}

// ---- Config parser ---------------------------------------------------------
static bool priv_op(uint8_t op, uint32_t a) {
    if (op == OP_UDS || op == OP_RESET || op == OP_LIN) return true;
    if (op == OP_SIM && a != 0) return true;   // only ENABLING sim is privileged
    return false;
}

static int parse_hex_bytes(const char* s, uint8_t* out, int cap) {
    int n = 0;
    while (*s && n < cap) {
        while (*s == ' ' || *s == '\t') s++;
        if (!*s || *s == ';' || *s == '#') break;
        char* end = nullptr;
        long v = strtol(s, &end, 16);
        if (end == s) break;
        out[n++] = (uint8_t)(v & 0xFF);
        s = end;
    }
    return n;
}

static bool parse_step(const char* line, BtnStep* st) {
    while (*line == ' ' || *line == '\t') line++;
    if (!*line || *line == '#' || *line == ';' || *line == '[') return false;
    memset(st, 0, sizeof(*st));
    char op[12] = {0};
    int i = 0;
    while (line[i] && line[i] != ' ' && line[i] != '\t' && i < 11) { op[i] = (char)tolower(line[i]); i++; }
    const char* arg = line + i;
    while (*arg == ' ' || *arg == '\t') arg++;

    if (!strcmp(op, "led")) {
        st->op = OP_LED;
        if (!strncmp(arg, "off", 3)) st->a = LED_OFF;
        else if (!strncmp(arg, "on", 2)) st->a = LED_ON;
        else if (!strncmp(arg, "fast", 4)) st->a = LED_FAST;
        else if (!strncmp(arg, "done", 4)) st->a = LED_DONE;
        else if (!strncmp(arg, "blink", 5)) st->a = LED_BLINK;
        else st->a = LED_ON;
        return true;
    }
    if (!strcmp(op, "wait")) { st->op = OP_WAIT; st->a = (uint32_t)strtol(arg, nullptr, 10); return true; }
    if (!strcmp(op, "mark")) { st->op = OP_MARK; strncpy(st->text, arg, sizeof(st->text) - 1); return true; }
    if (!strcmp(op, "uds")) {
        st->op = OP_UDS;
        char* end = nullptr;
        st->a = (uint32_t)strtol(arg, &end, 16);     // tx id (hex)
        st->dlen = (uint8_t)parse_hex_bytes(end, st->data, sizeof(st->data));
        return st->dlen > 0;
    }
    if (!strcmp(op, "reset")) { st->op = OP_RESET; st->a = (uint32_t)strtol(arg, nullptr, 16); return true; }
    if (!strcmp(op, "lin")) {
        st->op = OP_LIN;
        char* end = nullptr;
        st->a = (uint32_t)strtol(arg, &end, 16);     // LIN frame id (hex)
        st->dlen = (uint8_t)parse_hex_bytes(end, st->data, sizeof(st->data));
        return true;   // a header-only poll (no data) is valid too
    }
    if (!strcmp(op, "sim")) { st->op = OP_SIM; st->a = (!strncmp(arg, "on", 2)) ? 1 : 0; return true; }
    if (!strcmp(op, "capture") || !strcmp(op, "cap")) { st->op = OP_CAP; st->a = (!strncmp(arg, "on", 2)) ? 1 : 0; return true; }
    return false;
}

int btncfg_parse(const char* cfg, BtnStep* shortSteps, int* nShort,
                 BtnStep* longSteps, int* nLong) {
    *nShort = 0; *nLong = 0;
    if (!cfg) return 0;
    int section = 0;   // 0 none, 1 short, 2 long
    const char* p = cfg;
    char line[96];
    while (*p) {
        int k = 0;
        while (*p && *p != '\n' && *p != '\r' && k < (int)sizeof(line) - 1) line[k++] = *p++;
        line[k] = 0;
        while (*p == '\n' || *p == '\r') p++;
        const char* t = line;
        while (*t == ' ' || *t == '\t') t++;
        if (!strncmp(t, "[short]", 7)) { section = 1; continue; }
        if (!strncmp(t, "[long]", 6))  { section = 2; continue; }
        if (section == 0) continue;
        BtnStep st;
        if (!parse_step(t, &st)) continue;
        if (section == 1) {
            if (priv_op(st.op, st.a)) continue;   // short press may not modify the vehicle
            if (*nShort < BTN_MAX_STEPS) shortSteps[(*nShort)++] = st;
        } else {
            if (*nLong < BTN_MAX_STEPS) longSteps[(*nLong)++] = st;
        }
    }
    return *nShort + *nLong;
}

const char* btncfg_default() {
    return
        "# Dongle button actions. Edit and save back to /fab/button.cfg.\n"
        "# [short] = quick tap (safe ops only). [long] = hold 1.5s (may write the vehicle).\n"
        "# ops: led on|off|fast|done|blink | wait <ms> | mark <text> |\n"
        "#      uds <txidHex> <byteHex..> | reset <txidHex> | sim on|off | capture on|off\n"
        "[short]\n"
        "mark button tap\n"
        "led fast\n"
        "wait 150\n"
        "led heartbeat\n"
        "[long]\n"
        "# Example: disable Ford telematics/tracking on the TCU (0x754) then reboot it.\n"
        "# Fill in the real as-built write(s) for your vehicle before enabling.\n"
        "led fast\n"
        "mark long-press action start\n"
        "uds 754 10 03\n"
        "# uds 754 2E DE 0x.. 0x..   <- your as-built DID write goes here\n"
        "reset 754\n"
        "mark long-press action done\n"
        "led done\n";
}
