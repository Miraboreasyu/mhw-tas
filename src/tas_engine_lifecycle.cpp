#include "tas_engine_internal.h"
#include "tas_capture_service.h"

namespace tas {
using namespace engine_detail;


TasEngine& TasEngine::Instance() noexcept {
    static TasEngine s_inst;
    return s_inst;
}


bool TasEngine::Init(const MhwRngHostApi* host, MhwRngPluginId selfId) noexcept {
    if (initialized_.load(std::memory_order_acquire)) return true;
    if (!host || !host->exeBase || host->exeEnd <= host->exeBase) return false;

    host_                    = host;
    selfId_                  = selfId;
    exeBase_                 = host->exeBase;
    exeEnd_                  = host->exeEnd;
    unitQueueHelpersVerified_= VerifyUnitQueueHelpersSEH(exeBase_, exeEnd_);
    wwiseWakeVerified_       = VerifyWwiseWakeHelperSEH(exeBase_, exeEnd_);
    sCameraMoveVerified_     = VerifySCameraMoveHelperSEH(exeBase_, exeEnd_);
    shuttingDown_.store(false, std::memory_order_release);

    // Reset ALL per-session runtime state cleanly (hot-reload / in-process re-Init safe, P1-3)
    mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
    determinismActive_.store(false, std::memory_order_release);
    inActiveSimTick_.store(false, std::memory_order_release);
    hasActiveInjectFrame_.store(false, std::memory_order_release);
    hasUnsavedRecording_.store(false, std::memory_order_release);
    hasUnsavedEdits_.store(false, std::memory_order_release);
    splicedRecording_ = false;
    kernelAutoReseedSuppressed_ = false;
    restartRecAutoReseedRolled_ = false;
    restartInProgress_.store(false, std::memory_order_release);
    paused_.store(false, std::memory_order_release);
    pausedFromRecording_.store(false, std::memory_order_release);
    pausedFromPlaying_.store(false, std::memory_order_release);
    turboActive_.store(false, std::memory_order_release);
    renderSkipActive_.store(false, std::memory_order_release);
    liveSimFps_.store(0.0f, std::memory_order_release);
    hasFfTarget_.store(false, std::memory_order_release);
    ffTargetFrame_.store(0U, std::memory_order_release);
    slowFactor_.store(1U, std::memory_order_release);
    curFrame_.store(0U, std::memory_order_release);
    frameCount_.store(0U, std::memory_order_release);
    recFpCount_.store(0U, std::memory_order_release);
    refFpCount_.store(0U, std::memory_order_release);
    objColRngHookHandle_ = kMhwRngInvalidHandle;
    SetRestartStage(RestartStage::None);
    SetPostRestartAction(PostRestartAction::Pause);
    latchReleasePending_.store(false, std::memory_order_release);
    externalPauseWarned_.store(false, std::memory_order_release);
    verify10Active_.store(false, std::memory_order_release);
    verify10Trial_.store(0U, std::memory_order_release);
    verify10TotalTrials_.store(10U, std::memory_order_release);
    verify10Passed_.store(0U, std::memory_order_release);
#if TAS_DEV_TOOLS
    autoVerifyArmed_.store(false, std::memory_order_release);
#endif

    mainTimingTicks_.store(0ULL, std::memory_order_release);
    mhMainMoveTicks_.store(0ULL, std::memory_order_release);
    simTickCounter_.store(0ULL, std::memory_order_release);
    lastMainCmdCtrlTick_.store(0ULL, std::memory_order_release);
    worldLeaveEvents_.store(0U, std::memory_order_release);
    worldEnterEvents_.store(0U, std::memory_order_release);
    cachedMhMain_.store(0U, std::memory_order_release);
    cachedMainCmdCtrl_.store(0U, std::memory_order_release);
    cachedActiveCam_.store(0U, std::memory_order_release);
    watchdogStallTicks_.store(0U, std::memory_order_release);
    hook0RechainCount_.store(0U, std::memory_order_release);
    watchdogMoveStallTicks_.store(0U, std::memory_order_release);
    hook27RechainCount_.store(0U, std::memory_order_release);
    watchdogLastMoveTicks_         = 0ULL;
    watchdogHook27RechainAttempts_ = 0U;
    pendingRewindOp_               = PendingRewindOp::None;
    pendingRewindTargetFrame_      = 0U;
    pendingRewindKfFrame_          = kTasRewindSlotEmpty;
    pendingRewindSlotIdx_          = 0U;
    pendingRewindSplice_           = false;
    pendingRewindLabel_[0]         = '\0';
    rewindCatchupActive_           = false;
    rewindSpliceAfter_             = false;
    rewindUnfrozeForBoundary_      = false;

    {
        std::lock_guard<std::mutex> lk(stateMx_);
        pendingCmds_.clear();
        latch_          = TasLatchState{};
        tapeName_       = "default";
        tapeMeta_       = TasTapeMeta{};
        tapeMarkers_.clear();
        firstDivergence_ = TasFingerprintDiff{};
        hasFirstDivergence_.store(false, std::memory_order_release);
    }

    frames_.clear();
    recFingerprints_.clear();
    refFingerprints_.clear();
    recSnaps_.clear();
    refSnaps_.clear();
    recTickFrame_                  = TasFrame{};
    activeInjectFrame_             = TasFrame{};
    prevPlayFp_                    = TasDesyncFingerprint{};
    prevPlaySnap_                  = TasTelemetrySnapshot{};
    hasPrevPlaySnap_               = false;
    verify10RefAnchorA_            = TasDesyncFingerprint{};
    verify10RefArena_              = TasDesyncFingerprint{};
    verify10CurAnchorA_            = TasDesyncFingerprint{};
    verify10CurArena_              = TasDesyncFingerprint{};
    verify10RefAnchorASnap_        = TasTelemetrySnapshot{};
    verify10RefArenaSnap_          = TasTelemetrySnapshot{};
    verify10CurAnchorASnap_        = TasTelemetrySnapshot{};
    verify10CurArenaSnap_          = TasTelemetrySnapshot{};
    verify10RefStream_.clear();
    verify10CurStream_.clear();
    verify10RefSnaps_.clear();
    verify10CurSnaps_.clear();
    f0PreAnimDiag_                 = TasAnimDiag{};
    prevPlayAnimDiag_              = TasAnimDiag{};
    curPlayAnimDiag_               = TasAnimDiag{};
    verify10RefF0PreAnimDiag_      = TasAnimDiag{};
    verify10CurF0PreAnimDiag_      = TasAnimDiag{};
    verify10RefAnimDiags_.clear();
    verify10CurAnimDiags_.clear();
    hasF0PreAnimDiag_              = false;
    hasPrevPlayAnimDiag_           = false;
    hasCurPlayAnimDiag_            = false;
    waitingControlPlTicks_         = 0U;
    f0DispState_                   = 0U;
    f0QuestTicks_                  = 0;
    f0WaitTicks_                   = 0U;
    verify10ReportLines_.clear();
    verify10TargetFrames_          = kDefaultVerify10Frames;
    verify10ArenaFrame_            = 0xFFFFFFFFU;
    verify10RefArenaFrame_         = 0xFFFFFFFFU;
    verify10CurArenaFrame_         = 0xFFFFFFFFU;
    verify10HasRef_                = false;
    verify10HasRefArena_           = false;
    verify10CurHasAnchorA_         = false;
    verify10CurHasArena_           = false;
    verify10FfMode_                = VerifyFfMode::Off;
    verify10TrialUsedTurbo_        = false;
    verify10TrialFfMode_           = TasFfMode::RenderSkip;
    verify10TrialSkipBase_         = 0ULL;
    renderSkipCtrl_.Reset();
    preserveComputeKeys_.Clear();
    simFpsWindowStartMs_           = 0ULL;
    simFpsWindowFrames_            = 0U;
    verify10TrialStartMs_          = 0ULL;
    verify10RefFpStatus_           = RefFpStatus::None;
    verify10RefFpCheckActive_      = false;
    verify10RefFpDiffFound_        = false;
    verify10RequireRefFp_          = false;
    verify10RefFpMatchedFrames_    = 0U;
    verify10RefFpTotalFrames_      = 0U;
    verify10RefFpFirstDiffFrame_   = 0U;
    verify10RefFpDetail_.clear();

    slowCadenceTick_               = 0ULL;
    virtualBaseMs_                 = 0ULL;
    virtualSimFrames_              = 0ULL;
    virtualBaseWallFrame_          = 0U;
    virtualClockAnchored_          = false;
    watchdogLastMainTicks_         = 0ULL;
    watchdogRechainAttempts_       = 0U;
    watchdogStaticWarned_          = false;
    lastPadTick_                   = 0ULL;
    lastKbTick_                    = 0ULL;
    lastMouseTick_                 = 0ULL;
    lastCmdTick_                   = 0ULL;
    lastCamTick_                   = 0ULL;
    lastSkippableCgPollTick_       = 0ULL;
    lastSkippableCgQuestId_        = 0U;
    lastSkippableCgPath_           = 0;
    lastSkippableCgInQuest_        = false;
    lastSkippableCgActive_         = false;
    kbRestartSuppressSet_          = false;
    lastActiveFrame_               = 0U;
    lastTickWasActiveSim_          = false;
    lastTickWasRecording_          = false;
    lastTickWasPlaying_            = false;
    lastTickWasLatchStep_          = false;
    pendingAutoPause_              = false;
    tasOwnsPause_                  = false;
    ResetInputPlaybackTrackers();

    preRestartPlayerPtr_           = 0U;
    restartStartMs_                = 0ULL;
    restartInactiveMs_             = 0ULL;
    restartReqId_                  = 0ULL;
    restartCmdIssuedMs_            = 0ULL;
    restartNextRetryMs_            = 0ULL;
    restartQuestId_                = 0U;
    preRestartLeaveSeq_            = 0U;
    preRestartEnterSeq_            = 0U;
    restartCmdResult_              = BETTERINQ_PENDING;
    restartRetryCount_             = 0U;
    restartAbortRetryCount_        = 0U;
    restartCmdDone_                = false;
    preRestartInQuest_             = false;
    restartWaitLogged_             = false;
    restartStage1NudgeSent_        = false;
    sawRestartActive_              = false;
    sawRestartLeave_               = false;
    sawLoadingAfterLeave_          = false;
    sawLoadingFallToZero_          = false;
    prevCmdAllowed_                = false;
    postRestartTurbo_              = false;
    postRestartHasFfTarget_        = false;
    postRestartSpliceAfter_        = false;
    postRestartFfTargetFrame_      = 0xFFFFFFFFU;
    restartRequestedBiqSetId_      = kBiqSetAuto;
    restartResolvedBiqSetId_       = kBiqSetSkip;
    restartResolvedBiqSetName_.clear();
    restartLoadoutPrepared_        = false;
    embeddedHubSettlePending_      = false;
    embeddedHubSettleStartMs_      = 0ULL;
    restartHubPouchRefillOnly_     = false;
    restartHubRefillItemStore_     = 0;
    restartHubRefillFood_          = 0;
    restartHubRefillLinkRadial_    = false;
    restartExternalBiq_            = false;
    sawHubReturnLeave_             = false;
    prevRecBiqRestartStage_        = -1;
    hubLoadoutSettleStartMs_       = 0ULL;
    hubLoadoutSettleMs_            = kDefaultHubLoadoutSettleMs;
    extBiqHubIdleSinceMs_          = 0ULL;
    extBiqHubIdleMs_               = kDefaultExtBiqHubIdleMs;
    questMismatchSinceMs_          = 0ULL;
    questMismatchGraceMs_          = kDefaultQuestMismatchGraceMs;
    lastAppliedBiqSetId_.store(-1, std::memory_order_release);
    lastObservedBiqActiveSet_      = -1;
    biqActiveSetPatchedToNone_     = false;
    biqSawPatchedNone_             = false;
    cachedShmBiqStatus_            = BetterINQ_Status{};
    lastShmBiqPollMs_              = 0ULL;
    lastShmBiqConnectTryMs_        = 0ULL;
    lastAutoSkipPulseTick_         = 0ULL;
    lastAutoSkipLogPath_           = 0;
    lastAutoSkipLogQuest_          = 0U;
    preF0CgSkippableTicks_         = 0U;
    preF0CgCurTickIndex_           = 0U;
    preF0CgManualSkipDelayTicks_   = 0U;
    restartTapeCgSkipDelayTicks_   = 0U;
    preF0CgManualSkipped_          = false;
    restartUseTapeCgPolicy_        = false;
    restartTapeCgAutoSkip_         = true;
    ClearHubWarmupContext();
    ResetPlayUlpDriftTrackers();
    playEndMode_.store(static_cast<std::uint8_t>(TasPlayEndMode::Pause), std::memory_order_release);
    freeCamDetachedAtomic_.store(false, std::memory_order_release);
    freeCamSimTainted_.store(false, std::memory_order_release);
    lastFreeCamRenderQpc_        = 0ULL;
    freeCamAllowLiveMouseDelta_  = false;
    freeCamLastPadUiOwned_       = false;
    freeCam_.Invalidate(false);
    try {
        freeCamUnitMaskSnap_.resize(8192U);
    } catch (...) {
        return false;
    }
#if TAS_DEV_TOOLS
    autoVerifyReadySinceMs_        = 0ULL;
    autoVerifyExitOnComplete_      = false;
    autoVerifyAutoSkipCgOverride_  = false;
    autoVerifyJob_                 = AutoVerifyJobConfig{};
#endif
    warnedNativeChatOpen_          = false;
#if TAS_UNIT_TESTS_ENABLED && TAS_DEV_TOOLS
    customExitCb_                  = nullptr;
    customExitCtx_                 = nullptr;
#endif
    savedThreadNum_                = 0U;
    savedReqThreadNum_             = 0U;
    savedRngMode_                  = kMhwRngModeSelective;
    savedFpsLimit_                 = 60.0f;
    savedSwapInterval_             = 1U;
    savedFixedFrameRate_           = 0U;
    hasSavedThreadNum_             = false;
    hasSavedActiveThreadNum_       = false;
    hasSavedRngMode_               = false;
    hasSavedTurboSettings_         = false;
    savedUserShortcutPage_         = 0U;
    savedUserArenaShortcutPage_    = 0U;
    hasSavedUserShortcutPage_      = false;
    hasSavedUserArenaShortcutPage_ = false;
    hasSavedUserRngProfile_        = false;
    rngProfileCapturedAtF0_        = false;
    savedUserRngProfile_           = TasRngProfile{};
    tapeEditGen_.store(1ULL, std::memory_order_release);
    CancelCondStepInternal();
    condStepLastReason_.clear();
    condStepTriggered_             = false;
    condStepTimedOut_              = false;
    shmScratch_                    = TasShmBody{};
    lastLivePad0_                  = TasPadChannel{};
    lastPublishedSnap_             = TasTelemetrySnapshot{};
    hasLastPublishedSnap_          = false;
    shmDirty_.store(true, std::memory_order_release);
    shmLastPublishMs_              = 0ULL;
    shmFpRingWriteCount_           = 0ULL;
    ClearEditUndoStacksOnMainThread();
    cachedOverlayTapes_.clear();
    cachedOverlayBackups_.clear();
    cachedOverlayBiqSets_.clear();
    overlayTapeListLoaded_         = false;
    overlayBiqSetsLoaded_          = false;
    overlayStudioLastPublishMs_    = 0ULL;
    overlayStudioLastEditGen_      = 0ULL;
    overlayStudioLastCenter_       = 0xFFFFFFFFU;
    {
        std::lock_guard<std::mutex> lk(sweetspotMx_);
        sweetspotCfg_   = SweetspotConfig{};
        sweetspotStats_ = SweetspotStats{};
        sweetspotActive_.store(false, std::memory_order_release);
    }
    ResetTelemetryThreadCache();

    // Resolve tape directory under `<subPluginDir>\tas`
    const char* subDir = (host->GetSubPluginDir) ? host->GetSubPluginDir() : nullptr;
    if (subDir && subDir[0] != '\0') {
        tasDir_ = NormalizePathToUtf8(std::string(subDir) + "\\tas");
    } else {
        tasDir_ = "nativePC\\plugins\\mhw_rng\\tas";
    }
    MakeDirectoryRecursiveA(tasDir_);
    LoadConfigIni();
    // Initialize production DX11 Rewind Engine (zero hard dependency on mhw_tas_boot.dll; non-fatal if absent or DX12)
    rewind_.Init(exeBase_, exeEnd_, host_, selfId_, tasDir_.c_str());
#if TAS_DEV_TOOLS
    LoadAutoVerifyJobIni();
#endif

    // Prewarm 2 frame pages (8,192 frames ~ 2.27 min) for zero-alloc recording start
    frames_.prewarmPages(2U);

    // Snapshot the 4 immutable `.rdata` `nPrim_post1`/`sPrimitive_postMove` compute sortKeys
    // once BEFORE installing Hook #8 (graceful empty fallback if page unmapped in offline tests).
    (void)ReadPreserveComputeKeysSEH(exeBase_, exeEnd_, preserveComputeKeys_);

    // Reset FF-MT runtime state (config mode/threads already loaded by LoadConfigIni).
    // IMPORTANT: Do NOT apply Patch P1 here on InitWorker! `mhw_rng.dll` initializes
    // plugins on a background thread while `sMhRender::move` -> `sUnit::draw` may
    // concurrently execute `0x1422290F0` (shifting `ret` from +0x0A to +0x0B under live
    // RIP=+0x0A would fetch `54 C3` = `push rsp; ret`). Patch P1 is applied lazily once
    // on the main sim thread inside `OnMainUpdateTiming` (top of frame, strictly outside
    // `sMhRender::move`).
    ffMtCtrl_.Deactivate();
    ffMtCtrl_.ResetAutoSession();
    ffMtAutoTiming_.Clear();
    ffMtCtrl_.ResetTripwire();
    ffMtCtrl_.ResetCounters();
    {
        std::lock_guard<std::mutex> obsLk(ffMtObserverMx_);
        ffMtRngObserverHandle_.store(kMhwRngInvalidHandle, std::memory_order_release);
        ffMtObserverFailLogged_ = false;
    }
#if TAS_DEV_TOOLS
    {
        std::lock_guard<std::mutex> lk(prof_.mx);
        prof_.ffMtBaseValid       = false;
        prof_.ffMtBase            = FfMtStatusSnapshot{};
        prof_.shadowCullSkipBase  = 0ULL;
        prof_.drawModelSkipBase   = 0ULL;
        prof_.networkMoveSkipBase = 0ULL;
        prof_.matCbSkipBase       = 0ULL;
        prof_.effDrawSkipBase     = 0ULL;
        prof_.instDrawSkipBase    = 0ULL;
        prof_.wwiseSkipBase       = 0ULL;
        prof_.wwiseQ1DropBase     = 0ULL;
        prof_.wwiseWaitTicksBase  = 0ULL;
        prof_.lastClassReport.clear();
    }
    prof_.activeMoveLine.store(0xFFFFFFFFU, std::memory_order_release);
    prof_.classCaptureLine.store(0xFFFFFFFFU, std::memory_order_release);
    prof_.classCaptureRetries = 0U;
    for (std::size_t i = 0U; i < prof::kLevel2SpecCount; ++i) {
        prof_.l2Ok[i]     = false;
        prof_.l2Hooked[i] = false;
        prof_.hookedL2Slot[i].store(0U, std::memory_order_release);
    }
#endif
    wwiseQ1DropCount_.store(0ULL, std::memory_order_release);
    wwiseQ1MaxUsed_.store(0U, std::memory_order_release);
    wwiseWaitTicks_.store(0ULL, std::memory_order_release);
    wwiseWakeCount_.store(0ULL, std::memory_order_release);
    savedSessionLocks_[0] = SavedSessionLock{};
    savedSessionLocks_[1] = SavedSessionLock{};
    joinBlockLockedMask_.store(0U, std::memory_order_release);
    hasSavedParallelContacts_          = false;
    savedParallelContacts_[0]          = 0U;
    savedParallelContacts_[1]          = 0U;
    savedParallelContacts_[2]          = 0U;
    parallelContactsNeutralizedLogged_ = false;
    lastNetMoveMs_ = 0ULL;
    l15PureJobs_.clear();
    l15SerialUnits_.clear();
#if TAS_DEV_TOOLS
    prof_.ffMtWindowMaxEff.store(1U, std::memory_order_release);
    prof_.ffMtWindowTurboBlocked.store(static_cast<std::uint8_t>(FfMtBlockReason::None), std::memory_order_release);
#endif
    ffMtScopeState_.Reset();
    ffMtMainTid_.store(0U, std::memory_order_release);
    umbraCamMtTick_.store(~0ULL, std::memory_order_release);
    umbraCamMtPtr_.store(0U, std::memory_order_release);
    patchP1Applied_.store(false, std::memory_order_release);
    patchP1AlreadyPatched_.store(false, std::memory_order_release);
    patchP1AttemptedOnMain_ = false;

    // Install all 31 verified hooks atomically; rollback cleanly on any failure
    const void* hookFns[addr::kHookCount] = {
        reinterpret_cast<const void*>(&TasEngine::Hook_MainUpdateTiming),
        reinterpret_cast<const void*>(&TasEngine::Hook_UnitSortMoveLine),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhPadMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhKeyboardMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_PlCmdCtrlUpdate),
        reinterpret_cast<const void*>(&TasEngine::Hook_CameraMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhMouseMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_ObjColConsumeContacts),
        reinterpret_cast<const void*>(&TasEngine::Hook_DispatchRenderWorkers),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhRenderMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_UmbraShadowCull),
        reinterpret_cast<const void*>(&TasEngine::Hook_UmbraCameraCull),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhSceneMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhSpeedTreeMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_GuiObjEffectDraw),
        reinterpret_cast<const void*>(&TasEngine::Hook_UmbraShadowCull2),
        reinterpret_cast<const void*>(&TasEngine::Hook_BaseModelDrawModel),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhInstancingV50),
        reinterpret_cast<const void*>(&TasEngine::Hook_NetworkMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_UnitMoveLine),
        reinterpret_cast<const void*>(&TasEngine::Hook_BaseModelMatCb),
        reinterpret_cast<const void*>(&TasEngine::Hook_SpeedTreeMatCb),
        reinterpret_cast<const void*>(&TasEngine::Hook_EffEmitterDrawA),
        reinterpret_cast<const void*>(&TasEngine::Hook_EffEmitterDrawB),
        reinterpret_cast<const void*>(&TasEngine::Hook_InstancingLightCb),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhWwiseManagerMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_WwiseQueue1Push),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhMainMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_WwiseQueue1Drain),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhCameraMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhRenderUpdateDynRes)
    };

    // Pre-reserve ONE 128KB (32 x isolated 4KB W^X pages) arena inside the common +/-2GB
    // intersection of all 27 hooks so even late hot-reload (`0x1C0000000+`) succeeds in <1ms!
    std::uintptr_t minHookSite = exeBase_ + addr::kHookSpecs[0].rva;
    std::uintptr_t maxHookSite = minHookSite;
    for (std::size_t i = 1U; i < addr::kHookCount; ++i) {
        const std::uintptr_t s = exeBase_ + addr::kHookSpecs[i].rva;
        if (s < minHookSite) minHookSite = s;
        if (s > maxHookSite) maxHookSite = s;
    }
    const std::uintptr_t arenaBase = ReserveHookArena(minHookSite, maxHookSite);
    if (host_->Log) {
        host_->Log(selfId_, "[tas] Reserved shared 128KB hook arena @ 0x%llX (span 0x%llX..0x%llX)",
                   static_cast<unsigned long long>(arenaBase),
                   static_cast<unsigned long long>(minHookSite),
                   static_cast<unsigned long long>(maxHookSite));
    }

    // Install Hooks #1..#26 first, start IPC & publish initial SHM cleanly while single-threaded,
    // and install Hook #0 (`sMain::updateTiming`) LAST so live game threads never enter OnMainUpdateTiming
    // concurrently with InitWorker finishing IPC / RNG / hook setup.
    std::uint32_t mask = 0U;
    std::uint32_t chainedCount = 0U;
    for (std::size_t i = 1U; i < addr::kHookCount; ++i) {
        const HookSpec& spec = addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase_ + spec.rva;
        char err[256]{};
        if (!hooks_[i].Install(site, spec.prologue, spec.patchLen, hookFns[i], err, sizeof(err))) {
            if (host_->Log) {
                host_->Log(selfId_, "[tas] Hook #%zu (%s @ +0x%X) install FAILED: %s",
                           i, spec.name, spec.rva, err);
            }
            for (std::size_t j = i; j > 1U; --j) {
                hooks_[j - 1U].Uninstall(500U);
            }
            rewind_.Shutdown();
            installedHookMask_.store(0U, std::memory_order_release);
#if TAS_DEV_TOOLS
            prof_.l2Ready.store(false, std::memory_order_release);
#endif
            return false;
        }
        mask |= (1U << i);
        if (hooks_[i].WasChained()) {
            ++chainedCount;
        }
    }

    // Fix #2a (#236/#237): Register MIRA v3.7 Pre-hook on cpObjCollision tie-break RNG
    // (`RVA 0x012DF4E9`) to isolate draws per TAS sim frame (`condId = activeSimFrame + 1U`,
    // passthrough when idle). Zero impact if host doesn't expose RegisterSlotHookEx.
    if (host_->structSize >= (offsetof(MhwRngHostApi, UnregisterSlotHookHandle) + sizeof(host_->UnregisterSlotHookHandle)) &&
        host_->RegisterSlotHookEx != nullptr) {
        MhwRngHookDesc desc{};
        desc.structSize = sizeof(MhwRngHookDesc);
        desc.rva        = addr::kRvaObjColTieBreakRng;
        desc.priority   = 0;
        desc.flags      = kMhwRngHookPre;
        desc.preFn      = &TasEngine::OnObjColTieBreakRngPre;
        desc.postFn     = nullptr;
        desc.userData   = this;
        objColRngHookHandle_ = host_->RegisterSlotHookEx(selfId_, &desc);
        if (host_->Log) {
            host_->Log(selfId_, "[tas] Registered cpObjCollision tie-break RNG condition hook @ +0x%X (handle=%u)",
                       addr::kRvaObjColTieBreakRng, objColRngHookHandle_);
        }
    }

    // Attempt opportunistic Better-IN-Q session acquire (non-fatal if BetterINQ not loaded yet)
    if (betterInq_.EnsureConnected()) {
        if (host_->Log) host_->Log(selfId_, "[tas] Better-IN-Q ApiV1 session acquired.");
    } else if (host_->Log) {
        host_->Log(selfId_, "[tas] Better-IN-Q not connected at init (%s); will retry on restart.",
                   BetterInqClient::ResultName(betterInq_.LastAcquireError()));
    }

    // Start Phase-1A Dual-Channel IPC (64KB Seqlock SHM + Named Pipe RPC; non-fatal if unavailable)
    const std::uint32_t curPid = static_cast<std::uint32_t>(::GetCurrentProcessId());
    ipcServer_.SetTimeoutDiagCallback(&TasEngine::OnIpcRpcTimeoutStatic, this);
    if (ipcServer_.Start(curPid, &TasEngine::DispatchIpcRpcStatic, this)) {
        if (host_->Log) {
            host_->Log(selfId_, "[tas] IPC server started (SHM=%s, Pipe=%s)",
                       ipcServer_.ShmName().c_str(), ipcServer_.PipeName().c_str());
        }
    } else if (host_->Log) {
        host_->Log(selfId_, "[tas] WARNING: IPC server failed to start (pid=%u); CLI still functional.", curPid);
    }

    // Publish initial SHM snapshot BEFORE Hook #0 goes live so zero writers can race on shmView_.
    PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);

    // Lazy-acquire unified 2D overlay (`mhw_overlay.dll`); silent no-op if not yet loaded or absent.
    overlayUi_.Init(this, host_, selfId_);

    // Install Hook #0 (`sMain::updateTiming`) last, rollback cleanly on failure.
    {
        const HookSpec& spec0 = addr::kHookSpecs[addr::kHookMainUpdateTiming];
        const std::uintptr_t site0 = exeBase_ + spec0.rva;
        char err0[256]{};
        if (!hooks_[addr::kHookMainUpdateTiming].Install(
                site0, spec0.prologue, spec0.patchLen, hookFns[addr::kHookMainUpdateTiming], err0, sizeof(err0))) {
            if (host_->Log) {
                host_->Log(selfId_, "[tas] Hook #%u (%s @ +0x%X) install FAILED: %s",
                           static_cast<unsigned>(addr::kHookMainUpdateTiming), spec0.name, spec0.rva, err0);
            }
            for (std::size_t j = addr::kHookCount; j > 1U; --j) {
                hooks_[j - 1U].Uninstall(500U);
            }
            if (objColRngHookHandle_ != kMhwRngInvalidHandle && host_->UnregisterSlotHookHandle) {
                host_->UnregisterSlotHookHandle(selfId_, objColRngHookHandle_);
                objColRngHookHandle_ = kMhwRngInvalidHandle;
            }
            overlayUi_.Shutdown(/*waitForCallbacks=*/true);
            ipcServer_.JoinAndCleanup(false);
            betterInq_.Shutdown();
            rewind_.Shutdown();
            installedHookMask_.store(0U, std::memory_order_release);
#if TAS_DEV_TOOLS
            prof_.l2Ready.store(false, std::memory_order_release);
#endif
            return false;
        }
        mask |= (1U << addr::kHookMainUpdateTiming);
        if (hooks_[addr::kHookMainUpdateTiming].WasChained()) {
            ++chainedCount;
        }
    }
    if (host_->Log) {
        host_->Log(selfId_, "[tas] %u/%u hooks installed (chained=%u)",
                   static_cast<unsigned>(addr::kHookCount),
                   static_cast<unsigned>(addr::kHookCount),
                   static_cast<unsigned>(chainedCount));
    }
    {
        bool scratchChained = false;
        char scratchErr[128]{};
        const bool scratchHkOk = InstallScratchStagePersistHook(
            exeBase_, exeEnd_, &scratchChained, scratchErr, sizeof(scratchErr));
        if (host_->Log) {
            if (scratchHkOk) {
                host_->Log(selfId_, "[tas] Scratch stage-init persist hook installed @ +0x134FEE0 (chained=%d)",
                           scratchChained ? 1 : 0);
            } else {
                host_->Log(selfId_, "[tas] Scratch stage-init persist hook skipped (%s)", scratchErr);
            }
        }
    }
    installedHookMask_.store(mask, std::memory_order_release);
    initialized_.store(true, std::memory_order_release);
    if (!tas::capture::InitAndRegisterHostService(host_, selfId_)) {
        if (host_ && host_->Log) host_->Log(selfId_, "[tas] capture service registration failed");
        Shutdown();
        return false;
    }
    return true;
}


