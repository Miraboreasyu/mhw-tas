#include "tas_engine_internal.h"
#include <intrin.h>

namespace tas {
using namespace engine_detail;

namespace {

using FnRestoreArenaEquip_t = void(__fastcall*)(void* save, std::uint8_t flag);

// Exact 9-byte prologue at cUserData::restoreArenaEquip (0x14134FEE0, verified in text_1523.bin;
// chain-safe across multiple E9 detours on the same target):
//   48 89 4C 24 08  mov [rsp+8], rcx
//   53              push rbx
//   55              push rbp
//   41 55           push r13
constexpr std::uintptr_t kRvaFnRestoreArenaEquip = 0x134FEE0U;
constexpr std::uintptr_t kRvaStageInitStart      = 0x0253560U;
constexpr std::uintptr_t kRvaStageInitEnd        = 0x0255000U;
constexpr std::uintptr_t kRvaQuestResetStart     = 0x1B61380U;
constexpr std::uintptr_t kRvaQuestResetEnd       = 0x1B61550U;
constexpr std::uint8_t   kProlRestoreArenaEquip[9] = {
    0x48, 0x89, 0x4C, 0x24, 0x08, 0x53, 0x55, 0x41, 0x55
};

AtomicDetour                g_hkRestoreArenaEquip;
std::atomic<std::uintptr_t> g_hkRestoreExeBase{ 0U };
std::atomic<std::uintptr_t> g_hkRestoreExeEnd{ 0U };
std::atomic<bool>           g_persistStageInit{ false };
std::atomic<std::uint32_t>  g_stageInitSuppressCount{ 0U };

void __fastcall Detour_TasRestoreArenaEquip(void* save, std::uint8_t flag) noexcept {
    AtomicDetour::ScopedCall callGuard(g_hkRestoreArenaEquip);
    if (!g_hkRestoreArenaEquip.IsShuttingDown() &&
        flag == 0U &&
        g_persistStageInit.load(std::memory_order_acquire)) {
        const std::uintptr_t base = g_hkRestoreExeBase.load(std::memory_order_acquire);
        const std::uintptr_t end  = g_hkRestoreExeEnd.load(std::memory_order_acquire);
        const std::uintptr_t ret  = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
        const bool inStageInit  = (base != 0U) &&
                                  (ret >= base + kRvaStageInitStart) &&
                                  (ret <  base + kRvaStageInitEnd);
        const bool inQuestReset = (base != 0U) &&
                                  (ret >= base + kRvaQuestResetStart) &&
                                  (ret <  base + kRvaQuestResetEnd);
        const bool fromChainedMod = (base != 0U && end > base) && (ret < base || ret >= end);
        if (inStageInit || inQuestReset || fromChainedMod) {
            g_stageInitSuppressCount.fetch_add(1U, std::memory_order_relaxed);
            return;
        }
    }
    const auto orig = g_hkRestoreArenaEquip.Original<FnRestoreArenaEquip_t>();
    if (orig) orig(save, flag);
}

} // namespace

bool InstallScratchStagePersistHook(std::uintptr_t exeBase, std::uintptr_t exeEnd,
                                    bool* outChained,
                                    char* errBuf, std::size_t errCap) noexcept {
    if (outChained) *outChained = false;
    if (g_hkRestoreArenaEquip.IsInstalled()) {
        if (outChained) *outChained = g_hkRestoreArenaEquip.WasChained();
        return true;
    }
    if (!exeBase || exeEnd <= exeBase || (exeBase + kRvaFnRestoreArenaEquip + 16U) > exeEnd) {
        return false;
    }
    g_hkRestoreExeBase.store(exeBase, std::memory_order_release);
    g_hkRestoreExeEnd.store(exeEnd, std::memory_order_release);
    g_persistStageInit.store(false, std::memory_order_release);
    g_stageInitSuppressCount.store(0U, std::memory_order_release);
    const bool ok = g_hkRestoreArenaEquip.Install(
        exeBase + kRvaFnRestoreArenaEquip,
        kProlRestoreArenaEquip,
        sizeof(kProlRestoreArenaEquip),
        reinterpret_cast<const void*>(&Detour_TasRestoreArenaEquip),
        errBuf, errCap,
        /*allowChain=*/true);
    if (ok && outChained) {
        *outChained = g_hkRestoreArenaEquip.WasChained();
    }
    return ok;
}

void UninstallScratchStagePersistHook(std::uint32_t maxDrainMs) noexcept {
    g_persistStageInit.store(false, std::memory_order_release);
    if (g_hkRestoreArenaEquip.IsInstalled()) {
        (void)g_hkRestoreArenaEquip.Uninstall(maxDrainMs);
    }
    g_hkRestoreExeBase.store(0U, std::memory_order_release);
    g_hkRestoreExeEnd.store(0U, std::memory_order_release);
}

void SetScratchPersistStageInit(bool enable) noexcept {
    g_persistStageInit.store(enable, std::memory_order_release);
}

std::uint32_t GetScratchStageInitSuppressCount() noexcept {
    return g_stageInitSuppressCount.load(std::memory_order_relaxed);
}

void ResetScratchStageInitSuppressCount() noexcept {
    g_stageInitSuppressCount.store(0U, std::memory_order_relaxed);
}

bool TasEngine::SnapshotLiveRngProfile(TasRngProfile& outProfile) const noexcept {
    outProfile = TasRngProfile{};
    {
        std::lock_guard<std::mutex> lk(sweetspotMx_);
        outProfile.sweetspot = sweetspotCfg_;
    }
    if (!host_ || shuttingDown_.load(std::memory_order_acquire)) return true;

    if (host_->GetMasterSeed) {
        outProfile.hasMasterSeed = true;
        outProfile.masterSeed    = host_->GetMasterSeed();
    }

    try {
        // Two-pass probe of optional `mhw.thk` v1 service (NEVER holds stateMx_!)
        {
            MhwRngServiceGuard<MhwThkServiceApi> thk(host_, kMhwThkServiceName, kMhwThkApiVersion, kMhwThkServiceApiV1Size);
            if (thk && thk->GetConfigSnapshot) {
                char presetName[128]{};
                char presetSha[80]{};
                char disabledTags[512]{};
                std::size_t bodyNeed = 0U;
                std::size_t cmdsNeed = 0U;
                (void)thk->GetConfigSnapshot(presetName, sizeof(presetName),
                                             presetSha, sizeof(presetSha),
                                             disabledTags, sizeof(disabledTags),
                                             nullptr, 0U, &bodyNeed,
                                             nullptr, 0U, &cmdsNeed);
                outProfile.hasThk          = true;
                outProfile.thkPreset       = presetName;
                outProfile.thkSha256       = presetSha;
                outProfile.thkDisabledTags = disabledTags;

                constexpr std::size_t kMaxBodyCap = 8U * 1024U * 1024U;
                constexpr std::size_t kMaxCmdsCap = 1U * 1024U * 1024U;
                const bool wantBody = (bodyNeed > 1U && bodyNeed <= kMaxBodyCap);
                const bool wantCmds = (cmdsNeed > 1U && cmdsNeed <= kMaxCmdsCap);
                if (wantBody || wantCmds) {
                    std::string bodyBuf(wantBody ? bodyNeed : 0U, '\0');
                    std::string cmdsBuf(wantCmds ? cmdsNeed : 0U, '\0');
                    std::size_t bodyNeed2 = 0U;
                    std::size_t cmdsNeed2 = 0U;
                    const bool ok2 = thk->GetConfigSnapshot(
                        nullptr, 0U, nullptr, 0U, nullptr, 0U,
                        bodyBuf.empty() ? nullptr : &bodyBuf[0], bodyBuf.size(), &bodyNeed2,
                        cmdsBuf.empty() ? nullptr : &cmdsBuf[0], cmdsBuf.size(), &cmdsNeed2);
                    if (!ok2 &&
                        ((bodyNeed2 > bodyBuf.size() && bodyNeed2 <= kMaxBodyCap) ||
                         (cmdsNeed2 > cmdsBuf.size() && cmdsNeed2 <= kMaxCmdsCap))) {
                        if (bodyNeed2 > bodyBuf.size() && bodyNeed2 <= kMaxBodyCap) {
                            bodyBuf.assign(bodyNeed2, '\0');
                        }
                        if (cmdsNeed2 > cmdsBuf.size() && cmdsNeed2 <= kMaxCmdsCap) {
                            cmdsBuf.assign(cmdsNeed2, '\0');
                        }
                        (void)thk->GetConfigSnapshot(
                            nullptr, 0U, nullptr, 0U, nullptr, 0U,
                            bodyBuf.empty() ? nullptr : &bodyBuf[0], bodyBuf.size(), &bodyNeed2,
                            cmdsBuf.empty() ? nullptr : &cmdsBuf[0], cmdsBuf.size(), &cmdsNeed2);
                    }
                    if (!bodyBuf.empty()) {
                        outProfile.thkPresetBody = bodyBuf.c_str();
                    }
                    if (!cmdsBuf.empty()) {
                        outProfile.thkCustomCmdsJoined = cmdsBuf.c_str();
                    }
                }
            }
        }

        // Probe optional `mhw.crit` v1 service (NEVER holds stateMx_!)
        {
            MhwRngServiceGuard<MhwCritServiceApi> crit(host_, kMhwCritServiceName, kMhwCritApiVersion, kMhwCritServiceApiV1Size);
            if (crit && crit->GetConfigSnapshot) {
                char critMode[256]{};
                char critRate[64]{};
                if (crit->GetConfigSnapshot(critMode, sizeof(critMode), critRate, sizeof(critRate))) {
                    outProfile.hasCrit  = true;
                    outProfile.critMode = critMode;
                    outProfile.critRate = (critRate[0] != '\0') ? critRate : "auto";
                }
            }
        }
    } catch (...) {
        return false;
    }
    return true;
}

void TasEngine::SnapshotLiveRngProfileIntoMeta(bool isFrame0Latch) noexcept {
    try {
        TasRngProfile prof{};
        (void)SnapshotLiveRngProfile(prof);
        const std::string swspStr = FormatSweetspotModeSpec(prof.sweetspot);

        std::vector<std::string> customCmds;
        if (prof.hasThk && !prof.thkCustomCmdsJoined.empty()) {
            const std::string& src = prof.thkCustomCmdsJoined;
            std::size_t pos = 0U;
            while (pos < src.size()) {
                std::size_t nl = src.find('\n', pos);
                if (nl == std::string::npos) nl = src.size();
                std::size_t end = nl;
                while (end > pos && (src[end - 1U] == '\r' || src[end - 1U] == ' ' || src[end - 1U] == '\t')) {
                    --end;
                }
                while (pos < end && (src[pos] == ' ' || src[pos] == '\t')) {
                    ++pos;
                }
                if (end > pos) {
                    customCmds.emplace_back(src.data() + pos, end - pos);
                }
                pos = (nl < src.size()) ? (nl + 1U) : src.size();
            }
        }

        const std::size_t bodyBytes = prof.thkPresetBody.size();
        const std::size_t cmdCount  = customCmds.size();
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            if (prof.hasMasterSeed) {
                tapeMeta_.rngMasterSeed    = prof.masterSeed;
                tapeMeta_.hasRngMasterSeed = true;
            }
            if (prof.hasThk) {
                tapeMeta_.rngThkPreset       = prof.thkPreset;
                tapeMeta_.rngThkPresetSha256 = prof.thkSha256;
                tapeMeta_.rngThkDisabledTags = prof.thkDisabledTags;
                tapeMeta_.rngThkPresetBody   = prof.thkPresetBody;
                tapeMeta_.rngThkCustomCmds   = std::move(customCmds);
            } else {
                tapeMeta_.rngThkPreset.clear();
                tapeMeta_.rngThkPresetSha256.clear();
                tapeMeta_.rngThkDisabledTags.clear();
                tapeMeta_.rngThkPresetBody.clear();
                tapeMeta_.rngThkCustomCmds.clear();
            }
            if (prof.hasCrit) {
                tapeMeta_.rngCritMode = prof.critMode;
                tapeMeta_.rngCritRate = prof.critRate.empty() ? "auto" : prof.critRate;
            } else {
                tapeMeta_.rngCritMode.clear();
                tapeMeta_.rngCritRate = "auto";
            }
            tapeMeta_.rngSweetspotMode = swspStr;
        }
        rngProfileCapturedAtF0_ = isFrame0Latch;

        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Captured %s RNG profile: seed=0x%llX(has=%d) thk='%s'(body=%zuB,cmds=%zu,has=%d) crit='%s'(rate=%s,has=%d) sweetspot='%s'",
                       isFrame0Latch ? "F0" : "live",
                       static_cast<unsigned long long>(prof.masterSeed), prof.hasMasterSeed ? 1 : 0,
                       prof.thkPreset.c_str(), bodyBytes, cmdCount, prof.hasThk ? 1 : 0,
                       prof.critMode.c_str(), prof.critRate.c_str(), prof.hasCrit ? 1 : 0,
                       swspStr.c_str());
        }
    } catch (...) {
    }
}

