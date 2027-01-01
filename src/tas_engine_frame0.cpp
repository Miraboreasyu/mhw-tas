#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

void TasEngine::ExecuteFrame0SyncBarrier(std::uintptr_t mhMain) noexcept {
    // 0. Multiplayer gate (#69, P1-4): if a 2nd hunter joined during loading (or we joined a co-op quest),
    //    NEVER engage any TAS post-restart action; restore native overrides cleanly!
    const PostRestartAction barrierPostAct = GetPostRestartAction();
    char mpDiagF0[160]{};
    if (CheckMultiplayerQuestNow(/*inQuest=*/true, nullptr, nullptr, /*allowPlayerUnitScan=*/true,
                                 mpDiagF0, sizeof(mpDiagF0))) {
        const bool wasAuto = autoRecActive_;
        autoRecActive_ = false;
        autoRecActiveAtomic_.store(false, std::memory_order_release);
        if (barrierPostAct == PostRestartAction::Record) {
            autoRecMultiWarned_ = true;
        }
        restartExternalBiq_     = false;
        prevRecBiqRestartStage_ = -1;
        SetRestartStage(RestartStage::None);
        restartInProgress_.store(false, std::memory_order_release);
        RestoreAllEngineOverrides(mhMain);
        mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
        shmDirty_.store(true, std::memory_order_release);
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Frame-0 aborted: multiplayer quest detected (%s disabled for this quest; %s).",
                       (barrierPostAct == PostRestartAction::Record)
                           ? (wasAuto ? "Auto-Record" : "Manual Record")
                           : PostRestartActionName(barrierPostAct),
                       mpDiagF0);
        }
        if (host_ && host_->ChatPrintAsync) {
            if (barrierPostAct == PostRestartAction::Record) {
                host_->ChatPrintAsync(
                    wasAuto ? "[tas] Multiplayer quest detected — Auto-Record disabled for this quest."
                            : "[tas] Cannot record in multiplayer quest (solo only).");
            } else {
                host_->ChatPrintAsync("[tas] Multiplayer quest detected — TAS restart aborted (solo only).");
            }
        }
        return;
    }

    // 1. Atomic MIRA RNG TAKEOVER + Epoch Reset + sync `thk`/`crit`/sweetspot on main thread (#59, #60 §1, #282)
    //    Check shuttingDown_ immediately before service/command calls to avoid AB-BA with MIRA g_lifecycleMx (P0-4).
    EnsureRngTakeoverEnabled(true);
    if (barrierPostAct == PostRestartAction::Play ||
        (barrierPostAct == PostRestartAction::Pause && !frames_.empty()) ||
        (barrierPostAct == PostRestartAction::Verify10 && !frames_.empty()) ||
        (barrierPostAct == PostRestartAction::AutoVerifyWarmup && !frames_.empty())) {
        const bool warnOnce = !verify10Active_.load(std::memory_order_acquire) ||
                              (verify10Trial_.load(std::memory_order_acquire) == 0U);
        ApplyTapeRngProfileOnMainThread(warnOnce);
        ApplyTapeEquipOnMainThread(barrierPostAct == PostRestartAction::AutoVerifyWarmup);
    } else {
        ResetRngPluginsRuntimeOnMainThread();
    }

    // 2. Flush command controller & camera deltas + side-wall probe / spring damper (#124)
    //    + camera 50-frame dt ring & player emoteId (#176 Bug B) + pad/kbm trackers
    const std::uintptr_t uPlayer = FindMainPlayerSEH(exeBase_, exeEnd_);
    const std::uintptr_t cmdCtrl = cachedMainCmdCtrl_.load(std::memory_order_acquire);
    const std::uintptr_t camUnit = FindActiveCameraSEH(exeBase_, exeEnd_);
    bool wallProbeReset          = false;
    bool camSpringReset          = false;
    bool camDtRingReset          = false;
    bool camShoulderReset        = false;
    bool emoteReset              = false;
    bool camLerpReset            = false;
    bool hmProxReset             = false;
    std::uint32_t purgedCollNodes = 0U;
    bool lookAtReset             = false;
    std::uint32_t lookAtJoints   = 0U;
    bool plLookAtCtrlReset       = false;
    bool ubaReset                = false;
    std::uint32_t ubaJoints      = 0U;
    bool pendulumReset           = false;
    std::uint32_t actBlendReset  = 0U;
    std::uint32_t animSlotsReset = 0U;
    std::uint32_t animNzOver     = 0U;
    std::uint32_t animActNzOver  = 0U;
    float         animMaxOver    = 0.0f;
    // Capture F0 barrier context & pre-reset player animation state BEFORE FlushCmdCtrlAndCameraSEH
    // so any pre-F0 leaked `overFrame` is visible in `anim[F0_pre]` and Frame-0 logs!
    f0DispState_ = 0U;
    (void)ReadNativeLoadingDispStateSEH(exeBase_, exeEnd_, f0DispState_);
    f0QuestTicks_ = ReadQuestElapsedTicksQuickSEH(exeBase_, exeEnd_);
    f0WaitTicks_  = waitingControlPlTicks_;
    hasF0PreAnimDiag_ = ReadPlayerAnimDiagSEH(
        exeBase_, exeEnd_, f0PreAnimDiag_,
        /*turboActive=*/false,
        static_cast<std::uint8_t>(ffMtCtrl_.Snapshot().maxEffThreads),
        f0DispState_, f0QuestTicks_, f0WaitTicks_);
    // Sync targetFps_ before Frame-0 camera dt-ring reset:
    //   - Record: keep user-selected targetFps_ and stamp into tapeMeta_.fps
    //   - Play / Verify10 / Pause(with tape): lock targetFps_ to loaded tapeMeta_.fps
    {
        const PostRestartAction postAct = GetPostRestartAction();
        std::lock_guard<std::mutex> lk(stateMx_);
        if (postAct == PostRestartAction::Record) {
            tapeMeta_.fps = GetTargetFps();
        } else if (postAct == PostRestartAction::Play ||
                   postAct == PostRestartAction::Verify10 ||
                   postAct == PostRestartAction::AutoVerifyWarmup ||
                   !frames_.empty()) {
            const float tfps = SanitizeTargetFps(tapeMeta_.fps);
            tapeMeta_.fps = tfps;
            targetFps_.store(tfps, std::memory_order_release);
        }
    }
    const float f0DtSec = ComputeFixedDtSec(GetTargetFps());
    FlushCmdCtrlAndCameraSEH(exeBase_, uPlayer, cmdCtrl, camUnit, f0DtSec,
                             &wallProbeReset, &camSpringReset, &camDtRingReset,
                             &camShoulderReset, &emoteReset, &camLerpReset, &hmProxReset,
                             &purgedCollNodes,
                             &lookAtReset, &lookAtJoints, &plLookAtCtrlReset,
                             &ubaReset, &ubaJoints, &pendulumReset, &actBlendReset,
                             &animSlotsReset, &animNzOver, &animActNzOver, &animMaxOver);
    std::uint32_t emF0Count         = 0U;
    std::uint32_t emAnimSlotsReset  = 0U;
    std::uint32_t emAnimNzOver      = 0U;
    std::uint32_t emPurgedCollNodes = 0U;
    (void)ResetActiveEnemiesF0StateSEH(exeBase_, exeEnd_,
                                       &emF0Count, &emAnimSlotsReset,
                                       &emAnimNzOver, &emPurgedCollNodes);
    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] Frame-0 camera/wall-probe/skeleton/anim reset: wallProbe=%d camSpring=%d camDtRing=%d camShldr=%d camLerp=%d hmProx=%d emoteRst=%d purgedCollNodes=%u lookAt=%d(%u) plLookAt=%d uba=%d(%u) pend=%d actBlendRst=%u animSlotsRst=%u(nzOver=%u,actNzOver=%u,maxOver=%.3f,wT=%u) emUnits=%u emAnimRst=%u(nzOver=%u) emPurgedColl=%u",
                   wallProbeReset ? 1 : 0, camSpringReset ? 1 : 0,
                   camDtRingReset ? 1 : 0, camShoulderReset ? 1 : 0,
                   camLerpReset ? 1 : 0, hmProxReset ? 1 : 0, emoteReset ? 1 : 0,
                   purgedCollNodes,
                   lookAtReset ? 1 : 0, lookAtJoints,
                   plLookAtCtrlReset ? 1 : 0,
                   ubaReset ? 1 : 0, ubaJoints,
                   pendulumReset ? 1 : 0, actBlendReset,
                   animSlotsReset, animNzOver, animActNzOver,
                   static_cast<double>(animMaxOver), f0WaitTicks_,
                   emF0Count, emAnimSlotsReset, emAnimNzOver, emPurgedCollNodes);
    }
    StopPadVibrationViaExeSEH(exeBase_, exeEnd_, true);
    ResetInputPlaybackTrackers();
    ResetFreeCamTransientOnMainThread(/*clearSimTaint=*/true, /*emitCameraCut=*/true);

    // 3. Lock deterministic 60Hz single-thread baseline at Frame 0
    EnsureSingleThreadEnabled(mhMain);
    std::uint64_t wallMs = 0ULL;
    std::uint32_t wallF  = 0U;
    std::uint8_t  fixFr  = 0U;
    float         fpsLim = 60.0f;
    std::uint32_t reqThr = 0U;
    std::uint8_t  pNext  = 0U;
    std::uint8_t  pIdle  = 0U;
    if (ReadMainTimingFieldsSEH(mhMain, wallMs, wallF, fixFr, fpsLim, reqThr, pNext, pIdle)) {
        AlignVirtualClockBases(wallMs, wallF, virtualBaseMs_, virtualBaseWallFrame_);
    } else {
        AlignVirtualClockBases(virtualBaseMs_, virtualBaseWallFrame_, virtualBaseMs_, virtualBaseWallFrame_);
    }
    virtualSimFrames_     = 0ULL;
    virtualClockAnchored_ = true;
    curFrame_.store(0U, std::memory_order_release);
    slowFactor_.store(1U, std::memory_order_release);
    slowCadenceTick_      = 0ULL;
    pausedFromRecording_.store(false, std::memory_order_release);
    pausedFromPlaying_.store(false, std::memory_order_release);
    std::string activeTape;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        activeTape       = tapeName_;
        firstDivergence_ = TasFingerprintDiff{};
        hasFirstDivergence_.store(false, std::memory_order_release);
    }
    ResetPlayUlpDriftTrackers();
    recFingerprints_.clear();
    recFpCount_.store(0U, std::memory_order_release);
    recSnaps_.clear();
    hasPrevPlaySnap_     = false;
    hasPrevPlayAnimDiag_ = false;
    hasCurPlayAnimDiag_  = false;
    restartExternalBiq_  = false;
    {
        BetterINQ_Status curBiSt{};
        prevRecBiqRestartStage_ = (betterInq_.IsConnected() && betterInq_.GetStatus(curBiSt))
                                    ? curBiSt.restartStage
                                    : -1;
    }
    const bool        usedEarlyAnchor = restartUseEarlyCtrlAnchor_;
    const char* const anchorTag       = usedEarlyAnchor ? "ctrl" : "post_load";
    std::uint32_t     f0DispState     = 0U;
    (void)ReadNativeLoadingDispStateSEH(exeBase_, exeEnd_, f0DispState);
    const std::int32_t f0QuestTicks   = ReadQuestElapsedTicksQuickSEH(exeBase_, exeEnd_);

    // Capture effective pre-Frame-0 CG skip policy BEFORE clearing `restartInProgress_` / `restartStage_`
    // so new recordings & blank `Restart F0` stamp the exact deterministic CG skip timing into `tapeMeta_`.
    const PreFrame0CgPolicy preF0CgPol = ResolvePreFrame0CgPolicy(EngineMode::Restarting);
    bool          recCgAutoSkip       = true;
    std::uint32_t recCgSkipDelayTicks = 0U;
    if (preF0CgPol.autoSkip) {
        recCgAutoSkip       = true;
        recCgSkipDelayTicks = preF0CgPol.delayTicks;
    } else if (preF0CgManualSkipped_) {
        recCgAutoSkip       = true;
        recCgSkipDelayTicks = preF0CgManualSkipDelayTicks_;
    } else {
        recCgAutoSkip       = false;
        recCgSkipDelayTicks = 0U;
    }
    restartUseTapeCgPolicy_ = false;
    SetRestartStage(RestartStage::None);
    restartInProgress_.store(false, std::memory_order_release);

    // 4. Enter requested post-restart mode
    switch (GetPostRestartAction()) {
        case PostRestartAction::Pause: {
            const bool hasTape = !frames_.empty();
            if (hasTape) {
                ApplyTapeInitialUiState();
            } else {
                // Blank `Restart F0` latches at `anchorTag` so subsequent frame-by-frame authoring saves matching f0_anchor & CG policy!
                std::lock_guard<std::mutex> lk(stateMx_);
                tapeMeta_.f0Anchor         = anchorTag;
                tapeMeta_.cgAutoSkip       = recCgAutoSkip;
                tapeMeta_.cgSkipDelayTicks = recCgSkipDelayTicks;
            }
            ApplyTurboState(mhMain, false);
            ApplyPauseRegisters(mhMain, true, 0);
            ffMtCtrl_.ResetAutoSession();
            ffMtAutoTiming_.Clear();
            paused_.store(true, std::memory_order_release);
            pausedFromPlaying_.store(hasTape, std::memory_order_release);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
            shmDirty_.store(true, std::memory_order_release);
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Frame-0 Sync Barrier latched (Q%u, PAUSED @ F0, tape=%s, %uF, anchor=%s, dispState=%u, biqRst=%d, qTicks=%d)",
                           restartQuestId_, hasTape ? activeTape.c_str() : "none", frames_.size(),
                           anchorTag, f0DispState, prevRecBiqRestartStage_, f0QuestTicks);
            }
            if (host_ && host_->ChatPrintfAsync) {
                if (hasTape) {
                    host_->ChatPrintfAsync("[tas] Frame-0 latched -> PAUSED @ F0 ('%s', %uF, anchor=%s).",
                                           activeTape.c_str(), frames_.size(), anchorTag);
                } else {
                    host_->ChatPrintfAsync("[tas] Frame-0 Sync Barrier latched (Q%u, PAUSED @ F0, anchor=%s).",
                                           restartQuestId_, anchorTag);
                }
            }
            break;
        }
        case PostRestartAction::Record: {
            frames_.clear();
            frameCount_.store(0U, std::memory_order_release);
            hasUnsavedRecording_.store(false, std::memory_order_release);
            hasUnsavedEdits_.store(false, std::memory_order_release);
            splicedRecording_ = false;
            recSawInQuest_    = true;
            recSawClear_      = false;
            recSawFail_       = false;
            if (restartQuestId_ > 0U) {
                autoRecQuestId_ = restartQuestId_;
            }
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                if (autoRecActive_) {
                    // Clean slate for tas\auto\ saves: never inherit stale manual markers, branch, or rerecords!
                    // Leave manual `tapeName_` untouched.
                    tapeMarkers_.clear();
                    tapeMeta_     = TasTapeMeta{};
                    tapeMeta_.fps = GetTargetFps();
                }
                tapeMeta_.f0Anchor         = anchorTag;
                tapeMeta_.cgAutoSkip       = recCgAutoSkip;
                tapeMeta_.cgSkipDelayTicks = recCgSkipDelayTicks;
                if (restartQuestId_ > 0U) {
                    tapeMeta_.questId = restartQuestId_;
                }
            }
            SaveUserShortcutPageIfNeeded();
            SnapshotInitialUiStateIntoMeta();
            SnapshotLiveRngProfileIntoMeta(/*isFrame0Latch=*/true);
            SnapshotLiveEquipIntoMetaOnMainThread();
            // Issue 2A (#126/#127): AutoRec rides BetterINQ's own departure (restartRequestedBiqSetId_ == kBiqSetSkip),
            // so pass kBiqSetAuto to capture the live BetterINQ ActiveSet into `[betterinq]` metadata at Frame-0!
            SnapshotBetterInqIntoTapeMetaOnMainThread(
                (restartResolvedBiqSetId_ > 0) ? restartResolvedBiqSetId_
                                               : (autoRecActive_ ? kBiqSetAuto : restartRequestedBiqSetId_));
            ClearPreRestartInputBlockSEH(exeBase_, exeEnd_);
            ApplyTurboState(mhMain, false);
            ApplyPauseRegisters(mhMain, false, 0);
            ffMtCtrl_.ResetAutoSession();
            ffMtAutoTiming_.Clear();
            paused_.store(false, std::memory_order_release);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Recording), std::memory_order_release);
            tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
            shmDirty_.store(true, std::memory_order_release);
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Frame-0 Sync Barrier latched -> %s '%s' @ F0 (Q%u, anchor=%s, dispState=%u, biqRst=%d, qTicks=%d)",
                           autoRecActive_ ? "AUTO-RECORDING" : "RECORDING",
                           autoRecActive_ ? "tas\\auto\\" : activeTape.c_str(), restartQuestId_,
                           anchorTag, f0DispState, prevRecBiqRestartStage_, f0QuestTicks);
            }
            if (host_ && host_->ChatPrintfAsync) {
                if (autoRecActive_) {
                    host_->ChatPrintfAsync("[tas] Auto-Record latched @ F0 (Q%u, anchor=%s).",
                                           restartQuestId_, anchorTag);
                } else {
                    host_->ChatPrintfAsync("[tas] Frame-0 Sync Barrier latched -> RECORDING '%s' @ F0 (anchor=%s).",
                                           activeTape.c_str(), anchorTag);
                }
            }
            break;
        }
        case PostRestartAction::Play: {
            ApplyTapeInitialUiState();
            const bool engageTurbo = postRestartTurbo_;
            const bool hasTgt      = postRestartHasFfTarget_;
            const bool wantSplice  = postRestartSpliceAfter_;
            const std::uint32_t tgtFrame = postRestartFfTargetFrame_;
            postRestartTurbo_         = false;
            postRestartHasFfTarget_   = false;
            postRestartSpliceAfter_   = false;
            postRestartFfTargetFrame_ = 0xFFFFFFFFU;
            if (hasTgt && tgtFrame == 0U) {
                // Frame-0 marker target reached immediately at Frame 0 (P2-1)
                ApplyTurboState(mhMain, false);
                ApplyPauseRegisters(mhMain, true, 0);
                paused_.store(true, std::memory_order_release);
                pausedFromPlaying_.store(!frames_.empty(), std::memory_order_release);
                hasFfTarget_.store(false, std::memory_order_release);
                ffTargetFrame_.store(0U, std::memory_order_release);
                mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
                if (wantSplice) {
                    (void)ExecuteTakeOverSpliceOnMainThread(mhMain, /*startPaused=*/true, 0U);
                } else {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] Frame-0 Sync Barrier latched -> auto-paused at F0 marker target ('%s', %uF, Q%u)",
                                   activeTape.c_str(), frames_.size(), restartQuestId_);
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync("[tas] Frame-0 latched -> auto-paused at Frame 0 ('%s', %uF).",
                                               activeTape.c_str(), frames_.size());
                    }
                }
                break;
            }
            ApplyPauseRegisters(mhMain, false, 0);
            paused_.store(false, std::memory_order_release);
            hasFfTarget_.store(hasTgt, std::memory_order_release);
            ffTargetFrame_.store(hasTgt ? tgtFrame : 0U, std::memory_order_release);
            rewindSpliceAfter_ = (hasTgt && wantSplice);
            // Engage Turbo Tier-1 ONLY AFTER Frame-0 latches (#129)
            ffMtCtrl_.ResetAutoSession();
            ffMtAutoTiming_.Clear();
            ApplyTurboState(mhMain, engageTurbo);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Playing), std::memory_order_release);
            if (host_ && host_->Log) {
                if (engageTurbo) {
                    host_->Log(selfId_,
                               "[tas] Frame-0 Sync Barrier latched -> PLAYING '%s' (%uF, Q%u, Turbo Tier-1 tgt=%s%u, anchor=%s, dispState=%u, qTicks=%d)",
                               activeTape.c_str(), frames_.size(), restartQuestId_,
                               hasTgt ? "F" : "full/", hasTgt ? tgtFrame : 0U,
                               anchorTag, f0DispState, f0QuestTicks);
                } else if (hasTgt) {
                    host_->Log(selfId_,
                               "[tas] Frame-0 Sync Barrier latched -> PLAYING '%s' (%uF, Q%u, 1x -> F%u, anchor=%s, dispState=%u, qTicks=%d)",
                               activeTape.c_str(), frames_.size(), restartQuestId_, tgtFrame,
                               anchorTag, f0DispState, f0QuestTicks);
                } else {
                    host_->Log(selfId_,
                               "[tas] Frame-0 Sync Barrier latched -> PLAYING '%s' (%uF, Q%u, anchor=%s, dispState=%u, qTicks=%d)",
                               activeTape.c_str(), frames_.size(), restartQuestId_,
                               anchorTag, f0DispState, f0QuestTicks);
                }
            }
            if (host_ && host_->ChatPrintfAsync) {
                if (engageTurbo && hasTgt) {
                    host_->ChatPrintfAsync(
                        "[tas] Frame-0 latched -> PLAYING '%s' (%uF, Turbo Tier-1 -> F%u).",
                        activeTape.c_str(), frames_.size(), tgtFrame);
                } else if (engageTurbo) {
                    host_->ChatPrintfAsync(
                        "[tas] Frame-0 latched -> PLAYING '%s' (%uF, Turbo Tier-1 full tape).",
                        activeTape.c_str(), frames_.size());
                } else if (hasTgt) {
                    host_->ChatPrintfAsync(
                        "[tas] Frame-0 latched -> PLAYING '%s' (%uF, 1x -> F%u).",
                        activeTape.c_str(), frames_.size(), tgtFrame);
                } else {
                    host_->ChatPrintfAsync("[tas] Frame-0 Sync Barrier latched -> PLAYING '%s' (%uF).",
                                           activeTape.c_str(), frames_.size());
                }
            }
            break;
        }
        case PostRestartAction::Verify10: {
            ApplyTapeInitialUiState();
            verify10CurStream_.clear();
            verify10CurSnaps_.clear();
            verify10CurAnimDiags_.clear();
            verify10CurF0PreAnimDiag_ = f0PreAnimDiag_;
            verify10CurHasAnchorA_ = false;
            verify10CurHasArena_   = false;
            verify10CurArenaFrame_ = 0xFFFFFFFFU;
            ApplyPauseRegisters(mhMain, false, 0);
            paused_.store(false, std::memory_order_release);
            // Engage Turbo ONLY AFTER Frame-0 latches & start wall-clock timer (#129)
            const std::uint32_t curTrial = verify10Trial_.load(std::memory_order_acquire);
            const bool useTurbo    = ShouldUseTurboForVerifyTrial(curTrial);
            verify10TrialUsedTurbo_ = useTurbo;
            verify10TrialFfMode_    = GetFfMode();
            verify10TrialSkipBase_  = renderSkipCtrl_.SkippedFrameCount();
            verify10TrialStartMs_   = ::GetTickCount64();
            ffMtCtrl_.ResetAutoSession();
            ffMtAutoTiming_.Clear();
            ApplyTurboState(mhMain, useTurbo);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Verify10), std::memory_order_release);
            if (host_ && host_->Log) {
                const char* mTag = useTurbo
                    ? ((verify10TrialFfMode_ == TasFfMode::RenderSkip) ? "TURBO_SKIP" : "TURBO_RENDER")
                    : "1x";
                host_->Log(selfId_, "[tas] verify10 trial %u/%u Frame-0 latched (Q%u, mode=%s, anchor=%s, dispState=%u, qTicks=%d)",
                           curTrial + 1U, verify10TotalTrials_.load(std::memory_order_acquire),
                           restartQuestId_, mTag,
                           anchorTag, f0DispState, f0QuestTicks);
            }
            break;
        }
        case PostRestartAction::AutoVerifyWarmup: {
            // Hub warm-up quest entry complete (opening CG auto-skipped, hunter controllable inside Q<qid>):
            // consume one-shot HubWarmupContext and issue immediate homogeneous in-quest QuickReset (#189)!
            const HubWarmupContext ctx = hubWarmupCtx_;
            ClearHubWarmupContext();
            const std::uint32_t qid = (restartQuestId_ > 0U)
                                        ? restartQuestId_
                                        : ((ctx.questId > 0U) ? ctx.questId : addr::kQuestIdFatalis);
            if (ctx.continuation == HubWarmupContinuation::Play) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Hub warm-up quest entry complete (Q%u) -> issuing homogeneous in-quest QuickReset for PLAY...",
                               qid);
                }
                if (host_ && host_->ChatPrintfAsync) {
                    host_->ChatPrintfAsync(
                        "[tas] Hub warm-up complete (Q%u) -> quick-resetting in-quest for 0-ULP playback...",
                        qid);
                }
                BeginRestartSequence(qid, PostRestartAction::Play, kBiqSetSkip);
                postRestartTurbo_         = ctx.postTurbo;
                postRestartHasFfTarget_   = ctx.postHasFfTarget;
                postRestartSpliceAfter_   = ctx.postSpliceAfter;
                postRestartFfTargetFrame_ = ctx.postFfTargetFrame;
                hasActiveInjectFrame_.store(false, std::memory_order_release);
                ApplyTurboState(mhMain, false);
                ApplyPauseRegisters(mhMain, false, 0);
                mode_.store(static_cast<std::uint8_t>(EngineMode::Restarting), std::memory_order_release);
                shmDirty_.store(true, std::memory_order_release);
            } else {
                const std::uint32_t trials = (ctx.verifyTrials >= 2U) ? ctx.verifyTrials : 10U;
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Auto-verify warmup quest entry complete (Q%u) -> launching %u-trial verify...",
                               qid, trials);
                }
                if (host_ && host_->ChatPrintfAsync) {
                    host_->ChatPrintfAsync(
                        "[tas] Auto-verify warmup quest entry complete (Q%u) -> launching %u-trial verify...",
                        qid, trials);
                }
                StartVerify10OnMainThread(mhMain, qid, trials, ctx.verifyFfMode, kBiqSetSkip, ctx.verifyMaxFrames);
            }
            break;
        }
    }
}

