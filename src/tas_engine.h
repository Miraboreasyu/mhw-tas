#pragma once
// ============================================================================
// MHW:I 15.23 Standalone TAS Engine
// ============================================================================
#include "tas_engine_types.h"
#include "tas_overlay_ui.h"
#include "tas_rewind_engine.h"
#include "dev/tas_engine_dev_state.h"

namespace tas {

class TasEngine {
public:
    static TasEngine& Instance() noexcept;

    bool Init(const MhwRngHostApi* host, MhwRngPluginId selfId) noexcept;
    void Shutdown() noexcept;

    bool IsInitialized() const noexcept { return initialized_.load(std::memory_order_acquire); }
    const MhwRngHostApi* Host() const noexcept { return host_; }
    MhwRngPluginId SelfId() const noexcept { return selfId_; }

    // Event & main-thread tick callbacks forwarded from `mhw_rng` v3.5 host
    void OnWorldEvent(const MhwRngCustomEvent* ev) noexcept;
    void OnHostMainThreadTick(std::uint64_t tickSeq) noexcept;

    // ---- Main-Thread Control API (called from `$rng tas` CLI) ----
    bool StartRecord(const char* tapeNameOrNull,
                     bool viaRestart = false,
                     std::uint32_t questId = 0U,
                     std::int32_t biqSetId = kBiqSetAuto);
    bool StartPlay(const char* tapeNameOrNull,
                   bool viaRestart = false,
                   std::uint32_t questId = 0U,
                   std::int32_t biqSetId = kBiqSetAuto);
    bool Stop();
    bool AbortRecord();
    bool RebaselineFp();

    bool Pause();
    bool Resume();
    bool StepFrames(std::uint32_t count);
    bool StepUntil(const TasCondStepSpec& spec);
    bool CancelStepUntil();
    bool RerunTo(std::uint32_t targetFrame,
                 bool useTurbo = true,
                 std::uint32_t questId = 0U,
                 std::int32_t biqSetId = kBiqSetAuto);
    bool TakeOverRecord(bool startPaused = false, std::uint32_t slowFactor = 0U);

    // Production DX11 Rewind & Savestate Slot API (`RewindTo` falls back to `RerunTo` when enabled)
    bool RewindTo(std::uint32_t targetFrame,
                  bool spliceAfter = false,
                  bool allowRerunFallback = true,
                  std::string* outMsg = nullptr);
    bool SaveStateSlot(std::uint32_t slotIdx,
                       const char* label = nullptr,
                       std::string* outMsg = nullptr);
    bool LoadStateSlot(std::uint32_t slotIdx,
                       std::string* outMsg = nullptr);
    bool ClearRewindRing(bool clearSlots = false);
    bool SetRewindConfig(std::uint32_t budgetMb,
                         std::uint16_t intervalF,
                         std::uint8_t enabledOpt,
                         std::uint8_t diagScanOpt,
                         std::string* outErr = nullptr);
    TasRewindConfig GetRewindConfig() const noexcept { return rewind_.GetConfig(); }
    void GetRewindShmInfo(TasShmRewindInfo& outInfo, std::uint32_t& ioFlags) const noexcept {
        rewind_.FillShmInfo(outInfo, ioFlags);
    }
    std::uint64_t GetMainMoveTicks() const noexcept { return mhMainMoveTicks_.load(std::memory_order_acquire); }
    std::uint32_t GetHook27RechainCount() const noexcept { return hook27RechainCount_.load(std::memory_order_acquire); }

    // Better-IN-Q Loadout query & tape metadata binding
    bool GetBetterInqSetsSnapshot(std::vector<TasIpcBiqSetEntry>& outSets) noexcept;
    bool SetTapeBiqMeta(const TasIpcSetTapeBiqReq& req, std::string* outErr = nullptr);

    // Marker & Hot-Edit API (main thread / paused or idle)
    std::vector<TasTapeMarker> GetMarkersSnapshot() const;
    bool AddOrUpdateMarker(std::uint32_t frame, const char* name, std::string* outErr = nullptr);
    bool DeleteMarker(const char* name, std::string* outErr = nullptr);
    bool EditGetFramesRange(std::uint32_t startFrame, std::uint32_t count, std::vector<TasFrame>& outFrames) const;
    bool EditSetFramesRange(std::uint32_t startFrame, const TasFrame* frames, std::uint32_t count, std::string* outErr = nullptr);
    bool EditInsertFrames(std::uint32_t atFrame, std::uint32_t count, const TasFrame* framesOrNull, std::string* outErr = nullptr);
    bool EditDeleteFrames(std::uint32_t atFrame, std::uint32_t count, std::string* outErr = nullptr);
    bool EditTruncateFrames(std::uint32_t newCount, std::string* outErr = nullptr);
    std::uint32_t CurrentFrame() const noexcept { return curFrame_.load(std::memory_order_acquire); }
    std::uint64_t GetTapeEditGen() const noexcept { return tapeEditGen_.load(std::memory_order_acquire); }
    bool IsIpcRunning() const noexcept { return ipcServer_.IsRunning(); }
    std::string GetShmName() const { return ipcServer_.ShmName(); }
    std::string GetPipeName() const { return ipcServer_.PipeName(); }

    // Turbo Tier-1 fast-forward (`ff` toggle, `ff off`, `ff <frame|marker>`, or `ff -r <tape> [frame|marker]`)
    bool SetFastForward(bool hasTarget, std::uint32_t targetFrame);
    bool SetFastForwardMarker(const char* markerName);
    bool StartFastForwardRestart(const char* tapeNameOrNull,
                                 bool hasTarget,
                                 std::uint32_t targetFrame,
                                 const char* targetMarkerOrNull = nullptr,
                                 std::uint32_t questId = 0U,
                                 std::int32_t biqSetId = kBiqSetAuto);
    bool DisableFastForward();
    // Turbo Tier-2 (Render-Skip) mode & preview interval (16..1000ms, persisted in mhw_tas.ini)
    TasFfMode GetFfMode() const noexcept { return static_cast<TasFfMode>(ffMode_.load(std::memory_order_acquire)); }
    std::uint16_t GetFfPreviewMs() const noexcept { return ffPreviewMs_.load(std::memory_order_acquire); }
    bool IsRenderSkipActive() const noexcept { return renderSkipActive_.load(std::memory_order_acquire); }
    bool IsRenderSkipQueuedThisTick() const noexcept { return renderSkipCtrl_.ShouldSkipQueuedThisTick(); }
    std::uint64_t GetShadowCullSkippedCount() const noexcept { return renderSkipCtrl_.ShadowCullSkippedCount(); }
    std::uint64_t GetDrawModelSkippedCount() const noexcept { return renderSkipCtrl_.DrawModelSkippedCount(); }
    std::uint64_t GetNetworkMoveSkippedCount() const noexcept { return renderSkipCtrl_.NetworkMoveSkippedCount(); }
    std::uint64_t GetMatCbSkippedCount() const noexcept { return renderSkipCtrl_.MatCbSkippedCount(); }
    std::uint64_t GetEffDrawSkippedCount() const noexcept { return renderSkipCtrl_.EffDrawSkippedCount(); }
    std::uint64_t GetInstDrawSkippedCount() const noexcept { return renderSkipCtrl_.InstDrawSkippedCount(); }
    std::uint64_t GetWwiseSkippedCount() const noexcept { return renderSkipCtrl_.WwiseSkippedCount(); }
    std::uint64_t GetWwiseQueue1DropCount() const noexcept { return wwiseQ1DropCount_.load(std::memory_order_acquire); }
    std::uint32_t GetWwiseQueue1MaxUsed() const noexcept { return wwiseQ1MaxUsed_.load(std::memory_order_acquire); }
    std::uint64_t GetWwiseWakeCount() const noexcept { return wwiseWakeCount_.load(std::memory_order_acquire); }
    double GetWwiseWaitMs() const noexcept;
    bool IsWwiseWakeVerified() const noexcept { return wwiseWakeVerified_; }
    bool HasHostThreadFastBypass() const noexcept {
        return host_ != nullptr &&
               host_->structSize >= (offsetof(MhwRngHostApi, PopThreadFastBypass) + sizeof(host_->PopThreadFastBypass)) &&
               host_->PushThreadFastBypass != nullptr &&
               host_->PopThreadFastBypass != nullptr;
    }
    float GetLiveSimFps() const noexcept { return liveSimFps_.load(std::memory_order_acquire); }

