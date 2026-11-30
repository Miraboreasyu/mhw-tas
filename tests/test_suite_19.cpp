// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 19
// ============================================================================
#include "test_common.h"

// ---- Test 38: External Better-IN-Q Restart During Recording / PAUSED [REC] Auto-Restarts Recording @ F0 ----

bool Test_ExternalBetterInqRestartRestartsRecording() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 38: VirtualAlloc reserve failed");

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeImageSize;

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
               "Test 38: commit hook page %zu failed", i);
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

    const std::uint32_t sPages[] = { 0x0500C000U, 0x0500E000U, 0x05013000U, 0x05123000U, 0x051C4000U, 0x051C5000U };
    for (std::uint32_t pg : sPages) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 38: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> mhMainBuf(0xB1000U, 0U), camSysBuf(0x1000U, 0U), camUnitBuf(0x2000U, 0U),
                              sPlBuf(0xB000U, 0U), plBuf(0x15000U, 0U), sQuestBuf(0x2B000U, 0U),
                              cmdCtrlBuf(0x1000U, 0U), padBuf(0x2000U, 0U);
    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(mhMainBuf.data());
    const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(camSysBuf.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(camUnitBuf.data());
    const auto sPlPtr     = reinterpret_cast<std::uintptr_t>(sPlBuf.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(plBuf.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(sQuestBuf.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(cmdCtrlBuf.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(padBuf.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr) = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)  = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr) = sPlPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)  = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)   = plPtr;

    auto setInQuest = [&]() {
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;
        g_mockBiq37.status.stage        = 2U;
        g_mockBiq37.status.loading      = 0U;
        g_mockBiq37.status.restartStage = 0;
    };

    g_mockBiq37 = MockBiqLoadoutState{};
    g_mockBiq37.status.ready           = 1U;
    g_mockBiq37.status.enabled         = 1U;
    g_mockBiq37.status.characterLinked = 1U;
    g_mockBiq37.status.startupReady    = 1U;
    g_mockBiq37.status.activeSet       = 15;
    g_mockBiq37.status.questId         = 66845;
    g_mockBiq37.status.food            = 1;
    {
        BetterINQ_SetInfo s{};
        s.structSize = sizeof(s);
        s.id         = 15;
        s.equip      = 178;
        s.itemStore  = 23;
        s.food       = 1;
        std::snprintf(s.nameUtf8, sizeof(s.nameUtf8), "p1_set");
        g_mockBiq37.sets.push_back(s);
    }
    setInQuest();

    BetterINQ_ApiV1 api38{};
    api38.structSize       = sizeof(api38);
    api38.version          = BETTERINQ_API_VERSION_1;
    api38.Release          = &MockBiq37_Release;
    api38.GetStatus        = &MockBiq37_GetStatus;
    api38.ListSets         = &MockBiq37_ListSets;
    api38.ListFoods        = &MockBiq37_ListFoods;
    api38.RequestResetOnly = &MockBiq37_RequestResetOnly;
    api38.RequestQueueSet  = &MockBiq37_RequestQueueSet;
    api38.RequestRestart   = &MockBiq37_RequestRestart;
    api38.GetCommandStatus = &MockBiq37_GetCommandStatus;

    MhwRngHostApi fakeHost{};
    fakeHost.apiVersion      = kMhwRngApiVersion;
    fakeHost.structSize      = sizeof(MhwRngHostApi);
    fakeHost.exeBase         = exeBase;
    fakeHost.exeEnd          = exeEnd;
    fakeHost.GetSubPluginDir = &Fake_GetSubPluginDir;
    fakeHost.Log             = &Fake_Log;
    fakeHost.ChatPrint       = &Fake_ChatPrint;
    fakeHost.ChatPrintf      = &Fake_ChatPrintf;
    fakeHost.ChatPrintAsync  = &Fake_ChatPrintAsync;
    fakeHost.ChatPrintfAsync = &Fake_ChatPrintfAsync;
    fakeHost.SetEngineMode   = &Fake_SetEngineMode;
    fakeHost.GetEngineMode   = &Fake_GetEngineMode;
    fakeHost.ResetEpoch      = &Fake_ResetEpoch;
    fakeHost.GetMasterSeed   = &Fake_GetMasterSeed;
    fakeHost.ExecuteCommand  = &Fake_ExecuteCommand;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 38: Init failed");
    eng.AttachCustomBetterInqForTest(api38, 38ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmd  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);
    const auto callPad  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);

    // Seed an existing saved 5-frame tape on disk (`ut38_ext.mtas`) to verify external reset does NOT clobber it!
    tas::TasFrame five[5]{};
    for (int i = 0; i < 5; ++i) {
        five[i].pad[0].on = tas::kPadBitY;
        five[i].pad[1].on = tas::kPadBitY;
        five[i].flags     = static_cast<std::uint8_t>(tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1);
    }
    EXPECT(eng.EditSetFramesRange(0U, five, 5U), "Test 38: seed frames failed");
    EXPECT(eng.SaveTape("ut38_ext"), "Test 38: initial SaveTape failed");
    callMain(mhMainPtr);
    const std::string tapePath = eng.GetTasDirectory() + "\\ut38_ext.mtas";

    // --- Scenario A: Live Recording + External Better-IN-Q QuickReset hotkey ---
    EXPECT(eng.StartRecord("ut38_ext", false), "Test 38(A): StartRecord failed");
    callMain(mhMainPtr); // F0
    callMain(mhMainPtr); // F1
    callMain(mhMainPtr); // F2 (3 frames recorded)
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording && eng.GetStatusSnapshot().totalFrames >= 2U,
           "Test 38(A): expected active Recording");

    // User presses Better-IN-Q's own QuickReset hotkey in-game (`restartStage = 1`)!
    g_mockBiq37.restartCount = 0U;
    g_mockBiq37.status.restartStage = 1;
    callMain(mhMainPtr); // Detects rising edge -> Restarting (WaitingLeave), ZERO RequestRestart calls!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && g_mockBiq37.restartCount == 0U,
           "Test 38(A): External BetterINQ restart did not enter Restarting without duplicate RequestRestart (mode=%u reqs=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), g_mockBiq37.restartCount);

    // Verify previously saved disk tape (5F) was NOT overwritten by the aborted 2-frame attempt!
    {
        tas::TasTapeMeta diskMeta{};
        std::vector<tas::TasTapeMarker> diskMks;
        EXPECT(tas::LoadTapeMtasHeaderOnly(tapePath.c_str(), diskMeta, diskMks) && diskMeta.totalFrames == 5U,
               "Test 38(A): External BetterINQ restart clobbered disk tape (frames=%u)!", diskMeta.totalFrames);
    }

    // Quest unloads -> loading -> reloads Q66845; pre-F0 pad input MUST be blocked!
    g_mockBiq37.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
    callMain(mhMainPtr); // WaitingLeave -> WaitingControl
    *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn) = tas::kPadBitB;
    callPad(padPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn) == 0U,
           "Test 38(A): Pre-F0 pad input was NOT blocked during external BetterINQ restart!");

    setInQuest();
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Latches Frame-0 -> fresh Recording @ F0!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording &&
           eng.GetStatusSnapshot().curFrame == 0U &&
           eng.GetStatusSnapshot().totalFrames == 0U &&
           eng.GetStatusSnapshot().tapeBiqSetId == 15 &&
           eng.GetStatusSnapshot().tapeBiqEquip == 178,
           "Test 38(A): External BetterINQ restart did not cleanly restart Recording @ F0 (mode=%u cur=%u tot=%u set=%d)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode),
           eng.GetStatusSnapshot().curFrame, eng.GetStatusSnapshot().totalFrames,
           eng.GetStatusSnapshot().tapeBiqSetId);

    // --- Scenario B: PAUSED [REC] + External Better-IN-Q QuickReset -> unfreezes & restarts Recording @ F0 ---
    callMain(mhMainPtr); // Commit F0
    EXPECT(eng.Pause(), "Test 38(B): Pause failed");
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused, "Test 38(B): expected PAUSED [REC]");

    g_mockBiq37.status.restartStage = 1;
    callMain(mhMainPtr); // Unfreezes sMain & enters Restarting!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting &&
           !eng.GetStatusSnapshot().paused &&
           *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPauseNextFrame) == 0U,
           "Test 38(B): External BetterINQ restart in PAUSED [REC] failed to unfreeze & enter Restarting");

    g_mockBiq37.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
    callMain(mhMainPtr);
    setInQuest();
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Fresh Recording @ F0!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording && eng.GetStatusSnapshot().totalFrames == 0U,
           "Test 38(B): Failed to latch fresh Recording @ F0 from PAUSED [REC]");

    // --- Scenario C: Transient stage=1/restartStage=0 gap during QuickRestart MUST NOT abort;
    //     sustained Hub idle (>= settle window) on Reset-Only cleanly stops to Idle! ---
    eng.SetExtBiqHubIdleMsForTest(80ULL);

    // C1: Transient ~80ms gap right after BetterINQ Stage 4 Depart (`stage=1, restartStage=0, !loading`) -> quest loads!
    g_mockBiq37.status.restartStage = 1;
    callMain(mhMainPtr); // -> Restarting (WaitingLeave)
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
    g_mockBiq37.status.loading = 0U;
    callMain(mhMainPtr); // leaveEv/!inQuest -> WaitingControl
    // Transient Hub depart gap (identical to live 17:23:58.216 trace!): MUST stay Restarting!
    g_mockBiq37.status.stage        = 1U;
    g_mockBiq37.status.restartStage = 0;
    g_mockBiq37.status.loading      = 0U;
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 38(C1): Transient BetterINQ Stage-4 Hub gap falsely aborted QuickRestart re-record (mode=%u)!",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));
    // Quest loading begins -> resets Hub idle timer -> enters quest & latches fresh Recording @ F0!
    g_mockBiq37.status.loading = 1U;
    callMain(mhMainPtr);
    setInQuest();
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording && eng.GetStatusSnapshot().totalFrames == 0U,
           "Test 38(C1): Failed to complete QuickRestart re-record after transient Hub gap (mode=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));

    // C2: Genuine Reset-Only to Hub -> discards the reset-contaminated in-flight tick (eliminates tail HASH_ONLY_SUBTLE),
    //     then after sustained Hub idle >= 80ms AUTO-SAVES clean recorded frames (.mtas + .fp.bin) & stops to Idle!
    // Record 3 ticks after C1 latched F0 (commits clean F0, F1, F2 and starts F3).
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestTimeLimitMin)    = 30U;
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestTotalLimitTicks)  = 108000;
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestRemainTicks)      = 107900;
    callMain(mhMainPtr); // Commit clean F0, start F1
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestRemainTicks)      = 107899;
    callMain(mhMainPtr); // Commit clean F1, start F2
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestRemainTicks)      = 107898;
    callMain(mhMainPtr); // Commit clean F2, start F3
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording && eng.GetStatusSnapshot().totalFrames == 3U,
           "Test 38(C2): Expected 3 committed frames before Reset-Only tick (got %u)", eng.GetStatusSnapshot().totalFrames);

    // Simulate Better-IN-Q reset-to-Hub hotkey firing during F3 (mutating sQuest timer before OnMainUpdateTiming!)
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestRemainTicks) = 0;
    g_mockBiq37.status.restartStage = 1;
    callMain(mhMainPtr); // MUST discard contaminated in-flight F3 (keeping clean 3F) -> Restarting (WaitingLeave)!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && eng.GetStatusSnapshot().totalFrames == 3U,
           "Test 38(C2): Reset-contaminated F3 was not discarded (mode=%u frames=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), eng.GetStatusSnapshot().totalFrames);
    g_mockBiq37.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
    callMain(mhMainPtr); // -> WaitingControl (sawRestartLeave_ = true)
    g_mockBiq37.status.loading      = 0U;
    g_mockBiq37.status.stage        = 1U; // Returned to Gathering Hub!
    g_mockBiq37.status.restartStage = 0;
    callMain(mhMainPtr); // Starts Hub idle settle timer -> still Restarting
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 38(C2): Should wait for Hub idle settle before saving & returning to Idle");
    ::Sleep(100U);
    callMain(mhMainPtr); // Sustained Hub idle >= 80ms -> MUST save clean 3F (.mtas + .fp.bin) & exit cleanly to Idle!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle,
           "Test 38(C2): External BetterINQ Reset-Only to Hub did not cleanly return to Idle after settle (mode=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));
    {
        tas::PagedFrameBuffer savedBuf;
        tas::TasTapeMeta savedMeta{};
        std::vector<tas::TasTapeMarker> savedMks;
        std::vector<tas::TasDesyncFingerprint> savedFps;
        std::string err;
        EXPECT(tas::LoadTapeMtas(tapePath.c_str(), savedBuf, savedMeta, savedMks, &err) &&
               savedBuf.size() == 3U && savedMeta.f0Anchor == "ctrl",
               "Test 38(C2): Reset-Only to Hub did not auto-save clean 3F .mtas with f0_anchor='ctrl' (frames=%u anchor='%s' err='%s')",
               savedBuf.size(), savedMeta.f0Anchor.c_str(), err.c_str());
        const std::string fpPath = eng.GetTasDirectory() + "\\ut38_ext.fp.bin";
        EXPECT(tas::LoadFingerprintsBin(fpPath.c_str(), savedFps, &err) && savedFps.size() == 3U,
               "Test 38(C2): Reset-Only to Hub did not auto-save clean 3F .fp.bin (fps=%zu)", savedFps.size());
    }

    // C3: External Better-IN-Q Reset-Only on F0 (discards F0 -> 0 committed frames) -> stops cleanly WITHOUT clobbering disk!
    setInQuest();
    EXPECT(eng.StartRecord("ut38_ext", /*viaRestart=*/true), "Test 38(C3): StartRecord -r failed");
    callMain(mhMainPtr);
    g_mockBiq37.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
    callMain(mhMainPtr);
    setInQuest();
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Latches F0
    g_mockBiq37.status.restartStage = 1;
    callMain(mhMainPtr); // Discards in-flight F0 (0F clean) -> WaitingLeave
    g_mockBiq37.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
    callMain(mhMainPtr);
    g_mockBiq37.status.loading      = 0U;
    g_mockBiq37.status.stage        = 1U;
    g_mockBiq37.status.restartStage = 0;
    callMain(mhMainPtr);
    ::Sleep(100U);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle,
           "Test 38(C3): Expected Idle after Reset-Only");
    {
        tas::PagedFrameBuffer diskBuf;
        tas::TasTapeMeta diskMeta{};
        std::vector<tas::TasTapeMarker> diskMks;
        std::string err;
        EXPECT(tas::LoadTapeMtas(tapePath.c_str(), diskBuf, diskMeta, diskMks, &err) && diskBuf.size() == 3U,
               "Test 38(C3): 0-frame Reset-Only clobbered prior 3F disk tape (got %uF)!", diskBuf.size());
    }

    eng.SetExtBiqHubIdleMsForTest(2500ULL);
    eng.Shutdown();
    ::DeleteFileA(tapePath.c_str());
    ::DeleteFileA((eng.GetTasDirectory() + "\\ut38_ext.fp.bin").c_str());
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] External Better-IN-Q restart/reset during Recording / PAUSED [REC] (QuickRestart re-record @ F0, transient Hub gap safe, Reset-Only auto-save & stop) verified!\n");
    return true;
}

