#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS Engine — Shared Types, Status & Profile PODs
// ============================================================================
//    - Fixed 60Hz deterministic timing, virtualized wall-clock, single-thread
//      toggle (`sMhMain+0xD0=1`), auto `mhw_rng` TAKEOVER lock/restore,
//      Turbo Tier-1, exact-60Hz 1/N Slow-Mo
//    - Pause / Input Latch (Pad + KBM `F1-F4`/`1-8` + Cam) / `+N` Step /
//      0-overshoot Frame-K Auto-Pause
//    - Better-IN-Q Frame-0 Sync Barrier, auto-save on leaving RECORDING,
//      and automated `verify10` determinism gate + field-level report
// ============================================================================
#include "tas_config_macros.h"
#include "mhw_crit_api.h"
#include "mhw_rng_api.h"
#include "mhw_thk_api.h"
#include "mhw_world_api.h"
#include "tas_addresses.h"
#include "tas_betterinq.h"
#include "tas_condstep.h"
#include "tas_ff_mt.h"
#include "tas_freecam.h"
#include "tas_hook.h"
#include "tas_hotkeys.h"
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

enum class HubWarmupContinuation : std::uint8_t {
    None     = 0,
    Play     = 1,
    Verify10 = 2
};

struct HubWarmupContext {
    HubWarmupContinuation continuation      = HubWarmupContinuation::None;
    std::uint32_t         questId           = 0U;
    bool                  postTurbo         = false;
    bool                  postHasFfTarget   = false;
    bool                  postSpliceAfter   = false;
    std::uint32_t         postFfTargetFrame = 0xFFFFFFFFU;
    std::uint32_t         verifyTrials      = 10U;
    VerifyFfMode          verifyFfMode      = VerifyFfMode::Off;
    std::uint32_t         verifyMaxFrames   = 0U;
    bool                  fromDevAutoVerify = false;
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

#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4324) // structure padded due to alignas(8) in TasShmRewindInfo
#endif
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
    std::uint32_t        autoSkipCgDelayTicks = 0U;
    TasPlayEndMode       playEndMode          = TasPlayEndMode::Pause;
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
    TasShmRewindInfo     rewind{};
    std::uint32_t        rewindFlags          = 0U;
    TasFreeCamConfig     freeCamCfg{};
    bool                 freeCamDetached      = false;
    bool                 freeCamSimTainted    = false;
};
#ifdef _MSC_VER
#pragma warning(pop)
#endif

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


enum class AutoRecWatchdogTrigger : std::uint8_t {
    None         = 0,
    BiqHubDepart = 1,
    QuestEnter   = 2
};

struct AutoRecWatchdogInput {
    bool          prevInQuest              = false;
    bool          inQuest                  = false;
    bool          suppressedUntilNextQuest = false;
    bool          questEnded               = false;
    bool          hasBiqStatus             = false;
    std::uint32_t biqStage                 = 0U;
    std::int32_t  prevBiqRestartStage      = -1;
    std::int32_t  biqRestartStage          = 0;
    std::uint32_t prevWorldEnterSeq        = 0U;
    std::uint32_t worldEnterSeq            = 0U;
};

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

enum class TasRestartStage : std::uint8_t {
    None              = 0,
    IssueRequest      = 1,
    WaitingLeave      = 2,
    WaitingControl    = 3,
    ResetToHub        = 4,
    WaitingHubReturn  = 5,
    HubApplyLoadout   = 6,
    WaitingHubLoadout = 7
};

