#pragma once
// ============================================================================
//  MHW:I 15.23 TAS Core — Turbo Tier-2 Backend `cDraw` Neutralizer Controller
//  Pure, zero-<windows.h>, zero-D3D-mutation, offline-testable controller:
//    - Leaves 100% of CPU frontend (`sCamera::draw`, `uModel::draw`,
//      `uGimmick::move`, `sPrimitive`, `nPrim`, `sMhGUI::draw`),
//      `sRender::beginFrame`, `sRender::endFrameAndPresent`,
//      `mParallelRendering (+0x93)`, DX11/DX12 dynamic VB/IB Map/Unmap rings,
//      DX11 6-slot query ring (`+0x1F4F8`), DX12 backbuffer barriers,
//      `System_CopyToBackBuffer` (`sortKey == 0x8FFFFFFF`), and SPL/ImGui
//      100% VANILLA (ZERO gameplay desync, ZERO BugCheck 0x141!).
//    - Hooks ONLY `sRender::dispatchRenderWorkers` (`RVA 0x0229CD20`, 5B)
//      to neutralize heavy GPU draw/clear/blit/post-compute `cDraw` commands
//      in-place on non-preview Turbo ticks:
//        * DX12 (`+0x7AF18/+0x7AF28` flattened array):
//            - No barrier (`cmd+0x08 == 0`) -> `op 0x11` (pure NOP)
//            - With barrier (`cmd+0x08 != 0`) -> `op 0x0B` + `*(u32*)(cmd+0x10) = 0`
//              (flushes DX12 resource barriers via `0x14259E1E0` then returns!)
//        * DX11 (`+0x1F3B0[readParity]/+0x1F3C0[readParity]` + nested `op 0x12`):
//            - Iterative fixed-stack traversal (`maxDepth=16`, `maxVisited=524288`)
//              rewriting neutralizable ops to `op 0x11` (pure NOP @ `0x1422989D7`).
//        * Always preserves `System_CopyToBackBuffer` (`sortKey == 0x8FFFFFFF`),
//          state/upload/copy/sync ops `0x0B..0x16` (incl. `op 0x16` itself), and
//          persistent GPU particle/setup compute (`0x06/0x07/0x09` when
//          `drawPass == 0` OR `sortKey` matches one of the 5 unique `nPrim` /
//          `sPrimitive_postMove` / `CSMargeVertexFromSkinMesh` keys read from
//          `.rdata` `RVA 0x0354CB70U` at indices `0x15`, `0x5D`, `0x60`, `0x9F`,
//          `0xC3` — unified across DX11 & DX12, completely independent of DX12
//          `+0xA2`/`+0xA4` async flags!).
//        * Neutralizes `sMhGUI` (`drawPass == 0x11 && sortKey != 0x8FFFFFFF`)
//          so HDR target `+0x4A0` stays frozen with zero HUD alpha-overdraw flash!
// ============================================================================
#include "state_runtime/mhw_state_drawlist.h"
#include "tas_ipc_protocol.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace tas {

inline const char* FfModeName(TasFfMode m) noexcept {
    return (m == TasFfMode::RenderSkip) ? "skip" : "render";
}

inline std::uint16_t ClampFfPreviewMs(std::uint32_t rawMs,
                                      std::uint16_t currentMs = kTasFfPreviewDefaultMs) noexcept {
    if (rawMs == 0U) return currentMs;
    if (rawMs < kTasFfPreviewMinMs) return kTasFfPreviewMinMs;
    if (rawMs > kTasFfPreviewMaxMs) return kTasFfPreviewMaxMs;
    return static_cast<std::uint16_t>(rawMs);
}

// ============================================================================
//  Verified MHW:I 15.23 `cDraw` Command Entry & Neutralizer Re-Exports
//  (Canonical pure implementation lives in `state_runtime/mhw_state_drawlist.h`)
// ============================================================================
using mhw_state::kDrawCopyToBackBufferSortKey;
using mhw_state::kDrawOpMask;
using mhw_state::kDrawOpBindCb;
using mhw_state::kDrawOpUpdateResource;
using mhw_state::kDrawOpCopySubresource;
using mhw_state::kDrawOpNop;
using mhw_state::kDrawOpSubList;
using mhw_state::kDrawOpQuery;
using mhw_state::kDrawOpBarrierSync;
using mhw_state::kDrawOpDlss;
using mhw_state::kDrawPassPostProcessCopy;

using mhw_state::kDrawCmdOffBarrierPtr;
using mhw_state::kDrawCmdOffOp0BCount;
using mhw_state::kDrawSubListOffEntries;
using mhw_state::kDrawSubListOffCount;

