// ============================================================================
//  MHW:I 15.23 Standalone TAS Studio — Core Lifecycle, Sync & Layout
// ============================================================================
#include "studio_app.h"
#include "studio_helpers.h"

#include "imgui.h"
#include "imgui_internal.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace studio {

namespace {

void SplitMtasDirAndDisplayName(const std::string& fullPath,
                                std::string& outDir,
                                std::string& outDisplayName) {
    outDir.clear();
    outDisplayName.clear();
    const std::size_t sep = fullPath.find_last_of("\\/");
    const std::string parentDir = (sep != std::string::npos) ? fullPath.substr(0U, sep) : std::string();
    const std::string fileName  = (sep != std::string::npos) ? fullPath.substr(sep + 1U) : fullPath;
    const std::string base      = StripMtasExt(fileName);
    if (!parentDir.empty()) {
        const std::size_t psep = parentDir.find_last_of("\\/");
        if (psep != std::string::npos && psep > 0U) {
            const std::string leaf = parentDir.substr(psep + 1U);
            if (::_stricmp(leaf.c_str(), "auto") == 0) {
                outDir         = parentDir.substr(0U, psep);
                outDisplayName = "auto/" + base;
                return;
            }
        }
    }
    outDir         = parentDir;
    outDisplayName = base;
}

} // namespace

void TasStudioApp::SetStartupOptions(std::uint32_t attachPid,
                                     const char* attachSuffix,
                                     const char* initialTapePath) {
    startupPid_      = attachPid;
    startupSuffix_   = attachSuffix ? attachSuffix : "";
    startupTapePath_ = initialTapePath ? initialTapePath : "";
}

void TasStudioApp::DetectDefaultTasDir() {
    if (!startupTapePath_.empty()) {
        const std::size_t sep = startupTapePath_.find_last_of("\\/");
        if (sep != std::string::npos) {
            const std::string dir = startupTapePath_.substr(0U, sep);
            if (DirectoryExists(dir)) {
                tasDir_ = dir;
                return;
            }
        }
    }

    const std::string exeDir = GetExeDirUtf8();
    if (!exeDir.empty()) {
        const std::string nearTas = JoinPath(exeDir, "tas");
        if (DirectoryExists(nearTas)) {
            tasDir_ = nearTas;
            return;
        }
    }

    // Standard Steam install lookup via ProgramFiles(x86) environment variable
    const std::string pf86 = GetEnvUtf8("ProgramFiles(x86)");
    if (!pf86.empty()) {
        const std::string steamTas = pf86 +
            "\\Steam\\steamapps\\common\\Monster Hunter World\\nativePC\\plugins\\mhw_rng\\tas";
        if (DirectoryExists(steamTas)) {
            tasDir_ = steamTas;
            return;
        }
    }

    tasDir_ = ".";
}

void TasStudioApp::Init() {
    DetectDefaultTasDir();
    ScanLocalTapeList();

    if (startupPid_ != 0U) {
        const char* suf = startupSuffix_.empty() ? nullptr : startupSuffix_.c_str();
        if (ipc_.Connect(startupPid_, suf)) {
            detectedMhwPid_ = startupPid_;
            if (ipc_.RemoteInfo().tasDir[0] != '\0') {
                tasDir_ = ipc_.RemoteInfo().tasDir;
                ScanLocalTapeList();
            }
            if (ipc_.RemoteInfo().tapeName[0] != '\0') {
                std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", ipc_.RemoteInfo().tapeName);
            }
            if (ipc_.PollShm(shm_)) {
                hasShm_            = true;
                lastAutoRecActive_ = StudioIpcClient::IsAutoRecActive(shm_);
            }
            SetStatusBanner("Attached to PID " + std::to_string(startupPid_));
            SyncFramesFromRemote(/*clearUndo=*/true);
            RefreshBetterInqSets(/*forceAutoMatch=*/true);
            if (!hasShm_) {
                hasSyncedOnce_ = false;
            }
            return;
        }
        SetStatusBanner("Startup attach failed: " + ipc_.LastError(), true);
    }

    if (!startupTapePath_.empty()) {
        LoadOfflineTapeByName(startupTapePath_.c_str());
    } else if (!availableTapes_.empty()) {
        // Pre-populate tape name with first available manual tape
        const auto firstManual = std::find_if(availableTapes_.begin(), availableTapes_.end(),
                                              [](const std::string& n) { return !IsAutoTapeName(n); });
        const std::string pick = (firstManual != availableTapes_.end())
            ? *firstManual
            : availableTapes_.front();
        std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", pick.c_str());
        LoadOfflineTapeByName(pick.c_str());
    }
}

void TasStudioApp::Shutdown() {
    ipc_.Disconnect();
}

void TasStudioApp::SetStatusBanner(const std::string& msg, bool isErr) {
    statusMsg_   = msg;
    statusIsErr_ = isErr;
}

void TasStudioApp::ScanLocalTapeList() {
    availableTapes_.clear();
    if (tasDir_.empty()) return;

    std::vector<std::string> manualTapes;
    {
        const std::wstring pattern = Utf8ToWide(JoinPath(tasDir_, "*.mtas").c_str());
        WIN32_FIND_DATAW fd{};
        HANDLE hFind = pattern.empty() ? INVALID_HANDLE_VALUE : ::FindFirstFileW(pattern.c_str(), &fd);
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0U) {
                    manualTapes.push_back(StripMtasExt(WideToUtf8(fd.cFileName)));
                }
            } while (::FindNextFileW(hFind, &fd));
            ::FindClose(hFind);
        }
        std::sort(manualTapes.begin(), manualTapes.end());
    }

    std::vector<std::string> autoTapes;
    const std::string autoDir = JoinPath(tasDir_, "auto");
    if (DirectoryExists(autoDir)) {
        const std::wstring pattern = Utf8ToWide(JoinPath(autoDir, "*.mtas").c_str());
        WIN32_FIND_DATAW fd{};
        HANDLE hFind = pattern.empty() ? INVALID_HANDLE_VALUE : ::FindFirstFileW(pattern.c_str(), &fd);
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0U) {
                    const std::string cleanStem = SanitizeTapeStemStudio(WideToUtf8(fd.cFileName).c_str(), 58U);
                    if (!cleanStem.empty()) {
                        autoTapes.push_back("auto/" + cleanStem);
                    }
                }
            } while (::FindNextFileW(hFind, &fd));
            ::FindClose(hFind);
        }
        // Newest auto-recorded runs first (descending timestamp order)
        std::sort(autoTapes.begin(), autoTapes.end(),
                  [](const std::string& a, const std::string& b) { return a > b; });
    }

    availableTapes_.reserve(manualTapes.size() + autoTapes.size());
    availableTapes_.insert(availableTapes_.end(), manualTapes.begin(), manualTapes.end());
    availableTapes_.insert(availableTapes_.end(), autoTapes.begin(), autoTapes.end());
    branchesDirty_ = true;
}

