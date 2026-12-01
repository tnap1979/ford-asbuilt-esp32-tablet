#include "uds.h"
#include "fab_platform.h"
#include "ford_seedkey.h"
#include <stdio.h>
#include <string.h>

int IsoTpUds::request(uint16_t txId, uint16_t rxId, const uint8_t* req, size_t reqLen,
                      uint8_t* resp, size_t respCap, uint32_t timeoutMs) {
  bus_.flushRx();
  int r = isotp_send(bus_, txId, rxId, req, reqLen, timeoutMs < 1000 ? 1000 : timeoutMs);
  if (r < 0) return r;
  uint16_t fcId = (txId == 0x7DF) ? (uint16_t)(rxId - 8) : txId;
  uint32_t wait = timeoutMs;
  for (int pending = 0; pending < 20; pending++) {
    r = isotp_recv(bus_, fcId, rxId, resp, respCap, wait);
    if (r >= 3 && resp[0] == 0x7F && resp[2] == 0x78) {  // response pending: keep waiting
      wait = 5000;
      continue;
    }
    return r;
  }
  return FAB_ERR_TIMEOUT;
}

const char* uds_nrc_text(uint8_t nrc) {
  switch (nrc) {
    case 0x10: return "General reject";
    case 0x11: return "Service not supported";
    case 0x12: return "Sub-function not supported";
    case 0x13: return "Incorrect message length";
    case 0x14: return "Response too long";
    case 0x21: return "Busy, repeat request";
    case 0x22: return "Conditions not correct";
    case 0x24: return "Request sequence error";
    case 0x31: return "Request out of range";
    case 0x33: return "Security access denied";
    case 0x35: return "Invalid key";
    case 0x36: return "Exceeded number of attempts";
    case 0x37: return "Required time delay not expired";
    case 0x72: return "General programming failure";
    case 0x7E: return "Sub-function not supported in active session";
    case 0x7F: return "Service not supported in active session";
    default: return "Negative response";
  }
}

void uds_describe(const UdsReply& r, char* out, size_t cap) {
  if (r.len == FAB_ERR_NRC) snprintf(out, cap, "%s (NRC 0x%02X)", uds_nrc_text(r.nrc), r.nrc);
  else snprintf(out, cap, "%s", fab_err_text(r.len));
}

// Sends req, checks the positive response SID and `echo` bytes that must be echoed
// after it, and copies the remaining payload to out.
static UdsReply transact(IUdsTransport& t, uint16_t tx, uint16_t rx, const uint8_t* req, size_t reqLen,
                         size_t echo, uint8_t* out, size_t cap, uint32_t timeoutMs) {
  UdsReply rep;
  uint8_t buf[512];
  int n = t.request(tx, rx, req, reqLen, buf, sizeof(buf), timeoutMs);
  if (n < 0) { rep.len = n; return rep; }
  if (n >= 3 && buf[0] == 0x7F && buf[1] == req[0]) { rep.len = FAB_ERR_NRC; rep.nrc = buf[2]; return rep; }
  if (n < (int)(1 + echo) || buf[0] != (uint8_t)(req[0] + 0x40) || memcmp(buf + 1, req + 1, echo) != 0) {
    rep.len = FAB_ERR_PROTOCOL;
    return rep;
  }
  size_t payload = (size_t)n - 1 - echo;
  if (payload > cap) { rep.len = FAB_ERR_OVERFLOW; return rep; }
  if (out && payload) memcpy(out, buf + 1 + echo, payload);
  rep.len = (int)payload;
  return rep;
}

UdsReply uds_read_did(IUdsTransport& t, uint16_t addr, uint16_t did, uint8_t* out, size_t cap, uint32_t timeoutMs) {
  uint8_t req[3] = {0x22, (uint8_t)(did >> 8), (uint8_t)did};
  return transact(t, addr, uds_rx_id(addr), req, 3, 2, out, cap, timeoutMs);
}

UdsReply uds_write_did(IUdsTransport& t, uint16_t addr, uint16_t did, const uint8_t* data, size_t len, uint32_t timeoutMs) {
  uint8_t req[3 + 256];
  UdsReply bad;
  bad.len = FAB_ERR_OVERFLOW;
  if (len > 256) return bad;
  req[0] = 0x2E; req[1] = (uint8_t)(did >> 8); req[2] = (uint8_t)did;
  memcpy(req + 3, data, len);
  return transact(t, addr, uds_rx_id(addr), req, 3 + len, 2, nullptr, 0, timeoutMs);
}

