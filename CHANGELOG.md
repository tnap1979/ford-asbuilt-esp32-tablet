# Changelog

All notable changes to the Ford/Lincoln As-Built Tablet firmware.

The firmware carries an incremental build number (`FW_BUILD` in `src/app/app.h`),
shown on the boot splash (top-right), on Settings → About, and in the `/stat`
endpoint. Bump `FW_BUILD` by 1 on every flash so the running image is always
identifiable. Git tags (`vMAJOR.MINOR.PATCH`) mark released milestones.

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
