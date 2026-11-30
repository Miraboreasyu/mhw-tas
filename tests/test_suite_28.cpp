// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 28
// ============================================================================
#include "test_common.h"

bool Test_AutoRecResetOnlyGuardAndWaitingControlQuestMatch() {
    // --- Part A: Pure helper unit tests ---
    {
        using Trigger = tas::TasEngine::AutoRecWatchdogTrigger;
        using WdIn    = tas::TasEngine::AutoRecWatchdogInput;

        // A1: In-quest BetterINQ ResetOnly ("回集会") MUST NEVER trigger AutoRec!
        WdIn inQuestReset{};
        inQuestReset.prevInQuest         = true;
        inQuestReset.inQuest             = true;
        inQuestReset.hasBiqStatus        = true;
        inQuestReset.biqStage            = 2U;
        inQuestReset.prevBiqRestartStage = 0;
        inQuestReset.biqRestartStage     = 1;
        EXPECT(tas::TasEngine::ShouldTriggerAutoRecWatchdog(inQuestReset) == Trigger::None,
               "Test 48(A1): In-quest BetterINQ ResetOnly must NOT trigger AutoRec!");

        // Even on the exact teardown transition tick (`prevInQuest=true -> inQuest=false`, stage=1):
        WdIn teardownEdge = inQuestReset;
        teardownEdge.inQuest  = false;
        teardownEdge.biqStage = 1U;
        EXPECT(tas::TasEngine::ShouldTriggerAutoRecWatchdog(teardownEdge) == Trigger::None,
               "Test 48(A1b): Teardown edge (prevInQuest=true) must NOT trigger BiqHubDepart!");

        // A2: Hub-origin BetterINQ depart (`!prevInQuest && !inQuest && stage==1 && 0->1`) DOES trigger!
        WdIn hubDepart{};
        hubDepart.prevInQuest         = false;
        hubDepart.inQuest             = false;
        hubDepart.hasBiqStatus        = true;
        hubDepart.biqStage            = 1U;
        hubDepart.prevBiqRestartStage = 0;
        hubDepart.biqRestartStage     = 1;
        EXPECT(tas::TasEngine::ShouldTriggerAutoRecWatchdog(hubDepart) == Trigger::BiqHubDepart,
               "Test 48(A2): Hub-origin BetterINQ depart must trigger BiqHubDepart!");

        // A3: Mid-quest suppressed vs post-leave incoming quest entry
        WdIn midSuppressed{};
        midSuppressed.prevInQuest              = false;
        midSuppressed.inQuest                  = true;
        midSuppressed.suppressedUntilNextQuest = true;
        EXPECT(tas::TasEngine::ShouldTriggerAutoRecWatchdog(midSuppressed) == Trigger::None,
               "Test 48(A3a): Suppressed mid-quest must NOT trigger QuestEnter!");
        midSuppressed.suppressedUntilNextQuest = false;
        EXPECT(tas::TasEngine::ShouldTriggerAutoRecWatchdog(midSuppressed) == Trigger::QuestEnter,
               "Test 48(A3b): Unsuppressed quest entry must trigger QuestEnter!");

        // A4: EvaluateWaitingControlQuestMatch pure cases
        using QAct = tas::TasEngine::WaitingControlQuestAction;
        using QIn  = tas::TasEngine::WaitingControlQuestInput;

        QIn recAdopt{};
        recAdopt.postAction        = tas::PostRestartAction::Record;
        recAdopt.inQuest           = true;
        recAdopt.inVillage         = false;
        recAdopt.sawRestartLeave   = true;
        recAdopt.preRestartInQuest = true;
        recAdopt.enteredQuestId    = 66844U;
        recAdopt.expectedQuestId   = 66845U;
        EXPECT(tas::TasEngine::EvaluateWaitingControlQuestMatch(recAdopt) == QAct::AdoptQuestId,
               "Test 48(A4a): Record Q66845 entering Q66844 must adopt Q66844!");

        QIn pauseAdopt = recAdopt;
        pauseAdopt.postAction = tas::PostRestartAction::Pause;
        EXPECT(tas::TasEngine::EvaluateWaitingControlQuestMatch(pauseAdopt) == QAct::AdoptQuestId,
               "Test 48(A4b): Pause Q66845 entering Q66844 must adopt Q66844!");

        QIn stillVillage = recAdopt;
        stillVillage.inVillage = true;
        EXPECT(tas::TasEngine::EvaluateWaitingControlQuestMatch(stillVillage) == QAct::Matched,
               "Test 48(A4c): Must not adopt while still inVillage!");

        QIn playTapeMatch = recAdopt;
        playTapeMatch.postAction  = tas::PostRestartAction::Play;
        playTapeMatch.tapeQuestId = 66844U;
        EXPECT(tas::TasEngine::EvaluateWaitingControlQuestMatch(playTapeMatch) == QAct::AdoptQuestId,
               "Test 48(A4d): Play entering Q66844 matching tapeMeta.questId=66844 must adopt!");

        QIn playMismatch = recAdopt;
        playMismatch.postAction        = tas::PostRestartAction::Play;
        playMismatch.tapeQuestId       = 66845U;
        playMismatch.mismatchGraceMs   = 1500ULL;
        playMismatch.mismatchElapsedMs = 0ULL;
        playMismatch.isSolidLoading    = true;
        EXPECT(tas::TasEngine::EvaluateWaitingControlQuestMatch(playMismatch) == QAct::Matched,
               "Test 48(A4e): Play mismatch during solid loading must wait (Matched)!");
        playMismatch.isSolidLoading = false;
        EXPECT(tas::TasEngine::EvaluateWaitingControlQuestMatch(playMismatch) == QAct::WaitMismatch,
               "Test 48(A4f): Play mismatch under grace must return WaitMismatch!");
        playMismatch.mismatchElapsedMs = 1500ULL;
        EXPECT(tas::TasEngine::EvaluateWaitingControlQuestMatch(playMismatch) == QAct::AbortMismatch,
               "Test 48(A4g): Play mismatch at/past grace must return AbortMismatch!");
    }

    // --- Part B: Full live-hooked TasEngine integration tests ---
    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 48: VirtualAlloc reserve failed");
    if (!fakeExe) return false;
    struct VMemGuard48 { void* p; ~VMemGuard48() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } vm48{ fakeExe };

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
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 48: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
            auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
            tail[0] = 0xFFU; tail[1] = 0x25U; std::memset(tail + 2U, 0, 4U);
            const std::uint64_t bodyAddr = reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15);
            std::memcpy(tail + 6U, &bodyAddr, 8U);
        } else {
            std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
        }
        ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 32U);
    }
    const std::uintptr_t rvas[] = {
        tas::addr::kRvaSMhMainPtr, tas::addr::kRvaSMhPadPtr, tas::addr::kRvaSPlayerPtr,
        tas::addr::kRvaSQuestPtr, tas::addr::kRvaSMhAreaPtr
    };
    for (std::uintptr_t rva : rvas) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>((exeBase + rva) & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 48: commit singleton failed");
    }

    alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePlayer(0x16000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSMhArea(0x10000U, 0U);

    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto sMhAreaPtr = reinterpret_cast<std::uintptr_t>(fakeSMhArea.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr) = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)  = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr) = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)  = sQuestPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhAreaPtr) = sMhAreaPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)           = camSysPtr;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)       = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)           = 15U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum)    = 15U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                    = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                                 = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)            = camUnitPtr;
    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffUnitAliveFlags)              = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)                  = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag)        = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)       = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)      = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)          = plPtr;

    auto setIsVillage = [&](bool v) {
        *reinterpret_cast<std::uint8_t*>(sMhAreaPtr + mhw1523::kOffAreaIsVillage) = v ? 1U : 0U;
    };
    auto setQuestMem = [&](std::uint32_t state, std::uint32_t qid) {
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)    = state;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestId)       = qid;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestCategory) = (state == tas::addr::kQuestStateActive) ? 2U : 0U;
    };

    const std::string rootDir = "build\\test_tas_engine_tmp";
    const std::string tasDir  = rootDir + "\\tas";
    const std::string autoDir = tasDir + "\\auto";
    ::CreateDirectoryA(rootDir.c_str(), nullptr);
    ::CreateDirectoryA(tasDir.c_str(), nullptr);
    ::CreateDirectoryA(autoDir.c_str(), nullptr);
    DeleteAllFilesInDir47(autoDir);
    const std::string recQ44Path = tasDir + "\\t48_rec_q44.mtas";
    const std::string recQ44Fp   = tasDir + "\\t48_rec_q44.fp.bin";
    const std::string play45Path = tasDir + "\\t48_play_q45.mtas";
    const std::string play44Path = tasDir + "\\t48_play_q44.mtas";
    const std::string rngFbPath  = tasDir + "\\t48_rng_fb.mtas";
    const std::string rngFbFp    = tasDir + "\\t48_rng_fb.fp.bin";
    ::DeleteFileA((tasDir + "\\mhw_tas.ini").c_str());
    ::DeleteFileA(recQ44Path.c_str()); ::DeleteFileA(recQ44Fp.c_str());
    ::DeleteFileA(play45Path.c_str()); ::DeleteFileA(play44Path.c_str());
    ::DeleteFileA(rngFbPath.c_str());  ::DeleteFileA(rngFbFp.c_str());

    struct Cleanup48 {
        std::string autoDir, tasDir, p1, p2, p3, p4, p5, p6;
        ~Cleanup48() {
            DeleteAllFilesInDir47(autoDir);
            ::DeleteFileA((tasDir + "\\mhw_tas.ini").c_str());
            ::DeleteFileA(p1.c_str()); ::DeleteFileA(p2.c_str());
            ::DeleteFileA(p3.c_str()); ::DeleteFileA(p4.c_str());
            ::DeleteFileA(p5.c_str()); ::DeleteFileA(p6.c_str());
        }
    } cl48{ autoDir, tasDir, recQ44Path, recQ44Fp, play45Path, play44Path, rngFbPath, rngFbFp };

    g_mockAr46 = MockAutoReseed46{};
    g_mockAr46.autoReseedEnabled = false;
    g_mockAr46.liveSeed          = 0x123456789ABCDEF0ULL;
    g_mockAr46.nextGenSeed       = 0xBEEF000000000001ULL;
    g_mockAr46.biqStage          = 2U; // Start in quest Q66844!
    g_fakeRngMode                = kMhwRngModeObserveOnly;
    g_mockSvc30                  = MockThkCritState30{};
    g_mockSvc30.thkPreset.clear();
    g_mockSvc30.critMode         = "vanilla";
    g_mockSvc30.critRate         = "auto";

    BetterINQ_ApiV1 biqApi{};
    biqApi.structSize       = sizeof(BetterINQ_ApiV1);
    biqApi.version          = BETTERINQ_API_VERSION_1;
    biqApi.Release          = &MockBiq_Release;
    biqApi.GetStatus        = &MockBiq46_GetStatus;
    biqApi.RequestRestart   = &MockBiq46_RequestRestart;
    biqApi.GetCommandStatus = &MockBiq_GetCommandStatus;

    {
        std::lock_guard<std::mutex> lk(g_t48Mx);
        g_t48Logs.clear();
        g_t48Chats.clear();
    }
    MhwRngHostApi host{};
    host.apiVersion                 = kMhwRngApiVersion;
    host.structSize                 = sizeof(MhwRngHostApi);
    host.exeBase                    = exeBase;
    host.exeEnd                     = exeEnd;
    host.GetSubPluginDir            = &Fake_GetSubPluginDir;
    host.Log                        = &CaptureLog48;
    host.ChatPrint                  = &Fake_ChatPrint;
    host.ChatPrintf                 = &Fake_ChatPrintf;
    host.ChatPrintAsync             = &Fake_ChatPrintAsync;
    host.ChatPrintfAsync            = &CaptureChatPrintfAsync48;
    host.SetEngineMode              = &Fake_SetEngineMode;
    host.GetEngineMode              = &Fake_GetEngineMode;
    host.SetMasterSeed              = &Fake46_SetMasterSeed;
    host.GetMasterSeed              = &Fake46_GetMasterSeed;
    host.ResetEpoch                 = &Fake45_ResetEpoch;
    host.ExecuteCommand             = &Fake_ExecuteCommand;
    host.AcquireService             = &Fake_AcquireService30;
    host.ReleaseService             = &Fake_ReleaseService30;
    host.GenerateRandomSeed         = &Fake46_GenerateRandomSeed;
    host.SetAutoReseedOnQuest       = &Fake46_SetAutoReseedOnQuest;
    host.IsAutoReseedOnQuestEnabled = &Fake46_IsAutoReseedOnQuestEnabled;
    host.SetAutoReseedSuppressed    = &Fake46_SetAutoReseedSuppressed;
    host.IsAutoReseedSuppressed     = &Fake46_IsAutoReseedSuppressed;

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmd  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&host, 48U), "Test 48: Init failed");
    eng.AttachCustomBetterInqForTest(biqApi, 480ULL);
    eng.SetExtBiqHubIdleMsForTest(0ULL);
    eng.SetQuestMismatchGraceMsForTest(60ULL);
    EXPECT(eng.SetSweetspotMode("vanilla"), "Test 48: set sweetspot vanilla");

    // B1: Exact Bug #2 live scenario — AutoRec ON in quest Q66844, user clicks Stop, then hits BetterINQ ResetOnly ("回集会")!
    //     MUST stay IDLE, MUST NOT slam sMain+0xCC (15->1), MUST NOT touch mhw_rng / MasterSeed / suppression!
    setIsVillage(false);
    setQuestMem(tas::addr::kQuestStateActive, 66844U);
    EXPECT(eng.SetAutoRec(true), "Test 48(B1): SetAutoRec(true) failed");
    callMain(mhMainPtr);
    EXPECT(eng.GetAutoRecEnabled() && !eng.IsAutoRecActive() &&
           eng.GetStatusSnapshot().mode == tas::EngineMode::Idle,
           "Test 48(B1): Mid-quest AutoRec arm must stay IDLE");

    // Simulate BetterINQ ResetOnly ("回集会") hotkey while IDLE in quest Q66844:
    g_mockAr46.biqRestartStage = 1;
    callMain(mhMainPtr); // Tick 1: restartStage 0->1 while inQuest=1!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           !eng.IsAutoRecActive() &&
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 15U &&
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 15U &&
           g_fakeRngMode == kMhwRngModeObserveOnly &&
           g_mockAr46.genCalls == 0U &&
           !g_mockAr46.suppressed &&
           g_mockAr46.liveSeed == 0x123456789ABCDEF0ULL,
           "Test 48(B1): In-quest ResetOnly hijacked AutoRec / mutated mThreadNum or RNG! (mode=%u thr=%u rng=%u gen=%u sup=%d)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode),
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum),
           g_fakeRngMode, g_mockAr46.genCalls, g_mockAr46.suppressed ? 1 : 0);

    // Quest tears down -> returns to Hub Village (`inQuest=0, isVillage=1, stage=1, restartStage=0`):
    g_mockAr46.biqLoading = 1U;
    setQuestMem(tas::addr::kQuestStateHub, 0U);
    callMain(mhMainPtr);
    g_mockAr46.biqLoading      = 0U;
    g_mockAr46.biqStage        = 1U;
    g_mockAr46.biqRestartStage = 0;
    setIsVillage(true);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           !eng.IsAutoRecActive() &&
           eng.GetAutoRecEnabled() &&
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 15U &&
           g_fakeRngMode == kMhwRngModeObserveOnly &&
           g_mockAr46.genCalls == 0U && !g_mockAr46.suppressed,
           "Test 48(B1): Returning to Hub after ResetOnly must remain 100%% passive IDLE!");

    // B2: Hub-origin BetterINQ Depart (`!inQuest && stage==1 && restartStage 0->1`) DOES trigger AutoRec!
    g_mockAr46.biqRestartStage = 1;
    callMain(mhMainPtr); // Hub-origin BiqHubDepart -> rolls seed & WaitingLeave!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting &&
           eng.IsAutoRecActive() &&
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 1U &&
           g_fakeRngMode == kMhwRngModeTakeover &&
           g_mockAr46.genCalls == 1U &&
           g_mockAr46.liveSeed == 0xBEEF000000000001ULL,
           "Test 48(B2): Hub-origin BetterINQ depart must engage AutoRec + ST + fresh seed! (mode=%u act=%d gen=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), eng.IsAutoRecActive() ? 1 : 0, g_mockAr46.genCalls);

    // Complete Hub depart -> Camp Q66844 F0 -> active AutoRec!
    g_mockAr46.biqLoading = 1U;
    g_mockAr46.biqStage   = 2U;
    setIsVillage(false);
    callMain(mhMainPtr); // WaitingLeave -> WaitingControl
    g_mockAr46.biqLoading      = 0U;
    g_mockAr46.biqRestartStage = 0;
    setQuestMem(tas::addr::kQuestStateActive, 66844U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // F0 latched!
    callMain(mhMainPtr); // F1
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording && eng.IsAutoRecActive(),
           "Test 48(B2): Hub BetterINQ depart failed to latch AutoRec Recording @ F0!");

    // B3: ResetOnly returning to Village during active AutoRec -> WaitingControl exits cleanly to IDLE + restores overrides!
    //     Even with `biqStage = 0` (testing native `inVillage` detection independently of BetterINQ stage!)
    g_mockAr46.biqRestartStage = 1;
    callMain(mhMainPtr); // External reset during AutoRec -> saves _reset_, WaitingLeave
    g_mockAr46.biqLoading = 1U;
    setQuestMem(tas::addr::kQuestStateHub, 0U);
    callMain(mhMainPtr); // WaitingLeave -> WaitingControl
    g_mockAr46.biqLoading      = 0U;
    g_mockAr46.biqStage        = 0U; // Intentionally NOT 1 to prove `inVillage` alone catches Hub return!
    g_mockAr46.biqRestartStage = 0;
    setIsVillage(true);
    callMain(mhMainPtr); // Starts Hub idle timer
    callMain(mhMainPtr); // extBiqHubIdleMs_=0 -> exits WaitingControl cleanly to IDLE!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           !eng.IsAutoRecActive() &&
           eng.GetAutoRecEnabled() &&
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 15U &&
           g_fakeRngMode == kMhwRngModeObserveOnly &&
           !g_mockAr46.suppressed &&
           g_mockAr46.liveSeed == 0x123456789ABCDEF0ULL,
           "Test 48(B3): ResetOnly landing in Village must exit WaitingControl cleanly to IDLE & restore overrides! (mode=%u thr=%u rng=%u seed=0x%llX)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode),
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum),
           g_fakeRngMode, static_cast<unsigned long long>(g_mockAr46.liveSeed));

    EXPECT(eng.SetAutoRec(false), "Test 48: disable AutoRec for B4-B6");
    callMain(mhMainPtr);

    // B4: Exact Bug #1 live scenario — `Rec -r Q66845` when BetterINQ enters `Q66844` -> adopts Q66844 & latches F0!
    g_mockAr46.biqStage = 1U;
    setIsVillage(true);
    setQuestMem(tas::addr::kQuestStateHub, 0U);
    EXPECT(eng.StartRecord("t48_rec_q44", /*viaRestart=*/true, 66845U), "Test 48(B4): StartRecord -r Q66845 failed");
    callMain(mhMainPtr); // IssueRequest -> RequestRestart(66845) -> WaitingLeave
    g_mockAr46.biqLoading = 1U;
    g_mockAr46.biqStage   = 2U;
    setIsVillage(false);
    callMain(mhMainPtr); // WaitingLeave -> WaitingControl
    // BetterINQ actually loaded Q66844 (e.g. [Set.7] Quest=66844)!
    g_mockAr46.biqLoading      = 0U;
    g_mockAr46.biqRestartStage = 0;
    setQuestMem(tas::addr::kQuestStateActive, 66844U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // MUST adopt Q66844 & latch F0 Recording immediately (NO deadlock!)
    callMain(mhMainPtr); // F1
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording,
           "Test 48(B4): Rec -r Q66845 entering Q66844 deadlocked instead of adopting Q66844! (mode=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));
    EXPECT(eng.Stop(), "Test 48(B4): Stop failed");
    callMain(mhMainPtr);
    {
        tas::PagedFrameBuffer fb; tas::TasTapeMeta m{}; std::vector<tas::TasTapeMarker> mks; std::string err;
        EXPECT(tas::LoadTapeMtas(recQ44Path.c_str(), fb, m, mks, &err) && m.questId == 66844U && fb.size() >= 1U,
               "Test 48(B4): Saved tape did not record adopted questId=66844 (got qid=%u frames=%u err='%s')",
               m.questId, fb.size(), err.c_str());
    }

    // B5: `Play -r Q66845` entering mismatched `Q66844` (tape is Q66845) -> aborts cleanly to IDLE after grace!
    //     AND `Play -r Q66845` when tape IS Q66844 entering Q66844 -> adopts Q66844 & plays cleanly!
    {
        tas::PagedFrameBuffer fb;
        tas::TasFrame f{}; f.flags = tas::kTasFrameFlagHasPad0; f.pad[0].on = tas::kPadBitA;
        EXPECT(fb.pushBack(f) && fb.pushBack(f), "Test 48(B5): pushBack");
        std::vector<tas::TasTapeMarker> mks; std::string err;
        tas::TasTapeMeta m45{}; m45.questId = 66845U; m45.totalFrames = 2U; m45.f0Anchor = "ctrl";
        EXPECT(tas::SaveTapeMtas(play45Path.c_str(), fb, m45, mks, &err), "Test 48(B5): save play45");
        tas::TasTapeMeta m44{}; m44.questId = 66844U; m44.totalFrames = 2U; m44.f0Anchor = "ctrl";
        EXPECT(tas::SaveTapeMtas(play44Path.c_str(), fb, m44, mks, &err), "Test 48(B5): save play44");
    }
    g_mockAr46.biqStage = 1U;
    setIsVillage(true);
    setQuestMem(tas::addr::kQuestStateHub, 0U);
    EXPECT(eng.StartPlay("t48_play_q45", /*viaRestart=*/true, 66845U), "Test 48(B5a): StartPlay -r failed");
    callMain(mhMainPtr); // IssueRequest -> WaitingLeave
    g_mockAr46.biqLoading = 1U; g_mockAr46.biqStage = 2U; setIsVillage(false);
    callMain(mhMainPtr); // WaitingControl
    g_mockAr46.biqLoading = 0U; g_mockAr46.biqRestartStage = 0;
    setQuestMem(tas::addr::kQuestStateActive, 66844U); // Mismatch: tape=66845, req=66845, entered=66844!
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Starts 60ms mismatch grace timer -> still Restarting
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 48(B5a): Should wait grace before aborting mismatch");
    ::Sleep(80U);
    callMain(mhMainPtr); // Past grace -> ABORTED_QUEST_MISMATCH -> IDLE & restored overrides!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 15U &&
           g_fakeRngMode == kMhwRngModeObserveOnly && !g_mockAr46.suppressed,
           "Test 48(B5a): Play -r Q66845 entering Q66844 must abort cleanly to IDLE! (mode=%u thr=%u rng=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode),
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum), g_fakeRngMode);

    // B5b: Tape IS Q66844, Studio passed default Q66845, BetterINQ enters Q66844 -> adopts Q66844 & Plays!
    g_mockAr46.biqStage = 1U; setIsVillage(true); setQuestMem(tas::addr::kQuestStateHub, 0U);
    EXPECT(eng.StartPlay("t48_play_q44", /*viaRestart=*/true, 66845U), "Test 48(B5b): StartPlay -r failed");
    callMain(mhMainPtr);
    g_mockAr46.biqLoading = 1U; g_mockAr46.biqStage = 2U; setIsVillage(false);
    callMain(mhMainPtr);
    g_mockAr46.biqLoading = 0U; g_mockAr46.biqRestartStage = 0;
    setQuestMem(tas::addr::kQuestStateActive, 66844U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Adopts Q66844 (matches tape) -> Playing @ F0!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing,
           "Test 48(B5b): Play -r Q66845 with Q66844 tape entering Q66844 must adopt & play! (mode=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));
    EXPECT(eng.Stop(), "Test 48(B5b): Stop");
    callMain(mhMainPtr);

    // B6: `Rec -r` saves user RNG profile BEFORE `ApplyTapeRngFallbackBeforeRecordOnMainThread` and `Stop` restores it!
    {
        tas::PagedFrameBuffer fb; tas::TasFrame f{}; f.flags = tas::kTasFrameFlagHasPad0; fb.pushBack(f);
        tas::TasTapeMeta mf{};
        mf.questId          = 66845U;
        mf.f0Anchor         = "ctrl";
        mf.rngThkPreset     = "fatalis_p1_rv0_sequence";
        mf.rngThkPresetBody = "name = fatalis_p1_rv0_sequence\n";
        mf.rngCritMode      = "random";
        mf.rngCritRate      = "100";
        mf.rngSweetspotMode = "always";
        std::vector<tas::TasTapeMarker> mks; std::string err;
        EXPECT(tas::SaveTapeMtas(rngFbPath.c_str(), fb, mf, mks, &err), "Test 48(B6): save rngFbPath");
    }
    g_mockAr46.liveSeed  = 0x123456789ABCDEF0ULL;
    g_mockSvc30.thkPreset.clear();
    g_mockSvc30.critMode = "vanilla";
    g_mockSvc30.critRate = "auto";
    EXPECT(eng.SetSweetspotMode("vanilla"), "Test 48(B6): reset sweetspot vanilla");

    g_mockAr46.biqStage = 1U; setIsVillage(true); setQuestMem(tas::addr::kQuestStateHub, 0U);
    EXPECT(eng.StartRecord("t48_rng_fb", /*viaRestart=*/true, 66845U), "Test 48(B6): StartRecord -r failed");
    callMain(mhMainPtr); // Applies fallback [rng] AFTER saving user's vanilla profile!
    {
        std::string swDuring; tas::SweetspotStats stDuring{};
        eng.GetSweetspotSnapshot(swDuring, stDuring);
        EXPECT(g_mockSvc30.thkPreset == "fatalis_p1_rv0_sequence" &&
               g_mockSvc30.critMode == "random" &&
               swDuring == "always",
               "Test 48(B6): Fallback [rng] should be active during Rec -r (thk='%s' crit='%s' sw='%s')",
               g_mockSvc30.thkPreset.c_str(), g_mockSvc30.critMode.c_str(), swDuring.c_str());
    }
    EXPECT(eng.Stop(), "Test 48(B6): Stop failed");
    callMain(mhMainPtr); // MUST restore user's original vanilla profile & MasterSeed!
    {
        std::string swAfter; tas::SweetspotStats stAfter{};
        eng.GetSweetspotSnapshot(swAfter, stAfter);
        EXPECT(g_mockSvc30.thkPreset.empty() &&
               g_mockSvc30.critMode == "vanilla" &&
               swAfter == "vanilla" &&
               g_mockAr46.liveSeed == 0x123456789ABCDEF0ULL,
               "Test 48(B6): Stop after Rec -r did not restore user RNG profile (thk='%s' crit='%s' sw='%s' seed=0x%llX)",
               g_mockSvc30.thkPreset.c_str(), g_mockSvc30.critMode.c_str(), swAfter.c_str(),
               static_cast<unsigned long long>(g_mockAr46.liveSeed));
    }

    // B7 (#104): Manual recording overrides AutoRec notice (fixed seed vs auto-reseed vs AutoRec OFF)
    //            + Hub-origin BiqHubDepart WaitingLeave 2500ms stall limit!
    {
        EXPECT(tas::TasEngine::ComputeWaitingLeaveStallLimitMs(/*restartExternalBiq=*/true,
                                                               /*preRestartInQuest=*/false,
                                                               /*sawRestartActive=*/true) == 2500ULL &&
               tas::TasEngine::ComputeWaitingLeaveStallLimitMs(true, true, true) == 1000ULL &&
               tas::TasEngine::ComputeWaitingLeaveStallLimitMs(false, false, true) == 1000ULL &&
               tas::TasEngine::ComputeWaitingLeaveStallLimitMs(false, false, false) == 2500ULL,
               "Test 48(B7): ComputeWaitingLeaveStallLimitMs mismatch!");

        auto vecContains = [](const std::vector<std::string>& v, const char* needle) -> bool {
            std::lock_guard<std::mutex> lk(g_t48Mx);
            for (const auto& s : v) {
                if (s.find(needle) != std::string::npos) return true;
            }
            return false;
        };
        auto clearCaptures = []() {
            std::lock_guard<std::mutex> lk(g_t48Mx);
            g_t48Logs.clear();
            g_t48Chats.clear();
        };

        // B7a: AutoRec ON + autoReseed=false (fixed 0x3039) + manual `Rec -r ala_random_run` -> Log + Chat notice!
        g_mockAr46.autoReseedEnabled = false;
        g_mockAr46.liveSeed          = 0x3039ULL;
        g_mockAr46.biqStage          = 1U;
        g_mockAr46.biqRestartStage   = 0;
        setIsVillage(true);
        setQuestMem(tas::addr::kQuestStateHub, 0U);
        EXPECT(eng.SetAutoRec(true), "Test 48(B7a): enable AutoRec");
        callMain(mhMainPtr);
        clearCaptures();
        EXPECT(eng.StartRecord("ala_random_run", /*viaRestart=*/true, 66844U), "Test 48(B7a): Rec -r failed");
        callMain(mhMainPtr);
        EXPECT(vecContains(g_t48Logs, "Manual recording 'ala_random_run' overrides AutoRec") &&
               vecContains(g_t48Logs, "NOT tas\\auto\\; seed=fixed 0x3039") &&
               vecContains(g_t48Chats, "Manual recording 'ala_random_run' overrides AutoRec") &&
               vecContains(g_t48Chats, "seed=fixed 0x3039"),
               "Test 48(B7a): Missing Manual-overrides-AutoRec notice with fixed 0x3039!");
        EXPECT(eng.Stop(), "Test 48(B7a): Stop");
        callMain(mhMainPtr);

        // B7b: AutoRec ON + autoReseed=true + direct `StartRecord` -> Log + Chat notice with `seed=auto-reseed`!
        g_mockAr46.autoReseedEnabled = true;
        clearCaptures();
        EXPECT(eng.StartRecord("ala_auto_reseed", /*viaRestart=*/false), "Test 48(B7b): direct StartRecord failed");
        callMain(mhMainPtr);
        EXPECT(vecContains(g_t48Logs, "Manual recording 'ala_auto_reseed' overrides AutoRec") &&
               vecContains(g_t48Logs, "seed=auto-reseed") &&
               vecContains(g_t48Chats, "Manual recording 'ala_auto_reseed' overrides AutoRec") &&
               vecContains(g_t48Chats, "seed=auto-reseed"),
               "Test 48(B7b): Missing Manual-overrides-AutoRec notice with auto-reseed!");
        EXPECT(eng.Stop(), "Test 48(B7b): Stop");
        callMain(mhMainPtr);

        // B7c: Live BiqHubDepart AutoRec survives transient `restartStage=0` gap in WaitingLeave (>100ms, <2500ms)!
        g_mockAr46.biqStage        = 1U;
        g_mockAr46.biqRestartStage = 0;
        g_mockAr46.biqLoading      = 0U;
        callMain(mhMainPtr); // sync prevBiq = 0
        g_mockAr46.biqRestartStage = 1;
        callMain(mhMainPtr); // Hub-origin BiqHubDepart -> WaitingLeave
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && eng.IsAutoRecActive(),
               "Test 48(B7c): BiqHubDepart did not enter Restarting");
        g_mockAr46.biqRestartStage = 0; // BetterINQ cleared stage=0 before loading begins
        callMain(mhMainPtr);            // starts stall timer
        ::Sleep(120U);
        callMain(mhMainPtr);            // must stay Restarting (well under 2500ms stall limit!)
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && eng.IsAutoRecActive(),
               "Test 48(B7c): Hub-origin BiqHubDepart prematurely cancelled in WaitingLeave!");
        EXPECT(eng.Stop(), "Test 48(B7c): Stop");
        callMain(mhMainPtr);

        // B7d: AutoRec OFF -> NO override warning emitted on manual StartRecord!
        EXPECT(eng.SetAutoRec(false), "Test 48(B7d): disable AutoRec");
        callMain(mhMainPtr);
        clearCaptures();
        EXPECT(eng.StartRecord("ala_manual_only", /*viaRestart=*/false), "Test 48(B7d): StartRecord");
        callMain(mhMainPtr);
        EXPECT(!vecContains(g_t48Logs, "overrides AutoRec") &&
               !vecContains(g_t48Chats, "overrides AutoRec"),
               "Test 48(B7d): AutoRec OFF must NOT emit overrides AutoRec warning!");
        EXPECT(eng.Stop(), "Test 48(B7d): Stop");
        callMain(mhMainPtr);
        ::DeleteFileA((tasDir + "\\ala_random_run.mtas").c_str());
        ::DeleteFileA((tasDir + "\\ala_random_run.fp.bin").c_str());
        ::DeleteFileA((tasDir + "\\ala_auto_reseed.mtas").c_str());
        ::DeleteFileA((tasDir + "\\ala_auto_reseed.fp.bin").c_str());
        ::DeleteFileA((tasDir + "\\ala_manual_only.mtas").c_str());
        ::DeleteFileA((tasDir + "\\ala_manual_only.fp.bin").c_str());
    }

    eng.Shutdown();
    std::printf("[PASS] AutoRec ResetOnly guard, WaitingControl Village-return exit, QuestID adoption/mismatch abort, Rec -r RNG restore, manual-override notice & Hub-depart 2500ms stall verified!\n");
    return true;
}