void TasEngine::SaveUserRngProfileIfNeeded() noexcept {
    SetKernelAutoReseedSuppressed(true);
    if (hasSavedUserRngProfile_) return;
    (void)SnapshotLiveRngProfile(savedUserRngProfile_);
    hasSavedUserRngProfile_ = true;
    if (host_ && host_->Log) {
        const std::string swsp = FormatSweetspotModeSpec(savedUserRngProfile_.sweetspot);
        host_->Log(selfId_,
                   "[tas] Saved user RNG profile before playback: seed=0x%llX(has=%d) thk='%s'(has=%d) crit='%s'(rate=%s,has=%d) sweetspot='%s'",
                   static_cast<unsigned long long>(savedUserRngProfile_.masterSeed),
                   savedUserRngProfile_.hasMasterSeed ? 1 : 0,
                   savedUserRngProfile_.thkPreset.c_str(), savedUserRngProfile_.hasThk ? 1 : 0,
                   savedUserRngProfile_.critMode.c_str(), savedUserRngProfile_.critRate.c_str(),
                   savedUserRngProfile_.hasCrit ? 1 : 0, swsp.c_str());
    }
}

void TasEngine::ResetRngPluginsRuntimeOnMainThread() noexcept {
    ResetSweetspotStats();
    if (!shuttingDown_.load(std::memory_order_acquire) && host_ && host_->ExecuteCommand) {
        (void)host_->ExecuteCommand("thk reset");
        if (!shuttingDown_.load(std::memory_order_acquire)) {
            (void)host_->ExecuteCommand("crit reset");
        }
    }
}

bool TasEngine::ApplyRngMetaToLivePluginsOnMainThread(const TasTapeMeta& meta,
                                                      bool onlyFillDefaults,
                                                      bool emitChatWarnings,
                                                      std::string* outAppliedSummary) noexcept {
    if (outAppliedSummary) {
        try { outAppliedSummary->clear(); } catch (...) {}
    }

    TasRngProfile live{};
    if (onlyFillDefaults) {
        (void)SnapshotLiveRngProfile(live);
    }

    const bool metaHasSeed = meta.hasRngMasterSeed || (meta.rngMasterSeed != 0ULL);
    const bool applySeed   = (!onlyFillDefaults) && metaHasSeed;

    const bool metaHasThk = !meta.rngThkPreset.empty() || !meta.rngThkPresetBody.empty() ||
                            !meta.rngThkCustomCmds.empty();
    const bool liveThkIsDefault = !live.hasThk ||
                                  (live.thkPreset.empty() && live.thkCustomCmdsJoined.empty());
    const bool applyThk = (!onlyFillDefaults) || (metaHasThk && liveThkIsDefault);

    const std::string metaCritLow = sweetspot_detail::ToLowerAscii(meta.rngCritMode);
    const bool metaHasCrit = !metaCritLow.empty() && metaCritLow != "vanilla";
    const std::string liveCritLow = sweetspot_detail::ToLowerAscii(live.critMode);
    const bool liveCritIsDefault = !live.hasCrit || liveCritLow.empty() || liveCritLow == "vanilla";
    const bool applyCrit = (!onlyFillDefaults) || (metaHasCrit && liveCritIsDefault);

    const std::string metaSwLow = sweetspot_detail::ToLowerAscii(meta.rngSweetspotMode);
    const bool metaHasSw = !metaSwLow.empty() && metaSwLow != "vanilla";
    const bool liveSwIsDefault = (FormatSweetspotModeSpec(live.sweetspot) == "vanilla");
    const bool applySw = (!onlyFillDefaults) || (metaHasSw && liveSwIsDefault);

    if (onlyFillDefaults && !applyThk && !applyCrit && !applySw) {
        return false;
    }

    const bool allowChatWarn = emitChatWarnings;
    bool appliedAny = false;
    std::string summary;
    auto appendSummary = [&](const std::string& part) {
        try {
            if (!summary.empty()) summary += ", ";
            summary += part;
        } catch (...) {
        }
    };

    // 0. Apply tape MasterSeed FIRST (before `mhw.thk` / `mhw.crit` ApplyConfig because
    //    `SetMasterSeed(..., true)` resets the MIRA RNG epoch and notifies plugins).
    //    Skipped when `onlyFillDefaults == true` so pre-record fallback never clobbers the user's chosen seed.
    if (applySeed && host_ && !shuttingDown_.load(std::memory_order_acquire) &&
        HostSupportsSetMasterSeed(host_)) {
        const std::uint64_t prevSeed = host_->GetMasterSeed ? host_->GetMasterSeed() : 0ULL;
        host_->SetMasterSeed(meta.rngMasterSeed, /*resetEpoch=*/true);
        appliedAny = true;
        char seedBuf[40]{};
        std::snprintf(seedBuf, sizeof(seedBuf), "seed=0x%llX",
                      static_cast<unsigned long long>(meta.rngMasterSeed));
        appendSummary(seedBuf);
        if (host_->Log) {
            host_->Log(selfId_, "[tas] Applied tape MasterSeed: 0x%016llX (prev=0x%016llX)",
                       static_cast<unsigned long long>(meta.rngMasterSeed),
                       static_cast<unsigned long long>(prevSeed));
        }
    }

    // 1. Apply `mhw.thk` config (or fall back to `thk reset` if service unavailable & !onlyFillDefaults)
    if (applyThk) {
        bool appliedViaThkSvc = false;
        if (host_ && !shuttingDown_.load(std::memory_order_acquire)) {
            MhwRngServiceGuard<MhwThkServiceApi> thk(host_, kMhwThkServiceName, kMhwThkApiVersion, kMhwThkServiceApiV1Size);
            if (thk && thk->ApplyConfig) {
                appliedViaThkSvc = true;
                std::string cmdsJoined;
                try {
                    for (std::size_t i = 0U; i < meta.rngThkCustomCmds.size(); ++i) {
                        if (meta.rngThkCustomCmds[i].empty()) continue;
                        if (!cmdsJoined.empty()) cmdsJoined.push_back('\n');
                        cmdsJoined += meta.rngThkCustomCmds[i];
                    }
                } catch (...) {
                }
                const bool hasPreset = !meta.rngThkPreset.empty() || !meta.rngThkPresetBody.empty();
                const char* presetName   = meta.rngThkPreset.c_str();
                const char* presetBody   = meta.rngThkPresetBody.empty() ? nullptr : meta.rngThkPresetBody.c_str();
                const char* disabledTags = !meta.rngThkDisabledTags.empty()
                    ? meta.rngThkDisabledTags.c_str()
                    : (hasPreset ? nullptr : "");
                const char* customCmds   = cmdsJoined.empty() ? nullptr : cmdsJoined.c_str();
                char errBuf[256]{};
                const bool ok = thk->ApplyConfig(presetName, presetBody, disabledTags, customCmds, errBuf, sizeof(errBuf));
                if (!ok) {
                    if (host_->Log) {
                        host_->Log(selfId_, "[tas] WARNING: mhw.thk ApplyConfig('%s') failed: %s",
                                   presetName, errBuf);
                    }
                    if (allowChatWarn && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync("[tas] WARNING: Failed to apply tape THK config ('%s'): %s",
                                               presetName, errBuf);
                    }
                } else {
                    appliedAny = true;
                    appendSummary(std::string("thk=") + (meta.rngThkPreset.empty() ? "(off)" : meta.rngThkPreset));
                    if (meta.rngThkPresetBody.empty() && !meta.rngThkPreset.empty() &&
                        !meta.rngThkPresetSha256.empty() && thk->GetConfigSnapshot) {
                        char loadedSha[80]{};
                        (void)thk->GetConfigSnapshot(nullptr, 0U, loadedSha, sizeof(loadedSha),
                                                     nullptr, 0U, nullptr, 0U, nullptr, nullptr, 0U, nullptr);
                        const std::string expectLow = sweetspot_detail::ToLowerAscii(meta.rngThkPresetSha256);
                        const std::string actualLow = sweetspot_detail::ToLowerAscii(std::string(loadedSha));
                        if (!actualLow.empty() && actualLow != expectLow) {
                            if (host_->Log) {
                                host_->Log(selfId_,
                                           "[tas] WARNING: Disk THK preset '%s' SHA-256 mismatch (tape=%s disk=%s)",
                                           meta.rngThkPreset.c_str(), expectLow.c_str(), actualLow.c_str());
                            }
                            if (allowChatWarn && host_->ChatPrintfAsync) {
                                host_->ChatPrintfAsync(
                                    "[tas] WARNING: Disk THK preset '%s' SHA-256 mismatch (tape=%.12s.. disk=%.12s..) — replay may desync!",
                                    meta.rngThkPreset.c_str(), expectLow.c_str(), actualLow.c_str());
                            }
                        }
                    }
                }
            }
        }
        if (!onlyFillDefaults && !appliedViaThkSvc && !shuttingDown_.load(std::memory_order_acquire) &&
            host_ && host_->ExecuteCommand) {
            (void)host_->ExecuteCommand("thk reset");
        }
    }

    // 2. Apply `mhw.crit` config
    if (applyCrit) {
        bool appliedViaCritSvc = false;
        if (host_ && !shuttingDown_.load(std::memory_order_acquire)) {
            MhwRngServiceGuard<MhwCritServiceApi> crit(host_, kMhwCritServiceName, kMhwCritApiVersion, kMhwCritServiceApiV1Size);
            if (crit && crit->ApplyConfig) {
                appliedViaCritSvc = true;
                const char* modeStr = meta.rngCritMode.empty() ? "vanilla" : meta.rngCritMode.c_str();
                const char* rateStr = meta.rngCritRate.empty() ? "auto" : meta.rngCritRate.c_str();
                char errBuf[256]{};
                if (!crit->ApplyConfig(modeStr, rateStr, errBuf, sizeof(errBuf))) {
                    if (host_->Log) {
                        host_->Log(selfId_, "[tas] WARNING: mhw.crit ApplyConfig('%s', rate='%s') failed: %s",
                                   modeStr, rateStr, errBuf);
                    }
                    if (allowChatWarn && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync("[tas] WARNING: Failed to apply tape Crit config ('%s'): %s",
                                               modeStr, errBuf);
                    }
                } else {
                    appliedAny = true;
                    appendSummary(std::string("crit=") + modeStr + "(" + rateStr + ")");
                }
            }
        }
        if (!onlyFillDefaults && !appliedViaCritSvc && !shuttingDown_.load(std::memory_order_acquire) &&
            host_ && host_->ExecuteCommand) {
            (void)host_->ExecuteCommand("crit reset");
        }
    }

    // 3. Apply tape sweetspot mode (default `vanilla`) and reset cursor + stats
    if (applySw) {
        SweetspotConfig swspCfg{};
        std::string swspErr;
        const char* swspSpec = meta.rngSweetspotMode.empty() ? "vanilla" : meta.rngSweetspotMode.c_str();
        if (!ParseSweetspotModeSpec(swspSpec, swspCfg, &swspErr)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] WARNING: Invalid tape sweetspot_mode '%s' (%s); falling back to vanilla",
                           swspSpec, swspErr.c_str());
            }
            if (allowChatWarn && host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] WARNING: Invalid tape sweetspot_mode '%s'; using vanilla.", swspSpec);
            }
            swspCfg = SweetspotConfig{};
        }
        ApplySweetspotConfig(swspCfg, /*resetStats=*/true);
        appliedAny = true;
        appendSummary(std::string("sweetspot=") + FormatSweetspotModeSpec(swspCfg));
    }

    lastShmRngPollMs_ = 0ULL;
    shmDirty_.store(true, std::memory_order_release);
    if (outAppliedSummary) {
        try { *outAppliedSummary = summary; } catch (...) {}
    }
    return appliedAny;
}

