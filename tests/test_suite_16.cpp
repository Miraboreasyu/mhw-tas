// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 16
// ============================================================================
#include "test_common.h"

// ---- Test 29: #282 Synthetic `consumeContacts` Stack Frame + Inline `cCollNodePl + 0x20` Reader & Practice Mode ----
struct MockSweetspotRngHook29 {
    MhwRngHookHandle handle = 0U;
    MhwRngSlotHookFn preFn  = nullptr;
    void*            user   = nullptr;
};
MockSweetspotRngHook29 g_mockSwspHook29{};

MhwRngHookHandle __fastcall Fake_RegisterSlotHookEx29(MhwRngPluginId /*id*/, const MhwRngHookDesc* desc) {
    if (!desc) return kMhwRngInvalidHandle;
    g_mockSwspHook29.handle = 29U;
    g_mockSwspHook29.preFn  = desc->preFn;
    g_mockSwspHook29.user   = desc->userData;
    return 29U;
}
void __fastcall Fake_UnregisterSlotHookHandle29(MhwRngPluginId /*id*/, MhwRngHookHandle /*h*/) {
    g_mockSwspHook29 = MockSweetspotRngHook29{};
}

std::uintptr_t g_swspFakeRbp29 = 0U;
std::uint32_t  g_swspTieCnt29  = 0U;
std::uintptr_t g_swspColPtr29  = 0U;
MhwRngHookDecision g_swspLastDec29{};

void __fastcall MockOrigConsumeContacts29(std::uintptr_t cpObjCol) {
    if (!g_mockSwspHook29.preFn) return;
    MhwRngCallerRegs regs{};
    regs.rbx = static_cast<std::uint64_t>(cpObjCol);
    regs.rbp = static_cast<std::uint64_t>(g_swspFakeRbp29);
    regs.rsi = static_cast<std::uint64_t>(g_swspTieCnt29);

    MhwRngDrawContext ctx{};
    ctx.structSize  = sizeof(MhwRngDrawContext);
    ctx.callSiteRva = tas::addr::kRvaObjColTieBreakRng;
    ctx.callFlags   = kMhwRngDrawFlagHasRegs;
    ctx.callerRegs  = &regs;

    MhwRngHookDecision dec{};
    dec.action = kMhwRngActionUseCondition;
    g_mockSwspHook29.preFn(&ctx, &dec, g_mockSwspHook29.user);
    g_swspLastDec29 = dec;
}