    // Deterministic Scope-MT Fast-Forward (`$rng tas ffmt [off|tier1a|tier1b|on|all|vfx|status|reset] [threads]`)
    TasFfMtMode GetFfMtMode() const noexcept { return ffMtCtrl_.ConfigMode(); }
    std::uint32_t GetFfMtRequestedThreads() const noexcept { return ffMtCtrl_.RequestedThreads(); }
    std::uint32_t GetFfMtEffectiveThreads() const noexcept { return ffMtCtrl_.EffectiveThreads(); }
    bool GetFfMtVfxLinesEnabled() const noexcept { return ffMtCtrl_.VfxLinesEnabled(); }
    bool SetFfMtVfxLinesEnabled(bool enable);
    bool IsFfMtActive() const noexcept { return ffMtCtrl_.IsActive(); }
    bool IsFfMtObserverRegistered() const noexcept {
        return ffMtRngObserverHandle_.load(std::memory_order_acquire) != kMhwRngInvalidHandle;
    }
    bool IsFfMtTripwireTripped() const noexcept { return ffMtCtrl_.IsTripwireTripped(); }
    std::uint32_t GetFfMtTripwireRva() const noexcept { return ffMtCtrl_.TripwireRva(); }
    FfMtStatusSnapshot GetFfMtStatusSnapshot() const noexcept { return ffMtCtrl_.Snapshot(); }
    bool IsPatchP1Active() const noexcept {
        return patchP1Applied_.load(std::memory_order_acquire) ||
               patchP1AlreadyPatched_.load(std::memory_order_acquire);
    }
    bool SetFfMtConfig(TasFfMtMode mode, bool updateThreads, std::uint32_t threads, std::string* outErr = nullptr);
    TasFfMt1xMode GetFfMt1xMode() const noexcept { return ffMtCtrl_.Config1xMode(); }
    bool SetFfMt1xMode(TasFfMt1xMode mode, std::string* outErr = nullptr);
    void ResetFfMtTripwire() noexcept;
    std::string FormatFfMtTripDiag(const FfMtTripDiag& diag, bool resolveNonExeModules) const;
#if TAS_UNIT_TESTS_ENABLED
    std::uint32_t GetFfMtActiveScopeMaskForTest() const noexcept { return ffMtScopeState_.ActiveMask(); }
    bool FeedFfMtAutoSampleForTest(const FfMtAutoSample& sample) noexcept;
#endif

#if TAS_DEV_TOOLS
    bool ProfStart(std::uint32_t samplePeriodUs, std::string* outMsg);
    bool ProfStop(std::string* outPath, std::string* outBrief);
    void ProfReset() noexcept;
    bool ProfDump(std::string* outPath, std::string* outBrief);
    bool ProfCaptureLineClasses(std::uint32_t lineIdx, std::string* outMsg);
    bool IsProfEnabled() const noexcept { return prof_.enabled.load(std::memory_order_acquire); }
    std::uint32_t GetProfPeriodUs() const noexcept { return prof_.periodUs.load(std::memory_order_acquire); }
#endif
    bool SetFfMode(TasFfMode mode, std::uint32_t previewMs = 0U, std::string* outErr = nullptr);
    // Exact-fixed-FPS 1/N slow-motion cadence (`1` = normal 1.0x, `2..60` = 1/N speed)
    bool SetSlowMo(std::uint32_t factor);
    // Configurable deterministic fixed target FPS (30..240, e.g. 60, 90, 120, 144, 165, 240)
    float GetTargetFps() const noexcept;
    bool SetTargetFps(float fps, std::string* outErr = nullptr);

    // Frame-0 Sync Barrier via Better-IN-Q
    bool RequestRestart(std::uint32_t questId = 0U,
                        PostRestartAction postAction = PostRestartAction::Pause,
                        std::int32_t biqSetId = kBiqSetAuto);

    // Automated N-consecutive-restart determinism gate (`verify [N] [name] [--ff|--ff-all] [--frames K]`, default N=10)
    bool StartVerify10(const char* tapeNameOrNull,
                       std::uint32_t questId = 0U,
                       std::uint32_t trialCount = 10U,
                       VerifyFfMode ffMode = VerifyFfMode::Off,
                       std::int32_t biqSetId = kBiqSetAuto,
                       std::uint32_t maxFramesOverride = 0U);

    // Tape & Fingerprint Sidecar persistence
    bool SaveTape(const char* tapeNameOrNull, std::string* outPath = nullptr, std::string* outErr = nullptr);
    bool LoadTape(const char* tapeNameOrNull, std::string* outPath = nullptr, std::string* outErr = nullptr);
    bool RenameTape(const char* oldNameOrNull, const char* newName, std::string* outNewClean = nullptr, std::string* outErr = nullptr);

    // Pause-Time Input Latch API
    void SetLatchButtons(std::uint32_t padButtons, bool isPulse,
                         std::uint64_t cmdButtons = 0ULL, bool hasCmdOverride = false);
    void SetLatchStick(float lx, float ly, float rx, float ry, float lt, float rt);
    void SetLatchHotbar(std::uint16_t hotbarMask, bool isPulse);
    void SetLatchCam(float pitch, float yaw, bool enable);
    void ClearLatch();
    TasLatchState GetLatchState() const;

    // Thread-safe UI Command Enqueue & Unified 2D Overlay Integration (`mhw_overlay.dll`)
    void EnqueueUiCmd(const TasPendingCmd& cmd) noexcept;
    std::uint8_t PackEquipFlags() const noexcept;
    std::uint8_t PackEquipFlagsLocked() const noexcept;
    void SetEquipConfig(int applyEquip, int applyLayered, int applyItems, int embedOnRecord) noexcept;
    TasEquipConfigSnapshot GetEquipConfigSnapshot() const noexcept;
    TasOverlayUi& OverlayUi() noexcept { return overlayUi_; }
    const TasOverlayUi& OverlayUi() const noexcept { return overlayUi_; }
    TasHotkeyConfig GetHotkeyConfig() const noexcept;
    bool SetHotkeyConfig(const TasHotkeyConfig& cfg, bool persistIni = true) noexcept;

    // Diagnostics & Hook #0 Heartbeat
    std::uint64_t GetMainTimingTicks() const noexcept { return mainTimingTicks_.load(std::memory_order_acquire); }
    std::uint32_t GetHook0RechainCount() const noexcept { return hook0RechainCount_.load(std::memory_order_acquire); }
    Hook0Health GetHook0Health(std::uint8_t outLiveBytes[8] = nullptr, bool* outHasBytes = nullptr) const noexcept;
    TasStatusSnapshot GetStatusSnapshot();
#if TAS_DEV_TOOLS
    bool RunPhase0Probe(std::string& outReport);
#endif
    std::string GetTasDirectory() const;

    // Persistent config (`mhw_tas.ini`)
    static constexpr std::uint32_t kDefaultAutoSkipCgDelayTicks = 0U;
    static constexpr std::uint32_t kMaxAutoSkipCgDelayTicks = kMaxCgSkipDelayTicks;
    bool GetAutoSkipCg() const noexcept { return autoSkipCg_.load(std::memory_order_acquire); }
    bool SetAutoSkipCg(bool enable);
    std::uint32_t GetAutoSkipCgDelayTicks() const noexcept { return autoSkipCgDelayTicks_.load(std::memory_order_acquire); }
    bool SetAutoSkipCgDelayTicks(std::uint32_t delayTicks);
    bool GetJoinBlockEnabled() const noexcept { return joinBlockEnabled_.load(std::memory_order_acquire); }
    bool SetJoinBlockEnabled(bool enable);
    std::uint8_t GetJoinBlockLockedMask() const noexcept { return joinBlockLockedMask_.load(std::memory_order_acquire); }
    bool GetHubWarmupQuickReset() const noexcept { return hubWarmupQuickReset_.load(std::memory_order_acquire); }
    bool SetHubWarmupQuickReset(bool enable);
    bool GetPlayUlpTolerance() const noexcept { return playUlpTolerance_.load(std::memory_order_acquire); }
    bool SetPlayUlpTolerance(bool enable);
    TasPlayEndMode GetPlayEndMode() const noexcept {
        return static_cast<TasPlayEndMode>(playEndMode_.load(std::memory_order_acquire));
    }
    bool SetPlayEndMode(TasPlayEndMode mode);

    // Hunter-Following Replay Free-Orbit Camera (`$rng tas freecam ...`)
    TasFreeCamConfig GetFreeCamConfig() const noexcept;
    bool SetFreeCamConfig(int enableOpt,
                          int pauseOnlyOpt,
                          int invertYOpt,
                          float mouseSensOpt = 0.0f,
                          float stickSensOpt = 0.0f,
                          float zoomStepOpt = 0.0f,
                          bool resetNow = false,
                          bool persistIni = true);
    bool ResetFreeCamView();
    bool IsFreeCamEnabled() const noexcept { return freeCamEnabled_.load(std::memory_order_acquire); }
    bool IsFreeCamPauseOnly() const noexcept { return freeCamPauseOnly_.load(std::memory_order_acquire); }
    bool IsFreeCamInvertY() const noexcept { return freeCamInvertY_.load(std::memory_order_acquire); }
    bool IsFreeCamDetached() const noexcept { return freeCamDetachedAtomic_.load(std::memory_order_acquire); }
    bool IsFreeCamSimTainted() const noexcept { return freeCamSimTainted_.load(std::memory_order_acquire); }

    // Auto-Record Mode (`tas/auto/`, solo-only, fresh random seed per quest/reset)
    static constexpr std::uint32_t kDefaultAutoRecMaxResets = 20U;
    static constexpr std::uint32_t kMinAutoRecMaxResets = 1U;
    static constexpr std::uint32_t kMaxAutoRecMaxResets = 500U;
    bool GetAutoRecEnabled() const noexcept { return autoRecEnabled_.load(std::memory_order_acquire); }
    bool IsAutoRecActive() const noexcept { return autoRecActiveAtomic_.load(std::memory_order_acquire); }
    std::uint32_t GetAutoRecMaxResets() const noexcept { return autoRecMaxResets_.load(std::memory_order_acquire); }
    bool SetAutoRec(bool enable, std::string* outMsg = nullptr);
    bool SetAutoRecMaxResets(std::uint32_t maxResets);
    bool IsMultiplayerQuestLive() const noexcept;
    static std::vector<std::string> ListTapeNames(const std::string& tasDir);
    std::vector<std::string> ListTapeNames() const { return ListTapeNames(tasDir_); }

    // Generic Weapon Sweetspot ("刃中运") Controller (`$rng tas sweetspot ...`)
    bool SetSweetspotMode(const char* rawSpec, std::string* outAppliedSpec = nullptr, std::string* outErr = nullptr);
    void ResetSweetspotStats();
    void GetSweetspotSnapshot(std::string& outModeStr, SweetspotStats& outStats) const;
    bool IsSweetspotSteeringActive() const noexcept { return sweetspotActive_.load(std::memory_order_acquire); }
    void QueryLiveThkCritSeq(std::uint16_t& outThkSeq, std::uint16_t& outCritSeq) const noexcept;

