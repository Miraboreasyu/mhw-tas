#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

#if TAS_UNIT_TESTS_ENABLED
void TasEngine::AttachCustomBetterInqForTest(const BetterINQ_ApiV1& api, BetterINQ_Session session) noexcept {
    betterInq_.AttachCustomApiForTest(api, session);
    lastAppliedBiqSetId_.store(-1, std::memory_order_release);
    lastObservedBiqActiveSet_  = -1;
    biqActiveSetPatchedToNone_ = false;
    biqSawPatchedNone_         = false;
    cachedShmBiqStatus_        = BetterINQ_Status{};
    lastShmBiqPollMs_          = 0ULL;
    lastShmBiqConnectTryMs_    = 0ULL;
}

#if TAS_DEV_TOOLS
void TasEngine::SetCustomProcessExitForTest(ProcessExitCallback cb, void* userCtx) noexcept {
    customExitCb_  = cb;
    customExitCtx_ = userCtx;
}
#endif

bool TasEngine::ResetEnemyInactiveAnimSlotsOnlyForTest(std::uintptr_t exeBase,
                                                       std::uintptr_t em,
                                                       std::uint32_t* outInactiveResetCount,
                                                       std::uint32_t* outInactiveNzOverCount) noexcept {
    return ResetEnemyInactiveAnimSlotsOnlySEH(exeBase, em, outInactiveResetCount, outInactiveNzOverCount);
}

bool TasEngine::ResetActiveEnemiesF0StateForTest(std::uintptr_t exeBase,
                                                 std::uintptr_t exeEnd,
                                                 std::uint32_t* outEnemyCount,
                                                 std::uint32_t* outAnimSlotsReset,
                                                 std::uint32_t* outAnimNzOver,
                                                 std::uint32_t* outPurgedCollNodes) noexcept {
    return ResetActiveEnemiesF0StateSEH(exeBase, exeEnd, outEnemyCount,
                                        outAnimSlotsReset, outAnimNzOver, outPurgedCollNodes);
}

#endif

bool TasEngine::SetAutoSkipCg(bool enable) {
    autoSkipCg_.store(enable, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Config auto_skip_cg set to %s", enable ? "ON" : "OFF");
    }
    return SaveConfigIni();
}

bool TasEngine::SetAutoSkipCgDelayTicks(std::uint32_t delayTicks) {
    if (delayTicks > kMaxAutoSkipCgDelayTicks) delayTicks = kMaxAutoSkipCgDelayTicks;
    autoSkipCgDelayTicks_.store(delayTicks, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Config auto_skip_cg_delay set to %u ticks", delayTicks);
    }
    return SaveConfigIni();
}

bool TasEngine::SetJoinBlockEnabled(bool enable) {
    joinBlockEnabled_.store(enable, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Config join_block set to %s", enable ? "ON" : "OFF");
    }
    return SaveConfigIni();
}

bool TasEngine::SetHubWarmupQuickReset(bool enable) {
    hubWarmupQuickReset_.store(enable, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Config hub_warmup_quickreset set to %s", enable ? "ON" : "OFF");
    }
    return SaveConfigIni();
}

bool TasEngine::SetPlayUlpTolerance(bool enable) {
    playUlpTolerance_.store(enable, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Config play_ulp_tolerance set to %s", enable ? "ON" : "OFF");
    }
    return SaveConfigIni();
}

bool TasEngine::SetPlayEndMode(TasPlayEndMode mode) {
    const std::uint8_t raw = static_cast<std::uint8_t>(mode);
    const TasPlayEndMode clean =
        (raw <= static_cast<std::uint8_t>(TasPlayEndMode::Continue)) ? mode : TasPlayEndMode::Pause;
    playEndMode_.store(static_cast<std::uint8_t>(clean), std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Config play_end_mode set to %s", PlayEndModeName(clean));
    }
    return SaveConfigIni();
}

TasFreeCamConfig TasEngine::GetFreeCamConfig() const noexcept {
    TasFreeCamConfig cfg{};
    cfg.enabled   = freeCamEnabled_.load(std::memory_order_acquire);
    cfg.pauseOnly = freeCamPauseOnly_.load(std::memory_order_acquire);
    cfg.invertY   = freeCamInvertY_.load(std::memory_order_acquire);
    cfg.mouseSens = freeCamMouseSens_.load(std::memory_order_acquire);
    cfg.stickSens = freeCamStickSens_.load(std::memory_order_acquire);
    cfg.zoomStep  = freeCamZoomStep_.load(std::memory_order_acquire);
    return SanitizeFreeCamConfig(cfg);
}

