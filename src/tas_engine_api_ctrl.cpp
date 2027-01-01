#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

std::string TasEngine::GetTasDirectory() const {
    return tasDir_;
}

std::string TasEngine::BuildTapeBasePath(const char* nameOrNull) const {
    std::string clean;
    if (nameOrNull && nameOrNull[0] != '\0') {
        clean = SanitizeTapeNameImpl(nameOrNull);
    } else {
        std::lock_guard<std::mutex> lk(stateMx_);
        clean = tapeName_;
    }
    return BuildTapeBasePathFromClean(tasDir_, clean);
}

bool TasEngine::StartRecord(const char* tapeNameOrNull,
                            bool viaRestart,
                            std::uint32_t questId,
                            std::int32_t biqSetId) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Record failed: TAS engine not initialized.");
        return false;
    }
    if (IsMultiplayerQuestLive()) {
        if (host_ && host_->Log) host_->Log(selfId_, "[tas] StartRecord rejected: multiplayer quest active (solo only).");
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot record in multiplayer quest (solo only).");
        return false;
    }
    PendingCmd cmd{};
    cmd.argI32 = biqSetId;
    if (tapeNameOrNull && tapeNameOrNull[0] != '\0') {
        cmd.argStr = SanitizeTapeNameImpl(tapeNameOrNull);
    }
    if (viaRestart) {
        cmd.kind       = PendingCmdKind::Restart;
        cmd.argU32     = questId;
        cmd.postAction = PostRestartAction::Record;
    } else {
        cmd.kind = PendingCmdKind::StartRec;
    }
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::StartPlay(const char* tapeNameOrNull,
                          bool viaRestart,
                          std::uint32_t questId,
                          std::int32_t biqSetId) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Play failed: TAS engine not initialized.");
        return false;
    }
    if (IsMultiplayerQuestLive()) {
        if (host_ && host_->Log) host_->Log(selfId_, "[tas] StartPlay rejected: multiplayer quest active (solo only).");
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot play TAS in multiplayer quest (solo only).");
        return false;
    }

    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    const bool isRec      = (curM == EngineMode::Recording) ||
                            (curM == EngineMode::Paused && pausedFromRecording_.load(std::memory_order_acquire));
    const bool unsaved    = hasUnsavedRecording_.load(std::memory_order_acquire);
    const std::uint32_t curFrames = frameCount_.load(std::memory_order_acquire);
    std::string curTape;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        curTape = tapeName_;
    }

    const bool autoRecAct = IsAutoRecActive();
    const std::string reqName = (tapeNameOrNull && tapeNameOrNull[0] != '\0')
        ? SanitizeTapeNameImpl(tapeNameOrNull)
        : (autoRecAct ? curTape : std::string());
    const bool reuseInMemory = !autoRecAct && (reqName.empty() || ((reqName == curTape) && (isRec || unsaved)));

    PendingCmd cmd{};
    cmd.argI32 = biqSetId;
    if (!reuseInMemory) {
        if (reqName.empty()) {
            if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] No tape frames in memory (record or load a tape first).");
            return false;
        }
        const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, reqName) + ".mtas";
        if (!FileExistsUtf8(mtasPath)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Play failed: file not found (%s)", mtasPath.c_str());
            }
            if (host_ && host_->ChatPrintf) {
                host_->ChatPrintf("[tas] Load '%s' failed: file not found (%s)", reqName.c_str(), mtasPath.c_str());
            }
            return false;
        }
        cmd.argStr = reqName;
    } else if (curFrames == 0U && !isRec) {
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Play failed: no tape frames in memory.");
        }
        if (host_ && host_->ChatPrint) {
            host_->ChatPrint("[tas] No tape frames in memory (record or load a tape first).");
        }
        return false;
    }

    if (viaRestart) {
        cmd.kind       = PendingCmdKind::Restart;
        cmd.argU32     = questId; // 0 = resolve from loaded tape's [meta] quest_id (fallback Fatalis)
        cmd.postAction = PostRestartAction::Play;
    } else {
        cmd.kind    = PendingCmdKind::StartPlay;
        cmd.argBool = false;
    }
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::Stop() {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Stop failed: TAS engine not initialized.");
        return false;
    }
    PendingCmd cmd{};
    cmd.kind = PendingCmdKind::Stop;
    EnqueuePendingCmd(cmd);
    return true;
}

bool TasEngine::AbortRecord() {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Abort failed: TAS engine not initialized.");
        return false;
    }
    PendingCmd cmd{};
    cmd.kind = PendingCmdKind::AbortRecord;
    EnqueuePendingCmd(cmd);
    return true;
}

