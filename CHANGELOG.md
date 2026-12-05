# Changelog

All notable changes to the Ford/Lincoln As-Built Tablet firmware.

The firmware carries an incremental build number (`FW_BUILD` in `src/app/app.h`),
shown on the boot splash (top-right), on Settings → About, and in the `/stat`
endpoint. Bump `FW_BUILD` by 1 on every flash so the running image is always
identifiable. Git tags (`vMAJOR.MINOR.PATCH`) mark released milestones.

## 1073 (portable TPMS) (Android app 1.0.1073)
- Portable: integrated the updated CC1101 TPMS receiver/decoder handoff (continuous async RX + hardware carrier-sense, multi-baud pulse decoder: Ford FSK normal/inverted, Schrader CRC-8 OOK/FSK, Schrader 9-byte FSK, EG53MA4/SMD3MA4 OOK, Pacific/Toyota PMV-C210). New default Auto-315 mode and an antenna-path override for the external SMA mod. Aims to fix TPMS reads across more sensor types. Host decoder test: 148 checks.

## 1072 + dongle 1.07 (Android app 1.0.1072)
- Fixed button learning: it was locking onto the bus's constant sim/engine counter traffic instead of the real button. The dongle now counts how many times each bit actually TOGGLES during the press phase - a real button flips a few times (one per press), a counter flips on nearly every frame - and keeps only button-like bits (2-20 edges, and not already moving at rest). Noise frames are dropped entirely. The learn result now reports how many presses it saw. Baseline window lengthened to 3 s.

## 1071 + dongle 1.06 (Android app 1.0.1071)
- Capture is now manual start/stop instead of a fixed window - the car can be OFF and LOCKED (the dongle stays powered from the OBD port). Tap Capture, do the fob/button sequence, then tap Stop & save. Needed because factory remote start only works with the car off and locked. Dongle v1.06 raises the capture buffer to 512 change-frames and the window cap to 60 s.

## 1070 (Android app 1.0.1070)
- Privacy / Ford tracking tool is now on all three devices - the phone and portable get the same curated TCU view (Data & tracking vs 911 Assist/eCALL) with the plain-words value picker, backup, verify and read-again-to-undo.

## 1069 (Android app 1.0.1069)
- New Tools option "Privacy / Ford tracking" (tablet): reads the telematics module (TCU 754) and lets you turn Ford's data upload and vehicle tracking off (or back on) in plain words - Data & tracking (online telematics, data-usage, health monitoring, stolen-vehicle tracking) separated from 911 Assist / eCALL so you can leave emergency calling on. Uses the normal as-built path: backup first, read-back verify, restore / read-again to undo. Demo car now includes a TCU so it can be tried offline. (Phone and portable versions to follow.)

## 1068 + dongle 1.05 (Android app 1.0.1068)
- Dongle v1.05: bench-sim SAFETY GUARD. The dongle refuses to start bench-simulation broadcast if it sees a live vehicle on the bus, and auto-stops if a real vehicle appears mid-session. It keys off vehicle-proof powertrain/chassis source IDs (engine, tach, boost, ABS, EPAS, shifter, brakes) that an infotainment bench never produces - so a noisy multi-module bench is NOT mistaken for a car. Per-frame it also never transmits an ID another node is already sending (no dual-transmit CAN errors). Enforced on the dongle itself, not just the app.
- App (tablet + phone): enabling bench sim now needs an explicit "it's NOT in a vehicle" confirmation, shows the dongle's block reason in red if it refuses, and shows a persistent "SIM MODE ACTIVE" warning while it's on.

## 1067 + dongle 1.04 (Android app 1.0.1067)
- Dongle v1.04: change-triggered bus capture (BR_CAPTURE). Records only frames whose payload changes, so a fob or button press stands out of the periodic bus traffic instead of drowning in it.
- Car controls: "Capture a press" on all three devices - runs an ~8s capture while you press a fob/button, then saves a decodable, timestamped frame log (per VIN) for decoding things the learn flow can't grab, like factory remote start.

## 1066 (Android app 1.0.1066)
- Car controls: full HMI / body control set for bench testing and in-car use - 76 learnable buttons across Audio, Phone, SYNC/FCIM hard keys, Cluster menu, Climate (dual zone, cooled seats, heated wheel, air direction), Seats incl. 1/2/3 memory and SET (DSM), Windows per-door + all-up/all-down (factory anti-pinch stays in the door module), Locks/mirrors, and BCM body outputs (dome, hazards, horn chirp, headlamps, wipers). Comfort/body/HMI only - nothing propulsion, steering, braking or ADAS. Capacity raised to 96 buttons per car.
- (Remote start is handled separately via a bus capture + the factory sequence, not the learn-a-button flow - coming in the next build with a dongle raw-logger.)

## 1065 + dongle 1.03 (Android app 1.0.1065)
- Generic OBD adapters on all three devices alongside the FAB dongle: ELM327-compatible adapters (clones, OBDLink/STN, vLinker) over Bluetooth LE and WiFi on the tablet and portable, plus classic Bluetooth on the phone. Long as-built writes work on plain ELM327 chips (raw ISO-TP with flow control); STN chips use their native multi-frame mode. The adapter's address is remembered.
- New Car controls page (tablet Tools, portable Tools, phone Tools): steering-wheel audio, phone, cluster-menu and climate buttons learned from your own car, then pressed from the screen through the dongle. Comfort controls only. Saved per VIN on the SD card / phone.
- Dongle v1.03: listen-and-learn capture (baseline noise vs press), button emulation mode (off at every power-up and reconnect), and button send that copies the car's live message and changes only the learned bits.

