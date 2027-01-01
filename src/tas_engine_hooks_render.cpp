#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

namespace engine_detail {
thread_local std::uint32_t  g_guiObjEffectDrawDepth   = 0U;

} // namespace engine_detail

void __fastcall TasEngine::Hook_DispatchRenderWorkers(std::uintptr_t sMhRender) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookDispatchRenderWorkers];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<DispatchRenderWorkersFn>();
    if (!orig) return;

#if TAS_DEV_TOOLS
    struct ProfDispatchScope {
        TasEngine&    s;
        bool          on;
        bool          isMain;
        std::uint64_t t0;
        explicit ProfDispatchScope(TasEngine& e) noexcept
            : s(e), on(e.prof_.enabled.load(std::memory_order_relaxed)), isMain(false), t0(0ULL) {
            if (on) {
                isMain = s.ProfOnMainThread();
                if (!isMain) s.prof_.renderThreadActive.store(true, std::memory_order_relaxed);
                t0 = ProfNow();
            }
        }
        ~ProfDispatchScope() noexcept {
            if (!on) return;
            const std::uint64_t dt = ProfNow() - t0;
            if (isMain) {
                s.prof_.extras.dispatchMainTicks += dt;
                ++s.prof_.extras.dispatchMainCalls;
            } else {
                s.prof_.renderThreadActive.store(false, std::memory_order_relaxed);
                s.prof_.renderDispTicks.fetch_add(dt, std::memory_order_relaxed);
                s.prof_.renderDispCalls.fetch_add(1ULL, std::memory_order_relaxed);
            }
        }
    } profDispatch(self);
#endif

    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        IsUserPtr(sMhRender)) {
        std::uint32_t curParity = 0U;
        bool parallel = true;
        bool isD3D12  = false;
        if (ReadRenderDispatchMetaSEH(self.exeBase_, self.exeEnd_, sMhRender,
                                      curParity, parallel, isD3D12) &&
            self.renderSkipCtrl_.ConsumeDispatchSkip(curParity, parallel)) {
            const std::uint32_t readParity = RenderSkipController::ComputeReadParity(curParity, parallel);
            DrawNeutralizeStats stats{};
            (void)NeutralizeRenderDrawListsSEH(sMhRender, readParity, isD3D12, &self.preserveComputeKeys_, stats);
        }
    }

    // ALWAYS forward to orig(sMhRender): DX12 workers/barriers/cmdList closes, DX11 executor,
    // System_CopyToBackBuffer (sortKey == 0x8FFFFFFF), and SPL/ImGui run 100% vanilla.
    orig(sMhRender);
}

// ---- Hooks #9..#14: Deterministic Scope-MT Fast-Forward Wrappers ----

namespace {
struct ScopedRewindSideArena {
    const TasRewindEngine& rw;
    explicit ScopedRewindSideArena(const TasRewindEngine& r) noexcept : rw(r) { rw.EnterSideArena(); }
    ~ScopedRewindSideArena() noexcept { rw.LeaveSideArena(); }
};

// Pillar 2 Invariant 1 (#427): NEVER skip CPU frontend mesh/CB/emitter hooks when `cDraw`
// is recording `drawPass == 0` (PrecomputeEnvironmentBRDF, uSpecularProbe 6-face cubemap,
// mTextureStream, SnowShoveler, Effect_RenderTerget, etc.). Fails safe (returns true -> pass through)
// on invalid pointer or SEH fault. Verified against `cDraw::setDrawPass @ 0x1423CDF70`:
// `(*(const uint32_t*)(cDraw + 0x154) & 0x1F) == drawPass`.
bool IsDrawPassZeroSEH(std::uintptr_t cDraw) noexcept {
    if (!IsUserPtr(cDraw)) return true;
    __try {
        return ((*reinterpret_cast<const volatile std::uint32_t*>(cDraw + 0x154U)) & 0x1FU) == 0U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return true;
    }
}

// `cEffectEmitter::drawSubA/B` (`0x14262DFE0`/`0x14262E8B0`) calls `0x1426321C0` internally,
// which switches `cDraw` into `drawPass == 0` (`Effect_RenderTerget`) whenever
// `((*(const uint32_t*)(emitter + 0x240) >> 27) & 0xF) == 5U`! Check BOTH `cDraw + 0x154`
// AND `emitter + 0x240` so `Effect_RenderTerget` bakes are never skipped!
bool IsEffEmitterDrawPassZeroSEH(std::uintptr_t cDraw, std::uintptr_t emitter) noexcept {
    if (IsDrawPassZeroSEH(cDraw)) return true;
    if (!IsUserPtr(emitter)) return true;
    __try {
        const std::uint32_t flags = *reinterpret_cast<const volatile std::uint32_t*>(emitter + 0x240U);
        return ((flags >> 27U) & 0xFU) == 5U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return true;
    }
}

bool ReadFreeCamViewportSeedSEH(std::uintptr_t exeBase,
                                std::uintptr_t exeEnd,
                                std::uintptr_t cachedMhMain,
                                std::uintptr_t& outSCamPtr,
                                TasFreeCamSeedPose& outSeed,
                                float outOrigPrevView[16],
                                float& outOrigInterpRate) noexcept {
    outSCamPtr        = 0U;
    outSeed           = TasFreeCamSeedPose{};
    outOrigInterpRate = 0.0f;
    if (outOrigPrevView) std::memset(outOrigPrevView, 0, sizeof(float) * 16U);
    if (!exeBase || exeEnd <= exeBase) return false;

    const std::uintptr_t pl = FindMainPlayerSEH(exeBase, exeEnd);
    if (!IsUserPtr(pl)) return false;
    const std::uintptr_t activeCam = FindActiveCameraSEH(exeBase, exeEnd);

    __try {
        std::uintptr_t sCam = 0U;
        if ((exeBase + addr::kRvaSCameraPtr + sizeof(std::uintptr_t)) <= exeEnd) {
            sCam = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSCameraPtr);
        }
        if (!IsUserPtr(sCam)) {
            std::uintptr_t mhMain = cachedMhMain;
            if (!IsUserPtr(mhMain) && (exeBase + addr::kRvaSMhMainPtr + sizeof(std::uintptr_t)) <= exeEnd) {
                mhMain = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhMainPtr);
            }
            if (IsUserPtr(mhMain)) {
                sCam = *reinterpret_cast<const std::uintptr_t*>(mhMain + addr::kOffMhMainCamera);
            }
        }
        if (!IsUserPtr(sCam)) return false;