void TasEngine::StartVerify10OnMainThread(std::uintptr_t mhMain,
                                          std::uint32_t questId,
                                          std::uint32_t trialCount,
                                          VerifyFfMode ffMode,
                                          std::int32_t biqSetId,
                                          std::uint32_t maxFramesOverride) noexcept {
    ResetFreeCamTransientOnMainThread(/*clearSimTaint=*/true, /*emitCameraCut=*/true);
    const std::uint32_t clampedTrials = (trialCount >= 2U && trialCount <= 100U) ? trialCount : 10U;
    verify10Active_.store(true, std::memory_order_release);
    verify10Trial_.store(0U, std::memory_order_release);
    verify10TotalTrials_.store(clampedTrials, std::memory_order_release);
    verify10Passed_.store(0U, std::memory_order_release);
    verify10FfMode_           = ffMode;
    verify10TrialUsedTurbo_   = false;
    verify10TrialStartMs_     = 0ULL;
    postRestartTurbo_         = false;
    postRestartHasFfTarget_   = false;
    postRestartSpliceAfter_   = false;
    postRestartFfTargetFrame_ = 0xFFFFFFFFU;
    paused_.store(false, std::memory_order_release);
    pausedFromRecording_.store(false, std::memory_order_release);
    pausedFromPlaying_.store(false, std::memory_order_release);
    slowFactor_.store(1U, std::memory_order_release);
    slowCadenceTick_          = 0ULL;
    warnedNativeChatOpen_     = false;
    verify10HasRef_           = false;
    verify10HasRefArena_      = false;
    verify10RefArenaFrame_    = 0xFFFFFFFFU;
    verify10CurArenaFrame_    = 0xFFFFFFFFU;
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
    verify10ArenaFrame_       = 0xFFFFFFFFU;
    std::string activeTape;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        activeTape = tapeName_;
        for (const auto& mk : tapeMarkers_) {
            if (mk.name == "arena_land" || mk.name == "arena") {
                verify10ArenaFrame_ = mk.frame;
                break;
            }
        }
    }
    const std::uint32_t fullLen  = !frames_.empty() ? frames_.size() : kDefaultVerify10Frames;
    verify10TargetFrames_        = (maxFramesOverride > 0U && maxFramesOverride < fullLen) ? maxFramesOverride : fullLen;
    verify10RefFpCheckActive_    = false;
    verify10RefFpDiffFound_      = false;
    verify10RefFpMatchedFrames_  = 0U;
    verify10RefFpTotalFrames_    = (verify10TargetFrames_ < frames_.size()) ? verify10TargetFrames_ : frames_.size();
    verify10RefFpFirstDiffFrame_ = 0U;
    verify10RefFpStatus_         = RefFpStatus::None;
    try {
        if (frames_.empty() || refFingerprints_.empty()) {
            verify10RefFpDetail_ = "not_loaded";
        } else if (refFingerprints_.size() != frames_.size()) {
            char szBuf[96]{};
            std::snprintf(szBuf, sizeof(szBuf), "size_mismatch(fp=%zu, tape=%u)",
                          refFingerprints_.size(), frames_.size());
            verify10RefFpDetail_ = szBuf;
        } else {
            verify10RefFpCheckActive_ = true;
            verify10RefFpDetail_      = "pending_trial1";
        }
    } catch (...) {
    }
    BeginRestartSequence(questId, PostRestartAction::Verify10, biqSetId);
    hasActiveInjectFrame_.store(false, std::memory_order_release);
    ApplyTurboState(mhMain, false);
    ApplyPauseRegisters(mhMain, false, 0);
    EnsureRngTakeoverEnabled(true);
    if (frames_.empty()) {
        SaveUserShortcutPageIfNeeded();
        SnapshotInitialUiStateIntoMeta();
    }
    mode_.store(static_cast<std::uint8_t>(EngineMode::Verify10), std::memory_order_release);
    const TasInputCoverageStats cov = ComputeInputCoverageStats(frames_);
    const char* rngStr = HostSupportsEngineMode(host_) ? RngModeName(host_->GetEngineMode()) : "N/A";
    if (host_ && host_->ChatPrintfAsync) {
        host_->ChatPrintfAsync(
            "[tas] verify started: %u restarts on Q%u (%uF/trial, %s, ff=%s, rng=%s | pad=%u cmd=%u kbm=%u hotbar=%u mouse=%u cam=%u)...",
            clampedTrials, restartQuestId_, verify10TargetFrames_,
            frames_.empty() ? "neutral Camp" : activeTape.c_str(),
            VerifyFfModeName(verify10FfMode_),
            rngStr, cov.padFrames, cov.cmdFrames, cov.kbmFullFrames,
            cov.hotbarFrames, cov.mouseFrames, cov.camFrames);
    }
    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] verify started: %u restarts on Q%u (%uF/trial, tape='%s', ff=%s, rng=%s | pad=%u cmd=%u kbm=%u hotbar=%u mouse=%u cam=%u)",
                   clampedTrials, restartQuestId_, verify10TargetFrames_,
                   frames_.empty() ? "neutral" : activeTape.c_str(),
                   VerifyFfModeName(verify10FfMode_),
                   rngStr, cov.padFrames, cov.cmdFrames, cov.kbmFullFrames,
                   cov.hotbarFrames, cov.mouseFrames, cov.camFrames);
    }
}

