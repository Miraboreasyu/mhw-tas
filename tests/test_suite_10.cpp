// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 10
// ============================================================================
#include "test_common.h"

// ---- Test 19: #173/#176 Synchronous Native Loading Gate (Bug A) & Cold Hub Parity Resets (Bug B):
//               (a) Cold Hub `IssueRequest` immediately locks single-thread (`mThreadNum 5->1`) BEFORE departure
//               (b) Native `uGUINowLoading+0x1D04` drives departure & latches Frame-0 synchronously even when
//                   Better-IN-Q's async `biSt.loading` lags at `1`!
//               (c) Frame-0 resets `uPlayer+0x13CC0` (`emoteId = 0xFFFFFFFF`) and `uMhCamera` 50-float dt ring
//                   (`+0x12A8..+0x136F = 1/60.0f`, `+0x1370 = 0`, `+0x1376 = 0`)
//               (d) Negative guard: when native `dispState != 0` and async `biSt.loading == 0`, F0 MUST NOT latch! ----

bool Test_SyncNativeLoadingAndColdHubParity() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 19: VirtualAlloc reserve failed");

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
               "Test 19: commit hook page %zu failed", i);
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
               "Test 19: commit singleton page 0x%X failed", pg);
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
    std::vector<std::uint8_t> fakeGui(0x16000U, 0U);
    std::vector<std::uintptr_t> fakeGuiArr(8U, 0U);
    std::vector<std::uint8_t> fakeLoadGui(0x2000U, 0U);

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
    const auto guiPtr     = reinterpret_cast<std::uintptr_t>(fakeGui.data());
    const auto guiArrPtr  = reinterpret_cast<std::uintptr_t>(fakeGuiArr.data());
    const auto loadGuiPtr = reinterpret_cast<std::uintptr_t>(fakeLoadGui.data());

    fakeGuiArr[4] = loadGuiPtr;
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiListCount) = 8U;
    *reinterpret_cast<std::uintptr_t*>(guiPtr + tas::addr::kOffMhGuiListArray) = guiArrPtr;
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 0U;

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = renderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhGuiPtr)      = guiPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 5U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 5U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;

    // Start in Cold Seliana Hub (`inQuest == 0`) with dirty emoteId & non-60Hz camera dt ring!
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 0U;
    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffPlEmoteId) = 0x32U;
    for (std::uint32_t i = 0U; i < tas::addr::kCamDtRingCount; ++i) {
        reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamDtRing)[i] = 0.042f + static_cast<float>(i) * 0.001f;
    }
    *reinterpret_cast<std::uint32_t*>(camUnitPtr + tas::addr::kOffCamDtRingIdx)  = 37U;
    *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffCamDtSpikeFlag) = 1U;
    // Dirty horizontal shoulder-lead IIR state (#180/#183)
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamShoulderOffset) = -12.345f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamShoulderTimer)  = 1.75f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamShoulderWeight) = 0.875f;

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    {
        tas::PagedFrameBuffer buf;
        for (int i = 0; i < 3; ++i) {
            tas::TasFrame tf{};
            tf.flags = tas::kTasFrameFlagHasPad0;
            tf.pad[0].on = tas::kPadBitY;
            EXPECT(buf.pushBack(tf), "Test 19: seed tape pushBack failed");
        }
        tas::TasTapeMeta meta{};
        meta.questId = 66845U;
        std::vector<tas::TasTapeMarker> markers;
        std::string saveErr;
        EXPECT(tas::SaveTapeMtas("build\\test_tas_engine_tmp\\tas\\sync19.mtas", buf, meta, markers, &saveErr),
               "Test 19: SaveTapeMtas(sync19) failed: %s", saveErr.c_str());
    }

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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 19: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 190ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    // --- (a) Cold Hub IssueRequest MUST engage single-thread (`5 -> 1`) immediately BEFORE departure! ---
    EXPECT(eng.StartPlay("sync19", /*viaRestart=*/true), "Test 19(a): StartPlay -r failed");
    callMainTick(mhMainPtr); // Runs IssueRequest -> RequestRestart
    EXPECT(g_mockBiq.requestCount == 1U &&
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 1U &&
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 1U,
           "Test 19(a): Cold Hub IssueRequest did not lock single-thread (+0xCC=%u +0xD0=%u)",
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum),
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum));

    // --- (b) Native uGUINowLoading+0x1D04 drives WaitingLeave & WaitingControl even if biSt.loading lags! ---
    // Native loading turns ON (`dispState = 2`), while async Better-IN-Q `biSt.loading` still reads 0!
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 2U;
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    callMainTick(mhMainPtr); // WaitingLeave sees nativeLoading=true -> WaitingControl (sawLoadingAfterLeave_=true)

    // Enter Quest 66845 (`inQuest=1`, `cmdAllowed=1`), keep native loading ON (`dispState = 3` fade-out)
    // while async `biSt.loading = 0` -> MUST NOT prematurely latch Frame-0!
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 3U;
    g_mockBiq.status.loading = 0U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 19(d): Prematurely latched Frame-0 while native uGUINowLoading dispState==3!");

    // Now native loading clears to 0 on exact sim tick, while async `biSt.loading` LAGS STALE at 1!
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 0U;
    g_mockBiq.status.loading = 1U; // Stale 16ms BetterINQ snapshot!
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // MUST latch Frame-0 synchronously on this exact tick!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing &&
           eng.GetStatusSnapshot().curFrame == 1U,
           "Test 19(b): Failed to latch Frame-0 synchronously on native dispState==0 when biSt.loading lagged at 1 (mode=%u curF=%u)!",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), eng.GetStatusSnapshot().curFrame);

    // --- (c) Verify Frame-0 Bug B(b) emoteId reset & Bug B(c) 50-float camera dt ring reset ---
    EXPECT(*reinterpret_cast<const std::uint32_t*>(plPtr + tas::addr::kOffPlEmoteId) == 0xFFFFFFFFU,
           "Test 19(c): Frame-0 did not reset uPlayer+0x13CC0 emoteId to 0xFFFFFFFF (got 0x%X)",
           *reinterpret_cast<const std::uint32_t*>(plPtr + tas::addr::kOffPlEmoteId));
    EXPECT(*reinterpret_cast<const std::uint32_t*>(camUnitPtr + tas::addr::kOffCamDtRingIdx) == 0U &&
           *reinterpret_cast<const std::uint8_t*>(camUnitPtr + tas::addr::kOffCamDtSpikeFlag) == 0U,
           "Test 19(c): Frame-0 did not reset uMhCamera dt ring idx/spikeFlag!");
    const float kExpDt = 1.0f / 60.0f;
    std::uint32_t expDtBits = 0U;
    std::memcpy(&expDtBits, &kExpDt, 4U);
    for (std::uint32_t i = 0U; i < tas::addr::kCamDtRingCount; ++i) {
        std::uint32_t gotBits = 0U;
        std::memcpy(&gotBits, fakeCamUnit.data() + tas::addr::kOffCamDtRing + i * 4U, 4U);
        EXPECT(gotBits == expDtBits,
               "Test 19(c): uMhCamera dt ring[%u] mismatch (got 0x%08X exp 0x%08X)", i, gotBits, expDtBits);
    }
    // Verify Frame-0 horizontal shoulder-lead IIR reset (+0xF74=0.0f, +0xF90=0.0f, +0xF94=0.5f = 0x3F000000)
    {
        std::uint32_t offBits = 0U, tmrBits = 0U, wgtBits = 0U;
        std::memcpy(&offBits, fakeCamUnit.data() + tas::addr::kOffCamShoulderOffset, 4U);
        std::memcpy(&tmrBits, fakeCamUnit.data() + tas::addr::kOffCamShoulderTimer,  4U);
        std::memcpy(&wgtBits, fakeCamUnit.data() + tas::addr::kOffCamShoulderWeight, 4U);
        EXPECT(offBits == 0x00000000U && tmrBits == 0x00000000U && wgtBits == 0x3F000000U,
               "Test 19(c): uMhCamera shoulder IIR not reset to (0.0f, 0.0f, 0.5f): got (0x%08X, 0x%08X, 0x%08X)",
               offBits, tmrBits, wgtBits);
    }

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\sync19.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\sync19.fp.bin");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #173/#176 synchronous native uGUINowLoading gate (beats stale biSt.loading) + cold Hub single-thread / emoteId / 50F cam dt ring resets verified!\n");
    return true;
}

