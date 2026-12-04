#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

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
    autoRecWatcherInit_      = false;
}


} // namespace tas