    using ExecuteJobFn = tas::ExecuteJobFn;
    using UnitGenericMoveFn = tas::UnitGenericMoveFn;
    using UnitGenericSetupFn = tas::UnitGenericSetupFn;
    using UnitOnKillFn = tas::UnitOnKillFn;
    using MtArrayRemovePtrFn = tas::MtArrayRemovePtrFn;
    using MtArrayGrowPtrFn = tas::MtArrayGrowPtrFn;
    using SteamSessionApplyLobbyTypeFn = tas::SteamSessionApplyLobbyTypeFn;
    using WwiseWakeFn = tas::WwiseWakeFn;
    using ProcessExitCallback = tas::ProcessExitCallback;
    using RefFpStatus = tas::TasRefFpStatus;

#if TAS_UNIT_TESTS_ENABLED
    void AttachCustomBetterInqForTest(const BetterINQ_ApiV1& api, BetterINQ_Session session = 1ULL) noexcept;
#if TAS_DEV_TOOLS
    void SetCustomProcessExitForTest(ProcessExitCallback cb, void* userCtx = nullptr) noexcept;
#endif
    void SetHubLoadoutSettleMsForTest(std::uint64_t ms) noexcept { hubLoadoutSettleMs_ = ms; }
    void SetExtBiqHubIdleMsForTest(std::uint64_t ms) noexcept { extBiqHubIdleMs_ = ms; }
    void SetQuestMismatchGraceMsForTest(std::uint64_t ms) noexcept { questMismatchGraceMs_ = ms; }
    std::int32_t GetLastAppliedBiqSetIdForTest() const noexcept { return lastAppliedBiqSetId_.load(std::memory_order_acquire); }
    static std::uint32_t ResetPlayerPersistentBlendWalkActionsForTest(std::uintptr_t exeBase,
                                                                      std::uintptr_t uPlayer) noexcept;
    static std::uint32_t ResetPlayerInactiveAnimSlotsForTest(std::uintptr_t exeBase,
                                                             std::uintptr_t uPlayer,
                                                             std::uint32_t* outNzOver = nullptr,
                                                             std::uint32_t* outActNzOver = nullptr,
                                                             float* outMaxOver = nullptr) noexcept;
    static bool ResetEnemyInactiveAnimSlotsOnlyForTest(std::uintptr_t exeBase,
                                                       std::uintptr_t em,
                                                       std::uint32_t* outInactiveResetCount = nullptr,
                                                       std::uint32_t* outInactiveNzOverCount = nullptr) noexcept;
    static bool ResetActiveEnemiesF0StateForTest(std::uintptr_t exeBase,
                                                 std::uintptr_t exeEnd,
                                                 std::uint32_t* outEnemyCount = nullptr,
                                                 std::uint32_t* outAnimSlotsReset = nullptr,
                                                 std::uint32_t* outAnimNzOver = nullptr,
                                                 std::uint32_t* outPurgedCollNodes = nullptr) noexcept;
    std::uint32_t GetPlayUlpDriftCountForTest() const noexcept { return ulpDriftCount_; }
    std::uint32_t GetFirstPlayUlpDriftFrameForTest() const noexcept { return firstUlpDriftFrame_; }
    static bool ApplyPatchP1ForTest(std::uintptr_t site,
                                    bool& outAppliedByUs,
                                    bool& outAlreadyPatched) noexcept;
    static bool RestorePatchP1ForTest(std::uintptr_t site) noexcept;
    void SimulateGlobalRngObserverForTest(const MhwRngDrawContext* ctx) noexcept;
    static std::uint32_t GetGuiObjEffectDrawDepthForTest() noexcept;
    static std::uint32_t GetVfxUnitMoveDepthForTest() noexcept;
#if TAS_DEV_TOOLS
    static bool CaptureMoveLineCensusForTest(std::uintptr_t exeBase,
                                             std::uintptr_t exeEnd,
                                             prof::MoveLineCensusSnapshot& outSnap) noexcept;
    std::string GetLastClassProfileReportForTest() const;
    void ProfSetEnabledForTest(bool en) noexcept;
    std::uint32_t GetProfLevel2SampleCountForTest(std::size_t l2Idx, std::uint32_t ra2Rva) const;
    bool GetProfLevel2OkForTest(std::size_t idx) const noexcept {
        return (idx < prof::kLevel2SpecCount) ? prof_.l2Ok[idx] : false;
    }
    std::uint32_t GetProfLevel2OkCountForTest() const noexcept { return prof_.l2OkCount; }
    void ProfValidateLevel2ForTest(std::uintptr_t mhMain) noexcept { ProfValidateLevel2(mhMain); }
    void ProfSampleOnceForTest() noexcept { ProfSampleOnce(); }
    void ProfSetMainSlotForTest(std::uintptr_t s1,
                                std::uintptr_t stackLimit,
                                std::uintptr_t stackBase) noexcept {
        prof_.mainStackLimit.store(stackLimit, std::memory_order_release);
        prof_.mainStackBase.store(stackBase, std::memory_order_release);
        prof_.mainSlot.store(s1, std::memory_order_release);
    }
#endif
    void SetUnitMoveLineTargetsForTest(ExecuteJobFn execFn, UnitGenericMoveFn genMoveFn) noexcept {
        testExecuteJobFn_ = execFn;
        testUnitGenericMoveFn_ = genMoveFn;
    }
    void SetUnitMoveLineQueueTargetsForTest(UnitGenericSetupFn setupFn,
                                            UnitOnKillFn onKillFn,
                                            MtArrayRemovePtrFn removeLateFn,
                                            MtArrayGrowPtrFn growArrayFn) noexcept {
        testUnitGenericSetupFn_ = setupFn;
        testUnitOnKillFn_ = onKillFn;
        testMtArrayRemovePtrFn_ = removeLateFn;
        testMtArrayGrowPtrFn_ = growArrayFn;
    }
    void BackdateLastNetMoveMsForTest(std::uint64_t deltaMs) noexcept {
        lastNetMoveMs_ = (lastNetMoveMs_ > deltaMs) ? (lastNetMoveMs_ - deltaMs) : 1ULL;
    }
    void SetSteamSessionApplyLobbyTypeForTest(SteamSessionApplyLobbyTypeFn fn) noexcept {
        testApplyLobbyTypeFn_ = fn;
    }
    void SetWwiseWakeFnForTest(WwiseWakeFn fn) noexcept { testWwiseWakeFn_ = fn; }
    bool IsInActiveSimTickForTest() const noexcept { return inActiveSimTick_.load(std::memory_order_acquire); }
    void SetInActiveSimTickForTest(bool v) noexcept { inActiveSimTick_.store(v, std::memory_order_release); }
    void CaptureRewindPlaybackStateForTest(TasRewindPlaybackState& out) noexcept { CaptureRewindPlaybackState(out); }
    void RestoreRewindPlaybackStateForTest(const TasRewindPlaybackState& st) noexcept { RestoreRewindPlaybackState(st); }
    void InvokeOnMainUpdateTimingForTest(std::uintptr_t mhMain) noexcept { OnMainUpdateTiming(mhMain); }
    static void InvokeHookSMhMainMoveForTest(std::uintptr_t mhMain) noexcept { Hook_SMhMainMove(mhMain); }
    static void InvokeHookSMhPadMoveForTest(std::uintptr_t sMhPad) noexcept { Hook_SMhPadMove(sMhPad); }
    static void InvokeHookSMhMouseMoveForTest(std::uintptr_t sMhMouse) noexcept { Hook_SMhMouseMove(sMhMouse); }
    static void InvokeHookSMhRenderMoveForTest(std::uintptr_t sMhRender) noexcept { Hook_SMhRenderMove(sMhRender); }
    void SetFreeCamMainTidForTest(std::uint32_t tid) noexcept { ffMtMainTid_.store(tid, std::memory_order_release); }
    void SetEngineModeForTest(EngineMode m,
                              bool paused = false,
                              bool pausedFromRec = false,
                              bool pausedFromPlay = false) noexcept {
        mode_.store(static_cast<std::uint8_t>(m), std::memory_order_release);
        paused_.store(paused, std::memory_order_release);
        pausedFromRecording_.store(pausedFromRec, std::memory_order_release);
        pausedFromPlaying_.store(pausedFromPlay, std::memory_order_release);
    }
    void* SwapHookOrigForTest(std::size_t hookIdx, void* newOrig) noexcept {
        return hooks_[hookIdx].SwapOrigForTest(newOrig);
    }
    bool SwapHookShuttingDownForTest(std::size_t hookIdx, bool shuttingDown) noexcept {
        return hooks_[hookIdx].SwapShuttingDownForTest(shuttingDown);
    }
    bool SetLifecycleFlagsForTest(bool init, bool shuttingDown, bool& outPrevInit, bool& outPrevShuttingDown) noexcept {
        outPrevInit = initialized_.exchange(init, std::memory_order_acq_rel);
        outPrevShuttingDown = shuttingDown_.exchange(shuttingDown, std::memory_order_acq_rel);
        return true;
    }
    void ArmRewindCatchupForTest(std::uintptr_t mhMain, std::uint32_t ffTargetFrame) noexcept {
        rewindCatchupActive_ = true;
        rewind_.SetCatchupActive(true);
        ffTargetFrame_.store(ffTargetFrame, std::memory_order_release);
        hasFfTarget_.store(true, std::memory_order_release);
        ApplyTurboState(mhMain, true);
    }
    bool IsRewindCatchupActiveForTest() const noexcept {
        return rewindCatchupActive_ || rewind_.IsCatchupActive();
    }
    bool HasFfTargetForTest() const noexcept {
        return hasFfTarget_.load(std::memory_order_acquire);
    }
    std::vector<TasPendingCmd> DrainPendingCmdsForTest() noexcept;
    void PublishOverlaySnapshotForTest(const TasShmBody& shm,
                                       const TasPadChannel& livePad0,
                                       bool splicedRecording = false,
                                       const TasOverlayExtraStatePod* optExtra = nullptr) noexcept {
        if (optExtra) {
            overlayUi_.PublishSnapshot(shm, livePad0, splicedRecording, optExtra);
        } else {
            TasOverlayExtraStatePod ex{};
            ex.hotkeys = GetHotkeyConfig();
            overlayUi_.PublishSnapshot(shm, livePad0, splicedRecording, &ex);
        }
    }
    void PublishOverlayStudioSnapshotForTest(TasOverlayStudioSnap&& snap) noexcept {
        overlayUi_.PublishStudioSnapshot(std::move(snap));
    }
    void SetTasDirectoryForTest(const std::string& dir) { tasDir_ = dir; }
    void LoadConfigIniForTest() noexcept { LoadConfigIni(); }
    bool SaveConfigIniForTest() const noexcept { return SaveConfigIni(); }
#endif // TAS_UNIT_TESTS_ENABLED

