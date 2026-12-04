// The three ways to reach the vehicle, plus the built-in simulated car.
#pragma once
#include "../app/app.h"

bool link_connect(LinkKind kind, uint16_t kbps, char* detail, size_t cap);
void link_disconnect();
IUdsTransport* link_transport();
class BridgeClient;
BridgeClient* link_bridge();   // our dongle's bridge, or nullptr
bool link_bench_mode(bool on, bool set, bool* result, uint8_t* reason = nullptr, uint8_t* hits = nullptr);  // dongle bench-sim broadcast set/query
struct BridgeStatus;
bool link_dongle_status(BridgeStatus* st);             // dongle power + bus status (BR_STATUS)
struct BridgeBatt;
bool link_dongle_batt(uint8_t cmd, BridgeBatt* b);
int link_dongle_fota(uint8_t cmd, char* text, size_t cap);  // dongle self-update (BR_FOTA)
const char* link_dongle_fw();                          // dongle firmware "0.45" from HELLO
bool link_ble_info(char* peerAddr, size_t acap, int* rssi, int* mtu);
void link_ble_release();   // shut the Bluetooth stack down (before a firmware download; reboot follows)
bool link_wifi_in_use();
float link_elm_voltage();   // generic adapter: supply voltage on pin 16, or <0  // WiFi radio is busy talking to the dongle
