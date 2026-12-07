#include <Arduino.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <Update.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include "fw_image.h"                     // finds the app inside any of our .bin variants
#include <esp_system.h>

#include <esp_wifi.h>
#include <esp_bt.h>                       // free unused BT-Classic RAM for WiFi/BLE coexistence
#include <driver/twai.h>
#include <math.h>
#include <time.h>
#include <sys/time.h>
#include <NimBLEDevice.h>                 // Bluetooth LE UDS bridge (added)
#include <freertos/stream_buffer.h>

#include "ford_can_bitpack.h"
#include "c2_encoder.h"
#include "forza_packet.h"
#include "sim_multiverse.h"
#include "sim_protocol.h"
#include "web_gui.h"
#include "oled.h"                         // optional I2C status display (v0.40)
#include "periph_adxl.h"                   // ADXL345 motion sensor (I2C 0x53) - sim-safety + g-logging
#include "periph_sd.h"                     // MicroSD (SPI 18/19/23, CS 13) - record store backend
#include "periph_button.h"                 // shield button (25) + LED (27): programmable action script
#include "periph_lin.h"                     // LIN master + sniffer on UART1 (TX15/RX14) via LINTTL3
#include "fab_store.h"                      // shared cross-device record store (JSON-lines on SD)
#include <ctype.h>                          // isxdigit/tolower for the replay parser
#include <string.h>                         // strtok_r

#define FIRMWARE_VERSION     "v1.26 [SAFE + DUAL CAN + LIN + OLED + FOTA + POWER + CAPTURE + SIMGUARD + SD + ADXL + BTNSCRIPT + FABSTORE + BLACKBOX + REPLAY + AUTOLOG + MODES]"
#define BASE_LOCKED_VERSION  "0.10"

// ============================================================================
// Hardware Pinout: Mr. DIY ESP32 CAN Shield Edition
// ============================================================================
// Mr. DIY CAN Shield v1.1 / v1.2 / v1.3 Schematic:
//   - Onboard U2 SN65HVD233 Transceiver Pin 1 (D / TX): GPIO 5
//   - Onboard U2 SN65HVD233 Transceiver Pin 4 (R / RX): GPIO 4
//   - Active Bus Status LED: GPIO 26 (Blinks on successful CAN TX)
//
// Wiring to Ford C2 12.3" Cluster Connector C220:
//   - Screw Terminal CAN_H -> C220 Pin 25 (HS3_H, 120 Ohm jumper ON)
//   - Screw Terminal CAN_L -> C220 Pin 26 (HS3_L)
//   - Cluster Bench Power: +12V -> C220 Pin 21 | GND -> C220 Pin 5
#define CAN_TX_PIN          GPIO_NUM_5
#define CAN_RX_PIN          GPIO_NUM_4
#define CAN_LBK_PIN         33
// Second CAN bus (v0.38): external Waveshare SN65HVD230 transceiver board.
// The ESP32 has ONE TWAI controller, so the firmware re-routes it between the
// onboard transceiver (bus 1, OBD 6/14) and this board (bus 2) per request.
#define CAN2_TX_PIN         GPIO_NUM_17   // -> Waveshare "CTX" (TX)
#define CAN2_RX_PIN         GPIO_NUM_16   // <- Waveshare "CRX" (RX)
#define STATUS_LED_PIN      26
#define ONBOARD_LED_PIN     2

static inline void set_status_led(bool on) {
    digitalWrite(STATUS_LED_PIN, on ? HIGH : LOW);
    digitalWrite(ONBOARD_LED_PIN, on ? HIGH : LOW);
}

// ============================================================================
// Network Settings (Web GUI & Direct Wi-Fi UDP)
// ============================================================================
// Optional: Enter your home Wi-Fi SSID and Password below.
// If left blank or if connection fails after 7 seconds, the ESP32 automatically
// broadcasts its own standalone SoftAP ("Forza-C2-Dongle", pass "escapecluster").
static const char *WIFI_STA_SSID = "";
static const char *WIFI_STA_PASS = "";

static const char *AP_SSID       = "Forza-C2-Cluster";
static const char *AP_PASS       = "12345678"; // Clean 8-char WPA2 key on fresh SSID
static constexpr uint16_t FORZA_UDP_PORT = 5300;

// ============================================================================
// Global State & Networking Objects
// ============================================================================
static C2SimState      g_sim;
static uint8_t         g_sim_profile        = SIM_PROFILE_AUTO;
static WiFiUDP         g_udp_forza;
static WiFiUDP         g_udp_beamng;
static WiFiUDP         g_udp_pcars2;
static WebServer       g_server(80);
static Preferences     g_prefs;

static String          g_sta_ssid;
static String          g_sta_pass;
static uint8_t         g_wifi_mode          = 0; // 0 = Standalone Bench AP, 1 = Sim Router STA
static bool            g_wifi_sta_connected = false;
static bool            g_wifi_fallback_ap   = false;

static uint32_t        g_last_tele_ms       = 0;
static uint32_t        g_tele_fps_cnt       = 0;
static uint32_t        g_last_fps_ms        = 0;
static float           g_live_fps           = 0.0f;
static uint32_t        g_udp_rx_count       = 0;
static int             g_udp_last_len       = 0;
static const char     *g_udp_format_name    = "None";
static float           g_udp_raw_rpm        = 0.0f;
static float           g_udp_raw_spd_mps    = 0.0f;
static uint8_t         g_udp_raw_accel      = 0;
static uint8_t         g_udp_raw_brake      = 0;
static uint8_t         g_udp_raw_gear       = 0;
static int32_t         g_udp_raw_race_on    = 0;
static uint8_t         g_last_udp_pkt[384]  = {};
static uint32_t        g_can_tx_count       = 0;
static uint32_t        g_can_tx_drop        = 0;
static uint32_t        g_can_rx_count       = 0;
static bool            g_twai_ok            = false;
static twai_status_info_t g_twai_status     = {};
static uint32_t        g_last_twai_rec_ms   = 0;
static uint32_t        g_last_hb_led_ms     = 0;

// Live Media & "Now Playing" Infotainment State
struct C2MediaState {
    char     title[64];
    char     artist[64];
    char     album[64];
    char     app[32];
    bool     playing;
    uint32_t updated_ms;
};
static C2MediaState    g_media              = { "Blinding Lights", "The Weeknd", "After Hours", "Bluetooth Audio", true, 0 };
static uint32_t        g_media_toast_until_ms = 0;
static uint32_t        g_last_media_can_ms  = 0;
static uint32_t        g_last_media_text_ms = 0;

// Cluster Reverse CAN Capture (0x225 IPC_Infotainment_FD1)
static uint8_t         g_cluster_225_data[8] = { 0 };
static uint8_t         g_cluster_225_dlc     = 0;
static uint32_t        g_cluster_225_rx_ms   = 0;

// Cluster Reverse CAN Sniffer Ring Buffer
struct CanRxLogEntry {
    uint32_t id;
    uint8_t  dlc;
    uint8_t  data[8];
    uint32_t timestamp_ms;
};
#define CAN_RX_LOG_CAPACITY 32
static CanRxLogEntry   g_can_rx_log[CAN_RX_LOG_CAPACITY];
static size_t          g_can_rx_log_head     = 0;
static size_t          g_can_rx_log_count    = 0;

// Cluster CanTp Flow Control Tracking (0x2BF for 0x2B7, 0x2B9 for 0x2B1)
static volatile uint32_t g_fc_2bf_count    = 0;
static volatile uint32_t g_fc_2b9_count    = 0;
static volatile uint32_t g_fc_2bf_last_ms  = 0;
static volatile uint32_t g_fc_2b9_last_ms  = 0;
static uint8_t           g_fc_2bf_last[8]  = { 0 };
static uint8_t           g_fc_2b9_last[8]  = { 0 };
#define g_fc_53a_count    g_fc_2bf_count
#define g_fc_27f_count    g_fc_2b9_count
#define g_fc_53a_last_ms  g_fc_2bf_last_ms
#define g_fc_27f_last_ms  g_fc_2b9_last_ms
#define g_fc_53a_last     g_fc_2bf_last
#define g_fc_27f_last     g_fc_2b9_last

// Web FOTA (Firmware Over-The-Air) State
static bool            g_ota_active         = false;
static bool            g_ota_ok             = false;
static String          g_ota_err            = "";
static FwImageFilter   g_ota_filter;          // web-upload path: accepts app / 0xe000 / full images

// ---- Self-update from GitHub (v0.45) ----------------------------------------
// The dongle downloads its own firmware over HTTPS from the repo's `fw-latest` branch,
// writing straight to the OTA slot, and RESUMES with an HTTP Range request if WiFi drops.
#define FW_BASE_URL "https://raw.githubusercontent.com/tnap1979/ford-asbuilt-esp32-tablet/fw-latest/"
enum : uint8_t { FOTA_IDLE = 0, FOTA_CHECKING = 1, FOTA_DOWNLOADING = 2, FOTA_DONE = 3, FOTA_FAILED = 4 };
static volatile uint8_t g_fota_state   = FOTA_IDLE;
static volatile uint8_t g_fota_pct     = 0;
static volatile uint32_t g_fota_bytes  = 0;
static uint32_t g_fota_total           = 0;
static uint8_t  g_fota_retries         = 0;
static char     g_fota_err[72]         = "";
static char     g_fw_remote[12]        = "";   // dongle_version in the manifest ("0.45")
static char     g_fw_md5[33]           = "";
static uint32_t g_fw_size              = 0;
static char     g_fw_url[160]          = "";   // commit-pinned image URL from the manifest
static bool fota_start(char* err, size_t errCap);
static bool fw_check_manifest(char* err, size_t errCap);

// Wired Serial Frame Buffer
static uint8_t g_rx_buf[sizeof(SimTelemetryFrame)];
static uint8_t g_rx_idx = 0;

// CAN Scheduler Timestamps
static uint32_t g_last_10ms                 = 0;
static uint32_t g_last_20ms                 = 0;
static uint32_t g_last_30ms                 = 0;
static uint32_t g_last_50ms                 = 0;
static uint32_t g_last_100ms                = 0;
static uint32_t g_last_1000ms               = 0;

// Steering Wheel Button Event-TX State (0x081)
static uint32_t g_last_btn_tx_ms            = 0;
static bool     g_last_any_btn              = false;
static uint8_t  g_btn_release_frames_needed = 0;

// Popup Dismissal Train (4x OK Pulses)
static uint8_t  g_dismiss_train_remaining   = 0;
static uint32_t g_dismiss_next_action_ms    = 0;
static bool     g_dismiss_pulse_high        = false;

// Bus Quiet Flag: Halts periodic CAN transmissions during active UDS diagnostic operations
// Prevents TWAI TX queue saturation and dropped ISO-TP Flow Control frames (0x30)
static volatile bool g_uds_bus_quiet        = false;

// Target CAN IDs for the active UDS transaction. Default to the IPC cluster (0x720/0x728)
// so every existing cluster caller is unchanged; the Bluetooth bridge overrides these
// per-request so the tablet can reach ANY module on the Fusion (BCM 0x726, PCM 0x7E0,
// APIM 0x7D0, etc.). execute_uds_iso_tp() sets them on entry.
static volatile uint32_t g_uds_tx_id        = 0x720U;
static volatile uint32_t g_uds_rx_id        = 0x728U;

// ============================================================================
// VEHICLE-SAFE BROADCAST GUARD
// ----------------------------------------------------------------------------
// The C2 firmware is a cluster *simulator*: on a bench it broadcasts hundreds of
// spoofed vehicle frames (NM keepalives, 0x191 Park Interlock, 0x215 EPB,
// 0x080 gateway security qualifier, etc.) to drive a loose cluster. On a LIVE
// vehicle those frames collide with real modules and trigger them (engaged the
// parking brake + blinked interior lights on a 2017 Fusion).
//
// g_bench_broadcast gates ALL simulation TX. It defaults FALSE and is NOT
// persisted, so EVERY power-on -- including the moment the dongle is plugged
// into the car's OBD port -- comes up PASSIVE: zero broadcast, UDS tester
// requests only. Bench users enable it deliberately per session.
// Enforced at the single choke-point send_can_frame(): only the active UDS
// tester/flow-control ID (g_uds_tx_id) may transmit while this is false.
// ============================================================================
static volatile bool     g_bench_broadcast   = false;

// UDS Diagnostic Context (0x720 Request -> 0x728 Response)
// Full ISO-TP Multi-Frame Reassembly Engine (ISO 15765-2)
struct UdsContext {
    volatile bool    awaiting       = false;
    uint32_t         req_ms         = 0;
    uint8_t          rx_buf[256]    = {0};
    uint16_t         rx_len         = 0;
    uint16_t         expected_len   = 0;
    uint8_t          next_sn        = 1;
    volatile bool    rx_ready       = false;
    volatile uint8_t rcrrp_count    = 0; // NRC 0x78 ResponsePending counter
};
static UdsContext g_uds;

// ============================================================================
// TWAI CAN Driver Helpers (Strictly Non-Blocking so Web/Wi-Fi Never Stalls)
// ============================================================================
// ---- Dual-CAN state (v0.38) -------------------------------------------------
static uint8_t  g_can_bus      = 1;      // bus the TWAI controller is on now (1 or 2)
static bool     g_bus2_auto    = true;   // persisted: AUTO (listen + detect) vs OFF/manual
static bool     g_bus2_enabled = false;  // bus 2 usable now (auto-detected, or manual on)
static uint16_t g_bus2_kbps    = 500;    // 500 / 250 / 125 (auto-detected in AUTO mode)
static bool     g_twai_listen  = false;  // true only while sniffing bus 2 (never transmits)
static uint32_t g_last_uds_ms  = 0;      // last UDS activity (auto-detect waits for idle)
static uint32_t g_bus2_last_try = 0;
// Last UDS transaction, for the OLED status screen.
static uint16_t g_last_uds_addr = 0;
static bool     g_last_uds_ok   = false;
static uint32_t g_uds_count     = 0;
// Status-screen telemetry (v0.40).
static uint32_t g_rx_frames     = 0;     // every CAN frame received on the active bus
static float    g_batt_v        = 0.0f;  // battery volts reported by the PCM (OBD 01 42), 0 = unknown
static uint32_t g_batt_ms       = 0;     // when g_batt_v was last refreshed
static char     g_ble_peer[18]  = "";    // MAC of the connected BLE central
static bool     g_ble_is_fab    = false; // that central completed the FAB bridge HELLO
static bool     g_ble_started   = false; // NimBLE actually running this session (on-demand)
static bool     g_ble_pref_on   = false; // persisted: bring BLE up at boot
static bool     g_logging_on    = false;  // manual master switch for recording - OFF by default, never automatic; works in either mode
static uint8_t  g_dmode         = 0;      // persistent profile: 0 = CAR (BLE on, compact page), 1 = BENCH (BLE off, full GUI). Switched by a clean reboot.
static uint8_t  g_fab_kind      = 1;     // 1 = FAB tablet, 2 = FAB portable, 3 = FAB phone app (HELLO payload byte)
static const char* fab_kind_name(bool caps) {
    if (g_fab_kind == 3) return caps ? "FAB PHONE" : "phone";
    if (g_fab_kind == 2) return caps ? "FAB PORTABLE" : "portable";
    return caps ? "FAB TABLET" : "tablet";
}
static IPAddress g_web_client;           // last browser that hit the web UI / API
static uint32_t g_web_ms        = 0;
static bool     g_time_set      = false; // wall clock valid (NTP or browser)
// Dongle supply sensing (v0.42): board's "ADC D32" solder jumper links a divider from the
// 12 V input to GPIO32. Divider values are unknown, so the ratio self-calibrates against the
// PCM's battery reading (or /api/vsense?ratio=). Off until the jumper is reported bridged.
#define VSENSE_PIN 32
static bool     g_vsense_on     = false;  // persisted: jumper bridged
static float    g_vsense_ratio  = 0.0f;   // persisted: supply volts per ADC volt, 0 = uncalibrated
static float    g_vsense_adc_v  = 0.0f;   // filtered ADC pin volts
static float    g_supply_v      = 0.0f;   // dongle supply volts (OBD pin 16), 0 = unknown
struct BusRoute { uint16_t addr; uint8_t bus; };
static BusRoute g_routes[48];
static uint8_t  g_route_n = 0;

static int route_lookup(uint16_t addr) {
    for (uint8_t i = 0; i < g_route_n; i++) if (g_routes[i].addr == addr) return g_routes[i].bus;
    return 0;
}
static void route_learn(uint16_t addr, uint8_t bus) {
    for (uint8_t i = 0; i < g_route_n; i++) if (g_routes[i].addr == addr) { g_routes[i].bus = bus; return; }
    if (g_route_n < (sizeof(g_routes) / sizeof(g_routes[0]))) g_routes[g_route_n++] = {addr, bus};
    Serial.printf("[BUS] Module 0x%03X answers on bus %u\n", addr, bus);
}

static bool init_twai() {
    if (g_twai_ok) {
        if (g_twai_status.state == TWAI_STATE_RUNNING) {
            twai_stop();
        }
        twai_driver_uninstall();
        g_twai_ok = false;
    }

    // TWAI_MODE_NORMAL: Standard CAN operation with hardware ACKs.
    // The C2 cluster hardware acknowledges frames on the bench.
    if (g_can_bus == 2 && !g_bus2_enabled && !g_twai_listen) g_can_bus = 1;
    const bool b2 = (g_can_bus == 2);
    const gpio_num_t txp = b2 ? CAN2_TX_PIN : CAN_TX_PIN;
    const gpio_num_t rxp = b2 ? CAN2_RX_PIN : CAN_RX_PIN;
    // Park the IDLE transceiver's TX line recessive (HIGH) so it never drives the
    // bus it is no longer attached to. Critical for GPIO5 on the PCM bus.
    const gpio_num_t idle_tx = b2 ? CAN_TX_PIN : CAN2_TX_PIN;
    if (b2 || g_bus2_enabled || g_bus2_auto) {
        gpio_reset_pin(idle_tx);
        gpio_set_direction(idle_tx, GPIO_MODE_OUTPUT);
        gpio_set_level(idle_tx, 1);
    }

    twai_general_config_t g_config = TWAI_GENERAL_CONFIG_DEFAULT(txp, rxp,
                                       g_twai_listen ? TWAI_MODE_LISTEN_ONLY : TWAI_MODE_NORMAL);
    g_config.tx_queue_len = 64;
    g_config.rx_queue_len = 64;
    g_config.alerts_enabled = TWAI_ALERT_BUS_OFF | TWAI_ALERT_BUS_RECOVERED;

    twai_timing_config_t t_config = TWAI_TIMING_CONFIG_500KBITS();
    if (b2 && g_bus2_kbps == 250) { twai_timing_config_t t = TWAI_TIMING_CONFIG_250KBITS(); t_config = t; }
    if (b2 && g_bus2_kbps == 125) { twai_timing_config_t t = TWAI_TIMING_CONFIG_125KBITS(); t_config = t; }
    twai_filter_config_t f_config = TWAI_FILTER_CONFIG_ACCEPT_ALL();

    if (twai_driver_install(&g_config, &t_config, &f_config) == ESP_OK) {
        if (twai_start() == ESP_OK) {
            g_twai_ok = true;
            twai_get_status_info(&g_twai_status);
            Serial.printf("[TWAI] Driver started on BUS %u @ %u kbps (TX=GPIO%d, RX=GPIO%d)\n",
                          g_can_bus, b2 ? g_bus2_kbps : 500, (int)txp, (int)rxp);
            return true;
        }
    }
    g_twai_ok = false;
    Serial.println("[TWAI] Failed to initialize driver!");
    return false;
}

// Move the single TWAI controller onto bus 1 or 2 (no-op if already there).
static bool select_bus(uint8_t bus) {
    if (bus != 2 || !g_bus2_enabled) bus = 1;
    if (bus == g_can_bus && g_twai_ok) return true;
    g_can_bus = bus;
    bool ok = init_twai();
    delay(3);   // let the controller sync to the new bus before transmitting
    return ok;
}

// Auto-detect bus 2 like FORScan/vLinker: sniff the second pair in LISTEN-ONLY
// mode (no TX, no ACK, cannot disturb the car) at each Ford speed and keep the
// one that carries valid frames. Always returns the controller to bus 1.
static bool bus2_detect() {
    static const uint16_t rates[] = {500, 125, 250};
    const uint16_t prev_kbps = g_bus2_kbps;
    bool found = false;
    g_bus2_last_try = millis();
    for (uint16_t r : rates) {
        g_bus2_kbps = r; g_can_bus = 2; g_twai_listen = true;
        init_twai();
        uint16_t frames = 0;
        uint32_t t0 = millis();
        twai_message_t m;
        while (millis() - t0 < 250U && frames < 3) {
            if (twai_receive(&m, pdMS_TO_TICKS(20)) == ESP_OK) frames++;
        }
        if (frames >= 3) { found = true; break; }
    }
    g_twai_listen = false;
    if (!found) g_bus2_kbps = prev_kbps;
    const bool was = g_bus2_enabled;
    g_bus2_enabled = found;
    if (found && !was) { g_route_n = 0; Serial.printf("[BUS] Bus 2 detected @ %u kbps (auto)\n", g_bus2_kbps); }
    g_can_bus = 1;
    init_twai();
    return found;
}

// ---- Live-bus awareness + bench-sim safety gate (v1.05) ----------------------
// A real vehicle always broadcasts the powertrain/body SOURCE frames that bench
// simulation forges (engine 0x201/0x204, NM 0x59x, ...). An infotainment bench
// never does. So before and during bench broadcast we check whether any of the
// IDs sim is about to send are ALREADY live on the bus; if so, a real source is
// present -> refuse / auto-exit. This is self-calibrating: it keys off sim's own
// transmit IDs, not a guessed "is it a car" signature, so bench noise is ignored.
// The dongle enforces this itself, independent of the app.
// VEHICLE-PROOF source IDs: the engine / transmission / brake / ABS / EPAS / AWD
// frames that only a real running vehicle produces. An infotainment/body bench
// (IPC, APIM, ACM, FCIM, GPSM, DSP, TCU, even a gateway) never sources these, so
// they cleanly separate "on a car" from "on the bench" - unlike the sim's many
// infotainment frames, which a real APIM/ACM on the bench legitimately also sends.
// (Derived from the Forza C2 sim source: powertrain/chassis frames only.)
static const uint16_t kVehicleProofIds[] = {
    0x077, 0x07E, 0x08B,   // EPAS / adaptive steering status
    0x0F8,                 // AWD torque vectoring
    0x108, 0x109,          // powertrain status, tach (engine RPM)
    0x156,                 // fuel & distance-to-empty (PCM)
    0x165,                 // gear/shifter lever position (TCM)
    0x186, 0x187,          // brake pedal / collision brake decel
    0x191,                 // engine run / park state
    0x201, 0x204, 0x213,   // powertrain status / boost
    0x20C,                 // park interlock
    0x215, 0x217,          // electric park brake status
    0x230,                 // shifter PRNDL source
    0x345,                 // brake / CCD suspension
    0x420,                 // ABS / stability / traction control status
};
static const int kVProofCount = (int)(sizeof(kVehicleProofIds) / sizeof(kVehicleProofIds[0]));
static bool is_vehicle_proof(uint16_t id) {
    for (int i = 0; i < kVProofCount; i++) if (kVehicleProofIds[i] == id) return true;
    return false;
}
#define VPROOF_LIMIT 2    // this many distinct live powertrain/chassis IDs = a real vehicle

// Two 2048-bit windows, swapped on a timer, so "recent" ~= the last 1.5-3 s of bus.
static uint8_t  g_bus_seen_a[256], g_bus_seen_b[256];
static uint32_t g_bus_swap_ms = 0;
static inline void bus_seen_mark(uint16_t id) { if (id < 2048) g_bus_seen_a[id >> 3] |= (uint8_t)(1 << (id & 7)); }
static inline bool bus_seen_recent(uint16_t id) {
    if (id >= 2048) return false;
    uint8_t m = (uint8_t)(1 << (id & 7));
    return (g_bus_seen_a[id >> 3] & m) || (g_bus_seen_b[id >> 3] & m);
}
static void bus_seen_age(uint32_t now) {
    if (now - g_bus_swap_ms < 1500) return;
    g_bus_swap_ms = now;
    memcpy(g_bus_seen_b, g_bus_seen_a, 256);   // previous window
    memset(g_bus_seen_a, 0, 256);              // start a fresh current window
}
// How many vehicle-proof (powertrain/chassis) IDs are already live on the bus.
static int sim_collision_count(uint16_t* firstId) {
    int n = 0;
    for (int i = 0; i < kVProofCount; i++)
        if (bus_seen_recent(kVehicleProofIds[i])) { if (n == 0 && firstId) *firstId = kVehicleProofIds[i]; n++; }
    return n;
}
// Runtime guard state (while broadcasting): distinct sim IDs we had to suppress
// because a real source was already sending them.
static uint8_t  g_collide_seen[256];
static volatile uint8_t g_collide_count = 0;
static volatile uint8_t g_mode_block = 0;      // 0 none, 1 blocked/auto-exited: live vehicle, 2: motion
static void collide_reset() { memset(g_collide_seen, 0, sizeof(g_collide_seen)); g_collide_count = 0; }


static inline void send_can_frame(uint32_t id, const uint8_t buf[8], uint8_t len = 8) {
    if (!g_twai_ok || g_ota_active) return;

    // VEHICLE-SAFE GUARD: unless bench simulation is explicitly enabled, permit
    // ONLY the active UDS tester request / flow-control ID. This blocks every
    // cluster/telemetry/NM spoof frame so the dongle can never disturb a live
    // vehicle bus (the as-built UDS path uses g_uds_tx_id and is unaffected).
    if (!g_bench_broadcast && id != g_uds_tx_id) return;
    // Bench simulation frames belong on bus 1 only.
    if (g_can_bus != 1 && id != g_uds_tx_id) return;
    // Per-frame safety: never put a frame onto a bus where another node is already
    // sending that ID (dual-transmit would cause CAN errors). This is safe on the
    // bench too - a present real module is authoritative for its own frames.
    // Only distinct *vehicle-proof* overlaps are counted; enough of them means a
    // real car appeared and the loop auto-disables bench sim (VPROOF_LIMIT).
    if (id != g_uds_tx_id && id < 2048 && bus_seen_recent((uint16_t)id)) {
        if (is_vehicle_proof((uint16_t)id)) {
            uint8_t bit = (uint8_t)(1 << (id & 7));
            if (!(g_collide_seen[id >> 3] & bit)) { g_collide_seen[id >> 3] |= bit; if (g_collide_count < 255) g_collide_count++; }
        }
        return;   // suppress this frame (another node already sends this ID)
    }

    twai_message_t msg = {};
    msg.identifier = id;
    msg.extd = 0;
    msg.rtr = 0;
    msg.data_length_code = len;
    memcpy(msg.data, buf, len);

    // ZERO TIMEOUT: NEVER BLOCK loop() OR STARVE WI-FI SOFTAP!
    if (twai_transmit(&msg, 0) == ESP_OK) {
        g_can_tx_count++;
    } else {
        g_can_tx_drop++;
    }
}

// Generic ISO-TP Multi-Frame sender for NV4T-14C026-AE CanTp RX channels (e.g. 0x2B7, 0x2B1)
static void send_isotp_payload(uint32_t can_id, const uint8_t *payload, size_t total_len) {
    if (!payload || total_len == 0 || !g_twai_ok || g_ota_active) return;

    if (total_len <= 7) {
        uint8_t sf[8] = { 0 };
        sf[0] = static_cast<uint8_t>(total_len & 0x0F);
        memcpy(&sf[1], payload, total_len);
        send_can_frame(can_id, sf, 8);
    } else {
        uint8_t ff[8] = { 0 };
        ff[0] = static_cast<uint8_t>(0x10 | ((total_len >> 8) & 0x0F));
        ff[1] = static_cast<uint8_t>(total_len & 0xFF);
        memcpy(&ff[2], payload, 6);
        send_can_frame(can_id, ff, 8);

        // AUTOSAR CanTp Flow Control (FC) pairing:
        // 0x2B7 (Media metadata) -> Cluster transmits FC on 0x2BF (0x2B7 + 8)
        // 0x2B1 (Source name)    -> Cluster transmits FC on 0x2B9 (0x2B1 + 8)
        uint32_t expected_fc_id = (can_id == 0x2B7U) ? 0x2BFU : ((can_id == 0x2B1U) ? 0x2B9U : 0U);
        uint32_t delay_us = 5000;
        bool fc_received = false;

        if (expected_fc_id != 0) {
            uint32_t start_ms = millis();
            while ((millis() - start_ms) < 40U) {
                twai_message_t rx_msg;
                if (twai_receive(&rx_msg, pdMS_TO_TICKS(5)) == ESP_OK) {
                    g_can_rx_count++;
                    CanRxLogEntry &entry = g_can_rx_log[g_can_rx_log_head];
                    entry.id = rx_msg.identifier;
                    entry.dlc = rx_msg.data_length_code;
                    memcpy(entry.data, rx_msg.data, (rx_msg.data_length_code <= 8) ? rx_msg.data_length_code : 8);
                    entry.timestamp_ms = millis();
                    g_can_rx_log_head = (g_can_rx_log_head + 1) % CAN_RX_LOG_CAPACITY;
                    if (g_can_rx_log_count < CAN_RX_LOG_CAPACITY) g_can_rx_log_count++;

                    if (rx_msg.identifier == 0x225U) {
                        g_cluster_225_dlc = rx_msg.data_length_code;
                        memcpy(g_cluster_225_data, rx_msg.data, (rx_msg.data_length_code <= 8) ? rx_msg.data_length_code : 8);
                        g_cluster_225_rx_ms = millis();
                    }

                    if (rx_msg.identifier == expected_fc_id && rx_msg.data_length_code >= 3) {
                        uint8_t fs = rx_msg.data[0] & 0x0F;
                        uint8_t bs = rx_msg.data[1];
                        uint8_t stmin = rx_msg.data[2];
                        if (expected_fc_id == 0x2BFU) {
                            g_fc_2bf_count++;
                            g_fc_2bf_last_ms = millis();
                            memcpy(g_fc_2bf_last, rx_msg.data, 8);
                        } else {
                            g_fc_2b9_count++;
                            g_fc_2b9_last_ms = millis();
                            memcpy(g_fc_2b9_last, rx_msg.data, 8);
                        }
                        if (fs == 0) { // Continue To Send (CTS)
                            fc_received = true;
                            if (stmin > 0 && stmin <= 127) {
                                delay_us = stmin * 1000U;
                            } else {
                                delay_us = 5000U;
                            }
                            Serial.printf("[CANTP FC] CTS received for 0x%03X (FC=0x%03X, BS=%u, STmin=%u)\n",
                                          (unsigned)can_id, (unsigned)expected_fc_id, bs, stmin);
                            break;
                        } else if (fs == 1) { // Wait
                            continue;
                        } else { // Overflow / abort
                            Serial.printf("[CANTP FC] Overflow/Abort for 0x%03X\n", (unsigned)can_id);
                            return;
                        }
                    }
                }
            }
            if (!fc_received) {
                delay_us = 5000U;
            }
        } else {
            delayMicroseconds(600);
        }

        size_t offset = 6;
        uint8_t seq = 1;
        while (offset < total_len) {
            uint8_t cf[8] = { 0 };
            cf[0] = static_cast<uint8_t>(0x20 | (seq & 0x0F));
            size_t chunk = total_len - offset;
            if (chunk > 7) chunk = 7;
            memcpy(&cf[1], &payload[offset], chunk);
            send_can_frame(can_id, cf, 8);
            offset += chunk;
            seq = (seq + 1) & 0x0F;
            if (delay_us >= 1000) {
                delay(delay_us / 1000);
            } else {
                delayMicroseconds(delay_us);
            }
        }
    }
}

// Ford C2 Infotainment & Audio Master Broadcaster
// Derived directly from PowerPC VLE disassembly of NV4T-14C026-AE (MCU):
// - 0x1E6 (PDU 141 -> 0xA4FBC / 0x1EB98): Audio Power/Source status -> exits "Audio off"
// - 0x2F5 (PDU 99  -> 0xA56CA / 0x1ECF6): Entertainment mode/source index
// - 0x2B1 (CanTp ch3 -> 0x1F248 / 0x1D69C): ENTERTAIN_2 source/status string ('k')
// - 0x2B7 (CanTp ch6 -> 0x1F67A / 0x1D7DA): CM_3 Now Playing Title/Artist/Album ('y', 0x17)
static void send_c2_media_frames(bool send_text = true) {
    if (!g_twai_ok || g_ota_active) return;
    if (!g_bench_broadcast) return;   // vehicle-safe: no media/NM spoof on a live bus

    // 1. AUTOSAR / OSEK NM Keepalives
    uint8_t nm_apim_cannm[8] = { 0x94, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00 };
    uint8_t nm_acm_cannm[8]  = { 0x90, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00 };
    send_can_frame(0x594U, nm_apim_cannm, 8);
    send_can_frame(0x590U, nm_acm_cannm, 8);

    // 2. CAN 0x1E6 (Audio Power & ControlMirror Source)
    // FUN_000a4fb8 reads BE uint16 at shadow buf[2..3]:
    //   cVar1 = (h >> 9) & 0x7 = 2 (Audio ON)
    //   bit8  = (h >> 8) & 0x1 = 0
    //   cVar2 = h & 0xF        = 7 (cm_sync_media)
    //   h = (2 << 9) | 7 = 0x0407 -> data[2]=0x04, data[3]=0x07
    uint8_t f1e6[8] = { 0x00, 0x00, 0x04, 0x07, 0x00, 0x00, 0x00, 0x00 };
    send_can_frame(0x1E6U, f1e6, 8);

    // 3. CAN 0x2F5 (Entertainment Source / Band)
    // FUN_000a56ca reads BE uint16 at shadow buf[0..1]:
    //   val = (h >> 12) & 0xF = 7 (0xB0660[7]=2, 0xB0670[7]=6) -> SYNC Media
    //   val = (h >> 12) & 0xF = 8 (0xB0660[8]=2, 0xB0670[8]=7) -> Bluetooth Media Player
    //   sub = (h >> 3) & 0x1F = 2 (0xB0640[2]=1)
    //   h = (8 << 12) | (2 << 3) = 0x8010 -> data[0]=0x80, data[1]=0x10
    const bool is_bt = (strstr(g_media.app, "Bluetooth") != nullptr) || (strstr(g_media.app, "BT") != nullptr) || (strlen(g_media.app) == 0);
    const uint8_t band_h = is_bt ? 0x80U : 0x70U;
    uint8_t f2f5[8] = { band_h, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
    send_can_frame(0x2F5U, f2f5, 8);

    // 3b. CAN 0x3F1 (APIM Active Track & Number of Tracks)
    uint8_t f3f1[8];
    build_c2_0x3f1(f3f1);
    send_can_frame(0x3F1U, f3f1, 8);

    if (!send_text) return;

    // 4a. CAN 0x2B1 Mode 0 (CanTp ch3 -> ENTERTAIN_SYNC Track/Artist String for FG_Infotainment_Audio_Information)
    // ROM 0x1F248 unpacker branches to 0x1F2B0 when payload[0] == 0x00:
    // [0]=0x00 (Mode 0: Media Metadata), [1]=0x01 (Online), [2..]=String ("Title - Artist\0")
    {
        char meta_str[40] = { 0 };
        if (strlen(g_media.title) > 0) {
            if (strlen(g_media.artist) > 0 && strcmp(g_media.artist, "Unknown") != 0) {
                snprintf(meta_str, sizeof(meta_str), "%s - %s", g_media.title, g_media.artist);
            } else {
                snprintf(meta_str, sizeof(meta_str), "%s", g_media.title);
            }
        } else {
            snprintf(meta_str, sizeof(meta_str), "Spotify");
        }
        size_t mlen = strlen(meta_str);
        if (mlen > 35) mlen = 35;
        uint8_t p2b1_0[38] = { 0 };
        p2b1_0[0] = 0x00; // Mode 0: Media Metadata
        p2b1_0[1] = 0x01; // Online flag
        memcpy(&p2b1_0[2], meta_str, mlen);
        send_isotp_payload(0x2B1U, p2b1_0, 38);
        delay(8);
    }

    // 4b. CAN 0x2B1 Mode 2 (CanTp ch3 -> ENTERTAIN_2 Source Name Active)
    // ROM 0x1F248 unpacker branches to 0x1F27E when payload[0] == 0x02:
    // [0]=0x02 (Mode 2: Source Name Active), [1]=0x01 (Online), [2..]=Source Name ("Bluetooth Audio\0")
    {
        const char *src_name = (strlen(g_media.app) > 0 && strcmp(g_media.app, "System") != 0) ? g_media.app : "Bluetooth Audio";
        size_t slen = strlen(src_name);
        if (slen > 15) slen = 15;
        uint8_t p2b1[38] = { 0 };
        p2b1[0] = 0x02; // Source Name Active / Mode 2
        p2b1[1] = 0x01; // Online flag
        memcpy(&p2b1[2], src_name, slen);
        send_isotp_payload(0x2B1U, p2b1, 38);
        delay(8);
    }

    // 5. CAN 0x2B7 (CanTp ch6 -> CM_3 Now Playing Metadata)
    // ROM 0x1F67A unpacker & QNX SBUS_CONTROL_MIRROR_3_DATA handler:
    // [0] = 0x03 (SYNC Media Stream -> HMI_SYMB_VALUE_INFOTAINMENT_BASE_SYNC_STREAM)
    // [1..2] = Track number (BE uint16: 0x0001 -> infotainment_sync_media_track_number)
    // [3..42] = Artist Name (null-terminated string, 40 bytes -> infotainment_sync_media_artist_name)
    // [43..82] = Track Title (null-terminated string, 40 bytes -> infotainment_sync_media_track_title)
    {
        const char *title  = (strlen(g_media.title) > 0) ? g_media.title : "Ready";
        const char *artist = (strlen(g_media.artist) > 0 && strcmp(g_media.artist, "Unknown") != 0) ? g_media.artist : "Spotify";

        size_t tlen = strlen(title);  if (tlen > 39) tlen = 39;
        size_t alen = strlen(artist); if (alen > 39) alen = 39;

        uint8_t p2b7[83] = { 0 };
        p2b7[0] = 0x03; // SYNC Media Stream
        p2b7[1] = 0x00; // Track number MSB
        p2b7[2] = 0x01; // Track number LSB (Track 1)
        memcpy(&p2b7[3], artist, alen);
        memcpy(&p2b7[43], title, tlen);

        send_isotp_payload(0x2B7U, p2b7, 83);
    }
}

// ---------------------------------------------------------------------------
// Button learning + playback (v1.03). For the apps' "Car controls" page: learn which CAN
// message + bits a steering-wheel / audio / climate button changes, then replay it.
//   LEARN phase 1 (baseline): note every bit that changes with nobody touching anything
//     (counters, checksums, sensor values) = noise, per message ID.
//   LEARN phase 2 (press): the user presses the real button; record bits that change beyond
//     the noise, and the frame as it looked while pressed.
//   TX: only when button emulation is ON (off at every boot, separate from bench mode).
//     Takes the latest live frame for the ID (keeps counters right), sets only the
//     button's bits, sends it `repeat` times at the message's own interval.
#define LEARN_MAX_IDS 128
struct LearnSlot { uint16_t id; uint8_t dlc; uint8_t first[8]; uint8_t last[8]; uint8_t noise[8]; uint8_t mask[8]; uint8_t alt[8]; uint8_t edge[8][8]; uint16_t count; bool used; };
#define LEARN_EDGE_MIN 2    // a real press flips a bit this many times (press it ~3x)
#define LEARN_EDGE_MAX 20   // a counter / live-data bit flips far more - reject it
static LearnSlot g_learn[LEARN_MAX_IDS];
static volatile uint8_t g_learn_phase = 0;      // 0 idle, 1 baseline, 2 press
static uint32_t g_learn_until = 0, g_learn_start = 0, g_learn_len = 0;
static volatile bool g_btn_enabled = false;     // button emulation: OFF at boot
struct LiveSnap { uint16_t id; uint8_t data[8]; uint8_t dlc; uint32_t ms; };
static LiveSnap g_btx_live = {};
static struct { bool active; uint16_t id; uint8_t mask[8], value[8]; uint8_t left; uint16_t interval; uint32_t next, start; } g_btx = {};

// ---- Change-triggered bus capture (v1.04): record frames whose payload changed,
// for grabbing a fob / button sequence out of live bus traffic.
#define CAP_MAX 512
#define CAP_SEEN 160
struct CapFrame { uint16_t id; uint8_t dlc; uint8_t data[8]; uint16_t tRel; };
struct CapSeen  { uint16_t id; uint8_t data[8]; bool used; };
static CapFrame g_cap[CAP_MAX];
static CapSeen  g_cap_seen[CAP_SEEN];
static volatile bool g_cap_on = false;
static volatile uint16_t g_cap_count = 0;
static volatile bool g_cap_ovf = false;
static uint32_t g_cap_start = 0, g_cap_until = 0;

static void cap_reset() {
    g_cap_count = 0; g_cap_ovf = false;
    memset(g_cap_seen, 0, sizeof(g_cap_seen));
}
static void cap_feed(const twai_message_t& rx, uint32_t now) {
    if (g_cap_until && (int32_t)(now - g_cap_until) >= 0) { g_cap_on = false; return; }
    if (rx.extd || rx.identifier > 0x7FF) return;
    const uint16_t id = (uint16_t)rx.identifier;
    const uint8_t n = rx.data_length_code > 8 ? 8 : rx.data_length_code;
    // last-seen table (linear with a free slot) so periodic unchanged traffic is dropped
    CapSeen* s = nullptr;
    int free = -1;
    for (int i = 0; i < CAP_SEEN; i++) {
        if (g_cap_seen[i].used && g_cap_seen[i].id == id) { s = &g_cap_seen[i]; break; }
        if (free < 0 && !g_cap_seen[i].used) free = i;
    }
    bool changed = true;
    if (s) changed = memcmp(s->data, rx.data, n) != 0;
    else if (free >= 0) { s = &g_cap_seen[free]; s->used = true; s->id = id; }
    if (!s) return;                 // seen table full of other IDs; ignore
    if (!changed) return;
    memcpy(s->data, rx.data, n);
    if (g_cap_count >= CAP_MAX) { g_cap_ovf = true; return; }
    CapFrame& f = g_cap[g_cap_count++];
    f.id = id; f.dlc = n;
    memset(f.data, 0, 8); memcpy(f.data, rx.data, n);
    uint32_t d = now - g_cap_start;
    f.tRel = d > 65535 ? 65535 : (uint16_t)d;
}

// ===================== v1.14 Black-box recorder (feature 1) =====================
// A rolling RAM ring of the most recent received frames. On a trigger - a hard
// motion spike (impact/pothole), a manual /api/blackbox?trig=1, or the button -
// the ring is dumped to fab_store's "blackbox" collection on SD: pre-roll from the
// ring plus a ~2 s post-roll so the window around the event lands on the card.
// Recording is listen-only and never transmits.
#define BB_CAP 256
struct BbFrame { uint32_t id; uint32_t t; uint8_t dlc; uint8_t bus; uint8_t data[8]; };
// Heap-allocated on first use, NOT reserved in BSS at boot - a static array here
// starved the heap NimBLE needs and hung ble_bridge_begin() during setup.
static BbFrame*  g_bb = nullptr;
static bool      g_bb_oom = false;
static uint16_t  g_bb_head = 0;
static uint16_t  g_bb_count = 0;
static bool      g_bb_enabled = true;
static uint32_t  g_bb_events = 0;
static uint32_t  g_bb_last_trig = 0;
static uint32_t  g_bb_postroll_at = 0;   // when to run the post-roll flush (0 = none pending)
static uint32_t  g_bb_trig_t = 0;        // trigger timestamp (ms)
static float     g_bb_spike_g = 0.90f;   // AC-g deviation that auto-triggers a capture

static bool bb_ensure() {                      // allocate the ring once, after boot
    if (g_bb) return true;
    if (g_bb_oom) return false;
    g_bb = (BbFrame*)malloc(sizeof(BbFrame) * BB_CAP);
    if (!g_bb) { g_bb_oom = true; return false; }
    return true;
}

static inline void bb_feed(uint32_t id, uint8_t dlc, const uint8_t* d, uint8_t bus, uint32_t now) {
    if (!g_bb_enabled || !bb_ensure()) return;
    BbFrame& f = g_bb[g_bb_head];
    f.id = id; f.t = now; f.dlc = dlc <= 8 ? dlc : 8; f.bus = bus;
    memcpy(f.data, d, f.dlc);
    g_bb_head = (uint16_t)((g_bb_head + 1) % BB_CAP);
    if (g_bb_count < BB_CAP) g_bb_count++;
}

// Walk the ring oldest->newest and write frames with t > after_t (after_t==0 => all)
// as fab_store records into one RAM block, then one bulk SD append. A non-null
// reason prepends a trigger marker line (used for the pre-roll pass only).
static uint32_t bb_flush(uint32_t after_t, const char* reason) {
    if (!fab_store_ready() || !g_bb || !g_bb_count) return 0;
    // Scratch is sized to the live ring and taken from the heap for the flush only,
    // so it never sits in BSS (DRAM is tight once WiFi+BLE are up).
    size_t cap = (size_t)g_bb_count * 112 + 160;
    char* block = (char*)malloc(cap);
    if (!block) return 0;
    int o = 0; uint32_t n = 0;
    if (reason) {
        char body[72];
        snprintf(body, sizeof(body), "\"ev\":\"trigger\",\"why\":\"%s\",\"frames\":%u", reason, g_bb_count);
        o += fab_store_format(block + o, (int)cap - o, body);
        block[o++] = '\n';
    }
    uint16_t idx = (uint16_t)((g_bb_head + BB_CAP - g_bb_count) % BB_CAP);   // oldest
    for (uint16_t i = 0; i < g_bb_count; i++) {
        BbFrame& f = g_bb[idx];
        idx = (uint16_t)((idx + 1) % BB_CAP);
        if (after_t && f.t <= after_t) continue;
        char hex[17]; int h = 0;
        for (uint8_t b = 0; b < f.dlc; b++) h += snprintf(hex + h, sizeof(hex) - h, "%02X", f.data[b]);
        char body[88];
        snprintf(body, sizeof(body), "\"ms\":%lu,\"bus\":%u,\"id\":\"%03lX\",\"d\":\"%s\"",
                 (unsigned long)f.t, f.bus, (unsigned long)f.id, hex);
        if (o > (int)cap - 112) break;
        o += fab_store_format(block + o, (int)cap - o, body);
        block[o++] = '\n';
        n++;
    }
    if (o > 0) sdp_append_block("/fab/blackbox.jsonl", block, (size_t)o);
    free(block);
    return n;
}

static void bb_trigger(const char* reason, uint32_t now) {
    if (!fab_store_ready()) return;
    if (g_bb_last_trig && (now - g_bb_last_trig) < 3000) return;   // debounce bursts
    g_bb_last_trig = now; g_bb_trig_t = now; g_bb_events++;
    bb_flush(0, reason);                 // pre-roll: whole ring + marker
    g_bb_postroll_at = now + 2000;       // post-roll flush scheduled 2 s out
    Serial.printf("[BLACKBOX] trigger '%s' - %u frames pre-roll\n", reason, g_bb_count);
}

static void bb_service(uint32_t now) {
    if (g_bb_postroll_at && (int32_t)(now - g_bb_postroll_at) >= 0) {
        uint32_t n = bb_flush(g_bb_trig_t, nullptr);   // post-roll: frames after trigger
        g_bb_postroll_at = 0;
        Serial.printf("[BLACKBOX] post-roll %lu frames\n", (unsigned long)n);
    }
}

// ===================== v1.14 Frame replay from SD (feature 5) =====================
// Replays a recorded fab_store collection (e.g. "blackbox") back onto the bus.
// Every frame goes through send_can_frame(), which is bench-only and suppresses any
// ID a real node is already sending - so replay cannot disturb a live vehicle and
// requires bench broadcast to be explicitly enabled first.
#define REPLAY_MAX 400
struct RpFrame { uint32_t id; uint32_t ms; uint8_t dlc; uint8_t data[8]; };
static RpFrame*  g_rp = nullptr;             // heap-allocated on first replay, not BSS
static uint16_t  g_rp_n = 0, g_rp_i = 0;
static bool      g_rp_on = false;
static uint32_t  g_rp_start_ms = 0, g_rp_base_ms = 0;

static int rp_hexbytes(const char* s, uint8_t* out, int maxn) {
    int n = 0;
    while (n < maxn && isxdigit((unsigned char)s[0]) && isxdigit((unsigned char)s[1])) {
        auto nib = [](char c)->int { c = (char)tolower((unsigned char)c);
            return c <= '9' ? c - '0' : c - 'a' + 10; };
        out[n++] = (uint8_t)((nib(s[0]) << 4) | nib(s[1]));
        s += 2;
    }
    return n;
}

static int replay_load(const char* coll) {
    if (!g_rp) { g_rp = (RpFrame*)malloc(sizeof(RpFrame) * REPLAY_MAX); if (!g_rp) return 0; }
    const int CAP = 8192;                  // read window, from the heap (small-heap safe)
    char* buf = (char*)malloc(CAP);
    if (!buf) return 0;
    int rd = fab_read(coll, buf, CAP);
    if (rd <= 0) { free(buf); return 0; }
    g_rp_n = 0;
    char* save = nullptr;
    for (char* line = strtok_r(buf, "\n", &save); line && g_rp_n < REPLAY_MAX; line = strtok_r(nullptr, "\n", &save)) {
        const char* idp = strstr(line, "\"id\":\"");
        const char* dp  = strstr(line, "\"d\":\"");
        if (!idp || !dp) continue;                 // skip markers / non-frame records
        RpFrame& f = g_rp[g_rp_n];
        f.id  = (uint32_t)strtoul(idp + 6, nullptr, 16);
        const char* msp = strstr(line, "\"ms\":");
        f.ms  = msp ? (uint32_t)strtoul(msp + 5, nullptr, 10) : (uint32_t)(g_rp_n * 10);
        f.dlc = (uint8_t)rp_hexbytes(dp + 5, f.data, 8);
        g_rp_n++;
    }
    free(buf);                             // frames are copied into g_rp; buf no longer needed
    return g_rp_n;
}

static void replay_service(uint32_t now) {
    if (!g_rp_on || !g_rp) return;
    if (g_rp_i == 0) { g_rp_start_ms = now; g_rp_base_ms = g_rp[0].ms; }
    while (g_rp_i < g_rp_n) {
        int32_t rel = (int32_t)(g_rp[g_rp_i].ms - g_rp_base_ms);
        if (rel < 0) rel = 0;
        if (rel > 2000) rel = 2000;                // cap long gaps so a stall can't hang replay
        uint32_t due = g_rp_start_ms + (uint32_t)rel;
        if ((int32_t)(now - due) < 0) break;       // not due yet
        send_can_frame(g_rp[g_rp_i].id, g_rp[g_rp_i].data, g_rp[g_rp_i].dlc);
        g_rp_i++;
    }
    if (g_rp_i >= g_rp_n) { g_rp_on = false; Serial.printf("[REPLAY] done %u frames\n", g_rp_n); }
}

// ============== v1.14 Autolog session: double-tap to record everything ==============
// A double-tap on the dongle toggles a full logging session: every received CAN
// frame is streamed to /fab/autolog_can.jsonl (best-effort - buffered in RAM and
// flushed in bulk) and a once-per-second performance snapshot of every sensor goes
// to /fab/autolog_perf.jsonl. Double-tap again to stop. Listen-only; never transmits.
#define AL_CAP 4096          // small heap: tiny staging buffer, flush to SD often
#define AL_FLUSH_HI 3072
static bool      g_autolog = false;
static char*     g_al_buf = nullptr;
static int       g_al_len = 0;
static uint32_t  g_al_frames = 0, g_al_drops = 0;
static uint32_t  g_al_last_flush = 0, g_al_perf_at = 0;
static uint32_t  g_al_start_ms = 0, g_al_sessions = 0;

static void al_flush(uint32_t now) {
    if (g_al_buf && g_al_len > 0 && fab_store_ready()) {
        sdp_append_block("/fab/autolog_can.jsonl", g_al_buf, (size_t)g_al_len);
        g_al_len = 0;
    }
    g_al_last_flush = now;
}

static inline void al_feed(uint32_t id, uint8_t dlc, const uint8_t* d, uint8_t bus, uint32_t now) {
    if (!g_autolog || !g_al_buf) return;
    char hex[17]; int h = 0;
    for (uint8_t b = 0; b < dlc && b < 8; b++) h += snprintf(hex + h, sizeof(hex) - h, "%02X", d[b]);
    char body[88];
    snprintf(body, sizeof(body), "\"ms\":%lu,\"bus\":%u,\"id\":\"%03lX\",\"d\":\"%s\"",
             (unsigned long)now, bus, (unsigned long)id, hex);
    char line[160]; int ln = fab_store_format(line, sizeof(line), body); line[ln++] = '\n';
    if (g_al_len + ln > AL_CAP) { g_al_drops++; return; }   // full until the next flush; count the loss
    memcpy(g_al_buf + g_al_len, line, ln); g_al_len += ln; g_al_frames++;
}

static const char* get_twai_state_str();   // defined later; used by the perf snapshot

static void autolog_perf(uint32_t now) {
    twai_status_info_t st; bool okst = (twai_get_status_info(&st) == ESP_OK);
    char body[224];
    snprintf(body, sizeof(body),
        "\"ev\":\"perf\",\"up\":%lu,\"bus\":\"%s\",\"tx\":%lu,\"rx\":%lu,\"txdrop\":%lu,"
        "\"tec\":%u,\"rec\":%u,\"rxq\":%u,\"g\":%.2f,\"acg\":%.2f,\"volt\":%.1f,"
        "\"lin\":%lu,\"heap\":%lu,\"alf\":%lu,\"ald\":%lu",
        (unsigned long)(now - g_al_start_ms), get_twai_state_str(),
        (unsigned long)g_can_tx_count, (unsigned long)g_can_rx_count, (unsigned long)g_can_tx_drop,
        okst ? st.tx_error_counter : 0, okst ? st.rx_error_counter : 0, okst ? (unsigned)st.msgs_to_rx : 0,
        adxl_mag_g(), adxl_motion_level(), g_supply_v,
        (unsigned long)lin_sniff_count(), (unsigned long)ESP.getFreeHeap(),
        (unsigned long)g_al_frames, (unsigned long)g_al_drops);
    fab_append("autolog_perf", body);
}

static void autolog_start(uint32_t now) {
    if (g_autolog) return;
    if (!fab_store_ready()) { Serial.println("[AUTOLOG] no SD - cannot start"); return; }
    if (!g_al_buf) g_al_buf = (char*)malloc(AL_CAP);
    if (!g_al_buf) { Serial.println("[AUTOLOG] no heap - cannot start"); return; }
    g_al_len = 0; g_al_frames = 0; g_al_drops = 0;
    g_autolog = true; g_al_start_ms = now; g_al_last_flush = now; g_al_perf_at = now + 1000; g_al_sessions++;
    led2_set(LED_FAST);
    char body[64]; snprintf(body, sizeof(body), "\"ev\":\"autolog\",\"state\":\"start\",\"n\":%lu", (unsigned long)g_al_sessions);
    fab_log("I", "AUTOLOG", "session start");
    fab_append("autolog_perf", body);
    Serial.println("[AUTOLOG] START (double-tap) - recording CAN + perf to SD");
}

static void autolog_stop(uint32_t now) {
    if (!g_autolog) return;
    g_autolog = false;
    al_flush(now);
    autolog_perf(now);
    char body[80];
    snprintf(body, sizeof(body), "\"ev\":\"autolog\",\"state\":\"stop\",\"frames\":%lu,\"drops\":%lu",
             (unsigned long)g_al_frames, (unsigned long)g_al_drops);
    fab_append("autolog_perf", body);
    if (g_al_buf) { free(g_al_buf); g_al_buf = nullptr; }
    led2_set(LED_OFF);
    Serial.printf("[AUTOLOG] STOP - %lu frames, %lu drops\n", (unsigned long)g_al_frames, (unsigned long)g_al_drops);
}

static void autolog_service(uint32_t now) {
    if (!g_autolog) return;
    if (g_al_len >= AL_FLUSH_HI || (int32_t)(now - g_al_last_flush) >= 1000) al_flush(now);
    if ((int32_t)(now - g_al_perf_at) >= 0) { autolog_perf(now); g_al_perf_at = now + 1000; }
}

// Master logging switch (manual). ON: start the CAN+perf stream and let the black-box
// ring and tamper log run. OFF: stop everything. Works in CAR or BENCH mode.
static void set_logging(bool on, uint32_t now) {
    if (on == g_logging_on) return;
    g_logging_on = on;
    if (on) autolog_start(now); else autolog_stop(now);
    Serial.printf("[LOG] recording %s\n", on ? "ON" : "OFF");
}

static LearnSlot* learn_slot(uint16_t id, bool create) {
    for (int i = 0; i < LEARN_MAX_IDS; i++) if (g_learn[i].used && g_learn[i].id == id) return &g_learn[i];
    if (!create) return nullptr;
    for (int i = 0; i < LEARN_MAX_IDS; i++) if (!g_learn[i].used) { memset(&g_learn[i], 0, sizeof(LearnSlot)); g_learn[i].used = true; g_learn[i].id = id; return &g_learn[i]; }
    return nullptr;
}
static void learn_feed(const twai_message_t& rx, uint32_t now) {
    if (rx.extd || rx.identifier > 0x7FF || rx.identifier >= 0x700) return;   // skip diagnostics
    if (g_learn_phase && (int32_t)(now - g_learn_until) >= 0) { g_learn_phase = 0; return; }
    LearnSlot* s = learn_slot((uint16_t)rx.identifier, g_learn_phase == 1);
    if (!s) return;
    const uint8_t n = rx.data_length_code > 8 ? 8 : rx.data_length_code;
    if (!s->count) { memcpy(s->first, rx.data, n); memcpy(s->last, rx.data, n); s->dlc = n; }
    s->count++;
    if (g_learn_phase == 1) {
        // baseline (hands off): any bit that moves on its own is noise, masked out below
        for (int b = 0; b < n; b++) s->noise[b] |= (uint8_t)(rx.data[b] ^ s->first[b]);
    } else {
        // press: count RISING EDGES per non-noise bit. A real button bit leaves its
        // resting value only when pressed (a few edges); a counter / live-data bit
        // changes on nearly every frame (hundreds). That is what separates them.
        for (int b = 0; b < n; b++) {
            uint8_t offRest  = (uint8_t)((rx.data[b] ^ s->first[b]) & ~s->noise[b]);  // != rest now
            uint8_t wasRest  = (uint8_t)((s->last[b] ^ s->first[b]) & ~s->noise[b]);  // != rest last frame
            uint8_t rose     = (uint8_t)(offRest & ~wasRest);                         // newly off-rest = one press
            for (int bit = 0; bit < 8; bit++) if (rose & (1 << bit)) if (s->edge[b][bit] < 255) s->edge[b][bit]++;
            if (offRest) { s->mask[b] |= offRest; s->alt[b] = (uint8_t)((s->alt[b] & ~offRest) | (rx.data[b] & offRest)); }
        }
    }
    memcpy(s->last, rx.data, n);
}
static void btx_service(const twai_message_t* rx, uint32_t now) {
    if (rx && g_btx.active && rx->identifier == g_btx.id) {
        g_btx_live.id = (uint16_t)rx->identifier;
        memcpy(g_btx_live.data, rx->data, 8);
        g_btx_live.dlc = rx->data_length_code;
        g_btx_live.ms = now;
    }
    if (!g_btx.active || !g_btn_enabled || !g_twai_ok || g_ota_active) { if (!g_btn_enabled) g_btx.active = false; return; }
    if ((int32_t)(now - g_btx.next) < 0) return;
    twai_message_t m = {};
    m.identifier = g_btx.id;
    m.data_length_code = (g_btx_live.id == g_btx.id && g_btx_live.dlc) ? g_btx_live.dlc : 8;
    for (int b = 0; b < 8; b++) {
        uint8_t base = (g_btx_live.id == g_btx.id) ? g_btx_live.data[b] : 0;
        m.data[b] = (uint8_t)((base & ~g_btx.mask[b]) | (g_btx.value[b] & g_btx.mask[b]));
    }
    if (twai_transmit(&m, 0) == ESP_OK) g_can_tx_count++; else g_can_tx_drop++;
    if (--g_btx.left == 0) g_btx.active = false;
    g_btx.next = now + g_btx.interval;
}

static void service_twai(uint32_t now) {
    if (!g_twai_ok) return;
    bus_seen_age(now);
    // Runtime safety: if a real vehicle source appears for enough of sim's IDs
    // (e.g. the dongle was moved onto a car while broadcasting), stop at once.
    if (g_bench_broadcast && g_collide_count >= VPROOF_LIMIT) {
        g_bench_broadcast = false;
        g_mode_block = 1;
        Serial.println("[SAFETY] Live vehicle detected while broadcasting - bench sim AUTO-DISABLED");
    }
    if (g_btx.active) btx_service(nullptr, now);   // timed button frames

    // Drain RX FIFO: Catch genuine cluster responses (Odo 0x430, Fuel 0x434, Chime 0x225, NM 0x591, UDS 0x728)
    twai_message_t rx;
    while (twai_receive(&rx, 0) == ESP_OK) {
        g_rx_frames++;
        g_can_rx_count++;
        // Capture into sniffer ring buffer
        CanRxLogEntry &entry = g_can_rx_log[g_can_rx_log_head];
        entry.id = rx.identifier;
        entry.dlc = rx.data_length_code;
        memcpy(entry.data, rx.data, (rx.data_length_code <= 8) ? rx.data_length_code : 8);
        entry.timestamp_ms = now;
        g_can_rx_log_head = (g_can_rx_log_head + 1) % CAN_RX_LOG_CAPACITY;
        if (g_can_rx_log_count < CAN_RX_LOG_CAPACITY) g_can_rx_log_count++;
        bus_seen_mark((uint16_t)rx.identifier);   // always-on live-bus awareness
        if (g_logging_on) {
            bb_feed(rx.identifier, rx.data_length_code, rx.data, g_can_bus, now);   // black-box ring
            al_feed(rx.identifier, rx.data_length_code, rx.data, g_can_bus, now);   // autolog stream
        }
        if (g_learn_phase) learn_feed(rx, now);
        if (g_cap_on) cap_feed(rx, now);
        if (g_btx.active) btx_service(&rx, now);

        if (rx.identifier == g_uds_rx_id) {
            g_can_rx_count++;
            if (g_uds.awaiting && rx.data_length_code > 0) {
                uint8_t pci = rx.data[0] >> 4;
                if (pci == 0x0) {
                    // Single Frame (SF)
                    uint8_t sf_len = rx.data[0] & 0x0F;
                    if (sf_len > 0 && sf_len <= 7) {
                        // Check for NRC 0x78 (RequestCorrectlyReceived-ResponsePending / RCRRP)
                        // Sent during Flash Erase (0x14 Clear DTCs) or EEPROM Write (0x2E AsBuilt)
                        if (sf_len >= 3 && rx.data[1] == 0x7F && rx.data[3] == 0x78) {
                            g_uds.req_ms = millis(); // Reset timeout clock
                            g_uds.rcrrp_count++;
                            Serial.printf("[UDS] Cluster busy (NRC 0x78 for SID 0x%02X), extending wait...\n", rx.data[2]);
                            // Stay awaiting = true! Do not set rx_ready = true!
                        } else {
                            memcpy(g_uds.rx_buf, &rx.data[1], sf_len);
                            g_uds.rx_len = sf_len;
                            g_uds.rx_ready = true;
                            g_uds.awaiting = false;
                        }
                    }
                } else if (pci == 0x1) {
                    // First Frame (FF)
                    uint16_t total_len = ((static_cast<uint16_t>(rx.data[0] & 0x0F) << 8) | rx.data[1]);
                    g_uds.expected_len = (total_len < sizeof(g_uds.rx_buf)) ? total_len : sizeof(g_uds.rx_buf);
                    uint8_t first_chunk = (rx.data_length_code > 2) ? (rx.data_length_code - 2) : 0;
                    if (first_chunk > 6) first_chunk = 6;
                    memcpy(g_uds.rx_buf, &rx.data[2], first_chunk);
                    g_uds.rx_len = first_chunk;
                    g_uds.next_sn = 1;

                    // Send Flow Control (FC) Continue-To-Send (CTS) immediately to the requester
                    uint8_t fc[8] = { 0x30, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
                    send_can_frame(g_uds_tx_id, fc, 8U);
                } else if (pci == 0x2) {
                    // Consecutive Frame (CF)
                    uint8_t sn = rx.data[0] & 0x0F;
                    if (sn == g_uds.next_sn) {
                        g_uds.next_sn = (g_uds.next_sn + 1) & 0x0F;
                        uint8_t cf_len = (rx.data_length_code > 1) ? (rx.data_length_code - 1) : 0;
                        if (cf_len > 7) cf_len = 7;
                        uint16_t rem = (g_uds.expected_len > g_uds.rx_len) ? (g_uds.expected_len - g_uds.rx_len) : 0;
                        if (cf_len > rem) cf_len = rem;
                        if (g_uds.rx_len + cf_len <= sizeof(g_uds.rx_buf)) {
                            memcpy(&g_uds.rx_buf[g_uds.rx_len], &rx.data[1], cf_len);
                            g_uds.rx_len += cf_len;
                        }
                        if (g_uds.rx_len >= g_uds.expected_len) {
                            g_uds.rx_ready = true;
                            g_uds.awaiting = false;
                        }
                    }
                }
            }
        } else if (rx.identifier == 0x430U) {
            g_can_rx_count++;
            if (rx.data_length_code >= 4) {
                uint32_t odo = (static_cast<uint32_t>(rx.data[1]) << 16) |
                               (static_cast<uint32_t>(rx.data[2]) << 8)  |
                               static_cast<uint32_t>(rx.data[3]);
                if (odo > 0 && odo < 3000000U) {
                    g_sim.live_cluster_odo_km = odo;
                    g_sim.live_cluster_odo_rx_ms = now;
                }
            }
        } else if (rx.identifier == 0x225U) {
            g_can_rx_count++;
            g_cluster_225_dlc = rx.data_length_code;
            memcpy(g_cluster_225_data, rx.data, (rx.data_length_code <= 8) ? rx.data_length_code : 8);
            g_cluster_225_rx_ms = now;
        } else if (rx.identifier == 0x195U) {
            g_can_rx_count++;
            // Cluster sent IPCMediaControl / RDAP list action (e.g. user selected Audio source or requested list)
            // Immediately send 0x422 list handshake (DLC=8 with ParentListID) and burst media text
            uint8_t f422[8];
            const uint8_t parent_list = (rx.data_length_code >= 5) ? rx.data[4] : 0x45U;
            build_c2_0x422(f422, parent_list);
            send_can_frame(0x422U, f422, 8U);
            send_c2_media_frames(true); // Burst text and source name immediately so list populates without timeout!
            g_last_media_text_ms = now;
        } else if (rx.identifier == 0x2BFU || rx.identifier == 0x2B9U || rx.identifier == 0x53AU || rx.identifier == 0x27FU) {
            g_can_rx_count++;
            if (rx.identifier == 0x2BFU || rx.identifier == 0x53AU) {
                g_fc_2bf_count++;
                g_fc_2bf_last_ms = now;
                memcpy(g_fc_2bf_last, rx.data, (rx.data_length_code <= 8) ? rx.data_length_code : 8);
            } else {
                g_fc_2b9_count++;
                g_fc_2b9_last_ms = now;
                memcpy(g_fc_2b9_last, rx.data, (rx.data_length_code <= 8) ? rx.data_length_code : 8);
            }
            // Catch cluster ISO-TP Flow Control frames!
            static uint32_t s_last_fc_log = 0;
            if ((now - s_last_fc_log) >= 500U) {
                s_last_fc_log = now;
                Serial.printf("[CANTP FC] Cluster sent FC for ID 0x%03X: %02X %02X %02X\n",
                              static_cast<unsigned>(rx.identifier), rx.data[0], rx.data[1], rx.data[2]);
            }
        } else if (rx.identifier == 0x434U || rx.identifier == 0x591U) {
            g_can_rx_count++;
            static uint32_t s_last_cluster_log = 0;
            if ((now - s_last_cluster_log) >= 2000U) {
                s_last_cluster_log = now;
                Serial.printf("[C2 CLUSTER DETECTED] Cluster alive! Rx ID 0x%03X (DLC=%u)\n",
                              static_cast<unsigned>(rx.identifier), rx.data_length_code);
            }
        }
    }

    // Bus health check: If bus hardware tripped into BUS_OFF, auto-recover instantly (every 50ms)
    static uint32_t s_last_chk = 0;
    if ((now - s_last_chk) >= 50U) {
        s_last_chk = now;
        if (twai_get_status_info(&g_twai_status) == ESP_OK) {
            if (g_twai_status.state == TWAI_STATE_BUS_OFF) {
                Serial.println("[TWAI] BUS_OFF detected! Re-initializing standalone driver...");
                twai_initiate_recovery();
                delay(10);
                init_twai();
            }
        }
    }
}

// ============================================================================
// ============================================================================
// Master Cluster Cold-Wake Burst (ROM-Verified C2 Sequence)
// ============================================================================
static void send_wake_burst() {
    if (!g_bench_broadcast) return;   // vehicle-safe: no cold-wake spoof on a live bus
    uint8_t f[8];
    const uint32_t now = millis();

    // 1. AUTOSAR CanNm & OSEK NM Wake tokens (Target Node 0x91 IPC, Ring Active)
    // NOTE: Do NOT transmit 0x591 (that is the IPC's own OSEK NM TX ID!)
    build_c2_0x59e(true, f);       send_can_frame(0x59EU, f);
    build_osek_0x581(f);           send_can_frame(0x581U, f);
    build_c2_0x5b5(f);             send_can_frame(0x5B5U, f); // PSCM Alt Keepalive
    build_c2_nm_node(0x00U, f);    send_can_frame(0x500U, f); // PCM Keepalive
    build_c2_nm_node(0x16U, f);    send_can_frame(0x516U, f); // ABS Keepalive
    build_c2_nm_node(0x80U, f);    send_can_frame(0x580U, f); // BCM Keepalive
    build_c2_nm_node(0xA0U, f);    send_can_frame(0x5A0U, f); // TCU Keepalive
    build_c2_nm_node(0xB0U, f);    send_can_frame(0x5B0U, f); // PSCM Master Keepalive
    build_c2_nm_node(0xE0U, f);    send_can_frame(0x5E0U, f); // IPMA NM Keepalive

    // 2. Power Mode, Master Ignition & Subsystem Enable
    build_c2_0x048(f);             send_can_frame(0x048U, f); // Master Wakeup Token
    build_c2_0x080(f);             send_can_frame(0x080U, f); // Central Gateway / BCM Master Security Qualifier
    build_c2_0x044(f);             send_can_frame(0x044U, f); // Master LCD Display Enable
    build_c2_0x3b2(g_sim, now, f); send_can_frame(0x3B2U, f);
    build_c2_0x3b3(g_sim, now, f); send_can_frame(0x3B3U, f);
    build_c2_0x3b4(f);             send_can_frame(0x3B4U, f);
    build_c2_0x38a(f);             send_can_frame(0x38AU, f);
    build_c2_0x38d(f);             send_can_frame(0x38DU, f); // PATS & Steering Column Lock
    build_c2_0x43d(f);             send_can_frame(0x43DU, f); // Low Voltage DC/DC System Normal
    build_c2_0x167(g_sim, f);      send_can_frame(0x167U, f);
    build_c2_0x201(g_sim, f);      send_can_frame(0x201U, f); // Bench Powertrain Status
    build_c2_0x108(g_sim, f);      send_can_frame(0x108U, f); // Bench Tach
    build_c2_0x109(g_sim, f);      send_can_frame(0x109U, f); // Bench Engine Run / Park State
    build_c2_0x191(f);             send_can_frame(0x191U, f); // Park Interlock
    build_c2_0x20c(f);             send_can_frame(0x20CU, f); // AWD Torque Vectoring
    build_c2_0x0f8(g_sim, f);      send_can_frame(0x0F8U, f); // Bench Boost Frame
    build_c2_0x204(g_sim, f);      send_can_frame(0x204U, f);
    build_c2_0x202(g_sim, f);      send_can_frame(0x202U, f);

    // 3. Backlight & Master Graphics Enable (0x3C3 byte 4 0x07, byte 6 0xE0)
    build_c2_0x3c3(g_sim, f);      send_can_frame(0x3C3U, f);
    build_c2_0x484(f);             send_can_frame(0x484U, f); // IPMA Lane Keep Line Graphics

    // 4. Critical Safety, Chassis, Steering, Transmission & Shifter Controllers
    build_c2_0x04c(g_sim, f);      send_can_frame(0x04CU, f);
    build_c2_0x077(f);             send_can_frame(0x077U, f); // Primary EPAS Status (NV4T-14C026-AE Handle 0xAD)
    build_c2_0x07e(g_sim, f);      send_can_frame(0x07EU, f);
    build_c2_0x08b(f);             send_can_frame(0x08BU, f);
    build_c2_0x081(g_sim, now, f);
    send_can_frame(0x081U, f);
    send_can_frame(0x082U, f);
    send_can_frame(0x129U, f);
    build_c2_0x3ca(f);             send_can_frame(0x3CAU, f);
    build_c2_0x3d0(g_sim, f);      send_can_frame(0x3D0U, f); // C2 Cluster Theme Command
    static uint8_t s_epb_cnt = 0;
    build_c2_0x215(g_sim, s_epb_cnt++, f); send_can_frame(0x215U, f); // EPB Park Brake Status
    build_c2_0x217(f);             send_can_frame(0x217U, f);
    build_c2_0x171(g_sim, f);      send_can_frame(0x171U, f); // PRNDMS Display
    build_c2_0x230(g_sim, f);      send_can_frame(0x230U, f); // GSM Gear Lever Pos
    build_c2_0x165(g_sim, f);      send_can_frame(0x165U, f); // Brake Pedal / CC
    build_c2_0x345(f);             send_can_frame(0x345U, f); // CCD Suspension (Available)
    build_c2_0x3d7(f);             send_can_frame(0x3D7U, f);
    build_c2_0x44e(f);             send_can_frame(0x44EU, f);
    build_c2_0x261(g_sim, f);      send_can_frame(0x261U, f);
    uint8_t f4[4];
    build_c2_0x262(g_sim, f4);     send_can_frame(0x262U, f4, 4U);
    build_c2_0x42d(f);             send_can_frame(0x42DU, f);
    build_c2_0x424(g_sim, f);      send_can_frame(0x424U, f); // Fuel & DTE
    build_c2_0x156(g_sim, f);      send_can_frame(0x156U, f); // Coolant Temp
}

// ============================================================================
// Steering Wheel Button State & Instant Edge Transmitter (0x081)
// ============================================================================
static void clear_all_steer_buttons() {
    g_sim.btn_up_held    = false;
    g_sim.btn_down_held  = false;
    g_sim.btn_left_held  = false;
    g_sim.btn_right_held = false;
    g_sim.btn_ok_held    = false;
    g_sim.btn_back_held  = false;
    g_sim.btn_menu_held  = false;
    g_sim.btn_view_held  = false;
    g_sim.btn_up_until_ms    = 0U;
    g_sim.btn_down_until_ms  = 0U;
    g_sim.btn_left_until_ms  = 0U;
    g_sim.btn_right_until_ms = 0U;
    g_sim.btn_ok_until_ms    = 0U;
    g_sim.btn_back_until_ms  = 0U;
    g_sim.btn_menu_until_ms  = 0U;
    g_sim.btn_view_until_ms  = 0U;
}

static bool resolve_steer_btn(const String &key, bool **held_out, uint32_t **until_out) {
    struct BtnSlot { const char *name; bool *held; uint32_t *until; };
    const BtnSlot slots[] = {
        { "up",    &g_sim.btn_up_held,    &g_sim.btn_up_until_ms    },
        { "down",  &g_sim.btn_down_held,  &g_sim.btn_down_until_ms  },
        { "left",  &g_sim.btn_left_held,  &g_sim.btn_left_until_ms  },
        { "right", &g_sim.btn_right_held, &g_sim.btn_right_until_ms },
        { "ok",    &g_sim.btn_ok_held,    &g_sim.btn_ok_until_ms    },
        { "back",  &g_sim.btn_back_held,  &g_sim.btn_back_until_ms  },
        { "menu",  &g_sim.btn_menu_held,  &g_sim.btn_menu_until_ms  },
        { "view",  &g_sim.btn_view_held,  &g_sim.btn_view_until_ms  },
    };
    for (const auto &s : slots) {
        if (key.equalsIgnoreCase(s.name)) {
            *held_out  = s.held;
            *until_out = s.until;
            return true;
        }
    }
    return false;
}

static void trigger_c2_button_tx(uint32_t now) {
    // Watchdog auto-release after 6s prevents stuck keys if a Web GUI client drops mid-hold
    if ((g_sim.btn_up_held || g_sim.btn_down_held || g_sim.btn_left_held || g_sim.btn_right_held ||
         g_sim.btn_ok_held || g_sim.btn_back_held || g_sim.btn_menu_held || g_sim.btn_view_held) &&
        (now - g_sim.btn_hold_start_ms) >= 6000U) {
        g_sim.btn_up_held = g_sim.btn_down_held = g_sim.btn_left_held = g_sim.btn_right_held = false;
        g_sim.btn_ok_held = g_sim.btn_back_held = g_sim.btn_menu_held = g_sim.btn_view_held = false;
    }

    const bool any_btn = c2_any_steer_btn_active(g_sim, now);
    if (any_btn) {
        const bool is_new_press = !g_last_any_btn;
        // Transmit at 25ms interval (40 Hz) for robust cluster debounce filter detection
        if (is_new_press || (now - g_last_btn_tx_ms) >= 25U || g_last_btn_tx_ms == 0U) {
            g_btn_release_frames_needed = 4U;
            uint8_t frame81[8];
            build_c2_0x081(g_sim, now, frame81);
            send_can_frame(0x081U, frame81);
            send_can_frame(0x082U, frame81);
            send_can_frame(0x129U, frame81);
            g_last_btn_tx_ms = now;
        }
        g_last_any_btn = true;
    } else {
        if (g_last_any_btn) {
            // Immediate release zero-frame so cluster registers falling edge debounce release
            g_last_any_btn = false;
            g_btn_release_frames_needed = 4U;
            uint8_t frame[8] = {0};
            send_can_frame(0x081U, frame);
            send_can_frame(0x082U, frame);
            send_can_frame(0x129U, frame);
            g_last_btn_tx_ms = now;
            g_btn_release_frames_needed--;
        } else if (g_btn_release_frames_needed > 0U && (now - g_last_btn_tx_ms) >= 20U) {
            g_btn_release_frames_needed--;
            uint8_t frame[8] = {0};
            send_can_frame(0x081U, frame);
            send_can_frame(0x082U, frame);
            send_can_frame(0x129U, frame);
            g_last_btn_tx_ms = now;
        }
    }
}

// ============================================================================
// Telemetry Ingest: Direct Forza UDP Packets (Wireless Mode)
// ============================================================================
static void process_forza_udp_packet(const uint8_t *data, int len) {
    if (len < 232) {
        return;
    }

    g_udp_rx_count++;
    g_udp_last_len = len;
    memcpy(g_last_udp_pkt, data, (len < 384) ? len : 384);

    const ForzaSledData *sled = reinterpret_cast<const ForzaSledData *>(data);
    g_udp_raw_race_on = sled->is_race_on;
    g_udp_raw_rpm     = sled->current_engine_rpm;

    float speed_mps = 0.0f;
    float boost_psi = 0.0f;
    float fuel_pct  = 100.0f;
    float eng_tq_nm = 0.0f;
    uint8_t accel   = 0;
    uint8_t brake   = 0;
    uint8_t handbrake = 0;
    uint8_t gear    = 15; // default 'P'
    int8_t  steer   = 0;

    // Detect packet format dynamically by packet size
    if (len >= 324 && len < 330) {
        // Forza Horizon 4, 5 & 6 Dash Format (324 bytes)
        // Offset 232: 12-byte Horizon Category block (CarGroup, SmashableVelDiff, SmashableMass)
        // Offset 244: 12-byte World Coordinates (PositionX, PositionY, PositionZ)
        // All subsequent fields are shifted +12 bytes compared to FM7!
        g_udp_format_name = "Forza Horizon (324B)";

        speed_mps = *reinterpret_cast<const float *>(data + 256);
        eng_tq_nm = *reinterpret_cast<const float *>(data + 264);
        boost_psi = *reinterpret_cast<const float *>(data + 284);
        fuel_pct  = (*reinterpret_cast<const float *>(data + 288)) * 100.0f;

        accel     = data[315];
        brake     = data[316];
        handbrake = data[318];
        gear      = data[319];
        steer     = static_cast<int8_t>(data[320]);
    } else if (len >= 311 && len < 324) {
        // Forza Motorsport 7 Dash Format (311 bytes)
        // Offset 232: PositionX, PositionY, PositionZ
        // Offset 244: Speed, 272: Boost, 276: Fuel
        g_udp_format_name = "Forza Motorsport 7 (311B)";

        speed_mps = *reinterpret_cast<const float *>(data + 244);
        eng_tq_nm = *reinterpret_cast<const float *>(data + 252);
        boost_psi = *reinterpret_cast<const float *>(data + 272);
        fuel_pct  = (*reinterpret_cast<const float *>(data + 276)) * 100.0f;

        accel     = data[303];
        brake     = data[304];
        handbrake = data[306];
        gear      = data[307];
        steer     = static_cast<int8_t>(data[308]);
    } else if (len >= 331) {
        // Forza Motorsport 2023 Dash Format (331 bytes)
        g_udp_format_name = "Forza Motorsport 2023 (331B)";

        speed_mps = *reinterpret_cast<const float *>(data + 244);
        eng_tq_nm = *reinterpret_cast<const float *>(data + 252);
        boost_psi = *reinterpret_cast<const float *>(data + 272);
        fuel_pct  = (*reinterpret_cast<const float *>(data + 276)) * 100.0f;

        accel     = data[303];
        brake     = data[304];
        handbrake = data[306];
        gear      = data[307];
        steer     = static_cast<int8_t>(data[308]);
    } else {
        // Sled Format (232 bytes) - Compact Motion Platform mode
        g_udp_format_name = "Forza Sled (232B)";

        // Derive speed directly from 3D velocity vector (offsets 32, 36, 40)
        float vx = sled->velocity_x;
        float vy = sled->velocity_y;
        float vz = sled->velocity_z;
        speed_mps = sqrtf(vx * vx + vy * vy + vz * vz);

        // Approximate throttle from longitudinal acceleration
        if (sled->acceleration_z > 0.5f) {
            float a = (sled->acceleration_z / 8.0f) * 255.0f;
            accel = (a > 255.0f) ? 255 : static_cast<uint8_t>(a);
        }
        if (speed_mps < 0.5f) gear = 15; // 'P'
        else if (speed_mps < 10.0f) gear = 1;
        else if (speed_mps < 20.0f) gear = 2;
        else if (speed_mps < 32.0f) gear = 3;
        else if (speed_mps < 45.0f) gear = 4;
        else if (speed_mps < 60.0f) gear = 5;
        else gear = 6;
    }

    // Velocity Vector Fallback: if parsed speed is 0 or corrupted but car has real velocity
    float vx = sled->velocity_x;
    float vy = sled->velocity_y;
    float vz = sled->velocity_z;
    float v_mag = sqrtf(vx * vx + vy * vy + vz * vz);
    if ((speed_mps <= 0.05f || speed_mps > 150.0f) && v_mag > 0.1f && v_mag < 150.0f) {
        speed_mps = v_mag;
    }

    // Record raw diagnostic telemetry
    g_udp_raw_spd_mps = speed_mps;
    g_udp_raw_accel   = accel;
    g_udp_raw_brake   = brake;
    g_udp_raw_gear    = gear;

    // Auto-disengage manual slider override immediately when player drives on Xbox
    if (g_sim.manual_override && (accel > 15U || brake > 15U || speed_mps > 1.0f)) {
        g_sim.manual_override = false;
    }

    // Only update live dynamics if ignition is RUN
    if (g_sim.power_state == POWER_RUN && !g_sim.manual_override && !g_sim.needle_sweep_active) {
        float rpm = sled->current_engine_rpm;
        if (rpm < 0.0f) rpm = 0.0f;
        if (rpm > 15000.0f) rpm = 15000.0f;
        g_sim.rpm = static_cast<uint16_t>(rpm);

        if (speed_mps < 0.0f) speed_mps = 0.0f;
        g_sim.speed_kph_x100 = static_cast<uint16_t>(speed_mps * 360.0f);

        float map_kpa = (boost_psi + 14.696f) * 6.89476f;
        if (map_kpa < 20.0f) map_kpa = 20.0f;
        g_sim.boost_kpa_x10 = static_cast<uint16_t>(map_kpa * 10.0f);

        if (fuel_pct < 0.0f) fuel_pct = 0.0f;
        if (fuel_pct > 100.0f) fuel_pct = 100.0f;
        g_sim.fuel_pct = static_cast<uint8_t>(fuel_pct);

        g_sim.throttle_pct = static_cast<uint8_t>((accel * 100U) / 255U);
        g_sim.brake_pct    = static_cast<uint8_t>((brake * 100U) / 255U);

        // Normalize gear
        // In Forza: 0 = Reverse, 1..10 = Forward gears
        // C2 Cluster mapping: 0 = Reverse, 1..10 = M1..M10, 11 = Neutral, 13 = Drive, 15 = Park
        if (gear == 0) {
            g_sim.gear = 0; // Reverse
        } else if (gear >= 1 && gear <= 10) {
            g_sim.gear = gear; // 1..10
        } else if (speed_mps < 0.1f && accel == 0 && brake > 50) {
            g_sim.gear = 15; // Park
        } else {
            g_sim.gear = 13; // Drive
        }

        // E-brake telemetry disabled per user request so drifting does not trigger "Park Brake Off" cluster popup!
        g_sim.handbrake = g_sim.manual_handbrake ? 1U : 0U;

        // Steer angle (-127..+127 -> -45..+45 deg)
        g_sim.steer_deg_x10 = static_cast<int16_t>((steer * 450) / 127);

        // Live 4-Wheel Intelligent AWD Torque Vectoring from Forza per-wheel telemetry
        float ax = sled->acceleration_x;
        float az = sled->acceleration_z;
        float pos_tq = (eng_tq_nm > 0.0f) ? eng_tq_nm : (g_sim.throttle_pct * 6.5f);
        float base_demand = (g_sim.throttle_pct * 0.85f) + ((pos_tq / 800.0f) * 35.0f) + (fabsf(az) * 2.5f);
        if (base_demand > 100.0f) base_demand = 100.0f;

        // Drivetrain front/rear split (0=FWD, 1=RWD, 2=AWD)
        float front_share = 0.50f;
        float rear_share  = 0.50f;
        if (sled->drivetrain_type == 0) { // FWD
            front_share = 0.90f;
            rear_share  = 0.15f;
        } else if (sled->drivetrain_type == 1) { // RWD
            front_share = 0.15f;
            rear_share  = 0.95f;
        } else { // AWD: dynamic rearward transfer under launch/acceleration or front slip
            float front_slip = (fabsf(sled->tire_slip_ratio[0]) + fabsf(sled->tire_slip_ratio[1])) * 0.5f;
            float shift_rear = (az * 0.025f) + (front_slip * 0.20f);
            if (shift_rear < -0.25f) shift_rear = -0.25f;
            if (shift_rear >  0.35f) shift_rear =  0.35f;
            front_share = 0.55f - shift_rear;
            rear_share  = 0.55f + shift_rear;
        }

        // Per-wheel independent load & torque vectoring (0=FL, 1=FR, 2=RL, 3=RR)
        // Outside wheels under lateral G (ax) / steering + compressed suspension + tire slip get vectored torque
        float lat_bias = (ax / 12.0f) + (static_cast<float>(steer) / 254.0f);
        if (lat_bias < -0.45f) lat_bias = -0.45f;
        if (lat_bias >  0.45f) lat_bias =  0.45f;

        for (int w = 0; w < 4; ++w) {
            float axle_share = (w < 2) ? front_share : rear_share;
            bool is_left = (w == 0 || w == 2);
            // When turning right (steer > 0, ax > 0), left wheels are outside loaded wheels
            float lr_mult = is_left ? (1.0f + lat_bias) : (1.0f - lat_bias);
            float susp = sled->normalized_suspension_travel[w];
            if (susp < 0.0f) susp = 0.0f;
            if (susp > 1.5f) susp = 1.5f;
            float slip = fabsf(sled->tire_slip_ratio[w]);
            if (slip > 2.0f) slip = 2.0f;
            float comb = fabsf(sled->tire_combined_slip[w]);
            if (comb > 2.0f) comb = 2.0f;

            float w_pct = (base_demand * axle_share * lr_mult) * (0.65f + 0.70f * susp) + (slip * 18.0f) + (comb * 10.0f);
            if (g_sim.throttle_pct == 0U && speed_mps < 0.5f) {
                w_pct = 0.0f;
            }
            if (w_pct < 0.0f)   w_pct = 0.0f;
            if (w_pct > 100.0f) w_pct = 100.0f;
            g_sim.awd_wheel_pct[w] = static_cast<uint8_t>(w_pct);
        }

        float f_tq = ((g_sim.awd_wheel_pct[0] + g_sim.awd_wheel_pct[1]) * 0.5f) * 18.0f;
        float r_tq = ((g_sim.awd_wheel_pct[2] + g_sim.awd_wheel_pct[3]) * 0.5f) * 18.0f;
        if (f_tq > 1800.0f) f_tq = 1800.0f;
        if (r_tq > 1800.0f) r_tq = 1800.0f;
        g_sim.awd_front_tq_nm = static_cast<uint16_t>(f_tq);
        g_sim.awd_rear_tq_nm  = static_cast<uint16_t>(r_tq);
    }

    g_sim.race_active = (sled->is_race_on != 0);
    g_last_tele_ms = millis();
    g_tele_fps_cnt++;
}

// ============================================================================
// Telemetry Ingest: BeamNG.drive / Live for Speed OutGauge Packets (Port 4444)
// ============================================================================
static void process_beamng_outgauge_packet(const uint8_t *data, int len) {
    if (len < static_cast<int>(sizeof(BeamNGOutGaugePacket))) {
        return;
    }

    g_udp_rx_count++;
    g_udp_last_len = len;
    memcpy(g_last_udp_pkt, data, (len < 384) ? len : 384);

    const BeamNGOutGaugePacket *og = reinterpret_cast<const BeamNGOutGaugePacket *>(data);
    g_udp_format_name = "BeamNG OutGauge (96B)";
    g_udp_raw_race_on = 1;
    g_udp_raw_rpm     = og->rpm;
    g_udp_raw_spd_mps = og->speed;
    g_udp_raw_accel   = static_cast<uint8_t>(constrain(og->throttle * 255.0f, 0.0f, 255.0f));
    g_udp_raw_brake   = static_cast<uint8_t>(constrain(og->brake * 255.0f, 0.0f, 255.0f));
    g_udp_raw_gear    = og->gear;

    // Disengage manual slider override if player drives in game
    if (g_sim.manual_override && (og->throttle > 0.05f || og->brake > 0.05f || og->speed > 1.0f)) {
        g_sim.manual_override = false;
    }

    if (g_sim.power_state == POWER_RUN && !g_sim.manual_override && !g_sim.needle_sweep_active) {
        float rpm = og->rpm;
        if (rpm < 0.0f) rpm = 0.0f;
        if (rpm > 15000.0f) rpm = 15000.0f;
        g_sim.rpm = static_cast<uint16_t>(rpm);

        float speed_mps = og->speed;
        if (speed_mps < 0.0f) speed_mps = 0.0f;
        g_sim.speed_kph_x100 = static_cast<uint16_t>(speed_mps * 360.0f);

        // og->turbo is gauge pressure in bar. Convert to kPa absolute (MAP)
        float map_kpa = (og->turbo + 1.013f) * 100.0f;
        if (map_kpa < 20.0f) map_kpa = 20.0f;
        g_sim.boost_kpa_x10 = static_cast<uint16_t>(map_kpa * 10.0f);

        // Fuel percentage (0.0 .. 1.0)
        float fuel_pct = og->fuel * 100.0f;
        if (fuel_pct < 0.0f) fuel_pct = 0.0f;
        if (fuel_pct > 100.0f) fuel_pct = 100.0f;
        g_sim.fuel_pct = static_cast<uint8_t>(fuel_pct);

        // Coolant temperature
        float temp_c = og->engTemp;
        if (temp_c < 40.0f) temp_c = 40.0f;
        if (temp_c > 130.0f) temp_c = 130.0f;
        g_sim.coolant_temp_c = static_cast<uint8_t>(temp_c);

        g_sim.throttle_pct = static_cast<uint8_t>(constrain(og->throttle * 100.0f, 0.0f, 100.0f));
        g_sim.brake_pct    = static_cast<uint8_t>(constrain(og->brake * 100.0f, 0.0f, 100.0f));

        // Gear mapping:
        // OutGauge: 0 = Reverse, 1 = Neutral, 2 = 1st, 3 = 2nd, ..., 11 = 10th
        // C2 Cluster mapping: 0 = Reverse, 1..10 = M1..M10, 11 = Neutral, 13 = Drive, 15 = Park
        if (og->gear == 0) {
            g_sim.gear = 0; // Reverse
        } else if (og->gear == 1) {
            if (speed_mps < 0.1f && g_sim.brake_pct > 30U) {
                g_sim.gear = 15; // Park
            } else {
                g_sim.gear = 11; // Neutral
            }
        } else if (og->gear >= 2 && og->gear <= 11) {
            g_sim.gear = og->gear - 1; // 2 -> M1, 3 -> M2, etc.
        } else {
            g_sim.gear = 13; // Drive
        }

        // Keep handbrake disabled from game to avoid cluster popup, per user request
        g_sim.handbrake = g_sim.manual_handbrake ? 1U : 0U;

        // Tell-tale indicators from OutGauge flags
        g_sim.esc_icon      = (og->flags & OG_TC) != 0;
        g_sim.abs_icon      = (og->flags & OG_ABS) != 0;
        g_sim.oil_warn_icon = (og->flags & OG_OILWARN) != 0;
        g_sim.high_beam     = (og->flags & OG_FULLBEAM) != 0;

        // Smooth AWD torque display synthesized from throttle and speed
        uint8_t tq_pct = g_sim.throttle_pct;
        g_sim.awd_wheel_pct[0] = tq_pct;
        g_sim.awd_wheel_pct[1] = tq_pct;
        g_sim.awd_wheel_pct[2] = tq_pct;
        g_sim.awd_wheel_pct[3] = tq_pct;
        g_sim.awd_front_tq_nm  = static_cast<uint16_t>(tq_pct * 12.0f);
        g_sim.awd_rear_tq_nm   = static_cast<uint16_t>(tq_pct * 12.0f);
    }

    g_sim.race_active = true;
    g_last_tele_ms = millis();
    g_tele_fps_cnt++;
}

// ============================================================================
// Telemetry Ingest: Project CARS 2 / Automobilista 2 Packets (Port 5606)
// ============================================================================
static void process_pcars2_packet(const uint8_t *data, int len) {
    if (len < 12) {
        return;
    }

    g_udp_rx_count++;
    g_udp_last_len = len;
    g_last_tele_ms = millis();

    // Check for Project CARS 1 format (1367 bytes)
    if (len >= 1340) {
        memcpy(g_last_udp_pkt, data, (len < 384) ? len : 384);
        g_udp_format_name = "Project CARS 1 (1367B)";
        g_udp_raw_race_on = 1;
        float speed_mps = *reinterpret_cast<const float *>(data + 120);
        uint16_t rpm = *reinterpret_cast<const uint16_t *>(data + 124);
        int8_t gear_raw = *reinterpret_cast<const int8_t *>(data + 128);
        uint8_t throttle = data[6];
        uint8_t brake = data[7];

        g_udp_raw_rpm     = rpm;
        g_udp_raw_spd_mps = speed_mps;
        g_udp_raw_accel   = throttle;
        g_udp_raw_brake   = brake;
        g_udp_raw_gear    = gear_raw & 0x0F;

        if (g_sim.power_state == POWER_RUN && !g_sim.manual_override && !g_sim.needle_sweep_active) {
            if (rpm > 15000) rpm = 15000;
            g_sim.rpm = rpm;
            if (speed_mps < 0.0f) speed_mps = 0.0f;
            g_sim.speed_kph_x100 = static_cast<uint16_t>(speed_mps * 360.0f);
            g_sim.throttle_pct = static_cast<uint8_t>((throttle * 100U) / 255U);
            g_sim.brake_pct    = static_cast<uint8_t>((brake * 100U) / 255U);

            uint8_t g = gear_raw & 0x0F;
            if (g == 15) {
                g_sim.gear = 0; // Reverse
            } else if (g == 0) {
                g_sim.gear = (speed_mps < 0.1f && g_sim.brake_pct > 30U) ? 15 : 11;
            } else if (g >= 1 && g <= 10) {
                g_sim.gear = g;
            } else {
                g_sim.gear = 13;
            }

            g_sim.handbrake = g_sim.manual_handbrake ? 1U : 0U;
            uint8_t tq_pct = g_sim.throttle_pct;
            g_sim.awd_wheel_pct[0] = tq_pct;
            g_sim.awd_wheel_pct[1] = tq_pct;
            g_sim.awd_wheel_pct[2] = tq_pct;
            g_sim.awd_wheel_pct[3] = tq_pct;
            g_sim.awd_front_tq_nm  = static_cast<uint16_t>(tq_pct * 12.0f);
            g_sim.awd_rear_tq_nm   = static_cast<uint16_t>(tq_pct * 12.0f);
        }
        g_sim.race_active = true;
        return;
    }

    // Project CARS 2 / Automobilista 2 format
    const PCars2TelemetryHeader *hdr = reinterpret_cast<const PCars2TelemetryHeader *>(data);
    // In PCars2 SMS protocol, packet_type == 0 is eCarPhysics (sTelemetryData)
    if ((hdr->packet_type & 0x07) != 0 || len < 500) {
        return; // Other packet types (timings, participants) already registered in counter
    }

    memcpy(g_last_udp_pkt, data, (len < 384) ? len : 384);

    const PCars2TelemetryData *p = reinterpret_cast<const PCars2TelemetryData *>(data);
    g_udp_format_name = "Project CARS 2 / AMS2";
    g_udp_raw_race_on = 1;
    g_udp_raw_rpm     = p->rpm;
    g_udp_raw_spd_mps = p->speed;
    g_udp_raw_accel   = p->unfiltered_throttle;
    g_udp_raw_brake   = p->unfiltered_brake;
    g_udp_raw_gear    = p->gear_num_gears & 0x0F;

    if (g_sim.manual_override && (p->unfiltered_throttle > 15U || p->unfiltered_brake > 15U || p->speed > 1.0f)) {
        g_sim.manual_override = false;
    }

    if (g_sim.power_state == POWER_RUN && !g_sim.manual_override && !g_sim.needle_sweep_active) {
        float rpm = p->rpm;
        if (rpm < 0.0f) rpm = 0.0f;
        if (rpm > 15000.0f) rpm = 15000.0f;
        g_sim.rpm = static_cast<uint16_t>(rpm);

        float speed_mps = p->speed;
        if (speed_mps < 0.0f) speed_mps = 0.0f;
        g_sim.speed_kph_x100 = static_cast<uint16_t>(speed_mps * 360.0f);

        // Boost amount in PCars2: 0..100% or bar * 100
        float boost_bar = p->boost_amount / 100.0f;
        float map_kpa = (boost_bar + 1.013f) * 100.0f;
        if (map_kpa < 20.0f) map_kpa = 20.0f;
        g_sim.boost_kpa_x10 = static_cast<uint16_t>(map_kpa * 10.0f);

        // Fuel percentage
        float fuel_pct = 100.0f;
        if (p->fuel_capacity > 0) {
            fuel_pct = (p->fuel_level / static_cast<float>(p->fuel_capacity)) * 100.0f;
        } else if (p->fuel_level <= 1.0f && p->fuel_level >= 0.0f) {
            fuel_pct = p->fuel_level * 100.0f;
        }
        if (fuel_pct < 0.0f) fuel_pct = 0.0f;
        if (fuel_pct > 100.0f) fuel_pct = 100.0f;
        g_sim.fuel_pct = static_cast<uint8_t>(fuel_pct);

        // Coolant temperature
        int16_t temp_c = p->water_temp_celsius;
        if (temp_c < 40) temp_c = 40;
        if (temp_c > 130) temp_c = 130;
        g_sim.coolant_temp_c = static_cast<uint8_t>(temp_c);

        g_sim.throttle_pct = static_cast<uint8_t>((p->unfiltered_throttle * 100U) / 255U);
        g_sim.brake_pct    = static_cast<uint8_t>((p->unfiltered_brake * 100U) / 255U);

        // Gear in PCars2:
        // low nibble: 0 = Neutral, 15 = Reverse, 1..10 = Forward gears
        uint8_t gear = p->gear_num_gears & 0x0F;
        if (gear == 15) {
            g_sim.gear = 0; // Reverse
        } else if (gear == 0) {
            if (speed_mps < 0.1f && g_sim.brake_pct > 30U) {
                g_sim.gear = 15; // Park
            } else {
                g_sim.gear = 11; // Neutral
            }
        } else if (gear >= 1 && gear <= 10) {
            g_sim.gear = gear; // 1 -> M1, 2 -> M2, etc.
        } else {
            g_sim.gear = 13; // Drive
        }

        // Steering angle
        g_sim.steer_deg_x10 = static_cast<int16_t>((p->steering * 450) / 127);

        // Car flags: Bit 0 = Headlights, Bit 2 = Engine Warning
        g_sim.low_beam = (p->car_flags & 0x01) != 0;
        g_sim.mil_icon = (p->car_flags & 0x04) != 0;

        // Keep handbrake disabled from game to avoid cluster popup, per user request
        g_sim.handbrake = g_sim.manual_handbrake ? 1U : 0U;

        // AWD torque vectoring synthesized from throttle
        uint8_t tq_pct = g_sim.throttle_pct;
        g_sim.awd_wheel_pct[0] = tq_pct;
        g_sim.awd_wheel_pct[1] = tq_pct;
        g_sim.awd_wheel_pct[2] = tq_pct;
        g_sim.awd_wheel_pct[3] = tq_pct;
        g_sim.awd_front_tq_nm  = static_cast<uint16_t>(tq_pct * 12.0f);
        g_sim.awd_rear_tq_nm   = static_cast<uint16_t>(tq_pct * 12.0f);
    }

    g_sim.race_active = true;
    g_last_tele_ms = millis();
    g_tele_fps_cnt++;
}

// ============================================================================
// Telemetry Ingest: Wired USB Serial Frames (Wired Mode)
// ============================================================================
// --- Serial WiFi recovery: type these in any serial terminal at 115200. Lets the
// user restore WiFi over the USB cable when the AP portal can't be reached. The
// password is typed locally and only travels down the USB wire.
//   $SSID=YourNetwork
//   $PASS=YourPassword
//   $GO            (saves STA mode + creds to NVS and reboots)
//   $SHOW          (prints current mode / ssid / ip)
static char g_rec_ssid[33] = "";
static char g_rec_pass[65] = "";
static void handle_serial_cmd(const char* c) {
    if (!strncmp(c, "SSID=", 5)) {
        strncpy(g_rec_ssid, c + 5, sizeof(g_rec_ssid) - 1); g_rec_ssid[sizeof(g_rec_ssid) - 1] = 0;
        Serial.printf("[CMD] SSID set (%d chars)\n", (int)strlen(g_rec_ssid));
    } else if (!strncmp(c, "PASS=", 5)) {
        strncpy(g_rec_pass, c + 5, sizeof(g_rec_pass) - 1); g_rec_pass[sizeof(g_rec_pass) - 1] = 0;
        Serial.printf("[CMD] PASS set (%d chars)\n", (int)strlen(g_rec_pass));
    } else if (!strcmp(c, "GO")) {
        if (!g_rec_ssid[0]) { Serial.println("[CMD] no SSID yet - send $SSID=yourwifi first"); return; }
        g_prefs.begin("forzac2_wifi", false);
        g_prefs.putUChar("mode", 1);
        g_prefs.putString("ssid", g_rec_ssid);
        g_prefs.putString("pass", g_rec_pass);
        g_prefs.end();
        Serial.printf("[CMD] saved '%s' + STA mode. Rebooting...\n", g_rec_ssid);
        delay(300); ESP.restart();
    } else if (!strcmp(c, "SHOW")) {
        Serial.printf("[CMD] mode=%u ssid='%s' ip=%s\n", g_wifi_mode, g_sta_ssid.c_str(),
                      WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString().c_str() : "(AP)");
    } else {
        Serial.printf("[CMD] unknown '%s' - use $SSID= $PASS= $GO $SHOW\n", c);
    }
}

static void process_serial_byte(uint8_t byte) {
    // ASCII command channel (prefix '$'), kept separate from the binary telemetry
    // stream below. Once '$' is seen, bytes accumulate until newline regardless of
    // value, so SSID/password can contain anything.
    static char s_cmd[160]; static uint8_t s_cmd_len = 0; static bool s_in_cmd = false;
    if (!s_in_cmd && g_rx_idx == 0 && byte == '$') { s_in_cmd = true; s_cmd_len = 0; return; }
    if (s_in_cmd) {
        if (byte == '\n' || byte == '\r') { s_cmd[s_cmd_len] = 0; if (s_cmd_len) handle_serial_cmd(s_cmd); s_in_cmd = false; s_cmd_len = 0; }
        else if (s_cmd_len < sizeof(s_cmd) - 1) s_cmd[s_cmd_len++] = (char)byte;
        return;
    }

    if (g_rx_idx == 0) {
        if (byte == SIM_PROTO_MAGIC_0) {
            g_rx_buf[0] = byte;
            g_rx_idx = 1;
        }
        return;
    }

    if (g_rx_idx == 1) {
        if (byte == SIM_PROTO_MAGIC_1) {
            g_rx_buf[1] = byte;
            g_rx_idx = 2;
        } else {
            g_rx_idx = 0;
        }
        return;
    }

    g_rx_buf[g_rx_idx++] = byte;

    if (g_rx_idx == sizeof(SimTelemetryFrame)) {
        const SimTelemetryFrame *frame = reinterpret_cast<const SimTelemetryFrame *>(g_rx_buf);
        if (frame->tail0 == SIM_PROTO_TAIL_0 && frame->tail1 == SIM_PROTO_TAIL_1) {
            uint8_t cs = sim_calc_checksum(reinterpret_cast<const uint8_t *>(&frame->data), sizeof(SimTelemetryPayload));
            if (cs == frame->checksum) {
                if (g_sim.power_state == POWER_RUN && !g_sim.manual_override && !g_sim.needle_sweep_active) {
                    g_sim.rpm            = frame->data.rpm;
                    g_sim.speed_kph_x100 = static_cast<uint16_t>(frame->data.speed_kph_x10 * 10U);
                    g_sim.gear           = frame->data.gear;
                    g_sim.throttle_pct   = frame->data.throttle_pct;
                    g_sim.brake_pct      = frame->data.brake_pct;
                    g_sim.handbrake      = g_sim.manual_handbrake ? 1U : 0U;
                    g_sim.boost_kpa_x10  = frame->data.boost_kpa_x10;
                    g_sim.fuel_pct       = frame->data.fuel_pct;
                    g_sim.steer_deg_x10  = frame->data.steer_deg_x10;
                    g_sim.coolant_temp_c = frame->data.coolant_temp_c;
                    g_sim.awd_rear_tq_nm = frame->data.awd_rear_tq_nm;
                }
                g_sim.race_active = (frame->data.flags & 0x08) != 0;
                g_last_tele_ms = millis();
                g_tele_fps_cnt++;
            }
        }
        g_rx_idx = 0;
    }
}

// ============================================================================
// Web Server REST API & Chunked HTML Delivery
// ============================================================================
static const char *get_twai_state_str() {
    if (!g_twai_ok) return "OFFLINE";
    switch (g_twai_status.state) {
        case TWAI_STATE_BUS_OFF:    return "BUS_OFF";
        case TWAI_STATE_RECOVERING: return "RECOVER";
        case TWAI_STATE_STOPPED:    return "STOPPED";
        case TWAI_STATE_RUNNING:
            return "OK";
        default: return "UNKNOWN";
    }
}

static void note_web_client() { g_web_client = g_server.client().remoteIP(); g_web_ms = millis(); }
// Small page served while Bluetooth is on (CAR mode, ~9KB free heap). The full 121KB
// sim GUI can't be streamed reliably at that heap, so here we show status + the two
// toggles and let the user drop into Bench (which frees ~25KB) to get the full UI.
static const char PAGE_COMPACT_HTML[] PROGMEM = R"HTML(<!DOCTYPE html><html><head>
<meta name="viewport" content="width=device-width,initial-scale=1"><title>FAB Dongle</title>
<style>body{font-family:system-ui,Arial;background:#0d1117;color:#e6edf3;margin:0;padding:16px}
h2{margin:.2rem 0}.m{color:#8b949e;font-size:.85rem}
button{display:block;width:100%;padding:14px;margin:10px 0;border:1px solid #30363d;border-radius:8px;background:#161b22;color:#e6edf3;font-size:1rem;cursor:pointer}
button.on{border-color:#ff6b6b;color:#ff6b6b}pre{background:#161b22;padding:10px;border-radius:8px;white-space:pre-wrap;font-size:.8rem}</style></head>
<body><h2>FAB Dongle <span id="v"></span></h2>
<p class="m">Compact view - Bluetooth is on so memory is tight. Switch to Bench to free ~25KB and load the full sim controller.</p>
<button id="mb" onclick="mode()">Switch to BENCH SIM (drops Bluetooth)</button>
<button id="lb" onclick="lg()">Start Logging</button>
<pre id="st">loading...</pre>
<script>
async function gj(u){return await (await fetch(u)).json()}
async function rf(){try{var s=await gj('/api/status');v.textContent=(s.version||'').split(' ')[0];
lb.textContent=s.logging?'Stop Logging':'Start Logging';lb.className=s.logging?'on':'';
st.textContent='heap '+s.heap+' B | wifi '+s.sta_ip+' | CAN '+s.can_state+' | SD '+(s.sd_ok?'ok':'no')+' | BLE '+(s.ble?'on':'off')+' | logging '+(s.logging?'ON':'off');}catch(e){}}
async function mode(){if(!confirm('Switch to BENCH mode?\n\nThe dongle reboots (~6s) into bench mode: Bluetooth off, full sim GUI loads. Switch back any time from the full GUI. It does NOT broadcast until you turn it on there.'))return;mb.textContent='rebooting into Bench (~6s)...';try{await fetch('/api/mode?set=bench')}catch(e){};setTimeout(function(){location.reload()},7000);}
async function lg(){var s=await gj('/api/status');await fetch('/api/log?on='+(s.logging?0:1));rf();}
rf();setInterval(rf,2000);
</script></body></html>)HTML";

static void handle_root() {
    note_web_client();
    g_server.sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
    g_server.sendHeader("Pragma", "no-cache");
    g_server.sendHeader("Expires", "0");
    // While BLE is up (CAR mode) free heap is ~9KB - too little to stream the 121KB sim
    // GUI without the connection stalling and hanging the loop. Serve the compact page
    // instead. The full UI is served only when BLE is off (BENCH or AP mode, ~37KB free).
    if (g_ble_started) {
        g_server.send_P(200, "text/html; charset=utf-8", PAGE_COMPACT_HTML);
        return;
    }
    const char* p = PAGE_INDEX_HTML;
    size_t total = strlen_P(p);
    g_server.setContentLength(total);
    g_server.send(200, "text/html; charset=utf-8", "");     // status + headers (Content-Length)
    for (size_t off = 0; off < total; off += 4096) {
        size_t n = total - off; if (n > 4096) n = 4096;
        g_server.sendContent_P(p + off, n);                 // size-aware PROGMEM send
        yield();                                            // let WiFi/TCP drain the piece
    }
}

static void handle_favicon() {
    g_server.send(204, "text/plain", "");
}

static void handle_not_found() {
    handle_root();
}

static void handle_api_sim_profile() {
    if (g_server.hasArg("profile")) {
        uint8_t prof = static_cast<uint8_t>(g_server.arg("profile").toInt());
        if (prof < SIM_PROFILE_COUNT) {
            g_sim_profile = prof;
            g_prefs.begin("forzac2_sim", false);
            g_prefs.putUChar("profile", g_sim_profile);
            g_prefs.end();
            Serial.printf("[SIM] Telemetry Profile Switched: %u (%s)\n",
                          g_sim_profile, sim_profile_name(g_sim_profile));
        }
    }
    char json[128];
    snprintf(json, sizeof(json), "{\"ok\":true,\"profile\":%u,\"name\":\"%s\"}",
             g_sim_profile, sim_profile_name(g_sim_profile));
    g_server.sendHeader("Cache-Control", "no-store");
    g_server.send(200, "application/json", json);
}

static void handle_api_can_rx() {
    String json = "{\"count\":" + String(g_can_rx_log_count) + ",\"frames\":[";
    size_t start = (g_can_rx_log_count < CAN_RX_LOG_CAPACITY) ? 0 : g_can_rx_log_head;
    for (size_t i = 0; i < g_can_rx_log_count; i++) {
        size_t idx = (start + i) % CAN_RX_LOG_CAPACITY;
        const CanRxLogEntry &e = g_can_rx_log[idx];
        if (i > 0) json += ",";
        char id_str[10];
        snprintf(id_str, sizeof(id_str), "0x%03X", static_cast<unsigned>(e.id));
        json += "{\"id\":\"" + String(id_str) + "\",\"dlc\":" + String(e.dlc) + ",\"data\":\"";
        for (uint8_t b = 0; b < e.dlc && b < 8; b++) {
            if (b > 0) json += " ";
            char h[3];
            snprintf(h, sizeof(h), "%02X", e.data[b]);
            json += h;
        }
        json += "\",\"age_ms\":" + String(millis() - e.timestamp_ms) + "}";
    }
    json += "]}";
    g_server.sendHeader("Cache-Control", "no-store");
    g_server.send(200, "application/json", json);
}

// Live Media / "Now Playing" Endpoint (/api/media)
static void handle_api_media() {
    bool title_changed = false;
    if (g_server.hasArg("title")) {
        String t = g_server.arg("title");
        t.trim();
        if (t.length() > 0 && strcmp(g_media.title, t.c_str()) != 0) {
            strncpy(g_media.title, t.c_str(), sizeof(g_media.title) - 1);
            g_media.title[sizeof(g_media.title) - 1] = '\0';
            title_changed = true;
        }
    }
    if (g_server.hasArg("artist")) {
        String a = g_server.arg("artist");
        a.trim();
        strncpy(g_media.artist, a.c_str(), sizeof(g_media.artist) - 1);
        g_media.artist[sizeof(g_media.artist) - 1] = '\0';
    }
    if (g_server.hasArg("album")) {
        String al = g_server.arg("album");
        al.trim();
        strncpy(g_media.album, al.c_str(), sizeof(g_media.album) - 1);
        g_media.album[sizeof(g_media.album) - 1] = '\0';
    }
    if (g_server.hasArg("app")) {
        String ap = g_server.arg("app");
        ap.trim();
        if (ap.indexOf("Spotify") >= 0) {
            strncpy(g_media.app, "Spotify", sizeof(g_media.app) - 1);
        } else if (ap.indexOf("Chrome") >= 0) {
            strncpy(g_media.app, "Chrome", sizeof(g_media.app) - 1);
        } else {
            strncpy(g_media.app, ap.c_str(), sizeof(g_media.app) - 1);
        }
        g_media.app[sizeof(g_media.app) - 1] = '\0';
    }
    if (g_server.hasArg("status")) {
        String s = g_server.arg("status");
        s.toLowerCase();
        g_media.playing = (s == "playing" || s == "1" || s == "true");
    }

    if (title_changed) {
        g_media.updated_ms = millis();
        g_media_toast_until_ms = millis() + 5000U;
        g_last_media_text_ms = millis();
        send_c2_media_frames(true);
        Serial.printf("[MEDIA] Track Changed: \"%s\" by \"%s\" (%s) [State: %s]\n",
                      g_media.title, g_media.artist, g_media.app,
                      g_media.playing ? "Playing" : "Paused");
    }

    String safe_t = g_media.title;
    safe_t.replace("\\", "\\\\"); safe_t.replace("\"", "\\\"");
    String safe_a = g_media.artist;
    safe_a.replace("\\", "\\\\"); safe_a.replace("\"", "\\\"");
    String safe_al = g_media.album;
    safe_al.replace("\\", "\\\\"); safe_al.replace("\"", "\\\"");
    String safe_ap = g_media.app;
    safe_ap.replace("\\", "\\\\"); safe_ap.replace("\"", "\\\"");

    char json[512];
    snprintf(json, sizeof(json),
             "{\"ok\":true,\"title\":\"%s\",\"artist\":\"%s\",\"album\":\"%s\",\"app\":\"%s\",\"playing\":%s}",
             safe_t.c_str(), safe_a.c_str(), safe_al.c_str(), safe_ap.c_str(),
             g_media.playing ? "true" : "false");
    g_server.sendHeader("Cache-Control", "no-store");
    g_server.send(200, "application/json", json);
}

static void handle_api_status() {
    note_web_client();
    if (g_twai_ok) {
        twai_get_status_info(&g_twai_status);
    }
    float speed_kph = g_sim.speed_kph_x100 / 100.0f;
    float speed_mph = speed_kph * 0.621371f;
    float boost_psi = ((g_sim.boost_kpa_x10 / 10.0f) / 6.89476f) - 14.696f;
    if (boost_psi < 0.0f) boost_psi = 0.0f;

    const uint32_t cur_ms = millis();
    bool forza_online = (g_last_tele_ms > 0U) && (cur_ms < g_last_tele_ms || (cur_ms - g_last_tele_ms) < 2000U);
    String ap_ip = WiFi.softAPIP().toString();
    String sta_ip = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP().toString() : String("0.0.0.0");

    String safe_ssid = g_sta_ssid;
    safe_ssid.replace("\\", "\\\\");
    safe_ssid.replace("\"", "\\\"");

    String safe_m_title = g_media.title;
    safe_m_title.replace("\\", "\\\\"); safe_m_title.replace("\"", "\\\"");
    String safe_m_artist = g_media.artist;
    safe_m_artist.replace("\\", "\\\\"); safe_m_artist.replace("\"", "\\\"");
    String safe_m_album = g_media.album;
    safe_m_album.replace("\\", "\\\\"); safe_m_album.replace("\"", "\\\"");
    String safe_m_app = g_media.app;
    safe_m_app.replace("\\", "\\\\"); safe_m_app.replace("\"", "\\\"");

    char hex_225[32];
    snprintf(hex_225, sizeof(hex_225), "%02X %02X %02X %02X %02X %02X %02X %02X",
             g_cluster_225_data[0], g_cluster_225_data[1], g_cluster_225_data[2], g_cluster_225_data[3],
             g_cluster_225_data[4], g_cluster_225_data[5], g_cluster_225_data[6], g_cluster_225_data[7]);

    char json[2600];
    snprintf(json, sizeof(json),
             "{\"version\":\"%s\",\"base_version\":\"%s\","
             "\"sim_profile\":%u,\"sim_profile_name\":\"%s\","
             "\"cluster_225\":\"%s\",\"cluster_225_age_ms\":%lu,"
             "\"fc_2bf\":%lu,\"fc_2b9\":%lu,\"fc_2bf_age_ms\":%lu,\"fc_2b9_age_ms\":%lu,"
             "\"fc_53a\":%lu,\"fc_27f\":%lu,\"fc_53a_age_ms\":%lu,\"fc_27f_age_ms\":%lu,"
             "\"media_title\":\"%s\",\"media_artist\":\"%s\",\"media_album\":\"%s\",\"media_app\":\"%s\",\"media_playing\":%s,"
             "\"ign\":%u,\"mode\":%u,\"rpm\":%u,\"spd_mph\":%.1f,\"spd_kph\":%.1f,"
             "\"gear\":%u,\"throttle\":%u,\"brake\":%u,\"boost_psi\":%.1f,\"awd_tq\":%u,"
             "\"forza_online\":%s,\"fps\":%.1f,\"tt_prk\":%s,\"tt_left\":%s,"
             "\"tt_right\":%s,\"tt_haz\":%s,\"tt_hi\":%s,"
             "\"fog_front\":%s,\"fog_rear\":%s,\"drl\":%s,\"low_beam\":%s,"
             "\"wrench\":%s,\"blis\":%s,\"mil\":%s,\"oil_warn\":%s,\"abs\":%s,"
             "\"esc\":%s,\"esc_off\":%s,\"airbag\":%s,\"seatbelt\":%s,"
             "\"door_fl\":%s,\"door_fr\":%s,\"door_rl\":%s,\"door_rr\":%s,\"hood\":%s,\"trunk\":%s,"
             "\"manual\":%s,\"fuel_pct\":%u,\"temp_c\":%u,\"amb_c\":%d,\"dimmer\":%u,\"day_night\":%u,"
             "\"oil_life\":%u,\"tpms\":%u,\"cluster_odo_km\":%lu,\"cluster_odo_mi\":%lu,"
             "\"can_state\":\"%s\",\"can_tx\":%lu,\"can_rx\":%lu,\"can_tec\":%u,"
             "\"wifi_mode\":%u,\"wifi_fallback\":%s,\"sta_ssid\":\"%s\","
             "\"ap_ip\":\"%s\",\"sta_ip\":\"%s\",\"sta_ok\":%s,"
             "\"udp_pkts\":%lu,\"udp_len\":%d,\"udp_fmt\":\"%s\",\"udp_race\":%ld,"
             "\"bench_broadcast\":%s,\"bus2_auto\":%s,\"bus2_enabled\":%s,\"bus2_kbps\":%u,\"can_bus\":%u,\"bus_routes\":%u,"
             "\"sd_ok\":%s,\"sd_mb\":%lu,\"adxl\":%s,\"motion\":%s,\"accel_g\":%.2f,\"lin\":%s,\"lin_frames\":%lu,"
             "\"store\":%s,\"store_v\":%d,\"ble\":%s,\"heap\":%lu,\"logging\":%s,\"dmode\":\"%s\"}",
             FIRMWARE_VERSION,
             BASE_LOCKED_VERSION,
             g_sim_profile,
             sim_profile_name(g_sim_profile),
             hex_225,
             (cur_ms >= g_cluster_225_rx_ms && g_cluster_225_rx_ms > 0) ? (cur_ms - g_cluster_225_rx_ms) : 999999UL,
             static_cast<unsigned long>(g_fc_2bf_count),
             static_cast<unsigned long>(g_fc_2b9_count),
             (cur_ms >= g_fc_2bf_last_ms && g_fc_2bf_last_ms > 0) ? (cur_ms - g_fc_2bf_last_ms) : 999999UL,
             (cur_ms >= g_fc_2b9_last_ms && g_fc_2b9_last_ms > 0) ? (cur_ms - g_fc_2b9_last_ms) : 999999UL,
             static_cast<unsigned long>(g_fc_2bf_count),
             static_cast<unsigned long>(g_fc_2b9_count),
             (cur_ms >= g_fc_2bf_last_ms && g_fc_2bf_last_ms > 0) ? (cur_ms - g_fc_2bf_last_ms) : 999999UL,
             (cur_ms >= g_fc_2b9_last_ms && g_fc_2b9_last_ms > 0) ? (cur_ms - g_fc_2b9_last_ms) : 999999UL,
             safe_m_title.c_str(),
             safe_m_artist.c_str(),
             safe_m_album.c_str(),
             safe_m_app.c_str(),
             g_media.playing ? "true" : "false",
             static_cast<uint8_t>(g_sim.power_state),
             g_sim.theme,
             g_sim.rpm,
             speed_mph,
             speed_kph,
             g_sim.gear,
             g_sim.throttle_pct,
             g_sim.brake_pct,
             boost_psi,
             g_sim.awd_rear_tq_nm,
             forza_online ? "true" : "false",
             g_live_fps,
             g_sim.handbrake ? "true" : "false",
             g_sim.left_turn ? "true" : "false",
             g_sim.right_turn ? "true" : "false",
             g_sim.hazard ? "true" : "false",
             g_sim.high_beam ? "true" : "false",
             g_sim.fog_front ? "true" : "false",
             g_sim.fog_rear ? "true" : "false",
             g_sim.drl_on ? "true" : "false",
             g_sim.low_beam ? "true" : "false",
             g_sim.wrench_icon ? "true" : "false",
             g_sim.blis_icon ? "true" : "false",
             g_sim.mil_icon ? "true" : "false",
             g_sim.oil_warn_icon ? "true" : "false",
             g_sim.abs_icon ? "true" : "false",
             g_sim.esc_icon ? "true" : "false",
             g_sim.esc_off_icon ? "true" : "false",
             g_sim.airbag_icon ? "true" : "false",
             g_sim.seatbelt_warn ? "true" : "false",
             g_sim.door_fl ? "true" : "false",
             g_sim.door_fr ? "true" : "false",
             g_sim.door_rl ? "true" : "false",
             g_sim.door_rr ? "true" : "false",
             g_sim.hood_ajar ? "true" : "false",
             g_sim.trunk_ajar ? "true" : "false",
             g_sim.manual_override ? "true" : "false",
             g_sim.fuel_pct,
             g_sim.coolant_temp_c,
             g_sim.ambient_temp_c,
             g_sim.dimmer_lvl,
             g_sim.day_night_mode,
             g_sim.oil_life_pct,
             g_sim.tpms_kpa,
             static_cast<unsigned long>(g_sim.live_cluster_odo_km),
             static_cast<unsigned long>(roundf(g_sim.live_cluster_odo_km * 0.621371f)),
             get_twai_state_str(),
             static_cast<unsigned long>(g_can_tx_count),
             static_cast<unsigned long>(g_can_rx_count),
             static_cast<unsigned>(g_twai_status.tx_error_counter),
             g_wifi_mode,
             g_wifi_fallback_ap ? "true" : "false",
             safe_ssid.c_str(),
             ap_ip.c_str(),
             sta_ip.c_str(),
             (WiFi.status() == WL_CONNECTED) ? "true" : "false",
             static_cast<unsigned long>(g_udp_rx_count),
             g_udp_last_len,
             g_udp_format_name,
             static_cast<long>(g_udp_raw_race_on),
             g_bench_broadcast ? "true" : "false",
             g_bus2_auto ? "true" : "false",
             g_bus2_enabled ? "true" : "false",
             (unsigned)g_bus2_kbps, (unsigned)g_can_bus, (unsigned)g_route_n,
             sdp_ok() ? "true" : "false", (unsigned long)sdp_size_mb(),
             adxl_present() ? "true" : "false", adxl_in_motion() ? "true" : "false", adxl_mag_g(),
             lin_ready() ? "true" : "false", (unsigned long)lin_sniff_count(),
             fab_store_ready() ? "true" : "false", FAB_SCHEMA_VER,
             g_ble_started ? "true" : "false", (unsigned long)ESP.getFreeHeap(),
             g_logging_on ? "true" : "false", g_dmode ? "bench" : "car");

    g_server.sendHeader("Cache-Control", "no-store");
    g_server.send(200, "application/json", json);
}

static void handle_api_udp_dump() {
    String out = "{\"rx_count\":" + String(g_udp_rx_count) +
                 ",\"len\":" + String(g_udp_last_len) +
                 ",\"fmt\":\"" + String(g_udp_format_name) + "\"" +
                 ",\"raw_rpm\":" + String(g_udp_raw_rpm, 1) +
                 ",\"raw_spd\":" + String(g_udp_raw_spd_mps, 2) +
                 ",\"raw_accel\":" + String(g_udp_raw_accel) +
                 ",\"raw_brake\":" + String(g_udp_raw_brake) +
                 ",\"raw_gear\":" + String(g_udp_raw_gear) +
                 ",\"raw_race\":" + String(g_udp_raw_race_on) + ",\"hex\":\"";
    char hexbuf[4];
    int dump_len = (g_udp_last_len > 0 && g_udp_last_len <= 384) ? g_udp_last_len : 324;
    for (int i = 0; i < dump_len; ++i) {
        snprintf(hexbuf, sizeof(hexbuf), "%02X", g_last_udp_pkt[i]);
        out += hexbuf;
    }
    out += "\"}";
    g_server.sendHeader("Cache-Control", "no-store");
    g_server.send(200, "application/json", out);
}

static void handle_api_power() {
    if (g_server.hasArg("state")) {
        String st = g_server.arg("state");
        uint32_t now = millis();
        if (st.equalsIgnoreCase("run")) {
            g_sim.power_state = POWER_RUN;
            g_sim.power_change_ms = now;
            g_sim.rpm = 800; // Idle RPM until telemetry takes over
            if (g_sim.fuel_pct == 0) g_sim.fuel_pct = 75;
            if (g_sim.coolant_temp_c == 0) g_sim.coolant_temp_c = 90;
            for (int k = 0; k < 5; ++k) {
                send_wake_burst();
                delay(2);
            }
        } else if (st.equalsIgnoreCase("acc")) {
            g_sim.power_state = POWER_ACC;
            g_sim.power_change_ms = now;
            g_sim.rpm = 0;
            g_sim.speed_kph_x100 = 0;
            if (g_sim.fuel_pct == 0) g_sim.fuel_pct = 75;
            if (g_sim.coolant_temp_c == 0) g_sim.coolant_temp_c = 90;
            for (int k = 0; k < 5; ++k) {
                send_wake_burst();
                delay(2);
            }
        } else if (st.equalsIgnoreCase("off")) {
            g_sim.power_state = POWER_OFF;
            g_sim.power_change_ms = now;
            g_sim.rpm = 0;
            g_sim.speed_kph_x100 = 0;
            g_sim.throttle_pct = 0;
            g_sim.brake_pct = 0;
            clear_all_steer_buttons();
            // Send 3 clean Ignition=Off (1), KeyInIgn=0, Lamps=0 shutdown bursts then halt all periodic TX
            uint8_t f[8];
            for (int k = 0; k < 3; ++k) {
                build_c2_0x3b2(g_sim, now, f); send_can_frame(0x3B2U, f);
                build_c2_0x3b3(g_sim, now, f); send_can_frame(0x3B3U, f);
                build_c2_0x3b4(f);             send_can_frame(0x3B4U, f);
                build_c2_0x167(g_sim, f);      send_can_frame(0x167U, f);
                build_c2_0x3c3(g_sim, f);      send_can_frame(0x3C3U, f);
                delay(15);
            }
        }
    }
    g_server.send(200, "text/plain", "OK");
}

static void handle_api_theme() {
    if (g_server.hasArg("id")) {
        int mode_id = g_server.arg("id").toInt();
        if (mode_id >= 0 && mode_id < C2_THEME_COUNT) {
            g_sim.theme = static_cast<uint8_t>(mode_id);
            g_sim.last_theme_change_ms = millis();
        }
    }
    g_server.send(200, "text/plain", "OK");
}

static void handle_api_telltale() {
    if (g_server.hasArg("name")) {
        String name = g_server.arg("name");
        if (name.equalsIgnoreCase("handbrake")) {
            g_sim.manual_handbrake = !g_sim.manual_handbrake;
            g_sim.handbrake = g_sim.manual_handbrake ? 1U : 0U;
        } else if (name.equalsIgnoreCase("left")) {
            g_sim.left_turn = !g_sim.left_turn;
            if (g_sim.left_turn) g_sim.right_turn = false;
        } else if (name.equalsIgnoreCase("right")) {
            g_sim.right_turn = !g_sim.right_turn;
            if (g_sim.right_turn) g_sim.left_turn = false;
        } else if (name.equalsIgnoreCase("hazard")) {
            g_sim.hazard = !g_sim.hazard;
        } else if (name.equalsIgnoreCase("hibeam")) {
            g_sim.high_beam = !g_sim.high_beam;
        } else if (name.equalsIgnoreCase("fog_front")) {
            g_sim.fog_front = !g_sim.fog_front;
        } else if (name.equalsIgnoreCase("fog_rear")) {
            g_sim.fog_rear = !g_sim.fog_rear;
        } else if (name.equalsIgnoreCase("drl")) {
            g_sim.drl_on = !g_sim.drl_on;
        } else if (name.equalsIgnoreCase("low_beam")) {
            g_sim.low_beam = !g_sim.low_beam;
        } else if (name.equalsIgnoreCase("wrench")) {
            g_sim.wrench_icon = !g_sim.wrench_icon;
        } else if (name.equalsIgnoreCase("blis")) {
            g_sim.blis_icon = !g_sim.blis_icon;
        } else if (name.equalsIgnoreCase("mil")) {
            g_sim.mil_icon = !g_sim.mil_icon;
        } else if (name.equalsIgnoreCase("oil_warn")) {
            g_sim.oil_warn_icon = !g_sim.oil_warn_icon;
        } else if (name.equalsIgnoreCase("abs")) {
            g_sim.abs_icon = !g_sim.abs_icon;
        } else if (name.equalsIgnoreCase("esc")) {
            g_sim.esc_icon = !g_sim.esc_icon;
        } else if (name.equalsIgnoreCase("esc_off")) {
            g_sim.esc_off_icon = !g_sim.esc_off_icon;
        } else if (name.equalsIgnoreCase("airbag")) {
            g_sim.airbag_icon = !g_sim.airbag_icon;
        } else if (name.equalsIgnoreCase("seatbelt")) {
            g_sim.seatbelt_warn = !g_sim.seatbelt_warn;
        } else if (name.equalsIgnoreCase("door_fl")) {
            g_sim.door_fl = !g_sim.door_fl;
        } else if (name.equalsIgnoreCase("door_fr")) {
            g_sim.door_fr = !g_sim.door_fr;
        } else if (name.equalsIgnoreCase("door_rl")) {
            g_sim.door_rl = !g_sim.door_rl;
        } else if (name.equalsIgnoreCase("door_rr")) {
            g_sim.door_rr = !g_sim.door_rr;
        } else if (name.equalsIgnoreCase("hood")) {
            g_sim.hood_ajar = !g_sim.hood_ajar;
        } else if (name.equalsIgnoreCase("trunk")) {
            g_sim.trunk_ajar = !g_sim.trunk_ajar;
        }

        if (g_sim.power_state != POWER_OFF) {
            uint8_t f[8];
            const uint32_t now = millis();
            static uint8_t s_tt_epb = 0;
            build_c2_0x213(g_sim, f);             send_can_frame(0x213U, f);
            build_c2_0x215(g_sim, s_tt_epb++, f); send_can_frame(0x215U, f);
            build_c2_0x3b2(g_sim, now, f);        send_can_frame(0x3B2U, f);
            build_c2_0x3b3(g_sim, now, f);        send_can_frame(0x3B3U, f);
            build_c2_0x3c3(g_sim, f);             send_can_frame(0x3C3U, f);
            build_c2_0x083(g_sim, f);             send_can_frame(0x083U, f);
            build_c2_0x416(g_sim, f);             send_can_frame(0x416U, f);
            build_c2_0x421(g_sim, f);             send_can_frame(0x421U, f);
            build_c2_0x04c(g_sim, f);             send_can_frame(0x04CU, f);
            build_c2_0x3a6(g_sim, f);             send_can_frame(0x3A6U, f);
            build_c2_0x3a7(g_sim, f);             send_can_frame(0x3A7U, f);
            build_c2_0x179(g_sim, f);             send_can_frame(0x179U, f);
            build_c2_0x230(g_sim, f);             send_can_frame(0x230U, f);
            build_c2_0x263(g_sim, f);             send_can_frame(0x263U, f);
        }
    }
    g_server.send(200, "text/plain", "OK");
}

static void handle_api_btn() {
    if (!g_server.hasArg("key")) {
        g_server.send(400, "text/plain", "Missing key");
        return;
    }

    const String key    = g_server.arg("key");
    const String action = g_server.hasArg("action") ? g_server.arg("action") : "press";
    const uint32_t now  = millis();

    // 1-Click Multi-Alert Dismissal (train of 6x OK pulses: 250ms press, 200ms release on 0x081 & 0x129)
    if (key.equalsIgnoreCase("dismiss_all") || key.equalsIgnoreCase("dismiss")) {
        clear_all_steer_buttons();
        g_dismiss_train_remaining = 6;
        g_dismiss_next_action_ms  = now;
        g_dismiss_pulse_high      = false;
        g_server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Executing 6x OK dismissal train on 0x081 & 0x129 to clear all popups!\"}");
        return;
    }

    if (key.equalsIgnoreCase("all") && action.equalsIgnoreCase("up")) {
        clear_all_steer_buttons();
        g_server.send(200, "text/plain", "OK");
        return;
    }

    bool     *held_ptr  = nullptr;
    uint32_t *until_ptr = nullptr;
    if (!resolve_steer_btn(key, &held_ptr, &until_ptr)) {
        g_server.send(400, "text/plain", "Unknown key");
        return;
    }

    if (action.equalsIgnoreCase("up")) {
        // Release held state and pulse immediately so falling edge zero-frame is transmitted on CAN!
        *held_ptr = false;
        *until_ptr = 0U;
    } else if (action.equalsIgnoreCase("down")) {
        clear_all_steer_buttons();
        *held_ptr = true;
        *until_ptr = now + 5000U; // 5s safety auto-release if connection drops mid-hold
        g_sim.btn_hold_start_ms = now;
    } else {
        // Momentary single tap / click (220ms pulse for clean debounce capture)
        clear_all_steer_buttons();
        *until_ptr = now + 220U;
    }

    trigger_c2_button_tx(now);
    g_server.send(200, "text/plain", "OK");
}

static void handle_api_wifi() {
    if (g_server.hasArg("clear")) {
        g_prefs.begin("forzac2_wifi", false);
        g_prefs.remove("ssid");
        g_prefs.remove("pass");
        g_prefs.putUChar("mode", 0);
        g_prefs.end();
        g_server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Wi-Fi credentials cleared. Rebooting into Standalone Bench AP mode...\"}");
        g_server.client().flush();
        delay(350);
        ESP.restart();
        return;
    }

    if (g_server.hasArg("mode")) {
        uint8_t target_mode = static_cast<uint8_t>(g_server.arg("mode").toInt());
        if (target_mode == 0) {
            // Switch to Standalone AP Bench Mode (keep saved credentials in NVS if any)
            g_prefs.begin("forzac2_wifi", false);
            g_prefs.putUChar("mode", 0);
            g_prefs.end();
            g_server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Switched to Standalone Bench AP Mode. Rebooting into SoftAP (192.168.4.1)...\"}");
            g_server.client().flush();
            delay(350);
            ESP.restart();
            return;
        } else if (target_mode == 1) {
            // Switch to STA router mode
            String ssid = g_server.hasArg("ssid") ? g_server.arg("ssid") : g_sta_ssid;
            String pass = g_server.hasArg("pass") ? g_server.arg("pass") : g_sta_pass;
            ssid.trim();
            if (ssid.length() == 0) {
                g_server.send(400, "application/json", "{\"ok\":false,\"msg\":\"Enter Wi-Fi SSID first!\"}");
                return;
            }
            g_prefs.begin("forzac2_wifi", false);
            g_prefs.putUChar("mode", 1);
            g_prefs.putString("ssid", ssid);
            g_prefs.putString("pass", pass);
            g_prefs.end();
            g_server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Saved router credentials. Rebooting to join home LAN...\"}");
            g_server.client().flush();
            delay(350);
            ESP.restart();
            return;
        }
    }

    if (g_server.hasArg("ssid") && g_server.arg("ssid").length() > 0) {
        String ssid = g_server.arg("ssid");
        String pass = g_server.hasArg("pass") ? g_server.arg("pass") : "";
        ssid.trim();
        g_prefs.begin("forzac2_wifi", false);
        g_prefs.putUChar("mode", 1);
        g_prefs.putString("ssid", ssid);
        g_prefs.putString("pass", pass);
        g_prefs.end();
        g_server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Saved router credentials. Rebooting to join home LAN...\"}");
        g_server.client().flush();
        delay(350);
        ESP.restart();
        return;
    }

    g_server.send(400, "application/json", "{\"ok\":false,\"msg\":\"Invalid Wi-Fi request\"}");
}

static void handle_ota_upload() {
    HTTPUpload &up = g_server.upload();
    if (up.status == UPLOAD_FILE_START) {
        g_ota_active = true;
        g_ota_ok = false;
        g_ota_err = "";
        Serial.printf("[FOTA] Starting upload: %s\n", up.filename.c_str());
        g_ota_filter.reset();
        if (!Update.begin(UPDATE_SIZE_UNKNOWN, U_FLASH, STATUS_LED_PIN, HIGH)) {
            g_ota_err = Update.errorString();
            g_ota_active = false;
            Serial.printf("[FOTA] Begin failed: %s\n", g_ota_err.c_str());
        }
    } else if (up.status == UPLOAD_FILE_WRITE) {
        if (g_ota_err.length() > 0) return;
        // Any of our images works (app / update_0xe000 / full_0x0): the filter finds the app.
        bool fed = g_ota_filter.feed(up.buf, up.currentSize, [](const uint8_t* d, size_t n) {
            return Update.write(const_cast<uint8_t*>(d), n) == n;
        });
        if (!fed) {
            g_ota_err = (g_ota_filter.state() == FwImageFilter::Failed && g_ota_filter.passed() == 0)
                        ? "Not a dongle firmware image" : Update.errorString();
            Update.abort();
            g_ota_active = false;
            Serial.printf("[FOTA] Upload rejected/failed: %s\n", g_ota_err.c_str());
        }
        yield();
    } else if (up.status == UPLOAD_FILE_END) {
        if (g_ota_err.length() == 0 && !g_ota_filter.ok()) { g_ota_err = "No app found in the uploaded file"; Update.abort(); }
        if (g_ota_err.length() == 0) {
            if (Update.end(true)) {
                g_ota_ok = true;
                Serial.printf("[FOTA] Success: %u bytes written\n", static_cast<unsigned>(up.totalSize));
            } else {
                g_ota_err = Update.errorString();
                Serial.printf("[FOTA] End failed: %s\n", g_ota_err.c_str());
            }
        }
        g_ota_active = false;
    } else if (up.status == UPLOAD_FILE_ABORTED) {
        Update.abort();
        if (g_ota_err.length() == 0) g_ota_err = "Upload aborted";
        g_ota_active = false;
        Serial.println("[FOTA] Upload aborted");
    }
}

static void handle_ota_done() {
    g_server.sendHeader("Connection", "close");
    if (g_ota_ok) {
        g_server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Firmware flashed! Rebooting...\"}");
        g_server.client().flush();
        delay(450);
        ESP.restart();
    } else {
        if (g_ota_err.length() == 0) g_ota_err = "Update failed";
        g_ota_err.replace("\"", "'");
        g_ota_err.replace("\n", " ");
        g_ota_err.replace("\r", "");
        String resp = String("{\"ok\":false,\"err\":\"") + g_ota_err + "\"}";
        g_server.send(400, "application/json", resp);
    }
}

// ============================================================================
// UDS Diagnostic Session & ISO-TP Engine (ISO 14229 / ISO 15765-2)
// Target ECU: Ford IPC (Physical Request ID: 0x720, Response ID: 0x728)
// ============================================================================

static bool uds_txn_raw(const uint8_t *req, uint16_t req_len, uint8_t *resp, uint16_t &resp_len, uint32_t timeout_ms,
                        uint32_t tx_id, uint32_t rx_id) {
    if (!g_twai_ok || req == nullptr || req_len == 0) return false;

    // Select the target module for this transaction (defaults = IPC cluster). The RX
    // reassembly path and the FC sender read these globals.
    g_uds_tx_id = tx_id;
    g_uds_rx_id = rx_id;

    // Suppress periodic CAN broadcasts during ISO-TP transaction to prevent queue collisions
    g_uds_bus_quiet = true;

    // Drain any stale 0x728 RX frames before starting transaction
    twai_message_t stale;
    while (twai_receive(&stale, 0) == ESP_OK) {}

    // Reset UDS context
    g_uds.rx_ready = false;
    g_uds.rx_len = 0;
    g_uds.expected_len = 0;
    g_uds.next_sn = 1;
    g_uds.rcrrp_count = 0;
    memset(g_uds.rx_buf, 0, sizeof(g_uds.rx_buf));
    g_uds.req_ms = millis();
    g_uds.awaiting = true;

    if (req_len <= 7) {
        // Single Frame (SF)
        uint8_t tx[8] = {0};
        tx[0] = static_cast<uint8_t>(req_len);
        memcpy(&tx[1], req, req_len);
        send_can_frame(g_uds_tx_id, tx, 8U);
    } else {
        // Multi-frame TX (First Frame + Consecutive Frames)
        uint8_t ff[8] = {0};
        ff[0] = 0x10 | static_cast<uint8_t>((req_len >> 8) & 0x0F);
        ff[1] = static_cast<uint8_t>(req_len & 0xFF);
        memcpy(&ff[2], req, 6);
        send_can_frame(g_uds_tx_id, ff, 8U);

        // Wait up to 200ms for Flow Control (0x30) from ECU on 0x728
        uint8_t st_min_ms = 10U;
        uint32_t fc_start = millis();
        while ((millis() - fc_start) < 200U) {
            twai_message_t r;
            if (twai_receive(&r, pdMS_TO_TICKS(2)) == ESP_OK) {
                if (r.identifier == g_uds_rx_id && r.data_length_code >= 3 && (r.data[0] & 0xF0) == 0x30) {
                    if (r.data[2] <= 0x7F) {
                        st_min_ms = r.data[2];
                    }
                    break;
                }
            }
        }

        uint32_t cf_delay = (st_min_ms < 12U) ? 12U : (st_min_ms + 2U);
        delay(cf_delay);

        // Send consecutive frames respecting cluster STmin (10ms on NV4T-14C026-AE)
        uint16_t offset = 6;
        uint8_t sn = 1;
        while (offset < req_len) {
            uint8_t cf[8] = {0};
            cf[0] = 0x20 | (sn & 0x0F);
            uint8_t chunk = req_len - offset;
            if (chunk > 7) chunk = 7;
            memcpy(&cf[1], &req[offset], chunk);
            send_can_frame(g_uds_tx_id, cf, 8U);
            offset += chunk;
            sn = (sn + 1) & 0x0F;
            if (offset < req_len) {
                delay(cf_delay);
            }
        }
    }

    // Wait for response with timeout (dynamically extends if cluster sends NRC 0x78 RCRRP)
    uint32_t start_w = millis();
    uint32_t active_timeout = timeout_ms;
    while ((millis() - start_w) < active_timeout && !g_uds.rx_ready) {
        service_twai(millis());
        if (g_uds.rcrrp_count > 0) {
            // Flash erase (0x14) or EEPROM write (0x2E) in progress!
            if (active_timeout < 5000U) active_timeout = 5000U;
            start_w = millis(); // Reset timeout window for subsequent frame
            g_uds.rcrrp_count = 0;
        }
        delay(2);
    }

    g_uds.awaiting = false;
    g_uds_bus_quiet = false; // Resume background periodic transmissions

    if (g_uds.rx_ready && g_uds.rx_len > 0) {
        resp_len = g_uds.rx_len;
        if (resp != nullptr) {
            memcpy(resp, g_uds.rx_buf, resp_len);
        }
        return true;
    }

    return false;
}

// Routed UDS transaction (v0.38). Every caller goes through here, so the tablet,
// the web GUI and the built-in as-built tools all reach bus-2 modules transparently.
//   - functional 0x7DF, bench mode, or bus 2 not fitted  -> bus 1 only
//   - module already learned                             -> its bus only
//   - unknown module -> bus 1 first, then bus 2 on timeout; the bus that answers
//     (any reply, including a negative response) is remembered.
static bool uds_routed(const uint8_t *req, uint16_t req_len, uint8_t *resp, uint16_t &resp_len, uint32_t timeout_ms,
                       uint32_t tx_id, uint32_t rx_id);
static bool execute_uds_iso_tp(const uint8_t *req, uint16_t req_len, uint8_t *resp, uint16_t &resp_len, uint32_t timeout_ms = 550,
                               uint32_t tx_id = 0x720U, uint32_t rx_id = 0x728U) {
    bool ok = uds_routed(req, req_len, resp, resp_len, timeout_ms, tx_id, rx_id);
    g_last_uds_addr = (uint16_t)tx_id;
    g_last_uds_ok = ok;
    g_uds_count++;
    return ok;
}
static bool uds_routed(const uint8_t *req, uint16_t req_len, uint8_t *resp, uint16_t &resp_len, uint32_t timeout_ms,
                       uint32_t tx_id, uint32_t rx_id) {
    const uint16_t addr = (uint16_t)tx_id;
    g_last_uds_ms = millis();
    if (!g_bus2_enabled || g_bench_broadcast || tx_id == 0x7DFU) {
        select_bus(1);
        return uds_txn_raw(req, req_len, resp, resp_len, timeout_ms, tx_id, rx_id);
    }
    int known = route_lookup(addr);
    if (known) {
        select_bus((uint8_t)known);
        return uds_txn_raw(req, req_len, resp, resp_len, timeout_ms, tx_id, rx_id);
    }
    for (uint8_t bus = 1; bus <= 2; bus++) {
        select_bus(bus);
        resp_len = 0;
        if (uds_txn_raw(req, req_len, resp, resp_len, timeout_ms, tx_id, rx_id)) {
            route_learn(addr, bus);
            return true;
        }
    }
    return false;
}

// ============================================================================
// Programmable shield button (GPIO25) + LED (GPIO27). The button runs an action
// script from /fab/button.cfg so its job is editable without reflashing. Steps
// dispatch to the real UDS / capture / sim paths. Privileged (vehicle-writing)
// steps run only on a long press; the parser already strips them from [short].
// ============================================================================
static BtnStep g_btnShort[BTN_MAX_STEPS];
static BtnStep g_btnLong[BTN_MAX_STEPS];
static int     g_nShort = 0, g_nLong = 0;
static bool    g_btn_busy = false;

static void btn_mark(const char* text) {
    fab_log("I", "BTN", text ? text : "");   // fab_store adds the timestamp + device tag
}

static void run_button_steps(BtnStep* steps, int n) {
    g_btn_busy = true;
    uint8_t resp[64];
    for (int i = 0; i < n; i++) {
        BtnStep& s = steps[i];
        switch (s.op) {
            case OP_LED:  led2_set((LedPat)s.a); break;
            case OP_WAIT: { uint32_t ms = s.a > 3000 ? 3000 : s.a; uint32_t t0 = millis();
                            while (millis() - t0 < ms) { led2_service(); delay(5); } } break;
            case OP_MARK: btn_mark(s.text); break;
            case OP_UDS: {
                uint16_t rl = sizeof(resp);
                bool ok = uds_routed(s.data, s.dlen, resp, rl, 2000, s.a, s.a + 8);
                char m[48]; snprintf(m, sizeof(m), "uds %03lX -> %s %02X", (unsigned long)s.a,
                                     ok ? "resp" : "no-resp", (ok && rl) ? resp[0] : 0);
                btn_mark(m);
            } break;
            case OP_RESET: {
                uint8_t req[2] = {0x11, 0x01}; uint16_t rl = sizeof(resp);
                uds_routed(req, 2, resp, rl, 2000, s.a, s.a + 8);
                char m[32]; snprintf(m, sizeof(m), "reset %03lX", (unsigned long)s.a); btn_mark(m);
            } break;
            case OP_SIM:
                if (s.a) {   // enable requested - obey the same guards as the BLE path
                    uint16_t first = 0;
                    if (!adxl_in_motion() && sim_collision_count(&first) < VPROOF_LIMIT) { collide_reset(); g_bench_broadcast = true; }
                } else g_bench_broadcast = false;
                break;
            case OP_CAP: g_cap_on = (s.a != 0); break;
            case OP_LIN: {
                lin_master_tx((uint8_t)s.a, s.data, s.dlen);
                char m[32]; snprintf(m, sizeof(m), "lin tx id %02lX x%u", (unsigned long)(s.a & 0x3F), s.dlen);
                btn_mark(m);
            } break;
            default: break;
        }
    }
    g_btn_busy = false;
}

static void button_load_cfg() {
    char buf[1536];
    int n = sdp_ok() ? sdp_read("/fab/button.cfg", buf, sizeof(buf)) : -1;
    if (n <= 0) {
        if (sdp_ok()) sdp_append("/fab/button.cfg", btncfg_default());   // seed a template
        btncfg_parse(btncfg_default(), g_btnShort, &g_nShort, g_btnLong, &g_nLong);
    } else {
        btncfg_parse(buf, g_btnShort, &g_nShort, g_btnLong, &g_nLong);
    }
    Serial.printf("[BTN] action script loaded: %d short step(s), %d long step(s)\n", g_nShort, g_nLong);
}

static void button_service() {
    led2_service();
    if (!g_btn_busy && led2_get() != LED_DONE)
        led2_set(adxl_in_motion() ? LED_MOTION : LED_HEARTBEAT);   // idle status
    BtnEvent e = btn_poll();
    if (e == BTN_SHORT && g_nShort) run_button_steps(g_btnShort, g_nShort);
    else if (e == BTN_LONG && g_nLong) run_button_steps(g_btnLong, g_nLong);
}

static inline uint32_t rotl32(uint32_t x, uint8_t n) {
    return (x << n) | (x >> (32U - n));
}

static inline uint32_t rotr32(uint32_t x, uint8_t n) {
    return (x >> n) | (x << (32U - n));
}

// ============================================================================
// Ford C2 IPC 16-Byte UDS 0x27 SecurityAccess Seed-to-Key Algorithm
// Disassembled directly from NV4T-14C026-AE ROM:
//   - Level 1 (0x01) & Level 3 (0x03): 0x0458B0 -> 0x08C67C -> 0x08C644 -> 0x0AD6A0
//     Uses RFC 2104 HMAC-SHA1(key = 12B secret @ 0x000B7C80, msg = "zaCK" || seed[0..15]),
//     returning bytes 4..19 (&digest[4], 16 bytes) as the 16-byte key!
//   - Level 0x61: 0x0458C4 -> 0x04591A arithmetic/rotate mixer with sec_l61 @ 0x000B7C98
// ============================================================================
static void sha1_transform_block(uint32_t state[5], const uint8_t block[64]) {
    uint32_t w[80];
    for (int i = 0; i < 16; ++i) {
        w[i] = (static_cast<uint32_t>(block[4 * i + 0]) << 24) |
               (static_cast<uint32_t>(block[4 * i + 1]) << 16) |
               (static_cast<uint32_t>(block[4 * i + 2]) << 8)  |
               static_cast<uint32_t>(block[4 * i + 3]);
    }
    for (int i = 16; i < 80; ++i) {
        w[i] = rotl32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3], e = state[4];
    for (int i = 0; i < 80; ++i) {
        uint32_t f, k;
        if (i < 20) {
            f = (b & c) | ((~b) & d);
            k = 0x5A827999U;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1U;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDCU;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6U;
        }
        uint32_t temp = rotl32(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rotl32(b, 30);
        b = a;
        a = temp;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
}

static void sha1_2blocks(const uint8_t b0[64], const uint8_t *msg20, size_t msg_len, uint8_t out20[20]) {
    uint32_t state[5] = { 0x67452301U, 0xEFCDAB89U, 0x98BADCFEU, 0x10325476U, 0xC3D2E1F0U };
    sha1_transform_block(state, b0);

    uint8_t b1[64];
    memset(b1, 0, sizeof(b1));
    memcpy(b1, msg20, msg_len);
    b1[msg_len] = 0x80U;
    uint32_t total_bits = static_cast<uint32_t>((64U + msg_len) * 8U);
    b1[60] = static_cast<uint8_t>((total_bits >> 24) & 0xFF);
    b1[61] = static_cast<uint8_t>((total_bits >> 16) & 0xFF);
    b1[62] = static_cast<uint8_t>((total_bits >> 8)  & 0xFF);
    b1[63] = static_cast<uint8_t>(total_bits & 0xFF);
    sha1_transform_block(state, b1);

    for (int i = 0; i < 5; ++i) {
        out20[4 * i + 0] = static_cast<uint8_t>((state[i] >> 24) & 0xFF);
        out20[4 * i + 1] = static_cast<uint8_t>((state[i] >> 16) & 0xFF);
        out20[4 * i + 2] = static_cast<uint8_t>((state[i] >> 8)  & 0xFF);
        out20[4 * i + 3] = static_cast<uint8_t>(state[i] & 0xFF);
    }
}

static void calculate_c2_ipc_key_16(const uint8_t seed[16], uint8_t level, uint8_t key_out[16]) {
    // 12-byte secrets from NV4T-14C026-AE ROM 0x000B7C80 (Level 1), 0x000B7C8C (Level 3), 0x000B7C98 (Level 0x61)
    static const uint8_t sec_l1[12]  = { 0xE5, 0xC4, 0xF6, 0x28, 0x43, 0x8C, 0xFB, 0x4E, 0xE0, 0x0D, 0x6A, 0x3D };
    static const uint8_t sec_l3[12]  = { 0xB2, 0x17, 0xF1, 0xA0, 0x1C, 0xC5, 0xA1, 0x5B, 0x37, 0x7B, 0xCF, 0x6A };
    static const uint8_t sec_l61[12] = { 0xE1, 0xDC, 0xC9, 0x0E, 0x06, 0x2D, 0x1B, 0xD7, 0x44, 0x64, 0x16, 0x60 };

    if (level == 0x61) {
        uint32_t S[4], K[4];
        for (int i = 0; i < 4; ++i) {
            S[i] = (static_cast<uint32_t>(seed[4 * i + 0]) << 24) |
                   (static_cast<uint32_t>(seed[4 * i + 1]) << 16) |
                   (static_cast<uint32_t>(seed[4 * i + 2]) << 8)  |
                   static_cast<uint32_t>(seed[4 * i + 3]);
            K[i] = (static_cast<uint32_t>(sec_l61[3 * i + 0]) << 16) |
                   (static_cast<uint32_t>(sec_l61[3 * i + 1]) << 8)  |
                   static_cast<uint32_t>(sec_l61[3 * i + 2]);
        }
        const uint32_t v0 = rotl32(S[0] * K[0], 10);
        const uint32_t v1 = rotr32(S[1] % K[1], 9);
        const uint32_t v2 = rotl32(S[2] | K[2], 5);
        const uint32_t v3 = rotr32(S[3] - K[3], 14);
        uint32_t E[4];
        E[0] = (v0 ^ v1) + (v2 & v3);
        E[1] = (v0 + v1) & (v2 ^ v3);
        E[2] = (v0 * v1) | (v3 != 0U ? (v2 % v3) : 0U);
        E[3] = (v0 - v1) ^ (v2 * v3);
        for (int i = 0; i < 4; ++i) {
            key_out[4 * i + 0] = static_cast<uint8_t>((E[i] >> 24) & 0xFF);
            key_out[4 * i + 1] = static_cast<uint8_t>((E[i] >> 16) & 0xFF);
            key_out[4 * i + 2] = static_cast<uint8_t>((E[i] >> 8)  & 0xFF);
            key_out[4 * i + 3] = static_cast<uint8_t>(E[i] & 0xFF);
        }
        return;
    }

    // Level 1 (0x01) & Level 3 (0x03): ROM 0x0AD6A0 HMAC-SHA1(sec12, "zaCK" || seed)[4..19]
    const uint8_t *sec = (level == 0x01) ? sec_l1 : sec_l3;

    // 20-byte message: "zaCK" (ROM 0x000C5150) + seed[0..15]
    uint8_t msg[20];
    msg[0] = 0x7AU; // 'z'
    msg[1] = 0x61U; // 'a'
    msg[2] = 0x43U; // 'C'
    msg[3] = 0x4BU; // 'K'
    memcpy(&msg[4], seed, 16);

    uint8_t k_ipad[64];
    uint8_t k_opad[64];
    memset(k_ipad, 0x36U, 64);
    memset(k_opad, 0x5CU, 64);
    for (int i = 0; i < 12; ++i) {
        k_ipad[i] ^= sec[i];
        k_opad[i] ^= sec[i];
    }

    uint8_t inner_digest[20];
    uint8_t outer_digest[20];
    sha1_2blocks(k_ipad, msg, 20U, inner_digest);
    sha1_2blocks(k_opad, inner_digest, 20U, outer_digest);

    // ROM 0x0AD78C copies outer_digest[4..19] (16 bytes, skipping first 4 bytes) as the 16B key
    memcpy(key_out, &outer_digest[4], 16);
}

// Legacy 24-bit LFSR fallback for 3-byte seeds
static uint32_t calculate_ford_lfsr_key(uint32_t seed) {
    if (seed == 0) return 0;
    uint32_t key = seed;
    for (int i = 0; i < 32; i++) {
        if (key & 0x800000) {
            key = ((key << 1) ^ 0x109028) & 0xFFFFFF;
        } else {
            key = (key << 1) & 0xFFFFFF;
        }
    }
    key ^= 0xC541A9;
    return key & 0xFFFFFF;
}

// Unlocks Security Access for Ford C2 IPC (Level 3 = 0x03 for AsBuilt 0x2E, Level 1 = 0x01)
static bool unlock_security_level(uint8_t level) {
    uint8_t resp[256];
    uint16_t resp_len = 0;

    // 1. Enter Extended Diagnostic Session (0x10 0x03)
    uint8_t ses_cmd[2] = { 0x10, 0x03 };
    execute_uds_iso_tp(ses_cmd, 2, resp, resp_len, 400);
    delay(20);

    // 2. Request Security Access Seed (0x27 <level>)
    uint8_t seed_cmd[2] = { 0x27, level };
    if (!execute_uds_iso_tp(seed_cmd, 2, resp, resp_len, 500)) {
        Serial.printf("[UDS] No response to 27 %02X seed request\n", level);
        return false;
    }

    if (resp_len >= 18 && resp[0] == 0x67 && resp[1] == level) {
        // 16-Byte Seed (NV4T-14C026-AE C2 IPC standard)
        bool all_zero = true;
        for (int i = 0; i < 16; ++i) {
            if (resp[2 + i] != 0x00) { all_zero = false; break; }
        }
        if (all_zero) {
            Serial.printf("[UDS] Security Level 0x%02X already unlocked (16B zero seed)\n", level);
            return true;
        }

        uint8_t key_cmd[18];
        key_cmd[0] = 0x27;
        key_cmd[1] = static_cast<uint8_t>(level + 1U);
        calculate_c2_ipc_key_16(&resp[2], level, &key_cmd[2]);

        delay(20);
        if (execute_uds_iso_tp(key_cmd, 18, resp, resp_len, 600) &&
            resp_len >= 2 && resp[0] == 0x67 && resp[1] == static_cast<uint8_t>(level + 1U)) {
            Serial.printf("[UDS] Security Level 0x%02X UNLOCKED (16-Byte C2 Key Accepted)!\n", level);
            return true;
        }
        Serial.printf("[UDS] Security Level 0x%02X 16B key rejected (SID=0x%02X, NRC=0x%02X)\n",
                      level, (resp_len > 0) ? resp[0] : 0, (resp_len >= 3) ? resp[2] : 0);
        return false;
    } else if (resp_len >= 5 && resp[0] == 0x67 && resp[1] == level) {
        // 3-Byte Seed Fallback
        uint32_t seed = (static_cast<uint32_t>(resp[2]) << 16) |
                        (static_cast<uint32_t>(resp[3]) << 8)  |
                        static_cast<uint32_t>(resp[4]);
        if (seed == 0) return true;
        uint32_t key = calculate_ford_lfsr_key(seed);
        uint8_t key_cmd[5] = {
            0x27, static_cast<uint8_t>(level + 1U),
            static_cast<uint8_t>((key >> 16) & 0xFF),
            static_cast<uint8_t>((key >> 8) & 0xFF),
            static_cast<uint8_t>(key & 0xFF)
        };
        delay(20);
        if (execute_uds_iso_tp(key_cmd, 5, resp, resp_len, 500) &&
            resp_len >= 2 && resp[0] == 0x67 && resp[1] == static_cast<uint8_t>(level + 1U)) {
            return true;
        }
    }
    return false;
}

static bool unlock_security_access() {
    // NV4T-14C026-AE requires Level 3 (0x27 0x03 -> 0x27 0x04) for WriteDataByIdentifier (0x2E) on DE00..DE0A
    if (unlock_security_level(0x03)) return true;
    return unlock_security_level(0x01);
}

// Raw UDS Endpoint (/api/uds)
static void handle_api_uds() {
    if (!g_twai_ok) {
        g_server.send(503, "application/json", "{\"ok\":false,\"msg\":\"CAN driver offline\"}");
        return;
    }

    String cmd = "";
    if (g_server.hasArg("raw")) {
        cmd = g_server.arg("raw");
    } else if (g_server.hasArg("cmd")) {
        cmd = g_server.arg("cmd");
    }

    cmd.trim();
    if (cmd.length() == 0) {
        g_server.send(400, "application/json", "{\"ok\":false,\"msg\":\"Missing raw hex parameter\"}");
        return;
    }

    cmd.replace("0x", "");
    cmd.replace("0X", "");
    cmd.replace(" ", "");
    cmd.replace("-", "");

    if (cmd.length() % 2 != 0 || cmd.length() > 64) {
        g_server.send(400, "application/json", "{\"ok\":false,\"msg\":\"Invalid hex length\"}");
        return;
    }

    uint8_t raw_bytes[32] = {0};
    size_t byte_count = cmd.length() / 2;
    for (size_t i = 0; i < byte_count; i++) {
        char hex_byte[3] = { cmd[i*2], cmd[i*2 + 1], '\0' };
        raw_bytes[i] = static_cast<uint8_t>(strtoul(hex_byte, nullptr, 16));
    }

    // Auto-detect single frame length byte
    uint8_t req_buf[32] = {0};
    size_t req_len = byte_count;
    if (byte_count <= 7 && raw_bytes[0] > 7) {
        memcpy(req_buf, raw_bytes, byte_count);
    } else if (byte_count > 1 && raw_bytes[0] <= 7 && raw_bytes[0] == (byte_count - 1)) {
        req_len = byte_count - 1;
        memcpy(req_buf, &raw_bytes[1], req_len);
    } else {
        memcpy(req_buf, raw_bytes, byte_count);
    }

    uint8_t resp[256];
    uint16_t resp_len = 0;
    bool ok = execute_uds_iso_tp(req_buf, req_len, resp, resp_len, 400);

    // Format TX string
    char tx_str[64] = {0};
    for (size_t i = 0; i < req_len && i < 16; i++) {
        snprintf(&tx_str[strlen(tx_str)], 4, "%02X ", req_buf[i]);
    }
    if (strlen(tx_str) > 0 && tx_str[strlen(tx_str)-1] == ' ') tx_str[strlen(tx_str)-1] = '\0';

    if (!ok || resp_len == 0) {
        char err_json[180];
        snprintf(err_json, sizeof(err_json),
                 "{\"ok\":false,\"tx\":\"%s\",\"msg\":\"Timeout (400ms) waiting for response on 0x728\"}",
                 tx_str);
        g_server.send(200, "application/json", err_json);
        return;
    }

    // Format RX string
    char rx_str[512] = {0};
    for (size_t i = 0; i < resp_len && i < 120; i++) {
        snprintf(&rx_str[strlen(rx_str)], 4, "%02X ", resp[i]);
    }
    if (strlen(rx_str) > 0 && rx_str[strlen(rx_str)-1] == ' ') rx_str[strlen(rx_str)-1] = '\0';

    // Decode UDS Response
    const char *desc = "Response Received";
    uint8_t resp_sid = resp[0];

    if (resp_sid == 0x50) desc = "Positive: DiagnosticSessionControl";
    else if (resp_sid == 0x51) desc = "Positive: ECUReset (Rebooting)";
    else if (resp_sid == 0x62) desc = "Positive: ReadDataByIdentifier";
    else if (resp_sid == 0x6E) desc = "Positive: WriteDataByIdentifier";
    else if (resp_sid == 0x67) desc = "Positive: SecurityAccess";
    else if (resp_sid == 0x54) desc = "Positive: ClearDiagnosticInfo (DTCs Cleared)";
    else if (resp_sid == 0x59) desc = "Positive: ReadDTCInformation";
    else if (resp_sid == 0x7F) {
        uint8_t nrc = (resp_len >= 3) ? resp[2] : 0;
        if (nrc == 0x12) desc = "Negative: SubFunctionNotSupported";
        else if (nrc == 0x13) desc = "Negative: IncorrectMessageLength";
        else if (nrc == 0x22) desc = "Negative: ConditionsNotCorrect";
        else if (nrc == 0x31) desc = "Negative: RequestOutOfRange";
        else if (nrc == 0x33) desc = "Negative: SecurityAccessDenied";
        else if (nrc == 0x35) desc = "Negative: InvalidKey";
        else if (nrc == 0x36) desc = "Negative: ExceedNumberOfAttempts";
        else desc = "Negative Response (0x7F)";
    }

    char resp_json[600];
    snprintf(resp_json, sizeof(resp_json),
             "{\"ok\":true,\"tx\":\"%s\",\"rx\":\"%s\",\"rx_id\":\"0x728\",\"desc\":\"%s\"}",
             tx_str, rx_str, desc);
    g_server.send(200, "application/json", resp_json);
}

static uint16_t resolve_asbuilt_did(const String &did_arg, const String &addr_arg) {
    if (did_arg.length() > 0) {
        String clean = did_arg;
        clean.trim(); clean.toUpperCase(); clean.replace("0X", "");
        uint16_t val = static_cast<uint16_t>(strtoul(clean.c_str(), nullptr, 16));
        if (val >= 0xDE00 && val <= 0xDE20) return val;
    }
    if (addr_arg.length() >= 6 && addr_arg.startsWith("720-")) {
        int blk = atoi(addr_arg.substring(4, 6).c_str());
        if (blk >= 1 && blk <= 16) {
            return static_cast<uint16_t>(0xDE00 + (blk - 1));
        }
    }
    return 0xDE00;
}

// AsBuilt Read Endpoint (/api/asbuilt/read)
static void handle_api_asbuilt_read() {
    if (!g_twai_ok) {
        g_server.send(503, "application/json", "{\"ok\":false,\"msg\":\"CAN driver offline\"}");
        return;
    }

    uint16_t did = resolve_asbuilt_did(
        g_server.hasArg("did") ? g_server.arg("did") : "",
        g_server.hasArg("addr") ? g_server.arg("addr") : ""
    );

    // 1. Enter Extended Diagnostic Session (10 03) first!
    uint8_t ses_req[2] = { 0x10, 0x03 };
    uint8_t resp[256];
    uint16_t resp_len = 0;
    execute_uds_iso_tp(ses_req, 2, resp, resp_len, 350);
    delay(20);

    // 2. Query DID (22 <DID_HI> <DID_LO>)
    uint8_t req[3] = { 0x22, static_cast<uint8_t>((did >> 8) & 0xFF), static_cast<uint8_t>(did & 0xFF) };
    bool ok = execute_uds_iso_tp(req, 3, resp, resp_len, 650);
    if (!ok) {
        char tmsg[128];
        snprintf(tmsg, sizeof(tmsg), "{\"ok\":false,\"msg\":\"Timeout reading DID 0x%04X over CAN\"}", did);
        g_server.send(200, "application/json", tmsg);
        return;
    }

    if (resp_len < 3 || resp[0] != 0x62) {
        char err[180];
        uint8_t nrc = (resp_len >= 3 && resp[0] == 0x7F) ? resp[2] : 0;
        snprintf(err, sizeof(err), "{\"ok\":false,\"msg\":\"Cluster rejected read (SID=0x%02X, NRC=0x%02X)\"}", resp[0], nrc);
        g_server.send(200, "application/json", err);
        return;
    }

    char raw_hex[512] = {0};
    size_t payload_len = resp_len - 3;
    for (size_t i = 0; i < payload_len && i < 120; i++) {
        snprintf(&raw_hex[i * 2], 3, "%02X", resp[3 + i]);
    }

    char json_resp[600];
    snprintf(json_resp, sizeof(json_resp),
             "{\"ok\":true,\"did\":\"%04X\",\"len\":%u,\"raw\":\"%s\"}",
             did, static_cast<unsigned>(payload_len), raw_hex);
    g_server.send(200, "application/json", json_resp);
}

// Helper: Write a full DID block with automatic Level 3 / Level 1 16-byte SecurityAccess unlock
static bool write_asbuilt_did_block(uint16_t did, const uint8_t *block, size_t block_len, uint8_t &out_sid, uint8_t &out_nrc) {
    uint8_t resp[256];
    uint16_t resp_len = 0;
    out_sid = 0;
    out_nrc = 0;

    uint8_t write_req[132];
    write_req[0] = 0x2E;
    write_req[1] = static_cast<uint8_t>((did >> 8) & 0xFF);
    write_req[2] = static_cast<uint8_t>(did & 0xFF);
    memcpy(&write_req[3], block, block_len);

    // 1. Try Level 1 first (standard Ford AsBuilt programming), then Level 3
    bool unlocked = unlock_security_level(0x01);
    if (!unlocked) {
        unlocked = unlock_security_level(0x03);
    }

    if (!unlocked) {
        out_sid = 0x7F;
        out_nrc = 0x33;
        Serial.printf("[UDS] Security unlock failed for DID 0x%04X, write aborted\n", did);
        return false;
    }
    delay(25);

    if (execute_uds_iso_tp(write_req, 3 + block_len, resp, resp_len, 1500) &&
        resp_len >= 1 && resp[0] == 0x6E) {
        out_sid = 0x6E;
        return true;
    }

    out_sid = (resp_len > 0) ? resp[0] : 0;
    out_nrc = (resp_len >= 3 && resp[0] == 0x7F) ? resp[2] : 0;
    return false;

    return false;
}

// AsBuilt Write Endpoint (/api/asbuilt/write)
// Implements UDS Read-Modify-Write with exact NV4T-14C026-AE DID lengths (8 bytes for DE00..DE06/DE08..DE0A, 10 bytes for DE07)
static void handle_api_asbuilt_write() {
    if (!g_twai_ok) {
        g_server.send(503, "application/json", "{\"ok\":false,\"msg\":\"CAN driver offline\"}");
        return;
    }

    if (!g_server.hasArg("did") && !g_server.hasArg("addr")) {
        g_server.send(400, "application/json", "{\"ok\":false,\"msg\":\"Missing did or addr parameter\"}");
        return;
    }
    if (!g_server.hasArg("data")) {
        g_server.send(400, "application/json", "{\"ok\":false,\"msg\":\"Missing data parameter\"}");
        return;
    }

    String did_str  = g_server.hasArg("did") ? g_server.arg("did") : "";
    String data_str = g_server.arg("data");
    String addr_str = g_server.hasArg("addr") ? g_server.arg("addr") : "";

    data_str.trim(); data_str.toUpperCase(); data_str.replace(" ", ""); data_str.replace("-", "");
    addr_str.trim(); addr_str.toUpperCase();

    if (data_str.length() == 0 || data_str.length() % 2 != 0) {
        g_server.send(400, "application/json", "{\"ok\":false,\"msg\":\"Invalid hex length (must be non-empty and even)\"}");
        return;
    }

    uint16_t did = resolve_asbuilt_did(did_str, addr_str);
    size_t in_data_bytes = data_str.length() / 2;

    uint8_t user_bytes[64] = {0};
    for (size_t i = 0; i < in_data_bytes && i < sizeof(user_bytes); ++i) {
        char hb[3] = { data_str[i * 2], data_str[i * 2 + 1], '\0' };
        user_bytes[i] = static_cast<uint8_t>(strtoul(hb, nullptr, 16));
    }

    // Determine target line number within the DID (720-XX-01 = line 1 [bytes 0..4], 720-XX-02 = line 2 [bytes 5..end])
    int target_line = 1;
    if (addr_str.length() >= 9) {
        String line_sub = addr_str.substring(addr_str.length() - 2);
        target_line = atoi(line_sub.c_str());
        if (target_line < 1) target_line = 1;
    }

    // 1. Enter Extended Diagnostic Session (10 03)
    uint8_t ses_req[2] = { 0x10, 0x03 };
    uint8_t resp[256];
    uint16_t resp_len = 0;
    execute_uds_iso_tp(ses_req, 2, resp, resp_len, 350);
    delay(20);

    // 2. Read current full DID block from cluster via UDS Service 0x22
    uint8_t read_req[3] = { 0x22, static_cast<uint8_t>((did >> 8) & 0xFF), static_cast<uint8_t>(did & 0xFF) };
    uint8_t read_resp[256] = {0};
    uint16_t read_resp_len = 0;
    bool read_ok = execute_uds_iso_tp(read_req, 3, read_resp, read_resp_len, 650);

    // Exact ROM DID lengths in NV4T-14C026-AE (0x0B0FE4..0x0B10BE): DE07 is 10 bytes, all other DE00..DE0A are 8 bytes
    uint8_t full_block[32] = {0};
    size_t full_block_len = (did == 0xDE07) ? 10U : 8U;

    if (read_ok && read_resp_len >= 4 && read_resp[0] == 0x62) {
        full_block_len = read_resp_len - 3;
        if (full_block_len > sizeof(full_block)) full_block_len = sizeof(full_block);
        memcpy(full_block, &read_resp[3], full_block_len);
        Serial.printf("[UDS] Read-Modify-Write: Loaded cluster DID 0x%04X (%u bytes)\n", did, (unsigned)full_block_len);
    }

    // 3. Patch user modifications into the full DID block (never include FORScan display checksum byte!)
    if (in_data_bytes == full_block_len) {
        memcpy(full_block, user_bytes, full_block_len);
    } else if (target_line == 1) {
        // Line -01 is 5 data bytes (bytes 0..4). If user pasted 6 bytes (with FORScan checksum), strip 6th byte.
        size_t copy_len = (in_data_bytes >= 5U) ? 5U : in_data_bytes;
        if (copy_len > full_block_len) copy_len = full_block_len;
        memcpy(&full_block[0], user_bytes, copy_len);
    } else if (target_line >= 2 && full_block_len > 5U) {
        // Line -02 starts at byte 5 (3 data bytes for 8B DIDs, 5 data bytes for 10B DE07).
        // If user pasted an extra FORScan checksum byte, clamp to (full_block_len - 5).
        size_t max_line2 = full_block_len - 5U;
        size_t copy_len = (in_data_bytes > max_line2) ? max_line2 : in_data_bytes;
        memcpy(&full_block[5], user_bytes, copy_len);
    }

    // 4. Unlock Security Access & Write Data By Identifier (0x2E)
    uint8_t out_sid = 0, out_nrc = 0;
    bool write_ok = write_asbuilt_did_block(did, full_block, full_block_len, out_sid, out_nrc);

    if (!write_ok) {
        char err[220];
        const char *reason = (out_nrc == 0x13) ? "Incorrect length for DID" :
                             (out_nrc == 0x33) ? "Security access denied" :
                             (out_nrc == 0x35) ? "Invalid security key" :
                             (out_nrc == 0x31) ? "Request out of range" :
                             (out_nrc == 0x22) ? "Conditions not correct" : "UDS write error";
        snprintf(err, sizeof(err),
                 "{\"ok\":false,\"msg\":\"Write failed on DID 0x%04X (SID=0x%02X, NRC=0x%02X: %s, len=%uB).\"}",
                 did, out_sid, out_nrc, reason, (unsigned)full_block_len);
        g_server.send(200, "application/json", err);
        return;
    }

    // 5. Clear DTCs (0x14 FF FF FF) & Soft Reset (0x11 0x03) so changes take effect immediately
    delay(30);
    uint8_t clr_cmd[4] = { 0x14, 0xFF, 0xFF, 0xFF };
    execute_uds_iso_tp(clr_cmd, 4, resp, resp_len, 1500);
    delay(30);
    uint8_t reset_cmd[2] = { 0x11, 0x03 };
    execute_uds_iso_tp(reset_cmd, 2, resp, resp_len, 350);
    g_sim.power_change_ms = millis();

    char ok_json[220];
    snprintf(ok_json, sizeof(ok_json),
             "{\"ok\":true,\"msg\":\"Successfully burned DID 0x%04X (%u bytes) to cluster EEPROM & cleared DTCs!\"}",
             did, (unsigned)full_block_len);
    g_server.send(200, "application/json", ok_json);
}

// Core routine to check & program 720-09-01 (DID 0xDE08: FLP=PCM CAN 0x424, ESA=Off) + Clear DTCs
static bool ensure_bench_can_fuel_asbuilt(bool force_write, String &status_msg) {
    if (!g_twai_ok) {
        status_msg = "CAN driver offline";
        return false;
    }

    uint8_t resp[256];
    uint16_t resp_len = 0;

    // 1. Enter Extended Session (10 03)
    uint8_t ses_req[2] = { 0x10, 0x03 };
    execute_uds_iso_tp(ses_req, 2, resp, resp_len, 350);
    delay(20);

    // 2. Read DID 0xDE08 (720-09-01 / 720-09-02, 8 bytes)
    uint8_t read_de08[3] = { 0x22, 0xDE, 0x08 };
    uint8_t de08[16] = { 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
    size_t de08_len = 8U;
    bool read_ok = execute_uds_iso_tp(read_de08, 3, resp, resp_len, 650);
    if (read_ok && resp_len >= 4 && resp[0] == 0x62) {
        de08_len = resp_len - 3;
        if (de08_len > sizeof(de08)) de08_len = sizeof(de08);
        memcpy(de08, &resp[3], de08_len);
    } else if (!force_write) {
        status_msg = "Cluster did not respond to 22 DE 08";
        return false;
    }

    // Check 720-09-01 bits:
    //   - de08[1] bit 6 (0x40) = FuelLvl PCM (FLP): 1 = PCM CAN 0x424, 0 = IPC physical analog sender pins
    //   - de08[0] bit 4 (0x10) = Evasive Steering Assist (ESA): 0 = Disabled
    const bool need_de08_patch = ((de08[1] & 0x40U) == 0U) || ((de08[0] & 0x10U) != 0U);

    if (need_de08_patch || force_write) {
        de08[1] |= 0x40U;  // FLP = PCM (read Fuel & DTE from CAN 0x424, ignore open analog pins!)
        de08[0] &= ~0x10U; // ESA = Disabled

        uint8_t sid = 0, nrc = 0;
        if (!write_asbuilt_did_block(0xDE08, de08, de08_len, sid, nrc)) {
            char buf[160];
            snprintf(buf, sizeof(buf), "DE08 write failed (SID=0x%02X, NRC=0x%02X)", sid, nrc);
            status_msg = buf;
            return false;
        }
        Serial.println("[UDS] Patched 720-09-01 (DE08): FuelLvl Source = PCM CAN 0x424 (0x40), ESA = Off!");

        // Clear DTCs (0x14 FF FF FF) & Soft Reset (0x11 0x03)
        delay(30);
        uint8_t clr_cmd[4] = { 0x14, 0xFF, 0xFF, 0xFF };
        execute_uds_iso_tp(clr_cmd, 4, resp, resp_len, 1500);
        delay(30);
        uint8_t rst_cmd[2] = { 0x11, 0x03 };
        execute_uds_iso_tp(rst_cmd, 2, resp, resp_len, 350);
        g_sim.power_change_ms = millis();
        status_msg = "720-09-01 (DE08) burned to EEPROM (Fuel=CAN 0x424, ESA=Off), DTCs cleared & cluster rebooted!";
        return true;
    }

    // Even if DE08 was already set to CAN Fuel, clear any latched historical DTCs once
    uint8_t clr_cmd[4] = { 0x14, 0xFF, 0xFF, 0xFF };
    execute_uds_iso_tp(clr_cmd, 4, resp, resp_len, 1500);
    status_msg = "720-09-01 (DE08) already set to CAN Fuel (0x40); cleared DTCs!";
    return true;
}

// 1-Click Fix: Program CAN Fuel (/api/asbuilt/quick_fuel)
static void handle_api_asbuilt_quick_fuel() {
    String msg;
    bool ok = ensure_bench_can_fuel_asbuilt(true, msg);
    String json = String("{\"ok\":") + (ok ? "true" : "false") + ",\"msg\":\"" + msg + "\"}";
    g_server.send(200, "application/json", json);
}

static void handle_api_control() {
    uint32_t now = millis();
    bool need_tx = false;

    if (g_server.hasArg("manual")) {
        g_sim.manual_override = (g_server.arg("manual").toInt() != 0);
    }

    if (g_server.hasArg("action")) {
        String act = g_server.arg("action");
        if (act.equalsIgnoreCase("needle_sweep")) {
            g_sim.manual_override = true;
            g_sim.power_state = POWER_RUN;
            g_sim.needle_sweep_active = true;
            g_sim.needle_sweep_start_ms = now;
            g_server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Needle sweep triggered\"}");
            return;
        }
    }

    if (g_server.hasArg("rpm")) {
        g_sim.manual_override = true;
        g_sim.rpm = static_cast<uint16_t>(g_server.arg("rpm").toInt());
        need_tx = true;
    }
    if (g_server.hasArg("speed")) {
        g_sim.manual_override = true;
        float spd_kph = g_server.arg("speed").toFloat();
        g_sim.speed_kph_x100 = static_cast<uint16_t>(spd_kph * 100.0f);
        need_tx = true;
    }
    if (g_server.hasArg("fuel")) {
        g_sim.manual_override = true;
        int fuel = g_server.arg("fuel").toInt();
        if (fuel < 0) fuel = 0; if (fuel > 100) fuel = 100;
        g_sim.fuel_pct = static_cast<uint8_t>(fuel);
        need_tx = true;
    }
    if (g_server.hasArg("temp")) {
        g_sim.manual_override = true;
        int temp = g_server.arg("temp").toInt();
        if (temp < 0) temp = 0; if (temp > 140) temp = 140;
        g_sim.coolant_temp_c = static_cast<uint8_t>(temp);
        need_tx = true;
    }
    if (g_server.hasArg("boost")) {
        g_sim.manual_override = true;
        float boost_psi = g_server.arg("boost").toFloat();
        float map_kpa = (boost_psi + 14.696f) * 6.89476f;
        if (map_kpa < 20.0f) map_kpa = 20.0f;
        g_sim.boost_kpa_x10 = static_cast<uint16_t>(map_kpa * 10.0f);
        need_tx = true;
    }
    if (g_server.hasArg("awd")) {
        g_sim.manual_override = true;
        int awd = g_server.arg("awd").toInt();
        if (awd < 0) awd = 0; if (awd > 1800) awd = 1800;
        g_sim.awd_rear_tq_nm = static_cast<uint16_t>(awd);
        need_tx = true;
    }
    if (g_server.hasArg("amb") || g_server.hasArg("amb_temp")) {
        int amb = g_server.hasArg("amb") ? g_server.arg("amb").toInt() : g_server.arg("amb_temp").toInt();
        if (amb < -40) amb = -40; if (amb > 85) amb = 85;
        g_sim.ambient_temp_c = static_cast<int8_t>(amb);
        need_tx = true;
    }
    if (g_server.hasArg("dimmer")) {
        int dim = g_server.arg("dimmer").toInt();
        if (dim < 0) dim = 0; if (dim > 100) dim = 100;
        g_sim.dimmer_lvl = static_cast<uint8_t>(dim);
        need_tx = true;
    }
    if (g_server.hasArg("day_night")) {
        int dn = g_server.arg("day_night").toInt();
        g_sim.day_night_mode = static_cast<uint8_t>(dn);
        need_tx = true;
    }
    if (g_server.hasArg("oil") || g_server.hasArg("oil_life")) {
        int oil = g_server.hasArg("oil") ? g_server.arg("oil").toInt() : g_server.arg("oil_life").toInt();
        if (oil < 0) oil = 0; if (oil > 100) oil = 100;
        g_sim.oil_life_pct = static_cast<uint8_t>(oil);
        need_tx = true;
    }
    if (g_server.hasArg("tpms")) {
        int tpms = g_server.arg("tpms").toInt();
        if (tpms < 0) tpms = 0; if (tpms > 500) tpms = 500;
        g_sim.tpms_kpa = static_cast<uint16_t>(tpms);
        need_tx = true;
    }
    if (g_server.hasArg("gear")) {
        g_sim.manual_override = true;
        g_sim.gear = static_cast<uint8_t>(g_server.arg("gear").toInt());
        need_tx = true;
    }

    if (need_tx && g_sim.power_state != POWER_OFF) {
        uint8_t f[8];
        build_c2_0x108(g_sim, f);      send_can_frame(0x108U, f);
        build_c2_0x202(g_sim, f);      send_can_frame(0x202U, f);
        build_c2_0x424(g_sim, f);      send_can_frame(0x424U, f);
        build_c2_0x156(g_sim, f);      send_can_frame(0x156U, f);
        build_c2_0x0f8(g_sim, f);      send_can_frame(0x0F8U, f);
        build_c2_0x20c(f);             send_can_frame(0x20CU, f);
        build_c2_0x171(g_sim, f);      send_can_frame(0x171U, f);
        build_c2_0x230(g_sim, f);      send_can_frame(0x230U, f);
        build_c2_0x178(g_sim, f);      send_can_frame(0x178U, f);
        build_c2_0x3b2(g_sim, now, f); send_can_frame(0x3B2U, f);
        build_c2_0x3b5(g_sim, f);      send_can_frame(0x3B5U, f);
    }

    g_server.send(200, "application/json", "{\"ok\":true}");
}

static void handle_api_odometer() {
    if (!g_twai_ok) {
        g_server.send(503, "application/json", "{\"ok\":false,\"msg\":\"CAN driver offline\"}");
        return;
    }

    String action = g_server.hasArg("action") ? g_server.arg("action") : "read";

    if (action.equalsIgnoreCase("read")) {
        // 1. Enter Extended Session (10 03)
        uint8_t ses[2] = { 0x10, 0x03 };
        uint8_t resp[256];
        uint16_t resp_len = 0;
        execute_uds_iso_tp(ses, 2, resp, resp_len, 350);
        delay(20);

        // 2. Read NVM Odometer DID 0x404C (22 40 4C)
        uint8_t req[3] = { 0x22, 0x40, 0x4C };
        bool ok = execute_uds_iso_tp(req, 3, resp, resp_len, 650);

        if (!ok || resp_len < 6 || resp[0] != 0x62 || resp[1] != 0x40 || resp[2] != 0x4C) {
            uint8_t nrc = (resp_len >= 3 && resp[0] == 0x7F) ? resp[2] : 0;
            char err[180];
            snprintf(err, sizeof(err), "{\"ok\":false,\"msg\":\"Cluster rejected read DID 0x404C (SID=0x%02X, NRC=0x%02X)\"}",
                     (resp_len > 0) ? resp[0] : 0, nrc);
            g_server.send(200, "application/json", err);
            return;
        }

        uint32_t odo_km = (static_cast<uint32_t>(resp[3]) << 16) |
                          (static_cast<uint32_t>(resp[4]) << 8)  |
                          static_cast<uint32_t>(resp[5]);
        uint32_t odo_mi = static_cast<uint32_t>(roundf(odo_km * 0.621371f));

        g_sim.live_cluster_odo_km = odo_km;

        char json[220];
        snprintf(json, sizeof(json),
                 "{\"ok\":true,\"action\":\"read\",\"nvm_km\":%lu,\"nvm_mi\":%lu,\"raw\":\"%02X%02X%02X\"}",
                 static_cast<unsigned long>(odo_km),
                 static_cast<unsigned long>(odo_mi),
                 resp[3], resp[4], resp[5]);
        g_server.send(200, "application/json", json);
        return;
    } else if (action.equalsIgnoreCase("write")) {
        uint32_t target_km = 0;
        if (g_server.hasArg("km")) {
            target_km = static_cast<uint32_t>(g_server.arg("km").toInt());
        } else if (g_server.hasArg("miles")) {
            float mi = g_server.arg("miles").toFloat();
            target_km = static_cast<uint32_t>(roundf(mi * 1.609344f));
        }

        if (target_km == 0 || target_km > 2000000U) {
            g_server.send(400, "application/json", "{\"ok\":false,\"msg\":\"Invalid odometer value (1..2,000,000 km)\"}");
            return;
        }

        // 0. Force KOEO (Key-On Engine-Off): RPM=0, Speed=0, Gear=Park, EngOn=0
        // Ford IPC ROM at 0x0006C36A enforces NRC 0x22 (ConditionsNotCorrect) if RPM > 0, Speed > 0, or Gear != Park!
        g_sim.rpm = 0U;
        g_sim.speed_kph_x100 = 0U;
        g_sim.gear = 15U; // Park
        g_sim.throttle_pct = 0U;
        g_sim.brake_pct = 0U;
        g_sim.manual_override = true;
        
        uint8_t f_koeo[8];
        for (int i = 0; i < 6; i++) {
            build_c2_0x108(g_sim, f_koeo); send_can_frame(0x108U, f_koeo);
            build_c2_0x167(g_sim, f_koeo); send_can_frame(0x167U, f_koeo);
            build_c2_0x201(g_sim, f_koeo); send_can_frame(0x201U, f_koeo);
            build_c2_0x202(g_sim, f_koeo); send_can_frame(0x202U, f_koeo);
            build_c2_0x204(g_sim, f_koeo); send_can_frame(0x204U, f_koeo);
            build_c2_0x171(g_sim, f_koeo); send_can_frame(0x171U, f_koeo);
            build_c2_0x230(g_sim, f_koeo); send_can_frame(0x230U, f_koeo);
            delay(20);
        }

        // 1. Enter Extended Session (10 03)
        uint8_t ses[2] = { 0x10, 0x03 };
        uint8_t resp[256];
        uint16_t resp_len = 0;
        execute_uds_iso_tp(ses, 2, resp, resp_len, 350);
        delay(25);

        // 2. Unlock Security Access Level 3 (0x27 0x03)
        if (!unlock_security_level(0x03)) {
            // Fallback: Level 1
            if (!unlock_security_level(0x01)) {
                g_server.send(200, "application/json", "{\"ok\":false,\"msg\":\"Security Access Denied (Failed to unlock Level 3/1 via zaCK HMAC-SHA1)\"}");
                return;
            }
        }
        delay(25);

        // 3. Write Data By Identifier (2E 40 4C <B0> <B1> <B2>)
        uint8_t wreq[6];
        wreq[0] = 0x2E;
        wreq[1] = 0x40;
        wreq[2] = 0x4C;
        wreq[3] = static_cast<uint8_t>((target_km >> 16) & 0xFF);
        wreq[4] = static_cast<uint8_t>((target_km >> 8) & 0xFF);
        wreq[5] = static_cast<uint8_t>(target_km & 0xFF);

        bool wok = execute_uds_iso_tp(wreq, 6, resp, resp_len, 1500);

        if (!wok || resp_len < 1 || resp[0] != 0x6E) {
            uint8_t nrc = (resp_len >= 3 && resp[0] == 0x7F) ? resp[2] : 0;
            const char *reason = (nrc == 0x31) ? "RequestOutOfRange (Ford Monotonicity: Odometer can only be INCREASED!)" :
                                 (nrc == 0x33) ? "SecurityAccessDenied" :
                                 (nrc == 0x22) ? "ConditionsNotCorrect" : "Write rejected by cluster";
            char err[260];
            snprintf(err, sizeof(err),
                     "{\"ok\":false,\"msg\":\"Write failed (SID=0x%02X, NRC=0x%02X: %s)\"}",
                     (resp_len > 0) ? resp[0] : 0, nrc, reason);
            g_server.send(200, "application/json", err);
            return;
        }

        // 4. Clear DTCs & Reboot Cluster so new odometer shows immediately
        delay(30);
        uint8_t clr_cmd[4] = { 0x14, 0xFF, 0xFF, 0xFF };
        execute_uds_iso_tp(clr_cmd, 4, resp, resp_len, 1500);
        delay(30);
        uint8_t rst_cmd[2] = { 0x11, 0x03 };
        execute_uds_iso_tp(rst_cmd, 2, resp, resp_len, 350);
        g_sim.power_change_ms = millis();

        g_sim.live_cluster_odo_km = target_km;
        uint32_t target_mi = static_cast<uint32_t>(roundf(target_km * 0.621371f));

        char ok_json[260];
        snprintf(ok_json, sizeof(ok_json),
                 "{\"ok\":true,\"km\":%lu,\"miles\":%lu,\"msg\":\"Cluster odometer programmed successfully to %lu km (%lu mi) & cluster rebooted!\"}",
                 static_cast<unsigned long>(target_km),
                 static_cast<unsigned long>(target_mi),
                 static_cast<unsigned long>(target_km),
                 static_cast<unsigned long>(target_mi));
        g_server.send(200, "application/json", ok_json);
        return;
    }

    g_server.send(400, "application/json", "{\"ok\":false,\"msg\":\"Invalid action\"}");
}

// ============================================================================
// Setup
// ============================================================================
// ============================================================================
// BLUETOOTH LE UDS BRIDGE  (added - purely additive, gateway/sim/web untouched)
// Lets the Ford As-Built tablet run UDS / as-built over BLE through this dongle,
// reaching ANY module on the car (not just the 0x720 cluster). Wire protocol is
// byte-identical to the tablet's bridge: FA type seq lenLo lenHi payload crc8
// (CRC-8 poly 0x07 over header+payload). ISO-TP runs locally via execute_uds_iso_tp.
// Incoming bytes are queued and parsed in loop() so the long UDS transactions never
// block the BLE host task.
// ============================================================================
#define FABBR_SOF   0xFA
#define FABBR_MAXPL 600
#define FABBR_PROTO 1
static const char* FABBR_SVC = "fab10001-5a3e-4c1b-9f0d-6f0a7c2e1b01";
static const char* FABBR_RXC = "fab10002-5a3e-4c1b-9f0d-6f0a7c2e1b01"; // tablet -> dongle (write)
static const char* FABBR_TXC = "fab10003-5a3e-4c1b-9f0d-6f0a7c2e1b01"; // dongle -> tablet (notify)
enum { FABBR_HELLO = 0x01, FABBR_CANCFG = 0x02, FABBR_UDS = 0x03, FABBR_MODE = 0x04, FABBR_STATUS = 0x05, FABBR_FOTA = 0x06, FABBR_BATT = 0x07,
       FABBR_LEARN = 0x08, FABBR_BTNMODE = 0x09, FABBR_TX = 0x0A, FABBR_CAPTURE = 0x0B };

static uint8_t fabbr_crc8(const uint8_t* d, size_t n) {
    uint8_t c = 0;
    for (size_t i = 0; i < n; i++) { c ^= d[i]; for (int b = 0; b < 8; b++) c = (c & 0x80) ? (uint8_t)((c << 1) ^ 0x07) : (uint8_t)(c << 1); }
    return c;
}
static size_t fabbr_build(uint8_t type, uint8_t seq, const uint8_t* pl, size_t len, uint8_t* out) {
    out[0] = FABBR_SOF; out[1] = type; out[2] = seq; out[3] = (uint8_t)len; out[4] = (uint8_t)(len >> 8);
    if (len) memcpy(out + 5, pl, len);
    out[5 + len] = fabbr_crc8(out + 1, 4 + len);
    return len + 6;
}
struct FabBrParser {
    int st = 0; uint8_t type = 0, seq = 0; uint16_t len = 0, pos = 0; uint8_t pl[FABBR_MAXPL];
    bool feed(uint8_t b) {
        switch (st) {
            case 0: if (b == FABBR_SOF) st = 1; return false;
            case 1: type = b; st = 2; return false;
            case 2: seq = b; st = 3; return false;
            case 3: len = b; st = 4; return false;
            case 4: len |= (uint16_t)(b << 8); pos = 0; if (len > FABBR_MAXPL) { st = 0; return false; } st = len ? 5 : 6; return false;
            case 5: pl[pos++] = b; if (pos >= len) st = 6; return false;   // CRC byte arrives next
            default: {
                st = 0;
                uint8_t hdr[4] = { type, seq, (uint8_t)len, (uint8_t)(len >> 8) };
                static uint8_t tmp[4 + FABBR_MAXPL];
                memcpy(tmp, hdr, 4); memcpy(tmp + 4, pl, len);
                return fabbr_crc8(tmp, 4 + len) == b;
            }
        }
    }
};

static NimBLECharacteristic* g_fabbr_tx = nullptr;
static StreamBufferHandle_t  g_fabbr_in = nullptr;
static FabBrParser           g_fabbr_parser;
static volatile bool         g_fabbr_connected = false;

// Overnight drain log lives in RTC memory so it survives deep sleep: one sample every
// 30 minutes while the car is off (the dongle wakes for ~0.3 s, samples, sleeps again).
#define DRAIN_SLOTS 48                         // 24 hours at 30 min
#define DRAIN_PERIOD_S 1800
struct DrainLog { uint32_t magic; uint16_t n; uint16_t mv[DRAIN_SLOTS]; };
RTC_NOINIT_ATTR static DrainLog g_drain;     // survives the restart that ends a nap (magic-checked)
static bool     g_sleep_enabled = true;        // persisted (forzac2_bus/sleep)
static uint32_t g_quiet_since   = 0;           // millis() the bus last went quiet (0 = active)
static uint32_t g_activity_ms   = 0;           // last BLE / web / UDS activity

static void drain_push(uint16_t mv) {
    if (g_drain.magic != 0xD7A1u) { g_drain.magic = 0xD7A1u; g_drain.n = 0; }
    if (g_drain.n < DRAIN_SLOTS) g_drain.mv[g_drain.n++] = mv;
    else { memmove(g_drain.mv, g_drain.mv + 1, (DRAIN_SLOTS - 1) * sizeof(uint16_t)); g_drain.mv[DRAIN_SLOTS - 1] = mv; }
}
// Volts per hour lost across the log (positive = draining), or 0 if too short.
static float drain_rate_vph() {
    if (g_drain.magic != 0xD7A1u || g_drain.n < 3) return 0.0f;
    float hours = (g_drain.n - 1) * (DRAIN_PERIOD_S / 3600.0f);
    return (g_drain.mv[0] - g_drain.mv[g_drain.n - 1]) / 1000.0f / hours;
}

// Battery tests: sampled at 200 Hz in a background task from the supply ADC.
enum : uint8_t { BT_IDLE = 0, BT_CRANK_WAIT = 1, BT_CHARGE_RUN = 2, BT_DONE = 3, BT_FAILED = 4 };
static volatile uint8_t g_bt_state = BT_IDLE;
static volatile uint8_t g_bt_kind  = 0;        // 1 = crank, 2 = charging
static float g_bt_rest = 0, g_bt_min = 0, g_bt_avg = 0;
static char  g_bt_verdict[64] = "";

static float supply_now() {
    if (g_vsense_ratio <= 0.0f) return 0.0f;
    return analogReadMilliVolts(VSENSE_PIN) / 1000.0f * g_vsense_ratio;
}

static void battery_test_task(void* arg) {
    const uint8_t kind = (uint8_t)(uintptr_t)arg;
    if (kind == 1) {
        // Resting voltage first, then wait up to 30 s for the starter dip and record its minimum.
        float rest = 0; for (int i = 0; i < 40; i++) { rest += supply_now(); vTaskDelay(pdMS_TO_TICKS(5)); } rest /= 40;
        g_bt_rest = rest; g_bt_min = rest;
        bool dipped = false;
        uint32_t t0 = millis(), dipEnd = 0;
        while (millis() - t0 < 30000U) {
            float v = supply_now();
            if (v < g_bt_min) g_bt_min = v;
            if (v < rest - 0.8f) { dipped = true; dipEnd = millis(); }
            if (dipped && millis() - dipEnd > 1500U) break;   // dip over: engine started
            vTaskDelay(pdMS_TO_TICKS(5));
        }
        if (!dipped) { snprintf(g_bt_verdict, sizeof(g_bt_verdict), "No crank seen - start the engine within 30 s"); g_bt_state = BT_FAILED; }
        else {
            snprintf(g_bt_verdict, sizeof(g_bt_verdict), "%s", g_bt_min >= 10.0f ? "GOOD - strong battery and starter"
                     : g_bt_min >= 9.6f ? "FAIR - battery is getting weak" : "WEAK - test or replace the battery");
            g_bt_state = BT_DONE;
        }
    } else {
        // Charging: 10 s average with the engine running.
        float sum = 0, mn = 99; int n = 0;
        for (uint32_t t0 = millis(); millis() - t0 < 10000U; n++) { float v = supply_now(); sum += v; if (v < mn) mn = v; vTaskDelay(pdMS_TO_TICKS(20)); }
        g_bt_avg = n ? sum / n : 0; g_bt_min = mn;
        snprintf(g_bt_verdict, sizeof(g_bt_verdict), "%s", g_bt_avg < 13.0f ? "NOT CHARGING - is the engine running?"
                 : g_bt_avg <= 14.9f ? "GOOD - alternator is charging" : "OVERCHARGING - check the charging system");
        g_bt_state = BT_DONE;
    }
    vTaskDelete(nullptr);
}

static bool battery_test_start(uint8_t kind, char* err, size_t cap) {
    if (!g_vsense_on || g_vsense_ratio <= 0.0f) { snprintf(err, cap, "voltage sensing not set up (ADC D32)"); return false; }
    if (g_bt_state == BT_CRANK_WAIT || g_bt_state == BT_CHARGE_RUN) { snprintf(err, cap, "a test is already running"); return false; }
    g_bt_kind = kind;
    g_bt_state = kind == 1 ? BT_CRANK_WAIT : BT_CHARGE_RUN;
    g_bt_verdict[0] = 0;
    g_bt_avg = g_bt_min = g_bt_rest = 0;
    xTaskCreatePinnedToCore(battery_test_task, "battest", 3072, (void*)(uintptr_t)kind, 3, nullptr, 1);
    return true;
}

static void fabbr_notify(const uint8_t* d, size_t n) {
    if (!g_fabbr_tx) return;
    const size_t CH = 180;                 // stay under the negotiated ATT MTU
    size_t off = 0;
    while (off < n) {
        size_t len = (n - off > CH) ? CH : (n - off);
        g_fabbr_tx->setValue((uint8_t*)d + off, len);
        g_fabbr_tx->notify();
        off += len;
        delay(3);
    }
}

// Serve one complete frame (runs in loop(), so the blocking UDS is fine here).
static void fabbr_serve() {
    static uint8_t out[FABBR_MAXPL + 6];
    static uint8_t p[FABBR_MAXPL];
    uint8_t type = g_fabbr_parser.type, seq = g_fabbr_parser.seq;
    uint16_t len = g_fabbr_parser.len; uint8_t* pl = g_fabbr_parser.pl;
    if (type == FABBR_HELLO) {
        g_ble_is_fab = true;
        g_fab_kind = (len >= 1 && (pl[0] == 2 || pl[0] == 3)) ? pl[0] : 1;
        g_btn_enabled = false;   // a new session never inherits button emulation
        g_btx.active = false;
        g_cap_on = false;        // and never inherits a running capture
        p[0] = FABBR_PROTO; p[1] = 1; p[2] = 26;           // firmware 1.26
        p[3] = (uint8_t)500; p[4] = (uint8_t)(500 >> 8);   // CAN 500 kbps
        fabbr_notify(out, fabbr_build(FABBR_HELLO | 0x80, seq, p, 5, out));
        return;
    }
    if (type == FABBR_CANCFG) {
        p[0] = 0;   // CAN is fixed at 500k HS-CAN on this dongle; accept the request
        fabbr_notify(out, fabbr_build(FABBR_CANCFG | 0x80, seq, p, 1, out));
        return;
    }
    if (type == FABBR_MODE) {
        // Bench-broadcast mode over BLE. Payload byte0 (if present): 1=enable bench
        // sim broadcast, 0=vehicle-safe/passive. No payload = query only.
        // Reply: {state(0/1), reason, hits} - reason 1 + hits>0 means the dongle
        // refused because a live vehicle is on the bus (that many sim IDs already live).
        uint8_t reason = 0, hits = 0;
        if (len >= 1) {
            if (pl[0] != 0) {
                uint16_t first = 0;
                int c = sim_collision_count(&first);
                if (adxl_in_motion()) {
                    // The dongle is physically moving -> it is in a live vehicle. Refuse.
                    g_bench_broadcast = false;
                    reason = 2;
                    Serial.printf("[SAFETY] Bench sim REFUSED - motion detected (%.2f g AC): vehicle moving\n", adxl_motion_level());
                } else if (c >= VPROOF_LIMIT) {
                    // Real powertrain/chassis sources are already on the bus -> refuse.
                    g_bench_broadcast = false;
                    reason = 1; hits = (uint8_t)(c > 255 ? 255 : c);
                    Serial.printf("[SAFETY] Bench sim REFUSED - %d powertrain/chassis IDs live (e.g. 0x%03X): vehicle present\n", c, first);
                } else {
                    collide_reset();
                    g_bench_broadcast = true;
                    g_mode_block = 0;
                    Serial.println("[SAFETY] Bench sim ENABLED (bus clear of sim source IDs - bench)");
                }
            } else {
                g_bench_broadcast = false;
                Serial.println("[SAFETY] Bench sim DISABLED (vehicle-safe / passive)");
            }
        } else if (g_mode_block) {
            reason = g_mode_block;   // surface a prior auto-exit (1=vehicle IDs, 2=motion)
        }
        p[0] = g_bench_broadcast ? 1 : 0;
        p[1] = reason;
        p[2] = hits;
        if (len >= 1) g_mode_block = 0;   // the app has now been told
        fabbr_notify(out, fabbr_build(FABBR_MODE | 0x80, seq, p, 3, out));
        return;
    }
    if (type == FABBR_BATT) {
        // {1}=start crank test, {2}=start charging test, {3}/{} = result + drain log
        // reply: {ok, state, kind, rest_mV(2), min_mV(2), avg_mV(2), drain_mVph(int16), drainN, verdictLen, verdict...}
        char err[64] = "";
        uint8_t cmd = len ? pl[0] : 3;
        bool ok = true;
        if (cmd == 1 || cmd == 2) ok = battery_test_start(cmd, err, sizeof(err));
        auto u16 = [&](size_t at, float v) { uint16_t x = (uint16_t)(v * 1000.0f); p[at] = (uint8_t)x; p[at + 1] = (uint8_t)(x >> 8); };
        p[0] = ok ? 0 : 1;
        p[1] = g_bt_state; p[2] = g_bt_kind;
        u16(3, g_bt_rest); u16(5, g_bt_min); u16(7, g_bt_avg);
        int16_t r = (int16_t)(drain_rate_vph() * 1000.0f);
        p[9] = (uint8_t)r; p[10] = (uint8_t)((uint16_t)r >> 8);
        p[11] = (g_drain.magic == 0xD7A1u) ? (uint8_t)g_drain.n : 0;
        const char* txt = ok ? g_bt_verdict : err;
        size_t tl = strlen(txt); if (tl > 60) tl = 60;
        p[12] = (uint8_t)tl;
        memcpy(p + 13, txt, tl);
        fabbr_notify(out, fabbr_build(FABBR_BATT | 0x80, seq, p, 13 + tl, out));
        return;
    }
    if (type == FABBR_FOTA) {
        // {1} = check -> {0, remoteVersion...};  {2} = start -> {0 ok | 1 + error text}
        char err[72] = "";
        uint8_t cmd = len ? pl[0] : 1;
        bool ok = (cmd == 2) ? fota_start(err, sizeof(err)) : fw_check_manifest(err, sizeof(err));
        size_t n = 1;
        p[0] = ok ? 0 : 1;
        const char* txt = ok ? (cmd == 2 ? "started" : g_fw_remote) : err;
        size_t tl = strlen(txt);
        if (tl > 60) tl = 60;
        memcpy(p + 1, txt, tl);
        n += tl;
        fabbr_notify(out, fabbr_build(FABBR_FOTA | 0x80, seq, p, n, out));
        return;
    }
    if (type == FABBR_STATUS) {
        // Power + bus status for the tablet's status bar / power popup.
        // Below 6 V the divider is only seeing USB back-feed: no OBD power at all.
        const bool usbOnly = g_vsense_on && g_vsense_ratio > 0.0f && g_supply_v < 6.0f;
        const bool supOk  = g_vsense_on && g_vsense_ratio > 0.0f && g_supply_v >= 6.0f;
        const bool battOk = g_batt_v > 0.5f && (millis() - g_batt_ms) < 30000U;
        uint16_t smv = supOk ? (uint16_t)(g_supply_v * 1000.0f) : 0;
        uint16_t bmv = battOk ? (uint16_t)(g_batt_v * 1000.0f) : 0;
        uint8_t mods = 0;
        for (uint8_t i = 0; i < g_route_n; i++) mods += (g_routes[i].bus == 2);
        p[0] = (supOk ? 1 : 0) | (battOk ? 2 : 0) | (g_bus2_enabled ? 4 : 0) | (g_bench_broadcast ? 8 : 0) |
               (usbOnly ? 16 : 0) | (sdp_ok() ? 32 : 0) | (adxl_in_motion() ? 64 : 0);
        p[1] = (uint8_t)smv; p[2] = (uint8_t)(smv >> 8);
        p[3] = (uint8_t)bmv; p[4] = (uint8_t)(bmv >> 8);
        p[5] = (uint8_t)g_bus2_kbps; p[6] = (uint8_t)(g_bus2_kbps >> 8);
        p[7] = mods;
        p[8] = g_can_bus ? g_can_bus : 1;
        p[9] = g_fota_state;
        p[10] = g_fota_pct;
        fabbr_notify(out, fabbr_build(FABBR_STATUS | 0x80, seq, p, 11, out));
        return;
    }
    if (type == FABBR_LEARN) {
        // {1, msLo, msHi} start baseline capture; {2, msLo, msHi} start press capture;
        // {3} fetch -> {phaseNow, n, n x [idLo,idHi, count(2), dlc, first[8], alt[8], mask[8]]}
        //   (press results only: IDs whose bits changed beyond the baseline noise, fewest changed bits first)
        const uint8_t cmd = len ? pl[0] : 3;
        const uint32_t now = millis();
        if (cmd == 1 || cmd == 2) {
            uint16_t ms = len >= 3 ? (uint16_t)(pl[1] | (pl[2] << 8)) : 2000;
            if (ms < 300) ms = 300;
            if (ms > 15000) ms = 15000;
            if (cmd == 1) memset(g_learn, 0, sizeof(g_learn));
            else for (int i = 0; i < LEARN_MAX_IDS; i++) if (g_learn[i].used) {   // keep noise, reset the rest
                g_learn[i].count = 0; memset(g_learn[i].mask, 0, 8); memset(g_learn[i].alt, 0, 8);
                memset(g_learn[i].edge, 0, sizeof(g_learn[i].edge));
                memcpy(g_learn[i].last, g_learn[i].first, 8);   // compare presses against the resting value
            }
            g_learn_start = now; g_learn_len = ms; g_learn_until = now + ms;
            g_learn_phase = cmd;
            p[0] = 0;
            fabbr_notify(out, fabbr_build(FABBR_LEARN | 0x80, seq, p, 1, out));
            return;
        }
        if ((int32_t)(now - g_learn_until) >= 0) g_learn_phase = 0;
        p[0] = g_learn_phase;
        // Keep only bits that look like a deliberate press: changed in the press
        // phase, NOT noise, and toggled a button-like number of times (edge count in
        // [MIN,MAX]). Counters/live data flip every frame -> above MAX -> dropped.
        // Emit fewest-bit candidates first; a clean button is usually 1 bit.
        static uint8_t cleanMask[LEARN_MAX_IDS][8];
        static uint8_t cleanEdge[LEARN_MAX_IDS];
        int order[LEARN_MAX_IDS], bits[LEARN_MAX_IDS], n = 0;
        for (int i = 0; i < LEARN_MAX_IDS; i++) {
            if (!g_learn[i].used) continue;
            LearnSlot& L = g_learn[i];
            uint8_t cm[8] = {0}; int c = 0, maxEdge = 0;
            for (int b = 0; b < 8; b++)
                for (int bit = 0; bit < 8; bit++) {
                    if (!(L.mask[b] & (1 << bit))) continue;
                    uint8_t e = L.edge[b][bit];
                    if (e >= LEARN_EDGE_MIN && e <= LEARN_EDGE_MAX) { cm[b] |= (1 << bit); c++; if (e > maxEdge) maxEdge = e; }
                }
            if (c >= 1 && c <= 8) {
                memcpy(cleanMask[n], cm, 8);
                cleanEdge[n] = (uint8_t)maxEdge;
                order[n] = i; bits[n] = c; n++;
            }
        }
        for (int a = 1; a < n; a++) for (int b = a; b > 0 && bits[b] < bits[b - 1]; b--) {
            int t = bits[b]; bits[b] = bits[b - 1]; bits[b - 1] = t;
            t = order[b]; order[b] = order[b - 1]; order[b - 1] = t;
            t = cleanEdge[b]; cleanEdge[b] = cleanEdge[b - 1]; cleanEdge[b - 1] = (uint8_t)t;
            uint8_t tmp[8]; memcpy(tmp, cleanMask[b], 8); memcpy(cleanMask[b], cleanMask[b - 1], 8); memcpy(cleanMask[b - 1], tmp, 8);
        }
        const int maxN = (FABBR_MAXPL - 2) / 30;   // hit is now 30 bytes (adds press-edge count)
        if (n > maxN) n = maxN;
        p[1] = (uint8_t)n;
        size_t o = 2;
        for (int k = 0; k < n; k++) {
            const LearnSlot& L = g_learn[order[k]];
            uint8_t av[8];
            for (int b = 0; b < 8; b++) av[b] = (uint8_t)(L.alt[b] & cleanMask[k][b]);
            p[o++] = (uint8_t)L.id; p[o++] = (uint8_t)(L.id >> 8);
            p[o++] = (uint8_t)L.count; p[o++] = (uint8_t)(L.count >> 8);
            p[o++] = L.dlc;
            memcpy(p + o, L.first, 8); o += 8;
            memcpy(p + o, av, 8); o += 8;
            memcpy(p + o, cleanMask[k], 8); o += 8;
            p[o++] = cleanEdge[k];      // presses detected on this button
        }
        fabbr_notify(out, fabbr_build(FABBR_LEARN | 0x80, seq, p, o, out));
        return;
    }
    if (type == FABBR_BTNMODE) {
        // {on} set, {} query -> {enabled}. Off at every boot; separate from bench simulation.
        if (len >= 1) {
            g_btn_enabled = pl[0] != 0;
            if (!g_btn_enabled) g_btx.active = false;
            Serial.printf("[SAFETY] Button emulation %s\n", g_btn_enabled ? "ENABLED by the app" : "disabled");
        }
        p[0] = g_btn_enabled ? 1 : 0;
        fabbr_notify(out, fabbr_build(FABBR_BTNMODE | 0x80, seq, p, 1, out));
        return;
    }
    if (type == FABBR_TX) {
        // {idLo,idHi, mask[8], value[8], repeat, intLo, intHi} -> {0 ok | 1 emulation off | 2 bad request}
        if (len < 21) { p[0] = 2; fabbr_notify(out, fabbr_build(FABBR_TX | 0x80, seq, p, 1, out)); return; }
        uint16_t id = (uint16_t)(pl[0] | (pl[1] << 8));
        if (!g_btn_enabled) { p[0] = 1; fabbr_notify(out, fabbr_build(FABBR_TX | 0x80, seq, p, 1, out)); return; }
        if (id >= 0x700 || id == 0) { p[0] = 2; fabbr_notify(out, fabbr_build(FABBR_TX | 0x80, seq, p, 1, out)); return; }
        g_btx.id = id;
        memcpy(g_btx.mask, pl + 2, 8);
        memcpy(g_btx.value, pl + 10, 8);
        g_btx.left = pl[18] ? (pl[18] > 40 ? 40 : pl[18]) : 1;
        uint16_t iv = (uint16_t)(pl[19] | (pl[20] << 8));
        g_btx.interval = iv < 10 ? 10 : (iv > 1000 ? 1000 : iv);
        // wait up to one interval for a live copy of the message so counters stay right
        g_btx.start = millis();
        g_btx.next = g_btx.start + (g_btx_live.id == id && millis() - g_btx_live.ms < 2000 ? 0 : g_btx.interval);
        g_btx.active = true;
        p[0] = 0;
        fabbr_notify(out, fabbr_build(FABBR_TX | 0x80, seq, p, 1, out));
        return;
    }
    if (type == FABBR_CAPTURE) {
        // {1,msLo,msHi} start change-capture; {2,startLo,startHi} fetch page; {3} stop
        const uint8_t cmd = len ? pl[0] : 2;
        const uint32_t now = millis();
        if (cmd == 1) {
            uint16_t ms = len >= 3 ? (uint16_t)(pl[1] | (pl[2] << 8)) : 8000;
            if (ms < 500) ms = 500;
            if (ms > 60000) ms = 60000;
            cap_reset();
            g_cap_start = now; g_cap_until = now + ms; g_cap_on = true;
            p[0] = 0;
            fabbr_notify(out, fabbr_build(FABBR_CAPTURE | 0x80, seq, p, 1, out));
            return;
        }
        if (cmd == 3) {
            g_cap_on = false;
            p[0] = 0;
            fabbr_notify(out, fabbr_build(FABBR_CAPTURE | 0x80, seq, p, 1, out));
            return;
        }
        // fetch: {running, ovf, totalLo, totalHi, n, n x [idLo,idHi,dlc,data8,tLo,tHi]}
        if (g_cap_until && (int32_t)(now - g_cap_until) >= 0) g_cap_on = false;
        uint16_t start = len >= 3 ? (uint16_t)(pl[1] | (pl[2] << 8)) : 0;
        uint16_t total = g_cap_count;
        p[0] = g_cap_on ? 1 : 0;
        p[1] = g_cap_ovf ? 1 : 0;
        p[2] = (uint8_t)total; p[3] = (uint8_t)(total >> 8);
        const int maxN = (FABBR_MAXPL - 5) / 13;
        int n = 0;
        size_t o = 5;
        for (uint16_t i = start; i < total && n < maxN; i++, n++) {
            const CapFrame& f = g_cap[i];
            p[o++] = (uint8_t)f.id; p[o++] = (uint8_t)(f.id >> 8);
            p[o++] = f.dlc;
            memcpy(p + o, f.data, 8); o += 8;
            p[o++] = (uint8_t)f.tRel; p[o++] = (uint8_t)(f.tRel >> 8);
        }
        p[4] = (uint8_t)n;
        fabbr_notify(out, fabbr_build(FABBR_CAPTURE | 0x80, seq, p, o, out));
        return;
    }
    if (type == FABBR_UDS) {
        if (len < 7) { p[0] = (uint8_t)(int8_t)(-3); fabbr_notify(out, fabbr_build(FABBR_UDS | 0x80, seq, p, 1, out)); return; }
        uint16_t tx = (uint16_t)(pl[0] | (pl[1] << 8));
        uint16_t rx = (uint16_t)(pl[2] | (pl[3] << 8));
        uint16_t to = (uint16_t)(pl[4] | (pl[5] << 8));
        static uint8_t resp[256]; uint16_t rlen = 0;
        bool ok = execute_uds_iso_tp(pl + 6, (uint16_t)(len - 6), resp, rlen, to ? to : 400, tx, rx);
        if (!ok) { p[0] = (uint8_t)(int8_t)(-1); fabbr_notify(out, fabbr_build(FABBR_UDS | 0x80, seq, p, 1, out)); return; }
        p[0] = 0;
        if (rlen > FABBR_MAXPL - 1) rlen = FABBR_MAXPL - 1;
        memcpy(p + 1, resp, rlen);
        fabbr_notify(out, fabbr_build(FABBR_UDS | 0x80, seq, p, (size_t)rlen + 1, out));
        return;
    }
}

class FabBrServerCb : public NimBLEServerCallbacks {
    void onConnect(NimBLEServer*, NimBLEConnInfo& ci) override {
        g_fabbr_connected = true;
        g_ble_is_fab = false;
        snprintf(g_ble_peer, sizeof(g_ble_peer), "%s", ci.getAddress().toString().c_str());
    }
    void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int) override {
        g_fabbr_connected = false; g_ble_is_fab = false; g_ble_peer[0] = 0;
        NimBLEDevice::startAdvertising();
    }
};
class FabBrRxCb : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic* c, NimBLEConnInfo&) override {
        NimBLEAttValue v = c->getValue();
        if (g_fabbr_in && v.size()) xStreamBufferSend(g_fabbr_in, v.data(), v.size(), 0);
    }
};

static void ble_bridge_begin() {
    if (g_ble_started) return;       // idempotent
    // Free the Bluetooth-Classic controller memory (we only use BLE): ~30 KB back to the
    // heap, and it keeps the ESP32 WiFi<->BLE software coexistence from starving WiFi.
    esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT);
    g_fabbr_in = xStreamBufferCreate(2048, 1);
    NimBLEDevice::init("FAB-Dongle");
    NimBLEDevice::setMTU(247);
    NimBLEServer* srv = NimBLEDevice::createServer();
    srv->setCallbacks(new FabBrServerCb());
    NimBLEService* svc = srv->createService(FABBR_SVC);
    NimBLECharacteristic* rx = svc->createCharacteristic(FABBR_RXC, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
    rx->setCallbacks(new FabBrRxCb());
    g_fabbr_tx = svc->createCharacteristic(FABBR_TXC, NIMBLE_PROPERTY::NOTIFY);
    svc->start();
    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    adv->addServiceUUID(FABBR_SVC);
    adv->enableScanResponse(true);
    adv->setName("FAB-Dongle");
    adv->start();
    g_ble_started = true;
    Serial.println("[BLE] FAB UDS bridge advertising as 'FAB-Dongle' (service fab10001...)");
}

// Tear BLE down and hand its heap back (~25KB). deinit(true) is the same call the
// sleep path uses, so it's proven; the stream buffer is deleted so fabbr_poll no-ops.
static void ble_bridge_stop() {
    if (!g_ble_started) return;
    NimBLEDevice::deinit(true);
    if (g_fabbr_in) { vStreamBufferDelete(g_fabbr_in); g_fabbr_in = nullptr; }
    g_fabbr_tx = nullptr; g_fabbr_connected = false; g_ble_is_fab = false; g_ble_peer[0] = 0;
    g_ble_started = false;
    Serial.printf("[BLE] stopped - heap now %lu free\n", (unsigned long)ESP.getFreeHeap());
}

// Drain queued BLE bytes, parse frames, serve them. Called from loop().
static void fabbr_poll() {
    if (!g_fabbr_in) return;
    uint8_t buf[128];
    size_t got;
    while ((got = xStreamBufferReceive(g_fabbr_in, buf, sizeof(buf), 0)) > 0) {
        for (size_t i = 0; i < got; i++) {
            if (g_fabbr_parser.feed(buf[i])) fabbr_serve();
        }
    }
}

// ============================================================================
// Optional OLED status screen (v0.40). SDA=GPIO21, SCL=GPIO22. Redrawn twice a second;
// the transfer is spread one page per loop pass so CAN/BLE/web are never held up.
// ============================================================================
static oled::Display g_oled;
static bool g_oled_sh1106 = false;

// ---- GitHub self-update engine -------------------------------------------------
static bool https_get_text(const char* url, String& out, char* err, size_t errCap) {
    WiFiClientSecure cli;
    cli.setInsecure();                      // integrity is checked by size + MD5 + image checks
    cli.setTimeout(15);
    HTTPClient http;
    http.setTimeout(15000);
    if (!http.begin(cli, url)) { snprintf(err, errCap, "bad URL"); return false; }
    int code = http.GET();
    if (code != 200) { snprintf(err, errCap, "manifest HTTP %d", code); http.end(); return false; }
    out = http.getString();
    http.end();
    return true;
}

// Fetch manifest.txt (key=value lines) -> g_fw_remote / g_fw_size / g_fw_md5.
static bool fw_check_manifest(char* err, size_t errCap) {
    if (WiFi.status() != WL_CONNECTED) { snprintf(err, errCap, "dongle is not on a WiFi network with internet"); return false; }
    String m;
    if (!https_get_text(FW_BASE_URL "manifest.txt", m, err, errCap)) return false;
    auto val = [&](const char* key) -> String {
        int i = m.indexOf(String(key) + "=");
        if (i < 0) return "";
        int e = m.indexOf('\n', i);
        String v = m.substring(i + strlen(key) + 1, e < 0 ? m.length() : e);
        v.trim();
        return v;
    };
    String v = val("dongle_version"), sz = val("dongle_size"), md = val("dongle_md5"), url = val("dongle_url");
    snprintf(g_fw_url, sizeof(g_fw_url), "%s", url.c_str());
    if (!v.length() || !sz.length() || md.length() != 32) { snprintf(err, errCap, "manifest incomplete"); return false; }
    snprintf(g_fw_remote, sizeof(g_fw_remote), "%s", v.c_str());
    g_fw_size = (uint32_t)sz.toInt();
    snprintf(g_fw_md5, sizeof(g_fw_md5), "%s", md.c_str());
    return true;
}

static int fw_version_num(const char* v) {     // "0.45" -> 45, "1.02" -> 102
    int a = 0, b = 0;
    sscanf(v, "%d.%d", &a, &b);
    return a * 100 + b;
}
static const char* fw_local_version() {          // "0.45" out of FIRMWARE_VERSION
    static char v[12];
    sscanf(FIRMWARE_VERSION, "v%11[0-9.]", v);
    return v;
}

static void fota_fail(const char* why) {
    snprintf(g_fota_err, sizeof(g_fota_err), "%s", why);
    g_fota_state = FOTA_FAILED;
    g_ota_active = false;
    Serial.printf("[FOTA] Failed: %s\n", why);
}

static void fota_task(void*) {
    char err[72] = "";
    g_fota_state = FOTA_CHECKING;
    if (!fw_check_manifest(err, sizeof(err))) { fota_fail(err); vTaskDelete(nullptr); return; }
    if (ESP.getMaxAllocHeap() < 30000) { fota_fail("not enough free memory for HTTPS"); vTaskDelete(nullptr); return; }

    g_ota_active = true;                    // stops all CAN TX + background bus work
    g_fota_total = g_fw_size;
    g_fota_bytes = 0;
    g_fota_retries = 0;
    g_fota_pct = 0;
    if (!Update.begin(g_fw_size, U_FLASH)) { fota_fail(Update.errorString()); vTaskDelete(nullptr); return; }
    Update.setMD5(g_fw_md5);
    FwImageFilter flt;
    g_fota_state = FOTA_DOWNLOADING;
    Serial.printf("[FOTA] Downloading v%s (%u bytes)\n", g_fw_remote, (unsigned)g_fw_size);

    static uint8_t buf[2048];
    uint32_t got = 0;                       // file bytes consumed so far (resume point)
    while (got < g_fw_size) {
        if (g_fota_retries > 8) { Update.abort(); fota_fail("download kept dropping (8 retries)"); vTaskDelete(nullptr); return; }
        WiFiClientSecure cli;
        cli.setInsecure();
        cli.setTimeout(15);
        HTTPClient http;
        http.setTimeout(15000);
        http.begin(cli, g_fw_url[0] ? g_fw_url : FW_BASE_URL "dongle_app.bin");
        char range[40];
        if (got) { snprintf(range, sizeof(range), "bytes=%u-", (unsigned)got); http.addHeader("Range", range); }
        int code = http.GET();
        if (code != 200 && code != 206) {
            http.end(); g_fota_retries++;
            Serial.printf("[FOTA] HTTP %d at %u, retry %u\n", code, (unsigned)got, g_fota_retries);
            vTaskDelay(pdMS_TO_TICKS(2000)); continue;
        }
        WiFiClient* st = http.getStreamPtr();
        uint32_t skip = (got && code == 200) ? got : 0;  // server ignored Range: discard what we have
        uint32_t lastData = millis();
        bool dropped = false;
        while (got < g_fw_size) {
            size_t avail = st->available();
            if (!avail) {
                if (!http.connected() || millis() - lastData > 12000U) { dropped = true; break; }
                vTaskDelay(pdMS_TO_TICKS(5));
                continue;
            }
            int n = st->readBytes(buf, avail > sizeof(buf) ? sizeof(buf) : avail);
            if (n <= 0) continue;
            lastData = millis();
            if (skip) { uint32_t k = (uint32_t)n < skip ? n : skip; skip -= k; if ((uint32_t)n == k) continue; memmove(buf, buf + k, n - k); n -= k; }
            if (!flt.feed(buf, n, [](const uint8_t* d, size_t k) { return Update.write(const_cast<uint8_t*>(d), k) == k; })) {
                http.end(); Update.abort(); fota_fail("bad image data / flash write failed"); vTaskDelete(nullptr); return;
            }
            got += n;
            g_fota_bytes = got;
            g_fota_pct = (uint8_t)((uint64_t)got * 100 / g_fw_size);
        }
        http.end();
        if (dropped) {
            g_fota_retries++;
            Serial.printf("[FOTA] Connection dropped at %u/%u, resuming (retry %u)\n", (unsigned)got, (unsigned)g_fw_size, g_fota_retries);
            vTaskDelay(pdMS_TO_TICKS(1500));
        }
    }
    if (!flt.ok() || !Update.end(true)) { fota_fail(Update.errorString()); vTaskDelete(nullptr); return; }
    g_fota_state = FOTA_DONE;
    g_fota_pct = 100;
    Serial.println("[FOTA] Verified (size + MD5 + image). Rebooting into the new firmware...");
    vTaskDelay(pdMS_TO_TICKS(2500));       // let the OLED / tablet / web page show "done"
    ESP.restart();
}

// Start a self-update. Returns false (with *err) if one can't be started.
static bool fota_start(char* err, size_t errCap) {
    if (g_fota_state == FOTA_CHECKING || g_fota_state == FOTA_DOWNLOADING || g_fota_state == FOTA_DONE) {
        snprintf(err, errCap, "update already running"); return false;
    }
    if (WiFi.status() != WL_CONNECTED) { snprintf(err, errCap, "dongle is not on a WiFi network with internet"); return false; }
    g_fota_err[0] = 0;
    g_fota_state = FOTA_CHECKING;
    if (xTaskCreatePinnedToCore(fota_task, "fota", 12288, nullptr, 2, nullptr, 1) != pdPASS) {
        g_fota_state = FOTA_FAILED; snprintf(err, errCap, "could not start task"); return false;
    }
    return true;
}

// 7x8 icons (column-major, LSB = top).
static const uint8_t ICON_PLUG[7]  = {0x1C,0x3E,0x7F,0x3E,0x1C,0x08,0x08};   // power present
static const uint8_t ICON_NOPWR[7] = {0x41,0x22,0x14,0x08,0x14,0x22,0x41};   // no reading
static const uint8_t ICON_WARN[7]  = {0x40,0x70,0x4C,0x5B,0x4C,0x70,0x40};   // low voltage

static void fmt_clock(char* out, size_t cap, bool longForm) {
    if (g_time_set) {
        time_t now = time(nullptr);
        struct tm tmv;
        localtime_r(&now, &tmv);
        strftime(out, cap, longForm ? "%a %b %d %H:%M" : "%H:%M", &tmv);
    } else {
        uint32_t s = millis() / 1000;
        snprintf(out, cap, "UP %lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
    }
}

// Yellow band (rows 0-1): double-size scrolling ticker - time, volts, IP, WiFi, BT, version.
static char g_ticker[160] = "";
static int  g_ticker_x = 128;
static void oled_build_ticker() {
    char clk[24], v[16], ip[20];
    fmt_clock(clk, sizeof(clk), true);
    if (g_vsense_on && g_vsense_ratio > 0.0f && g_supply_v < 6.0f) snprintf(v, sizeof(v), "USB power");
    else if (g_supply_v > 0.5f) snprintf(v, sizeof(v), "OBD %.1fV", g_supply_v);
    else if (g_batt_v > 0.5f) snprintf(v, sizeof(v), "%.1fV", g_batt_v);
    else snprintf(v, sizeof(v), "--.-V");
    IPAddress a = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP() : WiFi.softAPIP();
    snprintf(ip, sizeof(ip), "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
    const bool sta = WiFi.status() == WL_CONNECTED;
    snprintf(g_ticker, sizeof(g_ticker), "%s  *  %s  *  %s  *  %s %s  *  BT %s  *  %.5s     ",
             clk, v, ip, sta ? "WiFi" : "AP", sta ? WiFi.SSID().c_str() : "Forza-C2-Cluster",
             g_fabbr_connected ? (g_ble_is_fab ? fab_kind_name(false) : "linked") : "--", FIRMWARE_VERSION);
}
static void oled_draw_ticker() {
    g_oled.clear_rows(0, 1);
    g_oled.text2x(g_ticker_x, 0, g_ticker);
    g_ticker_x -= 2;
    if (g_ticker_x < -oled::Display::width2x(g_ticker)) { g_ticker_x = 128; oled_build_ticker(); }
}

// Blue area (rows 2-7): one status line each.
static void oled_draw_body() {
    char l[24];
    g_oled.clear_rows(2, 7);
    if (g_fota_state == FOTA_CHECKING || g_fota_state == FOTA_DOWNLOADING || g_fota_state == FOTA_DONE) {
        g_oled.text(0, 2, " FIRMWARE UPDATE ", true);
        snprintf(l, sizeof(l), "v%s -> v%s", fw_local_version(), g_fw_remote[0] ? g_fw_remote : "?");
        g_oled.text(0, 3, l);
        if (g_fota_state == FOTA_CHECKING) g_oled.text(0, 4, "checking GitHub...");
        else {
            snprintf(l, sizeof(l), "%3u%%  %lu KB", g_fota_pct, (unsigned long)(g_fota_bytes / 1024));
            g_oled.text(0, 4, l);
            int w = g_fota_pct * 128 / 100;          // progress bar on row 5
            for (int x = 0; x < 128; x++) {
                uint8_t col = (x == 0 || x == 127) ? 0x7E : (x < w ? 0x7E : 0x42);
                g_oled.icon(x, 5, &col, 1);
            }
        }
        if (g_fota_retries) { snprintf(l, sizeof(l), "resumed %u time%s", g_fota_retries, g_fota_retries == 1 ? "" : "s"); g_oled.text(0, 6, l); }
        g_oled.text(0, 7, g_fota_state == FOTA_DONE ? "OK - rebooting..." : "do not unplug");
        return;
    }
    if (g_fota_state == FOTA_FAILED) {
        g_oled.text(0, 6, "UPDATE FAILED:", true);
        snprintf(l, sizeof(l), "%.21s", g_fota_err);
        g_oled.text(0, 7, l);
    }
    // Row 2: mode + power (icon + volts from the PCM).
    g_oled.text(0, 2, g_bench_broadcast ? "BENCH SIM!" : "VEH-SAFE", g_bench_broadcast);
    // Own supply (ADC jumper) if available, else the PCM's battery reading.
    float pv = 0.0f;
    if (g_supply_v > 0.5f) pv = g_supply_v;
    else if (g_batt_v > 0.5f && (millis() - g_batt_ms) < 30000U) pv = g_batt_v;
    if (g_vsense_on && g_vsense_ratio > 0.0f && g_supply_v < 6.0f) {
        g_oled.icon(74, 2, ICON_NOPWR, 7);
        g_oled.text(86, 2, "NO OBD");         // running from USB only
    } else {
        if (pv > 0.5f) snprintf(l, sizeof(l), "%.1fV", pv); else snprintf(l, sizeof(l), "--.-V");
        g_oled.icon(80, 2, pv <= 0.5f ? ICON_NOPWR : (pv < 11.8f ? ICON_WARN : ICON_PLUG), 7);
        g_oled.text(92, 2, l);
    }
    // Row 3: is CAN data arriving?
    static uint32_t s_prev = 0, s_rate = 0, s_t = 0;
    if (millis() - s_t >= 1000U) { s_rate = g_rx_frames - s_prev; s_prev = g_rx_frames; s_t = millis(); }
    if (s_rate) snprintf(l, sizeof(l), "CAN%u %-3s %lu f/s", g_can_bus ? g_can_bus : 1, get_twai_state_str(), (unsigned long)s_rate);
    else snprintf(l, sizeof(l), "CAN%u %-3s NO DATA", g_can_bus ? g_can_bus : 1, get_twai_state_str());
    g_oled.text(0, 3, l);
    // Row 4: second bus.
    if (g_bus2_enabled) {
        int n2 = 0;
        for (uint8_t i = 0; i < g_route_n; i++) n2 += (g_routes[i].bus == 2);
        snprintf(l, sizeof(l), "BUS2 %uK %d mod%s", (unsigned)g_bus2_kbps, n2, n2 == 1 ? "" : "s");
    } else {
        snprintf(l, sizeof(l), "BUS2 %s", g_bus2_auto ? "listening..." : "OFF");
    }
    g_oled.text(0, 4, l);
    // Row 5: Bluetooth - connected to what.
    if (g_fabbr_connected)
        snprintf(l, sizeof(l), "BT %s %.5s", g_ble_is_fab ? fab_kind_name(true) : "device", g_ble_peer[0] ? g_ble_peer + 12 : "");
    else
        snprintf(l, sizeof(l), "BT waiting");
    g_oled.text(0, 5, l);
    // Row 6: WiFi - is anything using it.
    if (WiFi.status() == WL_CONNECTED) {
        if (g_web_ms && millis() - g_web_ms < 60000U)
            snprintf(l, sizeof(l), "WEB %u.%u.%u.%u", g_web_client[0], g_web_client[1], g_web_client[2], g_web_client[3]);
        else
            snprintf(l, sizeof(l), "WiFi ok, no web user");
    } else if (WiFi.getMode() & WIFI_AP) {
        snprintf(l, sizeof(l), "AP %u client%s", WiFi.softAPgetStationNum(), WiFi.softAPgetStationNum() == 1 ? "" : "s");
    } else {
        snprintf(l, sizeof(l), "WiFi down");
    }
    g_oled.text(0, 6, l);
    // Row 7: last diagnostic request + clock.
    char clk[16];
    fmt_clock(clk, sizeof(clk), false);
    if (g_uds_count) {
        int b = route_lookup(g_last_uds_addr);
        snprintf(l, sizeof(l), "%03X %s%s", g_last_uds_addr, g_last_uds_ok ? "OK" : "NO ANS", b == 2 ? " B2" : "");
    } else {
        snprintf(l, sizeof(l), "no requests");
    }
    g_oled.text(0, 7, l);
    if (g_time_set) g_oled.text(128 - 6 * (int)strlen(clk), 7, clk);
}

// Battery voltage from the PCM (OBD mode 01 PID 42), polled every 10 s while the dongle is
// idle and the car is talking. Request-only to 7E0 like any scan tool; 120 ms timeout.
static void poll_battery_voltage() {
    static uint32_t s_last = 0;
    if (g_ota_active || g_bench_broadcast || !g_twai_ok || (millis() - s_last) < 10000U || (millis() - g_last_uds_ms) < 3000U) return;
    s_last = millis();
    static uint32_t s_seen = 0;
    if (g_rx_frames == s_seen) return;      // no traffic since last poll: car asleep / bench
    s_seen = g_rx_frames;
    const uint8_t req[2] = {0x01, 0x42};
    uint8_t resp[16];
    uint16_t rlen = 0;
    select_bus(1);
    if (uds_txn_raw(req, 2, resp, rlen, 120, 0x7E0, 0x7E8) && rlen >= 4 && resp[0] == 0x41 && resp[1] == 0x42) {
        g_batt_v = ((resp[2] << 8) | resp[3]) / 1000.0f;
        g_batt_ms = millis();
    }
}

static void vsense_poll() {
    if (!g_vsense_on) return;
    static uint32_t s_t = 0;
    if (millis() - s_t < 250U) return;
    s_t = millis();
    float v = analogReadMilliVolts(VSENSE_PIN) / 1000.0f;
    g_vsense_adc_v = (g_vsense_adc_v <= 0.0f) ? v : (g_vsense_adc_v * 0.8f + v * 0.2f);
    // Self-calibrate once against the PCM (car awake, reading fresh, plausible numbers).
    // A real divider for a 15.5 V max input puts ~2-3 V on the pin at 12-14 V; a floating
    // (unbridged) pin reads well below that, so it can't produce a bogus calibration.
    if (g_vsense_ratio <= 0.0f && g_batt_v > 11.0f && (millis() - g_batt_ms) < 5000U &&
        g_vsense_adc_v > 1.5f && g_vsense_adc_v < 3.25f) {
        float r = g_batt_v / g_vsense_adc_v;
        if (r > 3.5f && r < 9.0f) {
            g_vsense_ratio = r;
            g_prefs.begin("forzac2_bus", false);
            g_prefs.putFloat("vs_ratio", r);
            g_prefs.end();
            Serial.printf("[VSENSE] Calibrated: ratio %.3f (PCM %.2f V / ADC %.3f V)\n", r, g_batt_v, g_vsense_adc_v);
        }
    }
    g_supply_v = (g_vsense_ratio > 0.0f) ? g_vsense_adc_v * g_vsense_ratio : 0.0f;
}

// ---- OLED pages (v0.48): the board's BOOT button (GPIO0) cycles them ----
// 0 status, 1 live gauges, 2 voltage graph, 3 network/about.
#define PAGE_BTN_PIN 0
static uint8_t g_oled_page = 0;
static uint16_t g_vhist[128];                // supply/battery mV, one sample every 10 s
static uint8_t  g_vhist_n = 0;
struct Gauges { int rpm = -1, kph = -1, coolant = -999, iat = -999; float boostPsi = -99; uint32_t ms = 0; };
static Gauges g_gauge;

static void gauges_poll() {                 // only while the gauge page is shown and the car is awake
    static uint32_t s_last = 0, s_seen = 0;
    if (g_ota_active || g_bench_broadcast || !g_twai_ok || millis() - s_last < 400U || millis() - g_last_uds_ms < 1500U) return;
    s_last = millis();
    if (g_rx_frames == s_seen) return;      // car asleep
    s_seen = g_rx_frames;
    select_bus(1);
    auto pid = [](uint8_t p, uint8_t* out) -> int {
        const uint8_t req[2] = {0x01, p};
        uint8_t r[16]; uint16_t n = 0;
        if (!uds_txn_raw(req, 2, r, n, 120, 0x7E0, 0x7E8) || n < 3 || r[0] != 0x41 || r[1] != p) return 0;
        memcpy(out, r + 2, n - 2);
        return n - 2;
    };
    uint8_t b[8];
    if (pid(0x0C, b) >= 2) g_gauge.rpm = ((b[0] << 8) | b[1]) / 4;
    if (pid(0x0D, b) >= 1) g_gauge.kph = b[0];
    if (pid(0x05, b) >= 1) g_gauge.coolant = b[0] - 40;
    if (pid(0x0F, b) >= 1) g_gauge.iat = b[0] - 40;
    uint8_t baro[2];
    if (pid(0x0B, b) >= 1 && pid(0x33, baro) >= 1) g_gauge.boostPsi = (b[0] - baro[0]) * 0.145038f;
    g_gauge.ms = millis();
}

static void oled_page_gauges() {
    char l[24];
    g_oled.clear_rows(2, 7);
    g_oled.text(0, 2, " LIVE (PCM) ", true);
    if (!g_gauge.ms || millis() - g_gauge.ms > 5000U) { g_oled.text(0, 4, "waiting for the car"); g_oled.text(0, 5, "(ignition on)"); return; }
    snprintf(l, sizeof(l), "RPM   %5d", g_gauge.rpm);           g_oled.text(0, 3, l);
    snprintf(l, sizeof(l), "SPEED %3d km/h", g_gauge.kph);      g_oled.text(0, 4, l);
    snprintf(l, sizeof(l), "BOOST %+5.1f psi", g_gauge.boostPsi); g_oled.text(0, 5, l);
    snprintf(l, sizeof(l), "COOL %4dC IAT %3dC", g_gauge.coolant, g_gauge.iat); g_oled.text(0, 6, l);
    float v = g_supply_v > 6 ? g_supply_v : g_batt_v;
    snprintf(l, sizeof(l), "BATT %5.2f V", v);                  g_oled.text(0, 7, l);
}

static void oled_page_volts() {
    char l[24];
    g_oled.clear_rows(2, 7);
    float v = g_supply_v > 6 ? g_supply_v : g_batt_v;
    snprintf(l, sizeof(l), "VOLTS %5.2f", v);
    g_oled.text(0, 2, l, true);
    if (g_vhist_n < 2) { g_oled.text(0, 4, "collecting..."); return; }
    uint16_t lo = 65535, hi = 0;
    for (int i = 0; i < g_vhist_n; i++) { if (g_vhist[i] < lo) lo = g_vhist[i]; if (g_vhist[i] > hi) hi = g_vhist[i]; }
    if (hi - lo < 200) { int mid = (hi + lo) / 2; lo = mid - 100; hi = mid + 100; }
    // rows 3..7 = 40 px tall graph
    for (int x = 0; x < g_vhist_n && x < 128; x++) {
        int y = 39 - (int)((g_vhist[x] - lo) * 39L / (hi - lo));   // 0 = top of the graph area
        for (int r = 0; r < 5; r++) {                              // rows 3..7, filled below the line
            uint8_t col = 0;
            for (int b = 0; b < 8; b++) if (r * 8 + b >= y) col |= (uint8_t)(1 << b);
            g_oled.icon(x, 3 + r, &col, 1);
        }
    }
    snprintf(l, sizeof(l), "%.1f", lo / 1000.0f);
    g_oled.text(104, 7, l);
}

static void oled_page_about() {
    char l[24];
    g_oled.clear_rows(2, 7);
    g_oled.text(0, 2, " NETWORK / ABOUT ", true);
    IPAddress a = (WiFi.status() == WL_CONNECTED) ? WiFi.localIP() : WiFi.softAPIP();
    snprintf(l, sizeof(l), "IP %u.%u.%u.%u", a[0], a[1], a[2], a[3]);   g_oled.text(0, 3, l);
    snprintf(l, sizeof(l), "%.21s", WiFi.status() == WL_CONNECTED ? WiFi.SSID().c_str() : "AP Forza-C2-Cluster");
    g_oled.text(0, 4, l);
    snprintf(l, sizeof(l), "RSSI %d dBm", WiFi.status() == WL_CONNECTED ? WiFi.RSSI() : 0); g_oled.text(0, 5, l);
    snprintf(l, sizeof(l), "fw %.12s", FIRMWARE_VERSION);               g_oled.text(0, 6, l);
    float d = drain_rate_vph();
    if (d != 0.0f) snprintf(l, sizeof(l), "drain %.2f V/h", d); else snprintf(l, sizeof(l), "sleep %s", g_sleep_enabled ? "auto" : "off");
    g_oled.text(0, 7, l);
}

static void oled_button() {
    static bool s_init = false, s_prev = true;
    static uint32_t s_t = 0;
    if (!s_init) { pinMode(PAGE_BTN_PIN, INPUT_PULLUP); s_init = true; }
    bool up = digitalRead(PAGE_BTN_PIN);
    if (!up && s_prev && millis() - s_t > 250U) { s_t = millis(); g_oled_page = (g_oled_page + 1) % 4; g_activity_ms = millis(); }
    s_prev = up;
}

static void oled_service() {
    vsense_poll();
    {   // voltage history for the graph page
        static uint32_t s_vt = 0;
        float v = g_supply_v > 6 ? g_supply_v : (g_batt_v > 6 && millis() - g_batt_ms < 30000U ? g_batt_v : 0);
        if (v > 0 && millis() - s_vt >= 10000U) {
            s_vt = millis();
            if (g_vhist_n < 128) g_vhist[g_vhist_n++] = (uint16_t)(v * 1000);
            else { memmove(g_vhist, g_vhist + 1, 127 * sizeof(uint16_t)); g_vhist[127] = (uint16_t)(v * 1000); }
        }
    }
    oled_button();
    if (g_oled_page == 1) gauges_poll();
    poll_battery_voltage();                 // also feeds /api/status even without a display
    if (!g_time_set && WiFi.status() == WL_CONNECTED && time(nullptr) > 1700000000) g_time_set = true;
    if (!g_oled.ok()) {                     // not found / unplugged: look again every 5 s
        static uint32_t s_probe = 0;
        if (millis() - s_probe >= 5000U) { s_probe = millis(); if (g_oled.reprobe()) Serial.println("[OLED] Display (re)detected"); }
        return;
    }
    static uint32_t s_body = 0, s_tick = 0;
    if (!g_ticker[0]) oled_build_ticker();
    if (millis() - s_tick >= 40U)  { s_tick = millis(); oled_draw_ticker(); g_oled.commit(); }
    if (millis() - s_body >= 500U) {
        s_body = millis();
        const bool fota = g_fota_state == FOTA_CHECKING || g_fota_state == FOTA_DOWNLOADING || g_fota_state == FOTA_DONE;
        if (fota || g_oled_page == 0) oled_draw_body();
        else if (g_oled_page == 1) oled_page_gauges();
        else if (g_oled_page == 2) oled_page_volts();
        else oled_page_about();
        g_oled.commit();
    }
    g_oled.flush_step();
}

// ============================================================================
// Power manager (v0.48): battery tests, overnight drain log, auto-sleep.
// ============================================================================
// Low-power nap until the car wakes. (True deep/light sleep doesn't fit: the Arduino core's
// Bluetooth + PSRAM code already fill IRAM.) WiFi + BLE off, CAN stopped, CPU at 80 MHz;
// the CAN receive pin (GPIO4) is watched - dominant bits pull it low - and the battery is
// logged every 30 min. Any activity restarts the dongle cleanly into normal operation.
static void power_sleep_now() {
    Serial.println("[POWER] Bus quiet, engine off, nobody connected - napping until the car wakes");
    if (g_oled.ok()) {
        g_oled.clear();
        g_oled.text(0, 2, "  NAPPING");
        g_oled.text(0, 4, " wakes with the car");
        g_oled.commit();
        while (g_oled.flush_step()) {}
        delay(1500);
        Wire.beginTransmission(0x3C); Wire.write(0x00); Wire.write(0xAE); Wire.endTransmission();   // panel off
    }
    if (g_supply_v > 6.0f) drain_push((uint16_t)(g_supply_v * 1000));
    if (g_twai_ok) { twai_stop(); twai_driver_uninstall(); g_twai_ok = false; }
    g_server.stop();
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
    NimBLEDevice::deinit(true);
    digitalWrite(STATUS_LED_PIN, LOW);
    digitalWrite(ONBOARD_LED_PIN, LOW);
    setCpuFrequencyMhz(80);
    pinMode(CAN_RX_PIN, INPUT);
    pinMode(PAGE_BTN_PIN, INPUT_PULLUP);
    uint32_t lastLog = millis();
    for (;;) {
        // ~5 ms listen window every 50 ms: a running bus toggles RX constantly.
        bool activity = digitalRead(PAGE_BTN_PIN) == LOW;
        for (int i = 0; i < 50 && !activity; i++) { if (digitalRead(CAN_RX_PIN) == LOW) activity = true; delayMicroseconds(100); }
        if (activity) { Serial.println("[POWER] Wake: bus activity / button"); delay(50); ESP.restart(); }
        if (millis() - lastLog >= DRAIN_PERIOD_S * 1000UL) {
            lastLog = millis();
            float v = 0; for (int i = 0; i < 16; i++) v += analogReadMilliVolts(VSENSE_PIN);
            if (g_vsense_ratio > 0) drain_push((uint16_t)(v / 16 / 1000.0f * g_vsense_ratio * 1000));
        }
        delay(45);
    }
}

static void power_service() {
    const uint32_t now = millis();
    static uint32_t s_lastRx = 0, s_lastFrames = 0;
    if (g_rx_frames != s_lastFrames) { s_lastFrames = g_rx_frames; s_lastRx = now; g_quiet_since = 0; }
    else if (!g_quiet_since && now - s_lastRx > 2000U) g_quiet_since = now;
    if (g_fabbr_connected || (g_web_ms && now - g_web_ms < 10000U)) g_activity_ms = now;
    if (!g_sleep_enabled || g_ota_active || g_bench_broadcast || g_bt_state == BT_CRANK_WAIT || g_bt_state == BT_CHARGE_RUN) return;
    // Only sleep when we can SEE the car is off: on OBD power, below charging voltage.
    if (!(g_vsense_on && g_vsense_ratio > 0.0f && g_supply_v >= 6.0f && g_supply_v < 13.0f)) return;
    const uint32_t quietFor = g_quiet_since ? now - g_quiet_since : 0;
    if (quietFor > 180000U && now - g_activity_ms > 180000U && now > 240000U) power_sleep_now();
}

// ---- Phone-only fault codes (v0.48): scan / clear every module from the dongle's web page ----
struct ScanMod { uint16_t addr; const char* tag; };
static const ScanMod kScanMods[] = {
    {0x7E0, "PCM"}, {0x760, "ABS"}, {0x737, "RCM"}, {0x730, "PSCM"}, {0x726, "BCM"}, {0x720, "IPC"}, {0x7D0, "APIM"},
    {0x727, "ACM"}, {0x783, "DSP"}, {0x7A7, "FCIM"}, {0x716, "GWM"}, {0x724, "SCCM"}, {0x706, "IPMA"}, {0x736, "PAM"},
    {0x764, "CCM"}, {0x721, "VDM"}, {0x754, "TCU"}, {0x740, "DDM"}, {0x741, "PDM"}, {0x744, "DSM"}, {0x751, "RTM"},
    {0x714, "HSWM"}, {0x711, "TRCM"}, {0x723, "SCMG"}, {0x732, "GSM"}, {0x765, "OCS"}, {0x776, "SCME"}, {0x7B2, "HUD"},
    {0x7C4, "SODL"}, {0x7C6, "SODR"}, {0x7D5, "DACMC"}};

static void dtc_text(const uint8_t* b, char* out) {   // 3 DTC bytes -> "P0420-00"
    static const char kSys[4] = {'P', 'C', 'B', 'U'};
    snprintf(out, 12, "%c%01X%03X-%02X", kSys[b[0] >> 6], (b[0] >> 4) & 3, ((b[0] & 0x0F) << 8) | b[1], b[2]);
}

static void handle_api_dtcscan() {
    g_activity_ms = millis();
    String j = "{\"modules\":[";
    int present = 0, faults = 0;
    bool first = true;
    for (const ScanMod& m : kScanMods) {
        uint8_t resp[256];
        uint16_t n = 0;
        const uint8_t tp[2] = {0x3E, 0x00};
        if (!execute_uds_iso_tp(tp, 2, resp, n, 150, m.addr, m.addr + 8)) continue;
        present++;
        const uint8_t rq[3] = {0x19, 0x02, 0xFF};
        n = 0;
        String codes;
        int c = 0;
        if (execute_uds_iso_tp(rq, 3, resp, n, 800, m.addr, m.addr + 8) && n >= 3 && resp[0] == 0x59) {
            for (int i = 3; i + 3 < n; i += 4) {
                const uint8_t st = resp[i + 3];
                if (!(resp[i] | resp[i + 1] | resp[i + 2]) || !(st & 0x2F)) continue;   // only real faults
                char t[12];
                dtc_text(resp + i, t);
                codes += String(c ? "," : "") + "{\"code\":\"" + t + "\",\"stored\":" + ((st & 0x08) ? "true" : "false") + "}";
                c++;
            }
        }
        faults += c;
        j += String(first ? "" : ",") + "{\"addr\":\"" + String(m.addr, HEX) + "\",\"tag\":\"" + m.tag + "\",\"codes\":[" + codes + "]}";
        first = false;
    }
    j += "],\"present\":" + String(present) + ",\"faults\":" + String(faults) + "}";
    g_server.sendHeader("Access-Control-Allow-Origin", "*");
    g_server.send(200, "application/json", j);
}

static void handle_api_dtcclear() {
    g_activity_ms = millis();
    String which = g_server.arg("addr");
    int cleared = 0;
    for (const ScanMod& m : kScanMods) {
        if (which.length() && which != "all" && strtol(which.c_str(), nullptr, 16) != m.addr) continue;
        uint8_t resp[16]; uint16_t n = 0;
        const uint8_t tp[2] = {0x3E, 0x00};
        if (!execute_uds_iso_tp(tp, 2, resp, n, 150, m.addr, m.addr + 8)) continue;
        const uint8_t clr[4] = {0x14, 0xFF, 0xFF, 0xFF};
        n = 0;
        if (execute_uds_iso_tp(clr, 4, resp, n, 2000, m.addr, m.addr + 8) && n >= 1 && resp[0] == 0x54) cleared++;
    }
    g_server.sendHeader("Access-Control-Allow-Origin", "*");
    g_server.send(200, "application/json", String("{\"cleared\":") + cleared + "}");
}

// Bus capture: SavvyCAN / GVRET CSV, streamed while it records. ?secs=10 (max 60) &bus=1|2
static void handle_api_capture() {
    g_activity_ms = millis();
    uint32_t secs = g_server.hasArg("secs") ? g_server.arg("secs").toInt() : 10;
    if (secs < 1) secs = 1;
    if (secs > 60) secs = 60;
    uint8_t bus = (g_server.arg("bus") == "2" && g_bus2_enabled) ? 2 : 1;
    if (g_ota_active) { g_server.send(503, "text/plain", "busy updating"); return; }
    select_bus(bus);
    g_server.sendHeader("Content-Disposition", String("attachment; filename=can_bus") + bus + ".csv");
    g_server.setContentLength(CONTENT_LENGTH_UNKNOWN);
    g_server.send(200, "text/csv", "");
    g_server.sendContent("Time Stamp,ID,Extended,Dir,Bus,LEN,D1,D2,D3,D4,D5,D6,D7,D8\n");
    String chunk;
    chunk.reserve(2048);
    const uint32_t t0 = millis();
    const int64_t us0 = esp_timer_get_time();
    uint32_t frames = 0;
    while (millis() - t0 < secs * 1000UL) {
        twai_message_t m;
        if (twai_receive(&m, pdMS_TO_TICKS(10)) != ESP_OK) continue;
        frames++;
        g_rx_frames++;
        char l[96];
        int o = snprintf(l, sizeof(l), "%lld,%08lX,%s,Rx,%u,%u", (long long)(esp_timer_get_time() - us0),
                         (unsigned long)m.identifier, m.extd ? "true" : "false", bus - 1, m.data_length_code);
        for (int i = 0; i < 8; i++) o += snprintf(l + o, sizeof(l) - o, i < m.data_length_code ? ",%02X" : ",", m.data[i]);
        chunk += l; chunk += "\n";
        if (chunk.length() > 1800) { g_server.sendContent(chunk); chunk = ""; }
    }
    if (chunk.length()) g_server.sendContent(chunk);
    g_server.sendContent("");
    Serial.printf("[CAPTURE] bus %u, %u s, %lu frames\n", bus, (unsigned)secs, (unsigned long)frames);
    if (bus != 1) select_bus(1);
}

void setup() {
    Serial.begin(115200);
    delay(100);
    Serial.println("\n[BOOT] Forza C2 Cluster Dongle (Mr. DIY ESP32)");

    // Initialize Status LEDs (GPIO 26 Shield + GPIO 2 Onboard DevKit)
    pinMode(STATUS_LED_PIN, OUTPUT);
    pinMode(ONBOARD_LED_PIN, OUTPUT);
    set_status_led(false);

    // Wake transceiver by pulling silent/loopback pin LOW (SN65HVD233 pin 8 Rs / LBK)
    pinMode(CAN_LBK_PIN, OUTPUT);
    digitalWrite(CAN_LBK_PIN, LOW);

    // Initialize C2 Simulation State
    memset(&g_sim, 0, sizeof(g_sim));
    g_sim.power_state        = POWER_RUN; // Boot in RUN state ready to roll
    g_sim.power_change_ms    = millis();
    g_sim.rpm                = 800;       // Idle 800 RPM
    g_sim.speed_kph_x100     = 0;
    g_sim.gear               = 15;        // 'P'
    g_sim.fuel_pct           = 85;        // 85% full
    g_sim.coolant_temp_c     = 90;        // 90 deg C
    g_sim.boost_kpa_x10      = 1013;      // 101.3 kPa (1.0 atm)
    g_sim.theme              = C2_THEME_SPORT; // Default boot theme: Red 3D Sport mode
    g_sim.race_active        = true;
    g_sim.ambient_temp_c     = 21;        // 21 C (70 F)
    g_sim.dimmer_lvl         = 100;       // 100% brightness
    g_sim.day_night_mode     = 1;         // Day mode
    g_sim.oil_life_pct       = 95;        // 95% oil life
    g_sim.tpms_kpa           = 240;       // 240 kPa (~35 psi)
    g_sim.wrench_icon        = false;     // Wrench OFF by default
    g_sim.blis_icon          = false;     // BLIS Side Detection icon OFF by default
    g_sim.mil_icon           = false;     // Check Engine OFF by default
    g_sim.oil_warn_icon      = false;     // Low Oil Pressure OFF by default
    g_sim.abs_icon           = false;     // ABS OFF by default
    g_sim.esc_icon           = false;     // ESC OFF by default
    g_sim.esc_off_icon       = false;     // ESC OFF icon OFF by default
    g_sim.airbag_icon        = false;     // Airbag OFF by default
    g_sim.seatbelt_warn      = false;     // Seatbelt chime/icon OFF by default

    // Load saved Home Wi-Fi credentials & operation mode from NVS
    g_prefs.begin("forzac2_wifi", true);
    g_wifi_mode = g_prefs.getUChar("mode", 0); // Default to Mode 0 (Bench AP)
    g_sta_ssid  = g_prefs.getString("ssid", WIFI_STA_SSID ? WIFI_STA_SSID : "");
    g_sta_pass  = g_prefs.getString("pass", WIFI_STA_PASS ? WIFI_STA_PASS : "");
    g_prefs.end();

    // Load Sim Telemetry Profile from NVS
    g_prefs.begin("forzac2_sim", true);
    g_sim_profile = g_prefs.getUChar("profile", SIM_PROFILE_AUTO);
    if (g_sim_profile >= SIM_PROFILE_COUNT) {
        g_sim_profile = SIM_PROFILE_AUTO;
    }
    g_prefs.end();

    if (g_wifi_mode == 1 && g_sta_ssid.length() > 0) {
        Serial.printf("[WiFi] Mode 1: Sim Wi-Fi Router Connection selected.\n");
        Serial.printf("[WiFi] Connecting to home router SSID: \"%s\"...\n", g_sta_ssid.c_str());
        WiFi.persistent(false);
        WiFi.disconnect(true);
        delay(100);
        WiFi.mode(WIFI_STA);
        WiFi.setAutoReconnect(true);
        WiFi.setHostname("forzac2-cluster");
        WiFi.begin(g_sta_ssid.c_str(), g_sta_pass.c_str());
        configTzTime("EST5EDT,M3.2.0,M11.1.0", "pool.ntp.org", "time.nist.gov");  // clock for the OLED
        // Modem power-save: required for WiFi + BLE to coexist on one radio without one
        // starving the other.
        esp_wifi_set_ps(WIFI_PS_MIN_MODEM);

        // Wait up to 20 seconds for router connection with visual status LED blinking
        uint32_t start_connect = millis();
        bool led_toggle = false;
        while (WiFi.status() != WL_CONNECTED && (millis() - start_connect) < 20000U) {
            led_toggle = !led_toggle;
            set_status_led(led_toggle);
            delay(250);
            Serial.print(".");
        }
        set_status_led(false);
        Serial.println();

        if (WiFi.status() == WL_CONNECTED) {
            g_wifi_sta_connected = true;
            g_wifi_fallback_ap = false;
            Serial.printf("[WiFi] STA CONNECTED! IP: %s | Gateway: %s | Subnet: %s | RSSI: %d dBm\n",
                          WiFi.localIP().toString().c_str(),
                          WiFi.gatewayIP().toString().c_str(),
                          WiFi.subnetMask().toString().c_str(),
                          WiFi.RSSI());
        } else {
            Serial.printf("[WiFi] Connection to \"%s\" FAILED (Status=%d)!\n", g_sta_ssid.c_str(), WiFi.status());
            Serial.println("[WiFi] Activating Fallback Standalone AP (192.168.4.1) so user is NEVER locked out!");
            g_wifi_sta_connected = false;
            g_wifi_fallback_ap = true;

            WiFi.disconnect();
            WiFi.mode(WIFI_AP);
            WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1), IPAddress(255, 255, 255, 0));
            WiFi.softAP(AP_SSID, AP_PASS, 1, 0, 4);
            Serial.printf("[WiFi] Fallback SoftAP ONLINE: SSID=\"%s\" | Pass=\"%s\" | Gateway=http://%s/\n",
                          AP_SSID, AP_PASS, WiFi.softAPIP().toString().c_str());
        }
    } else {
        // Mode 0: Standalone Bench AP Mode
        g_wifi_mode = 0;
        g_wifi_sta_connected = false;
        g_wifi_fallback_ap = false;
        Serial.printf("[WiFi] Mode 0: Standalone AP Bench Mode active.\n");
        WiFi.mode(WIFI_AP);
        WiFi.softAPConfig(IPAddress(192, 168, 4, 1), IPAddress(192, 168, 4, 1), IPAddress(255, 255, 255, 0));
        bool ap_ok = WiFi.softAP(AP_SSID, AP_PASS, 1, 0, 4);

        Serial.printf("[WiFi] SoftAP %s: SSID=\"%s\" | Pass=\"%s\" | Gateway=http://%s/\n",
                      ap_ok ? "ONLINE" : "FAILED",
                      AP_SSID, AP_PASS, WiFi.softAPIP().toString().c_str());
    }
    Serial.flush();

    // 2 quick visual blinks confirming firmware booted & AP started
    for (int i = 0; i < 2; ++i) {
        set_status_led(true);
        delay(80);
        set_status_led(false);
        delay(80);
    }

    // Start Web Server for GUI Controls (Port 80) BEFORE CAN TX begins
    g_server.enableCORS(true);
    g_server.on("/", HTTP_ANY, handle_root);
    g_server.on("/index.html", HTTP_ANY, handle_root);
    g_server.on("/favicon.ico", HTTP_ANY, handle_favicon);

    // Captive Portal & Connectivity Check Endpoints (Mobile redirect to Web GUI)
    g_server.on("/connecttest.txt", HTTP_ANY, []() {
        g_server.send(200, "text/plain", "Microsoft Connect Test");
    });
    g_server.on("/ncsi.txt", HTTP_ANY, []() {
        g_server.send(200, "text/plain", "Microsoft NCSI");
    });
    g_server.on("/generate_204", HTTP_ANY, []() {
        g_server.send(204, "text/plain", "");
    });
    g_server.on("/gen_204", HTTP_ANY, []() {
        g_server.send(204, "text/plain", "");
    });
    g_server.on("/hotspot-detect.html", HTTP_ANY, []() {
        g_server.send(200, "text/html", "<HTML><HEAD><TITLE>Success</TITLE></HEAD><BODY>Success</BODY></HTML>");
    });
    g_server.on("/canonical.html", HTTP_ANY, handle_root);
    g_server.on("/connectivity-check.html", HTTP_ANY, handle_root);
    g_server.on("/check_network_status", HTTP_ANY, []() {
        g_server.send(200, "text/plain", "OK");
    });

    // Start mDNS responder so mobile Safari/Chrome or PC browser can reach http://forzac2.local/
    if (MDNS.begin("forzac2")) {
        MDNS.addService("http", "tcp", 80);
        Serial.println("[mDNS] Responder started: http://forzac2.local/");
    }

    g_server.on("/api/status", HTTP_ANY, handle_api_status);
    g_server.on("/api/udp_dump", HTTP_ANY, handle_api_udp_dump);
    g_server.on("/api/power", HTTP_ANY, handle_api_power);
    g_server.on("/api/theme", HTTP_ANY, handle_api_theme);
    g_server.on("/api/telltale", HTTP_ANY, handle_api_telltale);
    g_server.on("/api/btn", HTTP_ANY, handle_api_btn);
    g_server.on("/api/wifi", HTTP_ANY, handle_api_wifi);
    g_server.on("/api/uds", HTTP_ANY, handle_api_uds);
    g_server.on("/api/sim_profile", HTTP_ANY, handle_api_sim_profile);
    g_server.on("/api/media", HTTP_ANY, handle_api_media);
    g_server.on("/api/can_rx", HTTP_ANY, handle_api_can_rx);
    g_server.on("/api/asbuilt/read", HTTP_ANY, handle_api_asbuilt_read);
    g_server.on("/api/asbuilt/write", HTTP_ANY, handle_api_asbuilt_write);
    g_server.on("/api/asbuilt/quick_fuel", HTTP_ANY, handle_api_asbuilt_quick_fuel);
    g_server.on("/api/control", HTTP_ANY, handle_api_control);
    // Bench simulation broadcast toggle. Default OFF (vehicle-safe) on every boot.
    // GET /api/benchmode?on=1 enables cluster broadcast (BENCH ONLY). on=0 returns to passive.
    g_server.on("/api/benchmode", HTTP_ANY, []() {
        if (g_server.hasArg("on")) {
            g_bench_broadcast = (g_server.arg("on") == "1" || g_server.arg("on") == "true");
            Serial.printf("[SAFETY] Bench sim broadcast %s via API\n",
                          g_bench_broadcast ? "ENABLED (bench only - do NOT use in a vehicle!)"
                                            : "DISABLED (vehicle-safe / passive)");
        }
        g_server.sendHeader("Access-Control-Allow-Origin", "*");
        g_server.send(200, "application/json",
                      String("{\"bench_broadcast\":") + (g_bench_broadcast ? "true" : "false") + "}");
    });
    // Mode profile switch (reboot-based - the stable way). ?set=bench drops BLE so the
    // full sim GUI can load; ?set=car restores BLE for the apps. A clean reboot per mode
    // means no risky live Bluetooth teardown. Broadcast still boots OFF either way.
    g_server.on("/api/mode", HTTP_ANY, []() {
        note_web_client();
        if (g_server.hasArg("set")) {
            String s = g_server.arg("set");
            int8_t want = (s == "bench") ? 1 : (s == "car") ? 0 : -1;
            if (want < 0) { g_server.send(400, "text/plain", "use ?set=car or ?set=bench"); return; }
            g_prefs.begin("forzac2_bus", false); g_prefs.putUChar("dmode", (uint8_t)want); g_prefs.end();
            char j[80]; snprintf(j, sizeof(j), "{\"mode\":\"%s\",\"rebooting\":true}", want ? "bench" : "car");
            g_server.send(200, "application/json", j);
            Serial.printf("[MODE] -> %s, rebooting...\n", want ? "BENCH" : "CAR");
            delay(300); ESP.restart();
        }
        char j[64]; snprintf(j, sizeof(j), "{\"mode\":\"%s\"}", g_dmode ? "bench" : "car");
        g_server.sendHeader("Cache-Control", "no-store");
        g_server.send(200, "application/json", j);
    });
    // Second CAN bus (v0.38). /api/bus2?en=1&kbps=500  or  /api/bus2?cycle=1 (OFF->500->125->OFF)
    g_server.on("/api/bus2", HTTP_ANY, []() {
        bool changed = false;
        if (g_server.hasArg("cycle")) {                 // pill: AUTO <-> OFF
            g_bus2_auto = !g_bus2_auto; g_bus2_enabled = false; changed = true;
        }
        if (g_server.hasArg("auto")) { g_bus2_auto = (g_server.arg("auto") == "1" || g_server.arg("auto") == "true"); g_bus2_enabled = false; changed = true; }
        // Manual override (advanced): forces a fixed speed and turns AUTO off.
        if (g_server.hasArg("kbps")) { int k = g_server.arg("kbps").toInt(); if (k == 500 || k == 250 || k == 125) { g_bus2_kbps = (uint16_t)k; g_bus2_auto = false; g_bus2_enabled = true; changed = true; } }
        if (g_server.hasArg("en") && !g_bus2_auto) { g_bus2_enabled = (g_server.arg("en") == "1" || g_server.arg("en") == "true"); changed = true; }
        if (changed) {
            g_prefs.begin("forzac2_bus", false);
            g_prefs.putBool("b2auto", g_bus2_auto);
            g_prefs.putBool("b2en", g_bus2_auto ? false : g_bus2_enabled);
            g_prefs.putUShort("b2kbps", g_bus2_kbps);
            g_prefs.end();
            g_route_n = 0;            // re-learn routes after any change
            g_can_bus = 0;            // force re-init
            select_bus(1);
            if (g_bus2_auto) bus2_detect();
            Serial.printf("[BUS] Bus 2 mode %s, %s @ %u kbps\n", g_bus2_auto ? "AUTO" : "MANUAL/OFF",
                          g_bus2_enabled ? "active" : "inactive", g_bus2_kbps);
        }
        String j = String("{\"bus2_auto\":") + (g_bus2_auto ? "true" : "false") + ",\"bus2_enabled\":" + (g_bus2_enabled ? "true" : "false") +
                   ",\"bus2_kbps\":" + g_bus2_kbps + ",\"can_bus\":" + g_can_bus + ",\"routes\":[";
        for (uint8_t i = 0; i < g_route_n; i++) {
            char e[32]; snprintf(e, sizeof(e), "%s{\"addr\":\"%03X\",\"bus\":%u}", i ? "," : "", g_routes[i].addr, g_routes[i].bus);
            j += e;
        }
        j += "]}";
        g_server.sendHeader("Access-Control-Allow-Origin", "*");
        g_server.send(200, "application/json", j);
    });
    // Browser sets the dongle clock: /api/time?epoch=<unix seconds> (web GUI does this on load)
    g_server.on("/api/time", HTTP_ANY, []() {
        if (g_server.hasArg("epoch")) {
            long e = g_server.arg("epoch").toInt();
            if (e > 1700000000L) {
                struct timeval tv = { (time_t)e, 0 };
                settimeofday(&tv, nullptr);
                setenv("TZ", "EST5EDT,M3.2.0,M11.1.0", 1); tzset();
                g_time_set = true;
            }
        }
        g_server.sendHeader("Access-Control-Allow-Origin", "*");
        g_server.send(200, "application/json", String("{\"time_set\":") + (g_time_set ? "true" : "false") +
                      ",\"batt_v\":" + String(g_batt_v, 2) + "}");
    });
    g_server.on("/api/dtcscan", HTTP_ANY, handle_api_dtcscan);
    g_server.on("/api/dtcclear", HTTP_ANY, handle_api_dtcclear);
    g_server.on("/api/capture", HTTP_ANY, handle_api_capture);
    // Battery + sleep: /api/battery (status + drain log), ?sleep=0|1, ?test=crank|charge
    // (not /api/power - that route already belongs to the bench sim's ignition control)
    g_server.on("/api/battery", HTTP_ANY, []() {
        char err[64] = "";
        bool ok = true;
        if (g_server.hasArg("sleep")) {
            g_sleep_enabled = g_server.arg("sleep") == "1";
            g_prefs.begin("forzac2_bus", false); g_prefs.putBool("sleep", g_sleep_enabled); g_prefs.end();
        }
        if (g_server.hasArg("test")) ok = battery_test_start(g_server.arg("test") == "charge" ? 2 : 1, err, sizeof(err));
        static const char* st[] = {"idle", "crank_wait", "charging_test", "done", "failed"};
        String j = String("{\"ok\":") + (ok ? "true" : "false") + ",\"err\":\"" + err + "\",\"supply_v\":" + String(g_supply_v, 2) +
                   ",\"pcm_batt_v\":" + String(g_batt_v, 2) + ",\"sleep\":" + (g_sleep_enabled ? "true" : "false") +
                   ",\"quiet_s\":" + (g_quiet_since ? (millis() - g_quiet_since) / 1000 : 0) +
                   ",\"test\":{\"state\":\"" + st[g_bt_state < 5 ? g_bt_state : 4] + "\",\"kind\":" + g_bt_kind +
                   ",\"rest\":" + String(g_bt_rest, 2) + ",\"min\":" + String(g_bt_min, 2) + ",\"avg\":" + String(g_bt_avg, 2) +
                   ",\"verdict\":\"" + g_bt_verdict + "\"},\"drain\":{\"period_s\":" + DRAIN_PERIOD_S +
                   ",\"rate_vph\":" + String(drain_rate_vph(), 3) + ",\"mv\":[";
        if (g_drain.magic == 0xD7A1u)
            for (int i = 0; i < g_drain.n && i < DRAIN_SLOTS; i++) j += String(i ? "," : "") + g_drain.mv[i];
        j += "]}}";
        g_server.sendHeader("Access-Control-Allow-Origin", "*");
        g_server.send(200, "application/json", j);
    });
    // Self-update from GitHub: /api/fota (status), ?check=1 (read manifest), ?start=1 (update)
    g_server.on("/api/fota", HTTP_ANY, []() {
        char err[72] = "";
        bool ok = true;
        if (g_server.hasArg("check")) ok = fw_check_manifest(err, sizeof(err));
        if (g_server.hasArg("start")) ok = fota_start(err, sizeof(err));
        static const char* names[] = {"idle", "checking", "downloading", "done", "failed"};
        char j[420];
        snprintf(j, sizeof(j),
                 "{\"ok\":%s,\"err\":\"%s\",\"state\":\"%s\",\"pct\":%u,\"bytes\":%lu,\"total\":%lu,"
                 "\"retries\":%u,\"last_error\":\"%s\",\"local\":\"%s\",\"remote\":\"%s\",\"update_available\":%s,"
                 "\"heap_max\":%u}",
                 ok ? "true" : "false", err, names[g_fota_state < 5 ? g_fota_state : 4], g_fota_pct,
                 (unsigned long)g_fota_bytes, (unsigned long)g_fota_total, g_fota_retries, g_fota_err,
                 fw_local_version(), g_fw_remote,
                 (g_fw_remote[0] && fw_version_num(g_fw_remote) > fw_version_num(fw_local_version())) ? "true" : "false",
                 (unsigned)ESP.getMaxAllocHeap());
        g_server.sendHeader("Access-Control-Allow-Origin", "*");
        g_server.send(200, "application/json", j);
    });
    // Supply sensing: /api/vsense?on=1 after bridging the "ADC D32" jumper.
    //   ?recal=1 re-learns the ratio from the PCM; ?ratio=5.7 sets it by hand.
    g_server.on("/api/adxl", HTTP_ANY, []() {
        note_web_client();
        int8_t ox = 0, oy = 0, oz = 0;
        if (g_server.hasArg("cal")) {
            if (adxl_calibrate(&ox, &oy, &oz)) {
                g_prefs.begin("fab_adxl", false);
                g_prefs.putChar("ox", ox); g_prefs.putChar("oy", oy); g_prefs.putChar("oz", oz);
                g_prefs.end();
            }
        } else {
            adxl_get_offsets(&ox, &oy, &oz);
        }
        int16_t rx = 0, ry = 0, rz = 0; adxl_read_raw(&rx, &ry, &rz);
        float gx, gy, gz; adxl_read_g(&gx, &gy, &gz);
        char j[256];
        snprintf(j, sizeof(j),
                 "{\"present\":%s,\"calibrated\":%s,\"mag_g\":%.3f,\"motion\":%s,"
                 "\"gx\":%.3f,\"gy\":%.3f,\"gz\":%.3f,\"raw\":[%d,%d,%d],\"offsets\":[%d,%d,%d]}",
                 adxl_present() ? "true" : "false", g_server.hasArg("cal") ? "true" : "false",
                 adxl_mag_g(), adxl_in_motion() ? "true" : "false", gx, gy, gz, rx, ry, rz, ox, oy, oz);
        g_server.sendHeader("Cache-Control", "no-store");
        g_server.send(200, "application/json", j);
    });
    // Read back a fab_store collection as raw JSON-lines, e.g. /api/store?c=events
    // or ?c=lin. Same on-disk format every device uses, so a capture is portable.
    g_server.on("/api/store", HTTP_ANY, []() {
        note_web_client();
        if (!fab_store_ready()) { g_server.send(503, "text/plain", "store offline (no SD)"); return; }
        String c = g_server.hasArg("c") ? g_server.arg("c") : String("events");
        // keep the collection name to a safe [a-z0-9_] slug so it can't escape /fab/
        for (size_t i = 0; i < c.length(); i++) { char ch = c[i]; if (!((ch>='a'&&ch<='z')||(ch>='0'&&ch<='9')||ch=='_')) { g_server.send(400, "text/plain", "bad collection"); return; } }
        static char buf[4096];
        int n = fab_read(c.c_str(), buf, sizeof(buf));
        g_server.sendHeader("Cache-Control", "no-store");
        g_server.send(200, "application/x-ndjson", n > 0 ? buf : "");
    });
    // Black-box: ?trig=1 force a capture, ?on=0/1 arm/disarm, ?spike=<g> set the
    // auto-trigger threshold. GET returns current state.
    g_server.on("/api/blackbox", HTTP_ANY, []() {
        note_web_client();
        if (g_server.hasArg("on"))    g_bb_enabled = (g_server.arg("on") == "1");
        if (g_server.hasArg("spike")) { float s = g_server.arg("spike").toFloat(); if (s >= 0.2f && s <= 4.0f) g_bb_spike_g = s; }
        if (g_server.hasArg("trig"))  bb_trigger("manual", millis());
        char j[192];
        snprintf(j, sizeof(j),
                 "{\"enabled\":%s,\"ring\":%u,\"cap\":%d,\"events\":%lu,\"spike_g\":%.2f,\"store\":%s}",
                 g_bb_enabled ? "true" : "false", g_bb_count, BB_CAP,
                 (unsigned long)g_bb_events, g_bb_spike_g, fab_store_ready() ? "true" : "false");
        g_server.sendHeader("Cache-Control", "no-store");
        g_server.send(200, "application/json", j);
    });
    // Replay a recorded collection onto the bus. Bench-only: send_can_frame() drops
    // every frame unless bench broadcast is enabled and no live node owns the ID.
    g_server.on("/api/replay", HTTP_ANY, []() {
        note_web_client();
        if (g_server.hasArg("stop")) { g_rp_on = false; g_server.send(200, "application/json", "{\"replay\":\"stopped\"}"); return; }
        if (!g_bench_broadcast) { g_server.send(409, "text/plain", "enable bench broadcast first (replay is bench-only)"); return; }
        String c = g_server.hasArg("file") ? g_server.arg("file") : String("blackbox");
        for (size_t i = 0; i < c.length(); i++) { char ch = c[i]; if (!((ch>='a'&&ch<='z')||(ch>='0'&&ch<='9')||ch=='_')) { g_server.send(400, "text/plain", "bad collection"); return; } }
        int n = replay_load(c.c_str());
        if (n <= 0) { g_server.send(404, "text/plain", "no frames in that collection"); return; }
        g_rp_i = 0; g_rp_on = (g_server.hasArg("go") && g_server.arg("go") == "1");
        char j[96]; snprintf(j, sizeof(j), "{\"loaded\":%d,\"playing\":%s}", n, g_rp_on ? "true" : "false");
        g_server.send(200, "application/json", j);
    });
    // Bluetooth on-demand: ?on=1 bring the tablet bridge up, ?on=0 tear it down and
    // reclaim ~25KB heap. The choice persists across reboots. GET = state + free heap.
    g_server.on("/api/ble", HTTP_ANY, []() {
        note_web_client();
        if (g_server.hasArg("on")) {
            bool want = g_server.arg("on") == "1";
            g_prefs.begin("forzac2_bus", false); g_prefs.putBool("ble_on", want); g_prefs.end();
            g_ble_pref_on = want;
            if (want) ble_bridge_begin(); else ble_bridge_stop();
        }
        char j[128];
        snprintf(j, sizeof(j), "{\"ble\":%s,\"boot_on\":%s,\"connected\":%s,\"heap\":%lu}",
                 g_ble_started ? "true" : "false", g_ble_pref_on ? "true" : "false",
                 g_fabbr_connected ? "true" : "false", (unsigned long)ESP.getFreeHeap());
        g_server.sendHeader("Cache-Control", "no-store");
        g_server.send(200, "application/json", j);
    });
    // Logging master switch (manual). ?on=1 start / ?on=0 stop. GET = state. This is
    // what the GUI "Record / Logging" button on every device drives. Works in either mode.
    g_server.on("/api/log", HTTP_ANY, []() {
        note_web_client();
        if (g_server.hasArg("on")) set_logging(g_server.arg("on") == "1", millis());
        char j[192];
        snprintf(j, sizeof(j),
                 "{\"logging\":%s,\"frames\":%lu,\"drops\":%lu,\"sessions\":%lu,\"store\":%s}",
                 g_logging_on ? "true" : "false", (unsigned long)g_al_frames, (unsigned long)g_al_drops,
                 (unsigned long)g_al_sessions, fab_store_ready() ? "true" : "false");
        g_server.sendHeader("Cache-Control", "no-store");
        g_server.send(200, "application/json", j);
    });
    // Alias kept for the autolog name: routes through the same master switch.
    g_server.on("/api/autolog", HTTP_ANY, []() {
        note_web_client();
        if (g_server.hasArg("go"))   set_logging(true, millis());
        if (g_server.hasArg("stop")) set_logging(false, millis());
        char j[192];
        snprintf(j, sizeof(j),
                 "{\"on\":%s,\"frames\":%lu,\"drops\":%lu,\"sessions\":%lu,\"buf\":%d,\"store\":%s}",
                 g_logging_on ? "true" : "false", (unsigned long)g_al_frames, (unsigned long)g_al_drops,
                 (unsigned long)g_al_sessions, g_al_len, fab_store_ready() ? "true" : "false");
        g_server.sendHeader("Cache-Control", "no-store");
        g_server.send(200, "application/json", j);
    });
    // Time beacon: the dongle NTP-syncs, so the portable/tablet can read epoch here
    // and stamp their own fab_store records on the same clock.
    g_server.on("/api/time", HTTP_ANY, []() {
        note_web_client();
        uint32_t epoch = g_time_set ? (uint32_t)time(nullptr) : 0;
        char j[112];
        snprintf(j, sizeof(j), "{\"epoch\":%lu,\"synced\":%s,\"up_ms\":%lu}",
                 (unsigned long)epoch, g_time_set ? "true" : "false", (unsigned long)millis());
        g_server.sendHeader("Cache-Control", "no-store");
        g_server.send(200, "application/json", j);
    });
    g_server.on("/api/vsense", HTTP_ANY, []() {
        bool save = false;
        if (g_server.hasArg("on")) {
            g_vsense_on = (g_server.arg("on") == "1");
            if (g_vsense_on) { analogSetPinAttenuation(VSENSE_PIN, ADC_11db); pinMode(VSENSE_PIN, INPUT); }
            else { g_supply_v = 0.0f; g_vsense_adc_v = 0.0f; }
            save = true;
        }
        if (g_server.hasArg("recal")) { g_vsense_ratio = 0.0f; save = true; }
        if (g_server.hasArg("ratio")) { float r = g_server.arg("ratio").toFloat(); if (r > 1.0f && r < 20.0f) { g_vsense_ratio = r; save = true; } }
        if (save) {
            g_prefs.begin("forzac2_bus", false);
            g_prefs.putBool("vs_on", g_vsense_on);
            g_prefs.putFloat("vs_ratio", g_vsense_ratio);
            g_prefs.end();
        }
        String j = String("{\"on\":") + (g_vsense_on ? "true" : "false") +
                   ",\"adc_v\":" + String(g_vsense_adc_v, 3) + ",\"ratio\":" + String(g_vsense_ratio, 3) +
                   ",\"supply_v\":" + String(g_supply_v, 2) + ",\"pcm_batt_v\":" + String(g_batt_v, 2) + "}";
        g_server.sendHeader("Access-Control-Allow-Origin", "*");
        g_server.send(200, "application/json", j);
    });
    // OLED: /api/oled reports it; /api/oled?sh1106=1 for 1.3" SH1106 panels (picture shifted/garbled)
    g_server.on("/api/oled", HTTP_ANY, []() {
        if (g_server.hasArg("sh1106")) {
            g_oled_sh1106 = (g_server.arg("sh1106") == "1");
            g_prefs.begin("forzac2_bus", false);
            g_prefs.putBool("oled_sh1106", g_oled_sh1106);
            g_prefs.end();
        }
        String j = String("{\"present\":") + (g_oled.ok() ? "true" : "false") +
                   ",\"addr\":" + g_oled.address() + ",\"sh1106\":" + (g_oled_sh1106 ? "true" : "false") +
                   ",\"note\":\"sh1106 change applies after reboot\"}";
        g_server.sendHeader("Access-Control-Allow-Origin", "*");
        g_server.send(200, "application/json", j);
    });
    g_server.on("/api/odometer", HTTP_ANY, handle_api_odometer);
    g_server.on("/update", HTTP_POST, handle_ota_done, handle_ota_upload);
    g_server.onNotFound(handle_root);
    g_server.begin();
    Serial.println("[HTTP] Web GUI Server started on Port 80");

    // Start Multi-Sim UDP Listeners
    g_udp_forza.begin(UDP_PORT_FORZA);   // Port 5300: Forza Horizon & Motorsport
    g_udp_beamng.begin(UDP_PORT_BEAMNG); // Port 4444: BeamNG.drive OutGauge
    g_udp_pcars2.begin(UDP_PORT_PCARS2); // Port 5606: Project CARS 2 / Automobilista 2
    Serial.printf("[UDP] Multi-Sim UDP Listeners Online (Profile: %s | Forza: %u, BeamNG: %u, PCars2: %u)\n",
                  sim_profile_name(g_sim_profile), UDP_PORT_FORZA, UDP_PORT_BEAMNG, UDP_PORT_PCARS2);

    // Default boot state: POWER_RUN so cluster wakes immediately on bench power!
    g_sim.power_state       = POWER_RUN;
    g_sim.power_change_ms   = millis();
    g_sim.rpm               = 800; // Warm idle 800 RPM
    g_sim.speed_kph_x100    = 0;
    g_sim.gear              = 15; // 'P'
    g_sim.coolant_temp_c    = 90; // 90 C normal
    g_sim.fuel_pct          = 75; // 75%
    g_sim.theme             = C2_THEME_SPORT; // Default boot theme: Red 3D Sport mode

    // Second-bus settings (default: not fitted). Always boot on bus 1.
    g_prefs.begin("forzac2_bus", true);
    g_bus2_auto    = g_prefs.getBool("b2auto", true);
    g_bus2_enabled = g_bus2_auto ? false : g_prefs.getBool("b2en", false);
    g_bus2_kbps    = g_prefs.getUShort("b2kbps", 500);
    g_prefs.end();
    if (g_bus2_kbps != 500 && g_bus2_kbps != 250 && g_bus2_kbps != 125) g_bus2_kbps = 500;
    g_can_bus = 1;

    // Start Mr. DIY Hardware TWAI CAN Driver (bus 1: GPIO 5 TX / GPIO 4 RX @ 500k)
    init_twai();
    if (g_bus2_auto) bus2_detect();   // listen-only sniff of the second pair

    // Optional OLED status display. Absent display = nothing else changes.
    g_prefs.begin("forzac2_bus", true);
    g_oled_sh1106 = g_prefs.getBool("oled_sh1106", false);
    g_vsense_on    = g_prefs.getBool("vs_on", false);
    g_sleep_enabled = g_prefs.getBool("sleep", true);
    g_vsense_ratio = g_prefs.getFloat("vs_ratio", 0.0f);
    g_prefs.end();
    if (g_vsense_on) { analogSetPinAttenuation(VSENSE_PIN, ADC_11db); pinMode(VSENSE_PIN, INPUT); }
    if (g_oled.begin(21, 22, g_oled_sh1106))
        Serial.printf("[OLED] Status display found at 0x%02X (%s)\n", g_oled.address(), g_oled_sh1106 ? "SH1106" : "SSD1306");
    else
        Serial.println("[OLED] No display on I2C (GPIO21/22) - status screen disabled");

    // ADXL345 shares the OLED I2C bus (0x53). Wire is up from g_oled.begin(); the
    // explicit Wire.begin is idempotent and covers the no-OLED case.
    Wire.begin(21, 22);
    if (adxl_begin()) {
        // Restore saved offset calibration from NVS.
        g_prefs.begin("fab_adxl", true);
        int8_t ox = (int8_t)g_prefs.getChar("ox", 0), oy = (int8_t)g_prefs.getChar("oy", 0), oz = (int8_t)g_prefs.getChar("oz", 0);
        g_prefs.end();
        if (ox || oy || oz) adxl_set_offsets(ox, oy, oz);
        Serial.printf("[ADXL] ADXL345 found on I2C 0x53 - motion interlock active (offsets %d,%d,%d)\n", ox, oy, oz);
    } else {
        Serial.println("[ADXL] No ADXL345 on I2C 0x53 - motion interlock disabled");
    }

    // MicroSD on its own SPI bus (SCK18/MISO19/MOSI23/CS25).
    if (sdp_begin()) {
        Serial.printf("[SD] MicroSD mounted: %llu MB\n", sdp_size_mb());
        // Register this device's SD as the shared fab_store backend. Every device
        // writes the same JSON-lines format, so captures move between them cleanly.
        fab_store_set_backend(sdp_append, sdp_read,
                              [](const char* p) { char b[2]; return sdp_read(p, b, 2) >= 0; }, "dongle");
        fab_store_set_clock([]() -> uint32_t { return g_time_set ? (uint32_t)time(nullptr) : (uint32_t)millis(); });
        char boot[96];
        snprintf(boot, sizeof(boot), "fw %s, sd %llu MB", FIRMWARE_VERSION, sdp_size_mb());
        fab_log("I", "BOOT", boot);
    } else {
        Serial.println("[SD] No MicroSD card (SPI 18/19/23 CS13) - SD storage disabled");
    }

    // Programmable shield button (GPIO25) + LED (GPIO27). Loads its action script
    // from /fab/button.cfg (seeds a template if the card has none).
    led2_begin();
    btn_begin();
    button_load_cfg();

    // LIN bus (UART1, TX15/RX14) via the LINTTL3 transceiver - master + sniffer.
    lin_begin(19200);
    Serial.println("[LIN] UART1 LIN up @19200 (TX15/RX14) - sniffer active");

    // Bluetooth LE UDS bridge for the tablet/portable. ON by default so the fleet
    // auto-connects exactly as before. It can be turned off (/api/ble?on=0) to hand
    // ~25KB of heap back for a heavy web-only / logging session, and the choice sticks
    // across reboots - but the default is on so nothing breaks out of the box.
    g_prefs.begin("forzac2_bus", true);
    g_ble_pref_on = g_prefs.getBool("ble_on", true);
    g_dmode = g_prefs.getUChar("dmode", 0);   // 0 = CAR, 1 = BENCH
    g_prefs.end();
    g_logging_on = false;                     // recording is a deliberate switch, never on at boot
    Serial.printf("[MODE] %s - broadcast off (passive), logging OFF (manual)\n",
                  g_dmode == 1 ? "BENCH (BLE off, full web GUI)" : "CAR (BLE on, compact page)");
    Serial.printf("[HEAP] free before BLE: %lu (largest block %lu)\n",
                  (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMaxAllocHeap());
    if (!g_wifi_sta_connected) {
        // In AP / fallback mode the user is almost always here to fix WiFi. Keep BLE
        // OFF so the SoftAP + DHCP + web portal have the full ~37KB heap - with BLE on,
        // a phone associating would run the heap out and freeze the dongle.
        Serial.println("[BLE] held off in AP mode - heap reserved for the WiFi portal");
    } else if (g_dmode == 1) {
        // BENCH profile: BLE off so the full sim GUI has ~37KB heap to serve into.
        Serial.println("[BLE] off in BENCH mode - heap reserved for the full web GUI/sim");
    } else if (g_ble_pref_on) {
        ble_bridge_begin();
        Serial.printf("[HEAP] after BLE init: %lu free\n", (unsigned long)ESP.getFreeHeap());
    } else {
        Serial.println("[BLE] off by saved preference - enable with /api/ble?on=1");
    }

    // Initial wake burst (no-op in vehicle-safe mode; only fires if bench broadcast is on)
    send_wake_burst();

    // ------------------------------------------------------------------------
    // Boot-time safety banner: make the active bus behaviour unmistakable.
    // ------------------------------------------------------------------------
    Serial.println("========================================================");
    if (g_bench_broadcast) {
        Serial.println("[SAFETY] BENCH SIM MODE: broadcasting cluster frames.");
        Serial.println("[SAFETY] *** DO NOT plug into a real vehicle in this mode. ***");
    } else {
        Serial.println("[SAFETY] VEHICLE-SAFE (PASSIVE) MODE: no broadcast.");
        Serial.println("[SAFETY] UDS tester requests only - safe on a live OBD bus.");
        Serial.println("[SAFETY] Enable bench sim via GET /api/benchmode?on=1");
    }
    Serial.println("========================================================");
}

// ============================================================================
// Main Loop
// ============================================================================
void loop() {
    oled_service();
    power_service();
    adxl_poll();
    button_service();
    {   // LIN sniffer: log only CHECKSUM-VALID frames (a floating/unwired LIN line
        // produces noise that must never be written to SD or it bogs the loop).
        uint8_t lid = 0, ld[8] = {0}, ln = 0; bool lok = false;
        if (lin_sniff_poll(&lid, ld, &ln, &lok) && lok) {
            char hex[20]; int h = 0;
            for (uint8_t i = 0; i < ln && h < (int)sizeof(hex) - 2; i++) h += snprintf(hex + h, sizeof(hex) - h, "%02X", ld[i]);
            char f[48]; snprintf(f, sizeof(f), "\"id\":%d,\"len\":%d,\"data\":\"%s\"", lid, ln, hex);
            Serial.printf("[LIN] id=%02X data=%s\n", lid, hex);
            fab_append("lin", f);
        }
    }
    // Motion interlock: if the dongle feels real driving motion while bench sim is
    // broadcasting, it is in a live moving vehicle - kill the broadcast at once.
    if (g_bench_broadcast && adxl_in_motion()) {
        g_bench_broadcast = false;
        g_mode_block = 2;   // surface reason 2 (motion) on the next MODE query
        Serial.printf("[SAFETY] Bench sim AUTO-DISABLED - motion detected (%.2f g AC): vehicle moving\n", adxl_motion_level());
    }
    // Tamper/transport log + black-box impact auto-trigger (CAR mode only).
    if (g_logging_on) {
        static bool s_moving = false;
        bool  mv  = adxl_in_motion();
        float lvl = adxl_motion_level();
        if (mv && !s_moving) {            // rising edge: motion just started
            char body[48]; snprintf(body, sizeof(body), "\"ev\":\"motion\",\"g\":%.2f", lvl);
            fab_append("motion", body);
            Serial.printf("[TAMPER] motion start %.2f g\n", lvl);
        }
        s_moving = mv;
        // Hard spike auto-triggers a black-box capture - but not during an autolog
        // session (everything is already being recorded, incl. the stop double-tap).
        if (lvl >= g_bb_spike_g && !g_autolog) bb_trigger("impact", millis());
    }
    autolog_service(millis());   // autolog is started/stopped via /api/autolog (or app command)
    // Bus 2 AUTO: keep sniffing (listen-only) until the second pair is found, but
    // only while the dongle is idle so it never delays a tablet/web request.
    if (g_bus2_auto && !g_bus2_enabled && !g_bench_broadcast && !g_ota_active &&
        (millis() - g_bus2_last_try) > 15000U && (millis() - g_last_uds_ms) > 3000U) {
        bus2_detect();
    }
    const uint32_t now = millis();

    // 1. Service Web GUI Client Requests (highest responsiveness)
    g_server.handleClient();

    // 2. Service TWAI RX Drain & Non-Blocking BUS_OFF Auto-Recovery
    service_twai(now);
    bb_service(now);        // black-box post-roll flush (feature 1)
    replay_service(now);    // SD frame replay pacing (feature 5)

    // 2b. Service queued Bluetooth UDS bridge frames from the tablet
    fabbr_poll();

    // 3. Ingest Direct Wi-Fi UDP Telemetry from Active / Auto Sockets
    if (g_sim_profile == SIM_PROFILE_AUTO || g_sim_profile == SIM_PROFILE_FORZA) {
        int packet_size = g_udp_forza.parsePacket();
        while (packet_size > 0) {
            static uint8_t udp_buf[512];
            int len = g_udp_forza.read(udp_buf, sizeof(udp_buf));
            if (len > 0) {
                process_forza_udp_packet(udp_buf, len);
            }
            packet_size = g_udp_forza.parsePacket();
        }
    }

    if (g_sim_profile == SIM_PROFILE_AUTO || g_sim_profile == SIM_PROFILE_BEAMNG) {
        int packet_size = g_udp_beamng.parsePacket();
        while (packet_size > 0) {
            static uint8_t beamng_buf[256];
            int len = g_udp_beamng.read(beamng_buf, sizeof(beamng_buf));
            if (len > 0) {
                process_beamng_outgauge_packet(beamng_buf, len);
            }
            packet_size = g_udp_beamng.parsePacket();
        }
    }

    if (g_sim_profile == SIM_PROFILE_AUTO || g_sim_profile == SIM_PROFILE_PCARS2) {
        int packet_size = g_udp_pcars2.parsePacket();
        while (packet_size > 0) {
            static uint8_t pcars2_buf[1500];
            int len = g_udp_pcars2.read(pcars2_buf, sizeof(pcars2_buf));
            if (len > 0) {
                process_pcars2_packet(pcars2_buf, len);
            }
            packet_size = g_udp_pcars2.parsePacket();
        }
    }

    // 3. Ingest Wired USB Serial Bytes from PC Bridge
    while (Serial.available() > 0) {
        process_serial_byte(static_cast<uint8_t>(Serial.read()));
    }

    // Sample fresh timestamp AFTER packet ingest to prevent uint32_t underflow!
    const uint32_t post_tele_ms = millis();

    // Calculate Telemetry FPS
    if ((post_tele_ms - g_last_fps_ms) >= 1000U) {
        g_live_fps = (g_tele_fps_cnt * 1000.0f) / (post_tele_ms - g_last_fps_ms);
        g_tele_fps_cnt = 0;
        g_last_fps_ms = post_tele_ms;
    }

    // 4. Standby / Idle Keepalive when game paused (>2s without UDP packets)
    if (g_sim.power_state == POWER_RUN && !g_sim.manual_override && !g_sim.needle_sweep_active) {
        if (g_last_tele_ms == 0U || (post_tele_ms > g_last_tele_ms && (post_tele_ms - g_last_tele_ms) > 2000U)) {
            g_sim.rpm = 800U;
            g_sim.speed_kph_x100 = 0U;
            g_sim.throttle_pct = 0U;
            g_sim.brake_pct = 0U;
            g_sim.handbrake = g_sim.manual_handbrake ? 1U : 0U;
            g_sim.boost_kpa_x10 = 1013U;
            g_sim.gear = 15U; // 'P'
            g_sim.awd_front_tq_nm = 0U;
            g_sim.awd_rear_tq_nm = 0U;
            memset(g_sim.awd_wheel_pct, 0, sizeof(g_sim.awd_wheel_pct));
        }
    }

    // 5. Periodic Media Keepalive on CAN (status every 200ms continuously; text refresh every 2500ms)
    if ((post_tele_ms - g_last_media_can_ms) >= 200U) {
        bool refresh_text = (post_tele_ms - g_last_media_text_ms) >= 2500U;
        send_c2_media_frames(refresh_text);
        g_last_media_can_ms = post_tele_ms;
        if (refresh_text) g_last_media_text_ms = post_tele_ms;
    }

    // Needle Sweep Dynamic Animation
    if (g_sim.needle_sweep_active) {
        uint32_t elapsed = post_tele_ms - g_sim.needle_sweep_start_ms;
        const uint32_t SWEEP_UP_MS   = 1600U;
        const uint32_t SWEEP_HOLD_MS = 600U;
        const uint32_t SWEEP_DOWN_MS = 1600U;
        const uint32_t TOTAL_SWEEP_MS = SWEEP_UP_MS + SWEEP_HOLD_MS + SWEEP_DOWN_MS; // 3800ms

        float t = 0.0f;
        if (elapsed < SWEEP_UP_MS) {
            float frac = static_cast<float>(elapsed) / static_cast<float>(SWEEP_UP_MS);
            t = 0.5f * (1.0f - cosf(frac * 3.14159265f));
        } else if (elapsed < (SWEEP_UP_MS + SWEEP_HOLD_MS)) {
            t = 1.0f;
        } else if (elapsed < TOTAL_SWEEP_MS) {
            float frac = static_cast<float>(elapsed - SWEEP_UP_MS - SWEEP_HOLD_MS) / static_cast<float>(SWEEP_DOWN_MS);
            t = 0.5f * (1.0f + cosf(frac * 3.14159265f));
        } else {
            g_sim.needle_sweep_active = false;
            g_sim.manual_override = false;
            t = 0.0f;
            g_sim.rpm = 800;
            g_sim.speed_kph_x100 = 0;
            g_sim.boost_kpa_x10 = 1013;
            g_sim.fuel_pct = 85;
            g_sim.coolant_temp_c = 90;
        }

        if (g_sim.needle_sweep_active) {
            g_sim.rpm = static_cast<uint16_t>(800.0f + t * (7000.0f - 800.0f));
            g_sim.speed_kph_x100 = static_cast<uint16_t>(t * 24000.0f);
            g_sim.boost_kpa_x10 = static_cast<uint16_t>(1013.0f + t * (2500.0f - 1013.0f));
            g_sim.coolant_temp_c = static_cast<uint8_t>(90.0f + t * (120.0f - 90.0f));
            g_sim.fuel_pct = static_cast<uint8_t>(75.0f + t * 25.0f);
        }
    }

    // 5. Cluster Power State & Shutdown Machine
    if (g_sim.power_state == POWER_OFF) {
        if (g_last_any_btn || g_btn_release_frames_needed > 0U) {
            trigger_c2_button_tx(now);
        }
        // Halt all periodic CAN TX immediately after the 3 shutdown bursts in handle_api_power("off")
        // so zero modules time out and the cluster enters silent sleep without any warning chimes!
        set_status_led(false);
        delay(1);
        return;
    }

    // 6. Deterministic Multi-Rate CAN Broadcast Scheduler (Active RUN / ACC)
    // Hardware Diagnostic LED on GPIO 26:
    // If CAN controller is in BUS_OFF or has high TX errors, strobe rapidly (error indicator)
    // Otherwise steady 1 Hz heartbeat toggle (500ms) or solid ON during Forza gameplay
    static bool s_hb_led = false;
    if (!g_ota_active) {
        if (g_twai_status.state == TWAI_STATE_BUS_OFF || g_twai_status.tx_error_counter > 120) {
            if ((now - g_last_hb_led_ms) >= 50U) {
                g_last_hb_led_ms = now;
                s_hb_led = !s_hb_led;
                set_status_led(s_hb_led);
            }
        } else if (g_last_tele_ms > 0 && (post_tele_ms < g_last_tele_ms || (post_tele_ms - g_last_tele_ms) < 2000U)) {
            set_status_led(true);
        } else if ((now - g_last_hb_led_ms) >= 500U) {
            g_last_hb_led_ms = now;
            s_hb_led = !s_hb_led;
            set_status_led(s_hb_led);
        }
    }
    // Popup Dismissal Train (sequential OK pulses: 250ms asserted, 200ms released on 0x081 & 0x129)
    if (g_dismiss_train_remaining > 0 && now >= g_dismiss_next_action_ms) {
        if (!g_dismiss_pulse_high) {
            g_sim.btn_ok_until_ms = now + 250U;
            g_dismiss_pulse_high = true;
            g_dismiss_next_action_ms = now + 250U;
            Serial.printf("[HMI] Dismiss popup pulse asserted (OK down, %u left)\n", g_dismiss_train_remaining);
        } else {
            g_sim.btn_ok_until_ms = 0U;
            g_dismiss_pulse_high = false;
            g_dismiss_train_remaining--;
            g_dismiss_next_action_ms = now + 200U;
            Serial.println("[HMI] Dismiss popup pulse released (OK up)");
        }
    }

    // Auto-dismiss any startup notices at t = 2800ms, 4500ms, and 6500ms after boot
    static bool s_auto_ok_1 = false;
    static bool s_auto_ok_2 = false;
    static bool s_auto_ok_3 = false;
    const uint32_t boot_elapsed = now - g_sim.power_change_ms;
    if (g_sim.power_state == POWER_RUN) {
        if (!s_auto_ok_1 && boot_elapsed >= 2800U && boot_elapsed < 3200U) {
            g_sim.btn_ok_until_ms = now + 250U;
            s_auto_ok_1 = true;
            Serial.println("[HMI] Auto-dismissing startup notices (pulse OK 1/3)...");
        } else if (!s_auto_ok_2 && boot_elapsed >= 4500U && boot_elapsed < 4900U) {
            g_sim.btn_ok_until_ms = now + 250U;
            s_auto_ok_2 = true;
            Serial.println("[HMI] Auto-dismissing startup notices (pulse OK 2/3)...");
        } else if (!s_auto_ok_3 && boot_elapsed >= 6500U && boot_elapsed < 6900U) {
            g_sim.btn_ok_until_ms = now + 250U;
            s_auto_ok_3 = true;
            Serial.println("[HMI] Auto-dismissing startup notices (pulse OK 3/3)...");
        }
    }

    trigger_c2_button_tx(now);

    // CAN Broadcast Scheduler: Halts during active UDS diagnostic operations (g_uds_bus_quiet)
    // VEHICLE-SAFE: the entire multi-rate cluster broadcast only runs in bench simulation
    // mode. On a live vehicle (g_bench_broadcast=false, the power-on default) it stays dormant
    // so the dongle never injects cluster/NM/EPB/park-interlock frames onto the real bus.
    if (g_bench_broadcast && !g_uds_bus_quiet) {
        uint8_t frame[8];

        // 10ms Tier (100 Hz): Master Ignition, Dimming, Primary EPAS (0x077), PSCM Pinion (0x07E), Powertrain, RPM
        if ((now - g_last_10ms) >= 10U) {
            g_last_10ms = now;
            build_c2_0x3b2(g_sim, now, frame); send_can_frame(0x3B2U, frame);
            build_c2_0x3b3(g_sim, now, frame); send_can_frame(0x3B3U, frame);
            build_c2_0x3b4(frame);             send_can_frame(0x3B4U, frame);
            build_c2_0x077(frame);             send_can_frame(0x077U, frame); // Primary EPAS Status (NV4T-14C026-AE Handle 0xAD)
            build_c2_0x07e(g_sim, frame);      send_can_frame(0x07EU, frame);
            build_c2_0x167(g_sim, frame);      send_can_frame(0x167U, frame);
            build_c2_0x204(g_sim, frame);      send_can_frame(0x204U, frame);
        }

        // 20ms Tier (50 Hz): Vehicle Speed, ABS Speed, Adaptive Steering (0x08B), EPB, AWD Torque, GSM Gear Lever
        if ((now - g_last_20ms) >= 20U) {
            g_last_20ms = now;
            build_c2_0x048(frame);        send_can_frame(0x048U, frame); // Master Gateway Wake
            build_c2_0x080(frame);        send_can_frame(0x080U, frame); // Central Gateway / BCM Master Security Qualifier
            static const uint8_t f085[8] = { 0x42, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 };
            send_can_frame(0x085U, f085);                                // Karol proven bench FRAME_085_KEYRUN
            build_c2_0x044(frame);        send_can_frame(0x044U, frame); // Master LCD Enable
            build_c2_0x202(g_sim, frame); send_can_frame(0x202U, frame);
            build_c2_0x415(g_sim, frame); send_can_frame(0x415U, frame);
            build_c2_0x08b(frame);        send_can_frame(0x08BU, frame); // Adaptive Steering Status (No Fault)
            static uint8_t s_epb_cnt = 0;
            build_c2_0x215(g_sim, s_epb_cnt++, frame); send_can_frame(0x215U, frame); // EPB Park Brake Status
            build_c2_0x217(frame);        send_can_frame(0x217U, frame);
            build_c2_0x201(g_sim, frame); send_can_frame(0x201U, frame); // Bench Powertrain Status
            build_c2_0x108(g_sim, frame); send_can_frame(0x108U, frame); // Bench Tach
            build_c2_0x109(g_sim, frame); send_can_frame(0x109U, frame); // Bench Engine Run / Park State
            build_c2_0x191(frame);        send_can_frame(0x191U, frame); // Park Interlock
            build_c2_0x20c(frame);        send_can_frame(0x20CU, frame); // AWD Torque Vectoring
            build_c2_0x0f8(g_sim, frame); send_can_frame(0x0F8U, frame); // Bench Boost
            build_c2_0x213(g_sim, frame); send_can_frame(0x213U, frame);
            build_c2_0x230(g_sim, frame); send_can_frame(0x230U, frame); // GSM Shifter Lever Pos (CRITICAL for PRNDL!)
            build_c2_0x165(g_sim, frame); send_can_frame(0x165U, frame); // Brake Pedal / CC
            build_c2_0x186(frame);        send_can_frame(0x186U, frame); // AccPrpl / AccBrk
            static uint8_t s_cnt_187 = 0;
            build_c2_0x187(s_cnt_187++, frame); send_can_frame(0x187U, frame); // CmbbBrkDecel
            uint8_t f4[4];
            build_c2_0x262(g_sim, f4);    send_can_frame(0x262U, f4, 4U);
            build_c2_0x42d(frame);        send_can_frame(0x42DU, frame);
        }

        // 30ms Tier (33 Hz): PRNDMS Gear Display & Lane Centering
        if ((now - g_last_30ms) >= 30U) {
            g_last_30ms = now;
            build_c2_0x171(g_sim, frame); send_can_frame(0x171U, frame);
            static uint8_t s_cnt_3cc = 0;
            build_c2_0x3cc(s_cnt_3cc++, frame); send_can_frame(0x3CCU, frame);
        }

        // 50ms Tier (20 Hz): Steering Wheel Switches (0x081, 0x082 & 0x129), Stalks, ESA, LKA, Theme
        if ((now - g_last_50ms) >= 50U) {
            g_last_50ms = now;
            build_c2_0x081(g_sim, now, frame);
            send_can_frame(0x081U, frame);
            send_can_frame(0x082U, frame);
            send_can_frame(0x129U, frame);
            build_c2_0x083(g_sim, frame);      send_can_frame(0x083U, frame);
            build_c2_0x3ca(frame);             send_can_frame(0x3CAU, frame);
            build_c2_0x3d0(g_sim, frame);      send_can_frame(0x3D0U, frame);
            build_c2_0x3d7(frame);             send_can_frame(0x3D7U, frame);
            build_c2_0x484(frame);             send_can_frame(0x484U, frame); // IPMA Lane Keep Line Graphics
            build_c2_0x3d8(frame);             send_can_frame(0x3D8U, frame); // IPMA Camera Calibrated (Karol proven 50ms)
        }

        // 100ms Tier (10 Hz): Backlight PWM, Graphics Enable, Temperatures, Boost, Fuel, AWD, Drive Mode
        if ((now - g_last_100ms) >= 100U) {
            g_last_100ms = now;
            build_c2_0x38a(frame);              send_can_frame(0x38AU, frame);
            build_c2_0x38d(frame);              send_can_frame(0x38DU, frame); // PATS & Steering Column Lock
            build_c2_0x43d(frame);              send_can_frame(0x43DU, frame); // Low Voltage DC/DC System Normal
            build_c2_0x3c3(g_sim, frame);       send_can_frame(0x3C3U, frame);
            build_c2_0x3b5(g_sim, frame);       send_can_frame(0x3B5U, frame);
            build_c2_0x156(g_sim, frame);       send_can_frame(0x156U, frame);
            build_c2_0x178(g_sim, frame);       send_can_frame(0x178U, frame);
            build_c2_0x179(g_sim, frame);       send_can_frame(0x179U, frame);
            build_c2_0x242(frame);              send_can_frame(0x242U, frame);
            build_c2_0x261(g_sim, frame);       send_can_frame(0x261U, frame);
            build_c2_0x263(g_sim, frame);       send_can_frame(0x263U, frame);
            build_c2_0x345(frame);              send_can_frame(0x345U, frame); // CCD Suspension (Available)
            build_c2_0x416(g_sim, frame);       send_can_frame(0x416U, frame); // ABS / Stability / TC Status
            build_c2_0x420(g_sim, now, frame);  send_can_frame(0x420U, frame);
            build_c2_0x421(g_sim, frame);       send_can_frame(0x421U, frame);
            uint8_t f422[8];
            build_c2_0x422(f422);               send_can_frame(0x422U, f422, 8U); // ListBrowser / Infotainment Menu Status
            build_c2_0x424(g_sim, frame);       send_can_frame(0x424U, frame); // Fuel Level & Range DTE
            build_c2_0x42f(g_sim, frame);       send_can_frame(0x42FU, frame);
            build_c2_0x43e(g_sim, frame);       send_can_frame(0x43EU, frame);
            build_c2_0x44e(frame);              send_can_frame(0x44EU, frame);
            uint8_t f6[6];
            build_c2_0x46a(f6);                 send_can_frame(0x46AU, f6, 6U);
            build_c2_0x4a2(g_sim, frame);       send_can_frame(0x4A2U, frame);
        }

        // 200ms Tier (5 Hz): AUTOSAR NM & OSEK NM Keepalives, RCM Restraints, FCW & BLIS
        // NOTE: Do NOT transmit 0x591 (IPC's own OSEK NM TX ID)
        static uint32_t s_last_200ms = 0;
        const bool is_waking = ((now - g_sim.power_change_ms) < 2000U);
        const uint32_t nm_interval = is_waking ? 50U : 200U;
        if ((now - s_last_200ms) >= nm_interval) {
            s_last_200ms = now;
            build_c2_0x59e(is_waking, frame);   send_can_frame(0x59EU, frame);
            build_osek_0x581(frame);            send_can_frame(0x581U, frame);
            build_c2_0x5b5(frame);              send_can_frame(0x5B5U, frame); // PSCM Alt Keepalive
            build_c2_nm_node(0x00U, frame);     send_can_frame(0x500U, frame); // PCM Keepalive
            build_c2_nm_node(0x16U, frame);     send_can_frame(0x516U, frame); // ABS Keepalive
            build_c2_nm_node(0x80U, frame);     send_can_frame(0x580U, frame); // BCM Keepalive
            build_c2_nm_node(0xA0U, frame);     send_can_frame(0x5A0U, frame); // TCU Keepalive
            build_c2_nm_node(0xB0U, frame);     send_can_frame(0x5B0U, frame); // PSCM Master Keepalive
            build_c2_nm_node(0xC4U, frame);     send_can_frame(0x5C4U, frame); // SODL NM Keepalive
            build_c2_nm_node(0xC5U, frame);     send_can_frame(0x5C5U, frame); // SODR NM Keepalive
            build_c2_nm_node(0xE0U, frame);     send_can_frame(0x5E0U, frame); // IPMA NM Keepalive
            build_c2_0x04c(g_sim, frame);       send_can_frame(0x04CU, frame);
            static uint8_t s_cnt_18a = 0;
            build_c2_0x18a(s_cnt_18a++, frame); send_can_frame(0x18AU, frame);
            build_c2_0x3a6(g_sim, frame);       send_can_frame(0x3A6U, frame);
            build_c2_0x3a7(g_sim, frame);       send_can_frame(0x3A7U, frame);
        }

        // 1000ms Tier (1 Hz): Chassis Drive Mode Sync
        if ((now - g_last_1000ms) >= 1000U) {
            g_last_1000ms = now;
            build_c2_0x41e(g_sim, frame);       send_can_frame(0x41EU, frame);
        }
    }

    // Yield 1ms to FreeRTOS scheduler so IDLE1 task feeds TWDT & Wi-Fi MAC services beacons
    delay(1);
}
