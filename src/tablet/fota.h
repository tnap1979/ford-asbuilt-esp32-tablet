// Tablet firmware-over-the-air update: brings up a WiFi hotspot with a browser
// upload page (Update.h), shows progress on the LCD, and reboots when done.
#pragma once
void fota_start();   // blocks, running its own UI loop, until reboot or cancel