using mhw_state::kDrawNeutralizeMaxEntries;
using mhw_state::kDrawNeutralizeMaxSubDepth;
using mhw_state::kMaxPreserveComputeKeys;

using mhw_state::kSortKeyWaterWaveDx12;
using mhw_state::kSortKeyWaterWaveDx11;
using mhw_state::kSortKeyCpUpdateBufFromMeshDx12;

using mhw_state::DrawCmdEntry;
using mhw_state::PreserveComputeKeySet;
using mhw_state::DrawNeutralizeStats;

using mhw_state::ExtractDrawPass;
using mhw_state::IsCopyToBackBufferEntry;
using mhw_state::RewriteDrawCmdOp;
using mhw_state::ShouldNeutralizeDrawOp;
using mhw_state::NeutralizeDrawEntriesDx12;
using mhw_state::NeutralizeDrawEntriesDx11;
using mhw_state::ValidateDx11UploadCmdForRewind;
using mhw_state::NeutralizeStaleDrawEntriesDx11ForRewindGuarded;
using mhw_state::NeutralizeStaleDrawEntriesDx11ForRewind;

// ============================================================================
//  Parity-Safe Main-Thread -> RenderingThread Handoff Controller
// ============================================================================
struct RenderSkipTickInput {
    TasFfMode     ffMode            = TasFfMode::RenderSkip;
    bool          turboActive       = false;
    bool          modeAllowsSkip    = false; // Playing || (Verify10 && restartStage == None)
    bool          isActiveSimTick   = false; // sMhMain+0x8F == 0
    bool          isRestartOrLoad   = false; // restartStage != None || loading screen active
    bool          isPaused          = false;
    bool          pendingAutoPause  = false;
    bool          approachingStop   = false; // curFrame + 1 >= target/total
    bool          deferParityCommit = false; // If true, Hook #9 commits skipForParity_[curParity] after beginFrame
    std::uint64_t nowMs             = 0ULL;
    std::uint16_t previewIntervalMs = kTasFfPreviewDefaultMs;
    std::uint32_t drawBufParity     = 0U;    // sMhRender + 0x1F200 (& 1) read BEFORE beginFrame
    bool          renderingBusy     = false; // sMhRender + 0x00090 != 0
};

// Pure Wwise Queue1 backpressure & stateless-telemetry helpers (#285/#286):
// Verified against `sWwiseDriver::enqueueRequest @ 0x14248D900`, `Queue1::push @ 0x142650C50`,
// and `Queue1::handleItem @ 0x142650E50` (jump table @ RVA 0x026514D4):
//   - op 4  (0x142650F44): SetListenerPosition (scalar floats -> sWwiseLib->vft+0x118)
//   - op 5  (0x142650FEF): SetPosition         (scalar floats -> sWwiseLib->vft+0x128)
//   - op 6  (0x142651042): SetRTPCValue        (scalar float  -> sWwiseLib->vft+0x138/+0x130)
//   - op 17 (0x142651386): SetObstruction/Occ  (scalar floats -> sWwiseLib->vft+0x1A8)
// All 4 are overwrite-every-frame stateless telemetry with ZERO heap allocations, ZERO refcounts,
// and ZERO tracked request entries. Every other opcode (incl. op 7 BGM SetState & op 9 PostEvent)
// MUST pass through unconditionally.
inline bool IsWwiseStatelessTelemetryOpcode(std::uint32_t opcode) noexcept {
    return opcode == 4U || opcode == 5U || opcode == 6U || opcode == 17U;
}

inline bool ComputeWwiseQueueUsed(std::uint32_t writeIdx,
                                  std::uint32_t readIdx,
                                  std::uint32_t cap,
                                  std::uint32_t& outUsed) noexcept {
    outUsed = 0U;
    if (cap < 64U || (cap & (cap - 1U)) != 0U) return false;
    if (writeIdx >= cap || readIdx >= cap) return false;
    outUsed = (writeIdx - readIdx) & (cap - 1U);
    return true;
}

