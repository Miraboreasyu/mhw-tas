// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 07
// ============================================================================
#include "test_common.h"

bool Test_AutoSkipCgAndUnattendedAutoVerify() {
    static_assert(tas::addr::kOffMhMainEventDemo == 0xAF940U &&
                  tas::addr::kOffEventDemoObj == 0x0038U &&
                  tas::addr::kOffEventDemoState == 0x0058U &&
                  tas::addr::kOffEventDemoSkipReq == 0x0090U &&
                  tas::addr::kOffEventDemoLocked == 0x04D3U &&
                  tas::addr::kOffEventDemoMiniState == 0x049CU &&
                  tas::addr::kOffEventDemoMiniSkipReq == 0x04A8U &&
                  tas::addr::kOffEventDemoMiniObj == 0x04B0U &&
                  tas::addr::kOffSMhPadActionSkipMask == 0x1054U &&
                  tas::addr::kOffMhGuiOverlayBlock == 0x146CAU,
                  "Test 16: #137/#138 offset constant mismatch!");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 16: VirtualAlloc reserve failed");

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
               "Test 16: commit hook page %zu failed", i);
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
               "Test 16: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeMhRender(0x20000U, 0U);
    std::vector<std::uint8_t> fakeEventDemo(0x1000U, 0U);
    std::vector<std::uint8_t> fakeDemoObjA(0x100U, 0U);
    std::vector<std::uint8_t> fakeDemoObjB(0x100U, 0U);
    std::vector<std::uint8_t> fakeSMhGui(0x16000U, 0U);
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

    const auto mhMainPtr    = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto mhRenderPtr  = reinterpret_cast<std::uintptr_t>(fakeMhRender.data());
    const auto evDemoPtr    = reinterpret_cast<std::uintptr_t>(fakeEventDemo.data());
    const auto demoObjAPtr  = reinterpret_cast<std::uintptr_t>(fakeDemoObjA.data());
    const auto demoObjBPtr  = reinterpret_cast<std::uintptr_t>(fakeDemoObjB.data());
    const auto guiPtr       = reinterpret_cast<std::uintptr_t>(fakeSMhGui.data());
    const auto camSysPtr    = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr   = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sPlayerPtr   = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr        = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto sQuestPtr    = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto cmdCtrlPtr   = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto padPtr       = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr        = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr     = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr    = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = mhRenderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhGuiPtr)      = guiPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainEventDemo)     = evDemoPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate)    = 1U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainTargetFps)                = 60.0f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval) = 1U;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 1U; // Cutscene locked initially
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;
    *reinterpret_cast<std::uint8_t*>(demoObjBPtr + tas::addr::kOffUnitAliveFlags)    = 0x0EU;

    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;     // inQuest
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U; // Q66845
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\mhw_tas.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\autoverify.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\auto16.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\auto16.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");

    // Save 4-frame tape `auto16.mtas`
    {
        tas::PagedFrameBuffer buf;
        for (int i = 0; i < 4; ++i) {
            tas::TasFrame fr{};
            fr.flags = tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1;
            buf.pushBack(fr);
        }
        tas::TasTapeMeta meta{};
        meta.questId     = 66845U;
        meta.totalFrames = 4U;
        std::vector<tas::TasTapeMarker> markers;
        std::string saveErr;
        EXPECT(tas::SaveTapeMtas("build\\test_tas_engine_tmp\\tas\\auto16.mtas", buf, meta, markers, &saveErr),
               "Test 16: SaveTapeMtas(auto16) failed: %s", saveErr.c_str());
    }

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

    BetterINQ_ApiV1 mockBiqApi{};
    mockBiqApi.structSize       = sizeof(BetterINQ_ApiV1);
    mockBiqApi.version          = BETTERINQ_API_VERSION_1;
    mockBiqApi.Release          = &MockBiq_Release;
    mockBiqApi.GetStatus        = &MockBiq_GetStatus;
    mockBiqApi.RequestRestart   = &MockBiq_RequestRestart;
    mockBiqApi.GetCommandStatus = &MockBiq_GetCommandStatus;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 16: Init failed");
    EXPECT(eng.GetAutoSkipCg(), "Test 16: Default auto_skip_cg should be true");

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callPadMove   = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto clearUiPad = [&]() {
        *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn)   = 0U;
        *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadTrig) = 0U;
    };
    auto getUiPadTrg = [&]() -> std::uint32_t {
        return *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadTrig);
    };
    auto getUiPadOn = [&]() -> std::uint32_t {
        return *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn);
    };

    // --- (a) QoL 1: Path A + custom remap mask + 10F cooldown + overlay block + Path B + safety guards ---
    const std::uint32_t kCustomSkipMask = 0x00000040U;
    *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadActionSkipMask) = kCustomSkipMask;
    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock)     = 0U;
    *reinterpret_cast<std::uintptr_t*>(evDemoPtr + tas::addr::kOffEventDemoObj)     = demoObjAPtr;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)    = 5U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoSkipReq)   = 0U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoLocked)    = 0U;

    clearUiPad();
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT((getUiPadTrg() & kCustomSkipMask) == kCustomSkipMask &&
           (getUiPadOn() & kCustomSkipMask) == kCustomSkipMask,
           "Test 16(a): Path A did not pulse live remap mask 0x%X (trg=0x%X on=0x%X)",
           kCustomSkipMask, getUiPadTrg(), getUiPadOn());

    // Cooldown: next 9 frames MUST NOT pulse; 10th frame MUST pulse again
    for (int f = 1; f <= 9; ++f) {
        clearUiPad();
        callMainTick(mhMainPtr);
        callPadMove(padPtr);
        EXPECT(getUiPadTrg() == 0U, "Test 16(a): Cooldown violated at delta=%dF (trg=0x%X)", f, getUiPadTrg());
    }
    clearUiPad();
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT((getUiPadTrg() & kCustomSkipMask) == kCustomSkipMask,
           "Test 16(a): Expected skip re-pulse after 10F cooldown (trg=0x%X)", getUiPadTrg());

    // Overlay block (`+0x146CA == 1`) MUST suppress pulse even after 10F cooldown!
    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock) = 1U;
    for (int f = 0; f < 11; ++f) {
        clearUiPad();
        callMainTick(mhMainPtr);
        callPadMove(padPtr);
        EXPECT(getUiPadTrg() == 0U, "Test 16(a): Overlay block (+0x146CA=1) failed to suppress CG skip!");
    }
    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock) = 0U;

    // Path B (short mini-demo) + fallback mask `kPadBitStart = 0x10` when +0x1054 == 0!
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)        = 0U; // Path A off
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoMiniState)    = 2U; // Path B on
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoMiniSkipReq)   = 0U;
    *reinterpret_cast<std::uintptr_t*>(evDemoPtr + tas::addr::kOffEventDemoMiniObj)     = demoObjBPtr;
    *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadActionSkipMask)     = 0U; // Fallback 0x10
    clearUiPad();
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT((getUiPadTrg() & tas::kPadBitStart) == tas::kPadBitStart,
           "Test 16(a): Path B with fallback kPadBitStart (0x10) failed (trg=0x%X)", getUiPadTrg());

    // Advance past cooldown, then test all 4 strict non-trigger guards!
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)        = 5U;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoMiniState)    = 0U;
    *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadActionSkipMask)     = kCustomSkipMask;
    for (int f = 0; f < 10; ++f) callMainTick(mhMainPtr);

    // Guard 1: playerControllable == true -> MUST NOT pulse (zero Pause-menu risk!)
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    clearUiPad();
    callMainTick(mhMainPtr);
    callCmdUpdate(cmdCtrlPtr);
    callPadMove(padPtr);
    EXPECT(getUiPadTrg() == 0U, "Test 16(a): Fired CG skip while playerControllable==1!");
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 1U;

    // Guard 2: !inQuest (Hub) -> MUST NOT pulse!
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    clearUiPad();
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT(getUiPadTrg() == 0U, "Test 16(a): Fired CG skip in Hub (!inQuest)!");
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;

    // Guard 3: auto_skip_cg = 0 -> MUST NOT pulse! + (b) mhw_tas.ini persistence round-trip!
    EXPECT(eng.SetAutoSkipCg(false), "Test 16(b): SetAutoSkipCg(false) failed to write mhw_tas.ini");
    clearUiPad();
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT(getUiPadTrg() == 0U, "Test 16(a): Fired CG skip when auto_skip_cg == 0!");

    std::string cfgText;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\mhw_tas.ini", cfgText) &&
           cfgText.find("auto_skip_cg = 0") != std::string::npos,
           "Test 16(b): mhw_tas.ini missing auto_skip_cg = 0:\n%s", cfgText.c_str());

    eng.Shutdown();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 16(b): Re-Init failed");
    EXPECT(!eng.GetAutoSkipCg(), "Test 16(b): auto_skip_cg=0 did not persist across Init!");
    EXPECT(eng.SetAutoSkipCg(true), "Test 16(b): SetAutoSkipCg(true) failed");
    eng.Shutdown();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 16(b): Re-Init #2 failed");
    EXPECT(eng.GetAutoSkipCg(), "Test 16(b): auto_skip_cg=1 did not persist across Init!");

    // Guard 4: Active Recording mode -> MUST NOT pulse CG skip!
    EXPECT(eng.StartRecord("cg16_rec", false), "Test 16(a): StartRecord failed");
    callMainTick(mhMainPtr);
    clearUiPad();
    callPadMove(padPtr);
    EXPECT(getUiPadTrg() == 0U, "Test 16(a): Fired CG skip during active Recording!");
    EXPECT(eng.Stop(), "Test 16(a): Stop failed");
    callMainTick(mhMainPtr);
    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\cg16_rec.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\cg16_rec.fp.bin");

    // --- (c1) QoL 2: `autoverify.ini` Hub -> settle -> atomic oneshot consume -> verify 2 --ff (with CG skip!) -> exitCode=0 ---
    {
        FILE* jf = nullptr;
        EXPECT(fopen_s(&jf, "build\\test_tas_engine_tmp\\tas\\autoverify.ini", "wb") == 0 && jf != nullptr,
               "Test 16(c1): Failed to create autoverify.ini");
        std::fprintf(jf,
                     "[autoverify]\n"
                     "enabled = 1\n"
                     "oneshot = 1\n"
                     "tape = auto16\n"
                     "trials = 2\n"
                     "ff = compare\n"
                     "quest_id = 0\n"
                     "auto_exit = 1\n"
                     "auto_skip_cg = 1\n"
                     "ready_settle_ms = 120\n");
        std::fclose(jf);
    }

    // Start in Hub (`!inQuest`)
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 0U;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState) = 0U;
    g_fakeRngMode     = kMhwRngModeSelective;
    g_fakeEpochResets = 0ULL;
    g_mockBiq         = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 1U;
    g_mockBiq.status.loading         = 0U;
    g_mockBiq.status.restartStage    = 0;

    MockExitState16 exitSt{};
    EXPECT(eng.Init(&fakeHost, 1U), "Test 16(c1): Init with autoverify.ini failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 116ULL);
    eng.SetCustomProcessExitForTest(&MockExitCb16, &exitSt);
    EXPECT(eng.GetStatusSnapshot().autoVerifyArmed, "Test 16(c1): autoVerifyArmed should be true after Init");

    // First tick inside 120ms settle MUST stay Idle & armed
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle && eng.GetStatusSnapshot().autoVerifyArmed,
           "Test 16(c1): Fired prematurely before ready_settle_ms!");

    ::Sleep(140);
    callMainTick(mhMainPtr); // Settle elapsed -> consumes oneshot enabled=0 & starts Hub warm-up entry (`Restarting`)!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && !eng.GetStatusSnapshot().autoVerifyArmed,
           "Test 16(c1): Hub-origin AutoVerify did not enter Restarting warm-up after ready_settle_ms (mode=%u)!",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));

    std::string consumedIni;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\autoverify.ini", consumedIni) &&
           consumedIni.find("enabled = 0") != std::string::npos,
           "Test 16(c1): Oneshot autoverify.ini was NOT atomically rewritten to enabled=0 BEFORE run:\n%s",
           consumedIni.c_str());

    // Warm-up Hub -> Loading -> Quest 66845 Opening CG (Path A) during WaitingControl -> auto-skip -> launches Verify10!
    callMainTick(mhMainPtr); // IssueRequest (warmup req #1) -> WaitingLeave
    EXPECT(g_mockBiq.requestCount == 1U, "Test 16(c1): Expected warm-up RequestRestart #1 (got %u)", g_mockBiq.requestCount);
    g_mockBiq.status.loading = 1U;
    callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 1U;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)   = 5U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoSkipReq)  = 0U;
    clearUiPad();
    callMainTick(mhMainPtr); // Still in CG (WaitingControl, not controllable yet)
    callPadMove(padPtr);     // MUST auto-skip opening CG during warm-up WaitingControl!
    EXPECT((getUiPadTrg() & kCustomSkipMask) == kCustomSkipMask,
           "Test 16(c1): Auto-skip CG did not fire during warm-up WaitingControl!");

    // Warm-up CG skipped -> player controllable -> warm-up completes -> immediately launches 2-trial in-quest Verify10!
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoSkipReq)  = 1U;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)   = 0U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // Warm-up Frame-0 completes -> StartVerify10OnMainThread (mode=Verify10, stage=IssueRequest)
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Verify10,
           "Test 16(c1): Warm-up completion did not launch Verify10 (mode=%u)!",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));

    // Trial 1 in-quest QuickReset -> Loading -> Frame-0 (Trial 1 @ 1x)
    callMainTick(mhMainPtr); // IssueRequest (Trial 1 req #2, preInQ=1!) -> WaitingLeave
    EXPECT(g_mockBiq.requestCount == 2U, "Test 16(c1): Expected Trial 1 in-quest RequestRestart #2 (got %u)", g_mockBiq.requestCount);
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // Frame-0 Trial 1 (1x)
    EXPECT(!eng.GetStatusSnapshot().turboActive, "Test 16(c1): Trial 1 should be 1x");
    for (int f = 1; f < 4; ++f) callMainTick(mhMainPtr);
    callMainTick(mhMainPtr); // Completes Trial 1 -> issues Restart Trial 2 (req #3)!

    // Trial 2 in-quest QuickReset -> Frame-0 latches (Trial 2 @ TURBO) -> completes -> exitCode == 0!
    EXPECT(g_mockBiq.requestCount == 3U, "Test 16(c1): Expected Trial 2 in-quest RequestRestart #3 (got %u)", g_mockBiq.requestCount);
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // Frame-0 Trial 2 (TURBO)
    EXPECT(eng.GetStatusSnapshot().turboActive, "Test 16(c1): Trial 2 should be TURBO");
    for (int f = 1; f < 4; ++f) callMainTick(mhMainPtr);
    callMainTick(mhMainPtr); // Completes Trial 2 -> COMPLETE + Restore + ExitCb(0)!

    EXPECT(exitSt.count == 1U && exitSt.code == 0U &&
           eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           !eng.GetStatusSnapshot().turboActive,
           "Test 16(c1): Expected clean exit callback with code=0 (cnt=%u code=%u mode=%u)",
           exitSt.count, exitSt.code, static_cast<unsigned>(eng.GetStatusSnapshot().mode));

    std::string repAuto;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repAuto) &&
           repAuto.find("status = COMPLETE") != std::string::npos &&
           repAuto.find("trials_passed = 2 / 2") != std::string::npos &&
           repAuto.find("mode=1x") != std::string::npos &&
           repAuto.find("mode=TURBO") != std::string::npos,
           "Test 16(c1): verify10_report.txt content unexpected:\n%s", repAuto.c_str());

    eng.Shutdown();

    // --- (c2) QoL 2: Missing tape with `auto_exit=1` -> writes `ABORTED_LOAD_FAIL` + exits with code 1! ---
    {
        FILE* jf = nullptr;
        EXPECT(fopen_s(&jf, "build\\test_tas_engine_tmp\\tas\\autoverify.ini", "wb") == 0 && jf != nullptr,
               "Test 16(c2): Failed to create missing-tape autoverify.ini");
        std::fprintf(jf,
                     "[autoverify]\n"
                     "enabled = 1\n"
                     "oneshot = 1\n"
                     "tape = nonexistent_tape_xyz\n"
                     "trials = 2\n"
                     "ff = compare\n"
                     "auto_exit = 1\n"
                     "ready_settle_ms = 0\n");
        std::fclose(jf);
    }
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");

    MockExitState16 exitFail{};
    EXPECT(eng.Init(&fakeHost, 1U), "Test 16(c2): Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 117ULL);
    eng.SetCustomProcessExitForTest(&MockExitCb16, &exitFail);
    callMainTick(mhMainPtr); // settle=0 -> consumes enabled=0, load fails -> ABORTED_LOAD_FAIL + exitCode=1!

    std::string repAbort;
    std::string iniAfterFail;
    EXPECT(exitFail.count == 1U && exitFail.code == 1U,
           "Test 16(c2): Expected exit callback with code=1 on missing tape (cnt=%u code=%u)",
           exitFail.count, exitFail.code);
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repAbort) &&
           repAbort.find("status = ABORTED_LOAD_FAIL") != std::string::npos,
           "Test 16(c2): Missing ABORTED_LOAD_FAIL in verify10_report.txt:\n%s", repAbort.c_str());
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\autoverify.ini", iniAfterFail) &&
           iniAfterFail.find("enabled = 0") != std::string::npos,
           "Test 16(c2): autoverify.ini not disarmed on load failure!");

    eng.Shutdown();

    // --- (c3) QoL 2: Hub warm-up entry abort (BetterINQ ERR_DORMANT) -> writes `ABORTED_WARMUP_*` + exits with code 1! ---
    {
        FILE* jf = nullptr;
        EXPECT(fopen_s(&jf, "build\\test_tas_engine_tmp\\tas\\autoverify.ini", "wb") == 0 && jf != nullptr,
               "Test 16(c3): Failed to create warmup-abort autoverify.ini");
        std::fprintf(jf,
                     "[autoverify]\n"
                     "enabled = 1\n"
                     "oneshot = 1\n"
                     "tape = auto16\n"
                     "trials = 2\n"
                     "ff = compare\n"
                     "quest_id = 66845\n"
                     "auto_exit = 1\n"
                     "ready_settle_ms = 0\n");
        std::fclose(jf);
    }
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 0U;
    g_mockBiq = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 1U;
    g_mockBiq.setStage1OnReq         = false;
    g_mockBiq.cmdState               = BETTERINQ_CMD_FAILED;
    g_mockBiq.cmdResult              = BETTERINQ_ERR_DORMANT;

    MockExitState16 exitWarmupFail{};
    EXPECT(eng.Init(&fakeHost, 1U), "Test 16(c3): Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 118ULL);
    eng.SetCustomProcessExitForTest(&MockExitCb16, &exitWarmupFail);
    callMainTick(mhMainPtr); // settle=0 -> Hub warm-up Restarting -> IssueRequest
    callMainTick(mhMainPtr); // WaitingLeave sees ERR_DORMANT -> ABORTED_WARMUP_BIQ_ASYNC_FAIL + exitCode=1!

    std::string repWarmupAbort;
    EXPECT(exitWarmupFail.count == 1U && exitWarmupFail.code == 1U,
           "Test 16(c3): Expected exit callback with code=1 on warm-up abort (cnt=%u code=%u)",
           exitWarmupFail.count, exitWarmupFail.code);
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repWarmupAbort) &&
           repWarmupAbort.find("status = ABORTED_WARMUP_") != std::string::npos,
           "Test 16(c3): Missing ABORTED_WARMUP_* in verify10_report.txt:\n%s", repWarmupAbort.c_str());

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\mhw_tas.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\autoverify.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\auto16.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\auto16.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #137/#138 QoL 1 (sEventDemo Path A/B auto-skip CG + guards + mhw_tas.ini) & QoL 2 (autoverify.ini settle/oneshot/verify/exit 0 & 1) verified!\n");
    return true;
}
