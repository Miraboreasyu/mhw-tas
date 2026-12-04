// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 42
// ============================================================================
#include "test_t52_helpers.h"

// ============================================================================
//  Test 61: Wwise Queue1 Backpressure (#26), Non-Preview Telemetry Throttle
//           (#27..#30), Line 19 uMhEffect +0x5F8/+0x650 Rejection, Monotonic
//           mWallMs StartQpcTick Preservation & Auto-Pause/Stop Health Logs
// ============================================================================
struct Test61State {
    std::uintptr_t fakeExeBase         = 0U;
    std::uintptr_t fakeMain            = 0U;
    std::uintptr_t fakeUnit            = 0U;
    std::uintptr_t fakeWwiseDriver     = 0U;
    std::uintptr_t fakeQueue1          = 0U;
    std::uint32_t  wwiseMoveCalls      = 0U;
    std::uint32_t  q1PushCalls         = 0U;
    std::uint32_t  q1LastOp            = 0U;
    std::uint8_t   q1ReturnOk          = 1U;
    std::uint32_t  wakeCalls           = 0U;
    std::uintptr_t wakeLastArg         = 0U;
    std::uint32_t  drainOnWakeNth      = 0U;
    std::uint32_t  mtUnitsExecuted     = 0U;
    std::uint32_t  serialUnitsExecuted = 0U;
    std::uint32_t  lastExecJobCount    = 0U;
    std::uint32_t  hostEngineMode      = kMhwRngModeTakeover;
};
Test61State g_t61{};

void __fastcall Mock_SetEngineMode61(std::uint32_t mode) {
    g_t61.hostEngineMode = mode;
}
std::uint32_t __fastcall Mock_GetEngineMode61() {
    return g_t61.hostEngineMode;
}
void __fastcall Observe_WwiseMove61(std::uintptr_t /*mgr*/) {
    ++g_t61.wwiseMoveCalls;
}
std::uint8_t __fastcall Observe_WwiseQueue1Push61(std::uintptr_t /*q*/, std::uintptr_t req) {
    ++g_t61.q1PushCalls;
    if (req != 0U) {
        g_t61.q1LastOp = *reinterpret_cast<const std::uint32_t*>(req + tas::addr::kOffWwiseReqOpcode);
    }
    return g_t61.q1ReturnOk;
}
void __fastcall Mock_WwiseWake61(std::uintptr_t updateThread) {
    ++g_t61.wakeCalls;
    g_t61.wakeLastArg = updateThread;
    if (g_t61.drainOnWakeNth > 0U && g_t61.wakeCalls >= g_t61.drainOnWakeNth && g_t61.fakeQueue1 != 0U) {
        // Simulate WwiseWorkerThread advancing read_idx to drain Queue1 below 512!
        const std::uint32_t w = *reinterpret_cast<const std::uint32_t*>(g_t61.fakeQueue1 + tas::addr::kOffWwiseQueue1WriteIdx);
        *reinterpret_cast<std::uint32_t*>(g_t61.fakeQueue1 + tas::addr::kOffWwiseQueue1ReadIdx) = w;
    }
}
void __fastcall Mock_ExecuteJob61(std::uintptr_t /*sMain*/,
                                  std::uint32_t /*flags*/,
                                  void* jobsRaw,
                                  std::uint32_t count,
                                  std::uintptr_t /*arg5*/) {
    struct JobItem61 { std::uintptr_t arg0; std::uintptr_t fn; std::uint32_t pad[4]; };
    auto* jobs = static_cast<const JobItem61*>(jobsRaw);
    g_t61.lastExecJobCount = count;
    for (std::uint32_t i = 0U; i < count; ++i) {
        const auto fn = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(jobs[i].fn);
        if (fn) fn(jobs[i].arg0);
        ++g_t61.mtUnitsExecuted;
    }
}
void __fastcall Mock_UnitGenericMove61(std::uintptr_t /*u*/) {
    if (tas::TasEngine::GetVfxUnitMoveDepthForTest() == 0U) {
        ++g_t61.serialUnitsExecuted;
    }
}

