// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 26
// ============================================================================
#include "test_common.h"

bool Test_AutoReseedSuppressionAndPreRestartRecordRoll() {
    std::printf("[TEST 46] MIRA v3.6 AutoReseed suppression (all active TAS modes), 0-ULP pre-restart record roll & v3.5 compat...\n");

    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 46: VirtualAlloc failed");
    if (!fakeExe) return false;
    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeExeSize;

    struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
    const SynthStub kStubs[tas::addr::kHookCount] = {
        { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } },
        { 1U, { 0xC3 } }, { 7U, { 0xB0, 0x01, 0x41, 0x5D, 0x5E, 0x5B, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 5U, { 0x48, 0x83, 0xC4, 0x38, 0xC3 } },
        { 1U, { 0xC3 } }, { 5U, { 0x5F, 0x5E, 0x5B, 0x5D, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0xC3 } },
        { 3U, { 0x5F, 0x5D, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x68, 0x41, 0x5D, 0x5E, 0xC3 } }, { 3U, { 0xB0, 0x01, 0xC3 } }
    };
    auto emitAbsJmp = [](std::uintptr_t at, std::uintptr_t target) {
        auto* p = reinterpret_cast<std::uint8_t*>(at);
        p[0] = 0xFFU; p[1] = 0x25U;
        std::memset(p + 2U, 0, 4U);
        const std::uint64_t addr64 = static_cast<std::uint64_t>(target);
        std::memcpy(p + 6U, &addr64, 8U);
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 46: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
            emitAbsJmp(site + sp.patchLen, reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15));
        } else {
            std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
        }
        ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 64U);
    }

    const std::uintptr_t rvas[] = {
        tas::addr::kRvaSMhMainPtr, tas::addr::kRvaSMhRenderPtr,
        tas::addr::kRvaSPlayerPtr, tas::addr::kRvaSQuestPtr,
        tas::addr::kRvaSMhGuiPtr, tas::addr::kRvaSMhPadPtr,
        tas::addr::kRvaIsCommandAllowedA
    };
    for (std::uintptr_t rva : rvas) {
        const DWORD prot = (rva == tas::addr::kRvaIsCommandAllowedA) ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>((exeBase + rva) & ~0xFFFULL), 4096U, MEM_COMMIT, prot) != nullptr,
               "Test 46: commit singleton page failed");
    }
    {
        auto* fn = reinterpret_cast<std::uint8_t*>(exeBase + tas::addr::kRvaIsCommandAllowedA);
        fn[0] = 0xB0U; fn[1] = 0x01U; fn[2] = 0xC3U;
        ::FlushInstructionCache(::GetCurrentProcess(), fn, 16U);
    }

    alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePlayer(0x16000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeGui(0x16000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSCam(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);

    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto sCamPtr    = reinterpret_cast<std::uintptr_t>(fakeSCam.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());

    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)       = plPtr;
    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = sCamPtr;
    *reinterpret_cast<std::uintptr_t*>(sCamPtr + tas::addr::kOffVpCameraPtr)           = camUnitPtr;
    *reinterpret_cast<std::uint8_t*>(sCamPtr + 0x0070U)                                = 1U;
    *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffUnitAliveFlags)       = 0x0EU;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)            = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)          = reinterpret_cast<std::uintptr_t>(fakeRender.data());
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)            = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)             = sQuestPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhGuiPtr)             = reinterpret_cast<std::uintptr_t>(fakeGui.data());
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)             = reinterpret_cast<std::uintptr_t>(fakePad.data());
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 1U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainTargetFps)                = 60.0f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)            = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)               = 0x01U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)           = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestId)              = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestCategory)        = 2U;

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    const char* pRec46a   = "build\\test_tas_engine_tmp\\tas\\ar46a.mtas";
    const char* pRec46aFp = "build\\test_tas_engine_tmp\\tas\\ar46a.fp.bin";
    const char* pRec46b   = "build\\test_tas_engine_tmp\\tas\\ar46b.mtas";
    const char* pRec46bFp = "build\\test_tas_engine_tmp\\tas\\ar46b.fp.bin";
    ::DeleteFileA(pRec46a); ::DeleteFileA(pRec46aFp); ::DeleteFileA(pRec46b); ::DeleteFileA(pRec46bFp);

    auto& eng = tas::TasEngine::Instance();
    struct Cleanup46 {
        tas::TasEngine& e; void* mem; const char *a, *b, *c, *d;
        ~Cleanup46() {
            e.Shutdown();
            ::DeleteFileA(a); ::DeleteFileA(b); ::DeleteFileA(c); ::DeleteFileA(d);
            if (mem) ::VirtualFree(mem, 0U, MEM_RELEASE);
        }
    } cl46{ eng, fakeExe, pRec46a, pRec46aFp, pRec46b, pRec46bFp };

    BetterINQ_ApiV1 biqApi{};
    biqApi.structSize       = sizeof(biqApi);
    biqApi.version          = BETTERINQ_API_VERSION_1;
    biqApi.GetStatus        = &MockBiq46_GetStatus;
    biqApi.RequestRestart   = &MockBiq46_RequestRestart;
    biqApi.GetCommandStatus = &MockBiq45_GetCommandStatus;

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmd  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    // Part A: Backward compatibility against older v3.5 host structSize (no v3.6 fields)
    {
        g_mockAr46 = MockAutoReseed46{};
        g_fakeRngMode = kMhwRngModeSelective;
        MhwRngHostApi hostV35{};
        hostV35.apiVersion      = kMhwRngApiVersion;
        hostV35.structSize      = static_cast<std::uint32_t>(offsetof(MhwRngHostApi, ReleaseService) + sizeof(hostV35.ReleaseService));
        hostV35.exeBase         = exeBase;
        hostV35.exeEnd          = exeEnd;
        hostV35.GetSubPluginDir = &Fake_GetSubPluginDir;
        hostV35.Log             = &Fake_Log;
        hostV35.ChatPrint       = &Fake_ChatPrint;
        hostV35.ChatPrintf      = &Fake_ChatPrintf;
        hostV35.ChatPrintAsync  = &Fake_ChatPrintAsync;
        hostV35.ChatPrintfAsync = &Fake_ChatPrintfAsync;
        hostV35.SetEngineMode   = &Fake_SetEngineMode;
        hostV35.GetEngineMode   = &Fake_GetEngineMode;
        hostV35.SetMasterSeed   = &Fake46_SetMasterSeed;
        hostV35.GetMasterSeed   = &Fake46_GetMasterSeed;
        hostV35.ResetEpoch      = &Fake45_ResetEpoch;
        hostV35.ExecuteCommand  = &Fake_ExecuteCommand;
        EXPECT(eng.Init(&hostV35, 46U), "Test 46(A): Init on v3.5 host failed");
        EXPECT(eng.StartRecord("ar46a", false), "Test 46(A): StartRecord on v3.5 failed");
        callMain(mhMainPtr);
        EXPECT(eng.Stop(), "Test 46(A): Stop on v3.5 failed");
        callMain(mhMainPtr);
        EXPECT(g_mockAr46.genCalls == 0U && g_mockAr46.suppressTrueCalls == 0U,
               "Test 46(A): v3.5 structSize guard failed");
        eng.Shutdown();
        ::DeleteFileA(pRec46a); ::DeleteFileA(pRec46aFp);
    }

    // Part B: Full MIRA v3.6 host integration
    g_mockAr46 = MockAutoReseed46{};
    g_fakeRngMode = kMhwRngModeSelective;
    MhwRngHostApi host{};
    host.apiVersion                 = kMhwRngApiVersion;
    host.structSize                 = sizeof(MhwRngHostApi);
    host.exeBase                    = exeBase;
    host.exeEnd                     = exeEnd;
    host.GetSubPluginDir            = &Fake_GetSubPluginDir;
    host.Log                        = &Fake_Log;
    host.ChatPrint                  = &Fake_ChatPrint;
    host.ChatPrintf                 = &Fake_ChatPrintf;
    host.ChatPrintAsync             = &Fake_ChatPrintAsync;
    host.ChatPrintfAsync            = &Fake_ChatPrintfAsync;
    host.SetEngineMode              = &Fake_SetEngineMode;
    host.GetEngineMode              = &Fake_GetEngineMode;
    host.SetMasterSeed              = &Fake46_SetMasterSeed;
    host.GetMasterSeed              = &Fake46_GetMasterSeed;
    host.ResetEpoch                 = &Fake45_ResetEpoch;
    host.ExecuteCommand             = &Fake_ExecuteCommand;
    host.GenerateRandomSeed         = &Fake46_GenerateRandomSeed;
    host.SetAutoReseedOnQuest       = &Fake46_SetAutoReseedOnQuest;
    host.IsAutoReseedOnQuestEnabled = &Fake46_IsAutoReseedOnQuestEnabled;
    host.SetAutoReseedSuppressed    = &Fake46_SetAutoReseedSuppressed;
    host.IsAutoReseedSuppressed     = &Fake46_IsAutoReseedSuppressed;

    EXPECT(eng.Init(&host, 46U), "Test 46(B): Init failed");
    eng.AttachCustomBetterInqForTest(biqApi, 460ULL);
    EXPECT(!g_mockAr46.suppressed, "Test 46(B0): Idle must NOT suppress AutoReseed");

    // B1. Paused from Idle & Step from Idle engage suppression; Stop releases to Idle
    EXPECT(eng.Pause(), "Test 46(B1): Pause failed");
    callMain(mhMainPtr);
    EXPECT(g_mockAr46.suppressed && g_mockAr46.lastSuppressOwner == 46U,
           "Test 46(B1): Paused mode must suppress AutoReseed under selfId=46");
    EXPECT(eng.Stop(), "Test 46(B1): Stop from Paused failed");
    callMain(mhMainPtr);
    EXPECT(!g_mockAr46.suppressed, "Test 46(B1): Stop to Idle must release suppression");

    EXPECT(eng.StepFrames(1U), "Test 46(B1b): StepFrames from Idle failed");
    callMain(mhMainPtr);
    EXPECT(g_mockAr46.suppressed, "Test 46(B1b): Step from Idle must suppress AutoReseed");
    EXPECT(eng.Stop(), "Test 46(B1b): Stop failed");
    callMain(mhMainPtr);
    EXPECT(!g_mockAr46.suppressed, "Test 46(B1b): Stop must release suppression");

    // B2. Neutral empty-tape Verify10 engages suppression across restart & releases on Stop
    g_mockAr46.autoReseedEnabled = true;
    g_mockAr46.liveSeed          = 0x2222333344445555ULL;
    g_mockAr46.genCalls          = 0U;
    EXPECT(eng.StartVerify10(nullptr, 66845U, 2U, tas::VerifyFfMode::Off), "Test 46(B2): neutral Verify10 failed");
    callMain(mhMainPtr);
    EXPECT(g_mockAr46.suppressed && g_mockAr46.suppressedAtRestartReq &&
           g_mockAr46.genCalls == 0U && g_mockAr46.liveSeed == 0x2222333344445555ULL,
           "Test 46(B2): Neutral Verify10 must suppress AutoReseed & NEVER re-roll seed (sup=%d atReq=%d gen=%u)",
           g_mockAr46.suppressed ? 1 : 0, g_mockAr46.suppressedAtRestartReq ? 1 : 0, g_mockAr46.genCalls);
    EXPECT(eng.Stop(), "Test 46(B2): Stop verify failed");
    callMain(mhMainPtr);
    EXPECT(!g_mockAr46.suppressed, "Test 46(B2): Stop after Verify10 must release suppression");

    // B3. Fresh Record when AutoReseedOnQuest == FALSE: preserves fixed seed (0 rolls), still suppresses while active
    g_mockAr46.autoReseedEnabled = false;
    g_mockAr46.liveSeed          = 0x1122334455667788ULL;
    g_mockAr46.genCalls          = 0U;
    EXPECT(eng.StartRecord("ar46a", /*viaRestart=*/true), "Test 46(B3): StartRecord -r (auto=false) failed");
    callMain(mhMainPtr);
    EXPECT(g_mockAr46.suppressed && g_mockAr46.suppressedAtRestartReq &&
           g_mockAr46.genCalls == 0U && g_mockAr46.seedAtRestartReq == 0x1122334455667788ULL,
           "Test 46(B3): Record -r with AutoReseed=false must preserve fixed seed (gen=%u seedAtReq=0x%llX)",
           g_mockAr46.genCalls, static_cast<unsigned long long>(g_mockAr46.seedAtRestartReq));
    EXPECT(eng.Stop(), "Test 46(B3): Stop failed");
    callMain(mhMainPtr);
    EXPECT(!g_mockAr46.suppressed, "Test 46(B3): Stop must release suppression");

    // B4. Fresh Record (`StartRecord -r`) when AutoReseedOnQuest == TRUE:
    //     MUST roll kernel entropy seed STRICTLY BEFORE BetterINQ RequestRestart while suppressed,
    //     and capture that exact rolled seed at F0 (0-ULP alignment with Replay)!
    g_mockAr46.autoReseedEnabled = true;
    g_mockAr46.liveSeed          = 0x1122334455667788ULL;
    g_mockAr46.nextGenSeed       = 0xCAFE000000000101ULL;
    g_mockAr46.genCalls          = 0U;
    g_mockAr46.setSeedCalls      = 0U;
    g_mockAr46.lastSetSeedSeq    = 0U;
    g_mockAr46.lastRestartReqSeq = 0U;
    EXPECT(eng.StartRecord("ar46a", /*viaRestart=*/true), "Test 46(B4): StartRecord -r (auto=true) failed");
    callMain(mhMainPtr); // Restarting -> IssueRequest -> Roll BEFORE RequestRestart!
    EXPECT(g_mockAr46.genCalls == 1U &&
           g_mockAr46.suppressed && g_mockAr46.suppressedAtRestartReq &&
           g_mockAr46.lastSetSeedSeq > 0U && g_mockAr46.lastRestartReqSeq > 0U &&
           g_mockAr46.lastSetSeedSeq < g_mockAr46.lastRestartReqSeq &&
           g_mockAr46.seedAtRestartReq == 0xCAFE000000000101ULL &&
           g_mockAr46.liveSeed == 0xCAFE000000000101ULL,
           "Test 46(B4): Record -r with AutoReseed=true must roll seed BEFORE RequestRestart (gen=%u setSeq=%u reqSeq=%u seedAtReq=0x%llX)",
           g_mockAr46.genCalls, g_mockAr46.lastSetSeedSeq, g_mockAr46.lastRestartReqSeq,
           static_cast<unsigned long long>(g_mockAr46.seedAtRestartReq));

    // Complete restart -> WaitingControl -> F0 Sync Barrier -> record 2 frames
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)    = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestId)       = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestCategory) = 0U;
    g_mockAr46.biqLoading = 1U;
    callMain(mhMainPtr);
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)    = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestId)       = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestCategory) = 2U;
    g_mockAr46.biqLoading = 0U;
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // F0 latch -> Recording!
    callMain(mhMainPtr); // F1
    callMain(mhMainPtr); // F2
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording &&
           g_mockAr46.suppressed && g_mockAr46.genCalls == 1U,
           "Test 46(B4 F0): Recording must stay suppressed without extra rolls (mode=%u sup=%d gen=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode),
           g_mockAr46.suppressed ? 1 : 0, g_mockAr46.genCalls);

    // B5. External BetterINQ restart while Recording with AutoReseed=true rolls next fresh seed immediately!
    g_mockAr46.biqRestartStage = 1;
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting &&
           g_mockAr46.suppressed &&
           g_mockAr46.genCalls == 2U &&
           g_mockAr46.liveSeed == 0xCAFE000000000102ULL,
           "Test 46(B5): External BetterINQ restart during Recording must roll fresh seed immediately (gen=%u seed=0x%llX)",
           g_mockAr46.genCalls, static_cast<unsigned long long>(g_mockAr46.liveSeed));

    // Complete external restart -> F0 -> record 2 frames -> Stop auto-saves ar46a with 0xCAFE000000000102!
    g_mockAr46.biqRestartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)    = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestId)       = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestCategory) = 0U;
    g_mockAr46.biqLoading = 1U;
    callMain(mhMainPtr);
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)    = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestId)       = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestCategory) = 2U;
    g_mockAr46.biqLoading = 0U;
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // F0
    callMain(mhMainPtr); // F1
    callMain(mhMainPtr); // F2
    EXPECT(eng.Stop(), "Test 46(B5): Stop failed");
    callMain(mhMainPtr);
    EXPECT(!g_mockAr46.suppressed, "Test 46(B5): Stop must release suppression");
    {
        tas::PagedFrameBuffer fb; tas::TasTapeMeta m{}; std::vector<tas::TasTapeMarker> mks; std::string err;
        EXPECT(tas::LoadTapeMtas(pRec46a, fb, m, mks, &err) &&
               m.hasRngMasterSeed && m.rngMasterSeed == 0xCAFE000000000102ULL,
               "Test 46(B5): Saved tape missing rolled MasterSeed 0xCAFE000000000102 (has=%d seed=0x%llX)",
               m.hasRngMasterSeed ? 1 : 0, static_cast<unsigned long long>(m.rngMasterSeed));
    }

    // B6. Direct non-restart StartRecord with AutoReseed=true rolls fresh seed 0xCAFE000000000103 & captures it
    EXPECT(eng.StartRecord("ar46b", false), "Test 46(B6): direct StartRecord failed");
    callMain(mhMainPtr);
    callMain(mhMainPtr);
    EXPECT(g_mockAr46.suppressed && g_mockAr46.genCalls == 3U && g_mockAr46.liveSeed == 0xCAFE000000000103ULL,
           "Test 46(B6): Direct StartRecord with AutoReseed=true must roll fresh seed (gen=%u seed=0x%llX)",
           g_mockAr46.genCalls, static_cast<unsigned long long>(g_mockAr46.liveSeed));
    EXPECT(eng.Stop(), "Test 46(B6): Stop failed");
    callMain(mhMainPtr);
    EXPECT(!g_mockAr46.suppressed, "Test 46(B6): Stop must release suppression");

    // B7. TakeOverRecord from Playing/Paused with AutoReseed=true MUST keep prefix tape seed & NOT roll!
    g_mockAr46.liveSeed = 0x9999888877776666ULL;
    const std::uint32_t genBeforeTakeover = g_mockAr46.genCalls;
    EXPECT(eng.StartPlay("ar46a", false), "Test 46(B7): StartPlay failed");
    callMain(mhMainPtr); // Playing with tape seed 0xCAFE000000000102
    EXPECT(g_mockAr46.suppressed && g_mockAr46.liveSeed == 0xCAFE000000000102ULL,
           "Test 46(B7): StartPlay must suppress & apply tape seed");
    EXPECT(eng.Pause(), "Test 46(B7): Pause during play failed");
    callMain(mhMainPtr);
    EXPECT(eng.TakeOverRecord(/*startPaused=*/false, 1U), "Test 46(B7): TakeOverRecord failed");
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording &&
           g_mockAr46.suppressed &&
           g_mockAr46.genCalls == genBeforeTakeover &&
           g_mockAr46.liveSeed == 0xCAFE000000000102ULL,
           "Test 46(B7): TakeOverRecord MUST NOT reroll seed & MUST keep suppression ON (gen=%u/%u seed=0x%llX)",
           g_mockAr46.genCalls, genBeforeTakeover, static_cast<unsigned long long>(g_mockAr46.liveSeed));

    // B8. Shutdown() while active MUST release suppression cleanly!
    eng.Shutdown();
    EXPECT(!g_mockAr46.suppressed, "Test 46(B8): Shutdown while Recording must release AutoReseed suppression!");

    std::printf("[PASS] MIRA v3.6 AutoReseed suppression (all active modes + Shutdown), 0-ULP pre-restart record roll, TakeOverRecord & v3.5 compat verified!\n");
    return true;
}
