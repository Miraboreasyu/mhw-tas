// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 27
// ============================================================================
#include "test_common.h"

bool Test_AutoRecUnifiedAutoSaveAndMultiplayerGuards() {
    // --- Part A: Safe `auto/` virtual prefix, traversal defense, 58-char cap & ListTapeNames ---
    {
        EXPECT(tas::TasEngine::SanitizeTapeName("auto/Q66845_20261129_030000_clear_1200F") ==
                   "auto/Q66845_20261129_030000_clear_1200F",
               "Test 47(A): Valid auto/ name altered!");
        EXPECT(tas::TasEngine::SanitizeTapeName("AUTO\\Q66845_run.MTAS") == "auto/Q66845_run",
               "Test 47(A): Backslash/case/ext auto/ normalization failed!");
        EXPECT(tas::TasEngine::SanitizeTapeName("auto/../../evil.mtas") == "auto/evil",
               "Test 47(A): auto/ traversal not neutralized!");
        EXPECT(tas::TasEngine::SanitizeTapeName("auto/..") == "default",
               "Test 47(A): auto/.. did not fallback to default!");
        EXPECT(tas::TasEngine::SanitizeTapeName("auto/") == "default",
               "Test 47(A): auto/ empty stem did not fallback to default!");
        EXPECT(tas::TasEngine::SanitizeTapeName("auto/CON") == "auto/tape_CON",
               "Test 47(A): auto/CON Win32 device name not prefixed!");
        const std::string longStem(58U, 'a');
        const std::string longAuto = "auto/" + longStem + ".mtas";
        const std::string sanLong = tas::TasEngine::SanitizeTapeName(longAuto.c_str());
        EXPECT(sanLong == ("auto/" + longStem) && sanLong.size() == 63U,
               "Test 47(A): 58-char auto stem + .mtas must strip .mtas BEFORE cap (got '%s', len=%zu)",
               sanLong.c_str(), sanLong.size());
    }

    // Build full synthetic exeBase with sMhMain, sQuest, sPlayer, sNetwork (Quest Session 0 + Lobby Session 1),
    // sMhCamera, cmdCtrl, and all 9 hooks so real SEH paths execute end-to-end!
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 47: VirtualAlloc reserve failed");
    struct VFree47 {
        void* p;
        ~VFree47() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); }
    } vfree{ fakeExe };

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeImageSize;

    struct SynthStub47 { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
    const SynthStub47 kStubs[tas::addr::kHookCount] = {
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
               "Test 47: commit hook page %zu failed", i);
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

    const std::uint32_t pages[] = {
        0x0500C000U, 0x0500E000U, 0x05013000U, 0x05123000U, 0x051C4000U, 0x051C5000U
    };
    for (std::uint32_t pg : pages) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 47: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    std::vector<std::uint8_t> fakeLocalPl(0x14000U, 0U);
    std::vector<std::uint8_t> fakeRemotePl(0x14000U, 0U);
    std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
    std::vector<std::uint8_t> fakeSMhArea(0xE000U, 0U);
    std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    std::vector<std::uint8_t> fakeSNet(0x400U, 0U);
    std::vector<std::uint8_t> fakeQuestSessWrap(0x40U, 0U);
    std::vector<std::uint8_t> fakeQuestSessDb(0xC100U, 0U);
    std::vector<std::uint8_t> fakeLobbySessWrap(0x40U, 0U);
    std::vector<std::uint8_t> fakeLobbySessDb(0xC100U, 0U);

    const auto mhMainPtr   = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto camSysPtr   = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr  = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sPlayerPtr  = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto localPlPtr  = reinterpret_cast<std::uintptr_t>(fakeLocalPl.data());
    const auto remotePlPtr = reinterpret_cast<std::uintptr_t>(fakeRemotePl.data());
    const auto sQuestPtr   = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto sMhAreaPtr  = reinterpret_cast<std::uintptr_t>(fakeSMhArea.data());
    const auto cmdCtrlPtr  = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto sNetPtr     = reinterpret_cast<std::uintptr_t>(fakeSNet.data());
    const auto qWrapPtr    = reinterpret_cast<std::uintptr_t>(fakeQuestSessWrap.data());
    const auto qDbPtr      = reinterpret_cast<std::uintptr_t>(fakeQuestSessDb.data());
    const auto lWrapPtr    = reinterpret_cast<std::uintptr_t>(fakeLobbySessWrap.data());
    const auto lDbPtr      = reinterpret_cast<std::uintptr_t>(fakeLobbySessDb.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)  = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)  = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)   = sQuestPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhAreaPtr)  = sMhAreaPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSNetworkPtr) = sNetPtr;

    *reinterpret_cast<std::uintptr_t*>(sNetPtr + tas::addr::kOffNetworkQuestSession) = qWrapPtr;
    *reinterpret_cast<std::uintptr_t*>(sNetPtr + tas::addr::kOffNetworkLobbySession) = lWrapPtr;
    *reinterpret_cast<std::uintptr_t*>(qWrapPtr + tas::addr::kOffSessionWrapperDb)   = qDbPtr;
    *reinterpret_cast<std::uintptr_t*>(lWrapPtr + tas::addr::kOffSessionWrapperDb)   = lDbPtr;

    // Simulate sitting inside a 16-player ONLINE HUB LOBBY (Lobby Session 1 = 16 players, non-host!)
    // while departing SOLO (Quest Session 0 = 1 member, hostIdx == selfIdx == 0)!
    *reinterpret_cast<std::uint8_t*>(lDbPtr + tas::addr::kOffSessionDbOnlineFlags)  = 1U;
    *reinterpret_cast<std::uint32_t*>(lDbPtr + tas::addr::kOffSessionDbMemberCount) = 16U;
    *reinterpret_cast<std::uint32_t*>(lDbPtr + tas::addr::kOffSessionDbHostIdx)     = 0U;
    *reinterpret_cast<std::uint32_t*>(lDbPtr + tas::addr::kOffSessionDbSelfIdx)     = 3U;

    auto setIsVillage = [&](bool isVil) {
        *reinterpret_cast<std::uint8_t*>(sMhAreaPtr + mhw1523::kOffAreaIsVillage) = isVil ? 1U : 0U;
    };

    auto setQuestNet = [&](bool online, std::uint32_t members, std::uint32_t hostIdx, std::uint32_t selfIdx) {
        *reinterpret_cast<std::uint8_t*>(qDbPtr + tas::addr::kOffSessionDbOnlineFlags)  = online ? 1U : 0U;
        *reinterpret_cast<std::uint32_t*>(qDbPtr + tas::addr::kOffSessionDbMemberCount) = members;
        *reinterpret_cast<std::uint32_t*>(qDbPtr + tas::addr::kOffSessionDbHostIdx)     = hostIdx;
        *reinterpret_cast<std::uint32_t*>(qDbPtr + tas::addr::kOffSessionDbSelfIdx)     = selfIdx;
    };
    auto setRemotePlayerSpawned = [&](bool spawned) {
        *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt) = spawned ? 2U : 1U;
        *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = localPlPtr;
        *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr + 8U) = spawned ? remotePlPtr : 0U;
    };
    auto setQuestMem = [&](std::uint32_t st, std::uint32_t qid, std::uint32_t status, std::uint32_t endRes) {
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)     = st;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestId)        = qid;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestCategory)  = status;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestEndResult) = endRes;
    };

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 6U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint32_t*>(localPlPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(localPlPtr + tas::addr::kOffPlMainFlags)            = 0x01U; // local player
    *reinterpret_cast<std::uint8_t*>(localPlPtr + tas::addr::kOffPlCommandRestrictFlag)  = 0U;
    *reinterpret_cast<std::uint32_t*>(remotePlPtr + tas::addr::kOffUnitAliveFlags)       = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(remotePlPtr + tas::addr::kOffPlMainFlags)           = 0x00U; // remote player!
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)         = localPlPtr;

    setIsVillage(true);
    setQuestNet(true, 1U, 0U, 0U);
    setRemotePlayerSpawned(true); // Other 16P online Hub players ARE present in sPlayer+0xAE48 while in Hub!
    setQuestMem(tas::addr::kQuestStateHub, 0U, 0U, 0U); // Start in Hub!

    const std::string rootDir   = "build\\test_tas_engine_tmp";
    const std::string tasDir    = rootDir + "\\tas";
    const std::string autoDir   = tasDir + "\\auto";
    const std::string bkDir     = tasDir + "\\backups";
    ::CreateDirectoryA(rootDir.c_str(), nullptr);
    ::CreateDirectoryA(tasDir.c_str(), nullptr);
    ::CreateDirectoryA(autoDir.c_str(), nullptr);
    ::CreateDirectoryA(bkDir.c_str(), nullptr);
    DeleteAllFilesInDir47(autoDir);
    DeleteAllFilesInDir47(bkDir);
    ::DeleteFileA((tasDir + "\\mhw_tas.ini").c_str());
    ::DeleteFileA((tasDir + "\\autoverify.ini").c_str());
    ::DeleteFileA((tasDir + "\\manual_clr.mtas").c_str());
    ::DeleteFileA((tasDir + "\\manual_clr.fp.bin").c_str());
    ::DeleteFileA((tasDir + "\\my_manual_tape.mtas").c_str());

    struct Cleanup47 {
        std::string autoDir, bkDir, tasDir, rootDir;
        ~Cleanup47() {
            DeleteAllFilesInDir47(autoDir);
            DeleteAllFilesInDir47(bkDir);
            ::DeleteFileA((tasDir + "\\mhw_tas.ini").c_str());
            ::DeleteFileA((tasDir + "\\manual_clr.mtas").c_str());
            ::DeleteFileA((tasDir + "\\manual_clr.fp.bin").c_str());
            ::DeleteFileA((tasDir + "\\my_manual_tape.mtas").c_str());
            ::RemoveDirectoryA(autoDir.c_str());
            ::RemoveDirectoryA(bkDir.c_str());
        }
    } clean47{ autoDir, bkDir, tasDir, rootDir };

    g_mockAr46 = MockAutoReseed46{};
    g_mockAr46.autoReseedEnabled = false; // Explicitly OFF — AutoRec MUST STILL roll fresh seeds!
    g_mockAr46.liveSeed          = 0x1111222233334444ULL;
    g_mockAr46.nextGenSeed       = 0xAAAA000000000001ULL;
    g_mockAr46.biqStage          = 1U; // Hub
    g_fakeRngMode                = kMhwRngModeObserveOnly;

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
    host.Log                        = &Fake_Log;
    host.ChatPrint                  = &Fake_ChatPrint;
    host.ChatPrintf                 = &Fake_ChatPrintf;
    host.ChatPrintAsync             = &Fake_ChatPrintAsync;
    host.ChatPrintfAsync            = &Fake_ChatPrintfAsync;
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

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&host, 47U), "Test 47: Init failed");
    eng.AttachCustomBetterInqForTest(biqApi, 470ULL);
    eng.SetExtBiqHubIdleMsForTest(0ULL);

    // Seed a manual tape on disk WITH markers, branch, parentBranch & rerecords > 0 so we verify:
    //   (1) manual `tapeName_` is NEVER clobbered by AutoRec, AND
    //   (2) stale manual markers / branch / parentBranch / rerecords NEVER leak into `tas\auto\` saves (#74 #3)!
    {
        tas::PagedFrameBuffer fb;
        tas::TasFrame fr{};
        fr.flags = tas::kTasFrameFlagHasPad0;
        fr.pad[0].on = tas::kPadBitY;
        EXPECT(fb.pushBack(fr) && fb.pushBack(fr), "Test 47: pushBack manual seed tape");
        tas::TasTapeMeta m{};
        m.questId = 66845U;
        m.totalFrames = 2U;
        m.rerecords = 7U;
        m.branch = "manual_branch";
        m.parentBranch = "manual_parent";
        m.hasRngMasterSeed = true;
        m.rngMasterSeed = 0x7777000011112222ULL;
        std::vector<tas::TasTapeMarker> mks = { { 1U, "stale_manual_mk" } };
        std::string err;
        EXPECT(tas::SaveTapeMtas((tasDir + "\\my_manual_tape.mtas").c_str(), fb, m, mks, &err),
               "Test 47: save my_manual_tape failed");
    }
    EXPECT(eng.LoadTape("my_manual_tape"), "Test 47: LoadTape my_manual_tape failed");
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().tapeName == "my_manual_tape", "Test 47: tapeName not set");

    auto departHubToQuestCamp = [&](std::uint32_t qid) {
        // Real MHW vanilla Quest-Board departure sequence (#74 #1 & #2):
        //   Step 1: sQuest+0x38 flips to 2 WHILE STILL IN HUB (`isVillage=1`, remote Hub uPlayer* still in sPlayer+0xAE48,
        //           player still controllable before loading starts!) -> MUST NOT false-flag multiplayer & MUST NOT latch F0 in Hub!
        setIsVillage(true);
        setRemotePlayerSpawned(true);
        g_mockAr46.biqLoading = 0U;
        setQuestMem(tas::addr::kQuestStateActive, qid, tas::addr::kQuestStatusActive, 0U);
        callCmd(cmdCtrlPtr);
        callMain(mhMainPtr);
        //   Step 2: Loading screen begins & Hub unloads (`isVillage=0`, remote Hub players gone, `loading=1`)
        g_mockAr46.biqLoading = 1U;
        g_mockAr46.biqStage = 2U;
        setIsVillage(false);
        setRemotePlayerSpawned(false);
        callMain(mhMainPtr);
        //   Step 3: Loading completes in Camp -> F0 latches cleanly!
        g_mockAr46.biqLoading = 0U;
        callCmd(cmdCtrlPtr);
        callMain(mhMainPtr);
    };

    // --- Part B: AutoRec ON + INI persistence + Solo-in-16P-Online-Hub (with Hub uPlayer* present!) -> Clear -> Quest Leave ---
    EXPECT(!eng.GetAutoRecEnabled(), "Test 47(B): auto_rec must default OFF");
    EXPECT(!eng.IsMultiplayerQuestLive(),
           "Test 47(B): 16P Hub lobby with 1P Quest Session & Hub uPlayer* MUST be treated as SOLO!");
    EXPECT(eng.SetAutoRec(true), "Test 47(B): SetAutoRec(true) failed");
    callMain(mhMainPtr); // Drains PendingCmdKind::SetAutoRec while in Hub
    EXPECT(eng.GetAutoRecEnabled() && !eng.IsAutoRecActive(), "Test 47(B): AutoRec armed state wrong");

    // Verify INI persisted `auto_rec = 1` and `auto_rec_max_resets = 20`
    {
        std::string ini;
        EXPECT(ReadTextFileToString((tasDir + "\\mhw_tas.ini").c_str(), ini) &&
               ini.find("auto_rec = 1") != std::string::npos &&
               ini.find("auto_rec_max_resets = 20") != std::string::npos,
               "Test 47(B): mhw_tas.ini missing auto_rec / auto_rec_max_resets:\n%s", ini.c_str());
    }

    // Depart Hub -> Quest 66845 (Solo in 16P Online Session with remote Hub uPlayer* STILL loaded during Step 1!)
    // Verify Step 1 explicitly: MUST NOT false-block multiplayer AND MUST stay Restarting (NO premature F0 latch in Hub!)
    setIsVillage(true);
    setRemotePlayerSpawned(true);
    g_mockAr46.biqLoading = 0U;
    setQuestMem(tas::addr::kQuestStateActive, 66845U, tas::addr::kQuestStatusActive, 0U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting &&
           eng.IsAutoRecActive() &&
           g_mockAr46.liveSeed == 0xAAAA000000000001ULL,
           "Test 47(B-HubGate): Solo 16P Hub depart must enter Restarting (NOT blocked by Hub uPlayer*, NOT latched prematurely in Hub! mode=%u act=%d)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), eng.IsAutoRecActive() ? 1 : 0);

    // Step 2: Loading screen starts, Hub unloads (`isVillage=0`, remote Hub players unloaded)
    g_mockAr46.biqLoading = 1U;
    g_mockAr46.biqStage = 2U;
    setIsVillage(false);
    setRemotePlayerSpawned(false);
    callMain(mhMainPtr);
    // Step 3: Loading finishes in Camp -> F0 latches cleanly!
    g_mockAr46.biqLoading = 0U;
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording &&
           eng.IsAutoRecActive() &&
           g_mockAr46.liveSeed == 0xAAAA000000000001ULL &&
           g_mockAr46.suppressed &&
           g_fakeRngMode == kMhwRngModeTakeover &&
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 1U,
           "Test 47(B): AutoRec failed to latch F0 in Camp after solo Hub departure (mode=%u act=%d seed=0x%llX sup=%d rng=%u thr=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), eng.IsAutoRecActive() ? 1 : 0,
           static_cast<unsigned long long>(g_mockAr46.liveSeed), g_mockAr46.suppressed ? 1 : 0,
           g_fakeRngMode, *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum));

    // Verify TakeOverRecord is cleanly rejected during paused AutoRec (#74 #4)!
    EXPECT(eng.Pause(), "Test 47(B-TO): Pause during AutoRec");
    callMain(mhMainPtr);
    EXPECT(!eng.TakeOverRecord(false, 1U),
           "Test 47(B-TO): TakeOverRecord MUST be rejected during active AutoRec!");
    EXPECT(eng.Resume(), "Test 47(B-TO): Resume AutoRec");
    callMain(mhMainPtr);

    // Record 2 frames, then Quest CLEAR (+0x38=4, +0x54=3, +0x58=4), record 1 more post-clear frame!
    callMain(mhMainPtr); // F1
    callMain(mhMainPtr); // F2
    setQuestMem(tas::addr::kQuestStateEndCountdown, 66845U, tas::addr::kQuestStatusClear, tas::addr::kQuestEndResultClear);
    callMain(mhMainPtr); // Latches recSawClear_, MUST KEEP RECORDING through Clear countdown!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording && eng.IsAutoRecActive(),
           "Test 47(B): AutoRec must keep recording through Clear countdown!");

    // Now return to Hub (Quest Leave: +0x38=1, +0x54=0, +0x58=0)
    setIsVillage(true);
    g_mockAr46.biqStage = 1U;
    setQuestMem(tas::addr::kQuestStateHub, 0U, 0U, 0U);
    callMain(mhMainPtr); // Finalizes post-clear frame -> StepRecordingLifecycle detects Quest Leave -> saves _clear_ & restores Hub!

    const auto stAfterClear = eng.GetStatusSnapshot();
    EXPECT(stAfterClear.mode == tas::EngineMode::Idle &&
           stAfterClear.autoRecEnabled && !stAfterClear.autoRecActive &&
           stAfterClear.tapeName == "my_manual_tape" &&
           stAfterClear.lastAutoSavedTape.find("auto/Q66845_") == 0U &&
           stAfterClear.lastAutoSavedTape.find("_clear_") != std::string::npos &&
           g_fakeRngMode == kMhwRngModeObserveOnly &&
           g_mockAr46.liveSeed == 0x1111222233334444ULL &&
           !g_mockAr46.suppressed &&
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 6U,
           "Test 47(B): AutoRec Clear->Leave save or Hub restore failed (mode=%u tape='%s' last='%s' rng=%u seed=0x%llX sup=%d thr=%u)",
           static_cast<unsigned>(stAfterClear.mode), stAfterClear.tapeName.c_str(),
           stAfterClear.lastAutoSavedTape.c_str(), g_fakeRngMode,
           static_cast<unsigned long long>(g_mockAr46.liveSeed), g_mockAr46.suppressed ? 1 : 0,
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum));

    // Verify saved auto `_clear_` tape + `.fp.bin` carry latched F0 Seed_1, ZERO stale manual markers/branch/rerecords (#74 #3), AND are listed!
    {
        const std::string stem = stAfterClear.lastAutoSavedTape.substr(5U);
        const std::string mtasP = autoDir + "\\" + stem + ".mtas";
        const std::string fpP   = autoDir + "\\" + stem + ".fp.bin";
        tas::PagedFrameBuffer fb; tas::TasTapeMeta m{}; std::vector<tas::TasTapeMarker> mks; std::string err;
        EXPECT(tas::LoadTapeMtas(mtasP.c_str(), fb, m, mks, &err) &&
               fb.size() >= 3U && m.hasRngMasterSeed && m.rngMasterSeed == 0xAAAA000000000001ULL &&
               mks.empty() && m.rerecords == 0U && (m.branch.empty() || m.branch == "main") && m.parentBranch.empty() &&
               ::GetFileAttributesA(fpP.c_str()) != INVALID_FILE_ATTRIBUTES,
               "Test 47(B): Saved auto clear tape/fp mismatch or stale metadata leaked (frames=%u seed=0x%llX mks=%zu rerec=%u br='%s' pbr='%s')",
               fb.size(), static_cast<unsigned long long>(m.rngMasterSeed), mks.size(), m.rerecords,
               m.branch.c_str(), m.parentBranch.c_str());
        const auto listed = tas::TasEngine::ListTapeNames(tasDir);
        bool sawManual = false, sawAuto = false;
        for (const auto& s : listed) {
            if (s == "my_manual_tape") sawManual = true;
            if (s == stAfterClear.lastAutoSavedTape) sawAuto = true;
        }
        EXPECT(sawManual && sawAuto, "Test 47(B): ListTapeNames missing manual or auto/ entry!");
    }

    // --- Part C: AutoRec BetterINQ In-Quest Reset (Run 1 `_reset_` with Seed_2 -> Roll Seed_3 -> Run 2 `_fail_`) ---
    departHubToQuestCamp(66845U); // Rolls Seed_2 = 0xAAAA000000000002 -> F0 Recording
    callMain(mhMainPtr); // F1
    callMain(mhMainPtr); // F2
    EXPECT(g_mockAr46.liveSeed == 0xAAAA000000000002ULL && eng.IsAutoRecActive(),
           "Test 47(C): Run 1 Seed_2 mismatch");

    // Trigger BetterINQ In-Quest QuickReset!
    g_mockAr46.biqRestartStage = 1;
    callMain(mhMainPtr); // Saves Run 1 (_reset_) with Seed_2 FIRST, THEN rolls Seed_3 = 0xAAAA000000000003!
    const std::string savedResetName = eng.GetStatusSnapshot().lastAutoSavedTape;
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting &&
           eng.IsAutoRecActive() &&
           g_mockAr46.liveSeed == 0xAAAA000000000003ULL &&
           savedResetName.find("_reset_") != std::string::npos,
           "Test 47(C): BetterINQ reset must save _reset_ FIRST then roll Seed_3 (last='%s' seed=0x%llX)",
           savedResetName.c_str(), static_cast<unsigned long long>(g_mockAr46.liveSeed));
    {
        const std::string mtasP = autoDir + "\\" + savedResetName.substr(5U) + ".mtas";
        tas::PagedFrameBuffer fb; tas::TasTapeMeta m{}; std::vector<tas::TasTapeMarker> mks; std::string err;
        EXPECT(tas::LoadTapeMtas(mtasP.c_str(), fb, m, mks, &err) &&
               m.hasRngMasterSeed && m.rngMasterSeed == 0xAAAA000000000002ULL,
               "Test 47(C): Outgoing _reset_ tape MUST keep Seed_2, NOT overwritten by Seed_3 (got 0x%llX)!",
               static_cast<unsigned long long>(m.rngMasterSeed));
    }

    // Complete QuickReset -> Run 2 latches F0 with Seed_3 -> Quest Fail -> Quest Leave -> saves `_fail_` with Seed_3!
    g_mockAr46.biqRestartStage = 0;
    g_mockAr46.biqLoading = 1U;
    setQuestMem(0U, 0U, 0U, 0U);
    callMain(mhMainPtr); // WaitingLeave -> WaitingControl
    g_mockAr46.biqLoading = 0U;
    setQuestMem(tas::addr::kQuestStateActive, 66845U, tas::addr::kQuestStatusActive, 0U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Run 2 F0 latched with Seed_3!
    callMain(mhMainPtr); // F1
    setQuestMem(tas::addr::kQuestStateEndCountdown, 66845U, tas::addr::kQuestStatusFail, tas::addr::kQuestEndResultFail);
    callMain(mhMainPtr); // Latches recSawFail_
    g_mockAr46.biqStage = 1U;
    setQuestMem(tas::addr::kQuestStateHub, 0U, 0U, 0U);
    callMain(mhMainPtr); // Quest Leave -> saves `_fail_` with Seed_3 & restores Hub!
    const std::string savedFailName = eng.GetStatusSnapshot().lastAutoSavedTape;
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           savedFailName.find("_fail_") != std::string::npos &&
           g_mockAr46.liveSeed == 0x1111222233334444ULL,
           "Test 47(C): Run 2 _fail_ save or Hub seed restore failed (last='%s')", savedFailName.c_str());
    {
        const std::string mtasP = autoDir + "\\" + savedFailName.substr(5U) + ".mtas";
        tas::PagedFrameBuffer fb; tas::TasTapeMeta m{}; std::vector<tas::TasTapeMarker> mks; std::string err;
        EXPECT(tas::LoadTapeMtas(mtasP.c_str(), fb, m, mks, &err) &&
               m.hasRngMasterSeed && m.rngMasterSeed == 0xAAAA000000000003ULL,
               "Test 47(C): Run 2 _fail_ tape missing Seed_3!");
    }

    // --- Part D: Rolling Prune (keep ALL `_clear_` forever; prune oldest non-clear > max_resets) ---
    {
        DeleteAllFilesInDir47(autoDir);
        for (int i = 1; i <= 3; ++i) {
            char b[128]{};
            std::snprintf(b, sizeof(b), "%s\\Q66845_20250101_0000%02d_clear_100F", autoDir.c_str(), i);
            FILE* f = nullptr;
            if (fopen_s(&f, (std::string(b) + ".mtas").c_str(), "wb") == 0 && f) { std::fputs("# clear\n", f); std::fclose(f); }
            if (fopen_s(&f, (std::string(b) + ".fp.bin").c_str(), "wb") == 0 && f) { std::fputs("FP", f); std::fclose(f); }
        }
        for (int i = 1; i <= 23; ++i) {
            char b[128]{};
            std::snprintf(b, sizeof(b), "%s\\Q66845_20250102_00%02d00_reset_50F", autoDir.c_str(), i);
            FILE* f = nullptr;
            if (fopen_s(&f, (std::string(b) + ".mtas").c_str(), "wb") == 0 && f) { std::fputs("# reset\n", f); std::fclose(f); }
            if (fopen_s(&f, (std::string(b) + ".fp.bin").c_str(), "wb") == 0 && f) { std::fputs("FP", f); std::fclose(f); }
        }
        EXPECT(eng.SetAutoRecMaxResets(20U), "Test 47(D): SetAutoRecMaxResets failed");
        // Trigger 1 more AutoRec leave save (makes 24 non-clear -> must prune 4 oldest: 000100..000400!)
        departHubToQuestCamp(66845U); // F0
        callMain(mhMainPtr); // F1
        setIsVillage(true);
        g_mockAr46.biqStage = 1U;
        setQuestMem(tas::addr::kQuestStateHub, 0U, 0U, 0U);
        callMain(mhMainPtr); // Leave -> saves _leave_ + prunes!

        const auto files = ListMtasInDir47(autoDir);
        std::size_t clearCnt = 0U, nonClearCnt = 0U;
        for (const auto& f : files) {
            if (f.find("_clear_") != std::string::npos) ++clearCnt;
            else ++nonClearCnt;
        }
        EXPECT(clearCnt == 3U && nonClearCnt == 20U &&
               ::GetFileAttributesA((autoDir + "\\Q66845_20250102_000100_reset_50F.mtas").c_str()) == INVALID_FILE_ATTRIBUTES &&
               ::GetFileAttributesA((autoDir + "\\Q66845_20250102_000100_reset_50F.fp.bin").c_str()) == INVALID_FILE_ATTRIBUTES &&
               ::GetFileAttributesA((autoDir + "\\Q66845_20250102_000400_reset_50F.mtas").c_str()) == INVALID_FILE_ATTRIBUTES &&
               ::GetFileAttributesA((autoDir + "\\Q66845_20250102_000500_reset_50F.mtas").c_str()) != INVALID_FILE_ATTRIBUTES,
               "Test 47(D): Rolling prune failed (clear=%zu nonClear=%zu)", clearCnt, nonClearCnt);
    }

    // --- Part E: Mid-quest arming guard & Manual priority over active AutoRec ---
    EXPECT(eng.SetAutoRec(false), "Test 47(E): disable AutoRec");
    callMain(mhMainPtr);
    // Enter quest while AutoRec is OFF, THEN turn AutoRec ON mid-quest -> must stay IDLE (armed for next quest/reset!)
    g_mockAr46.biqStage = 2U;
    setQuestMem(tas::addr::kQuestStateActive, 66845U, tas::addr::kQuestStatusActive, 0U);
    callMain(mhMainPtr);
    std::string armMsg;
    EXPECT(eng.SetAutoRec(true, &armMsg) && armMsg.find("next quest") != std::string::npos,
           "Test 47(E): Mid-quest arming message unexpected: '%s'", armMsg.c_str());
    callMain(mhMainPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle && !eng.IsAutoRecActive(),
           "Test 47(E): Mid-quest arming MUST NOT start broken mid-quest recording!");

    // Return to Hub -> depart -> AutoRec becomes active -> user triggers manual StartPlay -> saves `_stop_` FIRST!
    setIsVillage(true);
    g_mockAr46.biqStage = 1U;
    setQuestMem(tas::addr::kQuestStateHub, 0U, 0U, 0U);
    callMain(mhMainPtr);
    departHubToQuestCamp(66845U); // AutoRec F0
    callMain(mhMainPtr); // F1
    EXPECT(eng.IsAutoRecActive() && eng.GetStatusSnapshot().mode == tas::EngineMode::Recording,
           "Test 47(E): AutoRec did not start after Hub round-trip");
    EXPECT(eng.StartPlay("my_manual_tape", false), "Test 47(E): Manual StartPlay over AutoRec failed");
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing &&
           !eng.IsAutoRecActive() &&
           eng.GetStatusSnapshot().autoRecEnabled &&
           eng.GetStatusSnapshot().lastAutoSavedTape.find("_stop_") != std::string::npos,
           "Test 47(E): Manual Play priority must save outgoing AutoRec (_stop_) & switch to Playing!");
    EXPECT(eng.Stop(), "Test 47(E): Stop manual play");
    callMain(mhMainPtr);
    EXPECT(eng.SetAutoRec(false), "Test 47(E): disable AutoRec before Part F");
    callMain(mhMainPtr);

    // --- Part F: Unified Quest-Completion Auto-Save for Manual Record & TakeOverRecord (#67) ---
    {
        // Pre-write an old manual_clr.mtas to verify BackupExistingTapeFilesA archives it!
        tas::PagedFrameBuffer oldFb;
        tas::TasFrame f{}; f.flags = tas::kTasFrameFlagHasPad0; f.pad[0].on = tas::kPadBitA;
        EXPECT(oldFb.pushBack(f), "Test 47(F): pushBack old manual_clr");
        tas::TasTapeMeta om{}; om.questId = 66845U; om.totalFrames = 1U;
        om.hasRngMasterSeed = true; om.rngMasterSeed = 0x5555000000000001ULL;
        std::vector<tas::TasTapeMarker> omks; std::string oerr;
        EXPECT(tas::SaveTapeMtas((tasDir + "\\manual_clr.mtas").c_str(), oldFb, om, omks, &oerr),
               "Test 47(F): pre-save manual_clr failed");
        DeleteAllFilesInDir47(bkDir);

        // F1: Manual Record -> Clear -> Quest Leave -> auto-saves with backup + stops to IDLE!
        g_mockAr46.liveSeed = 0x5555000000000009ULL;
        g_mockAr46.biqStage = 2U;
        setQuestMem(tas::addr::kQuestStateActive, 66845U, tas::addr::kQuestStatusActive, 0U);
        EXPECT(eng.StartRecord("manual_clr", false), "Test 47(F1): StartRecord failed");
        callMain(mhMainPtr); // F0
        callMain(mhMainPtr); // F1
        callMain(mhMainPtr); // F2
        setQuestMem(tas::addr::kQuestStateEndCountdown, 66845U, tas::addr::kQuestStatusClear, tas::addr::kQuestEndResultClear);
        callMain(mhMainPtr); // Clear latched -> continues recording
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording,
               "Test 47(F1): Manual Record must keep recording through Clear countdown!");
        g_mockAr46.biqStage = 1U;
        setQuestMem(tas::addr::kQuestStateHub, 0U, 0U, 0U);
        callMain(mhMainPtr); // Quest Leave -> auto-saves manual_clr.mtas + backup + IDLE!
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
               !ListMtasInDir47(bkDir).empty(),
               "Test 47(F1): Manual Record Clear->Leave did not stop to IDLE or create backup!");
        {
            tas::PagedFrameBuffer fb; tas::TasTapeMeta m{}; std::vector<tas::TasTapeMarker> mks; std::string err;
            EXPECT(tas::LoadTapeMtas((tasDir + "\\manual_clr.mtas").c_str(), fb, m, mks, &err) &&
                   fb.size() >= 3U && m.hasRngMasterSeed && m.rngMasterSeed == 0x5555000000000009ULL,
                   "Test 47(F1): Saved manual_clr missing frames/seed (F=%u seed=0x%llX)",
                   fb.size(), static_cast<unsigned long long>(m.rngMasterSeed));
        }

        // F2: TakeOverRecord (splicedRecording_) -> Clear -> Quest Leave -> STILL auto-saves with backup + IDLE!
        DeleteAllFilesInDir47(bkDir);
        g_mockAr46.biqStage = 2U;
        setQuestMem(tas::addr::kQuestStateActive, 66845U, tas::addr::kQuestStatusActive, 0U);
        EXPECT(eng.StartPlay("manual_clr", false), "Test 47(F2): StartPlay manual_clr");
        callMain(mhMainPtr); // Playing F0
        EXPECT(eng.Pause(), "Test 47(F2): Pause");
        callMain(mhMainPtr);
        EXPECT(eng.TakeOverRecord(false, 1U), "Test 47(F2): TakeOverRecord");
        callMain(mhMainPtr); // Spliced Recording
        callMain(mhMainPtr); // +1F
        callMain(mhMainPtr); // +2F
        callMain(mhMainPtr); // +3F
        callMain(mhMainPtr); // +4F
        setQuestMem(tas::addr::kQuestStateEndCountdown, 66845U, tas::addr::kQuestStatusClear, tas::addr::kQuestEndResultClear);
        callMain(mhMainPtr); // Clear latched
        g_mockAr46.biqStage = 1U;
        setQuestMem(tas::addr::kQuestStateHub, 0U, 0U, 0U);
        callMain(mhMainPtr); // Quest Leave -> MUST auto-save spliced cleared run with backup & stop to IDLE!
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
               !ListMtasInDir47(bkDir).empty(),
               "Test 47(F2): TakeOverRecord Clear->Leave did not auto-save with backup or stop to IDLE!");
        {
            tas::PagedFrameBuffer fb; tas::TasTapeMeta m{}; std::vector<tas::TasTapeMarker> mks; std::string err;
            EXPECT(tas::LoadTapeMtas((tasDir + "\\manual_clr.mtas").c_str(), fb, m, mks, &err) &&
                   m.rerecords >= 1U && m.hasRngMasterSeed && m.rngMasterSeed == 0x5555000000000009ULL,
                   "Test 47(F2): TakeOverRecord cleared save missing rerecords/seed (rerec=%u seed=0x%llX)",
                   m.rerecords, static_cast<unsigned long long>(m.rngMasterSeed));
        }
    }

    // --- Part G: Multiplayer Guards for BOTH AutoRec AND Manual Record / TakeOverRecord (#69) ---
    // G1: Multiplayer quest at Hub departure (Quest Session 0 memberCount=2) -> AutoRec skips WITHOUT ST/TAKEOVER!
    g_fakeRngMode       = kMhwRngModeObserveOnly;
    g_mockAr46.liveSeed = 0x1111222233334444ULL;
    g_mockAr46.biqStage = 1U;
    setQuestMem(tas::addr::kQuestStateHub, 0U, 0U, 0U);
    setQuestNet(true, 1U, 0U, 0U);
    setRemotePlayerSpawned(false);
    EXPECT(eng.SetAutoRec(true), "Test 47(G1): enable AutoRec");
    callMain(mhMainPtr);
    const std::uint32_t genBeforeMp = g_mockAr46.genCalls;

    // Depart into a 2-player multiplayer quest (memberCount=2)!
    setIsVillage(false);
    setQuestNet(true, 2U, 0U, 0U);
    g_mockAr46.biqStage = 2U;
    setQuestMem(tas::addr::kQuestStateActive, 66845U, tas::addr::kQuestStatusActive, 0U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           !eng.IsAutoRecActive() &&
           eng.GetAutoRecEnabled() &&
           g_fakeRngMode == kMhwRngModeObserveOnly &&
           g_mockAr46.genCalls == genBeforeMp &&
           !g_mockAr46.suppressed &&
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 6U,
           "Test 47(G1): Multiplayer departure must NEVER engage AutoRec/ST/TAKEOVER/seed-roll!");

    // G2: Manual StartRecord (direct & -r), RequestRestart(Record), TakeOverRecord ALL refused in multiplayer!
    EXPECT(!eng.StartRecord("mp_block", false), "Test 47(G2): StartRecord must reject multiplayer!");
    EXPECT(!eng.StartRecord("mp_block", true), "Test 47(G2): StartRecord -r must reject multiplayer!");
    EXPECT(!eng.RequestRestart(66845U, tas::PostRestartAction::Record), "Test 47(G2): RequestRestart(Record) must reject multiplayer!");

    // Also verify guest-only detection (memberCount=1 transient, hostIdx=0 != selfIdx=1) & remote uPlayer detection!
    setQuestNet(true, 1U, 0U, 1U); // Guest in another hunter's quest
    EXPECT(eng.IsMultiplayerQuestLive() && !eng.StartRecord("mp_guest", false),
           "Test 47(G2): Guest-in-quest must be detected as multiplayer!");
    // Regression (Q66845 Fatalis post-CG-skip 29ms window): a newly spawned solo local uPlayer appears in
    // sPlayer+0xAE48 (cnt=1) BEFORE 0x1411A2860 runs its first tick to set bit 0 of uPlayer+0x8938.
    // Must NEVER false-positive as multiplayer when aliveQuestPlayers <= 1 or localQuestPlayers == 0,
    // nor when an uninitialized Quest Session 0 has memberCount == 0!
    setQuestNet(true, 0U, 0U, 1U);
    setRemotePlayerSpawned(false);
    EXPECT(!eng.IsMultiplayerQuestLive(),
           "Test 47(G2): Empty uninitialized Quest Session 0 (memCnt=0) must NOT false-positive!");
    setQuestNet(false, 0U, 0U, 0U);
    *reinterpret_cast<std::uint8_t*>(localPlPtr + tas::addr::kOffPlMainFlags) = 0x00U;
    EXPECT(!eng.IsMultiplayerQuestLive(),
           "Test 47(G2): Sole uninitialized local uPlayer (cnt=1, +0x8938 bit0=0) must NOT false-positive!");
    setRemotePlayerSpawned(true); // cnt=2, local=0, remote=2 (neither initialized yet)
    EXPECT(!eng.IsMultiplayerQuestLive(),
           "Test 47(G2): Uninitialized sPlayer list (local=0) must NOT false-positive!");
    *reinterpret_cast<std::uint8_t*>(localPlPtr + tas::addr::kOffPlMainFlags) = 0x01U; // local player ready -> real 2nd hunter!
    EXPECT(eng.IsMultiplayerQuestLive() && !eng.StartRecord("mp_unit", false),
           "Test 47(G2): Remote in-quest uPlayer alongside initialized local uPlayer must be detected as multiplayer!");
    // TakeOverRecord refused in multiplayer too
    setRemotePlayerSpawned(false);
    setQuestNet(true, 1U, 0U, 0U);
    EXPECT(eng.StartPlay("my_manual_tape", false), "Test 47(G2): StartPlay solo");
    callMain(mhMainPtr);
    EXPECT(eng.Pause(), "Test 47(G2): Pause");
    callMain(mhMainPtr);
    setQuestNet(true, 2U, 0U, 0U); // 2nd player joined!
    EXPECT(!eng.TakeOverRecord(false, 1U), "Test 47(G2): TakeOverRecord must reject multiplayer!");
    EXPECT(eng.Stop(), "Test 47(G2): Stop");
    callMain(mhMainPtr);

    // G3: Mid-recording 2nd player join -> IMMEDIATELY stops & restores native overrides (NO corrupt disk write!)
    //   (a) During AutoRec
    DeleteAllFilesInDir47(autoDir);
    g_fakeRngMode       = kMhwRngModeObserveOnly;
    g_mockAr46.liveSeed = 0x1111222233334444ULL;
    setIsVillage(true);
    g_mockAr46.biqStage = 1U;
    setQuestNet(true, 1U, 0U, 0U);
    setRemotePlayerSpawned(false);
    setQuestMem(tas::addr::kQuestStateHub, 0U, 0U, 0U);
    callMain(mhMainPtr); // Hub settles -> clears multi-warned flag
    departHubToQuestCamp(66845U); // AutoRec F0
    callMain(mhMainPtr); // F1
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording && eng.IsAutoRecActive(),
           "Test 47(G3a): AutoRec should be active solo");
    // 2nd hunter joins mid-quest!
    setQuestNet(true, 2U, 0U, 0U);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           !eng.IsAutoRecActive() &&
           ListMtasInDir47(autoDir).empty() &&
           g_fakeRngMode == kMhwRngModeObserveOnly &&
           g_mockAr46.liveSeed == 0x1111222233334444ULL &&
           !g_mockAr46.suppressed &&
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 6U,
           "Test 47(G3a): Mid-AutoRec multiplayer join must stop, restore ALL overrides, and NOT write tas/auto/!");

    //   (b) During Manual Record
    EXPECT(eng.SetAutoRec(false), "Test 47(G3b): disable AutoRec");
    callMain(mhMainPtr);
    setQuestNet(true, 1U, 0U, 0U);
    setRemotePlayerSpawned(false);
    ::DeleteFileA((tasDir + "\\mp_mid_rec.mtas").c_str());
    EXPECT(eng.StartRecord("mp_mid_rec", false), "Test 47(G3b): StartRecord solo");
    callMain(mhMainPtr); // F0
    callMain(mhMainPtr); // F1
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording, "Test 47(G3b): should be recording");
    setRemotePlayerSpawned(true); // 2nd hunter spawns mid-hunt!
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           ::GetFileAttributesA((tasDir + "\\mp_mid_rec.mtas").c_str()) == INVALID_FILE_ATTRIBUTES &&
           g_fakeRngMode == kMhwRngModeObserveOnly &&
           !g_mockAr46.suppressed &&
           *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 6U,
           "Test 47(G3b): Mid-Manual-Record multiplayer join must stop, restore ALL overrides, and NOT write disk .mtas!");
    setRemotePlayerSpawned(false);

    // --- Part H: End-to-end StudioIpcClient::SetAutoRec, SHM flags & IPC multiplayer Record refusal ---
    {
        setIsVillage(true);
        g_mockAr46.biqStage = 1U;
        setQuestNet(true, 1U, 0U, 0U);
        setQuestMem(tas::addr::kQuestStateHub, 0U, 0U, 0U);
        callMain(mhMainPtr);

        std::atomic<bool> pumpRun{ true };
        std::thread pumper([&]() {
            while (pumpRun.load(std::memory_order_acquire)) {
                callCmd(cmdCtrlPtr);
                callMain(mhMainPtr);
                ::Sleep(1U);
            }
        });
        studio::StudioIpcClient cli;
        struct Guard47 {
            std::atomic<bool>& r; std::thread& t; studio::StudioIpcClient& c;
            ~Guard47() { c.Disconnect(); r.store(false, std::memory_order_release); if (t.joinable()) t.join(); }
        } guard{ pumpRun, pumper, cli };

        EXPECT(cli.Connect(::GetCurrentProcessId()), "Test 47(H): StudioIpcClient Connect failed: %s", cli.LastError().c_str());

        std::string rpcMsg;
        EXPECT(cli.SetAutoRec(true, &rpcMsg), "Test 47(H): IPC SetAutoRec(true) failed: %s", cli.LastError().c_str());
        ::Sleep(30U);
        tas::TasShmBody shm{};
        EXPECT(cli.PollShm(shm) &&
               cli.AutoRecEnabled() && !cli.AutoRecActive() &&
               (shm.flags & tas::kShmFlagAutoRecEnabled) != 0U &&
               (shm.flags & tas::kShmFlagAutoRecActive) == 0U,
               "Test 47(H): SHM AutoRecEnabled flag mismatch (flags=0x%X)", shm.flags);

        // Depart solo quest -> AutoRecActive SHM flag becomes 1!
        setIsVillage(true);
        setQuestMem(tas::addr::kQuestStateActive, 66845U, tas::addr::kQuestStatusActive, 0U);
        ::Sleep(15U);
        g_mockAr46.biqLoading = 1U;
        g_mockAr46.biqStage = 2U;
        setIsVillage(false);
        ::Sleep(15U);
        g_mockAr46.biqLoading = 0U;
        bool sawActiveShm = false;
        for (int i = 0; i < 40; ++i) {
            ::Sleep(10U);
            if (cli.PollShm(shm) && cli.AutoRecActive() && (shm.flags & tas::kShmFlagAutoRecActive) != 0U) {
                sawActiveShm = true;
                break;
            }
        }
        EXPECT(sawActiveShm, "Test 47(H): SHM AutoRecActive flag did not rise during AutoRec (flags=0x%X)", shm.flags);

        // IPC TakeOverRecord MUST also reject while AutoRec is active (#74 #4)!
        EXPECT(!cli.TakeOverRecord(false, 1U) &&
               cli.LastError().find("Auto-Record") != std::string::npos,
               "Test 47(H): IPC TakeOverRecord must reject active AutoRec (err='%s')", cli.LastError().c_str());

        // Toggle AutoRec OFF over IPC -> saves _stop_ and restores Hub/IDLE!
        EXPECT(cli.SetAutoRec(false, &rpcMsg), "Test 47(H): IPC SetAutoRec(false) failed: %s", cli.LastError().c_str());
        ::Sleep(30U);
        EXPECT(cli.PollShm(shm) && !cli.AutoRecEnabled() && !cli.AutoRecActive(),
               "Test 47(H): SHM AutoRec flags did not clear on SetAutoRec(false) (flags=0x%X)", shm.flags);

        // IPC StartRecord & TakeOverRecord must also reject multiplayer quest with clear message!
        setQuestNet(true, 2U, 0U, 0U);
        EXPECT(!cli.StartRecord("mp_ipc_block", false, 66845U) &&
               cli.LastError().find("multiplayer") != std::string::npos,
               "Test 47(H): IPC StartRecord must reject multiplayer (err='%s')", cli.LastError().c_str());
    }

    eng.Shutdown();
    std::printf("[PASS] AutoRec (`tas/auto/` + fresh seed + rolling prune), Unified Clear->Leave Auto-Save (AutoRec/Manual/TakeOver), safe `auto/` prefix, IPC/SHM & Multiplayer guards verified!\n");
    return true;
}
