// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 30
// ============================================================================
#include "test_common.h"

// ============================================================================
//  Test 50: Ended-Quest Restart Guard (Issue 1A-1C) & Hub Item-Only Pouch Refill
//           + AutoRec ActiveSet Snapshot (Issue 2A-2C) (#126/#127)
// ============================================================================
struct MockBiq50State {
    BetterINQ_Status            status{};
    std::vector<std::string>    callLog;
    std::uint64_t               nextReqId         = 5000ULL;
    std::int32_t                applyLoadoutRet   = BETTERINQ_OK;
    std::int32_t                pouchRefillRet    = BETTERINQ_OK;
    BetterINQ_LoadoutParams     lastLoadout{};
    std::uint32_t               applyLoadoutCalls = 0U;
    std::uint32_t               pouchRefillCalls  = 0U;
    std::uint32_t               queueSetCalls     = 0U;
    std::uint32_t               restartCalls      = 0U;
    std::int32_t                lastRestartSet    = -99;
};
static MockBiq50State g_mockBiq50{};

static std::int32_t __cdecl MockBiq50_GetStatus(BetterINQ_Session, BetterINQ_Status* outStatus) {
    if (!outStatus) return BETTERINQ_ERR_INVALID_ARG;
    *outStatus = g_mockBiq50.status;
    outStatus->structSize = sizeof(BetterINQ_Status);
    outStatus->apiVersion = BETTERINQ_API_VERSION_1;
    return BETTERINQ_OK;
}

static std::int32_t __cdecl MockBiq50_ListSets(BetterINQ_Session, BetterINQ_SetInfo* outSets,
                                               std::uint32_t cap, std::uint32_t* outCount) {
    if (!outCount) return BETTERINQ_ERR_INVALID_ARG;
    *outCount = 1U;
    if (outSets && cap >= 1U) {
        outSets[0]            = BetterINQ_SetInfo{};
        outSets[0].structSize = sizeof(BetterINQ_SetInfo);
        outSets[0].id         = 23;
        std::snprintf(outSets[0].nameUtf8, sizeof(outSets[0].nameUtf8), "%s", "Set21_GS");
        outSets[0].equip      = 2;
        outSets[0].itemStore  = 2;
        outSets[0].food       = 1;
        outSets[0].quest      = 651;
        outSets[0].linkRadial = 1U;
    }
    return BETTERINQ_OK;
}

static std::int32_t __cdecl MockBiq50_ListFoods(BetterINQ_Session, BetterINQ_FoodInfo* outFoods,
                                                std::uint32_t cap, std::uint32_t* outCount) {
    if (!outCount) return BETTERINQ_ERR_INVALID_ARG;
    *outCount = 1U;
    if (outFoods && cap >= 1U) {
        outFoods[0]            = BetterINQ_FoodInfo{};
        outFoods[0].structSize = sizeof(BetterINQ_FoodInfo);
        outFoods[0].id         = 1;
        std::snprintf(outFoods[0].nameUtf8, sizeof(outFoods[0].nameUtf8), "%s", "AtkL");
    }
    return BETTERINQ_OK;
}

static std::int32_t __cdecl MockBiq50_GetCommandStatus(BetterINQ_Session, std::uint64_t, BetterINQ_CommandStatus* outSt) {
    if (!outSt) return BETTERINQ_ERR_INVALID_ARG;
    outSt->structSize = sizeof(BetterINQ_CommandStatus);
    outSt->state      = BETTERINQ_CMD_COMPLETED;
    outSt->result     = BETTERINQ_OK;
    return BETTERINQ_OK;
}

static std::int32_t __cdecl MockBiq50_RequestQueueSet(BetterINQ_Session, std::int32_t setId, std::uint64_t* outReqId) {
    ++g_mockBiq50.queueSetCalls;
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "QueueSet:%d", setId);
    g_mockBiq50.callLog.emplace_back(buf);
    g_mockBiq50.status.activeSet = setId;
    if (outReqId) *outReqId = ++g_mockBiq50.nextReqId;
    return BETTERINQ_OK;
}