    using AutoRecWatchdogTrigger = tas::AutoRecWatchdogTrigger;
    using AutoRecWatchdogInput = tas::AutoRecWatchdogInput;
    using WaitingControlQuestAction = tas::WaitingControlQuestAction;
    using WaitingControlQuestInput = tas::WaitingControlQuestInput;

    static AutoRecWatchdogTrigger ShouldTriggerAutoRecWatchdog(const AutoRecWatchdogInput& in) noexcept;
    static bool ShouldAbortWaitingControlOnEndedQuest(PostRestartAction postAction,
                                                      bool inQuest,
                                                      bool isLoading,
                                                      bool sawLoadingAfterLeave,
                                                      bool questEnded) noexcept;
    static WaitingControlQuestAction EvaluateWaitingControlQuestMatch(const WaitingControlQuestInput& in) noexcept;
    static std::uint64_t ComputeWaitingLeaveStallLimitMs(bool restartExternalBiq,
                                                         bool preRestartInQuest,
                                                         bool sawRestartActive) noexcept;

    static const char* ModeName(EngineMode m) noexcept;
    static const char* RngModeName(std::uint32_t mode) noexcept;
    static const char* Hook0HealthName(Hook0Health h) noexcept;
    static const char* PostRestartActionName(PostRestartAction a) noexcept;
    static const char* VerifyFfModeName(VerifyFfMode m) noexcept;
    static const char* RefFpStatusName(RefFpStatus s) noexcept;
    static std::string SanitizeTapeName(const char* raw);

private:
    TasEngine() noexcept = default;
    ~TasEngine() noexcept = default;
    TasEngine(const TasEngine&) = delete;
    TasEngine& operator=(const TasEngine&) = delete;

    // 30 Static Hook Trampolines + MIRA RNG Condition Hook & Global Observer
    static void __fastcall Hook_MainUpdateTiming(std::uintptr_t mhMain);
    static void __fastcall Hook_UnitSortMoveLine(std::uintptr_t moveLine,
                                                 std::uintptr_t outJobArray,
                                                 std::uint32_t* outJobCount);
    static void __fastcall Hook_SMhPadMove(std::uintptr_t sMhPad);
    static void __fastcall Hook_SMhKeyboardMove(std::uintptr_t sMhKb);
    static void __fastcall Hook_PlCmdCtrlUpdate(std::uintptr_t cmdCtrl);
    static void __fastcall Hook_CameraMove(std::uintptr_t camUnit);
    static void __fastcall Hook_SMhMouseMove(std::uintptr_t sMhMouse);
    static void __fastcall Hook_ObjColConsumeContacts(std::uintptr_t cpObjCol);
    static void __fastcall Hook_DispatchRenderWorkers(std::uintptr_t sMhRender);
    static void __fastcall Hook_SMhRenderMove(std::uintptr_t sMhRender);
    static std::uint8_t __fastcall Hook_UmbraShadowCull(std::uintptr_t sUmbra,
                                                        std::uintptr_t camData,
                                                        std::uintptr_t shadowData);
    static std::uint8_t __fastcall Hook_UmbraCameraCull(std::uintptr_t sUmbra,
                                                        std::uintptr_t camData);
    static void __fastcall Hook_SMhSceneMove(std::uintptr_t sMhScene);
    static void __fastcall Hook_SMhSpeedTreeMove(std::uintptr_t sMhSpeedTree);
    static void __fastcall Hook_GuiObjEffectDraw(std::uintptr_t guiObjEffect, std::uintptr_t guiDrawCtx);
    static std::uint8_t __fastcall Hook_UmbraShadowCull2(std::uintptr_t sUmbra,
                                                         std::uintptr_t camData,
                                                         std::uintptr_t shadowData);
    static void __fastcall Hook_BaseModelDrawModel(std::uintptr_t model,
                                                   std::uintptr_t cDraw,
                                                   std::uintptr_t modelRes,
                                                   std::uintptr_t matRes,
                                                   std::uintptr_t drawCtx);
    static void __fastcall Hook_SMhInstancingV50(std::uintptr_t sMhInstancing);
    static void __fastcall Hook_NetworkMove(std::uintptr_t sNet);
    static void __fastcall Hook_UnitMoveLine(std::uintptr_t sUnit, std::uint32_t lineIdx);
    static void __fastcall Hook_BaseModelMatCb(std::uintptr_t model,
                                               std::uintptr_t cDraw,
                                               std::uintptr_t drawCtx);
    static void __fastcall Hook_SpeedTreeMatCb(std::uintptr_t tree,
                                               std::uintptr_t cDraw,
                                               std::uintptr_t drawCtx);
    static void __fastcall Hook_EffEmitterDrawA(std::uintptr_t cDraw,
                                                std::uintptr_t arg2,
                                                std::uintptr_t emitter);
    static void __fastcall Hook_EffEmitterDrawB(std::uintptr_t cDraw,
                                                std::uintptr_t arg2,
                                                std::uintptr_t emitter);
    static void __fastcall Hook_InstancingLightCb(std::uintptr_t model,
                                                  std::uintptr_t cDraw,
                                                  std::uintptr_t drawCtx);
    static void __fastcall Hook_SMhWwiseManagerMove(std::uintptr_t sMhWwiseMgr);
    static std::uint8_t __fastcall Hook_WwiseQueue1Push(std::uintptr_t queue, std::uintptr_t req);
    static void __fastcall Hook_SMhMainMove(std::uintptr_t mhMain);
    static void __fastcall Hook_WwiseQueue1Drain(std::uintptr_t queue);
    static void __fastcall Hook_SMhCameraMove(std::uintptr_t sMhCam);
    static void __fastcall Hook_SMhRenderUpdateDynRes(std::uintptr_t sMhRender);
    static void __fastcall OnObjColTieBreakRngPre(const MhwRngDrawContext* ctx,
                                                  MhwRngHookDecision* ioDecision,
                                                  void* userData);
    static void __fastcall OnGlobalRngObserver(const MhwRngDrawContext* ctx, void* userData);

    // Internal main-thread hook bodies
    void OnSMhMainMovePre(std::uintptr_t mhMain) noexcept;
    void OnMainUpdateTiming(std::uintptr_t mhMain) noexcept;
    void CaptureRewindPlaybackState(TasRewindPlaybackState& out) const noexcept;
    void RestoreRewindPlaybackState(const TasRewindPlaybackState& st) noexcept;
    void CancelRewindTransientOnMainThread() noexcept;
    bool ExecuteTakeOverSpliceOnMainThread(std::uintptr_t mhMain, bool startPaused, std::uint32_t reqSlow) noexcept;
    void OnSMhPadMove(std::uintptr_t sMhPad) noexcept;
    void OnSMhKeyboardMove(std::uintptr_t sMhKb) noexcept;
    void OnPlCmdCtrlUpdate(std::uintptr_t cmdCtrl) noexcept;
    void OnCameraMove(std::uintptr_t camUnit) noexcept;
    void OnSMhCameraMove(std::uintptr_t sMhCam) noexcept;
    void OnSMhMouseMove(std::uintptr_t sMhMouse) noexcept;
    void UpdateRenderSkipForTick(bool activeSim,
                                 EngineMode curMode,
                                 bool approachingStop) noexcept;
    void UpdateFfMtForTick(std::uintptr_t mhMain,
                           bool activeSim,
                           EngineMode curMode,
                           bool approachingStop,
                           const FfMtAutoSample* completedAutoSample = nullptr) noexcept;
    bool SyncFfMtTripwireObserverOnMainThread(bool wantRegistered) noexcept;
    bool IsRngTakeoverActiveForFfMt() const noexcept;
    void UpdateLiveSimFpsOnMainThread(bool activeSim) noexcept;
    bool IsFreeCamCaptureEligible(EngineMode curMode) const noexcept;
    bool DoesUiOwnFreeCamInput(bool padOverlayLocked) const noexcept;
    void SyncFreeCamMouseDiscardGateOnMainThread(EngineMode curMode, bool padOverlayLocked) noexcept;
    void ApplyFreeCamConfigOnMainThread(const TasFreeCamConfig& cfg, bool resetNow) noexcept;
    void ResetFreeCamTransientOnMainThread(bool clearSimTaint, bool emitCameraCut) noexcept;
    bool IsActiveTasSimTickForHooks() const noexcept;
    bool ShouldApplyWwiseBackpressure() const noexcept;
    void TryWakeWwiseUpdateThread() noexcept;
    void LogWwiseHealthOnMainThread(const char* tag) noexcept;

