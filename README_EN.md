# mhw-tas v1.1.1 (`mhw_tas_boot.dll` + `rng_tas.dll` & `mhw_tas_studio.exe`)

> **[Getting Started Guide (Read First)](docs/GETTING_STARTED_EN.md)** | **[中文快速上手指南](docs/GETTING_STARTED.md)** | [中文 README](README.md) | [English User Manual](docs/USER_MANUAL_EN.md) | [中文使用手册](docs/USER_MANUAL.md) | [Determinism Notes](docs/DETERMINISM_NOTES.md)

Deterministic Tool-Assisted Speedrun (TAS) runtime engine and standalone Dear ImGui frame-table editor for **Monster Hunter: World — Iceborne** (Steam 15.23, Build `15539686`), built on the MIRA ([`mhw-rng`](https://github.com/Miraboreasyu/mhw-rng)) microkernel with first-class integration for [`mhw-overlay`](https://github.com/Miraboreasyu/mhw-overlay), [`mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres), and [`Better-IN-Q`](https://github.com/Miraboreasyu/Better-IN-Q).

> **New to `mhw-tas`? Start with the [Getting Started Guide](docs/GETTING_STARTED_EN.md)** for the full multi-mod stack matrix (including how & why to pair **`mhw-dynres`**), exact installation tree, DX11 settings, first-launch log checklist, and 5-minute workflows.

---

## What's New in v1.1.1

### v1.1.1 Refinements & Latest Additions
- **Configurable Opening CG Skip Delay & Tape-Authoritative Pre-F0 Determinism**:
  - Added persistent **`auto_skip_cg_delay`** (`0..3600` ticks, default `0`) configurable via `TAS -> Config` (slider + `0T / 20T / 25T / 30T` presets), `$rng tas config auto_skip_cg_delay <N>`, or `mhw_tas.ini` to wait `N` skippable cutscene ticks before triggering auto-skip.
  - **Per-Tape Recording & Replay Enforcement**: Recordings and blank `Restart F0` latches stamp exact opening CG policy (`auto_skip_cg` — auto-skip, manual skip, or unskipped `auto_skip_cg = 0` — plus `cg_skip_delay_ticks`) into `.mtas` `[meta]`. During playback, `verify`, or tape restarts, the engine pre-locks `targetFps_` in `BeginRestartSequence`, enforces the tape's own CG skip policy regardless of live UI settings, and blocks live manual CG skip inputs to eliminate pre-F0 timing drift.
- **Auto-Close Overlay Panel on Live `TakeOver`**:
  - Clicking `TakeOver` in `TAS -> Play` or pressing `Alt+F6` now closes the overlay drawer automatically so live gameplay focus returns immediately (`Splice [P]` keeps the drawer open for frame-by-frame authoring).

### Core v1.1.0 Milestones
- **DX11 Path P1 0-ULP Real-Time Rewind & 5 Savestate Slots (`mhw_tas_boot.dll` + `src/state_runtime/`)**:
  - Pre-`MtMain` boot segregation DLL **`mhw_tas_boot.dll`** (81 byte-verified hook prologues, 16-byte atomic CAS safe, zero collision with `rng_tas.dll`, imports `KERNEL32.dll` only) isolating heap slots (`Slot 0x21/0x22`) and epoch refcounts before engine allocator init.
  - Full **0-ULP frame-accurate Rewind** (`-1F` / `-10F` / `-60F` / `-300F` / arbitrary frame / marker / first-desync jump) and **`S1..S5` Savestates** under DX11; gracefully falls back to `DX12:RERUN` mode under DX12 (recording, playback, Turbo FF, Studio, and Rerun-to-Frame remain fully functional).
  - Configurable checkpoint RAM budget (`256..4096 MB`, UI presets `512 / 1024 / 2048 MB`), keyframe interval (`15..600 F`, UI presets `30 / 60 / 120 F`), and opt-in dangling-pointer diagnostic scan (`rewind_diag_scan`).
- **Studio-Parity In-Game 6-Sub-View Overlay Drawer + 4 HUD Widgets + 12 Global Hotkeys ([`mhw-overlay`](https://github.com/Miraboreasyu/mhw-overlay) ABI v1)**:
  - **6 Sub-Views**: `Play` (Transport, `S1..S5`, Smart Jump, Slow-Mo, `Tape` dropdown picker, Better-IN-Q loadout binding), `Step` (all 11 `stepuntil` predicates + full Pause Input Latch), `Frames` (Mini Piano-Roll, quick frame editor, Undo/Redo, Markers), `RNG` (live seed/THK/Crit/GS Sweetspot, MIRA CLI, FP/Desync, Branches & Rolling Backups), `Info` (full player/GS & monster part telemetry built for **Pinned Read-Only** monitoring), and `Config` (FPS, AutoRec, AutoSkip, CG Skip Delay, JoinBlock, FF, MT, Rewind, HUD toggles, Hotkeys).
  - **4 Individually Hideable Combat HUD Layers**: `Frame & Rewind` (default ON), `Monster HP & Gauge` (default ON), `Monster Action` (opt-in), and `Input Viewer` (opt-in), with `ScrollLock` Clean Screenshot support.
  - **12 Zero-Collision Global Hotkeys** (`F6` 1-tap Pause & Open directly into `TAS -> Play` / 2nd tap Resume & Close, `Pause`, `F7`, `F8`/`Shift+F8`, `PageDown`/`Shift+PageDown`/`PageUp`, `F5`/`Shift+F5`, `Alt+F6`, `Alt+F8`), toggleable in-game and customizable in `mhw_tas.ini` `[hotkeys]`.
- **31 Byte-Verified Engine Hooks + 1 MIRA RNG Pre-Hook + Patch P1**:
  - Adds `sMhMain::move`, `WwiseQueue1::drain`, `sMhCamera::move`, and `sMhRender::updateDynamicResolution` freeze hooks for rock-solid rewind boundaries and 0-ULP coexistence with [`mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres).
- **Expanded Offline Verification**: **67/67 offline unit, IPC, rewind & overlay UI regression suites PASS**, plus 81/81 boot hook + 31/31 TAS hook byte-level prologue verification.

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

## Installing v1.1.1 Release Archives

Download the two clean archives from [Releases](https://github.com/Miraboreasyu/mhw-tas/releases):

1. **`mhw-tas-plugin-v1.1.1.zip`**
   - Contains **only** the two game-loaded DLLs:
     - `nativePC/plugins/mhw_tas_boot.dll` (pre-`MtMain` boot segregation DLL)
     - `nativePC/plugins/mhw_rng/rng_tas.dll` (MIRA TAS runtime sub-plugin)
   - Extract directly into `<GameDir>\`.
2. **`mhw-tas-studio-v1.1.1.zip`**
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

:: 4. Verify all 81 boot hook prologues, zero collisions & KERNEL32.dll-only imports
python boot\verify_boot_prologues.py

:: 5. Run all 67 offline unit, IPC, rewind & overlay regression suites
::    (Set MHW_TEXT_BIN=path\to\text_1523.bin to verify all 31 hook prologues byte-for-byte)
run_tests.bat

:: 6. Build and verify clean v1.1.1 release archives under dist\
python tools\package_release.py
python tools\package_release.py --check
```

---

## License

Licensed under the [MIT License](LICENSE). See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for third-party component attributions.