void TasEngine::ApplyTapeRngFallbackBeforeRecordOnMainThread(const std::string& targetTapeName) noexcept {
    try {
        TasTapeMeta srcMeta{};
        bool haveSrc = false;

        {
            std::lock_guard<std::mutex> lk(stateMx_);
            if (targetTapeName.empty() || targetTapeName == tapeName_) {
                const std::string critLow = sweetspot_detail::ToLowerAscii(tapeMeta_.rngCritMode);
                const std::string swLow   = sweetspot_detail::ToLowerAscii(tapeMeta_.rngSweetspotMode);
                const bool hasAny = !tapeMeta_.rngThkPreset.empty() ||
                                    !tapeMeta_.rngThkPresetBody.empty() ||
                                    !tapeMeta_.rngThkCustomCmds.empty() ||
                                    (!critLow.empty() && critLow != "vanilla") ||
                                    (!swLow.empty() && swLow != "vanilla");
                if (hasAny) {
                    srcMeta = tapeMeta_;
                    haveSrc = true;
                }
            }
        }

        if (!haveSrc && !targetTapeName.empty() && !tasDir_.empty()) {
            const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, targetTapeName) + ".mtas";
            TasTapeMeta diskMeta{};
            std::vector<TasTapeMarker> diskMks;
            if (LoadTapeMtasHeaderOnly(mtasPath.c_str(), diskMeta, diskMks, nullptr)) {
                const std::string critLow = sweetspot_detail::ToLowerAscii(diskMeta.rngCritMode);
                const std::string swLow   = sweetspot_detail::ToLowerAscii(diskMeta.rngSweetspotMode);
                const bool hasAny = !diskMeta.rngThkPreset.empty() ||
                                    !diskMeta.rngThkPresetBody.empty() ||
                                    !diskMeta.rngThkCustomCmds.empty() ||
                                    (!critLow.empty() && critLow != "vanilla") ||
                                    (!swLow.empty() && swLow != "vanilla");
                if (hasAny) {
                    srcMeta = std::move(diskMeta);
                    haveSrc = true;
                }
            }
        }

        if (!haveSrc) return;

        std::string appliedSummary;
        if (ApplyRngMetaToLivePluginsOnMainThread(srcMeta, /*onlyFillDefaults=*/true,
                                                  /*emitChatWarnings=*/true, &appliedSummary)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Auto-applied saved [rng] before recording '%s': %s",
                           targetTapeName.c_str(), appliedSummary.c_str());
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] Auto-applied '%s' [rng] for recording: %s",
                                       targetTapeName.c_str(), appliedSummary.c_str());
            }
        }
    } catch (...) {
    }
}

bool TasEngine::ApplyTapeRngDirectOnMainThread(const std::string& tapeNameOrEmpty,
                                               std::string* outSummary,
                                               std::string* outErr) noexcept {
    try {
        TasTapeMeta srcMeta{};
        bool haveSrc = false;
        std::string resolvedName;

        const std::string reqClean = tapeNameOrEmpty.empty()
            ? std::string()
            : SanitizeTapeName(tapeNameOrEmpty.c_str());

        if (!reqClean.empty() && !tasDir_.empty()) {
            const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, reqClean) + ".mtas";
            std::vector<TasTapeMarker> mks;
            if (LoadTapeMtasHeaderOnly(mtasPath.c_str(), srcMeta, mks, nullptr)) {
                haveSrc      = true;
                resolvedName = reqClean;
            }
        }
        if (!haveSrc) {
            std::lock_guard<std::mutex> lk(stateMx_);
            if (reqClean.empty() || reqClean == tapeName_) {
                srcMeta      = tapeMeta_;
                resolvedName = tapeName_;
                haveSrc      = true;
            }
        }
        if (!haveSrc && !reqClean.empty()) {
            if (outErr) *outErr = "Tape '" + reqClean + ".mtas' not found";
            return false;
        }
        if (!haveSrc) {
            if (outErr) *outErr = "No tape loaded or specified";
            return false;
        }

        std::string summary;
        (void)ApplyRngMetaToLivePluginsOnMainThread(srcMeta, /*onlyFillDefaults=*/false,
                                                    /*emitChatWarnings=*/true, &summary);
        if (outSummary) {
            *outSummary = summary.empty() ? ("applied '" + resolvedName + "' [rng]") : summary;
        }
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Directly applied '%s' [rng] to live game: %s",
                       resolvedName.c_str(), summary.c_str());
        }
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync("[tas] Applied '%s' [rng] -> %s",
                                   resolvedName.c_str(),
                                   summary.empty() ? "done" : summary.c_str());
        }
        return true;
    } catch (...) {
        if (outErr) {
            try { *outErr = "Exception applying tape [rng]"; } catch (...) {}
        }
        return false;
    }
}

void TasEngine::ApplyTapeRngProfileOnMainThread(bool emitChatWarnings) noexcept {
    SaveUserRngProfileIfNeeded();

    TasTapeMeta meta{};
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        meta = tapeMeta_;
    }

    std::string summary;
    (void)ApplyRngMetaToLivePluginsOnMainThread(meta, /*onlyFillDefaults=*/false,
                                                emitChatWarnings, &summary);
    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] Applied tape RNG profile: %s (body=%zuB, cmds=%zu)",
                   summary.c_str(), meta.rngThkPresetBody.size(), meta.rngThkCustomCmds.size());
    }
}

void TasEngine::RestoreUserRngProfileIfSaved() noexcept {
    if (!hasSavedUserRngProfile_) return;
    TasRngProfile saved = std::move(savedUserRngProfile_);
    savedUserRngProfile_    = TasRngProfile{};
    hasSavedUserRngProfile_ = false;

    ApplySweetspotConfig(saved.sweetspot, /*resetStats=*/true);
    lastShmRngPollMs_ = 0ULL;
    shmDirty_.store(true, std::memory_order_release);

    if (host_) {
        if (saved.hasMasterSeed && HostSupportsSetMasterSeed(host_)) {
            host_->SetMasterSeed(saved.masterSeed, /*resetEpoch=*/true);
        }
        if (saved.hasThk) {
            MhwRngServiceGuard<MhwThkServiceApi> thk(host_, kMhwThkServiceName, kMhwThkApiVersion, kMhwThkServiceApiV1Size);
            if (thk && thk->ApplyConfig) {
                const char* bodyPtr = saved.thkPresetBody.empty() ? nullptr : saved.thkPresetBody.c_str();
                const char* cmdsPtr = saved.thkCustomCmdsJoined.empty() ? nullptr : saved.thkCustomCmdsJoined.c_str();
                char errBuf[256]{};
                if (!thk->ApplyConfig(saved.thkPreset.c_str(), bodyPtr,
                                      saved.thkDisabledTags.c_str(), cmdsPtr,
                                      errBuf, sizeof(errBuf)) && host_->Log) {
                    host_->Log(selfId_, "[tas] WARNING: Restoring user THK profile '%s' failed: %s",
                               saved.thkPreset.c_str(), errBuf);
                }
            }
        }
        if (saved.hasCrit) {
            MhwRngServiceGuard<MhwCritServiceApi> crit(host_, kMhwCritServiceName, kMhwCritApiVersion, kMhwCritServiceApiV1Size);
            if (crit && crit->ApplyConfig) {
                const char* modeStr = saved.critMode.empty() ? "vanilla" : saved.critMode.c_str();
                const char* rateStr = saved.critRate.empty() ? "auto" : saved.critRate.c_str();
                char errBuf[256]{};
                if (!crit->ApplyConfig(modeStr, rateStr, errBuf, sizeof(errBuf)) && host_->Log) {
                    host_->Log(selfId_, "[tas] WARNING: Restoring user Crit profile '%s' failed: %s",
                               modeStr, errBuf);
                }
            }
        }
        if (host_->Log) {
            host_->Log(selfId_,
                       "[tas] Restored user RNG profile: seed=0x%llX(has=%d) thk='%s'(has=%d) crit='%s'(rate=%s,has=%d) sweetspot='%s'",
                       static_cast<unsigned long long>(saved.masterSeed), saved.hasMasterSeed ? 1 : 0,
                       saved.thkPreset.c_str(), saved.hasThk ? 1 : 0,
                       saved.critMode.c_str(), saved.critRate.c_str(), saved.hasCrit ? 1 : 0,
                       FormatSweetspotModeSpec(saved.sweetspot).c_str());
        }
    }
}

void TasEngine::SaveUserShortcutPageIfNeeded() noexcept {
    if (hasSavedUserShortcutPage_) return;
    std::uint32_t pg = 0U;
    std::uint32_t arenaPg = 0U;
    bool hasArena = false;
    if (ReadShortcutPageSEH(exeBase_, exeEnd_, pg, &arenaPg, &hasArena)) {
        savedUserShortcutPage_         = pg;
        savedUserArenaShortcutPage_    = arenaPg;
        hasSavedUserShortcutPage_      = true;
        hasSavedUserArenaShortcutPage_ = hasArena;
    }
}

void TasEngine::RestoreUserShortcutPageIfSaved() noexcept {
    if (!hasSavedUserShortcutPage_) return;
    const std::uint32_t pg      = savedUserShortcutPage_;
    const std::uint32_t arenaPg = savedUserArenaShortcutPage_;
    const bool          hadArena = hasSavedUserArenaShortcutPage_;
    hasSavedUserShortcutPage_      = false;
    hasSavedUserArenaShortcutPage_ = false;
    if (WriteShortcutPageSEH(exeBase_, exeEnd_, pg, hadArena, arenaPg)) {
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Restored user shortcut_page -> %u (arena=%d:%u)",
                       pg, hadArena ? 1 : 0, arenaPg);
        }
    }
}

void TasEngine::SnapshotInitialUiStateIntoMeta() noexcept {
    std::uint32_t pg = 0U;
    const bool gotPg = ReadShortcutPageSEH(exeBase_, exeEnd_, pg);
    std::uint8_t dev = 0U;
    const bool gotDev = ReadKbActiveDeviceSEH(exeBase_, exeEnd_, dev);
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        tapeMeta_.shortcutPage        = gotPg ? static_cast<std::int32_t>(pg) : 0;
        tapeMeta_.initialActiveDevice = gotDev ? dev : 0U;
    }
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Captured F0 initial UI state: shortcut_page=%u(ok=%d) active_device=%u(ok=%d)",
                   pg, gotPg ? 1 : 0, static_cast<unsigned>(dev), gotDev ? 1 : 0);
    }
}

void TasEngine::ApplyTapeInitialUiState() noexcept {
    SaveUserShortcutPageIfNeeded();
    std::int32_t rawPage = 0;
    std::uint8_t targetDev = 0U;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        rawPage   = tapeMeta_.shortcutPage;
        targetDev = tapeMeta_.initialActiveDevice;
    }
    const std::uint32_t targetPage = (rawPage >= 0 && rawPage < 4) ? static_cast<std::uint32_t>(rawPage) : 0U;
    const std::uint32_t guiMode    = (targetDev != 0U) ? 2U : 0U;
    const bool okPg  = WriteShortcutPageSEH(exeBase_, exeEnd_, targetPage, true, targetPage);
    const bool okDev = WriteKbActiveDeviceSEH(exeBase_, exeEnd_, targetDev);
    const bool okGui = WriteGuiInputModeSEH(exeBase_, exeEnd_, guiMode);
    SuppressLiveMouseAndKbCamSEH(exeBase_, false);
    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] Applied tape initial UI state: shortcut_page=%u(ok=%d) active_device=%u(ok=%d) gui_mode=%u(ok=%d)",
                   targetPage, okPg ? 1 : 0, static_cast<unsigned>(targetDev), okDev ? 1 : 0,
                   guiMode, okGui ? 1 : 0);
    }
}