bool TasEngine::SetFreeCamConfig(int enableOpt,
                                 int pauseOnlyOpt,
                                 int invertYOpt,
                                 float mouseSensOpt,
                                 float stickSensOpt,
                                 float zoomStepOpt,
                                 bool resetNow,
                                 bool persistIni) {
    const TasFreeCamConfig merged = MergeFreeCamConfigOptions(
        GetFreeCamConfig(), enableOpt, pauseOnlyOpt, invertYOpt,
        mouseSensOpt, stickSensOpt, zoomStepOpt);

    freeCamEnabled_.store(merged.enabled, std::memory_order_release);
    freeCamPauseOnly_.store(merged.pauseOnly, std::memory_order_release);
    freeCamInvertY_.store(merged.invertY, std::memory_order_release);
    freeCamMouseSens_.store(merged.mouseSens, std::memory_order_release);
    freeCamStickSens_.store(merged.stickSens, std::memory_order_release);
    freeCamZoomStep_.store(merged.zoomStep, std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);

    const std::uint32_t mainTid = ffMtMainTid_.load(std::memory_order_acquire);
    const bool onMain =
        (mainTid != 0U) && (static_cast<std::uint32_t>(::GetCurrentThreadId()) == mainTid);
    if (onMain) {
        ApplyFreeCamConfigOnMainThread(merged, resetNow);
    } else if (!IsInitialized()) {
        freeCam_.SetConfig(merged);
        if (resetNow) {
            freeCam_.Invalidate(false);
        }
        freeCamDetachedAtomic_.store(freeCam_.IsDetached(), std::memory_order_release);
    } else {
        PendingCmd cmd{};
        cmd.kind     = PendingCmdKind::SetFreeCam;
        cmd.argU32   = PackFreeCamPendingU32(enableOpt, pauseOnlyOpt, invertYOpt, resetNow);
        cmd.argF32   = mouseSensOpt;
        cmd.argF32_2 = stickSensOpt;
        cmd.argF32_3 = zoomStepOpt;
        cmd.argBool  = false;
        EnqueuePendingCmd(cmd);
    }

    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] FreeCam config: enable=%d pause_only=%d invert_y=%d mouse=%.3f stick=%.1f zoom=%.3f reset=%d",
                   merged.enabled ? 1 : 0,
                   merged.pauseOnly ? 1 : 0,
                   merged.invertY ? 1 : 0,
                   static_cast<double>(merged.mouseSens),
                   static_cast<double>(merged.stickSens),
                   static_cast<double>(merged.zoomStep),
                   resetNow ? 1 : 0);
    }
    if (persistIni && !tasDir_.empty()) {
        return SaveConfigIni();
    }
    return true;
}

bool TasEngine::ResetFreeCamView() {
    return SetFreeCamConfig(-1, -1, -1, 0.0f, 0.0f, 0.0f, /*resetNow=*/true, /*persistIni=*/false);
}

TasHotkeyConfig TasEngine::GetHotkeyConfig() const noexcept {
    std::lock_guard<std::mutex> lk(hotkeyMx_);
    return hotkeyCfg_;
}

bool TasEngine::SetHotkeyConfig(const TasHotkeyConfig& cfg, bool persistIni) noexcept {
    TasHotkeyConfig sanitized = cfg;
    sanitized.rewindStepF  = ClampHotkeyRewindStepF(sanitized.rewindStepF);
    sanitized.rewindSmallF = ClampHotkeyRewindSmallF(sanitized.rewindSmallF);
    for (std::size_t i = 0U; i < kTasHotkeyCount; ++i) {
        sanitized.bindings[i].vkCode    &= 0xFFU;
        sanitized.bindings[i].modifiers &= (kMhwOverlayModCtrl | kMhwOverlayModShift | kMhwOverlayModAlt);
        if (sanitized.bindings[i].vkCode == 0U) {
            sanitized.bindings[i].enabled = 0U;
        } else {
            sanitized.bindings[i].enabled = (sanitized.bindings[i].enabled != 0U) ? 1U : 0U;
        }
    }
    {
        std::lock_guard<std::mutex> lk(hotkeyMx_);
        hotkeyCfg_ = sanitized;
    }
    overlayUi_.SyncHotkeysToOverlay(sanitized);
    shmDirty_.store(true, std::memory_order_release);
    if (persistIni) {
        return SaveConfigIni();
    }
    return true;
}

