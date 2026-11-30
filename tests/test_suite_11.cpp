// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 11
// ============================================================================
#include "test_common.h"

// ---- Test 21: #203/#205 Quest Timer SEH Capture (Timed 30m=108000F & Unlimited),
//               `stateHash32` 1-Tick & `mTickAccum` Sensitivity, Field Diff & Summary Formatting ----

bool Test_QuestTimerTelemetryHashAndDiff() {
    static_assert(tas::addr::kRvaSQuestPtr == 0x0500ED30U &&
                  tas::addr::kOffQuestTimeLimitMin == 0x0078U &&
                  tas::addr::kOffQuestIsUnlimited == 0xAE3BU &&
                  tas::addr::kOffQuestRemainTicks == 0x13180U &&
                  tas::addr::kOffQuestUnlimitedTicks == 0x13184U &&
                  tas::addr::kOffQuestTickAccum == 0x13188U &&
                  tas::addr::kOffQuestTotalLimitTicks == 0x13190U &&
                  tas::addr::kOffQuestTimerStopFlag == 0x131B0U,
                  "Test 21: #203 sQuest offset constant mismatch!");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 21: VirtualAlloc reserve failed");

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeImageSize;

    const std::uint32_t singletonPages[] = {
        0x0500C000U, 0x0500E000U, 0x051C4000U
    };
    for (std::uint32_t pg : singletonPages) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 21: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeSQuest(0x20000U, 0U);
    const auto sQuestPtr = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr) = sQuestPtr;

    // --- (a) Hub / non-quest state (`qState=0` or `qCat=0`) leaves `hasQuestTimer == 0` ---
    tas::TasTelemetrySnapshot snapHub{};
    (void)tas::CollectTelemetrySEH(exeBase, exeEnd, 0U, 0U, 0U, snapHub);
    EXPECT(snapHub.hasQuestTimer == 0U, "Test 21(a): Hub state unexpectedly reported hasQuestTimer=1");
    char sumBuf[512]{};
    tas::FormatSnapshotSummaryLine(snapHub, sumBuf, sizeof(sumBuf));
    EXPECT(std::strstr(sumBuf, "qTime=") == nullptr,
           "Test 21(a): Hub summary unexpectedly printed qTime=: %s", sumBuf);

    // --- (b) Timed Fatalis Q66845 (30 min = 108,000 ticks @ 60Hz, elapsed = 6025 ticks = 01:40.41) ---
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)           = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestId)              = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestCategory)        = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestTimeLimitMin)    = 30U;
    *reinterpret_cast<std::uint8_t*>(sQuestPtr + tas::addr::kOffQuestIsUnlimited)      = 0U;
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestTotalLimitTicks)  = 108000;
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestRemainTicks)      = 108000 - 6025;
    *reinterpret_cast<float*>(sQuestPtr + tas::addr::kOffQuestTickAccum)               = 0.0f;
    *reinterpret_cast<std::uint8_t*>(sQuestPtr + tas::addr::kOffQuestTimerStopFlag)    = 0U;

    tas::TasTelemetrySnapshot snapTimed{};
    EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 6025U, 0U, 0U, snapTimed),
           "Test 21(b): CollectTelemetrySEH returned false with active timed quest");
    EXPECT(snapTimed.hasQuestTimer == 1U &&
           snapTimed.questIsUnlimited == 0U &&
           snapTimed.questTimerStopped == 0U &&
           snapTimed.questTotalTicks == 108000 &&
           snapTimed.questRemainTicks == 101975 &&
           snapTimed.questElapsedTicks == 6025 &&
           snapTimed.questTickAccum == 0.0f &&
           std::fabs(snapTimed.questElapsedSec - (6025.0 / 60.0)) < 1e-6,
           "Test 21(b): Timed quest capture mismatch (has=%u elap=%d rem=%d tot=%d sec=%.6f)",
           static_cast<unsigned>(snapTimed.hasQuestTimer), snapTimed.questElapsedTicks,
           snapTimed.questRemainTicks, snapTimed.questTotalTicks, snapTimed.questElapsedSec);

    // Fallback when mTotalLimitTicks == 0 -> uses mTimeLimitMin * 3600 (30 * 3600 = 108,000)
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestTotalLimitTicks) = 0;
    *reinterpret_cast<std::uint8_t*>(sQuestPtr + tas::addr::kOffQuestTimerStopFlag)   = 1U;
    tas::TasTelemetrySnapshot snapFallback{};
    EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 6025U, 0U, 0U, snapFallback) &&
           snapFallback.hasQuestTimer == 1U &&
           snapFallback.questTotalTicks == 108000 &&
           snapFallback.questElapsedTicks == 6025 &&
           snapFallback.questTimerStopped == 1U,
           "Test 21(b): mTimeLimitMin*3600 fallback or stopFlag mismatch!");

    // --- (c) Unlimited / Expedition mode (`+0xAE3B != 0`, `mUnlimitedTicks = 3660`, `accum = 0.5f`) ---
    *reinterpret_cast<std::uint8_t*>(sQuestPtr + tas::addr::kOffQuestIsUnlimited)     = 1U;
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestUnlimitedTicks)  = 3660;
    *reinterpret_cast<float*>(sQuestPtr + tas::addr::kOffQuestTickAccum)              = 0.5f;
    *reinterpret_cast<std::uint8_t*>(sQuestPtr + tas::addr::kOffQuestTimerStopFlag)   = 0U;

    tas::TasTelemetrySnapshot snapUnlim{};
    EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 3660U, 0U, 0U, snapUnlim) &&
           snapUnlim.hasQuestTimer == 1U &&
           snapUnlim.questIsUnlimited == 1U &&
           snapUnlim.questElapsedTicks == 3660 &&
           snapUnlim.questTotalTicks == 0 &&
           std::fabs(snapUnlim.questTickAccum - 0.5f) < 1e-6f &&
           std::fabs(snapUnlim.questElapsedSec - (3660.5 / 60.0)) < 1e-6,
           "Test 21(c): Unlimited quest timer capture mismatch (elap=%d acc=%.4f sec=%.6f)",
           snapUnlim.questElapsedTicks, static_cast<double>(snapUnlim.questTickAccum), snapUnlim.questElapsedSec);

    // --- (d) `stateHash32` sensitivity to 1-tick & fractional `mTickAccum` drift + `-0.0f` canonicalization ---
    tas::TasDesyncFingerprint fpBase{}, fpNegZero{}, fpTickDrift{}, fpAccumDrift{};
    tas::BuildFingerprintFromSnapshot(snapTimed, fpBase);

    tas::TasTelemetrySnapshot snapNegZero = snapTimed;
    snapNegZero.questTickAccum = -0.0f;
    tas::BuildFingerprintFromSnapshot(snapNegZero, fpNegZero);
    tas::TasFingerprintDiff fd{};
    EXPECT(tas::CompareFingerprints(fpBase, fpNegZero, fd),
           "Test 21(d): -0.0f vs +0.0f questTickAccum caused spurious hash mismatch!");

    tas::TasTelemetrySnapshot snapTickDrift = snapTimed;
    snapTickDrift.questElapsedTicks = 6026;
    snapTickDrift.questRemainTicks  = 108000 - 6026;
    snapTickDrift.questElapsedSec   = 6026.0 / 60.0;
    tas::BuildFingerprintFromSnapshot(snapTickDrift, fpTickDrift);
    EXPECT(!tas::CompareFingerprints(fpBase, fpTickDrift, fd) &&
           fd.cause == tas::TasDesyncCause::HashOnlySubtle,
           "Test 21(d): 1-tick quest timer drift was NOT caught by stateHash32!");

    tas::TasTelemetrySnapshot snapAccumDrift = snapTimed;
    snapAccumDrift.questTickAccum  = 0.25f;
    snapAccumDrift.questElapsedSec = 6025.25 / 60.0;
    tas::BuildFingerprintFromSnapshot(snapAccumDrift, fpAccumDrift);
    EXPECT(!tas::CompareFingerprints(fpBase, fpAccumDrift, fd) &&
           fd.cause == tas::TasDesyncCause::HashOnlySubtle,
           "Test 21(d): Fractional mTickAccum drift (0.0 -> 0.25) was NOT caught by stateHash32!");

    // --- (e) `FormatSnapshotFieldDiff` & `FormatSnapshotSummaryLine` (`qTime=...`) ---
    char diffBuf[512]{};
    const std::uint32_t d1 = tas::FormatSnapshotFieldDiff(snapTimed, snapTickDrift, diffBuf, sizeof(diffBuf));
    EXPECT(d1 >= 1U &&
           std::strstr(diffBuf, "qTime=01:40.41(6025F+0.0000)->01:40.43(6026F+0.0000)") != nullptr,
           "Test 21(e): Field diff 1-tick qTime format mismatch (d=%u, buf='%s')", d1, diffBuf);

    const std::uint32_t d2 = tas::FormatSnapshotFieldDiff(snapTimed, snapAccumDrift, diffBuf, sizeof(diffBuf));
    EXPECT(d2 >= 1U &&
           std::strstr(diffBuf, "qTime=") != nullptr &&
           std::strstr(diffBuf, "+0.2500") != nullptr,
           "Test 21(e): Field diff fractional accum qTime format mismatch (d=%u, buf='%s')", d2, diffBuf);

    tas::FormatSnapshotSummaryLine(snapTimed, sumBuf, sizeof(sumBuf));
    EXPECT(std::strstr(sumBuf, "qTime=01:40.41(6025F)") != nullptr,
           "Test 21(e): Summary line missing timed qTime=01:40.41(6025F): '%s'", sumBuf);

    tas::FormatSnapshotSummaryLine(snapUnlim, sumBuf, sizeof(sumBuf));
    EXPECT(std::strstr(sumBuf, "qTime=01:01.00(3660F,UNLIM)") != nullptr,
           "Test 21(e): Summary line missing unlimited qTime: '%s'", sumBuf);

    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);
    std::printf("[PASS] #203/#205 Quest Timer SEH capture (timed 108000F & unlimited), stateHash32 1-tick/accum sensitivity & qTime diff/summary verified!\n");
    return true;
}

