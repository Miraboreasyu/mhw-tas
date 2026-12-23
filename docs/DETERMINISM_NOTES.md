# MHW:I 15.23 Determinism Notes (`mhw_tas_boot.dll` + `rng_tas.dll` v1.2.0)

Technical architecture, DX11 Path P1 0-ULP rewind/savestate segregation, Frame-0 state-reset checklist, Render-Skip / Scope-MT design, pre-Frame-0 CG determinism, experimental embedded tape state, Playing ULP tolerance, and diagnostic reference for **Monster Hunter: World — Iceborne** (Steam 15.23, Build `15539686`, `ImageBase = 0x140000000`).

---

## 1. Determinism Architecture

### 1.1 31 Quiescence-Safe Atomic Detours + 1 MIRA RNG Pre-Hook + Patch P1

All 31 `.text` detours (indices `0..30` in `src/addr/tas_addr_hooks.h`, `installedHookMask == 0x7FFFFFFFU`) are verified byte-for-byte against unpacked MHW:I 15.23 prologues, contain zero RIP-relative bytes in the overwritten prologue slice, and allocate isolated 4 KB W^X relay pages (`PAGE_READWRITE` -> `PAGE_EXECUTE_READ`) inside a single 64 KB `MEM_RESERVE` arena within `±2 GB` of the target `.text` segment. One MIRA pre-hook is registered at `RVA 0x012DF4E9` (`MtRandom::nrand()` return site inside `cpObjCollision::consumeContacts`), and Patch P1 (`RVA 0x022290F0`, `cUnit::stampCurFrameDrawnPassMask`) upgrades `or [rcx+0x54], eax` to `lock or [rcx+0x54], eax` via 16-byte CAS.

