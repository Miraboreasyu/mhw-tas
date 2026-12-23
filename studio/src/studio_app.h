#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS Studio — Main ImGui Application State & Panels
// ============================================================================
#include "studio_ipc_client.h"
#include "tas_tape.h"

#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace studio {

class TasStudioApp {
public:
    TasStudioApp() noexcept = default;
    ~TasStudioApp() noexcept = default;

    void SetStartupOptions(std::uint32_t attachPid,
                           const char* attachSuffix,
                           const char* initialTapePath);
    void Init();
    void Shutdown();
    void TickAndRender();

    bool IsConnected() const noexcept { return ipc_.IsConnected(); }
    std::size_t FrameCount() const noexcept { return frames_.size(); }
    const std::string& StatusMessage() const noexcept { return statusMsg_; }

private:
    struct UndoEntry {
        enum class Kind : std::uint8_t { ReplaceRange, Insert, Delete, Truncate };
        Kind                            kind = Kind::ReplaceRange;
        std::uint32_t                   startFrame = 0U;
        bool                            recomputeEdges = true;
        std::vector<tas::TasFrame>      beforeFrames;
        std::vector<tas::TasFrame>      afterFrames;
        std::vector<tas::TasFrame>      beforeSuffixFrames;
        std::vector<tas::TasTapeMarker> removedMarkers;
    };

    struct BranchSummary {
        std::string                            name;
        bool                                   isAuto           = false;
        std::uint8_t                           autoTag          = 0U;
        std::uint32_t                          totalFrames      = 0U;
        std::uint32_t                          rerecords        = 0U;
        float                                  tapeFps          = 60.0f;
        std::uint64_t                          rngMasterSeed    = 0ULL;
        bool                                   hasRngMasterSeed = false;
        std::string                            branchTag;
        std::string                            parentBranch;
        std::string                            thkPreset;
        std::string                            critMode;
        std::string                            sweetspotMode;
        std::int32_t                           biqSetId       = -1;
        std::string                            biqSetName;
        std::int32_t                           biqEquip       = 0;
        std::int32_t                           biqItemStore   = 0;
        std::vector<tas::TasTapeMarker>        markers;
        bool                                   hasFp          = false;
        std::vector<tas::TasDesyncFingerprint> fps;
        float                                  finalEmHp      = 0.0f;
        float                                  finalHeadBrkHp = 0.0f;
        int                                    finalHeadBrks  = 0;
        int                                    finalPhase     = 0;
        bool                                   finalHasEm     = false;
    };

    struct BackupEntry {
        std::string   backupBase;     // File stem inside tas\backups\ (without .mtas)
        std::string   origTapeName;   // Parsed original tape name
        std::string   timestampLabel; // YYYY-MM-DD HH:MM:SS
        std::uint32_t totalFrames = 0U;
        float         tapeFps     = 60.0f;
        bool          hasFp       = false;
    };

    enum class BiqMatchState : std::uint8_t {
        None           = 0,
        Exact          = 1,
        RemappedByName = 2,
        Mismatch       = 3
    };

    void DetectDefaultTasDir();
    void PollConnectionAndShm();
    void RefreshBetterInqSets(bool forceAutoMatch = false);
    void EvaluateBiqAutoMatch(bool forceResetSelection);
    void FinalizeRemoteLoadUi(const char* loadedTapeName);
    void SyncFramesFromRemote(bool clearUndo = false,
                              std::uint32_t overrideTotal = 0xFFFFFFFFU,
                              const char* overrideTapeName = nullptr);
    void SyncRecordingTailFromRemote(std::uint32_t remoteTotal);
    void SyncOfflineMetaFromRemote(const std::string& remoteName);
    void ScanLocalTapeList();
    void RefreshBranches();
    void ScanBackups();
    bool RestoreBackupEntry(const BackupEntry& bk);
    void LaunchRecordDirect(const char* targetName);
    void RequestRecordWithGuard();
    bool LoadOfflineTapeByName(const char* nameOrPath);
    bool SaveOfflineTapeByName(const char* nameOrPath);
    void HandleHotkeys();
    void SetupDefaultDockLayout(unsigned int dockId);

    // Panels
    void RenderMenuAndToolbar();
    void RenderToolbarBiqAndModals(float uiScale);
    void RenderTelemetryPanel();
    void RenderPianoRollPanel();
    void OpenKbmEditorPopupFromFrame(std::int32_t frameIdx, bool rangeMode);
    void RenderPianoKbmEditorPopup(float uiScale, std::int32_t total);
    void RenderStepAndLatchPanel();
    void RenderRngMarkersDesyncPanel();

