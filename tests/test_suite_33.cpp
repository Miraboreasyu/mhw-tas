// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 33
// ============================================================================
#include "test_common.h"

// ============================================================================
//  Test 53: Authoritative Tape `quest_id` Resolution on Play/FF/Verify/Rerun (#175/#180)
//           + BetterINQ Set Precedence & Record/Pause Preservation
// ============================================================================
struct MockBiq53State {
    BetterINQ_Status status{};
    std::uint64_t    nextReqId        = 5300ULL;
    std::uint32_t    restartCalls     = 0U;
    std::int32_t     lastRestartQuest = -1;
    std::int32_t     lastRestartSet   = -99;
    std::uint32_t    queueSetCalls    = 0U;
    std::int32_t     lastQueueSetId   = -99;
};
static MockBiq53State g_mockBiq53{};

static std::int32_t __cdecl MockBiq53_GetStatus(BetterINQ_Session, BetterINQ_Status* outStatus) {
    if (!outStatus) return BETTERINQ_ERR_INVALID_ARG;
    *outStatus = g_mockBiq53.status;
    outStatus->structSize = sizeof(BetterINQ_Status);
    outStatus->apiVersion = BETTERINQ_API_VERSION_1;
    return BETTERINQ_OK;
}
static std::int32_t __cdecl MockBiq53_ListSets(BetterINQ_Session, BetterINQ_SetInfo* outSets, std::uint32_t cap, std::uint32_t* outCount) {
    static const BetterINQ_SetInfo kSets[3] = {
        { sizeof(BetterINQ_SetInfo), 1,  "FatalisSet",  1, 2, 1, 66845, 1, { 0, 0, 0 } },
        { sizeof(BetterINQ_SetInfo), 16, "AltSet16",    5, 2, 1, 651,   1, { 0, 0, 0 } },
        { sizeof(BetterINQ_SetInfo), 23, "ForestSet23", 2, 2, 1, 651,   1, { 0, 0, 0 } }
    };
    if (outCount) *outCount = 3U;
    if (outSets && cap > 0U) {
        const std::uint32_t n = (cap < 3U) ? cap : 3U;
        for (std::uint32_t i = 0U; i < n; ++i) outSets[i] = kSets[i];
    }
    return BETTERINQ_OK;
}
static std::int32_t __cdecl MockBiq53_ListFoods(BetterINQ_Session, BetterINQ_FoodInfo*, std::uint32_t, std::uint32_t* outCount) {
    if (outCount) *outCount = 0U;
    return BETTERINQ_OK;
}
static std::int32_t __cdecl MockBiq53_GetCmdStatus(BetterINQ_Session, std::uint64_t, BetterINQ_CommandStatus* outSt) {
    if (!outSt) return BETTERINQ_ERR_INVALID_ARG;
    outSt->structSize = sizeof(BetterINQ_CommandStatus);
    outSt->state      = BETTERINQ_CMD_COMPLETED;
    outSt->result     = BETTERINQ_OK;
    outSt->reserved   = 0U;
    return BETTERINQ_OK;
}
static std::int32_t __cdecl MockBiq53_RequestQueueSet(BetterINQ_Session, std::int32_t setId, std::uint64_t* outReqId) {
    ++g_mockBiq53.queueSetCalls;
    g_mockBiq53.lastQueueSetId   = setId;
    g_mockBiq53.status.activeSet = setId;
    if (outReqId) *outReqId = ++g_mockBiq53.nextReqId;
    return BETTERINQ_OK;
}
static std::int32_t __cdecl MockBiq53_RequestRestart(BetterINQ_Session, const BetterINQ_RestartParams* p, std::uint64_t* outReqId) {
    ++g_mockBiq53.restartCalls;
    g_mockBiq53.lastRestartQuest = p ? p->questId : -1;
    g_mockBiq53.lastRestartSet   = p ? p->setId   : -99;
    if (outReqId) *outReqId = ++g_mockBiq53.nextReqId;
    return BETTERINQ_OK;
}

