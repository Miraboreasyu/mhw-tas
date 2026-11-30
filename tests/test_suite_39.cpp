// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 39
// ============================================================================
#include "test_t52_helpers.h"

// ============================================================================
//  Test 58: Stage P2-B — Opt-In VFX MoveLines (Line 19 & Line 34) Split-Pass MT
//           - Default OFF (`ff_mt_vfx_lines = 0`), Takeover-only gating (Observe-only stays serial)
//           - Strict whitelist: `uMhEffect` / `uBindMhEffect` (`+0x88==0`, `+0x5E0==0`, `+0x5E2!=0`)
//             vs serial `uEpv` / non-null `+0x88` / active decal / uninit decal
//           - Transient `sMhUnit+0x30 = 1` + SEH unwind restore (`+0xCC -> 1`, `+0x30 -> 0`, scope -> 0)
//           - `VfxUnitMoveTrampoline` TLS exemption (`src 1..6` + `depth > 0` + `MoveL19`/`MoveL34`)
//             vs tripwire on `depth == 0` or `src == 7 (StdRandomDevice)`
//           - `prof_last.txt` emission (`vfxLines=`, `vfxExempt=`, `MoveL19=`, `MoveL34=`, `l19Split`, `l34Split`)
//             and `mhw_tas.ini` persistence across `Shutdown()` + re-`Init()`
// ============================================================================
struct Test58State {
    std::uintptr_t               fakeMain                  = 0U;
    std::uintptr_t               fakeUnit                  = 0U;
    std::uint32_t                engineMode                = kMhwRngModeObserveOnly;
    std::thread::id              mainThreadId              = {};
    std::uint32_t                origMoveLineCalls         = 0U;
    std::uint32_t                lastOrigMoveLine          = 0xFFFFFFFFU;
    std::uint32_t                execJobCalls              = 0U;
    std::uint32_t                obsExecCC                 = 0U;
    std::uint32_t                obsExecD0                 = 0U;
    std::uint8_t                 obsExecUseLock            = 0U;
    std::uint32_t                obsExecMask               = 0U;
    std::uint32_t                obsExecCount              = 0U;
    bool                         obsUsedTrampoline         = false;
    bool                         throwInExecJob            = false;
    bool                         fireOutsideTrampolineRng  = false;
    std::uint8_t                 fireWorkerRngSrc          = 0U;
    bool                         workerDepthOk             = true;
    bool                         serialDepthOk             = true;
    std::vector<std::uintptr_t>  workerMovedUnits;
    std::vector<std::uintptr_t>  serialMovedUnits;
    std::vector<std::uint32_t>   serialObsCC;
    std::vector<std::uint8_t>    serialObsUseLock;
};
Test58State g_t58{};

std::uint32_t __fastcall Mock_GetEngineMode58() {
    return g_t58.engineMode;
}

void __fastcall Mock_SetEngineMode58(std::uint32_t mode) {
    g_t58.engineMode = mode;
}

void __fastcall Observe_OrigMoveLine_58(std::uintptr_t, std::uint32_t lineIdx) {
    ++g_t58.origMoveLineCalls;
    g_t58.lastOrigMoveLine = lineIdx;
}

void __fastcall Mock_UnitGenericMove_58(std::uintptr_t unit) {
    if (std::this_thread::get_id() == g_t58.mainThreadId) {
        g_t58.serialDepthOk &= (tas::TasEngine::GetVfxUnitMoveDepthForTest() == 0U);
        g_t58.serialMovedUnits.push_back(unit);
        if (g_t58.fakeMain) {
            g_t58.serialObsCC.push_back(
                *reinterpret_cast<const std::uint32_t*>(g_t58.fakeMain + tas::addr::kOffMainThreadNum));
        }
        if (g_t58.fakeUnit) {
            g_t58.serialObsUseLock.push_back(
                *reinterpret_cast<const std::uint8_t*>(g_t58.fakeUnit + tas::addr::kOffUnitUseLock));
        }
    } else {
        g_t58.workerDepthOk &= (tas::TasEngine::GetVfxUnitMoveDepthForTest() == 1U);
        g_t58.workerMovedUnits.push_back(unit);
        if (g_t58.fireWorkerRngSrc != 0U && g_t58.workerMovedUnits.size() == 1U) {
            MhwRngDrawContext ctx{};
            ctx.structSize    = sizeof(MhwRngDrawContext);
            ctx.callSiteRva   = 0x01FAF777U;
            ctx.origReturnRva = 0x01FAF777U;
            ctx.sourceKind    = g_t58.fireWorkerRngSrc;
            tas::TasEngine::Instance().SimulateGlobalRngObserverForTest(&ctx);
        }
    }
}