static std::int32_t __cdecl MockBiq50_RequestApplyLoadout(BetterINQ_Session, const BetterINQ_LoadoutParams* p,
                                                          std::uint64_t* outReqId) {
    ++g_mockBiq50.applyLoadoutCalls;
    if (p) g_mockBiq50.lastLoadout = *p;
    char buf[96]{};
    std::snprintf(buf, sizeof(buf), "ApplyLoadout:eq=%d,item=%d,food=%d,flags=0x%X",
                  p ? p->equip : -1, p ? p->item : -1, p ? p->food : -1, p ? p->flags : 0U);
    g_mockBiq50.callLog.emplace_back(buf);
    if (g_mockBiq50.applyLoadoutRet != BETTERINQ_OK) return g_mockBiq50.applyLoadoutRet;
    if (outReqId) *outReqId = ++g_mockBiq50.nextReqId;
    return BETTERINQ_OK;
}

static std::int32_t __cdecl MockBiq50_RequestPouchRefill(BetterINQ_Session, std::uint64_t* outReqId) {
    ++g_mockBiq50.pouchRefillCalls;
    g_mockBiq50.callLog.emplace_back("PouchRefill");
    if (g_mockBiq50.pouchRefillRet != BETTERINQ_OK) return g_mockBiq50.pouchRefillRet;
    if (outReqId) *outReqId = ++g_mockBiq50.nextReqId;
    return BETTERINQ_OK;
}

static std::int32_t __cdecl MockBiq50_RequestRestart(BetterINQ_Session, const BetterINQ_RestartParams* p,
                                                     std::uint64_t* outReqId) {
    ++g_mockBiq50.restartCalls;
    g_mockBiq50.lastRestartSet = (p && (p->flags & BETTERINQ_RESTART_OVERRIDE_SET)) ? p->setId : -2;
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "Restart:set=%d", g_mockBiq50.lastRestartSet);
    g_mockBiq50.callLog.emplace_back(buf);
    if (outReqId) *outReqId = ++g_mockBiq50.nextReqId;
    return BETTERINQ_OK;
}

