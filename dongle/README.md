# Forza C2 Dongle (OBD-II gateway)

Production firmware for the ESP32 OBD-II dongle that the
[Ford/Lincoln As-Built Tablet](../README.md) links to.

It is a classic ESP32 (`esp32doit-devkit-v1`, 4 MB, `min_spiffs` dual OTA slots)
that does two jobs on one 500 kbit/s CAN bus:

1. **UDS bridge** — runs ISO-TP locally and exposes "send this UDS request, get the
   response" to the tablet over **BLE** (`FAB-Dongle`, service `fab10001…`) or WiFi.
2. **Cluster bench** — drives a Ford C2 / CGEA digital cluster from racing-sim
   telemetry, with a web control panel.

## Vehicle-safe by default

The bench role broadcasts simulated vehicle frames; on a live car those collide with
real modules. All of that transmission is gated behind `g_bench_broadcast`, which
**defaults off and is not persisted** — so the dongle boots passive (UDS tester
requests only) on every power-up, including the moment it's plugged into a vehicle.
Enable bench broadcast deliberately per session:

- Web: the header mode pill, or `GET /api/benchmode?on=1` (`?on=0` to disable).
- Tablet: Settings → "Bench simulation broadcast" (sent over BLE).

## Second CAN bus (v0.38)

Only some modules are on OBD pins 6/14. To reach the rest, wire a Waveshare
SN65HVD230 CAN board to a second OBD pair:

| Waveshare pin | Dongle (ESP32 DOIT) |
|---|---|
| 3V3 | 3V3 |
| GND | GND |
| CTX | GPIO17 |
| CRX | GPIO16 |
| CANH / CANL | second OBD pair (CAN-H / CAN-L) |

Remove or open the board's 120 Ω terminator when connecting to a car; the vehicle bus is
already terminated. From v0.39 there is nothing to set: the dongle listens (listen-only, never transmits)
on the second pair, detects its speed, and turns bus 2 on by itself. The **BUS2** pill
shows `AUTO…` while listening and `500K · n` once found. Modules are routed automatically. (GPIO16/17 are free on a
WROOM board; on a WROVER they are used by PSRAM.)

## Optional OLED status screen (v0.40)

| OLED pin | Dongle (ESP32 DOIT) |
|---|---|
| VCC | 3V3 |
| GND | GND |
| SDA | GPIO21 (D21) |
| SCL | GPIO22 (D22) |

The board's white **Qwiic** connector is this same I2C port, so a Qwiic-to-Dupont cable
works too (black GND, red 3.3 V, blue SDA, yellow SCL). Any 0.96" 128x64 SSD1306 I2C module works, including the yellow/blue two-colour ones (the
top yellow band is the status bar). Nothing to configure; with no display connected the
dongle behaves exactly as before. For a 1.3" SH1106 panel, open `/api/oled?sh1106=1` once
and reboot.

## Supply voltage sensing (v0.42)

Bridge the **ADC D32** solder jumper (it links the board's voltage divider to GPIO32), then
open `/api/vsense?on=1` once. The ratio self-calibrates against the PCM's battery reading
the next time the dongle is in a running car. `/api/vsense` shows the raw ADC, ratio and
supply voltage.

## Build & flash

```bash
pio run                 # build (from this dongle/ folder)
pio run -t upload       # flash over USB
# or, from the repo root:
pio run -d dongle
```

CI publishes ready-to-flash images on version tags (see the root
[workflow](../.github/workflows/build.yml)):

- `forza_dongle_app_0x10000.bin` — FOTA upload (dongle web page), or USB app-only.
- `forza_dongle_update_0xe000.bin` — USB flash at `0xe000`; updates the app and keeps
  saved WiFi (NVS).
- `forza_dongle_full_0x0.bin` — full USB recovery at `0x0`; wipes WiFi (boots to AP).

> Use only on vehicles you own or are authorised to service. See the root README's
> [Safety](../README.md#safety) notes.
