# The FAB Dongle — Hardware & Firmware Reference

The dongle is the car-side half of the toolkit: a classic ESP32 that lives in the
OBD-II port, bridges the tablet / portable / phone to the vehicle bus, and doubles as
a benchtop cluster driver and a standalone CAN/LIN data recorder.

This document is the deep reference for the dongle itself. For the whole system (the
tablet, portable, phone app and the shared engine) see the [main README](../README.md).

- [Roles](#roles)
- [Hardware](#hardware)
  - [Pin map](#pin-map)
  - [Peripherals](#peripherals)
- [The shared record store (`fab_store`)](#the-shared-record-store-fab_store)
- [Data-logging features](#data-logging-features)
- [HTTP API](#http-api)
- [Safety model](#safety-model)
- [Firmware recovery](#firmware-recovery)
- [Memory & performance](#memory--performance)
- [Reverse engineering & sources](#reverse-engineering--sources)
- [Version history](#version-history)

---

## Roles

The dongle does three jobs, all vehicle-safe by default:

- **UDS bridge** — runs ISO-TP + UDS locally (flow-control timing is too tight for a
  wireless hop) and exposes a small framed protocol over **Bluetooth LE**
  (service `fab10001-…`). One of the tablet / portable / phone connects at a time; the
  HELLO says which, so the OLED can show `FAB TABLET` / `FAB PORTABLE` / `FAB PHONE`.
- **Cluster bench** — drives a Ford digital cluster from racing-sim telemetry (Forza,
  BeamNG, Project CARS 2 / AMS2) with its own web panel. **Gated behind a bench-mode
  flag that is off at every boot** so it can never disturb a live bus.
- **Data recorder** — dual-CAN sniffer, LIN sniffer, motion/tilt sensor and a microSD
  card, writing a portable JSON-lines record format (see [`fab_store`](#the-shared-record-store-fab_store)).

---

## Hardware

| | |
| --- | --- |
| MCU | ESP32-D0WD-V3 (ESP32-WROOM-32D module, 4 MB flash) |
| CAN shield | **MrDIY dual-CAN OBD-II shield** (two TJA1050-class transceivers) |
| Display | SSD1306 128×64 OLED (I²C `0x3C`) |
| Motion | **ADXL345** 3-axis accelerometer (I²C `0x53`) |
| Storage | microSD over dedicated SPI |
| LIN | **NXP TJA1020** LIN transceiver (`LINTTL3` module), always-awake |
| Inputs | programmable push-button + programmable status LED |
| Power sense | OBD-II pin-16 supply voltage divider |

### Pin map

GPIO assignments are fixed by the MrDIY shield; everything else was placed around it.

| Function | GPIO | Notes |
| --- | --- | --- |
| CAN&nbsp;1 TX / RX | 5 / 4 | Primary bus (OBD-II HS-CAN) |
| CAN&nbsp;2 TX / RX | 17 / 16 | Second bus (auto-detect / gateway) |
| CAN loopback enable | 33 | Held low (active-high), shield control |
| Status LED | 26 | Shield LED |
| Programmable LED | 27 | User LED (patterns: heartbeat, blink, motion, done) |
| Programmable button | 25 | Short / long press, scriptable |
| Supply-voltage sense | 32 | ADC, OBD-II pin 16 divider |
| I²C (OLED + ADXL345) | 21 / 22 | SDA / SCL, shared bus |
| microSD SPI | SCK 18 · MISO 19 · MOSI 23 · CS 13 | CS moved to 13 — the shield claims 25/27/26/32/5/4/22/21 |
| LIN UART1 TX / RX | 15 / 14 | TJA1020; RX held with `INPUT_PULLUP` |
| Boot/strap, input-only | 0 (page btn) · 36 / 39 (free) | 12 left unused (strapping) |

> The MrDIY shield occupies `GND, D27, D26, D25, D32, D5, D4, D22, D21, 3V3`. The SD
> chip-select had to move off 25 to **GPIO 13**, and the ADXL interrupt line off 33
> (used as CAN loopback) to a spare input-only pin — both verified against the shield's
> published pinout rather than assumed.

### Peripherals

- **microSD** (`periph_sd`) — dedicated VSPI bus, no sharing. Backs `fab_store`; also
  supports a one-open bulk block append (`sdp_append_block`) so the black-box can dump
  hundreds of frames in a single FAT update instead of one per line.
- **ADXL345** (`periph_adxl`) — polled at ~50 Hz. Provides:
  - vector magnitude and an AC "motion level" (EMA) used by the bench-sim motion
    interlock and the tamper log;
  - **single-point offset calibration** written to the chip's offset registers and
    persisted to NVS (`fab_adxl`), so it reads 1.00 g at rest in any orientation;
  - the chip's **hardware double-tap engine**, read over I²C from `INT_SOURCE` (no
    interrupt pin needed) to toggle the autolog session.
- **Button + LED** (`periph_button`) — short/long press with a small **action-script
  parser**. Sections `[short]` / `[long]` run ops (`led`, `wait`, `mark`, `uds`,
  `reset`, `sim`, `capture`, `lin`); privileged (vehicle-writing) ops are stripped from
  the short-press section.
- **LIN** (`periph_lin`) — master TX/RX + a timing-based sniffer on UART1 via the
  TJA1020. The transceiver's `NSLP` is hardwired high (always awake). Only
  checksum-valid frames are logged, so a floating bus can't flood the log.

---

## The shared record store (`fab_store`)

[`lib/fab_store`](../lib/fab_store) is a tiny, backend-agnostic record library shared by
**every** device (tablet, portable, dongle, simulator). It exists so a capture made on
one device reads identically on another.

- **One format.** Every record is a single JSON line:
  `{"t":<epoch>,"dev":"<device>","v":<schema>,…fields}`, stored at
  `/fab/<collection>.jsonl`. A frozen `FAB_SCHEMA_VER` guards compatibility.
- **Backend abstraction.** The store is wired to a platform via function pointers
  (`append` / `read` / `exists` / `clock`); the dongle registers its microSD backend and
  an NTP-aware clock at boot.
- **Structured events.** `fab_log(level, tag, msg)` writes escaped events to the
  `events` collection; `fab_append(coll, fields)` writes a typed record to any
  collection.
- **Portable.** No Arduino or platform headers — it compiles into the host test suite
  and is covered by `sim/tests/test_fab_store.cpp` (schema wrap, escaping, round-trip
  read, no-backend safety).

Collections the dongle writes: `events`, `lin`, `motion`, `blackbox`,
`autolog_can`, `autolog_perf`.

---

## Data-logging features

All logging is **listen-only** and writes to `fab_store` on the SD card.

- **Black-box recorder** — a rolling RAM ring of recent CAN frames, dumped to
  `blackbox` with pre-roll + a ~2 s post-roll on a trigger: a hard motion spike
  (impact/pothole), a manual `/api/blackbox?trig=1`, or the button. The ring is
  heap-allocated on first use.
- **Tamper / transport log** — the ADXL motion rising-edge logs a timestamped event to
  `motion` while parked, so you can see if the car was moved or towed.
- **SD frame replay** — `/api/replay` plays a recorded collection back onto the bus.
  Every frame routes through the normal send path, which is **bench-only and suppresses
  any ID a live node already transmits**, so replay is safe by construction and requires
  bench broadcast to be explicitly enabled first.
- **Time beacon** — `/api/time` serves the dongle's NTP-synced epoch so the rest of the
  fleet can stamp their own records on one clock.
- **Double-tap autolog** — physically double-tap the dongle to toggle a full session:
  every CAN frame streamed to `autolog_can`, plus a 1 Hz all-sensor snapshot
  (bus state, TX/RX/error counters, g-force, supply volts, LIN frames, free heap,
  uptime) to `autolog_perf`. The programmable LED fast-blinks while recording.
  Mirrored by `/api/autolog?go=1|stop=1`.

---

## HTTP API

The dongle serves a web UI and a JSON API on port 80 (STA mode at its DHCP address, or
`192.168.4.1` in AP mode). Selected endpoints:

| Endpoint | Purpose |
| --- | --- |
| `/` | Full web control panel (streamed in chunks for low-heap reliability) |
| `/api/status` | Live state: version, WiFi, CAN, sensors, `store`, `ble`, `heap` |
| `/api/store?c=<collection>` | Read a `fab_store` collection back as ndjson |
| `/api/blackbox?trig=1&on=0/1&spike=<g>` | Trigger / arm / tune the black-box |
| `/api/autolog?go=1&stop=1` | Start / stop the autolog session |
| `/api/replay?file=<coll>&go=1&stop=1` | Replay a collection onto the bus (bench-gated) |
| `/api/time` | NTP epoch beacon |
| `/api/ble?on=0/1` | Bring the BLE bridge up / down (reclaims ~25 KB heap), persisted |
| `/api/adxl?cal=1` | Read accel / calibrate offsets (saved to NVS) |
| `/api/benchmode?on=1` | Enable the (confirmation-gated) bench simulation |
| `/api/uds`, `/api/dtcscan`, `/api/dtcclear`, `/api/capture` | Diagnostics |
| `/api/wifi` | WiFi settings (also recoverable over serial — see below) |

---

## Safety model

The dongle is **vehicle-safe (passive) at every boot** — it transmits nothing but the
diagnostic requests asked of it. Simulation / replay output is gated by a single flag
(`bench_broadcast`, default off) and defended three ways:

1. **Per-frame guard.** The send path refuses any non-UDS frame unless bench broadcast
   is on, and refuses any ID another node is already transmitting (no dual-transmit).
2. **Vehicle-proof auto-disable.** If enough distinct live powertrain/chassis IDs appear
   while broadcasting, the dongle concludes it's on a real moving car and shuts the
   broadcast off.
3. **Motion interlock.** Sustained real motion from the ADXL also disables bench
   broadcast immediately.

---

## Firmware recovery

The dongle is USB-flashed (its WiFi OTA is unreliable under heap pressure). Flash sets
are per-version folders with a `FLASH_DONGLE_vX.XX.bat` (esptool, offsets
`0x1000 / 0x8000 / 0xe000 / 0x10000`, `--chip esp32 --flash_mode dio --flash_freq 40m`).

Two ways to restore WiFi if you're ever locked out:

- **Serial (most reliable).** At 115200 in any serial terminal, ASCII commands behind a
  `$` prefix (they coexist with the binary telemetry stream, which starts `0x55 0xAA`):
  - `$SSID=YourNetwork`
  - `$PASS=YourPassword`
  - `$GO` — saves STA mode + credentials to NVS and reboots
  - `$SHOW` — prints current mode / SSID / IP
  The password is typed locally and only travels down the USB wire.
- **AP portal.** When the station connect fails, the dongle falls back to its own access
  point `Forza-C2-Cluster` / `192.168.4.1`. In AP mode **Bluetooth is held off** so the
  SoftAP, DHCP and web portal get the full heap (with BLE on, a client associating could
  exhaust the ~12 KB free and freeze the dongle).

---

## Memory & performance

Running WiFi + BLE + the web server + peripherals on a single ESP32 is heap-tight:

- NimBLE costs ~25 KB; free heap in normal STA operation with BLE up is ~10–12 KB.
- The 121 KB web UI is served from PROGMEM **in chunks** so a large send never needs a
  large allocation.
- Feature buffers (black-box ring, replay window, autolog staging) are **heap-allocated
  on first use, never reserved in BSS** — a static reservation once starved the heap
  NimBLE needs and hung BLE init at boot.
- `/api/ble?on=0` hands ~25 KB back for a heavy web-only logging session; `?on=1`
  restores the tablet bridge. Normal CPU runs at the full 240 MHz (80 MHz only in the
  low-power sleep path); `WIFI_PS_MIN_MODEM` is required for WiFi+BLE radio coexistence.

---

## Reverse engineering & sources

Work that made the above possible, and where it came from:

- **Ford module / CAN-ID map & as-built definitions** — the CyanLabs community databases
  (55 modules, 5,157 bitmask definitions) and the project's offline
  [as-built database reference](ford_retrofit_compendium.md). Each as-built block maps to
  a UDS data identifier (`0xDE00 + block − 1`); lines carry valid FORScan modulo-256
  checksums and round-trip byte-for-byte with FORScan `.abt` backups.
- **Aftermarket TPMS sensor** — decoded empirically from captured transmissions
  (no public spec). 8-byte FSK/Manchester frame:
  `9F · ID[24] · temp · pressure(coarse) · FA · checksum`, where
  `checksum = (Σ bytes[0..6] + 6) & 0xFF` and pressure ≈ `4.1 × byte5 − 754` psi
  (~4 psi/count). Implemented as `TpmsProto::Aftm9F` in
  [`lib/fab_core/src/tpms_decode.cpp`](../lib/fab_core/src/tpms_decode.cpp) and
  host-tested.
- **MrDIY dual-CAN shield** — pin assignments taken from the shield's published pinout
  (which drove the SD-CS and ADXL-INT relocations above), not guessed.
- **NXP TJA1020 (LIN)** — datasheet behaviour of the `NSLP` pin (internal pull-down →
  floating = sleep) confirmed the always-awake hardwiring to 3V3.
- **ADXL345** — datasheet register map for the offset registers (15.6 mg/LSB) and the
  tap engine (`THRESH_TAP`, `DUR`, `LATENT`, `WINDOW`, `TAP_AXES`, `INT_SOURCE`).
- **Battery gauge cross-check** — the BQ27220 state-of-charge is trusted only when it
  agrees with a voltage-curve estimate, otherwise the voltage reading wins.

---

## Version history

Dongle firmware is versioned independently (`FIRMWARE_VERSION` in
[`dongle/src/main.cpp`](../dongle/src/main.cpp)); the full per-build log is in
[`CHANGELOG.md`](../CHANGELOG.md).

| Version | Highlights |
| --- | --- |
| v1.08–v1.12 | microSD, ADXL345 (+ offset calibration), programmable button/LED with action scripts, LIN transceiver |
| v1.13 | `fab_store` universal JSON-lines record store; migrated boot/LIN/button logging onto it |
| v1.14 | Black-box recorder, tamper log, SD frame replay, time beacon, double-tap autolog |
| v1.16 | Fixed a boot hang — feature buffers moved out of BSS so NimBLE init gets its heap |
| v1.18 | Web UI served in chunks so the 121 KB page loads under low heap |
| v1.19–v1.20 | `/api/ble` on-demand toggle + live `heap`/`ble` in status |
| v1.21 | BLE held off in AP mode (portal no longer freezes); serial WiFi recovery (`$SSID`/`$PASS`/`$GO`) |