void TasStudioApp::RefreshBranches() {
    ScanLocalTapeList();
    branches_.clear();
    branches_.reserve(availableTapes_.size());
    for (const std::string& name : availableTapes_) {
        BranchSummary bs{};
        bs.name    = name;
        bs.isAuto  = IsAutoTapeName(name);
        bs.autoTag = static_cast<std::uint8_t>(ClassifyAutoTapeTag(name));
        const std::string mtasPath = ResolveMtasPath(tasDir_, name.c_str());
        const std::string fpPath   = ResolveFpPath(tasDir_, name.c_str());

        tas::TasTapeMeta meta{};
        std::vector<tas::TasTapeMarker> mks;
        if (!mtasPath.empty() && tas::LoadTapeMtasHeaderOnly(mtasPath.c_str(), meta, mks, nullptr)) {
            bs.totalFrames      = meta.totalFrames;
            bs.rerecords        = meta.rerecords;
            bs.tapeFps          = (meta.fps >= 30.0f && meta.fps <= 240.0f) ? meta.fps : 60.0f;
            bs.rngMasterSeed    = meta.rngMasterSeed;
            bs.hasRngMasterSeed = meta.hasRngMasterSeed;
            bs.branchTag        = meta.branch;
            bs.parentBranch     = meta.parentBranch;
            bs.thkPreset        = meta.rngThkPreset;
            bs.critMode         = meta.rngCritMode.empty() ? "vanilla" : meta.rngCritMode;
            bs.sweetspotMode    = meta.rngSweetspotMode.empty() ? "vanilla" : meta.rngSweetspotMode;
            bs.biqSetId         = meta.biqSetId;
            bs.biqSetName       = meta.biqSetName;
            bs.biqEquip         = meta.biqEquip;
            bs.biqItemStore     = meta.biqItemStore;
            bs.markers          = std::move(mks);
        }

        if (!fpPath.empty() && FileExists(fpPath)) {
            if (tas::LoadFingerprintsBin(fpPath.c_str(), bs.fps, nullptr) && !bs.fps.empty()) {
                bs.hasFp = true;
                const auto& lastFp = bs.fps.back();
                bs.finalHasEm     = (lastFp.flags & tas::kFpFlagHasEm013) != 0U;
                bs.finalEmHp      = lastFp.emCurHp;
                bs.finalHeadBrkHp = lastFp.emHeadBreakHp;
                bs.finalHeadBrks  = DecodeFpHeadBreaks(lastFp.flags);
                bs.finalPhase     = DecodeFpPhase(lastFp.flags);
                if (bs.totalFrames == 0U) {
                    bs.totalFrames = static_cast<std::uint32_t>(bs.fps.size());
                }
            }
        }
        branches_.push_back(std::move(bs));
    }
    branchesDirty_ = false;
}

void TasStudioApp::ScanBackups() {
    backups_.clear();
    if (tasDir_.empty()) return;
    const std::string bkDir = JoinPath(tasDir_, "backups");
    if (!DirectoryExists(bkDir)) return;

    const std::wstring pattern = Utf8ToWide(JoinPath(bkDir, "*.mtas").c_str());
    WIN32_FIND_DATAW fd{};
    HANDLE h = pattern.empty() ? INVALID_HANDLE_VALUE : ::FindFirstFileW(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) continue;
        const std::string stem = StripMtasExt(WideToUtf8(fd.cFileName));
        BackupEntry be{};
        be.backupBase = stem;
        if (!ParseBackupStemStudio(stem, be.origTapeName, be.timestampLabel)) {
            be.origTapeName   = stem;
            be.timestampLabel = "(manual)";
        }
        const std::string mtasPath = JoinPath(bkDir, stem + ".mtas");
        const std::string fpPath   = JoinPath(bkDir, stem + ".fp.bin");
        be.hasFp = FileExists(fpPath);
        tas::TasTapeMeta meta{};
        std::vector<tas::TasTapeMarker> mks;
        if (tas::LoadTapeMtasHeaderOnly(mtasPath.c_str(), meta, mks, nullptr)) {
            be.totalFrames = meta.totalFrames;
            be.tapeFps     = (meta.fps >= 30.0f && meta.fps <= 240.0f) ? meta.fps : 60.0f;
        }
        backups_.push_back(std::move(be));
    } while (::FindNextFileW(h, &fd) != 0);
    ::FindClose(h);

    // Sort newest timestamp first
    std::sort(backups_.begin(), backups_.end(),
              [](const BackupEntry& a, const BackupEntry& b) {
                  if (a.timestampLabel != b.timestampLabel) return a.timestampLabel > b.timestampLabel;
                  return a.backupBase > b.backupBase;
              });
}

bool TasStudioApp::RestoreBackupEntry(const BackupEntry& bk) {
    if (tasDir_.empty() || bk.backupBase.empty() || bk.origTapeName.empty()) return false;
    const std::string bkDir   = JoinPath(tasDir_, "backups");
    const std::string srcMtas = JoinPath(bkDir, bk.backupBase + ".mtas");
    const std::string srcFp   = JoinPath(bkDir, bk.backupBase + ".fp.bin");
    if (!FileExists(srcMtas)) {
        SetStatusBanner("Backup file missing: " + srcMtas, true);
        return false;
    }

    // Safety first: back up whatever is currently at `<origTapeName>` before restoring!
    (void)BackupExistingTapeOfflineStudio(tasDir_, bk.origTapeName);

    const std::string dstMtas = JoinPath(tasDir_, bk.origTapeName + ".mtas");
    const std::string dstFp   = JoinPath(tasDir_, bk.origTapeName + ".fp.bin");
    if (!CopyFileUtf8(srcMtas, dstMtas)) {
        SetStatusBanner("Failed to restore backup into " + dstMtas, true);
        return false;
    }
    if (FileExists(srcFp)) {
        (void)CopyFileUtf8(srcFp, dstFp);
    } else if (FileExists(dstFp)) {
        (void)DeleteFileUtf8(dstFp);
    }

    std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", bk.origTapeName.c_str());
    ScanLocalTapeList();
    branchesDirty_ = true;
    ScanBackups();

    if (ipc_.IsConnected()) {
        std::string msg;
        if (ipc_.LoadTape(bk.origTapeName.c_str(), &msg)) {
            FinalizeRemoteLoadUi(bk.origTapeName.c_str());
        }
    } else {
        LoadOfflineTapeByName(bk.origTapeName.c_str());
    }
    SetStatusBanner("Restored '" + bk.origTapeName + "' from backup (" + bk.timestampLabel + ", " +
                    std::to_string(bk.totalFrames) + "F)");
    return true;
}

