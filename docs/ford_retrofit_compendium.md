# Ford / Lincoln Module Retrofit Compendium

A working reference of **as-built change-sets, part numbers, and procedures** for the most
common Ford/Lincoln module retrofits on CGEA 1.2 / 1.3 / C1MCA architectures. Pairs with the
CyanLabs master as-built database (55 modules, 5,157 bit definitions) — that gives bit
*meanings*; this gives the *change-sets and procedures* that make a retrofit actually work.

> Values below are compiled from CyanLabs guides and marque forums (F150Chief, Explorer/
> F150/Mustang/Lightning forums, FORScan spreadsheets). Treat every value as a **starting
> point to verify against the target car's own as-built** — options differ by model, year,
> region (US vs CA), and trim. Always back up a module before writing, and verify checksums.

---

## 0. The universal workflow (every retrofit)

1. **Pull the car's stock as-built by VIN** from Ford: `https://www.motorcraftservice.com/AsBuilt/`
   — enter VIN, Download File. This is your original backup and the baseline.
2. **Get a donor as-built**: find a VIN of a same-year, similarly-equipped car that *already
   has the feature*, and pull its as-built for the module you're changing. This is the single
   most reliable source of correct values (far better than guessing bits).
3. **Compare** old vs donor with AsBuiltCompare (`compulsivecode.com/Project_AsBuiltCompare.aspx`)
   or the device's diff, and apply only the deltas.
4. **Back up** the module on-device (As-Built → read → Backup) before writing.
5. **Write** only changed blocks, then **read back to verify** (the device does this).
6. After infotainment swaps that phone home (SYNC 3 over Wi-Fi), the module change is reported
   to Ford servers — keep your original as-built file.

**Line format reminder:** `MMM-BB-LL  nibbles`, e.g. `7D0-02-02 xxxx *xxx xxxx`. Block/line are
decimal; the `*` marks the nibble that holds the setting. The feature bits live in the data
bytes; the trailing byte shown is the text checksum (recomputed on write).

---

## 1. SYNC 1/2 (MyFord Touch) → SYNC 3 retrofit (APIM 7D0)

**Hardware:** SYNC 3 APIM, SYNC 3 touchscreen (8.4" or 4"), USB hub + conversion harness,
GPS antenna (nav only), bezel. SYNC 2 mounting brackets carry over. Screen must match the
car — there are incompatible SYNC 3 screen variants.

**APIM part numbers:** base `14G370` (with display/front) and `14G371` (the comms/voice unit,
often the back-side number). NAV vs non-NAV is **hardware** — a non-nav APIM cannot be made to
navigate by as-built alone. Rough map from forum compilations:
- Non-NAV examples: `HL3T-14G370-GBD`, `14G370-FBD/FCB/KBA`.
- NAV examples: `14G370-CM/BM/FCD/KCA`, `HS7T-14G370-GFD` (3.4), `HP5T-14G371-CAG`.
- **Your APIMs:** `JM5T-14G370-HKC` (MY18, nav-capable, SYNC 3.0 era → Telenav nav),
  `LN1T-14G371-NCB` (MY20, SYNC 3.4 → NNG nav).
- **Your USB hub:** `HC3T-14F014-DB` (SYNC 3 USB hub/media module — pairs with the above).

**Core as-built (set to match a donor; key lines):**
- `7D0-01-02` nibble 2 — **Navigation / USB2 / Rear EFP**. `0` = nav off; `2` = Nav (Telenav
  Common HMI, SYNC 3.0); `4` = Nav (NNG External HMI, SYNC 3.4). *Enabling nav on a non-nav
  APIM throws errors.*
- `7D0-07-xx` — GPS/navigation antenna + positioning config. **Wrong values here cause "GPS
  wandering"** after a SYNC 2→3 swap (common gotcha). Match the donor exactly.
- `7D0-01-01` — audio (DSP/Sony, SDARS/SiriusXM), **reverse camera & parking-sensor display**.
- `7D0-02-01` / `7D0-03-01` — SYNC theme/skin (e.g. `0B` = Explorer theme) and brand UI.
- `7D0-04-01` — Bluetooth pairing name + ambient-light menu color.
- Pull the donor from a **SYNC 3 model year** (e.g. a 2017 Explorer, not a 2016 which was
  still SYNC 2).

---

## 2. Reverse / backup camera + 360 (APIM 7D0, IPMA 706, IPMB 7B1, BCM)

**Backup camera (SYNC 3):**
- `7D0-01-01` — enable Reverse View Camera + parking-sensor display. Verified example on a
  MY16 w/ SYNC 3: `2330 6105 C052` (camera + auto night-mode + auto-dim). Another report used
  `x3xx x1xx xxx`.