void __fastcall Mock_ExecuteJob_58(std::uintptr_t sMain,
                                   std::uint32_t flags,
                                   void* jobsVoid,
                                   std::uint32_t count,
                                   std::uintptr_t arg5) {
    ++g_t58.execJobCalls;
    g_t58.obsExecCC      = *reinterpret_cast<const std::uint32_t*>(sMain + tas::addr::kOffMainThreadNum);
    g_t58.obsExecD0      = *reinterpret_cast<const std::uint32_t*>(sMain + tas::addr::kOffMainRequestThreadNum);
    g_t58.obsExecUseLock = g_t58.fakeUnit
        ? *reinterpret_cast<const std::uint8_t*>(g_t58.fakeUnit + tas::addr::kOffUnitUseLock)
        : 0U;
    g_t58.obsExecMask    = tas::TasEngine::Instance().GetFfMtActiveScopeMaskForTest();
    g_t58.obsExecCount   = (flags == 0U && arg5 == 0U) ? count : 0U;
    g_t58.obsUsedTrampoline = false;

    if (g_t58.throwInExecJob) {
        throw 0x5858;
    }
    if (g_t58.fireOutsideTrampolineRng) {
        std::thread worker([]() {
            MhwRngDrawContext ctx{};
            ctx.structSize    = sizeof(MhwRngDrawContext);
            ctx.callSiteRva   = 0x01FAF888U;
            ctx.origReturnRva = 0x01FAF888U;
            ctx.sourceKind    = kMhwRngSrcMtNrandGlobal;
            tas::TasEngine::Instance().SimulateGlobalRngObserverForTest(&ctx);
        });
        worker.join();
        return;
    }

    const auto* jobs = reinterpret_cast<const tas::UnitJobItem*>(jobsVoid);
    bool allTrampoline = (count > 0U);
    for (std::uint32_t i = 0U; i < count; ++i) {
        if (jobs[i].fn == 0U ||
            jobs[i].fn == reinterpret_cast<std::uintptr_t>(&Mock_UnitGenericMove_58) ||
            jobs[i].flags != 0U) {
            allTrampoline = false;
        }
    }
    g_t58.obsUsedTrampoline = allTrampoline;

    std::thread worker([jobs, count]() {
        for (std::uint32_t i = 0U; i < count; ++i) {
            const auto fn = reinterpret_cast<tas::TasEngine::UnitGenericMoveFn>(jobs[i].fn);
            fn(jobs[i].arg0);
        }
    });
    worker.join();
}

