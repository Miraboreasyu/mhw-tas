#include "tas_rewind_engine.h"
#include "tas_renderskip.h"
#include "mhw_crit_api.h"
#include "mhw_thk_api.h"
#include "mhw_world_api.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <memory>

namespace tas {
namespace {

constexpr std::size_t kDirtyScratchCap = 131072U; // Up to 512 MB of dirty 4KB pages per poll

inline double QpcElapsedMs(LARGE_INTEGER t0, LARGE_INTEGER t1, LARGE_INTEGER freq) noexcept {
    if (freq.QuadPart <= 0) return 0.0;
    return (static_cast<double>(t1.QuadPart - t0.QuadPart) * 1000.0) / static_cast<double>(freq.QuadPart);
}

} // namespace

#if defined(TAS_UNIT_TESTS)
bool TasRewindEngine::IsDataBssRvaExcludedForTest(std::uint32_t rva, bool includeWwiseGameObjArr) noexcept {
    return mhw_state::IsDataBssRvaExcluded(rva, includeWwiseGameObjArr);
}

void TasRewindEngine::SetBootApiForTest(const MhwTasBootApi* api) noexcept {
    bootApi_.store(api, std::memory_order_release);
    RefreshBootStatus();
}

bool TasRewindEngine::HasPendingMainThreadOpsForTest() const noexcept {
    std::lock_guard<std::mutex> lk(pendingMx_);
    return pendingClearAll_ || pendingBudgetApply_ || hasPendingInvalidate_;
}
#endif

// ============================================================================
//  TasRewindEngine Lifecycle & Hooks
// ============================================================================

void __fastcall TasRewindEngine::OnBootDiagCallback(int level, const char* msg, void* ctx) {
    auto* self = static_cast<TasRewindEngine*>(ctx);
    if (!self || !msg) return;
    self->diag_.RecordEvent(0U, "[boot L%d] %s", level, msg);
    if (self->host_ && self->host_->Log) {
        self->host_->Log(self->selfId_, "[tas][boot L%d] %s", level, msg);
    }
}

void TasRewindEngine::OnWwiseQ1DrainPre() noexcept {
    gateCtrl_.OnWwiseQ1DrainPre();
}

void TasRewindEngine::Init(std::uintptr_t       exeBase,
                           std::uintptr_t       exeEnd,
                           const MhwRngHostApi* host,
                           MhwRngPluginId       selfId,
                           const char*          tasDir) noexcept {
    Shutdown();
    exeBase_ = exeBase;
    exeEnd_  = exeEnd;
    host_    = host;
    selfId_  = selfId;

    gateCtrl_.Activate();
    diag_.Init(exeBase, exeEnd, tasDir);
    const TasRewindConfig initCfg = GetConfig();
    ring_.SetRamBudgetMb(initCfg.ramBudgetMb);
    SyncRingQueryCache();
    ResetGuardrailBaseline();

    (void)overlayCD3DRender_.Allocate(mhw_state::kCD3DRenderSize);
    (void)overlaySMhResTail_.Allocate(mhw_state::kResLiveTailSize);
    try {
        dirtyPageScratch_.resize(kDirtyScratchCap, nullptr);
        miraScratch_.resize(256U * 1024U);
    } catch (...) {
    }

    (void)ProbeBootApi();
    (void)EnsureMiraStateBlobFns();
    RebuildDataBssRuns(segregationActive_.load(std::memory_order_acquire));

    // Only install UI PeekMessageW IAT hook if the live game IAT slot is inside [exeBase, exeEnd)
    if (exeBase_ != 0U && exeEnd_ > exeBase_ + mhw_state::kRvaIatPeekMessageW + sizeof(void*)) {
        (void)gateCtrl_.InstallUiGateIat(exeBase_);
    }

    RefreshBootStatus();
    inited_ = true;
}

void TasRewindEngine::Shutdown() noexcept {
    inited_ = false;
    catchupActive_.store(false, std::memory_order_release);
    gateCtrl_.DisarmAll();
    mhw_state::ResetTemporalHistoryPendingFlags();
    dirtyWatchLost_ = false;

    const MhwTasBootApi* api = bootApi_.exchange(nullptr, std::memory_order_acq_rel);
    diag_.SetBootSehProbeFn(nullptr);
    if (api) {
        if (api->SetRewindArmed) (void)api->SetRewindArmed(false, 0U);
        if (api->ClearAllEpochs) api->ClearAllEpochs();
        if (api->SetDiagCallback) api->SetDiagCallback(nullptr, nullptr);
    }

    ring_.StopAsyncWorker();
    ring_.ClearAll();
    {
        std::lock_guard<std::mutex> lk(pendingMx_);
        hasPendingInvalidate_   = false;
        pendingInvalidateFrame_ = kTasRewindSlotEmpty;
        pendingBudgetApply_     = false;
        pendingClearAll_        = false;
        pendingClearReason_[0]  = '\0';
        cachedRingStats_        = TasRewindRingStats{};
        cachedKfFrames_.clear();
    }
    gateCtrl_.Deactivate();
    diag_.Shutdown();
    overlayCD3DRender_.Free();
    overlaySMhResTail_.Free();
    dirtyPageScratch_.clear();
    miraScratch_.clear();

    bootPresent_.store(false, std::memory_order_release);
    isD3D12_.store(false, std::memory_order_release);
    segregationActive_.store(false, std::memory_order_release);
    warnLegacyRngPlugin_.store(false, std::memory_order_release);
    legacyRngWarnLogged_ = false;
    status_.store(TasRewindStatus::Disabled, std::memory_order_release);

    host_    = nullptr;
    exeBase_ = 0U;
    exeEnd_  = 0U;
}

bool TasRewindEngine::ProbeBootApi() noexcept {
    HMODULE hBoot = ::GetModuleHandleW(kMhwTasBootDllNameW);
    if (!hBoot) {
        bootApi_.store(nullptr, std::memory_order_release);
        bootPresent_.store(false, std::memory_order_release);
        return false;
    }
    auto fnGetApi = reinterpret_cast<MhwTasBoot_GetApiFn>(::GetProcAddress(hBoot, kMhwTasBootExportName));
    if (!fnGetApi) return false;
    const MhwTasBootApi* api = fnGetApi();
    if (!MhwTasBoot_IsApiValid(api)) return false;

    bootApi_.store(api, std::memory_order_release);
    diag_.SetBootSehProbeFn(MhwTasBoot_HasSehProbeQuery(api) ? api->IsInSehProbe : nullptr);
    if (api->SetDiagCallback) {
        api->SetDiagCallback(&TasRewindEngine::OnBootDiagCallback, this);
    }
    RefreshBootStatus();

    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] Rewind connected to mhw_tas_boot.dll (bootHooked=%u tooLate=%u isD3D12=%u seg=%u slot21=0x%X slot22=0x%X err='%s')",
                   static_cast<unsigned>(cachedBootStatus_.bootHooked),
                   static_cast<unsigned>(cachedBootStatus_.tooLate),
                   static_cast<unsigned>(cachedBootStatus_.isD3D12),
                   static_cast<unsigned>(cachedBootStatus_.segregationActive),
                   cachedBootStatus_.slot21Id,
                   cachedBootStatus_.slot22Id,
                   cachedBootStatus_.initError);
    }
    return true;
}

bool TasRewindEngine::EnsureMiraStateBlobFns() noexcept {
    if (fnMiraCapture_ && fnMiraRestore_) return true;
    HMODULE hMira = ::GetModuleHandleW(L"mhw_rng.dll");
    if (!hMira) return false;
    fnMiraCapture_ = reinterpret_cast<decltype(fnMiraCapture_)>(::GetProcAddress(hMira, "MhwRng_CaptureStateBlob"));
    fnMiraRestore_ = reinterpret_cast<decltype(fnMiraRestore_)>(::GetProcAddress(hMira, "MhwRng_RestoreStateBlob"));
    return (fnMiraCapture_ != nullptr && fnMiraRestore_ != nullptr);
}

void TasRewindEngine::RebuildDataBssRuns(bool includeWwiseGameObjArr) noexcept {
    if (ring_.HasKeyframes() && !dataRuns_.empty() && includeWwiseGameObjArr != dataRunsIncludeWwise_) {
        ClearRingOnly("data_bss_layout_changed");
    }
    dataRunsIncludeWwise_ = includeWwiseGameObjArr;
    mhw_state::BuildDataBssRuns(includeWwiseGameObjArr, dataRuns_);
}

void TasRewindEngine::RefreshBootStatus() const noexcept {
    bool dx12Live = false;
    if (exeBase_ != 0U && exeEnd_ > exeBase_ + mhw_state::kRvaIsD3D12Flag + 1U) {
        std::uint8_t flag = 0U;
        if (mhw_state::TryReadU8SEH(exeBase_ + mhw_state::kRvaIsD3D12Flag, flag)) {
            dx12Live = (flag != 0U);
        }
    }

    const MhwTasBootApi* api = bootApi_.load(std::memory_order_acquire);
    if (api && api->GetStatus) {
        MhwTasBootStatus bs{};
        bs.structSize = sizeof(bs);
        api->GetStatus(&bs);
        cachedBootStatus_ = bs;
        const bool okBoot = (bs.bootHooked != 0U && bs.tooLate == 0U);
        const bool dx12   = dx12Live || (bs.isD3D12 != 0U);
        bootPresent_.store(okBoot, std::memory_order_release);
        isD3D12_.store(dx12, std::memory_order_release);
        segregationActive_.store(bs.segregationActive != 0U, std::memory_order_release);
    } else {
        cachedBootStatus_ = MhwTasBootStatus{};
        bootPresent_.store(false, std::memory_order_release);
        isD3D12_.store(dx12Live, std::memory_order_release);
        segregationActive_.store(false, std::memory_order_release);
    }
}

void TasRewindEngine::PropagateBootEpochEviction() noexcept {
    const MhwTasBootApi* api = bootApi_.load(std::memory_order_acquire);
    if (!api) return;
    const std::uint32_t minProt = ring_.MinProtectedFrame();
    if (minProt == kTasRewindSlotEmpty) {
        if (api->SetRewindArmed) (void)api->SetRewindArmed(false, 0U);
        if (api->ClearAllEpochs) api->ClearAllEpochs();
    } else if (api->EvictEpochsBefore) {
        (void)api->EvictEpochsBefore(minProt);
    }
}

void TasRewindEngine::SyncRingQueryCache() noexcept {
    const TasRewindRingStats st = ring_.GetStats();
    std::vector<std::uint32_t> kfs;
    ring_.CopyKeyframeFrames(kfs);
    std::lock_guard<std::mutex> lk(pendingMx_);
    cachedRingStats_ = st;
    cachedKfFrames_  = std::move(kfs);
}

