// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 41
// ============================================================================
#include "test_t52_helpers.h"

// ============================================================================
//  Test 60: Phase-3 Wave 2 — MIRA SDK v3.7 TLS Fast-Path VFX Bypass (`B1-a`:
//           SEH-balanced Push/Pop in VfxUnitMoveTrampoline & Hook #15 Render-only,
//           unwind safety, non-Render exclusion, v3.6 fallback) & Non-Preview
//           sCamera::draw Skip Hooks (#21..#25: B2-a/B2-b/B2-d)
// ============================================================================
struct Test60State {
    std::uintptr_t fakeMain            = 0U;
    std::uintptr_t fakeUnit            = 0U;
    std::uintptr_t fakeExeBase         = 0U;
    std::uint32_t  engineMode          = kMhwRngModeTakeover;
    std::uint32_t  fastBypassPushCalls = 0U;
    std::uint32_t  fastBypassPopCalls  = 0U;
    std::int32_t   fastBypassDepth     = 0;
    bool           throwInGuiEffect    = false;
    std::uint32_t  throwAtVfxUnitIdx   = 0xFFFFFFFFU;
    std::uint32_t  vfxMoveCalls        = 0U;
    bool           vfxDepthAllOne      = true;
    bool           vfxFastBypassAllOne = true;
    std::uint32_t  guiEffectCalls      = 0U;
    std::int32_t   guiObsFastBypass    = -1;
    std::uint32_t  guiObsDepth         = 0U;
    bool           callGuiFromRender   = false;
    bool           callGuiFromScene    = false;
    // Arg-forwarding capture for Hooks #21..#25
    struct DrawCallRec {
        std::uint32_t  calls = 0U;
        std::uintptr_t a1    = 0U;
        std::uintptr_t a2    = 0U;
        std::uintptr_t a3    = 0U;
    };
    DrawCallRec    baseModelMatCb{};
    DrawCallRec    speedTreeMatCb{};
    DrawCallRec    effDrawA{};
    DrawCallRec    effDrawB{};
    DrawCallRec    instLightCb{};
};
Test60State g_t60{};

std::uint32_t __cdecl Mock_GetEngineMode60() { return g_t60.engineMode; }
void __cdecl Mock_SetEngineMode60(std::uint32_t mode) { g_t60.engineMode = mode; }

void __cdecl Mock_PushThreadFastBypass60() {
    ++g_t60.fastBypassPushCalls;
    ++g_t60.fastBypassDepth;
}

void __cdecl Mock_PopThreadFastBypass60() {
    ++g_t60.fastBypassPopCalls;
    --g_t60.fastBypassDepth;
}

void __fastcall Observe_GuiObjEffectDraw60(std::uintptr_t, std::uintptr_t) {
    ++g_t60.guiEffectCalls;
    g_t60.guiObsFastBypass = g_t60.fastBypassDepth;
    g_t60.guiObsDepth      = tas::TasEngine::GetGuiObjEffectDrawDepthForTest();
    if (g_t60.throwInGuiEffect) {
        throw 0x6001;
    }
}

void __fastcall Observe_RenderMove60(std::uintptr_t) {
    if (g_t60.callGuiFromRender) {
        const auto fn = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uintptr_t)>(
            g_t60.fakeExeBase + tas::addr::kRvaGuiObjEffectDraw);
        fn(0x11110000ULL, 0x22220000ULL);
    }
}

void __fastcall Observe_SceneMove60(std::uintptr_t) {
    if (g_t60.callGuiFromScene) {
        const auto fn = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uintptr_t)>(
            g_t60.fakeExeBase + tas::addr::kRvaGuiObjEffectDraw);
        fn(0x33330000ULL, 0x44440000ULL);
    }
}

void __fastcall Mock_UnitGenericMove60(std::uintptr_t) {
    const std::uint32_t idx = g_t60.vfxMoveCalls++;
    if (tas::TasEngine::GetVfxUnitMoveDepthForTest() != 1U) g_t60.vfxDepthAllOne = false;
    if (g_t60.fastBypassDepth != 1) g_t60.vfxFastBypassAllOne = false;
    if (idx == g_t60.throwAtVfxUnitIdx) {
        throw 0x6002;
    }
}

