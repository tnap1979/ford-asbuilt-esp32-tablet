#pragma once

#include <stdint.h>
#include <string.h>
#include "ford_can_bitpack.h"

// ============================================================================
// Ford C2 12.3" Digital Cluster Encoding Engine
// ============================================================================
// Formats native CAN frames for the Ford Escape / Kuga / Explorer 12.3" full LCD.
// Verified against Ghidra 12.2 PowerPC VLE disassembly & ford_lincoln_base_pt.dbc.

enum C2ThemeIndex : uint8_t {
    C2_THEME_NORMAL         = 0, // Blue/Silver Default
    C2_THEME_SPORT          = 1, // Red 3D Sport mode
    C2_THEME_ECO            = 2, // Green Eco mode
    C2_THEME_SLIPPERY       = 3, // Blue Ice/Wet mode
    C2_THEME_DEEP_SNOW_SAND = 4, // Sand / Off-Road mode
    C2_THEME_COUNT          = 5
};

enum C2PowerState : uint8_t {
    POWER_OFF = 0,
    POWER_ACC = 1,
    POWER_RUN = 2
};

struct C2DriveModeSpec {
    uint8_t d2_mode;       // 0x420 ActvDrvMde_D2_Stat (53|5) & SelDrvMde_D2_Rq (63|5)
    uint8_t pt_rq;         // 0x420 SelDrvMdePt_D_Rq (31|5)
    uint8_t chassis_rq;    // 0x41E SelDrvMdeChassis_D_Rq (39|5) & Chassis2 (45|5)
    uint8_t awd_rq;        // 0x41E SelDrvMdeAwd_D_Rq (29|5) & 0x4A2 SelDrvMdeAwd2_D_Stat (31|5)
    uint8_t popup_msg_txt; // 0x420 SelDrvMdeMsgTxt_D_Rq (19|4) during transition
};

static constexpr C2DriveModeSpec C2_DRIVE_MODE_TABLE[C2_THEME_COUNT] = {
    // 0: Normal (ROM table idx 0 -> 1, d2_mode=0)
    { 0U, 0U, 0U, 0U, 1U },
    // 1: Sport (ROM table idx 3 -> 4, d2_mode=1 on cluster: Red 3D Sport!)
    { 1U, 1U, 3U, 4U, 1U },
    // 2: Eco (ROM table idx 1 -> 2, d2_mode=3 on cluster: Green Eco!)
    { 3U, 6U, 2U, 7U, 1U },
    // 3: Slippery (ROM table idx 5 -> 6, d2_mode=5 on cluster: Blue Ice/Wet!)
    { 5U, 5U, 7U, 6U, 1U },
    // 4: Deep Snow / Sand (ROM table idx 8 -> 9, d2_mode=8 on cluster: Off-Road/Sand!)
    { 8U, 7U, 9U, 8U, 1U }
};

struct C2SimState {
    // Power & Ignition State
    C2PowerState power_state;      // 0=OFF, 1=ACC, 2=RUN
    uint32_t     power_change_ms;  // Timestamp of last power state change

    // Engine & Dynamics
    uint16_t rpm;                  // 0..12000
    uint16_t speed_kph_x100;       // 0.01 km/h per bit
    uint8_t  gear;                 // 0=R, 1..10=Gears, 11=N, 15=P
    uint8_t  throttle_pct;         // 0..100%
    uint8_t  brake_pct;            // 0..100%
    uint8_t  handbrake;            // 0 or 1 (live combined state)
    bool     manual_handbrake;     // Web GUI manual Park Brake toggle
    uint16_t boost_kpa_x10;        // MAP in kPa * 10 (1013 = 101.3 kPa)
    uint8_t  fuel_pct;             // 0..100%
    int16_t  steer_deg_x10;        // deg * 10
    uint8_t  coolant_temp_c;       // deg C
    uint16_t awd_front_tq_nm;      // 0..2000 Nm (Front axle)
    uint16_t awd_rear_tq_nm;       // 0..2000 Nm (Rear axle)
    uint8_t  awd_wheel_pct[4];     // Live per-wheel AWD bar %: [0]=FL, [1]=FR, [2]=RL, [3]=RR (0..100)
    uint8_t  theme;                // C2ThemeIndex (0=Normal, 1=Sport, etc.)

    // Telltale flags
    bool     left_turn;
    bool     right_turn;
    bool     hazard;
    bool     high_beam;
    bool     race_active;

    // Rolling alive counters
    uint8_t  cnt_0x204;
    uint8_t  cnt_0x202;
    uint8_t  cnt_0x415;
    uint8_t  cnt_0x07e;
    uint8_t  cnt_0x085;
    uint8_t  cnt_0x416;
    uint8_t  cnt_0x420;

    // Transition timers
    uint32_t last_theme_change_ms;
    uint8_t  prior_theme;

    // Steering Wheel Menu Buttons (0x081 - Right/Left C2 Pod)
    bool     btn_up_held;
    bool     btn_down_held;
    bool     btn_left_held;
    bool     btn_right_held;
    bool     btn_ok_held;
    bool     btn_back_held;
    bool     btn_menu_held;
    bool     btn_view_held;
    uint32_t btn_up_until_ms;
    uint32_t btn_down_until_ms;
    uint32_t btn_left_until_ms;
    uint32_t btn_right_until_ms;
    uint32_t btn_ok_until_ms;
    uint32_t btn_back_until_ms;
    uint32_t btn_menu_until_ms;
    uint32_t btn_view_until_ms;
    uint32_t btn_hold_start_ms;

    // Bench Interactive Simulation & Sliders Override
    bool     manual_override;
    bool     needle_sweep_active;
    uint32_t needle_sweep_start_ms;
    int8_t   ambient_temp_c;       // Outside air temp (-40..+50 C, default 22)
    uint8_t  dimmer_lvl;           // Backlight Dimming (1..18, default 18)
    uint8_t  day_night_mode;       // 1=Day, 2=Night (default 1)
    uint8_t  oil_life_pct;         // Oil Life % (0..100%, default 88)
    uint16_t tpms_kpa;             // TPMS Tire Pressure (100..350 kPa, default 240)

    // Exterior Lighting Toggles
    bool     fog_front;
    bool     fog_rear;
    bool     drl_on;
    bool     low_beam;

    // Cluster Telltale Fault Overrides (Default all false!)
    bool     wrench_icon;          // Powertrain Malfunction / Service (Wrench Icon)
    bool     blis_icon;            // Side Detection / BLIS Alert / Fault Icon
    bool     mil_icon;             // Check Engine Light (MIL)
    bool     oil_warn_icon;        // Low Engine Oil Pressure
    bool     abs_icon;             // ABS Warning Lamp
    bool     esc_icon;             // Traction / Stability (ESC) Lamp
    bool     esc_off_icon;         // ESC OFF Lamp
    bool     airbag_icon;          // Airbag / Restraints Warning Lamp
    bool     seatbelt_warn;        // Driver Seatbelt Unbuckled

    // Door / Hood / Trunk Ajar Toggles (Default all false!)
    bool     door_fl;              // Driver Door (FL)
    bool     door_fr;              // Passenger Door (FR)
    bool     door_rl;              // Rear Left (RL)
    bool     door_rr;              // Rear Right (RR)
    bool     hood_ajar;            // Hood Ajar
    bool     trunk_ajar;           // Trunk / Liftgate Ajar

    // Live Cluster Telemetry RX (Decoded from CAN 0x430 & 0x434)
    uint32_t live_cluster_odo_km;
    uint32_t live_cluster_odo_rx_ms;
};

// ============================================================================
// Network Management Cold-Wake & Keep-Alive Builders (0x59E AUTOSAR + 0x581 OSEK)
// ============================================================================
// Proven in Ghidra VLE disassembly of NV4T-14C026-AE
static inline void build_c2_0x59e(bool repeat_msg, uint8_t out[8]) {
    memset(out, 0, 8);
    out[0] = 0x9EU; // 7|8 GWM_AutoSarNMNodeId (0x59E -> Node 0x9E)
    out[1] = repeat_msg ? 0x11U : 0x10U; // 15|8 GWM_AutoSarNMControl (0x10=ActiveWakeup, 0x01=RepeatMsg)
    out[4] = 0x00U; // 39|8 GWM_GWOnBoardTester
    out[5] = 0xFFU; // 47|8 GWM_GWNMProxy (all proxied networks awake)
}

static inline void build_osek_0x581(uint8_t out[8]) {
    memset(out, 0, 8);
    out[0] = 0x91U; // Target Node 0x91 (IPC 0x591)
    out[1] = 0x02U; // OSEK Direct NM Ring token
}