| # | RVA | Function | Patch | Role |
| :-: | :--- | :--- | :-: | :--- |
| 0 | `+0x225F9F0` | `sMain::updateTiming` | 5B | Fixed `30..240 Hz` deterministic step, scoped Turbo `+0x5C/+0x60`, monotonic phase-aligned virtual clock, single-thread lock, Pause/Step/Slow-Mo, Frame-0 Sync Barrier, `verify` FSM |
| 1 | `+0x221BF40` | `sUnit::sortMoveLine` | 6B | Early-return while determinism is active to prevent QPC-driven unit `qsort` reordering |
| 2 | `+0x1B168C0` | `sMhPad::move` | 5B | Pre-orig rumble silencing/clock-clamp; post-orig `0xFFFFFFFF` overlay-lock clearing, `cPad[0/1/Merged]` + `mHoldSec[32]` capture/inject, pre-F0 isolation, opening-CG auto-skip & delay |
| 3 | `+0x0485D90` | `sMhKeyboard::move` | 5B | Pre-orig `+0x2C24 \|= 1` hardware suppression; post-orig 102-action PL + 64-bit UI + `holdSec[102]` + `F1–F4`/`1–8` hotbar + `activeDevice` capture/inject |
| 4 | `+0x1230BB0` | `cPlayerCommandController::update` | 6B | Pre-orig mouse smooth/delta zeroing and exact 46-bit command mask + stick overwrite |
| 5 | `+0x1FA37E0` | `uMhCamera::move` | 5B | Pre-orig live mouse/KB camera suppression (preserving `+0xA78/A7C/A90/A94` shoulder-lead IIR parity), `+0x15E8=0`, native force-sync (`+0xA08/+0xA0C/+0xA10=1`) |
| 6 | `+0x0489800` | `sMhMouse::move` | 8B | Post-orig PL + UI button/wheel capture/inject, raw button zeroing (`+0x4C..+0x58`), 6-delta zeroing, `prev=cur` cursor equalization, `activeDevice` restore |
| 7 | `+0x12DEF10` | `cpObjCollision::consumeContacts` | 5B | Zero-write RAII combat-context scope paired with MIRA pre-hook `0x012DF4E9` to isolate ambient prop tie-breaks into `'AMB0'` and generic sweetspot control into `'SWSP'` |
| 8 | `+0x229CD20` | `sRender::dispatchRenderWorkers` | 5B | Turbo Tier-2 backend `cDraw` neutralizer on non-preview `ff_mode=skip` frames (DX11 nested + DX12 flat, preserving `0x8FFFFFFF` CopyToBackBuffer & DX12 barriers) |
| 9 | `+0x229A080` | `sMhRender::move` | 5B | Commits deferred `RenderSkipController` write parity after `beginFrame`, routes transient render allocs to `Slot 0x21` (`EnterSideArena`), raises `sMain+0xCC` inside SEH scope during FF-MT |
| 10 | `+0x26E4280` | `sUmbra::shadowCull` | 5B | Non-preview skip returning `0` on `ff_mode=skip`; runs 4-worker Umbra MT only when `Tier1b` `cameraCull` bound all 4 `QueryA[0..3]` workers on the same tick (serial in `Tier1a`) |
| 11 | `+0x26E3D20` | `sUmbra::cameraCull` | 5B | Raises all 4 Umbra workers (`maxPool == 4`, `effectiveThreads >= 4`) strictly in opt-in `Tier1b`, binding `QueryA[0..3]` to the active Tome |
| 12 | `+0x2283BA0` | `sMhScene::move` | 12B | Raises `sMain+0xCC` inside SEH scope during `Tier1a/1b` and consumes post-scene temporal history reset flags after rewind |
| 13 | `+0x26D9090` | `sMhSpeedTree.v30` | 5B | Raises `sMain+0xCC` inside SEH scope during `Tier1a/1b` |
| 14 | `+0x0B964A0` | `cGUIObjEffect::draw` | 5B | Scopes `g_guiObjEffectDrawDepth` + MIRA v3.7 TLS fast-bypass strictly when active mask == `RenderMove` |
| 15 | `+0x26E44C0` | `sUmbra::shadowCull2` | 5B | Non-preview shadow-cull #2 skip returning `0`; 4-worker Umbra MT on preview frames (`QueryB[0..3]` self-rebound per worker) |
| 16 | `+0x222E630` | `uBaseModel::drawModel` | 5B | Non-preview `cDraw` submission strip across main + worker threads on `ff_mode=skip` |
| 17 | `+0x22E2210` | `sMhInstancing.v50` | 5B | Scopes instancing visibility/update worker dispatch during `Tier1a/1b` |
| 18 | `+0x22ADAE0` | `sNetwork::move` | 5B | Non-preview dual-tier skip (full skip offline; 10 Hz lobby heartbeat in online solo; never skips live multiplayer) and routes network allocs to `Slot 0x21` |
| 19 | `+0x221ACE0` | `sUnit::moveLine` | 6B | Queue-drain + deterministic split-pass selective MT on pure `Line 15` (`uGimmickModel`/`uGimmickSpeedTree`/`uIvyRope`/`uBind*`), `Line 10` (`uBind*`), and default-ON `Line 19` & `Line 34` pure `uMhEffect`/`uBindMhEffect` VFX (excluding Wwise-attached instances), keeping `uEpv`/player/combat units in exact-order serial tail |
| 20 | `+0x22302B0` | `uBaseModel::setupMaterialConstants` | 5B | Non-preview constant-buffer upload strip on `ff_mode=skip` |
| 21 | `+0x26DC690` | `uSpeedTree::setupMaterialConstants` | 5B | Non-preview SpeedTree constant-buffer upload strip on `ff_mode=skip` |
| 22 | `+0x262DFE0` | `cEffectEmitter::drawSubA` | 5B | Non-preview effect emitter draw strip on `ff_mode=skip` |
| 23 | `+0x262E8B0` | `cEffectEmitter::drawSubB` | 5B | Non-preview effect emitter draw strip on `ff_mode=skip` |
| 24 | `+0x2231130` | `uBaseModel::uploadInstanceLightCb` | 5B | Non-preview instance light CB upload strip on `ff_mode=skip` |
| 25 | `+0x1B20030` | `sMhWwiseManager::move` | 8B | Wwise Queue1 backpressure wake (`cWwiseUpdateThread::wake`) on `>= 75%` full ring buffer |
| 26 | `+0x2650C50` | `Queue1::push` | 5B | Filters stateless spatial audio telemetry (`op 4/5/6/17`) on non-preview `ff_mode=skip` frames while always forwarding `SetState`/`PostEvent`/refcounted items |
| 27 | `+0x1AF2B60` | `sMhMain::move` | 9B | Top-of-frame rewind quiescence boundary (`OnActiveFramePre`, `DrainPendingMainThreadOps`, `ExecuteRestoreCommon`, `ExecuteSaveSlot` / `ExecuteLoadSlot`, `NotifyCatchupFrame`) |
| 28 | `+0x2651620` | `WwiseQueue1::drain` | 6B | Cooperative pause gate (`ThreadGateController::OnWwiseQ1DrainPre`) parking Wwise queue drain cleanly during rewind restore |
| 29 | `+0x1AC42F0` | `sMhCamera::move` | 7B | Pause/idle shake & RNG gate preventing camera idle/shake drift while TAS simulation is paused |
| 30 | `+0x229ED30` | `sMhRender::updateDynamicResolution` | 6B | Freezes vanilla dynamic-resolution feedback during `RenderSkip` and ensures 0-ULP coexistence with [`mhw-dynres`](https://github.com/Miraboreasyu/mhw-dynres) |

**Compile-Time Separation (`src/tas_config_macros.h`)**:
- **Release (`TAS_DEV_TOOLS=0`, `TAS_UNIT_TESTS_ENABLED=0`)**: compiles out `prof`, `probe`, `autoverify.ini`, and all `*ForTest` injection seams (while retaining default-ON deterministic `ff_mt_vfx_lines` for `Line 19`/`Line 34` VFX); both `mhw_tas_boot.dll` and Release `rng_tas.dll` import **`KERNEL32.dll` only**.
- **Developer (`build.bat --dev`, `TAS_DEV_TOOLS=1`)**: enables the QPC phase profiler (`prof`), `probe`, and `autoverify.ini` headless runner support.

### 1.2 Clock, Threading, Input, Pre-F0 CG Policy & RNG Guarantees

- **True Single-Thread Baseline & Bounded 1x Scoped-MT**: Locks both `sMain+0xCC` (`mThreadNum`) and `sMain+0xD0` (`mRequestThreadNum`), strictly guarded on `sMain+0x90 != 0` (`mThreadsCreated`), transiently raising `+0xCC` only inside verified SEH-guarded pure scopes equipped with a foreign-thread RNG tripwire (`OnGlobalRngObserver`). For 1x `Recording` / `Playing`, `ff_mt_1x = off|auto|on` (default `auto`) uses a dual-path CPU-work / frame-budget leaky-bucket one-way session latch with session-level observer stability across `Pause` / `Slow-Mo`, while `Verify10` 1x trials remain strictly 1T serial for cross-verification.
- **Fixed Selectable FPS & Early Pre-F0 Sync**:
  - Supports deterministic `30..240` FPS (`deltaSec = 1.0f / targetFps`) with phase-aligned bases (`kWallFramePhaseAlign = 420,000`, `kWallMsPhaseAlign = 60,000`) and monotonic `mStartQpcTick` adjustment (`ComputeMonotonicStartQpcTick`) on exit so `mWallMs` never snaps backward.
  - During `Play`, `Verify10`, `Pause` (with tape), or `AutoVerifyWarmup` (with tape), `BeginRestartSequence` immediately pre-locks `targetFps_` to the loaded tape's `[meta] fps` before entering `WaitingControl`, preventing pre-Frame-0 simulation/HUD cadence mismatch.
- **Pre-Frame-0 Opening Cutscene (CG) Skip Determinism**:
  - `ResolvePreFrame0CgPolicy` evaluates opening quest CG handling (`sEventDemo` Path A / Path B) per restart:
    - During **Recording / blank `Restart F0`**, `PollPreFrame0SkippableCgOnMainThread` counts skippable CG ticks (`0..N`), waiting `auto_skip_cg_delay` ticks (`0..3600`) when `auto_skip_cg = ON`, or tracking the exact tick of manual skip when `auto_skip_cg = OFF`, or recording `auto_skip_cg = 0` if the cutscene completes unskipped. `ExecuteFrame0SyncBarrier` stamps `cgAutoSkip` and `cgSkipDelayTicks` into `.mtas` `[meta]`.
    - During **Replay / `Verify10` / tape-backed restarts**, `ResolvePreFrame0CgPolicy` strictly enforces the tape's recorded `auto_skip_cg` + `cg_skip_delay_ticks` regardless of live UI config, and blocks live manual pad/KB skip inputs (`ZeroAllPadChannelsSEH` / `SetKeyboardSuppressPreOrigSEH`) so pre-F0 fade-in timing never drifts.
- **Gamepad Rumble Silencing, Multi-Device Input & Radial Page Parity**:
  - Neutralizes pad rumble motors (`sMhPad+0x1CA/+0x4A2/+0x77A/+0xA52 = 1`) during virtual-clock pause/replay/turbo/slow-mo.
  - Captures/injects Gamepad, full 102-action KBM + UI, `cmdCtrl`, `uMhCamera`, and `sMhMouse`, equalizes `sMhMouse` `prev=cur`, locks `sMhGUI+0x15D74/+0x15D78`, and snapshots/restores `[activeSave+0xF4938]` / `[sUserData+0x17CA8]`.
- **Companion RNG Interop (`mhw.thk` / `mhw.crit`), Generic Sweetspot (`'SWSP'`) & Ambient Isolation (`'AMB0'`)**:
  - Automatically toggles MIRA `TAKEOVER`, executes `ResetEpoch()` + `thk reset` + `crit reset` on restart & Frame-0, and bundles `[thk_preset_body]` / `crit` / `sweetspot` inside `.mtas` for cross-machine reproducibility.
- **Zero Hook Pollution**: No DirectX/`Present`, `WndProc`, `WH_KEYBOARD`, `MtRandom`, `HitDispatch`, or `GuardDispatch` hooks in `rng_tas.dll` (and `mhw-overlay` callbacks run strictly on `RenderingThread` reading POD snapshots and dispatching via `TasEngine::EnqueueUiCmd` with zero `MtAllocator` allocations). Hook #0 includes a watchdog that auto-rechains over third-party non-CAS `E9` detours.

### 1.3 Experimental Embedded `.mtas` State & Cross-Save Option Masking

The v1.2.0 embedded-loadout mechanism is **experimental**. `.mtas` may carry self-contained Base64 + framed-CRC32 sections:

- **`[equip]`**: weapon type/ID, bowgun mods, kinsect, special upgrades, augments, armor/levels, charm, mantles/upgrades, decorations, and optional weapon layered appearance, pendant, custom parts, Safi awaken, layered IDs, and pigments.
- **`[items]`**: 24 pouch items, 16 ammo entries, 40 item-bar slots, 40 ammo-bar slots, 4 radial wheels x 8 slots, radial names, and active pad/PC wheel.
- **`[item_hide]`**: `0x190` bytes / 3200 visibility bits.
- **`[food]`**: 8 meal stat integers.
- **`[options]`**: `0x80`-byte `cUserData` user-options block (`save + 0x1403D8..+0x140457`), applied through `ApplyGameOptionsMasked` so only determinism-critical offsets are synchronized.

Applying these sections during playback **does not require Better-IN-Q** and works on saves that do not own the gear, decorations, augments, pouch items, or collab gestures (e.g., Witcher Igni). Temporary scratch slots unlock collab gestures (Witcher Igni, FF14 Dragoon Jump, RE etc.) in memory before quest departure / early pre-HUD and restore them automatically. All state changes are in-memory scratch applications with **zero permanent save mutation**, restored on quest exit, world leave, native restore, or `stop`. Runtime toggles are not persisted in `mhw_tas.ini`: `Apply`, `Items/Radial`, and `Embed on Rec` default ON, while **`Layered` / `apply_layered` defaults OFF** to preserve the player's own layered armor and weapon layered/pendant; enabling it opts into tape layered appearance/pigments.

When embedded `[food]` is active and a BIQ session patch is needed, the plugin uses an ephemeral `PatchSessionConfig` sending `BETTERINQ_PATCH_FOOD` with `food = -1` to suppress Better-IN-Q's meal writer for that session only, **without modifying `BetterINQ.ini`**.

**Cross-save determinism requirement**: when replaying across different save files, determinism-critical in-game gameplay options must match strictly: **Camera Distance**, **Dash Controls**, **Auto-Sheathe**, **Directional Control Type**, **R1/R2 Swap**, **camera style/tracking**, etc. `[options]` attempts automatic temporary masked synchronization of these determinism-critical options without touching HUD, damage numbers, vibration, button prompt icons, etc. If cross-save desync still occurs, users must manually verify and align these in-game settings rather than relying on automatic masking alone.

### 1.4 Hub Warmup QuickReset, Frame-0 `uEnemy` Cleanup & Playing ULP Tolerance

- **Hub Warmup QuickReset (`hub_warmup_quickreset`, default `1`)**: for Hub-origin `Play` / `RerunTo` (with `.fp.bin`), Hub-origin `Verify10`, and loadout-change `ResetToHub -> HubApplyLoadout`, the engine chains a one-time Hub warm-up entry into an immediate homogeneous in-quest `QuickReset` (`setId = -1`), targeting 0-ULP Hub-origin vs QuickReset parity and eliminating the observed 3-ULP Cold-Hub vs QuickReset ClutchAxis bone drift.
- **Frame-0 non-destructive enemy cleanup (`ResetActiveEnemiesF0StateSEH`)**: cleans inactive `uEnemy` animation slots only when `motId == -1`, lazy-collision inactive nodes, and dead/duplicate active entries while preserving active motion slots and timers.
- **Playing sub-mm ULP tolerance (`play_ulp_tolerance`, default `1`)**: active only in `Playing`, never in `Verify`. `IsBenignSubMmUlpDrift` tolerates finite float-rounding drift strictly `<= 0.005 cm` for `plPos` / `emPos`, guarded by a near-zero ULP false-positive check and sub-field integrity checks (discrete actions/flags/HP/RNG/quest timer/stamina/Frostcraft/head-break state must match). It rejects Frame 0, hash-only drift, missing/forged/ambiguous snapshots, and large motion drift. **`Verify` / `CompareFingerprints` remains strictly 0-ULP.**
- **Signed-ULP hex diagnostics**: `FormatFingerprintUlpHexDiff` canonicalizes `-0.0/+0.0` and emits compact `field=0xEXP->0xACT(ulp=+N,d=...)` entries such as `plPos.x=0x44E9C81F->0x44E9C822(ulp=+3,d=...)`.

### 1.5 Capture Service, `mhw_hook` & Release Infrastructure

- **Profile A exact-capture service API**: `include/mhw_tas_capture_api.h`, service name `mhw.tas.capture` (API v1), with fixed callbacks for post-main-move, post-cmd-ctrl, post-move-line, post-contacts, and pre-active-tick hooks.
- **`mhw_hook` submodule**: hook engineering migrated to `third_party/mhw_hook`; `mhw_tas_boot.dll` now has **82** byte-verified hooks, while the **31** `rng_tas.dll` TAS hooks remain unchanged.
- **Boot exit-time allocator guard**: `MtScalableAllocator_HeaderDelete` / `MtScalableAllocator::operator delete` prevents `MtDefaultAllocator::Free` from reading `[ptr - 0x10]` for boot header-page pointers on process exit.
- **Rolling `nightly` CI**: GitHub Actions builds plugin + Studio, runs the offline tests, packages nightly archives, and publishes a prerelease; tagged release archives remain `mhw-tas-plugin-v1.2.0.zip` and `mhw-tas-studio-v1.2.0.zip`.
- **Atomic tape rename**: `.mtas` + optional `.fp.bin` move/rollback in `RenameTapeOnMainThread`, including case-only renames and `auto/` extraction, allowed only in `Idle`/`Paused` outside AutoRec.

---

## 2. DX11 Path P1 0-ULP Rewind & Savestate Architecture

### 2.1 `mhw_tas_boot.dll` (Pre-`MtMain` Structural Segregation & Epoch Quarantine)

`mhw_tas_boot.dll` (`boot/`, `include/mhw_tas_boot_api.h`) imports **`KERNEL32.dll` only**, exports `MhwTasBoot_GetApi`, and installs **82 byte-verified 16-byte-CAS-safe hooks** (`boot/boot_addresses.h`, built through the `third_party/mhw_hook` submodule) strictly before `MtMain` initializes `sAllocatorTable[1]` (requiring static `winmm.dll` preload of `dinput8.dll`; late loading sets `tooLate=1` and disables DX11 rewind cleanly):

1. **Mechanism 2 — Structural Allocator Segregation (`boot_segregation.cpp`)**:
   - **`Slot 0x21` (`TAS_SideArena`)**: isolates non-simulation singletons (`cD3DRender`, `sMhRender`, `sShader`, `sMhResource`, `sMhNetwork`), Steam/render/resource/font/SDF background threads, and transient render/network scopes (`EnterSideArena`/`LeaveSideArena`) out of simulation heaps.
   - **`Slot 0x22` (`AK_SDK`)**: splits Wwise `AK::AllocHook`/`AK::FreeHook` pools out of `Slot 0x14`.
   - **`MtScalableAllocator::Free` O(1) True-Owner Dispatch**: redirects frees across segregated slots via `sAllAllocators[regId]`.
   - **Exit-time Boot Header Guard (`MtScalableAllocator_HeaderDelete`)**: `MtScalableAllocator::operator delete` avoids entering `MtDefaultAllocator::Free` for `g_bootHeaderPage` pointers, preventing invalid `[ptr - 0x10]` reads during process teardown.
   - **Write-Watched Simulation Heap Tracking**: injects `MEM_WRITE_WATCH` on watched simulation `MT_VirtualAlloc` chunks, tracked in a 65,536-entry static `.bss` hash table with zombie slab retention and monotonic 64-bit `captureSerial`.
2. **Mechanism 3 — Exact Refcount-Conserving Epoch Quarantine (`boot_quarantine.cpp`)**:
   - Intercepts ctor/addRef/release lifecycles for `nDraw::Resource` (`+0x48`), `nDraw` base (`+0x08`), and `cResource` (`+0x5C`), plus `OutlineFontManager` / `DistanceFieldManager` glyph caches and `MT_VirtualFree_*` VM releases.
   - Defers post-keyframe releases in bounded epoch journals; on rollback (`RollbackToEpoch(K)`), discards post-`K` deferred releases, undoes post-`K` `addRef`s, and force-releases post-`K` births while memory is still valid; on ring eviction (`EvictEpochsBefore`), commits aged entries and frees obsolete resources.
3. **Structural Allocator Restore Barrier**: `BeginRestoreBarrier(timeoutMs)` / `EndRestoreBarrier()` parks all non-main threads at MT allocator and VM entry points before any memory restoration occurs.

### 2.2 `src/state_runtime/` (`namespace mhw_state`) & `TasRewindEngine`

- **`src/state_runtime/`** (12 self-contained files): cleanly encapsulates engine-state virtualization (`SMhRenderLiveSpans`, `SPrimitiveLiveSpans` including `PrimitiveGpu`, `PrimitiveGpuPhysics`, `PrimitiveTubeLight`, `PrimitiveLayoutCache`, `PrimitiveGpuOcclusion`, `PrimitiveGpuShapeMesh`, `PrimitiveGpuData`, `sMhGUI` VB/IB rings, `sMhScene` + `uOcean` rings, `sMhInstancing`, `sMhSpeedTree`, and live OS `CRITICAL_SECTION` preservation), Wwise audio diff-resync (`PreRestoreWwiseDrainAndDiffSEH` / `PostRestoreWwiseResyncSEH`), `ThreadGateController` (UI `PeekMessageW` IAT + Hook #28 `WwiseQueue1::drain` cooperative gates), and `ScopeGuardrailTracker` (Mechanism 4A).
- **`TasRewindRing` & `TasCodec`**: maintains one shadow mirror of watched sim chunks + packed `.data/.bss` runs, incremental LZ4-style reverse-delta keyframes (`256..4096 MB` budget, default `2048 MB`; `15..600 F` interval, default `120 F`), and 5 full LZ4-compressed savestate slots (`S1..S5`).
- **2-Phase Transactional Restore (`ExecuteRestoreCommon` at Hook #27 `sMhMain::move`)**:
  - **Phase A (Read-Only Pre-Flight — zero irreversible mutation on abort)**:
    1. `ScopedRewindThreadGates` (250ms timeout across UI, loader, and Wwise gates).
    2. `WaitRenderDestroyThreadIdleSEH` + `DrainDx11GpuSEH`.
    3. `ScopedBootRestoreBarrier` (250ms allocator drain).
    4. Boot overflow verification (`quarantineOverflow` / `chunkTableOverflow`).
    5. 100% VirtualAddress pre-flight validation of target chunks, `.data/.bss` runs, `arenaHeaders`, and live render overlay targets.
  - **Phase B (Atomic Commit)**:
    1. Wwise `T1 \ T0` unregister & `AK::RenderAudio` drain.
    2. `RollbackToEpoch(keyframeFrame)` inside `ScopedBootRestoreBarrier`.
    3. Snapshot post-rollback live render/resource spans and live OS `CRITICAL_SECTION`s.
    4. Poll dirty pages + LZ4/Mirror writeback to live simulation RAM + `.data/.bss` runs.
    5. Re-stamp simulation allocator headers (`0x658`-byte `ArenaHeader`s), restore live render spans & `CRITICAL_SECTION`s, rebirth `PrimitiveGpu` emitters in-place (`RebirthPrimitiveGpuEmittersInPlace`), re-arm GUI dynamic vertex dirty flags & Font/SDF auto-reset events, and trigger TAA/PostScene temporal history resets (`ArmGpuTemporalHistoryResetsSEH`).
    6. Post-restore Wwise resync (`T0 \ T1` re-register).
    7. Restore MIRA `StateBlob` v2, `rng_thk`/`rng_crit` `RuntimeBlob`s, and `TasEngine` playback/input/RNG state (`RestoreRewindPlaybackState`).
    8. Optional Mechanism 4B Dangling-Pointer Scanner (`rewind_diag_scan`) and scoped VEH crash logger (`tas\logs\rewind_failure_*.log`).
- **Scope Guardrails & DX12 Fallback**: Loading screens, cutscenes, quest/area changes, or `uPlayer*` reallocations auto-clear the ring & slots (`kGuardrailAutoClearMask`); hunter carts (`HP <= 0`) pause new capture while preserving existing keyframes & `S1..S5`. Under DX12 (`isD3D12 == 1`), quarantine stays disarmed with zero overhead and all rewind/Smart Jump requests transparently fall back to `RerunTo`.

---

## 3. Frame-0 State Reset Checklist

Executed symmetrically inside `ExecuteFrame0SyncBarrier` -> `FlushCmdCtrlAndCameraSEH` on **RECORD, PLAY (`1x`/Turbo), VERIFY, and RESTART/PAUSE Frame 0** under isolated SEH blocks:

1. **Synchronous Native Loading Fence**: Reads `sMhGUI (+0x268>4, +0x278) -> slot 4 -> +0x1D04` synchronously on the simulation thread (`== 0` idle; `== 3` fade-out for `f0_anchor = "ctrl"`).
2. **RNG & Companion Services**: `TAKEOVER` + `ResetEpoch()` + `thk reset` + `crit reset`.
3. **Clock & Threading**: Aligned `mWallFrame` / `mWallMs`, pre-synced `targetFps`, `mThreadNum = 1`.
4. **Input & Shortcut Page**: Zero residual buffered pad/cmd/mouse deltas, `prev=cur`, restore initial `activeDevice` & `shortcutPage`, stamp effective opening CG skip policy (`auto_skip_cg` / `cg_skip_delay_ticks`).
5. **Camera Subsystems**: Zero pad coasting velocities (`+0xA78..+0xAA4`), reset wall-raycast `float[200]` rings & `cAverageBuffer` (preserving vtables `+0x2DC0/+0x2DE8`), reset auto-framing spring (`+0x16E8..+0x1740`, preserving vtable `+0x16E0`), refill 50-frame `dt` ring with `1.0f / targetFps`, reset shoulder-lead IIR (`+0xF74/+0xF90/+0xF94`), reset lerp anchors & proximity offsets (`cam+0x440..+0x7C0`, `hmCtrl+0x2630..+0x2650`, preserving easing vtables/fn ptrs).
6. **Skeleton IIR & Persistent Blend-Walk Reset**: Resets `cpLookAt`, `cpPlLookAtController`, `cpUpperBodyAdjust`, and `cpPendulum` IIR histories plus persistent weapon blend-walk states across QuickRestarts.
7. **Animation Inactive/OverFrame Slots (`cpAnimationLayer`)**: Triple-vft-verified reset of player inactive/overFrame animation slots plus non-destructive Frame-0 `uEnemy` cleanup (`ResetActiveEnemiesF0StateSEH`: inactive `motId == -1` animation slots, lazy-collision inactive nodes, and dead/duplicate active entries only, preserving active motion slots and timers).
8. **Two-Hop Homogeneous Hub Warmup (`HubWarmupContext` / `hub_warmup_quickreset`)**: For Hub-origin `Play` / `RerunTo` (with `.fp.bin`), Hub-origin `Verify10`, and loadout-change `ResetToHub -> HubApplyLoadout`, chains a one-time Hub warm-up entry into an immediate homogeneous in-quest `QuickReset` (`setId = -1`) for 0-ULP parity and to eliminate Cold-Hub vs QuickReset 3-ULP ClutchAxis bone drift.
9. **Player Emote ID & Lazy Collision Nodes**: Clears `uPlayer+0x13CC0 = -1` and flags inactive weapon `cNode`s (`mDestroyReq +0xB0 = 1`) for clean Frame-0 compaction without leaking `mSweptState == 2` across QuickRestarts.
10. **Experimental Embedded Scratch State (not part of simulation capture)**: Before quest departure / early pre-HUD, optional Base64+CRC32 `[equip]` / `[items]` / `[item_hide]` / `[food]` / `[options]` sections may be applied temporarily in memory via scratch slots and masked determinism-critical options; all changes are restored on quest exit/stop and never mutate permanent saves. Cross-save replay still requires matching **Camera Distance**, **Dash Controls**, **Auto-Sheathe**, **Directional Control Type**, **R1/R2 Swap**, camera style/tracking, etc., even though `[options]` attempts temporary masked synchronization.

---

## 4. Verification Coverage & Diagnostic Workflow

- **Offline Verification Suite (`run_tests.bat` & `boot/verify_boot_prologues.py`)**:
  - **`boot/verify_boot_prologues.py`**: verifies all **82/82 boot hook prologues** against `text_1523.bin`, 16-byte CAS safety, zero collision with all **31 `rng_tas.dll` hooks**, `KERNEL32.dll`-only imports, and `MhwTasBoot_GetApi` export.
  - **`test_tas_offline.exe` (`70/70` suites pass)**: covers byte-exact prologue checks against `text_1523.bin` for all 31 TAS hooks + Patch P1 + engine helper prologues, atomic CAS detour install/quiescence, 3-layer E9 chaining, `.mtas`/`.fp.bin` round-trips (including `auto_skip_cg`, `cg_skip_delay_ticks`, and embedded Base64+CRC32 equip/items/food/options), BetterINQ loadout & `PatchSessionConfig`, atomic tape rename, Seqlock SHM & Named Pipe IPC, Render-Skip DX11/DX12 neutralization, Scope-MT SEH unwind & tripwires, Wwise Queue1 backpressure, player & `uEnemy` F0 animation slot reset, 1x Scoped-MT `auto` overload detector & session lifecycle, Path P1 Rewind codec/ring/diag/IPC/hooks (Test 65), `mhw-overlay` 6-sub-view UI integration & command dispatch + `TakeOver`/`Alt+F6` auto-close (Test 66), manual/delayed/unskipped CG skip & early pre-F0 `targetFps_` lock (Test 67), Profile A `mhw.tas.capture` API/Dekker stress (Test 68), 2-hop `HubWarmupContext` + F0 `uEnemy` inactive-slot cleanup + signed-ULP hex diagnostics & Playing sub-mm ULP tolerance (Test 69), and embedded Base64 equip/items round-trip plus scratch/options masks (Test 70).
- **In-Game Diagnostic Workflow**:
  1. Run `$rng tas status`: confirm `Hooks=0x7FFFFFFF`, `H0=OK` or `H0=CHAINED` with incrementing `ticks`, `thr=1`, `RNG=TAKEOVER`, `Rewind=READY` (under DX11), and `BetterINQ` ready.
  2. Run `$rng tas verify 2 <tape> --ff --frames <N>` (or `--ff-all`).
  3. Inspect `nativePC\plugins\mhw_rng\tas\verify10_report.txt` (`trials_passed` & `ref_fp_status`) and `desync_last.txt` (`diag[F-1]` / `diag[F]` `*`-prefixed sub-ULP deltas and `gameplay_diff`); if a DX11 rewind ever logs an error, inspect `nativePC\plugins\mhw_rng\tas\logs\rewind_failure_*.log`.