bool TasEngine::RebaselineFp() {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Re-baseline failed: TAS engine not initialized.");
        return false;
    }
    if (freeCamSimTainted_.load(std::memory_order_acquire)) {
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] RebaselineFp rejected: active-play FreeCam view-only taint latched.");
        }
        if (host_ && host_->ChatPrint) {
            host_->ChatPrint(MhwRng_HostIsEnglish(host_)
                ? "[tas] Re-baseline blocked: active-play FreeCam was used (run Play -r or FF -r without FreeCam first)."
                : u8"[tas] 重建指纹基线已拦截：播放中曾使用自由视角（请先未脱离视角运行 Play -r 或 FF -r）。");
        }
        return false;
    }
    PendingCmd cmd{};
    cmd.kind = PendingCmdKind::RebaselineFp;
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::Pause() {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Pause failed: TAS engine not initialized.");
        return false;
    }
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (curM == EngineMode::Restarting || curM == EngineMode::Verify10 ||
        GetRestartStage() != RestartStage::None) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot pause while restarting or running verify.");
        return false;
    }
    PendingCmd cmd{};
    cmd.kind = PendingCmdKind::Pause;
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::Resume() {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Resume failed: TAS engine not initialized.");
        return false;
    }
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (curM == EngineMode::Restarting || curM == EngineMode::Verify10 ||
        GetRestartStage() != RestartStage::None) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot resume while restarting or running verify.");
        return false;
    }
    PendingCmd cmd{};
    cmd.kind = PendingCmdKind::Resume;
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::StepFrames(std::uint32_t count) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Step failed: TAS engine not initialized.");
        return false;
    }
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (curM == EngineMode::Restarting || curM == EngineMode::Verify10 ||
        GetRestartStage() != RestartStage::None) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot step while restarting or running verify.");
        return false;
    }
    PendingCmd cmd{};
    cmd.kind   = PendingCmdKind::Step;
    cmd.argU32 = (count == 0U) ? 1U : count;
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::SetFastForward(bool hasTarget, std::uint32_t targetFrame) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] FF failed: TAS engine not initialized.");
        return false;
    }
    if (IsMultiplayerQuestLive()) {
        if (host_ && host_->Log) host_->Log(selfId_, "[tas] SetFastForward rejected: multiplayer quest active (solo only).");
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot fast-forward TAS in multiplayer quest (solo only).");
        return false;
    }
    const bool wantEnable = hasTarget || !turboActive_.load(std::memory_order_acquire);
    if (wantEnable) {
        const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
        if (!CheckCanEnableFastForward(curM, /*asyncChat=*/false)) {
            return false;
        }
    }
    PendingCmd cmd{};
    cmd.kind = PendingCmdKind::SetTurbo;
    if (hasTarget) {
        cmd.argBool = true;
        if (targetFrame != 0xFFFFFFFFU) {
            cmd.argBool2 = true;
            cmd.argU32   = targetFrame; // Preserves Frame-0 marker targets cleanly (P2-1)
        } else {
            cmd.argBool2 = false;
            cmd.argU32   = 0U;
        }
    } else {
        cmd.argBool  = wantEnable;
        cmd.argBool2 = false;
        cmd.argU32   = 0U;
    }
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::SetFastForwardMarker(const char* markerName) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] FF failed: TAS engine not initialized.");
        return false;
    }
    if (IsMultiplayerQuestLive()) {
        if (host_ && host_->Log) host_->Log(selfId_, "[tas] SetFastForwardMarker rejected: multiplayer quest active (solo only).");
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot fast-forward TAS in multiplayer quest (solo only).");
        return false;
    }
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (!CheckCanEnableFastForward(curM, /*asyncChat=*/false)) {
        return false;
    }
    std::uint32_t mkFrame = 0U;
    bool found = false;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        found = ResolveMarkerFrameLocked(markerName, mkFrame);
    }
    if (!found) {
        if (host_ && host_->ChatPrintf) {
            host_->ChatPrintf("[tas] Invalid frame or unknown marker '%s' in current tape.",
                              markerName ? markerName : "");
        }
        return false;
    }
    return SetFastForward(true, mkFrame);
}

bool TasEngine::StartFastForwardRestart(const char* tapeNameOrNull,
                                        bool hasTarget,
                                        std::uint32_t targetFrame,
                                        const char* targetMarkerOrNull,
                                        std::uint32_t questId,
                                        std::int32_t biqSetId) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] FF failed: TAS engine not initialized.");
        return false;
    }
    if (IsMultiplayerQuestLive()) {
        if (host_ && host_->Log) host_->Log(selfId_, "[tas] StartFastForwardRestart rejected: multiplayer quest active (solo only).");
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot fast-forward TAS in multiplayer quest (solo only).");
        return false;
    }

    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    const bool isRec      = (curM == EngineMode::Recording) ||
                            (curM == EngineMode::Paused && pausedFromRecording_.load(std::memory_order_acquire));
    const bool unsaved    = hasUnsavedRecording_.load(std::memory_order_acquire);
    const std::uint32_t curFrames = frameCount_.load(std::memory_order_acquire);
    std::string curTape;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        curTape = tapeName_;
    }

    const bool autoRecAct = IsAutoRecActive();
    const std::string reqName = (tapeNameOrNull && tapeNameOrNull[0] != '\0')
        ? SanitizeTapeNameImpl(tapeNameOrNull)
        : (autoRecAct ? curTape : std::string());
    const bool reuseInMemory = !autoRecAct && (reqName.empty() || ((reqName == curTape) && (isRec || unsaved)));

    PendingCmd cmd{};
    cmd.argI32 = biqSetId;
    if (!reuseInMemory) {
        if (reqName.empty()) {
            if (host_ && host_->ChatPrint) {
                host_->ChatPrint("[tas] No tape frames in memory (pass a tape name: $rng tas ff -r <tape> [frame|marker]).");
            }
            return false;
        }
        const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, reqName) + ".mtas";
        if (!FileExistsUtf8(mtasPath)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] FF -r failed: file not found (%s)", mtasPath.c_str());
            }
            if (host_ && host_->ChatPrintf) {
                host_->ChatPrintf("[tas] Load '%s' failed: file not found (%s)", reqName.c_str(), mtasPath.c_str());
            }
            return false;
        }
        cmd.argStr = reqName;
    } else if (curFrames == 0U && !isRec) {
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] FF -r failed: no tape frames in memory.");
        }
        if (host_ && host_->ChatPrint) {
            host_->ChatPrint("[tas] No tape frames in memory (pass a tape name: $rng tas ff -r <tape> [frame|marker]).");
        }
        return false;
    }

    cmd.kind       = PendingCmdKind::Restart;
    cmd.argU32     = questId; // 0 = resolve from loaded tape's [meta] quest_id (fallback Fatalis)
    cmd.argBool    = true; // Engage Turbo Tier-1 post-Frame-0 latch!
    cmd.argBool2   = hasTarget;
    cmd.argU32_2   = hasTarget ? targetFrame : 0U;
    cmd.postAction = PostRestartAction::Play;
    if (targetMarkerOrNull && targetMarkerOrNull[0] != '\0') {
        cmd.argStr2 = targetMarkerOrNull;
    }
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::DisableFastForward() {
    if (!IsInitialized()) return false;
    PendingCmd cmd{};
    cmd.kind     = PendingCmdKind::SetTurbo;
    cmd.argBool  = false;
    cmd.argBool2 = false;
    cmd.argU32   = 0U;
    EnqueuePendingCmd(cmd);
    return true;
}

