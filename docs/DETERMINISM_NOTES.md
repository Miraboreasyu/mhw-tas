# MHW:I 15.23 Determinism Notes (`rng_tas.dll` v1.0.0)

Technical architecture, Frame-0 state-reset checklist, Render-Skip / Scope-MT design, and diagnostic reference for deterministic TAS recording, playback, fast-forward, and verification on **Monster Hunter: World — Iceborne** (Steam 15.23, Build `15539686`, `ImageBase = 0x140000000`).

---

## 1. Determinism Architecture

### 1.1 27 Quiescence-Safe Atomic Detours + 1 MIRA RNG Pre-Hook + Patch P1

All 27 `.text` detours (indices `0..26` in `src/addr/tas_addr_hooks.h`) are verified byte-for-byte against unpacked MHW:I 15.23 prologues, contain zero RIP-relative bytes in the overwritten prologue slice, and allocate isolated 4 KB W^X relay pages (`PAGE_READWRITE` -> `PAGE_EXECUTE_READ`) inside a single 64 KB `MEM_RESERVE` arena within `±2 GB` of the target `.text` segment. One MIRA pre-hook is registered at `RVA 0x012DF4E9` (`MtRandom::nrand()` return site inside `cpObjCollision::consumeContacts`), and Patch P1 (`RVA 0x022290F0`, `cUnit::stampCurFrameDrawnPassMask`) upgrades `or [rcx+0x54], eax` to `lock or [rcx+0x54], eax` via 16-byte CAS. *(Note: `sMhUnit.v50` (`Hook_UnitMoveAfter`) proved permanently inert (`kAllowMoveAfterMask == 0`) and was cleanly removed for v1.0.0, leaving 27 active hooks, `installedHookMask == 0x07FFFFFFU`.)*

