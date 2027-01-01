#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

void TasEngine::AutoSaveRecordedTapeOnMainThread(const char* reasonTag, bool forceSave) noexcept {
    if ((!forceSave && !hasUnsavedRecording_.load(std::memory_order_acquire)) || frames_.empty()) return;
    try {
        if (!rngProfileCapturedAtF0_) {
            SnapshotLiveRngProfileIntoMeta(/*isFrame0Latch=*/false);
        }
        std::string curName;
        TasTapeMeta meta{};
        std::vector<TasTapeMarker> markers;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            curName = tapeName_;
            meta    = tapeMeta_;
            markers = tapeMarkers_;
        }

        EnsureTapeParentDirA(tasDir_, curName);
        const std::string basePath = BuildTapeBasePathFromClean(tasDir_, curName);
        const std::string mtasPath = basePath + ".mtas";
        const std::string fpPath   = basePath + ".fp.bin";

        const bool hasValidMetaFps =
            std::isfinite(meta.fps) && meta.fps >= kMinTargetFps && meta.fps <= kMaxTargetFps;
        meta.fps         = hasValidMetaFps ? SanitizeTargetFps(meta.fps) : GetTargetFps();
        meta.totalFrames = frames_.size();
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            tapeMeta_.fps = meta.fps;
        }
        if (host_ && host_->GetMasterSeed && (!rngProfileCapturedAtF0_ || !meta.hasRngMasterSeed)) {
            meta.rngMasterSeed    = host_->GetMasterSeed();
            meta.hasRngMasterSeed = true;
        }

        std::string bkStem;
        if (BackupExistingTapeFilesA(tasDir_, curName, /*backupMtas=*/true, /*backupFp=*/true, &bkStem)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Auto-backed up previous '%s' -> backups\\%s.mtas",
                           curName.c_str(), bkStem.c_str());
            }
        }

        const TasInputCoverageStats cov = ComputeInputCoverageStats(frames_);
        std::string err;
        if (SaveTapeMtas(mtasPath.c_str(), frames_, meta, markers, &err)) {
            hasUnsavedRecording_.store(false, std::memory_order_release);
            hasUnsavedEdits_.store(false, std::memory_order_release);
            if (!recFingerprints_.empty() && recFingerprints_.size() == frames_.size()) {
                std::string fpErr;
                (void)SaveFingerprintsBin(fpPath.c_str(), recFingerprints_.data(), recFingerprints_.size(), &fpErr);
                refFingerprints_ = recFingerprints_;
                refFpCount_.store(static_cast<std::uint32_t>(refFingerprints_.size()), std::memory_order_release);
            } else if (!recFingerprints_.empty() && !splicedRecording_) {
                std::string fpErr;
                (void)SaveFingerprintsBin(fpPath.c_str(), recFingerprints_.data(), recFingerprints_.size(), &fpErr);
                refFingerprints_ = recFingerprints_;
                refFpCount_.store(static_cast<std::uint32_t>(refFingerprints_.size()), std::memory_order_release);
            }
            if (!recSnaps_.empty() && (!splicedRecording_ || recSnaps_.size() == frames_.size())) {
                refSnaps_ = recSnaps_;
            }
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Auto-saved '%s' (%s) -> %s (%uF | pad=%u cmd=%u kbm=%u hotbar=%u mouse=%u cam=%u, fps=%zu)",
                           curName.c_str(), reasonTag ? reasonTag : "auto", mtasPath.c_str(),
                           cov.totalFrames, cov.padFrames, cov.cmdFrames, cov.kbmFullFrames,
                           cov.hotbarFrames, cov.mouseFrames, cov.camFrames, recFingerprints_.size());
            }
            if (host_ && host_->ChatPrintfAsync && (!reasonTag || std::strcmp(reasonTag, "shutdown") != 0)) {
                host_->ChatPrintfAsync(
                    "[tas] Auto-saved '%s' (%uF | pad=%u cmd=%u kbm=%u hotbar=%u mouse=%u cam=%u) -> %s",
                    curName.c_str(), cov.totalFrames, cov.padFrames, cov.cmdFrames,
                    cov.kbmFullFrames, cov.hotbarFrames, cov.mouseFrames, cov.camFrames,
                    mtasPath.c_str());
            }
        } else {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Auto-save '%s' FAILED (%s): %s",
                           curName.c_str(), reasonTag ? reasonTag : "auto", err.c_str());
            }
            if (host_ && host_->ChatPrintfAsync && (!reasonTag || std::strcmp(reasonTag, "shutdown") != 0)) {
                host_->ChatPrintfAsync("[tas] ERROR: Auto-save '%s' FAILED: %s", curName.c_str(), err.c_str());
            }
        }
    } catch (...) {
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Auto-save FAILED (%s): out of memory", reasonTag ? reasonTag : "auto");
        }
    }
}