    // Frame edit helpers (updates local mirror + pushes RPC + records Undo)
    enum EdgeRecomputeMask : std::uint8_t {
        kEdgeRecomputeNone   = 0U,
        kEdgeRecomputePad    = 1U << 0,
        kEdgeRecomputeHotbar = 1U << 1,
        kEdgeRecomputeKbm    = 1U << 2,
        kEdgeRecomputeMouse  = 1U << 3,
        kEdgeRecomputeAll    = 0x0FU
    };
    void RecomputeEdgesForRange(std::uint32_t firstFrame,
                                std::uint32_t lastFrame,
                                std::uint8_t edgeMask = kEdgeRecomputeAll);
    bool PushFramesRangeToRemote(std::uint32_t startFrame, std::uint32_t count);
    bool ApplyFrameEdit(std::uint32_t startFrame,
                        const std::vector<tas::TasFrame>& newFrames,
                        bool recordUndo = true,
                        bool recomputeEdges = true,
                        std::uint8_t edgeMask = kEdgeRecomputePad);
    bool ApplyInsert(std::uint32_t atFrame,
                     std::uint32_t count,
                     const tas::TasFrame* srcOrNull,
                     bool recordUndo = true,
                     const std::vector<tas::TasTapeMarker>* restoreMarkers = nullptr,
                     bool recomputeEdges = true,
                     const std::vector<tas::TasFrame>* restoreSuffix = nullptr);
    bool ApplyDelete(std::uint32_t atFrame,
                     std::uint32_t count,
                     bool recordUndo = true,
                     bool recomputeEdges = true,
                     const std::vector<tas::TasFrame>* restoreSuffix = nullptr);
    bool ApplyTruncate(std::uint32_t newCount, bool recordUndo = true);
    void PerformUndo();
    void PerformRedo();
    void SetStatusBanner(const std::string& msg, bool isErr = false);
    void TriggerRewindRelative(std::uint32_t deltaFrames);
    void TriggerSaveLoadSlot(std::uint32_t slot, bool isSave);

    std::uint32_t              startupPid_         = 0U;
    std::string                startupSuffix_;
    std::string                startupTapePath_;
    std::string                lastSyncedTapeName_;
    std::uint64_t              lastTailSyncMs_     = 0ULL;
    bool                       hasSyncedOnce_               = false;
    bool                       offlineDirty_                = false;
    bool                       autoConnectPausedBannerShown_ = false;
    int                        ffTargetInput_      = 0;

    StudioIpcClient            ipc_;
    tas::TasShmBody            shm_{};
    bool                       hasShm_             = false;
    bool                       autoConnect_        = true;
    std::uint64_t              lastReconnectMs_    = 0ULL;
    std::uint64_t              lastSyncedEditGen_  = 0ULL;
    int                        manualPidInput_     = 0;

    // Local tape mirror (live-synced when connected, or offline-loaded from disk)
    std::vector<tas::TasFrame>      frames_;
    std::vector<tas::TasTapeMarker> markers_;
    tas::TasTapeMeta                offlineMeta_{};
    std::string                     tasDir_;
    std::vector<std::string>        availableTapes_;
    char                            tapeNameBuf_[64] = "tas_01";
    int                             tapeListFilter_  = 0; // 0=All, 1=Manual, 2=Auto
    bool                            lastAutoRecActive_ = false;

    // Piano-roll selection & editing state
    std::int32_t               selStart_           = 0;
    std::int32_t               selEnd_             = 0;
    std::int32_t               lastEditedFrame_    = 0;
    int                        rerunOffset_        = 60;
    bool                       rerunTurbo_         = true;
    bool                       followPlayhead_     = true;
    bool                       scrollToFrameReq_   = false;
    std::uint32_t              scrollTargetFrame_  = 0U;
    int                        insertCountInput_   = 1;
    int                        slowFactorInput_    = 1;
    int                        questIdInput_       = 0;
    bool                       questIdUserEdited_  = false;

    // Range cam/stick editor inputs
    float                      editLx_             = 0.0f;
    float                      editLy_             = 0.0f;
    float                      editLAngleDeg_      = 0.0f;
    float                      editLMag_           = 0.0f;
    float                      editRx_             = 0.0f;
    float                      editRy_             = 0.0f;
    float                      editRAngleDeg_      = 0.0f;
    float                      editRMag_           = 0.0f;
    int                        stickRampWhich_     = 0;     // 0 = L-Stick, 1 = R-Stick
    float                      stickRampAng0_      = 0.0f;
    float                      stickRampMag0_      = 1.0f;
    float                      stickRampAng1_      = 0.0f;
    float                      stickRampMag1_      = 1.0f;
    std::int32_t               stickPopupFrame_    = -1;
    bool                       stickPopupIsRight_  = false;
    float                      stickPopupX_        = 0.0f;
    float                      stickPopupY_        = 0.0f;
    float                      stickPopupAngleDeg_ = 0.0f;
    float                      stickPopupMag_      = 0.0f;
    bool                       openStickPopupReq_  = false;
    std::int32_t               kbmPopupFrame_      = -1;
    bool                       openKbmPopupReq_    = false;
    bool                       kbmPopupRangeMode_  = false;
    int                        kbmPopupActiveDev_  = 0;
    std::uint16_t              kbmPopupHotbarOn_   = 0U;
    std::uint32_t              kbmPopupPlOn_[4]{};
    std::uint64_t              kbmPopupUiOn_       = 0ULL;
    std::uint32_t              kbmPopupMsPlOn_     = 0U;
    int                        kbmPopupMsPlWheel_  = 0;
    std::uint32_t              kbmPopupMsUiOn_     = 0U;
    int                        kbmPopupMsUiWheel_  = 0;
    int                        kbmPopupActionIdInput_ = 0;
    float                      editCamPitch0_      = 0.0f;
    float                      editCamYaw0_        = 0.0f;
    float                      editCamPitch1_      = 0.0f;
    float                      editCamYaw1_        = 0.0f;
    float                      headAimYawOffDeg_   = 0.0f;
    bool                       headAimYawOnly_     = false;

