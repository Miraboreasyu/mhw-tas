# MHW:I 15.23 Determinism Notes (`rng_tas.dll`)

Technical architecture, Frame-0 state-reset checklist, and troubleshooting reference for deterministic TAS recording, playback, fast-forward (`Turbo Tier-1`), and unattended verification on **Monster Hunter: World — Iceborne** (Steam 15.23, Build `15539686`, `ImageBase = 0x140000000`).

---

## 1. Determinism Architecture

### 1.1 8 Quiescence-Safe Atomic Detours (+ 1 MIRA RNG Pre-Hook)

All 8 `.text` hooks are 16-byte aligned, verified byte-for-byte against the unpacked 15.23 `.text` segment, have zero RIP-relative bytes in the patched prologue, and share a single 64 KB `MEM_RESERVE` arena (`±0x7FFF0000` common intersection) carved into isolated 4 KB W^X (`PAGE_READWRITE` -> `PAGE_EXECUTE_READ`) relay pages. One additional MIRA v3.5 pre-hook is registered at `RVA 0x012DF4E9` (`MtRandom::nrand()` return site inside `cpObjCollision::consumeContacts`).

| # | RVA | Function | Patch | Verified x64 ABI | Role |
| :-: | :--- | :--- | :-: | :--- | :--- |
| 0 | `+0x225F9F0` | `sMain::updateTiming` | 5B | `void(sMain*)` | Fixed 60 Hz step, scoped Turbo `+0x5C/+0x60`, monotonic phase-aligned virtual clock, single-thread lock, Pause/Step/Slow-Mo, Frame-0 Sync Barrier, `verify` & `autoverify` FSM |
| 1 | `+0x221BF40` | `sUnit::sortMoveLine` | 6B | `void(MoveLine*, MtArray<JobItem>*, uint32_t*)` | Early-return while determinism is active to prevent QPC-based unit `qsort` reordering (relies on native lazy insertion-order rebuild when `*outJobCount == 0xFFFFFFFF`) |
| 2 | `+0x1B168C0` | `sMhPad::move` | 5B | `void(sMhPad*)` | Pre-orig rumble silencing/clock-clamp; post-orig `0xFFFFFFFF` overlay-lock clearing, `cPad[0/1/Merged]` + `mHoldSec[32]` capture/inject, pre-F0 isolation, opening-CG auto-skip |
| 3 | `+0x0485D90` | `sMhKeyboard::move` | 5B | `void(sMhKeyboard*)` | Pre-orig `+0x2C24 \|= 1` hardware suppression; post-orig full 102-action PL + 64-bit UI + `holdSec[102]` + `F1–F4`/`1–8` hotbar + `activeDevice` capture/inject |
| 4 | `+0x1230BB0` | `cPlayerCommandController::update` | 6B | `void(cPlayerCommandController*)` | Pre-orig mouse smooth/delta zeroing (`hmCtrl+0x3198..+0x31A4`) and exact 46-bit command mask + stick overwrite |
| 5 | `+0x1FA37E0` | `uMhCamera::move` | 5B | `void(uMhCamera*)` | Pre-orig live mouse/KB camera suppression (preserving `+0xA78/A7C/A90/A94` for shoulder-lead IIR parity), `+0x15E8=0`, and native force-sync (`+0xA08/+0xA0C/+0xA10=1`) |
| 6 | `+0x0489800` | `sMhMouse::move` | 8B | `void(sMhMouse*)` | Post-orig PL + UI button/wheel capture/inject, raw button zeroing (`+0x4C..+0x58`), 6-delta zeroing, `prev=cur` cursor equalization, `activeDevice` restore |
| 7 | `+0x12DEF10` | `cpObjCollision::consumeContacts` | 5B | `void(cpObjCollision*)` | Zero-write RAII combat-context scope (`ScopedConsumeContext`) paired with MIRA pre-hook `0x012DF4E9` to isolate ambient prop tie-breaks into `'AMB0'` while leaving combat record order and `condId=0` untouched |

