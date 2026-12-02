#pragma once

#include <stdint.h>

#pragma pack(push, 1)

// ============================================================================
// Multi-Sim Telemetry Protocol Specifications
// ============================================================================

enum SimTelemetryProfile : uint8_t {
    SIM_PROFILE_AUTO    = 0, // Auto-detect traffic across all open ports
    SIM_PROFILE_FORZA   = 1, // Forza Horizon / Motorsport (Port 5300)
    SIM_PROFILE_BEAMNG  = 2, // BeamNG.drive OutGauge (Port 4444)
    SIM_PROFILE_PCARS2  = 3, // Project CARS 2 / Automobilista 2 (Port 5606)
    SIM_PROFILE_COUNT   = 4
};

static constexpr uint16_t UDP_PORT_FORZA  = 5300;
static constexpr uint16_t UDP_PORT_BEAMNG = 4444;
static constexpr uint16_t UDP_PORT_PCARS2 = 5606;

// ============================================================================
// 1. BeamNG.drive / Live for Speed OutGauge Protocol (96 bytes @ UDP 4444)
// ============================================================================
enum BeamNGOutGaugeFlags : uint16_t {
    OG_SHIFTLIGHT = 1 << 0,  // 0x0001
    OG_FULLBEAM   = 1 << 1,  // 0x0002: High Beam Lamp
    OG_HANDBRAKE  = 1 << 2,  // 0x0004: Handbrake Active
    OG_PITSPEED   = 1 << 3,  // 0x0008: Pit Speed Limiter
    OG_TC         = 1 << 4,  // 0x0010: Traction Control Active
    OG_HEADLIGHTS = 1 << 5,  // 0x0020: Headlights On
    OG_SIGNAL_L   = 1 << 6,  // 0x0040: Left Turn Indicator
    OG_SIGNAL_R   = 1 << 7,  // 0x0080: Right Turn Indicator
    OG_HAZARD     = 1 << 8,  // 0x0100: Hazard Warning Lamps
    OG_OILWARN    = 1 << 9,  // 0x0200: Low Oil Pressure Warning
    OG_BATTERY    = 1 << 10, // 0x0400: 12V Battery / Charging System Lamp
    OG_ABS        = 1 << 11, // 0x0800: ABS Active
    OG_SPARE      = 1 << 12
};

struct BeamNGOutGaugePacket {
    uint32_t time;            // 0: Time in milliseconds
    char     car[4];          // 4: Car name string (e.g. "bx", "etk8", "covt")
    uint16_t flags;           // 8: BeamNGOutGaugeFlags bitmask
    uint8_t  gear;            // 10: 0=Reverse, 1=Neutral, 2=First, 3=Second, etc.
    uint8_t  plid;            // 11: Player ID
    float    speed;           // 12: Speed in m/s
    float    rpm;             // 16: Engine RPM
    float    turbo;           // 20: Turbo / MAP pressure in BAR
    float    engTemp;         // 24: Engine Coolant Temperature in deg C
    float    fuel;            // 28: Fuel level (0.0f = empty, 1.0f = full)
    float    oilPressure;     // 32: Engine Oil Pressure in BAR
    float    oilTemp;         // 36: Engine Oil Temperature in deg C
    uint32_t dashLights;      // 40: Dash lights bitmask available
    uint32_t showLights;      // 44: Dash lights bitmask currently illuminated
    float    throttle;        // 48: Accelerator pedal position (0.0f .. 1.0f)
    float    brake;           // 52: Brake pedal position (0.0f .. 1.0f)
    float    clutch;          // 56: Clutch pedal position (0.0f .. 1.0f)
    char     display1[16];    // 60: Text display 1 (e.g. trip or gear)
    char     display2[16];    // 76: Text display 2 (e.g. speed or clock)
    int32_t  id;              // 92: OutGauge ID
};

// ============================================================================
// 2. Project CARS 2 / Automobilista 2 Telemetry Packet (UDP 5606)
// ============================================================================
struct PCars2TelemetryHeader {
    uint32_t packet_number;
    uint32_t category_packet_number;
    uint8_t  partial_packet_index;
    uint8_t  partial_packet_number;
    uint8_t  packet_type;     // 0 = sTelemetryData (mPacketType & 0x03 == 0)
    uint8_t  packet_version;
};

struct PCars2TelemetryData {
    PCars2TelemetryHeader header;
    int8_t   viewed_participant_index;
    uint8_t  unfiltered_throttle;    // 0..255
    uint8_t  unfiltered_brake;       // 0..255
    int8_t   unfiltered_steering;    // -127..+127
    uint8_t  unfiltered_clutch;      // 0..255
    uint8_t  car_flags;              // Headlight, EngineActive, etc.
    int16_t  oil_temp_celsius;
    uint16_t oil_pressure_kpa;
    int16_t  water_temp_celsius;
    uint16_t water_pressure_kpa;
    uint16_t fuel_pressure_kpa;
    uint8_t  fuel_capacity;          // Offset 28 (1 byte)
    uint8_t  brake;                  // Offset 29 (1 byte)
    uint8_t  throttle;               // Offset 30 (1 byte)
    uint8_t  clutch;                 // Offset 31 (1 byte)
    float    fuel_level;             // Offset 32 (4 bytes) 0.0f..1.0f
    float    speed;                  // Offset 36 (4 bytes) m/s
    uint16_t rpm;                    // Offset 40 (2 bytes)
    uint16_t max_rpm;                // Offset 42 (2 bytes)
    int8_t   steering;               // Offset 44 (1 byte) -127..+127
    uint8_t  gear_num_gears;         // Offset 45 (1 byte) Low nibble = Gear (0=N, 15=R, 1..10=Gears), High nibble = Total gears
    uint8_t  boost_amount;           // Offset 46 (1 byte)
    uint8_t  crash_state;            // Offset 47 (1 byte)
    float    odometer_km;            // Offset 48 (4 bytes)
    float    orientation[3];
    float    angular_velocity[3];
    float    acceleration[3];
    float    world_velocity[3];
    uint8_t  tire_flags[4];
    uint8_t  terrain[4];
    float    tyre_y[4];
    float    tyre_rps[4];
    uint8_t  tyre_temp[4];
    float    tyre_height_above_ground[4];
    uint8_t  tyre_wear[4];
    uint8_t  brake_damage[4];
    uint8_t  suspension_damage[4];
    int16_t  brake_temp_celsius[4];
    uint16_t tyre_tread_temp[4];
    uint16_t tyre_layer_temp[4];
    uint16_t tyre_carcass_temp[4];
    uint16_t tyre_rim_temp[4];
    uint16_t tyre_internal_air_temp[4];
    uint16_t tyre_temp_left[4];
    uint16_t tyre_temp_center[4];
    uint16_t tyre_temp_right[4];
    float    wheel_local_velocity_y[4];
    float    ride_height[4];
    float    suspension_travel[4];
    float    suspension_velocity[4];
    uint16_t suspension_ride_height[4];
    uint16_t air_pressure[4];        // Tire pressure in PSI * 10 or kPa
};

#pragma pack(pop)

static inline const char *sim_profile_name(uint8_t profile) {
    switch (profile) {
        case SIM_PROFILE_FORZA:  return "Forza Horizon / Motorsport";
        case SIM_PROFILE_BEAMNG: return "BeamNG.drive (OutGauge)";
        case SIM_PROFILE_PCARS2: return "Project CARS 2 / AMS2";
        default:                 return "Auto-Detect (Multi-Sim)";
    }
}