bool TasEngine::SaveAutoRecTapeOnMainThread(const char* defaultTag) noexcept {
    if (!autoRecActive_ || frames_.empty()) {
        recSawClear_ = false;
        recSawFail_  = false;
        return false;
    }
    try {
        if (!rngProfileCapturedAtF0_) {
            SnapshotLiveRngProfileIntoMeta(/*isFrame0Latch=*/false);
        }

        const char* finalTag = recSawClear_ ? "clear"
                             : recSawFail_  ? "fail"
                                            : (defaultTag && defaultTag[0] != '\0' ? defaultTag : "stop");

        TasTapeMeta meta{};
        std::vector<TasTapeMarker> markers;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            meta    = tapeMeta_;
            markers = tapeMarkers_;
        }

        const std::uint32_t qid = (autoRecQuestId_ > 0U)
                                    ? autoRecQuestId_
                                    : ((meta.questId > 0U) ? meta.questId : restartQuestId_);
        meta.questId     = qid;
        meta.fps         = GetTargetFps();
        meta.totalFrames = frames_.size();
        // CRITICAL INVARIANT: preserve the outgoing run's latched Frame-0 MasterSeed!
        // Only query live host seed if F0 capture somehow didn't run.
        if (host_ && host_->GetMasterSeed && (!rngProfileCapturedAtF0_ || !meta.hasRngMasterSeed)) {
            meta.rngMasterSeed    = host_->GetMasterSeed();
            meta.hasRngMasterSeed = true;
        }

        const std::string autoDir = tasDir_ + "\\auto";
        MakeDirectoryRecursiveA(autoDir);

        SYSTEMTIME st{};
        ::GetLocalTime(&st);
        char baseStemBuf[96]{};
        std::snprintf(baseStemBuf, sizeof(baseStemBuf),
                      "Q%u_%04u%02u%02u_%02u%02u%02u_%s_%uF",
                      qid,
                      static_cast<unsigned>(st.wYear), static_cast<unsigned>(st.wMonth),
                      static_cast<unsigned>(st.wDay), static_cast<unsigned>(st.wHour),
                      static_cast<unsigned>(st.wMinute), static_cast<unsigned>(st.wSecond),
                      finalTag, frames_.size());

        std::string stem = baseStemBuf;
        for (int suffix = 1; suffix <= 99; ++suffix) {
            const std::string candMtas = autoDir + "\\" + stem + ".mtas";
            const std::string candFp   = autoDir + "\\" + stem + ".fp.bin";
            if (!FileExistsUtf8(candMtas) && !FileExistsUtf8(candFp)) {
                break;
            }
            char sbuf[16]{};
            std::snprintf(sbuf, sizeof(sbuf), "_%02d", suffix);
            stem = std::string(baseStemBuf) + sbuf;
        }

        // Enforce 58-char stem cap cleanly while keeping `_<tag>_<frames>F` intact
        const std::string cleanAutoName = SanitizeTapeNameImpl(("auto/" + stem).c_str());
        const std::string basePath      = BuildTapeBasePathFromClean(tasDir_, cleanAutoName);
        const std::string mtasPath      = basePath + ".mtas";
        const std::string fpPath        = basePath + ".fp.bin";

        std::string err;
        if (!SaveTapeMtas(mtasPath.c_str(), frames_, meta, markers, &err)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] AutoRec save '%s' FAILED: %s", cleanAutoName.c_str(), err.c_str());
            }
            if (host_ && host_->ChatPrintfAsync && (!defaultTag || std::strcmp(defaultTag, "shutdown") != 0)) {
                host_->ChatPrintfAsync("[tas] ERROR: AutoRec save '%s' FAILED: %s", cleanAutoName.c_str(), err.c_str());
            }
            return false;
        }

        if (!recFingerprints_.empty()) {
            std::string fpErr;
            (void)SaveFingerprintsBin(fpPath.c_str(), recFingerprints_.data(), recFingerprints_.size(), &fpErr);
        }

        hasUnsavedRecording_.store(false, std::memory_order_release);
        recSawClear_ = false;
        recSawFail_  = false;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            lastAutoSavedTape_ = cleanAutoName;
        }

        const std::uint32_t pruned = PruneAutoRecTapesA(tasDir_, autoRecMaxResets_.load(std::memory_order_acquire));
        shmDirty_.store(true, std::memory_order_release);

        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] AutoRec saved '%s' (%uF, seed=0x%016llX, fp=%zu, pruned=%u) -> %s",
                       cleanAutoName.c_str(), frames_.size(),
                       static_cast<unsigned long long>(meta.rngMasterSeed),
                       recFingerprints_.size(), pruned, mtasPath.c_str());
        }
        if (host_ && host_->ChatPrintfAsync &&
            !shuttingDown_.load(std::memory_order_acquire) &&
            (!defaultTag || std::strcmp(defaultTag, "shutdown") != 0)) {
            host_->ChatPrintfAsync("[tas] AutoRec saved '%s' (%uF, tag=%s, seed=0x%llX).",
                                   cleanAutoName.c_str(), frames_.size(), finalTag,
                                   static_cast<unsigned long long>(meta.rngMasterSeed));
        }
        return true;
    } catch (...) {
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] AutoRec save FAILED: out of memory");
        }
        return false;
    }
}

void TasEngine::FlushActiveAutoRecOnMainThread(const char* tag, bool saveFrames) noexcept {
    if (!autoRecActive_) return;
    if (saveFrames && !frames_.empty()) {
        (void)SaveAutoRecTapeOnMainThread(tag ? tag : "stop");
    }
    autoRecActive_ = false;
    autoRecActiveAtomic_.store(false, std::memory_order_release);
    autoRecQuestId_ = 0U;
    recSawInQuest_  = false;
    recSawClear_    = false;
    recSawFail_     = false;
    frames_.clear();
    frameCount_.store(0U, std::memory_order_release);
    curFrame_.store(0U, std::memory_order_release);
    recFingerprints_.clear();
    recFpCount_.store(0U, std::memory_order_release);
    recSnaps_.clear();
    hasUnsavedRecording_.store(false, std::memory_order_release);
    hasUnsavedEdits_.store(false, std::memory_order_release);
    splicedRecording_ = false;
    ResetFreeCamTransientOnMainThread(/*clearSimTaint=*/true, /*emitCameraCut=*/true);
    tapeEditGen_.fetch_add(1ULL, std::memory_order_acq_rel);
    shmDirty_.store(true, std::memory_order_release);
}