void TasEngine::SaveUserTurboSettingsIfNeeded(std::uintptr_t mhMain) noexcept {
    if (hasSavedTurboSettings_ || !IsUserPtr(mhMain)) return;
    std::uint64_t wallMs = 0ULL;
    std::uint32_t wallF  = 0U;
    std::uint8_t  fixFr  = 0U;
    float         fpsLim = 60.0f;
    std::uint32_t reqThr = 0U;
    std::uint8_t  pNext  = 0U;
    std::uint8_t  pIdle  = 0U;
    if (ReadMainTimingFieldsSEH(mhMain, wallMs, wallF, fixFr, fpsLim, reqThr, pNext, pIdle)) {
        savedFixedFrameRate_ = fixFr;
        savedFpsLimit_       = (fpsLim == 0.0f || (fpsLim > 1.0f && fpsLim < 10000.0f)) ? fpsLim : 60.0f;
    }
    (void)ReadSwapIntervalSEH(exeBase_, savedSwapInterval_);
    hasSavedTurboSettings_ = true;
}

void TasEngine::ApplyTurboState(std::uintptr_t mhMain, bool enable) noexcept {
    if (!IsUserPtr(mhMain)) return;
    if (enable) {
        // Snap FreeCam back to recorded camera for fast-forward while preserving sim-taint truth.
        ResetFreeCamTransientOnMainThread(/*clearSimTaint=*/false, /*emitCameraCut=*/true);
        SaveUserTurboSettingsIfNeeded(mhMain);
        // Disable VSync immediately for uncapped Present; +0x60=0 / +0x5C=1e6f are scoped
        // strictly around orig(mhMain) in OnMainUpdateTiming (#236/#237) so sMain::move/render
        // never see an exposed 1e6f cap!
        WriteRenderSwapIntervalSEH(exeBase_, 0U);
        turboActive_.store(true, std::memory_order_release);
    } else {
        if (hasSavedTurboSettings_) {
            WriteMainTurboRegsSEH(exeBase_, mhMain, savedFixedFrameRate_, savedFpsLimit_, savedSwapInterval_);
            if (!determinismActive_.load(std::memory_order_acquire)) {
                hasSavedTurboSettings_ = false;
            }
        }
        turboActive_.store(false, std::memory_order_release);
    }
}

void TasEngine::ApplyPauseRegisters(std::uintptr_t mhMain, bool freeze, std::int32_t stepCount) noexcept {
    if (!IsUserPtr(mhMain)) return;
    if (freeze) {
        WriteMainPauseRegsSEH(mhMain, 1U, 0U, 1U, stepCount);
        tasOwnsPause_ = true;
    } else {
        WriteMainPauseRegsSEH(mhMain, 0U, 0U, 0U, 0);
        tasOwnsPause_ = false;
    }
}

void TasEngine::RestoreAllEngineOverrides(std::uintptr_t mhMain) noexcept {
    // Keep `sMain+0x38` (`mWallMs`) strictly monotonic when leaving virtual clock after Turbo FF (#284/#285/#286),
    // preventing false unsigned timeouts in `cWorldExtraSavedataPc @ 0x14032EA30` & 45s lobby stalls.
    if (virtualClockAnchored_ && IsUserPtr(mhMain)) {
        (void)PreserveMonotonicWallClockSEH(mhMain);
    }
    // Kick Wwise worker once non-blockingly if Queue1 still has backlog on stop/restore.
    if (exeBase_ != 0U) {
        std::uint32_t q1Used = 0U;
        if (ReadWwiseQueue1UsageSEH(exeBase_ + addr::kRvaWwiseQueue1, q1Used) &&
            q1Used >= kWwiseQ1WakeThreshold) {
            TryWakeWwiseUpdateThread();
        }
    }
    wwiseQ1DropCount_.store(0ULL, std::memory_order_release);
    wwiseQ1MaxUsed_.store(0U, std::memory_order_release);
    wwiseWaitTicks_.store(0ULL, std::memory_order_release);
    wwiseWakeCount_.store(0ULL, std::memory_order_release);
    renderSkipCtrl_.ResetPreserveParity();
    renderSkipActive_.store(false, std::memory_order_release);
    lastNetMoveMs_ = 0ULL;
    ffMtCtrl_.Deactivate();
    ffMtCtrl_.ResetAutoSession();
    ffMtAutoTiming_.Clear();
    (void)SyncFfMtTripwireObserverOnMainThread(false);
    StopPadVibrationViaExeSEH(exeBase_, exeEnd_, true);
    ClearPreRestartInputBlockSEH(exeBase_, exeEnd_);
    if (IsUserPtr(mhMain)) {
        RestoreSingleThreadIfSaved(mhMain);
        ApplyTurboState(mhMain, false);
        hasSavedTurboSettings_ = false;
        ApplyPauseRegisters(mhMain, false, 0);
    } else {
        determinismActive_.store(false, std::memory_order_release);
        RestoreParallelContactsIfSaved(0U);
        // Unconditionally clear saved override flags even when mhMain == 0 (P1-3)
        hasSavedThreadNum_       = false;
        hasSavedActiveThreadNum_ = false;
        hasSavedTurboSettings_   = false;
        turboActive_.store(false, std::memory_order_release);
        tasOwnsPause_            = false;
    }
    RestoreJoinBlocksIfSaved();
    RestoreUserShortcutPageIfSaved();
    RestoreUserRngProfileIfSaved();
    RestoreRngModeIfSaved();
    RestoreTapeEquipOnMainThread("restore_overrides", !shuttingDown_.load(std::memory_order_acquire));
    targetFps_.store(configuredTargetFps_.load(std::memory_order_acquire), std::memory_order_release);
    SetKernelAutoReseedSuppressed(false);
    restartRecAutoReseedRolled_ = false;
    paused_.store(false, std::memory_order_release);
    pausedFromRecording_.store(false, std::memory_order_release);
    pausedFromPlaying_.store(false, std::memory_order_release);
    hasFfTarget_.store(false, std::memory_order_release);
    ffTargetFrame_.store(0U, std::memory_order_release);
    postRestartTurbo_        = false;
    postRestartHasFfTarget_  = false;
    postRestartSpliceAfter_  = false;
    postRestartFfTargetFrame_= 0xFFFFFFFFU;
    ClearHubWarmupContext();
    verify10TrialUsedTurbo_  = false;
    restartInProgress_.store(false, std::memory_order_release);
    pendingAutoPause_        = false;
    slowFactor_.store(1U, std::memory_order_release);
    slowCadenceTick_         = 0ULL;
    virtualClockAnchored_    = false;
    externalPauseWarned_.store(false, std::memory_order_release);
    warnedNativeChatOpen_    = false;
    // Bug A1 (#114): ALWAYS force AutoRec watchdog re-seed on the first IDLE tick after ANY
    // abort / stop / cancel / quest leave so a stale Hub `autoRecPrevInQuest_ = false` can NEVER
    // fire a phantom `QuestEnter -> WaitingControl` input lockout mid-quest or on Reward screens!
    if (!shuttingDown_.load(std::memory_order_acquire)) {
        ResetFreeCamTransientOnMainThread(/*clearSimTaint=*/true, /*emitCameraCut=*/true);
    }
    autoRecWatcherInit_      = false;
}

void TasEngine::SnapshotLiveEquipIntoMetaOnMainThread() noexcept {
    if (!embedEquipOnRecord_.load(std::memory_order_acquire) || exeBase_ == 0U) return;
    TasCustomEquip eq{};
    TasCustomItems it{};
    std::uint8_t hideBits[kTasHiddenItemBytes] = {};
    std::int32_t foodStats[8] = {};
    std::uint8_t gameOpts[kTasGameOptionsBytes] = {};
    const bool gotEq   = CaptureCurrentEquipFromGame(exeBase_, eq);
    const bool gotIt   = CaptureCurrentItemsFromGame(exeBase_, it);
    const bool gotHide = CaptureHiddenItemBitsFromGame(exeBase_, hideBits);
    const bool gotFood = CaptureCurrentFoodFromGame(exeBase_, foodStats);
    const bool gotOpts = CaptureGameOptionsFromGame(exeBase_, gameOpts);
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        if (gotEq) {
            tapeMeta_.hasEmbeddedEquip = true;
            tapeMeta_.embeddedEquip    = eq;
        }
        if (gotIt) {
            tapeMeta_.hasEmbeddedItems = true;
            tapeMeta_.embeddedItems    = it;
        }
        if (gotHide) {
            tapeMeta_.hasHiddenItemBits = true;
            std::memcpy(tapeMeta_.hiddenItemBits, hideBits, kTasHiddenItemBytes);
        }
        if (gotFood) {
            tapeMeta_.hasEmbeddedFood = true;
            std::memcpy(tapeMeta_.embeddedFood, foodStats, sizeof(foodStats));
        }
        if (gotOpts) {
            tapeMeta_.hasEmbeddedOptions = true;
            std::memcpy(tapeMeta_.embeddedOptions, gameOpts, kTasGameOptionsBytes);
        }
    }
    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] Embedded scratch loadout snapshot: equip=%d (wpType=%u wpId=%d) items=%d (pouch=%u ammo=%u flags=0x%X) hide=%d food=%d opts=%d[dash=%u,camD=%u,shth=%u,dir=%u,r12=%u]",
                   gotEq ? 1 : 0, gotEq ? eq.wpType : 0U, gotEq ? eq.wpId : -1,
                   gotIt ? 1 : 0, gotIt ? it.itemCount : 0U, gotIt ? it.ammoCount : 0U,
                   gotIt ? it.flags : 0U, gotHide ? 1 : 0, gotFood ? 1 : 0, gotOpts ? 1 : 0,
                   gotOpts ? static_cast<unsigned>(gameOpts[0x09U]) : 0U,
                   gotOpts ? static_cast<unsigned>(gameOpts[0x37U]) : 0U,
                   gotOpts ? static_cast<unsigned>(gameOpts[0x18U]) : 0U,
                   gotOpts ? static_cast<unsigned>(gameOpts[0x19U]) : 0U,
                   gotOpts ? static_cast<unsigned>(gameOpts[0x1FU]) : 0U);
    }
}

void TasEngine::ApplyTapeItemsEarlyOnMainThread() noexcept {
    if (earlyItemsAppliedThisLoad_ || !applyTapeEquip_.load(std::memory_order_acquire) ||
        !applyTapeItems_.load(std::memory_order_acquire) || exeBase_ == 0U) {
        return;
    }
    TasCustomItems it{};
    std::uint8_t hideBits[kTasHiddenItemBytes] = {};
    std::int32_t foodStats[8] = {};
    std::uint8_t gameOpts[kTasGameOptionsBytes] = {};
    bool hasIt   = false;
    bool hasHide = false;
    bool hasFood = false;
    bool hasOpts = false;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        hasIt = tapeMeta_.hasEmbeddedItems;
        if (hasIt) it = tapeMeta_.embeddedItems;
        hasHide = tapeMeta_.hasHiddenItemBits;
        if (hasHide) std::memcpy(hideBits, tapeMeta_.hiddenItemBits, kTasHiddenItemBytes);
        hasFood = tapeMeta_.hasEmbeddedFood;
        if (hasFood) std::memcpy(foodStats, tapeMeta_.embeddedFood, sizeof(foodStats));
        hasOpts = tapeMeta_.hasEmbeddedOptions;
        if (hasOpts) std::memcpy(gameOpts, tapeMeta_.embeddedOptions, kTasGameOptionsBytes);
    }
    if (!hasIt && !hasHide && !hasFood && !hasOpts) return;

    const bool okItems = (hasIt || hasHide)
        ? ApplyItemsOnlyToSaveEarly(exeBase_, hasIt ? &it : nullptr, hasHide ? hideBits : nullptr, tasScratchBackup_)
        : false;
    const bool okFood = hasFood
        ? ApplyFoodStatsToGame(exeBase_, foodStats, tasScratchBackup_)
        : false;
    const bool okOpts = hasOpts
        ? ApplyGameOptionsToGame(exeBase_, gameOpts, tasScratchBackup_)
        : false;
    if (okItems || okFood || okOpts) {
        earlyItemsAppliedThisLoad_ = true;
        tasScratchEquipActive_     = true;
        tasScratchRestorePending_  = false;
        tasScratchSaveFlagSeen_    = IsScratchEquipFlagActive(exeBase_);
        tasScratchWorldLeaveSeq_   = worldLeaveEvents_.load(std::memory_order_acquire);
    }
    if (host_ && host_->Log) {
        std::uint32_t dispDbg = 0U;
        (void)ReadNativeLoadingDispStateSEH(exeBase_, exeEnd_, dispDbg);
        host_->Log(selfId_,
                   "[tas] Early pre-HUD items/bar/hide/food/opts apply (ok=%d disp=%u items=%d(pouch=%u,ammo=%u,bar0=%u) hide=%d food=%d(ok=%d,%d/%d/%d) opts=%d(ok=%d))",
                   (okItems || okFood || okOpts) ? 1 : 0, dispDbg, hasIt ? 1 : 0,
                   hasIt ? it.itemCount : 0U, hasIt ? it.ammoCount : 0U,
                   hasIt ? it.itemBarOrder[0] : 0U,
                   hasHide ? 1 : 0, hasFood ? 1 : 0, okFood ? 1 : 0,
                   hasFood ? foodStats[0] : -1, hasFood ? foodStats[1] : -1, hasFood ? foodStats[2] : -1,
                   hasOpts ? 1 : 0, okOpts ? 1 : 0);
    }
}