bool TasEngine::SetAutoRec(bool enable, std::string* outMsg) {
    if (!IsInitialized()) {
        if (outMsg) *outMsg = "TAS engine not initialized";
        return false;
    }
    autoRecEnabled_.store(enable, std::memory_order_release);
    (void)SaveConfigIni();
    shmDirty_.store(true, std::memory_order_release);

    PendingCmd cmd{};
    cmd.kind    = PendingCmdKind::SetAutoRec;
    cmd.argBool = enable;
    EnqueuePendingCmd(cmd);

    bool inQuestNow = false;
    std::uint32_t qidNow = 0U;
    std::uintptr_t plNow = 0U;
    PollRestartWorldState(inQuestNow, qidNow, plNow);
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));

    if (outMsg) {
        if (enable) {
            if (inQuestNow && curM == EngineMode::Idle) {
                *outMsg = "Auto-Record armed — will start on next quest / reset";
            } else {
                *outMsg = "Auto-Record ON (solo quests auto-saved to tas\\auto\\)";
            }
        } else {
            *outMsg = "Auto-Record OFF";
        }
    }
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] AutoRec toggled -> %s (inQuest=%d mode=%s)",
                   enable ? "ON" : "OFF", inQuestNow ? 1 : 0, ModeName(curM));
    }
    return true;
}

bool TasEngine::SetAutoRecMaxResets(std::uint32_t maxResets) {
    if (maxResets < kMinAutoRecMaxResets) maxResets = kMinAutoRecMaxResets;
    if (maxResets > kMaxAutoRecMaxResets) maxResets = kMaxAutoRecMaxResets;
    autoRecMaxResets_.store(maxResets, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Config auto_rec_max_resets set to %u", maxResets);
    }
    return SaveConfigIni();
}

bool TasEngine::IsMultiplayerQuestLive() const noexcept {
    bool inQuest = false;
    std::uint32_t qid = 0U;
    std::uintptr_t pl = 0U;
    PollRestartWorldState(inQuest, qid, pl);
    return CheckMultiplayerQuestNow(inQuest);
}