// ---- Test 20: #199/#200 MIRA `~` Console / Steam Overlay / Alt-Tab `0xFFFFFFFF` Pad Lockout Fix
//               & 1-Shot Native Chat (`sMhGUI+0x146CA`) Warning:
//               (a) Open overlay during WaitingControl + active Playing/Verify10 clears `0xFFFFFFFF`
//                   immediately post-orig while preserving single-bit game locks (`0x00000002U`) and
//                   latching Frame-0 synchronously without stall
//               (b) Paused & Slow-Mo idle ticks (`inActiveSimTick_ == false`) STILL clear `0xFFFFFFFF`
//                   so next active tick's Stage A (`+0xE78/+0xE88`) stays 0 (zero KBM/UI drop)
//               (c) Idle & Recording MUST NOT clear `0xFFFFFFFF` (console still mutes live input while typing)
//               (d) Native chat (`sMhGUI+0x146CA=1`) emits 1-shot warning during WaitingControl/Playing/Verify10 ----
struct MockPadMoveState20 {
    bool          overlayOpen  = false;
    std::uint32_t nextBitLockA = 0U;
    std::uint32_t nextBitLockB = 0U;
    std::uint32_t callCount    = 0U;
};
MockPadMoveState20 g_mockPad20{};
std::uint32_t      g_warn20ChatCount = 0U;
std::uint32_t      g_warn20LogCount  = 0U;