- `7D0-01-02` — if camera won't auto-switch on reverse, this nibble often needs `8` → `9`.
- **Camera won't auto-pop on reverse** (APIM not seeing reverse): check APIM reverse-trigger
  bits *and* that the IPC/BCM is broadcasting reverse. On SYNC 2→3 into C1 cars the APIM
  translates CGEA↔C1 messaging; park-assist fix reported via **BCMii `726-01-06` `1`→`9`**.
- Bed/aux camera showing wrongly: disable in `7D0-01-01` and check IPMA.

**360 / split-view (IPMA 706, IPMB 7B1):** 360 needs the image processors; examples (Lightning):
`706-01-01`, `706-01-02`, `706-02-02`, `706-16-01` (front-camera-on-sensor fix: if value 0–7,
add 8 hex). These are highly platform-specific — match a donor with the exact camera package.

---

## 3. TCU / FordPass (SYNC Connect) retrofit (TCU 754, APIM 7D0, BCM 726, IPC 720, GWM)

**Modem part numbers:** base `14G087` and `14G229` are **identical and interchangeable**
(SYNC Connect modem). **US and Canada TCUs differ in Block 5 data — not cross-compatible.**
Your TCU: `LN15-14G229-BE` (MY20-era). 3G→4G upgrade uses a 4G TCU + antenna kit (FSA 21B09).

**As-built change-set (the classic F150Chief recipe):**
- **APIM — tell it a TCU exists:** `7D0-02-02 xxxx *xxx xxxx` → `8` to `9`.
- **APIM — TCU is hotspot-capable** (if equipped): `7D0-02-03 *xxx` → `0` to `4`.
- **BCM — enable factory remote start** (car must be equipped/programmed): `726-22-02 xxx1 xxxx xxxx`
  (older `726-19-01`: `0148` = enabled, `0047` = disabled).
- **IPC — add Remote Start menu** to the cluster: `720-02-02 xxxx Axxx`.
- **GWM (gateway)** — update firmware and set its as-built to match the donor TCU's vehicle, or
  FordPass auth won't complete (U0198 / no modem ESN / U2100 symptoms).
- **TCU** — program the TCU as-built (US block-5 data set) after firmware update.
- **FordPass activation:** remove the vehicle from the FordPass account/app first, clear app
  cache, allow it to process server-side (do this the day before), then re-authorize.

---

## 4. Analog → digital instrument cluster (IPC 720)

**Key constraint:** FORScan/most tools **cannot write some IPC blocks live** (e.g. `720-07-01`
is reported REJECTED). The reliable path is to **order the cluster pre-programmed to your VIN
and mileage** (Tasca/dealer: give them your VIN + current mileage), or load a **donor VIN's
as-built** pulled from Motorcraft.

**Odometer:** the cluster accepts **increases only** (anti-rollback). Match true mileage; you
cannot lower it. On the device this is the Odometer tool (CGEA DID `0x1E00`, C2 `0x404C`).

**Option lines (examples, vary by platform/year):**
- `720-02-02 xxxx **zz` — IPC options: `00` = disabled, `AA` = enabled, `FD` = + climate
  control, `FE` = + climate + heated steering wheel.
- `720-02-01` — open/close master enable, massage-seat timeout (w/ modules 712/713).
- `720-01-03` (11–15MY) — climate seats / HSW variant packing (e.g. `FC27` = climate seats +
  HSW). *(This is the same family as the Fusion Sport cluster retrofit values.)*
- Some digital-cluster swaps zero out `720-13-01 / 720-14-01` lines and reload a donor config.
- **Mustang digital cluster** (2018+ into 2015–2018) part numbers: `JR3Z-10849-JB` (auto MPH),
  `-LB` (manual MPH), `-KB` (auto KPH), `-MB` (manual KPH), `KR3Z-10849-NK` (Bullitt). Needs
  the 3-switch wheel + cluster bezel.
- **CGEA Fusion/MKZ digital cluster** (Mondeo `LP5T-10849-CA`): see the device's Cluster-Swap
  wizard; verified 2017 Fusion Sport AWD 720 set is built in.

---

## 5. Remote start, lighting & comfort (BCM 726, IPC 720)

- **Remote start enable:** `726-22-02 xxx1` (enable) or `726-19-01` `0148`/`0047`; add the
  cluster menu with `720-02-02 xxxx Axxx`.
- **Ambient lighting / door-keypad menu / units** live in `7D0-01-02` (nibble 4: ECALL region +
  miles/feet vs miles/yards + ambient-light availability + door keypad).
- Lighting, locks, fuel senders, TPMS/tire size, BLIS: BCM 726 (see the CyanLabs BCM database);
  door modules 740/741 for global windows, mirrors, BLIS LEDs.

---

## 6. PATS / key programming (BCM 726 config; PCM/BCM security access)

- PATS config is **read-only visible** in the BCM as-built: `726-39-01` (timed security access
  allowed), `726-47-01` (key read feature), `726-41-01` (immobilizer transceiver type).