void TasEngine::Shutdown() noexcept {
    if (!initialized_.exchange(false, std::memory_order_acq_rel)) return;

    shuttingDown_.store(true, std::memory_order_release);
    tas::capture::ShutdownAndUnregisterHostService(host_, selfId_);
    // Unregister unified 2D overlay tab & HUD layer FIRST and drain any in-flight RenderingThread callback.
    overlayUi_.Shutdown(/*waitForCallbacks=*/true);
#if TAS_DEV_TOOLS
    // Opt-in profiler: serialize against concurrent ProfStart/ProfStop and join sampler thread
    // BEFORE anything else so no code of this module keeps running once the DLL may be unmapped.
    {
        std::lock_guard<std::mutex> lifeLk(prof_.lifecycleMx);
        prof_.enabled.store(false, std::memory_order_release);
        ProfStopSamplerThreadLocked(5000U, /*pinOnTimeout=*/true);
    }
#endif
    renderSkipCtrl_.ClearPendingSkips();
    renderSkipActive_.store(false, std::memory_order_release);
    lastNetMoveMs_ = 0ULL;
    ffMtCtrl_.Deactivate();
    ffMtCtrl_.ResetAutoSession();
    ffMtAutoTiming_.Clear();
    liveSimFps_.store(0.0f, std::memory_order_release);
    CancelCondStepInternal();
    // Signal IPC pipe thread to stop early (non-blocking); join/unmap SHM ONLY AFTER
    // watchdog & all 27 hooks have quiescence-drained so no callback touches shmView_!
    ipcServer_.SignalStop();
#if TAS_DEV_TOOLS
    autoVerifyArmed_.store(false, std::memory_order_release);
    autoVerifyExitOnComplete_     = false;
    autoVerifyAutoSkipCgOverride_ = false;
#endif
    verify10RequireRefFp_         = false;
#if TAS_UNIT_TESTS_ENABLED && TAS_DEV_TOOLS
    customExitCb_                 = nullptr;
    customExitCtx_                = nullptr;
#endif
    mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
    determinismActive_.store(false, std::memory_order_release);
    hasActiveInjectFrame_.store(false, std::memory_order_release);
    inActiveSimTick_.store(false, std::memory_order_release);

    // 0. Drain any in-flight main-thread watchdog callback before touching hooks_
    for (std::uint32_t ms = 0U; ms < 500U && watchdogInFlight_.load(std::memory_order_acquire) > 0U; ++ms) {
        ::Sleep(1);
    }
    bool anyPinned = false;
    if (watchdogInFlight_.load(std::memory_order_acquire) > 0U) {
        HMODULE hPinned = nullptr;
        (void)::GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(&TasEngine::Instance),
            &hPinned);
        anyPinned = true;
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] WARNING: host watchdog callback did not drain within 500ms (inFlight=%u) — DLL pinned!",
                       watchdogInFlight_.load(std::memory_order_acquire));
        }
    }

    // 0a. Shut down Rewind Engine BEFORE unhooking (disarms quarantine, releases epochs, removes VEH/IAT cleanly)
    pendingRewindOp_          = PendingRewindOp::None;
    rewindCatchupActive_      = false;
    rewindSpliceAfter_        = false;
    rewindUnfrozeForBoundary_ = false;
    rewind_.Shutdown();

    // 0b. Unregister MIRA RNG condition hook & on-demand FF-MT global observer cleanly before unloading
    if (objColRngHookHandle_ != kMhwRngInvalidHandle) {
        if (host_ &&
            host_->structSize >= (offsetof(MhwRngHostApi, UnregisterSlotHookHandle) + sizeof(host_->UnregisterSlotHookHandle)) &&
            host_->UnregisterSlotHookHandle != nullptr) {
            host_->UnregisterSlotHookHandle(selfId_, objColRngHookHandle_);
        }
        objColRngHookHandle_ = kMhwRngInvalidHandle;
    }
    (void)SyncFfMtTripwireObserverOnMainThread(false);

    // 1. Quiescence-unpatch & drain ALL hooks FIRST so no sim thread can race
    //    and re-write Pause/Turbo/ThreadNum registers or mutate frames_ while we save/restore.
    UninstallScratchStagePersistHook(500U);
    std::uint32_t cleanCnt = 0U;
    std::uint32_t pinnedCnt = 0U;
    for (std::size_t i = addr::kHookCount; i > 0U; --i) {
        const std::size_t idx = i - 1U;
        bool clean = false;
        if (idx == addr::kHookMainUpdateTiming) {
            std::lock_guard<std::mutex> lk(hook0Mx_);
            clean = hooks_[idx].Uninstall(500U);
        } else if (idx == addr::kHookSMhMainMove) {
            std::lock_guard<std::mutex> lk(hook27Mx_);
            clean = hooks_[idx].Uninstall(500U);
        } else {
            clean = hooks_[idx].Uninstall(500U);
        }
        if (clean) ++cleanCnt;
        if (hooks_[idx].LastUninstallPinned()) {
            anyPinned = true;
            ++pinnedCnt;
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] WARNING: Hook #%zu (%s) did not drain in-flight callers (inFlight=%u) — DLL pinned to prevent unmap crash!",
                           idx, addr::kHookSpecs[idx].name, hooks_[idx].InFlightCount());
            }
        }
    }
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] %u/%u hooks uninstalled (clean=%u, pinned=%u)",
                   static_cast<unsigned>(addr::kHookCount),
                   static_cast<unsigned>(addr::kHookCount),
                   static_cast<unsigned>(cleanCnt),
                   static_cast<unsigned>(pinnedCnt));
    }
    installedHookMask_.store(0U, std::memory_order_release);
    (void)SyncFfMtTripwireObserverOnMainThread(false);
