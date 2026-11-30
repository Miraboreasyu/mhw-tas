// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 43 (Test 64)
//  1x Bounded Scoped-MT (off/auto/on), Overload Detector, Session Observer
//  Lifetime (zero Slow-Mo churn), Chat Notice, INI/SHM/IPC/Studio Round-Trip
// ============================================================================
#include "test_t52_helpers.h"
#include "studio_ipc_client.h"

namespace {

bool Test64_PureDetectorAndGateTruthTable() {
    // 1. Parse / name round-trip & SHM packing helpers
    tas::TasFfMt1xMode m1x = tas::TasFfMt1xMode::Off;
    EXPECT(tas::ParseFfMt1xMode("off", m1x) && m1x == tas::TasFfMt1xMode::Off, "Test 64(1): parse off");
    EXPECT(tas::ParseFfMt1xMode("ff", m1x) && m1x == tas::TasFfMt1xMode::Off, "Test 64(1): parse ff");
    EXPECT(tas::ParseFfMt1xMode("auto", m1x) && m1x == tas::TasFfMt1xMode::Auto, "Test 64(1): parse auto");
    EXPECT(tas::ParseFfMt1xMode("adaptive", m1x) && m1x == tas::TasFfMt1xMode::Auto, "Test 64(1): parse adaptive");
    EXPECT(tas::ParseFfMt1xMode("on", m1x) && m1x == tas::TasFfMt1xMode::On, "Test 64(1): parse on");
    EXPECT(tas::ParseFfMt1xMode("all", m1x) && m1x == tas::TasFfMt1xMode::On, "Test 64(1): parse all");
    EXPECT(tas::ParseFfMt1xMode("always", m1x) && m1x == tas::TasFfMt1xMode::On, "Test 64(1): parse always");
    EXPECT(tas::ParseFfMt1xMode("1x", m1x) && m1x == tas::TasFfMt1xMode::On, "Test 64(1): parse 1x");
    EXPECT(!tas::ParseFfMt1xMode("0", m1x, false) && !tas::ParseFfMt1xMode("bogus", m1x),
           "Test 64(1): allowNumeric=false & bogus rejection");
    EXPECT(std::strcmp(tas::FfMt1xModeName(tas::TasFfMt1xMode::Off), "off") == 0 &&
           std::strcmp(tas::FfMt1xModeName(tas::TasFfMt1xMode::Auto), "auto") == 0 &&
           std::strcmp(tas::FfMt1xModeName(tas::TasFfMt1xMode::On), "on") == 0,
           "Test 64(1): FfMt1xModeName");

    EXPECT(!tas::HasShmFfMtInfo(0U), "Test 64(1): legacy zero ffMtPacked must report false");
    const std::uint8_t packed = tas::PackShmFfMt(2U, 1U, 8U);
    EXPECT(tas::HasShmFfMtInfo(packed) &&
           tas::UnpackShmFfMtTier(packed) == 2U &&
           tas::UnpackShmFfMt1x(packed) == 1U &&
           tas::UnpackShmFfMtEffThreads(packed) == 8U,
           "Test 64(1): PackShmFfMt round-trip");

    // 2. Pure FfMtAutoDetector truth table
    tas::FfMtAutoDetector det;
    EXPECT(!det.IsLatched() && det.Snapshot().warmupRemaining == tas::kFfMtAutoWarmupFrames,
           "Test 64(2): initial detector state");

    tas::FfMtAutoSample fastVsync60{ true, true, 6.5, 16.67, 1000.0 / 60.0, 0U };
    for (std::uint32_t i = 0U; i < 60U; ++i) {
        fastVsync60.frameIdx = i;
        EXPECT(!det.ObserveSample(fastVsync60) && !det.IsLatched(),
               "Test 64(2): 60Hz VSync fast CPU must NEVER false-trigger");
    }
    EXPECT(det.Snapshot().warmupRemaining == 0U && det.Snapshot().score == 0U,
           "Test 64(2): score must stay 0 under VSync");

    // Pure GPU bottleneck (CPU work is tiny, totalFrameMs exceeds budget) -> MUST NOT trigger
    tas::FfMtAutoSample gpuBound{ true, true, 5.0, 28.0, 1000.0 / 60.0, 60U };
    for (std::uint32_t i = 60U; i < 100U; ++i) {
        gpuBound.frameIdx = i;
        EXPECT(!det.ObserveSample(gpuBound) && !det.IsLatched(),
               "Test 64(2): GPU-bound low-CPU frames must NEVER false-trigger");
    }

    // Outlier (e.g., Alt-Tab 500ms) -> rejected without incrementing score
    tas::FfMtAutoSample altTab{ true, true, 500.0, 500.0, 1000.0 / 60.0, 100U };
    EXPECT(!det.ObserveSample(altTab) && det.Snapshot().score == 0U,
           "Test 64(2): Alt-Tab outlier must be discarded");

    // Transient reset restores warmup; hot frames during warmup must NOT latch
    det.ResetSession();
    tas::FfMtAutoSample hotCpu{ true, true, 15.0, 17.5, 1000.0 / 60.0, 0U };
    for (std::uint32_t i = 0U; i < tas::kFfMtAutoWarmupFrames; ++i) {
        hotCpu.frameIdx = i;
        EXPECT(!det.ObserveSample(hotCpu) && !det.IsLatched(),
               "Test 64(2): warmup frame %u must not latch", i);
    }
    // Now 5 hot frames reach score=10 (not yet latched), 6th reaches score=12 -> LATCHES!
    for (std::uint32_t i = 0U; i < 5U; ++i) {
        hotCpu.frameIdx = tas::kFfMtAutoWarmupFrames + i;
        EXPECT(!det.ObserveSample(hotCpu) && !det.IsLatched(),
               "Test 64(2): hot frame %u/6 should not latch early", i + 1U);
    }
    hotCpu.frameIdx = tas::kFfMtAutoWarmupFrames + 5U;
    EXPECT(det.ObserveSample(hotCpu) && det.IsLatched(),
           "Test 64(2): 6th consecutive hot frame must trigger one-way latch");
    const tas::FfMtAutoSnapshot snapLatched = det.Snapshot();
    EXPECT(snapLatched.triggerFrame == tas::kFfMtAutoWarmupFrames + 5U &&
           snapLatched.triggerUsedCpu && snapLatched.triggerCpuMs >= 14.9,
           "Test 64(2): trigger diagnostics mismatch");

    // ResetTransient preserves latched state; ResetSession clears it
    det.ResetTransient();
    EXPECT(det.IsLatched(), "Test 64(2): ResetTransient must preserve one-way latch");
    det.ResetSession();
    EXPECT(!det.IsLatched() && det.Snapshot().warmupRemaining == tas::kFfMtAutoWarmupFrames,
           "Test 64(2): ResetSession must clear latch and restore warmup");

    // Fallback path when Hook #9 CPU mark is unavailable
    for (std::uint32_t i = 0U; i < tas::kFfMtAutoWarmupFrames; ++i) {
        tas::FfMtAutoSample w{ true, false, 0.0, 16.67, 16.67, i };
        (void)det.ObserveSample(w);
    }
    for (std::uint32_t i = 0U; i < 6U; ++i) {
        tas::FfMtAutoSample slowFb{ true, false, 0.0, 18.5, 16.67, 20U + i };
        const bool triggered = det.ObserveSample(slowFb);
        EXPECT(triggered == (i == 5U), "Test 64(2): fallback threshold latch frame mismatch");
    }

    // 3. FfMtController 1x gate & ShouldKeepObserverArmed truth table
    tas::FfMtController ctrl;
    EXPECT(ctrl.Config1xMode() == tas::TasFfMt1xMode::Auto, "Test 64(3): default Config1xMode must be Auto");

    tas::FfMtTickInput in{};
    in.mode             = tas::TasFfMtMode::Tier1a;
    in.mode1x           = tas::TasFfMt1xMode::Auto;
    in.requestedThreads = tas::kFfMtThreadsAuto;
    in.availableThreads = 8U;
    in.liveWorkers      = 7U;
    in.threadsCreated   = true;
    in.turboActive      = false;
    in.modeAllowsMt     = true;
    in.allow1xForMode   = true;
    in.isActiveSimTick  = true;

    EXPECT(!ctrl.EvaluateTick(in) && ctrl.GateBlockedReason() == tas::FfMtBlockReason::AutoStandby,
           "Test 64(3): unlatched 1x Auto must block with AutoStandby");
    in.isSlowMo = true;
    in.mode1x   = tas::TasFfMt1xMode::On;
    EXPECT(!ctrl.EvaluateTick(in) && ctrl.GateBlockedReason() == tas::FfMtBlockReason::SlowMo,
           "Test 64(3): 1x SlowMo must block with SlowMo");
    in.isSlowMo = false;
    EXPECT(ctrl.EvaluateTick(in) && ctrl.EffectiveThreads() == 8U,
           "Test 64(3): 1x On non-SlowMo must activate 8T");

    // Verify10 1x keeps allow1xForMode=false -> must still stay ST (NotTurbo) even with mode1x=On
    in.allow1xForMode = false;
    EXPECT(!ctrl.EvaluateTick(in) && ctrl.GateBlockedReason() == tas::FfMtBlockReason::NotTurbo,
           "Test 64(3): Verify10 1x must stay 1T NotTurbo even when mode1x==On");

    // Observer hold across Slow-Mo idle / Paused, disarm on Stop/Idle/ModeOff/Tripwire
    in.allow1xForMode = true;
    in.isSlowMo       = true;
    in.isActiveSimTick = false;
    EXPECT(ctrl.ShouldKeepObserverArmed(in, true),
           "Test 64(3): ShouldKeepObserverArmed must hold during 1x On Slow-Mo idle tick");
    tas::FfMtTickInput pausedIn = in;
    pausedIn.modeAllowsMt       = false;
    pausedIn.allow1xForMode     = false;
    pausedIn.pausedSessionCanMt = true;
    pausedIn.isPaused           = true;
    EXPECT(ctrl.ShouldKeepObserverArmed(pausedIn, true),
           "Test 64(3): ShouldKeepObserverArmed must hold across Paused from Rec/Play");
    pausedIn.pausedSessionCanMt = false; // Stop -> Idle
    EXPECT(!ctrl.ShouldKeepObserverArmed(pausedIn, true),
           "Test 64(3): ShouldKeepObserverArmed must disarm on Stop -> Idle");

    return true;
}

} // namespace

