// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 35
// ============================================================================
#include "test_t52_helpers.h"

// ============================================================================
//  Test 55: Stage P2-A — 32-Slot Hook Arena, Non-Preview shadowCull/shadowCull2
//           & uBaseModel::drawModel Skips (Hooks #10/#16/#17) + sMhInstancing.v50
//           Scoped-MT & Foreign-Thread RNG Tripwire (Hook #18)
// ============================================================================
struct Test55State {
    std::uintptr_t fakeExeBase        = 0U;
    std::uintptr_t fakeMain           = 0U;
    std::uintptr_t fakeUmbra          = 0U;
    std::uint32_t  shadow1Calls       = 0U;
    std::uint32_t  shadow2Calls       = 0U;
    std::uint32_t  obsShadow1Active   = 0U;
    std::uint32_t  obsShadow2Active   = 0U;
    std::uint32_t  drawModelCalls     = 0U;
    std::uintptr_t drawModelArgs[5]{};
    std::uint32_t  instV50Calls       = 0U;
    std::uint32_t  obsInstV50CC       = 0U;
    std::uint32_t  obsInstV50D0       = 0U;
    std::uint32_t  obsInstV50Mask     = 0U;
    bool           throwInInstV50     = false;
    bool           runInstTripTest    = false;
    bool           instTripOk         = false;
};
Test55State g_t55{};

std::atomic<std::uint32_t> g_arena32Calls{ 0U };
tas::AtomicDetour          g_arena32Detours[20]{};
std::int32_t __fastcall Hook_Arena32_Slot(std::int32_t x) {
    g_arena32Calls.fetch_add(1U, std::memory_order_relaxed);
    return x + 1000;
}

std::uint8_t __fastcall Observe_Shadow1_55(std::uintptr_t sUmbra, std::uintptr_t, std::uintptr_t) {
    ++g_t55.shadow1Calls;
    g_t55.obsShadow1Active = *reinterpret_cast<const std::uint32_t*>(sUmbra + tas::addr::kOffUmbraActiveThreads);
    return 0x5AU;
}

std::uint8_t __fastcall Observe_Shadow2_55(std::uintptr_t sUmbra, std::uintptr_t, std::uintptr_t) {
    ++g_t55.shadow2Calls;
    g_t55.obsShadow2Active = *reinterpret_cast<const std::uint32_t*>(sUmbra + tas::addr::kOffUmbraActiveThreads);
    return 0x6BU;
}

void __fastcall Observe_DrawModel_55(std::uintptr_t a1, std::uintptr_t a2, std::uintptr_t a3,
                                     std::uintptr_t a4, std::uintptr_t a5) {
    ++g_t55.drawModelCalls;
    g_t55.drawModelArgs[0] = a1;
    g_t55.drawModelArgs[1] = a2;
    g_t55.drawModelArgs[2] = a3;
    g_t55.drawModelArgs[3] = a4;
    g_t55.drawModelArgs[4] = a5;
}

void __fastcall Observe_InstV50_55(std::uintptr_t) {
    auto& eng = tas::TasEngine::Instance();
    ++g_t55.instV50Calls;
    g_t55.obsInstV50CC   = *reinterpret_cast<const std::uint32_t*>(g_t55.fakeMain + tas::addr::kOffMainThreadNum);
    g_t55.obsInstV50D0   = *reinterpret_cast<const std::uint32_t*>(g_t55.fakeMain + tas::addr::kOffMainRequestThreadNum);
    g_t55.obsInstV50Mask = eng.GetFfMtActiveScopeMaskForTest();
    if (g_t55.throwInInstV50) {
        throw 0x5555;
    }
    if (g_t55.runInstTripTest) {
        std::thread worker([&]() {
            MhwRngDrawContext ctx{};
            ctx.structSize    = sizeof(ctx);
            ctx.callSiteRva   = 0x023E3910U;
            ctx.origReturnRva = 0x023E3910U;
            ctx.sourceKind    = kMhwRngSrcMtNrandGlobal;
            eng.SimulateGlobalRngObserverForTest(&ctx);
        });
        worker.join();
        const tas::FfMtStatusSnapshot snap = eng.GetFfMtStatusSnapshot();
        g_t55.instTripOk = snap.tripwireTripped &&
                           snap.tripwireRva == 0x023E3910U &&
                           snap.tripDiag.valid &&
                           snap.tripDiag.scopeMask == tas::FfMtScopeBit(tas::kFfMtScopeInstancingV50);
    }
}

