#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS Plugin (`rng_tas.dll`) — 7-Hook Runtime Core
//  Owns:
//    - All 7 quiescence-safe atomic detours (`sMain::updateTiming`,
//      `sUnit::sortMoveLine`, `sMhPad::move`, `sMhKeyboard::move`,
//      `cPlayerCommandController::update`, `uMhCamera::move`, `sMhMouse::move`)
//    - Fixed 60Hz deterministic timing, virtualized wall-clock, single-thread
//      toggle (`sMhMain+0xD0=1`), auto `mhw_rng` TAKEOVER lock/restore,
//      Turbo Tier-1, exact-60Hz 1/N Slow-Mo
//    - Pause / Input Latch (Pad + KBM `F1-F4`/`1-8` + Cam) / `+N` Step /
//      0-overshoot Frame-K Auto-Pause
//    - Better-IN-Q Frame-0 Sync Barrier, auto-save on leaving RECORDING,
//      and automated `verify10` determinism gate + field-level report
// ============================================================================
#include "mhw_crit_api.h"
#include "mhw_rng_api.h"
#include "mhw_thk_api.h"
#include "mhw_world_api.h"
#include "tas_addresses.h"
#include "tas_betterinq.h"
#include "tas_condstep.h"
#include "tas_ff_mt.h"
#include "tas_hook.h"
#include "tas_ipc.h"
#include "tas_profiler.h"
#include "tas_renderskip.h"
#include "tas_sweetspot.h"
#include "tas_tape.h"
#include "tas_telemetry.h"
#include "tas_types.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace tas {

enum class EngineMode : std::uint8_t {
    Idle       = 0,
    Recording  = 1,
    Playing    = 2,
    Paused     = 3,
    Restarting = 4,
    Verify10   = 5
};

enum class PostRestartAction : std::uint8_t {
    Pause            = 0,
    Record           = 1,
    Play             = 2,
    Verify10         = 3,
    AutoVerifyWarmup = 4
};

enum class VerifyFfMode : std::uint8_t {
    Off     = 0, // All trials at 1x (60 FPS)
    Compare = 1, // --ff: Trial 1 baseline @ 1x, Trials 2..N @ Turbo Tier-1
    All     = 2  // --ff-all: All trials 1..N @ Turbo Tier-1
};

enum class Hook0Health : std::uint8_t {
    NotInstalled = 0,
    Ok           = 1,
    ChainedOk    = 2,
    Orphaned     = 3
};

struct TasLatchState {
    bool          armed           = false;
    std::uint32_t holdPadButtons  = 0U;
    std::uint32_t pulsePadButtons = 0U;
    std::uint16_t holdHotbar      = 0U; // bit 0..3 = F1..F4, bit 4..11 = 1..8
    std::uint16_t pulseHotbar     = 0U;
    bool          hasStick        = false;
    float         lx              = 0.0f;
    float         ly              = 0.0f;
    float         rx              = 0.0f;
    float         ry              = 0.0f;
    float         lt              = 0.0f;
    float         rt              = 0.0f;
    bool          hasCam          = false;
    float         camPitch        = 0.0f;
    float         camYaw          = 0.0f;
    bool          hasCmdOverride  = false;
    std::uint64_t cmdButtons      = 0ULL;
};

struct TasStatusSnapshot {
    EngineMode           mode                 = EngineMode::Idle;
    bool                 paused               = false;
    bool                 turboActive          = false;
    TasFfMode            ffMode               = TasFfMode::RenderSkip;
    std::uint16_t        ffPreviewMs          = kTasFfPreviewDefaultMs;
    bool                 renderSkipActive     = false;
    TasFfMtMode          ffMtMode             = TasFfMtMode::Tier1a;
    std::uint32_t        ffMtRequestedThreads = kFfMtThreadsAuto;
    std::uint32_t        ffMtEffectiveThreads = 1U;
    bool                 ffMtActive           = false;
    bool                 ffMtTripwireTripped  = false;
    std::uint32_t        ffMtTripwireRva      = 0U;
    bool                 patchP1Active        = false;
    float                liveSimFps           = 0.0f;
    bool                 hasFfTarget          = false;
    std::uint32_t        ffTargetFrame        = 0U;
    std::uint32_t        slowFactor           = 1U;
    std::uint32_t        curFrame             = 0U;
    std::uint32_t        totalFrames          = 0U;
    std::uint32_t        recFingerprintCount  = 0U;
    std::uint32_t        refFingerprintCount  = 0U;
    std::uint32_t        installedHookMask    = 0U;
    std::uint64_t        mainTimingTicks      = 0ULL;
    std::uint32_t        hook0RechainCount    = 0U;
    Hook0Health          hook0Health          = Hook0Health::NotInstalled;
    bool                 hasHook0LiveBytes    = false;
    std::uint8_t         hook0LiveBytes[8]{};
    std::uint32_t        rngMode              = 0U;
    bool                 hasRngMode           = false;
    std::uint32_t        liveThreadNum        = 0U;
    bool                 hasLiveThreadNum     = false;
    bool                 externalPauseWarned  = false;
    bool                 hasFirstDivergence   = false;
    TasFingerprintDiff   firstDivergence{};
    bool                 verify10Active       = false;
    std::uint32_t        verify10Trial        = 0U;
    std::uint32_t        verify10TotalTrials  = 10U;
    std::uint32_t        verify10Passed       = 0U;
    bool                 biqConnected         = false;
    std::int32_t         biqLastErr           = 0;
    BetterINQ_Status     biqStatus{};
    std::int32_t         biqAppliedSetId      = -1;
    std::int32_t         tapeBiqSetId         = -1;
    std::int32_t         tapeBiqEquip         = 0;
    std::int32_t         tapeBiqItemStore     = 0;
    std::int32_t         tapeBiqFoodId        = -1;
    std::string          tapeBiqSetName;
    std::string          tapeBiqFoodName;
    bool                 autoSkipCg           = true;
    bool                 joinBlockEnabled     = true;
    std::uint8_t         joinBlockLockedMask  = 0U; // bit 0 = Quest (Session 0), bit 1 = Hub Lobby (Session 1)
    bool                 autoVerifyArmed      = false;
    bool                 autoRecEnabled       = false;
    bool                 autoRecActive        = false;
    std::uint32_t        autoRecMaxResets     = 20U;
    std::string          lastAutoSavedTape;
    float                targetFps            = 60.0f;
    float                tapeFps              = 60.0f;
    TasLatchState        latch{};
    std::string          tapeName;
    std::string          tapeF0Anchor         = "post_load";
    std::string          sweetspotModeStr;
    SweetspotStats       sweetspotStats{};
    TasTelemetrySnapshot telemetry{};
    bool                 hasTelemetry         = false;
};