void TasRewindEngine::FlushRingAndEvictBootEpochs(bool enforceBudget) noexcept {
    const std::uint64_t clearGenBefore = ring_.RingClearGeneration();
    const std::uint32_t evicted        = ring_.FlushPendingCompression(enforceBudget);
    SyncRingQueryCache();
    if (evicted > 0U || ring_.RingClearGeneration() != clearGenBefore) {
        PropagateBootEpochEviction();
    }
}

void TasRewindEngine::SetConfig(const TasRewindConfig& cfg) noexcept {
    TasRewindConfig sanitized{};
    {
        std::lock_guard<std::mutex> lk(pendingMx_);
        cfg_.enabled               = cfg.enabled;
        cfg_.keyframeIntervalF     = ClampRewindIntervalF(cfg.keyframeIntervalF);
        cfg_.ramBudgetMb           = ClampRewindBudgetMb(cfg.ramBudgetMb);
        cfg_.diagScan              = cfg.diagScan;
        cfg_.allowLegacyRngPlugins = cfg.allowLegacyRngPlugins;
        pendingBudgetApply_        = false;
        sanitized                  = cfg_;
    }
    const std::uint64_t clearGenBefore = ring_.RingClearGeneration();
    const std::uint32_t evicted        = ring_.SetRamBudgetMb(sanitized.ramBudgetMb);
    SyncRingQueryCache();
    if (evicted > 0U || ring_.RingClearGeneration() != clearGenBefore) {
        PropagateBootEpochEviction();
    }
    if (!sanitized.enabled) {
        ClearAll("config_disabled");
    }
}

TasRewindConfig TasRewindEngine::GetConfig() const noexcept {
    std::lock_guard<std::mutex> lk(pendingMx_);
    return cfg_;
}

bool TasRewindEngine::EnqueueConfigFields(std::uint32_t budgetMb,
                                          std::uint16_t intervalF,
                                          std::uint8_t  enabledOpt,
                                          std::uint8_t  diagScanOpt) noexcept {
    std::lock_guard<std::mutex> lk(pendingMx_);
    if (budgetMb != 0U) {
        cfg_.ramBudgetMb    = ClampRewindBudgetMb(budgetMb);
        pendingBudgetApply_ = true;
    }
    if (intervalF != 0U) {
        cfg_.keyframeIntervalF = ClampRewindIntervalF(intervalF);
    }
    if (enabledOpt != 0xFFU) {
        cfg_.enabled = (enabledOpt != 0U);
        if (!cfg_.enabled) {
            pendingClearAll_ = true;
            std::snprintf(pendingClearReason_, sizeof(pendingClearReason_), "config_disabled");
        }
    }
    if (diagScanOpt != 0xFFU) {
        cfg_.diagScan = (diagScanOpt != 0U);
    }
    return true;
}

bool TasRewindEngine::SetConfigFields(std::uint32_t budgetMb,
                                      std::uint16_t intervalF,
                                      std::uint8_t  enabledOpt,
                                      std::uint8_t  diagScanOpt) noexcept {
    // Pillar D (S6): NEVER mutate `ring_` or `bootApi` directly from IPC/CLI/Present threads!
    // Always enqueue budget/disable side-effects for Main-Thread execution in `DrainPendingMainThreadOps()`.
    return EnqueueConfigFields(budgetMb, intervalF, enabledOpt, diagScanOpt);
}

void TasRewindEngine::EnqueueTapeEdited(std::uint32_t firstEditedFrame) noexcept {
    std::lock_guard<std::mutex> lk(pendingMx_);
    if (!hasPendingInvalidate_ || firstEditedFrame < pendingInvalidateFrame_) {
        hasPendingInvalidate_   = true;
        pendingInvalidateFrame_ = firstEditedFrame;
    }
}

void TasRewindEngine::EnqueueClearAll(const char* reason) noexcept {
    std::lock_guard<std::mutex> lk(pendingMx_);
    pendingClearAll_ = true;
    std::snprintf(pendingClearReason_, sizeof(pendingClearReason_), "%s", reason ? reason : "queued_clear");
}

void TasRewindEngine::DrainPendingMainThreadOps() noexcept {
    bool          doClear      = false;
    char          clearReason[48]{};
    bool          doBudget     = false;
    std::uint32_t targetBudget = kRewindDefaultBudgetMb;
    bool          doInvalidate = false;
    std::uint32_t invFrame     = kTasRewindSlotEmpty;
    {
        std::lock_guard<std::mutex> lk(pendingMx_);
        if (pendingClearAll_) {
            doClear          = true;
            pendingClearAll_ = false;
            std::memcpy(clearReason, pendingClearReason_, sizeof(clearReason));
            pendingClearReason_[0] = '\0';
            // ClearAll supersedes any earlier queued invalidation or budget trim
            hasPendingInvalidate_   = false;
            pendingInvalidateFrame_ = kTasRewindSlotEmpty;
            pendingBudgetApply_     = false;
        } else {
            if (pendingBudgetApply_) {
                doBudget            = true;
                pendingBudgetApply_ = false;
                targetBudget        = cfg_.ramBudgetMb;
            }
            if (hasPendingInvalidate_) {
                doInvalidate            = true;
                invFrame                = pendingInvalidateFrame_;
                hasPendingInvalidate_   = false;
                pendingInvalidateFrame_ = kTasRewindSlotEmpty;
            }
        }
    }

    if (doClear) {
        ClearAll(clearReason[0] ? clearReason : "queued_clear");
        return;
    }
    if (doBudget) {
        const std::uint64_t clearGenBefore = ring_.RingClearGeneration();
        const std::uint32_t evicted        = ring_.SetRamBudgetMb(targetBudget);
        SyncRingQueryCache();
        if (evicted > 0U || ring_.RingClearGeneration() != clearGenBefore) {
            PropagateBootEpochEviction();
        }
    }
    if (doInvalidate) {
        (void)OnTapeEdited(invFrame);
    } else if (ring_.IsAsyncCompressionDone()) {
        // Commit completed background LZ4 compression promptly using real compressed sizes (S9)
        FlushRingAndEvictBootEpochs(/*enforceBudget=*/true);
    }
}

void TasRewindEngine::ClearAll(const char* reason) noexcept {
    catchupActive_.store(false, std::memory_order_release);
    dirtyWatchLost_ = false;
    ring_.StopAsyncWorker();
    ring_.ClearAll();
    SyncRingQueryCache();
    diag_.DisarmVehWindow();
    ResetGuardrailBaseline();
    const MhwTasBootApi* api = bootApi_.load(std::memory_order_acquire);
    if (api) {
        if (api->SetRewindArmed) (void)api->SetRewindArmed(false, 0U);
        if (api->ClearAllEpochs) api->ClearAllEpochs();
    }
    diag_.RecordEvent(0U, "ClearAll(%s)", reason ? reason : "manual");
}

void TasRewindEngine::ClearRingOnly(const char* reason) noexcept {
    catchupActive_.store(false, std::memory_order_release);
    dirtyWatchLost_ = false;
    ring_.ClearRing();
    SyncRingQueryCache();
    PropagateBootEpochEviction();
    diag_.RecordEvent(0U, "ClearRing(%s)", reason ? reason : "manual");
}

void TasRewindEngine::OnWorldTransition() noexcept {
    // Pillar D (S6): `OnWorldEvent` fires on MIRA's Present/Host tick thread; enqueue for Main Thread!
    EnqueueClearAll("world_transition");
}

std::uint32_t TasRewindEngine::OnTapeEdited(std::uint32_t firstEditedFrame) noexcept {
    FlushRingAndEvictBootEpochs(/*enforceBudget=*/true);
    const std::uint64_t clearGenBefore = ring_.RingClearGeneration();
    const std::uint32_t dropped        = ring_.InvalidateAfter(firstEditedFrame);
    const std::uint32_t droppedSlots   = ring_.InvalidateSlotsAfter(firstEditedFrame);
    SyncRingQueryCache();
    if (dropped > 0U || droppedSlots > 0U || ring_.RingClearGeneration() != clearGenBefore) {
        PropagateBootEpochEviction();
        diag_.RecordEvent(firstEditedFrame, "EditInvalidate(>F%u, droppedKfs=%u, droppedSlots=%u)",
                          firstEditedFrame, dropped, droppedSlots);
    }
    return dropped;
}

// ============================================================================
//  Mechanism 4A — Scope Guardrails & Arena Enumeration Delegation
// ============================================================================

void TasRewindEngine::ResetGuardrailBaseline() noexcept {
    guardrailTracker_.Reset();
}

std::uint32_t TasRewindEngine::PollScopeGuardrailsSEH(std::uintptr_t mhMain, std::uint32_t& outQuestId) noexcept {
    const std::uint32_t flags = guardrailTracker_.PollSEH(exeBase_, exeEnd_, mhMain, outQuestId);
    lastGuardrailFlags_.store(flags, std::memory_order_release);
    return flags;
}

bool TasRewindEngine::CollectLiveChunksAndHeaders(std::vector<TasRewindLiveChunkDesc>& outChunks,
                                                  std::vector<TasRewindArenaHeader>&   outHeaders,
                                                  bool                                 segregationActive) const noexcept {
    return mhw_state::CollectLiveChunksAndHeaders(
        exeBase_,
        bootApi_.load(std::memory_order_acquire),
        segregationActive,
        chunkScratch_,
        outChunks,
        outHeaders);
}

// ============================================================================
//  MIRA / THK / Crit External State Blobs
// ============================================================================

void TasRewindEngine::CheckLegacyRngPlugins() noexcept {
    bool legacyNonVanilla = false;
    if (host_) {
        {
            MhwRngServiceGuard<MhwThkServiceApi> thk(host_, kMhwThkServiceName, kMhwThkApiVersion, kMhwThkServiceApiV1Size);
            if (thk && !MhwThk_HasRuntimeBlobApi(thk.Get()) && thk->GetConfigSnapshot) {
                char preset[128]{};
                (void)thk->GetConfigSnapshot(preset, sizeof(preset), nullptr, 0U, nullptr, 0U,
                                             nullptr, 0U, nullptr, nullptr, 0U, nullptr);
                if (preset[0] != '\0') {
                    legacyNonVanilla = true;
                }
            }
        }
        {
            MhwRngServiceGuard<MhwCritServiceApi> crit(host_, kMhwCritServiceName, kMhwCritApiVersion, kMhwCritServiceApiV1Size);
            if (crit && !MhwCrit_HasRuntimeBlobApi(crit.Get()) && crit->GetConfigSnapshot) {
                char modeBuf[128]{};
                if (crit->GetConfigSnapshot(modeBuf, sizeof(modeBuf), nullptr, 0U)) {
                    if (modeBuf[0] != '\0' &&
                        _stricmp(modeBuf, "vanilla") != 0 &&
                        _stricmp(modeBuf, "observe") != 0) {
                        legacyNonVanilla = true;
                    }
                }
            }
        }
    }

    warnLegacyRngPlugin_.store(legacyNonVanilla, std::memory_order_release);
    if (legacyNonVanilla && !legacyRngWarnLogged_) {
        legacyRngWarnLogged_ = true;
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] WARNING: Legacy v1 rng_thk/rng_crit active with non-vanilla config (lacks CaptureRuntimeBlob); update MIRA plugins for 0-ULP rewind!");
        }
    }
}