    // Engine state helpers (main thread only)
    void ProcessPendingActionOnMainThread(std::uintptr_t mhMain) noexcept;
    void ProcessPendingTailCmdOnMainThread(std::uintptr_t mhMain, const TasPendingCmd& cmd, EngineMode curMode) noexcept;
    void FinalizePreviousActiveSimTick() noexcept;
    bool ComputeRestartEarlyCtrlAnchor(PostRestartAction postAction) const noexcept;
    void BeginRestartSequence(std::uint32_t questId,
                              PostRestartAction postAction,
                              std::int32_t biqSetId = kBiqSetAuto) noexcept;
    std::int32_t ResolveTargetBiqSetIdOnMainThread(PostRestartAction postAct,
                                                   std::int32_t reqSetId,
                                                   const BetterINQ_Status& st,
                                                   std::string* outResolvedName = nullptr,
                                                   std::string* outFailReason = nullptr) noexcept;
    void SnapshotBetterInqIntoTapeMetaOnMainThread(std::int32_t preferredSetId) noexcept;
    void PollRestartWorldState(bool& outInQuest, std::uint32_t& outQuestId, std::uintptr_t& outCurPl) const noexcept;
    void CheckExternalBetterInqRestartDuringRecord(std::uintptr_t mhMain) noexcept;
    void StepRecordingLifecycleOnMainThread(std::uintptr_t mhMain) noexcept;
    void StepAutoRecWatchdogOnMainThread(std::uintptr_t mhMain) noexcept;
    void NotifyManualRecordOverridesAutoRecOnMainThread(const std::string& tapeName) const noexcept;
    bool SaveAutoRecTapeOnMainThread(const char* defaultTag) noexcept;
    void FlushActiveAutoRecOnMainThread(const char* tag, bool saveFrames) noexcept;
    void StepRestartStateMachine(std::uintptr_t mhMain) noexcept;
    void StepRestartStageIssueOnMainThread(std::uintptr_t mhMain, bool inQuest, std::uint32_t curQuestId, std::uintptr_t curPl) noexcept;
    void StepRestartStageHubOnMainThread(std::uintptr_t mhMain, bool inQuest, std::uint32_t curQuestId, std::uintptr_t curPl, bool leaveEv, bool ptrDiff) noexcept;
    void AbortRestartOnMainThread(std::uintptr_t mhMain, const char* abortStatusTag, const char* reasonDetail) noexcept;
    void ExecuteFrame0SyncBarrier(std::uintptr_t mhMain) noexcept;
    void StartVerify10OnMainThread(std::uintptr_t mhMain,
                                   std::uint32_t questId,
                                   std::uint32_t trialCount,
                                   VerifyFfMode ffMode,
                                   std::int32_t biqSetId = kBiqSetAuto,
                                   std::uint32_t maxFramesOverride = 0U) noexcept;
    void AdvanceVerify10Trial(std::uintptr_t mhMain) noexcept;
    void LoadConfigIni() noexcept;
    bool SaveConfigIni() const noexcept;
#if TAS_DEV_TOOLS
    void LoadAutoVerifyJobIni() noexcept;
    void ConsumeAutoVerifyOneshotIni() noexcept;
    void StepAutoVerifyTriggerOnMainThread(std::uintptr_t mhMain) noexcept;
    void TriggerAutoVerifyExitIfArmed(std::uintptr_t mhMain, bool passedAll, const char* reasonTag) noexcept;
#endif

    void EnsureSingleThreadEnabled(std::uintptr_t mhMain) noexcept;
    void RestoreSingleThreadIfSaved(std::uintptr_t mhMain) noexcept;
    void EnsureParallelContactsDisabled(std::uintptr_t mhMain) noexcept;
    void RestoreParallelContactsIfSaved(std::uintptr_t mhMain) noexcept;
    bool ShouldBlockJoinsForCurrentMode() const noexcept;
    void SyncJoinBlockOnMainThread(bool wantBlock) noexcept;
    void RestoreJoinBlocksIfSaved() noexcept;
    void EnsureRngTakeoverEnabled(bool resetEpoch) noexcept;
    void RestoreRngModeIfSaved() noexcept;
    bool SnapshotLiveRngProfile(TasRngProfile& outProfile) const noexcept;
    void SnapshotLiveRngProfileIntoMeta(bool isFrame0Latch) noexcept;
    void SaveUserRngProfileIfNeeded() noexcept;
    bool ApplyRngMetaToLivePluginsOnMainThread(const TasTapeMeta& meta,
                                               bool onlyFillDefaults,
                                               bool emitChatWarnings,
                                               std::string* outAppliedSummary = nullptr) noexcept;
    void ApplyTapeRngFallbackBeforeRecordOnMainThread(const std::string& targetTapeName) noexcept;
    bool ApplyTapeRngDirectOnMainThread(const std::string& tapeNameOrEmpty,
                                        std::string* outSummary = nullptr,
                                        std::string* outErr = nullptr) noexcept;
    void ApplyTapeRngProfileOnMainThread(bool emitChatWarnings = true) noexcept;
    void RestoreUserRngProfileIfSaved() noexcept;
    void ResetRngPluginsRuntimeOnMainThread() noexcept;
    void SnapshotLiveEquipIntoMetaOnMainThread() noexcept;
    void ApplyTapeItemsEarlyOnMainThread() noexcept;
    bool ApplyTapeEquipBeforeDepartOnMainThread(bool isInHub) noexcept;
    bool PollEmbeddedHubSettleOnMainThread(std::uintptr_t curPl, std::uint64_t nowMs) noexcept;
    void EnsureTapeEquipEarlyOnMainThread(std::uintptr_t curPl, bool isLoading, bool inQuest, std::uint32_t questId) noexcept;
    void ApplyTapeEquipOnMainThread(bool keepPersistForWarmup = false) noexcept;
    void RestoreTapeEquipOnMainThread(const char* reasonTag, bool allowVisualReload = true) noexcept;
    void PollScratchEquipExitOnMainThread() noexcept;
    bool StampCurrentEquipToTapeOnMainThread(const char* cleanNameOrEmpty, std::string* outErr = nullptr) noexcept;
    bool StampEquipFromBiqSetOnMainThread(std::int32_t setIdOrAuto,
                                          const char* cleanNameOrEmpty,
                                          std::string* outErr = nullptr) noexcept;
    bool ClearEmbeddedEquipFromTapeOnMainThread(const char* cleanNameOrEmpty, std::string* outErr = nullptr) noexcept;
    void ApplySweetspotConfig(const SweetspotConfig& cfg, bool resetStats) noexcept;
    void SaveUserShortcutPageIfNeeded() noexcept;
    void RestoreUserShortcutPageIfSaved() noexcept;
    void SnapshotInitialUiStateIntoMeta() noexcept;
    void ApplyTapeInitialUiState() noexcept;
    void SaveUserTurboSettingsIfNeeded(std::uintptr_t mhMain) noexcept;
    void ApplyTurboState(std::uintptr_t mhMain, bool enable) noexcept;
    void ApplyPauseRegisters(std::uintptr_t mhMain, bool freeze, std::int32_t stepCount) noexcept;
    void RestoreAllEngineOverrides(std::uintptr_t mhMain) noexcept;
    void ResetInputPlaybackTrackers() noexcept;
    void BuildLatchFrame(TasFrame& outFrame) noexcept;
    void DisarmLatchPulsesAfterTick() noexcept;
    void AutoSaveRecordedTapeOnMainThread(const char* reasonTag, bool forceSave = false) noexcept;
    bool SaveTapeOnMainThread(const std::string& cleanNameOrEmpty) noexcept;
    bool LoadTapeOnMainThread(const std::string& cleanName, std::string* outErr = nullptr) noexcept;
    bool RebaselineFpOnMainThread(std::string* outMsg = nullptr, std::string* outErr = nullptr) noexcept;
    void WriteVerify10ReportFile(bool announceToChat = false, const char* statusLabel = nullptr) noexcept;
    void WriteDesyncLastFile(std::uint32_t frame,
                             const TasFingerprintDiff& diff,
                             const TasDesyncFingerprint& curFp,
                             const TasTelemetrySnapshot& curSnap) noexcept;
    bool ResolveMarkerFrameLocked(const char* markerName, std::uint32_t& outFrame) const noexcept;
    bool ShouldUseTurboForVerifyTrial(std::uint32_t trialZeroBased) const noexcept;
    bool CheckCanEnableFastForward(EngineMode curM, bool asyncChat) const noexcept;
    bool ShouldBlockLiveInputDuringRestart(EngineMode curMode) const noexcept;
    struct PreFrame0CgPolicy {
        bool          autoSkip        = true;
        std::uint32_t delayTicks      = 0U;
        bool          allowManualSkip = false;
    };
    bool IsAutoSkipCgEffective() const noexcept;
    PreFrame0CgPolicy ResolvePreFrame0CgPolicy(EngineMode curMode) const noexcept;
    bool PollPreFrame0SkippableCgOnMainThread(std::uint64_t tick,
                                              char& outCgPath,
                                              std::uint32_t& outQuestId,
                                              bool& outInQuest) noexcept;
    void CheckAndWarnNativeChatOpenOnMainThread() noexcept;
    std::string BuildTapeBasePath(const char* nameOrNull) const;

    using RestartStage = tas::TasRestartStage;
    RestartStage GetRestartStage() const noexcept { return static_cast<RestartStage>(restartStage_.load(std::memory_order_acquire)); }
    void SetRestartStage(RestartStage st) noexcept { restartStage_.store(static_cast<std::uint8_t>(st), std::memory_order_release); }
    PostRestartAction GetPostRestartAction() const noexcept { return static_cast<PostRestartAction>(postRestartAction_.load(std::memory_order_acquire)); }
    void SetPostRestartAction(PostRestartAction act) noexcept { postRestartAction_.store(static_cast<std::uint8_t>(act), std::memory_order_release); }

    // IPC server helpers (called on main sim thread)
    static void DispatchIpcRpcStatic(TasIpcRpcInvocation& inv, void* userCtx) noexcept;
    static void OnIpcRpcTimeoutStatic(TasIpcOp op, std::uint32_t timeoutMs, void* userCtx) noexcept;
    void OnIpcRpcTimeoutFromPipeThread(TasIpcOp op, std::uint32_t timeoutMs) noexcept;
    void DispatchIpcRpcOnMainThread(TasIpcRpcInvocation& inv) noexcept;
    void PublishShmOnMainThread(const TasTelemetrySnapshot* optFreshSnap,
                                const TasDesyncFingerprint* optNewFp,
                                bool forcePublish) noexcept;
    TasOverlayExtraStatePod BuildOverlayExtraStatePodOnMainThread() noexcept;
    void PublishOverlayStudioSnapOnMainThread(bool forcePublish) noexcept;
    void RefreshOverlayTapeAndBackupListsOnMainThread() noexcept;
    void RefreshOverlayBiqSetsOnMainThread() noexcept;
    void ClearEditUndoStacksOnMainThread() noexcept;
    void PushEditUndoOnMainThread(TasEditUndoEntry&& entry) noexcept;
    bool PerformUndoOnMainThread() noexcept;
    bool PerformRedoOnMainThread() noexcept;
    void CancelCondStepInternal() noexcept;
    void EvaluateCondStepAfterTick(const TasTelemetrySnapshot& curSnap, EngineMode curMode) noexcept;
    bool IsHotEditAllowedLocked(std::string* outErr) const;
    void SetKernelAutoReseedSuppressed(bool suppressed) noexcept;
    bool RollRandomMasterSeedIfAutoReseedEnabledOnMainThread(const char* reasonTag) noexcept;
    bool RollAutoRecRandomSeedOnMainThread(const char* reasonTag) noexcept;
    bool CheckMultiplayerQuestNow(bool inQuest,
                                  std::uint32_t* outMembers = nullptr,
                                  bool* outIsGuest = nullptr,
                                  bool allowPlayerUnitScan = true,
                                  char* outDiagBuf = nullptr,
                                  std::size_t diagBufSz = 0U) const noexcept;

