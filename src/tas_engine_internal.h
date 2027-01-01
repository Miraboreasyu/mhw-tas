#pragma once
#include "tas_engine.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>

#include <atomic>
#include <cstdint>
#include <string>

namespace tas::engine_detail {

constexpr float         kFixedFps               = 60.0f;
constexpr float         kFixedDeltaTime         = 1.0f;
constexpr float         kFixedDeltaSec          = 1.0f / 60.0f;
constexpr float         kMinTargetFps           = 30.0f;
constexpr float         kMaxTargetFps           = 240.0f;
constexpr float         kTurboFpsLimit          = 1000000.0f; // Never 0.0f (div-by-zero hang in updateTiming)

inline float SanitizeTargetFps(float fps) noexcept {
    if (!std::isfinite(fps) || fps < kMinTargetFps) return kFixedFps;
    if (fps > kMaxTargetFps) return kMaxTargetFps;
    return fps;
}

inline bool IsLegacyFixed60Fps(float fps) noexcept {
    return std::fabs(fps - 60.0f) < 0.01f;
}

inline float ComputeFixedDt60(float targetFps) noexcept {
    const float safeFps = SanitizeTargetFps(targetFps);
    return IsLegacyFixed60Fps(safeFps) ? kFixedDeltaTime : (60.0f / safeFps);
}

inline float ComputeFixedDtSec(float targetFps) noexcept {
    const float safeFps = SanitizeTargetFps(targetFps);
    return IsLegacyFixed60Fps(safeFps) ? kFixedDeltaSec : ((60.0f / safeFps) / 60.0f);
}

inline std::uint64_t ComputeVirtualClockMs(std::uint64_t baseMs,
                                           std::uint64_t simFrames,
                                           float targetFps) noexcept {
    const float safeFps = SanitizeTargetFps(targetFps);
    if (IsLegacyFixed60Fps(safeFps)) {
        return baseMs + (simFrames * 1000ULL) / 60ULL;
    }
    return baseMs + static_cast<std::uint64_t>(
        (static_cast<double>(simFrames) * 1000.0) / static_cast<double>(safeFps));
}
constexpr std::uint32_t kDefaultVerify10Frames  = 120U;       // 2.0s neutral check when no tape loaded
constexpr std::uint64_t kRestartTimeoutMs       = 45000ULL;   // Outer safety net for cold Hub load + retries (#110)
// Canonical monotonic phase alignment (#103): 420000 = 7 * 60000 is divisible by
// 2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 15, 16, 20, 25, 30, 60, 100, 120, 600, 1000
// so uMhCamera (% 3), cPlayerTarget (& 1), 0x1411DF570 (% N), and % 100 share exact phase on every run!
constexpr std::uint32_t kWallFramePhaseAlign    = 420000U;
constexpr std::uint64_t kWallMsPhaseAlign       = 60000ULL;

inline void AlignVirtualClockBases(std::uint64_t  rawWallMs,
                                   std::uint32_t  rawWallFrame,
                                   std::uint64_t& outBaseMs,
                                   std::uint32_t& outBaseWf) noexcept {
    const std::uint64_t alignedWf =
        ((static_cast<std::uint64_t>(rawWallFrame) / static_cast<std::uint64_t>(kWallFramePhaseAlign)) + 1ULL) *
        static_cast<std::uint64_t>(kWallFramePhaseAlign);
    outBaseWf = static_cast<std::uint32_t>(alignedWf);
    outBaseMs = ((rawWallMs / kWallMsPhaseAlign) + 1ULL) * kWallMsPhaseAlign;
}

using MainUpdateTimingFn = void(__fastcall*)(std::uintptr_t mhMain);
using UnitSortMoveLineFn = void(__fastcall*)(std::uintptr_t moveLine,
                                             std::uintptr_t outJobArray,
                                             std::uint32_t* outJobCount);
using SMhPadMoveFn       = void(__fastcall*)(std::uintptr_t sMhPad);
using SMhKeyboardMoveFn  = void(__fastcall*)(std::uintptr_t sMhKb);
using SMhMouseMoveFn     = void(__fastcall*)(std::uintptr_t sMhMouse);
using PlCmdCtrlUpdateFn        = void(__fastcall*)(std::uintptr_t cmdCtrl);
using CameraMoveFn             = void(__fastcall*)(std::uintptr_t camUnit);
using ObjColConsumeContactsFn  = void(__fastcall*)(std::uintptr_t cpObjCol);
using DispatchRenderWorkersFn  = void(__fastcall*)(std::uintptr_t sMhRender);
using SMhRenderMoveFn          = void(__fastcall*)(std::uintptr_t sMhRender);
using SMhRenderUpdateDynResFn  = void(__fastcall*)(std::uintptr_t sMhRender);
using UmbraShadowCullFn        = std::uint8_t(__fastcall*)(std::uintptr_t sUmbra,
                                                           std::uintptr_t camData,
                                                           std::uintptr_t shadowData);
using UmbraCameraCullFn        = std::uint8_t(__fastcall*)(std::uintptr_t sUmbra,
                                                           std::uintptr_t camData);
using SMhSceneMoveFn           = void(__fastcall*)(std::uintptr_t sMhScene);
using SMhSpeedTreeMoveFn       = void(__fastcall*)(std::uintptr_t sMhSpeedTree);
using SMhUnitMoveAfterLineFn   = void(__fastcall*)(std::uintptr_t sUnit, std::uint32_t lineIdx);
using GuiObjEffectDrawFn       = void(__fastcall*)(std::uintptr_t guiObjEffect, std::uintptr_t guiDrawCtx);
using BaseModelDrawModelFn     = void(__fastcall*)(std::uintptr_t model,
                                                   std::uintptr_t cDraw,
                                                   std::uintptr_t modelRes,
                                                   std::uintptr_t matRes,
                                                   std::uintptr_t drawCtx);
using SMhInstancingV50Fn       = void(__fastcall*)(std::uintptr_t sMhInstancing);
using NetworkMoveFn            = void(__fastcall*)(std::uintptr_t sNet);
using UnitMoveLineFn           = void(__fastcall*)(std::uintptr_t sUnit, std::uint32_t lineIdx);
using IsCommandAllowedFn       = std::uint8_t(__fastcall*)(std::uintptr_t cmdCtrl, std::int32_t cmdId);

enum class NetSessionStatus : std::uint8_t {
    Unknown         = 0,
    StrictlyOffline = 1,
    OnlineSession   = 2
};

struct SteamSessionSlotInfo {
    bool           valid        = false;
    bool           hostOnline   = false;
    std::uintptr_t steamSession = 0U;
    std::uint64_t  lobbyId      = 0ULL;
    std::uint8_t   isLocked     = 0U;
    std::uint8_t   isHost       = 0U;
    std::uint8_t   isOnline     = 0U;
    std::uint32_t  lobbyType    = 0U;
};

struct UnitMoveLineHeaderInfo {
    bool           skipLine    = false;
    bool           queuesEmpty = false;
    std::uintptr_t head        = 0U;
    float          mainDt      = 0.0f;
    float          targetFps   = 60.0f;
    float          scale       = 1.0f;
};

using UnitDeletingDtorFn = void(__fastcall*)(std::uintptr_t unit, std::uint32_t flags);


struct QuestMultiplayerState {
    bool          hasNetwork         = false;
    bool          questSessionOnline = false;
    bool          isGuest            = false;
    bool          isVillage          = false;
    std::uint32_t questMemberCount   = 0U;
    std::uint32_t hostIdx            = 0xFFFFFFFFU;
    std::uint32_t selfIdx            = 0xFFFFFFFFU;
    std::uint32_t aliveQuestPlayers  = 0U;
    std::uint32_t localQuestPlayers  = 0U;
    std::uint32_t remoteQuestPlayers = 0U;
    bool          isMultiplayer      = false;
};

#if TAS_DEV_TOOLS
struct AutoExitThreadArgs {
    std::uint32_t exitCode;
};


#endif

inline bool HostSupportsEngineMode(const MhwRngHostApi* host) noexcept {
    return host != nullptr &&
           host->structSize >= (offsetof(MhwRngHostApi, GetEngineMode) + sizeof(host->GetEngineMode)) &&
           host->SetEngineMode != nullptr &&
           host->GetEngineMode != nullptr;
}

inline bool HostSupportsSetMasterSeed(const MhwRngHostApi* host) noexcept {
    return host != nullptr &&
           host->structSize >= (offsetof(MhwRngHostApi, SetMasterSeed) + sizeof(host->SetMasterSeed)) &&
           host->SetMasterSeed != nullptr;
}

inline bool HostSupportsGetEpoch(const MhwRngHostApi* host) noexcept {
    return host != nullptr &&
           host->structSize >= (offsetof(MhwRngHostApi, GetEpoch) + sizeof(host->GetEpoch)) &&
           host->GetEpoch != nullptr;
}

inline bool HostSupportsGetCondSlotInfo(const MhwRngHostApi* host) noexcept {
    return host != nullptr &&
           host->structSize >= (offsetof(MhwRngHostApi, GetCondSlotInfo) + sizeof(host->GetCondSlotInfo)) &&
           host->GetCondSlotInfo != nullptr;
}

inline bool IsUserPtr(std::uintptr_t p) noexcept { return mhw_sdk::IsValidUserPtr(p, 0x7ULL); }
inline float ClampUnit(float v) noexcept {
    if (!std::isfinite(v)) return 0.0f;
    if (v < -1.0f) return -1.0f;
    if (v >  1.0f) return  1.0f;
    return v;
}

inline float Clamp01(float v) noexcept {
    if (!std::isfinite(v)) return 0.0f;
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

inline float StickMag(float x, float y) noexcept {
    const float m = std::sqrt(x * x + y * y);
    return (m > 1.0f) ? 1.0f : m;
}


inline void UpdateAtomicMaxU32(std::atomic<std::uint32_t>& dst, std::uint32_t val) noexcept {
    std::uint32_t cur = dst.load(std::memory_order_relaxed);
    while (val > cur && !dst.compare_exchange_weak(cur, val, std::memory_order_acq_rel, std::memory_order_relaxed)) {}
}

constexpr std::uint32_t kWwiseQ1WakeThreshold         = 256U;
constexpr std::uint32_t kWwiseQ1BackpressureThreshold = 512U;
constexpr std::uint64_t kWwiseQ1BackpressureMaxWaitMs = 200ULL;

extern thread_local int            g_consumeContactsDepth;
extern thread_local bool           g_consumeContactsIsCombat;
extern thread_local std::uintptr_t g_consumeContactsObjCol;
extern thread_local std::uint32_t  g_guiObjEffectDrawDepth;
extern thread_local std::uint32_t                   g_vfxUnitMoveDepth;
extern std::atomic<TasEngine::UnitGenericMoveFn>    g_vfxActiveGenMoveFn;
extern std::atomic<const MhwRngHostApi*>            g_vfxActiveHost;

using Wwise1ArgFn    = void(__fastcall*)(std::uintptr_t);
using WwiseQueue1Fn  = std::uint8_t(__fastcall*)(std::uintptr_t, std::uintptr_t);
using SMhMainMoveFn  = void(__fastcall*)(std::uintptr_t mhMain);
using WwiseQ1DrainFn = void(__fastcall*)(std::uintptr_t queue);
using SMhCameraMoveFn = void(__fastcall*)(std::uintptr_t sMhCam);

#if TAS_DEV_TOOLS
struct ProfCalleeCtx {
    std::uintptr_t exeBase;
    std::uintptr_t exeEnd;
};
#endif

// ---- tas_mem_ffmt_seh.cpp ----
std::uint64_t GetQpcFreqCached() noexcept;
std::uint64_t GetQpcTicksNow() noexcept;
bool ApplyPatchP1AtomicSEH(std::uintptr_t site, bool& outAppliedByUs, bool& outAlreadyPatched) noexcept;
bool RestorePatchP1AtomicSEH(std::uintptr_t site) noexcept;
bool CountLiveMainWorkersSEH(std::uintptr_t mhMain, std::uint32_t& outLiveWorkers) noexcept;
bool TryRaiseMainThreadNumForScopeSEH(std::uintptr_t mhMain, std::uint32_t targetThreads, std::uint32_t& outSavedCC) noexcept;
void RestoreMainThreadNumAfterScopeSEH(std::uintptr_t mhMain, std::uint32_t savedCC) noexcept;
void Invoke1ArgWithProfSlotSEH(void(__fastcall* orig)(std::uintptr_t), std::uintptr_t arg, std::atomic<std::uintptr_t>* profBaseSlot);
void InvokeMainThreadScope1ArgSEH(void(__fastcall* orig)(std::uintptr_t), std::uintptr_t arg, std::uintptr_t mhMain, std::uint32_t targetThreads, FfMtScopeState* scopeState, FfMtScope scope, bool& outRaised, std::atomic<std::uintptr_t>* profBaseSlot = nullptr);
bool TryRaiseUmbraThreadsForScopeSEH(std::uintptr_t sUmbra, std::uint32_t maxTargetThreads, std::uint32_t& outSavedActive) noexcept;
void RestoreUmbraThreadsAfterScopeSEH(std::uintptr_t sUmbra, std::uint32_t savedActive) noexcept;
std::uint8_t InvokeUmbraShadowScopeSEH(UmbraShadowCullFn orig, std::uintptr_t sUmbra, std::uintptr_t camData, std::uintptr_t shadowData, std::uint32_t maxTargetThreads, FfMtScopeState* scopeState, bool& outRaised);
std::uint8_t InvokeUmbraCameraScopeSEH(UmbraCameraCullFn orig, std::uintptr_t sUmbra, std::uintptr_t camData, std::uint32_t maxTargetThreads, FfMtScopeState* scopeState, bool& outRaised);
void InvokeGuiObjEffectDrawSEH(GuiObjEffectDrawFn orig, std::uintptr_t guiObjEffect, std::uintptr_t guiDrawCtx, std::uint32_t* depthSlot, const MhwRngHostApi* fastBypassHost);
bool ReadUnitMoveLineMetaSEH(std::uintptr_t sUnit, std::uint32_t lineIdx, std::uintptr_t& outHead, std::uint32_t& outFlags, std::uint16_t& outCount) noexcept;
bool ScanUnitLineForWaterWaveSEH(std::uintptr_t head, std::uintptr_t waterWaveVft, bool& outHasWaterWave) noexcept;
#if TAS_DEV_TOOLS
bool ReadUnitVftSEH(std::uintptr_t unit, std::uintptr_t& outVft) noexcept;
bool ReadUnitPerfCountersSEH(std::uintptr_t unit, std::uint32_t& outUs, std::uint32_t& outCnt) noexcept;
#endif
bool ReadVfxUnitPuritySEH(std::uintptr_t exeBase, std::uintptr_t unit, VfxUnitPurityInput& outIn) noexcept;
bool TryForceUnitUseLockSEH(std::uintptr_t sUnit, std::uint8_t& outSavedLock) noexcept;
void RestoreUnitUseLockSEH(std::uintptr_t sUnit, std::uint8_t savedLock) noexcept;
void InvokeMoveLineExecuteJobScopeSEH(TasEngine::ExecuteJobFn execFn, std::uintptr_t mhMain, UnitJobItem* jobs, std::uint32_t jobCount, std::uint32_t targetThreads, FfMtScopeState* scopeState, FfMtScope scope, bool& outRaised);
void InvokeVfxMoveLineExecuteJobScopeSEH(TasEngine::ExecuteJobFn execFn, std::uintptr_t mhMain, std::uintptr_t sUnit, UnitJobItem* jobs, std::uint32_t jobCount, std::uint32_t targetThreads, FfMtScopeState* scopeState, FfMtScope scope, bool& outRaised);
void CaptureTripMainInfoSEH(std::uintptr_t mhMain, std::uint32_t curTid, std::uint32_t& outCC, std::uint32_t& outD0, std::uint32_t& outWorkerIdx) noexcept;
std::uint32_t CaptureTripStackBackTraceSEH(std::uintptr_t* outFrames, std::uint32_t maxFrames) noexcept;

// ---- tas_mem_mt_purify.cpp ----
bool IsObjCollisionPureInactiveUnsafe(std::uintptr_t exeBase, std::uintptr_t comp) noexcept;
bool IsChainManagerPureEmptyUnsafe(std::uintptr_t exeBase, std::uintptr_t comp) noexcept;
bool IsBindInstCtrlPureUnsafe(std::uintptr_t exeBase, std::uintptr_t comp) noexcept;
bool IsBindLightCtrlPureUnsafe(std::uintptr_t exeBase, std::uintptr_t comp) noexcept;
bool ReadWwiseListenerPosSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, float outPos[3]) noexcept;
bool IsWwiseTimelinePureUnsafe(std::uintptr_t exeBase, std::uintptr_t unit, std::uintptr_t comp, bool hasListenerPos, const float listenerPos[3]) noexcept;
bool IsConstraintLightCtrlPureUnsafe(std::uintptr_t exeBase, std::uintptr_t comp) noexcept;
bool WalkCompMoveListPureUnsafe(std::uintptr_t exeBase, std::uintptr_t unit, std::uintptr_t head, bool allowObjColl, bool allowChainMgr, bool allowBindCtrl, bool allowBindLight, bool allowWwiseTimeline, bool allowConstraintLight, bool hasListenerPos, const float listenerPos[3], std::uintptr_t* outRejectedComp) noexcept;
bool ReadLine15UnitPuritySEH(std::uintptr_t exeBase, std::uintptr_t unit, Line15UnitPurityInput& outIn, bool hasListenerPos = false, const float listenerPos[3] = nullptr, std::uintptr_t* outRejectedComp = nullptr) noexcept;
bool ReadUnitMoveLineHeaderSEH(std::uintptr_t sMain, std::uintptr_t sUnit, std::uint32_t lineIdx, UnitMoveLineHeaderInfo& out) noexcept;
bool WriteUnitMoveLineDeltasSEH(std::uintptr_t sUnit, std::uint32_t lineIdx, float mainDt, float targetFps, float scale) noexcept;
void WriteUnitMoveLineElapsedUsSEH(std::uintptr_t sUnit, std::uint32_t lineIdx, std::uint32_t elapsedUs) noexcept;
bool ReadUnitNextSEH(std::uintptr_t unit, std::uintptr_t& outNext) noexcept;
bool ReadUnitNextAndStateSEH(std::uintptr_t unit, std::uintptr_t& outNext, std::uint32_t& outState) noexcept;
bool ReadUnitMoveLineHeadSEH(std::uintptr_t sUnit, std::uint32_t lineIdx, std::uintptr_t& outHead) noexcept;
bool VerifyUnitQueueHelpersSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept;
bool CanDrainMoveLineQueuesSEH(std::uintptr_t sUnit, std::uint32_t lineIdx) noexcept;
bool ReadMainMtActiveFlagSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept;
bool ReadUnitActiveMaskSEH(std::uintptr_t sUnit, std::uint64_t& outMask) noexcept;
bool ReadMtArrayCountAndDataSEH(std::uintptr_t arr, std::uint32_t& outCount, std::uintptr_t& outData) noexcept;
bool ReadMtArrayElemSEH(std::uintptr_t data, std::uint32_t idx, std::uintptr_t& outElem) noexcept;
bool ReadUnitStateAndMaskSEH(std::uintptr_t unit, std::uint32_t& outState, std::uint64_t& outGroupMask) noexcept;
bool WriteUnitStateSEH(std::uintptr_t unit, std::uint32_t newState) noexcept;
bool PushMainQueuedJobSEH(std::uintptr_t mhMain, std::uintptr_t arg0, std::uintptr_t fnAddr, bool& outFull) noexcept;
void ClearMtArrayCountSEH(std::uintptr_t arr) noexcept;
void AppendMtArrayDeferredSEH(std::uintptr_t arr, std::uintptr_t elem, TasEngine::MtArrayGrowPtrFn growFn) noexcept;
void InvalidateMoveLineJobCacheSEH(std::uintptr_t sUnit, std::uint32_t uLine) noexcept;
void UnlinkKilledUnitSEH(bool mainMtActive, std::uintptr_t sUnit, std::uintptr_t unit, TasEngine::MtArrayRemovePtrFn removeLateFn);
bool ReadUnitDeletingDtorSEH(std::uintptr_t unit, UnitDeletingDtorFn& outDtor) noexcept;
void DrainMoveLineQueuesOnMainThread(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uintptr_t mhMain, std::uintptr_t sUnit, std::uint32_t lineIdx, TasEngine::ExecuteJobFn execJobFn, TasEngine::UnitGenericSetupFn setupFn, TasEngine::UnitOnKillFn onKillFn, TasEngine::MtArrayRemovePtrFn removeLateFn, TasEngine::MtArrayGrowPtrFn growArrayFn, std::vector<std::uintptr_t>& deferred);

// ---- tas_mem_clock.cpp ----
NetSessionStatus ClassifyNetworkSessionSEH(std::uintptr_t sNet) noexcept;
bool NeutralizeParallelContactsSEH(std::uintptr_t exeBase, std::uintptr_t mhMain, bool captureOrig, std::uint8_t outOrig[3], bool& outCaptured, bool& outWroteNonZero) noexcept;
bool ReadParallelContactsStateSEH(std::uintptr_t exeBase, std::uintptr_t mhMain, std::uint8_t outVals[3], std::uint8_t& outCollEnabled) noexcept;
bool RestoreParallelContactsSEH(std::uintptr_t exeBase, std::uintptr_t mhMain, const std::uint8_t saved[3]) noexcept;
bool ReadSteamSessionSlotSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::size_t slot, SteamSessionSlotInfo& out) noexcept;
bool ApplySteamSessionLockSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uintptr_t steamSession, std::uint8_t targetLocked, std::uint32_t curLobbyType, std::uint32_t targetLobbyType, TasEngine::SteamSessionApplyLobbyTypeFn testFnOrNull) noexcept;
bool VerifyWwiseWakeHelperSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept;
bool VerifySCameraMoveHelperSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept;
bool ReadWwiseQueue1UsageSEH(std::uintptr_t queue, std::uint32_t& outUsed) noexcept;
bool ReadWwiseReqOpcodeSEH(std::uintptr_t req, std::uint32_t& outOpcode) noexcept;
bool InvokeWwiseWakeSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, TasEngine::WwiseWakeFn wakeFn) noexcept;
bool ReadWwiseManagerStatsSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint32_t& outGameObj, std::uint32_t& outCulling, std::uint32_t& outPendingStop) noexcept;
bool PreserveMonotonicWallClockSEH(std::uintptr_t mhMain) noexcept;
bool ReadMainTimingFieldsSEH(std::uintptr_t mhMain, std::uint64_t& outWallMs, std::uint32_t& outWallFrame, std::uint8_t& outFixedFr, float& outFpsLimit, std::uint32_t& outReqThreads, std::uint8_t& outPauseNext, std::uint8_t& outPausedIdle) noexcept;
bool ReadMainThreadFieldsSEH(std::uintptr_t mhMain, std::uint8_t& outCreated, std::uint32_t& outThreadNum, std::uint32_t& outReqThreadNum) noexcept;
bool WriteMainThreadNumsSEH(std::uintptr_t mhMain, bool writeActiveThreadNum, std::uint32_t activeThreadNum, std::uint32_t reqThreadNum) noexcept;
bool StopPadVibrationSEH(std::uintptr_t sMhPad, bool resetPrevWallMs) noexcept;
void StopPadVibrationViaExeSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, bool resetPrevWallMs) noexcept;
void ClampPadPrevWallMsSEH(std::uintptr_t sMhPad, std::uintptr_t mhMain) noexcept;
bool WriteMainPauseRegsSEH(std::uintptr_t mhMain, std::uint8_t skip, std::uint8_t pause, std::uint8_t pauseNext, std::int32_t stepCount) noexcept;
bool WriteMainTurboRegsSEH(std::uintptr_t exeBase, std::uintptr_t mhMain, std::uint8_t fixedFr, float fpsLimit, std::uint32_t swapInterval) noexcept;
bool WriteRenderSwapIntervalSEH(std::uintptr_t exeBase, std::uint32_t swapInterval) noexcept;
bool ReadSwapIntervalSEH(std::uintptr_t exeBase, std::uint32_t& outSwapInterval) noexcept;
bool EnforceFixedFpsAndVirtualClockSEH(std::uintptr_t mhMain, float targetFps, std::uint64_t virtualMs, std::uint32_t virtualWallFrame) noexcept;
bool ReadRenderDrawBufParitySEH(std::uintptr_t sMhRender, std::uint32_t& outParity) noexcept;