## 1064 (Android app 1.0.1064)
- Plain-words as-built editing on all three devices, from one shared explainer (src/app/ab_explain): Ford shorthand in setting names is spelled out, every setting gets a short explanation (on/off switch, "is this fitted", number, or a choice; where it lives as line + digit numbers; what it is now and what it was when read), and every digit of every line can be changed on its own with the setting it belongs to shown.
- Portable: new as-built editor for the knob - Settings by name (categories -> settings -> choices in words, Explain, Put back, Set digits by hand), Edit digits by line (walk digits with the knob, meaning shown live), Write / Undo / Save backup / Read again.
- Phone: settings grouped by category with plain names, explanation in each setting, "Put back as it was", tap-a-digit editor on every line (typing a whole line from a guide still works).
- Tablet: plain names and explanations in the settings pane and popup, "Put back as it was", new Edit digits popup (Type line still available).

## 1063 (Android app 1.0.1063)
- Phone app signed with the permanent TinkerHaus release key (fingerprint B3:D1:14:31:...:63:85:40). Uninstall the earlier test builds once; every update after this installs over the top.

## 1062 (Android app 1.0.1062)
- Phone app: the as-built editor is now its own "As-Built" tab (was "Modules"), with an "As-Built editor" quick action on the Car tab, "Edit" on every module, and a how-it-works guide before a module is read.

## 1061 + dongle 1.02 + Android app 1.0.1061
- New: Android phone app (Android 12+). Runs the same engine as the tablet and portable (as-built read/edit/write with backup + verify, feature databases, fault codes, Auto-Fix, TPMS on/off, factory restore/comparison, health report, odometer, live gauges, performance timer, battery tests, module swap, PATS info, reports, dongle firmware). Connects to the dongle over Bluetooth; demo car built in. Built by CI and published to fw-latest (fab_phone.apk) with in-app updates.
- Dongle v1.02: shows FAB PHONE when the phone app connects.

## 1060
- Portable: Odometer tool in Tools (same as the tablet): read the cluster mileage, or program it for a cluster swap with a digit-by-digit knob entry and a confirm step. Increases only.

## 1059
- Portable: fixed hard resets during Auto-Fix and the Health Report. The screen, SD card and CC1101 share one SPI bus; background jobs reading the SD card collided with the screen's DMA updates from the other CPU core. All three now take turns through one bus lock.
- Tablet + portable: crash files now include the crashed task, fault address and backtrace from the core dump, so a crash points at the exact code.

## 1058
- **CC1101 TPMS Sensor System** on the Portable (LilyGO T-Embed CC1101):
  - Shared-SPI2 ESP-IDF `spi_master` passive RX driver (`CS=12`, `GDO0=3`, `GDO2=38`) with automatic `SW1/SW0` (GPIO 47/48) RF matching-network switching for 315.00 MHz and 433.92 MHz.
  - Multi-protocol bit-level Manchester / Differential-Manchester decoder (`lib/fab_core/src/tpms_decode.*`): Ford FSK (`TPMS-35` / `F2GT-1A180-AB` / Continental, normal & inverted polarity), Schrader CRC-8, Schrader OOK (`EG53MA4` / `SMD3MA4`), and Pacific/Toyota `PMV-C210` FSK.
  - Portable knob UI (`TPMS sensors (RF)`): 2x2 car corner dashboard (`LF/RF/LR/RR`) with color-coded pressures, temperatures, RSSI and status badges; 4-corner Walk-Around Learn wizard (`LF -> RF -> RR -> LR`); Summer & Winter wheel-set memory (NVS + `/config/tpms_rf.txt` on SD); heard-sensor inspector; RF diagnostics & bench self-test; SD report export (`/reports/tpms_rf_NNN.txt`).
  - Phone web dashboard (`/ui` + `/api/tpms`): live 4-corner TPMS card and remote scan/mode/wheel-set controls.
- Fixed BCM (`726`) OBD tire-pressure formula on DIDs `2813-2816` (`kPa = ((256*A + B) + 22) / 3`, flagging `0xFFFF` / ~150 psi failsafe as no sensor data), and fixed `/ui` header title on the portable.

## 1057
- Bluetooth stack shut down before a firmware download (WiFi gets the whole radio and the RAM); drops now log WiFi signal and free RAM.

## 1056
- Portable/tablet: WiFi power-save kept off after the setup hotspot closes and during firmware downloads (downloads were crawling at ~3 KB and stalling).
- Portable: screen draw buffers freed before a firmware download to give WiFi/TLS more internal RAM.

## [build 1055 / dongle v1.01] — 2026-12-03

- The T-Embed build calls itself **"portable"** everywhere: toasts, update messages, log
  header, phone page title, web upload page, WiFi hostname `fab-portable`, BLE name
  `FAB-Portable` (DEV_NAME / DEV_NAME_CAP / DEV_BLE_NAME / DEV_HOSTNAME in app.h).
- Bridge HELLO now carries the client kind (1 tablet, 2 portable); dongle v1.01 shows
  "FAB PORTABLE" or "FAB TABLET" on its OLED and status page. Older dongles ignore the byte.
- `/fw?update=self` (and `=portable`) works alongside `=tablet`.

## [build 1054] — 2026-12-03

- T-Embed: LVGL now yields while waiting for the SPI display DMA (wait_cb) and gives up on a
  transfer that never completes after 300 ms - a spinning loop task had starved the idle task
  (task-watchdog reset seen on 1053). No "feature databases" warning on the pocket build.
- T-Embed self-update confirmed: it reads embed_* from fw-latest and installs by itself.

## [build 1053] — 2026-12-03

- T-Embed: the row "tick" beep now only sounds for a real knob step (the WiFi screen's
  periodic refresh was re-focusing a row and beeping every few seconds).
