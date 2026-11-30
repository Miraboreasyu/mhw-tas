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
//          `drawPass == 0` OR `sortKey` matches one of the 4 unique `nPrim_post1` /
//          `sPrimitive_postMove` keys read from `.rdata` `RVA 0x0354CB70U` at
//          indices `0x15`, `0x60`, `0x9F`, `0xC3` — unified across DX11 & DX12,
//          completely independent of DX12 `+0xA2`/`+0xA4` async flags!).
//        * Neutralizes `sMhGUI` (`drawPass == 0x11 && sortKey != 0x8FFFFFFF`)
//          so HDR target `+0x4A0` stays frozen with zero HUD alpha-overdraw flash!
// ============================================================================
#include "tas_ipc_protocol.h"

#include <atomic>
#include <cstddef>
#include <cstdint>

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
//  Verified MHW:I 15.23 `cDraw` Command Entry & Opcode Constants
// ============================================================================
constexpr std::uint32_t kDrawCopyToBackBufferSortKey = 0x8FFFFFFFU; // drawPass==0x11 && subKey==0x07FFFFFF (0x142297A22)
constexpr std::uint32_t kDrawOpMask                  = 0x1FU;
constexpr std::uint32_t kDrawOpBindCb                = 0x0BU; // SomeDrawStruct12::op_0x0B @ 0x14259E1E0 (barrier-only when +0x10==0)
constexpr std::uint32_t kDrawOpNop                   = 0x11U; // Pure NOP on both DX11 (0x1422989D7) & DX12
constexpr std::uint32_t kDrawOpSubList               = 0x12U; // DX11 nested sub-list: +0x18=DrawCmdEntry*, +0x20=uint32_t count
constexpr std::uint32_t kDrawOpBarrierSync           = 0x16U; // DX12 sync/async barrier op (always preserved)
constexpr std::uint32_t kDrawOpDlss                  = 0x17U; // DLSS / NGX pass

constexpr std::size_t   kDrawCmdOffBarrierPtr        = 0x08U; // DX12 singly-linked Barrier* list (0x14259BA50)
constexpr std::size_t   kDrawCmdOffOp0BCount         = 0x10U; // SomeDrawStruct12::op_0x0B loop count (0x14259E1E0)
constexpr std::size_t   kDrawSubListOffEntries       = 0x18U; // op 0x12 sub-list entry array ptr (0x1422988E6 & 0x1423CA809)
constexpr std::size_t   kDrawSubListOffCount         = 0x20U; // op 0x12 sub-list entry count (0x1422988F6 & 0x1423CA80D)

constexpr std::uint32_t kDrawNeutralizeMaxEntries    = 524288U;
constexpr std::uint32_t kDrawNeutralizeMaxSubDepth   = 16U;
constexpr std::size_t   kMaxPreserveComputeKeys      = 4U;

struct DrawCmdEntry {
    std::uint32_t sortKey;
    std::uint32_t pad;
    void*         cmd;
};
static_assert(sizeof(DrawCmdEntry) == 16U, "DrawCmdEntry must match 16-byte MHW cDraw entry");

// Small exact-match set of persistent GPU particle/setup compute sortKeys
// (`sPrimitive_postMove` 0x15 + `nPrim_post1` 0x60 / 0x9F / 0xC3 from `.rdata` 0x0354CB70U).
struct PreserveComputeKeySet {
    std::uint32_t keys[kMaxPreserveComputeKeys]{};
    std::uint32_t count = 0U;

    static constexpr std::uint32_t PackSortKey(std::uint32_t drawPass, std::uint32_t subKey) noexcept {
        return ((drawPass & 0x1FU) << 27U) | (subKey & 0x07FFFFFFU);
    }

    void Clear() noexcept {
        count = 0U;
        for (std::size_t i = 0U; i < kMaxPreserveComputeKeys; ++i) {
            keys[i] = 0U;
        }
    }

    void Add(std::uint32_t sortKey) noexcept {
        if (sortKey == kDrawCopyToBackBufferSortKey) return;
        for (std::uint32_t i = 0U; i < count; ++i) {
            if (keys[i] == sortKey) return;
        }
        if (count < kMaxPreserveComputeKeys) {
            keys[count++] = sortKey;
        }
    }

    bool Contains(std::uint32_t sortKey) const noexcept {
        for (std::uint32_t i = 0U; i < count; ++i) {
            if (keys[i] == sortKey) return true;
        }
        return false;
    }
};

