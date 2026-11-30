// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 40
// ============================================================================
#include "test_t52_helpers.h"

// ============================================================================
//  Test 59: Phase-3 Wave 1B — Hook #20 Main-Thread Queue-Drain Before Split-Pass
//           (Queue 1 mAddQueue, Queue 2 mSetupSerialQueue, Queue 3 2-frame
//            mKillQueue + CS unlink + dtor + head re-read + state!=8 serial tail)
//           & Line 15 Pure Component Whitelist (cpWwiseTimeline +
//            cpConstraintLightController)
// ============================================================================
struct Test59State {
    std::uintptr_t               fakeMain          = 0U;
    std::uintptr_t               fakeUnit          = 0U;
    std::uint32_t                engineMode        = kMhwRngModeTakeover;
    std::uint32_t                origMoveLineCalls = 0U;
    std::uint32_t                execJobBatchCalls = 0U;
    std::uint32_t                execJobQueueCalls = 0U;
    std::uint32_t                obsBatchCC        = 0U;
    std::uint32_t                obsBatchMask      = 0U;
    std::uint32_t                obsBatchCount     = 0U;
    std::uint32_t                obsQueueDrainCC   = 0U;
    std::vector<std::uintptr_t>  mtMovedUnits;
    std::vector<std::uintptr_t>  serialMovedUnits;
    std::vector<std::uintptr_t>  q1SetupUnits;
    std::vector<std::uintptr_t>  q2SetupUnits;
    std::vector<std::uintptr_t>  onKillUnits;
    std::vector<std::uintptr_t>  removeLateUnits;
    std::vector<std::uintptr_t>  removeLateArrs;
    std::vector<std::uintptr_t>  dtorUnits;
    std::vector<std::uint32_t>   dtorFlags;
    std::uint32_t                growCalls         = 0U;
    std::uintptr_t               growBufStorage[64]{};
    // Optional re-entrant append test during onKillFn:
    std::uintptr_t               reentrantKillArr  = 0U;
    std::uintptr_t               reentrantKillUnit = 0U;
};
Test59State g_t59{};

std::uint32_t __cdecl Mock_GetEngineMode59() { return g_t59.engineMode; }
void __cdecl Mock_SetEngineMode59(std::uint32_t mode) {
    g_t59.engineMode = mode;
}

void __fastcall Observe_OrigMoveLine_59(std::uintptr_t, std::uint32_t) {
    ++g_t59.origMoveLineCalls;
}

void __fastcall Mock_UnitGenericMove_59(std::uintptr_t unit) {
    if (tas::TasEngine::Instance().GetFfMtActiveScopeMaskForTest() != 0U) {
        g_t59.mtMovedUnits.push_back(unit);
    } else {
        g_t59.serialMovedUnits.push_back(unit);
    }
}

void __fastcall Mock_UnitGenericSetup_59(std::uintptr_t unit) {
    g_t59.q2SetupUnits.push_back(unit);
}

void __fastcall Mock_ExecuteJob_59(std::uintptr_t sMain,
                                   std::uint32_t,
                                   void* jobs,
                                   std::uint32_t count,
                                   std::uintptr_t) {
    const std::uint32_t curCC = *reinterpret_cast<const std::uint32_t*>(sMain + tas::addr::kOffMainThreadNum);
    if (jobs == nullptr && count == 0U) {
        // Queue 1 ST drain path (matches sMain::executeJob @ 0x14225E860 -> 0x14225EA0A -> 0x14225EAE9)
        ++g_t59.execJobQueueCalls;
        g_t59.obsQueueDrainCC = curCC;
        auto* pCnt = reinterpret_cast<std::uint32_t*>(sMain + tas::addr::kOffMainQueuedJobCount);
        const std::uint32_t qCnt = *pCnt;
        const auto* qItems = reinterpret_cast<const tas::UnitJobItem*>(sMain + tas::addr::kOffMainQueuedJobBase);
        for (std::uint32_t i = 0U; i < qCnt; ++i) {
            g_t59.q1SetupUnits.push_back(qItems[i].arg0);
        }
        *pCnt = 0U;
        return;
    }
    ++g_t59.execJobBatchCalls;
    g_t59.obsBatchCC    = curCC;
    g_t59.obsBatchMask  = tas::TasEngine::Instance().GetFfMtActiveScopeMaskForTest();
    g_t59.obsBatchCount = count;
    const auto* arr = reinterpret_cast<const tas::UnitJobItem*>(jobs);
    for (std::uint32_t i = 0U; i < count; ++i) {
        using JobFn = void(__fastcall*)(std::uintptr_t);
        reinterpret_cast<JobFn>(arr[i].fn)(arr[i].arg0);
    }
}

void __fastcall Mock_UnitOnKill_59(std::uintptr_t, std::uintptr_t unit) {
    g_t59.onKillUnits.push_back(unit);
    // Exercise dynamic re-entrant append to mKillQueue (verifies loop re-reads count & data each iteration!)
    if (g_t59.reentrantKillArr != 0U && g_t59.reentrantKillUnit != 0U) {
        const std::uintptr_t arr = g_t59.reentrantKillArr;
        const std::uintptr_t addU = g_t59.reentrantKillUnit;
        g_t59.reentrantKillArr  = 0U;
        g_t59.reentrantKillUnit = 0U;
        auto* pCnt  = reinterpret_cast<std::uint32_t*>(arr + tas::addr::kOffMtArrayCount);
        auto* pData = *reinterpret_cast<std::uintptr_t**>(arr + tas::addr::kOffMtArrayData);
        pData[*pCnt] = addU;
        ++(*pCnt);
    }
}

void __fastcall Mock_MtArrayRemovePtr_59(std::uintptr_t mtArray, std::uintptr_t ptr) {
    g_t59.removeLateArrs.push_back(mtArray);
    g_t59.removeLateUnits.push_back(ptr);
}

void __fastcall Mock_MtArrayGrowPtr_59(std::uintptr_t mtArray, std::uint32_t newCap) {
    ++g_t59.growCalls;
    *reinterpret_cast<std::uint32_t*>(mtArray + tas::addr::kOffMtArrayCap)   = newCap;
    *reinterpret_cast<std::uintptr_t*>(mtArray + tas::addr::kOffMtArrayData) =
        reinterpret_cast<std::uintptr_t>(g_t59.growBufStorage);
}