bool TasEngine::ApplyTapeEquipBeforeDepartOnMainThread(bool isInHub) noexcept {
    if (!applyTapeEquip_.load(std::memory_order_acquire) || exeBase_ == 0U) return false;

    TasCustomEquip eq{};
    TasCustomItems it{};
    std::uint8_t hideBits[kTasHiddenItemBytes] = {};
    std::int32_t foodStats[8] = {};
    std::uint8_t gameOpts[kTasGameOptionsBytes] = {};
    bool hasEq   = false;
    bool hasIt   = false;
    bool hasHide = false;
    bool hasFood = false;
    bool hasOpts = false;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        hasEq = tapeMeta_.hasEmbeddedEquip;
        if (hasEq) eq = tapeMeta_.embeddedEquip;
        hasIt = tapeMeta_.hasEmbeddedItems;
        if (hasIt) it = tapeMeta_.embeddedItems;
        hasHide = tapeMeta_.hasHiddenItemBits;
        if (hasHide) std::memcpy(hideBits, tapeMeta_.hiddenItemBits, kTasHiddenItemBytes);
        hasFood = tapeMeta_.hasEmbeddedFood;
        if (hasFood) std::memcpy(foodStats, tapeMeta_.embeddedFood, sizeof(foodStats));
        hasOpts = tapeMeta_.hasEmbeddedOptions;
        if (hasOpts) std::memcpy(gameOpts, tapeMeta_.embeddedOptions, kTasGameOptionsBytes);
    }
    if (!hasEq && !hasIt && !hasHide && !hasFood && !hasOpts) return false;

    const std::uintptr_t mainPl = FindMainPlayerSEH(exeBase_, exeEnd_);
    bool needReload = false;
    if (hasEq && mainPl != 0U) {
        if (isInHub) {
            // Hub->Quest carries the Hub uPlayer/uWeaponMain directly into the quest, so
            // reload visuals & weapon in the Hub BEFORE departing (and wait for settle).
            needReload = true;
        } else {
            TasSharpnessDiag sd{};
            if (ReadLiveWeaponSharpnessDiag(exeBase_, mainPl, sd)) {
                needReload = (sd.wpType != eq.wpType || sd.wpId != eq.wpId);
            }
        }
    }

    TasScratchApplyOptions opts{};
    opts.applyLayered     = applyTapeLayered_.load(std::memory_order_acquire);
    opts.applyItems       = applyTapeItems_.load(std::memory_order_acquire);
    opts.preserveMantleCd = true;
    opts.reloadVisuals    = needReload;

    bool ok = false;
    if (hasEq) {
        ok = ApplyScratchLoadoutToGame(
            exeBase_, needReload ? mainPl : 0U, eq,
            hasIt ? &it : nullptr, hasHide ? hideBits : nullptr, opts, tasScratchBackup_);
    } else if (opts.applyItems && (hasIt || hasHide)) {
        ok = ApplyItemsOnlyToSaveEarly(exeBase_, hasIt ? &it : nullptr, hasHide ? hideBits : nullptr, tasScratchBackup_);
    }
    const bool okFood = (hasFood && opts.applyItems)
        ? ApplyFoodStatsToGame(exeBase_, foodStats, tasScratchBackup_)
        : false;
    const bool okOpts = hasOpts
        ? ApplyGameOptionsToGame(exeBase_, gameOpts, tasScratchBackup_)
        : false;

    if (ok || okFood || okOpts) {
        earlyEquipAppliedThisLoad_ = hasEq;
        earlyItemsAppliedThisLoad_ = true;
        earlyEquipReapplyCount_    = hasEq ? 1U : 0U;
        tasScratchEquipActive_     = true;
        tasScratchRestorePending_  = false;
        if (ok && hasEq) {
            tasScratchSaveFlagSeen_ = IsScratchEquipFlagActive(exeBase_);
            ResetScratchStageInitSuppressCount();
            SetScratchPersistStageInit(true);
            if (isInHub && needReload) {
                embeddedHubSettlePending_ = true;
                embeddedHubSettleStartMs_ = ::GetTickCount64();
            }
        }
        tasScratchWorldLeaveSeq_ = worldLeaveEvents_.load(std::memory_order_acquire);
    }
    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] Pre-depart embedded loadout applied (hub=%d rel=%d ok=%d wp=%u:%d items=%d(pouch=%u,bar0=%u) hide=%d food=%d(ok=%d,%d/%d/%d) opts=%d(ok=%d,dash=%u,camD=%u,shth=%u,dir=%u,r12=%u))",
                   isInHub ? 1 : 0, needReload ? 1 : 0, (ok || okFood || okOpts) ? 1 : 0, eq.wpType, eq.wpId,
                   (hasIt && opts.applyItems) ? 1 : 0, hasIt ? it.itemCount : 0U,
                   hasIt ? it.itemBarOrder[0] : 0U, hasHide ? 1 : 0,
                   hasFood ? 1 : 0, okFood ? 1 : 0,
                   hasFood ? foodStats[0] : -1, hasFood ? foodStats[1] : -1, hasFood ? foodStats[2] : -1,
                   hasOpts ? 1 : 0, okOpts ? 1 : 0,
                   hasOpts ? static_cast<unsigned>(gameOpts[0x09U]) : 0U,
                   hasOpts ? static_cast<unsigned>(gameOpts[0x37U]) : 0U,
                   hasOpts ? static_cast<unsigned>(gameOpts[0x18U]) : 0U,
                   hasOpts ? static_cast<unsigned>(gameOpts[0x19U]) : 0U,
                   hasOpts ? static_cast<unsigned>(gameOpts[0x1FU]) : 0U);
    }
    return ok || okFood || okOpts;
}

bool TasEngine::PollEmbeddedHubSettleOnMainThread(std::uintptr_t curPl, std::uint64_t nowMs) noexcept {
    if (!embeddedHubSettlePending_) return true;
    TasCustomEquip eq{};
    bool hasEq = false;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        hasEq = tapeMeta_.hasEmbeddedEquip;
        if (hasEq) eq = tapeMeta_.embeddedEquip;
    }
    const std::uint64_t elapsedMs = (nowMs >= embeddedHubSettleStartMs_) ? (nowMs - embeddedHubSettleStartMs_) : 0ULL;
    TasSharpnessDiag sd{};
    const bool gotDiag = (curPl != 0U) && ReadLiveWeaponSharpnessDiag(exeBase_, curPl, sd);
    const bool wpReady = !hasEq || (gotDiag && sd.wpType == eq.wpType && sd.wpId == eq.wpId);
    // Wait until uWeaponMain matches the tape weapon AND at least 300ms have elapsed so
    // async armor/weapon model streaming finishes in Hub before RequestRestart.
    const bool settled = (wpReady && elapsedMs >= 300ULL) || (elapsedMs >= 1800ULL);
    if (!settled) return false;

    embeddedHubSettlePending_ = false;
    embeddedHubSettleStartMs_ = 0ULL;
    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] Hub embedded loadout settled (%llums, wp=%u:%d sharp=%d/%d, ready=%d) -> departing Q%u...",
                   static_cast<unsigned long long>(elapsedMs),
                   sd.wpType, sd.wpId, sd.curSharp, sd.maxSharp, wpReady ? 1 : 0, restartQuestId_);
    }
    return true;
}

void TasEngine::EnsureTapeEquipEarlyOnMainThread(std::uintptr_t curPl,
                                                 bool isLoading,
                                                 bool inQuest,
                                                 std::uint32_t questId) noexcept {
    if (!applyTapeEquip_.load(std::memory_order_acquire) || exeBase_ == 0U) return;

    TasCustomEquip eq{};
    TasCustomItems it{};
    std::uint8_t hideBits[kTasHiddenItemBytes] = {};
    std::int32_t foodStats[8] = {};
    std::uint8_t gameOpts[kTasGameOptionsBytes] = {};
    bool hasEq   = false;
    bool hasIt   = false;
    bool hasHide = false;
    bool hasFood = false;
    bool hasOpts = false;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        hasEq = tapeMeta_.hasEmbeddedEquip;
        if (hasEq) eq = tapeMeta_.embeddedEquip;
        hasIt = tapeMeta_.hasEmbeddedItems;
        if (hasIt) it = tapeMeta_.embeddedItems;
        hasHide = tapeMeta_.hasHiddenItemBits;
        if (hasHide) std::memcpy(hideBits, tapeMeta_.hiddenItemBits, kTasHiddenItemBytes);
        hasFood = tapeMeta_.hasEmbeddedFood;
        if (hasFood) std::memcpy(foodStats, tapeMeta_.embeddedFood, sizeof(foodStats));
        hasOpts = tapeMeta_.hasEmbeddedOptions;
        if (hasOpts) std::memcpy(gameOpts, tapeMeta_.embeddedOptions, kTasGameOptionsBytes);
    }

    // Legacy/items-only tape without [equip]: use save-only items/hide/food/opts helper once.
    if (!hasEq) {
        if (!earlyItemsAppliedThisLoad_) {
            ApplyTapeItemsEarlyOnMainThread();
        }
        return;
    }

    const bool flagActive = IsScratchEquipFlagActive(exeBase_);
    const bool needApply = (!earlyEquipAppliedThisLoad_) || (!flagActive);
    const bool weaponMismatch = false;

    if (!needApply || earlyEquipReapplyCount_ >= 4U) return;

    TasScratchApplyOptions opts{};
    opts.applyLayered     = applyTapeLayered_.load(std::memory_order_acquire);
    opts.applyItems       = applyTapeItems_.load(std::memory_order_acquire);
    opts.preserveMantleCd = true;
    // Save-only while curPl==0 so uPlayer & uWeaponMain construct 100% natively from save+0x9DCC8!
    // Only reload visuals if curPl already exists in the target quest (still ~500ms before Frame 0).
    opts.reloadVisuals    = (curPl != 0U && inQuest && questId == restartQuestId_);

    const bool ok = ApplyScratchLoadoutToGame(
        exeBase_, opts.reloadVisuals ? curPl : 0U, eq,
        hasIt ? &it : nullptr, hasHide ? hideBits : nullptr, opts, tasScratchBackup_);
    const bool okFood = (hasFood && opts.applyItems)
        ? ApplyFoodStatsToGame(exeBase_, foodStats, tasScratchBackup_)
        : false;
    const bool okOpts = hasOpts
        ? ApplyGameOptionsToGame(exeBase_, gameOpts, tasScratchBackup_)
        : false;

    if (ok || okFood || okOpts) {
        earlyEquipAppliedThisLoad_ = true;
        earlyItemsAppliedThisLoad_ = true;
        ++earlyEquipReapplyCount_;
        tasScratchEquipActive_     = true;
        tasScratchRestorePending_  = false;
        if (ok) {
            tasScratchSaveFlagSeen_ = IsScratchEquipFlagActive(exeBase_);
            // Arm stage-init persistence so aArea::stageInit (0x1402540D9) does not wipe
            // save+0x2691A0 right before native uPlayer/uWeaponMain spawn!
            SetScratchPersistStageInit(true);
        }
        tasScratchWorldLeaveSeq_   = worldLeaveEvents_.load(std::memory_order_acquire);
    }
    if (host_ && host_->Log) {
        std::uint32_t dispDbg = 0U;
        (void)ReadNativeLoadingDispStateSEH(exeBase_, exeEnd_, dispDbg);
        host_->Log(selfId_,
                   "[tas] Early pre-F0 embedded loadout apply (#%u disp=%u load=%d inQ=%d pl=%d reload=%d mm=%d ok=%d wp=%u:%d items=%d(bar0=%u) hide=%d food=%d(ok=%d,%d/%d/%d))",
                   earlyEquipReapplyCount_, dispDbg, isLoading ? 1 : 0, inQuest ? 1 : 0,
                   curPl != 0U ? 1 : 0, opts.reloadVisuals ? 1 : 0, weaponMismatch ? 1 : 0,
                   ok ? 1 : 0, eq.wpType, eq.wpId,
                   (hasIt && opts.applyItems) ? 1 : 0, hasIt ? it.itemBarOrder[0] : 0U,
                   hasHide ? 1 : 0, hasFood ? 1 : 0, okFood ? 1 : 0,
                   hasFood ? foodStats[0] : -1, hasFood ? foodStats[1] : -1, hasFood ? foodStats[2] : -1);
    }
}