// Monotonic `sMain+0x38` (`mWallMs`) QPC base bias adjustment on virtual-clock exit (#284/#285/#286):
// `sMain::updateTiming @ 0x14225FC07` computes `mWallMs = ((QPC_now - mStartQpcTick) * 1000) / qpcFreq`,
// and `0x14225FC07` is the sole reader of `sMain+0x48` (`mStartQpcTick`) in the binary.
// When Turbo FF advances virtual `mWallMs` ahead of real QPC elapsed time, shifting `mStartQpcTick`
// backwards once on restore keeps `mWallMs` strictly monotonic with zero per-frame Idle/MP overhead.
inline bool ComputeMonotonicStartQpcTick(std::int64_t  nowTick,
                                         std::int64_t  curStartTick,
                                         std::int64_t  qpcFreq,
                                         std::uint64_t curWallMs,
                                         std::int64_t& outNewStartTick) noexcept {
    outNewStartTick = curStartTick;
    if (qpcFreq < 1000LL || qpcFreq > 10000000000LL || curStartTick <= 0LL || nowTick < curStartTick) return false;
    if (curWallMs == 0ULL || curWallMs >= 0x00FFFFFFFFFFFFFFULL) return false;
    const std::uint64_t uFreq = static_cast<std::uint64_t>(qpcFreq);
    const std::uint64_t deltaTicks = static_cast<std::uint64_t>(nowTick - curStartTick);
    const std::uint64_t realWallMs =
        (deltaTicks / uFreq) * 1000ULL + ((deltaTicks % uFreq) * 1000ULL) / uFreq;
    if (curWallMs <= realWallMs) return false;
    const std::uint64_t aheadMs = curWallMs - realWallMs;
    // Sanity cap: 24 hours max virtual-clock lead so corrupt/mock inputs never wrap int64_t.
    if (aheadMs >= 86400000ULL) return false;
    const std::uint64_t shiftTicks =
        (aheadMs / 1000ULL) * uFreq + ((aheadMs % 1000ULL) * uFreq) / 1000ULL;
    if (shiftTicks == 0ULL || static_cast<std::uint64_t>(curStartTick) <= shiftTicks) return false;
    outNewStartTick = curStartTick - static_cast<std::int64_t>(shiftTicks);
    return true;
}

class RenderSkipController {
public:
    void Reset() noexcept {
        ResetPreserveParity();
        skipForParity_[0].store(0U, std::memory_order_release);
        skipForParity_[1].store(0U, std::memory_order_release);
    }

    // Resets active state, preview timer, and counters while preserving any in-flight
    // `skipForParity_[0..1]` flags so RenderingThread still neutralizes a previously
    // CPU-stripped frame on `Stop()` / `RestoreAllEngineOverrides()`.
    void ResetPreserveParity() noexcept {
        active_.store(false, std::memory_order_release);
        skipQueuedThisTick_.store(false, std::memory_order_release);
        hasLastPreview_     = false;
        forceRenderFrames_  = 0U;
        lastPreviewMs_      = 0ULL;
        previewFrameCount_  = 0ULL;
        skippedFrameCount_.store(0ULL, std::memory_order_release);
        shadowCullSkipped_.store(0ULL, std::memory_order_release);
        drawModelSkipped_.store(0ULL, std::memory_order_release);
        networkMoveSkipped_.store(0ULL, std::memory_order_release);
        matCbSkipped_.store(0ULL, std::memory_order_release);
        effDrawSkipped_.store(0ULL, std::memory_order_release);
        instDrawSkipped_.store(0ULL, std::memory_order_release);
        wwiseSkipped_.store(0ULL, std::memory_order_release);
    }

    void ClearPendingSkips() noexcept {
        skipQueuedThisTick_.store(false, std::memory_order_release);
        skipForParity_[0].store(0U, std::memory_order_release);
        skipForParity_[1].store(0U, std::memory_order_release);
    }

    void ResetPreviewTimer() noexcept {
        hasLastPreview_ = false;
        lastPreviewMs_  = 0ULL;
    }

    // Called after a rewind/savestate restore (where NeutralizeStaleDx11DrawListSEH already
    // neutralized curParity and GPU drained). Guarantees Frame KF (mFrameCounter == old + 1)
    // renders unskipped on GPU so all 5 native temporal history resets execute before any
    // Turbo catch-up skipping resumes.
    void RequestPostRestoreRenderFrame() noexcept {
        ClearPendingSkips();
        ResetPreviewTimer();
        forceRenderFrames_ = 1U;
    }

    void ResetCounters() noexcept {
        skippedFrameCount_.store(0ULL, std::memory_order_release);
        shadowCullSkipped_.store(0ULL, std::memory_order_release);
        drawModelSkipped_.store(0ULL, std::memory_order_release);
        networkMoveSkipped_.store(0ULL, std::memory_order_release);
        matCbSkipped_.store(0ULL, std::memory_order_release);
        effDrawSkipped_.store(0ULL, std::memory_order_release);
        instDrawSkipped_.store(0ULL, std::memory_order_release);
        wwiseSkipped_.store(0ULL, std::memory_order_release);
        previewFrameCount_ = 0ULL;
    }