    using PendingCmdKind = tas::TasPendingCmdKind;
    using PendingCmd = tas::TasPendingCmd;
    using RefFpStatus = tas::TasRefFpStatus;

    void EnqueuePendingCmd(const PendingCmd& cmd);

    const MhwRngHostApi* host_ = nullptr;
    MhwRngPluginId selfId_ = 0U;
    std::uintptr_t exeBase_ = 0U;
    std::uintptr_t exeEnd_ = 0U;
    std::atomic<bool> initialized_{ false };
    std::atomic<bool> shuttingDown_{ false };

    mutable std::mutex hook0Mx_; // Strictly leaf mutex serializing Watchdog/Shutdown hooks_[0] vs GetHook0Health
    mutable std::mutex hook27Mx_; // Strictly leaf mutex serializing Watchdog/Shutdown hooks_[27] (sMhMain::move)
    AtomicDetour hooks_[addr::kHookCount];
    std::atomic<std::uint32_t> installedHookMask_{ 0U };
    BetterInqClient betterInq_;
    TasRewindEngine rewind_;

    // Hot-path lock-free flags & Hook #0 liveness watchdog counters
    std::atomic<std::uint8_t> mode_{ static_cast<std::uint8_t>(EngineMode::Idle) };
    std::atomic<bool> determinismActive_{ false };
    std::atomic<bool> inActiveSimTick_{ false };
    std::atomic<bool> hasActiveInjectFrame_{ false };
    std::atomic<bool> hasUnsavedRecording_{ false };
    std::atomic<bool> hasUnsavedEdits_{ false };
    std::atomic<bool> restartInProgress_{ false };
    std::atomic<bool> autoSkipCg_{ true };
    std::atomic<std::uint32_t> autoSkipCgDelayTicks_{ kDefaultAutoSkipCgDelayTicks };
    std::atomic<bool> joinBlockEnabled_{ true };
    std::atomic<std::uint8_t> joinBlockLockedMask_{ 0U };
    std::atomic<bool> autoRecEnabled_{ false };
    std::atomic<bool> autoRecActiveAtomic_{ false };
    std::atomic<std::uint32_t> autoRecMaxResets_{ kDefaultAutoRecMaxResets };
    std::atomic<bool> paused_{ false };
    std::atomic<bool> pausedFromRecording_{ false };
    std::atomic<bool> pausedFromPlaying_{ false };
    std::atomic<bool> turboActive_{ false };
    std::atomic<std::uint8_t> ffMode_{ static_cast<std::uint8_t>(TasFfMode::RenderSkip) };
    std::atomic<std::uint16_t> ffPreviewMs_{ kTasFfPreviewDefaultMs };
    std::atomic<bool> renderSkipActive_{ false };
    std::atomic<float> liveSimFps_{ 0.0f };
    std::atomic<bool> hasFfTarget_{ false };
    std::atomic<std::uint32_t> ffTargetFrame_{ 0U };
    std::atomic<std::uint32_t> slowFactor_{ 1U };
    std::atomic<float> configuredTargetFps_{ 60.0f };
    std::atomic<float> targetFps_{ 60.0f };
    std::atomic<std::uint32_t> curFrame_{ 0U };
    std::atomic<std::uint32_t> frameCount_{ 0U };
    std::atomic<std::uint32_t> recFpCount_{ 0U };
    std::atomic<std::uint32_t> refFpCount_{ 0U };
    MhwRngHookHandle objColRngHookHandle_ = kMhwRngInvalidHandle;
    std::atomic<std::uint8_t> restartStage_{ static_cast<std::uint8_t>(RestartStage::None) };
    std::atomic<std::uint8_t> postRestartAction_{ static_cast<std::uint8_t>(PostRestartAction::Pause) };
    std::atomic<bool> latchReleasePending_{ false };
    std::atomic<bool> externalPauseWarned_{ false };
    std::atomic<bool> hasFirstDivergence_{ false };
    std::atomic<bool> verify10Active_{ false };
    std::atomic<std::uint32_t> verify10Trial_{ 0U };
    std::atomic<std::uint32_t> verify10TotalTrials_{ 10U };
    std::atomic<std::uint32_t> verify10Passed_{ 0U };
    std::atomic<bool> isMultiplayerQuestLive_{ false };
#if TAS_DEV_TOOLS
    std::atomic<bool> autoVerifyArmed_{ false };
#endif
    std::atomic<std::uintptr_t> cachedMhMain_{ 0U };
    std::atomic<std::uintptr_t> cachedMainCmdCtrl_{ 0U };
    std::atomic<std::uintptr_t> cachedActiveCam_{ 0U };
    std::atomic<std::uint64_t> mainTimingTicks_{ 0ULL };
    std::atomic<std::uint64_t> mhMainMoveTicks_{ 0ULL };
    std::atomic<std::uint64_t> simTickCounter_{ 0ULL };
    std::atomic<std::uint64_t> lastMainCmdCtrlTick_{ 0ULL };
    std::atomic<std::uint32_t> worldLeaveEvents_{ 0U };
    std::atomic<std::uint32_t> worldEnterEvents_{ 0U };
    std::atomic<std::uint32_t> watchdogInFlight_{ 0U };
    std::atomic<std::uint32_t> watchdogStallTicks_{ 0U };
    std::atomic<std::uint32_t> hook0RechainCount_{ 0U };
    std::atomic<std::uint32_t> watchdogMoveStallTicks_{ 0U };
    std::atomic<std::uint32_t> hook27RechainCount_{ 0U };

    // Sim-thread owned runtime state (only mutated on main sim thread or under stateMx_ when idle)
    mutable std::mutex stateMx_;
    mutable std::mutex configIniMx_;
    std::vector<PendingCmd> pendingCmds_;
    TasLatchState latch_{};
    std::string tapeName_ = "default";
    std::string tasDir_;
    TasTapeMeta tapeMeta_{};
    std::vector<TasTapeMarker> tapeMarkers_;
    PagedFrameBuffer frames_;
    std::vector<TasDesyncFingerprint> recFingerprints_;
    std::vector<TasDesyncFingerprint> refFingerprints_;
    std::vector<TasTelemetrySnapshot> recSnaps_;
    std::vector<TasTelemetrySnapshot> refSnaps_;

    // 8-byte aligned POD structures grouped cleanly to avoid MSVC C4324 padding warnings
    TasFrame recTickFrame_{};
    TasFrame activeInjectFrame_{};
    TasFingerprintDiff firstDivergence_{};
    TasDesyncFingerprint prevPlayFp_{};
    TasTelemetrySnapshot prevPlaySnap_{};
    TasDesyncFingerprint verify10RefAnchorA_{};
    TasDesyncFingerprint verify10RefArena_{};
    TasDesyncFingerprint verify10CurAnchorA_{};
    TasDesyncFingerprint verify10CurArena_{};
    TasTelemetrySnapshot verify10RefAnchorASnap_{};
    TasTelemetrySnapshot verify10RefArenaSnap_{};
    TasTelemetrySnapshot verify10CurAnchorASnap_{};
    TasTelemetrySnapshot verify10CurArenaSnap_{};
    std::vector<TasDesyncFingerprint> verify10RefStream_;
    std::vector<TasDesyncFingerprint> verify10CurStream_;
    std::vector<TasTelemetrySnapshot> verify10RefSnaps_;
    std::vector<TasTelemetrySnapshot> verify10CurSnaps_;
    TasAnimDiag f0PreAnimDiag_{};
    TasAnimDiag prevPlayAnimDiag_{};
    TasAnimDiag curPlayAnimDiag_{};
    TasAnimDiag verify10RefF0PreAnimDiag_{};
    TasAnimDiag verify10CurF0PreAnimDiag_{};
    std::vector<TasAnimDiag> verify10RefAnimDiags_;
    std::vector<TasAnimDiag> verify10CurAnimDiags_;
    std::vector<std::string> verify10ReportLines_;
    std::string verify10RefFpDetail_;

    std::uint64_t slowCadenceTick_ = 0ULL;
    std::uint64_t virtualBaseMs_ = 0ULL;
    std::uint64_t virtualSimFrames_ = 0ULL;
    std::uint64_t watchdogLastMainTicks_ = 0ULL;
    std::uint64_t watchdogLastMoveTicks_ = 0ULL;
    std::uint64_t lastPadTick_ = 0ULL;
    std::uint64_t lastKbTick_ = 0ULL;
    std::uint64_t lastMouseTick_ = 0ULL;
    std::uint64_t lastCmdTick_ = 0ULL;
    std::uint64_t lastCamTick_ = 0ULL;
    std::uintptr_t preRestartPlayerPtr_ = 0U;
    std::uint64_t restartStartMs_ = 0ULL;
    std::uint64_t restartInactiveMs_ = 0ULL;
    std::uint64_t restartReqId_ = 0ULL;
    std::uint64_t restartCmdIssuedMs_ = 0ULL;
    std::uint64_t restartNextRetryMs_ = 0ULL;
    std::uint64_t verify10TrialStartMs_ = 0ULL;
    std::uint64_t lastAutoSkipPulseTick_ = 0ULL;
    std::uint64_t lastSkippableCgPollTick_ = 0ULL;
    std::uint64_t lastNetMoveMs_ = 0ULL; // main-thread Hook #19 online-lobby 10Hz throttle clock
#if TAS_DEV_TOOLS
    std::uint64_t autoVerifyReadySinceMs_= 0ULL;
#endif
#if TAS_DEV_TOOLS
    AutoVerifyJobConfig autoVerifyJob_{};
    tas::ProcessExitCallback customExitCb_ = nullptr;
    void* customExitCtx_ = nullptr;
#endif

