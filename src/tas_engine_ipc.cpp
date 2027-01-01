#include "tas_engine_internal.h"
#include "tas_tape_internal.h"

#include <algorithm>

namespace tas {
using namespace engine_detail;

namespace {

bool ReadLastFingerprintQuick(const std::string& fpPath, TasDesyncFingerprint& outFp) noexcept {
    outFp = TasDesyncFingerprint{};
    std::wstring wpath;
    if (!tas::tape_detail::Utf8ToWide(fpPath.c_str(), wpath)) return false;
    HANDLE h = ::CreateFileW(wpath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    bool ok = false;
    if (::GetFileSizeEx(h, &sz) &&
        sz.QuadPart >= static_cast<LONGLONG>(sizeof(TasFpBinHeader) + sizeof(TasDesyncFingerprint))) {
        TasFpBinHeader hdr{};
        DWORD got = 0U;
        if (::ReadFile(h, &hdr, static_cast<DWORD>(sizeof(hdr)), &got, nullptr) &&
            got == sizeof(hdr) &&
            hdr.magic == kFpBinMagic &&
            hdr.version == kFpBinVersion &&
            hdr.entrySize == sizeof(TasDesyncFingerprint) &&
            hdr.count > 0U) {
            LARGE_INTEGER off{};
            off.QuadPart = static_cast<LONGLONG>(sizeof(TasFpBinHeader)) +
                           static_cast<LONGLONG>(hdr.count - 1U) * static_cast<LONGLONG>(sizeof(TasDesyncFingerprint));
            if (off.QuadPart + static_cast<LONGLONG>(sizeof(TasDesyncFingerprint)) <= sz.QuadPart &&
                ::SetFilePointerEx(h, off, nullptr, FILE_BEGIN)) {
                DWORD gotFp = 0U;
                if (::ReadFile(h, &outFp, static_cast<DWORD>(sizeof(outFp)), &gotFp, nullptr) &&
                    gotFp == sizeof(outFp)) {
                    ok = true;
                }
            }
        }
    }
    ::CloseHandle(h);
    return ok;
}

void ClassifyAutoTapeTag(const std::string& name, char outTag[16]) noexcept {
    outTag[0] = '\0';
    if (!IsAutoCleanTapeName(name)) return;
    if (ContainsAsciiICase(name, "_clear_")) {
        std::snprintf(outTag, 16U, "CLEAR");
    } else if (ContainsAsciiICase(name, "_reset_")) {
        std::snprintf(outTag, 16U, "RESET");
    } else if (ContainsAsciiICase(name, "_fail_")) {
        std::snprintf(outTag, 16U, "FAIL");
    } else if (ContainsAsciiICase(name, "_leave_")) {
        std::snprintf(outTag, 16U, "LEAVE");
    }
}

void FormatBackupDisplayTime(const std::string& stem, const std::string& prefix, char outBuf[32]) noexcept {
    outBuf[0] = '\0';
    const std::size_t off = prefix.size() + 1U;
    if (stem.size() >= off + 15U) {
        // YYYYMMDD_HHMMSS -> YYYY-MM-DD HH:MM:SS
        std::snprintf(outBuf, 32U, "%.4s-%.2s-%.2s %.2s:%.2s:%.2s",
                      stem.c_str() + off,
                      stem.c_str() + off + 4U,
                      stem.c_str() + off + 6U,
                      stem.c_str() + off + 9U,
                      stem.c_str() + off + 11U,
                      stem.c_str() + off + 13U);
    } else {
        std::snprintf(outBuf, 32U, "%s", stem.c_str());
    }
}

} // namespace

TasOverlayExtraStatePod TasEngine::BuildOverlayExtraStatePodOnMainThread() noexcept {
    TasOverlayExtraStatePod ex{};
    auto copyStr = [](char* dst, std::size_t cap, const std::string& src) noexcept {
        if (!dst || cap == 0U) return;
        const std::size_t n = (src.size() < cap - 1U) ? src.size() : (cap - 1U);
        if (n > 0U) std::memcpy(dst, src.data(), n);
        dst[n] = '\0';
    };
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        ex.tapeQuestId          = tapeMeta_.questId;
        ex.tapeRerecords        = tapeMeta_.rerecords;
        ex.tapeHasRngSeed       = tapeMeta_.hasRngMasterSeed ? 1U : 0U;
        ex.tapeRngMasterSeed    = tapeMeta_.rngMasterSeed;
        ex.tapeCgAutoSkip       = tapeMeta_.cgAutoSkip ? 1U : 0U;
        ex.tapeCgSkipDelayTicks = static_cast<std::uint16_t>(
            (tapeMeta_.cgSkipDelayTicks > 65535U) ? 65535U : tapeMeta_.cgSkipDelayTicks);
        copyStr(ex.tapeRngThkPreset, sizeof(ex.tapeRngThkPreset), tapeMeta_.rngThkPreset);
        copyStr(ex.tapeRngCritMode,  sizeof(ex.tapeRngCritMode),  tapeMeta_.rngCritMode);
        copyStr(ex.tapeRngCritRate,  sizeof(ex.tapeRngCritRate),  tapeMeta_.rngCritRate);
        copyStr(ex.tapeRngSweetspot, sizeof(ex.tapeRngSweetspot), tapeMeta_.rngSweetspotMode);
    }
    ex.autoRecMaxResets     = autoRecMaxResets_.load(std::memory_order_acquire);
    ex.undoDepth            = static_cast<std::uint32_t>(uiUndoStack_.size());
    ex.redoDepth            = static_cast<std::uint32_t>(uiRedoStack_.size());
    ex.joinBlockEnabled     = joinBlockEnabled_.load(std::memory_order_acquire) ? 1U : 0U;
    ex.joinBlockLockedMask  = joinBlockLockedMask_.load(std::memory_order_acquire);
    ex.autoSkipCgDelayTicks = static_cast<std::uint16_t>(
        (autoSkipCgDelayTicks_.load(std::memory_order_acquire) > 65535U)
            ? 65535U
            : autoSkipCgDelayTicks_.load(std::memory_order_acquire));
    ex.playEndMode          = static_cast<std::uint8_t>(GetPlayEndMode());
    const TasFreeCamConfig fcCfg = GetFreeCamConfig();
    ex.freeCamMouseSens     = fcCfg.mouseSens;
    ex.freeCamStickSens     = fcCfg.stickSens;
    ex.freeCamZoomStep      = fcCfg.zoomStep;
    ex.hotkeys              = GetHotkeyConfig();
    return ex;
}

void TasEngine::RefreshOverlayTapeAndBackupListsOnMainThread() noexcept {
    try {
        cachedOverlayTapes_.clear();
        cachedOverlayBackups_.clear();
        if (tasDir_.empty()) {
            overlayTapeListLoaded_ = true;
            return;
        }

        const std::vector<std::string> names = ListTapeNames(tasDir_);
        constexpr std::size_t kMaxUiTapes = 128U;
        const std::size_t count = (names.size() < kMaxUiTapes) ? names.size() : kMaxUiTapes;
        cachedOverlayTapes_.reserve(count);
        for (std::size_t i = 0U; i < count; ++i) {
            TasOverlayTapeRow row{};
            std::snprintf(row.name, sizeof(row.name), "%s", names[i].c_str());
            row.isAuto = IsAutoCleanTapeName(names[i]) ? 1U : 0U;
            ClassifyAutoTapeTag(names[i], row.tag);

            const std::string base = BuildTapeBasePathFromClean(tasDir_, names[i]);
            TasTapeMeta meta{};
            std::vector<TasTapeMarker> dummyMks;
            if (LoadTapeMtasHeaderOnly((base + ".mtas").c_str(), meta, dummyMks, nullptr)) {
                row.totalFrames = meta.totalFrames;
                row.rerecords   = meta.rerecords;
                row.questId     = meta.questId;
            }
            TasDesyncFingerprint lastFp{};
            if (ReadLastFingerprintQuick(base + ".fp.bin", lastFp)) {
                row.hasEndEmHp     = ((lastFp.flags & kFpFlagHasEm013) != 0U || lastFp.emCurHp > 0.0f) ? 1U : 0U;
                row.endEmHp        = lastFp.emCurHp;
                row.headBreakCount = static_cast<std::int32_t>(
                    (lastFp.flags & kFpFlagEmHeadBreakMask) >> kFpFlagEmHeadBreakShift);
            }
            cachedOverlayTapes_.push_back(row);
        }

        // Scan rolling backups for active tape
        std::string activeName;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            activeName = tapeName_;
        }
        if (!activeName.empty()) {
            const std::string bkDir = tasDir_ + "\\backups";
            const std::string prefix = FlattenBackupPrefix(activeName);
            std::vector<std::string> stems;
            std::wstring wPat;
            if (tas::tape_detail::Utf8ToWide((bkDir + "\\" + prefix + "_*.mtas").c_str(), wPat)) {
                WIN32_FIND_DATAW fd{};
                HANDLE hFind = ::FindFirstFileW(wPat.c_str(), &fd);
                if (hFind != INVALID_HANDLE_VALUE) {
                    do {
                        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) continue;
                        std::string fn;
                        if (tas::tape_detail::WideToUtf8(fd.cFileName, fn) && fn.size() > 5U) {
                            const std::string stem = fn.substr(0U, fn.size() - 5U);
                            if (IsBackupTimestampSuffix(stem, prefix)) {
                                stems.push_back(stem);
                            }
                        }
                    } while (::FindNextFileW(hFind, &fd) != 0);
                    ::FindClose(hFind);
                }
            }
            std::sort(stems.begin(), stems.end(), std::greater<std::string>());
            if (stems.size() > 20U) stems.resize(20U);
            cachedOverlayBackups_.reserve(stems.size());
            for (const std::string& stem : stems) {
                TasOverlayBackupRow br{};
                std::snprintf(br.stem, sizeof(br.stem), "%s", stem.c_str());
                FormatBackupDisplayTime(stem, prefix, br.displayTime);
                const std::string bkBase = bkDir + "\\" + stem;
                TasTapeMeta meta{};
                std::vector<TasTapeMarker> dummyMks;
                if (LoadTapeMtasHeaderOnly((bkBase + ".mtas").c_str(), meta, dummyMks, nullptr)) {
                    br.totalFrames = meta.totalFrames;
                }
                br.hasFp = FileExistsNonEmptyA(bkBase + ".fp.bin") ? 1U : 0U;
                cachedOverlayBackups_.push_back(br);
            }
        }
        overlayTapeListLoaded_ = true;
    } catch (...) {
    }
}