void __fastcall Mock_UnitDeletingDtor_59(std::uintptr_t unit, std::uint32_t flags) {
    g_t59.dtorUnits.push_back(unit);
    g_t59.dtorFlags.push_back(flags);
}

struct FakeDti59 { std::uintptr_t pad0; const char* name; };
FakeDti59 g_t59DtiWwise{ 0U, "cpWwiseTimeline" };
FakeDti59 g_t59DtiLight{ 0U, "cpConstraintLightController" };
FakeDti59 g_t59DtiGm{ 0U, "uGimmickModel" };
FakeDti59 g_t59DtiSt{ 0U, "uGimmickSpeedTree" };
std::uintptr_t __fastcall Mock_GetDtiWwise_59(std::uintptr_t) { return reinterpret_cast<std::uintptr_t>(&g_t59DtiWwise); }
std::uintptr_t __fastcall Mock_GetDtiLight_59(std::uintptr_t) { return reinterpret_cast<std::uintptr_t>(&g_t59DtiLight); }
std::uintptr_t __fastcall Mock_GetDtiGm_59(std::uintptr_t)    { return reinterpret_cast<std::uintptr_t>(&g_t59DtiGm); }
std::uintptr_t __fastcall Mock_GetDtiSt_59(std::uintptr_t)    { return reinterpret_cast<std::uintptr_t>(&g_t59DtiSt); }

