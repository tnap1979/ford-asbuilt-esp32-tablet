# Ford As-Built Programmer

Touch-screen tool for reading, editing and writing Ford / Lincoln module
configuration ("as-built") data.

- **Tablet**: Waveshare ESP32-S3-Touch-LCD-7 (800x480), LVGL GUI, ADXL345 for
  auto-rotate and sleep/wake.
- **Vehicle link**, selectable on screen:
  - the tablet's own CAN transceiver, wired to the OBD-II port
  - an ESP32 OBD-II dongle over WiFi
  - the same dongle over Bluetooth LE
  - a built-in simulated car (Demo) for trying the tool with nothing connected
- **Dongle (dual-mode)**: the ESP32 OBD-II dongle is both the tablet's UDS bridge
  *and* a standalone cluster-bench tool with its own web control panel.
- **Boot sequence**: a TinkerHaus logo, then an animated performance splash.
- **Themes**: a theme picker with live previews - neutral Workshop light/dark plus
  McLaren / Ford / BMW colour palettes.
- **Tablet FOTA**: update the tablet firmware from a phone/PC browser over a hotspot.
- **microSD**: load extra themes and feature databases from the card, import/restore
  as-built files, and auto-mirror every backup to the card for FORScan.

## Status: what has and has not been tested

| Area | State |
| --- | --- |
| Both firmwares compile (Arduino-ESP32 3.2, PlatformIO) | Verified |
| ISO-TP, UDS, as-built read/write/verify, dongle bridge protocol | Verified on a PC against a simulated car (`sim/run_tests.sh`) |
| Checksums and FORScan `.abt` files | Verified: real FORScan backups load and re-save byte-for-byte identical |
| GUI, both orientations, both themes | Verified in the PC simulator (`sim/run_sim.sh`) |
| Dual-mode dongle (bridge + cluster) compiles | Verified |
| Boot sequence, theme engine + picker, tablet FOTA compile | Verified |
| Boot stills and all themes render | Verified in the simulator |
| SD themes, databases, .ab import, backup mirror compile | Verified |
| Ford .ab (XML) import | Verified on host against your real .ab file |
| Seed/key unlock, both cluster encoders, telemetry ingest | Verified on host (`sim/run_cluster_tests.sh`) |
| Cluster output against a real cluster | **Not tested.** C2 frames ROM-verified in the source project; CGEA frames DBC-derived |
| Display, touch, ADXL345, CAN, WiFi, BLE on real hardware | **Not tested.** Written from the Waveshare pin map and datasheets |
| Anything against a real vehicle | **Not tested** |

Bring it up in this order and stop at the first step that misbehaves:

1. Flash the tablet, check the screen, touch and rotation. Try **Link > Demo vehicle**.
2. Connect to the car, **Read VIN**, **Scan modules**. These only read.
3. Read a low-risk module (APIM, IPC), press **Backup**, and compare the saved
   file with a FORScan backup of the same module. They should match exactly.
4. Only then write one small, easily reversed change.

## Wiring

### Tablet direct to OBD-II (built-in transceiver)

| Tablet CAN terminal | OBD-II pin | Bus |
| --- | --- | --- |
| CAN H | 6 | HS-CAN (500 kbit/s) |
| CAN L | 14 | HS-CAN |
| GND | 5 (signal ground) | |

For MS-CAN (125 kbit/s) on older, non-gateway vehicles use pins 3 (H) and 11 (L)
and pick 125 kbit/s on the Link page.

- The vehicle bus is already terminated. The board ships with its 120 ohm CAN
  terminator connected by a jumper: move that jumper to NC for in-vehicle use.
- GPIO19/20 are shared between native USB and CAN. The firmware switches them to
  CAN at boot, so flash and monitor through the **UART** USB-C port.

### ADXL345

On the I2C header: SDA = GPIO8, SCL = GPIO9, 3V3, GND. Address 0x53 or 0x1D is
detected automatically. If the picture turns the wrong way, change
`ADXL_SWAP_XY`, `ADXL_INVERT_X`, `ADXL_INVERT_Y` in `src/tablet/board.h`.

### Dongle

`src/dongle/main.cpp` assumes CAN TX = GPIO5 and CAN RX = GPIO4. **Check these
against your MrDIY board** and change `DONGLE_CAN_TX` / `DONGLE_CAN_RX` if needed.
The dongle creates the WiFi network `FAB-Dongle` (password `fordasbuilt`, change
it in `src/dongle/main.cpp` and `src/tablet/board.h`) and advertises over BLE at
the same time.

## Build and flash

