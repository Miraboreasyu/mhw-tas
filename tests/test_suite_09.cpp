// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 09
// ============================================================================
#include "test_common.h"

// ---- Test 18: #152/#153/#154/#155 Zero-Trust Code Review Hardening Suite:
//               (1) >512B [inputs] row lossless round-trip (dynamic AppendFmt)
//               (2) .mtas fuzz: NaN/Inf, escaped trailing `\\"`, bad sticks, bad markers/durations, transactional rollback
//               (3) SanitizeTapeName (CON/NUL/CON.txt/COM1/..mtas/length>64)
//               (4) Base-10 INI parsing (066845 / 08 / 0900 — zero octal traps!)
//               (5) CompareFingerprints -0.0f vs +0.0f & NaN distinct-payload hex formatting
//               (6) Pause/Step double-pause, direct Step->Paused, mid-restart rejection & slowFactor reset
//               (7) Queued main-thread SaveTape/LoadTape + concurrent BetterInqClient & GetStatusSnapshot
//               (8) Frame-0 marker FF target (`camp_f0` @ F0 auto-pauses at F0, NOT full-tape Turbo) ----

bool Test_CodeReviewHardening() {
    // --- (1) >512B `[inputs]` row round-trip ---
    {
        tas::PagedFrameBuffer bigBuf;
        tas::TasFrame f{};
        f.flags        = static_cast<std::uint8_t>(
            tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1 | tas::kTasFrameFlagHasCmdCtrl |
            tas::kTasFrameFlagHasKbm | tas::kTasFrameFlagHasKbmFull | tas::kTasFrameFlagHasMouse |
            tas::kTasFrameFlagHasCam);
        f.activeDevice = 1U;
        f.pad[0].on    = 0xFEDCBA98U; f.pad[0].trg = 0x12345678U; f.pad[0].rel = 0x87654321U; f.pad[0].rep = 0x0F0F0F0FU;
        f.pad[1].on    = 0x76543210U; f.pad[1].trg = 0x01234567U; f.pad[1].rel = 0x89ABCDEFU; f.pad[1].rep = 0xF0F0F0F0U;
        f.pad[0].lx    = 0.123456791f; f.pad[0].ly = -0.876543224f; f.pad[0].lMag = 0.885194659f;
        f.pad[0].rx    = -0.654321015f; f.pad[0].ry = 0.345678985f; f.pad[0].rMag = 0.740021169f;
        f.pad[0].lt    = 0.777777791f; f.pad[0].rt = 0.333333343f;
        f.pad[1].lx    = -0.222222224f; f.pad[1].ly = 0.444444448f; f.pad[1].lMag = 0.496903986f;
        f.pad[1].rx    = 0.555555582f; f.pad[1].ry = -0.666666687f; f.pad[1].rMag = 0.867805541f;
        f.pad[1].lt    = 0.111111112f; f.pad[1].rt = 0.888888896f;
        f.cmdButtons   = 0x00003ABCDE123456ULL;
        f.cmdLx        = 0.912345648f; f.cmdLy = -0.412345679f;
        f.cmdRx        = -0.712345660f; f.cmdRy = 0.212345676f;
        f.kbmHotbarOn   = 0x0AAAU; f.kbmHotbarTrig = 0x0555U; f.kbmHotbarRel = 0x0333U; f.kbmHotbarRep = 0x0111U;
        for (int w = 0; w < 4; ++w) {
            f.kbm.plOn[w]   = 0xA1B2C3D4U ^ static_cast<std::uint32_t>(w * 0x11111111U);
            f.kbm.plTrig[w] = 0x12345678U ^ static_cast<std::uint32_t>(w * 0x01010101U);
            f.kbm.plRel[w]  = 0x89ABCDEFU ^ static_cast<std::uint32_t>(w * 0x10101010U);
            f.kbm.plRep[w]  = 0x55AA55AAU ^ static_cast<std::uint32_t>(w * 0x0F0F0F0FU);
        }
        // Keep hotbar mirror consistent with kbm.pl*[1] bits 14..25 so Serialize/Parse round-trip is bit-exact
        f.kbmHotbarOn   = static_cast<std::uint16_t>((f.kbm.plOn[1]   >> tas::addr::kKbmHotbarBitShift) & tas::kHotbarAllMask);
        f.kbmHotbarTrig = static_cast<std::uint16_t>((f.kbm.plTrig[1] >> tas::addr::kKbmHotbarBitShift) & tas::kHotbarAllMask);
        f.kbmHotbarRel  = static_cast<std::uint16_t>((f.kbm.plRel[1]  >> tas::addr::kKbmHotbarBitShift) & tas::kHotbarAllMask);
        f.kbmHotbarRep  = static_cast<std::uint16_t>((f.kbm.plRep[1]  >> tas::addr::kKbmHotbarBitShift) & tas::kHotbarAllMask);
        f.kbm.uiOn  = 0x1122334455667788ULL; f.kbm.uiTrig = 0x8877665544332211ULL;
        f.kbm.uiRel = 0xAABBCCDDEEFF0011ULL; f.kbm.uiRep  = 0x1020304050607080ULL;
        f.mouse.plOn = 0x1FU; f.mouse.plTrig = 0x03U; f.mouse.plRel = 0x04U; f.mouse.plRep = 0x08U;
        f.mouse.plWheel = -120; f.mouse.uiOn = 0x0FU; f.mouse.uiTrig = 0x01U; f.mouse.uiRel = 0x02U; f.mouse.uiRep = 0x04U;
        f.mouse.uiWheel = 240;
        f.hasCamOverride = 1U;
        f.camPitch = -0.456789106f;
        f.camYaw   =  2.345678806f;

        EXPECT(bigBuf.pushBack(f) && bigBuf.pushBack(f), "Test 18(1): pushBack failed");
        tas::TasTapeMeta meta{};
        meta.questId = 66845U;
        meta.fps     = std::numeric_limits<float>::infinity(); // Must gracefully fallback to 60.0f!
        std::vector<tas::TasTapeMarker> markers;
        std::string text, err;
        EXPECT(tas::SerializeTapeMtas(bigBuf, meta, markers, text, &err),
               "Test 18(1): SerializeTapeMtas failed: %s", err.c_str());

        // Verify at least one [inputs] line exceeds 512 bytes AND no truncation/fusion happened!
        std::size_t maxLineLen = 0U;
        std::size_t pos = 0U;
        while (pos < text.size()) {
            const std::size_t nl = text.find('\n', pos);
            const std::size_t len = (nl == std::string::npos) ? (text.size() - pos) : (nl - pos);
            if (len > maxLineLen) maxLineLen = len;
            if (nl == std::string::npos) break;
            pos = nl + 1U;
        }
        EXPECT(maxLineLen > 512U, "Test 18(1): Expected >512B [inputs] line, got max %zuB", maxLineLen);

        tas::PagedFrameBuffer reparsed;
        tas::TasTapeMeta meta2{};
        std::vector<tas::TasTapeMarker> markers2;
        EXPECT(tas::ParseTapeMtas(text, reparsed, meta2, markers2, &err),
               "Test 18(1): ParseTapeMtas on >512B line failed: %s", err.c_str());
        EXPECT(reparsed.size() == 2U && std::isfinite(meta2.fps) && std::fabs(meta2.fps - 60.0f) < 1e-3f &&
               tas::TasFrameBitExactEqual(bigBuf[0], reparsed[0]) &&
               tas::TasFrameBitExactEqual(bigBuf[1], reparsed[1]),
               "Test 18(1): >512B row did not round-trip bit-exact!");
    }

    // --- (2) .mtas fuzz (NaN/Inf, escaped `\\"`, bad sticks, bad markers, transactional rollback) ---
    {
        // Escaped trailing backslash before comment
        const std::string escapedSlash =
            "[meta]\n"
            "format_version = 1\n"
            "branch = \"foo\\\\\" # trailing comment after escaped backslash\n"
            "[inputs]\n"
            "1 | Y | L(0,0) | = | =\n";
        tas::PagedFrameBuffer priorBuf;
        tas::TasTapeMeta priorMeta{};
        std::vector<tas::TasTapeMarker> priorMarkers;
        std::string err;
        EXPECT(tas::ParseTapeMtas(escapedSlash, priorBuf, priorMeta, priorMarkers, &err),
               "Test 18(2): Escaped backslash `\\\\\"` comment failed: %s", err.c_str());
        EXPECT(priorMeta.branch == "foo\\" && priorBuf.size() == 1U,
               "Test 18(2): Escaped backslash branch mismatch (got '%s')", priorMeta.branch.c_str());

        // Fuzz cases that MUST fail AND leave priorBuf / priorMeta / priorMarkers 100% intact!
        const char* badTapes[] = {
            "[inputs]\n1 | NONE | L(nan,0) | = | =\n",
            "[inputs]\n1 | NONE | L(0,0) | T(inf,0) | =\n",
            "[inputs]\n1 | NONE | L(0.5) | = | =\n",
            "[inputs]\n1 | NONE | T(bad) | = | =\n",
            "[inputs]\n1 | NONE | L(0,0) | = | CAM(nan, 1.0)\n",
            "[meta]\nfps = inf\n[inputs]\n1 | NONE | L(0,0) | = | =\n",
            "[markers]\nabc = \"bad_marker\"\n[inputs]\n1 | NONE | L(0,0) | = | =\n",
            "[inputs]\n1 | Y | L(0,0) | = | =\n-5 | B | L(0,0) | = | =\n"
        };
        for (std::size_t idx = 0U; idx < sizeof(badTapes) / sizeof(badTapes[0]); ++idx) {
            err.clear();
            EXPECT(!tas::ParseTapeMtas(badTapes[idx], priorBuf, priorMeta, priorMarkers, &err),
                   "Test 18(2): Malformed tape #%zu unexpectedly succeeded!", idx);
            EXPECT(priorBuf.size() == 1U && (priorBuf[0].pad[0].on & tas::kPadBitY) != 0U &&
                   priorMeta.branch == "foo\\",
                   "Test 18(2): Failed parse #%zu corrupted prior buffer (transactional rollback broken)!", idx);
        }
    }

    // --- (3) SanitizeTapeName hardening (CON/NUL/CON.txt/COM1/..mtas/length>64) ---
    {
        EXPECT(tas::TasEngine::SanitizeTapeName("CON") == "tape_CON", "Test 18(3): CON failed");
        EXPECT(tas::TasEngine::SanitizeTapeName("nul") == "tape_nul", "Test 18(3): nul failed");
        EXPECT(tas::TasEngine::SanitizeTapeName("CON.txt") == "tape_CON.txt", "Test 18(3): CON.txt failed");
        EXPECT(tas::TasEngine::SanitizeTapeName("COM1") == "tape_COM1", "Test 18(3): COM1 failed");
        EXPECT(tas::TasEngine::SanitizeTapeName("lpt9.MTAS") == "tape_lpt9", "Test 18(3): lpt9.MTAS failed");
        EXPECT(tas::TasEngine::SanitizeTapeName("..mtas") == "default", "Test 18(3): ..mtas failed");
        EXPECT(tas::TasEngine::SanitizeTapeName(".MTAS") == "default", "Test 18(3): .MTAS failed");
        EXPECT(tas::TasEngine::SanitizeTapeName("...") == "default", "Test 18(3): ... failed");
        EXPECT(tas::TasEngine::SanitizeTapeName("..\\..\\evil.MTAS") == "evil", "Test 18(3): traversal failed");
        const std::string longIn(100U, 'a');
        const std::string longOut = tas::TasEngine::SanitizeTapeName(longIn.c_str());
        EXPECT(longOut.size() == 63U, "Test 18(3): length>63 expected 63, got %zu", longOut.size());
    }

    // --- (5) CompareFingerprints `-0.0f` vs `+0.0f` & NaN distinct-payload hex ---
    {
        tas::TasDesyncFingerprint fpPos{}, fpNeg{};
        fpPos.frame = 7U; fpPos.stateHash32 = 0x12345678U; fpPos.plPos[0] =  0.0f;
        fpNeg.frame = 7U; fpNeg.stateHash32 = 0x12345678U; fpNeg.plPos[0] = -0.0f;
        tas::TasFingerprintDiff fd{};
        EXPECT(tas::CompareFingerprints(fpPos, fpNeg, fd),
               "Test 18(5): CompareFingerprints must treat -0.0f vs +0.0f as equal (not HashOnlySubtle)!");

        tas::TasTelemetrySnapshot sA{}, sB{};
        sA.hasPlayer = 1U; sB.hasPlayer = 1U;
        const std::uint32_t nanBitsA = 0x7FC00001U;
        const std::uint32_t nanBitsB = 0x7FC00002U;
        std::memcpy(&sA.plPos[0], &nanBitsA, 4U);
        std::memcpy(&sB.plPos[0], &nanBitsB, 4U);
        char diffBuf[512]{};
        const std::uint32_t diffs = tas::FormatSnapshotFieldDiff(sA, sB, diffBuf, sizeof(diffBuf));
        EXPECT(diffs >= 1U && std::strstr(diffBuf, "hex[0]=(0x7FC00001->0x7FC00002)") != nullptr,
               "Test 18(5): NaN distinct payloads missing hex bits (diffs=%u, buf='%s')", diffs, diffBuf);
    }

    // --- Synthetic Engine Setup for (4), (6), (7), (8) ---
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 18: VirtualAlloc reserve failed");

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
               "Test 18: commit hook page %zu failed", i);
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

    const std::uint32_t singletonPages[] = {
        0x0500C000U, 0x0500E000U, 0x05013000U, 0x05123000U, 0x051C4000U, 0x051C5000U
    };
    for (std::uint32_t pg : singletonPages) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 18: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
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
    const auto renderPtr  = reinterpret_cast<std::uintptr_t>(fakeRender.data());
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
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = renderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 6U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate)    = 1U;
    *reinterpret_cast<std::uint32_t*>(renderPtr + tas::addr::kOffRenderSwapInterval)   = 1U;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    {
        tas::PagedFrameBuffer buf;
        for (int i = 0; i < 4; ++i) {
            tas::TasFrame tf{};
            tf.flags = tas::kTasFrameFlagHasPad0;
            tf.pad[0].on = tas::kPadBitY;
            EXPECT(buf.pushBack(tf), "Test 18: seed tape pushBack failed");
        }
        tas::TasTapeMeta meta{};
        meta.questId = 66845U;
        std::vector<tas::TasTapeMarker> markers = { { 0U, "camp_f0" }, { 2U, "mid" } };
        std::string saveErr;
        EXPECT(tas::SaveTapeMtas("build\\test_tas_engine_tmp\\tas\\ini18.mtas", buf, meta, markers, &saveErr),
               "Test 18: SaveTapeMtas(ini18) failed: %s", saveErr.c_str());
    }

    // --- (4) Base-10 INI parsing (leading zeros: 066845, 08, 0900) ---
    {
        FILE* f = nullptr;
        EXPECT(fopen_s(&f, "build\\test_tas_engine_tmp\\tas\\autoverify.ini", "wb") == 0 && f != nullptr,
               "Test 18(4): failed to write autoverify.ini");
        std::fputs("[autoverify]\n"
                   "enabled = 1\n"
                   "oneshot = 1\n"
                   "tape = ini18\n"
                   "trials = 08\n"
                   "ff = compare\n"
                   "quest_id = 066845\n"
                   "auto_exit = 0\n"
                   "ready_settle_ms = 0900\n", f);
        std::fclose(f);
    }

    g_mockBiq = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 1U;
    g_mockBiq.status.loading         = 0U;
    g_mockBiq.status.restartStage    = 0;
    g_mockBiq.setStage1OnReq         = true;
    g_mockBiq.cmdState               = BETTERINQ_CMD_COMPLETED;
    g_mockBiq.cmdResult              = BETTERINQ_OK;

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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 18: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 180ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    // Tick at t=0ms: ready_settle_ms=0900 (base-10 900ms, NOT octal 0!) MUST NOT fire immediately!
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle && eng.GetStatusSnapshot().autoVerifyArmed,
           "Test 18(4): ready_settle_ms=0900 fired immediately (octal parse regression)!");
    ::Sleep(930U);
    callMainTick(mhMainPtr); // Settle elapsed -> consumes oneshot, starts verify with trials=8, questId=66845!
    {
        const auto st = eng.GetStatusSnapshot();
        EXPECT(st.mode == tas::EngineMode::Verify10 &&
               st.verify10TotalTrials == 8U &&
               g_mockBiq.lastQuestId == 66845,
               "Test 18(4): Base-10 INI parse failed (mode=%u trials=%u qid=%d)",
               static_cast<unsigned>(st.mode), st.verify10TotalTrials, g_mockBiq.lastQuestId);
    }

    // --- (6a) Mid-restart Pause/Step MUST be rejected and NOT freeze sMain! ---
    EXPECT(!eng.Pause() && !eng.StepFrames(1U),
           "Test 18(6a): Pause/Step during Verify10/Restarting MUST return false!");
    EXPECT(*reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPauseNextFrame) == 0U,
           "Test 18(6a): Pause/Step during Restarting mutated sMain+0x8E!");

    EXPECT(eng.Stop(), "Test 18(6a): Stop failed");
    callMainTick(mhMainPtr);

    // --- (6b) Double-Pause, direct Step from Recording & slowFactor reset ---
    EXPECT(eng.StartRecord("rec18", false), "Test 18(6b): StartRecord failed");
    EXPECT(eng.SetSlowMo(4U), "Test 18(6b): SetSlowMo(4) failed");
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().slowFactor == 4U, "Test 18(6b): slowFactor expected 4");

    // Double-pause while Recording -> Resume MUST return to Recording (NOT Idle!)
    EXPECT(eng.Pause(), "Test 18(6b): Pause #1 failed");
    callMainTick(mhMainPtr);
    EXPECT(eng.Pause(), "Test 18(6b): Pause #2 failed");
    callMainTick(mhMainPtr);
    EXPECT(eng.Resume(), "Test 18(6b): Resume after double-pause failed");
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording,
           "Test 18(6b): Double-pause corrupted Resume (expected Recording, got %u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));

    // Direct StepFrames(1) while Recording -> MUST transition to Paused and preserve Recording origin!
    EXPECT(eng.StepFrames(1U), "Test 18(6b): Direct StepFrames(1) from Recording failed");
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused,
           "Test 18(6b): Direct Step from Recording did not transition to Paused (got %u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));
    EXPECT(eng.Resume(), "Test 18(6b): Resume after direct Step failed");
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording,
           "Test 18(6b): Direct Step lost Recording resume origin (got %u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));

    // New StartRecord MUST reset slowFactor back to 1!
    EXPECT(eng.StartRecord("rec18b", false), "Test 18(6b): StartRecord #2 failed");
    callMainTick(mhMainPtr); // Enters Recording & starts F0
    callMainTick(mhMainPtr); // Commits F0 into frames_ & starts F1
    EXPECT(eng.GetStatusSnapshot().slowFactor == 1U,
           "Test 18(6b): New StartRecord failed to reset slowFactor to 1 (got %u)",
           eng.GetStatusSnapshot().slowFactor);

    // --- (7) Queued SaveTape / LoadTape + concurrent GetStatusSnapshot / BetterInqClient ---
    {
        // LoadTape MUST be rejected while Recording!
        std::string lp, le;
        EXPECT(!eng.LoadTape("ini18", &lp, &le),
               "Test 18(7): LoadTape MUST be rejected while Recording!");

        // Queue SaveTape while Recording -> executes cleanly on next main tick!
        std::string sp, se;
        EXPECT(eng.SaveTape("saved18", &sp, &se), "Test 18(7): SaveTape queue failed: %s", se.c_str());

        // Stress concurrent GetStatusSnapshot + BetterInqClient from 2 worker threads while main thread ticks!
        std::atomic<bool> stopWorkers{ false };
        std::atomic<bool> workerOk{ true };
        tas::BetterInqClient stressBiq;
        stressBiq.AttachCustomApiForTest(mockBiqApi, 777ULL);

        std::thread t1([&]() {
            for (int k = 0; k < 200 && !stopWorkers.load(std::memory_order_acquire); ++k) {
                const auto snap = eng.GetStatusSnapshot();
                if (snap.tapeName.size() > 64U) workerOk.store(false, std::memory_order_release);
                BetterINQ_Status bs{};
                if (!stressBiq.GetStatus(bs)) workerOk.store(false, std::memory_order_release);
            }
        });
        std::thread t2([&]() {
            for (int k = 0; k < 200 && !stopWorkers.load(std::memory_order_acquire); ++k) {
                (void)eng.GetHook0Health();
                (void)stressBiq.IsConnected();
                (void)stressBiq.LastAcquireError();
            }
        });

        for (int tick = 0; tick < 20; ++tick) {
            callMainTick(mhMainPtr);
        }
        stopWorkers.store(true, std::memory_order_release);
        t1.join();
        t2.join();
        stressBiq.Shutdown();

        EXPECT(workerOk.load(std::memory_order_acquire), "Test 18(7): Concurrent snapshot/BetterInq stress failed!");
        EXPECT(::GetFileAttributesA("build\\test_tas_engine_tmp\\tas\\saved18.mtas") != INVALID_FILE_ATTRIBUTES,
               "Test 18(7): Queued SaveTape did not write saved18.mtas on main thread!");

        // Stop -> Idle -> queued LoadTape succeeds on next main tick!
        EXPECT(eng.Stop(), "Test 18(7): Stop failed");
        callMainTick(mhMainPtr);
        EXPECT(eng.LoadTape("ini18", &lp, &le), "Test 18(7): LoadTape in Idle failed: %s", le.c_str());
        callMainTick(mhMainPtr);
        EXPECT(eng.GetStatusSnapshot().tapeName == "ini18" && eng.GetStatusSnapshot().totalFrames == 4U,
               "Test 18(7): Queued LoadTape did not commit ini18 on main thread!");
    }

    // --- (8) Frame-0 marker FF target (`camp_f0` @ F0) MUST auto-pause at F0, NOT run full-tape Turbo! ---
    {
        g_mockBiq.status.loading      = 0U;
        g_mockBiq.status.restartStage = 0;
        EXPECT(eng.StartFastForwardRestart("ini18", false, 0U, "camp_f0"),
               "Test 18(8): StartFastForwardRestart(camp_f0) failed");
        callMainTick(mhMainPtr); // IssueRequest -> WaitingLeave
        g_mockBiq.status.loading = 1U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl
        g_mockBiq.status.loading      = 0U;
        g_mockBiq.status.restartStage = 0;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        callCmdUpdate(cmdCtrlPtr);
        callMainTick(mhMainPtr); // Frame-0 latches -> MUST auto-pause immediately at F0!

        const auto st = eng.GetStatusSnapshot();
        EXPECT(st.mode == tas::EngineMode::Paused && st.curFrame == 0U && !st.turboActive,
               "Test 18(8): Frame-0 marker FF did NOT auto-pause at F0 (mode=%u curF=%u turbo=%d)!",
               static_cast<unsigned>(st.mode), st.curFrame, st.turboActive ? 1 : 0);

        // Also test SetFastForwardMarker("camp_f0") while Paused @ F0 -> stays Paused @ F0 with !turboActive!
        EXPECT(eng.SetFastForwardMarker("camp_f0"), "Test 18(8): SetFastForwardMarker(camp_f0) failed");
        callMainTick(mhMainPtr);
        const auto st2 = eng.GetStatusSnapshot();
        EXPECT(st2.mode == tas::EngineMode::Paused && st2.curFrame == 0U && !st2.turboActive,
               "Test 18(8): SetFastForwardMarker(camp_f0) ran full-tape Turbo instead of pausing @ F0!");
    }

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ini18.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ini18.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rec18.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rec18.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rec18b.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rec18b.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\saved18.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\saved18.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\autoverify.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #152-#155 Zero-Trust Code Review Hardening verified (>512B .mtas, fuzz/rollback, SanitizeTapeName, base-10 INI, -0.0f/NaN, Pause/Step/slow, queued Save/Load+MT stress, F0 marker FF)!\n");
    return true;
}
