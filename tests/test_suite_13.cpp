// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 13
// ============================================================================
#include "test_common.h"

// ---- Test 24: #228/#229 Frame-0 Camera Lerp/Proximity/World-Offset Reset (PLAY + RECORD Symmetry),
//               Easing Fn-Ptr / Vtable Sentinel Preservation, hmCtrl Self-Pointer Guard, and
//               New Compact `diag` Fields (`stEye`, `eyeT`, `prox`, `spr`, `off560`) ----

bool Test_Frame0CameraLerpProxResetAndDiagFields() {
    static_assert(tas::addr::kOffCamStartSmooth == 0x0440U &&
                  tas::addr::kOffCamStartSmoothPad == 0x044CU &&
                  tas::addr::kOffCamSmoothLerpVft == 0x0450U &&
                  tas::addr::kOffCamSmoothLerpFn == 0x0458U &&
                  tas::addr::kOffCamSmoothLerpCur == 0x0460U &&
                  tas::addr::kOffCamSmoothLerpStart == 0x0464U &&
                  tas::addr::kOffCamSmoothLerpTarget == 0x0468U &&
                  tas::addr::kOffCamSmoothLerpElapsed == 0x046CU &&
                  tas::addr::kOffCamSmoothLerpDur == 0x0470U &&
                  tas::addr::kOffCamSmoothLerpDoneEdge == 0x0474U &&
                  tas::addr::kOffCamStartEye == 0x0480U &&
                  tas::addr::kOffCamStartEyePad == 0x048CU &&
                  tas::addr::kOffCamEyeLerpVft == 0x0490U &&
                  tas::addr::kOffCamEyeLerpFn == 0x0498U &&
                  tas::addr::kOffCamEyeLerpCur == 0x04A0U &&
                  tas::addr::kOffCamEyeLerpStart == 0x04A4U &&
                  tas::addr::kOffCamEyeLerpTarget == 0x04A8U &&
                  tas::addr::kOffCamEyeLerpElapsed == 0x04ACU &&
                  tas::addr::kOffCamEyeLerpDur == 0x04B0U &&
                  tas::addr::kOffCamEyeLerpDoneEdge == 0x04B4U &&
                  tas::addr::kOffCamWorldOffA == 0x0540U &&
                  tas::addr::kOffCamWorldOffAPad == 0x054CU &&
                  tas::addr::kOffCamWorldOffB == 0x0560U &&
                  tas::addr::kOffCamWorldOffBPad == 0x056CU &&
                  tas::addr::kOffCamProxViewVft == 0x07A0U &&
                  tas::addr::kOffCamProxOff == 0x07B0U &&
                  tas::addr::kOffCamProxOffPad == 0x07BCU &&
                  tas::addr::kOffCamProxOffDist == 0x07C0U &&
                  tas::addr::kOffCamResetLerpCountdown == 0x17B0U &&
                  tas::addr::kOffHmCtrlProxViewVft == 0x2620U &&
                  tas::addr::kOffHmCtrlProxOffX == 0x2630U &&
                  tas::addr::kOffHmCtrlProxOffY == 0x2634U &&
                  tas::addr::kOffHmCtrlProxOffZ == 0x2638U &&
                  tas::addr::kOffHmCtrlProxOffPad == 0x263CU &&
                  tas::addr::kOffHmCtrlProxOffDist == 0x2640U &&
                  tas::addr::kOffHmCtrlProxState == 0x2650U,
                  "Test 24: #228/#229 camera/hmCtrl offset constant mismatch!");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 24: VirtualAlloc reserve failed");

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
               "Test 24: commit hook page %zu failed", i);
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
               "Test 24: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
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
    const auto renderPtr  = reinterpret_cast<std::uintptr_t>(fakeRender.data());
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
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlPadCtrl)           = padCtrlPtr;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);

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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 24: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 240ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    // Distinct 64-bit sentinels for ALL vtables & easing fn ptrs that MUST NEVER be touched!
    const std::uintptr_t kSentSmoothVft = 0x0000000142F10440ULL;
    const std::uintptr_t kSentSmoothFn  = 0x0000000142174B10ULL;
    const std::uintptr_t kSentEyeVft    = 0x0000000142F10440ULL;
    const std::uintptr_t kSentEyeFn     = 0x0000000142174BC0ULL;
    const std::uintptr_t kSentProxVft   = 0x0000000142F13A28ULL;
    const std::uintptr_t kSentHmProxVft = 0x0000000142F13A28ULL;

    auto polluteAll = [&](float bias, bool validHmSelfPtrs) {
        *reinterpret_cast<std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamSmoothLerpVft) = kSentSmoothVft;
        *reinterpret_cast<std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamSmoothLerpFn)  = kSentSmoothFn;
        *reinterpret_cast<std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamEyeLerpVft)    = kSentEyeVft;
        *reinterpret_cast<std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamEyeLerpFn)     = kSentEyeFn;
        *reinterpret_cast<std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamProxViewVft)   = kSentProxVft;
        *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr  + tas::addr::kOffHmCtrlProxViewVft) = kSentHmProxVft;

        if (validHmSelfPtrs) {
            *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLPtr) =
                hmCtrlPtr + tas::addr::kOffHmCtrlWallRingL;
            *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRPtr) =
                hmCtrlPtr + tas::addr::kOffHmCtrlWallRingR;
        } else {
            *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLPtr) = 0xBAD00001ULL;
            *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRPtr) = 0xBAD00002ULL;
        }

        // Pollute startSmooth + smooth cEaseValue
        auto* pSm = reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamStartSmooth);
        pSm[0] = -10384.0f + bias; pSm[1] = 6712.5f + bias; pSm[2] = 20896.25f + bias;
        *reinterpret_cast<std::uint32_t*>(camUnitPtr + tas::addr::kOffCamStartSmoothPad) = 0xDEADBEEFU;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpCur)          = 0.25f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpStart)        = 0.75f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpTarget)       = 0.50f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpElapsed)      = 0.125f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpDur)          = 0.50f;
        *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffCamSmoothLerpDoneEdge) = 1U;

        // Pollute startEye + eye cEaseValue
        auto* pEy = reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamStartEye);
        pEy[0] = -439.97f + bias; pEy[1] = 123.5f + bias; pEy[2] = 567.75f + bias;
        *reinterpret_cast<std::uint32_t*>(camUnitPtr + tas::addr::kOffCamStartEyePad) = 0xCAFEBABEU;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamEyeLerpCur)          = 0.35f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamEyeLerpStart)        = 0.85f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamEyeLerpTarget)       = 0.65f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamEyeLerpElapsed)      = 0.25f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamEyeLerpDur)          = 0.75f;
        *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffCamEyeLerpDoneEdge) = 1U;

        // Pollute countdown (+0x17B0), world offsets (+0x540, +0x560), cam prox (+0x7B0..+0x7C0)
        *reinterpret_cast<std::int32_t*>(camUnitPtr + tas::addr::kOffCamResetLerpCountdown) = 2;
        auto* pWA = reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamWorldOffA);
        pWA[0] = 1.5f + bias; pWA[1] = -2.5f; pWA[2] = 3.5f;
        *reinterpret_cast<std::uint32_t*>(camUnitPtr + tas::addr::kOffCamWorldOffAPad) = 77U;
        auto* pWB = reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamWorldOffB);
        pWB[0] = -4.5f + bias; pWB[1] = 5.5f; pWB[2] = -6.5f;
        *reinterpret_cast<std::uint32_t*>(camUnitPtr + tas::addr::kOffCamWorldOffBPad) = 88U;
        auto* pPx = reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamProxOff);
        pPx[0] = 11.25f + bias; pPx[1] = -22.5f; pPx[2] = 33.75f;
        *reinterpret_cast<std::uint32_t*>(camUnitPtr + tas::addr::kOffCamProxOffPad) = 99U;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamProxOffDist)        = 44.5f;

        // Pollute hmCtrl proximity cache (+0x2630..+0x2640) & state (+0x2650)
        *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffX)           = 15.0f + bias;
        *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffY)           = 190.0f;
        *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffZ)           = -500.0f;
        *reinterpret_cast<std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffPad) = 123U;
        *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffDist)        = 50.0f;
        *reinterpret_cast<std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxState)  = 2U;
    };

    auto verifyCamCleanAndSentinelsIntact = [&]() -> bool {
        const auto* pSm = reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamStartSmooth);
        const auto* pEy = reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamStartEye);
        const auto* pWA = reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamWorldOffA);
        const auto* pWB = reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamWorldOffB);
        const auto* pPx = reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamProxOff);
        return pSm[0] == 0.0f && pSm[1] == 0.0f && pSm[2] == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(camUnitPtr + tas::addr::kOffCamStartSmoothPad) == 0U &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpCur) == 1.0f &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpStart) == 0.0f &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpTarget) == 1.0f &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpElapsed) == 0.0f &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpDur) == 0.0f &&
               *reinterpret_cast<const std::uint8_t*>(camUnitPtr + tas::addr::kOffCamSmoothLerpDoneEdge) == 0U &&
               pEy[0] == 0.0f && pEy[1] == 0.0f && pEy[2] == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(camUnitPtr + tas::addr::kOffCamStartEyePad) == 0U &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamEyeLerpCur) == 1.0f &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamEyeLerpStart) == 0.0f &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamEyeLerpTarget) == 1.0f &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamEyeLerpElapsed) == 0.0f &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamEyeLerpDur) == 0.0f &&
               *reinterpret_cast<const std::uint8_t*>(camUnitPtr + tas::addr::kOffCamEyeLerpDoneEdge) == 0U &&
               *reinterpret_cast<const std::int32_t*>(camUnitPtr + tas::addr::kOffCamResetLerpCountdown) == 0 &&
               pWA[0] == 0.0f && pWA[1] == 0.0f && pWA[2] == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(camUnitPtr + tas::addr::kOffCamWorldOffAPad) == 0U &&
               pWB[0] == 0.0f && pWB[1] == 0.0f && pWB[2] == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(camUnitPtr + tas::addr::kOffCamWorldOffBPad) == 0U &&
               pPx[0] == 0.0f && pPx[1] == 0.0f && pPx[2] == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(camUnitPtr + tas::addr::kOffCamProxOffPad) == 0U &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamProxOffDist) == 0.0f &&
               // Sentinels MUST remain bit-for-bit untouched!
               *reinterpret_cast<const std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamSmoothLerpVft) == kSentSmoothVft &&
               *reinterpret_cast<const std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamSmoothLerpFn) == kSentSmoothFn &&
               *reinterpret_cast<const std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamEyeLerpVft) == kSentEyeVft &&
               *reinterpret_cast<const std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamEyeLerpFn) == kSentEyeFn &&
               *reinterpret_cast<const std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamProxViewVft) == kSentProxVft &&
               *reinterpret_cast<const std::uintptr_t*>(hmCtrlPtr  + tas::addr::kOffHmCtrlProxViewVft) == kSentHmProxVft;
    };

    auto verifyHmProxClean = [&]() -> bool {
        return *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffX) == 0.0f &&
               *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffY) == 0.0f &&
               *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffZ) == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffPad) == 0U &&
               *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffDist) == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxState) == 0U;
    };

    auto stepRestartToF0 = [&]() {
        callMainTick(mhMainPtr); // IssueRequest -> WaitingLeave
        g_mockBiq.status.loading = 1U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl
        g_mockBiq.status.loading      = 0U;
        g_mockBiq.status.restartStage = 0;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        callCmdUpdate(cmdCtrlPtr);
        callMainTick(mhMainPtr); // ExecuteFrame0SyncBarrier -> FlushCmdCtrlAndCameraSEH!
    };

    // --- (a) RECORD Frame-0 symmetry (`StartRecord(..., viaRestart=true)`) ---
    polluteAll(1.0f, /*validHmSelfPtrs=*/true);
    EXPECT(eng.StartRecord("cam24", /*viaRestart=*/true), "Test 24(a): StartRecord -r failed");
    stepRestartToF0();
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording &&
           verifyCamCleanAndSentinelsIntact() &&
           verifyHmProxClean(),
           "Test 24(a): RECORD Frame-0 did not cleanly reset camera lerp/prox/offsets or clobbered sentinels!");
    callMainTick(mhMainPtr); // Commit 1 frame so cam24 is playable

    // --- (b) PLAY Frame-0 symmetry (`StartPlay(..., viaRestart=true)`) ---
    polluteAll(2.0f, /*validHmSelfPtrs=*/true);
    EXPECT(eng.StartPlay("cam24", /*viaRestart=*/true), "Test 24(b): StartPlay -r failed");
    stepRestartToF0();
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing &&
           verifyCamCleanAndSentinelsIntact() &&
           verifyHmProxClean(),
           "Test 24(b): PLAY Frame-0 did not cleanly reset camera lerp/prox/offsets or clobbered sentinels!");

    // --- (c) Negative hmCtrl self-pointer guard: camUnit resets cleanly while hmCtrl stays untouched! ---
    polluteAll(3.0f, /*validHmSelfPtrs=*/false);
    EXPECT(eng.RequestRestart(66845U), "Test 24(c): RequestRestart failed");
    stepRestartToF0();
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused &&
           verifyCamCleanAndSentinelsIntact() &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffX) == 18.0f &&
           *reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxState) == 2U,
           "Test 24(c): Self-pointer guard failed — mutated hmCtrl when +0x2DB0/+0x2DD8 were invalid!");

    // --- (d) ReadCameraDiagSEH capture + FormatEmoteCamDiagDiff (`stEye`, `eyeT`, `prox`, `spr`, `off560`) + hash invariance ---
    const float stEyeRef[3]  = { -439.97f, 12.25f, 88.5f };
    const float proxRef[3]   = { 1.25f, -2.5f, 3.75f };
    const float sprRef[3]    = { 0.5f, -0.25f, 0.125f };
    const float off560Ref[3] = { 10.0f, 20.0f, 30.0f };
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamStartEye,  stEyeRef,  12U);
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamEyeLerpCur) = 1.0f;
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamProxOff,   proxRef,   12U);
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamSpringCur, sprRef,    12U);
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamWorldOffB, off560Ref, 12U);

    tas::TasTelemetrySnapshot snapRef{};
    EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 4708U, 0U, 0U, snapRef),
           "Test 24(d): CollectTelemetrySEH failed");
    EXPECT(snapRef.diag.camStartEye[0] == stEyeRef[0] &&
           snapRef.diag.camStartEye[2] == stEyeRef[2] &&
           snapRef.diag.camEyeLerpT == 1.0f &&
           snapRef.diag.camProxOff[1] == proxRef[1] &&
           snapRef.diag.camSpringPos[2] == sprRef[2] &&
           snapRef.diag.camWorldOff[0] == off560Ref[0],
           "Test 24(d): ReadCameraDiagSEH did not capture all 5 new diag fields!");

    // Confirm new diag fields NEVER affect stateHash32
    tas::TasDesyncFingerprint fpRef{}, fpMut{};
    tas::BuildFingerprintFromSnapshot(snapRef, fpRef);
    tas::TasTelemetrySnapshot snapMut = snapRef;
    std::uint32_t stEyeXBits = 0U;
    std::memcpy(&stEyeXBits, &snapMut.diag.camStartEye[0], 4U);
    stEyeXBits += 1U; // +1 ULP on stEye.x
    std::memcpy(&snapMut.diag.camStartEye[0], &stEyeXBits, 4U);
    snapMut.diag.camEyeLerpT      = 0.5f;
    snapMut.diag.camProxOff[0]   += 0.5f;
    snapMut.diag.camSpringPos[1] -= 0.5f;
    snapMut.diag.camWorldOff[2]  += 1.0f;
    tas::BuildFingerprintFromSnapshot(snapMut, fpMut);
    EXPECT(fpRef.stateHash32 == fpMut.stateHash32,
           "Test 24(d): New diag fields MUST NOT affect stateHash32!");

    char dBuf[2048]{};
    const std::uint32_t cnt0 = tas::FormatEmoteCamDiagDiff(snapRef.diag, snapRef.diag, dBuf, sizeof(dBuf));
    EXPECT(cnt0 == 0U &&
           std::strstr(dBuf, "DIFFS=[NONE]") != nullptr &&
           std::strstr(dBuf, " stEye=(") != nullptr &&
           std::strstr(dBuf, " eyeT=0x3F800000(1.0000)") != nullptr &&
           std::strstr(dBuf, " prox=(") != nullptr &&
           std::strstr(dBuf, " spr=(") != nullptr &&
           std::strstr(dBuf, " off560=(") != nullptr,
           "Test 24(d): Identical diag formatting mismatch (cnt=%u buf='%s')", cnt0, dBuf);

    const std::uint32_t cnt5 = tas::FormatEmoteCamDiagDiff(snapRef.diag, snapMut.diag, dBuf, sizeof(dBuf));
    EXPECT(cnt5 == 5U &&
           std::strstr(dBuf, "DIFFS=[stEye,eyeT,prox,spr,off560]") != nullptr &&
           std::strstr(dBuf, " *stEye=(") != nullptr &&
           std::strstr(dBuf, " *eyeT=0x3F800000(1.0000)->0x3F000000(0.5000)") != nullptr &&
           std::strstr(dBuf, " *prox=(") != nullptr &&
           std::strstr(dBuf, " *spr=(") != nullptr &&
           std::strstr(dBuf, " *off560=(") != nullptr,
           "Test 24(d): Diff diag formatting mismatch (cnt=%u buf='%s')", cnt5, dBuf);

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\cam24.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\cam24.fp.bin");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #228/#229 F0 camera lerp/prox/world-offset reset (RECORD+PLAY symmetry, fn-ptr/vft sentinels, hmCtrl guard) & stEye/eyeT/prox/spr/off560 diag verified!\n");
    return true;
}