bool Test_Phase2A_Arena32NonPreviewSkipsAndInstancingV50Mt() {
    // 1. 32-page (128KB) shared hook arena capacity test: install 20 simultaneous detours (>16!)
    //    and confirm all 20 share a single 128KB ReserveHookArena allocation & uninstall cleanly.
    {
        auto* codePage = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, 4096U, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        EXPECT(codePage != nullptr, "Test 55(1): VirtualAlloc failed");
        struct FreePg { void* p; ~FreePg() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } fpg{ codePage };

        constexpr std::size_t kCount20 = 20U;
        const std::uint8_t kFnBytes[14] = {
            0x48, 0x89, 0x5C, 0x24, 0x08, // mov [rsp+8], rbx (5B)
            0x8D, 0x41, 0x03,             // lea eax, [rcx+3]
            0x48, 0x8B, 0x5C, 0x24, 0x08, // mov rbx, [rsp+8]
            0xC3                          // ret
        };
        for (std::size_t i = 0U; i < kCount20; ++i) {
            std::memcpy(codePage + i * 32U, kFnBytes, sizeof(kFnBytes));
        }
        ::FlushInstructionCache(::GetCurrentProcess(), codePage, 4096U);

        const auto lo = reinterpret_cast<std::uintptr_t>(codePage);
        const auto hi = lo + (kCount20 - 1U) * 32U;
        const std::uintptr_t arenaBase = tas::ReserveHookArena(lo, hi);
        EXPECT(arenaBase != 0U, "Test 55(1): ReserveHookArena failed");

        g_arena32Calls.store(0U, std::memory_order_release);
        std::uintptr_t targetArenaBase = arenaBase;
        std::size_t    spillIdx        = kCount20;
        for (std::size_t i = 0U; i < kCount20; ++i) {
            char err[128]{};
            const std::uintptr_t site = lo + i * 32U;
            EXPECT(g_arena32Detours[i].Install(site, kFnBytes, 5U,
                                               reinterpret_cast<const void*>(&Hook_Arena32_Slot),
                                               err, sizeof(err)),
                   "Test 55(1): detour %zu install failed: %s", i, err);
            const std::uintptr_t relay = g_arena32Detours[i].RelayAddr();
            if (spillIdx == kCount20 && !(relay >= targetArenaBase && relay < targetArenaBase + 0x20000U)) {
                // Prior test suites may have left < 20 fresh uncommitted pages in `arenaBase`;
                // the first detour that spills opens a brand-new 128KB (32-page) arena whose
                // base is `relay` (page 0 of the new arena), and all remaining detours fit there.
                spillIdx        = i;
                targetArenaBase = relay;
            }
            EXPECT(relay >= targetArenaBase && relay < targetArenaBase + 0x20000U,
                   "Test 55(1): detour %zu relay 0x%llX outside single 128KB arena 0x%llX",
                   i, static_cast<unsigned long long>(relay), static_cast<unsigned long long>(targetArenaBase));
        }
        // If detours [0..spillIdx) drained the tail of a partially-used arena from earlier tests,
        // uninstall and re-install ONLY those [0..spillIdx) detours while [spillIdx..kCount20) stay
        // live in `targetArenaBase`: since `arenaBase` now has 0 fresh pages and `targetArenaBase`
        // has `32 - (20 - spillIdx) = 12 + spillIdx >= spillIdx` fresh pages, ALL 20 simultaneous
        // detours must now reside inside the single 128KB arena `targetArenaBase`!
        if (spillIdx > 0U && spillIdx < kCount20) {
            for (std::size_t i = 0U; i < spillIdx; ++i) {
                EXPECT(g_arena32Detours[i].Uninstall(500U), "Test 55(1): tail detour %zu uninstall failed", i);
            }
            for (std::size_t i = 0U; i < spillIdx; ++i) {
                char err[128]{};
                const std::uintptr_t site = lo + i * 32U;
                EXPECT(g_arena32Detours[i].Install(site, kFnBytes, 5U,
                                                   reinterpret_cast<const void*>(&Hook_Arena32_Slot),
                                                   err, sizeof(err)),
                       "Test 55(1): tail detour %zu reinstall failed: %s", i, err);
                const std::uintptr_t relay = g_arena32Detours[i].RelayAddr();
                EXPECT(relay >= targetArenaBase && relay < targetArenaBase + 0x20000U,
                       "Test 55(1): reinstalled detour %zu relay 0x%llX outside single 128KB arena 0x%llX",
                       i, static_cast<unsigned long long>(relay), static_cast<unsigned long long>(targetArenaBase));
            }
        }
        for (std::size_t i = 0U; i < kCount20; ++i) {
            const std::uintptr_t site = lo + i * 32U;
            const auto fn = reinterpret_cast<std::int32_t(__fastcall*)(std::int32_t)>(site);
            EXPECT(fn(static_cast<std::int32_t>(i)) == static_cast<std::int32_t>(i) + 1000,
                   "Test 55(1): hooked fn %zu mismatch", i);
        }
        EXPECT(g_arena32Calls.load(std::memory_order_acquire) == kCount20,
               "Test 55(1): expected %zu calls", kCount20);

        for (std::size_t i = kCount20; i > 0U; --i) {
            EXPECT(g_arena32Detours[i - 1U].Uninstall(500U), "Test 55(1): detour %zu uninstall failed", i - 1U);
            const std::uintptr_t site = lo + (i - 1U) * 32U;
            EXPECT(std::memcmp(reinterpret_cast<const void*>(site), kFnBytes, sizeof(kFnBytes)) == 0,
                   "Test 55(1): detour %zu bytes not restored", i - 1U);
        }
    }

    // 2. RenderSkipController atomic ShouldSkipQueuedThisTick & skip counters unit test
    {
        tas::RenderSkipController ctrl{};
        ctrl.Reset();
        EXPECT(!ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick() &&
               ctrl.ShadowCullSkippedCount() == 0ULL && ctrl.DrawModelSkippedCount() == 0ULL,
               "Test 55(2): initial RenderSkipController state");

        tas::RenderSkipTickInput in{};
        in.ffMode            = tas::TasFfMode::RenderSkip;
        in.turboActive       = true;
        in.modeAllowsSkip    = true;
        in.isActiveSimTick   = true;
        in.previewIntervalMs = 100U;
        in.nowMs             = 1000ULL;

        // First tick is ALWAYS a preview frame -> ShouldSkipQueuedThisTick == false!
        ctrl.OnMainTick(in);
        EXPECT(ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick(),
               "Test 55(2): first preview frame must NOT queue skip");

        // Second tick 16ms later -> non-preview -> ShouldSkipQueuedThisTick == true!
        in.nowMs = 1016ULL;
        ctrl.OnMainTick(in);
        EXPECT(ctrl.IsActive() && ctrl.ShouldSkipQueuedThisTick(),
               "Test 55(2): non-preview tick must queue skip");
        ctrl.NoteShadowCullSkipped();
        ctrl.NoteDrawModelSkipped();
        ctrl.NoteDrawModelSkipped();
        EXPECT(ctrl.ShadowCullSkippedCount() == 1ULL && ctrl.DrawModelSkippedCount() == 2ULL,
               "Test 55(2): skip counters mismatch");

        // ClearPendingSkips immediately clears ShouldSkipQueuedThisTick!
        ctrl.ClearPendingSkips();
        EXPECT(!ctrl.ShouldSkipQueuedThisTick(),
               "Test 55(2): ClearPendingSkips must clear ShouldSkipQueuedThisTick");

        // Next preview frame (>=100ms later) -> ShouldSkipQueuedThisTick == false!
        in.nowMs = 1120ULL;
        ctrl.OnMainTick(in);
        EXPECT(ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick(),
               "Test 55(2): due preview frame must NOT queue skip");

        // Non-preview again -> then approachingStop clears immediately
        in.nowMs = 1136ULL;
        ctrl.OnMainTick(in);
        EXPECT(ctrl.ShouldSkipQueuedThisTick(), "Test 55(2): non-preview after preview");
        in.approachingStop = true;
        in.nowMs = 1152ULL;
        ctrl.OnMainTick(in);
        EXPECT(!ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick(),
               "Test 55(2): approachingStop must clear skip");

        ctrl.ResetCounters();
        EXPECT(ctrl.ShadowCullSkippedCount() == 0ULL && ctrl.DrawModelSkippedCount() == 0ULL,
               "Test 55(2): ResetCounters must zero skip counters");
    }

    // 3. Full 19-hook synthetic TasEngine test: Hooks #10, #16, #17, #18 end-to-end
    {
        g_t55 = Test55State{};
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
        EXPECT(fakeExe != nullptr, "Test 55(3): VirtualAlloc reserve failed");
        if (!fakeExe) return false;
        struct FreeExe55 { void* p; ~FreeExe55() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } fe55{ fakeExe };

        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
        const auto exeEnd  = exeBase + kFakeExeSize;
        g_t55.fakeExeBase  = exeBase;
        auto commitPage = [&](std::uintptr_t va, DWORD prot) -> bool {
            return ::VirtualAlloc(reinterpret_cast<void*>(va & ~0xFFFULL), 4096U, MEM_COMMIT, prot) != nullptr;
        };

        EXPECT(commitPage(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask, PAGE_EXECUTE_READWRITE),
               "Test 55(3): commit Patch P1");
        std::memcpy(reinterpret_cast<void*>(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask),
                    tas::addr::kPatchP1OrigBytes, 16U);
        EXPECT(commitPage(exeBase + tas::addr::kRvaSMhMainPtr, PAGE_READWRITE), "Test 55(3): commit sMhMain ptr");
        EXPECT(commitPage(exeBase + tas::addr::kRvaSMhUnitPtr, PAGE_READWRITE), "Test 55(3): commit sMhUnit ptr");
        EXPECT(commitPage(exeBase + tas::addr::kRvaSMhRenderPtr, PAGE_READWRITE), "Test 55(3): commit sMhRender ptr");

        struct SynthStub55 { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
        const SynthStub55 kStubs55[tas::addr::kHookCount] = {
            { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
            { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 7U, { 0xB0, 0x01, 0x41, 0x5D, 0x5E, 0x5B, 0xC3 } },
            { 3U, { 0xB0, 0x01, 0xC3 } }, { 5U, { 0x48, 0x83, 0xC4, 0x38, 0xC3 } },
            { 1U, { 0xC3 } },
            { 5U, { 0x5F, 0x5E, 0x5B, 0x5D, 0xC3 } },
            { 3U, { 0xB0, 0x01, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0xC3 } },
        { 3U, { 0x5F, 0x5D, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 8U, { 0x48, 0x83, 0xC4, 0x68, 0x41, 0x5D, 0x5E, 0xC3 } }, { 3U, { 0xB0, 0x01, 0xC3 } }
        };
        for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
            const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
            const std::uintptr_t site = exeBase + sp.rva;
            EXPECT(commitPage(site, PAGE_EXECUTE_READWRITE), "Test 55(3): commit hook %zu", i);
            std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
            auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
            if (i == tas::addr::kHookUmbraShadowCull) {
                const std::uint64_t cb = reinterpret_cast<std::uint64_t>(&Observe_Shadow1_55);
                std::uint8_t code[25] = {
                    0x48, 0x83, 0xEC, 0x20,
                    0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,
                    0xFF, 0xD0,
                    0x48, 0x83, 0xC4, 0x20,
                    0x41, 0x5D, 0x5E, 0x5B, 0xC3
                };
                std::memcpy(code + 6U, &cb, 8U);
                std::memcpy(tail, code, sizeof(code));
            } else if (i == tas::addr::kHookUmbraShadowCull2 ||
                       i == tas::addr::kHookBaseModelDrawModel ||
                       i == tas::addr::kHookSMhInstancingV50) {
                // All 3 prologues leave RSP untouched -> direct tail-jmp to C++ observer (exact 6-arg + SEH unwind!)
                const std::uint64_t cb =
                    (i == tas::addr::kHookUmbraShadowCull2)
                        ? reinterpret_cast<std::uint64_t>(&Observe_Shadow2_55)
                        : ((i == tas::addr::kHookBaseModelDrawModel)
                               ? reinterpret_cast<std::uint64_t>(&Observe_DrawModel_55)
                               : reinterpret_cast<std::uint64_t>(&Observe_InstV50_55));
                std::uint8_t code[12] = { 0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0 };
                std::memcpy(code + 2U, &cb, 8U);
                std::memcpy(tail, code, sizeof(code));
            } else {
                std::memcpy(tail, kStubs55[i].epilogue, kStubs55[i].epilogueLen);
            }
        }

        std::vector<std::uint8_t> fakeMain(0xA0000U, 0U);
        std::vector<std::uint8_t> fakeUmbra(0x310000U, 0U);
        std::vector<std::uint8_t> fakeUnit(0x5000U, 0U);
        std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
        alignas(16) std::uint64_t fakeEventBoxes[32]{};
        alignas(16) std::uint64_t fakeUmbraWorkers[4]{ 1ULL, 2ULL, 3ULL, 4ULL };

        g_t55.fakeMain  = reinterpret_cast<std::uintptr_t>(fakeMain.data());
        g_t55.fakeUmbra = reinterpret_cast<std::uintptr_t>(fakeUmbra.data());
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)   = g_t55.fakeMain;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhUnitPtr)   = reinterpret_cast<std::uintptr_t>(fakeUnit.data());
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr) = reinterpret_cast<std::uintptr_t>(fakeRender.data());

        for (std::uint32_t i = 1U; i <= 11U; ++i) {
            const std::uintptr_t slotBase = static_cast<std::uintptr_t>(i) * tas::addr::kMainWorkerSlotStride;
            *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerSlotBase)    = 0x200U + i * 4U;
            *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerThreadIdOff)  = 5000U + i;
            *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerEventBoxOff) = reinterpret_cast<std::uintptr_t>(&fakeEventBoxes[i]);
            *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerIndexOff)     = i;
            *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerActiveOff)    = 1U;
            *reinterpret_cast<std::uint8_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerShutdownOff)   = 0U;
        }
        *reinterpret_cast<std::uint8_t*>(fakeMain.data() + tas::addr::kOffMainThreadsCreated)    = 1U;
        *reinterpret_cast<std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum)        = 12U;
        *reinterpret_cast<std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainRequestThreadNum) = 12U;
        *reinterpret_cast<float*>(fakeMain.data() + tas::addr::kOffMainFpsLimit)                 = 60.0f;
        for (std::uint32_t j = 0U; j < tas::kFfMtMaxUmbraThreads; ++j) {
            *reinterpret_cast<std::uintptr_t*>(fakeUmbra.data() + tas::addr::kOffUmbraWorkerSlots +
                                               static_cast<std::uintptr_t>(j) * sizeof(std::uintptr_t)) =
                reinterpret_cast<std::uintptr_t>(&fakeUmbraWorkers[j]);
        }
        *reinterpret_cast<std::uint32_t*>(fakeUmbra.data() + tas::addr::kOffUmbraActiveThreads) = 1U;
        *reinterpret_cast<std::uint32_t*>(fakeUmbra.data() + tas::addr::kOffUmbraMaxThreads)    = 4U;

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

        EXPECT(eng.Init(&host, 55U), "Test 55(3): TasEngine::Init failed");
        EXPECT(eng.GetStatusSnapshot().installedHookMask == 0x7FFFFFFFU,
               "Test 55(3): expected 31-hook mask 0x7FFFFFFF, got 0x%X", eng.GetStatusSnapshot().installedHookMask);

        const auto callMain      = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaMainUpdateTiming);
        const auto callShadow1   = reinterpret_cast<std::uint8_t(__fastcall*)(std::uintptr_t, std::uintptr_t, std::uintptr_t)>(exeBase + tas::addr::kRvaUmbraShadowCull);
        const auto callShadow2   = reinterpret_cast<std::uint8_t(__fastcall*)(std::uintptr_t, std::uintptr_t, std::uintptr_t)>(exeBase + tas::addr::kRvaUmbraShadowCull2);
        const auto callDrawModel = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t)>(exeBase + tas::addr::kRvaBaseModelDrawModel);
        const auto callInstV50   = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaSMhInstancingV50);

        // Idle + Recording + 1x Playing: ZERO skips, exact 5-arg forwarding, InstV50 strictly serial
        callMain(g_t55.fakeMain);
        EXPECT(eng.StartRecord("t55_tape", false), "Test 55(3): StartRecord failed");
        for (int f = 0; f < 20; ++f) callMain(g_t55.fakeMain);
        EXPECT(callShadow1(g_t55.fakeUmbra, 0U, 0U) == 0x5AU && g_t55.obsShadow1Active == 1U,
               "Test 55(3): Recording shadowCull must run serial");
        EXPECT(callShadow2(g_t55.fakeUmbra, 0U, 0U) == 0x6BU && g_t55.obsShadow2Active == 1U,
               "Test 55(3): Recording shadowCull2 must run serial");
        callDrawModel(0x101U, 0x202U, 0x303U, 0x404U, 0x505U);
        EXPECT(g_t55.drawModelCalls == 1U &&
               g_t55.drawModelArgs[0] == 0x101U && g_t55.drawModelArgs[1] == 0x202U &&
               g_t55.drawModelArgs[2] == 0x303U && g_t55.drawModelArgs[3] == 0x404U &&
               g_t55.drawModelArgs[4] == 0x505U,
               "Test 55(3): drawModel must forward all 5 args verbatim when not skipping");
        callInstV50(0U);
        EXPECT(g_t55.obsInstV50CC == 1U && eng.GetShadowCullSkippedCount() == 0ULL && eng.GetDrawModelSkippedCount() == 0ULL,
               "Test 55(3): Recording must keep InstV50 serial and skip counters 0");
        EXPECT(eng.Stop(), "Test 55(3): Stop failed");
        callMain(g_t55.fakeMain);

        // Start 1x Playing -> still ZERO skips & InstV50 serial
        EXPECT(eng.StartPlay("t55_tape", false), "Test 55(3): StartPlay failed");
        callMain(g_t55.fakeMain);
        callDrawModel(0x11U, 0x22U, 0x33U, 0x44U, 0x55U);
        callInstV50(0U);
        EXPECT(g_t55.drawModelCalls == 2U && g_t55.obsInstV50CC == 1U && eng.GetDrawModelSkippedCount() == 0ULL,
               "Test 55(3): 1x Playing must not skip or raise InstV50");

        // Enable Turbo FF with ff_mode=skip, preview=500ms -> Frame 1 is PREVIEW frame!
        EXPECT(eng.SetFfMode(tas::TasFfMode::RenderSkip, 500U), "Test 55(3): SetFfMode skip/500");
        EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 55(3): SetFastForward failed");
        callMain(g_t55.fakeMain);
        EXPECT(eng.IsRenderSkipActive() && !eng.IsRenderSkipQueuedThisTick() && eng.IsFfMtActive(),
               "Test 55(3): first FF frame must be a PREVIEW frame (skipQueued==false)");

        // On PREVIEW frame in Tier1a: shadowCull stays serial (QueryA[1..3] unbound), shadowCull2 runs 4T MT (QueryB self-rebound),
        // drawModel MUST run, InstV50 MUST run 8T MT!
        const std::uint32_t sh1Before = g_t55.shadow1Calls;
        const std::uint32_t sh2Before = g_t55.shadow2Calls;
        const std::uint32_t dmBefore  = g_t55.drawModelCalls;
        EXPECT(callShadow1(g_t55.fakeUmbra, 0U, 0U) == 0x5AU && g_t55.obsShadow1Active == 1U && g_t55.shadow1Calls == sh1Before + 1U,
               "Test 55(3): Preview frame Tier1a shadowCull must run serial, not 4T or skip!");
        EXPECT(callShadow2(g_t55.fakeUmbra, 0U, 0U) == 0x6BU && g_t55.obsShadow2Active == 4U && g_t55.shadow2Calls == sh2Before + 1U,
               "Test 55(3): Preview frame shadowCull2 must run 4T MT, not skip!");
        callDrawModel(0xA1U, 0xA2U, 0xA3U, 0xA4U, 0xA5U);
        EXPECT(g_t55.drawModelCalls == dmBefore + 1U && g_t55.drawModelArgs[4] == 0xA5U,
               "Test 55(3): Preview frame drawModel must run and forward arg5!");
        callInstV50(0U);
        EXPECT(g_t55.obsInstV50CC == 8U && g_t55.obsInstV50D0 == 1U &&
               g_t55.obsInstV50Mask == tas::FfMtScopeBit(tas::kFfMtScopeInstancingV50) &&
               *reinterpret_cast<const std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum) == 1U,
               "Test 55(3): Hook #18 InstV50 must raise +0xCC=8, keep +0xD0=1, set bit 6, and restore +0xCC=1");
        EXPECT(eng.GetShadowCullSkippedCount() == 0ULL && eng.GetDrawModelSkippedCount() == 0ULL,
               "Test 55(3): Preview frame must keep skip counters at 0");

        // Next tick (<500ms later) is NON-PREVIEW frame!
        callMain(g_t55.fakeMain);
        EXPECT(eng.IsRenderSkipActive() && eng.IsRenderSkipQueuedThisTick(),
               "Test 55(3): second FF frame must be NON-PREVIEW (skipQueued==true)");

        // On NON-PREVIEW frame: Hooks #10, #16, #17 ALL skip cleanly (including drawModel from worker threads)
        // when `cDraw` is in a main scene pass (`drawPass != 0`), while `drawPass == 0` (`uSpecularProbe` etc.)
        // MUST pass through untouched!
        alignas(16) std::uint8_t fakeCDrawScene[0x200]{};
        alignas(16) std::uint8_t fakeCDrawPass0[0x200]{};
        *reinterpret_cast<std::uint32_t*>(fakeCDrawScene + 0x154U) = 0x02U; // drawPass = 2 (main scene)
        *reinterpret_cast<std::uint32_t*>(fakeCDrawPass0 + 0x154U) = 0x00U; // drawPass = 0 (sacred persistent bake)
        const auto cDrawScenePtr = reinterpret_cast<std::uintptr_t>(fakeCDrawScene);
        const auto cDrawPass0Ptr = reinterpret_cast<std::uintptr_t>(fakeCDrawPass0);

        const std::uint32_t sh1Np = g_t55.shadow1Calls;
        const std::uint32_t sh2Np = g_t55.shadow2Calls;
        const std::uint32_t dmNp  = g_t55.drawModelCalls;
        EXPECT(callShadow1(g_t55.fakeUmbra, 0U, 0U) == 0U && g_t55.shadow1Calls == sh1Np,
               "Test 55(3): Non-preview shadowCull must skip & return 0");
        EXPECT(callShadow2(g_t55.fakeUmbra, 0U, 0U) == 0U && g_t55.shadow2Calls == sh2Np,
               "Test 55(3): Non-preview shadowCull2 must skip & return 0");
        // Pillar 2 Invariant 1: drawPass == 0 MUST pass through even on non-preview skip tick!
        callDrawModel(1U, cDrawPass0Ptr, 3U, 4U, 0x55AAU);
        EXPECT(g_t55.drawModelCalls == dmNp + 1U && g_t55.drawModelArgs[4] == 0x55AAU &&
               eng.GetDrawModelSkippedCount() == 0ULL,
               "Test 55(3): Non-preview drawPass==0 drawModel must NOT skip (calls=%u skip=%llu)",
               g_t55.drawModelCalls, static_cast<unsigned long long>(eng.GetDrawModelSkippedCount()));
        callDrawModel(1U, cDrawScenePtr, 3U, 4U, 5U);
        std::thread dmW1([&]() { callDrawModel(1U, cDrawScenePtr, 3U, 4U, 5U); });
        std::thread dmW2([&]() { callDrawModel(1U, cDrawScenePtr, 3U, 4U, 5U); });
        dmW1.join();
        dmW2.join();
        EXPECT(g_t55.drawModelCalls == dmNp + 1U &&
               eng.GetShadowCullSkippedCount() == 2ULL &&
               eng.GetDrawModelSkippedCount() == 3ULL,
               "Test 55(3): Non-preview skips expected sh=2, dm=3 (got sh=%llu dm=%llu)",
               static_cast<unsigned long long>(eng.GetShadowCullSkippedCount()),
               static_cast<unsigned long long>(eng.GetDrawModelSkippedCount()));

        // Switch to ff_mode=render mid-FF -> takes effect cleanly on next OnMainTick (without wiping in-flight parity slot)!
        EXPECT(eng.SetFfMode(tas::TasFfMode::Render), "Test 55(3): switch ff_mode=render");
        callMain(g_t55.fakeMain);
        EXPECT(!eng.IsRenderSkipQueuedThisTick(), "Test 55(3): ff_mode=render must clear skipQueued on next tick");
        EXPECT(callShadow1(g_t55.fakeUmbra, 0U, 0U) == 0x5AU && g_t55.obsShadow1Active == 1U,
               "Test 55(3): ff_mode=render Tier1a shadowCull must run serial");
        EXPECT(callShadow2(g_t55.fakeUmbra, 0U, 0U) == 0x6BU && g_t55.obsShadow2Active == 4U,
               "Test 55(3): ff_mode=render shadowCull2 must run 4T MT");
        callDrawModel(0x1U, cDrawScenePtr, 0x3U, 0x4U, 0x777U);
        EXPECT(g_t55.drawModelCalls == dmNp + 2U && g_t55.drawModelArgs[4] == 0x777U &&
               eng.GetShadowCullSkippedCount() == 2ULL && eng.GetDrawModelSkippedCount() == 3ULL,
               "Test 55(3): ff_mode=render must forward drawModel and leave skip counts unchanged");

        // Hook #18 SEH unwind & foreign-thread RNG tripwire in Tier1b @ 6T
        EXPECT(eng.SetFfMtConfig(tas::TasFfMtMode::Tier1b, true, 6U), "Test 55(3): Tier1b/6");
        callMain(g_t55.fakeMain);
        g_t55.throwInInstV50 = true;
        bool caught55 = false;
        try { callInstV50(0U); } catch (int c) { caught55 = (c == 0x5555); }
        g_t55.throwInInstV50 = false;
        EXPECT(caught55 && g_t55.obsInstV50CC == 6U &&
               *reinterpret_cast<const std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum) == 1U &&
               eng.GetFfMtActiveScopeMaskForTest() == 0U,
               "Test 55(3): Hook #18 SEH __finally must restore +0xCC=1 and clear scope bit 6");

        // Foreign-thread RNG draw inside InstV50 MUST trip tripwire with scope=0x20(InstV50)!
        g_t55.runInstTripTest = true;
        callInstV50(0U);
        g_t55.runInstTripTest = false;
        EXPECT(g_t55.instTripOk, "Test 55(3): foreign-thread RNG inside InstV50 must trip with scope=0x20");
        // Subsequent call on same frame stays serial immediately
        g_t55.obsInstV50CC = 0U;
        callInstV50(0U);
        EXPECT(g_t55.obsInstV50CC == 1U, "Test 55(3): InstV50 must stay serial right after tripwire");

        // Verify prof_last.txt emits InstV50= and skipHits[shadowCull=2,drawModel=3]
        {
            std::string dumpPath, dumpBrief;
            EXPECT(eng.ProfDump(&dumpPath, &dumpBrief), "Test 55(3): ProfDump failed");
            std::FILE* pf = nullptr;
            EXPECT(::fopen_s(&pf, dumpPath.c_str(), "rb") == 0 && pf != nullptr, "Test 55(3): open prof_last.txt");
            std::string profTxt;
            if (pf) {
                char tmp[1024];
                std::size_t nr = 0U;
                while ((nr = std::fread(tmp, 1U, sizeof(tmp), pf)) > 0U) profTxt.append(tmp, nr);
                std::fclose(pf);
            }
            EXPECT(profTxt.find(",InstV50=") != std::string::npos &&
                   profTxt.find(",MoveL15=") != std::string::npos &&
                   profTxt.find("skipHits[shadowCull=2,drawModel=3,netMove=0,matCb=0,effDraw=0,instDraw=0]") != std::string::npos &&
                   profTxt.find("scope=0x20(InstV50)") != std::string::npos,
                   "Test 55(3): prof_last.txt missing InstV50 / MoveL15 / skipHits / InstV50 trip diag!");
            ::DeleteFileA(dumpPath.c_str());
        }

        eng.Shutdown();
        ::DeleteFileA(iniPath.c_str());
        ::DeleteFileA((tasDir + "\\t55_tape.mtas").c_str());
        ::DeleteFileA((tasDir + "\\t55_tape.fp.bin").c_str());
    }

    std::printf("[PASS] Test 55: 32-slot hook arena, non-preview shadowCull/shadowCull2/drawModel skips (Hooks #10/#16/#17) & sMhInstancing.v50 MT/tripwire (Hook #18) verified!\n");
    return true;
}

