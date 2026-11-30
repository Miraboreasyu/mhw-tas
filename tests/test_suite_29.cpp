// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 29
// ============================================================================
#include "test_common.h"

// ============================================================================
//  Test 49: AutoRec Reward-Screen Input Lock Fix (A1-A4) & 14-Weapon Persistent
//           Blend-Walk Action Reset at Frame-0 (B1-B2) (#114/#115)
// ============================================================================

bool Test_AutoRecRewardScreenGuardAndPersistentBlendWalkReset() {
    std::printf("[TEST 49] AutoRec reward-screen input lock guards (A1-A4) & 14-weapon persistent blend-walk reset (B1-B2)...\n");

    // --- Part A: Pure state-machine helpers ---
    {
        // A2: ShouldTriggerAutoRecWatchdog rejects QuestEnter when questEnded == true (Clear/Fail/Reward)
        tas::TasEngine::AutoRecWatchdogInput endedIn{};
        endedIn.prevInQuest              = false;
        endedIn.inQuest                  = true;
        endedIn.suppressedUntilNextQuest = false;
        endedIn.questEnded               = true;
        endedIn.hasBiqStatus             = true;
        endedIn.biqStage                 = 4U;
        endedIn.prevWorldEnterSeq        = 1U;
        endedIn.worldEnterSeq            = 2U;
        EXPECT(tas::TasEngine::ShouldTriggerAutoRecWatchdog(endedIn) == tas::TasEngine::AutoRecWatchdogTrigger::None,
               "Test 49(A2): QuestEnter MUST be rejected when questEnded=true (even on edge + worldEnterSeq bump)!");

        endedIn.questEnded = false;
        endedIn.biqStage   = 2U;
        EXPECT(tas::TasEngine::ShouldTriggerAutoRecWatchdog(endedIn) == tas::TasEngine::AutoRecWatchdogTrigger::QuestEnter,
               "Test 49(A2): QuestEnter must fire normally when questEnded=false!");

        // A3 / Issue 1C (#126/#127): ShouldAbortWaitingControlOnEndedQuest truth table (widened to ALL PostRestartActions)
        EXPECT(tas::TasEngine::ShouldAbortWaitingControlOnEndedQuest(
                   tas::PostRestartAction::Record, /*inQuest=*/true, /*isLoading=*/false,
                   /*sawLoadingAfterLeave=*/false, /*questEnded=*/true),
               "Test 49(A3): Record WaitingControl on ended quest without load must abort!");
        EXPECT(tas::TasEngine::ShouldAbortWaitingControlOnEndedQuest(
                   tas::PostRestartAction::Play, true, false, false, true),
               "Test 49(A3): Play WaitingControl on ended quest without load must also abort (#127)!");
        EXPECT(tas::TasEngine::ShouldAbortWaitingControlOnEndedQuest(
                   tas::PostRestartAction::Verify10, true, false, false, true),
               "Test 49(A3): Verify10 WaitingControl on ended quest without load must also abort (#127)!");
        EXPECT(!tas::TasEngine::ShouldAbortWaitingControlOnEndedQuest(
                   tas::PostRestartAction::Record, true, /*isLoading=*/true, false, true),
               "Test 49(A3): Must not abort while loading");
        EXPECT(!tas::TasEngine::ShouldAbortWaitingControlOnEndedQuest(
                   tas::PostRestartAction::Record, true, false, /*sawLoadingAfterLeave=*/true, true),
               "Test 49(A3): Must not abort after genuine reload");
        EXPECT(!tas::TasEngine::ShouldAbortWaitingControlOnEndedQuest(
                   tas::PostRestartAction::Record, true, false, false, /*questEnded=*/false),
               "Test 49(A3): Active quest must not abort");
    }

    // --- Shared synthetic MHW memory arena for Part B & Part C ---
    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 49: VirtualAlloc reserve failed");
    if (!fakeExe) return false;
    struct FreeExe49 {
        void* p;
        ~FreeExe49() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); }
    } freeExe49{ fakeExe };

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
        EXPECT(commitPage(site, PAGE_EXECUTE_READWRITE), "Test 49: commit hook %zu", i);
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
        EXPECT(commitPage(exeBase + rva, prot), "Test 49: commit singleton rva 0x%llX", static_cast<unsigned long long>(rva));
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

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)           = camSysPtr;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)       = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)           = 15U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum)    = 15U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                    = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                                 = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)            = camUnitPtr;
    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffUnitAliveFlags)              = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)                  = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag)        = 0U;
    *reinterpret_cast<std::uint32_t*>(plPtr2 + tas::addr::kOffUnitAliveFlags)             = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr2 + tas::addr::kOffPlMainFlags)                 = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr2 + tas::addr::kOffPlCommandRestrictFlag)       = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)       = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)      = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)          = plPtr;

    // --- Part B (Bug B1-B2): Synthetic 14-weapon persistent blend-walk action reset ---
    alignas(16) std::uint8_t actGsSlinger[0xB0]{};       // Wp00::cActWpOnSlingerAimWalk (ctrl[0], set 3, id 49) -> RESET
    alignas(16) std::uint8_t actBowAimWalk[0xB0]{};      // Wp11::cAimWalk (ctrl[1], set 2, id 7) -> RESET
    alignas(16) std::uint8_t actGuardWalkActive[0xB0]{}; // Wp06::cGuardWalk (ctrl[0], set 3, id 12, ACTIVE) -> SKIP
    alignas(16) std::uint8_t actBadEaseVft[0xB0]{};      // Wp13::cActWpOnSlingerAimWalk, WRONG +0x68 vft -> SKIP
    alignas(16) std::uint8_t actUnrelated[0xB0]{};       // Unknown vft, valid +0x68 cEaseValue::vft -> SKIP

    const std::uintptr_t kCurveFnSentinel = 0x0000000142174CC0ULL;
    auto initBlendAction = [&](std::uint8_t* buf, std::uint32_t vftRva, std::uintptr_t easeVft,
                               std::uint32_t cfgTag, float prevW, float startW, std::int32_t prevSec) {
        std::memset(buf, 0, 0xB0U);
        *reinterpret_cast<std::uintptr_t*>(buf + 0x00U)                           = exeBase + vftRva;
        *reinterpret_cast<std::uint32_t*>(buf + 0x30U)                            = cfgTag;
        *reinterpret_cast<std::uint32_t*>(buf + 0x34U)                            = cfgTag + 1U;
        *reinterpret_cast<std::uint32_t*>(buf + 0x58U)                            = cfgTag + 2U;
        *reinterpret_cast<std::uint8_t*>(buf + tas::addr::kOffBlendWalkStarted)   = 1U;
        *reinterpret_cast<float*>(buf + tas::addr::kOffBlendWalkPrevWeight)       = prevW;
        *reinterpret_cast<float*>(buf + tas::addr::kOffBlendWalkStartWeight)      = startW;
        *reinterpret_cast<std::uintptr_t*>(buf + tas::addr::kOffBlendWalkEaseVft) = easeVft;
        *reinterpret_cast<std::uintptr_t*>(buf + 0x70U)                           = kCurveFnSentinel;
        auto* pEase = reinterpret_cast<float*>(buf + tas::addr::kOffBlendWalkEaseCur);
        pEase[0] = 0.75f; pEase[1] = 0.1f; pEase[2] = 1.0f; pEase[3] = 0.25f; pEase[4] = 0.5f;
        *reinterpret_cast<std::uint8_t*>(buf + tas::addr::kOffBlendWalkEaseDone)  = 1U;
        *reinterpret_cast<std::int32_t*>(buf + tas::addr::kOffBlendWalkPrevSector)= prevSec;
    };
    const std::uintptr_t kValidEaseVft = exeBase + tas::addr::kRvaCEaseValueVft;
    auto dirtyAllActions = [&]() {
        initBlendAction(actGsSlinger,       0x03379F70U, kValidEaseVft,      0x11110000U, 0.875f, 0.42f, 2);
        initBlendAction(actBowAimWalk,      0x033A4C18U, kValidEaseVft,      0x22220000U, 0.625f, 0.25f, 1);
        initBlendAction(actGuardWalkActive, 0x03390B18U, kValidEaseVft,      0x33330000U, 0.910f, 0.50f, 2);
        initBlendAction(actBadEaseVft,      0x033AA880U, kValidEaseVft + 8U, 0x44440000U, 0.777f, 0.33f, 1);
        initBlendAction(actUnrelated,       0x03300000U, kValidEaseVft,      0x55550000U, 0.555f, 0.11f, 2);
    };
    dirtyAllActions();

    std::vector<std::uintptr_t> ctrl0Set3(64U, 0U);
    ctrl0Set3[12] = reinterpret_cast<std::uintptr_t>(actGuardWalkActive);
    ctrl0Set3[49] = reinterpret_cast<std::uintptr_t>(actGsSlinger);
    ctrl0Set3[50] = reinterpret_cast<std::uintptr_t>(actBadEaseVft);
    ctrl0Set3[51] = reinterpret_cast<std::uintptr_t>(actUnrelated);

    std::vector<std::uintptr_t> ctrl1Set2(16U, 0U);
    ctrl1Set2[7]  = reinterpret_cast<std::uintptr_t>(actBowAimWalk);

    const std::uintptr_t ctrl0 = plPtr + tas::addr::kOffActionCtrlBase;
    const std::uintptr_t ctrl1 = plPtr + tas::addr::kOffActionCtrlBase + tas::addr::kActionCtrlStride;
    *reinterpret_cast<std::int32_t*>(ctrl0 + tas::addr::kOffActCtrlCurSet) = 3;
    *reinterpret_cast<std::int32_t*>(ctrl0 + tas::addr::kOffActCtrlCurId)  = 12; // actGuardWalkActive is active!
    *reinterpret_cast<std::uintptr_t*>(ctrl0 + tas::addr::kOffActCtrlTableBase + 3U * tas::addr::kActCtrlSetEntryStride) =
        reinterpret_cast<std::uintptr_t>(ctrl0Set3.data());
    *reinterpret_cast<std::uint32_t*>(ctrl0 + tas::addr::kOffActCtrlTableCount + 3U * tas::addr::kActCtrlSetEntryStride) =
        static_cast<std::uint32_t>(ctrl0Set3.size());

    *reinterpret_cast<std::int32_t*>(ctrl1 + tas::addr::kOffActCtrlCurSet) = 0;
    *reinterpret_cast<std::int32_t*>(ctrl1 + tas::addr::kOffActCtrlCurId)  = 0;
    *reinterpret_cast<std::uintptr_t*>(ctrl1 + tas::addr::kOffActCtrlTableBase + 2U * tas::addr::kActCtrlSetEntryStride) =
        reinterpret_cast<std::uintptr_t>(ctrl1Set2.data());
    *reinterpret_cast<std::uint32_t*>(ctrl1 + tas::addr::kOffActCtrlTableCount + 2U * tas::addr::kActCtrlSetEntryStride) =
        static_cast<std::uint32_t>(ctrl1Set2.size());

    auto verifyReset = [&](const std::uint8_t* buf, std::uint32_t vftRva, std::uint32_t cfgTag, const char* label) -> bool {
        const auto* pEase = reinterpret_cast<const float*>(buf + tas::addr::kOffBlendWalkEaseCur);
        EXPECT(*reinterpret_cast<const std::uintptr_t*>(buf + 0x00U) == (exeBase + vftRva) &&
               *reinterpret_cast<const std::uint32_t*>(buf + 0x30U) == cfgTag &&
               *reinterpret_cast<const std::uint32_t*>(buf + 0x34U) == (cfgTag + 1U) &&
               *reinterpret_cast<const std::uint32_t*>(buf + 0x58U) == (cfgTag + 2U) &&
               *reinterpret_cast<const std::uintptr_t*>(buf + tas::addr::kOffBlendWalkEaseVft) == kValidEaseVft &&
               *reinterpret_cast<const std::uintptr_t*>(buf + 0x70U) == kCurveFnSentinel,
               "Test 49(B %s): vft/config/cEaseValue header mutated!", label);
        EXPECT(*reinterpret_cast<const std::uint8_t*>(buf + tas::addr::kOffBlendWalkStarted) == 0U &&
               *reinterpret_cast<const float*>(buf + tas::addr::kOffBlendWalkPrevWeight) == 0.0f &&
               *reinterpret_cast<const float*>(buf + tas::addr::kOffBlendWalkStartWeight) == 0.0f &&
               pEase[0] == 0.0f && pEase[1] == 0.0f && pEase[2] == 0.0f && pEase[3] == 0.0f && pEase[4] == 0.0f &&
               *reinterpret_cast<const std::uint8_t*>(buf + tas::addr::kOffBlendWalkEaseDone) == 0U &&
               *reinterpret_cast<const std::int32_t*>(buf + tas::addr::kOffBlendWalkPrevSector) == 0,
               "Test 49(B %s): blend fields not ctor-zeroed!", label);
        return true;
    };
    auto verifyUntouched = [&](const std::uint8_t* buf, float expPrevW, std::int32_t expSec, const char* label) -> bool {
        EXPECT(*reinterpret_cast<const std::uint8_t*>(buf + tas::addr::kOffBlendWalkStarted) == 1U &&
               *reinterpret_cast<const float*>(buf + tas::addr::kOffBlendWalkPrevWeight) == expPrevW &&
               *reinterpret_cast<const std::int32_t*>(buf + tas::addr::kOffBlendWalkPrevSector) == expSec,
               "Test 49(B %s): guarded/active action was unexpectedly modified!", label);
        return true;
    };

    const std::uint32_t directRst = tas::TasEngine::ResetPlayerPersistentBlendWalkActionsForTest(exeBase, plPtr);
    EXPECT(directRst == 2U, "Test 49(B): expected 2 blend-walk actions reset, got %u", directRst);
    if (!verifyReset(actGsSlinger,  0x03379F70U, 0x11110000U, "Wp00::SlingerAimWalk")) return false;
    if (!verifyReset(actBowAimWalk, 0x033A4C18U, 0x22220000U, "Wp11::cAimWalk")) return false;
    if (!verifyUntouched(actGuardWalkActive, 0.910f, 2, "active Wp06::cGuardWalk")) return false;
    if (!verifyUntouched(actBadEaseVft,      0.777f, 1, "bad cEaseValue::vft")) return false;
    if (!verifyUntouched(actUnrelated,       0.555f, 2, "unrelated vft")) return false;

    // --- Part C: Live engine simulation of Bug A (04:16 Clear/Reward flow) + Frame-0 actBlendRst=2 ---
    auto setIsVillage = [&](bool v) {
        *reinterpret_cast<std::uint8_t*>(sMhAreaPtr + mhw1523::kOffAreaIsVillage) = v ? 1U : 0U;
    };
    auto setQuestOutcome = [&](std::uint32_t state, std::uint32_t qid, std::uint32_t status, std::uint32_t endRes) {
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)     = state;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestId)        = qid;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestCategory)  = status;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestEndResult) = endRes;
    };

    const std::string rootDir = "build\\test_tas_engine_tmp";
    const std::string tasDir  = rootDir + "\\tas";
    const std::string autoDir = tasDir + "\\auto";
    ::CreateDirectoryA(rootDir.c_str(), nullptr);
    ::CreateDirectoryA(tasDir.c_str(), nullptr);
    ::CreateDirectoryA(autoDir.c_str(), nullptr);
    DeleteAllFilesInDir47(autoDir);
    ::DeleteFileA((tasDir + "\\mhw_tas.ini").c_str());

    struct Cleanup49 {
        std::string autoDir, tasDir;
        ~Cleanup49() {
            DeleteAllFilesInDir47(autoDir);
            ::DeleteFileA((tasDir + "\\mhw_tas.ini").c_str());
        }
    } cl49{ autoDir, tasDir };

    g_mockAr46 = MockAutoReseed46{};
    g_mockAr46.autoReseedEnabled = false;
    g_mockAr46.liveSeed          = 0x123456789ABCDEF0ULL;
    g_mockAr46.nextGenSeed       = 0xDEAD000000000001ULL;
    g_mockAr46.biqStage          = 1U;
    g_mockAr46.biqRestartStage   = 0;
    g_mockAr46.biqLoading        = 0U;
    g_fakeRngMode                = kMhwRngModeObserveOnly;
    {
        std::lock_guard<std::mutex> lk(g_t48Mx);
        g_t48Logs.clear();
        g_t48Chats.clear();
    }

    BetterINQ_ApiV1 biqApi{};
    biqApi.structSize       = sizeof(BetterINQ_ApiV1);
    biqApi.version          = BETTERINQ_API_VERSION_1;
    biqApi.Release          = &MockBiq_Release;
    biqApi.GetStatus        = &MockBiq46_GetStatus;
    biqApi.RequestRestart   = &MockBiq46_RequestRestart;
    biqApi.GetCommandStatus = &MockBiq_GetCommandStatus;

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

    auto vecContains49 = [](const std::vector<std::string>& v, const char* needle) -> bool {
        std::lock_guard<std::mutex> lk(g_t48Mx);
        for (const auto& s : v) {
            if (s.find(needle) != std::string::npos) return true;
        }
        return false;
    };

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&host, 49U), "Test 49: Init failed");
    eng.AttachCustomBetterInqForTest(biqApi, 490ULL);

    // Start in Hub with AutoRec ON -> depart Q66844 -> latch F0 (also tests Frame-0 actBlendRst=2!)
    dirtyAllActions();
    setIsVillage(true);
    setQuestOutcome(tas::addr::kQuestStateHub, 0U, 0U, 0U);
    EXPECT(eng.SetAutoRec(true), "Test 49(C1): SetAutoRec(true)");
    callMain(mhMainPtr);

    g_mockAr46.biqRestartStage = 1;
    callMain(mhMainPtr); // Hub-origin BiqHubDepart -> WaitingLeave
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && eng.IsAutoRecActive(),
           "Test 49(C1): Hub depart should engage AutoRec");
    g_mockAr46.biqLoading = 1U;
    g_mockAr46.biqStage   = 2U;
    setIsVillage(false);
    callMain(mhMainPtr); // WaitingControl
    g_mockAr46.biqLoading      = 0U;
    g_mockAr46.biqRestartStage = 0;
    setQuestOutcome(tas::addr::kQuestStateActive, 66844U, tas::addr::kQuestStatusActive, 0U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Frame-0 Sync Barrier -> Recording + resets persistent blend-walk actions!
    callMain(mhMainPtr); // F1
    callMain(mhMainPtr); // F2
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording && eng.IsAutoRecActive(),
           "Test 49(C1): Failed to latch AutoRec Recording @ F0");
    if (!verifyReset(actGsSlinger,  0x03379F70U, 0x11110000U, "F0 live Wp00::SlingerAimWalk")) return false;
    if (!verifyReset(actBowAimWalk, 0x033A4C18U, 0x22220000U, "F0 live Wp11::cAimWalk")) return false;
    if (!verifyUntouched(actGuardWalkActive, 0.910f, 2, "F0 live active Wp06::cGuardWalk")) return false;
    EXPECT(vecContains49(g_t48Logs, "actBlendRst=2"),
           "Test 49(C1): Frame-0 log missing actBlendRst=2!");

    // C1 (Exact 04:16 Clear/Reward scenario): Latch Quest CLEAR -> BetterINQ ResetOnly rejected ->
    // WaitingLeave cancels after 1000ms -> MUST stay IDLE on Clear & Reward screens (ZERO input lock!)
    setQuestOutcome(tas::addr::kQuestStateEndCountdown, 66844U,
                    tas::addr::kQuestStatusClear, tas::addr::kQuestEndResultClear);
    callMain(mhMainPtr); // Latches recSawClear_
    g_mockAr46.biqRestartStage = 1; // User hits BetterINQ ResetOnly on clear/reward screen
    callMain(mhMainPtr); // Saves auto/Q66844_*_clear_* -> WaitingLeave
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 49(C1): Expected WaitingLeave after external reset");
    EXPECT(vecContains49(g_t48Logs, "AutoRec saved 'auto/Q66844_") &&
           vecContains49(g_t48Logs, ", fp=") &&
           !vecContains49(g_t48Logs, ", fps="),
           "Test 49(C1): AutoRec save log should report 'fp=' (fingerprint count), not 'fps='!");

    // BetterINQ cannot reset during post-quest Clear/Reward -> restartStage drops back to 0
    g_mockAr46.biqRestartStage = 0;
    callMain(mhMainPtr); // starts 1000ms WaitingLeave stall timer
    ::Sleep(1050U);
    callMain(mhMainPtr); // WaitingLeave cancels -> AbortRestartOnMainThread -> IDLE!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle && !eng.IsAutoRecActive() &&
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 15U &&
           g_fakeRngMode == kMhwRngModeObserveOnly,
           "Test 49(C1): Cancelled BetterINQ reset must abort cleanly to IDLE!");

    // Pump ticks on Clear Countdown (qState=4) AND Quest Reward/Settlement screen (qState=5, biqStage=5):
    for (int t = 0; t < 5; ++t) {
        callMain(mhMainPtr);
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle && !eng.IsAutoRecActive() &&
               *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 15U,
               "Test 49(C1): Phantom AutoRec triggered on Clear Countdown tick %d! (mode=%u thr=%u)",
               t, static_cast<unsigned>(eng.GetStatusSnapshot().mode),
               *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum));
    }
    setQuestOutcome(5U, 66844U, tas::addr::kQuestStatusClear, tas::addr::kQuestEndResultClear);
    g_mockAr46.biqStage = 5U;
    for (int t = 0; t < 5; ++t) {
        callMain(mhMainPtr);
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle && !eng.IsAutoRecActive() &&
               *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 15U,
               "Test 49(C1): Phantom AutoRec triggered on Quest Reward/Settlement screen tick %d! (mode=%u)",
               t, static_cast<unsigned>(eng.GetStatusSnapshot().mode));
    }

    // Player finishes reward screen and returns to Hub -> AutoRec MUST re-arm and catch next real quest!
    setIsVillage(true);
    setQuestOutcome(tas::addr::kQuestStateHub, 0U, 0U, 0U);
    g_mockAr46.biqStage        = 1U;
    g_mockAr46.biqRestartStage = 0;
    callMain(mhMainPtr); // clears suppression in Hub, syncs prevBiq=0
    g_mockAr46.biqRestartStage = 1;
    callMain(mhMainPtr); // Next real Hub departure -> triggers AutoRec!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && eng.IsAutoRecActive(),
           "Test 49(C1): AutoRec failed to re-arm after returning from Reward screen to Hub!");

    // C2: Stop mid-quest (`qState=2`, AutoRec ON) -> RestoreAllEngineOverrides resets autoRecWatcherInit_
    //     so staying in-quest in IDLE NEVER phantom-triggers QuestEnter!
    g_mockAr46.biqLoading = 1U; g_mockAr46.biqStage = 2U; setIsVillage(false);
    callMain(mhMainPtr); // WaitingControl
    g_mockAr46.biqLoading = 0U; g_mockAr46.biqRestartStage = 0;
    setQuestOutcome(tas::addr::kQuestStateActive, 66844U, tas::addr::kQuestStatusActive, 0U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // F0 -> Recording
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording, "Test 49(C2): Expected Recording");
    EXPECT(eng.Stop(), "Test 49(C2): Stop failed");
    for (int t = 0; t < 5; ++t) {
        callMain(mhMainPtr);
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle && !eng.IsAutoRecActive() &&
               *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 15U,
               "Test 49(C2): Stop mid-quest phantom-triggered AutoRec on tick %d! (mode=%u)",
               t, static_cast<unsigned>(eng.GetStatusSnapshot().mode));
    }

    // C3 (A3 failsafe): Quest ends mid-flight between WaitingLeave and WaitingControl (`!isLoading`, `!sawLoadingAfterLeave`)
    //                   -> WaitingControl MUST abort immediately to IDLE & release input lock!
    setQuestOutcome(tas::addr::kQuestStateActive, 66844U, tas::addr::kQuestStatusActive, 0U);
    g_mockAr46.biqStage = 2U;
    EXPECT(eng.StartRecord("t49_wc_ended", /*viaRestart=*/true, 66844U), "Test 49(C3): StartRecord -r failed");
    callMain(mhMainPtr); // IssueRequest -> WaitingLeave
    // Quest enters Clear countdown before loading starts; force ptrDiff departure into WaitingControl (`!sawLoadingAfterLeave`)
    setQuestOutcome(tas::addr::kQuestStateEndCountdown, 66844U,
                    tas::addr::kQuestStatusClear, tas::addr::kQuestEndResultClear);
    g_mockAr46.biqStage = 4U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr2;
    callMain(mhMainPtr); // WaitingLeave -> WaitingControl (sawLoadingAfterLeave_ == false)
    callMain(mhMainPtr); // WaitingControl A3 failsafe -> ABORTED_QUEST_ENDED -> IDLE!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 15U &&
           g_fakeRngMode == kMhwRngModeObserveOnly &&
           vecContains49(g_t48Logs, "WaitingControl aborted: quest already ended"),
           "Test 49(C3): WaitingControl ended-quest failsafe did not abort to IDLE! (mode=%u thr=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode),
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum));

    eng.Shutdown();
    std::printf("[PASS] AutoRec reward-screen input lock guards (A1-A4) & 14-weapon persistent blend-walk reset (B1-B2) verified!\n");
    return true;
}