#if TAS_DEV_TOOLS
    prof_.l2Ready.store(false, std::memory_order_release);
    prof_.activeMoveLine.store(0xFFFFFFFFU, std::memory_order_release);
    prof_.classCaptureLine.store(0xFFFFFFFFU, std::memory_order_release);
    prof_.classCaptureRetries = 0U;
    for (std::size_t i = 0U; i < prof::kLevel2SpecCount; ++i) {
        prof_.l2Ok[i]     = false;
        prof_.l2Hooked[i] = false;
        prof_.hookedL2Slot[i].store(0U, std::memory_order_release);
    }
#endif
    g_vfxActiveHost.store(nullptr, std::memory_order_release);
    unitQueueHelpersVerified_ = false;
    if (!anyPinned) {
        l15QueueDeferred_.clear();
    }

    // 1a. Restore Patch P1 ONLY if provably quiescent on the main sim thread and
    //     Hook #9 (`sMhRender::move`) did NOT pin. Off-main-thread restoration could
    //     race a live `sUnit::draw` worker at RIP=+0x0B -> restored `0xCC` (`int3`);
    //     leaving the self-contained `lock or [rcx+0x54], eax; ret` intact is 100% safe
    //     with zero reference to `rng_tas.dll`.
    const std::uint32_t savedMainTid = ffMtMainTid_.load(std::memory_order_acquire);
    const bool onMainThread = (savedMainTid != 0U) &&
                              (static_cast<std::uint32_t>(::GetCurrentThreadId()) == savedMainTid);
    if (patchP1Applied_.load(std::memory_order_acquire) && exeBase_ != 0U) {
        if (onMainThread && !hooks_[addr::kHookSMhRenderMove].LastUninstallPinned()) {
            const bool restoredP1 = RestorePatchP1AtomicSEH(exeBase_ + addr::kRvaStampCurFrameDrawnPassMask);
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Patch P1 (@ +0x%X) restored on main thread (ok=%d)",
                           addr::kRvaStampCurFrameDrawnPassMask, restoredP1 ? 1 : 0);
            }
        } else if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Patch P1 (@ +0x%X) left intact (onMain=%d, pinned=%d; self-contained lock or, zero DLL ref)",
                       addr::kRvaStampCurFrameDrawnPassMask,
                       onMainThread ? 1 : 0,
                       hooks_[addr::kHookSMhRenderMove].LastUninstallPinned() ? 1 : 0);
        }
    }
    patchP1Applied_.store(false, std::memory_order_release);
    patchP1AlreadyPatched_.store(false, std::memory_order_release);
    patchP1AttemptedOnMain_ = false;
    if (!anyPinned) {
        ffMtScopeState_.Reset();
    }
    ffMtMainTid_.store(0U, std::memory_order_release);
    umbraCamMtTick_.store(~0ULL, std::memory_order_release);
    umbraCamMtPtr_.store(0U, std::memory_order_release);

    // 1b. Now that watchdog & hooks have drained, safely join IPC thread (keep SHM view if any hook pinned)
    ipcServer_.JoinAndCleanup(anyPinned);

    // 2. Auto-save any active AutoRec run OR unsaved manual recording before releasing buffers (#57 #1, #65)
    //    Skip if any hook/watchdog callback was pinned (avoid racing with concurrent frames_/recFingerprints_ mutations).
    if (!anyPinned) {
        FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/true);
        AutoSaveRecordedTapeOnMainThread("shutdown");
        autoRecWatcherInit_              = false;
        autoRecSuppressedUntilNextQuest_ = false;
        autoRecMultiWarned_              = false;
        recSawInQuest_                   = false;
        recSawClear_                     = false;
        recSawFail_                      = false;
        if (verify10Active_.load(std::memory_order_acquire) &&
            verify10Trial_.load(std::memory_order_acquire) > 0U) {
            WriteVerify10ReportFile(false, "ABORTED_SHUTDOWN");
        }
    }

    // 3. Now safely restore scratch loadout (only invoking visual reload when on main sim thread)
    //    and sMhMain pause / thread count / Turbo / VSync / RNG mode with zero hook contention.
    if (exeBase_ != 0U && (tasScratchEquipActive_ || tasScratchRestorePending_ || HasAnyScratchBackup(tasScratchBackup_))) {
        RestoreTapeEquipOnMainThread("shutdown", onMainThread);
    }
    std::uintptr_t mhMain = cachedMhMain_.load(std::memory_order_acquire);
    if (!IsUserPtr(mhMain) && exeBase_) {
        (void)mhw_sdk::TryReadPtrSEH(exeBase_ + addr::kRvaSMhMainPtr, mhMain);
    }
    RestoreAllEngineOverrides(mhMain);