void TasEngine::AbortRestartOnMainThread(std::uintptr_t mhMain,
                                         const char* abortStatusTag,
                                         const char* reasonDetail) noexcept {
    const bool wasVerify = verify10Active_.load(std::memory_order_acquire);
    const bool wasWarmup = (GetPostRestartAction() == PostRestartAction::AutoVerifyWarmup);
    const HubWarmupContext warmCtx = hubWarmupCtx_;
    ClearHubWarmupContext();
    const bool isVerifyWarmup =
        wasWarmup && (warmCtx.continuation == HubWarmupContinuation::Verify10 || warmCtx.fromDevAutoVerify);
    autoRecActive_ = false;
    autoRecActiveAtomic_.store(false, std::memory_order_release);
    restartExternalBiq_     = false;
    prevRecBiqRestartStage_ = 0;
    extBiqHubIdleSinceMs_   = 0ULL;
    questMismatchSinceMs_   = 0ULL;
    restartUseTapeCgPolicy_ = false;
    SetRestartStage(RestartStage::None);
    verify10Active_.store(false, std::memory_order_release);
    if (wasVerify || isVerifyWarmup) {
        std::string statusTag;
        try {
            const char* rawTag = abortStatusTag ? abortStatusTag : "ABORTED_RESTART";
            if (isVerifyWarmup && !wasVerify) {
                const char* suffix = (std::strncmp(rawTag, "ABORTED_", 8U) == 0) ? (rawTag + 8U) : rawTag;
                statusTag = std::string("ABORTED_WARMUP_") + suffix;
                verify10ReportLines_.push_back(
                    std::string("[abort] Warmup quest entry failed: ") + (reasonDetail ? reasonDetail : "restart aborted"));
            } else {
                statusTag = rawTag;
                verify10ReportLines_.push_back(
                    std::string("[abort] ") + (reasonDetail ? reasonDetail : "restart aborted"));
            }
        } catch (...) {
        }
        WriteVerify10ReportFile(false, statusTag.empty() ? "ABORTED_RESTART" : statusTag.c_str());
    }
    RestoreAllEngineOverrides(mhMain);
    mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
#if TAS_DEV_TOOLS
    if (wasVerify || (wasWarmup && warmCtx.fromDevAutoVerify)) {
        TriggerAutoVerifyExitIfArmed(mhMain, false,
                                     (wasWarmup && !wasVerify)
                                         ? "ABORTED_WARMUP"
                                         : (abortStatusTag ? abortStatusTag : "ABORTED_RESTART"));
    }
#endif
}

