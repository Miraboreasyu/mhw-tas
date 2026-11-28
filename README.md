# mhw-tas (`rng_tas.dll` & `mhw_tas_studio.exe`)

Standalone MIRA v3.5 deterministic TAS runtime plugin and external Dear ImGui frame-table editor for **Monster Hunter: World — Iceborne** (Steam 15.23, Build 15539686).

## Architecture

- **8 Quiescence-Safe Atomic Detours + 1 MIRA RNG Pre-Hook** (all 16-byte aligned, CAS-patched, hot-reload safe with relay chaining and in-flight drain):
  1. `sMain::updateTiming` — fixed 60 Hz deterministic delta, canonical phase-aligned virtual wall-clock, true single-thread lock (`+0xCC=1`/`+0xD0=1`), Pause / Frame-Step / 0-overshoot Auto-Pause, Condition-Gated Stepping, scoped Turbo Tier-1 fast-forward, exact-60 Hz `1/N` Slow-Mo, Frame-0 Sync Barrier, and `verify` determinism gate.
  2. `sUnit::sortMoveLine` — suppresses QPC-driven unit reordering while TAS determinism is active.
  3. `sMhPad::move` — captures/injects `cPad[0]`, `cPad[1]`, and merged `cPad`, silences rumble during pause/replay/turbo/slow-mo, strips unfocused `0xFFFFFFFF` overlay lockouts, blocks physical pad input during pre-Frame-0 playback/verify restarts, and auto-skips skippable opening quest cutscenes (`sEventDemo` Path A/B).
  4. `sMhKeyboard::move` — captures/injects full 102-action PL + 64-bit UI bitmaps and `F1-F4`/`1-8` shortcut bar inputs while keeping the MIRA `~` console responsive.
  5. `cPlayerCommandController::update` — pre-original mouse delta zeroing and exact 46-bit command/stick overwrite.
  6. `uMhCamera::move` — pre-original camera delta zeroing (preserving shoulder-lead IIR parity), terrain auto-pitch suppression, and native force-sync (`+0xA08/+0xA0C/+0xA10`).
  7. `sMhMouse::move` — captures/injects PL + UI mouse buttons/wheel, isolates raw mouse buttons (`+0x4C..+0x58`), equalizes cursor positions, and restores active input device state.
  8. `cpObjCollision::consumeContacts` (+ MIRA pre-hook at `RVA 0x012DF4E9`) — zero-write combat-context scoping to isolate ambient prop collision tie-breaks (`'AMB0'`) and generic weapon sweetspot (`1.03x` GS/LS) tie-break control (`'SWSP'`).
- **Companion RNG Interop & Self-Contained `.mtas` Tapes**:
  - Integrates with MIRA v3.5 services `"mhw.thk"` v1 (`rng_thk.dll` v1.5.0+) and `"mhw.crit"` v1 (`rng_crit.dll` v1.1.0+) plus generic weapon sweetspot control (`$rng tas sweetspot`).
  - Bundles active THK presets verbatim inside `.mtas` (`[thk_preset_body]` with `| ` line prefixes) alongside `thk_custom_cmd`, `crit_mode`/`crit_rate`, and `sweetspot_mode` for single-file cross-machine reproducibility.
