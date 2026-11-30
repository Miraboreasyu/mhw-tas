// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Test 63: v1.0.0 Hardening & Bugfix Regressions
// ============================================================================
#include "test_common.h"
#include "tas_engine_internal.h"

#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <vector>

bool Test_V100ReleaseHardeningRegressions() {
    // 1. kHookCount == 27 and Hook #14 (sMhUnit.v50) removed
    static_assert(tas::addr::kHookCount == 27U, "Expected 27 active hooks in v1.0.0");
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        EXPECT(std::strcmp(tas::addr::kHookSpecs[i].name, "sMhUnit.v50") != 0,
               "Test 63(1): inert sMhUnit.v50 hook must not appear in kHookSpecs");
    }

    // 2. PagedFrameBuffer::setFrame bounds check
    {
        tas::PagedFrameBuffer fb;
        EXPECT(fb.resize(4U), "Test 63(2): resize failed");
        tas::TasFrame fr{};
        fr.pad[0].on = 0x1234U;
        EXPECT(fb.setFrame(2U, fr), "Test 63(2): setFrame(2) should succeed");
        EXPECT(fb.setFrame(4U, fr) && fb.size() == 5U, "Test 63(2): setFrame(4) should auto-extend size to 5");
        EXPECT(!fb.setFrame(tas::PagedFrameBuffer::kMaxFrames, fr) && !fb.setFrame(0xFFFFFFFFU, fr),
               "Test 63(2): out-of-range setFrame (>= kMaxFrames) must return false");
        tas::TasFrame got{};
        EXPECT(fb.tryGet(2U, got) && got.pad[0].on == 0x1234U,
               "Test 63(2): setFrame value mismatch");
    }

    // 3. RenderSkipController deferred parity commit + monotonic underflow guard
    {
        tas::RenderSkipController rc;
        tas::RenderSkipTickInput in{};
        in.ffMode            = tas::TasFfMode::RenderSkip;
        in.previewIntervalMs = 200U;
        in.turboActive       = true;
        in.modeAllowsSkip    = true;
        in.isActiveSimTick   = true;
        in.deferParityCommit = true;
        in.nowMs             = 100000ULL;
        rc.OnMainTick(in);
        EXPECT(!rc.ShouldSkipQueuedThisTick(), "Test 63(3): Frame 1 must be preview");

        in.nowMs = 100050ULL;
        rc.OnMainTick(in);
        EXPECT(rc.ShouldSkipQueuedThisTick() && rc.PeekParitySlotForTest(1U) == 0U,
               "Test 63(3): deferParityCommit must defer writing parity slot until CommitWriteParity");
        rc.CommitWriteParity(1U);
        EXPECT(rc.PeekParitySlotForTest(1U) == 1U,
               "Test 63(3): CommitWriteParity(1) must latch skip flag in parity slot 1");

        in.nowMs = 99000ULL;
        rc.OnMainTick(in);
        EXPECT(!rc.ShouldSkipQueuedThisTick(),
               "Test 63(3): backward timestamp must force safe preview rather than underflow-skipping");
    }

    // 4. TasIpcServer sequential client reconnect on single pipe handle + poisoned rejection
    {
        tas::TasIpcServer srv;
        auto dispatch = [](tas::TasIpcRpcInvocation& inv, void*) noexcept {
            if (inv.op == tas::TasIpcOp::GetInfo) {
                tas::TasIpcInfoData info{};
                info.pid             = 99963U;
                info.ipcVersion      = tas::kTasIpcVersion;
                info.shmVersion      = tas::kTasShmVersion;
                info.frameStructSize = sizeof(tas::TasFrame);
                std::snprintf(info.tapeName, sizeof(info.tapeName), "v100_reconn");
                inv.respData.assign(reinterpret_cast<const std::uint8_t*>(&info),
                                    reinterpret_cast<const std::uint8_t*>(&info) + sizeof(info));
                inv.respHeader.status = static_cast<std::int32_t>(tas::TasIpcStatus::Ok);
                std::snprintf(inv.respHeader.message, sizeof(inv.respHeader.message), "ok");
            }
        };
        EXPECT(srv.Start(99963U, dispatch, nullptr, "v100_reconn"), "Test 63(4): IPC Start failed");
        std::atomic<bool> stopPump{ false };
        std::thread pump([&]() {
            while (!stopPump.load(std::memory_order_acquire)) {
                (void)srv.PumpMainThreadRpc();
                ::Sleep(2U);
            }
        });
        for (int pass = 0; pass < 2; ++pass) {
            studio::StudioIpcClient cli;
            EXPECT(cli.Connect(99963U, "v100_reconn"), "Test 63(4): client connect pass %d failed (%s)", pass, cli.LastError().c_str());
            std::string pong;
            EXPECT(cli.Ping(&pong) && pong == "pong", "Test 63(4): Ping pass %d failed (got '%s')", pass, pong.c_str());
            cli.Disconnect();
            ::Sleep(30U);
        }
        stopPump.store(true, std::memory_order_release);
        pump.join();
        srv.Stop();
    }

    // 5. TasTape UTF-8/CJK filename, strict numeric rejection, CRLF [thk_preset_body], shortest-angle CAM-> lerp
    {
        ScopedTempDir dir("build\\test_v100_cjk_tmp");
        const std::string cjkPath = dir.Path() + "\\\xE6\xB5\x8B\xE8\xAF\x95_tape.mtas";
        tas::PagedFrameBuffer fb;
        fb.resize(2U);
        for (std::uint32_t i = 0U; i < 2U; ++i) {
            tas::TasFrame f{};
            f.hasCamOverride = 1U;
            f.camPitch = 10.0f;
            f.camYaw = (i == 0U) ? 175.0f : -175.0f;
            fb.setFrame(i, f);
        }
        tas::TasTapeMeta meta{};
        meta.questId = 66845U;
        meta.fps = 60.0f;
        meta.rngThkPresetBody = "line1=1\r\nline2=2";
        std::vector<tas::TasTapeMarker> mks = { { 0U, "m0" }, { 1U, "m1" } };
        std::string err;
        EXPECT(tas::SaveTapeMtas(cjkPath.c_str(), fb, meta, mks, &err),
               "Test 63(5): UTF-8 CJK SaveTapeMtas failed: %s", err.c_str());

        tas::PagedFrameBuffer fb2;
        tas::TasTapeMeta meta2{};
        std::vector<tas::TasTapeMarker> mks2;
        EXPECT(tas::LoadTapeMtas(cjkPath.c_str(), fb2, meta2, mks2, &err),
               "Test 63(5): UTF-8 CJK LoadTapeMtas failed: %s", err.c_str());
        EXPECT(meta2.rngThkPresetBody == "line1=1\nline2=2",
               "Test 63(5): [thk_preset_body] CRLF stripping failed");

        const std::string camPath = dir.Path() + "\\cam_wrap.mtas";
        std::FILE* cf = nullptr;
        EXPECT(::fopen_s(&cf, camPath.c_str(), "wb") == 0 && cf != nullptr, "Test 63(5): create cam_wrap");
        const char* camText = "[meta]\nquest_id = 1\nfps = 60\n[inputs]\n1 | NONE | = | = | CAM(10, 175)\n2 | NONE | = | = | CAM->(10, -175)\n";
        std::fwrite(camText, 1U, std::strlen(camText), cf);
        std::fclose(cf);
        tas::PagedFrameBuffer fbCam;
        EXPECT(tas::LoadTapeMtas(camPath.c_str(), fbCam, meta2, mks2, &err) && fbCam.size() == 3U,
               "Test 63(5): LoadTapeMtas cam_wrap failed: %s", err.c_str());
        tas::TasFrame f1{};
        EXPECT(fbCam.tryGet(1U, f1) && f1.hasCamOverride != 0U && std::fabs(f1.camYaw) > 170.0f,
               "Test 63(5): shortest-angle CAM-> wrap failed (yaw=%.4f)", f1.camYaw);

        const std::string badPath = dir.Path() + "\\bad_num.mtas";
        std::FILE* bf = nullptr;
        EXPECT(::fopen_s(&bf, badPath.c_str(), "wb") == 0 && bf != nullptr, "Test 63(5): create bad_num");
        const char* badText = "[meta]\nquest_id = 1\n[inputs]\n1bad | NONE | = | = | =\n";
        std::fwrite(badText, 1U, std::strlen(badText), bf);
        std::fclose(bf);
        tas::PagedFrameBuffer fbBad;
        EXPECT(!tas::LoadTapeMtas(badPath.c_str(), fbBad, meta2, mks2, &err),
               "Test 63(5): malformed frame index should be rejected");
    }

    // 6. BetterInqClient undersized Status guard & 7. EmActionChange (actSet) & 8. plAlive & 0x0EU
    {
        tas::BetterInqClient biq;
        BetterINQ_ApiV1 badApi{};
        badApi.structSize = sizeof(BetterINQ_ApiV1);
        badApi.version    = BETTERINQ_API_VERSION_1;
        badApi.Release    = [](BetterINQ_Session) -> std::int32_t { return BETTERINQ_OK; };
        badApi.GetStatus  = [](BetterINQ_Session, BetterINQ_Status* outSt) -> std::int32_t {
            if (!outSt) return BETTERINQ_ERR_INVALID_ARG;
            outSt->structSize = 8U;
            outSt->apiVersion = BETTERINQ_API_VERSION_1;
            return BETTERINQ_OK;
        };
        biq.AttachCustomApiForTest(badApi, 1ULL);
        BetterINQ_Status st{};
        EXPECT(!biq.GetStatus(st), "Test 63(6): BetterInqClient::GetStatus must reject undersized structSize");
        biq.Shutdown();

        tas::TasTelemetrySnapshot s0{}, s1{}, s2{};
        s1.hasMonster = 1U; s1.emActId = 10U; s1.emActSet = 1U;
        s2.hasMonster = 1U; s2.emActId = 10U; s2.emActSet = 2U;
        tas::TasCondStepSpec sp{};
        sp.kind = tas::TasCondStepKind::EmActionChange;
        EXPECT(!tas::EvaluateCondStep(sp, s0, s0, s1, false, 1U).triggered,
               "Test 63(7): initial appear must not false-trigger EmActionChange");
        EXPECT(tas::EvaluateCondStep(sp, s0, s1, s2, false, 2U).triggered,
               "Test 63(7): actSet delta must trigger EmActionChange");
        static_assert((0x0EU & 0x02U) != 0U && (0x01U & 0x0EU) == 0U, "Test 63(8): plAlive mask sanity");
    }

    // 9. EditTruncateFrames removes markers at frame >= newCount (including exact == newCount)
    {
        auto& eng = tas::TasEngine::Instance();
        std::vector<tas::TasFrame> frames(4U);
        EXPECT(eng.EditInsertFrames(0U, 4U, frames.data()), "Test 63(9): EditInsertFrames failed");
        EXPECT(eng.AddOrUpdateMarker(1U, "keep") &&
               eng.AddOrUpdateMarker(2U, "boundary") &&
               eng.AddOrUpdateMarker(3U, "tail"),
               "Test 63(9): AddOrUpdateMarker failed");
        EXPECT(eng.EditTruncateFrames(2U), "Test 63(9): EditTruncateFrames(2) failed");
        const auto mksAfter = eng.GetMarkersSnapshot();
        EXPECT(mksAfter.size() == 1U && mksAfter[0].name == "keep" && mksAfter[0].frame == 1U,
               "Test 63(9): markers >= newCount must all be removed (got size=%zu)", mksAfter.size());
        (void)eng.EditTruncateFrames(0U);
        (void)eng.DeleteMarker("keep");
    }

    // 10. ClearSpuriousMantleDirtyFlagSEH binary LEA check + unit guards
    {
        const std::string textBinEnv = GetTextBinPathFromEnv();
        if (textBinEnv.empty()) {
            std::printf("  [SKIP] Test 63(10): MHW_TEXT_BIN not set — skipping cpPlCombineArmorCtrl vft LEA byte check.\n");
        } else {
            std::FILE* fp = nullptr;
            if (::fopen_s(&fp, textBinEnv.c_str(), "rb") == 0 && fp != nullptr) {
                constexpr std::uint32_t kTextBaseRva = 0x1000U;
                std::uint8_t got[7]{};
                EXPECT(::fseek(fp, static_cast<long>(tas::addr::kRvaCpPlCombineArmorCtrlCtorVftLea - kTextBaseRva), SEEK_SET) == 0 &&
                       std::fread(got, 1U, 7U, fp) == 7U,
                       "Test 63(10): failed reading text_1523.bin at +0x%X",
                       tas::addr::kRvaCpPlCombineArmorCtrlCtorVftLea);
                EXPECT(std::memcmp(got, tas::addr::kCpPlCombineArmorCtrlCtorVftLeaBytes, 7U) == 0,
                       "Test 63(10): cpPlCombineArmorCtrl::ctor vft LEA bytes mismatch");
                std::int32_t disp = 0;
                std::memcpy(&disp, got + 3U, 4U);
                const std::uint32_t resolved = static_cast<std::uint32_t>(
                    static_cast<std::int64_t>(tas::addr::kRvaCpPlCombineArmorCtrlCtorVftLea + 7U) +
                    static_cast<std::int64_t>(disp));
                EXPECT(resolved == tas::addr::kRvaCpPlCombineArmorCtrlVft,
                       "Test 63(10): resolved vft RVA 0x%X != 0x%X",
                       resolved, tas::addr::kRvaCpPlCombineArmorCtrlVft);

                std::uint8_t forcePro[sizeof(tas::addr::kForceUnequipMantlePrologueBytes)]{};
                EXPECT(::fseek(fp, static_cast<long>(tas::addr::kRvaForceUnequipMantleImmediate - kTextBaseRva), SEEK_SET) == 0 &&
                       std::fread(forcePro, 1U, sizeof(forcePro), fp) == sizeof(forcePro) &&
                       std::memcmp(forcePro, tas::addr::kForceUnequipMantlePrologueBytes, sizeof(forcePro)) == 0,
                       "Test 63(10): ForceUnequipMantleImmediate (0x%X) prologue bytes mismatch",
                       tas::addr::kRvaForceUnequipMantleImmediate);

                std::uint8_t swapPro[sizeof(tas::addr::kApplyPendingMantleSwapPrologueBytes)]{};
                EXPECT(::fseek(fp, static_cast<long>(tas::addr::kRvaApplyPendingMantleSwap - kTextBaseRva), SEEK_SET) == 0 &&
                       std::fread(swapPro, 1U, sizeof(swapPro), fp) == sizeof(swapPro) &&
                       std::memcmp(swapPro, tas::addr::kApplyPendingMantleSwapPrologueBytes, sizeof(swapPro)) == 0,
                       "Test 63(10): ApplyPendingMantleSwap (0x%X) prologue bytes mismatch",
                       tas::addr::kRvaApplyPendingMantleSwap);

                std::fclose(fp);
            } else {
                EXPECT(false, "Test 63(10): Failed opening MHW_TEXT_BIN '%s'", textBinEnv.c_str());
            }
        }

        constexpr std::uintptr_t kFakeExeBase = 0x140000000ULL;
        std::vector<std::uint8_t> fakePl(0x13000U, 0U);
        std::vector<std::uint8_t> fakeParts(0x600U, 0U);
        const auto plPtr    = reinterpret_cast<std::uintptr_t>(fakePl.data());
        const auto partsPtr = reinterpret_cast<std::uintptr_t>(fakeParts.data());

        auto resetMock = [&](std::uint32_t alive, std::uintptr_t vft, std::uintptr_t owner,
                             std::uint8_t active, std::uint8_t equip, std::uint8_t dirty) {
            *reinterpret_cast<std::uint32_t*>(plPtr + 0x0CU) = alive;
            *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlCombineArmorCtrl) = partsPtr;
            *reinterpret_cast<std::uintptr_t*>(partsPtr) = vft;
            *reinterpret_cast<std::uintptr_t*>(partsPtr + tas::addr::kOffCombineArmorOwner) = owner;
            *reinterpret_cast<std::uint8_t*>(partsPtr + tas::addr::kOffCombineArmorMantleActive)   = active;
            *reinterpret_cast<std::uint8_t*>(partsPtr + tas::addr::kOffCombineArmorMantleEquipReq) = equip;
            *reinterpret_cast<std::uint8_t*>(partsPtr + tas::addr::kOffCombineArmorMantleDirty)    = dirty;
        };

        const std::uintptr_t goodVft = kFakeExeBase + tas::addr::kRvaCpPlCombineArmorCtrlVft;

        // Case A: active=0, equip=0, dirty=1 -> returns true and clears dirty to 0
        resetMock(0x08U, goodVft, plPtr, 0U, 0U, 1U);
        EXPECT(tas::engine_detail::ClearSpuriousMantleDirtyFlagSEH(kFakeExeBase, plPtr) &&
               *reinterpret_cast<const std::uint8_t*>(partsPtr + tas::addr::kOffCombineArmorMantleDirty) == 0U &&
               *reinterpret_cast<const std::uint8_t*>(partsPtr + tas::addr::kOffCombineArmorMantleActive) == 0U &&
               *reinterpret_cast<const std::uint8_t*>(partsPtr + tas::addr::kOffCombineArmorMantleEquipReq) == 0U,
               "Test 63(10A): spurious dirty=1 must be cleared");

        // Case B: active=1, equip=0, dirty=1 -> returns false and preserves dirty=1
        resetMock(0x08U, goodVft, plPtr, 1U, 0U, 1U);
        EXPECT(!tas::engine_detail::ClearSpuriousMantleDirtyFlagSEH(kFakeExeBase, plPtr) &&
               *reinterpret_cast<const std::uint8_t*>(partsPtr + tas::addr::kOffCombineArmorMantleDirty) == 1U,
               "Test 63(10B): active mantle must preserve dirty=1");

        // Case C: active=0, equip=1, dirty=1 -> returns false and preserves dirty=1
        resetMock(0x08U, goodVft, plPtr, 0U, 1U, 1U);
        EXPECT(!tas::engine_detail::ClearSpuriousMantleDirtyFlagSEH(kFakeExeBase, plPtr) &&
               *reinterpret_cast<const std::uint8_t*>(partsPtr + tas::addr::kOffCombineArmorMantleDirty) == 1U,
               "Test 63(10C): equip request must preserve dirty=1");

        // Case D: mismatched owner or mismatched vft -> returns false and preserves dirty=1
        resetMock(0x08U, goodVft, plPtr + 8U, 0U, 0U, 1U);
        EXPECT(!tas::engine_detail::ClearSpuriousMantleDirtyFlagSEH(kFakeExeBase, plPtr) &&
               *reinterpret_cast<const std::uint8_t*>(partsPtr + tas::addr::kOffCombineArmorMantleDirty) == 1U,
               "Test 63(10D1): mismatched owner must fail guard");
        resetMock(0x08U, goodVft + 8U, plPtr, 0U, 0U, 1U);
        EXPECT(!tas::engine_detail::ClearSpuriousMantleDirtyFlagSEH(kFakeExeBase, plPtr) &&
               *reinterpret_cast<const std::uint8_t*>(partsPtr + tas::addr::kOffCombineArmorMantleDirty) == 1U,
               "Test 63(10D2): mismatched vft must fail guard");

        // Case E: dead player (alive==0) -> returns false and preserves dirty=1
        resetMock(0x00U, goodVft, plPtr, 0U, 0U, 1U);
        EXPECT(!tas::engine_detail::ClearSpuriousMantleDirtyFlagSEH(kFakeExeBase, plPtr) &&
               *reinterpret_cast<const std::uint8_t*>(partsPtr + tas::addr::kOffCombineArmorMantleDirty) == 1U,
               "Test 63(10E): dead player must fail guard");

        // Case F: ForceUnequipMantleBeforeRestartSEH guards
        {
            tas::engine_detail::MantleCleanupDiag diag{};
            resetMock(0x08U, goodVft, plPtr, 0U, 0U, 1U);
            EXPECT(tas::engine_detail::ForceUnequipMantleBeforeRestartSEH(
                       kFakeExeBase, kFakeExeBase + 0x04000000ULL, plPtr, false, &diag) &&
                   diag.actionMask == 4U && diag.dirtyAfter == 0U &&
                   *reinterpret_cast<const std::uint8_t*>(partsPtr + tas::addr::kOffCombineArmorMantleDirty) == 0U,
                   "Test 63(10F1): (0,0,1,allow=false) must clear dirty with actionMask==4");

            resetMock(0x08U, goodVft, plPtr, 1U, 1U, 0U);
            EXPECT(!tas::engine_detail::ForceUnequipMantleBeforeRestartSEH(
                       kFakeExeBase, kFakeExeBase + 0x04000000ULL, plPtr, false, &diag) &&
                   diag.actionMask == 0U && diag.activeAfter == 1U && diag.equipAfter == 1U &&
                   *reinterpret_cast<const std::uint8_t*>(partsPtr + tas::addr::kOffCombineArmorMantleActive) == 1U,
                   "Test 63(10F2): (1,1,0,allow=false) must preserve (1,1,0) and return false");

            // Case F3: fake exe image without valid prologue + allowNativeCall=true -> prologue guard refuses jump cleanly
            std::vector<std::uint8_t> fakeToolMgr(0x100U, 0U);
            std::vector<std::uint8_t> fakeStatusMgr(0x100U, 0U);
            std::vector<std::uint8_t> fakeSlot0(0x20U, 0U), fakeSlot1(0x20U, 0U), fakeSlot6(0x20U, 0U);
            *reinterpret_cast<std::uint32_t*>(fakeSlot0.data() + tas::addr::kOffUnitAliveFlags) = 0x08U;
            *reinterpret_cast<std::uint32_t*>(fakeSlot1.data() + tas::addr::kOffUnitAliveFlags) = 0x08U;
            *reinterpret_cast<std::uint32_t*>(fakeSlot6.data() + tas::addr::kOffUnitAliveFlags) = 0x08U;
            *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlToolMgr)   = reinterpret_cast<std::uintptr_t>(fakeToolMgr.data());
            *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlStatusMgr) = reinterpret_cast<std::uintptr_t>(fakeStatusMgr.data());
            *reinterpret_cast<std::uintptr_t*>(partsPtr + tas::addr::kOffCombineArmorSlot0Unit) = reinterpret_cast<std::uintptr_t>(fakeSlot0.data());
            *reinterpret_cast<std::uintptr_t*>(partsPtr + tas::addr::kOffCombineArmorSlot1Unit) = reinterpret_cast<std::uintptr_t>(fakeSlot1.data());
            *reinterpret_cast<std::uintptr_t*>(partsPtr + tas::addr::kOffCombineArmorSlot6Unit) = reinterpret_cast<std::uintptr_t>(fakeSlot6.data());

            std::vector<std::uint8_t> fakeExe(0x03500000U, 0xCCU);
            const auto fakeExeBase = reinterpret_cast<std::uintptr_t>(fakeExe.data());
            const auto fakeExeEnd  = fakeExeBase + fakeExe.size();
            resetMock(0x08U, fakeExeBase + tas::addr::kRvaCpPlCombineArmorCtrlVft, plPtr, 1U, 1U, 0U);
            EXPECT(!tas::engine_detail::ForceUnequipMantleBeforeRestartSEH(
                       fakeExeBase, fakeExeEnd, plPtr, true, &diag) &&
                   diag.actionMask == 0U &&
                   *reinterpret_cast<const std::uint8_t*>(partsPtr + tas::addr::kOffCombineArmorMantleActive) == 1U,
                   "Test 63(10F3): non-matching prologue with allowNativeCall=true must refuse call and return false");
        }
    }

    // 11. Pre-release v1.0.0 review regressions
    {
        // 11A: ParseFfMtMode(allowNumeric=false) rejects numeric `0`/`2` while allowing `off`/`tier1a`/`tier1b`
        {
            tas::TasFfMtMode m = tas::TasFfMtMode::Tier1a;
            EXPECT(!tas::ParseFfMtMode("0", m, false) && !tas::ParseFfMtMode("2", m, false) &&
                   !tas::ParseFfMtMode("1", m, false),
                   "Test 63(11A1): ParseFfMtMode(allowNumeric=false) must reject numeric aliases");
            EXPECT(tas::ParseFfMtMode("0", m, true) && m == tas::TasFfMtMode::Off &&
                   tas::ParseFfMtMode("2", m, true) && m == tas::TasFfMtMode::Tier1b &&
                   tas::ParseFfMtMode("tier1b", m, false) && m == tas::TasFfMtMode::Tier1b,
                   "Test 63(11A2): ParseFfMtMode named tokens and allowNumeric=true must still parse");
        }

        // 11B: SerializeTapeMtas caps runLen=1 when edge bits set and sanitizes NaN/Inf floats
        {
            tas::PagedFrameBuffer fb;
            EXPECT(fb.resize(3U), "Test 63(11B): resize failed");
            tas::TasFrame fEdge{};
            fEdge.pad[0].on  = tas::kPadBitA;
            fEdge.pad[0].trg = tas::kPadBitA;
            fEdge.pad[1].on  = tas::kPadBitA;
            fEdge.pad[1].trg = tas::kPadBitA;
            EXPECT(fb.setFrame(0U, fEdge) && fb.setFrame(1U, fEdge), "Test 63(11B): setFrame edge failed");

            tas::TasFrame fNan{};
            fNan.pad[0].lx   = std::numeric_limits<float>::quiet_NaN();
            fNan.pad[0].ly   = std::numeric_limits<float>::infinity();
            fNan.pad[0].lMag = std::numeric_limits<float>::quiet_NaN();
            fNan.cmdLx       = -std::numeric_limits<float>::infinity();
            fNan.hasCamOverride = 1U;
            fNan.camPitch    = std::numeric_limits<float>::quiet_NaN();
            fNan.camYaw      = 45.0f;
            EXPECT(fb.setFrame(2U, fNan), "Test 63(11B): setFrame nan failed");

            tas::TasTapeMeta meta{};
            meta.questId = 1U;
            meta.fps     = 60.0f;
            std::string serialized, err;
            EXPECT(tas::SerializeTapeMtas(fb, meta, {}, serialized, &err),
                   "Test 63(11B): SerializeTapeMtas failed: %s", err.c_str());

            tas::PagedFrameBuffer fb2;
            tas::TasTapeMeta meta2{};
            std::vector<tas::TasTapeMarker> mks2;
            EXPECT(tas::ParseTapeMtas(serialized, fb2, meta2, mks2, &err) && fb2.size() == 3U,
                   "Test 63(11B): sanitized SerializeTapeMtas output must parse back (err=%s)", err.c_str());
            tas::TasFrame g1{}, g2{};
            EXPECT(fb2.tryGet(1U, g1) && g1.pad[0].trg == tas::kPadBitA,
                   "Test 63(11B): F1 repeating edge bit must not be dropped by RLE collapsing");
            EXPECT(fb2.tryGet(2U, g2) && std::isfinite(g2.pad[0].lx) && std::isfinite(g2.pad[0].ly) &&
                   std::isfinite(g2.camPitch) && std::fabs(g2.camYaw - 45.0f) < 0.01f,
                   "Test 63(11B): non-finite floats must serialize as finite 0.0f");
        }

        // 11C: FfMtController::ResetCounters resets exemptVfxHits
        {
            tas::FfMtController ff;
            ff.NoteExemptVfxHit();
            EXPECT(ff.Snapshot().exemptVfxHits == 1ULL, "Test 63(11C): NoteExemptVfxHit");
            ff.ResetCounters();
            EXPECT(ff.Snapshot().exemptVfxHits == 0ULL, "Test 63(11C): ResetCounters must zero exemptVfxHits");
        }

        // 11D: ForceUnequipMantleBeforeRestartSEH rejects inverted/empty exe bounds
        {
            tas::engine_detail::MantleCleanupDiag diag{};
            EXPECT(!tas::engine_detail::ForceUnequipMantleBeforeRestartSEH(
                       0x140000000ULL, 0x140000000ULL, 0x10000ULL, true, &diag) &&
                   !tas::engine_detail::ForceUnequipMantleBeforeRestartSEH(
                       0x140001000ULL, 0x140000000ULL, 0x10000ULL, false, &diag),
                   "Test 63(11D): ForceUnequipMantleBeforeRestartSEH must reject exeEnd <= exeBase");
        }

        // 11E: LoadConfigIni strict numeric validation + SaveConfigIni uses configuredTargetFps_
        {
            auto& eng = tas::TasEngine::Instance();
            eng.Shutdown();

            const std::string rootDir = "build\\test_tas_engine_tmp";
            const std::string tasDir  = rootDir + "\\tas";
            const std::string iniPath = tasDir + "\\mhw_tas.ini";
            ::CreateDirectoryA(rootDir.c_str(), nullptr);
            ::CreateDirectoryA(tasDir.c_str(), nullptr);
            {
                std::FILE* f = nullptr;
                EXPECT(::fopen_s(&f, iniPath.c_str(), "wb") == 0 && f != nullptr, "Test 63(11E): write bad ini");
                const char* badIni = "[tas]\ntarget_fps = 60abc\nff_preview_ms = 100xyz\n";
                std::fwrite(badIni, 1U, std::strlen(badIni), f);
                std::fclose(f);
            }

            constexpr std::size_t kFakeExeSize = 0x05200000U;
            auto* fakeExe = static_cast<std::uint8_t*>(
                ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS));
            EXPECT(fakeExe != nullptr, "Test 63(11E): VirtualAlloc failed");
            struct FreeExe63 { std::uint8_t* p; ~FreeExe63() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } fe63{ fakeExe };
            const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
            auto commitPage = [](std::uintptr_t va, DWORD prot) -> bool {
                return ::VirtualAlloc(reinterpret_cast<void*>(va & ~0xFFFULL), 8192U, MEM_COMMIT, prot) != nullptr;
            };
            EXPECT(commitPage(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask, PAGE_EXECUTE_READWRITE), "Test 63(11E): P1");
            std::memcpy(reinterpret_cast<void*>(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask),
                        tas::addr::kPatchP1OrigBytes, 16U);
            for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
                const auto& sp = tas::addr::kHookSpecs[i];
                const std::uintptr_t site = exeBase + sp.rva;
                EXPECT(commitPage(site, PAGE_EXECUTE_READWRITE), "Test 63(11E): hook %zu", i);
                std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
                *reinterpret_cast<std::uint8_t*>(site + sp.patchLen) = 0xC3U;
            }

            MhwRngHostApi host{};
            host.apiVersion      = kMhwRngApiVersion;
            host.structSize      = sizeof(MhwRngHostApi);
            host.exeBase         = exeBase;
            host.exeEnd          = exeBase + kFakeExeSize;
            host.GetSubPluginDir = &Fake_GetSubPluginDir;
            host.SetEngineMode   = &Fake_SetEngineMode;
            host.GetEngineMode   = &Fake_GetEngineMode;
            host.ResetEpoch      = &Fake_ResetEpoch;
            host.GetMasterSeed   = &Fake_GetMasterSeed;
            host.Log             = &Fake_Log;
            host.ChatPrint       = &Fake_ChatPrint;
            host.ChatPrintf      = &Fake_ChatPrintf;
            host.ChatPrintAsync  = &Fake_ChatPrintAsync;
            host.ChatPrintfAsync = &Fake_ChatPrintfAsync;

            EXPECT(eng.Init(&host, 63U), "Test 63(11E): Init failed");
            EXPECT(std::fabs(eng.GetTargetFps() - 60.0f) < 0.01f && eng.GetFfPreviewMs() == 100U,
                   "Test 63(11E): malformed INI values must be rejected (fps=%.2f prev=%u)",
                   static_cast<double>(eng.GetTargetFps()), static_cast<unsigned>(eng.GetFfPreviewMs()));

            std::string fpsErr;
            EXPECT(eng.SetTargetFps(120.0f, &fpsErr), "Test 63(11E): SetTargetFps(120) failed: %s", fpsErr.c_str());
            std::string savedIni;
            EXPECT(tas::engine_detail::ReadTextFileSimple(iniPath, savedIni) &&
                   savedIni.find("target_fps = 120.00") != std::string::npos &&
                   savedIni.find("ff_mt_vfx_lines = 1") != std::string::npos,
                   "Test 63(11E): SaveConfigIni must persist configuredTargetFps_ and default ff_mt_vfx_lines=1 (got:\n%s)", savedIni.c_str());
            EXPECT(eng.GetFfMtVfxLinesEnabled(), "Test 63(11F): Release/Dev LoadConfigIni without key must default ff_mt_vfx_lines=ON");
            EXPECT(eng.SetFfMtVfxLinesEnabled(false), "Test 63(11F): SetFfMtVfxLinesEnabled(false)");
            std::string savedOffIni;
            EXPECT(tas::engine_detail::ReadTextFileSimple(iniPath, savedOffIni) &&
                   savedOffIni.find("ff_mt_vfx_lines = 0") != std::string::npos,
                   "Test 63(11F): SaveConfigIni must persist ff_mt_vfx_lines=0");
            tas::engine_detail::g_vfxActiveHost.store(&host, std::memory_order_release);
            eng.Shutdown();
            EXPECT(tas::engine_detail::g_vfxActiveHost.load(std::memory_order_acquire) == nullptr,
                   "Test 63(11G): Shutdown() must unconditionally clear g_vfxActiveHost in both Release and Dev builds");
            ::DeleteFileA(iniPath.c_str());
        }

        // 11F: FfMtController VFX lines default ON + ReadParallelContactsStateSEH
        {
            tas::FfMtController ff;
            EXPECT(ff.VfxLinesEnabled() && ff.Snapshot().vfxLinesEnabled,
                   "Test 63(11F): FfMtController vfxLinesEnabled must default true");

            std::uint8_t vals[3]{ 0xAAU, 0xBBU, 0xCCU };
            std::uint8_t collEn = 0x55U;
            EXPECT(!tas::engine_detail::ReadParallelContactsStateSEH(0U, 0U, vals, collEn) &&
                   collEn == 0xFFU && vals[0] == 0U && vals[1] == 0U && vals[2] == 0U,
                   "Test 63(11F): ReadParallelContactsStateSEH(null) must return false and zero outVals");

            std::vector<std::uint8_t> fakeMain(tas::addr::kOffMhMainCollision + 16U, 0U);
            std::vector<std::uint8_t> fakeColl(tas::addr::kOffMhCollColliderEnabledFlag + 16U, 0U);
            const std::uintptr_t exeBase = 0x140000000ULL;
            *reinterpret_cast<std::uintptr_t*>(fakeMain.data() + tas::addr::kOffMhMainCollision) =
                reinterpret_cast<std::uintptr_t>(fakeColl.data());
            *reinterpret_cast<std::uintptr_t*>(fakeColl.data()) = exeBase + tas::addr::kRvaMhCollisionVft;
            fakeColl[tas::addr::kOffMhCollColliderEnabledFlag]         = 1U;
            fakeColl[tas::addr::kOffMhCollColliderSetupParallel]       = 0U;
            fakeColl[tas::addr::kOffMhCollColliderContactParallel]     = 1U;
            fakeColl[tas::addr::kOffMhCollColliderPhase3Parallel]      = 0U;
            EXPECT(tas::engine_detail::ReadParallelContactsStateSEH(
                       exeBase, reinterpret_cast<std::uintptr_t>(fakeMain.data()), vals, collEn) &&
                   collEn == 1U && vals[0] == 0U && vals[1] == 1U && vals[2] == 0U,
                   "Test 63(11F): ReadParallelContactsStateSEH must read exact collision flags");
        }

        // 11G: HostSupportsEngineMode ABI bounds + EvaluateWaitingControlQuestMatch quest_id=0 adopt
        {
            MhwRngHostApi h{};
            h.SetEngineMode = &Fake_SetEngineMode;
            h.GetEngineMode = &Fake_GetEngineMode;
            h.structSize    = static_cast<std::uint32_t>(offsetof(MhwRngHostApi, SetEngineMode) + sizeof(h.SetEngineMode));
            EXPECT(!tas::engine_detail::HostSupportsEngineMode(&h),
                   "Test 63(11G): HostSupportsEngineMode must reject structSize truncated before GetEngineMode");
            h.structSize    = static_cast<std::uint32_t>(offsetof(MhwRngHostApi, GetEngineMode) + sizeof(h.GetEngineMode));
            EXPECT(tas::engine_detail::HostSupportsEngineMode(&h),
                   "Test 63(11G): HostSupportsEngineMode must accept structSize covering GetEngineMode");

            tas::TasEngine::WaitingControlQuestInput qin{};
            qin.inQuest           = true;
            qin.enteredQuestId    = 651U;
            qin.expectedQuestId   = 0U;
            qin.tapeQuestId       = 0U;
            qin.preRestartInQuest = false;
            qin.isSolidLoading    = false;
            qin.biqRestartActive  = false;
            qin.postAction        = tas::PostRestartAction::Play;
            qin.mismatchElapsedMs = 0ULL;
            qin.mismatchGraceMs   = 2000ULL;
            EXPECT(tas::TasEngine::EvaluateWaitingControlQuestMatch(qin) ==
                       tas::TasEngine::WaitingControlQuestAction::AdoptQuestId,
                   "Test 63(11G): expectedQuestId==0 && tapeQuestId==0 after load must adopt enteredQuestId");

            qin.isSolidLoading = true;
            EXPECT(tas::TasEngine::EvaluateWaitingControlQuestMatch(qin) ==
                       tas::TasEngine::WaitingControlQuestAction::Matched,
                   "Test 63(11G): while solid loading is active, quest=0 adopt must wait cleanly");

            qin.isSolidLoading = false;
            qin.tapeQuestId    = 66845U;
            EXPECT(tas::TasEngine::EvaluateWaitingControlQuestMatch(qin) ==
                       tas::TasEngine::WaitingControlQuestAction::WaitMismatch,
                   "Test 63(11G): non-zero tapeQuestId != enteredQuestId must wait within grace period");

            qin.mismatchElapsedMs = 2000ULL;
            EXPECT(tas::TasEngine::EvaluateWaitingControlQuestMatch(qin) ==
                       tas::TasEngine::WaitingControlQuestAction::AbortMismatch,
                   "Test 63(11G): non-zero tapeQuestId mismatch past grace must abort");
        }

        // 11H: Engine bugfixes — IPC LoadTape resets pausedFromRecording_, LoadTape clears stale recFp/recSnaps,
        //      SaveTape after Stop preserves tape FPS (90 vs default 60), & GetTapeMeta IPC returns full metadata
        {
            constexpr std::size_t kFakeImageSize = 0x05200000U;
            auto* fakeExe = static_cast<std::uint8_t*>(
                ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
            EXPECT(fakeExe != nullptr, "Test 63(11H): VirtualAlloc reserve failed");
            const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
            const auto exeEnd  = exeBase + kFakeImageSize;

            struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
            const SynthStub kStubs[tas::addr::kHookCount] = {
                { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
                { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
                { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
                { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
                { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 7U, { 0xB0, 0x01, 0x41, 0x5D, 0x5E, 0x5B, 0xC3 } },
                { 3U, { 0xB0, 0x01, 0xC3 } }, { 5U, { 0x48, 0x83, 0xC4, 0x38, 0xC3 } },
                { 1U, { 0xC3 } }, { 5U, { 0x5F, 0x5E, 0x5B, 0x5D, 0xC3 } },
                { 3U, { 0xB0, 0x01, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
                { 6U, { 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0xC3 } },
                { 3U, { 0x5F, 0x5D, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
                { 1U, { 0xC3 } }, { 8U, { 0x48, 0x83, 0xC4, 0x68, 0x41, 0x5D, 0x5E, 0xC3 } }, { 3U, { 0xB0, 0x01, 0xC3 } }
            };
            for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
                const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
                const std::uintptr_t site = exeBase + sp.rva;
                EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U,
                                      MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
                       "Test 63(11H): commit hook page %zu failed", i);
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
                       "Test 63(11H): commit singleton page 0x%X failed", pg);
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
            *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)            = 0x0EU;
            *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)               = 0x01U;
            *reinterpret_cast<std::uint32_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalCnt)        = 1U;
            *reinterpret_cast<std::uintptr_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalArr)       = plPtr;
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
            EXPECT(eng.Init(&fakeHost, 1U), "Test 63(11H): Init failed");
            EXPECT(eng.SetTargetFps(60.0f), "Test 63(11H): SetTargetFps(60) failed");

            using TickFn = void(__fastcall*)(std::uintptr_t);
            const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
            const auto callPad  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);

            const std::string bMtas = eng.GetTasDirectory() + "\\v100_11h_b.mtas";
            const std::string bFp   = eng.GetTasDirectory() + "\\v100_11h_b.fp.bin";
            const std::string bCopyMtas = eng.GetTasDirectory() + "\\v100_11h_b_copy.mtas";
            const std::string bCopyFp   = eng.GetTasDirectory() + "\\v100_11h_b_copy.fp.bin";
            {
                tas::PagedFrameBuffer bBuf;
                bBuf.resize(3U);
                for (std::uint32_t i = 0U; i < 3U; ++i) {
                    tas::TasFrame f{};
                    f.flags = tas::kTasFrameFlagHasPad0;
                    f.pad[0].on = tas::kPadBitY;
                    bBuf.setFrame(i, f);
                }
                tas::TasTapeMeta bMeta{};
                bMeta.questId          = 651U;
                bMeta.fps              = 90.0f;
                bMeta.f0Anchor         = "ctrl";
                bMeta.hasRngMasterSeed = true;
                bMeta.rngMasterSeed    = 0x1122334455667788ULL;
                std::vector<tas::TasTapeMarker> bMks;
                std::vector<tas::TasDesyncFingerprint> bFps(3U);
                for (std::uint32_t i = 0U; i < 3U; ++i) {
                    bFps[i].frame       = i;
                    bFps[i].stateHash32 = 0xBBBB0000U + i;
                }
                EXPECT(tas::SaveTapeMtas(bMtas.c_str(), bBuf, bMeta, bMks) &&
                       tas::SaveFingerprintsBin(bFp.c_str(), bFps.data(), bFps.size()),
                       "Test 63(11H): seed v100_11h_b failed");
            }

            // Record 3 frames of A so recFingerprints_ & recSnaps_ have size 3, then Pause
            EXPECT(eng.StartRecord("v100_11h_a", false), "Test 63(11H): StartRecord A failed");
            for (int f = 0; f < 3; ++f) {
                callMain(mhMainPtr);
                callPad(padPtr);
            }
            EXPECT(eng.Pause(), "Test 63(11H): Pause A failed");
            callMain(mhMainPtr); // Finalizes F2 & applies pause -> recFpCount == 3
            EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused &&
                   eng.GetStatusSnapshot().recFingerprintCount == 3U,
                   "Test 63(11H): expected PAUSED [REC] with 3 recFPs (rec=%u)",
                   eng.GetStatusSnapshot().recFingerprintCount);

            // Via Win32 IPC: LoadTape("v100_11h_b") while paused-from-recording, inspect SHM + GetTapeMeta
            const std::uint32_t pid = static_cast<std::uint32_t>(::GetCurrentProcessId());
            std::atomic<bool> cliDone{ false };
            int cliFail = 0;
            std::string cliErr;
            tas::TasTapeMeta gotIpcMeta{};
            std::thread cliThr([&]() {
                struct Guard { std::atomic<bool>& f; ~Guard() { f.store(true, std::memory_order_release); } } g{ cliDone };
                studio::StudioIpcClient cli;
                if (!cli.Connect(pid)) { cliFail = 1; cliErr = cli.LastError(); return; }
                std::string msg;
                if (!cli.LoadTape("v100_11h_b", &msg)) { cliFail = 2; cliErr = msg; return; }
                tas::TasShmBody shm{};
                if (!cli.PollShm(shm)) { cliFail = 3; cliErr = "PollShm failed"; return; }
                if ((shm.flags & tas::kShmFlagPausedFromRec) != 0U ||
                    (shm.flags & tas::kShmFlagPausedFromPlay) == 0U ||
                    shm.recFpCount != 0U || shm.refFpCount != 3U) {
                    cliFail = 4; cliErr = "SHM flags/fp counts after LoadTape mismatch"; return;
                }
                if (!cli.GetTapeMeta(gotIpcMeta)) { cliFail = 5; cliErr = "GetTapeMeta failed"; return; }
                cli.Disconnect();
            });
            const std::uint64_t t0 = ::GetTickCount64();
            while (!cliDone.load(std::memory_order_acquire) && (::GetTickCount64() - t0) < 4000ULL) {
                callMain(mhMainPtr);
                ::Sleep(2U);
            }
            cliThr.join();
            EXPECT(cliFail == 0, "Test 63(11H): IPC LoadTape/GetTapeMeta failed at step %d (%s)", cliFail, cliErr.c_str());
            EXPECT(gotIpcMeta.questId == 651U && std::fabs(gotIpcMeta.fps - 90.0f) < 1e-3f &&
                   gotIpcMeta.f0Anchor == "ctrl" && gotIpcMeta.hasRngMasterSeed &&
                   gotIpcMeta.rngMasterSeed == 0x1122334455667788ULL,
                   "Test 63(11H): GetTapeMeta metadata mismatch (q=%u fps=%.1f anchor=%s seed=%llX)",
                   gotIpcMeta.questId, static_cast<double>(gotIpcMeta.fps),
                   gotIpcMeta.f0Anchor.c_str(), static_cast<unsigned long long>(gotIpcMeta.rngMasterSeed));

            // Bug #2 check: Resume after LoadTape while paused-from-recording MUST enter Playing (NOT Recording)!
            EXPECT(eng.Resume(), "Test 63(11H): Resume after LoadTape failed");
            callMain(mhMainPtr);
            EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing,
                   "Test 63(11H): Resume after IPC LoadTape entered mode=%u instead of Playing!",
                   static_cast<unsigned>(eng.GetStatusSnapshot().mode));

            // Bug #3 check: SaveTape("v100_11h_b") while idle/stopped must NOT overwrite B.fp.bin with A's fingerprints!
            EXPECT(eng.Stop(), "Test 63(11H): Stop failed");
            callMain(mhMainPtr);
            EXPECT(std::fabs(eng.GetTargetFps() - 60.0f) < 1e-3f,
                   "Test 63(11H): Stop did not restore default configured 60 FPS (got %.1f)",
                   static_cast<double>(eng.GetTargetFps()));
            EXPECT(eng.SaveTape("v100_11h_b"), "Test 63(11H): SaveTape B failed");
            callMain(mhMainPtr);
            std::vector<tas::TasDesyncFingerprint> reloadedFps;
            EXPECT(tas::LoadFingerprintsBin(bFp.c_str(), reloadedFps) && reloadedFps.size() == 3U &&
                   reloadedFps[0].stateHash32 == 0xBBBB0000U && reloadedFps[2].stateHash32 == 0xBBBB0002U,
                   "Test 63(11H): SaveTape B polluted B.fp.bin with A's stale fingerprints (got 0x%08X)!",
                   reloadedFps.empty() ? 0U : reloadedFps[0].stateHash32);

            // Bug #5 check: SaveTape("v100_11h_b_copy") after Stop (when targetFps_==60) must preserve 90 FPS!
            EXPECT(eng.SaveTape("v100_11h_b_copy"), "Test 63(11H): SaveTape b_copy failed");
            callMain(mhMainPtr);
            tas::TasTapeMeta copyMeta{};
            std::vector<tas::TasTapeMarker> copyMks;
            EXPECT(tas::LoadTapeMtasHeaderOnly(bCopyMtas.c_str(), copyMeta, copyMks) &&
                   std::fabs(copyMeta.fps - 90.0f) < 1e-3f,
                   "Test 63(11H): SaveTape after Stop overwrote tape FPS (got %.2f, expected 90.0)!",
                   static_cast<double>(copyMeta.fps));

            eng.Shutdown();
            ::DeleteFileA(bMtas.c_str());
            ::DeleteFileA(bFp.c_str());
            ::DeleteFileA(bCopyMtas.c_str());
            ::DeleteFileA(bCopyFp.c_str());
            ::DeleteFileA((eng.GetTasDirectory() + "\\v100_11h_a.mtas").c_str());
            ::DeleteFileA((eng.GetTasDirectory() + "\\v100_11h_a.fp.bin").c_str());
            ::VirtualFree(fakeExe, 0U, MEM_RELEASE);
        }
    }

    std::printf("[PASS] Test 63: v1.0.0 release hardening regressions (27 hooks, deferred parity, IPC reconnect, UTF-8/CRLF/shortest-arc .mtas, markers >= newCount, spurious mantle dirty, ffmt/config/rle/vfx/collDiag hardening, 8-bug IPC/tape regressions) verified!\n");
    return true;
}
