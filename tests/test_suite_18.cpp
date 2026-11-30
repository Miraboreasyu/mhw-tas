// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 18
// ============================================================================
#include "test_common.h"

// ---- Test 36: Option 1 (Phase 2A) — TakeOverRecord Splice (PAUSED [REC] & LIVE REC),
//               Disk Non-Overwrite Guarantee, LoadTapeMtasHeaderOnly, & Exact uMhCamera Head-Aim Math ----

bool Test_Option1_TakeOverSpliceHeadAimAndHeaderOnly() {
    // 1. Exact uMhCamera forward & inverse math against live MHW 15.23 ground truth (`desync_last.txt`):
    //    cam = (pitch=+7.0000 deg, yaw=+136.1942 deg) <-> fwd = (+0.687057, -0.121869, -0.716310)
    {
        float fwd[3]{};
        tas::ComputeCameraForwardFromDeg(7.0000f, 136.1942f, fwd);
        EXPECT(std::fabs(fwd[0] -  0.687057f) < 1e-4f &&
               std::fabs(fwd[1] - -0.121869f) < 1e-4f &&
               std::fabs(fwd[2] - -0.716310f) < 1e-4f,
               "Test 36(1): ComputeCameraForwardFromDeg mismatch: (%.6f, %.6f, %.6f)",
               static_cast<double>(fwd[0]), static_cast<double>(fwd[1]), static_cast<double>(fwd[2]));

        const float origin[3] = { 123.4f, 456.7f, -890.1f };
        const float target[3] = {
            origin[0] + fwd[0] * 500.0f,
            origin[1] + fwd[1] * 500.0f,
            origin[2] + fwd[2] * 500.0f
        };
        float pDeg = 0.0f, yDeg = 0.0f;
        EXPECT(tas::ComputeAimAnglesDeg(origin, target, 0.0f, pDeg, yDeg),
               "Test 36(1): ComputeAimAnglesDeg returned false");
        EXPECT(std::fabs(pDeg - 7.0000f) < 1e-3f && std::fabs(yDeg - 136.1942f) < 1e-3f,
               "Test 36(1): Inverse aim mismatch: p=%.4f y=%.4f",
               static_cast<double>(pDeg), static_cast<double>(yDeg));

        // Fatalis head aim helper with yawOnly & yawOffset wrapping across +/-180 deg
        tas::TasTelemetrySnapshot snap{};
        snap.hasPlayer = 1U; snap.hasFatalis = 1U; snap.hasHeadBone = 1U; snap.hasCamera = 1U;
        snap.plPos[0] = 0.0f; snap.plPos[1] = 0.0f; snap.plPos[2] = 0.0f;
        snap.camEyePos[1] = 160.0f;
        snap.camPitch = 12.5f;
        snap.emHeadPos[0] = 10.0f; snap.emHeadPos[1] = 160.0f; snap.emHeadPos[2] = -1000.0f; // near +179.4 deg
        float hp = 0.0f, hy = 0.0f;
        EXPECT(tas::ComputeFatalisHeadAimAnglesDeg(snap, 10.0f, true, hp, hy),
               "Test 36(1): ComputeFatalisHeadAimAnglesDeg failed");
        EXPECT(std::fabs(hp - 12.5f) < 1e-4f && hy < -165.0f && hy > -175.0f,
               "Test 36(1): yawOnly / wrap mismatch: p=%.2f y=%.2f",
               static_cast<double>(hp), static_cast<double>(hy));

        // Shortest-arc yaw interpolation across +/-180 deg boundary
        const float midPos = tas::LerpAngleDegShortest(170.0f, -170.0f, 0.5f);
        const float midNeg = tas::LerpAngleDegShortest(-175.0f, 175.0f, 0.5f);
        EXPECT(std::fabs(std::fabs(midPos) - 180.0f) < 1e-3f &&
               std::fabs(std::fabs(midNeg) - 180.0f) < 1e-3f,
               "Test 36(1): LerpAngleDegShortest wrap failed (midPos=%.2f midNeg=%.2f)",
               static_cast<double>(midPos), static_cast<double>(midNeg));
    }

    // 2. End-to-end TakeOverRecord (PAUSED [REC] + Latch step + LIVE REC + Stop does NOT overwrite disk .mtas)
    //    plus IPC `StudioIpcClient::TakeOverRecord` & `LoadTapeMtasHeaderOnly`!
    {
        constexpr std::size_t kFakeImageSize = 0x05200000U;
        auto* fakeExe = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
        EXPECT(fakeExe != nullptr, "Test 36(2): VirtualAlloc reserve failed");
        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
        const auto exeEnd  = exeBase + kFakeImageSize;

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
        for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
            const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
            const std::uintptr_t site = exeBase + sp.rva;
            EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
                   "Test 36(2): commit hook page %zu failed", i);
            std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
            if (i == 0U) {
                auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
                tail[0] = 0xFFU; tail[1] = 0x25U; std::memset(tail + 2U, 0, 4U);
                const std::uint64_t bodyAddr = reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15);
                std::memcpy(tail + 6U, &bodyAddr, 8U);
            } else {
                std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
            }
            ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 32U);
        }

        const std::uint32_t sPages[] = { 0x0500C000U, 0x0500E000U, 0x05013000U, 0x05123000U, 0x051C4000U, 0x051C5000U };
        for (std::uint32_t pg : sPages) {
            EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
                   "Test 36(2): commit singleton page 0x%X failed", pg);
        }

        std::vector<std::uint8_t> mhMainBuf(0xB1000U, 0U), padBuf(0x2000U, 0U),
                                  plBuf(0x15000U, 0U), sPlBuf(0xB000U, 0U), sQuestBuf(0x14000U, 0U);
        const auto mhMainPtr = reinterpret_cast<std::uintptr_t>(mhMainBuf.data());
        const auto padPtr    = reinterpret_cast<std::uintptr_t>(padBuf.data());
        const auto plPtr     = reinterpret_cast<std::uintptr_t>(plBuf.data());
        const auto sPlPtr    = reinterpret_cast<std::uintptr_t>(sPlBuf.data());
        const auto sQuestPtr = reinterpret_cast<std::uintptr_t>(sQuestBuf.data());

        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr) = mhMainPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)  = padPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr) = sPlPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)  = sQuestPtr;
        *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
        *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
        *reinterpret_cast<std::uint32_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
        *reinterpret_cast<std::uintptr_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;

        MhwRngHostApi fakeHost{};
        fakeHost.apiVersion      = kMhwRngApiVersion;
        fakeHost.structSize      = sizeof(MhwRngHostApi);
        fakeHost.exeBase         = exeBase;
        fakeHost.exeEnd          = exeEnd;
        fakeHost.GetSubPluginDir = &Fake_GetSubPluginDir;
        fakeHost.Log             = &Fake_Log;
        fakeHost.ChatPrint       = &Fake_ChatPrint;
        fakeHost.ChatPrintf      = &Fake_ChatPrintf;
        fakeHost.ChatPrintAsync  = &Fake_ChatPrintAsync;
        fakeHost.ChatPrintfAsync = &Fake_ChatPrintfAsync;
        fakeHost.SetEngineMode   = &Fake_SetEngineMode;
        fakeHost.GetEngineMode   = &Fake_GetEngineMode;
        fakeHost.ResetEpoch      = &Fake_ResetEpoch;
        fakeHost.GetMasterSeed   = &Fake_GetMasterSeed;
        fakeHost.ExecuteCommand  = &Fake_ExecuteCommand;

        auto& eng = tas::TasEngine::Instance();
        EXPECT(eng.Init(&fakeHost, 1U), "Test 36(2): Init failed");

        using TickFn = void(__fastcall*)(std::uintptr_t);
        const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
        const auto callPad  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);

        // Build 5-frame baseline tape ("ut36_orig") with 3 markers (`m0@F0`, `m2@F2`, `m4@F4`) and save to disk
        tas::TasFrame five[5]{};
        const std::uint32_t bits[5] = { tas::kPadBitY, tas::kPadBitB, tas::kPadBitA, tas::kPadBitX, tas::kPadBitLB };
        for (int i = 0; i < 5; ++i) {
            five[i].pad[0].on = bits[i];
            five[i].pad[1].on = bits[i];
            five[i].flags     = static_cast<std::uint8_t>(tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1);
        }
        EXPECT(eng.EditSetFramesRange(0U, five, 5U), "Test 36(2): seed 5 frames failed");
        EXPECT(eng.AddOrUpdateMarker(0U, "m0"), "Test 36(2): add m0 failed");
        EXPECT(eng.AddOrUpdateMarker(2U, "m2"), "Test 36(2): add m2 failed");
        EXPECT(eng.AddOrUpdateMarker(4U, "m4"), "Test 36(2): add m4 failed");
        EXPECT(eng.SaveTape("ut36_orig"), "Test 36(2): SaveTape failed");
        callMain(mhMainPtr);

        // Verify fast LoadTapeMtasHeaderOnly reads metadata & markers accurately without decoding frames
        const std::string origPath = eng.GetTasDirectory() + "\\ut36_orig.mtas";
        tas::TasTapeMeta hdrMeta{};
        std::vector<tas::TasTapeMarker> hdrMks;
        EXPECT(tas::LoadTapeMtasHeaderOnly(origPath.c_str(), hdrMeta, hdrMks),
               "Test 36(2): LoadTapeMtasHeaderOnly failed");
        EXPECT(hdrMeta.totalFrames == 5U && hdrMeta.rerecords == 0U && hdrMks.size() == 3U,
               "Test 36(2): HeaderOnly mismatch (frames=%u rerec=%u mks=%zu)",
               hdrMeta.totalFrames, hdrMeta.rerecords, hdrMks.size());

        // Start playback and advance 3 frames (`F0, F1, F2` -> `curFrame == 3`), then Pause
        EXPECT(eng.StartPlay("ut36_orig", false), "Test 36(2): StartPlay failed");
        for (int f = 0; f < 3; ++f) {
            callMain(mhMainPtr);
            callPad(padPtr);
        }
        EXPECT(eng.Pause(), "Test 36(2): Pause failed");
        callMain(mhMainPtr); // Finalizes F2 & applies Pause -> curFrame == 3
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused && eng.CurrentFrame() == 3U,
               "Test 36(2): expected PAUSED @ F3 (cur=%u)", eng.CurrentFrame());

        // Pump IPC client in background thread to invoke `TakeOverRecord` (PAUSED [REC], Slow 1/4)
        const std::uint32_t pid = static_cast<std::uint32_t>(::GetCurrentProcessId());
        std::atomic<bool> cliDone{ false };
        int cliFail = 0;
        std::string cliErr;
        std::thread cliThr([&]() {
            struct Guard { std::atomic<bool>& f; ~Guard() { f.store(true, std::memory_order_release); } } g{ cliDone };
            studio::StudioIpcClient cli;
            if (!cli.Connect(pid)) { cliFail = 1; cliErr = cli.LastError(); return; }
            std::string msg;
            if (!cli.TakeOverRecord(/*startPaused=*/true, /*slowFactor=*/4U, &msg)) {
                cliFail = 2; cliErr = cli.LastError(); return;
            }
            ::Sleep(30U);
            tas::TasShmBody shm{};
            if (!cli.PollShm(shm)) { cliFail = 3; cliErr = "PollShm failed"; return; }
            if (shm.mode != static_cast<std::uint8_t>(tas::EngineMode::Paused) ||
                (shm.flags & tas::kShmFlagPausedFromRec) == 0U ||
                (shm.flags & tas::kShmFlagPausedFromPlay) != 0U ||
                (shm.flags & tas::kShmFlagHasUnsavedRec) == 0U ||
                shm.totalFrames != 3U || shm.curFrame != 3U || shm.slowFactor != 4U) {
                cliFail = 4; cliErr = "SHM state after TakeOver(paused) mismatch"; return;
            }
            cli.Disconnect();
        });

        const std::uint64_t t0 = ::GetTickCount64();
        while (!cliDone.load(std::memory_order_acquire) && (::GetTickCount64() - t0) < 4000ULL) {
            callMain(mhMainPtr);
            ::Sleep(2U);
        }
        cliThr.join();
        EXPECT(cliFail == 0, "Test 36(2): IPC TakeOverRecord failed at step %d (%s)", cliFail, cliErr.c_str());

        // Markers > 3 (`m4`) must be truncated while `m0` and `m2` survive
        const auto mksAfter = eng.GetMarkersSnapshot();
        EXPECT(mksAfter.size() == 2U && mksAfter[0].name == "m0" && mksAfter[1].name == "m2",
               "Test 36(2): marker truncation mismatch (size=%zu)", mksAfter.size());

        // Record 1 frame via Latch (`RB`) in PAUSED [REC] -> totalFrames becomes 4
        eng.SetLatchButtons(tas::kPadBitRB, true);
        EXPECT(eng.StepFrames(1U), "Test 36(2): StepFrames(1) in PAUSED [REC] failed");
        callMain(mhMainPtr); callPad(padPtr); // Active F3 step
        callMain(mhMainPtr);                  // Finalize F3 -> frames_.size() == 4
        std::vector<tas::TasFrame> sliced;
        EXPECT(eng.EditGetFramesRange(0U, 4U, sliced) && sliced.size() == 4U &&
               (sliced[3].pad[0].on & tas::kPadBitRB) != 0U,
               "Test 36(2): PAUSED [REC] latch step did not append F3=RB (sz=%zu)", sliced.size());

        // Switch to LIVE Recording via TakeOverRecord(startPaused=false, slowFactor=1) & capture F4
        EXPECT(eng.TakeOverRecord(/*startPaused=*/false, /*slowFactor=*/1U),
               "Test 36(2): live TakeOverRecord failed");
        callMain(mhMainPtr); // Transitions to Recording @ F4 and runs live F4
        callMain(mhMainPtr); // Finalizes F4 -> frames_.size() == 5
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording && eng.CurrentFrame() == 5U,
               "Test 36(2): expected live Recording @ F5 (cur=%u)", eng.CurrentFrame());

        // Save fork to `ut36_fork`, then verify `rerecords == 2` in header!
        EXPECT(eng.SaveTape("ut36_fork"), "Test 36(2): SaveTape ut36_fork failed");
        callMain(mhMainPtr);
        tas::TasTapeMeta forkMeta{};
        std::vector<tas::TasTapeMarker> forkMks;
        const std::string forkPath = eng.GetTasDirectory() + "\\ut36_fork.mtas";
        EXPECT(tas::LoadTapeMtasHeaderOnly(forkPath.c_str(), forkMeta, forkMks) &&
               forkMeta.rerecords == 2U && forkMks.size() == 2U,
               "Test 36(2): fork header rerecords/markers mismatch (rerec=%u mks=%zu)",
               forkMeta.rerecords, forkMks.size());

        // Re-splice & Stop WITHOUT saving -> disk `ut36_fork.mtas` MUST NOT be overwritten!
        EXPECT(eng.Pause(), "Test 36(2): Pause before re-splice failed");
        callMain(mhMainPtr);
        EXPECT(eng.TakeOverRecord(/*startPaused=*/false, /*slowFactor=*/1U), "Test 36(2): re-splice failed");
        callMain(mhMainPtr); // Truncates & records
        EXPECT(eng.Stop(), "Test 36(2): Stop failed");
        callMain(mhMainPtr);

        tas::TasTapeMeta forkMetaAfterStop{};
        std::vector<tas::TasTapeMarker> forkMksAfterStop;
        EXPECT(tas::LoadTapeMtasHeaderOnly(forkPath.c_str(), forkMetaAfterStop, forkMksAfterStop) &&
               forkMetaAfterStop.rerecords == 2U,
               "Test 36(2): Stop silently overwrote spliced branch on disk (rerec=%u)!",
               forkMetaAfterStop.rerecords);

        // Verify original `ut36_orig.mtas` remained untouched on disk (still 5 frames, 3 markers, 0 rerecords)
        tas::TasTapeMeta origAfter{};
        std::vector<tas::TasTapeMarker> origMksAfter;
        EXPECT(tas::LoadTapeMtasHeaderOnly(origPath.c_str(), origAfter, origMksAfter) &&
               origAfter.totalFrames == 5U && origAfter.rerecords == 0U && origMksAfter.size() == 3U,
               "Test 36(2): original tape on disk was mutated!");

        eng.Shutdown();
        ::DeleteFileA(origPath.c_str());
        ::DeleteFileA((eng.GetTasDirectory() + "\\ut36_orig.fp.bin").c_str());
        ::DeleteFileA(forkPath.c_str());
        ::DeleteFileA((eng.GetTasDirectory() + "\\ut36_fork.fp.bin").c_str());
        ::VirtualFree(fakeExe, 0U, MEM_RELEASE);
    }

    std::printf("[PASS] Option 1 (TakeOverRecord splice, non-overwrite guarantee, HeaderOnly & exact Head-Aim math) verified!\n");
    return true;
}