        // Validate Viewport[0] is the primary visible main-world viewport (not sub-scene / title / off)
        if (*reinterpret_cast<const std::uint8_t*>(sCam + addr::kOffVpVisible) == 0U) return false;
        if (*reinterpret_cast<const std::uintptr_t*>(sCam + addr::kOffVpSubScenePtr) != 0U) return false;
        if (*reinterpret_cast<const std::uint8_t*>(sCam + addr::kOffVpDisplay) != 0U) return false;

        const std::uintptr_t vpCam = *reinterpret_cast<const std::uintptr_t*>(sCam + addr::kOffVpCameraPtr);
        if (!IsUserPtr(vpCam)) return false;
        if (activeCam != 0U && vpCam != activeCam) return false;

        const auto* pEye    = reinterpret_cast<const float*>(vpCam + addr::kOffCamEyePos);
        const auto* pLookAt = reinterpret_cast<const float*>(vpCam + addr::kOffCamLookAtPos);
        const auto* pPlPos  = reinterpret_cast<const float*>(pl + addr::kOffModelPosition);
        const auto* pView   = reinterpret_cast<const float*>(sCam + addr::kOffVpViewMat);
        const auto* pPrev   = reinterpret_cast<const float*>(sCam + addr::kOffVpPrevViewMat);
        const float interp  = *reinterpret_cast<const float*>(sCam + addr::kOffSCameraInterpRate);
        if (!std::isfinite(interp)) return false;

        for (int i = 0; i < 3; ++i) {
            if (!std::isfinite(pEye[i]) || !std::isfinite(pLookAt[i]) || !std::isfinite(pPlPos[i])) {
                return false;
            }
            outSeed.camEye[i]    = pEye[i];
            outSeed.camLookAt[i] = pLookAt[i];
            outSeed.plPos[i]     = pPlPos[i];
        }
        for (int i = 0; i < 16; ++i) {
            if (!std::isfinite(pView[i]) || !std::isfinite(pPrev[i])) {
                return false;
            }
            outSeed.origViewMat[i] = pView[i];
            if (outOrigPrevView) outOrigPrevView[i] = pPrev[i];
        }
        outSeed.camPtr    = vpCam;
        outSeed.plPtr     = pl;
        outSCamPtr        = sCam;
        outOrigInterpRate = interp;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outSCamPtr = 0U;
        return false;
    }
}