void TasEngine::RefreshOverlayBiqSetsOnMainThread() noexcept {
    try {
        (void)GetBetterInqSetsSnapshot(cachedOverlayBiqSets_);
        overlayBiqSetsLoaded_ = true;
    } catch (...) {
    }
}

void TasEngine::PublishOverlayStudioSnapOnMainThread(bool forcePublish) noexcept {
    if (!overlayUi_.IsAttached()) return;
    if (!forcePublish && !overlayUi_.IsTabRecentlyOpen()) return;

    const std::uint64_t nowMs   = ::GetTickCount64();
    const std::uint64_t editGen = tapeEditGen_.load(std::memory_order_acquire);
    const std::uint32_t curF    = curFrame_.load(std::memory_order_acquire);
    const std::uint32_t reqCtr  = overlayUi_.GetRequestedFrameWindowCenter();
    const std::uint32_t center  = (reqCtr != 0xFFFFFFFFU) ? reqCtr : curF;

    if (!forcePublish &&
        editGen == overlayStudioLastEditGen_ &&
        center == overlayStudioLastCenter_ &&
        (nowMs - overlayStudioLastPublishMs_) < 100ULL) {
        return;
    }

    overlayStudioLastPublishMs_ = nowMs;
    overlayStudioLastEditGen_   = editGen;
    overlayStudioLastCenter_    = center;

    try {
        TasOverlayStudioSnap snap{};
        snap.tapeEditGen    = editGen;
        snap.tapeListLoaded = overlayTapeListLoaded_;
        snap.biqSetsLoaded  = overlayBiqSetsLoaded_;

        std::vector<TasTapeMarker> markersCopy;
        TasFingerprintDiff divCopy{};
        const bool hasDiv = hasFirstDivergence_.load(std::memory_order_acquire);
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            markersCopy = tapeMarkers_;
            if (hasDiv) divCopy = firstDivergence_;
        }

        const std::uint32_t totalF = frames_.size();
        const std::uint32_t clampedCenter = (totalF > 0U && center >= totalF) ? (totalF - 1U) : center;
        const std::uint32_t winStart = (clampedCenter > 6U) ? (clampedCenter - 6U) : 0U;
        snap.windowStartFrame = winStart;

        const std::uint32_t rwOldest = shmScratch_.rewind.ringOldestFrame;
        const std::uint32_t rwNewest = shmScratch_.rewind.ringNewestFrame;
        const bool hasRwWin = (rwOldest != kTasRewindSlotEmpty && rwNewest != kTasRewindSlotEmpty);

        const std::uint32_t winEnd = (winStart + static_cast<std::uint32_t>(kOverlayFrameWindowSize) < totalF)
            ? (winStart + static_cast<std::uint32_t>(kOverlayFrameWindowSize))
            : totalF;
        if (winEnd > winStart) {
            snap.frameWindow.reserve(winEnd - winStart);
            for (std::uint32_t f = winStart; f < winEnd; ++f) {
                TasOverlayFrameRow row{};
                row.frame = f;
                if (!frames_.tryGet(f, row.raw)) break;
                row.isDesync    = (hasDiv && divCopy.diverged && divCopy.frame == f) ? 1U : 0U;
                row.inGreenzone = (hasRwWin && f >= rwOldest && f <= curF) ? 1U : 0U;
                for (const auto& mk : markersCopy) {
                    if (mk.frame == f) {
                        row.hasMarker = 1U;
                        std::snprintf(row.markerName, sizeof(row.markerName), "%s", mk.name.c_str());
                        break;
                    }
                }
                snap.frameWindow.push_back(row);
            }
        }

        const std::size_t mkLimit = (markersCopy.size() < 256U) ? markersCopy.size() : 256U;
        snap.markers.reserve(mkLimit);
        for (std::size_t i = 0U; i < mkLimit; ++i) {
            TasOverlayMarkerRow mr{};
            mr.frame = markersCopy[i].frame;
            std::snprintf(mr.name, sizeof(mr.name), "%s", markersCopy[i].name.c_str());
            snap.markers.push_back(mr);
        }

        // Most recent up to 16 FP ring entries (newest first)
        const std::uint64_t fpTotal = shmFpRingWriteCount_;
        const std::uint64_t availFp = (fpTotal < kTasShmFpRingSz) ? fpTotal : kTasShmFpRingSz;
        const std::uint32_t recCnt  = static_cast<std::uint32_t>(
            (availFp < kOverlayRecentFpMax) ? availFp : kOverlayRecentFpMax);
        snap.fpRecentCount = recCnt;
        for (std::uint32_t i = 0U; i < recCnt; ++i) {
            const std::uint64_t idx = (fpTotal - 1ULL - i) % kTasShmFpRingSz;
            snap.recentFps[i] = shmScratch_.fpRing[idx];
        }

        snap.tapes   = cachedOverlayTapes_;
        snap.backups = cachedOverlayBackups_;
        snap.biqSets = cachedOverlayBiqSets_;

        overlayUi_.PublishStudioSnapshot(std::move(snap));
    } catch (...) {
    }
}

