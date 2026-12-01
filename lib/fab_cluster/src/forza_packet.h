#pragma once

#include <stdint.h>

#pragma pack(push, 1)

// ============================================================================
// Forza Telemetry Wire Structs (UDP "Data Out" Stream)
// ============================================================================
// Captured directly from Forza Horizon 4, 5, 6 (324-byte packet) and
// Forza Motorsport 7, 2023 (311-byte packet). Little-endian format.

struct ForzaSledData {
    int32_t  is_race_on;                          // 0: 1 = In race/driving, 0 = In menus/paused
    uint32_t timestamp_ms;                        // 4: Session timer in ms
    float    engine_max_rpm;                      // 8: Engine redline
    float    engine_idle_rpm;                     // 12: Idle RPM
    float    current_engine_rpm;                  // 16: Live engine RPM
    float    acceleration_x;                      // 20: Right/Left local m/s^2
    float    acceleration_y;                      // 24: Up/Down local m/s^2
    float    acceleration_z;                      // 28: Forward/Back local m/s^2
    float    velocity_x;                          // 32: Right/Left local m/s
    float    velocity_y;                          // 36: Up/Down local m/s
    float    velocity_z;                          // 40: Forward/Back local m/s
    float    angular_velocity_x;                  // 44: Pitch rate rad/s
    float    angular_velocity_y;                  // 48: Yaw rate rad/s
    float    angular_velocity_z;                  // 52: Roll rate rad/s
    float    yaw;                                 // 56: Orientation rad
    float    pitch;                               // 60: Orientation rad
    float    roll;                                // 64: Orientation rad
    float    normalized_suspension_travel[4];     // 68: FL, FR, RL, RR (0.0 = max stretch, 1.0 = bottomed)
    float    tire_slip_ratio[4];                  // 84: FL, FR, RL, RR (0 = 100% grip, >1.0 = slipping)
    float    wheel_rotation_speed[4];             // 100: FL, FR, RL, RR rad/s
    int32_t  wheel_on_rumble_strip[4];            // 116: FL, FR, RL, RR
    float    wheel_in_puddle_depth[4];            // 132: FL, FR, RL, RR (0.0 to 1.0)
    float    surface_rumble[4];                   // 148: FL, FR, RL, RR
    float    tire_slip_angle[4];                  // 164: FL, FR, RL, RR
    float    tire_combined_slip[4];               // 180: FL, FR, RL, RR
    float    suspension_travel_meters[4];         // 196: FL, FR, RL, RR
    int32_t  car_ordinal;                         // 212: Vehicle ID
    int32_t  car_class;                           // 216: 0=D, 1=C, 2=B, 3=A, 4=S1, 5=S2, 6=X
    int32_t  car_performance_index;               // 220: 100..999 PI
    int32_t  drivetrain_type;                     // 224: 0=FWD, 1=RWD, 2=AWD
    int32_t  num_cylinders;                       // 228: Number of cylinders
};

// Forza Horizon 4/5/6 324-Byte Dash Packet (includes 12-byte Horizon category block @ offset 232)
struct ForzaHorizonPacket {
    ForzaSledData sled;                           // 0..231 (232 bytes)
    int32_t  car_group;                           // 232: Horizon category
    float    smashable_vel_diff;                  // 236: Collision impact
    float    smashable_mass;                      // 240: Collision mass
    float    position_x;                          // 244: World X
    float    position_y;                          // 248: World Y
    float    position_z;                          // 252: World Z
    float    speed;                               // 256: Speed in m/s (multiply by 3.6 for km/h)
    float    power;                               // 260: Power in Watts
    float    torque;                              // 264: Torque in Nm
    float    tire_temp[4];                        // 268: FL, FR, RL, RR in Fahrenheit
    float    boost;                               // 284: Turbo boost in PSI
    float    fuel;                                // 288: Fuel remaining (0.0 to 1.0)
    float    distance_traveled;                   // 292: Distance in meters
    float    best_lap;                            // 296: Seconds
    float    last_lap;                            // 300: Seconds
    float    current_lap;                         // 304: Seconds
    float    current_race_time;                   // 308: Seconds
    uint16_t lap_number;                          // 312: Lap index
    uint8_t  race_position;                       // 314: Position in race
    uint8_t  accel;                               // 315: Throttle (0..255)
    uint8_t  brake;                               // 316: Foot brake (0..255)
    uint8_t  clutch;                              // 317: Clutch (0..255)
    uint8_t  handbrake;                           // 318: Handbrake (0..255)
    uint8_t  gear;                                // 319: 0=Reverse, 1..10=Gears
    int8_t   steer;                               // 320: Steer (-127 to +127)
    int8_t   normalized_driving_line;             // 321
    int8_t   normalized_ai_brake_diff;            // 322
    uint8_t  trailing_gap;                        // 323: 1 byte trailing alignment
};

// Forza Motorsport 7 / 2023 311-Byte Dash Packet
struct ForzaMotorsportPacket {
    ForzaSledData sled;                           // 0..231 (232 bytes)
    float    position_x;                          // 232: World X
    float    position_y;                          // 236: World Y
    float    position_z;                          // 240: World Z
    float    speed;                               // 244: Speed in m/s
    float    power;                               // 248: Power in Watts
    float    torque;                              // 252: Torque in Nm
    float    tire_temp[4];                        // 256: FL, FR, RL, RR in Fahrenheit
    float    boost;                               // 272: Turbo boost in PSI
    float    fuel;                                // 276: Fuel remaining (0.0 to 1.0)
    float    distance_traveled;                   // 280: Distance in meters
    float    best_lap;                            // 284: Seconds
    float    last_lap;                            // 288: Seconds
    float    current_lap;                         // 292: Seconds
    float    current_race_time;                   // 296: Seconds
    uint16_t lap_number;                          // 300: Lap index
    uint8_t  race_position;                       // 302: Position in race
    uint8_t  accel;                               // 303: Throttle (0..255)
    uint8_t  brake;                               // 304: Foot brake (0..255)
    uint8_t  clutch;                              // 305: Clutch (0..255)
    uint8_t  handbrake;                           // 306: Handbrake (0..255)
    uint8_t  gear;                                // 307: 0=Reverse, 1..10=Gears
    int8_t   steer;                               // 308: Steer (-127 to +127)
    int8_t   normalized_driving_line;             // 309
    int8_t   normalized_ai_brake_diff;            // 310
};

#pragma pack(pop)
