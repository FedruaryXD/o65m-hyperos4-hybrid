# REDMI Watch 5 eSIM (`o65m`) Community Tester Verification Guide

> **Scope**: REDMI Watch 5 eSIM (`miwear.watch.o65m`, FW `3.110.078`) **only**. Do not flash on Bluetooth-only or other models.
>
> **Target builds**: `3.110.078_o65m_os4.zip` (public daily driver) and `3.110.078_o65m_os4_private.zip` (debug/power-user build).

---

## 1. Flashing & Boot Verification

1. **Choose the right package**:
   - First-time install from stock `3.110.078`, cross-variant switch, or recovery: use the **full `.zip`**.
   - Same-variant upgrade with verified code + resource baseline: use `*_code_slim.zip`.
2. **Staggered boot & `boot_init`**:
   - Cold-boot the watch. Stock UI appears immediately; Canopus services start staggered (~30–45 s after boot).
   - Verify `/data/app/system/uninstall_app.db` is auto-sanitized by `cpc_boot_init` so the Canopus Store / Manager icons remain visible after reboot.
   - Confirm 2-crash / 90 s safe-mode fuse works: if two abnormal reboots happen within 90 s, the 3rd boot skips third-party modules and lands in stock OS.
3. **MPU persistence across deep sleep**:
   - Leave the watch idle with screen off for >= 5 minutes (no `pmconfig stay normal`).
   - Wake screen and launch a Canopus module (e.g., `sleep_h4` or `o65m_core` Dynamic Pill).
   - Expected: module executes normally without instruction-fault crashes (`xr_mpu_init` reloads Region 1 with `RBAR.XN=0` and `RLAR.PXN=0` on both cold boot and deep-sleep resume; see `analysis/O65M-MPU-DEEPSLEEP-AUDIT.md`).

---

## 2. Canopus Store (`v1.3.0`) & On-Watch eSIM OTA Verification

1. **Open Canopus Store** (`com.canopus.store.release.*.rpk` `v1.3.0`) and verify:
   - Manifest loads via CN reverse proxy primary (`https://store-cf.luomu-theend.xyz/manifest.json`) with seamless fallback to Cloudflare Pages / GitHub Releases.
   - Installed modules sync (`probed` status) without UI stalls or excessive memory pressure.
2. **On-Watch eSIM Incremental Firmware OTA**:
   - Open the OTA check card in Store and verify `/ota/manifest.json` resolves the matching variant (`os4` / `os4_private`).
   - Verify battery gate blocks OTA staging when battery `< 30%`.
   - With battery `>= 30%`, trigger incremental OTA staging and confirm `canopus_store_bridge` performs chunked SHA-256 verification (yielding between chunks so UI/BLE stays responsive), guards against stale `reqId` races, and atomically renames the staged OTA archive.
3. **`disable` / `remove` self-management**:
   - Tap **Disable** on a removable module (e.g., `breath_h4` or `scrollbar`). Confirm status reports `disabled` (or `disabled_reboot` -> reboot to apply) and module stops loading.
   - Tap **Remove** on a test module. Confirm bridge cleans up module resources under `/data/canopus/m.<id>/` and reports `removed` / `removed_reboot`.
4. **`mass_install` bundle flow**:
   - Package a module with `scripts/pack_mass_module.py` (validates ID/version/filename rules, SHA-256 `manifest.json`, rejects symlinks/`.part`/`.tmp`).
   - Deliver the bundle via MASS channel and trigger `mass_install <bundle_filename>`.
   - Confirm files stage into `/data/canopus/m.<id>/` and leftover `.part`/`.tmp` artifacts are GC'd after 6 h by `core_mass_gc.inc.c`.
5. **`-28` crash-breadcrumb quarantine & recovery**:
   - If a module crashes during activation, `canopus_store_bridge` surfaces `last_rc = -28`.
   - Expected Store UI message: auto-quarantined/disabled warning prompting update or uninstall.
   - Recovery: tap **Remove** or install a fixed version, then reboot the watch to clear the quarantine state.