void TasEngine::LoadConfigIni() noexcept {
    std::unique_lock<std::mutex> iniLk(configIniMx_);
    autoSkipCg_.store(true, std::memory_order_release); // Default ON per #138
    autoSkipCgDelayTicks_.store(kDefaultAutoSkipCgDelayTicks, std::memory_order_release);
    joinBlockEnabled_.store(true, std::memory_order_release); // Default ON per #245
    hubWarmupQuickReset_.store(true, std::memory_order_release);
    playUlpTolerance_.store(true, std::memory_order_release);
    playEndMode_.store(static_cast<std::uint8_t>(TasPlayEndMode::Pause), std::memory_order_release);
    autoRecEnabled_.store(false, std::memory_order_release);
    autoRecActiveAtomic_.store(false, std::memory_order_release);
    autoRecMaxResets_.store(kDefaultAutoRecMaxResets, std::memory_order_release);
    autoRecActive_                   = false;
    autoRecSuppressedUntilNextQuest_ = false;
    autoRecMultiWarned_              = false;
    autoRecWatcherInit_              = false;
    autoRecPrevInQuest_              = false;
    autoRecPrevBiqRestartStage_      = -1;
    autoRecPrevWorldEnterSeq_        = 0U;
    autoRecQuestId_                  = 0U;
    recSawInQuest_                   = false;
    recSawClear_                     = false;
    recSawFail_                      = false;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        lastAutoSavedTape_.clear();
    }
    configuredTargetFps_.store(kFixedFps, std::memory_order_release);
    targetFps_.store(kFixedFps, std::memory_order_release);
    ffMode_.store(static_cast<std::uint8_t>(TasFfMode::RenderSkip), std::memory_order_release);
    ffPreviewMs_.store(kTasFfPreviewDefaultMs, std::memory_order_release);
    ffMtCtrl_.SetConfigMode(TasFfMtMode::Tier1a);
    ffMtCtrl_.SetConfig1xMode(TasFfMt1xMode::Auto);
    ffMtCtrl_.SetRequestedThreads(kFfMtThreadsAuto);
    ffMtCtrl_.SetVfxLinesEnabled(true); // Default ON: deterministic Line 19/34 VFX split-pass MT (toggle via ff_mt_vfx_lines=0)
    TasRewindConfig rwCfg{};
    rewind_.SetConfig(rwCfg);
    TasFreeCamConfig fcCfg{};
    freeCamEnabled_.store(fcCfg.enabled, std::memory_order_release);
    freeCamPauseOnly_.store(fcCfg.pauseOnly, std::memory_order_release);
    freeCamInvertY_.store(fcCfg.invertY, std::memory_order_release);
    freeCamMouseSens_.store(fcCfg.mouseSens, std::memory_order_release);
    freeCamStickSens_.store(fcCfg.stickSens, std::memory_order_release);
    freeCamZoomStep_.store(fcCfg.zoomStep, std::memory_order_release);
    {
        const std::uint32_t mainTid = ffMtMainTid_.load(std::memory_order_acquire);
        if (!IsInitialized() ||
            (mainTid != 0U && static_cast<std::uint32_t>(::GetCurrentThreadId()) == mainTid)) {
            freeCam_.SetConfig(fcCfg);
        }
    }
    TasHotkeyConfig hkCfg = MakeDefaultHotkeyConfig();
    {
        std::lock_guard<std::mutex> hlk(hotkeyMx_);
        hotkeyCfg_ = hkCfg;
    }
    try {
        const std::string cfgPath = tasDir_ + "\\mhw_tas.ini";
        std::string content;
        if (!ReadTextFileSimple(cfgPath, content)) return;
        if (content.size() >= 3U &&
            static_cast<unsigned char>(content[0]) == 0xEFU &&
            static_cast<unsigned char>(content[1]) == 0xBBU &&
            static_cast<unsigned char>(content[2]) == 0xBFU) {
            content.erase(0U, 3U);
        }

        std::size_t pos = 0U;
        while (pos < content.size()) {
            const std::size_t nl = content.find('\n', pos);
            std::string line = (nl == std::string::npos) ? content.substr(pos) : content.substr(pos, nl - pos);
            pos = (nl == std::string::npos) ? content.size() : (nl + 1U);

            const std::size_t hashPos = line.find_first_of("#;");
            if (hashPos != std::string::npos) line.resize(hashPos);
            line = TrimAscii(line);
            if (line.empty() || line[0] == '[') continue;
            const std::size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string key = TrimAscii(line.substr(0U, eq));
            const std::string val = TrimAscii(line.substr(eq + 1U));
            if (StrIEqAscii(key, "auto_skip_cg")) {
                autoSkipCg_.store(ParseIniBoolVal(val, true), std::memory_order_release);
            } else if (StrIEqAscii(key, "auto_skip_cg_delay") ||
                       StrIEqAscii(key, "cg_skip_delay") ||
                       StrIEqAscii(key, "cg_skip_delay_ticks") ||
                       StrIEqAscii(key, "auto_skip_cg_delay_ticks")) {
                std::uint32_t parsed = 0U;
                if (ParseIniDecU32(val, parsed)) {
                    if (parsed > kMaxAutoSkipCgDelayTicks) parsed = kMaxAutoSkipCgDelayTicks;
                    autoSkipCgDelayTicks_.store(parsed, std::memory_order_release);
                }
            } else if (StrIEqAscii(key, "join_block")) {
                joinBlockEnabled_.store(ParseIniBoolVal(val, true), std::memory_order_release);
            } else if (StrIEqAscii(key, "hub_warmup_quickreset") || StrIEqAscii(key, "hub_warmup")) {
                hubWarmupQuickReset_.store(ParseIniBoolVal(val, true), std::memory_order_release);
            } else if (StrIEqAscii(key, "play_ulp_tolerance") || StrIEqAscii(key, "ulp_tolerance")) {
                playUlpTolerance_.store(ParseIniBoolVal(val, true), std::memory_order_release);
            } else if (StrIEqAscii(key, "play_end_mode") || StrIEqAscii(key, "play_end") || StrIEqAscii(key, "on_play_end")) {
                TasPlayEndMode parsedPe = TasPlayEndMode::Pause;
                if (ParsePlayEndModeStr(val.c_str(), parsedPe)) {
                    playEndMode_.store(static_cast<std::uint8_t>(parsedPe), std::memory_order_release);
                }
            } else if (StrIEqAscii(key, "auto_rec")) {
                autoRecEnabled_.store(ParseIniBoolVal(val, false), std::memory_order_release);
            } else if (StrIEqAscii(key, "auto_rec_max_resets")) {
                std::uint32_t parsed = 0U;
                if (ParseIniDecU32(val, parsed)) {
                    if (parsed < kMinAutoRecMaxResets) parsed = kMinAutoRecMaxResets;
                    if (parsed > kMaxAutoRecMaxResets) parsed = kMaxAutoRecMaxResets;
                    autoRecMaxResets_.store(parsed, std::memory_order_release);
                }
            } else if (StrIEqAscii(key, "target_fps")) {
                char* endp = nullptr;
                const float parsed = std::strtof(val.c_str(), &endp);
                while (endp && (*endp == ' ' || *endp == '\t')) ++endp;
                if (endp && endp != val.c_str() && *endp == '\0' && std::isfinite(parsed) &&
                    parsed >= kMinTargetFps && parsed <= kMaxTargetFps) {
                    configuredTargetFps_.store(parsed, std::memory_order_release);
                    targetFps_.store(parsed, std::memory_order_release);
                }
            } else if (StrIEqAscii(key, "ff_mode")) {
                if (StrIEqAscii(val, "render") || StrIEqAscii(val, "tier1") || val == "0") {
                    ffMode_.store(static_cast<std::uint8_t>(TasFfMode::Render), std::memory_order_release);
                } else if (StrIEqAscii(val, "skip") || StrIEqAscii(val, "renderskip") ||
                           StrIEqAscii(val, "render_skip") || StrIEqAscii(val, "tier2") || val == "1") {
                    ffMode_.store(static_cast<std::uint8_t>(TasFfMode::RenderSkip), std::memory_order_release);
                }
            } else if (StrIEqAscii(key, "ff_preview_ms")) {
                std::uint32_t parsed = 0U;
                if (ParseIniDecU32(val, parsed) && parsed > 0U) {
                    ffPreviewMs_.store(ClampFfPreviewMs(parsed), std::memory_order_release);
                }
            } else if (StrIEqAscii(key, "ff_mt_mode")) {
                TasFfMtMode parsedMt = TasFfMtMode::Tier1a;
                if (ParseFfMtMode(val.c_str(), parsedMt)) {
                    ffMtCtrl_.SetConfigMode(parsedMt);
                }
            } else if (StrIEqAscii(key, "ff_mt_1x")) {
                TasFfMt1xMode parsed1x = TasFfMt1xMode::Auto;
                if (ParseFfMt1xMode(val.c_str(), parsed1x)) {
                    ffMtCtrl_.SetConfig1xMode(parsed1x);
                }
            } else if (StrIEqAscii(key, "ff_mt_threads")) {
                if (StrIEqAscii(val, "auto")) {
                    ffMtCtrl_.SetRequestedThreads(kFfMtThreadsAuto);
                } else {
                    std::uint32_t parsed = 0U;
                    if (ParseIniDecU32(val, parsed)) {
                        ffMtCtrl_.SetRequestedThreads(ClampFfMtRequestedThreads(parsed));
                    }
                }
            } else if (StrIEqAscii(key, "ff_mt_vfx_lines")) {
                ffMtCtrl_.SetVfxLinesEnabled(ParseIniBoolVal(val, true));
            } else if (StrIEqAscii(key, "rewind_enabled")) {
                rwCfg.enabled = ParseIniBoolVal(val, true);
            } else if (StrIEqAscii(key, "rewind_interval_f")) {
                std::uint32_t parsed = 0U;
                if (ParseIniDecU32(val, parsed) && parsed >= 1U) {
                    rwCfg.keyframeIntervalF = ClampRewindIntervalF(parsed);
                }
            } else if (StrIEqAscii(key, "rewind_budget_mb")) {
                std::uint32_t parsed = 0U;
                if (ParseIniDecU32(val, parsed) && parsed >= 1U) {
                    rwCfg.ramBudgetMb = ClampRewindBudgetMb(parsed);
                }
            } else if (StrIEqAscii(key, "rewind_diag_scan")) {
                rwCfg.diagScan = ParseIniBoolVal(val, false);
            } else if (StrIEqAscii(key, "freecam_enable") || StrIEqAscii(key, "freecam_enabled")) {
                fcCfg.enabled = ParseIniBoolVal(val, false);
            } else if (StrIEqAscii(key, "freecam_pause_only")) {
                fcCfg.pauseOnly = ParseIniBoolVal(val, false);
            } else if (StrIEqAscii(key, "freecam_invert_y")) {
                fcCfg.invertY = ParseIniBoolVal(val, false);
            } else if (StrIEqAscii(key, "freecam_mouse_sens")) {
                char* endp = nullptr;
                const float parsed = std::strtof(val.c_str(), &endp);
                while (endp && (*endp == ' ' || *endp == '\t')) ++endp;
                if (endp && endp != val.c_str() && *endp == '\0' && std::isfinite(parsed) && parsed > 0.0f) {
                    fcCfg.mouseSens = parsed;
                }
            } else if (StrIEqAscii(key, "freecam_stick_sens")) {
                char* endp = nullptr;
                const float parsed = std::strtof(val.c_str(), &endp);
                while (endp && (*endp == ' ' || *endp == '\t')) ++endp;
                if (endp && endp != val.c_str() && *endp == '\0' && std::isfinite(parsed) && parsed > 0.0f) {
                    fcCfg.stickSens = parsed;
                }
            } else if (StrIEqAscii(key, "freecam_zoom_step")) {
                char* endp = nullptr;
                const float parsed = std::strtof(val.c_str(), &endp);
                while (endp && (*endp == ' ' || *endp == '\t')) ++endp;
                if (endp && endp != val.c_str() && *endp == '\0' && std::isfinite(parsed) && parsed > 0.0f) {
                    fcCfg.zoomStep = parsed;
                }
            } else if (StrIEqAscii(key, "hotkey_rewind_step_f")) {
                std::uint32_t parsed = 0U;
                if (ParseIniDecU32(val, parsed) && parsed >= 1U) {
                    hkCfg.rewindStepF = ClampHotkeyRewindStepF(parsed);
                }
            } else if (StrIEqAscii(key, "hotkey_rewind_small_f")) {
                std::uint32_t parsed = 0U;
                if (ParseIniDecU32(val, parsed) && parsed >= 1U) {
                    hkCfg.rewindSmallF = ClampHotkeyRewindSmallF(parsed);
                }
            } else {
                for (std::size_t i = 0U; i < kTasHotkeyCount; ++i) {
                    const TasHotkeySpec& sp = GetTasHotkeySpec(i);
                    if (StrIEqAscii(key, sp.iniKey)) {
                        std::uint32_t parsedVk = 0U;
                        std::uint32_t parsedMods = 0U;
                        bool parsedEn = false;
                        if (ParseHotkeyString(val.c_str(), parsedVk, parsedMods, parsedEn)) {
                            if (parsedEn) {
                                hkCfg.bindings[i].vkCode    = parsedVk;
                                hkCfg.bindings[i].modifiers = parsedMods;
                                hkCfg.bindings[i].enabled   = 1U;
                            } else {
                                hkCfg.bindings[i].vkCode    = sp.defaultVk;
                                hkCfg.bindings[i].modifiers = sp.defaultMods;
                                hkCfg.bindings[i].enabled   = 0U;
                            }
                        }
                        break;
                    }
                }
            }
        }
        rewind_.SetConfig(rwCfg);
        fcCfg = SanitizeFreeCamConfig(fcCfg);
        freeCamEnabled_.store(fcCfg.enabled, std::memory_order_release);
        freeCamPauseOnly_.store(fcCfg.pauseOnly, std::memory_order_release);
        freeCamInvertY_.store(fcCfg.invertY, std::memory_order_release);
        freeCamMouseSens_.store(fcCfg.mouseSens, std::memory_order_release);
        freeCamStickSens_.store(fcCfg.stickSens, std::memory_order_release);
        freeCamZoomStep_.store(fcCfg.zoomStep, std::memory_order_release);
        {
            const std::uint32_t mainTid = ffMtMainTid_.load(std::memory_order_acquire);
            if (!IsInitialized() ||
                (mainTid != 0U && static_cast<std::uint32_t>(::GetCurrentThreadId()) == mainTid)) {
                freeCam_.SetConfig(fcCfg);
                freeCamDetachedAtomic_.store(freeCam_.IsDetached(), std::memory_order_release);
            } else {
                PendingCmd cmd{};
                cmd.kind     = PendingCmdKind::SetFreeCam;
                cmd.argU32   = PackFreeCamPendingU32(fcCfg.enabled ? 1 : 0,
                                                     fcCfg.pauseOnly ? 1 : 0,
                                                     fcCfg.invertY ? 1 : 0,
                                                     false);
                cmd.argF32   = fcCfg.mouseSens;
                cmd.argF32_2 = fcCfg.stickSens;
                cmd.argF32_3 = fcCfg.zoomStep;
                cmd.argBool  = false;
                EnqueuePendingCmd(cmd);
            }
        }
        {
            std::lock_guard<std::mutex> hlk(hotkeyMx_);
            hotkeyCfg_ = hkCfg;
        }
        iniLk.unlock();
        overlayUi_.SyncHotkeysToOverlay(hkCfg);
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Loaded %s (auto_skip_cg=%d, auto_skip_cg_delay=%u, join_block=%d, hub_warmup=%d, ulp_tol=%d, play_end=%s, auto_rec=%d, auto_rec_max_resets=%u, target_fps=%.1f, ff_mode=%s, ff_preview_ms=%u, ff_mt_mode=%s, ff_mt_1x=%s, ff_mt_threads=%u, ff_mt_vfx_lines=%d, rewind=%d/%uMB/%uF/diag=%d)",
                       cfgPath.c_str(),
                       autoSkipCg_.load(std::memory_order_acquire) ? 1 : 0,
                       autoSkipCgDelayTicks_.load(std::memory_order_acquire),
                       joinBlockEnabled_.load(std::memory_order_acquire) ? 1 : 0,
                       hubWarmupQuickReset_.load(std::memory_order_acquire) ? 1 : 0,
                       playUlpTolerance_.load(std::memory_order_acquire) ? 1 : 0,
                       PlayEndModeName(GetPlayEndMode()),
                       autoRecEnabled_.load(std::memory_order_acquire) ? 1 : 0,
                       autoRecMaxResets_.load(std::memory_order_acquire),
                       static_cast<double>(GetTargetFps()),
                       FfModeName(GetFfMode()),
                       static_cast<unsigned>(GetFfPreviewMs()),
                       FfMtModeName(GetFfMtMode()),
                       FfMt1xModeName(GetFfMt1xMode()),
                       static_cast<unsigned>(GetFfMtRequestedThreads()),
                       GetFfMtVfxLinesEnabled() ? 1 : 0,
                       rwCfg.enabled ? 1 : 0,
                       static_cast<unsigned>(rwCfg.ramBudgetMb),
                       static_cast<unsigned>(rwCfg.keyframeIntervalF),
                       rwCfg.diagScan ? 1 : 0);
        }
    } catch (...) {
    }
}