void TasEngine::PublishShmOnMainThread(const TasTelemetrySnapshot* optFreshSnap,
                                       const TasDesyncFingerprint* optNewFp,
                                       bool forcePublish) noexcept {
    if (shuttingDown_.load(std::memory_order_acquire) ||
        (!forcePublish && !ipcServer_.IsRunning() && !overlayUi_.IsAttached())) {
        return;
    }

    try {
        if (optNewFp != nullptr) {
            const std::size_t slot = static_cast<std::size_t>(shmFpRingWriteCount_ % kTasShmFpRingSz);
            shmScratch_.fpRing[slot] = *optNewFp;
            ++shmFpRingWriteCount_;
            shmDirty_.store(true, std::memory_order_release);
        }
        if (optFreshSnap != nullptr) {
            lastPublishedSnap_    = *optFreshSnap;
            hasLastPublishedSnap_ = true;
            shmDirty_.store(true, std::memory_order_release);
        }

        const std::uint64_t nowMs     = ::GetTickCount64();
        const bool          highSpeed = turboActive_.load(std::memory_order_acquire) ||
                                        verify10Active_.load(std::memory_order_acquire);
        const bool          due16ms   = (nowMs - shmLastPublishMs_) >= 16ULL;
        if (!forcePublish && !due16ms && (highSpeed || !shmDirty_.load(std::memory_order_acquire))) {
            return;
        }

        // If no fresh telemetry was passed and we're due for a periodic refresh, collect read-only SEH telemetry
        if (optFreshSnap == nullptr && exeBase_ && exeEnd_ > exeBase_ && (forcePublish || due16ms)) {
            std::uint16_t liveThkSeq  = 0U;
            std::uint16_t liveCritSeq = 0U;
            QueryLiveThkCritSeq(liveThkSeq, liveCritSeq);
            TasTelemetrySnapshot liveSnap{};
            const std::uint32_t curF = curFrame_.load(std::memory_order_acquire);
            if (CollectTelemetrySEH(exeBase_, exeEnd_, curF, liveThkSeq, liveCritSeq, liveSnap, GetTargetFps())) {
                lastPublishedSnap_    = liveSnap;
                hasLastPublishedSnap_ = true;
            } else {
                lastPublishedSnap_    = liveSnap;
                hasLastPublishedSnap_ = false;
            }
        }

        shmLastPublishMs_ = nowMs;
        shmDirty_.store(false, std::memory_order_release);

        auto copyStr = [](char* dst, std::size_t cap, const std::string& src) noexcept {
            if (!dst || cap == 0U) return;
            const std::size_t n = (src.size() < cap - 1U) ? src.size() : (cap - 1U);
            if (n > 0U) std::memcpy(dst, src.data(), n);
            dst[n] = '\0';
        };
        auto copyCStr = [](char* dst, std::size_t cap, const char* src) noexcept {
            if (!dst || cap == 0U) return;
            if (!src) { dst[0] = '\0'; return; }
            const std::size_t len = std::strlen(src);
            const std::size_t n   = (len < cap - 1U) ? len : (cap - 1U);
            if (n > 0U) std::memcpy(dst, src, n);
            dst[n] = '\0';
        };

        // Refresh Better-IN-Q live stage/activeSet for Studio (throttled; auto-connect every 2s)
        if (!betterInq_.IsConnected()) {
            if (lastShmBiqConnectTryMs_ == 0ULL || (nowMs - lastShmBiqConnectTryMs_) >= 2000ULL) {
                lastShmBiqConnectTryMs_ = nowMs;
                (void)betterInq_.EnsureConnected();
            }
        }
        const RestartStage curRstStage = GetRestartStage();
        if (betterInq_.IsConnected()) {
            if (forcePublish || curRstStage != RestartStage::None ||
                lastShmBiqPollMs_ == 0ULL || (nowMs - lastShmBiqPollMs_) >= 250ULL) {
                BetterINQ_Status liveBiSt{};
                if (betterInq_.GetStatus(liveBiSt)) {
                    ObserveBiqStatus(liveBiSt);
                    cachedShmBiqStatus_ = liveBiSt;
                    lastShmBiqPollMs_   = nowMs;
                    // If the player returned to Gathering Hub outside TAS restart, clear cached in-quest applied set
                    // so the next Hub departure always applies cleanly.
                    if (curRstStage == RestartStage::None && liveBiSt.stage == 1U) {
                        lastAppliedBiqSetId_.store(-1, std::memory_order_release);
                    }
                }
            }
        } else {
            cachedShmBiqStatus_ = BetterINQ_Status{};
            cachedShmBiqStatus_.activeSet = -1;
            cachedShmBiqStatus_.food      = -1;
        }

        std::uint32_t flags = kShmFlagNone;
        if (paused_.load(std::memory_order_acquire))                flags |= kShmFlagPaused;
        if (turboActive_.load(std::memory_order_acquire))           flags |= kShmFlagTurbo;
        if (hasFfTarget_.load(std::memory_order_acquire))           flags |= kShmFlagHasFfTarget;
        if (verify10Active_.load(std::memory_order_acquire))        flags |= kShmFlagVerifyActive;
        if (condStepActive_.load(std::memory_order_acquire))        flags |= kShmFlagCondStepActive;
        if (betterInq_.IsConnected())                               flags |= kShmFlagBiqConnected;
        if (hasFirstDivergence_.load(std::memory_order_acquire))    flags |= kShmFlagHasDivergence;
        if (hasLastPublishedSnap_)                                  flags |= kShmFlagHasTelemetry;
        if (hasUnsavedRecording_.load(std::memory_order_acquire) ||
            (splicedRecording_ && hasUnsavedEdits_.load(std::memory_order_acquire))) {
            flags |= kShmFlagHasUnsavedRec;
        }
        if (hasUnsavedEdits_.load(std::memory_order_acquire))       flags |= kShmFlagHasUnsavedEdits;
        const FfMtStatusSnapshot ffMtSnap = ffMtCtrl_.Snapshot();
        if (ffMtSnap.activeThisTick)      flags |= kShmFlagFfMtActive;
        if (ffMtSnap.autoState.latched)   flags |= kShmFlagFfMtAutoLatched;
        if (ffMtSnap.tripwireTripped)     flags |= kShmFlagFfMtTripped;
        if (autoSkipCg_.load(std::memory_order_acquire))            flags |= kShmFlagAutoSkipCg;
        if (pausedFromRecording_.load(std::memory_order_acquire))   flags |= kShmFlagPausedFromRec;
        if (pausedFromPlaying_.load(std::memory_order_acquire))     flags |= kShmFlagPausedFromPlay;
        if (sweetspotActive_.load(std::memory_order_acquire))       flags |= kShmFlagSweetspotActive;
        if (condStepTriggered_)                                     flags |= kShmFlagCondStepTriggered;
        if (condStepTimedOut_)                                      flags |= kShmFlagCondStepTimedOut;
        if (externalPauseWarned_.load(std::memory_order_acquire))   flags |= kShmFlagExternalPauseWarn;
        const bool skipActNow = IsRenderSkipActive();
        if (skipActNow)                                             flags |= kShmFlagRenderSkipActive;
        if (autoRecEnabled_.load(std::memory_order_acquire))        flags |= kShmFlagAutoRecEnabled;
        if (autoRecActiveAtomic_.load(std::memory_order_acquire))   flags |= kShmFlagAutoRecActive;
        if (freeCamEnabled_.load(std::memory_order_acquire))        flags |= kShmFlagFreeCamEnabled;
        if (freeCamDetachedAtomic_.load(std::memory_order_acquire)) flags |= kShmFlagFreeCamDetached;
        if (freeCamPauseOnly_.load(std::memory_order_acquire))      flags |= kShmFlagFreeCamPauseOnly;
        if (freeCamSimTainted_.load(std::memory_order_acquire))     flags |= kShmFlagFreeCamSimTainted;
        if (freeCamInvertY_.load(std::memory_order_acquire))        flags |= kShmFlagFreeCamInvertY;

        rewind_.FillShmInfo(shmScratch_.rewind, flags);
        if (rewindCatchupActive_) {
            flags |= kShmFlagRewindCatchup;
        }

        shmScratch_.pid                   = static_cast<std::uint32_t>(::GetCurrentProcessId());
        shmScratch_.flags                 = flags;
        shmScratch_.exeBase               = static_cast<std::uint64_t>(exeBase_);
        shmScratch_.mainTimingTicks       = mainTimingTicks_.load(std::memory_order_acquire);
        shmScratch_.simTickCounter        = simTickCounter_.load(std::memory_order_acquire);
        shmScratch_.tapeEditGen           = tapeEditGen_.load(std::memory_order_acquire);
        shmScratch_.fpRingWriteCount      = shmFpRingWriteCount_;
        shmScratch_.curFrame              = curFrame_.load(std::memory_order_acquire);
        shmScratch_.totalFrames           = frameCount_.load(std::memory_order_acquire);
        shmScratch_.ffTargetFrame         = ffTargetFrame_.load(std::memory_order_acquire);
        shmScratch_.slowFactor            = slowFactor_.load(std::memory_order_acquire);
        shmScratch_.installedHookMask     = installedHookMask_.load(std::memory_order_acquire);
        shmScratch_.rngMode               = HostSupportsEngineMode(host_) ? host_->GetEngineMode() : 0U;
        shmScratch_.recFpCount            = recFpCount_.load(std::memory_order_acquire);
        shmScratch_.refFpCount            = refFpCount_.load(std::memory_order_acquire);
        shmScratch_.verifyTrial           = verify10Trial_.load(std::memory_order_acquire);
        shmScratch_.verifyTotalTrials     = verify10TotalTrials_.load(std::memory_order_acquire);
        shmScratch_.verifyPassed          = verify10Passed_.load(std::memory_order_acquire);
        shmScratch_.condStepParam         = condStepSpec_.param;
        shmScratch_.condStepMaxFrames     = condStepSpec_.maxFrames;
        shmScratch_.condStepElapsedFrames = condStepElapsed_;
        shmScratch_.mode                  = mode_.load(std::memory_order_acquire);
        shmScratch_.hook0Health           = static_cast<std::uint8_t>(GetHook0Health());
        shmScratch_.condStepKind          = static_cast<std::uint8_t>(condStepSpec_.kind);
        shmScratch_.masterSeed            = (host_ && host_->GetMasterSeed) ? host_->GetMasterSeed() : 0ULL;
        shmScratch_.biqStage              = betterInq_.IsConnected() ? cachedShmBiqStatus_.stage : 0U;
        shmScratch_.biqActiveSetId        = betterInq_.IsConnected() ? EffectiveBiqActiveSet(cachedShmBiqStatus_) : -1;
        shmScratch_.biqAppliedSetId       = lastAppliedBiqSetId_.load(std::memory_order_acquire);
        shmScratch_.restartSubStage       = static_cast<std::uint8_t>(curRstStage);

        std::uint8_t  thrCreated = 0U;
        std::uint32_t curThr     = 0U;
        std::uint32_t curReqThr  = 0U;
        const std::uintptr_t mhMain = cachedMhMain_.load(std::memory_order_acquire);
        if (ReadMainThreadFieldsSEH(mhMain, thrCreated, curThr, curReqThr)) {
            shmScratch_.liveThreadNum = curThr;
        }

        // Refresh lightweight live `mhw.thk` / `mhw.crit` status for Studio (throttled ~4Hz or immediate on dirty)
        if (host_ && !shuttingDown_.load(std::memory_order_acquire) &&
            (forcePublish || lastShmRngPollMs_ == 0ULL || (nowMs - lastShmRngPollMs_) >= 250ULL)) {
            lastShmRngPollMs_  = nowMs;
            hasCachedLiveThk_  = false;
            hasCachedLiveCrit_ = false;
            {
                MhwRngServiceGuard<MhwThkServiceApi> thk(host_, kMhwThkServiceName, kMhwThkApiVersion, kMhwThkServiceApiV1Size);
                if (thk && thk->GetConfigSnapshot) {
                    char presetBuf[128]{};
                    (void)thk->GetConfigSnapshot(presetBuf, sizeof(presetBuf),
                                                 nullptr, 0U, nullptr, 0U,
                                                 nullptr, 0U, nullptr, nullptr, 0U, nullptr);
                    hasCachedLiveThk_    = true;
                    cachedLiveThkPreset_ = presetBuf;
                }
            }
            {
                MhwRngServiceGuard<MhwCritServiceApi> crit(host_, kMhwCritServiceName, kMhwCritApiVersion, kMhwCritServiceApiV1Size);
                if (crit && crit->GetConfigSnapshot) {
                    char modeBuf[128]{};
                    char rateBuf[32]{};
                    if (crit->GetConfigSnapshot(modeBuf, sizeof(modeBuf), rateBuf, sizeof(rateBuf))) {
                        hasCachedLiveCrit_  = true;
                        cachedLiveCritMode_ = modeBuf;
                        cachedLiveCritRate_ = (rateBuf[0] != '\0') ? rateBuf : "auto";
                    }
                }
            }
        }

        // Zero-allocation direct POD/char copy under stateMx_ (never deep-copy TasTapeMeta!)
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            shmScratch_.latch.holdPadButtons  = latch_.holdPadButtons;
            shmScratch_.latch.pulsePadButtons = latch_.pulsePadButtons;
            shmScratch_.latch.cmdButtons      = latch_.cmdButtons;
            shmScratch_.latch.lx              = latch_.lx;
            shmScratch_.latch.ly              = latch_.ly;
            shmScratch_.latch.rx              = latch_.rx;
            shmScratch_.latch.ry              = latch_.ry;
            shmScratch_.latch.lt              = latch_.lt;
            shmScratch_.latch.rt              = latch_.rt;
            shmScratch_.latch.camPitch        = latch_.camPitch;
            shmScratch_.latch.camYaw          = latch_.camYaw;
            shmScratch_.latch.holdHotbar      = latch_.holdHotbar;
            shmScratch_.latch.pulseHotbar     = latch_.pulseHotbar;
            shmScratch_.latch.armed           = latch_.armed ? 1U : 0U;
            shmScratch_.latch.hasStick        = latch_.hasStick ? 1U : 0U;
            shmScratch_.latch.hasCam          = latch_.hasCam ? 1U : 0U;
            shmScratch_.latch.hasCmdOverride  = latch_.hasCmdOverride ? 1U : 0U;

            copyStr(shmScratch_.tapeName, sizeof(shmScratch_.tapeName), tapeName_);
            if (hasCachedLiveThk_) {
                copyStr(shmScratch_.thkPreset, sizeof(shmScratch_.thkPreset), cachedLiveThkPreset_);
            } else {
                copyStr(shmScratch_.thkPreset, sizeof(shmScratch_.thkPreset), tapeMeta_.rngThkPreset);
            }
            if (hasCachedLiveCrit_) {
                copyCStr(shmScratch_.critMode, sizeof(shmScratch_.critMode),
                         cachedLiveCritMode_.empty() ? "vanilla" : cachedLiveCritMode_.c_str());
                copyCStr(shmScratch_.critRate, sizeof(shmScratch_.critRate),
                         cachedLiveCritRate_.empty() ? "auto" : cachedLiveCritRate_.c_str());
            } else {
                copyCStr(shmScratch_.critMode, sizeof(shmScratch_.critMode),
                         tapeMeta_.rngCritMode.empty() ? "vanilla" : tapeMeta_.rngCritMode.c_str());
                copyCStr(shmScratch_.critRate, sizeof(shmScratch_.critRate),
                         tapeMeta_.rngCritRate.empty() ? "auto" : tapeMeta_.rngCritRate.c_str());
            }
            shmScratch_.tapeBiqSetId     = tapeMeta_.biqSetId;
            shmScratch_.tapeBiqEquip     = tapeMeta_.biqEquip;
            shmScratch_.tapeBiqItemStore = tapeMeta_.biqItemStore;
            shmScratch_.tapeBiqFoodId    = tapeMeta_.biqFoodId;
            shmScratch_.tapeF0Anchor     = IsEarlyCtrlF0Anchor(tapeMeta_.f0Anchor) ? 1U : 0U;
            shmScratch_.ffMode           = static_cast<std::uint8_t>(GetFfMode());
            shmScratch_.renderSkipActive = skipActNow ? 1U : 0U;
            shmScratch_.targetFps        = GetTargetFps();
            shmScratch_.tapeFps          = SanitizeTargetFps(tapeMeta_.fps);
            shmScratch_.liveSimFps       = GetLiveSimFps();
            shmScratch_.ffPreviewMs      = GetFfPreviewMs();
            shmScratch_.ffMtPacked       = PackShmFfMt(static_cast<std::uint8_t>(ffMtSnap.configMode),
                                                       static_cast<std::uint8_t>(ffMtSnap.config1xMode),
                                                       ffMtSnap.effectiveThreads);
            shmScratch_.playEndMode      = static_cast<std::uint8_t>(GetPlayEndMode());
            shmScratch_.equipFlagsPacked = PackEquipFlagsLocked();
            copyStr(shmScratch_.tapeBiqSetName, sizeof(shmScratch_.tapeBiqSetName), tapeMeta_.biqSetName);
            copyStr(shmScratch_.tapeBiqFoodName, sizeof(shmScratch_.tapeBiqFoodName), tapeMeta_.biqFoodName);
            shmScratch_.firstDivergence = firstDivergence_;
        }

        std::string swspMode;
        GetSweetspotSnapshot(swspMode, shmScratch_.sweetspotStats);
        copyStr(shmScratch_.sweetspotMode, sizeof(shmScratch_.sweetspotMode), swspMode);
        copyStr(shmScratch_.lastCondStepReason, sizeof(shmScratch_.lastCondStepReason), condStepLastReason_);

        shmScratch_.telemetry = lastPublishedSnap_;

        if (ipcServer_.IsRunning()) {
            ipcServer_.PublishShm(shmScratch_);
        }
        const TasOverlayExtraStatePod extra = BuildOverlayExtraStatePodOnMainThread();
        overlayUi_.PublishSnapshot(shmScratch_, lastLivePad0_, splicedRecording_, &extra);
        PublishOverlayStudioSnapOnMainThread(forcePublish);
    } catch (...) {
    }
}

