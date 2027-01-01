#pragma once
// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Shared Offline Test Infrastructure & Prototypes
// ============================================================================
#include "tas_addresses.h"
#include "tas_betterinq.h"
#include "tas_engine.h"
#include "tas_hook.h"
#include "tas_profiler.h"
#include "tas_renderskip.h"
#include "tas_tape.h"
#include "tas_telemetry.h"
#include "tas_types.h"
#include "studio_ipc_client.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

extern int g_failed;

#define EXPECT(cond, msg, ...)                                                    \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::printf("  [FAIL] " msg "\n", ##__VA_ARGS__);                     \
            ++g_failed;                                                           \
            return false;                                                         \
        }                                                                         \
    } while (0)

std::string GetTextBinPathFromEnv();
bool        RemoveDirectoryRecursiveA(const std::string& dir);

class ScopedTempDir {
public:
    explicit ScopedTempDir(const std::string& path);
    ~ScopedTempDir();
    ScopedTempDir(const ScopedTempDir&) = delete;
    ScopedTempDir& operator=(const ScopedTempDir&) = delete;
    const std::string& Path() const noexcept { return path_; }
private:
    std::string path_;
};

// Shared host & engine test helpers
extern std::uint32_t g_fakeRngMode;
extern std::uint64_t g_fakeEpochResets;
const char* __fastcall Fake_GetSubPluginDir();
void __fastcall Fake_SetEngineMode(std::uint32_t mode);
std::uint32_t __fastcall Fake_GetEngineMode();
std::uint64_t __fastcall Fake_ResetEpoch();
std::uint64_t __fastcall Fake_GetMasterSeed();
void __cdecl Fake_Log(MhwRngPluginId, const char*, ...);
void __fastcall Fake_ChatPrint(const char*);
void __cdecl Fake_ChatPrintf(const char*, ...);
void __fastcall Fake_ChatPrintAsync(const char*);
void __cdecl Fake_ChatPrintfAsync(const char*, ...);

struct MockBetterInqState {
    BetterINQ_Status status{};
    std::uint32_t    requestCount   = 0U;
    std::int32_t     lastQuestId    = 0;
    std::uint32_t    lastFlags      = 0U;
    std::int32_t     lastSetId      = -99;
    std::uint32_t    releaseCount   = 0U;
    std::uint64_t    nextReqId      = 100ULL;
    std::uint32_t    cmdState       = BETTERINQ_CMD_COMPLETED;
    std::int32_t     cmdResult      = BETTERINQ_OK;
    bool             setStage1OnReq = true;
};
extern MockBetterInqState g_mockBiq;
extern std::uint32_t      g_mockThkResets;
extern std::uint32_t      g_mockCritResets;
std::int32_t MockBiq_Release(BetterINQ_Session);
std::int32_t MockBiq_GetStatus(BetterINQ_Session, BetterINQ_Status* outStatus);
std::int32_t MockBiq_RequestRestart(BetterINQ_Session, const BetterINQ_RestartParams* paramsOrNull, std::uint64_t* outRequestId);
std::int32_t MockBiq_GetCommandStatus(BetterINQ_Session, std::uint64_t, BetterINQ_CommandStatus* outStatus);
bool __fastcall Fake_ExecuteCommand(const char* cmdLine);

using MainTimingTickFn = void(__fastcall*)(std::uintptr_t);
extern std::atomic<std::uint32_t> g_mockCpuoptCalls;
extern MainTimingTickFn           g_mockCpuoptTramp;
void __fastcall MockCpuopt_TimingDetour(std::uintptr_t mhMain);