---

## 3. Core Modules Verification

| Module | Version | Key Checks |
| :--- | :--- | :--- |
| **`o65m_core`** | `v1.5.0` | HyperOS 4 60 FPS Control Center animation pipeline & pre-rendered watchface blur, 26 Liquid Glass v2.1 tiles (`battery_around.bin` rim fix), Q12 frosted glass, Dynamic Pill rounded-corner clipping (no black ghost pill), NotifyBridge, firmware version label, and 6 h MASS GC. |
| **`astrolink`** | `v0.1.4` | Rust module (`resident-after-activation`, ABI 2). Confirm activation succeeds BOTH while Canopus Store QuickApp is open (no `-1104`) and during early boot before QuickApp framework starts (no `-1101`); confirm BLE peer discovery and bidirectional LE CoC messaging work without eSIM drops. |
| **`vib_player`** | `v1.1.0` | Rust local speaker music player (`mediad`). Verify local library scan, playlists, cover art, LRC lyrics, companion transfer, and speaker playback (VHAP-to-WAV + MP3/M4A/OGG/WAV). |
| **`audio_probe`** | `v1.0.0` | Direct `mediad` (`Music` / `InMedia1`) speaker probe. Verify 440 Hz 2 s WAV test tone plays cleanly, hard-float volume slider adjusts gain without distortion, pause/resume works, and exit fades out cleanly. |
| **`video_player`** | `v2.1.9` | Hantro x170 H.264/AAC hardware playback & File IPC (`iptv_quickapp`), `probesize` network stream stability, clean `flush eos` teardown, and 600 ms replay cooldown. |
| **`pressure_h4`** | `v1.1.0` | Launches cleanly; reads stock stress history & daily distribution; renders all 4 visual tiers (relax / mild / moderate / severe) + no-data fallback. Zero idle drain when closed. |
| **`breath_h4`** | `v1.1.0` | Launches cleanly; supports 4-4, 4-7-8, and 5-5 cadences across 1/2/3/5 min; smooth visual animation; Canopus ABI 2 haptic pacing fires on phase transitions (when enabled). |
| **`sleep_h4`** | `v2.1.0` | Displays stock sleep stages & efficiency, **7-day sleep trend history**, nocturnal HRV window slicing, and 60 s manual HRV trigger. Verify V6 JSONL snapshot is written to `/data/canopus/m.sleep_h4/sleep_hrv_v6_snapshot.jsonl`. |
| **`cpu_freq`** | `v2.0.0` | Optional `200 / 250 / 333 / 500 MHz` wake `cpufreq_qos`; releases frequency lock on screen off with zero eSIM regressions. |
| **`scrollbar`** | `v7.0.2` | Native LVGL scrollbar toggle; verify clean disable/unload without dangling timers. |
| **`ui_boost.wasm`** | CI-tested | Host tests verify 24-byte NuttX `pollfd` layout and blocking wait on `/dev/uorb/screen_status0` (zero wakeups while screen off). |

---

## 4. Companion Tools Verification

Run locally from the repository root (`python3` stdlib unless noted):

- **`scripts/hrv_open_export.py`** — Offline HRV exporter (`csv`, `json`, `intervals`, `apple_health`, `health_connect`):
  ```bash
  python3 scripts/hrv_open_export.py --input hrv_history.jsonl --format intervals --output wellness.csv
  ```
- **`scripts/hrv_dashboard.py`** — Local HRV analytics dashboard (default `http://127.0.0.1:8766`):
  ```bash
  python3 scripts/hrv_dashboard.py
  ```
- **`scripts/rfcomm_console.py`** — Bluetooth RFCOMM SPP console probe/shell (`UUID 0x1101`, `SCN 5`, see `analysis/O65M-RFCOMM-SPP-CONSOLE.md`):
  ```bash
  python3 scripts/rfcomm_console.py --serial /dev/cu.watch probe
  python3 scripts/rfcomm_console.py --bt-addr AA:BB:CC:DD:EE:FF --channel 5 probe
  ```