// 0x5B5: PSCM_AutoSar_NetwrkMgmt (Power Steering Rack NM Keepalive - Eliminates "Steering assist fault")
static inline void build_c2_0x5b5(uint8_t out[8]) {
    memset(out, 0, 8);
    out[0] = 0xB5U; // PSCM Node ID (0x5B5 -> Node 0xB5)
    out[1] = 0x10U; // Active Wakeup
    out[4] = 0x00U;
    out[5] = 0xFFU; // Proxy
}

// Universal AUTOSAR NM Keepalive Node Builder (0x500 PCM, 0x516 ABS, 0x580 BCM, 0x5A0 TCU, 0x5E0 IPMA)
static inline void build_c2_nm_node(uint8_t node_id, uint8_t out[8]) {
    memset(out, 0, 8);
    out[0] = node_id;
    out[1] = 0x10U; // Active Wakeup
    out[4] = 0x00U;
    out[5] = 0xFFU; // Proxy all
}

// 0x048: Master Gateway Wake Frame (Karol Teensy reference)
static inline void build_c2_0x048(uint8_t out[8]) {
    static const uint8_t f[8] = { 0x00, 0x00, 0x00, 0x00, 0x07, 0x00, 0xE0, 0x00 };
    memcpy(out, f, 8);
}

// 0x080: Central Gateway BCM Master Run/Security Qualifier (Karol Teensy reference)
static inline void build_c2_0x080(uint8_t out[8]) {
    static const uint8_t f[8] = { 0x77, 0x03, 0x07, 0x3F, 0xD9, 0x07, 0x03, 0x81 };
    memcpy(out, f, 8);
}

// 0x044: Master LCD Display Enable (Karol Teensy reference)
static inline void build_c2_0x044(uint8_t out[8]) {
    static const uint8_t f[8] = { 0x88, 0xC0, 0x0C, 0x10, 0x04, 0x00, 0x02, 0x00 };
    memcpy(out, f, 8);
}

// 0x215: EPB Electronic Parking Brake Status (Karol Teensy reference)
static inline void build_c2_0x215(const C2SimState &st, uint8_t cnt, uint8_t out[8]) {
    memset(out, 0, 8);
    out[2] = (st.handbrake != 0U) ? 0x01U : 0x04U; // 1=Applied/Closed, 4=Released/Open
    out[3] = cnt & 0x0FU;
}

// 0x217: EPB Status Secondary
static inline void build_c2_0x217(uint8_t out[8]) {
    memset(out, 0, 8);
}

// 0x236: BLIS Radar Status (Normal / No Fault)
static inline void build_c2_0x236(uint8_t out[8]) {
    memset(out, 0, 8);
}

// 0x384: Cross Traffic Alert (Normal / No Alert)
static inline void build_c2_0x384(uint8_t out[8]) {
    memset(out, 0, 8);
}

// 0x484: IPMA Lane Keep Line Graphics (Clear / No Fault)
static inline void build_c2_0x484(uint8_t out[8]) {
    memset(out, 0, 8);
}

// 0x201: Bench Fallback Powertrain Status (Karol Teensy reference)
static inline void build_c2_0x201(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    uint16_t raw_rpm = static_cast<uint16_t>(st.rpm * 4U);
    out[0] = static_cast<uint8_t>(raw_rpm >> 8);
    out[1] = static_cast<uint8_t>(raw_rpm & 0xFF);
    out[6] = 0x03U; // Engine Running Qualifier
}

// 0x108: Bench Fallback Tachometer (Karol Teensy reference)
static inline void build_c2_0x108(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    uint16_t raw_rpm = static_cast<uint16_t>(st.rpm * 4U);
    out[0] = static_cast<uint8_t>(raw_rpm >> 8);
    out[1] = static_cast<uint8_t>(raw_rpm & 0xFF);
}

// 0x109: Bench Fallback Engine Run / Park State (Karol Teensy reference)
static inline void build_c2_0x109(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    uint16_t raw_rpm = static_cast<uint16_t>(st.rpm * 4U);
    out[0] = static_cast<uint8_t>(raw_rpm >> 8);
    out[1] = static_cast<uint8_t>(raw_rpm & 0xFF);
    out[7] = 0x58U; // Run state qualifier
}

// 0x191: Bench Fallback Park Interlock (Karol Teensy reference)
static inline void build_c2_0x191(uint8_t out[8]) {
    memset(out, 0, 8);
}

// 0x20C: Bench Fallback AWD Torque Bar Graph (60% Front / 40% Rear active vectoring)
static inline void build_c2_0x20c(uint8_t out[8]) {
    memset(out, 0, 8);
    out[0] = 0x3CU; // Front 60%
    out[1] = 0x28U; // Rear 40%
}

// 0x0F8: Bench Fallback Turbo Boost (Karol Teensy reference)
static inline void build_c2_0x0f8(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    out[5] = static_cast<uint8_t>(st.boost_kpa_x10 / 10U);
}

// ============================================================================
// 10ms Tier Builders (0x3B2, 0x3B3, 0x3B4, 0x07E, 0x167, 0x204)
// ============================================================================

// 0x3B2: Master Ignition, Dimming, Litval, KeyInIgn & Door Ajar Frame
static inline void build_c2_0x3b2(const C2SimState &st, uint32_t now_ms, uint8_t out[8]) {
    memset(out, 0, 8);
    const uint8_t ign  = (st.power_state == POWER_RUN) ? 4U : ((st.power_state == POWER_ACC) ? 2U : 1U);
    const uint8_t park = (st.power_state != POWER_OFF && (st.low_beam || st.drl_on)) ? 1U : 0U;
    const uint8_t dim  = (st.power_state != POWER_OFF) ? ((st.dimmer_lvl > 0 && st.dimmer_lvl < 19) ? st.dimmer_lvl : 18U) : 0U;
    const uint8_t lit  = (st.power_state != POWER_OFF) ? 5U : 0U;
    const uint8_t kt   = 1U; // Standard Key

    // Turn signal 375ms blink cadence (1.33 Hz)
    const bool blink_on = ((now_ms / 375U) % 2U) == 0;
    const bool left_on  = (st.power_state != POWER_OFF) && (st.left_turn  || st.hazard) && blink_on;
    const bool right_on = (st.power_state != POWER_OFF) && (st.right_turn || st.hazard) && blink_on;
    const uint8_t prk_on = (st.power_state != POWER_OFF && st.handbrake != 0U) ? 1U : 0U;

    set_be_bits(out,  7, 4, ign);
    set_be_bits(out,  3, 2, park);
    set_be_bits(out, 13, 2, 0U); // Remote start
    set_be_bits(out, 11, 1, left_on ? 1U : 0U);
    set_be_bits(out, 10, 1, right_on ? 1U : 0U);
    set_be_bits(out, 54, 1, left_on ? 1U : 0U); // TurnLghtLeftOn_B_Stat
    set_be_bits(out, 35, 1, right_on ? 1U : 0U); // TurnLghtRightOn_B_Stat
    set_be_bits(out,  9, 1, (st.power_state != POWER_OFF && st.fog_front) ? 1U : 0U); // Fog front
    set_be_bits(out,  8, 1, (st.power_state != POWER_OFF && st.fog_rear)  ? 1U : 0U); // Fog rear
    set_be_bits(out, 31, 8, dim);
    set_be_bits(out, 39, 4, kt);
    set_be_bits(out, 47, 8, lit);
    set_be_bits(out, 55, 1, prk_on);
    set_be_bits(out, 53, 4, 0U); // LifeCycMde_D_Actl = 0 (Normal)
    set_be_bits(out, 61, 1, (st.power_state != POWER_OFF && st.door_fl)    ? 1U : 0U); // Door_Drv (FL)
    set_be_bits(out, 60, 1, (st.power_state != POWER_OFF && st.door_fr)    ? 1U : 0U); // Door_Psngr (FR)
    set_be_bits(out, 48, 1, (st.power_state != POWER_OFF && st.door_rl)    ? 1U : 0U); // Door_RL
    set_be_bits(out, 49, 1, (st.power_state != POWER_OFF && st.door_rr)    ? 1U : 0U); // Door_RR
    set_be_bits(out, 59, 1, 0U);                                                        // Inner_Tgate
    set_be_bits(out, 58, 1, (st.power_state != POWER_OFF && st.hood_ajar)  ? 1U : 0U); // Hood_Ajar (58|1)
    set_be_bits(out, 57, 1, (st.power_state != POWER_OFF && st.trunk_ajar) ? 1U : 0U); // Trunk_Ajar (57|1)
    set_be_bits(out,  0, 1, (st.power_state != POWER_OFF && st.trunk_ajar) ? 1U : 0U); // Tailgate/Trunk (0|1)
    set_be_bits(out, 56, 1, (st.power_state != POWER_OFF) ? 1U : 0U);                   // KeyInIgn
}