extern std::uint32_t  g_mockCritModeMutated;
extern std::uint32_t  g_mockPageAtRestart;
extern std::uint32_t  g_mockArenaAtRestart;
extern std::uint32_t  g_mockGuiModeAtRestart;
extern std::uint32_t  g_mockGuiBtnAtRestart;
extern std::uint8_t   g_mockDevAtRestart;
extern std::uintptr_t g_mockActiveSavePtr;
extern std::uintptr_t g_mockUserDataPtr;
extern std::uintptr_t g_mockKbPtr;
extern std::uintptr_t g_mockGuiPtr;
bool __fastcall Fake_ExecuteCommand10(const char* cmdLine);
std::int32_t MockBiq_RequestRestart10(BetterINQ_Session ses, const BetterINQ_RestartParams* paramsOrNull, std::uint64_t* outRequestId);
bool ReadTextFileToString(const char* path, std::string& out);

extern float        g_lastOrigFpsLimit15;
extern std::uint8_t g_lastOrigFixedFr15;
void __fastcall FakeMainUpdateTimingBody15(std::uintptr_t mhMain);

struct MockExitState16 {
    std::uint32_t count = 0U;
    std::uint32_t code  = 99U;
};
void MockExitCb16(std::uint32_t exitCode, void* ctx);

struct MockThkCritState30 {
    std::uint64_t thkDecisions = 0ULL;
    std::string   thkPreset;
    std::string   thkSha;
    std::string   thkDisabledTags;
    std::string   thkBody;
    std::string   thkCustomCmds;
    std::uint32_t thkApplyCalls = 0U;
    std::string   diskLoadPresetName;
    std::string   diskLoadReturnSha;
    std::uint64_t critHits = 0ULL;
    std::string   critMode = "vanilla";
    std::string   critRate = "auto";
    std::uint32_t critApplyCalls = 0U;
    std::vector<std::string> asyncChats;
};
extern MockThkCritState30 g_mockSvc30;
extern MhwThkServiceApi   g_mockThkApi30;
extern MhwCritServiceApi  g_mockCritApi30;
std::uint64_t __fastcall MockThk_GetTotalDecisions30();
bool __fastcall MockThk_GetConfigSnapshot30(char*, std::size_t, char*, std::size_t, char*, std::size_t, char*, std::size_t, std::size_t*, char*, std::size_t, std::size_t*);
bool __fastcall MockThk_ApplyConfig30(const char*, const char*, const char*, const char*, char*, std::size_t);
std::uint64_t __fastcall MockCrit_GetTotalHits30();
bool __fastcall MockCrit_GetConfigSnapshot30(char*, std::size_t, char*, std::size_t);
bool __fastcall MockCrit_ApplyConfig30(const char*, const char*, char*, std::size_t);
MhwRngServiceLease __fastcall Fake_AcquireService30(const char*, std::uint32_t, MhwRngServiceInfo*);
void __fastcall Fake_ReleaseService30(MhwRngServiceLease);
void __cdecl CaptureChatPrintfAsync30(const char*, ...);

struct MockBiqLoadoutState {
    BetterINQ_Status                status{};
    std::vector<BetterINQ_SetInfo>  sets;
    std::vector<BetterINQ_FoodInfo> foods;
    std::vector<std::string>        callLog;
    std::uint32_t                   resetOnlyCount = 0U;
    std::uint32_t                   queueSetCount  = 0U;
    std::uint32_t                   restartCount   = 0U;
    std::int32_t                    lastQueueSetId = -1;
    std::int32_t                    lastRestartSet = -99;
    std::uint32_t                   lastRestartFlg = 0U;
    std::uint64_t                   nextReqId      = 500ULL;
};
extern MockBiqLoadoutState g_mockBiq37;
std::int32_t MockBiq37_Release(BetterINQ_Session);
std::int32_t MockBiq37_GetStatus(BetterINQ_Session, BetterINQ_Status*);
std::int32_t MockBiq37_ListSets(BetterINQ_Session, BetterINQ_SetInfo*, std::uint32_t, std::uint32_t*);
std::int32_t MockBiq37_ListFoods(BetterINQ_Session, BetterINQ_FoodInfo*, std::uint32_t, std::uint32_t*);
std::int32_t MockBiq37_RequestResetOnly(BetterINQ_Session, std::uint64_t*);
std::int32_t MockBiq37_RequestQueueSet(BetterINQ_Session, std::int32_t, std::uint64_t*);
std::int32_t MockBiq37_RequestRestart(BetterINQ_Session, const BetterINQ_RestartParams*, std::uint64_t*);
std::int32_t MockBiq37_GetCommandStatus(BetterINQ_Session, std::uint64_t, BetterINQ_CommandStatus*);