enum class TasPendingCmdKind : std::uint8_t {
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
    SetAutoRec      = 19,
    RewindTo        = 20,
    SaveStateSlot   = 21,
    LoadStateSlot   = 22,
    RewindClear     = 23,
    RewindSetConfig = 24,
    SetFfMode         = 25,
    SetLatch          = 26,
    ClearLatch        = 27,
    SaveUiConfig      = 28,
    SetTargetFps      = 29,
    SetFfMt1x         = 30,
    ResetFfMtTripwire = 31,
    SetAutoSkipCg     = 32,
    SetJoinBlock      = 33,
    SetSweetspot      = 34,
    ExecMiraCmd       = 35,
    ApplyTapeRng      = 36,
    SetMarker         = 37,
    DeleteMarker      = 38,
    FfToMarker        = 39,
    SetTapeBiqMeta    = 40,
    RefreshBiqSets    = 41,
    RefreshTapeList   = 42,
    DeleteTape        = 43,
    RestoreBackup     = 44,
    EditSetFrame      = 45,
    EditInsertFrames  = 46,
    EditDeleteFrames  = 47,
    EditTruncateFrames= 48,
    UndoEdit          = 49,
    RedoEdit          = 50,
    EditAimHead       = 51,
    UpdateHotkeys     = 52,
    SetAutoSkipCgDelay= 53,
    RenameTape        = 54,
    SetPlayEndMode    = 55,
    StampTapeEquip    = 56,
    ClearTapeEquip    = 57,
    SetEquipConfig    = 58,
    StampEquipFromBiq = 59,
    SetFreeCam        = 60
};

struct TasEquipConfigSnapshot {
    bool hasEmbeddedEquip = false;
    bool hasEmbeddedItems = false;
    bool applyEquip       = true;
    bool applyLayered     = false;
    bool applyItems       = true;
    bool embedOnRecord    = true;
    bool scratchActive    = false;
};

struct TasPendingCmd {
    TasPendingCmdKind kind       = TasPendingCmdKind::None;
    std::uint32_t     argU32     = 0U;
    std::uint32_t     argU32_2   = 0U;
    std::uint32_t     argU32_3   = 0U;
    std::int32_t      argI32     = kBiqSetAuto;
    float             argF32     = 0.0f;
    float             argF32_2   = 0.0f;
    float             argF32_3   = 0.0f;
    bool              argBool    = false;
    bool              argBool2   = false;
    PostRestartAction postAction = PostRestartAction::Pause;
    VerifyFfMode      verifyFf   = VerifyFfMode::Off;
    TasCondStepSpec   condSpec{};
    TasShmLatchPod    latchPod{};
    TasFrame          framePod{};
    TasHotkeyConfig   hotkeyCfg{};
    std::string       argStr;
    std::string       argStr2;
};

enum class TasEditUndoKind : std::uint8_t {
    SetFrame       = 0,
    InsertFrames   = 1,
    DeleteFrames   = 2,
    TruncateFrames = 3
};

struct TasEditUndoEntry {
    TasEditUndoKind            kind       = TasEditUndoKind::SetFrame;
    std::uint32_t              startFrame = 0U;
    std::uint32_t              count      = 0U;
    std::vector<TasFrame>      oldFrames;
    std::vector<TasFrame>      newFrames;
    std::vector<TasTapeMarker> oldMarkers;
    std::vector<TasTapeMarker> newMarkers;
};

#if TAS_DEV_TOOLS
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
#endif

enum class TasRefFpStatus : std::uint8_t {
    None  = 0,
    Exact = 1,
    Diff  = 2
};

struct SavedSessionLock {
    bool          valid         = false;
    bool          lockedByTas   = false;
    std::uint8_t  origLocked    = 0U;
    std::uint32_t origLobbyType = 0U;
    std::uint64_t lobbyId       = 0ULL;
};

using ProcessExitCallback          = void(*)(std::uint32_t exitCode, void* userCtx);
using ExecuteJobFn                 = void(__fastcall*)(std::uintptr_t sMain, std::uint32_t flags, void* jobs, std::uint32_t count, std::uintptr_t arg5);
using UnitGenericMoveFn            = void(__fastcall*)(std::uintptr_t unit);
using UnitGenericSetupFn           = void(__fastcall*)(std::uintptr_t unit);
using UnitOnKillFn                 = void(__fastcall*)(std::uintptr_t sUnit, std::uintptr_t unit);
using MtArrayRemovePtrFn           = void(__fastcall*)(std::uintptr_t mtArray, std::uintptr_t ptr);
using MtArrayGrowPtrFn             = void(__fastcall*)(std::uintptr_t mtArray, std::uint32_t newCap);
using SteamSessionApplyLobbyTypeFn = void(__fastcall*)(std::uintptr_t steamSession, std::uint32_t lobbyType);
using WwiseWakeFn                  = void(__fastcall*)(std::uintptr_t updateThread);

} // namespace tas
