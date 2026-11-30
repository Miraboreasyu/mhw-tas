// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 21
// ============================================================================
#include "test_common.h"

// ---- Test 42: Granular PlMotionInput Cancel/PreBuf Windows, Accurate Hitstop & Fatalis Head Flinch/Break,
//               and Configurable Fixed Deterministic 90 FPS (Engine, Camera dt-ring, .mtas, INI & IPC) ----

bool Test42_PartsAB() {
    // --- Part A: Pure `DecodePlMotionInputMasks` bit-table & slot selection verification ---
    {
        std::uint32_t flags[2][8]{};
        std::uint32_t exec = 0U, buf = 0U;

        // Empty -> zero masks
        tas::DecodePlMotionInputMasks(flags, 0U, exec, buf);
        EXPECT(exec == 0U && buf == 0U, "Test 42(A): Empty PlMotionInput should decode to 0");

        // Slot 0: ChargeY pre-buf (bit 16) vs exec (bit 17), TackleB pre-buf (bit 30 / 0x1E) vs exec (bit 31 / 0x1F)
        flags[0][0] = (1U << 16) | (1U << 31);
        tas::DecodePlMotionInputMasks(flags, 0U, exec, buf);
        EXPECT(buf == tas::kCancelMaskChargeY && exec == tas::kCancelMaskTackleB,
               "Test 42(A): ChargeY buf (bit16) / TackleB exec (bit31) mismatch (exec=0x%X buf=0x%X)", exec, buf);

        // Slot 0: RollA (buf bit8, exec bit9), Slinger (buf 0xD0 = w6<<16, exec 0xD1 = w6<<17),
        // GuardRT (buf bit44 = w1<<12, exec bit45 = w1<<13), SheatheRB (buf bit2, exec bit3),
        // YB (buf bit58 = w1<<26, exec bit65 = w2<<1), Move (buf bit4, exec bit5)
        std::memset(flags, 0, sizeof(flags));
        flags[0][0] = (1U << 8) | (1U << 3) | (1U << 5);
        flags[0][1] = (1U << 13) | (1U << 26);
        flags[0][2] = (1U << 1);
        flags[0][6] = (1U << 16); // Slinger PreBuf 0xD0
        tas::DecodePlMotionInputMasks(flags, 0U, exec, buf);
        EXPECT(exec == (tas::kCancelMaskSheatheRB | tas::kCancelMaskMove | tas::kCancelMaskGuardRT | tas::kCancelMaskYB) &&
               buf  == (tas::kCancelMaskRollA | tas::kCancelMaskYB | tas::kCancelMaskSlinger),
               "Test 42(A): Granular multi-category decode mismatch (exec=0x%X buf=0x%X)", exec, buf);

        // GS-direct flags (PlMotionInput[0] bit 0xD2 = ChargeTurn w6<<18, bit 0xCC = ChargeHold w6<<12)
        // MUST NOT count toward `kCancelMaskAllCombat`, and still read from slot 0 when commandRestrictFlag == 1!
        std::memset(flags, 0, sizeof(flags));
        flags[0][6] = (1U << 18) | (1U << 12);
        flags[1][0] = (1U << 17); // ChargeY exec on restricted track [1]
        tas::DecodePlMotionInputMasks(flags, 0U, exec, buf);
        EXPECT(exec == (tas::kCancelMaskChargeTurn | tas::kCancelMaskChargeHold) &&
               (exec & tas::kCancelMaskAllCombat) == 0U && buf == 0U,
               "Test 42(A): GS-direct Aim/Hold flags must NOT pollute kCancelMaskAllCombat (exec=0x%X)", exec);
        tas::DecodePlMotionInputMasks(flags, 1U, exec, buf);
        EXPECT((exec & tas::kCancelMaskChargeY) != 0U &&
               (exec & tas::kCancelMaskChargeTurn) != 0U &&
               (exec & tas::kCancelMaskChargeHold) != 0U,
               "Test 42(A): commandRestrictFlag=1 failed to select slot 1 while keeping GS-direct slot 0 flags (exec=0x%X)", exec);

        // Wildcard bits: 0xCA (w6<<10) = all buf, 0xCB (w6<<11) = all exec
        std::memset(flags, 0, sizeof(flags));
        flags[0][6] = (1U << 10) | (1U << 11);
        tas::DecodePlMotionInputMasks(flags, 0U, exec, buf);
        EXPECT((exec & tas::kCancelMaskAllCombat) == tas::kCancelMaskAllCombat &&
               (exec & tas::kCancelMaskWildcard) != 0U &&
               (buf  & tas::kCancelMaskAllCombat) == tas::kCancelMaskAllCombat &&
               (buf  & tas::kCancelMaskWildcard) != 0U,
               "Test 42(A): Wildcards 0xCA/0xCB did not expand to kCancelMaskAllCombat");
    }

    // --- Part B: Granular `CancelWindowOpen` CLI parsing, rising-edge eval & 90 FPS `GsOverchargeMargin` ---
    {
        tas::TasCondStepSpec spec{};
        std::string err;
        const char* aLegacyMax[] = { "cancel", "120" };
        EXPECT(tas::ParseCondStepArgs(2, aLegacyMax, spec, &err) &&
               spec.kind == tas::TasCondStepKind::CancelWindowOpen &&
               spec.param == static_cast<std::uint32_t>(tas::TasCancelStepFilter::AnyExec) &&
               spec.maxFrames == 120U,
               "Test 42(B): Backwards-compatible `cancel 120` parse failed: %s", err.c_str());

        const char* aChgBuf[] = { "cancel", "charge_buf", "240" };
        EXPECT(tas::ParseCondStepArgs(3, aChgBuf, spec, &err) &&
               spec.kind == tas::TasCondStepKind::CancelWindowOpen &&
               spec.param == static_cast<std::uint32_t>(tas::TasCancelStepFilter::ChargeYBuf) &&
               spec.maxFrames == 240U,
               "Test 42(B): `cancel charge_buf 240` parse failed: %s", err.c_str());

        const char* aTackle[] = { "cancel", "tackle" };
        EXPECT(tas::ParseCondStepArgs(2, aTackle, spec, &err) &&
               spec.param == static_cast<std::uint32_t>(tas::TasCancelStepFilter::TackleB),
               "Test 42(B): `cancel tackle` parse failed");

        const char* aBad[] = { "cancel", "not_a_real_filter" };
        EXPECT(!tas::ParseCondStepArgs(2, aBad, spec, &err),
               "Test 42(B): Unknown cancel filter token should be rejected");

        // Granular rising-edge: RollA already open at start, ChargeYBuf opens on F1, ChargeY Exec opens on F2
        tas::TasTelemetrySnapshot s0{}, s1{}, s2{};
        s0.hasPlayer = 1U; s0.frame = 10U; s0.cancelExecMask = tas::kCancelMaskRollA; s0.cancelOpen = 1U;
        s1 = s0; s1.frame = 11U; s1.cancelBufMask = tas::kCancelMaskChargeY;
        s2 = s1; s2.frame = 12U; s2.cancelExecMask |= tas::kCancelMaskChargeY;

        tas::TasCondStepSpec spRoll{};
        spRoll.kind = tas::TasCondStepKind::CancelWindowOpen;
        spRoll.param = static_cast<std::uint32_t>(tas::TasCancelStepFilter::RollA);
        EXPECT(!tas::EvaluateCondStep(spRoll, s0, s0, s1, false, 1U).triggered,
               "Test 42(B): RollA already open at start should NOT trigger on F1");

        tas::TasCondStepSpec spChgBuf{};
        spChgBuf.kind = tas::TasCondStepKind::CancelWindowOpen;
        spChgBuf.param = static_cast<std::uint32_t>(tas::TasCancelStepFilter::ChargeYBuf);
        EXPECT(tas::EvaluateCondStep(spChgBuf, s0, s0, s1, false, 1U).triggered,
               "Test 42(B): ChargeYBuf should trigger cleanly on F1 even while RollA was already open");

        tas::TasCondStepSpec spChgExec{};
        spChgExec.kind = tas::TasCondStepKind::CancelWindowOpen;
        spChgExec.param = static_cast<std::uint32_t>(tas::TasCancelStepFilter::ChargeY);
        EXPECT(!tas::EvaluateCondStep(spChgExec, s0, s0, s1, false, 1U).triggered &&
               tas::EvaluateCondStep(spChgExec, s0, s1, s2, false, 2U).triggered,
               "Test 42(B): ChargeY Exec must wait for Exec bit on F2 (not trigger on PreBuf F1)");

        // GsOverchargeMargin FPS scaling: 0.05s remaining = 3.0F @ 60FPS, 4.5F @ 90FPS
        tas::TasTelemetrySnapshot oc0{}, oc1{};
        oc0.hasPlayer = 1U; oc0.hasGsWeapon = 1U; oc0.gsChargeLevel = 3; oc0.gsChargeTimer = 1.90f; oc0.gsOverchargeTime = 2.20f;
        oc1 = oc0; oc1.gsChargeTimer = 2.15f; // 0.05s left
        tas::TasCondStepSpec spOc3{};
        spOc3.kind = tas::TasCondStepKind::GsOverchargeMargin; spOc3.param = 3U; spOc3.maxFrames = 100U;
        EXPECT(tas::EvaluateCondStep(spOc3, oc0, oc0, oc1, false, 1U, 60.0f).triggered,
               "Test 42(B): 0.05s margin should trigger <=3F at 60 FPS");
        EXPECT(!tas::EvaluateCondStep(spOc3, oc0, oc0, oc1, false, 1U, 90.0f).triggered,
               "Test 42(B): 0.05s (=4.5F @ 90 FPS) must NOT trigger <=3F at 90 FPS");
        spOc3.param = 5U;
        EXPECT(tas::EvaluateCondStep(spOc3, oc0, oc0, oc1, false, 1U, 90.0f).triggered,
               "Test 42(B): 0.05s (=4.5F @ 90 FPS) should trigger <=5F at 90 FPS");
    }

    return true;
}