**Hot-reload & coexistence guarantees:**
- **Zero hook pollution**: No DirectX/`Present`, `WndProc`, `WH_KEYBOARD`, `MtRandom`, `cUnit::genericMove`, `HitDispatch`, or `GuardDispatch` hooks. Coexists untouched alongside `mhw_hfi.dll` (visualization-only mode), `mhw_rng.dll`, `BetterINQ.dll` (`Whitelist=tas.*.dll`), and `cpuopt.dll`.
- **Chaining & safe unload**: Chains cleanly over existing `E9` / `FF 25` detours (preserving bytes `[5..7]` verbatim). On 3-layer unload where an upper hook sits above `rng_tas`, the 8B-aligned relay pointer is atomically redirected to the original trampoline *before* the in-flight drain loop; if drain times out, the module is pinned (`GET_MODULE_HANDLE_EX_FLAG_PIN`) so `FreeLibrary` never unmaps live stack frames.
- **Hook #0 liveness watchdog**: Detects MinHook non-CAS TOCTOU overwrites on `sMain::updateTiming` (e.g., `cpuopt.dll` startup race) from the MIRA main-thread tick callback and automatically re-chains over the live `E9` within `<= 30` ticks (`<= 5` ticks when CLI commands are queued).

### 1.2 Clock, Threading, Input, RNG & Quest Timer Guarantees

- **True Single-Thread Execution**: Locks **both** `sMain+0xCC` (`mThreadNum`, the field actually checked by `sMain::executeJob` at `cmp [rbx+0xCC], 1`) and `sMain+0xD0` (`mRequestThreadNum`), strictly guarded on `sMain+0x90 != 0` (`mThreadsCreated`). This serializes both vanilla worker jobs and parallel contact dispatches routed through `sMain::executeJob`.
- **Fixed 60 Hz & Phase-Aligned Virtual Clock**:
  - Locks `mDeltaTime (+0x94) = 1.0f`, `mDeltaSec (+0xA0) = 1/60.0f`, `mGlobalSpeed (+0xA4) = 1.0f`, `mAvgFps (+0x64) = 60.0f`, `mInstFps (+0x68) = 60.0f`, `mDeltaAccum (+0xA8) = 0.0f`.
  - Advances virtual `mWallFrame (+0x50)` and `mWallMs/+0x40` strictly monotonically upward from aligned bases:
    - `kWallFramePhaseAlign = 420,000` (divisible by `2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 15, 16, 20, 25, 30, 60, 100, 120, 600, 1000` — aligns `uMhCamera % 3`, `cPlayerTarget & 1`, and `% 100` consumers).
    - `kWallMsPhaseAlign = 60,000`.
  - **Scoped Turbo Tier-1** applies `sMain+0x60 = 0`, `sMain+0x5C = 1e6f` (never `0.0f`) strictly around `orig(sMain::updateTiming)` and immediately restores `sMain+0x5C = 60.0f`, `sMain+0x60 = 1` post-orig (`EnforceFixed60HzAndVirtualClockSEH`) so downstream systems (`sWwiseDriver` / physics / collision) see identical `sMhMain` state in `1x`, `RECORD`, and `TURBO` (while `sMhRender+0x1F51C = 0` keeps VSync off strictly after Frame-0 latches).