bool TasRewindEngine::CaptureExternalBlobs(TasRewindExternalState& ioExt) noexcept {
    try {
        // 1. Wwise active GameObjIDs
        mhw_state::SnapshotActiveWwiseIdsSEH(exeBase_, ioExt.wwiseGameObjIds);

        // 2. MIRA kernel StateBlob v2
        ioExt.miraRngBlob.clear();
        if (EnsureMiraStateBlobFns() && !miraScratch_.empty()) {
            const std::uint32_t sz = fnMiraCapture_(miraScratch_.data(), static_cast<std::uint32_t>(miraScratch_.size()));
            if (sz > 0U && sz <= miraScratch_.size()) {
                ioExt.miraRngBlob.assign(miraScratch_.data(), miraScratch_.data() + sz);
            }
        }

        // 3. `mhw.thk` RuntimeBlob (v2 tail, graceful no-op on v1)
        ioExt.thkRuntimeBlob.clear();
        if (host_) {
            const std::uint32_t need = MhwThk_TryCaptureRuntimeBlob(host_, nullptr, 0U);
            if (need > 0U && need <= 256U * 1024U) {
                ioExt.thkRuntimeBlob.resize(need);
                const std::uint32_t got = MhwThk_TryCaptureRuntimeBlob(host_, ioExt.thkRuntimeBlob.data(), need);
                if (got == 0U || got > need) {
                    ioExt.thkRuntimeBlob.clear();
                } else {
                    ioExt.thkRuntimeBlob.resize(got);
                }
            }
        }

        // 4. `mhw.crit` RuntimeBlob (v2 tail, graceful no-op on v1)
        ioExt.critRuntimeBlob.clear();
        if (host_) {
            const std::uint32_t need = MhwCrit_TryCaptureRuntimeBlob(host_, nullptr, 0U);
            if (need > 0U && need <= 64U * 1024U) {
                ioExt.critRuntimeBlob.resize(need);
                const std::uint32_t got = MhwCrit_TryCaptureRuntimeBlob(host_, ioExt.critRuntimeBlob.data(), need);
                if (got == 0U || got > need) {
                    ioExt.critRuntimeBlob.clear();
                } else {
                    ioExt.critRuntimeBlob.resize(got);
                }
            }
        }

        CheckLegacyRngPlugins();
        return true;
    } catch (...) {
        return false;
    }
}

bool TasRewindEngine::RestoreExternalBlobs(const TasRewindExternalState& ext, std::string* outErr) noexcept {
    bool miraOk = true;
    if (!ext.miraRngBlob.empty()) {
        miraOk = EnsureMiraStateBlobFns() &&
                 fnMiraRestore_(ext.miraRngBlob.data(), static_cast<std::uint32_t>(ext.miraRngBlob.size()));
    }

    bool thkOk = true;
    if (!ext.thkRuntimeBlob.empty() && host_) {
        thkOk = MhwThk_TryRestoreRuntimeBlob(host_, ext.thkRuntimeBlob.data(),
                                             static_cast<std::uint32_t>(ext.thkRuntimeBlob.size()));
    }

    bool critOk = true;
    if (!ext.critRuntimeBlob.empty() && host_) {
        critOk = MhwCrit_TryRestoreRuntimeBlob(host_, ext.critRuntimeBlob.data(),
                                               static_cast<std::uint32_t>(ext.critRuntimeBlob.size()));
    }

    if (!miraOk || !thkOk || !critOk) {
        if (outErr) {
            char buf[128]{};
            std::snprintf(buf, sizeof(buf), "External RNG sync failed (mira=%d thk=%d crit=%d)",
                          miraOk ? 1 : 0, thkOk ? 1 : 0, critOk ? 1 : 0);
            *outErr = buf;
        }
        return false;
    }
    return true;
}

// ============================================================================
//  Periodic Keyframe Capture at `sMhMain::move` PRE-`orig`
// ============================================================================