- WiFi setup: the hotspot stays up while the device joins the home network (AP+STA) and
  closes once it has an address; the join failure reason is captured (network not found /
  wrong password / router refused / weak signal) and shown on the screen and the setup page;
  if the saved network never works, the T-Embed reopens the hotspot by itself.

## [build 1052] — 2026-12-03

- **WiFi setup hotspot + captive portal** (shared ota.cpp): the device opens
  `FAB-Pocket-XXXX` (password `fordasbuilt`); joining it pops up a page listing nearby
  networks with a password box; saving joins the home network and closes the hotspot.
  The T-Embed starts it automatically when no network is set, and from Settings > WiFi;
  its screen shows a QR code your phone camera can scan to join.

## [build 1051] — 2026-12-03

- T-Embed **themes**: Gold Dark, Ford Blue, Red Line, Night Green, Amber, Purple, Mono Light,
  High Contrast (Settings > Theme, applied live, remembered) + a **colour test card**
  (primaries, grey ramp, hue strip) to check the panel's colours.
- T-Embed **knob**: Calibrate (turn 10 clicks, press: measures the encoder and sets 1/2/4
  edges per click so one click = exactly one row), instant focus scrolling (no animation
  lag), a soft tick per row. Screen changes are deferred out of the click event.

## [build 1050] — 2026-12-03

- **Auto-connect is silent**: the background dongle search no longer shows the busy overlay
  or a "Connection failed" pop-up every few seconds (tablet and T-Embed). Only a successful
  link shows progress (VIN read + module scan). Retries every ~12 s; Home shows "Searching...".
- **T-Embed endless beeping fixed**: the I2S channel now clears its DMA buffers when idle
  (it was replaying the last tone forever); turning Beeps off also cuts any sound in progress.

## [build 1049] — 2026-12-03 — Pocket edition (LilyGO T-Embed CC1101), first cut

- New firmware target `embed` (`pio run -e embed`): the tablet's app layer on the LilyGO
  T-Embed CC1101 - BLE dongle link, module scan, DTCs, Auto-Fix, TPMS On/Off, Factory
  Restore, live gauges, battery tests, reports, web GUI and GitHub self-update (embed_* keys
  in the fw-latest manifest).
- Knob-driven UI for the 320x170 screen: turn = move, press = select, side key = back;
  value editor, text viewer, confirm screens, busy overlay, LED-ring status/progress, beeps.
- Encoder: interrupt-driven Gray-code decoder that only reports a step when the knob settles
  in a detent after a full, consistent movement (bounce cancels itself). Settings > Knob:
  direction, 2/4 edges per click, live Knob Test (clicks / edges / ignored bounce).
- Power: PWR_EN, BQ25896 charger (watchdog off, 1.5 A), BQ27220 gauge readings, writing the
  real battery capacity into the gauge (e.g. Molicel P45 4500 mAh), power-off (ship mode).
- CI: builds the T-Embed, publishes `embed_app.bin` to fw-latest, releases any tag (not only
  `v*`), and can attach images to an existing release via workflow_dispatch (release_tag).

## [1.0] — 2026-12-03 — tablet build 1048, dongle v1.00

**Version 1.0: field-proven.** On 2026-12-03 the tablet + dongle diagnosed and repaired a
real fault on the 2017 Fusion Sport (parking sensors disabled in the PAM, 736-03-01 `0700`)
with one tap of Auto-Fix, end to end over Bluetooth, with backups, verify and reset.

What 1.0 is:
- **Tablet** (Waveshare ESP32-S3 7"): auto-connect to the dongle, module scan (34 known
  modules, decoded part numbers), as-built read/edit/write with backups, DTCs, Auto-Fix,
  TPMS On/Off, VIN-verified Factory Restore, Factory Comparison, Health Report, Reports &
  History, Battery tests, Live Gauges, Performance timer, Swap assistant, phone dashboard,
  self-updating from GitHub (screen-off fast download).
- **Dongle** (ESP32 + 2 CAN transceivers): dual-bus auto-detect + learned routing, BLE
  bridge, OLED status display, phone web tools, GitHub FOTA, low-power nap, battery tests.
- Earlier `v1.0.0`-`v1.3.1` tags were development milestones from before field testing.

## [build 1047] — 2026-12-03

- **TPMS On / Off** (Tools): two buttons for wheels without sensors. OFF turns tire pressure
  monitoring off in the BCM (726-08-01 digit 2) and hides the tire screens on the 2018+
  digital cluster (720-04-01 TPMS-by-location + placard) and SYNC (7D0-08-01 TPMS). The exact
  previous digits are remembered on SD (/config/tpms_<VIN>.txt) and ON puts them back.
  "Which is it now?" reads the modules and says whether TPMS is on or off. Backups, verify,
  module reset and code clear as with every Auto-Fix.
- Auto-Fix engine: remembered-value recipes (saveKey / FIX_SAVED_ELSE_FIXED), hidden recipes.

## [build 1046] — 2026-12-02

- **Fast firmware download**: the screen now switches off while the tablet downloads its
  update, then it installs and reboots by itself. With the panel scanning, its framebuffer
  DMA saturated the PSRAM bus that TLS, WiFi and the image share (~2-3 KB/s, stalls).
  Any failure while dark logs the reason and reboots into the current build.

## [build 1045] — 2026-12-02

- **Firmware download froze at 37% "(resumed)"**: with the Bluetooth link to the dongle up,
  WiFi crawled (~3 KB/s), dropped, then could not reconnect (ESP_ERR_HTTP_CONNECT, 27 KB
  largest internal block). The tablet now disconnects the dongle before downloading, shows
  "Reconnecting to GitHub (try N)" instead of a frozen percentage, and only gives up after
  10 attempts in a row with no progress.

## [build 1044] — 2026-12-02