void TasEngine::DispatchIpcRpcStatic(TasIpcRpcInvocation& inv, void* userCtx) noexcept {
    auto* self = static_cast<TasEngine*>(userCtx);
    if (self) self->DispatchIpcRpcOnMainThread(inv);
}

namespace {
bool SampleThreadRipAndStackSEH(std::uint32_t  tid,
                                std::uintptr_t exeBase,
                                std::uintptr_t exeEnd,
                                std::uintptr_t& outRip,
                                std::uintptr_t& outRsp,
                                std::uint32_t   outStackRvas[4],
                                std::uint32_t&  outStackCnt) noexcept {
    outRip      = 0U;
    outRsp      = 0U;
    outStackCnt = 0U;
    if (tid == 0U || tid == static_cast<std::uint32_t>(::GetCurrentThreadId())) return false;
    HANDLE hThr = ::OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT, FALSE, tid);
    if (!hThr) return false;
    bool ok = false;
    if (::SuspendThread(hThr) != static_cast<DWORD>(-1)) {
        CONTEXT ctx{};
        ctx.ContextFlags = CONTEXT_CONTROL;
        if (::GetThreadContext(hThr, &ctx) != FALSE) {
            outRip = static_cast<std::uintptr_t>(ctx.Rip);
            outRsp = static_cast<std::uintptr_t>(ctx.Rsp);
            ok = true;
            __try {
                const auto* sp = reinterpret_cast<const std::uintptr_t*>(outRsp);
                for (std::size_t i = 0U; i < 64U && outStackCnt < 4U; ++i) {
                    const std::uintptr_t cand = sp[i];
                    if (exeBase != 0U && cand >= exeBase && cand < exeEnd) {
                        outStackRvas[outStackCnt++] = static_cast<std::uint32_t>(cand - exeBase);
                    }
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
            }
        }
        ::ResumeThread(hThr);
    }
    ::CloseHandle(hThr);
    return ok;
}
} // namespace

