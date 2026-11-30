// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 15
// ============================================================================
#include "test_common.h"

// ---- Test 26: #268/#269 Frame-0 `PurgeLazyWeaponAndPlayerCollNodesSEH` (Engine-Native `mDestroyReq = 1` GC
//               + `cpObjCol + 0x5400` Hit-History Clear on `uPlayer` / `wpMain` / `wpSub` / `wpAux`,
//               Preserving `mLinkId == -1` & `isActive == 1` Nodes and Rejecting Mismatched/Dead Units) ----
std::string g_capturedLog26;
void CaptureLog26(MhwRngPluginId /*id*/, const char* fmt, ...) {
    char buf[1024]{};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    g_capturedLog26 += buf;
    g_capturedLog26 += '\n';
}

bool Test_Frame0PurgeLazyWeaponAndPlayerCollNodes() {
    static_assert(tas::addr::kOffPlWeapon            == 0x76B0U &&
                  tas::addr::kOffPlWeaponAux         == 0x76C8U &&
                  tas::addr::kOffWpSubModel          == 0x1BA0U &&
                  tas::addr::kOffModelPrimaryColl    == 0x06A8U &&
                  tas::addr::kOffObjCollNodeCount    == 0x0158U &&
                  tas::addr::kOffObjCollNodeArray    == 0x0168U &&
                  tas::addr::kOffObjColOwnerUnit     == 0x01A8U &&
                  tas::addr::kOffObjColHitHistory    == 0x5400U &&
                  tas::addr::kObjColHitHistoryStride == 0x0020U &&
                  tas::addr::kObjColHitHistoryCount  == 16U     &&
                  tas::addr::kOffCNodeParentColl     == 0x0078U &&
                  tas::addr::kOffCNodeCollIndex      == 0x0098U &&
                  tas::addr::kOffCNodeDestroyReq     == 0x00B0U &&
                  tas::addr::kOffCNodeIsActive       == 0x00B1U &&
                  tas::addr::kOffCollIndexLinkId     == 0x0020U,
                  "Test 26: #268/#269 lazy collision node GC offset constant mismatch!");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 26: VirtualAlloc reserve failed");
    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeImageSize;

    struct SynthStub {
        std::size_t  epilogueLen;
        std::uint8_t epilogue[8];
    };
    const SynthStub kStubs[tas::addr::kHookCount] = {
        { 1U, { 0xC3 } },
        { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } },
        { 1U, { 0xC3 } },
        { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } },
        { 3U, { 0x5F, 0x5D, 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } },
        { 3U, { 0x5B, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } },
        { 1U, { 0xC3 } }, { 7U, { 0xB0, 0x01, 0x41, 0x5D, 0x5E, 0x5B, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 5U, { 0x48, 0x83, 0xC4, 0x38, 0xC3 } },
        { 1U, { 0xC3 } }, { 5U, { 0x5F, 0x5E, 0x5B, 0x5D, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0xC3 } },
        { 3U, { 0x5F, 0x5D, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x68, 0x41, 0x5D, 0x5E, 0xC3 } }, { 3U, { 0xB0, 0x01, 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 26: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
        ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 32U);
    }

    const std::uint32_t singletonPages[] = {
        0x0500E000U, 0x051C4000U, 0x051C5000U
    };
    for (std::uint32_t pg : singletonPages) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 26: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
    std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    std::vector<std::uint8_t> fakeKb(0x4000U, 0U);
    std::vector<std::uint8_t> fakeMouse(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);
    std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
    std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    std::vector<std::uint8_t> fakePlayer(0x14000U, 0U);
    std::vector<std::uint8_t> fakeWpMain(0x3000U, 0U);
    std::vector<std::uint8_t> fakeWpSub(0x1000U, 0U);
    std::vector<std::uint8_t> fakeWpAux(0x1000U, 0U);
    std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);

    // 4 synthetic cpObjCollision instances (0x5600B each so hit-history 0x5400..0x55FF is fully mapped!)
    std::vector<std::uint8_t> colPl(0x5600U, 0U);
    std::vector<std::uint8_t> colWpMain(0x5600U, 0U);
    std::vector<std::uint8_t> colWpSub(0x5600U, 0U);
    std::vector<std::uint8_t> colWpAux(0x5600U, 0U);

    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto renderPtr  = reinterpret_cast<std::uintptr_t>(fakeRender.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr      = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr   = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr  = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());
    const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto wpMainPtr  = reinterpret_cast<std::uintptr_t>(fakeWpMain.data());
    const auto wpSubPtr   = reinterpret_cast<std::uintptr_t>(fakeWpSub.data());
    const auto wpAuxPtr   = reinterpret_cast<std::uintptr_t>(fakeWpAux.data());
    const auto colPlPtr   = reinterpret_cast<std::uintptr_t>(colPl.data());
    const auto colMainPtr = reinterpret_cast<std::uintptr_t>(colWpMain.data());
    const auto colSubPtr  = reinterpret_cast<std::uintptr_t>(colWpSub.data());
    const auto colAuxPtr  = reinterpret_cast<std::uintptr_t>(colWpAux.data());
    const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = renderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 1U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)       = plPtr;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U)                             = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU)                             = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U)                             = 2U;

    // Wire unit hierarchy: uPlayer -> wpMain (+0x76B0) -> wpSub (+0x1BA0), uPlayer -> wpAux (+0x76C8)
    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffUnitAliveFlags)           = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)               = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag)     = 0U;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffModelPrimaryColl)        = colPlPtr;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlWeapon)                = wpMainPtr;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlWeaponAux)             = wpAuxPtr;

    *reinterpret_cast<std::uint32_t*>(wpMainPtr + tas::addr::kOffUnitAliveFlags)       = 0x0EU;
    *reinterpret_cast<std::uintptr_t*>(wpMainPtr + tas::addr::kOffModelPrimaryColl)    = colMainPtr;
    *reinterpret_cast<std::uintptr_t*>(wpMainPtr + tas::addr::kOffWpSubModel)          = wpSubPtr;

    *reinterpret_cast<std::uint32_t*>(wpSubPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uintptr_t*>(wpSubPtr + tas::addr::kOffModelPrimaryColl)     = colSubPtr;

    *reinterpret_cast<std::uint32_t*>(wpAuxPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uintptr_t*>(wpAuxPtr + tas::addr::kOffModelPrimaryColl)     = colAuxPtr;

    struct MockCollIndex { std::uint8_t pad[0x28]; };
    struct MockCNode     { std::uint8_t pad[0xC0]; };

    MockCollIndex idxAmbient{}, idxLazy0{}, idxLazy7{};
    *reinterpret_cast<std::int32_t*>(idxAmbient.pad + tas::addr::kOffCollIndexLinkId) = -1;
    *reinterpret_cast<std::int32_t*>(idxLazy0.pad   + tas::addr::kOffCollIndexLinkId) = 0;
    *reinterpret_cast<std::int32_t*>(idxLazy7.pad   + tas::addr::kOffCollIndexLinkId) = 7;

    auto initNode = [](MockCNode& n, std::uintptr_t parentColl, const MockCollIndex* ci, std::uint8_t isActive) {
        std::memset(n.pad, 0, sizeof(n.pad));
        *reinterpret_cast<std::uintptr_t*>(n.pad + tas::addr::kOffCNodeParentColl) = parentColl;
        *reinterpret_cast<std::uintptr_t*>(n.pad + tas::addr::kOffCNodeCollIndex)  = ci ? reinterpret_cast<std::uintptr_t>(ci->pad) : 0U;
        *reinterpret_cast<std::uint8_t*>(n.pad + tas::addr::kOffCNodeDestroyReq)   = 0U;
        *reinterpret_cast<std::uint8_t*>(n.pad + tas::addr::kOffCNodeIsActive)     = isActive;
    };
    auto writeHitHist = [](std::uint8_t* colBuf, std::uint32_t k, std::uintptr_t nodePtr, std::uint64_t val8, std::uint32_t val10) {
        std::uint8_t* slot = colBuf + tas::addr::kOffObjColHitHistory +
                             static_cast<std::size_t>(k) * tas::addr::kObjColHitHistoryStride;
        *reinterpret_cast<std::uintptr_t*>(slot + 0x00U) = nodePtr;
        *reinterpret_cast<std::uint64_t*>(slot + 0x08U)  = val8;
        *reinterpret_cast<std::uint32_t*>(slot + 0x10U)  = val10;
    };
    auto isHitHistZero = [](const std::uint8_t* colBuf, std::uint32_t k) -> bool {
        const std::uint8_t* slot = colBuf + tas::addr::kOffObjColHitHistory +
                                   static_cast<std::size_t>(k) * tas::addr::kObjColHitHistoryStride;
        return *reinterpret_cast<const std::uint64_t*>(slot + 0x00U) == 0ULL &&
               *reinterpret_cast<const std::uint64_t*>(slot + 0x08U) == 0ULL &&
               *reinterpret_cast<const std::uint32_t*>(slot + 0x10U) == 0U;
    };

    // Nodes:
    //  uPlayer: nPlAmbient (linkId=-1, inactive -> KEEP), nPlLazy (linkId=7, inactive -> PURGE #1)
    //  wpMain : nWpAmbient (linkId=-1, inactive -> KEEP), nWpActive (linkId=0, isActive=1 -> KEEP),
    //           nWpLazyA (linkId=0, inactive -> PURGE #2), nWpLazyB (linkId=7, inactive -> PURGE #3),
    //           nWpBadParent (parentColl mismatch -> SKIP), nWpNullIdx (collIdx=null -> SKIP)
    //  wpSub  : nSubLazy (linkId=0, inactive -> PURGE #4)
    //  wpAux  : nAuxLazy (linkId=7, inactive -> PURGE #5)
    MockCNode nPlAmbient{}, nPlLazy{};
    MockCNode nWpAmbient{}, nWpActive{}, nWpLazyA{}, nWpLazyB{}, nWpBadParent{}, nWpNullIdx{};
    MockCNode nSubLazy{}, nAuxLazy{};
    initNode(nPlAmbient,   colPlPtr,   &idxAmbient, 0U);
    initNode(nPlLazy,      colPlPtr,   &idxLazy7,   0U);
    initNode(nWpAmbient,   colMainPtr, &idxAmbient, 0U);
    initNode(nWpActive,    colMainPtr, &idxLazy0,   1U);
    initNode(nWpLazyA,     colMainPtr, &idxLazy0,   0U);
    initNode(nWpLazyB,     colMainPtr, &idxLazy7,   0U);
    initNode(nWpBadParent, colPlPtr,   &idxLazy0,   0U); // parent mismatch against colMainPtr!
    initNode(nWpNullIdx,   colMainPtr, nullptr,     0U); // null collIdx!
    initNode(nSubLazy,     colSubPtr,  &idxLazy0,   0U);
    initNode(nAuxLazy,     colAuxPtr,  &idxLazy7,   0U);

    std::uintptr_t arrPl[2]   = { reinterpret_cast<std::uintptr_t>(nPlAmbient.pad), reinterpret_cast<std::uintptr_t>(nPlLazy.pad) };
    std::uintptr_t arrMain[6] = {
        reinterpret_cast<std::uintptr_t>(nWpAmbient.pad), reinterpret_cast<std::uintptr_t>(nWpActive.pad),
        reinterpret_cast<std::uintptr_t>(nWpLazyA.pad),   reinterpret_cast<std::uintptr_t>(nWpLazyB.pad),
        reinterpret_cast<std::uintptr_t>(nWpBadParent.pad), reinterpret_cast<std::uintptr_t>(nWpNullIdx.pad)
    };
    std::uintptr_t arrSub[1]  = { reinterpret_cast<std::uintptr_t>(nSubLazy.pad) };
    std::uintptr_t arrAux[1]  = { reinterpret_cast<std::uintptr_t>(nAuxLazy.pad) };

    auto wireCol = [](std::uintptr_t colP, std::uintptr_t ownerUnit, std::uintptr_t* arr, std::uint32_t cnt) {
        *reinterpret_cast<std::uintptr_t*>(colP + tas::addr::kOffObjColOwnerUnit)   = ownerUnit;
        *reinterpret_cast<std::uint32_t*>(colP + tas::addr::kOffObjCollNodeCount)   = cnt;
        *reinterpret_cast<std::uintptr_t*>(colP + tas::addr::kOffObjCollNodeArray)  = reinterpret_cast<std::uintptr_t>(arr);
    };
    wireCol(colPlPtr,   plPtr,     arrPl,   2U);
    wireCol(colMainPtr, wpMainPtr, arrMain, 6U);
    wireCol(colSubPtr,  wpSubPtr,  arrSub,  1U);
    wireCol(colAuxPtr,  wpAuxPtr,  arrAux,  1U);

    // Populate hit-history slots on colWpMain: slot 0 -> nWpLazyA (CLEAR), slot 5 -> nWpActive (KEEP),
    // slot 15 (+0x55E0, boundary!) -> nWpLazyB (CLEAR), slot 8 -> nWpAmbient (KEEP)
    writeHitHist(colWpMain.data(),  0U, reinterpret_cast<std::uintptr_t>(nWpLazyA.pad),   0x11223344ULL, 99U);
    writeHitHist(colWpMain.data(),  5U, reinterpret_cast<std::uintptr_t>(nWpActive.pad),  0x55667788ULL, 55U);
    writeHitHist(colWpMain.data(),  8U, reinterpret_cast<std::uintptr_t>(nWpAmbient.pad), 0x99AABBCCULL, 88U);
    writeHitHist(colWpMain.data(), 15U, reinterpret_cast<std::uintptr_t>(nWpLazyB.pad),   0xDDEEFF00ULL, 15U);

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\purge26.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\purge26.fp.bin");

    g_capturedLog26.clear();
    g_fakeRngMode     = kMhwRngModeSelective;
    g_fakeEpochResets = 0ULL;
    g_mockBiq         = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 1U;

    BetterINQ_ApiV1 mockBiqApi{};
    mockBiqApi.structSize       = sizeof(BetterINQ_ApiV1);
    mockBiqApi.version          = BETTERINQ_API_VERSION_1;
    mockBiqApi.Release          = &MockBiq_Release;
    mockBiqApi.GetStatus        = &MockBiq_GetStatus;
    mockBiqApi.RequestRestart   = &MockBiq_RequestRestart;
    mockBiqApi.GetCommandStatus = &MockBiq_GetCommandStatus;

    MhwRngHostApi fakeHost{};
    fakeHost.apiVersion       = kMhwRngApiVersion;
    fakeHost.structSize       = sizeof(MhwRngHostApi);
    fakeHost.exeBase          = exeBase;
    fakeHost.exeEnd           = exeEnd;
    fakeHost.GetSubPluginDir  = &Fake_GetSubPluginDir;
    fakeHost.Log              = &CaptureLog26;
    fakeHost.ChatPrint        = &Fake_ChatPrint;
    fakeHost.ChatPrintf       = &Fake_ChatPrintf;
    fakeHost.ChatPrintAsync   = &Fake_ChatPrintAsync;
    fakeHost.ChatPrintfAsync  = &Fake_ChatPrintfAsync;
    fakeHost.SetEngineMode    = &Fake_SetEngineMode;
    fakeHost.GetEngineMode    = &Fake_GetEngineMode;
    fakeHost.ResetEpoch       = &Fake_ResetEpoch;
    fakeHost.GetMasterSeed    = &Fake_GetMasterSeed;
    fakeHost.ExecuteCommand   = &Fake_ExecuteCommand;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 26: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 126ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    // Trigger Frame-0 Sync Barrier via mock `record -r`
    EXPECT(eng.StartRecord("purge26", true, 66845U), "Test 26: StartRecord -r failed");
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // Executes ExecuteFrame0SyncBarrier -> FlushCmdCtrlAndCameraSEH -> PurgeLazyWeaponAndPlayerCollNodesSEH!

    // 1. Verify exact purged vs untouched nodes across ALL 4 units
    EXPECT(nPlAmbient.pad[tas::addr::kOffCNodeDestroyReq]   == 0U &&
           nWpAmbient.pad[tas::addr::kOffCNodeDestroyReq]   == 0U &&
           nWpActive.pad[tas::addr::kOffCNodeDestroyReq]    == 0U &&
           nWpBadParent.pad[tas::addr::kOffCNodeDestroyReq] == 0U &&
           nWpNullIdx.pad[tas::addr::kOffCNodeDestroyReq]   == 0U,
           "Test 26: Ambient/active/mismatched/null-idx nodes MUST NOT get mDestroyReq=1!");
    EXPECT(nPlLazy.pad[tas::addr::kOffCNodeDestroyReq]      == 1U &&
           nWpLazyA.pad[tas::addr::kOffCNodeDestroyReq]     == 1U &&
           nWpLazyB.pad[tas::addr::kOffCNodeDestroyReq]     == 1U &&
           nSubLazy.pad[tas::addr::kOffCNodeDestroyReq]     == 1U &&
           nAuxLazy.pad[tas::addr::kOffCNodeDestroyReq]     == 1U,
           "Test 26: All 5 inactive lazy attack nodes across uPlayer/wpMain/wpSub/wpAux MUST get mDestroyReq=1! (got %u,%u,%u,%u,%u log=%s)",
           static_cast<unsigned>(nPlLazy.pad[tas::addr::kOffCNodeDestroyReq]),
           static_cast<unsigned>(nWpLazyA.pad[tas::addr::kOffCNodeDestroyReq]),
           static_cast<unsigned>(nWpLazyB.pad[tas::addr::kOffCNodeDestroyReq]),
           static_cast<unsigned>(nSubLazy.pad[tas::addr::kOffCNodeDestroyReq]),
           static_cast<unsigned>(nAuxLazy.pad[tas::addr::kOffCNodeDestroyReq]),
           g_capturedLog26.c_str());

    // 2. Verify hit-history slots 0 & 15 (+0x55E0) cleared, while slots 5 & 8 untouched!
    EXPECT(isHitHistZero(colWpMain.data(), 0U) && isHitHistZero(colWpMain.data(), 15U) &&
           !isHitHistZero(colWpMain.data(), 5U) && !isHitHistZero(colWpMain.data(), 8U),
           "Test 26: Hit-history clear mismatch (slots 0 & 15 must clear, slots 5 & 8 must stay intact)!");

    // 3. Verify Frame-0 log line contains `purgedCollNodes=5`
    EXPECT(g_capturedLog26.find("purgedCollNodes=5") != std::string::npos,
           "Test 26: Expected `purgedCollNodes=5` in Frame-0 log:\n%s", g_capturedLog26.c_str());

    // 4. Negative safety pass: mismatched `cpObjCol + 0x1A8 != unit` and dead `unit` (`aliveFlags == 0`) skipped cleanly!
    EXPECT(eng.Stop(), "Test 26: Stop failed");
    callMainTick(mhMainPtr);
    nSubLazy.pad[tas::addr::kOffCNodeDestroyReq] = 0U;
    nAuxLazy.pad[tas::addr::kOffCNodeDestroyReq] = 0U;
    *reinterpret_cast<std::uintptr_t*>(colSubPtr + tas::addr::kOffObjColOwnerUnit) = plPtr; // bogus owner mismatch!
    *reinterpret_cast<std::uint32_t*>(wpAuxPtr + tas::addr::kOffUnitAliveFlags)    = 0U;    // dead unit!
    g_capturedLog26.clear();

    EXPECT(eng.StartRecord("purge26", true, 66845U), "Test 26(neg): StartRecord -r failed");
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr);

    EXPECT(nSubLazy.pad[tas::addr::kOffCNodeDestroyReq] == 0U &&
           nAuxLazy.pad[tas::addr::kOffCNodeDestroyReq] == 0U &&
           g_capturedLog26.find("purgedCollNodes=0") != std::string::npos,
           "Test 26(neg): Mismatched cpObjCol owner or dead unit MUST be skipped (log=%s)!", g_capturedLog26.c_str());

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\purge26.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\purge26.fp.bin");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #268/#269 Frame-0 PurgeLazyWeaponAndPlayerCollNodesSEH (mDestroyReq=1 GC, hit-history +0x5400..+0x55E0 clear, guards) verified!\n");
    return true;
}

