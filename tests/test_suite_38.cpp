// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 38
// ============================================================================
#include "test_t52_helpers.h"

// ============================================================================
//  Test 57: Pass 2c — cpuopt parallel_contacts Auto-Neutralizer, Temporary
//           Dual-Slot Steam Session Join Block (#244), & Hooked Level-2
//           Profiler Validation + Live Sampling (`sMhRender::move` #9)
// ============================================================================
struct Test57State {
    std::uintptr_t fakeExeBase          = 0U;
    std::uintptr_t fakeMain             = 0U;
    std::uintptr_t fakeColl             = 0U;
    bool           simulateCpuoptInOrig = false;
    std::uint32_t  origMainCalls        = 0U;
    std::uint8_t   obsContactInsideOrig = 0xFFU;
    std::uint32_t  applyCalls           = 0U;
    std::uintptr_t lastApplySs          = 0U;
    std::uint32_t  lastApplyTp          = 0xFFFFFFFFU;
    std::uint32_t  renderCalleeCalls    = 0U;
    std::uint32_t  renderCalleeObsCC    = 0U;
};
Test57State g_t57{};

void __fastcall Observe_OrigMainUpdateTiming_57(std::uintptr_t) {
    ++g_t57.origMainCalls;
    if (g_t57.fakeColl) {
        auto* pContact = reinterpret_cast<std::uint8_t*>(
            g_t57.fakeColl + tas::addr::kOffMhCollColliderContactParallel);
        g_t57.obsContactInsideOrig = *pContact;
        if (g_t57.simulateCpuoptInOrig) {
            // Simulate cpuopt's sMain::updateTiming pre-hook rewriting +0x8525 = 1 INSIDE orig(mhMain) (#254)!
            *pContact = 1U;
        }
    }
}

void __fastcall Mock_ApplyLobbyType_57(std::uintptr_t ss, std::uint32_t lobbyType) {
    ++g_t57.applyCalls;
    g_t57.lastApplySs = ss;
    g_t57.lastApplyTp = lobbyType;
    *reinterpret_cast<std::uint32_t*>(ss + tas::addr::kOffSteamSessionLobbyType) = lobbyType;
}

void __fastcall Observe_RenderMoveCallee_57() {
    ++g_t57.renderCalleeCalls;
    g_t57.renderCalleeObsCC =
        *reinterpret_cast<const std::uint32_t*>(g_t57.fakeMain + tas::addr::kOffMainThreadNum);
    // Simulate S1 on the current thread's real stack holding sMhMain::move's return RA 0x01AF3E0D.
    volatile std::uint64_t fakeS1 = static_cast<std::uint64_t>(g_t57.fakeExeBase + 0x01AF3E0DU);
    const std::uintptr_t stackBase  = static_cast<std::uintptr_t>(__readgsqword(0x08U));
    const std::uintptr_t stackLimit = static_cast<std::uintptr_t>(__readgsqword(0x10U));
    auto& eng = tas::TasEngine::Instance();
    eng.ProfSetMainSlotForTest(reinterpret_cast<std::uintptr_t>(&fakeS1), stackLimit, stackBase);
    eng.ProfSampleOnceForTest();
}