bool Test_StageP2B_OptInVfxMoveLines_L19_L34() {
    // 1. Pure unit tests: VFX purity predicate, TLS exemption predicate, FfMtController state
    {
        tas::VfxUnitPurityInput vp{};
        vp.kind         = tas::VfxUnitKind::MhEffect;
        vp.compListHead = 0U;
        vp.decalActive  = 0U;
        vp.decalInited  = 1U;
        EXPECT(tas::IsVfxUnitPureForMt(vp), "Test 58(1): clean uMhEffect must be pure");
        { auto x = vp; x.kind = tas::VfxUnitKind::BindMhEffect; EXPECT(tas::IsVfxUnitPureForMt(x), "Test 58(1): clean uBindMhEffect must be pure"); }
        { auto x = vp; x.kind = tas::VfxUnitKind::Other; EXPECT(!tas::IsVfxUnitPureForMt(x), "Test 58(1): Other (uEpv) must reject"); }
        { auto x = vp; x.compListHead = 0x5000U; EXPECT(!tas::IsVfxUnitPureForMt(x), "Test 58(1): non-null +0x88 must reject"); }
        { auto x = vp; x.decalActive = 1U; EXPECT(!tas::IsVfxUnitPureForMt(x), "Test 58(1): decalActive (+0x5E0!=0) must reject"); }
        { auto x = vp; x.decalInited = 0U; EXPECT(!tas::IsVfxUnitPureForMt(x), "Test 58(1): decalInited (+0x5E2==0) must reject"); }

        const std::uint32_t b19 = tas::FfMtScopeBit(tas::kFfMtScopeMoveLine19);
        const std::uint32_t b34 = tas::FfMtScopeBit(tas::kFfMtScopeMoveLine34);
        for (std::uint8_t src = 1U; src <= 6U; ++src) {
            EXPECT(tas::IsFfMtExemptVfxMoveLineRng(src, b19, 1U), "Test 58(1): src %u in MoveL19 w/ depth=1 must be exempt", src);
            EXPECT(tas::IsFfMtExemptVfxMoveLineRng(src, b34, 1U), "Test 58(1): src %u in MoveL34 w/ depth=1 must be exempt", src);
        }
        EXPECT(!tas::IsFfMtExemptVfxMoveLineRng(0U, b19, 1U), "Test 58(1): src 0 (Unknown) must NOT be exempt");
        EXPECT(!tas::IsFfMtExemptVfxMoveLineRng(7U, b19, 1U), "Test 58(1): src 7 (StdRandomDevice) must NOT be exempt");
        EXPECT(!tas::IsFfMtExemptVfxMoveLineRng(1U, b19, 0U), "Test 58(1): depth==0 must NOT be exempt");
        EXPECT(!tas::IsFfMtExemptVfxMoveLineRng(1U, tas::FfMtScopeBit(tas::kFfMtScopeMoveLine15), 1U),
               "Test 58(1): wrong scope (MoveL15) must NOT be exempt");
        EXPECT(!tas::IsFfMtExemptVfxMoveLineRng(1U, tas::FfMtScopeBit(tas::kFfMtScopeRenderMove), 1U),
               "Test 58(1): wrong scope (RenderMove) must NOT be exempt");
        EXPECT(!tas::IsFfMtExemptVfxMoveLineRng(1U, b19 | tas::FfMtScopeBit(tas::kFfMtScopeRenderMove), 1U),
               "Test 58(1): composite scope mask must NOT be exempt");

        tas::FfMtController ctrl;
        EXPECT(ctrl.VfxLinesEnabled(), "Test 58(1): FfMtController vfxLines must default ON");
        ctrl.SetVfxLinesEnabled(false);
        EXPECT(!ctrl.VfxLinesEnabled(), "Test 58(1): FfMtController vfxLines must toggle OFF");
        ctrl.SetVfxLinesEnabled(true);
        ctrl.NoteExemptVfxHit();
        ctrl.NoteLine19SplitUnits(18U, 4U);
        ctrl.NoteLine34SplitUnits(17U, 3U);
        const tas::FfMtStatusSnapshot snap = ctrl.Snapshot();
        EXPECT(snap.vfxLinesEnabled && !snap.tripwireTripped &&
               snap.exemptVfxHits == 1ULL &&
               snap.l19MtUnits == 18ULL && snap.l19SerialUnits == 4ULL &&
               snap.l34MtUnits == 17ULL && snap.l34SerialUnits == 3ULL,
               "Test 58(1): FfMtController VFX counters/snapshot mismatch");
    }

    // 2. Live 21-hook TasEngine test
    {
        g_t58 = Test58State{};
        g_t58.mainThreadId = std::this_thread::get_id();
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
        EXPECT(fakeExe != nullptr, "Test 58(2): VirtualAlloc reserve failed");
        struct FreeExe58 { std::uint8_t* p; ~FreeExe58() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } fe58{ fakeExe };

        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
        const auto exeEnd  = exeBase + kFakeExeSize;
        auto commitPage = [](std::uintptr_t va, DWORD prot) -> bool {
            return ::VirtualAlloc(reinterpret_cast<void*>(va & ~0xFFFULL), 4096U, MEM_COMMIT, prot) != nullptr;
        };

        EXPECT(commitPage(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask, PAGE_EXECUTE_READWRITE), "Test 58(2): commit P1");
        std::memcpy(reinterpret_cast<void*>(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask),
                    tas::addr::kPatchP1OrigBytes, 16U);
        EXPECT(commitPage(exeBase + tas::addr::kRvaSMhMainPtr, PAGE_READWRITE), "Test 58(2): commit sMhMain ptr");
        EXPECT(commitPage(exeBase + tas::addr::kRvaSMhUnitPtr, PAGE_READWRITE), "Test 58(2): commit sMhUnit ptr");
        EXPECT(commitPage(exeBase + tas::addr::kRvaSMhRenderPtr, PAGE_READWRITE), "Test 58(2): commit sMhRender ptr");
        EXPECT(commitPage(exeBase + tas::addr::kRvaMhEffectVft, PAGE_READWRITE), "Test 58(2): commit uMhEffect vft");
        EXPECT(commitPage(exeBase + tas::addr::kRvaBindMhEffectVft, PAGE_READWRITE), "Test 58(2): commit uBindMhEffect vft");
        EXPECT(commitPage(exeBase + tas::addr::kRvaEpvVft, PAGE_READWRITE), "Test 58(2): commit uEpv vft");

        struct SynthStub58 { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
        const SynthStub58 kStubs58[tas::addr::kHookCount] = {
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
            EXPECT(commitPage(site, PAGE_EXECUTE_READWRITE), "Test 58(2): commit hook %zu", i);
            std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
            auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
            if (i == tas::addr::kHookUnitMoveLine) {
                const std::uint64_t cb = reinterpret_cast<std::uint64_t>(&Observe_OrigMoveLine_58);
                std::uint8_t code[17] = {
                    0x41, 0x5C, 0x5F, 0x5E, 0x5D,
                    0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,
                    0xFF, 0xE0
                };
                std::memcpy(code + 7U, &cb, 8U);
                std::memcpy(tail, code, sizeof(code));
            } else {
                std::memcpy(tail, kStubs58[i].epilogue, kStubs58[i].epilogueLen);
            }
        }

        std::vector<std::uint8_t> fakeMain(0xA0000U, 0U);
        std::vector<std::uint8_t> fakeUnit(0x5000U, 0U);
        std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
        alignas(16) std::uint64_t fakeEventBoxes[32]{};

        g_t58.fakeMain = reinterpret_cast<std::uintptr_t>(fakeMain.data());
        g_t58.fakeUnit = reinterpret_cast<std::uintptr_t>(fakeUnit.data());
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)   = g_t58.fakeMain;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhUnitPtr)   = g_t58.fakeUnit;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr) = reinterpret_cast<std::uintptr_t>(fakeRender.data());

        for (std::uint32_t i = 1U; i <= 11U; ++i) {
            const std::uintptr_t slotBase = static_cast<std::uintptr_t>(i) * tas::addr::kMainWorkerSlotStride;
            *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerSlotBase)    = 0x400U + i * 4U;
            *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerThreadIdOff)  = 8000U + i;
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

        const std::uintptr_t mhEffectVft     = exeBase + tas::addr::kRvaMhEffectVft;
        const std::uintptr_t bindMhEffectVft = exeBase + tas::addr::kRvaBindMhEffectVft;
        const std::uintptr_t epvVft          = exeBase + tas::addr::kRvaEpvVft;

        // Build Line 19 (22 units: 18 pure = 10 uMhEffect + 8 uBindMhEffect; 4 serial = comp!=0, decalActive=1, decalInited=0, uEpv)
        std::vector<std::vector<std::uint8_t>> l19Units(22U, std::vector<std::uint8_t>(0x680U, 0U));
        std::vector<std::uintptr_t> expectedPure19;
        std::vector<std::uintptr_t> expectedSerial19;
        auto unit19Ptr = [&](std::size_t idx) -> std::uintptr_t {
            return reinterpret_cast<std::uintptr_t>(l19Units[idx].data());
        };
        for (std::size_t idx = 0U; idx < l19Units.size(); ++idx) {
            std::uint8_t* u = l19Units[idx].data();
            *reinterpret_cast<std::uint32_t*>(u + tas::addr::kOffUnitState) = tas::addr::kUnitStateActive;
            if (idx + 1U < l19Units.size()) {
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitNext) = unit19Ptr(idx + 1U);
            }
            if (idx < 10U) {
                *reinterpret_cast<std::uintptr_t*>(u) = mhEffectVft;
                u[tas::addr::kOffMhEffectDecalInited] = 1U;
                expectedPure19.push_back(unit19Ptr(idx));
            } else if (idx == 10U) {
                // Serial #0: uMhEffect with non-null +0x88 component list
                *reinterpret_cast<std::uintptr_t*>(u) = mhEffectVft;
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitCompListHead) = 0x55550000ULL;
                u[tas::addr::kOffMhEffectDecalInited] = 1U;
                expectedSerial19.push_back(unit19Ptr(idx));
            } else if (idx >= 11U && idx <= 18U) {
                *reinterpret_cast<std::uintptr_t*>(u) = bindMhEffectVft;
                u[tas::addr::kOffMhEffectDecalInited] = 1U;
                expectedPure19.push_back(unit19Ptr(idx));
            } else if (idx == 19U) {
                // Serial #1: uMhEffect with decalActive (+0x5E0) == 1
                *reinterpret_cast<std::uintptr_t*>(u) = mhEffectVft;
                u[tas::addr::kOffMhEffectDecalActive] = 1U;
                u[tas::addr::kOffMhEffectDecalInited] = 1U;
                expectedSerial19.push_back(unit19Ptr(idx));
            } else if (idx == 20U) {
                // Serial #2: uBindMhEffect with decalInited (+0x5E2) == 0
                *reinterpret_cast<std::uintptr_t*>(u) = bindMhEffectVft;
                u[tas::addr::kOffMhEffectDecalInited] = 0U;
                expectedSerial19.push_back(unit19Ptr(idx));
            } else {
                // Serial #3: uEpv MUST stay strictly serial!
                *reinterpret_cast<std::uintptr_t*>(u) = epvVft;
                u[tas::addr::kOffMhEffectDecalInited] = 1U;
                expectedSerial19.push_back(unit19Ptr(idx));
            }
        }

        // Build Line 34 (20 units: 17 pure uMhEffect + 3 serial uEpv)
        std::vector<std::vector<std::uint8_t>> l34Units(20U, std::vector<std::uint8_t>(0x680U, 0U));
        std::vector<std::uintptr_t> expectedPure34;
        std::vector<std::uintptr_t> expectedSerial34;
        auto unit34Ptr = [&](std::size_t idx) -> std::uintptr_t {
            return reinterpret_cast<std::uintptr_t>(l34Units[idx].data());
        };
        for (std::size_t idx = 0U; idx < l34Units.size(); ++idx) {
            std::uint8_t* u = l34Units[idx].data();
            *reinterpret_cast<std::uint32_t*>(u + tas::addr::kOffUnitState) = tas::addr::kUnitStateActive;
            if (idx + 1U < l34Units.size()) {
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitNext) = unit34Ptr(idx + 1U);
            }
            if (idx == 3U || idx == 11U || idx == 19U) {
                *reinterpret_cast<std::uintptr_t*>(u) = epvVft;
                u[tas::addr::kOffMhEffectDecalInited] = 1U;
                expectedSerial34.push_back(unit34Ptr(idx));
            } else {
                *reinterpret_cast<std::uintptr_t*>(u) = mhEffectVft;
                u[tas::addr::kOffMhEffectDecalInited] = 1U;
                expectedPure34.push_back(unit34Ptr(idx));
            }
        }

        fakeUnit[tas::addr::kOffUnitUseLock] = 0U;
        *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + tas::addr::kOffUnitMoveLineCount) = 40U;
        const std::uintptr_t l19Off = 19U * tas::addr::kUnitMoveLineStride;
        *reinterpret_cast<std::uintptr_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineHead)      = unit19Ptr(0U);
        *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineFlags)      = 1U;
        *reinterpret_cast<std::uint16_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineUnitCount)  = 22U;
        *reinterpret_cast<float*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineSpeedScale)         = 1.0f;

        const std::uintptr_t l34Off = 34U * tas::addr::kUnitMoveLineStride;
        *reinterpret_cast<std::uintptr_t*>(fakeUnit.data() + l34Off + tas::addr::kOffUnitMoveLineHead)      = unit34Ptr(0U);
        *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + l34Off + tas::addr::kOffUnitMoveLineFlags)      = 1U;
        *reinterpret_cast<std::uint16_t*>(fakeUnit.data() + l34Off + tas::addr::kOffUnitMoveLineUnitCount)  = 20U;
        *reinterpret_cast<float*>(fakeUnit.data() + l34Off + tas::addr::kOffUnitMoveLineSpeedScale)         = 1.0f;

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
        host.SetEngineMode            = &Mock_SetEngineMode58;
        host.GetEngineMode            = &Mock_GetEngineMode58;
        host.RegisterGlobalObserver   = &Mock_RegisterGlobalObserver52;
        host.UnregisterGlobalObserver = &Mock_UnregisterGlobalObserver52;

        EXPECT(eng.Init(&host, 58U), "Test 58(2): TasEngine::Init failed");
        EXPECT(eng.GetFfMtVfxLinesEnabled(), "Test 58(2): ff_mt_vfx_lines must default ON");
        eng.SetUnitMoveLineTargetsForTest(&Mock_ExecuteJob_58, &Mock_UnitGenericMove_58);

        const auto callMain     = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaMainUpdateTiming);
        const auto callMoveLine = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uint32_t)>(exeBase + tas::addr::kRvaUnitMoveLine);

        // Record 20 frames -> Play -> Turbo FF (Tier 1a/1b ON)
        callMain(g_t58.fakeMain);
        EXPECT(eng.StartRecord("t58_tape", false), "Test 58(2): StartRecord failed");
        for (int f = 0; f < 20; ++f) callMain(g_t58.fakeMain);
        EXPECT(eng.Stop(), "Test 58(2): Stop failed");
        callMain(g_t58.fakeMain);

        EXPECT(eng.StartPlay("t58_tape", false), "Test 58(2): StartPlay failed");
        callMain(g_t58.fakeMain);
        EXPECT(eng.SetFfMode(tas::TasFfMode::RenderSkip, 500U), "Test 58(2): SetFfMode");
        EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 58(2): SetFastForward");
        callMain(g_t58.fakeMain);
        EXPECT(eng.IsFfMtActive(), "Test 58(2): FF-MT must be active");

        // (a) Explicit OFF: even under TAKEOVER, Line 19 & Line 34 MUST stay 100% serial!
        EXPECT(eng.SetFfMtVfxLinesEnabled(false), "Test 58(2a): SetFfMtVfxLinesEnabled(false) failed");
        EXPECT(!eng.GetFfMtVfxLinesEnabled(), "Test 58(2a): getter must reflect OFF");
        g_t58.engineMode = kMhwRngModeTakeover;
        callMoveLine(g_t58.fakeUnit, 19U);
        callMoveLine(g_t58.fakeUnit, 34U);
        EXPECT(g_t58.execJobCalls == 0U && g_t58.origMoveLineCalls == 2U,
               "Test 58(2a): disabled ff_mt_vfx_lines must keep L19/L34 serial");

        // (b) Enabled, but Observe-only mode -> MUST STILL stay 100% serial!
        EXPECT(eng.SetFfMtVfxLinesEnabled(true), "Test 58(2b): SetFfMtVfxLinesEnabled(true) failed");
        EXPECT(eng.GetFfMtVfxLinesEnabled(), "Test 58(2b): getter must reflect ON");
        g_t58.engineMode = kMhwRngModeObserveOnly;
        callMoveLine(g_t58.fakeUnit, 19U);
        callMoveLine(g_t58.fakeUnit, 34U);
        EXPECT(g_t58.execJobCalls == 0U && g_t58.origMoveLineCalls == 4U,
               "Test 58(2b): Observe-only must NEVER run VFX MT on L19/L34");

        // (c) TAKEOVER active: Line 19 split-pass MT + transient sMhUnit+0x30=1 + TLS exemption!
        g_t58.engineMode        = kMhwRngModeTakeover;
        g_t58.fireWorkerRngSrc  = kMhwRngSrcMtNrandGlobal;
        g_t58.workerDepthOk     = true;
        g_t58.serialDepthOk     = true;
        g_t58.workerMovedUnits.clear();
        g_t58.serialMovedUnits.clear();
        g_t58.serialObsCC.clear();
        g_t58.serialObsUseLock.clear();
        callMoveLine(g_t58.fakeUnit, 19U);
        EXPECT(g_t58.execJobCalls == 1U && g_t58.obsExecCC == 8U && g_t58.obsExecD0 == 1U &&
               g_t58.obsExecUseLock == 1U && g_t58.obsUsedTrampoline &&
               g_t58.obsExecMask == tas::FfMtScopeBit(tas::kFfMtScopeMoveLine19) &&
               g_t58.obsExecCount == 18U && g_t58.workerDepthOk && g_t58.serialDepthOk &&
               g_t58.workerMovedUnits == expectedPure19 &&
               g_t58.serialMovedUnits == expectedSerial19 &&
               g_t58.serialObsCC.size() == 4U && g_t58.serialObsUseLock.size() == 4U,
               "Test 58(2c): L19 VFX split-pass MT mismatch (calls=%u cc=%u lock=%u tramp=%d mask=0x%X cnt=%u)",
               g_t58.execJobCalls, g_t58.obsExecCC, static_cast<unsigned>(g_t58.obsExecUseLock),
               g_t58.obsUsedTrampoline ? 1 : 0, g_t58.obsExecMask, g_t58.obsExecCount);
        for (std::size_t i = 0U; i < g_t58.serialObsCC.size(); ++i) {
            EXPECT(g_t58.serialObsCC[i] == 1U && g_t58.serialObsUseLock[i] == 0U,
                   "Test 58(2c): L19 serial tail[%zu] must observe +0xCC=1 and +0x30=0", i);
        }
        EXPECT(*reinterpret_cast<const std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum) == 1U &&
               fakeUnit[tas::addr::kOffUnitUseLock] == 0U &&
               eng.GetFfMtActiveScopeMaskForTest() == 0U &&
               tas::TasEngine::GetVfxUnitMoveDepthForTest() == 0U,
               "Test 58(2c): L19 post-scope restore failed");
        {
            const tas::FfMtStatusSnapshot snap = eng.GetFfMtStatusSnapshot();
            EXPECT(!snap.tripwireTripped && snap.exemptVfxHits == 1ULL &&
                   snap.scopeEntries[tas::kFfMtScopeMoveLine19] == 1ULL &&
                   snap.l19MtUnits == 18ULL && snap.l19SerialUnits == 4ULL,
                   "Test 58(2c): L19 snapshot/exemptVfxHits mismatch (trip=%d ex=%llu mt=%llu ser=%llu)",
                   snap.tripwireTripped ? 1 : 0, static_cast<unsigned long long>(snap.exemptVfxHits),
                   static_cast<unsigned long long>(snap.l19MtUnits), static_cast<unsigned long long>(snap.l19SerialUnits));
        }

        // Line 34 split-pass MT + TLS exemption for src 2 (MtNrandPrivate)
        g_t58.fireWorkerRngSrc = kMhwRngSrcMtNrandPrivate;
        g_t58.workerMovedUnits.clear();
        g_t58.serialMovedUnits.clear();
        g_t58.serialObsCC.clear();
        g_t58.serialObsUseLock.clear();
        callMoveLine(g_t58.fakeUnit, 34U);
        EXPECT(g_t58.execJobCalls == 2U && g_t58.obsExecCC == 8U && g_t58.obsExecUseLock == 1U &&
               g_t58.obsExecMask == tas::FfMtScopeBit(tas::kFfMtScopeMoveLine34) &&
               g_t58.obsExecCount == 17U && g_t58.workerDepthOk && g_t58.serialDepthOk &&
               g_t58.workerMovedUnits == expectedPure34 &&
               g_t58.serialMovedUnits == expectedSerial34 &&
               fakeUnit[tas::addr::kOffUnitUseLock] == 0U,
               "Test 58(2c): L34 VFX split-pass MT mismatch");
        {
            const tas::FfMtStatusSnapshot snap = eng.GetFfMtStatusSnapshot();
            EXPECT(!snap.tripwireTripped && snap.exemptVfxHits == 2ULL &&
                   snap.scopeEntries[tas::kFfMtScopeMoveLine34] == 1ULL &&
                   snap.l34MtUnits == 17ULL && snap.l34SerialUnits == 3ULL,
                   "Test 58(2c): L34 snapshot/exemptVfxHits mismatch");
        }
        g_t58.fireWorkerRngSrc = 0U;