- **Gamepad Rumble Silencing**: Virtual-clock pauses (`mDeltaMs == 0`) or clock snapbacks (`mDeltaMs < 0`) cause `sPad::moveVib` to freeze or ramp up motors. `rng_tas` writes the native `mStopVibReq` flags (`sMhPad+0x1CA/+0x4A2/+0x77A/+0xA52 = 1`) and clears `mPrevWallMs (+0xB98 = 0)` pre-orig during playback/verify/pause/turbo/slow-mo (and clamps backward `mPrevWallMs` during 1x recording).
- **Full Multi-Device Input & UI Parity**:
  - Captures/injects Gamepad (`cPad[0/1/Merged]`), full 102-action KBM PL + 64-bit UI + `holdSec[102]`, `cmdCtrl`, `uMhCamera`, and `sMhMouse` PL/UI buttons & wheel.
  - Equalizes `sMhMouse` cursor `prev = cur` (`+0x1E0 = +0x160`, `+0x1D8 = +0x0E8`) and synchronizes `sMhGUI+0x15D74/+0x15D78` (`0=Gamepad, 1=Mouse, 2=Keyboard`) so OS cursor drift never flips the Radial Menu to Mouse Middle Click mode.
  - Snapshots and restores the shared shortcut page (`[activeSave+0xF4938]` normal / `[sUserData+0x17CA8]` Arena), which is shared by both KBM `F1–F4` and the Gamepad Radial Menu.
  - Strips `0xFFFFFFFF` unfocused/overlay lockout masks (`sMhPad+0xE58/+0xE68`) immediately post-orig (before idle-tick returns) during replay/verify/pause/restarts, allowing MIRA's `~` console, Steam Overlay, or Alt-Tab to stay open without stalling Frame-0 or dropping KBM hotbar inputs, while preserving legitimate single-bit cutscene/loading locks.
- **RNG, Interop Services (`mhw.thk` / `mhw.crit`), Generic Sweetspot Control & Quest Timer**:
  - Automatically switches MIRA (`mhw_rng.dll`) to `TAKEOVER` mode and executes `ResetEpoch()` + `thk reset` + `crit reset` at restart and Frame-0, restoring the user's prior mode on stop/shutdown.
  - **MIRA v3.5 Companion Services & Self-Contained `.mtas` Reproducibility**:
    - Integrates with `"mhw.thk"` v1 (`mhw_thk_api.h`, `rng_thk.dll` v1.5.0: pure-C++ FIPS 180-4 SHA-256, `GetTotalDecisions()`, `GetConfigSnapshot()`, atomic in-memory `ApplyConfig()` that never overwrites disk `thk_presets/*.txt`) and `"mhw.crit"` v1 (`mhw_crit_api.h`, `rng_crit.dll` v1.1.0: `GetTotalHits()`, `GetConfigSnapshot()` across all 8 modes + `rate`, atomic `ApplyConfig()`).
    - `[rng]` stores `thk_preset`, `thk_preset_sha256`, `thk_disabled_tags`, repeated `thk_custom_cmd`, `crit_mode`, `crit_rate`, and `sweetspot_mode`. An embedded `[thk_preset_body]` section prefixes every line with `| ` (or `|` for blank lines) so nested `[meta]`/`[rules]` headers and `#` comments inside THK presets round-trip bit-exact without colliding with `.mtas` sections.
    - Lifecycle: captures live `thk`/`crit`/`sweetspot` settings on RECORD -> saves the user's live profile on PLAY/VERIFY -> applies the tape's profile cleanly pre-F0 (with disk SHA-256 mismatch warning and vanilla isolation for legacy tapes) -> restores the user's original profile on stop/finish/shutdown. Live `thkSeq`/`critSeq` counters flow into `.fp.bin` (`0` in vanilla so legacy hashes stay intact).
  - With MIRA Option B (`peer_beacon` gated on remote player presence and `rng_crit` `kVanilla`/`kObserve` passthrough under `TAKEOVER`), solo runs use 100% vanilla `rotr32` crit rolls with locked seeds while preserving multiplayer peer beacons and `verify_clip` audio/video watermarks.
  - **Collision Tie-Break Isolation & Generic Weapon Sweetspot (`$rng tas sweetspot`)**:
    - Simultaneous multi-capsule combat hits (e.g., Greatsword/Longsword non-sweetspot `att[0]` + center-blade `1.03x` sweetspot `att[1]` at equal priority) are resolved uniformly via `MtRandom::nrand() % count` at `RVA 0x012DF4E9` inside `cpObjCollision::consumeContacts` (`+0x12DEF10`). Hook #7 + MIRA pre-hook `0x012DF4E9` route non-combat ambient prop tie-breaks into isolated `'AMB0'` (`0x414D4230`) while leaving combat contact order untouched (never `memcpy` `0x70`-byte contact records directly, as `rec+0x28..0x3F` holds an intrusive slot-addressed `cUnitWeakRef`).
    - The generic sweetspot controller (`vanilla|always|never|seq <pat> [loop|hold|vanilla]|rate <0..100>|reset`) runs zero-write inside the same `RVA 0x012DF4E9` pre-hook (`rbx=cpObjCol`, `esi=tieCount`, `validRecs[128]` @ `[rbp-0x40]`, `tieIndices[128]` @ `[rbp+0x3C0]`). Because `cpObjCol` is the *defender's* collision component, attacker ownership is checked per candidate via `*(attNode+0x78) -> attObjCol+0x1A8`, confirming `*(attNode+0xA8) != 0` and weapon sweetspot multiplier `*(pl+0x7810)+0x35C > 1.0001f` (automatically supporting GS & LS `1.03x`) and resolving `cCollNodePl+0x20/+0x22` (`int16_t mSweetspotGeomIdx[2]`) via an inline read-only mirror of `FUN_140462700`.
    - Strict fairness invariant: steers via `kMhwRngActionReturnValue` (dedicated CondID `'SWSP'`) **only** when `sweetCount > 0 && normalCount > 0`; works both in Idle practice (`SELECTIVE`) and TAS playback/verify (`TAKEOVER`).
  - Quest elapsed time (`sQuest` `+0x13180/+0x13184/+0x13188/+0x13190/+0x131B0`) is proven to accumulate strictly from `sMain+0x94` (`mDeltaTime`, zero QPC/wall-clock reads), pauses cleanly with `tas pause`, advances identically at `1x` and `Turbo Tier-1`, and is hashed into `stateHash32`.

