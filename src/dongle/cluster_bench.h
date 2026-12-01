// Dongle cluster-bench support: links the portable cluster driver + telemetry
// ingest to the ESP32's TWAI bus, and holds the bench vehicle state. Kept small;
// the HTTP handlers live in main.cpp.
#pragma once
#include "../../lib/fab_core/src/uds.h"
#include "c2_encoder.h"
#include "cluster_driver.h"
#include "sim_ingest.h"
#include "../esp_common/twai_bus.h"

// Which clusters the bench profile targets (persisted in NVS).
enum BenchProfile : uint8_t { BENCH_C2 = 0, BENCH_CGEA = 1 };

// Odometer/diagnostic target for the active profile.
struct ClusterTarget {
  uint16_t reqId;    // UDS physical request id (0x720 for the IPC)
  uint16_t odoDid;   // odometer NVM DID
  uint8_t  odoBytes; // 3 for both C2 and CGEA master value
};
ClusterTarget cluster_target(BenchProfile p);
