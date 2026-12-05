// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 44
//  Regression suite for `auto_skip_cg = OFF` manual cutscene skip passthrough
//  (Gamepad `cPad[1]` `actionSkipMask` + Keyboard `sMhKeyboard+0x13E0/+0x13F0`
//   Path A action 0x15 / Path B action 0x15|1) with 0-ULP F0 isolation.
// ============================================================================
#include "test_common.h"

namespace {

struct FakeLiveKbState44 {
    std::uint32_t plOn[4]{};
    std::uint32_t plTrig[4]{};
    std::uint32_t plRel[4]{};
    std::uint32_t plRep[4]{};
    std::uint64_t uiOn  = 0ULL;
    std::uint64_t uiTrg = 0ULL;
    float         camYaw   = 0.0f;
    float         camPitch = 0.0f;
    std::uint32_t suppressedCalls   = 0U;
    std::uint32_t unsuppressedCalls = 0U;
};

static FakeLiveKbState44 g_fakeKb44{};

// Faithful simulation of MHW 15.23 `sMhKeyboard::move` (`0x140485d90`):
// checks bit 0 of `+0x2C24` (`kOffKbSuppressMask`), zeroes all action/UI/cam state if set,
// otherwise populates live keys and sets `+0x2C20 = 1`, then clears `+0x2C24` at exit (`0x140485f06`).
static void __fastcall FakeSMhKeyboardMoveBody44(std::uintptr_t sMhKb) noexcept {
    auto* pSuppress = reinterpret_cast<std::uint32_t*>(sMhKb + tas::addr::kOffKbSuppressMask);
    auto* pOn       = reinterpret_cast<std::uint32_t*>(sMhKb + tas::addr::kOffKbActionOnBase);
    auto* pTrg      = reinterpret_cast<std::uint32_t*>(sMhKb + tas::addr::kOffKbActionTrigBase);
    auto* pRel      = reinterpret_cast<std::uint32_t*>(sMhKb + tas::addr::kOffKbActionRelBase);
    auto* pRep      = reinterpret_cast<std::uint32_t*>(sMhKb + tas::addr::kOffKbActionRepBase);
    auto* pHold     = reinterpret_cast<float*>(sMhKb + tas::addr::kOffKbActionHoldBase);

    if ((*pSuppress & 1U) != 0U) {
        ++g_fakeKb44.suppressedCalls;
        for (int i = 0; i < 4; ++i) {
            pOn[i] = 0U; pTrg[i] = 0U; pRel[i] = 0U; pRep[i] = 0U;
        }
        *reinterpret_cast<std::uint64_t*>(sMhKb + tas::addr::kOffKbUiOn)   = 0ULL;
        *reinterpret_cast<std::uint64_t*>(sMhKb + tas::addr::kOffKbUiTrig) = 0ULL;
        *reinterpret_cast<std::uint64_t*>(sMhKb + tas::addr::kOffKbUiRel)  = 0ULL;
        *reinterpret_cast<std::uint64_t*>(sMhKb + tas::addr::kOffKbUiRep)  = 0ULL;
        *reinterpret_cast<std::uint64_t*>(sMhKb + tas::addr::kOffKbUiAux)  = 0ULL;
        *reinterpret_cast<float*>(sMhKb + tas::addr::kOffKbCamTimer0)      = 0.01f;
        *reinterpret_cast<float*>(sMhKb + tas::addr::kOffKbCamTimer1)      = 0.01f;
        *reinterpret_cast<float*>(sMhKb + tas::addr::kOffKbCamYaw)         = 0.0f;
        *reinterpret_cast<float*>(sMhKb + tas::addr::kOffKbCamPitch)       = 0.0f;
        *reinterpret_cast<float*>(sMhKb + tas::addr::kOffKbCamYaw2)        = 0.0f;
        *reinterpret_cast<float*>(sMhKb + tas::addr::kOffKbCamPitch2)      = 0.0f;
        *reinterpret_cast<std::uint64_t*>(sMhKb + tas::addr::kOffKbCamAux0)= 0ULL;
        *reinterpret_cast<std::uint64_t*>(sMhKb + tas::addr::kOffKbCamAux1)= 0ULL;
    } else {
        ++g_fakeKb44.unsuppressedCalls;
        for (int i = 0; i < 4; ++i) {
            pOn[i]  = g_fakeKb44.plOn[i];
            pTrg[i] = g_fakeKb44.plTrig[i];
            pRel[i] = g_fakeKb44.plRel[i];
            pRep[i] = g_fakeKb44.plRep[i];
        }
        for (std::uint32_t id = 0U; id < tas::addr::kKbActionHoldCount; ++id) {
            pHold[id] = (((pOn[id >> 5U] >> (id & 31U)) & 1U) != 0U) ? 0.5f : 0.0f;
        }
        *reinterpret_cast<std::uint64_t*>(sMhKb + tas::addr::kOffKbUiOn)   = g_fakeKb44.uiOn;
        *reinterpret_cast<std::uint64_t*>(sMhKb + tas::addr::kOffKbUiTrig) = g_fakeKb44.uiTrg;
        *reinterpret_cast<std::uint64_t*>(sMhKb + tas::addr::kOffKbUiRel)  = 0x55ULL;
        *reinterpret_cast<std::uint64_t*>(sMhKb + tas::addr::kOffKbUiRep)  = 0xAAULL;
        *reinterpret_cast<std::uint64_t*>(sMhKb + tas::addr::kOffKbUiAux)  = 0x77ULL;
        *reinterpret_cast<float*>(sMhKb + tas::addr::kOffKbCamTimer0)      = 0.25f;
        *reinterpret_cast<float*>(sMhKb + tas::addr::kOffKbCamTimer1)      = 0.25f;
        *reinterpret_cast<float*>(sMhKb + tas::addr::kOffKbCamYaw)         = g_fakeKb44.camYaw;
        *reinterpret_cast<float*>(sMhKb + tas::addr::kOffKbCamPitch)       = g_fakeKb44.camPitch;
        *reinterpret_cast<float*>(sMhKb + tas::addr::kOffKbCamYaw2)        = g_fakeKb44.camYaw;
        *reinterpret_cast<float*>(sMhKb + tas::addr::kOffKbCamPitch2)      = g_fakeKb44.camPitch;
        *reinterpret_cast<std::uint64_t*>(sMhKb + tas::addr::kOffKbCamAux0)= 0x1234ULL;
        *reinterpret_cast<std::uint64_t*>(sMhKb + tas::addr::kOffKbCamAux1)= 0x5678ULL;
        *reinterpret_cast<std::uint8_t*>(sMhKb + tas::addr::kOffKbActiveDeviceFlag) = 1U;
    }
    *pSuppress = 0U;
}

} // namespace