- **Adding a key with 2 existing keys** = the manual owner's-manual ignition sequence (no tool).
- **Erase-all / add with <2 keys** needs PATS **security access** (seed → incode/outcode). The
  incode is computed by a licensed source (FORScan Extended, Autel, Ford as owner); a tool can
  **relay** it but the seed→key algorithm itself is proprietary and not reproduced here.

---

## 7. Adaptive cruise control (CCM 764, ABS 760, IPC 720, BCM 726, IPMA 706, PCM 7E0)

ACC needs the **radar sensor fitted** and a **radar alignment/calibration** (FORScan "Calibrate
Cruise Control Sensor" on a level surface, or a dealer) — as-built alone won't do it.

- Load a **donor VIN's CCM (764) as-built**. Values vary by model; forum examples:
  `764-01-01 0918 0101 0292`, `764-01-02 016F`, and the `764-02-02/03/04` lines must **duplicate
  the ABS (760) VIN hex** (marked `++++` in the F150 spreadsheets).
- Set **cruise type to Adaptive** in the IPC (720) and BCM (726); one ABS report flipped the
  last line `0001` → `0601`.
- **IPMA (706-01-01)** changes for ACC / lane-keep (e.g. `...9xxx 69E7`).
- **Start FORScan with a NEW profile** so it detects the just-added CCM (the single most common
  "CCM not showing up" fix).
- **U0401 / U2100** persist until the PCM/CCM as-built matches a factory-ACC donor; on diesels the
  factory-ACC trucks have module `7E0` present in the as-built where non-ACC don't.

## 8. Blind spot (BLIS) + Cross-Traffic Alert (SODL/SODR, DDM 740, PDM 741, IPC 720, BCM 726)

Needs **BLIS mirrors** (or the lens + door-harness wiring) and the two **Side Object Detection**
radar modules **SODL / SODR** (rear corners). Program to a BLIS-equipped donor across:
- **IPC (720)** — enable the BLIS feature/warnings.
- **DDM (740) / PDM (741)** — `740/741-04-01` drives the mirror BLIS LEDs (e.g. `F400`); on Edge-
  type cars the door module (DCMB) triggers the lights.
- **SODL / SODR** — a new module needs **PMI + as-built match**, then a module reset; they throw
  VIN-mismatch + missing-DCMB DTCs until configured.
- Some 2020+ Super Duty need an **FDRS "Enable BLIS/CTA"** routine in addition to as-built.
- BLIS radar part family: `EM2Z-14C689-A` (SOD module); door-module BLIS variants differ by trim.

## Bonus: common one-liner tweaks (BCM/IPC/door)

- Door-ajar chime: IPC `720-01-02 xx1x` (enabled) / `xx0x` (disabled).
- DRL as parking lights: BCM `726-26-02 x1xx`.
- Disable door-lock horn honk: BCM `726-38-02 xxx1` → `xxx0`.
- Rear axle ratio: BCM `726-12-01` (ratio in hex, e.g. `013B` = 3.15).
- Door module enable (global open/close): DDM `740-05-01` (`1` disabled, `9` open, `D` open+close).

## Module address quick reference (11-bit OBD-II IDs)

| Addr | Module | Addr | Module | Addr | Module |
|---|---|---|---|---|---|
| 706 | IPMA (fwd camera/LKA) | 726 | BCM/BdyCM | 754 | TCU (FordPass modem) |
| 714 | Heated steering wheel | 727 | ACM (radio) | 760 | ABS/ESC |
| 716 | GWM/SECM (gateway) | 730 | PSCM (EPAS) | 764 | CCM (ACC radar) |
| 720 | IPC (cluster) | 733 | HVAC | 783 | DSP (amp) |
| 721 | VDM (adaptive susp) | 736 | PAM (park aid) | 7A7 | FCIM (center stack) |
| 724 | SCCM (stalks/wheel) | 737 | RCM (airbags) | 7B1 | IPMB (360 cam) |
| 740/741 | Driver/Pass door | 744 | Driver seat | 7D0 | APIM (SYNC) |
| 751 | RTM (keyfob RF/TPMS) | — | — | 7E0 | PCM (engine/trans) |

## Part-number prefix → model year (Ford convention)

`G`=2016, `H`=2017, `J`=2018, `K`=2019, `L`=2020, `M`=2021, `N`=2022, `P`=2023 (first letter of
the prefix). Base number (middle) = the assembly (14G370 APIM, 14G229 TCU, 14F014 USB hub,
10849 IPC); suffix = revision/variant.

## Authoritative sources to keep handy

- Ford stock as-built by VIN — `motorcraftservice.com/AsBuilt`
- CyanLabs as-built databases & SYNC 3 retrofit guides — `community.cyanlabs.net`
- AsBuiltCompare tool — `compulsivecode.com/Project_AsBuiltCompare.aspx`
- Marque forums for donor values: F150 (F150Chief's SYNC Connect guide), Explorer, Mustang6G,
  F150 Lightning FORScan threads, Fiesta ST camera thread.