bool Test42_PartD(std::uintptr_t emPtr, std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uintptr_t sEnemyPtr) {
    // --- Part D: Universal Monster Part Flinch & True `DamageBreakParts` (Main + Sub-Part + Non-Fatalis) ---
    {
        const std::uintptr_t dmgChk = emPtr + tas::addr::kOffEmDamageCheck;

        // D1a: Fatalis (`0x65`) Main `DamageGroupParam` + Multi-Flinch Main `DamageBreakParts` (`3 * 4500 = 13500`),
        //      while IGNORING `DamageSubPart` `subPartId == 0` (1000-HP artillery/siege topple with `breakId = -1`)!
        *reinterpret_cast<std::uint64_t*>(dmgChk + tas::addr::kOffEmDmgGroupCount)     = 2U;
        *reinterpret_cast<std::uint64_t*>(dmgChk + tas::addr::kOffEmDmgMainBreakCount) = 2U;

        // Part 1 (Group 0 = Head): 4500 maxHp, 150 curHp, flinchCount=1, enabled=1 -> reqDepl=3 => 1*4500+150 = 4650 / 13500
        const std::uintptr_t g0 = dmgChk + tas::addr::kOffEmDmgGroupBase;
        *reinterpret_cast<float*>(g0 + tas::addr::kOffEmDmgPartMaxHp)        = 4500.0f;
        *reinterpret_cast<float*>(g0 + tas::addr::kOffEmDmgPartCurHp)        = 150.0f;
        *reinterpret_cast<std::int32_t*>(g0 + tas::addr::kOffEmDmgPartBreakCnt) = 1;
        *reinterpret_cast<std::uint8_t*>(g0 + tas::addr::kOffEmDmgPartEnabled)  = 1U;

        const std::uintptr_t mb0 = dmgChk + tas::addr::kOffEmDmgMainBreakBase;
        *reinterpret_cast<std::int32_t*>(mb0 + tas::addr::kOffEmDmgBreakId)      = 0;
        *reinterpret_cast<std::uint32_t*>(mb0 + tas::addr::kOffEmDmgBreakMaxCnt) = 2U;
        *reinterpret_cast<std::uint32_t*>(mb0 + tas::addr::kOffEmDmgBreakCurCnt) = 0U;
        *reinterpret_cast<std::uint32_t*>(mb0 + tas::addr::kOffEmDmgBreakReqDepl)= 3U;
        *reinterpret_cast<std::uint8_t*>(mb0 + tas::addr::kOffEmDmgBreakEnabled) = 1U;

        // Part 2 (Group 1 = Chest): 6000 maxHp, 3200 curHp, breakId=1, reqDepl=1, maxBreaks=1
        const std::uintptr_t g1 = dmgChk + tas::addr::kOffEmDmgGroupBase + tas::addr::kEmDmgGroupStride;
        *reinterpret_cast<float*>(g1 + tas::addr::kOffEmDmgPartMaxHp)        = 6000.0f;
        *reinterpret_cast<float*>(g1 + tas::addr::kOffEmDmgPartCurHp)        = 3200.0f;
        *reinterpret_cast<std::int32_t*>(g1 + tas::addr::kOffEmDmgPartBreakCnt) = 0;
        *reinterpret_cast<std::uint8_t*>(g1 + tas::addr::kOffEmDmgPartEnabled)  = 1U;

        const std::uintptr_t mb1 = dmgChk + tas::addr::kOffEmDmgMainBreakBase + tas::addr::kEmDmgBreakEntryStride;
        *reinterpret_cast<std::int32_t*>(mb1 + tas::addr::kOffEmDmgBreakId)      = 1;
        *reinterpret_cast<std::uint32_t*>(mb1 + tas::addr::kOffEmDmgBreakMaxCnt) = 1U;
        *reinterpret_cast<std::uint32_t*>(mb1 + tas::addr::kOffEmDmgBreakCurCnt) = 0U;
        *reinterpret_cast<std::uint32_t*>(mb1 + tas::addr::kOffEmDmgBreakReqDepl)= 1U;
        *reinterpret_cast<std::uint8_t*>(mb1 + tas::addr::kOffEmDmgBreakEnabled) = 1U;

        // Decoy Sub-Part Tier 0 Slot 0: `subPartId == 0`, `1000 HP` (Fatalis siege/artillery topple!) with `breakId == -1`
        *reinterpret_cast<std::uint64_t*>(dmgChk + tas::addr::kOffEmDmgPartTierCount)     = 1U;
        *reinterpret_cast<std::uint64_t*>(dmgChk + tas::addr::kOffEmDmgSubBreakTierCount) = 1U;
        const std::uintptr_t sp00 = dmgChk + tas::addr::kOffEmDmgPartTierBase;
        *reinterpret_cast<std::int32_t*>(sp00 + tas::addr::kOffEmDmgPartBaseGrp) = 0;
        *reinterpret_cast<float*>(sp00 + tas::addr::kOffEmDmgPartMaxHp)          = 1000.0f;
        *reinterpret_cast<float*>(sp00 + tas::addr::kOffEmDmgPartCurHp)          = 1000.0f;
        *reinterpret_cast<std::uint8_t*>(sp00 + tas::addr::kOffEmDmgPartEnabled) = 1U;
        const std::uintptr_t sb00 = dmgChk + tas::addr::kOffEmDmgSubBreakTierBase;
        *reinterpret_cast<std::int32_t*>(sb00 + tas::addr::kOffEmDmgBreakId)     = -1;
        *reinterpret_cast<std::uint8_t*>(sb00 + tas::addr::kOffEmDmgBreakEnabled)= 0U;

        *reinterpret_cast<std::int32_t*>(emPtr + tas::addr::kOffEmPartsBreakCounts + 0U) = 0;
        *reinterpret_cast<std::int32_t*>(emPtr + tas::addr::kOffEmPartsBreakCounts + 4U) = 0;
        *reinterpret_cast<std::int32_t*>(emPtr + tas::addr::kOffEm013ExtraBreakCarry)    = 1234;

        tas::TasTelemetrySnapshot emMain{};
        EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 9U, 0U, 0U, emMain, 90.0f), "Test 42(D1a): Collect emMain failed");
        EXPECT(emMain.hasMonster == 1U && emMain.hasFatalis == 1U &&
               emMain.emPartFlinchCount == 2U && emMain.emPartBreakCount == 2U &&
               std::fabs(emMain.emPartsBreak[0].maxHp - 13500.0f) < 1e-3f &&
               std::fabs(emMain.emPartsBreak[0].curHp - 4650.0f) < 1e-3f &&
               emMain.emPartsBreak[0].reqDepl == 3U && emMain.emPartsBreak[0].isSubPart == 0U &&
               std::fabs(emMain.emHeadBreakMaxHp - 13500.0f) < 1e-3f &&
               std::fabs(emMain.emHeadBreakCurHp - 4650.0f) < 1e-3f &&
               std::fabs(emMain.emPartsBreak[1].maxHp - 6000.0f) < 1e-3f &&
               std::fabs(emMain.emPartsBreak[1].curHp - 3200.0f) < 1e-3f,
               "Test 42(D1a): Main multi-flinch DamageBreakParts mismatch (cnt=%u brk0=%.0f/%.0f brk1=%.0f/%.0f)",
               static_cast<unsigned>(emMain.emPartBreakCount),
               emMain.emPartsBreak[0].curHp, emMain.emPartsBreak[0].maxHp,
               emMain.emPartsBreak[1].curHp, emMain.emPartsBreak[1].maxHp);

        // D1b: Sub-Part `DamageBreakParts` (tier 1 slot 0: `breakId = 0`, `1 * 13500`, `curHp = 8250`, break 1/2)
        *reinterpret_cast<std::uint8_t*>(mb0 + tas::addr::kOffEmDmgBreakEnabled) = 0U;
        *reinterpret_cast<std::int32_t*>(mb0 + tas::addr::kOffEmDmgBreakId)      = -1;
        *reinterpret_cast<std::int32_t*>(emPtr + tas::addr::kOffEmPartsBreakCounts + 0U) = 1;
        *reinterpret_cast<std::uint64_t*>(dmgChk + tas::addr::kOffEmDmgPartTierCount + tas::addr::kEmDmgPartTierStride) = 1U;
        *reinterpret_cast<std::uint64_t*>(dmgChk + tas::addr::kOffEmDmgSubBreakTierCount + tas::addr::kEmDmgSubBreakTierStride) = 1U;
        const std::uintptr_t sp10 = dmgChk + tas::addr::kOffEmDmgPartTierBase + tas::addr::kEmDmgPartTierStride;
        *reinterpret_cast<std::int32_t*>(sp10 + tas::addr::kOffEmDmgPartBaseGrp)  = 0;
        *reinterpret_cast<float*>(sp10 + tas::addr::kOffEmDmgPartMaxHp)           = 13500.0f;
        *reinterpret_cast<float*>(sp10 + tas::addr::kOffEmDmgPartCurHp)           = 8250.0f;
        *reinterpret_cast<std::int32_t*>(sp10 + tas::addr::kOffEmDmgPartBreakCnt) = 0;
        *reinterpret_cast<std::uint8_t*>(sp10 + tas::addr::kOffEmDmgPartEnabled)  = 1U;
        const std::uintptr_t sb10 = dmgChk + tas::addr::kOffEmDmgSubBreakTierBase + tas::addr::kEmDmgSubBreakTierStride;
        *reinterpret_cast<std::int32_t*>(sb10 + tas::addr::kOffEmDmgBreakId)      = 0;
        *reinterpret_cast<std::uint32_t*>(sb10 + tas::addr::kOffEmDmgBreakMaxCnt) = 2U;
        *reinterpret_cast<std::uint32_t*>(sb10 + tas::addr::kOffEmDmgBreakCurCnt) = 1U;
        *reinterpret_cast<std::uint32_t*>(sb10 + tas::addr::kOffEmDmgBreakReqDepl)= 1U;
        *reinterpret_cast<std::uint8_t*>(sb10 + tas::addr::kOffEmDmgBreakEnabled) = 1U;

        tas::TasTelemetrySnapshot emS0{}, emS1{}, emS2{};
        EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 10U, 0U, 0U, emS0, 90.0f), "Test 42(D1b): Collect emS0 failed");
        EXPECT(emS0.hasFatalis == 1U &&
               emS0.emHeadFlinchCount == 1 &&
               emS0.emHeadBreakCount == 1 &&
               emS0.emPartsBreak[0].isSubPart == 1U &&
               emS0.emPartsBreak[0].breakCount == 1U && emS0.emPartsBreak[0].maxBreaks == 2U &&
               std::fabs(emS0.emHeadBreakMaxHp - 13500.0f) < 1e-3f &&
               std::fabs(emS0.emHeadBreakCurHp - 8250.0f) < 1e-3f &&
               std::fabs(emS0.emHeadBreakExtraCarry - 1234.0f) < 1e-3f,
               "Test 42(D1b): Sub-part Fatalis head telemetry mismatch (flinchCnt=%d brk=%d hp=%.0f/%.0f carry=%.0f)",
               emS0.emHeadFlinchCount, emS0.emHeadBreakCount,
               emS0.emHeadBreakCurHp, emS0.emHeadBreakMaxHp, emS0.emHeadBreakExtraCarry);

        // Unflinchable action clamps curHp to 0.0f while flinchCount stays 1 -> MUST NOT trigger EmHeadFlinch!
        *reinterpret_cast<float*>(emPtr + tas::addr::kOffEmHeadFlinchCurHp) = 0.0f;
        EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 11U, 0U, 0U, emS1, 90.0f), "Test 42(D1b): Collect emS1 failed");
        tas::TasCondStepSpec spFlinch{}; spFlinch.kind = tas::TasCondStepKind::EmHeadFlinch; spFlinch.param = 0U;
        EXPECT(!tas::EvaluateCondStep(spFlinch, emS0, emS0, emS1, false, 1U).triggered,
               "Test 42(D1b): Clamped curHp=0 during unflinchable action MUST NOT false-trigger EmHeadFlinch!");

        // Actual head flinch fires -> flinchCount 1->2, curHp resets to 4500; and head break 1->2
        *reinterpret_cast<std::int32_t*>(emPtr + tas::addr::kOffEmHeadFlinchCount) = 2;
        *reinterpret_cast<float*>(emPtr + tas::addr::kOffEmHeadFlinchCurHp)        = 4500.0f;
        *reinterpret_cast<std::int32_t*>(emPtr + tas::addr::kOffEmHeadBreakCount)  = 2;
        *reinterpret_cast<std::uint32_t*>(sb10 + tas::addr::kOffEmDmgBreakCurCnt)  = 2U;
        EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 12U, 0U, 0U, emS2, 90.0f), "Test 42(D1b): Collect emS2 failed");
        EXPECT(emS2.emPartsBreak[0].exhausted == 1U && emS2.emPartsBreak[0].curHp == 0.0f,
               "Test 42(D1b): Exhausted 2/2 head break should report exhausted=1 and curHp=0");
        EXPECT(tas::EvaluateCondStep(spFlinch, emS0, emS1, emS2, false, 2U).triggered,
               "Test 42(D1b): EmHeadFlinch should trigger when flinchCount increments 1->2");
        tas::TasCondStepSpec spBrk{}; spBrk.kind = tas::TasCondStepKind::EmHeadBreak; spBrk.param = 0U;
        EXPECT(tas::EvaluateCondStep(spBrk, emS0, emS1, emS2, false, 2U).triggered,
               "Test 42(D1b): EmHeadBreak should trigger when breakCount increments 1->2");

        // D2: Universal Non-Fatalis Large Monster (`mEmId = 90`) + Small Monster (`mEmId = 3`) filtering
        //     + Safe sizing (`0x1E000`, < Fatalis `0x20930`!) + Part-Indexed `StepUntil` CLI/Evaluator!
        {
            const std::uintptr_t clsPage = (exeBase + tas::addr::kRvaMonsterClassTable) & ~0xFFFULL;
            EXPECT(::VirtualAlloc(reinterpret_cast<void*>(clsPage), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
                   "Test 42(D2): commit monster class table page failed");
            auto* clsTbl = reinterpret_cast<std::uint32_t*>(exeBase + tas::addr::kRvaMonsterClassTable);
            clsTbl[tas::addr::kMonsterIdFatalis] = 2U; // Elder Dragon
            clsTbl[90U]                          = 2U; // Non-Fatalis Elder Dragon (e.g. Velkhana)
            clsTbl[3U]                           = 0U; // Small monster -> MUST be skipped!

            alignas(16) std::vector<std::uint8_t> smallAi(0x200U, 0U);
            alignas(16) std::vector<std::uint8_t> smallEm(0x1E000U, 0U);
            alignas(16) std::vector<std::uint8_t> bigAi(0x200U, 0U);
            alignas(16) std::vector<std::uint8_t> bigEm(0x1E000U, 0U); // < 0x20930 to catch any Fatalis OOB read!
            alignas(16) std::vector<std::uint8_t> bigHp(0x100U, 0U);

            const auto smallAiPtr = reinterpret_cast<std::uintptr_t>(smallAi.data());
            const auto smallEmPtr = reinterpret_cast<std::uintptr_t>(smallEm.data());
            const auto bigAiPtr   = reinterpret_cast<std::uintptr_t>(bigAi.data());
            const auto bigEmPtr   = reinterpret_cast<std::uintptr_t>(bigEm.data());
            const auto bigHpPtr   = reinterpret_cast<std::uintptr_t>(bigHp.data());

            *reinterpret_cast<std::uintptr_t*>(smallAiPtr + tas::addr::kOffAiEmParent) = smallEmPtr;
            *reinterpret_cast<std::uint8_t*>(smallEmPtr + tas::addr::kOffUnitAliveFlags) = 0x0EU;
            *reinterpret_cast<std::uint32_t*>(smallEmPtr + tas::addr::kOffEmMonsterId)   = 3U;

            *reinterpret_cast<std::uintptr_t*>(bigAiPtr + tas::addr::kOffAiEmParent)   = bigEmPtr;
            *reinterpret_cast<std::uint8_t*>(bigEmPtr + tas::addr::kOffUnitAliveFlags) = 0x0EU;
            *reinterpret_cast<std::uint32_t*>(bigEmPtr + tas::addr::kOffEmMonsterId)   = 90U;
            *reinterpret_cast<std::uintptr_t*>(bigEmPtr + tas::addr::kOffEmHealthMgr)  = bigHpPtr;
            *reinterpret_cast<float*>(bigHpPtr + tas::addr::kOffHealthMax)             = 24000.0f;
            *reinterpret_cast<float*>(bigHpPtr + tas::addr::kOffHealthCur)             = 18500.0f;

            // 3 Flinch Parts (P1=1200/800, P2=2000/900, P3=1500/1500) + 2 Breakable Parts (P1 breakId=0, P3 breakId=1)
            const std::uintptr_t bDmg = bigEmPtr + tas::addr::kOffEmDamageCheck;
            *reinterpret_cast<std::uint64_t*>(bDmg + tas::addr::kOffEmDmgGroupCount)     = 3U;
            *reinterpret_cast<std::uint64_t*>(bDmg + tas::addr::kOffEmDmgMainBreakCount) = 3U;
            const float partMax[3] = { 1200.0f, 2000.0f, 1500.0f };
            const float partCur[3] = {  800.0f,  900.0f, 1500.0f };
            const std::int32_t brkIds[3] = { 0, -1, 1 };
            for (std::size_t p = 0U; p < 3U; ++p) {
                const std::uintptr_t gp = bDmg + tas::addr::kOffEmDmgGroupBase + p * tas::addr::kEmDmgGroupStride;
                *reinterpret_cast<float*>(gp + tas::addr::kOffEmDmgPartMaxHp)          = partMax[p];
                *reinterpret_cast<float*>(gp + tas::addr::kOffEmDmgPartCurHp)          = partCur[p];
                *reinterpret_cast<std::int32_t*>(gp + tas::addr::kOffEmDmgPartBreakCnt)= 0;
                *reinterpret_cast<std::uint8_t*>(gp + tas::addr::kOffEmDmgPartEnabled) = 1U;

                const std::uintptr_t bp = bDmg + tas::addr::kOffEmDmgMainBreakBase + p * tas::addr::kEmDmgBreakEntryStride;
                *reinterpret_cast<std::int32_t*>(bp + tas::addr::kOffEmDmgBreakId)      = brkIds[p];
                *reinterpret_cast<std::uint32_t*>(bp + tas::addr::kOffEmDmgBreakMaxCnt) = (brkIds[p] >= 0) ? 1U : 0U;
                *reinterpret_cast<std::uint32_t*>(bp + tas::addr::kOffEmDmgBreakCurCnt) = 0U;
                *reinterpret_cast<std::uint32_t*>(bp + tas::addr::kOffEmDmgBreakReqDepl)= 1U;
                *reinterpret_cast<std::uint8_t*>(bp + tas::addr::kOffEmDmgBreakEnabled) = (brkIds[p] >= 0) ? 1U : 0U;
            }

            // Temporarily put Small Monster in slot 0 and Monster #90 in slot 1 of `sEnemy`
            const std::uintptr_t origSlot0 = *reinterpret_cast<std::uintptr_t*>(sEnemyPtr + tas::addr::kOffSEnemyList);
            *reinterpret_cast<std::uintptr_t*>(sEnemyPtr + tas::addr::kOffSEnemyList)      = smallAiPtr;
            *reinterpret_cast<std::uintptr_t*>(sEnemyPtr + tas::addr::kOffSEnemyList + 8U) = bigAiPtr;

            tas::TasTelemetrySnapshot u0{}, u1{};
            EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 20U, 0U, 0U, u0, 90.0f), "Test 42(D2): Collect u0 failed");
            EXPECT(u0.hasMonster == 1U && u0.hasFatalis == 0U && u0.emMonsterId == 90U && u0.emPhase == -1 &&
                   std::fabs(u0.emCurHp - 18500.0f) < 1e-3f &&
                   u0.emPartFlinchCount == 3U && u0.emPartBreakCount == 2U &&
                   std::fabs(u0.emPartsFlinch[1].curHp - 900.0f) < 1e-3f &&
                   u0.emPartsBreak[1].breakId == 1 && u0.emPartsBreak[1].groupIdx == 2 &&
                   std::fabs(u0.emPartsBreak[1].maxHp - 1500.0f) < 1e-3f,
                   "Test 42(D2): Universal monster telemetry mismatch (hasMon=%u id=%u fl=%u brk=%u)",
                   static_cast<unsigned>(u0.hasMonster), u0.emMonsterId,
                   static_cast<unsigned>(u0.emPartFlinchCount), static_cast<unsigned>(u0.emPartBreakCount));

            tas::TasDesyncFingerprint uFp{};
            tas::BuildFingerprintFromSnapshot(u0, uFp);
            EXPECT((uFp.flags & tas::kFpFlagHasEm013) != 0U && std::fabs(uFp.emCurHp - 18500.0f) < 1e-3f,
                   "Test 42(D2): Universal monster fingerprint should track monster HP & active flag");

            // Trigger Part 2 flinch (`group 1`) & Part 3 break (`group 2`, `breakId 1`)
            const std::uintptr_t g1Big = bDmg + tas::addr::kOffEmDmgGroupBase + 1U * tas::addr::kEmDmgGroupStride;
            *reinterpret_cast<std::int32_t*>(g1Big + tas::addr::kOffEmDmgPartBreakCnt) = 1;
            *reinterpret_cast<float*>(g1Big + tas::addr::kOffEmDmgPartCurHp)           = 2000.0f;
            const std::uintptr_t b2Big = bDmg + tas::addr::kOffEmDmgMainBreakBase + 2U * tas::addr::kEmDmgBreakEntryStride;
            *reinterpret_cast<std::uint32_t*>(b2Big + tas::addr::kOffEmDmgBreakCurCnt) = 1U;
            *reinterpret_cast<std::int32_t*>(bigEmPtr + tas::addr::kOffEmPartsBreakCounts + 4U) = 1;

            EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 21U, 0U, 0U, u1, 90.0f), "Test 42(D2): Collect u1 failed");

            // Parse CLI part selectors + evaluate part-specific vs `any` predicates!
            tas::TasCondStepSpec sp{};
            std::string pErr;
            const char* aFlAny[] = { "flinch", "300" };
            const char* aFlP2[]  = { "flinch", "p2", "250" };
            const char* aBrP3[]  = { "partbreak", "part3", "400" };
            const char* aBrAny[] = { "partbreak", "any" };
            const char* aBrBad[] = { "partbreak", "bogus" };
            EXPECT(tas::ParseCondStepArgs(2, aFlAny, sp, &pErr) && sp.param == tas::kCondPartAny && sp.maxFrames == 300U,
                   "Test 42(D2): `flinch 300` parse failed");
            EXPECT(tas::EvaluateCondStep(sp, u0, u0, u1, false, 1U).triggered,
                   "Test 42(D2): `flinch any` should trigger on Part 2 flinch");

            EXPECT(tas::ParseCondStepArgs(3, aFlP2, sp, &pErr) && sp.param == 1U && sp.maxFrames == 250U,
                   "Test 42(D2): `flinch p2 250` parse failed");
            EXPECT(tas::EvaluateCondStep(sp, u0, u0, u1, false, 1U).triggered,
                   "Test 42(D2): `flinch p2` should trigger on Part 2 flinch");
            sp.param = 0U; // Part 1 did NOT flinch!
            EXPECT(!tas::EvaluateCondStep(sp, u0, u0, u1, false, 1U).triggered,
                   "Test 42(D2): `flinch p1` must NOT trigger when only Part 2 flinched");

            EXPECT(tas::ParseCondStepArgs(3, aBrP3, sp, &pErr) && sp.param == 2U && sp.maxFrames == 400U,
                   "Test 42(D2): `partbreak part3 400` parse failed");
            EXPECT(tas::EvaluateCondStep(sp, u0, u0, u1, false, 1U).triggered,
                   "Test 42(D2): `partbreak p3` should trigger on Part 3 break");
            sp.param = 0U; // Part 1 did NOT break!
            EXPECT(!tas::EvaluateCondStep(sp, u0, u0, u1, false, 1U).triggered,
                   "Test 42(D2): `partbreak p1` must NOT trigger when only Part 3 broke");

            EXPECT(tas::ParseCondStepArgs(2, aBrAny, sp, &pErr) && sp.param == tas::kCondPartAny &&
                   tas::EvaluateCondStep(sp, u0, u0, u1, false, 1U).triggered,
                   "Test 42(D2): `partbreak any` should trigger on Part 3 break");
            EXPECT(!tas::ParseCondStepArgs(2, aBrBad, sp, &pErr),
                   "Test 42(D2): invalid partbreak selector should be rejected");

            // Restore Fatalis slot 0 in sEnemy for Part E
            *reinterpret_cast<std::uintptr_t*>(sEnemyPtr + tas::addr::kOffSEnemyList)      = origSlot0;
            *reinterpret_cast<std::uintptr_t*>(sEnemyPtr + tas::addr::kOffSEnemyList + 8U) = 0U;
        }
    }

    return true;
}