#if TAS_DEV_TOOLS
        // (d) Verify prof_last.txt emits vfxLines=on, vfxExempt=2, MoveL19=1, MoveL34=1, l19Split, l34Split
        {
            std::string dumpPath, dumpBrief;
            EXPECT(eng.ProfDump(&dumpPath, &dumpBrief), "Test 58(2d): ProfDump failed");
            std::FILE* pf = nullptr;
            EXPECT(::fopen_s(&pf, dumpPath.c_str(), "rb") == 0 && pf != nullptr, "Test 58(2d): open prof_last.txt");
            std::string profTxt;
            if (pf) {
                char tmp[1024];
                std::size_t nr = 0U;
                while ((nr = std::fread(tmp, 1U, sizeof(tmp), pf)) > 0U) profTxt.append(tmp, nr);
                std::fclose(pf);
            }
            EXPECT(profTxt.find("vfxLines=on") != std::string::npos &&
                   profTxt.find("vfxExempt=2") != std::string::npos &&
                   profTxt.find(",MoveL19=1,MoveL34=1]") != std::string::npos &&
                   profTxt.find("l19Split[mt=18,ser=4] l34Split[mt=17,ser=3]") != std::string::npos,
                   "Test 58(2d): prof_last.txt missing Stage P2-B VFX diagnostics!\n%s", profTxt.c_str());
            ::DeleteFileA(dumpPath.c_str());
        }