// 0x3B3: BodyInfo_3_FD1 (Ignition Status, Backlight, Dimming, Turn Signals, Handbrake)
static inline void build_c2_0x3b3(const C2SimState &st, uint32_t now_ms, uint8_t out[8]) {
    memset(out, 0, 8);
    const uint8_t ign  = (st.power_state == POWER_RUN) ? 4U : ((st.power_state == POWER_ACC) ? 2U : 1U);
    const uint8_t park = (st.power_state != POWER_OFF && (st.low_beam || st.drl_on)) ? 1U : 0U;
    const uint8_t dim  = (st.power_state != POWER_OFF) ? ((st.dimmer_lvl > 0 && st.dimmer_lvl < 19) ? st.dimmer_lvl : 18U) : 0U;
    const uint8_t lit  = (st.power_state != POWER_OFF) ? 5U : 0U;

    // Turn signal 375ms blink cadence (1.33 Hz)
    const bool blink_on = ((now_ms / 375U) % 2U) == 0;
    const bool left_on  = (st.power_state != POWER_OFF) && (st.left_turn  || st.hazard) && blink_on;
    const bool right_on = (st.power_state != POWER_OFF) && (st.right_turn || st.hazard) && blink_on;
    const uint8_t prk_on = (st.power_state != POWER_OFF && st.handbrake != 0U) ? 1U : 0U;

    set_be_bits(out,  7, 4, ign);
    set_be_bits(out,  3, 2, park);
    set_be_bits(out, 15, 2, (st.power_state != POWER_OFF) ? ((st.day_night_mode == 2U) ? 2U : 1U) : 0U); // Day/Night mode
    set_be_bits(out, 13, 2, 0U);
    set_be_bits(out, 11, 1, (st.power_state != POWER_OFF) ? 1U : 0U); // Key in ign
    set_be_bits(out, 23, 4, (st.day_night_mode == 2U) ? 8U : 0U);
    set_be_bits(out, 31, 8, dim);
    set_be_bits(out, 39, 4, 1U); // Standard key
    set_be_bits(out, 47, 8, lit);
    set_be_bits(out, 55, 1, prk_on);
    set_be_bits(out, 53, 4, 0U); // LifeCycMde_D_Actl = 0 (Normal)

    // Turn signals: TurnLghtLeftOn_B_Stat (54|1) + TurnLghtLeft_D_Rq (9|2: 2=On, 1=Off)
    set_be_bits(out, 54, 1, left_on ? 1U : 0U);
    set_be_bits(out,  9, 2, left_on ? 2U : 1U);
    set_be_bits(out, 35, 1, right_on ? 1U : 0U);
    set_be_bits(out, 34, 2, right_on ? 2U : 1U);

    // Door / Hood / Trunk Ajar sync on 0x3B3
    set_be_bits(out, 61, 1, (st.power_state != POWER_OFF && st.door_fl)    ? 1U : 0U);
    set_be_bits(out, 60, 1, (st.power_state != POWER_OFF && st.door_fr)    ? 1U : 0U);
    set_be_bits(out, 48, 1, (st.power_state != POWER_OFF && st.door_rl)    ? 1U : 0U);
    set_be_bits(out, 49, 1, (st.power_state != POWER_OFF && st.door_rr)    ? 1U : 0U);
    set_be_bits(out, 58, 1, (st.power_state != POWER_OFF && st.hood_ajar)  ? 1U : 0U);
    set_be_bits(out, 57, 1, (st.power_state != POWER_OFF && st.trunk_ajar) ? 1U : 0U);
    set_be_bits(out,  0, 1, (st.power_state != POWER_OFF && st.trunk_ajar) ? 1U : 0U);
    set_be_bits(out, 63, 2, right_on ? 2U : 1U);
    set_be_bits(out, 56, 1, (st.power_state != POWER_OFF && st.fog_front) ? 1U : 0U); // FogLghtFrontOn_B_Stat (56|1)
    set_be_bits(out,  1, 1, (st.power_state != POWER_OFF && st.fog_rear)  ? 1U : 0U); // FogLghtRearOn_B_Stat (1|1)

    // Doors / Hood / Trunk (Ford C2 DBC & ROM verified)
    set_be_bits(out, 61, 1, (st.power_state != POWER_OFF && st.door_fl)    ? 1U : 0U); // DrStatDrv_B_Actl (61|1)
    set_be_bits(out, 60, 1, (st.power_state != POWER_OFF && st.door_fr)    ? 1U : 0U); // DrStatPsngr_B_Actl (60|1)
    set_be_bits(out, 48, 1, (st.power_state != POWER_OFF && st.door_rl)    ? 1U : 0U); // DrStatRl_B_Actl (48|1)
    set_be_bits(out, 49, 1, (st.power_state != POWER_OFF && st.door_rr)    ? 1U : 0U); // DrStatRr_B_Actl (49|1)
    set_be_bits(out, 59, 1, (st.power_state != POWER_OFF && st.hood_ajar)  ? 1U : 0U); // DrStatHood_B_Actl (59|1)
    set_be_bits(out, 58, 1, 0U); // DrStatInnrTgate_B_Actl (58|1)
    set_be_bits(out, 57, 1, 0U);
    set_be_bits(out,  0, 1, (st.power_state != POWER_OFF && st.trunk_ajar) ? 1U : 0U); // DrStatTgate_B_Actl (0|1)
    set_be_bits(out, 10, 1, 0U); // BodySrvcRqd_B_Rq (Wrench Icon) = 0
}

// 0x3B4: Power Mode Qualifier (MUST be all zeros for cluster display active!)
static inline void build_c2_0x3b4(uint8_t out[8]) {
    memset(out, 0, 8);
}

// 0x077: EPAS_Info (10ms - Primary C2 Steering Assist Status & Column Torque for NV4T-14C026-AE)
// ROM-Verified Handle 0xAD (0x40003558 -> 0x400182B4, checked at 0x065F58 for Event 0x0088 "Steering Assist Fault"):
//   - UB_MASK = 70 00 00 00 00 81 41 00 (Bytes 0, 5, 6 AUTOSAR Update Bits)
//   - Byte 2 = 0x60 (PinionAngle_D_Qf = 3 = OK at 0x0A39F4)
//   - Byte 4 = 0x80 (SteeringColumnTorque = 0.0 Nm < 0xFE at 0x09BFEC)
//   - SteMdule_D_Stat = 0 (Normal), EPAS_Failure = 0 (No Fault), SapMsgTxt_D_Rq = 0 (No Message)
static inline void build_c2_0x077(uint8_t out[8]) {
    static const uint8_t f[8] = { 0x70, 0x00, 0x60, 0x00, 0x80, 0x81, 0x41, 0x00 };
    memcpy(out, f, 8);
}

// 0x07E: SteeringPinion_Data (Eliminates PSCM timeout & Steering Assist Fault)
static inline void build_c2_0x07e(C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    st.cnt_0x07e = (st.cnt_0x07e + 1U) & 0x0FU;
    set_be_bits(out,  7, 16, 32000U);
    set_be_bits(out, 23,  1, 1U);
    int32_t raw_angle = 16000 + (st.steer_deg_x10 / 1);
    if (raw_angle < 1000) raw_angle = 1000;
    if (raw_angle > 31000) raw_angle = 31000;
    set_be_bits(out, 22, 15, static_cast<uint16_t>(raw_angle));
    set_be_bits(out, 43,  2, 3U); // StePinCompAnEst_D_Qf = OK
    set_be_bits(out, 47,  4, st.cnt_0x07e);
    out[4] = ford_checksum_complement8(out, 8U, 4U);
}

// 0x085: BCM Key-In-Ignition / Passive Key Run Token (Karol Teensy reference: FRAME_085_KEYRUN)
static inline void build_c2_0x085(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    if (st.power_state == POWER_RUN) {
        out[0] = 0x42U; // Key In Run Mode (Karol tested)
    } else if (st.power_state == POWER_ACC) {
        out[0] = 0x22U; // Key In ACC Mode
    }
}

// 0x3CA: Lane / Chassis Assist Status (NV4T-14C026-AE Handle 0x3E UB_MASK = 2B 01 15 00 C0 00 00 00)
static inline void build_c2_0x3ca(uint8_t out[8]) {
    static const uint8_t f[8] = { 0x2B, 0x01, 0x15, 0x00, 0xC0, 0x00, 0x00, 0x00 };
    memcpy(out, f, 8);
}

// 0x3D0: C2 Cluster Theme & Assist Command (NV4T-14C026-AE Handle 0x3B UB_MASK = 01 0F 00 00 80 00 00 00)
static inline void build_c2_0x3d0(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    out[0] = 0x01U;
    out[1] = 0x0FU;
    out[2] = st.theme & 0x0FU;
    out[3] = 0x01U; // Active theme enable
    out[4] = 0x80U;
}

