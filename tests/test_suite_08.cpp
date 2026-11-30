// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 08
// ============================================================================
#include "test_common.h"

// ---- Test 17: #144/#145 Complete Physical Input Isolation (3-Leak Closure):
//               (a) Pre-F0 `Restarting(Play)` & `Verify10(WaitingControl)` wipe physical pad (`cPad[0]`, `cPad[1]`,
//                   `+0xC28`), keyboard (`+0x2C24 |= 1`), and mouse (`+0x4C..+0x58`, PL/UI, deltas, `prev=cur`),
//                   while STRICTLY preserving QoL 1 opening-CG skip pulse in `cPad[1]`!
//               (b) Active playback mirrors `pad[0]` into `sMhPad+0xC28`, zeros `sMhMouse+0x4C..+0x58`, and
//                   restores `sMhKeyboard+0x2C20 = frame.activeDevice` even on a hybrid KBM frame with live clicks!
//               (c) Pre-F0 `Restarting(Record)` does NOT block live physical inputs! ----

bool Test_InputIsolationAndPreFrame0Blocking() {
    static_assert(tas::addr::kOffSMhMouseRawBtn0 == 0x004CU &&
                  tas::addr::kOffSMhMouseRawBtn1 == 0x0050U &&
                  tas::addr::kOffSMhMouseRawBtn2 == 0x0054U &&
                  tas::addr::kOffSMhMouseRawBtn3 == 0x0058U &&
                  tas::addr::kOffSMhPadMerged == 0x0C28U,
                  "Test 17: #144/#145 offset constant mismatch!");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 17: VirtualAlloc reserve failed");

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
               "Test 17: commit hook page %zu failed", i);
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
               "Test 17: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeEventDemo(0x1000U, 0U);
    std::vector<std::uint8_t> fakeDemoObjA(0x100U, 0U);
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

    const auto mhMainPtr   = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto evDemoPtr   = reinterpret_cast<std::uintptr_t>(fakeEventDemo.data());
    const auto demoObjAPtr = reinterpret_cast<std::uintptr_t>(fakeDemoObjA.data());
    const auto guiPtr      = reinterpret_cast<std::uintptr_t>(fakeSMhGui.data());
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
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 1U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;

    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\iso17.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\iso17.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\mhw_tas.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\autoverify.ini");

    // Save a hybrid KBM+Pad frame tape (`iso17.mtas`): pad[0]=Y+lx=0.75, hotbar=F2 (so ShouldEnforceGamepadUiMode==false),
    // kbm full flag set with activeDevice = 0!
    {
        tas::PagedFrameBuffer buf;
        for (int i = 0; i < 3; ++i) {
            tas::TasFrame fr{};
            fr.flags        = tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1 |
                              tas::kTasFrameFlagHasKbm | tas::kTasFrameFlagHasKbmFull;
            fr.activeDevice = 0U;
            fr.pad[0].on    = tas::kPadBitY;
            fr.pad[0].trg   = (i == 0) ? tas::kPadBitY : 0U;
            fr.pad[0].lx    = 0.75f;
            fr.pad[0].lMag  = 0.75f;
            fr.kbmHotbarOn  = tas::kHotbarBitF2;
            fr.kbm.plOn[1]  = (static_cast<std::uint32_t>(tas::kHotbarBitF2) << 14U);
            buf.pushBack(fr);
        }
        tas::TasTapeMeta meta{};
        meta.questId     = 66845U;
        meta.totalFrames = 3U;
        std::vector<tas::TasTapeMarker> markers;
        std::string saveErr;
        EXPECT(tas::SaveTapeMtas("build\\test_tas_engine_tmp\\tas\\iso17.mtas", buf, meta, markers, &saveErr),
               "Test 17: SaveTapeMtas(iso17) failed: %s", saveErr.c_str());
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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 17: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 118ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callPadMove   = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);
    const auto callKbMove    = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhKeyboardMove);
    const auto callMouseMove = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhMouseMove);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto polluteAllLiveInputs = [&]() {
        const std::size_t padOffs[3] = {
            tas::addr::kOffSMhPadMerged, tas::addr::kOffSMhPadGame, tas::addr::kOffSMhPadUi
        };
        for (std::size_t off : padOffs) {
            *reinterpret_cast<std::uint32_t*>(padPtr + off + tas::addr::kOffCPadOn)   = tas::kPadBitA | tas::kPadBitB;
            *reinterpret_cast<std::uint32_t*>(padPtr + off + tas::addr::kOffCPadTrig) = tas::kPadBitA;
            *reinterpret_cast<float*>(padPtr + off + tas::addr::kOffCPadLx)           = -0.9f;
            *reinterpret_cast<float*>(padPtr + off + tas::addr::kOffCPadHoldSec)      = 2.5f;
        }
        *reinterpret_cast<std::uint32_t*>(kbPtr + tas::addr::kOffKbSuppressMask)     = 0U;
        *reinterpret_cast<std::uint8_t*>(sMousePtr + tas::addr::kOffSMouseDiscardDelta) = 0U;
        *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn0) = 1U;
        *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn1) = 2U;
        *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn2) = 4U;
        *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn3) = 8U;
        *reinterpret_cast<std::int32_t*>(mousePtr + tas::addr::kOffSMhMouseDeltaX)   = 42;
        *reinterpret_cast<std::int32_t*>(mousePtr + tas::addr::kOffSMhMouseWheel)    = 3;
        *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseBtnOn)   = 0x05U;
        *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseUiBtnOn) = 0x03U;
        *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPos)     = 0x0000010000000200ULL;
        *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPrevPos) = 0x0000001000000020ULL;
        *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMouseUiPos)     = 0x0000010000000200ULL;
        *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMouseUiPrevPos) = 0x0000000500000005ULL;
    };

    // --- (a) Pre-F0 `Restarting(Play)` wipes ALL live pad/kb/mouse while preserving QoL 1 CG skip! ---
    EXPECT(eng.StartPlay("iso17", /*viaRestart=*/true), "Test 17(a): StartPlay -r failed");
    callMainTick(mhMainPtr); // Mode = Restarting(Play), WaitingLeave

    // Enter WaitingControl with opening CG Path A active
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 1U;
    *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadActionSkipMask) = 0x00000080U;
    *reinterpret_cast<std::uintptr_t*>(evDemoPtr + tas::addr::kOffEventDemoObj)     = demoObjAPtr;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)    = 5U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoSkipReq)   = 0U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoLocked)    = 0U;

    polluteAllLiveInputs();
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    callMouseMove(mousePtr);

    // Physical cPad[0] & cPadMerged MUST be 0; cPad[1] MUST have ONLY QoL 1 skip bit 0x80 (NOT live A|B)!
    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadMerged + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const float*>(padPtr + tas::addr::kOffSMhPadMerged + tas::addr::kOffCPadLx) == 0.0f &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn) == 0x80U &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadTrig) == 0x80U,
           "Test 17(a): Pre-F0 pad wipe or QoL 1 CG-skip ordering failed (merged=0x%X game=0x%X ui=0x%X/%X)!",
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadMerged + tas::addr::kOffCPadOn),
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn),
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn),
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadTrig));
    EXPECT((*reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbSuppressMask) & 1U) == 1U,
           "Test 17(a): Pre-F0 keyboard suppress (+0x2C24 |= 1) did not engage!");
    EXPECT(*reinterpret_cast<const std::uint8_t*>(sMousePtr + tas::addr::kOffSMouseDiscardDelta) == 1U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn0) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn3) == 0U &&
           *reinterpret_cast<const std::int32_t*>(mousePtr + tas::addr::kOffSMhMouseDeltaX) == 0 &&
           *reinterpret_cast<const std::int32_t*>(mousePtr + tas::addr::kOffSMhMouseWheel) == 0 &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseBtnOn) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseUiBtnOn) == 0U &&
           *reinterpret_cast<const std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPrevPos) ==
               *reinterpret_cast<const std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPos),
           "Test 17(a): Pre-F0 mouse block failed to clear raw/PL/UI/deltas or equalize prev=cur!");

    // --- (b) Active Playing (hybrid KBM frame): mirror pad[0] -> +0xC28, zero raw mouse, restore activeDevice=0! ---
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)   = 0U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // Latches Frame-0 -> Playing F0!

    polluteAllLiveInputs();
    callPadMove(padPtr);
    callKbMove(kbPtr);
    // Simulate sMhMouse::move (0x140489892) setting sMhKeyboard+0x2C20 = 1 right before our Hook #6 post-orig runs!
    *reinterpret_cast<std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag) = 1U;
    callMouseMove(mousePtr);

    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadMerged + tas::addr::kOffCPadOn) == tas::kPadBitY &&
           *reinterpret_cast<const float*>(padPtr + tas::addr::kOffSMhPadMerged + tas::addr::kOffCPadLx) == 0.75f &&
           *reinterpret_cast<const float*>(padPtr + tas::addr::kOffSMhPadMerged + tas::addr::kOffCPadHoldSec + 12U * 4U) > 0.0f,
           "Test 17(b): Active playback did not mirror pad[0] into sMhPad+0xC28!");
    EXPECT(*reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn0) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn1) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn2) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn3) == 0U &&
           *reinterpret_cast<const std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag) == 0U,
           "Test 17(b): Hook #6 did not zero raw mouse +0x4C..+0x58 or restore sMhKeyboard+0x2C20=0 on hybrid frame!");

    EXPECT(eng.Stop(), "Test 17(b): Stop failed");
    callMainTick(mhMainPtr);

    // --- (c) Pre-F0 `Restarting(Record)` MUST ALSO block live physical inputs (prevents pre-F0 movement F0 desync),
    //         while preserving QoL 1 CG skip and immediately unlocking + capturing live inputs at Frame-0! ---
    EXPECT(eng.StartRecord("rec17", /*viaRestart=*/true), "Test 17(c): StartRecord -r failed");
    callMainTick(mhMainPtr); // Mode = Restarting(Record), WaitingLeave

    // Enter WaitingControl with opening CG Path A active
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 1U;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)   = 5U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoSkipReq)  = 0U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoLocked)   = 0U;

    polluteAllLiveInputs();
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    callMouseMove(mousePtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadMerged + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const float*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadLx) == 0.0f &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn) == 0x80U &&
           (*reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbSuppressMask) & 1U) == 1U &&
           *reinterpret_cast<const std::uint8_t*>(sMousePtr + tas::addr::kOffSMouseDiscardDelta) == 1U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn0) == 0U,
           "Test 17(c): Pre-F0 Restarting(Record) MUST block live physical pad/kb/mouse while preserving CG skip!");

    // Latch Frame-0 -> Recording: ClearPreRestartInputBlockSEH clears suppress/discard flags & F0 captures live inputs!
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)   = 0U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // Latches Frame-0 -> Recording!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording &&
           (*reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbSuppressMask) & 1U) == 0U &&
           *reinterpret_cast<const std::uint8_t*>(sMousePtr + tas::addr::kOffSMouseDiscardDelta) == 0U,
           "Test 17(c): Frame-0 Record latch did not clear pre-restart kb suppress / mouse discard flags!");

    polluteAllLiveInputs();
    callPadMove(padPtr);
    callKbMove(kbPtr);
    callMouseMove(mousePtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn) == (tas::kPadBitA | tas::kPadBitB) &&
           (*reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbSuppressMask) & 1U) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn0) == 1U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseBtnOn) == 0x05U,
           "Test 17(c): Active Recording @ F0 MUST NOT block live physical inputs!");

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\iso17.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\iso17.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rec17.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rec17.fp.bin");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #144/#145 3-leak input isolation (pre-F0 Play/Record/Verify block before CG skip, F0 Record unlock, sMhMouse+0x4C..+0x58/activeDevice, sMhPad+0xC28 mirror) verified!\n");
    return true;
}