    float padHoldSec_[2][32]{};
    float kbmHoldSec_[addr::kKbActionHoldCount]{};

    std::uint32_t watchdogRechainAttempts_ = 0U;
    std::uint32_t watchdogHook27RechainAttempts_ = 0U;
    std::uint32_t postRestartFfTargetFrame_ = 0xFFFFFFFFU;
    std::uint32_t lastActiveFrame_ = 0U;
    std::uint32_t waitingControlPlTicks_ = 0U;
    std::uint32_t f0DispState_ = 0U;
    std::int32_t f0QuestTicks_ = 0;
    std::uint32_t f0WaitTicks_ = 0U;
    std::uint32_t savedThreadNum_ = 0U;
    std::uint32_t savedReqThreadNum_ = 0U;
    std::uint32_t savedRngMode_ = kMhwRngModeSelective;
    std::uint32_t savedUserShortcutPage_ = 0U;
    std::uint32_t savedUserArenaShortcutPage_ = 0U;
    float savedFpsLimit_ = 60.0f;
    std::uint32_t savedSwapInterval_ = 1U;
    std::uint32_t virtualBaseWallFrame_ = 0U;
    std::uint32_t latchPrevPadOn_ = 0U;
    std::uint32_t restartQuestId_ = 0U;
    std::uint32_t preRestartLeaveSeq_ = 0U;
    std::uint32_t preRestartEnterSeq_ = 0U;
    std::int32_t restartCmdResult_ = BETTERINQ_PENDING;
    std::uint32_t restartRetryCount_ = 0U;
    std::uint32_t restartAbortRetryCount_= 0U;
    std::uint32_t verify10TargetFrames_ = 120U;
    std::uint32_t verify10ArenaFrame_ = 0xFFFFFFFFU;
    std::uint32_t verify10RefArenaFrame_ = 0xFFFFFFFFU;
    std::uint32_t verify10CurArenaFrame_ = 0xFFFFFFFFU;
    std::uint32_t verify10RefFpMatchedFrames_ = 0U;
    std::uint32_t verify10RefFpTotalFrames_ = 0U;
    std::uint32_t verify10RefFpFirstDiffFrame_ = 0U;
    std::uint32_t lastAutoSkipLogQuest_ = 0U;
    std::uint32_t lastSkippableCgQuestId_ = 0U;
    std::uint32_t preF0CgSkippableTicks_ = 0U;
    std::uint32_t preF0CgCurTickIndex_ = 0U;
    std::uint32_t preF0CgManualSkipDelayTicks_ = 0U;
    std::uint32_t restartTapeCgSkipDelayTicks_ = 0U;
    std::atomic<bool> hubWarmupQuickReset_{ true };
    std::atomic<bool> playUlpTolerance_{ true };
    std::atomic<std::uint8_t> playEndMode_{ static_cast<std::uint8_t>(TasPlayEndMode::Pause) };
    struct FreeCamUnitMaskEntry {
        std::uintptr_t unit   = 0U;
        std::uint32_t  mask54 = 0U;
        std::uint32_t  pad0   = 0U;
    };
    std::atomic<bool>  freeCamEnabled_{ false };
    std::atomic<bool>  freeCamPauseOnly_{ false };
    std::atomic<bool>  freeCamInvertY_{ false };
    std::atomic<float> freeCamMouseSens_{ kFreeCamDefaultMouseSens };
    std::atomic<float> freeCamStickSens_{ kFreeCamDefaultStickSens };
    std::atomic<float> freeCamZoomStep_{ kFreeCamDefaultZoomStep };
    std::atomic<bool>  freeCamDetachedAtomic_{ false };
    std::atomic<bool>  freeCamSimTainted_{ false };
    // Main-thread owned FreeCam runtime state (NEVER touch off main thread!)
    TasFreeCamController              freeCam_{};
    std::vector<FreeCamUnitMaskEntry> freeCamUnitMaskSnap_;
    std::uint64_t                     lastFreeCamRenderQpc_        = 0ULL;
    bool                              freeCamAllowLiveMouseDelta_  = false;
    bool                              freeCamLastPadUiOwned_       = false;
    bool RenameTapeOnMainThread(const std::string& rawOldName,
                                const std::string& rawNewName,
                                std::string* outCleanNew = nullptr,
                                std::string* outErr = nullptr) noexcept;
    HubWarmupContext hubWarmupCtx_{};
    bool ulpDriftLogged_ = false;
    std::uint32_t ulpDriftCount_ = 0U;
    std::uint32_t firstUlpDriftFrame_ = 0U;
    float maxUlpDriftPosCm_ = 0.0f;
    void ClearHubWarmupContext() noexcept { hubWarmupCtx_ = HubWarmupContext{}; }
    void ResetPlayUlpDriftTrackers() noexcept {
        ulpDriftLogged_     = false;
        ulpDriftCount_      = 0U;
        firstUlpDriftFrame_ = 0U;
        maxUlpDriftPosCm_   = 0.0f;
    }
    std::uint16_t latchPrevHotbarOn_ = 0U;
    std::uint8_t savedFixedFrameRate_ = 0U;
    char lastAutoSkipLogPath_ = 0;
    char lastSkippableCgPath_ = 0;
    VerifyFfMode verify10FfMode_ = VerifyFfMode::Off;
    RefFpStatus verify10RefFpStatus_ = RefFpStatus::None;

    bool postRestartTurbo_ = false;
    bool postRestartHasFfTarget_= false;
    bool postRestartSpliceAfter_= false;
    bool verify10TrialUsedTurbo_= false;
    TasFfMode verify10TrialFfMode_ = TasFfMode::RenderSkip;
    std::uint64_t verify10TrialSkipBase_ = 0ULL;
    RenderSkipController renderSkipCtrl_{};
    PreserveComputeKeySet preserveComputeKeys_{};
    FfMtController ffMtCtrl_{};
    std::mutex ffMtObserverMx_;
    std::atomic<MhwRngHookHandle> ffMtRngObserverHandle_{ kMhwRngInvalidHandle };
    bool ffMtObserverFailLogged_ = false; // guarded by ffMtObserverMx_
    std::atomic<std::uint32_t> ffMtMainTid_{ 0U };
    std::atomic<std::uint64_t>  umbraCamMtTick_{ ~0ULL };
    std::atomic<std::uintptr_t> umbraCamMtPtr_{ 0U };
    FfMtScopeState ffMtScopeState_{};
    FfMtAutoTimingState ffMtAutoTiming_{};
    std::atomic<bool> patchP1Applied_{ false };
    std::atomic<bool> patchP1AlreadyPatched_{ false };
    bool patchP1AttemptedOnMain_ = false;

    std::atomic<std::uint64_t> wwiseQ1DropCount_{ 0ULL };
    std::atomic<std::uint32_t> wwiseQ1MaxUsed_{ 0U };
    std::atomic<std::uint64_t> wwiseWaitTicks_{ 0ULL };
    std::atomic<std::uint64_t> wwiseWakeCount_{ 0ULL };
#if TAS_UNIT_TESTS_ENABLED
    WwiseWakeFn testWwiseWakeFn_ = nullptr;
#endif
    bool wwiseWakeVerified_ = false;
    bool sCameraMoveVerified_ = false;
    std::vector<UnitJobItem> l15PureJobs_; // main thread only (reusable Line 15 MT batch)
    std::vector<std::uintptr_t> l15SerialUnits_; // main thread only (reusable Line 15 serial tail)
    std::vector<std::uintptr_t> l15QueueDeferred_; // main thread only (reusable MoveLine queue-drain buffer)
#if TAS_UNIT_TESTS_ENABLED
    ExecuteJobFn testExecuteJobFn_ = nullptr;
    UnitGenericMoveFn testUnitGenericMoveFn_ = nullptr;
    UnitGenericSetupFn testUnitGenericSetupFn_ = nullptr;
    UnitOnKillFn testUnitOnKillFn_ = nullptr;
    MtArrayRemovePtrFn testMtArrayRemovePtrFn_ = nullptr;
    MtArrayGrowPtrFn testMtArrayGrowPtrFn_ = nullptr;
#endif
    bool unitQueueHelpersVerified_= false;
    // Main-thread owned cpuopt parallel_contacts neutralizer & temporary Steam session join-block state
    using SavedSessionLock = tas::SavedSessionLock;
#if TAS_UNIT_TESTS_ENABLED
    tas::SteamSessionApplyLobbyTypeFn testApplyLobbyTypeFn_ = nullptr;
#endif
    SavedSessionLock savedSessionLocks_[2]{};
    bool hasSavedParallelContacts_ = false;
    std::uint8_t savedParallelContacts_[3]{};
    bool parallelContactsNeutralizedLogged_ = false;
    std::uint64_t simFpsWindowStartMs_ = 0ULL;
    std::uint32_t simFpsWindowFrames_ = 0U;
    bool pendingAutoPause_ = false;
    bool lastTickWasActiveSim_ = false;
    bool lastTickWasRecording_ = false;
    bool lastTickWasPlaying_ = false;
    bool lastTickWasLatchStep_ = false;
    bool lastSkippableCgInQuest_ = false;
    bool lastSkippableCgActive_ = false;
    bool preF0CgManualSkipped_ = false;
    bool restartUseTapeCgPolicy_ = false;
    bool restartTapeCgAutoSkip_ = true;
    bool kbRestartSuppressSet_ = false;
    bool tasOwnsPause_ = false;
    bool hasSavedThreadNum_ = false;
    bool hasSavedActiveThreadNum_ = false;
    bool hasSavedRngMode_ = false;
    bool kernelAutoReseedSuppressed_ = false;
    bool restartRecAutoReseedRolled_ = false;
    bool hasSavedTurboSettings_ = false;
    bool hasSavedUserShortcutPage_ = false;
    bool hasSavedUserArenaShortcutPage_ = false;
    bool virtualClockAnchored_ = false;
    bool hasPrevPlaySnap_ = false;
    bool hasF0PreAnimDiag_ = false;
    bool hasPrevPlayAnimDiag_ = false;
    bool hasCurPlayAnimDiag_ = false;
    bool sawRestartActive_ = false;
    bool sawRestartLeave_ = false;
    bool sawLoadingAfterLeave_ = false;
    bool sawLoadingFallToZero_ = false;
    bool restartUseEarlyCtrlAnchor_ = false;
    bool sawSolidLoadingAfterLeave_ = false;
    bool sawSolidLoadingExit_ = false;
    bool prevCmdAllowed_ = false;
    bool restartCmdDone_ = false;
    bool preRestartInQuest_ = false;
    bool restartWaitLogged_ = false;
    bool restartStage1NudgeSent_= false;
    bool verify10HasRef_ = false;
    bool verify10HasRefArena_ = false;
    bool verify10CurHasAnchorA_ = false;
    bool verify10CurHasArena_ = false;
    bool watchdogStaticWarned_ = false;
#if TAS_DEV_TOOLS
    bool autoVerifyExitOnComplete_ = false;
    bool autoVerifyAutoSkipCgOverride_ = false;
#endif
    bool verify10RefFpCheckActive_ = false;
    bool verify10RefFpDiffFound_ = false;
    bool verify10RequireRefFp_ = false;
    bool warnedNativeChatOpen_ = false;
    bool splicedRecording_ = false;

