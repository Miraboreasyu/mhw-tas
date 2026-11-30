// ============================================================================
//  Shared Test 52 FF-MT State & Observer Helpers
// ============================================================================
#include "test_t52_helpers.h"

// ---- Test 52: Deterministic Scope-MT Fast-Forward (Tier 1a/1b, Patch P1, Hooks #9..#15,
//               Snow/GUI-Effect Exemption, Foreign-Thread RNG Tripwire, INI Persistence & MoveLine DTI Census) ----
Test52State g_t52{};

MhwRngHookHandle __fastcall Mock_RegisterGlobalObserver52(MhwRngPluginId /*ownerId*/,
                                                          std::uint32_t rvaFilterOrZero,
                                                          std::uint32_t sourceKindMask,
                                                          MhwRngObserverFn fn,
                                                          void* userData) {
    if (g_t52.failNextObsReg) {
        ++g_t52.obsRegFailCount;
        return kMhwRngInvalidHandle;
    }
    g_t52.regObsFn   = fn;
    g_t52.regObsUser = userData;
    g_t52.regObsRva  = rvaFilterOrZero;
    g_t52.regObsMask = sourceKindMask;
    ++g_t52.obsRegCount;
    return 5201U;
}

void __fastcall Mock_UnregisterGlobalObserver52(MhwRngPluginId /*ownerId*/, MhwRngHookHandle handle) {
    if (handle == 5201U) {
        g_t52.regObsFn   = nullptr;
        g_t52.regObsUser = nullptr;
        ++g_t52.obsUnregCount;
    }
}

void __fastcall Observe_GuiObjEffectDraw52(std::uintptr_t guiObjEffect, std::uintptr_t guiDrawCtx) {
    g_t52.lastGuiEffectSelf = guiObjEffect;
    g_t52.lastGuiEffectCtx  = guiDrawCtx;
    auto& eng = tas::TasEngine::Instance();
    const std::uint32_t mode = g_t52.guiEffectMode;
    if (mode == 0U) {
        g_t52.obsGuiEffectDepth0 = tas::TasEngine::GetGuiObjEffectDrawDepthForTest();
        return;
    }
    if (mode == 1U) {
        const std::uint32_t d1 = tas::TasEngine::GetGuiObjEffectDrawDepthForTest();
        // Exercise nested Hook #15 re-entry (depth 1 -> 2 -> 1)
        g_t52.guiEffectMode = 2U;
        const auto callGuiEffect = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uintptr_t)>(
            g_t52.fakeExeBase + tas::addr::kRvaGuiObjEffectDraw);
        callGuiEffect(guiObjEffect + 0x10U, guiDrawCtx + 0x20U);
        g_t52.guiEffectMode = 1U;
        const std::uint32_t d1After = tas::TasEngine::GetGuiObjEffectDrawDepthForTest();
        g_t52.guiEffectNestedOk = g_t52.guiEffectNestedOk && (d1 == 1U) && (d1After == 1U);

        // Draw ALL 6 MtRandom family source kinds (1..6) on arbitrary/live VFX RVAs
        struct VfxCase { std::uint32_t rva; std::uint32_t origRva; MhwRngSourceKind src; };
        static constexpr VfxCase kCases[6] = {
            { 0x02634334U, 0x02634334U, kMhwRngSrcMtNrandGlobal  }, // nEffect node ctor
            { 0x02686B89U, 0x02686B89U, kMhwRngSrcMtNrandPrivate }, // nEffect module private nrand
            { 0x02686B75U, 0x02396F2DU, kMhwRngSrcMtCtorSeed     }, // Live Ancient Forest hit!
            { 0x02691111U, 0x02691111U, kMhwRngSrcMtCtorDefault  },
            { 0x02692222U, 0x02692222U, kMhwRngSrcMtSrand        },
            { 0x02693333U, 0x02693333U, kMhwRngSrcMtSphere       }
        };
        for (const VfxCase& c : kCases) {
            MhwRngDrawContext vfxCtx{};
            vfxCtx.callSiteRva   = c.rva;
            vfxCtx.origReturnRva = c.origRva;
            vfxCtx.sourceKind    = c.src;
            eng.SimulateGlobalRngObserverForTest(&vfxCtx);
        }
        return;
    }
    if (mode == 2U) {
        g_t52.guiEffectNestedOk = (tas::TasEngine::GetGuiObjEffectDrawDepthForTest() == 2U);
        return;
    }
    if (mode == 3U) {
        if (tas::TasEngine::GetGuiObjEffectDrawDepthForTest() == 1U) {
            throw 0x5253;
        }
        return;
    }
    if (mode == 4U) {
        // Non-MtRandom source kind (std::_Random_device = 7) inside Hook #15 + Render MUST STILL TRIP!
        MhwRngDrawContext badSrcCtx{};
        badSrcCtx.callSiteRva   = 0x02686B75U;
        badSrcCtx.origReturnRva = 0x02396F2DU;
        badSrcCtx.sourceKind    = kMhwRngSrcStdRandomDevice;
        eng.SimulateGlobalRngObserverForTest(&badSrcCtx);
        return;
    }
    if (mode == 5U) {
        // Inside Hook #15 (depth == 1) with src=1, called from non-Render scope (Scene/UnitV50) -> MUST TRIP!
        MhwRngDrawContext ctx{};
        ctx.callSiteRva   = 0x02634334U;
        ctx.origReturnRva = 0x02634334U;
        ctx.sourceKind    = kMhwRngSrcMtNrandGlobal;
        eng.SimulateGlobalRngObserverForTest(&ctx);
        return;
    }
}