bool Test_SweetspotConsumeContactsStackAndCollNodePlReader() {
    static_assert(tas::addr::kOffPlWeaponParam             == 0x7810U &&
                  tas::addr::kOffWpParamSweetspotMult      == 0x035CU &&
                  tas::addr::kOffContactRecAttNode         == 0x0008U &&
                  tas::addr::kOffContactRecAttGeom         == 0x0018U &&
                  tas::addr::kOffCNodeResPlHolder          == 0x00C8U &&
                  tas::addr::kOffCollIndexPlNodeIdx        == 0x0030U &&
                  tas::addr::kOffResPlHolderCount          == 0x00B8U &&
                  tas::addr::kOffResPlHolderArray          == 0x00C8U &&
                  tas::addr::kOffCollNodePlSweetspotIdx    == 0x0020U &&
                  tas::addr::kOffCollGeomIndex             == 0x000EU &&
                  tas::addr::kConsumeContactsOffValidRecs  == -0x40   &&
                  tas::addr::kConsumeContactsOffTieIndices == 0x03C0,
                  "Test 29: Sweetspot binary-verified offset constant mismatch!");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 29: VirtualAlloc reserve failed");
    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeImageSize;

    // Commit hook pages + singleton pages
    struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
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
               "Test 29: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == tas::addr::kHookObjColConsumeContacts) {
            auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
            tail[0] = 0x5BU; // pop rbx
            tail[1] = 0x5DU; // pop rbp
            tail[2] = 0xFFU; tail[3] = 0x25U; // jmp qword ptr [rip+0]
            std::memset(tail + 4U, 0, 4U);
            const std::uint64_t target = reinterpret_cast<std::uintptr_t>(&MockOrigConsumeContacts29);
            std::memcpy(tail + 8U, &target, 8U);
        } else {
            std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
        }
        ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 32U);
    }
    for (std::uint32_t pg : { 0x0500C000U, 0x0500E000U, 0x05013000U, 0x05123000U, 0x051C4000U, 0x051C5000U }) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 29: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    std::vector<std::uint8_t> fakeSEnemy(0x1000U, 0U);
    std::vector<std::uint8_t> fakeAiEm(0x400U, 0U);
    std::vector<std::uint8_t> fakePlayer(0x9000U, 0U);
    std::vector<std::uint8_t> fakeWpMain(0x2000U, 0U);
    std::vector<std::uint8_t> fakeWpParam(0x400U, 0U);
    std::vector<std::uint8_t> fakeEnemy(0x1000U, 0U);
    std::vector<std::uint8_t> fakeCoopUnit(0x1000U, 0U);
    std::vector<std::uint8_t> fakeDefCol(0x5200U, 0U); // Defender (Fatalis) cpObjCollision!
    std::vector<std::uint8_t> fakeWpCol(0x400U, 0U);   // Attacker (uWp00) cpObjCollision!
    std::vector<std::uint8_t> fakeEnemyCol(0x400U, 0U);

    const auto sPlayerPtr  = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto sEnemyPtr   = reinterpret_cast<std::uintptr_t>(fakeSEnemy.data());
    const auto aiEmPtr     = reinterpret_cast<std::uintptr_t>(fakeAiEm.data());
    const auto plPtr       = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto wpMainPtr   = reinterpret_cast<std::uintptr_t>(fakeWpMain.data());
    const auto wpParamPtr  = reinterpret_cast<std::uintptr_t>(fakeWpParam.data());
    const auto emPtr       = reinterpret_cast<std::uintptr_t>(fakeEnemy.data());
    const auto coopPtr     = reinterpret_cast<std::uintptr_t>(fakeCoopUnit.data());
    const auto colPtr      = reinterpret_cast<std::uintptr_t>(fakeDefCol.data());
    const auto wpColPtr    = reinterpret_cast<std::uintptr_t>(fakeWpCol.data());
    const auto enemyColPtr = reinterpret_cast<std::uintptr_t>(fakeEnemyCol.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr) = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSEnemyPtr)  = sEnemyPtr;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt) = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(aiEmPtr + tas::addr::kOffAiEmParent) = emPtr;
    *reinterpret_cast<std::uintptr_t*>(sEnemyPtr + tas::addr::kOffSEnemyList) = aiEmPtr;

    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffUnitAliveFlags) = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)     = 0x01U;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlWeapon)      = wpMainPtr;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlWeaponParam) = wpParamPtr;
    *reinterpret_cast<float*>(wpParamPtr + tas::addr::kOffWpParamSweetspotMult) = 1.03f; // GS/LS sweetspot!

    // Real MHW layout (#289): `cpObjCol` passed to `consumeContacts` is DEFENDER's (`uEm013` Fatalis),
    // while `attNode->+0x78` points to ATTACKER's (`uWp00`) `cpObjCollision` (`+0x1A8 == wpMain`)!
    *reinterpret_cast<std::uintptr_t*>(colPtr      + tas::addr::kOffObjColOwnerUnit) = emPtr;
    *reinterpret_cast<std::uintptr_t*>(wpColPtr    + tas::addr::kOffObjColOwnerUnit) = wpMainPtr;
    *reinterpret_cast<std::uintptr_t*>(enemyColPtr + tas::addr::kOffObjColOwnerUnit) = coopPtr;

    // Synthetic cCollNodePl holder (FUN_140462700 mirror)
    std::uint8_t resHolder[0xE0]{};
    std::uint8_t nodePl0[0x40]{};
    std::uint8_t nodePl1[0x40]{};
    *reinterpret_cast<std::int16_t*>(nodePl1 + tas::addr::kOffCollNodePlSweetspotIdx)      = 2;
    *reinterpret_cast<std::int16_t*>(nodePl1 + tas::addr::kOffCollNodePlSweetspotIdx + 2U) = 5;
    std::uintptr_t nodePlArr[2] = {
        reinterpret_cast<std::uintptr_t>(nodePl0),
        reinterpret_cast<std::uintptr_t>(nodePl1)
    };
    *reinterpret_cast<std::uint32_t*>(resHolder + tas::addr::kOffResPlHolderCount) = 2U;
    *reinterpret_cast<std::uintptr_t*>(resHolder + tas::addr::kOffResPlHolderArray) =
        reinterpret_cast<std::uintptr_t>(nodePlArr);

    std::uint8_t collIdxValid[0x40]{};
    std::uint8_t collIdxOob[0x40]{};
    std::uint8_t collIdxNeg[0x40]{};
    *reinterpret_cast<std::uint32_t*>(collIdxValid + tas::addr::kOffCollIndexPlNodeIdx) = 1U;
    *reinterpret_cast<std::uint32_t*>(collIdxOob   + tas::addr::kOffCollIndexPlNodeIdx) = 2U;
    *reinterpret_cast<std::uint32_t*>(collIdxNeg   + tas::addr::kOffCollIndexPlNodeIdx) = 0xFFFFFFFFU;

    std::uint8_t attNode[0xE0]{};
    std::uint8_t dummyAttackParam[0x20]{};
    *reinterpret_cast<std::uintptr_t*>(attNode + tas::addr::kOffCNodeParentColl)  = wpColPtr;
    *reinterpret_cast<std::uintptr_t*>(attNode + tas::addr::kOffCNodeCollIndex)   = reinterpret_cast<std::uintptr_t>(collIdxValid);
    *reinterpret_cast<std::uintptr_t*>(attNode + tas::addr::kOffCNodeAttackParam) = reinterpret_cast<std::uintptr_t>(dummyAttackParam);
    *reinterpret_cast<std::uintptr_t*>(attNode + tas::addr::kOffCNodeResPlHolder) = reinterpret_cast<std::uintptr_t>(resHolder);

    // 1. Direct `TryResolveCollNodePlSEH` checks (valid, OOB, negative)
    std::uintptr_t resolvedPl = 0U;
    EXPECT(tas::TryResolveCollNodePlSEH(reinterpret_cast<std::uintptr_t>(attNode), resolvedPl) &&
           resolvedPl == reinterpret_cast<std::uintptr_t>(nodePl1),
           "Test 29: TryResolveCollNodePlSEH valid lookup failed!");
    *reinterpret_cast<std::uintptr_t*>(attNode + tas::addr::kOffCNodeCollIndex) = reinterpret_cast<std::uintptr_t>(collIdxOob);
    EXPECT(!tas::TryResolveCollNodePlSEH(reinterpret_cast<std::uintptr_t>(attNode), resolvedPl),
           "Test 29: TryResolveCollNodePlSEH must reject idx >= count!");
    *reinterpret_cast<std::uintptr_t*>(attNode + tas::addr::kOffCNodeCollIndex) = reinterpret_cast<std::uintptr_t>(collIdxNeg);
    EXPECT(!tas::TryResolveCollNodePlSEH(reinterpret_cast<std::uintptr_t>(attNode), resolvedPl),
           "Test 29: TryResolveCollNodePlSEH must reject negative idx!");
    *reinterpret_cast<std::uintptr_t*>(attNode + tas::addr::kOffCNodeCollIndex) = reinterpret_cast<std::uintptr_t>(collIdxValid);

    // 3 attack geometries: geomNorm (idx=1), geomSweetA (idx=2), geomSweetB (idx=5)
    std::uint8_t srcGeomNorm[0x20]{}, srcGeomSweetA[0x20]{}, srcGeomSweetB[0x20]{};
    *reinterpret_cast<std::uint16_t*>(srcGeomNorm   + tas::addr::kOffCollGeomIndex) = 1U;
    *reinterpret_cast<std::uint16_t*>(srcGeomSweetA + tas::addr::kOffCollGeomIndex) = 2U;
    *reinterpret_cast<std::uint16_t*>(srcGeomSweetB + tas::addr::kOffCollGeomIndex) = 5U;

    std::uint8_t attGeomNorm[0x20]{}, attGeomSweetA[0x20]{}, attGeomSweetB[0x20]{};
    *reinterpret_cast<std::uintptr_t*>(attGeomNorm   + tas::addr::kOffCGeomResGeom) = reinterpret_cast<std::uintptr_t>(srcGeomNorm);
    *reinterpret_cast<std::uintptr_t*>(attGeomSweetA + tas::addr::kOffCGeomResGeom) = reinterpret_cast<std::uintptr_t>(srcGeomSweetA);
    *reinterpret_cast<std::uintptr_t*>(attGeomSweetB + tas::addr::kOffCGeomResGeom) = reinterpret_cast<std::uintptr_t>(srcGeomSweetB);

    auto writeRec = [&](std::uint32_t recIdx, std::uint8_t* geomPtr) -> std::uintptr_t {
        std::uintptr_t rec = colPtr + tas::addr::kOffObjColContactArray +
                             static_cast<std::size_t>(recIdx) * tas::addr::kObjColContactStride;
        *reinterpret_cast<std::uintptr_t*>(rec + tas::addr::kOffContactRecAttNode) = reinterpret_cast<std::uintptr_t>(attNode);
        *reinterpret_cast<std::uintptr_t*>(rec + tas::addr::kOffContactRecAttGeom) = reinterpret_cast<std::uintptr_t>(geomPtr);
        *reinterpret_cast<std::uint32_t*>(rec + tas::addr::kOffContactRecTier)     = 1U;
        return rec;
    };
    const std::uintptr_t recNorm   = writeRec(0U, attGeomNorm);
    const std::uintptr_t recSweetA = writeRec(1U, attGeomSweetA);
    const std::uintptr_t recSweetB = writeRec(2U, attGeomSweetB);

    // Synthetic `consumeContacts` stack buffer: rbp sits at +0x100 so [rbp-0x40..+0x3BF] = validRecs[128]
    // and [rbp+0x3C0..+0x5BF] = tieIndices[128]!
    std::vector<std::uint8_t> stackBuf(0x800U, 0U);
    const std::uintptr_t fakeRbp = reinterpret_cast<std::uintptr_t>(stackBuf.data() + 0x100U);
    auto* validRecs  = reinterpret_cast<std::uintptr_t*>(fakeRbp + tas::addr::kConsumeContactsOffValidRecs);
    auto* tieIndices = reinterpret_cast<std::uint32_t*>(fakeRbp + tas::addr::kConsumeContactsOffTieIndices);

    validRecs[0] = recNorm;
    validRecs[1] = recSweetA;
    validRecs[2] = recSweetB;
    tieIndices[0] = 0U; // slot 0 -> normal
    tieIndices[1] = 1U; // slot 1 -> sweet (geomIdx=2)
    tieIndices[2] = 2U; // slot 2 -> sweet (geomIdx=5)

    // 2. Mixed 3-way tie -> classified cleanly as sweet={1,2}, normal={0}
    tas::SweetspotTieGroup grp{};
    EXPECT(tas::ClassifySweetspotTieGroupSEH(exeBase, exeEnd, colPtr, fakeRbp, 3U, colPtr, grp) &&
           grp.tieCount == 3U && grp.sweetCount == 2U && grp.normalCount == 1U && grp.unknownCount == 0U &&
           grp.normalSlots[0] == 0U && grp.sweetSlots[0] == 1U && grp.sweetSlots[1] == 2U,
           "Test 29: Mixed 3-way tie classification failed (s=%u n=%u u=%u)!",
           grp.sweetCount, grp.normalCount, grp.unknownCount);

    // 3. Pure-sweet 2-way tie -> rejected (false)
    tieIndices[0] = 1U; tieIndices[1] = 2U;
    EXPECT(!tas::ClassifySweetspotTieGroupSEH(exeBase, exeEnd, colPtr, fakeRbp, 2U, colPtr, grp),
           "Test 29: Pure-sweet tie must return false!");

    // 4. Pure-normal 2-way tie -> rejected (false)
    tieIndices[0] = 0U; tieIndices[1] = 0U;
    EXPECT(!tas::ClassifySweetspotTieGroupSEH(exeBase, exeEnd, colPtr, fakeRbp, 2U, colPtr, grp),
           "Test 29: Pure-normal tie must return false!");

    // Restore mixed tie
    tieIndices[0] = 0U; tieIndices[1] = 1U; tieIndices[2] = 2U;

    // 5. Non-sweetspot weapon (mult == 1.00f) -> rejected
    *reinterpret_cast<float*>(wpParamPtr + tas::addr::kOffWpParamSweetspotMult) = 1.00f;
    EXPECT(!tas::ClassifySweetspotTieGroupSEH(exeBase, exeEnd, colPtr, fakeRbp, 3U, colPtr, grp),
           "Test 29: Weapon with mult=1.00f must be rejected!");
    *reinterpret_cast<float*>(wpParamPtr + tas::addr::kOffWpParamSweetspotMult) = 1.03f;

    // 6. Enemy/coop-owned attacker `attObjCol` (`attNode->+0x78` -> `+0x1A8 != localPlayer/wp`) -> rejected!
    //    AND non-attack node (`attNode + 0xA8 == 0`) -> rejected!
    *reinterpret_cast<std::uintptr_t*>(attNode + tas::addr::kOffCNodeParentColl) = enemyColPtr;
    EXPECT(!tas::ClassifySweetspotTieGroupSEH(exeBase, exeEnd, colPtr, fakeRbp, 3U, colPtr, grp),
           "Test 29: Non-local attacker attObjCol must be rejected!");
    *reinterpret_cast<std::uintptr_t*>(attNode + tas::addr::kOffCNodeParentColl) = wpColPtr;
    *reinterpret_cast<std::uintptr_t*>(attNode + tas::addr::kOffCNodeAttackParam) = 0U;
    EXPECT(!tas::ClassifySweetspotTieGroupSEH(exeBase, exeEnd, colPtr, fakeRbp, 3U, colPtr, grp),
           "Test 29: Non-attack cNode (mAttackParam == 0) must be rejected!");
    *reinterpret_cast<std::uintptr_t*>(attNode + tas::addr::kOffCNodeAttackParam) =
        reinterpret_cast<std::uintptr_t>(dummyAttackParam);

    // 7. Mismatched rbx / OOB validRecs / OOB tieIndices -> rejected
    EXPECT(!tas::ClassifySweetspotTieGroupSEH(exeBase, exeEnd, colPtr, fakeRbp, 3U, colPtr + 0x10U, grp),
           "Test 29: Mismatched callerRbx must be rejected!");
    validRecs[1] = recSweetA + 8U; // Unaligned stride inside contact array!
    EXPECT(!tas::ClassifySweetspotTieGroupSEH(exeBase, exeEnd, colPtr, fakeRbp, 3U, colPtr, grp),
           "Test 29: Unaligned ContactRecord pointer must be rejected!");
    validRecs[1] = recSweetA;
    tieIndices[2] = 128U; // OOB!
    EXPECT(!tas::ClassifySweetspotTieGroupSEH(exeBase, exeEnd, colPtr, fakeRbp, 3U, colPtr, grp),
           "Test 29: tieIndices >= 128 must be rejected!");
    tieIndices[2] = 2U;

    // 8. End-to-end Idle pre-record practice via `TasEngine::SetSweetspotMode` + Hook #7 + `OnObjColTieBreakRngPre`
    g_mockSwspHook29 = MockSweetspotRngHook29{};
    g_fakeRngMode    = kMhwRngModeOff;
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
    fakeHost.RegisterSlotHookEx       = &Fake_RegisterSlotHookEx29;
    fakeHost.UnregisterSlotHookHandle = &Fake_UnregisterSlotHookHandle29;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 29: TasEngine::Init failed");
    EXPECT(g_mockSwspHook29.preFn != nullptr, "Test 29: RVA 0x012DF4E9 pre-hook not registered");

    // Non-vanilla raises MIRA OFF -> SELECTIVE, and NEVER downgrades TAKEOVER!
    std::string applied, errStr;
    EXPECT(eng.SetSweetspotMode("always", &applied, &errStr) && applied == "always" &&
           g_fakeRngMode == kMhwRngModeSelective,
           "Test 29: SetSweetspotMode('always') must raise MIRA OFF -> SELECTIVE (got %u)!", g_fakeRngMode);
    g_fakeRngMode = kMhwRngModeTakeover;
    EXPECT(eng.SetSweetspotMode("never", &applied, &errStr) && g_fakeRngMode == kMhwRngModeTakeover,
           "Test 29: SetSweetspotMode must NEVER downgrade TAKEOVER!");
    EXPECT(eng.SetSweetspotMode("always", &applied, &errStr), "Test 29: re-set always");

    g_swspFakeRbp29 = fakeRbp;
    g_swspTieCnt29  = 3U;
    g_swspColPtr29  = colPtr;
    g_swspLastDec29 = MhwRngHookDecision{};
    using ConsumeFn = void(__fastcall*)(std::uintptr_t);
    const auto callConsume = reinterpret_cast<ConsumeFn>(exeBase + tas::addr::kRvaObjColConsumeContacts);
    callConsume(colPtr);
    EXPECT(g_swspLastDec29.action == kMhwRngActionReturnValue &&
           (g_swspLastDec29.value0 == 1U || g_swspLastDec29.value0 == 2U),
           "Test 29: Idle practice sweetspot='always' must return sweet slot 1 or 2 (act=%u val=%u)!",
           g_swspLastDec29.action, g_swspLastDec29.value0);

    std::string modeOut;
    tas::SweetspotStats statsOut{};
    eng.GetSweetspotSnapshot(modeOut, statsOut);
    EXPECT(modeOut == "always" && statsOut.mixedTieBreaks == 1ULL &&
           statsOut.sweetWins == 1ULL && statsOut.normalWins == 0ULL,
           "Test 29: Sweetspot stats mismatch after idle practice steer!");

    // Switch back to vanilla -> passthrough (kMhwRngActionContinue)
    EXPECT(eng.SetSweetspotMode("vanilla", &applied, &errStr), "Test 29: reset to vanilla");
    g_swspLastDec29 = MhwRngHookDecision{};
    callConsume(colPtr);
    EXPECT(g_swspLastDec29.action == kMhwRngActionContinue,
           "Test 29: vanilla sweetspot must passthrough (act=%u)!", g_swspLastDec29.action);

    eng.Shutdown();
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);
    std::printf("[PASS] #282 Synthetic consumeContacts stack frame + inline cCollNodePl+0x20 reader & Idle practice steering verified!\n");
    return true;
}