bool TasEngine::SaveConfigIni() const noexcept {
    std::lock_guard<std::mutex> iniLk(configIniMx_);
    try {
        if (tasDir_.empty()) return false;
        MakeDirectoryRecursiveA(tasDir_);
        const std::string cfgPath = tasDir_ + "\\mhw_tas.ini";
        const TasRewindConfig rwCfg = rewind_.GetConfig();
        const TasFreeCamConfig fcCfg = GetFreeCamConfig();
        TasHotkeyConfig hkCfg{};
        {
            std::lock_guard<std::mutex> hlk(hotkeyMx_);
            hkCfg = hotkeyCfg_;
        }
        char buf[3072]{};
        int off = std::snprintf(buf, sizeof(buf),
                      "# MHW:I 15.23 rng_tas persistent config\n"
                      "[tas]\n"
                      "auto_skip_cg = %d\n"
                      "auto_skip_cg_delay = %u\n"
                      "join_block = %d\n"
                      "hub_warmup_quickreset = %d\n"
                      "play_ulp_tolerance = %d\n"
                      "play_end_mode = %s\n"
                      "auto_rec = %d\n"
                      "auto_rec_max_resets = %u\n"
                      "target_fps = %.2f\n"
                      "ff_mode = %s\n"
                      "ff_preview_ms = %u\n"
                      "ff_mt_mode = %s\n"
                      "ff_mt_1x = %s\n"
                      "ff_mt_threads = %u\n"
                      "ff_mt_vfx_lines = %d\n"
                      "rewind_enabled = %d\n"
                      "rewind_interval_f = %u\n"
                      "rewind_budget_mb = %u\n"
                      "rewind_diag_scan = %d\n"
                      "freecam_enable = %d\n"
                      "freecam_pause_only = %d\n"
                      "freecam_invert_y = %d\n"
                      "freecam_mouse_sens = %.3f\n"
                      "freecam_stick_sens = %.2f\n"
                      "freecam_zoom_step = %.3f\n"
                      "\n[hotkeys]\n",
                      autoSkipCg_.load(std::memory_order_acquire) ? 1 : 0,
                      autoSkipCgDelayTicks_.load(std::memory_order_acquire),
                      joinBlockEnabled_.load(std::memory_order_acquire) ? 1 : 0,
                      hubWarmupQuickReset_.load(std::memory_order_acquire) ? 1 : 0,
                      playUlpTolerance_.load(std::memory_order_acquire) ? 1 : 0,
                      PlayEndModeName(GetPlayEndMode()),
                      autoRecEnabled_.load(std::memory_order_acquire) ? 1 : 0,
                      autoRecMaxResets_.load(std::memory_order_acquire),
                      static_cast<double>(SanitizeTargetFps(configuredTargetFps_.load(std::memory_order_acquire))),
                      FfModeName(GetFfMode()),
                      static_cast<unsigned>(GetFfPreviewMs()),
                      FfMtModeName(GetFfMtMode()),
                      FfMt1xModeName(GetFfMt1xMode()),
                      static_cast<unsigned>(GetFfMtRequestedThreads()),
                      GetFfMtVfxLinesEnabled() ? 1 : 0,
                      rwCfg.enabled ? 1 : 0,
                      static_cast<unsigned>(rwCfg.keyframeIntervalF),
                      static_cast<unsigned>(rwCfg.ramBudgetMb),
                      rwCfg.diagScan ? 1 : 0,
                      fcCfg.enabled ? 1 : 0,
                      fcCfg.pauseOnly ? 1 : 0,
                      fcCfg.invertY ? 1 : 0,
                      static_cast<double>(fcCfg.mouseSens),
                      static_cast<double>(fcCfg.stickSens),
                      static_cast<double>(fcCfg.zoomStep));
        if (off < 0) off = 0;
        for (std::size_t i = 0U; i < kTasHotkeyCount && static_cast<std::size_t>(off) < sizeof(buf); ++i) {
            const TasHotkeySpec& sp = GetTasHotkeySpec(i);
            char keyStr[64]{};
            FormatHotkeyString(hkCfg.bindings[i].vkCode,
                               hkCfg.bindings[i].modifiers,
                               hkCfg.bindings[i].enabled != 0U,
                               keyStr, sizeof(keyStr));
            const int n = std::snprintf(buf + off, sizeof(buf) - static_cast<std::size_t>(off),
                                        "%s = %s\n", sp.iniKey, keyStr);
            if (n > 0) off += n;
        }
        if (static_cast<std::size_t>(off) < sizeof(buf)) {
            (void)std::snprintf(buf + off, sizeof(buf) - static_cast<std::size_t>(off),
                                "hotkey_rewind_step_f = %u\n"
                                "hotkey_rewind_small_f = %u\n",
                                static_cast<unsigned>(ClampHotkeyRewindStepF(hkCfg.rewindStepF)),
                                static_cast<unsigned>(ClampHotkeyRewindSmallF(hkCfg.rewindSmallF)));
        }
        return WriteTextFileAtomic(cfgPath, buf);
    } catch (...) {
        return false;
    }
}


} // namespace tas
