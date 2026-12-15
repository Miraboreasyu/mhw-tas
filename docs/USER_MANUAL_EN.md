# MHW TAS v1.1.1 English User Manual

> [Back to README](../README_EN.md) | [Getting Started Guide](GETTING_STARTED_EN.md) | [中文用户手册](USER_MANUAL.md) | [Determinism Notes](DETERMINISM_NOTES.md)

This manual covers installation, recording, playback, DX11 real-time rewind & savestates, the unified in-game `mhw-overlay` drawer & hotkeys, fast-forward verification, TAS Studio editing, `.mtas` syntax, and troubleshooting for `mhw_tas_boot.dll` + `rng_tas.dll` v1.1.1 and `mhw_tas_studio.exe` v1.1.1 on **Monster Hunter: World — Iceborne** (Steam 15.23, Build `15539686`).

---

## Table of Contents

1. [Installation & Prerequisites](#1-installation--prerequisites)
2. [Core Concepts: Frame-0, Path P1 Rewind Ring, `.mtas` & `.fp.bin`](#2-core-concepts-frame-0-path-p1-rewind-ring-mtas--fpbin)
3. [Recording Workflows](#3-recording-workflows)
4. [Playback, Pause, Stepping, DX11 Rewind & Fast-Forward](#4-playback-pause-stepping-dx11-rewind--fast-forward)
5. [In-Game Overlay Drawer, Combat HUDs & 12 Hotkeys (`mhw-overlay`)](#5-in-game-overlay-drawer-combat-huds--12-hotkeys-mhw-overlay)
6. [Determinism Verification (`verify`) & Diagnostics](#6-determinism-verification-verify--diagnostics)
7. [MHW TAS Studio Guide](#7-mhw-tas-studio-guide)
8. [In-Game Console Command Reference (`$rng tas`)](#8-in-game-console-command-reference-rng-tas)
9. [`.mtas` v1 File Format](#9-mtas-v1-file-format)
10. [Troubleshooting & FAQ](#10-troubleshooting--faq)

---

## 1. Installation & Prerequisites

### 1.1 Prerequisites
- **Game**: *Monster Hunter: World — Iceborne* Steam 15.23 (Build `15539686`). **DirectX 11 (`DirectX12Enable=Off`) is strongly recommended** to enable Path P1 0-ULP Rewind and `S1..S5` Savestates (DX12 gracefully falls back to `DX12:RERUN` mode).
- **Required Loaders**:
  - Stracker's Loader (`<GameDir>\dinput8.dll`)
  - `<GameDir>\nativePC\plugins\!CRCBypass.dll`
  - **Patched SharpPluginLoader (`<GameDir>\winmm.dll`)**: bundled at the root of [`mhw-rng`](https://github.com/Miraboreasyu/mhw-rng) release zips. Because `MonsterHunterWorld.exe` loads `dinput8.dll` dynamically *after* `setDefaultAppAllocator` has already initialized, static `winmm.dll` preload is required so `mhw_tas_boot.dll` hooks strictly pre-`MtMain` (otherwise `tooLate=1` disables DX11 rewind/savestates). The patched `winmm.dll` also fixes the title-return `ResizeBuffers` `WndProc` hook-cycle input freeze.
- **MIRA Core (`mhw_rng.dll`) & Better-IN-Q**:
  - Install `mhw_rng.dll` under `<GameDir>\nativePC\plugins\mhw_rng.dll`.
  - For automated `-r` / `restart` / `verify` / `rerun` / `Restart F0` reloads, install `BetterINQ.dll` (`BetterINQ_ApiV1`) and configure `<GameDir>\nativePC\plugins\BetterINQ\BetterINQ.ini`:
    ```ini
    [Api]
    Enabled=1
    Whitelist=tas.*.dll,rng_tas.dll
    ```
- **Strongly Recommended Companions (`<GameDir>\nativePC\plugins\`)**:
  - [`mhw-overlay`](https://github.com/Miraboreasyu/mhw-overlay) (`mhw_overlay.dll`): hosts the in-game 6-sub-view TAS drawer, 4 combat HUD widgets, and 12 global hotkeys.
  - [`mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres) (`mhw_dynres.dll`): GPU-timestamp dynamic `ContentScale` scaling for locked live FPS with 0-ULP determinism safety.
- **MIRA Sub-Plugins (`<GameDir>\nativePC\plugins\mhw_rng\`)**:
  - `rng_tas.dll` (main TAS runtime)
  - Optional companions: `rng_thk.dll` (`mhw.thk` AI presets), `rng_crit.dll` (`mhw.crit` crit/affinity control)

### 1.2 Installing v1.1.1 Release Archives
1. Extract **`mhw-tas-plugin-v1.1.1.zip`** into `<GameDir>\` so the two DLLs are placed at:
   - `<GameDir>\nativePC\plugins\mhw_tas_boot.dll` (**MUST** sit in `plugins\`, NOT `mhw_rng\`)
   - `<GameDir>\nativePC\plugins\mhw_rng\rng_tas.dll`
2. Extract **`mhw-tas-studio-v1.1.1.zip`** anywhere to obtain `mhw_tas_studio.exe`.

### 1.3 Runtime Data Directory (`tas\`) & `mhw_tas.ini`
All runtime tapes, fingerprints, reports, failure logs, and persisted settings live under:
`<GameDir>\nativePC\plugins\mhw_rng\tas\`

Files created automatically:
- `mhw_tas.ini`: Persisted preferences written by CLI commands, `TAS -> Config`, or Studio:
  - `[tas]` section:
    - `auto_skip_cg` (`0/1`, default `1`): auto-skip skippable opening quest cutscenes
    - `auto_skip_cg_delay` (`0..3600` ticks, default `0`): skippable cutscene ticks waited before firing auto-skip
    - `join_block` (`0/1`, default `1`): auto-lock hosted solo quest/lobby sessions during active TAS
    - `auto_rec` (`0/1`, default `0`) and `auto_rec_max_resets` (`1..500`, default `20`)
    - `target_fps` (`30..240`, default `60.00`)
    - `ff_mode` (`render` or `skip`, default `skip`) and `ff_preview_ms` (`16..1000`, default `100`)
    - `ff_mt_mode` (`off` / `tier1a` / `tier1b`, default `tier1a`), `ff_mt_1x` (`off` / `auto` / `on`, default `auto`), `ff_mt_threads` (`0` = `auto`, or `2..15`), and `ff_mt_vfx_lines` (`0/1`, default `1` for `Line 19/34` VFX MT)
    - `rewind_enabled` (`0/1`, default `1`): enable DX11 Path P1 rewind & savestates
    - `rewind_interval_f` (`15..600`, default `120`): checkpoint keyframe interval in frames
    - `rewind_budget_mb` (`256..4096`, default `2048`): ring RAM budget in MB
    - `rewind_diag_scan` (`0/1`, default `0`): opt-in post-restore dangling-pointer diagnostic scan
  - `[hotkeys]` section:
    - 12 bindings (`key_pause_panel`, `key_pause`, `key_ff_toggle`, `key_rewind_back`, `key_rewind_small`, `key_step_1f`, `key_step_5f`, `key_step_back_1f`, `key_load_s1`, `key_save_s1`, `key_takeover`, `key_restart`; set `None` to disable)
    - `hotkey_rewind_step_f` (`1..3600`, default `60`) and `hotkey_rewind_small_f` (`1..600`, default `10`)
- `<tape>.mtas` & `<tape>.fp.bin`: Text input tape and 64-byte/frame state fingerprint binary sidecar.
- `auto\*.mtas` & `backups\*.mtas`: AutoRec recordings and rolling pre-overwrite backups inside `tas\` (up to 20 per manual tape stem).
- `verify10_report.txt` & `desync_last.txt`: Verification summary and first-frame desync report.
- `logs\rewind_failure_*.log`: Structured diagnostic dump if a DX11 rewind restore ever hits a timeout, pre-flight failure, or post-restore fault.

---

## 2. Core Concepts: Frame-0, Path P1 Rewind Ring, `.mtas` & `.fp.bin`

- **Frame-0 Sync Barrier**: When entering/restarting a quest with `-r` / `restart`, `rng_tas.dll` switches MIRA to `TAKEOVER`, resets PRNG epoch / `rng_thk` / `rng_crit`, locks deterministic frame delta & single-thread execution, waits for native loading to clear, and resets camera/wall-probe/spring/`dt`-ring/IIR/lerp/animation/weapon-collision state right at Frame 0 (`f0_anchor = "ctrl"` for first controllable frame during fade-out, or legacy `"post_load"`).
- **Opening CG Policy & Pre-F0 Determinism**:
  - Recordings and blank `Restart F0` latches stamp the effective opening CG skip policy into `.mtas` `[meta]` (`auto_skip_cg` and `cg_skip_delay_ticks`) — covering auto-skip (with optional `auto_skip_cg_delay`), manual skip delay when `auto_skip_cg = OFF`, or full unskipped cutscenes (`auto_skip_cg = 0`).
  - During playback, `verify`, or tape-backed restarts, `BeginRestartSequence` pre-locks `targetFps_` to the tape's `[meta] fps` before `WaitingControl`, enforces the tape's own CG skip policy regardless of live UI settings, and blocks live manual CG skip inputs so pre-F0 fade-in timing never drifts.
- **DX11 Path P1 Rewind Ring & Greenzone (`mhw_tas_boot.dll` + `src/state_runtime/`)**:
  - Under DX11, `mhw_tas_boot.dll` isolates non-sim allocations (`Slot 0x21/0x22`) before `MtMain`, tracks sim heap dirty pages via `MEM_WRITE_WATCH`, and maintains exact refcount-conserving epoch journals (Mechanism 3). `TasRewindRing` stores compressed reverse-delta keyframes (the "Greenzone") plus 5 independent named savestate slots (`S1..S5`).
  - Jumping to any frame restores the nearest keyframe `<= targetFrame` and runs short Turbo catch-up to hit the exact frame with 0-ULP parity.
- **`.mtas` Tape**: Self-contained UTF-8 file containing `[meta]` (including `auto_skip_cg`, `cg_skip_delay_ticks`, `f0_anchor`), `[betterinq]`, `[rng]` (including `master_seed`, embedded `[thk_preset_body]`, `crit_mode`/`rate`, `sweetspot_mode`), `[markers]`, and lossless RLE `[inputs]`.
- **`.fp.bin` Sidecar**: Records 64 bytes per frame (player position, action set/ID/time, sharpness, charge gauge, monster HP, head break/flinch HP, monster action ID/time, `thkSeq`/`critSeq`, and an FNV-1a 32-bit digest) for sub-frame desync diagnosis.

---

## 3. Recording Workflows

### 3.1 Single Recording (`record`)
- In the Gathering Hub or inside a quest, click `Rec -r` in `TAS -> Play` or open the MIRA console (`~`):
  ```text
  $rng tas record -r my_tape
  ```
  - Optional: `set=<ID>` to bind a specific Better-IN-Q loadout set, or `set=-1` (`set=keep` / `set=skip`) to keep current gear.
  - Departing from the Hub applies the loadout and refills items/meal before quest start; restarting in-quest with an unchanged loadout uses the fast QuickReset path.
- Finish and save (`my_tape.mtas` + `my_tape.fp.bin`) via `$rng tas stop` (or `Stop` in UI).
- Discard an active recording without overwriting any existing `.mtas` on disk via `$rng tas abort` (or `Abort Rec`).

### 3.2 Auto-Record Loop (`autorec`)
- Enable with `$rng tas autorec on` (solo quests only), `TAS -> Config -> Auto-Record (Solo)`, or Studio `AutoRec`.
- Whenever you trigger a Better-IN-Q quest departure or restart manually, `rng_tas.dll` rolls a fresh `MasterSeed`, starts recording into `tas\auto\Q<quest_id>_YYYYMMDD_HHMMSS_<tag>_<frames>F.mtas`, and auto-saves on restart, quest clear/exit, or Hub return. Older non-clear auto tapes past `auto_rec_max_resets` are pruned while clear tapes are kept forever.

### 3.3 Splicing / Taking Over Mid-Playback (`takeover`)
- While playing back or paused during playback, truncate the remaining tail at the current frame and continue recording live or frame-by-frame:
  - Hotkey **`Alt+F6`** or **`TakeOver`** in `TAS -> Play`: truncates tail, enters `LIVE REC`, and **automatically closes the overlay panel** so gameplay focus returns immediately.
  - **`Splice [P]`** or console commands:
    ```text
    $rng tas takeover          # Truncate tail & enter LIVE REC immediately
    $rng tas takeover paused   # Truncate tail & enter PAUSED [REC]
    $rng tas takeover 4        # Truncate tail & record at 1/4 slow-motion
    ```
  - Combined with rewind: `$rng tas rewind <frame|-N> splice` (or `Splice->Sel` in `TAS -> Frames`) rewinds first and lands directly in `PAUSED [REC]`.
- `takeover` increments `rerecords` and avoids silently overwriting the source `.mtas` on `stop`; save explicitly with `$rng tas save <new_name>`, `Save As`, or Studio.

---

## 4. Playback, Pause, Stepping, DX11 Rewind & Fast-Forward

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
Runs cleanly with zero extra hooks and auto-pauses with 0-frame overshoot as soon as the condition triggers (also available in `TAS -> Step`):
```text
$rng tas stepuntil charge 3        # Until GS charge level >= 3
$rng tas stepuntil overcharge 10   # Until remaining frames before GS overcharge <= 10
$rng tas stepuntil cancel roll     # Until roll cancel/derive window opens
$rng tas stepuntil hitstop_end     # Until hitstop completes
$rng tas stepuntil emact 107       # Until monster enters action ID 107
$rng tas stepuntil flinch          # Until any monster part flinches
$rng tas stepuntil partbreak       # Until any monster part break increments (p1..p16 or headbreak)
$rng tas stepuntil phase           # Until monster phase changes
$rng tas stepuntil off             # Cancel active stepuntil
```
All 11 supported predicate kinds: `charge [1-3]`, `overcharge [N]`, `cancel [any|charge|charge_buf|tackle|tackle_buf|roll|roll_buf|slinger|guard|sheathe|move|yb]`, `plact [id]`, `idle`, `hitstop`, `hitstop_end`, `emact [id]`, `flinch [any|p1..p16]`, `partbreak [any|p1..p16]` (plus `headbreak` alias), `phase`.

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
- **Bounded 1x Auto-MT (`ff_mt_1x = auto`)**: latches one-way for the session with an in-game chat notification if sustained CPU overload drops 1x below target FPS; observer stability is preserved across `Pause` / `Slow-Mo` and disarmed on `Stop`, while `$rng tas verify` 1x trials strictly stay 1T serial for 0-diff cross-verification.
- If the foreign-thread RNG tripwire detects an unsafe RNG call outside exempt scopes, `ffmt` falls back to serial automatically to preserve 0-diff determinism; use `$rng tas ffmt reset` to re-arm.

### 4.5 DX11 Path P1 Real-Time Rewind & 5 Savestate Slots (`rewind`, `state`)
Under DirectX 11 with `mhw_tas_boot.dll` (and patched `winmm.dll`) active, the status pill turns green (**`0-ULP`**) and captures periodic keyframes in the Greenzone:
```text
$rng tas rewind status             # Show rewind status, Greenzone [F..F], RAM used/budget, interval, failures
$rng tas rewind -60                # Instant rewind 60 frames back (-1, -10, -300, etc.)
$rng tas rewind 1200               # Rewind (or forward catch-up inside Greenzone) to F1200 & pause
$rng tas rewind 1200 splice        # Rewind to F1200 and enter PAUSED [REC] splice immediately
$rng tas rewind 1200 nofallback    # Reject if outside Greenzone instead of falling back to RerunTo
$rng tas rewind budget 2048        # Set RAM budget (256..4096 MB)
$rng tas rewind interval 60        # Set keyframe capture interval (15..600 frames)
$rng tas rewind diag on            # Toggle opt-in post-restore dangling-pointer diagnostic scan
$rng tas rewind clear [all]        # Clear ring (add 'all'/'slots' to clear S1..S5 as well)

$rng tas state list                # List occupied frames for slots 0..4 (UI S1..S5)
$rng tas state save 0 opening      # Save current exact state to slot 0 (S1)
$rng tas state load 0              # Restore slot 0 (S1) bit-exact
```
- **Scope Guardrails**: Loading screens, cutscenes, area/quest transitions, or player pointer reallocation automatically clear the ring and slots to prevent cross-world corruption; hunter carts (`HP <= 0`) pause new capture while **preserving** existing keyframes and `S1..S5` slots.
- **DX12 Fallback**: Under DirectX 12 (`DX12:RERUN`), rewind / Smart Jump requests transparently fall back to **`RerunTo`** from Frame 0.

---

## 5. In-Game Overlay Drawer, Combat HUDs & 12 Hotkeys (`mhw-overlay`)

With `mhw_overlay.dll` installed, `rng_tas.dll` registers a unified **`TAS`** drawer tab, 4 HUD layers, and 12 global hotkeys:

### 5.1 6-Sub-View TAS Drawer
1. **`Play`**: Transport (`Pause/Resume`, `FF`, `+1F/+5F/+10F`, `-1F/-10F/-60F/-300F`, `FF To`, `TakeOver` [auto-closes panel], `Splice [P]`, `Stop`, `Play -r`, `Rec -r`, `Restart F0`, `Abort Rec`, `Verify10`), `S1..S5` Savestates table, `Smart Jump & Slow-Mo` (`Rewind->F` / `Rerun->F`, `1/1..1/16`), and `Tape & Better-IN-Q` (`All/Manual/Auto` filter, dropdown picker, `Quest ID`, `[MATCH]`/`[MISMATCH]` badges, `Bind to Tape`).
2. **`Step`**: All 11 `stepuntil` predicates with context-sensitive parameters (`Charge Lv`, `OC Margin`, 12 `Cancel` filters, `ActID`, `Part Any / 1..16`, `MaxF`), plus the complete **Pause Input Latch** (16 pad buttons with independent `H` Hold / `P` 1F Pulse, `Hotbar 1F Pulse` `F1..F4`/`K1..K8`, L/R stick presets + Cartesian/polar sliders, and Camera override + `From Live` / `Aim Head -> Latch`).
3. **`Frames`**: `Follow Playhead`, live `Undo / Redo`, Mini Piano-Roll (`[cursor-6 .. cursor+14]`), `Rewind->Sel` / `Splice->Sel`, `Ins +1/+5` / `Del` / `Trunc`, single-frame quick editor (`Aim Head->F`), and `Markers` manager.
4. **`RNG`**: Live `MasterSeed`/`THK`/`Crit`/`Sweetspot` telemetry & controls, `Apply Tape [rng] -> Game`, `$rng` console executor, `Fingerprint & Desync` (`Jump Desync` + `Rebaseline .fp` + Recent 16 FP Ring), `Branches & Tapes` (Fork/Load/Delete), and `Rolling Backups`.
5. **`Info`**: Full player/GS telemetry (charge/overcharge margin, cancel & pre-buffer masks, hitstop/armor flags) and monster telemetry (HP, Fatalis phase/blue flame, head aim, all 16 breakable & flinch/wound part bars, runtime diagnostics) — ideal for `Overlay` -> **Pinned Read-Only** mode.
6. **`Config`**: `Target FPS` (`30..240`), `Auto-Record`, `Auto-Skip Quest CG`, `Block Online Joins`, **`CG Skip Delay`** slider (`0..180+` ticks) & `0T/20T/25T/30T` presets, `FF Mode` + preview ms, `Scoped-MT 1x` (`Off/Auto/On` + `Reset MT Tripwire`), `Rewind Engine` (`Enable`, `Diag Scan`, `512/1024/2048MB`, `KF 30/60/120F`, `Clear`), `HUD Widgets` visibility toggles, and the `[hotkeys]` table + step sliders + `Save INI`.

### 5.2 4 HUD Widgets & 12 Global Hotkeys
- **4 Combat HUD Layers** (all respect `ScrollLock` Clean Screenshot mode and per-layer opacity):
  1. `Frame & Rewind` (ON by default): top-center mode badge, frame counter, Greenzone range bar, and golden diamond savestate markers.
  2. `Monster HP & Gauge` (ON by default): top-right monster HP, head break/flinch, and GS charge / Frostcraft / stamina gauges.
  3. `Monster Action` (opt-in): monster action ID, head distance/yaw angle, and player cancel/invuln flags.
  4. `Input Viewer` (opt-in): bottom-right live sticks/buttons and armed Pause Latch overlay.
- **12 Default Global Hotkeys** (customizable in `mhw_tas.ini` `[hotkeys]`):
  - `F6` (Pause & Open `TAS` / 2nd tap Resume & Close), `Pause` (Pause/Resume), `F7` (FF Toggle), `F8` (`-60F`), `Shift+F8` (`-10F`), `PageDown` (`+1F`), `Shift+PageDown` (`+5F`), `PageUp` (`-1F`), `F5` (Load `S1`), `Shift+F5` (Save `S1`), `Alt+F6` (`TakeOver` live splice + **auto-close panel**), `Alt+F8` (`Restart Quest F0`).

---

## 6. Determinism Verification (`verify`) & Diagnostics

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
- `desync_last.txt` classifies any first divergence into: `FRAME_INDEX_MISMATCH`, `INPUT_OR_CAMERA`, `RNG_OR_THK`, `CRIT_OR_HITBOX`, `PRE_ANCHOR_CAMP_DRIFT`, or `HASH_ONLY_SUBTLE` (and `TAS -> RNG -> Jump Desync` jumps straight to that frame).

---

## 7. MHW TAS Studio Guide

Launch `mhw_tas_studio.exe` directly (optional switches: `--pid <pid>`, `--tape <path>`):

- **Live Attach or Offline**: Auto-attaches to `MonsterHunterWorld.exe` over 64 KB Seqlock SHM + Named Pipe RPC (includes a **`Launch MHW`** button when the game isn't running); works completely offline via toolbar `Open...` / `Save As...`.
- **Top Toolbar & Controls**:
  - Transport & rewind: `Pause`/`Resume`, `Step +1/+5/+10`, **`-300F / -60F / -10F / -1F`** instant DX11 rewind buttons, **`States`** popup (`S1..S5` save/load, `512/1024/2048MB` budget, `Dangling-Ptr Diag Scan`, `Clear Ring`), `Stop`, `Abort Rec`, `Play -r`, `Restart F0`, `Rec -r`, `Take Over`, `Splice [P]`, `FF`, `FF Mode (Skip|Render)`, `Target FPS`, `1xMT:Off|Auto|On` (`MT:NT` / `MT:TRIP` & `REWIND` / `DX12: RERUN ONLY` / `REWIND:NO BOOT` pills, plus dismissible Rewind Failure toast), and `AutoRec`.
  - Quest & loadout selectors: `Q` quest ID input and `BIQ Set` selector bound to tape `[betterinq]` metadata or local Better-IN-Q sets.
  - Explicit tape I/O: `Save` / `Load` / `Backups` prevent silent disk overwrites until you choose to save.
- **Piano Roll**: Virtualized 22-column multi-thousand-frame table separating clickable gamepad action buttons (`Y/B/A/X/LB/RB/LT/RT/L3/R3`), clickable **D-Pad (`DU/DR/DD/DL`)**, clickable **`ST/BK`**, 2D popup **L-Stick / R-Stick** editors, `CAM(pitch, yaw)` / `CAM->` interpolation, standalone **Marker** column, plus clickable **Hotbar** and **KBM/Mouse** cells (and range batch `Edit KBM / Mouse [Range]...`) opening an editor for `F1..F4`/`K1..K8`, PL actions `0..101`, PL/UI mouse buttons & wheels, `Active Device`, and raw hex masks — with range insert/delete/truncate, full **Undo (`Ctrl+Z`) / Redo (`Ctrl+Y`)**, and one-click **`Rewind -> F[K+off]`** / **`Re-run -> F[K+off]`** testing.
- **Camera Panel**: `CAM(N-1)->Act(N)` computes zero-parallax pitch/yaw from hunter to monster head (with `Yaw Only` and `Yaw Offset` options) and interpolates shortest-arc across `±180°`.
- **Step Latch & StepUntil**: Stage `Pulse` or `Hold` pad/hotbar/stick/camera overrides while paused before advancing `+1F`, or trigger any of the 11 `stepuntil` conditions.
- **RNG / Sweetspot & Branches**: Inspect/edit `[rng]` settings and browse/fork/compare `.mtas` + `.fp.bin` milestones side by side.
- **Hotkeys** *(when no text field is focused)*: `Space` (Pause/Resume), `F`/`G`/`H` (`+1F`/`+5F`/`+10F`), `Backspace` / `Shift+Backspace` / `Ctrl+Backspace` (`-1F`/`-10F`/`-60F` rewind), `F5..F9` / `Shift+F5..F9` (Load/Save `S1..S5`), `Ctrl+Z` (Undo), `Ctrl+Y` (Redo), `Ctrl+S` (Save).

---

## 8. In-Game Console Command Reference (`$rng tas`)

> Commands below reflect the Release build (`rng_tas.dll` v1.1.1). Developer profiling/diagnostics (`prof`, `probe`, and `autoverify.ini` headless automation) are compiled out of Release builds and available only when built with `build.bat --dev`.

| Command | Syntax | Description |
| :--- | :--- | :--- |
| `status` | `$rng tas status` | Show mode, frame counter, FPS, `AutoSkipCG` (with `+NT` delay), Hook #0 health, FF-MT/RenderSkip/Rewind status, RNG mode, and live telemetry |
| `record` / `rec` | `record [-r] [name] [set=<id\|auto\|keep\|skip>]` | Start recording immediately or after Better-IN-Q Frame-0 restart (`-r`) |
| `autorec` | `autorec [on\|off\|status]` | Toggle automatic solo attempt recording into `tas/auto/` |
| `play` | `play [-r] [name] [set=<id\|auto\|keep\|skip>]` | Play current or named `.mtas` tape immediately or via Frame-0 restart (`-r`) |
| `takeover` / `splice` | `takeover [paused] [1..60\|slowN]` | Truncate tail after current frame and continue recording (`LIVE` or `PAUSED [REC]`) |
| `stop` | `$rng tas stop` | Stop active mode, auto-save newly created recordings, and restore prior RNG/THK/Crit state |
| `abort` | `$rng tas abort` | Discard active unsaved recording without modifying disk `.mtas` |
| `pause` / `resume` | `pause` / `resume` | Freeze or resume main simulation loop |
| `step` | `step [N]` | Advance exact `+N` frames while paused (default `1`) |
| `stepuntil` / `su` | `stepuntil <cond> [arg] [maxF] \| off` | Condition-gated stepping with 0-overshoot auto-pause |
| `rerun` | `rerun <frame> [1x\|turbo] [questId] [set=...]` | Restart from F0 using current in-memory tape and pause at `<frame>` |
| `rewind` / `rew` | `rewind <frame\|-N\|status\|clear [all]\|budget <MB>\|interval <F>\|on\|off\|diag on\|off> [splice] [nofallback]` | Instant DX11 rewind to frame/offset, or manage ring budget, keyframe interval, and diag scan |
| `state` / `slot` | `state <save\|load\|list> <0..4> [label]` | Save, load, or list savestate slots `0..4` (UI `S1..S5`) |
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
| `config` / `cfg` | `config [auto_skip_cg on\|off \| auto_skip_cg_delay <0..3600> \| join_block on\|off \| ff_mt_1x off\|auto\|on \| ff_mt_vfx_lines on\|off \| auto_rec_max_resets <1..500> \| rewind_enabled on\|off \| rewind_interval_f <15..600> \| rewind_budget_mb <256..4096> \| rewind_diag_scan on\|off]` | Query or persist `mhw_tas.ini` settings |
| `save` / `load` | `save [name]` / `load [name]` | Save or load `tas\<name>.mtas` |
| `help` | `$rng tas help` | Print command summary in console |

---

## 9. `.mtas` v1 File Format

`.mtas` is UTF-8 plain text with `[meta]`, `[betterinq]`, `[rng]`, optional `[thk_preset_body]` (`| ` prefixed lines), `[markers]`, and `[inputs]`:

```ini
# MHW:I 15.23 TAS Tape (.mtas v1)
[meta]
format_version = 1
game_build = "15.23-15539686"
quest_id = 66845
fps = 60.0000
total_frames = 120
rerecords = 0
branch = "main"
shortcut_page = 0
active_device = 0
f0_anchor = "ctrl"
# Optional opening CG policy fields (omitted = auto_skip_cg 1, cg_skip_delay_ticks 0):
# auto_skip_cg = 0
# cg_skip_delay_ticks = 25

[betterinq]
set_id = -1
set_name = ""
food_id = -1
palico_deploy = false

[rng]
master_seed = 0x0000000000003039
thk_preset = ""
crit_mode = ""
crit_rate = "auto"
sweetspot_mode = "vanilla"

[markers]
0     = "camp_f0"

[inputs]
# <dur> | <buttons+F1..F4+K1..K8> | <L-stick> | <R-stick> | <camera>
30    | NONE | L(0,0) | = | =
15    | Y+RB | L(0,1) | = | CAM(5.0,180.0)
```

- `[meta]` CG policy: `auto_skip_cg` (`0/1`, defaults to `1` for legacy tapes) and `cg_skip_delay_ticks` (`0..3600`, defaults to `0`).
- Column 1 (`dur`): positive base-10 integer (`>= 1`).
- Column 2 (buttons): `NONE` / `0`, pad tokens (`Y/B/A/X/LB/RB/LT/RT/L3/R3/DU/DR/DD/DL/START/BACK`), `F1..F4`, `K1..K8`, and raw capture prefixes (`CMD:`, `P0:`, `P1:`, `KBM:`, `KBPL:`, `KBUI:`, `DEV:`, `MPL:`, `MUI:`).
- Columns 3 & 4 (sticks): `=` (neutral) or `L(x,y)` / `R(x,y)` plus optional magnitude/trigger/pad1 sub-tokens.
- Column 5 (camera): `=` (no override), `CAM(pitch,yaw)`, or `CAM->(pitch,yaw)` (shortest-arc interpolation over `dur` frames).

---

## 10. Troubleshooting & FAQ

1. **Better-IN-Q returns `ERR_NOT_WHITELISTED` or `ERR_DISABLED`**:
   - Set `[Api] Enabled=1` and `Whitelist=tas.*.dll,rng_tas.dll` in `nativePC\plugins\BetterINQ\BetterINQ.ini`.
   - Ensure you are not on a quest Clear/Fail reward screen (restarts are safely rejected during settlement).
2. **Rewind shows `DX12:RERUN`, `NO BOOT`, or `tooLate=1` in `mhw_rng.log`**:
   - `DX12:RERUN`: Switch to DirectX 11 (`DirectX12Enable=Off`) and restart the game for Path P1 0-ULP rewind & `S1..S5`.
   - `NO BOOT`: Place `mhw_tas_boot.dll` at `<GameDir>\nativePC\plugins\mhw_tas_boot.dll` (not inside `mhw_rng\`).
   - `tooLate=1`: Install the **patched SharpPluginLoader `winmm.dll`** (bundled at the root of `mhw-rng` release zips) into `<GameDir>\winmm.dll` so `dinput8.dll` preloads strictly before `MtMain`.
3. **`H0=CHAINED` in `tas status`**:
   - Another plugin installed a detour on `sMain::updateTiming`; the Hook #0 watchdog automatically re-chained over it safely (`rech >= 1`), requiring no manual action.
4. **`ref_fp_status=DIFF` when verifying an older tape even though trials match (`2/2 PASS`)**:
   - The current run is deterministic (`trials_passed` 100%), while the older `.fp.bin` baseline came from a different state/save/build. Run `$rng tas rebaseline` after a clean full replay/verify.
5. **Steam Overlay, Alt-Tab, or title-screen return locks inputs**:
   - `rng_tas.dll` automatically strips `0xFFFFFFFF` focus/overlay lockouts during active playback/verify/pause/restart; pair with the **patched `winmm.dll`** to eliminate `ResizeBuffers` `WndProc` hook cycles.
6. **Replay ignores my local `auto_skip_cg = OFF` or `auto_skip_cg_delay` setting**:
   - Expected behavior: tapes record their own `auto_skip_cg` and `cg_skip_delay_ticks` in `[meta]` (legacy tapes default to immediate `0T` auto-skip), and replay enforces the tape's own policy while blocking live manual CG skip inputs to guarantee 0-ULP pre-F0 fade-in timing.
7. **`ffmt` reports `TRIPPED` and falls back to single-threaded fast-forward**:
   - An un-exempt worker thread invoked MIRA RNG, so the tripwire automatically degraded `ffmt` to serial mode to guarantee 0-diff determinism. Inspect details with `$rng tas status` / `$rng tas ffmt status` and run `$rng tas ffmt reset` to re-arm.
8. **1x slow-motion still happens during Recording or Playback (CPU vs GPU)**:
   - **CPU-bound slow-motion** (dense zones, `90/120+` FPS, or mid-range CPUs): `ff_mt_1x = auto` (default) automatically latches Scoped-MT ON for the session with a chat notification (or force it via `$rng tas ffmt 1x on`).
   - **GPU-bound slow-motion** (e.g., 4K HDR heavy particle overdraw/volumetric fog): pair [`mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres) for automatic GPU-timestamp `ContentScale` scaling, or lower graphics settings during recording and switch back to 4K max quality for final playback/capture (0-diff compatible because MHW performs zero GPU-to-CPU gameplay readbacks).