void TasRewindEngine::OnActiveFramePre(std::uintptr_t                 mhMain,
                                       std::uint32_t                  mainTid,
                                       std::uint32_t                  curFrame,
                                       bool                           isTurbo,
                                       const char*                    /*tapeName*/,
                                       const TasRewindPlaybackState&  playbackState) noexcept {
    if (!inited_) return;
    diag_.TickPostRestoreVehWindow();

    // Pillar D (S6): Drain all queued IPC/CLI/Present-thread config/edit/clear requests
    // strictly on the Game Simulation Main Thread BEFORE any capture or epoch check!
    DrainPendingMainThreadOps();

    const TasRewindConfig cfg = GetConfig();
    if (!cfg.enabled) {
        status_.store(TasRewindStatus::Disabled, std::memory_order_release);
        return;
    }

    RefreshBootStatus();
    if (isD3D12_.load(std::memory_order_acquire)) {
        status_.store(TasRewindStatus::Dx12Unsupported, std::memory_order_release);
        return;
    }
    const MhwTasBootApi* api = bootApi_.load(std::memory_order_acquire);
    if (!api || !bootPresent_.load(std::memory_order_acquire)) {
        status_.store(TasRewindStatus::NoBootDll, std::memory_order_release);
        return;
    }

    const bool segAct = segregationActive_.load(std::memory_order_acquire);
    if (segAct != dataRunsIncludeWwise_) {
        RebuildDataBssRuns(segAct);
    }

    // Pillar A (S2): CommitCaptureEpoch runs at the END of CaptureKeyframe while allocBarrier is held;
    // on any non-capture / deferred / failed frame this RAII guard advances OnFrameAdvance(curFrame + 1U).
    struct ScopedFrameAdvance {
        const MhwTasBootApi* api       = nullptr;
        std::uint32_t        nextFrame = 0U;
        bool                 committed = false;
        ~ScopedFrameAdvance() noexcept {
            if (!committed && api && api->OnFrameAdvance) {
                api->OnFrameAdvance(nextFrame);
            }
        }
    } frameAdvanceGuard{ api, curFrame + 1U, false };

    // Mechanism 4A Scope Guardrails
    auto logSkipThrottled = [&](std::uint32_t code, const char* fmt, ...) noexcept {
        if (!host_ || !host_->Log) return;
        const std::uint64_t nowMs = ::GetTickCount64();
        if (code == lastCaptureSkipCode_ && (nowMs - lastCaptureSkipLogMs_) < 2000ULL) return;
        lastCaptureSkipCode_  = code;
        lastCaptureSkipLogMs_ = nowMs;
        char msg[256]{};
        va_list ap;
        va_start(ap, fmt);
        std::vsnprintf(msg, sizeof(msg), fmt, ap);
        va_end(ap);
        host_->Log(selfId_, "[tas] Rewind capture skipped @ F%u: %s", curFrame, msg);
    };

    std::uint32_t curQid = 0U;
    const std::uint32_t gFlags = PollScopeGuardrailsSEH(mhMain, curQid);
    if ((gFlags & kGuardrailAutoClearMask) != 0U) {
        if (ring_.HasKeyframes() || ring_.MinProtectedFrame() != kTasRewindSlotEmpty) {
            char reason[64]{};
            std::snprintf(reason, sizeof(reason), "guardrail_0x%02X", gFlags);
            ClearAll(reason);
        }
        logSkipThrottled(0x100U | gFlags, "guardrail auto-clear flags=0x%02X (Q%u)", gFlags, curQid);
        status_.store(TasRewindStatus::Ready, std::memory_order_release);
        return;
    }
    if ((gFlags & kGuardrailAsyncLoading) != 0U) {
        // Block keyframe capture while async streaming/loading or fade-out is active
        logSkipThrottled(0x200U | gFlags, "async loading / fade-out active (flags=0x%02X)", gFlags);
        status_.store(TasRewindStatus::Ready, std::memory_order_release);
        return;
    }
    if ((gFlags & kGuardrailPlayerDead) != 0U) {
        // Pause new rolling KF capture while hunter is carted (hp <= 0), preserving ring & savestates
        logSkipThrottled(0x200U | gFlags, "player dead / carted (ring & savestates preserved, flags=0x%02X)", gFlags);
        status_.store(TasRewindStatus::Ready, std::memory_order_release);
        return;
    }

    // During Turbo catch-up or regular Turbo, throttle capture to 4x interval (or skip during catch-up)
    if (catchupActive_.load(std::memory_order_acquire)) {
        status_.store(TasRewindStatus::CatchingUp, std::memory_order_release);
        return;
    }

    // Proactive 70% quarantine journal watermark eviction
    constexpr std::uint32_t kQuarantineReleaseWatermark = 734003U; // 70% of 1,048,576
    constexpr std::uint32_t kQuarantineAddRefWatermark  = 734003U; // 70% of 1,048,576
    constexpr std::uint32_t kQuarantineBirthWatermark   = 367001U; // 70% of 524,288
    if (ring_.KeyframeCount() > 1U && api->EvictEpochsBefore &&
        (cachedBootStatus_.quarantinePending >= kQuarantineReleaseWatermark ||
         cachedBootStatus_.addRefPending     >= kQuarantineAddRefWatermark  ||
         cachedBootStatus_.birthPending      >= kQuarantineBirthWatermark)) {
        const std::uint32_t kfBefore       = ring_.KeyframeCount();
        const std::uint32_t oldMinProt     = ring_.MinProtectedFrame();
        const std::uint64_t clearGenBefore = ring_.RingClearGeneration();
        const std::uint32_t toEvict        = (kfBefore > 8U) ? (kfBefore / 4U) : ((kfBefore >= 4U) ? 2U : 1U);
        const std::uint32_t evicted        = ring_.EvictOldestKeyframes(toEvict, /*minKeep=*/1U);
        SyncRingQueryCache();
        if (evicted > 0U || ring_.RingClearGeneration() != clearGenBefore) {
            const std::uint32_t newMinProt = ring_.MinProtectedFrame();
            std::uint32_t flushedRel = 0U;
            if (newMinProt == kTasRewindSlotEmpty) {
                PropagateBootEpochEviction();
            } else {
                flushedRel = api->EvictEpochsBefore(newMinProt);
            }
            RefreshBootStatus();
            diag_.RecordEvent(curFrame,
                              "QuarWatermarkEvict(evict=%u minProt=%u->%u flushed=%u rel=%u addRef=%u birth=%u)",
                              evicted, oldMinProt, newMinProt, flushedRel,
                              cachedBootStatus_.quarantinePending,
                              cachedBootStatus_.addRefPending,
                              cachedBootStatus_.birthPending);
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Rewind proactive quarantine watermark eviction @ F%u: evicted=%u kfs (%u->%u) minProt=%u->%u flushedRel=%u (rel=%u addRef=%u birth=%u)",
                           curFrame, evicted, kfBefore, ring_.KeyframeCount(),
                           oldMinProt, newMinProt, flushedRel,
                           cachedBootStatus_.quarantinePending,
                           cachedBootStatus_.addRefPending,
                           cachedBootStatus_.birthPending);
            }
        }
    }

    const std::uint32_t interval = isTurbo
        ? (static_cast<std::uint32_t>(cfg.keyframeIntervalF) * 4U)
        : static_cast<std::uint32_t>(cfg.keyframeIntervalF);
    const bool needBaseline = !ring_.HasKeyframes();
    const std::uint32_t newestKf = ring_.NewestFrame();
    const bool dueKeyframe  = needBaseline ||
                              (interval > 0U &&
                               newestKf != kTasRewindSlotEmpty &&
                               curFrame >= newestKf + interval);
    if (!dueKeyframe) {
        captureDeferCount_ = 0U;
        status_.store(TasRewindStatus::Ready, std::memory_order_release);
        return;
    }

    std::uint32_t qTNum = 0U;
    std::uint64_t qCH = 0ULL, qCT = 0ULL;
    std::uint8_t  qDx12 = 0U, qRBusy = 0U;
    if (!mhw_state::CheckQuiescentSEH(exeBase_, mhMain, &qTNum, &qCH, &qCT, &qDx12, &qRBusy)) {
        logSkipThrottled(0x300U, "not quiescent (tNum=%u cH=%llu cT=%llu dx12=%u rBusy=%u)",
                         qTNum, static_cast<unsigned long long>(qCH), static_cast<unsigned long long>(qCT),
                         static_cast<unsigned>(qDx12), static_cast<unsigned>(qRBusy));
        status_.store(TasRewindStatus::Ready, std::memory_order_release);
        return;
    }

    // Commit any previous background LZ4/Mirror job BEFORE acquiring capture barriers (normally ~1 us!).
    FlushRingAndEvictBootEpochs(/*enforceBudget=*/true);

    // Recompute `needBaseline` AFTER flushing pending compression
    const bool needBaselineAfterFlush = !ring_.HasKeyframes() || ring_.IsMirrorDetached();

    mhw_state::ScopedCaptureUiGate      uiGate(gateCtrl_);
    mhw_state::ScopedCaptureWwiseGate   wwiseGate(gateCtrl_);
    mhw_state::ScopedCaptureMonCs       monCsGuard;
    mhw_state::ScopedBootRestoreBarrier allocBarrier;

    LARGE_INTEGER capFreq{}, capT0{}, capTBar{}, capTPoll{}, capTCol{}, capT1{};
    ::QueryPerformanceFrequency(&capFreq);
    ::QueryPerformanceCounter(&capT0);

    std::unique_ptr<mhw_state::ScopedRewindThreadGates> baselineGates;
    bool armedBaselineThisTick = false;
    if (needBaselineAfterFlush) {
        status_.store(TasRewindStatus::Capturing, std::memory_order_release);
        // P0: If boot hit quarantine/chunk-table overflow, ClearAll() BEFORE SetRewindArmed()
        RefreshBootStatus();
        if (cachedBootStatus_.quarantineOverflow != 0U || cachedBootStatus_.chunkTableOverflow != 0U) {
            ClearAll("boot_overflow_rearm");
            RefreshBootStatus();
        }
        // S2: Arm at `curFrame` (NOT `curFrame + 1U`)
        if (api->SetRewindArmed) {
            (void)api->SetRewindArmed(true, curFrame);
            armedBaselineThisTick = true;
        }
        baselineGates = std::make_unique<mhw_state::ScopedRewindThreadGates>(
            exeBase_, mainTid, gateCtrl_, 100U);
        if (!baselineGates->allClean) {
            if (armedBaselineThisTick && ring_.MinProtectedFrame() == kTasRewindSlotEmpty) {
                PropagateBootEpochEviction();
            }
            logSkipThrottled(0x350U, "baseline capture thread gates timeout (100ms)");
            status_.store(TasRewindStatus::Ready, std::memory_order_release);
            return;
        }
        if (!allocBarrier.Acquire(api, 50U)) {
            if (armedBaselineThisTick && ring_.MinProtectedFrame() == kTasRewindSlotEmpty) {
                PropagateBootEpochEviction();
            }
            logSkipThrottled(0x351U, "baseline capture alloc barrier timeout (50ms)");
            status_.store(TasRewindStatus::Ready, std::memory_order_release);
            return;
        }
    } else {
        const mhw_state::IncrementalCaptureGateResult incRes =
            mhw_state::TryAcquireIncrementalCaptureGatesSEH(
                exeBase_, mainTid, api, gateCtrl_,
                uiGate, wwiseGate, monCsGuard, allocBarrier, captureDeferCount_);
        if (!incRes.acquired) {
            if (incRes.shouldLog) {
                if (incRes.skipCode == 0x360U) {
                    logSkipThrottled(incRes.skipCode, "%s (state=%u)", incRes.skipReason, incRes.wwiseState);
                } else {
                    logSkipThrottled(incRes.skipCode, "%s", incRes.skipReason);
                }
            }
            status_.store(TasRewindStatus::Ready, std::memory_order_release);
            return;
        }
        status_.store(TasRewindStatus::Capturing, std::memory_order_release);
    }

    ::QueryPerformanceCounter(&capTBar);

    // Poll dirty pages from MEM_WRITE_WATCH (atomic reset).
    RefreshBootStatus();
    bool dirtyValid = false;
    bool polledAndResetWatch = false;
    std::uint32_t dirtyCnt = 0U;
    if (needBaselineAfterFlush || dirtyWatchLost_) {
        if (api->PollDirtyPages) {
            (void)api->PollDirtyPages(nullptr, 0U, true);
            polledAndResetWatch = true;
        }
    } else if (api->PollDirtyPages && !dirtyPageScratch_.empty()) {
        const std::uint32_t got = api->PollDirtyPages(
            dirtyPageScratch_.data(), static_cast<std::uint32_t>(dirtyPageScratch_.size()), true);
        polledAndResetWatch = true;
        if (got != 0xFFFFFFFFU) {
            dirtyCnt   = got;
            dirtyValid = true;
        }
    }
    lastChunkGen_ = cachedBootStatus_.chunkGeneration;

    ::QueryPerformanceCounter(&capTPoll);

    auto& chunks = chunksScratch_;
    TasRewindExternalState ext{};
    ext.tasPlayback    = playbackState;
    ext.hasTasPlayback = true;
    if (!CollectLiveChunksAndHeaders(chunks, ext.arenaHeaders, segAct)) {
        allocBarrier.Release();
        uiGate.Release();
        monCsGuard.Release();
        wwiseGate.Release();
        baselineGates.reset();
        if (polledAndResetWatch && !needBaselineAfterFlush) {
            dirtyWatchLost_ = true;
        }
        if (armedBaselineThisTick && ring_.MinProtectedFrame() == kTasRewindSlotEmpty) {
            PropagateBootEpochEviction();
        }
        logSkipThrottled(0x400U, "CollectLiveChunksAndHeaders returned 0 chunks (seg=%d)", segAct ? 1 : 0);
        status_.store(TasRewindStatus::Ready, std::memory_order_release);
        return;
    }
    (void)CaptureExternalBlobs(ext);

    ::QueryPerformanceCounter(&capTCol);

    const std::uint64_t clearGenBefore = ring_.RingClearGeneration();

    const TasRewindCaptureResult capRes = ring_.CaptureKeyframe(
        curFrame,
        chunks.data(), chunks.size(),
        dirtyPageScratch_.data(), dirtyCnt, dirtyValid,
        exeBase_ + mhw_state::kRvaDataBssStart,
        dataRuns_.data(), dataRuns_.size(),
        std::move(ext),
        /*verifyWriteWatch=*/false,
        /*asyncCompress=*/true);

    // Pillar A (S1/S2): Commit capture epoch STRICTLY AT THE END of `CaptureKeyframe` while
    // `allocBarrier` is STILL held!
    if (capRes.ok) {
        if (MhwTasBoot_HasCommitCaptureEpoch(api)) {
            api->CommitCaptureEpoch(curFrame);
            frameAdvanceGuard.committed = true;
        } else if (api->OnFrameAdvance) {
            api->OnFrameAdvance(curFrame + 1U);
            frameAdvanceGuard.committed = true;
        }
    }

    // Release all capture barriers IMMEDIATELY after raw snapshot staging + epoch commit complete!
    allocBarrier.Release();
    uiGate.Release();
    monCsGuard.Release();
    wwiseGate.Release();
    baselineGates.reset();

    SyncRingQueryCache();

    ::QueryPerformanceCounter(&capT1);
    const double capMs  = QpcElapsedMs(capT0, capT1, capFreq);
    const double barMs  = QpcElapsedMs(capT0, capTBar, capFreq);
    const double pollMs = QpcElapsedMs(capTBar, capTPoll, capFreq);
    const double colMs  = QpcElapsedMs(capTPoll, capTCol, capFreq);
    const double stgMs  = QpcElapsedMs(capTCol, capT1, capFreq);

    const bool ringClearedDuringCapture = (ring_.RingClearGeneration() != clearGenBefore);

    if (capRes.ok) {
        dirtyWatchLost_      = false;
        lastCaptureSkipCode_ = 0U;
        if (capRes.wwMissedPages > 0U && host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] WARNING: Rewind CaptureKF @ F%u repaired %u MEM_WRITE_WATCH missed pages (first slot=0x%02X @0x%llX)!",
                       curFrame, capRes.wwMissedPages, capRes.wwMissedFirstSlot,
                       static_cast<unsigned long long>(capRes.wwMissedFirstBase));
        }
        if (ringClearedDuringCapture || capRes.evictedCount > 0U) {
            PropagateBootEpochEviction();
        }
        if (capRes.wasBaseline || (ring_.KeyframeCount() % 10U) == 0U || (!capRes.wasBaseline && capMs > 5.0)) {
            diag_.RecordEvent(curFrame,
                              "CaptureKF(base=%d dirty=%u capMs=%.2f bar=%.2f poll=%.2f col=%.2f stg=%.2f comp=%zuB evict=%u)",
                              capRes.wasBaseline ? 1 : 0, capRes.dirtyPagesStored, capMs, barMs, pollMs, colMs, stgMs,
                              capRes.compressedBytes, capRes.evictedCount);
            if (host_ && host_->Log) {
                const TasRewindRingStats rs = ring_.GetStats();
                host_->Log(selfId_,
                           "[tas] Rewind CaptureKF @ F%u (base=%d chunks=%zu dirty=%u capMs=%.2f [bar=%.2f poll=%.2f col=%.2f stg=%.2f] comp=%zuB kfs=%u ram=%lluMB seg=%d)",
                           curFrame, capRes.wasBaseline ? 1 : 0, chunks.size(),
                           capRes.dirtyPagesStored, capMs, barMs, pollMs, colMs, stgMs,
                           capRes.compressedBytes,
                           rs.keyframeCount,
                           static_cast<unsigned long long>(rs.totalUsedBytes / (1024ULL * 1024ULL)),
                           segAct ? 1 : 0);
            }
        }
    } else {
        if (polledAndResetWatch && !needBaselineAfterFlush) {
            dirtyWatchLost_ = true;
        }
        if (ringClearedDuringCapture || (armedBaselineThisTick && ring_.MinProtectedFrame() == kTasRewindSlotEmpty)) {
            PropagateBootEpochEviction();
        }
        logSkipThrottled(0x500U, "ring_.CaptureKeyframe failed (chunks=%zu)", chunks.size());
    }

    status_.store(TasRewindStatus::Ready, std::memory_order_release);
}

