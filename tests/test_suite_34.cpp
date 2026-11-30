// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 34
// ============================================================================
#include "test_common.h"

// ============================================================================
//  Test 54: BetterINQ v0.7.4.2 PatchSessionConfig Workaround (#194) &
//           Bind-to-Tape Unsaved-Edits Flag Split (#193)
// ============================================================================
struct MockBiq54State {
    BetterINQ_Status status{};
    std::int32_t     gQuestId          = 66845; // BetterINQ.dll 0x18019a358
    std::int32_t     gFood             = 1;     // BetterINQ.dll 0x18019a35c
    std::uint8_t     gReset            = 0U;    // BetterINQ.dll 0x18019a354
    std::uint8_t     gAcceptOnly       = 0U;    // BetterINQ.dll 0x18019a355
    std::int32_t     prevCfgFood       = 1;
    std::uint64_t    nextReqId         = 700ULL;
    std::uint32_t    patchCalls        = 0U;
    std::uint32_t    restartCalls      = 0U;
    std::uint32_t    queueSetCalls     = 0U;
    std::uint32_t    applyLoadoutCalls = 0U;
    std::uint32_t    resetOnlyCalls    = 0U;
    std::int32_t     failNextPatchErr  = BETTERINQ_OK;
    std::int32_t     launchedQuestId   = -1;
    std::int32_t     launchedFood      = -1;
    std::uint8_t     launchedReset     = 255U;
    std::uint8_t     launchedAccept    = 255U;
    std::int32_t     lastPatchMask     = 0;
    std::int32_t     lastPatchActive   = -99;
    std::int32_t     lastPatchQuest    = -99;
    std::int32_t     lastPatchFood     = -99;
    std::vector<std::string> fifoLog;
};
static MockBiq54State g_mockBiq54;

static const BetterINQ_SetInfo kMockBiq54Sets[] = {
    { sizeof(BetterINQ_SetInfo), 1,  "FatalisSet1",  2, 2, 1, 66845, 1, { 0, 0, 0 } },
    { sizeof(BetterINQ_SetInfo), 8,  "CustomMeal8",  3, 20, 4, 66845, 1, { 0, 0, 0 } },
    { sizeof(BetterINQ_SetInfo), 9,  "DelFoodSet9",  5, 2, 10, 66845, 1, { 0, 0, 0 } },
    { sizeof(BetterINQ_SetInfo), 23, "ForestSet23",  2, 2, 1, 651,   1, { 0, 0, 0 } }
};
static const BetterINQ_FoodInfo kMockBiq54Foods[] = {
    { sizeof(BetterINQ_FoodInfo), 1,  "Meal1",   5, 2, 3, 0, 0, { 32, 39, 43 }, 0U, { 0, 0, 0 } },
    { sizeof(BetterINQ_FoodInfo), 4,  "Meal4",   5, 2, 3, 0, 0, { 44, 39, 20 }, 0U, { 0, 0, 0 } },
    { sizeof(BetterINQ_FoodInfo), 10, "Deleted", 0, 0, 0, 0, 0, { -1, -1, -1 }, 1U, { 0, 0, 0 } }
};

// Faithful simulation of `inq::ApplyConfig @ 0x18000e390` in BetterINQ.dll v0.7.4.2
static void MockBiq54_ApplyConfig() {
    g_mockBiq54.gReset      = g_mockBiq54.status.reset;
    g_mockBiq54.gAcceptOnly = g_mockBiq54.status.acceptOnly;
    g_mockBiq54.gQuestId    = g_mockBiq54.status.questId;
    const bool inQuest = (g_mockBiq54.status.stage == 2U);
    if (inQuest || g_mockBiq54.status.food != g_mockBiq54.prevCfgFood) {
        g_mockBiq54.gFood = g_mockBiq54.status.food;
    }
    g_mockBiq54.prevCfgFood = g_mockBiq54.status.food;
    for (const auto& s : kMockBiq54Sets) {
        if (s.id == g_mockBiq54.status.activeSet) {
            if (inQuest && s.food > 0) {
                g_mockBiq54.gFood = s.food;
            }
            if (s.quest >= 101 && s.quest <= 67809) {
                // Exact 0x18000e4da behavior: activeSet.Quest unconditionally overwrites g.questId!
                g_mockBiq54.gQuestId = s.quest;
            }
            break;
        }
    }
}