// ---- tas_mem_input.cpp ----
bool ReadPausedIdleFlagSEH(std::uintptr_t mhMain, std::uint8_t& outIdle) noexcept;
bool ReadPauseNextFrameSEH(std::uintptr_t mhMain, std::uint8_t& outPauseNext) noexcept;
bool ReadGuiInputModeSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint32_t& outMode) noexcept;
bool WriteGuiInputModeSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint32_t mode) noexcept;
void EnforceGamepadUiModeSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept;
void SuppressLiveMouseAndKbCamSEH(std::uintptr_t exeBase, bool suppressMouseButtons, bool setDiscardDelta = true) noexcept;
void ArmMouseDiscardDeltaOnceSEH(std::uintptr_t exeBase) noexcept;
bool ReadRawMouseDeltasSEH(std::uintptr_t sMhMouse, std::int32_t& outDx, std::int32_t& outDy, std::int32_t& outWheel) noexcept;
void NeutralizeIdleMouseDeltasSEH(std::uintptr_t sMhMouse) noexcept;
bool IsPadOverlayLockedSEH(std::uintptr_t sMhPad) noexcept;
bool ReadMergedPadRightStickAndR3SEH(std::uintptr_t sMhPad, float& outRx, float& outRy, bool& outR3Down) noexcept;
void StripPadRightStickAndR3SEH(std::uintptr_t sMhPad) noexcept;
void ClearUnfocusedPadLockoutSEH(std::uintptr_t sMhPad) noexcept;
bool CapturePadChannelsSEH(std::uintptr_t sMhPad, TasPadChannel outCh[2]) noexcept;
bool InjectPadChannelsSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uintptr_t sMhPad, const TasFrame& frame, float holdSec[2][32], float dtSec, bool setDiscardDelta = true) noexcept;
void ZeroAllPadChannelsSEH(std::uintptr_t sMhPad) noexcept;
void ZeroAllPadChannelsPreservingCgSkipSEH(std::uintptr_t sMhPad, bool* outSkipTriggered = nullptr) noexcept;
void SetKeyboardSuppressPreOrigSEH(std::uintptr_t sMhKb) noexcept;
void ClearKeyboardSuppressPreOrigSEH(std::uintptr_t sMhKb) noexcept;
bool ReadKbActiveDevicePtrSEH(std::uintptr_t sMhKb, std::uint8_t& outDev) noexcept;
void FilterKeyboardForManualCgSkipPostOrigSEH(std::uintptr_t sMhKb, char cgPath, bool restoreActiveDevice, std::uint8_t savedActiveDevice, bool* outSkipTriggered = nullptr) noexcept;
bool CaptureKeyboardFullSEH(std::uintptr_t sMhKb, TasFrame& ioFrame) noexcept;
bool InjectKeyboardFullSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uintptr_t sMhKb, const TasFrame& frame, float kbmHoldSec[addr::kKbActionHoldCount], float dtSec, bool setDiscardDelta = true) noexcept;
bool CaptureMouseStateSEH(std::uintptr_t sMhMouse, TasFrame& ioFrame) noexcept;
bool InjectMouseStateSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uintptr_t sMhMouse, const TasFrame& frame, bool setDiscardDelta = true) noexcept;
void ZeroMouseForRestartBlockSEH(std::uintptr_t exeBase, std::uintptr_t sMhMouse) noexcept;
void ClearPreRestartInputBlockSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept;
void ReadControllabilityDiagSEH(std::uintptr_t exeBase, std::uintptr_t uPlayer, std::uint32_t& outGameLock, std::uint8_t& outRestrictFlag) noexcept;
bool CheckIsMainPlayerCmdCtrlSEH(std::uintptr_t cmdCtrl, std::uintptr_t& outOwner) noexcept;
void ZeroHumanControllerMouseDeltasSEH(std::uintptr_t uPlayer) noexcept;
bool CaptureCmdCtrlSEH(std::uintptr_t cmdCtrl, TasFrame& ioFrame) noexcept;
bool InjectCmdCtrlPreOrigSEH(std::uintptr_t cmdCtrl, std::uintptr_t owner, const TasFrame& frame) noexcept;
void FlushCmdCtrlAndCameraSEH(std::uintptr_t exeBase, std::uintptr_t uPlayer, std::uintptr_t cmdCtrl, std::uintptr_t camUnit, float dtSec = kFixedDeltaSec, bool* outWallProbeReset = nullptr, bool* outCamSpringReset = nullptr, bool* outCamDtRingReset = nullptr, bool* outCamShoulderReset = nullptr, bool* outEmoteReset = nullptr, bool* outCamLerpReset = nullptr, bool* outHmProxReset = nullptr, std::uint32_t* outPurgedCollNodes = nullptr, bool* outLookAtReset = nullptr, std::uint32_t* outLookAtJoints = nullptr, bool* outPlLookAtCtrlReset = nullptr, bool* outUbaReset = nullptr, std::uint32_t* outUbaJoints = nullptr, bool* outPendulumReset = nullptr, std::uint32_t* outActBlendReset = nullptr, std::uint32_t* outAnimSlotsReset = nullptr, std::uint32_t* outAnimNzOver = nullptr, std::uint32_t* outAnimActNzOver = nullptr, float* outAnimMaxOver = nullptr) noexcept;
void ApplyCameraPreOrigSEH(std::uintptr_t exeBase, std::uintptr_t camUnit, const TasFrame& frame) noexcept;
bool CaptureCameraPostOrigSEH(std::uintptr_t camUnit, TasFrame& ioFrame) noexcept;