void TasEngine::OnIpcRpcTimeoutStatic(TasIpcOp op, std::uint32_t timeoutMs, void* userCtx) noexcept {
    auto* self = static_cast<TasEngine*>(userCtx);
    if (self) self->OnIpcRpcTimeoutFromPipeThread(op, timeoutMs);
}

void TasEngine::OnIpcRpcTimeoutFromPipeThread(TasIpcOp op, std::uint32_t timeoutMs) noexcept {
    if (!host_ || !host_->Log) return;
    const std::uint32_t mainTid = ffMtMainTid_.load(std::memory_order_acquire);
    std::uintptr_t rip = 0U, rsp = 0U;
    std::uint32_t rvas[4]{};
    std::uint32_t rvaCnt = 0U;
    const bool sampled = SampleThreadRipAndStackSEH(mainTid, exeBase_, exeEnd_, rip, rsp, rvas, rvaCnt);
    char stackBuf[96]{};
    if (rvaCnt > 0U) {
        std::size_t pos = 0U;
        for (std::uint32_t i = 0U; i < rvaCnt && pos + 16U < sizeof(stackBuf); ++i) {
            pos += static_cast<std::size_t>(std::snprintf(
                stackBuf + pos, sizeof(stackBuf) - pos, "%s+0x%08X", (i > 0U) ? " " : "", rvas[i]));
        }
    } else {
        std::snprintf(stackBuf, sizeof(stackBuf), "none");
    }
    char modBuf[80]{};
    if (sampled && rip != 0U) {
        if (exeBase_ != 0U && rip >= exeBase_ && rip < exeEnd_) {
            std::snprintf(modBuf, sizeof(modBuf), "exe+0x%X", static_cast<unsigned>(rip - exeBase_));
        } else {
            HMODULE hMod = nullptr;
            char pathBuf[MAX_PATH]{};
            if (::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                     GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                     reinterpret_cast<LPCSTR>(rip), &hMod) && hMod &&
                ::GetModuleFileNameA(hMod, pathBuf, MAX_PATH) > 0U) {
                const char* base = pathBuf;
                for (const char* p = pathBuf; *p; ++p) {
                    if (*p == '\\' || *p == '/') base = p + 1;
                }
                const auto modOff = static_cast<unsigned long long>(
                    rip - reinterpret_cast<std::uintptr_t>(hMod));
                std::snprintf(modBuf, sizeof(modBuf), "%s+0x%llX", base, modOff);
            } else {
                std::snprintf(modBuf, sizeof(modBuf), "unknown");
            }
        }
    } else {
        std::snprintf(modBuf, sizeof(modBuf), "unsampled");
    }
    host_->Log(selfId_,
               "[tas] WARNING: IPC RPC op=%u timed out after %ums | mainTid=%u ticks(h0=%llu h27=%llu) stall=%u mode=%u paused=%u F=%u pendRw=%u rwSt=%u | rip=0x%llX(%s) rsp=0x%llX stack=[%s]",
               static_cast<unsigned>(op),
               static_cast<unsigned>(timeoutMs),
               static_cast<unsigned>(mainTid),
               static_cast<unsigned long long>(mainTimingTicks_.load(std::memory_order_acquire)),
               static_cast<unsigned long long>(mhMainMoveTicks_.load(std::memory_order_acquire)),
               static_cast<unsigned>(watchdogStallTicks_.load(std::memory_order_acquire)),
               static_cast<unsigned>(mode_.load(std::memory_order_acquire)),
               paused_.load(std::memory_order_acquire) ? 1U : 0U,
               static_cast<unsigned>(curFrame_.load(std::memory_order_acquire)),
               static_cast<unsigned>(pendingRewindOp_),
               static_cast<unsigned>(rewind_.Status()),
               static_cast<unsigned long long>(rip),
               modBuf,
               static_cast<unsigned long long>(rsp),
               stackBuf);
}

