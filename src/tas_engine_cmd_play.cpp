#include "tas_engine_internal.h"
#include "tas_tape_internal.h"

#include <algorithm>

namespace tas {
using namespace engine_detail;

namespace {

bool CopyFileUtf8Local(const std::string& src, const std::string& dst) noexcept {
    std::wstring wsrc, wdst;
    if (!tas::tape_detail::Utf8ToWide(src.c_str(), wsrc) ||
        !tas::tape_detail::Utf8ToWide(dst.c_str(), wdst)) {
        return false;
    }
    return ::CopyFileW(wsrc.c_str(), wdst.c_str(), FALSE) != 0;
}

bool DeleteFileUtf8Local(const std::string& path) noexcept {
    std::wstring wpath;
    if (!tas::tape_detail::Utf8ToWide(path.c_str(), wpath)) return false;
    return ::DeleteFileW(wpath.c_str()) != 0;
}

bool MoveFileUtf8Local(const std::string& src, const std::string& dst, bool replaceExisting) noexcept {
    std::wstring wsrc, wdst;
    if (!tas::tape_detail::Utf8ToWide(src.c_str(), wsrc) ||
        !tas::tape_detail::Utf8ToWide(dst.c_str(), wdst)) {
        return false;
    }
    DWORD flags = MOVEFILE_COPY_ALLOWED;
    if (replaceExisting) flags |= MOVEFILE_REPLACE_EXISTING;
    return ::MoveFileExW(wsrc.c_str(), wdst.c_str(), flags) != 0;
}

bool HasValidTapeStemCharsLocal(const char* raw) noexcept {
    if (!raw || raw[0] == '\0') return false;
    const char* p = raw;
    if ((p[0] == 'a' || p[0] == 'A') &&
        (p[1] == 'u' || p[1] == 'U') &&
        (p[2] == 't' || p[2] == 'T') &&
        (p[3] == 'o' || p[3] == 'O') &&
        (p[4] == '/' || p[4] == '\\')) {
        p += 5;
    }
    for (; *p != '\0'; ++p) {
        const unsigned char c = static_cast<unsigned char>(*p);
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-') {
            return true;
        }
    }
    return false;
}

} // namespace

void TasEngine::ClearEditUndoStacksOnMainThread() noexcept {
    uiUndoStack_.clear();
    uiRedoStack_.clear();
}

void TasEngine::PushEditUndoOnMainThread(TasEditUndoEntry&& entry) noexcept {
    constexpr std::size_t kMaxUndoDepth = 32U;
    try {
        if (uiUndoStack_.size() >= kMaxUndoDepth) {
            uiUndoStack_.erase(uiUndoStack_.begin());
        }
        uiUndoStack_.push_back(std::move(entry));
        uiRedoStack_.clear();
    } catch (...) {
    }
}

bool TasEngine::PerformUndoOnMainThread() noexcept {
    if (uiUndoStack_.empty()) return false;
    try {
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            if (!IsHotEditAllowedLocked(nullptr)) return false;
        }
        TasEditUndoEntry ent = std::move(uiUndoStack_.back());
        uiUndoStack_.pop_back();

        bool ok = false;
        switch (ent.kind) {
            case TasEditUndoKind::SetFrame: {
                if (!ent.oldFrames.empty()) {
                    ok = EditSetFramesRange(ent.startFrame, ent.oldFrames.data(),
                                            static_cast<std::uint32_t>(ent.oldFrames.size()), nullptr);
                }
                break;
            }
            case TasEditUndoKind::InsertFrames: {
                if (ent.count > 0U) {
                    ok = EditDeleteFrames(ent.startFrame, ent.count, nullptr);
                }
                break;
            }
            case TasEditUndoKind::DeleteFrames: {
                if (!ent.oldFrames.empty()) {
                    ok = EditInsertFrames(ent.startFrame,
                                          static_cast<std::uint32_t>(ent.oldFrames.size()),
                                          ent.oldFrames.data(), nullptr);
                }
                break;
            }
            case TasEditUndoKind::TruncateFrames: {
                if (!ent.oldFrames.empty()) {
                    ok = EditInsertFrames(ent.startFrame,
                                          static_cast<std::uint32_t>(ent.oldFrames.size()),
                                          ent.oldFrames.data(), nullptr);
                } else {
                    ok = true;
                }
                break;
            }
        }
        if (!ok) {
            uiUndoStack_.push_back(std::move(ent));
            return false;
        }
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            tapeMarkers_ = ent.oldMarkers;
        }
        uiRedoStack_.push_back(std::move(ent));
        tapeEditGen_.fetch_add(1ULL, std::memory_order_acq_rel);
        shmDirty_.store(true, std::memory_order_release);
        return true;
    } catch (...) {
        return false;
    }
}