bool TasEngine::SetFfMode(TasFfMode mode, std::uint32_t previewMs, std::string* outErr) {
    if (mode != TasFfMode::Render && mode != TasFfMode::RenderSkip) {
        if (outErr) *outErr = "Invalid FF mode (expected 0=Render or 1=RenderSkip)";
        return false;
    }
    ffMode_.store(static_cast<std::uint8_t>(mode), std::memory_order_release);
    // Do NOT call renderSkipCtrl_.ClearPendingSkips() when switching to TasFfMode::Render:
    // OnMainTick naturally stops skipping on the next tick while RenderingThread safely
    // drains and neutralizes any already-stripped in-flight parity slot.
    if (previewMs != 0U) {
        const std::uint16_t clamped = ClampFfPreviewMs(previewMs, GetFfPreviewMs());
        ffPreviewMs_.store(clamped, std::memory_order_release);
    }
    (void)SaveConfigIni();
    shmDirty_.store(true, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] FF mode updated: mode=%s preview_ms=%u",
                   FfModeName(GetFfMode()), static_cast<unsigned>(GetFfPreviewMs()));
    }
    return true;
}

bool TasEngine::SetFfMtConfig(TasFfMtMode mode, bool updateThreads, std::uint32_t threads, std::string* outErr) {
    if (mode != TasFfMtMode::Off && mode != TasFfMtMode::Tier1a && mode != TasFfMtMode::Tier1b) {
        if (outErr) *outErr = "Invalid FF-MT mode (expected off, tier1a, or tier1b)";
        return false;
    }
    ffMtCtrl_.SetConfigMode(mode);
    if (updateThreads) {
        ffMtCtrl_.SetRequestedThreads(ClampFfMtRequestedThreads(threads));
    }
    (void)SaveConfigIni();
    shmDirty_.store(true, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] FF-MT config updated: mode=%s requested_threads=%u",
                   FfMtModeName(GetFfMtMode()),
                   static_cast<unsigned>(GetFfMtRequestedThreads()));
    }
    return true;
}

bool TasEngine::SetFfMt1xMode(TasFfMt1xMode mode, std::string* outErr) {
    if (mode != TasFfMt1xMode::Off && mode != TasFfMt1xMode::Auto && mode != TasFfMt1xMode::On) {
        if (outErr) *outErr = "Invalid FF-MT 1x mode (expected off, auto, or on)";
        return false;
    }
    ffMtCtrl_.SetConfig1xMode(mode);
    ffMtAutoTiming_.Clear();
    (void)SaveConfigIni();
    shmDirty_.store(true, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] FF-MT 1x config updated: 1x=%s",
                   FfMt1xModeName(GetFfMt1xMode()));
    }
    return true;
}

#if TAS_UNIT_TESTS_ENABLED
bool TasEngine::FeedFfMtAutoSampleForTest(const FfMtAutoSample& sample) noexcept {
    return ffMtCtrl_.ObserveAutoSample(sample);
}
#endif

bool TasEngine::SetFfMtVfxLinesEnabled(bool enable) {
    ffMtCtrl_.SetVfxLinesEnabled(enable);
    shmDirty_.store(true, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Config ff_mt_vfx_lines set to %s", enable ? "ON" : "OFF");
    }
    return SaveConfigIni();
}

void TasEngine::ResetFfMtTripwire() noexcept {
    ffMtCtrl_.ResetTripwire();
    shmDirty_.store(true, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] FF-MT foreign-thread RNG tripwire reset & re-armed.");
    }
}


bool TasEngine::SetSlowMo(std::uint32_t factor) {
    if (!IsInitialized()) return false;
    if (factor < 1U) factor = 1U;
    if (factor > 60U) factor = 60U;
    PendingCmd cmd{};
    cmd.kind   = PendingCmdKind::SetSlowMo;
    cmd.argU32 = factor;
    EnqueuePendingCmd(cmd);
    return true;
}

float TasEngine::GetTargetFps() const noexcept {
    return SanitizeTargetFps(targetFps_.load(std::memory_order_acquire));
}