    bool IsActive() const noexcept { return active_.load(std::memory_order_acquire); }
    bool ShouldSkipQueuedThisTick() const noexcept { return skipQueuedThisTick_.load(std::memory_order_acquire); }
    std::uint64_t SkippedFrameCount() const noexcept { return skippedFrameCount_.load(std::memory_order_acquire); }
    std::uint64_t PreviewFrameCount() const noexcept { return previewFrameCount_; }
    std::uint64_t ShadowCullSkippedCount() const noexcept { return shadowCullSkipped_.load(std::memory_order_acquire); }
    std::uint64_t DrawModelSkippedCount() const noexcept { return drawModelSkipped_.load(std::memory_order_acquire); }
    std::uint64_t NetworkMoveSkippedCount() const noexcept { return networkMoveSkipped_.load(std::memory_order_acquire); }
    std::uint64_t MatCbSkippedCount() const noexcept { return matCbSkipped_.load(std::memory_order_acquire); }
    std::uint64_t EffDrawSkippedCount() const noexcept { return effDrawSkipped_.load(std::memory_order_acquire); }
    std::uint64_t InstDrawSkippedCount() const noexcept { return instDrawSkipped_.load(std::memory_order_acquire); }
    std::uint64_t WwiseSkippedCount() const noexcept { return wwiseSkipped_.load(std::memory_order_acquire); }
    void NoteShadowCullSkipped() noexcept { shadowCullSkipped_.fetch_add(1ULL, std::memory_order_relaxed); }
    void NoteDrawModelSkipped() noexcept { drawModelSkipped_.fetch_add(1ULL, std::memory_order_relaxed); }
    void NoteNetworkMoveSkipped() noexcept { networkMoveSkipped_.fetch_add(1ULL, std::memory_order_relaxed); }
    void NoteMatCbSkipped() noexcept { matCbSkipped_.fetch_add(1ULL, std::memory_order_relaxed); }
    void NoteEffDrawSkipped() noexcept { effDrawSkipped_.fetch_add(1ULL, std::memory_order_relaxed); }
    void NoteInstDrawSkipped() noexcept { instDrawSkipped_.fetch_add(1ULL, std::memory_order_relaxed); }
    void NoteWwiseSkipped() noexcept { wwiseSkipped_.fetch_add(1ULL, std::memory_order_relaxed); }
    std::uint64_t LastPreviewMs() const noexcept { return lastPreviewMs_; }
#if TAS_UNIT_TESTS_ENABLED
    std::uint8_t  PeekParitySlotForTest(std::uint32_t parity) const noexcept {
        return skipForParity_[parity & 1U].load(std::memory_order_acquire);
    }
#endif

    // Verified against sRender::beginFrame @ 0x1422932A4/0x142293305:
    // OnMainUpdateTiming runs BEFORE beginFrame; if mRenderingBusy==0, beginFrame
    // flips +0x1F200 before sMhRender::move records this frame's cDraw buffer.
    static std::uint32_t ComputeTargetWriteParity(std::uint32_t curParity,
                                                  bool renderingBusy) noexcept {
        const std::uint32_t p = curParity & 1U;
        return renderingBusy ? p : (p ^ 1U);
    }

    // Verified against 0x14229D009..0x14229D04D:
    // RenderingThread (mParallelRendering!=0) consumes (curParity ^ 1);
    // sync Main Thread (mParallelRendering==0) consumes curParity.
    static std::uint32_t ComputeReadParity(std::uint32_t curParity,
                                           bool parallelRendering) noexcept {
        const std::uint32_t p = curParity & 1U;
        return parallelRendering ? (p ^ 1U) : p;
    }

    static bool EvaluateWantRenderSkip(const RenderSkipTickInput& in) noexcept {
        return in.ffMode == TasFfMode::RenderSkip &&
               in.turboActive &&
               in.modeAllowsSkip &&
               in.isActiveSimTick &&
               !in.isRestartOrLoad &&
               !in.isPaused;
    }

