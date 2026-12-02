#include <cstdlib>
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
static void (*s_trace)(const char*) = nullptr;
void uds_set_trace(void (*sink)(const char*)) { s_trace = sink; }

static void trace_txn(uint16_t tx, const uint8_t* req, size_t reqLen,
                      int n, const uint8_t* buf) {
  if (!s_trace) return;
  char line[160];
  int w = snprintf(line, sizeof(line), "%03X req", tx);
  for (size_t i = 0; i < reqLen && i < 8 && w < (int)sizeof(line) - 4; i++)
    w += snprintf(line + w, sizeof(line) - w, " %02X", req[i]);
  if (n < 0) {
    snprintf(line + w, sizeof(line) - w, " -> err %d", n);
  } else {
    w += snprintf(line + w, sizeof(line) - w, " -> %dB:", n);
    for (int i = 0; i < n && i < 16 && w < (int)sizeof(line) - 4; i++)
      w += snprintf(line + w, sizeof(line) - w, " %02X", buf[i]);
    if (n > 16) snprintf(line + w, sizeof(line) - w, " ...");
  }
  s_trace(line);
}

static UdsReply transact(IUdsTransport& t, uint16_t tx, uint16_t rx, const uint8_t* req, size_t reqLen,
                         size_t echo, uint8_t* out, size_t cap, uint32_t timeoutMs) {
  UdsReply rep;
  uint8_t buf[512];
  int n = t.request(tx, rx, req, reqLen, buf, sizeof(buf), timeoutMs);
  trace_txn(tx, req, reqLen, n, buf);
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

// A VIN is 17 characters from [0-9A-Z] excluding I, O and Q. Modules pad the F190
// record differently - the 2017 Fusion PCM/BCM return 24 bytes (VIN followed by 7
// padding bytes), others prefix a count byte - so rather than assume where the VIN
// sits, take the first run of 17 valid VIN characters anywhere in the payload.
static bool find_vin(const uint8_t* b, int n, char vin[18]) {
  for (int off = 0; off + 17 <= n; off++) {
    int k = 0;
    for (; k < 17; k++) {
      uint8_t c = b[off + k];
      bool ok = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z' && c != 'I' && c != 'O' && c != 'Q');
      if (!ok) break;
    }
    if (k == 17) { memcpy(vin, b + off, 17); vin[17] = 0; return true; }
  }
  return false;
}

bool uds_read_vin(IUdsTransport& t, char vin[18]) {
  uint8_t buf[64];
  // 1) UDS DID F190 on the modules that carry the VIN and are reachable on the OBD
  //    bus: PCM, then BCM. Some modules only return F190 in an extended session, so
  //    if the default-session read is refused/ignored, open session 0x03 and retry.
  const uint16_t didAddrs[] = {0x7E0, 0x726};
  for (uint16_t addr : didAddrs) {
    UdsReply r = uds_read_did(t, addr, 0xF190, buf, sizeof(buf), 1000);
    if (!r.ok()) {
      uds_session(t, addr, 0x03);
      r = uds_read_did(t, addr, 0xF190, buf, sizeof(buf), 1000);
    }
    if (r.ok() && find_vin(buf, r.len, vin)) return true;
  }
  // 2) OBD-II: mode 09 PID 02, functional request, PCM answers on 0x7E8
  uint8_t req[2] = {0x09, 0x02};
  int n = t.request(0x7DF, 0x7E8, req, 2, buf, sizeof(buf), 1000);
  if (n >= 19 && buf[0] == 0x49 && buf[1] == 0x02 && find_vin(buf + 2, n - 2, vin)) return true;
  vin[0] = 0;
  return false;
}

// --- Diagnostic Trouble Codes (DTCs) ---------------------------------------

// ISO 14229 DTC status bits that mean a genuine fault (not a "test not completed"
// / housekeeping state): testFailed(0x01) | failedThisCycle(0x02) | pending(0x04)
// | confirmed(0x08) | failedSinceClear(0x20).
#define FAB_DTC_FAULT_MASK 0x2F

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

DtcDetail dtc_detail(const DtcCode& c) {
  char code[12];
  DtcCode bare = c;
  bare.b[2] = 0;
  dtc_format(bare, code, sizeof(code));

  struct Entry { const char* code; DtcDetail d; };
  static const Entry kDetails[] = {
    {"P0171", {"The engine is running too lean on Bank 1 - too much air or too little fuel in the mixture, so the PCM has added all the fuel trim it can and still can't reach the target.",
      "- Unmetered air (vacuum leak, torn intake boot, leaking intake manifold gasket)\n- Dirty or failing MAF sensor reading low airflow\n- Weak fuel delivery (failing pump, clogged filter, dirty injectors)\n- Leaking PCV or EVAP purge valve stuck open\n- Exhaust leak upstream of the O2 sensor",
      "- Smoke-test the intake for vacuum/boost leaks\n- Clean the MAF sensor; compare airflow to a known-good value\n- Check fuel pressure and injector balance under load\n- Inspect the PCV and EVAP purge valve\n- Clear the code and watch long-term fuel trim return toward 0%"}},
    {"P0174", {"Same as P0171 but on Bank 2 - the mixture is too lean on the second cylinder bank. A lean condition on both banks points to something shared (MAF, fuel supply, big vacuum leak) rather than one bank.",
      "- Vacuum leak affecting both banks\n- Dirty/failing MAF sensor\n- Low fuel pressure (pump/filter)\n- PCV or EVAP purge fault",
      "- Smoke-test for intake leaks\n- Clean/verify the MAF\n- Check fuel pressure under load\n- If only Bank 2, look for a bank-specific intake or injector issue"}},
    {"P0300", {"Random or multiple-cylinder misfire detected - the PCM sees crankshaft speed variations across more than one cylinder.",
      "- Worn spark plugs or failing coil(s)\n- Vacuum leak or low fuel pressure (lean misfire)\n- Low compression / timing issue\n- Contaminated fuel or failing injectors",
      "- Read misfire counters per cylinder (live data) to see if it's truly random\n- Replace plugs if due; swap a coil to a different cylinder and see if the misfire follows\n- Check fuel pressure and for vacuum leaks\n- Compression / cam-timing check if it persists"}},
    {"P0301", {"Cylinder 1 is misfiring specifically. Because it names one cylinder, the fault is usually that cylinder's ignition, injector, or mechanical condition.",
      "- Failing coil or spark plug on cylinder 1\n- Clogged or dead injector on cylinder 1\n- Low compression on that cylinder (valve/ring)\n- Wiring fault to that coil/injector",
      "- Swap the cylinder-1 coil and plug with a neighbour; see if the misfire moves\n- Test the injector (resistance / swap)\n- Compression and leak-down test on cylinder 1\n- Check the coil/injector connector and wiring"}},
    {"P0420", {"Catalyst efficiency below threshold, Bank 1 - the downstream O2 sensor is mirroring the upstream one, so the catalytic converter isn't storing/converting oxygen as it should. It's often the cat, but confirm before replacing.",
      "- Aged or failed catalytic converter\n- Failing downstream (or upstream) O2 sensor\n- Exhaust leak before/around the sensors\n- An untreated misfire or lean/rich condition that damaged the cat",
      "- Fix any other codes first (misfire/lean codes can trip P0420)\n- Compare upstream vs downstream O2 waveforms in live data - the downstream should be lazy/steady\n- Check for exhaust leaks\n- Only then replace the catalyst; use an OE-grade unit to avoid a repeat"}},
    {"P0430", {"Catalyst efficiency below threshold, Bank 2 - same as P0420 on the other bank.",
      "- Aged/failed catalytic converter (Bank 2)\n- Failing O2 sensor\n- Exhaust leak near the sensors\n- Prior misfire/lean condition",
      "- Resolve other codes first\n- Compare O2 sensor waveforms\n- Check for exhaust leaks\n- Replace the Bank 2 catalyst only after confirming"}},
    {"P0455", {"Large leak detected in the evaporative emissions (EVAP) system - fuel vapour is escaping instead of being captured.",
      "- Loose, damaged or missing fuel cap\n- Cracked or disconnected EVAP hose\n- Failed purge or vent valve stuck open\n- Damaged charcoal canister",
      "- Check and reseat the fuel cap first; clear and retest\n- Inspect EVAP hoses and the canister for cracks/disconnects\n- Smoke-test the EVAP system to find the leak\n- Test the purge and vent valves"}},
    {"P0456", {"Very small leak detected in the EVAP system - a tiny vapour leak, usually a seal or a hairline crack.",
      "- Fuel cap seal not sealing\n- Small crack in an EVAP hose or the canister\n- Slightly leaking vent/purge valve",
      "- Replace/reseat the fuel cap\n- Smoke-test the EVAP system at low pressure\n- Inspect valve seals"}},
    {"P0234", {"Turbocharger/supercharger overboost - manifold pressure exceeded the commanded limit. On the 2.7 EcoBoost this is often a boost-control or wastegate issue.",
      "- Stuck or sticking wastegate / actuator\n- Boost control solenoid fault\n- Blocked or kinked boost-control vacuum/pressure line\n- Aftermarket tune commanding too much boost",
      "- Check wastegate actuator movement and the control solenoid\n- Inspect boost-control lines for blockage\n- Log actual vs commanded boost\n- Revert any tune to confirm"}},
    {"P007E", {"Charge air cooler (intercooler) temperature sensor A, circuit low - the PCM sees an implausibly low signal voltage.",
      "- Sensor or connector shorted to ground\n- Damaged wiring to the CAC temp sensor\n- Failed sensor",
      "- Inspect the CAC temp sensor connector and wiring\n- Measure the sensor signal vs spec\n- Replace the sensor if out of range"}},
    {"U0100", {"Lost communication with the Engine/Powertrain Control Module (ECM/PCM) - another module stopped hearing the PCM on the CAN bus.",
      "- PCM unpowered (blown fuse) or failed\n- CAN wiring fault / connector corrosion between modules\n- Low battery voltage disturbing the bus\n- A module flooding or dropping the bus",
      "- Check PCM power and ground, and its fuses\n- Verify battery voltage and charging\n- Inspect CAN wiring/connectors; look for other U-codes pointing to a common junction\n- Check the PCM responds to a scan at all"}},
    {"U0140", {"Lost communication with the Body Control Module (BCM) - a module can no longer talk to the BCM.",
      "- BCM power/ground or fuse fault\n- CAN wiring/connector problem near the BCM\n- Low system voltage\n- Failed BCM",
      "- Check BCM power, grounds and fuses\n- Inspect CAN wiring to the BCM\n- Verify battery/charging voltage\n- Confirm the BCM answers a scan"}},
    {"U0401", {"Invalid data received from the ECM/PCM - the PCM is communicating, but another module considers the data it sent implausible.",
      "- PCM software/calibration issue\n- Sensor feeding the PCM out of range\n- Intermittent CAN corruption",
      "- Check for other powertrain codes that explain bad data\n- Verify PCM calibration is correct for the vehicle\n- Inspect CAN wiring for intermittent faults"}},
    {"C0051", {"Steering wheel angle sensor performance - the steering angle signal is implausible or out of calibration. Affects stability control and lane-keeping.",
      "- Steering angle sensor needs calibration (after an alignment, clockspring or steering work)\n- Failing angle sensor / clockspring\n- Wiring fault to the sensor",
      "- Perform a steering angle sensor reset/calibration (often a straight-ahead relearn)\n- Check the clockspring and sensor connector\n- Replace the sensor if it fails calibration"}},
    {"B1342", {"The module reports itself as defective (ECU is defective) - its internal self-test failed.",
      "- Internal module fault\n- Severe power/ground problem to the module\n- Water damage / corrosion",
      "- Check the module's power and grounds first (a bad ground can mimic this)\n- Inspect for water intrusion/corrosion\n- If power is good and it still reports defective, the module likely needs replacement/repair"}},
  };
  for (const auto& e : kDetails)
    if (strcmp(e.code, code) == 0) return e.d;

  // Generic guidance by family.
  uint8_t sys = (c.b[0] >> 6) & 0x03;
  static const DtcDetail kGeneric[4] = {
    {"A powertrain (engine/transmission) fault. See the specific code for the exact circuit or system involved.",
     "- Faulty sensor or actuator in the named circuit\n- Wiring or connector problem\n- Mechanical fault (vacuum/fuel/compression)\n- Occasionally PCM software",
     "- Note the exact code and failure-type byte\n- Check the named circuit's wiring and connector\n- Compare the sensor's live value to spec\n- Fix lean/misfire codes before chasing downstream effects"},
    {"A chassis fault - usually ABS, traction/stability control, steering or suspension.",
     "- Wheel speed or steering/yaw sensor fault\n- Wiring/connector corrosion (wheel sensors see a lot of weather)\n- Hydraulic or actuator fault\n- A calibration needed after a repair",
     "- Check the named sensor and its wiring\n- Clean corroded connectors\n- Perform any required calibration/relearn\n- Confirm with live data before replacing parts"},
    {"A body fault - interior, comfort, lighting or convenience systems.",
     "- Faulty switch, motor or lamp in the circuit\n- Wiring/connector fault\n- Module configuration (as-built) mismatch after a part swap",
     "- Check the named component and its circuit\n- Verify the module's as-built matches the fitted hardware\n- Inspect connectors for damage/corrosion"},
    {"A network/communication fault - a module isn't getting the CAN data it expects.",
     "- Power/ground or fuse fault at a module\n- CAN wiring/connector problem\n- Low battery voltage\n- A failed or flooding module",
     "- Check power, grounds and fuses of the modules named in the U-codes\n- Verify battery and charging voltage\n- Inspect CAN wiring at common junctions\n- See which modules still answer a scan"},
  };
  return kGeneric[sys];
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
  // A valid 0x59/0x02 response with no stored codes is just the mask byte (len 1).
  if (r.len < 5) return 0;                          // mask only (or too short) => no codes
  int n = 0;
  for (size_t i = 1; i + 4 <= (size_t)r.len && (size_t)n < cap; i += 4) {
    DtcCode c;
    c.b[0] = buf[i]; c.b[1] = buf[i + 1]; c.b[2] = buf[i + 2];
    c.status = buf[i + 3];
    if (c.b[0] == 0 && c.b[1] == 0 && c.b[2] == 0) continue;   // null DTC slot
    // A module queried with a permissive mask returns every DTC it can report,
    // most in a "test not completed this cycle / since clear" state (status bits
    // 0x40 / 0x10) that are NOT faults. Count a code only when a genuine fault
    // bit is set: testFailed(0x01), failedThisCycle(0x02), pending(0x04),
    // confirmed(0x08), or failedSinceClear(0x20)  ==  mask 0x2F. This matches
    // what FORScan/IDS show (a clean car reads zero), filtering the phantoms.
    if ((c.status & FAB_DTC_FAULT_MASK) == 0) continue;
    out[n++] = c;
  }
  return n;
}

UdsReply uds_clear_dtcs(IUdsTransport& t, uint16_t addr, uint32_t group, uint32_t timeoutMs) {
  uint8_t req[4] = {0x14, (uint8_t)(group >> 16), (uint8_t)(group >> 8), (uint8_t)group};
  return transact(t, addr, uds_rx_id(addr), req, 4, 0, nullptr, 0, timeoutMs);
}

// --- Odometer --------------------------------------------------------------

// Ford total distance from the PCM (DD01), used to cross-check the cluster's scale.
static long read_dd01_km(IUdsTransport& t, uint16_t addr, uint32_t timeoutMs, int* err) {
  uint8_t buf[16];
  UdsReply r = uds_read_did(t, addr, FAB_DID_TOTAL_DISTANCE, buf, sizeof(buf), timeoutMs);
  if (err) *err = r.len;
  if (r.ok() && r.len >= 3 && r.len <= 4) {
    uint32_t v = 0;
    for (int i = 0; i < r.len; i++) v = (v << 8) | buf[i];
    if (v > 0 && v < 2000000UL) return (long)v;
  }
  return -1;
}

long uds_read_odometer_km(IUdsTransport& t, uint16_t* didUsed, uint32_t timeoutMs, uint8_t* scaleUsed) {
  if (scaleUsed) *scaleUsed = 0;
  const uint16_t dids[2] = {0x404C, 0x1E00};  // C2, then CGEA
  for (uint16_t did : dids) {
    uint8_t buf[16];
    UdsReply r = uds_read_did(t, 0x720, did, buf, sizeof(buf), timeoutMs);
    if (r.ok() && r.len >= 3) {
      if (didUsed) *didUsed = did;
      const long raw = (long)(((uint32_t)buf[0] << 16) | ((uint32_t)buf[1] << 8) | buf[2]);
      // Some clusters store 0.1 km units (seen on the 2017 Fusion: 404C = 2733887 while
      // the PCM DD01 = 273388 km). Confirm the unit against the PCM before trusting it.
      const long ref = read_dd01_km(t, 0x7E0, timeoutMs, nullptr);
      if (ref > 0) {
        const long tol = ref / 100 > 50 ? ref / 100 : 50;
        if (labs(raw / 10 - ref) <= tol) { if (scaleUsed) *scaleUsed = 10; return raw / 10; }
        if (labs(raw - ref) <= tol)      { if (scaleUsed) *scaleUsed = 1;  return raw; }
      }
      // Unconfirmed (scale stays 0, so writes are refused): best guess for display only.
      return raw >= 2000000L ? raw / 10 : raw;
    }
    if (r.len == FAB_ERR_LINK || r.len == FAB_ERR_BUS) return r.len;
  }
  // Fallback (read-only): Ford total-distance DID DD01 on the PCM, then the BCM.
  const uint16_t fallback[2] = {0x7E0, 0x726};
  for (uint16_t addr : fallback) {
    int err = 0;
    long v = read_dd01_km(t, addr, timeoutMs, &err);
    if (v > 0) {
      if (didUsed) *didUsed = FAB_DID_TOTAL_DISTANCE;
      return v;
    }
    if (err == FAB_ERR_LINK || err == FAB_ERR_BUS) return err;
  }
  return FAB_ERR_NRC;  // no source returned a value
}

UdsReply uds_write_odometer_km(IUdsTransport& t, uint32_t km, uint16_t did, uint32_t timeoutMs, uint8_t scale) {
  UdsReply bad;
  bad.len = FAB_ERR_NRC;
  if (scale != 1 && scale != 10) return bad;   // unit not confirmed: never guess on a write
  const uint32_t raw = km * scale;
  if (raw > 0xFFFFFFUL) return bad;
  uds_session(t, 0x720, 0x03);        // extended session
  uds_unlock_for_write(t, 0x720);     // security access if the cluster wants it
  uint8_t val[3] = {(uint8_t)(raw >> 16), (uint8_t)(raw >> 8), (uint8_t)raw};
  return uds_write_did(t, 0x720, did, val, 3, timeoutMs);
}

UdsReply uds_routine_control(IUdsTransport& t, uint16_t addr, uint8_t sub, uint16_t routineId,
                             const uint8_t* data, size_t len, uint32_t timeoutMs) {
  uint8_t req[4 + 64];
  UdsReply bad;
  bad.len = FAB_ERR_OVERFLOW;
  if (len > 64) return bad;
  req[0] = 0x31; req[1] = sub;
  req[2] = (uint8_t)(routineId >> 8); req[3] = (uint8_t)routineId;
  if (data && len) memcpy(req + 4, data, len);
  // A positive RoutineControl response echoes the sub-function and the 2-byte routine id.
  return transact(t, addr, uds_rx_id(addr), req, 4 + len, 3, nullptr, 0, timeoutMs);
}

int obd_read_pid(IUdsTransport& t, uint8_t pid, uint8_t* out, size_t cap, uint32_t timeoutMs) {
  uint8_t req[2] = {0x01, pid};
  uint8_t buf[32];
  int n = t.request(0x7E0, uds_rx_id(0x7E0), req, 2, buf, sizeof(buf), timeoutMs);
  if (n < 0) return n;
  if (n >= 3 && buf[0] == 0x41 && buf[1] == pid) {
    int plen = n - 2;
    if ((size_t)plen > cap) plen = (int)cap;
    if (out && plen > 0) memcpy(out, buf + 2, plen);
    return plen;
  }
  return FAB_ERR_PROTOCOL;
}