bool TasEngine::SaveTapeOnMainThread(const std::string& cleanNameOrEmpty) noexcept {
    try {
        if (frames_.empty()) {
            if (host_ && host_->ChatPrintAsync) {
                host_->ChatPrintAsync("[tas] Save failed: no frames to save.");
            }
            return false;
        }

        MakeDirectoryRecursiveA(tasDir_);
        const EngineMode curModeSave = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
        const bool isMidQuestRecSave = !rngProfileCapturedAtF0_ &&
            (curModeSave == EngineMode::Recording ||
             (curModeSave == EngineMode::Paused && pausedFromRecording_.load(std::memory_order_acquire)) ||
             hasUnsavedRecording_.load(std::memory_order_acquire));
        if (isMidQuestRecSave) {
            SnapshotLiveRngProfileIntoMeta(/*isFrame0Latch=*/false);
        }
        std::string curName;
        TasTapeMeta meta{};
        std::vector<TasTapeMarker> markers;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            if (!cleanNameOrEmpty.empty()) {
                tapeName_ = cleanNameOrEmpty;
            }
            curName = tapeName_;
            meta    = tapeMeta_;
            markers = tapeMarkers_;
        }

        EnsureTapeParentDirA(tasDir_, curName);
        const std::string basePath = BuildTapeBasePathFromClean(tasDir_, curName);
        const std::string mtasPath = basePath + ".mtas";
        const std::string fpPath   = basePath + ".fp.bin";

        const bool hasValidMetaFps =
            std::isfinite(meta.fps) && meta.fps >= kMinTargetFps && meta.fps <= kMaxTargetFps;
        meta.fps         = hasValidMetaFps ? SanitizeTargetFps(meta.fps) : GetTargetFps();
        meta.totalFrames = frames_.size();
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            tapeMeta_.fps = meta.fps;
        }
        if (host_ && host_->GetMasterSeed && (isMidQuestRecSave || !meta.hasRngMasterSeed)) {
            meta.rngMasterSeed    = host_->GetMasterSeed();
            meta.hasRngMasterSeed = true;
        }

        std::string bkStem;
        if (BackupExistingTapeFilesA(tasDir_, curName, /*backupMtas=*/true, /*backupFp=*/true, &bkStem)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Backed up previous '%s' -> backups\\%s.mtas",
                           curName.c_str(), bkStem.c_str());
            }
        }

        std::string err;
        if (!SaveTapeMtas(mtasPath.c_str(), frames_, meta, markers, &err)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Save '%s' FAILED: %s", curName.c_str(), err.c_str());
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] Save failed: %s", err.c_str());
            }
            return false;
        }

        hasUnsavedRecording_.store(false, std::memory_order_release);
        hasUnsavedEdits_.store(false, std::memory_order_release);
        splicedRecording_ = false;
        shmDirty_.store(true, std::memory_order_release);
        // Only overwrite `.fp.bin` when recorded fingerprints cover the full tape AND sim is untainted
        const bool simTainted = freeCamSimTainted_.load(std::memory_order_acquire);
        if (!simTainted && !recFingerprints_.empty() && recFingerprints_.size() == frames_.size()) {
            std::string fpErr;
            (void)SaveFingerprintsBin(fpPath.c_str(), recFingerprints_.data(), recFingerprints_.size(), &fpErr);
            refFingerprints_ = recFingerprints_;
            refFpCount_.store(static_cast<std::uint32_t>(refFingerprints_.size()), std::memory_order_release);
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                firstDivergence_ = TasFingerprintDiff{};
                hasFirstDivergence_.store(false, std::memory_order_release);
            }
        }
        if (!simTainted && !recSnaps_.empty() && recSnaps_.size() == frames_.size()) {
            refSnaps_ = recSnaps_;
        }

        const TasInputCoverageStats cov = ComputeInputCoverageStats(frames_);
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Saved '%s' -> %s (%uF | pad=%u cmd=%u kbm=%u hotbar=%u mouse=%u cam=%u, fps=%zu)",
                       curName.c_str(), mtasPath.c_str(),
                       cov.totalFrames, cov.padFrames, cov.cmdFrames, cov.kbmFullFrames,
                       cov.hotbarFrames, cov.mouseFrames, cov.camFrames, recFingerprints_.size());
        }
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync("[tas] Saved tape: %s (%uF, fps=%zu)",
                                   mtasPath.c_str(), cov.totalFrames, recFingerprints_.size());
        }
        return true;
    } catch (...) {
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Save failed: out of memory");
        }
        if (host_ && host_->ChatPrintAsync) {
            host_->ChatPrintAsync("[tas] Save failed: out of memory.");
        }
        return false;
    }
}

