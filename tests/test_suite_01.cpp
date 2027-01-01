// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 01
// ============================================================================
#include "test_common.h"
#include "tas_engine_internal.h"
#include "tas_tape_internal.h"

bool Test_HookProloguesAgainstTextBin() {
    static_assert(tas::addr::kHookCount == 31U, "Expected 31 verified hooks (incl. FF-MT, P2-A, Rewind, sMhCamera::move & updateDynamicResolution)");
    static_assert(sizeof(tas::TasFrame) == 280U, "TasFrame expected size 280 bytes");
    static_assert(tas::addr::kHookDispatchRenderWorkers == 8U &&
                  tas::addr::kRvaDispatchRenderWorkers == 0x0229CD20U,
                  "Turbo Tier-2 sRender::dispatchRenderWorkers Hook #8 RVA mismatch");
    // Guarantee ZERO overlap with cD3DRender::present (RVA 0x023AA290U) so mhw_hfi / mhw_rng Present hooks never conflict
    constexpr std::uint32_t kRvaD3DRenderPresent = 0x023AA290U;
    for (std::size_t i = 0; i < tas::addr::kHookCount; ++i) {
        const std::uint32_t rva = tas::addr::kHookSpecs[i].rva;
        EXPECT(rva + tas::addr::kHookSpecs[i].patchLen <= kRvaD3DRenderPresent || rva >= kRvaD3DRenderPresent + 16U,
               "Hook %zu (%s) overlaps cD3DRender::present!", i, tas::addr::kHookSpecs[i].name);
    }
    const std::string textPath = GetTextBinPathFromEnv();
    if (textPath.empty()) {
        std::printf("[SKIP] Test 1: MHW_TEXT_BIN not set -- skipping 27-hook text_1523.bin byte check.\n");
        return true;
    }

    FILE* f = nullptr;
    EXPECT(fopen_s(&f, textPath.c_str(), "rb") == 0 && f != nullptr,
           "Failed to open %s", textPath.c_str());

    std::fseek(f, 0, SEEK_END);
    const long fileSize = std::ftell(f);
    std::rewind(f);
    EXPECT(fileSize >= 0x02400000L, "Unexpected text_1523.bin size: %ld", fileSize);

    constexpr std::uint32_t kTextSectionRva = 0x00001000U; // .text starts at 0x140001000

    for (std::size_t i = 0; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& spec = tas::addr::kHookSpecs[i];
        EXPECT(spec.rva >= kTextSectionRva, "Hook %zu (%s) RVA below .text", i, spec.name);
        EXPECT(spec.patchLen >= 5U && spec.patchLen <= 15U,
               "Hook %zu (%s) invalid patchLen %u", i, spec.name, static_cast<unsigned>(spec.patchLen));
        EXPECT((spec.rva & 0xFU) == 0U,
               "Hook %zu (%s) RVA 0x%X not 16-byte aligned", i, spec.name, spec.rva);

        const long off = static_cast<long>(spec.rva - kTextSectionRva);
        EXPECT(off + 16L <= fileSize, "Hook %zu (%s) out of range in text_1523.bin", i, spec.name);

        std::uint8_t diskBytes[16]{};
        std::fseek(f, off, SEEK_SET);
        const std::size_t rd = std::fread(diskBytes, 1U, 16U, f);
        EXPECT(rd == 16U, "Short read for hook %zu (%s)", i, spec.name);

        if (std::memcmp(diskBytes, spec.prologue, 16U) != 0) {
            std::printf("  [FAIL] Prologue mismatch for Hook[%zu] %s @ RVA 0x%07X:\n", i, spec.name, spec.rva);
            std::printf("    expected: ");
            for (int b = 0; b < 16; ++b) std::printf("%02X ", spec.prologue[b]);
            std::printf("\n    actual  : ");
            for (int b = 0; b < 16; ++b) std::printf("%02X ", diskBytes[b]);
            std::printf("\n");
            std::fclose(f);
            ++g_failed;
            return false;
        }
    }

    // Also verify Patch P1 (`cUnit::stampCurFrameDrawnPassMask @ 0x1422290F0`, 16B-aligned)
    {
        constexpr std::uint32_t p1Rva = tas::addr::kRvaStampCurFrameDrawnPassMask;
        static_assert((tas::addr::kRvaStampCurFrameDrawnPassMask & 0xFU) == 0U,
                      "Patch P1 RVA must be 16-byte aligned");
        const long p1Off = static_cast<long>(p1Rva - kTextSectionRva);
        EXPECT(p1Off + 16L <= fileSize, "Patch P1 out of range in text_1523.bin");
        std::uint8_t p1Disk[16]{};
        std::fseek(f, p1Off, SEEK_SET);
        EXPECT(std::fread(p1Disk, 1U, 16U, f) == 16U, "Short read for Patch P1");
        EXPECT(std::memcmp(p1Disk, tas::addr::kPatchP1OrigBytes, 16U) == 0,
               "Patch P1 original 16B mismatch against text_1523.bin @ 0x%07X", p1Rva);
        EXPECT(tas::addr::kPatchP1PatchedBytes[7] == 0xF0U &&
               tas::addr::kPatchP1PatchedBytes[8] == 0x09U &&
               tas::addr::kPatchP1PatchedBytes[9] == 0x41U &&
               tas::addr::kPatchP1PatchedBytes[10] == 0x54U &&
               tas::addr::kPatchP1PatchedBytes[11] == 0xC3U,
               "Patch P1 patched bytes must encode `lock or [rcx+0x54], eax; ret`");
    }

    // Also verify cSteamSession join-block RVAs (0x021E68F0 applyLobbyTypeAndJoinable & 0x021E53B8 host lock check)
    {
        const long applyOff = static_cast<long>(tas::addr::kRvaSteamSessionApplyLobbyType - kTextSectionRva);
        EXPECT(applyOff + static_cast<long>(sizeof(tas::addr::kSteamSessionApplyLobbyTypeProto)) <= fileSize,
               "cSteamSession::applyLobbyTypeAndJoinable out of range in text_1523.bin");
        std::uint8_t applyDisk[sizeof(tas::addr::kSteamSessionApplyLobbyTypeProto)]{};
        std::fseek(f, applyOff, SEEK_SET);
        EXPECT(std::fread(applyDisk, 1U, sizeof(applyDisk), f) == sizeof(applyDisk),
               "Short read for cSteamSession::applyLobbyTypeAndJoinable");
        EXPECT(std::memcmp(applyDisk, tas::addr::kSteamSessionApplyLobbyTypeProto, sizeof(applyDisk)) == 0,
               "cSteamSession::applyLobbyTypeAndJoinable 17B mismatch against text_1523.bin @ 0x%07X",
               tas::addr::kRvaSteamSessionApplyLobbyType);

        const long chkOff = static_cast<long>(tas::addr::kRvaSteamSessionJoinReqLockChk - kTextSectionRva);
        EXPECT(chkOff + static_cast<long>(sizeof(tas::addr::kSteamSessionJoinReqLockChkBytes)) <= fileSize,
               "cSteamSession::onJoinRequest lock check out of range in text_1523.bin");
        std::uint8_t chkDisk[sizeof(tas::addr::kSteamSessionJoinReqLockChkBytes)]{};
        std::fseek(f, chkOff, SEEK_SET);
        EXPECT(std::fread(chkDisk, 1U, sizeof(chkDisk), f) == sizeof(chkDisk),
               "Short read for cSteamSession::onJoinRequest lock check");
        EXPECT(std::memcmp(chkDisk, tas::addr::kSteamSessionJoinReqLockChkBytes, sizeof(chkDisk)) == 0,
               "cSteamSession::onJoinRequest lock check 15B mismatch against text_1523.bin @ 0x%07X",
               tas::addr::kRvaSteamSessionJoinReqLockChk);

        // Verify sMhCollision::ctor vtable LEA (`0x01AC5584`: lea rax,[rip+0x01932DA5]; mov [rbx],rax -> 0x033F8330)
        const long collOff = static_cast<long>(tas::addr::kRvaMhCollisionCtorVftLea - kTextSectionRva);
        EXPECT(collOff + static_cast<long>(sizeof(tas::addr::kMhCollisionCtorVftLeaBytes)) <= fileSize,
               "sMhCollision::ctor vtable LEA out of range in text_1523.bin");
        std::uint8_t collDisk[sizeof(tas::addr::kMhCollisionCtorVftLeaBytes)]{};
        std::fseek(f, collOff, SEEK_SET);
        EXPECT(std::fread(collDisk, 1U, sizeof(collDisk), f) == sizeof(collDisk),
               "Short read for sMhCollision::ctor vtable LEA");
        EXPECT(std::memcmp(collDisk, tas::addr::kMhCollisionCtorVftLeaBytes, sizeof(collDisk)) == 0,
               "sMhCollision::ctor vtable LEA 10B mismatch against text_1523.bin @ 0x%07X",
               tas::addr::kRvaMhCollisionCtorVftLea);
        std::int32_t disp = 0;
        std::memcpy(&disp, collDisk + 3U, sizeof(disp));
        const std::uint32_t resolvedVftRva = static_cast<std::uint32_t>(
            static_cast<std::int64_t>(tas::addr::kRvaMhCollisionCtorVftLea + 7U) + disp);
        EXPECT(resolvedVftRva == tas::addr::kRvaMhCollisionVft,
               "sMhCollision::vft RVA mismatch: LEA resolves 0x%07X vs kRvaMhCollisionVft 0x%07X",
               resolvedVftRva, tas::addr::kRvaMhCollisionVft);

        // Verify the 4 sUnit::moveLine queue-drain engine helper prologues + cWwiseUpdateThread::wake against text_1523.bin
        struct QueueHelperCheck {
            const char*         name;
            std::uint32_t       rva;
            const std::uint8_t* proto;
            std::size_t         len;
        };
        const QueueHelperCheck kQueueHelpers[6] = {
            { "cUnit::genericSetup",      tas::addr::kRvaUnitGenericSetup,      tas::addr::kUnitGenericSetupProto,      sizeof(tas::addr::kUnitGenericSetupProto) },
            { "sUnit::onUnitKill",        tas::addr::kRvaUnitOnKill,            tas::addr::kUnitOnKillProto,            sizeof(tas::addr::kUnitOnKillProto) },
            { "MtArray<void*>::remove",   tas::addr::kRvaMtArrayRemovePtr,      tas::addr::kMtArrayRemovePtrProto,      sizeof(tas::addr::kMtArrayRemovePtrProto) },
            { "MtArray<void*>::reserve",  tas::addr::kRvaMtArrayGrowPtr,        tas::addr::kMtArrayGrowPtrProto,        sizeof(tas::addr::kMtArrayGrowPtrProto) },
            { "cWwiseUpdateThread::wake", tas::addr::kRvaWwiseUpdateThreadWake, tas::addr::kWwiseUpdateThreadWakeProto, sizeof(tas::addr::kWwiseUpdateThreadWakeProto) },
            { "sCamera::move",            tas::addr::kRvaSCameraMove,           tas::addr::kSCameraMoveProto,           sizeof(tas::addr::kSCameraMoveProto) }
        };
        for (const auto& qh : kQueueHelpers) {
            const long qOff = static_cast<long>(qh.rva - kTextSectionRva);
            EXPECT(qOff >= 0 && qOff + static_cast<long>(qh.len) <= fileSize,
                   "Queue helper %s out of range in text_1523.bin", qh.name);
            std::uint8_t qDisk[16]{};
            std::fseek(f, qOff, SEEK_SET);
            EXPECT(std::fread(qDisk, 1U, qh.len, f) == qh.len, "Short read for %s", qh.name);
            EXPECT(std::memcmp(qDisk, qh.proto, qh.len) == 0,
                   "Queue helper %s 12B prologue mismatch against text_1523.bin @ 0x%07X", qh.name, qh.rva);
        }
    }

    std::fclose(f);
    std::printf("[PASS] All %zu hook prologues + Patch P1 + cSteamSession + sMhCollision::vft + 4 MoveLine queue helpers + cWwiseUpdateThread::wake match %s byte-for-byte!\n",
                tas::addr::kHookCount, textPath.c_str());
    return true;
}