---

## 2. Frame-0 State Reset Checklist

Executed symmetrically inside `ExecuteFrame0SyncBarrier` -> `FlushCmdCtrlAndCameraSEH` on **RECORD, PLAY (`1x`/Turbo), VERIFY, and RESTART/PAUSE Frame 0** (all guarded by isolated SEH blocks):

| Subsystem | Target Pointer & Offsets | Reset Values (Exact Constructor Defaults) | Preserved Pointers / Vtables (DO NOT WRITE) | Root Cause Eliminated |
| :--- | :--- | :--- | :--- | :--- |
| **Loading Fence** | `sMhGUI (+0x268>4, +0x278) -> slot 4 (+0x20) -> +0x1D04` | Read synchronously (`== 0` Idle) on main sim thread | Read-only | Eliminates ±1F jitter from Better-IN-Q's async `Sleep(16)` `loading` poll |
| **RNG & Sequences** | MIRA host API + `rng_thk` + `rng_crit` | `TAKEOVER` + `ResetEpoch()` + `thk reset` + `crit reset` | — | Locks kernel PRNG, AI attack sequence, and crit streams |
| **Clock & Threading** | `sMhMain` `+0x38/+0x40/+0x50/+0x64/+0x68/+0x94/+0xA0/+0xA4/+0xA8/+0xCC/+0xD0` | Phase-aligned `420000`/`60000`, `60Hz`, `1.0f`, `1/60`, `mThreadNum=1` (if `+0x90 != 0`) | Never touch `+0xD4` | Eliminates `wf % 2/% 3/% 100`, live FPS reads, and parallel contact races |
| **Input & Shortcut Page** | `cmdCtrl+0x18..+0x2C`, `+0x9E8`; `hmCtrl+0x3198..+0x31A4`; `sMhMouse`; `sMhGUI+0x15D74/+0x15D78`; `[activeSave+0xF4938]` / `[sUserData+0x17CA8]` | Zero buffered buttons/sticks/mouse deltas, `resetRel=1`, equalize `prev=cur`, restore initial `activeDevice` & `shortcutPage` | — | Eliminates residual pre-F0 input, Radial mode flip, and page carry-over |
| **Camera Pad Velocity** | `uMhCamera` `+0xA78/+0xA7C/+0xA80/+0xA81/+0xA90/+0xA94/+0xA98/+0xA9C/+0xAA0/+0xAA4` | All `0` / `0.0f` (do **not** zero `+0xA78/A7C/A90/A94` per-frame after F0!) | — | Prevents pre-restart R-stick coasting velocity leak while preserving per-frame shoulder-lead IIR parity |
| **Wall-Raycast Probe** | `hmCtrl = *(uPlayer+0x12608)+0x1410`: `+0x2764..+0x2DA8`, `+0x2DB8..+0x2DF8`, `+0x2E00`, `+0x2E04` | Fill both `float[200]` rings with `1.0f`, `idx=0`, `cAverageBuffer` ctor defaults (`1, 6.0f, 1.0f, 1.0f, 2.0f`), `counter=0`, `toggle=0` | Self-ptr guard `+0x2DB0`, `+0x2DD8`; vtables **`+0x2DC0`**, **`+0x2DE8`** | Eliminates camera-local-X wall-avoidance timing drift |
| **Auto-Framing Spring** | `uMhCamera` `+0x16E8..+0x1740` | `snap=1`, `stiffness=5.0f`, `damping=3.0f`, `cur/tgt/prev/accum=0.0f`, `skip=0` | Vtable **`+0x16E0`** | Eliminates `0.9167x/F` decaying horizontal `eye`/`look` offset |
| **50-Frame `dt` Ring** | `uMhCamera` `+0x12A8..+0x136F`, `+0x1370`, `+0x1376` | Fill `float[50]` with `1.0f/60.0f`, `idx=0`, `spikeFlag=0` | — | Eliminates real-QPC loading-screen `dt` samples leaking into camera IIR |
| **Shoulder-Lead IIR** | `uMhCamera` `+0xF74`, `+0xF90`, `+0xF94` | `offset=0.0f`, `timer=0.0f`, `weight=0.5f` (`0x3F000000`) | — | Eliminates unreset exponential IIR tail across QuickRestarts |
| **Lerp Anchors & World/Proximity Offsets** | `uMhCamera` `+0x440..+0x44C`, `+0x460..+0x474`, `+0x480..+0x48C`, `+0x4A0..+0x4B4`, `+0x17B0`, `+0x540..+0x54C`, `+0x560..+0x56C`, `+0x7B0..+0x7C0`; `hmCtrl+0x2630..+0x2650` | `startSmooth=0`, `startEye=0`, finished `cEaseValue` (`cur=1, start=0, tgt=1, elap=0, dur=0, edge=0`), `countdown=0`, world/proximity offsets `=0` | Vtables **`cam+0x450`**, **`+0x490`**, **`+0x7A0`**, **`hmCtrl+0x2620`**; easing fn ptrs **`cam+0x458`**, **`+0x498`** | Eliminates unconditional IEEE-754 lerp rounding `fl(fl(ray - A) * 1.0f + A)` `±1 ULP` sign-flip across restarts |
| **Player Emote ID** | `uPlayer+0x13CC0` | `0xFFFFFFFFU` (`-1`) | — | Eliminates stale gesture ID persisting across QuickRestarts |
| **Lazy Attack Collision Nodes** | `{uPlayer, wpMain=*(+0x76B0), wpSub=*(wpMain+0x1BA0), wpAux=*(+0x76C8)}` -> `cpObjCol=*(+0x6A8)` -> inactive `cNode` (`*(collIdx+0x20) != -1 && isActive==0`): `+0x5400..+0x55E0` hit-history + `cNode+0xB0` | Clear matching hit-history slot(s) and set native GC flag **`mDestroyReq (+0xB0) = 1`** (safely freed & compacted by `cpObjCollision::updateNodes` on `F=0`) | Never destroy `mLinkId == -1` (init/ambient/hurtbox) or `isActive != 0` nodes; verify `cpObjCol+0x1A8 == unit` & `cNode+0x78 == cpObjCol` | Eliminates cached ghost attack `cNode`s keeping `mSweptState == 2` across QuickRestarts (prevents first-use `0.1u` stub vs full swept capsule sweetspot drift) |