void __fastcall Observe_RenderMove52(std::uintptr_t /*sMhRender*/) {
    g_t52.obsRenderCC = *reinterpret_cast<const std::uint32_t*>(g_t52.fakeMain + tas::addr::kOffMainThreadNum);
    g_t52.obsRenderD0 = *reinterpret_cast<const std::uint32_t*>(g_t52.fakeMain + tas::addr::kOffMainRequestThreadNum);
    if (g_t52.raiseInScene) {
        throw 0x5252;
    }
    const auto callGuiEffect = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uintptr_t)>(
        g_t52.fakeExeBase + tas::addr::kRvaGuiObjEffectDraw);
    if (g_t52.runRenderVfxTest) {
        auto& eng = tas::TasEngine::Instance();
        // 1. Worker enters Hook #15 under Render: ALL 6 MtRandom kinds (1..6) exempted, nested depth 1->2->1->0,
        //    SEH unwind restores depth==0, and subsequent draw with depth==0 MUST trip!
        std::thread vfxOkThr([&]() {
            g_t52.guiEffectNestedOk = false;
            g_t52.guiEffectMode     = 1U;
            callGuiEffect(0x11112222U, 0x33334444U);
            const std::uint32_t depthAfterOk = tas::TasEngine::GetGuiObjEffectDrawDepthForTest();
            const tas::FfMtStatusSnapshot afterVfxOk = eng.GetFfMtStatusSnapshot();
            g_t52.renderVfxExemptOk =
                g_t52.guiEffectNestedOk &&
                (depthAfterOk == 0U) &&
                !afterVfxOk.tripwireTripped &&
                afterVfxOk.activeThisTick &&
                (afterVfxOk.exemptVfxHits == 6ULL);

            // 2. SEH exception unwind inside Hook #15 MUST restore g_guiObjEffectDrawDepth == 0!
            g_t52.guiEffectMode = 3U;
            bool caught = false;
            try {
                callGuiEffect(0x55556666U, 0x77778888U);
            } catch (int code) {
                caught = (code == 0x5253);
            }
            g_t52.guiEffectMode = 0U;
            g_t52.renderVfxSehOk = caught && (tas::TasEngine::GetGuiObjEffectDrawDepthForTest() == 0U);

            // 3. Draw on same thread OUTSIDE Hook #15 (depth == 0) under Render MUST trip!
            MhwRngDrawContext noHookCtx{};
            noHookCtx.callSiteRva   = 0x02634334U;
            noHookCtx.origReturnRva = 0x02634334U;
            noHookCtx.sourceKind    = kMhwRngSrcMtNrandGlobal;
            eng.SimulateGlobalRngObserverForTest(&noHookCtx);
            const tas::FfMtStatusSnapshot afterNoHook = eng.GetFfMtStatusSnapshot();
            g_t52.renderVfxNoHookOk =
                afterNoHook.tripwireTripped &&
                !afterNoHook.activeThisTick &&
                (afterNoHook.tripwireRva == 0x02634334U) &&
                (afterNoHook.tripwireSrcKind == static_cast<std::uint32_t>(kMhwRngSrcMtNrandGlobal)) &&
                afterNoHook.tripDiag.valid &&
                (afterNoHook.tripDiag.scopeMask == tas::FfMtScopeBit(tas::kFfMtScopeRenderMove)) &&
                (afterNoHook.exemptVfxHits == 6ULL);
        });
        vfxOkThr.join();
    }
    if (g_t52.runRenderBadSrcTest) {
        auto& eng = tas::TasEngine::Instance();
        // 4. Inside Hook #15 under Render, non-MtRandom src=7 (std::_Random_device) MUST STILL trip!
        std::thread vfxBadSrcThr([&]() {
            g_t52.guiEffectMode = 4U;
            callGuiEffect(0x12340000U, 0x56780000U);
            g_t52.guiEffectMode = 0U;
            const std::uint32_t depthAfter = tas::TasEngine::GetGuiObjEffectDrawDepthForTest();
            const tas::FfMtStatusSnapshot afterBadSrc = eng.GetFfMtStatusSnapshot();
            g_t52.renderVfxWrongSrcOk =
                (depthAfter == 0U) &&
                afterBadSrc.tripwireTripped &&
                !afterBadSrc.activeThisTick &&
                (afterBadSrc.tripwireRva == 0x02686B75U) &&
                (afterBadSrc.tripwireSrcKind == static_cast<std::uint32_t>(kMhwRngSrcStdRandomDevice)) &&
                afterBadSrc.tripDiag.valid &&
                (afterBadSrc.tripDiag.scopeMask == tas::FfMtScopeBit(tas::kFfMtScopeRenderMove)) &&
                (afterBadSrc.exemptVfxHits == 6ULL);
        });
        vfxBadSrcThr.join();
    }
}