struct MockDispatchRender44 {
    std::uint32_t  origCalls     = 0U;
    std::uintptr_t lastSMhRender = 0U;
};
extern MockDispatchRender44 g_mockDispatch44;
void __fastcall FakeDispatchRenderOrig44(std::uintptr_t sMhRender);

struct MockSeedState45 {
    std::uint64_t liveSeed           = 0x1122334455667788ULL;
    std::uint32_t setSeedCalls       = 0U;
    std::uint32_t resetEpochCalls    = 0U;
    bool          lastResetEpoch     = false;
    std::uint64_t lastSetSeed        = 0ULL;
    std::uint32_t seqCounter         = 0U;
    std::uint32_t lastSetSeedSeq     = 0U;
    std::uint32_t lastRestartReqSeq  = 0U;
    std::uint64_t seedAtRestartReq   = 0ULL;
    std::uint32_t biqRestartStage    = 0U;
    std::uint32_t biqLoading         = 0U;
};
extern MockSeedState45 g_mockSeed45;
std::uint64_t __fastcall Fake45_GetMasterSeed();
void __fastcall Fake45_SetMasterSeed(std::uint64_t seed, bool resetEpoch);
std::uint64_t __fastcall Fake45_ResetEpoch();
std::int32_t __cdecl MockBiq45_GetStatus(BetterINQ_Session, BetterINQ_Status*);
std::int32_t __cdecl MockBiq45_RequestRestart(BetterINQ_Session, const BetterINQ_RestartParams*, std::uint64_t*);
std::int32_t __cdecl MockBiq45_GetCommandStatus(BetterINQ_Session, std::uint64_t, BetterINQ_CommandStatus*);

struct MockAutoReseed46 {
    std::uint64_t liveSeed              = 0x1122334455667788ULL;
    std::uint64_t nextGenSeed           = 0xCAFE000000000001ULL;
    bool          autoReseedEnabled     = false;
    bool          suppressed            = false;
    MhwRngPluginId lastSuppressOwner    = 0U;
    std::uint32_t genCalls              = 0U;
    std::uint32_t setSeedCalls          = 0U;
    std::uint32_t suppressTrueCalls     = 0U;
    std::uint32_t suppressFalseCalls    = 0U;
    std::uint32_t seqCounter            = 0U;
    std::uint32_t lastSetSeedSeq        = 0U;
    std::uint32_t lastRestartReqSeq     = 0U;
    std::uint64_t seedAtRestartReq      = 0ULL;
    bool          suppressedAtRestartReq = false;
    std::uint32_t biqLoading            = 0U;
    std::uint32_t biqStage              = 2U;
    std::int32_t  biqRestartStage       = 0;
};
extern MockAutoReseed46 g_mockAr46;
std::uint64_t __fastcall Fake46_GetMasterSeed();
void __fastcall Fake46_SetMasterSeed(std::uint64_t seed, bool);
std::uint64_t __fastcall Fake46_GenerateRandomSeed();
bool __fastcall Fake46_SetAutoReseedOnQuest(bool enabled);
bool __fastcall Fake46_IsAutoReseedOnQuestEnabled();
bool __fastcall Fake46_SetAutoReseedSuppressed(MhwRngPluginId ownerId, bool suppressed);
bool __fastcall Fake46_IsAutoReseedSuppressed();
std::int32_t __cdecl MockBiq46_GetStatus(BetterINQ_Session, BetterINQ_Status*);
std::int32_t __cdecl MockBiq46_RequestRestart(BetterINQ_Session, const BetterINQ_RestartParams*, std::uint64_t*);

