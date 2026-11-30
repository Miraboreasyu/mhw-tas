// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 20
// ============================================================================
#include "test_common.h"

bool Test_TapeRngAutoApplyBeforeRecordAndDirectRpc() {
    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 40: VirtualAlloc reserve failed");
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
               "Test 40: commit hook page %zu failed", i);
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
        tas::addr::kRvaSMhMainPtr, tas::addr::kRvaSMhPadPtr, tas::addr::kRvaSPlayerPtr, tas::addr::kRvaSQuestPtr
    };
    for (std::uintptr_t rva : rvas) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>((exeBase + rva) & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 40: commit singleton failed");
    }

    alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePlayer(0x16000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);

    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr) = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)  = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr) = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)  = sQuestPtr;
    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera) = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)            = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)               = 0x01U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)       = plPtr;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 1U;

    g_mockSvc30 = MockThkCritState30{};
    g_mockSvc30.thkPreset.clear();
    g_mockSvc30.critMode = "vanilla";
    g_mockSvc30.critRate = "auto";

    g_mockBiq37 = MockBiqLoadoutState{};
    g_mockBiq37.status.ready           = 1U;
    g_mockBiq37.status.enabled         = 1U;
    g_mockBiq37.status.characterLinked = 1U;
    g_mockBiq37.status.startupReady    = 1U;
    g_mockBiq37.status.stage           = 1U;

    BetterINQ_ApiV1 biqApi{};
    biqApi.structSize       = sizeof(BetterINQ_ApiV1);
    biqApi.version          = BETTERINQ_API_VERSION_1;
    biqApi.Release          = &MockBiq37_Release;
    biqApi.GetStatus        = &MockBiq37_GetStatus;
    biqApi.ListSets         = &MockBiq37_ListSets;
    biqApi.ListFoods        = &MockBiq37_ListFoods;
    biqApi.GetCommandStatus = &MockBiq37_GetCommandStatus;
    biqApi.RequestRestart   = &MockBiq37_RequestRestart;
    biqApi.RequestResetOnly = &MockBiq37_RequestResetOnly;
    biqApi.RequestQueueSet  = &MockBiq37_RequestQueueSet;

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
    host.AcquireService  = &Fake_AcquireService30;
    host.ReleaseService  = &Fake_ReleaseService30;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&host, 1U), "Test 40: Init failed");
    eng.AttachCustomBetterInqForTest(biqApi, 400ULL);
    EXPECT(eng.SetSweetspotMode("vanilla"), "Test 40: reset sweetspot vanilla");

    const std::string tapePath = eng.GetTasDirectory() + "\\ut40_rng.mtas";
    const std::string fpPath   = eng.GetTasDirectory() + "\\ut40_rng.fp.bin";
    ::DeleteFileA(tapePath.c_str());
    ::DeleteFileA(fpPath.c_str());

    // Save `ut40_rng.mtas` with THK + Crit + Sweetspot on disk
    const std::string body = "name = fatalis_p1_rv0_sequence\nrule mon=101 d=0 f=0,4 node=77 seg0=* -> 55:220 reg0=1\n";
    {
        tas::PagedFrameBuffer buf;
        tas::TasFrame f{};
        f.flags = tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1;
        buf.pushBack(f);
        tas::TasTapeMeta meta{};
        meta.questId          = 66845U;
        meta.f0Anchor         = "ctrl";
        meta.rngThkPreset     = "fatalis_p1_rv0_sequence";
        meta.rngThkPresetBody = body;
        meta.rngCritMode      = "random";
        meta.rngCritRate      = "100";
        meta.rngSweetspotMode = "always";
        std::vector<tas::TasTapeMarker> mks;
        std::string err;
        EXPECT(tas::SaveTapeMtas(tapePath.c_str(), buf, meta, mks, &err),
               "Test 40: SaveTapeMtas failed: %s", err.c_str());
    }

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);

    // 1. Connect StudioIpcClient & verify SHM reflects honest LIVE RNG (off/vanilla), NOT stale tapeMeta
    std::atomic<bool> pumpRun{ true };
    std::thread pumper([&]() {
        while (pumpRun.load(std::memory_order_acquire)) {
            callMain(mhMainPtr);
            ::Sleep(5U);
        }
    });
    struct PumperGuard {
        std::atomic<bool>& run;
        std::thread& th;
        studio::StudioIpcClient& c;
        ~PumperGuard() {
            c.Disconnect();
            run.store(false, std::memory_order_release);
            if (th.joinable()) th.join();
        }
    };
    studio::StudioIpcClient cli;
    {
        PumperGuard guard{ pumpRun, pumper, cli };
        EXPECT(cli.Connect(::GetCurrentProcessId()), "Test 40: StudioIpcClient connect failed: %s", cli.LastError().c_str());
        ::Sleep(30U);
        tas::TasShmBody shm{};
        EXPECT(cli.PollShm(shm), "Test 40: PollShm failed");
        EXPECT(std::string(shm.thkPreset).empty() &&
               std::string(shm.critMode) == "vanilla" &&
               std::string(shm.sweetspotMode) == "vanilla",
               "Test 40(1): Live SHM should show fresh-boot live RNG (got thk='%s' crit='%s' swsp='%s')",
               shm.thkPreset, shm.critMode, shm.sweetspotMode);

        // 2. Direct IPC `ApplyTapeRng("ut40_rng")` -> applies THK+Crit+Sweetspot to live plugins & SHM updates immediately!
        std::string applyMsg;
        EXPECT(cli.ApplyTapeRng("ut40_rng", &applyMsg), "Test 40(2): ApplyTapeRng RPC failed: %s", cli.LastError().c_str());
        ::Sleep(30U);
        EXPECT(cli.PollShm(shm), "Test 40(2): PollShm after ApplyTapeRng failed");
        {
            std::string swspNow;
            tas::SweetspotStats swSt{};
            eng.GetSweetspotSnapshot(swspNow, swSt);
            EXPECT(g_mockSvc30.thkPreset == "fatalis_p1_rv0_sequence" &&
                   g_mockSvc30.thkBody == body &&
                   g_mockSvc30.critMode == "random" &&
                   g_mockSvc30.critRate == "100" &&
                   swspNow == "always" &&
                   std::string(shm.thkPreset) == "fatalis_p1_rv0_sequence" &&
                   std::string(shm.critMode) == "random" &&
                   std::string(shm.critRate) == "100" &&
                   std::string(shm.sweetspotMode) == "always",
                   "Test 40(2): ApplyTapeRng did not apply/publish live RNG (thk='%s' crit='%s/%s' swsp='%s')",
                   shm.thkPreset, shm.critMode, shm.critRate, shm.sweetspotMode);
        }
    }

    // 3. Test per-field fallback on `Rec -r`:
    //    reset THK & Crit to default, manually set sweetspot = "never", then StartRecord("ut40_rng", true):
    //    must auto-fill THK + Crit from `ut40_rng.mtas` while PRESERVING manual sweetspot = "never"!

    g_mockSvc30.thkPreset.clear();
    g_mockSvc30.thkBody.clear();
    g_mockSvc30.thkCustomCmds.clear();
    g_mockSvc30.critMode = "vanilla";
    g_mockSvc30.critRate = "auto";
    EXPECT(eng.SetSweetspotMode("never"), "Test 40(3): set manual sweetspot never");

    EXPECT(eng.StartRecord("ut40_rng", /*viaRestart=*/true), "Test 40(3): StartRecord -r failed");
    callMain(mhMainPtr); // Processes PendingCmdKind::Restart(Record) -> ApplyTapeRngFallbackBeforeRecordOnMainThread!
    {
        std::string swspNow;
        tas::SweetspotStats swSt{};
        eng.GetSweetspotSnapshot(swspNow, swSt);
        EXPECT(g_mockSvc30.thkPreset == "fatalis_p1_rv0_sequence" &&
               g_mockSvc30.thkBody == body &&
               g_mockSvc30.critMode == "random" &&
               g_mockSvc30.critRate == "100" &&
               swspNow == "never",
               "Test 40(3): Rec -r per-field RNG fallback failed (thk='%s' crit='%s/%s' swsp='%s')",
               g_mockSvc30.thkPreset.c_str(), g_mockSvc30.critMode.c_str(),
               g_mockSvc30.critRate.c_str(), swspNow.c_str());
    }

    // 4. Stop -> restores user's pre-Record RNG profile saved BEFORE fallback auto-apply (#89):
    //    auto-filled THK/Crit revert to user's original vanilla, while user's manual sweetspot='never' stays preserved!
    EXPECT(eng.Stop(), "Test 40(4): Stop failed");
    callMain(mhMainPtr);
    {
        std::string swspAfterStop;
        tas::SweetspotStats swStAfterStop{};
        eng.GetSweetspotSnapshot(swspAfterStop, swStAfterStop);
        EXPECT(g_mockSvc30.thkPreset.empty() && g_mockSvc30.critMode == "vanilla" && swspAfterStop == "never",
               "Test 40(4): Recording stop must restore user's pre-Record RNG profile (thk='%s' crit='%s' swsp='%s')",
               g_mockSvc30.thkPreset.c_str(), g_mockSvc30.critMode.c_str(), swspAfterStop.c_str());
    }

    eng.Shutdown();
    ::DeleteFileA(tapePath.c_str());
    ::DeleteFileA(fpPath.c_str());
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] Tape [rng] pre-Record auto-apply fallback, honest live SHM RNG sync, and ApplyTapeRng IPC RPC verified!\n");
    return true;
}

