// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 14
// ============================================================================
#include "test_common.h"

// ---- Test 25: #236/#237/#241 F7548 GS Sweetspot Determinism Fixes (#1 + #2a + #2b):
//               (a) Fix #1: TURBO scopes +0x60=0/+0x5C=1e6f strictly inside orig(mhMain), restores
//                   +0x60=1/+0x5C=60.0f post-orig while keeping sMhRender+0x1F51C=0, and restores
//                   user's non-60Hz baseline (e.g. fixedFr=0, fpsLimit=144, swap=1) on Stop/Shutdown
//               (b) Fix #2a: RVA 0x012DF4E9 MIRA Pre-hook returns kMhwRngActionContinue (condId=0)
//                   when IDLE and during player/weapon/monster/clutch-claw combat consumeContacts
//                   (preserving RefFp parity at F1688!), while isolating non-combat ambient props
//                   into condId=0x414D4230 ('AMB0'), and cleanly unregisters on Shutdown
//               (c) Fix #2b: Hook #7 (cpObjCollision::consumeContacts @ 0x012DEF10) ONLY reorders
//                   same-(tier, attNode, defNode, targetUnit) multi-capsule hits (GS sweetspot vs
//                   non-sweetspot) by immutable attGeomIdx, NEVER reorders different-defNode hits
//                   (F1688 Clutch Claw case), and preserves vftable [0x00..0x07] AND intrusive
//                   cUnitWeakRef [0x28..0x3F] 100% byte-for-byte untouched in place! ----
struct MockRngHookCapture25 {
    std::uint32_t    regCount   = 0U;
    std::uint32_t    unregCount = 0U;
    MhwRngHookHandle handle     = 2501U;
    MhwRngHookHandle unregHandle= 0U;
    MhwRngHookDesc   desc{};
};
MockRngHookCapture25 g_mockRngHook25{};
MhwRngHookDecision   g_lastConsumeRngDec25{};
bool                 g_probeRngInConsume25 = false;

MhwRngHookHandle __fastcall MockRng_RegisterSlotHookEx25(MhwRngPluginId /*selfId*/,
                                                         const MhwRngHookDesc* desc) {
    if (!desc) return kMhwRngInvalidHandle;
    ++g_mockRngHook25.regCount;
    g_mockRngHook25.desc = *desc;
    return g_mockRngHook25.handle;
}

void __fastcall MockRng_UnregisterSlotHookHandle25(MhwRngPluginId /*selfId*/, MhwRngHookHandle h) {
    ++g_mockRngHook25.unregCount;
    g_mockRngHook25.unregHandle = h;
}

void __fastcall FakeConsumeContactsBody25(std::uintptr_t /*cpObjCol*/) {
    if (g_probeRngInConsume25 && g_mockRngHook25.desc.preFn != nullptr) {
        MhwRngDrawContext ctx{};
        ctx.callSiteRva = tas::addr::kRvaObjColTieBreakRng;
        ctx.structSize  = sizeof(ctx);
        g_lastConsumeRngDec25 = MhwRngHookDecision{ kMhwRngActionUseCondition, 0U, 0U, 0U };
        g_mockRngHook25.desc.preFn(&ctx, &g_lastConsumeRngDec25, g_mockRngHook25.desc.userData);
    }
}

