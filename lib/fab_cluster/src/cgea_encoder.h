// CGEA 1.3 / CGEA 1.2 instrument-cluster frame encoder.
//
// Drives the older Ford/Lincoln digital and hybrid-digital clusters -- 2013-2020
// Fusion / Fusion Sport, MKZ, MKC, Edge, Explorer, and the Mondeo/MKZ "10849"
// digital-cluster retrofit units -- from the shared C2SimState. These clusters
// sit on HS1-CAN (OBD pins 6/14, 500 kbit/s) and read the standard CGEA
// powertrain/body broadcast set rather than the FNV C2 drive-mode frames.
//
// Signal positions and scalings are taken from a Ford CGEA powertrain DBC
// (Motorola big-endian, @0+). They are a strong, verified-against-DBC starting
// point; a few enum mappings (PRNDL, ignition) vary by model year and are marked
// for bench confirmation. Reuses the same C2SimState so one state object feeds
// either cluster profile.
#pragma once
#include "c2_encoder.h"        // C2SimState, C2PowerState, set_be_bits
#include "ford_can_bitpack.h"

// --- gauge frames -----------------------------------------------------------

// 0x201 EngVehicleSpThrottle_CG1: engine RPM, vehicle speed, accelerator pedal.
// This is the primary gauge frame for the analog-style and digital clusters.
static inline void build_cgea_0x201(const C2SimState& st, uint8_t out[8]) {
  memset(out, 0, 8);
  const bool run = (st.power_state == POWER_RUN);
  set_be_bits(out, 7, 13, run ? (st.rpm / 2U) : 0U);            // EngAout_N_Actl, 2 rpm/bit
  set_be_bits(out, 9, 2, 3U);                                   // VehVActlEng_D_Qf = valid
  set_be_bits(out, 23, 16, run ? st.speed_kph_x100 : 0U);       // Veh_V_ActlEng, 0.01 kph/bit
  set_be_bits(out, 39, 10, run ? (uint16_t)(st.throttle_pct * 10U) : 0U);  // ApedPos_Pc_ActlArb, 0.1%/bit
  set_be_bits(out, 52, 2, 3U);                                  // ApedPosPcActl_D_Qf = valid
}

// 0x151 EngineData_1_CG1: IPC display gear + turbo boost.
static inline void build_cgea_0x151(const C2SimState& st, uint8_t out[8]) {
  memset(out, 0, 8);
  // TrnIpcDsplyGear_D_Actl (7|4): 0 = blank, 1..10 = gear number shown on the HMI.
  uint8_t disp = 0U;
  if (st.power_state == POWER_RUN && st.gear >= 1U && st.gear <= 10U) disp = st.gear;
  set_be_bits(out, 7, 4, disp);
  set_be_bits(out, 9, 2, 1U);     // TrnIpcDsplyGear_D_Stat = valid
  set_be_bits(out, 13, 2, (st.gear >= 1U && st.gear <= 10U) ? 1U : 0U);  // manual-mode indicator
  // TurboBoostPressure (55|16, 0.01 bar/bit). boost_kpa_x10 is kPa*10; bar*100 = kPa.
  uint16_t bar_x100 = (uint16_t)(st.boost_kpa_x10 / 10U);
  set_be_bits(out, 55, 16, st.power_state == POWER_RUN ? bar_x100 : 100U);
}

// 0x230 TransGearData: PRNDL lever position + target gear.
static inline void build_cgea_0x230(const C2SimState& st, uint8_t out[8]) {
  memset(out, 0, 8);
  // GearLvrPos_D_Actl (23|4). Ford PRNDL enum (confirm on the bench):
  //   1=P, 2=R, 3=N, 4=D, 5=S/M. C2SimState.gear: 0=R,1..10=fwd,11=N,15=P.
  uint8_t lvr;
  if (st.gear == 15U) lvr = 1U;        // Park
  else if (st.gear == 0U) lvr = 2U;    // Reverse
  else if (st.gear == 11U) lvr = 3U;   // Neutral
  else lvr = (st.theme == C2_THEME_SPORT) ? 5U : 4U;  // Drive / Sport-manual
  set_be_bits(out, 23, 4, lvr);
  // GearPos_D_Trg (7|4): target gear number for the shift display.
  uint8_t trg = (st.gear >= 1U && st.gear <= 10U) ? st.gear : 0U;
  set_be_bits(out, 7, 4, trg);
  set_be_bits(out, 62, 1, (st.gear == 0U) ? 1U : 0U);  // GearRvrseActv_B_Actl
}

// 0x156 Engine_Data_6: coolant and oil temperature.
static inline void build_cgea_0x156(const C2SimState& st, uint8_t out[8]) {
  memset(out, 0, 8);
  // EngClnt_Te_Actl (7|8), offset -60 C  =>  raw = C + 60
  int clnt = (int)st.coolant_temp_c + 60;
  if (clnt < 0) clnt = 0;
  if (clnt > 255) clnt = 255;
  set_be_bits(out, 7, 8, (uint32_t)clnt);
  int oil = (int)st.coolant_temp_c + 60;   // approximate oil ~ coolant on the bench
  set_be_bits(out, 15, 8, (uint32_t)oil);
  set_be_bits(out, 43, 4, 0U);             // EngOilLvlDsply_D_Rq = normal
}