bool Test_Frame0SkeletonIirResetRestartGuardAndNonMhCamera() {
    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 41: VirtualAlloc reserve failed");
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
               "Test 41: commit hook page %zu failed", i);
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
        tas::addr::kRvaSQuestPtr, tas::addr::kRvaSMhGuiPtr
    };
    for (std::uintptr_t rva : rvas) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>((exeBase + rva) & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 41: commit singleton failed");
    }
    // Commit one scratch page inside fakeExe for synthetic camera vtable / getDti / MtDTI
    constexpr std::size_t kRvaSynthDtiPage = 0x051F0000U;
    EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + kRvaSynthDtiPage), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
           "Test 41: commit synth DTI page failed");

    alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePlayer(0x16000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeLookAt(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePlLookAtCtrl(0x0400U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeUba(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePend(0x0200U, 0U);

    const auto mhMainPtr   = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto padPtr      = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto sPlayerPtr  = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr       = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto cmdCtrlPtr  = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto camSysPtr   = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr  = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sQuestPtr   = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto lookAtPtr   = reinterpret_cast<std::uintptr_t>(fakeLookAt.data());
    const auto plLookPtr   = reinterpret_cast<std::uintptr_t>(fakePlLookAtCtrl.data());
    const auto ubaPtr      = reinterpret_cast<std::uintptr_t>(fakeUba.data());
    const auto pendPtr     = reinterpret_cast<std::uintptr_t>(fakePend.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr) = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)  = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr) = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)  = sQuestPtr;
    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)            = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)               = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag)     = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)       = plPtr;

    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlLookAt)           = lookAtPtr;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlLookAtCtrl)       = plLookPtr;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlUpperBodyAdjust)  = ubaPtr;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlPendulum)         = pendPtr;

    // Wire valid self-pointers / owner pointers + DO-NOT-TOUCH sentinels
    constexpr std::uint64_t kSentVftLookAt  = 0x142A00001ULL;
    constexpr std::uint64_t kSentVftJoint   = 0x142A00002ULL;
    constexpr std::uint64_t kSentJointPtr   = 0x142A00003ULL;
    constexpr std::uint64_t kSentRefTarget  = 0x142A00009ULL;
    constexpr std::uint64_t kSentEaseVft    = 0x142A00010ULL;
    constexpr std::uint64_t kSentEaseFn     = 0x142A00011ULL;

    *reinterpret_cast<std::uint64_t*>(lookAtPtr + 0x00U)                   = kSentVftLookAt;
    *reinterpret_cast<std::uintptr_t*>(lookAtPtr + tas::addr::kOffLookAtOwner) = plPtr;
    *reinterpret_cast<std::uint32_t*>(lookAtPtr + tas::addr::kOffLookAtJointCount) = 2U;
    *reinterpret_cast<std::uint8_t*>(lookAtPtr + 0x1AE0U)                  = 1U; // initialized byte!
    for (std::uint32_t i = 0U; i < 2U; ++i) {
        const std::uintptr_t j = lookAtPtr + tas::addr::kOffLookAtJointArray +
                                 static_cast<std::size_t>(i) * tas::addr::kLookAtJointStride;
        *reinterpret_cast<std::uint64_t*>(j + 0x00U)                       = kSentVftJoint;
        *reinterpret_cast<std::uintptr_t*>(j + tas::addr::kOffCnsJointSelfPtr)  = j;
        *reinterpret_cast<std::uint64_t*>(j + 0x158U)                      = kSentJointPtr;
        *reinterpret_cast<std::uintptr_t*>(j + tas::addr::kOffCnsJointOwnerPtr) = plPtr;
        *reinterpret_cast<std::uint8_t*>(j + 0x188U)                       = 1U;
        *reinterpret_cast<std::uint32_t*>(j + 0x18CU)                      = 6U + i;
    }

    *reinterpret_cast<std::uint64_t*>(plLookPtr + 0x00U)                              = kSentVftLookAt;
    *reinterpret_cast<std::uintptr_t*>(plLookPtr + tas::addr::kOffPlLookAtCtrlOwner)  = plPtr;
    *reinterpret_cast<std::uint64_t*>(plLookPtr + 0x60U)                              = kSentEaseVft;
    *reinterpret_cast<std::uint64_t*>(plLookPtr + 0x68U)                              = kSentEaseFn;
    *reinterpret_cast<std::uintptr_t*>(plLookPtr + tas::addr::kOffPlLookAtCtrlLookAtPtr) = lookAtPtr;
    *reinterpret_cast<std::uint64_t*>(plLookPtr + 0x90U)                              = kSentRefTarget;
    *reinterpret_cast<std::uint64_t*>(plLookPtr + 0x178U)                             = kSentEaseVft;
    *reinterpret_cast<std::uint64_t*>(plLookPtr + 0x190U)                             = kSentEaseVft;

    *reinterpret_cast<std::uint32_t*>(ubaPtr + tas::addr::kOffUbaJointCount) = 2U;
    *reinterpret_cast<std::uintptr_t*>(ubaPtr + tas::addr::kOffUbaOwner)     = plPtr;
    for (std::uint32_t i = 0U; i < 2U; ++i) {
        const std::uintptr_t j = ubaPtr + tas::addr::kOffUbaJointArray +
                                 static_cast<std::size_t>(i) * tas::addr::kUbaJointStride;
        *reinterpret_cast<std::uintptr_t*>(j + tas::addr::kOffCnsJointSelfPtr)  = j;
        *reinterpret_cast<std::uintptr_t*>(j + tas::addr::kOffCnsJointOwnerPtr) = plPtr;
    }

    *reinterpret_cast<std::uint64_t*>(pendPtr + 0x00U)                      = kSentVftLookAt;
    *reinterpret_cast<std::uintptr_t*>(pendPtr + tas::addr::kOffPendOwner)  = plPtr;
    *reinterpret_cast<std::uint64_t*>(pendPtr + 0x88U)                      = kSentEaseVft;
    *reinterpret_cast<std::uint64_t*>(pendPtr + 0x90U)                      = kSentEaseFn;
    *reinterpret_cast<std::uint64_t*>(pendPtr + 0xB0U)                      = kSentEaseVft;
    *reinterpret_cast<std::uint64_t*>(pendPtr + 0xB8U)                      = kSentEaseFn;
    *reinterpret_cast<std::uint64_t*>(plPtr + 0xE550U)                      = kSentEaseVft;
    *reinterpret_cast<std::uint64_t*>(plPtr + 0xE558U)                      = kSentEaseFn;
    *reinterpret_cast<std::uint64_t*>(plPtr + 0xE578U)                      = kSentEaseVft;
    *reinterpret_cast<std::uint64_t*>(plPtr + 0xE580U)                      = kSentEaseFn;

    auto polluteSkeletonIir = [&]() {
        *reinterpret_cast<float*>(lookAtPtr + tas::addr::kOffLookAtTargetPos)     = 512.0f;
        *reinterpret_cast<std::uint32_t*>(lookAtPtr + tas::addr::kOffLookAtFlagsA)= 0x999U;
        *reinterpret_cast<float*>(lookAtPtr + tas::addr::kOffLookAtWeightA)       = 0.25f;
        *reinterpret_cast<float*>(lookAtPtr + tas::addr::kOffLookAtBlend)         = 0.85f;
        for (std::uint32_t i = 0U; i < 2U; ++i) {
            const std::uintptr_t j = lookAtPtr + tas::addr::kOffLookAtJointArray +
                                     static_cast<std::size_t>(i) * tas::addr::kLookAtJointStride;
            *reinterpret_cast<float*>(j + tas::addr::kOffCnsJointSpeed)           = 0.5f;
            *reinterpret_cast<float*>(j + tas::addr::kOffCnsJointWeight)          = 0.3f;
            auto* q = reinterpret_cast<float*>(j + tas::addr::kOffCnsJointCurQuat);
            q[0] = 0.12f; q[1] = -0.05f; q[2] = 0.03f; q[3] = 0.99f;
        }
        *reinterpret_cast<float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlEaseCur)       = 0.7f;
        *reinterpret_cast<std::uint32_t*>(plLookPtr + tas::addr::kOffPlLookAtCtrlDistD0)= 123U;
        *reinterpret_cast<float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlOverrideTimer) = 4.2f;
        *reinterpret_cast<float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlOverridePos)   = 999.0f;
        *reinterpret_cast<float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlBlend1D0)      = 0.6f;
        for (std::uint32_t i = 0U; i < 2U; ++i) {
            const std::uintptr_t j = ubaPtr + tas::addr::kOffUbaJointArray +
                                     static_cast<std::size_t>(i) * tas::addr::kUbaJointStride;
            auto* q = reinterpret_cast<float*>(j + tas::addr::kOffCnsJointCurQuat);
            q[0] = 0.08f; q[1] = 0.04f; q[2] = -0.02f; q[3] = 0.99f;
        }
        *reinterpret_cast<float*>(pendPtr + tas::addr::kOffPendBobPos)            = 7034.79f;
        *reinterpret_cast<float*>(pendPtr + tas::addr::kOffPendEase2Cur)          = 12.0f;
        *reinterpret_cast<std::uint8_t*>(pendPtr + tas::addr::kOffPendFlagsD8)    = 0U;
        *reinterpret_cast<float*>(pendPtr + tas::addr::kOffPendLengthF0)          = 99.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlPendEaseACur)          = 0.75f;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlPendFlagA)      = 1U;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlPendFlagB)      = 1U;
    };

    g_mockBiq37 = MockBiqLoadoutState{};
    g_mockBiq37.status.ready           = 1U;
    g_mockBiq37.status.enabled         = 1U;
    g_mockBiq37.status.characterLinked = 1U;
    g_mockBiq37.status.startupReady    = 1U;
    g_mockBiq37.status.stage           = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    BetterINQ_ApiV1 biqApi{};
    biqApi.structSize       = sizeof(BetterINQ_ApiV1);
    biqApi.version          = BETTERINQ_API_VERSION_1;
    biqApi.Release          = &MockBiq37_Release;
    biqApi.GetStatus        = &MockBiq37_GetStatus;
    biqApi.GetCommandStatus = &MockBiq37_GetCommandStatus;
    biqApi.RequestRestart   = &MockBiq37_RequestRestart;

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

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&host, 1U), "Test 41: Init failed");
    eng.AttachCustomBetterInqForTest(biqApi, 410ULL);

    const std::string tapePath = eng.GetTasDirectory() + "\\ut41_skel.mtas";
    const std::string fpPath   = eng.GetTasDirectory() + "\\ut41_skel.fp.bin";
    ::DeleteFileA(tapePath.c_str());
    ::DeleteFileA(fpPath.c_str());

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmd  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto finishMockRestart = [&]() {
        g_mockBiq37.status.loading      = 1U;
        g_mockBiq37.status.restartStage = 0;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        callMain(mhMainPtr); // WaitingLeave -> WaitingControl
        g_mockBiq37.status.loading = 0U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        callCmd(cmdCtrlPtr);
        callMain(mhMainPtr); // Latches F0 Sync Barrier!
    };

    // --- Part A: Positive F0 reset of cpLookAt, uCnsLookAtJoint, cpPlLookAtController, cpUpperBodyAdjust, cpPendulum ---
    polluteSkeletonIir();
    EXPECT(eng.StartRecord("ut41_skel", /*viaRestart=*/true), "Test 41(A): StartRecord -r failed");
    callMain(mhMainPtr); // IssueRequest -> WaitingLeave
    finishMockRestart();

    {
        const std::uintptr_t j0 = lookAtPtr + tas::addr::kOffLookAtJointArray;
        const auto* q0 = reinterpret_cast<const float*>(j0 + tas::addr::kOffCnsJointCurQuat);
        const std::uintptr_t u0 = ubaPtr + tas::addr::kOffUbaJointArray;
        const auto* uq0 = reinterpret_cast<const float*>(u0 + tas::addr::kOffCnsJointCurQuat);
        EXPECT(*reinterpret_cast<const float*>(lookAtPtr + tas::addr::kOffLookAtTargetPos) == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(lookAtPtr + tas::addr::kOffLookAtFlagsA) == 0x800U &&
               *reinterpret_cast<const std::uint32_t*>(lookAtPtr + tas::addr::kOffLookAtMinAngA) == 0x3AE4C389U &&
               *reinterpret_cast<const float*>(lookAtPtr + tas::addr::kOffLookAtWeightA) == 1.0f &&
               *reinterpret_cast<const float*>(lookAtPtr + tas::addr::kOffLookAtBlend) == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(j0 + tas::addr::kOffCnsJointSpeed) == 0x3CA3D70AU &&
               q0[0] == 0.0f && q0[1] == 0.0f && q0[2] == 0.0f && q0[3] == 1.0f,
               "Test 41(A): cpLookAt / uCnsLookAtJoint did not snap cleanly to ctor defaults!");
        EXPECT(*reinterpret_cast<const float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlEaseCur) == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(plLookPtr + tas::addr::kOffPlLookAtCtrlDistD0) == 0x7F7FFFFFU &&
               *reinterpret_cast<const float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlOverrideTimer) == 0.0f &&
               *reinterpret_cast<const float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlOverridePos) == 0.0f &&
               *reinterpret_cast<const float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlBlend1D0) == 0.0f,
               "Test 41(A): cpPlLookAtController did not reset cleanly to ctor defaults!");
        EXPECT(uq0[0] == 0.0f && uq0[1] == 0.0f && uq0[2] == 0.0f && uq0[3] == 1.0f,
               "Test 41(A): cpUpperBodyAdjust / uCnsUBAdJoint curQuat did not snap to identity!");
        EXPECT(*reinterpret_cast<const float*>(pendPtr + tas::addr::kOffPendBobPos) == 0.0f &&
               *reinterpret_cast<const float*>(pendPtr + tas::addr::kOffPendEase2Cur) == 45.0f &&
               *reinterpret_cast<const std::uint8_t*>(pendPtr + tas::addr::kOffPendFlagsD8) == 1U &&
               *reinterpret_cast<const float*>(pendPtr + tas::addr::kOffPendLengthF0) == 200.0f &&
               *reinterpret_cast<const float*>(plPtr + tas::addr::kOffPlPendEaseACur) == 0.0f &&
               *reinterpret_cast<const std::uint8_t*>(plPtr + tas::addr::kOffPlPendFlagA) == 0U &&
               *reinterpret_cast<const std::uint8_t*>(plPtr + tas::addr::kOffPlPendFlagB) == 0U,
               "Test 41(A): cpPendulum / uHuman pendulum eases did not reset cleanly!");
        // Verify ALL DO-NOT-TOUCH sentinels are intact!
        EXPECT(*reinterpret_cast<const std::uint64_t*>(lookAtPtr + 0x00U) == kSentVftLookAt &&
               *reinterpret_cast<const std::uint8_t*>(lookAtPtr + 0x1AE0U) == 1U &&
               *reinterpret_cast<const std::uint64_t*>(j0 + 0x00U) == kSentVftJoint &&
               *reinterpret_cast<const std::uint64_t*>(j0 + 0x158U) == kSentJointPtr &&
               *reinterpret_cast<const std::uint64_t*>(plLookPtr + 0x60U) == kSentEaseVft &&
               *reinterpret_cast<const std::uint64_t*>(plLookPtr + 0x90U) == kSentRefTarget &&
               *reinterpret_cast<const std::uint64_t*>(plLookPtr + 0x178U) == kSentEaseVft &&
               *reinterpret_cast<const std::uint64_t*>(pendPtr + 0x88U) == kSentEaseVft &&
               *reinterpret_cast<const std::uint64_t*>(pendPtr + 0xB0U) == kSentEaseVft &&
               *reinterpret_cast<const std::uint64_t*>(plPtr + 0xE550U) == kSentEaseVft &&
               *reinterpret_cast<const std::uint64_t*>(plPtr + 0xE578U) == kSentEaseVft,
               "Test 41(A): Sentinel vtable / refcounted pointer / initialized flag was overwritten!");
    }

    // Record 2 frames then stop so `ut41_skel` has frames for RerunTo guard test
    callMain(mhMainPtr);
    callMain(mhMainPtr);
    EXPECT(eng.Stop(), "Test 41(A): Stop failed");
    callMain(mhMainPtr);

    // --- Part B: Negative owner/self-pointer guard rejects forged skeleton buffers ---
    polluteSkeletonIir();
    *reinterpret_cast<std::uintptr_t*>(lookAtPtr + tas::addr::kOffLookAtOwner)           = 0x12345678ULL;
    *reinterpret_cast<std::uintptr_t*>(plLookPtr + tas::addr::kOffPlLookAtCtrlLookAtPtr) = 0x12345678ULL;
    *reinterpret_cast<std::uintptr_t*>(ubaPtr + tas::addr::kOffUbaOwner)                 = 0x12345678ULL;
    *reinterpret_cast<std::uintptr_t*>(pendPtr + tas::addr::kOffPendOwner)               = 0x12345678ULL;

    EXPECT(eng.StartPlay("ut41_skel", /*viaRestart=*/true), "Test 41(B): StartPlay -r failed");
    callMain(mhMainPtr);
    finishMockRestart();
    EXPECT(*reinterpret_cast<const float*>(lookAtPtr + tas::addr::kOffLookAtTargetPos) == 512.0f &&
           *reinterpret_cast<const float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlOverrideTimer) == 4.2f &&
           *reinterpret_cast<const float*>(ubaPtr + tas::addr::kOffUbaJointArray + tas::addr::kOffCnsJointCurQuat) == 0.08f &&
           *reinterpret_cast<const float*>(pendPtr + tas::addr::kOffPendBobPos) == 7034.79f &&
           *reinterpret_cast<const float*>(plPtr + tas::addr::kOffPlPendEaseACur) == 0.75f,
           "Test 41(B): Pointer guard failed — forged skeleton component buffer was modified!");
    EXPECT(eng.Stop(), "Test 41(B): Stop failed");
    callMain(mhMainPtr);

    // --- Part C: Mid-flight Restart/RerunTo/Verify10 double-click guard ---
    g_mockBiq37.restartCount = 0U;
    EXPECT(eng.RerunTo(1U, true, 66845U), "Test 41(C): Initial RerunTo failed");
    callMain(mhMainPtr); // IssueRequest -> RequestRestart (#1) -> WaitingLeave
    EXPECT(g_mockBiq37.restartCount == 1U && eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 41(C): Initial RerunTo did not enter Restarting (cnt=%u)", g_mockBiq37.restartCount);

    // Simulate user double-clicking RerunTo / Play -r / Verify10 while Restarting is in-flight!
    EXPECT(eng.RerunTo(1U, true, 66845U), "Test 41(C): Queue duplicate RerunTo");
    EXPECT(eng.StartPlay("ut41_skel", /*viaRestart=*/true), "Test 41(C): Queue duplicate StartPlay -r");
    EXPECT(eng.StartVerify10("ut41_skel", 66845U, 2U), "Test 41(C): Queue duplicate Verify10");
    callMain(mhMainPtr);
    EXPECT(g_mockBiq37.restartCount == 1U && eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 41(C): Mid-flight duplicate Restart/RerunTo/Verify10 clobbered active restart (cnt=%u mode=%u)!",
           g_mockBiq37.restartCount, static_cast<unsigned>(eng.GetStatusSnapshot().mode));
    finishMockRestart();
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing,
           "Test 41(C): Original RerunTo did not finish cleanly after ignoring duplicates!");
    EXPECT(eng.Stop(), "Test 41(C): Stop failed");
    callMain(mhMainPtr);

    // --- Part D: Telemetry guard skips uMhCamera-only fields on non-uMhCamera cutscene/taxi cameras ---
    {
        const std::uintptr_t synthPage  = exeBase + kRvaSynthDtiPage;
        const std::uintptr_t vftAddr    = synthPage + 0x000U;
        const std::uintptr_t getDtiAddr = synthPage + 0x100U;
        const std::uintptr_t dtiAddr    = synthPage + 0x200U;
        const std::uintptr_t nameDemo   = synthPage + 0x300U;
        const std::uintptr_t nameMhCam  = synthPage + 0x340U;
        std::memcpy(reinterpret_cast<char*>(nameDemo),  "uCameraDemo", 12U);
        std::memcpy(reinterpret_cast<char*>(nameMhCam), "uMhCamera",   10U);
        // Emit `lea rax, [rip + disp32]; ret` at getDtiAddr returning dtiAddr
        auto* code = reinterpret_cast<std::uint8_t*>(getDtiAddr);
        const std::int32_t disp = static_cast<std::int32_t>(static_cast<std::intptr_t>(dtiAddr) -
                                                            static_cast<std::intptr_t>(getDtiAddr + 7U));
        code[0] = 0x48U; code[1] = 0x8DU; code[2] = 0x05U;
        std::memcpy(code + 3U, &disp, 4U);
        code[7] = 0xC3U;
        *reinterpret_cast<std::uintptr_t*>(vftAddr + 0x20U) = getDtiAddr;
        *reinterpret_cast<std::uintptr_t*>(dtiAddr + 0x08U) = nameDemo;
        *reinterpret_cast<std::uintptr_t*>(dtiAddr + 0x20U) = 0U;

        *reinterpret_cast<std::uintptr_t*>(camUnitPtr + 0x00U)               = vftAddr;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamEyePos)     = 11.5f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamLookAtPos)  = 22.5f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPitch)      = 1.25f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamYaw)        = -0.75f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamForward)    = 0.5f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamSpringCur)  = 99.0f;

        tas::TasTelemetrySnapshot snapDemo{};
        EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 0U, 0U, 0U, snapDemo), "Test 41(D1): CollectTelemetrySEH failed");
        EXPECT(snapDemo.hasCamera == 1U &&
               snapDemo.camEyePos[0] == 11.5f && snapDemo.camLookAtPos[0] == 22.5f &&
               snapDemo.camPitch == 0.0f && snapDemo.camYaw == 0.0f &&
               snapDemo.diag.camFwd[0] == 0.0f && snapDemo.diag.camSpringPos[0] == 0.0f,
               "Test 41(D1): Non-uMhCamera DTI ('uCameraDemo') leaked uMhCamera-only fields (pitch=%.2f fwd=%.2f)!",
               snapDemo.camPitch, snapDemo.diag.camFwd[0]);

        // Now switch DTI name to "uMhCamera" -> uMhCamera-specific fields MUST be read!
        *reinterpret_cast<std::uintptr_t*>(dtiAddr + 0x08U) = nameMhCam;
        tas::TasTelemetrySnapshot snapMh{};
        EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 0U, 0U, 0U, snapMh), "Test 41(D2): CollectTelemetrySEH failed");
        EXPECT(snapMh.hasCamera == 1U && snapMh.camPitch == 1.25f && snapMh.camYaw == -0.75f &&
               snapMh.diag.camFwd[0] == 0.5f && snapMh.diag.camSpringPos[0] == 99.0f,
               "Test 41(D2): Genuine uMhCamera DTI failed to read pitch/yaw/diag (pitch=%.2f fwd=%.2f)!",
               snapMh.camPitch, snapMh.diag.camFwd[0]);
    }

    eng.Shutdown();
    ::DeleteFileA(tapePath.c_str());
    ::DeleteFileA(fpPath.c_str());
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] Frame-0 skeleton IIR reset (cpLookAt/cpPlLookAtController/cpUpperBodyAdjust/cpPendulum), mid-flight restart guard, and non-uMhCamera telemetry guard verified!\n");
    return true;
}