// 0x167: Powertrain Torque & Engine Running Status
static inline void build_c2_0x167(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    const uint8_t eng_on = (st.power_state == POWER_RUN) ? 1U : 0U;
    set_be_bits(out, 15, 16, 32768U); // PrplWhlTot2_Tq_Actl = 0 Nm
    set_be_bits(out, 25, 13, 4095U);  // PrplWhlRgenMn_Tq_Actl = 0 Nm
    set_be_bits(out, 42, 11, 500U);   // TrnAin_Tq_Actl = 0 Nm
    set_be_bits(out, 44,  2, 3U);     // TrnAinTq_D_Qf = OK
    set_be_bits(out,  7,  2, eng_on);
    set_be_bits(out,  5,  2, (st.power_state == POWER_RUN) ? 3U : 0U); // PwPckTq_D_Stat
}

// 0x204: EngVehicleSpThrottle (Tachometer & Accelerator Pedal)
static inline void build_c2_0x204(C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    st.cnt_0x204 = (st.cnt_0x204 + 1U) & 0x0FU;
    const uint16_t cur_rpm = (st.power_state == POWER_RUN) ? st.rpm : 0U;
    const uint8_t cur_pedal = (st.power_state == POWER_RUN) ? st.throttle_pct : 0U;

    set_be_bits(out,  7,  2, 3U); // OK
    set_be_bits(out,  5,  4, st.cnt_0x204);
    set_be_bits(out,  1, 10, static_cast<uint16_t>(cur_pedal * 10U));
    out[2] = 125U; // 0.0 %/ms
    set_be_bits(out, 31,  2, 3U); // OK
    const uint16_t rpm2 = cur_rpm / 2U;
    set_be_bits(out, 28, 13, (rpm2 < 8191U) ? rpm2 : 8191U);
    out[5] = ford_cs_0x204_aped(out);
    const uint32_t rpm_x4 = static_cast<uint32_t>(cur_rpm) * 4U;
    set_be_bits(out, 55, 16, (rpm_x4 < 65535U) ? static_cast<uint16_t>(rpm_x4) : 65535U);
}

// ============================================================================
// 20ms Tier Builders (0x202, 0x415, 0x082, 0x213, 0x262, 0x42D)
// ============================================================================

// 0x202: EngVehicleSpThrottle2 (Primary Powertrain Vehicle Speed)
static inline void build_c2_0x202(C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    st.cnt_0x202 = (st.cnt_0x202 + 1U) & 0x0FU;
    const uint16_t cur_spd = (st.power_state == POWER_RUN) ? st.speed_kph_x100 : 0U;
    set_be_bits(out,  4, 3, (st.gear == 0U) ? 3U : 1U); // gear_reverse_actl: 3=Active_confirmed, 1=Inactive_confirmed
    set_be_bits(out,  1, 2, 3U); // NoRequestPcmStartingMsgCtl
    set_be_bits(out, 22, 4, st.cnt_0x202);
    set_be_bits(out, 38, 2, 3U); // OK
    set_be_bits(out, 55, 16, cur_spd);
    out[1] = ford_cs_0x202_veh_v_eng(out);
}

// 0x415: BrakeSysFeatures (Secondary ABS/Cluster Speedometer)
static inline void build_c2_0x415(C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    st.cnt_0x415 = (st.cnt_0x415 + 1U) & 0x0FU;
    const uint16_t cur_spd = (st.power_state == POWER_RUN) ? st.speed_kph_x100 : 0U;
    set_be_bits(out,  7, 16, cur_spd);
    set_be_bits(out, 23,  2, 3U);
    set_be_bits(out, 21,  4, st.cnt_0x415);
    set_be_bits(out, 17,  2, 1U);
    out[3] = ford_cs_0x415_veh_v_brk(out);
    set_be_bits(out, 35, 12, 2048U); // 0.0 deg/s
    set_be_bits(out, 51, 12, 2048U);
    set_be_bits(out, 55,  4, 0U);
}

// 0x08B: CruiseCtrl_Strg_Data_FD1 (Adaptive Steering Status - Clears Adaptive Steering / Assist Fault)
static inline void build_c2_0x08b(uint8_t out[8]) {
    memset(out, 0, 8);
    set_be_bits(out, 31, 3, 0U); // ActvFrontSteMsgTxt_D_Rq = NoMessage (0)
    set_be_bits(out, 17, 2, 3U); // ActvFrontSteLck_D_Stat = Test_passed (3)
    set_be_bits(out, 28, 2, 1U); // SelDrvMdeAdptSte_D_Stat = Available (1)
    set_be_bits(out, 24, 1, 1U); // AfsPw_B_Rq = Yes (1)
}

// 0x213: EPB / Electronic Parking Brake Status
static inline void build_c2_0x213(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    const uint8_t prk_stat = (st.handbrake != 0U) ? 1U : 4U; // 1=Closed, 4=Open
    set_be_bits(out,  7, 16, 32768U);
    set_be_bits(out, 26,  3, prk_stat);
    set_be_bits(out, 28,  2, (st.speed_kph_x100 == 0U) ? 1U : 0U);
    set_be_bits(out, 30,  2, (st.handbrake != 0U) ? 1U : 0U); // Red lamp (PrkBrkRedLamp)
    set_be_bits(out, 38,  2, 0U);
    set_be_bits(out, 41, 10, 511U); // 0.0 m/s^2
}

// 0x262: AWD Wheel Torque (20ms, DLC=4: Independent 4-wheel bar graph FL, FR, RL, RR)
static inline void build_c2_0x262(const C2SimState &st, uint8_t out[4]) {
    memset(out, 0, 4);
    uint8_t fl, fr, rl, rr;
    if (!st.manual_override && (st.awd_wheel_pct[0] > 0U || st.awd_wheel_pct[1] > 0U || st.awd_wheel_pct[2] > 0U || st.awd_wheel_pct[3] > 0U)) {
        fl = st.awd_wheel_pct[0] & 0x7FU;
        fr = st.awd_wheel_pct[1] & 0x7FU;
        rl = st.awd_wheel_pct[2] & 0x7FU;
        rr = st.awd_wheel_pct[3] & 0x7FU;
    } else {
        fl = static_cast<uint8_t>((st.awd_rear_tq_nm / 12U) & 0x7FU);
        fr = fl;
        rl = static_cast<uint8_t>((st.awd_rear_tq_nm / 10U) & 0x7FU);
        rr = rl;
    }
    set_be_bits(out,  6, 7, fl);
    set_be_bits(out, 14, 7, fr);
    set_be_bits(out, 22, 7, rl);
    set_be_bits(out, 30, 7, rr);
}

// 0x42D: Steering / Powertrain Status (NV4T-14C026-AE Handle 0x1F [0x400036D0 -> 0x4001844C])
// CRITICAL: 0x0A494E unpacks (out[6] >> 1) & 0x7F into 6(0x4001844C), and 0x06586A requires it to be 0!
static inline void build_c2_0x42d(uint8_t out[8]) {
    memset(out, 0, 8);
}

// 0x230: TransGearData (20ms, Gear Lever Position & Transmission Oil Temp)
// Broadcast by the Gear Shift Module (GSM / Rotary Shifter).
// CRITICAL: Without 0x230 GearLvrPos_D_Actl matching 0x171, C2 clusters GREY OUT the PRNDL display!
static inline void build_c2_0x230(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    uint8_t lvr = 0U; // 0=Park
    if (st.gear == 0U) lvr = 1U;        // 1=Reverse
    else if (st.gear == 11U) lvr = 2U;  // 2=Neutral
    else if (st.gear == 15U) lvr = 0U;  // 0=Park
    else if (st.gear == 13U) lvr = 3U;  // 3=Drive
    else if (st.gear == 14U) lvr = 4U;  // 4=Sport
    else if (st.gear >= 1U && st.gear <= 10U) lvr = (st.theme == C2_THEME_SPORT) ? 4U : 3U;
    else lvr = (st.theme == C2_THEME_SPORT) ? 4U : 3U;

    set_be_bits(out,  8, 1, st.wrench_icon ? 1U : 0U); // TrnSrvcRqd_B_Rq (Wrench Icon)
    set_be_bits(out, 12, 4, lvr);  // GearLvrPos_D_Actl (12|4@0+: 0=Park, 1=Rev, 2=Neut, 3=Drv, 4=Sport)
    set_be_bits(out, 39, 8, 145U); // GboxOil_Te_Actl: 85 degC (85 + 60 = 145)
}