bool Test_EarlyCtrlF0AnchorAndLegacyCompat() {
    // --- Part A: `.mtas` `[meta] f0_anchor` round-trip, alias parsing, and legacy default ---
    {
        const std::string legacyText =
            "[meta]\nformat_version = 1\nquest_id = 66845\ntotal_frames = 1\n\n"
            "[inputs]\n1 | NONE | = | = | =\n";
        tas::PagedFrameBuffer frms;
        tas::TasTapeMeta meta;
        std::vector<tas::TasTapeMarker> mks;
        std::string err;
        EXPECT(tas::ParseTapeMtas(legacyText, frms, meta, mks, &err),
               "Test 39(A): ParseTapeMtas legacy failed: %s", err.c_str());
        EXPECT(meta.f0Anchor == "post_load" && !tas::IsEarlyCtrlF0Anchor(meta.f0Anchor),
               "Test 39(A): Legacy .mtas must default f0Anchor to 'post_load' (got '%s')", meta.f0Anchor.c_str());

        std::string reser;
        EXPECT(tas::SerializeTapeMtas(frms, meta, mks, reser, &err), "Test 39(A): Serialize legacy failed");
        EXPECT(reser.find("f0_anchor") == std::string::npos,
               "Test 39(A): Legacy post_load tape should omit f0_anchor line on serialize");

        meta.f0Anchor = "ctrl";
        std::string ctrlSer;
        EXPECT(tas::SerializeTapeMtas(frms, meta, mks, ctrlSer, &err), "Test 39(A): Serialize ctrl failed");
        EXPECT(ctrlSer.find("f0_anchor = \"ctrl\"") != std::string::npos,
               "Test 39(A): Serialized ctrl tape missing f0_anchor = \"ctrl\"");

        tas::PagedFrameBuffer frms2;
        tas::TasTapeMeta meta2;
        std::vector<tas::TasTapeMarker> mks2;
        EXPECT(tas::ParseTapeMtas(ctrlSer, frms2, meta2, mks2, &err),
               "Test 39(A): ParseTapeMtas ctrl failed: %s", err.c_str());
        EXPECT(meta2.f0Anchor == "ctrl" && tas::IsEarlyCtrlF0Anchor(meta2.f0Anchor),
               "Test 39(A): Parsed ctrl tape f0Anchor mismatch (got '%s')", meta2.f0Anchor.c_str());

        const std::string aliasText =
            "[meta]\nformat_version = 1\nquest_id = 66845\nf0_anchor = \"EARLY_CTRL\"\n\n"
            "[inputs]\n1 | NONE | = | = | =\n";
        tas::TasTapeMeta meta3;
        EXPECT(tas::ParseTapeMtas(aliasText, frms2, meta3, mks2, &err) && meta3.f0Anchor == "ctrl",
               "Test 39(A): Alias EARLY_CTRL did not canonicalize to 'ctrl'");
    }

    // --- Setup mock exe with sMhGUI (uGUINowLoading dispState), sEventDemo, sQuest, uPlayer, cmdCtrl, cam ---
    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 39: VirtualAlloc reserve failed");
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
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 39: commit hook page %zu failed", i);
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
    // Stub `cPlayerCommandController::isCommandAllowedA` (shares 4KB page with `kRvaPlCmdCtrlUpdate`) -> `xor eax, eax; ret`
    {
        auto* fn = reinterpret_cast<std::uint8_t*>(exeBase + tas::addr::kRvaIsCommandAllowedA);
        fn[0] = 0x31U; fn[1] = 0xC0U; fn[2] = 0xC3U;
        ::FlushInstructionCache(::GetCurrentProcess(), fn, 4U);
    }

    const std::uintptr_t singletonRvas[] = {
        tas::addr::kRvaSMhMainPtr, tas::addr::kRvaSMhPadPtr, tas::addr::kRvaSMhKeyboardPtr,
        tas::addr::kRvaSMousePtr,  tas::addr::kRvaSMhMousePtr, tas::addr::kRvaSPlayerPtr,
        tas::addr::kRvaSQuestPtr,  tas::addr::kRvaSMhGuiPtr
    };
    for (std::uintptr_t rva : singletonRvas) {
        const std::uintptr_t pg = (exeBase + rva) & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 39: commit singleton page for RVA 0x%llX failed", static_cast<unsigned long long>(rva));
    }

    alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeKb(0x3000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeMhMouse(0x400U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePlayer(0x16000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeGui(0x16000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeGuiArr(0x100U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeLoadGui(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeEvDemo(0x700U, 0U);

    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr      = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto sMousePtr  = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());
    const auto mhMousePtr = reinterpret_cast<std::uintptr_t>(fakeMhMouse.data());
    const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto guiPtr     = reinterpret_cast<std::uintptr_t>(fakeGui.data());
    const auto guiArrPtr  = reinterpret_cast<std::uintptr_t>(fakeGuiArr.data());
    const auto loadGuiPtr = reinterpret_cast<std::uintptr_t>(fakeLoadGui.data());
    const auto evDemoPtr  = reinterpret_cast<std::uintptr_t>(fakeEvDemo.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mhMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhGuiPtr)      = guiPtr;

    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiListCount)      = 8U;
    *reinterpret_cast<std::uintptr_t*>(guiPtr + tas::addr::kOffMhGuiListArray)     = guiArrPtr;
    *reinterpret_cast<std::uintptr_t*>(guiArrPtr + tas::addr::kOffMhGuiLoadingSlotOff) = loadGuiPtr;
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState)    = 0U;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainEventDemo)     = evDemoPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;

    // Start in Gathering Hub (stage=1)
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;

    g_mockBiq37 = MockBiqLoadoutState{};
    g_mockBiq37.status.ready           = 1U;
    g_mockBiq37.status.enabled         = 1U;
    g_mockBiq37.status.characterLinked = 1U;
    g_mockBiq37.status.startupReady    = 1U;
    g_mockBiq37.status.stage           = 1U;
    g_mockBiq37.status.restartStage    = 0;
    g_mockBiq37.status.activeSet       = -1;

    BetterINQ_ApiV1 api{};
    api.structSize       = sizeof(BetterINQ_ApiV1);
    api.version          = BETTERINQ_API_VERSION_1;
    api.Release          = &MockBiq37_Release;
    api.GetStatus        = &MockBiq37_GetStatus;
    api.ListSets         = &MockBiq37_ListSets;
    api.ListFoods        = &MockBiq37_ListFoods;
    api.GetCommandStatus = &MockBiq37_GetCommandStatus;
    api.RequestRestart   = &MockBiq37_RequestRestart;
    api.RequestResetOnly = &MockBiq37_RequestResetOnly;
    api.RequestQueueSet  = &MockBiq37_RequestQueueSet;

    MhwRngHostApi host{};
    host.apiVersion      = kMhwRngApiVersion;
    host.structSize      = sizeof(MhwRngHostApi);
    host.exeBase         = exeBase;
    host.exeEnd          = exeEnd;
    host.GetSubPluginDir = &Fake_GetSubPluginDir;
    host.Log             = &Fake_Log;
    host.ChatPrint       = &Fake_ChatPrint;
    host.ChatPrintf      = &Fake_ChatPrintf;
    host.ChatPrintAsync  = &Fake_ChatPrintAsync;
    host.ChatPrintfAsync = &Fake_ChatPrintfAsync;
    host.SetEngineMode   = &Fake_SetEngineMode;
    host.GetEngineMode   = &Fake_GetEngineMode;
    host.ResetEpoch      = &Fake_ResetEpoch;
    host.GetMasterSeed   = &Fake_GetMasterSeed;
    host.ExecuteCommand  = &Fake_ExecuteCommand;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&host, 1U), "Test 39: Init failed");
    eng.AttachCustomBetterInqForTest(api, 390ULL);

    const std::string ctrlPath   = eng.GetTasDirectory() + "\\ut39_ctrl.mtas";
    const std::string ctrlFpPath = eng.GetTasDirectory() + "\\ut39_ctrl.fp.bin";
    const std::string legPath    = eng.GetTasDirectory() + "\\ut39_legacy.mtas";
    const std::string legFpPath  = eng.GetTasDirectory() + "\\ut39_legacy.fp.bin";
    ::DeleteFileA(ctrlPath.c_str());
    ::DeleteFileA(ctrlFpPath.c_str());
    ::DeleteFileA(legPath.c_str());
    ::DeleteFileA(legFpPath.c_str());

    // Create a legacy `.mtas` (no `f0_anchor` field -> defaults to `"post_load"`)
    {
        tas::PagedFrameBuffer buf;
        tas::TasFrame f{};
        f.flags = tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1;
        f.pad[0].on = tas::kPadBitA;
        buf.pushBack(f);
        buf.pushBack(f);
        tas::TasTapeMeta lm{};
        lm.questId  = 66845U;
        lm.f0Anchor = "post_load";
        std::vector<tas::TasTapeMarker> mks;
        std::string err;
        EXPECT(tas::SaveTapeMtas(legPath.c_str(), buf, lm, mks, &err),
               "Test 39: SaveTapeMtas(ut39_legacy) failed: %s", err.c_str());
    }

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmd  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto setDisp = [&](std::uint32_t d) {
        *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = d;
    };
    auto setEvDemo = [&](std::uint32_t stA, std::uint32_t stB) {
        *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)     = stA;
        *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoMiniState) = stB;
    };
    auto setRestrict = [&](std::uint8_t r) {
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = r;
    };
    auto setQuest = [&](std::uint32_t stage, std::uint32_t qid, std::uint32_t qst) {
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = stage;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = qid;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = qst;
        g_mockBiq37.status.stage = stage;
    };

    // --- Part B: `Rec -r` blocks during solid loading & opening CG, latches immediately on `dispState == 3` fade-out ---
    EXPECT(eng.StartRecord("ut39_ctrl", /*viaRestart=*/true), "Test 39(B): StartRecord -r failed");
    callMain(mhMainPtr); // IssueRequest -> WaitingLeave

    // Enter solid loading (dispState = 2) -> WaitingControl
    setDisp(2U);
    g_mockBiq37.status.loading      = 1U;
    g_mockBiq37.status.restartStage = 0;
    callMain(mhMainPtr); // WaitingLeave -> WaitingControl (sawSolidLoadingAfterLeave_ = true)

    // Guard 1: Inside quest with restrict=0 while STILL in solid loading (`dispState == 2`) -> MUST NOT latch!
    setQuest(2U, 66845U, 2U);
    setEvDemo(0U, 0U);
    setRestrict(0U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 39(B1): Prematurely latched F0 during solid loading (dispState == 2)!");

    // Guard 2a: Fade-out (`dispState == 3`) while Path A opening CG is active (`state == 5`) -> MUST NOT latch!
    setDisp(3U);
    setEvDemo(5U, 0U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 39(B2a): Prematurely latched F0 while sEventDemo Path A (state=5) active!");

    // Guard 2b: Fade-out (`dispState == 3`) while Path B mini-demo is active (`miniState == 2`) -> MUST NOT latch!
    setEvDemo(0U, 2U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 39(B2b): Prematurely latched F0 while sEventDemo Path B (miniState=2) active!");

    // Guard 3: Cutscene ends (`state=0, miniState=0`), player still restricted (`restrict=1`) -> MUST NOT latch!
    setEvDemo(0U, 0U);
    setRestrict(1U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 39(B3): Prematurely latched F0 while player restrictFlag == 1!");

    // Exact first controllable frame during fade-out (`dispState == 3`, `biSt.loading == 1` stale, `restrict=0`):
    // MUST latch Recording @ F0 immediately!
    setRestrict(0U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording &&
           eng.GetStatusSnapshot().tapeF0Anchor == "ctrl",
           "Test 39(B4): Rec -r failed to latch early F0 during dispState==3 fade-out (mode=%u anchor='%s')",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), eng.GetStatusSnapshot().tapeF0Anchor.c_str());

    // Fade-out completes (`dispState = 3 -> 0`) while recording -> must continue cleanly with zero false restart!
    setDisp(0U);
    g_mockBiq37.status.loading = 0U;
    callMain(mhMainPtr); // Commit F0
    callMain(mhMainPtr); // Commit F1
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording &&
           eng.GetStatusSnapshot().totalFrames == 2U,
           "Test 39(B5): Recording disrupted when dispState dropped 3 -> 0 (mode=%u frames=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), eng.GetStatusSnapshot().totalFrames);

    // Stop & verify saved `ut39_ctrl.mtas` contains `f0_anchor = "ctrl"`
    EXPECT(eng.Stop(), "Test 39(B): Stop failed");
    callMain(mhMainPtr);
    {
        tas::TasTapeMeta savedMeta;
        std::vector<tas::TasTapeMarker> savedMks;
        std::string err;
        EXPECT(tas::LoadTapeMtasHeaderOnly(ctrlPath.c_str(), savedMeta, savedMks, &err) &&
               savedMeta.f0Anchor == "ctrl",
               "Test 39(B6): Saved ut39_ctrl.mtas did not persist f0_anchor = 'ctrl' (got '%s')",
               savedMeta.f0Anchor.c_str());
    }

    // --- Part C1: `Play -r` on `"ctrl"` tape latches at the EXACT same `dispState == 3` fade-out frame ---
    EXPECT(eng.StartPlay("ut39_ctrl", /*viaRestart=*/true), "Test 39(C1): StartPlay -r ctrl failed");
    callMain(mhMainPtr); // IssueRequest -> WaitingLeave
    setQuest(0U, 0U, 0U);
    setDisp(2U);
    g_mockBiq37.status.loading      = 1U;
    g_mockBiq37.status.restartStage = 0;
    callMain(mhMainPtr); // WaitingLeave -> WaitingControl
    setQuest(2U, 66845U, 2U);
    setDisp(3U);
    setEvDemo(0U, 0U);
    setRestrict(0U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // MUST latch Playing @ F0 on `dispState == 3`!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing &&
           eng.GetStatusSnapshot().curFrame == 1U,
           "Test 39(C1): Play -r on 'ctrl' tape failed to latch on dispState==3 (mode=%u curF=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), eng.GetStatusSnapshot().curFrame);
    EXPECT(eng.Stop(), "Test 39(C1): Stop failed");
    callMain(mhMainPtr);
    // Let C1's fade-out finish (`dispState: 3 -> 0`) before issuing next Better-IN-Q restart (BetterINQ checks +0x1D04 == 0).
    setDisp(0U);
    g_mockBiq37.status.loading = 0U;

    // --- Part C2: `Play -r` on legacy `"post_load"` tape MUST STILL wait past `dispState == 3` until `dispState == 0` ---
    EXPECT(eng.StartPlay("ut39_legacy", /*viaRestart=*/true), "Test 39(C2): StartPlay -r legacy failed");
    callMain(mhMainPtr); // IssueRequest -> WaitingLeave
    setQuest(0U, 0U, 0U);
    setDisp(2U);
    g_mockBiq37.status.loading      = 1U;
    g_mockBiq37.status.restartStage = 0;
    callMain(mhMainPtr); // WaitingLeave -> WaitingControl
    setQuest(2U, 66845U, 2U);
    setDisp(3U);
    setEvDemo(0U, 0U);
    setRestrict(0U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Legacy tape MUST NOT latch on `dispState == 3`!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 39(C2): Legacy 'post_load' tape prematurely latched on dispState==3!");
    setDisp(0U);
    g_mockBiq37.status.loading = 0U;
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Legacy tape latches on `dispState == 0`!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing &&
           eng.GetStatusSnapshot().curFrame == 1U,
           "Test 39(C2): Legacy 'post_load' tape failed to latch on dispState==0 (mode=%u curF=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), eng.GetStatusSnapshot().curFrame);
    EXPECT(eng.Stop(), "Test 39(C2): Stop failed");
    callMain(mhMainPtr);

    // --- Part D: Loaded legacy tape `Restart F0` (Pause) keeps `"post_load"` timing ---
    EXPECT(eng.RequestRestart(66845U, tas::PostRestartAction::Pause), "Test 39(D1): Restart F0 on legacy tape failed");
    callMain(mhMainPtr); // IssueRequest -> WaitingLeave
    setQuest(0U, 0U, 0U);
    setDisp(2U);
    g_mockBiq37.status.loading      = 1U;
    g_mockBiq37.status.restartStage = 0;
    callMain(mhMainPtr); // -> WaitingControl
    setQuest(2U, 66845U, 2U);
    setDisp(3U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 39(D1): Restart F0 with loaded legacy tape prematurely latched on dispState==3!");
    setDisp(0U);
    g_mockBiq37.status.loading = 0U;
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused && eng.GetStatusSnapshot().curFrame == 0U,
           "Test 39(D1): Restart F0 with loaded legacy tape failed to pause @ F0 on dispState==0");

    // --- Part E: External Better-IN-Q restart after early `Rec -r` cleanly triggers re-record on `dispState == 3` ---
    EXPECT(eng.StartRecord("ut39_ctrl", /*viaRestart=*/true), "Test 39(E): StartRecord -r failed");
    callMain(mhMainPtr);
    setQuest(0U, 0U, 0U);
    setDisp(2U);
    g_mockBiq37.status.loading      = 1U;
    g_mockBiq37.status.restartStage = 0;
    callMain(mhMainPtr);
    setQuest(2U, 66845U, 2U);
    setDisp(3U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Recording @ F0 during fade-out
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording, "Test 39(E): expected Recording");
    // Now user triggers external Better-IN-Q QuickReset (`0 -> 1`)
    g_mockBiq37.status.restartStage = 1;
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 39(E): External BetterINQ restart after early F0 latch did not enter Restarting");

    eng.Shutdown();
    ::DeleteFileA(ctrlPath.c_str());
    ::DeleteFileA(ctrlFpPath.c_str());
    ::DeleteFileA(legPath.c_str());
    ::DeleteFileA(legFpPath.c_str());
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] Early-control F0 anchor (`f0_anchor = ctrl` during fade-out dispState==3) & legacy `post_load` compatibility verified!\n");
    return true;
}