bool Test_Phase3_Wave1B_QueueDrainAndLine15CompWhitelist() {
    g_t59 = Test59State{};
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
    EXPECT(fakeExe != nullptr, "Test 59: VirtualAlloc reserve failed");
    if (!fakeExe) return false;
    struct FreeExe59 { std::uint8_t* p; ~FreeExe59() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } fe59{ fakeExe };

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeExeSize;
    auto commitPage = [](std::uintptr_t va, DWORD prot) -> bool {
        return ::VirtualAlloc(reinterpret_cast<void*>(va & ~0xFFFULL), 8192U, MEM_COMMIT, prot) != nullptr;
    };

    EXPECT(commitPage(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask, PAGE_EXECUTE_READWRITE), "Test 59: commit P1");
    std::memcpy(reinterpret_cast<void*>(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask),
                tas::addr::kPatchP1OrigBytes, 16U);
    EXPECT(commitPage(exeBase + tas::addr::kRvaSMhMainPtr, PAGE_READWRITE), "Test 59: commit sMhMain ptr");
    EXPECT(commitPage(exeBase + tas::addr::kRvaSMhUnitPtr, PAGE_READWRITE), "Test 59: commit sMhUnit ptr");
    EXPECT(commitPage(exeBase + tas::addr::kRvaSMhRenderPtr, PAGE_READWRITE), "Test 59: commit sMhRender ptr");
    EXPECT(commitPage(exeBase + tas::addr::kRvaSWwiseListenerPtr, PAGE_READWRITE), "Test 59: commit sWwiseListener ptr");
    EXPECT(commitPage(exeBase + tas::addr::kRvaMainMtActiveFlag, PAGE_READWRITE), "Test 59: commit MainMtActiveFlag");
    EXPECT(commitPage(exeBase + tas::addr::kRvaGimmickModelVft, PAGE_READWRITE), "Test 59: commit uGimmickModel vft");
    EXPECT(commitPage(exeBase + tas::addr::kRvaGimmickSpeedTreeVft, PAGE_READWRITE), "Test 59: commit uGimmickSpeedTree vft");
    EXPECT(commitPage(exeBase + tas::addr::kRvaCompWwiseTimelineVft, PAGE_READWRITE), "Test 59: commit cpWwiseTimeline vft");
    EXPECT(commitPage(exeBase + tas::addr::kRvaCompConstraintLightCtrlVft, PAGE_READWRITE), "Test 59: commit cpConstraintLightCtrl vft");
    EXPECT(commitPage(exeBase + tas::addr::kRvaMhEffectVft, PAGE_READWRITE), "Test 59: commit uMhEffect vft");

    // Wire mock vtables: getDti (slot 4 @ +0x20) for census + deleting dtor (slot 0 @ +0x00) for uMhEffect Queue 3!
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaGimmickModelVft + tas::addr::kOffUnitVftGetDti) =
        reinterpret_cast<std::uintptr_t>(&Mock_GetDtiGm_59);
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaGimmickSpeedTreeVft + tas::addr::kOffUnitVftGetDti) =
        reinterpret_cast<std::uintptr_t>(&Mock_GetDtiSt_59);
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaCompWwiseTimelineVft + tas::addr::kOffUnitVftGetDti) =
        reinterpret_cast<std::uintptr_t>(&Mock_GetDtiWwise_59);
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaCompConstraintLightCtrlVft + tas::addr::kOffUnitVftGetDti) =
        reinterpret_cast<std::uintptr_t>(&Mock_GetDtiLight_59);
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaMhEffectVft + 0x00U) =
        reinterpret_cast<std::uintptr_t>(&Mock_UnitDeletingDtor_59);

    struct SynthStub59 { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
    const SynthStub59 kStubs59[tas::addr::kHookCount] = {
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
        { 8U, { 0x48, 0x83, 0xC4, 0x68, 0x41, 0x5D, 0x5E, 0xC3 } }, { 3U, { 0xB0, 0x01, 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(commitPage(site, PAGE_EXECUTE_READWRITE), "Test 59: commit hook %zu", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
        if (i == tas::addr::kHookUnitMoveLine) {
            const std::uint64_t cb = reinterpret_cast<std::uint64_t>(&Observe_OrigMoveLine_59);
            std::uint8_t code[17] = {
                0x41, 0x5C, 0x5F, 0x5E, 0x5D,
                0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,
                0xFF, 0xE0
            };
            std::memcpy(code + 7U, &cb, 8U);
            std::memcpy(tail, code, sizeof(code));
        } else {
            std::memcpy(tail, kStubs59[i].epilogue, kStubs59[i].epilogueLen);
        }
    }

    std::vector<std::uint8_t> fakeMain(0xA0000U, 0U);
    std::vector<std::uint8_t> fakeUnit(0x3E0000U, 0U); // Full size covering +0x3DD870/+0x3DDD70 cached job counts!
    std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
    std::vector<std::uint8_t> fakeListener(0x400U, 0U);
    alignas(16) std::uint64_t fakeEventBoxes[32]{};

    // Initialize real CRITICAL_SECTION at fakeUnit + kOffUnitCs so Queue 3 lock path runs live!
    auto* unitCs = reinterpret_cast<CRITICAL_SECTION*>(fakeUnit.data() + tas::addr::kOffUnitCs);
    ::InitializeCriticalSection(unitCs);
    struct CsGuard59 { CRITICAL_SECTION* cs; ~CsGuard59() { if (cs) ::DeleteCriticalSection(cs); } } csGuard{ unitCs };

    g_t59.fakeMain = reinterpret_cast<std::uintptr_t>(fakeMain.data());
    g_t59.fakeUnit = reinterpret_cast<std::uintptr_t>(fakeUnit.data());
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)        = g_t59.fakeMain;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhUnitPtr)        = g_t59.fakeUnit;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)      = reinterpret_cast<std::uintptr_t>(fakeRender.data());
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSWwiseListenerPtr) = reinterpret_cast<std::uintptr_t>(fakeListener.data());
    *reinterpret_cast<std::uint8_t*>(exeBase + tas::addr::kRvaMainMtActiveFlag)    = 0U;

    // Listener camera position at (100, 200, 300)
    *reinterpret_cast<float*>(fakeListener.data() + tas::addr::kOffWwiseListenerPos + 0U) = 100.0f;
    *reinterpret_cast<float*>(fakeListener.data() + tas::addr::kOffWwiseListenerPos + 4U) = 200.0f;
    *reinterpret_cast<float*>(fakeListener.data() + tas::addr::kOffWwiseListenerPos + 8U) = 300.0f;

    for (std::uint32_t i = 1U; i <= 11U; ++i) {
        const std::uintptr_t slotBase = static_cast<std::uintptr_t>(i) * tas::addr::kMainWorkerSlotStride;
        *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerSlotBase)    = 0x500U + i * 4U;
        *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerThreadIdOff)  = 9000U + i;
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
    *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + tas::addr::kOffUnitMoveLineCount)    = 40U;
    *reinterpret_cast<std::uint64_t*>(fakeUnit.data() + tas::addr::kOffUnitActiveMask)       = 0x0FULL;

    // ---- PART A: Line 15 cpWwiseTimeline + cpConstraintLightController Whitelist (24 units: 18 pure + 6 dirty) ----
    const std::uintptr_t gmVft    = exeBase + tas::addr::kRvaGimmickModelVft;
    const std::uintptr_t stVft    = exeBase + tas::addr::kRvaGimmickSpeedTreeVft;
    const std::uintptr_t wwVft    = exeBase + tas::addr::kRvaCompWwiseTimelineVft;
    const std::uintptr_t clVft    = exeBase + tas::addr::kRvaCompConstraintLightCtrlVft;
    const std::uintptr_t effVft   = exeBase + tas::addr::kRvaMhEffectVft;

    auto initDefaultGm59 = [&](std::uint8_t* u) {
        const auto a = reinterpret_cast<std::uintptr_t>(u);
        *reinterpret_cast<std::uintptr_t*>(u)                                       = gmVft;
        *reinterpret_cast<std::uint32_t*>(u + tas::addr::kOffUnitState)             = tas::addr::kUnitStateActive;
        *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffMhModelPreCbTarget)   = a;
        *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffMhModelPreCbFn0)      = exeBase + tas::addr::kRvaMhModelDefaultPreCbFn;
        *reinterpret_cast<std::uint64_t*>(u + tas::addr::kOffMhModelPreCbCount)     = 1ULL;
        *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffMhModelPostCbTarget)  = a;
        *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffMhModelPostCbFn0)     = exeBase + tas::addr::kRvaMhModelDefaultPostCbFn;
        *reinterpret_cast<std::uint64_t*>(u + tas::addr::kOffMhModelPostCbCount)    = 1ULL;
        *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffMhModelTailCbTarget)  = a;
        *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffMhModelTailCbFn0)     = exeBase + tas::addr::kRvaMhModelDefaultTailCbFn;
        *reinterpret_cast<std::uint64_t*>(u + tas::addr::kOffMhModelTailCbCount)    = 1ULL;
    };

    std::vector<std::vector<std::uint8_t>> l15Units(24U, std::vector<std::uint8_t>(0xA00U, 0U));
    std::vector<std::vector<std::uint8_t>> l15Comps(24U, std::vector<std::uint8_t>(0x100U, 0U));
    std::vector<std::uintptr_t> expPure15, expSer15;
    auto u15 = [&](std::size_t i) -> std::uintptr_t { return reinterpret_cast<std::uintptr_t>(l15Units[i].data()); };
    auto c15 = [&](std::size_t i) -> std::uintptr_t { return reinterpret_cast<std::uintptr_t>(l15Comps[i].data()); };

    for (std::size_t i = 0U; i < l15Units.size(); ++i) {
        std::uint8_t* u = l15Units[i].data();
        std::uint8_t* c = l15Comps[i].data();
        if (i + 1U < l15Units.size()) {
            *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitNext) = u15(i + 1U);
        }
        initDefaultGm59(u);
        *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitCompListHead) = c15(i);

        if (i < 4U) {
            // Pure #1: cpWwiseTimeline uninitialized (+0xA0 == 0)
            *reinterpret_cast<std::uintptr_t*>(c) = wwVft;
            c[tas::addr::kOffWwiseTimelineActiveFlag] = 1U;
            c[tas::addr::kOffWwiseTimelineInitFlag]   = 0U;
            *reinterpret_cast<std::uint32_t*>(c + tas::addr::kOffWwiseTimelineGroupCount) = 3U;
            expPure15.push_back(u15(i));
        } else if (i < 8U) {
            // Pure #2: cpWwiseTimeline inactive (!(byte[+0x5C] & 1))
            *reinterpret_cast<std::uintptr_t*>(c) = wwVft;
            c[tas::addr::kOffWwiseTimelineActiveFlag] = 0U;
            c[tas::addr::kOffWwiseTimelineInitFlag]   = 1U;
            *reinterpret_cast<std::uint32_t*>(c + tas::addr::kOffWwiseTimelineGroupCount) = 2U;
            expPure15.push_back(u15(i));
        } else if (i < 11U) {
            // Pure #3: cpWwiseTimeline zero timeline groups (+0x80 == 0)
            *reinterpret_cast<std::uintptr_t*>(c) = wwVft;
            c[tas::addr::kOffWwiseTimelineActiveFlag] = 1U;
            c[tas::addr::kOffWwiseTimelineInitFlag]   = 1U;
            *reinterpret_cast<std::uint32_t*>(c + tas::addr::kOffWwiseTimelineGroupCount) = 0U;
            expPure15.push_back(u15(i));
        } else if (i < 15U) {
            // Pure #4: cpWwiseTimeline already distance-culled (+0x8C=1, owner=u, dist=1500 > cullDist=1000)
            *reinterpret_cast<std::uintptr_t*>(c) = wwVft;
            c[tas::addr::kOffWwiseTimelineActiveFlag] = 1U;
            c[tas::addr::kOffWwiseTimelineInitFlag]   = 1U;
            c[tas::addr::kOffWwiseTimelineCulledFlag] = 1U;
            *reinterpret_cast<std::uintptr_t*>(c + tas::addr::kOffWwiseTimelineOwner)     = u15(i);
            *reinterpret_cast<std::uint32_t*>(c + tas::addr::kOffWwiseTimelineGroupCount) = 4U;
            *reinterpret_cast<float*>(c + tas::addr::kOffWwiseTimelineCullDist)           = 1000.0f;
            *reinterpret_cast<float*>(u + tas::addr::kOffModelWorldPos + 0U)              = 1600.0f; // dx=1500 -> distSq=2.25e6 > 1e6
            *reinterpret_cast<float*>(u + tas::addr::kOffModelWorldPos + 4U)              = 200.0f;
            *reinterpret_cast<float*>(u + tas::addr::kOffModelWorldPos + 8U)              = 300.0f;
            expPure15.push_back(u15(i));
        } else if (i < 18U) {
            // Pure #5: cpConstraintLightController with null mParamRes (+0x90 == 0), both GM & SpeedTree!
            if (i == 17U) {
                *reinterpret_cast<std::uintptr_t*>(u) = stVft;
            }
            *reinterpret_cast<std::uintptr_t*>(c) = clVft;
            *reinterpret_cast<std::uintptr_t*>(c + tas::addr::kOffConstraintLightParamRes) = 0U;
            expPure15.push_back(u15(i));
        } else if (i == 18U) {
            // Reject #1: cpWwiseTimeline active in-range (dist=500 <= cullDist=1000)
            *reinterpret_cast<std::uintptr_t*>(c) = wwVft;
            c[tas::addr::kOffWwiseTimelineActiveFlag] = 1U;
            c[tas::addr::kOffWwiseTimelineInitFlag]   = 1U;
            c[tas::addr::kOffWwiseTimelineCulledFlag] = 1U;
            *reinterpret_cast<std::uintptr_t*>(c + tas::addr::kOffWwiseTimelineOwner)     = u15(i);
            *reinterpret_cast<std::uint32_t*>(c + tas::addr::kOffWwiseTimelineGroupCount) = 2U;
            *reinterpret_cast<float*>(c + tas::addr::kOffWwiseTimelineCullDist)           = 1000.0f;
            *reinterpret_cast<float*>(u + tas::addr::kOffModelWorldPos + 0U)              = 600.0f; // dx=500 -> 2.5e5 <= 1e6
            *reinterpret_cast<float*>(u + tas::addr::kOffModelWorldPos + 4U)              = 200.0f;
            *reinterpret_cast<float*>(u + tas::addr::kOffModelWorldPos + 8U)              = 300.0f;
            expSer15.push_back(u15(i));
        } else if (i == 19U) {
            // Reject #2: cpWwiseTimeline first-cull transition (+0x8C == 0 EVEN THOUGH far away -> must call 0x14130B740 serially!)
            *reinterpret_cast<std::uintptr_t*>(c) = wwVft;
            c[tas::addr::kOffWwiseTimelineActiveFlag] = 1U;
            c[tas::addr::kOffWwiseTimelineInitFlag]   = 1U;
            c[tas::addr::kOffWwiseTimelineCulledFlag] = 0U;
            *reinterpret_cast<std::uintptr_t*>(c + tas::addr::kOffWwiseTimelineOwner)     = u15(i);
            *reinterpret_cast<std::uint32_t*>(c + tas::addr::kOffWwiseTimelineGroupCount) = 2U;
            *reinterpret_cast<float*>(c + tas::addr::kOffWwiseTimelineCullDist)           = 1000.0f;
            *reinterpret_cast<float*>(u + tas::addr::kOffModelWorldPos + 0U)              = 9000.0f;
            expSer15.push_back(u15(i));
        } else if (i == 20U) {
            // Reject #3: cpWwiseTimeline cullDist <= 0 (disables distance culling)
            *reinterpret_cast<std::uintptr_t*>(c) = wwVft;
            c[tas::addr::kOffWwiseTimelineActiveFlag] = 1U;
            c[tas::addr::kOffWwiseTimelineInitFlag]   = 1U;
            c[tas::addr::kOffWwiseTimelineCulledFlag] = 1U;
            *reinterpret_cast<std::uintptr_t*>(c + tas::addr::kOffWwiseTimelineOwner)     = u15(i);
            *reinterpret_cast<std::uint32_t*>(c + tas::addr::kOffWwiseTimelineGroupCount) = 2U;
            *reinterpret_cast<float*>(c + tas::addr::kOffWwiseTimelineCullDist)           = 0.0f;
            *reinterpret_cast<float*>(u + tas::addr::kOffModelWorldPos + 0U)              = 9000.0f;
            expSer15.push_back(u15(i));
        } else if (i == 21U) {
            // Reject #4: cpWwiseTimeline owner != unit
            *reinterpret_cast<std::uintptr_t*>(c) = wwVft;
            c[tas::addr::kOffWwiseTimelineActiveFlag] = 1U;
            c[tas::addr::kOffWwiseTimelineInitFlag]   = 1U;
            c[tas::addr::kOffWwiseTimelineCulledFlag] = 1U;
            *reinterpret_cast<std::uintptr_t*>(c + tas::addr::kOffWwiseTimelineOwner)     = u15(0U);
            *reinterpret_cast<std::uint32_t*>(c + tas::addr::kOffWwiseTimelineGroupCount) = 2U;
            *reinterpret_cast<float*>(c + tas::addr::kOffWwiseTimelineCullDist)           = 1000.0f;
            expSer15.push_back(u15(i));
        } else if (i == 22U) {
            // Reject #5: cpWwiseTimeline owner customMode (+0x561) != 0
            u[tas::addr::kOffMhModelCustomModeFlag] = 1U;
            *reinterpret_cast<std::uintptr_t*>(c) = wwVft;
            c[tas::addr::kOffWwiseTimelineActiveFlag] = 1U;
            c[tas::addr::kOffWwiseTimelineInitFlag]   = 1U;
            c[tas::addr::kOffWwiseTimelineCulledFlag] = 1U;
            *reinterpret_cast<std::uintptr_t*>(c + tas::addr::kOffWwiseTimelineOwner)     = u15(i);
            *reinterpret_cast<std::uint32_t*>(c + tas::addr::kOffWwiseTimelineGroupCount) = 2U;
            *reinterpret_cast<float*>(c + tas::addr::kOffWwiseTimelineCullDist)           = 1000.0f;
            *reinterpret_cast<float*>(u + tas::addr::kOffModelWorldPos + 0U)              = 9000.0f;
            expSer15.push_back(u15(i));
        } else {
            // Reject #6: cpConstraintLightController non-null mParamRes (+0x90 != 0)
            *reinterpret_cast<std::uintptr_t*>(c) = clVft;
            *reinterpret_cast<std::uintptr_t*>(c + tas::addr::kOffConstraintLightParamRes) = 0x12345678ULL;
            expSer15.push_back(u15(i));
        }
    }

    const std::uintptr_t l15Off = 15U * tas::addr::kUnitMoveLineStride;
    *reinterpret_cast<std::uintptr_t*>(fakeUnit.data() + l15Off + tas::addr::kOffUnitMoveLineHead)     = u15(0U);
    *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + l15Off + tas::addr::kOffUnitMoveLineFlags)     = 1U;
    *reinterpret_cast<std::uint16_t*>(fakeUnit.data() + l15Off + tas::addr::kOffUnitMoveLineUnitCount) = 24U;
    *reinterpret_cast<float*>(fakeUnit.data() + l15Off + tas::addr::kOffUnitMoveLineSpeedScale)        = 1.0f;

    // Verify [D] census reflects exact 18/24 pure eligibility and tags rejected active ones with [dirty]!
    {
        tas::prof::MoveLineCensusSnapshot cs{};
        EXPECT(tas::TasEngine::CaptureMoveLineCensusForTest(exeBase, exeEnd, cs), "Test 59(A): census failed");
        const auto* c15Line = cs.FindLine(15U);
        EXPECT(c15Line != nullptr && c15Line->walkedUnits == 24U && c15Line->line15PureEligible == 18U,
               "Test 59(A): L15 census pureEligible mismatch (got %u, exp 18)",
               c15Line ? c15Line->line15PureEligible : 0U);
        bool sawWwiseDirty = false, sawLightDirty = false;
        for (std::uint32_t r = 0U; r < c15Line->rejectedCompUsed; ++r) {
            if (std::strcmp(c15Line->rejectedComps[r].name, "cpWwiseTimeline[dirty]") == 0) sawWwiseDirty = true;
            if (std::strcmp(c15Line->rejectedComps[r].name, "cpConstraintLightController[dirty]") == 0) sawLightDirty = true;
        }
        EXPECT(sawWwiseDirty && sawLightDirty,
               "Test 59(A): census rejectedComp must include cpWwiseTimeline[dirty] and cpConstraintLightController[dirty]");
    }

    // ---- Initialize TasEngine & arm Playing + Turbo FF + VFX Lines ON ----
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
    host.SetEngineMode            = &Mock_SetEngineMode59;
    host.GetEngineMode            = &Mock_GetEngineMode59;
    host.RegisterGlobalObserver   = &Mock_RegisterGlobalObserver52;
    host.UnregisterGlobalObserver = &Mock_UnregisterGlobalObserver52;

    EXPECT(eng.Init(&host, 59U), "Test 59: TasEngine::Init failed");
    eng.SetUnitMoveLineTargetsForTest(&Mock_ExecuteJob_59, &Mock_UnitGenericMove_59);
    eng.SetUnitMoveLineQueueTargetsForTest(&Mock_UnitGenericSetup_59,
                                           &Mock_UnitOnKill_59,
                                           &Mock_MtArrayRemovePtr_59,
                                           &Mock_MtArrayGrowPtr_59);

    const auto callMain     = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callMoveLine = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uint32_t)>(exeBase + tas::addr::kRvaUnitMoveLine);

    callMain(g_t59.fakeMain);
    EXPECT(eng.StartRecord("t59_tape", false), "Test 59: StartRecord failed");
    for (int f = 0; f < 20; ++f) callMain(g_t59.fakeMain);
    EXPECT(eng.Stop(), "Test 59: Stop failed");
    callMain(g_t59.fakeMain);

    EXPECT(eng.StartPlay("t59_tape", false), "Test 59: StartPlay failed");
    callMain(g_t59.fakeMain);
    EXPECT(eng.SetFfMode(tas::TasFfMode::RenderSkip, 500U), "Test 59: SetFfMode");
    EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 59: SetFastForward");
    EXPECT(eng.SetFfMtVfxLinesEnabled(true), "Test 59: SetFfMtVfxLinesEnabled(true)");
    callMain(g_t59.fakeMain);
    EXPECT(eng.IsFfMtActive(), "Test 59: FF-MT must be active");

    // Live Line 15 call: verify exact 18 MT + 6 serial split!
    callMoveLine(g_t59.fakeUnit, 15U);
    EXPECT(g_t59.execJobBatchCalls == 1U && g_t59.obsBatchCC == 8U &&
           g_t59.obsBatchMask == tas::FfMtScopeBit(tas::kFfMtScopeMoveLine15) &&
           g_t59.mtMovedUnits == expPure15 && g_t59.serialMovedUnits == expSer15,
           "Test 59(A): Live Line 15 cpWwiseTimeline + cpConstraintLightCtrl split mismatch (mt=%zu ser=%zu)",
           g_t59.mtMovedUnits.size(), g_t59.serialMovedUnits.size());

    // ---- PART B: MoveL19 Combat Queue-Drain (Queue 1/2/3 non-empty -> 100% MT firing!) ----
    // Linked list on Line 19: 20 units:
    //   [0] uKillHead (state=0x10, mask=4, flags18=2, lineIdx=19)
    //   [1] uKillExtra (state=0x10, mask=4, lineIdx=19) — appended re-entrantly to mKillQueue by onKillFn!
    //   [2..19] 18 pure uMhEffect (state=8, decalInited=1, lineIdx=19)
    std::vector<std::vector<std::uint8_t>> l19Units(20U, std::vector<std::uint8_t>(0x680U, 0U));
    auto u19 = [&](std::size_t i) -> std::uintptr_t { return reinterpret_cast<std::uintptr_t>(l19Units[i].data()); };
    for (std::size_t i = 0U; i < l19Units.size(); ++i) {
        std::uint8_t* u = l19Units[i].data();
        *reinterpret_cast<std::uintptr_t*>(u)                               = effVft;
        *reinterpret_cast<std::uint32_t*>(u + tas::addr::kOffUnitState)     = (i < 2U) ? tas::addr::kUnitStateKill1 : tas::addr::kUnitStateActive;
        *reinterpret_cast<std::uint32_t*>(u + tas::addr::kOffUnitLineIdx)   = 19U;
        *reinterpret_cast<std::uint64_t*>(u + tas::addr::kOffUnitGroupMask) = 4ULL;
        u[tas::addr::kOffMhEffectDecalInited]                               = 1U;
        if (i == 0U) u[tas::addr::kOffUnitFlags18]                          = 2U; // registered in mLateMoveArray!
        if (i + 1U < l19Units.size()) {
            *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitNext) = u19(i + 1U);
        }
        if (i > 0U) {
            *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitPrev) = u19(i - 1U);
        }
    }

    // Separate queue-only mock units for Queue 1 (add) & Queue 2 (serial setup) & deferred kill
    std::vector<std::uint8_t> uQ1Active(0x100U, 0U), uQ1Deferred(0x100U, 0U);
    std::vector<std::uint8_t> uQ2Active(0x100U, 0U), uQ2Deferred(0x100U, 0U);
    std::vector<std::uint8_t> uQ3Deferred(0x100U, 0U);
    auto setQUnit = [](std::vector<std::uint8_t>& b, std::uint32_t st, std::uint64_t mask) {
        *reinterpret_cast<std::uint32_t*>(b.data() + tas::addr::kOffUnitState)     = st;
        *reinterpret_cast<std::uint64_t*>(b.data() + tas::addr::kOffUnitGroupMask) = mask;
    };
    setQUnit(uQ1Active,   tas::addr::kUnitStateSetup, 1ULL);    // active (& ~0xF == 0)
    setQUnit(uQ1Deferred, tas::addr::kUnitStateSetup, 0x10ULL); // deferred (& ~0xF != 0)
    setQUnit(uQ2Active,   tas::addr::kUnitStateSetup, 2ULL);    // active
    setQUnit(uQ2Deferred, tas::addr::kUnitStateSetup, 0x20ULL); // deferred
    setQUnit(uQ3Deferred, tas::addr::kUnitStateKill1, 0x40ULL); // deferred

    std::uintptr_t q1Buf[8]{ reinterpret_cast<std::uintptr_t>(uQ1Active.data()), reinterpret_cast<std::uintptr_t>(uQ1Deferred.data()) };
    std::uintptr_t q2Buf[8]{ reinterpret_cast<std::uintptr_t>(uQ2Active.data()), reinterpret_cast<std::uintptr_t>(uQ2Deferred.data()) };
    std::uintptr_t q3Buf[8]{ u19(0U), reinterpret_cast<std::uintptr_t>(uQ3Deferred.data()) };

    const std::uintptr_t l19Off = 19U * tas::addr::kUnitMoveLineStride;
    auto wireArr = [&](std::size_t arrOff, std::uint32_t cnt, std::uint32_t cap, std::uintptr_t* buf) {
        std::uint8_t* a = fakeUnit.data() + l19Off + arrOff;
        *reinterpret_cast<std::uint32_t*>(a + tas::addr::kOffMtArrayCount) = cnt;
        *reinterpret_cast<std::uint32_t*>(a + tas::addr::kOffMtArrayCap)   = cap;
        *reinterpret_cast<std::uintptr_t*>(a + tas::addr::kOffMtArrayData) = reinterpret_cast<std::uintptr_t>(buf);
    };
    *reinterpret_cast<std::uintptr_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineHead)     = u19(0U);
    *reinterpret_cast<std::uintptr_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineTail)     = u19(19U);
    *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineFlags)     = 1U;
    *reinterpret_cast<std::uint16_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineUnitCount) = 20U;
    *reinterpret_cast<float*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineSpeedScale)        = 1.0f;
    // Set Queue 2 cap=0 so re-appending uQ2Deferred exercises growFn(arr, 0x20)!
    wireArr(tas::addr::kOffUnitMoveLineParSetupArr, 2U, 8U, q1Buf);
    wireArr(tas::addr::kOffUnitMoveLineSerSetupArr, 2U, 0U, q2Buf);
    wireArr(tas::addr::kOffUnitMoveLineKillArr,     2U, 8U, q3Buf);
    // Arm re-entrant append of u19(1) into mKillQueue when onKillFn runs on u19(0)!
    g_t59.reentrantKillArr  = g_t59.fakeUnit + l19Off + tas::addr::kOffUnitMoveLineKillArr;
    g_t59.reentrantKillUnit = u19(1U);
    // Pre-populate cached job counts at +0x3DD870 / +0x3DDD70 to verify -1 invalidation on Frame 2 unlink!
    *reinterpret_cast<std::int32_t*>(fakeUnit.data() + tas::addr::kOffUnitCachedMoveCnt + 19U * 4U)      = 42;
    *reinterpret_cast<std::int32_t*>(fakeUnit.data() + tas::addr::kOffUnitCachedMoveAfterCnt + 19U * 4U) = 77;

    // --- Frame 1: ALL 3 queues non-empty -> drains Q1/Q2/Q3 on main thread @ 1T, STILL fires MoveL19 MT @ 8T! ---
    g_t59.mtMovedUnits.clear();
    g_t59.serialMovedUnits.clear();
    callMoveLine(g_t59.fakeUnit, 19U);

    EXPECT(g_t59.origMoveLineCalls == 0U && g_t59.execJobQueueCalls == 1U && g_t59.obsQueueDrainCC == 1U &&
           *reinterpret_cast<const std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainQueuedJobCount) == 0U,
           "Test 59(B1): Q1 ST executeJob drain mismatch (orig=%u qCalls=%u cc=%u)",
           g_t59.origMoveLineCalls, g_t59.execJobQueueCalls, g_t59.obsQueueDrainCC);
    EXPECT(g_t59.q1SetupUnits.size() == 1U && g_t59.q1SetupUnits[0] == reinterpret_cast<std::uintptr_t>(uQ1Active.data()) &&
           *reinterpret_cast<const std::uint32_t*>(uQ1Active.data() + tas::addr::kOffUnitState) == tas::addr::kUnitStateActive &&
           *reinterpret_cast<const std::uint32_t*>(uQ1Deferred.data() + tas::addr::kOffUnitState) == tas::addr::kUnitStateSetup &&
           *reinterpret_cast<const std::uint32_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineParSetupCnt) == 1U &&
           q1Buf[0] == reinterpret_cast<std::uintptr_t>(uQ1Deferred.data()),
           "Test 59(B1): Queue 1 active/deferred handling mismatch");
    EXPECT(g_t59.q2SetupUnits.size() == 1U && g_t59.q2SetupUnits[0] == reinterpret_cast<std::uintptr_t>(uQ2Active.data()) &&
           *reinterpret_cast<const std::uint32_t*>(uQ2Active.data() + tas::addr::kOffUnitState) == tas::addr::kUnitStateActive &&
           g_t59.growCalls == 1U &&
           *reinterpret_cast<const std::uint32_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineSerSetupCnt) == 1U &&
           g_t59.growBufStorage[0] == reinterpret_cast<std::uintptr_t>(uQ2Deferred.data()),
           "Test 59(B1): Queue 2 setup/deferred/growFn handling mismatch (grow=%u)", g_t59.growCalls);
    // Queue 3 Frame 1: u19(0) 0x10->0x20 + re-entrantly appended u19(1) 0x10->0x20 + uQ3Deferred -> all 3 re-appended to mKillQueue!
    EXPECT(g_t59.onKillUnits.size() == 2U && g_t59.onKillUnits[0] == u19(0U) && g_t59.onKillUnits[1] == u19(1U) &&
           *reinterpret_cast<const std::uint32_t*>(l19Units[0].data() + tas::addr::kOffUnitState) == tas::addr::kUnitStateKill2 &&
           *reinterpret_cast<const std::uint32_t*>(l19Units[1].data() + tas::addr::kOffUnitState) == tas::addr::kUnitStateKill2 &&
           *reinterpret_cast<const std::uint32_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineKillCnt) == 3U &&
           g_t59.dtorUnits.empty(),
           "Test 59(B1): Queue 3 Frame 1 (0x10->0x20 + reentrant append) mismatch (onKill=%zu kCnt=%u)",
           g_t59.onKillUnits.size(),
           *reinterpret_cast<const std::uint32_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineKillCnt));
    // MoveL19 MUST have fired MT @ 8T for the 18 active units, while state==0x20 u19(0) & u19(1) stayed in strict-order serial tail!
    EXPECT(g_t59.execJobBatchCalls == 2U && g_t59.obsBatchCC == 8U &&
           g_t59.obsBatchMask == tas::FfMtScopeBit(tas::kFfMtScopeMoveLine19) &&
           g_t59.mtMovedUnits.size() == 18U && g_t59.mtMovedUnits[0] == u19(2U) &&
           g_t59.serialMovedUnits.size() == 2U && g_t59.serialMovedUnits[0] == u19(0U) && g_t59.serialMovedUnits[1] == u19(1U),
           "Test 59(B1): MoveL19 must fire MT @ 8T with mid-kill state=0x20 units routed to serial tail!");

    // --- Frame 2: Queue 3 now unlinks & deletes u19(0) & u19(1) under sUnit+0x08 CS, advances head -> u19(2), STILL fires MT! ---
    fakeUnit[tas::addr::kOffUnitUseLock] = 1U; // exercise real EnterCriticalSection/LeaveCriticalSection!
    g_t59.mtMovedUnits.clear();
    g_t59.serialMovedUnits.clear();
    callMoveLine(g_t59.fakeUnit, 19U);

    EXPECT(g_t59.origMoveLineCalls == 0U &&
           *reinterpret_cast<const std::uint32_t*>(l19Units[0].data() + tas::addr::kOffUnitState) == tas::addr::kUnitStateDead &&
           *reinterpret_cast<const std::uint32_t*>(l19Units[1].data() + tas::addr::kOffUnitState) == tas::addr::kUnitStateDead &&
           *reinterpret_cast<const std::uint32_t*>(l19Units[0].data() + tas::addr::kOffUnitLineIdx) == tas::addr::kUnitLineIdxUnlinked &&
           *reinterpret_cast<const std::uintptr_t*>(l19Units[0].data() + tas::addr::kOffUnitNext) == 0U &&
           *reinterpret_cast<const std::uintptr_t*>(l19Units[0].data() + tas::addr::kOffUnitPrev) == 0U &&
           *reinterpret_cast<const std::uintptr_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineHead) == u19(2U) &&
           *reinterpret_cast<const std::uintptr_t*>(l19Units[2].data() + tas::addr::kOffUnitPrev) == 0U &&
           *reinterpret_cast<const std::uint16_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineUnitCount) == 18U &&
           *reinterpret_cast<const std::int32_t*>(fakeUnit.data() + tas::addr::kOffUnitCachedMoveCnt + 19U * 4U) == -1 &&
           *reinterpret_cast<const std::int32_t*>(fakeUnit.data() + tas::addr::kOffUnitCachedMoveAfterCnt + 19U * 4U) == -1 &&
           *reinterpret_cast<const std::uint32_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineKillCnt) == 1U,
           "Test 59(B2): Queue 3 Frame 2 unlink/count/cache-invalidation/head-advance mismatch");
    EXPECT(g_t59.removeLateUnits.size() == 1U && g_t59.removeLateUnits[0] == u19(0U) &&
           g_t59.removeLateArrs[0] == g_t59.fakeUnit + l19Off + tas::addr::kOffUnitMoveLineLateArr &&
           g_t59.dtorUnits.size() == 2U && g_t59.dtorUnits[0] == u19(0U) && g_t59.dtorUnits[1] == u19(1U) &&
           g_t59.dtorFlags[0] == 1U && g_t59.dtorFlags[1] == 1U,
           "Test 59(B2): Queue 3 Frame 2 mLateMoveArray remove / deleting dtor(u,1) mismatch");
    EXPECT(g_t59.execJobBatchCalls == 3U && g_t59.obsBatchCC == 8U &&
           g_t59.mtMovedUnits.size() == 18U && g_t59.mtMovedUnits[0] == u19(2U) && g_t59.serialMovedUnits.empty(),
           "Test 59(B2): MoveL19 must fire MT @ 8T using post-drain head u19(2)!");
    fakeUnit[tas::addr::kOffUnitUseLock] = 0U;

    // --- Frame 3: Post-drain serial fallback (pureCount < minBatch) MUST NOT call orig (no double-drain!) ---
    std::vector<std::vector<std::uint8_t>> smallL19(3U, std::vector<std::uint8_t>(0x680U, 0U));
    auto su19 = [&](std::size_t i) -> std::uintptr_t { return reinterpret_cast<std::uintptr_t>(smallL19[i].data()); };
    for (std::size_t i = 0U; i < 3U; ++i) {
        std::uint8_t* u = smallL19[i].data();
        *reinterpret_cast<std::uintptr_t*>(u)                               = effVft;
        *reinterpret_cast<std::uint32_t*>(u + tas::addr::kOffUnitState)     = (i == 0U) ? tas::addr::kUnitStateKill1 : tas::addr::kUnitStateActive;
        *reinterpret_cast<std::uint32_t*>(u + tas::addr::kOffUnitLineIdx)   = 19U;
        *reinterpret_cast<std::uint64_t*>(u + tas::addr::kOffUnitGroupMask) = 4ULL;
        u[tas::addr::kOffMhEffectDecalInited]                               = 1U;
        if (i + 1U < 3U) *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitNext) = su19(i + 1U);
        if (i > 0U)      *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitPrev) = su19(i - 1U);
    }
    std::uintptr_t smallKillBuf[4]{ su19(0U) };
    *reinterpret_cast<std::uintptr_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineHead)     = su19(0U);
    *reinterpret_cast<std::uintptr_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineTail)     = su19(2U);
    *reinterpret_cast<std::uint16_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineUnitCount) = 3U;
    wireArr(tas::addr::kOffUnitMoveLineParSetupArr, 0U, 8U, q1Buf);
    wireArr(tas::addr::kOffUnitMoveLineSerSetupArr, 0U, 8U, q2Buf);
    wireArr(tas::addr::kOffUnitMoveLineKillArr,     1U, 4U, smallKillBuf);

    g_t59.mtMovedUnits.clear();
    g_t59.serialMovedUnits.clear();
    const std::size_t dtorsBeforeF3 = g_t59.dtorUnits.size();
    callMoveLine(g_t59.fakeUnit, 19U);
    EXPECT(g_t59.origMoveLineCalls == 0U && g_t59.execJobBatchCalls == 3U &&
           *reinterpret_cast<const std::uint32_t*>(smallL19[0].data() + tas::addr::kOffUnitState) == tas::addr::kUnitStateKill2 &&
           g_t59.dtorUnits.size() == dtorsBeforeF3 &&
           g_t59.mtMovedUnits.empty() && g_t59.serialMovedUnits.size() == 3U &&
           g_t59.serialMovedUnits[0] == su19(0U) && g_t59.serialMovedUnits[2] == su19(2U),
           "Test 59(B3): post-drain minBatch fallback must run serial loop directly without double-draining via orig!");

    // --- Frame 4: Post-drain head == nullptr early exit (sole remaining unit killed by Queue 3) ---
    std::vector<std::uint8_t> soleUnit(0x680U, 0U);
    const std::uintptr_t solePtr = reinterpret_cast<std::uintptr_t>(soleUnit.data());
    *reinterpret_cast<std::uintptr_t*>(soleUnit.data())                               = effVft;
    *reinterpret_cast<std::uint32_t*>(soleUnit.data() + tas::addr::kOffUnitState)     = tas::addr::kUnitStateKill2;
    *reinterpret_cast<std::uint32_t*>(soleUnit.data() + tas::addr::kOffUnitLineIdx)   = 19U;
    *reinterpret_cast<std::uint64_t*>(soleUnit.data() + tas::addr::kOffUnitGroupMask) = 4ULL;
    std::uintptr_t soleKillBuf[4]{ solePtr };
    *reinterpret_cast<std::uintptr_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineHead)     = solePtr;
    *reinterpret_cast<std::uintptr_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineTail)     = solePtr;
    *reinterpret_cast<std::uint16_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineUnitCount) = 1U;
    wireArr(tas::addr::kOffUnitMoveLineKillArr, 1U, 4U, soleKillBuf);

    g_t59.mtMovedUnits.clear();
    g_t59.serialMovedUnits.clear();
    const std::size_t dtorsBeforeF4 = g_t59.dtorUnits.size();
    callMoveLine(g_t59.fakeUnit, 19U);
    EXPECT(g_t59.origMoveLineCalls == 0U && g_t59.execJobBatchCalls == 3U &&
           *reinterpret_cast<const std::uintptr_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineHead) == 0U &&
           *reinterpret_cast<const std::uintptr_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineTail) == 0U &&
           *reinterpret_cast<const std::uint16_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineUnitCount) == 0U &&
           g_t59.dtorUnits.size() == dtorsBeforeF4 + 1U && g_t59.dtorUnits.back() == solePtr &&
           g_t59.mtMovedUnits.empty() && g_t59.serialMovedUnits.empty(),
           "Test 59(B4): post-drain head==0 must return cleanly after deleting sole unit!");

    eng.SetUnitMoveLineTargetsForTest(nullptr, nullptr);
    eng.SetUnitMoveLineQueueTargetsForTest(nullptr, nullptr, nullptr, nullptr);
    eng.Shutdown();
    ::DeleteFileA(iniPath.c_str());
    ::DeleteFileA((tasDir + "\\t59_tape.mtas").c_str());
    ::DeleteFileA((tasDir + "\\t59_tape.fp.bin").c_str());

    std::printf("[PASS] Test 59: Phase-3 Wave 1B MoveLine Queue-Drain (Q1/Q2/Q3 + 2-frame kill + CS + dtor + head re-read) & Line 15 cpWwiseTimeline + cpConstraintLightCtrl whitelist verified!\n");
    return true;
}