bool TasEngine::SetTargetFps(float fps, std::string* outErr) {
    if (!std::isfinite(fps) || fps < kMinTargetFps || fps > kMaxTargetFps) {
        if (outErr) *outErr = "Target FPS must be between 30 and 240 (e.g. 60, 90, 120)";
        return false;
    }
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if ((curM != EngineMode::Idle && curM != EngineMode::Paused) ||
        GetRestartStage() != RestartStage::None ||
        verify10Active_.load(std::memory_order_acquire)) {
        if (outErr) *outErr = "Stop or pause before changing target FPS";
        return false;
    }
    const float clamped = SanitizeTargetFps(fps);
    configuredTargetFps_.store(clamped, std::memory_order_release);
    targetFps_.store(clamped, std::memory_order_release);
    rewind_.EnqueueClearAll("set_target_fps");
    if (curM == EngineMode::Idle && frameCount_.load(std::memory_order_acquire) == 0U) {
        std::lock_guard<std::mutex> lk(stateMx_);
        tapeMeta_.fps = clamped;
    }
    (void)SaveConfigIni();
    shmDirty_.store(true, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Target deterministic FPS set to %.2f (dt60=%.6f, dtSec=%.6f)",
                   static_cast<double>(clamped),
                   static_cast<double>(ComputeFixedDt60(clamped)),
                   static_cast<double>(ComputeFixedDtSec(clamped)));
    }
    return true;
}


bool TasEngine::RequestRestart(std::uint32_t questId,
                               PostRestartAction postAction,
                               std::int32_t biqSetId) {
    if (!IsInitialized()) return false;
    if (IsMultiplayerQuestLive()) {
        if (host_ && host_->Log) host_->Log(selfId_, "[tas] RequestRestart(%s) rejected: multiplayer quest active (solo only).", PostRestartActionName(postAction));
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot run TAS restart in multiplayer quest (solo only).");
        return false;
    }
    PendingCmd cmd{};
    cmd.kind       = PendingCmdKind::Restart;
    cmd.argU32     = questId;
    cmd.argI32     = biqSetId;
    cmd.postAction = postAction;
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::StartVerify10(const char* tapeNameOrNull,
                              std::uint32_t questId,
                              std::uint32_t trialCount,
                              VerifyFfMode ffMode,
                              std::int32_t biqSetId,
                              std::uint32_t maxFramesOverride) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] verify failed: TAS engine not initialized.");
        return false;
    }
    if (IsMultiplayerQuestLive()) {
        if (host_ && host_->Log) host_->Log(selfId_, "[tas] StartVerify10 rejected: multiplayer quest active (solo only).");
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot verify TAS in multiplayer quest (solo only).");
        return false;
    }
    if (trialCount == 0U) trialCount = 10U;
    if (trialCount < 2U) trialCount = 2U;
    if (trialCount > 100U) trialCount = 100U;

    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    const bool isRec      = (curM == EngineMode::Recording) ||
                            (curM == EngineMode::Paused && pausedFromRecording_.load(std::memory_order_acquire));
    const bool unsaved    = hasUnsavedRecording_.load(std::memory_order_acquire);
    std::string curTape;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        curTape = tapeName_;
    }

    const bool autoRecAct = IsAutoRecActive();
    const std::string reqName = (tapeNameOrNull && tapeNameOrNull[0] != '\0')
        ? SanitizeTapeNameImpl(tapeNameOrNull)
        : (autoRecAct ? curTape : std::string());
    const bool reuseInMemory = !autoRecAct && (reqName.empty() || ((reqName == curTape) && (isRec || unsaved)));

    PendingCmd cmd{};
    cmd.argI32 = biqSetId;
    if (!reuseInMemory && !reqName.empty()) {
        const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, reqName) + ".mtas";
        if (!FileExistsUtf8(mtasPath)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] verify failed: file not found (%s)", mtasPath.c_str());
            }
            if (host_ && host_->ChatPrintf) {
                host_->ChatPrintf("[tas] verify: failed to load '%s': file not found (%s)",
                                  reqName.c_str(), mtasPath.c_str());
            }
            return false;
        }
        cmd.argStr = reqName;
    }

    cmd.kind     = PendingCmdKind::Verify10;
    cmd.argU32   = questId; // 0 = resolve from loaded tape's [meta] quest_id (fallback Fatalis)
    cmd.argU32_2 = trialCount;
    cmd.argU32_3 = maxFramesOverride;
    cmd.verifyFf = ffMode;
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::SaveTape(const char* tapeNameOrNull, std::string* outPath, std::string* outErr) {
    if (!IsInitialized()) {
        if (outErr) *outErr = "TAS engine not initialized";
        return false;
    }
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (frameCount_.load(std::memory_order_acquire) == 0U &&
        !hasUnsavedRecording_.load(std::memory_order_acquire) &&
        curM != EngineMode::Recording) {
        if (outErr) *outErr = "No frames to save";
        return false;
    }

    std::string targetName;
    if (tapeNameOrNull && tapeNameOrNull[0] != '\0') {
        targetName = SanitizeTapeNameImpl(tapeNameOrNull);
    } else {
        std::lock_guard<std::mutex> lk(stateMx_);
        targetName = tapeName_;
    }

    PendingCmd cmd{};
    cmd.kind = PendingCmdKind::SaveTape;
    if (tapeNameOrNull && tapeNameOrNull[0] != '\0') {
        cmd.argStr = targetName;
    }
    EnqueuePendingCmd(cmd);

    if (outPath) *outPath = BuildTapeBasePathFromClean(tasDir_, targetName) + ".mtas";
    return true;
}