bool WriteViewport0OverrideSEH(std::uintptr_t sCam,
                               const float viewMat[16],
                               const float prevViewMat[16],
                               float interpRate) noexcept {
    if (!IsUserPtr(sCam) || !viewMat || !prevViewMat) return false;
    __try {
        *reinterpret_cast<volatile float*>(sCam + addr::kOffSCameraInterpRate) = interpRate;
        auto* dstView = reinterpret_cast<float*>(sCam + addr::kOffVpViewMat);
        auto* dstPrev = reinterpret_cast<float*>(sCam + addr::kOffVpPrevViewMat);
        std::memcpy(dstView, viewMat, sizeof(float) * 16U);
        std::memcpy(dstPrev, prevViewMat, sizeof(float) * 16U);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::uintptr_t ResolveSMhUnitPtrUnsafe(std::uintptr_t exeBase,
                                       std::uintptr_t exeEnd,
                                       std::uintptr_t cachedMhMain) noexcept {
    std::uintptr_t sUnit = 0U;
    if (exeBase && (exeBase + addr::kRvaSMhUnitPtr + sizeof(std::uintptr_t)) <= exeEnd) {
        sUnit = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhUnitPtr);
    }
    if (!IsUserPtr(sUnit) && IsUserPtr(cachedMhMain)) {
        sUnit = *reinterpret_cast<const std::uintptr_t*>(cachedMhMain + addr::kOffMhMainUnit);
    }
    return IsUserPtr(sUnit) ? sUnit : 0U;
}

template <typename EntryT>
bool SnapshotAllMoveLineDrawnMasksSEH(std::uintptr_t exeBase,
                                      std::uintptr_t exeEnd,
                                      std::uintptr_t cachedMhMain,
                                      EntryT* outEntries,
                                      std::size_t maxEntries,
                                      std::size_t& outCount,
                                      bool& outOverflow) noexcept {
    outCount    = 0U;
    outOverflow = false;
    if (!outEntries || maxEntries == 0U) return false;
    __try {
        const std::uintptr_t sUnit = ResolveSMhUnitPtrUnsafe(exeBase, exeEnd, cachedMhMain);
        if (!sUnit) return true; // No unit system active yet -> 0 entries, non-fatal

        std::uint32_t lineCount = *reinterpret_cast<const std::uint32_t*>(sUnit + addr::kOffUnitMoveLineCount);
        if (lineCount == 0U || lineCount > 64U) lineCount = 64U;

        std::size_t cnt = 0U;
        for (std::uint32_t line = 0U; line < lineCount; ++line) {
            const std::uintptr_t head = *reinterpret_cast<const std::uintptr_t*>(
                sUnit + addr::kOffUnitMoveLineHead + static_cast<std::size_t>(line) * addr::kUnitMoveLineStride);
            std::uintptr_t cur = head;
            for (std::uint32_t step = 0U; step < 8192U && cur != 0U && IsUserPtr(cur); ++step) {
                if (cnt >= maxEntries) {
                    outCount    = cnt;
                    outOverflow = true;
                    return false;
                }
                outEntries[cnt].unit   = cur;
                outEntries[cnt].mask54 = *reinterpret_cast<const std::uint32_t*>(cur + addr::kOffUnitDrawnPassMask);
                outEntries[cnt].pad0   = 0U;
                ++cnt;
                const std::uintptr_t next = *reinterpret_cast<const std::uintptr_t*>(cur + addr::kOffUnitNext);
                if (next == head) break;
                cur = next;
            }
        }
        outCount = cnt;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outCount = 0U;
        return false;
    }
}

template <typename EntryT>
void RestoreMoveLineDrawnMasksValidatedSEH(std::uintptr_t exeBase,
                                           std::uintptr_t exeEnd,
                                           std::uintptr_t cachedMhMain,
                                           const EntryT* entries,
                                           std::size_t entryCount) noexcept {
    if (!entries || entryCount == 0U) return;
    __try {
        const std::uintptr_t sUnit = ResolveSMhUnitPtrUnsafe(exeBase, exeEnd, cachedMhMain);
        if (!sUnit) return;

        std::uint32_t lineCount = *reinterpret_cast<const std::uint32_t*>(sUnit + addr::kOffUnitMoveLineCount);
        if (lineCount == 0U || lineCount > 64U) lineCount = 64U;

        std::size_t cursor = 0U;
        for (std::uint32_t line = 0U; line < lineCount; ++line) {
            const std::uintptr_t head = *reinterpret_cast<const std::uintptr_t*>(
                sUnit + addr::kOffUnitMoveLineHead + static_cast<std::size_t>(line) * addr::kUnitMoveLineStride);
            std::uintptr_t cur = head;
            for (std::uint32_t step = 0U; step < 8192U && cur != 0U && IsUserPtr(cur); ++step) {
                if (cursor < entryCount && entries[cursor].unit == cur) {
                    *reinterpret_cast<volatile std::uint32_t*>(cur + addr::kOffUnitDrawnPassMask) =
                        entries[cursor].mask54;
                    ++cursor;
                } else {
                    for (std::size_t probe = 0U; probe < entryCount; ++probe) {
                        const std::size_t idx = (cursor + probe) % entryCount;
                        if (entries[idx].unit == cur) {
                            *reinterpret_cast<volatile std::uint32_t*>(cur + addr::kOffUnitDrawnPassMask) =
                                entries[idx].mask54;
                            cursor = (idx + 1U) % entryCount;
                            break;
                        }
                    }
                }
                const std::uintptr_t next = *reinterpret_cast<const std::uintptr_t*>(cur + addr::kOffUnitNext);
                if (next == head) break;
                cur = next;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}
} // namespace

namespace engine_detail {

void ArmRenderSceneCameraCutSEH(std::uintptr_t sMhRender) noexcept {
    if (!IsUserPtr(sMhRender)) return;
    __try {
        const std::uintptr_t cRenderScene =
            *reinterpret_cast<const std::uintptr_t*>(sMhRender + addr::kOffRenderScenePtr);
        if (IsUserPtr(cRenderScene)) {
            *reinterpret_cast<volatile std::uint8_t*>(cRenderScene + addr::kOffRenderSceneHistReset) = 1U;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ArmRenderSceneCameraCutViaExeSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    if (!exeBase || (exeBase + addr::kRvaSMhRenderPtr + sizeof(std::uintptr_t)) > exeEnd) return;
    __try {
        const std::uintptr_t sMhRender =
            *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhRenderPtr);
        if (IsUserPtr(sMhRender)) {
            ArmRenderSceneCameraCutSEH(sMhRender);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

} // namespace engine_detail

bool TasEngine::IsFreeCamCaptureEligible(EngineMode curMode) const noexcept {
    if (!initialized_.load(std::memory_order_acquire) ||
        shuttingDown_.load(std::memory_order_acquire) ||
        !freeCamEnabled_.load(std::memory_order_relaxed)) {
        return false;
    }
    if (turboActive_.load(std::memory_order_acquire) ||
        renderSkipActive_.load(std::memory_order_acquire) ||
        rewindCatchupActive_ ||
        GetRestartStage() != RestartStage::None ||
        restartInProgress_.load(std::memory_order_acquire) ||
        verify10Active_.load(std::memory_order_acquire) ||
        isMultiplayerQuestLive_.load(std::memory_order_acquire)) {
        return false;
    }
    if (curMode == EngineMode::Playing) {
        return !freeCamPauseOnly_.load(std::memory_order_acquire);
    }
    if (curMode == EngineMode::Paused) {
        return !pausedFromRecording_.load(std::memory_order_acquire);
    }
    return false;
}

bool TasEngine::DoesUiOwnFreeCamInput(bool padOverlayLocked) const noexcept {
    if (padOverlayLocked) return true;
    if (overlayUi_.IsCapturingOrPanelOpen()) return true;
    std::uint8_t guiBlk = 0U;
    if (ReadGuiOverlayBlockSEH(exeBase_, exeEnd_, guiBlk) && guiBlk != 0U) {
        return true;
    }
    return false;
}

void TasEngine::SyncFreeCamMouseDiscardGateOnMainThread(EngineMode curMode,
                                                        bool padOverlayLocked) noexcept {
    const bool allowNow =
        IsFreeCamCaptureEligible(curMode) && !DoesUiOwnFreeCamInput(padOverlayLocked);
    if (freeCamAllowLiveMouseDelta_ && !allowNow) {
        ArmMouseDiscardDeltaOnceSEH(exeBase_);
    }
    freeCamAllowLiveMouseDelta_ = allowNow;
}

void TasEngine::ApplyFreeCamConfigOnMainThread(const TasFreeCamConfig& cfg,
                                               bool resetNow) noexcept {
    const TasFreeCamConfig clean = SanitizeFreeCamConfig(cfg);
    freeCamEnabled_.store(clean.enabled, std::memory_order_release);
    freeCamPauseOnly_.store(clean.pauseOnly, std::memory_order_release);
    freeCamInvertY_.store(clean.invertY, std::memory_order_release);
    freeCamMouseSens_.store(clean.mouseSens, std::memory_order_release);
    freeCamStickSens_.store(clean.stickSens, std::memory_order_release);
    freeCamZoomStep_.store(clean.zoomStep, std::memory_order_release);

    const bool wasDetached = freeCam_.IsDetached();
    freeCam_.SetConfig(clean);
    if (resetNow) {
        freeCam_.Invalidate(/*emitCutIfDetached=*/true);
    }
    const bool nowDetached = freeCam_.IsDetached();
    freeCamDetachedAtomic_.store(nowDetached, std::memory_order_release);
    if (wasDetached && !nowDetached) {
        ArmRenderSceneCameraCutViaExeSEH(exeBase_, exeEnd_);
    }
    const EngineMode curMode = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    SyncFreeCamMouseDiscardGateOnMainThread(curMode, false);
    shmDirty_.store(true, std::memory_order_release);
}

void TasEngine::ResetFreeCamTransientOnMainThread(bool clearSimTaint,
                                                  bool emitCameraCut) noexcept {
    const bool wasDetached = freeCam_.IsDetached();
    freeCam_.Invalidate(/*emitCutIfDetached=*/false);
    freeCamDetachedAtomic_.store(false, std::memory_order_release);
    lastFreeCamRenderQpc_   = 0ULL;
    freeCamLastPadUiOwned_  = false;
    if (freeCamAllowLiveMouseDelta_) {
        ArmMouseDiscardDeltaOnceSEH(exeBase_);
        freeCamAllowLiveMouseDelta_ = false;
    }
    if (emitCameraCut && wasDetached) {
        ArmRenderSceneCameraCutViaExeSEH(exeBase_, exeEnd_);
    }
    if (clearSimTaint) {
        freeCamSimTainted_.store(false, std::memory_order_release);
    }
    shmDirty_.store(true, std::memory_order_release);
}

void __fastcall TasEngine::Hook_SMhRenderMove(std::uintptr_t sMhRender) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookSMhRenderMove];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<SMhRenderMoveFn>();
    if (!orig) return;

    // Do NOT wrap `sMhRender::move` in `ScopedRewindSideArena`: `sMhRender::move` invokes
    // `sMhGUI::draw -> cGUIObjEffect -> uMhEffect::move`, which constructs/destroys sim
    // `nEffect::EmitterInstance` (Slot 0x1A), `nPrim::Material` (Slot 0x0C), `Slot 0x01`
    // objects, and `cResource`/`nDraw` refcounts that MUST remain tracked for rewind.
    // `sMhRender`'s own command buffers, `cD3DRender`, and `RenderingThread` are already
    // segregated into Slot 0x21 by `mhw_tas_boot.dll` boot hooks.

    std::atomic<std::uintptr_t>* profSlot = nullptr;
#if TAS_DEV_TOOLS
    if (self.prof_.enabled.load(std::memory_order_relaxed) && self.ProfOnMainThread()) {
        const int l2Idx = prof::FindLevel2SpecForSite(0x01AF3E0DU);
        if (l2Idx >= 0) profSlot = &self.prof_.hookedL2Slot[l2Idx];
    }
#endif

    std::uint32_t curParity = 0U;
    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire)) {
        if (ReadRenderDrawBufParitySEH(sMhRender, curParity)) {
            self.renderSkipCtrl_.CommitWriteParity(curParity);
        }
        // R1: Re-apply `sScene+0xB43C` (SSLR) & `sScene+0xE970` (HistReset) plus verify
        // `cRenderScene+0x6BC` strictly AFTER `sScene::move @ 0x14227D905/0C` and BEFORE `sCamera::draw`.
        ConsumePostSceneTemporalHistoryResetsSEH(self.exeBase_);
    }

    const std::uint32_t mainTid = self.ffMtMainTid_.load(std::memory_order_relaxed);
    const bool onMain =
        (mainTid != 0U) && (static_cast<std::uint32_t>(::GetCurrentThreadId()) == mainTid);

    struct FreeCamViewportRestoreGuard {
        TasEngine*     eng             = nullptr;
        std::uintptr_t sCam            = 0U;
        std::uintptr_t mhMain          = 0U;
        const float*   origView        = nullptr;
        const float*   origPrevView    = nullptr;
        float          origInterpRate  = 0.0f;
        std::size_t    unitSnapCount   = 0U;
        bool           restoreViewport = false;
        bool           restoreUnits    = false;

        ~FreeCamViewportRestoreGuard() noexcept {
            if (restoreViewport && sCam != 0U && origView && origPrevView) {
                (void)WriteViewport0OverrideSEH(sCam, origView, origPrevView, origInterpRate);
            }
            if (restoreUnits && eng && unitSnapCount > 0U) {
                RestoreMoveLineDrawnMasksValidatedSEH(
                    eng->exeBase_, eng->exeEnd_, mhMain,
                    eng->freeCamUnitMaskSnap_.data(), unitSnapCount);
            }
        }
    };

    TasFreeCamSeedPose fcSeed{};
    float              fcOrigPrevView[16]{};
    float              fcOrigInterpRate = 0.0f;
    std::uintptr_t     fcSCamPtr        = 0U;
    FreeCamViewportRestoreGuard fcRestoreGuard{};

    if (onMain &&
        !d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        self.initialized_.load(std::memory_order_acquire) &&
        !self.renderSkipCtrl_.ShouldSkipQueuedThisTick()) {
        const std::uint64_t nowQpc  = GetQpcTicksNow();
        const std::uint64_t qpcFreq = GetQpcFreqCached();
        float renderDtSec = 1.0f / 60.0f;
        if (self.lastFreeCamRenderQpc_ != 0ULL && nowQpc > self.lastFreeCamRenderQpc_ && qpcFreq > 0ULL) {
            renderDtSec = static_cast<float>(
                static_cast<double>(nowQpc - self.lastFreeCamRenderQpc_) / static_cast<double>(qpcFreq));
        }
        self.lastFreeCamRenderQpc_ = nowQpc;

        const EngineMode curMode     = static_cast<EngineMode>(self.mode_.load(std::memory_order_acquire));
        const bool       activeSim   = self.inActiveSimTick_.load(std::memory_order_acquire);
        const bool       eligible    = self.IsFreeCamCaptureEligible(curMode);
        const std::uintptr_t mhMain  = self.cachedMhMain_.load(std::memory_order_acquire);
        const bool       needSeed    = eligible || self.freeCam_.IsDetached();
        const bool       seedOk      = needSeed &&
            ReadFreeCamViewportSeedSEH(self.exeBase_, self.exeEnd_, mhMain,
                                       fcSCamPtr, fcSeed, fcOrigPrevView, fcOrigInterpRate);

        const TasFreeCamRenderStep step =
            self.freeCam_.EvaluateRenderFrame(eligible, activeSim, renderDtSec, seedOk, fcSeed);
        const bool nowDetached = self.freeCam_.IsDetached();
        if (self.freeCamDetachedAtomic_.exchange(nowDetached, std::memory_order_acq_rel) != nowDetached) {
            self.shmDirty_.store(true, std::memory_order_release);
        }
        if (step.requestCameraCut) {
            ArmRenderSceneCameraCutSEH(sMhRender);
        }
        if (step.overrideViewport && seedOk) {
            bool canApplyOverride = true;
            std::size_t snapCount = 0U;
            if (!activeSim) {
                bool overflow = false;
                const bool snapOk = !self.freeCamUnitMaskSnap_.empty() &&
                    SnapshotAllMoveLineDrawnMasksSEH(
                        self.exeBase_, self.exeEnd_, mhMain,
                        self.freeCamUnitMaskSnap_.data(),
                        self.freeCamUnitMaskSnap_.size(),
                        snapCount, overflow);
                if (!snapOk || overflow) {
                    canApplyOverride = false;
                }
            }
            if (canApplyOverride &&
                WriteViewport0OverrideSEH(fcSCamPtr, step.viewMat, step.prevViewMat, 0.0f)) {
                fcRestoreGuard.eng             = &self;
                fcRestoreGuard.sCam            = fcSCamPtr;
                fcRestoreGuard.mhMain          = mhMain;
                fcRestoreGuard.origView        = fcSeed.origViewMat;
                fcRestoreGuard.origPrevView    = fcOrigPrevView;
                fcRestoreGuard.origInterpRate  = fcOrigInterpRate;
                fcRestoreGuard.unitSnapCount   = snapCount;
                fcRestoreGuard.restoreViewport = true;
                fcRestoreGuard.restoreUnits    = !activeSim && (snapCount > 0U);

                if (activeSim && !self.freeCamSimTainted_.exchange(true, std::memory_order_acq_rel)) {
                    self.shmDirty_.store(true, std::memory_order_release);
                    if (self.host_ && self.host_->Log) {
                        self.host_->Log(
                            self.selfId_,
                            "[tas] FreeCam detached during active playback -> session marked view-only (rewind ring frozen; Rewind/LoadSlot/Play -r to resume authoring).");
                    }
                }
            }
        }
    }

    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        self.ffMtCtrl_.AllowsRenderMove(self.IsPatchP1Active()) &&
        onMain) {
        const std::uintptr_t mhMain = self.cachedMhMain_.load(std::memory_order_acquire);
        const std::uint32_t  effThr = self.ffMtCtrl_.EffectiveThreads();
        bool raised = false;
        InvokeMainThreadScope1ArgSEH(orig, sMhRender, mhMain, effThr,
                                     &self.ffMtScopeState_, kFfMtScopeRenderMove, raised, profSlot);
        if (raised) self.ffMtCtrl_.NoteScopeEntry(kFfMtScopeRenderMove);
    } else
#if TAS_DEV_TOOLS
    if (profSlot) {
        Invoke1ArgWithProfSlotSEH(orig, sMhRender, profSlot);
    } else
#endif
    {
#if !TAS_DEV_TOOLS
        (void)profSlot;
#endif
        orig(sMhRender);
    }
    if (onMain && self.ffMtAutoTiming_.armRenderMark) {
        self.ffMtAutoTiming_.renderMoveEndQpc = GetQpcTicksNow();
        self.ffMtAutoTiming_.armRenderMark    = false;
    }
}

std::uint8_t __fastcall TasEngine::Hook_UmbraShadowCull(std::uintptr_t sUmbra,
                                                        std::uintptr_t camData,
                                                        std::uintptr_t shadowData) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookUmbraShadowCull];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<UmbraShadowCullFn>();
    if (!orig) return 0U;

    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire)) {
        // P2-A: strictly on non-preview ff_mode=skip frames, shadow Umbra culling has zero
        // impact on cUnit+0x54 gameplay masks (sInstancing tests bit 1 only; uModel/uSpeedTree
        // test bit 1 only; uMhEffect+0x50 is unread in move). Return 0 cleanly so [cDraw+0x190]&2==0.
        if (self.renderSkipCtrl_.ShouldSkipQueuedThisTick()) {
            self.renderSkipCtrl_.NoteShadowCullSkipped();
            return 0U;
        }
        // Preview frames or ff_mode=render: `sUmbra::shadowCull` reuses `QueryA[0..3]` without calling
        // `vft[+0x28]`, so only `QueryA[0]` is rebound unless `cameraCull` ran 4T MT on the same tick.
        const std::uint64_t curTick = self.simTickCounter_.load(std::memory_order_acquire);
        if (self.ffMtCtrl_.AllowsTier1b() &&
            static_cast<std::uint32_t>(::GetCurrentThreadId()) == self.ffMtMainTid_.load(std::memory_order_relaxed) &&
            self.umbraCamMtTick_.load(std::memory_order_acquire) == curTick &&
            self.umbraCamMtPtr_.load(std::memory_order_acquire) == sUmbra) {
            const std::uint32_t effThr = self.ffMtCtrl_.EffectiveThreads();
            bool raised = false;
            const std::uint8_t ret = InvokeUmbraShadowScopeSEH(orig, sUmbra, camData, shadowData,
                                                               effThr, &self.ffMtScopeState_, raised);
            if (raised) self.ffMtCtrl_.NoteScopeEntry(kFfMtScopeUmbraShadow);
            return ret;
        }
    }
    return orig(sUmbra, camData, shadowData);
}