void TasEngine::ApplyTapeEquipOnMainThread(bool keepPersistForWarmup) noexcept {
    // Disarm stage-init/reset persistence once real PLAY/PAUSE/VERIFY reaches Frame 0 so
    // quest exit/abandon restores the player's real loadout natively. Keep armed across
    // Hub warm-up's immediate QuickReset hop into PLAY.
    if (!keepPersistForWarmup) {
        SetScratchPersistStageInit(false);
    }
    if (!applyTapeEquip_.load(std::memory_order_acquire) || exeBase_ == 0U) return;
    TasCustomEquip eq{};
    TasCustomItems it{};
    std::uint8_t hideBits[kTasHiddenItemBytes] = {};
    std::int32_t foodStats[8] = {};
    std::uint8_t gameOpts[kTasGameOptionsBytes] = {};
    bool hasEq   = false;
    bool hasIt   = false;
    bool hasHide = false;
    bool hasFood = false;
    bool hasOpts = false;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        hasEq = tapeMeta_.hasEmbeddedEquip;
        if (hasEq) eq = tapeMeta_.embeddedEquip;
        hasIt = tapeMeta_.hasEmbeddedItems;
        if (hasIt) it = tapeMeta_.embeddedItems;
        hasHide = tapeMeta_.hasHiddenItemBits;
        if (hasHide) std::memcpy(hideBits, tapeMeta_.hiddenItemBits, kTasHiddenItemBytes);
        hasFood = tapeMeta_.hasEmbeddedFood;
        if (hasFood) std::memcpy(foodStats, tapeMeta_.embeddedFood, sizeof(foodStats));
        hasOpts = tapeMeta_.hasEmbeddedOptions;
        if (hasOpts) std::memcpy(gameOpts, tapeMeta_.embeddedOptions, kTasGameOptionsBytes);
    }
    if (!hasEq && !hasIt && !hasHide && !hasFood && !hasOpts) return;

    const std::uintptr_t mainPl = FindMainPlayerSEH(exeBase_, exeEnd_);
    const bool alreadyApplied = hasEq && earlyEquipAppliedThisLoad_ && IsScratchEquipFlagActive(exeBase_);
    bool ok = alreadyApplied;
    bool fallbackF0Reload = false;

    // Never invoke reloadPlayerVisuals() on Frame 0 if pre-F0 loading already applied the scratch
    // loadout: an async reload on Frame 0 blocks F0 item use and disturbs F4 root motion!
    if (!alreadyApplied) {
        TasScratchApplyOptions opts{};
        opts.applyLayered     = applyTapeLayered_.load(std::memory_order_acquire);
        opts.applyItems       = applyTapeItems_.load(std::memory_order_acquire) && !earlyItemsAppliedThisLoad_;
        opts.preserveMantleCd = true;
        opts.reloadVisuals    = true;
        if (hasEq) {
            ok = ApplyScratchLoadoutToGame(
                exeBase_, mainPl, eq, hasIt ? &it : nullptr, hasHide ? hideBits : nullptr, opts, tasScratchBackup_);
            fallbackF0Reload = true;
        } else if (opts.applyItems && (hasIt || hasHide)) {
            ok = ApplyItemsOnlyToSaveEarly(exeBase_, hasIt ? &it : nullptr, hasHide ? hideBits : nullptr, tasScratchBackup_);
        }
        bool okFood = false;
        if (hasFood && !earlyItemsAppliedThisLoad_) {
            okFood = ApplyFoodStatsToGame(exeBase_, foodStats, tasScratchBackup_);
        }
        bool okOpts = false;
        if (hasOpts && !tasScratchBackup_.gameOptionsTouched) {
            okOpts = ApplyGameOptionsToGame(exeBase_, gameOpts, tasScratchBackup_);
        }
        if (ok || okFood || okOpts) {
            tasScratchEquipActive_   = true;
            if (ok && hasEq) tasScratchSaveFlagSeen_ = IsScratchEquipFlagActive(exeBase_);
            tasScratchWorldLeaveSeq_ = worldLeaveEvents_.load(std::memory_order_acquire);
        }
    } else if (hasOpts && !tasScratchBackup_.gameOptionsTouched) {
        if (ApplyGameOptionsToGame(exeBase_, gameOpts, tasScratchBackup_)) {
            tasScratchEquipActive_   = true;
            tasScratchWorldLeaveSeq_ = worldLeaveEvents_.load(std::memory_order_acquire);
        }
    }

    // Always refresh the post-entry world-leave watermark on Frame 0 (even when pre-depart
    // already applied the loadout!) so PollScratchEquipExitOnMainThread() does NOT mistake the
    // Hub->Quest / QuickReset departure event for a post-F0 quest exit and restore on Frame 0!
    if (alreadyApplied || ok) {
        tasScratchEquipActive_   = true;
        tasScratchRestorePending_= false;
        if (hasEq) tasScratchSaveFlagSeen_ = IsScratchEquipFlagActive(exeBase_);
        tasScratchWorldLeaveSeq_ = worldLeaveEvents_.load(std::memory_order_acquire);
    }

    TasItemBarCursorDiag curDiag{};
    bool okCur = false;
    if (hasIt && applyTapeItems_.load(std::memory_order_acquire)) {
        okCur = ResetHudItemBarCursorToFirst(exeBase_, it.itemBarOrder[0], &curDiag);
    }
    if (host_ && host_->Log) {
        std::uint8_t liveHide[kTasHiddenItemBytes] = {};
        const bool gotLiveHide = CaptureHiddenItemBitsFromGame(exeBase_, liveHide);
        auto bitOf = [&](int id) -> int {
            return gotLiveHide ? ((liveHide[id >> 3] >> (id & 7)) & 1) : -1;
        };
        TasSharpnessDiag sd{};
        (void)ReadLiveWeaponSharpnessDiag(exeBase_, mainPl, sd);
        TasRadialGestureDiag rg{};
        (void)ReadLiveRadialGestureDiag(exeBase_, rg);
        std::uint8_t liveOpts[kTasGameOptionsBytes] = {};
        const bool gotLiveOpts = CaptureGameOptionsFromGame(exeBase_, liveOpts);
        std::int32_t liveFood[8] = {};
        const bool gotLiveFood = CaptureCurrentFoodFromGame(exeBase_, liveFood);
        host_->Log(selfId_,
                   "[tas] Frame-0 embedded loadout (ok=%d pre=%u sup=%u f0Rel=%d wpType=%u wpId=%d sharp=%d[wp=%u:%d,tbl=%d,tier=%d,handi=%d,max=%d,own=%u] layered=%d items=%d(cur=%d->%d(ok=%d,cnt=%u,tgt=%u,s0=%u:%u,s1=%u:%u),pouch=%u,ammo=%u) hide=%d[114=%d,115=%d,116=%d,117=%d,1004=%d] food=%d[%d/%d/%d:%d,%d,%d] opts=%d[dash=%u,camD=%u,shth=%u,dir=%u,r12=%u] rad[w0=%u:%u w1=%u:%u,%u:%u,%u:%u pad=%u pc=%u pcOpt=%u igni=%u g49=%u/%u g1=%u p0=%u i3bc=%u])",
                   ok ? 1 : 0, earlyEquipReapplyCount_, GetScratchStageInitSuppressCount(), fallbackF0Reload ? 1 : 0,
                   eq.wpType, eq.wpId, sd.curSharp,
                   sd.wpType, sd.wpId, sd.sharpTableId, sd.sharpTier, sd.handiLv, sd.maxSharp, static_cast<unsigned>(sd.ownerMatch),
                   applyTapeLayered_.load(std::memory_order_acquire) ? 1 : 0,
                   (hasIt && applyTapeItems_.load(std::memory_order_acquire)) ? 1 : 0,
                   curDiag.prevCur, curDiag.newCur, okCur ? 1 : 0,
                   curDiag.count, curDiag.targetItemId,
                   curDiag.slot0Type, curDiag.slot0Id, curDiag.slot1Type, curDiag.slot1Id,
                   hasIt ? it.itemCount : 0U, hasIt ? it.ammoCount : 0U,
                   hasHide ? 1 : 0, bitOf(114), bitOf(115), bitOf(116), bitOf(117), bitOf(1004),
                   hasFood ? 1 : 0,
                   gotLiveFood ? liveFood[0] : -1, gotLiveFood ? liveFood[1] : -1, gotLiveFood ? liveFood[2] : -1,
                   gotLiveFood ? liveFood[5] : -1, gotLiveFood ? liveFood[6] : -1, gotLiveFood ? liveFood[7] : -1,
                   hasOpts ? 1 : 0,
                   gotLiveOpts ? static_cast<unsigned>(liveOpts[0x09U]) : 99U,
                   gotLiveOpts ? static_cast<unsigned>(liveOpts[0x37U]) : 99U,
                   gotLiveOpts ? static_cast<unsigned>(liveOpts[0x18U]) : 99U,
                   gotLiveOpts ? static_cast<unsigned>(liveOpts[0x19U]) : 99U,
                   gotLiveOpts ? static_cast<unsigned>(liveOpts[0x1FU]) : 99U,
                   rg.w0s0Type, rg.w0s0Id, rg.w1s0Type, rg.w1s0Id, rg.w1s1Type, rg.w1s1Id, rg.w1s2Type, rg.w1s2Id,
                   rg.padWheel, rg.pcWheel, static_cast<unsigned>(rg.pcBarType), static_cast<unsigned>(rg.igniBit),
                   static_cast<unsigned>(rg.g49Unl), static_cast<unsigned>(rg.g49Use),
                   static_cast<unsigned>(rg.g1Use), static_cast<unsigned>(rg.p0Use), rg.item3bcCnt);
    }
}

void TasEngine::RestoreTapeEquipOnMainThread(const char* reasonTag, bool allowVisualReload) noexcept {
    SetScratchPersistStageInit(false);
    if (!tasScratchEquipActive_ && !tasScratchRestorePending_ && !HasAnyScratchBackup(tasScratchBackup_)) return;
    const std::uintptr_t mainPl = (allowVisualReload && exeBase_ != 0U)
        ? FindMainPlayerSEH(exeBase_, exeEnd_)
        : 0U;
    const bool ok = (exeBase_ != 0U)
        ? RestoreScratchLoadoutOnGame(exeBase_, mainPl, tasScratchBackup_)
        : false;
    if (ok) {
        tasScratchEquipActive_     = false;
        tasScratchSaveFlagSeen_    = false;
        tasScratchRestorePending_  = false;
        earlyItemsAppliedThisLoad_ = false;
        earlyEquipAppliedThisLoad_ = false;
        earlyEquipReapplyCount_    = 0U;
        embeddedHubSettlePending_  = false;
        embeddedHubSettleStartMs_  = 0ULL;
        tasScratchBackup_          = TasScratchBackup{};
    } else {
        // Retain tasScratchBackup_ so a later main-thread tick can retry safely once save/world settles.
        tasScratchEquipActive_     = true;
        tasScratchRestorePending_  = true;
        embeddedHubSettlePending_  = false;
        embeddedHubSettleStartMs_  = 0ULL;
    }
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Restored player loadout after scratch (%s, ok=%d%s)",
                   reasonTag ? reasonTag : "exit", ok ? 1 : 0,
                   ok ? "" : "; retaining backup for retry");
    }
}