bool TasEngine::LoadTape(const char* tapeNameOrNull, std::string* outPath, std::string* outErr) {
    if (!IsInitialized()) {
        if (outErr) *outErr = "TAS engine not initialized";
        return false;
    }

    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if ((curM != EngineMode::Idle && curM != EngineMode::Paused) ||
        GetRestartStage() != RestartStage::None) {
        if (outErr) *outErr = "Cannot load tape while active (stop or pause first)";
        return false;
    }

    const std::string clean = SanitizeTapeNameImpl(tapeNameOrNull);
    const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, clean) + ".mtas";
    if (!FileExistsUtf8(mtasPath)) {
        if (outErr) *outErr = "File not found: " + mtasPath;
        return false;
    }

    PendingCmd cmd{};
    cmd.kind   = PendingCmdKind::LoadTape;
    cmd.argStr = clean;
    EnqueuePendingCmd(cmd);

    if (outPath) *outPath = mtasPath;
    return true;
}

bool TasEngine::RenameTape(const char* oldNameOrNull,
                           const char* newName,
                           std::string* outNewClean,
                           std::string* outErr) {
    if (outNewClean) outNewClean->clear();
    if (!IsInitialized()) {
        if (outErr) *outErr = "TAS engine not initialized";
        return false;
    }
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if ((curM != EngineMode::Idle && curM != EngineMode::Paused) ||
        GetRestartStage() != RestartStage::None ||
        IsAutoRecActive()) {
        if (outErr) *outErr = "Cannot rename tape while active (stop or pause first)";
        return false;
    }
    if (!newName || newName[0] == '\0') {
        if (outErr) *outErr = "New tape name cannot be empty";
        return false;
    }
    bool hasStemChar = false;
    {
        const char* p = newName;
        if ((p[0] == 'a' || p[0] == 'A') && (p[1] == 'u' || p[1] == 'U') &&
            (p[2] == 't' || p[2] == 'T') && (p[3] == 'o' || p[3] == 'O') &&
            (p[4] == '/' || p[4] == '\\')) {
            p += 5;
        }
        for (; *p != '\0'; ++p) {
            const unsigned char c = static_cast<unsigned char>(*p);
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '_' || c == '-') {
                hasStemChar = true;
                break;
            }
        }
    }
    if (!hasStemChar) {
        if (outErr) *outErr = "New tape name must contain letters, digits, '_' or '-'";
        return false;
    }

    std::string activeName;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        activeName = tapeName_;
    }
    const std::string cleanOld = (oldNameOrNull && oldNameOrNull[0] != '\0')
        ? SanitizeTapeNameImpl(oldNameOrNull)
        : activeName;
    const std::string cleanNew = SanitizeTapeNameImpl(newName);
    if (cleanOld == cleanNew) {
        if (outErr) *outErr = "Source and destination tape names are identical";
        return false;
    }
    const std::string srcMtas = BuildTapeBasePathFromClean(tasDir_, cleanOld) + ".mtas";
    if (!FileExistsNonEmptyA(srcMtas)) {
        if (outErr) *outErr = "Source tape not found: " + srcMtas;
        return false;
    }
    const bool caseOnly = StrIEqAscii(cleanOld, cleanNew.c_str());
    const std::string dstBase = BuildTapeBasePathFromClean(tasDir_, cleanNew);
    if (!caseOnly && (FileExistsUtf8(dstBase + ".mtas") || FileExistsUtf8(dstBase + ".fp.bin"))) {
        if (outErr) *outErr = "Target tape '" + cleanNew + "' already exists";
        return false;
    }

    PendingCmd cmd{};
    cmd.kind    = PendingCmdKind::RenameTape;
    cmd.argStr  = cleanOld;
    cmd.argStr2 = cleanNew;
    EnqueuePendingCmd(cmd);
    if (outNewClean) *outNewClean = cleanNew;
    return true;
}


// ============================================================================
//  Pause-Time Input Latch API
// ============================================================================

void TasEngine::SetLatchButtons(std::uint32_t padButtons, bool isPulse,
                                std::uint64_t cmdButtons, bool hasCmdOverride) {
    std::lock_guard<std::mutex> lk(stateMx_);
    if (isPulse) {
        latch_.pulsePadButtons = padButtons & 0xFFFFU;
    } else {
        latch_.holdPadButtons = padButtons & 0xFFFFU;
    }
    if (hasCmdOverride) {
        latch_.hasCmdOverride = true;
        latch_.cmdButtons     = cmdButtons & addr::kCmdCtrlButtonsMask;
    }
    latch_.armed = (latch_.holdPadButtons != 0U || latch_.pulsePadButtons != 0U ||
                    latch_.holdHotbar != 0U || latch_.pulseHotbar != 0U ||
                    latch_.hasStick || latch_.hasCam || latch_.hasCmdOverride);
}

void TasEngine::SetLatchStick(float lx, float ly, float rx, float ry, float lt, float rt) {
    std::lock_guard<std::mutex> lk(stateMx_);
    latch_.hasStick = true;
    latch_.lx       = ClampUnit(lx);
    latch_.ly       = ClampUnit(ly);
    latch_.rx       = ClampUnit(rx);
    latch_.ry       = ClampUnit(ry);
    latch_.lt       = Clamp01(lt);
    latch_.rt       = Clamp01(rt);
    latch_.armed    = true;
}