| # | RVA | Function | Patch | Role |
| :-: | :--- | :--- | :-: | :--- |
| 0 | `+0x225F9F0` | `sMain::updateTiming` | 5B | Fixed `30..240 Hz` deterministic step, scoped Turbo `+0x5C/+0x60`, monotonic phase-aligned virtual clock, single-thread lock, Pause/Step/Slow-Mo, Frame-0 Sync Barrier, `verify` FSM |
| 1 | `+0x221BF40` | `sUnit::sortMoveLine` | 6B | Early-return while determinism is active to prevent QPC-driven unit `qsort` reordering |
| 2 | `+0x1B168C0` | `sMhPad::move` | 5B | Pre-orig rumble silencing/clock-clamp; post-orig `0xFFFFFFFF` overlay-lock clearing, `cPad[0/1/Merged]` + `mHoldSec[32]` capture/inject, pre-F0 isolation, opening-CG auto-skip |
| 3 | `+0x0485D90` | `sMhKeyboard::move` | 5B | Pre-orig `+0x2C24 \|= 1` hardware suppression; post-orig 102-action PL + 64-bit UI + `holdSec[102]` + `F1–F4`/`1–8` hotbar + `activeDevice` capture/inject |
| 4 | `+0x1230BB0` | `cPlayerCommandController::update` | 6B | Pre-orig mouse smooth/delta zeroing and exact 46-bit command mask + stick overwrite |
| 5 | `+0x1FA37E0` | `uMhCamera::move` | 5B | Pre-orig live mouse/KB camera suppression (preserving `+0xA78/A7C/A90/A94` shoulder-lead IIR parity), `+0x15E8=0`, native force-sync (`+0xA08/+0xA0C/+0xA10=1`) |
| 6 | `+0x0489800` | `sMhMouse::move` | 8B | Post-orig PL + UI button/wheel capture/inject, raw button zeroing (`+0x4C..+0x58`), 6-delta zeroing, `prev=cur` cursor equalization, `activeDevice` restore |
| 7 | `+0x12DEF10` | `cpObjCollision::consumeContacts` | 5B | Zero-write RAII combat-context scope paired with MIRA pre-hook `0x012DF4E9` to isolate ambient prop tie-breaks into `'AMB0'` and generic sweetspot control into `'SWSP'` |
| 8 | `+0x229CD20` | `sRender::dispatchRenderWorkers` | 5B | Turbo Tier-2 backend `cDraw` neutralizer on non-preview `ff_mode=skip` frames (DX11 nested + DX12 flat, preserving `0x8FFFFFFF` CopyToBackBuffer & DX12 barriers) |
| 9 | `+0x229A080` | `sMhRender::move` | 5B | Commits deferred `RenderSkipController` write parity after `beginFrame` + raises `sMain+0xCC` inside SEH scope during FF-MT |
| 10 | `+0x26E4280` | `sUmbra::shadowCull` | 5B | Non-preview skip returning `0` on `ff_mode=skip`; runs 4-worker Umbra MT only when `Tier1b` `cameraCull` bound all 4 `QueryA[0..3]` workers on the same tick (serial in `Tier1a`) |
| 11 | `+0x26E3D20` | `sUmbra::cameraCull` | 5B | Raises all 4 Umbra workers (`maxPool == 4`, `effectiveThreads >= 4`) strictly in opt-in `Tier1b`, binding `QueryA[0..3]` to the active Tome |
| 12 | `+0x2283BA0` | `sMhScene::move` | 12B | Raises `sMain+0xCC` inside SEH scope during `Tier1a/1b` |
| 13 | `+0x26D9090` | `sMhSpeedTree.v30` | 5B | Raises `sMain+0xCC` inside SEH scope during `Tier1a/1b` |
| 14 | `+0x0B964A0` | `cGUIObjEffect::draw` | 5B | Scopes `g_guiObjEffectDrawDepth` + MIRA v3.7 TLS fast-bypass strictly when active mask == `RenderMove` |
| 15 | `+0x26E44C0` | `sUmbra::shadowCull2` | 5B | Non-preview shadow-cull #2 skip returning `0`; 4-worker Umbra MT on preview frames (`QueryB[0..3]` self-rebound per worker) |
| 16 | `+0x222E630` | `uBaseModel::drawModel` | 5B | Non-preview `cDraw` submission strip across main + worker threads on `ff_mode=skip` |
| 17 | `+0x22E2210` | `sMhInstancing.v50` | 5B | Scopes instancing visibility/update worker dispatch during `Tier1a/1b` |
| 18 | `+0x22ADAE0` | `sNetwork::move` | 5B | Non-preview dual-tier skip (full skip offline; 10 Hz lobby heartbeat in online solo; never skips live multiplayer) |
| 19 | `+0x221ACE0` | `sUnit::moveLine` | 6B | Queue-drain + deterministic split-pass selective MT on pure `Line 15` (`uGimmickModel`/`uGimmickSpeedTree`/`uIvyRope`/`uBind*`), `Line 10` (`uBind*`), and default-ON `Line 19` & `Line 34` pure `uMhEffect`/`uBindMhEffect` VFX (excluding Wwise-attached instances), keeping `uEpv`/player/combat units in exact-order serial tail |
| 20 | `+0x22302B0` | `uBaseModel::setupMaterialConstants` | 5B | Non-preview constant-buffer upload strip on `ff_mode=skip` |
| 21 | `+0x26DC690` | `uSpeedTree::setupMaterialConstants` | 5B | Non-preview SpeedTree constant-buffer upload strip on `ff_mode=skip` |
| 22 | `+0x262DFE0` | `cEffectEmitter::drawSubA` | 5B | Non-preview effect emitter draw strip on `ff_mode=skip` |
| 23 | `+0x262E8B0` | `cEffectEmitter::drawSubB` | 5B | Non-preview effect emitter draw strip on `ff_mode=skip` |
| 24 | `+0x2231130` | `uBaseModel::uploadInstanceLightCb` | 5B | Non-preview instance light CB upload strip on `ff_mode=skip` |
| 25 | `+0x1B20030` | `sMhWwiseManager::move` | 8B | Wwise Queue1 backpressure wake (`cWwiseUpdateThread::wake`) on `>= 75%` full ring buffer |
| 26 | `+0x2650C50` | `Queue1::push` | 5B | Filters stateless spatial audio telemetry (`op 4/5/6/17`) on non-preview `ff_mode=skip` frames while always forwarding `SetState`/`PostEvent`/refcounted items |

