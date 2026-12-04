#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS — Production DX11 Rewind Engine
//  - Zero hard dependency on `mhw_tas_boot.dll` (dynamic GetModuleHandleW)
//  - 4-Pillar Quiescence + Restore (250ms thread-gate timeout + abort + log)
//  - Mechanism 4A Scope Guardrails (auto-clear on unsafe transitions)
//  - Mechanism 4B Dangling-Pointer Scanner + VEH crash logger
//  - External Sync: MIRA StateBlob v2, mhw.thk/mhw.crit RuntimeBlob, TasEngine
// ============================================================================
#include "mhw_rng_api.h"
#include "mhw_tas_boot_api.h"
#include "state_runtime/mhw_state_runtime.h"
#include "tas_rewind_diag.h"
#include "tas_rewind_ring.h"
#include "tas_rewind_types.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace tas {

// Pillar 2 Invariant 3 (#427 + R1) & Render/Primitive/GUI bridge re-exports
// (Canonical implementations live in `state_runtime/mhw_state_render_bridge.h/.cpp`)
using mhw_state::ArmGpuTemporalHistoryResetsSEH;
using mhw_state::ConsumePostSceneTemporalHistoryResetsSEH;
using mhw_state::ConsumeActiveTaa3ResetSEH;
using mhw_state::RebirthPrimitiveGpuEmittersInPlace;
using mhw_state::RearmGuiDynamicVertexDirtyFlagsSEH;

#if defined(TAS_UNIT_TESTS)
using mhw_state::IsPendingPostSceneTemporalResetForTest;
using mhw_state::IsPendingActiveTaa3ResetForTest;
#endif

class TasRewindEngine {
public:
    TasRewindEngine() noexcept = default;
    ~TasRewindEngine() noexcept { Shutdown(); }

    TasRewindEngine(const TasRewindEngine&)            = delete;
    TasRewindEngine& operator=(const TasRewindEngine&) = delete;

    void Init(std::uintptr_t       exeBase,
              std::uintptr_t       exeEnd,
              const MhwRngHostApi* host,
              MhwRngPluginId       selfId,
              const char*          tasDir) noexcept;
    void Shutdown() noexcept;

    // Config management (persisted in mhw_tas.ini & mutable via RPC/CLI).
    // Thread-safe: `SetConfigFields` / `EnqueueConfigFields` NEVER mutate `ring_` or `bootApi`
    // off the Main Thread; they update `cfg_` and queue budget/disable ops for `DrainPendingMainThreadOps()`.
    void SetConfig(const TasRewindConfig& cfg) noexcept;
    TasRewindConfig GetConfig() const noexcept;
    bool SetConfigFields(std::uint32_t budgetMb,
                         std::uint16_t intervalF,
                         std::uint8_t  enabledOpt,
                         std::uint8_t  diagScanOpt) noexcept;
    bool EnqueueConfigFields(std::uint32_t budgetMb,
                             std::uint16_t intervalF,
                             std::uint8_t  enabledOpt,
                             std::uint8_t  diagScanOpt) noexcept;

    // Cross-thread enqueue APIs (Pillar D / S6): safe from IPC / CLI / Present threads.
    // All mutations to `ring_` and `bootApi` execute strictly on the Game Simulation Main Thread
    // inside `DrainPendingMainThreadOps()` (called every tick in `OnSMhMainMovePre` & `OnMainUpdateTiming`).
    void EnqueueTapeEdited(std::uint32_t firstEditedFrame) noexcept;
    void EnqueueClearAll(const char* reason) noexcept;
    void DrainPendingMainThreadOps() noexcept;

    // Dynamic boot API side-arena wrappers for Hook #9 (`sMhRender::move`) & Hook #18 (`sNetwork::move`)
    inline void EnterSideArena() const noexcept {
        const MhwTasBootApi* api = bootApi_.load(std::memory_order_acquire);
        if (api && api->EnterSideArena) api->EnterSideArena();
    }
    inline void LeaveSideArena() const noexcept {
        const MhwTasBootApi* api = bootApi_.load(std::memory_order_acquire);
        if (api && api->LeaveSideArena) api->LeaveSideArena();
    }

    // Hook #28 (`WwiseQueue1::drain @ 0x142651620`) cooperative pause gate
    void OnWwiseQ1DrainPre() noexcept;

    // World/tape/session transition clears (Scope Guardrails)
    void ClearAll(const char* reason) noexcept;
    void ClearRingOnly(const char* reason) noexcept;
    void OnWorldTransition() noexcept;
    std::uint32_t OnTapeEdited(std::uint32_t firstEditedFrame) noexcept;

    // Called every tick at `sMhMain::move` PRE-`orig` during active Recording / Playing.
    // Polls Mechanism 4A guardrails, ticks post-restore VEH window, and captures periodic keyframes.
    void OnActiveFramePre(std::uintptr_t                 mhMain,
                          std::uint32_t                  mainTid,
                          std::uint32_t                  curFrame,
                          bool                           isTurbo,
                          const char*                    tapeName,
                          const TasRewindPlaybackState&  playbackState) noexcept;