struct DrawNeutralizeStats {
    std::uint32_t visited            = 0U;
    std::uint32_t neutralizedToNop   = 0U; // rewritten to op 0x11
    std::uint32_t neutralizedBarrier = 0U; // DX12 with-barrier -> op 0x0B + *(u32*)(cmd+0x10)=0
    std::uint32_t preservedCopyToBb  = 0U; // sortKey == 0x8FFFFFFF
    std::uint32_t preservedCompute   = 0U; // 0x06/0x07/0x09 kept (drawPass==0 or PreserveComputeKeySet)
    std::uint32_t preservedOther     = 0U; // 0x0B..0x16 & other preserved ops
    std::uint32_t subListsDescended  = 0U; // DX11 op 0x12 sub-lists traversed
    std::uint32_t skippedInvalidPtr  = 0U; // rejected by ptrValidator
    bool          hitSafetyCap       = false;
};

inline std::uint32_t ExtractDrawPass(std::uint32_t sortKey) noexcept {
    return (sortKey >> 27U) & 0x1FU;
}

inline bool IsCopyToBackBufferEntry(std::uint32_t sortKey) noexcept {
    return sortKey == kDrawCopyToBackBufferSortKey;
}

inline void RewriteDrawCmdOp(void* cmd, std::uint32_t newOp) noexcept {
    auto* header = reinterpret_cast<std::uint32_t*>(cmd);
    *header = (*header & ~kDrawOpMask) | (newOp & kDrawOpMask);
}

inline bool ShouldNeutralizeDrawOp(std::uint32_t sortKey,
                                   std::uint32_t op,
                                   const PreserveComputeKeySet* preserveComputeKeys = nullptr) noexcept {
    if (IsCopyToBackBufferEntry(sortKey)) return false;
    switch (op) {
        case 0x00U: // Draw
        case 0x01U: // DrawIndexed
        case 0x02U: // DrawInstanced
        case 0x03U: // DrawIndexedInstanced
        case 0x04U: // DrawInstancedIndirect
        case 0x05U: // DrawIndexedInstancedIndirect
        case 0x08U: // ClearRenderTarget / ClearDepthStencil
        case 0x0AU: // Blit / Resolve / CopyResourceRT
        case 0x17U: // DLSS / NGX
            return true;
        case 0x06U: // Dispatch
        case 0x07U: // DispatchIndirect
        case 0x09U: // ClearUAV (coupled with 0x06/0x07 so ClearUAV never runs without its Dispatch)
            if (ExtractDrawPass(sortKey) == 0U) return false;
            if (preserveComputeKeys != nullptr && preserveComputeKeys->Contains(sortKey)) return false;
            return true;
        default:
            // Preserve state/upload/copy/sync ops 0x0B..0x16 (incl. op 0x16) and any unknown > 0x17
            return false;
    }
}

template <typename PtrValidator>
inline DrawNeutralizeStats NeutralizeDrawEntriesDx12(DrawCmdEntry* entries,
                                                     std::uint32_t count,
                                                     PtrValidator&& isValidPtr,
                                                     const PreserveComputeKeySet* preserveComputeKeys = nullptr,
                                                     std::uint32_t maxEntries = kDrawNeutralizeMaxEntries) noexcept {
    DrawNeutralizeStats st{};
    if (!entries || count == 0U) return st;
    if (!isValidPtr(reinterpret_cast<std::uintptr_t>(entries))) {
        ++st.skippedInvalidPtr;
        return st;
    }

    std::uint32_t limit = count;
    if (limit > maxEntries) {
        limit = maxEntries;
        st.hitSafetyCap = true;
    }

    for (std::uint32_t i = 0U; i < limit; ++i) {
        ++st.visited;
        void* const cmd = entries[i].cmd;
        if (!cmd || !isValidPtr(reinterpret_cast<std::uintptr_t>(cmd))) {
            ++st.skippedInvalidPtr;
            continue;
        }

        const std::uint32_t sortKey = entries[i].sortKey;
        const std::uint32_t op = (*reinterpret_cast<const std::uint32_t*>(cmd)) & kDrawOpMask;

        if (IsCopyToBackBufferEntry(sortKey)) {
            ++st.preservedCopyToBb;
            continue;
        }

        if (!ShouldNeutralizeDrawOp(sortKey, op, preserveComputeKeys)) {
            if (op == 0x06U || op == 0x07U || op == 0x09U) {
                ++st.preservedCompute;
            } else {
                ++st.preservedOther;
            }
            continue;
        }

        auto* const raw = reinterpret_cast<std::uint8_t*>(cmd);
        const std::uintptr_t barrierPtr = *reinterpret_cast<const std::uintptr_t*>(raw + kDrawCmdOffBarrierPtr);
        if (barrierPtr != 0U) {
            // Preserve DX12 resource barriers via SomeDrawStruct12::op_0x0B @ 0x14259E1E0:
            // emits/flushes cmd+0x08 barrier list, then checks *(u32*)(cmd+0x10) == 0 and returns!
            *reinterpret_cast<std::uint32_t*>(raw + kDrawCmdOffOp0BCount) = 0U;
            RewriteDrawCmdOp(cmd, kDrawOpBindCb);
            ++st.neutralizedBarrier;
        } else {
            RewriteDrawCmdOp(cmd, kDrawOpNop);
            ++st.neutralizedToNop;
        }
    }
    return st;
}

