// Maps simulator telemetry (Forza / BeamNG / Project CARS 2 / wired serial) into
// the shared C2SimState that both cluster encoders consume. Portable and host-
// testable: no Arduino or network dependencies.
#pragma once
#include "c2_encoder.h"
#include "sim_protocol.h"
#include "sim_multiverse.h"

struct SimIngestResult {
  bool applied = false;        // a recognised packet updated the state
  const char* format = "None"; // human-readable source/format
};

// Each returns true and fills `fmt` when it recognised and applied the packet.
// They only touch dynamics while the cluster is in POWER_RUN and not in a manual
// override / needle sweep, matching the firmware's behaviour.
SimIngestResult sim_apply_forza(const uint8_t* data, int len, C2SimState& st);
SimIngestResult sim_apply_beamng(const uint8_t* data, int len, C2SimState& st);
SimIngestResult sim_apply_pcars2(const uint8_t* data, int len, C2SimState& st);
SimIngestResult sim_apply_serial(const SimTelemetryFrame& f, C2SimState& st);

// Auto-detect by length/port across the three UDP formats.
SimIngestResult sim_apply_udp_auto(const uint8_t* data, int len, C2SimState& st);