std::uint8_t __fastcall TasEngine::Hook_UmbraCameraCull(std::uintptr_t sUmbra,
                                                        std::uintptr_t camData) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookUmbraCameraCull];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<UmbraCameraCullFn>();
    if (!orig) return 0U;

    const std::uint32_t curTid = static_cast<std::uint32_t>(::GetCurrentThreadId());
    const bool onMain = (curTid == self.ffMtMainTid_.load(std::memory_order_relaxed));

    // Strictly Tier 1b ONLY (Tier 1a keeps cameraCull serial!)
    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        self.ffMtCtrl_.AllowsTier1b() &&
        onMain) {
        const std::uint32_t effThr = self.ffMtCtrl_.EffectiveThreads();
        bool raised = false;
        const std::uint8_t ret = InvokeUmbraCameraScopeSEH(orig, sUmbra, camData,
                                                           effThr, &self.ffMtScopeState_, raised);
        if (raised) self.ffMtCtrl_.NoteScopeEntry(kFfMtScopeUmbraCamera);
        if (raised && ret != 0U) {
            self.umbraCamMtPtr_.store(sUmbra, std::memory_order_release);
            self.umbraCamMtTick_.store(self.simTickCounter_.load(std::memory_order_acquire), std::memory_order_release);
        } else {
            self.umbraCamMtTick_.store(~0ULL, std::memory_order_release);
        }
        return ret;
    }
    if (onMain) {
        self.umbraCamMtTick_.store(~0ULL, std::memory_order_release);
    }
    return orig(sUmbra, camData);
}