    // Called at `sMhMain::move` PRE-`orig` during rewind catch-up frames so boot epoch
    // (`curFrame + 1U`) and VEH post-restore window stay strictly monotonic across catch-up.
    void NotifyCatchupFrame(std::uint32_t curFrame) noexcept;

    // Evaluates whether `RewindTo(targetFrame)` can be satisfied via instant rewind or needs RerunTo fallback
    TasRewindPlanResult PlanRewindTo(std::uint32_t targetFrame,
                                     std::uint32_t curFrame,
                                     bool          allowRerunFallback) const noexcept;

    // Executes full 4-Pillar restore to `targetKeyframeFrame` at `sMhMain::move` PRE-`orig`.
    // On success, fills `outRestoredPlayback` for `TasEngine::RestoreRewindPlaybackState`.
    // If `outMemRestored` is non-null, sets it to true whenever live RAM was overwritten
    // (even if Phase 8 external RNG sync subsequently failed).
    bool ExecuteRestoreToKeyframe(std::uintptr_t          mhMain,
                                  std::uint32_t           mainTid,
                                  std::uint32_t           curFrame,
                                  std::uint32_t           targetFrame,
                                  std::uint32_t           keyframeFrame,
                                  const char*             tapeName,
                                  TasRewindPlaybackState& outRestoredPlayback,
                                  std::string*            outErr = nullptr,
                                  bool*                   outMemRestored = nullptr) noexcept;

    // Captures a full self-contained savestate into Slot `0..4` at `sMhMain::move` PRE-`orig`.
    bool ExecuteSaveSlot(std::uintptr_t                mhMain,
                         std::uint32_t                 mainTid,
                         std::uint32_t                 slotIdx,
                         std::uint32_t                 curFrame,
                         const char*                   label,
                         const TasRewindPlaybackState& playbackState,
                         std::string*                  outErr = nullptr) noexcept;

    // Restores full self-contained savestate from Slot `0..4` at `sMhMain::move` PRE-`orig`.
    bool ExecuteLoadSlot(std::uintptr_t          mhMain,
                         std::uint32_t           mainTid,
                         std::uint32_t           curFrame,
                         std::uint32_t           slotIdx,
                         const char*             tapeName,
                         TasRewindPlaybackState& outRestoredPlayback,
                         std::uint32_t&          outRestoredFrame,
                         std::string*            outErr = nullptr,
                         bool*                   outMemRestored = nullptr) noexcept;

    // Status & SHM v3 export
    TasRewindStatus Status() const noexcept { return status_.load(std::memory_order_acquire); }
    void SetCatchupActive(bool active) noexcept { catchupActive_.store(active, std::memory_order_release); }
    bool IsCatchupActive() const noexcept { return catchupActive_.load(std::memory_order_acquire); }
    bool IsReady() const noexcept;
    bool IsBootPresent() const noexcept;
    bool IsD3D12() const noexcept;
    bool HasLegacyRngPluginWarn() const noexcept { return warnLegacyRngPlugin_.load(std::memory_order_acquire); }
    std::uint32_t OldestFrame() const noexcept;
    std::uint32_t NewestFrame() const noexcept;
    std::uint32_t KeyframeCount() const noexcept;
    bool          IsSlotValidSnapshot(std::uint32_t slotIdx) const noexcept;
    std::uint32_t GetSlotFrameSnapshot(std::uint32_t slotIdx) const noexcept;
    void FillShmInfo(TasShmRewindInfo& outInfo, std::uint32_t& ioShmFlags) const noexcept;

    // Test/diagnostic helpers
    std::uint32_t LastGuardrailFlags() const noexcept { return lastGuardrailFlags_.load(std::memory_order_acquire); }
    std::uint32_t LastRestoreMs() const noexcept { return lastRestoreMs_.load(std::memory_order_acquire); }
    std::uint32_t FailCount() const noexcept { return diag_.FailCount(); }
    const TasRewindRing& Ring() const noexcept { return ring_; }
#if defined(TAS_UNIT_TESTS)
    bool IsDirtyWatchLostForTest() const noexcept { return dirtyWatchLost_; }
    void SetDirtyWatchLostForTest(bool v) noexcept { dirtyWatchLost_ = v; }
    static bool IsDataBssRvaExcludedForTest(std::uint32_t rva, bool includeWwiseGameObjArr) noexcept;
    void SetBootApiForTest(const MhwTasBootApi* api) noexcept;
    TasRewindRing& RingForTest() noexcept { return ring_; }
    bool HasPendingMainThreadOpsForTest() const noexcept;
    void SyncRingQueryCacheForTest() noexcept { SyncRingQueryCache(); }
    void PropagateBootEpochEvictionForTest() noexcept { PropagateBootEpochEviction(); }
#endif

private:
    bool ProbeBootApi() noexcept;
    bool EnsureMiraStateBlobFns() noexcept;
    void RebuildDataBssRuns(bool includeWwiseGameObjArr) noexcept;
    void RefreshBootStatus() const noexcept;
    void PropagateBootEpochEviction() noexcept;
    void FlushRingAndEvictBootEpochs(bool enforceBudget) noexcept;
    void SyncRingQueryCache() noexcept;