Install [PlatformIO](https://platformio.org/install), then from this folder:

```
pio run -e tablet -t upload      # tablet firmware
pio run -e tablet -t uploadfs    # feature databases (data/db) to the tablet
pio run -e dongle -t upload      # dongle firmware
```

The tablet build targets 8 MB flash so it fits both module variants. The dongle
build is for a classic ESP32; for another chip change `board` in `platformio.ini`.

## Using it

1. **Link**: pick a connection and press Connect.
2. **Vehicle**: Read VIN from the vehicle, type a VIN (check digit is validated),
   or select make / model / year / trim. With home WiFi set in Settings,
   "Look up online" asks the free NHTSA vPIC decoder.
3. **Modules**: Scan shows which modules answer and their part numbers.
4. **As-Built**: Read loads every block. Pick a line to see its named features
   (from the database chosen in the drop-down), change a value from the list or
   with Edit hex, then Write. Changed lines are highlighted and listed for
   confirmation first.

Safety behaviour built in:

- Before the first write to a module, its original data is saved to
  `/backup/<VIN>_<module>_orig_NNN.abt`. If that fails, nothing is written.
- Only changed blocks are written. Each is read back and compared.
- Airbag, ABS, steering, cruise and powertrain modules are read-only unless
  Expert mode is switched on (it switches itself off at every restart).
- The screen will not go to sleep while a job is running.
- Restore loads a saved backup as pending edits, so you review it before writing.

Backups are FORScan-compatible `.abt` files. To copy them off the tablet, open
the serial monitor (115200 baud) and type `ls` or `cat /backup/<file>`.

## Dual-mode dongle (bridge + cluster bench)

The dongle firmware (`pio run -e dongle`) does two things on one CAN bus:

1. **UDS bridge** for the tablet over WiFi or Bluetooth LE (unchanged). The tablet
   reads VIN, scans modules and reads/writes as-built through it exactly as before.
2. **Cluster bench**: drives a Ford digital instrument cluster on the bench from
   racing-sim telemetry, with a web control panel at `http://192.168.4.1/`
   (AP `FAB-Dongle` / `fordasbuilt`, or `http://forzac2.local/`).

The two coexist: while the tablet runs a UDS transaction through the bridge, the
dongle pauses its periodic cluster traffic so ISO-TP flow control isn't disturbed.

### Supported clusters (switch on the web panel)

- **C2** — 2020+ FNV 12.3" (Escape/Kuga/Corsair/Explorer). ROM-verified frame set,
  ported from the Forza C2 bench project.
- **CGEA** — 2013-2020 Fusion/Fusion Sport, MKZ, MKC, Edge, Explorer, and the
  Mondeo/MKZ "10849" digital-cluster retrofit units. Frame set derived from a Ford
  CGEA powertrain DBC (RPM, speed, gear, coolant, fuel, ignition, turn signals,
  park brake, doors, MIL/oil lamps). A few enum mappings (PRNDL, ignition values)
  vary by model year and are marked in `lib/fab_cluster/src/cgea_encoder.h` for
  bench confirmation.

### Sim telemetry sources

- **Forza** Horizon 4/5/6 and Motorsport 7/2023 — UDP, "Data Out" / Dash format,
  the dongle's IP, port **5300**.
- **BeamNG.drive** OutGauge — port **4444**.
- **Project CARS 2 / Automobilista 2** — port **5606**.
- **USB serial** bridge (zero-jitter), the 30-byte frame in
  `lib/fab_cluster/src/sim_protocol.h`.

Pick the source (or Auto) on the web panel; it maps game data to RPM, speed, gear,
boost, fuel, throttle/brake and an AWD rear-torque estimate, then the active
encoder drives the cluster at the bus rate.

### Web panel features

Ignition (Start/Run/ACC/Off) with needle sweep, drive-mode/theme lock, telltale
toggles, the C2 steering-wheel menu D-pad (0x081), live gauges, CAN health,
sim-source selector, a raw UDS console, as-built read/write (unlocks automatically),
odometer read/write, home-WiFi join, and browser FOTA.

### Odometer

Read and program the cluster odometer. The value you program is the vehicle's
**true mileage** — for a cluster swap/retrofit, the reading carried over from the
original cluster. The Ford cluster firmware itself accepts **increases only** and
rejects any decrease (NRC 0x31), which is the module's built-in anti-rollback
guard. Misrepresenting a vehicle's mileage is illegal; this is for bench testing
and legitimate mileage-matching on vehicles you own.

### Dongle CAN pins

`src/dongle/main.cpp` defaults to CAN TX = GPIO5, RX = GPIO4 for the MrDIY shield.
Confirm against your board; override with `-DDONGLE_CAN_TX=.. -DDONGLE_CAN_RX=..`.
For bench use, the cluster sits at a bus end, so its 120 ohm terminator should be
ON (jumper to 120R).

## Appearance: boot sequence and themes

At power-on the tablet shows **The TinkerHaus** logo (~1.3 s) then an animated
**performance splash** - a tach needle sweeps to redline under "Ford Performance /
AsBuilt Data Editor" (~2 s) - before the app. Both are drawn with vector
primitives (no image files), so they stay crisp at any rotation. The logo and
splash are original art, not reproductions of any marque's logo.

**Themes** live in Settings > Display > Theme. The picker shows every theme as a
live preview card (you see each look without applying it). Built in:

- **Workshop** - Gold Light, Gold Dark (the defaults).
- **McLaren** - Papaya (orange on anthracite).
- **Ford** - Performance Blue (dark), Grabber Light.
- **BMW** - M Sport (dark), M Light.
- **Neutral** - Carbon.

These match each marque's colour language only; no badges or logos are used. New
palettes are a few lines in `kThemes[]` in `src/ui/ui_core.cpp` (and, once the SD
card work lands, loadable from `/themes/*.json`).

## Tablet firmware update (FOTA)

Settings > Firmware > **Update firmware** brings up a WiFi hotspot
(`FAB-Tablet-Update` / `fordasbuilt`); open `http://192.168.4.1/` on a phone or PC,
upload a `.bin`, and the tablet flashes the alternate OTA slot and reboots. The 8 MB
flash now carries two OTA app slots plus the LittleFS database partition
(`partitions_8mb.csv`), so a bad flash falls back to the previous slot. Build the
upload image with `pio run -e tablet` (`.pio/build/tablet/firmware.bin`).

## microSD card

The board's microSD slot (SPI on GPIO11/12/13; chip-select on the CH422G expander,
EXIO4) is mounted at boot. It is optional - everything works without a card - and
SD access only happens at boot and on explicit save/restore, to avoid flickering
the RGB panel. What the card is used for:

- **As-built files**: every backup the tablet makes is mirrored to `/asbuilt/` on
  the card (FORScan-compatible `.abt`), and the As-Built > Restore list includes
  any `.abt` or Ford `.ab` (XML) files found in `/asbuilt/`. The `.ab` importer
  pulls the selected module's lines straight from the Motorcraft XML.
- **Extra databases**: drop `.fabdb` files (and optionally an `index.txt`) in
  `/db/` on the card and they are merged into the feature-database picker at boot,
  so you can add modules without reflashing the filesystem image.
- **Themes**: drop theme files in `/themes/*.json` and they appear in the theme
  picker with live previews, next to the built-ins. Format:

  ```json
  { "name": "Nardo", "group": "SD Card", "dark": true,
    "bg": "17181A", "surf": "202225", "surf2": "2C2F33",
    "text": "EDEEF0", "text2": "9A9EA4", "border": "34373C",
    "accent": "9AA0A6", "accentSoft": "2A2D31",
    "danger": "E5324B", "dangerSoft": "331620", "onAccent": "141518" }
  ```

  Colours are hex (with or without `#`/`0x`); missing ones fall back to Gold Dark.

Settings > SD Card shows the card status and counts. Raw CyanLabs `.json` should
still be converted on a PC with `tools/build_fabdb.py` (a 2.6 MB JSON is large to
parse on the device); drop the resulting `.fabdb` on the card.

## Limits of this version

- **Security access is implemented** (UDS service 0x27 seed/key, the same unlock
  FORScan/IDS use). As-built writes unlock automatically when a module requires it.
  A module whose seed/key algorithm isn't one of the supported families will still
  answer "security access denied"; tell me the module and I can add it.
- The vehicle catalogue's year ranges and architecture labels are estimates used
  for defaults. The module scan is what actually decides what is there.
- The model suggested from a VIN is a guess from positions 5-6 and is flagged for
  you to confirm.
- Ford `.ab` (XML) and FORScan `.abt` files both import; so do typed
  `726-12-01 0133 0787 2022` lines. Raw CyanLabs `.json` is converted on a PC.
- Sleep turns the backlight off and stops drawing; the processor keeps running.
  Deeper sleep needs the ADXL345 INT pin wired to a GPIO.
- 351 of the 5,157 database entries are left out because their location could not
  be mapped to an editable field (the converter prints the reasons).

## Feature databases

`data/db/*.fabdb` are converted from `cyanlabs_asbuilt_master.json` with:

```
python tools/build_fabdb.py path/to/cyanlabs_asbuilt_master.json data/db
```

That data is compiled by CyanLabs and its community. It is included here for your
own use on your own device; do not redistribute it.

## Layout

```
lib/fab_core/   portable core: ISO-TP, UDS, as-built model, VIN, catalogue, database, dongle bridge
lib/fab_cluster/ cluster bench: C2 + CGEA encoders, sim telemetry ingest, driver, seed/key
lib/fab_sim/    simulated vehicle (Demo link and tests)
src/app/        application state and vehicle jobs (portable)
src/ui/         LVGL 8.4 interface (portable)
src/tablet/     Waveshare board: display, touch, ADXL345, CAN, WiFi, BLE, storage, SD, FOTA, boot
src/dongle/     dongle firmware
src/esp_common/ CAN driver wrapper shared by both
sim/            PC simulator and unit tests
tools/          database converter
data/db/        feature databases (tablet filesystem image)
```

Use only on vehicles you own or are authorised to work on. Wrong as-built values
can disable safety systems.
