# Changelog

All notable changes to the Ford/Lincoln As-Built Tablet firmware.

The firmware carries an incremental build number (`FW_BUILD` in `src/app/app.h`),
shown on the boot splash (top-right), on Settings → About, and in the `/stat`
endpoint. Bump `FW_BUILD` by 1 on every flash so the running image is always
identifiable. Git tags (`vMAJOR.MINOR.PATCH`) mark released milestones.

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
