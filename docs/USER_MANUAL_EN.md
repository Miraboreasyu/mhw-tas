# MHW TAS v1.0.0 English User Manual

> [Back to README](../README_EN.md) | [中文用户手册](USER_MANUAL.md) | [Determinism Notes](DETERMINISM_NOTES.md)

This manual covers installation, recording, playback, fast-forward verification, TAS Studio editing, `.mtas` syntax, and troubleshooting for `rng_tas.dll` v1.0.0 and `mhw_tas_studio.exe` v1.0.0 on **Monster Hunter: World — Iceborne** (Steam 15.23, Build `15539686`).

---

## Table of Contents

1. [Installation & Prerequisites](#1-installation--prerequisites)
2. [Core Concepts: Frame-0, `.mtas` & `.fp.bin`](#2-core-concepts-frame-0-mtas--fpbin)
3. [Recording Workflows](#3-recording-workflows)
4. [Playback, Pause, Frame-Stepping, Slow-Mo & Fast-Forward](#4-playback-pause-frame-stepping-slow-mo--fast-forward)
5. [Determinism Verification (`verify`) & Diagnostics](#5-determinism-verification-verify--diagnostics)
6. [MHW TAS Studio Guide](#6-mhw-tas-studio-guide)
7. [In-Game Console Command Reference (`$rng tas`)](#7-in-game-console-command-reference-rng-tas)
8. [`.mtas` v1 File Format](#8-mtas-v1-file-format)
9. [Troubleshooting & FAQ](#9-troubleshooting--faq)

---

## 1. Installation & Prerequisites

### 1.1 Prerequisites
- **Game**: *Monster Hunter: World — Iceborne* Steam 15.23 (Build `15539686`).
- **MIRA Core (`mhw_rng.dll`) & Better-IN-Q**:
  - Install `mhw_rng.dll` under `<GameDir>\nativePC\plugins\mhw_rng.dll`.
  - For automated `-r` / `restart` / `verify` / `rerun` quest reloads, install `BetterINQ.dll` (`BetterINQ_ApiV1`) under `<GameDir>\nativePC\plugins\BetterINQ.dll` (or your plugin loader directory) and configure `<GameDir>\nativePC\plugins\BetterINQ\BetterINQ.ini`:
    ```ini
    [Api]
    Enabled=1
    Whitelist=tas.*.dll,rng_tas.dll
    ```
- **MIRA Sub-Plugins (`<GameDir>\nativePC\plugins\mhw_rng\`)**:
  - `rng_tas.dll` (main TAS runtime)
  - Optional companions: `rng_thk.dll` (`mhw.thk` AI presets), `rng_crit.dll` (`mhw.crit` crit/affinity control)

### 1.2 Installing v1.0.0 Release Archives
1. Extract **`mhw-tas-plugin-v1.0.0.zip`** into `<GameDir>\` so the DLL is placed at:
   `<GameDir>\nativePC\plugins\mhw_rng\rng_tas.dll`.
2. Extract **`mhw-tas-studio-v1.0.0.zip`** anywhere to obtain `mhw_tas_studio.exe`.

### 1.3 Runtime Data Directory (`tas\`) & `mhw_tas.ini`
All runtime tapes, fingerprints, reports, and persisted settings live under:
`<GameDir>\nativePC\plugins\mhw_rng\tas\`

Files created automatically:
- `mhw_tas.ini`: Persisted preferences written by `$rng tas` commands (`auto_skip_cg`, `join_block`, `auto_rec`, `auto_rec_max_resets`, `target_fps`, `ff_mode`, `ff_preview_ms`, `ff_mt_mode`, `ff_mt_threads` where `0` = auto or `2..15`, and `ff_mt_vfx_lines` defaulting to `1`).
- `<tape>.mtas` & `<tape>.fp.bin`: Text input tape and 64-byte/frame state fingerprint binary sidecar.
- `auto\*.mtas` & `backups\*.mtas`: AutoRec recordings and rolling pre-overwrite backups inside `tas\` (up to 20 per tape stem).
- `verify10_report.txt` & `desync_last.txt`: Verification summary and first-frame desync report.

---

## 2. Core Concepts: Frame-0, `.mtas` & `.fp.bin`

- **Frame-0 Sync Barrier**: When entering/restarting a quest with `-r` / `restart`, `rng_tas.dll` switches MIRA to `TAKEOVER`, resets PRNG epoch / `rng_thk` / `rng_crit`, locks deterministic frame delta & single-thread execution, waits for native loading to clear, and resets camera/wall-probe/spring/`dt`-ring/IIR/lerp/animation/weapon-collision state right at the first controllable frame (`f0_anchor = "ctrl"`).
- **`.mtas` Tape**: Self-contained UTF-8 file containing `[meta]`, `[betterinq]`, `[rng]` (including `master_seed`, embedded `[thk_preset_body]`, `crit_mode`/`rate`, `sweetspot_mode`), `[markers]`, and lossless RLE `[inputs]`.
- **`.fp.bin` Sidecar**: Records 64 bytes per frame (player position, action set/ID/time, sharpness, charge gauge, monster HP, head break/flinch HP, monster action ID/time, `thkSeq`/`critSeq`, and an FNV-1a 32-bit digest) for sub-frame desync diagnosis.

---

## 3. Recording Workflows

### 3.1 Single Recording (`record`)
- In the Gathering Hub or inside a quest, open the MIRA console (`~`):
  ```text
  $rng tas record -r my_tape
  ```
  - Optional: `set=<ID>` to bind a specific Better-IN-Q loadout set, or `set=-1` (`set=keep`) to keep current gear.
  - Departing from the Hub applies the loadout and refills items/meal before quest start; restarting in-quest with an unchanged loadout uses the fast QuickReset path.
- Finish and save (`my_tape.mtas` + `my_tape.fp.bin`):
  ```text
  $rng tas stop
  ```
- Discard an active recording without overwriting any existing `.mtas` on disk:
  ```text
  $rng tas abort
  ```

### 3.2 Auto-Record Loop (`autorec`)
- Enable with `$rng tas autorec on` (solo quests only).
- Whenever you trigger a Better-IN-Q quest departure or restart manually, `rng_tas.dll` rolls a fresh `MasterSeed`, starts recording into `tas\auto\Q<quest_id>_YYYYMMDD_HHMMSS_<tag>_<frames>F.mtas`, and auto-saves on restart, quest clear/exit, or Hub return. Older non-clear auto tapes past `auto_rec_max_resets` are automatically pruned while clear tapes are preserved.

### 3.3 Splicing / Taking Over Mid-Playback (`takeover`)
- While playing back or paused during playback, truncate the remaining tail at the current frame and continue recording live or frame-by-frame:
  ```text
  $rng tas takeover          # Truncate tail & enter LIVE REC immediately
  $rng tas takeover paused   # Truncate tail & enter PAUSED [REC]
  $rng tas takeover 4        # Truncate tail & record at 1/4 slow-motion
  ```
- `takeover` increments `rerecords` and avoids silently overwriting the source `.mtas` on `stop`; save explicitly with `$rng tas save <new_name>` or Studio `Save As...`.

---

## 4. Playback, Pause, Frame-Stepping, Slow-Mo & Fast-Forward

### 4.1 Playback & In-Memory Rerun
```text
$rng tas play -r my_tape       # Apply [betterinq]/[rng], restart to F0 & play
$rng tas play my_tape          # Play directly from current state
$rng tas rerun 1200 turbo      # Re-run in-memory edits from F0 & auto-pause at F1200
```

### 4.2 Pause, Step & Slow-Motion
```text
$rng tas pause                 # Freeze simulation tick
$rng tas resume                # Resume normal cadence
$rng tas step 5                # Advance exact +5 simulation frames
$rng tas slow 4                # Run at exact 1/4 speed (1..60, 1=normal)
```

### 4.3 Condition-Gated Stepping (`stepuntil`)
Runs cleanly with zero extra hooks and auto-pauses with 0-frame overshoot as soon as the condition triggers:
```text
$rng tas stepuntil charge 3        # Until GS charge level >= 3
$rng tas stepuntil overcharge 10   # Until remaining frames before GS overcharge <= 10
$rng tas stepuntil cancel roll     # Until roll cancel/derive window opens
$rng tas stepuntil hitstop_end     # Until hitstop completes
$rng tas stepuntil emact 107       # Until monster enters action ID 107
$rng tas stepuntil flinch          # Until any monster part flinches
$rng tas stepuntil headbreak       # Until head break count increments (also see partbreak)
$rng tas stepuntil phase           # Until monster phase changes
$rng tas stepuntil off             # Cancel active stepuntil
```
All supported predicates: `charge [1-3]`, `overcharge [N]`, `cancel [any|charge|charge_buf|tackle|tackle_buf|roll|roll_buf|slinger|guard|sheathe|move|yb]`, `plact [id]`, `idle`, `hitstop`, `hitstop_end`, `emact [id]`, `flinch [any|p1..p16]`, `partbreak [any|p1..p16]`, `headbreak`, `phase`.

### 4.4 Fast-Forward Modes (`ff`, `ffmode`, `ffmt`)
```text
$rng tas ff 1500                   # Fast-forward and pause at F1500
$rng tas ff arena                  # Fast-forward and pause at marker 'arena'
$rng tas ff -r my_tape 1500        # Restart to F0 & fast-forward to F1500
$rng tas ff off                    # Disable fast-forward

$rng tas ffmode skip 200           # GPU render-skip on non-preview frames (preview every 200ms)
$rng tas ffmode render             # Full 3D rendering at unlocked FPS

$rng tas ffmt tier1a auto          # Deterministic scope-MT (recommended default; includes L19/34 VFX by default)
$rng tas ffmt tier1b 8             # Also parallelize Umbra camera cull with 8 threads (2..15)
$rng tas ffmt 1x auto              # 1x Recording/Playback MT policy: off | auto (default) | on | status
$rng tas ffmt vfx off              # Optional toggle for MoveL19/34 VFX MT (default: on)
$rng tas ffmt off                  # Pure single-thread mode
```
- **Bounded 1x Auto-MT (`ff_mt_1x = auto`)**: defaults to latching one-way for the session with an in-game chat notification if sustained CPU overload drops 1x below target FPS; observer stability is preserved across `Pause` / `Slow-Mo` and disarmed on `Stop`, while `$rng tas verify` 1x trials strictly stay 1T serial for 0-diff cross-verification.
- If the foreign-thread RNG tripwire detects an unsafe RNG call outside exempt scopes, `ffmt` falls back to serial automatically to preserve 0-diff determinism; use `$rng tas ffmt reset` to re-arm.

---

## 5. Determinism Verification (`verify`) & Diagnostics

Verify that repeated runs (1x vs 1x, 1x vs Turbo, or Turbo vs Turbo) match bit-for-bit across every frame:

```text
$rng tas verify 10 my_tape             # 10 consecutive 1x restarts
$rng tas verify 2 my_tape --ff         # Trial 1 (1x) vs Trial 2 (Turbo)
$rng tas verify 2 my_tape --ff-all     # Both trials under Turbo
$rng tas verify 2 my_tape --ff-all --frames 25000
                                       # Stop & restart at F25000 (for completed hunt tapes)
```

> **Tip for Completed-Hunt Tapes**: Because Better-IN-Q refuses quest restarts once a quest enters clear/reward settlement, pass `--frames <pre_kill_frame>` when verifying a full hunt-clear tape.

Inspect `<GameDir>\nativePC\plugins\mhw_rng\tas\verify10_report.txt` after completion:
- `trials_passed`: `N / N` with `COMPLETE` confirms 0-diff across trials.
- `ref_fp_status`: `EXACT`, `DIFF`, or `NONE` comparing Trial 1 against the disk `.fp.bin`. If `ref_fp_status=DIFF` on a different save or updated profile and `2/2` trials already match each other, run `$rng tas rebaseline` to update `.fp.bin` to the latest verified run.
- `desync_last.txt` classifies any first divergence into: `FRAME_INDEX_MISMATCH`, `INPUT_OR_CAMERA`, `RNG_OR_THK`, `CRIT_OR_HITBOX`, `PRE_ANCHOR_CAMP_DRIFT`, or `HASH_ONLY_SUBTLE`.

---

## 6. MHW TAS Studio Guide

Launch `mhw_tas_studio.exe` directly (optional switches: `--pid <pid>`, `--tape <path>`):

- **Live Attach or Offline**: Auto-attaches to `MonsterHunterWorld.exe` over 64 KB Seqlock SHM + Named Pipe RPC; works completely offline via toolbar `Open...` / `Save As...`.
- **Top Toolbar & Controls**:
  - Transport & speed: `Rec -r`, `Play -r`, `Stop`, `Pause`/`Resume`, `Step +1/+5/+10`, `FF`, `FF Mode (render|skip)`, `Target FPS`, `1xMT:Off|Auto|On` (with `MT:NT` / `MT:TRIP` pills), and `AutoRec`.
  - Quest & loadout selectors: `Q` quest ID input and `BIQ Set` selector bound to tape `[betterinq]` metadata or local Better-IN-Q sets.
  - Explicit tape I/O: `Save` / `Reload` / `Bind` prevent silent disk overwrites until you choose to save.
- **Piano Roll**: Virtualized 22-column multi-thousand-frame table separating clickable gamepad action buttons (`Y/B/A/X/LB/RB/LT/RT/L3/R3`), clickable **D-Pad (`DU/DR/DD/DL`)**, clickable **`ST/BK`**, 2D popup **L-Stick / R-Stick** editors, `CAM(pitch, yaw)` / `CAM->` interpolation, standalone **Marker** column, plus clickable **Hotbar** and **KBM/Mouse** cells (and range batch `Edit KBM / Mouse [Range]...`) opening an editor for `F1..F4`/`K1..K8`, PL actions `0..101`, PL/UI mouse buttons & wheels, `Active Device`, and raw hex masks — with range insert/delete/truncate, full **Undo (`Ctrl+Z`) / Redo (`Ctrl+Y`)**, and one-click **RerunTo** testing.
- **Camera Panel**: `CAM(N-1)->Act(N)` computes zero-parallax pitch/yaw from hunter to monster head (with `Yaw Only` and `Yaw Offset` options) and interpolates shortest-arc across `±180°`.
- **Step Latch & StepUntil**: Stage `Pulse` or `Hold` pad/hotbar/stick/camera overrides while paused before advancing `+1F`, or trigger any of the 11 `stepuntil` conditions.
- **RNG / Sweetspot & Branches**: Inspect/edit `[rng]` settings and browse/fork/compare `.mtas` + `.fp.bin` milestones side by side.
- **Hotkeys** *(when no text field is focused)*: `Space` (Pause/Resume), `F`/`G`/`H` (`+1F`/`+5F`/`+10F`), `Ctrl+Z` (Undo), `Ctrl+Y` (Redo), `Ctrl+S` (Save).

---

## 7. In-Game Console Command Reference (`$rng tas`)

> Commands below reflect the Release build (`rng_tas.dll` v1.0.0). Developer profiling/diagnostics (`prof`, `probe`, and `autoverify.ini` headless automation) are compiled out of Release builds and available only when built with `build.bat --dev`.

| Command | Syntax | Description |
| :--- | :--- | :--- |
| `status` | `$rng tas status` | Show mode, frame counter, FPS, Hook #0 health, FF-MT/RenderSkip counters, RNG mode, and live telemetry |
| `record` / `rec` | `record [-r] [name] [set=<id\|auto\|keep>]` | Start recording immediately or after Better-IN-Q Frame-0 restart (`-r`) |
| `autorec` | `autorec [on\|off\|status]` | Toggle automatic solo attempt recording into `tas/auto/` |
| `play` | `play [-r] [name] [set=<id\|auto\|keep>]` | Play current or named `.mtas` tape immediately or via Frame-0 restart (`-r`) |
| `takeover` / `splice` | `takeover [paused] [1..60\|slowN]` | Truncate tail after current frame and continue recording (`LIVE` or `PAUSED [REC]`) |
| `stop` | `$rng tas stop` | Stop active mode, auto-save newly created recordings, and restore prior RNG/THK/Crit state |
| `abort` | `$rng tas abort` | Discard active unsaved recording without modifying disk `.mtas` |
| `pause` / `resume` | `pause` / `resume` | Freeze or resume main simulation loop |
| `step` | `step [N]` | Advance exact `+N` frames while paused (default `1`) |
| `stepuntil` / `su` | `stepuntil <cond> [arg] [maxF] \| off` | Condition-gated stepping with 0-overshoot auto-pause |
| `rerun` | `rerun <frame> [1x\|turbo] [questId] [set=...]` | Restart from F0 using current in-memory tape and pause at `<frame>` |
| `ff` / `turbo` | `ff [-r <name>] [frame\|marker\|off]` | Toggle or run fast-forward to frame/marker, or disable (`off`) |
| `ffmode` | `ffmode [render\|skip] [preview_ms]` | Select `render` or GPU `skip` mode with preview interval (`16..1000` ms) |
| `ffmt` | `ffmt [off\|tier1a\|tier1b\|1x [off\|auto\|on\|status]\|vfx [on\|off]\|reset\|status] [auto\|2..15]` | Configure deterministic scope-MT tier, 1x policy (default `auto`), L19/34 VFX toggle, or re-arm tripwire |
| `fps` | `fps [status\|30..240]` | Query or persist target simulation FPS |
| `slow` | `slow <1..60>` | Set exact `1/N` slow-motion divisor |
| `restart` | `restart [questId] [pause\|rec\|play] [set=...]` | Trigger Better-IN-Q Frame-0 sync restart |
| `verify` / `verify10` | `verify [N] [name] [--ff\|--ff-all] [--frames K]` | Run `N` (`2..100`) restart trials comparing 64-byte frame fingerprints |
| `rebaseline` | `$rng tas rebaseline` | Refresh `.fp.bin` from latest complete replay/verify |
| `marker` / `mk` | `marker [list \| add <name> [frame] \| del <name>]` | List, add, or delete frame markers |
| `latch` | `latch <status\|clear\|btn\|hotbar\|stick\|cam>` | Arm pause-time input latch overrides |
| `sweetspot` / `swsp` | `sweetspot [status\|vanilla\|always\|never\|seq <pat> [loop\|hold\|vanilla]\|rate <0..100>\|reset]` | Generic GS/LS `1.03x` sweetspot tie-break control (mixed-hit fairness guarded) |
| `joinblock` | `joinblock [on\|off\|status]` | Toggle auto-locking hosted quest/lobby sessions during solo TAS |
| `config` / `cfg` | `config [auto_skip_cg on\|off \| join_block on\|off \| ff_mt_1x off\|auto\|on \| ff_mt_vfx_lines on\|off \| auto_rec_max_resets N]` | Query or persist `mhw_tas.ini` settings |
| `save` / `load` | `save [name]` / `load [name]` | Save or load `tas\<name>.mtas` |
| `help` | `$rng tas help` | Print command summary in console |

---

## 8. `.mtas` v1 File Format

`.mtas` is UTF-8 plain text with `[meta]`, `[betterinq]`, `[rng]`, optional `[thk_preset_body]` (`| ` prefixed lines), `[markers]`, and `[inputs]`:

```ini
[inputs]
# <dur> | <buttons+F1..F4+K1..K8> | <L-stick> | <R-stick> | <camera>
30    | NONE | L(0,0) | = | =
15    | Y+RB | L(0,1) | = | CAM(5.0,180.0)
```

- Column 1 (`dur`): positive base-10 integer (`>= 1`).
- Column 2 (buttons): `NONE` / `0`, pad tokens (`Y/B/A/X/LB/RB/LT/RT/L3/R3/DU/DR/DD/DL/START/BACK`), `F1..F4`, `K1..K8`, and raw capture prefixes (`CMD:`, `P0:`, `P1:`, `KBM:`, `KBPL:`, `KBUI:`, `DEV:`, `MPL:`, `MUI:`).
- Columns 3 & 4 (sticks): `=` (neutral) or `L(x,y)` / `R(x,y)` plus optional magnitude/trigger/pad1 sub-tokens.
- Column 5 (camera): `=` (no override), `CAM(pitch,yaw)`, or `CAM->(pitch,yaw)` (shortest-arc interpolation over `dur` frames).

---

## 9. Troubleshooting & FAQ

1. **Better-IN-Q returns `ERR_NOT_WHITELISTED` or `ERR_DISABLED`**:
   - Set `[Api] Enabled=1` and `Whitelist=tas.*.dll,rng_tas.dll` in `nativePC\plugins\BetterINQ\BetterINQ.ini`.
   - Ensure you are not on a quest Clear/Fail reward screen (restarts are safely rejected during settlement).
2. **`H0=CHAINED` in `tas status`**:
   - Another plugin installed a detour on `sMain::updateTiming`; the Hook #0 watchdog automatically re-chained over it safely (`rech >= 1`), requiring no manual action.
3. **`ref_fp_status=DIFF` when verifying an older tape even though trials match (`2/2 PASS`)**:
   - The current run is deterministic (`trials_passed` 100%), while the older `.fp.bin` baseline came from a different state/save/build. Run `$rng tas rebaseline` after a clean full replay/verify.
4. **Steam Overlay or Alt-Tab locks inputs**:
   - `rng_tas.dll` automatically strips `0xFFFFFFFF` focus/overlay lockouts during active playback/verify/pause/restart; pair with the patched `winmm.dll` when using SharpPluginLoader to avoid `ResizeBuffers` `WndProc` hook loops.
5. **`ffmt` reports `TRIPPED` and falls back to single-threaded fast-forward**:
   - An un-exempt worker thread invoked MIRA RNG, so the tripwire automatically degraded `ffmt` to serial mode to guarantee 0-diff determinism. Inspect details with `$rng tas status` and run `$rng tas ffmt reset` to re-arm.
6. **1x slow-motion still happens during Recording or Playback (CPU vs GPU)**:
   - **CPU-bound slow-motion** (dense zones, `90/120+` FPS, or mid-range CPUs): `ff_mt_1x = auto` (default) automatically latches Scoped-MT ON for the session with a chat notification (or force it via `$rng tas ffmt 1x on`).
   - **GPU-bound slow-motion** (e.g., 4K HDR heavy particle overdraw/volumetric fog blocking DX12 `present`): CPU multithreading cannot speed up GPU rasterization/fillrate. Lowering resolution or graphics settings during recording and switching back to 4K max quality for final playback/capture is 0-diff compatible because MHW performs zero GPU-to-CPU gameplay readbacks.