void __fastcall TasEngine::Hook_SMhSceneMove(std::uintptr_t sMhScene) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookSMhSceneMove];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<SMhSceneMoveFn>();
    if (!orig) return;

    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        self.ffMtCtrl_.AllowsTier1a() &&
        static_cast<std::uint32_t>(::GetCurrentThreadId()) == self.ffMtMainTid_.load(std::memory_order_relaxed)) {
        const std::uintptr_t mhMain = self.cachedMhMain_.load(std::memory_order_acquire);
        const std::uint32_t  effThr = self.ffMtCtrl_.EffectiveThreads();
        bool raised = false;
        InvokeMainThreadScope1ArgSEH(orig, sMhScene, mhMain, effThr,
                                     &self.ffMtScopeState_, kFfMtScopeSceneMove, raised);
        if (raised) self.ffMtCtrl_.NoteScopeEntry(kFfMtScopeSceneMove);
        return;
    }
    orig(sMhScene);
}


void __fastcall TasEngine::Hook_GuiObjEffectDraw(std::uintptr_t guiObjEffect,
                                                 std::uintptr_t guiDrawCtx) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookGuiObjEffectDraw];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<GuiObjEffectDrawFn>();
    if (!orig) return;

    // Ultra-fast single acquire load when outside FF-MT scopes (100% of 1x / Record / Idle / serial sim)
    if (d.IsShuttingDown() ||
        self.shuttingDown_.load(std::memory_order_acquire) ||
        self.ffMtScopeState_.Depth() == 0U) {
        orig(guiObjEffect, guiDrawCtx);
        return;
    }

    const bool useFastBypass = (self.ffMtScopeState_.ActiveMask() == FfMtScopeBit(kFfMtScopeRenderMove));
    InvokeGuiObjEffectDrawSEH(orig, guiObjEffect, guiDrawCtx, &g_guiObjEffectDrawDepth,
                              useFastBypass ? self.host_ : nullptr);
}

