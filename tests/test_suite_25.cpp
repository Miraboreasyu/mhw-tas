// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 25
// ============================================================================
#include "test_common.h"

bool Test_MasterSeedTapeRoundTripPlayF0ApplyAndRestore() {
    std::printf("[TEST 45] Automatic MasterSeed save/play/F0/applyrng/restore & legacy header compat...\n");

    // --- Part A: Pure `.mtas` serialization & parsing (`ParseTapeMtas` + `LoadTapeMtasHeaderOnly`) ---
    {
        tas::PagedFrameBuffer buf;
        tas::TasFrame f{};
        f.flags = tas::kTasFrameFlagHasPad0;
        buf.pushBack(f);
        std::vector<tas::TasTapeMarker> mks;
        std::string txt, err;

        // A1. Non-default seed 0xDEADBEEFCAFEBABE round-trip
        tas::TasTapeMeta m1{};
        m1.hasRngMasterSeed = true;
        m1.rngMasterSeed    = 0xDEADBEEFCAFEBABEULL;
        EXPECT(tas::SerializeTapeMtas(buf, m1, mks, txt, &err) &&
               txt.find("master_seed = 0xDEADBEEFCAFEBABE") != std::string::npos,
               "Test 45(A1): Serialize missing 0xDEADBEEFCAFEBABE");
        tas::PagedFrameBuffer outBuf;
        tas::TasTapeMeta outMeta{};
        std::vector<tas::TasTapeMarker> outMks;
        EXPECT(tas::ParseTapeMtas(txt, outBuf, outMeta, outMks, &err) &&
               outMeta.hasRngMasterSeed && outMeta.rngMasterSeed == 0xDEADBEEFCAFEBABEULL,
               "Test 45(A1): Parse mismatch (has=%d seed=0x%llX)",
               outMeta.hasRngMasterSeed ? 1 : 0, static_cast<unsigned long long>(outMeta.rngMasterSeed));

        // A2. Explicit zero seed (`hasRngMasterSeed = true, rngMasterSeed = 0`) MUST emit and parse back with `hasRngMasterSeed = true`!
        tas::TasTapeMeta mZero{};
        mZero.hasRngMasterSeed = true;
        mZero.rngMasterSeed    = 0ULL;
        EXPECT(tas::SerializeTapeMtas(buf, mZero, mks, txt, &err) &&
               txt.find("master_seed = 0x0000000000000000") != std::string::npos,
               "Test 45(A2): Explicit zero seed must emit master_seed = 0x0000000000000000");
        EXPECT(tas::ParseTapeMtas(txt, outBuf, outMeta, outMks, &err) &&
               outMeta.hasRngMasterSeed && outMeta.rngMasterSeed == 0ULL,
               "Test 45(A2): Explicit zero seed must parse with hasRngMasterSeed=true");

        // A3. Legacy `.mtas` omitting `master_seed` completely MUST parse with `hasRngMasterSeed = false`!
        const std::string legacyTxt =
            "[meta]\nformat_version = 1\nquest_id = 66845\nfps = 60.0000\n\n"
            "[rng]\nthk_preset = \"\"\ncrit_mode = \"vanilla\"\ncrit_rate = \"auto\"\n\n"
            "[inputs]\n    2 | NONE | L(0,0) | = | =\n";
        EXPECT(tas::ParseTapeMtas(legacyTxt, outBuf, outMeta, outMks, &err) &&
               !outMeta.hasRngMasterSeed && outMeta.rngMasterSeed == 0ULL,
               "Test 45(A3): Legacy tape omitting master_seed must parse with hasRngMasterSeed=false");

        // A4. Verify `LoadTapeMtasHeaderOnly` honors `hasRngMasterSeed` for both explicit-0 and legacy-omitted!
        ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
        const char* zeroPath   = "build\\test_tas_engine_tmp\\ut45_zero.mtas";
        const char* legacyPath = "build\\test_tas_engine_tmp\\ut45_legacy.mtas";
        EXPECT(tas::SaveTapeMtas(zeroPath, buf, mZero, mks, &err), "Test 45(A4): Save zeroPath failed");
        {
            FILE* lf = nullptr;
            EXPECT(fopen_s(&lf, legacyPath, "wb") == 0 && lf != nullptr, "Test 45(A4): open legacyPath failed");
            std::fwrite(legacyTxt.data(), 1U, legacyTxt.size(), lf);
            std::fclose(lf);
        }
        tas::TasTapeMeta hdrZero{}, hdrLegacy{};
        std::vector<tas::TasTapeMarker> hdrMks;
        EXPECT(tas::LoadTapeMtasHeaderOnly(zeroPath, hdrZero, hdrMks, &err) &&
               hdrZero.hasRngMasterSeed && hdrZero.rngMasterSeed == 0ULL,
               "Test 45(A4): HeaderOnly explicit zero seed mismatch");
        EXPECT(tas::LoadTapeMtasHeaderOnly(legacyPath, hdrLegacy, hdrMks, &err) &&
               !hdrLegacy.hasRngMasterSeed && hdrLegacy.rngMasterSeed == 0ULL,
               "Test 45(A4): HeaderOnly legacy omitted seed mismatch");
        ::DeleteFileA(zeroPath);
        ::DeleteFileA(legacyPath);
    }

    // --- Part B: Live `TasEngine` Record / Play / Restart-F0 / Legacy / Zero / `ApplyTapeRng` / Restore ---
    {
        constexpr std::size_t kFakeExeSize = 0x05200000U;
        void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
        EXPECT(fakeExe != nullptr, "Test 45(B): VirtualAlloc failed");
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
                   "Test 45(B): commit hook page %zu failed", i);
            std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
            if (i == 0U) {
                emitAbsJmp(site + sp.patchLen, reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15));
            } else {
                std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
            }
            ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 64U);
        }

        const std::uintptr_t rvas[] = {
            tas::addr::kRvaSMhMainPtr, tas::addr::kRvaSMhRenderPtr,
            tas::addr::kRvaSPlayerPtr, tas::addr::kRvaSQuestPtr,
            tas::addr::kRvaSMhGuiPtr, tas::addr::kRvaSMhPadPtr,
            tas::addr::kRvaIsCommandAllowedA
        };
        for (std::uintptr_t rva : rvas) {
            const DWORD prot = (rva == tas::addr::kRvaIsCommandAllowedA) ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE;
            EXPECT(::VirtualAlloc(reinterpret_cast<void*>((exeBase + rva) & ~0xFFFULL), 4096U, MEM_COMMIT, prot) != nullptr,
                   "Test 45(B): commit singleton page failed");
        }
        // Stub IsCommandAllowedA -> return 1 (mov al, 1; ret)
        {
            auto* fn = reinterpret_cast<std::uint8_t*>(exeBase + tas::addr::kRvaIsCommandAllowedA);
            fn[0] = 0xB0U; fn[1] = 0x01U; fn[2] = 0xC3U;
            ::FlushInstructionCache(::GetCurrentProcess(), fn, 16U);
        }

        alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakePlayer(0x16000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeGui(0x16000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakePad(0x2000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeSCam(0x1000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
        const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
        const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
        const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
        const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
        const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
        const auto sCamPtr    = reinterpret_cast<std::uintptr_t>(fakeSCam.data());
        const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
        *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner) = plPtr;
        *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)  = sCamPtr;
        *reinterpret_cast<std::uintptr_t*>(sCamPtr + tas::addr::kOffVpCameraPtr)     = camUnitPtr;
        *reinterpret_cast<std::uint8_t*>(sCamPtr + 0x0070U)                          = 1U;
        *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffUnitAliveFlags) = 0x0EU;

        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)   = mhMainPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr) = reinterpret_cast<std::uintptr_t>(fakeRender.data());
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)   = sPlayerPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)    = sQuestPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhGuiPtr)    = reinterpret_cast<std::uintptr_t>(fakeGui.data());
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)    = reinterpret_cast<std::uintptr_t>(fakePad.data());

        *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 1U;
        *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 1U;
        *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 1U;
        *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainTargetFps)                = 60.0f;
        *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
        *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
        *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)            = 0x0EU;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)               = 0x01U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)           = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestId)              = 66845U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestCategory)        = 2U;

        g_mockSeed45  = MockSeedState45{};
        g_mockSvc30   = MockThkCritState30{};
        g_fakeRngMode = kMhwRngModeSelective;

        BetterINQ_ApiV1 biqApi{};
        biqApi.structSize       = sizeof(biqApi);
        biqApi.version          = BETTERINQ_API_VERSION_1;
        biqApi.GetStatus        = &MockBiq45_GetStatus;
        biqApi.RequestRestart   = &MockBiq45_RequestRestart;
        biqApi.GetCommandStatus = &MockBiq45_GetCommandStatus;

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
        host.SetMasterSeed   = &Fake45_SetMasterSeed;
        host.GetMasterSeed   = &Fake45_GetMasterSeed;
        host.ResetEpoch      = &Fake45_ResetEpoch;
        host.ExecuteCommand  = &Fake_ExecuteCommand;
        host.AcquireService  = &Fake_AcquireService30;
        host.ReleaseService  = &Fake_ReleaseService30;

        ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
        ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
        const char* pSeed45   = "build\\test_tas_engine_tmp\\tas\\seed45.mtas";
        const char* pSeed45Fp = "build\\test_tas_engine_tmp\\tas\\seed45.fp.bin";
        const char* pSeed45Cp = "build\\test_tas_engine_tmp\\tas\\seed45_copy.mtas";
        const char* pSeed45CF = "build\\test_tas_engine_tmp\\tas\\seed45_copy.fp.bin";
        const char* pZero45   = "build\\test_tas_engine_tmp\\tas\\zero45.mtas";
        const char* pLegacy45 = "build\\test_tas_engine_tmp\\tas\\legacy45.mtas";
        ::DeleteFileA(pSeed45); ::DeleteFileA(pSeed45Fp); ::DeleteFileA(pSeed45Cp); ::DeleteFileA(pSeed45CF);
        ::DeleteFileA(pZero45); ::DeleteFileA(pLegacy45);

        auto& eng = tas::TasEngine::Instance();
        struct Cleanup45 {
            tas::TasEngine& e; void* mem;
            const char *a, *b, *c, *d, *f, *g;
            ~Cleanup45() {
                e.Shutdown();
                ::DeleteFileA(a); ::DeleteFileA(b); ::DeleteFileA(c); ::DeleteFileA(d); ::DeleteFileA(f); ::DeleteFileA(g);
                if (mem) ::VirtualFree(mem, 0U, MEM_RELEASE);
            }
        } cl45{ eng, fakeExe, pSeed45, pSeed45Fp, pSeed45Cp, pSeed45CF, pZero45, pLegacy45 };

        EXPECT(eng.Init(&host, 1U), "Test 45(B): Init failed");
        eng.AttachCustomBetterInqForTest(biqApi, 450ULL);
        using TickFn = void(__fastcall*)(std::uintptr_t);
        const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
        const auto callCmd  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

        // B1. Record with live seed 0xDEADBEEFCAFEBABE -> Stop auto-saves with exact seed & hasRngMasterSeed=true
        g_mockSeed45.liveSeed = 0xDEADBEEFCAFEBABEULL;
        g_mockSvc30.thkPreset = "seed_test_thk";
        EXPECT(eng.StartRecord("seed45", false), "Test 45(B1): StartRecord failed");
        callMain(mhMainPtr);
        callMain(mhMainPtr);
        callMain(mhMainPtr);
        EXPECT(eng.Stop(), "Test 45(B1): Stop failed");
        callMain(mhMainPtr);

        {
            tas::PagedFrameBuffer fb; tas::TasTapeMeta m{}; std::vector<tas::TasTapeMarker> mks; std::string err;
            EXPECT(tas::LoadTapeMtas(pSeed45, fb, m, mks, &err) &&
                   m.hasRngMasterSeed && m.rngMasterSeed == 0xDEADBEEFCAFEBABEULL,
                   "Test 45(B1): Saved tape missing captured MasterSeed (has=%d seed=0x%llX)",
                   m.hasRngMasterSeed ? 1 : 0, static_cast<unsigned long long>(m.rngMasterSeed));
        }

        // B2. Non-restart Play: user has distinct seed 0x1122334455667788 -> Play switches to 0xDEADBEEFCAFEBABE -> Stop restores 0x1122334455667788!
        g_mockSeed45.liveSeed     = 0x1122334455667788ULL;
        g_mockSeed45.setSeedCalls = 0U;
        g_mockSvc30.thkPreset     = "user_thk";
        EXPECT(eng.StartPlay("seed45", false), "Test 45(B2): StartPlay failed");
        callMain(mhMainPtr);
        EXPECT(g_mockSeed45.liveSeed == 0xDEADBEEFCAFEBABEULL &&
               g_mockSeed45.setSeedCalls == 1U && g_mockSeed45.lastResetEpoch,
               "Test 45(B2): StartPlay must call SetMasterSeed(0xDEADBEEFCAFEBABE, true) (live=0x%llX calls=%u)",
               static_cast<unsigned long long>(g_mockSeed45.liveSeed), g_mockSeed45.setSeedCalls);
        EXPECT(eng.Stop(), "Test 45(B2): Stop failed");
        callMain(mhMainPtr);
        EXPECT(g_mockSeed45.liveSeed == 0x1122334455667788ULL &&
               g_mockSeed45.setSeedCalls == 2U && g_mockSeed45.lastResetEpoch,
               "Test 45(B2): Stop must restore user MasterSeed 0x1122334455667788 (got 0x%llX)",
               static_cast<unsigned long long>(g_mockSeed45.liveSeed));

        // B3. Restart-Play (`viaRestart=true`): SetMasterSeed MUST run BEFORE BetterINQ RequestRestart AND at Frame-0 Sync Barrier,
        //     and Stop MUST restore user MasterSeed!
        g_mockSeed45.liveSeed          = 0x1122334455667788ULL;
        g_mockSeed45.setSeedCalls      = 0U;
        g_mockSeed45.lastSetSeedSeq    = 0U;
        g_mockSeed45.lastRestartReqSeq = 0U;
        g_mockSeed45.seedAtRestartReq  = 0ULL;
        EXPECT(eng.StartPlay("seed45", /*viaRestart=*/true), "Test 45(B3): StartPlay -r failed");
        callMain(mhMainPtr); // Enters Restarting -> IssueRequest -> ApplyTapeRngProfile (PRE-reload) -> RequestRestart!
        EXPECT(g_mockSeed45.lastRestartReqSeq > 0U &&
               g_mockSeed45.lastSetSeedSeq > 0U &&
               g_mockSeed45.lastSetSeedSeq < g_mockSeed45.lastRestartReqSeq &&
               g_mockSeed45.seedAtRestartReq == 0xDEADBEEFCAFEBABEULL,
               "Test 45(B3): SetMasterSeed must run BEFORE BetterINQ RequestRestart (seedSeq=%u reqSeq=%u seedAtReq=0x%llX)",
               g_mockSeed45.lastSetSeedSeq, g_mockSeed45.lastRestartReqSeq,
               static_cast<unsigned long long>(g_mockSeed45.seedAtRestartReq));

        // Simulate quest leave -> loading -> return -> Frame-0 Sync Barrier
        const std::uint32_t callsBeforeF0 = g_mockSeed45.setSeedCalls;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)    = 0U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestId)       = 0U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestCategory) = 0U;
        g_mockSeed45.biqLoading = 1U;
        callMain(mhMainPtr); // WaitingLeave -> WaitingControl
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)    = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestId)       = 66845U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestCategory) = 2U;
        g_mockSeed45.biqLoading = 0U;
        callCmd(cmdCtrlPtr); // Caches local player's cPlayerCommandController
        callMain(mhMainPtr); // WaitingControl -> ExecuteFrame0SyncBarrier!
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing &&
               g_mockSeed45.setSeedCalls > callsBeforeF0 &&
               g_mockSeed45.liveSeed == 0xDEADBEEFCAFEBABEULL &&
               g_mockSeed45.lastResetEpoch,
               "Test 45(B3 F0): ExecuteFrame0SyncBarrier must re-apply tape MasterSeed with resetEpoch=true (mode=%u calls=%u/%u)",
               static_cast<unsigned>(eng.GetStatusSnapshot().mode), g_mockSeed45.setSeedCalls, callsBeforeF0);
        EXPECT(eng.Stop(), "Test 45(B3): Stop failed");
        callMain(mhMainPtr);
        EXPECT(g_mockSeed45.liveSeed == 0x1122334455667788ULL,
               "Test 45(B3): Stop after Restart-Play must restore user MasterSeed (got 0x%llX)",
               static_cast<unsigned long long>(g_mockSeed45.liveSeed));

        // B4. Explicit zero-seed tape (`master_seed = 0x0000000000000000`) -> Play applies 0ULL -> Stop restores user seed!
        {
            tas::PagedFrameBuffer zb; tas::TasFrame zf{}; zf.flags = tas::kTasFrameFlagHasPad0; zb.pushBack(zf); zb.pushBack(zf);
            tas::TasTapeMeta zm{}; zm.hasRngMasterSeed = true; zm.rngMasterSeed = 0ULL;
            std::vector<tas::TasTapeMarker> zmks; std::string zerr;
            EXPECT(tas::SaveTapeMtas(pZero45, zb, zm, zmks, &zerr), "Test 45(B4): Save zero45 failed");
        }
        g_mockSeed45.liveSeed = 0x1122334455667788ULL;
        EXPECT(eng.StartPlay("zero45", false), "Test 45(B4): StartPlay(zero45) failed");
        callMain(mhMainPtr);
        EXPECT(g_mockSeed45.liveSeed == 0ULL,
               "Test 45(B4): Explicit zero-seed tape must set live MasterSeed to 0 (got 0x%llX)",
               static_cast<unsigned long long>(g_mockSeed45.liveSeed));
        EXPECT(eng.Stop(), "Test 45(B4): Stop(zero45) failed");
        callMain(mhMainPtr);
        EXPECT(g_mockSeed45.liveSeed == 0x1122334455667788ULL,
               "Test 45(B4): Stop(zero45) must restore user MasterSeed");

        // B5. Legacy tape omitting `master_seed` -> Play MUST NOT overwrite user's live MasterSeed with 0!
        {
            FILE* lf = nullptr;
            EXPECT(fopen_s(&lf, pLegacy45, "wb") == 0 && lf != nullptr, "Test 45(B5): open legacy45 failed");
            const char* kLeg =
                "[meta]\nformat_version = 1\nquest_id = 66845\nfps = 60.0000\n\n"
                "[rng]\nthk_preset = \"\"\ncrit_mode = \"vanilla\"\ncrit_rate = \"auto\"\n\n"
                "[inputs]\n    2 | NONE | L(0,0) | = | =\n";
            std::fwrite(kLeg, 1U, std::strlen(kLeg), lf);
            std::fclose(lf);
        }
        g_mockSeed45.liveSeed     = 0x1122334455667788ULL;
        g_mockSeed45.setSeedCalls = 0U;
        EXPECT(eng.StartPlay("legacy45", false), "Test 45(B5): StartPlay(legacy45) failed");
        callMain(mhMainPtr);
        EXPECT(g_mockSeed45.liveSeed == 0x1122334455667788ULL && g_mockSeed45.setSeedCalls == 0U,
               "Test 45(B5): Legacy tape omitting master_seed MUST NOT overwrite live seed (live=0x%llX calls=%u)",
               static_cast<unsigned long long>(g_mockSeed45.liveSeed), g_mockSeed45.setSeedCalls);
        EXPECT(eng.Stop(), "Test 45(B5): Stop(legacy45) failed");
        callMain(mhMainPtr);
        EXPECT(g_mockSeed45.liveSeed == 0x1122334455667788ULL, "Test 45(B5): Live seed altered on Stop");

        // B6. Direct IPC `ApplyTapeRng("seed45")` -> applies MasterSeed, includes `seed=0xDEADBEEFCAFEBABE` in summary, updates SHM!
        {
            std::atomic<bool> pumpRun{ true };
            std::thread pumper([&]() {
                while (pumpRun.load(std::memory_order_acquire)) {
                    callMain(mhMainPtr);
                    ::Sleep(4U);
                }
            });
            studio::StudioIpcClient cli;
            struct Guard45 {
                std::atomic<bool>& r; std::thread& t; studio::StudioIpcClient& c;
                ~Guard45() { c.Disconnect(); r.store(false, std::memory_order_release); if (t.joinable()) t.join(); }
            } g45{ pumpRun, pumper, cli };

            g_mockSeed45.liveSeed = 0x1122334455667788ULL;
            EXPECT(cli.Connect(::GetCurrentProcessId()), "Test 45(B6): IPC connect failed");
            std::string applyMsg;
            EXPECT(cli.ApplyTapeRng("seed45", &applyMsg) &&
                   applyMsg.find("seed=0xDEADBEEFCAFEBABE") != std::string::npos,
                   "Test 45(B6): ApplyTapeRng failed or missing seed in summary ('%s')", applyMsg.c_str());
            ::Sleep(25U);
            tas::TasShmBody shm{};
            EXPECT(cli.PollShm(shm) &&
                   g_mockSeed45.liveSeed == 0xDEADBEEFCAFEBABEULL &&
                   shm.masterSeed == 0xDEADBEEFCAFEBABEULL,
                   "Test 45(B6): Live/SHM MasterSeed mismatch after ApplyTapeRng (live=0x%llX shm=0x%llX)",
                   static_cast<unsigned long long>(g_mockSeed45.liveSeed),
                   static_cast<unsigned long long>(shm.masterSeed));
        }

        // B7. Pre-record fallback (`StartRecord -r`, `onlyFillDefaults=true`) MUST NOT clobber user's chosen seed!
        g_mockSeed45.liveSeed = 0x9988776655443322ULL;
        g_mockSvc30.thkPreset.clear();
        EXPECT(eng.StartRecord("seed45", /*viaRestart=*/true), "Test 45(B7): StartRecord -r failed");
        callMain(mhMainPtr);
        EXPECT(g_mockSeed45.liveSeed == 0x9988776655443322ULL,
               "Test 45(B7): Pre-record fallback must NOT overwrite user's live MasterSeed (got 0x%llX)",
               static_cast<unsigned long long>(g_mockSeed45.liveSeed));
        EXPECT(eng.Stop(), "Test 45(B7): Stop failed");
        callMain(mhMainPtr);

        // B8. Saving an edited loaded tape while Idle with a different live seed MUST preserve the tape's seed!
        EXPECT(eng.LoadTape("seed45"), "Test 45(B8): LoadTape failed");
        callMain(mhMainPtr);
        g_mockSeed45.liveSeed = 0x7777777777777777ULL;
        EXPECT(eng.SaveTape("seed45_copy"), "Test 45(B8): SaveTape failed");
        callMain(mhMainPtr);
        {
            tas::PagedFrameBuffer fb; tas::TasTapeMeta m{}; std::vector<tas::TasTapeMarker> mks; std::string err;
            EXPECT(tas::LoadTapeMtas(pSeed45Cp, fb, m, mks, &err) &&
                   m.hasRngMasterSeed && m.rngMasterSeed == 0xDEADBEEFCAFEBABEULL,
                   "Test 45(B8): SaveTape while Idle corrupted tape MasterSeed (got 0x%llX)",
                   static_cast<unsigned long long>(m.rngMasterSeed));
        }
    }

    std::printf("[PASS] Automatic MasterSeed capture, .mtas round-trip (non-zero/zero/legacy), Play/F0/applyrng & Stop restore verified!\n");
    return true;
}
