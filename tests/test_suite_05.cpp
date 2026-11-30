// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 05
// ============================================================================
#include "test_common.h"

// ---- Test 13: #116/#117 Read-Only `TasEmoteCamDiag` Capture, Hash Invariance,
//               Hex Diff Formatting & `verify10_report.txt` `gameplay_diff` / `final` Summary ----

bool Test_EmoteCamDiagAndVerifyGameplaySummary() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 13: VirtualAlloc reserve failed");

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
               "Test 13: commit hook page %zu failed", i);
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
               "Test 13: commit singleton page 0x%X failed", pg);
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

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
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
    *reinterpret_cast<std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs)           = 120000ULL;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainWallFrame)        = 420005U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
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

    // --- 1. Populate ALL 13 TasEmoteCamDiag fields & verify SEH capture + stateHash32 invariance ---
    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffPlEmoteId)      = 0x31U;
    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffPlAimMode)      = 2U;
    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffPlSlerpMode)    = 1U;
    *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlTurnAngleDeg)         = -0.83f;
    *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlTurnAppliedDeg)       = -0.107f;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlTurnActive)    = 1U;
    const float initAimA[3]   = { 10.0f, 20.0f, 30.0f };
    const float initAimB[3]   = { 40.0f, 50.0f, 60.0f };
    const float initEye[3]    = { 1.0f, 2.0f, 3.0f };
    const float initLook[3]   = { 4.0f, 5.0f, 6.0f };
    const float initFwd[3]    = { 0.0f, 0.0f, 1.0f };
    const float initSmooth[3] = { 7.0f, 8.0f, 9.0f };
    std::memcpy(fakePlayer.data() + tas::addr::kOffPlAimPosA, initAimA, 12U);
    std::memcpy(fakePlayer.data() + tas::addr::kOffPlAimPosB, initAimB, 12U);
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamEyePos, initEye, 12U);
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamLookAt, initLook, 12U);
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamForward, initFwd, 12U);
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamSmoothTarget, initSmooth, 12U);

    tas::TasTelemetrySnapshot snapA{};
    EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 5088U, 0U, 0U, snapA), "Test 13: CollectTelemetrySEH failed");
    EXPECT(snapA.diag.hasDiag == 0x07U &&
           snapA.diag.emoteId == 0x31U && snapA.diag.aimMode == 2U && snapA.diag.slerpMode == 1U &&
           snapA.diag.turnActive == 1U && snapA.diag.turnAngleDeg == -0.83f &&
           snapA.diag.turnAppliedDeg == -0.107f &&
           snapA.diag.aimPosA[0] == 10.0f && snapA.diag.aimPosB[2] == 60.0f &&
           snapA.diag.camEyePos[0] == 1.0f && snapA.diag.camLookAt[2] == 6.0f &&
           snapA.diag.camFwd[2] == 1.0f && snapA.diag.camSmoothTarget[2] == 9.0f &&
           snapA.diag.wallFrame == 420005U && snapA.diag.wallMs == 120000ULL && snapA.diag.threadNum == 1U,
           "Test 13: CollectTelemetrySEH did not capture all 13 TasEmoteCamDiag fields (has=0x%X emote=0x%X)",
           static_cast<unsigned>(snapA.diag.hasDiag), snapA.diag.emoteId);

    tas::TasDesyncFingerprint fpA{}, fpB{};
    tas::BuildFingerprintFromSnapshot(snapA, fpA);
    tas::TasTelemetrySnapshot snapB = snapA;
    snapB.diag.emoteId          = 0x99U;
    snapB.diag.camEyePos[0]     = 999.5f;
    snapB.diag.aimPosB[1]       = -123.25f;
    snapB.diag.turnAngleDeg     = 45.0f;
    snapB.diag.wallFrame       += 420000U;
    tas::BuildFingerprintFromSnapshot(snapB, fpB);
    EXPECT(fpA.stateHash32 == fpB.stateHash32,
           "Test 13: TasEmoteCamDiag MUST NOT affect stateHash32 (0x%08X vs 0x%08X)!",
           fpA.stateHash32, fpB.stateHash32);

    // --- 2. Verify FormatEmoteCamDiagDiff (0 diff on aligned clock bases; exact hex flags on ULP diff) ---
    tas::TasEmoteCamDiag dAligned = snapA.diag;
    dAligned.wallFrame += 420000U;
    dAligned.wallMs    += 60000ULL;
    char dBuf[1536]{};
    const std::uint32_t dCnt0 = tas::FormatEmoteCamDiagDiff(snapA.diag, dAligned, dBuf, sizeof(dBuf));
    EXPECT(dCnt0 == 0U && std::strstr(dBuf, "DIFFS=[NONE]") != nullptr,
           "Test 13: Aligned clock base should yield 0 diag diffs (cnt=%u buf=%s)", dCnt0, dBuf);

    tas::TasEmoteCamDiag dMut = dAligned;
    std::uint32_t eyeBits = 0x3F800001U; // 1.0f + 1 ULP
    std::memcpy(&dMut.camEyePos[0], &eyeBits, 4U);
    dMut.aimPosB[2]   = 60.5f;
    dMut.emoteId      = 0x32U;
    dMut.turnAngleDeg = -0.84f;
    const std::uint32_t dCnt4 = tas::FormatEmoteCamDiagDiff(snapA.diag, dMut, dBuf, sizeof(dBuf));
    EXPECT(dCnt4 == 4U &&
           std::strstr(dBuf, "DIFFS=[emote,turn,aimB,eye]") != nullptr &&
           std::strstr(dBuf, "*eye=(3F800000,40000000,40400000)->(3F800001,40000000,40400000)") != nullptr &&
           std::strstr(dBuf, "*emote=0x31->0x32") != nullptr &&
           std::strstr(dBuf, "*aimB=") != nullptr &&
           std::strstr(dBuf, "*turn=") != nullptr,
           "Test 13: FormatEmoteCamDiagDiff hex diff mismatch (cnt=%u buf=%s)", dCnt4, dBuf);

    // --- 3. End-to-end `verify 2` reporting: Scenario A (HASH_ONLY_SUBTLE @ F1, final F2 EXACT)
    //                                         Scenario B (HASH_ONLY_SUBTLE @ F1 + gameplay_diff @ F2) ---
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\diag13.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\diag13.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");

    g_fakeRngMode     = kMhwRngModeSelective;
    g_fakeEpochResets = 0ULL;
    g_mockThkResets   = 0U;
    g_mockCritResets  = 0U;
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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 13: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 113ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto completeMockRestart = [&]() {
        g_mockBiq.status.loading = 1U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        callMainTick(mhMainPtr);
        g_mockBiq.status.loading      = 0U;
        g_mockBiq.status.restartStage = 0;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        callCmdUpdate(cmdCtrlPtr);
        callMainTick(mhMainPtr);
    };

    // Record a 3-frame neutral tape ("diag13")
    const std::uint32_t q1RefBits = 0x3EAAEBFEU;
    const std::uint32_t q3RefBits = 0x3F715060U;
    const std::uint32_t q1CurBits = 0x3EAAEC10U; // +18 ULP (exact live F5088 pattern!)
    const std::uint32_t q3CurBits = 0x3F71505EU; // -2 ULP
    auto setBaselineState = [&]() {
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition)      = 100.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition + 4U) = 4537.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition + 8U) = -250.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelRotation)      = 0.0f;
        std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &q1RefBits, 4U);
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelRotation + 8U) = 0.0f;
        std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 12U, &q3RefBits, 4U);
        std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamEyePos, initEye, 12U);
    };
    setBaselineState();

    EXPECT(eng.StartRecord("diag13", false), "Test 13: StartRecord failed");
    callMainTick(mhMainPtr); // F0
    callMainTick(mhMainPtr); // F1
    callMainTick(mhMainPtr); // F2
    EXPECT(eng.Stop(), "Test 13: Stop failed");
    callMainTick(mhMainPtr);

    // Scenario A: Trial 2 has ONLY HASH_ONLY_SUBTLE @ F1 (18-ULP plQuat + 1-ULP eye), F2 EXACT!
    EXPECT(eng.StartVerify10("diag13", 66845U, 2U), "Test 13A: StartVerify10 failed");
    callMainTick(mhMainPtr);
    completeMockRestart();
    // Trial 1 (Baseline): F0, F1, F2
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    // Trial 2:
    callMainTick(mhMainPtr);
    completeMockRestart();
    callMainTick(mhMainPtr); // Finalizes F0 (EXACT), starts F1
    // Mutate plQuat (+18/-2 ULP) & camEyePos[0] (+1 ULP) for F1 ONLY
    std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &q1CurBits, 4U);
    std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 12U, &q3CurBits, 4U);
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamEyePos, &eyeBits, 4U);
    callMainTick(mhMainPtr); // Finalizes F1 (HASH_ONLY_SUBTLE + *eye), starts F2
    setBaselineState();      // Restore exact baseline for F2 (final frame!)
    callMainTick(mhMainPtr); // Finalizes F2 -> writes verify10_report.txt!

    std::string repA;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repA),
           "Test 13A: verify10_report.txt missing");
    EXPECT(repA.find("diag[F-1]:") != std::string::npos &&
           repA.find("diag[F  ]:") != std::string::npos &&
           repA.find("*eye=(3F800000,40000000,40400000)->(3F800001,40000000,40400000)") != std::string::npos &&
           repA.find("gameplay_diff: NONE") != std::string::npos &&
           repA.find("final[F2]: EXACT") != std::string::npos,
           "Test 13A: verify10_report.txt missing expected diag / gameplay_diff=NONE / final[F2] EXACT:\n%s",
           repA.c_str());

    // Scenario B: Trial 2 has HASH_ONLY_SUBTLE @ F1 AND gameplay_diff (plPos shift) @ F2!
    setBaselineState();
    EXPECT(eng.StartVerify10("diag13", 66845U, 2U), "Test 13B: StartVerify10 failed");
    callMainTick(mhMainPtr);
    completeMockRestart();
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    completeMockRestart();
    callMainTick(mhMainPtr); // Finalizes F0, starts F1
    std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &q1CurBits, 4U);
    std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 12U, &q3CurBits, 4U);
    callMainTick(mhMainPtr); // Finalizes F1 (HASH_ONLY_SUBTLE), starts F2
    *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition) = 102.5f; // Gameplay diff @ F2!
    callMainTick(mhMainPtr); // Finalizes F2 -> writes verify10_report.txt!

    std::string repB;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repB),
           "Test 13B: verify10_report.txt missing");
    EXPECT(repB.find("diag[F-1]:") != std::string::npos &&
           repB.find("diag[F  ]:") != std::string::npos &&
           repB.find("gameplay_diff: @F2 (INPUT_OR_CAMERA:") != std::string::npos &&
           repB.find("gameplay_fields:") != std::string::npos &&
           repB.find("final[F2]: DIFF") != std::string::npos,
           "Test 13B: verify10_report.txt missing expected gameplay_diff=@F2 / final[F2] DIFF:\n%s",
           repB.c_str());

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\diag13.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\diag13.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #116/#117 Emote/Cam diag capture, hash invariance, hex diff & verify10_report gameplay_diff/final summary verified!\n");
    return true;
}