// ---- Hook #16: sUmbra::shadowCull2 (`0x1426E44C0`) — Non-Preview Skip + 4T Preview MT ----
std::uint8_t __fastcall TasEngine::Hook_UmbraShadowCull2(std::uintptr_t sUmbra,
                                                         std::uintptr_t camData,
                                                         std::uintptr_t shadowData) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookUmbraShadowCull2];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<UmbraShadowCullFn>();
    if (!orig) return 0U;

    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire)) {
        if (self.renderSkipCtrl_.ShouldSkipQueuedThisTick()) {
            self.renderSkipCtrl_.NoteShadowCullSkipped();
            return 0U;
        }
        if (self.ffMtCtrl_.AllowsTier1a() &&
            static_cast<std::uint32_t>(::GetCurrentThreadId()) == self.ffMtMainTid_.load(std::memory_order_relaxed)) {
            const std::uint32_t effThr = self.ffMtCtrl_.EffectiveThreads();
            bool raised = false;
            const std::uint8_t ret = InvokeUmbraShadowScopeSEH(orig, sUmbra, camData, shadowData,
                                                               effThr, &self.ffMtScopeState_, raised);
            if (raised) self.ffMtCtrl_.NoteScopeEntry(kFfMtScopeUmbraShadow);
            return ret;
        }
    }
    return orig(sUmbra, camData, shadowData);
}