#if TAS_UNIT_TESTS_ENABLED
    testApplyLobbyTypeFn_ = nullptr;
#endif

    // 4. Skip destructive page/session reclamation when any thread/hook forced a DLL pin (P0-3).
    if (anyPinned) {
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Shutdown retaining live buffers/host pointers (pinned callback/hook still active).");
        }
        return;
    }

    ResetFreeCamTransientOnMainThread(/*clearSimTaint=*/true, /*emitCameraCut=*/onMainThread);
    freeCamUnitMaskSnap_.clear();
    freeCamUnitMaskSnap_.shrink_to_fit();

    // Release Better-IN-Q ApiV1 session cleanly before DLL unload.
    betterInq_.Shutdown();
    lastAppliedBiqSetId_.store(-1, std::memory_order_release);
    lastObservedBiqActiveSet_  = -1;
    biqActiveSetPatchedToNone_ = false;
    biqSawPatchedNone_         = false;
    restartLoadoutPrepared_    = false;
    embeddedHubSettlePending_  = false;
    embeddedHubSettleStartMs_  = 0ULL;
    cachedShmBiqStatus_        = BetterINQ_Status{};

    {
        std::lock_guard<std::mutex> lk(stateMx_);
        pendingCmds_.clear();
        frames_.freeAllPages();
        frameCount_.store(0U, std::memory_order_release);
        recFingerprints_.clear();
        recFpCount_.store(0U, std::memory_order_release);
        refFingerprints_.clear();
        refFpCount_.store(0U, std::memory_order_release);
        recSnaps_.clear();
        refSnaps_.clear();
        hasPrevPlaySnap_ = false;
        verify10RefStream_.clear();
        verify10CurStream_.clear();
        verify10RefSnaps_.clear();
        verify10CurSnaps_.clear();
        verify10ReportLines_.clear();
        tapeMarkers_.clear();
        latch_           = TasLatchState{};
        firstDivergence_ = TasFingerprintDiff{};
        hasFirstDivergence_.store(false, std::memory_order_release);
        latchReleasePending_.store(false, std::memory_order_release);
    }
    ClearEditUndoStacksOnMainThread();
    cachedOverlayTapes_.clear();
    cachedOverlayBackups_.clear();
    cachedOverlayBiqSets_.clear();
    overlayTapeListLoaded_ = false;
    overlayBiqSetsLoaded_  = false;

    host_    = nullptr;
    selfId_  = 0U;
    exeBase_ = 0U;
    exeEnd_  = 0U;
}