bool Test_BetterInqLoadoutSwitchingAndCrossUserMtas() {
    // 1. `.mtas` [betterinq] serialization + parse + LoadTapeMtasHeaderOnly round-trip
    {
        tas::PagedFrameBuffer fb;
        tas::TasFrame f0{};
        f0.pad[0].on = tas::kPadBitY;
        f0.pad[1].on = tas::kPadBitY;
        f0.flags     = static_cast<std::uint8_t>(tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1);
        EXPECT(fb.pushBack(f0), "Test 37(1): pushBack failed");

        tas::TasTapeMeta meta{};
        meta.questId         = 66845U;
        meta.biqSetId        = 15;
        meta.biqSetName      = "Fatalis GS Heroics";
        meta.biqEquip        = 109;
        meta.biqItemStore    = 26;
        meta.biqFoodId       = 1;
        meta.biqFoodName     = "Heroics Meal";
        meta.biqPalicoDeploy = false;

        std::string text, err;
        EXPECT(tas::SerializeTapeMtas(fb, meta, {}, text, &err), "Test 37(1): Serialize failed: %s", err.c_str());
        EXPECT(text.find("set_id = 15\n") != std::string::npos &&
               text.find("set_name = \"Fatalis GS Heroics\"\n") != std::string::npos &&
               text.find("equip = 109\n") != std::string::npos &&
               text.find("item_store = 26\n") != std::string::npos &&
               text.find("food_id = 1\n") != std::string::npos &&
               text.find("food_name = \"Heroics Meal\"\n") != std::string::npos,
               "Test 37(1): serialized [betterinq] missing expected keys:\n%s", text.c_str());

        tas::PagedFrameBuffer fb2;
        tas::TasTapeMeta meta2{};
        std::vector<tas::TasTapeMarker> mks2;
        EXPECT(tas::ParseTapeMtas(text, fb2, meta2, mks2, &err), "Test 37(1): Parse failed: %s", err.c_str());
        EXPECT(meta2.biqSetId == 15 &&
               meta2.biqSetName == "Fatalis GS Heroics" &&
               meta2.biqEquip == 109 &&
               meta2.biqItemStore == 26 &&
               meta2.biqFoodId == 1 &&
               meta2.biqFoodName == "Heroics Meal",
               "Test 37(1): parsed [betterinq] mismatch (id=%d name='%s' eq=%d item=%d food=%d '%s')",
               meta2.biqSetId, meta2.biqSetName.c_str(), meta2.biqEquip, meta2.biqItemStore,
               meta2.biqFoodId, meta2.biqFoodName.c_str());
    }

    // 2. End-to-end Hub apply-then-depart, In-Quest unchanged (-1), In-Quest changed (ResetToHub -> HubApply -> Depart -1),
    //    Cross-user mismatch / unique name remap / explicit override, Pre-Record loadout stamp, and Studio IPC!
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 37(2): VirtualAlloc reserve failed");

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeImageSize;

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
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 37(2): commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
            auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
            tail[0] = 0xFFU; tail[1] = 0x25U; std::memset(tail + 2U, 0, 4U);
            const std::uint64_t bodyAddr = reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15);
            std::memcpy(tail + 6U, &bodyAddr, 8U);
        } else {
            std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
        }
        ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 32U);
    }

    const std::uint32_t sPages[] = { 0x0500C000U, 0x0500E000U, 0x05013000U, 0x05123000U, 0x051C4000U, 0x051C5000U };
    for (std::uint32_t pg : sPages) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 37(2): commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> mhMainBuf(0xB1000U, 0U), camSysBuf(0x1000U, 0U), camUnitBuf(0x2000U, 0U),
                              sPlBuf(0xB000U, 0U), plBuf(0x15000U, 0U), sQuestBuf(0x2B000U, 0U),
                              cmdCtrlBuf(0x1000U, 0U), padBuf(0x2000U, 0U);
    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(mhMainBuf.data());
    const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(camSysBuf.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(camUnitBuf.data());
    const auto sPlPtr     = reinterpret_cast<std::uintptr_t>(sPlBuf.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(plBuf.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(sQuestBuf.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(cmdCtrlBuf.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(padBuf.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr) = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)  = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr) = sPlPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)  = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)   = plPtr;

    // Configure rich mock Better-IN-Q sets & meals (starting in Gathering Hub, stage == 1!)
    g_mockBiq37 = MockBiqLoadoutState{};
    g_mockBiq37.status.ready           = 1U;
    g_mockBiq37.status.enabled         = 1U;
    g_mockBiq37.status.characterLinked = 1U;
    g_mockBiq37.status.startupReady    = 1U;
    g_mockBiq37.status.loading         = 0U;
    g_mockBiq37.status.stage           = 1U; // Gathering Hub
    g_mockBiq37.status.activeSet       = 15;
    g_mockBiq37.status.food            = 1;

    auto makeSet = [](std::int32_t id, const char* name, std::int32_t eq, std::int32_t item, std::int32_t food) {
        BetterINQ_SetInfo s{};
        s.structSize = sizeof(s);
        s.id         = id;
        s.equip      = eq;
        s.itemStore  = item;
        s.food       = food;
        s.quest      = 66845;
        std::snprintf(s.nameUtf8, sizeof(s.nameUtf8), "%s", name);
        return s;
    };
    auto makeFood = [](std::int32_t id, const char* name) {
        BetterINQ_FoodInfo f{};
        f.structSize = sizeof(f);
        f.id         = id;
        std::snprintf(f.nameUtf8, sizeof(f.nameUtf8), "%s", name);
        return f;
    };
    g_mockBiq37.sets.push_back(makeSet(15, "Fatalis GS Heroics", 109, 26, 1));
    g_mockBiq37.sets.push_back(makeSet(16, "Fatalis GS Safe",    110, 27, 2));
    g_mockBiq37.sets.push_back(makeSet(17, "UniqueSharedName",   111, 28, 1));
    g_mockBiq37.foods.push_back(makeFood(1, "Heroics Meal"));
    g_mockBiq37.foods.push_back(makeFood(2, "Attack Up L"));

    BetterINQ_ApiV1 api37{};
    api37.structSize       = sizeof(api37);
    api37.version          = BETTERINQ_API_VERSION_1;
    api37.Release          = &MockBiq37_Release;
    api37.GetStatus        = &MockBiq37_GetStatus;
    api37.ListSets         = &MockBiq37_ListSets;
    api37.ListFoods        = &MockBiq37_ListFoods;
    api37.RequestResetOnly = &MockBiq37_RequestResetOnly;
    api37.RequestQueueSet  = &MockBiq37_RequestQueueSet;
    api37.RequestRestart   = &MockBiq37_RequestRestart;
    api37.GetCommandStatus = &MockBiq37_GetCommandStatus;

    MhwRngHostApi fakeHost{};
    fakeHost.apiVersion      = kMhwRngApiVersion;
    fakeHost.structSize      = sizeof(MhwRngHostApi);
    fakeHost.exeBase         = exeBase;
    fakeHost.exeEnd          = exeEnd;
    fakeHost.GetSubPluginDir = &Fake_GetSubPluginDir;
    fakeHost.Log             = &Fake_Log;
    fakeHost.ChatPrint       = &Fake_ChatPrint;
    fakeHost.ChatPrintf      = &Fake_ChatPrintf;
    fakeHost.ChatPrintAsync  = &Fake_ChatPrintAsync;
    fakeHost.ChatPrintfAsync = &Fake_ChatPrintfAsync;
    fakeHost.SetEngineMode   = &Fake_SetEngineMode;
    fakeHost.GetEngineMode   = &Fake_GetEngineMode;
    fakeHost.ResetEpoch      = &Fake_ResetEpoch;
    fakeHost.GetMasterSeed   = &Fake_GetMasterSeed;
    fakeHost.ExecuteCommand  = &Fake_ExecuteCommand;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 37(2): Init failed");
    eng.AttachCustomBetterInqForTest(api37, 37ULL);
    eng.SetHubLoadoutSettleMsForTest(0ULL); // Deterministic zero-delay settle for offline unit test

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmd  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto setHubState = [&]() {
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 0U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
        g_mockBiq37.status.stage        = 1U;
        g_mockBiq37.status.loading      = 0U;
        g_mockBiq37.status.restartStage = 0;
    };
    auto completeQuestEntry = [&]() {
        g_mockBiq37.status.loading = 1U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
        callMain(mhMainPtr); // WaitingLeave -> WaitingControl
        g_mockBiq37.status.loading      = 0U;
        g_mockBiq37.status.restartStage = 0;
        g_mockBiq37.status.stage        = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;
        callCmd(cmdCtrlPtr);
        callMain(mhMainPtr); // WaitingControl -> Frame-0 Sync Barrier!
    };
    auto completeHubReturn = [&]() {
        g_mockBiq37.status.loading = 1U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
        callMain(mhMainPtr); // WaitingHubReturn sees loading/leave
        setHubState();
        callMain(mhMainPtr); // WaitingHubReturn -> HubApplyLoadout
    };

    // --- Case A: Hub departure with `Rec -r` and explicit `biqSetId = 15` ---
    // Must call QueueSet(15) in Hub FIRST, then RequestRestart(Q66845, setId=-1), and stamp [betterinq] into .mtas!
    setHubState();
    EXPECT(eng.StartRecord("ut37_biq", true, 66845U, 15), "Test 37(A): StartRecord failed");
    callMain(mhMainPtr); // IssueRequest -> HubApplyLoadout
    callMain(mhMainPtr); // HubApplyLoadout -> RequestQueueSet(15) -> WaitingHubLoadout
    callMain(mhMainPtr); // WaitingHubLoadout -> settle(0ms) -> IssueRequest (prepared=true)
    callMain(mhMainPtr); // IssueRequest -> RequestRestart(Q66845, setId=-1) -> WaitingLeave
    EXPECT(g_mockBiq37.resetOnlyCount == 0U &&
           g_mockBiq37.queueSetCount == 1U && g_mockBiq37.lastQueueSetId == 15 &&
           g_mockBiq37.restartCount == 1U && g_mockBiq37.lastRestartSet == -1 &&
           g_mockBiq37.callLog.size() == 2U &&
           g_mockBiq37.callLog[0] == "QueueSet:15" &&
           g_mockBiq37.callLog[1] == "Restart:set=-1",
           "Test 37(A): Hub Rec -r did not run QueueSet(15) then Restart(set=-1) (rst=%u qset=%u restart=%u)",
           g_mockBiq37.resetOnlyCount, g_mockBiq37.queueSetCount, g_mockBiq37.restartCount);

    completeQuestEntry(); // Frame-0 -> Recording + stamps [betterinq]
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording,
           "Test 37(A): expected Recording mode after Frame-0 latch (mode=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));
    callMain(mhMainPtr);  // Record 2 frames
    callMain(mhMainPtr);
    EXPECT(eng.Stop(), "Test 37(A): Stop failed");
    callMain(mhMainPtr);  // Auto-saves ut37_biq.mtas!

    const std::string recPath = eng.GetTasDirectory() + "\\ut37_biq.mtas";
    tas::TasTapeMeta recMeta{};
    std::vector<tas::TasTapeMarker> recMks;
    EXPECT(tas::LoadTapeMtasHeaderOnly(recPath.c_str(), recMeta, recMks),
           "Test 37(A): LoadTapeMtasHeaderOnly ut37_biq.mtas failed");
    EXPECT(recMeta.biqSetId == 15 &&
           recMeta.biqSetName == "Fatalis GS Heroics" &&
           recMeta.biqEquip == 109 &&
           recMeta.biqItemStore == 26 &&
           recMeta.biqFoodId == 1 &&
           recMeta.biqFoodName == "Heroics Meal",
           "Test 37(A): Recorded [betterinq] mismatch (id=%d name='%s' eq=%d item=%d food=%d '%s')",
           recMeta.biqSetId, recMeta.biqSetName.c_str(), recMeta.biqEquip, recMeta.biqItemStore,
           recMeta.biqFoodId, recMeta.biqFoodName.c_str());

    // --- Case B: In-Quest (`stage == 2`) Play -r with UNCHANGED loadout (#15) -> direct fast setId = -1 ---
    g_mockBiq37.callLog.clear();
    g_mockBiq37.resetOnlyCount = 0U;
    g_mockBiq37.queueSetCount  = 0U;
    g_mockBiq37.restartCount   = 0U;
    EXPECT(eng.StartPlay("ut37_biq", true, 66845U, tas::kBiqSetAuto), "Test 37(B): StartPlay failed");
    callMain(mhMainPtr); // IssueRequest sees in-quest + unchanged (#15) -> immediate RequestRestart(setId=-1)!
    EXPECT(g_mockBiq37.resetOnlyCount == 0U &&
           g_mockBiq37.queueSetCount == 0U &&
           g_mockBiq37.restartCount == 1U &&
           g_mockBiq37.lastRestartSet == -1 &&
           g_mockBiq37.callLog.size() == 1U &&
           g_mockBiq37.callLog[0] == "Restart:set=-1",
           "Test 37(B): In-quest unchanged loadout should go straight to Restart(set=-1) (logSz=%zu)",
           g_mockBiq37.callLog.size());
    completeQuestEntry();
    EXPECT(eng.Stop(), "Test 37(B): Stop failed");
    callMain(mhMainPtr);

    // --- Case C: In-Quest (`stage == 2`) CHANGED loadout (#15 -> #16) -> ResetToHub -> QueueSet(16) -> Restart(-1) ---
    g_mockBiq37.callLog.clear();
    g_mockBiq37.resetOnlyCount = 0U;
    g_mockBiq37.queueSetCount  = 0U;
    g_mockBiq37.restartCount   = 0U;
    EXPECT(eng.StartPlay("ut37_biq", true, 66845U, 16), "Test 37(C): StartPlay(set=16) failed");
    callMain(mhMainPtr); // IssueRequest sees changed (15 -> 16) -> ResetToHub
    callMain(mhMainPtr); // ResetToHub -> RequestResetOnly -> WaitingHubReturn
    completeHubReturn(); // WaitingHubReturn -> HubApplyLoadout
    callMain(mhMainPtr); // HubApplyLoadout -> RequestQueueSet(16) -> WaitingHubLoadout
    callMain(mhMainPtr); // WaitingHubLoadout -> settle -> IssueRequest (prepared=true)
    callMain(mhMainPtr); // IssueRequest -> RequestRestart(Q66845, setId=-1) -> WaitingLeave
    EXPECT(g_mockBiq37.resetOnlyCount == 1U &&
           g_mockBiq37.queueSetCount == 1U && g_mockBiq37.lastQueueSetId == 16 &&
           g_mockBiq37.restartCount == 1U && g_mockBiq37.lastRestartSet == -1 &&
           g_mockBiq37.callLog.size() == 3U &&
           g_mockBiq37.callLog[0] == "ResetOnly" &&
           g_mockBiq37.callLog[1] == "QueueSet:16" &&
           g_mockBiq37.callLog[2] == "Restart:set=-1" &&
           eng.GetLastAppliedBiqSetIdForTest() == 16,
           "Test 37(C): In-quest loadout switch sequence mismatch (rst=%u qset=%u restart=%u applied=%d)",
           g_mockBiq37.resetOnlyCount, g_mockBiq37.queueSetCount, g_mockBiq37.restartCount,
           eng.GetLastAppliedBiqSetIdForTest());
    completeQuestEntry();
    EXPECT(eng.Stop(), "Test 37(C): Stop failed");
    callMain(mhMainPtr);

    // Follow-up in-quest restart with #16 must now be UNCHANGED (fast -1, zero ResetOnly/QueueSet!)
    g_mockBiq37.callLog.clear();
    g_mockBiq37.resetOnlyCount = 0U;
    g_mockBiq37.queueSetCount  = 0U;
    g_mockBiq37.restartCount   = 0U;
    EXPECT(eng.RerunTo(1U, true, 66845U, 16), "Test 37(C2): RerunTo(set=16) failed");
    callMain(mhMainPtr);
    EXPECT(g_mockBiq37.resetOnlyCount == 0U && g_mockBiq37.queueSetCount == 0U &&
           g_mockBiq37.restartCount == 1U && g_mockBiq37.lastRestartSet == -1,
           "Test 37(C2): Follow-up in-quest restart with #16 should use fast -1");
    completeQuestEntry();
    EXPECT(eng.Stop(), "Test 37(C2): Stop failed");
    callMain(mhMainPtr);

    // --- Case D: Cross-user `.mtas` mismatch safety + unique name remap + Studio IPC round-trip ---
    // Bind tape to a stranger's set (#15 "StrangerBuild"): local #15 has a DIFFERENT name ("Fatalis GS Heroics")!
    tas::TasIpcSetTapeBiqReq strangerReq{};
    strangerReq.setId     = 15;
    strangerReq.equip     = 77;
    strangerReq.itemStore = 12;
    strangerReq.foodId    = 1;
    std::snprintf(strangerReq.setName,  sizeof(strangerReq.setName),  "%s", "StrangerBuild");
    std::snprintf(strangerReq.foodName, sizeof(strangerReq.foodName), "%s", "Heroics Meal");
    EXPECT(eng.SetTapeBiqMeta(strangerReq), "Test 37(D): SetTapeBiqMeta stranger failed");

    g_mockBiq37.callLog.clear();
    g_mockBiq37.resetOnlyCount = 0U;
    g_mockBiq37.queueSetCount  = 0U;
    g_mockBiq37.restartCount   = 0U;
    EXPECT(eng.RequestRestart(66845U, tas::PostRestartAction::Play, tas::kBiqSetAuto),
           "Test 37(D): RequestRestart auto on mismatched tape failed");
    callMain(mhMainPtr); // Must NOT blindly equip local #15 -> safe direct -1!
    EXPECT(g_mockBiq37.resetOnlyCount == 0U && g_mockBiq37.queueSetCount == 0U &&
           g_mockBiq37.restartCount == 1U && g_mockBiq37.lastRestartSet == -1,
           "Test 37(D): Cross-user mismatched tape MUST NOT auto-equip wrong local set!");
    completeQuestEntry();
    EXPECT(eng.Stop(), "Test 37(D): Stop failed");
    callMain(mhMainPtr);

    // Unique name remap: tape has set_id = 99, set_name = "UniqueSharedName" -> remaps to local #17 (ResetToHub -> QueueSet:17)!
    tas::TasIpcSetTapeBiqReq remapReq{};
    remapReq.setId = 99;
    std::snprintf(remapReq.setName, sizeof(remapReq.setName), "%s", "UniqueSharedName");
    EXPECT(eng.SetTapeBiqMeta(remapReq), "Test 37(D2): SetTapeBiqMeta remap failed");
    g_mockBiq37.callLog.clear();
    g_mockBiq37.resetOnlyCount = 0U;
    g_mockBiq37.queueSetCount  = 0U;
    g_mockBiq37.restartCount   = 0U;
    EXPECT(eng.RequestRestart(66845U, tas::PostRestartAction::Play, tas::kBiqSetAuto),
           "Test 37(D2): RequestRestart unique-name remap failed");
    callMain(mhMainPtr); // IssueRequest -> ResetToHub (16 -> 17)
    callMain(mhMainPtr); // ResetToHub -> RequestResetOnly
    completeHubReturn(); // -> HubApplyLoadout
    callMain(mhMainPtr); // -> QueueSet:17
    callMain(mhMainPtr); // -> IssueRequest
    callMain(mhMainPtr); // -> Restart:set=-1
    EXPECT(g_mockBiq37.resetOnlyCount == 1U && g_mockBiq37.queueSetCount == 1U &&
           g_mockBiq37.lastQueueSetId == 17 && g_mockBiq37.restartCount == 1U,
           "Test 37(D2): Unique name remap did not apply local #17 (qset=%d)", g_mockBiq37.lastQueueSetId);
    completeQuestEntry();
    EXPECT(eng.Stop(), "Test 37(D2): Stop failed");
    callMain(mhMainPtr);

    // --- Case E: Live Studio IPC (`GetBetterInqSets`, `SetTapeBiqMeta`, SHM fields) ---
    const std::uint32_t pid = static_cast<std::uint32_t>(::GetCurrentProcessId());
    std::atomic<bool> cliDone{ false };
    int cliFail = 0;
    std::string cliErr;
    std::thread cliThr([&]() {
        struct Guard { std::atomic<bool>& f; ~Guard() { f.store(true, std::memory_order_release); } } g{ cliDone };
        studio::StudioIpcClient cli;
        if (!cli.Connect(pid)) { cliFail = 1; cliErr = cli.LastError(); return; }
        std::vector<tas::TasIpcBiqSetEntry> gotSets;
        if (!cli.GetBetterInqSets(gotSets) || gotSets.size() != 3U ||
            gotSets[0].id != 15 || std::strcmp(gotSets[0].name, "Fatalis GS Heroics") != 0 ||
            gotSets[0].equip != 109 || gotSets[0].itemStore != 26 ||
            std::strcmp(gotSets[0].foodName, "Heroics Meal") != 0) {
            cliFail = 2; cliErr = "GetBetterInqSets mismatch"; return;
        }
        tas::TasIpcSetTapeBiqReq bindReq{};
        bindReq.setId     = 16;
        bindReq.equip     = 110;
        bindReq.itemStore = 27;
        bindReq.foodId    = 2;
        std::snprintf(bindReq.setName,  sizeof(bindReq.setName),  "%s", "Fatalis GS Safe");
        std::snprintf(bindReq.foodName, sizeof(bindReq.foodName), "%s", "Attack Up L");
        std::string msg;
        if (!cli.SetTapeBiqMeta(bindReq, &msg)) {
            cliFail = 3; cliErr = cli.LastError(); return;
        }
        ::Sleep(30U);
        tas::TasShmBody shm{};
        if (!cli.PollShm(shm)) { cliFail = 4; cliErr = "PollShm failed"; return; }
        if ((shm.flags & tas::kShmFlagBiqConnected) == 0U ||
            shm.biqStage != 2U || shm.biqActiveSetId != 17 || shm.biqAppliedSetId != 17 ||
            shm.tapeBiqSetId != 16 || shm.tapeBiqEquip != 110 || shm.tapeBiqItemStore != 27 ||
            shm.tapeBiqFoodId != 2 ||
            std::strcmp(shm.tapeBiqSetName, "Fatalis GS Safe") != 0 ||
            std::strcmp(shm.tapeBiqFoodName, "Attack Up L") != 0) {
            cliFail = 5; cliErr = "SHM BetterINQ fields mismatch"; return;
        }
        cli.Disconnect();
    });

    const std::uint64_t t0 = ::GetTickCount64();
    while (!cliDone.load(std::memory_order_acquire) && (::GetTickCount64() - t0) < 4000ULL) {
        callMain(mhMainPtr);
        ::Sleep(2U);
    }
    cliThr.join();
    EXPECT(cliFail == 0, "Test 37(E): Studio IPC BetterINQ test failed at step %d (%s)", cliFail, cliErr.c_str());

    eng.Shutdown();
    ::DeleteFileA(recPath.c_str());
    ::DeleteFileA((eng.GetTasDirectory() + "\\ut37_biq.fp.bin").c_str());
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] Better-IN-Q loadout switching (Hub apply-then-depart, In-Quest unchanged -1 / changed ResetToHub->HubApply->Depart, cross-user safety, Rec stamp & Studio IPC) verified!\n");
    return true;
}
