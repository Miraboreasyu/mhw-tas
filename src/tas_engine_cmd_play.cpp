#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

void TasEngine::ProcessPendingTailCmdOnMainThread(std::uintptr_t mhMain,
                                                  const PendingCmd& cmd,
                                                  EngineMode curMode) noexcept {
    (void)curMode;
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
    switch (cmd.kind) {
        case PendingCmdKind::SetTurbo: {
            if (cmd.argBool) {
                const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
                // Guard (#129/#132): reject Idle, Restarting/loading, Recording, or Paused at tape end / from recording!
                if (!CheckCanEnableFastForward(curM, /*asyncChat=*/true)) {
                    break;
                }
                const bool hasTgt = cmd.argBool2;
                hasFfTarget_.store(hasTgt, std::memory_order_release);
                ffTargetFrame_.store(hasTgt ? cmd.argU32 : 0U, std::memory_order_release);
                const std::uint32_t curF = curFrame_.load(std::memory_order_acquire);
                if (curM == EngineMode::Paused &&
                    !pausedFromRecording_.load(std::memory_order_acquire) &&
                    curF < frames_.size()) {
                    paused_.store(false, std::memory_order_release);
                    pausedFromPlaying_.store(false, std::memory_order_release);
                    mode_.store(static_cast<std::uint8_t>(EngineMode::Playing), std::memory_order_release);
                }
                if (hasTgt && curF >= cmd.argU32) {
                    ApplyTurboState(mhMain, false);
                    ApplyPauseRegisters(mhMain, true, 0);
                    paused_.store(true, std::memory_order_release);
                    pausedFromRecording_.store(false, std::memory_order_release);
                    pausedFromPlaying_.store(curF < frames_.size(), std::memory_order_release);
                    hasFfTarget_.store(false, std::memory_order_release);
                    mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
                } else {
                    // Unfreeze in case Slow-Mo cadence had mSkip=1 latched
                    ApplyPauseRegisters(mhMain, false, 0);
                    ApplyTurboState(mhMain, true);
                }
            } else {
                hasFfTarget_.store(false, std::memory_order_release);
                ffTargetFrame_.store(0U, std::memory_order_release);
                postRestartTurbo_       = false;
                postRestartHasFfTarget_ = false;
                ApplyTurboState(mhMain, false);
            }
            break;
        }
        case PendingCmdKind::SetSlowMo: {
            std::uint32_t factor = cmd.argU32;
            if (factor < 1U) factor = 1U;
            if (factor > 60U) factor = 60U;
            slowFactor_.store(factor, std::memory_order_release);
            slowCadenceTick_ = 0ULL;
            if (factor == 1U && !paused_.load(std::memory_order_acquire)) {
                ApplyPauseRegisters(mhMain, false, 0);
            }
            break;
        }
        case PendingCmdKind::SaveTape: {
            (void)SaveTapeOnMainThread(cmd.argStr);
            break;
        }
        case PendingCmdKind::LoadTape: {
            CancelCondStepInternal();
            const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
            if ((curM != EngineMode::Idle && curM != EngineMode::Paused) ||
                GetRestartStage() != RestartStage::None) {
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Load rejected: stop or pause playback/recording first.");
                }
                break;
            }
            std::string loadErr;
            if (LoadTapeOnMainThread(cmd.argStr, &loadErr)) {
                if (curM == EngineMode::Paused) {
                    pausedFromRecording_.store(false, std::memory_order_release);
                    pausedFromPlaying_.store(!frames_.empty(), std::memory_order_release);
                }
                const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, cmd.argStr) + ".mtas";
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] Loaded tape: %s (%uF, refFPs=%zu)",
                               mtasPath.c_str(), frames_.size(), refFingerprints_.size());
                }
                if (host_ && host_->ChatPrintfAsync) {
                    host_->ChatPrintfAsync("[tas] Loaded tape: %s (%uF, refFPs=%zu)",
                                           mtasPath.c_str(), frames_.size(), refFingerprints_.size());
                }
            } else {
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] Load '%s' failed: %s", cmd.argStr.c_str(), loadErr.c_str());
                }
                if (host_ && host_->ChatPrintfAsync) {
                    host_->ChatPrintfAsync("[tas] Load failed: %s", loadErr.c_str());
                }
            }
            break;
        }
        case PendingCmdKind::StepUntil: {
            const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
            if (curM == EngineMode::Restarting || curM == EngineMode::Verify10 ||
                GetRestartStage() != RestartStage::None) {
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot step-until while restarting or running verify.");
                }
                break;
            }
            if (cmd.condSpec.kind == TasCondStepKind::None) {
                CancelCondStepInternal();
                break;
            }
            TasTelemetrySnapshot startSnap{};
            std::uint16_t liveThkSeq  = 0U;
            std::uint16_t liveCritSeq = 0U;
            QueryLiveThkCritSeq(liveThkSeq, liveCritSeq);
            const std::uint32_t fNow = curFrame_.load(std::memory_order_acquire);
            (void)CollectTelemetrySEH(exeBase_, exeEnd_, fNow, liveThkSeq, liveCritSeq, startSnap, GetTargetFps());

            condStepSpec_             = cmd.condSpec;
            condStepSpec_.maxFrames   = ClampCondStepMaxFrames(condStepSpec_.maxFrames);
            condStepStartSnap_        = startSnap;
            condStepPrevSnap_         = startSnap;
            condStepElapsed_          = 0U;
            condStepSawHitstop_       = condstep_detail::IsHitstopActive(startSnap);
            condStepTriggered_        = false;
            condStepTimedOut_         = false;
            condStepArmNextTick_      = false;
            condStepLastReason_.clear();
            condStepActive_.store(true, std::memory_order_release);
            pendingAutoPause_         = false;

            if (curM == EngineMode::Idle || curM == EngineMode::Paused) {
                ApplyTurboState(mhMain, false);
                EnsureSingleThreadEnabled(mhMain);
                SetKernelAutoReseedSuppressed(true);
                paused_.store(true, std::memory_order_release);
                if (curM != EngineMode::Paused) {
                    pausedFromRecording_.store(false, std::memory_order_release);
                    pausedFromPlaying_.store(false, std::memory_order_release);
                    mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
                }
                ApplyPauseRegisters(mhMain, true, 1);
            }
            shmDirty_.store(true, std::memory_order_release);
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] StepUntil armed: %s @ F%u (mode=%s)",
                           FormatCondStepSpec(condStepSpec_).c_str(), fNow, ModeName(curM));
            }
            break;
        }
        case PendingCmdKind::CancelStepUntil: {
            CancelCondStepInternal();
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::RerunTo: {
            if (GetRestartStage() != RestartStage::None) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Ignored RerunTo(F%u) while restart is already in progress (stage=%d).",
                               cmd.argU32_2, static_cast<int>(GetRestartStage()));
                }
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Restart already in progress — wait for Frame 0 or Stop first.");
                }
                break;
            }
            if (IsMultiplayerQuestLive()) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] RerunTo rejected: multiplayer quest active (solo only).");
                }
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot rerun in multiplayer quest (solo only).");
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
                                   "[tas] RerunTo rejected: quest clear/reward screen active (st=%u/%u/%u).",
                                   eState, eStatus, eEndRes);
                    }
                    if (host_ && host_->ChatPrintAsync) {
                        host_->ChatPrintAsync("[tas] Cannot rerun during quest clear/reward screen.");
                    }
                    break;
                }
            }
            CancelCondStepInternal();
            clearManualAutoVerify();
            FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/true);
            if (frames_.empty()) {
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Rerun failed: 0 frames in memory.");
                }
                break;
            }
            std::uint32_t qid = cmd.argU32;
            {
                std::uint32_t tapeQid = 0U;
                {
                    std::lock_guard<std::mutex> lk(stateMx_);
                    tapeQid = tapeMeta_.questId;
                }
                if (tapeQid > 0U) {
                    if (cmd.argU32 > 0U && cmd.argU32 != tapeQid && host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] WARNING: RerunTo using tape quest_id Q%u (overriding mismatched caller Q%u)",
                                   tapeQid, cmd.argU32);
                    }
                    qid = tapeQid;
                }
            }
            const bool          useTrb  = cmd.argBool;
            const std::uint32_t tgtF    = cmd.argU32_2;
            verify10Active_.store(false, std::memory_order_release);
            BeginRestartSequence(qid, PostRestartAction::Play, cmd.argI32);
            postRestartTurbo_         = useTrb;
            postRestartHasFfTarget_   = true;
            postRestartFfTargetFrame_ = tgtF;
            hasFfTarget_.store(false, std::memory_order_release);
            ffTargetFrame_.store(0U, std::memory_order_release);
            pendingAutoPause_         = false;
            paused_.store(false, std::memory_order_release);
            pausedFromRecording_.store(false, std::memory_order_release);
            pausedFromPlaying_.store(false, std::memory_order_release);
            slowFactor_.store(1U, std::memory_order_release);
            slowCadenceTick_          = 0ULL;
            hasActiveInjectFrame_.store(false, std::memory_order_release);
            ApplyTurboState(mhMain, false);
            ApplyPauseRegisters(mhMain, false, 0);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Restarting), std::memory_order_release);
            shmDirty_.store(true, std::memory_order_release);
            if (host_ && host_->Log) {
                const std::string activeTape = copyTapeNameLocked();
                host_->Log(selfId_, "[tas] Main-thread RerunTo queued (Q%u, tape='%s', %uF in-mem, turbo=%d, tgt=F%u)",
                           qid, activeTape.c_str(), frames_.size(), useTrb ? 1 : 0, tgtF);
            }
            break;
        }
        case PendingCmdKind::TakeOverRecord: {
            if (autoRecActive_) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] TakeOverRecord rejected: active Auto-Record session.");
                }
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot TakeOver during active Auto-Record (stop/save or load an auto/ tape first).");
                }
                break;
            }
            bool inQuestTo = false;
            std::uint32_t qidTo = 0U;
            std::uintptr_t plTo = 0U;
            PollRestartWorldState(inQuestTo, qidTo, plTo);
            if (CheckMultiplayerQuestNow(inQuestTo)) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] TakeOverRecord rejected: multiplayer quest active (solo only).");
                }
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot record in multiplayer quest (solo only).");
                }
                break;
            }
            CancelCondStepInternal();
            clearManualAutoVerify();
            const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
            if ((curM != EngineMode::Paused && curM != EngineMode::Playing) ||
                GetRestartStage() != RestartStage::None ||
                verify10Active_.load(std::memory_order_acquire)) {
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] TakeOver & Record requires PAUSED or PLAYING mode.");
                }
                break;
            }

            const std::uint32_t curF    = curFrame_.load(std::memory_order_acquire);
            const std::uint32_t spliceF = (curF < frames_.size()) ? curF : frames_.size();
            const std::uint32_t origLen = frames_.size();
            const bool startPaused      = cmd.argBool;
            const std::uint32_t reqSlow = cmd.argU32;

            (void)frames_.truncate(spliceF);
            frameCount_.store(spliceF, std::memory_order_release);
            curFrame_.store(spliceF, std::memory_order_release);

            std::string activeName;
            std::uint32_t newRerec = 0U;
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                tapeMarkers_.erase(
                    std::remove_if(tapeMarkers_.begin(), tapeMarkers_.end(),
                                   [spliceF](const TasTapeMarker& m) { return m.frame > spliceF; }),
                    tapeMarkers_.end());
                ++tapeMeta_.rerecords;
                newRerec         = tapeMeta_.rerecords;
                activeName       = tapeName_;
                tapeMeta_.fps    = GetTargetFps();
                firstDivergence_ = TasFingerprintDiff{};
                hasFirstDivergence_.store(false, std::memory_order_release);
            }

            if (recFingerprints_.size() > spliceF) {
                recFingerprints_.resize(spliceF);
            }
            recFpCount_.store(static_cast<std::uint32_t>(recFingerprints_.size()), std::memory_order_release);
            if (recSnaps_.size() > spliceF) {
                recSnaps_.resize(spliceF);
            }
            hasPrevPlaySnap_ = false;

            // Preserve prefix RNG/UI profile & prevent Stop from auto-overwriting disk .mtas
            rngProfileCapturedAtF0_ = true;
            splicedRecording_       = true;
            recSawInQuest_          = inQuestTo;
            recSawClear_            = false;
            recSawFail_             = false;
            autoRecQuestId_         = qidTo;
            hasUnsavedRecording_.store(false, std::memory_order_release);
            hasUnsavedEdits_.store(true, std::memory_order_release);

            EnsureSingleThreadEnabled(mhMain);
            EnsureRngTakeoverEnabled(false);
            ApplyTurboState(mhMain, false);
            ffMtCtrl_.ResetAutoTransient();
            ffMtAutoTiming_.Clear();
            hasFfTarget_.store(false, std::memory_order_release);
            ffTargetFrame_.store(0U, std::memory_order_release);
            pendingAutoPause_ = false;
            hasActiveInjectFrame_.store(false, std::memory_order_release);
            latchReleasePending_.store(false, std::memory_order_release);

            if (reqSlow >= 1U) {
                const std::uint32_t clampedSlow = (reqSlow > 60U) ? 60U : reqSlow;
                slowFactor_.store(clampedSlow, std::memory_order_release);
                slowCadenceTick_ = 0ULL;
            }

            if (startPaused) {
                paused_.store(true, std::memory_order_release);
                pausedFromRecording_.store(true, std::memory_order_release);
                pausedFromPlaying_.store(false, std::memory_order_release);
                ApplyPauseRegisters(mhMain, true, 0);
                mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
            } else {
                ClearLatch();
                paused_.store(false, std::memory_order_release);
                pausedFromRecording_.store(false, std::memory_order_release);
                pausedFromPlaying_.store(false, std::memory_order_release);
                ApplyPauseRegisters(mhMain, false, 0);
                mode_.store(static_cast<std::uint8_t>(EngineMode::Recording), std::memory_order_release);
            }

            tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
            shmDirty_.store(true, std::memory_order_release);
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] TakeOver & Record @ F%u (was %uF, tape='%s', rerec=%u, mode=%s, slow=1/%u, prefixFp=%zu)",
                           spliceF, origLen, activeName.c_str(), newRerec,
                           startPaused ? "PAUSED[REC]" : "REC",
                           slowFactor_.load(std::memory_order_acquire),
                           recFingerprints_.size());
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync(
                    "[tas] TakeOver & Record @ F%u (truncated %u->%uF, rerec=%u, %s, Slow=1/%u; Save/Fork manually).",
                    spliceF, origLen, spliceF, newRerec,
                    startPaused ? "PAUSED [REC]" : "LIVE REC",
                    slowFactor_.load(std::memory_order_acquire));
            }
            break;
        }
        case PendingCmdKind::SetAutoRec: {
            const bool enable = cmd.argBool;
            bool inQuestNow = false;
            std::uint32_t qidNow = 0U;
            std::uintptr_t plNow = 0U;
            PollRestartWorldState(inQuestNow, qidNow, plNow);
            BetterINQ_Status curBiSt{};
            const bool gotBiSt = betterInq_.IsConnected() && betterInq_.GetStatus(curBiSt);
            if (enable) {
                autoRecWatcherInit_         = true;
                autoRecPrevInQuest_         = inQuestNow;
                autoRecPrevWorldEnterSeq_   = worldEnterEvents_.load(std::memory_order_acquire);
                autoRecPrevBiqRestartStage_ = gotBiSt ? curBiSt.restartStage : -1;
                autoRecMultiWarned_         = false;
                const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
                if (inQuestNow && curM == EngineMode::Idle && GetRestartStage() == RestartStage::None) {
                    autoRecSuppressedUntilNextQuest_ = true;
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] Auto-Record armed mid-quest (Q%u) — waiting for next quest / reset.",
                                   qidNow);
                    }
                    if (host_ && host_->ChatPrintAsync) {
                        host_->ChatPrintAsync("[tas] Auto-Record armed — will start on next quest / reset.");
                    }
                } else {
                    autoRecSuppressedUntilNextQuest_ = false;
                }
            } else {
                autoRecSuppressedUntilNextQuest_ = false;
                autoRecMultiWarned_              = false;
                autoRecWatcherInit_              = false;
                if (autoRecActive_) {
                    FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/true);
                    restartExternalBiq_     = false;
                    prevRecBiqRestartStage_ = -1;
                    SetRestartStage(RestartStage::None);
                    hasActiveInjectFrame_.store(false, std::memory_order_release);
                    RestoreAllEngineOverrides(mhMain);
                    mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
                }
            }
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        default:
            break;
    }
}


} // namespace tas