#endif

        // (e) SEH __finally unwind inside Line 34 executeJob MUST restore BOTH +0xCC=1 AND sMhUnit+0x30=0 + clear MoveL34!
        g_t58.throwInExecJob = true;
        bool caught58 = false;
        try { callMoveLine(g_t58.fakeUnit, 34U); } catch (int c) { caught58 = (c == 0x5858); }
        g_t58.throwInExecJob = false;
        EXPECT(caught58 && g_t58.obsExecUseLock == 1U &&
               *reinterpret_cast<const std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum) == 1U &&
               fakeUnit[tas::addr::kOffUnitUseLock] == 0U &&
               eng.GetFfMtActiveScopeMaskForTest() == 0U,
               "Test 58(2e): L34 SEH __finally failed to restore +0xCC=1, sMhUnit+0x30=0, or scope bit");

        // (f1) Foreign-thread RNG OUTSIDE VfxUnitMoveTrampoline (depth==0) in MoveL19 MUST TRIP with scope=0x200(MoveL19)!
        g_t58.fireOutsideTrampolineRng = true;
        callMoveLine(g_t58.fakeUnit, 19U);
        g_t58.fireOutsideTrampolineRng = false;
        {
            const tas::FfMtStatusSnapshot snap = eng.GetFfMtStatusSnapshot();
            EXPECT(snap.tripwireTripped && snap.tripwireRva == 0x01FAF888U &&
                   snap.tripDiag.valid && snap.tripDiag.scopeMask == tas::FfMtScopeBit(tas::kFfMtScopeMoveLine19),
                   "Test 58(2f1): depth==0 foreign-thread RNG inside MoveL19 must trip with scope=0x200");
        }
        const std::uint32_t origAfterTrip1 = g_t58.origMoveLineCalls;
        callMoveLine(g_t58.fakeUnit, 19U);
        EXPECT(g_t58.origMoveLineCalls == origAfterTrip1 + 1U,
               "Test 58(2f1): MoveL19 must fall back to serial immediately after tripwire");

        // (g) Verify mhw_tas.ini persistence of ff_mt_vfx_lines=1 across Shutdown() + re-Init(),
        //     AND verify src=7 (StdRandomDevice) INSIDE VfxUnitMoveTrampoline on MoveL34 MUST TRIP with scope=0x400(MoveL34)!
        eng.SetUnitMoveLineTargetsForTest(nullptr, nullptr);
        eng.Shutdown();

        EXPECT(eng.Init(&host, 58U), "Test 58(2g): re-Init #1 failed");
        EXPECT(eng.GetFfMtVfxLinesEnabled(), "Test 58(2g): ff_mt_vfx_lines=1 must persist across Shutdown + Init");
        eng.SetUnitMoveLineTargetsForTest(&Mock_ExecuteJob_58, &Mock_UnitGenericMove_58);
        EXPECT(eng.StartPlay("t58_tape", false), "Test 58(2g): StartPlay after re-Init failed");
        callMain(g_t58.fakeMain);
        EXPECT(eng.SetFfMode(tas::TasFfMode::RenderSkip, 500U), "Test 58(2g): SetFfMode");
        EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 58(2g): SetFastForward");
        callMain(g_t58.fakeMain);
        EXPECT(eng.IsFfMtActive(), "Test 58(2g): FF-MT active after re-Init");

        g_t58.engineMode       = kMhwRngModeTakeover;
        g_t58.fireWorkerRngSrc = kMhwRngSrcStdRandomDevice; // src 7 MUST NEVER be exempt!
        g_t58.workerMovedUnits.clear();
        g_t58.serialMovedUnits.clear();
        callMoveLine(g_t58.fakeUnit, 34U);
        g_t58.fireWorkerRngSrc = 0U;
        {
            const tas::FfMtStatusSnapshot snap = eng.GetFfMtStatusSnapshot();
            EXPECT(snap.tripwireTripped && snap.tripwireRva == 0x01FAF777U &&
                   snap.tripDiag.valid && snap.tripDiag.scopeMask == tas::FfMtScopeBit(tas::kFfMtScopeMoveLine34) &&
                   snap.exemptVfxHits == 0ULL,
                   "Test 58(2f2): src=7 (StdRandomDevice) inside VfxUnitMoveTrampoline must TRIP with scope=0x400(MoveL34)!");
        }

        // Persist ff_mt_vfx_lines=0 and verify clean reload OFF
        EXPECT(eng.SetFfMtVfxLinesEnabled(false), "Test 58(2g): SetFfMtVfxLinesEnabled(false)");
        eng.SetUnitMoveLineTargetsForTest(nullptr, nullptr);
        eng.Shutdown();
        EXPECT(eng.Init(&host, 58U), "Test 58(2g): re-Init #2 failed");
        EXPECT(!eng.GetFfMtVfxLinesEnabled(), "Test 58(2g): ff_mt_vfx_lines=0 must persist across Shutdown + Init");
        eng.Shutdown();

        ::DeleteFileA(iniPath.c_str());
        ::DeleteFileA((tasDir + "\\t58_tape.mtas").c_str());
        ::DeleteFileA((tasDir + "\\t58_tape.fp.bin").c_str());
    }

    std::printf("[PASS] Test 58: Stage P2-B opt-in VFX MoveLines (L19/L34) split-pass MT, Takeover gate, sMhUnit+0x30 SEH lock, TLS exemption & tripwire verified!\n");
    return true;
}