    std::uint32_t PollScopeGuardrailsSEH(std::uintptr_t mhMain, std::uint32_t& outQuestId) noexcept;
    void ResetGuardrailBaseline() noexcept;

    bool CollectLiveChunksAndHeaders(std::vector<TasRewindLiveChunkDesc>& outChunks,
                                     std::vector<TasRewindArenaHeader>&   outHeaders,
                                     bool                                 segregationActive) const noexcept;
    bool CaptureExternalBlobs(TasRewindExternalState& ioExt) noexcept;
    bool RestoreExternalBlobs(const TasRewindExternalState& ext, std::string* outErr) noexcept;
    void CheckLegacyRngPlugins() noexcept;

    bool ExecuteRestoreCommon(std::uintptr_t          mhMain,
                              std::uint32_t           mainTid,
                              std::uint32_t           curFrame,
                              std::uint32_t           targetFrame,
                              std::uint32_t           keyframeFrame,
                              bool                    isSlotLoad,
                              std::uint32_t           slotIdx,
                              const char*             tapeName,
                              TasRewindPlaybackState& outRestoredPlayback,
                              std::uint32_t&          outRestoredFrame,
                              std::string*            outErr,
                              bool*                   outMemRestored) noexcept;

    static void __fastcall OnBootDiagCallback(int level, const char* msg, void* ctx);

    std::uintptr_t       exeBase_ = 0U;
    std::uintptr_t       exeEnd_  = 0U;
    const MhwRngHostApi* host_    = nullptr;
    MhwRngPluginId       selfId_  = 0U;
    bool                 inited_  = false;

    std::atomic<const MhwTasBootApi*> bootApi_{ nullptr };
    mutable MhwTasBootStatus          cachedBootStatus_{};
    mutable std::atomic<bool>         bootPresent_{ false };
    mutable std::atomic<bool>         isD3D12_{ false };
    mutable std::atomic<bool>         segregationActive_{ false };
    bool                              dataRunsIncludeWwise_ = false;

    // Dynamic MIRA StateBlob exports (mhw_rng.dll)
    std::uint32_t (__cdecl *fnMiraCapture_)(void*, std::uint32_t) = nullptr;
    bool          (__cdecl *fnMiraRestore_)(const void*, std::uint32_t) = nullptr;
    std::vector<std::uint8_t> miraScratch_;

    // Cooperative thread gates (UI PeekMessageW IAT + Hook #28 WwiseQueue1::drain)
    mhw_state::ThreadGateController gateCtrl_{};
    bool                            dirtyWatchLost_ = false;

    // Live render/resource overlay scratch buffers (allocated once at Init)
    RewindVmBuffer overlayCD3DRender_;
    RewindVmBuffer overlaySMhResTail_;
    std::vector<void*> dirtyPageScratch_;
    std::vector<TasRewindByteRun> dataRuns_;
    mutable mhw_state::ChunkCollectScratch chunkScratch_{};
    std::vector<TasRewindLiveChunkDesc>    chunksScratch_;
    std::uint32_t                          captureDeferCount_ = 0U;

    // Scope guardrail baseline tracker
    mhw_state::ScopeGuardrailTracker guardrailTracker_{};
    std::uint64_t                    lastChunkGen_ = 0ULL;

    // Config, Main-Thread pending mutation queue, & thread-safe ring query snapshot (Pillar D / S6)
    mutable std::mutex             pendingMx_;
    TasRewindConfig                cfg_{};
    bool                           hasPendingInvalidate_   = false;
    std::uint32_t                  pendingInvalidateFrame_ = kTasRewindSlotEmpty;
    bool                           pendingBudgetApply_     = false;
    bool                           pendingClearAll_        = false;
    char                           pendingClearReason_[48]{};
    TasRewindRingStats             cachedRingStats_{};
    std::vector<std::uint32_t>     cachedKfFrames_;

    // Main-Thread-owned ring & diagnostics
    TasRewindRing                  ring_{};
    TasRewindDiag                  diag_{};
    std::atomic<TasRewindStatus>   status_{ TasRewindStatus::Disabled };
    std::atomic<bool>              catchupActive_{ false };
    std::atomic<bool>              warnLegacyRngPlugin_{ false };
    bool                           legacyRngWarnLogged_ = false;
    std::atomic<std::uint32_t>     lastRestoreMs_{ 0U };
    std::atomic<std::uint32_t>     lastGuardrailFlags_{ 0U };
    std::uint64_t                  lastCaptureSkipLogMs_ = 0ULL;
    std::uint32_t                  lastCaptureSkipCode_  = 0U;
};

} // namespace tas