UdsReply uds_session(IUdsTransport& t, uint16_t addr, uint8_t session) {
  uint8_t req[2] = {0x10, session};
  uint8_t tmp[8];
  return transact(t, addr, uds_rx_id(addr), req, 2, 1, tmp, sizeof(tmp), 1000);
}

UdsReply uds_tester_present(IUdsTransport& t, uint16_t addr, uint32_t timeoutMs) {
  uint8_t req[2] = {0x3E, 0x00};
  uint8_t tmp[4];
  return transact(t, addr, uds_rx_id(addr), req, 2, 1, tmp, sizeof(tmp), timeoutMs);
}

UdsReply uds_security_access(IUdsTransport& t, uint16_t addr, uint8_t level) {
  // 1) Ask for the seed.
  uint8_t seedReq[2] = {0x27, level};
  uint8_t seed[32];
  UdsReply r = transact(t, addr, uds_rx_id(addr), seedReq, 2, 1, seed, sizeof(seed), 1000);
  if (!r.ok()) return r;
  size_t seedLen = (size_t)r.len;
  if (seedLen == 0) { r.len = FAB_ERR_PROTOCOL; return r; }
  if (ford_seed_is_zero(seed, seedLen)) return r;  // already unlocked

  // 2) Compute and send the key.
  uint8_t key[32];
  size_t keyLen = ford_seed_to_key(level, seed, seedLen, key, sizeof(key));
  if (keyLen == 0) { r.len = FAB_ERR_PROTOCOL; return r; }  // unknown seed length for this module
  uint8_t keyReq[2 + 32];
  keyReq[0] = 0x27;
  keyReq[1] = (uint8_t)(level + 1);
  memcpy(keyReq + 2, key, keyLen);
  uint8_t tmp[4];
  return transact(t, addr, uds_rx_id(addr), keyReq, 2 + keyLen, 1, tmp, sizeof(tmp), 1500);
}

bool uds_unlock_for_write(IUdsTransport& t, uint16_t addr) {
  uds_session(t, addr, 0x03);  // security access needs the extended session
  if (uds_security_access(t, addr, 0x01).ok()) return true;
  return uds_security_access(t, addr, 0x03).ok();
}

UdsReply uds_ecu_reset(IUdsTransport& t, uint16_t addr) {
  uint8_t req[2] = {0x11, 0x01};
  uint8_t tmp[4];
  return transact(t, addr, uds_rx_id(addr), req, 2, 1, tmp, sizeof(tmp), 2000);
}

static bool clean_ascii(const uint8_t* in, int n, char* out, size_t cap) {
  size_t o = 0;
  for (int i = 0; i < n && o + 1 < cap; i++) {
    uint8_t c = in[i];
    if (c == 0x00 || c == 0xFF) continue;
    if (c < 0x20 || c > 0x7E) return false;
    out[o++] = (char)c;
  }
  while (o && out[o - 1] == ' ') o--;
  out[o] = 0;
  return o > 0;
}

bool uds_read_ascii(IUdsTransport& t, uint16_t addr, uint16_t did, char* out, size_t cap) {
  uint8_t buf[64];
  UdsReply r = uds_read_did(t, addr, did, buf, sizeof(buf), 500);
  if (!r.ok()) return false;
  return clean_ascii(buf, r.len, out, cap);
}

bool uds_read_vin(IUdsTransport& t, char vin[18]) {
  uint8_t buf[64];
  // 1) UDS: PCM, DID F190
  UdsReply r = uds_read_did(t, 0x7E0, 0xF190, buf, sizeof(buf), 1000);
  if (r.ok() && r.len >= 17 && clean_ascii(buf + (r.len - 17), 17, vin, 18) && strlen(vin) == 17) return true;
  // 2) OBD-II: mode 09 PID 02, functional request, PCM answers on 0x7E8
  uint8_t req[2] = {0x09, 0x02};
  int n = t.request(0x7DF, 0x7E8, req, 2, buf, sizeof(buf), 1000);
  if (n >= 20 && buf[0] == 0x49 && buf[1] == 0x02 && clean_ascii(buf + (n - 17), 17, vin, 18) && strlen(vin) == 17) return true;
  vin[0] = 0;
  return false;
}

// --- Diagnostic Trouble Codes (DTCs) ---------------------------------------