void TasEngine::OnWorldEvent(const MhwRngCustomEvent* ev) noexcept {
    if (!ev || !ev->topic || shuttingDown_.load(std::memory_order_acquire)) return;
    if (std::strcmp(ev->topic, kMhwWorldEvQuestLeave) == 0 ||
        std::strcmp(ev->topic, kMhwWorldEvTitleReturn) == 0) {
        worldLeaveEvents_.fetch_add(1U, std::memory_order_release);
        freeCamDetachedAtomic_.store(false, std::memory_order_release);
        rewind_.OnWorldTransition();
    } else if (std::strcmp(ev->topic, kMhwWorldEvQuestEnter) == 0) {
        // Ignore rewind-induced `questElapsedTicks` backwards jumps within the exact same
        // quest/stage/player (`mhw_world` treats `prev.questElapsedTicks > curr + 60` as a
        // quest restart, which would otherwise wipe the rewind ring & savestate slots on
        // every rollback > 60 frames!).
        if (ev->payload && ev->payloadSize >= sizeof(MhwWorldEventPayload)) {
            const auto* wp = static_cast<const MhwWorldEventPayload*>(ev->payload);
            const bool sameQuestInPlace =
                (wp->prev.inQuest != 0U) && (wp->curr.inQuest != 0U) &&
                (wp->prev.questId == wp->curr.questId) && (wp->curr.questId != 0U) &&
                (wp->prev.stageId == wp->curr.stageId) &&
                (wp->prev.localPlayerPtr != 0ULL) &&
                (wp->prev.localPlayerPtr == wp->curr.localPlayerPtr);
            if (sameQuestInPlace) {
                return;
            }
        }
        worldEnterEvents_.fetch_add(1U, std::memory_order_release);
        freeCamDetachedAtomic_.store(false, std::memory_order_release);
        rewind_.OnWorldTransition();
    }
}

