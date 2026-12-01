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
// VIN via UDS DID F190 on the PCM, falling back to OBD-II mode 09 PID 02.
bool uds_read_vin(IUdsTransport& t, char vin[18]);
// Reads an ASCII identification DID (F188 strategy, F113 assembly part number ...).
bool uds_read_ascii(IUdsTransport& t, uint16_t addr, uint16_t did, char* out, size_t cap);