static std::int32_t __cdecl MockBiq54_GetStatus(BetterINQ_Session, BetterINQ_Status* outSt) {
    if (!outSt) return BETTERINQ_ERR_INVALID_ARG;
    *outSt = g_mockBiq54.status;
    outSt->structSize = sizeof(BetterINQ_Status);
    outSt->apiVersion = BETTERINQ_API_VERSION_1;
    return BETTERINQ_OK;
}
static std::int32_t __cdecl MockBiq54_ListSets(BetterINQ_Session, BetterINQ_SetInfo* outSets, std::uint32_t cap, std::uint32_t* outCount) {
    const std::uint32_t total = static_cast<std::uint32_t>(sizeof(kMockBiq54Sets) / sizeof(kMockBiq54Sets[0]));
    if (outCount) *outCount = total;
    if (outSets && cap > 0U) {
        const std::uint32_t n = (cap < total) ? cap : total;
        for (std::uint32_t i = 0U; i < n; ++i) outSets[i] = kMockBiq54Sets[i];
    }
    return BETTERINQ_OK;
}
static std::int32_t __cdecl MockBiq54_ListFoods(BetterINQ_Session, BetterINQ_FoodInfo* outFoods, std::uint32_t cap, std::uint32_t* outCount) {
    const std::uint32_t total = static_cast<std::uint32_t>(sizeof(kMockBiq54Foods) / sizeof(kMockBiq54Foods[0]));
    if (outCount) *outCount = total;
    if (outFoods && cap > 0U) {
        const std::uint32_t n = (cap < total) ? cap : total;
        for (std::uint32_t i = 0U; i < n; ++i) outFoods[i] = kMockBiq54Foods[i];
    }
    return BETTERINQ_OK;
}
static std::int32_t __cdecl MockBiq54_GetCmdStatus(BetterINQ_Session, std::uint64_t, BetterINQ_CommandStatus* outSt) {
    if (!outSt) return BETTERINQ_ERR_INVALID_ARG;
    outSt->structSize = sizeof(BetterINQ_CommandStatus);
    outSt->state      = BETTERINQ_CMD_COMPLETED;
    outSt->result     = BETTERINQ_OK;
    outSt->reserved   = 0U;
    return BETTERINQ_OK;
}
static std::int32_t __cdecl MockBiq54_PatchSessionConfig(BetterINQ_Session, const BetterINQ_ConfigPatch* p, std::uint64_t* outReqId) {
    if (!p || p->structSize != sizeof(BetterINQ_ConfigPatch)) return BETTERINQ_ERR_INVALID_ARG;
    if (g_mockBiq54.failNextPatchErr != BETTERINQ_OK) {
        const std::int32_t e = g_mockBiq54.failNextPatchErr;
        g_mockBiq54.failNextPatchErr = BETTERINQ_OK;
        return e;
    }
    // Faithful BetterINQ 0x180009a1d validation
    if ((p->fieldMask & BETTERINQ_PATCH_ACTIVE_SET) != 0U && p->activeSet != -1) {
        bool found = false;
        for (const auto& s : kMockBiq54Sets) { if (s.id == p->activeSet) { found = true; break; } }
        if (!found) return BETTERINQ_ERR_NOT_FOUND;
    }
    if ((p->fieldMask & BETTERINQ_PATCH_FOOD) != 0U && p->food != -1) {
        bool found = false;
        for (const auto& f : kMockBiq54Foods) { if (f.id == p->food && f.deleted == 0U) { found = true; break; } }
        if (!found) return BETTERINQ_ERR_NOT_FOUND;
    }
    if ((p->fieldMask & BETTERINQ_PATCH_QUEST_ID) != 0U && p->questId != 0 &&
        (p->questId < 101 || p->questId > 67809)) {
        return BETTERINQ_ERR_INVALID_ARG;
    }
    ++g_mockBiq54.patchCalls;
    g_mockBiq54.lastPatchMask = static_cast<std::int32_t>(p->fieldMask);
    if ((p->fieldMask & BETTERINQ_PATCH_ACTIVE_SET) != 0U) {
        g_mockBiq54.status.activeSet = p->activeSet;
        g_mockBiq54.lastPatchActive  = p->activeSet;
    }
    if ((p->fieldMask & BETTERINQ_PATCH_QUEST_ID) != 0U) {
        g_mockBiq54.status.questId = p->questId;
        g_mockBiq54.lastPatchQuest = p->questId;
    }
    if ((p->fieldMask & BETTERINQ_PATCH_FOOD) != 0U) {
        g_mockBiq54.status.food   = p->food;
        g_mockBiq54.lastPatchFood = p->food;
    }
    if ((p->fieldMask & BETTERINQ_PATCH_RESET) != 0U)       g_mockBiq54.status.reset      = (p->reset != 0U) ? 1U : 0U;
    if ((p->fieldMask & BETTERINQ_PATCH_ACCEPT_ONLY) != 0U) g_mockBiq54.status.acceptOnly = (p->acceptOnly != 0U) ? 1U : 0U;
    MockBiq54_ApplyConfig();
    g_mockBiq54.fifoLog.push_back("Patch");
    if (outReqId) *outReqId = ++g_mockBiq54.nextReqId;
    return BETTERINQ_OK;
}
static std::int32_t __cdecl MockBiq54_RequestQueueSet(BetterINQ_Session, std::int32_t setId, std::uint64_t* outReqId) {
    ++g_mockBiq54.queueSetCalls;
    g_mockBiq54.status.activeSet = setId;
    MockBiq54_ApplyConfig(); // Mirrors 0x18000a092..0x18000a0a3: clobbers g_questId with set.quest!
    g_mockBiq54.fifoLog.push_back("QueueSet");
    if (outReqId) *outReqId = ++g_mockBiq54.nextReqId;
    return BETTERINQ_OK;
}
static std::int32_t __cdecl MockBiq54_RequestApplyLoadout(BetterINQ_Session, const BetterINQ_LoadoutParams* p, std::uint64_t* outReqId) {
    if (!p || p->structSize != sizeof(BetterINQ_LoadoutParams)) return BETTERINQ_ERR_INVALID_ARG;
    ++g_mockBiq54.applyLoadoutCalls;
    g_mockBiq54.fifoLog.push_back("ApplyLoadout");
    if (outReqId) *outReqId = ++g_mockBiq54.nextReqId;
    return BETTERINQ_OK;
}
static std::int32_t __cdecl MockBiq54_RequestResetOnly(BetterINQ_Session, std::uint64_t* outReqId) {
    ++g_mockBiq54.resetOnlyCalls;
    g_mockBiq54.fifoLog.push_back("ResetOnly");
    if (outReqId) *outReqId = ++g_mockBiq54.nextReqId;
    return BETTERINQ_OK;
}
// Faithful simulation of BetterINQ v0.7.4.2 bug (`inq::RequestRestart @ 0x180013870`):
// ignores `p->questId`/`reset`/`acceptOnly` and launches global `gQuestId`/`gFood`/`gReset`/`gAcceptOnly`!
static std::int32_t __cdecl MockBiq54_RequestRestart(BetterINQ_Session, const BetterINQ_RestartParams*, std::uint64_t* outReqId) {
    ++g_mockBiq54.restartCalls;
    g_mockBiq54.launchedQuestId = g_mockBiq54.gQuestId;
    g_mockBiq54.launchedFood    = g_mockBiq54.gFood;
    g_mockBiq54.launchedReset   = g_mockBiq54.gReset;
    g_mockBiq54.launchedAccept  = g_mockBiq54.gAcceptOnly;
    g_mockBiq54.fifoLog.push_back("Restart");
    if (outReqId) *outReqId = ++g_mockBiq54.nextReqId;
    return BETTERINQ_OK;
}