// ---- Hook #17: uBaseModel::drawModel (`0x14222E630`, vft+0x1A0) — Non-Preview `cDraw` Command Strip ----
void __fastcall TasEngine::Hook_BaseModelDrawModel(std::uintptr_t model,
                                                   std::uintptr_t cDraw,
                                                   std::uintptr_t modelRes,
                                                   std::uintptr_t matRes,
                                                   std::uintptr_t drawCtx) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookBaseModelDrawModel];
    AtomicDetour::ScopedCall callGuard(d);

    // Single atomic load fast-path: strictly skips mesh cDraw recording ONLY on non-preview
    // ff_mode=skip frames (and NEVER on `drawPass == 0` persistent bakes such as `uSpecularProbe`)
    // while preserving 0x142231AC0 cull, vft+0x150/0x142236DF0 bone ring,
    // 0x1422290F0 cUnit+0x54 stamp, sCamera RNG, nPrim, and preview frames.
    if (self.renderSkipCtrl_.ShouldSkipQueuedThisTick() &&
        !d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        !IsDrawPassZeroSEH(cDraw)) {
        self.renderSkipCtrl_.NoteDrawModelSkipped();
        return;
    }

    const auto orig = d.Original<BaseModelDrawModelFn>();
    if (orig) {
        orig(model, cDraw, modelRes, matRes, drawCtx);
    }
}

// ---- Hook #18: sMhInstancing.v50 (`0x1422E2210`) — Tier 1a/1b Scoped-MT ----
void __fastcall TasEngine::Hook_SMhInstancingV50(std::uintptr_t sMhInstancing) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookSMhInstancingV50];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<SMhInstancingV50Fn>();
    if (!orig) return;

    std::atomic<std::uintptr_t>* profSlot = nullptr;
#if TAS_DEV_TOOLS
    if (self.prof_.enabled.load(std::memory_order_relaxed) && self.ProfOnMainThread()) {
        const int l2Idx = prof::FindLevel2SpecForSite(0x01AF3D69U);
        if (l2Idx >= 0) profSlot = &self.prof_.hookedL2Slot[l2Idx];
    }
#endif

    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        self.ffMtCtrl_.AllowsTier1a() &&
        static_cast<std::uint32_t>(::GetCurrentThreadId()) == self.ffMtMainTid_.load(std::memory_order_relaxed)) {
        const std::uintptr_t mhMain = self.cachedMhMain_.load(std::memory_order_acquire);
        const std::uint32_t  effThr = self.ffMtCtrl_.EffectiveThreads();
        bool raised = false;
        InvokeMainThreadScope1ArgSEH(orig, sMhInstancing, mhMain, effThr,
                                     &self.ffMtScopeState_, kFfMtScopeInstancingV50, raised, profSlot);
        if (raised) self.ffMtCtrl_.NoteScopeEntry(kFfMtScopeInstancingV50);
        return;
    }
#if TAS_DEV_TOOLS
    if (profSlot) {
        Invoke1ArgWithProfSlotSEH(orig, sMhInstancing, profSlot);
        return;
    }
#else
    (void)profSlot;
#endif
    orig(sMhInstancing);
}

// ---- Hook #19: sNetwork::move (`0x1422ADAE0`) — Dual-Tier Non-Preview Throttle ----
// Tier 1 (Strictly Offline — all 4 session slots offline): skip unconditionally on non-preview FF ticks.
// Tier 2 (Solo quest in Online Steam Lobby — >=1 session online & !IsMultiplayerQuestLive()):
//   rate-limit to 10 Hz (`kNetMoveOnlineLobbyIntervalMs = 100 ms` wall-clock) so Steamworks
//   `RunCallbacks` + lobby heartbeats stay well inside Steam's 30s timeout while cutting CPU ~93%.
// Multiplayer quest (`IsMultiplayerQuestLive()`), preview frames, non-FF, or SEH fault: passthrough.
void __fastcall TasEngine::Hook_NetworkMove(std::uintptr_t sNet) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookNetworkMove];
    AtomicDetour::ScopedCall callGuard(d);

    const bool skipTick = self.renderSkipCtrl_.ShouldSkipQueuedThisTick() &&
                          !d.IsShuttingDown() &&
                          !self.shuttingDown_.load(std::memory_order_acquire) &&
                          !self.isMultiplayerQuestLive_.load(std::memory_order_acquire);
    if (skipTick) {
        if (!self.IsMultiplayerQuestLive()) {
            const NetSessionStatus netSt = ClassifyNetworkSessionSEH(sNet);
            if (netSt == NetSessionStatus::StrictlyOffline) {
                self.renderSkipCtrl_.NoteNetworkMoveSkipped();
                return;
            }
            if (netSt == NetSessionStatus::OnlineSession) {
                const std::uint64_t nowMs = ::GetTickCount64();
                if (self.lastNetMoveMs_ != 0ULL &&
                    nowMs >= self.lastNetMoveMs_ &&
                    (nowMs - self.lastNetMoveMs_) < kNetMoveOnlineLobbyIntervalMs) {
                    self.renderSkipCtrl_.NoteNetworkMoveSkipped();
                    return;
                }
                self.lastNetMoveMs_ = nowMs;
            }
        } else {
            self.lastNetMoveMs_ = 0ULL;
        }
    } else if (!self.renderSkipCtrl_.IsActive()) {
        self.lastNetMoveMs_ = 0ULL;
    } else {
        // Active ff_mode=skip preview frame: update throttle clock after running orig so the
        // immediately following non-preview tick doesn't double-poll sNetwork::move 7ms later.
        self.lastNetMoveMs_ = ::GetTickCount64();
    }

    const auto orig = d.Original<NetworkMoveFn>();
    if (orig) {
        ScopedRewindSideArena sideArenaGuard(self.rewind_);
        orig(sNet);
    }
}