// ---- tas_mem_reset.cpp ----
bool ResetHumanControllerWallProbeSEH(std::uintptr_t uPlayer) noexcept;
bool ResetCameraAutoFramingSpringSEH(std::uintptr_t camUnit) noexcept;
bool ResetCameraDtRingSEH(std::uintptr_t camUnit, float dtSec = kFixedDeltaSec) noexcept;
bool ResetCameraShoulderOffsetSEH(std::uintptr_t camUnit) noexcept;
bool ResetCameraLerpAndOffsetsSEH(std::uintptr_t camUnit) noexcept;
bool ResetHumanControllerProxOffsetSEH(std::uintptr_t uPlayer) noexcept;
bool ResetPlayerEmoteIdSEH(std::uintptr_t uPlayer) noexcept;
bool ReadNativeLoadingDispStateSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint32_t& outDispState) noexcept;
bool ReadNativeLoadingStateSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, bool& outLoading) noexcept;
void ClearNodeHitHistorySEH(std::uintptr_t cpObjCol, std::uintptr_t cNode) noexcept;
bool PurgeSingleLazyCollNodeSEH(std::uintptr_t cpObjCol, std::uintptr_t cNode) noexcept;
std::uint32_t PurgeUnitLazyCollNodesSEH(std::uintptr_t unit) noexcept;
std::uint32_t PurgeLazyWeaponAndPlayerCollNodesSEH(std::uintptr_t uPlayer) noexcept;
bool ResetPlayerLookAtSEH(std::uintptr_t uPlayer, std::uint32_t* outJointsReset = nullptr) noexcept;
bool ResetPlayerLookAtCtrlSEH(std::uintptr_t uPlayer) noexcept;
bool ResetPlayerUpperBodyAdjustSEH(std::uintptr_t uPlayer, std::uint32_t* outJointsReset = nullptr) noexcept;
bool ResetPlayerPendulumSEH(std::uintptr_t uPlayer) noexcept;
bool IsPersistentBlendWalkVft(std::uintptr_t exeBase, std::uintptr_t vft) noexcept;
bool ResetPlayerPersistentBlendWalkActionsSEH(std::uintptr_t exeBase, std::uintptr_t uPlayer, std::uint32_t* outResetCount = nullptr) noexcept;
bool ResetPlayerInactiveAnimSlotsSEH(std::uintptr_t exeBase, std::uintptr_t uPlayer, std::uint32_t* outInactiveResetCount = nullptr, std::uint32_t* outInactiveNzOverCount = nullptr, std::uint32_t* outActiveNzOverCount = nullptr, float* outMaxOverFrame = nullptr) noexcept;
bool ResetEnemyInactiveAnimSlotsOnlySEH(std::uintptr_t exeBase, std::uintptr_t em, std::uint32_t* outInactiveResetCount = nullptr, std::uint32_t* outInactiveNzOverCount = nullptr) noexcept;
bool ResetActiveEnemiesF0StateSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint32_t* outEnemyCount = nullptr, std::uint32_t* outAnimSlotsReset = nullptr, std::uint32_t* outAnimNzOver = nullptr, std::uint32_t* outPurgedCollNodes = nullptr) noexcept;
bool ClearSpuriousMantleDirtyFlagSEH(std::uintptr_t exeBase, std::uintptr_t uPlayer) noexcept;
struct MantleCleanupDiag {
    std::uint8_t activeBefore = 0U;
    std::uint8_t equipBefore  = 0U;
    std::uint8_t dirtyBefore  = 0U;
    std::uint8_t activeAfter  = 0U;
    std::uint8_t equipAfter   = 0U;
    std::uint8_t dirtyAfter   = 0U;
    std::uint8_t actionMask   = 0U; // bit0=forceUnequip, bit1=applySwap, bit2=clearDirty
};
bool ForceUnequipMantleBeforeRestartSEH(std::uintptr_t exeBase,
                                        std::uintptr_t exeEnd,
                                        std::uintptr_t uPlayer,
                                        bool allowNativeCall,
                                        MantleCleanupDiag* outDiag = nullptr) noexcept;