**Compile-Time Separation (`src/tas_config_macros.h`)**:
- **Release (`TAS_DEV_TOOLS=0`, `TAS_UNIT_TESTS_ENABLED=0`)**: compiles out `prof`, `probe`, `autoverify.ini`, and all `*ForTest` injection seams (while retaining default-ON deterministic `ff_mt_vfx_lines` for `Line 19`/`Line 34` VFX); Release `rng_tas.dll` imports **`KERNEL32.dll` only**.
- **Developer (`build.bat --dev`, `TAS_DEV_TOOLS=1`)**: enables the QPC phase profiler (`prof`), `probe`, and `autoverify.ini` headless runner support.

### 1.2 Clock, Threading, Input, RNG & Audio Guarantees

- **True Single-Thread Baseline & Bounded 1x Scoped-MT**: Locks both `sMain+0xCC` (`mThreadNum`) and `sMain+0xD0` (`mRequestThreadNum`), strictly guarded on `sMain+0x90 != 0` (`mThreadsCreated`), transiently raising `+0xCC` only inside verified SEH-guarded pure scopes equipped with a foreign-thread RNG tripwire (`OnGlobalRngObserver`). For 1x `Recording` / `Playing`, `ff_mt_1x = off|auto|on` (default `auto`) uses a dual-path CPU-work / frame-budget leaky-bucket one-way session latch with session-level observer stability across `Pause` / `Slow-Mo`, while `Verify10` 1x trials remain strictly 1T serial for cross-verification.
- **Fixed Selectable FPS & Phase-Aligned Virtual Clock**:
  - Supports deterministic `30..240` FPS (`deltaSec = 1.0f / targetFps`) with phase-aligned bases (`kWallFramePhaseAlign = 420,000`, `kWallMsPhaseAlign = 60,000`) and monotonic `mStartQpcTick` adjustment (`ComputeMonotonicStartQpcTick`) on exit so `mWallMs` never snaps backward.
- **Gamepad Rumble Silencing, Multi-Device Input & Radial Page Parity**:
  - Neutralizes pad rumble motors (`sMhPad+0x1CA/+0x4A2/+0x77A/+0xA52 = 1`) during virtual-clock pause/replay/turbo/slow-mo.
  - Captures/injects Gamepad, full 102-action KBM + UI, `cmdCtrl`, `uMhCamera`, and `sMhMouse`, equalizes `sMhMouse` `prev=cur`, locks `sMhGUI+0x15D74/+0x15D78`, and snapshots/restores `[activeSave+0xF4938]` / `[sUserData+0x17CA8]`.
- **Companion RNG Interop (`mhw.thk` / `mhw.crit`), Generic Sweetspot (`'SWSP'`) & Ambient Isolation (`'AMB0'`)**:
  - Automatically toggles MIRA `TAKEOVER`, executes `ResetEpoch()` + `thk reset` + `crit reset` on restart & Frame-0, and bundles `[thk_preset_body]` / `crit` / `sweetspot` inside `.mtas` for cross-machine reproducibility.
- **Zero Hook Pollution**: No DirectX/`Present`, `WndProc`, `WH_KEYBOARD`, `MtRandom`, `HitDispatch`, or `GuardDispatch` hooks. Hook #0 includes a watchdog that auto-rechains over third-party non-CAS `E9` detours.

---

## 2. Frame-0 State Reset Checklist