bool TasEngine::PerformRedoOnMainThread() noexcept {
    if (uiRedoStack_.empty()) return false;
    try {
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            if (!IsHotEditAllowedLocked(nullptr)) return false;
        }
        TasEditUndoEntry ent = std::move(uiRedoStack_.back());
        uiRedoStack_.pop_back();

        bool ok = false;
        switch (ent.kind) {
            case TasEditUndoKind::SetFrame: {
                if (!ent.newFrames.empty()) {
                    ok = EditSetFramesRange(ent.startFrame, ent.newFrames.data(),
                                            static_cast<std::uint32_t>(ent.newFrames.size()), nullptr);
                }
                break;
            }
            case TasEditUndoKind::InsertFrames: {
                if (ent.count > 0U) {
                    ok = EditInsertFrames(ent.startFrame, ent.count,
                                          ent.newFrames.empty() ? nullptr : ent.newFrames.data(), nullptr);
                }
                break;
            }
            case TasEditUndoKind::DeleteFrames: {
                if (ent.count > 0U) {
                    ok = EditDeleteFrames(ent.startFrame, ent.count, nullptr);
                }
                break;
            }
            case TasEditUndoKind::TruncateFrames: {
                ok = EditTruncateFrames(ent.startFrame, nullptr);
                break;
            }
        }
        if (!ok) {
            uiRedoStack_.push_back(std::move(ent));
            return false;
        }
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            tapeMarkers_ = ent.newMarkers;
        }
        uiUndoStack_.push_back(std::move(ent));
        tapeEditGen_.fetch_add(1ULL, std::memory_order_acq_rel);
        shmDirty_.store(true, std::memory_order_release);
        return true;
    } catch (...) {
        return false;
    }
}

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
                postRestartSpliceAfter_ = false;
                CancelRewindTransientOnMainThread();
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
            if (SaveTapeOnMainThread(cmd.argStr) && overlayUi_.IsAttached()) {
                RefreshOverlayTapeAndBackupListsOnMainThread();
                PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
            }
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
                ResetPlayUlpDriftTrackers();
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
                if (overlayUi_.IsAttached()) {
                    RefreshOverlayTapeAndBackupListsOnMainThread();
                    PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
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
            const bool          useTrb     = cmd.argBool;
            const bool          spliceEnd  = cmd.argBool2;
            const std::uint32_t tgtF       = cmd.argU32_2;
            verify10Active_.store(false, std::memory_order_release);
            CancelRewindTransientOnMainThread();
            rewind_.ClearAll("rerun_to");
            ClearHubWarmupContext();
            bool           inQRerun  = false;
            std::uint32_t  qidRerun  = 0U;
            std::uintptr_t plRerun   = 0U;
            PollRestartWorldState(inQRerun, qidRerun, plRerun);
            const bool useHubWarmupRerun =
                !inQRerun &&
                hubWarmupQuickReset_.load(std::memory_order_acquire) &&
                betterInq_.IsConnected() &&
                !frames_.empty() &&
                !refFingerprints_.empty();
            if (useHubWarmupRerun) {
                hubWarmupCtx_.continuation      = HubWarmupContinuation::Play;
                hubWarmupCtx_.questId           = qid;
                hubWarmupCtx_.postTurbo         = useTrb;
                hubWarmupCtx_.postHasFfTarget   = true;
                hubWarmupCtx_.postSpliceAfter   = spliceEnd;
                hubWarmupCtx_.postFfTargetFrame = tgtF;
                BeginRestartSequence(qid, PostRestartAction::AutoVerifyWarmup, cmd.argI32);
                postRestartTurbo_         = false;
                postRestartHasFfTarget_   = false;
                postRestartSpliceAfter_   = false;
                postRestartFfTargetFrame_ = 0xFFFFFFFFU;
            } else {
                BeginRestartSequence(qid, PostRestartAction::Play, cmd.argI32);
                postRestartTurbo_         = useTrb;
                postRestartHasFfTarget_   = true;
                postRestartSpliceAfter_   = spliceEnd;
                postRestartFfTargetFrame_ = tgtF;
            }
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
            (void)ExecuteTakeOverSpliceOnMainThread(mhMain, cmd.argBool, cmd.argU32);
            break;
        }
        case PendingCmdKind::RewindTo: {
            if (GetRestartStage() != RestartStage::None ||
                verify10Active_.load(std::memory_order_acquire)) {
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot rewind while restarting or running verify.");
                }
                break;
            }
            if (autoRecActive_) {
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot rewind during active Auto-Record.");
                }
                break;
            }
            if (IsMultiplayerQuestLive()) {
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot rewind in multiplayer quest (solo only).");
                }
                break;
            }
            const std::uint32_t targetF  = cmd.argU32;
            const bool spliceAfter       = cmd.argBool;
            const bool allowFallback     = cmd.argBool2;
            const std::uint32_t curF     = curFrame_.load(std::memory_order_acquire);
            const TasRewindPlanResult plan = rewind_.PlanRewindTo(targetF, curF, allowFallback);

            if (plan.action == TasRewindPlanAction::FallbackRerunTo) {
                if (frames_.empty()) {
                    if (host_ && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync("[tas] Rewind fallback to Rerun failed: 0 frames in memory (%s).", plan.reason);
                    }
                    break;
                }
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] RewindTo(F%u) -> falling back to RerunTo (splice=%d, %s)",
                               targetF, spliceAfter ? 1 : 0, plan.reason);
                }
                if (host_ && host_->ChatPrintfAsync) {
                    host_->ChatPrintfAsync("[tas] Rewind unavailable (%s) -> falling back to RerunTo F%u%s...",
                                           plan.reason, targetF, spliceAfter ? " & Splice" : "");
                }
                PendingCmd rerunCmd{};
                rerunCmd.kind     = PendingCmdKind::RerunTo;
                rerunCmd.argU32   = 0U;
                rerunCmd.argU32_2 = targetF;
                rerunCmd.argI32   = kBiqSetAuto;
                rerunCmd.argBool  = true;
                rerunCmd.argBool2 = spliceAfter;
                ProcessPendingTailCmdOnMainThread(mhMain, rerunCmd, curMode);
                break;
            }
            if (plan.action == TasRewindPlanAction::RejectUnavailable ||
                plan.action == TasRewindPlanAction::RejectOutOfRange) {
                if (host_ && host_->ChatPrintfAsync) {
                    host_->ChatPrintfAsync("[tas] RewindTo(F%u) rejected: %s.", targetF, plan.reason);
                }
                break;
            }

            pendingRewindOp_          = PendingRewindOp::RewindTo;
            pendingRewindTargetFrame_ = targetF;
            pendingRewindKfFrame_     = plan.keyframeFrame;
            pendingRewindSplice_      = spliceAfter;
            // Hook #27 (`sMhMain::move`) fires every render frame even while paused, so do NOT
            // unfreeze 1 sim tick (`ApplyPauseRegisters(mhMain, true, 1)`) — avoids phantom +1F step!
            rewindUnfrozeForBoundary_ = false;
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::SaveStateSlot: {
            const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
            if (GetRestartStage() != RestartStage::None ||
                verify10Active_.load(std::memory_order_acquire) ||
                autoRecActive_ ||
                IsMultiplayerQuestLive() ||
                curM == EngineMode::Idle) {
                break;
            }
            if (freeCamSimTainted_.load(std::memory_order_acquire)) {
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync(MhwRng_HostIsEnglish(host_)
                        ? "[tas] Savestate blocked: active-play FreeCam was used (Rewind, LoadSlot, or Play -r first)."
                        : u8"[tas] 存档槽已拦截：播放中曾使用自由视角（请先回溯、读档或重开回放）。");
                }
                break;
            }
            pendingRewindOp_      = PendingRewindOp::SaveSlot;
            pendingRewindSlotIdx_ = cmd.argU32;
            std::snprintf(pendingRewindLabel_, sizeof(pendingRewindLabel_), "%s", cmd.argStr.c_str());
            rewindUnfrozeForBoundary_ = false;
            break;
        }
        case PendingCmdKind::LoadStateSlot: {
            const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
            if (GetRestartStage() != RestartStage::None ||
                verify10Active_.load(std::memory_order_acquire) ||
                autoRecActive_ ||
                IsMultiplayerQuestLive() ||
                curM == EngineMode::Idle) {
                break;
            }
            if (!rewind_.Ring().IsSlotValid(cmd.argU32) ||
                rewind_.Ring().GetSlotFrame(cmd.argU32) > frames_.size()) {
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] LoadStateSlot rejected: slot empty or past tape end.");
                }
                break;
            }
            pendingRewindOp_      = PendingRewindOp::LoadSlot;
            pendingRewindSlotIdx_ = cmd.argU32;
            pendingRewindSplice_  = false;
            rewindUnfrozeForBoundary_ = false;
            break;
        }
        case PendingCmdKind::RewindClear: {
            if (cmd.argBool) {
                rewind_.ClearAll("user_clear_all");
            } else {
                rewind_.ClearRingOnly("user_clear_ring");
            }
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::RewindSetConfig: {
            const std::uint32_t budgetMb = cmd.argU32;
            const std::uint16_t intervalF = static_cast<std::uint16_t>(cmd.argU32_2 & 0xFFFFU);
            const std::uint8_t  enOpt = static_cast<std::uint8_t>(cmd.argU32_3 & 0xFFU);
            const std::uint8_t  dgOpt = static_cast<std::uint8_t>((cmd.argU32_3 >> 8U) & 0xFFU);
            (void)rewind_.EnqueueConfigFields(budgetMb, intervalF, enOpt, dgOpt);
            rewind_.DrainPendingMainThreadOps();
            (void)SaveConfigIni();
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::SetFfMode: {
            (void)SetFfMode(static_cast<TasFfMode>(cmd.argU32), cmd.argU32_2, nullptr);
            break;
        }
        case PendingCmdKind::SetLatch: {
            auto finiteOrZero = [](float v) noexcept -> float {
                return std::isfinite(v) ? v : 0.0f;
            };
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                if ((cmd.argU32 & kUiLatchUpdateHold) != 0U) {
                    latch_.holdPadButtons = cmd.latchPod.holdPadButtons & 0xFFFFU;
                }
                if ((cmd.argU32 & kUiLatchUpdatePulse) != 0U) {
                    latch_.pulsePadButtons = cmd.latchPod.pulsePadButtons & 0xFFFFU;
                }
                if ((cmd.argU32 & kUiLatchUpdateStick) != 0U) {
                    latch_.hasStick = (cmd.latchPod.hasStick != 0U);
                    latch_.lx       = ClampUnit(finiteOrZero(cmd.latchPod.lx));
                    latch_.ly       = ClampUnit(finiteOrZero(cmd.latchPod.ly));
                    latch_.rx       = ClampUnit(finiteOrZero(cmd.latchPod.rx));
                    latch_.ry       = ClampUnit(finiteOrZero(cmd.latchPod.ry));
                    latch_.lt       = Clamp01(finiteOrZero(cmd.latchPod.lt));
                    latch_.rt       = Clamp01(finiteOrZero(cmd.latchPod.rt));
                }
                if ((cmd.argU32 & kUiLatchUpdateHotbar) != 0U) {
                    latch_.holdHotbar  = static_cast<std::uint16_t>(cmd.latchPod.holdHotbar & kHotbarAllMask);
                    latch_.pulseHotbar = static_cast<std::uint16_t>(cmd.latchPod.pulseHotbar & kHotbarAllMask);
                }
                if ((cmd.argU32 & kUiLatchUpdateCam) != 0U) {
                    latch_.hasCam   = (cmd.latchPod.hasCam != 0U);
                    latch_.camPitch = finiteOrZero(cmd.latchPod.camPitch);
                    latch_.camYaw   = finiteOrZero(cmd.latchPod.camYaw);
                }
                if ((cmd.argU32 & kUiLatchUpdateCmd) != 0U) {
                    latch_.hasCmdOverride = (cmd.latchPod.hasCmdOverride != 0U);
                    latch_.cmdButtons     = cmd.latchPod.cmdButtons & addr::kCmdCtrlButtonsMask;
                }
                latch_.armed = (latch_.holdPadButtons != 0U || latch_.pulsePadButtons != 0U ||
                                latch_.holdHotbar != 0U || latch_.pulseHotbar != 0U ||
                                latch_.hasStick || latch_.hasCam || latch_.hasCmdOverride);
            }
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::ClearLatch: {
            ClearLatch();
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::SaveUiConfig: {
            (void)SaveConfigIni();
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::SetAutoRec: {
            const bool enable = cmd.argBool;
            autoRecEnabled_.store(enable, std::memory_order_release);
            (void)SaveConfigIni();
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
                    CancelRewindTransientOnMainThread();
                    rewind_.ClearAll("autorec_stop");
                    RestoreAllEngineOverrides(mhMain);
                    mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
                }
            }
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::SetTargetFps: {
            (void)SetTargetFps(cmd.argF32, nullptr);
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::SetFfMt1x: {
            if (cmd.argU32 <= static_cast<std::uint32_t>(TasFfMt1xMode::On)) {
                (void)SetFfMt1xMode(static_cast<TasFfMt1xMode>(cmd.argU32), nullptr);
                shmDirty_.store(true, std::memory_order_release);
            }
            break;
        }
        case PendingCmdKind::ResetFfMtTripwire: {
            ResetFfMtTripwire();
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::SetAutoSkipCg: {
            (void)SetAutoSkipCg(cmd.argBool);
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::SetAutoSkipCgDelay: {
            (void)SetAutoSkipCgDelayTicks(cmd.argU32);
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::SetPlayEndMode: {
            const TasPlayEndMode m = (cmd.argU32 <= static_cast<std::uint32_t>(TasPlayEndMode::Continue))
                ? static_cast<TasPlayEndMode>(cmd.argU32)
                : TasPlayEndMode::Pause;
            (void)SetPlayEndMode(m);
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::RenameTape: {
            std::string cleanNew, renErr;
            if (!RenameTapeOnMainThread(cmd.argStr, cmd.argStr2, &cleanNew, &renErr)) {
                if (host_ && host_->ChatPrintfAsync) {
                    host_->ChatPrintfAsync("[tas] Rename failed: %s",
                                           renErr.empty() ? "rejected" : renErr.c_str());
                }
            }
            break;
        }
        case PendingCmdKind::SetJoinBlock: {
            (void)SetJoinBlockEnabled(cmd.argBool);
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::SetSweetspot: {
            std::string applied, err;
            if (SetSweetspotMode(cmd.argStr.c_str(), &applied, &err) && !frames_.empty()) {
                std::lock_guard<std::mutex> lk(stateMx_);
                if (IsHotEditAllowedLocked(nullptr)) {
                    tapeMeta_.rngSweetspotMode = applied;
                    hasUnsavedEdits_.store(true, std::memory_order_release);
                }
            }
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::ExecMiraCmd: {
            if (!host_ || !host_->ExecuteCommand || cmd.argStr.empty()) break;
            std::string low = TrimAscii(cmd.argStr);
            for (char& c : low) {
                if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            }
            if (low.rfind("$rng ", 0U) == 0U) {
                low = TrimAscii(low.substr(5U));
            }
            const bool isLifecycle =
                (low == "reload" || low == "unload" ||
                 low.rfind("reload ", 0U) == 0U || low.rfind("unload ", 0U) == 0U ||
                 low.rfind("plugin reload", 0U) == 0U || low.rfind("plugin unload", 0U) == 0U);
            if (isLifecycle) {
                if (host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Plugin reload/unload cannot be executed from TAS UI (use ~ console).");
                }
                break;
            }
            const bool ok = host_->ExecuteCommand(cmd.argStr.c_str());
            if (ok && !frames_.empty() &&
                (low.rfind("thk ", 0U) == 0U || low.rfind("crit ", 0U) == 0U ||
                 low.rfind("seed ", 0U) == 0U)) {
                bool canPin = false;
                {
                    std::lock_guard<std::mutex> lk(stateMx_);
                    canPin = IsHotEditAllowedLocked(nullptr);
                }
                if (canPin) {
                    SnapshotLiveRngProfileIntoMeta(/*isFrame0Latch=*/false);
                    hasUnsavedEdits_.store(true, std::memory_order_release);
                }
            }
            lastShmRngPollMs_ = 0ULL;
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::ApplyTapeRng: {
            std::string summary, err;
            (void)ApplyTapeRngDirectOnMainThread(cmd.argStr, &summary, &err);
            lastShmRngPollMs_ = 0ULL;
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::StampTapeEquip: {
            std::string err;
            if (!StampCurrentEquipToTapeOnMainThread(cmd.argStr.c_str(), &err) && host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] equip stamp FAILED: %s", err.c_str());
            }
            PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
            break;
        }
        case PendingCmdKind::StampEquipFromBiq: {
            std::string err;
            if (!StampEquipFromBiqSetOnMainThread(cmd.argI32, cmd.argStr.c_str(), &err) && host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] equip biq stamp FAILED: %s", err.c_str());
            }
            PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
            break;
        }
        case PendingCmdKind::ClearTapeEquip: {
            std::string err;
            if (!ClearEmbeddedEquipFromTapeOnMainThread(cmd.argStr.c_str(), &err) && host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] equip clear FAILED: %s", err.c_str());
            }
            PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
            break;
        }
        case PendingCmdKind::SetEquipConfig: {
            // argU32 low 4 bytes: applyEquip, applyLayered, applyItems, embedOnRecord (0/1/0xFF=keep)
            auto decode = [](std::uint32_t v, int shift) -> int {
                const std::uint8_t b = static_cast<std::uint8_t>((v >> shift) & 0xFFU);
                return (b == 0xFFU) ? -1 : static_cast<int>(b != 0U);
            };
            SetEquipConfig(decode(cmd.argU32, 0), decode(cmd.argU32, 8),
                           decode(cmd.argU32, 16), decode(cmd.argU32, 24));
            PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
            break;
        }
        case PendingCmdKind::SetMarker: {
            (void)AddOrUpdateMarker(cmd.argU32, cmd.argStr.c_str(), nullptr);
            PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
            break;
        }
        case PendingCmdKind::DeleteMarker: {
            (void)DeleteMarker(cmd.argStr.c_str(), nullptr);
            PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
            break;
        }
        case PendingCmdKind::FfToMarker: {
            std::uint32_t mkFrame = 0U;
            bool found = false;
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                found = ResolveMarkerFrameLocked(cmd.argStr.c_str(), mkFrame);
            }
            if (found) {
                PendingCmd ffCmd{};
                ffCmd.kind     = PendingCmdKind::SetTurbo;
                ffCmd.argBool  = true;
                ffCmd.argBool2 = true;
                ffCmd.argU32   = mkFrame;
                ProcessPendingTailCmdOnMainThread(mhMain, ffCmd, curMode);
            } else if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] FF marker '%s' not found.", cmd.argStr.c_str());
            }
            break;
        }
        case PendingCmdKind::SetTapeBiqMeta: {
            TasIpcSetTapeBiqReq req{};
            req.setId     = cmd.argI32;
            req.equip     = static_cast<std::int32_t>(cmd.argU32);
            req.itemStore = static_cast<std::int32_t>(cmd.argU32_2);
            req.foodId    = static_cast<std::int32_t>(cmd.argU32_3);
            std::snprintf(req.setName, sizeof(req.setName), "%s", cmd.argStr.c_str());
            std::snprintf(req.foodName, sizeof(req.foodName), "%s", cmd.argStr2.c_str());
            const bool wasClean = !hasUnsavedEdits_.load(std::memory_order_acquire) &&
                                  !hasUnsavedRecording_.load(std::memory_order_acquire);
            if (SetTapeBiqMeta(req, nullptr)) {
                const EngineMode cm = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
                if (cmd.argBool && cm == EngineMode::Idle && wasClean && !frames_.empty()) {
                    (void)SaveTapeOnMainThread(std::string());
                }
                PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
            }
            break;
        }
        case PendingCmdKind::RefreshBiqSets: {
            RefreshOverlayBiqSetsOnMainThread();
            PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
            break;
        }
        case PendingCmdKind::RefreshTapeList: {
            RefreshOverlayTapeAndBackupListsOnMainThread();
            PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
            break;
        }
        case PendingCmdKind::DeleteTape: {
            const std::string clean = SanitizeTapeNameImpl(cmd.argStr.c_str());
            const std::string active = copyTapeNameLocked();
            if (!clean.empty() && clean != active) {
                const std::string base = BuildTapeBasePathFromClean(tasDir_, clean);
                (void)DeleteFileUtf8Local(base + ".mtas");
                (void)DeleteFileUtf8Local(base + ".fp.bin");
                RefreshOverlayTapeAndBackupListsOnMainThread();
                PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
            }
            break;
        }
        case PendingCmdKind::RestoreBackup: {
            const EngineMode cm = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
            if ((cm != EngineMode::Idle && cm != EngineMode::Paused) ||
                GetRestartStage() != RestartStage::None ||
                cmd.argStr.empty() || tasDir_.empty()) {
                break;
            }
            // Reject path traversal in backup stem
            if (cmd.argStr.find('/') != std::string::npos ||
                cmd.argStr.find('\\') != std::string::npos ||
                cmd.argStr.find("..") != std::string::npos) {
                break;
            }
            const std::string bkBase  = tasDir_ + "\\backups\\" + cmd.argStr;
            const std::string bkMtas  = bkBase + ".mtas";
            const std::string bkFp    = bkBase + ".fp.bin";
            if (!FileExistsNonEmptyA(bkMtas)) break;

            const std::string active  = copyTapeNameLocked();
            if (active.empty()) break;
            EnsureTapeParentDirA(tasDir_, active);
            (void)BackupExistingTapeFilesA(tasDir_, active, true, true, nullptr);
            const std::string dstBase = BuildTapeBasePathFromClean(tasDir_, active);
            if (CopyFileUtf8Local(bkMtas, dstBase + ".mtas")) {
                if (FileExistsNonEmptyA(bkFp)) {
                    (void)CopyFileUtf8Local(bkFp, dstBase + ".fp.bin");
                }
                if (LoadTapeOnMainThread(active, nullptr)) {
                    if (cm == EngineMode::Paused) {
                        pausedFromRecording_.store(false, std::memory_order_release);
                        pausedFromPlaying_.store(!frames_.empty(), std::memory_order_release);
                    }
                    RefreshOverlayTapeAndBackupListsOnMainThread();
                    PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
                }
            }
            break;
        }
        case PendingCmdKind::EditSetFrame: {
            TasFrame oldFr{};
            if (!frames_.tryGet(cmd.argU32, oldFr)) break;
            TasEditUndoEntry undo{};
            undo.kind       = TasEditUndoKind::SetFrame;
            undo.startFrame = cmd.argU32;
            undo.count      = 1U;
            undo.oldFrames.push_back(oldFr);
            undo.newFrames.push_back(cmd.framePod);
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                undo.oldMarkers = tapeMarkers_;
            }
            if (EditSetFramesRange(cmd.argU32, &cmd.framePod, 1U, nullptr)) {
                {
                    std::lock_guard<std::mutex> lk(stateMx_);
                    undo.newMarkers = tapeMarkers_;
                }
                PushEditUndoOnMainThread(std::move(undo));
                PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
            }
            break;
        }
        case PendingCmdKind::EditInsertFrames: {
            const std::uint32_t cnt = (cmd.argU32_2 == 0U) ? 1U : cmd.argU32_2;
            TasEditUndoEntry undo{};
            undo.kind       = TasEditUndoKind::InsertFrames;
            undo.startFrame = cmd.argU32;
            undo.count      = cnt;
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                undo.oldMarkers = tapeMarkers_;
            }
            if (EditInsertFrames(cmd.argU32, cnt, nullptr, nullptr)) {
                {
                    std::lock_guard<std::mutex> lk(stateMx_);
                    undo.newMarkers = tapeMarkers_;
                }
                PushEditUndoOnMainThread(std::move(undo));
                PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
            }
            break;
        }
        case PendingCmdKind::EditDeleteFrames: {
            const std::uint32_t cnt = (cmd.argU32_2 == 0U) ? 1U : cmd.argU32_2;
            std::vector<TasFrame> oldSlice;
            if (!EditGetFramesRange(cmd.argU32, cnt, oldSlice) || oldSlice.empty()) break;
            TasEditUndoEntry undo{};
            undo.kind       = TasEditUndoKind::DeleteFrames;
            undo.startFrame = cmd.argU32;
            undo.count      = static_cast<std::uint32_t>(oldSlice.size());
            undo.oldFrames  = std::move(oldSlice);
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                undo.oldMarkers = tapeMarkers_;
            }
            if (EditDeleteFrames(cmd.argU32, undo.count, nullptr)) {
                {
                    std::lock_guard<std::mutex> lk(stateMx_);
                    undo.newMarkers = tapeMarkers_;
                }
                PushEditUndoOnMainThread(std::move(undo));
                PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
            }
            break;
        }
        case PendingCmdKind::EditTruncateFrames: {
            const std::uint32_t oldSz = frames_.size();
            if (cmd.argU32 >= oldSz) break;
            const std::uint32_t tailCnt = oldSz - cmd.argU32;
            std::vector<TasFrame> oldTail;
            if (tailCnt <= kTasIpcMaxFrameBatch) {
                (void)EditGetFramesRange(cmd.argU32, tailCnt, oldTail);
            }
            TasEditUndoEntry undo{};
            undo.kind       = TasEditUndoKind::TruncateFrames;
            undo.startFrame = cmd.argU32;
            undo.count      = tailCnt;
            undo.oldFrames  = std::move(oldTail);
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                undo.oldMarkers = tapeMarkers_;
            }
            if (EditTruncateFrames(cmd.argU32, nullptr)) {
                {
                    std::lock_guard<std::mutex> lk(stateMx_);
                    undo.newMarkers = tapeMarkers_;
                }
                if (undo.oldFrames.size() == tailCnt) {
                    PushEditUndoOnMainThread(std::move(undo));
                } else {
                    ClearEditUndoStacksOnMainThread();
                }
                PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
            }
            break;
        }
        case PendingCmdKind::UndoEdit: {
            if (PerformUndoOnMainThread()) {
                PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
            }
            break;
        }
        case PendingCmdKind::RedoEdit: {
            if (PerformRedoOnMainThread()) {
                PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
            }
            break;
        }
        case PendingCmdKind::EditAimHead: {
            float pitch = 0.0f;
            float yaw   = 0.0f;
            if (!ComputeFatalisHeadAimAnglesDeg(lastPublishedSnap_, cmd.argF32, cmd.argBool, pitch, yaw)) {
                break;
            }
            if (cmd.argBool2) {
                // Apply to Latch Cam
                SetLatchCam(pitch, yaw, true);
                shmDirty_.store(true, std::memory_order_release);
            } else {
                TasFrame fr{};
                if (!frames_.tryGet(cmd.argU32, fr)) break;
                TasFrame oldFr = fr;
                fr.hasCamOverride = 1U;
                fr.flags         |= kTasFrameFlagHasCam;
                fr.camPitch       = pitch;
                fr.camYaw         = yaw;
                TasEditUndoEntry undo{};
                undo.kind       = TasEditUndoKind::SetFrame;
                undo.startFrame = cmd.argU32;
                undo.count      = 1U;
                undo.oldFrames.push_back(oldFr);
                undo.newFrames.push_back(fr);
                {
                    std::lock_guard<std::mutex> lk(stateMx_);
                    undo.oldMarkers = tapeMarkers_;
                }
                if (EditSetFramesRange(cmd.argU32, &fr, 1U, nullptr)) {
                    {
                        std::lock_guard<std::mutex> lk(stateMx_);
                        undo.newMarkers = tapeMarkers_;
                    }
                    PushEditUndoOnMainThread(std::move(undo));
                    PublishOverlayStudioSnapOnMainThread(/*forcePublish=*/true);
                }
            }
            break;
        }
        case PendingCmdKind::UpdateHotkeys: {
            (void)SetHotkeyConfig(cmd.hotkeyCfg, /*persistIni=*/cmd.argBool);
            break;
        }
        case PendingCmdKind::SetFreeCam: {
            int  enableOpt    = -1;
            int  pauseOnlyOpt = -1;
            int  invertYOpt   = -1;
            bool resetNow     = false;
            UnpackFreeCamPendingU32(cmd.argU32, enableOpt, pauseOnlyOpt, invertYOpt, resetNow);
            const TasFreeCamConfig merged = MergeFreeCamConfigOptions(
                GetFreeCamConfig(), enableOpt, pauseOnlyOpt, invertYOpt,
                cmd.argF32, cmd.argF32_2, cmd.argF32_3);
            ApplyFreeCamConfigOnMainThread(merged, resetNow);
            if (cmd.argBool && !tasDir_.empty()) {
                (void)SaveConfigIni();
            }
            break;
        }
        default:
            break;
    }
}

