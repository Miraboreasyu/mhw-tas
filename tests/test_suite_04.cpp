// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 04
// ============================================================================
#include "test_common.h"

// ---- Test 11: #95/#96/#97/#98 Regressions:
//               1. True Single-Thread Lock (`sMain + 0xCC` + `+0xD0`, guarded on `+0x90 != 0`)
//                  save -> write 1 -> per-tick re-assert -> restore 16 + live `status.liveThreadNum`
//               2. Gamepad Rumble Kill-Switch (`sMhPad +0x1CA/+0x4A2/+0x77A/+0xA52` & `+0xB98`)
//                  PRE-orig during Playing/Paused/Turbo/SlowMo, backward-time clamp only during 1x Recording,
//                  and flush on Stop/RestoreAllEngineOverrides! ----

bool Test_TrueSingleThreadLockAndPadRumble() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 11: VirtualAlloc reserve failed");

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
               "Test 11: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
            // Faithfully emulate MHW's sMain::updateTiming pause/step (+0x8E/+0x88 -> +0x8F) semantics!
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
               "Test 11: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0x2000U, 0U);
    std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    std::vector<std::uint8_t> fakeKb(0x4000U, 0U);
    std::vector<std::uint8_t> fakeMouse(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);

    const auto mhMainPtr = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto padPtr    = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr     = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr  = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;

    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit) = 60.0f;
    *reinterpret_cast<std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs) = 10000ULL;

    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\thr11.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\thr11.fp.bin");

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

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 11: Init failed");

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callPadMove  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);

    auto clearStopVib = [&]() {
        *reinterpret_cast<std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq0) = 0U;
        *reinterpret_cast<std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq1) = 0U;
        *reinterpret_cast<std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq2) = 0U;
        *reinterpret_cast<std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq3) = 0U;
    };
    auto allStopVibSet = [&]() -> bool {
        return *reinterpret_cast<const std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq0) == 1U &&
               *reinterpret_cast<const std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq1) == 1U &&
               *reinterpret_cast<const std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq2) == 1U &&
               *reinterpret_cast<const std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq3) == 1U;
    };
    auto anyStopVibSet = [&]() -> bool {
        return *reinterpret_cast<const std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq0) != 0U ||
               *reinterpret_cast<const std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq1) != 0U ||
               *reinterpret_cast<const std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq2) != 0U ||
               *reinterpret_cast<const std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq3) != 0U;
    };

    // --- 1A. Guard: when `sMain + 0x90 == 0` (pre-worker-pool boot), MUST NOT write `+0xCC`! ---
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 0U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 0U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 16U;

    EXPECT(eng.StartRecord("thr11", false), "Test 11: StartRecord (created=0) failed");
    callMainTick(mhMainPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 1U,
           "Test 11: +0x90==0 guard failed (+0xCC=%u +0xD0=%u)",
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum),
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum));
    EXPECT(eng.Stop(), "Test 11: Stop (created=0) failed");
    callMainTick(mhMainPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 16U,
           "Test 11: Failed to restore +0xD0=16 after created=0 test");

    // --- 1B. True Single-Thread Lock (`+0x90 == 1`, `mThreadNum = 16`, `mRequestThreadNum = 16`)
    //         + Canonical Monotonic Virtual Clock Phase Alignment (`mWallFrame % 420000`, `mWallMs % 60000`)
    //         + Live FPS Lock (`+0x64=60.0f`, `+0x68=60.0f`, `+0xA8=0.0f`) (#103) ---
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 16U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 16U;
    *reinterpret_cast<std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs)           = 77777ULL;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainWallFrame)        = 12345U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainAvgFps)                   = 144.25f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainInstFps)                  = 138.50f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainDeltaAccum)               = 0.375f;

    EXPECT(eng.StartRecord("thr11", false), "Test 11: StartRecord (created=1) failed");
    callMainTick(mhMainPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 1U &&
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 1U,
           "Test 11: True single-thread lock did not set +0xCC=1 and +0xD0=1!");
    {
        const std::uint32_t wf0 = *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainWallFrame);
        const std::uint64_t ms0 = *reinterpret_cast<const std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs);
        EXPECT(wf0 > 12345U && wf0 == 420001U &&
               ((wf0 - 1U) % 420000U) == 0U && ((wf0 - 1U) % 3U) == 0U && ((wf0 - 1U) % 100U) == 0U,
               "Test 11: mWallFrame not monotonically phase-aligned to 420000 (got %u)", wf0);
        EXPECT(ms0 > 77777ULL && ms0 == 120016ULL && ((ms0 - 16ULL) % 60000ULL) == 0ULL,
               "Test 11: mWallMs not monotonically phase-aligned to 60000 (got %llu)",
               static_cast<unsigned long long>(ms0));
        EXPECT(*reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainAvgFps) == 60.0f &&
               *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainInstFps) == 60.0f &&
               *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainDeltaAccum) == 0.0f,
               "Test 11: +0x64/+0x68/+0xA8 not locked to (60.0f, 60.0f, 0.0f)!");
        const auto st = eng.GetStatusSnapshot();
        EXPECT(st.hasLiveThreadNum && st.liveThreadNum == 1U,
               "Test 11: GetStatusSnapshot().liveThreadNum expected 1, got %u", st.liveThreadNum);
    }

    // Simulate external thread-count mutation -> next main tick MUST re-assert BOTH +0xCC=1 and +0xD0=1!
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 16U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 16U;
    callMainTick(mhMainPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 1U &&
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 1U,
           "Test 11: Per-tick re-assert failed to re-lock +0xCC=1 and +0xD0=1!");

    // --- 2A. Rumble during unpaused 1x Recording: forward wallMs preserves rumble; backward prevWallMs clamps to 0 ---
    clearStopVib();
    const std::uint64_t curWallMs = *reinterpret_cast<const std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs);
    *reinterpret_cast<std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) = curWallMs - 16ULL;
    callPadMove(padPtr);
    EXPECT(!anyStopVibSet() &&
           *reinterpret_cast<const std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) == (curWallMs - 16ULL),
           "Test 11: Unpaused 1x Recording (forward time) MUST preserve live rumble!");

    *reinterpret_cast<std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) = curWallMs + 500ULL; // backward snap!
    callPadMove(padPtr);
    EXPECT(!anyStopVibSet() &&
           *reinterpret_cast<const std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) == 0ULL,
           "Test 11: Unpaused 1x Recording backward mPrevWallMs MUST zero +0xB98 without muting rumble!");

    // --- 2B. Rumble during Paused: MUST set all 4 stopVib bytes + zero +0xB98 ---
    EXPECT(eng.Pause(), "Test 11: Pause failed");
    callMainTick(mhMainPtr);
    clearStopVib();
    *reinterpret_cast<std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) = 12345ULL;
    callPadMove(padPtr);
    EXPECT(allStopVibSet() &&
           *reinterpret_cast<const std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) == 0ULL,
           "Test 11: Paused state MUST silence all 4 pad rumble motors & zero +0xB98!");

    // --- 2C. Rumble during Playing + second run from totally different raw phase (% 3 == 2) ---
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainWallFrame) = 500002U; // % 3 == 2
    *reinterpret_cast<std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs)    = 199999ULL;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainAvgFps)            = 91.5f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainInstFps)           = 88.25f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainDeltaAccum)        = 0.9f;
    EXPECT(eng.StartPlay("thr11", false), "Test 11: StartPlay failed");
    callMainTick(mhMainPtr);
    {
        const std::uint32_t wfPlay = *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainWallFrame);
        const std::uint64_t msPlay = *reinterpret_cast<const std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs);
        EXPECT(wfPlay > 500002U && wfPlay == 840001U && (wfPlay % 420000U) == 1U,
               "Test 11: Play run mWallFrame did not align strictly up with identical phase (got %u)", wfPlay);
        EXPECT(msPlay > 199999ULL && msPlay == 240016ULL && ((msPlay - 16ULL) % 60000ULL) == 0ULL,
               "Test 11: Play run mWallMs did not align strictly up with identical phase (got %llu)",
               static_cast<unsigned long long>(msPlay));
        EXPECT(*reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainAvgFps) == 60.0f &&
               *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainInstFps) == 60.0f &&
               *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainDeltaAccum) == 0.0f,
               "Test 11: Play run did not lock +0x64/+0x68/+0xA8!");
    }
    clearStopVib();
    *reinterpret_cast<std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) = 54321ULL;
    callPadMove(padPtr);
    EXPECT(allStopVibSet() &&
           *reinterpret_cast<const std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) == 0ULL,
           "Test 11: Playing state MUST silence all 4 pad rumble motors & zero +0xB98!");

    // --- 2D. Stop() -> flushes pad rumble + restores BOTH +0xCC=16 and +0xD0=16! ---
    clearStopVib();
    *reinterpret_cast<std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) = 99999ULL;
    EXPECT(eng.Stop(), "Test 11: Stop failed");
    callMainTick(mhMainPtr);
    EXPECT(allStopVibSet() &&
           *reinterpret_cast<const std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) == 0ULL,
           "Test 11: RestoreAllEngineOverrides on Stop MUST flush pad rumble & zero +0xB98!");
    EXPECT(*reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 16U &&
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 16U,
           "Test 11: Stop failed to restore +0xCC=16 and +0xD0=16 (+0xCC=%u +0xD0=%u)!",
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum),
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum));
    {
        const auto st = eng.GetStatusSnapshot();
        EXPECT(st.hasLiveThreadNum && st.liveThreadNum == 16U,
               "Test 11: Post-Stop GetStatusSnapshot().liveThreadNum expected 16, got %u", st.liveThreadNum);
    }

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\thr11.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\thr11.fp.bin");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #95/#96/#97/#98 regressions verified (true single-thread sMain+0xCC/+0xD0 +0x90 guard & sMhPad rumble kill-switch/clamp)!\n");
    return true;
}

