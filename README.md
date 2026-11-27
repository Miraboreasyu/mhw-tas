# mhw-tas (`rng_tas.dll`)

Standalone MIRA v3.5 deterministic TAS runtime plugin for **Monster Hunter: World — Iceborne** (Steam 15.23, Build 15539686).

## Architecture

- **7 Quiescence-Safe Atomic Detours** (all 16-byte aligned, CAS-patched, hot-reload safe with relay chaining and in-flight drain):
  1. `sMain::updateTiming` — fixed 60 Hz deterministic delta, canonical virtualized wall-clock, single-thread lock (`+0xCC=1`/`+0xD0=1`), Pause / Frame-Step / 0-overshoot Auto-Pause, Turbo Tier-1 fast-forward, exact-60 Hz `1/N` Slow-Mo, Frame-0 Sync Barrier, and `verify` determinism gate.
  2. `sUnit::sortMoveLine` — suppresses QPC-driven unit reordering while TAS determinism is active.
  3. `sMhPad::move` — captures/injects `cPad[0]`, `cPad[1]`, and merged `cPad`, silences rumble during pause/replay/turbo/slow-mo, blocks physical pad input during pre-Frame-0 playback/verify restarts, and auto-skips skippable opening quest cutscenes (`sEventDemo` Path A/B).
  4. `sMhKeyboard::move` — captures/injects full 102-action PL + 64-bit UI bitmaps and `F1-F4`/`1-8` shortcut bar inputs while keeping the MIRA `~` console responsive.
  5. `cPlayerCommandController::update` — pre-original mouse delta zeroing and exact command/stick overwrite.
  6. `uMhCamera::move` — pre-original camera delta zeroing, terrain auto-pitch suppression, and native force-sync (`+0xA08/+0xA0C/+0xA10`).
  7. `sMhMouse::move` — captures/injects PL + UI mouse buttons/wheel, isolates raw mouse buttons (`+0x4C..+0x58`), equalizes cursor positions, and restores active input device state.
- **Zero Hook Pollution**: no DirectX/`Present`, `WndProc`, `WH_KEYBOARD`, `MtRandom`, or `HitDispatch` hooks.
- **Minimal Binary Surface**: exports only `MhwRngPlugin_GetInfo`, `MhwRngPlugin_Init`, and `MhwRngPlugin_Shutdown`; imports only `KERNEL32.dll`.

## Prerequisites

- **MIRA (`mhw_rng.dll` v3.5+)** installed in `<GameDir>\nativePC\plugins\`.
- **Better-IN-Q (`BetterINQ.dll` with ApiV1)** configured with `[Api]` `Enabled=1` and `Whitelist=tas.*.dll` in `<GameDir>\nativePC\plugins\BetterINQ\BetterINQ.ini` for automated Frame-0 quest restarts.
- **MSVC x64 Build Tools** (`vcvars64.bat`, C++17).

## Build, Deploy & Test

```bat
:: Optional: sync MIRA SDK headers from sibling ..\mhw_rng
sync_sdk.bat

:: Build build\rng_tas.dll
build.bat

:: Build and deploy to <GameDir>\nativePC\plugins\mhw_rng\rng_tas.dll
:: (set MHW_GAME_DIR to override the default Steam install path)
build.bat --deploy

:: Run all 18 offline verification suites
:: (set MHW_TEXT_BIN to an unpacked 15.23 .text dump for Test 1 prologue verification)
run_tests.bat
```

## In-Game CLI (`$rng tas <cmd>`)

| Command | Description |
| :--- | :--- |
| `status` | Show engine mode, frame counter, FF/Slow-Mo state, Hook #0 health, Better-IN-Q status, AutoSkipCG, and live telemetry |
| `probe` | Dump Phase-0 runtime diagnostics and singleton/offset health |
| `config [auto_skip_cg on\|off]` | Query or persist `mhw_tas.ini` settings |
| `record [-r] [name]` | Start recording immediately or after a Frame-0 Better-IN-Q restart (`-r`) |
| `play [-r] [name]` | Play loaded/named `.mtas` tape immediately or after Frame-0 restart (`-r`) |
| `stop` | Auto-save unsaved recording, restore engine overrides, and return to `IDLE` |
| `pause` / `resume` / `step [N]` | Freeze `sMain`, resume, or advance exact `+N` simulation frames |
| `ff [-r <name>] [frame\|marker\|off]` | Toggle or run Turbo Tier-1 fast-forward to an exact frame/marker or full tape |
| `slow <N>` | Exact-60 Hz `1/N` slow-motion cadence (`1..60`) |
| `restart [questId] [pause\|rec\|play]` | Trigger Better-IN-Q Frame-0 Sync Barrier |
| `verify [N] [name] [--ff\|--ff-all]` | Run `N` (`2..100`, default `10`) consecutive restarts comparing every 64B frame fingerprint (`verify10_report.txt`) |
| `latch <status\|clear\|btn\|hotbar\|stick\|cam>` | Arm pause-time input latch (pad, `F1..F4`/`1..8` hotbar, sticks, camera) |
| `save [name]` / `load [name]` | Queue main-thread `.mtas` + `.fp.bin` save/load under `nativePC\plugins\mhw_rng\tas\` |
| `help` | Print command summary |

## Unattended Verification Launcher

Run multi-trial headless verification from a command prompt:

```bat
tools\run_verify.bat <tape> [trials] [compare|all|off] [quest_id|noexit] [noexit]
```

Examples:

```bat
:: 2 trials (Trial 1 @ 1x vs Trial 2 @ Turbo Tier-1), clean auto-exit on completion
tools\run_verify.bat p1_smoke 2 compare 66845

:: 10 trials all @ Turbo Tier-1, keep game open on completion
tools\run_verify.bat p1_v2 10 all 66845 noexit
```

Exit codes: `0` = all trials passed 0-diff, `1` = divergence / abort / timeout, `2` = invalid arguments or environment error.
