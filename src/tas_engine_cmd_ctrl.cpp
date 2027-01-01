#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

void TasEngine::EnqueuePendingCmd(const PendingCmd& cmd) {
    std::lock_guard<std::mutex> lk(stateMx_);
    pendingCmds_.push_back(cmd);
}

void TasEngine::EnqueueUiCmd(const TasPendingCmd& cmd) noexcept {
    try {
        std::lock_guard<std::mutex> lk(stateMx_);
        pendingCmds_.push_back(cmd);
    } catch (...) {
        return;
    }
    shmDirty_.store(true, std::memory_order_release);
}

#if TAS_UNIT_TESTS_ENABLED
std::vector<TasPendingCmd> TasEngine::DrainPendingCmdsForTest() noexcept {
    std::vector<TasPendingCmd> out;
    try {
        std::lock_guard<std::mutex> lk(stateMx_);
        out.swap(pendingCmds_);
    } catch (...) {
    }
    return out;
}
#endif

void TasEngine::CancelRewindTransientOnMainThread() noexcept {
    pendingRewindOp_          = PendingRewindOp::None;
    rewindUnfrozeForBoundary_ = false;
    rewindCatchupActive_      = false;
    rewindSpliceAfter_        = false;
    rewind_.SetCatchupActive(false);
}