template <typename PtrValidator>
inline DrawNeutralizeStats NeutralizeDrawEntriesDx11(DrawCmdEntry* rootEntries,
                                                     std::uint32_t rootCount,
                                                     PtrValidator&& isValidPtr,
                                                     const PreserveComputeKeySet* preserveComputeKeys = nullptr,
                                                     std::uint32_t maxVisited = kDrawNeutralizeMaxEntries) noexcept {
    DrawNeutralizeStats st{};
    if (!rootEntries || rootCount == 0U) return st;
    if (!isValidPtr(reinterpret_cast<std::uintptr_t>(rootEntries))) {
        ++st.skippedInvalidPtr;
        return st;
    }

    struct StackFrame {
        DrawCmdEntry* entries;
        std::uint32_t index;
        std::uint32_t count;
    };
    StackFrame stack[kDrawNeutralizeMaxSubDepth]{};
    std::uint32_t sp = 1U;
    stack[0] = StackFrame{ rootEntries, 0U, rootCount };

    while (sp > 0U) {
        StackFrame& top = stack[sp - 1U];
        if (top.index >= top.count) {
            --sp;
            continue;
        }
        if (st.visited >= maxVisited) {
            st.hitSafetyCap = true;
            break;
        }

        const DrawCmdEntry entry = top.entries[top.index++];
        ++st.visited;

        void* const cmd = entry.cmd;
        if (!cmd || !isValidPtr(reinterpret_cast<std::uintptr_t>(cmd))) {
            ++st.skippedInvalidPtr;
            continue;
        }

        const std::uint32_t sortKey = entry.sortKey;
        const std::uint32_t op = (*reinterpret_cast<const std::uint32_t*>(cmd)) & kDrawOpMask;

        if (op == kDrawOpSubList) {
            auto* const raw = reinterpret_cast<const std::uint8_t*>(cmd);
            auto* const subEntries = *reinterpret_cast<DrawCmdEntry* const*>(raw + kDrawSubListOffEntries);
            const std::uint32_t subCount = *reinterpret_cast<const std::uint32_t*>(raw + kDrawSubListOffCount);
            ++st.preservedOther;
            if (subCount > 0U && subEntries != nullptr) {
                if (!isValidPtr(reinterpret_cast<std::uintptr_t>(subEntries))) {
                    ++st.skippedInvalidPtr;
                } else if (sp >= kDrawNeutralizeMaxSubDepth) {
                    st.hitSafetyCap = true;
                } else {
                    stack[sp++] = StackFrame{ subEntries, 0U, subCount };
                    ++st.subListsDescended;
                }
            }
            continue;
        }

        if (IsCopyToBackBufferEntry(sortKey)) {
            ++st.preservedCopyToBb;
            continue;
        }

        if (!ShouldNeutralizeDrawOp(sortKey, op, preserveComputeKeys)) {
            if (op == 0x06U || op == 0x07U || op == 0x09U) {
                ++st.preservedCompute;
            } else {
                ++st.preservedOther;
            }
            continue;
        }

        RewriteDrawCmdOp(cmd, kDrawOpNop);
        ++st.neutralizedToNop;
    }
    return st;
}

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
        active_             = false;
        skipQueuedThisTick_.store(false, std::memory_order_release);
        hasLastPreview_     = false;
        lastPreviewMs_      = 0ULL;
        previewFrameCount_  = 0ULL;
        skipForParity_[0].store(0U, std::memory_order_release);
        skipForParity_[1].store(0U, std::memory_order_release);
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

    bool IsActive() const noexcept { return active_; }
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
    void OnMainTick(const RenderSkipTickInput& in) noexcept {
        const bool wantSkip = EvaluateWantRenderSkip(in);
        if (!wantSkip || in.pendingAutoPause || in.approachingStop) {
            active_         = false;
            hasLastPreview_ = false;
            lastPreviewMs_  = 0ULL;
            skipQueuedThisTick_.store(false, std::memory_order_release);
            ClearPendingSkips();
            return;
        }

        active_ = true;
        const std::uint16_t iv = ClampFfPreviewMs(in.previewIntervalMs);
        const bool previewDue  = !hasLastPreview_ ||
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
    bool                       active_             = false;
    bool                       hasLastPreview_     = false;
    std::atomic<bool>          skipQueuedThisTick_{ false };
    std::uint8_t               padReadWrite_[61]{}; // Separates read-mostly skipQueuedThisTick_ from hot atomic counters (0 C4324)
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