bool Test_ManualCgSkipWhenAutoSkipOff() {
    static_assert(tas::addr::kKbActionCgSkipBitA == 0x15U &&
                  tas::addr::kKbActionCgSkipBitBAlt == 0x01U &&
                  tas::addr::kKbActionCgSkipMaskA == 0x00200000U &&
                  tas::addr::kKbActionCgSkipMaskB == 0x00200002U,
                  "Test 44: sEventDemo keyboard skip action bitmask mismatch!");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 44: VirtualAlloc reserve failed");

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
        { 8U, { 0x48, 0x83, 0xC4, 0x68, 0x41, 0x5D, 0x5E, 0xC3 } }, { 3U, { 0xB0, 0x01, 0xC3 } },
        { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 44: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U || i == tas::addr::kHookKeyboardMove) {
            auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
            tail[0] = 0xFFU; tail[1] = 0x25U;
            std::memset(tail + 2U, 0, 4U);
            const std::uint64_t bodyAddr = (i == 0U)
                ? reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15)
                : reinterpret_cast<std::uintptr_t>(&FakeSMhKeyboardMoveBody44);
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
               "Test 44: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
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

    const auto mhMainPtr   = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto evDemoPtr   = reinterpret_cast<std::uintptr_t>(fakeEventDemo.data());
    const auto demoObjAPtr = reinterpret_cast<std::uintptr_t>(fakeDemoObjA.data());
    const auto demoObjBPtr = reinterpret_cast<std::uintptr_t>(fakeDemoObjB.data());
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
    *reinterpret_cast<std::uint8_t*>(demoObjBPtr + tas::addr::kOffUnitAliveFlags)    = 0x0EU;

    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\cg44.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\cg44.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\mhw_tas.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\autoverify.ini");

    {
        tas::PagedFrameBuffer buf;
        for (int i = 0; i < 3; ++i) {
            tas::TasFrame fr{};
            fr.flags = tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1;
            buf.pushBack(fr);
        }
        tas::TasTapeMeta meta{};
        meta.questId     = 66845U;
        meta.totalFrames = 3U;
        std::vector<tas::TasTapeMarker> markers;
        std::string saveErr;
        EXPECT(tas::SaveTapeMtas("build\\test_tas_engine_tmp\\tas\\cg44.mtas", buf, meta, markers, &saveErr),
               "Test 44: SaveTapeMtas(cg44) failed: %s", saveErr.c_str());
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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 44: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 144ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callPadMove   = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);
    const auto callKbMove    = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhKeyboardMove);
    const auto callMouseMove = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhMouseMove);

    const std::uint32_t kCustomSkipMask = 0x00000080U;
    auto seedLiveInputs = [&](std::uint32_t padSkipBits, bool includeKbSkipA, bool includeKbSkipBAlt) {
        const std::size_t padOffs[3] = {
            tas::addr::kOffSMhPadMerged, tas::addr::kOffSMhPadGame, tas::addr::kOffSMhPadUi
        };
        for (std::size_t off : padOffs) {
            *reinterpret_cast<std::uint32_t*>(padPtr + off + tas::addr::kOffCPadOn)   = tas::kPadBitA | tas::kPadBitB | padSkipBits;
            *reinterpret_cast<std::uint32_t*>(padPtr + off + tas::addr::kOffCPadTrig) = tas::kPadBitA | padSkipBits;
            *reinterpret_cast<std::uint32_t*>(padPtr + off + tas::addr::kOffCPadRel)  = tas::kPadBitB;
            *reinterpret_cast<std::uint32_t*>(padPtr + off + tas::addr::kOffCPadRep)  = tas::kPadBitA;
            *reinterpret_cast<float*>(padPtr + off + tas::addr::kOffCPadLx)           = -0.85f;
            *reinterpret_cast<float*>(padPtr + off + tas::addr::kOffCPadLy)           =  0.75f;
            *reinterpret_cast<float*>(padPtr + off + tas::addr::kOffCPadLt)           =  0.90f;
            *reinterpret_cast<float*>(padPtr + off + tas::addr::kOffCPadHoldSec)      =  1.75f;
        }
        g_fakeKb44.plOn[0]   = 0x0000001DU | (includeKbSkipA ? tas::addr::kKbActionCgSkipMaskA : 0U)
                                           | (includeKbSkipBAlt ? (1U << tas::addr::kKbActionCgSkipBitBAlt) : 0U);
        g_fakeKb44.plTrig[0] = 0x0000000CU | (includeKbSkipA ? tas::addr::kKbActionCgSkipMaskA : 0U)
                                           | (includeKbSkipBAlt ? (1U << tas::addr::kKbActionCgSkipBitBAlt) : 0U);
        g_fakeKb44.plOn[1]   = (static_cast<std::uint32_t>(tas::kHotbarBitF2) << tas::addr::kKbmHotbarBitShift) | 0x00000003U;
        g_fakeKb44.plTrig[1] = (static_cast<std::uint32_t>(tas::kHotbarBitF2) << tas::addr::kKbmHotbarBitShift);
        g_fakeKb44.plOn[2]   = 0x11111111U;
        g_fakeKb44.plTrig[2] = 0x22222222U;
        g_fakeKb44.plRel[0]  = 0xFFFFFFFFU;
        g_fakeKb44.plRep[0]  = 0xFFFFFFFFU;
        g_fakeKb44.uiOn      = 0xCAFEBABE12345678ULL;
        g_fakeKb44.uiTrg     = 0x0000000087654321ULL;
        g_fakeKb44.camYaw    = 1.25f;
        g_fakeKb44.camPitch  = -0.50f;
        *reinterpret_cast<std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag)     = 0U;
        *reinterpret_cast<std::uint8_t*>(sMousePtr + tas::addr::kOffSMouseDiscardDelta) = 0U;
        *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn0)    = 1U;
        *reinterpret_cast<std::int32_t*>(mousePtr + tas::addr::kOffSMhMouseDeltaX)      = 24;
        *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseBtnOn)      = 0x03U;
        *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseUiBtnOn)    = 0x02U;
    };

    // Disable auto_skip_cg!
    EXPECT(eng.SetAutoSkipCg(false) && !eng.GetAutoSkipCg(), "Test 44: SetAutoSkipCg(false) failed");

    // Enter Restarting(Record) -> WaitingControl (loading screen -> Path A CG)
    EXPECT(eng.StartRecord("rec44", /*viaRestart=*/true), "Test 44: StartRecord -r failed");
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr);
    // Still in loading screen (no CG yet): prime kbRestartSuppressSet_ = true
    seedLiveInputs(kCustomSkipMask, true, true);
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    callMouseMove(mousePtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionTrigBase) == 0U,
           "Test 44(pre-CG): Loading screen MUST block 100%% of pad and KB inputs!");

    // Now enter quest with Path A skippable opening CG active!
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag)  = 1U;
    *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadActionSkipMask) = kCustomSkipMask;
    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock)     = 0U;
    *reinterpret_cast<std::uintptr_t*>(evDemoPtr + tas::addr::kOffEventDemoObj)     = demoObjAPtr;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)    = 5U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoSkipReq)   = 0U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoLocked)    = 0U;

    // --- Case 1: auto_skip_cg=OFF + Path A skippable CG -> ONLY pad skip mask + KB action 0x15 pass through! ---
    seedLiveInputs(kCustomSkipMask, true, true);
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    callMouseMove(mousePtr);

    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadMerged + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const float*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadLx) == 0.0f &&
           *reinterpret_cast<const float*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadLx) == 0.0f &&
           *reinterpret_cast<const float*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadLt) == 0.0f &&
           *reinterpret_cast<const float*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadHoldSec) == 0.0f &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadRel) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn) == kCustomSkipMask &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadTrig) == kCustomSkipMask,
           "Test 44(1): Path A manual pad skip failed (uiOn=0x%X uiTrig=0x%X gameOn=0x%X)",
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn),
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadTrig),
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn));
    EXPECT(*reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionOnBase) == tas::addr::kKbActionCgSkipMaskA &&
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionTrigBase) == tas::addr::kKbActionCgSkipMaskA &&
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionOnBase + 4U) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionTrigBase + 4U) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionRelBase) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionRepBase) == 0U &&
           *reinterpret_cast<const float*>(kbPtr + tas::addr::kOffKbActionHoldBase + tas::addr::kKbActionCgSkipBitA * 4U) == 0.0f &&
           *reinterpret_cast<const std::uint64_t*>(kbPtr + tas::addr::kOffKbUiOn) == 0ULL &&
           *reinterpret_cast<const std::uint64_t*>(kbPtr + tas::addr::kOffKbUiTrig) == 0ULL &&
           *reinterpret_cast<const float*>(kbPtr + tas::addr::kOffKbCamYaw) == 0.0f &&
           *reinterpret_cast<const float*>(kbPtr + tas::addr::kOffKbCamPitch) == 0.0f &&
           *reinterpret_cast<const std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag) == 0U,
           "Test 44(1): Path A manual KB skip filter leaked non-skip bits or activeDevice (on=0x%X trig=0x%X dev=%u)",
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionOnBase),
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionTrigBase),
           static_cast<unsigned>(*reinterpret_cast<const std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag)));
    EXPECT(*reinterpret_cast<const std::uint8_t*>(sMousePtr + tas::addr::kOffSMouseDiscardDelta) == 1U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn0) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseBtnOn) == 0U,
           "Test 44(1): Mouse MUST remain suppressed during manual CG skip!");

    // Sub-case 1b: fallback pad mask (`+0x1054 == 0` -> `kPadBitStart`) AND KB-first hook call order!
    *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadActionSkipMask) = 0U;
    seedLiveInputs(tas::kPadBitStart, true, false);
    callMainTick(mhMainPtr);
    callKbMove(kbPtr);   // KB BEFORE Pad!
    callPadMove(padPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionTrigBase) == tas::addr::kKbActionCgSkipMaskA &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn) == tas::kPadBitStart &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadTrig) == tas::kPadBitStart,
           "Test 44(1b): KB-first call order or kPadBitStart fallback failed!");
    *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadActionSkipMask) = kCustomSkipMask;

    // Sub-case 1c: no live skip pressed while auto_skip_cg=OFF -> MUST NOT auto-pulse!
    seedLiveInputs(0U, false, false);
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadTrig) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionOnBase) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionTrigBase) == 0U,
           "Test 44(1c): Non-skip buttons leaked or auto-skip pulsed while auto_skip_cg=OFF!");

    // --- Case 2: Path B mini-demo allows KB action 0x15 AND action 1 (Cancel/Esc) ---
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)      = 0U;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoMiniState)  = 2U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoMiniSkipReq) = 0U;
    *reinterpret_cast<std::uintptr_t*>(evDemoPtr + tas::addr::kOffEventDemoMiniObj)   = demoObjBPtr;
    seedLiveInputs(kCustomSkipMask, true, true);
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadTrig) == kCustomSkipMask &&
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionOnBase) == tas::addr::kKbActionCgSkipMaskB &&
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionTrigBase) == tas::addr::kKbActionCgSkipMaskB,
           "Test 44(2): Path B mini-demo did not preserve KB actions 0x15|1 (on=0x%X trig=0x%X)",
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionOnBase),
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionTrigBase));

    // --- Case 3: skipReq != 0 / fade-in / overlay block -> 100% ZEROED (ZERO F0 LEAK!) ---
    // 3a: Path B miniSkipReq = 1
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoMiniSkipReq) = 1U;
    seedLiveInputs(kCustomSkipMask, true, true);
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadTrig) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionOnBase) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionTrigBase) == 0U,
           "Test 44(3a): Path B miniSkipReq=1 leaked skip input!");

    // 3b: Path A skipReq = 1
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoMiniState)  = 0U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoMiniSkipReq) = 0U;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)      = 5U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoSkipReq)     = 1U;
    seedLiveInputs(kCustomSkipMask, true, true);
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionTrigBase) == 0U,
           "Test 44(3b): Path A skipReq=1 leaked skip input!");

    // 3c: Overlay / native chat block (+0x146CA = 1) during unskipped Path A
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoSkipReq)   = 0U;
    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock)     = 1U;
    seedLiveInputs(kCustomSkipMask, true, true);
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionTrigBase) == 0U,
           "Test 44(3c): Overlay/chat block (+0x146CA=1) leaked skip input!");
    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock) = 0U;

    // 3d: Post-CG fade-in (CG finished: state=0, miniState=0, loading still 1, player unlocked)
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)   = 0U;
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    seedLiveInputs(kCustomSkipMask, true, true);
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    callMouseMove(mousePtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadMerged + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionOnBase) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionTrigBase) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseBtnOn) == 0U,
           "Test 44(3d): Post-CG fade-in leaked pre-Frame-0 input!");

    EXPECT(eng.Stop(), "Test 44: Stop failed");
    callMainTick(mhMainPtr);

    // --- Case 4: auto_skip_cg=ON in Restarting(Play) preserves identical auto-skip pulse & full KB suppress ---
    EXPECT(eng.SetAutoSkipCg(true) && eng.GetAutoSkipCg(), "Test 44(4): SetAutoSkipCg(true) failed");
    g_mockBiq.status.loading = 0U;
    EXPECT(eng.StartPlay("cg44", /*viaRestart=*/true), "Test 44(4): StartPlay -r failed");
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag)  = 1U;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)    = 5U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoSkipReq)   = 0U;

    const std::uint32_t prevSuppressed = g_fakeKb44.suppressedCalls;
    seedLiveInputs(0U, true, true); // User NOT pressing pad skip, IS pressing KB skip
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn) == kCustomSkipMask &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadTrig) == kCustomSkipMask &&
           g_fakeKb44.suppressedCalls == prevSuppressed + 1U &&
           *reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionTrigBase) == 0U,
           "Test 44(4): auto_skip_cg=ON behavior regressed!");

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\cg44.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\cg44.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\mhw_tas.ini");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] auto_skip_cg=OFF manual CG skip passthrough (Pad cPad[1] actionSkipMask + KB Path A 0x15 / Path B 0x15|1 + skipReq/fade-in 0-ULP block + auto_skip_cg=ON parity) verified!\n");
    return true;
}
