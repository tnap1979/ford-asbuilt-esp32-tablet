// Periodic cluster broadcaster. Reproduces the multi-rate CAN schedule that keeps
// a Ford digital cluster awake and displaying, for two profiles:
//   CLUSTER_C2   - 2020+ FNV C2 12.3" (Escape/Kuga/Corsair/Explorer), ROM-verified
//   CLUSTER_CGEA - 2013-2020 CGEA digital/hybrid clusters (Fusion/MKZ/MKC/Edge,
//                  Mondeo & MKZ retrofit units), DBC-derived
//
// The send path is a callback, so the same code drives real TWAI on the dongle
// and a capture buffer in the host tests.
#pragma once
#include "c2_encoder.h"
#include "cgea_encoder.h"

enum ClusterProfile : uint8_t { CLUSTER_C2 = 0, CLUSTER_CGEA = 1 };

typedef void (*ClusterSendFn)(uint32_t id, const uint8_t* data, uint8_t len, void* user);

struct ClusterDriver {
  ClusterProfile profile = CLUSTER_C2;
  // rate-bucket timestamps
  uint32_t t10 = 0, t20 = 0, t30 = 0, t50 = 0, t100 = 0, t200 = 0, t1000 = 0;
  // rolling alive counters
  uint8_t epb = 0, c187 = 0, c3cc = 0, c18a = 0;
  uint32_t nm_last = 0;
};

// Cold-wake burst: one pass of the frames that bring the cluster out of sleep.
void cluster_wake_burst(ClusterDriver& d, C2SimState& st, uint32_t now, ClusterSendFn send, void* user);

// Call every loop. Emits the frames whose rate bucket is due. `quiet` suppresses
// periodic traffic (e.g. during a UDS transaction) except nothing when false.
void cluster_tick(ClusterDriver& d, C2SimState& st, uint32_t now, bool quiet, ClusterSendFn send, void* user);