std::uint8_t __fastcall Observe_UmbraShadow52(std::uintptr_t sUmbra, std::uintptr_t /*cam*/, std::uintptr_t /*sh*/) {
    g_t52.obsShadowActive = *reinterpret_cast<const std::uint32_t*>(sUmbra + tas::addr::kOffUmbraActiveThreads);
    return 0x5AU;
}

std::uint8_t __fastcall Observe_UmbraCamera52(std::uintptr_t sUmbra, std::uintptr_t /*cam*/) {
    g_t52.obsCameraActive = *reinterpret_cast<const std::uint32_t*>(sUmbra + tas::addr::kOffUmbraActiveThreads);
    return 0xA5U;
}

void __fastcall Observe_SceneMove52(std::uintptr_t /*sMhScene*/) {
    g_t52.obsSceneCC = *reinterpret_cast<const std::uint32_t*>(g_t52.fakeMain + tas::addr::kOffMainThreadNum);
    g_t52.obsSceneD0 = *reinterpret_cast<const std::uint32_t*>(g_t52.fakeMain + tas::addr::kOffMainRequestThreadNum);
    if (g_t52.runTripwireTest) {
        auto& eng = tas::TasEngine::Instance();
        // 1. Main-thread RNG draw on arbitrary RVA MUST NOT trip tripwire
        MhwRngDrawContext mainCtx{};
        mainCtx.callSiteRva = 0x01112222U;
        mainCtx.sourceKind  = kMhwRngSrcMtNrandGlobal;
        eng.SimulateGlobalRngObserverForTest(&mainCtx);
        g_t52.tripwireMainOk = !eng.IsFfMtTripwireTripped() && eng.IsFfMtActive();

        // 2. Foreign-thread RNG draw on verified Hoarfrost Reach snow RVA MUST be exempted
        std::thread snowThr([&]() {
            MhwRngDrawContext snowCtx{};
            snowCtx.callSiteRva = 0x023EE001U;
            snowCtx.sourceKind  = kMhwRngSrcMtNrandPrivate;
            eng.SimulateGlobalRngObserverForTest(&snowCtx);
        });
        snowThr.join();
        const tas::FfMtStatusSnapshot afterSnow = eng.GetFfMtStatusSnapshot();
        g_t52.tripwireSnowOk = !afterSnow.tripwireTripped && afterSnow.activeThisTick && (afterSnow.exemptSnowHits == 1ULL);

        // 3. Foreign-thread RNG draw on unexempted RVA MUST immediately trip, disable FF-MT,
        //    and capture 1-shot lock-free scopeMask/workerIdx/CC/D0/stack diagnostic.
        const std::uint32_t obsScopeMask = eng.GetFfMtActiveScopeMaskForTest();
        std::uint32_t badTid = 0U;
        std::thread badThr([&]() {
            badTid = static_cast<std::uint32_t>(::GetCurrentThreadId());
            // Plant this worker's real TID into fake sMain worker slot #2 to verify workerIdx match
            auto* slot2Tid = reinterpret_cast<std::uint32_t*>(
                g_t52.fakeMain + 2U * tas::addr::kMainWorkerSlotStride + tas::addr::kOffMainWorkerThreadIdOff);
            const std::uint32_t savedSlot2Tid = *slot2Tid;
            *slot2Tid = badTid;
            MhwRngDrawContext badCtx{};
            badCtx.callSiteRva   = 0x01ABCDEFU;
            badCtx.origReturnRva = 0x01ABCDEFU;
            badCtx.sourceKind    = kMhwRngSrcMtNrandGlobal;
            eng.SimulateGlobalRngObserverForTest(&badCtx);
            *slot2Tid = savedSlot2Tid;
        });
        badThr.join();
        const tas::FfMtStatusSnapshot afterBad = eng.GetFfMtStatusSnapshot();
        g_t52.tripwireBadOk = afterBad.tripwireTripped &&
                              (afterBad.tripwireRva == 0x01ABCDEFU) &&
                              !afterBad.activeThisTick;
        g_t52.tripwireDiagStr = eng.FormatFfMtTripDiag(afterBad.tripDiag, /*resolveNonExeModules=*/true);
        g_t52.tripwireDiagOk =
            (obsScopeMask == tas::FfMtScopeBit(tas::kFfMtScopeSceneMove)) &&
            afterBad.tripDiag.valid &&
            (afterBad.tripDiag.scopeMask == tas::FfMtScopeBit(tas::kFfMtScopeSceneMove)) &&
            (afterBad.tripDiag.scopeDepth == 1U) &&
            (afterBad.tripDiag.rva == 0x01ABCDEFU) &&
            (afterBad.tripDiag.origRva == 0x01ABCDEFU) &&
            (afterBad.tripDiag.srcKind == static_cast<std::uint32_t>(kMhwRngSrcMtNrandGlobal)) &&
            (afterBad.tripDiag.tid == badTid) &&
            (afterBad.tripDiag.mainTid != 0U) &&
            (afterBad.tripDiag.mainTid != badTid) &&
            (afterBad.tripDiag.mainThreadsCC == 6U) &&
            (afterBad.tripDiag.mainThreadsD0 == 1U) &&
            (afterBad.tripDiag.workerIdx == 2U) &&
            (afterBad.tripDiag.frameCount >= 1U) &&
            (afterBad.tripDiag.frameCount <= tas::kFfMtMaxTripFrames) &&
            (g_t52.tripwireDiagStr.find("scope=0x08(Scene)") != std::string::npos) &&
            (g_t52.tripwireDiagStr.find("workerIdx=2") != std::string::npos) &&
            (g_t52.tripwireDiagStr.find("sMain[CC=6,D0=1]") != std::string::npos) &&
            (g_t52.tripwireDiagStr.find("stack[") != std::string::npos);
    }
    if (g_t52.runSceneVfxTripTest) {
        auto& eng = tas::TasEngine::Instance();
        const std::uint64_t prevVfx = eng.GetFfMtStatusSnapshot().exemptVfxHits;
        const auto callGuiEffect = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uintptr_t)>(
            g_t52.fakeExeBase + tas::addr::kRvaGuiObjEffectDraw);
        std::thread sceneVfxThr([&]() {
            // Even when worker is INSIDE Hook #15 (depth == 1), scope==Scene MUST trip!
            g_t52.guiEffectMode = 5U;
            callGuiEffect(0xA001U, 0xB001U);
            g_t52.guiEffectMode = 0U;
        });
        sceneVfxThr.join();
        const tas::FfMtStatusSnapshot after = eng.GetFfMtStatusSnapshot();
        g_t52.sceneVfxTripOk =
            after.tripwireTripped &&
            !after.activeThisTick &&
            (after.tripwireRva == 0x02634334U) &&
            (after.tripwireSrcKind == static_cast<std::uint32_t>(kMhwRngSrcMtNrandGlobal)) &&
            (after.exemptVfxHits == prevVfx) &&
            after.tripDiag.valid &&
            (after.tripDiag.scopeMask == tas::FfMtScopeBit(tas::kFfMtScopeSceneMove));
    }
}