void TasStudioApp::LaunchRecordDirect(const char* targetName) {
    if (!ipc_.IsConnected()) return;
    std::string msg;
    const bool ok = ipc_.StartRecord(targetName, true, static_cast<std::uint32_t>(questIdInput_),
                                     &msg, selectedBiqSetId_);
    if (ok) {
        if (targetName && targetName[0] != '\0') {
            std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", targetName);
        }
        FocusProcessWindow(ipc_.ConnectedPid());
    }
    SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
}

void TasStudioApp::RequestRecordWithGuard() {
    if (!ipc_.IsConnected()) return;
    const std::string clean = SanitizeBranchNameStudio(tapeNameBuf_);
    const std::string checkName = clean.empty() ? std::string("default") : clean;
    const std::string existingPath = ResolveMtasPath(tasDir_, checkName.c_str());
    if (!existingPath.empty() && FileExists(existingPath)) {
        recGuardOrigName_   = checkName;
        recGuardOrigFrames_ = 0U;
        recGuardOrigFps_    = 60.0f;
        tas::TasTapeMeta meta{};
        std::vector<tas::TasTapeMarker> mks;
        if (tas::LoadTapeMtasHeaderOnly(existingPath.c_str(), meta, mks, nullptr)) {
            recGuardOrigFrames_ = meta.totalFrames;
            recGuardOrigFps_    = (meta.fps >= 30.0f && meta.fps <= 240.0f) ? meta.fps : 60.0f;
        }
        const std::string copyName = SuggestCopyTapeNameStudio(tasDir_, checkName);
        std::snprintf(recGuardCopyBuf_, sizeof(recGuardCopyBuf_), "%s", copyName.c_str());
        openRecGuardModal_ = true;
        return;
    }
    LaunchRecordDirect(checkName.c_str());
}

bool TasStudioApp::LoadOfflineTapeByName(const char* nameOrPath) {
    const std::string fullPath = ResolveMtasPath(tasDir_, nameOrPath);
    if (fullPath.empty() || !FileExists(fullPath)) {
        SetStatusBanner("Offline tape not found: " + fullPath, true);
        return false;
    }

    tas::PagedFrameBuffer buf;
    tas::TasTapeMeta meta{};
    std::vector<tas::TasTapeMarker> mks;
    std::string err;
    if (!tas::LoadTapeMtas(fullPath.c_str(), buf, meta, mks, &err)) {
        SetStatusBanner("Load failed: " + err, true);
        return false;
    }

    const std::uint32_t n = buf.size();
    frames_.resize(n);
    for (std::uint32_t i = 0U; i < n; ++i) {
        buf.tryGet(i, frames_[i]);
    }
    offlineMeta_ = std::move(meta);
    markers_     = std::move(mks);
    if (offlineMeta_.questId > 0U) {
        questIdInput_      = static_cast<int>(offlineMeta_.questId);
        questIdUserEdited_ = false;
    }
    undoStack_.clear();
    redoStack_.clear();
    offlineDirty_ = false;
    selStart_ = 0;
    selEnd_   = 0;
    lastEditedFrame_ = 0;
    biqUserPicked_   = false;
    EvaluateBiqAutoMatch(/*forceResetSelection=*/true);

    // Extract directory + logical name (preserving `auto/<stem>` for auto-recorded tapes)
    std::string targetDir;
    std::string splitName;
    SplitMtasDirAndDisplayName(fullPath, targetDir, splitName);
    if (!targetDir.empty() && (tasDir_.empty() || ::_stricmp(targetDir.c_str(), tasDir_.c_str()) != 0)) {
        tasDir_        = targetDir;
        branchesDirty_ = true;
        ScanLocalTapeList();
    }

    std::string displayName;
    if (nameOrPath && IsAutoTapeName(std::string(nameOrPath))) {
        displayName = SanitizeTapeNameStudio(nameOrPath);
    }
    if (displayName.empty()) {
        displayName = splitName;
    }
    std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", displayName.c_str());
    if (IsAutoTapeName(displayName)) {
        const std::string manualStem = SanitizeBranchNameStudio(displayName.c_str());
        if (!manualStem.empty()) {
            std::snprintf(forkNameBuf_, sizeof(forkNameBuf_), "%s", manualStem.c_str());
        }
    }

    char msg[192]{};
    std::snprintf(msg, sizeof(msg), "Loaded offline '%s' (%u frames, %zu markers)",
                  displayName.c_str(), static_cast<unsigned>(n), markers_.size());
    SetStatusBanner(msg, false);
    return true;
}

bool TasStudioApp::SaveOfflineTapeByName(const char* nameOrPath) {
    const std::string fullPath = ResolveMtasPath(tasDir_, nameOrPath);
    if (fullPath.empty()) {
        SetStatusBanner("Empty or invalid tape name", true);
        return false;
    }
    if (nameOrPath && IsAutoTapeName(std::string(nameOrPath)) && !tasDir_.empty()) {
        (void)CreateDirectoryUtf8(JoinPath(tasDir_, "auto"));
    }

    if (frames_.size() > static_cast<std::size_t>(tas::PagedFrameBuffer::kMaxFrames)) {
        SetStatusBanner("Save failed: tape exceeds max frame limit", true);
        return false;
    }

    tas::PagedFrameBuffer buf;
    if (!buf.resize(static_cast<std::uint32_t>(frames_.size()))) {
        SetStatusBanner("Save failed: out of memory allocating frame buffer", true);
        return false;
    }
    for (std::uint32_t i = 0U; i < static_cast<std::uint32_t>(frames_.size()); ++i) {
        buf.setFrame(i, frames_[i]);
    }
    offlineMeta_.totalFrames = buf.size();
    std::string targetDir;
    std::string splitName;
    SplitMtasDirAndDisplayName(fullPath, targetDir, splitName);
    const std::string& backupDir = !targetDir.empty() ? targetDir : tasDir_;
    const std::string cleanBackupName = IsAutoTapeName(splitName)
        ? SanitizeTapeNameStudio(splitName.c_str())
        : SanitizeBranchNameStudio(splitName.c_str());
    if (!cleanBackupName.empty()) {
        (void)BackupExistingTapeOfflineStudio(backupDir, cleanBackupName);
    }
    std::string err;
    if (!tas::SaveTapeMtas(fullPath.c_str(), buf, offlineMeta_, markers_, &err)) {
        SetStatusBanner("Save failed: " + err, true);
        return false;
    }
    offlineDirty_ = false;
    if (!targetDir.empty() && (tasDir_.empty() || ::_stricmp(targetDir.c_str(), tasDir_.c_str()) != 0)) {
        tasDir_ = targetDir;
    }
    if (!splitName.empty()) {
        std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", splitName.c_str());
    }
    branchesDirty_ = true;
    ScanLocalTapeList();
    char msg[192]{};
    std::snprintf(msg, sizeof(msg), "Saved offline '%s' (%u frames)",
                  fullPath.c_str(), static_cast<unsigned>(buf.size()));
    SetStatusBanner(msg, false);
    return true;
}