void DeleteAllFilesInDir47(const std::string& dir);
std::vector<std::string> ListMtasInDir47(const std::string& dir);

extern std::mutex               g_t48Mx;
extern std::vector<std::string> g_t48Logs;
extern std::vector<std::string> g_t48Chats;
void __cdecl CaptureLog48(MhwRngPluginId, const char* fmt, ...);
void __cdecl CaptureChatPrintfAsync48(const char* fmt, ...);

struct Test56Obs {
    std::uintptr_t               fakeMain          = 0U;
    std::uintptr_t               fakeUnit          = 0U;
    std::uint32_t                netMoveCalls      = 0U;
    std::uint32_t                origMoveLineCalls = 0U;
    std::uint32_t                lastOrigMoveLine  = 0xFFFFFFFFU;
    std::uint32_t                execJobCalls      = 0U;
    std::uint32_t                obsExecJobCC      = 0U;
    std::uint32_t                obsExecJobD0      = 0U;
    std::uint32_t                obsExecJobMask    = 0U;
    std::uint32_t                obsExecJobCount   = 0U;
    std::vector<std::uintptr_t>  execJobUnits;
    std::vector<std::uintptr_t>  serialOrderUnits;
    std::vector<std::uint32_t>   serialObservedCC;
    bool                         throwInExecJob    = false;
    bool                         runTripTest       = false;
    std::uint32_t                expectedTripScope = 0U;
    bool                         tripOk            = false;
};
extern Test56Obs g_t56;
void __fastcall Observe_NetMove_56(std::uintptr_t);
void __fastcall Observe_OrigMoveLine_56(std::uintptr_t, std::uint32_t lineIdx);
void __fastcall Mock_UnitGenericMove_56(std::uintptr_t unit);
void __fastcall Mock_ExecuteJob_56(std::uintptr_t sMain,
                                   std::uint32_t flags,
                                   void* jobsVoid,
                                   std::uint32_t count,
                                   std::uintptr_t arg5);

// Internal sub-part helpers & 63 Test Suites
bool Test42_PartsAB();
bool Test42_PartD(std::uintptr_t emPtr, std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uintptr_t sEnemyPtr);
bool Test44_PartA();
bool Test52_Parts1And2();
bool Test52_CheckProfAndIniPersistence(tas::TasEngine& eng,
                                       MhwRngHostApi& host,
                                       std::uintptr_t exeBase,
                                       const std::string& tasDir,
                                       const std::string& iniPath);
bool Test56_Part1();
bool Test56_CheckCensus(std::uintptr_t exeBase, std::uintptr_t exeEnd);
bool Test56_CheckProfAndTripwire(tas::TasEngine& eng,
                                  std::uintptr_t exeBase,
                                  const std::string& tasDir,
                                  const std::string& iniPath,
                                  std::uintptr_t unit15_0,
                                  std::uintptr_t unit15_27,
                                  std::uintptr_t fakeMainPtr,
                                  std::uint32_t obsUnregBase56);