bool TasEngine::ComputeRestartEarlyCtrlAnchor(PostRestartAction postAction) const noexcept {
    switch (postAction) {
        case PostRestartAction::Record:
            return true; // All new recordings latch on the true first controllable frame (`f0_anchor = "ctrl"`).
        case PostRestartAction::AutoVerifyWarmup:
            return false; // Warmup settles cleanly past fade-out before launching second QuickReset hop.
        case PostRestartAction::Play: {
            std::lock_guard<std::mutex> lk(stateMx_);
            return IsEarlyCtrlF0Anchor(tapeMeta_.f0Anchor);
        }
        case PostRestartAction::Pause:
        case PostRestartAction::Verify10: {
            if (frames_.empty()) {
                return true; // Blank `Restart F0` / neutral verify uses early controllable F0.
            }
            std::lock_guard<std::mutex> lk(stateMx_);
            return IsEarlyCtrlF0Anchor(tapeMeta_.f0Anchor);
        }
    }
    return false;
}

void TasEngine::BeginRestartSequence(std::uint32_t questId,
                                     PostRestartAction postAction,
                                     std::int32_t biqSetId) noexcept {
    ResetFreeCamTransientOnMainThread(/*clearSimTaint=*/true, /*emitCameraCut=*/true);
    SetKernelAutoReseedSuppressed(true);
    restartRecAutoReseedRolled_ = false;
    restartQuestId_            = questId;
    restartRequestedBiqSetId_   = biqSetId;
    restartResolvedBiqSetId_    = kBiqSetSkip;
    try { restartResolvedBiqSetName_.clear(); } catch (...) {}
    restartLoadoutPrepared_     = false;
    embeddedHubSettlePending_   = false;
    embeddedHubSettleStartMs_   = 0ULL;
    restartHubPouchRefillOnly_  = false;
    restartHubRefillItemStore_  = 0;
    restartHubRefillFood_       = 0;
    restartHubRefillLinkRadial_ = false;
    restartExternalBiq_         = false;
    sawHubReturnLeave_         = false;
    prevRecBiqRestartStage_    = 0;
    hubLoadoutSettleStartMs_   = 0ULL;
    extBiqHubIdleSinceMs_      = 0ULL;
    questMismatchSinceMs_      = 0ULL;
    restartUseEarlyCtrlAnchor_ = ComputeRestartEarlyCtrlAnchor(postAction);
    {
        const bool hasTape = !frames_.empty();
        const bool replayTapePolicy =
            (postAction == PostRestartAction::Play) ||
            ((postAction == PostRestartAction::Verify10 || postAction == PostRestartAction::Pause) && hasTape);
        const bool syncTapeFpsNow =
            replayTapePolicy || (postAction == PostRestartAction::AutoVerifyWarmup && hasTape);
        if (syncTapeFpsNow) {
            std::lock_guard<std::mutex> lk(stateMx_);
            const float tfps = SanitizeTargetFps(tapeMeta_.fps);
            tapeMeta_.fps = tfps;
            targetFps_.store(tfps, std::memory_order_release);
            restartUseTapeCgPolicy_      = replayTapePolicy;
            restartTapeCgAutoSkip_       = tapeMeta_.cgAutoSkip;
            restartTapeCgSkipDelayTicks_ = tapeMeta_.cgSkipDelayTicks;
        } else {
            restartUseTapeCgPolicy_      = false;
            restartTapeCgAutoSkip_       = true;
            restartTapeCgSkipDelayTicks_ = 0U;
        }
    }
    SetPostRestartAction(postAction);
    SetRestartStage(RestartStage::IssueRequest);
    restartInProgress_.store(true, std::memory_order_release);
    lastAutoSkipPulseTick_        = 0ULL;
    lastAutoSkipLogPath_          = 0;
    lastSkippableCgPollTick_      = 0ULL;
    lastSkippableCgActive_        = false;
    preF0CgSkippableTicks_        = 0U;
    preF0CgCurTickIndex_          = 0U;
    preF0CgManualSkipped_         = false;
    preF0CgManualSkipDelayTicks_  = 0U;
    restartStartMs_            = ::GetTickCount64();
    restartInactiveMs_         = 0ULL;
    restartReqId_              = 0ULL;
    restartCmdIssuedMs_        = 0ULL;
    restartNextRetryMs_        = 0ULL;
    restartCmdResult_          = BETTERINQ_PENDING;
    restartRetryCount_         = 0U;
    restartAbortRetryCount_    = 0U;
    restartCmdDone_            = false;
    preRestartInQuest_         = false;
    restartWaitLogged_         = false;
    restartStage1NudgeSent_    = false;
    sawRestartActive_          = false;
    sawRestartLeave_           = false;
    sawLoadingAfterLeave_      = false;
    sawLoadingFallToZero_      = false;
    sawSolidLoadingAfterLeave_ = false;
    sawSolidLoadingExit_       = false;
    prevCmdAllowed_            = false;
    warnedNativeChatOpen_      = false;
}


} // namespace tas
