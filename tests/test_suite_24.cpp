// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 24
// ============================================================================
#include "test_common.h"

bool Test_TurboTier2RenderSkip_StateMachineHooksIpcAndIni() {
    if (!Test44_PartA()) return false;
    // --- Part B: Live 9-Hook `TasEngine` Integration (`Hook_DispatchRenderWorkers @ 0x0229CD20U`,
    //             DX12 & DX11 Live Neutralization, Zero-D3D-Mutation Guard, IPC `SetFfMode`,
    //             SHM v2, `mhw_tas.ini` Persistence & Hot-Reload `Shutdown()`) ---
    {
        constexpr std::size_t kFakeExeSize = 0x05200000U;
        void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
        EXPECT(fakeExe != nullptr, "Test 44(B): VirtualAlloc reserve failed");
        if (!fakeExe) return false;

        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
        const auto exeEnd  = exeBase + kFakeExeSize;

        struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
        const SynthStub kStubs[tas::addr::kHookCount] = {
            { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
            { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } },
        { 1U, { 0xC3 } }, { 7U, { 0xB0, 0x01, 0x41, 0x5D, 0x5E, 0x5B, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 5U, { 0x48, 0x83, 0xC4, 0x38, 0xC3 } },
        { 1U, { 0xC3 } }, { 5U, { 0x5F, 0x5E, 0x5B, 0x5D, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0xC3 } },
        { 3U, { 0x5F, 0x5D, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 8U, { 0x48, 0x83, 0xC4, 0x68, 0x41, 0x5D, 0x5E, 0xC3 } }, { 3U, { 0xB0, 0x01, 0xC3 } }
        };

        auto emitAbsJmp = [](std::uintptr_t at, std::uintptr_t target) {
            auto* p = reinterpret_cast<std::uint8_t*>(at);
            p[0] = 0xFFU; p[1] = 0x25U;
            std::memset(p + 2U, 0, 4U);
            const std::uint64_t addr64 = static_cast<std::uint64_t>(target);
            std::memcpy(p + 6U, &addr64, 8U);
        };

        for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
            const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
            const std::uintptr_t site = exeBase + sp.rva;
            EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
                   "Test 44(B): commit hook page %zu failed", i);
            std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
            if (i == 0U) {
                emitAbsJmp(site + sp.patchLen, reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15));
            } else if (i == tas::addr::kHookDispatchRenderWorkers) {
                emitAbsJmp(site + sp.patchLen, reinterpret_cast<std::uintptr_t>(&FakeDispatchRenderOrig44));
            } else {
                std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
            }
            ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 64U);
        }

        const std::uintptr_t rvas[] = {
            tas::addr::kRvaSMhMainPtr, tas::addr::kRvaSMhRenderPtr,
            tas::addr::kRvaSMhPadPtr, tas::addr::kRvaSMhGuiPtr,
            tas::addr::kRvaSMhKeyboardPtr, tas::addr::kRvaSMhMousePtr, tas::addr::kRvaSMousePtr,
            tas::addr::kRvaSPlayerPtr, tas::addr::kRvaSQuestPtr, tas::addr::kRvaIsD3D12Flag,
            tas::addr::kRvaDrawPassKeyTable
        };
        for (std::uintptr_t rva : rvas) {
            EXPECT(::VirtualAlloc(reinterpret_cast<void*>((exeBase + rva) & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
                   "Test 44(B): commit singleton page failed");
        }

        // Seed synthetic `.rdata` drawPass/subKey table at `kRvaDrawPassKeyTable` (0x0354CB70U)
        auto* fakePassTable = reinterpret_cast<std::uint32_t*>(exeBase + tas::addr::kRvaDrawPassKeyTable);
        fakePassTable[tas::addr::kDrawPassIdxPrimPostMove]       = 0x01U;
        fakePassTable[tas::addr::kDrawPassIdxPrimPostMove + 1U]  = 0x000150U;
        fakePassTable[tas::addr::kDrawPassIdxNPrimUpdate]        = 0x02U;
        fakePassTable[tas::addr::kDrawPassIdxNPrimUpdate + 1U]   = 0x000600U;
        fakePassTable[tas::addr::kDrawPassIdxNPrimReflPass]      = 0x05U;
        fakePassTable[tas::addr::kDrawPassIdxNPrimReflPass + 1U] = 0x0009F0U;
        fakePassTable[tas::addr::kDrawPassIdxNPrimLightPass]     = 0x06U;
        fakePassTable[tas::addr::kDrawPassIdxNPrimLightPass + 1U]= 0x000C30U;
        const std::uint32_t kLiveNPrimUpdKey  = tas::PreserveComputeKeySet::PackSortKey(0x02U, 0x000600U);
        const std::uint32_t kLiveNPrimReflKey = tas::PreserveComputeKeySet::PackSortKey(0x05U, 0x0009F0U);
        const std::uint32_t kLivePostFxCsKey  = tas::PreserveComputeKeySet::PackSortKey(0x07U, 0x000EE0U);

        alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeMhRender(0x80000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakePad(0x2000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeKb(0x4000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeMouse(0x2000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakePlayer(0x16000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeGuiObj(0x16000U, 0U);

        const auto mhMainPtr   = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
        const auto mhRenderPtr = reinterpret_cast<std::uintptr_t>(fakeMhRender.data());
        const auto padPtr      = reinterpret_cast<std::uintptr_t>(fakePad.data());
        const auto kbPtr       = reinterpret_cast<std::uintptr_t>(fakeKb.data());
        const auto mousePtr    = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
        const auto sMousePtr   = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());
        const auto sPlayerPtr  = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
        const auto plPtr       = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
        const auto sQuestPtr   = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());

        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = mhRenderPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhGuiPtr)      = reinterpret_cast<std::uintptr_t>(fakeGuiObj.data());
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;
        *reinterpret_cast<std::uint8_t*>(exeBase + tas::addr::kRvaIsD3D12Flag)      = 1U; // Start in DX12 mode

        *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 1U;
        *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 1U;
        *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainTargetFps)                = 60.0f;
        *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)            = 0x0EU;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)               = 0x01U;
        *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
        *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U)                             = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU)                             = 66845U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U)                             = 2U;

        // Sentinel `sMhRender` D3D/threading registers: MUST NEVER BE MUTATED by `rng_tas.dll`!
        constexpr std::size_t kOffQueryCntSentinel = 0x1F4F8U;
        *reinterpret_cast<std::uint8_t*>(mhRenderPtr + tas::addr::kOffRenderBusy)          = 0U;
        *reinterpret_cast<std::uint8_t*>(mhRenderPtr + tas::addr::kOffRenderParallel)      = 1U;
        *reinterpret_cast<std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderDrawBufParity)= 0U;
        *reinterpret_cast<std::uint64_t*>(mhRenderPtr + kOffQueryCntSentinel)              = 77ULL;
        *reinterpret_cast<std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval) = 1U;

        // Live per-frame mock command buffers (re-seeded before every dispatch)
        struct alignas(16) LiveCmd { std::uint8_t b[0x60]{}; };
        LiveCmd liveDx12Cmds[10]{};
        tas::DrawCmdEntry liveDx12List[10]{};
        LiveCmd liveDx11Cmds[6]{};
        tas::DrawCmdEntry liveDx11List[2][6]{};
        constexpr std::uintptr_t kLiveFakeBar = 0x0000000055551000ULL;

        auto resetLiveCmds = [&]() {
            std::memset(liveDx12Cmds, 0, sizeof(liveDx12Cmds));
            // 0: 3D draw no-barrier (0x01)
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[0].b) = 0x01U;
            // 1: 3D draw with-barrier (0x03)
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[1].b) = 0x03U;
            *reinterpret_cast<std::uintptr_t*>(liveDx12Cmds[1].b + tas::kDrawCmdOffBarrierPtr) = kLiveFakeBar;
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[1].b + tas::kDrawCmdOffOp0BCount)   = 11U;
            // 2: sMhGUI HUD draw (0x01, drawPass 0x11, != 0x8FFFFFFF)
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[2].b) = 0x01U;
            // 3: UNMATCHED op 0x16 mode=2 (DX12 default +0xA2=1, +0xA4=0) -> preserved, must NOT disable post-FX compute neutralization!
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[3].b) = tas::kDrawOpBarrierSync;
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[3].b + 0x18U) = 2U;
            // 4: nPrim_post1 compute (0x06, kLiveNPrimUpdKey) -> MUST preserve via `.rdata` table!
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[4].b) = 0x06U;
            // 5: 4K post-FX compute (0x06, kLivePostFxCsKey) AFTER unmatched op 0x16 -> MUST neutralize!
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[5].b) = 0x06U;
            // 6: System_CopyToBackBuffer (0x00, 0x8FFFFFFF) -> MUST preserve!
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[6].b) = 0x00U;
            // 7: drawPass == 0 one-shot Draw (0x00, PrecomputeEnvironmentBRDF / uSpecularProbe) -> MUST preserve!
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[7].b) = 0x00U;
            // 8: drawPass == 0 ClearRT (0x08, mTextureStream) -> MUST preserve!
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[8].b) = 0x08U;
            // 9: DX12 cpUpdateBufferFromMesh compute (0x06, dp=2, subKey=0x64) -> MUST preserve!
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[9].b) = 0x06U;

            liveDx12List[0] = { (0x02U << 27U) | 1U, 0U, &liveDx12Cmds[0] };
            liveDx12List[1] = { (0x02U << 27U) | 2U, 0U, &liveDx12Cmds[1] };
            liveDx12List[2] = { (0x11U << 27U) | 3U, 0U, &liveDx12Cmds[2] };
            liveDx12List[3] = { kLiveNPrimUpdKey,    0U, &liveDx12Cmds[3] };
            liveDx12List[4] = { kLiveNPrimUpdKey,    0U, &liveDx12Cmds[4] };
            liveDx12List[5] = { kLivePostFxCsKey,    0U, &liveDx12Cmds[5] };
            liveDx12List[6] = { tas::kDrawCopyToBackBufferSortKey, 0U, &liveDx12Cmds[6] };
            liveDx12List[7] = { (0x00U << 27U) | 7U, 0U, &liveDx12Cmds[7] };
            liveDx12List[8] = { (0x00U << 27U) | 8U, 0U, &liveDx12Cmds[8] };
            liveDx12List[9] = { tas::kSortKeyCpUpdateBufFromMeshDx12, 0U, &liveDx12Cmds[9] };

            *reinterpret_cast<std::uintptr_t*>(mhRenderPtr + tas::addr::kOffRenderDx12FlatEntries) =
                reinterpret_cast<std::uintptr_t>(liveDx12List);
            *reinterpret_cast<std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderDx12FlatCount) = 10U;

            std::memset(liveDx11Cmds, 0, sizeof(liveDx11Cmds));
            *reinterpret_cast<std::uint32_t*>(liveDx11Cmds[0].b) = 0x01U; // 3D draw -> neutralize
            *reinterpret_cast<std::uint32_t*>(liveDx11Cmds[1].b) = 0x06U; // nPrim_post1 compute -> preserve!
            *reinterpret_cast<std::uint32_t*>(liveDx11Cmds[2].b) = 0x06U; // Post-FX compute -> neutralize!
            *reinterpret_cast<std::uint32_t*>(liveDx11Cmds[3].b) = 0x00U; // CopyToBackBuffer -> preserve!
            *reinterpret_cast<std::uint32_t*>(liveDx11Cmds[4].b) = 0x0AU; // drawPass==0 Blit -> preserve!
            *reinterpret_cast<std::uint32_t*>(liveDx11Cmds[5].b) = 0x06U; // WaterWaveComputeHeightMap (dp=5) -> preserve!
            for (int p = 0; p < 2; ++p) {
                liveDx11List[p][0] = { (0x02U << 27U) | 1U, 0U, &liveDx11Cmds[0] };
                liveDx11List[p][1] = { kLiveNPrimReflKey,   0U, &liveDx11Cmds[1] };
                liveDx11List[p][2] = { kLivePostFxCsKey,    0U, &liveDx11Cmds[2] };
                liveDx11List[p][3] = { tas::kDrawCopyToBackBufferSortKey, 0U, &liveDx11Cmds[3] };
                liveDx11List[p][4] = { (0x00U << 27U) | 9U, 0U, &liveDx11Cmds[4] };
                liveDx11List[p][5] = { tas::kSortKeyWaterWaveDx11, 0U, &liveDx11Cmds[5] };
                *reinterpret_cast<std::uintptr_t*>(mhRenderPtr + tas::addr::kOffRenderDrawEntries +
                                                   static_cast<std::size_t>(p) * sizeof(std::uintptr_t)) =
                    reinterpret_cast<std::uintptr_t>(liveDx11List[p]);
                *reinterpret_cast<std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderDrawEntryCount +
                                                  static_cast<std::size_t>(p) * sizeof(std::uint32_t)) = 6U;
            }
        };
        resetLiveCmds();

        MhwRngHostApi host{};
        host.apiVersion      = kMhwRngApiVersion;
        host.structSize      = sizeof(MhwRngHostApi);
        host.exeBase         = exeBase;
        host.exeEnd          = exeEnd;
        host.GetSubPluginDir = &Fake_GetSubPluginDir;
        host.Log             = &Fake_Log;
        host.ChatPrint       = &Fake_ChatPrint;
        host.ChatPrintf      = &Fake_ChatPrintf;
        host.ChatPrintAsync  = &Fake_ChatPrintAsync;
        host.ChatPrintfAsync = &Fake_ChatPrintfAsync;
        host.SetEngineMode   = &Fake_SetEngineMode;
        host.GetEngineMode   = &Fake_GetEngineMode;
        host.ResetEpoch      = &Fake_ResetEpoch;
        host.GetMasterSeed   = &Fake_GetMasterSeed;

        ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
        ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
        const std::string iniPath  = "build\\test_tas_engine_tmp\\tas\\mhw_tas.ini";
        const std::string tapePath = "build\\test_tas_engine_tmp\\tas\\ut44_rskip.mtas";
        const std::string fpPath   = "build\\test_tas_engine_tmp\\tas\\ut44_rskip.fp.bin";
        ::DeleteFileA(iniPath.c_str());
        ::DeleteFileA(tapePath.c_str());
        ::DeleteFileA(fpPath.c_str());

        {
            tas::PagedFrameBuffer buf;
            for (int f = 0; f < 30; ++f) {
                tas::TasFrame fr{};
                fr.flags = tas::kTasFrameFlagHasPad0;
                fr.pad[0].on = tas::kPadBitRB;
                EXPECT(buf.pushBack(fr), "Test 44(B): seed pushBack failed");
            }
            tas::TasTapeMeta meta{};
            meta.questId = 66845U;
            meta.fps     = 60.0f;
            std::vector<tas::TasTapeMarker> mks;
            std::string err;
            EXPECT(tas::SaveTapeMtas(tapePath.c_str(), buf, meta, mks, &err),
                   "Test 44(B): SaveTapeMtas failed: %s", err.c_str());
        }

        auto& eng = tas::TasEngine::Instance();
        struct Cleanup44 {
            tas::TasEngine& e;
            std::string ini, tp, fp;
            void* exeMem;
            ~Cleanup44() {
                e.Shutdown();
                ::DeleteFileA(ini.c_str());
                ::DeleteFileA(tp.c_str());
                ::DeleteFileA(fp.c_str());
                if (exeMem) ::VirtualFree(exeMem, 0U, MEM_RELEASE);
            }
        } cleanup44{ eng, iniPath, tapePath, fpPath, fakeExe };

        EXPECT(eng.Init(&host, 1U), "Test 44(B1): Init failed on 30 hooks");
        EXPECT(eng.GetStatusSnapshot().installedHookMask == 0x7FFFFFFFU,
               "Test 44(B1): Expected installedHookMask 0x7FFFFFFF, got 0x%X", eng.GetStatusSnapshot().installedHookMask);
        EXPECT(eng.GetFfMode() == tas::TasFfMode::RenderSkip && eng.GetFfPreviewMs() == 100U && !eng.IsRenderSkipActive(),
               "Test 44(B1): Default ffMode should be RenderSkip/100ms/inactive");

        using TickFn     = void(__fastcall*)(std::uintptr_t);
        using DispatchFn = void(__fastcall*)(std::uintptr_t);
        const auto callMain       = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
        const auto callRenderMove = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhRenderMove);
        const auto callDispatch   = reinterpret_cast<DispatchFn>(exeBase + tas::addr::kRvaDispatchRenderWorkers);

        // Emulate real MHW frame order:
        //   1. sMain::updateTiming (Hook #0 -> UpdateRenderSkipForTick queues deferred writeParity)
        //   2. sRender::beginFrame flips sMhRender+0x1F200 (when mRenderingBusy == 0)
        //   3. sMhRender::move (Hook #9 -> CommitWriteParity commits curParity after beginFrame)
        //   4. sRender::dispatchRenderWorkers (Hook #8 -> consumes readParity = curParity ^ 1, neutralizes if skip, ALWAYS calls orig!)
        auto runFrame = [&]() {
            resetLiveCmds();
            callMain(mhMainPtr);
            auto* parityPtr = reinterpret_cast<std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderDrawBufParity);
            *parityPtr ^= 1U;
            callRenderMove(mhRenderPtr);
            callDispatch(mhRenderPtr);
        };

        // B2. IPC `SetFfMode` + SHM v2 + `mhw_tas.ini` persistence & reload
        {
            std::atomic<bool> pumpRun{ true };
            std::thread pumper([&]() {
                while (pumpRun.load(std::memory_order_acquire)) {
                    runFrame();
                    ::Sleep(4U);
                }
            });
            studio::StudioIpcClient cli;
            struct Guard44 {
                std::atomic<bool>& r; std::thread& t; studio::StudioIpcClient& c;
                ~Guard44() { c.Disconnect(); r.store(false, std::memory_order_release); if (t.joinable()) t.join(); }
            } guard{ pumpRun, pumper, cli };

            EXPECT(cli.Connect(::GetCurrentProcessId()), "Test 44(B2): IPC connect failed: %s", cli.LastError().c_str());
            std::string rpcMsg;
            EXPECT(!cli.SetFfMode(9U, 100U, &rpcMsg), "Test 44(B2): Out-of-range ffMode=9 must be rejected");
            EXPECT(cli.SetFfMode(static_cast<std::uint8_t>(tas::TasFfMode::Render), 250U, &rpcMsg),
                   "Test 44(B2): IPC SetFfMode(Render, 250) failed: %s", cli.LastError().c_str());
            ::Sleep(20U);
            tas::TasShmBody shm{};
            EXPECT(cli.PollShm(shm) &&
                   shm.ffMode == static_cast<std::uint8_t>(tas::TasFfMode::Render) &&
                   shm.ffPreviewMs == 250U &&
                   shm.renderSkipActive == 0U,
                   "Test 44(B2): SHM v2 mismatch after SetFfMode(Render, 250) (mode=%u ms=%u act=%u)",
                   static_cast<unsigned>(shm.ffMode), static_cast<unsigned>(shm.ffPreviewMs),
                   static_cast<unsigned>(shm.renderSkipActive));

            EXPECT(cli.SetFfMode(static_cast<std::uint8_t>(tas::TasFfMode::RenderSkip), 500U, &rpcMsg),
                   "Test 44(B2): IPC SetFfMode(RenderSkip, 500) failed: %s", cli.LastError().c_str());
            ::Sleep(20U);
            EXPECT(cli.PollShm(shm) &&
                   shm.ffMode == static_cast<std::uint8_t>(tas::TasFfMode::RenderSkip) &&
                   shm.ffPreviewMs == 500U,
                   "Test 44(B2): SHM v2 mismatch after SetFfMode(RenderSkip, 500)");
        }

        std::string iniText;
        EXPECT(ReadTextFileToString(iniPath.c_str(), iniText) &&
               iniText.find("ff_mode = skip") != std::string::npos &&
               iniText.find("ff_preview_ms = 500") != std::string::npos,
               "Test 44(B2): mhw_tas.ini missing ff_mode/ff_preview_ms:\n%s", iniText.c_str());

        eng.Shutdown();
        EXPECT(eng.Init(&host, 1U), "Test 44(B2): Re-Init failed");
        EXPECT(eng.GetFfMode() == tas::TasFfMode::RenderSkip && eng.GetFfPreviewMs() == 500U,
               "Test 44(B2): Re-Init did not restore ff_mode=skip / ff_preview_ms=500 from mhw_tas.ini");

        // B3. Recording mode MUST NEVER neutralize commands (and MUST forward orig verbatim)
        g_mockDispatch44 = MockDispatchRender44{};
        EXPECT(eng.StartRecord("ut44_rskip", false), "Test 44(B3): StartRecord failed");
        runFrame();
        runFrame();
        EXPECT(!eng.IsRenderSkipActive() &&
               g_mockDispatch44.origCalls == 2U &&
               g_mockDispatch44.lastSMhRender == mhRenderPtr &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask) == 0x01U &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[1].b) & tas::kDrawOpMask) == 0x03U,
               "Test 44(B3): Recording must pass commands through unmodified (act=%d calls=%u)",
               eng.IsRenderSkipActive() ? 1 : 0, g_mockDispatch44.origCalls);
        EXPECT(eng.AbortRecord(), "Test 44(B3): AbortRecord failed");
        runFrame();

        // B4. Live `Playing + Turbo + RenderSkip (500ms)` in DX12 parallel mode (`mParallelRendering=1`):
        //   - Frame 0: initial preview queued -> NOT neutralized
        //   - Frame 1: skip queued into parity P1; RenderingThread executes Frame 0 (NOT neutralized!)
        //   - Frame 2: skip queued into parity P0; RenderingThread executes Frame 1 -> NEUTRALIZED!
        EXPECT(eng.StartPlay("ut44_rskip", false), "Test 44(B4): StartPlay failed");
        runFrame(); // Processes StartPlay -> Playing (F0)
        EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 44(B4): SetFastForward failed");

        g_mockDispatch44 = MockDispatchRender44{};
        runFrame(); // Tick 0: initial preview queued; RenderingThread runs pre-FF frame (not neutralized)
        EXPECT(eng.IsRenderSkipActive() && g_mockDispatch44.origCalls == 1U &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask) == 0x01U,
               "Test 44(B4 T0): Initial preview tick must NOT neutralize");

        runFrame(); // Tick 1: skip queued; RenderingThread runs Tick 0 (initial preview -> NOT neutralized!)
        EXPECT(eng.IsRenderSkipActive() && g_mockDispatch44.origCalls == 2U &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask) == 0x01U,
               "Test 44(B4 T1): RenderingThread executing Tick 0 preview must NOT neutralize");

        // Tick 2..5: RenderingThread executes Tick 1..4 -> ALL MUST neutralize DX12 commands,
        // preserve nPrim_post1 compute (via `.rdata` table), neutralize post-FX compute even after
        // unmatched op 0x16 mode=2, and preserve 0x8FFFFFFF!
        for (int f = 0; f < 4; ++f) {
            runFrame();
            EXPECT(eng.IsRenderSkipActive() &&
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask) == tas::kDrawOpNop &&
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[1].b) & tas::kDrawOpMask) == tas::kDrawOpBindCb &&
                   *reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[1].b + tas::kDrawCmdOffOp0BCount) == 0U &&
                   *reinterpret_cast<const std::uintptr_t*>(liveDx12Cmds[1].b + tas::kDrawCmdOffBarrierPtr) == kLiveFakeBar &&
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[2].b) & tas::kDrawOpMask) == tas::kDrawOpNop &&
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[3].b) & tas::kDrawOpMask) == tas::kDrawOpBarrierSync &&
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[4].b) & tas::kDrawOpMask) == 0x06U &&
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[5].b) & tas::kDrawOpMask) == tas::kDrawOpNop &&
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[6].b) & tas::kDrawOpMask) == 0x00U &&
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[7].b) & tas::kDrawOpMask) == 0x00U &&
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[8].b) & tas::kDrawOpMask) == 0x08U &&
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[9].b) & tas::kDrawOpMask) == 0x06U,
                   "Test 44(B4 DX12 f=%d): Neutralization check failed (op0..6=0x%X,0x%X,0x%X,0x%X,0x%X,0x%X,0x%X)",
                   f,
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask),
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[1].b) & tas::kDrawOpMask),
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[2].b) & tas::kDrawOpMask),
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[3].b) & tas::kDrawOpMask),
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[4].b) & tas::kDrawOpMask),
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[5].b) & tas::kDrawOpMask),
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[6].b) & tas::kDrawOpMask));
        }
        EXPECT(g_mockDispatch44.origCalls == 6U,
               "Test 44(B4 DX12): orig(sMhRender) must ALWAYS be called (got %u)", g_mockDispatch44.origCalls);
        EXPECT(*reinterpret_cast<const std::uint8_t*>(mhRenderPtr + tas::addr::kOffRenderParallel) == 1U &&
               *reinterpret_cast<const std::uint64_t*>(mhRenderPtr + kOffQueryCntSentinel) == 77ULL,
               "Test 44(B4): Zero-D3D-mutation guard violated (sMhRender+0x93 or +0x1F4F8 changed!)");

        // B4b. Switch to DX11 (`IsD3D12=0`, sync `mParallelRendering=0`) mid-burst -> must neutralize DX11 draw & post-FX compute
        //      while preserving nPrim_post1 compute (kLiveNPrimReflKey) and 0x8FFFFFFF!
        *reinterpret_cast<std::uint8_t*>(exeBase + tas::addr::kRvaIsD3D12Flag)         = 0U;
        *reinterpret_cast<std::uint8_t*>(mhRenderPtr + tas::addr::kOffRenderParallel)  = 0U;
        runFrame();
        EXPECT((*reinterpret_cast<const std::uint32_t*>(liveDx11Cmds[0].b) & tas::kDrawOpMask) == tas::kDrawOpNop &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx11Cmds[1].b) & tas::kDrawOpMask) == 0x06U &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx11Cmds[2].b) & tas::kDrawOpMask) == tas::kDrawOpNop &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx11Cmds[3].b) & tas::kDrawOpMask) == 0x00U &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx11Cmds[4].b) & tas::kDrawOpMask) == 0x0AU &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx11Cmds[5].b) & tas::kDrawOpMask) == 0x06U,
               "Test 44(B4b DX11): DX11 draw & post-FX compute must neutralize while preserving nPrim, dp==0 Blit, WaterWave & 0x8FFFFFFF");

        // Restore DX12 parallel sentinel for remaining checks
        *reinterpret_cast<std::uint8_t*>(exeBase + tas::addr::kRvaIsD3D12Flag)         = 1U;
        *reinterpret_cast<std::uint8_t*>(mhRenderPtr + tas::addr::kOffRenderParallel)  = 1U;

        // Live toggle `ff_mode` -> `Render` mid-burst while a parallel skip is in flight:
        //   - Queue one parallel skip frame (T-1) into writeParity P
        //   - Toggle SetFfMode(Render): MUST NOT wipe P so RenderingThread still neutralizes T-1's stripped draw list!
        //   - Next frame (T): Main Thread records full 3D into P^1, RenderingThread neutralizes T-1 (kDrawOpNop)
        //   - Following frame (T+1): RenderingThread renders full 3D frame T (0x01U)!
        runFrame(); // Queues parallel skip into current write parity P
        EXPECT(eng.IsRenderSkipActive() && eng.IsRenderSkipQueuedThisTick(),
               "Test 44(B4 Render pre): Expected parallel skip queued before SetFfMode(Render)");
        EXPECT(eng.SetFfMode(tas::TasFfMode::Render, 0U, nullptr), "Test 44(B4): SetFfMode(Render) failed");
        runFrame(); // RenderingThread drains & neutralizes T-1's stripped draw list; Main Thread records full 3D T
        EXPECT(!eng.IsRenderSkipActive() && !eng.IsRenderSkipQueuedThisTick() &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask) == tas::kDrawOpNop,
               "Test 44(B4 Render T): In-flight stripped frame T-1 MUST still be neutralized on mode switch");
        runFrame(); // RenderingThread renders full 3D frame T
        EXPECT(!eng.IsRenderSkipActive() &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask) == 0x01U,
               "Test 44(B4 Render T+1): First non-skipped frame after Render switch must render full 3D");

        // Switch back to RenderSkip + Pause mid-burst -> Pause MUST preserve T-1's in-flight parity slot
        // so RenderingThread neutralizes T-1 cleanly, then renders the full 3D paused frame on the next dispatch!
        EXPECT(eng.SetFfMode(tas::TasFfMode::RenderSkip, 500U, nullptr), "Test 44(B4): SetFfMode(RenderSkip) failed");
        runFrame(); // Preview queued
        runFrame(); // Skip queued into P_b
        EXPECT(eng.IsRenderSkipActive() && eng.IsRenderSkipQueuedThisTick(),
               "Test 44(B4 re-skip): Expected active skip after re-enabling RenderSkip");
        EXPECT(eng.Pause(), "Test 44(B4): Pause failed");
        runFrame(); // Main Thread writes full 3D paused frame into P_a; RenderingThread neutralizes stripped P_b!
        EXPECT(!eng.IsRenderSkipActive() && !eng.IsRenderSkipQueuedThisTick() &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask) == tas::kDrawOpNop,
               "Test 44(B4 Pause T): RenderingThread MUST neutralize in-flight stripped frame on Pause");
        runFrame(); // RenderingThread renders full 3D paused frame P_a!
        EXPECT(!eng.IsRenderSkipActive() &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask) == 0x01U,
               "Test 44(B4 Pause T+1): Paused frame must render full 3D cleanly");

        // Resume + FF to end of 30-frame tape -> approachingStop un-skips final frames while neutralizing T-1!
        EXPECT(eng.Resume(), "Test 44(B4): Resume failed");
        runFrame();
        EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 44(B4): Re-enable FF failed");
        for (int f = 0; f < 30; ++f) {
            runFrame();
            if (eng.GetStatusSnapshot().mode == tas::EngineMode::Paused) break;
        }
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused &&
               !eng.IsRenderSkipActive() &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask) == 0x01U,
               "Test 44(B4 End): Final frame did not render full 3D preview & exit cleanly (mode=%u act=%d)",
               static_cast<unsigned>(eng.GetStatusSnapshot().mode),
               eng.IsRenderSkipActive() ? 1 : 0);

        // B5. Concurrent hot-reload `Shutdown()` while Backend cDraw Neutralizer is actively skipping
        EXPECT(eng.StartPlay("ut44_rskip", false), "Test 44(B5): StartPlay #2 failed");
        runFrame();
        EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 44(B5): SetFastForward #2 failed");
        runFrame(); // initial preview
        runFrame(); // skipping
        EXPECT(eng.IsRenderSkipActive(), "Test 44(B5): Expected active skip before Shutdown");

        std::atomic<bool> stopPump{ false };
        std::thread mainLoop([&]() {
            while (!stopPump.load(std::memory_order_acquire)) {
                runFrame();
                ::Sleep(2U);
            }
        });
        eng.Shutdown(); // Quiesces and unpatches all 9 hooks cleanly
        stopPump.store(true, std::memory_order_release);
        mainLoop.join();

        EXPECT(!eng.IsRenderSkipActive() &&
               *reinterpret_cast<const std::uint8_t*>(mhRenderPtr + tas::addr::kOffRenderParallel) == 1U &&
               *reinterpret_cast<const std::uint64_t*>(mhRenderPtr + kOffQueryCntSentinel) == 77ULL,
               "Test 44(B5): Shutdown() must leave skip inactive and D3D registers untouched");
        for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
            const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
            const std::uintptr_t site = exeBase + sp.rva;
            EXPECT(std::memcmp(reinterpret_cast<const void*>(site), sp.prologue, sp.patchLen) == 0,
                   "Test 44(B5): Hook %zu (%s) prologue not restored after Shutdown!", i, sp.name);
        }
    }

    std::printf("[PASS] Turbo Tier-2 Backend cDraw Neutralizer (sRender::dispatchRenderWorkers, DX11/DX12, Parity, IPC & INI) verified!\n");
    return true;
}