void TasEngine::PollScratchEquipExitOnMainThread() noexcept {
    const bool anyActive = tasScratchEquipActive_ || tasScratchRestorePending_ ||
                           HasAnyScratchBackup(tasScratchBackup_);
    if (!anyActive || exeBase_ == 0U) return;
    // If a prior restore failed transiently (e.g., mid-load/transition), retry as soon as no restart is active.
    if (tasScratchRestorePending_) {
        if (GetRestartStage() == RestartStage::None) {
            RestoreTapeEquipOnMainThread("retry");
        }
        return;
    }
    // Do not tear down backup while a restart/quest load is in flight: stage-init
    // FUN_14134FEE0(save, 0) may clear save+0x2691A0 mid-load and EnsureTapeEquipEarlyOnMainThread
    // will immediately re-apply before uPlayer spawns.
    if (GetRestartStage() != RestartStage::None) return;
    // Wait until ApplyScratchLoadoutToGame has actually set save+0x2691A0=1;
    // during pre-HUD early item/food/options apply the flag is legitimately still 0.
    const bool flagNow = IsScratchEquipFlagActive(exeBase_);
    if (flagNow) {
        tasScratchSaveFlagSeen_ = true;
    }
    const std::uint64_t leaveSeq = worldLeaveEvents_.load(std::memory_order_acquire);
    const bool flagCleared = tasScratchSaveFlagSeen_ && !flagNow;
    if (leaveSeq != tasScratchWorldLeaveSeq_ || flagCleared) {
        if (flagCleared) {
            // Native FUN_14134FEE0(save, 0) already restored gear & pouches;
            // put back radial wheels, hidden-item bits, food, options (and layered/pigments if touched).
            const bool ok = RestoreScratchOverridesOnlyOnGame(exeBase_, tasScratchBackup_);
            if (ok) {
                tasScratchEquipActive_     = false;
                tasScratchSaveFlagSeen_    = false;
                tasScratchRestorePending_  = false;
                earlyItemsAppliedThisLoad_ = false;
                earlyEquipAppliedThisLoad_ = false;
                earlyEquipReapplyCount_    = 0U;
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] Native quest-exit cleared scratch flag; restored overrides.");
                }
            } else {
                tasScratchRestorePending_ = true;
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] Native quest-exit override restore deferred; retaining backup for retry.");
                }
            }
        } else {
            // Restore ALL touched categories (including early items/food/options applied before arena flag).
            RestoreTapeEquipOnMainThread("world_leave");
        }
    }
}

std::uint8_t TasEngine::PackEquipFlagsLocked() const noexcept {
    std::uint8_t bits = 0U;
    if (tapeMeta_.hasEmbeddedEquip) bits |= kShmEquipHasEquip;
    if (tapeMeta_.hasEmbeddedItems) bits |= kShmEquipHasItems;
    if (applyTapeEquip_.load(std::memory_order_acquire))     bits |= kShmEquipApplyEquip;
    if (applyTapeLayered_.load(std::memory_order_acquire))   bits |= kShmEquipApplyLayered;
    if (applyTapeItems_.load(std::memory_order_acquire))     bits |= kShmEquipApplyItems;
    if (embedEquipOnRecord_.load(std::memory_order_acquire)) bits |= kShmEquipEmbedOnRec;
    return bits;
}

std::uint8_t TasEngine::PackEquipFlags() const noexcept {
    std::lock_guard<std::mutex> lk(stateMx_);
    return PackEquipFlagsLocked();
}

void TasEngine::SetEquipConfig(int applyEquip, int applyLayered, int applyItems, int embedOnRecord) noexcept {
    if (applyEquip >= 0)    applyTapeEquip_.store(applyEquip != 0, std::memory_order_release);
    if (applyLayered >= 0)  applyTapeLayered_.store(applyLayered != 0, std::memory_order_release);
    if (applyItems >= 0)    applyTapeItems_.store(applyItems != 0, std::memory_order_release);
    if (embedOnRecord >= 0) embedEquipOnRecord_.store(embedOnRecord != 0, std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);
}

TasEquipConfigSnapshot TasEngine::GetEquipConfigSnapshot() const noexcept {
    TasEquipConfigSnapshot s{};
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        s.hasEmbeddedEquip = tapeMeta_.hasEmbeddedEquip;
        s.hasEmbeddedItems = tapeMeta_.hasEmbeddedItems;
    }
    s.applyEquip    = applyTapeEquip_.load(std::memory_order_acquire);
    s.applyLayered  = applyTapeLayered_.load(std::memory_order_acquire);
    s.applyItems    = applyTapeItems_.load(std::memory_order_acquire);
    s.embedOnRecord = embedEquipOnRecord_.load(std::memory_order_acquire);
    s.scratchActive = tasScratchEquipActive_;
    return s;
}

bool TasEngine::StampCurrentEquipToTapeOnMainThread(const char* cleanNameOrEmpty, std::string* outErr) noexcept {
    if (exeBase_ == 0U) {
        if (outErr) *outErr = "game base unavailable";
        return false;
    }
    TasCustomEquip eq{};
    TasCustomItems it{};
    std::uint8_t hideBits[kTasHiddenItemBytes] = {};
    std::int32_t foodStats[8] = {};
    std::uint8_t gameOpts[kTasGameOptionsBytes] = {};
    const bool gotEq   = CaptureCurrentEquipFromGame(exeBase_, eq);
    const bool gotIt   = CaptureCurrentItemsFromGame(exeBase_, it);
    const bool gotHide = CaptureHiddenItemBitsFromGame(exeBase_, hideBits);
    const bool gotFood = CaptureCurrentFoodFromGame(exeBase_, foodStats);
    const bool gotOpts = CaptureGameOptionsFromGame(exeBase_, gameOpts);
    if (!gotEq && !gotIt) {
        if (outErr) *outErr = "failed to capture live player equip/items (no active save?)";
        return false;
    }

    const bool hasNamed = (cleanNameOrEmpty && cleanNameOrEmpty[0] != '\0');
    if (hasNamed) {
        const std::string clean = SanitizeTapeName(cleanNameOrEmpty);
        if (clean.empty()) {
            if (outErr) *outErr = "invalid tape name";
            return false;
        }
        EnsureTapeParentDirA(tasDir_, clean);
        const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, clean) + ".mtas";
        PagedFrameBuffer tmpFrames;
        TasTapeMeta tmpMeta{};
        std::vector<TasTapeMarker> tmpMarkers;
        std::string err;
        if (!LoadTapeMtas(mtasPath.c_str(), tmpFrames, tmpMeta, tmpMarkers, &err)) {
            if (outErr) *outErr = err.empty() ? "failed to load target tape" : err;
            return false;
        }
        if (gotEq)   { tmpMeta.hasEmbeddedEquip = true; tmpMeta.embeddedEquip = eq; }
        if (gotIt)   { tmpMeta.hasEmbeddedItems = true; tmpMeta.embeddedItems = it; }
        if (gotHide) { tmpMeta.hasHiddenItemBits = true; std::memcpy(tmpMeta.hiddenItemBits, hideBits, kTasHiddenItemBytes); }
        if (gotFood) { tmpMeta.hasEmbeddedFood = true; std::memcpy(tmpMeta.embeddedFood, foodStats, sizeof(foodStats)); }
        if (gotOpts) { tmpMeta.hasEmbeddedOptions = true; std::memcpy(tmpMeta.embeddedOptions, gameOpts, kTasGameOptionsBytes); }
        (void)BackupExistingTapeFilesA(tasDir_, clean, /*backupMtas=*/true, /*backupFp=*/false, nullptr);
        if (!SaveTapeMtas(mtasPath.c_str(), tmpFrames, tmpMeta, tmpMarkers, &err)) {
            if (outErr) *outErr = err.empty() ? "failed to save target tape" : err;
            return false;
        }
        // Keep in-memory tapeMeta_ synced if this matches the currently loaded tape.
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            if (tapeName_ == clean) {
                if (gotEq)   { tapeMeta_.hasEmbeddedEquip = true; tapeMeta_.embeddedEquip = eq; }
                if (gotIt)   { tapeMeta_.hasEmbeddedItems = true; tapeMeta_.embeddedItems = it; }
                if (gotHide) { tapeMeta_.hasHiddenItemBits = true; std::memcpy(tapeMeta_.hiddenItemBits, hideBits, kTasHiddenItemBytes); }
                if (gotFood) { tapeMeta_.hasEmbeddedFood = true; std::memcpy(tapeMeta_.embeddedFood, foodStats, sizeof(foodStats)); }
                if (gotOpts) { tapeMeta_.hasEmbeddedOptions = true; std::memcpy(tapeMeta_.embeddedOptions, gameOpts, kTasGameOptionsBytes); }
            }
        }
        shmDirty_.store(true, std::memory_order_release);
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync("[tas] Stamped equip/items/radial/food/opts into '%s' (eq=%d wp=%u:%d items=%u ammo=%u hide=%d food=%d opts=%d).",
                                   clean.c_str(), gotEq ? 1 : 0, eq.wpType, eq.wpId, it.itemCount, it.ammoCount,
                                   gotHide ? 1 : 0, gotFood ? 1 : 0, gotOpts ? 1 : 0);
        }
        return true;
    }

    // Current loaded tape
    std::string curName;
    TasTapeMeta meta{};
    std::vector<TasTapeMarker> markers;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        curName = tapeName_;
        if (gotEq)   { tapeMeta_.hasEmbeddedEquip = true; tapeMeta_.embeddedEquip = eq; }
        if (gotIt)   { tapeMeta_.hasEmbeddedItems = true; tapeMeta_.embeddedItems = it; }
        if (gotHide) { tapeMeta_.hasHiddenItemBits = true; std::memcpy(tapeMeta_.hiddenItemBits, hideBits, kTasHiddenItemBytes); }
        if (gotFood) { tapeMeta_.hasEmbeddedFood = true; std::memcpy(tapeMeta_.embeddedFood, foodStats, sizeof(foodStats)); }
        if (gotOpts) { tapeMeta_.hasEmbeddedOptions = true; std::memcpy(tapeMeta_.embeddedOptions, gameOpts, kTasGameOptionsBytes); }
        meta    = tapeMeta_;
        markers = tapeMarkers_;
    }
    if (frames_.empty() || curName.empty()) {
        if (outErr) *outErr = "no tape loaded in memory (load a tape first or pass tape name)";
        return false;
    }
    EnsureTapeParentDirA(tasDir_, curName);
    const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, curName) + ".mtas";
    (void)BackupExistingTapeFilesA(tasDir_, curName, /*backupMtas=*/true, /*backupFp=*/false, nullptr);
    std::string err;
    if (!SaveTapeMtas(mtasPath.c_str(), frames_, meta, markers, &err)) {
        if (outErr) *outErr = err.empty() ? "failed to save current tape" : err;
        return false;
    }
    shmDirty_.store(true, std::memory_order_release);
    if (host_ && host_->ChatPrintfAsync) {
        host_->ChatPrintfAsync("[tas] Stamped equip/items/radial into '%s' (eq=%d wp=%u:%d items=%u ammo=%u) -> saved.",
                               curName.c_str(), gotEq ? 1 : 0, eq.wpType, eq.wpId, it.itemCount, it.ammoCount);
    }
    return true;
}