// 0x165: Cruise Control & Brake Pedal Status (20ms)
static inline void build_c2_0x165(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    set_be_bits(out,  5,  2, (st.brake_pct > 5U) ? 2U : 1U); // 2=Driver_Braking, 1=Not_Braking
    set_be_bits(out, 10,  3, 0U); // cc_stat = Off
    set_be_bits(out, 13,  3, 0U); // cc_mode = Off
    set_be_bits(out, 15,  2, 3U); // BPedDrvAppl_D_QF = OK
    set_be_bits(out, 23,  8, 0U); // cc_set_speed = 0
    out[4] |= 0x80U;              // NV4T-14C026-AE AUTOSAR Update Bit
}

// 0x186: ACC Propel & Brake Decel (20ms)
static inline void build_c2_0x186(uint8_t out[8]) {
    memset(out, 0, 8);
    set_be_bits(out,  4, 13, 5128U); // AccBrkTot_A_Rq = 0.0 m/s^2 (scale 0.0039, off -20.0)
    set_be_bits(out, 17, 10, 500U);  // AccPrpl_A_Pred = 0.0 m/s^2 (scale 0.01, off -5.0)
    set_be_bits(out, 49, 10, 500U);  // AccPrpl_A_Rq   = 0.0 m/s^2
}

// 0x187: Collision Mitigation Brake Decel (20ms)
static inline void build_c2_0x187(uint8_t cnt, uint8_t out[8]) {
    memset(out, 0, 8);
    set_be_bits(out, 12, 13, 5128U); // CmbbBrkDecel_A_Rq = 0.0 m/s^2
    set_be_bits(out, 47,  4, cnt & 0x0FU);
    out[0] = ford_checksum_complement8(out, 8U, 0U); // 7|8 CmbbBrkDecel_No_Cs
}

// ============================================================================
// 30ms Tier Builders (0x171, 0x3CC)
// ============================================================================

// 0x171: TrnIpcDsply (Transmission Gear & PRNDMS Mode - NV4T-14C026-AE Handle 0x9D @ 0x09C820 & 0x05B8C6)
// Motorola Big-Endian (ROM-verified):
//   - Byte 0 bits 7:4 ( 7|4@0+): TrnIpcDsplyGear_D_Actl (0..9 = Gears 1..10 [gear - 1], 10 = Blank; MUST be <= 10!)
//   - Byte 0 bits 3:2 ( 3|2@0+): TrnIpcDsplyMde_D_Stat (1=On, solid illuminated highlight!)
//   - Byte 0 bits 1:0 ( 1|2@0+): TrnIpcDsplyGear_D_Stat (0=Drive gear 1..10, 1=Manual gear M1..M10, 2=Off; MUST be <= 2!)
//   - Byte 1 bits 7:5 (15|3@0+): TrnIpcDsplyMde_D_Actl (0=P, 1=R, 2=N, 3=D, 4=S, 5=M)
//   - Byte 2 bits 7:4 (23|4@0+): TrnIpcDsplyRng_D_Actl (MUST be <= 10, e.g., 0! Sending 15 fails 0x09C8C6 and drops frame!)
static inline void build_c2_0x171(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    uint8_t mode = 0U; // 0='P'
    uint8_t gear_idx = 10U; // 10 = Blank (passes <= 10 at 0x09C88E, blanks digit > 9 at 0x05B8D2)
    uint8_t gear_stat = 2U; // 2 = Off

    if (st.power_state == POWER_OFF) {
        set_be_bits(out, 15, 3, 0U);  // 'P'
        set_be_bits(out,  3, 2, 0U);  // Stat = Off
        set_be_bits(out,  7, 4, 10U); // Blank (<= 10)
        set_be_bits(out,  1, 2, 2U);  // Stat = Off
        set_be_bits(out, 23, 4, 0U);  // Valid range <= 10
        return;
    }

    if (st.gear == 0U) {
        mode = 1U; // 'R'
        gear_idx = 10U; // Blank digit
        gear_stat = 2U; // Off
    } else if (st.gear == 11U) {
        mode = 2U; // 'N'
        gear_idx = 10U;
        gear_stat = 2U;
    } else if (st.gear == 15U) {
        mode = 0U; // 'P'
        gear_idx = 10U;
        gear_stat = 2U;
    } else if (st.gear == 13U) {
        mode = 3U; // 'D'
        gear_idx = 10U; // Blank gear number
        gear_stat = 2U;
    } else if (st.gear == 14U) {
        mode = 4U; // 'S'
        gear_idx = 10U; // Blank gear number
        gear_stat = 2U;
    } else if (st.gear >= 1U && st.gear <= 10U) {
        // Forward driving gear (1..10)
        // Must match 0x230 GSM Shifter (3=Drive, 4=Sport) to prevent PRNDM flashing/mismatch!
        mode = (st.theme == C2_THEME_SPORT) ? 4U : 3U;
        gear_idx = static_cast<uint8_t>(st.gear); // ROM 1-indexed: 1 = 1st (M1), 2 = 2nd (M2), ..., 10 = 10th (M10)!
        gear_stat = 1U; // 1 = Active gear indicator (M1..M10)
    } else {
        mode = (st.theme == C2_THEME_SPORT) ? 4U : 3U;
        gear_idx = 10U;
        gear_stat = 2U;
    }

    set_be_bits(out, 15, 3, mode);
    set_be_bits(out,  3, 2, 1U);        // CRITICAL: Stat = 1 (On, Solid illuminated indicator!)
    set_be_bits(out,  7, 4, gear_idx);  // 0..9 = Gear 1..10, 10 = Blank
    set_be_bits(out,  1, 2, gear_stat); // 0 = Drive gear, 1 = Sport/Manual gear, 2 = Off
    set_be_bits(out, 23, 4, 0U);        // CRITICAL: Must be <= 10 (0) so 0x09C8C6 sets valid bit 0x16!
}

// 0x3CC: Lane Centering Assist & Hands-On Confidence (30ms)
static inline void build_c2_0x3cc(uint8_t cnt, uint8_t out[8]) {
    memset(out, 0, 8);
    set_be_bits(out,  7, 1, 0U);   // LaHandsOff_B_Actl: 0 = Hands_On
    set_be_bits(out,  6, 1, 0U);   // LaActDeny_B_Actl: 0 = LA_Not_Denied
    set_be_bits(out,  5, 2, 3U);   // LaActAvail_D_Actl: 3 = LKA_LCA_LDW_Avail
    set_be_bits(out,  3, 1, 1U);   // TjaHandsOnCnfdnc_B_Est: 1 = High_Confidence
    set_be_bits(out, 18, 3, 1U);   // LatCtlSte_D_Stat: 1 = Available
    set_be_bits(out, 31, 8, 128U); // TrlrAn_An_TrgtCalc = 0 deg (off -128)
    set_be_bits(out, 39, 2, 2U);   // LatCtlCpblty_D_Stat: 2 = ExtendedModeAvailable
    set_be_bits(out, 37, 4, cnt & 0x0FU);
    out[5] = ford_checksum_complement8(out, 8U, 5U);
}

// ============================================================================
// 50ms Tier Builders (0x081, 0x083, 0x3D7)
// ============================================================================

static inline bool c2_btn_pulse_active(uint32_t until_ms, uint32_t now_ms) {
    return (until_ms != 0U) && (static_cast<int32_t>(until_ms - now_ms) > 0);
}

static inline bool c2_any_steer_btn_active(const C2SimState &st, uint32_t now_ms) {
    return st.btn_up_held    || c2_btn_pulse_active(st.btn_up_until_ms, now_ms)    ||
           st.btn_down_held  || c2_btn_pulse_active(st.btn_down_until_ms, now_ms)  ||
           st.btn_left_held  || c2_btn_pulse_active(st.btn_left_until_ms, now_ms)  ||
           st.btn_right_held || c2_btn_pulse_active(st.btn_right_until_ms, now_ms) ||
           st.btn_ok_held    || c2_btn_pulse_active(st.btn_ok_until_ms, now_ms)    ||
           st.btn_back_held  || c2_btn_pulse_active(st.btn_back_until_ms, now_ms)  ||
           st.btn_menu_held  || c2_btn_pulse_active(st.btn_menu_until_ms, now_ms)  ||
           st.btn_view_held  || c2_btn_pulse_active(st.btn_view_until_ms, now_ms);
}

