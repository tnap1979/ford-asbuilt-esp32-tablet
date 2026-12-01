#include "sim_ingest.h"
#include "forza_packet.h"
#include <math.h>
#include <string.h>

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static inline bool driving(const C2SimState& st) {
  return st.power_state == POWER_RUN && !st.manual_override && !st.needle_sweep_active;
}

// Shared gear resolver: game gear (0=R, 1..10=fwd) + context -> C2SimState.gear.
static uint8_t resolve_gear(int game_gear, float speed_mps, uint8_t throttle, uint8_t brake) {
  if (game_gear == 0) return 0;                 // Reverse
  if (game_gear >= 1 && game_gear <= 10) return (uint8_t)game_gear;
  if (speed_mps < 0.1f && throttle == 0 && brake > 50) return 15;  // Park
  return 13;                                    // Drive
}

SimIngestResult sim_apply_forza(const uint8_t* data, int len, C2SimState& st) {
  SimIngestResult r;
  if (len < 232) return r;
  const ForzaSledData* sled = reinterpret_cast<const ForzaSledData*>(data);
  float speed_mps = 0, boost_psi = 0, fuel_pct = 100, eng_tq_nm = 0;
  uint8_t accel = 0, brake = 0, gear = 15;
  int8_t steer = 0;
  auto rdF = [&](int off) { float f; memcpy(&f, data + off, 4); return f; };
  if (len >= 324 && len < 330) {           // Forza Horizon 4/5/6
    r.format = "Forza Horizon (324B)";
    speed_mps = rdF(256); eng_tq_nm = rdF(264); boost_psi = rdF(284); fuel_pct = rdF(288) * 100.0f;
    accel = data[315]; brake = data[316]; gear = data[319]; steer = (int8_t)data[320];
  } else if (len >= 311) {                 // Forza Motorsport 7 / 2023
    r.format = "Forza Motorsport";
    speed_mps = rdF(244); eng_tq_nm = rdF(252); boost_psi = rdF(272); fuel_pct = rdF(276) * 100.0f;
    accel = data[303]; brake = data[304]; gear = data[307]; steer = (int8_t)data[308];
  } else {                                  // Sled-only (232B): derive speed from velocity
    r.format = "Forza Sled (232B)";
    speed_mps = sqrtf(sled->velocity_x * sled->velocity_x + sled->velocity_y * sled->velocity_y + sled->velocity_z * sled->velocity_z);
    gear = speed_mps < 0.5f ? 15 : (speed_mps < 10 ? 1 : speed_mps < 20 ? 2 : speed_mps < 32 ? 3 : speed_mps < 45 ? 4 : speed_mps < 60 ? 5 : 6);
  }
  float v_mag = sqrtf(sled->velocity_x * sled->velocity_x + sled->velocity_y * sled->velocity_y + sled->velocity_z * sled->velocity_z);
  if ((speed_mps <= 0.05f || speed_mps > 150.0f) && v_mag > 0.1f && v_mag < 150.0f) speed_mps = v_mag;
  r.applied = true;
  st.race_active = (sled->is_race_on != 0);
  if (st.manual_override && (accel > 15 || brake > 15 || speed_mps > 1.0f)) st.manual_override = false;
  if (!driving(st)) return r;

  st.rpm = (uint16_t)clampf(sled->current_engine_rpm, 0, 15000);
  st.speed_kph_x100 = (uint16_t)clampf(speed_mps * 360.0f, 0, 65535);
  st.boost_kpa_x10 = (uint16_t)(clampf((boost_psi + 14.696f) * 6.89476f, 20, 400) * 10.0f);
  st.fuel_pct = (uint8_t)clampf(fuel_pct, 0, 100);
  st.throttle_pct = (uint8_t)(accel * 100U / 255U);
  st.brake_pct = (uint8_t)(brake * 100U / 255U);
  st.gear = resolve_gear(gear, speed_mps, st.throttle_pct, st.brake_pct);
  st.handbrake = st.manual_handbrake ? 1U : 0U;
  st.steer_deg_x10 = (int16_t)((steer * 450) / 127);

  // AWD rear-torque bias model (preserved from the reference firmware).
  float az = sled->acceleration_z, ax = sled->acceleration_x;
  float pos_tq = (eng_tq_nm > 0) ? eng_tq_nm : (st.throttle_pct * 6.5f);
  float demand = clampf(st.throttle_pct * 0.85f + (pos_tq / 800.0f) * 35.0f + fabsf(az) * 2.5f, 0, 100);
  float fshare = 0.55f, rshare = 0.55f;
  if (sled->drivetrain_type == 0) { fshare = 0.90f; rshare = 0.15f; }
  else if (sled->drivetrain_type == 1) { fshare = 0.15f; rshare = 0.95f; }
  else {
    float fslip = (fabsf(sled->tire_slip_ratio[0]) + fabsf(sled->tire_slip_ratio[1])) * 0.5f;
    float sr = clampf(az * 0.025f + fslip * 0.20f, -0.25f, 0.35f);
    fshare = 0.55f - sr; rshare = 0.55f + sr;
  }
  float lat = clampf(ax / 12.0f + (float)steer / 254.0f, -0.45f, 0.45f);
  for (int w = 0; w < 4; ++w) {
    float share = (w < 2) ? fshare : rshare;
    float lr = (w == 0 || w == 2) ? (1 + lat) : (1 - lat);
    float susp = clampf(sled->normalized_suspension_travel[w], 0, 1.5f);
    float slip = clampf(fabsf(sled->tire_slip_ratio[w]), 0, 2.0f);
    float comb = clampf(fabsf(sled->tire_combined_slip[w]), 0, 2.0f);
    float pct = demand * share * lr * (0.65f + 0.70f * susp) + slip * 18.0f + comb * 10.0f;
    if (st.throttle_pct == 0 && speed_mps < 0.5f) pct = 0;
    st.awd_wheel_pct[w] = (uint8_t)clampf(pct, 0, 100);
  }
  st.awd_front_tq_nm = (uint16_t)clampf((st.awd_wheel_pct[0] + st.awd_wheel_pct[1]) * 0.5f * 18.0f, 0, 1800);
  st.awd_rear_tq_nm = (uint16_t)clampf((st.awd_wheel_pct[2] + st.awd_wheel_pct[3]) * 0.5f * 18.0f, 0, 1800);
  return r;
}