- **Fix: Auto-Fix "Fix it" and Factory Restore did nothing** — both were wrongly gated by the
  As-Built editor's own check ("Read the module first" / "No changes to write"). Now only
  Shop mode blocks them.
- Parking-sensor recipe: explicit rule for **736-03-01 digit 2** (flank guard / front / rear
  park aid). The car read `0700` = all three DISABLED in the parking aid module; factory `0000`.
  Also restores 736-04-01 `0760` -> `0740` (speed-mode limit).
- Every Auto-Fix / Factory Restore write now puts the module's full UDS conversation in the
  saved report; editor/revert writes save the log to SD automatically and name backups with
  the VIN (they were `NOVIN_...`).
- **Self-update**: while idle on WiFi and not connected to a car, the tablet checks GitHub
  every 20 minutes and installs a newer build by itself (flag `autoupd`, default on).

## [build 1043] — 2026-12-02

- **Auto-Fix** (Tools): one-tap recipes that find the as-built digits that switched a feature
  off and put them right. First recipe: **Parking sensors (beeps + display)** — checks the
  cluster (720-02-02 park aid front/rear, 2018+ digital-cluster layout only), SYNC (Sony DSP
  present, park-sensor display, B-car/SDLC flags; factory values when /factory/<VIN>.ab
  exists) and restores the parking aid module (736) to factory. "Fix it" backs up each module,
  writes only the wrong digits, verifies, resets, clears config codes and re-reads 736/720/7D0
  codes. Report saved to /reports/autofix_<VIN>_NNN.txt.