bool Test_F7548SweetspotFixes_TurboScopeRngCondAndContactCanon() {
    static_assert(tas::addr::kHookCount == 27U &&
                  tas::addr::kHookObjColConsumeContacts == 7U &&
                  tas::addr::kRvaObjColConsumeContacts == 0x012DEF10U &&
                  tas::addr::kRvaObjColTieBreakRng == 0x012DF4E9U &&
                  tas::addr::kOffObjColOwnerUnit == 0x01A8U &&
                  tas::addr::kOffObjColContactArray == 0x17F0U &&
                  tas::addr::kOffObjColContactCount == 0x4FF0U &&
                  tas::addr::kObjColContactStride == 0x0070U &&
                  tas::addr::kObjColContactMax == 0x0080U &&
                  tas::addr::kOffContactRecTargetUnit == 0x0028U &&
                  tas::addr::kObjColAmbientRngCondId == 0x414D4230U &&
                  tas::addr::kOffObjColContactArray + tas::addr::kObjColContactMax * tas::addr::kObjColContactStride ==
                      tas::addr::kOffObjColContactCount,
                  "Test 25: #236/#237/#241 collision hook/record constant mismatch!");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 25: VirtualAlloc reserve failed");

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
               "Test 25: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
            auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
            tail[0] = 0xFFU; tail[1] = 0x25U;
            std::memset(tail + 2U, 0, 4U);
            const std::uint64_t bodyAddr = reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15);
            std::memcpy(tail + 6U, &bodyAddr, 8U);
        } else if (i == tas::addr::kHookObjColConsumeContacts) {
            // Undo `push rbp; push rbx` (pop rbx; pop rbp) then tail-jmp to FakeConsumeContactsBody25!
            auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
            tail[0] = 0x5BU; // pop rbx
            tail[1] = 0x5DU; // pop rbp
            tail[2] = 0xFFU; tail[3] = 0x25U;
            std::memset(tail + 4U, 0, 4U);
            const std::uint64_t bodyAddr = reinterpret_cast<std::uintptr_t>(&FakeConsumeContactsBody25);
            std::memcpy(tail + 8U, &bodyAddr, 8U);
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
               "Test 25: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
    std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    std::vector<std::uint8_t> fakeKb(0x4000U, 0U);
    std::vector<std::uint8_t> fakeMouse(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);
    std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    std::vector<std::uint8_t> fakePlayer(0x14000U, 0U);
    std::vector<std::uint8_t> fakeWeapon(0x3000U, 0U);
    std::vector<std::uint8_t> fakeSEnemy(0x1000U, 0U);
    std::vector<std::uint8_t> fakeAiEm(0x400U, 0U);
    std::vector<std::uint8_t> fakeFatalis(0x21000U, 0U);
    std::vector<std::uint8_t> fakeClawUnit(0x400U, 0U);
    std::vector<std::uint8_t> fakeAmbientUnit(0x400U, 0U);
    std::vector<std::uint8_t> fakeAmbientTarget(0x400U, 0U);

    const auto mhMainPtr     = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto renderPtr     = reinterpret_cast<std::uintptr_t>(fakeRender.data());
    const auto padPtr        = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr         = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr      = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr     = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());
    const auto sPlayerPtr    = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr         = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto wpPtr         = reinterpret_cast<std::uintptr_t>(fakeWeapon.data());
    const auto sEnemyPtr     = reinterpret_cast<std::uintptr_t>(fakeSEnemy.data());
    const auto aiEmPtr       = reinterpret_cast<std::uintptr_t>(fakeAiEm.data());
    const auto emPtr         = reinterpret_cast<std::uintptr_t>(fakeFatalis.data());
    const auto clawPtr       = reinterpret_cast<std::uintptr_t>(fakeClawUnit.data());
    const auto ambientPtr    = reinterpret_cast<std::uintptr_t>(fakeAmbientUnit.data());
    const auto ambientTgtPtr = reinterpret_cast<std::uintptr_t>(fakeAmbientTarget.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = renderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSEnemyPtr)      = sEnemyPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlWeapon)            = wpPtr;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)= 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;

    *reinterpret_cast<std::uint8_t*>(emPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint32_t*>(emPtr + tas::addr::kOffEmMonsterId)          = tas::addr::kMonsterIdFatalis;
    *reinterpret_cast<std::uintptr_t*>(aiEmPtr + tas::addr::kOffAiEmParent)        = emPtr;
    *reinterpret_cast<std::uintptr_t*>(sEnemyPtr + tas::addr::kOffSEnemyList)      = aiEmPtr;

    // Deliberately non-60Hz user baseline (fixedFr=0, fpsLimit=144.0f, swap=1) to verify clean restore on Stop!
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 6U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate)    = 0U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 144.0f;
    *reinterpret_cast<std::uint32_t*>(renderPtr + tas::addr::kOffRenderSwapInterval)   = 1U;

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\fix25.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\fix25.fp.bin");

    g_mockRngHook25       = MockRngHookCapture25{};
    g_probeRngInConsume25 = true;

    MhwRngHostApi fakeHost{};
    fakeHost.apiVersion               = kMhwRngApiVersion;
    fakeHost.structSize               = sizeof(MhwRngHostApi);
    fakeHost.exeBase                  = exeBase;
    fakeHost.exeEnd                   = exeEnd;
    fakeHost.GetSubPluginDir          = &Fake_GetSubPluginDir;
    fakeHost.Log                      = &Fake_Log;
    fakeHost.ChatPrint                = &Fake_ChatPrint;
    fakeHost.ChatPrintf               = &Fake_ChatPrintf;
    fakeHost.ChatPrintAsync           = &Fake_ChatPrintAsync;
    fakeHost.ChatPrintfAsync          = &Fake_ChatPrintfAsync;
    fakeHost.SetEngineMode            = &Fake_SetEngineMode;
    fakeHost.GetEngineMode            = &Fake_GetEngineMode;
    fakeHost.ResetEpoch               = &Fake_ResetEpoch;
    fakeHost.GetMasterSeed            = &Fake_GetMasterSeed;
    fakeHost.ExecuteCommand           = &Fake_ExecuteCommand;
    fakeHost.RegisterSlotHookEx       = &MockRng_RegisterSlotHookEx25;
    fakeHost.UnregisterSlotHookHandle = &MockRng_UnregisterSlotHookHandle25;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 25: Init failed");

    // Verify Fix #2a registered RVA 0x012DF4E9 Pre-hook cleanly
    EXPECT(g_mockRngHook25.regCount == 1U &&
           g_mockRngHook25.desc.rva == tas::addr::kRvaObjColTieBreakRng &&
           g_mockRngHook25.desc.flags == kMhwRngHookPre &&
           g_mockRngHook25.desc.preFn != nullptr,
           "Test 25(b): RVA 0x012DF4E9 Pre-hook was not registered properly (cnt=%u rva=0x%X)",
           g_mockRngHook25.regCount, g_mockRngHook25.desc.rva);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick        = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callConsumeContacts = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaObjColConsumeContacts);

    // Every slot gets unique sentinels across the entire 0x70 record to prove Hook #7 NEVER mutates records!
    auto writeContactRec = [&](std::uint8_t* colBuf,
                               std::uint32_t slotIdx,
                               std::uint64_t payloadTag,
                               std::uint32_t tier,
                               std::uintptr_t targetUnit) {
        std::uint8_t* rec = colBuf + tas::addr::kOffObjColContactArray +
                            static_cast<std::size_t>(slotIdx) * tas::addr::kObjColContactStride;
        std::memset(rec, 0, tas::addr::kObjColContactStride);
        *reinterpret_cast<std::uint64_t*>(rec + 0x00U) = 0x142F00000000ULL + slotIdx;
        *reinterpret_cast<std::uintptr_t*>(rec + tas::addr::kOffContactRecTargetUnit) = targetUnit;
        *reinterpret_cast<std::uint64_t*>(rec + 0x30U) = 0xAA0000000000ULL + (slotIdx * 0x10U);
        *reinterpret_cast<std::uint64_t*>(rec + 0x38U) = 0xBB0000000000ULL + (slotIdx * 0x10U);
        *reinterpret_cast<std::uint64_t*>(rec + 0x40U) = payloadTag;
        *reinterpret_cast<std::uint32_t*>(rec + tas::addr::kOffContactRecTier) = tier;
    };
    auto readPayloadTag = [&](const std::uint8_t* colBuf, std::uint32_t slotIdx) -> std::uint64_t {
        const std::uint8_t* rec = colBuf + tas::addr::kOffObjColContactArray +
                                  static_cast<std::size_t>(slotIdx) * tas::addr::kObjColContactStride;
        return *reinterpret_cast<const std::uint64_t*>(rec + 0x40U);
    };
    auto checkSlotInPlaceSentinels = [&](const std::uint8_t* colBuf,
                                         std::uint32_t slotIdx,
                                         std::uintptr_t expectedTarget) -> bool {
        const std::uint8_t* rec = colBuf + tas::addr::kOffObjColContactArray +
                                  static_cast<std::size_t>(slotIdx) * tas::addr::kObjColContactStride;
        return *reinterpret_cast<const std::uint64_t*>(rec + 0x00U) == (0x142F00000000ULL + slotIdx) &&
               *reinterpret_cast<const std::uintptr_t*>(rec + tas::addr::kOffContactRecTargetUnit) == expectedTarget &&
               *reinterpret_cast<const std::uint64_t*>(rec + 0x30U) == (0xAA0000000000ULL + (slotIdx * 0x10U)) &&
               *reinterpret_cast<const std::uint64_t*>(rec + 0x38U) == (0xBB0000000000ULL + (slotIdx * 0x10U));
    };

    std::vector<std::uint8_t> fakeCol(0x5000U, 0U);
    const auto colPtr = reinterpret_cast<std::uintptr_t>(fakeCol.data());

    // IDLE check: Fix #2a returns Continue even for ambient, Hook #7 NEVER mutates records!
    {
        callMainTick(mhMainPtr);
        *reinterpret_cast<std::uintptr_t*>(colPtr + tas::addr::kOffObjColOwnerUnit)  = ambientPtr;
        *reinterpret_cast<std::int32_t*>(colPtr + tas::addr::kOffObjColContactCount) = 2;
        writeContactRec(fakeCol.data(), 0U, 200ULL, 1U, ambientTgtPtr);
        writeContactRec(fakeCol.data(), 1U, 100ULL, 1U, ambientTgtPtr);
        callConsumeContacts(colPtr);
        EXPECT(g_lastConsumeRngDec25.action == kMhwRngActionContinue &&
               readPayloadTag(fakeCol.data(), 0U) == 200ULL &&
               readPayloadTag(fakeCol.data(), 1U) == 100ULL &&
               checkSlotInPlaceSentinels(fakeCol.data(), 0U, ambientTgtPtr) &&
               checkSlotInPlaceSentinels(fakeCol.data(), 1U, ambientTgtPtr),
               "Test 25(idle): Hooks MUST be pure passthrough when IDLE!");
    }

    // --- RECORD F0..F2: verify Fix #2a combat (condId=0) vs ambient ('AMB0') routing & 0 record writes ---
    EXPECT(eng.StartRecord("fix25", false), "Test 25: StartRecord failed");
    callMainTick(mhMainPtr); // Active RECORD F0
    {
        // (1) GS weapon (owner=wpPtr, target=emPtr) -> Continue (condId=0), 0 record writes
        *reinterpret_cast<std::uintptr_t*>(colPtr + tas::addr::kOffObjColOwnerUnit)  = wpPtr;
        *reinterpret_cast<std::int32_t*>(colPtr + tas::addr::kOffObjColContactCount) = 2;
        writeContactRec(fakeCol.data(), 0U, 20ULL, 1U, emPtr);
        writeContactRec(fakeCol.data(), 1U, 10ULL, 1U, emPtr);
        callConsumeContacts(colPtr);
        EXPECT(g_lastConsumeRngDec25.action == kMhwRngActionContinue &&
               readPayloadTag(fakeCol.data(), 0U) == 20ULL &&
               readPayloadTag(fakeCol.data(), 1U) == 10ULL &&
               checkSlotInPlaceSentinels(fakeCol.data(), 0U, emPtr) &&
               checkSlotInPlaceSentinels(fakeCol.data(), 1U, emPtr),
               "Test 25(b): Weapon combat must stay condId=0 (Continue) with 0 record writes!");

        // (2) Clutch Claw projectile unit (owner=clawPtr, target=emPtr) -> Continue (condId=0), 0 record writes
        *reinterpret_cast<std::uintptr_t*>(colPtr + tas::addr::kOffObjColOwnerUnit)  = clawPtr;
        *reinterpret_cast<std::int32_t*>(colPtr + tas::addr::kOffObjColContactCount) = 2;
        writeContactRec(fakeCol.data(), 0U, 78ULL, 1U, emPtr);
        writeContactRec(fakeCol.data(), 1U, 79ULL, 1U, emPtr);
        callConsumeContacts(colPtr);
        EXPECT(g_lastConsumeRngDec25.action == kMhwRngActionContinue &&
               readPayloadTag(fakeCol.data(), 0U) == 78ULL &&
               readPayloadTag(fakeCol.data(), 1U) == 79ULL &&
               checkSlotInPlaceSentinels(fakeCol.data(), 0U, emPtr) &&
               checkSlotInPlaceSentinels(fakeCol.data(), 1U, emPtr),
               "Test 25(b): Clutch Claw targeting Fatalis must preserve condId=0 & 0 record writes!");

        // (3) Non-combat ambient prop (owner=ambientPtr, target=ambientTgtPtr) -> ClaimCondition('AMB0'), 0 record writes
        *reinterpret_cast<std::uintptr_t*>(colPtr + tas::addr::kOffObjColOwnerUnit)  = ambientPtr;
        *reinterpret_cast<std::int32_t*>(colPtr + tas::addr::kOffObjColContactCount) = 2;
        writeContactRec(fakeCol.data(), 0U, 300ULL, 1U, ambientTgtPtr);
        writeContactRec(fakeCol.data(), 1U, 301ULL, 1U, ambientTgtPtr);
        callConsumeContacts(colPtr);
        EXPECT(g_lastConsumeRngDec25.action == kMhwRngActionClaimCondition &&
               g_lastConsumeRngDec25.condId == tas::addr::kObjColAmbientRngCondId &&
               readPayloadTag(fakeCol.data(), 0U) == 300ULL &&
               readPayloadTag(fakeCol.data(), 1U) == 301ULL &&
               checkSlotInPlaceSentinels(fakeCol.data(), 0U, ambientTgtPtr) &&
               checkSlotInPlaceSentinels(fakeCol.data(), 1U, ambientTgtPtr),
               "Test 25(b): Ambient prop expected ClaimCondition(0x414D4230) with 0 writes, got act=%u cond=0x%X",
               g_lastConsumeRngDec25.action, g_lastConsumeRngDec25.condId);
    }

    callMainTick(mhMainPtr); // Commit F0, start F1
    callMainTick(mhMainPtr); // Commit F1, start F2
    callMainTick(mhMainPtr); // Commit F2, start F3 (3 frames recorded: F0, F1, F2)
    EXPECT(eng.Stop(), "Test 25: Stop after record failed");
    callMainTick(mhMainPtr); // Drain Stop -> verify user's 144 FPS baseline restored!
    EXPECT(*reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainFpsLimit) == 144.0f &&
           *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(renderPtr + tas::addr::kOffRenderSwapInterval) == 1U,
           "Test 25(a): Stop after 1x RECORD did not restore user's 144 FPS baseline!");

    // --- PLAY F0 (1x) + F1/F2 (TURBO): verify Fix #1 scoped +0x5C/+0x60 & Fix #2a enemy->player combat ---
    EXPECT(eng.StartPlay("fix25", false), "Test 25: StartPlay failed");
    callMainTick(mhMainPtr); // Active PLAY 1x F0
    {
        *reinterpret_cast<std::uintptr_t*>(colPtr + tas::addr::kOffObjColOwnerUnit)  = emPtr;
        *reinterpret_cast<std::int32_t*>(colPtr + tas::addr::kOffObjColContactCount) = 2;
        writeContactRec(fakeCol.data(), 0U, 20ULL, 1U, plPtr);
        writeContactRec(fakeCol.data(), 1U, 10ULL, 1U, plPtr);
        callConsumeContacts(colPtr);
        EXPECT(g_lastConsumeRngDec25.action == kMhwRngActionContinue &&
               readPayloadTag(fakeCol.data(), 0U) == 20ULL &&
               readPayloadTag(fakeCol.data(), 1U) == 10ULL &&
               checkSlotInPlaceSentinels(fakeCol.data(), 0U, plPtr) &&
               checkSlotInPlaceSentinels(fakeCol.data(), 1U, plPtr),
               "Test 25(b): PLAY monster combat must preserve condId=0 & 0 record writes!");
    }

    EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 25: SetFastForward failed");
    callMainTick(mhMainPtr); // Active PLAY TURBO F1
    {
        EXPECT(g_lastOrigFixedFr15 == 0U && g_lastOrigFpsLimit15 > 1000.0f &&
               *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate) == 1U &&
               *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainFpsLimit) == 60.0f &&
               *reinterpret_cast<const std::uint32_t*>(renderPtr + tas::addr::kOffRenderSwapInterval) == 0U,
               "Test 25(a): Fix #1 TURBO scoping failed on F1 (origFr=%u origLim=%.1f postFr=%u postLim=%.1f swap=%u)",
               static_cast<unsigned>(g_lastOrigFixedFr15), static_cast<double>(g_lastOrigFpsLimit15),
               static_cast<unsigned>(*reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate)),
               static_cast<double>(*reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)),
               *reinterpret_cast<const std::uint32_t*>(renderPtr + tas::addr::kOffRenderSwapInterval));
    }

    callMainTick(mhMainPtr); // Active PLAY TURBO F2 (2nd consecutive TURBO tick!)
    {
        EXPECT(g_lastOrigFixedFr15 == 0U && g_lastOrigFpsLimit15 > 1000.0f &&
               *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate) == 1U &&
               *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainFpsLimit) == 60.0f &&
               *reinterpret_cast<const std::uint32_t*>(renderPtr + tas::addr::kOffRenderSwapInterval) == 0U,
               "Test 25(a): Fix #1 TURBO scoping failed on 2nd consecutive TURBO tick!");
    }

    g_probeRngInConsume25 = false;
    eng.Shutdown();
    EXPECT(g_mockRngHook25.unregCount == 1U && g_mockRngHook25.unregHandle == g_mockRngHook25.handle,
           "Test 25(b): RVA 0x012DF4E9 Pre-hook was NOT cleanly unregistered on Shutdown!");
    EXPECT(*reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainFpsLimit) == 144.0f &&
           *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(renderPtr + tas::addr::kOffRenderSwapInterval) == 1U,
           "Test 25(a): Shutdown did not restore user's 144 FPS baseline!");

    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\fix25.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\fix25.fp.bin");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #236/#241/#269 F7548 companion fixes (Fix #1 TURBO +0x5C/+0x60 scope, Fix #2a combat condId=0 vs ambient AMB0, Hook #7 zero-write) verified!\n");
    return true;
}