void __fastcall Mock_ExecuteJob60(std::uintptr_t, std::uint32_t, void* jobs, std::uint32_t count, std::uintptr_t) {
    const auto* arr = reinterpret_cast<const tas::UnitJobItem*>(jobs);
    for (std::uint32_t i = 0U; i < count; ++i) {
        using JobFn = void(__fastcall*)(std::uintptr_t);
        reinterpret_cast<JobFn>(arr[i].fn)(arr[i].arg0);
    }
}

void __fastcall Observe_BaseModelMatCb60(std::uintptr_t a1, std::uintptr_t a2, std::uintptr_t a3) {
    ++g_t60.baseModelMatCb.calls; g_t60.baseModelMatCb.a1 = a1; g_t60.baseModelMatCb.a2 = a2; g_t60.baseModelMatCb.a3 = a3;
}
void __fastcall Observe_SpeedTreeMatCb60(std::uintptr_t a1, std::uintptr_t a2, std::uintptr_t a3) {
    ++g_t60.speedTreeMatCb.calls; g_t60.speedTreeMatCb.a1 = a1; g_t60.speedTreeMatCb.a2 = a2; g_t60.speedTreeMatCb.a3 = a3;
}
void __fastcall Observe_EffDrawA60(std::uintptr_t a1, std::uintptr_t a2, std::uintptr_t a3) {
    ++g_t60.effDrawA.calls; g_t60.effDrawA.a1 = a1; g_t60.effDrawA.a2 = a2; g_t60.effDrawA.a3 = a3;
}
void __fastcall Observe_EffDrawB60(std::uintptr_t a1, std::uintptr_t a2, std::uintptr_t a3) {
    ++g_t60.effDrawB.calls; g_t60.effDrawB.a1 = a1; g_t60.effDrawB.a2 = a2; g_t60.effDrawB.a3 = a3;
}
void __fastcall Observe_InstLightCb60(std::uintptr_t a1, std::uintptr_t a2, std::uintptr_t a3) {
    ++g_t60.instLightCb.calls; g_t60.instLightCb.a1 = a1; g_t60.instLightCb.a2 = a2; g_t60.instLightCb.a3 = a3;
}