void TasRewindEngine::NotifyCatchupFrame(std::uint32_t curFrame) noexcept {
    if (!inited_) return;
    diag_.TickPostRestoreVehWindow();
    const MhwTasBootApi* api = bootApi_.load(std::memory_order_acquire);
    if (api && api->OnFrameAdvance) {
        api->OnFrameAdvance(curFrame + 1U);
    }
}

// ============================================================================
//  PlanRewindTo & Full 4-Pillar Restore / Savestate Slots
// ============================================================================

TasRewindPlanResult TasRewindEngine::PlanRewindTo(std::uint32_t targetFrame,
                                                  std::uint32_t curFrame,
                                                  bool          allowRerunFallback) const noexcept {
    RefreshBootStatus();
    TasRewindPlanInput in{};
    {
        std::lock_guard<std::mutex> lk(pendingMx_);
        in.enabled = cfg_.enabled;
        if (!pendingClearAll_) {
            std::uint32_t oldest = kTasRewindSlotEmpty;
            std::uint32_t newest = kTasRewindSlotEmpty;
            std::uint32_t best   = kTasRewindSlotEmpty;
            std::uint32_t cnt    = 0U;
            for (std::uint32_t f : cachedKfFrames_) {
                if (hasPendingInvalidate_ && f > pendingInvalidateFrame_) break;
                if (cnt == 0U) oldest = f;
                newest = f;
                if (f <= targetFrame) best = f;
                ++cnt;
            }
            in.hasKeyframes           = (cnt > 0U);
            in.ringOldestFrame        = oldest;
            in.ringNewestFrame        = newest;
            in.bestKeyframeAtOrBefore = best;
        } else {
            in.hasKeyframes           = false;
            in.ringOldestFrame        = kTasRewindSlotEmpty;
            in.ringNewestFrame        = kTasRewindSlotEmpty;
            in.bestKeyframeAtOrBefore = kTasRewindSlotEmpty;
        }
    }
    in.bootPresent        = bootPresent_.load(std::memory_order_acquire);
    in.isD3D12            = isD3D12_.load(std::memory_order_acquire);
    in.curFrame           = curFrame;
    in.targetFrame        = targetFrame;
    in.allowRerunFallback = allowRerunFallback;
    return EvaluateRewindPlan(in);
}

bool TasRewindEngine::ExecuteSaveSlot(std::uintptr_t                mhMain,
                                      std::uint32_t                 mainTid,
                                      std::uint32_t                 slotIdx,
                                      std::uint32_t                 curFrame,
                                      const char*                   label,
                                      const TasRewindPlaybackState& playbackState,
                                      std::string*                  outErr) noexcept {
    DrainPendingMainThreadOps();
    if (slotIdx >= kTasRewindSlotCount) {
        if (outErr) *outErr = "Invalid savestate slot index (expected 0..4)";
        return false;
    }
    RefreshBootStatus();
    const TasRewindConfig cfg = GetConfig();
    if (!cfg.enabled || isD3D12_.load(std::memory_order_acquire) || !bootPresent_.load(std::memory_order_acquire)) {
        if (outErr) *outErr = "Savestate requires DX11 + mhw_tas_boot.dll + rewind enabled";
        return false;
    }
    if (!mhw_state::CheckQuiescentSEH(exeBase_, mhMain)) {
        if (outErr) *outErr = "Engine not quiescent for savestate capture";
        return false;
    }
    std::uint32_t qid = 0U;
    const std::uint32_t gFlags = PollScopeGuardrailsSEH(mhMain, qid);
    if ((gFlags & (kGuardrailAutoClearMask | kGuardrailAsyncLoading)) != 0U) {
        if (outErr) *outErr = "Cannot save state during loading/cutscene/transition/async streaming";
        return false;
    }
    if ((gFlags & kGuardrailPlayerDead) != 0U) {
        if (outErr) *outErr = "Cannot save state while hunter is carted (existing savestates preserved)";
        return false;
    }

    const MhwTasBootApi* api = bootApi_.load(std::memory_order_acquire);
    if (cachedBootStatus_.quarantineOverflow != 0U || cachedBootStatus_.chunkTableOverflow != 0U) {
        ClearAll("boot_overflow_save");
        RefreshBootStatus();
    }
    bool armedThisCall = false;
    if (api && api->SetRewindArmed && ring_.MinProtectedFrame() == kTasRewindSlotEmpty) {
        (void)api->SetRewindArmed(true, curFrame);
        armedThisCall = true;
    }

    const bool segAct = segregationActive_.load(std::memory_order_acquire);
    if (segAct != dataRunsIncludeWwise_) RebuildDataBssRuns(segAct);

    FlushRingAndEvictBootEpochs(/*enforceBudget=*/true);

    mhw_state::ScopedRewindThreadGates gates(exeBase_, mainTid, gateCtrl_, mhw_state::kDefaultGateTimeoutMs);
    if (!gates.allClean) {
        if (armedThisCall && ring_.MinProtectedFrame() == kTasRewindSlotEmpty) PropagateBootEpochEviction();
        if (outErr) *outErr = "Thread gate timeout during savestate capture";
        return false;
    }

    mhw_state::ScopedBootRestoreBarrier allocBarrier;
    if (!allocBarrier.Acquire(api, mhw_state::kDefaultGateTimeoutMs)) {
        if (armedThisCall && ring_.MinProtectedFrame() == kTasRewindSlotEmpty) PropagateBootEpochEviction();
        if (outErr) *outErr = "Allocator restore barrier timeout during savestate capture";
        return false;
    }

    std::vector<TasRewindLiveChunkDesc> chunks;
    TasRewindExternalState ext{};
    ext.tasPlayback    = playbackState;
    ext.hasTasPlayback = true;
    if (!CollectLiveChunksAndHeaders(chunks, ext.arenaHeaders, segAct)) {
        allocBarrier.Release();
        if (armedThisCall && ring_.MinProtectedFrame() == kTasRewindSlotEmpty) PropagateBootEpochEviction();
        if (outErr) *outErr = "Failed to enumerate sim memory chunks";
        return false;
    }
    (void)CaptureExternalBlobs(ext);

    LARGE_INTEGER freq{}, tStart{}, tEnd{};
    ::QueryPerformanceFrequency(&freq);
    ::QueryPerformanceCounter(&tStart);

    const bool ok = ring_.SaveSlot(
        slotIdx, curFrame, label,
        chunks.data(), chunks.size(),
        exeBase_ + mhw_state::kRvaDataBssStart,
        dataRuns_.data(), dataRuns_.size(),
        std::move(ext));

    // Pillar A (S2): Commit capture epoch while `allocBarrier` is STILL held
    if (ok && api) {
        if (MhwTasBoot_HasCommitCaptureEpoch(api)) {
            api->CommitCaptureEpoch(curFrame);
        } else if (api->OnFrameAdvance) {
            api->OnFrameAdvance(curFrame + 1U);
        }
    }

    allocBarrier.Release();
    SyncRingQueryCache();

    ::QueryPerformanceCounter(&tEnd);
    const double elapsedMs = QpcElapsedMs(tStart, tEnd, freq);

    if (ok) {
        diag_.RecordEvent(curFrame, "SaveSlot(%u, label='%s', %.1fms)", slotIdx, label ? label : "", elapsedMs);
        if (host_ && host_->Log) {
            const TasRewindRingStats rs = ring_.GetStats();
            host_->Log(selfId_,
                       "[tas] Rewind SaveSlot(%u, '%s') @ F%u: ok=1 ms=%.1f chunks=%zu slotsMB=%llu totalMB=%llu",
                       slotIdx, label ? label : "", curFrame, elapsedMs, chunks.size(),
                       static_cast<unsigned long long>(rs.slotsBytes / (1024ULL * 1024ULL)),
                       static_cast<unsigned long long>(rs.totalUsedBytes / (1024ULL * 1024ULL)));
        }
    } else {
        if (armedThisCall && ring_.MinProtectedFrame() == kTasRewindSlotEmpty) {
            PropagateBootEpochEviction();
        }
        if (outErr) *outErr = "Failed to compress/store savestate slot";
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Rewind SaveSlot(%u, '%s') @ F%u FAILED (ms=%.1f chunks=%zu)",
                       slotIdx, label ? label : "", curFrame, elapsedMs, chunks.size());
        }
    }
    return ok;
}

bool TasRewindEngine::ExecuteRestoreToKeyframe(std::uintptr_t          mhMain,
                                               std::uint32_t           mainTid,
                                               std::uint32_t           curFrame,
                                               std::uint32_t           targetFrame,
                                               std::uint32_t           keyframeFrame,
                                               const char*             tapeName,
                                               TasRewindPlaybackState& outRestoredPlayback,
                                               std::string*            outErr,
                                               bool*                   outMemRestored) noexcept {
    std::uint32_t dummyRestored = kTasRewindSlotEmpty;
    return ExecuteRestoreCommon(mhMain, mainTid, curFrame, targetFrame, keyframeFrame,
                                /*isSlotLoad=*/false, 0U, tapeName,
                                outRestoredPlayback, dummyRestored, outErr, outMemRestored);
}

bool TasRewindEngine::ExecuteLoadSlot(std::uintptr_t          mhMain,
                                      std::uint32_t           mainTid,
                                      std::uint32_t           curFrame,
                                      std::uint32_t           slotIdx,
                                      const char*             tapeName,
                                      TasRewindPlaybackState& outRestoredPlayback,
                                      std::uint32_t&          outRestoredFrame,
                                      std::string*            outErr,
                                      bool*                   outMemRestored) noexcept {
    DrainPendingMainThreadOps();
    if (outMemRestored) *outMemRestored = false;
    if (!ring_.IsSlotValid(slotIdx)) {
        if (outErr) *outErr = "Savestate slot is empty";
        return false;
    }
    const std::uint32_t sf = ring_.GetSlotFrame(slotIdx);
    return ExecuteRestoreCommon(mhMain, mainTid, curFrame, sf, sf,
                                /*isSlotLoad=*/true, slotIdx, tapeName,
                                outRestoredPlayback, outRestoredFrame, outErr, outMemRestored);
}

