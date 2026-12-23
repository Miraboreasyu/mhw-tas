#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

#if TAS_DEV_TOOLS
namespace engine_detail {
DWORD WINAPI AutoExitThreadProc(LPVOID param) {
    const auto* args = static_cast<const AutoExitThreadArgs*>(param);
    const std::uint32_t code = args ? args->exitCode : 1U;
    delete args;
    ::Sleep(300U);
    ::TerminateProcess(::GetCurrentProcess(), code);
    return code;
}

} // namespace engine_detail

void TasEngine::LoadAutoVerifyJobIni() noexcept {
    autoVerifyJob_                = AutoVerifyJobConfig{};
    autoVerifyArmed_.store(false, std::memory_order_release);
    autoVerifyExitOnComplete_     = false;
    autoVerifyAutoSkipCgOverride_ = false;
    autoVerifyReadySinceMs_       = 0ULL;
    try {
        const std::string jobPath = tasDir_ + "\\autoverify.ini";
        std::string content;
        if (!ReadTextFileSimple(jobPath, content)) return;

        AutoVerifyJobConfig job{};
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

            if (StrIEqAscii(key, "enabled")) {
                job.enabled = ParseIniBoolVal(val, false);
            } else if (StrIEqAscii(key, "oneshot")) {
                job.oneshot = ParseIniBoolVal(val, true);
            } else if (StrIEqAscii(key, "tape")) {
                job.tape = val.empty() ? std::string() : SanitizeTapeNameImpl(val.c_str());
            } else if (StrIEqAscii(key, "trials")) {
                std::uint32_t v = 0U;
                job.trials = (ParseIniDecU32(val, v) && v >= 2U && v <= 100U) ? v : 2U;
            } else if (StrIEqAscii(key, "ff")) {
                if (StrIEqAscii(val, "all") || StrIEqAscii(val, "ff-all") || StrIEqAscii(val, "turbo") || StrIEqAscii(val, "2")) {
                    job.ffMode = VerifyFfMode::All;
                } else if (StrIEqAscii(val, "off") || StrIEqAscii(val, "1x") || StrIEqAscii(val, "0")) {
                    job.ffMode = VerifyFfMode::Off;
                } else {
                    job.ffMode = VerifyFfMode::Compare;
                }
            } else if (StrIEqAscii(key, "quest_id")) {
                std::uint32_t v = 0U;
                if (ParseIniDecU32(val, v)) {
                    job.questId = v;
                }
            } else if (StrIEqAscii(key, "auto_exit")) {
                job.autoExit = ParseIniBoolVal(val, true);
            } else if (StrIEqAscii(key, "auto_skip_cg")) {
                job.autoSkipCg = ParseIniBoolVal(val, true);
            } else if (StrIEqAscii(key, "check_ref_fp")) {
                job.checkRefFp = ParseIniBoolVal(val, false);
            } else if (StrIEqAscii(key, "ready_settle_ms")) {
                std::uint32_t ms = 0U;
                job.readySettleMs = (ParseIniDecU32(val, ms) && ms <= 60000U) ? ms : 1500U;
            }
        }

        if (!job.enabled) return;
        autoVerifyJob_ = job;
        autoVerifyArmed_.store(true, std::memory_order_release);
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Armed autoverify job from %s (tape='%s', trials=%u, ff=%s, qid=%u, oneshot=%d, auto_exit=%d, auto_skip_cg=%d, check_ref_fp=%d, settle=%ums)",
                       jobPath.c_str(), job.tape.c_str(), job.trials, VerifyFfModeName(job.ffMode),
                       job.questId, job.oneshot ? 1 : 0, job.autoExit ? 1 : 0,
                       job.autoSkipCg ? 1 : 0, job.checkRefFp ? 1 : 0, job.readySettleMs);
        }
    } catch (...) {
    }
}

void TasEngine::ConsumeAutoVerifyOneshotIni() noexcept {
    if (!autoVerifyJob_.oneshot || tasDir_.empty()) return;
    try {
        const std::string jobPath = tasDir_ + "\\autoverify.ini";
        const char* ffStr = (autoVerifyJob_.ffMode == VerifyFfMode::All)     ? "all"
                          : (autoVerifyJob_.ffMode == VerifyFfMode::Compare) ? "compare"
                                                                             : "off";
        char buf[768]{};
        std::snprintf(buf, sizeof(buf),
                      "# Consumed oneshot autoverify job (enabled set to 0 atomically)\n"
                      "[autoverify]\n"
                      "enabled = 0\n"
                      "oneshot = 1\n"
                      "tape = %s\n"
                      "trials = %u\n"
                      "ff = %s\n"
                      "quest_id = %u\n"
                      "auto_exit = %d\n"
                      "auto_skip_cg = %d\n"
                      "check_ref_fp = %d\n"
                      "ready_settle_ms = %u\n",
                      autoVerifyJob_.tape.c_str(),
                      autoVerifyJob_.trials,
                      ffStr,
                      autoVerifyJob_.questId,
                      autoVerifyJob_.autoExit ? 1 : 0,
                      autoVerifyJob_.autoSkipCg ? 1 : 0,
                      autoVerifyJob_.checkRefFp ? 1 : 0,
                      autoVerifyJob_.readySettleMs);
        if (WriteTextFileAtomic(jobPath, buf) && host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Consumed oneshot autoverify.ini (enabled=0 written atomically).");
        }
    } catch (...) {
    }
}