void TasEngine::DispatchIpcRpcOnMainThread(TasIpcRpcInvocation& inv) noexcept {
    auto setResp = [&](TasIpcStatus st, const char* msg) noexcept {
        inv.respHeader.status      = static_cast<std::int32_t>(st);
        inv.respHeader.tapeEditGen = tapeEditGen_.load(std::memory_order_acquire);
        inv.respHeader.curFrame    = curFrame_.load(std::memory_order_acquire);
        inv.respHeader.totalFrames = frameCount_.load(std::memory_order_acquire);
        if (msg) {
            std::snprintf(inv.respHeader.message, sizeof(inv.respHeader.message), "%s", msg);
        } else {
            inv.respHeader.message[0] = '\0';
        }
    };

    if (!initialized_.load(std::memory_order_acquire) ||
        shuttingDown_.load(std::memory_order_acquire)) {
        setResp(TasIpcStatus::NotInitialized, "TAS engine not initialized");
        return;
    }

    auto readPod = [&](void* dst, std::size_t sz) noexcept -> bool {
        if (inv.reqPayload.size() < sz) return false;
        std::memcpy(dst, inv.reqPayload.data(), sz);
        return true;
    };

    auto finiteOrZero = [](float v) noexcept -> float {
        return std::isfinite(v) ? v : 0.0f;
    };

    try {
        switch (inv.op) {
        case TasIpcOp::GetInfo: {
            TasIpcInfoData info{};
            info.pid             = static_cast<std::uint32_t>(::GetCurrentProcessId());
            info.ipcVersion      = kTasIpcVersion;
            info.shmVersion      = kTasShmVersion;
            info.frameStructSize = static_cast<std::uint32_t>(sizeof(TasFrame));
            std::snprintf(info.tasDir, sizeof(info.tasDir), "%s", tasDir_.c_str());
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                std::snprintf(info.tapeName, sizeof(info.tapeName), "%s", tapeName_.c_str());
            }
            inv.respData.resize(sizeof(info));
            std::memcpy(inv.respData.data(), &info, sizeof(info));
            setResp(TasIpcStatus::Ok, "ok");
            break;
        }
        case TasIpcOp::Pause:
            setResp(Pause() ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, "pause queued");
            break;
        case TasIpcOp::Resume:
            setResp(Resume() ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, "resume queued");
            break;
        case TasIpcOp::Stop:
            setResp(Stop() ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, "stop queued");
            break;
        case TasIpcOp::StepFrames: {
            TasIpcStepReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad StepFrames payload"); break; }
            setResp(StepFrames(req.count) ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, "step queued");
            break;
        }
        case TasIpcOp::Record: {
            TasIpcRecPlayReq req{};
            req.biqSetId = kBiqSetAuto;
            constexpr std::size_t kLegacyRecSz = offsetof(TasIpcRecPlayReq, biqSetId);
            if (inv.reqPayload.size() >= sizeof(req)) {
                std::memcpy(&req, inv.reqPayload.data(), sizeof(req));
            } else if (inv.reqPayload.size() >= kLegacyRecSz) {
                std::memcpy(&req, inv.reqPayload.data(), kLegacyRecSz);
            } else {
                setResp(TasIpcStatus::BadRequest, "bad Record payload");
                break;
            }
            req.tapeName[sizeof(req.tapeName) - 1U] = '\0';
            if (IsMultiplayerQuestLive()) {
                setResp(TasIpcStatus::BusyOrInvalid, "Cannot record in multiplayer quest (solo only)");
                break;
            }
            const bool ok = StartRecord(req.tapeName[0] ? req.tapeName : nullptr,
                                        req.viaRestart != 0U,
                                        req.questId,
                                        req.biqSetId);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "record queued" : "record failed");
            break;
        }
        case TasIpcOp::Play: {
            TasIpcRecPlayReq req{};
            req.biqSetId = kBiqSetAuto;
            constexpr std::size_t kLegacyPlaySz = offsetof(TasIpcRecPlayReq, biqSetId);
            if (inv.reqPayload.size() >= sizeof(req)) {
                std::memcpy(&req, inv.reqPayload.data(), sizeof(req));
            } else if (inv.reqPayload.size() >= kLegacyPlaySz) {
                std::memcpy(&req, inv.reqPayload.data(), kLegacyPlaySz);
            } else {
                setResp(TasIpcStatus::BadRequest, "bad Play payload");
                break;
            }
            req.tapeName[sizeof(req.tapeName) - 1U] = '\0';
            const bool ok = StartPlay(req.tapeName[0] ? req.tapeName : nullptr,
                                      req.viaRestart != 0U,
                                      req.questId,
                                      req.biqSetId);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "play queued" : "play failed");
            break;
        }
        case TasIpcOp::SetFastForward: {
            TasIpcFfReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetFastForward payload"); break; }
            req.markerName[sizeof(req.markerName) - 1U] = '\0';
            bool ok = false;
            if (!req.enable) {
                ok = DisableFastForward();
            } else if (req.markerName[0] != '\0') {
                ok = SetFastForwardMarker(req.markerName);
            } else {
                ok = SetFastForward(true, req.hasTarget ? req.targetFrame : 0xFFFFFFFFU);
            }
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "ff updated" : "ff rejected");
            break;
        }
        case TasIpcOp::SetSlowMo: {
            TasIpcSlowMoReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetSlowMo payload"); break; }
            const bool ok = SetSlowMo(req.factor);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "slowmo updated" : "slowmo failed");
            break;
        }
        case TasIpcOp::RequestRestart: {
            TasIpcRestartReq req{};
            req.biqSetId = kBiqSetAuto;
            constexpr std::size_t kLegacyRstSz = offsetof(TasIpcRestartReq, biqSetId);
            if (inv.reqPayload.size() >= sizeof(req)) {
                std::memcpy(&req, inv.reqPayload.data(), sizeof(req));
            } else if (inv.reqPayload.size() >= kLegacyRstSz) {
                std::memcpy(&req, inv.reqPayload.data(), kLegacyRstSz);
            } else {
                setResp(TasIpcStatus::BadRequest, "bad RequestRestart payload");
                break;
            }
            const PostRestartAction act = (req.postAction <= static_cast<std::uint8_t>(PostRestartAction::Play))
                ? static_cast<PostRestartAction>(req.postAction)
                : PostRestartAction::Pause;
            if (act == PostRestartAction::Record && IsMultiplayerQuestLive()) {
                setResp(TasIpcStatus::BusyOrInvalid, "Cannot record in multiplayer quest (solo only)");
                break;
            }
            const bool ok = RequestRestart(req.questId, act, req.biqSetId);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "restart queued" : "restart failed");
            break;
        }
        case TasIpcOp::RerunTo: {
            TasIpcRerunToReq req{};
            req.biqSetId = kBiqSetAuto;
            constexpr std::size_t kLegacyRerunSz = offsetof(TasIpcRerunToReq, biqSetId);
            if (inv.reqPayload.size() >= sizeof(req)) {
                std::memcpy(&req, inv.reqPayload.data(), sizeof(req));
            } else if (inv.reqPayload.size() >= kLegacyRerunSz) {
                std::memcpy(&req, inv.reqPayload.data(), kLegacyRerunSz);
            } else {
                setResp(TasIpcStatus::BadRequest, "bad RerunTo payload");
                break;
            }
            const bool ok = RerunTo(req.targetFrame, req.useTurbo != 0U,
                                    req.questId,
                                    req.biqSetId);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "rerun queued" : "rerun failed");
            break;
        }
        case TasIpcOp::StepUntil: {
            TasCondStepSpec spec{};
            if (!readPod(&spec, sizeof(spec))) { setResp(TasIpcStatus::BadRequest, "bad StepUntil payload"); break; }
            const bool ok = StepUntil(spec);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "stepuntil armed" : "stepuntil rejected");
            break;
        }
        case TasIpcOp::CancelStepUntil:
            setResp(CancelStepUntil() ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, "stepuntil cancelled");
            break;
        case TasIpcOp::TakeOverRecord: {
            TasIpcTakeOverReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad TakeOverRecord payload"); break; }
            if (IsAutoRecActive()) {
                setResp(TasIpcStatus::BusyOrInvalid, "Cannot TakeOver during active Auto-Record (stop/save or load an auto/ tape first)");
                break;
            }
            if (IsMultiplayerQuestLive()) {
                setResp(TasIpcStatus::BusyOrInvalid, "Cannot record in multiplayer quest (solo only)");
                break;
            }
            if (freeCamSimTainted_.load(std::memory_order_acquire)) {
                setResp(TasIpcStatus::BusyOrInvalid,
                        "TakeOver blocked after active-play FreeCam (Rewind, LoadSlot, or Play -r first)");
                break;
            }
            const bool ok = TakeOverRecord(req.startPaused != 0U, req.slowFactor);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid,
                    ok ? (req.startPaused ? "takeover (paused rec) queued" : "takeover (live rec) queued")
                       : "takeover requires PAUSED or PLAYING mode");
            break;
        }
        case TasIpcOp::SetTargetFps: {
            TasIpcFpsReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetTargetFps payload"); break; }
            std::string err;
            const bool ok = SetTargetFps(req.targetFps, &err);
            char okBuf[64]{};
            std::snprintf(okBuf, sizeof(okBuf), "target FPS set to %.0f", static_cast<double>(GetTargetFps()));
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid,
                    ok ? okBuf : (err.empty() ? "failed to set FPS" : err.c_str()));
            break;
        }
        case TasIpcOp::AbortRecord: {
            const bool ok = AbortRecord();
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::NotInitialized,
                    ok ? "aborting recording (unsaved discarded, disk untouched)" : "engine not initialized");
            break;
        }
        case TasIpcOp::RebaselineFp: {
            std::string okMsg, errMsg;
            const bool ok = RebaselineFpOnMainThread(&okMsg, &errMsg);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid,
                    ok ? okMsg.c_str() : (errMsg.empty() ? "re-baseline failed" : errMsg.c_str()));
            break;
        }
        case TasIpcOp::SetFfMode: {
            TasIpcSetFfModeReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetFfMode payload"); break; }
            if (req.ffMode > static_cast<std::uint32_t>(TasFfMode::RenderSkip)) {
                setResp(TasIpcStatus::OutOfRange, "invalid ffMode (expected 0=Render or 1=RenderSkip)");
                break;
            }
            std::string err;
            const bool ok = SetFfMode(static_cast<TasFfMode>(req.ffMode), req.previewMs, &err);
            char okBuf[96]{};
            std::snprintf(okBuf, sizeof(okBuf), "ffMode=%s previewMs=%u",
                          FfModeName(GetFfMode()), static_cast<unsigned>(GetFfPreviewMs()));
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BadRequest,
                    ok ? okBuf : (err.empty() ? "failed to set ffMode" : err.c_str()));
            break;
        }
        case TasIpcOp::SetAutoRec: {
            TasIpcSetAutoRecReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetAutoRec payload"); break; }
            std::string msg;
            const bool ok = SetAutoRec(req.enabled != 0U, &msg);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::NotInitialized,
                    msg.empty() ? (ok ? "autorec updated" : "autorec failed") : msg.c_str());
            break;
        }
        case TasIpcOp::SetFfMt1x: {
            TasIpcSetFfMt1xReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetFfMt1x payload"); break; }
            if (req.mode1x > static_cast<std::uint32_t>(TasFfMt1xMode::On)) {
                setResp(TasIpcStatus::OutOfRange, "invalid ff_mt_1x mode (expected 0=Off, 1=Auto, 2=On)");
                break;
            }
            std::string err;
            const bool ok = SetFfMt1xMode(static_cast<TasFfMt1xMode>(req.mode1x), &err);
            if (ok) {
                PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
            }
            char okBuf[64]{};
            std::snprintf(okBuf, sizeof(okBuf), "ff_mt_1x=%s", FfMt1xModeName(GetFfMt1xMode()));
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BadRequest,
                    ok ? okBuf : (err.empty() ? "failed to set ff_mt_1x" : err.c_str()));
            break;
        }
        case TasIpcOp::SetPlayEndMode: {
            TasIpcSetPlayEndModeReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetPlayEndMode payload"); break; }
            if (req.playEndMode > static_cast<std::uint32_t>(TasPlayEndMode::Continue)) {
                setResp(TasIpcStatus::OutOfRange, "invalid playEndMode (expected 0=Pause, 1=EndQuest, 2=Continue)");
                break;
            }
            const bool saved = SetPlayEndMode(static_cast<TasPlayEndMode>(req.playEndMode));
            (void)saved;
            PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
            char okBuf[64]{};
            std::snprintf(okBuf, sizeof(okBuf), "play_end_mode=%s", PlayEndModeName(GetPlayEndMode()));
            setResp(TasIpcStatus::Ok, okBuf);
            break;
        }
        case TasIpcOp::SetFreeCam: {
            TasIpcSetFreeCamReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetFreeCam payload"); break; }
            const auto decOpt = [](std::uint8_t b) noexcept -> int {
                return (b == 0xFFU) ? -1 : ((b != 0U) ? 1 : 0);
            };
            const int  enOpt   = decOpt(req.enableOpt);
            const int  poOpt   = decOpt(req.pauseOnlyOpt);
            const int  invOpt  = decOpt(req.invertYOpt);
            const bool rstNow  = (req.resetNow != 0U);
            const float mSens  = finiteOrZero(req.mouseSens);
            const float sSens  = finiteOrZero(req.stickSens);
            const float zStep  = finiteOrZero(req.zoomStep);
            const bool persist = (enOpt >= 0 || poOpt >= 0 || invOpt >= 0 ||
                                  mSens > 0.0f || sSens > 0.0f || zStep > 0.0f);
            const TasFreeCamConfig merged = MergeFreeCamConfigOptions(
                GetFreeCamConfig(), enOpt, poOpt, invOpt, mSens, sSens, zStep);
            ApplyFreeCamConfigOnMainThread(merged, rstNow);
            if (persist && !tasDir_.empty()) {
                (void)SaveConfigIni();
            }
            PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
            char okBuf[112]{};
            std::snprintf(okBuf, sizeof(okBuf),
                          "freecam=%s pause_only=%s invert_y=%s%s",
                          merged.enabled ? "on" : "off",
                          merged.pauseOnly ? "on" : "off",
                          merged.invertY ? "on" : "off",
                          rstNow ? " (reset)" : "");
            setResp(TasIpcStatus::Ok, okBuf);
            break;
        }
        case TasIpcOp::SetLatch: {
            TasShmLatchPod pod{};
            if (!readPod(&pod, sizeof(pod))) { setResp(TasIpcStatus::BadRequest, "bad SetLatch payload"); break; }
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                latch_.armed           = (pod.armed != 0U);
                latch_.holdPadButtons  = pod.holdPadButtons & 0xFFFFU;
                latch_.pulsePadButtons = pod.pulsePadButtons & 0xFFFFU;
                latch_.holdHotbar      = static_cast<std::uint16_t>(pod.holdHotbar & kHotbarAllMask);
                latch_.pulseHotbar     = static_cast<std::uint16_t>(pod.pulseHotbar & kHotbarAllMask);
                latch_.hasStick        = (pod.hasStick != 0U);
                latch_.lx              = ClampUnit(finiteOrZero(pod.lx));
                latch_.ly              = ClampUnit(finiteOrZero(pod.ly));
                latch_.rx              = ClampUnit(finiteOrZero(pod.rx));
                latch_.ry              = ClampUnit(finiteOrZero(pod.ry));
                latch_.lt              = Clamp01(finiteOrZero(pod.lt));
                latch_.rt              = Clamp01(finiteOrZero(pod.rt));
                latch_.hasCam          = (pod.hasCam != 0U);
                latch_.camPitch        = finiteOrZero(pod.camPitch);
                latch_.camYaw          = finiteOrZero(pod.camYaw);
                latch_.hasCmdOverride  = (pod.hasCmdOverride != 0U);
                latch_.cmdButtons      = pod.cmdButtons & addr::kCmdCtrlButtonsMask;
            }
            shmDirty_.store(true, std::memory_order_release);
            setResp(TasIpcStatus::Ok, "latch updated");
            break;
        }
        case TasIpcOp::ClearLatch:
            ClearLatch();
            shmDirty_.store(true, std::memory_order_release);
            setResp(TasIpcStatus::Ok, "latch cleared");
            break;
        case TasIpcOp::SaveTape: {
            TasIpcTapeNameReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SaveTape payload"); break; }
            req.tapeName[sizeof(req.tapeName) - 1U] = '\0';
            const std::string clean = req.tapeName[0] ? SanitizeTapeName(req.tapeName) : std::string();
            const bool ok = SaveTapeOnMainThread(clean);
            if (ok) {
                PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
            }
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::InternalError, ok ? "saved" : "save failed");
            break;
        }
        case TasIpcOp::LoadTape: {
            TasIpcTapeNameReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad LoadTape payload"); break; }
            req.tapeName[sizeof(req.tapeName) - 1U] = '\0';
            std::string err;
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                if (!IsHotEditAllowedLocked(&err)) {
                    setResp(TasIpcStatus::BusyOrInvalid, err.c_str());
                    break;
                }
            }
            const std::string clean = SanitizeTapeName(req.tapeName);
            const bool ok = LoadTapeOnMainThread(clean, &err);
            if (ok) {
                CancelCondStepInternal();
                const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
                if (curM == EngineMode::Paused) {
                    pausedFromRecording_.store(false, std::memory_order_release);
                    pausedFromPlaying_.store(!frames_.empty(), std::memory_order_release);
                }
                // Synchronously publish updated `tapeName` / `tapeBiqSetId` / `totalFrames` to SHM
                // BEFORE returning the RPC response so Studio's immediate PollShm never sees stale SHM.
                PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
            }
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::InternalError, ok ? "loaded" : err.c_str());
            break;
        }
        case TasIpcOp::RenameTape: {
            TasIpcRenameTapeReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad RenameTape payload"); break; }
            req.oldName[sizeof(req.oldName) - 1U] = '\0';
            req.newName[sizeof(req.newName) - 1U] = '\0';
            std::string cleanNew, err;
            const bool ok = RenameTapeOnMainThread(req.oldName, req.newName, &cleanNew, &err);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid,
                    ok ? cleanNew.c_str() : (err.empty() ? "rename failed" : err.c_str()));
            break;
        }
        case TasIpcOp::GetTapeMeta: {
            TasTapeMeta meta{};
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                meta = tapeMeta_;
            }
            PagedFrameBuffer emptyBuf;
            std::vector<TasTapeMarker> emptyMarkers;
            std::string text;
            std::string serErr;
            bool ok = SerializeTapeMtas(emptyBuf, meta, emptyMarkers, text, &serErr);
            if (ok && text.size() > kTasIpcMaxPayload) {
                meta.rngThkPresetBody.clear();
                text.clear();
                ok = SerializeTapeMtas(emptyBuf, meta, emptyMarkers, text, &serErr);
            }
            if (!ok || text.size() > kTasIpcMaxPayload) {
                setResp(TasIpcStatus::InternalError,
                        serErr.empty() ? "failed to serialize tape meta" : serErr.c_str());
                break;
            }
            inv.respData.resize(text.size());
            if (!text.empty()) {
                std::memcpy(inv.respData.data(), text.data(), text.size());
            }
            setResp(TasIpcStatus::Ok, "ok");
            break;
        }
        case TasIpcOp::GetFramesRange: {
            TasIpcFramesRangeReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad GetFramesRange payload"); break; }
            std::vector<TasFrame> slice;
            if (!EditGetFramesRange(req.startFrame, req.count, slice)) {
                setResp(TasIpcStatus::OutOfRange, "frame batch exceeds max limit");
                break;
            }
            const std::size_t bytes = slice.size() * sizeof(TasFrame);
            inv.respData.resize(bytes);
            if (bytes > 0U) {
                std::memcpy(inv.respData.data(), slice.data(), bytes);
            }
            setResp(TasIpcStatus::Ok, "ok");
            break;
        }
        case TasIpcOp::SetFramesRange: {
            TasIpcFramesRangeReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetFramesRange payload"); break; }
            const std::size_t need = sizeof(req) + static_cast<std::size_t>(req.count) * sizeof(TasFrame);
            if (req.count == 0U || req.count > kTasIpcMaxFrameBatch || inv.reqPayload.size() < need) {
                setResp(TasIpcStatus::BadRequest, "truncated SetFramesRange frames");
                break;
            }
            const auto* src = reinterpret_cast<const TasFrame*>(inv.reqPayload.data() + sizeof(req));
            std::string err;
            const bool ok = EditSetFramesRange(req.startFrame, src, req.count, &err);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "frames updated" : err.c_str());
            break;
        }
        case TasIpcOp::InsertFrames: {
            TasIpcFramesRangeReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad InsertFrames payload"); break; }
            const TasFrame* src = nullptr;
            if (inv.reqPayload.size() > sizeof(req)) {
                const std::size_t need = sizeof(req) + static_cast<std::size_t>(req.count) * sizeof(TasFrame);
                if (inv.reqPayload.size() < need) {
                    setResp(TasIpcStatus::BadRequest, "truncated InsertFrames frames");
                    break;
                }
                src = reinterpret_cast<const TasFrame*>(inv.reqPayload.data() + sizeof(req));
            }
            std::string err;
            const bool ok = EditInsertFrames(req.startFrame, req.count, src, &err);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "frames inserted" : err.c_str());
            break;
        }
        case TasIpcOp::DeleteFrames: {
            TasIpcFramesRangeReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad DeleteFrames payload"); break; }
            std::string err;
            const bool ok = EditDeleteFrames(req.startFrame, req.count, &err);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "frames deleted" : err.c_str());
            break;
        }
        case TasIpcOp::TruncateFrames: {
            TasIpcTruncateReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad TruncateFrames payload"); break; }
            std::string err;
            const bool ok = EditTruncateFrames(req.newCount, &err);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "frames truncated" : err.c_str());
            break;
        }
        case TasIpcOp::GetMarkers: {
            const auto mks = GetMarkersSnapshot();
            inv.respData.resize(mks.size() * sizeof(TasIpcMarkerEntry));
            auto* dst = reinterpret_cast<TasIpcMarkerEntry*>(inv.respData.data());
            for (std::size_t i = 0U; i < mks.size(); ++i) {
                dst[i] = TasIpcMarkerEntry{};
                dst[i].frame = mks[i].frame;
                std::snprintf(dst[i].name, sizeof(dst[i].name), "%s", mks[i].name.c_str());
            }
            setResp(TasIpcStatus::Ok, "ok");
            break;
        }
        case TasIpcOp::SetMarker: {
            TasIpcMarkerEntry req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetMarker payload"); break; }
            req.name[sizeof(req.name) - 1U] = '\0';
            std::string err;
            const bool ok = AddOrUpdateMarker(req.frame, req.name, &err);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BadRequest, ok ? "marker set" : err.c_str());
            break;
        }
        case TasIpcOp::DeleteMarker: {
            TasIpcMarkerEntry req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad DeleteMarker payload"); break; }
            req.name[sizeof(req.name) - 1U] = '\0';
            std::string err;
            const bool ok = DeleteMarker(req.name, &err);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::OutOfRange, ok ? "marker deleted" : err.c_str());
            break;
        }
        case TasIpcOp::SetSweetspot: {
            TasIpcTextReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetSweetspot payload"); break; }
            req.text[sizeof(req.text) - 1U] = '\0';
            std::string applied, err;
            const bool ok = SetSweetspotMode(req.text, &applied, &err);
            if (ok && !frames_.empty()) {
                std::lock_guard<std::mutex> lk(stateMx_);
                if (IsHotEditAllowedLocked(nullptr)) {
                    tapeMeta_.rngSweetspotMode = applied;
                    hasUnsavedEdits_.store(true, std::memory_order_release);
                }
            }
            shmDirty_.store(true, std::memory_order_release);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BadRequest, ok ? applied.c_str() : err.c_str());
            break;
        }
        case TasIpcOp::ExecMiraCmd: {
            TasIpcTextReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad ExecMiraCmd payload"); break; }
            req.text[sizeof(req.text) - 1U] = '\0';
            if (!host_ || !host_->ExecuteCommand || req.text[0] == '\0') {
                setResp(TasIpcStatus::NotInitialized, "MIRA ExecuteCommand unavailable");
                break;
            }
            // Reject self-lifecycle commands (`reload`/`unload`) over IPC to prevent AB-BA Shutdown self-deadlock
            std::string low = TrimAscii(req.text);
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
                setResp(TasIpcStatus::BusyOrInvalid, "Plugin reload/unload cannot be executed over TAS IPC (use in-game ~ console)");
                break;
            }
            const bool ok = host_->ExecuteCommand(req.text);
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
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BadRequest, ok ? "executed" : "command rejected");
            break;
        }
        case TasIpcOp::GetBetterInqSets: {
            std::vector<TasIpcBiqSetEntry> sets;
            if (!GetBetterInqSetsSnapshot(sets)) {
                setResp(TasIpcStatus::BusyOrInvalid, "BetterINQ unavailable or ListSets failed");
                break;
            }
            const std::size_t bytes = sets.size() * sizeof(TasIpcBiqSetEntry);
            inv.respData.resize(bytes);
            if (bytes > 0U) {
                std::memcpy(inv.respData.data(), sets.data(), bytes);
            }
            setResp(TasIpcStatus::Ok, "ok");
            break;
        }
        case TasIpcOp::SetTapeBiqMeta: {
            TasIpcSetTapeBiqReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetTapeBiqMeta payload"); break; }
            req.setName[sizeof(req.setName) - 1U]   = '\0';
            req.foodName[sizeof(req.foodName) - 1U] = '\0';
            std::string err;
            const bool ok = SetTapeBiqMeta(req, &err);
            if (ok) {
                PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
            }
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid,
                    ok ? "tape loadout binding updated" : err.c_str());
            break;
        }
        case TasIpcOp::ApplyTapeRng: {
            TasIpcTextReq req{};
            if (readPod(&req, sizeof(req))) {
                req.text[sizeof(req.text) - 1U] = '\0';
            }
            std::string summary, err;
            const bool ok = ApplyTapeRngDirectOnMainThread(req.text, &summary, &err);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid,
                    ok ? summary.c_str() : err.c_str());
            break;
        }
        case TasIpcOp::StampTapeEquip: {
            TasIpcTextReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad StampTapeEquip payload"); break; }
            req.text[sizeof(req.text) - 1U] = '\0';
            std::string err;
            const bool ok = StampCurrentEquipToTapeOnMainThread(req.text, &err);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid,
                    ok ? "embedded equip/items/radial stamped" : err.c_str());
            break;
        }
        case TasIpcOp::StampEquipFromBiq: {
            TasIpcStampBiqEquipReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad StampEquipFromBiq payload"); break; }
            req.tapeName[sizeof(req.tapeName) - 1U] = '\0';
            std::string err;
            const bool ok = StampEquipFromBiqSetOnMainThread(req.setId, req.tapeName, &err);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid,
                    ok ? "embedded loadout stamped from Better-IN-Q" : err.c_str());
            break;
        }
        case TasIpcOp::SetEquipConfig: {
            TasIpcEquipConfigReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetEquipConfig payload"); break; }
            const int ae = (req.applyEquip == 0xFFU)    ? -1 : static_cast<int>(req.applyEquip != 0U);
            const int al = (req.applyLayered == 0xFFU)  ? -1 : static_cast<int>(req.applyLayered != 0U);
            const int ai = (req.applyItems == 0xFFU)    ? -1 : static_cast<int>(req.applyItems != 0U);
            const int er = (req.embedOnRecord == 0xFFU) ? -1 : static_cast<int>(req.embedOnRecord != 0U);
            SetEquipConfig(ae, al, ai, er);
            bool ok = true;
            std::string err;
            if (req.clearTapeEquip != 0U) {
                ok = ClearEmbeddedEquipFromTapeOnMainThread(nullptr, &err);
            }
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid,
                    ok ? "equip config updated" : err.c_str());
            break;
        }
        case TasIpcOp::RewindTo: {
            TasIpcRewindToReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad RewindTo payload"); break; }
            std::string msg;
            const bool ok = RewindTo(req.targetFrame,
                                     req.spliceAfter != 0U,
                                     req.allowRerunFallback != 0U,
                                     &msg);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid,
                    msg.empty() ? (ok ? "rewind queued" : "rewind rejected") : msg.c_str());
            break;
        }
        case TasIpcOp::SaveStateSlot: {
            TasIpcStateSlotReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SaveStateSlot payload"); break; }
            req.label[sizeof(req.label) - 1U] = '\0';
            std::string msg;
            const bool ok = SaveStateSlot(req.slot, req.label[0] ? req.label : nullptr, &msg);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid,
                    msg.empty() ? (ok ? "savestate queued" : "savestate failed") : msg.c_str());
            break;
        }
        case TasIpcOp::LoadStateSlot: {
            TasIpcStateSlotReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad LoadStateSlot payload"); break; }
            std::string msg;
            const bool ok = LoadStateSlot(req.slot, &msg);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid,
                    msg.empty() ? (ok ? "loadstate queued" : "loadstate failed") : msg.c_str());
            break;
        }
        case TasIpcOp::RewindClear: {
            bool clearSlots = false;
            if (!inv.reqPayload.empty()) {
                clearSlots = (inv.reqPayload[0] != 0U);
            }
            const bool ok = ClearRewindRing(clearSlots);
            if (ok) {
                PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
            }
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::NotInitialized,
                    ok ? "rewind clear queued" : "rewind clear failed");
            break;
        }
        case TasIpcOp::RewindSetConfig: {
            TasIpcRewindCfgReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad RewindSetConfig payload"); break; }
            std::string err;
            const bool ok = SetRewindConfig(req.budgetMb, req.intervalF, req.enabled, req.diagScan, &err);
            if (ok) {
                PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
            }
            const TasRewindConfig rwCfg = rewind_.GetConfig();
            char okBuf[112]{};
            std::snprintf(okBuf, sizeof(okBuf), "rewind=%s budget=%uMB interval=%uF diag=%s",
                          rwCfg.enabled ? "on" : "off",
                          static_cast<unsigned>(rwCfg.ramBudgetMb),
                          static_cast<unsigned>(rwCfg.keyframeIntervalF),
                          rwCfg.diagScan ? "on" : "off");
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BadRequest,
                    ok ? okBuf : (err.empty() ? "rewind config failed" : err.c_str()));
            break;
        }
        default:
            setResp(TasIpcStatus::UnsupportedOp, "unsupported IPC op");
            break;
        }
    } catch (...) {
        inv.respData.clear();
        setResp(TasIpcStatus::InternalError, "Unhandled C++ exception in RPC dispatch");
    }
}

// ============================================================================
//  Opt-in Phase Profiler (`$rng tas prof`) — engine side (see tas_profiler.h)
//  100% read-only: no new hooks, no writes to game memory, no RNG draws.
// ============================================================================

} // namespace tas