bool TasRewindEngine::ExecuteRestoreCommon(std::uintptr_t          mhMain,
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
                                           bool*                   outMemRestored) noexcept {
    if (outMemRestored) *outMemRestored = false;
    DrainPendingMainThreadOps();

    LARGE_INTEGER freq{}, tStart{}, tEnd{};
    ::QueryPerformanceFrequency(&freq);
    ::QueryPerformanceCounter(&tStart);

    RefreshBootStatus();
    const TasRewindConfig cfg = GetConfig();
    const MhwTasBootApi* api  = bootApi_.load(std::memory_order_acquire);
    const bool segAct         = segregationActive_.load(std::memory_order_acquire);
    const std::uint32_t lastQid = guardrailTracker_.LastQuestId();

    auto emitFailure = [&](const char* reason,
                           bool quiescentOk,
                           bool gatesClean,
                           bool gpuOk,
                           bool wwiseOk,
                           const std::vector<RewindDanglingPtrHit>* optHits,
                           std::uint32_t critCnt,
                           std::uint32_t warnCnt) {
        RewindFailureReport rep{};
        std::snprintf(rep.reason, sizeof(rep.reason), "%s", reason ? reason : "UNKNOWN_ERROR");
        if (tapeName) std::snprintf(rep.tapeName, sizeof(rep.tapeName), "%s", tapeName);
        rep.questId            = lastQid;
        rep.fromFrame          = curFrame;
        rep.toFrame            = targetFrame;
        rep.keyframeFrame      = keyframeFrame;
        ::QueryPerformanceCounter(&tEnd);
        rep.restoreMs          = QpcElapsedMs(tStart, tEnd, freq);
        const TasRewindRingStats rs = ring_.GetStats();
        rep.ringKeyframes      = rs.keyframeCount;
        rep.ringOldestFrame    = rs.oldestFrame;
        rep.ringNewestFrame    = rs.newestFrame;
        rep.ringUsedMb         = static_cast<std::uint32_t>(rs.totalUsedBytes / (1024ULL * 1024ULL));
        rep.ringBudgetMb       = cfg.ramBudgetMb;
        rep.quiescentOk        = quiescentOk;
        rep.gatesClean         = gatesClean;
        rep.gpuDrainOk         = gpuOk;
        rep.wwiseDrainOk       = wwiseOk;
        rep.bootHooked         = bootPresent_.load(std::memory_order_acquire);
        rep.segregationActive  = segAct;
        rep.quarantineOverflow = (cachedBootStatus_.quarantineOverflow != 0U || cachedBootStatus_.chunkTableOverflow != 0U);
        rep.guardrailFlags     = lastGuardrailFlags_.load(std::memory_order_acquire);
        rep.scannerCriticalCount = critCnt;
        rep.scannerWarningCount  = warnCnt;
        if (optHits) rep.scannerHits = *optHits;

        char baseName[64]{};
        (void)diag_.EmitFailureLog(rep, baseName);
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] REWIND FAILURE (%s) -> logs\\%s", rep.reason, baseName);
        }
        if (outErr) {
            *outErr = std::string(rep.reason) + " (see logs\\" + baseName + ")";
        }
    };

    // Pre-check: hard fail-safe guard before entering Phase A
    if (cachedBootStatus_.quarantineOverflow != 0U || cachedBootStatus_.chunkTableOverflow != 0U) {
        const bool isChunkOvf = (cachedBootStatus_.chunkTableOverflow != 0U);
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] ERROR: Boot overflow before restore (quarOvf=%u chunkOvf=%u rel=%u addRef=%u birth=%u chunks=%u/%u zombies=%u); aborting cleanly",
                       static_cast<unsigned>(cachedBootStatus_.quarantineOverflow),
                       static_cast<unsigned>(cachedBootStatus_.chunkTableOverflow),
                       cachedBootStatus_.quarantinePending,
                       cachedBootStatus_.addRefPending,
                       cachedBootStatus_.birthPending,
                       cachedBootStatus_.trackedChunkCount,
                       cachedBootStatus_.trackedChunkCap,
                       cachedBootStatus_.zombieChunkCount);
        }
        status_.store(TasRewindStatus::Failed, std::memory_order_release);
        emitFailure(isChunkOvf ? "CHUNK_TABLE_OVERFLOW" : "QUARANTINE_JOURNAL_OVERFLOW",
                    false, false, false, false, nullptr, 0U, 0U);
        ClearAll(isChunkOvf ? "chunk_table_overflow" : "quarantine_overflow");
        return false;
    }

    if (!mhw_state::CheckQuiescentSEH(exeBase_, mhMain)) {
        status_.store(TasRewindStatus::Failed, std::memory_order_release);
        emitFailure("NOT_QUIESCENT_AT_RESTORE", false, false, false, false, nullptr, 0U, 0U);
        return false;
    }

    // Flush any in-flight background staged Mirror/LZ4 worker WITHOUT enforcing budget
    FlushRingAndEvictBootEpochs(/*enforceBudget=*/false);

    // Fetch target external state's Wwise GameObjIDs + allocator headers beforehand
    TasRewindExternalState targetExtPreview{};
    const bool gotPreview = isSlotLoad
        ? ring_.GetSlotExternalState(slotIdx, targetExtPreview)
        : ring_.GetKeyframeExternalState(keyframeFrame, targetExtPreview);
    if (!gotPreview) {
        if (outErr) *outErr = "Target keyframe/slot not found in ring";
        return false;
    }

    status_.store(TasRewindStatus::Restoring, std::memory_order_release);
    diag_.BeginRestoreVehWindow(curFrame, targetFrame, keyframeFrame, mainTid, tapeName, lastQid);

    // ========================================================================
    //  PHASE A — READ-ONLY PRE-FLIGHT (ZERO IRREVERSIBLE MUTATION! Pillar B/S3)
    // ========================================================================

    // A1: Pillar 4 Cooperative Thread Gates (250ms timeout -> ABORT BEFORE TOUCHING RAM!)
    mhw_state::ScopedRewindThreadGates gates(exeBase_, mainTid, gateCtrl_, mhw_state::kDefaultGateTimeoutMs);
    if (!gates.allClean) {
        diag_.DisarmVehWindow();
        status_.store(TasRewindStatus::Failed, std::memory_order_release);
        emitFailure("THREAD_GATE_TIMEOUT_250MS", true, false, false, false, nullptr, 0U, 0U);
        return false;
    }

    // A2: Pillar 1 async RenderDestroyThread idle wait STRICTLY BEFORE DX11 Immediate Context drain!
    const bool destroyIdle = mhw_state::WaitRenderDestroyThreadIdleSEH(exeBase_, 100U);
    const bool gpuOk       = destroyIdle && mhw_state::DrainDx11GpuSEH(exeBase_);
    if (!gpuOk) {
        diag_.DisarmVehWindow();
        status_.store(TasRewindStatus::Failed, std::memory_order_release);
        emitFailure(destroyIdle ? "GPU_DRAIN_TIMEOUT" : "RENDER_DESTROY_THREAD_TIMEOUT",
                    true, true, false, false, nullptr, 0U, 0U);
        return false;
    }

    // A3: Acquire Structural Allocator Restore Barrier BEFORE any destruction or VA pre-flight!
    mhw_state::ScopedBootRestoreBarrier barrier;
    if (!barrier.Acquire(api, mhw_state::kDefaultGateTimeoutMs)) {
        diag_.DisarmVehWindow();
        status_.store(TasRewindStatus::Failed, std::memory_order_release);
        emitFailure("ALLOCATOR_RESTORE_BARRIER_TIMEOUT_250MS", true, true, gpuOk, false, nullptr, 0U, 0U);
        return false;
    }

    // A4: Verify boot overflow flags under barrier (zero concurrent alloc/quarantine writers!)
    RefreshBootStatus();
    if (cachedBootStatus_.quarantineOverflow != 0U || cachedBootStatus_.chunkTableOverflow != 0U) {
        const bool isChunkOvf = (cachedBootStatus_.chunkTableOverflow != 0U);
        barrier.Release();
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] ERROR: Boot overflow under barrier (quarOvf=%u chunkOvf=%u rel=%u addRef=%u birth=%u chunks=%u/%u); aborting cleanly BEFORE mutation",
                       static_cast<unsigned>(cachedBootStatus_.quarantineOverflow),
                       static_cast<unsigned>(cachedBootStatus_.chunkTableOverflow),
                       cachedBootStatus_.quarantinePending,
                       cachedBootStatus_.addRefPending,
                       cachedBootStatus_.birthPending,
                       cachedBootStatus_.trackedChunkCount,
                       cachedBootStatus_.trackedChunkCap);
        }
        diag_.DisarmVehWindow();
        status_.store(TasRewindStatus::Failed, std::memory_order_release);
        emitFailure(isChunkOvf ? "CHUNK_TABLE_OVERFLOW" : "QUARANTINE_JOURNAL_OVERFLOW",
                    true, true, gpuOk, false, nullptr, 0U, 0U);
        ClearAll(isChunkOvf ? "chunk_table_overflow" : "quarantine_overflow");
        return false;
    }

    // A5: Read-Only VA Pre-Flight Validation of 100% target chunks, `.data/.bss` runs,
    //     `arenaHeaders`, and critical live overlay targets — ZERO mutation before 100% pass!
    TasRewindPreflightFail pfFail{};
    const bool ringPreflightOk = isSlotLoad
        ? ring_.PreflightValidateSlot(slotIdx, exeBase_ + mhw_state::kRvaDataBssStart, dataRuns_.data(), dataRuns_.size(), &pfFail)
        : ring_.PreflightValidateKeyframe(keyframeFrame, exeBase_ + mhw_state::kRvaDataBssStart, dataRuns_.data(), dataRuns_.size(), &pfFail);
    bool preflightOk = ringPreflightOk;
    if (preflightOk) {
        mhw_state::PreflightFailure statePf{};
        if (!mhw_state::PreflightValidateArenaHeaders(targetExtPreview.arenaHeaders, statePf) ||
            !mhw_state::PreflightValidateRenderOverlaysSEH(exeBase_, statePf)) {
            pfFail.kind  = statePf.kind;
            pfFail.slot  = statePf.slot;
            pfFail.base  = statePf.base;
            pfFail.bytes = statePf.bytes;
            preflightOk  = false;
        }
    }
    if (!preflightOk) {
        barrier.Release();
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] ERROR: Phase A VA Pre-Flight FAILED (kind=%s slot=0x%X base=0x%llX size=%zu); aborting restore BEFORE any destruction!",
                       pfFail.kind ? pfFail.kind : "unknown",
                       pfFail.slot,
                       static_cast<unsigned long long>(pfFail.base),
                       pfFail.bytes);
        }
        diag_.RecordEvent(keyframeFrame, "PreflightAbort(kind=%s slot=0x%X base=0x%llX sz=%zu)",
                          pfFail.kind ? pfFail.kind : "unknown",
                          pfFail.slot,
                          static_cast<unsigned long long>(pfFail.base),
                          pfFail.bytes);
        diag_.DisarmVehWindow();
        status_.store(TasRewindStatus::Failed, std::memory_order_release);
        emitFailure("PREFLIGHT_VA_UNMAPPED", true, true, gpuOk, false, nullptr, 0U, 0U);
        return false;
    }

    // ========================================================================
    //  PHASE B — ATOMIC COMMIT (All Phase A Pre-Conditions Verified!)
    // ========================================================================

    bool wwiseOk = false;
    auto fatalRestoreAbort = [&](const char* reason) noexcept -> bool {
        barrier.Release();
        diag_.DisarmVehWindow();
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] FATAL_RESTORE_ABORT (%s) during F%u->F%u(KF%u): disarming rewind & clearing ring.",
                       reason ? reason : "UNKNOWN", curFrame, targetFrame, keyframeFrame);
        }
        emitFailure(reason ? reason : "FATAL_RESTORE_ABORT", true, true, gpuOk, wwiseOk, nullptr, 0U, 0U);
        ClearAll(reason ? reason : "fatal_restore_abort");
        status_.store(TasRewindStatus::Failed, std::memory_order_release);
        if (outMemRestored) *outMemRestored = false;
        return false;
    };

    // B1: Pillar 2 Wwise Pre-Restore Drain & Diff (`T1 \ T0` unregister).
    //     Temporarily release `barrier` ONLY around AK::RenderAudio drain so AK Audio Thread can
    //     run `AK::FreeHook` in excluded `Slot 0x22` without blocking on `ScopedAllocBarrier`,
    //     while `ScopedRewindThreadGates` STILL holds UI/StreamLoop/Loader/WwiseQ1 parked!
    barrier.Release();
    std::vector<std::uint64_t> wwiseIdsT1;
    wwiseOk = mhw_state::PreRestoreWwiseDrainAndDiffSEH(
        exeBase_, targetExtPreview.wwiseGameObjIds, &gateCtrl_.WwiseParked(), wwiseIdsT1);

    // Re-acquire `ScopedBootRestoreBarrier` strictly BEFORE `RollbackToEpoch` & RAM writeback!
    if (!barrier.Acquire(api, mhw_state::kDefaultGateTimeoutMs)) {
        return fatalRestoreAbort("POST_WWISE_BARRIER_TIMEOUT");
    }

    // B2: Mechanism 3 Refcount-Conserving Epoch Rollback — STRICTLY INSIDE `ScopedBootRestoreBarrier`!
    if (api && api->RollbackToEpoch) {
        const bool rbClean = api->RollbackToEpoch(keyframeFrame);
        if (!rbClean) {
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] ERROR: RollbackToEpoch(KF=%u) returned false (overflow/unclean rollback)!",
                           keyframeFrame);
            }
            return fatalRestoreAbort("ROLLBACK_TO_EPOCH_FAILED");
        }
        (void)mhw_state::WaitRenderDestroyThreadIdleSEH(exeBase_, 5U);
    }

    // B3: Save Post-Rollback Live Render/Resource Spans + Live OS CRITICAL_SECTIONs + Excluded Allocator Headers
    std::uintptr_t                 liveCD3DPtr = 0U;
    std::uintptr_t                 liveResPtr  = 0U;
    mhw_state::SMhRenderLiveSpans  liveRender{};
    mhw_state::SPrimitiveLiveSpans livePrim{};
    static mhw_state::SavedCritSecs s_liveCritSecs{};
    std::vector<std::uintptr_t> snapAllocPtrs;
    snapAllocPtrs.reserve(targetExtPreview.arenaHeaders.size());
    for (const auto& h : targetExtPreview.arenaHeaders) {
        if (mhw_state::IsValidUserPtr(h.allocPtr)) snapAllocPtrs.push_back(h.allocPtr);
    }
    mhw_state::SaveRenderSpansSEH(exeBase_, overlayCD3DRender_.Data(), liveCD3DPtr, liveRender, livePrim,
                                  overlaySMhResTail_.Data(), liveResPtr);
    mhw_state::SaveLiveCritSecsSEH(exeBase_, snapAllocPtrs.data(),
                                   static_cast<std::uint32_t>(snapAllocPtrs.size()), s_liveCritSecs);

    // B4: Poll post-newest dirty pages & apply Mirror/Reverse-Delta (or Savestate Slot) to live RAM
    RefreshBootStatus();
    const std::uint64_t preRestoreChunkGen = cachedBootStatus_.chunkGeneration;
    const std::uint32_t minProtBefore      = ring_.MinProtectedFrame();
    TasRewindExternalState restoredExt{};
    bool          memOk               = false;
    std::uint32_t writeFailedPages    = 0U;
    std::uint32_t firstFailedSlot     = 0U;
    std::uintptr_t firstFailedBase    = 0U;
    std::size_t   firstFailedBytes    = 0U;
    std::uint32_t verifyRepairedPages = 0U;
    std::uint32_t verifyFirstSlot     = 0U;
    std::uintptr_t verifyFirstBase    = 0U;
    std::uint32_t stepsWalked         = 0U;
    std::uint32_t pagesWrittenBack    = 0U;
    bool          postDirtyValid      = false;
    std::uint32_t postDirtyCnt        = 0U;
    if (isSlotLoad) {
        memOk = ring_.LoadSlot(slotIdx, exeBase_ + mhw_state::kRvaDataBssStart,
                               dataRuns_.data(), dataRuns_.size(),
                               restoredExt, outRestoredFrame, nullptr);
    } else {
        if (dirtyWatchLost_) {
            if (api && api->PollDirtyPages) {
                (void)api->PollDirtyPages(nullptr, 0U, true);
            }
            postDirtyValid = false;
        } else if (api && api->PollDirtyPages && !dirtyPageScratch_.empty()) {
            const std::uint32_t got = api->PollDirtyPages(
                dirtyPageScratch_.data(), static_cast<std::uint32_t>(dirtyPageScratch_.size()), true);
            if (got != 0xFFFFFFFFU) {
                postDirtyCnt   = got;
                postDirtyValid = true;
            }
        }
        const TasRewindRestoreResult rr = ring_.RestoreKeyframe(
            keyframeFrame,
            dirtyPageScratch_.data(), postDirtyCnt, postDirtyValid,
            exeBase_ + mhw_state::kRvaDataBssStart,
            dataRuns_.data(), dataRuns_.size(),
            restoredExt,
            cfg.diagScan);
        memOk               = rr.ok && (rr.writeFailedPages == 0U);
        outRestoredFrame    = rr.restoredFrame;
        writeFailedPages    = rr.writeFailedPages;
        firstFailedSlot     = rr.firstFailedSlot;
        firstFailedBase     = rr.firstFailedBase;
        firstFailedBytes    = rr.firstFailedBytes;
        verifyRepairedPages = rr.verifyRepairedPages;
        verifyFirstSlot     = rr.verifyFirstSlot;
        verifyFirstBase     = rr.verifyFirstBase;
        stepsWalked         = rr.stepsWalked;
        pagesWrittenBack    = rr.pagesWrittenBack;
    }

    if (!memOk || writeFailedPages > 0U) {
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] ERROR: Mirror writeback FAILED F%u->F%u (memOk=%d failPages=%u firstSlot=0x%X firstBase=0x%llX firstSz=%zu)!",
                       curFrame, keyframeFrame, memOk ? 1 : 0, writeFailedPages, firstFailedSlot,
                       static_cast<unsigned long long>(firstFailedBase), firstFailedBytes);
        }
        return fatalRestoreAbort("MEMORY_RESTORE_FAILED");
    }

    // B5: Re-stamp snapshotted sim allocator headers — CHECK EVERY `SafeMemcpySEH` return value!
    std::uint32_t  failedHdrSlot = 0U;
    std::uintptr_t failedHdrPtr  = 0U;
    std::size_t    failedHdrSz   = 0U;
    if (!mhw_state::RestoreArenaHeadersSEH(restoredExt.arenaHeaders, &failedHdrSlot, &failedHdrPtr, &failedHdrSz)) {
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] ERROR: arenaHeader SafeMemcpySEH failed (slot=0x%X ptr=0x%llX sz=%zu)!",
                       failedHdrSlot, static_cast<unsigned long long>(failedHdrPtr), failedHdrSz);
        }
        return fatalRestoreAbort("ARENA_HEADER_RESTORE_FAILED");
    }

    // Reset MEM_WRITE_WATCH right after Mirror(T0) + arenaHeaders writeback and STRICTLY BEFORE
    // live overlays (`RestoreRenderSpansSEH` + `RestoreLiveCritSecsSEH`), so any live T1 values
    // intentionally written back into watched sim pages remain dirty in hardware write-watch.
    if (api && api->PollDirtyPages) {
        (void)api->PollDirtyPages(nullptr, 0U, true);
    }

    // Re-stamp Live Render/Resource Overlays + Live OS CRITICAL_SECTIONs — CHECK ALL return values!
    const bool renderSpanOk = mhw_state::RestoreRenderSpansSEH(overlayCD3DRender_.Data(), liveCD3DPtr, liveRender, livePrim,
                                                               overlaySMhResTail_.Data(), liveResPtr);
    const bool critSecOk    = mhw_state::RestoreLiveCritSecsSEH(s_liveCritSecs);
    if (!renderSpanOk || !critSecOk) {
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] ERROR: Overlay restore failed (renderSpanOk=%d critSecOk=%d)!",
                       renderSpanOk ? 1 : 0, critSecOk ? 1 : 0);
        }
        return fatalRestoreAbort("OVERLAY_RESTORE_FAILED");
    }

    // Pillar A (S2): Invalidate any Savestate Slots with `frame > outRestoredFrame`
    const std::uint32_t invalidatedSlots = ring_.InvalidateSlotsAfter(outRestoredFrame);
    if (invalidatedSlots > 0U && host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] Rewind restore @ F%u invalidated %u savestate slot(s) with frame > F%u.",
                   outRestoredFrame, invalidatedSlots, outRestoredFrame);
    }

    dirtyWatchLost_ = false;
    if (api && api->OnFrameAdvance) {
        api->OnFrameAdvance(outRestoredFrame + 1U);
    }
    RefreshBootStatus();
    lastChunkGen_ = cachedBootStatus_.chunkGeneration;
    SyncRingQueryCache();

    // Enumerate excluded regions dynamically (NO 8192U cap! S1)
    std::vector<MhwTasBootRegion> exclRegs;
    if (api && api->EnumExcludedRegions) {
        mhw_state::EnumBootRegionsDynamic(api->EnumExcludedRegions, exclRegs);
    }

    // Phase 6: Optional Mechanism 4B Dangling-Pointer Scanner (while barrier & thread gates are STILL held!)
    if (cfg.diagScan) {
        std::vector<TasRewindLiveChunkDesc> simSpans;
        ring_.GetMirrorChunkSpans(simSpans);
        std::vector<RewindDanglingPtrHit> hits;
        std::uint32_t critCnt = 0U, warnCnt = 0U;
        diag_.RunDanglingPointerScanSEH(simSpans.data(), simSpans.size(),
                                        exclRegs.data(), exclRegs.size(),
                                        hits, critCnt, warnCnt);
        if (critCnt > 0U) {
            emitFailure("DANGLING_POINTER_SCAN_CRITICAL_HITS",
                        true, true, gpuOk, wwiseOk, &hits, critCnt, warnCnt);
        }
    }

    // B6: Release `ScopedBootRestoreBarrier` BEFORE boot epoch eviction, post-restore DX11
    //     drawlist neutralization, GPU temporal history resets, and Phase 7 Wwise RenderAudio!
    barrier.Release();

    // P2: Propagate boot epoch eviction whenever Phase B raised `MinProtectedFrame()`
    if (ring_.MinProtectedFrame() != minProtBefore) {
        PropagateBootEpochEviction();
        RefreshBootStatus();
    }

    // Post-restore stale DX11 drawlist neutralization + native GPU temporal history resets + Font/SDF atlas re-arm.
    const DrawNeutralizeStats staleDrawSt = mhw_state::NeutralizeStaleDx11DrawListSEH(
        exeBase_, exeEnd_, exclRegs.data(), exclRegs.size());
    mhw_state::ArmGpuTemporalHistoryResetsSEH(exeBase_);
    mhw_state::RearmGuiTextureAtlasesSEH(exeBase_);
    mhw_state::RearmGuiDynamicVertexDirtyFlagsSEH(exeBase_);

    if (host_ && host_->Log && (cfg.diagScan || verifyRepairedPages > 0U)) {
        host_->Log(selfId_,
                   "[tas] Rewind restore F%u->F%u(KF%u): postDirty=%d(%u) steps=%u wrPages=%u fail=0 repaired=%u(slot=0x%02X@0x%llX) staleNop=%u/%u gen=%llu/%llu",
                   curFrame, targetFrame, outRestoredFrame,
                   postDirtyValid ? 1 : 0, postDirtyCnt, stepsWalked, pagesWrittenBack,
                   verifyRepairedPages, verifyFirstSlot,
                   static_cast<unsigned long long>(verifyFirstBase),
                   staleDrawSt.neutralizedToNop, staleDrawSt.visited,
                   static_cast<unsigned long long>(lastChunkGen_),
                   static_cast<unsigned long long>(preRestoreChunkGen));
    }

    // Phase 7: Pillar 2 Wwise Post-Restore Diff (`T0 \ T1` re-register)
    mhw_state::PostRestoreWwiseResyncSEH(exeBase_, restoredExt.wwiseGameObjIds, wwiseIdsT1, &gateCtrl_.WwiseParked());

    // Phase 8: External Sync (MIRA RNG + mhw.thk + mhw.crit + mhw.world baseline + TasEngine playback state)
    std::string extErr;
    const bool extOk = RestoreExternalBlobs(restoredExt, &extErr);
    if (host_) {
        (void)MhwWorld_TrySyncBaseline(host_);
    }
    if (restoredExt.hasTasPlayback) {
        outRestoredPlayback = restoredExt.tasPlayback;
    }
    if (outMemRestored) {
        *outMemRestored = true;
    }

    ::QueryPerformanceCounter(&tEnd);
    const double elapsedMs = QpcElapsedMs(tStart, tEnd, freq);
    lastRestoreMs_.store(static_cast<std::uint32_t>(elapsedMs + 0.5), std::memory_order_release);

    if (!extOk) {
        status_.store(TasRewindStatus::Failed, std::memory_order_release);
        emitFailure(extErr.empty() ? "EXTERNAL_SYNC_FAILED" : extErr.c_str(),
                    true, true, gpuOk, wwiseOk, nullptr, 0U, 0U);
        return false;
    }

    diag_.RecordEvent(outRestoredFrame, "%s(F%u->F%u in %.1fms gpu=%d ww=%d)",
                      isSlotLoad ? "LoadSlot" : "RestoreKF",
                      curFrame, outRestoredFrame, elapsedMs, gpuOk ? 1 : 0, wwiseOk ? 1 : 0);
    status_.store(TasRewindStatus::Ready, std::memory_order_release);
    return true;
}