// ---- tas_mem_world.cpp ----
bool IsUnitInEnemyList(std::uintptr_t unit, std::uintptr_t sEnemy) noexcept;
bool IsCombatUnit(std::uintptr_t u, std::uintptr_t mainPlayer, std::uintptr_t mainWeapon, std::uintptr_t subWeapon, std::uintptr_t auxWeapon, std::uintptr_t sEnemy) noexcept;
bool IsCombatCollisionSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uintptr_t cpObjCol) noexcept;
bool CheckPlayerControllableSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uintptr_t uPlayer, std::uintptr_t cmdCtrl) noexcept;
bool TryReadArenaShortcutPageSEH(std::uintptr_t sUserData, std::uint32_t& outPage) noexcept;
bool TryWriteArenaShortcutPageSEH(std::uintptr_t sUserData, std::uint32_t page) noexcept;
bool ReadShortcutPageSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint32_t& outPage, std::uint32_t* outArenaPage = nullptr, bool* outHasArena = nullptr) noexcept;
bool WriteShortcutPageSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint32_t page, bool writeArena = true, std::uint32_t arenaPage = 0xFFFFFFFFU) noexcept;
bool ReadKbActiveDeviceSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint8_t& outDev) noexcept;
bool WriteKbActiveDeviceSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint8_t dev) noexcept;
bool ReadQuestOutcomeSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint32_t& outState, std::uint32_t& outStatus, std::uint32_t& outEndResult, std::uint32_t& outQuestId) noexcept;
bool IsQuestClearOutcome(std::uint32_t qState, std::uint32_t qStatus, std::uint32_t qEndResult) noexcept;
bool IsQuestFailOutcome(std::uint32_t qState, std::uint32_t qStatus, std::uint32_t qEndResult) noexcept;
bool ReadQuestEndedStateSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, bool gotBiSt, const BetterINQ_Status& biSt, std::uint32_t* outQState = nullptr, std::uint32_t* outQStatus = nullptr, std::uint32_t* outQEndResult = nullptr, std::uint32_t* outQRawId = nullptr) noexcept;
bool ReadIsVillageSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, bool& outIsVillage) noexcept;
bool ReadQuestMultiplayerStateSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, bool inQuest, QuestMultiplayerState& out, bool allowPlayerUnitScan = true) noexcept;
bool ReadGuiOverlayBlockSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint8_t& outBlocked) noexcept;
bool CheckSkippableQuestCutsceneSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uintptr_t mhMain, char& outPath) noexcept;
bool IsEventDemoActiveSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uintptr_t mhMain) noexcept;
std::int32_t ReadQuestElapsedTicksQuickSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept;
bool PulseCutsceneSkipButtonSEH(std::uintptr_t sMhPad, std::uint32_t& outMask) noexcept;