- **Dual-Channel IPC + External TAS Studio (`mhw_tas_studio.exe`)**:
  - Read channel: 64 KB Seqlock shared memory (`Local\MHW_TAS_SHM_<pid>`) publishing live 60 Hz GS/Fatalis telemetry, status, latch, sweetspot stats, first divergence, and a 256-slot 64 B fingerprint ring.
  - Write channel: overlapped length-prefixed binary Named Pipe RPC (`\\.\pipe\mhw_tas_ctrl_<pid>`, 27 opcodes) strictly dispatched on the game main thread (`KERNEL32.dll`-only, zero new runtime DLL imports).
  - External standalone C++ Dear ImGui (`v1.91.9b-docking`, MIT, vendored under `studio\third_party\imgui\`) + Win32/DirectX 11 editor supporting live attach, offline `.mtas` editing, virtualized Piano-Roll frame editing (`Y/B/A/X/LB/RB/LT/RT/L3/R3` + Undo/Redo), degree-accurate camera ramp interpolation (shortest-arc across `±180°`), one-click Auto-Aim Fatalis Head (`CAM(N-1)->Act(N)`), 11-predicate Condition-Gated Stepping, Pause Input Latch, seamless `Take Over` / `Splice [P]` recording continuation, `Branches` fork & side-by-side milestone comparison, and one-click `Modify F[K] -> Re-run to F[K+off]` in-memory testing.
- **Zero Hook Pollution**: no DirectX/`Present`, `WndProc`, `WH_KEYBOARD`, `MtRandom`, or `HitDispatch` hooks in `rng_tas.dll`.
- **Minimal Runtime Binary Surface**: `rng_tas.dll` exports only `MhwRngPlugin_GetInfo`, `MhwRngPlugin_Init`, and `MhwRngPlugin_Shutdown`; imports only `KERNEL32.dll`.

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

:: Build standalone external editor build\mhw_tas_studio.exe
studio\build_studio.bat

:: Run all 36 offline & IPC verification suites
:: (set MHW_TEXT_BIN to an unpacked 15.23 .text dump for Test 1 prologue verification)
run_tests.bat
```

## Launching TAS Studio

Run `build\mhw_tas_studio.exe` directly (works both attached live to `MonsterHunterWorld.exe` and offline on `.mtas` files):

```bat
:: Launch Studio (auto-attaches to MonsterHunterWorld.exe when running)
build\mhw_tas_studio.exe

:: Optional CLI switches
build\mhw_tas_studio.exe --tape path\to\tape.mtas
build\mhw_tas_studio.exe --pid <mhw_pid>
```

Studio hotkeys (when not typing in a text field): `Space` (Pause/Resume), `F`/`G`/`H` (`+1F`/`+5F`/`+10F`), `Ctrl+Z` (Undo), `Ctrl+Y` (Redo), `Ctrl+S` (Save).

## In-Game CLI (`$rng tas <cmd>`)

| Command | Description |
| :--- | :--- |
| `status` | Show engine mode, frame counter, FF/Slow-Mo state, Hook #0 health, Better-IN-Q status, AutoSkipCG, sweetspot stats, and live telemetry |
| `probe` | Dump Phase-0 runtime diagnostics and singleton/offset health |
| `config [auto_skip_cg on\|off]` | Query or persist `mhw_tas.ini` settings |
| `record [-r] [name]` | Start recording immediately or after a Frame-0 Better-IN-Q restart (`-r`) |
| `play [-r] [name]` | Play loaded/named `.mtas` tape immediately or after Frame-0 restart (`-r`) |
| `takeover [paused] [1..60\|slowN]` | Truncate tail after current frame and continue recording (`LIVE REC` or `PAUSED [REC]`, optional `1/N` Slow-Mo), incrementing `rerecords` without auto-overwriting disk `.mtas` on `stop` |
| `stop` | Auto-save unsaved fresh recording (never clobbers spliced/edited tapes), restore engine/THK/Crit/sweetspot overrides, and return to `IDLE` |
| `pause` / `resume` / `step [N]` | Freeze `sMain`, resume, or advance exact `+N` simulation frames |
| `stepuntil <cond> [param] [maxF] \| off \| stop` | Zero-hook 0-overshoot condition-gated stepping (`charge`, `overcharge`, `cancel`, `plact`, `idle`, `hitstop`, `hitstop_end`, `emact`, `flinch`, `headbreak`, `phase`) |
| `rerun <frame> [1x\|turbo] [questId]` | Re-run the in-memory (edited) tape from Frame 0 and auto-pause at `<frame>` without overwriting disk `.mtas` |
| `ff [-r <name>] [frame\|marker\|off]` | Toggle or run Turbo Tier-1 fast-forward to an exact frame/marker or full tape |
| `slow <N>` | Exact-60 Hz `1/N` slow-motion cadence (`1..60`) |
| `restart [questId] [pause\|rec\|play]` | Trigger Better-IN-Q Frame-0 Sync Barrier |
| `marker <list\|add\|del> ...` | List, set, or delete named frame markers on the loaded tape |
| `sweetspot <status\|vanilla\|always\|never\|seq\|rate\|reset>` | Generic GS/LS `1.03x` sweetspot tie-break controller (fairness-guarded: only steers mixed sweet+normal ties) |
| `verify [N] [name] [--ff\|--ff-all]` | Run `N` (`2..100`, default `10`) consecutive restarts comparing every 64 B frame fingerprint (`verify10_report.txt`) |
| `latch <status\|clear\|btn\|hotbar\|stick\|cam>` | Arm pause-time input latch (pad, `F1..F4`/`1..8` hotbar, sticks, camera) |
| `save [name]` / `load [name]` | Queue main-thread `.mtas` + `.fp.bin` save/load under `nativePC\plugins\mhw_rng\tas\` |
| `help` | Print command summary |

## Unattended Verification Launchers

Run single-step or two-step (`RECORD vs PLAY` + `1x vs TURBO`) headless verification from a command prompt:

```bat
tools\run_verify.bat <tape> [trials] [compare|all|off] [quest_id|noexit] [noexit]
tools\run_full_verify.bat <tape> [trials] [quest_id] [noexit]
```

Examples:

```bat
:: 2 trials (Trial 1 @ 1x vs Trial 2 @ Turbo Tier-1), clean auto-exit on completion
tools\run_verify.bat p1_smoke 2 compare 66845

:: 10 trials all @ Turbo Tier-1, keep game open on completion
tools\run_verify.bat p1_v2 10 all 66845 noexit
```

Exit codes: `0` = all trials passed 0-diff, `1` = divergence / abort / timeout, `2` = invalid arguments or environment error.

## Further Reading

- `docs/DETERMINISM_NOTES.md` — Determinism architecture, Frame-0 state-reset checklist, Phase 0/1 benchmarks, and troubleshooting guide.