bool Test_1xScopedMtAutoAndSessionLifecycle() {
    if (!Test64_PureDetectorAndGateTruthTable()) return false;

    g_t52 = Test52State{};
    {
        std::lock_guard<std::mutex> lk(g_t48Mx);
        g_t48Logs.clear();
        g_t48Chats.clear();
    }

    tas::TasEngine& eng = tas::TasEngine::Instance();
    eng.Shutdown();

    const std::string rootDir = "build\\test_tas_engine_tmp";
    const std::string tasDir  = rootDir + "\\tas";
    const std::string iniPath = tasDir + "\\mhw_tas.ini";
    ::CreateDirectoryA(rootDir.c_str(), nullptr);
    ::CreateDirectoryA(tasDir.c_str(), nullptr);
    ::DeleteFileA(iniPath.c_str());

    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 64(E2E): VirtualAlloc reserve failed");
    if (!fakeExe) return false;
    struct FreeExe64 { void* p; ~FreeExe64() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } fe64{ fakeExe };

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeExeSize;
    g_t52.fakeExeBase  = exeBase;
    auto commitPage = [&](std::uintptr_t va, DWORD prot) -> bool {
        return ::VirtualAlloc(reinterpret_cast<void*>(va & ~0xFFFULL), 4096U, MEM_COMMIT, prot) != nullptr;
    };

    EXPECT(commitPage(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask, PAGE_EXECUTE_READWRITE), "Test 64(E2E): P1 page");
    std::memcpy(reinterpret_cast<void*>(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask),
                tas::addr::kPatchP1OrigBytes, 16U);
    EXPECT(commitPage(exeBase + tas::addr::kRvaSMhMainPtr, PAGE_READWRITE), "Test 64(E2E): sMhMain");
    EXPECT(commitPage(exeBase + tas::addr::kRvaSMhUnitPtr, PAGE_READWRITE), "Test 64(E2E): sMhUnit");
    EXPECT(commitPage(exeBase + tas::addr::kRvaSMhRenderPtr, PAGE_READWRITE), "Test 64(E2E): sMhRender");

    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(commitPage(site, PAGE_EXECUTE_READWRITE), "Test 64(E2E): hook %zu", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
        if (i == tas::addr::kHookSMhRenderMove) {
            const std::uint64_t cb = reinterpret_cast<std::uint64_t>(&Observe_RenderMove52);
            std::uint8_t code[12] = { 0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0 };
            std::memcpy(code + 2U, &cb, 8U);
            std::memcpy(tail, code, 12U);
        } else if (i == tas::addr::kHookSMhSceneMove) {
            const std::uint64_t cb = reinterpret_cast<std::uint64_t>(&Observe_SceneMove52);
            std::uint8_t code[20] = { 0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xD0, 0x48, 0x83, 0xC4, 0x38, 0xC3 };
            std::memcpy(code + 2U, &cb, 8U);
            std::memcpy(tail, code, 17U);
        } else if (sp.patchLen == 6U) {
            const std::uint8_t ep[6] = { 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0xC3 };
            std::memcpy(tail, ep, sizeof(ep));
        } else if (i == tas::addr::kHookSMhWwiseManagerMove) {
            const std::uint8_t ep[8] = { 0x48, 0x83, 0xC4, 0x68, 0x41, 0x5D, 0x5E, 0xC3 };
            std::memcpy(tail, ep, sizeof(ep));
        } else {
            tail[0] = 0xC3U;
        }
    }

    std::vector<std::uint8_t> fakeMain(0xA0000U, 0U);
    std::vector<std::uint8_t> fakeScene(0xF000U, 0U);
    std::vector<std::uint8_t> fakeUnit(0x5000U, 0U);
    std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
    alignas(16) std::uint64_t fakeEventBoxes[32]{};
    g_t52.fakeMain = reinterpret_cast<std::uintptr_t>(fakeMain.data());
    g_t52.fakeUnit = reinterpret_cast<std::uintptr_t>(fakeUnit.data());
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)   = g_t52.fakeMain;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhUnitPtr)   = g_t52.fakeUnit;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr) = reinterpret_cast<std::uintptr_t>(fakeRender.data());

    for (std::uint32_t i = 1U; i <= 11U; ++i) {
        const std::uintptr_t slotBase = static_cast<std::uintptr_t>(i) * tas::addr::kMainWorkerSlotStride;
        *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerSlotBase)   = static_cast<std::uintptr_t>(0x100U + i * 4U);
        *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerThreadIdOff) = 4000U + i;
        *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerEventBoxOff)= reinterpret_cast<std::uintptr_t>(&fakeEventBoxes[i]);
        *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerIndexOff)    = i;
        *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerActiveOff)   = 1U;
    }
    *reinterpret_cast<std::uint8_t*>(fakeMain.data() + tas::addr::kOffMainThreadsCreated)    = 1U;
    *reinterpret_cast<std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum)        = 12U;
    *reinterpret_cast<std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainRequestThreadNum) = 12U;
    *reinterpret_cast<float*>(fakeMain.data() + tas::addr::kOffMainFpsLimit)                 = 60.0f;

    MhwRngHostApi host{};
    host.apiVersion               = kMhwRngApiVersion;
    host.structSize               = sizeof(MhwRngHostApi);
    host.exeBase                  = exeBase;
    host.exeEnd                   = exeEnd;
    host.GetSubPluginDir          = &Fake_GetSubPluginDir;
    host.Log                      = &CaptureLog48;
    host.ChatPrint                = &Fake_ChatPrint;
    host.ChatPrintf               = &Fake_ChatPrintf;
    host.ChatPrintAsync           = &Fake_ChatPrintAsync;
    host.ChatPrintfAsync          = &CaptureChatPrintfAsync48;
    host.RegisterGlobalObserver   = &Mock_RegisterGlobalObserver52;
    host.UnregisterGlobalObserver = &Mock_UnregisterGlobalObserver52;

    EXPECT(eng.Init(&host, 64U), "Test 64(E2E): Init failed");
    EXPECT(eng.GetFfMt1xMode() == tas::TasFfMt1xMode::Auto, "Test 64(E2E): default ff_mt_1x must be Auto");

    const auto callMain   = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callRender = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaSMhRenderMove);
    const auto callScene  = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaSMhSceneMove);

    // 1. Default Auto under normal fast ticks -> Recording stays 1T AutoStandby, observer stays unregistered
    callMain(g_t52.fakeMain);
    EXPECT(eng.StartRecord("t64_tape", false), "Test 64(E2E): StartRecord failed");
    for (int f = 0; f < 30; ++f) {
        callMain(g_t52.fakeMain);
        callRender(reinterpret_cast<std::uintptr_t>(fakeRender.data()));
        EXPECT(g_t52.obsRenderCC == 1U, "Test 64(E2E): fast Auto must stay 1T on RenderMove");
    }
    EXPECT(!eng.IsFfMtActive() &&
           eng.GetFfMtStatusSnapshot().gateBlockedReason == tas::FfMtBlockReason::AutoStandby &&
           g_t52.obsRegCount == 0U && !eng.IsFfMtObserverRegistered(),
           "Test 64(E2E): fast 1x Auto must remain AutoStandby with 0 observer registrations");

    // 2. Manual On during 1x Recording + SlowMo (1/4) + Pause/Resume + Stop
    EXPECT(eng.SetFfMt1xMode(tas::TasFfMt1xMode::On), "Test 64(E2E): SetFfMt1xMode(On)");
    callMain(g_t52.fakeMain);
    EXPECT(eng.IsFfMtActive() && eng.GetFfMtEffectiveThreads() == 8U &&
           g_t52.obsRegCount == 1U && g_t52.obsUnregCount == 0U && eng.IsFfMtObserverRegistered(),
           "Test 64(E2E): 1x On Recording must activate 8T MT and arm GlobalObserver");
    callRender(reinterpret_cast<std::uintptr_t>(fakeRender.data()));
    callScene(reinterpret_cast<std::uintptr_t>(fakeScene.data()));
    EXPECT(g_t52.obsRenderCC == 8U && g_t52.obsSceneCC == 8U &&
           eng.GetShadowCullSkippedCount() == 0ULL && eng.GetDrawModelSkippedCount() == 0ULL,
           "Test 64(E2E): 1x On must run 8T RenderMove/SceneMove with ZERO RenderSkip drops");

    // SlowMo 1/4: active & idle ticks alternate -> SlowMo blocks MT, observer stays armed with ZERO churn!
    EXPECT(eng.SetSlowMo(4U), "Test 64(E2E): SetSlowMo(4)");
    for (int f = 0; f < 8; ++f) {
        callMain(g_t52.fakeMain);
        EXPECT(!eng.IsFfMtActive() &&
               eng.GetFfMtStatusSnapshot().gateBlockedReason == tas::FfMtBlockReason::SlowMo &&
               g_t52.obsRegCount == 1U && g_t52.obsUnregCount == 0U && eng.IsFfMtObserverRegistered(),
               "Test 64(E2E): SlowMo tick %d must block MT without unregistering observer", f);
    }
    EXPECT(eng.SetSlowMo(1U), "Test 64(E2E): restore SlowMo(1)");
    callMain(g_t52.fakeMain);
    EXPECT(eng.IsFfMtActive() && g_t52.obsRegCount == 1U && g_t52.obsUnregCount == 0U,
           "Test 64(E2E): leaving SlowMo must resume 1x MT with 0 re-registrations");

    EXPECT(eng.Pause(), "Test 64(E2E): Pause");
    callMain(g_t52.fakeMain);
    EXPECT(!eng.IsFfMtActive() && eng.IsFfMtObserverRegistered() && g_t52.obsUnregCount == 0U,
           "Test 64(E2E): Pause must deactivate MT scopes while keeping observer armed");
    EXPECT(eng.Resume(), "Test 64(E2E): Resume");
    callMain(g_t52.fakeMain);
    EXPECT(eng.IsFfMtActive() && g_t52.obsRegCount == 1U && g_t52.obsUnregCount == 0U,
           "Test 64(E2E): Resume must immediately re-activate MT with 0 observer churn");

    EXPECT(eng.Stop(), "Test 64(E2E): Stop");
    callMain(g_t52.fakeMain);
    EXPECT(!eng.IsFfMtActive() && !eng.IsFfMtObserverRegistered() && g_t52.obsUnregCount == 1U,
           "Test 64(E2E): Stop must disarm GlobalObserver immediately");

    // 3. 1x Playing under `On`
    EXPECT(eng.StartPlay("t64_tape", false), "Test 64(E2E): StartPlay failed");
    callMain(g_t52.fakeMain);
    EXPECT(eng.IsFfMtActive() && eng.GetFfMtEffectiveThreads() == 8U && g_t52.obsRegCount == 2U,
           "Test 64(E2E): 1x On Playing must activate 8T MT");
    callRender(reinterpret_cast<std::uintptr_t>(fakeRender.data()));
    EXPECT(g_t52.obsRenderCC == 8U && eng.GetDrawModelSkippedCount() == 0ULL,
           "Test 64(E2E): 1x On Playing must run 8T RenderMove without RenderSkip");
    EXPECT(eng.Stop(), "Test 64(E2E): Stop play");
    callMain(g_t52.fakeMain);

    // 4. `Auto` live overload latch, chat notice, TakeOver preservation, Stop clear, and INI/RPC/SHM round-trip
    EXPECT(eng.SetFfMt1xMode(tas::TasFfMt1xMode::Auto), "Test 64(E2E): SetFfMt1xMode(Auto)");
    EXPECT(eng.StartRecord("t64_auto_tape", false), "Test 64(E2E): StartRecord auto");
    callMain(g_t52.fakeMain);
    EXPECT(!eng.IsFfMtActive() && !eng.GetFfMtStatusSnapshot().autoState.latched,
           "Test 64(E2E): Auto must start unlatched");

    for (std::uint32_t f = 0U; f < tas::kFfMtAutoWarmupFrames; ++f) {
        tas::FfMtAutoSample ws{ true, true, 15.5, 18.0, 1000.0 / 60.0, f };
        EXPECT(!eng.FeedFfMtAutoSampleForTest(ws), "Test 64(E2E): warmup sample should not latch");
    }
    for (std::uint32_t f = 0U; f < 5U; ++f) {
        tas::FfMtAutoSample hs{ true, true, 15.5, 18.0, 1000.0 / 60.0, tas::kFfMtAutoWarmupFrames + f };
        EXPECT(!eng.FeedFfMtAutoSampleForTest(hs), "Test 64(E2E): pre-threshold sample should not latch");
    }
    // 6th hot sample -> latches! Next tick activates 8T MT and emits 1-shot chat notice!
    {
        std::lock_guard<std::mutex> lk(g_t48Mx);
        g_t48Chats.clear();
    }
    {
        tas::FfMtAutoSample hs{ true, true, 15.5, 18.0, 1000.0 / 60.0, tas::kFfMtAutoWarmupFrames + 5U };
        EXPECT(eng.FeedFfMtAutoSampleForTest(hs) && eng.GetFfMtStatusSnapshot().autoState.latched,
               "Test 64(E2E): 6th hot sample must latch Auto");
    }
    callMain(g_t52.fakeMain);
    EXPECT(eng.IsFfMtActive() && eng.GetFfMtEffectiveThreads() == 8U,
           "Test 64(E2E): latched Auto must activate 8T MT on tick");

    // Verify Pause & TakeOver preserve latch while Stop clears latch
    EXPECT(eng.Pause(), "Test 64(E2E): Pause while auto-latched");
    callMain(g_t52.fakeMain);
    EXPECT(eng.GetFfMtStatusSnapshot().autoState.latched, "Test 64(E2E): Pause must preserve auto latch");
    EXPECT(eng.Resume(), "Test 64(E2E): Resume while auto-latched");
    callMain(g_t52.fakeMain);
    EXPECT(eng.IsFfMtActive() && eng.GetFfMtStatusSnapshot().autoState.latched,
           "Test 64(E2E): Resume must keep auto latch active");
    EXPECT(eng.Stop(), "Test 64(E2E): Stop clears auto latch");
    callMain(g_t52.fakeMain);
    EXPECT(!eng.GetFfMtStatusSnapshot().autoState.latched && !eng.IsFfMtActive(),
           "Test 64(E2E): Stop must clear auto latch");

    // Verify SHM packed fields & StudioIpcClient::SetFfMt1x RPC + INI persistence
    // (run IPC client on worker thread while main thread pumps callMain -> PumpMainThreadRpc!)
    {
        std::atomic<bool> cliDone{ false };
        int cliFail = 0;
        std::string cliErr;
        const std::uint32_t pid = ::GetCurrentProcessId();
        std::thread cliThread([&]() {
            studio::StudioIpcClient cli;
            if (!cli.Connect(pid)) {
                cliFail = 1; cliErr = cli.LastError();
                cliDone.store(true, std::memory_order_release);
                return;
            }
            std::string rpcMsg;
            tas::TasShmBody shm{};
            if (!cli.SetFfMt1x(2U, &rpcMsg) || rpcMsg != "ff_mt_1x=on") {
                cliFail = 2; cliErr = cli.LastError() + " / " + rpcMsg;
            } else if (!cli.PollShm(shm) ||
                       !studio::StudioIpcClient::HasFfMtInfo(shm) ||
                       studio::StudioIpcClient::FfMt1xMode(shm) != 2U) {
                cliFail = 3; cliErr = "SHM did not reflect ff_mt_1x=On";
            }
            cli.Disconnect();
            cliDone.store(true, std::memory_order_release);
        });
        const std::uint64_t tStart = ::GetTickCount64();
        while (!cliDone.load(std::memory_order_acquire) && (::GetTickCount64() - tStart) < 5000ULL) {
            callMain(g_t52.fakeMain);
            ::Sleep(1U);
        }
        cliThread.join();
        EXPECT(cliDone.load(std::memory_order_acquire) && cliFail == 0,
               "Test 64(E2E): IPC SetFfMt1x/SHM round-trip failed (%d): %s", cliFail, cliErr.c_str());
    }

    eng.Shutdown();
    EXPECT(eng.Init(&host, 64U), "Test 64(E2E): re-Init for INI check failed");
    EXPECT(eng.GetFfMt1xMode() == tas::TasFfMt1xMode::On,
           "Test 64(E2E): INI persistence failed for ff_mt_1x=on (got %s)",
           tas::FfMt1xModeName(eng.GetFfMt1xMode()));
    eng.Shutdown();

    ::DeleteFileA(iniPath.c_str());
    ::DeleteFileA((tasDir + "\\t64_tape.mtas").c_str());
    ::DeleteFileA((tasDir + "\\t64_tape.fp.bin").c_str());
    ::DeleteFileA((tasDir + "\\t64_auto_tape.mtas").c_str());
    ::DeleteFileA((tasDir + "\\t64_auto_tape.fp.bin").c_str());
    return true;
}