SimIngestResult sim_apply_beamng(const uint8_t* data, int len, C2SimState& st) {
  SimIngestResult r;
  if (len < (int)sizeof(BeamNGOutGaugePacket) - 4) return r;  // tolerate the optional trailing id
  const BeamNGOutGaugePacket* og = reinterpret_cast<const BeamNGOutGaugePacket*>(data);
  r.applied = true;
  r.format = "BeamNG.drive (OutGauge)";
  if (st.manual_override && (og->throttle > 0.05f || og->brake > 0.05f || og->speed > 1.0f)) st.manual_override = false;
  // Telltales come through even when paused.
  st.esc_icon = (og->flags & OG_TC) != 0;
  st.abs_icon = (og->flags & OG_ABS) != 0;
  st.oil_warn_icon = (og->flags & OG_OILWARN) != 0;
  st.high_beam = (og->flags & OG_FULLBEAM) != 0;
  st.left_turn = (og->flags & OG_SIGNAL_L) != 0;
  st.right_turn = (og->flags & OG_SIGNAL_R) != 0;
  st.hazard = (og->flags & OG_HAZARD) != 0;
  if (!driving(st)) return r;
  st.rpm = (uint16_t)clampf(og->rpm, 0, 15000);
  float speed_mps = og->speed < 0 ? 0 : og->speed;
  st.speed_kph_x100 = (uint16_t)clampf(speed_mps * 360.0f, 0, 65535);
  st.boost_kpa_x10 = (uint16_t)((og->turbo + 1.013f) * 1000.0f);  // bar gauge -> kPa abs *10
  st.fuel_pct = (uint8_t)clampf(og->fuel * 100.0f, 0, 100);
  st.coolant_temp_c = (uint8_t)clampf(og->engTemp, 0, 215);
  st.throttle_pct = (uint8_t)clampf(og->throttle * 100.0f, 0, 100);
  st.brake_pct = (uint8_t)clampf(og->brake * 100.0f, 0, 100);
  int gg = (og->gear == 0) ? 0 : (og->gear >= 2 ? og->gear - 1 : 11);  // OutGauge: 0=R,1=N,2=1st..
  st.gear = resolve_gear(gg, speed_mps, st.throttle_pct, st.brake_pct);
  if (og->gear == 1) st.gear = (speed_mps < 0.1f && st.brake_pct > 30) ? 15 : 11;  // N / P at rest
  st.handbrake = st.manual_handbrake ? 1U : 0U;
  return r;
}