void __fastcall Observe_SpeedTree52(std::uintptr_t /*sMhSpeedTree*/) {
    g_t52.obsSpeedTreeCC = *reinterpret_cast<const std::uint32_t*>(g_t52.fakeMain + tas::addr::kOffMainThreadNum);
    if (g_t52.runSpeedTreeVfxTripTest) {
        auto& eng = tas::TasEngine::Instance();
        const std::uint64_t prevVfx = eng.GetFfMtStatusSnapshot().exemptVfxHits;
        const auto callGuiEffect = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uintptr_t)>(
            g_t52.fakeExeBase + tas::addr::kRvaGuiObjEffectDraw);
        std::thread stVfxThr([&]() {
            // Even when worker is INSIDE Hook #15 (depth == 1), scope==SpeedTree MUST trip!
            g_t52.guiEffectMode = 5U;
            callGuiEffect(0xA002U, 0xB002U);
            g_t52.guiEffectMode = 0U;
        });
        stVfxThr.join();
        const tas::FfMtStatusSnapshot after = eng.GetFfMtStatusSnapshot();
        g_t52.speedTreeVfxTripOk =
            after.tripwireTripped &&
            !after.activeThisTick &&
            (after.tripwireRva == 0x02634334U) &&
            (after.tripwireSrcKind == static_cast<std::uint32_t>(kMhwRngSrcMtNrandGlobal)) &&
            (after.exemptVfxHits == prevVfx) &&
            after.tripDiag.valid &&
            (after.tripDiag.scopeMask == tas::FfMtScopeBit(tas::kFfMtScopeSpeedTree));
    }
}


