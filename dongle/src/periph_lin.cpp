#include "periph_lin.h"

static HardwareSerial s_lin(1);     // UART1
static bool     s_ready = false;
static uint32_t s_baud  = 19200;

// ---- pure helpers ----
uint8_t lin_pid(uint8_t id) {
    id &= 0x3F;
    uint8_t p0 = ((id >> 0) ^ (id >> 1) ^ (id >> 2) ^ (id >> 4)) & 1;
    uint8_t p1 = (~((id >> 1) ^ (id >> 3) ^ (id >> 4) ^ (id >> 5))) & 1;
    return (uint8_t)(id | (p0 << 6) | (p1 << 7));
}

uint8_t lin_checksum(uint8_t pid, const uint8_t* d, uint8_t n, bool enhanced) {
    uint16_t sum = enhanced ? pid : 0;
    for (uint8_t i = 0; i < n; i++) {
        sum += d[i];
        if (sum > 0xFF) sum -= 0xFF;   // end-around carry
    }
    return (uint8_t)(~sum);
}

static inline bool is_diag_id(uint8_t id) { return (id & 0x3F) == 0x3C || (id & 0x3F) == 0x3D; }

// ---- lifecycle ----
void lin_begin(uint32_t baud) {
    s_baud = baud;
    // SLP is hard-wired to the always-awake level in hardware (no GPIO used),
    // so firmware leaves GPIO12 (a boot strapping pin) untouched.
    s_lin.begin(baud, SERIAL_8N1, LIN_RX_PIN, LIN_TX_PIN);
    // Hold RX idle-high with the internal pull-up so an unconnected LIN line
    // doesn't float and feed the UART phantom noise (UART idle state is HIGH).
    pinMode(LIN_RX_PIN, INPUT_PULLUP);
    s_ready = true;
}

void lin_sleep(bool) { /* SLP hard-wired awake; no software control */ }
bool lin_ready() { return s_ready; }
uint32_t lin_baud() { return s_baud; }
void lin_set_baud(uint32_t baud) { if (s_ready) { s_baud = baud; s_lin.updateBaudRate(baud); } }

// Generate a LIN break: a byte of 0x00 at half baud = ~18 dominant bit-times
// (>= the 13-bit minimum), then restore baud and emit the 0x55 sync.
static void lin_header(uint8_t pid) {
    s_lin.flush();
    s_lin.updateBaudRate(s_baud / 2);
    s_lin.write((uint8_t)0x00);
    s_lin.flush();
    s_lin.updateBaudRate(s_baud);
    s_lin.write((uint8_t)0x55);   // sync
    s_lin.write(pid);
}

void lin_master_tx(uint8_t id, const uint8_t* data, uint8_t len) {
    if (!s_ready) return;
    if (len > 8) len = 8;
    uint8_t pid = lin_pid(id);
    lin_header(pid);
    for (uint8_t i = 0; i < len; i++) s_lin.write(data[i]);
    s_lin.write(lin_checksum(pid, data, len, !is_diag_id(id)));
    s_lin.flush();
}

int lin_master_rx(uint8_t id, uint8_t* buf, uint8_t expect, uint32_t timeout_ms) {
    if (!s_ready || expect > 8) return -1;
    while (s_lin.available()) s_lin.read();   // clear stale bytes
    uint8_t pid = lin_pid(id);
    lin_header(pid);
    // Our own TX echoes back on the single-wire bus: skip the sync (0x55) + PID,
    // then read the slave's data + checksum.
    uint32_t t0 = millis();
    int seenPid = 0, got = 0;
    uint8_t cs = 0;
    while (millis() - t0 < timeout_ms) {
        if (!s_lin.available()) { delay(1); continue; }
        uint8_t b = (uint8_t)s_lin.read();
        if (!seenPid) { if (b == pid) seenPid = 1; continue; }   // wait past the echoed header
        if (got < expect) buf[got++] = b;
        else { cs = b; break; }                                  // checksum byte
    }
    if (got < expect) return -1;
    uint8_t want = lin_checksum(pid, buf, expect, !is_diag_id(id));
    return (cs == want) ? (int)expect : -1;
}

// ---- timing-based sniffer ----
static uint8_t  s_buf[16];
static uint8_t  s_n = 0;
static uint32_t s_lastByte = 0;
static uint32_t s_count = 0;

bool lin_sniff_poll(uint8_t* id, uint8_t* data, uint8_t* len, bool* csOk) {
    if (!s_ready) return false;
    uint32_t now = millis();
    // A gap longer than a few character times marks a frame boundary.
    if (s_n > 0 && (now - s_lastByte) > 6) {
        // decode what we gathered: [0x55][pid][data..][cs]
        bool ok = false;
        uint8_t off = 0;
        if (s_n >= 3 && s_buf[0] == 0x55) off = 1;      // tolerate missing/!captured sync
        if (s_n - off >= 2) {
            uint8_t pid = s_buf[off];
            uint8_t raw = pid & 0x3F;
            uint8_t nd  = (uint8_t)(s_n - off - 2);     // bytes between pid and checksum
            if (nd <= 8 && lin_pid(raw) == pid) {
                uint8_t cs = s_buf[off + 1 + nd];
                bool ce = (lin_checksum(pid, &s_buf[off + 1], nd, true) == cs);
                bool cc = (lin_checksum(pid, &s_buf[off + 1], nd, false) == cs);
                if (id) *id = raw;
                if (len) *len = nd;
                if (data) memcpy(data, &s_buf[off + 1], nd);
                if (csOk) *csOk = ce || cc;
                ok = true;
                s_count++;
            }
        }
        s_n = 0;
        if (ok) { /* fall through to also read any new byte below */ }
        else return false;
        // Note: we consumed the frame; new bytes handled next call.
        return true;
    }
    while (s_lin.available()) {
        uint8_t b = (uint8_t)s_lin.read();
        s_lastByte = now;
        if (s_n < sizeof(s_buf)) s_buf[s_n++] = b;
        else s_n = 0;   // overrun -> resync on next gap
    }
    return false;
}

uint32_t lin_sniff_count() { return s_count; }
