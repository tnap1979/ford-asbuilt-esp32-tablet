// UDS (ISO 14229) client helpers used for Ford module identification and
// as-built (module configuration) access.
#pragma once
#include "isotp.h"

// One request -> one response. Implemented by the direct CAN link and by the
// dongle bridge client, so everything above this line is link-agnostic.
class IUdsTransport {
 public:
  virtual ~IUdsTransport() {}
  // Returns response length (>0) or a FabErr (<0). "Response pending" (NRC 0x78)
  // is handled inside the transport.
  virtual int request(uint16_t txId, uint16_t rxId, const uint8_t* req, size_t reqLen,
                      uint8_t* resp, size_t respCap, uint32_t timeoutMs) = 0;
};

// UDS directly on a CAN bus through ISO-TP.
class IsoTpUds : public IUdsTransport {
 public:
  explicit IsoTpUds(ICanBus& bus) : bus_(bus) {}
  int request(uint16_t txId, uint16_t rxId, const uint8_t* req, size_t reqLen,
              uint8_t* resp, size_t respCap, uint32_t timeoutMs) override;
 private:
  ICanBus& bus_;
};

inline uint16_t uds_rx_id(uint16_t moduleAddr) { return moduleAddr + 8; }

struct UdsReply {
  int len = 0;      // payload length (after the echoed service / DID bytes) or FabErr
  uint8_t nrc = 0;  // negative response code when len == FAB_ERR_NRC
  bool ok() const { return len >= 0; }
};
const char* uds_nrc_text(uint8_t nrc);
// Human-readable reason for a failed reply ("Security access denied (0x33)" ...).
void uds_describe(const UdsReply& r, char* out, size_t cap);

UdsReply uds_read_did(IUdsTransport& t, uint16_t addr, uint16_t did, uint8_t* out, size_t cap, uint32_t timeoutMs = 1000);
UdsReply uds_write_did(IUdsTransport& t, uint16_t addr, uint16_t did, const uint8_t* data, size_t len, uint32_t timeoutMs = 3000);
UdsReply uds_session(IUdsTransport& t, uint16_t addr, uint8_t session);  // 0x01 default, 0x03 extended
UdsReply uds_tester_present(IUdsTransport& t, uint16_t addr, uint32_t timeoutMs = 150);
// SecurityAccess (0x27): request seed at `level`, compute the key, send it back.
// ok() when the module answers positively (including an already-unlocked zero seed).
UdsReply uds_security_access(IUdsTransport& t, uint16_t addr, uint8_t level);
// Tries the levels a module normally wants for as-built writes (0x01 then 0x03).
// Returns true on the first that unlocks.
bool uds_unlock_for_write(IUdsTransport& t, uint16_t addr);
UdsReply uds_ecu_reset(IUdsTransport& t, uint16_t addr);                 // hard reset (0x11 0x01)
// RoutineControl (0x31): sub 0x01 start / 0x02 stop / 0x03 requestResults, with a 2-byte
// routine identifier and optional data. Used for module service functions.
UdsReply uds_routine_control(IUdsTransport& t, uint16_t addr, uint8_t sub, uint16_t routineId,
                             const uint8_t* data = nullptr, size_t len = 0, uint32_t timeoutMs = 3000);
// VIN via UDS DID F190 on the PCM, falling back to OBD-II mode 09 PID 02.
bool uds_read_vin(IUdsTransport& t, char vin[18]);
// Reads an ASCII identification DID (F188 strategy, F113 assembly part number ...).
bool uds_read_ascii(IUdsTransport& t, uint16_t addr, uint16_t did, char* out, size_t cap);

