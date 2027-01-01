#pragma once
// ============================================================================
//  MHW:I 15.23 Global Singletons, `sMhMain`, `sMhRender`, `sMhUnit`,
//  `sUmbra`, `sNetwork`, `sQuest`, `sMhArea` & Wwise Offsets
// ============================================================================
#include <cstddef>
#include <cstdint>

namespace tas::addr {

// ============================================================================
//  Global Singleton Pointer RVAs (`*(uintptr_t*)(exeBase + RVA)`)
// ============================================================================
constexpr std::uint32_t kRvaMainMtActiveFlag           = 0x051C4108U; // uint8_t g_sMainMtActive
constexpr std::uint32_t kRvaSMhMainPtr                 = 0x051C4148U; // sMhMain*
constexpr std::uint32_t kRvaSMhRenderPtr               = 0x051C4480U; // sMhRender*
constexpr std::uint32_t kRvaSMhPadPtr                  = 0x051C4558U; // sMhPad*
constexpr std::uint32_t kRvaSMhGuiPtr                  = 0x051C4640U; // sMhGUI::Instance
constexpr std::uint32_t kRvaSNetworkPtr                = 0x051C46B8U; // sNetwork*
constexpr std::uint32_t kRvaSWwiseDriverPtr            = 0x051CA0A0U; // sWwiseDriver* (+0x38 update thread, +0x300 listener pos)
constexpr std::uint32_t kRvaSWwiseManagerPtr           = 0x051C5938U; // sWwiseManager*
constexpr std::uint32_t kRvaWwiseQueue1                = 0x04BF0CB0U; // Static Queue1 ring buffer object
constexpr std::uint32_t kRvaSMhUnitPtr                 = 0x051238C8U; // sMhUnit*
constexpr std::uint32_t kRvaSMousePtr                  = 0x051C5370U; // sMouse*
constexpr std::uint32_t kRvaSMhKeyboardPtr             = 0x051C53B0U; // sMhKeyboard*
constexpr std::uint32_t kRvaSMhMousePtr                = 0x051C53F0U; // sMhMouse*
constexpr std::uint32_t kRvaSPlayerPtr                 = 0x0500ECA0U; // sPlayer*
constexpr std::uint32_t kRvaSPlayerLegacyPtr           = 0x0500CDA0U; // sPlayer alt (+0x80 -> uPlayer*)
constexpr std::uint32_t kRvaSEnemyPtr                  = 0x0500CF40U; // sEnemy* (+0x38 -> uAiEm*[128])
constexpr std::uint32_t kRvaSQuestPtr                  = 0x0500ED30U; // sQuest*
constexpr std::uint32_t kRvaSMhAreaPtr                 = 0x051C42B8U; // sMhArea*
constexpr std::uint32_t kRvaSUserDataPtr               = 0x05013950U; // sUserData::Instance
constexpr std::uint32_t kRvaIsD3D12Flag                = 0x051CC080U; // uint8_t sRender::IsD3D12

// Static 3-dword-stride `.rdata` drawPass/subKey table for persistent GPU particle compute keys
constexpr std::uint32_t kRvaDrawPassKeyTable           = 0x0354CB70U; // uint32_t[] in .rdata
constexpr std::uint32_t kDrawPassIdxPrimPostMove       = 0x0015U;
constexpr std::uint32_t kDrawPassIdxPrimShapeMesh      = 0x005DU; // PrimitiveGpuShapeMesh::CSMargeVertexFromSkinMesh (dp=0x02, subKey=0x01 -> 0x10000001)
constexpr std::uint32_t kDrawPassIdxNPrimUpdate        = 0x0060U;
constexpr std::uint32_t kDrawPassIdxNPrimReflPass      = 0x009FU;
constexpr std::uint32_t kDrawPassIdxNPrimLightPass     = 0x00C3U;
constexpr std::uint32_t kDrawPassTableMinDwords        = 0x00C5U;

// ============================================================================
//  `sMhMain` & `sMhRender` Timing / Threading / VSync Offsets
// ============================================================================
constexpr std::size_t kOffMainWallMs                   = 0x0038U; // uint64_t
constexpr std::size_t kOffMainGameMs                   = 0x0040U; // uint64_t
constexpr std::size_t kOffMainStartQpcTick             = 0x0048U; // int64_t mStartQpcTick
constexpr std::size_t kOffMainWallFrame                = 0x0050U; // uint32_t
constexpr std::size_t kOffMainTargetFps                = 0x0058U; // float (60.0f)
constexpr std::size_t kOffMainFpsLimit                 = 0x005CU; // float (Turbo = 1e6f, never 0.0f)
constexpr std::size_t kOffMainFixedFrameRate           = 0x0060U; // uint8_t
constexpr std::size_t kOffMainAvgFps                   = 0x0064U; // float
constexpr std::size_t kOffMainInstFps                  = 0x0068U; // float
constexpr std::size_t kOffMainStepCount                = 0x0088U; // int32_t
constexpr std::size_t kOffMainSkip                     = 0x008CU; // uint8_t mSkip
constexpr std::size_t kOffMainPause                    = 0x008DU; // uint8_t mPause
constexpr std::size_t kOffMainPauseNextFrame           = 0x008EU; // uint8_t mPauseNextFrame
constexpr std::size_t kOffMainPausedIdleFrame          = 0x008FU; // uint8_t (0 = active sim tick, 1 = idle)
constexpr std::size_t kOffMainThreadsCreated           = 0x0090U; // uint8_t
constexpr std::size_t kOffMainDeltaTime                = 0x0094U; // float
constexpr std::size_t kOffMainDeltaSec                 = 0x00A0U; // float
constexpr std::size_t kOffMainGlobalSpeed              = 0x00A4U; // float
constexpr std::size_t kOffMainDeltaAccum               = 0x00A8U; // float
constexpr std::size_t kOffMainQueuedJobCount           = 0x00B0U; // uint32_t internal job queue count
constexpr std::size_t kOffMainThreadNum                = 0x00CCU; // uint32_t active thread count
constexpr std::size_t kOffMainRequestThreadNum         = 0x00D0U; // uint32_t requested thread count
constexpr std::size_t kOffMainQueuedJobBase            = 0x00F0U; // UnitJobItem[0x4F40]
constexpr std::uint32_t kMainQueuedJobCap              = 0x4F40U;

constexpr std::size_t kOffMainWorkerSlotBase           = 0x9E8F8U; // HANDLE hThread (i=1..31, stride 0x48)
constexpr std::size_t kOffMainWorkerThreadIdOff        = 0x9E900U; // uint32_t threadId
constexpr std::size_t kOffMainWorkerEventBoxOff        = 0x9E908U; // HANDLE* eventBox
constexpr std::size_t kOffMainWorkerIndexOff           = 0x9E928U; // uint32_t workerIdx
constexpr std::size_t kOffMainWorkerActiveOff          = 0x9E92CU; // uint32_t activeFlag
constexpr std::size_t kOffMainWorkerShutdownOff        = 0x9E930U; // uint8_t shutdownFlag
constexpr std::size_t kMainWorkerSlotStride            = 0x0048U;
constexpr std::uint32_t kMainWorkerSlotMax             = 31U;
constexpr std::size_t kOffMainQpcFreq                  = 0xAF670U; // int64_t mQpcFreq
constexpr std::size_t kOffMhMainCamera                 = 0xAF8D8U; // sMhCamera*
constexpr std::size_t kOffMhMainCollision              = 0xAF8E8U; // sMhCollision*
constexpr std::size_t kOffMhMainEventDemo              = 0xAF940U; // sEventDemo*

// sMhCollision & embedded sCollision::Collider parallel-dispatch flags
constexpr std::uint32_t kRvaMhCollisionVft                = 0x033F8330U; // sMhCollision::vft
constexpr std::uint32_t kRvaMhCollisionCtorVftLea         = 0x01AC5584U; // 48 8D 05 A5 2D 93 01 48 89 03
inline constexpr std::uint8_t kMhCollisionCtorVftLeaBytes[10] = {
    0x48, 0x8D, 0x05, 0xA5, 0x2D, 0x93, 0x01, 0x48, 0x89, 0x03
};
constexpr std::size_t   kOffMhCollColliderSetupParallel   = 0x08524U; // uint8_t (Collider + 0x3C)
constexpr std::size_t   kOffMhCollColliderContactParallel = 0x08525U; // uint8_t (Collider + 0x3D)
constexpr std::size_t   kOffMhCollColliderPhase3Parallel  = 0x08526U; // uint8_t (Collider + 0x3E)
constexpr std::size_t   kOffMhCollColliderEnabledFlag     = 0x08528U; // uint8_t (Collider + 0x40)

// sMhRender offsets (do not mutate mParallelRendering +0x93 or mQueryFrameCount +0x1F4F8)
constexpr std::size_t kOffRenderBusy                   = 0x00090U; // uint8_t mRenderingBusy
constexpr std::size_t kOffRenderParallel               = 0x00093U; // uint8_t mParallelRendering
constexpr std::size_t kOffRenderDrawBufParity          = 0x1F200U; // uint32_t mDrawBufParity (0/1)
constexpr std::size_t kOffRenderDrawEntries            = 0x1F3B0U; // uintptr_t[2] DX11 DrawCmdEntry*
constexpr std::size_t kOffRenderDrawEntryCount         = 0x1F3C0U; // uint32_t[2]  DX11 entry counts
constexpr std::size_t kOffRenderScenePtr               = 0x1F450U; // cRenderScene*
constexpr std::size_t kOffRenderSceneHistReset         = 0x006BCU; // uint8_t camera-cut flag on cRenderScene
constexpr std::size_t kOffRenderSwapInterval           = 0x1F51CU; // uint32_t mSwapInterval (0=VSync OFF)
constexpr std::size_t kOffRenderDx12FlatEntries        = 0x7AF18U; // uintptr_t DX12 flattened DrawCmdEntry*
constexpr std::size_t kOffRenderDx12FlatCount          = 0x7AF28U; // uint32_t  DX12 flattened count

// sUmbra worker-pool offsets
constexpr std::size_t kOffUmbraWorkerSlots             = 0x30A358U; // sUmbra::JobThread*[4]
constexpr std::size_t kOffUmbraActiveThreads           = 0x30A418U; // uint32_t active worker count
constexpr std::size_t kOffUmbraMaxThreads              = 0x30A41CU; // uint32_t allocated pool max

// sMhUnit move-line & cUnit / MtDTI offsets
constexpr std::size_t kOffUnitCs                       = 0x0008U; // CRITICAL_SECTION
constexpr std::size_t kOffUnitUseLock                  = 0x0030U; // uint8_t lock enable
constexpr std::size_t kUnitMoveLineStride              = 0x00F8U;
constexpr std::size_t kOffUnitMoveLineHead             = 0x0080U; // cUnit* head (0x38 + 0x48)
constexpr std::size_t kOffUnitMoveLineTail             = 0x0088U; // cUnit* tail (0x38 + 0x50)
constexpr std::size_t kOffUnitMoveLineFlags            = 0x0098U; // uint32_t flags (0x38 + 0x60)
constexpr std::size_t kOffUnitMoveLineUnitCount        = 0x009AU; // uint16_t unit count (0x38 + 0x62)
constexpr std::size_t kOffUnitMoveLineSpeedScale       = 0x009CU; // float speed scale
constexpr std::size_t kOffUnitMoveLineDeltaTime        = 0x00A0U; // float line dt
constexpr std::size_t kOffUnitMoveLineDeltaSec         = 0x00A4U; // float line dt/fps
constexpr std::size_t kOffUnitMoveLineMoveUs           = 0x00A8U; // uint32_t moveLine QPC us
constexpr std::size_t kOffUnitMoveLineAfterUs          = 0x00ACU; // uint32_t moveAfter QPC us
constexpr std::size_t kOffUnitMoveLineLateArr          = 0x00B0U; // MtArray<cUnit*> mLateMoveArray
constexpr std::size_t kOffUnitMoveLineLateCount        = 0x00B8U; // uint32_t mLateMoveArray.count
constexpr std::size_t kOffUnitMoveLineSerSetupArr      = 0x00D0U; // MtArray<cUnit*> mSetupSerialQueue
constexpr std::size_t kOffUnitMoveLineSerSetupCnt      = 0x00D8U;
constexpr std::size_t kOffUnitMoveLineParSetupArr      = 0x00F0U; // MtArray<cUnit*> mAddQueue
constexpr std::size_t kOffUnitMoveLineParSetupCnt      = 0x00F8U;
constexpr std::size_t kOffUnitMoveLineKillArr          = 0x0110U; // MtArray<cUnit*> mKillQueue
constexpr std::size_t kOffUnitMoveLineKillCnt          = 0x0118U;
constexpr std::size_t kOffMtArrayCount                 = 0x0008U;
constexpr std::size_t kOffMtArrayCap                   = 0x000CU;
constexpr std::size_t kOffMtArrayData                  = 0x0018U;
constexpr std::size_t kOffUnitMoveLineCount            = 0x3E38U; // uint32_t active line count (<= 64)
constexpr std::size_t kOffUnitActiveMask               = 0x4A48U; // uint64_t mActiveMask
constexpr std::size_t kOffUnitParallelThresholdUs      = 0x4A58U; // uint32_t moveAfter MT threshold
constexpr std::size_t kOffUnitCachedMoveCnt            = 0x3DD870U; // int32_t[64]
constexpr std::size_t kOffUnitCachedMoveAfterCnt       = 0x3DDD70U; // int32_t[64]

constexpr std::size_t   kOffUnitState                  = 0x000CU;
constexpr std::uint32_t kUnitStateDead                 = 0x0001U;
constexpr std::uint32_t kUnitStateSetup                = 0x0002U;
constexpr std::uint32_t kUnitStateActive               = 0x0008U;
constexpr std::uint32_t kUnitStateKill1                = 0x0010U;
constexpr std::uint32_t kUnitStateKill2                = 0x0020U;
constexpr std::size_t   kOffUnitLineIdx                = 0x0010U;
constexpr std::uint32_t kUnitLineIdxUnlinked           = 0x007FU;
constexpr std::size_t   kOffUnitFlags18                = 0x0018U;
constexpr std::size_t   kOffUnitPerfUsAccum            = 0x0028U;
constexpr std::size_t   kOffUnitPerfCallCount          = 0x002CU;
constexpr std::size_t   kOffUnitNext                   = 0x0030U;
constexpr std::size_t   kOffUnitPrev                   = 0x0038U;
constexpr std::size_t   kOffUnitGroupMask              = 0x0040U;
constexpr std::size_t   kOffUnitPrevDrawnPassMask      = 0x0050U;
constexpr std::size_t   kOffUnitDrawnPassMask          = 0x0054U;
constexpr std::size_t   kOffUnitCompListHead           = 0x0088U;
constexpr std::size_t   kOffCompMoveNext               = 0x0010U;
constexpr std::size_t   kOffUnitVftGetDti              = 0x0020U;
constexpr std::size_t   kOffUnitVftMove                = 0x0048U;
constexpr std::size_t   kOffDtiName                    = 0x0008U;

// MoveLine split-pass vtables & component purity offsets
constexpr std::uint32_t kRvaWaterWaveVft               = 0x03523AD0U;
constexpr std::uint32_t kRvaGimmickModelVft            = 0x034543C8U;
constexpr std::uint32_t kRvaGimmickSpeedTreeVft        = 0x03454690U;
constexpr std::uint32_t kRvaIvyRopeVft                 = 0x03493160U;
constexpr std::uint32_t kRvaBindBaseModelInstanceVft   = 0x0341F728U;
constexpr std::uint32_t kRvaBindBaseModelNoInstanceVft = 0x0341F920U;
constexpr std::uint32_t kRvaBindSpeedTreeVft           = 0x0341FAE8U;
constexpr std::uint32_t kRvaBindSpeedTreeNoInstanceVft = 0x0341FCE0U;
constexpr std::uint32_t kRvaMhEffectVft                = 0x03498318U;
constexpr std::uint32_t kRvaBindMhEffectVft            = 0x031EB888U;
constexpr std::uint32_t kRvaEpvVft                     = 0x03512F30U;
constexpr std::uint32_t kRvaCompObjCollisionVft        = 0x03249C40U;
constexpr std::uint32_t kRvaCompChainManagerVft        = 0x0323F9D0U;
constexpr std::uint32_t kRvaCompBindInstCtrlVft        = 0x0323F928U;
constexpr std::uint32_t kRvaCompBindLightCtrlVft       = 0x03240488U;
constexpr std::uint32_t kRvaCompWwiseTimelineVft       = 0x0324C2F8U;
constexpr std::uint32_t kRvaCompConstraintLightCtrlVft = 0x0323FFF0U;
constexpr std::uint32_t kRvaAnimalInstMove             = 0x01FBD970U;
constexpr std::uint32_t kRvaMhModelMove                = 0x01FBCCD0U;
constexpr std::uint32_t kRvaMhModelDefaultPreCbFn      = 0x01FBC7D4U;
constexpr std::uint32_t kRvaMhModelDefaultPostCbFn     = 0x01FBC7E0U;
constexpr std::uint32_t kRvaMhModelDefaultTailCbFn     = 0x01FBC7ECU;

constexpr std::size_t   kOffSpeedTreeColl              = 0x04B8U;
constexpr std::size_t   kOffBindModelDirtyFlag         = 0x0550U;
constexpr std::size_t   kOffBindModelCtrl              = 0x0560U;
constexpr std::size_t   kOffBindSpeedTreeDirtyFlag     = 0x0570U;
constexpr std::size_t   kOffBindSpeedTreeCtrl          = 0x0580U;
constexpr std::size_t   kOffMhModelCustomModeFlag      = 0x0561U;
constexpr std::size_t   kOffMhModelSecondaryCtrl       = 0x06B0U;
constexpr std::size_t   kOffMhModelPreCbTarget         = 0x08F8U;
constexpr std::size_t   kOffMhModelPreCbFn0            = 0x0900U;
constexpr std::size_t   kOffMhModelPreCbCount          = 0x0920U;
constexpr std::size_t   kOffMhModelPostCbTarget        = 0x0928U;
constexpr std::size_t   kOffMhModelPostCbFn0           = 0x0930U;
constexpr std::size_t   kOffMhModelPostCbCount         = 0x0950U;
constexpr std::size_t   kOffMhModelTailCbTarget        = 0x0958U;
constexpr std::size_t   kOffMhModelTailCbFn0           = 0x0960U;
constexpr std::size_t   kOffMhModelTailCbCount         = 0x0980U;
constexpr std::size_t   kOffGimmickModelExtraCtrl      = 0x09B8U;
constexpr std::size_t   kOffGimmickModelChainMgr       = 0x09D8U;
constexpr std::size_t   kOffIvyRopeParentUnit          = 0x0568U;
constexpr std::size_t   kOffIvyRopeState               = 0x0600U;
constexpr std::size_t   kOffAnimalInstColl             = 0x0880U;
constexpr std::size_t   kOffObjCollActiveFlag          = 0x005CU;
constexpr std::size_t   kOffObjCollHitBuf              = 0x0188U;
constexpr std::size_t   kOffObjCollHitSlotBase         = 0x0A40U;
constexpr std::size_t   kOffObjCollHitSlotStride       = 0x0070U;
constexpr std::uint32_t kObjCollHitSlotCount           = 32U;
constexpr std::size_t   kOffObjCollCoolRefBase         = 0x5020U;
constexpr std::uint32_t kObjCollCoolSlotCount          = 8U;
constexpr std::size_t   kOffChainMgrCount              = 0x0348U;
constexpr std::size_t   kOffBindCtrlTrack0             = 0x01D8U;
constexpr std::size_t   kOffBindCtrlListCount          = 0x01F0U;
constexpr std::size_t   kOffBindCtrlInitFlag           = 0x020DU;
constexpr std::size_t   kOffBindLightActiveFlag        = 0x00D5U;
constexpr std::size_t   kOffWwiseTimelineActiveFlag    = 0x005CU;
constexpr std::size_t   kOffWwiseTimelineOwner         = 0x0068U;
constexpr std::size_t   kOffWwiseTimelineGroupCount    = 0x0080U;
constexpr std::size_t   kOffWwiseTimelineCullDist      = 0x0084U;
constexpr std::size_t   kOffWwiseTimelineCulledFlag    = 0x008CU;
constexpr std::size_t   kOffWwiseTimelineInitFlag      = 0x00A0U;
constexpr std::size_t   kOffWwiseListenerPos           = 0x0300U;
constexpr std::size_t   kOffModelWorldPos              = 0x0240U;
constexpr std::size_t   kOffConstraintLightParamRes    = 0x0090U;
constexpr std::size_t   kOffMhEffectDecalActive        = 0x05E0U;
constexpr std::size_t   kOffMhEffectDecalInited        = 0x05E2U;
constexpr std::size_t   kOffMhEffectWwiseContainer     = 0x05F8U;
constexpr std::size_t   kOffMhEffectSeTriggerCount     = 0x0650U;

// Wwise Queue1 / Driver / Manager
constexpr std::size_t   kOffWwiseQueue1WriteIdx        = 0x0028U;
constexpr std::size_t   kOffWwiseQueue1ReadIdx         = 0x002CU;
constexpr std::size_t   kOffWwiseQueue1Cap             = 0x0058U;
constexpr std::size_t   kOffWwiseReqOpcode             = 0x000CU;
constexpr std::size_t   kOffWwiseDriverUpdateThread    = 0x0038U;
constexpr std::size_t   kOffWwiseMgrCullingCount       = 0x0070U;
constexpr std::size_t   kOffWwiseMgrGameObjCount       = 0x00F8U;
constexpr std::size_t   kOffWwiseMgrPendingStopCnt     = 0x02F0U;

// sQuest & sMhArea (verified quest state machine, multiplayer & 60Hz timer)
constexpr std::size_t   kOffQuestState                 = 0x0038U; // 1=Hub, 2=Active, 3=NetSync, 4=EndCountdown
constexpr std::size_t   kOffQuestId                    = 0x004CU;
constexpr std::size_t   kOffQuestCategory              = 0x0054U; // 0=None, 1=Accepted, 2=Active, 3=Clear, 5=Fail, 6=Abandon, 7=Return
constexpr std::size_t   kOffQuestEndResult             = 0x0058U; // 0=None, 4=Clear, 5=Fail, 6=Abandon, 7=Return
constexpr std::uint32_t kQuestStateHub                 = 1U;
constexpr std::uint32_t kQuestStateActive              = 2U;
constexpr std::uint32_t kQuestStateEndCountdown        = 4U;
constexpr std::uint32_t kQuestStatusActive             = 2U;
constexpr std::uint32_t kQuestStatusClear              = 3U;
constexpr std::uint32_t kQuestStatusFail               = 5U;
constexpr std::uint32_t kQuestEndResultClear           = 4U;
constexpr std::uint32_t kQuestEndResultFail            = 5U;
constexpr std::size_t   kOffQuestTimeLimitMin          = 0x0078U;
constexpr std::size_t   kOffQuestIsUnlimited           = 0xAE3BU;
constexpr std::size_t   kOffQuestRemainTicks           = 0x13180U;
constexpr std::size_t   kOffQuestUnlimitedTicks        = 0x13184U;
constexpr std::size_t   kOffQuestTickAccum             = 0x13188U;
constexpr std::size_t   kOffQuestTotalLimitTicks       = 0x13190U;
constexpr std::size_t   kOffQuestTimerStopFlag         = 0x131B0U;
constexpr std::size_t   kOffAreaIsVillage              = 0xD2EAU; // uint8_t sMhArea+0xD2EA (1 = Village/Hub)

// sNetwork / nNetwork::SessionDatabase & cSteamSession join-block
constexpr std::size_t   kOffNetworkQuestSession        = 0x0258U; // Session 0 wrapper* (4P Quest)
constexpr std::size_t   kOffNetworkLobbySession        = 0x0260U; // Session 1 wrapper* (16P Hub Lobby)
constexpr std::size_t   kOffSessionWrapperDb           = 0x0010U; // nNetwork::SessionDatabase*
constexpr std::size_t   kOffSessionDbMemberCount       = 0x6574U;
constexpr std::size_t   kOffSessionDbHostIdx           = 0xBFE8U;
constexpr std::size_t   kOffSessionDbSelfIdx           = 0xBFECU;
constexpr std::size_t   kOffSessionDbOnlineFlags       = 0xBFF0U; // bit 0 = online session active
constexpr std::uint32_t kRvaNetworkSessionVft          = 0x03531ED8U;
constexpr std::size_t   kOffNetworkSessionSteamDriver  = 0x0178U;
constexpr std::uint32_t kRvaSteamSessionVft            = 0x034FFBE0U;
constexpr std::size_t   kOffSteamSessionLobbyId        = 0x0358U;
constexpr std::size_t   kOffSteamSessionIsLocked       = 0x0398U;
constexpr std::size_t   kOffSteamSessionIsHost         = 0x03A0U;
constexpr std::size_t   kOffSteamSessionIsOnline       = 0x03A1U;
constexpr std::size_t   kOffSteamSessionLobbyType      = 0x14C8U;
constexpr std::uint32_t kRvaSteamSessionApplyLobbyType = 0x021E68F0U;
constexpr std::uint32_t kRvaSteamSessionJoinReqLockChk = 0x021E53B8U;
inline constexpr std::uint8_t kSteamSessionApplyLobbyTypeProto[17] = {
    0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0x39, 0x91, 0xC8, 0x14, 0x00, 0x00, 0x74, 0x70
};
inline constexpr std::uint8_t kSteamSessionJoinReqLockChkBytes[15] = {
    0x44, 0x38, 0xB3, 0x98, 0x03, 0x00, 0x00, 0x74, 0x17, 0x41, 0xB9, 0x85, 0x03, 0x05, 0x80
};

constexpr std::uint32_t kRvaSWwiseListenerPtr          = 0x051CA0A0U;
constexpr std::uint32_t kRvaSTimePtr                   = 0x05013830U;
constexpr std::size_t   kOffMhMainUnit                 = 0xAF8D0U;
constexpr std::size_t   kOffRenderTotalDrawItems       = 0x1F3CCU;
constexpr std::uint32_t kQuestStatusAbandon            = 6U;
constexpr std::uint32_t kQuestStatusReturn             = 7U;
constexpr std::uint32_t kQuestEndResultAbandon         = 6U;
constexpr std::uint32_t kQuestEndResultReturn          = 7U;

} // namespace tas::addr