bool TasEngine::RenameTapeOnMainThread(const std::string& rawOldName,
                                       const std::string& rawNewName,
                                       std::string* outCleanNew,
                                       std::string* outErr) noexcept {
    if (outCleanNew) outCleanNew->clear();
    if (outErr) outErr->clear();
    try {
        const EngineMode cm = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
        if ((cm != EngineMode::Idle && cm != EngineMode::Paused) ||
            GetRestartStage() != RestartStage::None ||
            autoRecActive_) {
            if (outErr) *outErr = "stop or pause playback/recording before renaming tapes";
            return false;
        }
        if (tasDir_.empty()) {
            if (outErr) *outErr = "TAS directory not initialized";
            return false;
        }
        if (!HasValidTapeStemCharsLocal(rawNewName.c_str())) {
            if (outErr) *outErr = "new tape name must contain letters, digits, '_' or '-'";
            return false;
        }

        std::string activeTape;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            activeTape = tapeName_;
        }
        const std::string cleanOld = rawOldName.empty()
            ? activeTape
            : SanitizeTapeNameImpl(rawOldName.c_str());
        const std::string cleanNew = SanitizeTapeNameImpl(rawNewName.c_str());
        if (cleanOld.empty() || cleanNew.empty()) {
            if (outErr) *outErr = "invalid source or target tape name";
            return false;
        }
        if (cleanOld == cleanNew) {
            if (outErr) *outErr = "source and target tape names are identical";
            return false;
        }

        const std::string srcBase = BuildTapeBasePathFromClean(tasDir_, cleanOld);
        const std::string dstBase = BuildTapeBasePathFromClean(tasDir_, cleanNew);
        const std::string srcMtas = srcBase + ".mtas";
        const std::string srcFp   = srcBase + ".fp.bin";
        const std::string dstMtas = dstBase + ".mtas";
        const std::string dstFp   = dstBase + ".fp.bin";

        if (!FileExistsNonEmptyA(srcMtas)) {
            if (outErr) *outErr = "source tape '" + cleanOld + ".mtas' not found";
            return false;
        }
        const bool caseOnlyRename = StrIEqAscii(cleanOld, cleanNew.c_str());
        if (!caseOnlyRename && (FileExistsUtf8(dstMtas) || FileExistsUtf8(dstFp))) {
            if (outErr) *outErr = "target tape '" + cleanNew + "' already exists";
            return false;
        }

        EnsureTapeParentDirA(tasDir_, cleanNew);
        if (!MoveFileUtf8Local(srcMtas, dstMtas, caseOnlyRename)) {
            if (outErr) *outErr = "failed moving '" + cleanOld + ".mtas' -> '" + cleanNew + ".mtas'";
            return false;
        }

        const bool hadFp = FileExistsUtf8(srcFp);
        bool movedFp     = false;
        if (hadFp) {
            movedFp = MoveFileUtf8Local(srcFp, dstFp, caseOnlyRename);
            if (!movedFp) {
                (void)MoveFileUtf8Local(dstMtas, srcMtas, true);
                if (outErr) *outErr = "failed moving companion '.fp.bin' (rolled back)";
                return false;
            }
        }

        bool renamedActive = false;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            if (StrIEqAscii(tapeName_, cleanOld.c_str())) {
                tapeName_     = cleanNew;
                renamedActive = true;
            }
            if (StrIEqAscii(lastAutoSavedTape_, cleanOld.c_str())) {
                lastAutoSavedTape_ = cleanNew;
            }
        }
        tapeEditGen_.fetch_add(1ULL, std::memory_order_acq_rel);
        shmDirty_.store(true, std::memory_order_release);

        RefreshOverlayTapeAndBackupListsOnMainThread();
        PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);

        if (outCleanNew) *outCleanNew = cleanNew;
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Renamed tape '%s' -> '%s' (fp=%d, active=%d)",
                       cleanOld.c_str(), cleanNew.c_str(), movedFp ? 1 : 0, renamedActive ? 1 : 0);
        }
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync("[tas] Renamed tape '%s' -> '%s'%s%s.",
                                   cleanOld.c_str(), cleanNew.c_str(),
                                   movedFp ? " (+ .fp.bin)" : "",
                                   renamedActive ? " [active]" : "");
        }
        return true;
    } catch (...) {
        if (outErr) {
            try { *outErr = "out of memory while renaming tape"; } catch (...) {}
        }
        return false;
    }
}