void TasStudioApp::EvaluateBiqAutoMatch(bool forceResetSelection) {
    const bool conn = ipc_.IsConnected() && hasShm_;
    const bool sameLoadedTape = conn && (std::strcmp(tapeNameBuf_, shm_.tapeName) == 0);
    const bool hasSelectedDiskMeta = hasCachedTapeRng_ && (cachedTapeRngName_ == tapeNameBuf_);

    // When the user picked a different tape in the dropdown without clicking Load yet,
    // preview/match against that selected tape's on-disk header instead of the previously
    // loaded engine tape; once loaded (sameLoadedTape), live SHM reflects Bind-to-Tape edits.
    std::int32_t tapeSetId = -1;
    std::string  tapeSetName;
    if (conn) {
        if (sameLoadedTape) {
            tapeSetId   = shm_.tapeBiqSetId;
            tapeSetName = std::string(shm_.tapeBiqSetName);
        } else if (hasSelectedDiskMeta) {
            tapeSetId   = cachedTapeRngMeta_.biqSetId;
            tapeSetName = cachedTapeRngMeta_.biqSetName;
        } else {
            tapeSetId   = shm_.tapeBiqSetId;
            tapeSetName = std::string(shm_.tapeBiqSetName);
        }
    } else {
        tapeSetId   = offlineMeta_.biqSetId;
        tapeSetName = offlineMeta_.biqSetName;
    }

    const std::uint32_t activeTapeQuestId = conn
        ? ((hasSelectedDiskMeta && cachedTapeRngMeta_.questId > 0U) ? cachedTapeRngMeta_.questId : 0U)
        : ((!frames_.empty() && offlineMeta_.questId > 0U)
               ? offlineMeta_.questId
               : ((hasSelectedDiskMeta && cachedTapeRngMeta_.questId > 0U) ? cachedTapeRngMeta_.questId : 0U));

    biqMatchState_     = BiqMatchState::None;
    biqMatchedLocalId_ = -1;

    if (tapeSetId > 0) {
        bool exactFound = false;
        for (const auto& s : biqSets_) {
            if (s.id == tapeSetId && (tapeSetName.empty() || tapeSetName == s.name)) {
                exactFound         = true;
                biqMatchState_     = BiqMatchState::Exact;
                biqMatchedLocalId_ = s.id;
                break;
            }
        }
        if (!exactFound && !tapeSetName.empty()) {
            std::int32_t matchId = -1;
            int          matchCnt = 0;
            for (const auto& s : biqSets_) {
                if (tapeSetName == s.name) {
                    matchId = s.id;
                    ++matchCnt;
                }
            }
            if (matchCnt == 1 && matchId > 0) {
                biqMatchState_     = BiqMatchState::RemappedByName;
                biqMatchedLocalId_ = matchId;
            } else {
                biqMatchState_     = BiqMatchState::Mismatch;
                biqMatchedLocalId_ = -1;
            }
        } else if (!exactFound) {
            biqMatchState_     = BiqMatchState::Mismatch;
            biqMatchedLocalId_ = -1;
        }
    }

    if (forceResetSelection || !biqUserPicked_) {
        if (biqMatchState_ == BiqMatchState::Exact || biqMatchState_ == BiqMatchState::RemappedByName) {
            selectedBiqSetId_ = biqMatchedLocalId_;
        } else if (biqMatchState_ == BiqMatchState::Mismatch) {
            // Cross-user or missing loadout: NEVER silently auto-equip a wrong local set!
            selectedBiqSetId_ = tas::kBiqSetSkip;
        } else {
            // No loadout recorded in tape (e.g. before Rec -r or pre-#126 AutoRec tape):
            // Default to live activeSet ONLY when it does not belong to a DIFFERENT quest
            // than the selected tape (avoids silently applying a Q66845 loadout onto a Q651 tape!).
            selectedBiqSetId_ = tas::kBiqSetSkip;
            if (conn && shm_.biqActiveSetId > 0) {
                for (const auto& s : biqSets_) {
                    if (s.id == shm_.biqActiveSetId) {
                        const bool questConflict = (activeTapeQuestId > 0U &&
                                                    s.quest > 0 &&
                                                    static_cast<std::uint32_t>(s.quest) != activeTapeQuestId);
                        if (!questConflict) {
                            selectedBiqSetId_ = s.id;
                        }
                        break;
                    }
                }
            }
        }
    }

    // Auto-sync `Q` box from selected Better-IN-Q set's quest when user hasn't manually edited `Q`
    // and no tape with an explicit questId is selected/loaded.
    const bool hasLoadedTapeQuest = (activeTapeQuestId > 0U);
    if (!questIdUserEdited_ && !hasLoadedTapeQuest && selectedBiqSetId_ > 0) {
        for (const auto& s : biqSets_) {
            if (s.id == selectedBiqSetId_ && s.quest > 0) {
                questIdInput_ = static_cast<int>(s.quest);
                break;
            }
        }
    }
}

void TasStudioApp::OnTapeSelectionChangedInUi() {
    RefreshSelectedTapeRngHeader(/*force=*/true);
    if (hasCachedTapeRng_ && cachedTapeRngMeta_.questId > 0U) {
        questIdInput_      = static_cast<int>(cachedTapeRngMeta_.questId);
        questIdUserEdited_ = false;
    }
    biqUserPicked_ = false;
    EvaluateBiqAutoMatch(/*forceResetSelection=*/true);
}