    // Called once per frame on Main Thread in `OnMainUpdateTiming` (before `sRender::beginFrame`).
    // Returns true on the single active -> inactive exit edge (after at least one frame was skipped
    // or while active skipping transitioned back to normal rendering / pause), so the caller can
    // fire `ArmGpuTemporalHistoryResetsSEH` once and prevent post-Turbo glare/SSLR/GI spikes (#427).
    bool OnMainTick(const RenderSkipTickInput& in) noexcept {
        const bool wasActive = active_.load(std::memory_order_relaxed);
        const bool wantSkip = EvaluateWantRenderSkip(in);
        if (!wantSkip || in.pendingAutoPause || in.approachingStop) {
            active_.store(false, std::memory_order_release);
            hasLastPreview_ = false;
            lastPreviewMs_  = 0ULL;
            if (forceRenderFrames_ > 0U) {
                --forceRenderFrames_;
            }
            skipQueuedThisTick_.store(false, std::memory_order_release);
            // NEVER call ClearPendingSkips() here! Under DX11/DX12 parallel rendering,
            // RenderingThread still has Frame T-1's CPU-stripped draw list pending in the
            // previous parity slot P; wiping both slots leaks that stripped draw list raw
            // to the GPU (empty depth/shadow maps -> full-screen HDR bloom/glare & poisoned
            // gLuminanceBuffer). Clear ONLY the NEW write parity slot when not deferring.
            if (!in.deferParityCommit) {
                const std::uint32_t writeParity = ComputeTargetWriteParity(in.drawBufParity, in.renderingBusy);
                skipForParity_[writeParity].store(0U, std::memory_order_release);
            }
            return wasActive;
        }

        active_.store(true, std::memory_order_release);
        const std::uint16_t iv = ClampFfPreviewMs(in.previewIntervalMs);
        const bool forcedRender = (forceRenderFrames_ > 0U);
        if (forcedRender) {
            --forceRenderFrames_;
        }
        const bool previewDue  = forcedRender ||
                                 !hasLastPreview_ ||
                                 (in.nowMs < lastPreviewMs_) ||
                                 ((in.nowMs - lastPreviewMs_) >= static_cast<std::uint64_t>(iv));
        if (previewDue) {
            skipQueuedThisTick_.store(false, std::memory_order_release);
            hasLastPreview_     = true;
            lastPreviewMs_      = in.nowMs;
            ++previewFrameCount_;
        } else {
            skipQueuedThisTick_.store(true, std::memory_order_release);
        }
        if (!in.deferParityCommit) {
            const std::uint32_t writeParity = ComputeTargetWriteParity(in.drawBufParity, in.renderingBusy);
            skipForParity_[writeParity].store(previewDue ? 0U : 1U, std::memory_order_release);
        }
        return false;
    }

    // Called on Main Thread at entry of Hook #9 (`sMhRender::move`) AFTER `sRender::beginFrame` has already
    // atomically updated `mDrawBufParity`, eliminating any TOCTOU race with `RenderingThread` clearing `mRenderingBusy`.
    void CommitWriteParity(std::uint32_t curParity) noexcept {
        const std::uint8_t val = skipQueuedThisTick_.load(std::memory_order_acquire) ? 1U : 0U;
        skipForParity_[curParity & 1U].store(val, std::memory_order_release);
    }

    // Called from Hook #8 (`sRender::dispatchRenderWorkers @ RVA 0x0229CD20`)
    // on `RenderingThread` (mParallelRendering!=0) or sync Main Thread (mParallelRendering==0).
    // Atomically consumes and clears the slot matching the buffer being executed right now.
    bool ConsumeDispatchSkip(std::uint32_t curParity, bool parallelRendering) noexcept {
        const std::uint32_t readParity = ComputeReadParity(curParity, parallelRendering);
        const bool doSkip = (skipForParity_[readParity].exchange(0U, std::memory_order_acq_rel) != 0U);
        if (doSkip) {
            skippedFrameCount_.fetch_add(1ULL, std::memory_order_relaxed);
        }
        return doSkip;
    }

private:
    std::atomic<bool>          active_{ false };
    bool                       hasLastPreview_     = false;
    std::uint8_t               forceRenderFrames_  = 0U;
    std::atomic<bool>          skipQueuedThisTick_{ false };
    std::uint8_t               padReadWrite_[60]{}; // Separates read-mostly skipQueuedThisTick_ from hot atomic counters (0 C4324)
    std::uint64_t              lastPreviewMs_      = 0ULL;
    std::uint64_t              previewFrameCount_  = 0ULL;
    std::atomic<std::uint8_t>  skipForParity_[2]{ { 0U }, { 0U } };
    std::atomic<std::uint64_t> skippedFrameCount_{ 0ULL };
    std::atomic<std::uint64_t> shadowCullSkipped_{ 0ULL };
    std::atomic<std::uint64_t> drawModelSkipped_{ 0ULL };
    std::atomic<std::uint64_t> networkMoveSkipped_{ 0ULL };
    std::atomic<std::uint64_t> matCbSkipped_{ 0ULL };
    std::atomic<std::uint64_t> effDrawSkipped_{ 0ULL };
    std::atomic<std::uint64_t> instDrawSkipped_{ 0ULL };
    std::atomic<std::uint64_t> wwiseSkipped_{ 0ULL };
};

} // namespace tas