bool Test_ThkCritSweetspotCapturePlayRestoreLifecycle() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 30: VirtualAlloc reserve failed");
    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeImageSize;

    struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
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
               "Test 30: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
        ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 32U);
    }
    for (std::uint32_t pg : { 0x0500C000U, 0x0500E000U, 0x05013000U, 0x05123000U, 0x051C4000U, 0x051C5000U }) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 30: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
    std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    std::vector<std::uint8_t> fakePlayer(0x14000U, 0U);
    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto renderPtr  = reinterpret_cast<std::uintptr_t>(fakeRender.data());
    const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)   = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr) = renderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)   = sPlayerPtr;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 1U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffUnitAliveFlags)           = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)               = 0x01U;

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rng30.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rng30.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\legacy30.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\sha30.mtas");

    g_mockSvc30 = MockThkCritState30{};
    g_fakeRngMode = kMhwRngModeSelective;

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
    fakeHost.ChatPrintfAsync = &CaptureChatPrintfAsync30;
    fakeHost.SetEngineMode   = &Fake_SetEngineMode;
    fakeHost.GetEngineMode   = &Fake_GetEngineMode;
    fakeHost.ResetEpoch      = &Fake_ResetEpoch;
    fakeHost.GetMasterSeed   = &Fake_GetMasterSeed;
    fakeHost.ExecuteCommand  = &Fake_ExecuteCommand;
    fakeHost.AcquireService  = &Fake_AcquireService30;
    fakeHost.ReleaseService  = &Fake_ReleaseService30;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 30: TasEngine::Init failed");

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);

    // --- Scenario A: Live config -> RECORD -> Auto-save -> User changes config -> PLAY -> STOP restores user config ---
    const std::string recBody = "# fatalis p1\n[meta]\nname = \"p1_nasty\"\n\n[rule]\ntag = cone\n";
    g_mockSvc30.thkPreset       = "p1_nasty";
    g_mockSvc30.thkSha          = "1111111111111111111111111111111111111111111111111111111111111111";
    g_mockSvc30.thkDisabledTags = "cone,fly";
    g_mockSvc30.thkBody         = recBody;
    g_mockSvc30.thkCustomCmds   = "rule add 0x65 any 123 1\nseq 0x65 10,20";
    g_mockSvc30.thkDecisions    = 77ULL;
    g_mockSvc30.critMode        = "mv_tier 40 90 delta=+10,+20,+30";
    g_mockSvc30.critRate        = "85";
    g_mockSvc30.critHits        = 33ULL;
    EXPECT(eng.SetSweetspotMode("seq 10 hold"), "Test 30: set sweetspot seq 10 hold");

    // Verify live thkSeq/critSeq telemetry query
    std::uint16_t liveThk = 0U, liveCrit = 0U;
    eng.QueryLiveThkCritSeq(liveThk, liveCrit);
    EXPECT(liveThk == 77U && liveCrit == 33U, "Test 30: QueryLiveThkCritSeq mismatch (%u, %u)", liveThk, liveCrit);

    EXPECT(eng.StartRecord("rng30", false), "Test 30: StartRecord failed");
    callMainTick(mhMainPtr); // StartRec + F0
    callMainTick(mhMainPtr); // Commit F0, start F1
    callMainTick(mhMainPtr); // Commit F1, start F2
    EXPECT(eng.Stop(), "Test 30: Stop after rec failed");
    callMainTick(mhMainPtr); // Auto-save rng30.mtas + rng30.fp.bin

    // Verify saved `.mtas` & `.fp.bin` captured full THK body/cmds, Crit, Sweetspot, and live thkSeq/critSeq!
    tas::PagedFrameBuffer loadedFrames;
    tas::TasTapeMeta loadedMeta{};
    std::vector<tas::TasTapeMarker> loadedMarkers;
    std::string err;
    EXPECT(tas::LoadTapeMtas("build\\test_tas_engine_tmp\\tas\\rng30.mtas",
                             loadedFrames, loadedMeta, loadedMarkers, &err),
           "Test 30: LoadTapeMtas(rng30) failed: %s", err.c_str());
    EXPECT(loadedMeta.rngThkPreset == "p1_nasty" &&
           loadedMeta.rngThkPresetSha256 == "1111111111111111111111111111111111111111111111111111111111111111" &&
           loadedMeta.rngThkDisabledTags == "cone,fly" &&
           loadedMeta.rngThkPresetBody == recBody &&
           loadedMeta.rngThkCustomCmds.size() == 2U &&
           loadedMeta.rngThkCustomCmds[0] == "rule add 0x65 any 123 1" &&
           loadedMeta.rngThkCustomCmds[1] == "seq 0x65 10,20" &&
           loadedMeta.rngCritMode == "mv_tier 40 90 delta=+10,+20,+30" &&
           loadedMeta.rngCritRate == "85" &&
           loadedMeta.rngSweetspotMode == "seq 10 hold",
           "Test 30: Saved rng30.mtas [rng] metadata mismatch!");

    std::vector<tas::TasDesyncFingerprint> loadedFps;
    EXPECT(tas::LoadFingerprintsBin("build\\test_tas_engine_tmp\\tas\\rng30.fp.bin", loadedFps, &err) &&
           !loadedFps.empty() && loadedFps[0].thkSeq == 77U && loadedFps[0].critSeq == 33U,
           "Test 30: Saved rng30.fp.bin live thkSeq/critSeq mismatch!");

    // Mutate user's live config to a distinct pre-playback baseline
    const std::string userBody = "# user preset\n[meta]\nname = user_base\n";
    g_mockSvc30.thkPreset       = "user_base";
    g_mockSvc30.thkSha          = "2222222222222222222222222222222222222222222222222222222222222222";
    g_mockSvc30.thkDisabledTags = "user_tag";
    g_mockSvc30.thkBody         = userBody;
    g_mockSvc30.thkCustomCmds   = "rule add 0x65 any 777 1";
    g_mockSvc30.critMode        = "bag 10";
    g_mockSvc30.critRate        = "50";
    EXPECT(eng.SetSweetspotMode("always"), "Test 30: set user sweetspot always");

    // PLAY rng30 -> must apply tape's exact THK body/tags/cmds, Crit, and Sweetspot
    EXPECT(eng.StartPlay("rng30", false), "Test 30: StartPlay(rng30) failed");
    callMainTick(mhMainPtr);
    {
        std::string swspNow;
        tas::SweetspotStats swspSt{};
        eng.GetSweetspotSnapshot(swspNow, swspSt);
        EXPECT(g_mockSvc30.thkPreset == "p1_nasty" &&
               g_mockSvc30.thkBody == recBody &&
               g_mockSvc30.thkDisabledTags == "cone,fly" &&
               g_mockSvc30.thkCustomCmds == "rule add 0x65 any 123 1\nseq 0x65 10,20" &&
               g_mockSvc30.critMode == "mv_tier 40 90 delta=+10,+20,+30" &&
               g_mockSvc30.critRate == "85" &&
               swspNow == "seq 10 hold",
               "Test 30: StartPlay(rng30) did not apply tape's THK/Crit/Sweetspot config!");
    }

    // STOP -> must restore user's original config verbatim!
    EXPECT(eng.Stop(), "Test 30: Stop(rng30) failed");
    callMainTick(mhMainPtr);
    {
        std::string swspNow;
        tas::SweetspotStats swspSt{};
        eng.GetSweetspotSnapshot(swspNow, swspSt);
        EXPECT(g_mockSvc30.thkPreset == "user_base" &&
               g_mockSvc30.thkBody == userBody &&
               g_mockSvc30.thkDisabledTags == "user_tag" &&
               g_mockSvc30.thkCustomCmds == "rule add 0x65 any 777 1" &&
               g_mockSvc30.critMode == "bag 10" &&
               g_mockSvc30.critRate == "50" &&
               swspNow == "always",
               "Test 30: Stop(rng30) did not restore user's original THK/Crit/Sweetspot config!");
    }

    // --- Scenario B: Legacy empty-[rng] tape resets to vanilla during PLAY and restores user preset on STOP ---
    {
        FILE* lf = nullptr;
        EXPECT(fopen_s(&lf, "build\\test_tas_engine_tmp\\tas\\legacy30.mtas", "wb") == 0 && lf != nullptr,
               "Test 30: failed to create legacy30.mtas");
        const char* kLegacy =
            "[meta]\nformat_version = 1\nquest_id = 66845\nfps = 60.0000\n\n"
            "[rng]\nmaster_seed = 0x1\nthk_preset = \"\"\ncrit_mode = \"\"\ncrit_rate = \"auto\"\n\n"
            "[inputs]\n    3 | NONE             | L(0,0)             | =          | =\n";
        std::fwrite(kLegacy, 1U, std::strlen(kLegacy), lf);
        std::fclose(lf);
    }
    EXPECT(eng.StartPlay("legacy30", false), "Test 30: StartPlay(legacy30) failed");
    callMainTick(mhMainPtr);
    {
        std::string swspNow;
        tas::SweetspotStats swspSt{};
        eng.GetSweetspotSnapshot(swspNow, swspSt);
        EXPECT(g_mockSvc30.thkPreset.empty() && g_mockSvc30.thkBody.empty() && g_mockSvc30.thkCustomCmds.empty() &&
               g_mockSvc30.critMode == "vanilla" && g_mockSvc30.critRate == "auto" &&
               swspNow == "vanilla",
               "Test 30: Legacy empty-[rng] tape MUST reset THK/Crit/Sweetspot to vanilla during playback!");
    }
    EXPECT(eng.Stop(), "Test 30: Stop(legacy30) failed");
    callMainTick(mhMainPtr);
    {
        std::string swspNow;
        tas::SweetspotStats swspSt{};
        eng.GetSweetspotSnapshot(swspNow, swspSt);
        EXPECT(g_mockSvc30.thkPreset == "user_base" && g_mockSvc30.critMode == "bag 10" && swspNow == "always",
               "Test 30: Stop(legacy30) did not restore user's original config!");
    }

    // --- Scenario C: Disk-only THK preset SHA-256 mismatch warning ---
    {
        FILE* sf = nullptr;
        EXPECT(fopen_s(&sf, "build\\test_tas_engine_tmp\\tas\\sha30.mtas", "wb") == 0 && sf != nullptr,
               "Test 30: failed to create sha30.mtas");
        const char* kShaTape =
            "[meta]\nformat_version = 1\nquest_id = 66845\nfps = 60.0000\n\n"
            "[rng]\nmaster_seed = 0x1\nthk_preset = \"disk_only\"\n"
            "thk_preset_sha256 = \"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"\n"
            "crit_mode = \"vanilla\"\ncrit_rate = \"auto\"\n\n"
            "[inputs]\n    2 | NONE             | L(0,0)             | =          | =\n";
        std::fwrite(kShaTape, 1U, std::strlen(kShaTape), sf);
        std::fclose(sf);
    }
    g_mockSvc30.diskLoadPresetName = "disk_only";
    g_mockSvc30.diskLoadReturnSha  = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
    g_mockSvc30.asyncChats.clear();
    EXPECT(eng.StartPlay("sha30", false), "Test 30: StartPlay(sha30) failed");
    callMainTick(mhMainPtr);
    bool sawShaWarn = false;
    for (const auto& line : g_mockSvc30.asyncChats) {
        if (line.find("SHA-256 mismatch") != std::string::npos) {
            sawShaWarn = true;
            break;
        }
    }
    EXPECT(sawShaWarn, "Test 30: Expected chat warning on disk THK preset SHA-256 mismatch!");
    EXPECT(eng.Stop(), "Test 30: Stop(sha30) failed");
    callMainTick(mhMainPtr);
    EXPECT(g_mockSvc30.thkPreset == "user_base" && g_mockSvc30.critMode == "bag 10",
           "Test 30: Stop(sha30) did not restore user config!");

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rng30.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rng30.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\legacy30.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\sha30.mtas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #282 Mock mhw.thk/mhw.crit/sweetspot capture -> play apply -> legacy reset -> SHA warn -> stop restore verified!\n");
    return true;
}

