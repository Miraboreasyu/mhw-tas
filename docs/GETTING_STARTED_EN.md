# mhw-tas v1.2.0 Getting Started Guide

> [中文快速上手指南](GETTING_STARTED.md) | [Back to README](../README_EN.md) | [Full English User Manual](USER_MANUAL_EN.md) | [Determinism Notes](DETERMINISM_NOTES.md)

`mhw-tas` is a deterministic Tool-Assisted Speedrun (TAS) engine for **Monster Hunter: World — Iceborne (Steam 15.23, Build `15539686`)**, featuring **DX11 Path P1 0-ULP real-time rewind & 5 savestate slots**, a **Studio-parity in-game control drawer with 12 configurable hotkeys**, and the standalone desktop editor **`mhw_tas_studio.exe`**.

Because a full MHW TAS setup coordinates several focused mods working together, this guide walks you through the **complete multi-mod stack (including `mhw-dynres` for rock-solid live FPS)**, exact install paths, recommended settings, first-launch checks, and 5-minute workflows.

---

## 1. Ecosystem & Mod Stack Matrix

### 1.1 Mod Stack Overview (Required / Strongly Recommended / Optional)

| Layer | Component | Repository / Source | Tier | Role |
| :--- | :--- | :--- | :--- | :--- |
| **Loaders** | **Stracker's Loader** (`dinput8.dll`) | Nexus Mods (community standard) | **Required** | Loads native C++ DLL plugins from `nativePC\plugins\` |
| **Loaders** | **`!CRCBypass.dll`** | Nexus Mods (required on 15.23) | **Required** | Disables 15.23 code integrity checks so engine hooks can install |
| **Loaders** | **Patched SharpPluginLoader (`winmm.dll`)** | Bundled at the root of [`Miraboreasyu/mhw-rng`](https://github.com/Miraboreasyu/mhw-rng) release zips | **Required** | Statically imported at process startup to preload `dinput8.dll` before `MtMain` (required for `mhw_tas_boot.dll` DX11 rewind/savestates), and fixes the title-return `ResizeBuffers` `WndProc` hook-cycle input freeze |
| **Core Kernel** | **`mhw-rng` (MIRA Microkernel)** | [`Miraboreasyu/mhw-rng`](https://github.com/Miraboreasyu/mhw-rng) | **Required** | Deterministic RNG / MasterSeed / hook-dispatch kernel that hosts `rng_tas.dll` (and optional `rng_thk.dll` / `rng_crit.dll`) |
| **TAS Engine** | **`mhw-tas`** (`mhw_tas_boot.dll` + `rng_tas.dll` + optional `mhw_tas_studio.exe`) | **This Repo** ([`Miraboreasyu/mhw-tas`](https://github.com/Miraboreasyu/mhw-tas)) | **Required** | `mhw_tas_boot.dll` (pre-`MtMain` allocator isolation with 82 byte-verified boot hooks for DX11 Path P1 0-ULP rewind/savestates, `KERNEL32.dll`-only) + `rng_tas.dll` (31 verified hooks + in-game UI + hotkeys) |
| **In-Game UI & Hotkeys** | **`mhw-overlay`** | [`Miraboreasyu/mhw-overlay`](https://github.com/Miraboreasyu/mhw-overlay) | **Strongly Recommended** | Unified DX11/DX12/4K HDR 2D overlay hosting the **6-sub-view Studio-parity TAS drawer**, **12 global hotkeys**, **Pinned Read-Only mode**, and **4 individually hideable combat HUD widgets** |
| **Dynamic Resolution** | **`mhw-dynres`** | [`Miraboreasyu/mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres) | **Strongly Recommended** | Drives MHW's native `ContentScale` from hardware GPU timestamps to hold target FPS at 4K/high settings with **100% 0-ULP determinism safety** |
| **Quest Restart & Loadouts** | **`Better-IN-Q`** | [`Miraboreasyu/Better-IN-Q`](https://github.com/Miraboreasyu/Better-IN-Q) | **Strongly Recommended** | Enables fast seamless quest restart (`-r` / `Play -r` / `Rec -r` / `Restart F0` / `Verify10`), `[betterinq]` tape loadout binding, and AutoRec integration |

> **Why Patched SharpPluginLoader (`winmm.dll`) Is Required**
> `MonsterHunterWorld.exe` loads `dinput8.dll` dynamically **after** `setDefaultAppAllocator` has already initialized `sAllocatorTable[1]`, so Stracker's Loader alone loads `mhw_tas_boot.dll` too late (`kBootTooLate` -> DX11 Rewind & Savestates disabled, Rerun-Only fallback). Because `winmm.dll` is statically imported by the game at process startup, **SharpPluginLoader's patched `winmm.dll`** (bundled at the root of [`Miraboreasyu/mhw-rng`](https://github.com/Miraboreasyu/mhw-rng) release zips, which also fixes the title-return `ResizeBuffers` `WndProc` input freeze) preloads `dinput8.dll` early enough for `mhw_tas_boot.dll` to hook before `MtMain`.

---

### 1.2 Why & How to Pair `mhw-dynres` with `mhw-tas`

During live 1x TAS recording, playback observation, or when running the `mhw-overlay` drawer and combat HUDs at 4K or high graphics settings (especially in GPU-heavy scenes like Ancient Forest or Castle Schrade Fatalis flames), GPU frame-time spikes can dip live FPS below your target rate (e.g. 60 or 90 FPS), making manual input rhythm feel sluggish.

[`Miraboreasyu/mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres) solves this cleanly alongside `mhw-tas`:

1. **Rock-Solid Target FPS via Hardware GPU Timestamps**: `mhw-dynres` measures actual GPU frame times and smoothly adjusts MHW's own `ContentScale` multiplier to hold your exact target FPS (e.g. `60`, `90`, or `120 FPS`) through heavy VFX spikes.
2. **100% 0-ULP Determinism Safe**: `mhw-dynres` **only scales render resolution**; it never touches simulation physics, fixed-step frame pacing, input sampling, or RNG. Meanwhile, `rng_tas.dll` freezes vanilla dynamic-resolution drift via its own hook (`sMhRender::updateDynamicResolution`), keeping recorded tapes and multi-trial `verify` runs **bit-exact (0-ULP)**.
3. **Seamless Coexistence with `mhw-overlay` & `mhw-tas`**:
   - Registers its own **`DynRes`** tab and opt-in **`DynRes Status Pill`** inside `mhw-overlay`.
   - Automatically **yields raw `F10`** to `mhw-overlay`'s unified panel toggle so there is zero hotkey conflict; its own hotkeys (`F9` / `F11`) also avoid all 12 `mhw-tas` defaults.
4. **Recommended Setup**: Open `F10` -> **`DynRes`** tab, set **Target FPS** to match your `TAS -> Config -> Target FPS` (e.g. `60` or `90`), and pick a comfortable minimum scale floor (e.g. `0.70–1.00` at 4K).

---

## 2. Exact Installation Directory Tree

Extract each archive into `<MHW Root>` (the directory containing `MonsterHunterWorld.exe`). **Pay close attention to where `mhw_tas_boot.dll` vs `rng_tas.dll` live**:

```text
<MHW Root>\
├── MonsterHunterWorld.exe
├── dinput8.dll                              # [Required] Stracker's Loader
├── winmm.dll                                # [Required] Patched SharpPluginLoader (from mhw-rng release zip root; preloads dinput8.dll early for DX11 rewind)
└── nativePC\
    └── plugins\
        ├── !CRCBypass.dll                   # [Required] 15.23 CRC bypass (plugins root)
        ├── mhw_tas_boot.dll                 # [Required] from mhw-tas-plugin-v1.2.0.zip (MUST be in plugins\, NOT mhw_rng\!)
        ├── mhw_rng.dll                      # [Required] MIRA microkernel (from mhw-rng)
        ├── mhw_rng.ini                      # [Required] MIRA config (from mhw-rng)
        ├── mhw_overlay.dll                  # [Strongly Rec] Unified 2D overlay (from mhw-overlay)
        ├── mhw_overlay.ini                  # [Strongly Rec] Overlay config (auto-generated / from mhw-overlay)
        ├── mhw_dynres.dll                   # [Strongly Rec] Dynamic resolution scaler (from mhw-dynres)
        ├── mhw_dynres.ini                   # [Strongly Rec] DynRes config (auto-generated / from mhw-dynres)
        ├── BetterINQ.dll                    # [Strongly Rec] Quest restart & loadout manager (from Better-IN-Q)
        ├── BetterINQ\
        │   └── BetterINQ.ini                # [Strongly Rec] Must enable [Api] whitelist (see below)
        └── mhw_rng\
            ├── rng_tas.dll                  # [Required] from mhw-tas-plugin-v1.2.0.zip (MIRA sub-plugin)
            ├── rng_thk.dll                  # [Optional] AI move preset / RNG control (from mhw-rng)
            ├── rng_crit.dll                 # [Optional] Critical-hit RNG control (from mhw-rng)
            └── tas\                         # [Auto-created] *.mtas tapes, *.fp.bin fingerprints, mhw_tas.ini, auto\, backups\

<Any Standalone Folder>\
└── mhw_tas_studio.exe                       # [Optional] from mhw-tas-studio-v1.2.0.zip (external desktop editor)
```

### Better-IN-Q API Whitelist (Required for `-r` Automated Restarts)

Edit `<MHW Root>\nativePC\plugins\BetterINQ\BetterINQ.ini` and ensure the `[Api]` section contains:

```ini
[Api]
Enabled=1
Whitelist=tas.*.dll,rng_tas.dll
```

---

## 3. Recommended In-Game Settings

1. **DirectX 11 (`DirectX12Enable=Off`) Strongly Recommended**:
   - **DX11**: Enables the full Path P1 heap-segregation engine — **instant 0-ULP frame-accurate Rewind** (`-1F` / `-10F` / `-60F` / `-300F` / arbitrary frame) and **`S1..S5` Savestates**, shown by the green **`0-ULP`** status badge.
   - **DX12**: Gracefully falls back to **`DX12:RERUN`** mode — recording, playback, Turbo fast-forward, conditional stepping, in-game overlay UI, TAS Studio, and **Rerun-to-Frame** all remain fully functional, while instant in-memory Rewind and `S1..S5` savestate slots are disabled.
   - How to switch: Title screen -> Options -> Display -> **DirectX 12 API = Off** (or set `DirectX12Enable=Off` in `<MHW Root>\graphics_option.ini`), then restart the game.
2. **Display Mode: Borderless Windowed**:
   - Provides the smoothest experience with `mhw-overlay`, Alt-Tab switching, and side-by-side `mhw_tas_studio.exe` without fullscreen swap-chain resets.
3. **Frame Rate Cap Matching `Target FPS`**:
   - Match your in-game Frame Rate cap (e.g. `60` / `90`, or Uncapped paired with `mhw-dynres`) to your chosen `TAS -> Config -> Target FPS`, and configure `mhw-dynres` to the same Target FPS.
4. **Save & Online Isolation**:
   - Consider disabling Steam Cloud (or using a dedicated practice save slot) when experimenting heavily with TAS loadouts/quests.
   - Solo online lock (`join_block = 1`) is enabled by default during active TAS sessions; hosting a Private Online Session is still good practice.
5. **Close In-Game Chat Before Restarts**:
   - Ensure the native chat box is closed before triggering `-r` / `Restart F0` / `Verify10` so keyboard input isn't intercepted.
6. **Align Deterministic Gameplay Options Across Saves (Important)**:
   - When replaying the same `.mtas` across different save files, keep determinism-critical in-game gameplay options strictly identical: **Camera Distance**, **Dash Controls**, **Auto-Sheathe**, **Directional Control Type**, **R1/R2 Swap**, **camera style/tracking**, etc.
   - v1.2.0 `[options]` attempts temporary in-memory masked synchronization of determinism-critical fields (without touching HUD, damage numbers, vibration, button prompt icons, etc.), but if cross-save desync still occurs, manually verify and align these in-game options first.

---

## 4. First-Launch Verification Checklist

Launch the game to the title screen or Gathering Hub, then inspect these two logs:

### 4.1 Check `<MHW Root>\nativePC\plugins\mhw_rng.log`

Look for these three confirmation lines:

1. **Boot DLL & DX11 Path P1 Rewind Segregation**:
   ```text
   [tas] Rewind connected to mhw_tas_boot.dll (bootHooked=1 tooLate=0 isD3D12=0 seg=1 slot21=0x... slot22=0x... err='')
   ```
   - `bootHooked=1`, `tooLate=0`, `seg=1`: `mhw_tas_boot.dll` hooked pre-`MtMain` cleanly.
   - `isD3D12=0`: confirms DX11 mode (`1` means `DX12:RERUN` fallback).
2. **All 31 Engine Hooks Installed**:
   ```text
   [tas] 31/31 hooks installed (chained=0)
   ```
   - Must report `31/31 hooks installed` (`chained > 0` is normal if another safe E9-chainable plugin shares a hook site).
3. **Unified Overlay & 12 Hotkeys Attached**:
   ```text
   [tas] Attached to mhw_overlay.dll ABI v1 (build=3, tab=..., layers=[...], hotkeys=12)
   ```
   - Confirms the in-game `TAS` tab, 4 HUD layers, and all 12 global hotkeys are live.

### 4.2 Check `<MHW Root>\nativePC\plugins\mhw_overlay.log`

- Confirm the DX11 (or DX12) renderer attached cleanly and registered the `TAS` tab (plus `DynRes`, etc. if installed).
- Press **`F10`** in-game: the unified overlay drawer should open with the `TAS` and `Overlay` tabs visible.

---

## 5. 5-Minute Quickstart Workflows

### 5.1 Workflow A: In-Game Keyboard / Gamepad Workflow (Recommended)

With `mhw-overlay` installed, you can record, play back, rewind, savestate, step, edit frames, and tweak RNG without ever leaving the game window:

1. **1-Tap Pause & Open (`F6`)**:
   - Press **`F6`** in a quest or Hub — pauses the simulation and opens the overlay directly onto **`TAS -> Play`** with keyboard/gamepad focus already inside the tab content.
   - Press **`F6`** a second time — resumes gameplay and closes the panel immediately.
2. **Pick a Tape & Record / Play**:
   - In **`TAS -> Play`** under `Tape & Better-IN-Q`:
     - Filter tapes with `All / Manual / Auto` and pick an existing recording in the **`Tape` dropdown picker** (1-click load), or type a new tape name (e.g. `fatalis_p1`).
     - Click **`Rec -r`** — restarts via Better-IN-Q and starts recording cleanly at **Frame 0**.
     - Press **`F6`** when done and click **`Save`** or **`Stop`** to write `nativePC\plugins\mhw_rng\tas\<name>.mtas` + `.fp.bin`.
     - Click **`Play -r`** to replay bit-exact from Frame 0. At any moment press **`F8`** to rewind, **`Shift+F5` / `F5`** to save/load slot `S1`, or click **`TakeOver`** / press **`Alt+F6`** (auto-closes panel) to splice live recording from the current frame!
3. **12 Global Hotkeys Cheat Sheet** (zero-collision defaults; toggleable in `TAS -> Config` or customizable in `mhw_tas.ini` `[hotkeys]`):

| Default Key | Action | Description |
| :--- | :--- | :--- |
| **`F6`** | Pause & Open Panel | 1st tap: pause & open directly into `TAS` tab; 2nd tap: resume & close |
| **`Pause`** | Pause / Resume | Toggle simulation pause without opening/closing the panel |
| **`F7`** | Fast-Forward Toggle | Toggle Turbo fast-forward (defaults to `RenderSkip` mode) |
| **`F8`** | Quick Rewind (`-60F`) | Rewind 60 frames (tunable via `hotkey_rewind_step_f` in `Config`) |
| **`Shift+F8`** | Precision Rewind (`-10F`) | Rewind 10 frames (tunable via `hotkey_rewind_small_f` in `Config`) |
| **`PageDown`** | Step `+1F` | Advance exactly 1 frame while paused |
| **`Shift+PageDown`** | Step `+5F` | Advance 5 frames while paused |
| **`PageUp`** | Step `-1F` | Roll back exactly 1 frame (0-ULP Path P1 checkpoint restore) |
| **`F5`** | Quick Load `S1` | Load savestate slot `S1` |
| **`Shift+F5`** | Quick Save `S1` | Save current exact state to slot `S1` (`S1..S5` available in `Play` tab) |
| **`Alt+F6`** | TakeOver Splice | Truncate playback at current frame, take over live recording, and **auto-close the overlay panel** |
| **`Alt+F8`** | Restart Quest `F0` | Restart quest via Better-IN-Q and pause at Frame 0 |

4. **Customize Pinned Telemetry & Combat HUDs (`F10`)**:
   - Press **`F10`** to open the unified drawer (full keyboard + gamepad navigation):
     - **Pinned Read-Only Telemetry**: Switch to **`TAS -> Info`** (live player/GS charge & overcharge margin/cancel windows/hitstop + monster HP + all breakable/flinch/tenderize part bars), then open the **`Overlay`** tab and enable **Pinned Read-Only** to keep it visible as a non-intrusive click-through monitor during gameplay.
     - **Toggle Individual HUD Widgets**: Under `TAS -> Config -> HUD Widgets` (or the `Overlay` tab), show/hide any layer independently:
       - `Frame & Rewind` (top-center frame counter, green rewind range bar, golden diamond savestate markers — **ON by default**)
       - `Monster HP & Gauge` (top-right monster HP, head break/flinch, stamina/Frostcraft/GS charge — **ON by default**)
       - `Monster Action` (monster action ID/distance/yaw + player cancel/invuln flags — opt-in)
       - `Input Viewer` (bottom-right live gamepad sticks/buttons + pause-latch overlay — opt-in)
     - Press **`ScrollLock`** anytime for Clean Screenshot mode (hides all overlay HUDs cleanly).

---

### 5.2 Workflow B: Desktop `mhw_tas_studio.exe` (Deep Piano-Roll & Branch Comparison)

For heavy multi-frame editing, fine KBM/hotbar tuning, camera ramping, and side-by-side branch comparison, use the standalone desktop companion **`mhw_tas_studio.exe`**:

1. Extract `mhw-tas-studio-v1.2.0.zip` anywhere and launch `mhw_tas_studio.exe`.
2. It auto-attaches to `MonsterHunterWorld.exe` over **64 KB Seqlock SHM + Overlapped Named Pipe RPC** (and also opens/saves `.mtas` files offline).
3. Key workflows:
   - **Virtualized 22-Column Piano Roll**: drag-fill buttons, click `Hotbar` slots, edit full `KBM/Mouse` popups and `Markers`, with full Undo/Redo.
   - **Precision Camera Tools**: `CAM(N-1)->Act(N)` one-click head auto-aim and shortest-arc camera interpolation, paired with instant in-memory `Rewind->Cursor` / `Rerun-to-Cursor`.
   - **Branch Comparison**: compare monster HP, head breaks, and phase milestones across multiple tape branches side-by-side.

---

## 6. Experimental Embedded Loadout / Items / Radial / Food / Options

> **Experimental**: The embedded tape sections and temporary scratch-slot application mechanism below are experimental. Cross-save edge cases may continue to evolve; back up saves and treat a fresh `verify` run as authoritative.

### 6.1 Self-Contained `.mtas` Sections

v1.2.0 can store these optional sections in `.mtas`, each Base64-encoded with framed CRC32 validation (legacy tapes without them retain their existing behavior):

- **`[equip]`**: weapon type/ID, bowgun mods, kinsect, special upgrades, augments (attack/affinity/defense/slot/health/element, etc.), armor and levels, charm, mantles and upgrades, decorations, plus optional weapon layered appearance, pendant, custom parts, Safi awaken, layered IDs, and pigments.
- **`[items]`**: 24 pouch items, 16 ammo entries, 40 item-bar slots, 40 ammo-bar slots, 4 radial wheels x 8 slots, radial names, and the active pad/PC wheel.
- **`[item_hide]`**: `0x190` bytes / 3200 item visibility bits.
- **`[food]`**: 8 meal stat integers.
- **`[options]`**: `0x80`-byte `cUserData` user-options block with determinism-masked synchronization.

### 6.2 Application Without Better-IN-Q & Safe Defaults

- **No Better-IN-Q needed to apply**: applying embedded gear/items/radial/food/options during playback **does not require Better-IN-Q**, and works even on saves that do not own the gear, decorations, augments, pouch items, or collab gestures (e.g., Witcher Igni). Temporary scratch slots unlock collab gestures (Witcher Igni / FF14 Dragoon Jump / RE etc.) in memory before quest departure / early pre-HUD, then restore them automatically.
- **Scope nuance**: `-r` / automated restarts still rely on Better-IN-Q as before, and `$rng tas equip biq` requires Better-IN-Q to capture a BIQ set. Only applying embedded playback data itself is BIQ-independent.
- **Zero permanent save mutation**: embedded data is written only temporarily in memory via scratch slots before quest departure / early pre-HUD and is restored automatically on quest exit, world leave, native restore, or `stop`; the permanent save is never mutated.
- **Runtime-only defaults (not persisted in `mhw_tas.ini`)**: `Apply` is **ON**, `Items/Radial` is **ON**, `Embed on Rec` is **ON**; **`Layered` / `apply_layered` defaults to OFF**, preserving your own layered armor and weapon layered appearance/pendant. Only explicitly enabling `Layered` applies tape layered cosmetics and pigments.

### 6.3 Coexistence with Better-IN-Q

When embedded `[food]` is active and a BIQ session patch is needed, the plugin sends `BETTERINQ_PATCH_FOOD` (`food = -1`) via an ephemeral `PatchSessionConfig` for the current session only. This suppresses Better-IN-Q's global meal override so the tape's meal is not overwritten, **without modifying `BetterINQ.ini`**.

### 6.4 Exact Controls

**Console commands**:

```text
$rng tas equip [status]                         # Query status (alias loadout)
$rng tas equip stamp [tape]                     # Stamp current live state / named tape (aliases attach / save)
$rng tas equip biq [setId|auto] [tape]          # Stamp from a Better-IN-Q set (alias frombiq)
$rng tas equip clear [tape]                     # Clear all 5 embedded sections (alias remove)
$rng tas equip on|off                           # Toggle playback apply (also accepts 1|0)
$rng tas equip layered on|off                   # Toggle tape layered appearance/pigment apply
$rng tas equip items on|off                     # Toggle pouch/bar/radial apply
$rng tas equip record on|off                    # Toggle automatic embedding while recording
```

**Overlay (`TAS -> Play -> Embedded Tape Loadout`)**:

- Status labels: `[EMBEDDED] Equip + Items + Radial`, `[EMBEDDED] Equip only (no items)`, `[NONE] No embedded loadout in tape`.
- Buttons: `Stamp Live`, `Stamp BIQ Set`, `Clear Embedded`.
- Checkboxes: `Apply`, `Layered`, `Items/Radial`, `Embed on Rec`.

**Studio (`Embedded Tape Loadout:`)**:

- Status labels: `[Equip + Items + Radial]`, `[Equip only]`, `[None]`.
- Buttons: `Stamp Live -> Tape`, `Stamp from BIQ -> Tape`, `Clear Embedded`.
- Checkboxes: `Apply`, `Layered`, `Items/Radial`, `Embed on Rec`.

### 6.5 Critical Cross-Save Determinism Warning

> **Cross-save warning**: When replaying a tape across different save files, these in-game gameplay options must match strictly: **Camera Distance**, **Dash Controls**, **Auto-Sheathe**, **Directional Control Type**, **R1/R2 Swap**, **camera style/tracking**, etc. `[options]` attempts automatic temporary masked synchronization of determinism-critical options without touching HUD, damage numbers, vibration, button prompt icons, etc. If cross-save desync still occurs, manually verify and align these in-game settings rather than relying on automatic synchronization alone.

---

## 7. Troubleshooting & FAQ

### Q1: Rewind shows `DX12:RERUN` or `NO BOOT`, and `S1..S5` are disabled?
- **`DX12:RERUN`**: You are running DirectX 12. Switch to DirectX 11 (`DirectX12Enable=Off` in `graphics_option.ini` or Title Screen Display options) and restart the game to enable Path P1 0-ULP rewind.
- **`NO BOOT`**: `mhw_tas_boot.dll` was not loaded. Make sure it is placed at **`<MHW Root>\nativePC\plugins\mhw_tas_boot.dll`** (NOT inside `nativePC\plugins\mhw_rng\`).
- **`tooLate=1` (`kBootTooLate`) in `mhw_rng.log` (DX11 Rewind & Savestates disabled, Rerun-Only fallback)**: `MonsterHunterWorld.exe` loads `dinput8.dll` dynamically after `setDefaultAppAllocator` has already initialized `sAllocatorTable[1]`, so Stracker's Loader alone loads `mhw_tas_boot.dll` too late. Install the **patched SharpPluginLoader `winmm.dll`** (bundled at the root of [`Miraboreasyu/mhw-rng`](https://github.com/Miraboreasyu/mhw-rng) release zips) at `<MHW Root>\winmm.dll` so its static import preloads `dinput8.dll` at process startup before `MtMain` (and do not late-inject `mhw_tas_boot.dll`).

### Q2: Pressing `F6` / `F10` does nothing and no in-game TAS panel appears?
- The in-game drawer and 12 global hotkeys require **`mhw-overlay`**. Install `nativePC\plugins\mhw_overlay.dll` from [`Miraboreasyu/mhw-overlay`](https://github.com/Miraboreasyu/mhw-overlay) and check `mhw_rng.log` for `[tas] Attached to mhw_overlay.dll ABI v1 ...`.
- Without `mhw-overlay`, you can still control `rng_tas.dll` via the MIRA console (`~`, `$rng tas ...`) or the external `mhw_tas_studio.exe`.

### Q3: Opening quest cutscenes (CG) are not skipped automatically, or I want a short tick delay?
- Check **`Auto-Skip Quest CG`** in `TAS -> Config` (`auto_skip_cg` in `mhw_tas.ini`). When `auto_skip_cg = OFF`, you must skip skippable cutscenes manually (if you watch the full cutscene unskipped, the tape records `auto_skip_cg = 0`); re-enable it (or run `$rng tas config auto_skip_cg on`) to restore automatic CG skipping before Frame 0.
- To wait `N` skippable ticks before auto-skipping, adjust **`CG Skip Delay`** (`0T / 20T / 25T / 30T` presets or slider) in `TAS -> Config` or run `$rng tas config auto_skip_cg_delay <N>`. Every recorded tape stamps its effective CG skip policy into `.mtas` `[meta]` and enforces it on replay regardless of live UI settings.

### Q4: How do `F10` and `mhw-dynres` interact?
- Automatically and with **zero conflict**. When `mhw_overlay.dll` is present, `mhw-dynres` yields raw `F10` to `mhw-overlay`'s unified panel toggle and exposes its controls under the **`DynRes`** tab inside the drawer (`F9`/`F11` remain conflict-free with all 12 `mhw-tas` hotkeys).

### Q5: `Play -r` / `Rec -r` fails with a Better-IN-Q whitelist or connection error?
- Verify `BetterINQ.dll` is installed and `<MHW Root>\nativePC\plugins\BetterINQ\BetterINQ.ini` includes:
  ```ini
  [Api]
  Enabled=1
  Whitelist=tas.*.dll,rng_tas.dll
  ```
- Restart the game after editing `BetterINQ.ini`.

### Q6: Keyboard/gamepad input freezes after returning to the title screen or resizing?
- Unpatched SharpPluginLoader `winmm.dll` can create a `WndProc` hook cycle on `ResizeBuffers`. Replace `<MHW Root>\winmm.dll` with the **patched `winmm.dll`** bundled at the root of [`Miraboreasyu/mhw-rng`](https://github.com/Miraboreasyu/mhw-rng) release zips.

### Q7: Coexistence notes for third-party mods (`WorldTuningTool.dll`, `QuestLoader.dll`, etc.)
- `rng_tas.dll` supports E9 detour chaining (reported as `chained=N` in `mhw_rng.log`), so safe hooks can coexist. However, any third-party mod that modifies monster stats, quest scripts, frame pacing, or global simulation state (such as `WorldTuningTool.dll`, `QuestLoader.dll`, or external frame-generation/pacing mods) will alter deterministic state and can cause desyncs when replaying tapes from a clean setup.
- **Best practice**: For reproducible runs and `verify` checks, run only the standard TAS stack listed in Section 1; if a tape targets a custom quest, document the exact custom-quest mod & version alongside the `.mtas` file.

### Q8: Does experimental embedded loadout playback still need Better-IN-Q? Why can cross-save playback still desync?
- **Applying embedded data itself does not need Better-IN-Q**: experimental scratch slots temporarily supply gear, items, radial, food, and options in memory and restore them on `stop` / quest exit without mutating permanent saves. However, `-r` automated restarts still require Better-IN-Q, and `stamp biq` requires it to read a BIQ set.
- **Align gameplay options first for cross-save runs**: make sure both saves match **Camera Distance**, **Dash Controls**, **Auto-Sheathe**, **Directional Control Type**, **R1/R2 Swap**, **camera style/tracking**, etc. Although `[options]` tries temporary masked synchronization of determinism-critical fields (excluding HUD/damage numbers/vibration/button icons), manually verify and align these options if cross-save desync occurs; use `$rng tas verify` and `$rng tas rebaseline` to distinguish consistent replay from a changed baseline.

---

Next: For the full `$rng tas` console command reference, `.mtas` v1 format spec, and desync diagnostics, see the [Full English User Manual](USER_MANUAL_EN.md).
