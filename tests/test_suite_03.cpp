// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 03
// ============================================================================
#include "test_common.h"

bool Test_RecordRestartVerify10AndWatchdogRechain() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "VirtualAlloc reserve for Test 9 fakeExe failed");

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
               "Failed to commit Test 9 hook page %zu", i);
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

    // Commit an adjacent RWX page (+4KB from Hook #0) to host the simulated cpuopt.dll relay + frozen vanilla tramp
    const std::uintptr_t h0Site = exeBase + tas::addr::kRvaMainUpdateTiming;
    const std::uintptr_t cpuoptPage = (h0Site & ~0xFFFULL) + 0x1000ULL;
    EXPECT(::VirtualAlloc(reinterpret_cast<void*>(cpuoptPage), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
           "Failed to commit Test 9 cpuopt relay page");

    // Emit cpuopt relay @ cpuoptPage+0x00 -> MockCpuopt_TimingDetour
    auto* cpuoptRelay = reinterpret_cast<std::uint8_t*>(cpuoptPage);
    cpuoptRelay[0] = 0xFFU; cpuoptRelay[1] = 0x25U;
    std::memset(cpuoptRelay + 2U, 0, 4U);
    const std::uint64_t cpuoptDetourAddr = reinterpret_cast<std::uintptr_t>(&MockCpuopt_TimingDetour);
    std::memcpy(cpuoptRelay + 6U, &cpuoptDetourAddr, 8U);

    // Emit cpuopt frozen vanilla trampoline @ cpuoptPage+0x40: vanilla 5B prologue + abs jmp -> h0Site + 5
    auto* cpuoptTramp = reinterpret_cast<std::uint8_t*>(cpuoptPage + 0x40U);
    std::memcpy(cpuoptTramp, tas::addr::kHookSpecs[0].prologue, 5U);
    cpuoptTramp[5] = 0xFFU; cpuoptTramp[6] = 0x25U;
    std::memset(cpuoptTramp + 7U, 0, 4U);
    const std::uint64_t h0ResumeAddr = h0Site + 5U;
    std::memcpy(cpuoptTramp + 11U, &h0ResumeAddr, 8U);
    ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(cpuoptPage), 256U);
    g_mockCpuoptTramp = reinterpret_cast<MainTimingTickFn>(cpuoptTramp);
    g_mockCpuoptCalls.store(0U, std::memory_order_release);

    // Commit singleton pointer pages covering sPlayer, sQuest, sMhMain, sMhPad, sMhKeyboard, sMhMouse, sMouse
    const std::uint32_t singletonPages[] = {
        0x0500C000U, 0x0500E000U, 0x05013000U, 0x05123000U, 0x051C4000U, 0x051C5000U
    };
    for (std::uint32_t pg : singletonPages) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Failed to commit Test 9 singleton page 0x%X", pg);
    }

    // Synthetic game structs
    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    std::vector<std::uint8_t> fakePlayer1(0x14000U, 0U);
    std::vector<std::uint8_t> fakePlayer2(0x14000U, 0U);
    std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
    std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    std::vector<std::uint8_t> fakeKb(0x4000U, 0U);
    std::vector<std::uint8_t> fakeMouse(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);

    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto pl1Ptr     = reinterpret_cast<std::uintptr_t>(fakePlayer1.data());
    const auto pl2Ptr     = reinterpret_cast<std::uintptr_t>(fakePlayer2.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr      = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr   = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr  = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)     = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)              = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                           = 1U; // viewport[0].visible
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)      = camUnitPtr;

    // Initial player 1 in Quest 66845 (Fatalis Camp)
    *reinterpret_cast<std::uint8_t*>(pl1Ptr + tas::addr::kOffUnitAliveFlags) = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(pl1Ptr + tas::addr::kOffPlMainFlags)    = 0x01U;
    *reinterpret_cast<std::uint8_t*>(pl1Ptr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uint8_t*>(pl2Ptr + tas::addr::kOffUnitAliveFlags) = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(pl2Ptr + tas::addr::kOffPlMainFlags)    = 0x01U;
    *reinterpret_cast<std::uint8_t*>(pl2Ptr + tas::addr::kOffPlCommandRestrictFlag) = 0U;

    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt) = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = pl1Ptr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner) = pl1Ptr;

    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;     // inQuest state
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U; // Fatalis questId
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;     // quest category >= 2

    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\p1_smoke.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\p1_smoke.fp.bin");

    g_fakeRngMode     = kMhwRngModeSelective;
    g_fakeEpochResets = 0ULL;
    g_mockThkResets   = 0U;
    g_mockCritResets  = 0U;
    g_mockBiq         = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 1U;
    g_mockBiq.status.loading         = 0U;
    g_mockBiq.status.restartStage    = 0;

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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 9: TasEngine::Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 77ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(h0Site);
    const auto callPadMove   = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);
    const auto callKbMove    = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhKeyboardMove);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);
    const auto callMouseMove = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhMouseMove);

    // 1. Reproduce EXACT cpuopt.dll MinHook TOCTOU orphan: blindly overwrite Hook #0 with E9 -> cpuoptRelay
    std::uint8_t cpuoptE9[5]{};
    cpuoptE9[0] = 0xE9U;
    const auto cpuoptRel = static_cast<std::int32_t>(
        static_cast<std::int64_t>(cpuoptPage) - static_cast<std::int64_t>(h0Site + 5U));
    std::memcpy(cpuoptE9 + 1U, &cpuoptRel, 4U);
    std::memcpy(reinterpret_cast<void*>(h0Site), cpuoptE9, 5U);
    ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(h0Site), 16U);

    // Prove Hook #0 is orphaned right now: sMain::updateTiming calls cpuopt ONLY, 0 ticks for rng_tas!
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    EXPECT(g_mockCpuoptCalls.load() == 3U, "Test 9: Expected cpuopt to run 3 times while orphaned");
    EXPECT(eng.GetMainTimingTicks() == 0ULL, "Test 9: Expected 0 rng_tas ticks while orphaned");
    EXPECT(eng.GetHook0Health() == tas::Hook0Health::Orphaned,
           "Test 9: Expected Hook0Health::Orphaned before watchdog recovery");

    // 2. Exact failing user command: `tas record -r p1_smoke` -> watchdog auto-rechains over cpuopt!
    EXPECT(eng.StartRecord("p1_smoke", /*viaRestart=*/true), "Test 9: StartRecord('p1_smoke', true) failed");
    for (std::uint64_t t = 1ULL; t <= 5ULL; ++t) {
        eng.OnHostMainThreadTick(t);
    }
    EXPECT(eng.GetHook0RechainCount() == 1U,
           "Test 9: Watchdog failed to auto-rechain orphaned Hook #0 (count=%u)", eng.GetHook0RechainCount());
    EXPECT(eng.GetHook0Health() == tas::Hook0Health::Ok,
           "Test 9: Expected Hook0Health::Ok right after watchdog auto-rechain");

    // 3. Next `sMain::updateTiming` runs BOTH rng_tas AND cpuopt, switches RNG -> TAKEOVER, and calls BetterINQ::RequestRestart!
    callMainTick(mhMainPtr);
    EXPECT(eng.GetMainTimingTicks() == 1ULL, "Test 9: rng_tas Hook #0 did not tick after auto-rechain");
    EXPECT(g_mockCpuoptCalls.load() == 4U, "Test 9: cpuopt chain was NOT preserved after auto-rechain!");
    EXPECT(g_fakeRngMode == kMhwRngModeTakeover, "Test 9: Expected RNG TAKEOVER pre-restart");
    EXPECT(g_mockBiq.requestCount == 1U && g_mockBiq.lastQuestId == 66845 &&
           (g_mockBiq.lastFlags & BETTERINQ_RESTART_OVERRIDE_SET) != 0U && g_mockBiq.lastSetId == -1,
           "Test 9: Expected mock BetterINQ::RequestRestart(66845, OVERRIDE_SET=-1) called (cnt=%u qid=%d flags=0x%X set=%d)",
           g_mockBiq.requestCount, g_mockBiq.lastQuestId, g_mockBiq.lastFlags, g_mockBiq.lastSetId);

    // 4. Simulate quest reload: leave quest + loading=1 -> return to Q66845 with new uPlayer2 + fresh cmdCtrl
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U; // not in quest while loading
    callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl (sawLoadingAfterLeave_=true)

    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;     // back in quest
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = pl2Ptr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = pl2Ptr;
    callCmdUpdate(cmdCtrlPtr); // Refreshes cachedMainCmdCtrl_ & lastMainCmdCtrlTick_!

    // Next main tick latches Frame-0 Sync Barrier -> enters RECORDING and begins Frame 0!
    callMainTick(mhMainPtr);
    EXPECT(g_mockThkResets >= 1U && g_mockCritResets >= 1U,
           "Test 9: Frame-0 Sync Barrier did not execute `thk reset` + `crit reset` (%u/%u)",
           g_mockThkResets, g_mockCritResets);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording,
           "Test 9: Expected EngineMode::Recording after Frame-0 latch");

    // 5. Record 3 frames (F0..F2): F0 is already in-flight right after Frame-0 latch tick;
    //    capture F0 -> tick (commits F0, starts F1) -> capture F1 -> tick (commits F1, starts F2) ->
    //    capture F2 -> StartVerify10 -> tick (commits F2 = 3F, auto-saves p1_smoke.mtas, starts verify10)!
    for (int f = 0; f < 3; ++f) {
        *reinterpret_cast<std::uint32_t*>(kbPtr + tas::addr::kOffKbActionOnBase) = (1U << (25 + f));
        *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseBtnOn) = (f == 0) ? 1U : 0U;
        callPadMove(padPtr);
        callKbMove(kbPtr);
        callMouseMove(mousePtr);
        if (f < 2) {
            callMainTick(mhMainPtr);
        }
    }
    EXPECT(eng.GetStatusSnapshot().totalFrames == 2U,
           "Test 9: Expected 2 committed frames before final F2 commit, got %u", eng.GetStatusSnapshot().totalFrames);

    // 6. `StartVerify10(nullptr)` -> commits in-flight F2 (3F total), auto-saves `p1_smoke.mtas` to disk
    //    AND triggers mock BetterINQ::RequestRestart #2!
    EXPECT(eng.StartVerify10(nullptr), "Test 9: StartVerify10(nullptr) failed");
    callMainTick(mhMainPtr);
    EXPECT(::GetFileAttributesA("build\\test_tas_engine_tmp\\tas\\p1_smoke.mtas") != INVALID_FILE_ATTRIBUTES,
           "Test 9: p1_smoke.mtas was NOT saved to disk before verify10!");
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Verify10 &&
           eng.GetStatusSnapshot().totalFrames == 3U,
           "Test 9: Expected EngineMode::Verify10 with 3F after StartVerify10");
    EXPECT(g_mockBiq.requestCount == 2U,
           "Test 9: Expected verify10 to trigger mock BetterINQ::RequestRestart #2 (got %u)",
           g_mockBiq.requestCount);

    // 7. Stop -> restores RNG mode to SELECTIVE, then `StartPlay("p1_smoke", false)` succeeds & replays F0!
    EXPECT(eng.Stop(), "Test 9: Stop() failed");
    callMainTick(mhMainPtr);
    EXPECT(g_fakeRngMode == kMhwRngModeSelective,
           "Test 9: Expected RNG mode restored to SELECTIVE on Stop");

    EXPECT(eng.StartPlay("p1_smoke", /*viaRestart=*/false), "Test 9: StartPlay('p1_smoke', false) failed!");
    callMainTick(mhMainPtr);
    const auto stPlay = eng.GetStatusSnapshot();
    EXPECT(stPlay.mode == tas::EngineMode::Playing && stPlay.totalFrames == 3U,
           "Test 9: Expected Playing 3F after StartPlay('p1_smoke'), got mode=%u total=%u",
           static_cast<unsigned>(stPlay.mode), stPlay.totalFrames);
    std::memset(fakeKb.data(), 0, fakeKb.size());
    std::memset(fakeMouse.data(), 0, fakeMouse.size());
    callMouseMove(mousePtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    EXPECT((*reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionOnBase) & (1U << 25)) != 0U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseBtnOn) == 1U,
           "Test 9: StartPlay('p1_smoke') failed to replay recorded F0 KBM+Mouse inputs!");

    // 8. Shutdown -> cleanly restores cpuopt's E9 on Hook #0 AND releases BetterINQ session
    eng.Shutdown();
    EXPECT(g_mockBiq.releaseCount == 1U, "Test 9: Expected mock BetterINQ::Release called once");
    EXPECT(std::memcmp(reinterpret_cast<const void*>(h0Site), cpuoptE9, 5U) == 0,
           "Test 9: Shutdown failed to restore cpuopt E9 at Hook #0!");
    const std::uint32_t cpuBefore = g_mockCpuoptCalls.load();
    callMainTick(mhMainPtr); // Must cleanly invoke cpuopt -> vanilla with zero crash after rng_tas Shutdown!
    EXPECT(g_mockCpuoptCalls.load() == cpuBefore + 1U,
           "Test 9: cpuopt did not execute cleanly after rng_tas Shutdown!");

    // Cleanup temp artifacts & synthetic image
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\p1_smoke.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\p1_smoke.fp.bin");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #64/#67 regression verified (cpuopt TOCTOU orphan -> watchdog auto-rechain -> record -r -> BetterINQ -> Frame-0 -> verify10 auto-save -> play -> clean cpuopt restore)!\n");
    return true;
}