void TasEngine::OnHostMainThreadTick(std::uint64_t /*tickSeq*/) noexcept {
    struct ScopedWatchdogGuard {
        std::atomic<std::uint32_t>& cnt;
        explicit ScopedWatchdogGuard(std::atomic<std::uint32_t>& c) noexcept : cnt(c) {
            cnt.fetch_add(1U, std::memory_order_acq_rel);
        }
        ~ScopedWatchdogGuard() noexcept {
            cnt.fetch_sub(1U, std::memory_order_acq_rel);
        }
    } guard(watchdogInFlight_);

    if (!initialized_.load(std::memory_order_acquire) ||
        shuttingDown_.load(std::memory_order_acquire)) {
        return;
    }

    overlayUi_.OnMainThreadTick();

    const std::uint64_t curTicks = mainTimingTicks_.load(std::memory_order_acquire);

    // Parallel Hook #27 (`sMhMain::move @ 0x141AF2B60`) cpuopt.dll MinHook watchdog:
    // If Hook #0 is advancing normally while Hook #27 stalled & its E9 patch was overwritten, auto-rechain!
    {
        const std::uint64_t curMoveTicks = mhMainMoveTicks_.load(std::memory_order_acquire);
        if (curMoveTicks != watchdogLastMoveTicks_) {
            watchdogLastMoveTicks_ = curMoveTicks;
            watchdogMoveStallTicks_.store(0U, std::memory_order_release);
        } else if (curTicks > watchdogLastMainTicks_ && watchdogHook27RechainAttempts_ < 4U) {
            const std::uint32_t mStall = watchdogMoveStallTicks_.fetch_add(1U, std::memory_order_acq_rel) + 1U;
            if (mStall >= 30U) {
                watchdogMoveStallTicks_.store(0U, std::memory_order_release);
                AtomicDetour& h27 = hooks_[addr::kHookSMhMainMove];
                bool intact27 = true;
                {
                    std::lock_guard<std::mutex> lk(hook27Mx_);
                    intact27 = h27.MatchesInstalledPatchAtSite();
                }
                if (!intact27) {
                    ++watchdogHook27RechainAttempts_;
                    const HookSpec& spec27 = addr::kHookSpecs[addr::kHookSMhMainMove];
                    const std::uintptr_t site27 = exeBase_ + spec27.rva;
                    char err27[256]{};
                    bool ok27 = false;
                    {
                        std::lock_guard<std::mutex> lk(hook27Mx_);
                        (void)h27.Uninstall(50U);
                        ok27 = h27.Install(site27, spec27.prologue, spec27.patchLen,
                                           reinterpret_cast<const void*>(&TasEngine::Hook_SMhMainMove),
                                           err27, sizeof(err27), /*allowChain=*/true);
                    }
                    if (ok27) {
                        installedHookMask_.fetch_or(1U << addr::kHookSMhMainMove, std::memory_order_release);
                        hook27RechainCount_.fetch_add(1U, std::memory_order_release);
                        if (host_ && host_->Log) {
                            host_->Log(selfId_,
                                       "[tas] Watchdog: Hook #27 (sMhMain::move) auto-rechained (attempt=%u/4).",
                                       watchdogHook27RechainAttempts_);
                        }
                    } else if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] Watchdog: Hook #27 (sMhMain::move) auto-rechain FAILED: %s", err27);
                    }
                }
            }
        }
    }

    if (curTicks != watchdogLastMainTicks_) {
        watchdogLastMainTicks_ = curTicks;
        watchdogStallTicks_.store(0U, std::memory_order_release);
        watchdogStaticWarned_ = false;
        return;
    }

    const std::uint32_t stall = watchdogStallTicks_.fetch_add(1U, std::memory_order_acq_rel) + 1U;

    // If Hook #0 is idle (e.g. title/loading screen), pump IPC & SHM cleanly from host main-thread tick
    if (stall >= 3U) {
        if (ipcServer_.PumpMainThreadRpc() > 0U) {
            shmDirty_.store(true, std::memory_order_release);
        }
        PublishShmOnMainThread(nullptr, nullptr, false);
    }

    // Normally wait 30 consecutive main-thread ticks (~0.5s) to be 100% certain Hook #0 is orphaned;
    // accelerate to 5 ticks (~83ms) when a user CLI command is actively waiting to drain.
    bool hasPending = false;
    if (stall >= 5U && stall < 30U) {
        std::lock_guard<std::mutex> lk(stateMx_);
        hasPending = !pendingCmds_.empty();
    }
    const std::uint32_t threshold = hasPending ? 5U : 30U;
    if (stall < threshold) {
        return;
    }

    watchdogStallTicks_.store(0U, std::memory_order_release);

    AtomicDetour& h0 = hooks_[addr::kHookMainUpdateTiming];
    bool patchIntact = false;
    std::uintptr_t intactSite = 0U;
    std::uint8_t live[8]{};
    std::size_t  liveLen = 0U;
    {
        std::lock_guard<std::mutex> lk(hook0Mx_);
        patchIntact = h0.MatchesInstalledPatchAtSite();
        intactSite  = h0.Site();
        if (!patchIntact) {
            (void)h0.ReadLiveSiteBytes(live, liveLen);
        }
    }
    if (patchIntact) {
        // Our E9 patch is still intact at sMain::updateTiming — do not churn hooks.
        if (!watchdogStaticWarned_ && host_ && host_->Log) {
            watchdogStaticWarned_ = true;
            host_->Log(selfId_,
                       "[tas] Watchdog: Hook #0 patch intact at 0x%llX but ticks stalled at %llu.",
                       static_cast<unsigned long long>(intactSite),
                       static_cast<unsigned long long>(curTicks));
        }
        return;
    }

    if (watchdogRechainAttempts_ >= 4U) {
        if (!watchdogStaticWarned_) {
            watchdogStaticWarned_ = true;
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Watchdog: Hook #0 still orphaned (ticks=%llu) after %u rechain attempts; giving up.",
                           static_cast<unsigned long long>(curTicks), watchdogRechainAttempts_);
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync(
                    "[tas] ERROR: Hook #0 (sMain::updateTiming) orphaned after %u rechain attempts (ticks=%llu).",
                    watchdogRechainAttempts_, static_cast<unsigned long long>(curTicks));
            }
        }
        return;
    }

    ++watchdogRechainAttempts_;

    const HookSpec& spec = addr::kHookSpecs[addr::kHookMainUpdateTiming];
    const std::uintptr_t site = exeBase_ + spec.rva;
    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] Watchdog: Hook #0 orphaned (ticks=%llu, live=%02X %02X %02X %02X %02X) — auto-rechaining (%u/4)...",
                   static_cast<unsigned long long>(curTicks),
                   live[0], live[1], live[2], live[3], live[4],
                   watchdogRechainAttempts_);
    }

    // Safely detach orphaned old relay (CAS fails harmlessly -> redirects old relay to old trampoline
    // & retains leaked 4KB page so zero UAF and zero recursion cycle), then atomically chain over the
    // live outer hook (e.g. cpuopt.dll MinHook TOCTOU overwrite), serialized against GetHook0Health via hook0Mx_ (P0-4).
    char err[256]{};
    bool installedOk = false;
    bool wasChained  = false;
    std::uintptr_t chainedTarget = 0U;
    std::uintptr_t relayAddr     = 0U;
    {
        std::lock_guard<std::mutex> lk(hook0Mx_);
        (void)h0.Uninstall(50U);
        installedOk = h0.Install(site, spec.prologue, spec.patchLen,
                                 reinterpret_cast<const void*>(&TasEngine::Hook_MainUpdateTiming),
                                 err, sizeof(err), /*allowChain=*/true);
        if (installedOk) {
            wasChained    = h0.WasChained();
            chainedTarget = h0.ChainedTarget();
            relayAddr     = h0.RelayAddr();
        }
    }

    if (installedOk) {
        installedHookMask_.fetch_or(1U << addr::kHookMainUpdateTiming, std::memory_order_release);
        hook0RechainCount_.fetch_add(1U, std::memory_order_release);
        watchdogStaticWarned_ = false;
        if (wasChained) {
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Watchdog: Hook #0 auto-rechained over 0x%llX (relay=0x%llX, attempt=%u).",
                           static_cast<unsigned long long>(chainedTarget),
                           static_cast<unsigned long long>(relayAddr),
                           watchdogRechainAttempts_);
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync(
                    "[tas] Watchdog recovered orphaned Hook #0 (chained -> 0x%llX).",
                    static_cast<unsigned long long>(chainedTarget));
            }
        } else {
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Watchdog: Hook #0 re-installed on vanilla site (relay=0x%llX, attempt=%u).",
                           static_cast<unsigned long long>(relayAddr),
                           watchdogRechainAttempts_);
            }
            if (host_ && host_->ChatPrintAsync) {
                host_->ChatPrintAsync("[tas] Watchdog recovered Hook #0 (re-installed on vanilla site).");
            }
        }
    } else {
        installedHookMask_.fetch_and(~(1U << addr::kHookMainUpdateTiming), std::memory_order_release);
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Watchdog: Hook #0 auto-rechain FAILED: %s", err);
        }
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync("[tas] ERROR: Hook #0 auto-rechain FAILED: %s", err);
        }
    }
}

// ============================================================================
//  Static Hook Dispatchers
// ============================================================================


} // namespace tas