void TasEngine::SetLatchHotbar(std::uint16_t hotbarMask, bool isPulse) {
    std::lock_guard<std::mutex> lk(stateMx_);
    const std::uint16_t m = static_cast<std::uint16_t>(hotbarMask & kHotbarAllMask);
    if (isPulse) {
        latch_.pulseHotbar = m;
    } else {
        latch_.holdHotbar = m;
    }
    latch_.armed = (latch_.holdPadButtons != 0U || latch_.pulsePadButtons != 0U ||
                    latch_.holdHotbar != 0U || latch_.pulseHotbar != 0U ||
                    latch_.hasStick || latch_.hasCam || latch_.hasCmdOverride);
}

void TasEngine::SetLatchCam(float pitch, float yaw, bool enable) {
    std::lock_guard<std::mutex> lk(stateMx_);
    latch_.hasCam = enable && std::isfinite(pitch) && std::isfinite(yaw);
    if (latch_.hasCam) {
        latch_.camPitch = pitch;
        latch_.camYaw   = yaw;
    }
    latch_.armed = (latch_.holdPadButtons != 0U || latch_.pulsePadButtons != 0U ||
                    latch_.holdHotbar != 0U || latch_.pulseHotbar != 0U ||
                    latch_.hasStick || latch_.hasCam || latch_.hasCmdOverride);
}

void TasEngine::ClearLatch() {
    std::lock_guard<std::mutex> lk(stateMx_);
    latch_ = TasLatchState{};
    latchReleasePending_.store(false, std::memory_order_release);
}

TasLatchState TasEngine::GetLatchState() const {
    std::lock_guard<std::mutex> lk(stateMx_);
    return latch_;
}

// ============================================================================
//  Diagnostics & Phase-0 Probe
// ============================================================================

TasStatusSnapshot TasEngine::GetStatusSnapshot() {
    TasStatusSnapshot s{};
    s.mode                = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    s.paused              = paused_.load(std::memory_order_acquire);
    s.turboActive         = turboActive_.load(std::memory_order_acquire);
    s.ffMode              = GetFfMode();
    s.ffPreviewMs         = GetFfPreviewMs();
    s.renderSkipActive    = IsRenderSkipActive();
    s.ffMtMode            = GetFfMtMode();
    s.ffMtRequestedThreads = GetFfMtRequestedThreads();
    s.ffMtEffectiveThreads = GetFfMtEffectiveThreads();
    s.ffMtActive          = IsFfMtActive();
    s.ffMtTripwireTripped = IsFfMtTripwireTripped();
    s.ffMtTripwireRva     = GetFfMtTripwireRva();
    s.patchP1Active       = IsPatchP1Active();
    s.liveSimFps          = GetLiveSimFps();
    s.hasFfTarget         = hasFfTarget_.load(std::memory_order_acquire);
    s.ffTargetFrame       = ffTargetFrame_.load(std::memory_order_acquire);
    s.slowFactor          = slowFactor_.load(std::memory_order_acquire);
    s.curFrame            = curFrame_.load(std::memory_order_acquire);
    s.totalFrames         = frameCount_.load(std::memory_order_acquire);
    s.recFingerprintCount = recFpCount_.load(std::memory_order_acquire);
    s.refFingerprintCount = refFpCount_.load(std::memory_order_acquire);
    s.installedHookMask   = installedHookMask_.load(std::memory_order_acquire);
    s.mainTimingTicks     = mainTimingTicks_.load(std::memory_order_acquire);
    s.hook0RechainCount   = hook0RechainCount_.load(std::memory_order_acquire);
    s.hook0Health         = GetHook0Health(s.hook0LiveBytes, &s.hasHook0LiveBytes);
    s.hasRngMode          = HostSupportsEngineMode(host_);
    s.rngMode             = s.hasRngMode ? host_->GetEngineMode() : 0U;
    {
        std::uintptr_t mhMain = cachedMhMain_.load(std::memory_order_acquire);
        if (!IsUserPtr(mhMain) && exeBase_ && (exeBase_ + addr::kRvaSMhMainPtr + 8U) <= exeEnd_) {
            (void)mhw_sdk::TryReadPtrSEH(exeBase_ + addr::kRvaSMhMainPtr, mhMain);
        }
        std::uint8_t  created = 0U;
        std::uint32_t curThr  = 0U;
        std::uint32_t reqThr  = 0U;
        if (ReadMainThreadFieldsSEH(mhMain, created, curThr, reqThr)) {
            s.liveThreadNum    = curThr;
            s.hasLiveThreadNum = true;
        }
    }
    s.externalPauseWarned = externalPauseWarned_.load(std::memory_order_acquire);
    s.verify10Active      = verify10Active_.load(std::memory_order_acquire);
    s.verify10Trial       = verify10Trial_.load(std::memory_order_acquire);
    s.verify10TotalTrials = verify10TotalTrials_.load(std::memory_order_acquire);
    s.verify10Passed      = verify10Passed_.load(std::memory_order_acquire);
    s.autoSkipCg          = autoSkipCg_.load(std::memory_order_acquire);
    s.autoSkipCgDelayTicks= autoSkipCgDelayTicks_.load(std::memory_order_acquire);
    s.playEndMode         = GetPlayEndMode();
    s.joinBlockEnabled    = joinBlockEnabled_.load(std::memory_order_acquire);
    s.joinBlockLockedMask = joinBlockLockedMask_.load(std::memory_order_acquire);
#if TAS_DEV_TOOLS
    s.autoVerifyArmed     = autoVerifyArmed_.load(std::memory_order_acquire);
#else
    s.autoVerifyArmed     = false;
#endif
    s.autoRecEnabled      = autoRecEnabled_.load(std::memory_order_acquire);
    s.autoRecActive       = autoRecActiveAtomic_.load(std::memory_order_acquire);
    s.autoRecMaxResets    = autoRecMaxResets_.load(std::memory_order_acquire);
    s.targetFps           = GetTargetFps();

    {
        std::lock_guard<std::mutex> lk(stateMx_);
        s.hasFirstDivergence = hasFirstDivergence_.load(std::memory_order_acquire);
        s.firstDivergence    = firstDivergence_;
        s.latch              = latch_;
        s.tapeName           = tapeName_;
        s.lastAutoSavedTape  = lastAutoSavedTape_;
        s.tapeF0Anchor       = tapeMeta_.f0Anchor;
        s.tapeFps            = SanitizeTargetFps(tapeMeta_.fps);
        s.tapeBiqSetId       = tapeMeta_.biqSetId;
        s.tapeBiqEquip       = tapeMeta_.biqEquip;
        s.tapeBiqItemStore   = tapeMeta_.biqItemStore;
        s.tapeBiqFoodId      = tapeMeta_.biqFoodId;
        s.tapeBiqSetName     = tapeMeta_.biqSetName;
        s.tapeBiqFoodName    = tapeMeta_.biqFoodName;
    }
    s.biqAppliedSetId = lastAppliedBiqSetId_.load(std::memory_order_acquire);

    GetSweetspotSnapshot(s.sweetspotModeStr, s.sweetspotStats);

    s.biqConnected = betterInq_.IsConnected();
    if (!s.biqConnected) {
        s.biqConnected = betterInq_.EnsureConnected();
    }
    s.biqLastErr = betterInq_.LastAcquireError();
    if (s.biqConnected) {
        (void)betterInq_.GetStatus(s.biqStatus);
    }
    s.rewindFlags = 0U;
    rewind_.FillShmInfo(s.rewind, s.rewindFlags);
    s.freeCamCfg        = GetFreeCamConfig();
    s.freeCamDetached   = IsFreeCamDetached();
    s.freeCamSimTainted = IsFreeCamSimTainted();

    if (exeBase_ && exeEnd_ > exeBase_) {
        std::uint16_t liveThkSeq  = 0U;
        std::uint16_t liveCritSeq = 0U;
        QueryLiveThkCritSeq(liveThkSeq, liveCritSeq);
        s.hasTelemetry = CollectTelemetrySEH(exeBase_, exeEnd_, s.curFrame, liveThkSeq, liveCritSeq, s.telemetry, s.targetFps);
    }
    return s;
}