void TasEngine::ProcessPendingActionOnMainThread(std::uintptr_t mhMain) noexcept {
    std::vector<PendingCmd> batch;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        if (pendingCmds_.empty()) return;
        batch.swap(pendingCmds_);
    }

    auto clearManualAutoVerify = [&]() noexcept {
#if TAS_DEV_TOOLS
        autoVerifyArmed_.store(false, std::memory_order_release);
        autoVerifyExitOnComplete_     = false;
        autoVerifyAutoSkipCgOverride_ = false;
        autoVerifyReadySinceMs_       = 0ULL;
#endif
        verify10RequireRefFp_         = false;
    };

    auto copyTapeNameLocked = [&]() -> std::string {
        std::lock_guard<std::mutex> lk(stateMx_);
        return tapeName_;
    };

    for (const PendingCmd& cmd : batch) {
    switch (cmd.kind) {
        case PendingCmdKind::Stop: {
            CancelCondStepInternal();
            FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/true);
            AutoSaveRecordedTapeOnMainThread("stop");
            recSawInQuest_ = false;
            recSawClear_   = false;
            recSawFail_    = false;
            if (verify10Active_.load(std::memory_order_acquire) &&
                verify10Trial_.load(std::memory_order_acquire) > 0U) {
                WriteVerify10ReportFile(true, "STOPPED");
            }
            verify10Active_.store(false, std::memory_order_release);
            clearManualAutoVerify();
            restartExternalBiq_     = false;
            prevRecBiqRestartStage_ = -1;
            SetRestartStage(RestartStage::None);
            ClearHubWarmupContext();
            ResetPlayUlpDriftTrackers();
            latchReleasePending_.store(false, std::memory_order_release);
            hasPrevPlaySnap_     = false;
            hasActiveInjectFrame_.store(false, std::memory_order_release);
            if (determinismActive_.load(std::memory_order_acquire) ||
                wwiseQ1MaxUsed_.load(std::memory_order_acquire) > 0U ||
                wwiseQ1DropCount_.load(std::memory_order_acquire) > 0ULL ||
                renderSkipCtrl_.WwiseSkippedCount() > 0ULL) {
                LogWwiseHealthOnMainThread("stop");
            }
            CancelRewindTransientOnMainThread();
            rewind_.ClearAll("stop");
            RestoreAllEngineOverrides(mhMain);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
            if (host_ && host_->ChatPrintAsync) {
                host_->ChatPrintAsync(MhwRng_HostIsEnglish(host_) ? "[tas] Stopped (IDLE)." : u8"[tas] 已停止 (IDLE)。");
            }
            break;
        }
        case PendingCmdKind::AbortRecord: {
            CancelCondStepInternal();
            // Discard ALL unsaved recording/in-flight state WITHOUT overwriting disk `.mtas` / `.fp.bin`!
            FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/false);
            hasUnsavedRecording_.store(false, std::memory_order_release);
            hasUnsavedEdits_.store(false, std::memory_order_release);
            splicedRecording_       = false;
            recSawInQuest_          = false;
            recSawClear_            = false;
            recSawFail_             = false;
            lastTickWasActiveSim_   = false;
            lastTickWasRecording_   = false;
            lastTickWasPlaying_     = false;
            lastTickWasLatchStep_   = false;
            recTickFrame_           = TasFrame{};
            verify10Active_.store(false, std::memory_order_release);
            clearManualAutoVerify();
            restartExternalBiq_     = false;
            prevRecBiqRestartStage_ = -1;
            SetRestartStage(RestartStage::None);
            ClearHubWarmupContext();
            ResetPlayUlpDriftTrackers();
            latchReleasePending_.store(false, std::memory_order_release);
            hasPrevPlaySnap_        = false;
            hasActiveInjectFrame_.store(false, std::memory_order_release);
            CancelRewindTransientOnMainThread();
            rewind_.ClearAll("abort_record");
            RestoreAllEngineOverrides(mhMain);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);

            const std::string curName = copyTapeNameLocked();
            bool reloaded = false;
            const std::string diskPath = BuildTapeBasePathFromClean(tasDir_, curName) + ".mtas";
            if (!curName.empty() && FileExistsNonEmptyA(diskPath)) {
                reloaded = LoadTapeOnMainThread(curName, nullptr);
            } else {
                frames_.clear();
                frameCount_.store(0U, std::memory_order_release);
                recFingerprints_.clear();
                recFpCount_.store(0U, std::memory_order_release);
                recSnaps_.clear();
                tapeEditGen_.fetch_add(1ULL, std::memory_order_acq_rel);
            }
            shmDirty_.store(true, std::memory_order_release);
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Aborted recording (discarded unsaved frames; disk '%s' untouched%s).",
                           curName.c_str(), reloaded ? ", reloaded original" : "");
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] Aborted recording (discarded unsaved frames; disk '%s' untouched%s).",
                                       curName.c_str(), reloaded ? ", reloaded original" : "");
            }
            break;
        }
        case PendingCmdKind::RebaselineFp: {
            std::string okMsg, errMsg;
            if (!RebaselineFpOnMainThread(&okMsg, &errMsg)) {
                if (host_ && host_->ChatPrintfAsync) {
                    host_->ChatPrintfAsync("[tas] Re-baseline failed: %s", errMsg.c_str());
                }
            }
            break;
        }
        case PendingCmdKind::Pause: {
            CancelCondStepInternal();
            const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
            if (curM == EngineMode::Restarting || curM == EngineMode::Verify10 ||
                GetRestartStage() != RestartStage::None) {
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot pause while restarting or running verify.");
                }
                break;
            }
            ApplyTurboState(mhMain, false);
            EnsureSingleThreadEnabled(mhMain);
            SetKernelAutoReseedSuppressed(true);
            paused_.store(true, std::memory_order_release);
            // Preserve pausedFromRecording_/pausedFromPlaying_ if already Paused (P1-1)
            if (curM != EngineMode::Paused) {
                pausedFromRecording_.store(curM == EngineMode::Recording, std::memory_order_release);
                pausedFromPlaying_.store(curM == EngineMode::Playing, std::memory_order_release);
            }
            pendingAutoPause_ = false;
            hasFfTarget_.store(false, std::memory_order_release);
            CancelRewindTransientOnMainThread();
            ApplyPauseRegisters(mhMain, true, 0);
            ffMtCtrl_.ResetAutoTransient();
            ffMtAutoTiming_.Clear();
            mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
            break;
        }
        case PendingCmdKind::Resume: {
            CancelCondStepInternal();
            const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
            if (GetRestartStage() == RestartStage::None &&
                (rewind_.IsCatchupActive() || rewindCatchupActive_ || pendingRewindOp_ != PendingRewindOp::None)) {
                CancelRewindTransientOnMainThread();
                ApplyTurboState(mhMain, false);
                hasFfTarget_.store(false, std::memory_order_release);
                pendingAutoPause_ = false;
                ffMtCtrl_.ResetAutoTransient();
                ffMtAutoTiming_.Clear();
                shmDirty_.store(true, std::memory_order_release);
                if (curM == EngineMode::Playing) {
                    break;
                }
            }
            if (curM != EngineMode::Paused || GetRestartStage() != RestartStage::None) {
                break;
            }
            paused_.store(false, std::memory_order_release);
            pendingAutoPause_ = false;
            ApplyPauseRegisters(mhMain, false, 0);
            ffMtCtrl_.ResetAutoTransient();
            ffMtAutoTiming_.Clear();
            const std::uint32_t curF = curFrame_.load(std::memory_order_acquire);
            if (pausedFromRecording_.load(std::memory_order_acquire)) {
                pausedFromRecording_.store(false, std::memory_order_release);
                pausedFromPlaying_.store(false, std::memory_order_release);
                mode_.store(static_cast<std::uint8_t>(EngineMode::Recording), std::memory_order_release);
            } else if ((pausedFromPlaying_.load(std::memory_order_acquire) || curF < frames_.size()) &&
                       !frames_.empty() && curF < frames_.size()) {
                pausedFromPlaying_.store(false, std::memory_order_release);
                mode_.store(static_cast<std::uint8_t>(EngineMode::Playing), std::memory_order_release);
            } else {
                CancelRewindTransientOnMainThread();
                rewind_.ClearAll("resume_idle");
                RestoreAllEngineOverrides(mhMain);
                mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
            }
            break;
        }
        case PendingCmdKind::Step: {
            CancelCondStepInternal();
            const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
            if (curM == EngineMode::Restarting || curM == EngineMode::Verify10 ||
                GetRestartStage() != RestartStage::None) {
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot step while restarting or running verify.");
                }
                break;
            }
            const std::int32_t n = static_cast<std::int32_t>(
                (cmd.argU32 == 0U) ? 1U : ((cmd.argU32 > 600U) ? 600U : cmd.argU32));
            ApplyTurboState(mhMain, false);
            EnsureSingleThreadEnabled(mhMain);
            SetKernelAutoReseedSuppressed(true);
            paused_.store(true, std::memory_order_release);
            // If stepping directly from Recording/Playing/Idle, capture origin and transition to Paused (P1-1).
            // If already Paused with a loaded tape ahead of curFrame_ and neither origin flag set (e.g. after
            // exact-keyframe rewind or LoadSlot), infer pausedFromPlaying_ = true (matching Resume semantics).
            if (curM != EngineMode::Paused) {
                pausedFromRecording_.store(curM == EngineMode::Recording, std::memory_order_release);
                pausedFromPlaying_.store(curM == EngineMode::Playing, std::memory_order_release);
                mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
            } else if (!pausedFromRecording_.load(std::memory_order_acquire) &&
                       !pausedFromPlaying_.load(std::memory_order_acquire) &&
                       !frames_.empty() &&
                       curFrame_.load(std::memory_order_acquire) < frames_.size()) {
                pausedFromPlaying_.store(true, std::memory_order_release);
            }
            pendingAutoPause_ = false;
            hasFfTarget_.store(false, std::memory_order_release);
            CancelRewindTransientOnMainThread();
            ApplyPauseRegisters(mhMain, true, n);
            ffMtCtrl_.ResetAutoTransient();
            ffMtAutoTiming_.Clear();
            break;
        }
        case PendingCmdKind::StartRec: {
            bool inQuestRec = false;
            std::uint32_t qidRec = 0U;
            std::uintptr_t plRec = 0U;
            PollRestartWorldState(inQuestRec, qidRec, plRec);
            if (CheckMultiplayerQuestNow(inQuestRec)) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] StartRec rejected: multiplayer quest active (solo only).");
                }
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot record in multiplayer quest (solo only).");
                }
                break;
            }
            CancelCondStepInternal();
            clearManualAutoVerify();
            FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/true);
            AutoSaveRecordedTapeOnMainThread("new_record");
            std::string activeName;
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                if (!cmd.argStr.empty()) {
                    tapeName_ = cmd.argStr;
                }
                activeName        = tapeName_;
                tapeMeta_         = TasTapeMeta{};
                tapeMarkers_.clear();
                tapeMeta_.questId = qidRec;
                tapeMeta_.fps     = GetTargetFps();
                firstDivergence_  = TasFingerprintDiff{};
                hasFirstDivergence_.store(false, std::memory_order_release);
            }
            verify10Active_.store(false, std::memory_order_release);
            restartExternalBiq_     = false;
            {
                BetterINQ_Status curBiSt{};
                prevRecBiqRestartStage_ = (betterInq_.IsConnected() && betterInq_.GetStatus(curBiSt))
                                            ? curBiSt.restartStage
                                            : -1;
            }
            SetRestartStage(RestartStage::None);
            paused_.store(false, std::memory_order_release);
            pausedFromRecording_.store(false, std::memory_order_release);
            pausedFromPlaying_.store(false, std::memory_order_release);
            pendingAutoPause_ = false;
            hasFfTarget_.store(false, std::memory_order_release);
            ffTargetFrame_.store(0U, std::memory_order_release);
            slowFactor_.store(1U, std::memory_order_release);
            slowCadenceTick_ = 0ULL;
            ApplyTurboState(mhMain, false);
            ApplyPauseRegisters(mhMain, false, 0);
            SaveUserRngProfileIfNeeded();
            EnsureSingleThreadEnabled(mhMain);
            EnsureRngTakeoverEnabled(true);
            (void)RollRandomMasterSeedIfAutoReseedEnabledOnMainThread("start_rec");
            ApplyTapeRngFallbackBeforeRecordOnMainThread(activeName);
            ResetRngPluginsRuntimeOnMainThread();
            SaveUserShortcutPageIfNeeded();
            SnapshotInitialUiStateIntoMeta();
            SnapshotLiveRngProfileIntoMeta(/*isFrame0Latch=*/false);
            SnapshotBetterInqIntoTapeMetaOnMainThread(cmd.argI32);
            ResetInputPlaybackTrackers();
            ClearEditUndoStacksOnMainThread();
            frames_.clear();
            frameCount_.store(0U, std::memory_order_release);
            recFingerprints_.clear();
            recFpCount_.store(0U, std::memory_order_release);
            recSnaps_.clear();
            hasPrevPlaySnap_      = false;
            hasUnsavedRecording_.store(false, std::memory_order_release);
            hasUnsavedEdits_.store(false, std::memory_order_release);
            splicedRecording_     = false;
            recSawInQuest_        = inQuestRec;
            recSawClear_          = false;
            recSawFail_           = false;
            autoRecQuestId_       = qidRec;
            curFrame_.store(0U, std::memory_order_release);
            virtualClockAnchored_ = false;
            warnedNativeChatOpen_ = false;
            ffMtCtrl_.ResetAutoSession();
            ffMtAutoTiming_.Clear();
            CancelRewindTransientOnMainThread();
            rewind_.ClearAll("start_rec");
            ResetFreeCamTransientOnMainThread(/*clearSimTaint=*/true, /*emitCameraCut=*/true);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Recording), std::memory_order_release);
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Main-thread StartRec active (tape='%s', rng=%s)",
                           activeName.c_str(),
                           HostSupportsEngineMode(host_) ? RngModeName(host_->GetEngineMode()) : "N/A");
            }
            NotifyManualRecordOverridesAutoRecOnMainThread(activeName);
            break;
        }
        case PendingCmdKind::StartPlay: {
            CancelCondStepInternal();
            clearManualAutoVerify();
            FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/true);
            AutoSaveRecordedTapeOnMainThread("play");
            if (!cmd.argStr.empty()) {
                std::string loadErr;
                if (!LoadTapeOnMainThread(cmd.argStr, &loadErr)) {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_, "[tas] StartPlay load '%s' FAILED: %s", cmd.argStr.c_str(), loadErr.c_str());
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync("[tas] Load '%s' failed: %s", cmd.argStr.c_str(), loadErr.c_str());
                    }
                    break;
                }
            }
            if (frames_.empty()) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] StartPlay aborted: 0 frames loaded.");
                }
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot play: no frames loaded.");
                }
                break;
            }
            verify10Active_.store(false, std::memory_order_release);
            restartExternalBiq_     = false;
            {
                BetterINQ_Status curBiSt{};
                prevRecBiqRestartStage_ = (betterInq_.IsConnected() && betterInq_.GetStatus(curBiSt))
                                            ? curBiSt.restartStage
                                            : -1;
            }
            SetRestartStage(RestartStage::None);
            paused_.store(false, std::memory_order_release);
            pausedFromRecording_.store(false, std::memory_order_release);
            pausedFromPlaying_.store(false, std::memory_order_release);
            pendingAutoPause_ = false;
            slowFactor_.store(1U, std::memory_order_release);
            slowCadenceTick_  = 0ULL;
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                targetFps_.store(SanitizeTargetFps(tapeMeta_.fps), std::memory_order_release);
                firstDivergence_ = TasFingerprintDiff{};
                hasFirstDivergence_.store(false, std::memory_order_release);
            }
            recFingerprints_.clear();
            recFpCount_.store(0U, std::memory_order_release);
            recSnaps_.clear();
            hasPrevPlaySnap_      = false;
            ApplyPauseRegisters(mhMain, false, 0);
            EnsureSingleThreadEnabled(mhMain);
            EnsureRngTakeoverEnabled(true);
            ApplyTapeInitialUiState();
            ApplyTapeRngProfileOnMainThread();
            ResetInputPlaybackTrackers();
            curFrame_.store(0U, std::memory_order_release);
            virtualClockAnchored_ = false;
            warnedNativeChatOpen_ = false;
            if (cmd.argBool) {
                hasFfTarget_.store(cmd.argBool2, std::memory_order_release);
                ffTargetFrame_.store(cmd.argBool2 ? cmd.argU32 : 0U, std::memory_order_release);
                ApplyTurboState(mhMain, true);
            } else {
                hasFfTarget_.store(false, std::memory_order_release);
                ffTargetFrame_.store(0U, std::memory_order_release);
                ApplyTurboState(mhMain, false);
            }
            ffMtCtrl_.ResetAutoSession();
            ffMtAutoTiming_.Clear();
            CancelRewindTransientOnMainThread();
            rewind_.ClearAll("start_play");
            ResetFreeCamTransientOnMainThread(/*clearSimTaint=*/true, /*emitCameraCut=*/true);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Playing), std::memory_order_release);
            if (host_ && host_->Log) {
                const std::string activeTape = copyTapeNameLocked();
                host_->Log(selfId_, "[tas] Main-thread StartPlay active (tape='%s', %uF)",
                           activeTape.c_str(), frames_.size());
            }
            break;
        }
        case PendingCmdKind::Restart: {
            if (GetRestartStage() != RestartStage::None) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Ignored Restart(%s) while restart is already in progress (stage=%d).",
                               PostRestartActionName(cmd.postAction), static_cast<int>(GetRestartStage()));
                }
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Restart already in progress — wait for Frame 0 or Stop first.");
                }
                break;
            }
            // Issue 1B (#126/#127): NEVER invoke BetterINQ::RequestRestart during Quest Clear countdown /
            // Reward / Settlement screen (BetterINQ 0x180011E94 skips countdown straight into Reward screen
            // and drops restartStage=0, causing a 5.4s input-lockout retry storm!). Preserve current state.
            {
                BetterINQ_Status endBiSt{};
                const bool gotEndBiSt = betterInq_.IsConnected() && betterInq_.GetStatus(endBiSt);
                std::uint32_t eState = 0U, eStatus = 0U, eEndRes = 0U;
                if (ReadQuestEndedStateSEH(exeBase_, exeEnd_, gotEndBiSt, endBiSt, &eState, &eStatus, &eEndRes)) {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] Restart(%s) rejected: quest clear/reward screen active (st=%u/%u/%u, biqStage=%u).",
                                   PostRestartActionName(cmd.postAction), eState, eStatus, eEndRes,
                                   gotEndBiSt ? endBiSt.stage : 0U);
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        if (MhwRng_HostIsEnglish(host_)) {
                            host_->ChatPrintfAsync(
                                "[tas] Cannot restart during quest clear/reward screen (st=%u/%u/%u) — finish settlement or return to Hub first.",
                                eState, eStatus, eEndRes);
                        } else {
                            host_->ChatPrintfAsync(
                                u8"[tas] 任务结算/领奖阶段不能重开 (st=%u/%u/%u) — 请先领取奖励或返回据点。",
                                eState, eStatus, eEndRes);
                        }
                    }
                    break;
                }
            }
            if (cmd.postAction == PostRestartAction::Record) {
                bool inQuestRst = false;
                std::uint32_t qidRst = 0U;
                std::uintptr_t plRst = 0U;
                PollRestartWorldState(inQuestRst, qidRst, plRst);
                if (CheckMultiplayerQuestNow(inQuestRst)) {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_, "[tas] Restart(Record) rejected: multiplayer quest active (solo only).");
                    }
                    if (host_ && host_->ChatPrintAsync) {
                        host_->ChatPrintAsync("[tas] Cannot record in multiplayer quest (solo only).");
                    }
                    break;
                }
            }
            CancelCondStepInternal();
            clearManualAutoVerify();
            FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/true);
            if (cmd.postAction == PostRestartAction::Record) {
                AutoSaveRecordedTapeOnMainThread("new_record");
                std::string recTargetName;
                {
                    std::lock_guard<std::mutex> lk(stateMx_);
                    if (!cmd.argStr.empty()) {
                        tapeName_ = cmd.argStr;
                    }
                    recTargetName = tapeName_;
                }
                SaveUserRngProfileIfNeeded();
                ApplyTapeRngFallbackBeforeRecordOnMainThread(recTargetName);
            } else {
                AutoSaveRecordedTapeOnMainThread(
                    (cmd.postAction == PostRestartAction::Play) ? "play" : "restart");
                if (cmd.postAction == PostRestartAction::Play && !cmd.argStr.empty()) {
                    std::string loadErr;
                    if (!LoadTapeOnMainThread(cmd.argStr, &loadErr)) {
                        if (host_ && host_->Log) {
                            host_->Log(selfId_, "[tas] Restart-Play load '%s' FAILED: %s",
                                       cmd.argStr.c_str(), loadErr.c_str());
                        }
                        if (host_ && host_->ChatPrintfAsync) {
                            host_->ChatPrintfAsync("[tas] Load '%s' failed: %s", cmd.argStr.c_str(), loadErr.c_str());
                        }
                        break;
                    }
                }
                if (cmd.postAction == PostRestartAction::Play && frames_.empty()) {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_, "[tas] Restart-Play aborted: 0 frames loaded.");
                    }
                    if (host_ && host_->ChatPrintAsync) {
                        host_->ChatPrintAsync("[tas] Cannot play: no frames loaded.");
                    }
                    break;
                }
            }
            bool wantPostTurbo      = false;
            bool wantPostTarget     = false;
            std::uint32_t postFrame = 0U;
            if (cmd.postAction == PostRestartAction::Play && cmd.argBool) {
                wantPostTurbo = true;
                if (!cmd.argStr2.empty()) {
                    std::uint32_t mkFrame = 0U;
                    bool foundMk = false;
                    std::string curTapeCopy;
                    {
                        std::lock_guard<std::mutex> lk(stateMx_);
                        foundMk     = ResolveMarkerFrameLocked(cmd.argStr2.c_str(), mkFrame);
                        curTapeCopy = tapeName_;
                    }
                    if (!foundMk) {
                        if (host_ && host_->Log) {
                            host_->Log(selfId_, "[tas] Restart-FF aborted: marker '%s' not found in '%s'",
                                       cmd.argStr2.c_str(), curTapeCopy.c_str());
                        }
                        if (host_ && host_->ChatPrintfAsync) {
                            host_->ChatPrintfAsync("[tas] FF marker '%s' not found in tape '%s'.",
                                                   cmd.argStr2.c_str(), curTapeCopy.c_str());
                        }
                        break;
                    }
                    // Preserve Frame-0 markers cleanly (P2-1)
                    wantPostTarget = true;
                    postFrame      = mkFrame;
                } else if (cmd.argBool2) {
                    wantPostTarget = true;
                    postFrame      = cmd.argU32_2;
                }
            }
            const bool isVer = (cmd.postAction == PostRestartAction::Verify10);
            verify10Active_.store(isVer, std::memory_order_release);
            // Replay quest-ID authority (#175/#180): once the replay tape is loaded, ALWAYS prefer
            // its `[meta] quest_id` over a stale caller `cmd.argU32` (a tape recorded on Q651 can
            // never validly replay on Q66845). Record & Pause ("Restart F0") keep caller `cmd.argU32`.
            std::uint32_t effectiveQuestId = cmd.argU32;
            if (cmd.postAction == PostRestartAction::Play) {
                std::uint32_t tapeQid = 0U;
                {
                    std::lock_guard<std::mutex> lk(stateMx_);
                    tapeQid = tapeMeta_.questId;
                }
                if (tapeQid > 0U) {
                    if (cmd.argU32 > 0U && cmd.argU32 != tapeQid && host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] WARNING: Restart-Play using tape quest_id Q%u (overriding mismatched caller Q%u)",
                                   tapeQid, cmd.argU32);
                    }
                    effectiveQuestId = tapeQid;
                }
            }
            bool           inQNow = false;
            std::uint32_t  qidNow = 0U;
            std::uintptr_t plNow  = 0U;
            PollRestartWorldState(inQNow, qidNow, plNow);
            if (effectiveQuestId == 0U && inQNow && qidNow >= 101U) {
                effectiveQuestId = qidNow;
            }
            ClearHubWarmupContext();
            const bool useHubWarmupPlay =
                (cmd.postAction == PostRestartAction::Play) &&
                !inQNow &&
                hubWarmupQuickReset_.load(std::memory_order_acquire) &&
                betterInq_.IsConnected() &&
                !frames_.empty() &&
                !refFingerprints_.empty();
            if (useHubWarmupPlay) {
                hubWarmupCtx_.continuation      = HubWarmupContinuation::Play;
                hubWarmupCtx_.questId           = effectiveQuestId;
                hubWarmupCtx_.postTurbo         = wantPostTurbo;
                hubWarmupCtx_.postHasFfTarget   = wantPostTarget;
                hubWarmupCtx_.postSpliceAfter   = false;
                hubWarmupCtx_.postFfTargetFrame = postFrame;
                BeginRestartSequence(effectiveQuestId, PostRestartAction::AutoVerifyWarmup, cmd.argI32);
                postRestartTurbo_         = false;
                postRestartHasFfTarget_   = false;
                postRestartSpliceAfter_   = false;
                postRestartFfTargetFrame_ = 0xFFFFFFFFU;
            } else {
                BeginRestartSequence(effectiveQuestId, cmd.postAction, cmd.argI32);
                postRestartTurbo_         = wantPostTurbo;
                postRestartHasFfTarget_   = wantPostTarget;
                postRestartSpliceAfter_   = false;
                postRestartFfTargetFrame_ = postFrame;
            }
            hasFfTarget_.store(false, std::memory_order_release);
            ffTargetFrame_.store(0U, std::memory_order_release);
            pendingAutoPause_         = false;
            paused_.store(false, std::memory_order_release);
            pausedFromRecording_.store(false, std::memory_order_release);
            pausedFromPlaying_.store(false, std::memory_order_release);
            slowFactor_.store(1U, std::memory_order_release);
            slowCadenceTick_          = 0ULL;
            // MANDATORY PRECONDITION (#9 #5, #129): unfreeze sMain, disable Turbo & disarm input overrides BEFORE RequestRestart
            CancelRewindTransientOnMainThread();
            rewind_.ClearAll("restart");
            hasActiveInjectFrame_.store(false, std::memory_order_release);
            ApplyTurboState(mhMain, false);
            ApplyPauseRegisters(mhMain, false, 0);
            mode_.store(static_cast<std::uint8_t>(
                isVer ? EngineMode::Verify10 : EngineMode::Restarting),
                std::memory_order_release);
            if (host_ && host_->Log) {
                const std::string activeTape = copyTapeNameLocked();
                host_->Log(selfId_, "[tas] Main-thread Restart queued (Q%u, post=%s, tape='%s', postTurbo=%d, tgt=%s%u)",
                           restartQuestId_, PostRestartActionName(GetPostRestartAction()), activeTape.c_str(),
                           postRestartTurbo_ ? 1 : 0,
                           postRestartHasFfTarget_ ? "F" : "full/",
                           postRestartHasFfTarget_ ? postRestartFfTargetFrame_ : 0U);
            }
            if (cmd.postAction == PostRestartAction::Record) {
                NotifyManualRecordOverridesAutoRecOnMainThread(copyTapeNameLocked());
            }
            break;
        }
        case PendingCmdKind::Verify10: {
            if (GetRestartStage() != RestartStage::None) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Ignored Verify10 while restart is already in progress (stage=%d).",
                               static_cast<int>(GetRestartStage()));
                }
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Restart already in progress — wait for Frame 0 or Stop first.");
                }
                break;
            }
            {
                BetterINQ_Status endBiSt{};
                const bool gotEndBiSt = betterInq_.IsConnected() && betterInq_.GetStatus(endBiSt);
                std::uint32_t eState = 0U, eStatus = 0U, eEndRes = 0U;
                if (ReadQuestEndedStateSEH(exeBase_, exeEnd_, gotEndBiSt, endBiSt, &eState, &eStatus, &eEndRes)) {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] Verify10 rejected: quest clear/reward screen active (st=%u/%u/%u, biqStage=%u).",
                                   eState, eStatus, eEndRes, gotEndBiSt ? endBiSt.stage : 0U);
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        if (MhwRng_HostIsEnglish(host_)) {
                            host_->ChatPrintfAsync(
                                "[tas] Cannot start verify during quest clear/reward screen (st=%u/%u/%u) — finish settlement or return to Hub first.",
                                eState, eStatus, eEndRes);
                        } else {
                            host_->ChatPrintfAsync(
                                u8"[tas] 任务结算/领奖阶段不能开始验证 (st=%u/%u/%u) — 请先领取奖励或返回据点。",
                                eState, eStatus, eEndRes);
                        }
                    }
                    break;
                }
            }
            CancelCondStepInternal();
            clearManualAutoVerify();
            FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/true);
            AutoSaveRecordedTapeOnMainThread("verify10");
            if (!cmd.argStr.empty()) {
                std::string loadErr;
                if (!LoadTapeOnMainThread(cmd.argStr, &loadErr)) {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_, "[tas] verify10 load '%s' FAILED: %s",
                                   cmd.argStr.c_str(), loadErr.c_str());
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync("[tas] verify10: failed to load '%s': %s",
                                               cmd.argStr.c_str(), loadErr.c_str());
                    }
                    break;
                }
            }
            std::uint32_t effectiveVerifyQid = cmd.argU32;
            if (!frames_.empty()) {
                std::uint32_t tapeQid = 0U;
                {
                    std::lock_guard<std::mutex> lk(stateMx_);
                    tapeQid = tapeMeta_.questId;
                }
                if (tapeQid > 0U) {
                    if (cmd.argU32 > 0U && cmd.argU32 != tapeQid && host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] WARNING: Verify10 using tape quest_id Q%u (overriding mismatched caller Q%u)",
                                   tapeQid, cmd.argU32);
                    }
                    effectiveVerifyQid = tapeQid;
                }
            }
            bool           inQVer = false;
            std::uint32_t  qidVer = 0U;
            std::uintptr_t plVer  = 0U;
            PollRestartWorldState(inQVer, qidVer, plVer);
            if (effectiveVerifyQid == 0U && inQVer && qidVer >= 101U) {
                effectiveVerifyQid = qidVer;
            }
            CancelRewindTransientOnMainThread();
            rewind_.ClearAll("verify10");
            ClearHubWarmupContext();
            if (!inQVer && hubWarmupQuickReset_.load(std::memory_order_acquire) && betterInq_.IsConnected()) {
                const std::uint32_t clampedTrials =
                    (cmd.argU32_2 >= 2U && cmd.argU32_2 <= 100U) ? cmd.argU32_2 : 10U;
                const std::uint32_t warmQid =
                    (effectiveVerifyQid > 0U) ? effectiveVerifyQid : addr::kQuestIdFatalis;
                hubWarmupCtx_.continuation      = HubWarmupContinuation::Verify10;
                hubWarmupCtx_.questId           = warmQid;
                hubWarmupCtx_.verifyTrials      = clampedTrials;
                hubWarmupCtx_.verifyFfMode      = cmd.verifyFf;
                hubWarmupCtx_.verifyMaxFrames   = cmd.argU32_3;
                hubWarmupCtx_.fromDevAutoVerify = false;
                verify10Active_.store(false, std::memory_order_release);
                verify10Trial_.store(0U, std::memory_order_release);
                verify10TotalTrials_.store(clampedTrials, std::memory_order_release);
                verify10Passed_.store(0U, std::memory_order_release);
                verify10FfMode_              = cmd.verifyFf;
                verify10HasRef_              = false;
                verify10RefFpStatus_         = RefFpStatus::None;
                verify10RefFpCheckActive_    = false;
                verify10RefFpDiffFound_      = false;
                verify10RefFpMatchedFrames_  = 0U;
                verify10RefFpTotalFrames_    = frames_.size();
                verify10RefFpFirstDiffFrame_ = 0U;
                try { verify10RefFpDetail_ = "pending_warmup"; } catch (...) {}
                verify10ReportLines_.clear();
                BeginRestartSequence(warmQid, PostRestartAction::AutoVerifyWarmup, cmd.argI32);
                hasActiveInjectFrame_.store(false, std::memory_order_release);
                ApplyTurboState(mhMain, false);
                ApplyPauseRegisters(mhMain, false, 0);
                EnsureRngTakeoverEnabled(true);
                mode_.store(static_cast<std::uint8_t>(EngineMode::Restarting), std::memory_order_release);
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Verify triggered outside quest (!inQuest) -> starting Hub warm-up entry into Q%u before %u-trial verify...",
                               warmQid, clampedTrials);
                }
            } else {
                StartVerify10OnMainThread(mhMain, effectiveVerifyQid, cmd.argU32_2, cmd.verifyFf, cmd.argI32, cmd.argU32_3);
            }
            break;
        }

        default:
            ProcessPendingTailCmdOnMainThread(mhMain, cmd, static_cast<EngineMode>(mode_.load(std::memory_order_acquire)));
            break;
    }
    }
}

} // namespace tas
