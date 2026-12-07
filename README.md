# Ford / Lincoln As-Built Programmer

A FORScan-style toolkit for reading, editing, backing up and writing Ford and Lincoln
module configuration (the per-vehicle **as-built** data), without a laptop, a
subscription or an internet connection at the car.

It is one engine that runs on four devices:

| Device | Hardware | What it's for |
| --- | --- | --- |
| **Tablet** | Waveshare ESP32-S3-Touch-LCD-7 (800×480 touch) | The full workshop tool on a big screen |
| **Portable** | LilyGO T-Embed CC1101 (320×170, rotary knob, 21700 battery) | The same tool in your pocket, driven by the knob |
| **Phone app** | Android 12+ | The same tool on your phone |
| **Dongle** | ESP32 + CAN transceiver in the OBD-II port | The link to the car for all three (Bluetooth bridge), plus a cluster bench |

The tablet, portable and phone all run the **same C++ engine** (`lib/fab_core` +
`src/app`). The as-built logic, Auto-Fix recipes, factory restore and reports behave
identically everywhere, and they are covered by the same host tests: 26,000+ core
checks, the Auto-Fix suite and the TPMS decoder suite.

Built by **The TinkerHaus** for right-to-repair work on vehicles you own.
Wrong as-built values can disable real safety systems; see [Safety](#safety).

---

## Contents

- [Features](#features)
- [Downloads](#downloads)
- [Installing](#installing): [tablet](#tablet) · [portable](#portable) · [phone app](#phone-app) · [dongle](#dongle)
- [Updates](#updates)
- [Using it](#using-it)
- [Safety](#safety)
- [The dongle](#the-dongle) · [full dongle reference →](docs/dongle.md)
- [How it works](#how-it-works)
- [Reverse engineering & sources](#reverse-engineering--sources)
- [Building from source](#building-from-source)
- [CI and releases](#ci-and-releases)
- [Repository layout](#repository-layout)
- [Versioning](#versioning)
- [Legal](#legal)

---

## Features

| | Tablet | Portable | Phone |
| --- | :---: | :---: | :---: |
| Connect to the dongle over Bluetooth (auto-connect) | ✓ | ✓ | ✓ |
| **Generic OBD adapters** (ELM327 / OBDLink / vLinker style): Bluetooth LE and WiFi on all three, classic Bluetooth on the phone | ✓ | ✓ | ✓ |
| Read VIN and decode it offline | ✓ | ✓ | ✓ |
| Online VIN lookup (NHTSA) | ✓ | | ✓ |
| Module scan with software/hardware part numbers | ✓ | ✓ | ✓ |
| **As-built editor**: read every block, change settings by name (CyanLabs databases, 55 modules / 5,157 definitions), edit raw lines, checksums handled | ✓ | ✓ | ✓ |
| Automatic backup before every write, read-back verify, FORScan-compatible `.abt` files | ✓ | ✓ | ✓ |
| Load `.abt` backups or Ford `.ab` (Motorcraft XML) files as pending edits | ✓ | | ✓ |
| Fault codes: scan all modules, decode, clear (all or one module), history log | ✓ | ✓ | ✓ |
| **Auto-Fix**: one-button recipes (e.g. parking sensors: beeps + display) | ✓ | ✓ | ✓ |
| **TPMS on/off** toggle for wheels without sensors (BCM + cluster + SYNC, remembers your values) | ✓ | ✓ | ✓ |
| Tire pressures read from the body module (BCM 726) | ✓ | ✓ | ✓ |
| **Factory restore**: every module back to factory, only when car VIN = file VIN = app VIN | ✓ | ✓ | ✓ |
| Factory comparison: every line that differs from factory, explained, revert per line | ✓ | ✓ | ✓ |
| Health report: modules, codes, backups, odometer agreement, battery | ✓ | ✓ | ✓ |
| Odometer read; program a replacement cluster (increases only) | ✓ | ✓ | ✓ |
| Live gauges (boost, RPM, temps, timing, voltage) | ✓ | ✓ | ✓ |
| CSV recording of live gauges | ✓ | | ✓ |
| Performance timer (0-60 mph, 0-100 km/h, 1/4 mile) | ✓ | | ✓ |
| Battery tests via the dongle (crank, charging, overnight drain) | ✓ | ✓ | ✓ |
| Module swap assistant | ✓ | | ✓ |
| PATS / immobilizer info (read only) | ✓ | | ✓ |
| Dongle firmware update | ✓ | ✓ | ✓ |
| Dongle bench / vehicle-safe mode switch | ✓ | | ✓ |
| **TPMS sensor radio** (CC1101, 315 / 433.92 MHz, experimental) | | ✓ | |
| Web dashboard on your home network | ✓ | ✓ | |
| Self-updating from GitHub | ✓ | ✓ | ✓ |
| Diagnostic log + crash records with backtrace | ✓ | ✓ | ✓ |
| Built-in demo car (try everything with no vehicle) | ✓ | ✓ | ✓ |
| **Car controls**: steering-wheel, volume, phone, cluster-menu and climate buttons on screen, learned from your own car (needs the FAB dongle v1.03+) | ✓ | ✓ | ✓ |

The portable doesn't have the as-built editor yet: the knob UI shows each module's part
numbers and fault codes, and it makes its automatic backups through Auto-Fix, factory
restore and the health report. For editing individual settings, use the tablet or the phone.

## Downloads

**Latest builds** (updated on every push to `main`; this is what the devices update from):
- Manifest: <https://raw.githubusercontent.com/tnap1979/ford-asbuilt-esp32-tablet/fw-latest/manifest.txt>
- Phone app: <https://raw.githubusercontent.com/tnap1979/ford-asbuilt-esp32-tablet/fw-latest/fab_phone.apk>

**Releases**: [github.com/tnap1979/ford-asbuilt-esp32-tablet/releases](https://github.com/tnap1979/ford-asbuilt-esp32-tablet/releases).
Every release carries the APK and every device's images:

## Generic adapters

Don't have the FAB dongle with you? Pick **Generic OBD adapter** on the Link page (tablet), the home screen (portable) or the Car tab (phone). Cheap ELM327 clones, OBDLink and vLinker style adapters work for reading, as-built edits with backup and verify, fault codes and the other tools. WiFi adapters default to 192.168.0.10 port 35000 (changeable). Things that need the dongle itself (battery tests, bench mode, Car controls) say so. J2534 pass-thru boxes like the Autel MaxiVCI V200 speak a different protocol and aren't supported yet.

## Car controls

Tools → Car controls puts the car's comfort buttons on screen. Each car's button messages are different (your Explorer/MKZ-style cluster doesn't use the Escape C2 frames), so the app learns them from your car: tap Learn, keep hands off for 2 seconds, then press the real button 3 times. The FAB dongle records which bits changed and the app saves them per VIN. Turn emulation on and tap a button to send it. Only comfort controls are offered; nothing that steers, brakes or drives. Emulation switches off every time the dongle reconnects.

| --- | --- | --- |
| `fab_phone.apk` | Phone | Install on Android 12+ |
| `fab_tablet_app_0x10000.bin` | Tablet | Wireless update (tablet web page) or USB at `0x10000` |
| `fab_tablet_update_0xe000.bin` | Tablet | USB at `0xe000`: updates the app, keeps WiFi/settings |
| `fab_tablet_full_0x0.bin` | Tablet | Full USB recovery at `0x0` (wipes settings) |
| `fab_tablet_databases_0x530000.bin` | Tablet | Feature databases, USB at `0x530000` |
| `fab_embed_app_0x10000.bin` | Portable | Wireless update or USB at `0x10000` |
| `fab_embed_update_0xe000.bin` | Portable | USB at `0xe000`: updates the app, keeps WiFi/settings |
| `fab_embed_full_0x0.bin` | Portable | Full USB recovery at `0x0` |
| `fab_portable_databases_0x530000.bin` | Portable | Feature databases, USB at `0x530000` |
| `forza_dongle_app_0x10000.bin` | Dongle | Wireless update (dongle web page) or USB at `0x10000` |
| `forza_dongle_update_0xe000.bin` | Dongle | USB at `0xe000`: updates the app, keeps WiFi |
| `forza_dongle_full_0x0.bin` | Dongle | Full USB recovery at `0x0` |

## Installing

USB flashing uses [esptool](https://github.com/espressif/esptool) (or the browser-based
[ESP Web Tool / esptool-js](https://espressif.github.io/esptool-js/)). esptool finds the
COM port by itself.

### Tablet

```
esptool --chip esp32s3 write_flash 0x0 fab_tablet_full_0x0.bin 0x530000 fab_tablet_databases_0x530000.bin
```
Use the **UART USB-C port** (GPIO19/20 are switched to CAN at boot). Afterwards it updates itself over WiFi.

### Portable

```
esptool --chip esp32s3 write_flash 0x0 fab_embed_full_0x0.bin 0x530000 fab_portable_databases_0x530000.bin
```
If it won't connect, hold the knob button while plugging in USB. First boot with no WiFi
saved opens a setup hotspot **`FAB-Pocket-XXXX`** (password `fordasbuilt`). Scan the QR code
on screen, or join it and open `http://192.168.4.1/setup`, then pick your home network.

### Phone app

1. Download `fab_phone.apk` on the phone (link above) and tap it.
2. Allow "Install unknown apps" for your browser or file manager when asked.
   **Samsung**: also turn off *Settings → Security and privacy → Auto Blocker* while installing.
3. Open the app and allow **Nearby devices** (Bluetooth). Location is never used.

Files the app makes (backups, reports, logs, factory `.ab` files) live in
`Android/data/com.tinkerhaus.fab/files`. You can see them from a PC over USB, and share them
from *Tools → Reports & files*.

### Dongle

```
esptool --chip esp32 write_flash 0xe000 forza_dongle_update_0xe000.bin
```
(Or `0x0 forza_dongle_full_0x0.bin` for a full recovery, which boots it to its own AP
`Forza-C2-Cluster` / `192.168.4.1`.)

## Updates

All devices update from the `fw-latest` branch, which CI rewrites on every push to `main`.
Its `manifest.txt` lists each device's latest build, size, MD5 and a commit-pinned download URL.

- **Tablet / portable**: check about 90 s after boot and then every 20 min, when on WiFi, idle and
  not connected to a car. The download goes to memory with the screen off, is MD5-verified,
  flashed, and the device reboots. *Settings → Firmware updates* checks now.
- **Phone app**: *Settings → Check for app update → Install*. Releases are signed with one
  permanent key, so every update installs over the previous version.
- **Dongle**: from the tablet, portable or phone (*Firmware → Update dongle*), or its own web page.
  Disconnect the Bluetooth link first; the app does this for you.
- **Web upload**: tablet and portable also accept a `.bin` uploaded from a browser at their IP address.

## Using it

1. **Connect**: power the dongle in the OBD-II port. The tablet, portable and phone find it
   over Bluetooth automatically. The dongle's screen shows who's connected: **FAB TABLET**,
   **FAB PORTABLE** or **FAB PHONE**.
2. **Vehicle**: the VIN is read and the modules scanned automatically on connect.
3. **As-Built**: pick a module and *Read*. Change settings by name, or edit raw lines.
   Changed lines are highlighted. *Write* sends only the changed blocks, after an automatic
   backup, and reads each one back to verify.
4. **Tools**: Auto-Fix, TPMS on/off, factory restore and comparison, health report,
   odometer, gauges, battery tests and more.

No car handy? Choose **Demo car**: a simulated 2017 Fusion with real module data.

## Safety

- Before the first write to a module, its original configuration is saved as a FORScan
  `.abt` file. **If the backup fails, nothing is written.**
- Only changed blocks are written; each is read back and compared.
- Airbag (RCM), ABS, steering, cruise and powertrain modules are **read-only unless Expert
  mode is on**.
- Factory restore refuses to run unless the car's VIN, the factory file's VIN and the app's
  VIN all match. Modules whose layout doesn't match the file are never touched.
- Shop mode locks out writes, clearing codes and odometer programming.
- The dongle boots **vehicle-safe (passive)** every time: it transmits nothing but the
  diagnostic requests you ask for.

Use only on vehicles you own or are authorised to service. Wrong as-built values can
disable airbags, ABS and lighting.

## The dongle

[`dongle/`](dongle/) is a classic ESP32 in the OBD-II port. It has a full reference of
its own — **[docs/dongle.md](docs/dongle.md)** — covering the pin map, peripherals, the
record store, the HTTP API, the safety model and recovery. In brief, it does three jobs:

1. **UDS bridge.** It runs ISO-TP locally (flow-control timing is too tight for a wireless link)
   and exposes a small framed protocol over **Bluetooth LE** (service `fab10001-…`). The tablet,
   portable and phone all use it. The client says what it is in the HELLO, so the dongle can
   show FAB TABLET / FAB PORTABLE / FAB PHONE.
2. **Cluster bench.** It drives a Ford digital cluster on the bench from racing-sim telemetry
   (Forza, BeamNG, Project CARS 2 / AMS2), with its own web control panel. C2 (2020+ 12.3")
   and CGEA (2013–2020) clusters are supported.
3. **Data recorder.** Built on the MrDIY dual-CAN shield plus a microSD card, an ADXL345
   motion sensor, a LIN transceiver and a programmable button/LED, it records to a portable
   JSON-lines format shared across every device ([`fab_store`](lib/fab_store)):
   - **Black-box** — rolling CAN capture dumped on a motion spike, a button press or an API call;
   - **Tamper / transport log** — timestamped motion events while parked;
   - **SD replay** — play a recorded capture back onto the bus (bench-gated, safe by construction);
   - **Time beacon** — the dongle's NTP clock, served so the whole fleet timestamps on one clock;
   - **Double-tap autolog** — physically double-tap the dongle (ADXL hardware tap engine) to
     record every CAN frame plus a 1 Hz all-sensor snapshot, until you double-tap again.

**Vehicle-safe by default.** The bench and replay roles broadcast frames. On a live car those
would collide with real modules, so they are gated behind a mode flag that is **off at every
boot**, with a per-frame no-dual-transmit guard, a live-vehicle auto-disable and an ADXL motion
interlock on top. Switch bench mode from the dongle's web page or any of the apps
(*Dongle → Bench simulation*); turning it on asks for confirmation first.

The dongle also measures its supply voltage, runs the battery crank/charging/drain tests, and
updates itself from GitHub (FOTA). If WiFi ever drops, it can be recovered over the USB cable
with `$SSID` / `$PASS` / `$GO` serial commands, or via its fallback AP portal — see
[docs/dongle.md](docs/dongle.md#firmware-recovery).

## How it works

```
 Tablet / Portable / Phone                         Dongle (OBD-II)              Car
 ┌──────────────────────────────┐   Bluetooth LE   ┌──────────────────┐   CAN   ┌──────────┐
 │ UI (LVGL / knob / Compose)   │ ───────────────► │ bridge server    │ ──────► │ modules  │
 │ src/app: jobs, Auto-Fix,     │   framed UDS     │ ISO-TP + UDS     │ ◄────── │ (UDS)    │
 │   factory restore, reports   │ ◄─────────────── │ cluster bench    │         └──────────┘
 │ lib/fab_core: UDS, as-built, │                  └──────────────────┘
 │   databases, VIN, bridge     │
 └──────────────────────────────┘
```

- **One engine, thin platforms.** `lib/fab_core` (UDS, ISO-TP, as-built model, checksums,
  databases, VIN, bridge protocol) and `src/app` (jobs, Auto-Fix, reports) have no hardware
  dependencies. Each device supplies a small set of `plat_*` hooks: files, settings, the link
  and a worker thread.
  - Tablet and portable: `src/tablet` + `src/embed`.
  - Phone: `android/app/src/main/cpp/fab_phone.cpp`, through JNI.
  - PC simulator: `sim/`.
- **Phone app.** The engine is compiled into `libfab.so` with the NDK. Kotlin provides the
  Bluetooth GATT link, HTTP and the Jetpack Compose UI. The UI reads the engine state as JSON
  and sends actions back.
- **As-built.** Each block is one UDS data identifier (`0xDE00 + block - 1`). Lines keep valid
  FORScan modulo-256 checksums, and backups round-trip byte-for-byte with FORScan `.abt` files.
- **Portable hardware.** The display, SD card and CC1101 share one SPI bus and take turns
  through a bus lock. The encoder is detent-accurate, with a calibration screen. The BQ25896
  charger and BQ27220 fuel gauge are configured for a Molicel P45 (4500 mAh).

## Reverse engineering & sources

Nothing here is guessed from memory — every protocol detail is grounded in a captured
signal, a datasheet or a community database, and the decoders are covered by host tests.

- **Ford module map & as-built definitions** — the [CyanLabs](https://cyanlabs.net/)
  community databases (55 modules, 5,157 bitmask definitions) and the project's offline
  [as-built / retrofit compendium](docs/ford_retrofit_compendium.md). Each as-built block
  is one UDS data identifier (`0xDE00 + block − 1`); lines carry valid FORScan modulo-256
  checksums and round-trip byte-for-byte with FORScan `.abt` backups.
- **Aftermarket TPMS sensor** — decoded empirically from captured transmissions (no public
  spec): an 8-byte FSK/Manchester frame `9F · ID[24] · temp · pressure · FA · checksum`,
  `checksum = (Σ bytes[0..6] + 6) & 0xFF`, pressure ≈ `4.1 × byte5 − 754` psi. Implemented
  as `TpmsProto::Aftm9F` in [`lib/fab_core/src/tpms_decode.cpp`](lib/fab_core/src/tpms_decode.cpp).
- **Hardware integration** — the MrDIY dual-CAN shield pinout (which drove the SD-CS and
  ADXL-interrupt pin relocations), the NXP TJA1020 LIN transceiver `NSLP` behaviour, and the
  ADXL345 offset/tap register maps, each taken from the part's own documentation.

The deep detail — pin map, `fab_store` schema, every API endpoint and the memory/heap notes —
lives in the [dongle reference](docs/dongle.md).

## Building from source

```bash
# Firmware (PlatformIO)
pio run -e tablet                 # tablet app
pio run -e tablet -t buildfs      # tablet database image (data/db -> LittleFS)
pio run -e embed                  # portable app
pio run -e embed -t buildfs       # portable database image
pio run -d dongle                 # dongle

# Phone app (Android SDK + NDK, Gradle 8.9+, JDK 17)
gradle -p android assembleRelease # -> android/app/build/outputs/apk/release/app-release.apk

# Tests and simulators (no hardware)
bash sim/run_tests.sh             # core + Auto-Fix + TPMS decoder tests
sim/run_sim.sh  [outdir]          # tablet UI simulator (screenshots)
sim/run_sim_embed.sh [outdir]     # portable UI simulator (screenshots)
```

Tablet and portable use `partitions_8mb.csv` (two OTA app slots, LittleFS databases at
`0x530000`, core dump). The dongle uses `min_spiffs` (two OTA slots for FOTA).
Toolchain: Arduino-ESP32 3.x (ESP-IDF 5.x) via pioarduino, LVGL 8.4, NimBLE 2.3.

## CI and releases

[`.github/workflows/build.yml`](.github/workflows/build.yml), on every push to `main`:

1. Runs the host tests.
2. Builds the **phone app** (signed with the permanent release key from the repo secrets
   `FAB_KEYSTORE_B64` / `FAB_KEYSTORE_PASS`), the **tablet**, the **portable**, the **dongle**,
   and both **database images**.
3. Publishes `fw-latest` (manifest + images + APK), which every device updates from.
4. Uploads everything as build artifacts.

**Releases.** Push a tag (`3.0`, `v3.1`, …), or run the workflow manually with `release_tag`.
That builds that exact commit and attaches the APK and every device's images to the GitHub
Release.

## Repository layout

```
lib/fab_core/        engine core: ISO-TP, UDS, as-built model, databases, VIN, bridge, TPMS decoder
lib/fab_store/       universal JSON-lines record store, shared by every device
lib/fab_cluster/     cluster bench: C2 + CGEA encoders, sim telemetry
lib/fab_sim/         simulated vehicle (demo car + tests)
src/app/             engine app layer: jobs, Auto-Fix, factory restore, reports, log
src/ui/              tablet UI (LVGL)
src/tablet/          tablet + shared ESP32 platform: links, OTA, firmware update, main
src/embed/           portable hardware: display, encoder, power, LEDs, speaker, SD, CC1101
src/embed_ui/        portable knob UI
android/             phone app: Gradle project, JNI platform (cpp/), Kotlin + Compose UI
dongle/              dongle firmware (UDS bridge + cluster bench + CAN/LIN/SD recorder); see docs/dongle.md
sim/                 PC simulators and host tests
data/db/             feature databases (CyanLabs, compiled)
tools/               database converter
.github/workflows/   CI: build, publish fw-latest, releases
```

## Versioning

- **`FW_BUILD`** in `src/app/app.h` is the shared build number. It is shown on every device
  and on `/stat`, and it is the phone app's version (`1.0.<build>`). Bump it on every change
  that ships.
- The dongle has its own version (`FIRMWARE_VERSION` in `dongle/src/main.cpp`, currently
  `v1.21`); its per-version highlights are in the [dongle reference](docs/dongle.md#version-history).
- Releases are milestones: **2.0** (tablet + dongle), **3.0** (portable + phone app).
- Every build's changes are listed in [`CHANGELOG.md`](CHANGELOG.md).

## Legal

For use on vehicles you own or are authorised to service. The CyanLabs as-built database is
compiled by CyanLabs and its community and is included for personal use on your own device;
do not redistribute it. Theme palettes reference colour schemes only; no trademarks, badges or
logos are reproduced. Misrepresenting a vehicle's mileage is illegal: the odometer tools are
for legitimate mileage-matching on a replacement cluster (clusters accept increases only).
Receiving tire-pressure sensor broadcasts must comply with the radio rules where you live.