bool Test56_Part1() {
    // 1. Pure unit tests: Line 15 & Line 10 purity predicate, IsDefaultMhModelCbPure, [B2] v50, [E] Class profile, L2 sMhNetwork
    {
        static_assert(tas::addr::kHookCount == 31U, "Expected 31 hooks including Rewind, sMhCamera::move & updateDynamicResolution");
        static_assert(tas::kFfMtScopeCount == 10U, "Expected 10 FF-MT scopes (UnitV50 removed in v1.0.0)");
        static_assert(tas::FfMtScopeBit(tas::kFfMtScopeMoveLine15) == 0x40U, "MoveL15 bit must be 0x40");
        static_assert(tas::FfMtScopeBit(tas::kFfMtScopeMoveLine10) == 0x80U, "MoveL10 bit must be 0x80");
        static_assert(tas::FfMtScopeBit(tas::kFfMtScopeMoveLine19) == 0x100U, "MoveL19 bit must be 0x100");
        static_assert(tas::FfMtScopeBit(tas::kFfMtScopeMoveLine34) == 0x200U, "MoveL34 bit must be 0x200");
        static_assert(sizeof(tas::UnitJobItem) == 32U, "UnitJobItem must be 32 bytes");

        // Verify sMhNetwork.v30 @ 0x01B05440 is in kLevel2Specs[] with frameBytes == 0x78
        const int netSpec = tas::prof::FindLevel2SpecForSite(0x01AF3D0FU);
        EXPECT(netSpec >= 0 &&
               tas::prof::kLevel2Specs[netSpec].targetRva == 0x01B05440U &&
               tas::prof::kLevel2Specs[netSpec].frameBytes == 0x078U,
               "Test 56(1): sMhNetwork.v30 missing or mismatched in kLevel2Specs[]");

        // IsDefaultMhModelCbPure checks
        EXPECT(tas::IsDefaultMhModelCbPure(0ULL, 0U, 0U, 0x1000U, 0x2000U), "Test 56(1): cb cnt=0 must be pure");
        EXPECT(tas::IsDefaultMhModelCbPure(1ULL, 0x1000U, 0x2000U, 0x1000U, 0x2000U), "Test 56(1): ctor default cb cnt=1 must be pure");
        EXPECT(!tas::IsDefaultMhModelCbPure(1ULL, 0x9999U, 0x2000U, 0x1000U, 0x2000U), "Test 56(1): wrong cb target must reject");
        EXPECT(!tas::IsDefaultMhModelCbPure(1ULL, 0x1000U, 0x9999U, 0x1000U, 0x2000U), "Test 56(1): custom cb fn must reject");
        EXPECT(!tas::IsDefaultMhModelCbPure(2ULL, 0x1000U, 0x2000U, 0x1000U, 0x2000U), "Test 56(1): cb cnt=2 must reject");

        // Pure predicate checks across ALL 7 whitelisted classes & every rejection field
        tas::Line15UnitPurityInput gm{};
        gm.kind = tas::Line15UnitKind::GimmickModel;
        gm.compListHead = 0x5000U; // non-null allowed when compListPure == true!
        gm.preCbCount   = 1ULL;
        gm.postCbCount  = 1ULL;
        gm.tailCbCount  = 1ULL;
        EXPECT(tas::IsLine15UnitPureForMt(gm), "Test 56(1): ctor-default GimmickModel with pure comp list must be pure");
        { auto x = gm; x.compListPure   = false; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): impure compList must reject"); }
        { auto x = gm; x.hasActiveColl  = true; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): activeColl must reject"); }
        { auto x = gm; x.customModeFlag = 1U; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): customMode must reject"); }
        { auto x = gm; x.secondaryCtrl  = 0x1000U; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): secondaryCtrl must reject"); }
        { auto x = gm; x.preCbPure      = false; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): custom preCb must reject"); }
        { auto x = gm; x.postCbPure     = false; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): custom postCb must reject"); }
        { auto x = gm; x.tailCbPure     = false; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): custom tailCb must reject"); }
        { auto x = gm; x.extraCtrl      = 0x1000U; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): extraCtrl (+0x9B8) must reject"); }
        { auto x = gm; x.chainMgrPure   = false; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): active chainMgr (+0x9D8) must reject"); }

        tas::Line15UnitPurityInput st{};
        st.kind = tas::Line15UnitKind::GimmickSpeedTree;
        st.compListHead = 0x6000U;
        EXPECT(tas::IsLine15UnitPureForMt(st), "Test 56(1): clean SpeedTree with pure compList must be pure");
        { auto x = st; x.hasActiveColl = true; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): active SpeedTree coll must reject"); }
        { auto x = st; x.compListPure  = false; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): impure SpeedTree compList must reject"); }

        tas::Line15UnitPurityInput rope{};
        rope.kind         = tas::Line15UnitKind::IvyRope;
        rope.compListHead = 0x7000U; // cpRope in +0x88 is NEVER walked by uIvyRope::move!
        rope.compListPure = false;
        EXPECT(tas::IsLine15UnitPureForMt(rope), "Test 56(1): idle unattached IvyRope must ignore +0x88 cpRope");
        { auto x = rope; x.ivyState  = 1U; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): swinging IvyRope must reject"); }
        { auto x = rope; x.ivyParent = 0x1000U; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): attached IvyRope must reject"); }

        tas::Line15UnitPurityInput bindMi{};
        bindMi.kind = tas::Line15UnitKind::BindBaseModelInstance;
        EXPECT(tas::IsLine15UnitPureForMt(bindMi), "Test 56(1): clean BindBaseModelInstance must be pure");
        { auto x = bindMi; x.bindDirtyFlag = 1U; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): dirty BindBaseModelInstance must reject"); }
        { auto x = bindMi; x.bindCtrlPure  = false; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): active bindCtrl must reject"); }
        { auto x = bindMi; x.compListPure  = false; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): impure bind compList must reject"); }

        tas::Line15UnitPurityInput bindSt{};
        bindSt.kind = tas::Line15UnitKind::BindSpeedTree;
        EXPECT(tas::IsLine15UnitPureForMt(bindSt), "Test 56(1): clean BindSpeedTree must be pure");
        { auto x = bindSt; x.bindDirtyFlag = 1U; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): dirty BindSpeedTree must reject"); }

        tas::Line15UnitPurityInput bindMni{};
        bindMni.kind = tas::Line15UnitKind::BindBaseModelNoInstance;
        EXPECT(tas::IsLine15UnitPureForMt(bindMni), "Test 56(1): clean BindBaseModelNoInstance must be pure");
        { auto x = bindMni; x.compListPure = false; EXPECT(!tas::IsLine15UnitPureForMt(x), "Test 56(1): impure BindBaseModelNoInstance must reject"); }

        tas::Line15UnitPurityInput bindStni{};
        bindStni.kind = tas::Line15UnitKind::BindSpeedTreeNoInstance;
        EXPECT(tas::IsLine15UnitPureForMt(bindStni), "Test 56(1): clean BindSpeedTreeNoInstance must be pure");

        tas::Line15UnitPurityInput other{};
        other.kind = tas::Line15UnitKind::Other;
        EXPECT(!tas::IsLine15UnitPureForMt(other), "Test 56(1): Other class must reject");

        // [B2] FrameAggregator lineAfterUs accumulation & report formatting
        tas::prof::FrameAggregator fa;
        fa.Reset(10000000ULL, 1000ULL);
        std::uint64_t ph[tas::prof::kExactPhaseCount]{ 100, 100, 100, 100, 100, 50000, 100, 10000 };
        tas::prof::FrameExtras ex{};
        ex.activeSim     = true;
        ex.lineCount     = 20U;
        ex.lineValidMask = (1ULL << 8U) | (1ULL << 15U);
        ex.lineUs[8]       = 1000U;
        ex.lineUs[15]      = 450U;
        ex.lineAfterUs[8]  = 120U;
        ex.lineAfterUs[15] = 45U;
        ex.lineUnits[8]    = 80U;
        ex.lineUnits[15]   = 1200U;
        fa.AddFrame(ph, 0U, ex, 61600ULL);
        EXPECT(fa.LineAfterUsSum(8U) == 120ULL && fa.LineAfterUsMax(8U) == 120U &&
               fa.LineAfterUsSum(15U) == 45ULL,
               "Test 56(1): FrameAggregator lineAfterUs accumulation failed");
        tas::prof::SampleAggregator sa;
        tas::prof::ReportOptions ropt{};
        const std::string rep = tas::prof::FormatReport(fa, sa, ropt);
        EXPECT(rep.find("[B2] MOVE-AFTER (v50) LINES") != std::string::npos &&
               rep.find("total of all v50 lines: 0.165 ms/frame") != std::string::npos,
               "Test 56(1): FormatReport missing [B2] v50 breakdown");

        // [E] MoveLineClassProfile sorting & formatting
        tas::prof::MoveLineClassProfile cp{};
        cp.lineIdx        = 8U;
        cp.qpcFreq        = 10000000ULL;
        cp.qpcMode        = true;
        cp.lineTotalTicks = 10000ULL; // 1.000 ms
        cp.AddUnit("uEm001", 6000ULL);
        cp.AddUnit("uEm100", 1500ULL);
        cp.AddUnit("uEm100", 2500ULL);
        std::string cpBrief;
        const std::string cpRep = tas::prof::FormatClassProfileReport(cp, &cpBrief);
        EXPECT(cpRep.find("MoveLine 8 per-class CPU profile (mode=qpc, units=3, classes=2)") != std::string::npos &&
               cpRep.find("uEm001") != std::string::npos && cpRep.find("uEm100") != std::string::npos &&
               cpBrief.find("L8(qpc,3u,1.000ms)") != std::string::npos,
               "Test 56(1): MoveLineClassProfile report formatting mismatch");
    }

    return true;
}

