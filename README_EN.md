# mhw-tas v1.2.0 (`mhw_tas_boot.dll` + `rng_tas.dll` & `mhw_tas_studio.exe`)

> **[Getting Started Guide (Read First)](docs/GETTING_STARTED_EN.md)** | **[中文快速上手指南](docs/GETTING_STARTED.md)** | [中文 README](README.md) | [English User Manual](docs/USER_MANUAL_EN.md) | [中文使用手册](docs/USER_MANUAL.md) | [Determinism Notes](docs/DETERMINISM_NOTES.md)

Deterministic Tool-Assisted Speedrun (TAS) runtime engine and standalone Dear ImGui frame-table editor for **Monster Hunter: World — Iceborne** (Steam 15.23, Build `15539686`), built on the MIRA ([`mhw-rng`](https://github.com/Miraboreasyu/mhw-rng)) microkernel with first-class integration for [`mhw-overlay`](https://github.com/Miraboreasyu/mhw-overlay), [`mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres), and [`Better-IN-Q`](https://github.com/Miraboreasyu/Better-IN-Q).

> **New to `mhw-tas`? Start with the [Getting Started Guide](docs/GETTING_STARTED_EN.md)** for the full multi-mod stack matrix (including how & why to pair **`mhw-dynres`**), exact installation tree, DX11 settings, first-launch log checklist, and 5-minute workflows.

---

## What's New in v1.2.0

### v1.2.0 Latest Features
- **Hunter-Following Replay Free-Orbit Camera (`FreeCam`)**:
  - Disabled by default (`freecam_enable = 0`); opt in via `$rng tas freecam on`, Overlay `Play` / `Config`, Studio toolbar `FreeCam -> Enable`, or `freecam_enable = 1` in `mhw_tas.ini`. During TAS replay — `Playing` at 1x / slow-mo and `Paused` from Play (`PAUSED [PLAY]` / blank `Paused`) — moving the physical **Right Stick**, dragging the **Mouse** (after an anti-desk-bump threshold of 8 counts within 150 ms), or scrolling the **Mouse Wheel** detaches the render view into a hunter-following orbit camera. It is automatically bypassed in `Idle`, `Recording`, `PAUSED [REC]`, `Verify10`, `Turbo`, `Restarting`, and live multiplayer. It never mutates `.mtas` tape frames or recorded gameplay inputs, and the `uMhCamera` simulation camera stays 100% deterministic; only the `sCamera::Viewport[0]` render matrices are overridden and restored each frame.
  - **Controls**: Physical **Right Stick** / **Mouse** drag rotates orbit yaw and pitch around the hunter; **Mouse Wheel** zooms the orbit distance (`80..3500 cm`, with no terrain collision); pressing physical **`R3`** (or the configurable hotkey `[hotkeys] key_freecam_reset`, UI `Reset View`, or `$rng tas freecam reset`) immediately snaps back to the recorded camera with a clean TAA/motion-blur camera cut.
  - **Determinism & View-Only Session Guard**: Rotating or zooming while **`Paused`** snapshots and restores `cUnit` MoveLine cull masks (`0 ULP` simulation impact), so unpausing continues bit-exact replay. Detaching while actively **`Playing`** marks the current replay run as a view-only camera session (`FREECAM:VIEW`) because live-tick camera-frustum visibility/LOD side effects can occur; `Take Over Record`, `SaveStateSlot`, `RebaselineFp`, Rewind Ring capture, and `.fp.bin` overwrite on `SaveTape` are guarded until a clean `Play` restart, `Rewind`, or `LoadSlot`. Setting `freecam_pause_only = 1` restricts detach strictly to `Paused` frames so active `Playing` can never be tainted.
  - **CLI & INI**: `$rng tas freecam [status|on|off|toggle|reset|pause_only <0|1>|invert_y <0|1>|sens <mouse> [stick] [zoom]|mouse <0.01..2.0>|stick <20..720>|zoom <1.02..1.50>]` (aliases `fc` / `free_cam`; `pause_only` / `invert_y` also accept `on|off|toggle|status`), plus `$rng tas config freecam_*`. `mhw_tas.ini` keys: `freecam_enable` (default `0`), `freecam_pause_only`, `freecam_invert_y`, `freecam_mouse_sens` (default `0.12`), `freecam_stick_sens` (default `160` d/s), `freecam_zoom_step` (default `1.12`), and `[hotkeys] key_freecam_reset`.
  - **Overlay & Studio UI**: The in-game overlay `Play` and `Config` views expose FreeCam toggles/controls, `Reset Cam (R3)` / `Reset View (R3)`, and `FREECAM` / `FREECAM:VIEW` status pills (`FC:VIEW` compact in `Config`); `mhw_tas_studio.exe` adds a toolbar `FreeCam` popup (Enable, Pause-Only, Invert Y, Reset View).
- **Rewind / LoadSlot Stability & Tape-Path Fixes**:
  - Expanded `mhw_tas_boot.dll` segregation to **99** hooks: `sShareRecord` -> `Slot 0x21`; `sWwiseDriver` soundbank lifecycle -> `Slot 0x22`; `sMhRender` dynamic RT cache -> `Slot 0x21` with untracked resource loading; and `nDraw::Material` embedded `nTimeline` / `MaterialAnimation::Work` sub-allocations -> `Slot 0x21`; plus a `512 MB` / `8192`-slab zombie FIFO with `Slot 0x0C` preservation.
  - Included Havok `hkLargeBlockAllocator` (`0x051FC390..0x051FC540`) in Rewind `.bss` snapshots alongside `Slot 0x17`, and hardened Win32 UTF-8 <-> Wide tape path conversion buffers.
- **Experimental Embedded `.mtas` Loadout / Items / Radial / Food / Options (No Better-IN-Q Required for Applying)**:
  - **Explicitly experimental**: tapes may embed self-contained Base64 + framed-CRC32 sections: `[equip]` (weapon type/ID, bowgun mods, kinsect, special upgrades, augments, armor & levels, charm, mantles & upgrades, decorations, plus optional weapon layered/pendant/custom parts/Safi awaken, layered IDs & pigments), `[items]` (24 pouch items, 16 ammo entries, 40 item-bar slots, 40 ammo-bar slots, 4 radial wheels x 8 slots, radial names, and active pad/PC wheel), `[item_hide]` (`0x190` bytes / 3200 visibility bits), `[food]` (8 meal stat ints), and `[options]` (`0x80`-byte `cUserData` options block with masked synchronization of determinism-critical fields).
  - **No Better-IN-Q dependency for applying embedded playback data**: applying embedded gear/items/radial/food/options during playback **does not require Better-IN-Q** and works even on saves that do not own the gear, decorations, augments, pouch items, or collab gestures (e.g., Witcher Igni). Temporary scratch slots unlock collab gestures (Witcher Igni / FF14 Dragoon Jump / RE etc.) in memory before quest departure / early pre-HUD and restore them automatically. Note: `-r` / automated restarts still rely on Better-IN-Q, and `stamp biq` naturally requires Better-IN-Q to capture a BIQ set.
  - **Zero permanent save mutation & safe defaults**: all embedded data is applied temporarily in memory through scratch slots and restored automatically on quest exit, world leave, native restore, or `stop`; no permanent save changes are made. Runtime toggles are not persisted in `mhw_tas.ini`: `Apply` is ON by default, `Items/Radial` is ON by default, `Embed on Rec` is ON by default, while **`Layered` / `apply_layered` defaults to OFF** so your own layered armor, weapon layered appearance, and pendant are preserved; enable it explicitly to apply tape cosmetics and pigments.
  - **Coexistence with Better-IN-Q**: when embedded `[food]` is active, the plugin suppresses Better-IN-Q's global meal override for that session via an ephemeral `PatchSessionConfig` sending `food = -1`; **`BetterINQ.ini` is never modified**, so the tape's meal is not overwritten.
  - **Exact entry points**: console `$rng tas equip [status]` (alias `loadout`), `$rng tas equip stamp [tape]` (aliases `attach` / `save`), `$rng tas equip biq [setId|auto] [tape]` (alias `frombiq`), `$rng tas equip clear [tape]` (alias `remove`), `$rng tas equip on|off`, `$rng tas equip layered on|off`, `$rng tas equip items on|off`, and `$rng tas equip record on|off`; Overlay `Embedded Tape Loadout` exposes `Stamp Live` / `Stamp BIQ Set` / `Clear Embedded` and `Apply` / `Layered` / `Items/Radial` / `Embed on Rec`; Studio `Embedded Tape Loadout:` exposes `Stamp Live -> Tape` / `Stamp from BIQ -> Tape` / `Clear Embedded` with the same checkboxes.
  - **Critical cross-save determinism warning**: when replaying a tape across different save files, determinism-critical in-game gameplay options must match strictly, including **Camera Distance**, **Dash Controls**, **Auto-Sheathe**, **Directional Control Type**, **R1/R2 Swap**, **camera style/tracking**, etc. `[options]` attempts automatic temporary masked synchronization of determinism-critical options (without touching HUD, damage numbers, vibration, button prompt icons, etc.), but it is not a guaranteed fallback; if cross-save desync still occurs, manually verify and align these in-game options first.
- **Hub Warmup QuickReset & Frame-0 `uEnemy` Inactive-Slot Cleanup**:
  - Added persistent **`hub_warmup_quickreset`** (`0/1`, default `1`; parser alias `hub_warmup`) and `$rng tas hub_warmup [on|off|status]`: for Hub-origin `Play` / `RerunTo` (with `.fp.bin`), Hub-origin `Verify10`, and loadout-change `ResetToHub -> HubApplyLoadout`, the engine chains a one-time Hub warm-up entry into an immediate homogeneous in-quest `QuickReset` (`setId = -1`) targeting 0-ULP Hub-origin vs QuickReset parity.
  - The Frame-0 sync barrier now runs `ResetActiveEnemiesF0StateSEH`, non-destructively cleaning inactive `uEnemy` animation slots (`motId == -1` only), lazy-collision inactive nodes, and dead/duplicate active entries while preserving active motion slots and timers.
- **Playing Sub-mm ULP Tolerance & Signed-ULP Hex Diagnostics**:
  - Added persistent **`play_ulp_tolerance`** (`0/1`, default `1`; parser alias `ulp_tolerance`) and `$rng tas ulp_tolerance [on|off|status]`. Only **`Playing`** tolerates finite float-rounding drift up to **`0.005 cm`** (`plPos` / `emPos`), with a near-zero ULP false-positive guard and sub-field integrity checks (discrete actions/flags/HP/RNG/quest timer/stamina/Frostcraft/head-break state); **`Verify` remains strictly 0-ULP**.
  - Added signed-ULP hex diagnostics `field=0xEXP->0xACT(ulp=+N,d=...)` (for example `plPos.x=0x44E9C81F->0x44E9C822(ulp=+3,d=...)`) and canonicalizes `-0.0/+0.0`.
- **Atomic Tape Rename**:
  - Added `$rng tas rename <new_name>` (active tape) or `$rng tas rename <old_name> <new_name>` (aliases `ren` / `mv`), atomically moving `.mtas` plus optional `.fp.bin` (rolling back `.mtas` if `.fp.bin` move fails), supporting case-only renames, rejecting collisions, and promoting `auto/` tapes to manual names; allowed only while `Idle` / `Paused` and not AutoRec.
  - Overlay `TAS -> RNG -> Branches & Tapes` offers `Ren Cur` and per-tape `Ren` (inline `OK` / `X`); Studio offers `Rename Cur` and per-tape `Ren` (inline `OK` / `Cancel`).
- **Infrastructure & Release Engineering**:
  - Added the Profile A exact-capture service API in `include/mhw_tas_capture_api.h` (service `mhw.tas.capture`, API v1) with fixed post-main-move / cmd-ctrl / move-line / contacts / pre-active-tick callbacks.
  - Hook engineering migrated to the `mhw_hook` submodule (`third_party/mhw_hook`); `mhw_tas_boot.dll` now carries **99** byte-verified hooks plus an exit-time `MtScalableAllocator::operator delete` (`MtScalableAllocator_HeaderDelete`) guard preventing `MtDefaultAllocator::Free` from reading `[ptr - 0x10]` for boot header-page pointers.
  - Added GitHub Actions rolling `nightly` builds that compile plugin + Studio, run offline tests, package nightly archives, and publish a prerelease; tagged Release archives remain **`mhw-tas-plugin-v1.2.0.zip`** and **`mhw-tas-studio-v1.2.0.zip`**.
  - Added persisted `play_end_mode` (`pause` / `end_quest` / `continue`, default `pause`), configurable via `TAS -> Config -> On Play End`, Studio `End:Pause` / `End:Quest` / `End:Unfrz`, or `$rng tas play_end`.

### Previous-Cycle Enhancements (CG Policy & Live TakeOver)
- **Configurable Opening CG Skip Delay & Tape-Authoritative Pre-F0 Determinism**:
  - Added persistent **`auto_skip_cg_delay`** (`0..3600` ticks, default `0`) configurable via `TAS -> Config` (slider + `0T / 20T / 25T / 30T` presets), `$rng tas config auto_skip_cg_delay <N>`, or `mhw_tas.ini` to wait `N` skippable cutscene ticks before triggering auto-skip.
  - **Per-Tape Recording & Replay Enforcement**: Recordings and blank `Restart F0` latches stamp exact opening CG policy (`auto_skip_cg` — auto-skip, manual skip, or unskipped `auto_skip_cg = 0` — plus `cg_skip_delay_ticks`) into `.mtas` `[meta]`. During playback, `verify`, or tape restarts, the engine pre-locks `targetFps_` in `BeginRestartSequence`, enforces the tape's own CG skip policy regardless of live UI settings, and blocks live manual CG skip inputs to eliminate pre-F0 timing drift.
- **Auto-Close Overlay Panel on Live `TakeOver`**:
  - Clicking `TakeOver` in `TAS -> Play` or pressing `Alt+F6` now closes the overlay drawer automatically so live gameplay focus returns immediately (`Splice [P]` keeps the drawer open for frame-by-frame authoring).

### Core v1.1.0 Milestones
- **DX11 Path P1 0-ULP Real-Time Rewind & 5 Savestate Slots (`mhw_tas_boot.dll` + `src/state_runtime/`)**:
  - Pre-`MtMain` boot segregation DLL **`mhw_tas_boot.dll`** (99 byte-verified hook prologues, 16-byte atomic CAS safe, zero collision with `rng_tas.dll`, imports `KERNEL32.dll` only) isolating heap slots (`Slot 0x21/0x22`) and epoch refcounts before engine allocator init, with an exit-time guard for the boot header-page allocator `operator delete` path.
  - Full **0-ULP frame-accurate Rewind** (`-1F` / `-10F` / `-60F` / `-300F` / arbitrary frame / marker / first-desync jump) and **`S1..S5` Savestates** under DX11; gracefully falls back to `DX12:RERUN` mode under DX12 (recording, playback, Turbo FF, Studio, and Rerun-to-Frame remain fully functional).
  - Configurable checkpoint RAM budget (`256..4096 MB`, UI presets `512 / 1024 / 2048 MB`), keyframe interval (`15..600 F`, UI presets `30 / 60 / 120 F`), and opt-in dangling-pointer diagnostic scan (`rewind_diag_scan`).
- **Studio-Parity In-Game 6-Sub-View Overlay Drawer + 4 HUD Widgets + 12 Global Hotkeys ([`mhw-overlay`](https://github.com/Miraboreasyu/mhw-overlay) ABI v1)**:
  - **6 Sub-Views**: `Play` (Transport, `S1..S5`, Smart Jump, Slow-Mo, `Tape` dropdown picker, Better-IN-Q loadout binding), `Step` (all 11 `stepuntil` predicates + full Pause Input Latch), `Frames` (Mini Piano-Roll, quick frame editor, Undo/Redo, Markers), `RNG` (live seed/THK/Crit/GS Sweetspot, MIRA CLI, FP/Desync, Branches & Rolling Backups), `Info` (full player/GS & monster part telemetry built for **Pinned Read-Only** monitoring), and `Config` (FPS, AutoRec, AutoSkip, CG Skip Delay, JoinBlock, FF, MT, Rewind, HUD toggles, Hotkeys).
  - **4 Individually Hideable Combat HUD Layers**: `Frame & Rewind` (default ON), `Monster HP & Gauge` (default ON), `Monster Action` (opt-in), and `Input Viewer` (opt-in), with `ScrollLock` Clean Screenshot support.
  - **12 Zero-Collision Global Hotkeys** (`F6` 1-tap Pause & Open directly into `TAS -> Play` / 2nd tap Resume & Close, `Pause`, `F7`, `F8`/`Shift+F8`, `PageDown`/`Shift+PageDown`/`PageUp`, `F5`/`Shift+F5`, `Alt+F6`, `Alt+F8`), toggleable in-game and customizable in `mhw_tas.ini` `[hotkeys]`.
- **31 Byte-Verified Engine Hooks + 1 MIRA RNG Pre-Hook + Patch P1**:
  - Adds `sMhMain::move`, `WwiseQueue1::drain`, `sMhCamera::move`, and `sMhRender::updateDynamicResolution` freeze hooks for rock-solid rewind boundaries and 0-ULP coexistence with [`mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres).
- **Expanded Offline Verification**: **71/71 offline unit, IPC, rewind, overlay UI, embedded-loadout & FreeCam regression suites PASS**, plus 99/99 boot hook + 31/31 TAS hook byte-level prologue verification.

### Core Foundation (from v1.0.0)
- Deterministic `30..240` FPS (`60`, `90`, `120`, `144`, `165`, `240`) virtual clock and full multi-device input capture & replay (gamepad, 102-action KBM + UI bitmaps, hotbars, mouse wheel, zero-parallax `uMhCamera` pitch/yaw sync).
- **Turbo Tier-2 Render-Skip (`ffmode skip`) + Deterministic Scope-MT (`ffmt tier1a|tier1b`, `ff_mt_1x = auto`)** and **Wwise Queue1 backpressure**.
- **Symmetric Frame-0 Sync Barrier**, `AutoRec` rolling capture, solo `joinblock`, self-contained `.mtas` v1 format, and `.fp.bin` 6-class first-divergence diagnostics.
- **Standalone TAS Studio (`mhw_tas_studio.exe`)**: 64 KB Seqlock SHM + overlapped Named Pipe RPC live attach (plus offline `.mtas` editing), 22-column virtualized Piano Roll, Undo/Redo, `CAM(N-1)->Act(N)` head auto-aim & shortest-arc ramps, branch comparison, and Rerun-to-Cursor.
- **Clean Release Binaries**: both `mhw_tas_boot.dll` and `rng_tas.dll` import `KERNEL32.dll` only; developer diagnostics are compiled out in Release builds.

---

## Prerequisites (Summary)

> See the **[Getting Started Guide](docs/GETTING_STARTED_EN.md)** for the full mod matrix, [`mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres) setup, exact directory tree, and troubleshooting.

1. **Game Version**: *Monster Hunter: World — Iceborne* Steam 15.23 (Build `15539686`). **DirectX 11 (`DirectX12Enable=Off`) strongly recommended** for full Path P1 0-ULP rewind & `S1..S5` savestates.
2. **Required Stack**: Stracker's Loader (`dinput8.dll`), `!CRCBypass.dll`, **patched SharpPluginLoader (`winmm.dll`)**, and [`mhw-rng`](https://github.com/Miraboreasyu/mhw-rng) (`mhw_rng.dll`; patched `winmm.dll` is bundled at the root of `mhw-rng` release zips).
   - **Why patched `winmm.dll` is required**: `MonsterHunterWorld.exe` loads `dinput8.dll` dynamically **after** `setDefaultAppAllocator` has already initialized `sAllocatorTable[1]`, so Stracker's Loader alone loads `mhw_tas_boot.dll` too late (`kBootTooLate` -> DX11 Rewind & Savestates disabled, Rerun-Only fallback). Because `winmm.dll` is statically imported at process startup, **SharpPluginLoader's patched `winmm.dll`** (which also fixes the title-return `ResizeBuffers` `WndProc` input freeze) preloads `dinput8.dll` early enough for `mhw_tas_boot.dll` to hook before `MtMain`.
3. **Strongly Recommended Companions**:
   - [`mhw-overlay`](https://github.com/Miraboreasyu/mhw-overlay) (in-game 6-sub-view TAS drawer, 4 combat HUDs, and 12 global hotkeys)
   - [`mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres) (GPU-timestamp dynamic resolution scaling for locked live target FPS — 100% 0-ULP determinism safe and auto-yields `F10` to `mhw-overlay`)
   - [`Better-IN-Q`](https://github.com/Miraboreasyu/Better-IN-Q) (`[Api] Enabled=1` and `Whitelist=tas.*.dll,rng_tas.dll` in `BetterINQ\BetterINQ.ini`)

---

## Installing v1.2.0 Release Archives

Download the two clean archives from [Releases](https://github.com/Miraboreasyu/mhw-tas/releases):

1. **`mhw-tas-plugin-v1.2.0.zip`**
   - Contains **only** the two game-loaded DLLs:
     - `nativePC/plugins/mhw_tas_boot.dll` (pre-`MtMain` boot segregation DLL)
     - `nativePC/plugins/mhw_rng/rng_tas.dll` (MIRA TAS runtime sub-plugin)
   - Extract directly into `<GameDir>\`.
2. **`mhw-tas-studio-v1.2.0.zip`**
   - Contains `mhw_tas_studio.exe` only.
   - Extract to any folder and launch directly (optionally pass `--tape path\to\tape.mtas` or `--pid <pid>`).

---

## Quick Start

- **In-Game (with `mhw-overlay`)**: Press **`F6`** to pause & jump straight into `TAS -> Play` (press `F6` again to resume & close), pick a tape in the `Tape` dropdown, click `Rec -r` / `Play -r`, rewind with `F8`, save/load `S1` with `Shift+F5`/`F5`, or splice live with `Alt+F6` (auto-closes panel); press **`F10`** for the unified `Overlay` / `DynRes` drawer.
- **MIRA Console (`~`)**:
  ```text
  $rng tas record -r my_tape
  $rng tas stop
  $rng tas verify 2 my_tape --ff-all
  ```
- **Desktop Editor**: Launch `mhw_tas_studio.exe` to auto-attach to `MonsterHunterWorld.exe` for deep Piano-Roll editing and branch comparison.

---

## Building & Testing from Source

Requires MSVC x64 Build Tools (`vcvars64.bat`, C++17).

```bat
:: 1. (Optional) Sync pure-C ABI SDK headers into include\
sync_sdk.bat

:: 2. Build Release build\rng_tas.dll (TAS_DEV_TOOLS=0) and build\mhw_tas_boot.dll
build.bat

::    Or build the developer variant & deploy
build.bat --dev --deploy

:: 3. Build standalone build\mhw_tas_studio.exe
studio\build_studio.bat

:: 4. Verify all 99 boot hook prologues, zero collisions & KERNEL32.dll-only imports
python boot\verify_boot_prologues.py

:: 5. Run all 71 offline unit, IPC, rewind, overlay, embedded-loadout & FreeCam regression suites
::    (Set MHW_TEXT_BIN=path\to\text_1523.bin to verify all 31 hook prologues byte-for-byte)
run_tests.bat

:: 6. Build and verify clean v1.2.0 release archives under dist\
::    (mhw-tas-plugin-v1.2.0.zip / mhw-tas-studio-v1.2.0.zip)
python tools\package_release.py
python tools\package_release.py --check
```

---

## License

This project uses the custom source-available **MIT + NO ANTHROPIC License (`MITNA-Strict-1.0`, SPDX: `LicenseRef-MITNA-Strict-1.0`)**; see [LICENSE](LICENSE). It reproduces the unmodified MIT text and adds NA-STRICT-1.0 restrictions. It is **not an OSI-approved open-source license and is not plain MIT**. Third-party component attributions are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