bool TasEngine::RebaselineFpOnMainThread(std::string* outMsg, std::string* outErr) noexcept {
    if (outMsg) outMsg->clear();
    if (outErr) outErr->clear();
    if (freeCamSimTainted_.load(std::memory_order_acquire)) {
        if (outErr) {
            *outErr = MhwRng_HostIsEnglish(host_)
                ? "Re-baseline blocked after active-play FreeCam (run Play -r or FF -r without FreeCam first)"
                : u8"播放中使用自由视角后禁止重建指纹基线（请先未脱离视角运行 Play -r 或 FF -r）";
        }
        return false;
    }
    try {
        if (frames_.empty()) {
            if (outErr) *outErr = "No frames loaded in memory.";
            return false;
        }
        const std::vector<TasDesyncFingerprint>* srcFps = nullptr;
        const std::vector<TasTelemetrySnapshot>* srcSnaps = nullptr;
        const char* srcTag = "replay";
        if (!recFingerprints_.empty() && recFingerprints_.size() == frames_.size()) {
            srcFps = &recFingerprints_;
            if (recSnaps_.size() == frames_.size()) srcSnaps = &recSnaps_;
        } else if (!verify10RefStream_.empty() &&
                   verify10RefStream_.size() == frames_.size() &&
                   verify10TotalTrials_.load(std::memory_order_acquire) > 0U &&
                   verify10Passed_.load(std::memory_order_acquire) >=
                       verify10TotalTrials_.load(std::memory_order_acquire)) {
            srcFps = &verify10RefStream_;
            if (verify10RefSnaps_.size() == frames_.size()) srcSnaps = &verify10RefSnaps_;
            srcTag = "verify";
        }
        if (!srcFps) {
            char errBuf[160]{};
            std::snprintf(errBuf, sizeof(errBuf),
                          "Need a full replay first (captured %zu/%uF; run Play -r or FF -r to end)",
                          recFingerprints_.size(), frames_.size());
            if (outErr) *outErr = errBuf;
            return false;
        }

        std::string curName;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            curName = tapeName_.empty() ? std::string("default") : tapeName_;
        }
        EnsureTapeParentDirA(tasDir_, curName);
        std::string bkStem;
        (void)BackupExistingTapeFilesA(tasDir_, curName, /*backupMtas=*/false, /*backupFp=*/true, &bkStem);

        const std::string fpPath = BuildTapeBasePathFromClean(tasDir_, curName) + ".fp.bin";
        std::string fpErr;
        if (!SaveFingerprintsBin(fpPath.c_str(), srcFps->data(), srcFps->size(), &fpErr)) {
            if (outErr) *outErr = fpErr.empty() ? "Failed to write .fp.bin" : fpErr;
            return false;
        }

        refFingerprints_ = *srcFps;
        refFpCount_.store(static_cast<std::uint32_t>(refFingerprints_.size()), std::memory_order_release);
        if (srcSnaps) {
            refSnaps_ = *srcSnaps;
        }
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            firstDivergence_ = TasFingerprintDiff{};
            hasFirstDivergence_.store(false, std::memory_order_release);
        }
        shmDirty_.store(true, std::memory_order_release);

        char okBuf[192]{};
        std::snprintf(okBuf, sizeof(okBuf),
                      "Updated baseline '%s.fp.bin' (%zuF from %s; desync cleared)",
                      curName.c_str(), refFingerprints_.size(), srcTag);
        if (outMsg) *outMsg = okBuf;
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] %s%s%s", okBuf,
                       bkStem.empty() ? "" : " | prev backed up -> backups\\",
                       bkStem.empty() ? "" : (bkStem + ".fp.bin").c_str());
        }
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync("[tas] %s", okBuf);
        }
        return true;
    } catch (...) {
        if (outErr) *outErr = "Out of memory during re-baseline";
        return false;
    }
}

bool TasEngine::LoadTapeOnMainThread(const std::string& cleanName, std::string* outErr) noexcept {
    try {
        const std::string basePath = BuildTapeBasePathFromClean(tasDir_, cleanName);
        const std::string mtasPath = basePath + ".mtas";
        const std::string fpPath   = basePath + ".fp.bin";

        TasTapeMeta meta{};
        std::vector<TasTapeMarker> markers;
        if (!LoadTapeMtas(mtasPath.c_str(), frames_, meta, markers, outErr)) {
            return false;
        }

        frameCount_.store(frames_.size(), std::memory_order_release);
        const float loadedFps = SanitizeTargetFps(meta.fps);
        meta.fps = loadedFps;
        targetFps_.store(loadedFps, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            tapeName_        = cleanName;
            tapeMeta_        = meta;
            tapeMarkers_     = markers;
            firstDivergence_ = TasFingerprintDiff{};
            hasFirstDivergence_.store(false, std::memory_order_release);
        }

        hasUnsavedRecording_.store(false, std::memory_order_release);
        hasUnsavedEdits_.store(false, std::memory_order_release);
        splicedRecording_ = false;
        rngProfileCapturedAtF0_ = true; // Preserve loaded tape's [rng] metadata across re-saves
        recFingerprints_.clear();
        recFpCount_.store(0U, std::memory_order_release);
        recSnaps_.clear();
        verify10RefStream_.clear();
        verify10RefSnaps_.clear();
        verify10RefAnimDiags_.clear();
        refFingerprints_.clear();
        refSnaps_.clear();
        hasPrevPlaySnap_ = false;
        std::string fpErr;
        (void)LoadFingerprintsBin(fpPath.c_str(), refFingerprints_, &fpErr);
        refFpCount_.store(static_cast<std::uint32_t>(refFingerprints_.size()), std::memory_order_release);

        curFrame_.store(0U, std::memory_order_release);
        ClearEditUndoStacksOnMainThread();
        ResetFreeCamTransientOnMainThread(/*clearSimTaint=*/true, /*emitCameraCut=*/true);
        rewind_.EnqueueClearAll("load_tape");
        tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
        shmDirty_.store(true, std::memory_order_release);
        return true;
    } catch (...) {
        if (outErr) {
            try { *outErr = "Out of memory while loading tape"; } catch (...) {}
        }
        return false;
    }
}