bool Test_Phase0Fixes_CritShortcutVerifyAndDesync() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 10: VirtualAlloc reserve failed");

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
               "Test 10: commit hook page %zu failed", i);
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
               "Test 10: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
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
    std::vector<std::uint8_t> fakeSMhGui(0x16000U, 0U);
    std::vector<std::uint8_t> fakeSUserData(0x18000U, 0U);
    std::vector<std::uint8_t> fakeSaveSlots(tas::addr::kSaveSlotStride * 2U, 0U);

    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr      = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr   = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr  = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());
    const auto guiPtr     = reinterpret_cast<std::uintptr_t>(fakeSMhGui.data());
    const auto udPtr      = reinterpret_cast<std::uintptr_t>(fakeSUserData.data());
    const auto saveBase   = reinterpret_cast<std::uintptr_t>(fakeSaveSlots.data());
    const auto activeSave = saveBase + tas::addr::kSaveSlotStride; // slotIdx = 1

    g_mockActiveSavePtr = activeSave;
    g_mockUserDataPtr   = udPtr;
    g_mockKbPtr         = kbPtr;
    g_mockGuiPtr        = guiPtr;

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhGuiPtr)      = guiPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSUserDataPtr)   = udPtr;

    *reinterpret_cast<std::int32_t*>(udPtr + tas::addr::kOffUserDataSlotIdx)             = 1;
    *reinterpret_cast<std::uintptr_t*>(udPtr + tas::addr::kOffUserDataSaveArray)         = saveBase;
    *reinterpret_cast<std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage)      = 0U;
    *reinterpret_cast<std::uint32_t*>(udPtr + tas::addr::kOffSUserDataArenaShortcutPage) = 0U;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition)                = 100.0f;
    *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition + 4U)           = 4537.0f;
    *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition + 8U)           = -250.0f;

    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;

    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\smoke10.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\smoke10.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\desync_last.txt");

    g_fakeRngMode         = kMhwRngModeSelective;
    g_fakeEpochResets     = 0ULL;
    g_mockThkResets       = 0U;
    g_mockCritResets      = 0U;
    g_mockCritModeMutated = 0U;
    g_mockBiq             = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 1U;

    BetterINQ_ApiV1 mockBiqApi{};
    mockBiqApi.structSize       = sizeof(BetterINQ_ApiV1);
    mockBiqApi.version          = BETTERINQ_API_VERSION_1;
    mockBiqApi.Release          = &MockBiq_Release;
    mockBiqApi.GetStatus        = &MockBiq_GetStatus;
    mockBiqApi.RequestRestart   = &MockBiq_RequestRestart10;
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
    fakeHost.ExecuteCommand   = &Fake_ExecuteCommand10;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 10: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 88ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callPadMove   = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);
    const auto callKbMove    = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhKeyboardMove);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);
    const auto callMouseMove = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhMouseMove);

    auto completeMockRestart = [&]() {
        g_mockBiq.status.loading = 1U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        callMainTick(mhMainPtr);
        g_mockBiq.status.loading      = 0U;
        g_mockBiq.status.restartStage = 0;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        callCmdUpdate(cmdCtrlPtr);
        callMainTick(mhMainPtr); // Latches Frame-0 Sync Barrier!
    };

    // --- 1. Record 3 frames: F0 & F1 = Gamepad (dev=0, LB+R3 on F1), F2 = KBM F2 hotbar (dev=1, page 0->1) ---
    *reinterpret_cast<std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage)      = 0U;
    *reinterpret_cast<std::uint32_t*>(udPtr + tas::addr::kOffSUserDataArenaShortcutPage) = 0U;
    *reinterpret_cast<std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag)          = 0U;

    EXPECT(eng.StartRecord("smoke10", false), "Test 10: StartRecord failed");
    callMainTick(mhMainPtr);

    for (int f = 0; f < 3; ++f) {
        std::memset(fakePad.data(), 0, fakePad.size());
        std::memset(fakeKb.data(), 0, fakeKb.size());
        if (f == 1) {
            // Gamepad Radial LB + R3 frame
            *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn) =
                tas::kPadBitLB | tas::kPadBitR3;
            *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn) =
                tas::kPadBitLB | tas::kPadBitR3;
            *reinterpret_cast<std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag) = 0U;
        } else if (f == 2) {
            // KBM F2 press mutating shortcutPage 0->1 & activeDevice 0->1
            *reinterpret_cast<std::uint32_t*>(kbPtr + tas::addr::kOffKbHotbarOn)   = (tas::kHotbarBitF2 << 14);
            *reinterpret_cast<std::uint32_t*>(kbPtr + tas::addr::kOffKbHotbarTrig) = (tas::kHotbarBitF2 << 14);
            *reinterpret_cast<std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag) = 1U;
            *reinterpret_cast<std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage)      = 1U;
            *reinterpret_cast<std::uint32_t*>(udPtr + tas::addr::kOffSUserDataArenaShortcutPage) = 1U;
        }
        callPadMove(padPtr);
        callKbMove(kbPtr);
        callMouseMove(mousePtr);
        if (f < 2) {
            callMainTick(mhMainPtr);
        }
    }

    EXPECT(eng.Stop(), "Test 10: Stop after record failed");
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().totalFrames == 3U,
           "Test 10: Expected 3 recorded frames, got %u", eng.GetStatusSnapshot().totalFrames);
    EXPECT(g_mockCritModeMutated == 0U,
           "Test 10: Option-B regression — rng_tas MUST NOT mutate rng_crit mode (got %u calls)!",
           g_mockCritModeMutated);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage) == 0U,
           "Test 10: Expected user shortcut_page=0 restored on Stop");

    std::string savedMtas;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\smoke10.mtas", savedMtas),
           "Test 10: smoke10.mtas missing");
    EXPECT(savedMtas.find("shortcut_page = 0") != std::string::npos &&
           savedMtas.find("active_device = 0") != std::string::npos,
           "Test 10: Saved tape missing captured F0 shortcut_page=0 / active_device=0");

    // --- 2 & 3. `$rng tas verify 2` + Pre-Restart & F0 `sMhGUI+0x15D74/+0x15D78`, `sMhMouse` prev=cur,
    //            `shortcut_page` restore, per-trial `verify10_report.txt` flush, and user page restore! ---
    *reinterpret_cast<std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage)      = 2U; // User pre-TAS page = 2
    *reinterpret_cast<std::uint32_t*>(udPtr + tas::addr::kOffSUserDataArenaShortcutPage) = 2U;
    *reinterpret_cast<std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag)          = 1U;
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiInputMode)            = 1U; // Stuck in Mouse mode!
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiButtonMode)           = 1U;
    *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPos)           = 0x000001C200000320ULL; // (800,450)
    *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPrevPos)       = 0x0000006400000064ULL; // (100,100)
    *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMouseUiPos)           = 0x000001C200000320ULL;
    *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMouseUiPrevPos)       = 0x0000003200000032ULL;

    EXPECT(eng.StartVerify10("smoke10", 66845U, /*trialCount=*/2U), "Test 10: StartVerify10(2) failed");
    callMainTick(mhMainPtr); // IssueRequest -> restores shortcutPage=0, guiMode=0, activeDev=0, mouse prev=cur!
    EXPECT(g_mockPageAtRestart == 0U && g_mockArenaAtRestart == 0U && g_mockDevAtRestart == 0U &&
           g_mockGuiModeAtRestart == 0U && g_mockGuiBtnAtRestart == 0U,
           "Test 10: Pre-restart IssueRequest failed to reset UI state (pg=%u ar=%u dev=%u gui=%u/%u)",
           g_mockPageAtRestart, g_mockArenaAtRestart, static_cast<unsigned>(g_mockDevAtRestart),
           g_mockGuiModeAtRestart, g_mockGuiBtnAtRestart);
    EXPECT((g_mockBiq.lastFlags & BETTERINQ_RESTART_OVERRIDE_SET) != 0U && g_mockBiq.lastSetId == -1,
           "Test 10: Expected OVERRIDE_SET with setId=-1 on live verify restart (flags=0x%X set=%d)",
           g_mockBiq.lastFlags, g_mockBiq.lastSetId);

    // Pollute shortcut page & sMhGUI mid-load -> verify Frame-0 Sync Barrier restores them to 0 AGAIN!
    *reinterpret_cast<std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage) = 3U;
    *reinterpret_cast<std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag)     = 1U;
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiInputMode)       = 2U;
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiButtonMode)      = 2U;
    completeMockRestart();
    EXPECT(*reinterpret_cast<const std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage) == 0U &&
           *reinterpret_cast<const std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiInputMode) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiButtonMode) == 0U,
           "Test 10: Frame-0 Sync Barrier failed to restore shortcutPage/activeDev/guiMode to 0");
    EXPECT(g_mockThkResets >= 1U && g_mockCritResets >= 1U && g_mockCritModeMutated == 0U,
           "Test 10: Frame-0 must call thk reset + crit reset without mutating crit mode");

    // Run Trial 1 (3 frames: F0 in-flight -> F1 Gamepad w/ live cursor drift -> F2 KBM F2!)
    callMainTick(mhMainPtr); // Finalizes F0, starts F1 (Gamepad Radial frame!)
    // Simulate live OS cursor drift & GUI Mouse flip right before F1 input hooks run (#85/#91)
    *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPos)     = 0x0000021C000003C0ULL; // (960,540)
    *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPrevPos) = 0x0000010000000100ULL;
    *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMouseUiPos)     = 0x0000021C000003C0ULL;
    *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMouseUiPrevPos) = 0x0000008000000080ULL;
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiInputMode)      = 1U;
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiButtonMode)     = 1U;
    *reinterpret_cast<std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag)    = 1U;
    callMouseMove(mousePtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    EXPECT(*reinterpret_cast<const std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPrevPos) ==
           *reinterpret_cast<const std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPos) &&
           *reinterpret_cast<const std::uint64_t*>(mousePtr + tas::addr::kOffSMhMouseUiPrevPos) ==
           *reinterpret_cast<const std::uint64_t*>(mousePtr + tas::addr::kOffSMhMouseUiPos),
           "Test 10: sMhMouse prev=cur cursor equalization FAILED!");
    EXPECT(*reinterpret_cast<const std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiInputMode) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiButtonMode) == 0U &&
           *reinterpret_cast<const std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag) == 0U,
           "Test 10: Gamepad frame failed to enforce sMhGUI=0 / activeDev=0 (R-stick+R3 mode)!");

    callMainTick(mhMainPtr); // Finalizes F1, starts F2 (KBM F2 frame: dev=1, hotbar=F2!)
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiInputMode)  = 2U; // Keyboard UI mode
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiButtonMode) = 2U;
    callMouseMove(mousePtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiInputMode) == 2U &&
           *reinterpret_cast<const std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag) == 1U,
           "Test 10: KBM F2 frame MUST NOT clobber sMhGUI=2 or activeDev=1 back to Gamepad!");

    // Pollute shortcutPage=1 at Trial 1 tail (simulating F2)
    *reinterpret_cast<std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage) = 1U;
    callMainTick(mhMainPtr); // Finalizes F2 -> AdvanceVerify10Trial(Trial 1) -> flushes report immediately!

    std::string repAfterT1;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repAfterT1),
           "Test 10: verify10_report.txt was NOT flushed immediately after Trial 1!");
    EXPECT(repAfterT1.find("status = IN_PROGRESS") != std::string::npos &&
           repAfterT1.find("trials_completed = 1 / 2") != std::string::npos &&
           repAfterT1.find("[trial 1/2] BASELINE") != std::string::npos,
           "Test 10: Trial 1 flushed report content unexpected:\n%s", repAfterT1.c_str());

    // Complete Trial 2 -> verify Trial 2 IssueRequest restored shortcutPage=0 & guiMode=0, passes, flushes COMPLETE,
    // and restores user pre-TAS shortcutPage=2 + SELECTIVE!
    callMainTick(mhMainPtr); // IssueRequest for Trial 2
    EXPECT(g_mockPageAtRestart == 0U && g_mockGuiModeAtRestart == 0U,
           "Test 10: Trial 2 IssueRequest did not reset polluted shortcutPage/guiMode to 0!");
    completeMockRestart();
    callMainTick(mhMainPtr); // F0 -> F1
    callMainTick(mhMainPtr); // F1 -> F2
    callMainTick(mhMainPtr); // Finalizes F2 -> AdvanceVerify10Trial(Trial 2) -> COMPLETE!

    std::string repAfterT2;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repAfterT2),
           "Test 10: verify10_report.txt missing after Trial 2!");
    EXPECT(repAfterT2.find("status = COMPLETE") != std::string::npos &&
           repAfterT2.find("trials_completed = 2 / 2") != std::string::npos &&
           repAfterT2.find("trials_passed = 2 / 2") != std::string::npos &&
           repAfterT2.find("[trial 2/2] PASS") != std::string::npos,
           "Test 10: Trial 2 flushed report content unexpected:\n%s", repAfterT2.c_str());
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle,
           "Test 10: Engine did not return to IDLE after verify 2");
    EXPECT(*reinterpret_cast<const std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage) == 2U,
           "Test 10: User pre-TAS shortcut_page=2 was NOT restored after verify 2!");
    EXPECT(g_fakeRngMode == kMhwRngModeSelective && g_mockCritModeMutated == 0U,
           "Test 10: RNG mode not restored or crit mode unexpectedly mutated after verify 2");

    // --- 4. `#73 #3`: Immediate `desync_last.txt` flush on `tas play` divergence while still running! ---
    EXPECT(eng.StartPlay("smoke10", false), "Test 10: StartPlay for desync_last test failed");
    callMainTick(mhMainPtr); // Starts F0
    callMainTick(mhMainPtr); // Finalizes F0 (match!), starts F1
    *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition) = 105.25f;
    callMainTick(mhMainPtr); // Finalizes F1 -> MUST immediately flush desync_last.txt!

    std::string desyncText;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\desync_last.txt", desyncText),
           "Test 10: desync_last.txt was NOT flushed immediately on playback desync!");
    EXPECT(desyncText.find("frame = 1") != std::string::npos &&
           desyncText.find("cause = INPUT_OR_CAMERA") != std::string::npos &&
           desyncText.find("cur[F-1]:") != std::string::npos &&
           desyncText.find("cur[F  ]:") != std::string::npos &&
           desyncText.find("ref_fp[F  ]:") != std::string::npos &&
           desyncText.find("105.25") != std::string::npos,
           "Test 10: desync_last.txt missing expected F-1/F diagnostics:\n%s", desyncText.c_str());

    eng.Shutdown();
    g_mockActiveSavePtr = 0U;
    g_mockUserDataPtr   = 0U;
    g_mockKbPtr         = 0U;
    g_mockGuiPtr        = 0U;

    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\smoke10.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\smoke10.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\desync_last.txt");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #72/#73/#77/#85/#88/#91 regressions verified (Option-B crit compliance, sMhGUI+0x15D74/0x15D78 & sMhMouse prev=cur, sUserData shortcut_page, verify 2 per-trial flush & immediate desync_last.txt)!\n");
    return true;
}
