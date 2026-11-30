// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 12
// ============================================================================
#include "test_common.h"

// ---- Test 23: #219 Trial-1 Reference `.fp.bin` Verification + `autoverify.ini` `check_ref_fp = 0|1`:
//               (a) `check_ref_fp = 1` + EXACT `.fp.bin` match -> `ref_fp_status = EXACT`, `4/4`, `require_ref_fp = 1`, exit 0, no `desync_last.txt`
//               (b) `check_ref_fp = 1` + Trial-1 1-ULP `.fp.bin` diff (while Trial 1 == Trial 2 `2/2`!) -> `ref_fp_status = DIFF`, `3/4`,
//                   `desync_last.txt` emitted with `cur_diag[F-1]`/`cur_diag[F]`/`plQuat_hex[F]`, Trial 2 STILL runs & passes `2/2`, exit 1!
//               (c) `check_ref_fp = 0` + same Trial-1 `.fp.bin` diff -> `ref_fp_status = DIFF`, `require_ref_fp = 0`, `2/2`, exit 0 (backward compat)
//               (d) Missing `.fp.bin` + `check_ref_fp = 1` -> `ref_fp_status = NONE`, `not_loaded`, exit 1
//               (e) Size-mismatch `.fp.bin` (2F vs 4F tape) -> `ref_fp_status = NONE`, `size_mismatch(fp=2, tape=4)` ----