// 0x081 & 0x082: SteeringWheelButtons (C2 12.3" Escape/Kuga Menu Navigation)
// ROM-Verified NV4T-14C026-AE Hardware Mailbox 35 (0x082 -> 0x40003840, unpacked at 0x0A604E..0x0A60C6)
// and Ford C2 DBC (0x081):
//   - Byte 0 bit 0 (0x01, 0|1): Down (0x0A604E)
//   - Byte 0 bit 1 (0x02, 1|1): Left (0x0A605E)
//   - Byte 0 bit 2 (0x04, 2|1): Right (0x0A606E)
//   - Byte 0 bit 3 (0x08, 3|1): Up (0x0A607E)
//   - Byte 0 bit 4 (0x10, 4|1): OK (0x0A608E)
//   - Byte 1 bit 6 (0x40, 14|1): Back (0x0A60BA)
//   - Byte 2 bit 2 (0x04, 18|1) & bit 7 (0x80, 23|1): Info / View (0x0A60A2)
//   - Byte 2 bit 6 (0x40, 22|1): Menu (0x0A60AE)
static inline void build_c2_0x081(const C2SimState &st, uint32_t now_ms, uint8_t out[8]) {
    memset(out, 0, 8);
    const bool down_on  = st.btn_down_held  || c2_btn_pulse_active(st.btn_down_until_ms, now_ms);
    const bool up_on    = st.btn_up_held    || c2_btn_pulse_active(st.btn_up_until_ms, now_ms);
    const bool left_on  = st.btn_left_held  || c2_btn_pulse_active(st.btn_left_until_ms, now_ms);
    const bool right_on = st.btn_right_held || c2_btn_pulse_active(st.btn_right_until_ms, now_ms);
    const bool ok_on    = st.btn_ok_held    || c2_btn_pulse_active(st.btn_ok_until_ms, now_ms);
    const bool back_on  = st.btn_back_held  || c2_btn_pulse_active(st.btn_back_until_ms, now_ms);
    const bool menu_on  = st.btn_menu_held  || c2_btn_pulse_active(st.btn_menu_until_ms, now_ms);
    const bool view_on  = st.btn_view_held  || c2_btn_pulse_active(st.btn_view_until_ms, now_ms);

    if (down_on)  { out[0] |= 0x01U; } // SteWhlSwtchDown_B_Stat (0|1)
    if (left_on)  { out[0] |= 0x02U; } // SteWhlSwtchLeft_B_Stat (1|1)
    if (right_on) { out[0] |= 0x04U; } // SteWhlSwtchRght_B_Stat (2|1)
    if (up_on)    { out[0] |= 0x08U; } // SteWhlSwtchUp_B_Stat (3|1)
    if (ok_on)    { out[0] |= 0x10U; } // SteWhlSwtchOk_B_Stat (4|1)
    if (back_on)  { out[1] |= 0x40U; } // SteWhlSwtchBack_B_Stat (14|1)
    if (menu_on)  { out[2] |= 0x40U; } // SteWhlSwtchMenu_B_Stat (22|1)
    if (view_on)  { out[2] |= 0x84U; } // SteWhlSwtchInfo/View_B_Stat (18|1 in NV4T-14C026-AE + 23|1)
}

// 0x083: Headlamp Stalk & High Beam
static inline void build_c2_0x083(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    const uint8_t hi = st.high_beam ? 2U : 0U;
    set_be_bits(out,  7, 2, hi);
    set_be_bits(out, 36, 2, hi);
    set_be_bits(out, 34, 1, st.high_beam ? 1U : 0U);
    set_be_bits(out, 43, 3, st.high_beam ? 2U : 1U);
    const uint8_t turn_sw = (st.left_turn && !st.right_turn) ? 1U :
                            (st.right_turn && !st.left_turn) ? 2U : 0U;
    set_be_bits(out,  5, 2, turn_sw);
    set_be_bits(out, 39, 2, turn_sw);
    set_be_bits(out, 15, 3, (st.day_night_mode == 2U) ? 0U : 1U);
}

// 0x3D7: Evasive Steering Assist (ESA) - Prevents QNX HMI ESA Error
static inline void build_c2_0x3d7(uint8_t out[8]) {
    memset(out, 0, 8);
    set_be_bits(out,  7, 10, 1022U);
    set_be_bits(out, 13,  4, 0U);
    set_be_bits(out,  9,  2, 0U);
    set_be_bits(out, 23,  9, 510U);
    set_be_bits(out, 30,  7, 126U);
    set_be_bits(out, 39, 10, 1022U);
    set_be_bits(out, 45,  9, 510U);
    set_be_bits(out, 52,  2, 2U); // EsaEnbl_D2_Rq = 2 (Enabled)
}

// ============================================================================
// 100ms Tier Builders (0x38A, 0x3C3, 0x156, 0x242, 0x261, 0x263, 0x416,
//                      0x420, 0x424, 0x43E, 0x44E, 0x4A2)
// ============================================================================

static inline void build_c2_0x38a(uint8_t out[8]) {
    memset(out, 0, 8);
}

// 0x38D: Body_Info_6_FD1 (PATS Key Count & Steering Column Lock Status - Eliminates "See Manual")
static inline void build_c2_0x38d(uint8_t out[8]) {
    memset(out, 0, 8);
    out[0] = 0x10U; // KeyAdmnTot_No_Cnt = 1 (7|4 = 1), KeyMykeyTot_No_Cnt = 0 (3|4 = 0)
    out[7] = 0x08U; // NV4T-14C026-AE AUTOSAR Update Bit
}

// 0x43D: Low_Voltage_Power_Data_FD1 (12V DC/DC System Normal - Eliminates "See Manual")
static inline void build_c2_0x43d(uint8_t out[8]) {
    memset(out, 0, 8); // All zeros = no faults, normal low voltage power
}

// 0x3C3: Exterior Lamps & CRITICAL Master Backlight / Graphics Power Enable
static inline void build_c2_0x3c3(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    const uint8_t hl_sw = (st.power_state != POWER_OFF && st.low_beam) ? 2U : 0U;
    set_be_bits(out,  1, 1, (st.power_state != POWER_OFF && st.high_beam) ? 1U : 0U);
    set_be_bits(out,  2, 1, (st.power_state != POWER_OFF && st.low_beam)  ? 1U : 0U);
    set_be_bits(out,  3, 1, (st.power_state != POWER_OFF && st.low_beam)  ? 1U : 0U);
    set_be_bits(out,  4, 1, (st.power_state != POWER_OFF && st.low_beam)  ? 1U : 0U);
    set_be_bits(out,  5, 1, (st.power_state != POWER_OFF && st.drl_on)    ? 1U : 0U); // DRL
    set_be_bits(out,  8, 1, (st.power_state != POWER_OFF && st.brake_pct > 5U) ? 1U : 0U);
    set_be_bits(out, 13, 2, (st.power_state != POWER_OFF && st.low_beam) ? 2U : 0U); // PrkLght_D_Stat
    set_be_bits(out, 15, 2, hl_sw); // HeadLghtSwtch_D_Stat: 2 = Headlamps On, 0 = Off
    set_be_bits(out, 20, 1, (st.power_state != POWER_OFF && st.handbrake != 0U) ? 1U : 0U); // BrkWarnInd_B_Rq (Park Brake Red Lamp)
    set_be_bits(out, 29, 1, 0U); // HeadLghtOnWarn_B_Actl = 0 (Prevents Headlamp-On Warning Chime on OFF!)
    set_be_bits(out, 31, 2, 0U); // Brake fluid normal

    // CRITICAL: Master graphics & backlight subsystem power enable bits (proven by ROM teardown)
    if (st.power_state != POWER_OFF) {
        out[4] |= 0x07U;
        out[6] |= 0xE0U;
    }
}

// 0x156: Engine Temperatures (Coolant & Oil)
static inline void build_c2_0x156(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    const uint8_t clnt = (st.coolant_temp_c > 0) ? static_cast<uint8_t>(st.coolant_temp_c + 60U) : 150U; // 90 C default
    set_be_bits(out,  7, 8, clnt);
    set_be_bits(out, 15, 8, static_cast<uint8_t>(clnt + 5U));
    set_be_bits(out, 33, 2, 3U); // OK
}

// 0x242: Battery Voltage (14.0V)
static inline void build_c2_0x242(uint8_t out[8]) {
    memset(out, 0, 8);
    set_be_bits(out, 21, 14, 8192U); // 0.0 A
    set_be_bits(out, 39,  8, 224U);  // 14.0 V
    out[2] |= 0x80U;                 // NV4T-14C026-AE AUTOSAR Update Bit
}

// 0x261: AWD System Status
static inline void build_c2_0x261(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    const uint16_t tq = (st.awd_rear_tq_nm < 4095U) ? st.awd_rear_tq_nm : 4095U;
    set_be_bits(out, 27, 12, (st.power_state == POWER_RUN) ? tq : 0U);
    set_be_bits(out, 44,  1, 0U); // No fault
    set_be_bits(out, 63,  5, 0U); // Normal
}