// ---- Test 2: `PagedFrameBuffer` Multi-Page Growth & O(1) Clear / Resize ----

bool Test_PagedFrameBuffer() {
    tas::PagedFrameBuffer buf;
    EXPECT(buf.empty() && buf.size() == 0U && buf.allocatedPageCount() == 0U,
           "Fresh PagedFrameBuffer not empty");

    EXPECT(buf.prewarmPages(2U) == 2U, "prewarmPages(2) failed");
    EXPECT(buf.allocatedPageCount() == 2U, "Expected 2 prewarmed pages");

    // Push 10,000 frames across 3 pages (kPageSize == 4096 -> 4096*2 + 1808)
    constexpr std::uint32_t kCount = 10000U;
    for (std::uint32_t i = 0U; i < kCount; ++i) {
        tas::TasFrame f{};
        f.pad[0].on       = (i & 1U) ? tas::kPadBitY : tas::kPadBitB;
        f.cmdButtons      = static_cast<std::uint64_t>(i);
        f.kbmHotbarOn     = static_cast<std::uint16_t>(i & tas::kHotbarAllMask);
        f.camYaw          = static_cast<float>(i) * 0.001f;
        f.hasCamOverride  = 1U;
        EXPECT(buf.pushBack(f), "pushBack failed at frame %u", i);
    }

    EXPECT(buf.size() == kCount, "Expected size %u, got %u", kCount, buf.size());
    EXPECT(buf.allocatedPageCount() == 3U, "Expected 3 allocated pages, got %u", buf.allocatedPageCount());

    for (std::uint32_t idx : {0U, 4095U, 4096U, 8191U, 8192U, 9999U}) {
        tas::TasFrame f{};
        EXPECT(buf.tryGet(idx, f), "tryGet(%u) failed", idx);
        EXPECT(f.cmdButtons == idx, "Frame %u cmdButtons mismatch", idx);
        EXPECT(f.kbmHotbarOn == static_cast<std::uint16_t>(idx & tas::kHotbarAllMask),
               "Frame %u kbmHotbarOn mismatch", idx);
    }

    // O(1) shrink keeps pages allocated
    EXPECT(buf.resize(5000U) && buf.size() == 5000U, "resize shrink failed");
    EXPECT(buf.allocatedPageCount() == 3U, "Shrink unexpectedly freed pages");
    EXPECT(buf[4999U].cmdButtons == 4999U, "Frame 4999 corrupted after shrink");

    // Grow across page boundary zero-fills newly revealed frames
    EXPECT(buf.resize(13000U) && buf.size() == 13000U, "resize grow failed");
    EXPECT(buf.allocatedPageCount() == 4U, "Expected 4 pages after grow to 13000");
    EXPECT(buf[5000U].cmdButtons == 0ULL && buf[12999U].cmdButtons == 0ULL,
           "Newly grown frames not zero-filled");

    // O(1) clear resets count without freeing pages
    buf.clear();
    EXPECT(buf.empty() && buf.size() == 0U, "clear() failed");
    EXPECT(buf.allocatedPageCount() == 4U, "clear() should retain preallocated pages");

    buf.freeAllPages();
    EXPECT(buf.allocatedPageCount() == 0U, "freeAllPages() failed");

    std::printf("[PASS] PagedFrameBuffer multi-page growth, O(1) clear & resize verified!\n");
    return true;
}