#if TAS_DEV_TOOLS
bool TasEngine::RunPhase0Probe(std::string& outReport) {
    char buf[4096]{};
    const bool ok = DumpPhase0ProbeSEH(exeBase_, exeEnd_, buf, sizeof(buf));
    outReport = buf;

    const std::uintptr_t mhMain  = cachedMhMain_.load(std::memory_order_acquire);
    const std::uintptr_t uPlayer = FindMainPlayerSEH(exeBase_, exeEnd_);
    const std::uintptr_t cmdCtrl = cachedMainCmdCtrl_.load(std::memory_order_acquire);
    const bool cmdOk = CheckPlayerControllableSEH(exeBase_, exeEnd_, uPlayer, cmdCtrl);

    std::uint32_t gameLock     = 0U;
    std::uint8_t  restrictFlag = 0U;
    ReadControllabilityDiagSEH(exeBase_, uPlayer, gameLock, restrictFlag);
    const char* rngStr = HostSupportsEngineMode(host_) ? RngModeName(host_->GetEngineMode()) : "N/A";

    std::uint8_t h0Live[8]{};
    bool         hasH0Live = false;
    const Hook0Health h0Health = GetHook0Health(h0Live, &hasH0Live);
    const std::uint64_t ticks  = mainTimingTicks_.load(std::memory_order_acquire);
    const std::uint32_t rech   = hook0RechainCount_.load(std::memory_order_acquire);

    std::uint64_t wallMs = 0ULL;
    std::uint32_t wallF  = 0U;
    std::uint8_t  fixFr  = 0U;
    float         fpsLim = 0.0f;
    std::uint32_t reqThr = 0U;
    std::uint8_t  pNext  = 0U;
    std::uint8_t  pIdle  = 0U;
    std::uint32_t swapI  = 0U;
    (void)ReadMainTimingFieldsSEH(mhMain, wallMs, wallF, fixFr, fpsLim, reqThr, pNext, pIdle);
    (void)ReadSwapIntervalSEH(exeBase_, swapI);

    std::uint32_t curShortcutPage = 0U;
    const bool hasShortcutPage = ReadShortcutPageSEH(exeBase_, exeEnd_, curShortcutPage);
    std::uint32_t curGuiMode = 0U;
    const bool hasGuiMode = ReadGuiInputModeSEH(exeBase_, exeEnd_, curGuiMode);

    std::uint8_t  thrCreated = 0U;
    std::uint32_t curThr     = 0U;
    std::uint32_t curReqThr  = 0U;
    (void)ReadMainThreadFieldsSEH(mhMain, thrCreated, curThr, curReqThr);

    char extra[1152]{};
    std::snprintf(extra, sizeof(extra),
                  "\n[Runtime] hooks=0x%07X ticks=%llu hook0=%s(rechains=%u live=%02X %02X %02X %02X %02X) mhMain=0x%llX thr=%u(req=%u,cr=%u) fixFr=%u fpsLim=%.1f swapInt=%u pNext=%u pIdle=%u cmdCtrl=0x%llX cmdOk=%d(gameLock=0x%X restrict=%u) rngMode=%s shortcutPage=%s%u guiMode=%s%u ffMode=%s/%ums(skipAct=%u,simFps=%.1f,skipped=%llu,shSkip=%llu,dmSkip=%llu,netSkip=%llu)",
                  installedHookMask_.load(std::memory_order_acquire),
                  static_cast<unsigned long long>(ticks),
                  Hook0HealthName(h0Health), rech,
                  h0Live[0], h0Live[1], h0Live[2], h0Live[3], h0Live[4],
                  static_cast<unsigned long long>(mhMain),
                  curThr, curReqThr, static_cast<unsigned>(thrCreated),
                  static_cast<unsigned>(fixFr), static_cast<double>(fpsLim),
                  swapI, static_cast<unsigned>(pNext), static_cast<unsigned>(pIdle),
                  static_cast<unsigned long long>(cmdCtrl), cmdOk ? 1 : 0,
                  gameLock, static_cast<unsigned>(restrictFlag), rngStr,
                  hasShortcutPage ? "" : "N/A/", curShortcutPage,
                  hasGuiMode ? "" : "N/A/", curGuiMode,
                  FfModeName(GetFfMode()), static_cast<unsigned>(GetFfPreviewMs()),
                  IsRenderSkipActive() ? 1U : 0U, static_cast<double>(GetLiveSimFps()),
                  static_cast<unsigned long long>(renderSkipCtrl_.SkippedFrameCount()),
                  static_cast<unsigned long long>(renderSkipCtrl_.ShadowCullSkippedCount()),
                  static_cast<unsigned long long>(renderSkipCtrl_.DrawModelSkippedCount()),
                  static_cast<unsigned long long>(renderSkipCtrl_.NetworkMoveSkippedCount()));
    outReport += extra;
    return ok;
}
#endif