- **`scripts/pack_mass_module.py`** — Host-side MASS bundle packager & validator *(note: named `pack_mass_module.py` in this repo)*:
  ```bash
  python3 scripts/pack_mass_module.py --help
  ```
- **`scripts/svg2vmot.py`** — Compile SVG `<path d="...">` keyframes into compact `.vmot` binary vector morph assets or C headers for VelaMotion:
  ```bash
  python3 scripts/svg2vmot.py --from play.svg --to pause.svg --out play_pause.vmot
  ```
- **`scripts/port_q65_assets.py`** — Lossless LZ4 -> RLE/raw HyperOS 4 (`q65`) asset transcoder (`--patch-egmi`, `--patch-whatsapp`, `--patch-drain`, `--patch-misc`, `--extract-watchfaces`, `--extract-rpks`):
  ```bash
  python3 scripts/port_q65_assets.py --help
  ```
- **Pre-release host check**:
  ```bash
  python3 scripts/preflight_o65m.py
  ```

---

## 5. Pass / Fail Checklist

- [ ] **Boot**: Watch boots cleanly; Canopus Store icon survives reboot (`uninstall_app.db` guard).
- [ ] **Deep sleep**: Screen-off >= 5 min followed by wake & module launch succeeds (MPU Region 1 `XN=0`/`PXN=0` persists).
- [ ] **Safe mode**: Abnormal reboot fuse verified (does not brick; skips modules on 3rd boot).
- [ ] **Store v1.3.0 & eSIM OTA**: CN proxy loads manifest; `< 30%` battery gate blocks OTA; `>= 30%` stages with chunked SHA-256 & atomic rename.
- [ ] **Store `disable`/`remove`/`mass_install`/`-28`**: Self-management, USTAR bundle install, and crash quarantine recovery all pass.
- [ ] **Control Center & `o65m_core` v1.5.0**: 26 Liquid Glass v2.1 tiles (`battery_around.bin` rim clean), 60 FPS CC pull-down animation & pre-rendered watchface blur smooth, stock OS 3 widgets intact, zero black ghost pill on Super Island.
- [ ] **`astrolink` v0.1.4**: Activates cleanly both with Store open (no `-1104`) and on early boot (no `-1101`); BLE discovery/LE CoC messaging stable.
- [ ] **`vib_player` v1.1.0 & `audio_probe` v1.0.0**: Speaker output, volume control, pause/resume, and clean fade-out verified.
- [ ] **`pressure_h4` v1.1.0 / `breath_h4` v1.1.0 / `sleep_h4` v2.1.0**: All H4 health modules render cleanly; `sleep_hrv_v6_snapshot.jsonl` verified.
- [ ] **Companion tools**: All tools execute without import/runtime errors (`preflight_o65m.py` exits `0`).
- [ ] **Connectivity**: eSIM cellular, Bluetooth, and GPS/GNSS remain stable during normal wear.

---

## 6. Bug Reporting — What to Capture