    // Branches & Milestone Comparison state
    std::vector<BranchSummary> branches_;
    char                       forkNameBuf_[64]    = "tas_01_b2";
    std::string                compareBranchName_;
    std::string                confirmDeleteBranch_;
    std::string                renamingBranch_;
    char                       renameBranchBuf_[64]{};
    int                        branchCmpFrame_     = 0;
    bool                       branchesDirty_      = true;

    // Condition-gated stepping inputs
    int                        condMaxFrames_      = 600;
    int                        condOverchargeF_    = 3;
    int                        condActIdInput_     = 0;
    int                        condPartIdx_        = 0; // 0 = Any part/break, 1..16 = Part 1..16 / Break #1..16

    // Input Latch UI state
    tas::TasShmLatchPod        uiLatch_{};
    float                      latchLAngleDeg_     = 0.0f;
    float                      latchLMag_          = 0.0f;
    float                      latchRAngleDeg_     = 0.0f;
    float                      latchRMag_          = 0.0f;

    // RNG / Marker inputs
    void RefreshSelectedTapeRngHeader(bool force = false);
    void OnTapeSelectionChangedInUi();
    char                       markerNameBuf_[64]  = "p1_hit";
    int                        markerFrameInput_   = 0;
    char                       swspSeqBuf_[64]     = "10110";
    int                        swspSeqEndIdx_      = 0; // 0=loop,1=hold,2=vanilla
    int                        swspRatePct_        = 100;
    char                       thkPresetBuf_[64]   = "fatalis_p1_rv0_sequence";
    char                       critCmdBuf_[128]    = "random 100";
    char                       critRateBuf_[16]    = "auto";
    char                       miraCmdBuf_[256]    = "";
    std::string                cachedTapeRngName_;
    tas::TasTapeMeta           cachedTapeRngMeta_{};
    bool                       hasCachedTapeRng_   = false;

    // Undo / Redo stacks
    std::deque<UndoEntry>      undoStack_;
    std::deque<UndoEntry>      redoStack_;

    // Status bar feedback
    std::string                statusMsg_          = "Ready (waiting for MonsterHunterWorld.exe or open offline .mtas)";
    bool                       statusIsErr_        = false;
    bool                       dockInitialized_    = false;
    float                      measuredToolbarHeight_ = 0.0f;

    // Better-IN-Q loadout picker & cross-user match state
    std::vector<tas::TasIpcBiqSetEntry> biqSets_;
    std::int32_t                        selectedBiqSetId_  = tas::kBiqSetSkip;
    bool                                biqUserPicked_     = false;
    bool                                biqSetsLoadedOnce_ = false;
    BiqMatchState                       biqMatchState_     = BiqMatchState::None;
    std::int32_t                        biqMatchedLocalId_ = -1;
    std::uint64_t                       lastBiqRefreshMs_  = 0ULL;
    std::int32_t                        lastTapeBiqSigId_  = -999;
    std::int32_t                        lastLiveBiqActiveSetId_ = -999;
    std::string                         lastTapeBiqSigName_;
    std::string                         lastTapeBiqSigTapeName_;

    // Safety guardrails: Rec-overwrite protection modal & rolling backup restore
    bool                                openRecGuardModal_  = false;
    char                                recGuardCopyBuf_[64] = "";
    std::string                         recGuardOrigName_;
    std::uint32_t                       recGuardOrigFrames_ = 0U;
    float                               recGuardOrigFps_    = 60.0f;
    bool                                openBackupsModal_   = false;
    std::vector<BackupEntry>            backups_;

    // Launch MHW button state (throttled process probe + 5s click debounce)
    std::uint32_t                       detectedMhwPid_     = 0U;
    std::uint64_t                       lastMhwProbeMs_     = 0ULL;
    std::uint64_t                       lastLaunchMhwMs_    = 0ULL;

    // Rewind failure-log toast tracking
    std::uint32_t                       lastSeenRewindFailCount_    = 0U;
    bool                                rewindFailCountInitialized_ = false;
    bool                                showRewindFailToast_        = false;
    std::string                         rewindFailToastLog_;
};

} // namespace studio
