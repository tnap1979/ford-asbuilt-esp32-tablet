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

## [build 1005] — 2026-12-01
- Boot logo and splash each held ~0.5 s longer; needle sweep slowed to match.

<!-- Add new entries above this line. -->