void __fastcall FakePadMoveBody20(std::uintptr_t sMhPad) {
    ++g_mockPad20.callCount;
    auto* pLockA = reinterpret_cast<std::uint32_t*>(sMhPad + tas::addr::kOffSMhPadLockMaskA);
    auto* pLockB = reinterpret_cast<std::uint32_t*>(sMhPad + tas::addr::kOffSMhPadLockMaskB);
    auto* pGameA = reinterpret_cast<std::uint32_t*>(sMhPad + tas::addr::kOffSMhPadGameLockA);
    auto* pGameB = reinterpret_cast<std::uint32_t*>(sMhPad + tas::addr::kOffSMhPadGameLockB);

    // Stage A (`0x141B16994..0x141B16A27`): latch previous tick's LockMaskA/B bits 0..1 -> GameLockA/B, clear LockMaskA/B
    *pGameA = (*pLockA) & 0x3U;
    *pGameB = (*pLockB) & 0x3U;
    *pLockA = 0U;
    *pLockB = 0U;

    // Stage B (`0x141B16B15..0x141B16B5A`): when sAppExt::isOverlayActive()==1, write 0xFFFFFFFF to LockMaskA/B
    if (g_mockPad20.overlayOpen) {
        *pLockA = 0xFFFFFFFFU;
        *pLockB = 0xFFFFFFFFU;
    } else if (g_mockPad20.nextBitLockA != 0U || g_mockPad20.nextBitLockB != 0U) {
        *pLockA = g_mockPad20.nextBitLockA;
        *pLockB = g_mockPad20.nextBitLockB;
    }
}

void __fastcall Fake_ChatPrintAsync20(const char* msg) {
    if (msg && std::strstr(msg, "sMhGUI+0x146CA=1") != nullptr) {
        ++g_warn20ChatCount;
    }
}

void __cdecl Fake_Log20(MhwRngPluginId, const char* fmt, ...) {
    if (!fmt) return;
    char buf[512]{};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (std::strstr(buf, "sMhGUI+0x146CA=1") != nullptr) {
        ++g_warn20LogCount;
    }
}

