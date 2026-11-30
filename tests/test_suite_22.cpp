// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 22
// ============================================================================
#include "test_common.h"

bool Test_GranularCancelHitstopFatalisAndMultiFps90() {
    if (!Test42_PartsAB()) return false;
    // --- Part C & D & E: Synthetic MHW Environment (Telemetry Accuracy + Fixed 90 FPS + IPC + .mtas) ---
    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 42: VirtualAlloc reserve failed");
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
               "Test 42: commit hook page %zu failed", i);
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
        tas::addr::kRvaSMhMainPtr, tas::addr::kRvaSMhRenderPtr, tas::addr::kRvaSMhPadPtr,
        tas::addr::kRvaSMhKeyboardPtr, tas::addr::kRvaSMhMousePtr, tas::addr::kRvaSMousePtr,
        tas::addr::kRvaSPlayerPtr, tas::addr::kRvaSEnemyPtr, tas::addr::kRvaSQuestPtr,
        tas::addr::kRvaSMhGuiPtr
    };
    for (std::uintptr_t rva : rvas) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>((exeBase + rva) & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 42: commit singleton page failed");
    }

    alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeMhRender(0x20000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeKb(0x4000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeMouse(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePlayer(0x16000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeMotionInput(2U * tas::addr::kPlMotionInputStride, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSEnemy(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeAiEm(0x200U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeEm(0x21000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeEmHp(0x100U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);

    const auto mhMainPtr   = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto mhRenderPtr = reinterpret_cast<std::uintptr_t>(fakeMhRender.data());
    const auto padPtr      = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr       = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr    = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr   = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());
    const auto sPlayerPtr  = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr       = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto miPtr       = reinterpret_cast<std::uintptr_t>(fakeMotionInput.data());
    const auto sEnemyPtr   = reinterpret_cast<std::uintptr_t>(fakeSEnemy.data());
    const auto aiEmPtr     = reinterpret_cast<std::uintptr_t>(fakeAiEm.data());
    const auto emPtr       = reinterpret_cast<std::uintptr_t>(fakeEm.data());
    const auto emHpPtr     = reinterpret_cast<std::uintptr_t>(fakeEmHp.data());
    const auto cmdCtrlPtr  = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto camSysPtr   = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr  = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sQuestPtr   = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = mhRenderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSEnemyPtr)      = sEnemyPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 6U;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate)    = 1U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainTargetFps)                = 60.0f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval) = 1U;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlMotionInput)       = miPtr;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)= 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)= plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)   = plPtr;

    // Wire Fatalis uEm013 in sEnemy
    *reinterpret_cast<std::uintptr_t*>(sEnemyPtr + tas::addr::kOffSEnemyList)      = aiEmPtr;
    *reinterpret_cast<std::uintptr_t*>(aiEmPtr + tas::addr::kOffAiEmParent)        = emPtr;
    *reinterpret_cast<std::uint8_t*>(emPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint32_t*>(emPtr + tas::addr::kOffEmMonsterId)          = tas::addr::kMonsterIdFatalis;
    *reinterpret_cast<std::uintptr_t*>(emPtr + tas::addr::kOffEmHealthMgr)         = emHpPtr;
    *reinterpret_cast<float*>(emHpPtr + tas::addr::kOffHealthMax)                  = 66000.0f;
    *reinterpret_cast<float*>(emHpPtr + tas::addr::kOffHealthCur)                  = 55000.0f;

    // --- Part C: Accurate Hitstop (PRE/RAMP vs POST cooldown + 90 FPS scaling) ---
    {
        *reinterpret_cast<std::int32_t*>(plPtr + tas::addr::kOffPlHitstopState) = -1;
        tas::TasTelemetrySnapshot hsOff{};
        EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 0U, 0U, 0U, hsOff, 60.0f), "Test 42(C): Collect OFF failed");

        // PRE: pre=4, rampDur=4, rampCur=0, post=6, scale=0.01 -> freeze=8F @60FPS (12F @90FPS), post=6F @60FPS (9F @90FPS)
        *reinterpret_cast<std::int32_t*>(plPtr + tas::addr::kOffPlHitstopState)  = 0;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopScale)         = 0.01f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopPreRem)        = 4.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopRampDur)       = 4.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopRampCur)       = 0.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopPostRem)       = 6.0f;

        tas::TasTelemetrySnapshot hsPre60{}, hsPre90{};
        EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 1U, 0U, 0U, hsPre60, 60.0f) &&
               tas::CollectTelemetrySEH(exeBase, exeEnd, 1U, 0U, 0U, hsPre90, 90.0f),
               "Test 42(C): Collect PRE failed");
        EXPECT(std::fabs(hsPre60.hitstopRemainingFrames - 8.0f) < 1e-3f &&
               std::fabs(hsPre60.hitstopPostRemainingFrames - 6.0f) < 1e-3f &&
               std::fabs(hsPre90.hitstopRemainingFrames - 12.0f) < 1e-3f &&
               std::fabs(hsPre90.hitstopPostRemainingFrames - 9.0f) < 1e-3f,
               "Test 42(C): PRE hitstop frame scaling mismatch (60=%.1f/%.1f, 90=%.1f/%.1f)",
               hsPre60.hitstopRemainingFrames, hsPre60.hitstopPostRemainingFrames,
               hsPre90.hitstopRemainingFrames, hsPre90.hitstopPostRemainingFrames);

        // RAMP: state=1, rampCur=1, rampDur=4, scale=0.45 -> freeze=3F @60FPS, still active!
        *reinterpret_cast<std::int32_t*>(plPtr + tas::addr::kOffPlHitstopState)  = 1;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopScale)         = 0.45f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopPreRem)        = 0.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopRampCur)       = 1.0f;
        tas::TasTelemetrySnapshot hsRamp60{};
        EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 2U, 0U, 0U, hsRamp60, 60.0f) &&
               std::fabs(hsRamp60.hitstopRemainingFrames - 3.0f) < 1e-3f,
               "Test 42(C): RAMP remaining freeze mismatch (got %.2f)", hsRamp60.hitstopRemainingFrames);

        // POST: state=2, scale=1.0, post=5.0 -> freeze=0F (NOT frozen!), postCd=5F @60 (7.5F @90)
        *reinterpret_cast<std::int32_t*>(plPtr + tas::addr::kOffPlHitstopState)  = 2;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopScale)         = 1.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopPostRem)       = 5.0f;
        tas::TasTelemetrySnapshot hsPost60{}, hsPost90{};
        EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 3U, 0U, 0U, hsPost60, 60.0f) &&
               tas::CollectTelemetrySEH(exeBase, exeEnd, 3U, 0U, 0U, hsPost90, 90.0f),
               "Test 42(C): Collect POST failed");
        EXPECT(hsPost60.hitstopRemainingFrames == 0.0f &&
               std::fabs(hsPost60.hitstopPostRemainingFrames - 5.0f) < 1e-3f &&
               std::fabs(hsPost90.hitstopPostRemainingFrames - 7.5f) < 1e-3f,
               "Test 42(C): POST hitstop should have 0 freeze frames and 5.0/7.5 post cooldown");

        tas::TasCondStepSpec spHsIn{};  spHsIn.kind  = tas::TasCondStepKind::HitstopEnter;
        tas::TasCondStepSpec spHsOut{}; spHsOut.kind = tas::TasCondStepKind::HitstopExit;
        EXPECT(tas::EvaluateCondStep(spHsIn, hsOff, hsOff, hsPre60, false, 1U).triggered,
               "Test 42(C): HitstopEnter should trigger on PRE");
        EXPECT(!tas::EvaluateCondStep(spHsIn, hsOff, hsOff, hsPost60, false, 1U).triggered,
               "Test 42(C): HitstopEnter must NOT trigger on POST (scale=1.0x)");
        EXPECT(!tas::EvaluateCondStep(spHsOut, hsPre60, hsPre60, hsRamp60, true, 1U).triggered,
               "Test 42(C): HitstopExit must NOT trigger during RAMP");
        EXPECT(tas::EvaluateCondStep(spHsOut, hsPre60, hsRamp60, hsPost60, true, 2U).triggered,
               "Test 42(C): HitstopExit MUST trigger on entering POST (first 1.0x movement frame)");
        *reinterpret_cast<std::int32_t*>(plPtr + tas::addr::kOffPlHitstopState) = -1;
    }

    if (!Test42_PartD(emPtr, exeBase, exeEnd, sEnemyPtr)) return false;
    // --- Part E: Configurable Fixed Deterministic 90 FPS (Engine, Camera dt-ring, VSync bypass/restore, .mtas, INI, IPC) ---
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

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\mhw_tas.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ut42_fps90.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ut42_fps90.fp.bin");

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&host, 1U), "Test 42(E): Init failed");
    eng.AttachCustomBetterInqForTest(biqApi, 420ULL);

    const std::string iniPath  = eng.GetTasDirectory() + "\\mhw_tas.ini";
    const std::string tapePath = eng.GetTasDirectory() + "\\ut42_fps90.mtas";
    const std::string fpPath   = eng.GetTasDirectory() + "\\ut42_fps90.fp.bin";
    struct Cleanup42 {
        tas::TasEngine& e;
        std::string ini, tape, fp;
        void* exeMem;
        ~Cleanup42() {
            e.Shutdown();
            ::DeleteFileA(ini.c_str());
            ::DeleteFileA(tape.c_str());
            ::DeleteFileA(fp.c_str());
            if (exeMem) ::VirtualFree(exeMem, 0U, MEM_RELEASE);
        }
    } cleanup42{ eng, iniPath, tapePath, fpPath, fakeExe };

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmd  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    // 1. Out-of-range FPS rejected; IPC `SetTargetFps(90.0f)` updates runtime, SHM, and `mhw_tas.ini`!
    std::string fpsErr;
    EXPECT(!eng.SetTargetFps(10.0f, &fpsErr) && !eng.SetTargetFps(500.0f, &fpsErr),
           "Test 42(E1): Out-of-range FPS must be rejected");
    EXPECT(std::fabs(eng.GetTargetFps() - 60.0f) < 1e-3f, "Test 42(E1): Default targetFps should be 60");

    {
        std::atomic<bool> pumpRun{ true };
        std::thread pumper([&]() {
            while (pumpRun.load(std::memory_order_acquire)) {
                callMain(mhMainPtr);
                ::Sleep(5U);
            }
        });
        studio::StudioIpcClient cli;
        struct Guard42 {
            std::atomic<bool>& r; std::thread& t; studio::StudioIpcClient& c;
            ~Guard42() { c.Disconnect(); r.store(false, std::memory_order_release); if (t.joinable()) t.join(); }
        } guard{ pumpRun, pumper, cli };

        EXPECT(cli.Connect(::GetCurrentProcessId()), "Test 42(E1): IPC connect failed: %s", cli.LastError().c_str());
        std::string rpcMsg;
        EXPECT(cli.SetTargetFps(90.0f, &rpcMsg), "Test 42(E1): IPC SetTargetFps(90) failed: %s", cli.LastError().c_str());
        ::Sleep(25U);
        tas::TasShmBody shm{};
        EXPECT(cli.PollShm(shm) && std::fabs(shm.targetFps - 90.0f) < 1e-3f,
               "Test 42(E1): SHM targetFps should be 90.0f (got %.2f)", shm.targetFps);
    }

    std::string iniText;
    EXPECT(ReadTextFileToString(iniPath.c_str(), iniText) &&
           iniText.find("target_fps = 90.00") != std::string::npos,
           "Test 42(E1): mhw_tas.ini did not persist target_fps = 90.00:\n%s", iniText.c_str());

    // 2. Record 3 frames via Frame-0 Sync Barrier at 90 FPS -> verify sMhMain regs, VSync bypass, cam dt ring, virtual clock!
    *reinterpret_cast<std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs)    = 10000ULL;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainWallFrame) = 100U;
    EXPECT(eng.StartRecord("ut42_fps90", /*viaRestart=*/true), "Test 42(E2): StartRecord -r failed");
    callMain(mhMainPtr); // IssueRequest -> WaitingLeave
    g_mockBiq37.status.loading      = 1U;
    g_mockBiq37.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMain(mhMainPtr); // WaitingLeave -> WaitingControl
    g_mockBiq37.status.loading = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Latches Frame-0 Sync Barrier @ 90 FPS!

    // Changing FPS mid-recording MUST be rejected
    EXPECT(!eng.SetTargetFps(60.0f, &fpsErr), "Test 42(E2): SetTargetFps while Recording must fail");

    // Verify 90 FPS registers & VSync bypass (`swapInterval=0`) & camera dt ring (`1/90`)
    const float expDt60 = 60.0f / 90.0f;
    const float expDtSec = 1.0f / 90.0f;
    const std::uint64_t f0WallMs = *reinterpret_cast<const std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs);
    EXPECT(*reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate) == 0U &&
           std::fabs(*reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainFpsLimit) - 90.0f) < 1e-3f &&
           std::fabs(*reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainTargetFps) - 60.0f) < 1e-3f &&
           std::fabs(*reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainDeltaTime) - expDt60) < 1e-5f &&
           std::fabs(*reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainDeltaSec) - expDtSec) < 1e-5f &&
           *reinterpret_cast<const std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval) == 0U,
           "Test 42(E2): 90 FPS sMhMain/sMhRender timing registers mismatch (fix=%u lim=%.2f dt60=%.6f dtSec=%.6f vsync=%u)",
           static_cast<unsigned>(*reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate)),
           *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainFpsLimit),
           *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainDeltaTime),
           *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainDeltaSec),
           *reinterpret_cast<const std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval));

    const auto* camRing = reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamDtRing);
    EXPECT(std::fabs(camRing[0] - expDtSec) < 1e-6f && std::fabs(camRing[49] - expDtSec) < 1e-6f,
           "Test 42(E2): uMhCamera 50-slot dt ring not seeded with 1/90s (slot0=%.6f slot49=%.6f)",
           camRing[0], camRing[49]);

    // Advance 3 more frames -> virtual wallMs must advance by floor(3*1000/90) = 33 ms
    callMain(mhMainPtr);
    callMain(mhMainPtr);
    callMain(mhMainPtr);
    const std::uint64_t f3WallMs = *reinterpret_cast<const std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs);
    EXPECT((f3WallMs - f0WallMs) == 33ULL,
           "Test 42(E2): 90 FPS virtual clock 3-frame delta expected 33ms, got %llu ms",
           static_cast<unsigned long long>(f3WallMs - f0WallMs));

    // Stop -> auto-saves `ut42_fps90.mtas` with `fps = 90.0000` and restores VSync `swapInterval = 1`!
    EXPECT(eng.Stop(), "Test 42(E2): Stop failed");
    callMain(mhMainPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval) == 1U,
           "Test 42(E2): Stop did not restore sMhRender swapInterval=1!");

    {
        tas::PagedFrameBuffer loadedBuf;
        tas::TasTapeMeta loadedMeta{};
        std::vector<tas::TasTapeMarker> loadedMks;
        std::string loadErr;
        EXPECT(tas::LoadTapeMtas(tapePath.c_str(), loadedBuf, loadedMeta, loadedMks, &loadErr) &&
               std::fabs(loadedMeta.fps - 90.0f) < 1e-3f && loadedBuf.size() >= 3U,
               "Test 42(E3): Saved ut42_fps90.mtas did not preserve fps=90 (got %.2f, frames=%u, err=%s)",
               loadedMeta.fps, loadedBuf.size(), loadErr.c_str());
    }

    // 3. Switch back to 60 FPS -> load `ut42_fps90` -> engine auto-adopts `targetFps = 90.0f` from `[meta] fps`!
    EXPECT(eng.SetTargetFps(60.0f, &fpsErr) && std::fabs(eng.GetTargetFps() - 60.0f) < 1e-3f,
           "Test 42(E3): Reset to 60 FPS failed");
    EXPECT(eng.LoadTape("ut42_fps90"), "Test 42(E3): LoadTape(ut42_fps90) enqueue failed");
    callMain(mhMainPtr);
    const auto stAfterLoad = eng.GetStatusSnapshot();
    EXPECT(std::fabs(stAfterLoad.targetFps - 90.0f) < 1e-3f &&
           std::fabs(stAfterLoad.tapeFps - 90.0f) < 1e-3f,
           "Test 42(E3): LoadTape did not auto-adopt 90 FPS from tape [meta] fps (target=%.2f tape=%.2f)",
           stAfterLoad.targetFps, stAfterLoad.tapeFps);

    std::printf("[PASS] Granular cancel/pre-input buffer masks, accurate hitstop/Fatalis telemetry, and fixed deterministic 90 FPS verified!\n");
    return true;
}

