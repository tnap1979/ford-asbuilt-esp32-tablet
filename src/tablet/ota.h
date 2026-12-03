// Persistent over-the-air update over the tablet's own (station) WiFi connection.
// Once the tablet joins the saved network, a small web server runs in the background
// so a firmware .bin can be uploaded from any browser on the same network, any time
// -- no hotspot mode, no USB. (fota.cpp still provides the manual hotspot fallback.)
#pragma once
#include <stdint.h>

void ota_begin_wifi();          // start connecting to the saved WiFi (non-blocking)
void ota_loop();                // call every loop: drives the connect + serves uploads
bool ota_wifi_connected();      // joined the network
const char* ota_ip();           // the tablet's IP once connected, else ""
const char* ota_status();       // short human status line for Settings ("", "Connecting...", errors)
bool ota_flashing();            // true once a firmware upload has begun (panel is down)

// WiFi setup hotspot + captive portal (no keyboard needed): "FAB-Pocket-XXXX", password
// "fordasbuilt"; the page lists networks and saves the chosen one.
void ota_setup_ap_start();
bool ota_setup_ap_active();
const char* ota_setup_ap_ssid();
const char* ota_setup_ap_pass();
const char* ota_last_wifi_error();   // human reason the last join attempt failed, "" if none