// ---- tas_mem_fs_fmt.cpp ----
std::string NormalizePathToUtf8(const std::string& path);
bool FileExistsUtf8(const std::string& path) noexcept;
std::uint64_t GenerateFallbackRandomSeed64() noexcept;
bool IsAutoCleanTapeName(const std::string& cleanName) noexcept;
std::string BuildTapeBasePathFromClean(const std::string& tasDir, const std::string& cleanName);
std::string FlattenBackupPrefix(const std::string& cleanName);
void MakeDirectoryRecursiveA(const std::string& path);
void EnsureTapeParentDirA(const std::string& tasDir, const std::string& cleanName);
bool FileExistsNonEmptyA(const std::string& path) noexcept;
bool IsBackupTimestampSuffix(const std::string& stem, const std::string& cleanName) noexcept;
bool BackupExistingTapeFilesA(const std::string& tasDir, const std::string& cleanName, bool backupMtas, bool backupFp, std::string* outBackupStem = nullptr) noexcept;
bool IsReservedWin32DeviceName(const std::string& name) noexcept;
std::string SanitizeTapeNameImpl(const char* raw);
bool ContainsAsciiICase(const std::string& haystack, const char* needle) noexcept;
std::string ExtractAutoRecTimestampKey(const std::string& stem);
std::uint32_t PruneAutoRecTapesA(const std::string& tasDir, std::uint32_t maxResets) noexcept;
bool ParseIniDecU32(const std::string& val, std::uint32_t& out) noexcept;
bool WriteTextFileAtomic(const std::string& finalPath, const std::string& text) noexcept;
bool ReadTextFileSimple(const std::string& path, std::string& out) noexcept;
std::string TrimAscii(const std::string& s);
bool StrIEqAscii(const std::string& a, const char* b) noexcept;
bool ParseIniBoolVal(const std::string& val, bool defaultVal) noexcept;
void FormatFingerprintSummaryLine(const TasDesyncFingerprint& fp, char* buf, std::size_t cap) noexcept;
void FormatInputSummaryLine(const TasFrame& fr, char* buf, std::size_t cap) noexcept;