// ---- Test 12: #108/#110 Better-IN-Q Crash & First-Restart Delay Regressions:
//               (a) Pre-issue readiness wait (`startupReady == 0` holds in `IssueRequest`) + explicit
//                   `setId = -1` with `BETTERINQ_RESTART_OVERRIDE_SET` asserted on live restart path
//               (b) Async `PollCommandStatus` `BETTERINQ_CMD_FAILED` (`BETTERINQ_ERR_BUSY`) -> backoff retry -> success
//               (c) Non-retryable `BETTERINQ_ERR_DORMANT` -> immediate fast-fail to `Idle` with 0 retries
//               (d) Hub-origin (`!inQuest`): stays in `WaitingLeave` despite `!inQuest`, detects `restartStage 1 -> 0`
//                   stall with auto-retry, and latches Frame-0 cleanly on `loading 1 -> 0` + `inQuest == true`! ----

bool Test_BetterInqSetIdOverrideAndAsyncRetries() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 12: VirtualAlloc reserve failed");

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
               "Test 12: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
            // Faithfully emulate MHW's sMain::updateTiming pause/step (+0x8E/+0x88 -> +0x8F) semantics!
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
               "Test 12: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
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
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;

    // Initial In-Quest state (Q66845)
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    g_fakeRngMode     = kMhwRngModeSelective;
    g_fakeEpochResets = 0ULL;
    g_mockThkResets   = 0U;
    g_mockCritResets  = 0U;
    g_mockBiq         = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 0U; // Held back to test pre-issue readiness wait!
    g_mockBiq.status.loading         = 0U;
    g_mockBiq.status.restartStage    = 0;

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

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 12: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 99ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    // --- (a) Pre-issue readiness wait (`startupReady == 0`) + explicit `setId = -1` OVERRIDE_SET ---
    EXPECT(eng.RequestRestart(66845U), "Test 12(a): RequestRestart failed");
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    EXPECT(g_mockBiq.requestCount == 0U &&
           eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 12(a): Must wait in IssueRequest while startupReady==0 (reqs=%u mode=%u)",
           g_mockBiq.requestCount, static_cast<unsigned>(eng.GetStatusSnapshot().mode));

    g_mockBiq.status.startupReady = 1U;
    g_mockBiq.setStage1OnReq      = false; // Next step tests async ERR_BUSY failure before stage advances
    callMainTick(mhMainPtr);
    EXPECT(g_mockBiq.requestCount == 1U &&
           g_mockBiq.lastQuestId == 66845 &&
           (g_mockBiq.lastFlags & BETTERINQ_RESTART_OVERRIDE_SET) != 0U &&
           g_mockBiq.lastSetId == -1,
           "Test 12(a): Expected RequestRestart(Q66845, OVERRIDE_SET, setId=-1) once startupReady=1 (cnt=%u flags=0x%X set=%d)",
           g_mockBiq.requestCount, g_mockBiq.lastFlags, g_mockBiq.lastSetId);

    // --- (b) Async `BETTERINQ_CMD_FAILED` (`BETTERINQ_ERR_BUSY`) -> 350ms backoff retry -> success ---
    g_mockBiq.cmdState  = BETTERINQ_CMD_FAILED;
    g_mockBiq.cmdResult = BETTERINQ_ERR_BUSY;
    callMainTick(mhMainPtr); // WaitingLeave sees FAILED/ERR_BUSY -> schedules retry in +350ms
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && g_mockBiq.requestCount == 1U,
           "Test 12(b): Async ERR_BUSY should keep Restarting and defer retry (mode=%u reqs=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), g_mockBiq.requestCount);

    callMainTick(mhMainPtr); // Immediate tick inside 350ms backoff must NOT re-issue yet
    EXPECT(g_mockBiq.requestCount == 1U,
           "Test 12(b): Retry fired prematurely before 350ms backoff (reqs=%u)", g_mockBiq.requestCount);

    ::Sleep(370);
    g_mockBiq.cmdState       = BETTERINQ_CMD_COMPLETED;
    g_mockBiq.cmdResult      = BETTERINQ_OK;
    g_mockBiq.setStage1OnReq = true;
    callMainTick(mhMainPtr); // Backoff elapsed -> issues retry #2!
    EXPECT(g_mockBiq.requestCount == 2U &&
           (g_mockBiq.lastFlags & BETTERINQ_RESTART_OVERRIDE_SET) != 0U &&
           g_mockBiq.lastSetId == -1,
           "Test 12(b): Expected retry #2 with OVERRIDE_SET=-1 after 350ms backoff (reqs=%u flags=0x%X set=%d)",
           g_mockBiq.requestCount, g_mockBiq.lastFlags, g_mockBiq.lastSetId);

    // Complete reload -> Frame-0 latch -> Paused
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused,
           "Test 12(b): Expected Frame-0 latch (Paused) after ERR_BUSY retry succeeded (mode=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));
    EXPECT(eng.Stop(), "Test 12(b): Stop failed");
    callMainTick(mhMainPtr);

    // --- (c) Non-retryable async failure (`BETTERINQ_ERR_DORMANT`) -> immediate fast-fail with 0 retries ---
    g_mockBiq.requestCount        = 0U;
    g_mockBiq.status.restartStage = 0;
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.setStage1OnReq      = false;
    g_mockBiq.cmdState            = BETTERINQ_CMD_FAILED;
    g_mockBiq.cmdResult           = BETTERINQ_ERR_DORMANT;
    EXPECT(eng.RequestRestart(66845U), "Test 12(c): RequestRestart failed");
    callMainTick(mhMainPtr); // IssueRequest -> WaitingLeave (requestCount == 1)
    callMainTick(mhMainPtr); // WaitingLeave polls FAILED/ERR_DORMANT -> fast-fail -> Idle!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           g_mockBiq.requestCount == 1U &&
           g_fakeRngMode == kMhwRngModeSelective,
           "Test 12(c): Non-retryable ERR_DORMANT must fast-fail with 0 retries & restore RNG mode (mode=%u reqs=%u rng=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), g_mockBiq.requestCount, g_fakeRngMode);

    // --- (d) Hub-origin (`!inQuest`): stays in `WaitingLeave`, detects `restartStage 1 -> 0` stall -> auto-retries -> completes ---
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U; // Hub (NOT in quest!)
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 0U;
    g_mockBiq.requestCount        = 0U;
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    g_mockBiq.status.startupReady = 1U;
    g_mockBiq.setStage1OnReq      = true;
    g_mockBiq.cmdState            = BETTERINQ_CMD_COMPLETED;
    g_mockBiq.cmdResult           = BETTERINQ_OK;

    EXPECT(eng.RequestRestart(66845U), "Test 12(d): Hub RequestRestart failed");
    callMainTick(mhMainPtr); // IssueRequest (preRestartInQuest_=false) -> RequestRestart #1 (restartStage=1)
    EXPECT(g_mockBiq.requestCount == 1U && g_mockBiq.status.restartStage == 1,
           "Test 12(d): Hub initial RequestRestart failed");

    // Multiple ticks in Hub (`!inQuest`, `loading==0`, `restartStage==1`): MUST stay in WaitingLeave (NOT prematurely WaitingControl!)
    callMainTick(mhMainPtr); // Polls COMPLETED/OK, sets sawRestartActive_=true
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && g_mockBiq.requestCount == 1U,
           "Test 12(d): Hub must remain in Restarting/WaitingLeave while loading==0");

    // Simulate CantQ()/RestartWatchdog dropping restartStage 1 -> 0 without departure!
    g_mockBiq.status.restartStage = 0;
    callMainTick(mhMainPtr); // Starts restartInactiveMs_ timer inside WaitingLeave
    ::Sleep(1050);           // Exceeds 1000ms stallLimitMs (sawRestartActive_ == true)
    callMainTick(mhMainPtr); // WaitingLeave detects stage=0 stall -> schedules auto-retry (+400ms) -> IssueRequest!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && g_mockBiq.requestCount == 1U,
           "Test 12(d): Expected stage=0 stall to enter 400ms retry backoff (mode=%u reqs=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), g_mockBiq.requestCount);

    ::Sleep(420);
    callMainTick(mhMainPtr); // Auto-retry fires RequestRestart #2!
    EXPECT(g_mockBiq.requestCount == 2U &&
           (g_mockBiq.lastFlags & BETTERINQ_RESTART_OVERRIDE_SET) != 0U &&
           g_mockBiq.lastSetId == -1,
           "Test 12(d): Hub stage=0 stall did NOT auto-retry (proves WaitingLeave retention + retry; reqs=%u flags=0x%X set=%d)",
           g_mockBiq.requestCount, g_mockBiq.lastFlags, g_mockBiq.lastSetId);

    // Complete Hub -> Quest 66845 load -> Frame-0 latch!
    g_mockBiq.status.loading = 1U;
    callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl (sawLoadingAfterLeave_=true)
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // WaitingControl latches Frame-0!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused,
           "Test 12(d): Hub-origin restart failed to latch Frame-0 after load (mode=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));

    eng.Shutdown();
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #108/#110 BetterINQ regressions verified (setId=-1 OVERRIDE_SET, startupReady wait, async ERR_BUSY retry, ERR_DORMANT fast-fail, Hub WaitingLeave + stage=0 auto-retry)!\n");
    return true;
}