// ---- Test 31: Phase 1A Condition-Gated Stepping Parser & Evaluator ----

bool Test_ConditionGatedStepping() {
    std::printf("[TEST 31] Condition-Gated Stepping parser & 11-predicate evaluator...\n");
    tas::TasCondStepSpec spec{};
    std::string err;

    // Parser checks
    const char* aCharge[] = { "charge", "3", "240" };
    EXPECT(tas::ParseCondStepArgs(3, aCharge, spec, &err) &&
           spec.kind == tas::TasCondStepKind::GsChargeLevel &&
           spec.param == 3U && spec.maxFrames == 240U,
           "Test 31: ParseCondStepArgs(charge 3 240) failed: %s", err.c_str());

    const char* aOc[] = { "overcharge", "4" };
    EXPECT(tas::ParseCondStepArgs(2, aOc, spec, &err) &&
           spec.kind == tas::TasCondStepKind::GsOverchargeMargin &&
           spec.param == 4U && spec.maxFrames == 600U,
           "Test 31: ParseCondStepArgs(overcharge 4) failed");

    const char* aBad[] = { "charge", "9" };
    EXPECT(!tas::ParseCondStepArgs(2, aBad, spec, &err),
           "Test 31: invalid charge level 9 should fail");

    // 1. GsChargeLevel
    tas::TasTelemetrySnapshot s0{}, s1{}, s2{};
    s0.hasPlayer = 1U; s0.hasGsWeapon = 1U; s0.gsChargeLevel = 1; s0.frame = 10U;
    s1 = s0; s1.gsChargeLevel = 2; s1.frame = 11U;
    s2 = s0; s2.gsChargeLevel = 3; s2.gsChargeTimer = 1.8f; s2.gsOverchargeTime = 2.2f; s2.frame = 12U;
    spec = tas::TasCondStepSpec{};
    spec.kind = tas::TasCondStepKind::GsChargeLevel; spec.param = 3U; spec.maxFrames = 100U;
    auto r = tas::EvaluateCondStep(spec, s0, s0, s1, false, 1U);
    EXPECT(!r.triggered && !r.timedOut, "Test 31: Lv2 should not trigger Lv3");
    r = tas::EvaluateCondStep(spec, s0, s1, s2, false, 2U);
    EXPECT(r.triggered && !r.timedOut, "Test 31: Lv3 should trigger");

    // 2. GsOverchargeMargin
    spec.kind = tas::TasCondStepKind::GsOverchargeMargin; spec.param = 3U;
    s2.gsChargeTimer = 2.16f; s2.gsOverchargeTime = 2.20f; // 2.4F remaining <= 3F
    r = tas::EvaluateCondStep(spec, s0, s1, s2, false, 3U);
    EXPECT(r.triggered, "Test 31: overcharge margin <= 3F should trigger");

    // 3. CancelWindowOpen rising edge when started already open
    spec.kind = tas::TasCondStepKind::CancelWindowOpen; spec.param = 0U;
    s0.cancelOpen = 1U; s1.cancelOpen = 0U; s2.cancelOpen = 1U;
    r = tas::EvaluateCondStep(spec, s0, s0, s0, false, 1U);
    EXPECT(!r.triggered, "Test 31: CancelWindowOpen should wait for rising edge if started open");
    r = tas::EvaluateCondStep(spec, s0, s1, s2, false, 2U);
    EXPECT(r.triggered, "Test 31: CancelWindowOpen rising edge should trigger");

    // 4. HitstopEnter & HitstopExit
    spec.kind = tas::TasCondStepKind::HitstopEnter;
    s0.hitstopState = -1; s0.hitstopRemainingFrames = 0.0f;
    s1.hitstopState = 1;  s1.hitstopRemainingFrames = 6.0f;
    s2.hitstopState = -1; s2.hitstopRemainingFrames = 0.0f;
    r = tas::EvaluateCondStep(spec, s0, s0, s1, false, 1U);
    EXPECT(r.triggered, "Test 31: HitstopEnter should trigger");
    spec.kind = tas::TasCondStepKind::HitstopExit;
    r = tas::EvaluateCondStep(spec, s0, s0, s0, false, 1U);
    EXPECT(!r.triggered, "Test 31: HitstopExit should not fire before entering hitstop");
    r = tas::EvaluateCondStep(spec, s0, s1, s2, true, 5U);
    EXPECT(r.triggered, "Test 31: HitstopExit should fire on first post-hitstop frame");

    // 5. Fatalis EmActionChange, EmHeadFlinch, EmHeadBreak, EmPhaseChange & timeout
    s0.hasFatalis = 1U; s0.emActId = 100; s0.emHeadFlinchMaxHp = 4500.0f; s0.emHeadFlinchCurHp = 500.0f; s0.emHeadBreakCount = 0; s0.emPhase = 0;
    s1 = s0; s1.emActId = 136; s1.emHeadFlinchCurHp = 4500.0f; s1.emHeadBreakCount = 1; s1.emPhase = 1;
    spec.kind = tas::TasCondStepKind::EmActionChange; spec.param = 0U;
    EXPECT(tas::EvaluateCondStep(spec, s0, s0, s1, false, 1U).triggered, "Test 31: EmActionChange failed");
    spec.kind = tas::TasCondStepKind::EmHeadFlinch;
    EXPECT(tas::EvaluateCondStep(spec, s0, s0, s1, false, 1U).triggered, "Test 31: EmHeadFlinch failed");
    spec.kind = tas::TasCondStepKind::EmHeadBreak;
    EXPECT(tas::EvaluateCondStep(spec, s0, s0, s1, false, 1U).triggered, "Test 31: EmHeadBreak failed");
    spec.kind = tas::TasCondStepKind::EmPhaseChange;
    EXPECT(tas::EvaluateCondStep(spec, s0, s0, s1, false, 1U).triggered, "Test 31: EmPhaseChange failed");

    spec.kind = tas::TasCondStepKind::EmHeadBreak; spec.maxFrames = 5U;
    r = tas::EvaluateCondStep(spec, s0, s0, s0, false, 5U);
    EXPECT(!r.triggered && r.timedOut, "Test 31: safety maxFrames timeout failed");

    std::printf("[PASS] Condition-Gated Stepping parser & all predicates verified!\n");
    return true;
}