void TasStudioApp::FinalizeRemoteLoadUi(const char* loadedTapeName) {
    // Poll SHM immediately (engine publishes synchronously in TasIpcOp::LoadTape) so
    // `shm_.tapeName` & `shm_.tapeBiqSetId` are never stale before SyncFramesFromRemote.
    if (ipc_.PollShm(shm_)) {
        hasShm_ = true;
    }
    hasSyncedOnce_ = false;
    SyncFramesFromRemote(/*clearUndo=*/true, ipc_.LastRespTotalFrames(), loadedTapeName);
    RefreshSelectedTapeRngHeader(/*force=*/true);
    if (hasCachedTapeRng_ && cachedTapeRngMeta_.questId > 0U) {
        questIdInput_      = static_cast<int>(cachedTapeRngMeta_.questId);
        questIdUserEdited_ = false;
    }
    if (hasShm_) {
        lastTapeBiqSigId_       = shm_.tapeBiqSetId;
        lastTapeBiqSigName_     = std::string(shm_.tapeBiqSetName);
        lastTapeBiqSigTapeName_ = std::string(shm_.tapeName);
        lastLiveBiqActiveSetId_ = shm_.biqActiveSetId;
    }
    biqUserPicked_ = false;
    EvaluateBiqAutoMatch(/*forceResetSelection=*/true);
}

void TasStudioApp::RefreshBetterInqSets(bool forceAutoMatch) {
    lastBiqRefreshMs_ = ::GetTickCount64();
    if (!ipc_.IsConnected()) {
        biqSets_.clear();
        biqSetsLoadedOnce_ = false;
        EvaluateBiqAutoMatch(forceAutoMatch);
        return;
    }
    std::vector<tas::TasIpcBiqSetEntry> fetched;
    if (ipc_.GetBetterInqSets(fetched)) {
        biqSets_           = std::move(fetched);
        biqSetsLoadedOnce_ = true;
    }
    EvaluateBiqAutoMatch(forceAutoMatch);
}

void TasStudioApp::PollConnectionAndShm() {
    const std::uint64_t nowMs = ::GetTickCount64();
    if (!ipc_.IsConnected()) {
        hasShm_            = false;
        biqSetsLoadedOnce_ = false;
        bool probedThisTick = false;
        if (autoConnect_ && (nowMs - lastReconnectMs_) >= 500ULL) {
            lastReconnectMs_ = nowMs;
            const std::uint32_t pid = (startupPid_ != 0U)
                ? startupPid_
                : StudioIpcClient::FindMhwProcessId();
            if (startupPid_ == 0U) {
                detectedMhwPid_ = pid;
                lastMhwProbeMs_ = nowMs;
                probedThisTick  = true;
            }
            if (pid != 0U) {
                if (offlineDirty_) {
                    if (!autoConnectPausedBannerShown_) {
                        autoConnectPausedBannerShown_ = true;
                        SetStatusBanner("MHW detected (PID " + std::to_string(pid) +
                                        ") - auto-connect paused to protect unsaved offline edits (Save or click Attach)");
                    }
                } else {
                    autoConnectPausedBannerShown_ = false;
                    const char* suf = startupSuffix_.empty() ? nullptr : startupSuffix_.c_str();
                    if (ipc_.Connect(pid, suf)) {
                        detectedMhwPid_  = pid;
                        lastLaunchMhwMs_ = 0ULL;
                        if (ipc_.RemoteInfo().tasDir[0] != '\0') {
                            tasDir_ = ipc_.RemoteInfo().tasDir;
                            ScanLocalTapeList();
                        }
                        if (ipc_.RemoteInfo().tapeName[0] != '\0') {
                            std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", ipc_.RemoteInfo().tapeName);
                        }
                        hasSyncedOnce_          = false;
                        biqSetsLoadedOnce_      = false;
                        biqUserPicked_          = false;
                        lastTapeBiqSigId_       = -999;
                        lastLiveBiqActiveSetId_ = -999;
                        lastTapeBiqSigName_.clear();
                        lastTapeBiqSigTapeName_.clear();
                        SetStatusBanner("Connected to MonsterHunterWorld.exe (PID " + std::to_string(pid) + ")");
                    }
                }
            } else {
                autoConnectPausedBannerShown_ = false;
            }
        }
        if (!ipc_.IsConnected() && !probedThisTick &&
            (lastMhwProbeMs_ == 0ULL || (nowMs - lastMhwProbeMs_) >= 1000ULL)) {
            detectedMhwPid_ = StudioIpcClient::FindMhwProcessId();
            lastMhwProbeMs_ = nowMs;
        }
        return;
    }
    detectedMhwPid_  = ipc_.ConnectedPid();
    lastLaunchMhwMs_ = 0ULL;

    if (ipc_.PollShm(shm_)) {
        hasShm_ = true;
        const bool isRec          = (shm_.mode == 1U);
        const bool curAutoRecAct  = StudioIpcClient::IsAutoRecActive(shm_);
        const bool autoRecReset   = hasSyncedOnce_ && lastAutoRecActive_ && curAutoRecAct &&
                                    isRec && (shm_.totalFrames < frames_.size());
        if ((lastAutoRecActive_ && !curAutoRecAct) || autoRecReset) {
            // An AutoRec run just finished or reset and saved to `tas\auto\` -> refresh list immediately
            ScanLocalTapeList();
        }
        lastAutoRecActive_ = curAutoRecAct;

        if (!hasSyncedOnce_) {
            SyncFramesFromRemote(/*clearUndo=*/true);
            RefreshBetterInqSets(/*forceAutoMatch=*/true);
        } else if (isRec) {
            // During live 60Hz recording, tail-append new frames throttled (~8Hz) instead of O(N^2) full resync!
            if (shm_.totalFrames < frames_.size()) {
                SyncFramesFromRemote(/*clearUndo=*/true);
            } else if (shm_.totalFrames > frames_.size() && (nowMs - lastTailSyncMs_) >= 125ULL) {
                lastTailSyncMs_ = nowMs;
                SyncRecordingTailFromRemote(shm_.totalFrames);
            }
        } else if (shm_.tapeEditGen > lastSyncedEditGen_ ||
                   (shm_.tapeEditGen == lastSyncedEditGen_ &&
                    shm_.totalFrames != static_cast<std::uint32_t>(frames_.size()))) {
            const bool pausedRecTail =
                (shm_.mode == 3U) &&
                ((shm_.flags & tas::kShmFlagPausedFromRec) != 0U) &&
                (shm_.totalFrames > frames_.size()) &&
                ((shm_.totalFrames - frames_.size()) <= 64U);
            if (pausedRecTail) {
                SyncRecordingTailFromRemote(shm_.totalFrames);
                if (frames_.size() == static_cast<std::size_t>(shm_.totalFrames)) {
                    const std::string curName = (shm_.tapeName[0] != '\0')
                        ? std::string(shm_.tapeName)
                        : std::string(tapeNameBuf_);
                    SyncOfflineMetaFromRemote(curName);
                }
            } else {
                SyncFramesFromRemote(/*clearUndo=*/true);
            }
        }

        const bool biqOnline = (shm_.flags & tas::kShmFlagBiqConnected) != 0U;
        if (biqOnline && (!biqSetsLoadedOnce_ || (biqSets_.empty() && (nowMs - lastBiqRefreshMs_) >= 5000ULL))) {
            RefreshBetterInqSets(/*forceAutoMatch=*/!biqUserPicked_);
        }

        const std::uint32_t curFailCnt = shm_.rewind.failCount;
        if (!rewindFailCountInitialized_) {
            lastSeenRewindFailCount_    = curFailCnt;
            rewindFailCountInitialized_ = true;
        } else if (curFailCnt > lastSeenRewindFailCount_) {
            lastSeenRewindFailCount_ = curFailCnt;
            char logBuf[65]{};
            std::memcpy(logBuf, shm_.rewind.lastFailLog, sizeof(shm_.rewind.lastFailLog));
            rewindFailToastLog_  = (logBuf[0] != '\0') ? std::string(logBuf) : std::string("rewind_failure.log");
            showRewindFailToast_ = true;
            SetStatusBanner("Rewind failure log written: " + rewindFailToastLog_, true);
        }

        const std::string curTapeBiqName(shm_.tapeBiqSetName);
        const std::string curTapeName(shm_.tapeName);
        if (shm_.tapeBiqSetId != lastTapeBiqSigId_ ||
            curTapeBiqName != lastTapeBiqSigName_ ||
            curTapeName != lastTapeBiqSigTapeName_) {
            lastTapeBiqSigId_       = shm_.tapeBiqSetId;
            lastTapeBiqSigName_     = curTapeBiqName;
            lastTapeBiqSigTapeName_ = curTapeName;
            lastLiveBiqActiveSetId_ = shm_.biqActiveSetId;
            biqUserPicked_          = false;
            RefreshSelectedTapeRngHeader(/*force=*/false);
            EvaluateBiqAutoMatch(/*forceResetSelection=*/true);
        } else if (biqOnline && shm_.biqActiveSetId != lastLiveBiqActiveSetId_) {
            lastLiveBiqActiveSetId_ = shm_.biqActiveSetId;
            if (!biqUserPicked_ && shm_.tapeBiqSetId <= 0) {
                EvaluateBiqAutoMatch(/*forceResetSelection=*/false);
            }
        }
    } else if (!ipc_.IsConnected()) {
        if (hasShm_ && ((shm_.flags & (tas::kShmFlagHasUnsavedEdits | tas::kShmFlagHasUnsavedRec)) != 0U)) {
            offlineDirty_ = true;
        }
        hasShm_                     = false;
        biqSetsLoadedOnce_          = false;
        lastAutoRecActive_          = false;
        lastLiveBiqActiveSetId_     = -999;
        rewindFailCountInitialized_ = false;
        lastSeenRewindFailCount_    = 0U;
        lastTapeBiqSigTapeName_.clear();
        SetStatusBanner(ipc_.LastError(), true);
    }
}