void TasEngine::TriggerAutoVerifyExitIfArmed(std::uintptr_t /*mhMain*/, bool passedAll, const char* reasonTag) noexcept {
    if (!autoVerifyExitOnComplete_) return;
    autoVerifyExitOnComplete_     = false;
    autoVerifyAutoSkipCgOverride_ = false;
    verify10RequireRefFp_         = false;
    const std::uint32_t exitCode  = passedAll ? 0U : 1U;
    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] Auto-verify finished (%s, passed=%u/%u) -> exiting process with code %u",
                   reasonTag ? reasonTag : "DONE",
                   verify10Passed_.load(std::memory_order_acquire),
                   verify10TotalTrials_.load(std::memory_order_acquire),
                   exitCode);
    }
#if TAS_UNIT_TESTS_ENABLED
    if (customExitCb_) {
        customExitCb_(exitCode, customExitCtx_);
        return;
    }
#endif
    // Pin DLL before spawning detached exit thread so FreeLibrary within 300ms cannot unmap AutoExitThreadProc (P0-7).
    HMODULE pinnedMod = nullptr;
    (void)::GetModuleHandleExA(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCSTR>(&AutoExitThreadProc),
        &pinnedMod);
    auto* args = new (std::nothrow) AutoExitThreadArgs{ exitCode };
    HANDLE h = ::CreateThread(nullptr, 0U, &AutoExitThreadProc, args, 0U, nullptr);
    if (h) {
        ::CloseHandle(h);
    } else {
        delete args;
        ::Sleep(300U);
        ::TerminateProcess(::GetCurrentProcess(), exitCode);
    }
}