bool TasEngine::ExecuteTakeOverSpliceOnMainThread(std::uintptr_t mhMain,
                                                  bool startPaused,
                                                  std::uint32_t reqSlow) noexcept {
    if (autoRecActive_) {
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] TakeOverRecord rejected: active Auto-Record session.");
        }
        if (host_ && host_->ChatPrintAsync) {
            host_->ChatPrintAsync("[tas] Cannot TakeOver during active Auto-Record (stop/save or load an auto/ tape first).");
        }
        return false;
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
        return false;
    }
    if (freeCamSimTainted_.load(std::memory_order_acquire)) {
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] ExecuteTakeOverSplice rejected: active-play FreeCam view-only taint latched.");
        }
        if (host_ && host_->ChatPrintAsync) {
            host_->ChatPrintAsync(MhwRng_HostIsEnglish(host_)
                ? "[tas] TakeOver blocked: active-play FreeCam was used (view-only; Rewind, LoadSlot, or Play -r first)."
                : u8"[tas] 接管录制已拦截：播放中曾使用自由视角（仅观看，请先回溯、读档或 Play -r 重开）。");
        }
        return false;
    }
    ResetFreeCamTransientOnMainThread(/*clearSimTaint=*/false, /*emitCameraCut=*/true);
    CancelCondStepInternal();
    CancelRewindTransientOnMainThread();
#if TAS_DEV_TOOLS
    autoVerifyArmed_.store(false, std::memory_order_release);
    autoVerifyExitOnComplete_     = false;
    autoVerifyAutoSkipCgOverride_ = false;
    autoVerifyReadySinceMs_       = 0ULL;
#endif
    verify10RequireRefFp_ = false;

    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if ((curM != EngineMode::Paused && curM != EngineMode::Playing) ||
        GetRestartStage() != RestartStage::None ||
        verify10Active_.load(std::memory_order_acquire)) {
        if (host_ && host_->ChatPrintAsync) {
            host_->ChatPrintAsync("[tas] TakeOver & Record requires PAUSED or PLAYING mode.");
        }
        return false;
    }

    const std::uint32_t curF    = curFrame_.load(std::memory_order_acquire);
    const std::uint32_t spliceF = (curF < frames_.size()) ? curF : frames_.size();
    const std::uint32_t origLen = frames_.size();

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
    (void)rewind_.OnTapeEdited(spliceF);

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
    return true;
}


} // namespace tas