> **Hub Warm-Up Parity**: In unattended `autoverify.ini` mode, launching from the Gathering Hub (`!inQuest`) automatically performs one warm-up quest entry (`AutoVerifyWarmup`) before running trials `1..N`, ensuring every measured trial uses the exact same in-quest QuickReset path.

---

## 3. Verified Phase 0 & Phase 1 Benchmarks

Validated with **`36/36` offline & IPC C++ test suites** (`0` `/W4` warnings; `rng_tas.dll`, `rng_thk.dll`, and `rng_crit.dll` all import `KERNEL32.dll` only), GUI DX11 smoke-test on `mhw_tas_studio.exe` (`p2_nova.mtas` 12,426F load + 5 rendered frames, exit `0`), and live Quest `66845` (Fatalis Greatsword, Camp -> Arena -> 1st Headbreak -> P1->P2 Nova -> P2 Combat, `12,426` frames / `207.1 s`):

- **5-Trial Turbo Soak (`ff=all`, `62,130` total frames)**: **`5 / 5 PASS` (0-diff across all `12,426` frames, `final F12425 EXACT`, exit code `0`)** — Trial 1 `212.2 fps` (`3.54x`, `purgedCollNodes=0`), Trials 2..5 `167.2–174.2 fps` (`2.79x–2.90x`, `purgedCollNodes=13`).
- **`1x` vs `TURBO` Parity (`ff=compare`, `24,852` total frames)**: **`2 / 2 PASS` (0-diff across all `12,426` frames, `final F12425 EXACT`, exit code `0`)** — Trial 1 `1x` `60.0 fps` (`207.11 s`, `purgedCollNodes=0`) vs Trial 2 `TURBO` `169.0 fps` (`2.82x`, `73.55 s`, `purgedCollNodes=13`).
- **Full `mhw.thk` v1 × `mhw.crit` v1 × Generic Sweetspot Live Integration (all `2 / 2 PASS`, `0-diff across 12,426F`, exit code `0`, 0 crashes)**:
  - **Legacy vanilla regression**: `2 / 2 PASS` (`221–223 fps`, `svc=1` user-profile save/apply/restore).
  - **Sweetspot `"always"` live steering**: `2 / 2 PASS` (`220–225 fps`), verified live `1.03x` upgrade at `F2904` (`446 -> 459`, exact `+13 = 1.03x`), identical `mixed=15 sweet=15 normal=0` across both trials.
  - **All-3 bundled `.mtas`** (embedded `167B` `[thk_preset_body]` + `thk_custom_cmd` + `crit_mode="seq 101"` + `sweetspot_mode="seq 10110 loop"`): `2 / 2 PASS` (`256–258 fps`, 0 warnings on `mhw.thk ApplyConfig`, live `thkSeq 0->2` at `F1622`, clean user-profile restore).