void TasEngine::WriteVerify10ReportFile(bool announceToChat, const char* statusLabel) noexcept {
    try {
        MakeDirectoryRecursiveA(tasDir_);
        const std::string reportPath = tasDir_ + "\\verify10_report.txt";

        std::string curName;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            curName = tapeName_;
        }
        const std::uint32_t curTrial    = verify10Trial_.load(std::memory_order_acquire);
        const std::uint32_t totalTrials = verify10TotalTrials_.load(std::memory_order_acquire);
        const std::uint32_t passedCnt   = verify10Passed_.load(std::memory_order_acquire);
        const TasInputCoverageStats cov = ComputeInputCoverageStats(frames_);
        const std::uint64_t seed = (host_ && host_->GetMasterSeed) ? host_->GetMasterSeed() : 0ULL;
        const char* rngStr = HostSupportsEngineMode(host_) ? RngModeName(host_->GetEngineMode()) : "N/A";
        const char* statusStr = statusLabel
            ? statusLabel
            : ((curTrial >= totalTrials) ? "COMPLETE" : "IN_PROGRESS");

        std::string out;
        out.reserve(4096U + verify10ReportLines_.size() * 384U);
        char lineBuf[2048]{};

        const char* refFpStatStr = RefFpStatusName(verify10RefFpStatus_);
        const char* refFpDetStr  = verify10RefFpDetail_.empty() ? "not_loaded" : verify10RefFpDetail_.c_str();

        const FfMtStatusSnapshot ffMtSnap = ffMtCtrl_.Snapshot();

        std::snprintf(lineBuf, sizeof(lineBuf),
                      "# MHW:I 15.23 rng_tas verify Determinism Report\n"
                      "status = %s\n"
                      "tape = %s\n"
                      "quest_id = %u\n"
                      "target_fps = %.2f\n"
                      "target_frames = %u\n"
                      "ff_mode = %s\n"
                      "turbo_ff_mode = %s\n"
                      "turbo_preview_ms = %u\n"
                      "ff_mt_mode = %s\n"
                      "ff_mt_1x = %s\n"
                      "ff_mt_threads = %u\n"
                      "ff_mt_vfx_lines = %d\n"
                      "ff_mt_live_workers = %u\n"
                      "ff_mt_max_eff_threads = %u\n"
                      "ff_mt_gate_blocked = %s(turbo=%s)\n"
                      "ff_mt_patch_p1 = %s\n"
                      "ff_mt_tripwire = %s(rva=+0x%08X,hits=%llu,snowExempt=%llu,vfxExempt=%llu)\n"
                      "ff_mt_scopes = Render:%llu UmbraSh:%llu UmbraCam:%llu Scene:%llu SpeedTree:%llu InstV50:%llu MoveL15:%llu MoveL10:%llu MoveL19:%llu MoveL34:%llu\n"
                      "ff_mt_l15_split = mt:%llu ser:%llu\n"
                      "ff_mt_l10_split = mt:%llu ser:%llu\n"
                      "ff_mt_l19_split = mt:%llu ser:%llu\n"
                      "ff_mt_l34_split = mt:%llu ser:%llu\n"
                      "ff_skip_hits = shadowCull:%llu drawModel:%llu netMove:%llu\n"
                      "trials_completed = %u / %u\n"
                      "trials_passed = %u / %u\n"
                      "ref_fp_status = %s\n"
                      "ref_fp_matched = %u/%u\n"
                      "require_ref_fp = %d\n"
                      "rng_mode = %s\n"
                      "master_seed = 0x%016llX\n"
                      "input_coverage = total:%u pad:%u cmd:%u kbm:%u hotbar:%u mouse:%u cam:%u\n",
                      statusStr, curName.c_str(), restartQuestId_,
                      static_cast<double>(GetTargetFps()), verify10TargetFrames_,
                      VerifyFfModeName(verify10FfMode_),
                      FfModeName(GetFfMode()),
                      static_cast<unsigned>(GetFfPreviewMs()),
                      FfMtModeName(ffMtSnap.configMode),
                      FfMt1xModeName(ffMtSnap.config1xMode),
                      static_cast<unsigned>(ffMtSnap.requestedThreads),
                      ffMtSnap.vfxLinesEnabled ? 1 : 0,
                      static_cast<unsigned>(ffMtSnap.liveWorkers),
                      static_cast<unsigned>(ffMtSnap.maxEffThreads),
                      FfMtBlockReasonName(ffMtSnap.gateBlockedReason),
                      FfMtBlockReasonName(ffMtSnap.turboBlockedReason),
                      IsPatchP1Active() ? "OK" : "OFF",
                      ffMtSnap.tripwireTripped ? "TRIPPED" : "ARMED",
                      ffMtSnap.tripwireRva,
                      static_cast<unsigned long long>(ffMtSnap.tripwireHits),
                      static_cast<unsigned long long>(ffMtSnap.exemptSnowHits),
                      static_cast<unsigned long long>(ffMtSnap.exemptVfxHits),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeRenderMove]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeUmbraShadow]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeUmbraCamera]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeSceneMove]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeSpeedTree]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeInstancingV50]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeMoveLine15]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeMoveLine10]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeMoveLine19]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeMoveLine34]),
                      static_cast<unsigned long long>(ffMtSnap.l15MtUnits),
                      static_cast<unsigned long long>(ffMtSnap.l15SerialUnits),
                      static_cast<unsigned long long>(ffMtSnap.l10MtUnits),
                      static_cast<unsigned long long>(ffMtSnap.l10SerialUnits),
                      static_cast<unsigned long long>(ffMtSnap.l19MtUnits),
                      static_cast<unsigned long long>(ffMtSnap.l19SerialUnits),
                      static_cast<unsigned long long>(ffMtSnap.l34MtUnits),
                      static_cast<unsigned long long>(ffMtSnap.l34SerialUnits),
                      static_cast<unsigned long long>(renderSkipCtrl_.ShadowCullSkippedCount()),
                      static_cast<unsigned long long>(renderSkipCtrl_.DrawModelSkippedCount()),
                      static_cast<unsigned long long>(renderSkipCtrl_.NetworkMoveSkippedCount()),
                      curTrial, totalTrials, passedCnt, curTrial,
                      refFpStatStr, verify10RefFpMatchedFrames_, verify10RefFpTotalFrames_,
                      verify10RequireRefFp_ ? 1 : 0,
                      rngStr, static_cast<unsigned long long>(seed),
                      cov.totalFrames, cov.padFrames, cov.cmdFrames, cov.kbmFullFrames,
                      cov.hotbarFrames, cov.mouseFrames, cov.camFrames);
        out += lineBuf;
        if (ffMtSnap.tripDiag.valid) {
            out += "ff_mt_trip_diag = ";
            out += FormatFfMtTripDiag(ffMtSnap.tripDiag, /*resolveNonExeModules=*/true);
            out += "\n";
        }
        out += "ref_fp_detail = ";
        out += refFpDetStr;
        out += "\n\n";

        if (verify10HasRef_) {
            char snapBuf[512]{};
            FormatSnapshotSummaryLine(verify10RefAnchorASnap_, snapBuf, sizeof(snapBuf));
            std::snprintf(lineBuf, sizeof(lineBuf), "[baseline_anchor_a] hash=0x%08X %s\n",
                          verify10RefAnchorA_.stateHash32, snapBuf);
            out += lineBuf;
            if (verify10HasRefArena_) {
                FormatSnapshotSummaryLine(verify10RefArenaSnap_, snapBuf, sizeof(snapBuf));
                std::snprintf(lineBuf, sizeof(lineBuf), "[baseline_arena] frame=%u hash=0x%08X %s\n\n",
                              verify10RefArenaFrame_, verify10RefArena_.stateHash32, snapBuf);
                out += lineBuf;
            } else {
                out += "[baseline_arena] N/A\n\n";
            }
        }

        for (const std::string& entry : verify10ReportLines_) {
            out += entry;
            out.push_back('\n');
        }

        if (!WriteTextFileAtomic(reportPath, out)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Failed to flush verify report: %s", reportPath.c_str());
            }
            return;
        }

        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] verify report flushed (%s, %u/%u) -> %s",
                       statusStr, curTrial, totalTrials, reportPath.c_str());
        }
        if (announceToChat && host_ && host_->ChatPrintfAsync &&
            !shuttingDown_.load(std::memory_order_acquire)) {
            host_->ChatPrintfAsync("[tas] verify report saved -> %s", reportPath.c_str());
        }
    } catch (...) {
    }
}