// 0x433 Cluster_Information_3_CG1: fuel level % display.
static inline void build_cgea_0x433(const C2SimState& st, uint8_t out[8]) {
  memset(out, 0, 8);
  // FuelLvl_Pc_Dsply (7|10): raw = (pct + 5.22) / 0.108696
  float raw = ((float)st.fuel_pct + 5.22f) / 0.108696f;
  if (raw < 0) raw = 0;
  if (raw > 1023) raw = 1023;
  set_be_bits(out, 7, 10, (uint32_t)(raw + 0.5f));
  // FUEL_LVL_PER_MEAN (47|8): raw = (pct + 5.22) / 0.434783
  float mean = ((float)st.fuel_pct + 5.22f) / 0.434783f;
  if (mean < 0) mean = 0;
  if (mean > 255) mean = 255;
  set_be_bits(out, 47, 8, (uint32_t)(mean + 0.5f));
  set_be_bits(out, 34, 2, 0U);  // Fuel_Level_State = normal
}

// --- body / lighting / ignition --------------------------------------------

// 0x3B3 BodyInformation_3: ignition, turn signals, park brake, dimming, day/night.
static inline void build_cgea_0x3b3(const C2SimState& st, uint32_t now_ms, uint8_t out[8]) {
  memset(out, 0, 8);
  const bool on = (st.power_state != POWER_OFF);
  // Ignition_Status (7|4): 0=Off,1=Acc,3=Run,4=Start (confirm on the bench).
  uint8_t ign = (st.power_state == POWER_RUN) ? 3U : (st.power_state == POWER_ACC ? 1U : 0U);
  set_be_bits(out, 7, 4, ign);
  set_be_bits(out, 1, 2, on ? 1U : 0U);                 // Ignition_Switch_Stable
  set_be_bits(out, 11, 2, on ? 1U : 0U);                // Key_In_Ignition_Stat
  const bool blink = ((now_ms / 350U) & 1U) != 0U;      // ~1.4 Hz indicator blink
  set_be_bits(out, 8, 1, (on && (st.right_turn || st.hazard) && blink) ? 1U : 0U);  // Turn_Ind_Cmd_Right
  set_be_bits(out, 9, 1, (on && (st.left_turn  || st.hazard) && blink) ? 1U : 0U);  // Turn_Ind_Cmd_Left
  set_be_bits(out, 55, 1, (on && st.handbrake) ? 1U : 0U);  // PrkBrkActv_B_Actl
  set_be_bits(out, 15, 2, on ? (st.day_night_mode == 2U ? 2U : 1U) : 0U);  // Day_Night_Status
  uint8_t dim = on ? ((st.dimmer_lvl > 0 && st.dimmer_lvl < 100) ? st.dimmer_lvl : 99U) : 0U;
  set_be_bits(out, 31, 8, dim);                         // Dimming_Lvl
  set_be_bits(out, 3, 2, (on && st.low_beam) ? 2U : 0U);   // Parklamp_Status
  set_be_bits(out, 50, 1, (on && st.fog_rear) ? 1U : 0U);  // RearFog_Lamp_Ind
}

// 0x3AE BodyInformation_2: door / hood / trunk ajar.
static inline void build_cgea_0x3ae(const C2SimState& st, uint8_t out[8]) {
  memset(out, 0, 8);
  const bool on = (st.power_state != POWER_OFF);
  set_be_bits(out, 7, 1, (on && st.door_fl) ? 1U : 0U);     // DrStatDrv_B_Actl
  set_be_bits(out, 6, 1, (on && st.hood_ajar) ? 1U : 0U);   // DrStatHood_B_Actl
  set_be_bits(out, 4, 1, (on && st.door_fr) ? 1U : 0U);     // DrStatPsngr_B_Actl
  set_be_bits(out, 3, 1, (on && st.door_rl) ? 1U : 0U);     // DrStatRl_B_Actl
  set_be_bits(out, 2, 1, (on && st.door_rr) ? 1U : 0U);     // DrStatRr_B_Actl
  set_be_bits(out, 1, 1, (on && st.trunk_ajar) ? 1U : 0U);  // DrStatTgate_B_Actl
}

// 0x1E0 PowertrainData_1_CG1: MIL and oil-pressure warning lamps.
static inline void build_cgea_0x1e0(const C2SimState& st, uint8_t out[8]) {
  memset(out, 0, 8);
  set_be_bits(out, 9, 2, st.mil_icon ? 2U : 0U);        // ECMMILRequest
  set_be_bits(out, 18, 1, st.oil_warn_icon ? 1U : 0U);  // OilPressureWarning
}

// --- frame schedule ---------------------------------------------------------
// Rate buckets for the periodic scheduler (shared idea with the C2 driver).
enum CgeaRate : uint8_t { CGEA_10MS, CGEA_20MS, CGEA_50MS, CGEA_100MS, CGEA_1000MS };

struct CgeaFrameDef {
  uint32_t id;
  CgeaRate rate;
  void (*build)(const C2SimState&, uint8_t[8]);
  void (*build_t)(const C2SimState&, uint32_t, uint8_t[8]);  // for time-dependent frames
};

static inline const CgeaFrameDef* cgea_frame_table(int& count) {
  static const CgeaFrameDef kTable[] = {
      {0x201, CGEA_10MS,   build_cgea_0x201, nullptr},
      {0x151, CGEA_20MS,   build_cgea_0x151, nullptr},
      {0x230, CGEA_50MS,   build_cgea_0x230, nullptr},
      {0x156, CGEA_100MS,  build_cgea_0x156, nullptr},
      {0x433, CGEA_100MS,  build_cgea_0x433, nullptr},
      {0x3B3, CGEA_50MS,   nullptr,          build_cgea_0x3b3},
      {0x3AE, CGEA_100MS,  build_cgea_0x3ae, nullptr},
      {0x1E0, CGEA_100MS,  build_cgea_0x1e0, nullptr},
  };
  count = (int)(sizeof(kTable) / sizeof(kTable[0]));
  return kTable;
}