// ---- Test 14: #124 Frame-0 `cHumanController` Side-Wall Raycast Probe (`+0x2764..+0x2E04`)
//               & `uMhCamera` Auto-Framing Spring Damper (`+0x16E8..+0x1740`) Reset,
//               Self-Pointer Safety Guard & Vtable Preservation (`+0x2DC0`, `+0x2DE8`, `+0x16E0`) ----

bool Test_Frame0CameraSpringAndWallProbeReset() {
    // 1. Verify exact #124 address constants & ring buffer stride geometry
    static_assert(tas::addr::kOffHmCtrlWallRingL + tas::addr::kHmCtrlWallRingCount * 4U ==
                  tas::addr::kOffHmCtrlWallRingLIdx, "WallRingL size mismatch");
    static_assert(tas::addr::kOffHmCtrlWallRingLIdx + 4U == tas::addr::kOffHmCtrlWallRingR,
                  "WallRingR start mismatch");
    static_assert(tas::addr::kOffHmCtrlWallRingR + tas::addr::kHmCtrlWallRingCount * 4U ==
                  tas::addr::kOffHmCtrlWallRingRIdx, "WallRingR size mismatch");
    static_assert(tas::addr::kOffHmCtrlWallRingL == 0x2764U &&
                  tas::addr::kOffHmCtrlWallRingLIdx == 0x2A84U &&
                  tas::addr::kOffHmCtrlWallRingR == 0x2A88U &&
                  tas::addr::kOffHmCtrlWallRingRIdx == 0x2DA8U &&
                  tas::addr::kOffHmCtrlAvgLPtr == 0x2DB0U &&
                  tas::addr::kOffHmCtrlAvgLVft == 0x2DC0U &&
                  tas::addr::kOffHmCtrlAvgRPtr == 0x2DD8U &&
                  tas::addr::kOffHmCtrlAvgRVft == 0x2DE8U &&
                  tas::addr::kOffHmCtrlWallProbeCounter == 0x2E00U &&
                  tas::addr::kOffHmCtrlWallProbeSideToggle == 0x2E04U &&
                  tas::addr::kOffCamSpringVft == 0x16E0U &&
                  tas::addr::kOffCamSpringSnapFlag == 0x16E8U &&
                  tas::addr::kOffCamSpringStiffness == 0x16ECU &&
                  tas::addr::kOffCamSpringDamping == 0x16F0U &&
                  tas::addr::kOffCamSpringCur == 0x1700U &&
                  tas::addr::kOffCamSpringTarget == 0x1710U &&
                  tas::addr::kOffCamSpringPrevTarget == 0x1720U &&
                  tas::addr::kOffCamSpringAccum == 0x1730U &&
                  tas::addr::kOffCamSpringSkipFlag == 0x1740U,
                  "Test 14: #124 offset constant mismatch!");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 14: VirtualAlloc reserve failed");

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
               "Test 14: commit hook page %zu failed", i);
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
               "Test 14: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    std::vector<std::uint8_t> fakePlayer(0x14000U, 0U);
    std::vector<std::uint8_t> fakePadCtrl(0x5000U, 0U);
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
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto padCtrlPtr = reinterpret_cast<std::uintptr_t>(fakePadCtrl.data());
    const auto hmCtrlPtr  = padCtrlPtr + tas::addr::kOffHmCtrlSub;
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

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlPadCtrl)           = padCtrlPtr;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;

    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 14: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 114ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto runRestartToFrame0 = [&]() {
        EXPECT(eng.RequestRestart(66845U), "Test 14: RequestRestart failed");
        callMainTick(mhMainPtr);
        g_mockBiq.status.loading = 1U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        callMainTick(mhMainPtr);
        g_mockBiq.status.loading      = 0U;
        g_mockBiq.status.restartStage = 0;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        callCmdUpdate(cmdCtrlPtr);
        callMainTick(mhMainPtr); // Triggers ExecuteFrame0SyncBarrier -> FlushCmdCtrlAndCameraSEH!
        return eng.GetStatusSnapshot().mode == tas::EngineMode::Paused;
    };

    const std::uintptr_t kSentinelAvgVft = 0x0000000142F14D30ULL;
    const std::uintptr_t kSentinelCamVft = 0x000000014335AA55ULL;

    // --- 2. Self-pointer guard negative test: wrong +0x2DB0 / +0x2DD8 MUST skip hmCtrl writes! ---
    *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLPtr) = 0xDEADBEEF0000ULL;
    *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRPtr) = 0xCAFEBABE0000ULL;
    *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLVft) = kSentinelAvgVft;
    *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRVft) = kSentinelAvgVft;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallRingL)        = 0.375f;
    *reinterpret_cast<std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallProbeCounter) = 777U;
    *reinterpret_cast<std::uint16_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallProbeSideToggle) = 0x0101U;
    *reinterpret_cast<std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamSpringVft) = kSentinelCamVft;

    EXPECT(runRestartToFrame0(), "Test 14(guard): Frame-0 latch failed");
    EXPECT(*reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallRingL) == 0.375f &&
           *reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallProbeCounter) == 777U &&
           *reinterpret_cast<const std::uint16_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallProbeSideToggle) == 0x0101U &&
           *reinterpret_cast<const std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLVft) == kSentinelAvgVft &&
           *reinterpret_cast<const std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRVft) == kSentinelAvgVft,
           "Test 14(guard): Self-pointer guard FAILED — mutated hmCtrl when +0x2DB0/+0x2DD8 did not match!");
    EXPECT(eng.Stop(), "Test 14(guard): Stop failed");
    callMainTick(mhMainPtr);

    // --- 3. Positive Frame-0 reset: valid self-ptrs -> full reset + vtables untouched! ---
    const std::uintptr_t expPtrL = hmCtrlPtr + tas::addr::kOffHmCtrlWallRingL;
    const std::uintptr_t expPtrR = hmCtrlPtr + tas::addr::kOffHmCtrlWallRingR;
    *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLPtr) = expPtrL;
    *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRPtr) = expPtrR;
    *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLVft) = kSentinelAvgVft;
    *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRVft) = kSentinelAvgVft;

    // Pollute all 200+200 ring slots, indices, cAverageBuffer scalars, counter, side toggle
    auto* ringL = reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallRingL);
    auto* ringR = reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallRingR);
    for (std::uint32_t i = 0U; i < tas::addr::kHmCtrlWallRingCount; ++i) {
        ringL[i] = 0.25f + static_cast<float>(i) * 0.001f;
        ringR[i] = -0.5f - static_cast<float>(i) * 0.001f;
    }
    *reinterpret_cast<std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallRingLIdx) = 137U;
    *reinterpret_cast<std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallRingRIdx) = 42U;
    *reinterpret_cast<std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLCount)    = 99U;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLWindow)           = 12.5f;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLCur)              = 0.42f;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLTarget)           = 0.31f;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLWeight)           = 9.0f;
    *reinterpret_cast<std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRCount)    = 88U;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRWindow)           = 15.5f;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRCur)              = 0.77f;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRTarget)           = 0.66f;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRWeight)           = 8.0f;
    *reinterpret_cast<std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallProbeCounter)    = 1234U;
    *reinterpret_cast<std::uint16_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallProbeSideToggle) = 0x0101U;

    // Pollute camUnit auto-framing spring damper while preserving +0x16E0 vtable
    *reinterpret_cast<std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamSpringVft)  = kSentinelCamVft;
    *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffCamSpringSnapFlag) = 0U;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamSpringStiffness)     = 99.0f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamSpringDamping)       = 77.0f;
    for (std::size_t off = tas::addr::kOffCamSpringCur; off < tas::addr::kOffCamSpringSkipFlag; off += 4U) {
        *reinterpret_cast<float*>(camUnitPtr + off) = -12.34f;
    }
    *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffCamSpringSkipFlag) = 1U;

    EXPECT(runRestartToFrame0(), "Test 14(reset): Frame-0 latch failed");

    // Verify ALL 200+200 ring entries == 1.0f, exact ctor scalars, zeroed counters, & untouched ptrs/vtables!
    bool allRingsOne = true;
    for (std::uint32_t i = 0U; i < tas::addr::kHmCtrlWallRingCount; ++i) {
        if (ringL[i] != 1.0f || ringR[i] != 1.0f) {
            allRingsOne = false;
            break;
        }
    }
    EXPECT(allRingsOne, "Test 14(reset): Wall probe ring buffers not reset to 1.0f!");
    EXPECT(*reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallRingLIdx) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallRingRIdx) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallProbeCounter) == 0U &&
           *reinterpret_cast<const std::uint16_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallProbeSideToggle) == 0U,
           "Test 14(reset): Wall probe indices/counter/toggle not zeroed!");
    EXPECT(*reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLCount) == 1U &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLWindow) == 6.0f &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLCur) == 1.0f &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLTarget) == 1.0f &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLWeight) == 2.0f &&
           *reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRCount) == 1U &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRWindow) == 6.0f &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRCur) == 1.0f &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRTarget) == 1.0f &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRWeight) == 2.0f,
           "Test 14(reset): cAverageBuffer L/R scalars not reset to exact ctor values!");
    EXPECT(*reinterpret_cast<const std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLPtr) == expPtrL &&
           *reinterpret_cast<const std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRPtr) == expPtrR &&
           *reinterpret_cast<const std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLVft) == kSentinelAvgVft &&
           *reinterpret_cast<const std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRVft) == kSentinelAvgVft,
           "Test 14(reset): hmCtrl self-ptrs or cAverageBuffer vtables were clobbered!");

    bool allSpringZero = true;
    for (std::size_t off = tas::addr::kOffCamSpringCur; off < tas::addr::kOffCamSpringSkipFlag; off += 4U) {
        if (*reinterpret_cast<const float*>(camUnitPtr + off) != 0.0f) {
            allSpringZero = false;
            break;
        }
    }
    EXPECT(allSpringZero &&
           *reinterpret_cast<const std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamSpringVft) == kSentinelCamVft &&
           *reinterpret_cast<const std::uint8_t*>(camUnitPtr + tas::addr::kOffCamSpringSnapFlag) == 1U &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamSpringStiffness) == 5.0f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamSpringDamping) == 3.0f &&
           *reinterpret_cast<const std::uint8_t*>(camUnitPtr + tas::addr::kOffCamSpringSkipFlag) == 0U,
           "Test 14(reset): uMhCamera spring damper not reset cleanly or +0x16E0 vtable clobbered!");

    eng.Shutdown();
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #124 Frame-0 cHumanController wall-probe & uMhCamera spring-damper reset (self-ptr guard & vtable preservation) verified!\n");
    return true;
}