// ---- Test 27: #282 `.mtas` `[rng]` + `| `-prefixed `[thk_preset_body]` + `thk_custom_cmd` + `sweetspot_mode` ----

bool Test_MtasRngThkPresetBodyAndSweetspotRoundTrip() {
    tas::PagedFrameBuffer srcFrames;
    for (int i = 0; i < 4; ++i) {
        tas::TasFrame f{};
        f.flags      = static_cast<std::uint8_t>(tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1);
        f.pad[0].on  = (i == 1) ? tas::kPadBitY : 0U;
        f.pad[0].trg = (i == 1) ? tas::kPadBitY : 0U;
        f.pad[1]     = f.pad[0];
        EXPECT(srcFrames.pushBack(f), "Test 27: pushBack failed");
    }

    const std::string bodyWithTrailingLf =
        "# Fatalis P1 Nasty preset\n"
        "[meta]\n"
        "name = \"fatalis_p1_nasty\"\n"
        "\n"
        "[context]\n"
        "  monster = 0x65\n"
        "  # nested comment with | pipe and = sign\n"
        "\n"
        "[rule]\n"
        "tag = p1_cone\n"
        "force = 0x123\n";

    tas::TasTapeMeta srcMeta{};
    srcMeta.questId            = 66845U;
    srcMeta.rngMasterSeed      = 0x123456789ABCDEF0ULL;
    srcMeta.rngThkPreset       = "fatalis_p1_nasty";
    srcMeta.rngThkPresetSha256 = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    srcMeta.rngThkDisabledTags = "p1_cone,p2_fly";
    srcMeta.rngThkCustomCmds   = { "rule add 0x65 any 123 1", "seq 0x65 10,20,30" };
    srcMeta.rngThkPresetBody   = bodyWithTrailingLf;
    srcMeta.rngCritMode        = "mv_tier 40 90 delta=+10,+20,+30";
    srcMeta.rngCritRate        = "85";
    srcMeta.rngSweetspotMode   = "seq 101 hold";

    const std::vector<tas::TasTapeMarker> srcMarkers = {
        { 0U, "camp_start" },
        { 2U, "cone_bait" }
    };

    std::string mtasText, err;
    EXPECT(tas::SerializeTapeMtas(srcFrames, srcMeta, srcMarkers, mtasText, &err),
           "Test 27: SerializeTapeMtas failed: %s", err.c_str());

    // Confirm `[thk_preset_body]` exists, lines are `| ` prefixed, and nested `[meta]` is NOT bare
    EXPECT(mtasText.find("\n[thk_preset_body]\n") != std::string::npos,
           "Test 27: Missing [thk_preset_body] section!");
    EXPECT(mtasText.find("\n| [meta]\n") != std::string::npos &&
           mtasText.find("\n| [context]\n") != std::string::npos &&
           mtasText.find("\n| [rule]\n") != std::string::npos &&
           mtasText.find("\n|\n") != std::string::npos,
           "Test 27: Expected `| `-prefixed nested headers and `|` blank line in [thk_preset_body]!");
    EXPECT(mtasText.find("thk_custom_cmd = \"rule add 0x65 any 123 1\"") != std::string::npos &&
           mtasText.find("thk_custom_cmd = \"seq 0x65 10,20,30\"") != std::string::npos &&
           mtasText.find("sweetspot_mode = \"seq 101 hold\"") != std::string::npos,
           "Test 27: Missing thk_custom_cmd or sweetspot_mode in [rng]!");

    tas::PagedFrameBuffer parsedFrames;
    tas::TasTapeMeta parsedMeta{};
    std::vector<tas::TasTapeMarker> parsedMarkers;
    EXPECT(tas::ParseTapeMtas(mtasText, parsedFrames, parsedMeta, parsedMarkers, &err),
           "Test 27: ParseTapeMtas failed: %s", err.c_str());

    EXPECT(parsedMeta.rngMasterSeed == srcMeta.rngMasterSeed &&
           parsedMeta.rngThkPreset == srcMeta.rngThkPreset &&
           parsedMeta.rngThkPresetSha256 == srcMeta.rngThkPresetSha256 &&
           parsedMeta.rngThkDisabledTags == srcMeta.rngThkDisabledTags &&
           parsedMeta.rngThkCustomCmds == srcMeta.rngThkCustomCmds &&
           parsedMeta.rngThkPresetBody == bodyWithTrailingLf &&
           parsedMeta.rngCritMode == srcMeta.rngCritMode &&
           parsedMeta.rngCritRate == srcMeta.rngCritRate &&
           parsedMeta.rngSweetspotMode == srcMeta.rngSweetspotMode,
           "Test 27: Round-trip [rng] / [thk_preset_body] mismatch! (bodyLen=%zu vs %zu)",
           parsedMeta.rngThkPresetBody.size(), bodyWithTrailingLf.size());
    EXPECT(parsedFrames.size() == 4U && parsedMarkers.size() == 2U &&
           parsedMarkers[1].frame == 2U && parsedMarkers[1].name == "cone_bait",
           "Test 27: [markers]/[inputs] corrupted after [thk_preset_body]!");

    // Also test preset body WITHOUT trailing newline (bit-exact preservation!)
    srcMeta.rngThkPresetBody = "[meta]\nname = no_trailing_nl";
    mtasText.clear();
    EXPECT(tas::SerializeTapeMtas(srcFrames, srcMeta, srcMarkers, mtasText, &err) &&
           tas::ParseTapeMtas(mtasText, parsedFrames, parsedMeta, parsedMarkers, &err) &&
           parsedMeta.rngThkPresetBody == srcMeta.rngThkPresetBody,
           "Test 27: Non-trailing-LF [thk_preset_body] round-trip mismatch!");

    // Legacy `.mtas` backward-compatibility (no thk_custom_cmd, no sweetspot_mode, no [thk_preset_body])
    const std::string legacyMtas =
        "[meta]\n"
        "format_version = 1\n"
        "quest_id = 66845\n"
        "fps = 60.0000\n"
        "\n"
        "[rng]\n"
        "master_seed = 0x0000000000000042\n"
        "thk_preset = \"\"\n"
        "crit_mode = \"\"\n"
        "crit_rate = \"auto\"\n"
        "\n"
        "[inputs]\n"
        "    2 | NONE             | L(0,0)             | =          | =\n";
    EXPECT(tas::ParseTapeMtas(legacyMtas, parsedFrames, parsedMeta, parsedMarkers, &err),
           "Test 27: Legacy .mtas parse failed: %s", err.c_str());
    EXPECT(parsedFrames.size() == 2U &&
           parsedMeta.rngThkPreset.empty() &&
           parsedMeta.rngThkPresetBody.empty() &&
           parsedMeta.rngThkCustomCmds.empty() &&
           parsedMeta.rngSweetspotMode == "vanilla",
           "Test 27: Legacy .mtas defaults mismatch!");

    // Re-serializing legacy/vanilla meta omits `[thk_preset_body]` and `sweetspot_mode`
    std::string legacyReserialized;
    EXPECT(tas::SerializeTapeMtas(parsedFrames, parsedMeta, parsedMarkers, legacyReserialized, &err),
           "Test 27: Re-serialize legacy meta failed");
    EXPECT(legacyReserialized.find("[thk_preset_body]") == std::string::npos &&
           legacyReserialized.find("sweetspot_mode") == std::string::npos &&
           legacyReserialized.find("thk_custom_cmd") == std::string::npos,
           "Test 27: Vanilla/empty meta must omit [thk_preset_body], sweetspot_mode, thk_custom_cmd!");

    std::printf("[PASS] #282 `.mtas` [rng] + `| `-prefixed [thk_preset_body] + thk_custom_cmd + sweetspot_mode round-trip & legacy compat verified!\n");
    return true;
}