When filing an issue at [`https://canopus-store-o65m.pages.dev/feedback/`](https://canopus-store-o65m.pages.dev/feedback/) or GitHub Issues, include:

1. **Firmware variant & tag**: e.g., `os4` or `os4_private`, FW `3.110.078`, release tag (shown in `o65m_core` status page).
2. **Module IDs & versions**: affected module(s) from Canopus Store or `Canopus.toml`.
3. **Exact reproduction steps**: cold boot vs. wake from sleep, Store action taken, or companion CLI command run.
4. **Files / logs (when debug bridge or RFCOMM is available)**:
   - Store bridge status JSON (including `last_rc`, `last_msg`, `reboot_required`).
   - RFCOMM session log (`python3 scripts/rfcomm_console.py --serial /dev/rfcomm0 shell --log session.log`).
   - `sleep_h4` snapshot: `/data/canopus/m.sleep_h4/sleep_hrv_v6_snapshot.jsonl` (redact personal timestamps if desired).
   - Host preflight output: `python3 scripts/preflight_o65m.py --json`.
   - Screenshots (optional 3-tap native screenshot trigger if enabled).

---

## 7. Safe Rollback & Recovery Steps

1. **Single-module rollback (preferred, no reflashing)**:
   - Open **Canopus Store** -> **Disable** or **Remove** the offending module -> reboot watch.
2. **Per-component emergency kill-switches** (debug-enabled builds only):
   - Write `echo 1 > /data/<flag>` and reboot:
     - `/data/no_canopus` — disable entire Canopus framework
     - `/data/no_canopus_store` — disable Store bridge
     - `/data/no_uiboost` — disable `ui_boost`
     - `/data/no_hrv` — disable HRV background daemon
     - `/data/no_frosted_sys` — disable frosted-glass system overlay hook
     - `/data/no_motion_events` — disable VelaMotion event pill listener
3. **Automatic safe mode**:
   - Two abnormal reboots within 90 s trigger safe mode on the 3rd boot, skipping all third-party modules.
4. **Full firmware rollback**:
   - Flash the previous known-good **full** `.zip` (never a slim delta when crossing versions/variants) or stock `3.110.078.zip` recovery package.

---

## 8. Control Center Liquid Glass v2.1 & Stock OS 3 Widgets Verification (`o65m_core v1.5.0`)

> **Default release status**: Production `os4` / `os4_private` builds keep **stock OS 3 widgets** for layout stability and apply **HyperOS 4 Liquid Glass v2.1** to all 26 Control Center tiles (including the `battery_around.bin` rim fix). Opt-in Phase 1 OS 4 `.res` widget porting remains available via `scripts/port_os4_widgets.py` (`--port-os4-widgets [--os4-widgets-groups <all|health|weather|media|sports|time>]`).

1. **Control Center 60 FPS Pipeline & Liquid Glass v2.1 (`o65m_core v1.5.0`)**:
   - Pull down Control Center from the watchface: verify smooth 60 FPS entrance/exit animation, crisp crystal rim on all 26 tiles, clean `battery_around.bin` ring border, and pre-rendered watchface blur backdrop without frame drops or flicker.
2. **Stock OS 3 Widgets & Super Island Glass**:
   - Swipe through negative-one-screen widgets (Activity, HR, Weather, Sleep, Media): confirm clean stock OS 3 rendering with zero `112×128` blue block artifacts (`v1.4.13+` disables the `112×128` widget `S:` intercept).
   - Switch tracks or expand/collapse the Media Super Island: confirm rounded-corner frosted glass clips cleanly with zero residual black pill ghosting.
3. **Optional Phase 1 OS 4 `.res` Widget Build Checks** (only when built with `--port-os4-widgets`):
   - Verify all 5 groups (`health`, `weather`, `media`, `sports`, `time`), RTL mirroring (Arabic/Hebrew), and light/dark OLED contrast.

## AstroLink 0.1.4 device checks (pending)

Use Store 1.3.0 and a Hybrid build containing the matching Supervisor and bridge. Record firmware, Store and module versions with each result.

- Install with Store open. Launch a new client and check that the native API exists. Registration detail 105 alone does not confirm publication. Check for 203 and call getCapabilities.
- Hide and reopen Store while waiting. An earlier response for the same version must not be accepted. Selecting an already installed version should inspect status without activating it.
- Close the last BLE session, drain its completion, reopen a session and check timeouts. Compare idle power after cleanup and check eSIM coexistence.
- If the watch restarts unexpectedly, stop testing and export Crash and Canopus logs. Check whether Store shows isolation (-28) or rollback (-22). Keep any available request ID, result state, Supervisor error and activation error.