struct TasRngProfile {
    bool            hasMasterSeed = false;
    std::uint64_t   masterSeed    = 0ULL;
    bool            hasThk = false;
    std::string     thkPreset;
    std::string     thkSha256;
    std::string     thkDisabledTags;
    std::string     thkPresetBody;
    std::string     thkCustomCmdsJoined;
    bool            hasCrit = false;
    std::string     critMode;
    std::string     critRate = "auto";
    SweetspotConfig sweetspot{};
};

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
                     std::uint32_t questId = addr::kQuestIdFatalis,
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
    TasFfMode     GetFfMode() const noexcept { return static_cast<TasFfMode>(ffMode_.load(std::memory_order_acquire)); }
    std::uint16_t GetFfPreviewMs() const noexcept { return ffPreviewMs_.load(std::memory_order_acquire); }
    bool          IsRenderSkipActive() const noexcept { return renderSkipActive_.load(std::memory_order_acquire); }
    bool          IsRenderSkipQueuedThisTick() const noexcept { return renderSkipCtrl_.ShouldSkipQueuedThisTick(); }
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
    double        GetWwiseWaitMs() const noexcept;
    bool          IsWwiseWakeVerified() const noexcept { return wwiseWakeVerified_; }
    bool          HasHostThreadFastBypass() const noexcept {
        return host_ != nullptr &&
               host_->structSize >= (offsetof(MhwRngHostApi, PopThreadFastBypass) + sizeof(host_->PopThreadFastBypass)) &&
               host_->PushThreadFastBypass != nullptr &&
               host_->PopThreadFastBypass != nullptr;
    }
    float         GetLiveSimFps() const noexcept { return liveSimFps_.load(std::memory_order_acquire); }

    // Deterministic Scope-MT Fast-Forward (`$rng tas ffmt [off|tier1a|tier1b|on|all|vfx|status|reset] [threads]`)
    TasFfMtMode        GetFfMtMode() const noexcept { return ffMtCtrl_.ConfigMode(); }
    std::uint32_t      GetFfMtRequestedThreads() const noexcept { return ffMtCtrl_.RequestedThreads(); }
    std::uint32_t      GetFfMtEffectiveThreads() const noexcept { return ffMtCtrl_.EffectiveThreads(); }
    bool               GetFfMtVfxLinesEnabled() const noexcept { return ffMtCtrl_.VfxLinesEnabled(); }
    bool               SetFfMtVfxLinesEnabled(bool enable);
    bool               IsFfMtActive() const noexcept { return ffMtCtrl_.IsActive(); }
    bool               IsFfMtObserverRegistered() const noexcept {
        return ffMtRngObserverHandle_.load(std::memory_order_acquire) != kMhwRngInvalidHandle;
    }
    bool               IsFfMtTripwireTripped() const noexcept { return ffMtCtrl_.IsTripwireTripped(); }
    std::uint32_t      GetFfMtTripwireRva() const noexcept { return ffMtCtrl_.TripwireRva(); }
    FfMtStatusSnapshot GetFfMtStatusSnapshot() const noexcept { return ffMtCtrl_.Snapshot(); }
    bool               IsPatchP1Active() const noexcept {
        return patchP1Applied_.load(std::memory_order_acquire) ||
               patchP1AlreadyPatched_.load(std::memory_order_acquire);
    }
    bool               SetFfMtConfig(TasFfMtMode mode, bool updateThreads, std::uint32_t threads, std::string* outErr = nullptr);
    void               ResetFfMtTripwire() noexcept;
    std::string        FormatFfMtTripDiag(const FfMtTripDiag& diag, bool resolveNonExeModules) const;
    std::uint32_t      GetFfMtActiveScopeMaskForTest() const noexcept { return ffMtScopeState_.ActiveMask(); }

    // ---- Opt-in phase profiler (`$rng tas prof [on [period_us]|off|dump|reset|status|classes <line>]`) ----
    // Off by default; when off every hook pays exactly one relaxed atomic load.
    // Read-only: QPC stamps in existing hooks + hook-less return-slot sampler thread.
    bool ProfStart(std::uint32_t samplePeriodUs, std::string* outMsg);
    bool ProfStop(std::string* outPath, std::string* outBrief);   // stops sampler, then dumps
    void ProfReset() noexcept;
    bool ProfDump(std::string* outPath, std::string* outBrief);
    bool ProfCaptureLineClasses(std::uint32_t lineIdx, std::string* outMsg);
    bool IsProfEnabled() const noexcept { return profEnabled_.load(std::memory_order_acquire); }
    std::uint32_t GetProfPeriodUs() const noexcept { return profPeriodUs_.load(std::memory_order_acquire); }
    bool          SetFfMode(TasFfMode mode, std::uint32_t previewMs = 0U, std::string* outErr = nullptr);
    // Exact-fixed-FPS 1/N slow-motion cadence (`1` = normal 1.0x, `2..60` = 1/N speed)
    bool SetSlowMo(std::uint32_t factor);
    // Configurable deterministic fixed target FPS (30..240, e.g. 60, 90, 120, 144, 165, 240)
    float GetTargetFps() const noexcept;
    bool  SetTargetFps(float fps, std::string* outErr = nullptr);

    // Frame-0 Sync Barrier via Better-IN-Q
    bool RequestRestart(std::uint32_t questId = addr::kQuestIdFatalis,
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

    // Pause-Time Input Latch API
    void SetLatchButtons(std::uint32_t padButtons, bool isPulse,
                         std::uint64_t cmdButtons = 0ULL, bool hasCmdOverride = false);
    void SetLatchStick(float lx, float ly, float rx, float ry, float lt, float rt);
    void SetLatchHotbar(std::uint16_t hotbarMask, bool isPulse);
    void SetLatchCam(float pitch, float yaw, bool enable);
    void ClearLatch();
    TasLatchState GetLatchState() const;

    // Diagnostics & Hook #0 Heartbeat
    std::uint64_t GetMainTimingTicks() const noexcept { return mainTimingTicks_.load(std::memory_order_acquire); }
    std::uint32_t GetHook0RechainCount() const noexcept { return hook0RechainCount_.load(std::memory_order_acquire); }
    Hook0Health   GetHook0Health(std::uint8_t outLiveBytes[8] = nullptr, bool* outHasBytes = nullptr) const noexcept;
    TasStatusSnapshot GetStatusSnapshot();
    bool RunPhase0Probe(std::string& outReport);
    std::string GetTasDirectory() const;

    // Persistent config (`mhw_tas.ini`)
    bool         GetAutoSkipCg() const noexcept { return autoSkipCg_.load(std::memory_order_acquire); }
    bool         SetAutoSkipCg(bool enable);
    bool         GetJoinBlockEnabled() const noexcept { return joinBlockEnabled_.load(std::memory_order_acquire); }
    bool         SetJoinBlockEnabled(bool enable);
    std::uint8_t GetJoinBlockLockedMask() const noexcept { return joinBlockLockedMask_.load(std::memory_order_acquire); }

    // Auto-Record Mode (`tas/auto/`, solo-only, fresh random seed per quest/reset)
    static constexpr std::uint32_t kDefaultAutoRecMaxResets = 20U;
    static constexpr std::uint32_t kMinAutoRecMaxResets     = 1U;
    static constexpr std::uint32_t kMaxAutoRecMaxResets     = 500U;
    bool          GetAutoRecEnabled() const noexcept { return autoRecEnabled_.load(std::memory_order_acquire); }
    bool          IsAutoRecActive() const noexcept { return autoRecActiveAtomic_.load(std::memory_order_acquire); }
    std::uint32_t GetAutoRecMaxResets() const noexcept { return autoRecMaxResets_.load(std::memory_order_acquire); }
    bool          SetAutoRec(bool enable, std::string* outMsg = nullptr);
    bool          SetAutoRecMaxResets(std::uint32_t maxResets);
    bool          IsMultiplayerQuestLive() const noexcept;
    static std::vector<std::string> ListTapeNames(const std::string& tasDir);
    std::vector<std::string>        ListTapeNames() const { return ListTapeNames(tasDir_); }

    // Generic Weapon Sweetspot ("刃中运") Controller (`$rng tas sweetspot ...`)
    bool SetSweetspotMode(const char* rawSpec, std::string* outAppliedSpec = nullptr, std::string* outErr = nullptr);
    void ResetSweetspotStats();
    void GetSweetspotSnapshot(std::string& outModeStr, SweetspotStats& outStats) const;
    bool IsSweetspotSteeringActive() const noexcept { return sweetspotActive_.load(std::memory_order_acquire); }
    void QueryLiveThkCritSeq(std::uint16_t& outThkSeq, std::uint16_t& outCritSeq) const noexcept;

    // Offline unit-test seams (in-memory mock BetterINQ_ApiV1 & injectable process exit callback)
    using ProcessExitCallback = void(*)(std::uint32_t exitCode, void* userCtx);
    void AttachCustomBetterInqForTest(const BetterINQ_ApiV1& api, BetterINQ_Session session = 1ULL) noexcept;
    void SetCustomProcessExitForTest(ProcessExitCallback cb, void* userCtx = nullptr) noexcept;
    void SetHubLoadoutSettleMsForTest(std::uint64_t ms) noexcept { hubLoadoutSettleMs_ = ms; }
    void SetExtBiqHubIdleMsForTest(std::uint64_t ms) noexcept { extBiqHubIdleMs_ = ms; }
    void SetQuestMismatchGraceMsForTest(std::uint64_t ms) noexcept { questMismatchGraceMs_ = ms; }
    std::int32_t GetLastAppliedBiqSetIdForTest() const noexcept { return lastAppliedBiqSetId_; }

    // Pure testable state-machine helpers (#89: AutoRec watchdog & WaitingControl quest-ID guard)
    enum class AutoRecWatchdogTrigger : std::uint8_t {
        None         = 0,
        BiqHubDepart = 1,
        QuestEnter   = 2
    };
    struct AutoRecWatchdogInput {
        bool          prevInQuest              = false;
        bool          inQuest                  = false;
        bool          suppressedUntilNextQuest = false;
        bool          questEnded               = false; // True on Clear/Fail countdown or Reward/Settlement screen (#114)
        bool          hasBiqStatus             = false;
        std::uint32_t biqStage                 = 0U; // 1=Hub, 2=Quest, 4/5=Result/Reward
        std::int32_t  prevBiqRestartStage      = -1;
        std::int32_t  biqRestartStage          = 0;
        std::uint32_t prevWorldEnterSeq        = 0U;
        std::uint32_t worldEnterSeq            = 0U;
    };
    static AutoRecWatchdogTrigger ShouldTriggerAutoRecWatchdog(const AutoRecWatchdogInput& in) noexcept;

    static bool ShouldAbortWaitingControlOnEndedQuest(PostRestartAction postAction,
                                                      bool inQuest,
                                                      bool isLoading,
                                                      bool sawLoadingAfterLeave,
                                                      bool questEnded) noexcept;

    static std::uint32_t ResetPlayerPersistentBlendWalkActionsForTest(std::uintptr_t exeBase,
                                                                      std::uintptr_t uPlayer) noexcept;
    static std::uint32_t ResetPlayerInactiveAnimSlotsForTest(std::uintptr_t exeBase,
                                                             std::uintptr_t uPlayer,
                                                             std::uint32_t* outNzOver = nullptr,
                                                             std::uint32_t* outActNzOver = nullptr,
                                                             float* outMaxOver = nullptr) noexcept;
    static bool          ApplyPatchP1ForTest(std::uintptr_t site,
                                             bool& outAppliedByUs,
                                             bool& outAlreadyPatched) noexcept;
    static bool          RestorePatchP1ForTest(std::uintptr_t site) noexcept;
    void                 SimulateGlobalRngObserverForTest(const MhwRngDrawContext* ctx) noexcept;
    static std::uint32_t GetGuiObjEffectDrawDepthForTest() noexcept;
    static std::uint32_t GetVfxUnitMoveDepthForTest() noexcept;
    static bool          CaptureMoveLineCensusForTest(std::uintptr_t exeBase,
                                                      std::uintptr_t exeEnd,
                                                      prof::MoveLineCensusSnapshot& outSnap) noexcept;
    using ExecuteJobFn      = void(__fastcall*)(std::uintptr_t sMain,
                                                std::uint32_t flags,
                                                void* jobs,
                                                std::uint32_t count,
                                                std::uintptr_t arg5);
    using UnitGenericMoveFn  = void(__fastcall*)(std::uintptr_t unit);
    using UnitGenericSetupFn = void(__fastcall*)(std::uintptr_t unit);
    using UnitOnKillFn       = void(__fastcall*)(std::uintptr_t sUnit, std::uintptr_t unit);
    using MtArrayRemovePtrFn = void(__fastcall*)(std::uintptr_t mtArray, std::uintptr_t ptr);
    using MtArrayGrowPtrFn   = void(__fastcall*)(std::uintptr_t mtArray, std::uint32_t newCap);
    void                 SetUnitMoveLineTargetsForTest(ExecuteJobFn execFn,
                                                       UnitGenericMoveFn genMoveFn) noexcept {
        testExecuteJobFn_      = execFn;
        testUnitGenericMoveFn_ = genMoveFn;
    }
    void                 SetUnitMoveLineQueueTargetsForTest(UnitGenericSetupFn setupFn,
                                                            UnitOnKillFn onKillFn,
                                                            MtArrayRemovePtrFn removeLateFn,
                                                            MtArrayGrowPtrFn growArrayFn) noexcept {
        testUnitGenericSetupFn_ = setupFn;
        testUnitOnKillFn_       = onKillFn;
        testMtArrayRemovePtrFn_ = removeLateFn;
        testMtArrayGrowPtrFn_   = growArrayFn;
    }
    void                 BackdateLastNetMoveMsForTest(std::uint64_t deltaMs) noexcept {
        lastNetMoveMs_ = (lastNetMoveMs_ > deltaMs) ? (lastNetMoveMs_ - deltaMs) : 1ULL;
    }
    std::string          GetLastClassProfileReportForTest() const;
    using SteamSessionApplyLobbyTypeFn = void(__fastcall*)(std::uintptr_t steamSession, std::uint32_t lobbyType);
    void                 SetSteamSessionApplyLobbyTypeForTest(SteamSessionApplyLobbyTypeFn fn) noexcept {
        testApplyLobbyTypeFn_ = fn;
    }
    using WwiseWakeFn = void(__fastcall*)(std::uintptr_t updateThread);
    void                 SetWwiseWakeTargetForTest(WwiseWakeFn fn) noexcept {
        testWwiseWakeFn_ = fn;
    }
    bool                 GetProfLevel2OkForTest(std::size_t idx) const noexcept {
        return (idx < prof::kLevel2SpecCount) ? profL2Ok_[idx] : false;
    }
    std::uint32_t        GetProfLevel2OkCountForTest() const noexcept { return profL2OkCount_; }
    void                 ProfValidateLevel2ForTest(std::uintptr_t mhMain) noexcept { ProfValidateLevel2(mhMain); }
    void                 ProfSampleOnceForTest() noexcept { ProfSampleOnce(); }
    void                 ProfSetMainSlotForTest(std::uintptr_t s1,
                                                std::uintptr_t stackLimit,
                                                std::uintptr_t stackBase) noexcept {
        profMainStackLimit_.store(stackLimit, std::memory_order_release);
        profMainStackBase_.store(stackBase, std::memory_order_release);
        profMainSlot_.store(s1, std::memory_order_release);
    }
    void                 ProfSetEnabledForTest(bool en) noexcept;
    std::uint32_t        GetProfLevel2SampleCountForTest(std::size_t l2Idx, std::uint32_t ra2Rva) const;

    enum class WaitingControlQuestAction : std::uint8_t {
        Matched       = 0,
        AdoptQuestId  = 1,
        WaitMismatch  = 2,
        AbortMismatch = 3
    };
    struct WaitingControlQuestInput {
        PostRestartAction postAction        = PostRestartAction::Pause;
        bool              autoRecActive     = false;
        bool              inQuest           = false;
        bool              inVillage         = false;
        bool              isSolidLoading    = false;
        bool              sawRestartLeave   = false;
        bool              preRestartInQuest = false;
        bool              biqRestartActive  = false;
        std::uint32_t     enteredQuestId    = 0U;
        std::uint32_t     expectedQuestId   = 0U;
        std::uint32_t     tapeQuestId       = 0U;
        std::uint64_t     mismatchElapsedMs = 0ULL;
        std::uint64_t     mismatchGraceMs   = 1500ULL;
    };
    static WaitingControlQuestAction EvaluateWaitingControlQuestMatch(const WaitingControlQuestInput& in) noexcept;
    static std::uint64_t ComputeWaitingLeaveStallLimitMs(bool restartExternalBiq,
                                                         bool preRestartInQuest,
                                                         bool sawRestartActive) noexcept;

    static const char* ModeName(EngineMode m) noexcept;
    static const char* RngModeName(std::uint32_t mode) noexcept;
    static const char* Hook0HealthName(Hook0Health h) noexcept;
    static const char* PostRestartActionName(PostRestartAction a) noexcept;
    static const char* VerifyFfModeName(VerifyFfMode m) noexcept;
    static std::string SanitizeTapeName(const char* raw);

private:
    TasEngine() noexcept = default;
    ~TasEngine() noexcept = default;
    TasEngine(const TasEngine&) = delete;
    TasEngine& operator=(const TasEngine&) = delete;

    // 31 Static Hook Trampolines + MIRA RNG Condition Hook & Global Observer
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
    static void __fastcall Hook_SMhUnitMoveAfterLine(std::uintptr_t sUnit, std::uint32_t lineIdx);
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
    static void __fastcall OnObjColTieBreakRngPre(const MhwRngDrawContext* ctx,
                                                  MhwRngHookDecision*      ioDecision,
                                                  void*                    userData);
    static void __fastcall OnGlobalRngObserver(const MhwRngDrawContext* ctx, void* userData);

    // Internal main-thread hook bodies
    void OnMainUpdateTiming(std::uintptr_t mhMain) noexcept;
    void OnSMhPadMove(std::uintptr_t sMhPad) noexcept;
    void OnSMhKeyboardMove(std::uintptr_t sMhKb) noexcept;
    void OnPlCmdCtrlUpdate(std::uintptr_t cmdCtrl) noexcept;
    void OnCameraMove(std::uintptr_t camUnit) noexcept;
    void OnSMhMouseMove(std::uintptr_t sMhMouse) noexcept;
    void UpdateRenderSkipForTick(bool activeSim,
                                 EngineMode curMode,
                                 bool approachingStop) noexcept;
    void UpdateFfMtForTick(std::uintptr_t mhMain,
                           bool activeSim,
                           EngineMode curMode,
                           bool approachingStop) noexcept;
    bool SyncFfMtTripwireObserverOnMainThread(bool wantRegistered) noexcept;
    bool IsRngTakeoverActiveForFfMt() const noexcept;
    bool ShouldParallelizeUnitMoveAfterLineOnMainThread(std::uintptr_t sUnit, std::uint32_t lineIdx) const noexcept;
    void UpdateLiveSimFpsOnMainThread(bool activeSim) noexcept;
    bool IsActiveTasSimTickForHooks() const noexcept;
    bool ShouldApplyWwiseBackpressure() const noexcept;
    void TryWakeWwiseUpdateThread() noexcept;
    void LogWwiseHealthOnMainThread(const char* tag) noexcept;

    // Engine state helpers (main thread only)
    void ProcessPendingActionOnMainThread(std::uintptr_t mhMain) noexcept;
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
    void LoadAutoVerifyJobIni() noexcept;
    void ConsumeAutoVerifyOneshotIni() noexcept;
    void StepAutoVerifyTriggerOnMainThread(std::uintptr_t mhMain) noexcept;
    void TriggerAutoVerifyExitIfArmed(std::uintptr_t mhMain, bool passedAll, const char* reasonTag) noexcept;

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
    void CheckAndWarnNativeChatOpenOnMainThread() noexcept;
    std::string BuildTapeBasePath(const char* nameOrNull) const;

    enum class RestartStage : std::uint8_t {
        None              = 0,
        IssueRequest      = 1,
        WaitingLeave      = 2,
        WaitingControl    = 3,
        ResetToHub        = 4,
        WaitingHubReturn  = 5,
        HubApplyLoadout   = 6,
        WaitingHubLoadout = 7
    };

    RestartStage GetRestartStage() const noexcept {
        return static_cast<RestartStage>(restartStage_.load(std::memory_order_acquire));
    }
    void SetRestartStage(RestartStage st) noexcept {
        restartStage_.store(static_cast<std::uint8_t>(st), std::memory_order_release);
    }
    PostRestartAction GetPostRestartAction() const noexcept {
        return static_cast<PostRestartAction>(postRestartAction_.load(std::memory_order_acquire));
    }
    void SetPostRestartAction(PostRestartAction act) noexcept {
        postRestartAction_.store(static_cast<std::uint8_t>(act), std::memory_order_release);
    }

    // IPC server helpers (called on main sim thread)
    static void DispatchIpcRpcStatic(TasIpcRpcInvocation& inv, void* userCtx) noexcept;
    void DispatchIpcRpcOnMainThread(TasIpcRpcInvocation& inv) noexcept;
    void PublishShmOnMainThread(const TasTelemetrySnapshot* optFreshSnap,
                                const TasDesyncFingerprint* optNewFp,
                                bool forcePublish) noexcept;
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

    enum class PendingCmdKind : std::uint8_t {
        None            = 0,
        Stop            = 1,
        Pause           = 2,
        Resume          = 3,
        Step            = 4,
        StartRec        = 5,
        StartPlay       = 6,
        Restart         = 7,
        Verify10        = 8,
        SetTurbo        = 9,
        SetSlowMo       = 10,
        SaveTape        = 11,
        LoadTape        = 12,
        StepUntil       = 13,
        CancelStepUntil = 14,
        RerunTo         = 15,
        TakeOverRecord  = 16,
        AbortRecord     = 17,
        RebaselineFp    = 18,
        SetAutoRec      = 19
    };

    struct PendingCmd {
        PendingCmdKind    kind       = PendingCmdKind::None;
        std::uint32_t     argU32     = 0U;
        std::uint32_t     argU32_2   = 0U;
        std::uint32_t     argU32_3   = 0U;
        std::int32_t      argI32     = kBiqSetAuto;
        bool              argBool    = false;
        bool              argBool2   = false;
        PostRestartAction postAction = PostRestartAction::Pause;
        VerifyFfMode      verifyFf   = VerifyFfMode::Off;
        TasCondStepSpec   condSpec{};
        std::string       argStr;
        std::string       argStr2;
    };

    struct AutoVerifyJobConfig {
        bool          enabled       = false;
        bool          oneshot       = true;
        std::string   tape;
        std::uint32_t trials        = 2U;
        VerifyFfMode  ffMode        = VerifyFfMode::Compare;
        std::uint32_t questId       = 0U;
        bool          autoExit      = true;
        bool          autoSkipCg    = true;
        bool          checkRefFp    = false;
        std::uint32_t readySettleMs = 1500U;
    };

    enum class RefFpStatus : std::uint8_t {
        None  = 0,
        Exact = 1,
        Diff  = 2
    };
    static const char* RefFpStatusName(RefFpStatus s) noexcept;

    void EnqueuePendingCmd(const PendingCmd& cmd);

    const MhwRngHostApi*   host_      = nullptr;
    MhwRngPluginId         selfId_    = 0U;
    std::uintptr_t         exeBase_   = 0U;
    std::uintptr_t         exeEnd_    = 0U;
    std::atomic<bool>      initialized_{ false };
    std::atomic<bool>      shuttingDown_{ false };

    mutable std::mutex         hook0Mx_; // Strictly leaf mutex serializing Watchdog/Shutdown hooks_[0] vs GetHook0Health
    AtomicDetour               hooks_[addr::kHookCount];
    std::atomic<std::uint32_t> installedHookMask_{ 0U };
    BetterInqClient            betterInq_;

    // Hot-path lock-free flags & Hook #0 liveness watchdog counters
    std::atomic<std::uint8_t>  mode_{ static_cast<std::uint8_t>(EngineMode::Idle) };
    std::atomic<bool>          determinismActive_{ false };
    std::atomic<bool>          inActiveSimTick_{ false };
    std::atomic<bool>          hasActiveInjectFrame_{ false };
    std::atomic<bool>          hasUnsavedRecording_{ false };
    std::atomic<bool>          hasUnsavedEdits_{ false };
    std::atomic<bool>          restartInProgress_{ false };
    std::atomic<bool>          autoSkipCg_{ true };
    std::atomic<bool>          joinBlockEnabled_{ true };
    std::atomic<std::uint8_t>  joinBlockLockedMask_{ 0U };
    std::atomic<bool>          autoRecEnabled_{ false };
    std::atomic<bool>          autoRecActiveAtomic_{ false };
    std::atomic<std::uint32_t> autoRecMaxResets_{ kDefaultAutoRecMaxResets };
    std::atomic<bool>          paused_{ false };
    std::atomic<bool>          pausedFromRecording_{ false };
    std::atomic<bool>          pausedFromPlaying_{ false };
    std::atomic<bool>          turboActive_{ false };
    std::atomic<std::uint8_t>  ffMode_{ static_cast<std::uint8_t>(TasFfMode::RenderSkip) };
    std::atomic<std::uint16_t> ffPreviewMs_{ kTasFfPreviewDefaultMs };
    std::atomic<bool>          renderSkipActive_{ false };
    std::atomic<float>         liveSimFps_{ 0.0f };
    std::atomic<bool>          hasFfTarget_{ false };
    std::atomic<std::uint32_t> ffTargetFrame_{ 0U };
    std::atomic<std::uint32_t> slowFactor_{ 1U };
    std::atomic<float>         targetFps_{ 60.0f };
    std::atomic<std::uint32_t> curFrame_{ 0U };
    std::atomic<std::uint32_t> frameCount_{ 0U };
    std::atomic<std::uint32_t> recFpCount_{ 0U };
    std::atomic<std::uint32_t> refFpCount_{ 0U };
    MhwRngHookHandle           objColRngHookHandle_ = kMhwRngInvalidHandle;
    std::atomic<std::uint8_t>  restartStage_{ static_cast<std::uint8_t>(RestartStage::None) };
    std::atomic<std::uint8_t>  postRestartAction_{ static_cast<std::uint8_t>(PostRestartAction::Pause) };
    std::atomic<bool>          latchReleasePending_{ false };
    std::atomic<bool>          externalPauseWarned_{ false };
    std::atomic<bool>          hasFirstDivergence_{ false };
    std::atomic<bool>          verify10Active_{ false };
    std::atomic<std::uint32_t> verify10Trial_{ 0U };
    std::atomic<std::uint32_t> verify10TotalTrials_{ 10U };
    std::atomic<std::uint32_t> verify10Passed_{ 0U };
    std::atomic<bool>          autoVerifyArmed_{ false };
    std::atomic<std::uintptr_t> cachedMhMain_{ 0U };
    std::atomic<std::uintptr_t> cachedMainCmdCtrl_{ 0U };
    std::atomic<std::uintptr_t> cachedActiveCam_{ 0U };
    std::atomic<std::uint64_t>  mainTimingTicks_{ 0ULL };
    std::atomic<std::uint64_t>  simTickCounter_{ 0ULL };
    std::atomic<std::uint64_t>  lastMainCmdCtrlTick_{ 0ULL };
    std::atomic<std::uint32_t>  worldLeaveEvents_{ 0U };
    std::atomic<std::uint32_t>  worldEnterEvents_{ 0U };
    std::atomic<std::uint32_t>  watchdogInFlight_{ 0U };
    std::atomic<std::uint32_t>  watchdogStallTicks_{ 0U };
    std::atomic<std::uint32_t>  hook0RechainCount_{ 0U };

    // Sim-thread owned runtime state (only mutated on main sim thread or under stateMx_ when idle)
    mutable std::mutex          stateMx_;
    std::vector<PendingCmd>     pendingCmds_;
    TasLatchState               latch_{};
    std::string                 tapeName_ = "default";
    std::string                 tasDir_;
    TasTapeMeta                 tapeMeta_{};
    std::vector<TasTapeMarker>  tapeMarkers_;
    PagedFrameBuffer            frames_;
    std::vector<TasDesyncFingerprint> recFingerprints_;
    std::vector<TasDesyncFingerprint> refFingerprints_;
    std::vector<TasTelemetrySnapshot> recSnaps_;
    std::vector<TasTelemetrySnapshot> refSnaps_;

    // 8-byte aligned POD structures grouped cleanly to avoid MSVC C4324 padding warnings
    TasFrame                    recTickFrame_{};
    TasFrame                    activeInjectFrame_{};
    TasFingerprintDiff          firstDivergence_{};
    TasDesyncFingerprint        prevPlayFp_{};
    TasTelemetrySnapshot        prevPlaySnap_{};
    TasDesyncFingerprint        verify10RefAnchorA_{};
    TasDesyncFingerprint        verify10RefArena_{};
    TasDesyncFingerprint        verify10CurAnchorA_{};
    TasDesyncFingerprint        verify10CurArena_{};
    TasTelemetrySnapshot        verify10RefAnchorASnap_{};
    TasTelemetrySnapshot        verify10RefArenaSnap_{};
    TasTelemetrySnapshot        verify10CurAnchorASnap_{};
    TasTelemetrySnapshot        verify10CurArenaSnap_{};
    std::vector<TasDesyncFingerprint> verify10RefStream_;
    std::vector<TasDesyncFingerprint> verify10CurStream_;
    std::vector<TasTelemetrySnapshot> verify10RefSnaps_;
    std::vector<TasTelemetrySnapshot> verify10CurSnaps_;
    TasAnimDiag                       f0PreAnimDiag_{};
    TasAnimDiag                       prevPlayAnimDiag_{};
    TasAnimDiag                       curPlayAnimDiag_{};
    TasAnimDiag                       verify10RefF0PreAnimDiag_{};
    TasAnimDiag                       verify10CurF0PreAnimDiag_{};
    std::vector<TasAnimDiag>          verify10RefAnimDiags_;
    std::vector<TasAnimDiag>          verify10CurAnimDiags_;
    std::vector<std::string>          verify10ReportLines_;
    std::string                       verify10RefFpDetail_;

    std::uint64_t               slowCadenceTick_       = 0ULL;
    std::uint64_t               virtualBaseMs_         = 0ULL;
    std::uint64_t               virtualSimFrames_      = 0ULL;
    std::uint64_t               watchdogLastMainTicks_ = 0ULL;
    std::uint64_t               lastPadTick_           = 0ULL;
    std::uint64_t               lastKbTick_            = 0ULL;
    std::uint64_t               lastMouseTick_         = 0ULL;
    std::uint64_t               lastCmdTick_           = 0ULL;
    std::uint64_t               lastCamTick_           = 0ULL;
    std::uintptr_t              preRestartPlayerPtr_   = 0U;
    std::uint64_t               restartStartMs_        = 0ULL;
    std::uint64_t               restartInactiveMs_     = 0ULL;
    std::uint64_t               restartReqId_          = 0ULL;
    std::uint64_t               restartCmdIssuedMs_    = 0ULL;
    std::uint64_t               restartNextRetryMs_    = 0ULL;
    std::uint64_t               verify10TrialStartMs_  = 0ULL;
    std::uint64_t               lastAutoSkipPulseTick_ = 0ULL;
    std::uint64_t               lastNetMoveMs_         = 0ULL; // main-thread Hook #19 online-lobby 10Hz throttle clock
    std::uint64_t               autoVerifyReadySinceMs_= 0ULL;
    AutoVerifyJobConfig         autoVerifyJob_{};
    ProcessExitCallback         customExitCb_          = nullptr;
    void*                       customExitCtx_         = nullptr;

    float                       padHoldSec_[2][32]{};
    float                       kbmHoldSec_[addr::kKbActionHoldCount]{};

    std::uint32_t               watchdogRechainAttempts_ = 0U;
    std::uint32_t               postRestartFfTargetFrame_ = 0xFFFFFFFFU;
    std::uint32_t               lastActiveFrame_       = 0U;
    std::uint32_t               waitingControlPlTicks_ = 0U;
    std::uint32_t               f0DispState_           = 0U;
    std::int32_t                f0QuestTicks_          = 0;
    std::uint32_t               f0WaitTicks_           = 0U;
    std::uint32_t               savedThreadNum_             = 0U;
    std::uint32_t               savedReqThreadNum_          = 0U;
    std::uint32_t               savedRngMode_               = kMhwRngModeSelective;
    std::uint32_t               savedUserShortcutPage_      = 0U;
    std::uint32_t               savedUserArenaShortcutPage_ = 0U;
    float                       savedFpsLimit_              = 60.0f;
    std::uint32_t               savedSwapInterval_     = 1U;
    std::uint32_t               virtualBaseWallFrame_  = 0U;
    std::uint32_t               latchPrevPadOn_        = 0U;
    std::uint32_t               restartQuestId_        = addr::kQuestIdFatalis;
    std::uint32_t               preRestartLeaveSeq_    = 0U;
    std::uint32_t               preRestartEnterSeq_    = 0U;
    std::int32_t                restartCmdResult_      = BETTERINQ_PENDING;
    std::uint32_t               restartRetryCount_     = 0U;
    std::uint32_t               restartAbortRetryCount_= 0U;
    std::uint32_t               verify10TargetFrames_  = 120U;
    std::uint32_t               verify10ArenaFrame_    = 0xFFFFFFFFU;
    std::uint32_t               verify10RefArenaFrame_ = 0xFFFFFFFFU;
    std::uint32_t               verify10CurArenaFrame_ = 0xFFFFFFFFU;
    std::uint32_t               verify10RefFpMatchedFrames_  = 0U;
    std::uint32_t               verify10RefFpTotalFrames_    = 0U;
    std::uint32_t               verify10RefFpFirstDiffFrame_ = 0U;
    std::uint32_t               lastAutoSkipLogQuest_  = 0U;
    std::uint32_t               autoVerifyWarmupQuestId_ = addr::kQuestIdFatalis;
    std::uint32_t               autoVerifyWarmupTrials_  = 2U;
    std::uint16_t               latchPrevHotbarOn_     = 0U;
    std::uint8_t                savedFixedFrameRate_   = 0U;
    char                        lastAutoSkipLogPath_   = 0;
    VerifyFfMode                verify10FfMode_        = VerifyFfMode::Off;
    VerifyFfMode                autoVerifyWarmupFfMode_= VerifyFfMode::Compare;
    RefFpStatus                 verify10RefFpStatus_   = RefFpStatus::None;

    bool                        postRestartTurbo_      = false;
    bool                        postRestartHasFfTarget_= false;
    bool                        verify10TrialUsedTurbo_= false;
    TasFfMode                   verify10TrialFfMode_   = TasFfMode::RenderSkip;
    std::uint64_t               verify10TrialSkipBase_ = 0ULL;
    RenderSkipController        renderSkipCtrl_{};
    PreserveComputeKeySet       preserveComputeKeys_{};
    FfMtController              ffMtCtrl_{};
    std::mutex                  ffMtObserverMx_;
    std::atomic<MhwRngHookHandle> ffMtRngObserverHandle_{ kMhwRngInvalidHandle };
    bool                        ffMtObserverFailLogged_ = false; // guarded by ffMtObserverMx_
    std::atomic<std::uint32_t>  ffMtMainTid_{ 0U };
    FfMtScopeState              ffMtScopeState_{};
    std::atomic<bool>           patchP1Applied_{ false };
    std::atomic<bool>           patchP1AlreadyPatched_{ false };
    bool                        patchP1AttemptedOnMain_ = false;

    // ---- Phase profiler state (see tas_profiler.h) ----
    static unsigned long __stdcall ProfSamplerThreadProc(void* param);
    static std::uint64_t        ProfNow() noexcept;
    void                        ProfOnFrameStart(std::uintptr_t mhMain, void* hook0RetSlot) noexcept;
    void                        ProfValidateLevel2(std::uintptr_t mhMain) noexcept;
    void                        ProfSampleOnce() noexcept;
    void                        ProfStopSamplerThreadLocked(std::uint32_t waitMs, bool pinOnTimeout) noexcept;
    bool                        ProfOnMainThread() const noexcept;
    std::atomic<bool>           profEnabled_{ false };
    std::atomic<bool>           profStopReq_{ false };
    std::atomic<bool>           profSkipNextFrame_{ true };
    std::atomic<bool>           profL2Ready_{ false };
    std::atomic<std::uint32_t>  profPeriodUs_{ 500U };
    std::atomic<std::uint32_t>  profMainTid_{ 0U };
    std::atomic<std::uintptr_t> profMainStackBase_{ 0U };
    std::atomic<std::uintptr_t> profMainStackLimit_{ 0U };
    std::atomic<std::uintptr_t> profMainSlot_{ 0U };
    std::atomic<std::uint64_t>  profRenderDispTicks_{ 0ULL };
    std::atomic<std::uint64_t>  profRenderDispCalls_{ 0ULL };
    std::atomic<bool>           profRenderThreadActive_{ false };
    std::atomic<std::uint64_t>  profSamplerStartQpc_{ 0ULL };
    std::atomic<std::uint64_t>  profSamplerLastQpc_{ 0ULL };
    void*                       profThread_            = nullptr; // guarded by profLifecycleMx_
    void*                       profStopEvent_         = nullptr; // guarded by profLifecycleMx_
    std::uint64_t               profQpcFreq_           = 1ULL;
    std::mutex                  profLifecycleMx_;      // ProfStart / ProfStop / Shutdown ONLY (never taken by hooks/sampler)
    mutable std::mutex          profMx_;               // guards profFrames_ / profSamples_ / profCensus_
    prof::FrameAggregator       profFrames_{};
    prof::SampleAggregator      profSamples_{};
    std::atomic<bool>           profCensusNeeded_{ false };
    prof::MoveLineCensusSnapshot profCensus_{};
    bool                        profFfMtBaseValid_       = false; // guarded by profMx_
    FfMtStatusSnapshot          profFfMtBase_{};                  // guarded by profMx_
    std::uint64_t               profShadowCullSkipBase_  = 0ULL;  // guarded by profMx_
    std::uint64_t               profDrawModelSkipBase_   = 0ULL;  // guarded by profMx_
    std::uint64_t               profNetworkMoveSkipBase_ = 0ULL;  // guarded by profMx_
    std::uint64_t               profMatCbSkipBase_       = 0ULL;  // guarded by profMx_
    std::uint64_t               profEffDrawSkipBase_     = 0ULL;  // guarded by profMx_
    std::uint64_t               profInstDrawSkipBase_    = 0ULL;  // guarded by profMx_
    std::uint64_t               profWwiseSkipBase_       = 0ULL;  // guarded by profMx_
    std::uint64_t               profWwiseQ1DropBase_     = 0ULL;  // guarded by profMx_
    std::uint64_t               profWwiseWaitTicksBase_  = 0ULL;  // guarded by profMx_
    std::atomic<std::uint64_t>  wwiseQ1DropCount_{ 0ULL };
    std::atomic<std::uint32_t>  wwiseQ1MaxUsed_{ 0U };
    std::atomic<std::uint64_t>  wwiseWaitTicks_{ 0ULL };
    std::atomic<std::uint64_t>  wwiseWakeCount_{ 0ULL };
    WwiseWakeFn                 testWwiseWakeFn_         = nullptr;
    bool                        wwiseWakeVerified_       = false;
    std::atomic<std::uint32_t>  profActiveMoveLine_{ 0xFFFFFFFFU };
    std::atomic<std::uint32_t>  profClassCaptureLine_{ 0xFFFFFFFFU };
    std::uint32_t               profClassCaptureRetries_ = 0U;    // main thread only
    std::string                 profLastClassReport_;             // guarded by profMx_
    std::vector<UnitJobItem>    l15PureJobs_;                     // main thread only (reusable Line 15 MT batch)
    std::vector<std::uintptr_t> l15SerialUnits_;                  // main thread only (reusable Line 15 serial tail)
    std::vector<std::uintptr_t> l15QueueDeferred_;                // main thread only (reusable MoveLine queue-drain buffer)
    ExecuteJobFn                testExecuteJobFn_        = nullptr;
    UnitGenericMoveFn           testUnitGenericMoveFn_   = nullptr;
    UnitGenericSetupFn          testUnitGenericSetupFn_  = nullptr;
    UnitOnKillFn                testUnitOnKillFn_        = nullptr;
    MtArrayRemovePtrFn          testMtArrayRemovePtrFn_  = nullptr;
    MtArrayGrowPtrFn            testMtArrayGrowPtrFn_    = nullptr;
    bool                        unitQueueHelpersVerified_= false;
    std::atomic<std::uint32_t>  profFfMtWindowMaxEff_{ 1U };
    std::atomic<std::uint8_t>   profFfMtWindowTurboBlocked_{ static_cast<std::uint8_t>(FfMtBlockReason::None) };
    prof::FrameMarks            profMarks_{};          // main thread only
    prof::FrameExtras           profExtras_{};         // main thread only (render-thread parts via atomics)
    std::uint32_t               profContactsDepth_     = 0U; // main thread only
    bool                        profL2Ok_[prof::kLevel2SpecCount]{};
    bool                        profL2Hooked_[prof::kLevel2SpecCount]{};
    std::atomic<std::uintptr_t> profHookedL2Slot_[prof::kLevel2SpecCount]{};
    std::int16_t                profSiteL2_[prof::kStSiteCount]{};
    bool                        profLineL3Ok_          = false;
    std::uint32_t               profL2OkCount_         = 0U;
    // Main-thread owned cpuopt parallel_contacts neutralizer & temporary Steam session join-block state
    struct SavedSessionLock {
        bool          valid         = false;
        bool          lockedByTas   = false;
        std::uint8_t  origLocked    = 0U;
        std::uint32_t origLobbyType = 0U;
        std::uint64_t lobbyId       = 0ULL;
    };
    SavedSessionLock             savedSessionLocks_[2]{};
    SteamSessionApplyLobbyTypeFn testApplyLobbyTypeFn_          = nullptr;
    bool                         hasSavedParallelContacts_      = false;
    std::uint8_t                 savedParallelContacts_[3]{};
    bool                         parallelContactsNeutralizedLogged_ = false;
    std::uint64_t               simFpsWindowStartMs_   = 0ULL;
    std::uint32_t               simFpsWindowFrames_    = 0U;
    bool                        pendingAutoPause_      = false;
    bool                        lastTickWasActiveSim_  = false;
    bool                        lastTickWasRecording_  = false;
    bool                        lastTickWasPlaying_    = false;
    bool                        lastTickWasLatchStep_  = false;
    bool                        tasOwnsPause_          = false;
    bool                        hasSavedThreadNum_             = false;
    bool                        hasSavedActiveThreadNum_       = false;
    bool                        hasSavedRngMode_               = false;
    bool                        kernelAutoReseedSuppressed_    = false;
    bool                        restartRecAutoReseedRolled_    = false;
    bool                        hasSavedTurboSettings_         = false;
    bool                        hasSavedUserShortcutPage_      = false;
    bool                        hasSavedUserArenaShortcutPage_ = false;
    bool                        virtualClockAnchored_  = false;
    bool                        hasPrevPlaySnap_       = false;
    bool                        hasF0PreAnimDiag_      = false;
    bool                        hasPrevPlayAnimDiag_   = false;
    bool                        hasCurPlayAnimDiag_    = false;
    bool                        sawRestartActive_      = false;
    bool                        sawRestartLeave_       = false;
    bool                        sawLoadingAfterLeave_  = false;
    bool                        sawLoadingFallToZero_  = false;
    bool                        restartUseEarlyCtrlAnchor_ = false;
    bool                        sawSolidLoadingAfterLeave_ = false;
    bool                        sawSolidLoadingExit_       = false;
    bool                        prevCmdAllowed_        = false;
    bool                        restartCmdDone_        = false;
    bool                        preRestartInQuest_     = false;
    bool                        restartWaitLogged_     = false;
    bool                        restartStage1NudgeSent_= false;
    bool                        verify10HasRef_        = false;
    bool                        verify10HasRefArena_   = false;
    bool                        verify10CurHasAnchorA_ = false;
    bool                        verify10CurHasArena_   = false;
    bool                        watchdogStaticWarned_  = false;
    bool                        autoVerifyExitOnComplete_     = false;
    bool                        autoVerifyAutoSkipCgOverride_ = false;
    bool                        verify10RefFpCheckActive_     = false;
    bool                        verify10RefFpDiffFound_       = false;
    bool                        verify10RequireRefFp_         = false;
    bool                        warnedNativeChatOpen_         = false;
    bool                        splicedRecording_             = false;

    // Auto-Record & Unified Quest-Completion Auto-Save state (main-thread owned; lastAutoSavedTape_ under stateMx_)
    bool                        autoRecActive_                    = false;
    bool                        autoRecSuppressedUntilNextQuest_  = false;
    bool                        autoRecMultiWarned_               = false;
    bool                        autoRecWatcherInit_               = false;
    bool                        autoRecPrevInQuest_               = false;
    std::int32_t                autoRecPrevBiqRestartStage_       = -1;
    std::uint32_t               autoRecPrevWorldEnterSeq_         = 0U;
    std::uint32_t               autoRecQuestId_                   = 0U;
    bool                        recSawInQuest_                    = false;
    bool                        recSawClear_                      = false;
    bool                        recSawFail_                       = false;
    std::string                 lastAutoSavedTape_;

    // Generic weapon sweetspot controller state (strictly leaf mutex; lock-free fast-path atomic)
    mutable std::mutex          sweetspotMx_;
    std::atomic<bool>           sweetspotActive_{ false };
    SweetspotConfig             sweetspotCfg_{};
    SweetspotStats              sweetspotStats_{};

    // Main-thread saved user `mhw.thk` / `mhw.crit` / sweetspot profile across PLAY/VERIFY
    bool                        hasSavedUserRngProfile_ = false;
    bool                        rngProfileCapturedAtF0_ = false;
    TasRngProfile               savedUserRngProfile_{};

    // Phase 1A: Condition-Gated Stepping + Hot-Edit generation + Dual-Channel IPC
    std::atomic<std::uint64_t>  tapeEditGen_{ 1ULL };
    std::atomic<bool>           condStepActive_{ false };
    TasCondStepSpec             condStepSpec_{};
    TasTelemetrySnapshot        condStepStartSnap_{};
    TasTelemetrySnapshot        condStepPrevSnap_{};
    std::uint32_t               condStepElapsed_        = 0U;
    bool                        condStepSawHitstop_     = false;
    bool                        condStepTriggered_      = false;
    bool                        condStepTimedOut_       = false;
    bool                        condStepArmNextTick_    = false;
    std::string                 condStepLastReason_;

    TasIpcServer                ipcServer_;
    TasShmBody                  shmScratch_{};
    TasTelemetrySnapshot        lastPublishedSnap_{};
    bool                        hasLastPublishedSnap_   = false;
    std::atomic<bool>           shmDirty_{ true };
    std::uint64_t               shmLastPublishMs_       = 0ULL;
    std::uint64_t               shmFpRingWriteCount_    = 0ULL;

    // Better-IN-Q loadout switching state (main-thread owned)
    static constexpr std::uint64_t kDefaultHubLoadoutSettleMs  = 600ULL;
    static constexpr std::uint64_t kDefaultExtBiqHubIdleMs     = 2500ULL;
    static constexpr std::uint64_t kDefaultQuestMismatchGraceMs = 1500ULL;
    static constexpr std::int32_t  kBiqResolveError            = -99;
    std::int32_t                restartRequestedBiqSetId_   = kBiqSetAuto;
    std::int32_t                restartResolvedBiqSetId_    = kBiqSetSkip;
    std::string                 restartResolvedBiqSetName_;
    bool                        restartLoadoutPrepared_     = false;
    bool                        restartHubPouchRefillOnly_  = false;
    std::int32_t                restartHubRefillItemStore_  = 0;
    std::int32_t                restartHubRefillFood_       = 0;
    bool                        restartHubRefillLinkRadial_ = false;
    bool                        restartExternalBiq_         = false;
    bool                        sawHubReturnLeave_        = false;
    std::int32_t                prevRecBiqRestartStage_   = -1;
    std::uint64_t               hubLoadoutSettleStartMs_  = 0ULL;
    std::uint64_t               hubLoadoutSettleMs_       = kDefaultHubLoadoutSettleMs;
    std::uint64_t               extBiqHubIdleSinceMs_     = 0ULL;
    std::uint64_t               extBiqHubIdleMs_          = kDefaultExtBiqHubIdleMs;
    std::uint64_t               questMismatchSinceMs_     = 0ULL;
    std::uint64_t               questMismatchGraceMs_     = kDefaultQuestMismatchGraceMs;
    std::int32_t                lastAppliedBiqSetId_       = -1;
    std::int32_t                lastObservedBiqActiveSet_  = -1;
    bool                        biqActiveSetPatchedToNone_ = false;
    bool                        biqSawPatchedNone_         = false;
    void                        ObserveBiqStatus(const BetterINQ_Status& st) noexcept;
    std::int32_t                EffectiveBiqActiveSet(const BetterINQ_Status& st) const noexcept;
    BetterINQ_Status            cachedShmBiqStatus_{};
    std::uint64_t               lastShmBiqPollMs_         = 0ULL;
    std::uint64_t               lastShmBiqConnectTryMs_   = 0ULL;
    std::uint64_t               lastShmRngPollMs_         = 0ULL;
    bool                        hasCachedLiveThk_         = false;
    bool                        hasCachedLiveCrit_        = false;
    std::string                 cachedLiveThkPreset_;
    std::string                 cachedLiveCritMode_;
    std::string                 cachedLiveCritRate_;
};

} // namespace tas