Executed symmetrically inside `ExecuteFrame0SyncBarrier` -> `FlushCmdCtrlAndCameraSEH` on **RECORD, PLAY (`1x`/Turbo), VERIFY, and RESTART/PAUSE Frame 0** under isolated SEH blocks:

1. **Synchronous Native Loading Fence**: Reads `sMhGUI (+0x268>4, +0x278) -> slot 4 -> +0x1D04` synchronously on the simulation thread (`== 0` idle; `== 3` fade-out for `f0_anchor = "ctrl"`).
2. **RNG & Companion Services**: `TAKEOVER` + `ResetEpoch()` + `thk reset` + `crit reset`.
3. **Clock & Threading**: Aligned `mWallFrame` / `mWallMs`, fixed `targetFps`, `mThreadNum = 1`.
4. **Input & Shortcut Page**: Zero residual buffered pad/cmd/mouse deltas, `prev=cur`, restore initial `activeDevice` & `shortcutPage`.
5. **Camera Subsystems**: Zero pad coasting velocities (`+0xA78..+0xAA4`), reset wall-raycast `float[200]` rings & `cAverageBuffer` (preserving vtables `+0x2DC0/+0x2DE8`), reset auto-framing spring (`+0x16E8..+0x1740`, preserving vtable `+0x16E0`), refill 50-frame `dt` ring with `1.0f / targetFps`, reset shoulder-lead IIR (`+0xF74/+0xF90/+0xF94`), reset lerp anchors & proximity offsets (`cam+0x440..+0x7C0`, `hmCtrl+0x2630..+0x2650`, preserving easing vtables/fn ptrs).
6. **Skeleton IIR & Persistent Blend-Walk Reset**: Resets `cpLookAt`, `cpPlLookAtController`, `cpUpperBodyAdjust`, and `cpPendulum` IIR histories plus persistent weapon blend-walk states across QuickRestarts.
7. **Animation Inactive/OverFrame Slots (`cpAnimationLayer`)**: Triple-vft-verified reset of inactive animation slots and over-frame timers.
8. **Player Emote ID & Lazy Collision Nodes**: Clears `uPlayer+0x13CC0 = -1` and flags inactive weapon `cNode`s (`mDestroyReq +0xB0 = 1`) for clean Frame-0 compaction without leaking `mSweptState == 2` across QuickRestarts.

---

## 3. Verification Coverage & Diagnostic Workflow

- **Offline Verification Suite (`run_tests.bat`)**: **64/64 suites pass** (`test_tas_offline.exe`), covering byte-exact prologue checks against `text_1523.bin` for all 27 hooks + Patch P1 + `cSteamSession` + `sMhCollision::vft` + MoveLine queue helpers + `cWwiseUpdateThread::wake`, atomic CAS detour install/quiescence, 3-layer E9 chaining, `.mtas`/`.fp.bin` round-trips, BetterINQ loadout & `PatchSessionConfig` handling, Seqlock SHM & Named Pipe IPC, Render-Skip DX11/DX12 neutralization, Scope-MT SEH unwind & tripwires, Wwise Queue1 backpressure, animation slot reset, v1.0.0 release hardening, and 1x Scoped-MT `auto` overload detector & session lifecycle (Test 64).
- **In-Game Diagnostic Workflow**:
  1. Run `$rng tas status`: confirm `Hooks=0x07FFFFFF`, `H0=OK` or `H0=CHAINED` with incrementing `ticks`, `thr=1`, `RNG=TAKEOVER`, and `BetterINQ` ready.
  2. Run `$rng tas verify 2 <tape> --ff --frames <N>` (or `--ff-all`).
  3. Inspect `nativePC\plugins\mhw_rng\tas\verify10_report.txt` (`trials_passed` & `ref_fp_status`) and `desync_last.txt` (`diag[F-1]` / `diag[F]` `*`-prefixed sub-ULP deltas and `gameplay_diff`).