// ============================================================================
//  Phase 1A: Condition-Gated Stepping, Hot-Edit, RerunTo & Dual-Channel IPC
// ============================================================================

void TasEngine::CancelCondStepInternal() noexcept {
    condStepActive_.store(false, std::memory_order_release);
    condStepSpec_        = TasCondStepSpec{};
    condStepElapsed_     = 0U;
    condStepSawHitstop_  = false;
    condStepArmNextTick_ = false;
}

void TasEngine::EvaluateCondStepAfterTick(const TasTelemetrySnapshot& curSnap,
                                          EngineMode curMode) noexcept {
    if (!condStepActive_.load(std::memory_order_acquire)) return;

    ++condStepElapsed_;
    if (condstep_detail::IsHitstopActive(curSnap)) {
        condStepSawHitstop_ = true;
    }

    const TasCondStepEvalResult res = EvaluateCondStep(
        condStepSpec_,
        condStepStartSnap_,
        condStepPrevSnap_,
        curSnap,
        condStepSawHitstop_,
        condStepElapsed_,
        GetTargetFps());
    condStepPrevSnap_ = curSnap;

    if (res.triggered || res.timedOut) {
        condStepActive_.store(false, std::memory_order_release);
        condStepTriggered_   = res.triggered;
        condStepTimedOut_    = res.timedOut;
        condStepArmNextTick_ = false;
        try {
            condStepLastReason_ = res.reason;
        } catch (...) {
        }
        if (curMode == EngineMode::Playing || curMode == EngineMode::Recording) {
            pendingAutoPause_ = true;
        }
        shmDirty_.store(true, std::memory_order_release);
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] StepUntil %s: %s",
                       res.triggered ? "TRIGGERED" : "TIMEOUT", res.reason);
        }
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync("[tas] StepUntil %s: %s",
                                   res.triggered ? "stopped" : "timeout", res.reason);
        }
    } else if (curMode == EngineMode::Paused) {
        if (pausedFromPlaying_.load(std::memory_order_acquire) &&
            curFrame_.load(std::memory_order_acquire) >= frames_.size()) {
            condStepActive_.store(false, std::memory_order_release);
            condStepTimedOut_    = true;
            condStepArmNextTick_ = false;
            try {
                condStepLastReason_ = "Reached end of tape before condition triggered";
            } catch (...) {
            }
            pausedFromPlaying_.store(false, std::memory_order_release);
            shmDirty_.store(true, std::memory_order_release);
            if (host_ && host_->ChatPrintAsync) {
                host_->ChatPrintAsync("[tas] StepUntil stopped: reached end of tape.");
            }
        } else {
            condStepArmNextTick_ = true;
        }
    }
}

bool TasEngine::StepUntil(const TasCondStepSpec& spec) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] StepUntil failed: TAS engine not initialized.");
        return false;
    }
    if (spec.kind == TasCondStepKind::None) {
        return CancelStepUntil();
    }
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (curM == EngineMode::Restarting || curM == EngineMode::Verify10 ||
        GetRestartStage() != RestartStage::None) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot step-until while restarting or running verify.");
        return false;
    }
    PendingCmd cmd{};
    cmd.kind     = PendingCmdKind::StepUntil;
    cmd.condSpec = spec;
    EnqueuePendingCmd(cmd);
    return true;
}

bool TasEngine::CancelStepUntil() {
    if (!IsInitialized()) return false;
    PendingCmd cmd{};
    cmd.kind = PendingCmdKind::CancelStepUntil;
    EnqueuePendingCmd(cmd);
    return true;
}


} // namespace tas