using Draw3ArgSkipFn = void(__fastcall*)(std::uintptr_t, std::uintptr_t, std::uintptr_t);

// ---- Hook #21: uBaseModel::setupMaterialConstants (`0x1422302B0`, vft+0x150) — Non-Preview `cDraw` CB Skip (B2-a) ----
void __fastcall TasEngine::Hook_BaseModelMatCb(std::uintptr_t model,
                                               std::uintptr_t cDraw,
                                               std::uintptr_t drawCtx) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookBaseModelMatCb];
    AtomicDetour::ScopedCall callGuard(d);
    if (self.renderSkipCtrl_.ShouldSkipQueuedThisTick() &&
        !d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        !IsDrawPassZeroSEH(cDraw)) {
        self.renderSkipCtrl_.NoteMatCbSkipped();
        return;
    }
    const auto orig = d.Original<Draw3ArgSkipFn>();
    if (orig) orig(model, cDraw, drawCtx);
}

// ---- Hook #22: uSpeedTree::setupMaterialConstants (`0x1426DC690`, vft+0x150) — Non-Preview `cDraw` CB Skip (B2-a) ----
void __fastcall TasEngine::Hook_SpeedTreeMatCb(std::uintptr_t tree,
                                               std::uintptr_t cDraw,
                                               std::uintptr_t drawCtx) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookSpeedTreeMatCb];
    AtomicDetour::ScopedCall callGuard(d);
    if (self.renderSkipCtrl_.ShouldSkipQueuedThisTick() &&
        !d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        !IsDrawPassZeroSEH(cDraw)) {
        self.renderSkipCtrl_.NoteMatCbSkipped();
        return;
    }
    const auto orig = d.Original<Draw3ArgSkipFn>();
    if (orig) orig(tree, cDraw, drawCtx);
}

// ---- Hook #23: cEffectEmitter::drawSubA (`0x14262DFE0`) — Post-Stamp Non-Preview Particle Draw Skip (B2-b) ----
void __fastcall TasEngine::Hook_EffEmitterDrawA(std::uintptr_t cDraw,
                                                std::uintptr_t arg2,
                                                std::uintptr_t emitter) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookEffEmitterDrawA];
    AtomicDetour::ScopedCall callGuard(d);
    if (self.renderSkipCtrl_.ShouldSkipQueuedThisTick() &&
        !d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        !IsEffEmitterDrawPassZeroSEH(cDraw, emitter)) {
        self.renderSkipCtrl_.NoteEffDrawSkipped();
        return;
    }
    const auto orig = d.Original<Draw3ArgSkipFn>();
    if (orig) orig(cDraw, arg2, emitter);
}

// ---- Hook #24: cEffectEmitter::drawSubB (`0x14262E8B0`) — Post-Stamp Non-Preview Particle Draw Skip (B2-b) ----
void __fastcall TasEngine::Hook_EffEmitterDrawB(std::uintptr_t cDraw,
                                                std::uintptr_t arg2,
                                                std::uintptr_t emitter) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookEffEmitterDrawB];
    AtomicDetour::ScopedCall callGuard(d);
    if (self.renderSkipCtrl_.ShouldSkipQueuedThisTick() &&
        !d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        !IsEffEmitterDrawPassZeroSEH(cDraw, emitter)) {
        self.renderSkipCtrl_.NoteEffDrawSkipped();
        return;
    }
    const auto orig = d.Original<Draw3ArgSkipFn>();
    if (orig) orig(cDraw, arg2, emitter);
}

// ---- Hook #25: uBaseModel::uploadInstanceLightCb (`0x142231130`) — Non-Preview `sInstancing` CB Upload Skip (B2-d) ----
void __fastcall TasEngine::Hook_InstancingLightCb(std::uintptr_t model,
                                                  std::uintptr_t cDraw,
                                                  std::uintptr_t drawCtx) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookInstancingLightCb];
    AtomicDetour::ScopedCall callGuard(d);
    if (self.renderSkipCtrl_.ShouldSkipQueuedThisTick() &&
        !d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        !IsDrawPassZeroSEH(cDraw)) {
        self.renderSkipCtrl_.NoteInstDrawSkipped();
        return;
    }
    const auto orig = d.Original<Draw3ArgSkipFn>();
    if (orig) orig(model, cDraw, drawCtx);
}

// ---- Hook #30: sMhRender::updateDynamicResolution (`0x14229ED30`) — Freeze DynRes during RenderSkip (#480) ----
void __fastcall TasEngine::Hook_SMhRenderUpdateDynRes(std::uintptr_t sMhRender) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookSMhRenderUpdateDynRes];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<SMhRenderUpdateDynResFn>();
    if (!orig) return;

    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        (self.renderSkipCtrl_.IsActive() || self.renderSkipCtrl_.ShouldSkipQueuedThisTick())) {
        // Freeze dynamic resolution scale during active RenderSkip (both skipped and preview ticks)
        // so neither vanilla ImageQuality=Variable nor mhw_dynres.dll thrashes scale on 0.1ms skips.
        return;
    }
    orig(sMhRender);
}

double TasEngine::GetWwiseWaitMs() const noexcept {
    const std::uint64_t ticks = wwiseWaitTicks_.load(std::memory_order_acquire);
    if (ticks == 0ULL) return 0.0;
    const std::uint64_t freq = GetQpcFreqCached();
    return (static_cast<double>(ticks) * 1000.0) / static_cast<double>(freq);
}


} // namespace tas
