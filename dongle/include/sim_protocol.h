#pragma once

#include <stdint.h>

#pragma pack(push, 1)

// ============================================================================
// Wired USB Serial Telemetry Protocol (PC Bridge -> Dongle)
// ============================================================================
// Fixed 30-byte frame streamed at 60 Hz over USB Serial (921600 / 115200 baud).
// Sub-millisecond latency, XOR checksum verification.

static constexpr uint8_t SIM_PROTO_MAGIC_0   = 0x55;
static constexpr uint8_t SIM_PROTO_MAGIC_1   = 0xAA;
static constexpr uint8_t SIM_PROTO_TAIL_0    = 0xAA;
static constexpr uint8_t SIM_PROTO_TAIL_1    = 0x55;
static constexpr uint8_t SIM_MSG_TELEMETRY   = 0x01;
static constexpr uint8_t SIM_PAYLOAD_LEN     = 24;

struct SimTelemetryPayload {
    uint16_t rpm;               // Live RPM (0..12000)
    uint16_t speed_kph_x10;     // Speed in km/h * 10 (0..5000)
    uint8_t  gear;              // 0=R, 1..10=Gear, 11=N, 15=P
    uint8_t  throttle_pct;      // Accelerator 0..100%
    uint8_t  brake_pct;         // Foot brake 0..100%
    uint8_t  clutch_pct;        // Clutch 0..100%
    uint8_t  handbrake;         // 1 = Handbrake active
    uint16_t boost_kpa_x10;     // Manifold Absolute Pressure kPa * 10 (1013 = 1.0 atm)
    uint8_t  fuel_pct;          // Fuel level 0..100%
    int16_t  steer_deg_x10;     // Steering wheel angle in deg * 10 (-5400..+5400)
    uint8_t  coolant_temp_c;    // Coolant temp in C (default ~90)
    uint8_t  drive_mode;        // 0=Normal, 1=Sport, 2=Eco, 3=Slippery, 4=Sand
    uint16_t awd_rear_tq_nm;    // Estimated rear axle torque in Nm (0..2000)
    uint8_t  flags;             // bit0: Left Turn, bit1: Right Turn, bit2: HiBeam, bit3: RaceActive
};

struct SimTelemetryFrame {
    uint8_t             magic0;    // 0x55
    uint8_t             magic1;    // 0xAA
    uint8_t             msg_type;  // 0x01
    uint8_t             len;       // 24
    SimTelemetryPayload data;
    uint8_t             checksum;  // XOR of payload bytes
    uint8_t             tail0;     // 0xAA
    uint8_t             tail1;     // 0x55
};

#pragma pack(pop)

static inline uint8_t sim_calc_checksum(const uint8_t *payload, uint8_t len) {
    uint8_t cs = 0;
    for (uint8_t i = 0; i < len; ++i) {
        cs ^= payload[i];
    }
    return cs;
}
