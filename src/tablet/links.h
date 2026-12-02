// The three ways to reach the vehicle, plus the built-in simulated car.
#pragma once
#include "../app/app.h"

bool link_connect(LinkKind kind, uint16_t kbps, char* detail, size_t cap);
void link_disconnect();
IUdsTransport* link_transport();
bool link_bench_mode(bool on, bool set, bool* result);  // dongle bench-sim broadcast set/query
struct BridgeStatus;
bool link_dongle_status(BridgeStatus* st);             // dongle power + bus status (BR_STATUS)
bool link_wifi_in_use();  // WiFi radio is busy talking to the dongle