bool Test_HookProloguesAgainstTextBin();
bool Test_PagedFrameBuffer();
bool Test_MtasV1RoundTrip();
bool Test_FingerprintsAndCauses();
bool Test_AtomicDetourAndQuiescence();
bool Test_E9ChainingAndRestore();
bool Test_BetterInqClientOffline();
bool Test_TasEngineAutoSaveAndRngMode();
bool Test_RecordRestartVerify10AndWatchdogRechain();
bool Test_Phase0Fixes_CritShortcutVerifyAndDesync();
bool Test_TrueSingleThreadLockAndPadRumble();
bool Test_BetterInqSetIdOverrideAndAsyncRetries();
bool Test_EmoteCamDiagAndVerifyGameplaySummary();
bool Test_Frame0CameraSpringAndWallProbeReset();
bool Test_FastForwardRestartAndVerifyFfModes();
bool Test_AutoSkipCgAndUnattendedAutoVerify();
bool Test_InputIsolationAndPreFrame0Blocking();
bool Test_CodeReviewHardening();
bool Test_SyncNativeLoadingAndColdHubParity();
bool Test_OverlayConsoleOpenDuringVerifyAndPause();
bool Test_QuestTimerTelemetryHashAndDiff();
bool Test_CameraPreOrigPreservationAndF0VelReset();
bool Test_VerifyTrial1RefFpCheckAndAutoVerifyGate();
bool Test_Frame0CameraLerpProxResetAndDiagFields();
bool Test_F7548SweetspotFixes_TurboScopeRngCondAndContactCanon();
bool Test_Frame0PurgeLazyWeaponAndPlayerCollNodes();
bool Test_MtasRngThkPresetBodyAndSweetspotRoundTrip();
bool Test_SweetspotParserAndSelector();
bool Test_SweetspotConsumeContactsStackAndCollNodePlReader();
bool Test_ThkCritSweetspotCapturePlayRestoreLifecycle();
bool Test_ConditionGatedStepping();
bool Test_PagedFrameBufferHotEdit();
bool Test_IpcShmAndNamedPipeRoundTrip();
bool Test_StudioIpcClientFullRoundTrip();
bool Test_Phase1CodeReviewRegressions();
bool Test_Option1_TakeOverSpliceHeadAimAndHeaderOnly();
bool Test_BetterInqLoadoutSwitchingAndCrossUserMtas();
bool Test_ExternalBetterInqRestartRestartsRecording();
bool Test_EarlyCtrlF0AnchorAndLegacyCompat();
bool Test_TapeRngAutoApplyBeforeRecordAndDirectRpc();
bool Test_Frame0SkeletonIirResetRestartGuardAndNonMhCamera();
bool Test_GranularCancelHitstopFatalisAndMultiFps90();
bool Test_AutoBackupAbortRecordAndRebaselineFp();
bool Test_TurboTier2RenderSkip_StateMachineHooksIpcAndIni();
bool Test_MasterSeedTapeRoundTripPlayF0ApplyAndRestore();
bool Test_AutoReseedSuppressionAndPreRestartRecordRoll();
bool Test_AutoRecUnifiedAutoSaveAndMultiplayerGuards();
bool Test_AutoRecResetOnlyGuardAndWaitingControlQuestMatch();
bool Test_AutoRecRewardScreenGuardAndPersistentBlendWalkReset();
bool Test_EndedQuestRestartGuardAndHubItemPouchRefill();
bool Test_PhaseProfilerAggregationAndBinaryTables();
bool Test_DeterministicScopeMtFfAndMoveLineCensus();
bool Test_ReplayAuthoritativeTapeQuestId();
bool Test_BiqSessionPatchAndUnsavedEditsSplit();
bool Test_Phase2A_Arena32NonPreviewSkipsAndInstancingV50Mt();
bool Test_Phase2A_Pass2_NetworkThrottle_Line15SplitMt_ExtendedProfiler();
bool Test_Pass2c_ParallelContactsNeutralizer_JoinBlock_And_HookedProfL2();
bool Test_StageP2B_OptInVfxMoveLines_L19_L34();
bool Test_Phase3_Wave1B_QueueDrainAndLine15CompWhitelist();
bool Test_Phase3_Wave2_FastBypassAndNonPreviewRenderSkips();
bool Test_WwiseQueue1BackpressureAndSafetyFixes();
bool Test_Frame0AnimSlotOverFrameResetAndAnimDiag();
bool Test_V100ReleaseHardeningRegressions();
bool Test_1xScopedMtAutoAndSessionLifecycle();
bool Test_RewindEngineCodecRingDiagIpcAndHooks();
bool Test_OverlayUiIntegrationAndCommandDispatch();
bool Test_ManualCgSkipWhenAutoSkipOff();
bool Test_TasCaptureService();
bool Test_HubWarmupQuickResetEnemyCleanupAndUlpTolerance();
bool Test_EmbeddedBase64EquipAndItemsRoundTrip();
bool Test_FreeCamOrbitIsolationAndUi();