// ---- Test 22: #214/#215 Camera R-Stick Shoulder-Lead Parity:
//               (a) Frame-0 FlushCmdCtrlAndCameraSEH resets uMhCamera +0xA78/+0xA7C/+0xA80/+0xA81/
//                   +0xA90/+0xA94/+0xA98/+0xA9C/+0xAA0/+0xAA4 cleanly to ctor zeros
//               (b) Per-frame ApplyCameraPreOrigSEH preserves +0xA78/+0xA7C/+0xA90/+0xA94 (so
//                   uMhCamera::collectInputs -> +0xAA0/+0xAA4 -> shoulder-lead IIR +0xF74 matches
//                   RECORD bit-exact!) while still applying force-sync (+0xA08/+0xA0C/+0xA10=1)
//               (c) WriteDesyncLastFile appends diag[F-1]/diag[F] (eye/look/fwd/shld/dtIdx/emote/wms)
//                   + plQuat_hex[F] on both in-memory refSnaps & disk .fp.bin divergence ----

bool Test_CameraPreOrigPreservationAndF0VelReset() {
    static_assert(tas::addr::kOffCamInputPitch == 0x0A78U &&
                  tas::addr::kOffCamInputYaw == 0x0A7CU &&
                  tas::addr::kOffCamPadInputFlag0 == 0x0A80U &&
                  tas::addr::kOffCamPadInputFlag1 == 0x0A81U &&
                  tas::addr::kOffCamPadPitch == 0x0A90U &&
                  tas::addr::kOffCamPadYaw == 0x0A94U &&
                  tas::addr::kOffCamPadSmoothPitch == 0x0A98U &&
                  tas::addr::kOffCamPadSmoothYaw == 0x0A9CU &&
                  tas::addr::kOffCamPadVelPitch == 0x0AA0U &&
                  tas::addr::kOffCamPadVelYaw == 0x0AA4U,
                  "Test 22: #214 uMhCamera velocity/flag offset mismatch!");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 22: VirtualAlloc reserve failed");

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
               "Test 22: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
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
               "Test 22: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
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
    const auto renderPtr  = reinterpret_cast<std::uintptr_t>(fakeRender.data());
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
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = renderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 6U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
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

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\desync_last.txt");

    g_mockBiq = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 1U;
    g_mockBiq.status.loading         = 0U;
    g_mockBiq.status.restartStage    = 0;
    g_mockBiq.setStage1OnReq         = true;
    g_mockBiq.cmdState               = BETTERINQ_CMD_COMPLETED;
    g_mockBiq.cmdResult              = BETTERINQ_OK;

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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 22: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 220ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick   = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);
    const auto callCameraMove = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaCameraMove);

    // Record 2 frames (`F0` and `F1`) with known camera pitch/yaw & player quat
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPitch)          = 17.7028046f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamYaw)            = 11.8842087f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamShoulderOffset) = -3.25f;
    *reinterpret_cast<std::uint32_t*>(camUnitPtr + tas::addr::kOffCamDtRingIdx) = 19U;
    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffPlEmoteId)      = 0x31U;
    {
        const std::uint32_t qyBits = 0xBF22A392U;
        const std::uint32_t qwBits = 0x3F45B2A0U;
        std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &qyBits, 4U);
        std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 12U, &qwBits, 4U);
    }

    EXPECT(eng.StartRecord("cam22", false), "Test 22: StartRecord failed");
    callMainTick(mhMainPtr);
    callCameraMove(camUnitPtr); // Capture F0 camera
    callMainTick(mhMainPtr);    // Commit F0 & start F1
    callCameraMove(camUnitPtr); // Capture F1 camera
    callMainTick(mhMainPtr);    // Commit F1

    // --- (a) Dirty all 10 uMhCamera velocity/input/flag fields -> Restart(Play) -> verify F0 clears ALL 10! ---
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamInputPitch)           = 1.25f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamInputYaw)             = -2.5f;
    *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffCamPadInputFlag0) = 1U;
    *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffCamPadInputFlag1) = 1U;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPadPitch)             = 0.75f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPadYaw)               = -0.5f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPadSmoothPitch)       = 0.33f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPadSmoothYaw)         = -0.44f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPadVelPitch)          = 3.5f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPadVelYaw)            = -4.5f;

    EXPECT(eng.StartPlay("cam22", /*viaRestart=*/true), "Test 22(a): StartPlay -r failed");
    callMainTick(mhMainPtr); // Auto-saves cam22 (keeps refSnaps_!), IssueRequest -> WaitingLeave
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // Frame-0 latches -> FlushCmdCtrlAndCameraSEH resets all 10 fields -> Playing F0!

    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamInputPitch) == 0.0f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamInputYaw) == 0.0f &&
           *reinterpret_cast<const std::uint8_t*>(camUnitPtr + tas::addr::kOffCamPadInputFlag0) == 0U &&
           *reinterpret_cast<const std::uint8_t*>(camUnitPtr + tas::addr::kOffCamPadInputFlag1) == 0U &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamPadPitch) == 0.0f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamPadYaw) == 0.0f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamPadSmoothPitch) == 0.0f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamPadSmoothYaw) == 0.0f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamPadVelPitch) == 0.0f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamPadVelYaw) == 0.0f,
           "Test 22(a): Frame-0 barrier did not reset all 10 uMhCamera input/velocity/flag fields to ctor zeros!");

    // --- (b) Per-frame ApplyCameraPreOrigSEH MUST preserve +0xA78/+0xA7C/+0xA90/+0xA94 while force-syncing +0xA08/+0xA0C/+0xA10=1! ---
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamInputPitch) = 0.125f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamInputYaw)   = -0.25f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPadPitch)   = 0.5f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPadYaw)     = -0.75f;
    *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffCamForceReq) = 0U;
    callCameraMove(camUnitPtr);

    EXPECT(*reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamInputPitch) == 0.125f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamInputYaw) == -0.25f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamPadPitch) == 0.5f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamPadYaw) == -0.75f &&
           *reinterpret_cast<const std::uint8_t*>(camUnitPtr + tas::addr::kOffCamForceReq) == 1U &&
           std::fabs(*reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamForcePitch) - 17.7028046f) < 1e-6f &&
           std::fabs(*reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamForceYaw) - 11.8842087f) < 1e-6f,
           "Test 22(b): ApplyCameraPreOrigSEH clobbered +0xA78/+0xA7C/+0xA90/+0xA94 or missed force-sync!");

    // --- (c) Trigger 1-ULP plQuat.y divergence at F0 (with different shoulder offset) -> verify desync_last.txt diag + plQuat_hex! ---
    {
        const std::uint32_t qyMut = 0xBF22A391U; // 1-ULP off from 0xBF22A392
        std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &qyMut, 4U);
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamShoulderOffset) = -1.5f;
    }
    callMainTick(mhMainPtr); // Finalizes F0 -> detects 1-ULP plQuat.y diff -> writes desync_last.txt!

    std::string desyncTxt;
    {
        FILE* f = nullptr;
        EXPECT(fopen_s(&f, "build\\test_tas_engine_tmp\\tas\\desync_last.txt", "rb") == 0 && f != nullptr,
               "Test 22(c): desync_last.txt not written!");
        std::fseek(f, 0, SEEK_END);
        const long sz = std::ftell(f);
        std::rewind(f);
        desyncTxt.resize(static_cast<std::size_t>(sz > 0 ? sz : 0));
        if (sz > 0) std::fread(&desyncTxt[0], 1U, desyncTxt.size(), f);
        std::fclose(f);
    }
    EXPECT(desyncTxt.find("diag[F  ]:") != std::string::npos &&
           desyncTxt.find("*shld=") != std::string::npos &&
           desyncTxt.find("dtIdx=") != std::string::npos &&
           desyncTxt.find("eye=(") != std::string::npos &&
           desyncTxt.find("plQuat_hex[F]: ref=(00000000,BF22A392,00000000,3F45B2A0) cur=(00000000,BF22A391,00000000,3F45B2A0)") != std::string::npos,
           "Test 22(c): desync_last.txt missing diag[F]/shld/dtIdx/plQuat_hex:\n%s", desyncTxt.c_str());

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\cam22.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\cam22.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\desync_last.txt");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #214/#215 F0 uMhCamera 10-field velocity/flag reset, per-frame +0xA78/7C/90/94 preservation & desync_last diag/plQuat_hex verified!\n");
    return true;
}