bool Test_VerifyTrial1RefFpCheckAndAutoVerifyGate() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 23: VirtualAlloc reserve failed");

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeImageSize;

    struct SynthStub {
        std::size_t  epilogueLen;
        std::uint8_t epilogue[8];
    };
    const SynthStub kStubs[tas::addr::kHookCount] = {
        { 1U, { 0xC3 } },
        { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } },
        { 1U, { 0xC3 } },
        { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } },
        { 3U, { 0x5F, 0x5D, 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } },
        { 3U, { 0x5B, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } },
        { 1U, { 0xC3 } }, { 7U, { 0xB0, 0x01, 0x41, 0x5D, 0x5E, 0x5B, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 5U, { 0x48, 0x83, 0xC4, 0x38, 0xC3 } },
        { 1U, { 0xC3 } }, { 5U, { 0x5F, 0x5E, 0x5B, 0x5D, 0xC3 } },
        { 3U, { 0xB0, 0x01, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0xC3 } },
        { 3U, { 0x5F, 0x5D, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x68, 0x41, 0x5D, 0x5E, 0xC3 } }, { 3U, { 0xB0, 0x01, 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 23: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
            auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
            tail[0] = 0xFFU; tail[1] = 0x25U;
            std::memset(tail + 2U, 0, 4U);
            const std::uint64_t bodyAddr = reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15);
            std::memcpy(tail + 6U, &bodyAddr, 8U);
        } else {
            std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
        }
        ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 32U);
    }

    const std::uint32_t singletonPages[] = {
        0x0500C000U, 0x0500E000U, 0x05013000U, 0x05123000U, 0x051C4000U, 0x051C5000U
    };
    for (std::uint32_t pg : singletonPages) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 23: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
    std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    std::vector<std::uint8_t> fakePlayer(0x14000U, 0U);
    std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
    std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    std::vector<std::uint8_t> fakeKb(0x4000U, 0U);
    std::vector<std::uint8_t> fakeMouse(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);

    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto renderPtr  = reinterpret_cast<std::uintptr_t>(fakeRender.data());
    const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr      = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr   = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr  = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = renderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 6U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate)    = 1U;
    *reinterpret_cast<std::uint32_t*>(renderPtr + tas::addr::kOffRenderSwapInterval)   = 1U;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    const std::uint32_t kBaseQy = 0xBF22A392U;
    const std::uint32_t kMutQy  = 0xBF22A391U;
    const std::uint32_t kBaseQw = 0x3F45B2A0U;
    std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &kBaseQy, 4U);
    std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 12U, &kBaseQw, 4U);

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\reffp23.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\reffp23.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\autoverify.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\desync_last.txt");

    // Seed 4-frame tape `reffp23.mtas` + exact matching `reffp23.fp.bin` captured from live synthetic memory
    std::vector<tas::TasDesyncFingerprint> refFps(4U);
    {
        tas::PagedFrameBuffer buf;
        for (std::uint32_t f = 0U; f < 4U; ++f) {
            tas::TasFrame tf{};
            tf.flags     = static_cast<std::uint8_t>(tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1);
            tf.pad[0].on = tas::kPadBitY;
            EXPECT(buf.pushBack(tf), "Test 23: seed pushBack failed");
            EXPECT(tas::CaptureFingerprintSEH(exeBase, exeEnd, f, 0U, 0U, refFps[f]),
                   "Test 23: CaptureFingerprintSEH(%u) failed", f);
        }
        tas::TasTapeMeta meta{};
        meta.questId = 66845U;
        std::vector<tas::TasTapeMarker> markers;
        std::string err;
        EXPECT(tas::SaveTapeMtas("build\\test_tas_engine_tmp\\tas\\reffp23.mtas", buf, meta, markers, &err),
               "Test 23: SaveTapeMtas failed: %s", err.c_str());
        EXPECT(tas::SaveFingerprintsBin("build\\test_tas_engine_tmp\\tas\\reffp23.fp.bin",
                                        refFps.data(), refFps.size(), &err),
               "Test 23: SaveFingerprintsBin failed: %s", err.c_str());
    }

    auto readFileStr = [](const char* path, std::string& out) -> bool {
        out.clear();
        FILE* f = nullptr;
        if (fopen_s(&f, path, "rb") != 0 || !f) return false;
        std::fseek(f, 0, SEEK_END);
        const long sz = std::ftell(f);
        std::rewind(f);
        if (sz > 0) {
            out.resize(static_cast<std::size_t>(sz));
            std::fread(&out[0], 1U, out.size(), f);
        }
        std::fclose(f);
        return true;
    };

    auto writeAutoVerifyIni = [](bool checkRefFp) -> bool {
        FILE* f = nullptr;
        if (fopen_s(&f, "build\\test_tas_engine_tmp\\tas\\autoverify.ini", "wb") != 0 || !f) return false;
        std::fprintf(f,
                     "[autoverify]\n"
                     "enabled = 1\n"
                     "oneshot = 1\n"
                     "tape = reffp23\n"
                     "trials = 2\n"
                     "ff = compare\n"
                     "quest_id = 66845\n"
                     "auto_exit = 1\n"
                     "check_ref_fp = %d\n"
                     "ready_settle_ms = 0\n",
                     checkRefFp ? 1 : 0);
        std::fclose(f);
        return true;
    };

    BetterINQ_ApiV1 mockBiqApi{};
    mockBiqApi.structSize       = sizeof(BetterINQ_ApiV1);
    mockBiqApi.version          = BETTERINQ_API_VERSION_1;
    mockBiqApi.Release          = &MockBiq_Release;
    mockBiqApi.GetStatus        = &MockBiq_GetStatus;
    mockBiqApi.RequestRestart   = &MockBiq_RequestRestart;
    mockBiqApi.GetCommandStatus = &MockBiq_GetCommandStatus;

    MhwRngHostApi fakeHost{};
    fakeHost.apiVersion       = kMhwRngApiVersion;
    fakeHost.structSize       = sizeof(MhwRngHostApi);
    fakeHost.exeBase          = exeBase;
    fakeHost.exeEnd           = exeEnd;
    fakeHost.GetSubPluginDir  = &Fake_GetSubPluginDir;
    fakeHost.Log              = &Fake_Log;
    fakeHost.ChatPrint        = &Fake_ChatPrint;
    fakeHost.ChatPrintf       = &Fake_ChatPrintf;
    fakeHost.ChatPrintAsync   = &Fake_ChatPrintAsync;
    fakeHost.ChatPrintfAsync  = &Fake_ChatPrintfAsync;
    fakeHost.SetEngineMode    = &Fake_SetEngineMode;
    fakeHost.GetEngineMode    = &Fake_GetEngineMode;
    fakeHost.ResetEpoch       = &Fake_ResetEpoch;
    fakeHost.GetMasterSeed    = &Fake_GetMasterSeed;
    fakeHost.ExecuteCommand   = &Fake_ExecuteCommand;

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto runTwoTrialAutoVerify = [&](bool checkRefFp, bool mutateF2InBothTrials, MockExitState16& outExit) -> bool {
        outExit = MockExitState16{};
        ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\desync_last.txt");
        ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
        if (!writeAutoVerifyIni(checkRefFp)) return false;

        g_mockBiq = MockBetterInqState{};
        g_mockBiq.status.ready           = 1U;
        g_mockBiq.status.enabled         = 1U;
        g_mockBiq.status.characterLinked = 1U;
        g_mockBiq.status.startupReady    = 1U;
        g_mockBiq.status.loading         = 0U;
        g_mockBiq.status.restartStage    = 0;
        g_mockBiq.setStage1OnReq         = true;
        g_mockBiq.cmdState               = BETTERINQ_CMD_COMPLETED;
        g_mockBiq.cmdResult              = BETTERINQ_OK;

        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;
        std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &kBaseQy, 4U);

        auto& eng = tas::TasEngine::Instance();
        if (!eng.Init(&fakeHost, 1U)) return false;
        eng.AttachCustomBetterInqForTest(mockBiqApi, 230ULL);
        eng.SetCustomProcessExitForTest(&MockExitCb16, &outExit);

        // Tick 0: settle=0 -> starts 2-trial Verify10 -> IssueRequest -> WaitingLeave
        callMainTick(mhMainPtr);

        for (int trial = 0; trial < 2; ++trial) {
            std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &kBaseQy, 4U);
            g_mockBiq.status.loading = 1U;
            *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
            callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl

            g_mockBiq.status.loading      = 0U;
            g_mockBiq.status.restartStage = 0;
            *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
            *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
            callCmdUpdate(cmdCtrlPtr);
            callMainTick(mhMainPtr); // F0 latches & executes F0!

            // Execute F1, F2, F3 + finalizing tick (mutating plQuat.y on F2 before finalizing F2 if requested)
            callMainTick(mhMainPtr); // Finalizes F0, starts F1
            callMainTick(mhMainPtr); // Finalizes F1, starts F2
            if (mutateF2InBothTrials) {
                std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &kMutQy, 4U);
            }
            callMainTick(mhMainPtr); // Finalizes F2 (checks RefFp @ F2!), starts F3
            if (mutateF2InBothTrials) {
                std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &kBaseQy, 4U);
            }
            callMainTick(mhMainPtr); // Finalizes F3 -> AdvanceVerify10Trial (and next IssueRequest or COMPLETE!)
        }

        eng.Shutdown();
        return true;
    };

    // --- (a) `check_ref_fp = 1` + EXACT `.fp.bin` match -> exit 0, `EXACT`, `4/4`, no `desync_last.txt` ---
    {
        MockExitState16 ex{};
        EXPECT(runTwoTrialAutoVerify(/*checkRefFp=*/true, /*mutateF2=*/false, ex),
               "Test 23(a): runTwoTrialAutoVerify failed");
        std::string rep, consumed;
        EXPECT(readFileStr("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", rep),
               "Test 23(a): verify10_report.txt missing");
        EXPECT(ex.count == 1U && ex.code == 0U &&
               rep.find("trials_passed = 2 / 2") != std::string::npos &&
               rep.find("ref_fp_status = EXACT") != std::string::npos &&
               rep.find("ref_fp_matched = 4/4") != std::string::npos &&
               rep.find("require_ref_fp = 1") != std::string::npos &&
               ::GetFileAttributesA("build\\test_tas_engine_tmp\\tas\\desync_last.txt") == INVALID_FILE_ATTRIBUTES,
               "Test 23(a): EXACT RefFp check failed (exit=%u cnt=%u):\n%s", ex.code, ex.count, rep.c_str());
        EXPECT(readFileStr("build\\test_tas_engine_tmp\\tas\\autoverify.ini", consumed) &&
               consumed.find("enabled = 0") != std::string::npos &&
               consumed.find("check_ref_fp = 1") != std::string::npos,
               "Test 23(a): Consumed autoverify.ini missing check_ref_fp=1!");
    }

    // --- (b) `check_ref_fp = 1` + Trial-1 1-ULP `.fp.bin` DIFF (while Trial 1 == Trial 2 `2/2`!) -> exit 1 + desync_last.txt! ---
    {
        MockExitState16 ex{};
        EXPECT(runTwoTrialAutoVerify(/*checkRefFp=*/true, /*mutateF2=*/true, ex),
               "Test 23(b): runTwoTrialAutoVerify failed");
        std::string rep, desync;
        EXPECT(readFileStr("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", rep),
               "Test 23(b): verify10_report.txt missing");
        EXPECT(readFileStr("build\\test_tas_engine_tmp\\tas\\desync_last.txt", desync),
               "Test 23(b): desync_last.txt was NOT emitted on Trial-1 RefFp DIFF!");
        EXPECT(ex.count == 1U && ex.code == 1U &&
               rep.find("trials_passed = 2 / 2") != std::string::npos &&
               rep.find("ref_fp_status = DIFF") != std::string::npos &&
               rep.find("ref_fp_matched = 3/4") != std::string::npos &&
               rep.find("ref_fp_detail = F2 [HASH_ONLY_SUBTLE]") != std::string::npos &&
               rep.find("require_ref_fp = 1") != std::string::npos,
               "Test 23(b): Trial-1 RefFp DIFF gating failed (exit=%u cnt=%u):\n%s", ex.code, ex.count, rep.c_str());
        EXPECT(desync.find("frame = 2") != std::string::npos &&
               desync.find("cur_diag[F-1]:") != std::string::npos &&
               desync.find("cur_diag[F  ]:") != std::string::npos &&
               desync.find("plQuat_hex[F]: cur=(00000000,BF22A391,00000000,3F45B2A0)") != std::string::npos,
               "Test 23(b): desync_last.txt missing cur_diag[F-1]/cur_diag[F]/plQuat_hex:\n%s", desync.c_str());
    }

    // --- (c) `check_ref_fp = 0` + same Trial-1 `.fp.bin` DIFF -> `DIFF` logged, `require_ref_fp = 0`, exit 0 (backward compat)! ---
    {
        MockExitState16 ex{};
        EXPECT(runTwoTrialAutoVerify(/*checkRefFp=*/false, /*mutateF2=*/true, ex),
               "Test 23(c): runTwoTrialAutoVerify failed");
        std::string rep;
        EXPECT(readFileStr("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", rep),
               "Test 23(c): verify10_report.txt missing");
        EXPECT(ex.count == 1U && ex.code == 0U &&
               rep.find("trials_passed = 2 / 2") != std::string::npos &&
               rep.find("ref_fp_status = DIFF") != std::string::npos &&
               rep.find("require_ref_fp = 0") != std::string::npos,
               "Test 23(c): check_ref_fp=0 backward compat failed (exit=%u):\n%s", ex.code, rep.c_str());
    }

    // --- (d) Missing `.fp.bin` + `check_ref_fp = 1` -> `ref_fp_status = NONE`, `not_loaded`, exit 1! ---
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\reffp23.fp.bin");
    {
        MockExitState16 ex{};
        EXPECT(runTwoTrialAutoVerify(/*checkRefFp=*/true, /*mutateF2=*/false, ex),
               "Test 23(d): runTwoTrialAutoVerify failed");
        std::string rep;
        EXPECT(readFileStr("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", rep),
               "Test 23(d): verify10_report.txt missing");
        EXPECT(ex.count == 1U && ex.code == 1U &&
               rep.find("trials_passed = 2 / 2") != std::string::npos &&
               rep.find("ref_fp_status = NONE") != std::string::npos &&
               rep.find("ref_fp_matched = 0/4") != std::string::npos &&
               rep.find("ref_fp_detail = not_loaded") != std::string::npos &&
               rep.find("require_ref_fp = 1") != std::string::npos,
               "Test 23(d): Missing .fp.bin gating failed (exit=%u):\n%s", ex.code, rep.c_str());
    }

    // --- (e) Size-mismatch `.fp.bin` (2F vs 4F tape) -> `ref_fp_status = NONE`, `size_mismatch(fp=2, tape=4)` ---
    {
        std::string err;
        EXPECT(tas::SaveFingerprintsBin("build\\test_tas_engine_tmp\\tas\\reffp23.fp.bin",
                                        refFps.data(), 2U, &err),
               "Test 23(e): SaveFingerprintsBin(2) failed: %s", err.c_str());
        MockExitState16 ex{};
        EXPECT(runTwoTrialAutoVerify(/*checkRefFp=*/true, /*mutateF2=*/false, ex),
               "Test 23(e): runTwoTrialAutoVerify failed");
        std::string rep;
        EXPECT(readFileStr("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", rep),
               "Test 23(e): verify10_report.txt missing");
        EXPECT(ex.count == 1U && ex.code == 1U &&
               rep.find("ref_fp_status = NONE") != std::string::npos &&
               rep.find("ref_fp_detail = size_mismatch(fp=2, tape=4)") != std::string::npos,
               "Test 23(e): Size-mismatch .fp.bin status mismatch (exit=%u):\n%s", ex.code, rep.c_str());
    }

    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\reffp23.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\reffp23.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\autoverify.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\desync_last.txt");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #219 Trial-1 RefFp check (EXACT/DIFF/NONE/size_mismatch), check_ref_fp=0|1 exit gating & desync_last emission verified!\n");
    return true;
}