// --- Diagnostic Trouble Codes (DTCs) ---------------------------------------
// A DTC as reported by ReadDTCInformation (0x19): a 3-byte code in SAE J2012 /
// ISO 14229 form (a 2-byte DTC plus a failure-type byte) and the 1-byte status.
struct DtcCode {
  uint8_t b[3] = {0, 0, 0};
  uint8_t status = 0;  // ISO 14229-1 DTC status byte (see bit helpers below)
};
// Status byte bits worth surfacing.
inline bool dtc_test_failed(uint8_t st) { return st & 0x01; }
inline bool dtc_pending(uint8_t st)     { return st & 0x04; }  // pendingDTC
inline bool dtc_confirmed(uint8_t st)   { return st & 0x08; }  // confirmedDTC (stored)
inline bool dtc_mil_on(uint8_t st)      { return st & 0x80; }  // warningIndicatorRequested (MIL)
// Format the code as "P0420-00" (letter + 4 hex digits + failure-type byte).
void dtc_format(const DtcCode& c, char* out, size_t cap);
// Short human description. Known common Ford/generic codes get a real text;
// otherwise a family description from the code structure. Never empty.
const char* dtc_describe(const DtcCode& c);

// Fuller explanation for the detail view. All fields are non-null; `causes` and
// `fixes` are newline-separated bullet lists. Known codes get specific text; the
// rest get general guidance derived from the code family.
struct DtcDetail {
  const char* summary;  // what the code means
  const char* causes;   // common causes
  const char* fixes;    // how to diagnose / fix
};
DtcDetail dtc_detail(const DtcCode& c);

// ReadDTCInformation (0x19) sub-function 0x02 (reportDTCByStatusMask). Reads up to
// `cap` codes whose status matches `statusMask` (0xFF = every stored/pending code).
// Returns the number of codes (>= 0) or a FabErr (< 0). NRC 0x12/0x7F (service or
// sub-function unsupported) is returned as 0 codes, since many body modules simply
// don't implement 0x19 and that isn't an error worth failing the whole scan over.
int uds_read_dtcs(IUdsTransport& t, uint16_t addr, uint8_t statusMask, DtcCode* out, size_t cap,
                  uint32_t timeoutMs = 1500);
// ClearDiagnosticInformation (0x14). group 0xFFFFFF clears all groups.
UdsReply uds_clear_dtcs(IUdsTransport& t, uint16_t addr, uint32_t group = 0xFFFFFF, uint32_t timeoutMs = 3000);

// Optional diagnostic trace: install a sink and every UDS transaction logs a one-line
// summary (addr, request bytes, result + first response bytes). Default: no-op. Lets the
// device route raw UDS traffic into its logger without lib/fab_core depending on it.
void uds_set_trace(void (*sink)(const char* line));

// --- OBD-II live data -------------------------------------------------------
// Mode 01 (show current data): sends [0x01, pid] to the PCM and returns the data
// bytes (>= 0) or a FabErr (< 0). e.g. PID 0x0C = RPM, 0x0D = speed, 0x05 = coolant.
int obd_read_pid(IUdsTransport& t, uint8_t pid, uint8_t* out, size_t cap, uint32_t timeoutMs = 500);

// --- Odometer (instrument cluster, 0x720) -----------------------------------
// The IPC stores the master odometer as a 3-byte km value. C2 clusters use DID
// 0x404C, CGEA clusters use 0x1E00. uds_read_odometer_km tries both and reports
// which answered via *didUsed. Returns km (>= 0) or a FabErr (< 0).
// If the cluster is not reachable (on the 2017 Fusion it is not on the OBD 6/14 bus),
// it falls back to Ford's total-distance DID DD01 on the PCM, then the BCM, and reports
// didUsed = FAB_DID_TOTAL_DISTANCE. That value is READ-ONLY: programming the odometer
// always targets the cluster.
#define FAB_DID_TOTAL_DISTANCE 0xDD01
long uds_read_odometer_km(IUdsTransport& t, uint16_t* didUsed = nullptr, uint32_t timeoutMs = 1000,
                          uint8_t* scaleUsed = nullptr);  // scale: 1 or 10 if confirmed vs PCM DD01, else 0
// Writes the vehicle's TRUE mileage in km to `did`. The cluster firmware accepts
// INCREASES ONLY (NRC 0x31 RequestOutOfRange on any decrease - its anti-rollback
// guard). Opens an extended session and unlocks first; does not reset the cluster.
UdsReply uds_write_odometer_km(IUdsTransport& t, uint32_t km, uint16_t did, uint32_t timeoutMs = 3000,
                               uint8_t scale = 1);  // refuses unless scale is 1 or 10