// 0x263: AWD Lock Torque Request
static inline void build_c2_0x263(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    set_be_bits(out,  0,  1, st.wrench_icon ? 1U : 0U); // AwdSrvcRqd_B_Rq (Wrench Icon)
    set_be_bits(out,  7,  3, 1U); // AWD Auto
    const uint16_t rear_tq = (st.awd_rear_tq_nm < 4095U) ? st.awd_rear_tq_nm : 4095U;
    const uint16_t front_tq = (!st.manual_override && st.awd_front_tq_nm > 0U)
                              ? ((st.awd_front_tq_nm < 4095U) ? st.awd_front_tq_nm : 4095U)
                              : rear_tq;
    set_be_bits(out, 15, 12, (st.power_state == POWER_RUN) ? front_tq : 0U);
    set_be_bits(out, 27,  2, 1U); // Active
    set_be_bits(out, 47, 13, 1250U + ((st.power_state == POWER_RUN) ? rear_tq : 0U));
}

// 0x416: ABS / Stability / TC Status
static inline void build_c2_0x416(C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    st.cnt_0x416 = (st.cnt_0x416 + 1U) & 0x0FU;
    set_be_bits(out,  7, 2, (st.brake_pct > 0) ? 2U : 1U); // 1=Not braking, 2=Braking
    set_be_bits(out,  5, 1, st.abs_icon ? 1U : 0U);        // ABS fault
    set_be_bits(out,  4, 1, st.esc_icon ? 0U : 1U);        // StabCtl available
    set_be_bits(out,  3, 4, st.cnt_0x416);                 // Rolling counter
    set_be_bits(out, 15, 1, st.esc_icon ? 1U : 0U);        // TC active
    set_be_bits(out, 31, 3, 1U);                           // HDC off
    const uint8_t esc_lamp = (st.esc_icon || st.esc_off_icon) ? 1U : 0U;
    set_be_bits(out, 44, 2, st.esc_off_icon ? 2U : 0U);    // DrvSlipCtlMde_D_Ind: 2=App_Specific_Off_Mode_2 (Solid ESC OFF Lamp!)
    set_be_bits(out, 42, 2, esc_lamp);                     // DrvSlipCtlLamp_D_Rq: 1=On (Solid yellow traction slip lamp)
    set_be_bits(out, 55, 2, st.abs_icon ? 2U : 0U);        // ABS warning lamp: 2=On
}

// 0x420: SelectDriveModeData (Master C2 3D Drive Mode Coordinator)
static inline void build_c2_0x420(C2SimState &st, uint32_t now_ms, uint8_t out[8]) {
    memset(out, 0, 8);
    st.cnt_0x420 = (st.cnt_0x420 + 1U) & 0x0FU;

    // Enable 5-mode carousel slots
    set_be_bits(out, 24, 1, 1U); // Pos01
    set_be_bits(out, 32, 1, 1U); // Pos02
    set_be_bits(out, 47, 1, 1U); // Pos03
    set_be_bits(out, 46, 1, 1U); // Pos04
    set_be_bits(out, 45, 1, 1U); // Pos05

    const uint8_t mode_idx = (st.theme < C2_THEME_COUNT) ? st.theme : 0U;
    const C2DriveModeSpec &spec = C2_DRIVE_MODE_TABLE[mode_idx];
    const bool popup_active = (now_ms - st.last_theme_change_ms) < 1800U;

    set_be_bits(out, 53, 5, spec.d2_mode);
    set_be_bits(out, 63, 5, spec.d2_mode);
    set_be_bits(out, 31, 5, spec.pt_rq);
    set_be_bits(out, 26, 2, 1U); // Normal / Available
    set_be_bits(out, 19, 4, popup_active ? 1U : 0U);
}

// 0x424: Fuel Level & Range DTE (PCM Powertrain Data 4 - Eliminates "Fuel Level Low 00km Fault")
static inline void build_c2_0x424(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    set_be_bits(out, 15,  9, 115U); // Rear diff oil 75 C (115 - 40 = 75 C)
    set_be_bits(out, 19,  3, 0U);   // FuelLvlWarn_D_ActlEng = 0 (OK - No Low Fuel Warning!)
    set_be_bits(out, 25,  2, 1U);   // SelDrvMdePt_D_Stat = 1 (Available)
    // FuelRange_L_DsplyEng (39|14@0+): 0.1 km/bit -> 4875 = 487.5 km (~303 miles)
    const uint8_t pct = (st.fuel_pct > 0) ? st.fuel_pct : 75U;
    const uint16_t dte_raw = static_cast<uint16_t>(pct * 65U);
    set_be_bits(out, 39, 14, (dte_raw > 0U) ? dte_raw : 4875U);
    // FuelLvl_Pc_DsplyEng (41|10@0+): (pct + 5.217408) / 0.108696 -> 75% = 738
    const uint16_t fuel_raw = static_cast<uint16_t>((pct + 5.217408f) / 0.108696f);
    set_be_bits(out, 41, 10, fuel_raw);
}

// 0x434: Cluster_Info_3_FD1 (Fuel Level % Display, Passive/Active Senders, Low Fuel Warning)
static inline void build_c2_0x434(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    const uint8_t pct = (st.fuel_pct > 0) ? st.fuel_pct : 75U;
    const uint16_t fuel_raw = static_cast<uint16_t>((pct + 5.217408f) / 0.108696f);
    set_be_bits(out,  1, 10, fuel_raw); // FuelLvl_Pc_Dsply (1|10@0+)
    set_be_bits(out, 17, 10, fuel_raw); // FuelLvlPssv (17|10@0+)
    set_be_bits(out, 49, 10, fuel_raw); // FuelLvlActv (49|10@0+)
    set_be_bits(out, 51,  2, 0U);       // FuelLvlWarn = 0 (No Warning)
}

// 0x43E: Manifold Boost Pressure (Drives native C2 digital boost gauge!)
static inline void build_c2_0x43e(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    set_be_bits(out, 15, 8, 136U); // 14.0V
    uint32_t map_raw = 3081U; // 0.0 PSI default
    if (st.power_state == POWER_RUN) {
        map_raw = static_cast<uint32_t>(st.boost_kpa_x10) + 2068U;
    }
    const uint16_t clamped = (map_raw < 8191U) ? static_cast<uint16_t>(map_raw) : 8191U;
    set_be_bits(out, 47, 13, clamped);
    set_be_bits(out, 34,  2, 3U);
    out[4] |= 0x08U; // NV4T-14C026-AE AUTOSAR Update Bit
}

// 0x44E: SelectDriveModeData2 (12-slot Drive Mode Carousel Table)
static inline void build_c2_0x44e(uint8_t out[8]) {
    memset(out, 0xFF, 8);
    set_be_bits(out,  7, 5, 0U);  // Pos01 = Normal (0)
    set_be_bits(out,  2, 5, 2U);  // Pos02 = Sport (2)
    set_be_bits(out, 13, 5, 1U);  // Pos03 = Eco (1)
    set_be_bits(out, 23, 5, 3U);  // Pos04 = Slippery (3)
    set_be_bits(out, 18, 5, 4U);  // Pos05 = Deep Snow / Sand (4)
    set_be_bits(out, 29, 5, 31U); // Pos06 = Empty
    set_be_bits(out, 39, 5, 31U); // Pos07 = Empty
    set_be_bits(out, 61, 5, 31U); // Pos08 = Empty
    set_be_bits(out, 50, 5, 31U); // Pos09 = Empty
    set_be_bits(out, 55, 5, 31U); // Pos10 = Empty
    set_be_bits(out, 45, 5, 31U); // Pos11 = Empty
    set_be_bits(out, 34, 5, 31U); // Pos12 = Empty
}

// 0x4A2: DiffSysFeatures (Rear Differential Lock Torque & Drive Mode Awd2)
static inline void build_c2_0x4a2(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    const uint16_t tq = (st.awd_rear_tq_nm < 4095U) ? st.awd_rear_tq_nm : 4095U;
    set_be_bits(out,  7, 12, (st.power_state == POWER_RUN) ? tq : 0U);
    const uint8_t mode_idx = (st.theme < C2_THEME_COUNT) ? st.theme : 0U;
    set_be_bits(out, 31,  5, C2_DRIVE_MODE_TABLE[mode_idx].awd_rq);
}

// 0x178: ClimateControl / Engine Heat / Baro / Ambient Temp
// ROM-Verified Handle 0x5B AUTOSAR Update Bit Mask: 14 20 00 FF FF 08 00 00
static inline void build_c2_0x178(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    set_be_bits(out,  1, 10, 280U); // HvacHtrCore2_Te_Actl = 20 degC
    set_be_bits(out, 17, 10, 512U); // EngAout_Aa_Actl = 0.0 rpm/ms
    set_be_bits(out, 35,  2, 3U);   // amb_temp_qf = OK
    const int16_t amb = st.ambient_temp_c;
    const uint16_t raw_amb = static_cast<uint16_t>((amb + 128) * 4);
    set_be_bits(out, 33, 10, raw_amb); // AirAmb_Te_Actl
    set_be_bits(out, 49, 10, raw_amb); // AirAmb_Te_ActlFilt
    set_be_bits(out, 55,  6, 51U);     // 1010 mbar baro
}