// ============================================================================
//  Status & SHM v3 Export
// ============================================================================

bool TasRewindEngine::IsReady() const noexcept {
    RefreshBootStatus();
    const TasRewindConfig cfg = GetConfig();
    return cfg.enabled && bootPresent_.load(std::memory_order_acquire) && !isD3D12_.load(std::memory_order_acquire);
}

bool TasRewindEngine::IsBootPresent() const noexcept {
    return bootPresent_.load(std::memory_order_acquire);
}

bool TasRewindEngine::IsD3D12() const noexcept {
    return isD3D12_.load(std::memory_order_acquire);
}

std::uint32_t TasRewindEngine::OldestFrame() const noexcept {
    std::lock_guard<std::mutex> lk(pendingMx_);
    if (pendingClearAll_) return kTasRewindSlotEmpty;
    for (std::uint32_t f : cachedKfFrames_) {
        if (hasPendingInvalidate_ && f > pendingInvalidateFrame_) break;
        return f;
    }
    return kTasRewindSlotEmpty;
}

std::uint32_t TasRewindEngine::NewestFrame() const noexcept {
    std::lock_guard<std::mutex> lk(pendingMx_);
    if (pendingClearAll_) return kTasRewindSlotEmpty;
    std::uint32_t newest = kTasRewindSlotEmpty;
    for (std::uint32_t f : cachedKfFrames_) {
        if (hasPendingInvalidate_ && f > pendingInvalidateFrame_) break;
        newest = f;
    }
    return newest;
}