bool Test_BiqSessionPatchAndUnsavedEditsSplit() {
    std::printf("[TEST 54] BetterINQ PatchSessionConfig workaround (#194) & Bind-to-Tape unsaved-edits split (#193)...\n");

    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 54: VirtualAlloc reserve failed");
    if (!fakeExe) return false;
    struct FreeExe54 {
        void* p;
        ~FreeExe54() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); }
    } freeExe54{ fakeExe };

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
        EXPECT(commitPage(site, PAGE_EXECUTE_READWRITE), "Test 54: commit hook %zu", i);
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
        EXPECT(commitPage(exeBase + rva, prot), "Test 54: commit singleton");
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
    const std::string pQ651   = tasDir + "\\t54_q651_noset.mtas";
    ::CreateDirectoryA(rootDir.c_str(), nullptr);
    ::CreateDirectoryA(tasDir.c_str(), nullptr);
    struct Cleanup54 {
        std::string a;
        ~Cleanup54() { ::DeleteFileA(a.c_str()); }
    } cleanup54{ pQ651 };
    {
        tas::PagedFrameBuffer fb;
        tas::TasFrame f{};
        f.flags = tas::kTasFrameFlagHasPad0;
        EXPECT(fb.pushBack(f) && fb.pushBack(f), "Test 54: pushBack");
        std::vector<tas::TasTapeMarker> mks;
        std::string err;
        tas::TasTapeMeta m{};
        m.questId = 651U; m.totalFrames = 2U; m.f0Anchor = "ctrl"; m.biqSetId = -1;
        EXPECT(tas::SaveTapeMtas(pQ651.c_str(), fb, m, mks, &err), "Test 54: save t54_q651_noset");
    }

    g_mockBiq54 = MockBiq54State{};
    g_mockBiq54.status.ready           = 1U;
    g_mockBiq54.status.enabled         = 1U;
    g_mockBiq54.status.characterLinked = 1U;
    g_mockBiq54.status.startupReady    = 1U;
    g_mockBiq54.status.stage           = 1U;   // Hub
    g_mockBiq54.status.activeSet       = 1;    // FatalisSet1 (Quest=66845)
    g_mockBiq54.status.questId         = 651;  // Even BetterINQ.ini had QuestID=651!
    g_mockBiq54.status.food            = 1;
    g_mockBiq54.status.reset           = 1U;   // Verify reset=0 is also patched!
    g_mockBiq54.status.acceptOnly      = 1U;   // Verify acceptOnly=0 is also patched!
    MockBiq54_ApplyConfig();
    EXPECT(g_mockBiq54.gQuestId == 66845, "Test 54: mock ApplyConfig must reproduce ActiveSet #1 overwriting g.questId to 66845");

    BetterINQ_ApiV1 biqApi{};
    biqApi.structSize          = sizeof(BetterINQ_ApiV1);
    biqApi.version             = BETTERINQ_API_VERSION_1;
    biqApi.GetStatus           = &MockBiq54_GetStatus;
    biqApi.ListSets            = &MockBiq54_ListSets;
    biqApi.ListFoods           = &MockBiq54_ListFoods;
    biqApi.GetCommandStatus    = &MockBiq54_GetCmdStatus;
    biqApi.PatchSessionConfig  = &MockBiq54_PatchSessionConfig;
    biqApi.RequestRestart      = &MockBiq54_RequestRestart;
    biqApi.RequestResetOnly    = &MockBiq54_RequestResetOnly;
    biqApi.RequestApplyLoadout = &MockBiq54_RequestApplyLoadout;
    biqApi.RequestQueueSet     = &MockBiq54_RequestQueueSet;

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
    EXPECT(eng.Init(&host, 54U), "Test 54: Init failed");
    eng.AttachCustomBetterInqForTest(biqApi, 540ULL);
    eng.SetHubLoadoutSettleMsForTest(0ULL);
    const auto callMain = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaMainUpdateTiming);

    auto tickUntilRestart = [&](std::uint32_t wantRestartCalls) {
        for (int t = 0; t < 10 && g_mockBiq54.restartCalls < wantRestartCalls; ++t) {
            callMain(mhMainPtr);
        }
    };
    auto stopAndClear = [&]() -> bool {
        EXPECT(eng.Stop(), "Test 54: Stop");
        callMain(mhMainPtr);
        return true;
    };

    // (1) Exact #194 reproduction: Hub ActiveSet=#1 (Quest=66845), tape Q651 (set_id=-1)
    //     -> Hub pouch refill runs, then PatchSessionConfig(activeSet=-1, Q651, reset=0, acceptOnly=0)
    //        executes strictly BEFORE RequestRestart -> launches Q651 (NOT 66845)!
    EXPECT(eng.StartPlay("t54_q651_noset", /*viaRestart=*/true, 0U, tas::kBiqSetAuto), "Test 54(1): StartPlay");
    tickUntilRestart(1U);
    EXPECT(g_mockBiq54.applyLoadoutCalls == 1U && g_mockBiq54.patchCalls == 1U && g_mockBiq54.restartCalls == 1U &&
           g_mockBiq54.launchedQuestId == 651 && g_mockBiq54.launchedReset == 0U && g_mockBiq54.launchedAccept == 0U &&
           g_mockBiq54.status.activeSet == -1 && g_mockBiq54.fifoLog.size() == 3U &&
           g_mockBiq54.fifoLog[0] == "ApplyLoadout" && g_mockBiq54.fifoLog[1] == "Patch" && g_mockBiq54.fifoLog[2] == "Restart",
           "Test 54(1): expected ApplyLoadout->Patch->Restart launching Q651 (got Q%d, apply=%u, patch=%u, rst=%u)",
           g_mockBiq54.launchedQuestId, g_mockBiq54.applyLoadoutCalls, g_mockBiq54.patchCalls, g_mockBiq54.restartCalls);
    stopAndClear();

    // (2) Subsequent Hub departure (set_id=-1) AFTER activeSet was patched to -1:
    //     `lastObservedBiqActiveSet_` (#1) MUST still drive Hub pouch refill, AND launchedQuestId == 651!
    EXPECT(g_mockBiq54.status.activeSet == -1, "Test 54(2): activeSet should still be -1");
    EXPECT(eng.StartPlay("t54_q651_noset", /*viaRestart=*/true, 0U, tas::kBiqSetAuto), "Test 54(2): StartPlay #2");
    tickUntilRestart(2U);
    EXPECT(g_mockBiq54.applyLoadoutCalls == 2U && g_mockBiq54.restartCalls == 2U && g_mockBiq54.launchedQuestId == 651,
           "Test 54(2): Hub pouch refill must persist via lastObservedBiqActiveSet_ (apply=%u, Q%d)",
           g_mockBiq54.applyLoadoutCalls, g_mockBiq54.launchedQuestId);
    stopAndClear();

    // (3) Hub departure applying Set #8 (Quest=66845, Food=4 vs global Food=1) on Q651 tape:
    //     QueueSet(#8) clobbers g_questId=66845, then PatchSessionConfig patches activeSet=-1, Q651, food=4!
    g_mockBiq54.fifoLog.clear();
    EXPECT(eng.StartPlay("t54_q651_noset", /*viaRestart=*/true, 0U, 8), "Test 54(3): StartPlay set #8");
    tickUntilRestart(3U);
    EXPECT(g_mockBiq54.queueSetCalls == 1U && g_mockBiq54.restartCalls == 3U &&
           g_mockBiq54.launchedQuestId == 651 && g_mockBiq54.launchedFood == 4 &&
           g_mockBiq54.fifoLog.size() == 3U &&
           g_mockBiq54.fifoLog[0] == "QueueSet" && g_mockBiq54.fifoLog[1] == "Patch" && g_mockBiq54.fifoLog[2] == "Restart",
           "Test 54(3): expected QueueSet->Patch(Q651,food=4)->Restart (got Q%d, food=%d)",
           g_mockBiq54.launchedQuestId, g_mockBiq54.launchedFood);
    stopAndClear();

    // (4) Deleted food guard: Set #9 references deleted food #10 -> PatchSessionConfig MUST omit FOOD
    //     so BetterINQ never fails with ERR_NOT_FOUND, and still launches Q651!
    const std::uint32_t patchBefore4 = g_mockBiq54.patchCalls;
    EXPECT(eng.StartPlay("t54_q651_noset", /*viaRestart=*/true, 0U, 9), "Test 54(4): StartPlay set #9 (deleted food)");
    tickUntilRestart(4U);
    EXPECT(g_mockBiq54.restartCalls == 4U && g_mockBiq54.patchCalls == patchBefore4 + 1U &&
           g_mockBiq54.launchedQuestId == 651 && (g_mockBiq54.lastPatchMask & BETTERINQ_PATCH_FOOD) == 0,
           "Test 54(4): deleted food #10 must be omitted from PatchSessionConfig (mask=0x%X, Q%d)",
           g_mockBiq54.lastPatchMask, g_mockBiq54.launchedQuestId);
    stopAndClear();

    // (5) In-quest unchanged loadout after activeSet was patched to -1:
    //     Simulate quest stage=2 with st.activeSet=-1 (lastAppliedBiqSetId_==9) -> fast QuickReset (no ResetToHub)!
    *reinterpret_cast<std::uint8_t*>(sMhAreaPtr + mhw1523::kOffAreaIsVillage) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)  = 2U;
    g_mockBiq54.status.stage = 2U;
    EXPECT(eng.StartPlay("t54_q651_noset", /*viaRestart=*/true, 0U, 9), "Test 54(5): in-quest unchanged set #9");
    tickUntilRestart(5U);
    EXPECT(g_mockBiq54.restartCalls == 5U && g_mockBiq54.resetOnlyCalls == 0U && g_mockBiq54.launchedQuestId == 651,
           "Test 54(5): in-quest unchanged set must fast-QuickReset without ResetOnly (resetOnly=%u, Q%d)",
           g_mockBiq54.resetOnlyCalls, g_mockBiq54.launchedQuestId);
    stopAndClear();

    // (6) Retryable PatchSessionConfig error (`BETTERINQ_ERR_RATE_LIMITED` once):
    //     Must NOT fire RequestRestart before Patch succeeds; must retry and launch Q651!
    *reinterpret_cast<std::uint8_t*>(sMhAreaPtr + mhw1523::kOffAreaIsVillage) = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)  = tas::addr::kQuestStateHub;
    g_mockBiq54.status.stage         = 1U;
    g_mockBiq54.status.activeSet     = 1;
    g_mockBiq54.status.questId       = 66845;
    MockBiq54_ApplyConfig();
    g_mockBiq54.failNextPatchErr     = BETTERINQ_ERR_RATE_LIMITED;
    EXPECT(eng.StartPlay("t54_q651_noset", /*viaRestart=*/true, 0U, 23), "Test 54(6): StartPlay retryable patch");
    // Advance until QueueSet completes & first Patch hits RATE_LIMITED (still restartCalls==5)
    for (int t = 0; t < 4; ++t) callMain(mhMainPtr);
    EXPECT(g_mockBiq54.restartCalls == 5U, "Test 54(6): RequestRestart must NOT run when PatchSessionConfig returned RATE_LIMITED");
    ::Sleep(380U);
    tickUntilRestart(6U);
    EXPECT(g_mockBiq54.restartCalls == 6U && g_mockBiq54.launchedQuestId == 651,
           "Test 54(6): retry after Patch RATE_LIMITED must succeed and launch Q651 (rst=%u, Q%d)",
           g_mockBiq54.restartCalls, g_mockBiq54.launchedQuestId);
    stopAndClear();

    // (7) Bug #2 (#193): Live IPC SetTapeBiqMeta sets kShmFlagHasUnsavedEdits ONLY (NEVER kShmFlagHasUnsavedRec!)
    //     with synchronous SHM publish, and SaveTape synchronously clears kShmFlagHasUnsavedEdits and persists to disk.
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
            if (!cli.LoadTape("t54_q651_noset", &msg)) {
                cliFail = 2; cliErr = cli.LastError();
            } else if (!cli.PollShm(shm) ||
                       shm.tapeBiqSetId != -1 ||
                       (shm.flags & (tas::kShmFlagHasUnsavedRec | tas::kShmFlagHasUnsavedEdits)) != 0U ||
                       shm.biqActiveSetId != 23) {
                cliFail = 3;
                cliErr  = "Unexpected clean SHM after LoadTape (flags=" + std::to_string(shm.flags) +
                          ", biqActive=" + std::to_string(shm.biqActiveSetId) + ")";
            } else {
                tas::TasIpcSetTapeBiqReq req{};
                req.setId     = 23;
                req.equip     = 2;
                req.itemStore = 2;
                req.foodId    = 1;
                std::snprintf(req.setName,  sizeof(req.setName),  "ForestSet23");
                std::snprintf(req.foodName, sizeof(req.foodName), "Meal1");
                if (!cli.SetTapeBiqMeta(req, &msg)) {
                    cliFail = 4; cliErr = cli.LastError();
                } else if (!cli.PollShm(shm) ||
                           shm.tapeBiqSetId != 23 ||
                           std::strcmp(shm.tapeBiqSetName, "ForestSet23") != 0 ||
                           (shm.flags & tas::kShmFlagHasUnsavedEdits) == 0U ||
                           (shm.flags & tas::kShmFlagHasUnsavedRec) != 0U) {
                    cliFail = 5;
                    cliErr  = "SetTapeBiqMeta SHM flag split or sync publish failed (flags=" +
                              std::to_string(shm.flags) + ", setId=" + std::to_string(shm.tapeBiqSetId) + ")";
                } else if (!cli.SaveTape("t54_q651_noset", &msg)) {
                    cliFail = 6; cliErr = cli.LastError();
                } else if (!cli.PollShm(shm) ||
                           (shm.flags & (tas::kShmFlagHasUnsavedEdits | tas::kShmFlagHasUnsavedRec)) != 0U ||
                           shm.tapeBiqSetId != 23) {
                    cliFail = 7;
                    cliErr  = "SaveTape failed to synchronously clear kShmFlagHasUnsavedEdits (flags=" +
                              std::to_string(shm.flags) + ")";
                }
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
               "Test 54(7): live IPC SetTapeBiqMeta/SaveTape failed (step=%d, err=%s)", cliFail, cliErr.c_str());

        // Verify disk `.mtas` actually persisted `[betterinq] set_id = 23`
        tas::TasTapeMeta diskMeta{};
        std::vector<tas::TasTapeMarker> diskMks;
        std::string loadErr;
        EXPECT(tas::LoadTapeMtasHeaderOnly(pQ651.c_str(), diskMeta, diskMks, &loadErr) &&
               diskMeta.biqSetId == 23 && diskMeta.biqSetName == "ForestSet23" && diskMeta.questId == 651U,
               "Test 54(7): persisted disk .mtas metadata mismatch (setId=%d name='%s' Q%u)",
               diskMeta.biqSetId, diskMeta.biqSetName.c_str(), diskMeta.questId);
    }

    eng.Shutdown();
    std::printf("[PASS] BetterINQ PatchSessionConfig workaround (Hub/InQuest/CustomMeal/DeletedFood/Retry/ActiveSetPreserve) & Bind-to-Tape unsaved-edits split verified!\n");
    return true;
}