// 0x179: Engine Oil Life & Maintenance
static inline void build_c2_0x179(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    set_be_bits(out, 19,  1, st.wrench_icon ? 1U : 0U); // EngSrvcRqd_B_Rq (Wrench Icon)
    set_be_bits(out, 39,  7, st.oil_life_pct);          // Oil life %
    set_be_bits(out, 47,  8, 0U);
    set_be_bits(out, 49, 10, 0U);                       // Fuel flow
}

// 0x18A: Forward Collision Warning & ACC3
static inline void build_c2_0x18a(uint8_t cnt, uint8_t out[8]) {
    memset(out, 0, 8);
    set_be_bits(out,  4, 4, cnt & 0x0FU);
    out[7] = ford_checksum_complement8(out, 8, 7);
}

// 0x345: CCD Suspension Mode (Clears "drive mode selection reduced" fault!)
static inline void build_c2_0x345(uint8_t out[8]) {
    memset(out, 0, 8);
    set_be_bits(out, 20, 2, 1U); // SelDrvMdeSusp_D_Stat = Available
    set_be_bits(out, 24, 1, 0U); // Ccd_B_Falt = No Fault
    out[2] |= 0x08U;             // NV4T-14C026-AE AUTOSAR Update Bit
}

// 0x3A6: Blind Spot Information System Left (Normal / No Alert)
static inline void build_c2_0x3a6(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    const uint8_t op = st.blis_icon ? 0U : 2U; // 2=On/Normal (NO telltale!), 0=Off/Fault
    set_be_bits(out,  8, 1, st.blis_icon ? 1U : 0U); // CtaLeft_B_Alrt
    set_be_bits(out, 10, 2, st.blis_icon ? 1U : 0U); // SodLeft_D_Alrt
    set_be_bits(out, 15, 3, op);                     // SodLeft_D_Stat (2=On/Normal)
    set_be_bits(out, 18, 3, op);                     // CtaLeft_D_Stat (2=On/Normal)
}

// 0x3A7: Blind Spot Information System Right (Normal / No Alert)
static inline void build_c2_0x3a7(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    const uint8_t op = st.blis_icon ? 0U : 2U; // 2=On/Normal (NO telltale!), 0=Off/Fault
    set_be_bits(out,  8, 1, st.blis_icon ? 1U : 0U); // CtaRight_B_Alrt
    set_be_bits(out, 10, 2, st.blis_icon ? 1U : 0U); // SodRight_D_Alrt
    set_be_bits(out, 15, 3, op);                     // SodRight_D_Stat (2=On/Normal)
    set_be_bits(out, 18, 3, op);                     // CtaRight_D_Stat (2=On/Normal)
}

// 0x3B5: Tire Pressure Monitoring System (TPMS)
static inline void build_c2_0x3b5(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    const uint16_t p = (st.tpms_kpa > 0) ? st.tpms_kpa : 234U; // ~34 psi default (234 kPa)
    set_be_bits(out,  7, 16, p); // LF kPa (Bytes 0..1)
    set_be_bits(out, 23, 16, p); // RF kPa (Bytes 2..3)
    set_be_bits(out, 39, 16, p); // RR kPa (Bytes 4..5)
    set_be_bits(out, 55, 16, p); // LR kPa (Bytes 6..7)
}

// 0x3D8: IPMA Lane Centering, Camera Calibration & Driver Fatigue Status (Karol Teensy reference)
static inline void build_c2_0x3d8(uint8_t out[8]) {
    memset(out, 0, 8);
    out[5] = 0x14U; // Camera calibrated & glass clear (prevents front camera malfunction popup)
    out[6] = 0x30U;
    set_be_bits(out, 50, 2, 3U);  // LaHandsOff = Suppressed (no keep hands on wheel popup!)
    set_be_bits(out, 55, 5, 30U); // LaActvStats = LA_Off
}

// 0x421: Powertrain Diagnostics & Lamp Management
static inline void build_c2_0x421(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    set_be_bits(out,  3, 2, st.mil_icon ? 1U : 0U);      // ECMMILRequest (Check Engine: 1=On)
    set_be_bits(out, 18, 1, st.oil_warn_icon ? 1U : 0U); // OilPressureWarning (Low Oil Lamp: 1=On)
}

// 0x42F: Clutch & Accelerator Pedal Rate / Idle RPM
static inline void build_c2_0x42f(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    set_be_bits(out,  7,  8, 125U); // CluPdl_PcRate_Actl = 0.0 %/ms
    set_be_bits(out, 11,  2, 3U);   // CluPdlPosPcMeas_D_Qf = OK
    set_be_bits(out, 31, 11, 375U); // EngAoutIdl_N_Ntrl = 750 RPM
    const uint16_t cur_rpm = (st.power_state == POWER_RUN) ? st.rpm : 0U;
    set_be_bits(out, 52, 13, cur_rpm / 2U); // EngAout_N_Dsply (2.0 RPM/bit)
}

// 0x46A: Chassis Features (DLC=6)
static inline void build_c2_0x46a(uint8_t out[6]) {
    memset(out, 0, 6);
}

// 0x422: ListBrowser / Infotainment Menu Status (DLC=8)
// QNX HMI RDAP handshake:
// byte 0: Bit 7=Active (0x80), Bit 6=Refresh Complete (0x40), Bit 5=Audio Active (0x20) -> 0xE0
// byte 1: Bits 7..5=2 (Audio Source, 0x40), Bit 4=1 (Refresh Complete, 0x10), Bit 0=1 -> 0x51
// byte 2: Selected source index / item = 1
// byte 3: ParentListID (0x45 for Entertainment / Audio source list)
// byte 4: Total entries = 1 (item 1 available)
// byte 5: Active List ID = 1
static inline void build_c2_0x422(uint8_t out[8], uint8_t parent_list_id = 0x45U) {
    memset(out, 0, 8);
    out[0] = 0xE0U; // Active | Refresh Complete | Audio Active
    out[1] = 0x51U; // Audio Source | Refresh Done | Valid
    out[2] = 0x01U; // Selected source index = 1
    out[3] = parent_list_id; // ParentListID (0x45)
    out[4] = 0x01U; // Total entries = 1
    out[5] = 0x01U; // Active List ID = 1
    out[6] = 0x00U;
    out[7] = 0x00U;
}

// 0x3F1: APIM_Send_Signals1_FD1 (Track Number & Media Status, DLC=8)
static inline void build_c2_0x3f1(uint8_t out[8]) {
    memset(out, 0, 8);
    out[0] = 0x00;
    out[1] = 0x00;
    out[2] = 0x00;
    out[3] = 0x01; // APIM_ActiveTrackNum_St = 1
    out[4] = 0x00;
    out[5] = 0x01; // APIM_NumberofTracks_St = 1
}

// ============================================================================
// 200ms Tier Builders (0x04C)
// ============================================================================

// 0x04C: Restraints / RCM (Airbag telltale OFF, Seatbelts buckled)
static inline void build_c2_0x04c(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    set_be_bits(out,  7, 2, st.airbag_icon ? 1U : 0U);   // RILReq: 1=On (Airbag telltale solid ON), 0=Off
    set_be_bits(out,  5, 2, 2U);                         // Passenger seat empty
    set_be_bits(out, 15, 2, st.seatbelt_warn ? 0U : 1U); // FirstRowBuckleDriver: 1=Belted, 0=Unbelted (Triggers Seatbelt Warning!)
    set_be_bits(out, 13, 2, st.seatbelt_warn ? 0U : 1U); // Passenger buckle: 1=Belted, 0=Unbelted
    set_be_bits(out, 31, 2, 1U);                         // Restraints deactivation ind
    set_be_bits(out, 11, 2, 1U);                         // Rear left buckled
    set_be_bits(out,  9, 2, 1U);                         // Rear mid buckled
    set_be_bits(out, 23, 2, 1U);                         // Rear right buckled
    set_be_bits(out, 28, 2, 1U);
}

// ============================================================================
// 1000ms Tier Builders (0x41E)
// ============================================================================

// 0x41E: BrakeSysFeatures_3 (Chassis Drive Mode Handshake)
static inline void build_c2_0x41e(const C2SimState &st, uint8_t out[8]) {
    memset(out, 0, 8);
    const uint8_t mode_idx = (st.theme < C2_THEME_COUNT) ? st.theme : 0U;
    const C2DriveModeSpec &spec = C2_DRIVE_MODE_TABLE[mode_idx];
    set_be_bits(out, 39, 5, spec.chassis_rq);
    set_be_bits(out, 45, 5, spec.chassis_rq);
    set_be_bits(out, 29, 5, spec.awd_rq);
}