void TasStudioApp::SyncOfflineMetaFromRemote(const std::string& remoteName) {
    if (!remoteName.empty()) {
        std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", remoteName.c_str());
        RefreshSelectedTapeRngHeader(/*force=*/true);
    }

    tas::TasTapeMeta remoteMeta{};
    if (ipc_.IsConnected() && ipc_.GetTapeMeta(remoteMeta)) {
        offlineMeta_ = std::move(remoteMeta);
    } else {
        const bool hasMatchingCached =
            hasCachedTapeRng_ && !remoteName.empty() && (cachedTapeRngName_ == remoteName);
        offlineMeta_ = hasMatchingCached ? cachedTapeRngMeta_ : tas::TasTapeMeta{};
        if (hasShm_ &&
            (shm_.tapeName[0] == '\0' || remoteName.empty() || remoteName == shm_.tapeName)) {
            if (std::isfinite(shm_.tapeFps) && shm_.tapeFps >= 30.0f && shm_.tapeFps <= 240.0f) {
                offlineMeta_.fps = shm_.tapeFps;
            }
            offlineMeta_.f0Anchor     = (shm_.tapeF0Anchor != 0U) ? "ctrl" : "post_load";
            offlineMeta_.biqSetId     = shm_.tapeBiqSetId;
            offlineMeta_.biqSetName   = shm_.tapeBiqSetName;
            offlineMeta_.biqEquip     = shm_.tapeBiqEquip;
            offlineMeta_.biqItemStore = shm_.tapeBiqItemStore;
            offlineMeta_.biqFoodId    = shm_.tapeBiqFoodId;
            offlineMeta_.biqFoodName  = shm_.tapeBiqFoodName;
            if (!hasMatchingCached) {
                if (questIdInput_ > 0) {
                    offlineMeta_.questId = static_cast<std::uint32_t>(questIdInput_);
                }
                if (shm_.masterSeed != 0ULL) {
                    offlineMeta_.rngMasterSeed    = shm_.masterSeed;
                    offlineMeta_.hasRngMasterSeed = true;
                }
                offlineMeta_.rngThkPreset     = shm_.thkPreset;
                offlineMeta_.rngCritMode      = shm_.critMode;
                offlineMeta_.rngCritRate      = shm_.critRate;
                offlineMeta_.rngSweetspotMode = shm_.sweetspotMode;
            }
        }
    }
    offlineMeta_.totalFrames = static_cast<std::uint32_t>(frames_.size());
}

void TasStudioApp::SyncRecordingTailFromRemote(std::uint32_t remoteTotal) {
    if (!ipc_.IsConnected() || remoteTotal <= frames_.size()) return;
    constexpr std::uint32_t kChunk = 2048U;
    std::uint32_t offset = static_cast<std::uint32_t>(frames_.size());
    bool fetchedAny = false;
    while (offset < remoteTotal) {
        const std::uint32_t want = std::min<std::uint32_t>(kChunk, remoteTotal - offset);
        std::vector<tas::TasFrame> batch;
        if (!ipc_.GetFramesRange(offset, want, batch)) {
            return;
        }
        fetchedAny = true;
        if (batch.empty()) break;
        frames_.insert(frames_.end(), batch.begin(), batch.end());
        offset += static_cast<std::uint32_t>(batch.size());
        if (batch.size() < want) break;
    }
    if (!fetchedAny) return;
    const std::uint32_t respTotal = ipc_.LastRespTotalFrames();
    if (frames_.size() == static_cast<std::size_t>(respTotal)) {
        lastSyncedEditGen_ = ipc_.LastRespEditGen();
    } else if (frames_.size() > static_cast<std::size_t>(respTotal)) {
        hasSyncedOnce_     = false;
        lastSyncedEditGen_ = 0ULL;
    }
}