bool Test_WwiseQueue1BackpressureAndSafetyFixes() {
    g_t61 = Test61State{};
    auto resetLogs61 = []() {
        std::lock_guard<std::mutex> lk(g_t48Mx);
        g_t48Logs.clear();
        g_t48Chats.clear();
    };
    auto hasLog61 = [](const char* needle) -> bool {
        std::lock_guard<std::mutex> lk(g_t48Mx);
        for (const auto& s : g_t48Logs) {
            if (s.find(needle) != std::string::npos) return true;
        }
        return false;
    };
    resetLogs61();

    // ---- PART 1: Pure helper unit checks (zero game memory) ----
    EXPECT(tas::IsWwiseStatelessTelemetryOpcode(4U) &&
           tas::IsWwiseStatelessTelemetryOpcode(5U) &&
           tas::IsWwiseStatelessTelemetryOpcode(6U) &&
           tas::IsWwiseStatelessTelemetryOpcode(17U) &&
           !tas::IsWwiseStatelessTelemetryOpcode(0U) &&
           !tas::IsWwiseStatelessTelemetryOpcode(1U) &&
           !tas::IsWwiseStatelessTelemetryOpcode(7U) &&
           !tas::IsWwiseStatelessTelemetryOpcode(8U) &&
           !tas::IsWwiseStatelessTelemetryOpcode(9U) &&
           !tas::IsWwiseStatelessTelemetryOpcode(12U) &&
           !tas::IsWwiseStatelessTelemetryOpcode(21U),
           "Test 61(1a): IsWwiseStatelessTelemetryOpcode must allow ONLY {4,5,6,17}");

    {
        std::uint32_t used = 999U;
        EXPECT(tas::ComputeWwiseQueueUsed(10U, 1000U, 1024U, used) && used == 34U,
               "Test 61(1b): wrap-around Queue1 used must be 34, got %u", used);
        EXPECT(tas::ComputeWwiseQueueUsed(512U, 0U, 1024U, used) && used == 512U,
               "Test 61(1b): linear Queue1 used must be 512, got %u", used);
        EXPECT(!tas::ComputeWwiseQueueUsed(0U, 0U, 0U, used) &&
               !tas::ComputeWwiseQueueUsed(0U, 0U, 32U, used) &&
               !tas::ComputeWwiseQueueUsed(0U, 0U, 1000U, used) &&
               !tas::ComputeWwiseQueueUsed(1024U, 0U, 1024U, used) &&
               !tas::ComputeWwiseQueueUsed(0U, 1024U, 1024U, used),
               "Test 61(1b): invalid cap/indices must be rejected safely");
    }

    {
        const std::int64_t freq = 10000000LL; // 10 MHz
        const std::int64_t start0 = 5000000000LL;
        const std::int64_t nowTick = start0 + 66LL * freq; // 66s real elapsed
        std::int64_t newStart = start0;
        // Virtual clock ahead at 386,000 ms (+320s ahead of real 66,000 ms)
        EXPECT(tas::ComputeMonotonicStartQpcTick(nowTick, start0, freq, 386000ULL, newStart),
               "Test 61(1c): expected monotonic startTick shift");
        const std::uint64_t recomputedMs = static_cast<std::uint64_t>(nowTick - newStart) * 1000ULL / static_cast<std::uint64_t>(freq);
        EXPECT(recomputedMs == 386000ULL, "Test 61(1c): recomputed realWallMs=%llu expected 386000",
               static_cast<unsigned long long>(recomputedMs));
        // No shift when virtual clock <= real clock or invalid inputs
        EXPECT(!tas::ComputeMonotonicStartQpcTick(nowTick, start0, freq, 60000ULL, newStart) &&
               !tas::ComputeMonotonicStartQpcTick(nowTick, 0LL, freq, 386000ULL, newStart) &&
               !tas::ComputeMonotonicStartQpcTick(nowTick, start0, 0LL, 386000ULL, newStart) &&
               !tas::ComputeMonotonicStartQpcTick(nowTick, start0, freq, 90000000ULL, newStart),
               "Test 61(1c): ComputeMonotonicStartQpcTick guard cases failed");
    }

    {
        tas::VfxUnitPurityInput v{};
        v.kind = tas::VfxUnitKind::MhEffect;
        v.decalInited = 1U;
        EXPECT(tas::IsVfxUnitPureForMt(v), "Test 61(1d): clean uMhEffect should be pure");
        v.wwiseContainer = 0x12340000ULL;
        EXPECT(!tas::IsVfxUnitPureForMt(v), "Test 61(1d): uMhEffect with +0x5F8 cWwiseContainer* MUST be rejected");
        v.wwiseContainer = 0U;
        v.seTriggerCount = 1U;
        EXPECT(!tas::IsVfxUnitPureForMt(v), "Test 61(1d): uMhEffect with +0x650 seTriggerCount>0 MUST be rejected");
        v.kind = tas::VfxUnitKind::BindMhEffect;
        v.seTriggerCount = 0U;
        EXPECT(tas::IsVfxUnitPureForMt(v), "Test 61(1d): clean uBindMhEffect should be pure");
        v.wwiseContainer = 0x56780000ULL;
        EXPECT(!tas::IsVfxUnitPureForMt(v), "Test 61(1d): uBindMhEffect with +0x5F8 cWwiseContainer* MUST be rejected");
    }

    // ---- PART 2: Full 27-hook live-detour TasEngine verification ----
    tas::TasEngine& eng = tas::TasEngine::Instance();
    eng.Shutdown();

    const std::string rootDir = "build\\test_tas_engine_tmp";
    const std::string tasDir  = rootDir + "\\tas";
    const std::string iniPath = tasDir + "\\mhw_tas.ini";
    ::CreateDirectoryA(rootDir.c_str(), nullptr);
    ::CreateDirectoryA(tasDir.c_str(), nullptr);
    ::DeleteFileA(iniPath.c_str());

    constexpr std::size_t kFakeExeSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 61: VirtualAlloc reserve failed");
    if (!fakeExe) return false;
    struct FreeExe61 { std::uint8_t* p; ~FreeExe61() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } fe61{ fakeExe };

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeExeSize;
    g_t61.fakeExeBase  = exeBase;
    auto commitPage = [](std::uintptr_t va, DWORD prot) -> bool {
        return ::VirtualAlloc(reinterpret_cast<void*>(va & ~0xFFFULL), 8192U, MEM_COMMIT, prot) != nullptr;
    };

    EXPECT(commitPage(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask, PAGE_EXECUTE_READWRITE), "Test 61: commit P1");
    std::memcpy(reinterpret_cast<void*>(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask),
                tas::addr::kPatchP1OrigBytes, 16U);
    EXPECT(commitPage(exeBase + tas::addr::kRvaWwiseUpdateThreadWake, PAGE_EXECUTE_READWRITE), "Test 61: commit wake");
    std::memcpy(reinterpret_cast<void*>(exeBase + tas::addr::kRvaWwiseUpdateThreadWake),
                tas::addr::kWwiseUpdateThreadWakeProto, sizeof(tas::addr::kWwiseUpdateThreadWakeProto));
    EXPECT(commitPage(exeBase + tas::addr::kRvaSMhMainPtr, PAGE_READWRITE), "Test 61: commit sMhMain ptr");
    EXPECT(commitPage(exeBase + tas::addr::kRvaSMhUnitPtr, PAGE_READWRITE), "Test 61: commit sMhUnit ptr");
    EXPECT(commitPage(exeBase + tas::addr::kRvaSMhRenderPtr, PAGE_READWRITE), "Test 61: commit sMhRender ptr");
    EXPECT(commitPage(exeBase + tas::addr::kRvaSWwiseDriverPtr, PAGE_READWRITE), "Test 61: commit sWwiseDriver ptr");
    EXPECT(commitPage(exeBase + tas::addr::kRvaSWwiseManagerPtr, PAGE_READWRITE), "Test 61: commit sWwiseManager ptr");
    EXPECT(commitPage(exeBase + tas::addr::kRvaWwiseQueue1, PAGE_READWRITE), "Test 61: commit Queue1");
    EXPECT(commitPage(exeBase + tas::addr::kRvaMhEffectVft, PAGE_READWRITE), "Test 61: commit uMhEffect vft");
    EXPECT(commitPage(exeBase + tas::addr::kRvaBindMhEffectVft, PAGE_READWRITE), "Test 61: commit uBindMhEffect vft");

    struct SynthStub61 { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
    const SynthStub61 kStubs61[tas::addr::kHookCount] = {
        { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 7U, { 0xB0, 0x01, 0x41, 0x5D, 0x5E, 0x5B, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 5U, { 0x48, 0x83, 0xC4, 0x38, 0xC3 } },
        { 1U, { 0xC3 } },
        { 5U, { 0x5F, 0x5E, 0x5B, 0x5D, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0xC3 } },
        { 3U, { 0x5F, 0x5D, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x68, 0x41, 0x5D, 0x5E, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }
    };
    auto emitTailJump = [](std::uint8_t* dst, std::uint64_t target) {
        std::uint8_t code[12] = { 0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0 };
        std::memcpy(code + 2U, &target, 8U);
        std::memcpy(dst, code, sizeof(code));
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(commitPage(site, PAGE_EXECUTE_READWRITE), "Test 61: commit hook %zu", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
        if (i == tas::addr::kHookSMhWwiseManagerMove) {
            // Undo `push rsi; push r13; sub rsp, 0x68` before tail-jump!
            const std::uint8_t undo[7] = { 0x48, 0x83, 0xC4, 0x68, 0x41, 0x5D, 0x5E };
            std::memcpy(tail, undo, sizeof(undo));
            emitTailJump(tail + sizeof(undo), reinterpret_cast<std::uint64_t>(&Observe_WwiseMove61));
        } else if (i == tas::addr::kHookWwiseQueue1Push) {
            emitTailJump(tail, reinterpret_cast<std::uint64_t>(&Observe_WwiseQueue1Push61));
        } else {
            std::memcpy(tail, kStubs61[i].epilogue, kStubs61[i].epilogueLen);
        }
    }

    std::vector<std::uint8_t> fakeMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeUnit(0x5000U, 0U);
    std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
    std::vector<std::uint8_t> fakeWwiseDriver(0x400U, 0U);
    std::vector<std::uint8_t> fakeWwiseMgr(0x400U, 0U);
    alignas(16) std::uint64_t fakeEventBoxes[32]{};

    g_t61.fakeMain        = reinterpret_cast<std::uintptr_t>(fakeMain.data());
    g_t61.fakeUnit        = reinterpret_cast<std::uintptr_t>(fakeUnit.data());
    g_t61.fakeWwiseDriver = reinterpret_cast<std::uintptr_t>(fakeWwiseDriver.data());
    g_t61.fakeQueue1      = exeBase + tas::addr::kRvaWwiseQueue1;

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)      = g_t61.fakeMain;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhUnitPtr)      = g_t61.fakeUnit;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)    = reinterpret_cast<std::uintptr_t>(fakeRender.data());
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSWwiseDriverPtr) = g_t61.fakeWwiseDriver;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSWwiseManagerPtr)= reinterpret_cast<std::uintptr_t>(fakeWwiseMgr.data());

    // Populate sWwiseManager stats (+0xF8 GameObjectInfo=42, +0x70 CullingInfo=7, +0x2F0 mPendingStopList=0)
    *reinterpret_cast<std::uint32_t*>(fakeWwiseMgr.data() + tas::addr::kOffWwiseMgrGameObjCount)   = 42U;
    *reinterpret_cast<std::uint32_t*>(fakeWwiseMgr.data() + tas::addr::kOffWwiseMgrCullingCount)   = 7U;
    *reinterpret_cast<std::uint32_t*>(fakeWwiseMgr.data() + tas::addr::kOffWwiseMgrPendingStopCnt) = 0U;

    // Populate Queue1 header (cap = 1024)
    *reinterpret_cast<std::uint32_t*>(g_t61.fakeQueue1 + tas::addr::kOffWwiseQueue1Cap)      = 1024U;
    *reinterpret_cast<std::uint32_t*>(g_t61.fakeQueue1 + tas::addr::kOffWwiseQueue1WriteIdx) = 0U;
    *reinterpret_cast<std::uint32_t*>(g_t61.fakeQueue1 + tas::addr::kOffWwiseQueue1ReadIdx)  = 0U;

    for (std::uint32_t i = 1U; i <= 11U; ++i) {
        const std::uintptr_t slotBase = static_cast<std::uintptr_t>(i) * tas::addr::kMainWorkerSlotStride;
        *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerSlotBase)    = 0x600U + i * 4U;
        *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerThreadIdOff)  = 9600U + i;
        *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerEventBoxOff) = reinterpret_cast<std::uintptr_t>(&fakeEventBoxes[i]);
        *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerIndexOff)     = i;
        *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerActiveOff)    = 1U;
        *reinterpret_cast<std::uint8_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerShutdownOff)   = 0U;
    }
    *reinterpret_cast<std::uint8_t*>(fakeMain.data() + tas::addr::kOffMainThreadsCreated)    = 1U;
    *reinterpret_cast<std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum)        = 12U;
    *reinterpret_cast<std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainRequestThreadNum) = 12U;
    *reinterpret_cast<float*>(fakeMain.data() + tas::addr::kOffMainTargetFps)                = 60.0f;
    *reinterpret_cast<float*>(fakeMain.data() + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<float*>(fakeMain.data() + tas::addr::kOffMainDeltaTime)                = 1.0f;

    // Seed live QPC freq & startTick on fakeMain so PreserveMonotonicWallClockSEH is tested end-to-end!
    LARGE_INTEGER qFreq{}, qNow{};
    ::QueryPerformanceFrequency(&qFreq);
    ::QueryPerformanceCounter(&qNow);
    const std::int64_t initStartTick = qNow.QuadPart - 10LL * qFreq.QuadPart; // 10s elapsed initially
    *reinterpret_cast<std::int64_t*>(fakeMain.data() + tas::addr::kOffMainQpcFreq)       = qFreq.QuadPart;
    *reinterpret_cast<std::int64_t*>(fakeMain.data() + tas::addr::kOffMainStartQpcTick)  = initStartTick;
    *reinterpret_cast<std::uint64_t*>(fakeMain.data() + tas::addr::kOffMainWallMs)       = 10000ULL;

    // Line 19: 16 pure uMhEffect/uBindMhEffect + 1 uMhEffect (+0x5F8 != 0) + 1 uBindMhEffect (+0x650 == 1)
    std::vector<std::vector<std::uint8_t>> l19Units(18U, std::vector<std::uint8_t>(0x6B0U, 0U));
    auto u19 = [&](std::size_t i) -> std::uintptr_t { return reinterpret_cast<std::uintptr_t>(l19Units[i].data()); };
    for (std::size_t i = 0U; i < l19Units.size(); ++i) {
        std::uint8_t* u = l19Units[i].data();
        const bool isBind = ((i & 1U) != 0U);
        *reinterpret_cast<std::uintptr_t*>(u)                           = exeBase + (isBind ? tas::addr::kRvaBindMhEffectVft : tas::addr::kRvaMhEffectVft);
        *reinterpret_cast<std::uint32_t*>(u + tas::addr::kOffUnitState) = tas::addr::kUnitStateActive;
        u[tas::addr::kOffMhEffectDecalInited]                           = 1U;
        if (i + 1U < l19Units.size()) {
            *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitNext) = u19(i + 1U);
        }
    }
    // Reject unit 16 (uMhEffect with cWwiseContainer* at +0x5F8) and unit 17 (uBindMhEffect with seTriggerCount at +0x650)
    *reinterpret_cast<std::uintptr_t*>(l19Units[16].data() + tas::addr::kOffMhEffectWwiseContainer) = 0x10002000ULL;
    *reinterpret_cast<std::uint32_t*>(l19Units[17].data() + tas::addr::kOffMhEffectSeTriggerCount)  = 1U;

    *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + tas::addr::kOffUnitMoveLineCount) = 40U;
    const std::uintptr_t l19Off = 19U * tas::addr::kUnitMoveLineStride;
    *reinterpret_cast<std::uintptr_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineHead)     = u19(0U);
    *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineFlags)     = 1U;
    *reinterpret_cast<std::uint16_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineUnitCount) = 18U;
    *reinterpret_cast<float*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineSpeedScale)        = 1.0f;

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
    host.SetEngineMode            = &Mock_SetEngineMode61;
    host.GetEngineMode            = &Mock_GetEngineMode61;
    host.RegisterGlobalObserver   = &Mock_RegisterGlobalObserver52;
    host.UnregisterGlobalObserver = &Mock_UnregisterGlobalObserver52;

    EXPECT(eng.Init(&host, 61U), "Test 61: Init failed");
    EXPECT(eng.GetStatusSnapshot().installedHookMask == 0x7FFFFFFFU && eng.IsWwiseWakeVerified(),
           "Test 61: expected 31-hook mask 0x7FFFFFFF and IsWwiseWakeVerified()==true");
    eng.SetUnitMoveLineTargetsForTest(&Mock_ExecuteJob61, &Mock_UnitGenericMove61);
    eng.SetWwiseWakeFnForTest(&Mock_WwiseWake61);

    const auto callMain          = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callMoveLine      = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uint32_t)>(exeBase + tas::addr::kRvaUnitMoveLine);
    const auto callWwiseMove     = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaSMhWwiseManagerMove);
    const auto callQ1Push        = reinterpret_cast<std::uint8_t(__fastcall*)(std::uintptr_t, std::uintptr_t)>(exeBase + tas::addr::kRvaWwiseQueue1Push);

    alignas(16) std::uint8_t reqBuf[0xD0]{};
    auto makeReq = [&](std::uint32_t op) -> std::uintptr_t {
        *reinterpret_cast<std::uint32_t*>(reqBuf + tas::addr::kOffWwiseReqOpcode) = op;
        return reinterpret_cast<std::uintptr_t>(reqBuf);
    };

    // Idle mode: even with Queue1 used == 700, Hook #26 MUST NOT wake or wait, and #27 passes through!
    *reinterpret_cast<std::uint32_t*>(g_t61.fakeQueue1 + tas::addr::kOffWwiseQueue1WriteIdx) = 700U;
    *reinterpret_cast<std::uint32_t*>(g_t61.fakeQueue1 + tas::addr::kOffWwiseQueue1ReadIdx)  = 0U;
    callWwiseMove(reinterpret_cast<std::uintptr_t>(fakeWwiseMgr.data()));
    EXPECT(callQ1Push(g_t61.fakeQueue1, makeReq(4U)) == 1U, "Test 61(Idle): Queue1::push must pass through");
    EXPECT(g_t61.wwiseMoveCalls == 1U && g_t61.q1PushCalls == 1U &&
           g_t61.wakeCalls == 0U && eng.GetWwiseSkippedCount() == 0ULL && eng.GetWwiseQueue1MaxUsed() == 0U,
           "Test 61(Idle): Idle mode must leave Wwise completely untouched");

    // Record 20 frames -> Play -> Turbo FF + ff_mode=skip(500ms) + vfxLines=on
    *reinterpret_cast<std::uint32_t*>(g_t61.fakeQueue1 + tas::addr::kOffWwiseQueue1WriteIdx) = 0U;
    callMain(g_t61.fakeMain);
    EXPECT(eng.StartRecord("t61_tape", false), "Test 61: StartRecord failed");
    for (int f = 0; f < 20; ++f) callMain(g_t61.fakeMain);
    EXPECT(eng.Stop(), "Test 61: Stop failed");
    callMain(g_t61.fakeMain);

    EXPECT(eng.StartPlay("t61_tape", false), "Test 61: StartPlay failed");
    callMain(g_t61.fakeMain);
    EXPECT(eng.SetFfMode(tas::TasFfMode::RenderSkip, 500U), "Test 61: SetFfMode");
    EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 61: SetFastForward");
    EXPECT(eng.SetFfMtVfxLinesEnabled(true), "Test 61: SetFfMtVfxLinesEnabled(true)");
    callMain(g_t61.fakeMain); // Frame 1: PREVIEW frame
    EXPECT(!eng.IsRenderSkipQueuedThisTick(), "Test 61(A1): Frame 1 must be preview");

    // ---- PART A1: Preview frame -> #27 Queue1::push MUST pass through ALL opcodes ----
    EXPECT(callQ1Push(g_t61.fakeQueue1, makeReq(4U)) == 1U &&
           callQ1Push(g_t61.fakeQueue1, makeReq(5U)) == 1U &&
           callQ1Push(g_t61.fakeQueue1, makeReq(6U)) == 1U &&
           callQ1Push(g_t61.fakeQueue1, makeReq(17U)) == 1U,
           "Test 61(A1): preview frame must forward all telemetry opcodes");
    EXPECT(g_t61.q1PushCalls == 5U && eng.GetWwiseSkippedCount() == 0ULL,
           "Test 61(A1): preview frame must NOT skip any Queue1::push opcodes");

    // ---- PART A2: Non-preview Turbo frame -> #27 drops {4,5,6,17} & forwards {7,9}; non-Queue1 untouched ----
    callMain(g_t61.fakeMain); // Frame 2 (<500ms): NON-PREVIEW frame
    EXPECT(eng.IsRenderSkipQueuedThisTick(), "Test 61(A2): Frame 2 must be non-preview");

    const std::uint32_t pushBefore = g_t61.q1PushCalls;
    EXPECT(callQ1Push(g_t61.fakeQueue1, makeReq(4U)) == 1U &&
           callQ1Push(g_t61.fakeQueue1, makeReq(5U)) == 1U &&
           callQ1Push(g_t61.fakeQueue1, makeReq(6U)) == 1U &&
           callQ1Push(g_t61.fakeQueue1, makeReq(17U)) == 1U,
           "Test 61(A2): dropped stateless opcodes {4,5,6,17} must return 1");
    EXPECT(g_t61.q1PushCalls == pushBefore && eng.GetWwiseSkippedCount() == 4ULL,
           "Test 61(A2): {4,5,6,17} must NOT call orig_Queue1Push and must count wwiseSkip");

    // Opcodes 7 (BGM SetState) and 9 (PostEvent) MUST ALWAYS pass through!
    EXPECT(callQ1Push(g_t61.fakeQueue1, makeReq(7U)) == 1U && g_t61.q1LastOp == 7U &&
           callQ1Push(g_t61.fakeQueue1, makeReq(9U)) == 1U && g_t61.q1LastOp == 9U,
           "Test 61(A2): op7 (BGM SetState) & op9 (PostEvent) MUST pass through to orig_Queue1Push");
    EXPECT(g_t61.q1PushCalls == pushBefore + 2U && eng.GetWwiseSkippedCount() == 4ULL,
           "Test 61(A2): op7/op9 must invoke orig and not increment wwiseSkip");

    // Non-Queue1 buffer MUST NOT be touched even for opcode 4!
    alignas(16) std::uint8_t otherQueue[0x80]{};
    EXPECT(callQ1Push(reinterpret_cast<std::uintptr_t>(otherQueue), makeReq(4U)) == 1U &&
           g_t61.q1PushCalls == pushBefore + 3U && eng.GetWwiseSkippedCount() == 4ULL,
           "Test 61(A2): non-Queue1 address must always pass through untouched");

    // ---- PART B: Hook #26 backpressure (used>=256 -> wake; used>=512 -> wake+drain loop) ----
    *reinterpret_cast<std::uint32_t*>(g_t61.fakeQueue1 + tas::addr::kOffWwiseQueue1WriteIdx) = 300U;
    *reinterpret_cast<std::uint32_t*>(g_t61.fakeQueue1 + tas::addr::kOffWwiseQueue1ReadIdx)  = 0U;
    g_t61.drainOnWakeNth = 0U;
    callWwiseMove(reinterpret_cast<std::uintptr_t>(fakeWwiseMgr.data()));
    EXPECT(g_t61.wakeCalls == 1U &&
           g_t61.wakeLastArg == g_t61.fakeWwiseDriver + tas::addr::kOffWwiseDriverUpdateThread &&
           eng.GetWwiseQueue1MaxUsed() == 300U && g_t61.wwiseMoveCalls == 2U,
           "Test 61(B1): used=300 must wake(sWwiseDriver+0x38) once without blocking");

    *reinterpret_cast<std::uint32_t*>(g_t61.fakeQueue1 + tas::addr::kOffWwiseQueue1WriteIdx) = 600U;
    *reinterpret_cast<std::uint32_t*>(g_t61.fakeQueue1 + tas::addr::kOffWwiseQueue1ReadIdx)  = 0U;
    g_t61.drainOnWakeNth = g_t61.wakeCalls + 2U; // drain on 2nd wake inside backpressure loop
    callWwiseMove(reinterpret_cast<std::uintptr_t>(fakeWwiseMgr.data()));
    EXPECT(g_t61.wakeCalls >= 3U && eng.GetWwiseQueue1MaxUsed() == 600U &&
           *reinterpret_cast<const std::uint32_t*>(g_t61.fakeQueue1 + tas::addr::kOffWwiseQueue1ReadIdx) == 600U &&
           g_t61.wwiseMoveCalls == 3U,
           "Test 61(B2): used=600 must run backpressure wake+yield loop until drained <512");

    // ---- PART C: Hook #30 overflow drop telemetry & non-blocking wake ----
    g_t61.drainOnWakeNth = 0U;
    g_t61.q1ReturnOk     = 0U;
    const std::uint32_t wakesBeforeDrop = g_t61.wakeCalls;
    EXPECT(callQ1Push(g_t61.fakeQueue1, makeReq(9U)) == 0U, "Test 61(C): overflow push must return 0");
    g_t61.q1ReturnOk = 1U;
    EXPECT(eng.GetWwiseQueue1DropCount() == 1ULL && g_t61.wakeCalls == wakesBeforeDrop + 1U,
           "Test 61(C): failed push must increment q1Drops and issue non-blocking wake");

    // ---- PART D: Line 19 ReadVfxUnitPuritySEH rejects +0x5F8 cWwiseContainer* & +0x650 seTriggerCount>0 ----
    g_t61.mtUnitsExecuted     = 0U;
    g_t61.serialUnitsExecuted = 0U;
    g_t61.lastExecJobCount    = 0U;
    callMoveLine(g_t61.fakeUnit, 19U);
    EXPECT(g_t61.lastExecJobCount == 16U && g_t61.mtUnitsExecuted == 16U && g_t61.serialUnitsExecuted == 2U,
           "Test 61(D): Line 19 must dispatch 16 pure units MT and route 2 Wwise-bearing units (+0x5F8/+0x650) serial (mt=%u ser=%u)",
           g_t61.mtUnitsExecuted, g_t61.serialUnitsExecuted);

    // ---- PART E: prof_last.txt diagnostics + Stop health log + monotonic mWallMs + clean reset ----
    {
        std::string dumpPath, dumpBrief;
        EXPECT(eng.ProfDump(&dumpPath, &dumpBrief), "Test 61(E1): ProfDump failed");
        std::FILE* pf = nullptr;
        EXPECT(::fopen_s(&pf, dumpPath.c_str(), "rb") == 0 && pf != nullptr, "Test 61(E1): open prof_last.txt");
        std::string profTxt;
        if (pf) {
            char tmp[1024];
            std::size_t nr = 0U;
            while ((nr = std::fread(tmp, 1U, sizeof(tmp), pf)) > 0U) profTxt.append(tmp, nr);
            std::fclose(pf);
        }
        EXPECT(profTxt.find("wwise[wwiseSkip=4,q1Drops=1,q1Max=600,wwiseWaitMs=") != std::string::npos,
               "Test 61(E1): prof_last.txt missing wwise[...] diagnostics!\n%s", profTxt.c_str());
        ::DeleteFileA(dumpPath.c_str());
    }

    // Advance virtual mWallMs 180s ahead of real QPC before Stop() to verify monotonic mStartQpcTick preservation!
    *reinterpret_cast<std::uint64_t*>(fakeMain.data() + tas::addr::kOffMainWallMs) = 190000ULL;
    resetLogs61();
    EXPECT(eng.Stop(), "Test 61(E2): Stop failed");
    callMain(g_t61.fakeMain);

    const std::int64_t postStartTick = *reinterpret_cast<const std::int64_t*>(fakeMain.data() + tas::addr::kOffMainStartQpcTick);
    LARGE_INTEGER qAfter{};
    ::QueryPerformanceCounter(&qAfter);
    const std::uint64_t postRealWallMs =
        static_cast<std::uint64_t>(qAfter.QuadPart - postStartTick) * 1000ULL / static_cast<std::uint64_t>(qFreq.QuadPart);
    EXPECT(postStartTick < initStartTick && postRealWallMs >= 189990ULL && postRealWallMs <= 195000ULL,
           "Test 61(E2): mStartQpcTick must shift monotonically on Stop (postRealWallMs=%llu)",
           static_cast<unsigned long long>(postRealWallMs));

    const bool sawStopWwiseHealth =
        hasLog61("[tas] Wwise health (stop): q1Used=0 q1Max=600 q1Drops=1 wwiseSkip=4") &&
        hasLog61("sWwiseMgr[ok=1,gameObj=42,culling=7,pendingStop=0]");
    EXPECT(sawStopWwiseHealth, "Test 61(E2): Stop must log Wwise health with sWwiseMgr stats!");

    // RestoreAllEngineOverrides must reset all Wwise telemetry cleanly!
    EXPECT(eng.GetWwiseQueue1DropCount() == 0ULL &&
           eng.GetWwiseQueue1MaxUsed() == 0U &&
           eng.GetWwiseSkippedCount() == 0ULL &&
           eng.GetWwiseWakeCount() == 0ULL &&
           eng.GetWwiseWaitMs() == 0.0,
           "Test 61(E3): RestoreAllEngineOverrides must reset all Wwise counters");

    eng.SetUnitMoveLineTargetsForTest(nullptr, nullptr);
    eng.SetWwiseWakeFnForTest(nullptr);
    eng.Shutdown();
    ::DeleteFileA(iniPath.c_str());
    ::DeleteFileA((tasDir + "\\t61_tape.mtas").c_str());
    ::DeleteFileA((tasDir + "\\t61_tape.fp.bin").c_str());

    std::printf("[PASS] Test 61: Wwise Queue1 backpressure (#26), non-preview Queue1::push {4,5,6,17} filter (#27), uMhEffect +0x5F8/+0x650 purity, monotonic mWallMs & Wwise health logs verified!\n");
    return true;
}