bool TasEngine::StampEquipFromBiqSetOnMainThread(std::int32_t setIdOrAuto,
                                                 const char* cleanNameOrEmpty,
                                                 std::string* outErr) noexcept {
    if (exeBase_ == 0U) {
        if (outErr) *outErr = "game base unavailable";
        return false;
    }
    if (!betterInq_.IsConnected() && !betterInq_.EnsureConnected()) {
        if (outErr) *outErr = "Better-IN-Q is not connected";
        return false;
    }

    std::int32_t targetId = setIdOrAuto;
    if (targetId <= 0) {
        BetterINQ_Status st{};
        if (!betterInq_.GetStatus(st)) {
            if (outErr) *outErr = "failed to query Better-IN-Q status";
            return false;
        }
        targetId = EffectiveBiqActiveSet(st);
        if (targetId <= 0) {
            if (outErr) *outErr = "no active Better-IN-Q set selected";
            return false;
        }
    }

    std::vector<BetterINQ_SetInfo> sets;
    if (!betterInq_.ListSets(sets)) {
        if (outErr) *outErr = "failed to list Better-IN-Q sets";
        return false;
    }
    const BetterINQ_SetInfo* found = nullptr;
    for (const auto& s : sets) {
        if (s.id == targetId) {
            found = &s;
            break;
        }
    }
    if (!found) {
        if (outErr) *outErr = "Better-IN-Q set #" + std::to_string(targetId) + " not found";
        return false;
    }

    TasCustomEquip eq{};
    TasCustomItems it{};
    std::uint8_t hideBits[kTasHiddenItemBytes] = {};
    std::int32_t foodStats[8] = {};
    std::uint8_t gameOpts[kTasGameOptionsBytes] = {};
    bool gotEq   = false;
    bool gotIt   = false;
    bool gotFood = false;
    const bool gotHide = CaptureHiddenItemBitsFromGame(exeBase_, hideBits);
    const bool gotOpts = CaptureGameOptionsFromGame(exeBase_, gameOpts);
    if (found->equip > 0) {
        gotEq = CaptureEquipFromSavedLoadout(exeBase_, static_cast<std::uint32_t>(found->equip), eq);
    }
    if (found->itemStore > 0) {
        gotIt = CaptureItemsFromSavedLoadout(
            exeBase_, static_cast<std::uint32_t>(found->itemStore),
            /*includeRadial=*/true, it);
    }
    {
        std::int32_t foodId = found->food;
        if (foodId <= 0) {
            BetterINQ_Status st{};
            if (betterInq_.GetStatus(st) && st.food > 0) foodId = st.food;
        }
        if (foodId > 0) {
            std::vector<BetterINQ_FoodInfo> foods;
            if (betterInq_.ListFoods(foods)) {
                for (const auto& f : foods) {
                    if (f.id == foodId && f.deleted == 0U) {
                        foodStats[0] = f.hp;
                        foodStats[1] = f.stamina;
                        foodStats[2] = f.attack;
                        foodStats[3] = f.defense;
                        foodStats[4] = f.elemRes;
                        foodStats[5] = f.skills[0];
                        foodStats[6] = f.skills[1];
                        foodStats[7] = f.skills[2];
                        gotFood = true;
                        break;
                    }
                }
            }
        }
        if (!gotFood) {
            gotFood = CaptureCurrentFoodFromGame(exeBase_, foodStats);
        }
    }
    if (!gotEq && !gotIt) {
        if (outErr) {
            *outErr = "Better-IN-Q set #" + std::to_string(targetId) +
                      " has no readable equip (" + std::to_string(found->equip) +
                      ") or itemStore (" + std::to_string(found->itemStore) + ")";
        }
        return false;
    }

    const bool hasNamed = (cleanNameOrEmpty && cleanNameOrEmpty[0] != '\0');
    if (hasNamed) {
        const std::string clean = SanitizeTapeName(cleanNameOrEmpty);
        if (clean.empty()) {
            if (outErr) *outErr = "invalid tape name";
            return false;
        }
        EnsureTapeParentDirA(tasDir_, clean);
        const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, clean) + ".mtas";
        PagedFrameBuffer tmpFrames;
        TasTapeMeta tmpMeta{};
        std::vector<TasTapeMarker> tmpMarkers;
        std::string err;
        if (!LoadTapeMtas(mtasPath.c_str(), tmpFrames, tmpMeta, tmpMarkers, &err)) {
            if (outErr) *outErr = err.empty() ? "failed to load target tape" : err;
            return false;
        }
        if (gotEq)   { tmpMeta.hasEmbeddedEquip = true; tmpMeta.embeddedEquip = eq; }
        if (gotIt)   { tmpMeta.hasEmbeddedItems = true; tmpMeta.embeddedItems = it; }
        if (gotHide) { tmpMeta.hasHiddenItemBits = true; std::memcpy(tmpMeta.hiddenItemBits, hideBits, kTasHiddenItemBytes); }
        if (gotFood) { tmpMeta.hasEmbeddedFood = true; std::memcpy(tmpMeta.embeddedFood, foodStats, sizeof(foodStats)); }
        if (gotOpts) { tmpMeta.hasEmbeddedOptions = true; std::memcpy(tmpMeta.embeddedOptions, gameOpts, kTasGameOptionsBytes); }
        (void)BackupExistingTapeFilesA(tasDir_, clean, /*backupMtas=*/true, /*backupFp=*/false, nullptr);
        if (!SaveTapeMtas(mtasPath.c_str(), tmpFrames, tmpMeta, tmpMarkers, &err)) {
            if (outErr) *outErr = err.empty() ? "failed to save target tape" : err;
            return false;
        }
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            if (tapeName_ == clean) {
                if (gotEq)   { tapeMeta_.hasEmbeddedEquip = true; tapeMeta_.embeddedEquip = eq; }
                if (gotIt)   { tapeMeta_.hasEmbeddedItems = true; tapeMeta_.embeddedItems = it; }
                if (gotHide) { tapeMeta_.hasHiddenItemBits = true; std::memcpy(tapeMeta_.hiddenItemBits, hideBits, kTasHiddenItemBytes); }
                if (gotFood) { tapeMeta_.hasEmbeddedFood = true; std::memcpy(tapeMeta_.embeddedFood, foodStats, sizeof(foodStats)); }
                if (gotOpts) { tapeMeta_.hasEmbeddedOptions = true; std::memcpy(tapeMeta_.embeddedOptions, gameOpts, kTasGameOptionsBytes); }
            }
        }
        shmDirty_.store(true, std::memory_order_release);
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync(
                "[tas] Stamped BIQ set #%d '%s' (eqSlot=%d itemSlot=%d -> eq=%d items=%u ammo=%u hide=%d food=%d opts=%d) into '%s'.",
                found->id, found->nameUtf8, found->equip, found->itemStore,
                gotEq ? 1 : 0, it.itemCount, it.ammoCount, gotHide ? 1 : 0, gotFood ? 1 : 0, gotOpts ? 1 : 0, clean.c_str());
        }
        return true;
    }

    std::string curName;
    TasTapeMeta meta{};
    std::vector<TasTapeMarker> markers;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        curName = tapeName_;
        if (gotEq)   { tapeMeta_.hasEmbeddedEquip = true; tapeMeta_.embeddedEquip = eq; }
        if (gotIt)   { tapeMeta_.hasEmbeddedItems = true; tapeMeta_.embeddedItems = it; }
        if (gotHide) { tapeMeta_.hasHiddenItemBits = true; std::memcpy(tapeMeta_.hiddenItemBits, hideBits, kTasHiddenItemBytes); }
        if (gotFood) { tapeMeta_.hasEmbeddedFood = true; std::memcpy(tapeMeta_.embeddedFood, foodStats, sizeof(foodStats)); }
        if (gotOpts) { tapeMeta_.hasEmbeddedOptions = true; std::memcpy(tapeMeta_.embeddedOptions, gameOpts, kTasGameOptionsBytes); }
        meta    = tapeMeta_;
        markers = tapeMarkers_;
    }
    if (frames_.empty() || curName.empty()) {
        if (outErr) *outErr = "no tape loaded in memory (load a tape first or pass tape name)";
        return false;
    }
    EnsureTapeParentDirA(tasDir_, curName);
    const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, curName) + ".mtas";
    (void)BackupExistingTapeFilesA(tasDir_, curName, /*backupMtas=*/true, /*backupFp=*/false, nullptr);
    std::string err;
    if (!SaveTapeMtas(mtasPath.c_str(), frames_, meta, markers, &err)) {
        if (outErr) *outErr = err.empty() ? "failed to save current tape" : err;
        return false;
    }
    shmDirty_.store(true, std::memory_order_release);
    if (host_ && host_->ChatPrintfAsync) {
        host_->ChatPrintfAsync(
            "[tas] Stamped BIQ set #%d '%s' (eqSlot=%d itemSlot=%d -> eq=%d items=%u ammo=%u) into '%s' -> saved.",
            found->id, found->nameUtf8, found->equip, found->itemStore,
            gotEq ? 1 : 0, it.itemCount, it.ammoCount, curName.c_str());
    }
    return true;
}

bool TasEngine::ClearEmbeddedEquipFromTapeOnMainThread(const char* cleanNameOrEmpty, std::string* outErr) noexcept {
    const bool hasNamed = (cleanNameOrEmpty && cleanNameOrEmpty[0] != '\0');
    if (hasNamed) {
        const std::string clean = SanitizeTapeName(cleanNameOrEmpty);
        if (clean.empty()) {
            if (outErr) *outErr = "invalid tape name";
            return false;
        }
        const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, clean) + ".mtas";
        PagedFrameBuffer tmpFrames;
        TasTapeMeta tmpMeta{};
        std::vector<TasTapeMarker> tmpMarkers;
        std::string err;
        if (!LoadTapeMtas(mtasPath.c_str(), tmpFrames, tmpMeta, tmpMarkers, &err)) {
            if (outErr) *outErr = err.empty() ? "failed to load target tape" : err;
            return false;
        }
        tmpMeta.hasEmbeddedEquip   = false;
        tmpMeta.embeddedEquip      = TasCustomEquip{};
        tmpMeta.hasEmbeddedItems   = false;
        tmpMeta.embeddedItems      = TasCustomItems{};
        tmpMeta.hasHiddenItemBits  = false;
        std::memset(tmpMeta.hiddenItemBits, 0, sizeof(tmpMeta.hiddenItemBits));
        tmpMeta.hasEmbeddedFood    = false;
        std::memset(tmpMeta.embeddedFood, 0, sizeof(tmpMeta.embeddedFood));
        tmpMeta.hasEmbeddedOptions = false;
        std::memset(tmpMeta.embeddedOptions, 0, sizeof(tmpMeta.embeddedOptions));
        (void)BackupExistingTapeFilesA(tasDir_, clean, /*backupMtas=*/true, /*backupFp=*/false, nullptr);
        if (!SaveTapeMtas(mtasPath.c_str(), tmpFrames, tmpMeta, tmpMarkers, &err)) {
            if (outErr) *outErr = err.empty() ? "failed to save target tape" : err;
            return false;
        }
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            if (tapeName_ == clean) {
                tapeMeta_.hasEmbeddedEquip   = false;
                tapeMeta_.embeddedEquip      = TasCustomEquip{};
                tapeMeta_.hasEmbeddedItems   = false;
                tapeMeta_.embeddedItems      = TasCustomItems{};
                tapeMeta_.hasHiddenItemBits  = false;
                std::memset(tapeMeta_.hiddenItemBits, 0, sizeof(tapeMeta_.hiddenItemBits));
                tapeMeta_.hasEmbeddedFood    = false;
                std::memset(tapeMeta_.embeddedFood, 0, sizeof(tapeMeta_.embeddedFood));
                tapeMeta_.hasEmbeddedOptions = false;
                std::memset(tapeMeta_.embeddedOptions, 0, sizeof(tapeMeta_.embeddedOptions));
            }
        }
        shmDirty_.store(true, std::memory_order_release);
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync("[tas] Cleared embedded [equip]/[items] from '%s'.", clean.c_str());
        }
        return true;
    }

    std::string curName;
    TasTapeMeta meta{};
    std::vector<TasTapeMarker> markers;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        curName                    = tapeName_;
        tapeMeta_.hasEmbeddedEquip   = false;
        tapeMeta_.embeddedEquip      = TasCustomEquip{};
        tapeMeta_.hasEmbeddedItems   = false;
        tapeMeta_.embeddedItems      = TasCustomItems{};
        tapeMeta_.hasHiddenItemBits  = false;
        std::memset(tapeMeta_.hiddenItemBits, 0, sizeof(tapeMeta_.hiddenItemBits));
        tapeMeta_.hasEmbeddedFood    = false;
        std::memset(tapeMeta_.embeddedFood, 0, sizeof(tapeMeta_.embeddedFood));
        tapeMeta_.hasEmbeddedOptions = false;
        std::memset(tapeMeta_.embeddedOptions, 0, sizeof(tapeMeta_.embeddedOptions));
        meta                       = tapeMeta_;
        markers                    = tapeMarkers_;
    }
    if (!frames_.empty() && !curName.empty()) {
        const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, curName) + ".mtas";
        (void)BackupExistingTapeFilesA(tasDir_, curName, /*backupMtas=*/true, /*backupFp=*/false, nullptr);
        std::string err;
        if (!SaveTapeMtas(mtasPath.c_str(), frames_, meta, markers, &err)) {
            if (outErr) *outErr = err.empty() ? "failed to save current tape" : err;
            return false;
        }
    }
    shmDirty_.store(true, std::memory_order_release);
    if (host_ && host_->ChatPrintfAsync) {
        host_->ChatPrintfAsync("[tas] Cleared embedded [equip]/[items] from '%s'.", curName.c_str());
    }
    return true;
}


} // namespace tas