- **Phase 1 & Phase 2A Authoring Loop (`rng_tas.dll` IPC + `mhw_tas_studio.exe`)**:
  - **Dual-Channel IPC**: 64 KB read-only Seqlock SHM (`Local\MHW_TAS_SHM_<pid>`, aligned volatile load + acquire fence — never `LOCK CMPXCHG` on `PAGE_READONLY`) + Overlapped Named Pipe RPC (`\\.\pipe\mhw_tas_ctrl_<pid>`, 27 opcodes dispatched strictly on the game main thread, `< 1 ms` shutdown).
  - **11-Predicate Zero-Hook Condition-Gated Stepping** (`$rng tas stepuntil` & Studio buttons): `charge 1..3`, `overcharge <N>`, `cancel`, `plact [id]`, `idle`, `hitstop`, `hitstop_end`, `emact [id]`, `flinch`, `headbreak`, `phase`, evaluated at `FinalizePreviousActiveSimTick` for exact 0-overshoot auto-pause.
  - **In-Memory Hot-Edit + `RerunTo` (`$rng tas rerun`)**: Edits (`SetFramesRange` / `InsertFrames` / `DeleteFrames` / `TruncateFrames` + marker shifting) stay strictly in memory with full Studio Undo/Redo; `RerunTo(targetFrame, useTurbo, questId)` restarts from Frame 0 and auto-pauses at `targetFrame` without clobbering disk `.mtas`.
  - **Read+Write Splice (`$rng tas takeover` / Studio `Take Over` & `Splice [P]`)**: Truncates `[curFrame..end)` and markers `> curFrame`, preserves prefix fingerprints and RNG/UI profile, increments `rerecords`, enters live `Recording` (optional `1/N` Slow-Mo + auto-focus game window) or `PAUSED [REC]` (step/latch recording), and keeps `hasUnsavedRecording_ = false` so `Stop` never silently overwrites the source `.mtas` on disk.
  - **One-Click Auto-Aim Fatalis Head (`CAM(N-1)->Act(N)`) & Degree-Accurate Camera Ramps**: Uses the exact `uMhCamera` (`0x141FA37E0` / `0x1404DA5A0`) degree convention (`fwd = (cos(p)sin(y), -sin(p), cos(p)cos(y))`, hunter XZ origin for zero-parallax Greatsword alignment) with optional `Yaw Offset` / `Yaw Only`, shortest-arc yaw interpolation across `±180°`, and one-click write to `F(cur-1)` / Selection / Input Latch.
  - **Branches & Milestone Comparison (`Branches` tab)**: Fast header-only `.mtas` scanning (`LoadTapeMtasHeaderOnly`) + `.fp.bin` final/frame-N comparison showing frame deltas, rerecords, Fatalis HP/Head-Break/Phase deltas, RNG cursors, and one-click `Fork / Save`, `Load`, `Cmp`, and 2-click confirmed `Del`.
  - **Standalone External Studio (`studio\build_studio.bat` -> `build\mhw_tas_studio.exe`)**: Self-contained Dear ImGui `v1.91.9b-docking` + Win32/DX11 editor with virtualized 16-column Piano-Roll (`ImGuiListClipper`, incl. `L3`/`R3` + D-Pad/Start/Back indicators), live GS & Fatalis HUD, `CAM(N-1)->Act(N)` camera ramp & head-aim editor, Pause Input Latch panel, RNG/Sweetspot/Markers/Desync/Branches panels, and offline `.mtas` fallback.