SimIngestResult sim_apply_pcars2(const uint8_t* data, int len, C2SimState& st) {
  SimIngestResult r;
  if (len < 56) return r;
  const PCars2TelemetryData* p = reinterpret_cast<const PCars2TelemetryData*>(data);
  if ((p->header.packet_type & 0x03) != 0) return r;  // only telemetry packets
  r.applied = true;
  r.format = "Project CARS 2 / AMS2";
  if (st.manual_override && (p->throttle > 12 || p->brake > 12 || p->speed > 1.0f)) st.manual_override = false;
  if (!driving(st)) return r;
  st.rpm = (uint16_t)(p->rpm > 15000 ? 15000 : p->rpm);
  float speed_mps = p->speed < 0 ? 0 : p->speed;
  st.speed_kph_x100 = (uint16_t)clampf(speed_mps * 360.0f, 0, 65535);
  st.boost_kpa_x10 = (uint16_t)clampf((p->boost_amount * 0.0689476f + 1.013f) * 1000.0f, 200, 4000);
  st.fuel_pct = (uint8_t)clampf(p->fuel_level * 100.0f, 0, 100);
  if (p->water_temp_celsius > -40 && p->water_temp_celsius < 215) st.coolant_temp_c = (uint8_t)p->water_temp_celsius;
  st.throttle_pct = (uint8_t)(p->throttle * 100U / 255U);
  st.brake_pct = (uint8_t)(p->brake * 100U / 255U);
  uint8_t g = p->gear_num_gears & 0x0F;      // 0=N, 15=R, 1..10
  int gg = (g == 15) ? 0 : (g == 0 ? 11 : g);
  st.gear = resolve_gear(gg, speed_mps, st.throttle_pct, st.brake_pct);
  if (g == 0) st.gear = (speed_mps < 0.1f && st.brake_pct > 30) ? 15 : 11;
  st.handbrake = st.manual_handbrake ? 1U : 0U;
  return r;
}

SimIngestResult sim_apply_serial(const SimTelemetryFrame& f, C2SimState& st) {
  SimIngestResult r;
  if (f.magic0 != SIM_PROTO_MAGIC_0 || f.magic1 != SIM_PROTO_MAGIC_1 || f.msg_type != SIM_MSG_TELEMETRY) return r;
  if (f.checksum != sim_calc_checksum((const uint8_t*)&f.data, sizeof(SimTelemetryPayload))) return r;
  r.applied = true;
  r.format = "USB serial bridge";
  st.race_active = (f.data.flags & 0x08) != 0;
  st.left_turn = (f.data.flags & 0x01) != 0;
  st.right_turn = (f.data.flags & 0x02) != 0;
  st.high_beam = (f.data.flags & 0x04) != 0;
  if (!driving(st)) return r;
  st.rpm = f.data.rpm;
  st.speed_kph_x100 = (uint16_t)(f.data.speed_kph_x10 * 10U);
  st.gear = f.data.gear;
  st.throttle_pct = f.data.throttle_pct;
  st.brake_pct = f.data.brake_pct;
  st.boost_kpa_x10 = f.data.boost_kpa_x10;
  st.fuel_pct = f.data.fuel_pct;
  st.steer_deg_x10 = f.data.steer_deg_x10;
  st.coolant_temp_c = f.data.coolant_temp_c;
  st.awd_rear_tq_nm = f.data.awd_rear_tq_nm;
  st.theme = f.data.drive_mode < C2_THEME_COUNT ? f.data.drive_mode : st.theme;
  st.handbrake = f.data.handbrake ? 1U : st.manual_handbrake;
  return r;
}

SimIngestResult sim_apply_udp_auto(const uint8_t* data, int len, C2SimState& st) {
  if (len >= 232 && (len == 232 || len == 311 || len == 324 || len == 331)) return sim_apply_forza(data, len, st);
  if (len >= 92 && len <= 100) return sim_apply_beamng(data, len, st);
  if (len >= 56) return sim_apply_pcars2(data, len, st);
  return sim_apply_forza(data, len, st);
}