// ---- Test 3: `.mtas` v1 Round-Trip (`F1-F4`, `K1-K8`, `CAM->` Interp, RLE) ----

bool Test_MtasV1RoundTrip() {
    // Regression for the Windows conversion helpers used by every tape path operation.
    // Both Win32 sizing queries below include the terminating NUL, while the returned
    // C++ strings intentionally do not.
    {
        const char* asciiPath = "C:\\MHW\\tas\\fatalis_gs_ta.mtas";
        std::wstring asciiWide;
        std::string asciiRoundTrip;
        EXPECT(tas::tape_detail::Utf8ToWide(asciiPath, asciiWide),
               "Utf8ToWide rejected an ASCII absolute path");
        EXPECT(tas::tape_detail::WideToUtf8(asciiWide.c_str(), asciiRoundTrip) &&
               asciiRoundTrip == asciiPath,
               "ASCII path conversion round-trip mismatch");

        const wchar_t unicodePath[] = L"C:\\MHW\\tas\\致命龙大剑.mtas";
        std::string unicodeUtf8;
        std::wstring unicodeRoundTrip;
        EXPECT(tas::tape_detail::WideToUtf8(unicodePath, unicodeUtf8),
               "WideToUtf8 rejected a Unicode absolute path");
        EXPECT(tas::tape_detail::Utf8ToWide(unicodeUtf8.c_str(), unicodeRoundTrip) &&
               unicodeRoundTrip == unicodePath,
               "Unicode path conversion round-trip mismatch");

        std::wstring emptyWide;
        std::string emptyUtf8;
        EXPECT(!tas::tape_detail::Utf8ToWide("", emptyWide) &&
               !tas::tape_detail::WideToUtf8(L"", emptyUtf8),
               "Empty path conversion should fail without writing output");

        wchar_t absPathW[MAX_PATH]{};
        EXPECT(::GetFullPathNameW(L"build\\test_utf8_exists.mtas", MAX_PATH, absPathW, nullptr) > 0U,
               "GetFullPathNameW failed for the absolute path regression");
        HANDLE h = ::CreateFileW(absPathW, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                 FILE_ATTRIBUTE_NORMAL, nullptr);
        EXPECT(h != INVALID_HANDLE_VALUE, "CreateFileW failed for the absolute path regression");
        ::CloseHandle(h);
        std::string absPathUtf8;
        const bool convertedAbs = tas::tape_detail::WideToUtf8(absPathW, absPathUtf8);
        const bool existsAbs = convertedAbs && tas::engine_detail::FileExistsUtf8(absPathUtf8);
        EXPECT(::DeleteFileW(absPathW) != 0, "DeleteFileW failed for the absolute path regression");
        EXPECT(convertedAbs, "WideToUtf8 failed for the absolute path regression");
        EXPECT(existsAbs,
               "FileExistsUtf8 rejected an existing absolute path: %s", absPathUtf8.c_str());
    }

    const std::string authored =
        "# MHW:I 15.23 Fatalis P1 Test Tape\n"
        "[meta]\n"
        "format_version = 1\n"
        "game_build = \"15.23-15539686\"\n"
        "quest_id = 66845\n"
        "fps = 60.0000\n"
        "rerecords = 7\n"
        "branch = \"p1_sheathe_cancel\"\n"
        "parent_branch = \"main@120\"\n"
        "\n"
        "[betterinq]\n"
        "set_id = 2\n"
        "set_name = \"Fatalis GS Frostcraft\"\n"
        "food_id = 3\n"
        "palico_deploy = false\n"
        "\n"
        "[rng]\n"
        "master_seed = 0x1A2B3C4D5E6F7788\n"
        "thk_preset = \"fatalis_p1_nasty\"\n"
        "thk_preset_sha256 = \"0123456789abcdef\"\n"
        "thk_disabled_tags = \"far_multi\"\n"
        "crit_mode = \"seq 111111\"\n"
        "crit_rate = \"auto\"\n"
        "\n"
        "[markers]\n"
        "0 = \"camp_f0\"\n"
        "12 = \"sheathe_cancel_slot\"\n"
        "\n"
        "[inputs]\n"
        "  5 | RB           | L@0:1.0    | = | CAM(-0.2000, 1.0000)   # sprint\n"
        "  4 | Y            | L(0,0)     | = | CAM->(-0.1000, 1.4000) # 4F smooth camera interp\n"
        "  1 | F1           | L(0,0)     | = | =                      # select shortcut bar 1\n"
        "  1 | F2+K1        | L(0,0)     | = | =                      # F2 + key 1\n"
        "  1 | F3+F4+K4+K8  | L(0.5,-0.5)| R(0.25,0.0) T(0.75,0.25) | CAM(-0.1000, 1.4000)\n"
        "  2 | NONE         | L(0,0)     | = | =\n";

    tas::PagedFrameBuffer parsed;
    tas::TasTapeMeta meta{};
    std::vector<tas::TasTapeMarker> markers;
    std::string err;
    EXPECT(tas::ParseTapeMtas(authored, parsed, meta, markers, &err),
           "ParseTapeMtas failed: %s", err.c_str());

    EXPECT(parsed.size() == 14U, "Expected 14 frames, got %u", parsed.size());
    EXPECT(meta.questId == 66845U && meta.rerecords == 7U, "Meta fields mismatch");
    EXPECT(meta.branch == "p1_sheathe_cancel" && meta.parentBranch == "main@120", "Branch meta mismatch");
    EXPECT(meta.biqSetId == 2 && meta.biqFoodId == 3 && !meta.biqPalicoDeploy, "BetterINQ meta mismatch");
    EXPECT(meta.rngMasterSeed == 0x1A2B3C4D5E6F7788ULL && meta.rngThkPreset == "fatalis_p1_nasty", "RNG meta mismatch");
    EXPECT(markers.size() == 2U && markers[1].frame == 12U && markers[1].name == "sheathe_cancel_slot", "Markers mismatch");

    // Verify RLE rising edge on frame 0 vs hold on frame 1
    EXPECT((parsed[0].pad[0].on & tas::kPadBitRB) != 0U && (parsed[0].pad[0].trg & tas::kPadBitRB) != 0U,
           "Frame 0 RB rising edge missing");
    EXPECT((parsed[1].pad[0].on & tas::kPadBitRB) != 0U && (parsed[1].pad[0].trg & tas::kPadBitRB) == 0U,
           "Frame 1 RB should be hold without rising edge");
    EXPECT(std::fabs(parsed[0].pad[0].ly - 1.0f) < 1e-4f, "L@0:1.0 should map to ly=+1.0");

    // Verify 4-frame `CAM->` linear interpolation from (-0.20, 1.00) to (-0.10, 1.40)
    // step 0..3 -> t = 0.25, 0.50, 0.75, 1.00
    for (std::uint32_t s = 0U; s < 4U; ++s) {
        const float t = static_cast<float>(s + 1U) / 4.0f;
        const float expP = -0.20f + 0.10f * t;
        const float expY =  1.00f + 0.40f * t;
        const tas::TasFrame& f = parsed[5U + s];
        EXPECT(f.hasCamOverride == 1U, "CAM-> frame %u missing override", 5U + s);
        EXPECT(std::fabs(f.camPitch - expP) < 1e-4f && std::fabs(f.camYaw - expY) < 1e-4f,
               "CAM-> interp mismatch at frame %u: got (%.5f,%.5f) exp (%.5f,%.5f)",
               5U + s, f.camPitch, f.camYaw, expP, expY);
    }

    // Verify KBM F1-F4 + K1-K8 bits & edge synthesis
    EXPECT(parsed[9].kbmHotbarOn == tas::kHotbarBitF1 && parsed[9].kbmHotbarTrig == tas::kHotbarBitF1,
           "Frame 9 F1 mismatch");
    EXPECT(parsed[10].kbmHotbarOn == (tas::kHotbarBitF2 | tas::kHotbarBitK1) &&
           parsed[10].kbmHotbarTrig == (tas::kHotbarBitF2 | tas::kHotbarBitK1) &&
           parsed[10].kbmHotbarRel == tas::kHotbarBitF1,
           "Frame 10 F2+K1 edges mismatch");
    const std::uint16_t exp11 = tas::kHotbarBitF3 | tas::kHotbarBitF4 | tas::kHotbarBitK4 | tas::kHotbarBitK8;
    EXPECT(parsed[11].kbmHotbarOn == exp11 && parsed[11].kbmHotbarTrig == exp11,
           "Frame 11 F3+F4+K4+K8 mismatch");
    EXPECT(std::fabs(parsed[11].pad[0].lt - 0.75f) < 1e-3f &&
           std::fabs(parsed[11].pad[0].rt - 0.25f) < 1e-3f,
           "Frame 11 analog triggers mismatch");

    // Save to disk, reload, and verify exact frame-by-frame equivalence!
    const char* tmpPath = "build\\test_roundtrip.mtas";
    EXPECT(tas::SaveTapeMtas(tmpPath, parsed, meta, markers, &err),
           "SaveTapeMtas failed: %s", err.c_str());

    tas::PagedFrameBuffer reloaded;
    tas::TasTapeMeta meta2{};
    std::vector<tas::TasTapeMarker> markers2;
    EXPECT(tas::LoadTapeMtas(tmpPath, reloaded, meta2, markers2, &err),
           "LoadTapeMtas failed: %s", err.c_str());
    ::DeleteFileA(tmpPath);

    EXPECT(reloaded.size() == parsed.size(), "Reloaded frame count mismatch: %u vs %u",
           reloaded.size(), parsed.size());
    EXPECT(meta2.questId == meta.questId && meta2.rngMasterSeed == meta.rngMasterSeed &&
           meta2.branch == meta.branch && markers2.size() == markers.size(),
           "Reloaded metadata/markers mismatch");

    for (std::uint32_t i = 0U; i < parsed.size(); ++i) {
        EXPECT(tas::TasFrameEqual(parsed[i], reloaded[i], 1e-4f),
               "Round-trip frame %u mismatch!", i);
    }

    // Also verify 100% lossless round-trip of recorded multi-channel frames
    // (distinct cPad[0] stick-dir bits, cPad[1] UI auto-repeat, explicit cmdButtons, KBM repeat)
    tas::PagedFrameBuffer recBuf;
    tas::TasFrame rf0{};
    rf0.pad[0].on  = tas::kPadBitY | 0x00010000U; // Y + stick-dir bit
    rf0.pad[0].trg = tas::kPadBitY | 0x00010000U;
    rf0.pad[0].lx  = 0.35f; rf0.pad[0].ly = 0.80f; rf0.pad[0].lMag = std::sqrt(0.35f * 0.35f + 0.80f * 0.80f);
    rf0.pad[1].on  = tas::kPadBitLB | tas::kPadBitDR;
    rf0.pad[1].trg = tas::kPadBitLB;
    rf0.pad[1].rep = tas::kPadBitDR; // UI repeat!
    rf0.pad[1].lx  = 0.35f; rf0.pad[1].ly = 0.80f; rf0.pad[1].lMag = rf0.pad[0].lMag;
    rf0.cmdButtons = (1ULL << tas::kCmdBitAtk1) | (1ULL << 30);
    rf0.cmdLx      = 0.40f; rf0.cmdLy = 0.75f;
    rf0.kbmHotbarOn   = tas::kHotbarBitF1 | tas::kHotbarBitK3;
    rf0.kbmHotbarTrig = tas::kHotbarBitF1;
    rf0.kbmHotbarRep  = tas::kHotbarBitK3;
    rf0.hasCamOverride = 1U;
    rf0.camPitch = -0.15f; rf0.camYaw = 2.25f;
    rf0.flags = static_cast<std::uint8_t>(
        tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1 |
        tas::kTasFrameFlagHasCmdCtrl | tas::kTasFrameFlagHasCam | tas::kTasFrameFlagHasKbm);
    EXPECT(recBuf.pushBack(rf0), "pushBack recorded frame failed");

    std::string recText;
    tas::TasTapeMeta recMeta{};
    std::vector<tas::TasTapeMarker> recMarkers;
    EXPECT(tas::SerializeTapeMtas(recBuf, recMeta, recMarkers, recText, &err),
           "SerializeTapeMtas (recorded) failed: %s", err.c_str());

    tas::PagedFrameBuffer recReloaded;
    EXPECT(tas::ParseTapeMtas(recText, recReloaded, recMeta, recMarkers, &err),
           "ParseTapeMtas (recorded) failed: %s", err.c_str());
    EXPECT(recReloaded.size() == 1U && tas::TasFrameEqual(rf0, recReloaded[0], 1e-4f),
           "Recorded multi-channel frame failed lossless round-trip!");

    // Regression (#22.5): partial P1R-only / P1L-only / P1T-only divergence MUST inherit untouched pad[1] channels from pad[0]
    tas::PagedFrameBuffer p1PartialBuf;
    // Frame 0: P1R-only differs (radial menu RS flick while walking & holding LT/RT on pad[0])
    tas::TasFrame pfR{};
    pfR.pad[0].on   = tas::kPadBitLB | tas::kPadBitLT;
    pfR.pad[0].trg  = tas::kPadBitLB | tas::kPadBitLT;
    pfR.pad[0].lx   = 0.60f; pfR.pad[0].ly = -0.40f; pfR.pad[0].lMag = std::sqrt(0.60f * 0.60f + 0.40f * 0.40f);
    pfR.pad[0].rx   = 0.00f; pfR.pad[0].ry =  0.00f; pfR.pad[0].rMag = 0.0f;
    pfR.pad[0].lt   = 0.85f; pfR.pad[0].rt =  0.30f;
    pfR.pad[1]      = pfR.pad[0];
    pfR.pad[1].rx   = 0.90f; pfR.pad[1].ry =  0.25f; pfR.pad[1].rMag = std::sqrt(0.90f * 0.90f + 0.25f * 0.25f);
    pfR.cmdLx       = pfR.pad[0].lx; pfR.cmdLy = pfR.pad[0].ly;
    pfR.cmdRx       = pfR.pad[0].rx; pfR.cmdRy = pfR.pad[0].ry;
    pfR.flags       = static_cast<std::uint8_t>(tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1);
    EXPECT(p1PartialBuf.pushBack(pfR), "pushBack P1R-only frame failed");

    // Frame 1: P1L-only differs while P1R & P1T match pad[0]
    tas::TasFrame pfL{};
    pfL.pad[0].on   = tas::kPadBitLB | tas::kPadBitLT;
    pfL.pad[0].lx   = 0.20f; pfL.pad[0].ly = 0.50f; pfL.pad[0].lMag = std::sqrt(0.20f * 0.20f + 0.50f * 0.50f);
    pfL.pad[0].rx   = -0.30f; pfL.pad[0].ry = 0.40f; pfL.pad[0].rMag = std::sqrt(0.30f * 0.30f + 0.40f * 0.40f);
    pfL.pad[0].lt   = 0.70f; pfL.pad[0].rt = 0.15f;
    pfL.pad[1]      = pfL.pad[0];
    pfL.pad[1].lx   = -0.50f; pfL.pad[1].ly = 0.10f; pfL.pad[1].lMag = std::sqrt(0.50f * 0.50f + 0.10f * 0.10f);
    pfL.cmdLx       = pfL.pad[0].lx; pfL.cmdLy = pfL.pad[0].ly;
    pfL.cmdRx       = pfL.pad[0].rx; pfL.cmdRy = pfL.pad[0].ry;
    pfL.flags       = static_cast<std::uint8_t>(tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1);
    EXPECT(p1PartialBuf.pushBack(pfL), "pushBack P1L-only frame failed");

    // Frame 2: P1T-only differs while P1L & P1R match pad[0]
    tas::TasFrame pfT{};
    pfT.pad[0].on   = tas::kPadBitLB | tas::kPadBitLT;
    pfT.pad[0].lx   = 0.45f; pfT.pad[0].ly = 0.45f; pfT.pad[0].lMag = std::sqrt(0.45f * 0.45f + 0.45f * 0.45f);
    pfT.pad[0].rx   = 0.10f; pfT.pad[0].ry = -0.20f; pfT.pad[0].rMag = std::sqrt(0.10f * 0.10f + 0.20f * 0.20f);
    pfT.pad[0].lt   = 0.90f; pfT.pad[0].rt = 0.10f;
    pfT.pad[1]      = pfT.pad[0];
    pfT.pad[1].lt   = 0.25f; pfT.pad[1].rt = 0.65f;
    pfT.cmdLx       = pfT.pad[0].lx; pfT.cmdLy = pfT.pad[0].ly;
    pfT.cmdRx       = pfT.pad[0].rx; pfT.cmdRy = pfT.pad[0].ry;
    pfT.flags       = static_cast<std::uint8_t>(tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1);
    EXPECT(p1PartialBuf.pushBack(pfT), "pushBack P1T-only frame failed");

    std::string p1Text;
    tas::TasTapeMeta p1Meta{};
    std::vector<tas::TasTapeMarker> p1Markers;
    EXPECT(tas::SerializeTapeMtas(p1PartialBuf, p1Meta, p1Markers, p1Text, &err),
           "SerializeTapeMtas (partial P1) failed: %s", err.c_str());
    tas::PagedFrameBuffer p1Reloaded;
    EXPECT(tas::ParseTapeMtas(p1Text, p1Reloaded, p1Meta, p1Markers, &err),
           "ParseTapeMtas (partial P1) failed: %s", err.c_str());
    EXPECT(p1Reloaded.size() == 3U, "Partial P1 reload expected 3 frames");
    for (std::uint32_t i = 0U; i < 3U; ++i) {
        EXPECT(tas::TasFrameEqual(p1PartialBuf[i], p1Reloaded[i], 1e-4f),
               "Partial P1 round-trip frame %u clobbered untouched pad[1] channels!", i);
    }

    // Regression (#60 §2): Full KBM (102 PL incl. F/B=25 Wingdrake, E/X=28, WASD, F1+K1 + 64-bit UI + activeDevice)
    // + sMhMouse (PL + UI buttons & signed wheel) + neutral RLE frames MUST round-trip 100% bit-for-bit!
    tas::PagedFrameBuffer kbmMouseBuf;
    // Frame 0: KBM Wingdrake Interact `F` (action 25 -> plOn[0] bit 25) + UI confirm + Mouse PL LMB + wheel -1 + UI wheel +1
    tas::TasFrame km0{};
    km0.flags = static_cast<std::uint8_t>(
        tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1 |
        tas::kTasFrameFlagHasCmdCtrl | tas::kTasFrameFlagHasKbm |
        tas::kTasFrameFlagHasKbmFull | tas::kTasFrameFlagHasMouse | tas::kTasFrameFlagHasCam);
    km0.activeDevice   = 1U;
    km0.kbm.plOn[0]    = (1U << 25) | (1U << 28) | (1U << 12); // F (Wingdrake) + E + W
    km0.kbm.plTrig[0]  = (1U << 25);                           // Rising edge F
    km0.kbm.plOn[1]    = (static_cast<std::uint32_t>(tas::kHotbarBitF1 | tas::kHotbarBitK2) << 14);
    km0.kbm.plTrig[1]  = (static_cast<std::uint32_t>(tas::kHotbarBitF1 | tas::kHotbarBitK2) << 14);
    km0.kbmHotbarOn    = tas::kHotbarBitF1 | tas::kHotbarBitK2;
    km0.kbmHotbarTrig  = tas::kHotbarBitF1 | tas::kHotbarBitK2;
    km0.kbm.uiOn       = 0x0000000100000005ULL;
    km0.kbm.uiTrig     = 0x0000000100000001ULL;
    km0.mouse.plWheel  = -1;
    km0.mouse.plOn     = 0x01U;
    km0.mouse.plTrig   = 0x01U;
    km0.mouse.uiWheel  = 2;
    km0.mouse.uiOn     = 0x02U;
    km0.mouse.uiRep    = 0x02U;
    km0.hasCamOverride = 1U;
    km0.camPitch       = -0.05f;
    km0.camYaw         = 1.25f;
    EXPECT(kbmMouseBuf.pushBack(km0), "pushBack KBM+Mouse frame 0 failed");

    // Frames 1..4: 4 consecutive neutral recorded KBM+Mouse frames (must compress via RLE and keep HasKbmFull/HasMouse!)
    for (int r = 0; r < 4; ++r) {
        tas::TasFrame kmIdle{};
        kmIdle.flags = static_cast<std::uint8_t>(
            tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1 |
            tas::kTasFrameFlagHasCmdCtrl | tas::kTasFrameFlagHasKbmFull |
            tas::kTasFrameFlagHasMouse | tas::kTasFrameFlagHasCam);
        kmIdle.activeDevice   = 0U;
        kmIdle.hasCamOverride = 1U;
        kmIdle.camPitch       = -0.05f;
        kmIdle.camYaw         = 1.25f;
        if (r == 0) {
            kmIdle.kbm.plRel[0] = (1U << 25) | (1U << 28) | (1U << 12);
            kmIdle.kbm.plRel[1] = (static_cast<std::uint32_t>(tas::kHotbarBitF1 | tas::kHotbarBitK2) << 14);
            kmIdle.kbmHotbarRel = tas::kHotbarBitF1 | tas::kHotbarBitK2;
            kmIdle.flags       |= tas::kTasFrameFlagHasKbm;
            kmIdle.mouse.plRel  = 0x01U;
        }
        EXPECT(kbmMouseBuf.pushBack(kmIdle), "pushBack KBM+Mouse idle frame failed");
    }

    const tas::TasInputCoverageStats cov = tas::ComputeInputCoverageStats(kbmMouseBuf);
    EXPECT(cov.totalFrames == 5U && cov.kbmFullFrames == 2U && cov.hotbarFrames == 2U &&
           cov.mouseFrames == 2U && cov.camFrames == 5U,
           "ComputeInputCoverageStats mismatch (tot=%u kbm=%u hb=%u mouse=%u cam=%u)",
           cov.totalFrames, cov.kbmFullFrames, cov.hotbarFrames, cov.mouseFrames, cov.camFrames);

    std::string kmText;
    tas::TasTapeMeta kmMeta{};
    std::vector<tas::TasTapeMarker> kmMarkers;
    EXPECT(tas::SerializeTapeMtas(kbmMouseBuf, kmMeta, kmMarkers, kmText, &err),
           "SerializeTapeMtas (KBM+Mouse) failed: %s", err.c_str());
    tas::PagedFrameBuffer kmReloaded;
    EXPECT(tas::ParseTapeMtas(kmText, kmReloaded, kmMeta, kmMarkers, &err),
           "ParseTapeMtas (KBM+Mouse) failed: %s", err.c_str());
    EXPECT(kmReloaded.size() == 5U, "KBM+Mouse reload expected 5 frames, got %u", kmReloaded.size());
    for (std::uint32_t i = 0U; i < 5U; ++i) {
        EXPECT(tas::TasFrameBitExactEqual(kbmMouseBuf[i], kmReloaded[i]),
               "KBM+Mouse lossless round-trip mismatch at frame %u!", i);
    }

    // Regression (#73 #4 + #77/#79): 0-ULP IEEE-754 bit-exact float round-trip (`%.9g`, LM/RM/P1LM/P1RM,
    // no lossy CAM-> approximation on save) + `[meta]` shortcut_page / active_device persistence & legacy default=0!
    EXPECT(meta.shortcutPage == 0 && meta.initialActiveDevice == 0U,
           "Legacy tape without shortcut_page/active_device MUST default to (0, 0)");

    tas::PagedFrameBuffer bitBuf;
    tas::TasTapeMeta bitMeta{};
    bitMeta.shortcutPage        = 2;
    bitMeta.initialActiveDevice = 1U;
    std::vector<tas::TasTapeMarker> bitMarkers;
    for (int f = 0; f < 4; ++f) {
        tas::TasFrame bf{};
        bf.flags = static_cast<std::uint8_t>(
            tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1 |
            tas::kTasFrameFlagHasCmdCtrl | tas::kTasFrameFlagHasCam);
        bf.pad[0].on   = tas::kPadBitRB;
        bf.pad[0].trg  = (f == 0) ? tas::kPadBitRB : 0U;
        bf.pad[0].lx   = 0.986541748f - static_cast<float>(f) * 0.012345679f;
        bf.pad[0].ly   = -0.163512230f + static_cast<float>(f) * 0.007654321f;
        bf.pad[0].lMag = 0.999123454f; // Deliberately non-sqrt(x^2+y^2) to exercise LM(...) token!
        bf.pad[0].rx   = -0.331234574f + static_cast<float>(f) * 0.091234565f;
        bf.pad[0].ry   = 0.629876554f;
        bf.pad[0].rMag = 0.711654305f; // Exercises RM(...) token!
        bf.pad[0].lt   = 0.371234566f;
        bf.pad[0].rt   = 0.819876552f;
        bf.pad[1]      = bf.pad[0];
        bf.pad[1].lx   = 0.123456791f;
        bf.pad[1].ly   = -0.765432119f;
        bf.pad[1].lMag = 0.775312352f; // Exercises P1LM(...)
        bf.pad[1].rx   = 0.555555582f;
        bf.pad[1].ry   = -0.444444448f;
        bf.pad[1].rMag = 0.711111128f; // Exercises P1RM(...)
        bf.pad[1].lt   = 0.111111112f;
        bf.pad[1].rt   = 0.222222224f;
        bf.cmdButtons  = (1ULL << tas::kCmdBitDash);
        bf.cmdLx       = 0.986541688f; // 1-ULP distinct from pad[0].lx -> exercises CL(...)
        bf.cmdLy       = -0.163512215f;
        bf.cmdRx       = -0.331234545f;
        bf.cmdRy       = 0.629876494f;
        bf.hasCamOverride = 1U;
        // Linear-looking camera ramp (would previously have been lossily compressed to CAM->!)
        bf.camPitch    = 23.9442139f + static_cast<float>(f) * 0.10000123f;
        bf.camYaw      = 138.754318f + static_cast<float>(f) * 0.50000381f;
        EXPECT(bitBuf.pushBack(bf), "pushBack bit-exact frame %d failed", f);
    }

    std::string bitText;
    EXPECT(tas::SerializeTapeMtas(bitBuf, bitMeta, bitMarkers, bitText, &err),
           "SerializeTapeMtas (0-ULP) failed: %s", err.c_str());
    EXPECT(bitText.find("CAM->") == std::string::npos,
           "SerializeTapeMtas MUST NOT emit lossy CAM-> approximation on save!");
    EXPECT(bitText.find("shortcut_page = 2") != std::string::npos &&
           bitText.find("active_device = 1") != std::string::npos,
           "SerializeTapeMtas missing shortcut_page/active_device in [meta]!");

    tas::PagedFrameBuffer bitReloaded;
    tas::TasTapeMeta bitMeta2{};
    std::vector<tas::TasTapeMarker> bitMarkers2;
    EXPECT(tas::ParseTapeMtas(bitText, bitReloaded, bitMeta2, bitMarkers2, &err),
           "ParseTapeMtas (0-ULP) failed: %s", err.c_str());
    EXPECT(bitMeta2.shortcutPage == 2 && bitMeta2.initialActiveDevice == 1U,
           "Parsed shortcut_page/active_device mismatch (%d, %u)",
           bitMeta2.shortcutPage, static_cast<unsigned>(bitMeta2.initialActiveDevice));
    EXPECT(bitReloaded.size() == bitBuf.size(), "0-ULP reload frame count mismatch");
    for (std::uint32_t i = 0U; i < bitBuf.size(); ++i) {
        EXPECT(tas::TasFrameBitExactEqual(bitBuf[i], bitReloaded[i]),
               "0-ULP IEEE-754 bit-exact round-trip FAILED at frame %u!", i);
    }

    std::printf("[PASS] .mtas v1 round-trip (0-ULP float precision, LM/RM/P1LM/P1RM, shortcut_page/active_device, full KBM+Mouse) verified!\n");
    return true;
}
