# mhw-tas v1.0.0 (`rng_tas.dll` & `mhw_tas_studio.exe`)

> [中文 README](README.md) | [中文使用手册](docs/USER_MANUAL.md) | [English User Manual](docs/USER_MANUAL_EN.md) | [Determinism Notes](docs/DETERMINISM_NOTES.md)

Deterministic Tool-Assisted Speedrun (TAS) runtime plugin and standalone Dear ImGui frame-table editor for **Monster Hunter: World — Iceborne** (Steam 15.23, Build `15539686`), built on top of the MIRA (`mhw_rng`) plugin ecosystem.

---

## Highlights in v1.0.0

- **27 Byte-Verified Engine Hooks + 1 MIRA RNG Pre-Hook + Patch P1**:
  - Locks fixed simulation delta across selectable `30..240` FPS (`60`, `90`, `120`, `144`, `165`, `240`) with phase-aligned virtual clock registers (`mWallFrame`/`mWallMs`), eliminating real-time QPC drift.
  - Full multi-device input capture & replay: XInput/DirectInput gamepad (`cPad[0/1/Merged]` + hold timers), full 102-action KBM + 64-bit UI bitmaps, `F1..F4`/`1..8` hotbar slots, `cPlayerCommandController` 46-bit commands/sticks, mouse buttons/wheel, and zero-parallax native `uMhCamera` pitch/yaw synchronization.
  - **Turbo Tier-2 Render-Skip (`ffmode skip`) + Deterministic Scope-MT (`ffmt tier1a|tier1b`, plus 1x `ff_mt_1x = off|auto|on`)**: safely neutralizes heavy GPU draw/clear/blit and post-FX compute commands on non-preview Turbo frames in `sRender::dispatchRenderWorkers` (preserving `System_CopyToBackBuffer` previews and DX12 barriers), while raising worker threads strictly inside verified pure scopes. Defaults to **`ff_mt_1x = auto`** for 1x recording/playback—automatically latching one-way for the session with an in-game chat notice when CPU overload threatens real-time pacing—while keeping `verify` 1x trials strictly 1T serial for cross-verification.
  - **Wwise Queue1 Backpressure**: filters stateless spatial audio telemetry (`op 4/5/6/17`) on non-preview fast-forward frames to prevent audio queue saturation at high speedup factors.
  - **Symmetric Frame-0 Sync Barrier (`f0_anchor = "ctrl"`)**: clears camera wall-probe rings, auto-framing springs, 50-frame `dt` rings, shoulder-lead IIR, easing lerp anchors, stale `cpAnimationLayer` slots, and lazy weapon collision `cNode`s at the first controllable quest frame.
  - **AutoRec & Solo Join-Block**: optional `autorec on` rolls fresh seeds and records consecutive attempts into `tas/auto/` with bounded pruning; `joinblock` temporarily locks hosted quest/lobby sessions during active solo TAS runs.
  - **Self-Contained `.mtas` v1 Format & `.fp.bin` Desync Diagnostics**: stores `[meta]`, `[betterinq]`, `[rng]` (`master_seed`, embedded `[thk_preset_body]`, `crit_mode`/`rate`, `sweetspot_mode`), `[markers]`, and lossless RLE `[inputs]`; `verify` compares 64-byte per-frame fingerprints across 2–100 consecutive restarts with 6-class first-divergence diagnosis.
  - **Standalone TAS Studio (`mhw_tas_studio.exe`)**: connects live via 64 KB Seqlock shared memory and overlapped Named Pipe RPC (or edits `.mtas` files offline), providing a virtualized 22-column Piano Roll (with separate clickable action buttons, `DU/DR/DD/DL`, `ST/BK`, clickable `Hotbar`, `KBM/Mouse` popup editor, and `Marker` columns), Undo/Redo, Step Latch, `CAM(N-1)->Act(N)` head auto-aim & shortest-arc ramps, 11-predicate `stepuntil`, branch comparison, and one-click in-memory Rerun-to-Cursor.
- **Clean Release Binary**: developer diagnostics (`prof`, `probe`, `autoverify.ini`) and test seams are compiled out in Release builds; Release `rng_tas.dll` imports `KERNEL32.dll` only.

---

## Prerequisites

1. **Game Version**: *Monster Hunter: World — Iceborne* Steam 15.23 (Build `15539686`).
2. **MIRA (`mhw_rng.dll`) & Companion Plugins**:
   - Install core `mhw_rng.dll` and `BetterINQ.dll` under `<GameDir>\nativePC\plugins\`.
   - Install MIRA sub-plugins (`rng_tas.dll`, and optional `rng_thk.dll` / `rng_crit.dll`) under `<GameDir>\nativePC\plugins\mhw_rng\`.
   - If using SharpPluginLoader (`winmm.dll`), use the patched `winmm.dll` that fixes `ResizeBuffers` `WndProc` hook-chaining loops on resolution/title transitions.
3. **Better-IN-Q API Whitelist** (required for `-r` / `restart` / `verify` / `rerun` automated quest restarts):
   - Add the following to `<GameDir>\nativePC\plugins\BetterINQ\BetterINQ.ini`:
     ```ini
     [Api]
     Enabled=1
     Whitelist=tas.*.dll,rng_tas.dll
     ```

---

## Installation

Extract the two v1.0.0 release archives:

1. **`mhw-tas-plugin-v1.0.0.zip`**
   - Contains `nativePC/plugins/mhw_rng/rng_tas.dll` only.
   - Extract directly into your MHW game folder `<GameDir>\` so the DLL lands at `<GameDir>\nativePC\plugins\mhw_rng\rng_tas.dll`.
2. **`mhw-tas-studio-v1.0.0.zip`**
   - Contains `mhw_tas_studio.exe` only.
   - Extract to any folder and run it directly (optionally pass `--tape path\to\tape.mtas` or `--pid <pid>`).

> See [English User Manual](docs/USER_MANUAL_EN.md) for the complete walkthrough, CLI command reference, `.mtas` specification, and troubleshooting guide.

---

## Quick Start

1. Launch MHW and prepare a solo quest.
2. Open the MIRA console (`~`):
   - Restart cleanly into Frame 0 and begin recording:
     ```text
     $rng tas record -r my_tape
     ```
   - Stop and save (`nativePC\plugins\mhw_rng\tas\my_tape.mtas` + `.fp.bin`):
     ```text
     $rng tas stop
     ```
   - Verify multi-trial determinism under Turbo fast-forward:
     ```text
     $rng tas verify 2 my_tape --ff-all
     ```
3. Run `mhw_tas_studio.exe` to auto-attach to `MonsterHunterWorld.exe` for visual frame editing, conditional stepping, camera ramping, branch comparison, and in-memory reruns.

---

## Building & Testing from Source

Requires MSVC x64 Build Tools (`vcvars64.bat`, C++17).

```bat
:: 1. (Optional) Sync the 7 C ABI SDK headers into include\
sync_sdk.bat

:: 2. Build Release build\rng_tas.dll (TAS_DEV_TOOLS=0)
build.bat

::    Or build the developer variant (enables prof/probe/autoverify.ini) & deploy
build.bat --dev --deploy

:: 3. Build standalone build\mhw_tas_studio.exe
studio\build_studio.bat

:: 4. Run all 64 offline unit & IPC verification suites
::    (Set MHW_TEXT_BIN=path\to\text_1523.bin to also verify all 27 hook prologues byte-for-byte)
run_tests.bat

:: 5. Build and verify release archives under dist\
python tools\package_release.py
python tools\package_release.py --check
```

---

## License

Licensed under the [MIT License](LICENSE). See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for third-party component attributions.