- **Note on `.fp.bin` Reference Compatibility**: Tapes recorded *before* the Frame-0 `startEye` lerp anchor fix (`ResetCameraLerpAndOffsetsSEH`) may show a 1-ULP `F4709`-style camera hash difference against their legacy `.fp.bin` (`RefFp`); re-recording with the current build yields `RECORD == PLAY 1x == TURBO` 100% bit-exact.

---

## 4. Troubleshooting Guide

### Quick Diagnostic Workflow

1. Run `$rng tas status` and `$rng tas probe` in-game to verify:
   - `Hooks=0xFF` (all 8 hooks active) and `H0=OK` or `H0=CHAINED` with advancing `ticks`.
   - `thr=1` while recording/playing/verifying.
   - `RNG=TAKEOVER` during active TAS runs.
   - `BetterINQ` connected (`ready=1`).
2. Inspect `verify10_report.txt` and `desync_last.txt` under `nativePC\plugins\mhw_rng\tas\`:
   - Check **`[Step 1]` (`ref_fp_status`)** (`RECORD vs PLAY` against `.fp.bin`) separately from **`[Step 2]` (`trials_passed`)** (`1x vs TURBO` or multi-trial soak).
   - Inspect **`diag[F-1]` / `diag[F]`** — fields prefixed with `*` mark the earliest sub-ULP divergence (`eye`, `look`, `fwd`, `smooth`, `shld`, `dtIdx`, `stEye`, `eyeT`, `prox`, `spr`, `off560`, `turn`, `aimA`, `aimB`, `wf`, `wms`, `thr`).
   - Check **`gameplay_diff`** and **`final[F<last>]`** to distinguish a benign sub-ULP rounding shift from downstream gameplay divergence.

### Common Symptoms & Resolutions

| Symptom | Root Cause | Resolution |
| :--- | :--- | :--- |
| **`tas record -r` or `tas verify` appears unresponsive / `H0=ORPHANED`** | Startup MinHook TOCTOU overwrite on `sMain::updateTiming` before watchdog settled | Wait ~0.5 s for automatic watchdog re-chain (`rech>=1` in `tas status`); verify `H0` is `OK`/`CHAINED` and `ticks` is incrementing |
| **`BetterINQ` fails with `ERR_NOT_WHITELISTED` or `ERR_DISABLED`** | Missing `[Api]` config in `BetterINQ.ini` | Set `Enabled=1` and `Whitelist=tas.*.dll` under `[Api]` in `nativePC\plugins\BetterINQ\BetterINQ.ini` |
| **Crash inside `uGUIEquipMySet` on in-quest restart** | An outdated build omitted `BETTERINQ_RESTART_OVERRIDE_SET` (`setId=-1`) while a Better-IN-Q `ActiveSet` was configured | Ensure current `rng_tas.dll` is deployed (always sends `setId = -1` on TAS restarts so in-quest loadout application is skipped) |
| **Radial Menu shows Mouse Middle Click icon and ignores R-stick+R3** | OS cursor moved or `[sMhGUI+0x15D74]` remained non-zero (`Mouse`/`Keyboard`) | Fixed automatically by `prev=cur` cursor equalization and `sMhGUI+0x15D74/+0x15D78` sync; avoid typing in MHW native chat (`Insert`) during playback |
| **Warning: `MHW native chat is open (sMhGUI+0x146CA=1)`** | MHW's built-in chat box blocks CG auto-skip and masks pad/keyboard UI getters | Close MHW's native chat box; use MIRA's `~` console instead (safe to keep open during `play`/`verify`/`ff`/`step`) |
| **`HASH_ONLY_SUBTLE` at `1:639` (gesture/sheathe-cancel) or `1:678` aim-turn** | Sub-ULP `mEyePos` (`uMhCamera+0x150`) shift from an unreset camera state (check `diag[F-1]` for `*eye`, `*shld`, `*stEye`, `*spr`, `*prox`, `*dtIdx`) | Confirm `Frame-0 camera/wall-probe reset:` log line prints `wallProbe=1 camSpring=1 camDtRing=1 camShldr=1 emoteRst=1 camLerp=1 hmProx=1 purgedCollNodes=<N>`; if recording used pure mouse-camera deltas rather than gamepad R-stick, note `.mtas v1` records absolute `CAM(pitch,yaw)` rather than raw mouse `(dx,dy)` deltas |
| **Crit or `1.03x` sweetspot damage divergence on identical hit frame (`CRIT_OR_HITBOX`)** | `mhw_rng` not in `TAKEOVER`, missing Option B solo `peer_beacon`/`rng_crit` patch, `thr != 1`, missing Hook #7 / `'AMB0'` ambient isolation, or unpurged lazy weapon `cNode`s across QuickReset | Verify `Hooks=0xFF`, `RNG=TAKEOVER`, `thr=1`, Option B `mhw_rng.dll` + `rng_crit.dll`, and `purgedCollNodes>=1` on Trial 2+ in `mhw_rng.log` |
| **`run_verify.bat` / `run_full_verify.bat` reports `cannot find the batch label`** | `.bat` file was converted to LF-only line endings (`\n`) | Restore CRLF (`\r\n`, ASCII, no BOM) line endings; `.gitattributes` pins `*.bat` and `*.cmd` to `eol=crlf` |
| **Unattended `run_full_verify.bat` exits with code `2`** | Invalid argument/characters, missing `.mtas`/`.fp.bin`, or `MonsterHunterWorld.exe` is already running | Close any running game instance and verify both `<tape>.mtas` and `<tape>.fp.bin` exist in `nativePC\plugins\mhw_rng\tas\` |