// ---- tas_engine_hooks_sim.cpp ----
bool ReadPreserveComputeKeysSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, PreserveComputeKeySet& outKeys) noexcept;
bool ReadRenderParityAndBusySEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint32_t& outParity, bool& outBusy) noexcept;
bool ReadRenderDispatchMetaSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uintptr_t sMhRender, std::uint32_t& outCurParity, bool& outParallel, bool& outIsD3D12) noexcept;
bool NeutralizeRenderDrawListsSEH(std::uintptr_t sMhRender, std::uint32_t readParity, bool isD3D12, const PreserveComputeKeySet* preserveComputeKeys, DrawNeutralizeStats& outStats) noexcept;

// ---- tas_engine_hooks_render.cpp ----
void ArmRenderSceneCameraCutSEH(std::uintptr_t sMhRender) noexcept;
void ArmRenderSceneCameraCutViaExeSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept;

// ---- tas_engine_hooks_ffmt.cpp ----
void __fastcall VfxUnitMoveTrampoline(std::uintptr_t unit);

// ---- tas_engine_dev.cpp ----
#if TAS_DEV_TOOLS
DWORD WINAPI AutoExitThreadProc(LPVOID param);
#endif // TAS_DEV_TOOLS

// ---- tas_engine_prof_sampler.cpp ----
#if TAS_DEV_TOOLS
bool ProfReadMainThreadNumSEH(std::uintptr_t mhMain, std::uint32_t& out) noexcept;
std::uint32_t ProfResolveCalleeAtRaSEH(void* ctx, std::uint32_t raRva) noexcept;
std::uintptr_t ProfFollowSingleJumpSEH(std::uintptr_t fn) noexcept;
bool ProfResolveUnitDtiNameSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uintptr_t unit, char outName[64], std::uintptr_t& outVft) noexcept;
void ProfInspectLine15UnitCollSEH(std::uintptr_t exeBase, std::uintptr_t unit, std::uintptr_t vft, prof::MoveLineCensusLine& cl) noexcept;
bool ProfCaptureMoveLineCensusSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, prof::MoveLineCensusSnapshot& outSnap) noexcept;
#endif // TAS_DEV_TOOLS

} // namespace tas::engine_detail