bool Test_ReplayAuthoritativeTapeQuestId() {
    std::printf("[TEST 53] Authoritative tape quest_id on Play/FF/Verify/Rerun & BIQ set precedence (#175/#180)...\n");

    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 53: VirtualAlloc reserve failed");
    if (!fakeExe) return false;
    struct FreeExe53 {
        void* p;
        ~FreeExe53() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); }
    } freeExe53{ fakeExe };

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeExeSize;
    auto commitPage = [&](std::uintptr_t va, DWORD prot) -> bool {
        return ::VirtualAlloc(reinterpret_cast<void*>(va & ~0xFFFULL), 4096U, MEM_COMMIT, prot) != nullptr;
    };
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
        EXPECT(commitPage(site, PAGE_EXECUTE_READWRITE), "Test 53: commit hook %zu", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
            emitAbsJmp(site + sp.patchLen, reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15));
        } else {
            std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
        }
        ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 64U);
    }
    const std::uintptr_t rvas[] = {
        tas::addr::kRvaSMhMainPtr, tas::addr::kRvaSMhPadPtr, tas::addr::kRvaSPlayerPtr,
        tas::addr::kRvaSQuestPtr, tas::addr::kRvaSMhAreaPtr, tas::addr::kRvaIsCommandAllowedA
    };
    for (std::uintptr_t rva : rvas) {
        const DWORD prot = (rva == tas::addr::kRvaIsCommandAllowedA) ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE;
        EXPECT(commitPage(exeBase + rva, prot), "Test 53: commit singleton");
    }
    {
        auto* fn = reinterpret_cast<std::uint8_t*>(exeBase + tas::addr::kRvaIsCommandAllowedA);
        fn[0] = 0xB0U; fn[1] = 0x01U; fn[2] = 0xC3U;
        ::FlushInstructionCache(::GetCurrentProcess(), fn, 16U);
    }

    alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePlayer(0x16000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSMhArea(0x10000U, 0U);

    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto sMhAreaPtr = reinterpret_cast<std::uintptr_t>(fakeSMhArea.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr) = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)  = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr) = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)  = sQuestPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhAreaPtr) = sMhAreaPtr;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 15U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 15U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffUnitAliveFlags)           = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)               = 0x01U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
    *reinterpret_cast<std::uint8_t*>(sMhAreaPtr + mhw1523::kOffAreaIsVillage)          = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)           = tas::addr::kQuestStateHub;

    const std::string rootDir = "build\\test_tas_engine_tmp";
    const std::string tasDir  = rootDir + "\\tas";
    const std::string pQ651NoSet = tasDir + "\\t53_q651_noset.mtas";
    const std::string pQ651Set23 = tasDir + "\\t53_q651_set23.mtas";
    const std::string pQ0Legacy  = tasDir + "\\t53_q0_legacy.mtas";
    ::CreateDirectoryA(rootDir.c_str(), nullptr);
    ::CreateDirectoryA(tasDir.c_str(), nullptr);
    struct Cleanup53 {
        std::string a, b, c;
        ~Cleanup53() {
            ::DeleteFileA(a.c_str());
            ::DeleteFileA(b.c_str());
            ::DeleteFileA(c.c_str());
        }
    } cleanup53{ pQ651NoSet, pQ651Set23, pQ0Legacy };
    {
        tas::PagedFrameBuffer fb;
        tas::TasFrame f{};
        f.flags = tas::kTasFrameFlagHasPad0;
        EXPECT(fb.pushBack(f) && fb.pushBack(f), "Test 53: pushBack");
        std::vector<tas::TasTapeMarker> mks;
        std::string err;
        tas::TasTapeMeta m1{};
        m1.questId = 651U; m1.totalFrames = 2U; m1.f0Anchor = "ctrl"; m1.biqSetId = -1;
        EXPECT(tas::SaveTapeMtas(pQ651NoSet.c_str(), fb, m1, mks, &err), "Test 53: save t53_q651_noset");
        tas::TasTapeMeta m2 = m1;
        m2.biqSetId = 23; m2.biqSetName = "ForestSet23";
        EXPECT(tas::SaveTapeMtas(pQ651Set23.c_str(), fb, m2, mks, &err), "Test 53: save t53_q651_set23");
        tas::TasTapeMeta m3 = m1;
        m3.questId = 0U;
        EXPECT(tas::SaveTapeMtas(pQ0Legacy.c_str(), fb, m3, mks, &err), "Test 53: save t53_q0_legacy");
    }

    g_mockBiq53 = MockBiq53State{};
    g_mockBiq53.status.ready           = 1U;
    g_mockBiq53.status.enabled         = 1U;
    g_mockBiq53.status.characterLinked = 1U;
    g_mockBiq53.status.startupReady    = 1U;
    g_mockBiq53.status.stage           = 1U; // Hub
    g_mockBiq53.status.activeSet       = 1;  // User's prior Fatalis set #1 (Q66845)

    BetterINQ_ApiV1 biqApi{};
    biqApi.structSize       = sizeof(BetterINQ_ApiV1);
    biqApi.version          = BETTERINQ_API_VERSION_1;
    biqApi.GetStatus        = &MockBiq53_GetStatus;
    biqApi.ListSets         = &MockBiq53_ListSets;
    biqApi.ListFoods        = &MockBiq53_ListFoods;
    biqApi.GetCommandStatus = &MockBiq53_GetCmdStatus;
    biqApi.RequestQueueSet  = &MockBiq53_RequestQueueSet;
    biqApi.RequestRestart   = &MockBiq53_RequestRestart;

    {
        std::lock_guard<std::mutex> lk(g_t48Mx);
        g_t48Logs.clear();
        g_t48Chats.clear();
    }
    MhwRngHostApi host{};
    host.apiVersion      = kMhwRngApiVersion;
    host.structSize      = sizeof(MhwRngHostApi);
    host.exeBase         = exeBase;
    host.exeEnd          = exeEnd;
    host.GetSubPluginDir = &Fake_GetSubPluginDir;
    host.Log             = &CaptureLog48;
    host.ChatPrint       = &Fake_ChatPrint;
    host.ChatPrintf      = &Fake_ChatPrintf;
    host.ChatPrintAsync  = &Fake_ChatPrintAsync;
    host.ChatPrintfAsync = &CaptureChatPrintfAsync48;

    auto& eng = tas::TasEngine::Instance();
    eng.Shutdown();
    EXPECT(eng.Init(&host, 53U), "Test 53: Init failed");
    eng.AttachCustomBetterInqForTest(biqApi, 500ULL);
    eng.SetHubLoadoutSettleMsForTest(0ULL);
    const auto callMain = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaMainUpdateTiming);

    auto resetBiq = [&](std::int32_t activeSet = 1) {
        g_mockBiq53.status.stage     = 1U;
        g_mockBiq53.status.activeSet = activeSet;
        g_mockBiq53.restartCalls     = 0U;
        g_mockBiq53.lastRestartQuest = -1;
        g_mockBiq53.lastRestartSet   = -99;
        g_mockBiq53.queueSetCalls    = 0U;
        g_mockBiq53.lastQueueSetId   = -99;
    };
    auto tickUntilRestart = [&]() {
        for (int t = 0; t < 6 && g_mockBiq53.restartCalls == 0U; ++t) {
            callMain(mhMainPtr);
        }
    };
    auto stopAndClear = [&]() -> bool {
        EXPECT(eng.Stop(), "Test 53: Stop");
        callMain(mhMainPtr);
        return true;
    };

    // (1) StartPlay with stale caller Q66845 on a Q651 tape (set_id=23) -> MUST depart Q651 + apply #23!
    resetBiq(1);
    EXPECT(eng.StartPlay("t53_q651_set23", /*viaRestart=*/true, 66845U, tas::kBiqSetAuto), "Test 53(1): StartPlay");
    tickUntilRestart();
    EXPECT(g_mockBiq53.restartCalls == 1U && g_mockBiq53.lastRestartQuest == 651 &&
           g_mockBiq53.queueSetCalls == 1U && g_mockBiq53.lastQueueSetId == 23 &&
           g_mockBiq53.lastRestartSet == -1,
           "Test 53(1): expected Q651 + set #23 (got Q%d, qSet=%d, rSet=%d)",
           g_mockBiq53.lastRestartQuest, g_mockBiq53.lastQueueSetId, g_mockBiq53.lastRestartSet);
    {
        std::lock_guard<std::mutex> lk(g_t48Mx);
        bool sawOverride = false;
        for (const auto& s : g_t48Logs) {
            if (s.find("using tape quest_id Q651 (overriding mismatched caller Q66845)") != std::string::npos) {
                sawOverride = true;
                break;
            }
        }
        EXPECT(sawOverride, "Test 53(1): expected override warning log for caller Q66845 -> tape Q651");
    }
    stopAndClear();

    // (2) StartPlay with questId=0 on Q651 tape (set_id=-1) -> MUST depart Q651 and NOT apply wrong activeSet #1!
    resetBiq(1);
    EXPECT(eng.StartPlay("t53_q651_noset", /*viaRestart=*/true, 0U, tas::kBiqSetAuto), "Test 53(2): StartPlay q=0");
    tickUntilRestart();
    EXPECT(g_mockBiq53.restartCalls == 1U && g_mockBiq53.lastRestartQuest == 651 &&
           g_mockBiq53.queueSetCalls == 0U && g_mockBiq53.lastRestartSet == -1,
           "Test 53(2): expected Q651 with no queueSet (got Q%d, qCalls=%u)",
           g_mockBiq53.lastRestartQuest, g_mockBiq53.queueSetCalls);
    stopAndClear();

    // (3) Explicit caller biqSetId=16 still overrides tape's set_id=23 while tape's Q651 wins over caller Q66845
    resetBiq(1);
    EXPECT(eng.StartPlay("t53_q651_set23", /*viaRestart=*/true, 66845U, 16), "Test 53(3): StartPlay set=16");
    tickUntilRestart();
    EXPECT(g_mockBiq53.restartCalls == 1U && g_mockBiq53.lastRestartQuest == 651 &&
           g_mockBiq53.queueSetCalls == 1U && g_mockBiq53.lastQueueSetId == 16,
           "Test 53(3): expected Q651 + explicit set #16 (got Q%d, qSet=%d)",
           g_mockBiq53.lastRestartQuest, g_mockBiq53.lastQueueSetId);
    stopAndClear();

    // (4) StartFastForwardRestart with questId=0 and questId=66845 on Q651 tape -> BOTH depart Q651
    for (std::uint32_t reqQ : { 0U, 66845U }) {
        resetBiq(1);
        EXPECT(eng.StartFastForwardRestart("t53_q651_noset", false, 0U, nullptr, reqQ, tas::kBiqSetAuto),
               "Test 53(4): StartFastForwardRestart reqQ=%u", reqQ);
        tickUntilRestart();
        EXPECT(g_mockBiq53.restartCalls == 1U && g_mockBiq53.lastRestartQuest == 651,
               "Test 53(4): FF -r reqQ=%u expected Q651 (got Q%d)", reqQ, g_mockBiq53.lastRestartQuest);
        stopAndClear();
    }

    // (5) StartVerify10 with questId=66845 and questId=0 on Q651 tape -> BOTH depart Q651
    for (std::uint32_t reqQ : { 66845U, 0U }) {
        resetBiq(1);
        EXPECT(eng.StartVerify10("t53_q651_noset", reqQ, 2U, tas::VerifyFfMode::Off, tas::kBiqSetAuto),
               "Test 53(5): StartVerify10 reqQ=%u", reqQ);
        tickUntilRestart();
        EXPECT(g_mockBiq53.restartCalls == 1U && g_mockBiq53.lastRestartQuest == 651,
               "Test 53(5): Verify10 reqQ=%u expected Q651 (got Q%d)", reqQ, g_mockBiq53.lastRestartQuest);
        stopAndClear();
    }

    // (6) RerunTo with questId=66845 and questId=0 while Q651 tape is loaded -> BOTH depart Q651
    for (std::uint32_t reqQ : { 66845U, 0U }) {
        resetBiq(1);
        EXPECT(eng.RerunTo(1U, true, reqQ, tas::kBiqSetAuto), "Test 53(6): RerunTo reqQ=%u", reqQ);
        tickUntilRestart();
        EXPECT(g_mockBiq53.restartCalls == 1U && g_mockBiq53.lastRestartQuest == 651,
               "Test 53(6): RerunTo reqQ=%u expected Q651 (got Q%d)", reqQ, g_mockBiq53.lastRestartQuest);
        stopAndClear();
    }

    // (7) Legacy tape with quest_id=0: q=0 falls back to 66845; explicit q=651 honors 651
    resetBiq(1);
    EXPECT(eng.StartPlay("t53_q0_legacy", /*viaRestart=*/true, 0U, tas::kBiqSetSkip), "Test 53(7a): legacy q=0");
    tickUntilRestart();
    EXPECT(g_mockBiq53.restartCalls == 1U && g_mockBiq53.lastRestartQuest == 66845,
           "Test 53(7a): legacy q=0 must fall back to Fatalis 66845 (got Q%d)", g_mockBiq53.lastRestartQuest);
    stopAndClear();

    resetBiq(1);
    EXPECT(eng.StartPlay("t53_q0_legacy", /*viaRestart=*/true, 651U, tas::kBiqSetSkip), "Test 53(7b): legacy q=651");
    tickUntilRestart();
    EXPECT(g_mockBiq53.restartCalls == 1U && g_mockBiq53.lastRestartQuest == 651,
           "Test 53(7b): legacy q=651 must honor caller Q651 (got Q%d)", g_mockBiq53.lastRestartQuest);
    stopAndClear();

    // (8) Record & Pause ("Restart F0") MUST preserve explicit caller questId even when a Q651 tape is in memory
    resetBiq(1);
    EXPECT(eng.StartPlay("t53_q651_noset", /*viaRestart=*/false), "Test 53(8): load Q651 tape");
    callMain(mhMainPtr);
    stopAndClear();

    resetBiq(1);
    EXPECT(eng.RequestRestart(66845U, tas::PostRestartAction::Pause, tas::kBiqSetSkip), "Test 53(8a): RequestRestart Pause Q66845");
    tickUntilRestart();
    EXPECT(g_mockBiq53.restartCalls == 1U && g_mockBiq53.lastRestartQuest == 66845,
           "Test 53(8a): Restart(Pause) must honor caller Q66845 (got Q%d)", g_mockBiq53.lastRestartQuest);
    stopAndClear();

    resetBiq(1);
    EXPECT(eng.StartRecord("t53_rec_q45", /*viaRestart=*/true, 66845U, tas::kBiqSetSkip), "Test 53(8b): StartRecord Q66845");
    tickUntilRestart();
    EXPECT(g_mockBiq53.restartCalls == 1U && g_mockBiq53.lastRestartQuest == 66845,
           "Test 53(8b): StartRecord must honor caller Q66845 (got Q%d)", g_mockBiq53.lastRestartQuest);
    EXPECT(stopAndClear(), "Test 53(8b): stop");

    // (9) Live StudioIpcClient::LoadTape MUST synchronously publish fresh shm_.tapeName & tapeBiqSetId
    //     BEFORE returning RPC Ok, preventing stale SHM from clobbering Studio's tapeNameBuf_ (#184 #1).
    {
        std::atomic<bool> cliDone{ false };
        int cliFail = 0;
        std::string cliErr;
        const std::uint32_t selfPid = static_cast<std::uint32_t>(::GetCurrentProcessId());
        std::thread cliThread([&]() {
            studio::StudioIpcClient cli;
            if (!cli.Connect(selfPid)) {
                cliFail = 1; cliErr = cli.LastError();
                cliDone.store(true, std::memory_order_release);
                return;
            }
            std::string msg;
            tas::TasShmBody shm{};
            if (!cli.LoadTape("t53_q651_set23", &msg)) {
                cliFail = 2; cliErr = cli.LastError();
            } else if (!cli.PollShm(shm) ||
                       std::strcmp(shm.tapeName, "t53_q651_set23") != 0 ||
                       shm.tapeBiqSetId != 23) {
                cliFail = 3;
                cliErr  = std::string("stale SHM after LoadTape #1: tape='") + shm.tapeName +
                          "' setId=" + std::to_string(shm.tapeBiqSetId);
            } else if (!cli.LoadTape("t53_q651_noset", &msg)) {
                cliFail = 4; cliErr = cli.LastError();
            } else if (!cli.PollShm(shm) ||
                       std::strcmp(shm.tapeName, "t53_q651_noset") != 0 ||
                       shm.tapeBiqSetId != -1) {
                cliFail = 5;
                cliErr  = std::string("stale SHM after LoadTape #2: tape='") + shm.tapeName +
                          "' setId=" + std::to_string(shm.tapeBiqSetId);
            }
            cli.Disconnect();
            cliDone.store(true, std::memory_order_release);
        });
        const std::uint64_t tStart = ::GetTickCount64();
        while (!cliDone.load(std::memory_order_acquire) && (::GetTickCount64() - tStart) < 5000ULL) {
            callMain(mhMainPtr);
            ::Sleep(1U);
        }
        cliThread.join();
        EXPECT(cliDone.load(std::memory_order_acquire) && cliFail == 0,
               "Test 53(9): live IPC LoadTape synchronous SHM publish failed (step=%d, err=%s)",
               cliFail, cliErr.c_str());
    }

    eng.Shutdown();
    std::printf("[PASS] Authoritative tape quest_id resolution (Play/FF/Verify/Rerun), legacy fallback, BIQ precedence, Record/Pause preservation & sync LoadTape SHM publish verified!\n");
    return true;
}
