// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 23
// ============================================================================
#include "test_common.h"

bool Test44_PartA() {
    // --- Part A: Pure `RenderSkipController`, Parity Handoff & DX11/DX12 `cDraw` Neutralizer Unit Tests ---
    {
        EXPECT(tas::ClampFfPreviewMs(0U, 250U) == 250U, "Test 44(A0): ClampFfPreviewMs(0) must keep current");
        EXPECT(tas::ClampFfPreviewMs(1U) == tas::kTasFfPreviewMinMs, "Test 44(A0): ClampFfPreviewMs(1) -> 16");
        EXPECT(tas::ClampFfPreviewMs(9999U) == tas::kTasFfPreviewMaxMs, "Test 44(A0): ClampFfPreviewMs(9999) -> 1000");
        EXPECT(tas::ClampFfPreviewMs(200U) == 200U, "Test 44(A0): ClampFfPreviewMs(200) -> 200");
        EXPECT(std::strcmp(tas::FfModeName(tas::TasFfMode::Render), "render") == 0 &&
               std::strcmp(tas::FfModeName(tas::TasFfMode::RenderSkip), "skip") == 0,
               "Test 44(A0): FfModeName mismatch");

        // A1. Guard rejections
        tas::RenderSkipTickInput baseIn{};
        baseIn.ffMode            = tas::TasFfMode::RenderSkip;
        baseIn.turboActive       = true;
        baseIn.modeAllowsSkip    = true;
        baseIn.isActiveSimTick   = true;
        baseIn.isRestartOrLoad   = false;
        baseIn.isPaused          = false;
        baseIn.pendingAutoPause  = false;
        baseIn.approachingStop   = false;
        baseIn.previewIntervalMs = 100U;
        baseIn.nowMs             = 0ULL;
        baseIn.drawBufParity     = 0U;
        baseIn.renderingBusy     = false;

        EXPECT(tas::RenderSkipController::EvaluateWantRenderSkip(baseIn), "Test 44(A1): baseIn should want skip");
        { auto t = baseIn; t.ffMode = tas::TasFfMode::Render;   EXPECT(!tas::RenderSkipController::EvaluateWantRenderSkip(t), "Test 44(A1): Render mode rejected"); }
        { auto t = baseIn; t.turboActive = false;               EXPECT(!tas::RenderSkipController::EvaluateWantRenderSkip(t), "Test 44(A1): !turbo rejected"); }
        { auto t = baseIn; t.modeAllowsSkip = false;            EXPECT(!tas::RenderSkipController::EvaluateWantRenderSkip(t), "Test 44(A1): Idle/Rec/Restart rejected"); }
        { auto t = baseIn; t.isActiveSimTick = false;           EXPECT(!tas::RenderSkipController::EvaluateWantRenderSkip(t), "Test 44(A1): idle sim tick rejected"); }
        { auto t = baseIn; t.isRestartOrLoad = true;            EXPECT(!tas::RenderSkipController::EvaluateWantRenderSkip(t), "Test 44(A1): restart/load rejected"); }
        { auto t = baseIn; t.isPaused = true;                   EXPECT(!tas::RenderSkipController::EvaluateWantRenderSkip(t), "Test 44(A1): paused rejected"); }

        // A2. Preview cadence, nowMs == 0 edge case, clock wrap & exit boundaries (sync mParallelRendering=0)
        tas::RenderSkipController ctrl{};
        EXPECT(!ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick() && !ctrl.ConsumeDispatchSkip(0U, false),
               "Test 44(A2): Fresh controller must be inactive and pass through");

        // First active tick (even at nowMs == 0ULL!) MUST render a full 3D preview frame
        auto in = baseIn;
        in.nowMs         = 0ULL;
        in.drawBufParity = 0U; // beginFrame flips 0 -> 1
        ctrl.OnMainTick(in);
        EXPECT(ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick() &&
               !ctrl.ConsumeDispatchSkip(/*curParity=*/1U, /*parallel=*/false) &&
               ctrl.PreviewFrameCount() == 1ULL && ctrl.SkippedFrameCount() == 0ULL,
               "Test 44(A2): First tick (nowMs=0) must render preview (act=%d skip=%d prev=%llu)",
               ctrl.IsActive() ? 1 : 0, ctrl.ShouldSkipQueuedThisTick() ? 1 : 0,
               static_cast<unsigned long long>(ctrl.PreviewFrameCount()));

        // Next 5 ticks within 100ms window MUST skip; second ConsumeDispatchSkip in same parity returns false!
        std::uint32_t parity = 1U;
        for (std::uint64_t t = 15ULL; t <= 75ULL; t += 15ULL) {
            in.nowMs         = t;
            in.drawBufParity = parity;
            ctrl.OnMainTick(in);
            parity ^= 1U; // beginFrame flip
            EXPECT(ctrl.IsActive() && ctrl.ShouldSkipQueuedThisTick(),
                   "Test 44(A2 t=%llu): Expected skip queued inside preview interval", static_cast<unsigned long long>(t));
            EXPECT(ctrl.ConsumeDispatchSkip(parity, /*parallel=*/false) &&
                   !ctrl.ConsumeDispatchSkip(parity, /*parallel=*/false),
                   "Test 44(A2 t=%llu): ConsumeDispatchSkip must consume exactly once", static_cast<unsigned long long>(t));
        }
        EXPECT(ctrl.SkippedFrameCount() == 5ULL && ctrl.PreviewFrameCount() == 1ULL,
               "Test 44(A2): Expected 5 skipped frames and 1 preview, got %llu/%llu",
               static_cast<unsigned long long>(ctrl.SkippedFrameCount()),
               static_cast<unsigned long long>(ctrl.PreviewFrameCount()));

        // At t = 100ms: preview due -> full 3D preview frame
        in.nowMs         = 100ULL;
        in.drawBufParity = parity;
        ctrl.OnMainTick(in);
        parity ^= 1U;
        EXPECT(ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick() &&
               !ctrl.ConsumeDispatchSkip(parity, false) &&
               ctrl.PreviewFrameCount() == 2ULL && ctrl.LastPreviewMs() == 100ULL,
               "Test 44(A2): Preview interval boundary must render full 3D frame");

        // Clock rollback (nowMs < lastPreviewMs) safely forces preview
        in.nowMs         = 50ULL;
        in.drawBufParity = parity;
        ctrl.OnMainTick(in);
        parity ^= 1U;
        EXPECT(ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick() &&
               !ctrl.ConsumeDispatchSkip(parity, false) &&
               ctrl.PreviewFrameCount() == 3ULL && ctrl.LastPreviewMs() == 50ULL,
               "Test 44(A2): Clock rollback must safely force preview");

        // Exit boundaries: approachingStop, pendingAutoPause, !turboActive, isRestartOrLoad, isPaused
        // MUST clear active_/ShouldSkipQueuedThisTick() and ONLY the NEW write parity slot while
        // PRESERVING the previous tick's unconsumed skipForParity_[P] until ConsumeDispatchSkip drains it
        // (so RenderingThread neutralizes Frame T-1's CPU-stripped draw list instead of leaking it to GPU!).
        for (int kind = 0; kind < 5; ++kind) {
            const std::uint64_t tBase = 60ULL + static_cast<std::uint64_t>(kind) * 20ULL;
            in = baseIn;
            in.nowMs         = tBase; // within 100ms of previous preview -> arms slot 1
            in.drawBufParity = 0U;
            ctrl.OnMainTick(in);
            EXPECT(ctrl.PeekParitySlotForTest(1U) == 1U, "Test 44(A2 exit %d): Expected slot 1 armed", kind);
            if (kind == 0) in.approachingStop  = true;
            if (kind == 1) in.pendingAutoPause = true;
            if (kind == 2) in.turboActive      = false;
            if (kind == 3) in.isRestartOrLoad  = true;
            if (kind == 4) in.isPaused         = true;
            in.nowMs         = tBase + 5ULL;
            in.drawBufParity = 1U; // beginFrame will flip 1 -> 0; writeParity = 0, previous unconsumed = 1
            const bool exitedNow = ctrl.OnMainTick(in);
            const bool exitedAgain = ctrl.OnMainTick(in);
            EXPECT(exitedNow && !exitedAgain,
                   "Test 44(A2 exit %d): OnMainTick must return true strictly on the single active->inactive exit edge", kind);
            EXPECT(!ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick() &&
                   ctrl.PeekParitySlotForTest(0U) == 0U && ctrl.PeekParitySlotForTest(1U) == 1U,
                   "Test 44(A2 exit %d): Exit boundary must clear new write slot (0) while preserving unconsumed slot (1)", kind);
            // RenderingThread consumes previous parity slot (curParity=0 -> readParity=1) -> neutralizes Frame T-1!
            EXPECT(ctrl.ConsumeDispatchSkip(/*curParity=*/0U, /*parallel=*/true) &&
                   !ctrl.ConsumeDispatchSkip(/*curParity=*/1U, /*parallel=*/true) &&
                   ctrl.PeekParitySlotForTest(0U) == 0U && ctrl.PeekParitySlotForTest(1U) == 0U,
                   "Test 44(A2 exit %d): ConsumeDispatchSkip must neutralize preserved slot 1 and render slot 0", kind);
            // Re-entry after exit MUST start fresh with a preview frame (sets lastPreviewMs = tBase + 10)
            in = baseIn;
            in.nowMs         = tBase + 10ULL;
            in.drawBufParity = 0U;
            ctrl.OnMainTick(in);
            EXPECT(ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick(),
                   "Test 44(A2 re-entry %d): Re-entry after exit must force initial preview", kind);
        }

        ctrl.ResetCounters();
        EXPECT(ctrl.SkippedFrameCount() == 0ULL && ctrl.PreviewFrameCount() == 0ULL && ctrl.IsActive(),
               "Test 44(A2): ResetCounters must zero counters without clearing active state");
        ctrl.Reset();
        EXPECT(!ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick(),
               "Test 44(A2): Reset must deactivate cleanly");

        // A3. Exact Parallel (`mParallelRendering=1`) vs Sync (`mParallelRendering=0`) & `renderingBusy=1` Parity Handoff
        {
            EXPECT(tas::RenderSkipController::ComputeTargetWriteParity(0U, false) == 1U &&
                   tas::RenderSkipController::ComputeTargetWriteParity(1U, false) == 0U &&
                   tas::RenderSkipController::ComputeTargetWriteParity(0U, true)  == 0U &&
                   tas::RenderSkipController::ComputeTargetWriteParity(1U, true)  == 1U,
                   "Test 44(A3): ComputeTargetWriteParity mismatch");
            EXPECT(tas::RenderSkipController::ComputeReadParity(0U, true)  == 1U &&
                   tas::RenderSkipController::ComputeReadParity(1U, true)  == 0U &&
                   tas::RenderSkipController::ComputeReadParity(0U, false) == 0U &&
                   tas::RenderSkipController::ComputeReadParity(1U, false) == 1U,
                   "Test 44(A3): ComputeReadParity mismatch");

            // Simulate 10 real parallel frames (N=0..9):
            //   Frame 0 (t=0):   preview -> skip[0]=false
            //   Frame 1..4 (t=10..40): skip -> skip[1..4]=true
            //   Frame 5 (t=100): preview -> skip[5]=false
            //   Frame 6..9 (t=110..140): skip -> skip[6..9]=true
            // In parallel mode, beginFrame on Tick N flips parity and wakes RenderingThread for Frame N-1!
            tas::RenderSkipController pCtrl{};
            std::uint32_t hwParity = 0U;
            const std::uint64_t times[10]    = { 0, 10, 20, 30, 40, 100, 110, 120, 130, 140 };
            const bool          expSkip[10]  = { false, true, true, true, true, false, true, true, true, true };
            for (int n = 0; n < 10; ++n) {
                tas::RenderSkipTickInput tin = baseIn;
                tin.nowMs         = times[n];
                tin.drawBufParity = hwParity;
                tin.renderingBusy = false;
                pCtrl.OnMainTick(tin);

                // beginFrame flips hwParity and wakes RenderingThread to consume Frame N-1
                hwParity ^= 1U;
                const bool dispatchedSkip = pCtrl.ConsumeDispatchSkip(hwParity, /*parallel=*/true);
                const bool wantDispatched = (n == 0) ? false : expSkip[n - 1];
                EXPECT(dispatchedSkip == wantDispatched,
                       "Test 44(A3 parallel N=%d): RenderingThread saw skip=%d expected %d (off-by-1 parity bug!)",
                       n, dispatchedSkip ? 1 : 0, wantDispatched ? 1 : 0);
            }
            // Final frame (N=9) executes on next tick's beginFrame
            hwParity ^= 1U;
            EXPECT(pCtrl.ConsumeDispatchSkip(hwParity, /*parallel=*/true) == expSkip[9],
                   "Test 44(A3 parallel flush): Final frame N=9 skip mismatch");

            // Verify renderingBusy=1 does NOT clobber RenderingThread's active readParity slot (curParity ^ 1)!
            pCtrl.Reset();
            tas::RenderSkipTickInput bin = baseIn;
            bin.nowMs = 0ULL; bin.drawBufParity = 0U; bin.renderingBusy = false;
            pCtrl.OnMainTick(bin); // Preview (writes slot 1 = 0)
            bin.nowMs = 10ULL; bin.drawBufParity = 1U; bin.renderingBusy = false;
            pCtrl.OnMainTick(bin); // Skip (writes slot 0 = 1)
            // Now hwParity = 0 (RenderingThread busy reading slot 1; busy == true, so write targets slot 0)
            bin.nowMs = 200ULL; bin.drawBufParity = 0U; bin.renderingBusy = true;
            pCtrl.OnMainTick(bin); // Preview writes slot 0 = 0; slot 1 untouched!
            EXPECT(pCtrl.PeekParitySlotForTest(0U) == 0U && pCtrl.PeekParitySlotForTest(1U) == 0U,
                   "Test 44(A3 busy): Unexpected slot state when renderingBusy=1");
            // Arm slot 1 while busy on hwParity=0 -> write goes to slot 0, leaving slot 1 intact!
            bin.nowMs = 210ULL; bin.drawBufParity = 0U; bin.renderingBusy = true;
            pCtrl.OnMainTick(bin); // Skip writes slot 0 = 1, slot 1 stays 0
            EXPECT(pCtrl.PeekParitySlotForTest(0U) == 1U && pCtrl.PeekParitySlotForTest(1U) == 0U,
                   "Test 44(A3 busy): busy=1 must write curParity (0) without clobbering curParity^1 (1)");

            // A3b. Regression: DX11 parallel `skip(T-1) -> approachingStop(T) -> Dispatch(P)` with deferParityCommit=true
            //      (Rewind catch-up / Turbo exit glare root-cause regression)
            {
                tas::RenderSkipController dCtrl{};
                std::uint32_t hwP = 0U;
                auto tickIn = baseIn;
                tickIn.deferParityCommit = true;
                tickIn.previewIntervalMs = 500U;

                // T-2: initial preview into parity 1
                tickIn.nowMs = 1000ULL;
                tickIn.drawBufParity = hwP;
                dCtrl.OnMainTick(tickIn);
                EXPECT(dCtrl.IsActive() && !dCtrl.ShouldSkipQueuedThisTick(), "Test 44(A3b T-2): preview expected");
                hwP ^= 1U; // beginFrame 0 -> 1
                dCtrl.CommitWriteParity(hwP); // slot[1] = 0
                EXPECT(!dCtrl.ConsumeDispatchSkip(hwP, true), "Test 44(A3b T-2): pre-skip slot 0 must pass");

                // T-1: skip into parity 0 (CPU frontend hooks strip parity 0!)
                tickIn.nowMs = 1016ULL;
                tickIn.drawBufParity = hwP;
                dCtrl.OnMainTick(tickIn);
                EXPECT(dCtrl.IsActive() && dCtrl.ShouldSkipQueuedThisTick(), "Test 44(A3b T-1): skip expected");
                hwP ^= 1U; // beginFrame 1 -> 0
                dCtrl.CommitWriteParity(hwP); // slot[0] = 1
                EXPECT(!dCtrl.ConsumeDispatchSkip(hwP, true), "Test 44(A3b T-1): T-2 preview in slot 1 must render");
                EXPECT(dCtrl.PeekParitySlotForTest(0U) == 1U, "Test 44(A3b T-1): slot 0 must remain armed");

                // T: approachingStop = true -> must NOT wipe slot[0]!
                tickIn.nowMs = 1032ULL;
                tickIn.drawBufParity = hwP;
                tickIn.approachingStop = true;
                dCtrl.OnMainTick(tickIn);
                EXPECT(!dCtrl.IsActive() && !dCtrl.ShouldSkipQueuedThisTick() &&
                       dCtrl.PeekParitySlotForTest(0U) == 1U,
                       "Test 44(A3b T): approachingStop must preserve unconsumed slot 0");
                hwP ^= 1U; // beginFrame 0 -> 1
                dCtrl.CommitWriteParity(hwP); // slot[1] = 0 (full 3D frame T)
                // RenderingThread consumes readParity = 0 (Frame T-1) -> MUST neutralize!
                EXPECT(dCtrl.ConsumeDispatchSkip(hwP, true),
                       "Test 44(A3b T): RenderingThread MUST neutralize T-1's stripped slot 0");

                // T+1: paused -> RenderingThread renders full 3D Frame T in slot 1!
                tickIn.nowMs = 1048ULL;
                tickIn.drawBufParity = hwP;
                tickIn.isPaused = true;
                dCtrl.OnMainTick(tickIn);
                hwP ^= 1U; // beginFrame 1 -> 0
                dCtrl.CommitWriteParity(hwP); // slot[0] = 0
                EXPECT(!dCtrl.ConsumeDispatchSkip(hwP, true),
                       "Test 44(A3b T+1): RenderingThread must render full 3D Frame T in slot 1");
            }

            // A3c. Regression: Post-restore `RequestPostRestoreRenderFrame()` guarantees Frame KF
            //      renders unskipped on GPU even when RewindTo immediately enters Turbo catch-up (`ff_mode=skip`)!
            {
                tas::RenderSkipController rCtrl{};
                std::uint32_t hwP = 0U;
                auto tickIn = baseIn;
                tickIn.deferParityCommit = true;
                tickIn.previewIntervalMs = 500U;

                // Prime controller with a recent preview at t=2000ms (hasLastPreview_ == true)
                tickIn.nowMs = 2000ULL;
                rCtrl.OnMainTick(tickIn);
                hwP ^= 1U;
                rCtrl.CommitWriteParity(hwP);
                (void)rCtrl.ConsumeDispatchSkip(hwP, true);

                // Next tick skips at t=2010ms (arms skip slot)
                tickIn.nowMs = 2010ULL;
                rCtrl.OnMainTick(tickIn);
                EXPECT(rCtrl.ShouldSkipQueuedThisTick(), "Test 44(A3c): expected skip before restore");
                hwP ^= 1U;
                rCtrl.CommitWriteParity(hwP);

                // Rewind restore fires at t=2016ms (inside 500ms preview window) and immediately enters Turbo catch-up!
                rCtrl.RequestPostRestoreRenderFrame();
                EXPECT(!rCtrl.ShouldSkipQueuedThisTick() &&
                       rCtrl.PeekParitySlotForTest(0U) == 0U && rCtrl.PeekParitySlotForTest(1U) == 0U,
                       "Test 44(A3c): RequestPostRestoreRenderFrame must clear pending skips");

                // Frame KF (mFrameCounter == old + 1): MUST NOT skip so GPU executes 5 temporal resets!
                tickIn.nowMs = 2016ULL;
                rCtrl.OnMainTick(tickIn);
                EXPECT(rCtrl.IsActive() && !rCtrl.ShouldSkipQueuedThisTick(),
                       "Test 44(A3c KF): First frame post-restore MUST render unskipped even in Turbo catch-up");
                hwP ^= 1U;
                rCtrl.CommitWriteParity(hwP);
                EXPECT(rCtrl.PeekParitySlotForTest(hwP) == 0U,
                       "Test 44(A3c KF): Frame KF parity slot must be 0 (non-skipped)");

                // Frame KF+1 (t=2020ms): normal Turbo RenderSkip resumes!
                tickIn.nowMs = 2020ULL;
                rCtrl.OnMainTick(tickIn);
                EXPECT(rCtrl.IsActive() && rCtrl.ShouldSkipQueuedThisTick(),
                       "Test 44(A3c KF+1): Normal Turbo skipping must resume on Frame KF+1");
                hwP ^= 1U;
                rCtrl.CommitWriteParity(hwP);
                // RenderingThread runs Frame KF (readParity = hwP ^ 1) -> MUST render unskipped!
                EXPECT(!rCtrl.ConsumeDispatchSkip(hwP, true),
                       "Test 44(A3c KF dispatch): GPU must execute Frame KF unskipped");
            }
        }

        // A4. Pure `NeutralizeDrawEntriesDx12` Unit Tests (barriers, no-barriers, 0x8FFFFFFF, sMhGUI,
        //     unified PreserveComputeKeySet + unmatched op 0x16 mode=2 regression [#32], invalid ptrs)
        {
            struct alignas(16) FakeCmd64 { std::uint8_t b[0x60]{}; };
            auto makeCmd = [](FakeCmd64& c, std::uint32_t op, std::uint32_t upperBits,
                              std::uintptr_t barrierPtr, std::uint32_t countOrMode = 7U) {
                std::memset(&c, 0, sizeof(c));
                *reinterpret_cast<std::uint32_t*>(c.b + 0x00U) = (upperBits & ~tas::kDrawOpMask) | (op & tas::kDrawOpMask);
                *reinterpret_cast<std::uintptr_t*>(c.b + tas::kDrawCmdOffBarrierPtr) = barrierPtr;
                if (op == tas::kDrawOpBarrierSync) {
                    *reinterpret_cast<std::uint64_t*>(c.b + 0x10U) = 0ULL;
                    *reinterpret_cast<std::uint32_t*>(c.b + 0x18U) = countOrMode;
                } else {
                    *reinterpret_cast<std::uint32_t*>(c.b + tas::kDrawCmdOffOp0BCount) = countOrMode;
                }
            };
            auto readOp    = [](const FakeCmd64& c) { return (*reinterpret_cast<const std::uint32_t*>(c.b)) & tas::kDrawOpMask; };
            auto readUpper = [](const FakeCmd64& c) { return (*reinterpret_cast<const std::uint32_t*>(c.b)) & ~tas::kDrawOpMask; };
            auto readBar   = [](const FakeCmd64& c) { return *reinterpret_cast<const std::uintptr_t*>(c.b + tas::kDrawCmdOffBarrierPtr); };
            auto readCnt   = [](const FakeCmd64& c) { return *reinterpret_cast<const std::uint32_t*>(c.b + tas::kDrawCmdOffOp0BCount); };

            constexpr std::uint32_t kPass0Key       = tas::PreserveComputeKeySet::PackSortKey(0x00U, 0x000010U);
            constexpr std::uint32_t kPass3PostFxKey = tas::PreserveComputeKeySet::PackSortKey(0x03U, 0x000020U);
            constexpr std::uint32_t kNPrimUpdKey    = tas::PreserveComputeKeySet::PackSortKey(0x02U, 0x000060U);
            constexpr std::uint32_t kNPrimReflKey   = tas::PreserveComputeKeySet::PackSortKey(0x05U, 0x00009FU);
            constexpr std::uint32_t kNPrimLightKey  = tas::PreserveComputeKeySet::PackSortKey(0x06U, 0x0000C3U);
            constexpr std::uint32_t kPrimPostKey    = tas::PreserveComputeKeySet::PackSortKey(0x01U, 0x000015U);
            constexpr std::uint32_t kPassHudKey     = tas::PreserveComputeKeySet::PackSortKey(0x11U, 0x000005U);
            constexpr std::uint32_t kCopyBbKey      = tas::kDrawCopyToBackBufferSortKey; // 0x8FFFFFFF
            constexpr std::uintptr_t kFakeBar       = 0x0000000077770010ULL;

            tas::PreserveComputeKeySet keepCs{};
            keepCs.Add(kPrimPostKey);
            keepCs.Add(kNPrimUpdKey);
            keepCs.Add(kNPrimReflKey);
            keepCs.Add(kNPrimLightKey);
            keepCs.Add(kNPrimUpdKey); // duplicate ignored
            EXPECT(keepCs.count == 4U && keepCs.Contains(kNPrimUpdKey) &&
                   keepCs.Contains(kNPrimReflKey) && keepCs.Contains(kNPrimLightKey) &&
                   keepCs.Contains(kPrimPostKey) && !keepCs.Contains(kPass3PostFxKey),
                   "Test 44(A4): PreserveComputeKeySet dedup/lookup mismatch");

            FakeCmd64 cmds[21]{};
            // 0..8: all 9 graphics/clear/blit/DLSS ops (alternating no-barrier / with-barrier)
            const std::uint32_t gfxOps[9] = { 0x00U, 0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x08U, 0x0AU, 0x17U };
            for (int i = 0; i < 9; ++i) {
                makeCmd(cmds[i], gfxOps[i], 0xABC00000U, (i & 1) ? kFakeBar : 0U, 99U);
            }
            // 9: sMhGUI HUD draw (drawPass==0x11, sortKey!=0x8FFFFFFF, with barrier) -> MUST neutralize!
            makeCmd(cmds[9], 0x01U, 0x12300000U, kFakeBar, 5U);
            // 10: System_CopyToBackBuffer Draw (sortKey == 0x8FFFFFFF) -> MUST preserve!
            makeCmd(cmds[10], 0x00U, 0x55500000U, kFakeBar, 3U);
            // 11: System_CopyToBackBuffer ClearRT (sortKey == 0x8FFFFFFF) -> MUST preserve!
            makeCmd(cmds[11], 0x08U, 0x66600000U, 0U, 4U);
            // 12: drawPass==0 compute (0x06) -> MUST preserve (skinning)
            makeCmd(cmds[12], 0x06U, 0x00000000U, kFakeBar, 8U);
            // 13: UNMATCHED op 0x16 (mode=2, NO mode=3! Default DX12 +0xA2==1, +0xA4==0 [#32 b1]) -> MUST preserve op 0x16
            //     AND must NOT leak into neutralizing subsequent post-FX compute!
            makeCmd(cmds[13], tas::kDrawOpBarrierSync, 0x00000000U, 0U, 2U);
            // 14: nPrim_update compute (0x07, kNPrimUpdKey) -> MUST preserve!
            makeCmd(cmds[14], 0x07U, 0x00000000U, kFakeBar, 12U);
            // 15: nPrim_update ClearUAV (0x09, kNPrimUpdKey) -> MUST preserve!
            makeCmd(cmds[15], 0x09U, 0x00000000U, 0U, 13U);
            // 16: nPrim Pass 2 ReflectionPass (0x06, kNPrimReflKey) -> MUST preserve!
            makeCmd(cmds[16], 0x06U, 0x00000000U, kFakeBar, 14U);
            // 17: nPrim Pass 3 LightingPass (0x06, kNPrimLightKey) -> MUST preserve!
            makeCmd(cmds[17], 0x06U, 0x00000000U, 0U, 15U);
            // 18: Post-FX 4K compute (0x06 TAA/TSAO, kPass3PostFxKey) AFTER unmatched op 0x16 mode=2, with barrier -> MUST neutralize to 0x0B+0!
            makeCmd(cmds[18], 0x06U, 0x77700000U, kFakeBar, 42U);
            // 19: Post-FX ClearUAV (0x09, kPass3PostFxKey), no barrier -> MUST neutralize to 0x11!
            makeCmd(cmds[19], 0x09U, 0x88800000U, 0U, 43U);
            // 20: UpdateSubresource / CopyBuffer (op 0x0D) -> MUST preserve!
            makeCmd(cmds[20], 0x0DU, 0x99900000U, kFakeBar, 55U);

            tas::DrawCmdEntry entries[23]{};
            for (int i = 0; i < 9; ++i) entries[i] = { kPass3PostFxKey, 0U, &cmds[i] };
            entries[9]  = { kPassHudKey,     0U, &cmds[9] };
            entries[10] = { kCopyBbKey,      0U, &cmds[10] };
            entries[11] = { kCopyBbKey,      0U, &cmds[11] };
            entries[12] = { kPass0Key,       0U, &cmds[12] };
            entries[13] = { kNPrimUpdKey,    0U, &cmds[13] };
            entries[14] = { kNPrimUpdKey,    0U, &cmds[14] };
            entries[15] = { kNPrimUpdKey,    0U, &cmds[15] };
            entries[16] = { kNPrimReflKey,   0U, &cmds[16] };
            entries[17] = { kNPrimLightKey,  0U, &cmds[17] };
            entries[18] = { kPass3PostFxKey, 0U, &cmds[18] };
            entries[19] = { kPass3PostFxKey, 0U, &cmds[19] };
            entries[20] = { kPass3PostFxKey, 0U, &cmds[20] };
            entries[21] = { kPass3PostFxKey, 0U, nullptr }; // NULL cmd
            entries[22] = { kPass3PostFxKey, 0U, reinterpret_cast<void*>(0x123ULL) }; // invalid ptr

            auto validPtr = [](std::uintptr_t p) noexcept {
                return p >= 0x10000ULL && p < 0x00007FFFFFFFFFFFULL && ((p & 0x7ULL) == 0ULL);
            };
            const auto st = tas::NeutralizeDrawEntriesDx12(entries, 23U, validPtr, &keepCs);
            EXPECT(st.visited == 23U && st.skippedInvalidPtr == 2U && !st.hitSafetyCap &&
                   st.preservedCopyToBb == 2U && st.preservedCompute == 5U && st.preservedOther == 2U &&
                   st.neutralizedToNop == 6U && st.neutralizedBarrier == 6U,
                   "Test 44(A4): Unexpected DX12 stats (vis=%u nop=%u bar=%u bb=%u cmp=%u oth=%u inv=%u)",
                   st.visited, st.neutralizedToNop, st.neutralizedBarrier,
                   st.preservedCopyToBb, st.preservedCompute, st.preservedOther, st.skippedInvalidPtr);

            for (int i = 0; i < 9; ++i) {
                EXPECT(readUpper(cmds[i]) == 0xABC00000U, "Test 44(A4): Upper header bits clobbered on cmd %d", i);
                if (i & 1) {
                    EXPECT(readOp(cmds[i]) == tas::kDrawOpBindCb && readCnt(cmds[i]) == 0U && readBar(cmds[i]) == kFakeBar,
                           "Test 44(A4): With-barrier cmd %d must become op 0x0B + count=0 preserving barrier ptr", i);
                } else {
                    EXPECT(readOp(cmds[i]) == tas::kDrawOpNop && readCnt(cmds[i]) == 99U,
                           "Test 44(A4): No-barrier cmd %d must become op 0x11 NOP", i);
                }
            }
            EXPECT(readOp(cmds[9]) == tas::kDrawOpBindCb && readCnt(cmds[9]) == 0U && readBar(cmds[9]) == kFakeBar,
                   "Test 44(A4): sMhGUI HUD draw must be neutralized to prevent 4K HDR alpha overdraw");
            EXPECT(readOp(cmds[10]) == 0x00U && readCnt(cmds[10]) == 3U &&
                   readOp(cmds[11]) == 0x08U && readCnt(cmds[11]) == 4U,
                   "Test 44(A4): System_CopyToBackBuffer (0x8FFFFFFF) must be preserved 100%%");
            EXPECT(readOp(cmds[12]) == 0x06U && readOp(cmds[13]) == tas::kDrawOpBarrierSync &&
                   readOp(cmds[14]) == 0x07U && readOp(cmds[15]) == 0x09U &&
                   readOp(cmds[16]) == 0x06U && readOp(cmds[17]) == 0x06U,
                   "Test 44(A4): drawPass==0, op 0x16, and all nPrim_post1 compute keys must be preserved");
            EXPECT(readOp(cmds[18]) == tas::kDrawOpBindCb && readCnt(cmds[18]) == 0U &&
                   readOp(cmds[19]) == tas::kDrawOpNop,
                   "Test 44(A4): Post-FX compute after unmatched op 0x16 mode=2 MUST be neutralized [#32 b1]");
            EXPECT(readOp(cmds[20]) == 0x0DU && readCnt(cmds[20]) == 55U,
                   "Test 44(A4): op 0x0D (CopyBuffer/UpdateSubresource) must be preserved");

            // Safety cap test
            const auto capSt = tas::NeutralizeDrawEntriesDx12(entries, 23U, validPtr, &keepCs, /*maxEntries=*/4U);
            EXPECT(capSt.visited == 4U && capSt.hitSafetyCap, "Test 44(A4): maxEntries safety cap not enforced");

            // A4b. Pillar 2 Invariant 1 (#427): `drawPass == 0` is SACRED across ALL opcodes 0x00..0x17
            //      (PrecomputeEnvironmentBRDF, uSpecularProbe, mTextureStream, SnowShoveler, Hermite LUTs, etc.),
            //      AND persistent `dp != 0` compute keys (`WaterWaveComputeHeightMap` dp=2/5 + DX12 `cpUpdateBufferFromMesh` dp=2)
            //      are preserved!
            for (std::uint32_t op = 0x00U; op <= 0x17U; ++op) {
                EXPECT(!tas::ShouldNeutralizeDrawOp(kPass0Key, op, &keepCs),
                       "Test 44(A4b): drawPass==0 MUST preserve opcode 0x%02X unconditionally!", op);
            }
            tas::PreserveComputeKeySet fullCs = keepCs;
            fullCs.Add(tas::kSortKeyWaterWaveDx12);
            fullCs.Add(tas::kSortKeyWaterWaveDx11);
            fullCs.Add(tas::kSortKeyCpUpdateBufFromMeshDx12);
            EXPECT(fullCs.count == 7U, "Test 44(A4b): expected 7 keys in full PreserveComputeKeySet, got %u", fullCs.count);
            for (std::uint32_t key : { tas::kSortKeyWaterWaveDx12, tas::kSortKeyWaterWaveDx11, tas::kSortKeyCpUpdateBufFromMeshDx12 }) {
                EXPECT(!tas::ShouldNeutralizeDrawOp(key, 0x06U, &fullCs) &&
                       !tas::ShouldNeutralizeDrawOp(key, 0x07U, &fullCs) &&
                       !tas::ShouldNeutralizeDrawOp(key, 0x09U, &fullCs),
                       "Test 44(A4b): persistent dp!=0 compute sortKey 0x%08X must be preserved!", key);
                // Graphics draw op on dp != 0 with same sortKey is still neutralized
                EXPECT(tas::ShouldNeutralizeDrawOp(key, 0x01U, &fullCs),
                       "Test 44(A4b): non-compute DrawIndexed on dp!=0 key 0x%08X must still neutralize!", key);
            }
        }

        // A5. Pure `NeutralizeDrawEntriesDx11` Unit Tests (nested op 0x12 sub-lists, unified nPrim key preservation, depth & cycle guards)
        {
            struct alignas(16) FakeCmd64 { std::uint8_t b[0x40]{}; };
            auto setOp = [](FakeCmd64& c, std::uint32_t op) {
                std::memset(&c, 0, sizeof(c));
                *reinterpret_cast<std::uint32_t*>(c.b) = 0xDE000000U | (op & tas::kDrawOpMask);
            };
            auto setSub = [](FakeCmd64& c, tas::DrawCmdEntry* sub, std::uint32_t cnt) {
                std::memset(&c, 0, sizeof(c));
                *reinterpret_cast<std::uint32_t*>(c.b) = tas::kDrawOpSubList;
                *reinterpret_cast<tas::DrawCmdEntry**>(c.b + tas::kDrawSubListOffEntries) = sub;
                *reinterpret_cast<std::uint32_t*>(c.b + tas::kDrawSubListOffCount)        = cnt;
            };
            auto getOp = [](const FakeCmd64& c) { return (*reinterpret_cast<const std::uint32_t*>(c.b)) & tas::kDrawOpMask; };

            constexpr std::uint32_t kDx11NPrimKey = tas::PreserveComputeKeySet::PackSortKey(0x04U, 0x00009FU);
            tas::PreserveComputeKeySet keepCs{};
            keepCs.Add(kDx11NPrimKey);

            FakeCmd64 cRootDraw{}, cSub1{}, cSub2{}, cLeafDraw{}, cLeafHud{}, cLeafCopy{},
                      cLeafPass0Cs{}, cLeafNPrimCs{}, cLeafPostCs{}, cBbDraw{};
            setOp(cRootDraw, 0x01U);
            setOp(cLeafDraw, 0x03U);
            setOp(cLeafHud,  0x00U);
            setOp(cLeafCopy, 0x0DU);
            setOp(cLeafPass0Cs, 0x06U);
            setOp(cLeafNPrimCs, 0x07U); // nPrim DispatchIndirect inside DX11 nested sub-list [#32 b3]
            setOp(cLeafPostCs,  0x06U);
            setOp(cBbDraw,   0x00U);

            tas::DrawCmdEntry level2[5] = {
                { (0x04U << 27U) | 1U, 0U, &cLeafDraw },
                { (0x11U << 27U) | 2U, 0U, &cLeafHud },  // sMhGUI HUD
                { (0x00U << 27U) | 3U, 0U, &cLeafPass0Cs },
                { kDx11NPrimKey,       0U, &cLeafNPrimCs },
                { (0x05U << 27U) | 4U, 0U, &cLeafPostCs }
            };
            setSub(cSub2, level2, 5U);

            tas::DrawCmdEntry level1[2] = {
                { (0x02U << 27U) | 1U, 0U, &cSub2 },
                { (0x02U << 27U) | 2U, 0U, &cLeafCopy }
            };
            setSub(cSub1, level1, 2U);

            tas::DrawCmdEntry root[3] = {
                { (0x01U << 27U) | 1U, 0U, &cRootDraw },
                { (0x01U << 27U) | 2U, 0U, &cSub1 },
                { tas::kDrawCopyToBackBufferSortKey, 0U, &cBbDraw }
            };

            auto validPtr = [](std::uintptr_t p) noexcept {
                return p >= 0x10000ULL && p < 0x00007FFFFFFFFFFFULL && ((p & 0x7ULL) == 0ULL);
            };
            const auto st = tas::NeutralizeDrawEntriesDx11(root, 3U, validPtr, &keepCs);
            EXPECT(st.visited == 10U && st.subListsDescended == 2U && !st.hitSafetyCap &&
                   st.neutralizedToNop == 4U && st.preservedCopyToBb == 1U &&
                   st.preservedCompute == 2U && st.preservedOther == 3U,
                   "Test 44(A5): Unexpected DX11 stats (vis=%u sub=%u nop=%u bb=%u cmp=%u oth=%u)",
                   st.visited, st.subListsDescended, st.neutralizedToNop,
                   st.preservedCopyToBb, st.preservedCompute, st.preservedOther);
            EXPECT(getOp(cRootDraw) == tas::kDrawOpNop && getOp(cLeafDraw) == tas::kDrawOpNop &&
                   getOp(cLeafHud) == tas::kDrawOpNop && getOp(cLeafPostCs) == tas::kDrawOpNop &&
                   getOp(cSub1) == tas::kDrawOpSubList && getOp(cSub2) == tas::kDrawOpSubList &&
                   getOp(cLeafCopy) == 0x0DU && getOp(cLeafPass0Cs) == 0x06U &&
                   getOp(cLeafNPrimCs) == 0x07U && getOp(cBbDraw) == 0x00U,
                   "Test 44(A5): DX11 nested op 0x12 neutralization / nPrim key preservation mismatch");

            // Self-referencing cyclic op 0x12 MUST terminate safely via depth/visit cap!
            FakeCmd64 cCycle{};
            tas::DrawCmdEntry cycleArr[1] = { { 0x10000000U, 0U, &cCycle } };
            setSub(cCycle, cycleArr, 1U);
            const auto cycSt = tas::NeutralizeDrawEntriesDx11(cycleArr, 1U, validPtr, &keepCs, /*maxVisited=*/64U);
            EXPECT(cycSt.hitSafetyCap && cycSt.visited <= 64U,
                   "Test 44(A5): Cyclic op 0x12 failed to trip safety cap (vis=%u cap=%d)",
                   cycSt.visited, cycSt.hitSafetyCap ? 1 : 0);

            // Invalid sub-list pointer rejected safely
            FakeCmd64 cBadSub{};
            setSub(cBadSub, reinterpret_cast<tas::DrawCmdEntry*>(0x123ULL), 5U);
            tas::DrawCmdEntry badArr[1] = { { 0x10000000U, 0U, &cBadSub } };
            const auto badSt = tas::NeutralizeDrawEntriesDx11(badArr, 1U, validPtr, &keepCs);
            EXPECT(badSt.skippedInvalidPtr == 1U && badSt.subListsDescended == 0U,
                   "Test 44(A5): Invalid op 0x12 sub-list pointer not rejected");
        }
    }

    return true;
}