// ---- Test 28: #282 Sweetspot Config Parser/Formatter & Deterministic Tie-Break Selector ----

bool Test_SweetspotParserAndSelector() {
    tas::SweetspotConfig cfg{};
    std::string err;

    // Canonical parse & format round-trips
    EXPECT(tas::ParseSweetspotModeSpec("", cfg, &err) && cfg.mode == tas::SweetspotMode::Vanilla &&
           tas::FormatSweetspotModeSpec(cfg) == "vanilla", "Test 28: empty -> vanilla failed");
    EXPECT(tas::ParseSweetspotModeSpec("off", cfg, &err) && cfg.mode == tas::SweetspotMode::Vanilla,
           "Test 28: off -> vanilla failed");
    EXPECT(tas::ParseSweetspotModeSpec("default", cfg, &err) && cfg.mode == tas::SweetspotMode::Vanilla,
           "Test 28: default -> vanilla failed");
    EXPECT(tas::ParseSweetspotModeSpec("always", cfg, &err) && cfg.mode == tas::SweetspotMode::Always &&
           tas::FormatSweetspotModeSpec(cfg) == "always", "Test 28: always failed");
    EXPECT(tas::ParseSweetspotModeSpec("sweet", cfg, &err) && cfg.mode == tas::SweetspotMode::Always,
           "Test 28: sweet alias failed");
    EXPECT(tas::ParseSweetspotModeSpec("never", cfg, &err) && cfg.mode == tas::SweetspotMode::Never &&
           tas::FormatSweetspotModeSpec(cfg) == "never", "Test 28: never failed");
    EXPECT(tas::ParseSweetspotModeSpec("normal", cfg, &err) && cfg.mode == tas::SweetspotMode::Never,
           "Test 28: normal alias failed");
    EXPECT(tas::ParseSweetspotModeSpec("seq 101", cfg, &err) &&
           tas::FormatSweetspotModeSpec(cfg) == "seq 101 loop", "Test 28: seq default loop failed");
    EXPECT(tas::ParseSweetspotModeSpec("seq sNn hold", cfg, &err) &&
           tas::FormatSweetspotModeSpec(cfg) == "seq 100 hold", "Test 28: seq hold failed");
    EXPECT(tas::ParseSweetspotModeSpec("seq 10 vanilla", cfg, &err) &&
           tas::FormatSweetspotModeSpec(cfg) == "seq 10 vanilla", "Test 28: seq vanilla failed");
    EXPECT(tas::ParseSweetspotModeSpec("rate 75%", cfg, &err) && cfg.ratePct == 75U &&
           tas::FormatSweetspotModeSpec(cfg) == "rate 75", "Test 28: rate 75%% failed");
    EXPECT(tas::ParseSweetspotModeSpec("rate 0", cfg, &err) && cfg.ratePct == 0U, "Test 28: rate 0 failed");
    EXPECT(tas::ParseSweetspotModeSpec("rate 100", cfg, &err) && cfg.ratePct == 100U, "Test 28: rate 100 failed");

    // Invalid specs rejected
    EXPECT(!tas::ParseSweetspotModeSpec("seq", cfg, &err) &&
           !tas::ParseSweetspotModeSpec("seq 102", cfg, &err) &&
           !tas::ParseSweetspotModeSpec("seq 10 bogus", cfg, &err) &&
           !tas::ParseSweetspotModeSpec("rate 101", cfg, &err) &&
           !tas::ParseSweetspotModeSpec("rate -1", cfg, &err) &&
           !tas::ParseSweetspotModeSpec("always extra", cfg, &err) &&
           !tas::ParseSweetspotModeSpec("unknown_mode", cfg, &err),
           "Test 28: Invalid sweetspot specs must be rejected!");

    const std::uint32_t sweetSlots[2]  = { 1U, 3U };
    const std::uint32_t normalSlots[2] = { 0U, 2U };
    tas::SweetspotStats st{};
    std::uint32_t chosen = 99U;

    // Strict fairness: pure-sweet or pure-normal tie-groups MUST passthrough without touching stats!
    EXPECT(tas::ParseSweetspotModeSpec("always", cfg, &err), "Test 28: parse always");
    EXPECT(!tas::SelectSweetspotSlot(cfg, sweetSlots, 2U, normalSlots, 0U, st, nullptr, nullptr, chosen) &&
           !tas::SelectSweetspotSlot(cfg, sweetSlots, 0U, normalSlots, 2U, st, nullptr, nullptr, chosen) &&
           st.mixedTieBreaks == 0ULL && st.sweetWins == 0ULL && st.normalWins == 0ULL,
           "Test 28: Pure-sweet or pure-normal tie-break MUST passthrough!");

    // Vanilla on mixed group MUST passthrough without touching stats
    EXPECT(tas::ParseSweetspotModeSpec("vanilla", cfg, &err), "Test 28: parse vanilla");
    EXPECT(!tas::SelectSweetspotSlot(cfg, sweetSlots, 1U, normalSlots, 1U, st, nullptr, nullptr, chosen) &&
           st.mixedTieBreaks == 0ULL, "Test 28: Vanilla must passthrough!");

    // Always & Never with deterministic draw sequence
    struct MockSeqDraw {
        const std::uint32_t* vals;
        std::size_t          cnt;
        std::size_t          idx;
        static std::uint32_t Draw(void* p) noexcept {
            auto* m = static_cast<MockSeqDraw*>(p);
            return (m && m->cnt > 0U) ? m->vals[(m->idx++) % m->cnt] : 0U;
        }
    };
    const std::uint32_t subDraws[] = { 0U, 1U };
    MockSeqDraw md{ subDraws, 2U, 0U };

    EXPECT(tas::ParseSweetspotModeSpec("always", cfg, &err), "Test 28: parse always");
    EXPECT(tas::SelectSweetspotSlot(cfg, sweetSlots, 2U, normalSlots, 2U, st, &MockSeqDraw::Draw, &md, chosen) &&
           chosen == 1U, "Test 28: always draw 0 -> slot 1");
    EXPECT(tas::SelectSweetspotSlot(cfg, sweetSlots, 2U, normalSlots, 2U, st, &MockSeqDraw::Draw, &md, chosen) &&
           chosen == 3U && st.mixedTieBreaks == 2ULL && st.sweetWins == 2ULL && st.normalWins == 0ULL,
           "Test 28: always draw 1 -> slot 3");

    EXPECT(tas::ParseSweetspotModeSpec("never", cfg, &err), "Test 28: parse never");
    md.idx = 0U;
    EXPECT(tas::SelectSweetspotSlot(cfg, sweetSlots, 1U, normalSlots, 2U, st, &MockSeqDraw::Draw, &md, chosen) &&
           chosen == 0U, "Test 28: never draw 0 -> slot 0");
    EXPECT(tas::SelectSweetspotSlot(cfg, sweetSlots, 1U, normalSlots, 2U, st, &MockSeqDraw::Draw, &md, chosen) &&
           chosen == 2U && st.mixedTieBreaks == 4ULL && st.normalWins == 2ULL,
           "Test 28: never draw 1 -> slot 2");

    // Seq loop / hold / vanilla
    auto runSeq = [&](const char* spec, int expect[4]) -> bool {
        tas::SweetspotConfig c{};
        tas::SweetspotStats s{};
        if (!tas::ParseSweetspotModeSpec(spec, c, nullptr)) return false;
        for (int i = 0; i < 4; ++i) {
            std::uint32_t out = 99U;
            const bool steered = tas::SelectSweetspotSlot(c, sweetSlots, 1U, normalSlots, 1U, s, nullptr, nullptr, out);
            const int got = !steered ? -1 : (out == sweetSlots[0] ? 1 : 0);
            if (got != expect[i]) return false;
        }
        return true;
    };
    int expLoop[4]    = { 1, 0, 1, 0 };
    int expHold[4]    = { 1, 0, 0, 0 };
    int expVanilla[4] = { 1, 0, -1, -1 };
    EXPECT(runSeq("seq 10 loop", expLoop) &&
           runSeq("seq 10 hold", expHold) &&
           runSeq("seq 10 vanilla", expVanilla),
           "Test 28: seq loop/hold/vanilla behavior mismatch!");

    // Rate mode: 30% with draws {0, 29, 30, 99} -> S, S, N, N
    const std::uint32_t rateDraws[] = { 0U, 29U, 30U, 99U };
    MockSeqDraw rmd{ rateDraws, 4U, 0U };
    tas::SweetspotStats rst{};
    EXPECT(tas::ParseSweetspotModeSpec("rate 30", cfg, &err), "Test 28: parse rate 30");
    const bool expectSweet[4] = { true, true, false, false };
    for (int i = 0; i < 4; ++i) {
        EXPECT(tas::SelectSweetspotSlot(cfg, sweetSlots, 1U, normalSlots, 1U, rst, &MockSeqDraw::Draw, &rmd, chosen) &&
               chosen == (expectSweet[i] ? sweetSlots[0] : normalSlots[0]),
               "Test 28: rate 30 step %d mismatch (chosen=%u)", i, chosen);
    }
    EXPECT(rst.mixedTieBreaks == 4ULL && rst.sweetWins == 2ULL && rst.normalWins == 2ULL,
           "Test 28: rate 30 stats mismatch!");

    std::printf("[PASS] #282 Sweetspot parser/formatter & deterministic tie-break selector (all modes + fairness guards) verified!\n");
    return true;
}