bool Test56_CheckCensus(std::uintptr_t exeBase, std::uintptr_t exeEnd) {
        // Verify extended [D] DTI census across Line 15 & Line 10 + rejectedComp(+88) histogram!
        {
            tas::prof::MoveLineCensusSnapshot cs{};
            EXPECT(tas::TasEngine::CaptureMoveLineCensusForTest(exeBase, exeEnd, cs), "Test 56(2): extended census failed");
            const auto* c15 = cs.FindLine(15U);
            const auto* c10 = cs.FindLine(10U);
            const auto* c8  = cs.FindLine(8U);
            EXPECT(c15 != nullptr && c15->walkedUnits == 28U && c15->lateMoveCount == 3U &&
                   c15->gimmickModelTotal == 18U && c15->gimmickModelSecCtrlNonNull == 1U &&
                   c15->line15PureEligible == 19U && c15->rejectedCompUsed >= 3U,
                   "Test 56(2): L15 census purity/rejectedComp mismatch (gm=%u pure=%u rej=%u)",
                   c15 ? c15->gimmickModelTotal : 0U, c15 ? c15->line15PureEligible : 0U, c15 ? c15->rejectedCompUsed : 0U);
            EXPECT(c10 != nullptr && c10->walkedUnits == 24U && c10->line15PureEligible == 19U &&
                   c10->rejectedCompUsed >= 3U,
                   "Test 56(2): L10 census purity/rejectedComp mismatch (walked=%u pure=%u rej=%u)",
                   c10 ? c10->walkedUnits : 0U, c10 ? c10->line15PureEligible : 0U, c10 ? c10->rejectedCompUsed : 0U);
            EXPECT(c8 != nullptr && c8->walkedUnits == 1U && c8->lateMoveCount == 1U && cs.lateMoveCounts[8] == 1U && cs.lateMoveCounts[15] == 3U,
                   "Test 56(2): L8 census / lateMoveCounts mismatch");
        }

    return true;
}
