# Ford / Lincoln As-Built Tablet

A standalone, touch-screen tool for reading, editing, backing up and writing
Ford and Lincoln module configuration — the per-vehicle **as-built** data that
FORScan and Ford's own IDS/FDRS tools work with — without a laptop, a
subscription, or an internet connection at the car.

It runs on a Waveshare ESP32-S3 7" touch tablet, talks to the vehicle through an
ESP32 OBD-II dongle, and carries the full CyanLabs as-built database on-device so
every bit position and feature name is looked up offline.

This repository holds **both firmwares**: the **tablet** (repo root) and the
**dongle** it links to ([`dongle/`](dongle/) — the Forza C2 gateway). CI builds
both on every push, so you never have to hand-build each revision — see
[Continuous builds](#continuous-builds-ci).

> Built by **The TinkerHaus** for right-to-repair tinkering on vehicles you own.
> Wrong as-built values can disable real safety systems — see [Safety](#safety).

---

## Contents

- [What it does](#what-it-does)
- [How it works](#how-it-works)
- [Hardware](#hardware)
- [Display pipeline](#display-pipeline-why-it-looks-clean)
- [Wireless updates (OTA)](#wireless-updates-ota)
- [Build & flash](#build--flash)
- [Using it](#using-it)
- [Safety](#safety)
- [The dongle (Forza C2 gateway)](#the-dongle-forza-c2-gateway)
- [Continuous builds (CI)](#continuous-builds-ci)
- [Themes](#themes)
- [microSD card](#microsd-card)
- [Versioning](#versioning)
- [Repository layout](#repository-layout)
- [Legal](#legal)

---

## What it does

- **Read a module's as-built** over OBD-II / UDS and show every block, with each
  bit mapped to its named feature from the on-device database.
- **Edit** a value by picking from a list of named options, or by editing the raw
  hex, with the FORScan line checksum recalculated for you.
- **Write** changed blocks back, read-back-verified, after an automatic backup.
- **Back up and restore** complete module configurations as FORScan-compatible
  `.abt` files, with Ford `.ab` (Motorcraft XML) import too.
- **Scan the vehicle** for which modules are present and their part numbers.
- **Decode a VIN** (typed, read from the car, or chosen by make/model/year/trim),
  optionally via the free NHTSA vPIC lookup over home WiFi.
- **Update its own firmware wirelessly** from any browser on the same network.
- Works with **nothing connected** via a built-in simulated vehicle (Demo), so
  the whole UI can be explored on the bench.

## How it works

The project is split into a **portable core** (no hardware dependencies) and thin
**platform layers**, so the same logic runs on the tablet, on the dongle, and in a
PC simulator used for testing.

1. **Transport** — an ISO-TP (ISO 15765-2) layer frames UDS requests over CAN.
   The tablet reaches the bus either through its own CAN transceiver wired to the
   OBD-II port, or through the ESP32 dongle as a UDS bridge.
2. **UDS** — the diagnostic layer handles session control, security access
   (service `0x27` seed/key, the same unlock FORScan/IDS use), and the read/write
   data-by-identifier services used for as-built.
3. **As-built model** — blocks are parsed into an editable model; feature
   definitions come from the compiled CyanLabs database (55 module databases,
   5,157 bit definitions) loaded from flash and the SD card into PSRAM.
4. **Checksums & files** — every line keeps a valid FORScan modulo-256 checksum,
   and backups serialize to byte-identical `.abt` so they interoperate with
   FORScan and survive round-trips.
5. **UI** — an LVGL 8.4 interface (portable) renders on the tablet's RGB panel and
   is driven by touch; the same UI code runs headless in the simulator.

## Hardware

- **Tablet:** Waveshare ESP32-S3-Touch-LCD-7 — ESP32-S3 (8 MB OPI PSRAM), **800×480**
  RGB IPS panel, capacitive touch, microSD, with an ADXL345 accelerometer for
  auto-rotate and sleep/wake.
- **Vehicle link:** an ESP32 OBD-II dongle (UDS bridge over WiFi or BLE), or the
  tablet's own CAN transceiver wired directly to the OBD-II port.

### Wiring — tablet direct to OBD-II

| Tablet CAN terminal | OBD-II pin | Bus |
| --- | --- | --- |
| CAN H | 6 | HS-CAN (500 kbit/s) |
| CAN L | 14 | HS-CAN |
| GND | 5 | signal ground |

For MS-CAN (125 kbit/s) on older non-gateway vehicles use pins 3 (H) / 11 (L) and
pick 125 kbit/s on the Link page. The vehicle bus is already terminated — move the
board's 120 Ω CAN terminator jumper to **NC** for in-vehicle use. GPIO19/20 are
shared between native USB and CAN; the firmware switches them to CAN at boot, so
**flash and monitor through the UART USB-C port**.

**ADXL345** sits on the I²C header (SDA = GPIO8, SCL = GPIO9); address 0x53/0x1D is
auto-detected. Orientation can be corrected with `ADXL_SWAP_XY` / `ADXL_INVERT_X`
/ `ADXL_INVERT_Y` in `src/tablet/board.h`.

## Display pipeline (why it looks clean)

The ESP32-S3 RGB panel is driven directly from PSRAM, and the precompiled Arduino
driver restarts the panel DMA on any framebuffer swap — which shows up as a visible
flash. This firmware uses a **single scanned framebuffer plus a separate off-screen
draw buffer**:

- LVGL renders each changed region into the off-screen buffer, then only that
  region is copied into the one framebuffer the panel continuously scans.
- There is **no buffer swap**, so the driver never restarts the DMA — **no flash**.
- LVGL never writes the buffer the panel is reading, so there is **no bottom-of-screen
  corruption** from a render-vs-scan race.
- The draw buffer is deliberately small so a large contiguous block of internal RAM
  stays free for the 24 KB as-built module structure and LVGL — avoiding low-memory
  panics.

Menus are **paged** (PREV / NEXT) rather than scrolled, which keeps the panel
static between taps and sidesteps scroll tearing entirely. Pixel clock is held at
14 MHz; higher clocks tear/corrupt on this panel.

## Wireless updates (OTA)

The tablet joins your home WiFi (set the SSID/password in Settings) and runs a
small web server. From any browser on the same network, open the tablet's IP and
upload a firmware `.bin`:

- `POST /do` — upload-and-flash. The panel is torn down first so flash writes
  aren't starved, and the upload is serviced tightly so transfers complete in a
  few seconds instead of stalling.
- `GET /stat` — reports the running build number, compile time, last reset reason,
  and memory, so you can **confirm which firmware is actually running**.
- A stalled upload is caught by a watchdog that restores the running image, so a
  dropped transfer never bricks the device; dual OTA slots mean a bad image falls
  back to the previous one.

Build the image with `pio run -e tablet` → `.pio/build/tablet/firmware.bin`.

## Build & flash

Install [PlatformIO](https://platformio.org/install), then from this folder:

```bash
# Tablet (Waveshare ESP32-S3-Touch-LCD-7)
pio run -e tablet              # build tablet firmware
pio run -e tablet -t upload    # flash tablet over USB (UART port)
pio run -e tablet -t uploadfs  # flash feature databases (data/db) to LittleFS

# Dongle (Forza C2 gateway, classic ESP32) — self-contained project in dongle/
pio run -d dongle              # build the dongle firmware
pio run -d dongle -t upload    # flash the dongle over USB
```

The tablet build targets 8 MB flash (`partitions_8mb.csv`: two OTA app slots + a
LittleFS database partition), so it fits both the N8R8 and N16R8 modules. The dongle
build targets a 4 MB classic ESP32 with `min_spiffs` (two OTA app slots for FOTA).
Both are pinned to Arduino-ESP32 3.2 (ESP-IDF 5.4) via pioarduino and NimBLE; the
tablet also uses LVGL 8.4.

> There is also an earlier clean-room dongle reimplementation under `src/dongle/`
> (the `dongle` env in the root `platformio.ini`), kept for reference. The
> **production dongle firmware is `dongle/`** — that's what ships on the hardware.

A PC simulator builds the portable core and UI for fast iteration and tests:

```bash
sim/run_sim.sh          # interactive UI simulator
sim/run_tests.sh        # ISO-TP / UDS / as-built round-trip tests
```

## Using it

1. **Link** — pick a connection (dongle over WiFi/BLE, direct CAN, or Demo) and
   Connect.
2. **Vehicle** — Read VIN from the car, type one (check digit validated), or choose
   make/model/year/trim.
3. **Modules** — Scan lists which modules answer and their part numbers (paged).
4. **As-Built** — Read loads every block; pick a line to see its named features from
   the selected database, change a value or edit hex, then Write. Changed lines are
   highlighted and listed for confirmation first.

## Safety

- Before the first write to a module, its original data is saved to
  `/backup/<VIN>_<module>_orig_NNN.abt`. **If the backup fails, nothing is written.**
- Only changed blocks are written, and each is read back and compared.
- Airbag (RCM), ABS, steering (PSCM/SCCM), cruise and powertrain modules are
  **read-only unless Expert mode is on** — and Expert mode switches itself off at
  every restart.
- The screen never sleeps while a job is running.
- Restore loads a backup as *pending* edits so you review before writing.

Use only on vehicles you own or are authorised to service. Wrong as-built values
can disable airbags, ABS and lighting.

## The dongle (Forza C2 gateway)

The dongle ([`dongle/`](dongle/)) is a classic ESP32 that plugs into the OBD-II
port and does two jobs on one 500 kbit/s CAN bus:

1. **UDS bridge** for the tablet. The dongle runs ISO-TP locally (flow-control
   timing is too tight to do over a wireless link) and exposes a simple "send this
   UDS request, give me the response" frame protocol to the tablet over **BLE** or
   WiFi. This is what the tablet drives for every as-built read/write in the car.
2. **Cluster bench** — drives a Ford digital instrument cluster on the bench from
   racing-sim telemetry, with its own web control panel.

### Vehicle-safe by default (important)

The bench role *broadcasts* a full suite of simulated vehicle frames (network
keepalives, park-interlock, EPB, gateway/BCM frames, powertrain, lighting…) to make
a loose cluster come alive. On a **live vehicle** those frames collide with the real
modules and trigger them — so the firmware gates all of it behind a mode flag:

- **Vehicle-safe (passive)** — the power-on default, **not persisted**, so the
  dongle comes up passive on *every* boot, including the moment you plug it into the
  car. It transmits **nothing** except the UDS tester requests the tablet asks for
  (exactly how FORScan behaves). `/api/status` shows `bench_broadcast:false` and
  `can_tx` stays at 0 when idle.
- **Bench sim (broadcast)** — enabled deliberately per session for bench cluster
  work. Enabling it on the web page asks for confirmation first.

The guard is a single choke-point: no simulation frame can reach the bus unless
bench mode is on, so plugging into a car can't repeat the park-brake/interior-light
incident that prompted this design.

### Switching modes (two one-touch toggles)

- **Dongle web page** — a mode pill in the header: green **VEHICLE-SAFE** ↔ red
  **BENCH SIM**. Also `GET /api/benchmode?on=1` / `?on=0`.
- **Tablet → Settings → "Bench simulation broadcast"** — drives the dongle over the
  BLE bridge (`BR_MODE`), so you can flip modes from the tablet even in the car with
  no laptop. The tablet reads the dongle's current mode on connect so the switch
  reflects reality.

### Auto-link

With the dongle and tablet both powered, they **auto-link over BLE** with no manual
pairing — the tablet advertises for and connects to the dongle (`FAB-Dongle`,
service `fab10001…`) automatically whenever it's in range. WiFi and BLE coexist on
the dongle's single radio (BT-classic memory released + WiFi modem-sleep), so it can
hold home-LAN WiFi for FOTA while the BLE link is live.

### Updating the dongle

- **FOTA** — the dongle's own web page has an "Upload & Flash OTA" box; upload
  `forza_dongle_app_0x10000.bin`. Writes the standby OTA slot and reboots into it.
- **USB (esptool / esptool-js)** — classic ESP32, bootloader at `0x1000`:
  - `forza_dongle_update_0xe000.bin` at **`0xe000`** — updates the app **and** points
    the boot-selector at it, keeping NVS (saved WiFi). Reliable, no re-setup.
  - `forza_dongle_full_0x0.bin` at **`0x0`** — full recovery image; wipes NVS, so the
    dongle boots to its own AP (`Forza-C2-Cluster` / `192.168.4.1`).

All of these are produced automatically by CI — see below.

**Supported clusters:** C2 (2020+ FNV 12.3", ROM-verified frames) and CGEA
(2013–2020 Fusion/MKZ/Edge and the Mondeo/MKZ "10849" retrofit units, DBC-derived).
**Telemetry sources:** Forza, BeamNG.drive (OutGauge), Project CARS 2 / AMS2, and a
zero-jitter USB-serial bridge. The bench panel also exposes ignition/needle-sweep,
telltales, live gauges, CAN health, a raw UDS console, as-built read/write, and
**odometer read/write** (for legitimate mileage-matching on a cluster swap — the
cluster firmware accepts increases only).

## Continuous builds (CI)

[`.github/workflows/build.yml`](.github/workflows/build.yml) builds **both**
firmwares on every push to `main` (and on PRs and manual runs), so a revision never
depends on remembering to build locally:

- Runs the portable core unit tests.
- Builds the **tablet** (`pio run -e tablet`) and the **dongle** (`pio run -d dongle`).
- Assembles ready-to-flash images for each device — the OTA app bin, the full USB
  recovery image (`…_full_0x0.bin`), and the WiFi/settings-preserving USB image
  (`…_update_0xe000.bin`) — and uploads them as build artifacts on every run.
- On a version tag (`vX.Y.Z`) it publishes a **GitHub Release** with all of those
  images attached and auto-generated notes.

So: push to build-and-check; tag to cut a release with downloadable firmware.

## Themes

Settings → Display → Theme shows every theme as a live preview card: Workshop
Gold Light/Dark (defaults), McLaren Papaya, Ford Performance Blue / Grabber Light,
BMW M Sport / M Light, and Carbon. Colour palettes only — no badges or logos. New
palettes are a few lines in `kThemes[]` (`src/ui/ui_core.cpp`) or loadable from
`/themes/*.json` on the SD card.

## microSD card

Mounted at boot, optional. Used for: mirroring every backup to `/asbuilt/`
(FORScan-compatible) and offering `.abt` / Ford `.ab` files there for Restore;
merging extra `.fabdb` databases dropped in `/db/`; and loading `/themes/*.json`.
SD access only happens at boot and on explicit save/restore, to avoid disturbing
the RGB panel.

## Versioning

- The firmware carries an incremental build number, **`FW_BUILD`** in
  `src/app/app.h` — shown on the boot splash (top-right), in Settings → About, and
  in `/stat`. **Bump it by 1 on every flash** so the running image is always
  identifiable at a glance.
- Git tags (`vMAJOR.MINOR.PATCH`) mark released milestones; `v1.0.0` is the
  known-good master base (build 1004). See [`CHANGELOG.md`](CHANGELOG.md).

## Repository layout

```
TABLET (repo root)
  lib/fab_core/     portable core: ISO-TP, UDS, as-built model, VIN, catalogue, database, bridge
  lib/fab_cluster/  cluster bench: C2 + CGEA encoders, sim telemetry, driver, seed/key
  lib/fab_sim/      simulated vehicle (Demo link and tests)
  src/app/          application state and vehicle jobs (portable)
  src/ui/           LVGL 8.4 interface (portable)
  src/tablet/       Waveshare board: display, touch, ADXL345, CAN, WiFi, BLE, SD, OTA, boot
  src/dongle/       clean-room dongle reimplementation (reference; the `dongle` env)
  src/esp_common/   shared CAN driver wrapper
  sim/              PC simulator and unit tests
  tools/            database converter (build_fabdb.py)
  data/db/          feature databases (tablet filesystem image)
  partitions_8mb.csv, platformio.ini

DONGLE (dongle/)      production Forza C2 gateway firmware — flashed on the hardware
  src/main.cpp        gateway + UDS/ISO-TP bridge + BLE + cluster sim (vehicle-safe gated)
  include/            C2/CGEA encoders, Forza packet, Ford CAN bitpack, web GUI
  platformio.ini      classic ESP32 (esp32doit-devkit-v1), min_spiffs (dual OTA slots)

.github/workflows/build.yml   CI: builds both firmwares, publishes release images
```

## Legal

For use on vehicles you own or are authorised to service. The CyanLabs as-built
database is compiled by CyanLabs and its community and is included for personal
use on your own device — do not redistribute it. Theme palettes reference marque
colour languages only; no trademarks, badges or logos are reproduced.
Misrepresenting a vehicle's mileage is illegal — the odometer tools are for bench
testing and legitimate mileage-matching only.