void TasEngine::StepAutoVerifyTriggerOnMainThread(std::uintptr_t mhMain) noexcept {
    if (!autoVerifyArmed_.load(std::memory_order_acquire)) return;
    if (static_cast<EngineMode>(mode_.load(std::memory_order_acquire)) != EngineMode::Idle ||
        GetRestartStage() != RestartStage::None) {
        return;
    }

    bool readyNow = false;
    if (betterInq_.EnsureConnected()) {
        BetterINQ_Status st{};
        if (betterInq_.GetStatus(st) &&
            st.ready && st.enabled && st.characterLinked && st.startupReady &&
            st.loading == 0U && st.restartStage == 0) {
            if (FindMainPlayerSEH(exeBase_, exeEnd_) != 0U) {
                readyNow = true;
            }
        }
    }

    if (!readyNow) {
        autoVerifyReadySinceMs_ = 0ULL;
        return;
    }

    const std::uint64_t nowMs = ::GetTickCount64();
    if (autoVerifyReadySinceMs_ == 0ULL) {
        autoVerifyReadySinceMs_ = nowMs;
        if (autoVerifyJob_.readySettleMs > 0U) return;
    }
    if ((nowMs - autoVerifyReadySinceMs_) < static_cast<std::uint64_t>(autoVerifyJob_.readySettleMs)) {
        return;
    }

    // Ready gate settled: disarm & consume oneshot atomically BEFORE touching tape/verify!
    autoVerifyArmed_.store(false, std::memory_order_release);
    autoVerifyReadySinceMs_       = 0ULL;
    ConsumeAutoVerifyOneshotIni();
    autoVerifyExitOnComplete_     = autoVerifyJob_.autoExit;
    autoVerifyAutoSkipCgOverride_ = autoVerifyJob_.autoSkipCg;
    verify10RequireRefFp_         = autoVerifyJob_.checkRefFp;

    if (!autoVerifyJob_.tape.empty()) {
        std::string loadErr;
        if (!LoadTapeOnMainThread(autoVerifyJob_.tape, &loadErr)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Auto-verify load '%s' FAILED: %s",
                           autoVerifyJob_.tape.c_str(), loadErr.c_str());
            }
            verify10Trial_.store(0U, std::memory_order_release);
            verify10TotalTrials_.store(autoVerifyJob_.trials, std::memory_order_release);
            verify10Passed_.store(0U, std::memory_order_release);
            verify10FfMode_              = autoVerifyJob_.ffMode;
            verify10TargetFrames_        = 0U;
            verify10HasRef_              = false;
            verify10RefFpStatus_         = RefFpStatus::None;
            verify10RefFpCheckActive_    = false;
            verify10RefFpDiffFound_      = false;
            verify10RefFpMatchedFrames_  = 0U;
            verify10RefFpTotalFrames_    = 0U;
            verify10RefFpFirstDiffFrame_ = 0U;
            try { verify10RefFpDetail_ = "tape_load_failed"; } catch (...) {}
            verify10ReportLines_.clear();
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                tapeName_ = autoVerifyJob_.tape;
            }
            try {
                verify10ReportLines_.push_back(
                    std::string("[abort] Failed to load tape '") + autoVerifyJob_.tape + "': " + loadErr);
            } catch (...) {
            }
            WriteVerify10ReportFile(false, "ABORTED_LOAD_FAIL");
            RestoreAllEngineOverrides(mhMain);
            TriggerAutoVerifyExitIfArmed(mhMain, false, "ABORTED_LOAD_FAIL");
            return;
        }
    }

    std::uint32_t qid = autoVerifyJob_.questId;
    if (qid == 0U && !autoVerifyJob_.tape.empty()) {
        std::lock_guard<std::mutex> lk(stateMx_);
        qid = tapeMeta_.questId;
    }
    if (qid == 0U) qid = addr::kQuestIdFatalis;

    // Hub warm-up entry (#189): when triggered from Seliana/Astera Hub (`!inQuest`), perform 1 warm-up
    // quest entry first so ALL 1..N verify trials execute the identical in-quest QuickReset path!
    bool           inQuestNow = false;
    std::uint32_t  questIdNow = 0U;
    std::uintptr_t curPlNow   = 0U;
    PollRestartWorldState(inQuestNow, questIdNow, curPlNow);
    if (!inQuestNow) {
        ClearHubWarmupContext();
        hubWarmupCtx_.continuation      = HubWarmupContinuation::Verify10;
        hubWarmupCtx_.questId           = qid;
        hubWarmupCtx_.verifyTrials      = autoVerifyJob_.trials;
        hubWarmupCtx_.verifyFfMode      = autoVerifyJob_.ffMode;
        hubWarmupCtx_.verifyMaxFrames   = 0U;
        hubWarmupCtx_.fromDevAutoVerify = true;
        verify10Active_.store(false, std::memory_order_release);
        verify10Trial_.store(0U, std::memory_order_release);
        verify10TotalTrials_.store(autoVerifyJob_.trials, std::memory_order_release);
        verify10Passed_.store(0U, std::memory_order_release);
        verify10FfMode_       = autoVerifyJob_.ffMode;
        verify10TargetFrames_        = !frames_.empty() ? frames_.size() : kDefaultVerify10Frames;
        verify10HasRef_              = false;
        verify10RefFpStatus_         = RefFpStatus::None;
        verify10RefFpCheckActive_    = false;
        verify10RefFpDiffFound_      = false;
        verify10RefFpMatchedFrames_  = 0U;
        verify10RefFpTotalFrames_    = frames_.size();
        verify10RefFpFirstDiffFrame_ = 0U;
        try { verify10RefFpDetail_ = "pending_warmup"; } catch (...) {}
        verify10ReportLines_.clear();
        BeginRestartSequence(qid, PostRestartAction::AutoVerifyWarmup);
        hasActiveInjectFrame_.store(false, std::memory_order_release);
        ApplyTurboState(mhMain, false);
        ApplyPauseRegisters(mhMain, false, 0);
        mode_.store(static_cast<std::uint8_t>(EngineMode::Restarting), std::memory_order_release);
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Auto-verify triggered in Hub (!inQuest) -> starting warm-up entry into Q%u before %u-trial verify...",
                       qid, autoVerifyJob_.trials);
        }
        return;
    }

    StartVerify10OnMainThread(mhMain, qid, autoVerifyJob_.trials, autoVerifyJob_.ffMode);
}
#endif // TAS_DEV_TOOLS

Hook0Health TasEngine::GetHook0Health(std::uint8_t outLiveBytes[8], bool* outHasBytes) const noexcept {
    if (outHasBytes) *outHasBytes = false;
    if (outLiveBytes) std::memset(outLiveBytes, 0, 8U);

    std::lock_guard<std::mutex> lk(hook0Mx_);
    const AtomicDetour& h0 = hooks_[addr::kHookMainUpdateTiming];
    if (!h0.IsInstalled()) {
        return Hook0Health::NotInstalled;
    }

    std::uint8_t live[8]{};
    std::size_t  liveLen = 0U;
    const bool hasLive = h0.ReadLiveSiteBytes(live, liveLen);
    if (outHasBytes) *outHasBytes = hasLive;
    if (outLiveBytes && hasLive) std::memcpy(outLiveBytes, live, 8U);

    if (h0.MatchesInstalledPatchAtSite()) {
        return Hook0Health::Ok;
    }

    const std::uint64_t ticks = mainTimingTicks_.load(std::memory_order_acquire);
    const std::uint32_t stall = watchdogStallTicks_.load(std::memory_order_acquire);
    if (ticks > 0ULL && stall < 5U) {
        return Hook0Health::ChainedOk;
    }
    return Hook0Health::Orphaned;
}

} // namespace tas