std::uint32_t TasRewindEngine::KeyframeCount() const noexcept {
    std::lock_guard<std::mutex> lk(pendingMx_);
    if (pendingClearAll_) return 0U;
    std::uint32_t cnt = 0U;
    for (std::uint32_t f : cachedKfFrames_) {
        if (hasPendingInvalidate_ && f > pendingInvalidateFrame_) break;
        ++cnt;
    }
    return cnt;
}

bool TasRewindEngine::IsSlotValidSnapshot(std::uint32_t slotIdx) const noexcept {
    if (slotIdx >= kTasRewindSlotCount) return false;
    std::lock_guard<std::mutex> lk(pendingMx_);
    if (pendingClearAll_) return false;
    const std::uint32_t sf = cachedRingStats_.slotFrames[slotIdx];
    if (sf == kTasRewindSlotEmpty) return false;
    if (hasPendingInvalidate_ && sf > pendingInvalidateFrame_) return false;
    return true;
}

std::uint32_t TasRewindEngine::GetSlotFrameSnapshot(std::uint32_t slotIdx) const noexcept {
    if (slotIdx >= kTasRewindSlotCount) return kTasRewindSlotEmpty;
    std::lock_guard<std::mutex> lk(pendingMx_);
    if (pendingClearAll_) return kTasRewindSlotEmpty;
    const std::uint32_t sf = cachedRingStats_.slotFrames[slotIdx];
    if (sf == kTasRewindSlotEmpty) return kTasRewindSlotEmpty;
    if (hasPendingInvalidate_ && sf > pendingInvalidateFrame_) return kTasRewindSlotEmpty;
    return sf;
}

void TasRewindEngine::FillShmInfo(TasShmRewindInfo& outInfo, std::uint32_t& ioShmFlags) const noexcept {
    RefreshBootStatus();
    outInfo = TasShmRewindInfo{};

    TasRewindConfig    cfg{};
    TasRewindRingStats rs{};
    {
        std::lock_guard<std::mutex> lk(pendingMx_);
        cfg = cfg_;
        if (!pendingClearAll_) {
            rs = cachedRingStats_;
            if (hasPendingInvalidate_) {
                std::uint32_t oldest = kTasRewindSlotEmpty;
                std::uint32_t newest = kTasRewindSlotEmpty;
                std::uint32_t cnt    = 0U;
                for (std::uint32_t f : cachedKfFrames_) {
                    if (f > pendingInvalidateFrame_) break;
                    if (cnt == 0U) oldest = f;
                    newest = f;
                    ++cnt;
                }
                rs.keyframeCount = cnt;
                rs.oldestFrame   = oldest;
                rs.newestFrame   = newest;
                for (std::size_t i = 0U; i < kTasRewindSlotCount; ++i) {
                    if (rs.slotFrames[i] != kTasRewindSlotEmpty && rs.slotFrames[i] > pendingInvalidateFrame_) {
                        rs.slotFrames[i] = kTasRewindSlotEmpty;
                    }
                }
            }
        }
    }

    const bool bootOk = bootPresent_.load(std::memory_order_acquire);
    const bool dx12   = isD3D12_.load(std::memory_order_acquire);
    const bool ready  = cfg.enabled && bootOk && !dx12;
    const bool catchup = catchupActive_.load(std::memory_order_acquire);

    TasRewindStatus st = status_.load(std::memory_order_acquire);
    if (!cfg.enabled) {
        st = TasRewindStatus::Disabled;
    } else if (dx12) {
        st = TasRewindStatus::Dx12Unsupported;
    } else if (!bootOk) {
        st = TasRewindStatus::NoBootDll;
    } else if (catchup) {
        st = TasRewindStatus::CatchingUp;
    } else if (st == TasRewindStatus::Disabled || st == TasRewindStatus::NoBootDll || st == TasRewindStatus::Dx12Unsupported) {
        st = TasRewindStatus::Ready;
    }

    outInfo.status            = static_cast<std::uint8_t>(st);
    outInfo.bootPresent       = bootOk ? 1U : 0U;
    outInfo.isD3D12           = dx12 ? 1U : 0U;
    outInfo.keyframeCount     = (rs.keyframeCount > 255U) ? 255U : static_cast<std::uint8_t>(rs.keyframeCount);
    outInfo.ringOldestFrame   = rs.oldestFrame;
    outInfo.ringNewestFrame   = rs.newestFrame;
    outInfo.keyframeIntervalF = cfg.keyframeIntervalF;
    outInfo.budgetMb          = cfg.ramBudgetMb;
    outInfo.usedMb            = static_cast<std::uint32_t>(rs.totalUsedBytes / (1024ULL * 1024ULL));
    outInfo.lastRestoreMs     = lastRestoreMs_.load(std::memory_order_acquire);
    outInfo.failCount         = diag_.FailCount();
    for (std::size_t i = 0U; i < kTasRewindSlotCount; ++i) {
        outInfo.slotFrames[i] = rs.slotFrames[i];
    }
    outInfo.enabled  = cfg.enabled ? 1U : 0U;
    outInfo.diagScan = cfg.diagScan ? 1U : 0U;
    outInfo.pad[0]   = 0U;
    outInfo.pad[1]   = 0U;
    diag_.CopyLastFailLog(outInfo.lastFailLog);

    if (ready)                                                  ioShmFlags |= kShmFlagRewindReady;
    if (catchup)                                                ioShmFlags |= kShmFlagRewindCatchup;
    if (warnLegacyRngPlugin_.load(std::memory_order_acquire))   ioShmFlags |= kShmFlagRewindWarnLegacy;
}

} // namespace tas