bool Test_Phase3_Wave2_FastBypassAndNonPreviewRenderSkips() {
    g_t60 = Test60State{};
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
    EXPECT(fakeExe != nullptr, "Test 60: VirtualAlloc reserve failed");
    if (!fakeExe) return false;
    struct FreeExe60 { std::uint8_t* p; ~FreeExe60() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } fe60{ fakeExe };

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeExeSize;
    g_t60.fakeExeBase  = exeBase;
    auto commitPage = [](std::uintptr_t va, DWORD prot) -> bool {
        return ::VirtualAlloc(reinterpret_cast<void*>(va & ~0xFFFULL), 8192U, MEM_COMMIT, prot) != nullptr;
    };

    EXPECT(commitPage(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask, PAGE_EXECUTE_READWRITE), "Test 60: commit P1");
    std::memcpy(reinterpret_cast<void*>(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask),
                tas::addr::kPatchP1OrigBytes, 16U);
    EXPECT(commitPage(exeBase + tas::addr::kRvaSMhMainPtr, PAGE_READWRITE), "Test 60: commit sMhMain ptr");
    EXPECT(commitPage(exeBase + tas::addr::kRvaSMhUnitPtr, PAGE_READWRITE), "Test 60: commit sMhUnit ptr");
    EXPECT(commitPage(exeBase + tas::addr::kRvaSMhRenderPtr, PAGE_READWRITE), "Test 60: commit sMhRender ptr");
    EXPECT(commitPage(exeBase + tas::addr::kRvaMhEffectVft, PAGE_READWRITE), "Test 60: commit uMhEffect vft");

    struct SynthStub60 { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
    const SynthStub60 kStubs60[tas::addr::kHookCount] = {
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
    auto emitTailJump = [](std::uint8_t* dst, std::uint64_t target) {
        std::uint8_t code[12] = { 0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0 };
        std::memcpy(code + 2U, &target, 8U);
        std::memcpy(dst, code, sizeof(code));
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(commitPage(site, PAGE_EXECUTE_READWRITE), "Test 60: commit hook %zu", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
        if (i == tas::addr::kHookSMhRenderMove) {
            emitTailJump(tail, reinterpret_cast<std::uint64_t>(&Observe_RenderMove60));
        } else if (i == tas::addr::kHookSMhSceneMove) {
            // Prologue did `sub rsp, 0x38` -> undo before tail-jump so SEH unwind sees clean stack!
            tail[0] = 0x48U; tail[1] = 0x83U; tail[2] = 0xC4U; tail[3] = 0x38U; // add rsp, 0x38
            emitTailJump(tail + 4U, reinterpret_cast<std::uint64_t>(&Observe_SceneMove60));
        } else if (i == tas::addr::kHookGuiObjEffectDraw) {
            // Prologue pushed rbp, rbx, rsi, rdi -> undo before tail-jump!
            tail[0] = 0x5FU; tail[1] = 0x5EU; tail[2] = 0x5BU; tail[3] = 0x5DU;
            emitTailJump(tail + 4U, reinterpret_cast<std::uint64_t>(&Observe_GuiObjEffectDraw60));
        } else if (i == tas::addr::kHookBaseModelMatCb) {
            // Prologue did `mov rax, rsp; push rbp; push rdi` -> undo pushes before tail-jump!
            tail[0] = 0x5FU; tail[1] = 0x5DU;
            emitTailJump(tail + 2U, reinterpret_cast<std::uint64_t>(&Observe_BaseModelMatCb60));
        } else if (i == tas::addr::kHookSpeedTreeMatCb) {
            emitTailJump(tail, reinterpret_cast<std::uint64_t>(&Observe_SpeedTreeMatCb60));
        } else if (i == tas::addr::kHookEffEmitterDrawA) {
            emitTailJump(tail, reinterpret_cast<std::uint64_t>(&Observe_EffDrawA60));
        } else if (i == tas::addr::kHookEffEmitterDrawB) {
            emitTailJump(tail, reinterpret_cast<std::uint64_t>(&Observe_EffDrawB60));
        } else if (i == tas::addr::kHookInstancingLightCb) {
            emitTailJump(tail, reinterpret_cast<std::uint64_t>(&Observe_InstLightCb60));
        } else {
            std::memcpy(tail, kStubs60[i].epilogue, kStubs60[i].epilogueLen);
        }
    }

    std::vector<std::uint8_t> fakeMain(0xA0000U, 0U);
    std::vector<std::uint8_t> fakeUnit(0x5000U, 0U);
    std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
    std::vector<std::uint8_t> fakeScene(0xF000U, 0U);
    alignas(16) std::uint64_t fakeEventBoxes[32]{};

    g_t60.fakeMain = reinterpret_cast<std::uintptr_t>(fakeMain.data());
    g_t60.fakeUnit = reinterpret_cast<std::uintptr_t>(fakeUnit.data());
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)   = g_t60.fakeMain;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhUnitPtr)   = g_t60.fakeUnit;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr) = reinterpret_cast<std::uintptr_t>(fakeRender.data());

    for (std::uint32_t i = 1U; i <= 11U; ++i) {
        const std::uintptr_t slotBase = static_cast<std::uintptr_t>(i) * tas::addr::kMainWorkerSlotStride;
        *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerSlotBase)    = 0x600U + i * 4U;
        *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerThreadIdOff)  = 9500U + i;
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

    // 18 pure uMhEffect units on Line 19
    std::vector<std::vector<std::uint8_t>> l19Units(18U, std::vector<std::uint8_t>(0x680U, 0U));
    auto u19 = [&](std::size_t i) -> std::uintptr_t { return reinterpret_cast<std::uintptr_t>(l19Units[i].data()); };
    for (std::size_t i = 0U; i < l19Units.size(); ++i) {
        std::uint8_t* u = l19Units[i].data();
        *reinterpret_cast<std::uintptr_t*>(u)                           = exeBase + tas::addr::kRvaMhEffectVft;
        *reinterpret_cast<std::uint32_t*>(u + tas::addr::kOffUnitState) = tas::addr::kUnitStateActive;
        u[tas::addr::kOffMhEffectDecalInited]                           = 1U;
        if (i + 1U < l19Units.size()) {
            *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitNext) = u19(i + 1U);
        }
    }
    *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + tas::addr::kOffUnitMoveLineCount) = 40U;
    const std::uintptr_t l19Off = 19U * tas::addr::kUnitMoveLineStride;
    *reinterpret_cast<std::uintptr_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineHead)     = u19(0U);
    *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineFlags)     = 1U;
    *reinterpret_cast<std::uint16_t*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineUnitCount) = 18U;
    *reinterpret_cast<float*>(fakeUnit.data() + l19Off + tas::addr::kOffUnitMoveLineSpeedScale)        = 1.0f;

    MhwRngHostApi host{};
    host.apiVersion               = kMhwRngApiVersion;
    host.structSize               = sizeof(MhwRngHostApi); // Full v3.7 structSize!
    host.exeBase                  = exeBase;
    host.exeEnd                   = exeEnd;
    host.GetSubPluginDir          = &Fake_GetSubPluginDir;
    host.Log                      = &CaptureLog48;
    host.ChatPrint                = &Fake_ChatPrint;
    host.ChatPrintf               = &Fake_ChatPrintf;
    host.ChatPrintAsync           = &Fake_ChatPrintAsync;
    host.ChatPrintfAsync          = &CaptureChatPrintfAsync48;
    host.SetEngineMode            = &Mock_SetEngineMode60;
    host.GetEngineMode            = &Mock_GetEngineMode60;
    host.RegisterGlobalObserver   = &Mock_RegisterGlobalObserver52;
    host.UnregisterGlobalObserver = &Mock_UnregisterGlobalObserver52;
    host.PushThreadFastBypass     = &Mock_PushThreadFastBypass60;
    host.PopThreadFastBypass      = &Mock_PopThreadFastBypass60;

    EXPECT(eng.Init(&host, 60U), "Test 60: Init (v3.7) failed");
    EXPECT(eng.GetStatusSnapshot().installedHookMask == 0x7FFFFFFFU && eng.HasHostThreadFastBypass(),
           "Test 60: expected 31-hook mask 0x7FFFFFFF and HasHostThreadFastBypass()==true");
    eng.SetUnitMoveLineTargetsForTest(&Mock_ExecuteJob60, &Mock_UnitGenericMove60);

    const auto callMain       = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callRenderMove = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaSMhRenderMove);
    const auto callSceneMove  = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaSMhSceneMove);
    const auto callGuiEff     = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uintptr_t)>(exeBase + tas::addr::kRvaGuiObjEffectDraw);
    const auto callMoveLine   = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uint32_t)>(exeBase + tas::addr::kRvaUnitMoveLine);
    const auto callBaseMatCb  = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uintptr_t, std::uintptr_t)>(exeBase + tas::addr::kRvaBaseModelMatCb);
    const auto callStMatCb    = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uintptr_t, std::uintptr_t)>(exeBase + tas::addr::kRvaSpeedTreeMatCb);
    const auto callEffA       = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uintptr_t, std::uintptr_t)>(exeBase + tas::addr::kRvaEffEmitterDrawA);
    const auto callEffB       = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uintptr_t, std::uintptr_t)>(exeBase + tas::addr::kRvaEffEmitterDrawB);
    const auto callInstLight  = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uintptr_t, std::uintptr_t)>(exeBase + tas::addr::kRvaInstancingLightCb);

    // Record 20 frames -> Play -> Turbo FF + ff_mode=skip(500ms) + vfxLines=on
    callMain(g_t60.fakeMain);
    EXPECT(eng.StartRecord("t60_tape", false), "Test 60: StartRecord failed");
    for (int f = 0; f < 20; ++f) callMain(g_t60.fakeMain);
    EXPECT(eng.Stop(), "Test 60: Stop failed");
    callMain(g_t60.fakeMain);

    EXPECT(eng.StartPlay("t60_tape", false), "Test 60: StartPlay failed");
    callMain(g_t60.fakeMain);
    EXPECT(eng.SetFfMode(tas::TasFfMode::RenderSkip, 500U), "Test 60: SetFfMode");
    EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 60: SetFastForward");
    EXPECT(eng.SetFfMtVfxLinesEnabled(true), "Test 60: SetFfMtVfxLinesEnabled(true)");
    callMain(g_t60.fakeMain); // Frame 1: PREVIEW frame + FF-MT active!
    EXPECT(!eng.IsRenderSkipQueuedThisTick() && eng.IsFfMtActive(), "Test 60: Frame 1 must be preview + FF-MT active");

    // ---- PART B1: Preview frame -> ALL 5 new hooks (#21..#25) MUST passthrough with exact 3-arg forwarding! ----
    callBaseMatCb(0xA101ULL, 0xA102ULL, 0xA103ULL);
    callStMatCb(0xA201ULL, 0xA202ULL, 0xA203ULL);
    callEffA(0xA301ULL, 0xA302ULL, 0xA303ULL);
    callEffB(0xA401ULL, 0xA402ULL, 0xA403ULL);
    callInstLight(0xA501ULL, 0xA502ULL, 0xA503ULL);
    EXPECT(g_t60.baseModelMatCb.calls == 1U && g_t60.baseModelMatCb.a1 == 0xA101ULL && g_t60.baseModelMatCb.a2 == 0xA102ULL && g_t60.baseModelMatCb.a3 == 0xA103ULL &&
           g_t60.speedTreeMatCb.calls == 1U && g_t60.speedTreeMatCb.a1 == 0xA201ULL && g_t60.speedTreeMatCb.a2 == 0xA202ULL && g_t60.speedTreeMatCb.a3 == 0xA203ULL &&
           g_t60.effDrawA.calls == 1U       && g_t60.effDrawA.a1 == 0xA301ULL       && g_t60.effDrawA.a2 == 0xA302ULL       && g_t60.effDrawA.a3 == 0xA303ULL &&
           g_t60.effDrawB.calls == 1U       && g_t60.effDrawB.a1 == 0xA401ULL       && g_t60.effDrawB.a2 == 0xA402ULL       && g_t60.effDrawB.a3 == 0xA403ULL &&
           g_t60.instLightCb.calls == 1U    && g_t60.instLightCb.a1 == 0xA501ULL    && g_t60.instLightCb.a2 == 0xA502ULL    && g_t60.instLightCb.a3 == 0xA503ULL &&
           eng.GetMatCbSkippedCount() == 0ULL && eng.GetEffDrawSkippedCount() == 0ULL && eng.GetInstDrawSkippedCount() == 0ULL,
           "Test 60(B1): preview frame must passthrough all 5 hooks #21..#25 with exact args & 0 skips");

    // ---- PART B2: Non-Preview frame -> ALL 5 hooks (#21..#25) MUST skip on drawPass!=0,
    //               and MUST passthrough on drawPass==0 (and emitter mode==5 Effect_RenderTerget)! ----
    callMain(g_t60.fakeMain); // Frame 2 (<500ms): NON-PREVIEW frame!
    EXPECT(eng.IsRenderSkipQueuedThisTick(), "Test 60(B2): Frame 2 must be non-preview");
    alignas(16) std::uint8_t fakeCDrawScene[0x200]{};
    alignas(16) std::uint8_t fakeCDrawPass0[0x200]{};
    alignas(16) std::uint8_t fakeEmitterScene[0x300]{};
    alignas(16) std::uint8_t fakeEmitterPass0[0x300]{};
    *reinterpret_cast<std::uint32_t*>(fakeCDrawScene + 0x154U)   = 0x02U;             // drawPass = 2
    *reinterpret_cast<std::uint32_t*>(fakeCDrawPass0 + 0x154U)   = 0x00U;             // drawPass = 0 (sacred)
    *reinterpret_cast<std::uint32_t*>(fakeEmitterScene + 0x240U) = (0x01U << 27U);    // mode 1 -> drawPass = 5
    *reinterpret_cast<std::uint32_t*>(fakeEmitterPass0 + 0x240U) = (0x05U << 27U);    // mode 5 -> drawPass = 0 (Effect_RenderTerget)
    const auto cDrawScenePtr = reinterpret_cast<std::uintptr_t>(fakeCDrawScene);
    const auto cDrawPass0Ptr = reinterpret_cast<std::uintptr_t>(fakeCDrawPass0);
    const auto emScenePtr    = reinterpret_cast<std::uintptr_t>(fakeEmitterScene);
    const auto emPass0Ptr    = reinterpret_cast<std::uintptr_t>(fakeEmitterPass0);

    // 1. drawPass != 0 -> MUST skip all 5 hooks!
    callBaseMatCb(0xB101ULL, cDrawScenePtr, 0xB103ULL);
    callStMatCb(0xB201ULL, cDrawScenePtr, 0xB203ULL);
    callEffA(cDrawScenePtr, 0xB302ULL, emScenePtr);
    callEffB(cDrawScenePtr, 0xB402ULL, emScenePtr);
    callInstLight(0xB501ULL, cDrawScenePtr, 0xB503ULL);
    EXPECT(g_t60.baseModelMatCb.calls == 1U && g_t60.speedTreeMatCb.calls == 1U &&
           g_t60.effDrawA.calls == 1U && g_t60.effDrawB.calls == 1U && g_t60.instLightCb.calls == 1U &&
           eng.GetMatCbSkippedCount() == 2ULL && eng.GetEffDrawSkippedCount() == 2ULL && eng.GetInstDrawSkippedCount() == 1ULL,
           "Test 60(B2): non-preview drawPass!=0 must skip all 5 hooks #21..#25 (matCb=%llu eff=%llu inst=%llu)",
           static_cast<unsigned long long>(eng.GetMatCbSkippedCount()),
           static_cast<unsigned long long>(eng.GetEffDrawSkippedCount()),
           static_cast<unsigned long long>(eng.GetInstDrawSkippedCount()));

    // 2. drawPass == 0 (and emitter mode == 5) -> MUST passthrough all 5 hooks without incrementing skip counts!
    callBaseMatCb(0xC101ULL, cDrawPass0Ptr, 0xC103ULL);
    callStMatCb(0xC201ULL, cDrawPass0Ptr, 0xC203ULL);
    callEffA(cDrawScenePtr, 0xC302ULL, emPass0Ptr);
    callEffB(cDrawPass0Ptr, 0xC402ULL, emScenePtr);
    callInstLight(0xC501ULL, cDrawPass0Ptr, 0xC503ULL);
    EXPECT(g_t60.baseModelMatCb.calls == 2U && g_t60.speedTreeMatCb.calls == 2U &&
           g_t60.effDrawA.calls == 2U && g_t60.effDrawB.calls == 2U && g_t60.instLightCb.calls == 2U &&
           eng.GetMatCbSkippedCount() == 2ULL && eng.GetEffDrawSkippedCount() == 2ULL && eng.GetInstDrawSkippedCount() == 1ULL,
           "Test 60(B2b): non-preview drawPass==0 / Effect_RenderTerget MUST passthrough all 5 hooks #21..#25");

    // ---- PART A1: Hook #15 `InvokeGuiObjEffectDrawSEH` Push/PopThreadFastBypass ----
    // (1) Outside any FF-MT scope -> NO Push/Pop!
    callGuiEff(0x1000ULL, 0x2000ULL);
    EXPECT(g_t60.guiEffectCalls == 1U && g_t60.fastBypassPushCalls == 0U && g_t60.fastBypassPopCalls == 0U &&
           g_t60.guiObsFastBypass == 0 && g_t60.guiObsDepth == 0U,
           "Test 60(A1a): GuiObjEffectDraw outside FF-MT scope must NOT push fastBypass");

    // (2) Inside non-Render FF-MT scope (`SceneMove`) -> MUST NOT push fastBypass!
    g_t60.callGuiFromScene = true;
    callSceneMove(reinterpret_cast<std::uintptr_t>(fakeScene.data()));
    g_t60.callGuiFromScene = false;
    EXPECT(g_t60.guiEffectCalls == 2U && g_t60.fastBypassPushCalls == 0U && g_t60.fastBypassPopCalls == 0U &&
           g_t60.guiObsFastBypass == 0 && g_t60.guiObsDepth == 1U && tas::TasEngine::GetGuiObjEffectDrawDepthForTest() == 0U,
           "Test 60(A1b): GuiObjEffectDraw inside non-Render SceneMove scope must NOT push fastBypass!");

    // (3) Inside pure `RenderMove` FF-MT scope -> MUST push fastBypass (obs depth==1) & pop on normal exit!
    g_t60.callGuiFromRender = true;
    callRenderMove(reinterpret_cast<std::uintptr_t>(fakeRender.data()));
    EXPECT(g_t60.guiEffectCalls == 3U && g_t60.fastBypassPushCalls == 1U && g_t60.fastBypassPopCalls == 1U &&
           g_t60.fastBypassDepth == 0 && g_t60.guiObsFastBypass == 1 && g_t60.guiObsDepth == 1U &&
           tas::TasEngine::GetGuiObjEffectDrawDepthForTest() == 0U,
           "Test 60(A1c): GuiObjEffectDraw inside RenderMove must push/pop fastBypass cleanly!");

    // (4) SEH/C++ exception unwind inside RenderMove -> GuiObjEffectDraw MUST still pop fastBypass!
    g_t60.throwInGuiEffect = true;
    bool caughtGui = false;
    try { callRenderMove(reinterpret_cast<std::uintptr_t>(fakeRender.data())); } catch (int c) { caughtGui = (c == 0x6001); }
    g_t60.throwInGuiEffect  = false;
    g_t60.callGuiFromRender = false;
    EXPECT(caughtGui && g_t60.fastBypassPushCalls == 2U && g_t60.fastBypassPopCalls == 2U &&
           g_t60.fastBypassDepth == 0 && tas::TasEngine::GetGuiObjEffectDrawDepthForTest() == 0U &&
           eng.GetFfMtActiveScopeMaskForTest() == 0U &&
           *reinterpret_cast<const std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum) == 1U,
           "Test 60(A1d): exception inside RenderMove->GuiObjEffectDraw must unwind & pop fastBypass!");

    // ---- PART A2: `VfxUnitMoveTrampoline` (Line 19 VFX MT) Push/PopThreadFastBypass + SEH unwind ----
    const std::uint32_t pushBeforeL19 = g_t60.fastBypassPushCalls;
    g_t60.vfxMoveCalls        = 0U;
    g_t60.vfxDepthAllOne      = true;
    g_t60.vfxFastBypassAllOne = true;
    callMoveLine(g_t60.fakeUnit, 19U);
    EXPECT(g_t60.vfxMoveCalls == 18U && g_t60.vfxDepthAllOne && g_t60.vfxFastBypassAllOne &&
           g_t60.fastBypassPushCalls == pushBeforeL19 + 18U &&
           g_t60.fastBypassPopCalls == g_t60.fastBypassPushCalls &&
           g_t60.fastBypassDepth == 0 && tas::TasEngine::GetVfxUnitMoveDepthForTest() == 0U,
           "Test 60(A2a): MoveL19 VfxUnitMoveTrampoline must push/pop fastBypass for all 18 pure units!");

    // Throw on 3rd pure unit -> SEH __finally must pop fastBypass + restore depth/CC/useLock!
    g_t60.vfxMoveCalls      = 0U;
    g_t60.throwAtVfxUnitIdx = 2U;
    bool caughtVfx = false;
    try { callMoveLine(g_t60.fakeUnit, 19U); } catch (int c) { caughtVfx = (c == 0x6002); }
    g_t60.throwAtVfxUnitIdx = 0xFFFFFFFFU;
    EXPECT(caughtVfx && g_t60.vfxMoveCalls == 3U &&
           g_t60.fastBypassPushCalls == pushBeforeL19 + 21U &&
           g_t60.fastBypassPopCalls == g_t60.fastBypassPushCalls &&
           g_t60.fastBypassDepth == 0 && tas::TasEngine::GetVfxUnitMoveDepthForTest() == 0U &&
           fakeUnit[tas::addr::kOffUnitUseLock] == 0U &&
           *reinterpret_cast<const std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum) == 1U,
           "Test 60(A2b): exception inside VfxUnitMoveTrampoline must unwind & pop fastBypass cleanly!");

    // ---- PART C: Verify prof_last.txt emits fastBypass=on and extended skipHits[...] ----
    {
        std::string dumpPath, dumpBrief;
        EXPECT(eng.ProfDump(&dumpPath, &dumpBrief), "Test 60(C): ProfDump (v3.7) failed");
        std::FILE* pf = nullptr;
        EXPECT(::fopen_s(&pf, dumpPath.c_str(), "rb") == 0 && pf != nullptr, "Test 60(C): open prof_last.txt");
        std::string profTxt;
        if (pf) {
            char tmp[1024];
            std::size_t nr = 0U;
            while ((nr = std::fread(tmp, 1U, sizeof(tmp), pf)) > 0U) profTxt.append(tmp, nr);
            std::fclose(pf);
        }
        EXPECT(profTxt.find("fastBypass=on") != std::string::npos &&
               profTxt.find("skipHits[shadowCull=0,drawModel=0,netMove=0,matCb=2,effDraw=2,instDraw=1]") != std::string::npos,
               "Test 60(C): prof_last.txt missing fastBypass=on or extended skipHits!\n%s", profTxt.c_str());
        ::DeleteFileA(dumpPath.c_str());
    }

    // ---- PART A3: v3.6 Kernel Graceful Fallback (truncated structSize -> fastBypass=off, 0 Push/Pop calls) ----
    eng.SetUnitMoveLineTargetsForTest(nullptr, nullptr);
    eng.Shutdown();

    MhwRngHostApi hostV36 = host;
    hostV36.structSize = static_cast<std::uint32_t>(offsetof(MhwRngHostApi, PushThreadFastBypass));
    EXPECT(eng.Init(&hostV36, 60U), "Test 60(A3): Init (v3.6) failed");
    EXPECT(!eng.HasHostThreadFastBypass(), "Test 60(A3): v3.6 truncated structSize must report HasHostThreadFastBypass()==false");
    eng.SetUnitMoveLineTargetsForTest(&Mock_ExecuteJob60, &Mock_UnitGenericMove60);

    EXPECT(eng.StartPlay("t60_tape", false), "Test 60(A3): StartPlay failed");
    callMain(g_t60.fakeMain);
    EXPECT(eng.SetFfMode(tas::TasFfMode::RenderSkip, 500U), "Test 60(A3): SetFfMode");
    EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 60(A3): SetFastForward");
    callMain(g_t60.fakeMain);

    const std::uint32_t pushBeforeV36 = g_t60.fastBypassPushCalls;
    g_t60.callGuiFromRender = true;
    callRenderMove(reinterpret_cast<std::uintptr_t>(fakeRender.data()));
    g_t60.callGuiFromRender = false;
    g_t60.vfxMoveCalls   = 0U;
    g_t60.vfxDepthAllOne = true;
    callMoveLine(g_t60.fakeUnit, 19U);
    EXPECT(g_t60.fastBypassPushCalls == pushBeforeV36 && g_t60.fastBypassPopCalls == pushBeforeV36 &&
           g_t60.vfxMoveCalls == 18U && g_t60.vfxDepthAllOne && g_t60.guiObsDepth == 1U,
           "Test 60(A3): v3.6 kernel must never call Push/PopThreadFastBypass while keeping depth exemptions live!");
    {
        std::string dumpPath, dumpBrief;
        EXPECT(eng.ProfDump(&dumpPath, &dumpBrief), "Test 60(A3): ProfDump (v3.6) failed");
        std::FILE* pf = nullptr;
        EXPECT(::fopen_s(&pf, dumpPath.c_str(), "rb") == 0 && pf != nullptr, "Test 60(A3): open prof_last.txt");
        std::string profTxt;
        if (pf) {
            char tmp[1024];
            std::size_t nr = 0U;
            while ((nr = std::fread(tmp, 1U, sizeof(tmp), pf)) > 0U) profTxt.append(tmp, nr);
            std::fclose(pf);
        }
        EXPECT(profTxt.find("fastBypass=off") != std::string::npos,
               "Test 60(A3): prof_last.txt must emit fastBypass=off on v3.6 kernel!\n%s", profTxt.c_str());
        ::DeleteFileA(dumpPath.c_str());
    }

    eng.SetUnitMoveLineTargetsForTest(nullptr, nullptr);
    eng.Shutdown();
    ::DeleteFileA(iniPath.c_str());
    ::DeleteFileA((tasDir + "\\t60_tape.mtas").c_str());
    ::DeleteFileA((tasDir + "\\t60_tape.fp.bin").c_str());

    std::printf("[PASS] Test 60: Phase-3 Wave 2 MIRA v3.7 Push/PopThreadFastBypass (Render-only + VFX MT + SEH unwind + v3.6 fallback) & Hooks #21..#25 non-preview skips verified!\n");
    return true;
}