- **Factory Restore (all modules)** (Tools): reads the VIN live from the car and refuses unless
  it matches the VIN inside the factory file (and the tablet's vehicle). Plans every module:
  different block layout = never touched; mostly-different (swapped/converted, e.g. an
  aftermarket digital cluster) = skipped unless switched on; safety/powertrain modules need
  Expert mode. Restore re-reads each module, backs up, writes, verifies, resets, clears codes.
- Host tests: Auto-Fix and factory-restore planning against the real factory file.

## [dongle v0.49] — 2026-12-02

- Battery/sleep endpoint renamed `/api/battery`: `/api/power` was already the bench sim's
  ignition route, which answered first ("OK"), so the web page's battery tests and sleep
  toggle never reached the new code. (The tablet uses the BR_BATT bridge command and was
  unaffected.)

## [tablet build 1042] — 2026-12-02  (release C: live-data tools)

- **Live Gauges**: 8 tiles (RPM, speed, boost from MAP minus *measured* barometric pressure,
  ignition timing, coolant, intake air, throttle, module voltage), each with min/max, a
  reset button, and **Record to SD** (CSV in /logs, buffered writes).
- **Performance Timer**: 0-60 mph, 0-100 km/h and quarter mile (time + trap speed) from
  the PCM's speed at ~10 Hz with crossing-time interpolation and trapezoid distance
  integration; arms at a full stop, results appended to /reports/performance.csv. (The
  tablet's motion sensor was removed, so this uses PCM speed only.)
- **Tire Pressures (probe)**: experimental - reads candidate BCM data IDs and shows raw
  values with a best-guess decode, clearly labelled, until verified against the dash.
- **Module Swap Assistant**: pick the module, back up the old one (part numbers + full
  as-built to SD), swap, read the new one (flags different hardware), restore the old
  configuration onto it (only same-layout blocks; new module's own config backed up
  first; Expert mode for safety modules; locked in shop mode), plus module-specific
  finishing notes (PATS, odometer, steering-angle relearn...).

## [dongle v0.48 + tablet build 1041] — 2026-12-02  (release B: dongle power + phone tools)

Dongle:
- **Battery tests** (sampled at 200 Hz from the ADC D32 supply sense): crank test (resting
  voltage + lowest voltage while cranking; 10.0 V+ = good) and charging test (10 s average
  with the engine running; 13.6-14.8 V = good). Web `/api/battery?test=crank|charge`, bridge
  command `BR_BATT` (0x07) for the tablet.
- **Auto-sleep ("nap")**: when the dongle can see the car is off (on OBD power, below 13 V),
  the bus has been quiet for 3 min and nobody is connected, it turns WiFi + BLE off, stops
  CAN, drops to 80 MHz and watches the CAN receive pin; any bus activity (or the BOOT
  button) restarts it. True deep/light sleep doesn't fit: the Arduino core's Bluetooth +
  PSRAM code already fill IRAM (2.6 KB short). `/api/battery?sleep=0|1`.
- **Overnight drain log**: while napping, the battery is logged every 30 min (24 h ring in
  RTC memory, survives the wake restart); drain rate in mV/hour.
- **OLED pages** on the BOOT button (GPIO0): status, live PCM gauges (RPM, speed, boost,
  coolant, intake temp, battery), voltage graph, network/about.
- **Phone tools** on the dongle web page: scan + clear fault codes in all 31 modules
  (`/api/dtcscan`, `/api/dtcclear`), CAN bus capture as SavvyCAN CSV for bus 1 or 2
  (`/api/capture?secs=&bus=`), auto-sleep toggle, battery tests.

Tablet:
- **Battery Tests** tool: runs the crank / charging tests through the dongle and shows the
  parked-drain rate.

## [tablet build 1040] — 2026-12-02  (release A: reports)

- **Factory Comparison** (Tools): reads every module and compares it line by line with the
  factory as-built for this VIN (`/factory/<VIN>.ab` on SD, from motorcraftservice.com).
  Each difference is decoded from the CyanLabs feature databases ("Double honk: factory
  'Enabled' -> now 'Disabled'"), with **Revert line** / **Revert module** (always backs up
  first; safety modules need Expert mode). Report saved to `/reports/factory_<VIN>_NNN.txt`.
  Verified against the real 2017 Fusion Sport file: 26 modules, 403 lines parsed.
- **Health Report** (Tools): every module's software + hardware part numbers, fault codes,
  a full as-built backup of each, odometer agreement across cluster / PCM / BCM / ABS
  (flags > 20 km mismatch), and battery voltage - one report in `/reports`, with a QR code
  that opens it on a phone.
- **Fault-code history**: every DTC scan and health report appends to `/dtc/history.csv`
  with a timestamp; **Reports & History** shows each code's first/last seen and count.
- **Crash trails**: the last 24 log lines are mirrored into RTC memory; after a panic,
  watchdog or brownout reset they're saved to `/logs/crash_<build>_NNN.txt` and served at
  `/crash`.
- **Phone dashboard**: `http://<tablet>/ui` - vehicle, link + voltage, fault codes, modules
  with part numbers and reports, refreshing every 5 s. Also `/api/state`, `/report?f=`.
- **Shop mode** (Settings): locks programming, code clearing and odometer writes for
  customer use (kept in its own flag so it can't reset saved settings).
- Tablet clock via NTP (Eastern time) for reports and history; `/sdput` lets the factory
  `.ab` be uploaded to `/factory` over WiFi.

## [tablet build 1039] — 2026-12-02

- "Could not reach GitHub" came back with the Bluetooth link up (less internal RAM). All
  mbedTLS allocations now come from PSRAM; the manifest fetch retries 3x; and the error
  now names the actual failure plus free internal RAM instead of a generic message.

## [tablet build 1038 + dongle v0.47] — 2026-12-02

- **"Download corrupted (MD5 mismatch)" on the tablet's GitHub update.** raw.githubusercontent
  caches each path for 5 minutes and ignores query strings, so right after a publish the
  tablet got the old manifest with the new image. The safety check caught it (nothing was
  installed). CI now commits the images first and the manifest second, with
  `tablet_url` / `dongle_url` pinned to the image commit; both devices download from those
  immutable URLs, so manifest and image always match.

## [tablet build 1037] — 2026-12-02

- **Tablet GitHub update failed with "Could not reach GitHub".** The Arduino core forces
  mbedTLS into internal RAM, and with BLE + WiFi + the display running the largest free
  internal block was ~31 KB - too small for a TLS session. mbedTLS now allocates its large
  buffers (>= 2 KB: records, certificates) from PSRAM via `mbedtls_platform_set_calloc_free`
  and small ones internally. Also helps the online VIN lookup.

## [tablet build 1036 + dongle v0.46] — 2026-12-02

First release delivered entirely over the air (GitHub self-update on both devices).

- Tablet: posted UI work is held while an upload is being flashed, so the reboot after a
  WiFi upload is a clean restart instead of an interrupt-watchdog reset.
- Dongle on USB with no OBD power now reports "USB power" (BR_STATUS flag 0x10) instead of
  a meaningless ~1 V reading; the tablet power popup and OLED ticker show it as such.

## [tablet build 1035 + dongle v0.45] — 2026-12-02

**Over-the-air updates that actually work, on both devices.**

Why they were failing: the WiFi upload pages only accepted the bare app image, but the
`_update_0xe000.bin` files used for USB start with 8 KB of boot-selector data (rejected or
mis-flashed OTA), and a browser upload that dropped part-way had to start over.

- **CI publishes `fw-latest`** on every push to main: a one-commit branch with
  `tablet_app.bin`, `dongle_app.bin` and `manifest.txt` (builds, sizes, MD5s, commit).
- **Tablet self-update** (Settings > Firmware updates, or `GET /fw?update=tablet`):
  verified HTTPS (certificate bundle), downloads the whole image into PSRAM with the screen
  and progress bar running, resumes with HTTP Range if the connection drops, checks size +
  MD5 + app header, and only then writes flash (panel stopped for ~10 s) and reboots. An
  interrupted download never touches flash.
- **Dongle self-update** (tablet Settings > Firmware updates via new bridge command
  `BR_FOTA` 0x06, the dongle web page's "Update from GitHub", or `/api/fota?start=1`):
  streams to the OTA slot in a background task with HTTP Range resume (up to 8 drops),
  MD5 + image verified by the updater, progress on the OLED and in `BR_STATUS`.
- **Both upload pages accept any of our images** (app / update_0xe000 / full_0x0): new
  shared `fw_image.h` finds the app inside the file by its image + app-descriptor magic,
  so an S3 bootloader can't be mistaken for it. Host tests + verified on real images.
- **WiFi info popup** (tap the WiFi bars): signal dBm + quality, SSID, router BSSID,
  channel, IP, mask, gateway, DNS, TX power, web page URL, MAC, hostname.
- **Bluetooth info popup** (tap the BT icon): link type, signal dBm, dongle address,
  packet size (MTU), dongle firmware, bus mode, second bus, tablet BT name and MAC.

## [tablet build 1034] — 2026-12-02

- **Top bar icons were being clipped.** The right-hand status cluster was content-sized
  and LVGL measured it before its labels were filled, so it came out ~85 px wide and the
  IP address / WiFi bars (and with 1033, the new voltage) were cut off on the left. The
  cluster now takes the remaining bar width and right-aligns; the voltage box has a fixed
  size. Verified in the host simulator (landscape and portrait). Vehicle name spaced
  away from the title.

## [tablet build 1033 + dongle v0.44] — 2026-12-02

- **Voltage in the status bar.** New bridge message `BR_STATUS` (0x05): the dongle reports
  its own OBD supply (ADC jumper), the PCM's battery reading, second-bus state and mode.
  The tablet polls it quietly every 5 s while linked (no busy bar, never ahead of a user
  job) and shows a lightning icon + volts in the top bar - gold when normal, red below
  11.8 V or above 15 V, `--V` when unknown.
- **Power popup.** Tap the voltage: large reading with a plain-English verdict (low /
  engine off / charging / high), OBD supply and car battery separately, second-bus status,
  dongle mode and how fresh the data is. Closes with the X or the Close button; Refresh
  re-polls.
- **Diagnostics tool had no way back** to the Tools menu; it now has the same
  `< Tools` header as every other tool.

## [dongle v0.43] — 2026-12-02

- **OLED froze after a while (fixed).** The driver counted every I2C error since boot and
  switched the display off after 20 in total, so occasional noise eventually stopped the
  screen (`/api/oled` reported `present:false` on a working display). It now only gives up
  after 40 consecutive failed pages, retries a failed page instead of skipping it, and
  re-detects the display every 5 s if it was lost or plugged in late.
- **Supply calibration hardened.** Only calibrates when the GPIO32 pin reads 1.5-3.25 V
  with the PCM reporting over 11 V, and the ratio is 3.5-9, so an unbridged (floating) pin
  can never be mistaken for a divider.

## [dongle v0.42] — 2026-12-02

**Dongle supply voltage.** The MrDIY board has an "ADC D32" solder jumper that connects a
divider from its 12 V input (max 15.5 V) to GPIO32. With it bridged and
`/api/vsense?on=1` set, the dongle reads its own OBD supply. The divider values are not
published, so the ratio calibrates itself the first time the PCM's battery reading and
the ADC are both available (stored; `?recal=1` to redo, `?ratio=` to set by hand). The OLED
then shows the dongle's own supply (`OBD 12.4V` in the ticker), or `NO OBD` when it is
running from USB only. Without the jumper nothing changes.

Also noted from the board: the **Qwiic** connector is the I2C port (GPIO21/22), so the
OLED can plug straight in with a Qwiic-to-Dupont cable.

## [dongle v0.41] — 2026-12-02

Status screen reworked to the owner's layout:

- **Yellow band = scrolling ticker** in double-size text: date/time, battery volts, IP
  address, WiFi network (or AP), Bluetooth link, firmware version.
- **Power + volts**: plug icon and battery voltage as reported by the PCM (OBD mode 01
  PID 42, polled every 10 s only while the dongle is idle and the car is talking; no voltage
  sensor exists on the dongle itself). Warning icon below 11.8 V, cross when no reading.
- **Data health**: live CAN frames per second on the active bus, or `NO DATA`.
- **Bluetooth: to what** - `FAB TABLET` once the tablet completes the bridge handshake,
  otherwise `device`, with the last bytes of the peer's address.
- **WiFi: who's using it** - last web/API client IP within 60 s, or AP client count.
- **Clock**: NTP when on a network (Eastern time), and the web GUI sets the dongle clock
  from the browser on every page load (`/api/time?epoch=`). Shows uptime until set.
- Display transfer is now per changed page with round-robin flushing, so the ticker never
  starves the rest of the screen.

## [dongle v0.40] — 2026-12-02

**Optional OLED status screen.** A 0.96" 128x64 SSD1306 I2C OLED on SDA=GPIO21 /
SCL=GPIO22 (3V3, GND) shows: firmware version, BLE link and WiFi state (yellow band on
two-colour panels), Vehicle-Safe / Bench mode, bus 1 state, bus 2 state and how many modules
were routed to it, the last UDS target and whether it answered, request/frame counters and
the IP address.

- Self-contained driver (no extra libraries, ~2 KB RAM). The frame is redrawn every
  500 ms and sent one 128-byte page per loop pass (~3 ms), so CAN, BLE and the web server
  are never held up. With no display fitted nothing changes: it is detected at boot and
  otherwise disabled; if the display stops answering, the driver stops using the bus.
- 1.3" SH1106 panels: `/api/oled?sh1106=1`, then reboot. `/api/oled` reports what was found.

## [tablet build 1032] — 2026-12-02

- 7D5 renamed **DACMC** (Digital Audio Control Module C). Confirmed against the owner's two
  FORScan profiles of this car (same HS7T-19C107 hardware / HR3T-14F539-AA software) and
  FORScan community records naming that module DACMC at 7D5. Both FORScan profiles list
  exactly 31 modules, matching the tablet's scan.

## [tablet build 1031] — 2026-12-02

- **Every module has a real name.** The four that only showed an address now read:
  711 TRCM Transmission Range Control (shift-by-wire), 765 OCS Occupant Classification
  (passenger airbag, marked SAFETY), 7B2 HUD Head-Up Display (collision warning lights),
  7D5 ACM2 Audio Control Module 2nd unit (same hardware number as the radio).
- **Part numbers decoded.** The scan now reads both the software number (F188) and the
  hardware number (F113, else F111) from every module. The Modules page shows both, plus a
  plain-English line from the new `ford_part` decoder: component, design year, vehicle
  line and revision (e.g. `Engine computer - 2017 Fusion/Mondeo - rev AZB`). Unknown base
  numbers fall back to the engineering group (`Ford electrical part 14X123`). Tests added.

## [tablet build 1029] — 2026-12-02

Car test of 1028: **all 31 factory modules answer**, with part numbers. DTC scan read all
31. The log only kept the first 16 bytes of each reply, so the codes themselves weren't
identifiable afterwards; every fault code found is now logged in full
(`DTC: <addr> <module> <code> status=<hex> <description>`).

## [tablet build 1028] — 2026-12-02

- **Module list now matches the car.** The factory record for this Fusion lists 31
  modules; the 22 that answered are all on it, and the 3 that didn't (733, 7E1, 7B1)
  are not fitted. The other 9 had simply never been polled. Added: 711, 723 SCMG,
  732 GSM, 765, 776 SCME, 7B2, 7C4/7C6 blind-spot sensors, 7D5. `MAX_MODULES` 32 → 40.

## [tablet build 1027] — 2026-12-02

First car test with dongle v0.39 and the second CAN pair wired: **22 modules answer**
(up from 4), including the IPC, ABS, RCM, PSCM, doors, seats, TCU, cameras and radar.
DTCs read across all 22, and the cluster odometer is reachable.

- **Odometer units.** This cluster's 404C value is in 0.1 km (2733887 = 273,388.7 km);
  the PCM's DD01 reads 273,388 km. The reader now confirms the unit against the PCM and
  scales to match. Programming is refused unless the unit was confirmed, so a wrong unit
  can never write a mileage ten times too high. Regression test added.

## [dongle v0.39] — 2026-12-02

**Bus 2 is fully automatic, like FORScan + vLinker.** No speed to pick.

- On boot, and then every 15 s while idle until found, the dongle sniffs the second OBD
  pair in **listen-only** mode (it cannot transmit or ACK, so it cannot disturb the
  car) at 500k, 125k and 250k, and switches bus 2 on at the speed that carries valid
  frames.
- Module routing stays automatic (bus 1 first, then bus 2, remembered).
- BUS2 pill: `BUS2 AUTO…` (listening), `BUS2 500K · n` (found, n modules routed), or
  `BUS2 OFF`. Tap toggles AUTO/OFF. `/api/bus2?kbps=` still forces a manual speed.

## [dongle v0.38] — 2026-12-02

**Second CAN bus.** The OBD port on the Fusion carries more than one CAN pair; only the
PCM, BCM, APIM and PAM sit on pins 6/14. v0.38 adds a second transceiver (Waveshare
SN65HVD230 board on GPIO17 TX / GPIO16 RX) wired to another OBD pair.

- The ESP32 has one TWAI controller, so the firmware moves it between the two
  transceivers per request. The idle transceiver's TX pin is held recessive.
- Routing is automatic: an unknown module is tried on bus 1, then bus 2; whichever bus
  answers is remembered. Functional 0x7DF and bench mode always use bus 1.
- Every UDS path (tablet BLE bridge, web GUI, built-in as-built tools) is routed, so the
  tablet needs no changes.
- Bus 2 is off by default. Header pill **BUS2** cycles OFF → 500k → 125k → OFF and is
  saved across reboots. API: `/api/bus2?en=1&kbps=500`, `/api/bus2?cycle=1`.
- `/api/status` adds `bus2_enabled`, `bus2_kbps`, `can_bus`, `bus_routes`.

## [tablet build 1026] — 2026-12-02

Second vehicle test, with the 1025 Network Probe. Confirmed working in the car: DTCs now
read **0** (matching FORScan), module part numbers, and as-built read + backup for the
APIM, PAM and full BCM (63 blocks). Fixes for everything else the logs exposed:

- **VIN never read.** The PCM and BCM both returned the VIN, but as a 24-byte record (VIN
  + 7 padding bytes); the parser took the *last* 17 bytes and threw it away. It now takes
  the first valid 17-character VIN run anywhere in the record. Regression test added for
  zero-, space-padded and count-prefixed records (fails on the old parser).
- **Auto-scan on connect never ran.** The job captured the transport before the Connect
  job had linked (null on a first connect), so VIN read + module scan were always skipped
  -> "No vehicle" and `NOVIN_` backup names. Re-fetched after linking.
- **"CAN 22276 kbit/s".** Settings are a raw struct blob; adding fields in 1021 shifted
  the layout under an unchanged magic, so `canKbps` read the old `lastLink` byte + the
  first SSID letter (0x5704). Load now copies only the bytes the file holds (also fixes
  a 1-byte over-read) and clamps every field to a valid value, persisting corrections.
- **PCM as-built "Response too large".** PCM blocks are 128 bytes; cap raised from 120.
  The backup exporter's fixed 6 KB buffer would also have *silently truncated* large
  backups - now heap-allocated and sized for the worst case (`AB_EXPORT_MAX`). Net
  internal RAM is ~4.7 KB lower.
- **Odometer.** The cluster isn't on the dongle's bus, so reading now falls back to Ford
  total-distance DID `DD01` on the PCM, then BCM - labelled "PCM/BCM", read-only.
  Programming is refused unless the value came from the cluster's own DIDs.
- Network Probe also reads `DD01` from the PCM/BCM.

> **Gateway finding:** the probe ruled out routing - a functional wake changed nothing and
> no gateway answers at `716`. The missing modules (cluster, ABS, RCM, steering, HVAC,
> doors, TCU...) live on the vehicle's *other* CAN buses, on different OBD pins. The
> dongle's single transceiver is wired to pins 6/14 only, so reaching them is a hardware
> change (a bus switch / second channel), not firmware.

## [tablet build 1024] — 2026-12-02

Field-bug fixes from the first vehicle test, pinpointed with the 1023 UDS trace.

- **Phantom DTCs fixed.** The scan asked each module for status mask `0xFF`, so modules
  returned every DTC they can report in a "test-not-completed" state (status `0x40`/`0x50`,
  no fault bits) — decoded as bogus `P0011`/`C1001`/… on a car with zero real faults.
  `uds_read_dtcs` now counts a code only when a genuine fault bit is set (`0x2F`:
  testFailed / failedThisCycle / pending / confirmed / failedSinceClear), matching
  FORScan — a clean car reads zero.
- **VIN read hardened.** Try DID `F190` on PCM then BCM, each with an extended-session
  (0x10 03) retry if the default-session read is ignored, before the OBD mode-09 fallback.

> Known limitation (next up): modules behind the gateway (GWM `716`) — the instrument
> cluster `720` (odometer), ABS, RCM, steering, TCU, etc. — don't answer direct requests,
> so the scan sees only the 4 OBD-direct modules and odometer read fails. Needs gateway
> routing. The reboot/bootloop seen in testing was a **brownout** (`reset=9`), i.e. power,
> not firmware.

## [tablet build 1023] — 2026-12-02

On-device diagnostic logger + instrumentation to chase field bugs (no-VIN, bogus
DTCs, odometer/PATS read failures) found during a vehicle test.

### Diagnostics
- `fab_log` — always-on in-PSRAM ring-buffer logger (host-portable). Captures every
  toast, page navigation, job start/result, link connect/disconnect and user marks.
- Retrieve it three ways: `GET /log` (plaintext, any browser), Tools → **Diagnostics
  Log** (on-screen viewer with **Mark event / Save to SD / Clear**), and `/sd` to
  browse/read SD files (as-built backups in `/asbuilt`, saved logs in `/logs`).
- **UDS transport tracing**: every UDS transaction logs addr + request bytes +
  result + first response bytes (`uds_set_trace` hook), so VIN/DTC/odo/as-built
  failures show their raw bytes — pinpoints multi-frame vs addressing vs timeout.

### Fixes / hardening
- `uds_read_dtcs` no longer manufactures codes from a corrupted/truncated multi-frame
  response: it requires the records to fill the payload cleanly and skips null codes
  and zero-status records (a real stored DTC always has a status bit set). This stops
  the bogus "P0011/P0012/…" lists seen on a car that actually has zero DTCs.

> Field bugs still under investigation with the new trace: VIN read, >4-module scan
> (gateway routing), odometer read, PATS key count. Suspected common cause: dongle
> ISO-TP multi-frame reassembly under heavy real-bus traffic (TWAI RX FIFO pressure).

## [tablet build 1022 / dongle v0.37] — 2026-12-02

Dongle firmware added to the repository and documented, CI now builds both devices,
plus the tablet/dongle mode-control work.

### Dongle (Forza C2 gateway, new `dongle/`)
- **Vehicle-safe by default.** All cluster-simulation CAN transmission is gated at a
  single choke-point behind a `g_bench_broadcast` flag that defaults off and is **not
  persisted**, so the dongle boots passive on every power-up — including when plugged
  into a live vehicle. Only UDS tester requests are sent in this mode. (Fixes a live
  incident where the sim broadcast tripped the parking brake / interior lights.)
- **BLE bridge + auto-link.** `FABBR_*` bridge over NimBLE (`FAB-Dongle`, service
  `fab10001…`) so the tablet reaches UDS over Bluetooth; WiFi+BLE coexistence (BT-
  classic memory released, WiFi modem-sleep) lets it hold home-LAN FOTA with the BLE
  link live.
- **Mode toggle** on the dongle web page (VEHICLE-SAFE ↔ BENCH SIM pill,
  `GET /api/benchmode`) and over BLE (`FABBR_MODE`); `/api/status` reports
  `bench_broadcast`.

### Tablet (build 1022)
- Settings → **"Bench simulation broadcast"** switch drives the dongle's mode over
  the BLE bridge (`BR_MODE`); the dongle's current mode is read on connect.
- `BridgeClient::benchMode()` + `plat_dongle_bench_mode()` + `SetDongleMode` job.
- (1021) BLE auto-link to the dongle; auto-VIN + module scan on connect; saved WiFi
  profiles; Resources tab; PATS and SYNC 3 tools; auto-apply as-built presets/bits.

### CI / repo
- `.github/workflows/build.yml` builds the tablet **and** the dongle, and publishes
  OTA, full-`0x0`, and NVS-preserving `0xe000` images for each on version tags.
- README documents the dongle alongside the tablet and the repo's two-device layout.

## [v1.0.0] — Master base (build 1004) — 2026-12-01

First known-good base. Everything below is confirmed working on the
Waveshare ESP32-S3-Touch-LCD-7.

### Display
- Single scanned framebuffer + a separate off-screen draw buffer: LVGL renders
  into the off-screen buffer and only the changed region is copied into the
  framebuffer the panel scans. No buffer swap (no "graphical reset" flash) and
  no in-place render-vs-scan race (no bottom-band corruption).
- Draw buffer kept small (~10 lines) so a large contiguous block of internal
  RAM stays free for the 24 KB AbModule and LVGL (avoids low-memory panics).

### UI
- Paged Modules tab (PREV / NEXT, no scrolling).
- Boot splash needle pivots on the dial hub.
- Build number shown on splash, Settings/About, and `/stat`.

### OTA (wireless firmware update)
- Reboots only once an upload has fully completed; a stalled upload is caught by
  a watchdog and the running image is restored (no bricking).
- The main loop services the upload tightly while flashing, so transfers
  complete fast (~9 s) instead of stalling partway.
- `/stat` reports `fw=<build>` and the compile timestamp for verification.

## [Unreleased]
- **DTCs tab** (v1.1.0): read/decode/clear trouble codes across all modules, a
  vehicle-wide module map, and tap-a-code detail (meaning, causes, fixes).
- **Tools tab** as a launcher:
  - **Odometer** — read and (guarded) program the cluster odometer; auto-detects
    C2 (DID 0x404C) vs CGEA (0x1E00).
  - **Battery (BMS) reset** — manual procedure; module-reset pending a verified
    FORScan capture (RoutineControl helper is in place).
  - **CGEA cluster-swap wizard** — guided Mondeo/MKZ (LP5T-10849) digital-cluster
    retrofit for any CGEA 1.3 car, with a worked Fusion Sport AWD example and the
    saddle-tank fuel-doubling firmware note. (C2 clusters are out of scope here.)
- `uds_routine_control` (0x31) added to the core.

## [build 1005] — 2026-12-01
- Boot logo and splash each held ~0.5 s longer; needle sweep slowed to match.

<!-- Add new entries above this line. -->
