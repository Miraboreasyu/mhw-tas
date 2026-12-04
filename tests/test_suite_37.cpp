// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 37
// ============================================================================
#include "test_t52_helpers.h"

bool Test_Phase2A_Pass2_NetworkThrottle_Line15SplitMt_ExtendedProfiler() {
    if (!Test56_Part1()) return false;
    // 2. Full 21-hook live TasEngine test: Dual-Tier Hook #19 sNetwork::move, Hook #20 Line 15 & Line 10
    //    Split-Pass MT (realistic ctor defaults + component walks), [D] census rejectedComp(+88), and `prof classes`
    {
        g_t56 = Test56Obs{};
        tas::TasEngine& eng = tas::TasEngine::Instance();
        eng.Shutdown();

        constexpr std::size_t kFakeImageSize = 0x05200000U;
        auto* fakeExe = static_cast<std::uint8_t*>(::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
        EXPECT(fakeExe != nullptr, "Test 56(2): VirtualAlloc reserve failed");
        struct FreeGuard56 {
            std::uint8_t* ptr;
            ~FreeGuard56() { if (ptr) ::VirtualFree(ptr, 0, MEM_RELEASE); }
        } freeGuard{ fakeExe };

        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
        const auto exeEnd  = exeBase + kFakeImageSize;
        auto commitPage = [](std::uintptr_t addr, DWORD prot) -> bool {
            return ::VirtualAlloc(reinterpret_cast<void*>(addr & ~0xFFFULL), 4096U, MEM_COMMIT, prot) != nullptr;
        };

        const std::string rootDir = "build\\test_tas_engine_tmp";
        const std::string tasDir  = rootDir + "\\tas";
        const std::string iniPath = tasDir + "\\mhw_tas.ini";
        ::CreateDirectoryA(rootDir.c_str(), nullptr);
        ::CreateDirectoryA(tasDir.c_str(), nullptr);
        ::DeleteFileA(iniPath.c_str());

        eng.SetUnitMoveLineTargetsForTest(nullptr, nullptr);

        EXPECT(commitPage(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask, PAGE_EXECUTE_READWRITE),
               "Test 56(2): commit Patch P1");
        std::memcpy(reinterpret_cast<void*>(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask),
                    tas::addr::kPatchP1OrigBytes, 16U);
        EXPECT(commitPage(exeBase + tas::addr::kRvaSMhMainPtr, PAGE_READWRITE), "Test 56(2): commit sMhMain ptr");
        EXPECT(commitPage(exeBase + tas::addr::kRvaSMhUnitPtr, PAGE_READWRITE), "Test 56(2): commit sMhUnit ptr");
        EXPECT(commitPage(exeBase + tas::addr::kRvaSMhRenderPtr, PAGE_READWRITE), "Test 56(2): commit sMhRender ptr");
        EXPECT(commitPage(exeBase + tas::addr::kRvaSNetworkPtr, PAGE_READWRITE), "Test 56(2): commit sNetwork ptr");
        EXPECT(commitPage(exeBase + tas::addr::kRvaGimmickModelVft, PAGE_READWRITE), "Test 56(2): commit GM vft");
        EXPECT(commitPage(exeBase + tas::addr::kRvaGimmickSpeedTreeVft, PAGE_READWRITE), "Test 56(2): commit ST vft");
        EXPECT(commitPage(exeBase + tas::addr::kRvaIvyRopeVft, PAGE_READWRITE), "Test 56(2): commit Ivy vft");
        EXPECT(commitPage(exeBase + tas::addr::kRvaBindBaseModelInstanceVft, PAGE_READWRITE), "Test 56(2): commit BindMI vft");
        EXPECT(commitPage(exeBase + tas::addr::kRvaBindBaseModelNoInstanceVft, PAGE_READWRITE), "Test 56(2): commit BindMNI vft");
        EXPECT(commitPage(exeBase + tas::addr::kRvaBindSpeedTreeVft, PAGE_READWRITE), "Test 56(2): commit BindST vft");
        EXPECT(commitPage(exeBase + tas::addr::kRvaBindSpeedTreeNoInstanceVft, PAGE_READWRITE), "Test 56(2): commit BindSTNI vft");
        EXPECT(commitPage(exeBase + tas::addr::kRvaCompObjCollisionVft, PAGE_READWRITE), "Test 56(2): commit cpObjColl vft");
        EXPECT(commitPage(exeBase + tas::addr::kRvaCompChainManagerVft, PAGE_READWRITE), "Test 56(2): commit cpChainMgr vft");
        EXPECT(commitPage(exeBase + tas::addr::kRvaCompBindInstCtrlVft, PAGE_READWRITE), "Test 56(2): commit cpBindCtrl vft");
        EXPECT(commitPage(exeBase + tas::addr::kRvaCompBindLightCtrlVft, PAGE_READWRITE), "Test 56(2): commit cpBindLight vft");

        struct SynthStub56 { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
        const SynthStub56 kStubs56[tas::addr::kHookCount] = {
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
            EXPECT(commitPage(site, PAGE_EXECUTE_READWRITE), "Test 56(2): commit hook %zu", i);
            std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
            auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
            if (i == tas::addr::kHookNetworkMove) {
                const std::uint64_t cb = reinterpret_cast<std::uint64_t>(&Observe_NetMove_56);
                std::uint8_t code[12] = { 0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0 };
                std::memcpy(code + 2U, &cb, 8U);
                std::memcpy(tail, code, sizeof(code));
            } else if (i == tas::addr::kHookUnitMoveLine) {
                // Undo 6B pushes (rbp, rsi, rdi, r12) then tail-jmp to Observe_OrigMoveLine_56
                const std::uint64_t cb = reinterpret_cast<std::uint64_t>(&Observe_OrigMoveLine_56);
                std::uint8_t code[17] = {
                    0x41, 0x5C, 0x5F, 0x5E, 0x5D,
                    0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0,
                    0xFF, 0xE0
                };
                std::memcpy(code + 7U, &cb, 8U);
                std::memcpy(tail, code, sizeof(code));
            } else {
                std::memcpy(tail, kStubs56[i].epilogue, kStubs56[i].epilogueLen);
            }
        }

        // Build fake MtDTI getters (mov rax, imm64; ret) for unit + component DTI classes
        auto* dtiCodePage = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, 4096U, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
        EXPECT(dtiCodePage != nullptr, "Test 56(2): alloc dti code page");
        struct FreeDtiCode56 {
            std::uint8_t* ptr;
            ~FreeDtiCode56() { if (ptr) ::VirtualFree(ptr, 0, MEM_RELEASE); }
        } freeDtiCode{ dtiCodePage };

        struct FakeDti56 { std::uintptr_t vft; const char* name; };
        FakeDti56 dtiGM{ 0U, "uGimmickModel" };
        FakeDti56 dtiST{ 0U, "uGimmickSpeedTree" };
        FakeDti56 dtiIvy{ 0U, "uIvyRope" };
        FakeDti56 dtiClaw{ 0U, "uHumanClaw" };
        FakeDti56 dtiEm{ 0U, "uEm001" };
        FakeDti56 dtiBindMI{ 0U, "uBindBaseModelInstance" };
        FakeDti56 dtiBindMNI{ 0U, "uBindBaseModelNoInstance" };
        FakeDti56 dtiBindST{ 0U, "uBindSpeedTree" };
        FakeDti56 dtiBindSTNI{ 0U, "uBindSpeedTreeNoInstance" };
        FakeDti56 dtiPlayer{ 0U, "uPlayer" };
        FakeDti56 dtiObjColl{ 0U, "cpObjCollision" };
        FakeDti56 dtiChainMgr{ 0U, "cpChainManager" };
        FakeDti56 dtiBindCtrl{ 0U, "cpBindInstanceController" };
        FakeDti56 dtiBindLight{ 0U, "cpBindConstraintLightController" };
        FakeDti56 dtiUnknownComp{ 0U, "cpUnknownTest" };

        auto emitGetDti = [&](std::size_t off, const FakeDti56* dti) -> std::uintptr_t {
            std::uint8_t* p = dtiCodePage + off;
            p[0] = 0x48U; p[1] = 0xB8U;
            const std::uintptr_t addr = reinterpret_cast<std::uintptr_t>(dti);
            std::memcpy(p + 2U, &addr, 8U);
            p[10] = 0xC3U;
            return reinterpret_cast<std::uintptr_t>(p);
        };
        const std::uintptr_t gmVft        = exeBase + tas::addr::kRvaGimmickModelVft;
        const std::uintptr_t stVft        = exeBase + tas::addr::kRvaGimmickSpeedTreeVft;
        const std::uintptr_t ivyVft       = exeBase + tas::addr::kRvaIvyRopeVft;
        const std::uintptr_t bindMiVft    = exeBase + tas::addr::kRvaBindBaseModelInstanceVft;
        const std::uintptr_t bindMniVft   = exeBase + tas::addr::kRvaBindBaseModelNoInstanceVft;
        const std::uintptr_t bindStVft    = exeBase + tas::addr::kRvaBindSpeedTreeVft;
        const std::uintptr_t bindStniVft  = exeBase + tas::addr::kRvaBindSpeedTreeNoInstanceVft;
        const std::uintptr_t objCollVft   = exeBase + tas::addr::kRvaCompObjCollisionVft;
        const std::uintptr_t chainMgrVft  = exeBase + tas::addr::kRvaCompChainManagerVft;
        const std::uintptr_t bindCtrlVft  = exeBase + tas::addr::kRvaCompBindInstCtrlVft;
        const std::uintptr_t bindLightVft = exeBase + tas::addr::kRvaCompBindLightCtrlVft;
        alignas(16) std::uintptr_t clawVftArr[12]{};
        alignas(16) std::uintptr_t emVftArr[12]{};
        alignas(16) std::uintptr_t playerVftArr[12]{};
        alignas(16) std::uintptr_t unknownCompVftArr[12]{};
        alignas(16) std::uintptr_t fakeRopeCompVftArr[12]{};

        *reinterpret_cast<std::uintptr_t*>(gmVft + tas::addr::kOffUnitVftGetDti)        = emitGetDti(0x00U, &dtiGM);
        *reinterpret_cast<std::uintptr_t*>(gmVft + tas::addr::kOffUnitVftMove)          = exeBase + tas::addr::kRvaMhModelMove;
        *reinterpret_cast<std::uintptr_t*>(stVft + tas::addr::kOffUnitVftGetDti)        = emitGetDti(0x20U, &dtiST);
        *reinterpret_cast<std::uintptr_t*>(ivyVft + tas::addr::kOffUnitVftGetDti)       = emitGetDti(0x40U, &dtiIvy);
        clawVftArr[tas::addr::kOffUnitVftGetDti / 8U]                                   = emitGetDti(0x60U, &dtiClaw);
        emVftArr[tas::addr::kOffUnitVftGetDti / 8U]                                     = emitGetDti(0x80U, &dtiEm);
        *reinterpret_cast<std::uintptr_t*>(bindMiVft + tas::addr::kOffUnitVftGetDti)    = emitGetDti(0xA0U, &dtiBindMI);
        *reinterpret_cast<std::uintptr_t*>(bindMniVft + tas::addr::kOffUnitVftGetDti)   = emitGetDti(0xC0U, &dtiBindMNI);
        *reinterpret_cast<std::uintptr_t*>(bindStVft + tas::addr::kOffUnitVftGetDti)    = emitGetDti(0xE0U, &dtiBindST);
        *reinterpret_cast<std::uintptr_t*>(bindStniVft + tas::addr::kOffUnitVftGetDti)  = emitGetDti(0x100U, &dtiBindSTNI);
        playerVftArr[tas::addr::kOffUnitVftGetDti / 8U]                                 = emitGetDti(0x120U, &dtiPlayer);
        *reinterpret_cast<std::uintptr_t*>(objCollVft + tas::addr::kOffUnitVftGetDti)   = emitGetDti(0x140U, &dtiObjColl);
        *reinterpret_cast<std::uintptr_t*>(chainMgrVft + tas::addr::kOffUnitVftGetDti)  = emitGetDti(0x160U, &dtiChainMgr);
        *reinterpret_cast<std::uintptr_t*>(bindCtrlVft + tas::addr::kOffUnitVftGetDti)  = emitGetDti(0x180U, &dtiBindCtrl);
        *reinterpret_cast<std::uintptr_t*>(bindLightVft + tas::addr::kOffUnitVftGetDti) = emitGetDti(0x1A0U, &dtiBindLight);
        unknownCompVftArr[tas::addr::kOffUnitVftGetDti / 8U]                            = emitGetDti(0x1C0U, &dtiUnknownComp);
        fakeRopeCompVftArr[tas::addr::kOffUnitVftGetDti / 8U]                           = emitGetDti(0x1E0U, &dtiUnknownComp);

        // Fake sMhMain, sMhUnit, sMhRender, sNetwork (with Session 0 Quest & Session 1 Lobby)
        std::vector<std::uint8_t> fakeMain(0xA0000U, 0U);
        std::vector<std::uint8_t> fakeUnit(0x5000U, 0U);
        std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
        std::vector<std::uint8_t> fakeNet(0x400U, 0U);
        std::vector<std::uint8_t> fakeQWrap(0x40U, 0U);
        std::vector<std::uint8_t> fakeLWrap(0x40U, 0U);
        std::vector<std::uint8_t> fakeQDb(0xC040U, 0U);
        std::vector<std::uint8_t> fakeLDb(0xC040U, 0U);
        alignas(16) std::uint64_t fakeEventBoxes[32]{};

        *reinterpret_cast<std::uintptr_t*>(fakeQWrap.data() + tas::addr::kOffSessionWrapperDb) =
            reinterpret_cast<std::uintptr_t>(fakeQDb.data());
        *reinterpret_cast<std::uintptr_t*>(fakeLWrap.data() + tas::addr::kOffSessionWrapperDb) =
            reinterpret_cast<std::uintptr_t>(fakeLDb.data());
        *reinterpret_cast<std::uintptr_t*>(fakeNet.data() + tas::addr::kOffNetworkQuestSession) =
            reinterpret_cast<std::uintptr_t>(fakeQWrap.data());
        *reinterpret_cast<std::uintptr_t*>(fakeNet.data() + tas::addr::kOffNetworkLobbySession) =
            reinterpret_cast<std::uintptr_t>(fakeLWrap.data());

        g_t56.fakeMain = reinterpret_cast<std::uintptr_t>(fakeMain.data());
        g_t56.fakeUnit = reinterpret_cast<std::uintptr_t>(fakeUnit.data());
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)   = g_t56.fakeMain;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhUnitPtr)   = g_t56.fakeUnit;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr) = reinterpret_cast<std::uintptr_t>(fakeRender.data());
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSNetworkPtr)  = reinterpret_cast<std::uintptr_t>(fakeNet.data());

        for (std::uint32_t i = 1U; i <= 11U; ++i) {
            const std::uintptr_t slotBase = static_cast<std::uintptr_t>(i) * tas::addr::kMainWorkerSlotStride;
            *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerSlotBase)    = 0x200U + i * 4U;
            *reinterpret_cast<std::uint32_t*>(fakeMain.data() + slotBase + tas::addr::kOffMainWorkerThreadIdOff)  = 6000U + i;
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

        // Build full-sized fake components (cpObjCollision = 0x5800B covers +0x5020 + 7*0x70 = +0x5330)
        std::vector<std::uint8_t> activeColl(0x5800U, 0U);
        std::vector<std::uint8_t> inactiveColl(0x5800U, 0U);
        std::vector<std::uint8_t> dirtyHitBufColl(0x5800U, 0U);
        std::vector<std::uint8_t> dirtyHitColl(0x5800U, 0U);
        std::vector<std::uint8_t> dirtyCoolColl(0x5800U, 0U);
        std::vector<std::uint8_t> emptyChain(0x400U, 0U);
        std::vector<std::uint8_t> activeChain(0x400U, 0U);
        std::vector<std::uint8_t> cleanBindCtrl(0x300U, 0U);
        std::vector<std::uint8_t> dirtyBindCtrl(0x300U, 0U);
        std::vector<std::uint8_t> cleanLightCtrl(0x100U, 0U);
        std::vector<std::uint8_t> activeLightCtrl(0x100U, 0U);
        std::vector<std::uint8_t> unknownComp(0x100U, 0U);
        std::vector<std::uint8_t> fakeRopeComp(0x100U, 0U);

        *reinterpret_cast<std::uintptr_t*>(activeColl.data())    = objCollVft;
        activeColl[tas::addr::kOffObjCollActiveFlag]             = 1U;
        *reinterpret_cast<std::uint32_t*>(activeColl.data() + tas::addr::kOffObjCollNodeCount) = 2U;

        // #255 §1: Static gimmick cpObjCollision keeps mNodeCount (+0x158) > 0 while inactive (!(+0x5C & 1)) -> MUST BE PURE!
        *reinterpret_cast<std::uintptr_t*>(inactiveColl.data())  = objCollVft;
        *reinterpret_cast<std::uint32_t*>(inactiveColl.data() + tas::addr::kOffObjCollNodeCount) = 4U;
        *reinterpret_cast<std::uintptr_t*>(inactiveColl.data() + tas::addr::kOffCompMoveNext) =
            reinterpret_cast<std::uintptr_t>(emptyChain.data());

        *reinterpret_cast<std::uintptr_t*>(dirtyHitBufColl.data()) = objCollVft;
        *reinterpret_cast<std::uintptr_t*>(dirtyHitBufColl.data() + tas::addr::kOffObjCollHitBuf) = 0xCAFE0000ULL;

        *reinterpret_cast<std::uintptr_t*>(dirtyHitColl.data())  = objCollVft;
        *reinterpret_cast<std::uint32_t*>(dirtyHitColl.data() + tas::addr::kOffObjCollHitSlotBase + 3U * tas::addr::kOffObjCollHitSlotStride) = 1U;

        *reinterpret_cast<std::uintptr_t*>(dirtyCoolColl.data()) = objCollVft;
        *reinterpret_cast<std::uintptr_t*>(dirtyCoolColl.data() + tas::addr::kOffObjCollCoolRefBase + 2U * tas::addr::kOffObjCollHitSlotStride) = 0xDEADU;

        *reinterpret_cast<std::uintptr_t*>(emptyChain.data())    = chainMgrVft;
        *reinterpret_cast<std::uint64_t*>(emptyChain.data() + tas::addr::kOffChainMgrCount) = 0ULL;

        *reinterpret_cast<std::uintptr_t*>(activeChain.data())   = chainMgrVft;
        *reinterpret_cast<std::uint64_t*>(activeChain.data() + tas::addr::kOffChainMgrCount) = 2ULL;

        *reinterpret_cast<std::uintptr_t*>(cleanBindCtrl.data()) = bindCtrlVft;
        *reinterpret_cast<std::uintptr_t*>(cleanBindCtrl.data() + tas::addr::kOffCompMoveNext) =
            reinterpret_cast<std::uintptr_t>(cleanLightCtrl.data());

        *reinterpret_cast<std::uintptr_t*>(dirtyBindCtrl.data()) = bindCtrlVft;
        dirtyBindCtrl[tas::addr::kOffBindCtrlInitFlag]           = 1U;

        *reinterpret_cast<std::uintptr_t*>(cleanLightCtrl.data())  = bindLightVft;
        *reinterpret_cast<std::uintptr_t*>(activeLightCtrl.data()) = bindLightVft;
        activeLightCtrl[tas::addr::kOffBindLightActiveFlag]        = 1U;

        *reinterpret_cast<std::uintptr_t*>(unknownComp.data())  = reinterpret_cast<std::uintptr_t>(unknownCompVftArr);
        *reinterpret_cast<std::uintptr_t*>(fakeRopeComp.data()) = reinterpret_cast<std::uintptr_t>(fakeRopeCompVftArr);

        // Helper mimicking real uMhModel::ctor default pre/post/tail callbacks (count=1, target=unit, fn0=defaultThunk)
        auto initDefaultGmCbs = [&](std::uint8_t* u) {
            const auto uAddr = reinterpret_cast<std::uintptr_t>(u);
            *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffMhModelPreCbTarget)  = uAddr;
            *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffMhModelPreCbFn0)     = exeBase + tas::addr::kRvaMhModelDefaultPreCbFn;
            *reinterpret_cast<std::uint64_t*>(u + tas::addr::kOffMhModelPreCbCount)    = 1ULL;
            *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffMhModelPostCbTarget) = uAddr;
            *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffMhModelPostCbFn0)    = exeBase + tas::addr::kRvaMhModelDefaultPostCbFn;
            *reinterpret_cast<std::uint64_t*>(u + tas::addr::kOffMhModelPostCbCount)   = 1ULL;
            *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffMhModelTailCbTarget) = uAddr;
            *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffMhModelTailCbFn0)    = exeBase + tas::addr::kRvaMhModelDefaultTailCbFn;
            *reinterpret_cast<std::uint64_t*>(u + tas::addr::kOffMhModelTailCbCount)   = 1ULL;
        };

        // Build Line 15 with 28 units: 19 pure (12 realistic ctor-default GM w/ +0x88 inactiveColl(mNodeCount=4)->emptyChain,
        // 4 pure ST w/ pure inactiveColl(mNodeCount=4), 2 idle IvyRope w/ +0x88 cpRope, 1 pure BindMI) + 9 serial rejections!
        std::vector<std::uint8_t> pureStColl(0x5800U, 0U);
        *reinterpret_cast<std::uintptr_t*>(pureStColl.data()) = objCollVft;
        *reinterpret_cast<std::uint32_t*>(pureStColl.data() + tas::addr::kOffObjCollNodeCount) = 4U;

        std::vector<std::vector<std::uint8_t>> l15Units(28U, std::vector<std::uint8_t>(0xA00U, 0U));
        std::vector<std::uintptr_t> expectedPure15;
        std::vector<std::uintptr_t> expectedSerial15;
        auto unit15Ptr = [&](std::size_t idx) -> std::uintptr_t {
            return reinterpret_cast<std::uintptr_t>(l15Units[idx].data());
        };
        for (std::size_t idx = 0U; idx < l15Units.size(); ++idx) {
            std::uint8_t* u = l15Units[idx].data();
            *reinterpret_cast<std::uint32_t*>(u + tas::addr::kOffUnitState) = tas::addr::kUnitStateActive;
            if (idx + 1U < l15Units.size()) {
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitNext) = unit15Ptr(idx + 1U);
            }
            if (idx < 12U) {
                // 12 realistic pure uGimmickModel: ctor-default pre/post/tailCb=1, +0x88 -> inactiveColl(mNodeCount=4) -> emptyChain, +0x9D8 -> emptyChain
                *reinterpret_cast<std::uintptr_t*>(u) = gmVft;
                initDefaultGmCbs(u);
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitCompListHead)    = reinterpret_cast<std::uintptr_t>(inactiveColl.data());
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffModelPrimaryColl)    = reinterpret_cast<std::uintptr_t>(inactiveColl.data());
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffGimmickModelChainMgr)= reinterpret_cast<std::uintptr_t>(emptyChain.data());
                expectedPure15.push_back(unit15Ptr(idx));
            } else if (idx == 12U) {
                // Serial #0: uGimmickModel with active cpObjCollision
                *reinterpret_cast<std::uintptr_t*>(u) = gmVft;
                initDefaultGmCbs(u);
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffModelPrimaryColl) = reinterpret_cast<std::uintptr_t>(activeColl.data());
                expectedSerial15.push_back(unit15Ptr(idx));
            } else if (idx >= 13U && idx <= 16U) {
                // 4 pure uGimmickSpeedTree with pure-inactive cpObjCollision (mNodeCount=4) in +0x88
                *reinterpret_cast<std::uintptr_t*>(u) = stVft;
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitCompListHead) = reinterpret_cast<std::uintptr_t>(pureStColl.data());
                expectedPure15.push_back(unit15Ptr(idx));
            } else if (idx == 17U) {
                // Serial #1: uGimmickModel with secondaryCtrl (+0x6B0) != 0
                *reinterpret_cast<std::uintptr_t*>(u) = gmVft;
                initDefaultGmCbs(u);
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffMhModelSecondaryCtrl) = 0x12345678ULL;
                expectedSerial15.push_back(unit15Ptr(idx));
            } else if (idx == 18U) {
                // Serial #2: uGimmickSpeedTree with unknown component in +0x88 (exercises rejectedComp(+88)!)
                *reinterpret_cast<std::uintptr_t*>(u) = stVft;
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitCompListHead) = reinterpret_cast<std::uintptr_t>(unknownComp.data());
                expectedSerial15.push_back(unit15Ptr(idx));
            } else if (idx == 19U || idx == 20U) {
                // 2 pure idle uIvyRope with non-null +0x88 (cpRope) — MUST STILL BE PURE!
                *reinterpret_cast<std::uintptr_t*>(u) = ivyVft;
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitCompListHead) = reinterpret_cast<std::uintptr_t>(fakeRopeComp.data());
                expectedPure15.push_back(unit15Ptr(idx));
            } else if (idx == 21U) {
                // Serial #3: swinging uIvyRope (state = 1)
                *reinterpret_cast<std::uintptr_t*>(u) = ivyVft;
                *reinterpret_cast<std::uint32_t*>(u + tas::addr::kOffIvyRopeState) = 1U;
                expectedSerial15.push_back(unit15Ptr(idx));
            } else if (idx == 22U) {
                // Serial #4: uGimmickModel with dirty hit slot (+0xA40) in cpObjCollision (+0x88)
                *reinterpret_cast<std::uintptr_t*>(u) = gmVft;
                initDefaultGmCbs(u);
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitCompListHead) = reinterpret_cast<std::uintptr_t>(dirtyHitColl.data());
                expectedSerial15.push_back(unit15Ptr(idx));
            } else if (idx == 23U) {
                // Serial #5: uGimmickModel with dirty cooldown weak-ref (+0x5020) in cpObjCollision (+0x88)
                *reinterpret_cast<std::uintptr_t*>(u) = gmVft;
                initDefaultGmCbs(u);
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitCompListHead) = reinterpret_cast<std::uintptr_t>(dirtyCoolColl.data());
                expectedSerial15.push_back(unit15Ptr(idx));
            } else if (idx == 24U) {
                // Serial #6: uGimmickModel with active cpChainManager (+0x9D8)
                *reinterpret_cast<std::uintptr_t*>(u) = gmVft;
                initDefaultGmCbs(u);
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffGimmickModelChainMgr) = reinterpret_cast<std::uintptr_t>(activeChain.data());
                expectedSerial15.push_back(unit15Ptr(idx));
            } else if (idx == 25U) {
                // 1 pure uBindBaseModelInstance living on Line 15
                *reinterpret_cast<std::uintptr_t*>(u) = bindMiVft;
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffBindModelCtrl) = reinterpret_cast<std::uintptr_t>(cleanBindCtrl.data());
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitCompListHead) = reinterpret_cast<std::uintptr_t>(cleanBindCtrl.data());
                expectedPure15.push_back(unit15Ptr(idx));
            } else if (idx == 26U) {
                // Serial #7: uGimmickModel with non-null hitBuf (+0x188) in cpObjCollision (+0x88) — MUST STILL REJECT!
                *reinterpret_cast<std::uintptr_t*>(u) = gmVft;
                initDefaultGmCbs(u);
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitCompListHead) = reinterpret_cast<std::uintptr_t>(dirtyHitBufColl.data());
                expectedSerial15.push_back(unit15Ptr(idx));
            } else {
                // Serial #8: uHumanClaw (non-whitelisted class)
                *reinterpret_cast<std::uintptr_t*>(u) = reinterpret_cast<std::uintptr_t>(clawVftArr);
                expectedSerial15.push_back(unit15Ptr(idx));
            }
        }

        // Build Line 10 with 24 units: 19 pure uBind* (10 BindMI + 5 BindST + 2 BindMNI + 2 BindSTNI)
        // interleaved with 5 serial units (1 uPlayer + 4 dirty/active/unknown-comp uBind*)!
        std::vector<std::vector<std::uint8_t>> l10Units(24U, std::vector<std::uint8_t>(0x600U, 0U));
        std::vector<std::uintptr_t> expectedPure10;
        std::vector<std::uintptr_t> expectedSerial10;
        auto unit10Ptr = [&](std::size_t idx) -> std::uintptr_t {
            return reinterpret_cast<std::uintptr_t>(l10Units[idx].data());
        };
        for (std::size_t idx = 0U; idx < l10Units.size(); ++idx) {
            std::uint8_t* u = l10Units[idx].data();
            *reinterpret_cast<std::uint32_t*>(u + tas::addr::kOffUnitState) = tas::addr::kUnitStateActive;
            if (idx + 1U < l10Units.size()) {
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitNext) = unit10Ptr(idx + 1U);
            }
            if (idx == 0U) {
                // Serial #0: uPlayer MUST ALWAYS stay in strict-order serial tail!
                *reinterpret_cast<std::uintptr_t*>(u) = reinterpret_cast<std::uintptr_t>(playerVftArr);
                expectedSerial10.push_back(unit10Ptr(idx));
            } else if (idx >= 1U && idx <= 10U) {
                // 10 pure uBindBaseModelInstance with cleanBindCtrl -> cleanLightCtrl
                *reinterpret_cast<std::uintptr_t*>(u) = bindMiVft;
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffBindModelCtrl)    = reinterpret_cast<std::uintptr_t>(cleanBindCtrl.data());
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitCompListHead) = reinterpret_cast<std::uintptr_t>(cleanBindCtrl.data());
                expectedPure10.push_back(unit10Ptr(idx));
            } else if (idx == 11U) {
                // Serial #1: uBindBaseModelInstance with dirtyFlag (+0x550) == 1
                *reinterpret_cast<std::uintptr_t*>(u) = bindMiVft;
                u[tas::addr::kOffBindModelDirtyFlag]  = 1U;
                expectedSerial10.push_back(unit10Ptr(idx));
            } else if (idx >= 12U && idx <= 16U) {
                // 5 pure uBindSpeedTree with cleanBindCtrl
                *reinterpret_cast<std::uintptr_t*>(u) = bindStVft;
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffBindSpeedTreeCtrl) = reinterpret_cast<std::uintptr_t>(cleanBindCtrl.data());
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitCompListHead)  = reinterpret_cast<std::uintptr_t>(cleanBindCtrl.data());
                expectedPure10.push_back(unit10Ptr(idx));
            } else if (idx == 17U) {
                // Serial #2: uBindBaseModelInstance with dirty direct ctrl (+0x560)
                *reinterpret_cast<std::uintptr_t*>(u) = bindMiVft;
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffBindModelCtrl) = reinterpret_cast<std::uintptr_t>(dirtyBindCtrl.data());
                expectedSerial10.push_back(unit10Ptr(idx));
            } else if (idx == 18U || idx == 19U) {
                // 2 pure uBindBaseModelNoInstance
                *reinterpret_cast<std::uintptr_t*>(u) = bindMniVft;
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitCompListHead) = reinterpret_cast<std::uintptr_t>(cleanLightCtrl.data());
                expectedPure10.push_back(unit10Ptr(idx));
            } else if (idx == 20U) {
                // Serial #3: uBindSpeedTree with activeLightCtrl (+0xD5 == 1) in +0x88
                *reinterpret_cast<std::uintptr_t*>(u) = bindStVft;
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitCompListHead) = reinterpret_cast<std::uintptr_t>(activeLightCtrl.data());
                expectedSerial10.push_back(unit10Ptr(idx));
            } else if (idx == 21U || idx == 22U) {
                // 2 pure uBindSpeedTreeNoInstance
                *reinterpret_cast<std::uintptr_t*>(u) = bindStniVft;
                expectedPure10.push_back(unit10Ptr(idx));
            } else {
                // Serial #4: uBindBaseModelNoInstance with unknownComp in +0x88
                *reinterpret_cast<std::uintptr_t*>(u) = bindMniVft;
                *reinterpret_cast<std::uintptr_t*>(u + tas::addr::kOffUnitCompListHead) = reinterpret_cast<std::uintptr_t>(unknownComp.data());
                expectedSerial10.push_back(unit10Ptr(idx));
            }
        }

        std::vector<std::uint8_t> l8Unit(0x200U, 0U);
        *reinterpret_cast<std::uintptr_t*>(l8Unit.data()) = reinterpret_cast<std::uintptr_t>(emVftArr);

        *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + tas::addr::kOffUnitMoveLineCount) = 40U;
        const std::uintptr_t l15Off = 15U * tas::addr::kUnitMoveLineStride;
        *reinterpret_cast<std::uintptr_t*>(fakeUnit.data() + l15Off + tas::addr::kOffUnitMoveLineHead)       = unit15Ptr(0U);
        *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + l15Off + tas::addr::kOffUnitMoveLineFlags)       = 1U;
        *reinterpret_cast<std::uint16_t*>(fakeUnit.data() + l15Off + tas::addr::kOffUnitMoveLineUnitCount)   = 28U;
        *reinterpret_cast<float*>(fakeUnit.data() + l15Off + tas::addr::kOffUnitMoveLineSpeedScale)          = 1.0f;
        *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + l15Off + tas::addr::kOffUnitMoveLineLateCount)   = 3U;

        const std::uintptr_t l10Off = 10U * tas::addr::kUnitMoveLineStride;
        *reinterpret_cast<std::uintptr_t*>(fakeUnit.data() + l10Off + tas::addr::kOffUnitMoveLineHead)       = unit10Ptr(0U);
        *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + l10Off + tas::addr::kOffUnitMoveLineFlags)       = 1U;
        *reinterpret_cast<std::uint16_t*>(fakeUnit.data() + l10Off + tas::addr::kOffUnitMoveLineUnitCount)   = 24U;
        *reinterpret_cast<float*>(fakeUnit.data() + l10Off + tas::addr::kOffUnitMoveLineSpeedScale)          = 1.0f;

        const std::uintptr_t l8Off = 8U * tas::addr::kUnitMoveLineStride;
        *reinterpret_cast<std::uintptr_t*>(fakeUnit.data() + l8Off + tas::addr::kOffUnitMoveLineHead)        = reinterpret_cast<std::uintptr_t>(l8Unit.data());
        *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + l8Off + tas::addr::kOffUnitMoveLineFlags)        = 1U;
        *reinterpret_cast<std::uint16_t*>(fakeUnit.data() + l8Off + tas::addr::kOffUnitMoveLineUnitCount)    = 1U;
        *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + l8Off + tas::addr::kOffUnitMoveLineLateCount)    = 1U;

        if (!Test56_CheckCensus(exeBase, exeEnd)) return false;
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

        g_t52.failNextObsReg = false;
        const std::uint32_t obsRegBase56   = g_t52.obsRegCount;
        const std::uint32_t obsUnregBase56 = g_t52.obsUnregCount;
        EXPECT(eng.Init(&host, 56U), "Test 56(2): TasEngine::Init failed");
        EXPECT(eng.GetStatusSnapshot().installedHookMask == 0x7FFFFFFFU,
               "Test 56(2): expected 31-hook mask 0x7FFFFFFF, got 0x%X", eng.GetStatusSnapshot().installedHookMask);
        EXPECT(g_t52.obsRegCount == obsRegBase56 && !eng.IsFfMtObserverRegistered(),
               "Test 56(2): Init() must NOT register GlobalObserver");
        eng.SetUnitMoveLineTargetsForTest(&Mock_ExecuteJob_56, &Mock_UnitGenericMove_56);

        const auto callMain     = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaMainUpdateTiming);
        const auto callNetMove  = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaNetworkMove);
        const auto callMoveLine = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uint32_t)>(exeBase + tas::addr::kRvaUnitMoveLine);
        const std::uintptr_t netPtr = reinterpret_cast<std::uintptr_t>(fakeNet.data());

        // Record 20 frames -> Idle/Record MUST NOT skip sNetwork::move, MUST keep Line 15 & Line 10 serial, and keep GlobalObserver unregistered!
        callMain(g_t56.fakeMain);
        EXPECT(eng.StartRecord("t56_tape", false), "Test 56(2): StartRecord failed");
        for (int f = 0; f < 20; ++f) callMain(g_t56.fakeMain);
        callNetMove(netPtr);
        callMoveLine(g_t56.fakeUnit, 15U);
        callMoveLine(g_t56.fakeUnit, 10U);
        EXPECT(g_t56.netMoveCalls == 1U && eng.GetNetworkMoveSkippedCount() == 0ULL &&
               g_t56.origMoveLineCalls == 2U && g_t56.execJobCalls == 0U &&
               g_t52.obsRegCount == obsRegBase56 && !eng.IsFfMtObserverRegistered(),
               "Test 56(2): Recording must pass through sNetwork::move/L15/L10 and keep GlobalObserver unregistered");
        EXPECT(eng.Stop(), "Test 56(2): Stop failed");
        callMain(g_t56.fakeMain);

        // Start Playing -> tick once to enter Playing (1x: observer still OFF), then enable Turbo + ff_mode=skip (500ms) -> next tick is PREVIEW + FF-MT ON!
        EXPECT(eng.StartPlay("t56_tape", false), "Test 56(2): StartPlay failed");
        callMain(g_t56.fakeMain);
        EXPECT(g_t52.obsRegCount == obsRegBase56 && !eng.IsFfMtObserverRegistered(),
               "Test 56(2): 1x Playing must keep GlobalObserver unregistered");
        EXPECT(eng.SetFfMode(tas::TasFfMode::RenderSkip, 500U), "Test 56(2): SetFfMode skip/500");
        EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 56(2): SetFastForward failed");
        callMain(g_t56.fakeMain);
        EXPECT(!eng.IsRenderSkipQueuedThisTick() && eng.IsFfMtActive() &&
               g_t52.obsRegCount == obsRegBase56 + 1U && eng.IsFfMtObserverRegistered(),
               "Test 56(2): Frame 1 must be preview + FF-MT ON + GlobalObserver armed");

        // Preview frame: sNetwork::move MUST NOT skip!
        callNetMove(netPtr);
        EXPECT(g_t56.netMoveCalls == 2U && eng.GetNetworkMoveSkippedCount() == 0ULL,
               "Test 56(2): Preview frame must NOT skip sNetwork::move");

        // Frame 2 (<500ms later): NON-PREVIEW frame!
        callMain(g_t56.fakeMain);
        EXPECT(eng.IsRenderSkipQueuedThisTick(), "Test 56(2): Frame 2 must be non-preview");

        // (a) Tier 1 — Strictly offline (Session 0 = 0, Session 1 = 0) -> SKIP sNetwork::move!
        callNetMove(netPtr);
        EXPECT(g_t56.netMoveCalls == 2U && eng.GetNetworkMoveSkippedCount() == 1ULL,
               "Test 56(2): Strictly offline non-preview must skip sNetwork::move");

        // (b) Tier 2 — Solo quest in Online Hub Lobby (Session 1 +0xBFF0 = 1, !IsMultiplayerQuestLive()):
        //     Within 100ms of preview -> throttled (skipped); after >=100ms elapsed -> runs 10Hz heartbeat; immediate next -> skipped!
        fakeLDb[tas::addr::kOffSessionDbOnlineFlags] = 1U;
        callNetMove(netPtr);
        EXPECT(g_t56.netMoveCalls == 2U && eng.GetNetworkMoveSkippedCount() == 2ULL,
               "Test 56(2): Online-lobby solo quest within 100ms of preview must throttle sNetwork::move");
        eng.BackdateLastNetMoveMsForTest(150ULL);
        callNetMove(netPtr);
        EXPECT(g_t56.netMoveCalls == 3U && eng.GetNetworkMoveSkippedCount() == 2ULL,
               "Test 56(2): Online-lobby solo quest >=100ms must run 10Hz sNetwork::move heartbeat");
        callNetMove(netPtr);
        EXPECT(g_t56.netMoveCalls == 3U && eng.GetNetworkMoveSkippedCount() == 3ULL,
               "Test 56(2): Immediate next online-lobby solo tick must skip again");
        fakeLDb[tas::addr::kOffSessionDbOnlineFlags] = 0U;

        // (c) Multiplayer Quest Session (Session 0 +0xBFF0 = 1, memberCount = 2 -> IsMultiplayerQuestLive() == true) -> NEVER skip!
        fakeQDb[tas::addr::kOffSessionDbOnlineFlags] = 1U;
        *reinterpret_cast<std::uint32_t*>(fakeQDb.data() + tas::addr::kOffSessionDbMemberCount) = 2U;
        callNetMove(netPtr);
        callNetMove(netPtr);
        EXPECT(g_t56.netMoveCalls == 5U && eng.GetNetworkMoveSkippedCount() == 3ULL,
               "Test 56(2): Multiplayer Quest Session must NEVER skip or throttle sNetwork::move");
        fakeQDb[tas::addr::kOffSessionDbOnlineFlags] = 0U;
        *reinterpret_cast<std::uint32_t*>(fakeQDb.data() + tas::addr::kOffSessionDbMemberCount) = 0U;

        // (d) Line 15 Split-Pass Selective MT: 19 pure via executeJob @ 8T + 9 serial in exact order @ 1T!
        g_t56.serialOrderUnits.clear();
        g_t56.serialObservedCC.clear();
        callMoveLine(g_t56.fakeUnit, 15U);
        EXPECT(g_t56.execJobCalls == 1U && g_t56.obsExecJobCC == 8U && g_t56.obsExecJobD0 == 1U &&
               g_t56.obsExecJobMask == tas::FfMtScopeBit(tas::kFfMtScopeMoveLine15) &&
               g_t56.obsExecJobCount == 19U && g_t56.execJobUnits == expectedPure15,
               "Test 56(2): Line 15 MT batch mismatch (calls=%u cc=%u mask=0x%X cnt=%u)",
               g_t56.execJobCalls, g_t56.obsExecJobCC, g_t56.obsExecJobMask, g_t56.obsExecJobCount);
        EXPECT(g_t56.serialOrderUnits == expectedSerial15 && g_t56.serialObservedCC.size() == 9U,
               "Test 56(2): Line 15 serial tail units or order mismatch!");
        for (std::uint32_t cc : g_t56.serialObservedCC) {
            EXPECT(cc == 1U, "Test 56(2): L15 serial tail unit observed sMain+0xCC=%u instead of 1!", cc);
        }
        EXPECT(*reinterpret_cast<const std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum) == 1U &&
               eng.GetFfMtActiveScopeMaskForTest() == 0U &&
               eng.GetFfMtStatusSnapshot().scopeEntries[tas::kFfMtScopeMoveLine15] == 1ULL &&
               eng.GetFfMtStatusSnapshot().l15MtUnits == 19ULL &&
               eng.GetFfMtStatusSnapshot().l15SerialUnits == 9ULL,
               "Test 56(2): Line 15 post-MT restore / counters mismatch");

        // (d2) Line 10 Split-Pass Selective MT: 19 pure uBind* via executeJob @ 8T (scope=0x100 MoveL10) + 5 serial (uPlayer + dirty uBind*) @ 1T!
        g_t56.serialOrderUnits.clear();
        g_t56.serialObservedCC.clear();
        callMoveLine(g_t56.fakeUnit, 10U);
        EXPECT(g_t56.execJobCalls == 2U && g_t56.obsExecJobCC == 8U && g_t56.obsExecJobD0 == 1U &&
               g_t56.obsExecJobMask == tas::FfMtScopeBit(tas::kFfMtScopeMoveLine10) &&
               g_t56.obsExecJobCount == 19U && g_t56.execJobUnits == expectedPure10,
               "Test 56(2): Line 10 MT batch mismatch (calls=%u cc=%u mask=0x%X cnt=%u)",
               g_t56.execJobCalls, g_t56.obsExecJobCC, g_t56.obsExecJobMask, g_t56.obsExecJobCount);
        EXPECT(g_t56.serialOrderUnits == expectedSerial10 && g_t56.serialObservedCC.size() == 5U,
               "Test 56(2): Line 10 serial tail units (uPlayer + dirty uBind*) or order mismatch!");
        for (std::uint32_t cc : g_t56.serialObservedCC) {
            EXPECT(cc == 1U, "Test 56(2): L10 serial tail unit observed sMain+0xCC=%u instead of 1!", cc);
        }
        EXPECT(*reinterpret_cast<const std::uint32_t*>(fakeMain.data() + tas::addr::kOffMainThreadNum) == 1U &&
               eng.GetFfMtActiveScopeMaskForTest() == 0U &&
               eng.GetFfMtStatusSnapshot().scopeEntries[tas::kFfMtScopeMoveLine10] == 1ULL &&
               eng.GetFfMtStatusSnapshot().l10MtUnits == 19ULL &&
               eng.GetFfMtStatusSnapshot().l10SerialUnits == 5ULL,
               "Test 56(2): Line 10 post-MT restore / counters mismatch");

        // (e) Non-split Line 8 must pass straight through to orig!
        const std::uint32_t origBefore8 = g_t56.origMoveLineCalls;
        callMoveLine(g_t56.fakeUnit, 8U);
        EXPECT(g_t56.origMoveLineCalls == origBefore8 + 1U && g_t56.lastOrigMoveLine == 8U && g_t56.execJobCalls == 2U,
               "Test 56(2): Non-split Line 8 must pass through directly to orig");

        // (f) Non-empty pending setup/kill queue on Line 15 must fall back cleanly to orig!
        *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + l15Off + tas::addr::kOffUnitMoveLineKillCnt) = 1U;
        callMoveLine(g_t56.fakeUnit, 15U);
        EXPECT(g_t56.origMoveLineCalls == origBefore8 + 2U && g_t56.lastOrigMoveLine == 15U && g_t56.execJobCalls == 2U,
               "Test 56(2): Line 15 with non-empty kill queue must fall back to orig");
        *reinterpret_cast<std::uint32_t*>(fakeUnit.data() + l15Off + tas::addr::kOffUnitMoveLineKillCnt) = 0U;

        if (!Test56_CheckProfAndTripwire(eng, exeBase, tasDir, iniPath, unit15Ptr(0U), unit15Ptr(27U), reinterpret_cast<std::uintptr_t>(fakeMain.data()), obsUnregBase56)) return false;
    }

    std::printf("[PASS] Test 56: Dual-tier sNetwork::move (#19), Line 15 & Line 10 split-pass MT/SEH/tripwire (#20), [B2] v50 & extended [D]/rejectedComp(+88) verified!\n");
    return true;
}
