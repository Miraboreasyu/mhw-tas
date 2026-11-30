// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 06
// ============================================================================
#include "test_common.h"

bool Test_FastForwardRestartAndVerifyFfModes() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 15: VirtualAlloc reserve failed");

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
               "Test 15: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
            // Faithfully emulate MHW's sMain::updateTiming pause/step (+0x8E/+0x88 -> +0x8F) semantics!
            auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
            tail[0] = 0xFFU; tail[1] = 0x25U;
            std::memset(tail + 2U, 0, 4U);
            const std::uint64_t bodyAddr = reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15);
            std::memcpy(tail + 6U, &bodyAddr, 8U);
        } else {
            std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
        }
        ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 32U);
    }

    const std::uint32_t singletonPages[] = {
        0x0500C000U, 0x0500E000U, 0x05013000U, 0x05123000U, 0x051C4000U, 0x051C5000U
    };
    for (std::uint32_t pg : singletonPages) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 15: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeMhRender(0x20000U, 0U);
    std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    std::vector<std::uint8_t> fakePlayer(0x14000U, 0U);
    std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
    std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    std::vector<std::uint8_t> fakeKb(0x4000U, 0U);
    std::vector<std::uint8_t> fakeMouse(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);

    const auto mhMainPtr   = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto mhRenderPtr = reinterpret_cast<std::uintptr_t>(fakeMhRender.data());
    const auto camSysPtr   = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr  = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sPlayerPtr  = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr       = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto sQuestPtr   = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto cmdCtrlPtr  = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto padPtr      = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr       = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr    = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr   = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = mhRenderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate)    = 1U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainTargetFps)                = 60.0f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval) = 1U;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;

    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    // Prepare a 5-frame tape on disk (`ff15.mtas`) with a marker `arena_land = 2`!
    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ff15.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ff15.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    {
        tas::PagedFrameBuffer buf;
        for (int i = 0; i < 5; ++i) {
            tas::TasFrame fr{};
            fr.flags = tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1;
            buf.pushBack(fr);
        }
        tas::TasTapeMeta meta{};
        meta.questId     = 66845U;
        meta.totalFrames = 5U;
        std::vector<tas::TasTapeMarker> markers;
        markers.push_back(tas::TasTapeMarker{ 2U, "arena_land" });
        std::string saveErr;
        EXPECT(tas::SaveTapeMtas("build\\test_tas_engine_tmp\\tas\\ff15.mtas", buf, meta, markers, &saveErr),
               "Test 15: SaveTapeMtas(ff15) failed: %s", saveErr.c_str());
    }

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
    fakeHost.Log              = &Fake_Log;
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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 15: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 115ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto isTurboRegsOn = [&]() -> bool {
        // Fix #1 (#236/#237): +0x60=0 / +0x5C=1e6f are scoped strictly inside orig(mhMain),
        // then restored to +0x60=1 / +0x5C=60.0f post-orig while keeping VSync OFF (+0x1F51C=0)!
        return g_lastOrigFpsLimit15 > 1000.0f &&
               g_lastOrigFixedFr15 == 0U &&
               *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainFpsLimit) == 60.0f &&
               *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate) == 1U &&
               *reinterpret_cast<const std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval) == 0U;
    };
    auto isTurboRegsRestored = [&]() -> bool {
        return *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainFpsLimit) == 60.0f &&
               *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate) == 1U &&
               *reinterpret_cast<const std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval) == 1U;
    };
    auto completeMockRestartCheckingNoTurbo = [&]() -> bool {
        EXPECT(!eng.GetStatusSnapshot().turboActive && isTurboRegsRestored(),
               "Test 15: Turbo MUST remain OFF before/during BetterINQ restart!");
        g_mockBiq.status.loading = 1U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        callMainTick(mhMainPtr);
        EXPECT(!eng.GetStatusSnapshot().turboActive && isTurboRegsRestored(),
               "Test 15: Turbo MUST remain OFF while loading!");
        g_mockBiq.status.loading      = 0U;
        g_mockBiq.status.restartStage = 0;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        callCmdUpdate(cmdCtrlPtr);
        callMainTick(mhMainPtr); // Latches Frame-0 Sync Barrier!
        return true;
    };

    // --- (a) `ff` in IDLE without `-r` MUST be rejected (even with tape loaded in memory!) ---
    std::string loadPath, loadErr;
    EXPECT(eng.LoadTape("ff15", &loadPath, &loadErr), "Test 15(a): LoadTape failed: %s", loadErr.c_str());
    callMainTick(mhMainPtr); // Drain queued main-thread LoadTape (P0-2)
    EXPECT(eng.GetStatusSnapshot().totalFrames == 5U, "Test 15(a): Queued LoadTape did not load 5 frames");
    EXPECT(!eng.SetFastForward(false, 0xFFFFFFFFU), "Test 15(a): `ff` toggle in IDLE MUST return false!");
    EXPECT(!eng.SetFastForward(true, 3U), "Test 15(a): `ff 3` in IDLE MUST return false!");
    EXPECT(!eng.SetFastForwardMarker("arena_land"), "Test 15(a): `ff arena_land` in IDLE MUST return false!");
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           !eng.GetStatusSnapshot().turboActive && isTurboRegsRestored(),
           "Test 15(a): `ff` in IDLE must NEVER start playback or enable Turbo!");

    // --- (b1) `ff -r ff15 3`: Turbo OFF during restart -> ON post-Frame-0 -> auto-pause @ exact F3 ---
    EXPECT(eng.StartFastForwardRestart("ff15", true, 3U), "Test 15(b1): StartFastForwardRestart(F3) failed");
    callMainTick(mhMainPtr); // Queues Restart & issues RequestRestart (Turbo MUST be OFF!)
    // #132 edge-case guard: calling `ff` mid-restart MUST return false and keep Turbo OFF!
    EXPECT(!eng.SetFastForward(false, 0xFFFFFFFFU) &&
           !eng.SetFastForward(true, 3U) &&
           !eng.SetFastForwardMarker("arena_land"),
           "Test 15(b1): `ff` during Restarting MUST be rejected!");
    EXPECT(!eng.GetStatusSnapshot().turboActive && isTurboRegsRestored(),
           "Test 15(b1): `ff` during Restarting unexpectedly enabled Turbo!");
    EXPECT(completeMockRestartCheckingNoTurbo(), "Test 15(b1): restart failed");
    // Frame-0 just latched AND ran F0 (`curFrame == 1`); Turbo MUST now be ON!
    {
        const auto st = eng.GetStatusSnapshot();
        EXPECT(st.mode == tas::EngineMode::Playing && st.turboActive && isTurboRegsOn() &&
               st.hasFfTarget && st.ffTargetFrame == 3U && st.curFrame == 1U,
               "Test 15(b1): Post-F0 Turbo Playing state mismatch (mode=%u turbo=%d tgt=%d/%u curF=%u)",
               static_cast<unsigned>(st.mode), st.turboActive ? 1 : 0, st.hasFfTarget ? 1 : 0,
               st.ffTargetFrame, st.curFrame);
    }
    callMainTick(mhMainPtr); // F1 -> curFrame=2
    callMainTick(mhMainPtr); // F2 -> curFrame=3, sets pendingAutoPause_=true
    callMainTick(mhMainPtr); // Pre-orig auto-pause @ F3 -> disables Turbo, freezes sMain!
    {
        const auto st = eng.GetStatusSnapshot();
        EXPECT(st.mode == tas::EngineMode::Paused && st.curFrame == 3U &&
               !st.turboActive && isTurboRegsRestored(),
               "Test 15(b1): Did not auto-pause at exact F3 with Turbo restored (mode=%u F=%u turbo=%d)",
               static_cast<unsigned>(st.mode), st.curFrame, st.turboActive ? 1 : 0);
    }
    EXPECT(eng.Stop(), "Test 15(b1): Stop failed");
    callMainTick(mhMainPtr);

    // --- (b2) `ff -r ff15 arena_land` (marker @ F2): resolves marker after load & auto-pauses @ F2 ---
    EXPECT(eng.StartFastForwardRestart("ff15", false, 0xFFFFFFFFU, "arena_land"),
           "Test 15(b2): StartFastForwardRestart(marker) failed");
    callMainTick(mhMainPtr);
    EXPECT(completeMockRestartCheckingNoTurbo(), "Test 15(b2): restart failed");
    EXPECT(eng.GetStatusSnapshot().turboActive && eng.GetStatusSnapshot().hasFfTarget &&
           eng.GetStatusSnapshot().ffTargetFrame == 2U,
           "Test 15(b2): Marker 'arena_land' did not resolve to F2!");
    callMainTick(mhMainPtr); // F1 -> curFrame=2, pendingAutoPause_=true
    callMainTick(mhMainPtr); // Auto-pauses @ exact F2!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused &&
           eng.GetStatusSnapshot().curFrame == 2U && !eng.GetStatusSnapshot().turboActive,
           "Test 15(b2): Marker target did not auto-pause cleanly @ F2!");

    // #132 edge-case guard: run to tape end (F5) -> auto-paused at tape end -> `ff` MUST reject & preserve Paused/freeze!
    EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 15(b3): Resuming Turbo mid-tape (F2->F5) failed");
    callMainTick(mhMainPtr); // Resumes Playing F2 -> curFrame=3
    callMainTick(mhMainPtr); // F3 -> curFrame=4
    callMainTick(mhMainPtr); // F4 -> curFrame=5, pendingAutoPause_=true
    callMainTick(mhMainPtr); // Auto-pauses @ tape end F5!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused &&
           eng.GetStatusSnapshot().paused &&
           eng.GetStatusSnapshot().curFrame == 5U &&
           !eng.GetStatusSnapshot().turboActive && isTurboRegsRestored() &&
           *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPauseNextFrame) == 1U,
           "Test 15(b3): Expected auto-pause at tape end F5!");
    EXPECT(!eng.SetFastForward(false, 0xFFFFFFFFU) && !eng.SetFastForward(true, 4U),
           "Test 15(b3): `ff` while Paused at tape end MUST return false!");
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused &&
           eng.GetStatusSnapshot().paused &&
           !eng.GetStatusSnapshot().turboActive && isTurboRegsRestored() &&
           *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPauseNextFrame) == 1U,
           "Test 15(b3): `ff` at tape end corrupted Paused state or enabled Turbo!");

    EXPECT(eng.Stop(), "Test 15(b2): Stop failed");
    callMainTick(mhMainPtr);

    // --- (c) `verify 2 ff15 --ff` (Trial 1 = 1x, Trial 2 = TURBO post-Frame-0) ---
    EXPECT(eng.StartVerify10("ff15", 66845U, 2U, tas::VerifyFfMode::Compare),
           "Test 15(c): StartVerify10(--ff) failed");
    callMainTick(mhMainPtr); // IssueRequest Trial 1
    EXPECT(completeMockRestartCheckingNoTurbo(), "Test 15(c): Trial 1 restart failed");
    // Trial 1 MUST stay 1x (`turboActive == false`, `isTurboRegsRestored()`)!
    EXPECT(!eng.GetStatusSnapshot().turboActive && isTurboRegsRestored(),
           "Test 15(c): Trial 1 in `--ff` mode MUST run at 1x (Turbo OFF)!");
    for (int f = 1; f < 5; ++f) {
        callMainTick(mhMainPtr);
        EXPECT(!eng.GetStatusSnapshot().turboActive && isTurboRegsRestored(),
               "Test 15(c): Trial 1 tick %d unexpectedly enabled Turbo!", f);
    }
    callMainTick(mhMainPtr); // Finalizes F4 -> AdvanceVerify10Trial(Trial 1) -> kicks off Restart Trial 2 (Turbo OFF!)
    EXPECT(completeMockRestartCheckingNoTurbo(), "Test 15(c): Trial 2 restart failed");
    // Trial 2 MUST now have Turbo Tier-1 ON post-Frame-0!
    EXPECT(eng.GetStatusSnapshot().turboActive && isTurboRegsOn(),
           "Test 15(c): Trial 2 in `--ff` mode MUST engage Turbo Tier-1 post-Frame-0!");
    ::Sleep(5); // Ensure non-trivial elapsed ms for fps/speedup telemetry
    for (int f = 1; f < 5; ++f) {
        callMainTick(mhMainPtr);
        EXPECT(eng.GetStatusSnapshot().turboActive && isTurboRegsOn(),
               "Test 15(c): Trial 2 tick %d did not hold Turbo Tier-1!", f);
    }
    callMainTick(mhMainPtr); // Finalizes F4 -> AdvanceVerify10Trial(Trial 2) -> COMPLETE + restores Turbo!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           !eng.GetStatusSnapshot().turboActive && isTurboRegsRestored(),
           "Test 15(c): verify --ff did not restore Turbo/VSync/FPS on completion!");

    std::string repFf;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repFf),
           "Test 15(c): verify10_report.txt missing");
    EXPECT(repFf.find("ff_mode = --ff (1x vs TURBO)") != std::string::npos &&
           repFf.find("turbo_ff_mode = skip") != std::string::npos &&
           repFf.find("[trial 1/2] BASELINE 5F mode=1x wall_ms=") != std::string::npos &&
           repFf.find("[trial 2/2] PASS 0-diff across 5F mode=TURBO_SKIP wall_ms=") != std::string::npos &&
           repFf.find("fps=") != std::string::npos &&
           repFf.find("speedup=") != std::string::npos,
           "Test 15(c): verify10_report.txt missing mode=1x/mode=TURBO_SKIP or fps/speedup telemetry:\n%s",
           repFf.c_str());

    // --- (d) `verify 2 ff15 --ff-all` (BOTH trials @ TURBO post-Frame-0, OFF during restarts!) ---
    EXPECT(eng.StartVerify10("ff15", 66845U, 2U, tas::VerifyFfMode::All),
           "Test 15(d): StartVerify10(--ff-all) failed");
    callMainTick(mhMainPtr);
    EXPECT(completeMockRestartCheckingNoTurbo(), "Test 15(d): Trial 1 restart failed");
    EXPECT(eng.GetStatusSnapshot().turboActive && isTurboRegsOn(),
           "Test 15(d): Trial 1 in `--ff-all` MUST engage Turbo post-Frame-0!");
    for (int f = 1; f < 5; ++f) callMainTick(mhMainPtr);
    callMainTick(mhMainPtr); // AdvanceVerify10Trial(Trial 1) -> disables Turbo BEFORE Restart #2!
    EXPECT(completeMockRestartCheckingNoTurbo(), "Test 15(d): Trial 2 restart failed");
    EXPECT(eng.GetStatusSnapshot().turboActive && isTurboRegsOn(),
           "Test 15(d): Trial 2 in `--ff-all` MUST engage Turbo post-Frame-0!");
    for (int f = 1; f < 5; ++f) callMainTick(mhMainPtr);
    callMainTick(mhMainPtr); // COMPLETE!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           !eng.GetStatusSnapshot().turboActive && isTurboRegsRestored(),
           "Test 15(d): verify --ff-all did not restore Turbo cleanly!");

    std::string repAll;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repAll),
           "Test 15(d): verify10_report.txt missing");
    EXPECT(repAll.find("ff_mode = --ff-all (TURBO)") != std::string::npos &&
           repAll.find("[trial 1/2] BASELINE 5F mode=TURBO") != std::string::npos &&
           repAll.find("[trial 2/2] PASS 0-diff across 5F mode=TURBO") != std::string::npos,
           "Test 15(d): verify --ff-all report mismatch:\n%s", repAll.c_str());

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ff15.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ff15.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #129 FF UX (IDLE guard, ff -r <tape> [frame|marker]) & verify --ff/--ff-all (post-F0 Turbo, pre-restart disable, FPS/speedup report) verified!\n");
    return true;
}