void TasEngine::WriteDesyncLastFile(std::uint32_t frame,
                                    const TasFingerprintDiff& diff,
                                    const TasDesyncFingerprint& curFp,
                                    const TasTelemetrySnapshot& curSnap) noexcept {
    try {
        MakeDirectoryRecursiveA(tasDir_);
        const std::string path = tasDir_ + "\\desync_last.txt";

        std::string curName;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            curName = tapeName_;
        }
        const std::uint64_t seed = (host_ && host_->GetMasterSeed) ? host_->GetMasterSeed() : 0ULL;
        const char* rngStr = HostSupportsEngineMode(host_) ? RngModeName(host_->GetEngineMode()) : "N/A";
        const bool hasRefSnapF = (frame < refSnaps_.size());
        const bool hasRefSnapPrev = (frame > 0U && (frame - 1U) < refSnaps_.size());

        std::string out;
        out.reserve(4096U);
        char lineBuf[1024]{};

        std::snprintf(lineBuf, sizeof(lineBuf),
                      "# MHW:I 15.23 rng_tas Playback Desync Report\n"
                      "tape = %s\n"
                      "quest_id = %u\n"
                      "frame = %u\n"
                      "cause = %s\n"
                      "message = %s\n"
                      "rng_mode = %s\n"
                      "master_seed = 0x%016llX\n"
                      "ref_snaps_available = %s\n",
                      curName.c_str(), restartQuestId_, frame,
                      DesyncCauseName(diff.cause), diff.message,
                      rngStr, static_cast<unsigned long long>(seed),
                      hasRefSnapF ? "YES" : "NO");
        out += lineBuf;

        const std::uint64_t epoch = HostSupportsGetEpoch(host_) ? host_->GetEpoch() : 0ULL;
        MhwRngSlotSnapshot thkSnap{};
        MhwRngSlotSnapshot colCombatSnap{};
        MhwRngSlotSnapshot colAmbSnap{};
        const bool hasSlotInfo = HostSupportsGetCondSlotInfo(host_);
        const bool hasThk = hasSlotInfo && host_->GetCondSlotInfo(addr::kRvaThkUpdateRng, 0U, &thkSnap);
        const bool hasColC = hasSlotInfo && host_->GetCondSlotInfo(addr::kRvaObjColTieBreakRng, 0U, &colCombatSnap);
        const bool hasColA = hasSlotInfo && host_->GetCondSlotInfo(addr::kRvaObjColTieBreakRng, addr::kObjColAmbientRngCondId, &colAmbSnap);
        std::uint8_t collPar[3]{};
        std::uint8_t collEnabled = 0xFFU;
        const bool hasColl = ReadParallelContactsStateSEH(exeBase_, cachedMhMain_.load(std::memory_order_acquire), collPar, collEnabled);
        const FfMtStatusSnapshot ffMtSnap = ffMtCtrl_.Snapshot();

        std::snprintf(lineBuf, sizeof(lineBuf),
                      "runtime_diag = epoch=%llu thkRng(%s:%llu:0x%08X) colCombat(%s:%llu:0x%08X) colAmb(%s:%llu:0x%08X) collPar(%s:en=%u:%u,%u,%u) ffmt(%s,vfx=%d,trip=%d)\n",
                      static_cast<unsigned long long>(epoch),
                      hasThk ? "ok" : "na", static_cast<unsigned long long>(thkSnap.epochCalls), thkSnap.lastValue,
                      hasColC ? "ok" : "na", static_cast<unsigned long long>(colCombatSnap.epochCalls), colCombatSnap.lastValue,
                      hasColA ? "ok" : "na", static_cast<unsigned long long>(colAmbSnap.epochCalls), colAmbSnap.lastValue,
                      hasColl ? "ok" : "na", static_cast<unsigned>(collEnabled),
                      static_cast<unsigned>(collPar[0]), static_cast<unsigned>(collPar[1]), static_cast<unsigned>(collPar[2]),
                      FfMtModeName(ffMtSnap.configMode),
                      ffMtSnap.vfxLinesEnabled ? 1 : 0,
                      ffMtSnap.tripwireTripped ? 1 : 0);
        out += lineBuf;

        {
            char ulpHexBuf[768]{};
            (void)FormatFingerprintUlpHexDiff(diff.expected, curFp, ulpHexBuf, sizeof(ulpHexBuf));
            out += "fp_ulp_hex = ";
            out += (ulpHexBuf[0] != '\0') ? ulpHexBuf : "<none>";
            out.push_back('\n');
        }
        {
            auto fbits = [](float v) noexcept -> std::uint32_t {
                std::uint32_t u = 0U;
                std::memcpy(&u, &v, sizeof(u));
                return u;
            };
            std::snprintf(lineBuf, sizeof(lineBuf),
                          "hash_sub = plQ(%08X,%08X,%08X,%08X) emQ(%08X,%08X,%08X,%08X) flinch=%08X stam=%08X frost=%08X(%.6f) hdBrk=%d hasQT=%u qT=%d qAcc=%08X(%.6f)\n",
                          fbits(curSnap.plQuat[0]), fbits(curSnap.plQuat[1]),
                          fbits(curSnap.plQuat[2]), fbits(curSnap.plQuat[3]),
                          fbits(curSnap.emQuat[0]), fbits(curSnap.emQuat[1]),
                          fbits(curSnap.emQuat[2]), fbits(curSnap.emQuat[3]),
                          fbits(curSnap.emHeadFlinchCurHp), fbits(curSnap.plCurStamina),
                          fbits(curSnap.frostcraftGauge), static_cast<double>(curSnap.frostcraftGauge),
                          curSnap.emHeadBreakCount, static_cast<unsigned>(curSnap.hasQuestTimer),
                          curSnap.questElapsedTicks, fbits(curSnap.questTickAccum),
                          static_cast<double>(curSnap.questTickAccum));
            out += lineBuf;
        }

        if (hasRefSnapF) {
            char fieldBuf[768]{};
            (void)FormatSnapshotFieldDiff(refSnaps_[frame], curSnap, fieldBuf, sizeof(fieldBuf));
            out += "fields = ";
            out += (fieldBuf[0] != '\0') ? fieldBuf : "<none>";
            out.push_back('\n');
        }
        out.push_back('\n');

        char snapBuf[768]{};
        if (frame > 0U) {
            if (hasRefSnapPrev) {
                FormatSnapshotSummaryLine(refSnaps_[frame - 1U], snapBuf, sizeof(snapBuf));
                out += "ref[F-1]: ";
                out += snapBuf;
                out.push_back('\n');
            }
            if ((frame - 1U) < refFingerprints_.size()) {
                FormatFingerprintSummaryLine(refFingerprints_[frame - 1U], snapBuf, sizeof(snapBuf));
                out += "ref_fp[F-1]: ";
                out += snapBuf;
                out.push_back('\n');
            }
            if (hasPrevPlaySnap_) {
                FormatSnapshotSummaryLine(prevPlaySnap_, snapBuf, sizeof(snapBuf));
                out += "cur[F-1]: ";
                out += snapBuf;
                out.push_back('\n');
                FormatFingerprintSummaryLine(prevPlayFp_, snapBuf, sizeof(snapBuf));
                out += "cur_fp[F-1]: ";
                out += snapBuf;
                out.push_back('\n');
            }
            out.push_back('\n');
        }

        if (hasRefSnapF) {
            FormatSnapshotSummaryLine(refSnaps_[frame], snapBuf, sizeof(snapBuf));
            out += "ref[F  ]: ";
            out += snapBuf;
            out.push_back('\n');
        }
        if (frame < refFingerprints_.size()) {
            FormatFingerprintSummaryLine(refFingerprints_[frame], snapBuf, sizeof(snapBuf));
            out += "ref_fp[F  ]: ";
            out += snapBuf;
            out.push_back('\n');
        }
        FormatSnapshotSummaryLine(curSnap, snapBuf, sizeof(snapBuf));
        out += "cur[F  ]: ";
        out += snapBuf;
        out.push_back('\n');
        FormatFingerprintSummaryLine(curFp, snapBuf, sizeof(snapBuf));
        out += "cur_fp[F  ]: ";
        out += snapBuf;
        out.push_back('\n');

        // 1-shot read-only Emote / Turn / Camera IIR / Shoulder / DtRing / Clock hex diagnostics (#213/#215)
        {
            char dLine[2048]{};
            if (frame > 0U && hasPrevPlaySnap_) {
                if (hasRefSnapPrev) {
                    (void)FormatEmoteCamDiagDiff(refSnaps_[frame - 1U].diag, prevPlaySnap_.diag, dLine, sizeof(dLine));
                    out += "diag[F-1]: ";
                } else {
                    (void)FormatEmoteCamDiagDiff(prevPlaySnap_.diag, prevPlaySnap_.diag, dLine, sizeof(dLine));
                    out += "cur_diag[F-1]: ";
                }
                out += dLine;
                out.push_back('\n');
            }
            if (hasRefSnapF) {
                (void)FormatEmoteCamDiagDiff(refSnaps_[frame].diag, curSnap.diag, dLine, sizeof(dLine));
                out += "diag[F  ]: ";
            } else {
                (void)FormatEmoteCamDiagDiff(curSnap.diag, curSnap.diag, dLine, sizeof(dLine));
                out += "cur_diag[F  ]: ";
            }
            out += dLine;
            out.push_back('\n');

            auto fbits = [](float v) noexcept -> std::uint32_t {
                std::uint32_t u = 0U;
                std::memcpy(&u, &v, sizeof(u));
                return u;
            };
            char qHex[256]{};
            if (hasRefSnapF) {
                const auto& rq = refSnaps_[frame].plQuat;
                const auto& cq = curSnap.plQuat;
                std::snprintf(qHex, sizeof(qHex),
                              "plQuat_hex[F]: ref=(%08X,%08X,%08X,%08X) cur=(%08X,%08X,%08X,%08X)\n",
                              fbits(rq[0]), fbits(rq[1]), fbits(rq[2]), fbits(rq[3]),
                              fbits(cq[0]), fbits(cq[1]), fbits(cq[2]), fbits(cq[3]));
            } else {
                const auto& cq = curSnap.plQuat;
                std::snprintf(qHex, sizeof(qHex),
                              "plQuat_hex[F]: cur=(%08X,%08X,%08X,%08X)\n",
                              fbits(cq[0]), fbits(cq[1]), fbits(cq[2]), fbits(cq[3]));
            }
            out += qHex;

            // Read-only Animation / SyncBlend Layer-0 diagnostics (F0_pre, F-1, F)
            char aLine[3072]{};
            if (hasF0PreAnimDiag_) {
                (void)FormatAnimDiagDiff(f0PreAnimDiag_, f0PreAnimDiag_, aLine, sizeof(aLine));
                out += "anim[F0_pre]: ";
                out += aLine;
                out.push_back('\n');
            }
            if (frame > 0U && hasPrevPlayAnimDiag_) {
                (void)FormatAnimDiagDiff(prevPlayAnimDiag_, prevPlayAnimDiag_, aLine, sizeof(aLine));
                out += "anim[F-1]: ";
                out += aLine;
                out.push_back('\n');
            }
            if (hasCurPlayAnimDiag_) {
                (void)FormatAnimDiagDiff(curPlayAnimDiag_, curPlayAnimDiag_, aLine, sizeof(aLine));
                out += "anim[F  ]: ";
                out += aLine;
                out.push_back('\n');
            }
        }

        if (frame > 0U && (frame - 1U) < frames_.size()) {
            FormatInputSummaryLine(frames_[frame - 1U], snapBuf, sizeof(snapBuf));
            out += "\ninput[F-1]: ";
            out += snapBuf;
            out.push_back('\n');
        }
        if (frame < frames_.size()) {
            FormatInputSummaryLine(frames_[frame], snapBuf, sizeof(snapBuf));
            out += "input[F  ]: ";
            out += snapBuf;
            out.push_back('\n');
        }

        if (WriteTextFileAtomic(path, out)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Desync report flushed -> %s (F%u)", path.c_str(), frame);
            }
        } else if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Failed to flush desync report: %s", path.c_str());
        }
    } catch (...) {
    }
}


} // namespace tas