bool Test_EndedQuestRestartGuardAndHubItemPouchRefill() {
    std::printf("[TEST 50] Ended-quest restart guard (1A-1C) & Hub item-only pouch refill + AutoRec ActiveSet snapshot (2A-2C)...\n");

    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 50: VirtualAlloc reserve failed");
    if (!fakeExe) return false;
    struct FreeExe50 {
        void* p;
        ~FreeExe50() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); }
    } freeExe50{ fakeExe };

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
        EXPECT(commitPage(site, PAGE_EXECUTE_READWRITE), "Test 50: commit hook %zu", i);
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
        EXPECT(commitPage(exeBase + rva, prot), "Test 50: commit singleton");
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
    alignas(16) std::vector<std::uint8_t> fakePlayer2(0x16000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSMhArea(0x10000U, 0U);

    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto plPtr2     = reinterpret_cast<std::uintptr_t>(fakePlayer2.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto sMhAreaPtr = reinterpret_cast<std::uintptr_t>(fakeSMhArea.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr) = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)  = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr) = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)  = sQuestPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhAreaPtr) = sMhAreaPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 15U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 15U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;
    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffUnitAliveFlags)           = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)               = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag)     = 0U;
    *reinterpret_cast<std::uint32_t*>(plPtr2 + tas::addr::kOffUnitAliveFlags)          = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr2 + tas::addr::kOffPlMainFlags)              = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr2 + tas::addr::kOffPlCommandRestrictFlag)    = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)       = plPtr;

    auto setIsVillage = [&](bool v) {
        *reinterpret_cast<std::uint8_t*>(sMhAreaPtr + mhw1523::kOffAreaIsVillage) = v ? 1U : 0U;
    };
    auto setQuestOutcome = [&](std::uint32_t state, std::uint32_t qid, std::uint32_t status, std::uint32_t endRes) {
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)     = state;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestId)        = qid;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestCategory)  = status;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestEndResult) = endRes;
    };

    const std::string rootDir    = "build\\test_tas_engine_tmp";
    const std::string tasDir     = rootDir + "\\tas";
    const std::string autoDir    = tasDir + "\\auto";
    const std::string tapeNoSet  = tasDir + "\\t50_noset.mtas";
    const std::string tapeSet23  = tasDir + "\\t50_set23.mtas";
    ::CreateDirectoryA(rootDir.c_str(), nullptr);
    ::CreateDirectoryA(tasDir.c_str(), nullptr);
    ::CreateDirectoryA(autoDir.c_str(), nullptr);
    DeleteAllFilesInDir47(autoDir);
    ::DeleteFileA((tasDir + "\\mhw_tas.ini").c_str());
    ::DeleteFileA(tapeNoSet.c_str());
    ::DeleteFileA(tapeSet23.c_str());

    struct Cleanup50 {
        std::string autoDir, tasDir, p1, p2;
        ~Cleanup50() {
            DeleteAllFilesInDir47(autoDir);
            ::DeleteFileA((tasDir + "\\mhw_tas.ini").c_str());
            ::DeleteFileA(p1.c_str());
            ::DeleteFileA(p2.c_str());
        }
    } cl50{ autoDir, tasDir, tapeNoSet, tapeSet23 };

    {
        tas::PagedFrameBuffer fb;
        tas::TasFrame f{}; f.flags = tas::kTasFrameFlagHasPad0; f.pad[0].on = tas::kPadBitA;
        EXPECT(fb.pushBack(f) && fb.pushBack(f), "Test 50: pushBack");
        std::vector<tas::TasTapeMarker> mks; std::string err;
        tas::TasTapeMeta mNo{}; mNo.questId = 651U; mNo.totalFrames = 2U; mNo.f0Anchor = "ctrl"; mNo.biqSetId = -1;
        EXPECT(tas::SaveTapeMtas(tapeNoSet.c_str(), fb, mNo, mks, &err), "Test 50: save t50_noset");
        tas::TasTapeMeta m23{}; m23.questId = 651U; m23.totalFrames = 2U; m23.f0Anchor = "ctrl";
        m23.biqSetId = 23; m23.biqSetName = "Set21_GS"; m23.biqEquip = 2; m23.biqItemStore = 2; m23.biqFoodId = 1;
        EXPECT(tas::SaveTapeMtas(tapeSet23.c_str(), fb, m23, mks, &err), "Test 50: save t50_set23");
    }

    g_mockBiq50 = MockBiq50State{};
    g_mockBiq50.status.ready           = 1U;
    g_mockBiq50.status.enabled         = 1U;
    g_mockBiq50.status.characterLinked = 1U;
    g_mockBiq50.status.startupReady    = 1U;
    g_mockBiq50.status.stage           = 1U;
    g_mockBiq50.status.activeSet       = 23;
    g_mockBiq50.status.questId         = 651;
    g_mockBiq50.status.food            = 1;

    BetterINQ_ApiV1 biqApi{};
    biqApi.structSize          = sizeof(BetterINQ_ApiV1);
    biqApi.version             = BETTERINQ_API_VERSION_1;
    biqApi.Release             = &MockBiq_Release;
    biqApi.GetStatus           = &MockBiq50_GetStatus;
    biqApi.ListSets            = &MockBiq50_ListSets;
    biqApi.ListFoods           = &MockBiq50_ListFoods;
    biqApi.GetCommandStatus    = &MockBiq50_GetCommandStatus;
    biqApi.RequestQueueSet     = &MockBiq50_RequestQueueSet;
    biqApi.RequestApplyLoadout = &MockBiq50_RequestApplyLoadout;
    biqApi.RequestPouchRefill  = &MockBiq50_RequestPouchRefill;
    biqApi.RequestRestart      = &MockBiq50_RequestRestart;

    g_mockAr46 = MockAutoReseed46{};
    g_mockAr46.liveSeed = 0x123456789ABCDEF0ULL;
    g_fakeRngMode       = kMhwRngModeObserveOnly;
    {
        std::lock_guard<std::mutex> lk(g_t48Mx);
        g_t48Logs.clear();
        g_t48Chats.clear();
    }

    MhwRngHostApi host{};
    host.apiVersion                 = kMhwRngApiVersion;
    host.structSize                 = sizeof(MhwRngHostApi);
    host.exeBase                    = exeBase;
    host.exeEnd                     = exeEnd;
    host.GetSubPluginDir            = &Fake_GetSubPluginDir;
    host.Log                        = &CaptureLog48;
    host.ChatPrint                  = &Fake_ChatPrint;
    host.ChatPrintf                 = &Fake_ChatPrintf;
    host.ChatPrintAsync             = &Fake_ChatPrintAsync;
    host.ChatPrintfAsync            = &CaptureChatPrintfAsync48;
    host.SetEngineMode              = &Fake_SetEngineMode;
    host.GetEngineMode              = &Fake_GetEngineMode;
    host.SetMasterSeed              = &Fake46_SetMasterSeed;
    host.GetMasterSeed              = &Fake46_GetMasterSeed;
    host.ResetEpoch                 = &Fake45_ResetEpoch;
    host.ExecuteCommand             = &Fake_ExecuteCommand;
    host.GenerateRandomSeed         = &Fake46_GenerateRandomSeed;
    host.SetAutoReseedOnQuest       = &Fake46_SetAutoReseedOnQuest;
    host.IsAutoReseedOnQuestEnabled = &Fake46_IsAutoReseedOnQuestEnabled;
    host.SetAutoReseedSuppressed    = &Fake46_SetAutoReseedSuppressed;
    host.IsAutoReseedSuppressed     = &Fake46_IsAutoReseedSuppressed;

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmd  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto vecContains50 = [](const std::vector<std::string>& v, const char* needle) -> bool {
        std::lock_guard<std::mutex> lk(g_t48Mx);
        for (const auto& s : v) {
            if (s.find(needle) != std::string::npos) return true;
        }
        return false;
    };
    auto resetBiqCounts = [&]() {
        g_mockBiq50.callLog.clear();
        g_mockBiq50.applyLoadoutCalls = 0U;
        g_mockBiq50.pouchRefillCalls  = 0U;
        g_mockBiq50.queueSetCalls     = 0U;
        g_mockBiq50.restartCalls      = 0U;
        g_mockBiq50.lastRestartSet    = -99;
        g_mockBiq50.lastLoadout       = BetterINQ_LoadoutParams{};
    };

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&host, 50U), "Test 50: Init failed");
    eng.AttachCustomBetterInqForTest(biqApi, 500ULL);
    eng.SetHubLoadoutSettleMsForTest(0ULL);

    // --- Part A (Issue 1A-1C): Ended-quest rejection without unfreezing or calling BetterINQ ---
    // A1: Pause on Clear countdown (qState=4), transition (qState=5), and Reward screen (qState=7):
    //     `Play -r`, `Rec -r`, and `Verify10` MUST all be rejected cleanly while keeping PAUSED & pNext=1!
    setIsVillage(false);
    setQuestOutcome(tas::addr::kQuestStateEndCountdown, 651U,
                    tas::addr::kQuestStatusClear, tas::addr::kQuestEndResultClear);
    g_mockBiq50.status.stage = 4U;
    EXPECT(eng.Pause(), "Test 50(A1): Pause failed");
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused &&
           *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPauseNextFrame) == 1U,
           "Test 50(A1): Expected Paused with sMain pauseNext=1");

    resetBiqCounts();
    const std::uint32_t endedStates[] = { 4U, 5U, 7U };
    for (std::uint32_t stVal : endedStates) {
        setQuestOutcome(stVal, 651U, tas::addr::kQuestStatusClear, tas::addr::kQuestEndResultClear);
        g_mockBiq50.status.stage = (stVal == 4U) ? 4U : 5U;
        EXPECT(eng.StartPlay("t50_noset", /*viaRestart=*/true, 651U), "Test 50(A1): StartPlay -r enqueue");
        callMain(mhMainPtr);
        EXPECT(eng.StartRecord("t50_rec_ended", /*viaRestart=*/true, 651U), "Test 50(A1): StartRecord -r enqueue");
        callMain(mhMainPtr);
        EXPECT(eng.StartVerify10("t50_noset", 651U, 2U, tas::VerifyFfMode::Off), "Test 50(A1): Verify10 enqueue");
        callMain(mhMainPtr);
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused &&
               *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPauseNextFrame) == 1U &&
               g_mockBiq50.restartCalls == 0U && g_mockBiq50.applyLoadoutCalls == 0U && g_mockBiq50.queueSetCalls == 0U,
               "Test 50(A1 qState=%u): Ended quest MUST reject Play/Rec/Verify without unfreezing or calling BetterINQ! (mode=%u pNext=%u rst=%u)",
               stVal, static_cast<unsigned>(eng.GetStatusSnapshot().mode),
               static_cast<unsigned>(*reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPauseNextFrame)),
               g_mockBiq50.restartCalls);
    }
    EXPECT(vecContains50(g_t48Logs, "Restart(PLAY) rejected: quest clear/reward screen active") &&
           vecContains50(g_t48Logs, "Verify10 rejected: quest clear/reward screen active"),
           "Test 50(A1): Missing ended-quest rejection logs!");
    EXPECT(eng.Stop(), "Test 50(A1): Stop");
    callMain(mhMainPtr);

    // A2: Expedition / Guiding Lands (`qState = 13 / 0x0D`) MUST NOT be treated as questEnded!
    resetBiqCounts();
    setQuestOutcome(13U, 0U, 0U, 0U);
    g_mockBiq50.status.stage = 13U;
    EXPECT(eng.StartPlay("t50_noset", /*viaRestart=*/true, 651U), "Test 50(A2): StartPlay -r from Expedition");
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && g_mockBiq50.restartCalls == 1U,
           "Test 50(A2): Expedition qState=13 was falsely rejected as questEnded! (mode=%u rst=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), g_mockBiq50.restartCalls);
    EXPECT(eng.Stop(), "Test 50(A2): Stop");
    callMain(mhMainPtr);

    // A3: IssueRequest aborts cleanly (`ABORTED_QUEST_ENDED`) if quest ends while waiting for BetterINQ readiness!
    resetBiqCounts();
    setQuestOutcome(tas::addr::kQuestStateActive, 651U, tas::addr::kQuestStatusActive, 0U);
    g_mockBiq50.status.stage   = 2U;
    g_mockBiq50.status.loading = 1U; // holds IssueRequest waiting for readiness
    EXPECT(eng.StartPlay("t50_noset", /*viaRestart=*/true, 651U), "Test 50(A3): StartPlay -r");
    callMain(mhMainPtr); // enters IssueRequest, waits on loading=1
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && g_mockBiq50.restartCalls == 0U,
           "Test 50(A3): Expected IssueRequest wait");
    g_mockBiq50.status.loading = 0U;
    g_mockBiq50.status.stage   = 4U;
    setQuestOutcome(tas::addr::kQuestStateEndCountdown, 651U,
                    tas::addr::kQuestStatusClear, tas::addr::kQuestEndResultClear);
    callMain(mhMainPtr); // IssueRequest sees questEnded -> ABORTED_QUEST_ENDED -> IDLE (0 RequestRestart calls!)
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle && g_mockBiq50.restartCalls == 0U &&
           vecContains50(g_t48Logs, "IssueRequest aborted: quest clear/reward screen active"),
           "Test 50(A3): IssueRequest must abort to IDLE without calling RequestRestart! (mode=%u rst=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), g_mockBiq50.restartCalls);

    // A4: WaitingControl aborts cleanly for `PostRestartAction::Play` if quest ends without seeing loading!
    resetBiqCounts();
    setQuestOutcome(tas::addr::kQuestStateActive, 651U, tas::addr::kQuestStatusActive, 0U);
    g_mockBiq50.status.stage = 2U;
    EXPECT(eng.StartPlay("t50_noset", /*viaRestart=*/true, 651U), "Test 50(A4): StartPlay -r");
    callMain(mhMainPtr); // IssueRequest -> WaitingLeave
    setQuestOutcome(tas::addr::kQuestStateEndCountdown, 651U,
                    tas::addr::kQuestStatusClear, tas::addr::kQuestEndResultClear);
    g_mockBiq50.status.stage = 4U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr2;
    callMain(mhMainPtr); // WaitingLeave -> WaitingControl (ptrDiff, !sawLoadingAfterLeave)
    callMain(mhMainPtr); // WaitingControl -> ABORTED_QUEST_ENDED -> IDLE!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 15U &&
           vecContains50(g_t48Logs, "WaitingControl aborted: quest already ended (post=PLAY"),
           "Test 50(A4): WaitingControl Play ended-quest failsafe did not abort! (mode=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;

    // --- Part B (Issue 2A-2B): AutoRec ActiveSet snapshot & Hub item-only pouch refill ---
    // B1 (2A): AutoRec Hub depart -> F0 -> Stop -> verify saved `tas/auto/Q651_*` stamps activeSet #23!
    setIsVillage(true);
    setQuestOutcome(tas::addr::kQuestStateHub, 0U, 0U, 0U);
    g_mockBiq50.status.stage        = 1U;
    g_mockBiq50.status.restartStage = 0;
    g_mockBiq50.status.activeSet    = 23;
    EXPECT(eng.SetAutoRec(true), "Test 50(B1): SetAutoRec(true)");
    callMain(mhMainPtr);
    g_mockBiq50.status.restartStage = 1;
    callMain(mhMainPtr); // BiqHubDepart -> WaitingLeave
    g_mockBiq50.status.loading      = 1U;
    g_mockBiq50.status.stage        = 2U;
    setIsVillage(false);
    callMain(mhMainPtr); // WaitingControl
    g_mockBiq50.status.loading      = 0U;
    g_mockBiq50.status.restartStage = 0;
    setQuestOutcome(tas::addr::kQuestStateActive, 651U, tas::addr::kQuestStatusActive, 0U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // F0 -> AutoRec Recording + SnapshotBetterInqIntoTapeMetaOnMainThread(kBiqSetAuto)!
    callMain(mhMainPtr); // F1
    callMain(mhMainPtr); // F2
    EXPECT(eng.Stop(), "Test 50(B1): Stop saves AutoRec tape");
    callMain(mhMainPtr);
    EXPECT(eng.SetAutoRec(false), "Test 50(B1): disable AutoRec");
    callMain(mhMainPtr);
    {
        const auto autoFiles = ListMtasInDir47(autoDir);
        EXPECT(!autoFiles.empty(), "Test 50(B1): AutoRec did not save a tape to tas/auto/");
        if (!autoFiles.empty()) {
            tas::TasTapeMeta autoMeta{};
            std::vector<tas::TasTapeMarker> autoMks;
            const std::string autoPath = autoDir + "\\" + autoFiles[0];
            EXPECT(tas::LoadTapeMtasHeaderOnly(autoPath.c_str(), autoMeta, autoMks) &&
                   autoMeta.biqSetId == 23 &&
                   autoMeta.biqSetName == "Set21_GS" &&
                   autoMeta.biqEquip == 2 &&
                   autoMeta.biqItemStore == 2 &&
                   autoMeta.biqFoodId == 1 &&
                   autoMeta.biqFoodName == "AtkL",
                   "Test 50(B1): AutoRec tape did not capture active BetterINQ set #23! (id=%d name='%s' eq=%d item=%d food=%d '%s')",
                   autoMeta.biqSetId, autoMeta.biqSetName.c_str(), autoMeta.biqEquip,
                   autoMeta.biqItemStore, autoMeta.biqFoodId, autoMeta.biqFoodName.c_str());
        }
    }

    // B2 (2B): Hub `Play -r` with legacy/AutoRec `set_id = -1` tape -> MUST run item-only refill
    //          `RequestApplyLoadout(equip=0, item=2, food=1, flags=0xE)` and settle BEFORE `RequestRestart(setId=-1)`!
    resetBiqCounts();
    setIsVillage(true);
    setQuestOutcome(tas::addr::kQuestStateHub, 0U, 0U, 0U);
    g_mockBiq50.status.stage     = 1U;
    g_mockBiq50.status.activeSet = 23;
    const std::int32_t prevAppliedBeforeB2 = eng.GetLastAppliedBiqSetIdForTest();
    EXPECT(eng.StartPlay("t50_noset", /*viaRestart=*/true, 651U, tas::kBiqSetAuto), "Test 50(B2): StartPlay -r");
    callMain(mhMainPtr); // IssueRequest -> HubApplyLoadout (item-only refill!)
    callMain(mhMainPtr); // HubApplyLoadout -> RequestApplyLoadout(equip=0, item=2, food=1) -> WaitingHubLoadout
    callMain(mhMainPtr); // WaitingHubLoadout -> settle(0ms) -> IssueRequest (prepared=true)
    callMain(mhMainPtr); // IssueRequest -> RequestRestart(Q651, setId=-1) -> WaitingLeave
    EXPECT(g_mockBiq50.applyLoadoutCalls == 1U &&
           g_mockBiq50.queueSetCalls == 0U &&
           g_mockBiq50.restartCalls == 1U &&
           g_mockBiq50.lastLoadout.equip == 0 &&
           g_mockBiq50.lastLoadout.item == 2 &&
           g_mockBiq50.lastLoadout.food == 1 &&
           g_mockBiq50.lastLoadout.flags == (BETTERINQ_LOADOUT_ITEM_IS_STORE | BETTERINQ_LOADOUT_SET_LINK_RADIAL | BETTERINQ_LOADOUT_LINK_RADIAL) &&
           g_mockBiq50.callLog.size() == 2U &&
           g_mockBiq50.callLog[0] == "ApplyLoadout:eq=0,item=2,food=1,flags=0xE" &&
           g_mockBiq50.callLog[1] == "Restart:set=-1" &&
           eng.GetLastAppliedBiqSetIdForTest() == prevAppliedBeforeB2,
           "Test 50(B2): Hub Play -r with set_id=-1 did not run item-only refill before Restart(-1)! (app=%u qset=%u rst=%u log0='%s' log1='%s')",
           g_mockBiq50.applyLoadoutCalls, g_mockBiq50.queueSetCalls, g_mockBiq50.restartCalls,
           g_mockBiq50.callLog.size() > 0U ? g_mockBiq50.callLog[0].c_str() : "",
           g_mockBiq50.callLog.size() > 1U ? g_mockBiq50.callLog[1].c_str() : "");
    EXPECT(eng.Stop(), "Test 50(B2): Stop");
    callMain(mhMainPtr);

    // B3 (2B): Hub `Play -r` with `set_id == st.activeSet (23)` -> MUST run `RequestQueueSet(23)`
    //          (refilling item pouch + food + equip in Hub) and settle BEFORE `RequestRestart(setId=-1)`!
    resetBiqCounts();
    EXPECT(eng.StartPlay("t50_set23", /*viaRestart=*/true, 651U, tas::kBiqSetAuto), "Test 50(B3): StartPlay -r set23");
    callMain(mhMainPtr); // IssueRequest -> HubApplyLoadout
    callMain(mhMainPtr); // HubApplyLoadout -> RequestQueueSet(23) -> WaitingHubLoadout
    callMain(mhMainPtr); // WaitingHubLoadout -> settle -> IssueRequest
    callMain(mhMainPtr); // IssueRequest -> RequestRestart(setId=-1)
    EXPECT(g_mockBiq50.queueSetCalls == 1U && g_mockBiq50.restartCalls == 1U &&
           g_mockBiq50.callLog.size() == 2U &&
           g_mockBiq50.callLog[0] == "QueueSet:23" &&
           g_mockBiq50.callLog[1] == "Restart:set=-1",
           "Test 50(B3): Hub Play -r with set_id==activeSet(23) did not run QueueSet(23) before Restart(-1)!");
    EXPECT(eng.Stop(), "Test 50(B3): Stop");
    callMain(mhMainPtr);

    // B4 (2B): Fallback to `RequestPouchRefill` when `ListSets` is unavailable in Hub!
    BetterINQ_ApiV1 biqNoList = biqApi;
    biqNoList.ListSets = nullptr;
    eng.AttachCustomBetterInqForTest(biqNoList, 501ULL);
    resetBiqCounts();
    EXPECT(eng.StartPlay("t50_noset", /*viaRestart=*/true, 651U, tas::kBiqSetAuto), "Test 50(B4): StartPlay -r");
    callMain(mhMainPtr); // IssueRequest -> HubApplyLoadout (PouchRefill fallback)
    callMain(mhMainPtr); // HubApplyLoadout -> RequestPouchRefill -> WaitingHubLoadout
    callMain(mhMainPtr); // WaitingHubLoadout -> settle -> IssueRequest
    callMain(mhMainPtr); // IssueRequest -> RequestRestart(setId=-1)
    EXPECT(g_mockBiq50.pouchRefillCalls == 1U && g_mockBiq50.restartCalls == 1U &&
           g_mockBiq50.callLog.size() == 2U &&
           g_mockBiq50.callLog[0] == "PouchRefill" &&
           g_mockBiq50.callLog[1] == "Restart:set=-1",
           "Test 50(B4): Hub PouchRefill fallback sequence mismatch!");
    EXPECT(eng.Stop(), "Test 50(B4): Stop");
    callMain(mhMainPtr);

    // B5 (2B): Non-fatal graceful fallback when `RequestApplyLoadout` fails (`ERR_NOT_FOUND`) -> still departs!
    eng.AttachCustomBetterInqForTest(biqApi, 502ULL);
    resetBiqCounts();
    g_mockBiq50.applyLoadoutRet = BETTERINQ_ERR_NOT_FOUND;
    EXPECT(eng.StartPlay("t50_noset", /*viaRestart=*/true, 651U, tas::kBiqSetAuto), "Test 50(B5): StartPlay -r");
    callMain(mhMainPtr); // IssueRequest -> HubApplyLoadout
    callMain(mhMainPtr); // HubApplyLoadout -> ApplyLoadout returns ERR_NOT_FOUND -> non-fatal -> IssueRequest!
    callMain(mhMainPtr); // IssueRequest -> RequestRestart(setId=-1)!
    EXPECT(g_mockBiq50.applyLoadoutCalls == 1U && g_mockBiq50.restartCalls == 1U &&
           eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 50(B5): Failed Hub item refill must fall back gracefully to RequestRestart(-1)!");
    g_mockBiq50.applyLoadoutRet = BETTERINQ_OK;
    EXPECT(eng.Stop(), "Test 50(B5): Stop");
    callMain(mhMainPtr);

    // B6 (In-Quest safety guard): In Quest (`stage == 2`), Play -r NEVER calls RequestApplyLoadout / RequestQueueSet!
    resetBiqCounts();
    setIsVillage(false);
    setQuestOutcome(tas::addr::kQuestStateActive, 651U, tas::addr::kQuestStatusActive, 0U);
    g_mockBiq50.status.stage     = 2U;
    g_mockBiq50.status.activeSet = 23;
    EXPECT(eng.StartPlay("t50_noset", /*viaRestart=*/true, 651U, tas::kBiqSetAuto), "Test 50(B6): In-quest Play -r");
    callMain(mhMainPtr); // IssueRequest -> direct RequestRestart(setId=-1)!
    EXPECT(g_mockBiq50.applyLoadoutCalls == 0U && g_mockBiq50.pouchRefillCalls == 0U &&
           g_mockBiq50.queueSetCalls == 0U && g_mockBiq50.restartCalls == 1U &&
           g_mockBiq50.lastRestartSet == -1,
           "Test 50(B6): In-quest Play -r must go straight to RequestRestart(setId=-1) without in-quest equip/refill!");
    EXPECT(eng.Stop(), "Test 50(B6): Stop");
    callMain(mhMainPtr);

    eng.Shutdown();
    std::printf("[PASS] Ended-quest restart guard (1A-1C), Expedition qState=13 safety, AutoRec ActiveSet snapshot & Hub item-only pouch refill (2A-2C) verified!\n");
    return true;
}