// ---- Test 32: PagedFrameBuffer Hot-Edit (Insert / Delete / Truncate) ----

bool Test_PagedFrameBufferHotEdit() {
    std::printf("[TEST 32] PagedFrameBuffer insertFrames / deleteFrames / truncate...\n");
    tas::PagedFrameBuffer buf;
    for (std::uint32_t i = 0U; i < 10U; ++i) {
        tas::TasFrame f{};
        f.pad[0].on = 100U + i;
        EXPECT(buf.pushBack(f), "Test 32: pushBack failed");
    }
    EXPECT(buf.size() == 10U, "Test 32: initial size != 10");

    // Insert 3 frames at index 4
    tas::TasFrame ins[3]{};
    ins[0].pad[0].on = 900U;
    ins[1].pad[0].on = 901U;
    ins[2].pad[0].on = 902U;
    EXPECT(buf.insertFrames(4U, 3U, ins) && buf.size() == 13U, "Test 32: insertFrames failed");
    EXPECT(buf[3].pad[0].on == 103U && buf[4].pad[0].on == 900U &&
           buf[6].pad[0].on == 902U && buf[7].pad[0].on == 104U &&
           buf[12].pad[0].on == 109U,
           "Test 32: insertFrames shifted content mismatch");

    // Delete 2 frames at index 5 (removes 901, 902)
    EXPECT(buf.deleteFrames(5U, 2U) && buf.size() == 11U, "Test 32: deleteFrames failed");
    EXPECT(buf[4].pad[0].on == 900U && buf[5].pad[0].on == 104U && buf[10].pad[0].on == 109U,
           "Test 32: deleteFrames shifted content mismatch");

    // Truncate to 6 frames
    EXPECT(buf.truncate(6U) && buf.size() == 6U, "Test 32: truncate failed");
    EXPECT(!buf.truncate(9U), "Test 32: truncate > size should fail");
    EXPECT(buf[5].pad[0].on == 104U, "Test 32: post-truncate tail mismatch");

    std::printf("[PASS] PagedFrameBuffer hot-edit insert/delete/truncate verified!\n");
    return true;
}