bool Test_OverlayConsoleOpenDuringVerifyAndPause() {
    g_mockPad20       = MockPadMoveState20{};
    g_warn20ChatCount = 0U;
    g_warn20LogCount  = 0U;

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 20: VirtualAlloc reserve failed");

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
               "Test 20: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U || i == tas::addr::kHookPadMove) {
            auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
            tail[0] = 0xFFU; tail[1] = 0x25U;
            std::memset(tail + 2U, 0, 4U);
            const std::uint64_t bodyAddr = (i == 0U)
                ? reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15)
                : reinterpret_cast<std::uintptr_t>(&FakePadMoveBody20);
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
               "Test 20: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t>   fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t>   fakeRender(0x20000U, 0U);
    std::vector<std::uint8_t>   fakeCamSys(0x1000U, 0U);
    std::vector<std::uint8_t>   fakeCamUnit(0x2000U, 0U);
    std::vector<std::uint8_t>   fakeSPlayer(0xB000U, 0U);
    std::vector<std::uint8_t>   fakePlayer(0x14000U, 0U);
    std::vector<std::uint8_t>   fakeSQuest(0x2B000U, 0U);
    std::vector<std::uint8_t>   fakeCmdCtrl(0x1000U, 0U);
    std::vector<std::uint8_t>   fakePad(0x2000U, 0U);
    std::vector<std::uint8_t>   fakeKb(0x4000U, 0U);
    std::vector<std::uint8_t>   fakeMouse(0x2000U, 0U);
    std::vector<std::uint8_t>   fakeSMouse(0x200U, 0U);
    std::vector<std::uint8_t>   fakeGui(0x16000U, 0U);
    std::vector<std::uintptr_t> fakeGuiArr(8U, 0U);
    std::vector<std::uint8_t>   fakeLoadGui(0x2000U, 0U);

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
    const auto guiPtr     = reinterpret_cast<std::uintptr_t>(fakeGui.data());
    const auto guiArrPtr  = reinterpret_cast<std::uintptr_t>(fakeGuiArr.data());
    const auto loadGuiPtr = reinterpret_cast<std::uintptr_t>(fakeLoadGui.data());

    fakeGuiArr[4] = loadGuiPtr;
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiListCount)   = 8U;
    *reinterpret_cast<std::uintptr_t*>(guiPtr + tas::addr::kOffMhGuiListArray)  = guiArrPtr;
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 0U;
    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock) = 0U;

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = renderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhGuiPtr)      = guiPtr;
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
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate)    = 1U;
    *reinterpret_cast<std::uint32_t*>(renderPtr + tas::addr::kOffRenderSwapInterval)   = 1U;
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
    {
        tas::PagedFrameBuffer buf;
        for (int i = 0; i < 6; ++i) {
            tas::TasFrame tf{};
            tf.flags     = static_cast<std::uint8_t>(tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1);
            tf.pad[0].on = tas::kPadBitY;
            EXPECT(buf.pushBack(tf), "Test 20: seed tape pushBack failed");
        }
        tas::TasTapeMeta meta{};
        meta.questId = 66845U;
        std::vector<tas::TasTapeMarker> markers;
        std::string saveErr;
        EXPECT(tas::SaveTapeMtas("build\\test_tas_engine_tmp\\tas\\ovl20.mtas", buf, meta, markers, &saveErr),
               "Test 20: SaveTapeMtas(ovl20) failed: %s", saveErr.c_str());
    }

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
    fakeHost.Log              = &Fake_Log20;
    fakeHost.ChatPrint        = &Fake_ChatPrint;
    fakeHost.ChatPrintf       = &Fake_ChatPrintf;
    fakeHost.ChatPrintAsync   = &Fake_ChatPrintAsync20;
    fakeHost.ChatPrintfAsync  = &Fake_ChatPrintfAsync;
    fakeHost.SetEngineMode    = &Fake_SetEngineMode;
    fakeHost.GetEngineMode    = &Fake_GetEngineMode;
    fakeHost.ResetEpoch       = &Fake_ResetEpoch;
    fakeHost.GetMasterSeed    = &Fake_GetMasterSeed;
    fakeHost.ExecuteCommand   = &Fake_ExecuteCommand;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 20: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 200ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callPadMove   = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto readLockA = [&]() { return *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadLockMaskA); };
    auto readLockB = [&]() { return *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadLockMaskB); };
    auto readGameA = [&]() { return *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGameLockA); };
    auto readGameB = [&]() { return *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGameLockB); };

    // --- (c1) Idle with MIRA `~` console OPEN: `0xFFFFFFFF` MUST NOT be cleared! ---
    g_mockPad20.overlayOpen = true;
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT(readLockA() == 0xFFFFFFFFU && readLockB() == 0xFFFFFFFFU,
           "Test 20(c1): Idle unexpectedly cleared overlay 0xFFFFFFFF lock (A=0x%X B=0x%X)!",
           readLockA(), readLockB());
    // Also verify native chat open in Idle does NOT emit warning
    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock) = 1U;
    callMainTick(mhMainPtr);
    EXPECT(g_warn20ChatCount == 0U && g_warn20LogCount == 0U,
           "Test 20(d): Native chat warning fired spuriously in Idle!");
    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock) = 0U;

    // --- (a) Verify10 (WaitingLeave -> WaitingControl -> active Verify10) with `~` console OPEN ---
    EXPECT(eng.StartVerify10("ovl20", 66845U, 2U, tas::VerifyFfMode::Off),
           "Test 20(a): StartVerify10 failed");
    callMainTick(mhMainPtr); // IssueRequest -> WaitingLeave
    callPadMove(padPtr);     // Stage A latches Idle's 0xFFFFFFFF -> +0xE78=3, Stage B writes 0xFFFFFFFF, hook clears -> 0!
    EXPECT(readLockA() == 0U && readLockB() == 0U,
           "Test 20(a): Verify10 WaitingLeave did not clear overlay 0xFFFFFFFF (A=0x%X B=0x%X)!",
           readLockA(), readLockB());

    // Enter loading -> WaitingControl (Stage A now latches our cleared 0 -> +0xE78=0!)
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    g_mockBiq.status.restartStage = 0;
    callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl
    callPadMove(padPtr);
    EXPECT(readGameA() == 0U && readGameB() == 0U && readLockA() == 0U && readLockB() == 0U,
           "Test 20(a): WaitingControl leaked overlay lock into GameLock (G=0x%X/0x%X L=0x%X/0x%X)!",
           readGameA(), readGameB(), readLockA(), readLockB());

    // Single-bit game/cutscene lock (`0x00000002U` & `0x00000001U`) MUST be strictly preserved!
    g_mockPad20.overlayOpen  = false;
    g_mockPad20.nextBitLockA = 0x00000002U;
    g_mockPad20.nextBitLockB = 0x00000001U;
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT(readLockA() == 0x00000002U && readLockB() == 0x00000001U,
           "Test 20(a): WaitingControl clobbered legitimate single-bit game lock (A=0x%X B=0x%X)!",
           readLockA(), readLockB());

    // Re-open MIRA `~` console (`overlayOpen=true`) as quest finishes loading -> Frame-0 MUST latch cleanly!
    g_mockPad20.overlayOpen  = true;
    g_mockPad20.nextBitLockA = 0U;
    g_mockPad20.nextBitLockB = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 0U;
    callPadMove(padPtr); // Stage A latches prior single-bit 2 -> +0xE78=2 (bit 0 == 0!), Stage B writes 0xFFFFFFFF -> hook clears to 0
    EXPECT(readLockA() == 0U && readLockB() == 0U,
           "Test 20(a): Pre-F0 WaitingControl did not clear overlay 0xFFFFFFFF!");
    callPadMove(padPtr); // Stage A latches 0 -> +0xE78=0, Stage B writes 0xFFFFFFFF -> hook clears to 0
    EXPECT(readGameA() == 0U && readGameB() == 0U && readLockA() == 0U && readLockB() == 0U,
           "Test 20(a): Overlay lock leaked into GameLock right before Frame-0!");

    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // MUST latch Frame-0 synchronously even with overlay OPEN!
    {
        const auto st = eng.GetStatusSnapshot();
        EXPECT(st.mode == tas::EngineMode::Verify10 && st.curFrame == 1U,
               "Test 20(a): Frame-0 stalled while MIRA console overlay was open (mode=%u curF=%u)!",
               static_cast<unsigned>(st.mode), st.curFrame);
    }
    // Active Verify10 tick with overlay OPEN: clears 0xFFFFFFFF AND preserves injected pad button
    callPadMove(padPtr);
    EXPECT(readLockA() == 0U && readLockB() == 0U &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn) == tas::kPadBitY,
           "Test 20(a): Active Verify10 failed to clear overlay lock or inject pad button!");

    // Stop Verify10 -> test Restarting(Play) (`ShouldBlockLiveInputDuringRestart`) + native chat 1-shot warning
    EXPECT(eng.Stop(), "Test 20(a): Stop Verify10 failed");
    callMainTick(mhMainPtr);

    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock) = 1U; // Native chat OPEN
    EXPECT(eng.StartPlay("ovl20", /*viaRestart=*/true), "Test 20(a): StartPlay -r failed");
    callMainTick(mhMainPtr); // IssueRequest -> WaitingLeave
    callPadMove(padPtr);
    EXPECT(readLockA() == 0U && readLockB() == 0U,
           "Test 20(a): Restarting(Play) WaitingLeave did not clear overlay 0xFFFFFFFF!");
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    g_mockBiq.status.restartStage = 0;
    callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl
    callPadMove(padPtr);
    // Run 3 WaitingControl ticks with native chat open -> warning MUST fire strictly ONCE!
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    EXPECT(g_warn20ChatCount == 1U && g_warn20LogCount == 1U,
           "Test 20(d): Expected 1-shot native chat warning in WaitingControl, got chat=%u log=%u!",
           g_warn20ChatCount, g_warn20LogCount);

    // Finish load & latch Frame-0 -> Playing with overlay OPEN + native chat still OPEN (no duplicate spam!)
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 0U;
    callPadMove(padPtr);
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // F0 latches -> Playing (curFrame=1)
    callPadMove(padPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing &&
           eng.GetStatusSnapshot().curFrame == 1U &&
           readGameA() == 0U && readLockA() == 0U && readLockB() == 0U,
           "Test 20(a): Restarting(Play) failed F0 latch or leaked overlay lock!");
    EXPECT(g_warn20ChatCount == 1U && g_warn20LogCount == 1U,
           "Test 20(d): Native chat warning spammed across WaitingControl->Playing (chat=%u log=%u)!",
           g_warn20ChatCount, g_warn20LogCount);

    // --- (b) Paused & Slow-Mo idle ticks (`inActiveSimTick_ == false`) MUST STILL clear `0xFFFFFFFF`! ---
    EXPECT(eng.Pause(), "Test 20(b): Pause failed");
    callMainTick(mhMainPtr); // Transitions to Paused (sMain+0x8E=1, +0x88=0 -> +0x8F=1 -> inActiveSimTick_=false!)
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused &&
           *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPausedIdleFrame) == 1U,
           "Test 20(b): Engine did not enter paused idle tick!");
    callPadMove(padPtr); // Idle tick with overlayOpen=true -> MUST STILL clear 0xFFFFFFFF!
    EXPECT(readLockA() == 0U && readLockB() == 0U,
           "Test 20(b): Paused idle tick leaked overlay 0xFFFFFFFF (A=0x%X B=0x%X)!",
           readLockA(), readLockB());

    // Step 1 frame from Paused -> Stage A on this active tick MUST see GameLock == 0 (no KBM/UI drop)!
    EXPECT(eng.StepFrames(1U), "Test 20(b): StepFrames(1) failed");
    callMainTick(mhMainPtr); // Active stepped tick (+0x8F=0)
    callPadMove(padPtr);
    EXPECT(readGameA() == 0U && readGameB() == 0U && readLockA() == 0U && readLockB() == 0U,
           "Test 20(b): Stepped tick after Paused idle tick saw leaked GameLock (G=0x%X/0x%X L=0x%X/0x%X)!",
           readGameA(), readGameB(), readLockA(), readLockB());

    // Slow-Mo (1/2) idle tick in Playing mode (`inActiveSimTick_ == false`) MUST ALSO clear `0xFFFFFFFF`!
    EXPECT(eng.Resume(), "Test 20(b): Resume failed");
    EXPECT(eng.SetSlowMo(2U), "Test 20(b): SetSlowMo(2) failed");
    callMainTick(mhMainPtr); // slowCadenceTick_=1 -> step=0 -> +0x8F=1 (idle tick in Playing mode!)
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing &&
           *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPausedIdleFrame) == 1U,
           "Test 20(b): Slow-Mo(2) did not produce idle tick in Playing mode!");
    callPadMove(padPtr);
    EXPECT(readLockA() == 0U && readLockB() == 0U,
           "Test 20(b): Slow-Mo idle tick leaked overlay 0xFFFFFFFF (A=0x%X B=0x%X)!",
           readLockA(), readLockB());
    callMainTick(mhMainPtr); // slowCadenceTick_=2 -> step=1 -> +0x8F=0 (active tick!)
    callPadMove(padPtr);
    EXPECT(readGameA() == 0U && readGameB() == 0U && readLockA() == 0U && readLockB() == 0U,
           "Test 20(b): Slow-Mo active tick saw leaked GameLock (G=0x%X/0x%X L=0x%X/0x%X)!",
           readGameA(), readGameB(), readLockA(), readLockB());

    // --- (d2) Fresh non-restart StartPlay resets 1-shot native chat warning and emits ONCE ---
    EXPECT(eng.Stop(), "Test 20(d2): Stop failed");
    callMainTick(mhMainPtr);
    EXPECT(eng.StartPlay("ovl20", /*viaRestart=*/false), "Test 20(d2): StartPlay failed");
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    EXPECT(g_warn20ChatCount == 2U && g_warn20LogCount == 2U,
           "Test 20(d2): Expected fresh 1-shot native chat warning on new StartPlay (chat=%u log=%u)!",
           g_warn20ChatCount, g_warn20LogCount);

    // --- (c2) Recording & Restarting(Record) MUST NOT clear `0xFFFFFFFF`, while Restarting(Pause) MUST clear it (#207) ---
    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock) = 0U;
    EXPECT(eng.Stop(), "Test 20(c2): Stop failed");
    callMainTick(mhMainPtr);
    EXPECT(eng.StartRecord("rec20", false), "Test 20(c2): StartRecord failed");
    callMainTick(mhMainPtr); // Enters Recording (active sim tick)
    callPadMove(padPtr);
    EXPECT(readLockA() == 0xFFFFFFFFU && readLockB() == 0xFFFFFFFFU,
           "Test 20(c2): Recording unexpectedly cleared overlay 0xFFFFFFFF lock (A=0x%X B=0x%X)!",
           readLockA(), readLockB());

    // Restarting(Record) leaves overlay lockout intact so typing in `~` console stays muted
    EXPECT(eng.StartRecord("rec20r", /*viaRestart=*/true), "Test 20(c2): StartRecord -r failed");
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT(readLockA() == 0xFFFFFFFFU && readLockB() == 0xFFFFFFFFU,
           "Test 20(c2): Restarting(Record) unexpectedly cleared overlay 0xFFFFFFFF lock (A=0x%X B=0x%X)!",
           readLockA(), readLockB());

    // Restarting(Pause) (`$rng tas restart`) MUST clear `0xFFFFFFFF` so Frame-0 auto-pause never stalls (#207)!
    EXPECT(eng.Stop(), "Test 20(c2): Stop before Restart(Pause) failed");
    callMainTick(mhMainPtr);
    EXPECT(eng.RequestRestart(66845U, tas::PostRestartAction::Pause),
           "Test 20(c2): RequestRestart(Pause) failed");
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT(readLockA() == 0U && readLockB() == 0U,
           "Test 20(c2): Restarting(Pause) did not clear overlay 0xFFFFFFFF lock (A=0x%X B=0x%X)!",
           readLockA(), readLockB());

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ovl20.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ovl20.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rec20.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rec20.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rec20r.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rec20r.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #199/#200/#207 overlay `0xFFFFFFFF` lockout cleared in WaitingControl/Playing/Verify10/Paused/SlowMo/Restart(Pause) (single-bit & Idle/Record preserved) + 1-shot native chat warning verified!\n");
    return true;
}