bool Test_Pass2c_ParallelContactsNeutralizer_JoinBlock_And_HookedProfL2() {
    g_t57 = Test57State{};
    tas::TasEngine& eng = tas::TasEngine::Instance();
    eng.Shutdown();

    const std::string rootDir = "build\\test_tas_engine_tmp";
    const std::string tasDir  = rootDir + "\\tas";
    const std::string iniPath = tasDir + "\\mhw_tas.ini";
    ::CreateDirectoryA(rootDir.c_str(), nullptr);
    ::CreateDirectoryA(tasDir.c_str(), nullptr);
    ::DeleteFileA(iniPath.c_str());

    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 57: VirtualAlloc reserve failed");
    if (!fakeExe) return false;
    struct FreeExe57 { void* p; ~FreeExe57() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } fe57{ fakeExe };

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeExeSize;
    g_t57.fakeExeBase  = exeBase;
    auto commitPage = [&](std::uintptr_t va, DWORD prot) -> bool {
        return ::VirtualAlloc(reinterpret_cast<void*>(va & ~0xFFFULL), 4096U, MEM_COMMIT, prot) != nullptr;
    };

    EXPECT(commitPage(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask, PAGE_EXECUTE_READWRITE), "Test 57: commit Patch P1");
    std::memcpy(reinterpret_cast<void*>(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask),
                tas::addr::kPatchP1OrigBytes, 16U);
    EXPECT(commitPage(exeBase + tas::addr::kRvaSMhMainPtr, PAGE_READWRITE), "Test 57: commit sMhMain ptr");
    EXPECT(commitPage(exeBase + tas::addr::kRvaSMhUnitPtr, PAGE_READWRITE), "Test 57: commit sMhUnit ptr");
    EXPECT(commitPage(exeBase + tas::addr::kRvaSMhRenderPtr, PAGE_READWRITE), "Test 57: commit sMhRender ptr");
    EXPECT(commitPage(exeBase + tas::addr::kRvaSNetworkPtr, PAGE_READWRITE), "Test 57: commit sNetwork ptr");
    EXPECT(commitPage(exeBase + tas::addr::kRvaSQuestPtr, PAGE_READWRITE), "Test 57: commit sQuest ptr");
    // Synthetic vtables inside [exeBase, exeEnd) for hooked Level-2 validation
    constexpr std::uint32_t kFakeVftRenderRva    = 0x03500100U;
    constexpr std::uint32_t kFakeVftSpeedTreeRva = 0x03500200U;
    constexpr std::uint32_t kFakeVftInstV50Rva   = 0x03500300U;
    EXPECT(commitPage(exeBase + kFakeVftRenderRva, PAGE_READWRITE), "Test 57: commit fake vtables");
    *reinterpret_cast<std::uintptr_t*>(exeBase + kFakeVftRenderRva + 0x30U)    = exeBase + tas::addr::kRvaSMhRenderMove;
    *reinterpret_cast<std::uintptr_t*>(exeBase + kFakeVftSpeedTreeRva + 0x30U) = exeBase + tas::addr::kRvaSMhSpeedTreeMove;
    *reinterpret_cast<std::uintptr_t*>(exeBase + kFakeVftInstV50Rva + 0x50U)   = exeBase + tas::addr::kRvaSMhInstancingV50;

    struct SynthStub57 { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
    const SynthStub57 kStubs57[tas::addr::kHookCount] = {
        { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 7U, { 0xB0, 0x01, 0x41, 0x5D, 0x5E, 0x5B, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 5U, { 0x48, 0x83, 0xC4, 0x38, 0xC3 } },
        { 1U, { 0xC3 } },
        { 5U, { 0x5F, 0x5E, 0x5B, 0x5D, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0xC3 } },
        { 3U, { 0x5F, 0x5D, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x68, 0x41, 0x5D, 0x5E, 0xC3 } }, { 3U, { 0xB0, 0x01, 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(commitPage(site, PAGE_EXECUTE_READWRITE), "Test 57: commit hook %zu", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
        if (i == tas::addr::kHookMainUpdateTiming) {
            const std::uint64_t cb = reinterpret_cast<std::uint64_t>(&Observe_OrigMainUpdateTiming_57);
            std::uint8_t code[12] = { 0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0 };
            std::memcpy(code + 2U, &cb, 8U);
            std::memcpy(tail, code, sizeof(code));
        } else {
            std::memcpy(tail, kStubs57[i].epilogue, kStubs57[i].epilogueLen);
        }
    }

    // Write full verified Level-2 prologues at the 3 hooked Level-2 targets (#9, #13, #18) BEFORE Init().
    // For Hook #9 (sMhRender::move @ 0x0229A080, frameBytes=0x58), emit a real x64 body that calls
    // Observe_RenderMoveCallee_57 with its return address landing at EXACT RVA 0x0229A353 (sCamera::draw)!
    const int renderL2Idx    = tas::prof::FindLevel2SpecForSite(0x01AF3E0DU);
    const int speedTreeL2Idx = tas::prof::FindLevel2SpecForSite(0x01AF3D76U);
    const int instV50L2Idx   = tas::prof::FindLevel2SpecForSite(0x01AF3D69U);
    EXPECT(renderL2Idx >= 0 && speedTreeL2Idx >= 0 && instV50L2Idx >= 0, "Test 57: find hooked L2 specs");
    {
        // SpeedTree (#13): full 10B prologue + add rsp, 0x30; pop rdi; ret
        const auto& spSt = tas::prof::kLevel2Specs[speedTreeL2Idx];
        auto* pSt = reinterpret_cast<std::uint8_t*>(exeBase + spSt.targetRva);
        std::memcpy(pSt, spSt.proto, spSt.protoLen);
        const std::uint8_t epSt[6] = { 0x48, 0x83, 0xC4, 0x30, 0x5F, 0xC3 };
        std::memcpy(pSt + spSt.protoLen, epSt, sizeof(epSt));

        // InstV50 (#18): full 10B prologue + add rsp, 0x30; pop rdi; ret
        const auto& spIn = tas::prof::kLevel2Specs[instV50L2Idx];
        auto* pIn = reinterpret_cast<std::uint8_t*>(exeBase + spIn.targetRva);
        std::memcpy(pIn, spIn.proto, spIn.protoLen);
        std::memcpy(pIn + spIn.protoLen, epSt, sizeof(epSt));

        // sMhRender::move (#9 @ 0x0229A080): full 18B prologue, NOP pad up to 0x0229A347,
        // `mov rax, imm64` (10B @ +0x2C7..+0x2D0) + `call rax` (2B @ +0x2D1..+0x2D2) -> RA == 0x0229A353!
        const auto& spRm = tas::prof::kLevel2Specs[renderL2Idx];
        auto* pRm = reinterpret_cast<std::uint8_t*>(exeBase + spRm.targetRva);
        std::memset(pRm, 0x90, 0x300U); // NOP slide
        std::memcpy(pRm, spRm.proto, spRm.protoLen);
        constexpr std::size_t kCallOff = 0x0229A353U - 0x0229A080U - 12U; // 0x2C7
        const std::uint64_t cbAddr = reinterpret_cast<std::uint64_t>(&Observe_RenderMoveCallee_57);
        pRm[kCallOff + 0U] = 0x48U;
        pRm[kCallOff + 1U] = 0xB8U;
        std::memcpy(pRm + kCallOff + 2U, &cbAddr, 8U);
        pRm[kCallOff + 10U] = 0xFFU;
        pRm[kCallOff + 11U] = 0xD0U; // call rax -> RA == 0x0229A353!
        const std::uint8_t epRm[9] = { 0x48, 0x83, 0xC4, 0x40, 0x41, 0x5E, 0x5F, 0x5E, 0xC3 };
        std::memcpy(pRm + kCallOff + 12U, epRm, sizeof(epRm));
    }

    // Allocate full-sized fake game objects
    std::vector<std::uint8_t> fakeMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeColl(0x9000U, 0U);
    std::vector<std::uint8_t> fakeUnit(0x5000U, 0U);
    std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
    std::vector<std::uint8_t> fakeSpeedTree(0x100U, 0U);
    std::vector<std::uint8_t> fakeInst(0x100U, 0U);
    std::vector<std::uint8_t> fakeQuest(0x200U, 0U);
    std::vector<std::uint8_t> fakeNet(0x400U, 0U);
    std::vector<std::uint8_t> fakeSess0(0x200U, 0U);
    std::vector<std::uint8_t> fakeSess1(0x200U, 0U);
    std::vector<std::uint8_t> fakeDb0(0xC100U, 0U);
    std::vector<std::uint8_t> fakeDb1(0xC100U, 0U);
    std::vector<std::uint8_t> fakeSs0(0x1600U, 0U);
    std::vector<std::uint8_t> fakeSs1(0x1600U, 0U);
    alignas(16) std::uint64_t fakeEventBoxes[32]{};

    g_t57.fakeMain = reinterpret_cast<std::uintptr_t>(fakeMain.data());
    g_t57.fakeColl = reinterpret_cast<std::uintptr_t>(fakeColl.data());
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)   = g_t57.fakeMain;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhUnitPtr)   = reinterpret_cast<std::uintptr_t>(fakeUnit.data());
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr) = reinterpret_cast<std::uintptr_t>(fakeRender.data());
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSNetworkPtr)  = reinterpret_cast<std::uintptr_t>(fakeNet.data());
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)    = reinterpret_cast<std::uintptr_t>(fakeQuest.data());

    // Wire sMhMain slots for collision, render, speedtree, instancing + 11 valid worker slots
    *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + tas::addr::kOffMhMainCollision) = reinterpret_cast<std::uintptr_t>(fakeColl.data());
    *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + 0xAF7B0U) = reinterpret_cast<std::uintptr_t>(fakeRender.data());
    *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + 0xAF9F0U) = reinterpret_cast<std::uintptr_t>(fakeSpeedTree.data());
    *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + 0xAF988U) = reinterpret_cast<std::uintptr_t>(fakeInst.data());
    *reinterpret_cast<std::uintptr_t*>(fakeRender.data())          = exeBase + kFakeVftRenderRva;
    *reinterpret_cast<std::uintptr_t*>(fakeSpeedTree.data())       = exeBase + kFakeVftSpeedTreeRva;
    *reinterpret_cast<std::uintptr_t*>(fakeInst.data())            = exeBase + kFakeVftInstV50Rva;

    for (std::uint32_t i = 1U; i <= 11U; ++i) {
        const std::uintptr_t slotBase = static_cast<std::uintptr_t>(i) * tas::addr::kMainWorkerSlotStride;
        *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerSlotBase)    = 0x300U + i * 4U;
        *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerThreadIdOff)  = 7000U + i;
        *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerEventBoxOff) = reinterpret_cast<std::uintptr_t>(&fakeEventBoxes[i]);
        *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerIndexOff)     = i;
        *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerActiveOff)    = 1U;
        *reinterpret_cast<std::uint8_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerShutdownOff)   = 0U;
    }
    *reinterpret_cast<std::uint8_t*>(fakeMain.data() + tas::addr::kOffMainThreadsCreated)    = 1U;
    *reinterpret_cast<std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum)        = 12U;
    *reinterpret_cast<std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainRequestThreadNum) = 12U;
    *reinterpret_cast<float*>(fakeMain.data() + tas::addr::kOffMainFpsLimit)                 = 60.0f;

    // Configure sMhCollision with valid vtable + cpuopt's parallel_contacts={0,1,0} + enabled=1
    *reinterpret_cast<std::uintptr_t*>(fakeColl.data()) = exeBase + tas::addr::kRvaMhCollisionVft;
    fakeColl[tas::addr::kOffMhCollColliderSetupParallel]   = 0U;
    fakeColl[tas::addr::kOffMhCollColliderContactParallel] = 1U;
    fakeColl[tas::addr::kOffMhCollColliderPhase3Parallel]  = 0U;
    fakeColl[tas::addr::kOffMhCollColliderEnabledFlag]     = 1U;

    // Configure sNetwork -> Session 0 (Quest: Public=2) & Session 1 (Hub Lobby: FriendsOnly=1)
    *reinterpret_cast<std::uintptr_t*>(fakeNet.data() + tas::addr::kOffNetworkQuestSession) = reinterpret_cast<std::uintptr_t>(fakeSess0.data());
    *reinterpret_cast<std::uintptr_t*>(fakeNet.data() + tas::addr::kOffNetworkLobbySession) = reinterpret_cast<std::uintptr_t>(fakeSess1.data());
    *reinterpret_cast<std::uintptr_t*>(fakeSess0.data()) = exeBase + tas::addr::kRvaNetworkSessionVft;
    *reinterpret_cast<std::uintptr_t*>(fakeSess1.data()) = exeBase + tas::addr::kRvaNetworkSessionVft;
    *reinterpret_cast<std::uintptr_t*>(fakeSess0.data() + tas::addr::kOffSessionWrapperDb) = reinterpret_cast<std::uintptr_t>(fakeDb0.data());
    *reinterpret_cast<std::uintptr_t*>(fakeSess1.data() + tas::addr::kOffSessionWrapperDb) = reinterpret_cast<std::uintptr_t>(fakeDb1.data());
    *reinterpret_cast<std::uintptr_t*>(fakeSess0.data() + tas::addr::kOffNetworkSessionSteamDriver) = reinterpret_cast<std::uintptr_t>(fakeSs0.data());
    *reinterpret_cast<std::uintptr_t*>(fakeSess1.data() + tas::addr::kOffNetworkSessionSteamDriver) = reinterpret_cast<std::uintptr_t>(fakeSs1.data());
    *reinterpret_cast<std::uint32_t*>(fakeDb0.data() + tas::addr::kOffSessionDbMemberCount) = 1U;
    *reinterpret_cast<std::uint8_t*>(fakeDb0.data() + tas::addr::kOffSessionDbOnlineFlags)  = 1U;
    *reinterpret_cast<std::uint32_t*>(fakeDb1.data() + tas::addr::kOffSessionDbMemberCount) = 1U;
    *reinterpret_cast<std::uint8_t*>(fakeDb1.data() + tas::addr::kOffSessionDbOnlineFlags)  = 1U;
    *reinterpret_cast<std::uint32_t*>(fakeQuest.data() + tas::addr::kOffQuestState)         = tas::addr::kQuestStateActive;
    *reinterpret_cast<std::uint32_t*>(fakeQuest.data() + tas::addr::kOffQuestId)            = tas::addr::kQuestIdFatalis;

    auto initSteamSess = [&](std::vector<std::uint8_t>& buf, std::uint64_t lobbyId,
                             std::uint8_t locked, std::uint8_t hostFlag, std::uint8_t onlineFlag, std::uint32_t type) {
        *reinterpret_cast<std::uintptr_t*>(buf.data())                                       = exeBase + tas::addr::kRvaSteamSessionVft;
        *reinterpret_cast<std::uint64_t*>(buf.data() + tas::addr::kOffSteamSessionLobbyId)   = lobbyId;
        buf[tas::addr::kOffSteamSessionIsLocked]                                             = locked;
        buf[tas::addr::kOffSteamSessionIsHost]                                               = hostFlag;
        buf[tas::addr::kOffSteamSessionIsOnline]                                             = onlineFlag;
        *reinterpret_cast<std::uint32_t*>(buf.data() + tas::addr::kOffSteamSessionLobbyType) = type;
    };
    initSteamSess(fakeSs0, 0x1100001000000001ULL, 0U, 1U, 1U, 2U); // Quest: Public (2)
    initSteamSess(fakeSs1, 0x1100001000000002ULL, 0U, 1U, 1U, 1U); // Hub: FriendsOnly (1)

    MhwRngHostApi host{};
    host.apiVersion               = kMhwRngApiVersion;
    host.structSize               = sizeof(MhwRngHostApi);
    host.exeBase                  = exeBase;
    host.exeEnd                   = exeEnd;
    host.GetSubPluginDir          = &Fake_GetSubPluginDir;
    host.Log                      = &CaptureLog48;
    host.ChatPrint                = &Fake_ChatPrint;
    host.ChatPrintf               = &Fake_ChatPrintf;
    host.ChatPrintAsync           = &Fake_ChatPrintAsync;
    host.ChatPrintfAsync          = &CaptureChatPrintfAsync48;
    host.RegisterGlobalObserver   = &Mock_RegisterGlobalObserver52;
    host.UnregisterGlobalObserver = &Mock_UnregisterGlobalObserver52;

    EXPECT(eng.Init(&host, 57U), "Test 57: TasEngine::Init failed");
    eng.SetSteamSessionApplyLobbyTypeForTest(&Mock_ApplyLobbyType_57);
    EXPECT(eng.GetJoinBlockEnabled(), "Test 57: join_block must default ON");

    const auto callMain       = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callRenderMove = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaSMhRenderMove);

    // (A)+(B) Idle tick: MUST NOT touch parallel_contacts or Steam sessions!
    callMain(g_t57.fakeMain);
    EXPECT(fakeColl[tas::addr::kOffMhCollColliderContactParallel] == 1U &&
           fakeSs0[tas::addr::kOffSteamSessionIsLocked] == 0U &&
           fakeSs1[tas::addr::kOffSteamSessionIsLocked] == 0U &&
           g_t57.applyCalls == 0U &&
           eng.GetJoinBlockLockedMask() == 0U,
           "Test 57(1): Idle tick must leave parallel_contacts & Steam sessions untouched");

    // StartRecord -> Tick 1: pre-orig MUST NOT touch +0x8525; cpuopt rewrites +0x8525=1 INSIDE orig(mhMain);
    // post-orig step 9 beats cpuopt and leaves +0x8524..+0x8526 == {0,0,0}, AND locks BOTH Quest (2->0) & Hub (1->0)!
    g_t57.simulateCpuoptInOrig = true;
    g_t57.obsContactInsideOrig = 0xFFU;
    EXPECT(eng.StartRecord("t57_tape", false), "Test 57(2): StartRecord failed");
    callMain(g_t57.fakeMain);
    EXPECT(g_t57.obsContactInsideOrig == 1U &&
           fakeColl[tas::addr::kOffMhCollColliderSetupParallel] == 0U &&
           fakeColl[tas::addr::kOffMhCollColliderContactParallel] == 0U &&
           fakeColl[tas::addr::kOffMhCollColliderPhase3Parallel] == 0U,
           "Test 57(2): pre-orig must leave +0x8525 untouched (obs=%u) and post-orig must beat cpuopt -> 0!",
           static_cast<unsigned>(g_t57.obsContactInsideOrig));
    EXPECT(fakeSs0[tas::addr::kOffSteamSessionIsLocked] == 1U &&
           *reinterpret_cast<std::uint32_t*>(fakeSs0.data() + tas::addr::kOffSteamSessionLobbyType) == 0U &&
           fakeSs1[tas::addr::kOffSteamSessionIsLocked] == 1U &&
           *reinterpret_cast<std::uint32_t*>(fakeSs1.data() + tas::addr::kOffSteamSessionLobbyType) == 0U &&
           g_t57.applyCalls == 2U &&
           eng.GetJoinBlockLockedMask() == 3U,
           "Test 57(2): active TAS must lock both Quest (Public->Private) & Hub (FriendsOnly->Private)");

    // Next tick: cpuopt rewrites +0x8525=1 INSIDE orig(mhMain) AND game unlocks Quest -> post-orig beats both!
    g_t57.obsContactInsideOrig = 0xFFU;
    fakeSs0[tas::addr::kOffSteamSessionIsLocked] = 0U;
    callMain(g_t57.fakeMain);
    EXPECT(g_t57.obsContactInsideOrig == 0U &&
           fakeColl[tas::addr::kOffMhCollColliderContactParallel] == 0U &&
           fakeSs0[tas::addr::kOffSteamSessionIsLocked] == 1U &&
           g_t57.applyCalls == 2U,
           "Test 57(3): post-orig must beat in-orig cpuopt rewrite (obs=%u) & re-assert +0x398 without extra Steam call",
           static_cast<unsigned>(g_t57.obsContactInsideOrig));

    // Simulate QuickReset creating a new Quest lobbyId -> snapshots & locks new lobbyId!
    initSteamSess(fakeSs0, 0x1100001000000099ULL, 0U, 1U, 1U, 2U);
    callMain(g_t57.fakeMain);
    EXPECT(fakeSs0[tas::addr::kOffSteamSessionIsLocked] == 1U &&
           *reinterpret_cast<std::uint32_t*>(fakeSs0.data() + tas::addr::kOffSteamSessionLobbyType) == 0U &&
           g_t57.applyCalls == 3U &&
           eng.GetJoinBlockLockedMask() == 3U,
           "Test 57(4): QuickReset fresh Quest lobbyId must be snapshotted & locked");
    // Record enough frames so subsequent StartPlay + FF-MT sub-tests never hit approachingStop prematurely
    for (int extraF = 0; extraF < 20; ++extraF) callMain(g_t57.fakeMain);
    EXPECT(fakeColl[tas::addr::kOffMhCollColliderContactParallel] == 0U && g_t57.origMainCalls >= 24U,
           "Test 57(4): post-orig beat cpuopt across 20 consecutive frames");

    // Stop() -> exact restore of parallel_contacts ({0,1,0}) AND exact origLobbyType (Quest=2, Hub=1)!
    g_t57.simulateCpuoptInOrig = false;
    EXPECT(eng.Stop(), "Test 57(5): Stop failed");
    callMain(g_t57.fakeMain);
    EXPECT(fakeColl[tas::addr::kOffMhCollColliderSetupParallel] == 0U &&
           fakeColl[tas::addr::kOffMhCollColliderContactParallel] == 1U &&
           fakeColl[tas::addr::kOffMhCollColliderPhase3Parallel] == 0U,
           "Test 57(5): Stop must restore saved parallel_contacts {0,1,0}");
    EXPECT(fakeSs0[tas::addr::kOffSteamSessionIsLocked] == 0U &&
           *reinterpret_cast<std::uint32_t*>(fakeSs0.data() + tas::addr::kOffSteamSessionLobbyType) == 2U &&
           fakeSs1[tas::addr::kOffSteamSessionIsLocked] == 0U &&
           *reinterpret_cast<std::uint32_t*>(fakeSs1.data() + tas::addr::kOffSteamSessionLobbyType) == 1U &&
           g_t57.applyCalls == 5U &&
           eng.GetJoinBlockLockedMask() == 0U,
           "Test 57(5): Stop must restore exact original privacy (Quest=2 Public, Hub=1 FriendsOnly!)");

    // Guest-in-Hub (slot 1 isHost=0) + Pre-locked Quest (slot 0 isLocked=1): neither touched or unlocked!
    initSteamSess(fakeSs0, 0x11000010000000A0ULL, 1U, 1U, 1U, 0U); // Already locked before TAS!
    initSteamSess(fakeSs1, 0x11000010000000B0ULL, 0U, 0U, 1U, 2U); // Guest in Hub (not host)!
    const std::uint32_t applyBeforeGuest = g_t57.applyCalls;
    EXPECT(eng.StartPlay("t57_tape", false), "Test 57(6): StartPlay failed");
    callMain(g_t57.fakeMain);
    EXPECT(fakeSs0[tas::addr::kOffSteamSessionIsLocked] == 1U &&
           fakeSs1[tas::addr::kOffSteamSessionIsLocked] == 0U &&
           *reinterpret_cast<std::uint32_t*>(fakeSs1.data() + tas::addr::kOffSteamSessionLobbyType) == 2U &&
           g_t57.applyCalls == applyBeforeGuest &&
           eng.GetJoinBlockLockedMask() == 0U,
           "Test 57(6): pre-locked Quest & guest Hub must NOT be mutated");
    EXPECT(eng.Stop(), "Test 57(6): Stop failed");
    callMain(g_t57.fakeMain);
    EXPECT(fakeSs0[tas::addr::kOffSteamSessionIsLocked] == 1U &&
           fakeSs1[tas::addr::kOffSteamSessionIsLocked] == 0U &&
           g_t57.applyCalls == applyBeforeGuest,
           "Test 57(6): Stop must NEVER unlock a pre-locked session");

    // Toggle joinblock off mid-TAS + Multiplayer guard + parallel_contacts vtable/bounds guards
    initSteamSess(fakeSs0, 0x11000010000000C0ULL, 0U, 1U, 1U, 2U);
    initSteamSess(fakeSs1, 0x11000010000000D0ULL, 0U, 1U, 1U, 1U);
    EXPECT(eng.StartPlay("t57_tape", false), "Test 57(7): StartPlay #2 failed");
    callMain(g_t57.fakeMain);
    EXPECT(eng.GetJoinBlockLockedMask() == 3U, "Test 57(7): both slots locked in Play");
    // Multiplayer quest live -> must restore immediately on next tick!
    *reinterpret_cast<std::uint32_t*>(fakeDb0.data() + tas::addr::kOffSessionDbMemberCount) = 2U;
    callMain(g_t57.fakeMain);
    EXPECT(eng.GetJoinBlockLockedMask() == 0U &&
           fakeSs0[tas::addr::kOffSteamSessionIsLocked] == 0U &&
           *reinterpret_cast<std::uint32_t*>(fakeSs0.data() + tas::addr::kOffSteamSessionLobbyType) == 2U &&
           fakeSs1[tas::addr::kOffSteamSessionIsLocked] == 0U &&
           *reinterpret_cast<std::uint32_t*>(fakeSs1.data() + tas::addr::kOffSteamSessionLobbyType) == 1U,
           "Test 57(7): multiplayer quest must immediately restore both sessions");
    *reinterpret_cast<std::uint32_t*>(fakeDb0.data() + tas::addr::kOffSessionDbMemberCount) = 1U;
    callMain(g_t57.fakeMain);
    EXPECT(eng.GetJoinBlockLockedMask() == 3U, "Test 57(7): returning solo re-engages join block");
    // Toggle joinblock off mid-TAS -> restores immediately on next tick & persists join_block=0!
    EXPECT(eng.SetJoinBlockEnabled(false), "Test 57(7): SetJoinBlockEnabled(false) failed");
    callMain(g_t57.fakeMain);
    EXPECT(eng.GetJoinBlockLockedMask() == 0U &&
           fakeSs0[tas::addr::kOffSteamSessionIsLocked] == 0U &&
           fakeSs1[tas::addr::kOffSteamSessionIsLocked] == 0U &&
           *reinterpret_cast<std::uint32_t*>(fakeSs1.data() + tas::addr::kOffSteamSessionLobbyType) == 1U,
           "Test 57(7): joinblock off must immediately restore exact privacy");
    EXPECT(eng.Stop(), "Test 57(7): Stop failed");
    callMain(g_t57.fakeMain);

    // Negative guards for parallel_contacts: corrupted vtable or +0x8528 > 1 must NEVER write!
    *reinterpret_cast<std::uintptr_t*>(fakeColl.data()) = exeBase + 0x01111110U;
    fakeColl[tas::addr::kOffMhCollColliderSetupParallel]   = 1U;
    fakeColl[tas::addr::kOffMhCollColliderContactParallel] = 1U;
    fakeColl[tas::addr::kOffMhCollColliderPhase3Parallel]  = 1U;
    EXPECT(eng.StartPlay("t57_tape", false), "Test 57(8): StartPlay bad-vft failed");
    callMain(g_t57.fakeMain);
    EXPECT(fakeColl[tas::addr::kOffMhCollColliderSetupParallel] == 1U &&
           fakeColl[tas::addr::kOffMhCollColliderContactParallel] == 1U &&
           fakeColl[tas::addr::kOffMhCollColliderPhase3Parallel] == 1U,
           "Test 57(8): corrupted sMhCollision vtable must NOT be written");
    *reinterpret_cast<std::uintptr_t*>(fakeColl.data()) = exeBase + tas::addr::kRvaMhCollisionVft;
    fakeColl[tas::addr::kOffMhCollColliderEnabledFlag]  = 2U; // > 1 invalid guard
    callMain(g_t57.fakeMain);
    EXPECT(fakeColl[tas::addr::kOffMhCollColliderContactParallel] == 1U,
           "Test 57(8): invalid +0x8528 > 1 must NOT be written");
    fakeColl[tas::addr::kOffMhCollColliderEnabledFlag] = 1U;

    // (C) ProfValidateLevel2 + Live Hooked `sMhRender::move` (#9) L2 Sampling!
    eng.ProfValidateLevel2ForTest(g_t57.fakeMain);
    EXPECT(eng.GetProfLevel2OkForTest(static_cast<std::size_t>(renderL2Idx)) &&
           eng.GetProfLevel2OkForTest(static_cast<std::size_t>(speedTreeL2Idx)) &&
           eng.GetProfLevel2OkForTest(static_cast<std::size_t>(instV50L2Idx)),
           "Test 57(9): ProfValidateLevel2 must validate all 3 hooked L2 targets (#9/#13/#18)");

    // Sample live hooked sMhRender::move on serial path AND on FF-MT raised path!
    eng.ProfSetEnabledForTest(true);
    callRenderMove(reinterpret_cast<std::uintptr_t>(fakeRender.data()));
    EXPECT(g_t57.renderCalleeCalls == 1U && g_t57.renderCalleeObsCC == 1U &&
           eng.GetProfLevel2SampleCountForTest(static_cast<std::size_t>(renderL2Idx), 0x0229A353U) == 1U,
           "Test 57(9): serial Hook #9 sMhRender::move must sample exact callee RA 0x0229A353 (sCamera::draw)!");

    EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 57(9): enable FF for MT RenderMove L2 sample");
    callMain(g_t57.fakeMain); // activates FF-MT (8T)
    callRenderMove(reinterpret_cast<std::uintptr_t>(fakeRender.data()));
    EXPECT(g_t57.renderCalleeCalls == 2U && g_t57.renderCalleeObsCC == 8U &&
           eng.GetProfLevel2SampleCountForTest(static_cast<std::size_t>(renderL2Idx), 0x0229A353U) == 2U,
           "Test 57(9): MT-raised Hook #9 sMhRender::move must ALSO sample exact callee RA 0x0229A353!");
    eng.ProfSetEnabledForTest(false);

    // Re-enable join_block, lock both slots, then verify Shutdown() restores BOTH parallel_contacts & Steam sessions!
    EXPECT(eng.SetJoinBlockEnabled(true), "Test 57(10): SetJoinBlockEnabled(true)");
    callMain(g_t57.fakeMain);
    EXPECT(eng.GetJoinBlockLockedMask() == 3U && fakeColl[tas::addr::kOffMhCollColliderContactParallel] == 0U,
           "Test 57(10): pre-Shutdown state locked & neutralized");
    eng.Shutdown();
    EXPECT(fakeColl[tas::addr::kOffMhCollColliderSetupParallel] == 1U &&
           fakeColl[tas::addr::kOffMhCollColliderContactParallel] == 1U &&
           fakeColl[tas::addr::kOffMhCollColliderPhase3Parallel] == 1U &&
           fakeSs0[tas::addr::kOffSteamSessionIsLocked] == 0U &&
           *reinterpret_cast<std::uint32_t*>(fakeSs0.data() + tas::addr::kOffSteamSessionLobbyType) == 2U &&
           fakeSs1[tas::addr::kOffSteamSessionIsLocked] == 0U &&
           *reinterpret_cast<std::uint32_t*>(fakeSs1.data() + tas::addr::kOffSteamSessionLobbyType) == 1U,
           "Test 57(10): Shutdown must cleanly restore BOTH parallel_contacts and Steam session privacy!");

    // Verify mhw_tas.ini persistence of join_block=0 across Shutdown + re-Init!
    {
        EXPECT(eng.Init(&host, 57U), "Test 57(11): re-Init #1");
        EXPECT(eng.GetJoinBlockEnabled(), "Test 57(11): join_block=1 persisted");
        EXPECT(eng.SetJoinBlockEnabled(false), "Test 57(11): save join_block=0");
        eng.Shutdown();
        EXPECT(eng.Init(&host, 57U), "Test 57(11): re-Init #2");
        EXPECT(!eng.GetJoinBlockEnabled(), "Test 57(11): join_block=0 reloaded from mhw_tas.ini");
        eng.Shutdown();
    }

    ::DeleteFileA(iniPath.c_str());
    std::printf("[PASS] Test 57: Pass 2c cpuopt parallel_contacts neutralizer, dual-slot Steam join_block (#244), & hooked L2 profiler (#9/#13/#18) verified!\n");
    return true;
}