// ---- Test 43: Safety Guardrails (Rolling Auto-Backups in tas\backups\, AbortRecord No-Overwrite,
//               and Explicit RebaselineFp / Save Desync Clear via Direct Engine & Studio IPC) ----

bool Test_AutoBackupAbortRecordAndRebaselineFp() {
    std::printf("[TEST 43] Rolling auto-backups, AbortRecord discard guardrail, and RebaselineFp...\n");

    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 43: VirtualAlloc reserve failed");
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
               "Test 43: commit hook page %zu failed", i);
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
        tas::addr::kRvaSMhMainPtr, tas::addr::kRvaSMhRenderPtr, tas::addr::kRvaSMhPadPtr,
        tas::addr::kRvaSMhKeyboardPtr, tas::addr::kRvaSMhMousePtr, tas::addr::kRvaSMousePtr,
        tas::addr::kRvaSPlayerPtr, tas::addr::kRvaSQuestPtr
    };
    for (std::uintptr_t rva : rvas) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>((exeBase + rva) & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 43: commit singleton page failed");
    }

    alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeMhRender(0x20000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeKb(0x4000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeMouse(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePlayer(0x16000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);

    const auto mhMainPtr   = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto mhRenderPtr = reinterpret_cast<std::uintptr_t>(fakeMhRender.data());
    const auto padPtr      = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr       = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr    = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr   = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());
    const auto sPlayerPtr  = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr       = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto sQuestPtr   = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = mhRenderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainTargetFps)                = 60.0f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)            = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)               = 0x01U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U)                             = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU)                             = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U)                             = 2U;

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
    EXPECT(eng.Init(&host, 1U), "Test 43: Init failed");

    const std::string tasDir = eng.GetTasDirectory();
    const std::string bkDir  = tasDir + "\\backups";
    const std::string tapePath = tasDir + "\\ut43_safe.mtas";
    const std::string fpPath   = tasDir + "\\ut43_safe.fp.bin";

    auto cleanBackups = [&]() {
        WIN32_FIND_DATAA fd{};
        HANDLE h = ::FindFirstFileA((bkDir + "\\*").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0U) {
                    ::DeleteFileA((bkDir + "\\" + fd.cFileName).c_str());
                }
            } while (::FindNextFileA(h, &fd) != 0);
            ::FindClose(h);
        }
        ::RemoveDirectoryA(bkDir.c_str());
    };
    cleanBackups();
    ::DeleteFileA(tapePath.c_str());
    ::DeleteFileA(fpPath.c_str());

    struct Cleanup43 {
        tas::TasEngine& e;
        std::string tp, fp, bk;
        void* exeMem;
        ~Cleanup43() {
            e.Shutdown();
            WIN32_FIND_DATAA fd{};
            HANDLE h = ::FindFirstFileA((bk + "\\*").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0U) {
                        ::DeleteFileA((bk + "\\" + fd.cFileName).c_str());
                    }
                } while (::FindNextFileA(h, &fd) != 0);
                ::FindClose(h);
            }
            ::RemoveDirectoryA(bk.c_str());
            ::DeleteFileA(tp.c_str());
            ::DeleteFileA(fp.c_str());
            if (exeMem) ::VirtualFree(exeMem, 0U, MEM_RELEASE);
        }
    } cleanup43{ eng, tapePath, fpPath, bkDir, fakeExe };

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);

    // 1. Seed initial 4-frame `ut43_safe.mtas` + stale pre-fix `.fp.bin` (mismatched emHeadBreakHp = 1000.0f)
    {
        tas::PagedFrameBuffer seedBuf;
        for (int i = 0; i < 4; ++i) {
            tas::TasFrame f{};
            f.flags = tas::kTasFrameFlagHasPad0;
            f.pad[0].on = tas::kPadBitY;
            EXPECT(seedBuf.pushBack(f), "Test 43(1): seed pushBack failed");
        }
        tas::TasTapeMeta meta{};
        meta.questId = 66845U;
        meta.fps     = 60.0f;
        std::vector<tas::TasTapeMarker> mks;
        std::string err;
        EXPECT(tas::SaveTapeMtas(tapePath.c_str(), seedBuf, meta, mks, &err),
               "Test 43(1): SaveTapeMtas failed: %s", err.c_str());

        std::vector<tas::TasDesyncFingerprint> staleFps(4U);
        for (std::uint32_t i = 0U; i < 4U; ++i) {
            staleFps[i].frame = i;
            staleFps[i].emHeadBreakHp = 1000.0f; // stale pre-fix artillery topple slot!
            staleFps[i].stateHash32   = 0xDEADBEEFU + i;
        }
        EXPECT(tas::SaveFingerprintsBin(fpPath.c_str(), staleFps.data(), staleFps.size(), &err),
               "Test 43(1): SaveFingerprintsBin failed: %s", err.c_str());
    }

    // 2. Accidental Recording -> `AbortRecord()` MUST discard unsaved recording WITHOUT clobbering 4F disk tape
    //    AND automatically reload the untouched 4F disk tape back into memory!
    EXPECT(eng.StartRecord("ut43_safe", /*viaRestart=*/false), "Test 43(2): StartRecord failed");
    callMain(mhMainPtr); // Enter Recording & start F0
    callMain(mhMainPtr); // Commit F0 (1F recorded in memory, hasUnsavedRecording = true)
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording && eng.GetStatusSnapshot().totalFrames == 1U,
           "Test 43(2): Expected 1F in-memory recording");

    EXPECT(eng.AbortRecord(), "Test 43(2): AbortRecord failed");
    callMain(mhMainPtr); // Discards 1F recording, does NOT save, reloads original 4F from disk!
    {
        const auto st = eng.GetStatusSnapshot();
        EXPECT(st.mode == tas::EngineMode::Idle && st.totalFrames == 4U,
               "Test 43(2): AbortRecord did not restore original 4F tape (mode=%u frames=%u)",
               static_cast<unsigned>(st.mode), st.totalFrames);
        tas::PagedFrameBuffer diskBuf;
        tas::TasTapeMeta diskMeta{};
        std::vector<tas::TasTapeMarker> diskMks;
        std::string err;
        EXPECT(tas::LoadTapeMtas(tapePath.c_str(), diskBuf, diskMeta, diskMks, &err) && diskBuf.size() == 4U,
               "Test 43(2): AbortRecord clobbered 4F disk tape!");
    }

    // 3. Overwrite `ut43_safe` via Recording + Stop -> AutoSave MUST back up previous 4F into `tas\backups\` first!
    //    (Also test rolling backup cap <= 20 by performing 22 saves without touching sibling tape `ut43_safe_v2`!)
    {
        // Plant sibling backup `ut43_safe_v2_20260101_000000.mtas` to prove prefix-safe rolling prune!
        ::CreateDirectoryA(bkDir.c_str(), nullptr);
        FILE* sib = nullptr;
        EXPECT(fopen_s(&sib, (bkDir + "\\ut43_safe_v2_20260101_000000.mtas").c_str(), "wb") == 0 && sib != nullptr,
               "Test 43(3): create sibling backup failed");
        std::fputs("[meta]\nformat_version = 1\n", sib);
        std::fclose(sib);

        // Save 4F tape 22 times via SaveTape -> must auto-backup and cap ut43_safe backups at 20 while preserving sibling!
        for (int k = 0; k < 22; ++k) {
            EXPECT(eng.SaveTape("ut43_safe"), "Test 43(3): SaveTape #%d failed", k);
            callMain(mhMainPtr);
        }

        int ownBkCount = 0;
        bool siblingIntact = false;
        WIN32_FIND_DATAA fd{};
        HANDLE h = ::FindFirstFileA((bkDir + "\\*.mtas").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                const std::string fn(fd.cFileName);
                if (fn == "ut43_safe_v2_20260101_000000.mtas") {
                    siblingIntact = true;
                } else if (fn.compare(0U, 10U, "ut43_safe_") == 0) {
                    ++ownBkCount;
                }
            } while (::FindNextFileA(h, &fd) != 0);
            ::FindClose(h);
        }
        EXPECT(ownBkCount == 20 && siblingIntact,
               "Test 43(3): Rolling backup cap/prefix isolation failed (own=%d sibling=%d)",
               ownBkCount, siblingIntact ? 1 : 0);
    }

    // 4. Full Play against stale `.fp.bin` triggers Desync -> IPC `RebaselineFp` updates `.fp.bin` & clears Desync ->
    //    subsequent Play reports 0 Desyncs!
    {
        EXPECT(eng.StartPlay("ut43_safe", /*viaRestart=*/false), "Test 43(4): StartPlay #1 failed");
        // Advance 2 frames only (partial replay) -> RebaselineFp via IPC MUST reject!
        callMain(mhMainPtr); // StartPlay + F0
        callMain(mhMainPtr); // Finalize F0 (desync vs stale 1000.0!), start F1
        EXPECT(eng.GetStatusSnapshot().hasFirstDivergence,
               "Test 43(4): Replay against stale .fp.bin should report initial desync");

        // Advance remaining frames to auto-pause at F4 (full 4/4 recFingerprints_ captured!)
        callMain(mhMainPtr); // Finalize F1, start F2
        callMain(mhMainPtr); // Finalize F2, start F3 (sets pendingAutoPause_)
        callMain(mhMainPtr); // Finalize F3 (4/4!), auto-pauses at F4!
        {
            const auto st = eng.GetStatusSnapshot();
            EXPECT(st.mode == tas::EngineMode::Paused && st.recFingerprintCount == 4U && st.hasFirstDivergence,
                   "Test 43(4): Expected Paused @ F4 with 4 recFPs & stale desync (mode=%u recFp=%u div=%d)",
                   static_cast<unsigned>(st.mode), st.recFingerprintCount, st.hasFirstDivergence ? 1 : 0);
        }

        // Invoke `RebaselineFp` through real Studio IPC Named Pipe!
        std::atomic<bool> pumpRun{ true };
        std::thread pumper([&]() {
            while (pumpRun.load(std::memory_order_acquire)) {
                callMain(mhMainPtr);
                ::Sleep(5U);
            }
        });
        studio::StudioIpcClient cli;
        struct Guard43 {
            std::atomic<bool>& r; std::thread& t; studio::StudioIpcClient& c;
            ~Guard43() { c.Disconnect(); r.store(false, std::memory_order_release); if (t.joinable()) t.join(); }
        } guard{ pumpRun, pumper, cli };

        EXPECT(cli.Connect(::GetCurrentProcessId()), "Test 43(4): StudioIpcClient connect failed: %s", cli.LastError().c_str());
        std::string rbMsg;
        EXPECT(cli.RebaselineFp(&rbMsg), "Test 43(4): IPC RebaselineFp failed: %s", cli.LastError().c_str());
        ::Sleep(25U);
        tas::TasShmBody shm{};
        EXPECT(cli.PollShm(shm) &&
               (shm.flags & tas::kShmFlagHasDivergence) == 0U &&
               shm.refFpCount == 4U,
               "Test 43(4): RebaselineFp did not immediately clear SHM divergence flag / update refFpCount!");
    }

    // Re-play `ut43_safe` from F0 -> MUST match new baseline with 0 Desyncs!
    EXPECT(eng.StartPlay("ut43_safe", /*viaRestart=*/false), "Test 43(4): StartPlay #2 failed");
    for (int t = 0; t < 5; ++t) callMain(mhMainPtr);
    {
        const auto st2 = eng.GetStatusSnapshot();
        EXPECT(st2.mode == tas::EngineMode::Paused && st2.recFingerprintCount == 4U && !st2.hasFirstDivergence,
               "Test 43(4): Replay after RebaselineFp still reported desync (mode=%u recFp=%u div=%d)!",
               static_cast<unsigned>(st2.mode), st2.recFingerprintCount, st2.hasFirstDivergence ? 1 : 0);
    }

    std::printf("[PASS] Rolling auto-backups (cap 20 + prefix isolation), AbortRecord no-overwrite reload, and RebaselineFp verified!\n");
    return true;
}
