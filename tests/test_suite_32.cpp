// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 32
// ============================================================================
#include "test_t52_helpers.h"

bool Test_DeterministicScopeMtFfAndMoveLineCensus() {
    if (!Test52_Parts1And2()) return false;
    // 3. Full synthetic 16-hook TasEngine integration: Hooks #9..#15, SEH restore,
    //    uWaterWave dynamic exclusion, snow/GUI-effect exemption vs tripwire, INI persistence, Patch P1 lifecycle,
    //    and [D] MOVELINE DTI CENSUS capture + formatting
    {
        g_t52 = Test52State{};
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
        EXPECT(fakeExe != nullptr, "Test 52(3): VirtualAlloc reserve failed");
        if (!fakeExe) return false;
        struct FreeExe52 { void* p; ~FreeExe52() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } fe52{ fakeExe };

        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
        const auto exeEnd  = exeBase + kFakeExeSize;
        g_t52.fakeExeBase  = exeBase;
        auto commitPage = [&](std::uintptr_t va, DWORD prot) -> bool {
            return ::VirtualAlloc(reinterpret_cast<void*>(va & ~0xFFFULL), 4096U, MEM_COMMIT, prot) != nullptr;
        };

        // Commit Patch P1 page & populate exact vanilla 16B
        EXPECT(commitPage(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask, PAGE_EXECUTE_READWRITE),
               "Test 52(3): commit Patch P1 page");
        std::memcpy(reinterpret_cast<void*>(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask),
                    tas::addr::kPatchP1OrigBytes, 16U);

        // Commit singleton pointer pages
        EXPECT(commitPage(exeBase + tas::addr::kRvaSMhMainPtr, PAGE_READWRITE), "Test 52(3): commit sMhMain ptr");
        EXPECT(commitPage(exeBase + tas::addr::kRvaSMhUnitPtr, PAGE_READWRITE), "Test 52(3): commit sMhUnit ptr");
        EXPECT(commitPage(exeBase + tas::addr::kRvaSMhRenderPtr, PAGE_READWRITE), "Test 52(3): commit sMhRender ptr");

        // Emit synthetic hook stubs (#0..#8 simple ret epilogues; #9..#15 invoke C++ observers!)
        struct SynthStub52 { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
        const SynthStub52 kBaseStubs[9] = {
            { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
            { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }
        };
        for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
            const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
            const std::uintptr_t site = exeBase + sp.rva;
            EXPECT(commitPage(site, PAGE_EXECUTE_READWRITE), "Test 52(3): commit hook %zu", i);
            std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
            auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
            if (i < 9U) {
                std::memcpy(tail, kBaseStubs[i].epilogue, kBaseStubs[i].epilogueLen);
            } else if (i == tas::addr::kHookSMhRenderMove || i == tas::addr::kHookSMhSpeedTreeMove ||
                       i == tas::addr::kHookUmbraCameraCull) {
                // Prologue leaves RSP untouched -> direct tail-jump `mov rax, imm64; jmp rax`
                // so x64 SEH / C++ unwind sees ONLY real .pdata frames on the call stack!
                const std::uint64_t cb =
                    (i == tas::addr::kHookSMhRenderMove)
                        ? reinterpret_cast<std::uint64_t>(&Observe_RenderMove52)
                        : ((i == tas::addr::kHookSMhSpeedTreeMove)
                               ? reinterpret_cast<std::uint64_t>(&Observe_SpeedTree52)
                               : reinterpret_cast<std::uint64_t>(&Observe_UmbraCamera52));
                std::uint8_t code[12] = {
                    0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,             // mov rax, imm64
                    0xFF, 0xE0                                      // jmp rax
                };
                std::memcpy(code + 2U, &cb, 8U);
                std::memcpy(tail, code, 12U);
            } else if (i == tas::addr::kHookUmbraShadowCull) {
                // Prologue pushed rbx, rsi, r13 (24B -> RSP is 16B aligned) -> sub rsp,0x20; call; add rsp,0x20; pops; ret
                const std::uint64_t cb = reinterpret_cast<std::uint64_t>(&Observe_UmbraShadow52);
                std::uint8_t code[28] = {
                    0x48, 0x83, 0xEC, 0x20,
                    0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,
                    0xFF, 0xD0,
                    0x48, 0x83, 0xC4, 0x20,
                    0x41, 0x5D, 0x5E, 0x5B, 0xC3
                };
                std::memcpy(code + 6U, &cb, 8U);
                std::memcpy(tail, code, 25U);
            } else if (i == tas::addr::kHookSMhSceneMove) {
                // Prologue already did `sub rsp, 0x38` (RSP 16B aligned, 0x38 shadow+local) -> call; add rsp,0x38; ret
                const std::uint64_t cb = reinterpret_cast<std::uint64_t>(&Observe_SceneMove52);
                std::uint8_t code[20] = {
                    0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,
                    0xFF, 0xD0,
                    0x48, 0x83, 0xC4, 0x38,
                    0xC3
                };
                std::memcpy(code + 2U, &cb, 8U);
                std::memcpy(tail, code, 17U);

            } else if (i == tas::addr::kHookGuiObjEffectDraw) {
                // Prologue pushed rbp, rbx, rsi, rdi (5B: 40 55 53 56 57). Undo pushes to restore exact caller
                // RSP then tail-jump `mov rax, imm64; jmp rax` so SEH unwind through InvokeGuiObjEffectDrawSEH
                // sees ONLY real .pdata frames!
                const std::uint64_t cb = reinterpret_cast<std::uint64_t>(&Observe_GuiObjEffectDraw52);
                std::uint8_t code[16] = {
                    0x5F, 0x5E, 0x5B, 0x5D,                         // pop rdi; pop rsi; pop rbx; pop rbp
                    0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,             // mov rax, imm64
                    0xFF, 0xE0                                      // jmp rax
                };
                std::memcpy(code + 6U, &cb, 8U);
                std::memcpy(tail, code, 16U);
            } else if (i == tas::addr::kHookUmbraShadowCull2) {
                const std::uint8_t ep[3] = { 0xB0, 0x01, 0xC3 };
                std::memcpy(tail, ep, sizeof(ep));
            } else if (i == tas::addr::kHookBaseModelDrawModel ||
                       i == tas::addr::kHookSMhInstancingV50 ||
                       i == tas::addr::kHookNetworkMove) {
                tail[0] = 0xC3U;
            } else if (i == tas::addr::kHookUnitMoveLine) {
                const std::uint8_t ep[6] = { 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0xC3 };
                std::memcpy(tail, ep, sizeof(ep));
            } else if (i == tas::addr::kHookBaseModelMatCb) {
                const std::uint8_t ep[3] = { 0x5F, 0x5D, 0xC3 };
                std::memcpy(tail, ep, sizeof(ep));
            } else if (i == tas::addr::kHookSpeedTreeMatCb ||
                       i == tas::addr::kHookEffEmitterDrawA ||
                       i == tas::addr::kHookEffEmitterDrawB ||
                       i == tas::addr::kHookInstancingLightCb) {
                tail[0] = 0xC3U;
            } else if (i == tas::addr::kHookSMhWwiseManagerMove) {
                const std::uint8_t ep[8] = { 0x48, 0x83, 0xC4, 0x68, 0x41, 0x5D, 0x5E, 0xC3 };
                std::memcpy(tail, ep, sizeof(ep));
            } else if (i == tas::addr::kHookWwiseQueue1Push) {
                const std::uint8_t ep[3] = { 0xB0, 0x01, 0xC3 };
                std::memcpy(tail, ep, sizeof(ep));
            }
        }

        // Fake sMhMain (sized to 0xA0000 to hold live worker slots at +0x9E8F0 + i*0x48!),
        // sMhScene (+0xE948), sUmbra (+0x30A358..+0x30A41C), sMhUnit (+0x4A58)
        std::vector<std::uint8_t> fakeMain(0xA0000U, 0U);
        std::vector<std::uint8_t> fakeScene(0xF000U, 0U);
        std::vector<std::uint8_t> fakeUmbra(0x310000U, 0U);
        std::vector<std::uint8_t> fakeUnit(0x5000U, 0U);
        std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
        alignas(16) std::uint64_t fakeEventBoxes[32]{};
        alignas(16) std::uint64_t fakeUmbraWorkers[4]{ 1ULL, 2ULL, 3ULL, 4ULL };

        g_t52.fakeMain  = reinterpret_cast<std::uintptr_t>(fakeMain.data());
        g_t52.fakeUmbra = reinterpret_cast<std::uintptr_t>(fakeUmbra.data());
        g_t52.fakeUnit  = reinterpret_cast<std::uintptr_t>(fakeUnit.data());

        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)   = g_t52.fakeMain;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhUnitPtr)   = g_t52.fakeUnit;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr) = reinterpret_cast<std::uintptr_t>(fakeRender.data());

        // Populate realistic Win32 CreateThread HANDLEs (< 0x10000, 4-byte aligned, e.g. 0x104, 0x108...)
        // matching real MHW 15.23 `sMain::executeJob @ 0x14225E8B4..0x14225E940` & worker proc @ 0x14225F2C3!
        auto setLiveMainWorkers = [&](std::uint32_t workerCount) {
            for (std::uint32_t i = 1U; i <= tas::addr::kMainWorkerSlotMax; ++i) {
                const std::uintptr_t slotBase = static_cast<std::uintptr_t>(i) * tas::addr::kMainWorkerSlotStride;
                const bool alive = (i <= workerCount);
                // Intentionally use small 4-byte aligned Win32 HANDLEs (< 0x10000, NEVER IsUserPtr!)
                *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerSlotBase) =
                    alive ? static_cast<std::uintptr_t>(0x100U + i * 4U) : 0U;
                *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerThreadIdOff) =
                    alive ? (4000U + i) : 0U;
                *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerEventBoxOff) =
                    alive ? reinterpret_cast<std::uintptr_t>(&fakeEventBoxes[i % 32U]) : 0U;
                *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerIndexOff) =
                    alive ? i : 0U;
                *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerActiveOff) =
                    alive ? 1U : 0U;
                *reinterpret_cast<std::uint8_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerShutdownOff) = 0U;
            }
        };
        setLiveMainWorkers(11U); // 1 main + 11 workers = 12 total threads

        *reinterpret_cast<std::uint8_t*>(fakeMain.data() + tas::addr::kOffMainThreadsCreated)   = 1U;
        *reinterpret_cast<std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum)       = 12U;
        *reinterpret_cast<std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainRequestThreadNum)= 12U;
        *reinterpret_cast<float*>(fakeMain.data() + tas::addr::kOffMainFpsLimit)                = 60.0f;
        for (std::uint32_t j = 0U; j < tas::kFfMtMaxUmbraThreads; ++j) {
            *reinterpret_cast<std::uintptr_t*>(fakeUmbra.data() + tas::addr::kOffUmbraWorkerSlots +
                                               static_cast<std::uintptr_t>(j) * sizeof(std::uintptr_t)) =
                reinterpret_cast<std::uintptr_t>(&fakeUmbraWorkers[j]);
        }
        *reinterpret_cast<std::uint32_t*>(fakeUmbra.data() + tas::addr::kOffUmbraActiveThreads) = 1U;
        *reinterpret_cast<std::uint32_t*>(fakeUmbra.data() + tas::addr::kOffUmbraMaxThreads)    = 4U;
        *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + tas::addr::kOffUnitMoveLineCount)   = 40U;
        *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + tas::addr::kOffUnitParallelThresholdUs) = 500U;

        // Synthetic units on Line 15, Line 34, and Line 21 (for both Hook #14 uWaterWave exclusion AND census!)
        void* dtiExecPage = ::VirtualAlloc(nullptr, 4096U, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        EXPECT(dtiExecPage != nullptr, "Test 52(3): alloc dtiExecPage");
        struct FreeDti52 { void* p; ~FreeDti52() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } fdti52{ dtiExecPage };
        auto* dtiCode = static_cast<std::uint8_t*>(dtiExecPage);

        // Place 3 MtDTI structs inside dtiExecPage + 0x800 so `lea rax, [rip+disp32]; ret` reaches them directly!
        struct FakeDti { std::uintptr_t vft; const char* name; };
        auto* dtiAnimal  = reinterpret_cast<FakeDti*>(dtiCode + 0x800U);
        auto* dtiGimmick = reinterpret_cast<FakeDti*>(dtiCode + 0x820U);
        auto* dtiFoliage = reinterpret_cast<FakeDti*>(dtiCode + 0x840U);
        dtiAnimal->name  = "uAnimalInstance";
        dtiGimmick->name = "uGimmickModel";
        dtiFoliage->name = "uFoliageProp";

        // getDti stub 0 @ +0x00: `48 8D 05 disp32 C3` (real MT Framework lea rax,[rip+disp]; ret)
        const std::int32_t dispAnimal = static_cast<std::int32_t>(
            reinterpret_cast<std::intptr_t>(dtiAnimal) - reinterpret_cast<std::intptr_t>(dtiCode + 7U));
        dtiCode[0] = 0x48U; dtiCode[1] = 0x8DU; dtiCode[2] = 0x05U;
        std::memcpy(dtiCode + 3U, &dispAnimal, 4U);
        dtiCode[7] = 0xC3U;

        // getDti stub 1 @ +0x20: `48 B8 imm64 C3` (mov rax, imm64; ret)
        const std::uint64_t gimPtr = reinterpret_cast<std::uint64_t>(dtiGimmick);
        dtiCode[0x20] = 0x48U; dtiCode[0x21] = 0xB8U;
        std::memcpy(dtiCode + 0x22, &gimPtr, 8U);
        dtiCode[0x2A] = 0xC3U;

        // getDti stub 2 @ +0x40: `48 8D 05 disp32 C3` -> dtiFoliage
        const std::int32_t dispFoliage = static_cast<std::int32_t>(
            reinterpret_cast<std::intptr_t>(dtiFoliage) - reinterpret_cast<std::intptr_t>(dtiCode + 0x47U));
        dtiCode[0x40] = 0x48U; dtiCode[0x41] = 0x8DU; dtiCode[0x42] = 0x05U;
        std::memcpy(dtiCode + 0x43, &dispFoliage, 4U);
        dtiCode[0x47] = 0xC3U;

        std::uintptr_t vftAnimal[12]{};
        vftAnimal[4] = reinterpret_cast<std::uintptr_t>(dtiCode + 0x00U);
        vftAnimal[9] = exeBase + tas::addr::kRvaAnimalInstMove;
        std::uintptr_t vftGimmick[12]{};
        vftGimmick[4] = reinterpret_cast<std::uintptr_t>(dtiCode + 0x20U);
        vftGimmick[9] = exeBase + tas::addr::kRvaMhModelMove;
        std::uintptr_t vftFoliage[12]{};
        vftFoliage[4] = reinterpret_cast<std::uintptr_t>(dtiCode + 0x40U);
        std::uintptr_t vftUnknown[12]{};

        std::vector<std::uint8_t> colA(0x200U, 0U), colB(0x200U, 0U), colC(0x200U, 0U);
        *reinterpret_cast<std::uint8_t*>(colA.data() + tas::addr::kOffObjCollActiveFlag) = 1U;
        *reinterpret_cast<std::uint32_t*>(colA.data() + tas::addr::kOffObjCollNodeCount) = 3U;
        *reinterpret_cast<std::uint8_t*>(colB.data() + tas::addr::kOffObjCollActiveFlag) = 0U; // inactive!
        *reinterpret_cast<std::uint32_t*>(colB.data() + tas::addr::kOffObjCollNodeCount) = 5U;
        *reinterpret_cast<std::uint8_t*>(colC.data() + tas::addr::kOffObjCollActiveFlag) = 1U;
        *reinterpret_cast<std::uint32_t*>(colC.data() + tas::addr::kOffObjCollNodeCount) = 2U;

        std::vector<std::uint8_t> u15_0(0x900U, 0U), u15_1(0x900U, 0U), u15_2(0x900U, 0U), u15_3(0x100U, 0U);
        *reinterpret_cast<std::uintptr_t*>(u15_0.data()) = reinterpret_cast<std::uintptr_t>(vftAnimal);
        *reinterpret_cast<std::uintptr_t*>(u15_0.data() + tas::addr::kOffAnimalInstColl) = reinterpret_cast<std::uintptr_t>(colA.data());
        *reinterpret_cast<std::uintptr_t*>(u15_0.data() + tas::addr::kOffUnitNext)       = reinterpret_cast<std::uintptr_t>(u15_1.data());

        *reinterpret_cast<std::uintptr_t*>(u15_1.data()) = reinterpret_cast<std::uintptr_t>(vftAnimal);
        *reinterpret_cast<std::uintptr_t*>(u15_1.data() + tas::addr::kOffAnimalInstColl) = reinterpret_cast<std::uintptr_t>(colB.data());
        *reinterpret_cast<std::uintptr_t*>(u15_1.data() + tas::addr::kOffUnitNext)       = reinterpret_cast<std::uintptr_t>(u15_2.data());

        *reinterpret_cast<std::uintptr_t*>(u15_2.data()) = reinterpret_cast<std::uintptr_t>(vftGimmick);
        *reinterpret_cast<std::uintptr_t*>(u15_2.data() + tas::addr::kOffModelPrimaryColl) = reinterpret_cast<std::uintptr_t>(colC.data());
        *reinterpret_cast<std::uintptr_t*>(u15_2.data() + tas::addr::kOffUnitNext)         = reinterpret_cast<std::uintptr_t>(u15_3.data());

        *reinterpret_cast<std::uintptr_t*>(u15_3.data()) = reinterpret_cast<std::uintptr_t>(vftUnknown);
        *reinterpret_cast<std::uintptr_t*>(u15_3.data() + tas::addr::kOffUnitNext) = 0U;

        std::vector<std::uint8_t> u34_0(0x100U, 0U), u34_1(0x100U, 0U), u34_2(0x100U, 0U);
        *reinterpret_cast<std::uintptr_t*>(u34_0.data()) = reinterpret_cast<std::uintptr_t>(vftFoliage);
        *reinterpret_cast<std::uintptr_t*>(u34_0.data() + tas::addr::kOffUnitNext) = reinterpret_cast<std::uintptr_t>(u34_1.data());
        *reinterpret_cast<std::uintptr_t*>(u34_1.data()) = reinterpret_cast<std::uintptr_t>(vftFoliage);
        *reinterpret_cast<std::uintptr_t*>(u34_1.data() + tas::addr::kOffUnitNext) = reinterpret_cast<std::uintptr_t>(u34_2.data());
        *reinterpret_cast<std::uintptr_t*>(u34_2.data()) = reinterpret_cast<std::uintptr_t>(vftFoliage);

        std::vector<std::uint8_t> uWw_0(0x100U, 0U), uWw_1(0x100U, 0U);
        *reinterpret_cast<std::uintptr_t*>(uWw_0.data()) = exeBase + tas::addr::kRvaWaterWaveVft;
        *reinterpret_cast<std::uintptr_t*>(uWw_0.data() + tas::addr::kOffUnitNext) = reinterpret_cast<std::uintptr_t>(uWw_1.data());
        *reinterpret_cast<std::uintptr_t*>(uWw_1.data()) = exeBase + tas::addr::kRvaWaterWaveVft;

        auto setLine = [&](std::uint32_t lineIdx, std::uintptr_t head, std::uint16_t cnt, std::uint32_t flags = 1U) {
            const std::uintptr_t off = static_cast<std::uintptr_t>(lineIdx) * tas::addr::kUnitMoveLineStride;
            *reinterpret_cast<std::uintptr_t*>(fakeUnit.data() + off + tas::addr::kOffUnitMoveLineHead)      = head;
            *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + off + tas::addr::kOffUnitMoveLineFlags)      = flags;
            *reinterpret_cast<std::uint16_t*>(fakeUnit.data() + off + tas::addr::kOffUnitMoveLineUnitCount)  = cnt;
            *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + off + tas::addr::kOffUnitMoveLineAfterUs)    = 0U;
        };
        setLine(15U, reinterpret_cast<std::uintptr_t>(u15_0.data()), 4U, 1U);
        setLine(34U, reinterpret_cast<std::uintptr_t>(u34_0.data()), 3U, 1U);
        setLine(21U, reinterpret_cast<std::uintptr_t>(uWw_0.data()), 2U, 1U);
        setLine(12U, reinterpret_cast<std::uintptr_t>(u34_0.data()), 3U, 1U);
        setLine(5U,  0U, 0U, 1U);                                                // empty line
        setLine(6U,  reinterpret_cast<std::uintptr_t>(u34_2.data()), 1U, 1U);    // count < 2
        setLine(7U,  reinterpret_cast<std::uintptr_t>(u34_0.data()), 3U, 0U);    // serial-only (flags&1 == 0)
        setLine(8U,  reinterpret_cast<std::uintptr_t>(u34_0.data()), 3U, 9U);    // disabled (flags>>3 & 1)

        // Verify [D] MOVELINE DTI CENSUS live capture & report formatting
        tas::prof::MoveLineCensusSnapshot census{};
        EXPECT(tas::TasEngine::CaptureMoveLineCensusForTest(exeBase, exeEnd, census),
               "Test 52(3): CaptureMoveLineCensusForTest failed");
        EXPECT(census.captured && census.lineCount == 40U, "Test 52(3): census header mismatch");
        const auto* cl15 = census.FindLine(15U);
        const auto* cl34 = census.FindLine(34U);
        EXPECT(cl15 != nullptr && cl15->walkedUnits == 4U && cl15->declaredUnits == 4U &&
               cl15->collCheckedUnits == 3U && cl15->activeCollFlagUnits == 2U &&
               cl15->activeCollNodeUnits == 2U && cl15->activeCollNodesSum == 5U,
               "Test 52(3): line 15 census/cpObjCollision mismatch");
        EXPECT(cl34 != nullptr && cl34->walkedUnits == 3U && cl34->declaredUnits == 3U,
               "Test 52(3): line 34 census mismatch");
        EXPECT(census.waterWaveTotal == 2U && census.waterWaveCounts[21] == 2U &&
               census.waterWaveMask == (1ULL << 21U),
               "Test 52(3): uWaterWave scan mismatch");

        tas::prof::FrameAggregator fa;
        tas::prof::SampleAggregator sa;
        tas::prof::ReportOptions ropt{};
        ropt.census = &census;
        const std::string rep = tas::prof::FormatReport(fa, sa, ropt);
        EXPECT(rep.find("[D] MOVELINE DTI CENSUS") != std::string::npos &&
               rep.find("uAnimalInstance") != std::string::npos &&
               rep.find("uGimmickModel") != std::string::npos &&
               rep.find("uFoliageProp") != std::string::npos &&
               rep.find("checked=3 | activeFlag(+0x5C&1)=2 | withNodes(+0x158>0)=2 | totalNodes=5") != std::string::npos &&
               rep.find("line 21 (x2)") != std::string::npos,
               "Test 52(3): FormatReport [D] census output missing expected fields");

        // Now initialize TasEngine with all 16 hooks + Patch P1 + GlobalObserver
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

        EXPECT(eng.Init(&host, 52U), "Test 52(3): TasEngine::Init failed");
        EXPECT(eng.GetStatusSnapshot().installedHookMask == 0x7FFFFFFFU,
               "Test 52(3): expected 31-hook mask 0x7FFFFFFF");
        // Fix #1: Patch P1 MUST NOT be applied in Init() (background InitWorker safety!)
        EXPECT(!eng.IsPatchP1Active(), "Test 52(3): Patch P1 must stay deferred until first main-thread tick");
        EXPECT(std::memcmp(reinterpret_cast<const void*>(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask),
                           tas::addr::kPatchP1OrigBytes, 16U) == 0,
               "Test 52(3): Patch P1 bytes must remain vanilla right after Init()");
        // #232 On-demand FF-MT observer: Init() MUST NOT register GlobalObserver (0 cost in MP/Hub/Idle/Record/1x)!
        EXPECT(g_t52.obsRegCount == 0U && g_t52.obsUnregCount == 0U &&
               g_t52.regObsFn == nullptr && !eng.IsFfMtObserverRegistered(),
               "Test 52(3): Init() must NOT eagerly register GlobalObserver");

        const auto callMain      = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaMainUpdateTiming);
        const auto callRender    = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaSMhRenderMove);
        const auto callShadow    = reinterpret_cast<std::uint8_t(__fastcall*)(std::uintptr_t, std::uintptr_t, std::uintptr_t)>(exeBase + tas::addr::kRvaUmbraShadowCull);
        const auto callCamera    = reinterpret_cast<std::uint8_t(__fastcall*)(std::uintptr_t, std::uintptr_t)>(exeBase + tas::addr::kRvaUmbraCameraCull);
        const auto callScene     = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaSMhSceneMove);
        const auto callSpeedTree = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaSMhSpeedTreeMove);
        const auto callGuiEffect = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uintptr_t)>(exeBase + tas::addr::kRvaGuiObjEffectDraw);

        // First main-thread tick lazily applies Patch P1 safely outside sMhRender::move; Idle MUST keep obsRegCount==0!
        callMain(g_t52.fakeMain);
        EXPECT(eng.IsPatchP1Active(), "Test 52(3): Patch P1 must activate on first main-thread tick");
        EXPECT(std::memcmp(reinterpret_cast<const void*>(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask),
                           tas::addr::kPatchP1PatchedBytes, 16U) == 0,
               "Test 52(3): live Patch P1 bytes not patched after first main-thread tick");
        EXPECT(g_t52.obsRegCount == 0U && g_t52.regObsFn == nullptr,
               "Test 52(3): Idle tick must keep GlobalObserver unregistered");

        // Record 30 frames -> FF-MT MUST stay OFF during Recording & obsRegCount MUST stay 0!
        EXPECT(eng.StartRecord("t52_tape", false), "Test 52(3): StartRecord failed");
        for (int f = 0; f < 30; ++f) callMain(g_t52.fakeMain);
        EXPECT(!eng.IsFfMtActive() && g_t52.obsRegCount == 0U && g_t52.regObsFn == nullptr,
               "Test 52(3): FF-MT & GlobalObserver must be OFF during Recording");
        callRender(reinterpret_cast<std::uintptr_t>(fakeRender.data()));
        EXPECT(g_t52.obsRenderCC == 1U, "Test 52(3): RenderMove must stay serial during Recording");
        g_t52.guiEffectMode = 0U;
        callGuiEffect(0x1122U, 0x3344U);
        EXPECT(g_t52.obsGuiEffectDepth0 == 0U && g_t52.lastGuiEffectSelf == 0x1122U && g_t52.lastGuiEffectCtx == 0x3344U,
               "Test 52(3): Hook #15 outside FF-MT must fast-path with depth==0 and forward args");
        EXPECT(eng.Stop(), "Test 52(3): Stop failed");
        callMain(g_t52.fakeMain);

        // Start 1x Playback (NO turbo) -> FF-MT & GlobalObserver MUST stay OFF at 1x
        EXPECT(eng.StartPlay("t52_tape", false), "Test 52(3): StartPlay failed");
        callMain(g_t52.fakeMain);
        EXPECT(!eng.IsFfMtActive() && g_t52.obsRegCount == 0U && g_t52.regObsFn == nullptr,
               "Test 52(3): FF-MT & GlobalObserver must be OFF during 1x Playing");
        callScene(reinterpret_cast<std::uintptr_t>(fakeScene.data()));
        EXPECT(g_t52.obsSceneCC == 1U, "Test 52(3): SceneMove must stay serial during 1x Playing");

        // Enable Turbo FF in default Tier1a — FIRST test fail-closed when RegisterGlobalObserver fails!
        EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 52(3): SetFastForward failed");
        g_t52.failNextObsReg = true;
        callMain(g_t52.fakeMain);
        {
            const tas::FfMtStatusSnapshot stFail = eng.GetFfMtStatusSnapshot();
            EXPECT(!eng.IsFfMtActive() && eng.GetFfMtEffectiveThreads() == 1U &&
                   !eng.IsFfMtObserverRegistered() &&
                   stFail.gateBlockedReason == tas::FfMtBlockReason::ObserverUnavailable &&
                   stFail.turboBlockedReason == tas::FfMtBlockReason::ObserverUnavailable &&
                   stFail.maxEffThreads == 1U &&
                   g_t52.obsRegFailCount == 1U && g_t52.obsRegCount == 0U && g_t52.regObsFn == nullptr,
                   "Test 52(3): RegisterGlobalObserver failure MUST fail closed to serial (1T)!");
        }
        g_t52.obsRenderCC = 0U;
        callRender(reinterpret_cast<std::uintptr_t>(fakeRender.data()));
        EXPECT(g_t52.obsRenderCC == 1U, "Test 52(3): RenderMove must stay serial when observer fail-closed");

        // Now allow observer registration -> FF-MT activates @ auto-capped 8T and arms GlobalObserver (rva=0, mask=0)!
        g_t52.failNextObsReg = false;
        callMain(g_t52.fakeMain);
        EXPECT(eng.IsFfMtActive() && eng.GetFfMtEffectiveThreads() == 8U,
               "Test 52(3): expected FF-MT active @ auto-capped 8T in Playing+Turbo+Tier1a (got %u)",
               eng.GetFfMtEffectiveThreads());
        EXPECT(g_t52.obsRegCount == 1U && g_t52.obsUnregCount == 0U &&
               g_t52.regObsRva == 0U && g_t52.regObsMask == 0U &&
               g_t52.regObsFn != nullptr && eng.IsFfMtObserverRegistered(),
               "Test 52(3): GlobalObserver must be armed on demand (rva=0, mask=0) when FF-MT activates");
        EXPECT(*reinterpret_cast<const std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum) == 1U,
               "Test 52(3): sMain+0xCC must stay 1 outside scopes");

        // Verify deadlock prevention & diagnostics: cap strictly by `1 + liveWorkers` even when manual threads=12!
        EXPECT(eng.SetFfMtConfig(tas::TasFfMtMode::Tier1a, true, 12U), "Test 52(3): manual 12T");
        callMain(g_t52.fakeMain);
        {
            const tas::FfMtStatusSnapshot st12 = eng.GetFfMtStatusSnapshot();
            EXPECT(st12.activeThisTick && st12.effectiveThreads == 12U &&
                   st12.liveWorkers == 11U && st12.maxEffThreads == 12U &&
                   st12.gateBlockedReason == tas::FfMtBlockReason::None,
                   "Test 52(3): manual 12T with 11 live workers must allow 12T & record liveWorkers=11, maxEff=12");
        }
        // Shutdown flag on slot 4 must stop worker counting at 3 (poolCap = 4)!
        *reinterpret_cast<std::uint8_t*>(fakeMain.data() + 4U * tas::addr::kMainWorkerSlotStride +
                                         tas::addr::kOffMainWorkerShutdownOff) = 1U;
        callMain(g_t52.fakeMain);
        EXPECT(eng.IsFfMtActive() && eng.GetFfMtEffectiveThreads() == 4U &&
               eng.GetFfMtStatusSnapshot().liveWorkers == 3U,
               "Test 52(3): shutdownFlag=1 on worker 4 must cap liveWorkers=3, eff=4");
        setLiveMainWorkers(3U); // only 3 workers spawned -> poolCap = 4!
        callMain(g_t52.fakeMain);
        EXPECT(eng.IsFfMtActive() && eng.GetFfMtEffectiveThreads() == 4U &&
               eng.GetFfMtStatusSnapshot().liveWorkers == 3U,
               "Test 52(3): liveWorkers=3 must cap effectiveThreads at 4 (prevent executeJob deadlock!)");
        setLiveMainWorkers(0U); // 0 workers spawned -> MUST disable FF-MT with NoLiveWorkers & disarm GlobalObserver!
        callMain(g_t52.fakeMain);
        {
            const tas::FfMtStatusSnapshot st0 = eng.GetFfMtStatusSnapshot();
            EXPECT(!st0.activeThisTick && st0.effectiveThreads == 1U &&
                   st0.liveWorkers == 0U && st0.gateBlockedReason == tas::FfMtBlockReason::NoLiveWorkers &&
                   st0.turboBlockedReason == tas::FfMtBlockReason::NoLiveWorkers &&
                   g_t52.obsUnregCount == g_t52.obsRegCount && g_t52.regObsFn == nullptr &&
                   !eng.IsFfMtObserverRegistered(),
                   "Test 52(3): liveWorkers=0 must disable FF-MT with NoLiveWorkers & disarm GlobalObserver!");
        }
        setLiveMainWorkers(11U);
        EXPECT(eng.SetFfMtConfig(tas::TasFfMtMode::Tier1a, true, 0U), "Test 52(3): back to auto");
        callMain(g_t52.fakeMain);
        EXPECT(eng.IsFfMtActive() && eng.GetFfMtEffectiveThreads() == 8U &&
               eng.GetFfMtStatusSnapshot().liveWorkers == 11U &&
               eng.GetFfMtStatusSnapshot().turboBlockedReason == tas::FfMtBlockReason::None &&
               g_t52.obsRegCount == g_t52.obsUnregCount + 1U && g_t52.regObsFn != nullptr &&
               eng.IsFfMtObserverRegistered(),
               "Test 52(3): auto must return to 8T, clear turboBlockedReason, and re-arm GlobalObserver");

        // Verify ALL 6 hooks in Tier1a (`auto` = 8T)
        callRender(reinterpret_cast<std::uintptr_t>(fakeRender.data()));
        EXPECT(g_t52.obsRenderCC == 8U && g_t52.obsRenderD0 == 1U,
               "Test 52(3): Hook #9 RenderMove must raise +0xCC=8 and never touch +0xD0");
        EXPECT(*reinterpret_cast<const std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum) == 1U,
               "Test 52(3): Hook #9 must restore +0xCC=1");

        // P2-A: on a non-preview ff_mode=skip tick, Hook #10 skips cleanly and returns 0!
        g_t52.obsShadowActive = 0U;
        const std::uint8_t shSkipRet = callShadow(g_t52.fakeUmbra, 0U, 0U);
        EXPECT(shSkipRet == 0U && g_t52.obsShadowActive == 0U && eng.GetShadowCullSkippedCount() >= 1ULL,
               "Test 52(3): Hook #10 UmbraShadow must skip and return 0 on non-preview ff_mode=skip frame");

        // Under ff_mode=render (or preview frames) in Tier1a, Hook #10 MUST stay serial (QueryA[1..3] unbound!)
        // SetFfMode(Render) takes effect cleanly on the next OnMainTick without wiping an in-flight parity slot!
        EXPECT(eng.SetFfMode(tas::TasFfMode::Render), "Test 52(3): switch to ff_mode=render");
        callMain(g_t52.fakeMain);
        g_t52.obsShadowActive = 0U;
        const std::uint8_t shRet = callShadow(g_t52.fakeUmbra, 0U, 0U);
        EXPECT(shRet == 0x5AU && g_t52.obsShadowActive == 1U,
               "Test 52(3): Hook #10 UmbraShadow must stay serial in Tier1a (obs=%u)", g_t52.obsShadowActive);
        EXPECT(eng.SetFfMode(tas::TasFfMode::RenderSkip), "Test 52(3): restore ff_mode=skip");

        const std::uint8_t camRet1a = callCamera(g_t52.fakeUmbra, 0U);
        EXPECT(camRet1a == 0xA5U && g_t52.obsCameraActive == 1U,
               "Test 52(3): Hook #11 UmbraCamera MUST stay serial in Tier1a!");

        callScene(reinterpret_cast<std::uintptr_t>(fakeScene.data()));
        EXPECT(g_t52.obsSceneCC == 8U && g_t52.obsSceneD0 == 1U &&
               *reinterpret_cast<const std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum) == 1U,
               "Test 52(3): Hook #12 SceneMove raise/restore failed");

        callSpeedTree(0U);
        EXPECT(g_t52.obsSpeedTreeCC == 8U &&
               *reinterpret_cast<const std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum) == 1U,
               "Test 52(3): Hook #13 SpeedTree raise/restore failed");


        // Switch to Tier1b @ 6 threads -> shadowCull BEFORE cameraCull on this tick stays serial;
        // after cameraCull runs 4T MT on the same tick, shadowCull activates 4T MT and restores!
        EXPECT(eng.SetFfMtConfig(tas::TasFfMtMode::Tier1b, true, 6U), "Test 52(3): SetFfMtConfig Tier1b/6 failed");
        EXPECT(eng.SetFfMode(tas::TasFfMode::Render), "Test 52(3): Tier1b switch ff_mode=render");
        callMain(g_t52.fakeMain);
        EXPECT(eng.IsFfMtActive() && eng.GetFfMtEffectiveThreads() == 6U,
               "Test 52(3): expected 6T in Tier1b");
        g_t52.obsShadowActive = 0U;
        const std::uint8_t shBeforeCam = callShadow(g_t52.fakeUmbra, 0U, 0U);
        EXPECT(shBeforeCam == 0x5AU && g_t52.obsShadowActive == 1U,
               "Test 52(3): Hook #10 UmbraShadow BEFORE Hook #11 on tick MUST stay serial (obs=%u)!",
               g_t52.obsShadowActive);
        const std::uint8_t camRet1b = callCamera(g_t52.fakeUmbra, 0U);
        EXPECT(camRet1b == 0xA5U && g_t52.obsCameraActive == 4U &&
               *reinterpret_cast<const std::uint32_t*>(fakeUmbra.data() + tas::addr::kOffUmbraActiveThreads) == 1U,
               "Test 52(3): Hook #11 UmbraCamera must activate 4T in Tier1b and restore");
        g_t52.obsShadowActive = 0U;
        const std::uint8_t shAfterCam = callShadow(g_t52.fakeUmbra, 0U, 0U);
        EXPECT(shAfterCam == 0x5AU && g_t52.obsShadowActive == 4U &&
               *reinterpret_cast<const std::uint32_t*>(fakeUmbra.data() + tas::addr::kOffUmbraActiveThreads) == 1U,
               "Test 52(3): Hook #10 UmbraShadow after Hook #11 on same tick must activate 4T and restore");
        EXPECT(eng.SetFfMode(tas::TasFfMode::RenderSkip), "Test 52(3): restore ff_mode=skip after Tier1b");

        // Exception unwind inside Hook #9 (tail-jump stub -> real .pdata frames) MUST trigger
        // SEH `__finally` and restore sMain+0xCC=1 & scopeDepth=0 cleanly!
        g_t52.raiseInScene = true;
        bool caughtUnwind = false;
        try {
            callRender(reinterpret_cast<std::uintptr_t>(fakeRender.data()));
        } catch (int code) {
            caughtUnwind = (code == 0x5252);
        }
        g_t52.raiseInScene = false;
        EXPECT(caughtUnwind, "Test 52(3): expected exception unwind from RenderMove");
        EXPECT(*reinterpret_cast<const std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum) == 1U,
               "Test 52(3): SEH __finally failed to restore sMain+0xCC=1");

        // Foreign-thread RNG tripwire: main-thread ok, snow RVA exempt, non-snow trips immediately!
        g_t52.runTripwireTest = true;
        callScene(reinterpret_cast<std::uintptr_t>(fakeScene.data()));
        g_t52.runTripwireTest = false;
        EXPECT(g_t52.tripwireMainOk, "Test 52(3): main-thread RNG draw must not trip tripwire");
        EXPECT(g_t52.tripwireSnowOk, "Test 52(3): snow-map exempt RVA must not trip tripwire");
        EXPECT(g_t52.tripwireBadOk, "Test 52(3): non-snow foreign-thread RNG draw must trip & disable FF-MT");
        EXPECT(g_t52.tripwireDiagOk, "Test 52(3): tripwire 1-shot stack/scope diag mismatch: %s", g_t52.tripwireDiagStr.c_str());

        // Verify re-entrant FfMtScopeState bitmask & FormatFfMtScopeMask
        {
            tas::FfMtScopeState st{};
            char mbuf[64]{};
            tas::FormatFfMtScopeMask(st.ActiveMask(), mbuf, sizeof(mbuf));
            EXPECT(st.Depth() == 0U && st.ActiveMask() == 0U && std::strcmp(mbuf, "none") == 0,
                   "Test 52(3): FfMtScopeState initial state");
            st.Enter(tas::kFfMtScopeSceneMove);
            st.Enter(tas::kFfMtScopeSceneMove); // nested re-entry on same scope
            st.Enter(tas::kFfMtScopeRenderMove);
            tas::FormatFfMtScopeMask(st.ActiveMask(), mbuf, sizeof(mbuf));
            EXPECT(st.Depth() == 3U && st.ActiveMask() == 0x09U && std::strcmp(mbuf, "Render|Scene") == 0,
                   "Test 52(3): FfMtScopeState multi-scope mask=%#x (%s)", st.ActiveMask(), mbuf);
            st.Leave(tas::kFfMtScopeSceneMove); // inner exit must NOT clear Scene bit!
            EXPECT(st.Depth() == 2U && st.ActiveMask() == 0x09U,
                   "Test 52(3): FfMtScopeState nested exit cleared bit prematurely");
            st.Leave(tas::kFfMtScopeSceneMove); // outer exit clears Scene bit only
            EXPECT(st.Depth() == 1U && st.ActiveMask() == 0x01U,
                   "Test 52(3): FfMtScopeState outer Scene exit mask=%#x", st.ActiveMask());
            st.Leave(tas::kFfMtScopeRenderMove);
            EXPECT(st.Depth() == 0U && st.ActiveMask() == 0U,
                   "Test 52(3): FfMtScopeState final leave must clear all bits");
        }

        // Verify prof_last.txt emits ff_mt_trip_diag when tripped
        {
            std::string trippedPath, trippedBrief;
            EXPECT(eng.ProfDump(&trippedPath, &trippedBrief), "Test 52(3): ProfDump while tripped failed");
            std::FILE* pf = nullptr;
            EXPECT(::fopen_s(&pf, trippedPath.c_str(), "rb") == 0 && pf != nullptr,
                   "Test 52(3): could not read tripped prof_last.txt");
            std::string ttxt;
            if (pf) {
                char tmp[1024];
                std::size_t nr = 0U;
                while ((nr = std::fread(tmp, 1U, sizeof(tmp), pf)) > 0U) ttxt.append(tmp, nr);
                std::fclose(pf);
            }
            EXPECT(ttxt.find("ff_mt_trip_diag:") != std::string::npos &&
                   ttxt.find("scope=0x08(Scene)") != std::string::npos &&
                   ttxt.find("workerIdx=2") != std::string::npos,
                   "Test 52(3): tripped prof_last.txt missing ff_mt_trip_diag");
        }

        // Next scope on the VERY SAME FRAME must stay serial immediately after tripwire!
        callSpeedTree(0U);
        EXPECT(g_t52.obsSpeedTreeCC == 1U, "Test 52(3): SpeedTree must stay serial after tripwire");

        // Next main tick while tripped -> MUST immediately disarm GlobalObserver!
        callMain(g_t52.fakeMain);
        EXPECT(!eng.IsFfMtActive() && !eng.IsFfMtObserverRegistered() &&
               g_t52.obsUnregCount == g_t52.obsRegCount && g_t52.regObsFn == nullptr,
               "Test 52(3): tripped tick must disarm on-demand GlobalObserver");

        // Reset tripwire -> clears captured diag cleanly & re-arms FF-MT + GlobalObserver on next tick
        eng.ResetFfMtTripwire();
        {
            const tas::FfMtStatusSnapshot afterReset = eng.GetFfMtStatusSnapshot();
            EXPECT(!afterReset.tripwireTripped && !afterReset.tripDiag.valid &&
                   afterReset.tripDiag.frameCount == 0U && afterReset.tripDiag.scopeMask == 0U,
                   "Test 52(3): tripwire & tripDiag must be cleared after reset");
        }
        callMain(g_t52.fakeMain);
        EXPECT(eng.IsFfMtActive() && eng.IsFfMtObserverRegistered() &&
               g_t52.obsRegCount == g_t52.obsUnregCount + 1U && g_t52.regObsFn != nullptr,
               "Test 52(3): FF-MT & GlobalObserver should reactivate after reset + tick");

        // Dynamic Hook #15 (`cGUIObjEffect::vft+0x78`) Render-only VFX exemption (live worker threads):
        //   (a) All 6 MtRandom kinds (src=1..6, incl. live Ancient Forest +0x02686B75/src=3) inside Hook #15
        //       under scope==Render are exempted (nested depth 1->2->1->0, exemptVfxHits==6)
        //   (b) SEH exception unwind inside Hook #15 cleanly restores g_guiObjEffectDrawDepth==0
        //   (c) Subsequent draw on same thread OUTSIDE Hook #15 (depth==0) under Render MUST trip
        g_t52.runRenderVfxTest = true;
        callRender(reinterpret_cast<std::uintptr_t>(fakeRender.data()));
        g_t52.runRenderVfxTest = false;
        EXPECT(g_t52.renderVfxExemptOk,
               "Test 52(3): Hook #15 Render VFX MtRandom src=1..6 must be exempted with nested depth 1->2->1->0");
        EXPECT(g_t52.renderVfxSehOk,
               "Test 52(3): Hook #15 SEH __finally unwind must restore g_guiObjEffectDrawDepth==0");
        EXPECT(g_t52.renderVfxNoHookOk,
               "Test 52(3): Render VFX draw with g_guiObjEffectDrawDepth==0 MUST trip tripwire");

        //   (d) Inside Hook #15 under scope==Render, non-MtRandom src=7 (std::_Random_device) MUST trip
        eng.ResetFfMtTripwire();
        callMain(g_t52.fakeMain);
        EXPECT(eng.IsFfMtActive(), "Test 52(3): FF-MT re-arm before non-MtRandom VFX trip check");
        g_t52.runRenderBadSrcTest = true;
        callRender(reinterpret_cast<std::uintptr_t>(fakeRender.data()));
        g_t52.runRenderBadSrcTest = false;
        EXPECT(g_t52.renderVfxWrongSrcOk,
               "Test 52(3): Hook #15 Render non-MtRandom (src=7) must still trip tripwire");

        //   (e) Inside Hook #15 (depth==1) with src=1 under scope==Scene MUST trip (strictly Render-only!)
        eng.ResetFfMtTripwire();
        callMain(g_t52.fakeMain);
        EXPECT(eng.IsFfMtActive(), "Test 52(3): FF-MT re-arm before Scene VFX trip check");
        g_t52.runSceneVfxTripTest = true;
        callScene(reinterpret_cast<std::uintptr_t>(fakeScene.data()));
        g_t52.runSceneVfxTripTest = false;
        EXPECT(g_t52.sceneVfxTripOk,
               "Test 52(3): Hook #15 VFX (src=1) under scope==Scene MUST trip tripwire");

        //   (f) Inside Hook #15 (depth==1) with src=1 under scope==SpeedTree MUST trip (strictly Render-only!)
        eng.ResetFfMtTripwire();
        callMain(g_t52.fakeMain);
        EXPECT(eng.IsFfMtActive(), "Test 52(3): FF-MT re-arm before SpeedTree VFX trip check");
        g_t52.runSpeedTreeVfxTripTest = true;
        callSpeedTree(0U);
        g_t52.runSpeedTreeVfxTripTest = false;
        EXPECT(g_t52.speedTreeVfxTripOk,
               "Test 52(3): Hook #15 VFX (src=1) under scope==SpeedTree MUST trip tripwire");

        // Reset & re-arm for remaining checks
        eng.ResetFfMtTripwire();
        callMain(g_t52.fakeMain);
        EXPECT(eng.IsFfMtActive(), "Test 52(3): FF-MT should reactivate after VFX scope-gate checks");

        // Verify Umbra missing worker pointer fails safe to serial (prevents NULL deref in sUmbra::dispatch!)
        *reinterpret_cast<std::uintptr_t*>(fakeUmbra.data() + tas::addr::kOffUmbraWorkerSlots + 3U * sizeof(std::uintptr_t)) = 0U;
        g_t52.obsCameraActive = 0U;
        (void)callCamera(g_t52.fakeUmbra, 0U);
        EXPECT(g_t52.obsCameraActive == 1U, "Test 52(3): missing sUmbra worker slot 3 MUST keep Umbra serial!");
        *reinterpret_cast<std::uintptr_t*>(fakeUmbra.data() + tas::addr::kOffUmbraWorkerSlots + 3U * sizeof(std::uintptr_t)) =
            reinterpret_cast<std::uintptr_t>(&fakeUmbraWorkers[3]);

        // Verify Umbra requires >= 4 threads (`threads=3` in Tier1b MUST keep Umbra serial because sUmbra::dispatch wakes all 4!)
        EXPECT(eng.SetFfMtConfig(tas::TasFfMtMode::Tier1b, true, 3U), "Test 52(3): Tier1b/3 config failed");
        callMain(g_t52.fakeMain);
        g_t52.obsCameraActive = 0U;
        (void)callCamera(g_t52.fakeUmbra, 0U);
        EXPECT(g_t52.obsCameraActive == 1U,
               "Test 52(3): Umbra under threads=3 MUST stay serial (obs=%u)!", g_t52.obsCameraActive);
        EXPECT(eng.SetFfMtConfig(tas::TasFfMtMode::Tier1b, true, 6U), "Test 52(3): restore Tier1b/6 failed");
        callMain(g_t52.fakeMain);

        if (!Test52_CheckProfAndIniPersistence(eng, host, exeBase, tasDir, iniPath)) return false;
    }

    std::printf("[PASS] Test 52: Patch P1 CAS/MT-exec/restore, FfMtController gates, Hooks #9..#14 SEH, uWaterWave exclusion, snow exemption/tripwire, INI & [D] MoveLine DTI census verified!\n");
    return true;
}