    // Pending main-thread Rewind / Savestate Slot request executed at next `sMhMain::move` PRE-`orig`
    enum class PendingRewindOp : std::uint8_t {
        None       = 0,
        RewindTo   = 1,
        SaveSlot   = 2,
        LoadSlot   = 3
    };
    PendingRewindOp pendingRewindOp_          = PendingRewindOp::None;
    std::uint32_t   pendingRewindTargetFrame_ = 0U;
    std::uint32_t   pendingRewindKfFrame_     = kTasRewindSlotEmpty;
    std::uint32_t   pendingRewindSlotIdx_     = 0U;
    bool            pendingRewindSplice_      = false;
    char            pendingRewindLabel_[32]{};
    bool            rewindCatchupActive_      = false;
    bool            rewindSpliceAfter_        = false;
    bool            rewindUnfrozeForBoundary_ = false;

    // Auto-Record & Unified Quest-Completion Auto-Save state (main-thread owned; lastAutoSavedTape_ under stateMx_)
    bool autoRecActive_ = false;
    bool autoRecSuppressedUntilNextQuest_ = false;
    bool autoRecMultiWarned_ = false;
    bool autoRecWatcherInit_ = false;
    bool autoRecPrevInQuest_ = false;
    std::int32_t autoRecPrevBiqRestartStage_ = -1;
    std::uint32_t autoRecPrevWorldEnterSeq_ = 0U;
    std::uint32_t autoRecQuestId_ = 0U;
    bool recSawInQuest_ = false;
    bool recSawClear_ = false;
    bool recSawFail_ = false;
    std::string lastAutoSavedTape_;

    // Generic weapon sweetspot controller state (strictly leaf mutex; lock-free fast-path atomic)
    mutable std::mutex sweetspotMx_;
    std::atomic<bool> sweetspotActive_{ false };
    SweetspotConfig sweetspotCfg_{};
    SweetspotStats sweetspotStats_{};

    // Main-thread saved user `mhw.thk` / `mhw.crit` / sweetspot profile across PLAY/VERIFY
    bool hasSavedUserRngProfile_ = false;
    bool rngProfileCapturedAtF0_ = false;
    TasRngProfile savedUserRngProfile_{};

    // Main-thread zero-hook embedded scratch loadout state (never depends on Better-IN-Q or external DLLs)
    std::atomic<bool> embedEquipOnRecord_{ true };
    std::atomic<bool> applyTapeEquip_{ true };
    std::atomic<bool> applyTapeLayered_{ false }; // Optional: off by default to preserve player's layered armor
    std::atomic<bool> applyTapeItems_{ true };    // Apply pouch items, ammo pouch, bar order, and radial wheels
    bool              tasScratchEquipActive_     = false;
    bool              tasScratchSaveFlagSeen_    = false;
    bool              tasScratchRestorePending_  = false;
    bool              earlyItemsAppliedThisLoad_ = false;
    bool              earlyEquipAppliedThisLoad_ = false;
    std::uint32_t     earlyEquipReapplyCount_    = 0U;
    bool              embeddedHubSettlePending_  = false;
    std::uint64_t     embeddedHubSettleStartMs_  = 0ULL;
    TasScratchBackup  tasScratchBackup_{};
    std::uint64_t     tasScratchWorldLeaveSeq_ = 0ULL;

    // Phase 1A: Condition-Gated Stepping + Hot-Edit generation + Dual-Channel IPC
    std::atomic<std::uint64_t> tapeEditGen_{ 1ULL };
    std::atomic<bool> condStepActive_{ false };
    TasCondStepSpec condStepSpec_{};
    TasTelemetrySnapshot condStepStartSnap_{};
    TasTelemetrySnapshot condStepPrevSnap_{};
    std::uint32_t condStepElapsed_ = 0U;
    bool condStepSawHitstop_ = false;
    bool condStepTriggered_ = false;
    bool condStepTimedOut_ = false;
    bool condStepArmNextTick_ = false;
    std::string condStepLastReason_;

    TasIpcServer ipcServer_;
    TasOverlayUi overlayUi_;
    mutable std::mutex hotkeyMx_;
    TasHotkeyConfig hotkeyCfg_ = MakeDefaultHotkeyConfig();
    std::vector<TasEditUndoEntry> uiUndoStack_;
    std::vector<TasEditUndoEntry> uiRedoStack_;
    std::vector<TasOverlayTapeRow> cachedOverlayTapes_;
    std::vector<TasOverlayBackupRow> cachedOverlayBackups_;
    std::vector<TasIpcBiqSetEntry> cachedOverlayBiqSets_;
    bool overlayTapeListLoaded_ = false;
    bool overlayBiqSetsLoaded_ = false;
    std::uint64_t overlayStudioLastPublishMs_ = 0ULL;
    std::uint64_t overlayStudioLastEditGen_ = 0ULL;
    std::uint32_t overlayStudioLastCenter_ = 0xFFFFFFFFU;
    TasPadChannel lastLivePad0_{};
    TasShmBody shmScratch_{};
    TasTelemetrySnapshot lastPublishedSnap_{};
    bool hasLastPublishedSnap_ = false;
    std::atomic<bool> shmDirty_{ true };
    std::uint64_t shmLastPublishMs_ = 0ULL;
    std::uint64_t shmFpRingWriteCount_ = 0ULL;

    // Better-IN-Q loadout switching state (main-thread owned)
    static constexpr std::uint64_t kDefaultHubLoadoutSettleMs = 600ULL;
    static constexpr std::uint64_t kDefaultExtBiqHubIdleMs = 2500ULL;
    static constexpr std::uint64_t kDefaultQuestMismatchGraceMs = 1500ULL;
    static constexpr std::int32_t kBiqResolveError = -99;
    std::int32_t restartRequestedBiqSetId_ = kBiqSetAuto;
    std::int32_t restartResolvedBiqSetId_ = kBiqSetSkip;
    std::string restartResolvedBiqSetName_;
    bool restartLoadoutPrepared_ = false;
    bool restartHubPouchRefillOnly_ = false;
    std::int32_t restartHubRefillItemStore_ = 0;
    std::int32_t restartHubRefillFood_ = 0;
    bool restartHubRefillLinkRadial_ = false;
    bool restartExternalBiq_ = false;
    bool sawHubReturnLeave_ = false;
    std::int32_t prevRecBiqRestartStage_ = -1;
    std::uint64_t hubLoadoutSettleStartMs_ = 0ULL;
    std::uint64_t hubLoadoutSettleMs_ = kDefaultHubLoadoutSettleMs;
    std::uint64_t extBiqHubIdleSinceMs_ = 0ULL;
    std::uint64_t extBiqHubIdleMs_ = kDefaultExtBiqHubIdleMs;
    std::uint64_t questMismatchSinceMs_ = 0ULL;
    std::uint64_t questMismatchGraceMs_ = kDefaultQuestMismatchGraceMs;
    std::atomic<std::int32_t> lastAppliedBiqSetId_{ -1 };
    std::int32_t lastObservedBiqActiveSet_ = -1;
    bool biqActiveSetPatchedToNone_ = false;
    bool biqSawPatchedNone_ = false;
    void ObserveBiqStatus(const BetterINQ_Status& st) noexcept;
    std::int32_t EffectiveBiqActiveSet(const BetterINQ_Status& st) const noexcept;
    BetterINQ_Status cachedShmBiqStatus_{};
    std::uint64_t lastShmBiqPollMs_ = 0ULL;
    std::uint64_t lastShmBiqConnectTryMs_ = 0ULL;
    std::uint64_t lastShmRngPollMs_ = 0ULL;
    bool hasCachedLiveThk_ = false;
    bool hasCachedLiveCrit_ = false;
    std::string cachedLiveThkPreset_;
    std::string cachedLiveCritMode_;
    std::string cachedLiveCritRate_;
#if TAS_DEV_TOOLS
    static unsigned long __stdcall ProfSamplerThreadProc(void* param);
    static std::uint64_t ProfNow() noexcept;
    void ProfOnFrameStart(std::uintptr_t mhMain, void* hook0RetSlot) noexcept;
    void ProfValidateLevel2(std::uintptr_t mhMain) noexcept;
    void ProfSampleOnce() noexcept;
    void ProfStopSamplerThreadLocked(std::uint32_t waitMs, bool pinOnTimeout) noexcept;
    bool ProfOnMainThread() const noexcept;
    TasDevProfState prof_{};
#endif
};

} // namespace tas