void TasStudioApp::SyncFramesFromRemote(bool clearUndo,
                                        std::uint32_t overrideTotal,
                                        const char* overrideTapeName) {
    if (!ipc_.IsConnected()) return;

    const std::uint32_t total = (overrideTotal != 0xFFFFFFFFU) ? overrideTotal : shm_.totalFrames;
    std::vector<tas::TasFrame> pulled;
    pulled.reserve(total);

    constexpr std::uint32_t kChunk = 2048U;
    std::uint32_t offset = 0U;
    bool fetchedFramesRpc = false;
    while (offset < total) {
        const std::uint32_t want = std::min<std::uint32_t>(kChunk, total - offset);
        std::vector<tas::TasFrame> batch;
        if (!ipc_.GetFramesRange(offset, want, batch)) {
            SetStatusBanner("Frame sync failed: " + ipc_.LastError(), true);
            return;
        }
        fetchedFramesRpc = true;
        if (batch.empty()) break;
        pulled.insert(pulled.end(), batch.begin(), batch.end());
        offset += static_cast<std::uint32_t>(batch.size());
        if (batch.size() < want) break;
    }
    const std::uint32_t framesRespTotal = fetchedFramesRpc ? ipc_.LastRespTotalFrames() : 0U;
    const std::uint64_t framesEditGen   = fetchedFramesRpc ? ipc_.LastRespEditGen() : 0ULL;

    frames_ = std::move(pulled);
    const bool gotMarkers = ipc_.GetMarkers(markers_);
    const std::uint32_t afterMarkersTotal = gotMarkers ? ipc_.LastRespTotalFrames() : 0U;
    const std::uint64_t afterMarkersGen   = gotMarkers ? ipc_.LastRespEditGen() : 0ULL;

    bool pulledComplete = true;
    if (fetchedFramesRpc && frames_.size() != static_cast<std::size_t>(framesRespTotal)) {
        pulledComplete = false;
    }
    if (gotMarkers && frames_.size() != static_cast<std::size_t>(afterMarkersTotal)) {
        pulledComplete = false;
    }
    if (fetchedFramesRpc && gotMarkers && framesEditGen != 0ULL &&
        afterMarkersGen != 0ULL && afterMarkersGen != framesEditGen) {
        pulledComplete = false;
    }

    lastSyncedEditGen_ = pulledComplete
        ? ((framesEditGen != 0ULL) ? framesEditGen
                                   : ((afterMarkersGen != 0ULL) ? afterMarkersGen : shm_.tapeEditGen))
        : 0ULL;
    hasSyncedOnce_                 = true;
    offlineDirty_                  = false;
    autoConnectPausedBannerShown_  = false;

    const std::string remoteName = (overrideTapeName && overrideTapeName[0] != '\0')
        ? std::string(overrideTapeName)
        : (shm_.tapeName[0] ? std::string(shm_.tapeName)
                            : std::string(ipc_.RemoteInfo().tapeName));
    if (clearUndo || (!remoteName.empty() && remoteName != lastSyncedTapeName_)) {
        undoStack_.clear();
        redoStack_.clear();
        lastSyncedTapeName_ = remoteName;
    }

    SyncOfflineMetaFromRemote(remoteName);
    if (!frames_.empty() && !questIdUserEdited_) {
        const std::uint32_t qid = (offlineMeta_.questId > 0U)
            ? offlineMeta_.questId
            : (hasCachedTapeRng_ ? cachedTapeRngMeta_.questId : 0U);
        if (qid > 0U) {
            questIdInput_ = static_cast<int>(qid);
        }
    }
    if (shm_.slowFactor >= 1U) {
        slowFactorInput_ = static_cast<int>(shm_.slowFactor);
    }
    if (!frames_.empty()) {
        const std::int32_t maxIdx = static_cast<std::int32_t>(frames_.size()) - 1;
        selStart_ = std::clamp(selStart_, 0, maxIdx);
        selEnd_   = std::clamp(selEnd_, selStart_, maxIdx);
    } else {
        selStart_ = 0;
        selEnd_   = 0;
    }
}


void TasStudioApp::TriggerRewindRelative(std::uint32_t deltaFrames) {
    if (!ipc_.IsConnected() || !hasShm_) return;
    const std::uint32_t curF    = shm_.curFrame;
    const std::uint32_t oldestF = shm_.rewind.ringOldestFrame;
    const bool          hasGz   = (oldestF != tas::kTasRewindSlotEmpty && shm_.rewind.keyframeCount > 0U);
    if (!hasGz) {
        SetStatusBanner("No rewind keyframes available yet", true);
        return;
    }
    if (curF <= oldestF) {
        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "Already at oldest rewind keyframe (F%u)", oldestF);
        SetStatusBanner(buf, false);
        return;
    }
    std::uint32_t tgtF = (curF > deltaFrames) ? (curF - deltaFrames) : 0U;
    bool clamped = false;
    if (tgtF < oldestF) {
        tgtF    = oldestF;
        clamped = true;
    }
    const bool spliceAfter = (shm_.mode == 1U) || ((shm_.flags & tas::kShmFlagPausedFromRec) != 0U);
    std::string msg;
    const bool ok = ipc_.RewindTo(tgtF, spliceAfter, /*allowRerunFallback=*/false, &msg);
    if (ok) {
        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "Rewind -%uF -> F%u%s%s",
                      deltaFrames, tgtF,
                      clamped ? " [clamped to oldest]" : "",
                      msg.empty() ? "" : (" (" + msg + ")").c_str());
        SetStatusBanner(buf, false);
    } else {
        SetStatusBanner(ipc_.LastError(), true);
    }
}

void TasStudioApp::TriggerSaveLoadSlot(std::uint32_t slot, bool isSave) {
    if (!ipc_.IsConnected() || slot >= tas::kTasRewindSlotCount) return;
    std::string msg;
    const bool ok = isSave
        ? ipc_.SaveStateSlot(slot, nullptr, &msg)
        : ipc_.LoadStateSlot(slot, &msg);
    if (ok) {
        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "%s Slot %u%s",
                      isSave ? "Saved" : "Loaded",
                      static_cast<unsigned>(slot + 1U),
                      msg.empty() ? "" : (" (" + msg + ")").c_str());
        SetStatusBanner(buf, false);
    } else {
        SetStatusBanner(ipc_.LastError(), true);
    }
}