// ---- Test 62: Frame-0 `cpAnimationLayer` stale `overFrame` / inactive-slot reset & `TasAnimDiag` diff ----

bool Test_Frame0AnimSlotOverFrameResetAndAnimDiag() {
    // 1. Verify `nAnimation::Motion::ctor` & `cpAnimationLayer::ctor` vtable LEAs against real `text_1523.bin`
    const std::string textBinEnv = GetTextBinPathFromEnv();
    if (textBinEnv.empty()) {
        std::printf("  [SKIP] Test 62(1): MHW_TEXT_BIN not set — skipping animation vft LEA byte check.\n");
    } else {
        std::FILE* fp = nullptr;
        if (::fopen_s(&fp, textBinEnv.c_str(), "rb") == 0 && fp != nullptr) {
            constexpr std::uint32_t kTextBaseRva = 0x1000U;
            auto checkLea = [&](std::uint32_t leaRva, const std::uint8_t expBytes[7], std::uint32_t expTargetRva, const char* name) -> bool {
                std::uint8_t got[7]{};
                if (::fseek(fp, static_cast<long>(leaRva - kTextBaseRva), SEEK_SET) != 0 ||
                    std::fread(got, 1U, 7U, fp) != 7U) {
                    return false;
                }
                if (std::memcmp(got, expBytes, 7U) != 0) {
                    std::printf("[FAIL] Test 62: %s LEA bytes mismatch @ +0x%X\n", name, leaRva);
                    return false;
                }
                std::int32_t disp = 0;
                std::memcpy(&disp, got + 3U, 4U);
                const std::uint32_t resolved = static_cast<std::uint32_t>(
                    static_cast<std::int64_t>(leaRva + 7U) + static_cast<std::int64_t>(disp));
                if (resolved != expTargetRva) {
                    std::printf("[FAIL] Test 62: %s resolved vft RVA 0x%X != 0x%X\n", name, resolved, expTargetRva);
                    return false;
                }
                return true;
            };
            EXPECT(checkLea(tas::addr::kRvaAnimMotionCtorVftLea, tas::addr::kAnimMotionCtorVftLeaBytes,
                            tas::addr::kRvaAnimationMotionVft, "nAnimation::Motion::ctor"),
                   "Test 62: Motion::ctor vft LEA check failed");
            EXPECT(checkLea(tas::addr::kRvaAnimLayerCtorVftLea, tas::addr::kAnimLayerCtorVftLeaBytes,
                            tas::addr::kRvaCpAnimationLayerVft, "cpAnimationLayer::ctor"),
                   "Test 62: cpAnimationLayer::ctor vft LEA check failed");
            std::fclose(fp);
        } else {
            EXPECT(false, "Test 62(1): Failed opening MHW_TEXT_BIN file '%s'", textBinEnv.c_str());
        }
    }

    // 2. Build mock `uPlayer` -> `cpAnimationLayer` with 6 MotionLayers x (4 Active + 4 Old) slots
    constexpr std::uintptr_t kFakeExeBase = 0x140000000ULL;
    std::vector<std::uint8_t> fakePlayer(0x1000U, 0U);
    std::vector<std::uint8_t> fakeAnimLayer(0xE300U, 0U);
    const auto plPtr    = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto layerPtr = reinterpret_cast<std::uintptr_t>(fakeAnimLayer.data());

    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlAnimLayer) = layerPtr;
    *reinterpret_cast<std::uintptr_t*>(layerPtr) = kFakeExeBase + tas::addr::kRvaCpAnimationLayerVft;

    for (std::uint32_t li = 0U; li < tas::addr::kAnimLayerCount; ++li) {
        const std::uintptr_t ml = layerPtr + tas::addr::kOffAnimLayerArrayBase +
                                  static_cast<std::size_t>(li) * tas::addr::kAnimLayerStride;
        *reinterpret_cast<std::uintptr_t*>(ml) = kFakeExeBase + tas::addr::kRvaMotionLayerVft;
        const std::size_t setBases[2] = {
            tas::addr::kOffMotionLayerActSlots,
            tas::addr::kOffMotionLayerOldSlots
        };
        for (std::uint32_t siSet = 0U; siSet < 2U; ++siSet) {
            for (std::uint32_t s = 0U; s < tas::addr::kAnimSlotCount; ++s) {
                const std::uintptr_t slot = ml + setBases[siSet] +
                                            static_cast<std::size_t>(s) * tas::addr::kAnimSlotStride;
                *reinterpret_cast<std::uintptr_t*>(slot) = kFakeExeBase + tas::addr::kRvaAnimationMotionVft;
                *reinterpret_cast<std::int16_t*>(slot + tas::addr::kOffAnimSlotMotId)     = -1;
                *reinterpret_cast<float*>(slot + tas::addr::kOffAnimSlotOverFrame)        = 0.0f;
                *reinterpret_cast<float*>(slot + tas::addr::kOffAnimSlotPrevStep)         = 1.0f;
            }
        }
    }

    // Active slot (L0 act0): playing motId=0x12 with non-zero pre-F0 overFrame=0.25f and live state
    const std::uintptr_t l0Act0 = layerPtr + tas::addr::kOffAnimLayerArrayBase + tas::addr::kOffMotionLayerActSlots;
    *reinterpret_cast<std::int16_t*>(l0Act0 + tas::addr::kOffAnimSlotMotId)     = 0x0012;
    *reinterpret_cast<float*>(l0Act0 + tas::addr::kOffAnimSlotOverFrame)        = 0.25f;
    *reinterpret_cast<float*>(l0Act0 + tas::addr::kOffAnimSlotPrevStep)         = 0.6666667f;
    *reinterpret_cast<float*>(l0Act0 + tas::addr::kOffAnimSlotFrame)            = 7.5f;
    reinterpret_cast<float*>(l0Act0 + tas::addr::kOffAnimSlotPosDelta)[0]       = 1.25f;

    // Dormant leaked slot (L0 old0): motId=-1, overFrame = 2 * (60/90) = 1.3333334f (exact F43 bug state!)
    const std::uintptr_t l0Old0 = layerPtr + tas::addr::kOffAnimLayerArrayBase + tas::addr::kOffMotionLayerOldSlots;
    *reinterpret_cast<std::int16_t*>(l0Old0 + tas::addr::kOffAnimSlotMotId)     = -1;
    *reinterpret_cast<float*>(l0Old0 + tas::addr::kOffAnimSlotOverFrame)        = 1.3333334f;
    *reinterpret_cast<float*>(l0Old0 + tas::addr::kOffAnimSlotPrevStep)         = 0.6666667f;
    reinterpret_cast<float*>(l0Old0 + tas::addr::kOffAnimSlotRotDelta)[0]       = 0.1f;
    reinterpret_cast<float*>(l0Old0 + tas::addr::kOffAnimSlotRotDelta)[3]       = 0.9f;
    reinterpret_cast<float*>(l0Old0 + tas::addr::kOffAnimSlotPosDelta)[0]       = 5.0f;
    *reinterpret_cast<float*>(l0Old0 + tas::addr::kOffAnimSlotEvalFrame)        = 9.0f;
    *reinterpret_cast<float*>(l0Old0 + tas::addr::kOffAnimSlotNextFrame)        = 10.0f;

    // Second dormant leaked slot (L3 old2)
    const std::uintptr_t l3Old2 = layerPtr + tas::addr::kOffAnimLayerArrayBase +
                                  3U * tas::addr::kAnimLayerStride + tas::addr::kOffMotionLayerOldSlots +
                                  2U * tas::addr::kAnimSlotStride;
    *reinterpret_cast<float*>(l3Old2 + tas::addr::kOffAnimSlotOverFrame)        = 0.6666667f;

    // Bad vtable guard check (L5 old3): must NOT be modified
    const std::uintptr_t l5Old3 = layerPtr + tas::addr::kOffAnimLayerArrayBase +
                                  5U * tas::addr::kAnimLayerStride + tas::addr::kOffMotionLayerOldSlots +
                                  3U * tas::addr::kAnimSlotStride;
    *reinterpret_cast<std::uintptr_t*>(l5Old3)                                  = kFakeExeBase + 0x1234U;
    *reinterpret_cast<float*>(l5Old3 + tas::addr::kOffAnimSlotOverFrame)        = 9.0f;

    std::uint32_t nzOver = 0U, actNzOver = 0U;
    float maxOver = 0.0f;
    const std::uint32_t resetCnt = tas::TasEngine::ResetPlayerInactiveAnimSlotsForTest(
        kFakeExeBase, plPtr, &nzOver, &actNzOver, &maxOver);

    EXPECT(resetCnt == 46U && nzOver == 2U && actNzOver == 1U && std::fabs(maxOver - 1.3333334f) < 1e-5f,
           "Test 62: unexpected reset stats (resetCnt=%u nzOver=%u actNzOver=%u maxOver=%.6f)",
           resetCnt, nzOver, actNzOver, static_cast<double>(maxOver));

    // Verify L0 old0 restored to clean Motion::ctor state
    EXPECT(*reinterpret_cast<const float*>(l0Old0 + tas::addr::kOffAnimSlotOverFrame) == 0.0f &&
           *reinterpret_cast<const float*>(l0Old0 + tas::addr::kOffAnimSlotPrevStep) == 1.0f &&
           reinterpret_cast<const float*>(l0Old0 + tas::addr::kOffAnimSlotRotDelta)[0] == 0.0f &&
           reinterpret_cast<const float*>(l0Old0 + tas::addr::kOffAnimSlotRotDelta)[3] == 1.0f &&
           reinterpret_cast<const float*>(l0Old0 + tas::addr::kOffAnimSlotPosDelta)[0] == 0.0f &&
           *reinterpret_cast<const float*>(l0Old0 + tas::addr::kOffAnimSlotEvalFrame) == 0.0f &&
           *reinterpret_cast<const float*>(l0Old0 + tas::addr::kOffAnimSlotNextFrame) == 0.0f,
           "Test 62: L0 old0 not cleanly reset to Motion::ctor state");

    // Verify L0 act0 had overFrame cleared while live fields stayed untouched
    EXPECT(*reinterpret_cast<const float*>(l0Act0 + tas::addr::kOffAnimSlotOverFrame) == 0.0f &&
           *reinterpret_cast<const std::int16_t*>(l0Act0 + tas::addr::kOffAnimSlotMotId) == 0x0012 &&
           *reinterpret_cast<const float*>(l0Act0 + tas::addr::kOffAnimSlotFrame) == 7.5f &&
           std::fabs(*reinterpret_cast<const float*>(l0Act0 + tas::addr::kOffAnimSlotPrevStep) - 0.6666667f) < 1e-6f &&
           reinterpret_cast<const float*>(l0Act0 + tas::addr::kOffAnimSlotPosDelta)[0] == 1.25f,
           "Test 62: L0 act0 active fields must remain untouched except overFrame=0");

    // Verify bad vtable slot was untouched
    EXPECT(*reinterpret_cast<const float*>(l5Old3 + tas::addr::kOffAnimSlotOverFrame) == 9.0f,
           "Test 62: bad vtable guard failed — slot was mutated!");

    // 3. Verify `FormatAnimDiagDiff` reports zero diffs on equal & exact hex diff on `oldSlot[0].overFrame`
    tas::TasAnimDiag a{}, b{};
    a.hasDiag = 0x7U;
    a.actSlot[0].motId = 0x16;
    a.oldSlot[0].motId = -1;
    a.oldSlot[0].overFrame = 0.0f;
    b = a;

    char buf[2048]{};
    const std::uint32_t d0 = tas::FormatAnimDiagDiff(a, b, buf, sizeof(buf));
    EXPECT(d0 == 0U && std::strstr(buf, "DIFFS=[NONE]") != nullptr,
           "Test 62: FormatAnimDiagDiff equal failed: d=%u buf=%s", d0, buf);

    b.oldSlot[0].overFrame = 1.3333334f; // 0x3FAAAAAB
    const std::uint32_t d1 = tas::FormatAnimDiagDiff(a, b, buf, sizeof(buf));
    EXPECT(d1 == 1U &&
           std::strstr(buf, "DIFFS=[old0]") != nullptr &&
           std::strstr(buf, "*old0=") != nullptr &&
           std::strstr(buf, "0x3FAAAAAB") != nullptr,
           "Test 62: FormatAnimDiagDiff old0 diff failed: d=%u buf=%s", d1, buf);

    std::printf("[PASS] Test 62: Frame-0 cpAnimationLayer inactive-slot/overFrame reset (triple vft guard + text_1523.bin) & TasAnimDiag diff verified!\n");
    return true;
}