void dtc_format(const DtcCode& c, char* out, size_t cap) {
  static const char kLetter[4] = {'P', 'C', 'B', 'U'};
  char letter = kLetter[(c.b[0] >> 6) & 0x03];
  uint8_t d1 = (c.b[0] >> 4) & 0x03;   // first digit 0..3
  uint8_t d2 = c.b[0] & 0x0F;          // second digit (hex)
  uint8_t d3 = (c.b[1] >> 4) & 0x0F;
  uint8_t d4 = c.b[1] & 0x0F;
  // b[2] is the failure-type byte (FTB). Show it when non-zero, as FORScan does.
  if (c.b[2])
    snprintf(out, cap, "%c%u%X%X%X-%02X", letter, d1, d2, d3, d4, c.b[2]);
  else
    snprintf(out, cap, "%c%u%X%X%X", letter, d1, d2, d3, d4);
}

const char* dtc_describe(const DtcCode& c) {
  char code[12];
  DtcCode bare = c;
  bare.b[2] = 0;  // match on the 4-char code, ignore the failure-type byte
  dtc_format(bare, code, sizeof(code));

  // A small table of common Ford/generic codes. This is deliberately short; a full
  // J2012 text set lives in the on-SD DTC database when present (see data/dtc).
  struct Known { const char* code; const char* text; };
  static const Known kKnown[] = {
    {"P0171", "System too lean (Bank 1)"},
    {"P0174", "System too lean (Bank 2)"},
    {"P0300", "Random/multiple cylinder misfire"},
    {"P0301", "Cylinder 1 misfire"},
    {"P0420", "Catalyst efficiency below threshold (Bank 1)"},
    {"P0430", "Catalyst efficiency below threshold (Bank 2)"},
    {"P0455", "Evaporative emission system leak (large)"},
    {"P0456", "Evaporative emission system leak (very small)"},
    {"P007E", "Charge air cooler temperature sensor A low"},
    {"P0234", "Turbocharger overboost condition"},
    {"U0100", "Lost communication with ECM/PCM"},
    {"U0140", "Lost communication with Body Control Module"},
    {"U0401", "Invalid data received from ECM/PCM"},
    {"C0051", "Steering wheel angle sensor performance"},
    {"B1342", "ECU is defective"},
  };
  for (const auto& k : kKnown)
    if (strcmp(k.code, code) == 0) return k.text;

  // Fall back to a family description from the code's structure.
  uint8_t sys = (c.b[0] >> 6) & 0x03;
  uint8_t d2 = c.b[0] & 0x0F;
  switch (sys) {
    case 0:  // Powertrain
      switch (d2) {
        case 0: case 1: return "Powertrain: fuel & air metering";
        case 2: return "Powertrain: fuel & air metering (injector circuit)";
        case 3: return "Powertrain: ignition / misfire";
        case 4: return "Powertrain: emission controls";
        case 5: return "Powertrain: speed/idle/aux inputs";
        case 6: return "Powertrain: computer / output circuit";
        case 7: case 8: case 9: return "Powertrain: transmission";
        default: return "Powertrain fault";
      }
    case 1: return "Chassis fault (ABS / steering / suspension)";
    case 2: return "Body fault (interior / comfort / lighting)";
    default: return "Network / communication fault";
  }
}

int uds_read_dtcs(IUdsTransport& t, uint16_t addr, uint8_t statusMask, DtcCode* out, size_t cap,
                  uint32_t timeoutMs) {
  uint8_t req[3] = {0x19, 0x02, statusMask};  // reportDTCByStatusMask
  uint8_t buf[512];
  // echo = 1 (the sub-function 0x02 is echoed; the status mask is not).
  UdsReply r = transact(t, addr, uds_rx_id(addr), req, 3, 1, buf, sizeof(buf), timeoutMs);
  if (r.len == FAB_ERR_NRC) {
    // Module doesn't implement 0x19, or not in this session: treat as "no codes".
    if (r.nrc == 0x11 || r.nrc == 0x12 || r.nrc == 0x7E || r.nrc == 0x7F || r.nrc == 0x31) return 0;
    return FAB_ERR_NRC;
  }
  if (!r.ok()) return r.len;
  // payload: [statusAvailabilityMask(1)] then N * [DTC(3) + status(1)]
  if (r.len < 1) return 0;
  int n = 0;
  for (size_t i = 1; i + 4 <= (size_t)r.len && (size_t)n < cap; i += 4) {
    DtcCode c;
    c.b[0] = buf[i]; c.b[1] = buf[i + 1]; c.b[2] = buf[i + 2];
    c.status = buf[i + 3];
    out[n++] = c;
  }
  return n;
}

UdsReply uds_clear_dtcs(IUdsTransport& t, uint16_t addr, uint32_t group, uint32_t timeoutMs) {
  uint8_t req[4] = {0x14, (uint8_t)(group >> 16), (uint8_t)(group >> 8), (uint8_t)group};
  return transact(t, addr, uds_rx_id(addr), req, 4, 0, nullptr, 0, timeoutMs);
}