void TasStudioApp::HandleHotkeys() {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput) return;

    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
        PerformUndo();
        return;
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
        PerformRedo();
        return;
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
        if (ipc_.IsConnected()) {
            std::string msg;
            const bool ok = ipc_.SaveTape(tapeNameBuf_, &msg);
            if (ok) {
                ScanLocalTapeList();
                branchesDirty_ = true;
                RefreshSelectedTapeRngHeader(/*force=*/true);
            }
            SetStatusBanner(ok ? ("Saved: " + msg) : ("Save failed: " + ipc_.LastError()), !ok);
        } else {
            SaveOfflineTapeByName(tapeNameBuf_);
        }
        return;
    }

    if (!ipc_.IsConnected()) return;

    if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
        const bool isPaused = hasShm_ && ((shm_.flags & tas::kShmFlagPaused) != 0U);
        std::string msg;
        const bool ok = isPaused ? ipc_.Resume(&msg) : ipc_.Pause(&msg);
        SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
    } else if (ImGui::IsKeyPressed(ImGuiKey_F, true)) {
        std::string msg;
        const bool ok = ipc_.StepFrames(1U, &msg);
        SetStatusBanner(ok ? "+1F" : ipc_.LastError(), !ok);
    } else if (ImGui::IsKeyPressed(ImGuiKey_G, true)) {
        std::string msg;
        const bool ok = ipc_.StepFrames(5U, &msg);
        SetStatusBanner(ok ? "+5F" : ipc_.LastError(), !ok);
    } else if (ImGui::IsKeyPressed(ImGuiKey_H, true)) {
        std::string msg;
        const bool ok = ipc_.StepFrames(10U, &msg);
        SetStatusBanner(ok ? "+10F" : ipc_.LastError(), !ok);
    } else if (ImGui::IsKeyPressed(ImGuiKey_Backspace, true)) {
        const std::uint32_t delta = io.KeyCtrl ? 60U : (io.KeyShift ? 10U : 1U);
        TriggerRewindRelative(delta);
    } else {
        for (std::uint32_t slot = 0U; slot < tas::kTasRewindSlotCount; ++slot) {
            const ImGuiKey key = static_cast<ImGuiKey>(ImGuiKey_F5 + static_cast<int>(slot));
            if (ImGui::IsKeyPressed(key, false)) {
                TriggerSaveLoadSlot(slot, io.KeyShift);
                break;
            }
        }
    }
}

void TasStudioApp::SetupDefaultDockLayout(unsigned int dockId) {
    ImGui::DockBuilderRemoveNode(dockId);
    ImGui::DockBuilderAddNode(dockId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockId, ImGui::GetMainViewport()->WorkSize);

    ImGuiID mainId = dockId;
    ImGuiID leftId = 0U;
    ImGuiID rightId = 0U;
    ImGuiID bottomRightId = 0U;

    ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Left, 0.24f, &leftId, &mainId);
    ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Right, 0.30f, &rightId, &mainId);
    ImGui::DockBuilderSplitNode(rightId, ImGuiDir_Down, 0.48f, &bottomRightId, &rightId);

    ImGui::DockBuilderDockWindow("Telemetry (GS & Fatalis)", leftId);
    ImGui::DockBuilderDockWindow("Frame Piano-Roll", mainId);
    ImGui::DockBuilderDockWindow("Condition Step & Input Latch", rightId);
    ImGui::DockBuilderDockWindow("RNG, Markers & Desync", bottomRightId);
    ImGui::DockBuilderFinish(dockId);
}

void TasStudioApp::TickAndRender() {
    PollConnectionAndShm();
    HandleHotkeys();

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float uiScale     = std::max(0.75f, ImGui::GetFontSize() / 16.0f);
    const float padX        = 8.0f * uiScale;
    const float padY        = 6.0f * uiScale;
    const float minToolbarH = 3.0f * ImGui::GetFrameHeightWithSpacing() + 2.0f * padY + 4.0f * uiScale;
    const float maxToolbarH = std::max(minToolbarH, vp->WorkSize.y * 0.40f);
    const float toolbarHeight = std::clamp(
        (measuredToolbarHeight_ > 0.0f) ? measuredToolbarHeight_ : minToolbarH,
        minToolbarH, maxToolbarH);
    const float statusHeight  = ImGui::GetFrameHeight() + 8.0f * uiScale;

    // Top Transport Toolbar Window (auto-sized to measured content height, DPI-safe)
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x, toolbarHeight));
    const ImGuiWindowFlags topFlags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_NoNavInputs | ImGuiWindowFlags_NoNavFocus;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padX, padY));
    if (ImGui::Begin("##TopToolbar", nullptr, topFlags)) {
        RenderMenuAndToolbar();
        measuredToolbarHeight_ = std::ceil(ImGui::GetCursorPosY() + padY);
    }
    ImGui::End();
    ImGui::PopStyleVar();

    // Central Dockspace Host
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x, vp->WorkPos.y + toolbarHeight));
    ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x, std::max(100.0f, vp->WorkSize.y - toolbarHeight - statusHeight)));
    const ImGuiWindowFlags hostFlags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
        ImGuiWindowFlags_NoDocking;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    if (ImGui::Begin("##DockspaceHost", nullptr, hostFlags)) {
        const ImGuiID dockId = ImGui::GetID("MhwTasStudioDockSpace");
        if (!dockInitialized_) {
            dockInitialized_ = true;
            if (ImGui::DockBuilderGetNode(dockId) == nullptr) {
                SetupDefaultDockLayout(dockId);
            }
        }
        ImGui::DockSpace(dockId, ImVec2(0.0f, 0.0f), ImGuiDockNodeFlags_None);
    }
    ImGui::End();
    ImGui::PopStyleVar(3);

    // 4 Dockable Workspace Panels
    RenderTelemetryPanel();
    RenderPianoRollPanel();
    RenderStepAndLatchPanel();
    RenderRngMarkersDesyncPanel();

    // Bottom Status Bar
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x, vp->WorkPos.y + vp->WorkSize.y - statusHeight));
    ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x, statusHeight));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padX, 4.0f * uiScale));
    if (ImGui::Begin("##BottomStatusBar", nullptr, topFlags)) {
        const ImVec4 col = statusIsErr_
            ? ImVec4(1.0f, 0.40f, 0.40f, 1.0f)
            : ImVec4(0.75f, 0.92f, 0.78f, 1.0f);
        ImGui::TextColored(col, "%s", statusMsg_.c_str());
        const char* hotkeyHint = "Hotkeys: Space=Pause | F/G/H=+1/+5/+10F | Bksp=Rewind | F5-F9=States | Ctrl+Z/Y/S";
        const float hintW      = ImGui::CalcTextSize(hotkeyHint).x;
        const float winW       = ImGui::GetWindowWidth();
        const float hintX      = winW - hintW - padX;
        const float msgEndX    = (ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x) + 16.0f * uiScale;
        if (hintX > msgEndX) {
            ImGui::SameLine(hintX);
            ImGui::TextDisabled("%s", hotkeyHint);
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
}


} // namespace studio
