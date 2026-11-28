// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Verification & Unit Test Suite
//  1. Static POD layout & size assertions
//  2. Exact byte-for-byte verification of ALL 7 hook prologues against `text_1523.bin`
//  3. `PagedFrameBuffer` multi-page growth & O(1) clear/resize
//  4. `.mtas` v1 round-trip (`F1-F4`, `K1-K8`, `CAM->` interp, RLE, `[meta]`/`[betterinq]`/`[rng]`/`[markers]`)
//  5. `.fp.bin` save/load + 1st-frame-divergence cause classification (all 6 causes)
//  6. `tas_hook` (`AtomicDetour` + `RelocatePrologueX64`) synthetic RWX buffer install/quiescence-unpatch
//  7. `BetterInqClient` parameter builder & offline graceful fallback
// ============================================================================
#include "tas_addresses.h"
#include "tas_betterinq.h"
#include "tas_engine.h"
#include "tas_hook.h"
#include "tas_renderskip.h"
#include "tas_tape.h"
#include "tas_telemetry.h"
#include "tas_types.h"
#include "studio_ipc_client.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <string>
#include <thread>
#include <vector>

namespace {

int g_failed = 0;

#define EXPECT(cond, msg, ...)                                                    \
    do {                                                                          \
        if (!(cond)) {                                                            \
            std::printf("  [FAIL] " msg "\n", ##__VA_ARGS__);                     \
            ++g_failed;                                                           \
            return false;                                                         \
        }                                                                         \
    } while (0)

std::string LocateText1523Bin() {
    char envBuf[1024]{};
    const DWORD n = ::GetEnvironmentVariableA("MHW_TEXT_BIN", envBuf, static_cast<DWORD>(sizeof(envBuf)));
    if (n > 0 && n < sizeof(envBuf)) {
        if (::GetFileAttributesA(envBuf) != INVALID_FILE_ATTRIBUTES) {
            return std::string(envBuf);
        }
    }
    const char* candidates[] = {
        "..\\..\\mhw_semantic\\index_final\\text_1523.bin",
        "..\\..\\..\\mhw_semantic\\index_final\\text_1523.bin",
        "mhw_semantic\\index_final\\text_1523.bin",
    };
    for (const char* cand : candidates) {
        if (::GetFileAttributesA(cand) != INVALID_FILE_ATTRIBUTES) {
            return std::string(cand);
        }
    }
    return {};
}

// ---- Test 1: Exact 9-Hook Prologue Byte Verification against `text_1523.bin` ----
bool Test_HookProloguesAgainstTextBin() {
    static_assert(tas::addr::kHookCount == 9U, "Expected 9 verified hooks (incl. sRender::dispatchRenderWorkers Hook #8)");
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
    const std::string textPath = LocateText1523Bin();
    EXPECT(!textPath.empty(), "Could not locate text_1523.bin (set MHW_TEXT_BIN)");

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

    std::fclose(f);
    std::printf("[PASS] All %zu hook prologues (16B each) match %s byte-for-byte!\n",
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

// ---- Test 4: `.fp.bin` Save/Load & 1st-Frame-Divergence Cause Classification ----
bool Test_FingerprintsAndCauses() {
    auto makeBaseSnap = [](std::uint32_t frame) {
        tas::TasTelemetrySnapshot s{};
        s.frame             = frame;
        s.hasPlayer         = 1U;
        s.hasFatalis        = 1U;
        s.plPos[0]          = 10.0f + static_cast<float>(frame) * 0.1f;
        s.plPos[1]          = 0.5f;
        s.plPos[2]          = -25.0f;
        s.plQuat[3]         = 1.0f;
        s.plActSet          = 1;
        s.plActId           = 42;
        s.plActTime         = 0.25f;
        s.plSharpness       = 350;
        s.gsChargeLevel     = 3;
        s.gsChargeTimer     = 1.15f;
        s.hitstopState      = -1;
        s.plCurStamina      = 150.0f;
        s.frostcraftGauge   = 100.0f;
        s.emPos[0]          = 50.0f;
        s.emPos[1]          = 0.0f;
        s.emPos[2]          = 12.0f;
        s.emQuat[3]         = 1.0f;
        s.emCurHp           = 66000.0f;
        s.emHeadBreakCurHp  = 13500.0f;
        s.emHeadFlinchCurHp = 4500.0f;
        s.emActId           = 107;
        s.emActTime         = 1.40f;
        s.thkSeq            = 5U;
        s.critSeq           = 2U;
        return s;
    };

    std::vector<tas::TasDesyncFingerprint> expected(16U);
    for (std::uint32_t i = 0U; i < 16U; ++i) {
        tas::BuildFingerprintFromSnapshot(makeBaseSnap(i), expected[i]);
    }

    const char* fpPath = "build\\test_roundtrip.fp.bin";
    std::string err;
    EXPECT(tas::SaveFingerprintsBin(fpPath, expected.data(), expected.size(), &err),
           "SaveFingerprintsBin failed: %s", err.c_str());

    std::vector<tas::TasDesyncFingerprint> loaded;
    EXPECT(tas::LoadFingerprintsBin(fpPath, loaded, &err),
           "LoadFingerprintsBin failed: %s", err.c_str());
    ::DeleteFileA(fpPath);

    EXPECT(loaded.size() == expected.size(), "Loaded fp count mismatch");
    const tas::TasBatchDiffReport okRep =
        tas::DiffFingerprintSeries(expected.data(), expected.size(), loaded.data(), loaded.size());
    EXPECT(okRep.allMatch && okRep.comparedFrames == 16U,
           "Identical fp series should match 100%%: %s", okRep.summary.c_str());

    // Cause 1: InputOrCamera (plPos diverges at frame 7)
    {
        auto actual = expected;
        auto snap = makeBaseSnap(7U);
        snap.plPos[0] += 0.05f;
        tas::BuildFingerprintFromSnapshot(snap, actual[7]);
        const auto rep = tas::DiffFingerprintSeries(expected.data(), expected.size(), actual.data(), actual.size());
        EXPECT(!rep.allMatch && rep.firstDivergeIdx == 7U &&
               rep.firstDiff.cause == tas::TasDesyncCause::InputOrCamera,
               "Expected InputOrCamera at F7, got %s (%s)",
               tas::DesyncCauseName(rep.firstDiff.cause), rep.summary.c_str());
    }

    // Cause 2: RngOrThk (thkSeq / emActId diverges at frame 9)
    {
        auto actual = expected;
        auto snap = makeBaseSnap(9U);
        snap.thkSeq  = 6U;
        snap.emActId = 112;
        tas::BuildFingerprintFromSnapshot(snap, actual[9]);
        const auto rep = tas::DiffFingerprintSeries(expected.data(), expected.size(), actual.data(), actual.size());
        EXPECT(!rep.allMatch && rep.firstDivergeIdx == 9U &&
               rep.firstDiff.cause == tas::TasDesyncCause::RngOrThk,
               "Expected RngOrThk at F9, got %s", tas::DesyncCauseName(rep.firstDiff.cause));
    }

    // Cause 3: CritOrHitbox (emCurHp / emHeadBreakHp / critSeq diverges at frame 10)
    {
        auto actual = expected;
        auto snap = makeBaseSnap(10U);
        snap.critSeq          = 3U;
        snap.emCurHp         -= 1480.0f;
        snap.emHeadBreakCurHp -= 1480.0f;
        tas::BuildFingerprintFromSnapshot(snap, actual[10]);
        const auto rep = tas::DiffFingerprintSeries(expected.data(), expected.size(), actual.data(), actual.size());
        EXPECT(!rep.allMatch && rep.firstDivergeIdx == 10U &&
               rep.firstDiff.cause == tas::TasDesyncCause::CritOrHitbox,
               "Expected CritOrHitbox at F10, got %s", tas::DesyncCauseName(rep.firstDiff.cause));
    }

    // Cause 4: PreAnchorCampDrift (emPos / emActTime drifts at frame 3 while pl & RNG match)
    {
        auto actual = expected;
        auto snap = makeBaseSnap(3U);
        snap.emActTime += 0.05f;
        tas::BuildFingerprintFromSnapshot(snap, actual[3]);
        const auto rep = tas::DiffFingerprintSeries(expected.data(), expected.size(), actual.data(), actual.size());
        EXPECT(!rep.allMatch && rep.firstDivergeIdx == 3U &&
               rep.firstDiff.cause == tas::TasDesyncCause::PreAnchorCampDrift,
               "Expected PreAnchorCampDrift at F3, got %s", tas::DesyncCauseName(rep.firstDiff.cause));
    }

    // Cause 5: HashOnlySubtle (sub-field Frostcraft gauge differs while all unpacked 64B fields match)
    {
        auto actual = expected;
        auto snap = makeBaseSnap(11U);
        snap.frostcraftGauge = 95.5f;
        tas::BuildFingerprintFromSnapshot(snap, actual[11]);
        const auto rep = tas::DiffFingerprintSeries(expected.data(), expected.size(), actual.data(), actual.size());
        EXPECT(!rep.allMatch && rep.firstDivergeIdx == 11U &&
               rep.firstDiff.cause == tas::TasDesyncCause::HashOnlySubtle,
               "Expected HashOnlySubtle at F11, got %s", tas::DesyncCauseName(rep.firstDiff.cause));
    }

    // Cause 6: FrameIndexMismatch
    {
        auto actual = expected;
        actual[2].frame = 99U;
        const auto rep = tas::DiffFingerprintSeries(expected.data(), expected.size(), actual.data(), actual.size());
        EXPECT(!rep.allMatch && rep.firstDivergeIdx == 2U &&
               rep.firstDiff.cause == tas::TasDesyncCause::FrameIndexMismatch,
               "Expected FrameIndexMismatch at idx 2");
    }

    // Regression (#60 §1.3): `-0.0f` vs `+0.0f` canonicalization in ComputeFingerprintHash32
    {
        auto posZeroSnap = makeBaseSnap(4U);
        posZeroSnap.plPos[1]        =  0.0f;
        posZeroSnap.plQuat[0]       =  0.0f;
        posZeroSnap.emQuat[2]       =  0.0f;
        posZeroSnap.plCurStamina    =  0.0f;
        posZeroSnap.frostcraftGauge =  0.0f;
        auto negZeroSnap = posZeroSnap;
        negZeroSnap.plPos[1]        = -0.0f;
        negZeroSnap.plQuat[0]       = -0.0f;
        negZeroSnap.emQuat[2]       = -0.0f;
        negZeroSnap.plCurStamina    = -0.0f;
        negZeroSnap.frostcraftGauge = -0.0f;

        tas::TasDesyncFingerprint fpPos{}, fpNeg{};
        tas::BuildFingerprintFromSnapshot(posZeroSnap, fpPos);
        tas::BuildFingerprintFromSnapshot(negZeroSnap, fpNeg);
        EXPECT(fpPos.stateHash32 == fpNeg.stateHash32,
               "-0.0f vs +0.0f produced different stateHash32: 0x%08X vs 0x%08X",
               fpPos.stateHash32, fpNeg.stateHash32);
        tas::TasFingerprintDiff zeroDiff{};
        EXPECT(tas::CompareFingerprints(fpPos, fpNeg, zeroDiff),
               "CompareFingerprints failed on -0.0f vs +0.0f");
        char fieldBuf[256]{};
        EXPECT(tas::FormatSnapshotFieldDiff(posZeroSnap, negZeroSnap, fieldBuf, sizeof(fieldBuf)) == 0U,
               "FormatSnapshotFieldDiff reported drift on -0.0f vs +0.0f: %s", fieldBuf);
    }

    // Regression (#57 #3): Field-level snapshot diff diagnostics pinpoint exact `emQuat` / `frostcraft` sub-fields
    {
        auto refSnap = makeBaseSnap(1387U);
        auto curSnap = refSnap;
        curSnap.emQuat[1]       = 0.0125f;
        curSnap.frostcraftGauge = 98.5f;
        char fieldBuf[512]{};
        const std::uint32_t cnt = tas::FormatSnapshotFieldDiff(refSnap, curSnap, fieldBuf, sizeof(fieldBuf));
        EXPECT(cnt == 2U &&
               std::strstr(fieldBuf, "emQuat=") != nullptr &&
               std::strstr(fieldBuf, "frostcraft=") != nullptr,
               "FormatSnapshotFieldDiff failed to report exact sub-fields (cnt=%u, buf='%s')", cnt, fieldBuf);
        char sumLine[512]{};
        tas::FormatSnapshotSummaryLine(curSnap, sumLine, sizeof(sumLine));
        EXPECT(std::strstr(sumLine, "F1387") != nullptr && std::strstr(sumLine, "emQuat=") != nullptr,
               "FormatSnapshotSummaryLine missing expected fields: '%s'", sumLine);

        // Regression (#103): 1-ULP (< 1e-4f) plQuat diff MUST emit exact IEEE-754 hex bits!
        auto qRef = makeBaseSnap(5088U);
        auto qCur = qRef;
        std::uint32_t qBits = 0x3EAAE810U; // ~0.33380175f
        std::memcpy(&qRef.plQuat[1], &qBits, 4U);
        qBits += 1U;                       // +1 ULP
        std::memcpy(&qCur.plQuat[1], &qBits, 4U);
        char hexBuf[512]{};
        const std::uint32_t qCnt = tas::FormatSnapshotFieldDiff(qRef, qCur, hexBuf, sizeof(hexBuf));
        EXPECT(qCnt == 1U &&
               std::strstr(hexBuf, "hex[1]=(0x3EAAE810->0x3EAAE811)") != nullptr,
               "1-ULP plQuat diff did not emit expected hex bits (cnt=%u, buf='%s')", qCnt, hexBuf);
    }

    std::printf("[PASS] .fp.bin I/O, all 6 desync causes, -0.0f hash hygiene & field-level snapshot diff verified!\n");
    return true;
}

// ---- Test 5: `tas_hook` Synthetic RWX Atomic Install & Quiescence-Unpatch ----
using SynthFn = std::int32_t(__fastcall*)(std::int32_t);

tas::AtomicDetour g_testDetour5;
tas::AtomicDetour g_testDetour6;
tas::AtomicDetour g_testDetour8;
std::atomic<int>  g_detour5Calls{0};
std::atomic<int>  g_detour6Calls{0};
std::atomic<int>  g_detour8Calls{0};
std::atomic<bool> g_holdDetour5Entered{false};
std::atomic<bool> g_releaseDetour5{false};

std::int32_t __fastcall Hook_Synth5(std::int32_t x) {
    tas::AtomicDetour::ScopedCall guard(g_testDetour5);
    g_detour5Calls.fetch_add(1, std::memory_order_relaxed);
    if (!g_releaseDetour5.load(std::memory_order_acquire)) {
        g_holdDetour5Entered.store(true, std::memory_order_release);
        while (!g_releaseDetour5.load(std::memory_order_acquire)) {
            ::Sleep(1);
        }
    }
    const auto orig = g_testDetour5.Original<SynthFn>();
    return orig(x) + 100;
}

std::int32_t __fastcall Hook_Synth6(std::int32_t x) {
    tas::AtomicDetour::ScopedCall guard(g_testDetour6);
    g_detour6Calls.fetch_add(1, std::memory_order_relaxed);
    const auto orig = g_testDetour6.Original<SynthFn>();
    return orig(x) * 2;
}

std::int32_t __fastcall Hook_Synth8(std::int32_t x) {
    tas::AtomicDetour::ScopedCall guard(g_testDetour8);
    g_detour8Calls.fetch_add(1, std::memory_order_relaxed);
    const auto orig = g_testDetour8.Original<SynthFn>();
    return orig(x) + 500;
}

bool Test_AtomicDetourAndQuiescence() {
    auto* page = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, 4096U, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    EXPECT(page != nullptr, "VirtualAlloc RWX failed");

    // Synthetic function #1 (16B-aligned, 5-byte prologue matching `sMain::updateTiming` style):
    //   48 89 5C 24 08   mov [rsp+8], rbx
    //   8D 41 07         lea eax, [rcx+7]
    //   48 8B 5C 24 08   mov rbx, [rsp+8]
    //   C3               ret
    const std::uint8_t code5[] = {
        0x48, 0x89, 0x5C, 0x24, 0x08,
        0x8D, 0x41, 0x07,
        0x48, 0x8B, 0x5C, 0x24, 0x08,
        0xC3
    };
    std::memcpy(page, code5, sizeof(code5));

    // Synthetic function #2 (16B-aligned at +0x40, 6-byte prologue matching `sUnit::sortMoveLine`):
    //   40 55            push rbp
    //   41 56            push r14
    //   41 57            push r15
    //   8D 41 0B         lea eax, [rcx+11]
    //   41 5F            pop r15
    //   41 5E            pop r14
    //   5D               pop rbp
    //   C3               ret
    const std::uint8_t code6[] = {
        0x40, 0x55, 0x41, 0x56, 0x41, 0x57,
        0x8D, 0x41, 0x0B,
        0x41, 0x5F, 0x41, 0x5E, 0x5D,
        0xC3
    };
    std::memcpy(page + 0x40U, code6, sizeof(code6));
    // Synthetic function #3 (16B-aligned at +0x80, 8-byte prologue matching `sMhMouse::move`):
    //   40 53            push rbx
    //   41 57            push r15
    //   48 83 EC 28      sub rsp, 0x28
    //   8D 41 13         lea eax, [rcx+19]
    //   48 83 C4 28      add rsp, 0x28
    //   41 5F            pop r15
    //   5B               pop rbx
    //   C3               ret
    const std::uint8_t code8[] = {
        0x40, 0x53, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x28,
        0x8D, 0x41, 0x13,
        0x48, 0x83, 0xC4, 0x28,
        0x41, 0x5F, 0x5B,
        0xC3
    };
    std::memcpy(page + 0x80U, code8, sizeof(code8));
    ::FlushInstructionCache(::GetCurrentProcess(), page, 4096U);

    const auto fn5 = reinterpret_cast<SynthFn>(page);
    const auto fn6 = reinterpret_cast<SynthFn>(page + 0x40U);
    const auto fn8 = reinterpret_cast<SynthFn>(page + 0x80U);
    EXPECT(fn5(10) == 17, "Baseline fn5(10) != 17");
    EXPECT(fn6(10) == 21, "Baseline fn6(10) != 21");
    EXPECT(fn8(10) == 29, "Baseline fn8(10) != 29");

    // Verify prologue mismatch rejection leaves target untouched
    const std::uint8_t badPrologue[5] = {0x90, 0x90, 0x90, 0x90, 0x90};
    char errBuf[128]{};
    EXPECT(!g_testDetour5.Install(reinterpret_cast<std::uintptr_t>(page), badPrologue, 5U,
                                  reinterpret_cast<const void*>(&Hook_Synth5), errBuf, sizeof(errBuf)),
           "Prologue mismatch MUST fail Install");
    EXPECT(std::memcmp(page, code5, sizeof(code5)) == 0, "Failed Install mutated target bytes!");

    // Install 5-byte, 6-byte & 8-byte atomic detours
    g_releaseDetour5.store(true, std::memory_order_release);
    EXPECT(g_testDetour5.Install(reinterpret_cast<std::uintptr_t>(page), code5, 5U,
                                 reinterpret_cast<const void*>(&Hook_Synth5), errBuf, sizeof(errBuf)),
           "5B AtomicDetour Install failed: %s", errBuf);
    EXPECT(g_testDetour6.Install(reinterpret_cast<std::uintptr_t>(page + 0x40U), code6, 6U,
                                 reinterpret_cast<const void*>(&Hook_Synth6), errBuf, sizeof(errBuf)),
           "6B AtomicDetour Install failed: %s", errBuf);
    EXPECT(g_testDetour8.Install(reinterpret_cast<std::uintptr_t>(page + 0x80U), code8, 8U,
                                 reinterpret_cast<const void*>(&Hook_Synth8), errBuf, sizeof(errBuf)),
           "8B AtomicDetour Install failed: %s", errBuf);

    EXPECT(fn5(10) == 117 && g_detour5Calls.load() == 1, "Hooked fn5(10) != 117");
    EXPECT(fn6(10) == 42  && g_detour6Calls.load() == 1, "Hooked fn6(10) != 42");
    EXPECT(fn8(10) == 529 && g_detour8Calls.load() == 1, "Hooked fn8(10) != 529");

    // Quiescence drain test: hold a worker thread inside `Hook_Synth5` while `Uninstall` runs
    g_holdDetour5Entered.store(false, std::memory_order_release);
    g_releaseDetour5.store(false, std::memory_order_release);
    std::int32_t workerResult = 0;
    std::thread worker([&]() {
        workerResult = fn5(5);
    });
    while (!g_holdDetour5Entered.load(std::memory_order_acquire)) {
        ::Sleep(1);
    }
    EXPECT(g_testDetour5.InFlightCount() == 1U, "Expected InFlightCount==1 while worker inside detour");

    // Release the worker 30ms later while Uninstall drains
    std::thread releaser([]() {
        ::Sleep(30);
        g_releaseDetour5.store(true, std::memory_order_release);
    });

    const bool unpatched5 = g_testDetour5.Uninstall(1000U);
    worker.join();
    releaser.join();

    EXPECT(unpatched5, "AtomicDetour5 Uninstall failed quiescence drain");
    EXPECT(workerResult == 112, "In-flight worker returned %d instead of 112", workerResult);
    EXPECT(g_testDetour5.InFlightCount() == 0U, "InFlightCount not 0 after drain");
    EXPECT(std::memcmp(page, code5, sizeof(code5)) == 0, "Target 5B bytes not restored cleanly");

    const bool unpatched6 = g_testDetour6.Uninstall(500U);
    EXPECT(unpatched6 && std::memcmp(page + 0x40U, code6, sizeof(code6)) == 0,
           "Target 6B bytes not restored cleanly");
    const bool unpatched8 = g_testDetour8.Uninstall(500U);
    EXPECT(unpatched8 && std::memcmp(page + 0x80U, code8, sizeof(code8)) == 0,
           "Target 8B bytes not restored cleanly");

    // Post-unpatch calls execute vanilla code without calling detours
    const int calls5Before = g_detour5Calls.load();
    const int calls6Before = g_detour6Calls.load();
    const int calls8Before = g_detour8Calls.load();
    EXPECT(fn5(10) == 17 && g_detour5Calls.load() == calls5Before, "Vanilla fn5 post-unpatch failed");
    EXPECT(fn6(10) == 21 && g_detour6Calls.load() == calls6Before, "Vanilla fn6 post-unpatch failed");
    EXPECT(fn8(10) == 29 && g_detour8Calls.load() == calls8Before, "Vanilla fn8 post-unpatch failed");

    // Also test RIP-relative relocation helper (`lea rax, [rip + 0x1000]`)
    const std::uint8_t ripSrc[7] = {0x48, 0x8D, 0x05, 0x00, 0x10, 0x00, 0x00};
    std::uint8_t ripDst[32]{};
    const std::uintptr_t srcVa = 0x140010000ULL;
    const std::uintptr_t dstVa = 0x140020000ULL;
    const std::size_t relocLen = tas::RelocatePrologueX64(srcVa, ripSrc, 7U, dstVa, ripDst, sizeof(ripDst));
    EXPECT(relocLen == 7U, "RelocatePrologueX64 returned %zu, expected 7", relocLen);
    std::int32_t newDisp = 0;
    std::memcpy(&newDisp, ripDst + 3, 4U);
    const std::uintptr_t origTarget = srcVa + 7U + 0x1000ULL;
    const std::uintptr_t newTarget  = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(dstVa + 7U) + newDisp);
    EXPECT(newTarget == origTarget, "RIP-relative target mismatch after relocation");

    ::VirtualFree(page, 0U, MEM_RELEASE);
    std::printf("[PASS] tas_hook AtomicDetour (5B/6B CAS, mismatch reject, quiescence drain, RIP-rel) verified!\n");
    return true;
}

// ---- Test 6: `tas_hook` E9-Chaining Install, Call-Chain, Trailing-Byte Preservation & Uninstall ----
tas::AtomicDetour g_chainPriorDetour;
tas::AtomicDetour g_chainOurDetour;
tas::AtomicDetour g_chainThirdDetour;
int               g_chainOrder[8]{};
int               g_chainOrderCount = 0;
int               g_chainOurCalls   = 0;

std::int32_t __fastcall Hook_ChainPrior(std::int32_t x) {
    tas::AtomicDetour::ScopedCall guard(g_chainPriorDetour);
    if (g_chainOrderCount < 8) g_chainOrder[g_chainOrderCount++] = 2;
    const auto orig = g_chainPriorDetour.Original<SynthFn>();
    return orig(x) + 20;
}

std::int32_t __fastcall Hook_ChainOuter(std::int32_t x) {
    tas::AtomicDetour::ScopedCall guard(g_chainOurDetour);
    ++g_chainOurCalls;
    if (g_chainOrderCount < 8) g_chainOrder[g_chainOrderCount++] = 1;
    const auto orig = g_chainOurDetour.Original<SynthFn>();
    return orig(x) + 1000;
}

std::int32_t __fastcall Hook_ChainThird(std::int32_t x) {
    tas::AtomicDetour::ScopedCall guard(g_chainThirdDetour);
    if (g_chainOrderCount < 8) g_chainOrder[g_chainOrderCount++] = 3;
    const auto orig = g_chainThirdDetour.Original<SynthFn>();
    return orig(x) + 30000;
}

bool Test_E9ChainingAndRestore() {
    auto* page = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, 4096U, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    EXPECT(page != nullptr, "VirtualAlloc RWX failed for E9 chaining test");

    // 16B-aligned synthetic target with a 5-byte prologue + distinct non-NOP bytes at [5..7]:
    //   [0..4] 48 89 5C 24 10   mov [rsp+10h], rbx  (exact sMain::updateTiming first 5B!)
    //   [5..7] 8D 41 05         lea eax, [rcx+5]    (distinct non-NOP bytes at [5..7])
    //   [8..12] 48 8B 5C 24 10  mov rbx, [rsp+10h]
    //   [13]   C3               ret
    const std::uint8_t codeVanilla[] = {
        0x48, 0x89, 0x5C, 0x24, 0x10,
        0x8D, 0x41, 0x05,
        0x48, 0x8B, 0x5C, 0x24, 0x10,
        0xC3
    };
    std::memcpy(page, codeVanilla, sizeof(codeVanilla));
    ::FlushInstructionCache(::GetCurrentProcess(), page, 4096U);

    const auto site = reinterpret_cast<std::uintptr_t>(page);
    const auto fn   = reinterpret_cast<SynthFn>(page);
    EXPECT(fn(10) == 15, "Vanilla baseline fn(10) != 15");

    char errBuf[192]{};
    // 1. Pre-patch target with a prior 5B `E9` detour (`priorDetour`), leaving bytes [5..7] == 8D 41 05
    EXPECT(g_chainPriorDetour.Install(site, codeVanilla, 5U,
                                      reinterpret_cast<const void*>(&Hook_ChainPrior),
                                      errBuf, sizeof(errBuf), false),
           "Prior detour install failed: %s", errBuf);
    EXPECT(!g_chainPriorDetour.WasChained(), "Prior detour should be vanilla, not chained");
    EXPECT(page[0] == 0xE9U, "Prior detour did not write E9 at site[0]");
    EXPECT(page[5] == 0x8DU && page[6] == 0x41U && page[7] == 0x05U,
           "Prior 5B detour unexpectedly altered bytes [5..7]");

    std::uint8_t priorSiteBytes[8]{};
    std::memcpy(priorSiteBytes, page, 8U);
    std::int32_t priorRel = 0;
    std::memcpy(&priorRel, priorSiteBytes + 1U, sizeof(priorRel));
    const auto expectedPriorTarget = static_cast<std::uintptr_t>(
        static_cast<std::int64_t>(site + 5U) + static_cast<std::int64_t>(priorRel));

    // 2. Verify `allowChain == false` rejects the pre-patched E9 without touching bytes
    EXPECT(!g_chainOurDetour.Install(site, codeVanilla, 6U,
                                     reinterpret_cast<const void*>(&Hook_ChainOuter),
                                     errBuf, sizeof(errBuf), false),
           "Install with allowChain=false MUST reject pre-patched E9");
    EXPECT(std::memcmp(page, priorSiteBytes, 8U) == 0,
           "Rejected non-chained install mutated site bytes");

    // 3. Chain our detour with `patchLen = 6` (>5!) to verify ONLY [0..4] are patched and [5..7] stay verbatim!
    EXPECT(g_chainOurDetour.Install(site, codeVanilla, 6U,
                                    reinterpret_cast<const void*>(&Hook_ChainOuter),
                                    errBuf, sizeof(errBuf), true),
           "Chained E9 Install failed: %s", errBuf);
    EXPECT(g_chainOurDetour.WasChained(), "WasChained() must be true");
    EXPECT(g_chainOurDetour.ChainedTarget() == expectedPriorTarget,
           "ChainedTarget() mismatch: 0x%llX vs 0x%llX",
           static_cast<unsigned long long>(g_chainOurDetour.ChainedTarget()),
           static_cast<unsigned long long>(expectedPriorTarget));
    EXPECT(std::memcmp(page + 5U, priorSiteBytes + 5U, 3U) == 0,
           "Chained E9 Install clobbered trailing bytes [5..7]!");

    // 4. Invoke target -> verify exact call chain `ourDetour -> priorDetour -> original`
    g_chainOrderCount = 0;
    g_chainOurCalls   = 0;
    const std::int32_t rChained = fn(10);
    EXPECT(rChained == 1035, "Chained fn(10) returned %d, expected 1035 (10+5+20+1000)", rChained);
    EXPECT(g_chainOrderCount == 2 && g_chainOrder[0] == 1 && g_chainOrder[1] == 2,
           "Call chain order mismatch (expected [1, 2], got count=%d [%d, %d])",
           g_chainOrderCount, g_chainOrder[0], g_chainOrder[1]);

    // 5. Uninstall our chained detour -> restores exact prior E9 bytes [0..4] & preserves [5..7]
    EXPECT(g_chainOurDetour.Uninstall(500U), "Chained Uninstall() should return true");
    EXPECT(!g_chainOurDetour.IsInstalled() && !g_chainOurDetour.WasChained(),
           "Chained detour state not cleared after Uninstall");
    EXPECT(std::memcmp(page, priorSiteBytes, 8U) == 0,
           "Uninstall() failed to restore exact prior E9 + trailing bytes [5..7]");

    // Invoking target now runs ONLY `priorDetour -> original`
    g_chainOrderCount = 0;
    const int ourCallsBefore = g_chainOurCalls;
    const std::int32_t rAfterUninstall = fn(10);
    EXPECT(rAfterUninstall == 35 && g_chainOurCalls == ourCallsBefore,
           "Post-uninstall fn(10) returned %d (expected 35, outer calls unchanged)", rAfterUninstall);
    EXPECT(g_chainOrderCount == 1 && g_chainOrder[0] == 2,
           "Post-uninstall call chain should contain only priorDetour [2]");

    // 6. Out-of-order unload test: 3rd hook chains on top of us, then WE uninstall first!
    //    Our relay must atomically redirect to priorDetour without crashing `thirdDetour`.
    EXPECT(g_chainOurDetour.Install(site, codeVanilla, 5U,
                                    reinterpret_cast<const void*>(&Hook_ChainOuter),
                                    errBuf, sizeof(errBuf), true),
           "Re-install chained detour failed: %s", errBuf);
    EXPECT(g_chainThirdDetour.Install(site, codeVanilla, 5U,
                                      reinterpret_cast<const void*>(&Hook_ChainThird),
                                      errBuf, sizeof(errBuf), true),
           "3rd-layer chained detour install failed: %s", errBuf);
    EXPECT(g_chainThirdDetour.WasChained(), "3rd-layer detour should be chained");

    g_chainOrderCount = 0;
    const std::int32_t rTriple = fn(10);
    EXPECT(rTriple == 31035 && g_chainOrderCount == 3 &&
           g_chainOrder[0] == 3 && g_chainOrder[1] == 1 && g_chainOrder[2] == 2,
           "3-layer chain failed: res=%d count=%d", rTriple, g_chainOrderCount);

    // Out-of-order uninstall of middle hook (`g_chainOurDetour`)
    const bool middleRestored = g_chainOurDetour.Uninstall(500U);
    EXPECT(!middleRestored, "Out-of-order middle Uninstall() should return false (head owned by 3rd hook)");
    g_chainOrderCount = 0;
    const int ourCallsAfterMidUnload = g_chainOurCalls;
    const std::int32_t rBypass = fn(10);
    EXPECT(rBypass == 30035 && g_chainOurCalls == ourCallsAfterMidUnload &&
           g_chainOrderCount == 2 && g_chainOrder[0] == 3 && g_chainOrder[1] == 2,
           "Relay passthrough after out-of-order middle unload failed: res=%d count=%d",
           rBypass, g_chainOrderCount);

    // Cleanly unwind 3rd hook -> prior hook
    EXPECT(g_chainThirdDetour.Uninstall(500U), "3rd-layer Uninstall() failed");
    // Site now holds middle's old E9 -> redirected relay -> priorDetour -> original (still safe!)
    g_chainOrderCount = 0;
    EXPECT(fn(10) == 35 && g_chainOrderCount == 1 && g_chainOrder[0] == 2,
           "Post-3rd-uninstall passthrough to priorDetour failed");
    // Restore prior site bytes before uninstalling priorDetour so priorDetour cleanly frees its page
    std::memcpy(page, priorSiteBytes, 8U);
    ::FlushInstructionCache(::GetCurrentProcess(), page, 8U);
    EXPECT(g_chainPriorDetour.Uninstall(500U), "Prior detour final Uninstall() failed");
    EXPECT(std::memcmp(page, codeVanilla, sizeof(codeVanilla)) == 0 && fn(10) == 15,
           "Final vanilla restore after chain unwind failed");

    ::VirtualFree(page, 0U, MEM_RELEASE);
    std::printf("[PASS] tas_hook E9 chaining (call order, [5..7] preserve, exact restore, 3-layer passthrough) verified!\n");
    return true;
}

// ---- Test 7: `BetterInqClient` RestartParams & Graceful Offline Fallback ----
bool Test_BetterInqClientOffline() {
    const BetterINQ_RestartParams p = tas::BetterInqClient::BuildRestartParams(66845, 2, 0, 0);
    EXPECT(p.structSize == sizeof(BetterINQ_RestartParams), "RestartParams structSize mismatch");
    const std::uint32_t expFlags =
        BETTERINQ_RESTART_OVERRIDE_QUEST |
        BETTERINQ_RESTART_OVERRIDE_SET |
        BETTERINQ_RESTART_OVERRIDE_RESET |
        BETTERINQ_RESTART_OVERRIDE_ACCEPT_ONLY;
    EXPECT(p.flags == expFlags, "RestartParams flags mismatch: 0x%X vs 0x%X", p.flags, expFlags);
    EXPECT(p.questId == 66845 && p.setId == 2 && p.reset == 0U && p.acceptOnly == 0U,
           "RestartParams field values mismatch");

    const BetterINQ_RestartParams pNoSet = tas::BetterInqClient::BuildRestartParams(
        66845, tas::BetterInqClient::kSetIdNone, 0, 0);
    const std::uint32_t expNoSetFlags =
        BETTERINQ_RESTART_OVERRIDE_QUEST |
        BETTERINQ_RESTART_OVERRIDE_SET |
        BETTERINQ_RESTART_OVERRIDE_RESET |
        BETTERINQ_RESTART_OVERRIDE_ACCEPT_ONLY;
    EXPECT(pNoSet.flags == expNoSetFlags && pNoSet.setId == -1,
           "kSetIdNone (-1) MUST set BETTERINQ_RESTART_OVERRIDE_SET with setId=-1 (flags=0x%X setId=%d)",
           pNoSet.flags, pNoSet.setId);

    const BetterINQ_RestartParams pMinimal = tas::BetterInqClient::BuildRestartParams(
        66845, tas::BetterInqClient::kSetIdInherit, 0, -1);
    EXPECT(pMinimal.flags == (BETTERINQ_RESTART_OVERRIDE_QUEST | BETTERINQ_RESTART_OVERRIDE_RESET),
           "kSetIdInherit (-2) RestartParams flags mismatch: 0x%X", pMinimal.flags);

    tas::BetterInqClient client;
    EXPECT(!client.EnsureConnected(), "BetterINQ.dll should not be present in offline test");
    EXPECT(client.LastAcquireError() == BETTERINQ_ERR_NOT_FOUND, "Expected ERR_NOT_FOUND");
    BetterINQ_Status st{};
    EXPECT(!client.GetStatus(st), "GetStatus should return false when disconnected");
    client.Shutdown();

    std::printf("[PASS] BetterInqClient RestartParams & offline fallback verified!\n");
    return true;
}

// ---- Test 8: `TasEngine` 7-Hook Live-Emulated Auto-Save (`record->play` / `verify10`),
//              Full KBM `F` + Mouse Playback Injection & `mhw_rng` TAKEOVER Save/Restore ----
std::uint32_t g_fakeRngMode     = kMhwRngModeSelective;
std::uint64_t g_fakeEpochResets = 0ULL;

const char* __fastcall Fake_GetSubPluginDir() {
    return "build\\test_tas_engine_tmp";
}
void __fastcall Fake_SetEngineMode(std::uint32_t mode) {
    g_fakeRngMode = mode;
}
std::uint32_t __fastcall Fake_GetEngineMode() {
    return g_fakeRngMode;
}
std::uint64_t __fastcall Fake_ResetEpoch() {
    return ++g_fakeEpochResets;
}
std::uint64_t __fastcall Fake_GetMasterSeed() {
    return 0x3039ULL;
}
void __cdecl Fake_Log(MhwRngPluginId, const char*, ...) {}
void __fastcall Fake_ChatPrint(const char*) {}
void __cdecl Fake_ChatPrintf(const char*, ...) {}
void __fastcall Fake_ChatPrintAsync(const char*) {}
void __cdecl Fake_ChatPrintfAsync(const char*, ...) {}

void __fastcall FakeMainUpdateTimingBody15(std::uintptr_t mhMain);

bool Test_TasEngineAutoSaveAndRngMode() {
    // Reserve a virtual 82MB synthetic exe image (zero physical RAM except the few committed 4KB pages)
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "VirtualAlloc reserve for synthetic exeBase failed");

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeImageSize;

    // Matching valid x64 ABI epilogues right after each hook's exact verified 15.23 prologue
    struct SynthStub {
        std::size_t  epilogueLen;
        std::uint8_t epilogue[8];
    };
    const SynthStub kStubs[tas::addr::kHookCount] = {
        { 1U, { 0xC3 } },                                                 // 0: sMain::updateTiming (5B mov [rsp+10],rbx -> ret)
        { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },                   // 1: sUnit::sortMoveLine (6B push rbp/r14/r15 -> pop/ret)
        { 1U, { 0xC3 } },                                                 // 2: sMhPad::move (5B mov [rsp+8],rbx -> ret)
        { 1U, { 0xC3 } },                                                 // 3: sMhKeyboard::move (5B mov [rsp+8],rbx -> ret)
        { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } },                               // 4: cPlayerCommandController::update (6B -> pop r15/rbp; ret)
        { 3U, { 0x5F, 0x5D, 0xC3 } },                                     // 5: uMhCamera::move (5B -> pop rdi/rbp; ret)
        { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } },       // 6: sMhMouse::move (8B push rbx/r15; sub rsp,28h -> undo/ret)
        { 3U, { 0x5B, 0x5D, 0xC3 } },                                     // 7: cpObjCollision::consumeContacts (5B -> pop rbx/rbp; ret)
        { 1U, { 0xC3 } }                                                  // 8: sRender::dispatchRenderWorkers (5B mov [rsp+10],rbx -> ret)
    };

    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Failed to commit hook page %zu", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
            // Faithfully emulate MHW's sMain::updateTiming pause/step (+0x8E/+0x88 -> +0x8F) semantics!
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

    // Commit zeroed singleton pointer pages so SEH singleton reads never fault
    const std::uint32_t singletonPages[] = {
        0x0500C000U, 0x0500E000U, 0x05013000U, 0x05123000U, 0x051C4000U, 0x051C5000U
    };
    for (std::uint32_t pg : singletonPages) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Failed to commit singleton page 0x%X", pg);
    }

    // Synthetic game singleton objects
    std::vector<std::uint8_t> fakeMhMain(4096U, 0U);
    std::vector<std::uint8_t> fakePad(4096U, 0U);
    std::vector<std::uint8_t> fakeKb(16384U, 0U);
    std::vector<std::uint8_t> fakeMouse(8192U, 0U);
    std::vector<std::uint8_t> fakeSMouse(512U, 0U);

    const auto mhMainPtr = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto padPtr    = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr     = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr  = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;

    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;

    // Clean any leftover temp files from previous runs
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\p1_smoke.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\p1_smoke.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\p2_v10.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\p2_v10.fp.bin");

    g_fakeRngMode     = kMhwRngModeSelective;
    g_fakeEpochResets = 0ULL;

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

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&fakeHost, 1U), "TasEngine::Init failed on 8 synthetic hooks");

    const auto stInit = eng.GetStatusSnapshot();
    EXPECT(stInit.installedHookMask == 0x1FFU, "Expected 9 hooks mask 0x1FF, got 0x%X", stInit.installedHookMask);
    EXPECT(stInit.hasRngMode && stInit.rngMode == kMhwRngModeSelective, "Initial RNG mode should be SELECTIVE");

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callPadMove   = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);
    const auto callKbMove    = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhKeyboardMove);
    const auto callMouseMove = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhMouseMove);

    // 1. StartRecord("p1_smoke") -> verify SELECTIVE switched to TAKEOVER & ResetEpoch fired
    EXPECT(eng.StartRecord("p1_smoke", false), "StartRecord failed");
    callMainTick(mhMainPtr);
    EXPECT(g_fakeRngMode == kMhwRngModeTakeover, "Expected TAKEOVER during RECORDING, got %u", g_fakeRngMode);
    EXPECT(g_fakeEpochResets >= 1ULL, "Expected ResetEpoch on StartRecord");

    // Simulate KBM Wingdrake `F` (action 25) + UI bit + Mouse PL wheel=-1 / LMB + UI wheel=+2 on Frame 0!
    *reinterpret_cast<std::uint32_t*>(kbPtr + tas::addr::kOffKbActionOnBase)      = (1U << 25);
    *reinterpret_cast<std::uint32_t*>(kbPtr + tas::addr::kOffKbActionTrigBase)    = (1U << 25);
    *reinterpret_cast<std::uint64_t*>(kbPtr + tas::addr::kOffKbUiOn)              = 0x1234ULL;
    *reinterpret_cast<std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag)   = 1U;
    *reinterpret_cast<std::int32_t*>(mousePtr + tas::addr::kOffSMhMouseWheel)     = -1;
    *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseBtnOn)    = 0x01U;
    *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseBtnTrig)  = 0x01U;
    *reinterpret_cast<std::int32_t*>(mousePtr + tas::addr::kOffSMhMouseUiWheel)   = 2;
    *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseUiBtnOn)  = 0x02U;
    callPadMove(padPtr);
    callKbMove(kbPtr);
    callMouseMove(mousePtr);

    // Commit Frame 0 & record neutral Frame 1
    callMainTick(mhMainPtr);
    std::memset(fakeKb.data(), 0, fakeKb.size());
    std::memset(fakeMouse.data(), 0, fakeMouse.size());
    callPadMove(padPtr);
    callKbMove(kbPtr);
    callMouseMove(mousePtr);

    // 2. Seamless `record -> play p1_smoke` WITHOUT calling `stop` (#57 #1)!
    EXPECT(eng.StartPlay("p1_smoke", false), "Seamless StartPlay('p1_smoke') while RECORDING failed!");
    callMainTick(mhMainPtr); // Finalizes Frame 1, auto-saves p1_smoke.mtas, and enters PLAYING @ Frame 0!
    EXPECT(::GetFileAttributesA("build\\test_tas_engine_tmp\\tas\\p1_smoke.mtas") != INVALID_FILE_ATTRIBUTES,
           "p1_smoke.mtas was NOT auto-saved on record->play transition!");

    // Verify playback injects FULL KBM `F` (bit 25) + UI + activeDevice + Mouse PL/UI while zeroing deltas (#60 §2)!
    std::memset(fakeKb.data(), 0, fakeKb.size());
    std::memset(fakeMouse.data(), 0, fakeMouse.size());
    *reinterpret_cast<std::int32_t*>(mousePtr + tas::addr::kOffSMhMouseDeltaX) = 999;
    *reinterpret_cast<std::int32_t*>(mousePtr + tas::addr::kOffSMhMouseDelta2Y) = -777;
    // Call Hook #6 BEFORE Hooks #2/#3 to prove ordering guard does NOT clobber mouse buttons/wheel!
    callMouseMove(mousePtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);

    EXPECT((*reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionOnBase) & (1U << 25)) != 0U,
           "Playback failed to inject KBM Wingdrake F (action 25)!");
    EXPECT(*reinterpret_cast<const std::uint64_t*>(kbPtr + tas::addr::kOffKbUiOn) == 0x1234ULL,
           "Playback failed to inject KBM UI bitmap!");
    EXPECT(*reinterpret_cast<const std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag) == 1U,
           "Playback clobbered KBM activeDevice!");
    EXPECT(*reinterpret_cast<const std::int32_t*>(mousePtr + tas::addr::kOffSMhMouseWheel) == -1 &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseBtnOn) == 0x01U &&
           *reinterpret_cast<const std::int32_t*>(mousePtr + tas::addr::kOffSMhMouseUiWheel) == 2 &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseUiBtnOn) == 0x02U,
           "Playback failed to preserve/inject sMhMouse PL/UI state!");
    EXPECT(*reinterpret_cast<const std::int32_t*>(mousePtr + tas::addr::kOffSMhMouseDeltaX) == 0 &&
           *reinterpret_cast<const std::int32_t*>(mousePtr + tas::addr::kOffSMhMouseDelta2Y) == 0,
           "Playback failed to zero physical mouse deltas!");

    // 3. Stop() -> verify mhw_rng mode RESTORED back to SELECTIVE (#59, #60 §1)
    eng.Stop();
    callMainTick(mhMainPtr);
    EXPECT(g_fakeRngMode == kMhwRngModeSelective,
           "Expected mhw_rng mode restored to SELECTIVE on Stop, got %u", g_fakeRngMode);

    // 4. Seamless `record p2_v10 -> verify10` auto-save check (#57 #1)
    EXPECT(eng.StartRecord("p2_v10", false), "StartRecord('p2_v10') failed");
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    EXPECT(eng.StartVerify10(nullptr), "StartVerify10 while RECORDING failed");
    callMainTick(mhMainPtr); // Finalizes frame, auto-saves p2_v10.mtas, then gracefully fails BetterINQ offline
    EXPECT(::GetFileAttributesA("build\\test_tas_engine_tmp\\tas\\p2_v10.mtas") != INVALID_FILE_ATTRIBUTES,
           "p2_v10.mtas was NOT auto-saved on record->verify10 transition!");
    EXPECT(g_fakeRngMode == kMhwRngModeSelective,
           "Expected mhw_rng mode restored to SELECTIVE after BetterINQ-unavailable verify10 abort, got %u",
           g_fakeRngMode);

    // 5. Shutdown() -> verify all 7 hooks cleanly restored to exact vanilla prologues
    eng.Shutdown();
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(std::memcmp(reinterpret_cast<const void*>(site), sp.prologue, sp.patchLen) == 0,
               "Hook %zu (%s) bytes not restored after TasEngine::Shutdown!", i, sp.name);
    }

    // Cleanup temp artifacts & synthetic image
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\p1_smoke.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\p1_smoke.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\p2_v10.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\p2_v10.fp.bin");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] TasEngine 7-hook auto-save (record->play/verify10), full KBM/Mouse inject & RNG TAKEOVER restore verified!\n");
    return true;
}

// ---- Test 9: Exact #64 Live Regression Sequence (`record -r p1_smoke` -> mock BetterINQ ->
//              Frame-0 Sync Barrier -> `verify10` auto-save -> `play p1_smoke`) +
//              `cpuopt.dll` MinHook TOCTOU Orphan & Main-Thread Watchdog Auto-Rechain (#67) ----
struct MockBetterInqState {
    BetterINQ_Status status{};
    std::uint32_t    requestCount   = 0U;
    std::int32_t     lastQuestId    = 0;
    std::uint32_t    lastFlags      = 0U;
    std::int32_t     lastSetId      = -99;
    std::uint32_t    releaseCount   = 0U;
    std::uint64_t    nextReqId      = 100ULL;
    std::uint32_t    cmdState       = BETTERINQ_CMD_COMPLETED;
    std::int32_t     cmdResult      = BETTERINQ_OK;
    bool             setStage1OnReq = true;
};

MockBetterInqState g_mockBiq{};
std::uint32_t      g_mockThkResets  = 0U;
std::uint32_t      g_mockCritResets = 0U;

std::int32_t MockBiq_Release(BetterINQ_Session) {
    ++g_mockBiq.releaseCount;
    return BETTERINQ_OK;
}
std::int32_t MockBiq_GetStatus(BetterINQ_Session, BetterINQ_Status* outStatus) {
    if (!outStatus) return BETTERINQ_ERR_INVALID_ARG;
    *outStatus = g_mockBiq.status;
    outStatus->structSize = sizeof(BetterINQ_Status);
    outStatus->apiVersion = BETTERINQ_API_VERSION_1;
    return BETTERINQ_OK;
}
std::int32_t MockBiq_RequestRestart(BetterINQ_Session,
                                    const BetterINQ_RestartParams* paramsOrNull,
                                    std::uint64_t* outRequestId) {
    ++g_mockBiq.requestCount;
    if (paramsOrNull) {
        g_mockBiq.lastFlags = paramsOrNull->flags;
        g_mockBiq.lastSetId = paramsOrNull->setId;
        if ((paramsOrNull->flags & BETTERINQ_RESTART_OVERRIDE_QUEST) != 0U) {
            g_mockBiq.lastQuestId = paramsOrNull->questId;
        }
    } else {
        g_mockBiq.lastFlags = 0U;
        g_mockBiq.lastSetId = -99;
    }
    if (g_mockBiq.setStage1OnReq) {
        g_mockBiq.status.restartStage = 1;
    }
    if (outRequestId) *outRequestId = ++g_mockBiq.nextReqId;
    return BETTERINQ_OK;
}
std::int32_t MockBiq_GetCommandStatus(BetterINQ_Session,
                                      std::uint64_t,
                                      BetterINQ_CommandStatus* outStatus) {
    if (!outStatus) return BETTERINQ_ERR_INVALID_ARG;
    outStatus->structSize = sizeof(BetterINQ_CommandStatus);
    outStatus->state      = g_mockBiq.cmdState;
    outStatus->result     = g_mockBiq.cmdResult;
    return BETTERINQ_OK;
}

bool __fastcall Fake_ExecuteCommand(const char* cmdLine) {
    if (!cmdLine) return false;
    if (std::strcmp(cmdLine, "thk reset") == 0) {
        ++g_mockThkResets;
        return true;
    }
    if (std::strcmp(cmdLine, "crit reset") == 0) {
        ++g_mockCritResets;
        return true;
    }
    return false;
}

using MainTimingTickFn = void(__fastcall*)(std::uintptr_t);
std::atomic<std::uint32_t> g_mockCpuoptCalls{0U};
MainTimingTickFn           g_mockCpuoptTramp = nullptr;

void __fastcall MockCpuopt_TimingDetour(std::uintptr_t mhMain) {
    g_mockCpuoptCalls.fetch_add(1U, std::memory_order_acq_rel);
    if (g_mockCpuoptTramp) {
        g_mockCpuoptTramp(mhMain);
    }
}

bool Test_RecordRestartVerify10AndWatchdogRechain() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "VirtualAlloc reserve for Test 9 fakeExe failed");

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
        { 1U, { 0xC3 } }
    };

    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Failed to commit Test 9 hook page %zu", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
            // Faithfully emulate MHW's sMain::updateTiming pause/step (+0x8E/+0x88 -> +0x8F) semantics!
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

    // Commit an adjacent RWX page (+4KB from Hook #0) to host the simulated cpuopt.dll relay + frozen vanilla tramp
    const std::uintptr_t h0Site = exeBase + tas::addr::kRvaMainUpdateTiming;
    const std::uintptr_t cpuoptPage = (h0Site & ~0xFFFULL) + 0x1000ULL;
    EXPECT(::VirtualAlloc(reinterpret_cast<void*>(cpuoptPage), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
           "Failed to commit Test 9 cpuopt relay page");

    // Emit cpuopt relay @ cpuoptPage+0x00 -> MockCpuopt_TimingDetour
    auto* cpuoptRelay = reinterpret_cast<std::uint8_t*>(cpuoptPage);
    cpuoptRelay[0] = 0xFFU; cpuoptRelay[1] = 0x25U;
    std::memset(cpuoptRelay + 2U, 0, 4U);
    const std::uint64_t cpuoptDetourAddr = reinterpret_cast<std::uintptr_t>(&MockCpuopt_TimingDetour);
    std::memcpy(cpuoptRelay + 6U, &cpuoptDetourAddr, 8U);

    // Emit cpuopt frozen vanilla trampoline @ cpuoptPage+0x40: vanilla 5B prologue + abs jmp -> h0Site + 5
    auto* cpuoptTramp = reinterpret_cast<std::uint8_t*>(cpuoptPage + 0x40U);
    std::memcpy(cpuoptTramp, tas::addr::kHookSpecs[0].prologue, 5U);
    cpuoptTramp[5] = 0xFFU; cpuoptTramp[6] = 0x25U;
    std::memset(cpuoptTramp + 7U, 0, 4U);
    const std::uint64_t h0ResumeAddr = h0Site + 5U;
    std::memcpy(cpuoptTramp + 11U, &h0ResumeAddr, 8U);
    ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(cpuoptPage), 256U);
    g_mockCpuoptTramp = reinterpret_cast<MainTimingTickFn>(cpuoptTramp);
    g_mockCpuoptCalls.store(0U, std::memory_order_release);

    // Commit singleton pointer pages covering sPlayer, sQuest, sMhMain, sMhPad, sMhKeyboard, sMhMouse, sMouse
    const std::uint32_t singletonPages[] = {
        0x0500C000U, 0x0500E000U, 0x05013000U, 0x05123000U, 0x051C4000U, 0x051C5000U
    };
    for (std::uint32_t pg : singletonPages) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Failed to commit Test 9 singleton page 0x%X", pg);
    }

    // Synthetic game structs
    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    std::vector<std::uint8_t> fakePlayer1(0x14000U, 0U);
    std::vector<std::uint8_t> fakePlayer2(0x14000U, 0U);
    std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
    std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    std::vector<std::uint8_t> fakeKb(0x4000U, 0U);
    std::vector<std::uint8_t> fakeMouse(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);

    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto pl1Ptr     = reinterpret_cast<std::uintptr_t>(fakePlayer1.data());
    const auto pl2Ptr     = reinterpret_cast<std::uintptr_t>(fakePlayer2.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr      = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr   = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr  = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)     = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)              = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                           = 1U; // viewport[0].visible
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)      = camUnitPtr;

    // Initial player 1 in Quest 66845 (Fatalis Camp)
    *reinterpret_cast<std::uint8_t*>(pl1Ptr + tas::addr::kOffUnitAliveFlags) = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(pl1Ptr + tas::addr::kOffPlMainFlags)    = 0x01U;
    *reinterpret_cast<std::uint8_t*>(pl1Ptr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uint8_t*>(pl2Ptr + tas::addr::kOffUnitAliveFlags) = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(pl2Ptr + tas::addr::kOffPlMainFlags)    = 0x01U;
    *reinterpret_cast<std::uint8_t*>(pl2Ptr + tas::addr::kOffPlCommandRestrictFlag) = 0U;

    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt) = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = pl1Ptr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner) = pl1Ptr;

    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;     // inQuest state
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U; // Fatalis questId
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;     // quest category >= 2

    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\p1_smoke.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\p1_smoke.fp.bin");

    g_fakeRngMode     = kMhwRngModeSelective;
    g_fakeEpochResets = 0ULL;
    g_mockThkResets   = 0U;
    g_mockCritResets  = 0U;
    g_mockBiq         = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 1U;
    g_mockBiq.status.loading         = 0U;
    g_mockBiq.status.restartStage    = 0;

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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 9: TasEngine::Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 77ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(h0Site);
    const auto callPadMove   = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);
    const auto callKbMove    = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhKeyboardMove);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);
    const auto callMouseMove = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhMouseMove);

    // 1. Reproduce EXACT cpuopt.dll MinHook TOCTOU orphan: blindly overwrite Hook #0 with E9 -> cpuoptRelay
    std::uint8_t cpuoptE9[5]{};
    cpuoptE9[0] = 0xE9U;
    const auto cpuoptRel = static_cast<std::int32_t>(
        static_cast<std::int64_t>(cpuoptPage) - static_cast<std::int64_t>(h0Site + 5U));
    std::memcpy(cpuoptE9 + 1U, &cpuoptRel, 4U);
    std::memcpy(reinterpret_cast<void*>(h0Site), cpuoptE9, 5U);
    ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(h0Site), 16U);

    // Prove Hook #0 is orphaned right now: sMain::updateTiming calls cpuopt ONLY, 0 ticks for rng_tas!
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    EXPECT(g_mockCpuoptCalls.load() == 3U, "Test 9: Expected cpuopt to run 3 times while orphaned");
    EXPECT(eng.GetMainTimingTicks() == 0ULL, "Test 9: Expected 0 rng_tas ticks while orphaned");
    EXPECT(eng.GetHook0Health() == tas::Hook0Health::Orphaned,
           "Test 9: Expected Hook0Health::Orphaned before watchdog recovery");

    // 2. Exact failing user command: `tas record -r p1_smoke` -> watchdog auto-rechains over cpuopt!
    EXPECT(eng.StartRecord("p1_smoke", /*viaRestart=*/true), "Test 9: StartRecord('p1_smoke', true) failed");
    for (std::uint64_t t = 1ULL; t <= 5ULL; ++t) {
        eng.OnHostMainThreadTick(t);
    }
    EXPECT(eng.GetHook0RechainCount() == 1U,
           "Test 9: Watchdog failed to auto-rechain orphaned Hook #0 (count=%u)", eng.GetHook0RechainCount());
    EXPECT(eng.GetHook0Health() == tas::Hook0Health::Ok,
           "Test 9: Expected Hook0Health::Ok right after watchdog auto-rechain");

    // 3. Next `sMain::updateTiming` runs BOTH rng_tas AND cpuopt, switches RNG -> TAKEOVER, and calls BetterINQ::RequestRestart!
    callMainTick(mhMainPtr);
    EXPECT(eng.GetMainTimingTicks() == 1ULL, "Test 9: rng_tas Hook #0 did not tick after auto-rechain");
    EXPECT(g_mockCpuoptCalls.load() == 4U, "Test 9: cpuopt chain was NOT preserved after auto-rechain!");
    EXPECT(g_fakeRngMode == kMhwRngModeTakeover, "Test 9: Expected RNG TAKEOVER pre-restart");
    EXPECT(g_mockBiq.requestCount == 1U && g_mockBiq.lastQuestId == 66845 &&
           (g_mockBiq.lastFlags & BETTERINQ_RESTART_OVERRIDE_SET) != 0U && g_mockBiq.lastSetId == -1,
           "Test 9: Expected mock BetterINQ::RequestRestart(66845, OVERRIDE_SET=-1) called (cnt=%u qid=%d flags=0x%X set=%d)",
           g_mockBiq.requestCount, g_mockBiq.lastQuestId, g_mockBiq.lastFlags, g_mockBiq.lastSetId);

    // 4. Simulate quest reload: leave quest + loading=1 -> return to Q66845 with new uPlayer2 + fresh cmdCtrl
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U; // not in quest while loading
    callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl (sawLoadingAfterLeave_=true)

    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;     // back in quest
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = pl2Ptr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = pl2Ptr;
    callCmdUpdate(cmdCtrlPtr); // Refreshes cachedMainCmdCtrl_ & lastMainCmdCtrlTick_!

    // Next main tick latches Frame-0 Sync Barrier -> enters RECORDING and begins Frame 0!
    callMainTick(mhMainPtr);
    EXPECT(g_mockThkResets >= 1U && g_mockCritResets >= 1U,
           "Test 9: Frame-0 Sync Barrier did not execute `thk reset` + `crit reset` (%u/%u)",
           g_mockThkResets, g_mockCritResets);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording,
           "Test 9: Expected EngineMode::Recording after Frame-0 latch");

    // 5. Record 3 frames (F0..F2): F0 is already in-flight right after Frame-0 latch tick;
    //    capture F0 -> tick (commits F0, starts F1) -> capture F1 -> tick (commits F1, starts F2) ->
    //    capture F2 -> StartVerify10 -> tick (commits F2 = 3F, auto-saves p1_smoke.mtas, starts verify10)!
    for (int f = 0; f < 3; ++f) {
        *reinterpret_cast<std::uint32_t*>(kbPtr + tas::addr::kOffKbActionOnBase) = (1U << (25 + f));
        *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseBtnOn) = (f == 0) ? 1U : 0U;
        callPadMove(padPtr);
        callKbMove(kbPtr);
        callMouseMove(mousePtr);
        if (f < 2) {
            callMainTick(mhMainPtr);
        }
    }
    EXPECT(eng.GetStatusSnapshot().totalFrames == 2U,
           "Test 9: Expected 2 committed frames before final F2 commit, got %u", eng.GetStatusSnapshot().totalFrames);

    // 6. `StartVerify10(nullptr)` -> commits in-flight F2 (3F total), auto-saves `p1_smoke.mtas` to disk
    //    AND triggers mock BetterINQ::RequestRestart #2!
    EXPECT(eng.StartVerify10(nullptr), "Test 9: StartVerify10(nullptr) failed");
    callMainTick(mhMainPtr);
    EXPECT(::GetFileAttributesA("build\\test_tas_engine_tmp\\tas\\p1_smoke.mtas") != INVALID_FILE_ATTRIBUTES,
           "Test 9: p1_smoke.mtas was NOT saved to disk before verify10!");
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Verify10 &&
           eng.GetStatusSnapshot().totalFrames == 3U,
           "Test 9: Expected EngineMode::Verify10 with 3F after StartVerify10");
    EXPECT(g_mockBiq.requestCount == 2U,
           "Test 9: Expected verify10 to trigger mock BetterINQ::RequestRestart #2 (got %u)",
           g_mockBiq.requestCount);

    // 7. Stop -> restores RNG mode to SELECTIVE, then `StartPlay("p1_smoke", false)` succeeds & replays F0!
    EXPECT(eng.Stop(), "Test 9: Stop() failed");
    callMainTick(mhMainPtr);
    EXPECT(g_fakeRngMode == kMhwRngModeSelective,
           "Test 9: Expected RNG mode restored to SELECTIVE on Stop");

    EXPECT(eng.StartPlay("p1_smoke", /*viaRestart=*/false), "Test 9: StartPlay('p1_smoke', false) failed!");
    callMainTick(mhMainPtr);
    const auto stPlay = eng.GetStatusSnapshot();
    EXPECT(stPlay.mode == tas::EngineMode::Playing && stPlay.totalFrames == 3U,
           "Test 9: Expected Playing 3F after StartPlay('p1_smoke'), got mode=%u total=%u",
           static_cast<unsigned>(stPlay.mode), stPlay.totalFrames);
    std::memset(fakeKb.data(), 0, fakeKb.size());
    std::memset(fakeMouse.data(), 0, fakeMouse.size());
    callMouseMove(mousePtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    EXPECT((*reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbActionOnBase) & (1U << 25)) != 0U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseBtnOn) == 1U,
           "Test 9: StartPlay('p1_smoke') failed to replay recorded F0 KBM+Mouse inputs!");

    // 8. Shutdown -> cleanly restores cpuopt's E9 on Hook #0 AND releases BetterINQ session
    eng.Shutdown();
    EXPECT(g_mockBiq.releaseCount == 1U, "Test 9: Expected mock BetterINQ::Release called once");
    EXPECT(std::memcmp(reinterpret_cast<const void*>(h0Site), cpuoptE9, 5U) == 0,
           "Test 9: Shutdown failed to restore cpuopt E9 at Hook #0!");
    const std::uint32_t cpuBefore = g_mockCpuoptCalls.load();
    callMainTick(mhMainPtr); // Must cleanly invoke cpuopt -> vanilla with zero crash after rng_tas Shutdown!
    EXPECT(g_mockCpuoptCalls.load() == cpuBefore + 1U,
           "Test 9: cpuopt did not execute cleanly after rng_tas Shutdown!");

    // Cleanup temp artifacts & synthetic image
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\p1_smoke.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\p1_smoke.fp.bin");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #64/#67 regression verified (cpuopt TOCTOU orphan -> watchdog auto-rechain -> record -r -> BetterINQ -> Frame-0 -> verify10 auto-save -> play -> clean cpuopt restore)!\n");
    return true;
}

// ---- Test 10: #72/#73/#77/#85/#88/#91 End-to-End Regressions:
//               1. Option-B compliance (rng_tas NEVER overrides rng_crit; calls `crit reset` + `thk reset` at F0)
//               2. #85/#91 Gamepad R3 vs Mouse Middle Click fix:
//                  - `sMhGUI+0x15D74/+0x15D78` synced pre-restart, F0 & per-frame (Gamepad=0, KBM untouched!)
//                  - `sMhMouse` prev=cur equalization (`+0x1E0=+0x160`, `+0x1D8=+0x0E8`) defeats live cursor drift
//               3. `sUserData` `shortcut_page` (`activeSave+0xF4938` + arena `+0x17CA8`) & `activeDevice`
//                  snapshot at RECORD F0, restore pre-restart & F0 on PLAY/VERIFY, restore user page on Stop
//               4. `$rng tas verify 2` immediate per-trial `verify10_report.txt` flush (after Trial 1 AND Trial 2)
//               5. Immediate `desync_last.txt` flush on `tas play` divergence (while engine still running!) ----
std::uint32_t  g_mockCritModeMutated = 0U;
std::uint32_t  g_mockPageAtRestart   = 0xFFFFFFFFU;
std::uint32_t  g_mockArenaAtRestart  = 0xFFFFFFFFU;
std::uint32_t  g_mockGuiModeAtRestart = 0xFFFFFFFFU;
std::uint32_t  g_mockGuiBtnAtRestart  = 0xFFFFFFFFU;
std::uint8_t   g_mockDevAtRestart    = 0xFFU;
std::uintptr_t g_mockActiveSavePtr   = 0U;
std::uintptr_t g_mockUserDataPtr     = 0U;
std::uintptr_t g_mockKbPtr           = 0U;
std::uintptr_t g_mockGuiPtr          = 0U;

bool __fastcall Fake_ExecuteCommand10(const char* cmdLine) {
    if (!cmdLine) return false;
    if (std::strcmp(cmdLine, "thk reset") == 0) {
        ++g_mockThkResets;
        return true;
    }
    if (std::strcmp(cmdLine, "crit reset") == 0) {
        ++g_mockCritResets;
        return true;
    }
    if (std::strncmp(cmdLine, "crit ", 5U) == 0) {
        ++g_mockCritModeMutated;
        return true;
    }
    return false;
}

std::int32_t MockBiq_RequestRestart10(BetterINQ_Session ses,
                                      const BetterINQ_RestartParams* paramsOrNull,
                                      std::uint64_t* outRequestId) {
    // Capture live sUserData shortcutPage, sMhGUI input/button mode & sMhKeyboard activeDevice
    // AT the exact instant RequestRestart is invoked (verifying pre-restart restoration!).
    if (g_mockActiveSavePtr) {
        g_mockPageAtRestart = *reinterpret_cast<const std::uint32_t*>(
            g_mockActiveSavePtr + tas::addr::kOffSaveShortcutPage);
    }
    if (g_mockUserDataPtr) {
        g_mockArenaAtRestart = *reinterpret_cast<const std::uint32_t*>(
            g_mockUserDataPtr + tas::addr::kOffSUserDataArenaShortcutPage);
    }
    if (g_mockGuiPtr) {
        g_mockGuiModeAtRestart = *reinterpret_cast<const std::uint32_t*>(
            g_mockGuiPtr + tas::addr::kOffMhGuiInputMode);
        g_mockGuiBtnAtRestart = *reinterpret_cast<const std::uint32_t*>(
            g_mockGuiPtr + tas::addr::kOffMhGuiButtonMode);
    }
    if (g_mockKbPtr) {
        g_mockDevAtRestart = *reinterpret_cast<const std::uint8_t*>(
            g_mockKbPtr + tas::addr::kOffKbActiveDeviceFlag);
    }
    return MockBiq_RequestRestart(ses, paramsOrNull, outRequestId);
}

bool ReadTextFileToString(const char* path, std::string& out) {
    out.clear();
    FILE* f = nullptr;
    if (fopen_s(&f, path, "rb") != 0 || !f) return false;
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    std::rewind(f);
    if (sz > 0) {
        out.resize(static_cast<std::size_t>(sz));
        (void)std::fread(&out[0], 1U, static_cast<std::size_t>(sz), f);
    }
    std::fclose(f);
    return true;
}

bool Test_Phase0Fixes_CritShortcutVerifyAndDesync() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 10: VirtualAlloc reserve failed");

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
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 10: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
            // Faithfully emulate MHW's sMain::updateTiming pause/step (+0x8E/+0x88 -> +0x8F) semantics!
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
               "Test 10: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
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
    std::vector<std::uint8_t> fakeSMhGui(0x16000U, 0U);
    std::vector<std::uint8_t> fakeSUserData(0x18000U, 0U);
    std::vector<std::uint8_t> fakeSaveSlots(tas::addr::kSaveSlotStride * 2U, 0U);

    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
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
    const auto guiPtr     = reinterpret_cast<std::uintptr_t>(fakeSMhGui.data());
    const auto udPtr      = reinterpret_cast<std::uintptr_t>(fakeSUserData.data());
    const auto saveBase   = reinterpret_cast<std::uintptr_t>(fakeSaveSlots.data());
    const auto activeSave = saveBase + tas::addr::kSaveSlotStride; // slotIdx = 1

    g_mockActiveSavePtr = activeSave;
    g_mockUserDataPtr   = udPtr;
    g_mockKbPtr         = kbPtr;
    g_mockGuiPtr        = guiPtr;

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhGuiPtr)      = guiPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSUserDataPtr)   = udPtr;

    *reinterpret_cast<std::int32_t*>(udPtr + tas::addr::kOffUserDataSlotIdx)             = 1;
    *reinterpret_cast<std::uintptr_t*>(udPtr + tas::addr::kOffUserDataSaveArray)         = saveBase;
    *reinterpret_cast<std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage)      = 0U;
    *reinterpret_cast<std::uint32_t*>(udPtr + tas::addr::kOffSUserDataArenaShortcutPage) = 0U;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition)                = 100.0f;
    *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition + 4U)           = 4537.0f;
    *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition + 8U)           = -250.0f;

    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;

    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\smoke10.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\smoke10.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\desync_last.txt");

    g_fakeRngMode         = kMhwRngModeSelective;
    g_fakeEpochResets     = 0ULL;
    g_mockThkResets       = 0U;
    g_mockCritResets      = 0U;
    g_mockCritModeMutated = 0U;
    g_mockBiq             = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 1U;

    BetterINQ_ApiV1 mockBiqApi{};
    mockBiqApi.structSize       = sizeof(BetterINQ_ApiV1);
    mockBiqApi.version          = BETTERINQ_API_VERSION_1;
    mockBiqApi.Release          = &MockBiq_Release;
    mockBiqApi.GetStatus        = &MockBiq_GetStatus;
    mockBiqApi.RequestRestart   = &MockBiq_RequestRestart10;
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
    fakeHost.ExecuteCommand   = &Fake_ExecuteCommand10;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 10: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 88ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callPadMove   = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);
    const auto callKbMove    = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhKeyboardMove);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);
    const auto callMouseMove = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhMouseMove);

    auto completeMockRestart = [&]() {
        g_mockBiq.status.loading = 1U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        callMainTick(mhMainPtr);
        g_mockBiq.status.loading      = 0U;
        g_mockBiq.status.restartStage = 0;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        callCmdUpdate(cmdCtrlPtr);
        callMainTick(mhMainPtr); // Latches Frame-0 Sync Barrier!
    };

    // --- 1. Record 3 frames: F0 & F1 = Gamepad (dev=0, LB+R3 on F1), F2 = KBM F2 hotbar (dev=1, page 0->1) ---
    *reinterpret_cast<std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage)      = 0U;
    *reinterpret_cast<std::uint32_t*>(udPtr + tas::addr::kOffSUserDataArenaShortcutPage) = 0U;
    *reinterpret_cast<std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag)          = 0U;

    EXPECT(eng.StartRecord("smoke10", false), "Test 10: StartRecord failed");
    callMainTick(mhMainPtr);

    for (int f = 0; f < 3; ++f) {
        std::memset(fakePad.data(), 0, fakePad.size());
        std::memset(fakeKb.data(), 0, fakeKb.size());
        if (f == 1) {
            // Gamepad Radial LB + R3 frame
            *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn) =
                tas::kPadBitLB | tas::kPadBitR3;
            *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn) =
                tas::kPadBitLB | tas::kPadBitR3;
            *reinterpret_cast<std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag) = 0U;
        } else if (f == 2) {
            // KBM F2 press mutating shortcutPage 0->1 & activeDevice 0->1
            *reinterpret_cast<std::uint32_t*>(kbPtr + tas::addr::kOffKbHotbarOn)   = (tas::kHotbarBitF2 << 14);
            *reinterpret_cast<std::uint32_t*>(kbPtr + tas::addr::kOffKbHotbarTrig) = (tas::kHotbarBitF2 << 14);
            *reinterpret_cast<std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag) = 1U;
            *reinterpret_cast<std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage)      = 1U;
            *reinterpret_cast<std::uint32_t*>(udPtr + tas::addr::kOffSUserDataArenaShortcutPage) = 1U;
        }
        callPadMove(padPtr);
        callKbMove(kbPtr);
        callMouseMove(mousePtr);
        if (f < 2) {
            callMainTick(mhMainPtr);
        }
    }

    EXPECT(eng.Stop(), "Test 10: Stop after record failed");
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().totalFrames == 3U,
           "Test 10: Expected 3 recorded frames, got %u", eng.GetStatusSnapshot().totalFrames);
    EXPECT(g_mockCritModeMutated == 0U,
           "Test 10: Option-B regression — rng_tas MUST NOT mutate rng_crit mode (got %u calls)!",
           g_mockCritModeMutated);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage) == 0U,
           "Test 10: Expected user shortcut_page=0 restored on Stop");

    std::string savedMtas;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\smoke10.mtas", savedMtas),
           "Test 10: smoke10.mtas missing");
    EXPECT(savedMtas.find("shortcut_page = 0") != std::string::npos &&
           savedMtas.find("active_device = 0") != std::string::npos,
           "Test 10: Saved tape missing captured F0 shortcut_page=0 / active_device=0");

    // --- 2 & 3. `$rng tas verify 2` + Pre-Restart & F0 `sMhGUI+0x15D74/+0x15D78`, `sMhMouse` prev=cur,
    //            `shortcut_page` restore, per-trial `verify10_report.txt` flush, and user page restore! ---
    *reinterpret_cast<std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage)      = 2U; // User pre-TAS page = 2
    *reinterpret_cast<std::uint32_t*>(udPtr + tas::addr::kOffSUserDataArenaShortcutPage) = 2U;
    *reinterpret_cast<std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag)          = 1U;
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiInputMode)            = 1U; // Stuck in Mouse mode!
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiButtonMode)           = 1U;
    *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPos)           = 0x000001C200000320ULL; // (800,450)
    *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPrevPos)       = 0x0000006400000064ULL; // (100,100)
    *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMouseUiPos)           = 0x000001C200000320ULL;
    *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMouseUiPrevPos)       = 0x0000003200000032ULL;

    EXPECT(eng.StartVerify10("smoke10", 66845U, /*trialCount=*/2U), "Test 10: StartVerify10(2) failed");
    callMainTick(mhMainPtr); // IssueRequest -> restores shortcutPage=0, guiMode=0, activeDev=0, mouse prev=cur!
    EXPECT(g_mockPageAtRestart == 0U && g_mockArenaAtRestart == 0U && g_mockDevAtRestart == 0U &&
           g_mockGuiModeAtRestart == 0U && g_mockGuiBtnAtRestart == 0U,
           "Test 10: Pre-restart IssueRequest failed to reset UI state (pg=%u ar=%u dev=%u gui=%u/%u)",
           g_mockPageAtRestart, g_mockArenaAtRestart, static_cast<unsigned>(g_mockDevAtRestart),
           g_mockGuiModeAtRestart, g_mockGuiBtnAtRestart);
    EXPECT((g_mockBiq.lastFlags & BETTERINQ_RESTART_OVERRIDE_SET) != 0U && g_mockBiq.lastSetId == -1,
           "Test 10: Expected OVERRIDE_SET with setId=-1 on live verify restart (flags=0x%X set=%d)",
           g_mockBiq.lastFlags, g_mockBiq.lastSetId);

    // Pollute shortcut page & sMhGUI mid-load -> verify Frame-0 Sync Barrier restores them to 0 AGAIN!
    *reinterpret_cast<std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage) = 3U;
    *reinterpret_cast<std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag)     = 1U;
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiInputMode)       = 2U;
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiButtonMode)      = 2U;
    completeMockRestart();
    EXPECT(*reinterpret_cast<const std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage) == 0U &&
           *reinterpret_cast<const std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiInputMode) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiButtonMode) == 0U,
           "Test 10: Frame-0 Sync Barrier failed to restore shortcutPage/activeDev/guiMode to 0");
    EXPECT(g_mockThkResets >= 1U && g_mockCritResets >= 1U && g_mockCritModeMutated == 0U,
           "Test 10: Frame-0 must call thk reset + crit reset without mutating crit mode");

    // Run Trial 1 (3 frames: F0 in-flight -> F1 Gamepad w/ live cursor drift -> F2 KBM F2!)
    callMainTick(mhMainPtr); // Finalizes F0, starts F1 (Gamepad Radial frame!)
    // Simulate live OS cursor drift & GUI Mouse flip right before F1 input hooks run (#85/#91)
    *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPos)     = 0x0000021C000003C0ULL; // (960,540)
    *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPrevPos) = 0x0000010000000100ULL;
    *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMouseUiPos)     = 0x0000021C000003C0ULL;
    *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMouseUiPrevPos) = 0x0000008000000080ULL;
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiInputMode)      = 1U;
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiButtonMode)     = 1U;
    *reinterpret_cast<std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag)    = 1U;
    callMouseMove(mousePtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    EXPECT(*reinterpret_cast<const std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPrevPos) ==
           *reinterpret_cast<const std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPos) &&
           *reinterpret_cast<const std::uint64_t*>(mousePtr + tas::addr::kOffSMhMouseUiPrevPos) ==
           *reinterpret_cast<const std::uint64_t*>(mousePtr + tas::addr::kOffSMhMouseUiPos),
           "Test 10: sMhMouse prev=cur cursor equalization FAILED!");
    EXPECT(*reinterpret_cast<const std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiInputMode) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiButtonMode) == 0U &&
           *reinterpret_cast<const std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag) == 0U,
           "Test 10: Gamepad frame failed to enforce sMhGUI=0 / activeDev=0 (R-stick+R3 mode)!");

    callMainTick(mhMainPtr); // Finalizes F1, starts F2 (KBM F2 frame: dev=1, hotbar=F2!)
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiInputMode)  = 2U; // Keyboard UI mode
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiButtonMode) = 2U;
    callMouseMove(mousePtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiInputMode) == 2U &&
           *reinterpret_cast<const std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag) == 1U,
           "Test 10: KBM F2 frame MUST NOT clobber sMhGUI=2 or activeDev=1 back to Gamepad!");

    // Pollute shortcutPage=1 at Trial 1 tail (simulating F2)
    *reinterpret_cast<std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage) = 1U;
    callMainTick(mhMainPtr); // Finalizes F2 -> AdvanceVerify10Trial(Trial 1) -> flushes report immediately!

    std::string repAfterT1;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repAfterT1),
           "Test 10: verify10_report.txt was NOT flushed immediately after Trial 1!");
    EXPECT(repAfterT1.find("status = IN_PROGRESS") != std::string::npos &&
           repAfterT1.find("trials_completed = 1 / 2") != std::string::npos &&
           repAfterT1.find("[trial 1/2] BASELINE") != std::string::npos,
           "Test 10: Trial 1 flushed report content unexpected:\n%s", repAfterT1.c_str());

    // Complete Trial 2 -> verify Trial 2 IssueRequest restored shortcutPage=0 & guiMode=0, passes, flushes COMPLETE,
    // and restores user pre-TAS shortcutPage=2 + SELECTIVE!
    callMainTick(mhMainPtr); // IssueRequest for Trial 2
    EXPECT(g_mockPageAtRestart == 0U && g_mockGuiModeAtRestart == 0U,
           "Test 10: Trial 2 IssueRequest did not reset polluted shortcutPage/guiMode to 0!");
    completeMockRestart();
    callMainTick(mhMainPtr); // F0 -> F1
    callMainTick(mhMainPtr); // F1 -> F2
    callMainTick(mhMainPtr); // Finalizes F2 -> AdvanceVerify10Trial(Trial 2) -> COMPLETE!

    std::string repAfterT2;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repAfterT2),
           "Test 10: verify10_report.txt missing after Trial 2!");
    EXPECT(repAfterT2.find("status = COMPLETE") != std::string::npos &&
           repAfterT2.find("trials_completed = 2 / 2") != std::string::npos &&
           repAfterT2.find("trials_passed = 2 / 2") != std::string::npos &&
           repAfterT2.find("[trial 2/2] PASS") != std::string::npos,
           "Test 10: Trial 2 flushed report content unexpected:\n%s", repAfterT2.c_str());
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle,
           "Test 10: Engine did not return to IDLE after verify 2");
    EXPECT(*reinterpret_cast<const std::uint32_t*>(activeSave + tas::addr::kOffSaveShortcutPage) == 2U,
           "Test 10: User pre-TAS shortcut_page=2 was NOT restored after verify 2!");
    EXPECT(g_fakeRngMode == kMhwRngModeSelective && g_mockCritModeMutated == 0U,
           "Test 10: RNG mode not restored or crit mode unexpectedly mutated after verify 2");

    // --- 4. `#73 #3`: Immediate `desync_last.txt` flush on `tas play` divergence while still running! ---
    EXPECT(eng.StartPlay("smoke10", false), "Test 10: StartPlay for desync_last test failed");
    callMainTick(mhMainPtr); // Starts F0
    callMainTick(mhMainPtr); // Finalizes F0 (match!), starts F1
    *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition) = 105.25f;
    callMainTick(mhMainPtr); // Finalizes F1 -> MUST immediately flush desync_last.txt!

    std::string desyncText;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\desync_last.txt", desyncText),
           "Test 10: desync_last.txt was NOT flushed immediately on playback desync!");
    EXPECT(desyncText.find("frame = 1") != std::string::npos &&
           desyncText.find("cause = INPUT_OR_CAMERA") != std::string::npos &&
           desyncText.find("cur[F-1]:") != std::string::npos &&
           desyncText.find("cur[F  ]:") != std::string::npos &&
           desyncText.find("ref_fp[F  ]:") != std::string::npos &&
           desyncText.find("105.25") != std::string::npos,
           "Test 10: desync_last.txt missing expected F-1/F diagnostics:\n%s", desyncText.c_str());

    eng.Shutdown();
    g_mockActiveSavePtr = 0U;
    g_mockUserDataPtr   = 0U;
    g_mockKbPtr         = 0U;
    g_mockGuiPtr        = 0U;

    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\smoke10.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\smoke10.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\desync_last.txt");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #72/#73/#77/#85/#88/#91 regressions verified (Option-B crit compliance, sMhGUI+0x15D74/0x15D78 & sMhMouse prev=cur, sUserData shortcut_page, verify 2 per-trial flush & immediate desync_last.txt)!\n");
    return true;
}

// ---- Test 11: #95/#96/#97/#98 Regressions:
//               1. True Single-Thread Lock (`sMain + 0xCC` + `+0xD0`, guarded on `+0x90 != 0`)
//                  save -> write 1 -> per-tick re-assert -> restore 16 + live `status.liveThreadNum`
//               2. Gamepad Rumble Kill-Switch (`sMhPad +0x1CA/+0x4A2/+0x77A/+0xA52` & `+0xB98`)
//                  PRE-orig during Playing/Paused/Turbo/SlowMo, backward-time clamp only during 1x Recording,
//                  and flush on Stop/RestoreAllEngineOverrides! ----
bool Test_TrueSingleThreadLockAndPadRumble() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 11: VirtualAlloc reserve failed");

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
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 11: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
            // Faithfully emulate MHW's sMain::updateTiming pause/step (+0x8E/+0x88 -> +0x8F) semantics!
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
               "Test 11: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0x2000U, 0U);
    std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    std::vector<std::uint8_t> fakeKb(0x4000U, 0U);
    std::vector<std::uint8_t> fakeMouse(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);

    const auto mhMainPtr = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto padPtr    = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr     = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr  = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;

    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit) = 60.0f;
    *reinterpret_cast<std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs) = 10000ULL;

    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\thr11.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\thr11.fp.bin");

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

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 11: Init failed");

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callPadMove  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);

    auto clearStopVib = [&]() {
        *reinterpret_cast<std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq0) = 0U;
        *reinterpret_cast<std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq1) = 0U;
        *reinterpret_cast<std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq2) = 0U;
        *reinterpret_cast<std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq3) = 0U;
    };
    auto allStopVibSet = [&]() -> bool {
        return *reinterpret_cast<const std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq0) == 1U &&
               *reinterpret_cast<const std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq1) == 1U &&
               *reinterpret_cast<const std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq2) == 1U &&
               *reinterpret_cast<const std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq3) == 1U;
    };
    auto anyStopVibSet = [&]() -> bool {
        return *reinterpret_cast<const std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq0) != 0U ||
               *reinterpret_cast<const std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq1) != 0U ||
               *reinterpret_cast<const std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq2) != 0U ||
               *reinterpret_cast<const std::uint8_t*>(padPtr + tas::addr::kOffSMhPadStopVibReq3) != 0U;
    };

    // --- 1A. Guard: when `sMain + 0x90 == 0` (pre-worker-pool boot), MUST NOT write `+0xCC`! ---
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 0U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 0U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 16U;

    EXPECT(eng.StartRecord("thr11", false), "Test 11: StartRecord (created=0) failed");
    callMainTick(mhMainPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 1U,
           "Test 11: +0x90==0 guard failed (+0xCC=%u +0xD0=%u)",
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum),
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum));
    EXPECT(eng.Stop(), "Test 11: Stop (created=0) failed");
    callMainTick(mhMainPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 16U,
           "Test 11: Failed to restore +0xD0=16 after created=0 test");

    // --- 1B. True Single-Thread Lock (`+0x90 == 1`, `mThreadNum = 16`, `mRequestThreadNum = 16`)
    //         + Canonical Monotonic Virtual Clock Phase Alignment (`mWallFrame % 420000`, `mWallMs % 60000`)
    //         + Live FPS Lock (`+0x64=60.0f`, `+0x68=60.0f`, `+0xA8=0.0f`) (#103) ---
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 16U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 16U;
    *reinterpret_cast<std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs)           = 77777ULL;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainWallFrame)        = 12345U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainAvgFps)                   = 144.25f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainInstFps)                  = 138.50f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainDeltaAccum)               = 0.375f;

    EXPECT(eng.StartRecord("thr11", false), "Test 11: StartRecord (created=1) failed");
    callMainTick(mhMainPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 1U &&
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 1U,
           "Test 11: True single-thread lock did not set +0xCC=1 and +0xD0=1!");
    {
        const std::uint32_t wf0 = *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainWallFrame);
        const std::uint64_t ms0 = *reinterpret_cast<const std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs);
        EXPECT(wf0 > 12345U && wf0 == 420001U &&
               ((wf0 - 1U) % 420000U) == 0U && ((wf0 - 1U) % 3U) == 0U && ((wf0 - 1U) % 100U) == 0U,
               "Test 11: mWallFrame not monotonically phase-aligned to 420000 (got %u)", wf0);
        EXPECT(ms0 > 77777ULL && ms0 == 120016ULL && ((ms0 - 16ULL) % 60000ULL) == 0ULL,
               "Test 11: mWallMs not monotonically phase-aligned to 60000 (got %llu)",
               static_cast<unsigned long long>(ms0));
        EXPECT(*reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainAvgFps) == 60.0f &&
               *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainInstFps) == 60.0f &&
               *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainDeltaAccum) == 0.0f,
               "Test 11: +0x64/+0x68/+0xA8 not locked to (60.0f, 60.0f, 0.0f)!");
        const auto st = eng.GetStatusSnapshot();
        EXPECT(st.hasLiveThreadNum && st.liveThreadNum == 1U,
               "Test 11: GetStatusSnapshot().liveThreadNum expected 1, got %u", st.liveThreadNum);
    }

    // Simulate external thread-count mutation -> next main tick MUST re-assert BOTH +0xCC=1 and +0xD0=1!
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 16U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 16U;
    callMainTick(mhMainPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 1U &&
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 1U,
           "Test 11: Per-tick re-assert failed to re-lock +0xCC=1 and +0xD0=1!");

    // --- 2A. Rumble during unpaused 1x Recording: forward wallMs preserves rumble; backward prevWallMs clamps to 0 ---
    clearStopVib();
    const std::uint64_t curWallMs = *reinterpret_cast<const std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs);
    *reinterpret_cast<std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) = curWallMs - 16ULL;
    callPadMove(padPtr);
    EXPECT(!anyStopVibSet() &&
           *reinterpret_cast<const std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) == (curWallMs - 16ULL),
           "Test 11: Unpaused 1x Recording (forward time) MUST preserve live rumble!");

    *reinterpret_cast<std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) = curWallMs + 500ULL; // backward snap!
    callPadMove(padPtr);
    EXPECT(!anyStopVibSet() &&
           *reinterpret_cast<const std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) == 0ULL,
           "Test 11: Unpaused 1x Recording backward mPrevWallMs MUST zero +0xB98 without muting rumble!");

    // --- 2B. Rumble during Paused: MUST set all 4 stopVib bytes + zero +0xB98 ---
    EXPECT(eng.Pause(), "Test 11: Pause failed");
    callMainTick(mhMainPtr);
    clearStopVib();
    *reinterpret_cast<std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) = 12345ULL;
    callPadMove(padPtr);
    EXPECT(allStopVibSet() &&
           *reinterpret_cast<const std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) == 0ULL,
           "Test 11: Paused state MUST silence all 4 pad rumble motors & zero +0xB98!");

    // --- 2C. Rumble during Playing + second run from totally different raw phase (% 3 == 2) ---
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainWallFrame) = 500002U; // % 3 == 2
    *reinterpret_cast<std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs)    = 199999ULL;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainAvgFps)            = 91.5f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainInstFps)           = 88.25f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainDeltaAccum)        = 0.9f;
    EXPECT(eng.StartPlay("thr11", false), "Test 11: StartPlay failed");
    callMainTick(mhMainPtr);
    {
        const std::uint32_t wfPlay = *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainWallFrame);
        const std::uint64_t msPlay = *reinterpret_cast<const std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs);
        EXPECT(wfPlay > 500002U && wfPlay == 840001U && (wfPlay % 420000U) == 1U,
               "Test 11: Play run mWallFrame did not align strictly up with identical phase (got %u)", wfPlay);
        EXPECT(msPlay > 199999ULL && msPlay == 240016ULL && ((msPlay - 16ULL) % 60000ULL) == 0ULL,
               "Test 11: Play run mWallMs did not align strictly up with identical phase (got %llu)",
               static_cast<unsigned long long>(msPlay));
        EXPECT(*reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainAvgFps) == 60.0f &&
               *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainInstFps) == 60.0f &&
               *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainDeltaAccum) == 0.0f,
               "Test 11: Play run did not lock +0x64/+0x68/+0xA8!");
    }
    clearStopVib();
    *reinterpret_cast<std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) = 54321ULL;
    callPadMove(padPtr);
    EXPECT(allStopVibSet() &&
           *reinterpret_cast<const std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) == 0ULL,
           "Test 11: Playing state MUST silence all 4 pad rumble motors & zero +0xB98!");

    // --- 2D. Stop() -> flushes pad rumble + restores BOTH +0xCC=16 and +0xD0=16! ---
    clearStopVib();
    *reinterpret_cast<std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) = 99999ULL;
    EXPECT(eng.Stop(), "Test 11: Stop failed");
    callMainTick(mhMainPtr);
    EXPECT(allStopVibSet() &&
           *reinterpret_cast<const std::uint64_t*>(padPtr + tas::addr::kOffSMhPadPrevWallMs) == 0ULL,
           "Test 11: RestoreAllEngineOverrides on Stop MUST flush pad rumble & zero +0xB98!");
    EXPECT(*reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 16U &&
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 16U,
           "Test 11: Stop failed to restore +0xCC=16 and +0xD0=16 (+0xCC=%u +0xD0=%u)!",
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum),
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum));
    {
        const auto st = eng.GetStatusSnapshot();
        EXPECT(st.hasLiveThreadNum && st.liveThreadNum == 16U,
               "Test 11: Post-Stop GetStatusSnapshot().liveThreadNum expected 16, got %u", st.liveThreadNum);
    }

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\thr11.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\thr11.fp.bin");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #95/#96/#97/#98 regressions verified (true single-thread sMain+0xCC/+0xD0 +0x90 guard & sMhPad rumble kill-switch/clamp)!\n");
    return true;
}

// ---- Test 12: #108/#110 Better-IN-Q Crash & First-Restart Delay Regressions:
//               (a) Pre-issue readiness wait (`startupReady == 0` holds in `IssueRequest`) + explicit
//                   `setId = -1` with `BETTERINQ_RESTART_OVERRIDE_SET` asserted on live restart path
//               (b) Async `PollCommandStatus` `BETTERINQ_CMD_FAILED` (`BETTERINQ_ERR_BUSY`) -> backoff retry -> success
//               (c) Non-retryable `BETTERINQ_ERR_DORMANT` -> immediate fast-fail to `Idle` with 0 retries
//               (d) Hub-origin (`!inQuest`): stays in `WaitingLeave` despite `!inQuest`, detects `restartStage 1 -> 0`
//                   stall with auto-retry, and latches Frame-0 cleanly on `loading 1 -> 0` + `inQuest == true`! ----
bool Test_BetterInqSetIdOverrideAndAsyncRetries() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 12: VirtualAlloc reserve failed");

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
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 12: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
            // Faithfully emulate MHW's sMain::updateTiming pause/step (+0x8E/+0x88 -> +0x8F) semantics!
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
               "Test 12: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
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
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;

    // Initial In-Quest state (Q66845)
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    g_fakeRngMode     = kMhwRngModeSelective;
    g_fakeEpochResets = 0ULL;
    g_mockThkResets   = 0U;
    g_mockCritResets  = 0U;
    g_mockBiq         = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 0U; // Held back to test pre-issue readiness wait!
    g_mockBiq.status.loading         = 0U;
    g_mockBiq.status.restartStage    = 0;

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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 12: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 99ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    // --- (a) Pre-issue readiness wait (`startupReady == 0`) + explicit `setId = -1` OVERRIDE_SET ---
    EXPECT(eng.RequestRestart(66845U), "Test 12(a): RequestRestart failed");
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    EXPECT(g_mockBiq.requestCount == 0U &&
           eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 12(a): Must wait in IssueRequest while startupReady==0 (reqs=%u mode=%u)",
           g_mockBiq.requestCount, static_cast<unsigned>(eng.GetStatusSnapshot().mode));

    g_mockBiq.status.startupReady = 1U;
    g_mockBiq.setStage1OnReq      = false; // Next step tests async ERR_BUSY failure before stage advances
    callMainTick(mhMainPtr);
    EXPECT(g_mockBiq.requestCount == 1U &&
           g_mockBiq.lastQuestId == 66845 &&
           (g_mockBiq.lastFlags & BETTERINQ_RESTART_OVERRIDE_SET) != 0U &&
           g_mockBiq.lastSetId == -1,
           "Test 12(a): Expected RequestRestart(Q66845, OVERRIDE_SET, setId=-1) once startupReady=1 (cnt=%u flags=0x%X set=%d)",
           g_mockBiq.requestCount, g_mockBiq.lastFlags, g_mockBiq.lastSetId);

    // --- (b) Async `BETTERINQ_CMD_FAILED` (`BETTERINQ_ERR_BUSY`) -> 350ms backoff retry -> success ---
    g_mockBiq.cmdState  = BETTERINQ_CMD_FAILED;
    g_mockBiq.cmdResult = BETTERINQ_ERR_BUSY;
    callMainTick(mhMainPtr); // WaitingLeave sees FAILED/ERR_BUSY -> schedules retry in +350ms
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && g_mockBiq.requestCount == 1U,
           "Test 12(b): Async ERR_BUSY should keep Restarting and defer retry (mode=%u reqs=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), g_mockBiq.requestCount);

    callMainTick(mhMainPtr); // Immediate tick inside 350ms backoff must NOT re-issue yet
    EXPECT(g_mockBiq.requestCount == 1U,
           "Test 12(b): Retry fired prematurely before 350ms backoff (reqs=%u)", g_mockBiq.requestCount);

    ::Sleep(370);
    g_mockBiq.cmdState       = BETTERINQ_CMD_COMPLETED;
    g_mockBiq.cmdResult      = BETTERINQ_OK;
    g_mockBiq.setStage1OnReq = true;
    callMainTick(mhMainPtr); // Backoff elapsed -> issues retry #2!
    EXPECT(g_mockBiq.requestCount == 2U &&
           (g_mockBiq.lastFlags & BETTERINQ_RESTART_OVERRIDE_SET) != 0U &&
           g_mockBiq.lastSetId == -1,
           "Test 12(b): Expected retry #2 with OVERRIDE_SET=-1 after 350ms backoff (reqs=%u flags=0x%X set=%d)",
           g_mockBiq.requestCount, g_mockBiq.lastFlags, g_mockBiq.lastSetId);

    // Complete reload -> Frame-0 latch -> Paused
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused,
           "Test 12(b): Expected Frame-0 latch (Paused) after ERR_BUSY retry succeeded (mode=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));
    EXPECT(eng.Stop(), "Test 12(b): Stop failed");
    callMainTick(mhMainPtr);

    // --- (c) Non-retryable async failure (`BETTERINQ_ERR_DORMANT`) -> immediate fast-fail with 0 retries ---
    g_mockBiq.requestCount        = 0U;
    g_mockBiq.status.restartStage = 0;
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.setStage1OnReq      = false;
    g_mockBiq.cmdState            = BETTERINQ_CMD_FAILED;
    g_mockBiq.cmdResult           = BETTERINQ_ERR_DORMANT;
    EXPECT(eng.RequestRestart(66845U), "Test 12(c): RequestRestart failed");
    callMainTick(mhMainPtr); // IssueRequest -> WaitingLeave (requestCount == 1)
    callMainTick(mhMainPtr); // WaitingLeave polls FAILED/ERR_DORMANT -> fast-fail -> Idle!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           g_mockBiq.requestCount == 1U &&
           g_fakeRngMode == kMhwRngModeSelective,
           "Test 12(c): Non-retryable ERR_DORMANT must fast-fail with 0 retries & restore RNG mode (mode=%u reqs=%u rng=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), g_mockBiq.requestCount, g_fakeRngMode);

    // --- (d) Hub-origin (`!inQuest`): stays in `WaitingLeave`, detects `restartStage 1 -> 0` stall -> auto-retries -> completes ---
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U; // Hub (NOT in quest!)
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 0U;
    g_mockBiq.requestCount        = 0U;
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    g_mockBiq.status.startupReady = 1U;
    g_mockBiq.setStage1OnReq      = true;
    g_mockBiq.cmdState            = BETTERINQ_CMD_COMPLETED;
    g_mockBiq.cmdResult           = BETTERINQ_OK;

    EXPECT(eng.RequestRestart(66845U), "Test 12(d): Hub RequestRestart failed");
    callMainTick(mhMainPtr); // IssueRequest (preRestartInQuest_=false) -> RequestRestart #1 (restartStage=1)
    EXPECT(g_mockBiq.requestCount == 1U && g_mockBiq.status.restartStage == 1,
           "Test 12(d): Hub initial RequestRestart failed");

    // Multiple ticks in Hub (`!inQuest`, `loading==0`, `restartStage==1`): MUST stay in WaitingLeave (NOT prematurely WaitingControl!)
    callMainTick(mhMainPtr); // Polls COMPLETED/OK, sets sawRestartActive_=true
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && g_mockBiq.requestCount == 1U,
           "Test 12(d): Hub must remain in Restarting/WaitingLeave while loading==0");

    // Simulate CantQ()/RestartWatchdog dropping restartStage 1 -> 0 without departure!
    g_mockBiq.status.restartStage = 0;
    callMainTick(mhMainPtr); // Starts restartInactiveMs_ timer inside WaitingLeave
    ::Sleep(1050);           // Exceeds 1000ms stallLimitMs (sawRestartActive_ == true)
    callMainTick(mhMainPtr); // WaitingLeave detects stage=0 stall -> schedules auto-retry (+400ms) -> IssueRequest!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && g_mockBiq.requestCount == 1U,
           "Test 12(d): Expected stage=0 stall to enter 400ms retry backoff (mode=%u reqs=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), g_mockBiq.requestCount);

    ::Sleep(420);
    callMainTick(mhMainPtr); // Auto-retry fires RequestRestart #2!
    EXPECT(g_mockBiq.requestCount == 2U &&
           (g_mockBiq.lastFlags & BETTERINQ_RESTART_OVERRIDE_SET) != 0U &&
           g_mockBiq.lastSetId == -1,
           "Test 12(d): Hub stage=0 stall did NOT auto-retry (proves WaitingLeave retention + retry; reqs=%u flags=0x%X set=%d)",
           g_mockBiq.requestCount, g_mockBiq.lastFlags, g_mockBiq.lastSetId);

    // Complete Hub -> Quest 66845 load -> Frame-0 latch!
    g_mockBiq.status.loading = 1U;
    callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl (sawLoadingAfterLeave_=true)
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // WaitingControl latches Frame-0!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused,
           "Test 12(d): Hub-origin restart failed to latch Frame-0 after load (mode=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));

    eng.Shutdown();
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #108/#110 BetterINQ regressions verified (setId=-1 OVERRIDE_SET, startupReady wait, async ERR_BUSY retry, ERR_DORMANT fast-fail, Hub WaitingLeave + stage=0 auto-retry)!\n");
    return true;
}

// ---- Test 13: #116/#117 Read-Only `TasEmoteCamDiag` Capture, Hash Invariance,
//               Hex Diff Formatting & `verify10_report.txt` `gameplay_diff` / `final` Summary ----
bool Test_EmoteCamDiagAndVerifyGameplaySummary() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 13: VirtualAlloc reserve failed");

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
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 13: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
            // Faithfully emulate MHW's sMain::updateTiming pause/step (+0x8E/+0x88 -> +0x8F) semantics!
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
               "Test 13: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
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
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 1U;
    *reinterpret_cast<std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs)           = 120000ULL;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainWallFrame)        = 420005U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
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

    // --- 1. Populate ALL 13 TasEmoteCamDiag fields & verify SEH capture + stateHash32 invariance ---
    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffPlEmoteId)      = 0x31U;
    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffPlAimMode)      = 2U;
    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffPlSlerpMode)    = 1U;
    *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlTurnAngleDeg)         = -0.83f;
    *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlTurnAppliedDeg)       = -0.107f;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlTurnActive)    = 1U;
    const float initAimA[3]   = { 10.0f, 20.0f, 30.0f };
    const float initAimB[3]   = { 40.0f, 50.0f, 60.0f };
    const float initEye[3]    = { 1.0f, 2.0f, 3.0f };
    const float initLook[3]   = { 4.0f, 5.0f, 6.0f };
    const float initFwd[3]    = { 0.0f, 0.0f, 1.0f };
    const float initSmooth[3] = { 7.0f, 8.0f, 9.0f };
    std::memcpy(fakePlayer.data() + tas::addr::kOffPlAimPosA, initAimA, 12U);
    std::memcpy(fakePlayer.data() + tas::addr::kOffPlAimPosB, initAimB, 12U);
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamEyePos, initEye, 12U);
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamLookAt, initLook, 12U);
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamForward, initFwd, 12U);
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamSmoothTarget, initSmooth, 12U);

    tas::TasTelemetrySnapshot snapA{};
    EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 5088U, 0U, 0U, snapA), "Test 13: CollectTelemetrySEH failed");
    EXPECT(snapA.diag.hasDiag == 0x07U &&
           snapA.diag.emoteId == 0x31U && snapA.diag.aimMode == 2U && snapA.diag.slerpMode == 1U &&
           snapA.diag.turnActive == 1U && snapA.diag.turnAngleDeg == -0.83f &&
           snapA.diag.turnAppliedDeg == -0.107f &&
           snapA.diag.aimPosA[0] == 10.0f && snapA.diag.aimPosB[2] == 60.0f &&
           snapA.diag.camEyePos[0] == 1.0f && snapA.diag.camLookAt[2] == 6.0f &&
           snapA.diag.camFwd[2] == 1.0f && snapA.diag.camSmoothTarget[2] == 9.0f &&
           snapA.diag.wallFrame == 420005U && snapA.diag.wallMs == 120000ULL && snapA.diag.threadNum == 1U,
           "Test 13: CollectTelemetrySEH did not capture all 13 TasEmoteCamDiag fields (has=0x%X emote=0x%X)",
           static_cast<unsigned>(snapA.diag.hasDiag), snapA.diag.emoteId);

    tas::TasDesyncFingerprint fpA{}, fpB{};
    tas::BuildFingerprintFromSnapshot(snapA, fpA);
    tas::TasTelemetrySnapshot snapB = snapA;
    snapB.diag.emoteId          = 0x99U;
    snapB.diag.camEyePos[0]     = 999.5f;
    snapB.diag.aimPosB[1]       = -123.25f;
    snapB.diag.turnAngleDeg     = 45.0f;
    snapB.diag.wallFrame       += 420000U;
    tas::BuildFingerprintFromSnapshot(snapB, fpB);
    EXPECT(fpA.stateHash32 == fpB.stateHash32,
           "Test 13: TasEmoteCamDiag MUST NOT affect stateHash32 (0x%08X vs 0x%08X)!",
           fpA.stateHash32, fpB.stateHash32);

    // --- 2. Verify FormatEmoteCamDiagDiff (0 diff on aligned clock bases; exact hex flags on ULP diff) ---
    tas::TasEmoteCamDiag dAligned = snapA.diag;
    dAligned.wallFrame += 420000U;
    dAligned.wallMs    += 60000ULL;
    char dBuf[1536]{};
    const std::uint32_t dCnt0 = tas::FormatEmoteCamDiagDiff(snapA.diag, dAligned, dBuf, sizeof(dBuf));
    EXPECT(dCnt0 == 0U && std::strstr(dBuf, "DIFFS=[NONE]") != nullptr,
           "Test 13: Aligned clock base should yield 0 diag diffs (cnt=%u buf=%s)", dCnt0, dBuf);

    tas::TasEmoteCamDiag dMut = dAligned;
    std::uint32_t eyeBits = 0x3F800001U; // 1.0f + 1 ULP
    std::memcpy(&dMut.camEyePos[0], &eyeBits, 4U);
    dMut.aimPosB[2]   = 60.5f;
    dMut.emoteId      = 0x32U;
    dMut.turnAngleDeg = -0.84f;
    const std::uint32_t dCnt4 = tas::FormatEmoteCamDiagDiff(snapA.diag, dMut, dBuf, sizeof(dBuf));
    EXPECT(dCnt4 == 4U &&
           std::strstr(dBuf, "DIFFS=[emote,turn,aimB,eye]") != nullptr &&
           std::strstr(dBuf, "*eye=(3F800000,40000000,40400000)->(3F800001,40000000,40400000)") != nullptr &&
           std::strstr(dBuf, "*emote=0x31->0x32") != nullptr &&
           std::strstr(dBuf, "*aimB=") != nullptr &&
           std::strstr(dBuf, "*turn=") != nullptr,
           "Test 13: FormatEmoteCamDiagDiff hex diff mismatch (cnt=%u buf=%s)", dCnt4, dBuf);

    // --- 3. End-to-end `verify 2` reporting: Scenario A (HASH_ONLY_SUBTLE @ F1, final F2 EXACT)
    //                                         Scenario B (HASH_ONLY_SUBTLE @ F1 + gameplay_diff @ F2) ---
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\diag13.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\diag13.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");

    g_fakeRngMode     = kMhwRngModeSelective;
    g_fakeEpochResets = 0ULL;
    g_mockThkResets   = 0U;
    g_mockCritResets  = 0U;
    g_mockBiq         = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 1U;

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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 13: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 113ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto completeMockRestart = [&]() {
        g_mockBiq.status.loading = 1U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        callMainTick(mhMainPtr);
        g_mockBiq.status.loading      = 0U;
        g_mockBiq.status.restartStage = 0;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        callCmdUpdate(cmdCtrlPtr);
        callMainTick(mhMainPtr);
    };

    // Record a 3-frame neutral tape ("diag13")
    const std::uint32_t q1RefBits = 0x3EAAEBFEU;
    const std::uint32_t q3RefBits = 0x3F715060U;
    const std::uint32_t q1CurBits = 0x3EAAEC10U; // +18 ULP (exact live F5088 pattern!)
    const std::uint32_t q3CurBits = 0x3F71505EU; // -2 ULP
    auto setBaselineState = [&]() {
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition)      = 100.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition + 4U) = 4537.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition + 8U) = -250.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelRotation)      = 0.0f;
        std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &q1RefBits, 4U);
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelRotation + 8U) = 0.0f;
        std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 12U, &q3RefBits, 4U);
        std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamEyePos, initEye, 12U);
    };
    setBaselineState();

    EXPECT(eng.StartRecord("diag13", false), "Test 13: StartRecord failed");
    callMainTick(mhMainPtr); // F0
    callMainTick(mhMainPtr); // F1
    callMainTick(mhMainPtr); // F2
    EXPECT(eng.Stop(), "Test 13: Stop failed");
    callMainTick(mhMainPtr);

    // Scenario A: Trial 2 has ONLY HASH_ONLY_SUBTLE @ F1 (18-ULP plQuat + 1-ULP eye), F2 EXACT!
    EXPECT(eng.StartVerify10("diag13", 66845U, 2U), "Test 13A: StartVerify10 failed");
    callMainTick(mhMainPtr);
    completeMockRestart();
    // Trial 1 (Baseline): F0, F1, F2
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    // Trial 2:
    callMainTick(mhMainPtr);
    completeMockRestart();
    callMainTick(mhMainPtr); // Finalizes F0 (EXACT), starts F1
    // Mutate plQuat (+18/-2 ULP) & camEyePos[0] (+1 ULP) for F1 ONLY
    std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &q1CurBits, 4U);
    std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 12U, &q3CurBits, 4U);
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamEyePos, &eyeBits, 4U);
    callMainTick(mhMainPtr); // Finalizes F1 (HASH_ONLY_SUBTLE + *eye), starts F2
    setBaselineState();      // Restore exact baseline for F2 (final frame!)
    callMainTick(mhMainPtr); // Finalizes F2 -> writes verify10_report.txt!

    std::string repA;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repA),
           "Test 13A: verify10_report.txt missing");
    EXPECT(repA.find("diag[F-1]:") != std::string::npos &&
           repA.find("diag[F  ]:") != std::string::npos &&
           repA.find("*eye=(3F800000,40000000,40400000)->(3F800001,40000000,40400000)") != std::string::npos &&
           repA.find("gameplay_diff: NONE") != std::string::npos &&
           repA.find("final[F2]: EXACT") != std::string::npos,
           "Test 13A: verify10_report.txt missing expected diag / gameplay_diff=NONE / final[F2] EXACT:\n%s",
           repA.c_str());

    // Scenario B: Trial 2 has HASH_ONLY_SUBTLE @ F1 AND gameplay_diff (plPos shift) @ F2!
    setBaselineState();
    EXPECT(eng.StartVerify10("diag13", 66845U, 2U), "Test 13B: StartVerify10 failed");
    callMainTick(mhMainPtr);
    completeMockRestart();
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    completeMockRestart();
    callMainTick(mhMainPtr); // Finalizes F0, starts F1
    std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &q1CurBits, 4U);
    std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 12U, &q3CurBits, 4U);
    callMainTick(mhMainPtr); // Finalizes F1 (HASH_ONLY_SUBTLE), starts F2
    *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition) = 102.5f; // Gameplay diff @ F2!
    callMainTick(mhMainPtr); // Finalizes F2 -> writes verify10_report.txt!

    std::string repB;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repB),
           "Test 13B: verify10_report.txt missing");
    EXPECT(repB.find("diag[F-1]:") != std::string::npos &&
           repB.find("diag[F  ]:") != std::string::npos &&
           repB.find("gameplay_diff: @F2 (INPUT_OR_CAMERA:") != std::string::npos &&
           repB.find("gameplay_fields:") != std::string::npos &&
           repB.find("final[F2]: DIFF") != std::string::npos,
           "Test 13B: verify10_report.txt missing expected gameplay_diff=@F2 / final[F2] DIFF:\n%s",
           repB.c_str());

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\diag13.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\diag13.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #116/#117 Emote/Cam diag capture, hash invariance, hex diff & verify10_report gameplay_diff/final summary verified!\n");
    return true;
}

// ---- Test 14: #124 Frame-0 `cHumanController` Side-Wall Raycast Probe (`+0x2764..+0x2E04`)
//               & `uMhCamera` Auto-Framing Spring Damper (`+0x16E8..+0x1740`) Reset,
//               Self-Pointer Safety Guard & Vtable Preservation (`+0x2DC0`, `+0x2DE8`, `+0x16E0`) ----
bool Test_Frame0CameraSpringAndWallProbeReset() {
    // 1. Verify exact #124 address constants & ring buffer stride geometry
    static_assert(tas::addr::kOffHmCtrlWallRingL + tas::addr::kHmCtrlWallRingCount * 4U ==
                  tas::addr::kOffHmCtrlWallRingLIdx, "WallRingL size mismatch");
    static_assert(tas::addr::kOffHmCtrlWallRingLIdx + 4U == tas::addr::kOffHmCtrlWallRingR,
                  "WallRingR start mismatch");
    static_assert(tas::addr::kOffHmCtrlWallRingR + tas::addr::kHmCtrlWallRingCount * 4U ==
                  tas::addr::kOffHmCtrlWallRingRIdx, "WallRingR size mismatch");
    static_assert(tas::addr::kOffHmCtrlWallRingL == 0x2764U &&
                  tas::addr::kOffHmCtrlWallRingLIdx == 0x2A84U &&
                  tas::addr::kOffHmCtrlWallRingR == 0x2A88U &&
                  tas::addr::kOffHmCtrlWallRingRIdx == 0x2DA8U &&
                  tas::addr::kOffHmCtrlAvgLPtr == 0x2DB0U &&
                  tas::addr::kOffHmCtrlAvgLVft == 0x2DC0U &&
                  tas::addr::kOffHmCtrlAvgRPtr == 0x2DD8U &&
                  tas::addr::kOffHmCtrlAvgRVft == 0x2DE8U &&
                  tas::addr::kOffHmCtrlWallProbeCounter == 0x2E00U &&
                  tas::addr::kOffHmCtrlWallProbeSideToggle == 0x2E04U &&
                  tas::addr::kOffCamSpringVft == 0x16E0U &&
                  tas::addr::kOffCamSpringSnapFlag == 0x16E8U &&
                  tas::addr::kOffCamSpringStiffness == 0x16ECU &&
                  tas::addr::kOffCamSpringDamping == 0x16F0U &&
                  tas::addr::kOffCamSpringCur == 0x1700U &&
                  tas::addr::kOffCamSpringTarget == 0x1710U &&
                  tas::addr::kOffCamSpringPrevTarget == 0x1720U &&
                  tas::addr::kOffCamSpringAccum == 0x1730U &&
                  tas::addr::kOffCamSpringSkipFlag == 0x1740U,
                  "Test 14: #124 offset constant mismatch!");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 14: VirtualAlloc reserve failed");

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
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 14: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
            // Faithfully emulate MHW's sMain::updateTiming pause/step (+0x8E/+0x88 -> +0x8F) semantics!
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
               "Test 14: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    std::vector<std::uint8_t> fakePlayer(0x14000U, 0U);
    std::vector<std::uint8_t> fakePadCtrl(0x5000U, 0U);
    std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
    std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    std::vector<std::uint8_t> fakeKb(0x4000U, 0U);
    std::vector<std::uint8_t> fakeMouse(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);

    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto padCtrlPtr = reinterpret_cast<std::uintptr_t>(fakePadCtrl.data());
    const auto hmCtrlPtr  = padCtrlPtr + tas::addr::kOffHmCtrlSub;
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr      = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr   = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr  = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlPadCtrl)           = padCtrlPtr;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;

    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    g_fakeRngMode     = kMhwRngModeSelective;
    g_fakeEpochResets = 0ULL;
    g_mockBiq         = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 1U;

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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 14: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 114ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto runRestartToFrame0 = [&]() {
        EXPECT(eng.RequestRestart(66845U), "Test 14: RequestRestart failed");
        callMainTick(mhMainPtr);
        g_mockBiq.status.loading = 1U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        callMainTick(mhMainPtr);
        g_mockBiq.status.loading      = 0U;
        g_mockBiq.status.restartStage = 0;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        callCmdUpdate(cmdCtrlPtr);
        callMainTick(mhMainPtr); // Triggers ExecuteFrame0SyncBarrier -> FlushCmdCtrlAndCameraSEH!
        return eng.GetStatusSnapshot().mode == tas::EngineMode::Paused;
    };

    const std::uintptr_t kSentinelAvgVft = 0x0000000142F14D30ULL;
    const std::uintptr_t kSentinelCamVft = 0x000000014335AA55ULL;

    // --- 2. Self-pointer guard negative test: wrong +0x2DB0 / +0x2DD8 MUST skip hmCtrl writes! ---
    *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLPtr) = 0xDEADBEEF0000ULL;
    *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRPtr) = 0xCAFEBABE0000ULL;
    *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLVft) = kSentinelAvgVft;
    *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRVft) = kSentinelAvgVft;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallRingL)        = 0.375f;
    *reinterpret_cast<std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallProbeCounter) = 777U;
    *reinterpret_cast<std::uint16_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallProbeSideToggle) = 0x0101U;
    *reinterpret_cast<std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamSpringVft) = kSentinelCamVft;

    EXPECT(runRestartToFrame0(), "Test 14(guard): Frame-0 latch failed");
    EXPECT(*reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallRingL) == 0.375f &&
           *reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallProbeCounter) == 777U &&
           *reinterpret_cast<const std::uint16_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallProbeSideToggle) == 0x0101U &&
           *reinterpret_cast<const std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLVft) == kSentinelAvgVft &&
           *reinterpret_cast<const std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRVft) == kSentinelAvgVft,
           "Test 14(guard): Self-pointer guard FAILED — mutated hmCtrl when +0x2DB0/+0x2DD8 did not match!");
    EXPECT(eng.Stop(), "Test 14(guard): Stop failed");
    callMainTick(mhMainPtr);

    // --- 3. Positive Frame-0 reset: valid self-ptrs -> full reset + vtables untouched! ---
    const std::uintptr_t expPtrL = hmCtrlPtr + tas::addr::kOffHmCtrlWallRingL;
    const std::uintptr_t expPtrR = hmCtrlPtr + tas::addr::kOffHmCtrlWallRingR;
    *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLPtr) = expPtrL;
    *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRPtr) = expPtrR;
    *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLVft) = kSentinelAvgVft;
    *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRVft) = kSentinelAvgVft;

    // Pollute all 200+200 ring slots, indices, cAverageBuffer scalars, counter, side toggle
    auto* ringL = reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallRingL);
    auto* ringR = reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallRingR);
    for (std::uint32_t i = 0U; i < tas::addr::kHmCtrlWallRingCount; ++i) {
        ringL[i] = 0.25f + static_cast<float>(i) * 0.001f;
        ringR[i] = -0.5f - static_cast<float>(i) * 0.001f;
    }
    *reinterpret_cast<std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallRingLIdx) = 137U;
    *reinterpret_cast<std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallRingRIdx) = 42U;
    *reinterpret_cast<std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLCount)    = 99U;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLWindow)           = 12.5f;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLCur)              = 0.42f;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLTarget)           = 0.31f;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLWeight)           = 9.0f;
    *reinterpret_cast<std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRCount)    = 88U;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRWindow)           = 15.5f;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRCur)              = 0.77f;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRTarget)           = 0.66f;
    *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRWeight)           = 8.0f;
    *reinterpret_cast<std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallProbeCounter)    = 1234U;
    *reinterpret_cast<std::uint16_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallProbeSideToggle) = 0x0101U;

    // Pollute camUnit auto-framing spring damper while preserving +0x16E0 vtable
    *reinterpret_cast<std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamSpringVft)  = kSentinelCamVft;
    *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffCamSpringSnapFlag) = 0U;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamSpringStiffness)     = 99.0f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamSpringDamping)       = 77.0f;
    for (std::size_t off = tas::addr::kOffCamSpringCur; off < tas::addr::kOffCamSpringSkipFlag; off += 4U) {
        *reinterpret_cast<float*>(camUnitPtr + off) = -12.34f;
    }
    *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffCamSpringSkipFlag) = 1U;

    EXPECT(runRestartToFrame0(), "Test 14(reset): Frame-0 latch failed");

    // Verify ALL 200+200 ring entries == 1.0f, exact ctor scalars, zeroed counters, & untouched ptrs/vtables!
    bool allRingsOne = true;
    for (std::uint32_t i = 0U; i < tas::addr::kHmCtrlWallRingCount; ++i) {
        if (ringL[i] != 1.0f || ringR[i] != 1.0f) {
            allRingsOne = false;
            break;
        }
    }
    EXPECT(allRingsOne, "Test 14(reset): Wall probe ring buffers not reset to 1.0f!");
    EXPECT(*reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallRingLIdx) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallRingRIdx) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallProbeCounter) == 0U &&
           *reinterpret_cast<const std::uint16_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlWallProbeSideToggle) == 0U,
           "Test 14(reset): Wall probe indices/counter/toggle not zeroed!");
    EXPECT(*reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLCount) == 1U &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLWindow) == 6.0f &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLCur) == 1.0f &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLTarget) == 1.0f &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLWeight) == 2.0f &&
           *reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRCount) == 1U &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRWindow) == 6.0f &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRCur) == 1.0f &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRTarget) == 1.0f &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRWeight) == 2.0f,
           "Test 14(reset): cAverageBuffer L/R scalars not reset to exact ctor values!");
    EXPECT(*reinterpret_cast<const std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLPtr) == expPtrL &&
           *reinterpret_cast<const std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRPtr) == expPtrR &&
           *reinterpret_cast<const std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLVft) == kSentinelAvgVft &&
           *reinterpret_cast<const std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRVft) == kSentinelAvgVft,
           "Test 14(reset): hmCtrl self-ptrs or cAverageBuffer vtables were clobbered!");

    bool allSpringZero = true;
    for (std::size_t off = tas::addr::kOffCamSpringCur; off < tas::addr::kOffCamSpringSkipFlag; off += 4U) {
        if (*reinterpret_cast<const float*>(camUnitPtr + off) != 0.0f) {
            allSpringZero = false;
            break;
        }
    }
    EXPECT(allSpringZero &&
           *reinterpret_cast<const std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamSpringVft) == kSentinelCamVft &&
           *reinterpret_cast<const std::uint8_t*>(camUnitPtr + tas::addr::kOffCamSpringSnapFlag) == 1U &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamSpringStiffness) == 5.0f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamSpringDamping) == 3.0f &&
           *reinterpret_cast<const std::uint8_t*>(camUnitPtr + tas::addr::kOffCamSpringSkipFlag) == 0U,
           "Test 14(reset): uMhCamera spring damper not reset cleanly or +0x16E0 vtable clobbered!");

    eng.Shutdown();
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #124 Frame-0 cHumanController wall-probe & uMhCamera spring-damper reset (self-ptr guard & vtable preservation) verified!\n");
    return true;
}

float        g_lastOrigFpsLimit15 = 0.0f;
std::uint8_t g_lastOrigFixedFr15  = 1U;

void __fastcall FakeMainUpdateTimingBody15(std::uintptr_t mhMain) {
    g_lastOrigFpsLimit15 = *reinterpret_cast<const float*>(mhMain + tas::addr::kOffMainFpsLimit);
    g_lastOrigFixedFr15  = *reinterpret_cast<const std::uint8_t*>(mhMain + tas::addr::kOffMainFixedFrameRate);
    const std::uint8_t pNext = *reinterpret_cast<const std::uint8_t*>(mhMain + tas::addr::kOffMainPauseNextFrame);
    auto* pStep = reinterpret_cast<std::int32_t*>(mhMain + tas::addr::kOffMainStepCount);
    auto* pIdle = reinterpret_cast<std::uint8_t*>(mhMain + tas::addr::kOffMainPausedIdleFrame);
    if (pNext != 0U) {
        if (*pStep > 0) {
            --(*pStep);
            *pIdle = 0U;
        } else {
            *pIdle = 1U;
        }
    } else {
        *pIdle = 0U;
    }
}

// ---- Test 15: #129 Fast-Forward UX & `verify --ff` / `--ff-all` Regressions:
//               (a) `ff` in IDLE without `-r` rejected cleanly (NEVER starts Hub playback!)
//               (b) `ff -r <tape> [frame|marker]` keeps Turbo OFF during BetterINQ restart,
//                   engages Turbo Tier-1 ONLY after Frame-0 latches, and auto-pauses at exact frame/marker
//               (c) `verify 2 <tape> --ff` runs Trial 1 @ 1x and Trial 2 @ Turbo Tier-1 (post-Frame-0),
//                   disables Turbo before restart & on finish, and logs `mode=1x`/`mode=TURBO` + `fps`/`speedup`!
//               (d) `verify 2 <tape> --ff-all` runs BOTH trials @ Turbo post-Frame-0 with Turbo OFF during restart! ----
bool Test_FastForwardRestartAndVerifyFfModes() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 15: VirtualAlloc reserve failed");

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
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 15: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U) {
            // Faithfully emulate MHW's sMain::updateTiming pause/step (+0x8E/+0x88 -> +0x8F) semantics!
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
               "Test 15: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeMhRender(0x20000U, 0U);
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

    const auto mhMainPtr   = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto mhRenderPtr = reinterpret_cast<std::uintptr_t>(fakeMhRender.data());
    const auto camSysPtr   = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr  = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sPlayerPtr  = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr       = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto sQuestPtr   = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto cmdCtrlPtr  = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto padPtr      = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr       = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr    = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr   = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = mhRenderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate)    = 1U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainTargetFps)                = 60.0f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval) = 1U;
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

    // Prepare a 5-frame tape on disk (`ff15.mtas`) with a marker `arena_land = 2`!
    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ff15.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ff15.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    {
        tas::PagedFrameBuffer buf;
        for (int i = 0; i < 5; ++i) {
            tas::TasFrame fr{};
            fr.flags = tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1;
            buf.pushBack(fr);
        }
        tas::TasTapeMeta meta{};
        meta.questId     = 66845U;
        meta.totalFrames = 5U;
        std::vector<tas::TasTapeMarker> markers;
        markers.push_back(tas::TasTapeMarker{ 2U, "arena_land" });
        std::string saveErr;
        EXPECT(tas::SaveTapeMtas("build\\test_tas_engine_tmp\\tas\\ff15.mtas", buf, meta, markers, &saveErr),
               "Test 15: SaveTapeMtas(ff15) failed: %s", saveErr.c_str());
    }

    g_fakeRngMode     = kMhwRngModeSelective;
    g_fakeEpochResets = 0ULL;
    g_mockBiq         = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 1U;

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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 15: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 115ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto isTurboRegsOn = [&]() -> bool {
        // Fix #1 (#236/#237): +0x60=0 / +0x5C=1e6f are scoped strictly inside orig(mhMain),
        // then restored to +0x60=1 / +0x5C=60.0f post-orig while keeping VSync OFF (+0x1F51C=0)!
        return g_lastOrigFpsLimit15 > 1000.0f &&
               g_lastOrigFixedFr15 == 0U &&
               *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainFpsLimit) == 60.0f &&
               *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate) == 1U &&
               *reinterpret_cast<const std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval) == 0U;
    };
    auto isTurboRegsRestored = [&]() -> bool {
        return *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainFpsLimit) == 60.0f &&
               *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate) == 1U &&
               *reinterpret_cast<const std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval) == 1U;
    };
    auto completeMockRestartCheckingNoTurbo = [&]() -> bool {
        EXPECT(!eng.GetStatusSnapshot().turboActive && isTurboRegsRestored(),
               "Test 15: Turbo MUST remain OFF before/during BetterINQ restart!");
        g_mockBiq.status.loading = 1U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        callMainTick(mhMainPtr);
        EXPECT(!eng.GetStatusSnapshot().turboActive && isTurboRegsRestored(),
               "Test 15: Turbo MUST remain OFF while loading!");
        g_mockBiq.status.loading      = 0U;
        g_mockBiq.status.restartStage = 0;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        callCmdUpdate(cmdCtrlPtr);
        callMainTick(mhMainPtr); // Latches Frame-0 Sync Barrier!
        return true;
    };

    // --- (a) `ff` in IDLE without `-r` MUST be rejected (even with tape loaded in memory!) ---
    std::string loadPath, loadErr;
    EXPECT(eng.LoadTape("ff15", &loadPath, &loadErr), "Test 15(a): LoadTape failed: %s", loadErr.c_str());
    callMainTick(mhMainPtr); // Drain queued main-thread LoadTape (P0-2)
    EXPECT(eng.GetStatusSnapshot().totalFrames == 5U, "Test 15(a): Queued LoadTape did not load 5 frames");
    EXPECT(!eng.SetFastForward(false, 0xFFFFFFFFU), "Test 15(a): `ff` toggle in IDLE MUST return false!");
    EXPECT(!eng.SetFastForward(true, 3U), "Test 15(a): `ff 3` in IDLE MUST return false!");
    EXPECT(!eng.SetFastForwardMarker("arena_land"), "Test 15(a): `ff arena_land` in IDLE MUST return false!");
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           !eng.GetStatusSnapshot().turboActive && isTurboRegsRestored(),
           "Test 15(a): `ff` in IDLE must NEVER start playback or enable Turbo!");

    // --- (b1) `ff -r ff15 3`: Turbo OFF during restart -> ON post-Frame-0 -> auto-pause @ exact F3 ---
    EXPECT(eng.StartFastForwardRestart("ff15", true, 3U), "Test 15(b1): StartFastForwardRestart(F3) failed");
    callMainTick(mhMainPtr); // Queues Restart & issues RequestRestart (Turbo MUST be OFF!)
    // #132 edge-case guard: calling `ff` mid-restart MUST return false and keep Turbo OFF!
    EXPECT(!eng.SetFastForward(false, 0xFFFFFFFFU) &&
           !eng.SetFastForward(true, 3U) &&
           !eng.SetFastForwardMarker("arena_land"),
           "Test 15(b1): `ff` during Restarting MUST be rejected!");
    EXPECT(!eng.GetStatusSnapshot().turboActive && isTurboRegsRestored(),
           "Test 15(b1): `ff` during Restarting unexpectedly enabled Turbo!");
    EXPECT(completeMockRestartCheckingNoTurbo(), "Test 15(b1): restart failed");
    // Frame-0 just latched AND ran F0 (`curFrame == 1`); Turbo MUST now be ON!
    {
        const auto st = eng.GetStatusSnapshot();
        EXPECT(st.mode == tas::EngineMode::Playing && st.turboActive && isTurboRegsOn() &&
               st.hasFfTarget && st.ffTargetFrame == 3U && st.curFrame == 1U,
               "Test 15(b1): Post-F0 Turbo Playing state mismatch (mode=%u turbo=%d tgt=%d/%u curF=%u)",
               static_cast<unsigned>(st.mode), st.turboActive ? 1 : 0, st.hasFfTarget ? 1 : 0,
               st.ffTargetFrame, st.curFrame);
    }
    callMainTick(mhMainPtr); // F1 -> curFrame=2
    callMainTick(mhMainPtr); // F2 -> curFrame=3, sets pendingAutoPause_=true
    callMainTick(mhMainPtr); // Pre-orig auto-pause @ F3 -> disables Turbo, freezes sMain!
    {
        const auto st = eng.GetStatusSnapshot();
        EXPECT(st.mode == tas::EngineMode::Paused && st.curFrame == 3U &&
               !st.turboActive && isTurboRegsRestored(),
               "Test 15(b1): Did not auto-pause at exact F3 with Turbo restored (mode=%u F=%u turbo=%d)",
               static_cast<unsigned>(st.mode), st.curFrame, st.turboActive ? 1 : 0);
    }
    EXPECT(eng.Stop(), "Test 15(b1): Stop failed");
    callMainTick(mhMainPtr);

    // --- (b2) `ff -r ff15 arena_land` (marker @ F2): resolves marker after load & auto-pauses @ F2 ---
    EXPECT(eng.StartFastForwardRestart("ff15", false, 0xFFFFFFFFU, "arena_land"),
           "Test 15(b2): StartFastForwardRestart(marker) failed");
    callMainTick(mhMainPtr);
    EXPECT(completeMockRestartCheckingNoTurbo(), "Test 15(b2): restart failed");
    EXPECT(eng.GetStatusSnapshot().turboActive && eng.GetStatusSnapshot().hasFfTarget &&
           eng.GetStatusSnapshot().ffTargetFrame == 2U,
           "Test 15(b2): Marker 'arena_land' did not resolve to F2!");
    callMainTick(mhMainPtr); // F1 -> curFrame=2, pendingAutoPause_=true
    callMainTick(mhMainPtr); // Auto-pauses @ exact F2!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused &&
           eng.GetStatusSnapshot().curFrame == 2U && !eng.GetStatusSnapshot().turboActive,
           "Test 15(b2): Marker target did not auto-pause cleanly @ F2!");

    // #132 edge-case guard: run to tape end (F5) -> auto-paused at tape end -> `ff` MUST reject & preserve Paused/freeze!
    EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 15(b3): Resuming Turbo mid-tape (F2->F5) failed");
    callMainTick(mhMainPtr); // Resumes Playing F2 -> curFrame=3
    callMainTick(mhMainPtr); // F3 -> curFrame=4
    callMainTick(mhMainPtr); // F4 -> curFrame=5, pendingAutoPause_=true
    callMainTick(mhMainPtr); // Auto-pauses @ tape end F5!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused &&
           eng.GetStatusSnapshot().paused &&
           eng.GetStatusSnapshot().curFrame == 5U &&
           !eng.GetStatusSnapshot().turboActive && isTurboRegsRestored() &&
           *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPauseNextFrame) == 1U,
           "Test 15(b3): Expected auto-pause at tape end F5!");
    EXPECT(!eng.SetFastForward(false, 0xFFFFFFFFU) && !eng.SetFastForward(true, 4U),
           "Test 15(b3): `ff` while Paused at tape end MUST return false!");
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused &&
           eng.GetStatusSnapshot().paused &&
           !eng.GetStatusSnapshot().turboActive && isTurboRegsRestored() &&
           *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPauseNextFrame) == 1U,
           "Test 15(b3): `ff` at tape end corrupted Paused state or enabled Turbo!");

    EXPECT(eng.Stop(), "Test 15(b2): Stop failed");
    callMainTick(mhMainPtr);

    // --- (c) `verify 2 ff15 --ff` (Trial 1 = 1x, Trial 2 = TURBO post-Frame-0) ---
    EXPECT(eng.StartVerify10("ff15", 66845U, 2U, tas::VerifyFfMode::Compare),
           "Test 15(c): StartVerify10(--ff) failed");
    callMainTick(mhMainPtr); // IssueRequest Trial 1
    EXPECT(completeMockRestartCheckingNoTurbo(), "Test 15(c): Trial 1 restart failed");
    // Trial 1 MUST stay 1x (`turboActive == false`, `isTurboRegsRestored()`)!
    EXPECT(!eng.GetStatusSnapshot().turboActive && isTurboRegsRestored(),
           "Test 15(c): Trial 1 in `--ff` mode MUST run at 1x (Turbo OFF)!");
    for (int f = 1; f < 5; ++f) {
        callMainTick(mhMainPtr);
        EXPECT(!eng.GetStatusSnapshot().turboActive && isTurboRegsRestored(),
               "Test 15(c): Trial 1 tick %d unexpectedly enabled Turbo!", f);
    }
    callMainTick(mhMainPtr); // Finalizes F4 -> AdvanceVerify10Trial(Trial 1) -> kicks off Restart Trial 2 (Turbo OFF!)
    EXPECT(completeMockRestartCheckingNoTurbo(), "Test 15(c): Trial 2 restart failed");
    // Trial 2 MUST now have Turbo Tier-1 ON post-Frame-0!
    EXPECT(eng.GetStatusSnapshot().turboActive && isTurboRegsOn(),
           "Test 15(c): Trial 2 in `--ff` mode MUST engage Turbo Tier-1 post-Frame-0!");
    ::Sleep(5); // Ensure non-trivial elapsed ms for fps/speedup telemetry
    for (int f = 1; f < 5; ++f) {
        callMainTick(mhMainPtr);
        EXPECT(eng.GetStatusSnapshot().turboActive && isTurboRegsOn(),
               "Test 15(c): Trial 2 tick %d did not hold Turbo Tier-1!", f);
    }
    callMainTick(mhMainPtr); // Finalizes F4 -> AdvanceVerify10Trial(Trial 2) -> COMPLETE + restores Turbo!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           !eng.GetStatusSnapshot().turboActive && isTurboRegsRestored(),
           "Test 15(c): verify --ff did not restore Turbo/VSync/FPS on completion!");

    std::string repFf;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repFf),
           "Test 15(c): verify10_report.txt missing");
    EXPECT(repFf.find("ff_mode = --ff (1x vs TURBO)") != std::string::npos &&
           repFf.find("turbo_ff_mode = skip") != std::string::npos &&
           repFf.find("[trial 1/2] BASELINE 5F mode=1x wall_ms=") != std::string::npos &&
           repFf.find("[trial 2/2] PASS 0-diff across 5F mode=TURBO_SKIP wall_ms=") != std::string::npos &&
           repFf.find("fps=") != std::string::npos &&
           repFf.find("speedup=") != std::string::npos,
           "Test 15(c): verify10_report.txt missing mode=1x/mode=TURBO_SKIP or fps/speedup telemetry:\n%s",
           repFf.c_str());

    // --- (d) `verify 2 ff15 --ff-all` (BOTH trials @ TURBO post-Frame-0, OFF during restarts!) ---
    EXPECT(eng.StartVerify10("ff15", 66845U, 2U, tas::VerifyFfMode::All),
           "Test 15(d): StartVerify10(--ff-all) failed");
    callMainTick(mhMainPtr);
    EXPECT(completeMockRestartCheckingNoTurbo(), "Test 15(d): Trial 1 restart failed");
    EXPECT(eng.GetStatusSnapshot().turboActive && isTurboRegsOn(),
           "Test 15(d): Trial 1 in `--ff-all` MUST engage Turbo post-Frame-0!");
    for (int f = 1; f < 5; ++f) callMainTick(mhMainPtr);
    callMainTick(mhMainPtr); // AdvanceVerify10Trial(Trial 1) -> disables Turbo BEFORE Restart #2!
    EXPECT(completeMockRestartCheckingNoTurbo(), "Test 15(d): Trial 2 restart failed");
    EXPECT(eng.GetStatusSnapshot().turboActive && isTurboRegsOn(),
           "Test 15(d): Trial 2 in `--ff-all` MUST engage Turbo post-Frame-0!");
    for (int f = 1; f < 5; ++f) callMainTick(mhMainPtr);
    callMainTick(mhMainPtr); // COMPLETE!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           !eng.GetStatusSnapshot().turboActive && isTurboRegsRestored(),
           "Test 15(d): verify --ff-all did not restore Turbo cleanly!");

    std::string repAll;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repAll),
           "Test 15(d): verify10_report.txt missing");
    EXPECT(repAll.find("ff_mode = --ff-all (TURBO)") != std::string::npos &&
           repAll.find("[trial 1/2] BASELINE 5F mode=TURBO") != std::string::npos &&
           repAll.find("[trial 2/2] PASS 0-diff across 5F mode=TURBO") != std::string::npos,
           "Test 15(d): verify --ff-all report mismatch:\n%s", repAll.c_str());

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ff15.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ff15.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #129 FF UX (IDLE guard, ff -r <tape> [frame|marker]) & verify --ff/--ff-all (post-F0 Turbo, pre-restart disable, FPS/speedup report) verified!\n");
    return true;
}

// ---- Test 16: #137/#138 QoL 1 (Auto-Skip Opening Quest CG via `sEventDemo` Path A/B) &
//               QoL 2 (`mhw_tas.ini` persistence + `autoverify.ini` Hub -> Verify -> Clean Exit) ----
struct MockExitState16 {
    std::uint32_t count = 0U;
    std::uint32_t code  = 99U;
};
void MockExitCb16(std::uint32_t exitCode, void* ctx) {
    auto* st = static_cast<MockExitState16*>(ctx);
    if (st) {
        ++st->count;
        st->code = exitCode;
    }
}

bool Test_AutoSkipCgAndUnattendedAutoVerify() {
    static_assert(tas::addr::kOffMhMainEventDemo == 0xAF940U &&
                  tas::addr::kOffEventDemoObj == 0x0038U &&
                  tas::addr::kOffEventDemoState == 0x0058U &&
                  tas::addr::kOffEventDemoSkipReq == 0x0090U &&
                  tas::addr::kOffEventDemoLocked == 0x04D3U &&
                  tas::addr::kOffEventDemoMiniState == 0x049CU &&
                  tas::addr::kOffEventDemoMiniSkipReq == 0x04A8U &&
                  tas::addr::kOffEventDemoMiniObj == 0x04B0U &&
                  tas::addr::kOffSMhPadActionSkipMask == 0x1054U &&
                  tas::addr::kOffMhGuiOverlayBlock == 0x146CAU,
                  "Test 16: #137/#138 offset constant mismatch!");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 16: VirtualAlloc reserve failed");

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
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 16: commit hook page %zu failed", i);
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
               "Test 16: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeMhRender(0x20000U, 0U);
    std::vector<std::uint8_t> fakeEventDemo(0x1000U, 0U);
    std::vector<std::uint8_t> fakeDemoObjA(0x100U, 0U);
    std::vector<std::uint8_t> fakeDemoObjB(0x100U, 0U);
    std::vector<std::uint8_t> fakeSMhGui(0x16000U, 0U);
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

    const auto mhMainPtr    = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto mhRenderPtr  = reinterpret_cast<std::uintptr_t>(fakeMhRender.data());
    const auto evDemoPtr    = reinterpret_cast<std::uintptr_t>(fakeEventDemo.data());
    const auto demoObjAPtr  = reinterpret_cast<std::uintptr_t>(fakeDemoObjA.data());
    const auto demoObjBPtr  = reinterpret_cast<std::uintptr_t>(fakeDemoObjB.data());
    const auto guiPtr       = reinterpret_cast<std::uintptr_t>(fakeSMhGui.data());
    const auto camSysPtr    = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr   = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sPlayerPtr   = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr        = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto sQuestPtr    = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto cmdCtrlPtr   = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto padPtr       = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr        = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr     = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr    = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = mhRenderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhGuiPtr)      = guiPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainEventDemo)     = evDemoPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate)    = 1U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainTargetFps)                = 60.0f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval) = 1U;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 1U; // Cutscene locked initially
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;
    *reinterpret_cast<std::uint8_t*>(demoObjBPtr + tas::addr::kOffUnitAliveFlags)    = 0x0EU;

    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;     // inQuest
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U; // Q66845
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\mhw_tas.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\autoverify.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\auto16.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\auto16.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");

    // Save 4-frame tape `auto16.mtas`
    {
        tas::PagedFrameBuffer buf;
        for (int i = 0; i < 4; ++i) {
            tas::TasFrame fr{};
            fr.flags = tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1;
            buf.pushBack(fr);
        }
        tas::TasTapeMeta meta{};
        meta.questId     = 66845U;
        meta.totalFrames = 4U;
        std::vector<tas::TasTapeMarker> markers;
        std::string saveErr;
        EXPECT(tas::SaveTapeMtas("build\\test_tas_engine_tmp\\tas\\auto16.mtas", buf, meta, markers, &saveErr),
               "Test 16: SaveTapeMtas(auto16) failed: %s", saveErr.c_str());
    }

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

    BetterINQ_ApiV1 mockBiqApi{};
    mockBiqApi.structSize       = sizeof(BetterINQ_ApiV1);
    mockBiqApi.version          = BETTERINQ_API_VERSION_1;
    mockBiqApi.Release          = &MockBiq_Release;
    mockBiqApi.GetStatus        = &MockBiq_GetStatus;
    mockBiqApi.RequestRestart   = &MockBiq_RequestRestart;
    mockBiqApi.GetCommandStatus = &MockBiq_GetCommandStatus;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 16: Init failed");
    EXPECT(eng.GetAutoSkipCg(), "Test 16: Default auto_skip_cg should be true");

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callPadMove   = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto clearUiPad = [&]() {
        *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn)   = 0U;
        *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadTrig) = 0U;
    };
    auto getUiPadTrg = [&]() -> std::uint32_t {
        return *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadTrig);
    };
    auto getUiPadOn = [&]() -> std::uint32_t {
        return *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn);
    };

    // --- (a) QoL 1: Path A + custom remap mask + 10F cooldown + overlay block + Path B + safety guards ---
    const std::uint32_t kCustomSkipMask = 0x00000040U;
    *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadActionSkipMask) = kCustomSkipMask;
    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock)     = 0U;
    *reinterpret_cast<std::uintptr_t*>(evDemoPtr + tas::addr::kOffEventDemoObj)     = demoObjAPtr;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)    = 5U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoSkipReq)   = 0U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoLocked)    = 0U;

    clearUiPad();
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT((getUiPadTrg() & kCustomSkipMask) == kCustomSkipMask &&
           (getUiPadOn() & kCustomSkipMask) == kCustomSkipMask,
           "Test 16(a): Path A did not pulse live remap mask 0x%X (trg=0x%X on=0x%X)",
           kCustomSkipMask, getUiPadTrg(), getUiPadOn());

    // Cooldown: next 9 frames MUST NOT pulse; 10th frame MUST pulse again
    for (int f = 1; f <= 9; ++f) {
        clearUiPad();
        callMainTick(mhMainPtr);
        callPadMove(padPtr);
        EXPECT(getUiPadTrg() == 0U, "Test 16(a): Cooldown violated at delta=%dF (trg=0x%X)", f, getUiPadTrg());
    }
    clearUiPad();
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT((getUiPadTrg() & kCustomSkipMask) == kCustomSkipMask,
           "Test 16(a): Expected skip re-pulse after 10F cooldown (trg=0x%X)", getUiPadTrg());

    // Overlay block (`+0x146CA == 1`) MUST suppress pulse even after 10F cooldown!
    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock) = 1U;
    for (int f = 0; f < 11; ++f) {
        clearUiPad();
        callMainTick(mhMainPtr);
        callPadMove(padPtr);
        EXPECT(getUiPadTrg() == 0U, "Test 16(a): Overlay block (+0x146CA=1) failed to suppress CG skip!");
    }
    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock) = 0U;

    // Path B (short mini-demo) + fallback mask `kPadBitStart = 0x10` when +0x1054 == 0!
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)        = 0U; // Path A off
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoMiniState)    = 2U; // Path B on
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoMiniSkipReq)   = 0U;
    *reinterpret_cast<std::uintptr_t*>(evDemoPtr + tas::addr::kOffEventDemoMiniObj)     = demoObjBPtr;
    *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadActionSkipMask)     = 0U; // Fallback 0x10
    clearUiPad();
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT((getUiPadTrg() & tas::kPadBitStart) == tas::kPadBitStart,
           "Test 16(a): Path B with fallback kPadBitStart (0x10) failed (trg=0x%X)", getUiPadTrg());

    // Advance past cooldown, then test all 4 strict non-trigger guards!
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)        = 5U;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoMiniState)    = 0U;
    *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadActionSkipMask)     = kCustomSkipMask;
    for (int f = 0; f < 10; ++f) callMainTick(mhMainPtr);

    // Guard 1: playerControllable == true -> MUST NOT pulse (zero Pause-menu risk!)
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    clearUiPad();
    callMainTick(mhMainPtr);
    callCmdUpdate(cmdCtrlPtr);
    callPadMove(padPtr);
    EXPECT(getUiPadTrg() == 0U, "Test 16(a): Fired CG skip while playerControllable==1!");
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 1U;

    // Guard 2: !inQuest (Hub) -> MUST NOT pulse!
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    clearUiPad();
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT(getUiPadTrg() == 0U, "Test 16(a): Fired CG skip in Hub (!inQuest)!");
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;

    // Guard 3: auto_skip_cg = 0 -> MUST NOT pulse! + (b) mhw_tas.ini persistence round-trip!
    EXPECT(eng.SetAutoSkipCg(false), "Test 16(b): SetAutoSkipCg(false) failed to write mhw_tas.ini");
    clearUiPad();
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT(getUiPadTrg() == 0U, "Test 16(a): Fired CG skip when auto_skip_cg == 0!");

    std::string cfgText;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\mhw_tas.ini", cfgText) &&
           cfgText.find("auto_skip_cg = 0") != std::string::npos,
           "Test 16(b): mhw_tas.ini missing auto_skip_cg = 0:\n%s", cfgText.c_str());

    eng.Shutdown();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 16(b): Re-Init failed");
    EXPECT(!eng.GetAutoSkipCg(), "Test 16(b): auto_skip_cg=0 did not persist across Init!");
    EXPECT(eng.SetAutoSkipCg(true), "Test 16(b): SetAutoSkipCg(true) failed");
    eng.Shutdown();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 16(b): Re-Init #2 failed");
    EXPECT(eng.GetAutoSkipCg(), "Test 16(b): auto_skip_cg=1 did not persist across Init!");

    // Guard 4: Active Recording mode -> MUST NOT pulse CG skip!
    EXPECT(eng.StartRecord("cg16_rec", false), "Test 16(a): StartRecord failed");
    callMainTick(mhMainPtr);
    clearUiPad();
    callPadMove(padPtr);
    EXPECT(getUiPadTrg() == 0U, "Test 16(a): Fired CG skip during active Recording!");
    EXPECT(eng.Stop(), "Test 16(a): Stop failed");
    callMainTick(mhMainPtr);
    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\cg16_rec.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\cg16_rec.fp.bin");

    // --- (c1) QoL 2: `autoverify.ini` Hub -> settle -> atomic oneshot consume -> verify 2 --ff (with CG skip!) -> exitCode=0 ---
    {
        FILE* jf = nullptr;
        EXPECT(fopen_s(&jf, "build\\test_tas_engine_tmp\\tas\\autoverify.ini", "wb") == 0 && jf != nullptr,
               "Test 16(c1): Failed to create autoverify.ini");
        std::fprintf(jf,
                     "[autoverify]\n"
                     "enabled = 1\n"
                     "oneshot = 1\n"
                     "tape = auto16\n"
                     "trials = 2\n"
                     "ff = compare\n"
                     "quest_id = 0\n"
                     "auto_exit = 1\n"
                     "auto_skip_cg = 1\n"
                     "ready_settle_ms = 120\n");
        std::fclose(jf);
    }

    // Start in Hub (`!inQuest`)
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 0U;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState) = 0U;
    g_fakeRngMode     = kMhwRngModeSelective;
    g_fakeEpochResets = 0ULL;
    g_mockBiq         = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 1U;
    g_mockBiq.status.loading         = 0U;
    g_mockBiq.status.restartStage    = 0;

    MockExitState16 exitSt{};
    EXPECT(eng.Init(&fakeHost, 1U), "Test 16(c1): Init with autoverify.ini failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 116ULL);
    eng.SetCustomProcessExitForTest(&MockExitCb16, &exitSt);
    EXPECT(eng.GetStatusSnapshot().autoVerifyArmed, "Test 16(c1): autoVerifyArmed should be true after Init");

    // First tick inside 120ms settle MUST stay Idle & armed
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle && eng.GetStatusSnapshot().autoVerifyArmed,
           "Test 16(c1): Fired prematurely before ready_settle_ms!");

    ::Sleep(140);
    callMainTick(mhMainPtr); // Settle elapsed -> consumes oneshot enabled=0 & starts Hub warm-up entry (`Restarting`)!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && !eng.GetStatusSnapshot().autoVerifyArmed,
           "Test 16(c1): Hub-origin AutoVerify did not enter Restarting warm-up after ready_settle_ms (mode=%u)!",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));

    std::string consumedIni;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\autoverify.ini", consumedIni) &&
           consumedIni.find("enabled = 0") != std::string::npos,
           "Test 16(c1): Oneshot autoverify.ini was NOT atomically rewritten to enabled=0 BEFORE run:\n%s",
           consumedIni.c_str());

    // Warm-up Hub -> Loading -> Quest 66845 Opening CG (Path A) during WaitingControl -> auto-skip -> launches Verify10!
    callMainTick(mhMainPtr); // IssueRequest (warmup req #1) -> WaitingLeave
    EXPECT(g_mockBiq.requestCount == 1U, "Test 16(c1): Expected warm-up RequestRestart #1 (got %u)", g_mockBiq.requestCount);
    g_mockBiq.status.loading = 1U;
    callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 1U;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)   = 5U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoSkipReq)  = 0U;
    clearUiPad();
    callMainTick(mhMainPtr); // Still in CG (WaitingControl, not controllable yet)
    callPadMove(padPtr);     // MUST auto-skip opening CG during warm-up WaitingControl!
    EXPECT((getUiPadTrg() & kCustomSkipMask) == kCustomSkipMask,
           "Test 16(c1): Auto-skip CG did not fire during warm-up WaitingControl!");

    // Warm-up CG skipped -> player controllable -> warm-up completes -> immediately launches 2-trial in-quest Verify10!
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoSkipReq)  = 1U;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)   = 0U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // Warm-up Frame-0 completes -> StartVerify10OnMainThread (mode=Verify10, stage=IssueRequest)
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Verify10,
           "Test 16(c1): Warm-up completion did not launch Verify10 (mode=%u)!",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));

    // Trial 1 in-quest QuickReset -> Loading -> Frame-0 (Trial 1 @ 1x)
    callMainTick(mhMainPtr); // IssueRequest (Trial 1 req #2, preInQ=1!) -> WaitingLeave
    EXPECT(g_mockBiq.requestCount == 2U, "Test 16(c1): Expected Trial 1 in-quest RequestRestart #2 (got %u)", g_mockBiq.requestCount);
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // Frame-0 Trial 1 (1x)
    EXPECT(!eng.GetStatusSnapshot().turboActive, "Test 16(c1): Trial 1 should be 1x");
    for (int f = 1; f < 4; ++f) callMainTick(mhMainPtr);
    callMainTick(mhMainPtr); // Completes Trial 1 -> issues Restart Trial 2 (req #3)!

    // Trial 2 in-quest QuickReset -> Frame-0 latches (Trial 2 @ TURBO) -> completes -> exitCode == 0!
    EXPECT(g_mockBiq.requestCount == 3U, "Test 16(c1): Expected Trial 2 in-quest RequestRestart #3 (got %u)", g_mockBiq.requestCount);
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // Frame-0 Trial 2 (TURBO)
    EXPECT(eng.GetStatusSnapshot().turboActive, "Test 16(c1): Trial 2 should be TURBO");
    for (int f = 1; f < 4; ++f) callMainTick(mhMainPtr);
    callMainTick(mhMainPtr); // Completes Trial 2 -> COMPLETE + Restore + ExitCb(0)!

    EXPECT(exitSt.count == 1U && exitSt.code == 0U &&
           eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
           !eng.GetStatusSnapshot().turboActive,
           "Test 16(c1): Expected clean exit callback with code=0 (cnt=%u code=%u mode=%u)",
           exitSt.count, exitSt.code, static_cast<unsigned>(eng.GetStatusSnapshot().mode));

    std::string repAuto;
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repAuto) &&
           repAuto.find("status = COMPLETE") != std::string::npos &&
           repAuto.find("trials_passed = 2 / 2") != std::string::npos &&
           repAuto.find("mode=1x") != std::string::npos &&
           repAuto.find("mode=TURBO") != std::string::npos,
           "Test 16(c1): verify10_report.txt content unexpected:\n%s", repAuto.c_str());

    eng.Shutdown();

    // --- (c2) QoL 2: Missing tape with `auto_exit=1` -> writes `ABORTED_LOAD_FAIL` + exits with code 1! ---
    {
        FILE* jf = nullptr;
        EXPECT(fopen_s(&jf, "build\\test_tas_engine_tmp\\tas\\autoverify.ini", "wb") == 0 && jf != nullptr,
               "Test 16(c2): Failed to create missing-tape autoverify.ini");
        std::fprintf(jf,
                     "[autoverify]\n"
                     "enabled = 1\n"
                     "oneshot = 1\n"
                     "tape = nonexistent_tape_xyz\n"
                     "trials = 2\n"
                     "ff = compare\n"
                     "auto_exit = 1\n"
                     "ready_settle_ms = 0\n");
        std::fclose(jf);
    }
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");

    MockExitState16 exitFail{};
    EXPECT(eng.Init(&fakeHost, 1U), "Test 16(c2): Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 117ULL);
    eng.SetCustomProcessExitForTest(&MockExitCb16, &exitFail);
    callMainTick(mhMainPtr); // settle=0 -> consumes enabled=0, load fails -> ABORTED_LOAD_FAIL + exitCode=1!

    std::string repAbort;
    std::string iniAfterFail;
    EXPECT(exitFail.count == 1U && exitFail.code == 1U,
           "Test 16(c2): Expected exit callback with code=1 on missing tape (cnt=%u code=%u)",
           exitFail.count, exitFail.code);
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repAbort) &&
           repAbort.find("status = ABORTED_LOAD_FAIL") != std::string::npos,
           "Test 16(c2): Missing ABORTED_LOAD_FAIL in verify10_report.txt:\n%s", repAbort.c_str());
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\autoverify.ini", iniAfterFail) &&
           iniAfterFail.find("enabled = 0") != std::string::npos,
           "Test 16(c2): autoverify.ini not disarmed on load failure!");

    eng.Shutdown();

    // --- (c3) QoL 2: Hub warm-up entry abort (BetterINQ ERR_DORMANT) -> writes `ABORTED_WARMUP_*` + exits with code 1! ---
    {
        FILE* jf = nullptr;
        EXPECT(fopen_s(&jf, "build\\test_tas_engine_tmp\\tas\\autoverify.ini", "wb") == 0 && jf != nullptr,
               "Test 16(c3): Failed to create warmup-abort autoverify.ini");
        std::fprintf(jf,
                     "[autoverify]\n"
                     "enabled = 1\n"
                     "oneshot = 1\n"
                     "tape = auto16\n"
                     "trials = 2\n"
                     "ff = compare\n"
                     "quest_id = 66845\n"
                     "auto_exit = 1\n"
                     "ready_settle_ms = 0\n");
        std::fclose(jf);
    }
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 0U;
    g_mockBiq = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 1U;
    g_mockBiq.setStage1OnReq         = false;
    g_mockBiq.cmdState               = BETTERINQ_CMD_FAILED;
    g_mockBiq.cmdResult              = BETTERINQ_ERR_DORMANT;

    MockExitState16 exitWarmupFail{};
    EXPECT(eng.Init(&fakeHost, 1U), "Test 16(c3): Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 118ULL);
    eng.SetCustomProcessExitForTest(&MockExitCb16, &exitWarmupFail);
    callMainTick(mhMainPtr); // settle=0 -> Hub warm-up Restarting -> IssueRequest
    callMainTick(mhMainPtr); // WaitingLeave sees ERR_DORMANT -> ABORTED_WARMUP_BIQ_ASYNC_FAIL + exitCode=1!

    std::string repWarmupAbort;
    EXPECT(exitWarmupFail.count == 1U && exitWarmupFail.code == 1U,
           "Test 16(c3): Expected exit callback with code=1 on warm-up abort (cnt=%u code=%u)",
           exitWarmupFail.count, exitWarmupFail.code);
    EXPECT(ReadTextFileToString("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", repWarmupAbort) &&
           repWarmupAbort.find("status = ABORTED_WARMUP_") != std::string::npos,
           "Test 16(c3): Missing ABORTED_WARMUP_* in verify10_report.txt:\n%s", repWarmupAbort.c_str());

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\mhw_tas.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\autoverify.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\auto16.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\auto16.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #137/#138 QoL 1 (sEventDemo Path A/B auto-skip CG + guards + mhw_tas.ini) & QoL 2 (autoverify.ini settle/oneshot/verify/exit 0 & 1) verified!\n");
    return true;
}

// ---- Test 17: #144/#145 Complete Physical Input Isolation (3-Leak Closure):
//               (a) Pre-F0 `Restarting(Play)` & `Verify10(WaitingControl)` wipe physical pad (`cPad[0]`, `cPad[1]`,
//                   `+0xC28`), keyboard (`+0x2C24 |= 1`), and mouse (`+0x4C..+0x58`, PL/UI, deltas, `prev=cur`),
//                   while STRICTLY preserving QoL 1 opening-CG skip pulse in `cPad[1]`!
//               (b) Active playback mirrors `pad[0]` into `sMhPad+0xC28`, zeros `sMhMouse+0x4C..+0x58`, and
//                   restores `sMhKeyboard+0x2C20 = frame.activeDevice` even on a hybrid KBM frame with live clicks!
//               (c) Pre-F0 `Restarting(Record)` does NOT block live physical inputs! ----
bool Test_InputIsolationAndPreFrame0Blocking() {
    static_assert(tas::addr::kOffSMhMouseRawBtn0 == 0x004CU &&
                  tas::addr::kOffSMhMouseRawBtn1 == 0x0050U &&
                  tas::addr::kOffSMhMouseRawBtn2 == 0x0054U &&
                  tas::addr::kOffSMhMouseRawBtn3 == 0x0058U &&
                  tas::addr::kOffSMhPadMerged == 0x0C28U,
                  "Test 17: #144/#145 offset constant mismatch!");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 17: VirtualAlloc reserve failed");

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
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 17: commit hook page %zu failed", i);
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
               "Test 17: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeEventDemo(0x1000U, 0U);
    std::vector<std::uint8_t> fakeDemoObjA(0x100U, 0U);
    std::vector<std::uint8_t> fakeSMhGui(0x16000U, 0U);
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

    const auto mhMainPtr   = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto evDemoPtr   = reinterpret_cast<std::uintptr_t>(fakeEventDemo.data());
    const auto demoObjAPtr = reinterpret_cast<std::uintptr_t>(fakeDemoObjA.data());
    const auto guiPtr      = reinterpret_cast<std::uintptr_t>(fakeSMhGui.data());
    const auto camSysPtr   = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr  = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sPlayerPtr  = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr       = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto sQuestPtr   = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto cmdCtrlPtr  = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto padPtr      = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr       = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr    = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr   = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhGuiPtr)      = guiPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainEventDemo)     = evDemoPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 1U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;

    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\iso17.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\iso17.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\mhw_tas.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\autoverify.ini");

    // Save a hybrid KBM+Pad frame tape (`iso17.mtas`): pad[0]=Y+lx=0.75, hotbar=F2 (so ShouldEnforceGamepadUiMode==false),
    // kbm full flag set with activeDevice = 0!
    {
        tas::PagedFrameBuffer buf;
        for (int i = 0; i < 3; ++i) {
            tas::TasFrame fr{};
            fr.flags        = tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1 |
                              tas::kTasFrameFlagHasKbm | tas::kTasFrameFlagHasKbmFull;
            fr.activeDevice = 0U;
            fr.pad[0].on    = tas::kPadBitY;
            fr.pad[0].trg   = (i == 0) ? tas::kPadBitY : 0U;
            fr.pad[0].lx    = 0.75f;
            fr.pad[0].lMag  = 0.75f;
            fr.kbmHotbarOn  = tas::kHotbarBitF2;
            fr.kbm.plOn[1]  = (static_cast<std::uint32_t>(tas::kHotbarBitF2) << 14U);
            buf.pushBack(fr);
        }
        tas::TasTapeMeta meta{};
        meta.questId     = 66845U;
        meta.totalFrames = 3U;
        std::vector<tas::TasTapeMarker> markers;
        std::string saveErr;
        EXPECT(tas::SaveTapeMtas("build\\test_tas_engine_tmp\\tas\\iso17.mtas", buf, meta, markers, &saveErr),
               "Test 17: SaveTapeMtas(iso17) failed: %s", saveErr.c_str());
    }

    g_fakeRngMode     = kMhwRngModeSelective;
    g_fakeEpochResets = 0ULL;
    g_mockBiq         = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 1U;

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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 17: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 118ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callPadMove   = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);
    const auto callKbMove    = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhKeyboardMove);
    const auto callMouseMove = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhMouseMove);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto polluteAllLiveInputs = [&]() {
        const std::size_t padOffs[3] = {
            tas::addr::kOffSMhPadMerged, tas::addr::kOffSMhPadGame, tas::addr::kOffSMhPadUi
        };
        for (std::size_t off : padOffs) {
            *reinterpret_cast<std::uint32_t*>(padPtr + off + tas::addr::kOffCPadOn)   = tas::kPadBitA | tas::kPadBitB;
            *reinterpret_cast<std::uint32_t*>(padPtr + off + tas::addr::kOffCPadTrig) = tas::kPadBitA;
            *reinterpret_cast<float*>(padPtr + off + tas::addr::kOffCPadLx)           = -0.9f;
            *reinterpret_cast<float*>(padPtr + off + tas::addr::kOffCPadHoldSec)      = 2.5f;
        }
        *reinterpret_cast<std::uint32_t*>(kbPtr + tas::addr::kOffKbSuppressMask)     = 0U;
        *reinterpret_cast<std::uint8_t*>(sMousePtr + tas::addr::kOffSMouseDiscardDelta) = 0U;
        *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn0) = 1U;
        *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn1) = 2U;
        *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn2) = 4U;
        *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn3) = 8U;
        *reinterpret_cast<std::int32_t*>(mousePtr + tas::addr::kOffSMhMouseDeltaX)   = 42;
        *reinterpret_cast<std::int32_t*>(mousePtr + tas::addr::kOffSMhMouseWheel)    = 3;
        *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseBtnOn)   = 0x05U;
        *reinterpret_cast<std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseUiBtnOn) = 0x03U;
        *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPos)     = 0x0000010000000200ULL;
        *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPrevPos) = 0x0000001000000020ULL;
        *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMouseUiPos)     = 0x0000010000000200ULL;
        *reinterpret_cast<std::uint64_t*>(mousePtr + tas::addr::kOffSMhMouseUiPrevPos) = 0x0000000500000005ULL;
    };

    // --- (a) Pre-F0 `Restarting(Play)` wipes ALL live pad/kb/mouse while preserving QoL 1 CG skip! ---
    EXPECT(eng.StartPlay("iso17", /*viaRestart=*/true), "Test 17(a): StartPlay -r failed");
    callMainTick(mhMainPtr); // Mode = Restarting(Play), WaitingLeave

    // Enter WaitingControl with opening CG Path A active
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 1U;
    *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadActionSkipMask) = 0x00000080U;
    *reinterpret_cast<std::uintptr_t*>(evDemoPtr + tas::addr::kOffEventDemoObj)     = demoObjAPtr;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)    = 5U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoSkipReq)   = 0U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoLocked)    = 0U;

    polluteAllLiveInputs();
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    callMouseMove(mousePtr);

    // Physical cPad[0] & cPadMerged MUST be 0; cPad[1] MUST have ONLY QoL 1 skip bit 0x80 (NOT live A|B)!
    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadMerged + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const float*>(padPtr + tas::addr::kOffSMhPadMerged + tas::addr::kOffCPadLx) == 0.0f &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn) == 0x80U &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadTrig) == 0x80U,
           "Test 17(a): Pre-F0 pad wipe or QoL 1 CG-skip ordering failed (merged=0x%X game=0x%X ui=0x%X/%X)!",
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadMerged + tas::addr::kOffCPadOn),
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn),
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn),
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadTrig));
    EXPECT((*reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbSuppressMask) & 1U) == 1U,
           "Test 17(a): Pre-F0 keyboard suppress (+0x2C24 |= 1) did not engage!");
    EXPECT(*reinterpret_cast<const std::uint8_t*>(sMousePtr + tas::addr::kOffSMouseDiscardDelta) == 1U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn0) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn3) == 0U &&
           *reinterpret_cast<const std::int32_t*>(mousePtr + tas::addr::kOffSMhMouseDeltaX) == 0 &&
           *reinterpret_cast<const std::int32_t*>(mousePtr + tas::addr::kOffSMhMouseWheel) == 0 &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseBtnOn) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseUiBtnOn) == 0U &&
           *reinterpret_cast<const std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPrevPos) ==
               *reinterpret_cast<const std::uint64_t*>(mousePtr + tas::addr::kOffSMhMousePlPos),
           "Test 17(a): Pre-F0 mouse block failed to clear raw/PL/UI/deltas or equalize prev=cur!");

    // --- (b) Active Playing (hybrid KBM frame): mirror pad[0] -> +0xC28, zero raw mouse, restore activeDevice=0! ---
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)   = 0U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // Latches Frame-0 -> Playing F0!

    polluteAllLiveInputs();
    callPadMove(padPtr);
    callKbMove(kbPtr);
    // Simulate sMhMouse::move (0x140489892) setting sMhKeyboard+0x2C20 = 1 right before our Hook #6 post-orig runs!
    *reinterpret_cast<std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag) = 1U;
    callMouseMove(mousePtr);

    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadMerged + tas::addr::kOffCPadOn) == tas::kPadBitY &&
           *reinterpret_cast<const float*>(padPtr + tas::addr::kOffSMhPadMerged + tas::addr::kOffCPadLx) == 0.75f &&
           *reinterpret_cast<const float*>(padPtr + tas::addr::kOffSMhPadMerged + tas::addr::kOffCPadHoldSec + 12U * 4U) > 0.0f,
           "Test 17(b): Active playback did not mirror pad[0] into sMhPad+0xC28!");
    EXPECT(*reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn0) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn1) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn2) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn3) == 0U &&
           *reinterpret_cast<const std::uint8_t*>(kbPtr + tas::addr::kOffKbActiveDeviceFlag) == 0U,
           "Test 17(b): Hook #6 did not zero raw mouse +0x4C..+0x58 or restore sMhKeyboard+0x2C20=0 on hybrid frame!");

    EXPECT(eng.Stop(), "Test 17(b): Stop failed");
    callMainTick(mhMainPtr);

    // --- (c) Pre-F0 `Restarting(Record)` MUST ALSO block live physical inputs (prevents pre-F0 movement F0 desync),
    //         while preserving QoL 1 CG skip and immediately unlocking + capturing live inputs at Frame-0! ---
    EXPECT(eng.StartRecord("rec17", /*viaRestart=*/true), "Test 17(c): StartRecord -r failed");
    callMainTick(mhMainPtr); // Mode = Restarting(Record), WaitingLeave

    // Enter WaitingControl with opening CG Path A active
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 1U;
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)   = 5U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoSkipReq)  = 0U;
    *reinterpret_cast<std::uint8_t*>(evDemoPtr + tas::addr::kOffEventDemoLocked)   = 0U;

    polluteAllLiveInputs();
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    callKbMove(kbPtr);
    callMouseMove(mousePtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadMerged + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const float*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadLx) == 0.0f &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadUi + tas::addr::kOffCPadOn) == 0x80U &&
           (*reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbSuppressMask) & 1U) == 1U &&
           *reinterpret_cast<const std::uint8_t*>(sMousePtr + tas::addr::kOffSMouseDiscardDelta) == 1U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn0) == 0U,
           "Test 17(c): Pre-F0 Restarting(Record) MUST block live physical pad/kb/mouse while preserving CG skip!");

    // Latch Frame-0 -> Recording: ClearPreRestartInputBlockSEH clears suppress/discard flags & F0 captures live inputs!
    *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)   = 0U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // Latches Frame-0 -> Recording!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording &&
           (*reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbSuppressMask) & 1U) == 0U &&
           *reinterpret_cast<const std::uint8_t*>(sMousePtr + tas::addr::kOffSMouseDiscardDelta) == 0U,
           "Test 17(c): Frame-0 Record latch did not clear pre-restart kb suppress / mouse discard flags!");

    polluteAllLiveInputs();
    callPadMove(padPtr);
    callKbMove(kbPtr);
    callMouseMove(mousePtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn) == (tas::kPadBitA | tas::kPadBitB) &&
           (*reinterpret_cast<const std::uint32_t*>(kbPtr + tas::addr::kOffKbSuppressMask) & 1U) == 0U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseRawBtn0) == 1U &&
           *reinterpret_cast<const std::uint32_t*>(mousePtr + tas::addr::kOffSMhMouseBtnOn) == 0x05U,
           "Test 17(c): Active Recording @ F0 MUST NOT block live physical inputs!");

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\iso17.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\iso17.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rec17.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rec17.fp.bin");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #144/#145 3-leak input isolation (pre-F0 Play/Record/Verify block before CG skip, F0 Record unlock, sMhMouse+0x4C..+0x58/activeDevice, sMhPad+0xC28 mirror) verified!\n");
    return true;
}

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
        EXPECT(longOut.size() == 64U, "Test 18(3): length>64 expected 64, got %zu", longOut.size());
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
        { 1U, { 0xC3 } }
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

// ---- Test 19: #173/#176 Synchronous Native Loading Gate (Bug A) & Cold Hub Parity Resets (Bug B):
//               (a) Cold Hub `IssueRequest` immediately locks single-thread (`mThreadNum 5->1`) BEFORE departure
//               (b) Native `uGUINowLoading+0x1D04` drives departure & latches Frame-0 synchronously even when
//                   Better-IN-Q's async `biSt.loading` lags at `1`!
//               (c) Frame-0 resets `uPlayer+0x13CC0` (`emoteId = 0xFFFFFFFF`) and `uMhCamera` 50-float dt ring
//                   (`+0x12A8..+0x136F = 1/60.0f`, `+0x1370 = 0`, `+0x1376 = 0`)
//               (d) Negative guard: when native `dispState != 0` and async `biSt.loading == 0`, F0 MUST NOT latch! ----
bool Test_SyncNativeLoadingAndColdHubParity() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 19: VirtualAlloc reserve failed");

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
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 19: commit hook page %zu failed", i);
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
               "Test 19: commit singleton page 0x%X failed", pg);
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
    std::vector<std::uint8_t> fakeGui(0x16000U, 0U);
    std::vector<std::uintptr_t> fakeGuiArr(8U, 0U);
    std::vector<std::uint8_t> fakeLoadGui(0x2000U, 0U);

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
    const auto guiPtr     = reinterpret_cast<std::uintptr_t>(fakeGui.data());
    const auto guiArrPtr  = reinterpret_cast<std::uintptr_t>(fakeGuiArr.data());
    const auto loadGuiPtr = reinterpret_cast<std::uintptr_t>(fakeLoadGui.data());

    fakeGuiArr[4] = loadGuiPtr;
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiListCount) = 8U;
    *reinterpret_cast<std::uintptr_t*>(guiPtr + tas::addr::kOffMhGuiListArray) = guiArrPtr;
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 0U;

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = renderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhGuiPtr)      = guiPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 5U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 5U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;

    // Start in Cold Seliana Hub (`inQuest == 0`) with dirty emoteId & non-60Hz camera dt ring!
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 0U;
    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffPlEmoteId) = 0x32U;
    for (std::uint32_t i = 0U; i < tas::addr::kCamDtRingCount; ++i) {
        reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamDtRing)[i] = 0.042f + static_cast<float>(i) * 0.001f;
    }
    *reinterpret_cast<std::uint32_t*>(camUnitPtr + tas::addr::kOffCamDtRingIdx)  = 37U;
    *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffCamDtSpikeFlag) = 1U;
    // Dirty horizontal shoulder-lead IIR state (#180/#183)
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamShoulderOffset) = -12.345f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamShoulderTimer)  = 1.75f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamShoulderWeight) = 0.875f;

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    {
        tas::PagedFrameBuffer buf;
        for (int i = 0; i < 3; ++i) {
            tas::TasFrame tf{};
            tf.flags = tas::kTasFrameFlagHasPad0;
            tf.pad[0].on = tas::kPadBitY;
            EXPECT(buf.pushBack(tf), "Test 19: seed tape pushBack failed");
        }
        tas::TasTapeMeta meta{};
        meta.questId = 66845U;
        std::vector<tas::TasTapeMarker> markers;
        std::string saveErr;
        EXPECT(tas::SaveTapeMtas("build\\test_tas_engine_tmp\\tas\\sync19.mtas", buf, meta, markers, &saveErr),
               "Test 19: SaveTapeMtas(sync19) failed: %s", saveErr.c_str());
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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 19: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 190ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    // --- (a) Cold Hub IssueRequest MUST engage single-thread (`5 -> 1`) immediately BEFORE departure! ---
    EXPECT(eng.StartPlay("sync19", /*viaRestart=*/true), "Test 19(a): StartPlay -r failed");
    callMainTick(mhMainPtr); // Runs IssueRequest -> RequestRestart
    EXPECT(g_mockBiq.requestCount == 1U &&
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum) == 1U &&
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) == 1U,
           "Test 19(a): Cold Hub IssueRequest did not lock single-thread (+0xCC=%u +0xD0=%u)",
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum),
           *reinterpret_cast<const std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum));

    // --- (b) Native uGUINowLoading+0x1D04 drives WaitingLeave & WaitingControl even if biSt.loading lags! ---
    // Native loading turns ON (`dispState = 2`), while async Better-IN-Q `biSt.loading` still reads 0!
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 2U;
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    callMainTick(mhMainPtr); // WaitingLeave sees nativeLoading=true -> WaitingControl (sawLoadingAfterLeave_=true)

    // Enter Quest 66845 (`inQuest=1`, `cmdAllowed=1`), keep native loading ON (`dispState = 3` fade-out)
    // while async `biSt.loading = 0` -> MUST NOT prematurely latch Frame-0!
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 3U;
    g_mockBiq.status.loading = 0U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 19(d): Prematurely latched Frame-0 while native uGUINowLoading dispState==3!");

    // Now native loading clears to 0 on exact sim tick, while async `biSt.loading` LAGS STALE at 1!
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 0U;
    g_mockBiq.status.loading = 1U; // Stale 16ms BetterINQ snapshot!
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // MUST latch Frame-0 synchronously on this exact tick!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing &&
           eng.GetStatusSnapshot().curFrame == 1U,
           "Test 19(b): Failed to latch Frame-0 synchronously on native dispState==0 when biSt.loading lagged at 1 (mode=%u curF=%u)!",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), eng.GetStatusSnapshot().curFrame);

    // --- (c) Verify Frame-0 Bug B(b) emoteId reset & Bug B(c) 50-float camera dt ring reset ---
    EXPECT(*reinterpret_cast<const std::uint32_t*>(plPtr + tas::addr::kOffPlEmoteId) == 0xFFFFFFFFU,
           "Test 19(c): Frame-0 did not reset uPlayer+0x13CC0 emoteId to 0xFFFFFFFF (got 0x%X)",
           *reinterpret_cast<const std::uint32_t*>(plPtr + tas::addr::kOffPlEmoteId));
    EXPECT(*reinterpret_cast<const std::uint32_t*>(camUnitPtr + tas::addr::kOffCamDtRingIdx) == 0U &&
           *reinterpret_cast<const std::uint8_t*>(camUnitPtr + tas::addr::kOffCamDtSpikeFlag) == 0U,
           "Test 19(c): Frame-0 did not reset uMhCamera dt ring idx/spikeFlag!");
    const float kExpDt = 1.0f / 60.0f;
    std::uint32_t expDtBits = 0U;
    std::memcpy(&expDtBits, &kExpDt, 4U);
    for (std::uint32_t i = 0U; i < tas::addr::kCamDtRingCount; ++i) {
        std::uint32_t gotBits = 0U;
        std::memcpy(&gotBits, fakeCamUnit.data() + tas::addr::kOffCamDtRing + i * 4U, 4U);
        EXPECT(gotBits == expDtBits,
               "Test 19(c): uMhCamera dt ring[%u] mismatch (got 0x%08X exp 0x%08X)", i, gotBits, expDtBits);
    }
    // Verify Frame-0 horizontal shoulder-lead IIR reset (+0xF74=0.0f, +0xF90=0.0f, +0xF94=0.5f = 0x3F000000)
    {
        std::uint32_t offBits = 0U, tmrBits = 0U, wgtBits = 0U;
        std::memcpy(&offBits, fakeCamUnit.data() + tas::addr::kOffCamShoulderOffset, 4U);
        std::memcpy(&tmrBits, fakeCamUnit.data() + tas::addr::kOffCamShoulderTimer,  4U);
        std::memcpy(&wgtBits, fakeCamUnit.data() + tas::addr::kOffCamShoulderWeight, 4U);
        EXPECT(offBits == 0x00000000U && tmrBits == 0x00000000U && wgtBits == 0x3F000000U,
               "Test 19(c): uMhCamera shoulder IIR not reset to (0.0f, 0.0f, 0.5f): got (0x%08X, 0x%08X, 0x%08X)",
               offBits, tmrBits, wgtBits);
    }

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\sync19.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\sync19.fp.bin");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #173/#176 synchronous native uGUINowLoading gate (beats stale biSt.loading) + cold Hub single-thread / emoteId / 50F cam dt ring resets verified!\n");
    return true;
}

// ---- Test 20: #199/#200 MIRA `~` Console / Steam Overlay / Alt-Tab `0xFFFFFFFF` Pad Lockout Fix
//               & 1-Shot Native Chat (`sMhGUI+0x146CA`) Warning:
//               (a) Open overlay during WaitingControl + active Playing/Verify10 clears `0xFFFFFFFF`
//                   immediately post-orig while preserving single-bit game locks (`0x00000002U`) and
//                   latching Frame-0 synchronously without stall
//               (b) Paused & Slow-Mo idle ticks (`inActiveSimTick_ == false`) STILL clear `0xFFFFFFFF`
//                   so next active tick's Stage A (`+0xE78/+0xE88`) stays 0 (zero KBM/UI drop)
//               (c) Idle & Recording MUST NOT clear `0xFFFFFFFF` (console still mutes live input while typing)
//               (d) Native chat (`sMhGUI+0x146CA=1`) emits 1-shot warning during WaitingControl/Playing/Verify10 ----
struct MockPadMoveState20 {
    bool          overlayOpen  = false;
    std::uint32_t nextBitLockA = 0U;
    std::uint32_t nextBitLockB = 0U;
    std::uint32_t callCount    = 0U;
};
MockPadMoveState20 g_mockPad20{};
std::uint32_t      g_warn20ChatCount = 0U;
std::uint32_t      g_warn20LogCount  = 0U;

void __fastcall FakePadMoveBody20(std::uintptr_t sMhPad) {
    ++g_mockPad20.callCount;
    auto* pLockA = reinterpret_cast<std::uint32_t*>(sMhPad + tas::addr::kOffSMhPadLockMaskA);
    auto* pLockB = reinterpret_cast<std::uint32_t*>(sMhPad + tas::addr::kOffSMhPadLockMaskB);
    auto* pGameA = reinterpret_cast<std::uint32_t*>(sMhPad + tas::addr::kOffSMhPadGameLockA);
    auto* pGameB = reinterpret_cast<std::uint32_t*>(sMhPad + tas::addr::kOffSMhPadGameLockB);

    // Stage A (`0x141B16994..0x141B16A27`): latch previous tick's LockMaskA/B bits 0..1 -> GameLockA/B, clear LockMaskA/B
    *pGameA = (*pLockA) & 0x3U;
    *pGameB = (*pLockB) & 0x3U;
    *pLockA = 0U;
    *pLockB = 0U;

    // Stage B (`0x141B16B15..0x141B16B5A`): when sAppExt::isOverlayActive()==1, write 0xFFFFFFFF to LockMaskA/B
    if (g_mockPad20.overlayOpen) {
        *pLockA = 0xFFFFFFFFU;
        *pLockB = 0xFFFFFFFFU;
    } else if (g_mockPad20.nextBitLockA != 0U || g_mockPad20.nextBitLockB != 0U) {
        *pLockA = g_mockPad20.nextBitLockA;
        *pLockB = g_mockPad20.nextBitLockB;
    }
}

void __fastcall Fake_ChatPrintAsync20(const char* msg) {
    if (msg && std::strstr(msg, "sMhGUI+0x146CA=1") != nullptr) {
        ++g_warn20ChatCount;
    }
}

void __cdecl Fake_Log20(MhwRngPluginId, const char* fmt, ...) {
    if (!fmt) return;
    char buf[512]{};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (std::strstr(buf, "sMhGUI+0x146CA=1") != nullptr) {
        ++g_warn20LogCount;
    }
}

bool Test_OverlayConsoleOpenDuringVerifyAndPause() {
    g_mockPad20       = MockPadMoveState20{};
    g_warn20ChatCount = 0U;
    g_warn20LogCount  = 0U;

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 20: VirtualAlloc reserve failed");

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
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 20: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == 0U || i == tas::addr::kHookPadMove) {
            auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
            tail[0] = 0xFFU; tail[1] = 0x25U;
            std::memset(tail + 2U, 0, 4U);
            const std::uint64_t bodyAddr = (i == 0U)
                ? reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15)
                : reinterpret_cast<std::uintptr_t>(&FakePadMoveBody20);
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
               "Test 20: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t>   fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t>   fakeRender(0x20000U, 0U);
    std::vector<std::uint8_t>   fakeCamSys(0x1000U, 0U);
    std::vector<std::uint8_t>   fakeCamUnit(0x2000U, 0U);
    std::vector<std::uint8_t>   fakeSPlayer(0xB000U, 0U);
    std::vector<std::uint8_t>   fakePlayer(0x14000U, 0U);
    std::vector<std::uint8_t>   fakeSQuest(0x2B000U, 0U);
    std::vector<std::uint8_t>   fakeCmdCtrl(0x1000U, 0U);
    std::vector<std::uint8_t>   fakePad(0x2000U, 0U);
    std::vector<std::uint8_t>   fakeKb(0x4000U, 0U);
    std::vector<std::uint8_t>   fakeMouse(0x2000U, 0U);
    std::vector<std::uint8_t>   fakeSMouse(0x200U, 0U);
    std::vector<std::uint8_t>   fakeGui(0x16000U, 0U);
    std::vector<std::uintptr_t> fakeGuiArr(8U, 0U);
    std::vector<std::uint8_t>   fakeLoadGui(0x2000U, 0U);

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
    const auto guiPtr     = reinterpret_cast<std::uintptr_t>(fakeGui.data());
    const auto guiArrPtr  = reinterpret_cast<std::uintptr_t>(fakeGuiArr.data());
    const auto loadGuiPtr = reinterpret_cast<std::uintptr_t>(fakeLoadGui.data());

    fakeGuiArr[4] = loadGuiPtr;
    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiListCount)   = 8U;
    *reinterpret_cast<std::uintptr_t*>(guiPtr + tas::addr::kOffMhGuiListArray)  = guiArrPtr;
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 0U;
    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock) = 0U;

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = renderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhGuiPtr)      = guiPtr;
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
        for (int i = 0; i < 6; ++i) {
            tas::TasFrame tf{};
            tf.flags     = static_cast<std::uint8_t>(tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1);
            tf.pad[0].on = tas::kPadBitY;
            EXPECT(buf.pushBack(tf), "Test 20: seed tape pushBack failed");
        }
        tas::TasTapeMeta meta{};
        meta.questId = 66845U;
        std::vector<tas::TasTapeMarker> markers;
        std::string saveErr;
        EXPECT(tas::SaveTapeMtas("build\\test_tas_engine_tmp\\tas\\ovl20.mtas", buf, meta, markers, &saveErr),
               "Test 20: SaveTapeMtas(ovl20) failed: %s", saveErr.c_str());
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
    fakeHost.Log              = &Fake_Log20;
    fakeHost.ChatPrint        = &Fake_ChatPrint;
    fakeHost.ChatPrintf       = &Fake_ChatPrintf;
    fakeHost.ChatPrintAsync   = &Fake_ChatPrintAsync20;
    fakeHost.ChatPrintfAsync  = &Fake_ChatPrintfAsync;
    fakeHost.SetEngineMode    = &Fake_SetEngineMode;
    fakeHost.GetEngineMode    = &Fake_GetEngineMode;
    fakeHost.ResetEpoch       = &Fake_ResetEpoch;
    fakeHost.GetMasterSeed    = &Fake_GetMasterSeed;
    fakeHost.ExecuteCommand   = &Fake_ExecuteCommand;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&fakeHost, 1U), "Test 20: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 200ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callPadMove   = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto readLockA = [&]() { return *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadLockMaskA); };
    auto readLockB = [&]() { return *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadLockMaskB); };
    auto readGameA = [&]() { return *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGameLockA); };
    auto readGameB = [&]() { return *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGameLockB); };

    // --- (c1) Idle with MIRA `~` console OPEN: `0xFFFFFFFF` MUST NOT be cleared! ---
    g_mockPad20.overlayOpen = true;
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT(readLockA() == 0xFFFFFFFFU && readLockB() == 0xFFFFFFFFU,
           "Test 20(c1): Idle unexpectedly cleared overlay 0xFFFFFFFF lock (A=0x%X B=0x%X)!",
           readLockA(), readLockB());
    // Also verify native chat open in Idle does NOT emit warning
    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock) = 1U;
    callMainTick(mhMainPtr);
    EXPECT(g_warn20ChatCount == 0U && g_warn20LogCount == 0U,
           "Test 20(d): Native chat warning fired spuriously in Idle!");
    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock) = 0U;

    // --- (a) Verify10 (WaitingLeave -> WaitingControl -> active Verify10) with `~` console OPEN ---
    EXPECT(eng.StartVerify10("ovl20", 66845U, 2U, tas::VerifyFfMode::Off),
           "Test 20(a): StartVerify10 failed");
    callMainTick(mhMainPtr); // IssueRequest -> WaitingLeave
    callPadMove(padPtr);     // Stage A latches Idle's 0xFFFFFFFF -> +0xE78=3, Stage B writes 0xFFFFFFFF, hook clears -> 0!
    EXPECT(readLockA() == 0U && readLockB() == 0U,
           "Test 20(a): Verify10 WaitingLeave did not clear overlay 0xFFFFFFFF (A=0x%X B=0x%X)!",
           readLockA(), readLockB());

    // Enter loading -> WaitingControl (Stage A now latches our cleared 0 -> +0xE78=0!)
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    g_mockBiq.status.restartStage = 0;
    callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl
    callPadMove(padPtr);
    EXPECT(readGameA() == 0U && readGameB() == 0U && readLockA() == 0U && readLockB() == 0U,
           "Test 20(a): WaitingControl leaked overlay lock into GameLock (G=0x%X/0x%X L=0x%X/0x%X)!",
           readGameA(), readGameB(), readLockA(), readLockB());

    // Single-bit game/cutscene lock (`0x00000002U` & `0x00000001U`) MUST be strictly preserved!
    g_mockPad20.overlayOpen  = false;
    g_mockPad20.nextBitLockA = 0x00000002U;
    g_mockPad20.nextBitLockB = 0x00000001U;
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT(readLockA() == 0x00000002U && readLockB() == 0x00000001U,
           "Test 20(a): WaitingControl clobbered legitimate single-bit game lock (A=0x%X B=0x%X)!",
           readLockA(), readLockB());

    // Re-open MIRA `~` console (`overlayOpen=true`) as quest finishes loading -> Frame-0 MUST latch cleanly!
    g_mockPad20.overlayOpen  = true;
    g_mockPad20.nextBitLockA = 0U;
    g_mockPad20.nextBitLockB = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 0U;
    callPadMove(padPtr); // Stage A latches prior single-bit 2 -> +0xE78=2 (bit 0 == 0!), Stage B writes 0xFFFFFFFF -> hook clears to 0
    EXPECT(readLockA() == 0U && readLockB() == 0U,
           "Test 20(a): Pre-F0 WaitingControl did not clear overlay 0xFFFFFFFF!");
    callPadMove(padPtr); // Stage A latches 0 -> +0xE78=0, Stage B writes 0xFFFFFFFF -> hook clears to 0
    EXPECT(readGameA() == 0U && readGameB() == 0U && readLockA() == 0U && readLockB() == 0U,
           "Test 20(a): Overlay lock leaked into GameLock right before Frame-0!");

    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // MUST latch Frame-0 synchronously even with overlay OPEN!
    {
        const auto st = eng.GetStatusSnapshot();
        EXPECT(st.mode == tas::EngineMode::Verify10 && st.curFrame == 1U,
               "Test 20(a): Frame-0 stalled while MIRA console overlay was open (mode=%u curF=%u)!",
               static_cast<unsigned>(st.mode), st.curFrame);
    }
    // Active Verify10 tick with overlay OPEN: clears 0xFFFFFFFF AND preserves injected pad button
    callPadMove(padPtr);
    EXPECT(readLockA() == 0U && readLockB() == 0U &&
           *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn) == tas::kPadBitY,
           "Test 20(a): Active Verify10 failed to clear overlay lock or inject pad button!");

    // Stop Verify10 -> test Restarting(Play) (`ShouldBlockLiveInputDuringRestart`) + native chat 1-shot warning
    EXPECT(eng.Stop(), "Test 20(a): Stop Verify10 failed");
    callMainTick(mhMainPtr);

    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock) = 1U; // Native chat OPEN
    EXPECT(eng.StartPlay("ovl20", /*viaRestart=*/true), "Test 20(a): StartPlay -r failed");
    callMainTick(mhMainPtr); // IssueRequest -> WaitingLeave
    callPadMove(padPtr);
    EXPECT(readLockA() == 0U && readLockB() == 0U,
           "Test 20(a): Restarting(Play) WaitingLeave did not clear overlay 0xFFFFFFFF!");
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    g_mockBiq.status.restartStage = 0;
    callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl
    callPadMove(padPtr);
    // Run 3 WaitingControl ticks with native chat open -> warning MUST fire strictly ONCE!
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    EXPECT(g_warn20ChatCount == 1U && g_warn20LogCount == 1U,
           "Test 20(d): Expected 1-shot native chat warning in WaitingControl, got chat=%u log=%u!",
           g_warn20ChatCount, g_warn20LogCount);

    // Finish load & latch Frame-0 -> Playing with overlay OPEN + native chat still OPEN (no duplicate spam!)
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = 0U;
    callPadMove(padPtr);
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // F0 latches -> Playing (curFrame=1)
    callPadMove(padPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing &&
           eng.GetStatusSnapshot().curFrame == 1U &&
           readGameA() == 0U && readLockA() == 0U && readLockB() == 0U,
           "Test 20(a): Restarting(Play) failed F0 latch or leaked overlay lock!");
    EXPECT(g_warn20ChatCount == 1U && g_warn20LogCount == 1U,
           "Test 20(d): Native chat warning spammed across WaitingControl->Playing (chat=%u log=%u)!",
           g_warn20ChatCount, g_warn20LogCount);

    // --- (b) Paused & Slow-Mo idle ticks (`inActiveSimTick_ == false`) MUST STILL clear `0xFFFFFFFF`! ---
    EXPECT(eng.Pause(), "Test 20(b): Pause failed");
    callMainTick(mhMainPtr); // Transitions to Paused (sMain+0x8E=1, +0x88=0 -> +0x8F=1 -> inActiveSimTick_=false!)
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused &&
           *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPausedIdleFrame) == 1U,
           "Test 20(b): Engine did not enter paused idle tick!");
    callPadMove(padPtr); // Idle tick with overlayOpen=true -> MUST STILL clear 0xFFFFFFFF!
    EXPECT(readLockA() == 0U && readLockB() == 0U,
           "Test 20(b): Paused idle tick leaked overlay 0xFFFFFFFF (A=0x%X B=0x%X)!",
           readLockA(), readLockB());

    // Step 1 frame from Paused -> Stage A on this active tick MUST see GameLock == 0 (no KBM/UI drop)!
    EXPECT(eng.StepFrames(1U), "Test 20(b): StepFrames(1) failed");
    callMainTick(mhMainPtr); // Active stepped tick (+0x8F=0)
    callPadMove(padPtr);
    EXPECT(readGameA() == 0U && readGameB() == 0U && readLockA() == 0U && readLockB() == 0U,
           "Test 20(b): Stepped tick after Paused idle tick saw leaked GameLock (G=0x%X/0x%X L=0x%X/0x%X)!",
           readGameA(), readGameB(), readLockA(), readLockB());

    // Slow-Mo (1/2) idle tick in Playing mode (`inActiveSimTick_ == false`) MUST ALSO clear `0xFFFFFFFF`!
    EXPECT(eng.Resume(), "Test 20(b): Resume failed");
    EXPECT(eng.SetSlowMo(2U), "Test 20(b): SetSlowMo(2) failed");
    callMainTick(mhMainPtr); // slowCadenceTick_=1 -> step=0 -> +0x8F=1 (idle tick in Playing mode!)
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing &&
           *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPausedIdleFrame) == 1U,
           "Test 20(b): Slow-Mo(2) did not produce idle tick in Playing mode!");
    callPadMove(padPtr);
    EXPECT(readLockA() == 0U && readLockB() == 0U,
           "Test 20(b): Slow-Mo idle tick leaked overlay 0xFFFFFFFF (A=0x%X B=0x%X)!",
           readLockA(), readLockB());
    callMainTick(mhMainPtr); // slowCadenceTick_=2 -> step=1 -> +0x8F=0 (active tick!)
    callPadMove(padPtr);
    EXPECT(readGameA() == 0U && readGameB() == 0U && readLockA() == 0U && readLockB() == 0U,
           "Test 20(b): Slow-Mo active tick saw leaked GameLock (G=0x%X/0x%X L=0x%X/0x%X)!",
           readGameA(), readGameB(), readLockA(), readLockB());

    // --- (d2) Fresh non-restart StartPlay resets 1-shot native chat warning and emits ONCE ---
    EXPECT(eng.Stop(), "Test 20(d2): Stop failed");
    callMainTick(mhMainPtr);
    EXPECT(eng.StartPlay("ovl20", /*viaRestart=*/false), "Test 20(d2): StartPlay failed");
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    callMainTick(mhMainPtr);
    EXPECT(g_warn20ChatCount == 2U && g_warn20LogCount == 2U,
           "Test 20(d2): Expected fresh 1-shot native chat warning on new StartPlay (chat=%u log=%u)!",
           g_warn20ChatCount, g_warn20LogCount);

    // --- (c2) Recording & Restarting(Record) MUST NOT clear `0xFFFFFFFF`, while Restarting(Pause) MUST clear it (#207) ---
    *reinterpret_cast<std::uint8_t*>(guiPtr + tas::addr::kOffMhGuiOverlayBlock) = 0U;
    EXPECT(eng.Stop(), "Test 20(c2): Stop failed");
    callMainTick(mhMainPtr);
    EXPECT(eng.StartRecord("rec20", false), "Test 20(c2): StartRecord failed");
    callMainTick(mhMainPtr); // Enters Recording (active sim tick)
    callPadMove(padPtr);
    EXPECT(readLockA() == 0xFFFFFFFFU && readLockB() == 0xFFFFFFFFU,
           "Test 20(c2): Recording unexpectedly cleared overlay 0xFFFFFFFF lock (A=0x%X B=0x%X)!",
           readLockA(), readLockB());

    // Restarting(Record) leaves overlay lockout intact so typing in `~` console stays muted
    EXPECT(eng.StartRecord("rec20r", /*viaRestart=*/true), "Test 20(c2): StartRecord -r failed");
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT(readLockA() == 0xFFFFFFFFU && readLockB() == 0xFFFFFFFFU,
           "Test 20(c2): Restarting(Record) unexpectedly cleared overlay 0xFFFFFFFF lock (A=0x%X B=0x%X)!",
           readLockA(), readLockB());

    // Restarting(Pause) (`$rng tas restart`) MUST clear `0xFFFFFFFF` so Frame-0 auto-pause never stalls (#207)!
    EXPECT(eng.Stop(), "Test 20(c2): Stop before Restart(Pause) failed");
    callMainTick(mhMainPtr);
    EXPECT(eng.RequestRestart(66845U, tas::PostRestartAction::Pause),
           "Test 20(c2): RequestRestart(Pause) failed");
    callMainTick(mhMainPtr);
    callPadMove(padPtr);
    EXPECT(readLockA() == 0U && readLockB() == 0U,
           "Test 20(c2): Restarting(Pause) did not clear overlay 0xFFFFFFFF lock (A=0x%X B=0x%X)!",
           readLockA(), readLockB());

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ovl20.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ovl20.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rec20.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rec20.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rec20r.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\rec20r.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #199/#200/#207 overlay `0xFFFFFFFF` lockout cleared in WaitingControl/Playing/Verify10/Paused/SlowMo/Restart(Pause) (single-bit & Idle/Record preserved) + 1-shot native chat warning verified!\n");
    return true;
}

// ---- Test 21: #203/#205 Quest Timer SEH Capture (Timed 30m=108000F & Unlimited),
//               `stateHash32` 1-Tick & `mTickAccum` Sensitivity, Field Diff & Summary Formatting ----
bool Test_QuestTimerTelemetryHashAndDiff() {
    static_assert(tas::addr::kRvaSQuestPtr == 0x0500ED30U &&
                  tas::addr::kOffQuestTimeLimitMin == 0x0078U &&
                  tas::addr::kOffQuestIsUnlimited == 0xAE3BU &&
                  tas::addr::kOffQuestRemainTicks == 0x13180U &&
                  tas::addr::kOffQuestUnlimitedTicks == 0x13184U &&
                  tas::addr::kOffQuestTickAccum == 0x13188U &&
                  tas::addr::kOffQuestTotalLimitTicks == 0x13190U &&
                  tas::addr::kOffQuestTimerStopFlag == 0x131B0U,
                  "Test 21: #203 sQuest offset constant mismatch!");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 21: VirtualAlloc reserve failed");

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeImageSize;

    const std::uint32_t singletonPages[] = {
        0x0500C000U, 0x0500E000U, 0x051C4000U
    };
    for (std::uint32_t pg : singletonPages) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 21: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeSQuest(0x20000U, 0U);
    const auto sQuestPtr = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr) = sQuestPtr;

    // --- (a) Hub / non-quest state (`qState=0` or `qCat=0`) leaves `hasQuestTimer == 0` ---
    tas::TasTelemetrySnapshot snapHub{};
    (void)tas::CollectTelemetrySEH(exeBase, exeEnd, 0U, 0U, 0U, snapHub);
    EXPECT(snapHub.hasQuestTimer == 0U, "Test 21(a): Hub state unexpectedly reported hasQuestTimer=1");
    char sumBuf[512]{};
    tas::FormatSnapshotSummaryLine(snapHub, sumBuf, sizeof(sumBuf));
    EXPECT(std::strstr(sumBuf, "qTime=") == nullptr,
           "Test 21(a): Hub summary unexpectedly printed qTime=: %s", sumBuf);

    // --- (b) Timed Fatalis Q66845 (30 min = 108,000 ticks @ 60Hz, elapsed = 6025 ticks = 01:40.41) ---
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)           = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestId)              = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestCategory)        = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestTimeLimitMin)    = 30U;
    *reinterpret_cast<std::uint8_t*>(sQuestPtr + tas::addr::kOffQuestIsUnlimited)      = 0U;
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestTotalLimitTicks)  = 108000;
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestRemainTicks)      = 108000 - 6025;
    *reinterpret_cast<float*>(sQuestPtr + tas::addr::kOffQuestTickAccum)               = 0.0f;
    *reinterpret_cast<std::uint8_t*>(sQuestPtr + tas::addr::kOffQuestTimerStopFlag)    = 0U;

    tas::TasTelemetrySnapshot snapTimed{};
    EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 6025U, 0U, 0U, snapTimed),
           "Test 21(b): CollectTelemetrySEH returned false with active timed quest");
    EXPECT(snapTimed.hasQuestTimer == 1U &&
           snapTimed.questIsUnlimited == 0U &&
           snapTimed.questTimerStopped == 0U &&
           snapTimed.questTotalTicks == 108000 &&
           snapTimed.questRemainTicks == 101975 &&
           snapTimed.questElapsedTicks == 6025 &&
           snapTimed.questTickAccum == 0.0f &&
           std::fabs(snapTimed.questElapsedSec - (6025.0 / 60.0)) < 1e-6,
           "Test 21(b): Timed quest capture mismatch (has=%u elap=%d rem=%d tot=%d sec=%.6f)",
           static_cast<unsigned>(snapTimed.hasQuestTimer), snapTimed.questElapsedTicks,
           snapTimed.questRemainTicks, snapTimed.questTotalTicks, snapTimed.questElapsedSec);

    // Fallback when mTotalLimitTicks == 0 -> uses mTimeLimitMin * 3600 (30 * 3600 = 108,000)
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestTotalLimitTicks) = 0;
    *reinterpret_cast<std::uint8_t*>(sQuestPtr + tas::addr::kOffQuestTimerStopFlag)   = 1U;
    tas::TasTelemetrySnapshot snapFallback{};
    EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 6025U, 0U, 0U, snapFallback) &&
           snapFallback.hasQuestTimer == 1U &&
           snapFallback.questTotalTicks == 108000 &&
           snapFallback.questElapsedTicks == 6025 &&
           snapFallback.questTimerStopped == 1U,
           "Test 21(b): mTimeLimitMin*3600 fallback or stopFlag mismatch!");

    // --- (c) Unlimited / Expedition mode (`+0xAE3B != 0`, `mUnlimitedTicks = 3660`, `accum = 0.5f`) ---
    *reinterpret_cast<std::uint8_t*>(sQuestPtr + tas::addr::kOffQuestIsUnlimited)     = 1U;
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestUnlimitedTicks)  = 3660;
    *reinterpret_cast<float*>(sQuestPtr + tas::addr::kOffQuestTickAccum)              = 0.5f;
    *reinterpret_cast<std::uint8_t*>(sQuestPtr + tas::addr::kOffQuestTimerStopFlag)   = 0U;

    tas::TasTelemetrySnapshot snapUnlim{};
    EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 3660U, 0U, 0U, snapUnlim) &&
           snapUnlim.hasQuestTimer == 1U &&
           snapUnlim.questIsUnlimited == 1U &&
           snapUnlim.questElapsedTicks == 3660 &&
           snapUnlim.questTotalTicks == 0 &&
           std::fabs(snapUnlim.questTickAccum - 0.5f) < 1e-6f &&
           std::fabs(snapUnlim.questElapsedSec - (3660.5 / 60.0)) < 1e-6,
           "Test 21(c): Unlimited quest timer capture mismatch (elap=%d acc=%.4f sec=%.6f)",
           snapUnlim.questElapsedTicks, static_cast<double>(snapUnlim.questTickAccum), snapUnlim.questElapsedSec);

    // --- (d) `stateHash32` sensitivity to 1-tick & fractional `mTickAccum` drift + `-0.0f` canonicalization ---
    tas::TasDesyncFingerprint fpBase{}, fpNegZero{}, fpTickDrift{}, fpAccumDrift{};
    tas::BuildFingerprintFromSnapshot(snapTimed, fpBase);

    tas::TasTelemetrySnapshot snapNegZero = snapTimed;
    snapNegZero.questTickAccum = -0.0f;
    tas::BuildFingerprintFromSnapshot(snapNegZero, fpNegZero);
    tas::TasFingerprintDiff fd{};
    EXPECT(tas::CompareFingerprints(fpBase, fpNegZero, fd),
           "Test 21(d): -0.0f vs +0.0f questTickAccum caused spurious hash mismatch!");

    tas::TasTelemetrySnapshot snapTickDrift = snapTimed;
    snapTickDrift.questElapsedTicks = 6026;
    snapTickDrift.questRemainTicks  = 108000 - 6026;
    snapTickDrift.questElapsedSec   = 6026.0 / 60.0;
    tas::BuildFingerprintFromSnapshot(snapTickDrift, fpTickDrift);
    EXPECT(!tas::CompareFingerprints(fpBase, fpTickDrift, fd) &&
           fd.cause == tas::TasDesyncCause::HashOnlySubtle,
           "Test 21(d): 1-tick quest timer drift was NOT caught by stateHash32!");

    tas::TasTelemetrySnapshot snapAccumDrift = snapTimed;
    snapAccumDrift.questTickAccum  = 0.25f;
    snapAccumDrift.questElapsedSec = 6025.25 / 60.0;
    tas::BuildFingerprintFromSnapshot(snapAccumDrift, fpAccumDrift);
    EXPECT(!tas::CompareFingerprints(fpBase, fpAccumDrift, fd) &&
           fd.cause == tas::TasDesyncCause::HashOnlySubtle,
           "Test 21(d): Fractional mTickAccum drift (0.0 -> 0.25) was NOT caught by stateHash32!");

    // --- (e) `FormatSnapshotFieldDiff` & `FormatSnapshotSummaryLine` (`qTime=...`) ---
    char diffBuf[512]{};
    const std::uint32_t d1 = tas::FormatSnapshotFieldDiff(snapTimed, snapTickDrift, diffBuf, sizeof(diffBuf));
    EXPECT(d1 >= 1U &&
           std::strstr(diffBuf, "qTime=01:40.41(6025F+0.0000)->01:40.43(6026F+0.0000)") != nullptr,
           "Test 21(e): Field diff 1-tick qTime format mismatch (d=%u, buf='%s')", d1, diffBuf);

    const std::uint32_t d2 = tas::FormatSnapshotFieldDiff(snapTimed, snapAccumDrift, diffBuf, sizeof(diffBuf));
    EXPECT(d2 >= 1U &&
           std::strstr(diffBuf, "qTime=") != nullptr &&
           std::strstr(diffBuf, "+0.2500") != nullptr,
           "Test 21(e): Field diff fractional accum qTime format mismatch (d=%u, buf='%s')", d2, diffBuf);

    tas::FormatSnapshotSummaryLine(snapTimed, sumBuf, sizeof(sumBuf));
    EXPECT(std::strstr(sumBuf, "qTime=01:40.41(6025F)") != nullptr,
           "Test 21(e): Summary line missing timed qTime=01:40.41(6025F): '%s'", sumBuf);

    tas::FormatSnapshotSummaryLine(snapUnlim, sumBuf, sizeof(sumBuf));
    EXPECT(std::strstr(sumBuf, "qTime=01:01.00(3660F,UNLIM)") != nullptr,
           "Test 21(e): Summary line missing unlimited qTime: '%s'", sumBuf);

    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);
    std::printf("[PASS] #203/#205 Quest Timer SEH capture (timed 108000F & unlimited), stateHash32 1-tick/accum sensitivity & qTime diff/summary verified!\n");
    return true;
}

// ---- Test 22: #214/#215 Camera R-Stick Shoulder-Lead Parity:
//               (a) Frame-0 FlushCmdCtrlAndCameraSEH resets uMhCamera +0xA78/+0xA7C/+0xA80/+0xA81/
//                   +0xA90/+0xA94/+0xA98/+0xA9C/+0xAA0/+0xAA4 cleanly to ctor zeros
//               (b) Per-frame ApplyCameraPreOrigSEH preserves +0xA78/+0xA7C/+0xA90/+0xA94 (so
//                   uMhCamera::collectInputs -> +0xAA0/+0xAA4 -> shoulder-lead IIR +0xF74 matches
//                   RECORD bit-exact!) while still applying force-sync (+0xA08/+0xA0C/+0xA10=1)
//               (c) WriteDesyncLastFile appends diag[F-1]/diag[F] (eye/look/fwd/shld/dtIdx/emote/wms)
//                   + plQuat_hex[F] on both in-memory refSnaps & disk .fp.bin divergence ----
bool Test_CameraPreOrigPreservationAndF0VelReset() {
    static_assert(tas::addr::kOffCamInputPitch == 0x0A78U &&
                  tas::addr::kOffCamInputYaw == 0x0A7CU &&
                  tas::addr::kOffCamPadInputFlag0 == 0x0A80U &&
                  tas::addr::kOffCamPadInputFlag1 == 0x0A81U &&
                  tas::addr::kOffCamPadPitch == 0x0A90U &&
                  tas::addr::kOffCamPadYaw == 0x0A94U &&
                  tas::addr::kOffCamPadSmoothPitch == 0x0A98U &&
                  tas::addr::kOffCamPadSmoothYaw == 0x0A9CU &&
                  tas::addr::kOffCamPadVelPitch == 0x0AA0U &&
                  tas::addr::kOffCamPadVelYaw == 0x0AA4U,
                  "Test 22: #214 uMhCamera velocity/flag offset mismatch!");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 22: VirtualAlloc reserve failed");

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
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 22: commit hook page %zu failed", i);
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
               "Test 22: commit singleton page 0x%X failed", pg);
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
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\desync_last.txt");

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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 22: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 220ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick   = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);
    const auto callCameraMove = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaCameraMove);

    // Record 2 frames (`F0` and `F1`) with known camera pitch/yaw & player quat
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPitch)          = 17.7028046f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamYaw)            = 11.8842087f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamShoulderOffset) = -3.25f;
    *reinterpret_cast<std::uint32_t*>(camUnitPtr + tas::addr::kOffCamDtRingIdx) = 19U;
    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffPlEmoteId)      = 0x31U;
    {
        const std::uint32_t qyBits = 0xBF22A392U;
        const std::uint32_t qwBits = 0x3F45B2A0U;
        std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &qyBits, 4U);
        std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 12U, &qwBits, 4U);
    }

    EXPECT(eng.StartRecord("cam22", false), "Test 22: StartRecord failed");
    callMainTick(mhMainPtr);
    callCameraMove(camUnitPtr); // Capture F0 camera
    callMainTick(mhMainPtr);    // Commit F0 & start F1
    callCameraMove(camUnitPtr); // Capture F1 camera
    callMainTick(mhMainPtr);    // Commit F1

    // --- (a) Dirty all 10 uMhCamera velocity/input/flag fields -> Restart(Play) -> verify F0 clears ALL 10! ---
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamInputPitch)           = 1.25f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamInputYaw)             = -2.5f;
    *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffCamPadInputFlag0) = 1U;
    *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffCamPadInputFlag1) = 1U;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPadPitch)             = 0.75f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPadYaw)               = -0.5f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPadSmoothPitch)       = 0.33f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPadSmoothYaw)         = -0.44f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPadVelPitch)          = 3.5f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPadVelYaw)            = -4.5f;

    EXPECT(eng.StartPlay("cam22", /*viaRestart=*/true), "Test 22(a): StartPlay -r failed");
    callMainTick(mhMainPtr); // Auto-saves cam22 (keeps refSnaps_!), IssueRequest -> WaitingLeave
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // Frame-0 latches -> FlushCmdCtrlAndCameraSEH resets all 10 fields -> Playing F0!

    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamInputPitch) == 0.0f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamInputYaw) == 0.0f &&
           *reinterpret_cast<const std::uint8_t*>(camUnitPtr + tas::addr::kOffCamPadInputFlag0) == 0U &&
           *reinterpret_cast<const std::uint8_t*>(camUnitPtr + tas::addr::kOffCamPadInputFlag1) == 0U &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamPadPitch) == 0.0f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamPadYaw) == 0.0f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamPadSmoothPitch) == 0.0f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamPadSmoothYaw) == 0.0f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamPadVelPitch) == 0.0f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamPadVelYaw) == 0.0f,
           "Test 22(a): Frame-0 barrier did not reset all 10 uMhCamera input/velocity/flag fields to ctor zeros!");

    // --- (b) Per-frame ApplyCameraPreOrigSEH MUST preserve +0xA78/+0xA7C/+0xA90/+0xA94 while force-syncing +0xA08/+0xA0C/+0xA10=1! ---
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamInputPitch) = 0.125f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamInputYaw)   = -0.25f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPadPitch)   = 0.5f;
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPadYaw)     = -0.75f;
    *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffCamForceReq) = 0U;
    callCameraMove(camUnitPtr);

    EXPECT(*reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamInputPitch) == 0.125f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamInputYaw) == -0.25f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamPadPitch) == 0.5f &&
           *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamPadYaw) == -0.75f &&
           *reinterpret_cast<const std::uint8_t*>(camUnitPtr + tas::addr::kOffCamForceReq) == 1U &&
           std::fabs(*reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamForcePitch) - 17.7028046f) < 1e-6f &&
           std::fabs(*reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamForceYaw) - 11.8842087f) < 1e-6f,
           "Test 22(b): ApplyCameraPreOrigSEH clobbered +0xA78/+0xA7C/+0xA90/+0xA94 or missed force-sync!");

    // --- (c) Trigger 1-ULP plQuat.y divergence at F0 (with different shoulder offset) -> verify desync_last.txt diag + plQuat_hex! ---
    {
        const std::uint32_t qyMut = 0xBF22A391U; // 1-ULP off from 0xBF22A392
        std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &qyMut, 4U);
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamShoulderOffset) = -1.5f;
    }
    callMainTick(mhMainPtr); // Finalizes F0 -> detects 1-ULP plQuat.y diff -> writes desync_last.txt!

    std::string desyncTxt;
    {
        FILE* f = nullptr;
        EXPECT(fopen_s(&f, "build\\test_tas_engine_tmp\\tas\\desync_last.txt", "rb") == 0 && f != nullptr,
               "Test 22(c): desync_last.txt not written!");
        std::fseek(f, 0, SEEK_END);
        const long sz = std::ftell(f);
        std::rewind(f);
        desyncTxt.resize(static_cast<std::size_t>(sz > 0 ? sz : 0));
        if (sz > 0) std::fread(&desyncTxt[0], 1U, desyncTxt.size(), f);
        std::fclose(f);
    }
    EXPECT(desyncTxt.find("diag[F  ]:") != std::string::npos &&
           desyncTxt.find("*shld=") != std::string::npos &&
           desyncTxt.find("dtIdx=") != std::string::npos &&
           desyncTxt.find("eye=(") != std::string::npos &&
           desyncTxt.find("plQuat_hex[F]: ref=(00000000,BF22A392,00000000,3F45B2A0) cur=(00000000,BF22A391,00000000,3F45B2A0)") != std::string::npos,
           "Test 22(c): desync_last.txt missing diag[F]/shld/dtIdx/plQuat_hex:\n%s", desyncTxt.c_str());

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\cam22.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\cam22.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\desync_last.txt");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #214/#215 F0 uMhCamera 10-field velocity/flag reset, per-frame +0xA78/7C/90/94 preservation & desync_last diag/plQuat_hex verified!\n");
    return true;
}

// ---- Test 23: #219 Trial-1 Reference `.fp.bin` Verification + `autoverify.ini` `check_ref_fp = 0|1`:
//               (a) `check_ref_fp = 1` + EXACT `.fp.bin` match -> `ref_fp_status = EXACT`, `4/4`, `require_ref_fp = 1`, exit 0, no `desync_last.txt`
//               (b) `check_ref_fp = 1` + Trial-1 1-ULP `.fp.bin` diff (while Trial 1 == Trial 2 `2/2`!) -> `ref_fp_status = DIFF`, `3/4`,
//                   `desync_last.txt` emitted with `cur_diag[F-1]`/`cur_diag[F]`/`plQuat_hex[F]`, Trial 2 STILL runs & passes `2/2`, exit 1!
//               (c) `check_ref_fp = 0` + same Trial-1 `.fp.bin` diff -> `ref_fp_status = DIFF`, `require_ref_fp = 0`, `2/2`, exit 0 (backward compat)
//               (d) Missing `.fp.bin` + `check_ref_fp = 1` -> `ref_fp_status = NONE`, `not_loaded`, exit 1
//               (e) Size-mismatch `.fp.bin` (2F vs 4F tape) -> `ref_fp_status = NONE`, `size_mismatch(fp=2, tape=4)` ----
bool Test_VerifyTrial1RefFpCheckAndAutoVerifyGate() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 23: VirtualAlloc reserve failed");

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
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 23: commit hook page %zu failed", i);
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
               "Test 23: commit singleton page 0x%X failed", pg);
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

    const std::uint32_t kBaseQy = 0xBF22A392U;
    const std::uint32_t kMutQy  = 0xBF22A391U;
    const std::uint32_t kBaseQw = 0x3F45B2A0U;
    std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &kBaseQy, 4U);
    std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 12U, &kBaseQw, 4U);

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\reffp23.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\reffp23.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\autoverify.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\desync_last.txt");

    // Seed 4-frame tape `reffp23.mtas` + exact matching `reffp23.fp.bin` captured from live synthetic memory
    std::vector<tas::TasDesyncFingerprint> refFps(4U);
    {
        tas::PagedFrameBuffer buf;
        for (std::uint32_t f = 0U; f < 4U; ++f) {
            tas::TasFrame tf{};
            tf.flags     = static_cast<std::uint8_t>(tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1);
            tf.pad[0].on = tas::kPadBitY;
            EXPECT(buf.pushBack(tf), "Test 23: seed pushBack failed");
            EXPECT(tas::CaptureFingerprintSEH(exeBase, exeEnd, f, 0U, 0U, refFps[f]),
                   "Test 23: CaptureFingerprintSEH(%u) failed", f);
        }
        tas::TasTapeMeta meta{};
        meta.questId = 66845U;
        std::vector<tas::TasTapeMarker> markers;
        std::string err;
        EXPECT(tas::SaveTapeMtas("build\\test_tas_engine_tmp\\tas\\reffp23.mtas", buf, meta, markers, &err),
               "Test 23: SaveTapeMtas failed: %s", err.c_str());
        EXPECT(tas::SaveFingerprintsBin("build\\test_tas_engine_tmp\\tas\\reffp23.fp.bin",
                                        refFps.data(), refFps.size(), &err),
               "Test 23: SaveFingerprintsBin failed: %s", err.c_str());
    }

    auto readFileStr = [](const char* path, std::string& out) -> bool {
        out.clear();
        FILE* f = nullptr;
        if (fopen_s(&f, path, "rb") != 0 || !f) return false;
        std::fseek(f, 0, SEEK_END);
        const long sz = std::ftell(f);
        std::rewind(f);
        if (sz > 0) {
            out.resize(static_cast<std::size_t>(sz));
            std::fread(&out[0], 1U, out.size(), f);
        }
        std::fclose(f);
        return true;
    };

    auto writeAutoVerifyIni = [](bool checkRefFp) -> bool {
        FILE* f = nullptr;
        if (fopen_s(&f, "build\\test_tas_engine_tmp\\tas\\autoverify.ini", "wb") != 0 || !f) return false;
        std::fprintf(f,
                     "[autoverify]\n"
                     "enabled = 1\n"
                     "oneshot = 1\n"
                     "tape = reffp23\n"
                     "trials = 2\n"
                     "ff = compare\n"
                     "quest_id = 66845\n"
                     "auto_exit = 1\n"
                     "check_ref_fp = %d\n"
                     "ready_settle_ms = 0\n",
                     checkRefFp ? 1 : 0);
        std::fclose(f);
        return true;
    };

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

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto runTwoTrialAutoVerify = [&](bool checkRefFp, bool mutateF2InBothTrials, MockExitState16& outExit) -> bool {
        outExit = MockExitState16{};
        ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\desync_last.txt");
        ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
        if (!writeAutoVerifyIni(checkRefFp)) return false;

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

        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;
        std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &kBaseQy, 4U);

        auto& eng = tas::TasEngine::Instance();
        if (!eng.Init(&fakeHost, 1U)) return false;
        eng.AttachCustomBetterInqForTest(mockBiqApi, 230ULL);
        eng.SetCustomProcessExitForTest(&MockExitCb16, &outExit);

        // Tick 0: settle=0 -> starts 2-trial Verify10 -> IssueRequest -> WaitingLeave
        callMainTick(mhMainPtr);

        for (int trial = 0; trial < 2; ++trial) {
            std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &kBaseQy, 4U);
            g_mockBiq.status.loading = 1U;
            *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
            callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl

            g_mockBiq.status.loading      = 0U;
            g_mockBiq.status.restartStage = 0;
            *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
            *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
            callCmdUpdate(cmdCtrlPtr);
            callMainTick(mhMainPtr); // F0 latches & executes F0!

            // Execute F1, F2, F3 + finalizing tick (mutating plQuat.y on F2 before finalizing F2 if requested)
            callMainTick(mhMainPtr); // Finalizes F0, starts F1
            callMainTick(mhMainPtr); // Finalizes F1, starts F2
            if (mutateF2InBothTrials) {
                std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &kMutQy, 4U);
            }
            callMainTick(mhMainPtr); // Finalizes F2 (checks RefFp @ F2!), starts F3
            if (mutateF2InBothTrials) {
                std::memcpy(fakePlayer.data() + tas::addr::kOffModelRotation + 4U, &kBaseQy, 4U);
            }
            callMainTick(mhMainPtr); // Finalizes F3 -> AdvanceVerify10Trial (and next IssueRequest or COMPLETE!)
        }

        eng.Shutdown();
        return true;
    };

    // --- (a) `check_ref_fp = 1` + EXACT `.fp.bin` match -> exit 0, `EXACT`, `4/4`, no `desync_last.txt` ---
    {
        MockExitState16 ex{};
        EXPECT(runTwoTrialAutoVerify(/*checkRefFp=*/true, /*mutateF2=*/false, ex),
               "Test 23(a): runTwoTrialAutoVerify failed");
        std::string rep, consumed;
        EXPECT(readFileStr("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", rep),
               "Test 23(a): verify10_report.txt missing");
        EXPECT(ex.count == 1U && ex.code == 0U &&
               rep.find("trials_passed = 2 / 2") != std::string::npos &&
               rep.find("ref_fp_status = EXACT") != std::string::npos &&
               rep.find("ref_fp_matched = 4/4") != std::string::npos &&
               rep.find("require_ref_fp = 1") != std::string::npos &&
               ::GetFileAttributesA("build\\test_tas_engine_tmp\\tas\\desync_last.txt") == INVALID_FILE_ATTRIBUTES,
               "Test 23(a): EXACT RefFp check failed (exit=%u cnt=%u):\n%s", ex.code, ex.count, rep.c_str());
        EXPECT(readFileStr("build\\test_tas_engine_tmp\\tas\\autoverify.ini", consumed) &&
               consumed.find("enabled = 0") != std::string::npos &&
               consumed.find("check_ref_fp = 1") != std::string::npos,
               "Test 23(a): Consumed autoverify.ini missing check_ref_fp=1!");
    }

    // --- (b) `check_ref_fp = 1` + Trial-1 1-ULP `.fp.bin` DIFF (while Trial 1 == Trial 2 `2/2`!) -> exit 1 + desync_last.txt! ---
    {
        MockExitState16 ex{};
        EXPECT(runTwoTrialAutoVerify(/*checkRefFp=*/true, /*mutateF2=*/true, ex),
               "Test 23(b): runTwoTrialAutoVerify failed");
        std::string rep, desync;
        EXPECT(readFileStr("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", rep),
               "Test 23(b): verify10_report.txt missing");
        EXPECT(readFileStr("build\\test_tas_engine_tmp\\tas\\desync_last.txt", desync),
               "Test 23(b): desync_last.txt was NOT emitted on Trial-1 RefFp DIFF!");
        EXPECT(ex.count == 1U && ex.code == 1U &&
               rep.find("trials_passed = 2 / 2") != std::string::npos &&
               rep.find("ref_fp_status = DIFF") != std::string::npos &&
               rep.find("ref_fp_matched = 3/4") != std::string::npos &&
               rep.find("ref_fp_detail = F2 [HASH_ONLY_SUBTLE]") != std::string::npos &&
               rep.find("require_ref_fp = 1") != std::string::npos,
               "Test 23(b): Trial-1 RefFp DIFF gating failed (exit=%u cnt=%u):\n%s", ex.code, ex.count, rep.c_str());
        EXPECT(desync.find("frame = 2") != std::string::npos &&
               desync.find("cur_diag[F-1]:") != std::string::npos &&
               desync.find("cur_diag[F  ]:") != std::string::npos &&
               desync.find("plQuat_hex[F]: cur=(00000000,BF22A391,00000000,3F45B2A0)") != std::string::npos,
               "Test 23(b): desync_last.txt missing cur_diag[F-1]/cur_diag[F]/plQuat_hex:\n%s", desync.c_str());
    }

    // --- (c) `check_ref_fp = 0` + same Trial-1 `.fp.bin` DIFF -> `DIFF` logged, `require_ref_fp = 0`, exit 0 (backward compat)! ---
    {
        MockExitState16 ex{};
        EXPECT(runTwoTrialAutoVerify(/*checkRefFp=*/false, /*mutateF2=*/true, ex),
               "Test 23(c): runTwoTrialAutoVerify failed");
        std::string rep;
        EXPECT(readFileStr("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", rep),
               "Test 23(c): verify10_report.txt missing");
        EXPECT(ex.count == 1U && ex.code == 0U &&
               rep.find("trials_passed = 2 / 2") != std::string::npos &&
               rep.find("ref_fp_status = DIFF") != std::string::npos &&
               rep.find("require_ref_fp = 0") != std::string::npos,
               "Test 23(c): check_ref_fp=0 backward compat failed (exit=%u):\n%s", ex.code, rep.c_str());
    }

    // --- (d) Missing `.fp.bin` + `check_ref_fp = 1` -> `ref_fp_status = NONE`, `not_loaded`, exit 1! ---
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\reffp23.fp.bin");
    {
        MockExitState16 ex{};
        EXPECT(runTwoTrialAutoVerify(/*checkRefFp=*/true, /*mutateF2=*/false, ex),
               "Test 23(d): runTwoTrialAutoVerify failed");
        std::string rep;
        EXPECT(readFileStr("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", rep),
               "Test 23(d): verify10_report.txt missing");
        EXPECT(ex.count == 1U && ex.code == 1U &&
               rep.find("trials_passed = 2 / 2") != std::string::npos &&
               rep.find("ref_fp_status = NONE") != std::string::npos &&
               rep.find("ref_fp_matched = 0/4") != std::string::npos &&
               rep.find("ref_fp_detail = not_loaded") != std::string::npos &&
               rep.find("require_ref_fp = 1") != std::string::npos,
               "Test 23(d): Missing .fp.bin gating failed (exit=%u):\n%s", ex.code, rep.c_str());
    }

    // --- (e) Size-mismatch `.fp.bin` (2F vs 4F tape) -> `ref_fp_status = NONE`, `size_mismatch(fp=2, tape=4)` ---
    {
        std::string err;
        EXPECT(tas::SaveFingerprintsBin("build\\test_tas_engine_tmp\\tas\\reffp23.fp.bin",
                                        refFps.data(), 2U, &err),
               "Test 23(e): SaveFingerprintsBin(2) failed: %s", err.c_str());
        MockExitState16 ex{};
        EXPECT(runTwoTrialAutoVerify(/*checkRefFp=*/true, /*mutateF2=*/false, ex),
               "Test 23(e): runTwoTrialAutoVerify failed");
        std::string rep;
        EXPECT(readFileStr("build\\test_tas_engine_tmp\\tas\\verify10_report.txt", rep),
               "Test 23(e): verify10_report.txt missing");
        EXPECT(ex.count == 1U && ex.code == 1U &&
               rep.find("ref_fp_status = NONE") != std::string::npos &&
               rep.find("ref_fp_detail = size_mismatch(fp=2, tape=4)") != std::string::npos,
               "Test 23(e): Size-mismatch .fp.bin status mismatch (exit=%u):\n%s", ex.code, rep.c_str());
    }

    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\reffp23.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\reffp23.fp.bin");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\autoverify.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\verify10_report.txt");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\desync_last.txt");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #219 Trial-1 RefFp check (EXACT/DIFF/NONE/size_mismatch), check_ref_fp=0|1 exit gating & desync_last emission verified!\n");
    return true;
}

// ---- Test 24: #228/#229 Frame-0 Camera Lerp/Proximity/World-Offset Reset (PLAY + RECORD Symmetry),
//               Easing Fn-Ptr / Vtable Sentinel Preservation, hmCtrl Self-Pointer Guard, and
//               New Compact `diag` Fields (`stEye`, `eyeT`, `prox`, `spr`, `off560`) ----
bool Test_Frame0CameraLerpProxResetAndDiagFields() {
    static_assert(tas::addr::kOffCamStartSmooth == 0x0440U &&
                  tas::addr::kOffCamStartSmoothPad == 0x044CU &&
                  tas::addr::kOffCamSmoothLerpVft == 0x0450U &&
                  tas::addr::kOffCamSmoothLerpFn == 0x0458U &&
                  tas::addr::kOffCamSmoothLerpCur == 0x0460U &&
                  tas::addr::kOffCamSmoothLerpStart == 0x0464U &&
                  tas::addr::kOffCamSmoothLerpTarget == 0x0468U &&
                  tas::addr::kOffCamSmoothLerpElapsed == 0x046CU &&
                  tas::addr::kOffCamSmoothLerpDur == 0x0470U &&
                  tas::addr::kOffCamSmoothLerpDoneEdge == 0x0474U &&
                  tas::addr::kOffCamStartEye == 0x0480U &&
                  tas::addr::kOffCamStartEyePad == 0x048CU &&
                  tas::addr::kOffCamEyeLerpVft == 0x0490U &&
                  tas::addr::kOffCamEyeLerpFn == 0x0498U &&
                  tas::addr::kOffCamEyeLerpCur == 0x04A0U &&
                  tas::addr::kOffCamEyeLerpStart == 0x04A4U &&
                  tas::addr::kOffCamEyeLerpTarget == 0x04A8U &&
                  tas::addr::kOffCamEyeLerpElapsed == 0x04ACU &&
                  tas::addr::kOffCamEyeLerpDur == 0x04B0U &&
                  tas::addr::kOffCamEyeLerpDoneEdge == 0x04B4U &&
                  tas::addr::kOffCamWorldOffA == 0x0540U &&
                  tas::addr::kOffCamWorldOffAPad == 0x054CU &&
                  tas::addr::kOffCamWorldOffB == 0x0560U &&
                  tas::addr::kOffCamWorldOffBPad == 0x056CU &&
                  tas::addr::kOffCamProxViewVft == 0x07A0U &&
                  tas::addr::kOffCamProxOff == 0x07B0U &&
                  tas::addr::kOffCamProxOffPad == 0x07BCU &&
                  tas::addr::kOffCamProxOffDist == 0x07C0U &&
                  tas::addr::kOffCamResetLerpCountdown == 0x17B0U &&
                  tas::addr::kOffHmCtrlProxViewVft == 0x2620U &&
                  tas::addr::kOffHmCtrlProxOffX == 0x2630U &&
                  tas::addr::kOffHmCtrlProxOffY == 0x2634U &&
                  tas::addr::kOffHmCtrlProxOffZ == 0x2638U &&
                  tas::addr::kOffHmCtrlProxOffPad == 0x263CU &&
                  tas::addr::kOffHmCtrlProxOffDist == 0x2640U &&
                  tas::addr::kOffHmCtrlProxState == 0x2650U,
                  "Test 24: #228/#229 camera/hmCtrl offset constant mismatch!");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 24: VirtualAlloc reserve failed");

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
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 24: commit hook page %zu failed", i);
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
               "Test 24: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
    std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    std::vector<std::uint8_t> fakePlayer(0x14000U, 0U);
    std::vector<std::uint8_t> fakePadCtrl(0x5000U, 0U);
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
    const auto padCtrlPtr = reinterpret_cast<std::uintptr_t>(fakePadCtrl.data());
    const auto hmCtrlPtr  = padCtrlPtr + tas::addr::kOffHmCtrlSub;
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
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlPadCtrl)           = padCtrlPtr;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);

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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 24: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 240ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    // Distinct 64-bit sentinels for ALL vtables & easing fn ptrs that MUST NEVER be touched!
    const std::uintptr_t kSentSmoothVft = 0x0000000142F10440ULL;
    const std::uintptr_t kSentSmoothFn  = 0x0000000142174B10ULL;
    const std::uintptr_t kSentEyeVft    = 0x0000000142F10440ULL;
    const std::uintptr_t kSentEyeFn     = 0x0000000142174BC0ULL;
    const std::uintptr_t kSentProxVft   = 0x0000000142F13A28ULL;
    const std::uintptr_t kSentHmProxVft = 0x0000000142F13A28ULL;

    auto polluteAll = [&](float bias, bool validHmSelfPtrs) {
        *reinterpret_cast<std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamSmoothLerpVft) = kSentSmoothVft;
        *reinterpret_cast<std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamSmoothLerpFn)  = kSentSmoothFn;
        *reinterpret_cast<std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamEyeLerpVft)    = kSentEyeVft;
        *reinterpret_cast<std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamEyeLerpFn)     = kSentEyeFn;
        *reinterpret_cast<std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamProxViewVft)   = kSentProxVft;
        *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr  + tas::addr::kOffHmCtrlProxViewVft) = kSentHmProxVft;

        if (validHmSelfPtrs) {
            *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLPtr) =
                hmCtrlPtr + tas::addr::kOffHmCtrlWallRingL;
            *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRPtr) =
                hmCtrlPtr + tas::addr::kOffHmCtrlWallRingR;
        } else {
            *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgLPtr) = 0xBAD00001ULL;
            *reinterpret_cast<std::uintptr_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlAvgRPtr) = 0xBAD00002ULL;
        }

        // Pollute startSmooth + smooth cEaseValue
        auto* pSm = reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamStartSmooth);
        pSm[0] = -10384.0f + bias; pSm[1] = 6712.5f + bias; pSm[2] = 20896.25f + bias;
        *reinterpret_cast<std::uint32_t*>(camUnitPtr + tas::addr::kOffCamStartSmoothPad) = 0xDEADBEEFU;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpCur)          = 0.25f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpStart)        = 0.75f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpTarget)       = 0.50f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpElapsed)      = 0.125f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpDur)          = 0.50f;
        *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffCamSmoothLerpDoneEdge) = 1U;

        // Pollute startEye + eye cEaseValue
        auto* pEy = reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamStartEye);
        pEy[0] = -439.97f + bias; pEy[1] = 123.5f + bias; pEy[2] = 567.75f + bias;
        *reinterpret_cast<std::uint32_t*>(camUnitPtr + tas::addr::kOffCamStartEyePad) = 0xCAFEBABEU;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamEyeLerpCur)          = 0.35f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamEyeLerpStart)        = 0.85f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamEyeLerpTarget)       = 0.65f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamEyeLerpElapsed)      = 0.25f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamEyeLerpDur)          = 0.75f;
        *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffCamEyeLerpDoneEdge) = 1U;

        // Pollute countdown (+0x17B0), world offsets (+0x540, +0x560), cam prox (+0x7B0..+0x7C0)
        *reinterpret_cast<std::int32_t*>(camUnitPtr + tas::addr::kOffCamResetLerpCountdown) = 2;
        auto* pWA = reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamWorldOffA);
        pWA[0] = 1.5f + bias; pWA[1] = -2.5f; pWA[2] = 3.5f;
        *reinterpret_cast<std::uint32_t*>(camUnitPtr + tas::addr::kOffCamWorldOffAPad) = 77U;
        auto* pWB = reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamWorldOffB);
        pWB[0] = -4.5f + bias; pWB[1] = 5.5f; pWB[2] = -6.5f;
        *reinterpret_cast<std::uint32_t*>(camUnitPtr + tas::addr::kOffCamWorldOffBPad) = 88U;
        auto* pPx = reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamProxOff);
        pPx[0] = 11.25f + bias; pPx[1] = -22.5f; pPx[2] = 33.75f;
        *reinterpret_cast<std::uint32_t*>(camUnitPtr + tas::addr::kOffCamProxOffPad) = 99U;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamProxOffDist)        = 44.5f;

        // Pollute hmCtrl proximity cache (+0x2630..+0x2640) & state (+0x2650)
        *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffX)           = 15.0f + bias;
        *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffY)           = 190.0f;
        *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffZ)           = -500.0f;
        *reinterpret_cast<std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffPad) = 123U;
        *reinterpret_cast<float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffDist)        = 50.0f;
        *reinterpret_cast<std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxState)  = 2U;
    };

    auto verifyCamCleanAndSentinelsIntact = [&]() -> bool {
        const auto* pSm = reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamStartSmooth);
        const auto* pEy = reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamStartEye);
        const auto* pWA = reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamWorldOffA);
        const auto* pWB = reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamWorldOffB);
        const auto* pPx = reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamProxOff);
        return pSm[0] == 0.0f && pSm[1] == 0.0f && pSm[2] == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(camUnitPtr + tas::addr::kOffCamStartSmoothPad) == 0U &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpCur) == 1.0f &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpStart) == 0.0f &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpTarget) == 1.0f &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpElapsed) == 0.0f &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamSmoothLerpDur) == 0.0f &&
               *reinterpret_cast<const std::uint8_t*>(camUnitPtr + tas::addr::kOffCamSmoothLerpDoneEdge) == 0U &&
               pEy[0] == 0.0f && pEy[1] == 0.0f && pEy[2] == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(camUnitPtr + tas::addr::kOffCamStartEyePad) == 0U &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamEyeLerpCur) == 1.0f &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamEyeLerpStart) == 0.0f &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamEyeLerpTarget) == 1.0f &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamEyeLerpElapsed) == 0.0f &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamEyeLerpDur) == 0.0f &&
               *reinterpret_cast<const std::uint8_t*>(camUnitPtr + tas::addr::kOffCamEyeLerpDoneEdge) == 0U &&
               *reinterpret_cast<const std::int32_t*>(camUnitPtr + tas::addr::kOffCamResetLerpCountdown) == 0 &&
               pWA[0] == 0.0f && pWA[1] == 0.0f && pWA[2] == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(camUnitPtr + tas::addr::kOffCamWorldOffAPad) == 0U &&
               pWB[0] == 0.0f && pWB[1] == 0.0f && pWB[2] == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(camUnitPtr + tas::addr::kOffCamWorldOffBPad) == 0U &&
               pPx[0] == 0.0f && pPx[1] == 0.0f && pPx[2] == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(camUnitPtr + tas::addr::kOffCamProxOffPad) == 0U &&
               *reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamProxOffDist) == 0.0f &&
               // Sentinels MUST remain bit-for-bit untouched!
               *reinterpret_cast<const std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamSmoothLerpVft) == kSentSmoothVft &&
               *reinterpret_cast<const std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamSmoothLerpFn) == kSentSmoothFn &&
               *reinterpret_cast<const std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamEyeLerpVft) == kSentEyeVft &&
               *reinterpret_cast<const std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamEyeLerpFn) == kSentEyeFn &&
               *reinterpret_cast<const std::uintptr_t*>(camUnitPtr + tas::addr::kOffCamProxViewVft) == kSentProxVft &&
               *reinterpret_cast<const std::uintptr_t*>(hmCtrlPtr  + tas::addr::kOffHmCtrlProxViewVft) == kSentHmProxVft;
    };

    auto verifyHmProxClean = [&]() -> bool {
        return *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffX) == 0.0f &&
               *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffY) == 0.0f &&
               *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffZ) == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffPad) == 0U &&
               *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffDist) == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxState) == 0U;
    };

    auto stepRestartToF0 = [&]() {
        callMainTick(mhMainPtr); // IssueRequest -> WaitingLeave
        g_mockBiq.status.loading = 1U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl
        g_mockBiq.status.loading      = 0U;
        g_mockBiq.status.restartStage = 0;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        callCmdUpdate(cmdCtrlPtr);
        callMainTick(mhMainPtr); // ExecuteFrame0SyncBarrier -> FlushCmdCtrlAndCameraSEH!
    };

    // --- (a) RECORD Frame-0 symmetry (`StartRecord(..., viaRestart=true)`) ---
    polluteAll(1.0f, /*validHmSelfPtrs=*/true);
    EXPECT(eng.StartRecord("cam24", /*viaRestart=*/true), "Test 24(a): StartRecord -r failed");
    stepRestartToF0();
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording &&
           verifyCamCleanAndSentinelsIntact() &&
           verifyHmProxClean(),
           "Test 24(a): RECORD Frame-0 did not cleanly reset camera lerp/prox/offsets or clobbered sentinels!");
    callMainTick(mhMainPtr); // Commit 1 frame so cam24 is playable

    // --- (b) PLAY Frame-0 symmetry (`StartPlay(..., viaRestart=true)`) ---
    polluteAll(2.0f, /*validHmSelfPtrs=*/true);
    EXPECT(eng.StartPlay("cam24", /*viaRestart=*/true), "Test 24(b): StartPlay -r failed");
    stepRestartToF0();
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing &&
           verifyCamCleanAndSentinelsIntact() &&
           verifyHmProxClean(),
           "Test 24(b): PLAY Frame-0 did not cleanly reset camera lerp/prox/offsets or clobbered sentinels!");

    // --- (c) Negative hmCtrl self-pointer guard: camUnit resets cleanly while hmCtrl stays untouched! ---
    polluteAll(3.0f, /*validHmSelfPtrs=*/false);
    EXPECT(eng.RequestRestart(66845U), "Test 24(c): RequestRestart failed");
    stepRestartToF0();
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused &&
           verifyCamCleanAndSentinelsIntact() &&
           *reinterpret_cast<const float*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxOffX) == 18.0f &&
           *reinterpret_cast<const std::uint32_t*>(hmCtrlPtr + tas::addr::kOffHmCtrlProxState) == 2U,
           "Test 24(c): Self-pointer guard failed — mutated hmCtrl when +0x2DB0/+0x2DD8 were invalid!");

    // --- (d) ReadCameraDiagSEH capture + FormatEmoteCamDiagDiff (`stEye`, `eyeT`, `prox`, `spr`, `off560`) + hash invariance ---
    const float stEyeRef[3]  = { -439.97f, 12.25f, 88.5f };
    const float proxRef[3]   = { 1.25f, -2.5f, 3.75f };
    const float sprRef[3]    = { 0.5f, -0.25f, 0.125f };
    const float off560Ref[3] = { 10.0f, 20.0f, 30.0f };
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamStartEye,  stEyeRef,  12U);
    *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamEyeLerpCur) = 1.0f;
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamProxOff,   proxRef,   12U);
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamSpringCur, sprRef,    12U);
    std::memcpy(fakeCamUnit.data() + tas::addr::kOffCamWorldOffB, off560Ref, 12U);

    tas::TasTelemetrySnapshot snapRef{};
    EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 4708U, 0U, 0U, snapRef),
           "Test 24(d): CollectTelemetrySEH failed");
    EXPECT(snapRef.diag.camStartEye[0] == stEyeRef[0] &&
           snapRef.diag.camStartEye[2] == stEyeRef[2] &&
           snapRef.diag.camEyeLerpT == 1.0f &&
           snapRef.diag.camProxOff[1] == proxRef[1] &&
           snapRef.diag.camSpringPos[2] == sprRef[2] &&
           snapRef.diag.camWorldOff[0] == off560Ref[0],
           "Test 24(d): ReadCameraDiagSEH did not capture all 5 new diag fields!");

    // Confirm new diag fields NEVER affect stateHash32
    tas::TasDesyncFingerprint fpRef{}, fpMut{};
    tas::BuildFingerprintFromSnapshot(snapRef, fpRef);
    tas::TasTelemetrySnapshot snapMut = snapRef;
    std::uint32_t stEyeXBits = 0U;
    std::memcpy(&stEyeXBits, &snapMut.diag.camStartEye[0], 4U);
    stEyeXBits += 1U; // +1 ULP on stEye.x
    std::memcpy(&snapMut.diag.camStartEye[0], &stEyeXBits, 4U);
    snapMut.diag.camEyeLerpT      = 0.5f;
    snapMut.diag.camProxOff[0]   += 0.5f;
    snapMut.diag.camSpringPos[1] -= 0.5f;
    snapMut.diag.camWorldOff[2]  += 1.0f;
    tas::BuildFingerprintFromSnapshot(snapMut, fpMut);
    EXPECT(fpRef.stateHash32 == fpMut.stateHash32,
           "Test 24(d): New diag fields MUST NOT affect stateHash32!");

    char dBuf[2048]{};
    const std::uint32_t cnt0 = tas::FormatEmoteCamDiagDiff(snapRef.diag, snapRef.diag, dBuf, sizeof(dBuf));
    EXPECT(cnt0 == 0U &&
           std::strstr(dBuf, "DIFFS=[NONE]") != nullptr &&
           std::strstr(dBuf, " stEye=(") != nullptr &&
           std::strstr(dBuf, " eyeT=0x3F800000(1.0000)") != nullptr &&
           std::strstr(dBuf, " prox=(") != nullptr &&
           std::strstr(dBuf, " spr=(") != nullptr &&
           std::strstr(dBuf, " off560=(") != nullptr,
           "Test 24(d): Identical diag formatting mismatch (cnt=%u buf='%s')", cnt0, dBuf);

    const std::uint32_t cnt5 = tas::FormatEmoteCamDiagDiff(snapRef.diag, snapMut.diag, dBuf, sizeof(dBuf));
    EXPECT(cnt5 == 5U &&
           std::strstr(dBuf, "DIFFS=[stEye,eyeT,prox,spr,off560]") != nullptr &&
           std::strstr(dBuf, " *stEye=(") != nullptr &&
           std::strstr(dBuf, " *eyeT=0x3F800000(1.0000)->0x3F000000(0.5000)") != nullptr &&
           std::strstr(dBuf, " *prox=(") != nullptr &&
           std::strstr(dBuf, " *spr=(") != nullptr &&
           std::strstr(dBuf, " *off560=(") != nullptr,
           "Test 24(d): Diff diag formatting mismatch (cnt=%u buf='%s')", cnt5, dBuf);

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\cam24.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\cam24.fp.bin");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #228/#229 F0 camera lerp/prox/world-offset reset (RECORD+PLAY symmetry, fn-ptr/vft sentinels, hmCtrl guard) & stEye/eyeT/prox/spr/off560 diag verified!\n");
    return true;
}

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
    static_assert(tas::addr::kHookCount == 9U &&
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
        { 1U, { 0xC3 } }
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

// ---- Test 26: #268/#269 Frame-0 `PurgeLazyWeaponAndPlayerCollNodesSEH` (Engine-Native `mDestroyReq = 1` GC
//               + `cpObjCol + 0x5400` Hit-History Clear on `uPlayer` / `wpMain` / `wpSub` / `wpAux`,
//               Preserving `mLinkId == -1` & `isActive == 1` Nodes and Rejecting Mismatched/Dead Units) ----
std::string g_capturedLog26;
void CaptureLog26(MhwRngPluginId /*id*/, const char* fmt, ...) {
    char buf[1024]{};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    g_capturedLog26 += buf;
    g_capturedLog26 += '\n';
}

bool Test_Frame0PurgeLazyWeaponAndPlayerCollNodes() {
    static_assert(tas::addr::kOffPlWeapon            == 0x76B0U &&
                  tas::addr::kOffPlWeaponAux         == 0x76C8U &&
                  tas::addr::kOffWpSubModel          == 0x1BA0U &&
                  tas::addr::kOffModelPrimaryColl    == 0x06A8U &&
                  tas::addr::kOffObjCollNodeCount    == 0x0158U &&
                  tas::addr::kOffObjCollNodeArray    == 0x0168U &&
                  tas::addr::kOffObjColOwnerUnit     == 0x01A8U &&
                  tas::addr::kOffObjColHitHistory    == 0x5400U &&
                  tas::addr::kObjColHitHistoryStride == 0x0020U &&
                  tas::addr::kObjColHitHistoryCount  == 16U     &&
                  tas::addr::kOffCNodeParentColl     == 0x0078U &&
                  tas::addr::kOffCNodeCollIndex      == 0x0098U &&
                  tas::addr::kOffCNodeDestroyReq     == 0x00B0U &&
                  tas::addr::kOffCNodeIsActive       == 0x00B1U &&
                  tas::addr::kOffCollIndexLinkId     == 0x0020U,
                  "Test 26: #268/#269 lazy collision node GC offset constant mismatch!");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 26: VirtualAlloc reserve failed");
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
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 26: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
        ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 32U);
    }

    const std::uint32_t singletonPages[] = {
        0x0500E000U, 0x051C4000U, 0x051C5000U
    };
    for (std::uint32_t pg : singletonPages) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 26: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
    std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    std::vector<std::uint8_t> fakeKb(0x4000U, 0U);
    std::vector<std::uint8_t> fakeMouse(0x2000U, 0U);
    std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);
    std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
    std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    std::vector<std::uint8_t> fakePlayer(0x14000U, 0U);
    std::vector<std::uint8_t> fakeWpMain(0x3000U, 0U);
    std::vector<std::uint8_t> fakeWpSub(0x1000U, 0U);
    std::vector<std::uint8_t> fakeWpAux(0x1000U, 0U);
    std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);

    // 4 synthetic cpObjCollision instances (0x5600B each so hit-history 0x5400..0x55FF is fully mapped!)
    std::vector<std::uint8_t> colPl(0x5600U, 0U);
    std::vector<std::uint8_t> colWpMain(0x5600U, 0U);
    std::vector<std::uint8_t> colWpSub(0x5600U, 0U);
    std::vector<std::uint8_t> colWpAux(0x5600U, 0U);

    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto renderPtr  = reinterpret_cast<std::uintptr_t>(fakeRender.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr      = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr   = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr  = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());
    const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto wpMainPtr  = reinterpret_cast<std::uintptr_t>(fakeWpMain.data());
    const auto wpSubPtr   = reinterpret_cast<std::uintptr_t>(fakeWpSub.data());
    const auto wpAuxPtr   = reinterpret_cast<std::uintptr_t>(fakeWpAux.data());
    const auto colPlPtr   = reinterpret_cast<std::uintptr_t>(colPl.data());
    const auto colMainPtr = reinterpret_cast<std::uintptr_t>(colWpMain.data());
    const auto colSubPtr  = reinterpret_cast<std::uintptr_t>(colWpSub.data());
    const auto colAuxPtr  = reinterpret_cast<std::uintptr_t>(colWpAux.data());
    const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());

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
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 1U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)       = plPtr;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U)                             = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU)                             = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U)                             = 2U;

    // Wire unit hierarchy: uPlayer -> wpMain (+0x76B0) -> wpSub (+0x1BA0), uPlayer -> wpAux (+0x76C8)
    *reinterpret_cast<std::uint32_t*>(plPtr + tas::addr::kOffUnitAliveFlags)           = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)               = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag)     = 0U;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffModelPrimaryColl)        = colPlPtr;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlWeapon)                = wpMainPtr;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlWeaponAux)             = wpAuxPtr;

    *reinterpret_cast<std::uint32_t*>(wpMainPtr + tas::addr::kOffUnitAliveFlags)       = 0x0EU;
    *reinterpret_cast<std::uintptr_t*>(wpMainPtr + tas::addr::kOffModelPrimaryColl)    = colMainPtr;
    *reinterpret_cast<std::uintptr_t*>(wpMainPtr + tas::addr::kOffWpSubModel)          = wpSubPtr;

    *reinterpret_cast<std::uint32_t*>(wpSubPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uintptr_t*>(wpSubPtr + tas::addr::kOffModelPrimaryColl)     = colSubPtr;

    *reinterpret_cast<std::uint32_t*>(wpAuxPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uintptr_t*>(wpAuxPtr + tas::addr::kOffModelPrimaryColl)     = colAuxPtr;

    struct MockCollIndex { std::uint8_t pad[0x28]; };
    struct MockCNode     { std::uint8_t pad[0xC0]; };

    MockCollIndex idxAmbient{}, idxLazy0{}, idxLazy7{};
    *reinterpret_cast<std::int32_t*>(idxAmbient.pad + tas::addr::kOffCollIndexLinkId) = -1;
    *reinterpret_cast<std::int32_t*>(idxLazy0.pad   + tas::addr::kOffCollIndexLinkId) = 0;
    *reinterpret_cast<std::int32_t*>(idxLazy7.pad   + tas::addr::kOffCollIndexLinkId) = 7;

    auto initNode = [](MockCNode& n, std::uintptr_t parentColl, const MockCollIndex* ci, std::uint8_t isActive) {
        std::memset(n.pad, 0, sizeof(n.pad));
        *reinterpret_cast<std::uintptr_t*>(n.pad + tas::addr::kOffCNodeParentColl) = parentColl;
        *reinterpret_cast<std::uintptr_t*>(n.pad + tas::addr::kOffCNodeCollIndex)  = ci ? reinterpret_cast<std::uintptr_t>(ci->pad) : 0U;
        *reinterpret_cast<std::uint8_t*>(n.pad + tas::addr::kOffCNodeDestroyReq)   = 0U;
        *reinterpret_cast<std::uint8_t*>(n.pad + tas::addr::kOffCNodeIsActive)     = isActive;
    };
    auto writeHitHist = [](std::uint8_t* colBuf, std::uint32_t k, std::uintptr_t nodePtr, std::uint64_t val8, std::uint32_t val10) {
        std::uint8_t* slot = colBuf + tas::addr::kOffObjColHitHistory +
                             static_cast<std::size_t>(k) * tas::addr::kObjColHitHistoryStride;
        *reinterpret_cast<std::uintptr_t*>(slot + 0x00U) = nodePtr;
        *reinterpret_cast<std::uint64_t*>(slot + 0x08U)  = val8;
        *reinterpret_cast<std::uint32_t*>(slot + 0x10U)  = val10;
    };
    auto isHitHistZero = [](const std::uint8_t* colBuf, std::uint32_t k) -> bool {
        const std::uint8_t* slot = colBuf + tas::addr::kOffObjColHitHistory +
                                   static_cast<std::size_t>(k) * tas::addr::kObjColHitHistoryStride;
        return *reinterpret_cast<const std::uint64_t*>(slot + 0x00U) == 0ULL &&
               *reinterpret_cast<const std::uint64_t*>(slot + 0x08U) == 0ULL &&
               *reinterpret_cast<const std::uint32_t*>(slot + 0x10U) == 0U;
    };

    // Nodes:
    //  uPlayer: nPlAmbient (linkId=-1, inactive -> KEEP), nPlLazy (linkId=7, inactive -> PURGE #1)
    //  wpMain : nWpAmbient (linkId=-1, inactive -> KEEP), nWpActive (linkId=0, isActive=1 -> KEEP),
    //           nWpLazyA (linkId=0, inactive -> PURGE #2), nWpLazyB (linkId=7, inactive -> PURGE #3),
    //           nWpBadParent (parentColl mismatch -> SKIP), nWpNullIdx (collIdx=null -> SKIP)
    //  wpSub  : nSubLazy (linkId=0, inactive -> PURGE #4)
    //  wpAux  : nAuxLazy (linkId=7, inactive -> PURGE #5)
    MockCNode nPlAmbient{}, nPlLazy{};
    MockCNode nWpAmbient{}, nWpActive{}, nWpLazyA{}, nWpLazyB{}, nWpBadParent{}, nWpNullIdx{};
    MockCNode nSubLazy{}, nAuxLazy{};
    initNode(nPlAmbient,   colPlPtr,   &idxAmbient, 0U);
    initNode(nPlLazy,      colPlPtr,   &idxLazy7,   0U);
    initNode(nWpAmbient,   colMainPtr, &idxAmbient, 0U);
    initNode(nWpActive,    colMainPtr, &idxLazy0,   1U);
    initNode(nWpLazyA,     colMainPtr, &idxLazy0,   0U);
    initNode(nWpLazyB,     colMainPtr, &idxLazy7,   0U);
    initNode(nWpBadParent, colPlPtr,   &idxLazy0,   0U); // parent mismatch against colMainPtr!
    initNode(nWpNullIdx,   colMainPtr, nullptr,     0U); // null collIdx!
    initNode(nSubLazy,     colSubPtr,  &idxLazy0,   0U);
    initNode(nAuxLazy,     colAuxPtr,  &idxLazy7,   0U);

    std::uintptr_t arrPl[2]   = { reinterpret_cast<std::uintptr_t>(nPlAmbient.pad), reinterpret_cast<std::uintptr_t>(nPlLazy.pad) };
    std::uintptr_t arrMain[6] = {
        reinterpret_cast<std::uintptr_t>(nWpAmbient.pad), reinterpret_cast<std::uintptr_t>(nWpActive.pad),
        reinterpret_cast<std::uintptr_t>(nWpLazyA.pad),   reinterpret_cast<std::uintptr_t>(nWpLazyB.pad),
        reinterpret_cast<std::uintptr_t>(nWpBadParent.pad), reinterpret_cast<std::uintptr_t>(nWpNullIdx.pad)
    };
    std::uintptr_t arrSub[1]  = { reinterpret_cast<std::uintptr_t>(nSubLazy.pad) };
    std::uintptr_t arrAux[1]  = { reinterpret_cast<std::uintptr_t>(nAuxLazy.pad) };

    auto wireCol = [](std::uintptr_t colP, std::uintptr_t ownerUnit, std::uintptr_t* arr, std::uint32_t cnt) {
        *reinterpret_cast<std::uintptr_t*>(colP + tas::addr::kOffObjColOwnerUnit)   = ownerUnit;
        *reinterpret_cast<std::uint32_t*>(colP + tas::addr::kOffObjCollNodeCount)   = cnt;
        *reinterpret_cast<std::uintptr_t*>(colP + tas::addr::kOffObjCollNodeArray)  = reinterpret_cast<std::uintptr_t>(arr);
    };
    wireCol(colPlPtr,   plPtr,     arrPl,   2U);
    wireCol(colMainPtr, wpMainPtr, arrMain, 6U);
    wireCol(colSubPtr,  wpSubPtr,  arrSub,  1U);
    wireCol(colAuxPtr,  wpAuxPtr,  arrAux,  1U);

    // Populate hit-history slots on colWpMain: slot 0 -> nWpLazyA (CLEAR), slot 5 -> nWpActive (KEEP),
    // slot 15 (+0x55E0, boundary!) -> nWpLazyB (CLEAR), slot 8 -> nWpAmbient (KEEP)
    writeHitHist(colWpMain.data(),  0U, reinterpret_cast<std::uintptr_t>(nWpLazyA.pad),   0x11223344ULL, 99U);
    writeHitHist(colWpMain.data(),  5U, reinterpret_cast<std::uintptr_t>(nWpActive.pad),  0x55667788ULL, 55U);
    writeHitHist(colWpMain.data(),  8U, reinterpret_cast<std::uintptr_t>(nWpAmbient.pad), 0x99AABBCCULL, 88U);
    writeHitHist(colWpMain.data(), 15U, reinterpret_cast<std::uintptr_t>(nWpLazyB.pad),   0xDDEEFF00ULL, 15U);

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\purge26.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\purge26.fp.bin");

    g_capturedLog26.clear();
    g_fakeRngMode     = kMhwRngModeSelective;
    g_fakeEpochResets = 0ULL;
    g_mockBiq         = MockBetterInqState{};
    g_mockBiq.status.ready           = 1U;
    g_mockBiq.status.enabled         = 1U;
    g_mockBiq.status.characterLinked = 1U;
    g_mockBiq.status.startupReady    = 1U;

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
    fakeHost.Log              = &CaptureLog26;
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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 26: Init failed");
    eng.AttachCustomBetterInqForTest(mockBiqApi, 126ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    // Trigger Frame-0 Sync Barrier via mock `record -r`
    EXPECT(eng.StartRecord("purge26", true, 66845U), "Test 26: StartRecord -r failed");
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr); // Executes ExecuteFrame0SyncBarrier -> FlushCmdCtrlAndCameraSEH -> PurgeLazyWeaponAndPlayerCollNodesSEH!

    // 1. Verify exact purged vs untouched nodes across ALL 4 units
    EXPECT(nPlAmbient.pad[tas::addr::kOffCNodeDestroyReq]   == 0U &&
           nWpAmbient.pad[tas::addr::kOffCNodeDestroyReq]   == 0U &&
           nWpActive.pad[tas::addr::kOffCNodeDestroyReq]    == 0U &&
           nWpBadParent.pad[tas::addr::kOffCNodeDestroyReq] == 0U &&
           nWpNullIdx.pad[tas::addr::kOffCNodeDestroyReq]   == 0U,
           "Test 26: Ambient/active/mismatched/null-idx nodes MUST NOT get mDestroyReq=1!");
    EXPECT(nPlLazy.pad[tas::addr::kOffCNodeDestroyReq]      == 1U &&
           nWpLazyA.pad[tas::addr::kOffCNodeDestroyReq]     == 1U &&
           nWpLazyB.pad[tas::addr::kOffCNodeDestroyReq]     == 1U &&
           nSubLazy.pad[tas::addr::kOffCNodeDestroyReq]     == 1U &&
           nAuxLazy.pad[tas::addr::kOffCNodeDestroyReq]     == 1U,
           "Test 26: All 5 inactive lazy attack nodes across uPlayer/wpMain/wpSub/wpAux MUST get mDestroyReq=1! (got %u,%u,%u,%u,%u log=%s)",
           static_cast<unsigned>(nPlLazy.pad[tas::addr::kOffCNodeDestroyReq]),
           static_cast<unsigned>(nWpLazyA.pad[tas::addr::kOffCNodeDestroyReq]),
           static_cast<unsigned>(nWpLazyB.pad[tas::addr::kOffCNodeDestroyReq]),
           static_cast<unsigned>(nSubLazy.pad[tas::addr::kOffCNodeDestroyReq]),
           static_cast<unsigned>(nAuxLazy.pad[tas::addr::kOffCNodeDestroyReq]),
           g_capturedLog26.c_str());

    // 2. Verify hit-history slots 0 & 15 (+0x55E0) cleared, while slots 5 & 8 untouched!
    EXPECT(isHitHistZero(colWpMain.data(), 0U) && isHitHistZero(colWpMain.data(), 15U) &&
           !isHitHistZero(colWpMain.data(), 5U) && !isHitHistZero(colWpMain.data(), 8U),
           "Test 26: Hit-history clear mismatch (slots 0 & 15 must clear, slots 5 & 8 must stay intact)!");

    // 3. Verify Frame-0 log line contains `purgedCollNodes=5`
    EXPECT(g_capturedLog26.find("purgedCollNodes=5") != std::string::npos,
           "Test 26: Expected `purgedCollNodes=5` in Frame-0 log:\n%s", g_capturedLog26.c_str());

    // 4. Negative safety pass: mismatched `cpObjCol + 0x1A8 != unit` and dead `unit` (`aliveFlags == 0`) skipped cleanly!
    EXPECT(eng.Stop(), "Test 26: Stop failed");
    callMainTick(mhMainPtr);
    nSubLazy.pad[tas::addr::kOffCNodeDestroyReq] = 0U;
    nAuxLazy.pad[tas::addr::kOffCNodeDestroyReq] = 0U;
    *reinterpret_cast<std::uintptr_t*>(colSubPtr + tas::addr::kOffObjColOwnerUnit) = plPtr; // bogus owner mismatch!
    *reinterpret_cast<std::uint32_t*>(wpAuxPtr + tas::addr::kOffUnitAliveFlags)    = 0U;    // dead unit!
    g_capturedLog26.clear();

    EXPECT(eng.StartRecord("purge26", true, 66845U), "Test 26(neg): StartRecord -r failed");
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMainTick(mhMainPtr);
    g_mockBiq.status.loading      = 0U;
    g_mockBiq.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    callCmdUpdate(cmdCtrlPtr);
    callMainTick(mhMainPtr);

    EXPECT(nSubLazy.pad[tas::addr::kOffCNodeDestroyReq] == 0U &&
           nAuxLazy.pad[tas::addr::kOffCNodeDestroyReq] == 0U &&
           g_capturedLog26.find("purgedCollNodes=0") != std::string::npos,
           "Test 26(neg): Mismatched cpObjCol owner or dead unit MUST be skipped (log=%s)!", g_capturedLog26.c_str());

    eng.Shutdown();
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\purge26.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\purge26.fp.bin");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp\\tas");
    ::RemoveDirectoryA("build\\test_tas_engine_tmp");
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] #268/#269 Frame-0 PurgeLazyWeaponAndPlayerCollNodesSEH (mDestroyReq=1 GC, hit-history +0x5400..+0x55E0 clear, guards) verified!\n");
    return true;
}

// ---- Test 27: #282 `.mtas` `[rng]` + `| `-prefixed `[thk_preset_body]` + `thk_custom_cmd` + `sweetspot_mode` ----
bool Test_MtasRngThkPresetBodyAndSweetspotRoundTrip() {
    tas::PagedFrameBuffer srcFrames;
    for (int i = 0; i < 4; ++i) {
        tas::TasFrame f{};
        f.flags      = static_cast<std::uint8_t>(tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1);
        f.pad[0].on  = (i == 1) ? tas::kPadBitY : 0U;
        f.pad[0].trg = (i == 1) ? tas::kPadBitY : 0U;
        f.pad[1]     = f.pad[0];
        EXPECT(srcFrames.pushBack(f), "Test 27: pushBack failed");
    }

    const std::string bodyWithTrailingLf =
        "# Fatalis P1 Nasty preset\n"
        "[meta]\n"
        "name = \"fatalis_p1_nasty\"\n"
        "\n"
        "[context]\n"
        "  monster = 0x65\n"
        "  # nested comment with | pipe and = sign\n"
        "\n"
        "[rule]\n"
        "tag = p1_cone\n"
        "force = 0x123\n";

    tas::TasTapeMeta srcMeta{};
    srcMeta.questId            = 66845U;
    srcMeta.rngMasterSeed      = 0x123456789ABCDEF0ULL;
    srcMeta.rngThkPreset       = "fatalis_p1_nasty";
    srcMeta.rngThkPresetSha256 = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    srcMeta.rngThkDisabledTags = "p1_cone,p2_fly";
    srcMeta.rngThkCustomCmds   = { "rule add 0x65 any 123 1", "seq 0x65 10,20,30" };
    srcMeta.rngThkPresetBody   = bodyWithTrailingLf;
    srcMeta.rngCritMode        = "mv_tier 40 90 delta=+10,+20,+30";
    srcMeta.rngCritRate        = "85";
    srcMeta.rngSweetspotMode   = "seq 101 hold";

    const std::vector<tas::TasTapeMarker> srcMarkers = {
        { 0U, "camp_start" },
        { 2U, "cone_bait" }
    };

    std::string mtasText, err;
    EXPECT(tas::SerializeTapeMtas(srcFrames, srcMeta, srcMarkers, mtasText, &err),
           "Test 27: SerializeTapeMtas failed: %s", err.c_str());

    // Confirm `[thk_preset_body]` exists, lines are `| ` prefixed, and nested `[meta]` is NOT bare
    EXPECT(mtasText.find("\n[thk_preset_body]\n") != std::string::npos,
           "Test 27: Missing [thk_preset_body] section!");
    EXPECT(mtasText.find("\n| [meta]\n") != std::string::npos &&
           mtasText.find("\n| [context]\n") != std::string::npos &&
           mtasText.find("\n| [rule]\n") != std::string::npos &&
           mtasText.find("\n|\n") != std::string::npos,
           "Test 27: Expected `| `-prefixed nested headers and `|` blank line in [thk_preset_body]!");
    EXPECT(mtasText.find("thk_custom_cmd = \"rule add 0x65 any 123 1\"") != std::string::npos &&
           mtasText.find("thk_custom_cmd = \"seq 0x65 10,20,30\"") != std::string::npos &&
           mtasText.find("sweetspot_mode = \"seq 101 hold\"") != std::string::npos,
           "Test 27: Missing thk_custom_cmd or sweetspot_mode in [rng]!");

    tas::PagedFrameBuffer parsedFrames;
    tas::TasTapeMeta parsedMeta{};
    std::vector<tas::TasTapeMarker> parsedMarkers;
    EXPECT(tas::ParseTapeMtas(mtasText, parsedFrames, parsedMeta, parsedMarkers, &err),
           "Test 27: ParseTapeMtas failed: %s", err.c_str());

    EXPECT(parsedMeta.rngMasterSeed == srcMeta.rngMasterSeed &&
           parsedMeta.rngThkPreset == srcMeta.rngThkPreset &&
           parsedMeta.rngThkPresetSha256 == srcMeta.rngThkPresetSha256 &&
           parsedMeta.rngThkDisabledTags == srcMeta.rngThkDisabledTags &&
           parsedMeta.rngThkCustomCmds == srcMeta.rngThkCustomCmds &&
           parsedMeta.rngThkPresetBody == bodyWithTrailingLf &&
           parsedMeta.rngCritMode == srcMeta.rngCritMode &&
           parsedMeta.rngCritRate == srcMeta.rngCritRate &&
           parsedMeta.rngSweetspotMode == srcMeta.rngSweetspotMode,
           "Test 27: Round-trip [rng] / [thk_preset_body] mismatch! (bodyLen=%zu vs %zu)",
           parsedMeta.rngThkPresetBody.size(), bodyWithTrailingLf.size());
    EXPECT(parsedFrames.size() == 4U && parsedMarkers.size() == 2U &&
           parsedMarkers[1].frame == 2U && parsedMarkers[1].name == "cone_bait",
           "Test 27: [markers]/[inputs] corrupted after [thk_preset_body]!");

    // Also test preset body WITHOUT trailing newline (bit-exact preservation!)
    srcMeta.rngThkPresetBody = "[meta]\nname = no_trailing_nl";
    mtasText.clear();
    EXPECT(tas::SerializeTapeMtas(srcFrames, srcMeta, srcMarkers, mtasText, &err) &&
           tas::ParseTapeMtas(mtasText, parsedFrames, parsedMeta, parsedMarkers, &err) &&
           parsedMeta.rngThkPresetBody == srcMeta.rngThkPresetBody,
           "Test 27: Non-trailing-LF [thk_preset_body] round-trip mismatch!");

    // Legacy `.mtas` backward-compatibility (no thk_custom_cmd, no sweetspot_mode, no [thk_preset_body])
    const std::string legacyMtas =
        "[meta]\n"
        "format_version = 1\n"
        "quest_id = 66845\n"
        "fps = 60.0000\n"
        "\n"
        "[rng]\n"
        "master_seed = 0x0000000000000042\n"
        "thk_preset = \"\"\n"
        "crit_mode = \"\"\n"
        "crit_rate = \"auto\"\n"
        "\n"
        "[inputs]\n"
        "    2 | NONE             | L(0,0)             | =          | =\n";
    EXPECT(tas::ParseTapeMtas(legacyMtas, parsedFrames, parsedMeta, parsedMarkers, &err),
           "Test 27: Legacy .mtas parse failed: %s", err.c_str());
    EXPECT(parsedFrames.size() == 2U &&
           parsedMeta.rngThkPreset.empty() &&
           parsedMeta.rngThkPresetBody.empty() &&
           parsedMeta.rngThkCustomCmds.empty() &&
           parsedMeta.rngSweetspotMode == "vanilla",
           "Test 27: Legacy .mtas defaults mismatch!");

    // Re-serializing legacy/vanilla meta omits `[thk_preset_body]` and `sweetspot_mode`
    std::string legacyReserialized;
    EXPECT(tas::SerializeTapeMtas(parsedFrames, parsedMeta, parsedMarkers, legacyReserialized, &err),
           "Test 27: Re-serialize legacy meta failed");
    EXPECT(legacyReserialized.find("[thk_preset_body]") == std::string::npos &&
           legacyReserialized.find("sweetspot_mode") == std::string::npos &&
           legacyReserialized.find("thk_custom_cmd") == std::string::npos,
           "Test 27: Vanilla/empty meta must omit [thk_preset_body], sweetspot_mode, thk_custom_cmd!");

    std::printf("[PASS] #282 `.mtas` [rng] + `| `-prefixed [thk_preset_body] + thk_custom_cmd + sweetspot_mode round-trip & legacy compat verified!\n");
    return true;
}

// ---- Test 28: #282 Sweetspot Config Parser/Formatter & Deterministic Tie-Break Selector ----
bool Test_SweetspotParserAndSelector() {
    tas::SweetspotConfig cfg{};
    std::string err;

    // Canonical parse & format round-trips
    EXPECT(tas::ParseSweetspotModeSpec("", cfg, &err) && cfg.mode == tas::SweetspotMode::Vanilla &&
           tas::FormatSweetspotModeSpec(cfg) == "vanilla", "Test 28: empty -> vanilla failed");
    EXPECT(tas::ParseSweetspotModeSpec("off", cfg, &err) && cfg.mode == tas::SweetspotMode::Vanilla,
           "Test 28: off -> vanilla failed");
    EXPECT(tas::ParseSweetspotModeSpec("default", cfg, &err) && cfg.mode == tas::SweetspotMode::Vanilla,
           "Test 28: default -> vanilla failed");
    EXPECT(tas::ParseSweetspotModeSpec("always", cfg, &err) && cfg.mode == tas::SweetspotMode::Always &&
           tas::FormatSweetspotModeSpec(cfg) == "always", "Test 28: always failed");
    EXPECT(tas::ParseSweetspotModeSpec("sweet", cfg, &err) && cfg.mode == tas::SweetspotMode::Always,
           "Test 28: sweet alias failed");
    EXPECT(tas::ParseSweetspotModeSpec("never", cfg, &err) && cfg.mode == tas::SweetspotMode::Never &&
           tas::FormatSweetspotModeSpec(cfg) == "never", "Test 28: never failed");
    EXPECT(tas::ParseSweetspotModeSpec("normal", cfg, &err) && cfg.mode == tas::SweetspotMode::Never,
           "Test 28: normal alias failed");
    EXPECT(tas::ParseSweetspotModeSpec("seq 101", cfg, &err) &&
           tas::FormatSweetspotModeSpec(cfg) == "seq 101 loop", "Test 28: seq default loop failed");
    EXPECT(tas::ParseSweetspotModeSpec("seq sNn hold", cfg, &err) &&
           tas::FormatSweetspotModeSpec(cfg) == "seq 100 hold", "Test 28: seq hold failed");
    EXPECT(tas::ParseSweetspotModeSpec("seq 10 vanilla", cfg, &err) &&
           tas::FormatSweetspotModeSpec(cfg) == "seq 10 vanilla", "Test 28: seq vanilla failed");
    EXPECT(tas::ParseSweetspotModeSpec("rate 75%", cfg, &err) && cfg.ratePct == 75U &&
           tas::FormatSweetspotModeSpec(cfg) == "rate 75", "Test 28: rate 75%% failed");
    EXPECT(tas::ParseSweetspotModeSpec("rate 0", cfg, &err) && cfg.ratePct == 0U, "Test 28: rate 0 failed");
    EXPECT(tas::ParseSweetspotModeSpec("rate 100", cfg, &err) && cfg.ratePct == 100U, "Test 28: rate 100 failed");

    // Invalid specs rejected
    EXPECT(!tas::ParseSweetspotModeSpec("seq", cfg, &err) &&
           !tas::ParseSweetspotModeSpec("seq 102", cfg, &err) &&
           !tas::ParseSweetspotModeSpec("seq 10 bogus", cfg, &err) &&
           !tas::ParseSweetspotModeSpec("rate 101", cfg, &err) &&
           !tas::ParseSweetspotModeSpec("rate -1", cfg, &err) &&
           !tas::ParseSweetspotModeSpec("always extra", cfg, &err) &&
           !tas::ParseSweetspotModeSpec("unknown_mode", cfg, &err),
           "Test 28: Invalid sweetspot specs must be rejected!");

    const std::uint32_t sweetSlots[2]  = { 1U, 3U };
    const std::uint32_t normalSlots[2] = { 0U, 2U };
    tas::SweetspotStats st{};
    std::uint32_t chosen = 99U;

    // Strict fairness: pure-sweet or pure-normal tie-groups MUST passthrough without touching stats!
    EXPECT(tas::ParseSweetspotModeSpec("always", cfg, &err), "Test 28: parse always");
    EXPECT(!tas::SelectSweetspotSlot(cfg, sweetSlots, 2U, normalSlots, 0U, st, nullptr, nullptr, chosen) &&
           !tas::SelectSweetspotSlot(cfg, sweetSlots, 0U, normalSlots, 2U, st, nullptr, nullptr, chosen) &&
           st.mixedTieBreaks == 0ULL && st.sweetWins == 0ULL && st.normalWins == 0ULL,
           "Test 28: Pure-sweet or pure-normal tie-break MUST passthrough!");

    // Vanilla on mixed group MUST passthrough without touching stats
    EXPECT(tas::ParseSweetspotModeSpec("vanilla", cfg, &err), "Test 28: parse vanilla");
    EXPECT(!tas::SelectSweetspotSlot(cfg, sweetSlots, 1U, normalSlots, 1U, st, nullptr, nullptr, chosen) &&
           st.mixedTieBreaks == 0ULL, "Test 28: Vanilla must passthrough!");

    // Always & Never with deterministic draw sequence
    struct MockSeqDraw {
        const std::uint32_t* vals;
        std::size_t          cnt;
        std::size_t          idx;
        static std::uint32_t Draw(void* p) noexcept {
            auto* m = static_cast<MockSeqDraw*>(p);
            return (m && m->cnt > 0U) ? m->vals[(m->idx++) % m->cnt] : 0U;
        }
    };
    const std::uint32_t subDraws[] = { 0U, 1U };
    MockSeqDraw md{ subDraws, 2U, 0U };

    EXPECT(tas::ParseSweetspotModeSpec("always", cfg, &err), "Test 28: parse always");
    EXPECT(tas::SelectSweetspotSlot(cfg, sweetSlots, 2U, normalSlots, 2U, st, &MockSeqDraw::Draw, &md, chosen) &&
           chosen == 1U, "Test 28: always draw 0 -> slot 1");
    EXPECT(tas::SelectSweetspotSlot(cfg, sweetSlots, 2U, normalSlots, 2U, st, &MockSeqDraw::Draw, &md, chosen) &&
           chosen == 3U && st.mixedTieBreaks == 2ULL && st.sweetWins == 2ULL && st.normalWins == 0ULL,
           "Test 28: always draw 1 -> slot 3");

    EXPECT(tas::ParseSweetspotModeSpec("never", cfg, &err), "Test 28: parse never");
    md.idx = 0U;
    EXPECT(tas::SelectSweetspotSlot(cfg, sweetSlots, 1U, normalSlots, 2U, st, &MockSeqDraw::Draw, &md, chosen) &&
           chosen == 0U, "Test 28: never draw 0 -> slot 0");
    EXPECT(tas::SelectSweetspotSlot(cfg, sweetSlots, 1U, normalSlots, 2U, st, &MockSeqDraw::Draw, &md, chosen) &&
           chosen == 2U && st.mixedTieBreaks == 4ULL && st.normalWins == 2ULL,
           "Test 28: never draw 1 -> slot 2");

    // Seq loop / hold / vanilla
    auto runSeq = [&](const char* spec, int expect[4]) -> bool {
        tas::SweetspotConfig c{};
        tas::SweetspotStats s{};
        if (!tas::ParseSweetspotModeSpec(spec, c, nullptr)) return false;
        for (int i = 0; i < 4; ++i) {
            std::uint32_t out = 99U;
            const bool steered = tas::SelectSweetspotSlot(c, sweetSlots, 1U, normalSlots, 1U, s, nullptr, nullptr, out);
            const int got = !steered ? -1 : (out == sweetSlots[0] ? 1 : 0);
            if (got != expect[i]) return false;
        }
        return true;
    };
    int expLoop[4]    = { 1, 0, 1, 0 };
    int expHold[4]    = { 1, 0, 0, 0 };
    int expVanilla[4] = { 1, 0, -1, -1 };
    EXPECT(runSeq("seq 10 loop", expLoop) &&
           runSeq("seq 10 hold", expHold) &&
           runSeq("seq 10 vanilla", expVanilla),
           "Test 28: seq loop/hold/vanilla behavior mismatch!");

    // Rate mode: 30% with draws {0, 29, 30, 99} -> S, S, N, N
    const std::uint32_t rateDraws[] = { 0U, 29U, 30U, 99U };
    MockSeqDraw rmd{ rateDraws, 4U, 0U };
    tas::SweetspotStats rst{};
    EXPECT(tas::ParseSweetspotModeSpec("rate 30", cfg, &err), "Test 28: parse rate 30");
    const bool expectSweet[4] = { true, true, false, false };
    for (int i = 0; i < 4; ++i) {
        EXPECT(tas::SelectSweetspotSlot(cfg, sweetSlots, 1U, normalSlots, 1U, rst, &MockSeqDraw::Draw, &rmd, chosen) &&
               chosen == (expectSweet[i] ? sweetSlots[0] : normalSlots[0]),
               "Test 28: rate 30 step %d mismatch (chosen=%u)", i, chosen);
    }
    EXPECT(rst.mixedTieBreaks == 4ULL && rst.sweetWins == 2ULL && rst.normalWins == 2ULL,
           "Test 28: rate 30 stats mismatch!");

    std::printf("[PASS] #282 Sweetspot parser/formatter & deterministic tie-break selector (all modes + fairness guards) verified!\n");
    return true;
}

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
        { 1U, { 0xC3 } }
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

// ---- Test 30: #282 Mock `mhw.thk` / `mhw.crit` Services: Record Capture -> Play Apply -> Legacy Reset -> Stop Restore ----
struct MockThkCritState30 {
    std::uint64_t thkDecisions = 0ULL;
    std::string   thkPreset;
    std::string   thkSha;
    std::string   thkDisabledTags;
    std::string   thkBody;
    std::string   thkCustomCmds;
    std::uint32_t thkApplyCalls = 0U;
    std::string   diskLoadPresetName;
    std::string   diskLoadReturnSha;

    std::uint64_t critHits = 0ULL;
    std::string   critMode = "vanilla";
    std::string   critRate = "auto";
    std::uint32_t critApplyCalls = 0U;

    std::vector<std::string> asyncChats;
};
MockThkCritState30 g_mockSvc30{};

std::uint64_t __fastcall MockThk_GetTotalDecisions30() { return g_mockSvc30.thkDecisions; }
bool __fastcall MockThk_GetConfigSnapshot30(
    char* outName, std::size_t nameCap,
    char* outSha, std::size_t shaCap,
    char* outTags, std::size_t tagsCap,
    char* outBody, std::size_t bodyCap, std::size_t* outBodyNeed,
    char* outCmds, std::size_t cmdsCap, std::size_t* outCmdsNeed) {
    auto copyStr = [](const std::string& src, char* dst, std::size_t cap, std::size_t* need) -> bool {
        if (need) *need = src.empty() ? 0U : (src.size() + 1U);
        if (!dst) return true;
        if (cap == 0U) return false;
        const std::size_t n = (src.size() < cap - 1U) ? src.size() : (cap - 1U);
        if (n > 0U) std::memcpy(dst, src.data(), n);
        dst[n] = '\0';
        return (src.size() + 1U) <= cap;
    };
    bool ok = true;
    ok &= copyStr(g_mockSvc30.thkPreset,       outName, nameCap, nullptr);
    ok &= copyStr(g_mockSvc30.thkSha,          outSha,  shaCap,  nullptr);
    ok &= copyStr(g_mockSvc30.thkDisabledTags, outTags, tagsCap, nullptr);
    ok &= copyStr(g_mockSvc30.thkBody,         outBody, bodyCap, outBodyNeed);
    ok &= copyStr(g_mockSvc30.thkCustomCmds,   outCmds, cmdsCap, outCmdsNeed);
    return ok;
}
bool __fastcall MockThk_ApplyConfig30(
    const char* presetName,
    const char* presetBodyOrNull,
    const char* disabledTagsCsvOrNull,
    const char* customCmdsOrNull,
    char* outErr, std::size_t errCap) {
    if (outErr && errCap > 0U) outErr[0] = '\0';
    ++g_mockSvc30.thkApplyCalls;
    g_mockSvc30.thkDecisions    = 0ULL;
    g_mockSvc30.thkPreset       = presetName ? presetName : "";
    g_mockSvc30.thkBody         = presetBodyOrNull ? presetBodyOrNull : "";
    g_mockSvc30.thkDisabledTags = disabledTagsCsvOrNull ? disabledTagsCsvOrNull : "";
    g_mockSvc30.thkCustomCmds   = customCmdsOrNull ? customCmdsOrNull : "";
    if (!g_mockSvc30.thkBody.empty()) {
        g_mockSvc30.thkSha = "1111111111111111111111111111111111111111111111111111111111111111";
    } else if (!g_mockSvc30.thkPreset.empty() && g_mockSvc30.thkPreset == g_mockSvc30.diskLoadPresetName) {
        g_mockSvc30.thkSha = g_mockSvc30.diskLoadReturnSha;
    } else {
        g_mockSvc30.thkSha.clear();
    }
    return true;
}

std::uint64_t __fastcall MockCrit_GetTotalHits30() { return g_mockSvc30.critHits; }
bool __fastcall MockCrit_GetConfigSnapshot30(char* outMode, std::size_t modeCap, char* outRate, std::size_t rateCap) {
    if (outMode && modeCap > 0U) {
        std::snprintf(outMode, modeCap, "%s", g_mockSvc30.critMode.c_str());
    }
    if (outRate && rateCap > 0U) {
        std::snprintf(outRate, rateCap, "%s", g_mockSvc30.critRate.c_str());
    }
    return true;
}
bool __fastcall MockCrit_ApplyConfig30(const char* modeCmd, const char* rateStr, char* outErr, std::size_t errCap) {
    if (outErr && errCap > 0U) outErr[0] = '\0';
    ++g_mockSvc30.critApplyCalls;
    g_mockSvc30.critHits = 0ULL;
    g_mockSvc30.critMode = (modeCmd && modeCmd[0] != '\0') ? modeCmd : "vanilla";
    g_mockSvc30.critRate = (rateStr && rateStr[0] != '\0') ? rateStr : "auto";
    return true;
}

MhwThkServiceApi  g_mockThkApi30{ sizeof(MhwThkServiceApi),  kMhwThkApiVersion,  &MockThk_GetTotalDecisions30, &MockThk_GetConfigSnapshot30, &MockThk_ApplyConfig30 };
MhwCritServiceApi g_mockCritApi30{ sizeof(MhwCritServiceApi), kMhwCritApiVersion, &MockCrit_GetTotalHits30,    &MockCrit_GetConfigSnapshot30, &MockCrit_ApplyConfig30 };

MhwRngServiceLease __fastcall Fake_AcquireService30(const char* name, std::uint32_t minVer, MhwRngServiceInfo* outInfo) {
    if (!name || !outInfo) return kMhwRngInvalidLease;
    if (std::strcmp(name, kMhwThkServiceName) == 0 && minVer <= kMhwThkApiVersion) {
        outInfo->structSize = sizeof(MhwRngServiceInfo);
        outInfo->version    = kMhwThkApiVersion;
        outInfo->ownerId    = 2U;
        outInfo->name       = kMhwThkServiceName;
        outInfo->apiTable   = &g_mockThkApi30;
        return 301ULL;
    }
    if (std::strcmp(name, kMhwCritServiceName) == 0 && minVer <= kMhwCritApiVersion) {
        outInfo->structSize = sizeof(MhwRngServiceInfo);
        outInfo->version    = kMhwCritApiVersion;
        outInfo->ownerId    = 3U;
        outInfo->name       = kMhwCritServiceName;
        outInfo->apiTable   = &g_mockCritApi30;
        return 302ULL;
    }
    return kMhwRngInvalidLease;
}
void __fastcall Fake_ReleaseService30(MhwRngServiceLease /*lease*/) {}

void __cdecl CaptureChatPrintfAsync30(const char* fmt, ...) {
    char buf[1024]{};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    g_mockSvc30.asyncChats.emplace_back(buf);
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
        { 1U, { 0xC3 } }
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

// ---- Test 33: Real Win32 64KB Seqlock SHM + Overlapped Named Pipe RPC Round-Trip ----
bool Test_IpcShmAndNamedPipeRoundTrip() {
    std::printf("[TEST 33] Real Win32 64KB Seqlock SHM + Overlapped Named Pipe RPC...\n");

    struct MockRpcTarget {
        std::vector<tas::TasFrame> frames;
        std::uint64_t              editGen = 1ULL;
        std::uint32_t              rpcCount = 0U;
    } target{};

    auto dispatch = [](tas::TasIpcRpcInvocation& inv, void* ctx) noexcept {
        auto* t = static_cast<MockRpcTarget*>(ctx);
        ++t->rpcCount;
        if (inv.op == tas::TasIpcOp::SetFramesRange && inv.reqPayload.size() >= sizeof(tas::TasIpcFramesRangeReq)) {
            tas::TasIpcFramesRangeReq req{};
            std::memcpy(&req, inv.reqPayload.data(), sizeof(req));
            const std::size_t need = sizeof(req) + static_cast<std::size_t>(req.count) * sizeof(tas::TasFrame);
            if (inv.reqPayload.size() >= need) {
                const auto* src = reinterpret_cast<const tas::TasFrame*>(inv.reqPayload.data() + sizeof(req));
                if (req.startFrame + req.count > t->frames.size()) {
                    t->frames.resize(req.startFrame + req.count);
                }
                for (std::uint32_t i = 0U; i < req.count; ++i) {
                    t->frames[req.startFrame + i] = src[i];
                }
                ++t->editGen;
                inv.respHeader.status      = static_cast<std::int32_t>(tas::TasIpcStatus::Ok);
                inv.respHeader.tapeEditGen = t->editGen;
                inv.respHeader.totalFrames = static_cast<std::uint32_t>(t->frames.size());
                std::snprintf(inv.respHeader.message, sizeof(inv.respHeader.message), "set ok");
                return;
            }
        } else if (inv.op == tas::TasIpcOp::GetFramesRange && inv.reqPayload.size() >= sizeof(tas::TasIpcFramesRangeReq)) {
            tas::TasIpcFramesRangeReq req{};
            std::memcpy(&req, inv.reqPayload.data(), sizeof(req));
            const std::uint32_t n = (req.startFrame < t->frames.size())
                ? (std::min<std::uint32_t>(req.count, static_cast<std::uint32_t>(t->frames.size()) - req.startFrame))
                : 0U;
            inv.respData.resize(static_cast<std::size_t>(n) * sizeof(tas::TasFrame));
            if (n > 0U) {
                std::memcpy(inv.respData.data(), t->frames.data() + req.startFrame, inv.respData.size());
            }
            inv.respHeader.status      = static_cast<std::int32_t>(tas::TasIpcStatus::Ok);
            inv.respHeader.tapeEditGen = t->editGen;
            inv.respHeader.totalFrames = static_cast<std::uint32_t>(t->frames.size());
            std::snprintf(inv.respHeader.message, sizeof(inv.respHeader.message), "get ok");
            return;
        }
        inv.respHeader.status = static_cast<std::int32_t>(tas::TasIpcStatus::UnsupportedOp);
    };

    const std::uint32_t pid = static_cast<std::uint32_t>(::GetCurrentProcessId());
    tas::TasIpcServer srv;
    EXPECT(srv.Start(pid, dispatch, &target, "ut33"), "Test 33: TasIpcServer::Start failed");

    // 1. Verify 64KB Seqlock SHM publish + read
    tas::TasShmBody pub{};
    pub.pid = pid;
    pub.curFrame = 42U;
    pub.totalFrames = 100U;
    pub.flags = tas::kShmFlagPaused | tas::kShmFlagHasTelemetry;
    pub.telemetry.hasFatalis = 1U;
    pub.telemetry.emCurHp = 54321.0f;
    pub.fpRing[0].frame = 41U;
    pub.fpRing[0].stateHash32 = 0x12345678U;
    pub.fpRingWriteCount = 1ULL;
    std::snprintf(pub.tapeName, sizeof(pub.tapeName), "ut33_tape");
    srv.PublishShm(pub);

    HANDLE hMap = ::OpenFileMappingA(FILE_MAP_READ, FALSE, srv.ShmName().c_str());
    EXPECT(hMap != nullptr, "Test 33: OpenFileMappingA failed");
    const auto* shm = static_cast<const tas::TasShmLayout*>(::MapViewOfFile(hMap, FILE_MAP_READ, 0U, 0U, tas::kTasShmSize));
    EXPECT(shm != nullptr, "Test 33: MapViewOfFile failed");
    tas::TasShmBody got{};
    EXPECT(tas::TasIpcServer::ReadShmSeqlock(shm, got), "Test 33: ReadShmSeqlock failed");
    EXPECT(got.curFrame == 42U && got.totalFrames == 100U &&
           got.telemetry.emCurHp == 54321.0f &&
           got.fpRing[0].stateHash32 == 0x12345678U &&
           std::strcmp(got.tapeName, "ut33_tape") == 0,
           "Test 33: SHM snapshot content mismatch");
    ::UnmapViewOfFile(shm);
    ::CloseHandle(hMap);

    // 2. Real Win32 Named Pipe client thread sending Ping + SetFramesRange + GetFramesRange
    struct ClientCtx {
        std::string pipeName;
        bool        ok = false;
    } cctx{ srv.PipeName(), false };

    auto clientThreadFn = [](void* p) -> DWORD {
        auto* c = static_cast<ClientCtx*>(p);
        HANDLE hp = INVALID_HANDLE_VALUE;
        for (int tries = 0; tries < 50; ++tries) {
            hp = ::CreateFileA(c->pipeName.c_str(), GENERIC_READ | GENERIC_WRITE, 0U, nullptr, OPEN_EXISTING, 0U, nullptr);
            if (hp != INVALID_HANDLE_VALUE) break;
            ::Sleep(10);
        }
        if (hp == INVALID_HANDLE_VALUE) return 1U;

        auto roundTrip = [&](tas::TasIpcOp op, std::uint32_t reqId,
                             const void* payload, std::uint32_t payloadSz,
                             tas::TasIpcRespHeader& outResp,
                             std::vector<std::uint8_t>& outData) -> bool {
            tas::TasIpcMsgHeader h{};
            h.magic = tas::kTasIpcMagic;
            h.version = tas::kTasIpcVersion;
            h.op = static_cast<std::uint16_t>(op);
            h.reqId = reqId;
            h.payloadSize = payloadSz;
            DWORD wr = 0U;
            if (!::WriteFile(hp, &h, sizeof(h), &wr, nullptr) || wr != sizeof(h)) return false;
            if (payloadSz > 0U && (!::WriteFile(hp, payload, payloadSz, &wr, nullptr) || wr != payloadSz)) return false;

            tas::TasIpcMsgHeader rh{};
            DWORD rd = 0U;
            if (!::ReadFile(hp, &rh, sizeof(rh), &rd, nullptr) || rd != sizeof(rh)) return false;
            if (rh.magic != tas::kTasIpcMagic || rh.op != static_cast<std::uint16_t>(tas::TasIpcOp::Response) ||
                rh.reqId != reqId || rh.payloadSize < sizeof(tas::TasIpcRespHeader)) return false;
            if (!::ReadFile(hp, &outResp, sizeof(outResp), &rd, nullptr) || rd != sizeof(outResp)) return false;
            const std::size_t extra = rh.payloadSize - sizeof(outResp);
            outData.resize(extra);
            if (extra > 0U && (!::ReadFile(hp, outData.data(), static_cast<DWORD>(extra), &rd, nullptr) || rd != extra)) return false;
            return true;
        };

        tas::TasIpcRespHeader resp{};
        std::vector<std::uint8_t> data;
        // Ping (handled directly on pipe thread without waiting on main thread!)
        if (!roundTrip(tas::TasIpcOp::Ping, 1U, nullptr, 0U, resp, data) ||
            resp.status != static_cast<std::int32_t>(tas::TasIpcStatus::Ok) ||
            std::strcmp(resp.message, "pong") != 0) {
            ::CloseHandle(hp);
            return 2U;
        }
        // SetFramesRange (2 frames at 0)
        std::vector<std::uint8_t> setBuf(sizeof(tas::TasIpcFramesRangeReq) + 2U * sizeof(tas::TasFrame), 0U);
        tas::TasIpcFramesRangeReq sr{ 0U, 2U };
        std::memcpy(setBuf.data(), &sr, sizeof(sr));
        tas::TasFrame f[2]{};
        f[0].pad[0].on = tas::kPadBitY;
        f[1].pad[0].on = tas::kPadBitB;
        f[1].camYaw    = 123.5f;
        std::memcpy(setBuf.data() + sizeof(sr), f, sizeof(f));
        if (!roundTrip(tas::TasIpcOp::SetFramesRange, 2U, setBuf.data(), static_cast<std::uint32_t>(setBuf.size()), resp, data) ||
            resp.status != static_cast<std::int32_t>(tas::TasIpcStatus::Ok) ||
            resp.totalFrames != 2U || resp.tapeEditGen != 2ULL) {
            ::CloseHandle(hp);
            return 3U;
        }
        // GetFramesRange (read back)
        tas::TasIpcFramesRangeReq gr{ 0U, 2U };
        if (!roundTrip(tas::TasIpcOp::GetFramesRange, 3U, &gr, sizeof(gr), resp, data) ||
            resp.status != static_cast<std::int32_t>(tas::TasIpcStatus::Ok) ||
            data.size() != 2U * sizeof(tas::TasFrame)) {
            ::CloseHandle(hp);
            return 4U;
        }
        tas::TasFrame gotF[2]{};
        std::memcpy(gotF, data.data(), sizeof(gotF));
        if (gotF[0].pad[0].on != tas::kPadBitY || gotF[1].pad[0].on != tas::kPadBitB || gotF[1].camYaw != 123.5f) {
            ::CloseHandle(hp);
            return 5U;
        }
        ::CloseHandle(hp);
        c->ok = true;
        return 0U;
    };

    HANDLE hCli = ::CreateThread(nullptr, 0U, clientThreadFn, &cctx, 0U, nullptr);
    EXPECT(hCli != nullptr, "Test 33: CreateThread failed");
    const std::uint64_t tStart = ::GetTickCount64();
    while (::WaitForSingleObject(hCli, 5U) == WAIT_TIMEOUT && (::GetTickCount64() - tStart) < 3000ULL) {
        (void)srv.PumpMainThreadRpc();
    }
    DWORD cliRc = 99U;
    ::GetExitCodeThread(hCli, &cliRc);
    ::CloseHandle(hCli);
    EXPECT(cliRc == 0U && cctx.ok && target.rpcCount == 2U,
           "Test 33: Named Pipe RPC client failed (rc=%lu, ok=%d, rpcCount=%u)",
           static_cast<unsigned long>(cliRc), cctx.ok ? 1 : 0, target.rpcCount);

    // 3. Clean fast shutdown (< 1000ms)
    const std::uint64_t stop0 = ::GetTickCount64();
    srv.Stop();
    const std::uint64_t stopMs = ::GetTickCount64() - stop0;
    EXPECT(!srv.IsRunning() && stopMs < 1000ULL, "Test 33: Stop took too long (%llu ms)",
           static_cast<unsigned long long>(stopMs));

    std::printf("[PASS] Win32 64KB Seqlock SHM + Overlapped Named Pipe RPC round-trip & clean shutdown (%llums) verified!\n",
                static_cast<unsigned long long>(stopMs));
    return true;
}

// ---- Test 34: End-to-End `StudioIpcClient` <-> Live `TasEngine` Dual-Channel IPC Round-Trip ----
bool Test_StudioIpcClientFullRoundTrip() {
    std::printf("[TEST 34] End-to-End StudioIpcClient <-> Live TasEngine IPC Round-Trip...\n");

    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 34: VirtualAlloc reserve failed");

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
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 34: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
        ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 32U);
    }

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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 34: TasEngine::Init failed");
    std::uint64_t tickSeq = 1ULL;
    eng.OnHostMainThreadTick(tickSeq); // Initial SHM publish

    const std::uint32_t pid = static_cast<std::uint32_t>(::GetCurrentProcessId());
    struct StudioClientOutcome {
        std::uint32_t pid = 0U;
        int           failStep = 0;
        std::string   err;
    } out{ pid, 0, "" };

    std::atomic<bool> cliDone{ false };
    std::thread cliThread([&]() {
        struct DoneGuard {
            std::atomic<bool>& flag;
            ~DoneGuard() { flag.store(true, std::memory_order_release); }
        } guard{ cliDone };
        studio::StudioIpcClient cli;
        if (!cli.Connect(out.pid)) {
            out.failStep = 1;
            out.err = cli.LastError();
            return;
        }
        tas::TasIpcInfoData info{};
        if (!cli.GetInfo(info) || info.pid != out.pid || info.frameStructSize != sizeof(tas::TasFrame)) {
            out.failStep = 2;
            out.err = cli.LastError();
            return;
        }
        tas::TasShmBody shm{};
        if (!cli.PollShm(shm) || shm.pid != out.pid) {
            out.failStep = 3;
            out.err = cli.LastError();
            return;
        }

        // Write 5 frames via SetFramesRange
        tas::TasFrame initFrames[5]{};
        for (int i = 0; i < 5; ++i) {
            initFrames[i].pad[0].on = static_cast<std::uint32_t>(tas::kPadBitY + i);
            initFrames[i].flags     = tas::kTasFrameFlagHasPad0;
        }
        if (!cli.SetFramesRange(0U, initFrames, 5U)) {
            out.failStep = 4;
            out.err = cli.LastError();
            return;
        }

        // Read back 5 frames
        std::vector<tas::TasFrame> got;
        if (!cli.GetFramesRange(0U, 5U, got) || got.size() != 5U ||
            got[0].pad[0].on != tas::kPadBitY || got[4].pad[0].on != tas::kPadBitY + 4U) {
            out.failStep = 5;
            out.err = cli.LastError();
            return;
        }

        // Insert 2 frames at index 2
        tas::TasFrame ins[2]{};
        ins[0].pad[0].on = tas::kPadBitRT;
        ins[1].pad[0].on = tas::kPadBitLT;
        if (!cli.InsertFrames(2U, 2U, ins)) {
            out.failStep = 6;
            out.err = cli.LastError();
            return;
        }
        // Delete 1 frame at index 1 -> total = 6
        if (!cli.DeleteFrames(1U, 1U)) {
            out.failStep = 7;
            out.err = cli.LastError();
            return;
        }
        // Truncate to 4 frames -> total = 4
        if (!cli.TruncateFrames(4U)) {
            out.failStep = 8;
            out.err = cli.LastError();
            return;
        }
        if (!cli.GetFramesRange(0U, 10U, got) || got.size() != 4U ||
            got[1].pad[0].on != tas::kPadBitRT || got[2].pad[0].on != tas::kPadBitLT) {
            out.failStep = 9;
            out.err = "post-edit frame layout mismatch";
            return;
        }

        // Marker Add / Get / Delete
        std::vector<tas::TasTapeMarker> mks;
        if (!cli.SetMarker(2U, "p1_tcs") || !cli.GetMarkers(mks) ||
            mks.size() != 1U || mks[0].frame != 2U || mks[0].name != "p1_tcs") {
            out.failStep = 10;
            out.err = cli.LastError();
            return;
        }
        if (!cli.DeleteMarker("p1_tcs") || !cli.GetMarkers(mks) || !mks.empty()) {
            out.failStep = 11;
            out.err = cli.LastError();
            return;
        }

        // Sweetspot live mode switch + SHM verify
        if (!cli.SetSweetspot("seq 101 hold")) {
            out.failStep = 12;
            out.err = cli.LastError();
            return;
        }
        ::Sleep(25U);
        if (!cli.PollShm(shm) || std::strcmp(shm.sweetspotMode, "seq 101 hold") != 0) {
            out.failStep = 13;
            out.err = std::string("sweetspot SHM mismatch: ") + shm.sweetspotMode;
            return;
        }

        // Input Latch set + SHM verify + clear
        tas::TasShmLatchPod pod{};
        pod.armed          = 1U;
        pod.holdPadButtons = tas::kPadBitY;
        pod.pulseHotbar    = tas::kHotbarBitK1;
        if (!cli.SetLatch(pod)) {
            out.failStep = 14;
            out.err = cli.LastError();
            return;
        }
        ::Sleep(25U);
        if (!cli.PollShm(shm) || shm.latch.armed == 0U ||
            shm.latch.holdPadButtons != tas::kPadBitY || shm.latch.pulseHotbar != tas::kHotbarBitK1) {
            out.failStep = 15;
            out.err = "latch SHM mismatch";
            return;
        }
        if (!cli.ClearLatch()) {
            out.failStep = 16;
            out.err = cli.LastError();
            return;
        }

        // Raw MIRA command dispatch (routed through host->ExecuteCommand on main thread)
        const std::uint32_t thkBefore = g_mockThkResets;
        if (!cli.ExecMiraCmd("thk reset") || g_mockThkResets != thkBefore + 1U) {
            out.failStep = 17;
            out.err = cli.LastError();
            return;
        }

        cli.Disconnect();
    });

    const std::uint64_t t0 = ::GetTickCount64();
    while (!cliDone.load(std::memory_order_acquire) && (::GetTickCount64() - t0) < 4000ULL) {
        eng.OnHostMainThreadTick(++tickSeq);
        ::Sleep(2U);
    }
    cliThread.join();
    eng.Shutdown();
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    EXPECT(out.failStep == 0, "Test 34: StudioIpcClient failed at step %d (%s)", out.failStep, out.err.c_str());
    std::printf("[PASS] End-to-End StudioIpcClient <-> Live TasEngine IPC verified (17 checks)!\n");
    return true;
}

// ---- Test 35: Phase 1 Code Review Hardening Regressions (P0/P1/P2) ----
bool Test_Phase1CodeReviewRegressions() {
    std::printf("[TEST 35] Phase 1 Code Review Hardening Regressions (P0/P1/P2)...\n");

    // 1. P2-1: CondStep edge cases (already-overcharged frame & Fatalis spawn 0->maxHp flinch)
    {
        tas::TasTelemetrySnapshot s0{}, s1{};
        s0.hasGsWeapon = 1U; s0.gsChargeLevel = 3; s0.gsChargeTimer = 3.10f; s0.gsOverchargeTime = 3.00f;
        s1 = s0; s1.gsChargeTimer = 3.12f; s1.frame = 1U;
        tas::TasCondStepSpec ocSpec{ tas::TasCondStepKind::GsOverchargeMargin, {}, 3U, 10U };
        const auto ocRes = tas::EvaluateCondStep(ocSpec, s0, s0, s1, false, 1U);
        EXPECT(!ocRes.triggered, "Test 35: already-overcharged frame must NOT falsely trigger GsOverchargeMargin");

        tas::TasTelemetrySnapshot f0{}, f1{};
        f0.hasFatalis = 1U; f0.emHeadFlinchMaxHp = 0.0f; f0.emHeadFlinchCurHp = 0.0f;
        f1.hasFatalis = 1U; f1.emHeadFlinchMaxHp = 1350.0f; f1.emHeadFlinchCurHp = 1350.0f; f1.frame = 1U;
        tas::TasCondStepSpec flSpec{ tas::TasCondStepKind::EmHeadFlinch, {}, 0U, 10U };
        const auto flRes = tas::EvaluateCondStep(flSpec, f0, f0, f1, false, 1U);
        EXPECT(!flRes.triggered, "Test 35: Fatalis spawn 0->maxHp must NOT falsely trigger EmHeadFlinch");
    }

    // 2. P0-1: TasIpcServer::SubmitRpcToMainThread shared_ptr lifetime safety under stop while RPC in-flight
    {
        std::atomic<bool> inDispatch{ false };
        std::atomic<bool> allowExit{ false };
        struct SlowCtx {
            std::atomic<bool>* inDispatch;
            std::atomic<bool>* allowExit;
        } sctx{ &inDispatch, &allowExit };

        auto slowDispatch = [](tas::TasIpcRpcInvocation& inv, void* ctx) noexcept {
            auto* c = static_cast<SlowCtx*>(ctx);
            c->inDispatch->store(true, std::memory_order_release);
            while (!c->allowExit->load(std::memory_order_acquire)) {
                ::Sleep(2U);
            }
            inv.respHeader.status = static_cast<std::int32_t>(tas::TasIpcStatus::Ok);
            std::snprintf(inv.respHeader.message, sizeof(inv.respHeader.message), "late ok");
        };

        const std::uint32_t pid = static_cast<std::uint32_t>(::GetCurrentProcessId());
        tas::TasIpcServer srv;
        EXPECT(srv.Start(pid, slowDispatch, &sctx, "ut35"), "Test 35: slow server Start failed");
        tas::TasShmBody pub{};
        pub.pid = pid;
        srv.PublishShm(pub);

        std::thread cliThr([&]() {
            studio::StudioIpcClient cli;
            for (int tries = 0; tries < 40 && !inDispatch.load(std::memory_order_acquire); ++tries) {
                if (cli.Connect(pid, "ut35")) {
                    // Connect() invokes GetInfo -> enters slowDispatch; srv.SignalStop() will abort cleanly without UAF!
                    cli.Disconnect();
                    break;
                }
                if (inDispatch.load(std::memory_order_acquire)) break;
                ::Sleep(10U);
            }
        });

        // Pump on a helper thread so we can stop server while slowDispatch is still running
        std::thread pumpThr([&]() {
            const std::uint64_t t0 = ::GetTickCount64();
            while (!inDispatch.load(std::memory_order_acquire) && (::GetTickCount64() - t0) < 2000ULL) {
                (void)srv.PumpMainThreadRpc();
                ::Sleep(2U);
            }
        });

        const std::uint64_t w0 = ::GetTickCount64();
        while (!inDispatch.load(std::memory_order_acquire) && (::GetTickCount64() - w0) < 2000ULL) {
            ::Sleep(2U);
        }
        const bool enteredDispatch = inDispatch.load(std::memory_order_acquire);

        // Trigger SignalStop() BEFORE slowDispatch finishes -> pipe thread wakes cleanly without touching req->inv!
        srv.SignalStop();
        cliThr.join();
        // Now let slowDispatch finish writing to its own shared_ptr<PendingRpc> (zero stack UAF / zero closed-handle SetEvent!)
        allowExit.store(true, std::memory_order_release);
        pumpThr.join();
        srv.JoinAndCleanup();
        EXPECT(enteredDispatch, "Test 35: slowDispatch never entered");
    }

    // 3. P0-2 / P1-2 / P2-2: ExecMiraCmd blocks reload/unload, sparse SetFramesRange rejected, SetLatch sanitized,
    //    and EditSetFramesRange does NOT silently overwrite disk `.mtas` on Stop()!
    {
        constexpr std::size_t kFakeImageSize = 0x05200000U;
        auto* fakeExe = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
        EXPECT(fakeExe != nullptr, "Test 35: VirtualAlloc reserve failed");
        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
        const auto exeEnd  = exeBase + kFakeImageSize;

        struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
        const SynthStub kStubs[tas::addr::kHookCount] = {
            { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
            { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }
        };
        for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
            const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
            const std::uintptr_t site = exeBase + sp.rva;
            EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
                   "Test 35: commit hook page %zu failed", i);
            std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
            std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
            ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 32U);
        }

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
        EXPECT(eng.Init(&fakeHost, 1U), "Test 35: TasEngine::Init failed");
        std::uint64_t tickSeq = 1ULL;
        eng.OnHostMainThreadTick(tickSeq);

        const std::uint32_t pid = static_cast<std::uint32_t>(::GetCurrentProcessId());
        std::atomic<bool> done{ false };
        int failStep = 0;
        std::string failErr;

        std::thread cliThr([&]() {
            struct Guard { std::atomic<bool>& f; ~Guard() { f.store(true, std::memory_order_release); } } g{ done };
            studio::StudioIpcClient cli;
            if (!cli.Connect(pid)) { failStep = 1; failErr = cli.LastError(); return; }

            // P0-2: reload/unload over IPC must be rejected cleanly
            if (cli.ExecMiraCmd("reload tas") || cli.ExecMiraCmd("$rng unload tas")) {
                failStep = 2; failErr = "reload/unload should have been rejected"; return;
            }
            // P2-2: sparse startFrame > frames_.size() must be rejected
            tas::TasFrame f{};
            if (cli.SetFramesRange(50000U, &f, 1U)) {
                failStep = 3; failErr = "sparse SetFramesRange should have been rejected"; return;
            }
            // P2-2: NaN stick values in SetLatch must be sanitized to finite 0.0f
            tas::TasShmLatchPod badPod{};
            badPod.armed          = 1U;
            badPod.holdPadButtons = 0xFFFF0000U | tas::kPadBitY;
            badPod.hasStick       = 1U;
            badPod.lx             = std::numeric_limits<float>::quiet_NaN();
            badPod.ly             = 99.0f;
            if (!cli.SetLatch(badPod)) { failStep = 4; failErr = cli.LastError(); return; }
            ::Sleep(25U);
            tas::TasShmBody shm{};
            if (!cli.PollShm(shm) || shm.latch.holdPadButtons != tas::kPadBitY ||
                !std::isfinite(shm.latch.lx) || shm.latch.lx != 0.0f || shm.latch.ly != 1.0f) {
                failStep = 5; failErr = "SetLatch sanitization failed"; return;
            }
            // P1-2: EditSetFramesRange marks kShmFlagHasUnsavedRec for Studio UI without auto-saving on Shutdown
            if (!cli.SetFramesRange(0U, &f, 1U)) { failStep = 6; failErr = cli.LastError(); return; }
            ::Sleep(25U);
            if (!cli.PollShm(shm) || (shm.flags & tas::kShmFlagHasUnsavedRec) == 0U) {
                failStep = 7; failErr = "Unsaved edits flag missing in SHM"; return;
            }
            cli.Disconnect();
        });

        const std::uint64_t t0 = ::GetTickCount64();
        while (!done.load(std::memory_order_acquire) && (::GetTickCount64() - t0) < 4000ULL) {
            eng.OnHostMainThreadTick(++tickSeq);
            ::Sleep(2U);
        }
        cliThr.join();
        eng.Shutdown();
        ::VirtualFree(fakeExe, 0U, MEM_RELEASE);
        EXPECT(failStep == 0, "Test 35: IPC hardening failed at step %d (%s)", failStep, failErr.c_str());
    }

    // 4. Restart F0 (`PostRestartAction::Pause` with loaded tape) -> `+N` Step executes tape inputs & stops at tape end
    {
        constexpr std::size_t kFakeImageSize = 0x05200000U;
        auto* fakeExe = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
        EXPECT(fakeExe != nullptr, "Test 35(4): VirtualAlloc reserve failed");
        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
        const auto exeEnd  = exeBase + kFakeImageSize;

        struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
        const SynthStub kStubs[tas::addr::kHookCount] = {
            { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
            { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }
        };
        for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
            const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
            const std::uintptr_t site = exeBase + sp.rva;
            EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
                   "Test 35(4): commit hook page %zu failed", i);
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
                   "Test 35(4): commit singleton page 0x%X failed", pg);
        }
        std::vector<std::uint8_t> mhMainBuf(0xB1000U, 0U), padBuf(0x2000U, 0U), cmdBuf(0x1000U, 0U),
                                  plBuf(0x15000U, 0U), sPlBuf(0xB000U, 0U), sQuestBuf(0x14000U, 0U),
                                  camSysBuf(0x200U, 0U), camUnitBuf(0x2000U, 0U);
        const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(mhMainBuf.data());
        const auto padPtr     = reinterpret_cast<std::uintptr_t>(padBuf.data());
        const auto cmdPtr     = reinterpret_cast<std::uintptr_t>(cmdBuf.data());
        const auto plPtr      = reinterpret_cast<std::uintptr_t>(plBuf.data());
        const auto sPlPtr     = reinterpret_cast<std::uintptr_t>(sPlBuf.data());
        const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(sQuestBuf.data());
        const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(camSysBuf.data());
        const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(camUnitBuf.data());

        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr) = mhMainPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)  = padPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr) = sPlPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)  = sQuestPtr;
        *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
        *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
        *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
        *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
        *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
        *reinterpret_cast<std::uint32_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
        *reinterpret_cast<std::uintptr_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
        *reinterpret_cast<std::uintptr_t*>(cmdPtr + tas::addr::kOffCmdCtrlOwner)       = plPtr;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

        g_mockBiq = MockBetterInqState{};
        g_mockBiq.status.ready = 1U; g_mockBiq.status.enabled = 1U;
        g_mockBiq.status.characterLinked = 1U; g_mockBiq.status.startupReady = 1U;
        g_mockBiq.cmdState = BETTERINQ_CMD_COMPLETED; g_mockBiq.cmdResult = BETTERINQ_OK;
        g_mockBiq.setStage1OnReq = true;
        BetterINQ_ApiV1 mockBiqApi{};
        mockBiqApi.structSize       = sizeof(BetterINQ_ApiV1);
        mockBiqApi.version          = BETTERINQ_API_VERSION_1;
        mockBiqApi.Release          = &MockBiq_Release;
        mockBiqApi.GetStatus        = &MockBiq_GetStatus;
        mockBiqApi.RequestRestart   = &MockBiq_RequestRestart;
        mockBiqApi.GetCommandStatus = &MockBiq_GetCommandStatus;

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
        EXPECT(eng.Init(&fakeHost, 1U), "Test 35(4): Init failed");
        eng.AttachCustomBetterInqForTest(mockBiqApi, 77ULL);

        // Populate 2-frame tape in memory (`F0=Y`, `F1=B`)
        tas::TasFrame two[2]{};
        two[0].pad[0].on = tas::kPadBitY; two[0].flags = tas::kTasFrameFlagHasPad0;
        two[1].pad[0].on = tas::kPadBitB; two[1].flags = tas::kTasFrameFlagHasPad0;
        EXPECT(eng.EditSetFramesRange(0U, two, 2U), "Test 35(4): EditSetFramesRange failed");

        using TickFn = void(__fastcall*)(std::uintptr_t);
        const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
        const auto callPad  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);
        const auto callCmd  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

        // Trigger `Restart F0` (`PostRestartAction::Pause`) and complete reload -> Frame-0 latch
        EXPECT(eng.RequestRestart(66845U, tas::PostRestartAction::Pause), "Test 35(4): RequestRestart failed");
        callMain(mhMainPtr); // IssueRequest
        g_mockBiq.status.loading = 1U; *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        callMain(mhMainPtr); // WaitingLeave -> WaitingControl
        g_mockBiq.status.loading = 0U; g_mockBiq.status.restartStage = 0;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        callCmd(cmdPtr);
        callMain(mhMainPtr); // Frame-0 latch -> PAUSED @ F0 with pausedFromPlaying_=true!
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused && eng.CurrentFrame() == 0U,
               "Test 35(4): expected PAUSED @ F0 after Restart F0");

        // Click `+5F` -> MUST inject F0 (`kPadBitY`), then F1 (`kPadBitB`), then auto-pause at F2 (0 overshoot)!
        EXPECT(eng.StepFrames(5U), "Test 35(4): StepFrames(5) failed");
        auto readPad0On = [&]() -> std::uint32_t {
            return *reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn);
        };
        callMain(mhMainPtr); callPad(padPtr);
        EXPECT(readPad0On() == tas::kPadBitY && eng.CurrentFrame() == 1U,
               "Test 35(4): Step #1 after Restart F0 did not inject F0=Y (pad0=0x%X curF=%u)",
               readPad0On(), eng.CurrentFrame());
        callMain(mhMainPtr); callPad(padPtr);
        EXPECT(readPad0On() == tas::kPadBitB && eng.CurrentFrame() == 2U,
               "Test 35(4): Step #2 after Restart F0 did not inject F1=B (pad0=0x%X curF=%u)",
               readPad0On(), eng.CurrentFrame());
        // 3rd tick must auto-pause at tape end (`idleFlag == 1`, no extra step past F2!)
        callMain(mhMainPtr);
        EXPECT(*reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPausedIdleFrame) == 1U &&
               eng.CurrentFrame() == 2U,
               "Test 35(4): Step past tape end did not auto-pause cleanly at F2");

        eng.Shutdown();
        ::VirtualFree(fakeExe, 0U, MEM_RELEASE);
    }

    std::printf("[PASS] Phase 1 Code Review Hardening Regressions verified (P0-1/P0-2/P1-2/P2-1/P2-2/RestartF0-Step)!\n");
    return true;
}

// ---- Test 36: Option 1 (Phase 2A) — TakeOverRecord Splice (PAUSED [REC] & LIVE REC),
//               Disk Non-Overwrite Guarantee, LoadTapeMtasHeaderOnly, & Exact uMhCamera Head-Aim Math ----
bool Test_Option1_TakeOverSpliceHeadAimAndHeaderOnly() {
    // 1. Exact uMhCamera forward & inverse math against live MHW 15.23 ground truth (`desync_last.txt`):
    //    cam = (pitch=+7.0000 deg, yaw=+136.1942 deg) <-> fwd = (+0.687057, -0.121869, -0.716310)
    {
        float fwd[3]{};
        tas::ComputeCameraForwardFromDeg(7.0000f, 136.1942f, fwd);
        EXPECT(std::fabs(fwd[0] -  0.687057f) < 1e-4f &&
               std::fabs(fwd[1] - -0.121869f) < 1e-4f &&
               std::fabs(fwd[2] - -0.716310f) < 1e-4f,
               "Test 36(1): ComputeCameraForwardFromDeg mismatch: (%.6f, %.6f, %.6f)",
               static_cast<double>(fwd[0]), static_cast<double>(fwd[1]), static_cast<double>(fwd[2]));

        const float origin[3] = { 123.4f, 456.7f, -890.1f };
        const float target[3] = {
            origin[0] + fwd[0] * 500.0f,
            origin[1] + fwd[1] * 500.0f,
            origin[2] + fwd[2] * 500.0f
        };
        float pDeg = 0.0f, yDeg = 0.0f;
        EXPECT(tas::ComputeAimAnglesDeg(origin, target, 0.0f, pDeg, yDeg),
               "Test 36(1): ComputeAimAnglesDeg returned false");
        EXPECT(std::fabs(pDeg - 7.0000f) < 1e-3f && std::fabs(yDeg - 136.1942f) < 1e-3f,
               "Test 36(1): Inverse aim mismatch: p=%.4f y=%.4f",
               static_cast<double>(pDeg), static_cast<double>(yDeg));

        // Fatalis head aim helper with yawOnly & yawOffset wrapping across +/-180 deg
        tas::TasTelemetrySnapshot snap{};
        snap.hasPlayer = 1U; snap.hasFatalis = 1U; snap.hasHeadBone = 1U; snap.hasCamera = 1U;
        snap.plPos[0] = 0.0f; snap.plPos[1] = 0.0f; snap.plPos[2] = 0.0f;
        snap.camEyePos[1] = 160.0f;
        snap.camPitch = 12.5f;
        snap.emHeadPos[0] = 10.0f; snap.emHeadPos[1] = 160.0f; snap.emHeadPos[2] = -1000.0f; // near +179.4 deg
        float hp = 0.0f, hy = 0.0f;
        EXPECT(tas::ComputeFatalisHeadAimAnglesDeg(snap, 10.0f, true, hp, hy),
               "Test 36(1): ComputeFatalisHeadAimAnglesDeg failed");
        EXPECT(std::fabs(hp - 12.5f) < 1e-4f && hy < -165.0f && hy > -175.0f,
               "Test 36(1): yawOnly / wrap mismatch: p=%.2f y=%.2f",
               static_cast<double>(hp), static_cast<double>(hy));

        // Shortest-arc yaw interpolation across +/-180 deg boundary
        const float midPos = tas::LerpAngleDegShortest(170.0f, -170.0f, 0.5f);
        const float midNeg = tas::LerpAngleDegShortest(-175.0f, 175.0f, 0.5f);
        EXPECT(std::fabs(std::fabs(midPos) - 180.0f) < 1e-3f &&
               std::fabs(std::fabs(midNeg) - 180.0f) < 1e-3f,
               "Test 36(1): LerpAngleDegShortest wrap failed (midPos=%.2f midNeg=%.2f)",
               static_cast<double>(midPos), static_cast<double>(midNeg));
    }

    // 2. End-to-end TakeOverRecord (PAUSED [REC] + Latch step + LIVE REC + Stop does NOT overwrite disk .mtas)
    //    plus IPC `StudioIpcClient::TakeOverRecord` & `LoadTapeMtasHeaderOnly`!
    {
        constexpr std::size_t kFakeImageSize = 0x05200000U;
        auto* fakeExe = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
        EXPECT(fakeExe != nullptr, "Test 36(2): VirtualAlloc reserve failed");
        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
        const auto exeEnd  = exeBase + kFakeImageSize;

        struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
        const SynthStub kStubs[tas::addr::kHookCount] = {
            { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
            { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }
        };
        for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
            const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
            const std::uintptr_t site = exeBase + sp.rva;
            EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
                   "Test 36(2): commit hook page %zu failed", i);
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
                   "Test 36(2): commit singleton page 0x%X failed", pg);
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
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
        *reinterpret_cast<std::uint32_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
        *reinterpret_cast<std::uintptr_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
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
        EXPECT(eng.Init(&fakeHost, 1U), "Test 36(2): Init failed");

        using TickFn = void(__fastcall*)(std::uintptr_t);
        const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
        const auto callPad  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);

        // Build 5-frame baseline tape ("ut36_orig") with 3 markers (`m0@F0`, `m2@F2`, `m4@F4`) and save to disk
        tas::TasFrame five[5]{};
        const std::uint32_t bits[5] = { tas::kPadBitY, tas::kPadBitB, tas::kPadBitA, tas::kPadBitX, tas::kPadBitLB };
        for (int i = 0; i < 5; ++i) {
            five[i].pad[0].on = bits[i];
            five[i].pad[1].on = bits[i];
            five[i].flags     = static_cast<std::uint8_t>(tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1);
        }
        EXPECT(eng.EditSetFramesRange(0U, five, 5U), "Test 36(2): seed 5 frames failed");
        EXPECT(eng.AddOrUpdateMarker(0U, "m0"), "Test 36(2): add m0 failed");
        EXPECT(eng.AddOrUpdateMarker(2U, "m2"), "Test 36(2): add m2 failed");
        EXPECT(eng.AddOrUpdateMarker(4U, "m4"), "Test 36(2): add m4 failed");
        EXPECT(eng.SaveTape("ut36_orig"), "Test 36(2): SaveTape failed");
        callMain(mhMainPtr);

        // Verify fast LoadTapeMtasHeaderOnly reads metadata & markers accurately without decoding frames
        const std::string origPath = eng.GetTasDirectory() + "\\ut36_orig.mtas";
        tas::TasTapeMeta hdrMeta{};
        std::vector<tas::TasTapeMarker> hdrMks;
        EXPECT(tas::LoadTapeMtasHeaderOnly(origPath.c_str(), hdrMeta, hdrMks),
               "Test 36(2): LoadTapeMtasHeaderOnly failed");
        EXPECT(hdrMeta.totalFrames == 5U && hdrMeta.rerecords == 0U && hdrMks.size() == 3U,
               "Test 36(2): HeaderOnly mismatch (frames=%u rerec=%u mks=%zu)",
               hdrMeta.totalFrames, hdrMeta.rerecords, hdrMks.size());

        // Start playback and advance 3 frames (`F0, F1, F2` -> `curFrame == 3`), then Pause
        EXPECT(eng.StartPlay("ut36_orig", false), "Test 36(2): StartPlay failed");
        for (int f = 0; f < 3; ++f) {
            callMain(mhMainPtr);
            callPad(padPtr);
        }
        EXPECT(eng.Pause(), "Test 36(2): Pause failed");
        callMain(mhMainPtr); // Finalizes F2 & applies Pause -> curFrame == 3
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused && eng.CurrentFrame() == 3U,
               "Test 36(2): expected PAUSED @ F3 (cur=%u)", eng.CurrentFrame());

        // Pump IPC client in background thread to invoke `TakeOverRecord` (PAUSED [REC], Slow 1/4)
        const std::uint32_t pid = static_cast<std::uint32_t>(::GetCurrentProcessId());
        std::atomic<bool> cliDone{ false };
        int cliFail = 0;
        std::string cliErr;
        std::thread cliThr([&]() {
            struct Guard { std::atomic<bool>& f; ~Guard() { f.store(true, std::memory_order_release); } } g{ cliDone };
            studio::StudioIpcClient cli;
            if (!cli.Connect(pid)) { cliFail = 1; cliErr = cli.LastError(); return; }
            std::string msg;
            if (!cli.TakeOverRecord(/*startPaused=*/true, /*slowFactor=*/4U, &msg)) {
                cliFail = 2; cliErr = cli.LastError(); return;
            }
            ::Sleep(30U);
            tas::TasShmBody shm{};
            if (!cli.PollShm(shm)) { cliFail = 3; cliErr = "PollShm failed"; return; }
            if (shm.mode != static_cast<std::uint8_t>(tas::EngineMode::Paused) ||
                (shm.flags & tas::kShmFlagPausedFromRec) == 0U ||
                (shm.flags & tas::kShmFlagPausedFromPlay) != 0U ||
                (shm.flags & tas::kShmFlagHasUnsavedRec) == 0U ||
                shm.totalFrames != 3U || shm.curFrame != 3U || shm.slowFactor != 4U) {
                cliFail = 4; cliErr = "SHM state after TakeOver(paused) mismatch"; return;
            }
            cli.Disconnect();
        });

        const std::uint64_t t0 = ::GetTickCount64();
        while (!cliDone.load(std::memory_order_acquire) && (::GetTickCount64() - t0) < 4000ULL) {
            callMain(mhMainPtr);
            ::Sleep(2U);
        }
        cliThr.join();
        EXPECT(cliFail == 0, "Test 36(2): IPC TakeOverRecord failed at step %d (%s)", cliFail, cliErr.c_str());

        // Markers > 3 (`m4`) must be truncated while `m0` and `m2` survive
        const auto mksAfter = eng.GetMarkersSnapshot();
        EXPECT(mksAfter.size() == 2U && mksAfter[0].name == "m0" && mksAfter[1].name == "m2",
               "Test 36(2): marker truncation mismatch (size=%zu)", mksAfter.size());

        // Record 1 frame via Latch (`RB`) in PAUSED [REC] -> totalFrames becomes 4
        eng.SetLatchButtons(tas::kPadBitRB, true);
        EXPECT(eng.StepFrames(1U), "Test 36(2): StepFrames(1) in PAUSED [REC] failed");
        callMain(mhMainPtr); callPad(padPtr); // Active F3 step
        callMain(mhMainPtr);                  // Finalize F3 -> frames_.size() == 4
        std::vector<tas::TasFrame> sliced;
        EXPECT(eng.EditGetFramesRange(0U, 4U, sliced) && sliced.size() == 4U &&
               (sliced[3].pad[0].on & tas::kPadBitRB) != 0U,
               "Test 36(2): PAUSED [REC] latch step did not append F3=RB (sz=%zu)", sliced.size());

        // Switch to LIVE Recording via TakeOverRecord(startPaused=false, slowFactor=1) & capture F4
        EXPECT(eng.TakeOverRecord(/*startPaused=*/false, /*slowFactor=*/1U),
               "Test 36(2): live TakeOverRecord failed");
        callMain(mhMainPtr); // Transitions to Recording @ F4 and runs live F4
        callMain(mhMainPtr); // Finalizes F4 -> frames_.size() == 5
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording && eng.CurrentFrame() == 5U,
               "Test 36(2): expected live Recording @ F5 (cur=%u)", eng.CurrentFrame());

        // Save fork to `ut36_fork`, then verify `rerecords == 2` in header!
        EXPECT(eng.SaveTape("ut36_fork"), "Test 36(2): SaveTape ut36_fork failed");
        callMain(mhMainPtr);
        tas::TasTapeMeta forkMeta{};
        std::vector<tas::TasTapeMarker> forkMks;
        const std::string forkPath = eng.GetTasDirectory() + "\\ut36_fork.mtas";
        EXPECT(tas::LoadTapeMtasHeaderOnly(forkPath.c_str(), forkMeta, forkMks) &&
               forkMeta.rerecords == 2U && forkMks.size() == 2U,
               "Test 36(2): fork header rerecords/markers mismatch (rerec=%u mks=%zu)",
               forkMeta.rerecords, forkMks.size());

        // Re-splice & Stop WITHOUT saving -> disk `ut36_fork.mtas` MUST NOT be overwritten!
        EXPECT(eng.Pause(), "Test 36(2): Pause before re-splice failed");
        callMain(mhMainPtr);
        EXPECT(eng.TakeOverRecord(/*startPaused=*/false, /*slowFactor=*/1U), "Test 36(2): re-splice failed");
        callMain(mhMainPtr); // Truncates & records
        EXPECT(eng.Stop(), "Test 36(2): Stop failed");
        callMain(mhMainPtr);

        tas::TasTapeMeta forkMetaAfterStop{};
        std::vector<tas::TasTapeMarker> forkMksAfterStop;
        EXPECT(tas::LoadTapeMtasHeaderOnly(forkPath.c_str(), forkMetaAfterStop, forkMksAfterStop) &&
               forkMetaAfterStop.rerecords == 2U,
               "Test 36(2): Stop silently overwrote spliced branch on disk (rerec=%u)!",
               forkMetaAfterStop.rerecords);

        // Verify original `ut36_orig.mtas` remained untouched on disk (still 5 frames, 3 markers, 0 rerecords)
        tas::TasTapeMeta origAfter{};
        std::vector<tas::TasTapeMarker> origMksAfter;
        EXPECT(tas::LoadTapeMtasHeaderOnly(origPath.c_str(), origAfter, origMksAfter) &&
               origAfter.totalFrames == 5U && origAfter.rerecords == 0U && origMksAfter.size() == 3U,
               "Test 36(2): original tape on disk was mutated!");

        eng.Shutdown();
        ::DeleteFileA(origPath.c_str());
        ::DeleteFileA((eng.GetTasDirectory() + "\\ut36_orig.fp.bin").c_str());
        ::DeleteFileA(forkPath.c_str());
        ::DeleteFileA((eng.GetTasDirectory() + "\\ut36_fork.fp.bin").c_str());
        ::VirtualFree(fakeExe, 0U, MEM_RELEASE);
    }

    std::printf("[PASS] Option 1 (TakeOverRecord splice, non-overwrite guarantee, HeaderOnly & exact Head-Aim math) verified!\n");
    return true;
}

// ---- Test 37: Better-IN-Q Loadout Metadata, Hub Apply-Before-Depart, In-Quest Unchanged (-1) vs
//               Changed (ResetToHub -> HubApply -> Depart -1), Cross-User Mismatch Safety,
//               Pre-Record Loadout Selection & Studio IPC (`GetBetterInqSets` / `SetTapeBiqMeta`) ----
struct MockBiqLoadoutState {
    BetterINQ_Status                status{};
    std::vector<BetterINQ_SetInfo>  sets;
    std::vector<BetterINQ_FoodInfo> foods;
    std::vector<std::string>        callLog;
    std::uint32_t                   resetOnlyCount = 0U;
    std::uint32_t                   queueSetCount  = 0U;
    std::uint32_t                   restartCount   = 0U;
    std::int32_t                    lastQueueSetId = -1;
    std::int32_t                    lastRestartSet = -99;
    std::uint32_t                   lastRestartFlg = 0U;
    std::uint64_t                   nextReqId      = 500ULL;
};

MockBiqLoadoutState g_mockBiq37{};

std::int32_t MockBiq37_Release(BetterINQ_Session) { return BETTERINQ_OK; }
std::int32_t MockBiq37_GetStatus(BetterINQ_Session, BetterINQ_Status* outStatus) {
    if (!outStatus) return BETTERINQ_ERR_INVALID_ARG;
    *outStatus = g_mockBiq37.status;
    outStatus->structSize = sizeof(BetterINQ_Status);
    outStatus->apiVersion = BETTERINQ_API_VERSION_1;
    return BETTERINQ_OK;
}
std::int32_t MockBiq37_ListSets(BetterINQ_Session, BetterINQ_SetInfo* buf, std::uint32_t cap, std::uint32_t* outCount) {
    const std::uint32_t total = static_cast<std::uint32_t>(g_mockBiq37.sets.size());
    if (outCount) *outCount = total;
    if (!buf || cap == 0U) return BETTERINQ_OK;
    if (cap < total) return BETTERINQ_ERR_INVALID_ARG;
    for (std::uint32_t i = 0U; i < total; ++i) buf[i] = g_mockBiq37.sets[i];
    return BETTERINQ_OK;
}
std::int32_t MockBiq37_ListFoods(BetterINQ_Session, BetterINQ_FoodInfo* buf, std::uint32_t cap, std::uint32_t* outCount) {
    const std::uint32_t total = static_cast<std::uint32_t>(g_mockBiq37.foods.size());
    if (outCount) *outCount = total;
    if (!buf || cap == 0U) return BETTERINQ_OK;
    if (cap < total) return BETTERINQ_ERR_INVALID_ARG;
    for (std::uint32_t i = 0U; i < total; ++i) buf[i] = g_mockBiq37.foods[i];
    return BETTERINQ_OK;
}
std::int32_t MockBiq37_RequestResetOnly(BetterINQ_Session, std::uint64_t* outReqId) {
    ++g_mockBiq37.resetOnlyCount;
    g_mockBiq37.callLog.push_back("ResetOnly");
    g_mockBiq37.status.restartStage = 1;
    if (outReqId) *outReqId = ++g_mockBiq37.nextReqId;
    return BETTERINQ_OK;
}
std::int32_t MockBiq37_RequestQueueSet(BetterINQ_Session, std::int32_t setId, std::uint64_t* outReqId) {
    // Enforce crash invariant in test too: QueueSet must ONLY be called in Hub (stage == 1)!
    if (g_mockBiq37.status.stage != 1U) {
        g_mockBiq37.callLog.push_back("CRASH_QueueSetOutsideHub");
        return BETTERINQ_ERR_UNSAFE_STAGE;
    }
    ++g_mockBiq37.queueSetCount;
    g_mockBiq37.lastQueueSetId   = setId;
    g_mockBiq37.status.activeSet = setId;
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "QueueSet:%d", setId);
    g_mockBiq37.callLog.push_back(buf);
    if (outReqId) *outReqId = ++g_mockBiq37.nextReqId;
    return BETTERINQ_OK;
}
std::int32_t MockBiq37_RequestRestart(BetterINQ_Session,
                                      const BetterINQ_RestartParams* paramsOrNull,
                                      std::uint64_t* outReqId) {
    ++g_mockBiq37.restartCount;
    g_mockBiq37.lastRestartFlg = paramsOrNull ? paramsOrNull->flags : 0U;
    g_mockBiq37.lastRestartSet = paramsOrNull ? paramsOrNull->setId : -99;
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "Restart:set=%d", g_mockBiq37.lastRestartSet);
    g_mockBiq37.callLog.push_back(buf);
    g_mockBiq37.status.restartStage = 1;
    if (outReqId) *outReqId = ++g_mockBiq37.nextReqId;
    return BETTERINQ_OK;
}
std::int32_t MockBiq37_GetCommandStatus(BetterINQ_Session, std::uint64_t, BetterINQ_CommandStatus* outStatus) {
    if (!outStatus) return BETTERINQ_ERR_INVALID_ARG;
    outStatus->structSize = sizeof(BetterINQ_CommandStatus);
    outStatus->state      = BETTERINQ_CMD_COMPLETED;
    outStatus->result     = BETTERINQ_OK;
    return BETTERINQ_OK;
}

bool Test_BetterInqLoadoutSwitchingAndCrossUserMtas() {
    // 1. `.mtas` [betterinq] serialization + parse + LoadTapeMtasHeaderOnly round-trip
    {
        tas::PagedFrameBuffer fb;
        tas::TasFrame f0{};
        f0.pad[0].on = tas::kPadBitY;
        f0.pad[1].on = tas::kPadBitY;
        f0.flags     = static_cast<std::uint8_t>(tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1);
        EXPECT(fb.pushBack(f0), "Test 37(1): pushBack failed");

        tas::TasTapeMeta meta{};
        meta.questId         = 66845U;
        meta.biqSetId        = 15;
        meta.biqSetName      = "Fatalis GS Heroics";
        meta.biqEquip        = 109;
        meta.biqItemStore    = 26;
        meta.biqFoodId       = 1;
        meta.biqFoodName     = "Heroics Meal";
        meta.biqPalicoDeploy = false;

        std::string text, err;
        EXPECT(tas::SerializeTapeMtas(fb, meta, {}, text, &err), "Test 37(1): Serialize failed: %s", err.c_str());
        EXPECT(text.find("set_id = 15\n") != std::string::npos &&
               text.find("set_name = \"Fatalis GS Heroics\"\n") != std::string::npos &&
               text.find("equip = 109\n") != std::string::npos &&
               text.find("item_store = 26\n") != std::string::npos &&
               text.find("food_id = 1\n") != std::string::npos &&
               text.find("food_name = \"Heroics Meal\"\n") != std::string::npos,
               "Test 37(1): serialized [betterinq] missing expected keys:\n%s", text.c_str());

        tas::PagedFrameBuffer fb2;
        tas::TasTapeMeta meta2{};
        std::vector<tas::TasTapeMarker> mks2;
        EXPECT(tas::ParseTapeMtas(text, fb2, meta2, mks2, &err), "Test 37(1): Parse failed: %s", err.c_str());
        EXPECT(meta2.biqSetId == 15 &&
               meta2.biqSetName == "Fatalis GS Heroics" &&
               meta2.biqEquip == 109 &&
               meta2.biqItemStore == 26 &&
               meta2.biqFoodId == 1 &&
               meta2.biqFoodName == "Heroics Meal",
               "Test 37(1): parsed [betterinq] mismatch (id=%d name='%s' eq=%d item=%d food=%d '%s')",
               meta2.biqSetId, meta2.biqSetName.c_str(), meta2.biqEquip, meta2.biqItemStore,
               meta2.biqFoodId, meta2.biqFoodName.c_str());
    }

    // 2. End-to-end Hub apply-then-depart, In-Quest unchanged (-1), In-Quest changed (ResetToHub -> HubApply -> Depart -1),
    //    Cross-user mismatch / unique name remap / explicit override, Pre-Record loadout stamp, and Studio IPC!
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 37(2): VirtualAlloc reserve failed");

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeImageSize;

    struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
    const SynthStub kStubs[tas::addr::kHookCount] = {
        { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 37(2): commit hook page %zu failed", i);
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
               "Test 37(2): commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> mhMainBuf(0xB1000U, 0U), camSysBuf(0x1000U, 0U), camUnitBuf(0x2000U, 0U),
                              sPlBuf(0xB000U, 0U), plBuf(0x15000U, 0U), sQuestBuf(0x2B000U, 0U),
                              cmdCtrlBuf(0x1000U, 0U), padBuf(0x2000U, 0U);
    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(mhMainBuf.data());
    const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(camSysBuf.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(camUnitBuf.data());
    const auto sPlPtr     = reinterpret_cast<std::uintptr_t>(sPlBuf.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(plBuf.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(sQuestBuf.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(cmdCtrlBuf.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(padBuf.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr) = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)  = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr) = sPlPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)  = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)   = plPtr;

    // Configure rich mock Better-IN-Q sets & meals (starting in Gathering Hub, stage == 1!)
    g_mockBiq37 = MockBiqLoadoutState{};
    g_mockBiq37.status.ready           = 1U;
    g_mockBiq37.status.enabled         = 1U;
    g_mockBiq37.status.characterLinked = 1U;
    g_mockBiq37.status.startupReady    = 1U;
    g_mockBiq37.status.loading         = 0U;
    g_mockBiq37.status.stage           = 1U; // Gathering Hub
    g_mockBiq37.status.activeSet       = 15;
    g_mockBiq37.status.food            = 1;

    auto makeSet = [](std::int32_t id, const char* name, std::int32_t eq, std::int32_t item, std::int32_t food) {
        BetterINQ_SetInfo s{};
        s.structSize = sizeof(s);
        s.id         = id;
        s.equip      = eq;
        s.itemStore  = item;
        s.food       = food;
        s.quest      = 66845;
        std::snprintf(s.nameUtf8, sizeof(s.nameUtf8), "%s", name);
        return s;
    };
    auto makeFood = [](std::int32_t id, const char* name) {
        BetterINQ_FoodInfo f{};
        f.structSize = sizeof(f);
        f.id         = id;
        std::snprintf(f.nameUtf8, sizeof(f.nameUtf8), "%s", name);
        return f;
    };
    g_mockBiq37.sets.push_back(makeSet(15, "Fatalis GS Heroics", 109, 26, 1));
    g_mockBiq37.sets.push_back(makeSet(16, "Fatalis GS Safe",    110, 27, 2));
    g_mockBiq37.sets.push_back(makeSet(17, "UniqueSharedName",   111, 28, 1));
    g_mockBiq37.foods.push_back(makeFood(1, "Heroics Meal"));
    g_mockBiq37.foods.push_back(makeFood(2, "Attack Up L"));

    BetterINQ_ApiV1 api37{};
    api37.structSize       = sizeof(api37);
    api37.version          = BETTERINQ_API_VERSION_1;
    api37.Release          = &MockBiq37_Release;
    api37.GetStatus        = &MockBiq37_GetStatus;
    api37.ListSets         = &MockBiq37_ListSets;
    api37.ListFoods        = &MockBiq37_ListFoods;
    api37.RequestResetOnly = &MockBiq37_RequestResetOnly;
    api37.RequestQueueSet  = &MockBiq37_RequestQueueSet;
    api37.RequestRestart   = &MockBiq37_RequestRestart;
    api37.GetCommandStatus = &MockBiq37_GetCommandStatus;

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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 37(2): Init failed");
    eng.AttachCustomBetterInqForTest(api37, 37ULL);
    eng.SetHubLoadoutSettleMsForTest(0ULL); // Deterministic zero-delay settle for offline unit test

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmd  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto setHubState = [&]() {
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 0U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
        g_mockBiq37.status.stage        = 1U;
        g_mockBiq37.status.loading      = 0U;
        g_mockBiq37.status.restartStage = 0;
    };
    auto completeQuestEntry = [&]() {
        g_mockBiq37.status.loading = 1U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
        callMain(mhMainPtr); // WaitingLeave -> WaitingControl
        g_mockBiq37.status.loading      = 0U;
        g_mockBiq37.status.restartStage = 0;
        g_mockBiq37.status.stage        = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;
        callCmd(cmdCtrlPtr);
        callMain(mhMainPtr); // WaitingControl -> Frame-0 Sync Barrier!
    };
    auto completeHubReturn = [&]() {
        g_mockBiq37.status.loading = 1U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
        callMain(mhMainPtr); // WaitingHubReturn sees loading/leave
        setHubState();
        callMain(mhMainPtr); // WaitingHubReturn -> HubApplyLoadout
    };

    // --- Case A: Hub departure with `Rec -r` and explicit `biqSetId = 15` ---
    // Must call QueueSet(15) in Hub FIRST, then RequestRestart(Q66845, setId=-1), and stamp [betterinq] into .mtas!
    setHubState();
    EXPECT(eng.StartRecord("ut37_biq", true, 66845U, 15), "Test 37(A): StartRecord failed");
    callMain(mhMainPtr); // IssueRequest -> HubApplyLoadout
    callMain(mhMainPtr); // HubApplyLoadout -> RequestQueueSet(15) -> WaitingHubLoadout
    callMain(mhMainPtr); // WaitingHubLoadout -> settle(0ms) -> IssueRequest (prepared=true)
    callMain(mhMainPtr); // IssueRequest -> RequestRestart(Q66845, setId=-1) -> WaitingLeave
    EXPECT(g_mockBiq37.resetOnlyCount == 0U &&
           g_mockBiq37.queueSetCount == 1U && g_mockBiq37.lastQueueSetId == 15 &&
           g_mockBiq37.restartCount == 1U && g_mockBiq37.lastRestartSet == -1 &&
           g_mockBiq37.callLog.size() == 2U &&
           g_mockBiq37.callLog[0] == "QueueSet:15" &&
           g_mockBiq37.callLog[1] == "Restart:set=-1",
           "Test 37(A): Hub Rec -r did not run QueueSet(15) then Restart(set=-1) (rst=%u qset=%u restart=%u)",
           g_mockBiq37.resetOnlyCount, g_mockBiq37.queueSetCount, g_mockBiq37.restartCount);

    completeQuestEntry(); // Frame-0 -> Recording + stamps [betterinq]
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording,
           "Test 37(A): expected Recording mode after Frame-0 latch (mode=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));
    callMain(mhMainPtr);  // Record 2 frames
    callMain(mhMainPtr);
    EXPECT(eng.Stop(), "Test 37(A): Stop failed");
    callMain(mhMainPtr);  // Auto-saves ut37_biq.mtas!

    const std::string recPath = eng.GetTasDirectory() + "\\ut37_biq.mtas";
    tas::TasTapeMeta recMeta{};
    std::vector<tas::TasTapeMarker> recMks;
    EXPECT(tas::LoadTapeMtasHeaderOnly(recPath.c_str(), recMeta, recMks),
           "Test 37(A): LoadTapeMtasHeaderOnly ut37_biq.mtas failed");
    EXPECT(recMeta.biqSetId == 15 &&
           recMeta.biqSetName == "Fatalis GS Heroics" &&
           recMeta.biqEquip == 109 &&
           recMeta.biqItemStore == 26 &&
           recMeta.biqFoodId == 1 &&
           recMeta.biqFoodName == "Heroics Meal",
           "Test 37(A): Recorded [betterinq] mismatch (id=%d name='%s' eq=%d item=%d food=%d '%s')",
           recMeta.biqSetId, recMeta.biqSetName.c_str(), recMeta.biqEquip, recMeta.biqItemStore,
           recMeta.biqFoodId, recMeta.biqFoodName.c_str());

    // --- Case B: In-Quest (`stage == 2`) Play -r with UNCHANGED loadout (#15) -> direct fast setId = -1 ---
    g_mockBiq37.callLog.clear();
    g_mockBiq37.resetOnlyCount = 0U;
    g_mockBiq37.queueSetCount  = 0U;
    g_mockBiq37.restartCount   = 0U;
    EXPECT(eng.StartPlay("ut37_biq", true, 66845U, tas::kBiqSetAuto), "Test 37(B): StartPlay failed");
    callMain(mhMainPtr); // IssueRequest sees in-quest + unchanged (#15) -> immediate RequestRestart(setId=-1)!
    EXPECT(g_mockBiq37.resetOnlyCount == 0U &&
           g_mockBiq37.queueSetCount == 0U &&
           g_mockBiq37.restartCount == 1U &&
           g_mockBiq37.lastRestartSet == -1 &&
           g_mockBiq37.callLog.size() == 1U &&
           g_mockBiq37.callLog[0] == "Restart:set=-1",
           "Test 37(B): In-quest unchanged loadout should go straight to Restart(set=-1) (logSz=%zu)",
           g_mockBiq37.callLog.size());
    completeQuestEntry();
    EXPECT(eng.Stop(), "Test 37(B): Stop failed");
    callMain(mhMainPtr);

    // --- Case C: In-Quest (`stage == 2`) CHANGED loadout (#15 -> #16) -> ResetToHub -> QueueSet(16) -> Restart(-1) ---
    g_mockBiq37.callLog.clear();
    g_mockBiq37.resetOnlyCount = 0U;
    g_mockBiq37.queueSetCount  = 0U;
    g_mockBiq37.restartCount   = 0U;
    EXPECT(eng.StartPlay("ut37_biq", true, 66845U, 16), "Test 37(C): StartPlay(set=16) failed");
    callMain(mhMainPtr); // IssueRequest sees changed (15 -> 16) -> ResetToHub
    callMain(mhMainPtr); // ResetToHub -> RequestResetOnly -> WaitingHubReturn
    completeHubReturn(); // WaitingHubReturn -> HubApplyLoadout
    callMain(mhMainPtr); // HubApplyLoadout -> RequestQueueSet(16) -> WaitingHubLoadout
    callMain(mhMainPtr); // WaitingHubLoadout -> settle -> IssueRequest (prepared=true)
    callMain(mhMainPtr); // IssueRequest -> RequestRestart(Q66845, setId=-1) -> WaitingLeave
    EXPECT(g_mockBiq37.resetOnlyCount == 1U &&
           g_mockBiq37.queueSetCount == 1U && g_mockBiq37.lastQueueSetId == 16 &&
           g_mockBiq37.restartCount == 1U && g_mockBiq37.lastRestartSet == -1 &&
           g_mockBiq37.callLog.size() == 3U &&
           g_mockBiq37.callLog[0] == "ResetOnly" &&
           g_mockBiq37.callLog[1] == "QueueSet:16" &&
           g_mockBiq37.callLog[2] == "Restart:set=-1" &&
           eng.GetLastAppliedBiqSetIdForTest() == 16,
           "Test 37(C): In-quest loadout switch sequence mismatch (rst=%u qset=%u restart=%u applied=%d)",
           g_mockBiq37.resetOnlyCount, g_mockBiq37.queueSetCount, g_mockBiq37.restartCount,
           eng.GetLastAppliedBiqSetIdForTest());
    completeQuestEntry();
    EXPECT(eng.Stop(), "Test 37(C): Stop failed");
    callMain(mhMainPtr);

    // Follow-up in-quest restart with #16 must now be UNCHANGED (fast -1, zero ResetOnly/QueueSet!)
    g_mockBiq37.callLog.clear();
    g_mockBiq37.resetOnlyCount = 0U;
    g_mockBiq37.queueSetCount  = 0U;
    g_mockBiq37.restartCount   = 0U;
    EXPECT(eng.RerunTo(1U, true, 66845U, 16), "Test 37(C2): RerunTo(set=16) failed");
    callMain(mhMainPtr);
    EXPECT(g_mockBiq37.resetOnlyCount == 0U && g_mockBiq37.queueSetCount == 0U &&
           g_mockBiq37.restartCount == 1U && g_mockBiq37.lastRestartSet == -1,
           "Test 37(C2): Follow-up in-quest restart with #16 should use fast -1");
    completeQuestEntry();
    EXPECT(eng.Stop(), "Test 37(C2): Stop failed");
    callMain(mhMainPtr);

    // --- Case D: Cross-user `.mtas` mismatch safety + unique name remap + Studio IPC round-trip ---
    // Bind tape to a stranger's set (#15 "StrangerBuild"): local #15 has a DIFFERENT name ("Fatalis GS Heroics")!
    tas::TasIpcSetTapeBiqReq strangerReq{};
    strangerReq.setId     = 15;
    strangerReq.equip     = 77;
    strangerReq.itemStore = 12;
    strangerReq.foodId    = 1;
    std::snprintf(strangerReq.setName,  sizeof(strangerReq.setName),  "%s", "StrangerBuild");
    std::snprintf(strangerReq.foodName, sizeof(strangerReq.foodName), "%s", "Heroics Meal");
    EXPECT(eng.SetTapeBiqMeta(strangerReq), "Test 37(D): SetTapeBiqMeta stranger failed");

    g_mockBiq37.callLog.clear();
    g_mockBiq37.resetOnlyCount = 0U;
    g_mockBiq37.queueSetCount  = 0U;
    g_mockBiq37.restartCount   = 0U;
    EXPECT(eng.RequestRestart(66845U, tas::PostRestartAction::Play, tas::kBiqSetAuto),
           "Test 37(D): RequestRestart auto on mismatched tape failed");
    callMain(mhMainPtr); // Must NOT blindly equip local #15 -> safe direct -1!
    EXPECT(g_mockBiq37.resetOnlyCount == 0U && g_mockBiq37.queueSetCount == 0U &&
           g_mockBiq37.restartCount == 1U && g_mockBiq37.lastRestartSet == -1,
           "Test 37(D): Cross-user mismatched tape MUST NOT auto-equip wrong local set!");
    completeQuestEntry();
    EXPECT(eng.Stop(), "Test 37(D): Stop failed");
    callMain(mhMainPtr);

    // Unique name remap: tape has set_id = 99, set_name = "UniqueSharedName" -> remaps to local #17 (ResetToHub -> QueueSet:17)!
    tas::TasIpcSetTapeBiqReq remapReq{};
    remapReq.setId = 99;
    std::snprintf(remapReq.setName, sizeof(remapReq.setName), "%s", "UniqueSharedName");
    EXPECT(eng.SetTapeBiqMeta(remapReq), "Test 37(D2): SetTapeBiqMeta remap failed");
    g_mockBiq37.callLog.clear();
    g_mockBiq37.resetOnlyCount = 0U;
    g_mockBiq37.queueSetCount  = 0U;
    g_mockBiq37.restartCount   = 0U;
    EXPECT(eng.RequestRestart(66845U, tas::PostRestartAction::Play, tas::kBiqSetAuto),
           "Test 37(D2): RequestRestart unique-name remap failed");
    callMain(mhMainPtr); // IssueRequest -> ResetToHub (16 -> 17)
    callMain(mhMainPtr); // ResetToHub -> RequestResetOnly
    completeHubReturn(); // -> HubApplyLoadout
    callMain(mhMainPtr); // -> QueueSet:17
    callMain(mhMainPtr); // -> IssueRequest
    callMain(mhMainPtr); // -> Restart:set=-1
    EXPECT(g_mockBiq37.resetOnlyCount == 1U && g_mockBiq37.queueSetCount == 1U &&
           g_mockBiq37.lastQueueSetId == 17 && g_mockBiq37.restartCount == 1U,
           "Test 37(D2): Unique name remap did not apply local #17 (qset=%d)", g_mockBiq37.lastQueueSetId);
    completeQuestEntry();
    EXPECT(eng.Stop(), "Test 37(D2): Stop failed");
    callMain(mhMainPtr);

    // --- Case E: Live Studio IPC (`GetBetterInqSets`, `SetTapeBiqMeta`, SHM fields) ---
    const std::uint32_t pid = static_cast<std::uint32_t>(::GetCurrentProcessId());
    std::atomic<bool> cliDone{ false };
    int cliFail = 0;
    std::string cliErr;
    std::thread cliThr([&]() {
        struct Guard { std::atomic<bool>& f; ~Guard() { f.store(true, std::memory_order_release); } } g{ cliDone };
        studio::StudioIpcClient cli;
        if (!cli.Connect(pid)) { cliFail = 1; cliErr = cli.LastError(); return; }
        std::vector<tas::TasIpcBiqSetEntry> gotSets;
        if (!cli.GetBetterInqSets(gotSets) || gotSets.size() != 3U ||
            gotSets[0].id != 15 || std::strcmp(gotSets[0].name, "Fatalis GS Heroics") != 0 ||
            gotSets[0].equip != 109 || gotSets[0].itemStore != 26 ||
            std::strcmp(gotSets[0].foodName, "Heroics Meal") != 0) {
            cliFail = 2; cliErr = "GetBetterInqSets mismatch"; return;
        }
        tas::TasIpcSetTapeBiqReq bindReq{};
        bindReq.setId     = 16;
        bindReq.equip     = 110;
        bindReq.itemStore = 27;
        bindReq.foodId    = 2;
        std::snprintf(bindReq.setName,  sizeof(bindReq.setName),  "%s", "Fatalis GS Safe");
        std::snprintf(bindReq.foodName, sizeof(bindReq.foodName), "%s", "Attack Up L");
        std::string msg;
        if (!cli.SetTapeBiqMeta(bindReq, &msg)) {
            cliFail = 3; cliErr = cli.LastError(); return;
        }
        ::Sleep(30U);
        tas::TasShmBody shm{};
        if (!cli.PollShm(shm)) { cliFail = 4; cliErr = "PollShm failed"; return; }
        if ((shm.flags & tas::kShmFlagBiqConnected) == 0U ||
            shm.biqStage != 2U || shm.biqActiveSetId != 17 || shm.biqAppliedSetId != 17 ||
            shm.tapeBiqSetId != 16 || shm.tapeBiqEquip != 110 || shm.tapeBiqItemStore != 27 ||
            shm.tapeBiqFoodId != 2 ||
            std::strcmp(shm.tapeBiqSetName, "Fatalis GS Safe") != 0 ||
            std::strcmp(shm.tapeBiqFoodName, "Attack Up L") != 0) {
            cliFail = 5; cliErr = "SHM BetterINQ fields mismatch"; return;
        }
        cli.Disconnect();
    });

    const std::uint64_t t0 = ::GetTickCount64();
    while (!cliDone.load(std::memory_order_acquire) && (::GetTickCount64() - t0) < 4000ULL) {
        callMain(mhMainPtr);
        ::Sleep(2U);
    }
    cliThr.join();
    EXPECT(cliFail == 0, "Test 37(E): Studio IPC BetterINQ test failed at step %d (%s)", cliFail, cliErr.c_str());

    eng.Shutdown();
    ::DeleteFileA(recPath.c_str());
    ::DeleteFileA((eng.GetTasDirectory() + "\\ut37_biq.fp.bin").c_str());
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] Better-IN-Q loadout switching (Hub apply-then-depart, In-Quest unchanged -1 / changed ResetToHub->HubApply->Depart, cross-user safety, Rec stamp & Studio IPC) verified!\n");
    return true;
}

// ---- Test 38: External Better-IN-Q Restart During Recording / PAUSED [REC] Auto-Restarts Recording @ F0 ----
bool Test_ExternalBetterInqRestartRestartsRecording() {
    constexpr std::size_t kFakeImageSize = 0x05200000U;
    auto* fakeExe = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
    EXPECT(fakeExe != nullptr, "Test 38: VirtualAlloc reserve failed");

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeImageSize;

    struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
    const SynthStub kStubs[tas::addr::kHookCount] = {
        { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 38: commit hook page %zu failed", i);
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
               "Test 38: commit singleton page 0x%X failed", pg);
    }

    std::vector<std::uint8_t> mhMainBuf(0xB1000U, 0U), camSysBuf(0x1000U, 0U), camUnitBuf(0x2000U, 0U),
                              sPlBuf(0xB000U, 0U), plBuf(0x15000U, 0U), sQuestBuf(0x2B000U, 0U),
                              cmdCtrlBuf(0x1000U, 0U), padBuf(0x2000U, 0U);
    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(mhMainBuf.data());
    const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(camSysBuf.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(camUnitBuf.data());
    const auto sPlPtr     = reinterpret_cast<std::uintptr_t>(sPlBuf.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(plBuf.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(sQuestBuf.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(cmdCtrlBuf.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(padBuf.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr) = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)  = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr) = sPlPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)  = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)   = plPtr;

    auto setInQuest = [&]() {
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;
        g_mockBiq37.status.stage        = 2U;
        g_mockBiq37.status.loading      = 0U;
        g_mockBiq37.status.restartStage = 0;
    };

    g_mockBiq37 = MockBiqLoadoutState{};
    g_mockBiq37.status.ready           = 1U;
    g_mockBiq37.status.enabled         = 1U;
    g_mockBiq37.status.characterLinked = 1U;
    g_mockBiq37.status.startupReady    = 1U;
    g_mockBiq37.status.activeSet       = 15;
    g_mockBiq37.status.questId         = 66845;
    g_mockBiq37.status.food            = 1;
    {
        BetterINQ_SetInfo s{};
        s.structSize = sizeof(s);
        s.id         = 15;
        s.equip      = 178;
        s.itemStore  = 23;
        s.food       = 1;
        std::snprintf(s.nameUtf8, sizeof(s.nameUtf8), "p1_set");
        g_mockBiq37.sets.push_back(s);
    }
    setInQuest();

    BetterINQ_ApiV1 api38{};
    api38.structSize       = sizeof(api38);
    api38.version          = BETTERINQ_API_VERSION_1;
    api38.Release          = &MockBiq37_Release;
    api38.GetStatus        = &MockBiq37_GetStatus;
    api38.ListSets         = &MockBiq37_ListSets;
    api38.ListFoods        = &MockBiq37_ListFoods;
    api38.RequestResetOnly = &MockBiq37_RequestResetOnly;
    api38.RequestQueueSet  = &MockBiq37_RequestQueueSet;
    api38.RequestRestart   = &MockBiq37_RequestRestart;
    api38.GetCommandStatus = &MockBiq37_GetCommandStatus;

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
    EXPECT(eng.Init(&fakeHost, 1U), "Test 38: Init failed");
    eng.AttachCustomBetterInqForTest(api38, 38ULL);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmd  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);
    const auto callPad  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhPadMove);

    // Seed an existing saved 5-frame tape on disk (`ut38_ext.mtas`) to verify external reset does NOT clobber it!
    tas::TasFrame five[5]{};
    for (int i = 0; i < 5; ++i) {
        five[i].pad[0].on = tas::kPadBitY;
        five[i].pad[1].on = tas::kPadBitY;
        five[i].flags     = static_cast<std::uint8_t>(tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1);
    }
    EXPECT(eng.EditSetFramesRange(0U, five, 5U), "Test 38: seed frames failed");
    EXPECT(eng.SaveTape("ut38_ext"), "Test 38: initial SaveTape failed");
    callMain(mhMainPtr);
    const std::string tapePath = eng.GetTasDirectory() + "\\ut38_ext.mtas";

    // --- Scenario A: Live Recording + External Better-IN-Q QuickReset hotkey ---
    EXPECT(eng.StartRecord("ut38_ext", false), "Test 38(A): StartRecord failed");
    callMain(mhMainPtr); // F0
    callMain(mhMainPtr); // F1
    callMain(mhMainPtr); // F2 (3 frames recorded)
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording && eng.GetStatusSnapshot().totalFrames >= 2U,
           "Test 38(A): expected active Recording");

    // User presses Better-IN-Q's own QuickReset hotkey in-game (`restartStage = 1`)!
    g_mockBiq37.restartCount = 0U;
    g_mockBiq37.status.restartStage = 1;
    callMain(mhMainPtr); // Detects rising edge -> Restarting (WaitingLeave), ZERO RequestRestart calls!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && g_mockBiq37.restartCount == 0U,
           "Test 38(A): External BetterINQ restart did not enter Restarting without duplicate RequestRestart (mode=%u reqs=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), g_mockBiq37.restartCount);

    // Verify previously saved disk tape (5F) was NOT overwritten by the aborted 2-frame attempt!
    {
        tas::TasTapeMeta diskMeta{};
        std::vector<tas::TasTapeMarker> diskMks;
        EXPECT(tas::LoadTapeMtasHeaderOnly(tapePath.c_str(), diskMeta, diskMks) && diskMeta.totalFrames == 5U,
               "Test 38(A): External BetterINQ restart clobbered disk tape (frames=%u)!", diskMeta.totalFrames);
    }

    // Quest unloads -> loading -> reloads Q66845; pre-F0 pad input MUST be blocked!
    g_mockBiq37.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
    callMain(mhMainPtr); // WaitingLeave -> WaitingControl
    *reinterpret_cast<std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn) = tas::kPadBitB;
    callPad(padPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(padPtr + tas::addr::kOffSMhPadGame + tas::addr::kOffCPadOn) == 0U,
           "Test 38(A): Pre-F0 pad input was NOT blocked during external BetterINQ restart!");

    setInQuest();
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Latches Frame-0 -> fresh Recording @ F0!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording &&
           eng.GetStatusSnapshot().curFrame == 0U &&
           eng.GetStatusSnapshot().totalFrames == 0U &&
           eng.GetStatusSnapshot().tapeBiqSetId == 15 &&
           eng.GetStatusSnapshot().tapeBiqEquip == 178,
           "Test 38(A): External BetterINQ restart did not cleanly restart Recording @ F0 (mode=%u cur=%u tot=%u set=%d)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode),
           eng.GetStatusSnapshot().curFrame, eng.GetStatusSnapshot().totalFrames,
           eng.GetStatusSnapshot().tapeBiqSetId);

    // --- Scenario B: PAUSED [REC] + External Better-IN-Q QuickReset -> unfreezes & restarts Recording @ F0 ---
    callMain(mhMainPtr); // Commit F0
    EXPECT(eng.Pause(), "Test 38(B): Pause failed");
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused, "Test 38(B): expected PAUSED [REC]");

    g_mockBiq37.status.restartStage = 1;
    callMain(mhMainPtr); // Unfreezes sMain & enters Restarting!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting &&
           !eng.GetStatusSnapshot().paused &&
           *reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPauseNextFrame) == 0U,
           "Test 38(B): External BetterINQ restart in PAUSED [REC] failed to unfreeze & enter Restarting");

    g_mockBiq37.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
    callMain(mhMainPtr);
    setInQuest();
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Fresh Recording @ F0!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording && eng.GetStatusSnapshot().totalFrames == 0U,
           "Test 38(B): Failed to latch fresh Recording @ F0 from PAUSED [REC]");

    // --- Scenario C: Transient stage=1/restartStage=0 gap during QuickRestart MUST NOT abort;
    //     sustained Hub idle (>= settle window) on Reset-Only cleanly stops to Idle! ---
    eng.SetExtBiqHubIdleMsForTest(80ULL);

    // C1: Transient ~80ms gap right after BetterINQ Stage 4 Depart (`stage=1, restartStage=0, !loading`) -> quest loads!
    g_mockBiq37.status.restartStage = 1;
    callMain(mhMainPtr); // -> Restarting (WaitingLeave)
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
    g_mockBiq37.status.loading = 0U;
    callMain(mhMainPtr); // leaveEv/!inQuest -> WaitingControl
    // Transient Hub depart gap (identical to live 17:23:58.216 trace!): MUST stay Restarting!
    g_mockBiq37.status.stage        = 1U;
    g_mockBiq37.status.restartStage = 0;
    g_mockBiq37.status.loading      = 0U;
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 38(C1): Transient BetterINQ Stage-4 Hub gap falsely aborted QuickRestart re-record (mode=%u)!",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));
    // Quest loading begins -> resets Hub idle timer -> enters quest & latches fresh Recording @ F0!
    g_mockBiq37.status.loading = 1U;
    callMain(mhMainPtr);
    setInQuest();
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording && eng.GetStatusSnapshot().totalFrames == 0U,
           "Test 38(C1): Failed to complete QuickRestart re-record after transient Hub gap (mode=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));

    // C2: Genuine Reset-Only to Hub -> discards the reset-contaminated in-flight tick (eliminates tail HASH_ONLY_SUBTLE),
    //     then after sustained Hub idle >= 80ms AUTO-SAVES clean recorded frames (.mtas + .fp.bin) & stops to Idle!
    // Record 3 ticks after C1 latched F0 (commits clean F0, F1, F2 and starts F3).
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestTimeLimitMin)    = 30U;
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestTotalLimitTicks)  = 108000;
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestRemainTicks)      = 107900;
    callMain(mhMainPtr); // Commit clean F0, start F1
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestRemainTicks)      = 107899;
    callMain(mhMainPtr); // Commit clean F1, start F2
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestRemainTicks)      = 107898;
    callMain(mhMainPtr); // Commit clean F2, start F3
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording && eng.GetStatusSnapshot().totalFrames == 3U,
           "Test 38(C2): Expected 3 committed frames before Reset-Only tick (got %u)", eng.GetStatusSnapshot().totalFrames);

    // Simulate Better-IN-Q reset-to-Hub hotkey firing during F3 (mutating sQuest timer before OnMainUpdateTiming!)
    *reinterpret_cast<std::int32_t*>(sQuestPtr + tas::addr::kOffQuestRemainTicks) = 0;
    g_mockBiq37.status.restartStage = 1;
    callMain(mhMainPtr); // MUST discard contaminated in-flight F3 (keeping clean 3F) -> Restarting (WaitingLeave)!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting && eng.GetStatusSnapshot().totalFrames == 3U,
           "Test 38(C2): Reset-contaminated F3 was not discarded (mode=%u frames=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), eng.GetStatusSnapshot().totalFrames);
    g_mockBiq37.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
    callMain(mhMainPtr); // -> WaitingControl (sawRestartLeave_ = true)
    g_mockBiq37.status.loading      = 0U;
    g_mockBiq37.status.stage        = 1U; // Returned to Gathering Hub!
    g_mockBiq37.status.restartStage = 0;
    callMain(mhMainPtr); // Starts Hub idle settle timer -> still Restarting
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 38(C2): Should wait for Hub idle settle before saving & returning to Idle");
    ::Sleep(100U);
    callMain(mhMainPtr); // Sustained Hub idle >= 80ms -> MUST save clean 3F (.mtas + .fp.bin) & exit cleanly to Idle!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle,
           "Test 38(C2): External BetterINQ Reset-Only to Hub did not cleanly return to Idle after settle (mode=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode));
    {
        tas::PagedFrameBuffer savedBuf;
        tas::TasTapeMeta savedMeta{};
        std::vector<tas::TasTapeMarker> savedMks;
        std::vector<tas::TasDesyncFingerprint> savedFps;
        std::string err;
        EXPECT(tas::LoadTapeMtas(tapePath.c_str(), savedBuf, savedMeta, savedMks, &err) &&
               savedBuf.size() == 3U && savedMeta.f0Anchor == "ctrl",
               "Test 38(C2): Reset-Only to Hub did not auto-save clean 3F .mtas with f0_anchor='ctrl' (frames=%u anchor='%s' err='%s')",
               savedBuf.size(), savedMeta.f0Anchor.c_str(), err.c_str());
        const std::string fpPath = eng.GetTasDirectory() + "\\ut38_ext.fp.bin";
        EXPECT(tas::LoadFingerprintsBin(fpPath.c_str(), savedFps, &err) && savedFps.size() == 3U,
               "Test 38(C2): Reset-Only to Hub did not auto-save clean 3F .fp.bin (fps=%zu)", savedFps.size());
    }

    // C3: External Better-IN-Q Reset-Only on F0 (discards F0 -> 0 committed frames) -> stops cleanly WITHOUT clobbering disk!
    setInQuest();
    EXPECT(eng.StartRecord("ut38_ext", /*viaRestart=*/true), "Test 38(C3): StartRecord -r failed");
    callMain(mhMainPtr);
    g_mockBiq37.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
    callMain(mhMainPtr);
    setInQuest();
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Latches F0
    g_mockBiq37.status.restartStage = 1;
    callMain(mhMainPtr); // Discards in-flight F0 (0F clean) -> WaitingLeave
    g_mockBiq37.status.loading = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;
    callMain(mhMainPtr);
    g_mockBiq37.status.loading      = 0U;
    g_mockBiq37.status.stage        = 1U;
    g_mockBiq37.status.restartStage = 0;
    callMain(mhMainPtr);
    ::Sleep(100U);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle,
           "Test 38(C3): Expected Idle after Reset-Only");
    {
        tas::PagedFrameBuffer diskBuf;
        tas::TasTapeMeta diskMeta{};
        std::vector<tas::TasTapeMarker> diskMks;
        std::string err;
        EXPECT(tas::LoadTapeMtas(tapePath.c_str(), diskBuf, diskMeta, diskMks, &err) && diskBuf.size() == 3U,
               "Test 38(C3): 0-frame Reset-Only clobbered prior 3F disk tape (got %uF)!", diskBuf.size());
    }

    eng.SetExtBiqHubIdleMsForTest(2500ULL);
    eng.Shutdown();
    ::DeleteFileA(tapePath.c_str());
    ::DeleteFileA((eng.GetTasDirectory() + "\\ut38_ext.fp.bin").c_str());
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] External Better-IN-Q restart/reset during Recording / PAUSED [REC] (QuickRestart re-record @ F0, transient Hub gap safe, Reset-Only auto-save & stop) verified!\n");
    return true;
}

bool Test_EarlyCtrlF0AnchorAndLegacyCompat() {
    // --- Part A: `.mtas` `[meta] f0_anchor` round-trip, alias parsing, and legacy default ---
    {
        const std::string legacyText =
            "[meta]\nformat_version = 1\nquest_id = 66845\ntotal_frames = 1\n\n"
            "[inputs]\n1 | NONE | = | = | =\n";
        tas::PagedFrameBuffer frms;
        tas::TasTapeMeta meta;
        std::vector<tas::TasTapeMarker> mks;
        std::string err;
        EXPECT(tas::ParseTapeMtas(legacyText, frms, meta, mks, &err),
               "Test 39(A): ParseTapeMtas legacy failed: %s", err.c_str());
        EXPECT(meta.f0Anchor == "post_load" && !tas::IsEarlyCtrlF0Anchor(meta.f0Anchor),
               "Test 39(A): Legacy .mtas must default f0Anchor to 'post_load' (got '%s')", meta.f0Anchor.c_str());

        std::string reser;
        EXPECT(tas::SerializeTapeMtas(frms, meta, mks, reser, &err), "Test 39(A): Serialize legacy failed");
        EXPECT(reser.find("f0_anchor") == std::string::npos,
               "Test 39(A): Legacy post_load tape should omit f0_anchor line on serialize");

        meta.f0Anchor = "ctrl";
        std::string ctrlSer;
        EXPECT(tas::SerializeTapeMtas(frms, meta, mks, ctrlSer, &err), "Test 39(A): Serialize ctrl failed");
        EXPECT(ctrlSer.find("f0_anchor = \"ctrl\"") != std::string::npos,
               "Test 39(A): Serialized ctrl tape missing f0_anchor = \"ctrl\"");

        tas::PagedFrameBuffer frms2;
        tas::TasTapeMeta meta2;
        std::vector<tas::TasTapeMarker> mks2;
        EXPECT(tas::ParseTapeMtas(ctrlSer, frms2, meta2, mks2, &err),
               "Test 39(A): ParseTapeMtas ctrl failed: %s", err.c_str());
        EXPECT(meta2.f0Anchor == "ctrl" && tas::IsEarlyCtrlF0Anchor(meta2.f0Anchor),
               "Test 39(A): Parsed ctrl tape f0Anchor mismatch (got '%s')", meta2.f0Anchor.c_str());

        const std::string aliasText =
            "[meta]\nformat_version = 1\nquest_id = 66845\nf0_anchor = \"EARLY_CTRL\"\n\n"
            "[inputs]\n1 | NONE | = | = | =\n";
        tas::TasTapeMeta meta3;
        EXPECT(tas::ParseTapeMtas(aliasText, frms2, meta3, mks2, &err) && meta3.f0Anchor == "ctrl",
               "Test 39(A): Alias EARLY_CTRL did not canonicalize to 'ctrl'");
    }

    // --- Setup mock exe with sMhGUI (uGUINowLoading dispState), sEventDemo, sQuest, uPlayer, cmdCtrl, cam ---
    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 39: VirtualAlloc reserve failed");
    if (!fakeExe) return false;

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeExeSize;

    struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
    const SynthStub kStubs[tas::addr::kHookCount] = {
        { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 39: commit hook page %zu failed", i);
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
    // Stub `cPlayerCommandController::isCommandAllowedA` (shares 4KB page with `kRvaPlCmdCtrlUpdate`) -> `xor eax, eax; ret`
    {
        auto* fn = reinterpret_cast<std::uint8_t*>(exeBase + tas::addr::kRvaIsCommandAllowedA);
        fn[0] = 0x31U; fn[1] = 0xC0U; fn[2] = 0xC3U;
        ::FlushInstructionCache(::GetCurrentProcess(), fn, 4U);
    }

    const std::uintptr_t singletonRvas[] = {
        tas::addr::kRvaSMhMainPtr, tas::addr::kRvaSMhPadPtr, tas::addr::kRvaSMhKeyboardPtr,
        tas::addr::kRvaSMousePtr,  tas::addr::kRvaSMhMousePtr, tas::addr::kRvaSPlayerPtr,
        tas::addr::kRvaSQuestPtr,  tas::addr::kRvaSMhGuiPtr
    };
    for (std::uintptr_t rva : singletonRvas) {
        const std::uintptr_t pg = (exeBase + rva) & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(pg), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 39: commit singleton page for RVA 0x%llX failed", static_cast<unsigned long long>(rva));
    }

    alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeKb(0x3000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeMhMouse(0x400U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePlayer(0x16000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeGui(0x15000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeGuiArr(0x100U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeLoadGui(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeEvDemo(0x700U, 0U);

    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr      = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto sMousePtr  = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());
    const auto mhMousePtr = reinterpret_cast<std::uintptr_t>(fakeMhMouse.data());
    const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto guiPtr     = reinterpret_cast<std::uintptr_t>(fakeGui.data());
    const auto guiArrPtr  = reinterpret_cast<std::uintptr_t>(fakeGuiArr.data());
    const auto loadGuiPtr = reinterpret_cast<std::uintptr_t>(fakeLoadGui.data());
    const auto evDemoPtr  = reinterpret_cast<std::uintptr_t>(fakeEvDemo.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mhMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhGuiPtr)      = guiPtr;

    *reinterpret_cast<std::uint32_t*>(guiPtr + tas::addr::kOffMhGuiListCount)      = 8U;
    *reinterpret_cast<std::uintptr_t*>(guiPtr + tas::addr::kOffMhGuiListArray)     = guiArrPtr;
    *reinterpret_cast<std::uintptr_t*>(guiArrPtr + tas::addr::kOffMhGuiLoadingSlotOff) = loadGuiPtr;
    *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState)    = 0U;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainEventDemo)     = evDemoPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;

    // Start in Gathering Hub (stage=1)
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 1U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 0U;

    g_mockBiq37 = MockBiqLoadoutState{};
    g_mockBiq37.status.ready           = 1U;
    g_mockBiq37.status.enabled         = 1U;
    g_mockBiq37.status.characterLinked = 1U;
    g_mockBiq37.status.startupReady    = 1U;
    g_mockBiq37.status.stage           = 1U;
    g_mockBiq37.status.restartStage    = 0;
    g_mockBiq37.status.activeSet       = -1;

    BetterINQ_ApiV1 api{};
    api.structSize       = sizeof(BetterINQ_ApiV1);
    api.version          = BETTERINQ_API_VERSION_1;
    api.Release          = &MockBiq37_Release;
    api.GetStatus        = &MockBiq37_GetStatus;
    api.ListSets         = &MockBiq37_ListSets;
    api.ListFoods        = &MockBiq37_ListFoods;
    api.GetCommandStatus = &MockBiq37_GetCommandStatus;
    api.RequestRestart   = &MockBiq37_RequestRestart;
    api.RequestResetOnly = &MockBiq37_RequestResetOnly;
    api.RequestQueueSet  = &MockBiq37_RequestQueueSet;

    MhwRngHostApi host{};
    host.apiVersion      = kMhwRngApiVersion;
    host.structSize      = sizeof(MhwRngHostApi);
    host.exeBase         = exeBase;
    host.exeEnd          = exeEnd;
    host.GetSubPluginDir = &Fake_GetSubPluginDir;
    host.Log             = &Fake_Log;
    host.ChatPrint       = &Fake_ChatPrint;
    host.ChatPrintf      = &Fake_ChatPrintf;
    host.ChatPrintAsync  = &Fake_ChatPrintAsync;
    host.ChatPrintfAsync = &Fake_ChatPrintfAsync;
    host.SetEngineMode   = &Fake_SetEngineMode;
    host.GetEngineMode   = &Fake_GetEngineMode;
    host.ResetEpoch      = &Fake_ResetEpoch;
    host.GetMasterSeed   = &Fake_GetMasterSeed;
    host.ExecuteCommand  = &Fake_ExecuteCommand;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&host, 1U), "Test 39: Init failed");
    eng.AttachCustomBetterInqForTest(api, 390ULL);

    const std::string ctrlPath   = eng.GetTasDirectory() + "\\ut39_ctrl.mtas";
    const std::string ctrlFpPath = eng.GetTasDirectory() + "\\ut39_ctrl.fp.bin";
    const std::string legPath    = eng.GetTasDirectory() + "\\ut39_legacy.mtas";
    const std::string legFpPath  = eng.GetTasDirectory() + "\\ut39_legacy.fp.bin";
    ::DeleteFileA(ctrlPath.c_str());
    ::DeleteFileA(ctrlFpPath.c_str());
    ::DeleteFileA(legPath.c_str());
    ::DeleteFileA(legFpPath.c_str());

    // Create a legacy `.mtas` (no `f0_anchor` field -> defaults to `"post_load"`)
    {
        tas::PagedFrameBuffer buf;
        tas::TasFrame f{};
        f.flags = tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1;
        f.pad[0].on = tas::kPadBitA;
        buf.pushBack(f);
        buf.pushBack(f);
        tas::TasTapeMeta lm{};
        lm.questId  = 66845U;
        lm.f0Anchor = "post_load";
        std::vector<tas::TasTapeMarker> mks;
        std::string err;
        EXPECT(tas::SaveTapeMtas(legPath.c_str(), buf, lm, mks, &err),
               "Test 39: SaveTapeMtas(ut39_legacy) failed: %s", err.c_str());
    }

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmd  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto setDisp = [&](std::uint32_t d) {
        *reinterpret_cast<std::uint32_t*>(loadGuiPtr + tas::addr::kOffGuiDispState) = d;
    };
    auto setEvDemo = [&](std::uint32_t stA, std::uint32_t stB) {
        *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoState)     = stA;
        *reinterpret_cast<std::uint32_t*>(evDemoPtr + tas::addr::kOffEventDemoMiniState) = stB;
    };
    auto setRestrict = [&](std::uint8_t r) {
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = r;
    };
    auto setQuest = [&](std::uint32_t stage, std::uint32_t qid, std::uint32_t qst) {
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = stage;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = qid;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = qst;
        g_mockBiq37.status.stage = stage;
    };

    // --- Part B: `Rec -r` blocks during solid loading & opening CG, latches immediately on `dispState == 3` fade-out ---
    EXPECT(eng.StartRecord("ut39_ctrl", /*viaRestart=*/true), "Test 39(B): StartRecord -r failed");
    callMain(mhMainPtr); // IssueRequest -> WaitingLeave

    // Enter solid loading (dispState = 2) -> WaitingControl
    setDisp(2U);
    g_mockBiq37.status.loading      = 1U;
    g_mockBiq37.status.restartStage = 0;
    callMain(mhMainPtr); // WaitingLeave -> WaitingControl (sawSolidLoadingAfterLeave_ = true)

    // Guard 1: Inside quest with restrict=0 while STILL in solid loading (`dispState == 2`) -> MUST NOT latch!
    setQuest(2U, 66845U, 2U);
    setEvDemo(0U, 0U);
    setRestrict(0U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 39(B1): Prematurely latched F0 during solid loading (dispState == 2)!");

    // Guard 2a: Fade-out (`dispState == 3`) while Path A opening CG is active (`state == 5`) -> MUST NOT latch!
    setDisp(3U);
    setEvDemo(5U, 0U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 39(B2a): Prematurely latched F0 while sEventDemo Path A (state=5) active!");

    // Guard 2b: Fade-out (`dispState == 3`) while Path B mini-demo is active (`miniState == 2`) -> MUST NOT latch!
    setEvDemo(0U, 2U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 39(B2b): Prematurely latched F0 while sEventDemo Path B (miniState=2) active!");

    // Guard 3: Cutscene ends (`state=0, miniState=0`), player still restricted (`restrict=1`) -> MUST NOT latch!
    setEvDemo(0U, 0U);
    setRestrict(1U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 39(B3): Prematurely latched F0 while player restrictFlag == 1!");

    // Exact first controllable frame during fade-out (`dispState == 3`, `biSt.loading == 1` stale, `restrict=0`):
    // MUST latch Recording @ F0 immediately!
    setRestrict(0U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording &&
           eng.GetStatusSnapshot().tapeF0Anchor == "ctrl",
           "Test 39(B4): Rec -r failed to latch early F0 during dispState==3 fade-out (mode=%u anchor='%s')",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), eng.GetStatusSnapshot().tapeF0Anchor.c_str());

    // Fade-out completes (`dispState = 3 -> 0`) while recording -> must continue cleanly with zero false restart!
    setDisp(0U);
    g_mockBiq37.status.loading = 0U;
    callMain(mhMainPtr); // Commit F0
    callMain(mhMainPtr); // Commit F1
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording &&
           eng.GetStatusSnapshot().totalFrames == 2U,
           "Test 39(B5): Recording disrupted when dispState dropped 3 -> 0 (mode=%u frames=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), eng.GetStatusSnapshot().totalFrames);

    // Stop & verify saved `ut39_ctrl.mtas` contains `f0_anchor = "ctrl"`
    EXPECT(eng.Stop(), "Test 39(B): Stop failed");
    callMain(mhMainPtr);
    {
        tas::TasTapeMeta savedMeta;
        std::vector<tas::TasTapeMarker> savedMks;
        std::string err;
        EXPECT(tas::LoadTapeMtasHeaderOnly(ctrlPath.c_str(), savedMeta, savedMks, &err) &&
               savedMeta.f0Anchor == "ctrl",
               "Test 39(B6): Saved ut39_ctrl.mtas did not persist f0_anchor = 'ctrl' (got '%s')",
               savedMeta.f0Anchor.c_str());
    }

    // --- Part C1: `Play -r` on `"ctrl"` tape latches at the EXACT same `dispState == 3` fade-out frame ---
    EXPECT(eng.StartPlay("ut39_ctrl", /*viaRestart=*/true), "Test 39(C1): StartPlay -r ctrl failed");
    callMain(mhMainPtr); // IssueRequest -> WaitingLeave
    setQuest(0U, 0U, 0U);
    setDisp(2U);
    g_mockBiq37.status.loading      = 1U;
    g_mockBiq37.status.restartStage = 0;
    callMain(mhMainPtr); // WaitingLeave -> WaitingControl
    setQuest(2U, 66845U, 2U);
    setDisp(3U);
    setEvDemo(0U, 0U);
    setRestrict(0U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // MUST latch Playing @ F0 on `dispState == 3`!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing &&
           eng.GetStatusSnapshot().curFrame == 1U,
           "Test 39(C1): Play -r on 'ctrl' tape failed to latch on dispState==3 (mode=%u curF=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), eng.GetStatusSnapshot().curFrame);
    EXPECT(eng.Stop(), "Test 39(C1): Stop failed");
    callMain(mhMainPtr);
    // Let C1's fade-out finish (`dispState: 3 -> 0`) before issuing next Better-IN-Q restart (BetterINQ checks +0x1D04 == 0).
    setDisp(0U);
    g_mockBiq37.status.loading = 0U;

    // --- Part C2: `Play -r` on legacy `"post_load"` tape MUST STILL wait past `dispState == 3` until `dispState == 0` ---
    EXPECT(eng.StartPlay("ut39_legacy", /*viaRestart=*/true), "Test 39(C2): StartPlay -r legacy failed");
    callMain(mhMainPtr); // IssueRequest -> WaitingLeave
    setQuest(0U, 0U, 0U);
    setDisp(2U);
    g_mockBiq37.status.loading      = 1U;
    g_mockBiq37.status.restartStage = 0;
    callMain(mhMainPtr); // WaitingLeave -> WaitingControl
    setQuest(2U, 66845U, 2U);
    setDisp(3U);
    setEvDemo(0U, 0U);
    setRestrict(0U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Legacy tape MUST NOT latch on `dispState == 3`!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 39(C2): Legacy 'post_load' tape prematurely latched on dispState==3!");
    setDisp(0U);
    g_mockBiq37.status.loading = 0U;
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Legacy tape latches on `dispState == 0`!
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing &&
           eng.GetStatusSnapshot().curFrame == 1U,
           "Test 39(C2): Legacy 'post_load' tape failed to latch on dispState==0 (mode=%u curF=%u)",
           static_cast<unsigned>(eng.GetStatusSnapshot().mode), eng.GetStatusSnapshot().curFrame);
    EXPECT(eng.Stop(), "Test 39(C2): Stop failed");
    callMain(mhMainPtr);

    // --- Part D: Loaded legacy tape `Restart F0` (Pause) keeps `"post_load"` timing ---
    EXPECT(eng.RequestRestart(66845U, tas::PostRestartAction::Pause), "Test 39(D1): Restart F0 on legacy tape failed");
    callMain(mhMainPtr); // IssueRequest -> WaitingLeave
    setQuest(0U, 0U, 0U);
    setDisp(2U);
    g_mockBiq37.status.loading      = 1U;
    g_mockBiq37.status.restartStage = 0;
    callMain(mhMainPtr); // -> WaitingControl
    setQuest(2U, 66845U, 2U);
    setDisp(3U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 39(D1): Restart F0 with loaded legacy tape prematurely latched on dispState==3!");
    setDisp(0U);
    g_mockBiq37.status.loading = 0U;
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused && eng.GetStatusSnapshot().curFrame == 0U,
           "Test 39(D1): Restart F0 with loaded legacy tape failed to pause @ F0 on dispState==0");

    // --- Part E: External Better-IN-Q restart after early `Rec -r` cleanly triggers re-record on `dispState == 3` ---
    EXPECT(eng.StartRecord("ut39_ctrl", /*viaRestart=*/true), "Test 39(E): StartRecord -r failed");
    callMain(mhMainPtr);
    setQuest(0U, 0U, 0U);
    setDisp(2U);
    g_mockBiq37.status.loading      = 1U;
    g_mockBiq37.status.restartStage = 0;
    callMain(mhMainPtr);
    setQuest(2U, 66845U, 2U);
    setDisp(3U);
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Recording @ F0 during fade-out
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording, "Test 39(E): expected Recording");
    // Now user triggers external Better-IN-Q QuickReset (`0 -> 1`)
    g_mockBiq37.status.restartStage = 1;
    callMain(mhMainPtr);
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 39(E): External BetterINQ restart after early F0 latch did not enter Restarting");

    eng.Shutdown();
    ::DeleteFileA(ctrlPath.c_str());
    ::DeleteFileA(ctrlFpPath.c_str());
    ::DeleteFileA(legPath.c_str());
    ::DeleteFileA(legFpPath.c_str());
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] Early-control F0 anchor (`f0_anchor = ctrl` during fade-out dispState==3) & legacy `post_load` compatibility verified!\n");
    return true;
}

bool Test_TapeRngAutoApplyBeforeRecordAndDirectRpc() {
    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 40: VirtualAlloc reserve failed");
    if (!fakeExe) return false;

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeExeSize;
    struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
    const SynthStub kStubs[tas::addr::kHookCount] = {
        { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 40: commit hook page %zu failed", i);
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
    const std::uintptr_t rvas[] = {
        tas::addr::kRvaSMhMainPtr, tas::addr::kRvaSMhPadPtr, tas::addr::kRvaSPlayerPtr, tas::addr::kRvaSQuestPtr
    };
    for (std::uintptr_t rva : rvas) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>((exeBase + rva) & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 40: commit singleton failed");
    }

    alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePlayer(0x16000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);

    const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto padPtr     = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr) = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)  = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr) = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)  = sQuestPtr;
    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera) = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)            = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)               = 0x01U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)       = plPtr;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 1U;

    g_mockSvc30 = MockThkCritState30{};
    g_mockSvc30.thkPreset.clear();
    g_mockSvc30.critMode = "vanilla";
    g_mockSvc30.critRate = "auto";

    g_mockBiq37 = MockBiqLoadoutState{};
    g_mockBiq37.status.ready           = 1U;
    g_mockBiq37.status.enabled         = 1U;
    g_mockBiq37.status.characterLinked = 1U;
    g_mockBiq37.status.startupReady    = 1U;
    g_mockBiq37.status.stage           = 1U;

    BetterINQ_ApiV1 biqApi{};
    biqApi.structSize       = sizeof(BetterINQ_ApiV1);
    biqApi.version          = BETTERINQ_API_VERSION_1;
    biqApi.Release          = &MockBiq37_Release;
    biqApi.GetStatus        = &MockBiq37_GetStatus;
    biqApi.ListSets         = &MockBiq37_ListSets;
    biqApi.ListFoods        = &MockBiq37_ListFoods;
    biqApi.GetCommandStatus = &MockBiq37_GetCommandStatus;
    biqApi.RequestRestart   = &MockBiq37_RequestRestart;
    biqApi.RequestResetOnly = &MockBiq37_RequestResetOnly;
    biqApi.RequestQueueSet  = &MockBiq37_RequestQueueSet;

    MhwRngHostApi host{};
    host.apiVersion      = kMhwRngApiVersion;
    host.structSize      = sizeof(MhwRngHostApi);
    host.exeBase         = exeBase;
    host.exeEnd          = exeEnd;
    host.GetSubPluginDir = &Fake_GetSubPluginDir;
    host.Log             = &Fake_Log;
    host.ChatPrint       = &Fake_ChatPrint;
    host.ChatPrintf      = &Fake_ChatPrintf;
    host.ChatPrintAsync  = &Fake_ChatPrintAsync;
    host.ChatPrintfAsync = &Fake_ChatPrintfAsync;
    host.SetEngineMode   = &Fake_SetEngineMode;
    host.GetEngineMode   = &Fake_GetEngineMode;
    host.ResetEpoch      = &Fake_ResetEpoch;
    host.GetMasterSeed   = &Fake_GetMasterSeed;
    host.ExecuteCommand  = &Fake_ExecuteCommand;
    host.AcquireService  = &Fake_AcquireService30;
    host.ReleaseService  = &Fake_ReleaseService30;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&host, 1U), "Test 40: Init failed");
    eng.AttachCustomBetterInqForTest(biqApi, 400ULL);
    EXPECT(eng.SetSweetspotMode("vanilla"), "Test 40: reset sweetspot vanilla");

    const std::string tapePath = eng.GetTasDirectory() + "\\ut40_rng.mtas";
    const std::string fpPath   = eng.GetTasDirectory() + "\\ut40_rng.fp.bin";
    ::DeleteFileA(tapePath.c_str());
    ::DeleteFileA(fpPath.c_str());

    // Save `ut40_rng.mtas` with THK + Crit + Sweetspot on disk
    const std::string body = "name = fatalis_p1_rv0_sequence\nrule mon=101 d=0 f=0,4 node=77 seg0=* -> 55:220 reg0=1\n";
    {
        tas::PagedFrameBuffer buf;
        tas::TasFrame f{};
        f.flags = tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1;
        buf.pushBack(f);
        tas::TasTapeMeta meta{};
        meta.questId          = 66845U;
        meta.f0Anchor         = "ctrl";
        meta.rngThkPreset     = "fatalis_p1_rv0_sequence";
        meta.rngThkPresetBody = body;
        meta.rngCritMode      = "random";
        meta.rngCritRate      = "100";
        meta.rngSweetspotMode = "always";
        std::vector<tas::TasTapeMarker> mks;
        std::string err;
        EXPECT(tas::SaveTapeMtas(tapePath.c_str(), buf, meta, mks, &err),
               "Test 40: SaveTapeMtas failed: %s", err.c_str());
    }

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);

    // 1. Connect StudioIpcClient & verify SHM reflects honest LIVE RNG (off/vanilla), NOT stale tapeMeta
    std::atomic<bool> pumpRun{ true };
    std::thread pumper([&]() {
        while (pumpRun.load(std::memory_order_acquire)) {
            callMain(mhMainPtr);
            ::Sleep(5U);
        }
    });
    struct PumperGuard {
        std::atomic<bool>& run;
        std::thread& th;
        studio::StudioIpcClient& c;
        ~PumperGuard() {
            c.Disconnect();
            run.store(false, std::memory_order_release);
            if (th.joinable()) th.join();
        }
    };
    studio::StudioIpcClient cli;
    {
        PumperGuard guard{ pumpRun, pumper, cli };
        EXPECT(cli.Connect(::GetCurrentProcessId()), "Test 40: StudioIpcClient connect failed: %s", cli.LastError().c_str());
        ::Sleep(30U);
        tas::TasShmBody shm{};
        EXPECT(cli.PollShm(shm), "Test 40: PollShm failed");
        EXPECT(std::string(shm.thkPreset).empty() &&
               std::string(shm.critMode) == "vanilla" &&
               std::string(shm.sweetspotMode) == "vanilla",
               "Test 40(1): Live SHM should show fresh-boot live RNG (got thk='%s' crit='%s' swsp='%s')",
               shm.thkPreset, shm.critMode, shm.sweetspotMode);

        // 2. Direct IPC `ApplyTapeRng("ut40_rng")` -> applies THK+Crit+Sweetspot to live plugins & SHM updates immediately!
        std::string applyMsg;
        EXPECT(cli.ApplyTapeRng("ut40_rng", &applyMsg), "Test 40(2): ApplyTapeRng RPC failed: %s", cli.LastError().c_str());
        ::Sleep(30U);
        EXPECT(cli.PollShm(shm), "Test 40(2): PollShm after ApplyTapeRng failed");
        {
            std::string swspNow;
            tas::SweetspotStats swSt{};
            eng.GetSweetspotSnapshot(swspNow, swSt);
            EXPECT(g_mockSvc30.thkPreset == "fatalis_p1_rv0_sequence" &&
                   g_mockSvc30.thkBody == body &&
                   g_mockSvc30.critMode == "random" &&
                   g_mockSvc30.critRate == "100" &&
                   swspNow == "always" &&
                   std::string(shm.thkPreset) == "fatalis_p1_rv0_sequence" &&
                   std::string(shm.critMode) == "random" &&
                   std::string(shm.critRate) == "100" &&
                   std::string(shm.sweetspotMode) == "always",
                   "Test 40(2): ApplyTapeRng did not apply/publish live RNG (thk='%s' crit='%s/%s' swsp='%s')",
                   shm.thkPreset, shm.critMode, shm.critRate, shm.sweetspotMode);
        }
    }

    // 3. Test per-field fallback on `Rec -r`:
    //    reset THK & Crit to default, manually set sweetspot = "never", then StartRecord("ut40_rng", true):
    //    must auto-fill THK + Crit from `ut40_rng.mtas` while PRESERVING manual sweetspot = "never"!

    g_mockSvc30.thkPreset.clear();
    g_mockSvc30.thkBody.clear();
    g_mockSvc30.thkCustomCmds.clear();
    g_mockSvc30.critMode = "vanilla";
    g_mockSvc30.critRate = "auto";
    EXPECT(eng.SetSweetspotMode("never"), "Test 40(3): set manual sweetspot never");

    EXPECT(eng.StartRecord("ut40_rng", /*viaRestart=*/true), "Test 40(3): StartRecord -r failed");
    callMain(mhMainPtr); // Processes PendingCmdKind::Restart(Record) -> ApplyTapeRngFallbackBeforeRecordOnMainThread!
    {
        std::string swspNow;
        tas::SweetspotStats swSt{};
        eng.GetSweetspotSnapshot(swspNow, swSt);
        EXPECT(g_mockSvc30.thkPreset == "fatalis_p1_rv0_sequence" &&
               g_mockSvc30.thkBody == body &&
               g_mockSvc30.critMode == "random" &&
               g_mockSvc30.critRate == "100" &&
               swspNow == "never",
               "Test 40(3): Rec -r per-field RNG fallback failed (thk='%s' crit='%s/%s' swsp='%s')",
               g_mockSvc30.thkPreset.c_str(), g_mockSvc30.critMode.c_str(),
               g_mockSvc30.critRate.c_str(), swspNow.c_str());
    }

    // 4. Stop -> live RNG applied before recording MUST NOT revert back to vanilla!
    EXPECT(eng.Stop(), "Test 40(4): Stop failed");
    callMain(mhMainPtr);
    EXPECT(g_mockSvc30.thkPreset == "fatalis_p1_rv0_sequence" && g_mockSvc30.critMode == "random",
           "Test 40(4): Recording stop should preserve live RNG profile instead of reverting to vanilla");

    eng.Shutdown();
    ::DeleteFileA(tapePath.c_str());
    ::DeleteFileA(fpPath.c_str());
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] Tape [rng] pre-Record auto-apply fallback, honest live SHM RNG sync, and ApplyTapeRng IPC RPC verified!\n");
    return true;
}

bool Test_Frame0SkeletonIirResetRestartGuardAndNonMhCamera() {
    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 41: VirtualAlloc reserve failed");
    if (!fakeExe) return false;

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeExeSize;
    struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
    const SynthStub kStubs[tas::addr::kHookCount] = {
        { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 41: commit hook page %zu failed", i);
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
    const std::uintptr_t rvas[] = {
        tas::addr::kRvaSMhMainPtr, tas::addr::kRvaSMhPadPtr, tas::addr::kRvaSPlayerPtr,
        tas::addr::kRvaSQuestPtr, tas::addr::kRvaSMhGuiPtr
    };
    for (std::uintptr_t rva : rvas) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>((exeBase + rva) & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 41: commit singleton failed");
    }
    // Commit one scratch page inside fakeExe for synthetic camera vtable / getDti / MtDTI
    constexpr std::size_t kRvaSynthDtiPage = 0x051F0000U;
    EXPECT(::VirtualAlloc(reinterpret_cast<void*>(exeBase + kRvaSynthDtiPage), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
           "Test 41: commit synth DTI page failed");

    alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePlayer(0x16000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeLookAt(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePlLookAtCtrl(0x0400U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeUba(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePend(0x0200U, 0U);

    const auto mhMainPtr   = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto padPtr      = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto sPlayerPtr  = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr       = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto cmdCtrlPtr  = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto camSysPtr   = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr  = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sQuestPtr   = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
    const auto lookAtPtr   = reinterpret_cast<std::uintptr_t>(fakeLookAt.data());
    const auto plLookPtr   = reinterpret_cast<std::uintptr_t>(fakePlLookAtCtrl.data());
    const auto ubaPtr      = reinterpret_cast<std::uintptr_t>(fakeUba.data());
    const auto pendPtr     = reinterpret_cast<std::uintptr_t>(fakePend.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr) = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)  = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr) = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)  = sQuestPtr;
    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)            = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)               = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag)     = 0U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)       = plPtr;

    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlLookAt)           = lookAtPtr;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlLookAtCtrl)       = plLookPtr;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlUpperBodyAdjust)  = ubaPtr;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlPendulum)         = pendPtr;

    // Wire valid self-pointers / owner pointers + DO-NOT-TOUCH sentinels
    constexpr std::uint64_t kSentVftLookAt  = 0x142A00001ULL;
    constexpr std::uint64_t kSentVftJoint   = 0x142A00002ULL;
    constexpr std::uint64_t kSentJointPtr   = 0x142A00003ULL;
    constexpr std::uint64_t kSentRefTarget  = 0x142A00009ULL;
    constexpr std::uint64_t kSentEaseVft    = 0x142A00010ULL;
    constexpr std::uint64_t kSentEaseFn     = 0x142A00011ULL;

    *reinterpret_cast<std::uint64_t*>(lookAtPtr + 0x00U)                   = kSentVftLookAt;
    *reinterpret_cast<std::uintptr_t*>(lookAtPtr + tas::addr::kOffLookAtOwner) = plPtr;
    *reinterpret_cast<std::uint32_t*>(lookAtPtr + tas::addr::kOffLookAtJointCount) = 2U;
    *reinterpret_cast<std::uint8_t*>(lookAtPtr + 0x1AE0U)                  = 1U; // initialized byte!
    for (std::uint32_t i = 0U; i < 2U; ++i) {
        const std::uintptr_t j = lookAtPtr + tas::addr::kOffLookAtJointArray +
                                 static_cast<std::size_t>(i) * tas::addr::kLookAtJointStride;
        *reinterpret_cast<std::uint64_t*>(j + 0x00U)                       = kSentVftJoint;
        *reinterpret_cast<std::uintptr_t*>(j + tas::addr::kOffCnsJointSelfPtr)  = j;
        *reinterpret_cast<std::uint64_t*>(j + 0x158U)                      = kSentJointPtr;
        *reinterpret_cast<std::uintptr_t*>(j + tas::addr::kOffCnsJointOwnerPtr) = plPtr;
        *reinterpret_cast<std::uint8_t*>(j + 0x188U)                       = 1U;
        *reinterpret_cast<std::uint32_t*>(j + 0x18CU)                      = 6U + i;
    }

    *reinterpret_cast<std::uint64_t*>(plLookPtr + 0x00U)                              = kSentVftLookAt;
    *reinterpret_cast<std::uintptr_t*>(plLookPtr + tas::addr::kOffPlLookAtCtrlOwner)  = plPtr;
    *reinterpret_cast<std::uint64_t*>(plLookPtr + 0x60U)                              = kSentEaseVft;
    *reinterpret_cast<std::uint64_t*>(plLookPtr + 0x68U)                              = kSentEaseFn;
    *reinterpret_cast<std::uintptr_t*>(plLookPtr + tas::addr::kOffPlLookAtCtrlLookAtPtr) = lookAtPtr;
    *reinterpret_cast<std::uint64_t*>(plLookPtr + 0x90U)                              = kSentRefTarget;
    *reinterpret_cast<std::uint64_t*>(plLookPtr + 0x178U)                             = kSentEaseVft;
    *reinterpret_cast<std::uint64_t*>(plLookPtr + 0x190U)                             = kSentEaseVft;

    *reinterpret_cast<std::uint32_t*>(ubaPtr + tas::addr::kOffUbaJointCount) = 2U;
    *reinterpret_cast<std::uintptr_t*>(ubaPtr + tas::addr::kOffUbaOwner)     = plPtr;
    for (std::uint32_t i = 0U; i < 2U; ++i) {
        const std::uintptr_t j = ubaPtr + tas::addr::kOffUbaJointArray +
                                 static_cast<std::size_t>(i) * tas::addr::kUbaJointStride;
        *reinterpret_cast<std::uintptr_t*>(j + tas::addr::kOffCnsJointSelfPtr)  = j;
        *reinterpret_cast<std::uintptr_t*>(j + tas::addr::kOffCnsJointOwnerPtr) = plPtr;
    }

    *reinterpret_cast<std::uint64_t*>(pendPtr + 0x00U)                      = kSentVftLookAt;
    *reinterpret_cast<std::uintptr_t*>(pendPtr + tas::addr::kOffPendOwner)  = plPtr;
    *reinterpret_cast<std::uint64_t*>(pendPtr + 0x88U)                      = kSentEaseVft;
    *reinterpret_cast<std::uint64_t*>(pendPtr + 0x90U)                      = kSentEaseFn;
    *reinterpret_cast<std::uint64_t*>(pendPtr + 0xB0U)                      = kSentEaseVft;
    *reinterpret_cast<std::uint64_t*>(pendPtr + 0xB8U)                      = kSentEaseFn;
    *reinterpret_cast<std::uint64_t*>(plPtr + 0xE550U)                      = kSentEaseVft;
    *reinterpret_cast<std::uint64_t*>(plPtr + 0xE558U)                      = kSentEaseFn;
    *reinterpret_cast<std::uint64_t*>(plPtr + 0xE578U)                      = kSentEaseVft;
    *reinterpret_cast<std::uint64_t*>(plPtr + 0xE580U)                      = kSentEaseFn;

    auto polluteSkeletonIir = [&]() {
        *reinterpret_cast<float*>(lookAtPtr + tas::addr::kOffLookAtTargetPos)     = 512.0f;
        *reinterpret_cast<std::uint32_t*>(lookAtPtr + tas::addr::kOffLookAtFlagsA)= 0x999U;
        *reinterpret_cast<float*>(lookAtPtr + tas::addr::kOffLookAtWeightA)       = 0.25f;
        *reinterpret_cast<float*>(lookAtPtr + tas::addr::kOffLookAtBlend)         = 0.85f;
        for (std::uint32_t i = 0U; i < 2U; ++i) {
            const std::uintptr_t j = lookAtPtr + tas::addr::kOffLookAtJointArray +
                                     static_cast<std::size_t>(i) * tas::addr::kLookAtJointStride;
            *reinterpret_cast<float*>(j + tas::addr::kOffCnsJointSpeed)           = 0.5f;
            *reinterpret_cast<float*>(j + tas::addr::kOffCnsJointWeight)          = 0.3f;
            auto* q = reinterpret_cast<float*>(j + tas::addr::kOffCnsJointCurQuat);
            q[0] = 0.12f; q[1] = -0.05f; q[2] = 0.03f; q[3] = 0.99f;
        }
        *reinterpret_cast<float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlEaseCur)       = 0.7f;
        *reinterpret_cast<std::uint32_t*>(plLookPtr + tas::addr::kOffPlLookAtCtrlDistD0)= 123U;
        *reinterpret_cast<float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlOverrideTimer) = 4.2f;
        *reinterpret_cast<float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlOverridePos)   = 999.0f;
        *reinterpret_cast<float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlBlend1D0)      = 0.6f;
        for (std::uint32_t i = 0U; i < 2U; ++i) {
            const std::uintptr_t j = ubaPtr + tas::addr::kOffUbaJointArray +
                                     static_cast<std::size_t>(i) * tas::addr::kUbaJointStride;
            auto* q = reinterpret_cast<float*>(j + tas::addr::kOffCnsJointCurQuat);
            q[0] = 0.08f; q[1] = 0.04f; q[2] = -0.02f; q[3] = 0.99f;
        }
        *reinterpret_cast<float*>(pendPtr + tas::addr::kOffPendBobPos)            = 7034.79f;
        *reinterpret_cast<float*>(pendPtr + tas::addr::kOffPendEase2Cur)          = 12.0f;
        *reinterpret_cast<std::uint8_t*>(pendPtr + tas::addr::kOffPendFlagsD8)    = 0U;
        *reinterpret_cast<float*>(pendPtr + tas::addr::kOffPendLengthF0)          = 99.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlPendEaseACur)          = 0.75f;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlPendFlagA)      = 1U;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlPendFlagB)      = 1U;
    };

    g_mockBiq37 = MockBiqLoadoutState{};
    g_mockBiq37.status.ready           = 1U;
    g_mockBiq37.status.enabled         = 1U;
    g_mockBiq37.status.characterLinked = 1U;
    g_mockBiq37.status.startupReady    = 1U;
    g_mockBiq37.status.stage           = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    BetterINQ_ApiV1 biqApi{};
    biqApi.structSize       = sizeof(BetterINQ_ApiV1);
    biqApi.version          = BETTERINQ_API_VERSION_1;
    biqApi.Release          = &MockBiq37_Release;
    biqApi.GetStatus        = &MockBiq37_GetStatus;
    biqApi.GetCommandStatus = &MockBiq37_GetCommandStatus;
    biqApi.RequestRestart   = &MockBiq37_RequestRestart;

    MhwRngHostApi host{};
    host.apiVersion      = kMhwRngApiVersion;
    host.structSize      = sizeof(MhwRngHostApi);
    host.exeBase         = exeBase;
    host.exeEnd          = exeEnd;
    host.GetSubPluginDir = &Fake_GetSubPluginDir;
    host.Log             = &Fake_Log;
    host.ChatPrint       = &Fake_ChatPrint;
    host.ChatPrintf      = &Fake_ChatPrintf;
    host.ChatPrintAsync  = &Fake_ChatPrintAsync;
    host.ChatPrintfAsync = &Fake_ChatPrintfAsync;
    host.SetEngineMode   = &Fake_SetEngineMode;
    host.GetEngineMode   = &Fake_GetEngineMode;
    host.ResetEpoch      = &Fake_ResetEpoch;
    host.GetMasterSeed   = &Fake_GetMasterSeed;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&host, 1U), "Test 41: Init failed");
    eng.AttachCustomBetterInqForTest(biqApi, 410ULL);

    const std::string tapePath = eng.GetTasDirectory() + "\\ut41_skel.mtas";
    const std::string fpPath   = eng.GetTasDirectory() + "\\ut41_skel.fp.bin";
    ::DeleteFileA(tapePath.c_str());
    ::DeleteFileA(fpPath.c_str());

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmd  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    auto finishMockRestart = [&]() {
        g_mockBiq37.status.loading      = 1U;
        g_mockBiq37.status.restartStage = 0;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        callMain(mhMainPtr); // WaitingLeave -> WaitingControl
        g_mockBiq37.status.loading = 0U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        callCmd(cmdCtrlPtr);
        callMain(mhMainPtr); // Latches F0 Sync Barrier!
    };

    // --- Part A: Positive F0 reset of cpLookAt, uCnsLookAtJoint, cpPlLookAtController, cpUpperBodyAdjust, cpPendulum ---
    polluteSkeletonIir();
    EXPECT(eng.StartRecord("ut41_skel", /*viaRestart=*/true), "Test 41(A): StartRecord -r failed");
    callMain(mhMainPtr); // IssueRequest -> WaitingLeave
    finishMockRestart();

    {
        const std::uintptr_t j0 = lookAtPtr + tas::addr::kOffLookAtJointArray;
        const auto* q0 = reinterpret_cast<const float*>(j0 + tas::addr::kOffCnsJointCurQuat);
        const std::uintptr_t u0 = ubaPtr + tas::addr::kOffUbaJointArray;
        const auto* uq0 = reinterpret_cast<const float*>(u0 + tas::addr::kOffCnsJointCurQuat);
        EXPECT(*reinterpret_cast<const float*>(lookAtPtr + tas::addr::kOffLookAtTargetPos) == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(lookAtPtr + tas::addr::kOffLookAtFlagsA) == 0x800U &&
               *reinterpret_cast<const std::uint32_t*>(lookAtPtr + tas::addr::kOffLookAtMinAngA) == 0x3AE4C389U &&
               *reinterpret_cast<const float*>(lookAtPtr + tas::addr::kOffLookAtWeightA) == 1.0f &&
               *reinterpret_cast<const float*>(lookAtPtr + tas::addr::kOffLookAtBlend) == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(j0 + tas::addr::kOffCnsJointSpeed) == 0x3CA3D70AU &&
               q0[0] == 0.0f && q0[1] == 0.0f && q0[2] == 0.0f && q0[3] == 1.0f,
               "Test 41(A): cpLookAt / uCnsLookAtJoint did not snap cleanly to ctor defaults!");
        EXPECT(*reinterpret_cast<const float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlEaseCur) == 0.0f &&
               *reinterpret_cast<const std::uint32_t*>(plLookPtr + tas::addr::kOffPlLookAtCtrlDistD0) == 0x7F7FFFFFU &&
               *reinterpret_cast<const float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlOverrideTimer) == 0.0f &&
               *reinterpret_cast<const float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlOverridePos) == 0.0f &&
               *reinterpret_cast<const float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlBlend1D0) == 0.0f,
               "Test 41(A): cpPlLookAtController did not reset cleanly to ctor defaults!");
        EXPECT(uq0[0] == 0.0f && uq0[1] == 0.0f && uq0[2] == 0.0f && uq0[3] == 1.0f,
               "Test 41(A): cpUpperBodyAdjust / uCnsUBAdJoint curQuat did not snap to identity!");
        EXPECT(*reinterpret_cast<const float*>(pendPtr + tas::addr::kOffPendBobPos) == 0.0f &&
               *reinterpret_cast<const float*>(pendPtr + tas::addr::kOffPendEase2Cur) == 45.0f &&
               *reinterpret_cast<const std::uint8_t*>(pendPtr + tas::addr::kOffPendFlagsD8) == 1U &&
               *reinterpret_cast<const float*>(pendPtr + tas::addr::kOffPendLengthF0) == 200.0f &&
               *reinterpret_cast<const float*>(plPtr + tas::addr::kOffPlPendEaseACur) == 0.0f &&
               *reinterpret_cast<const std::uint8_t*>(plPtr + tas::addr::kOffPlPendFlagA) == 0U &&
               *reinterpret_cast<const std::uint8_t*>(plPtr + tas::addr::kOffPlPendFlagB) == 0U,
               "Test 41(A): cpPendulum / uHuman pendulum eases did not reset cleanly!");
        // Verify ALL DO-NOT-TOUCH sentinels are intact!
        EXPECT(*reinterpret_cast<const std::uint64_t*>(lookAtPtr + 0x00U) == kSentVftLookAt &&
               *reinterpret_cast<const std::uint8_t*>(lookAtPtr + 0x1AE0U) == 1U &&
               *reinterpret_cast<const std::uint64_t*>(j0 + 0x00U) == kSentVftJoint &&
               *reinterpret_cast<const std::uint64_t*>(j0 + 0x158U) == kSentJointPtr &&
               *reinterpret_cast<const std::uint64_t*>(plLookPtr + 0x60U) == kSentEaseVft &&
               *reinterpret_cast<const std::uint64_t*>(plLookPtr + 0x90U) == kSentRefTarget &&
               *reinterpret_cast<const std::uint64_t*>(plLookPtr + 0x178U) == kSentEaseVft &&
               *reinterpret_cast<const std::uint64_t*>(pendPtr + 0x88U) == kSentEaseVft &&
               *reinterpret_cast<const std::uint64_t*>(pendPtr + 0xB0U) == kSentEaseVft &&
               *reinterpret_cast<const std::uint64_t*>(plPtr + 0xE550U) == kSentEaseVft &&
               *reinterpret_cast<const std::uint64_t*>(plPtr + 0xE578U) == kSentEaseVft,
               "Test 41(A): Sentinel vtable / refcounted pointer / initialized flag was overwritten!");
    }

    // Record 2 frames then stop so `ut41_skel` has frames for RerunTo guard test
    callMain(mhMainPtr);
    callMain(mhMainPtr);
    EXPECT(eng.Stop(), "Test 41(A): Stop failed");
    callMain(mhMainPtr);

    // --- Part B: Negative owner/self-pointer guard rejects forged skeleton buffers ---
    polluteSkeletonIir();
    *reinterpret_cast<std::uintptr_t*>(lookAtPtr + tas::addr::kOffLookAtOwner)           = 0x12345678ULL;
    *reinterpret_cast<std::uintptr_t*>(plLookPtr + tas::addr::kOffPlLookAtCtrlLookAtPtr) = 0x12345678ULL;
    *reinterpret_cast<std::uintptr_t*>(ubaPtr + tas::addr::kOffUbaOwner)                 = 0x12345678ULL;
    *reinterpret_cast<std::uintptr_t*>(pendPtr + tas::addr::kOffPendOwner)               = 0x12345678ULL;

    EXPECT(eng.StartPlay("ut41_skel", /*viaRestart=*/true), "Test 41(B): StartPlay -r failed");
    callMain(mhMainPtr);
    finishMockRestart();
    EXPECT(*reinterpret_cast<const float*>(lookAtPtr + tas::addr::kOffLookAtTargetPos) == 512.0f &&
           *reinterpret_cast<const float*>(plLookPtr + tas::addr::kOffPlLookAtCtrlOverrideTimer) == 4.2f &&
           *reinterpret_cast<const float*>(ubaPtr + tas::addr::kOffUbaJointArray + tas::addr::kOffCnsJointCurQuat) == 0.08f &&
           *reinterpret_cast<const float*>(pendPtr + tas::addr::kOffPendBobPos) == 7034.79f &&
           *reinterpret_cast<const float*>(plPtr + tas::addr::kOffPlPendEaseACur) == 0.75f,
           "Test 41(B): Pointer guard failed — forged skeleton component buffer was modified!");
    EXPECT(eng.Stop(), "Test 41(B): Stop failed");
    callMain(mhMainPtr);

    // --- Part C: Mid-flight Restart/RerunTo/Verify10 double-click guard ---
    g_mockBiq37.restartCount = 0U;
    EXPECT(eng.RerunTo(1U, true, 66845U), "Test 41(C): Initial RerunTo failed");
    callMain(mhMainPtr); // IssueRequest -> RequestRestart (#1) -> WaitingLeave
    EXPECT(g_mockBiq37.restartCount == 1U && eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 41(C): Initial RerunTo did not enter Restarting (cnt=%u)", g_mockBiq37.restartCount);

    // Simulate user double-clicking RerunTo / Play -r / Verify10 while Restarting is in-flight!
    EXPECT(eng.RerunTo(1U, true, 66845U), "Test 41(C): Queue duplicate RerunTo");
    EXPECT(eng.StartPlay("ut41_skel", /*viaRestart=*/true), "Test 41(C): Queue duplicate StartPlay -r");
    EXPECT(eng.StartVerify10("ut41_skel", 66845U, 2U), "Test 41(C): Queue duplicate Verify10");
    callMain(mhMainPtr);
    EXPECT(g_mockBiq37.restartCount == 1U && eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
           "Test 41(C): Mid-flight duplicate Restart/RerunTo/Verify10 clobbered active restart (cnt=%u mode=%u)!",
           g_mockBiq37.restartCount, static_cast<unsigned>(eng.GetStatusSnapshot().mode));
    finishMockRestart();
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing,
           "Test 41(C): Original RerunTo did not finish cleanly after ignoring duplicates!");
    EXPECT(eng.Stop(), "Test 41(C): Stop failed");
    callMain(mhMainPtr);

    // --- Part D: Telemetry guard skips uMhCamera-only fields on non-uMhCamera cutscene/taxi cameras ---
    {
        const std::uintptr_t synthPage  = exeBase + kRvaSynthDtiPage;
        const std::uintptr_t vftAddr    = synthPage + 0x000U;
        const std::uintptr_t getDtiAddr = synthPage + 0x100U;
        const std::uintptr_t dtiAddr    = synthPage + 0x200U;
        const std::uintptr_t nameDemo   = synthPage + 0x300U;
        const std::uintptr_t nameMhCam  = synthPage + 0x340U;
        std::memcpy(reinterpret_cast<char*>(nameDemo),  "uCameraDemo", 12U);
        std::memcpy(reinterpret_cast<char*>(nameMhCam), "uMhCamera",   10U);
        // Emit `lea rax, [rip + disp32]; ret` at getDtiAddr returning dtiAddr
        auto* code = reinterpret_cast<std::uint8_t*>(getDtiAddr);
        const std::int32_t disp = static_cast<std::int32_t>(static_cast<std::intptr_t>(dtiAddr) -
                                                            static_cast<std::intptr_t>(getDtiAddr + 7U));
        code[0] = 0x48U; code[1] = 0x8DU; code[2] = 0x05U;
        std::memcpy(code + 3U, &disp, 4U);
        code[7] = 0xC3U;
        *reinterpret_cast<std::uintptr_t*>(vftAddr + 0x20U) = getDtiAddr;
        *reinterpret_cast<std::uintptr_t*>(dtiAddr + 0x08U) = nameDemo;
        *reinterpret_cast<std::uintptr_t*>(dtiAddr + 0x20U) = 0U;

        *reinterpret_cast<std::uintptr_t*>(camUnitPtr + 0x00U)               = vftAddr;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamEyePos)     = 11.5f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamLookAtPos)  = 22.5f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamPitch)      = 1.25f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamYaw)        = -0.75f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamForward)    = 0.5f;
        *reinterpret_cast<float*>(camUnitPtr + tas::addr::kOffCamSpringCur)  = 99.0f;

        tas::TasTelemetrySnapshot snapDemo{};
        EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 0U, 0U, 0U, snapDemo), "Test 41(D1): CollectTelemetrySEH failed");
        EXPECT(snapDemo.hasCamera == 1U &&
               snapDemo.camEyePos[0] == 11.5f && snapDemo.camLookAtPos[0] == 22.5f &&
               snapDemo.camPitch == 0.0f && snapDemo.camYaw == 0.0f &&
               snapDemo.diag.camFwd[0] == 0.0f && snapDemo.diag.camSpringPos[0] == 0.0f,
               "Test 41(D1): Non-uMhCamera DTI ('uCameraDemo') leaked uMhCamera-only fields (pitch=%.2f fwd=%.2f)!",
               snapDemo.camPitch, snapDemo.diag.camFwd[0]);

        // Now switch DTI name to "uMhCamera" -> uMhCamera-specific fields MUST be read!
        *reinterpret_cast<std::uintptr_t*>(dtiAddr + 0x08U) = nameMhCam;
        tas::TasTelemetrySnapshot snapMh{};
        EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 0U, 0U, 0U, snapMh), "Test 41(D2): CollectTelemetrySEH failed");
        EXPECT(snapMh.hasCamera == 1U && snapMh.camPitch == 1.25f && snapMh.camYaw == -0.75f &&
               snapMh.diag.camFwd[0] == 0.5f && snapMh.diag.camSpringPos[0] == 99.0f,
               "Test 41(D2): Genuine uMhCamera DTI failed to read pitch/yaw/diag (pitch=%.2f fwd=%.2f)!",
               snapMh.camPitch, snapMh.diag.camFwd[0]);
    }

    eng.Shutdown();
    ::DeleteFileA(tapePath.c_str());
    ::DeleteFileA(fpPath.c_str());
    ::VirtualFree(fakeExe, 0U, MEM_RELEASE);

    std::printf("[PASS] Frame-0 skeleton IIR reset (cpLookAt/cpPlLookAtController/cpUpperBodyAdjust/cpPendulum), mid-flight restart guard, and non-uMhCamera telemetry guard verified!\n");
    return true;
}

// ---- Test 42: Granular PlMotionInput Cancel/PreBuf Windows, Accurate Hitstop & Fatalis Head Flinch/Break,
//               and Configurable Fixed Deterministic 90 FPS (Engine, Camera dt-ring, .mtas, INI & IPC) ----
bool Test_GranularCancelHitstopFatalisAndMultiFps90() {
    std::printf("[TEST 42] Granular cancel/buf windows, hitstop/Fatalis telemetry accuracy, and fixed 90 FPS...\n");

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

    // --- Part C & D & E: Synthetic MHW Environment (Telemetry Accuracy + Fixed 90 FPS + IPC + .mtas) ---
    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 42: VirtualAlloc reserve failed");
    if (!fakeExe) return false;

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeExeSize;
    struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
    const SynthStub kStubs[tas::addr::kHookCount] = {
        { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 42: commit hook page %zu failed", i);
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
    const std::uintptr_t rvas[] = {
        tas::addr::kRvaSMhMainPtr, tas::addr::kRvaSMhRenderPtr, tas::addr::kRvaSMhPadPtr,
        tas::addr::kRvaSMhKeyboardPtr, tas::addr::kRvaSMhMousePtr, tas::addr::kRvaSMousePtr,
        tas::addr::kRvaSPlayerPtr, tas::addr::kRvaSEnemyPtr, tas::addr::kRvaSQuestPtr,
        tas::addr::kRvaSMhGuiPtr
    };
    for (std::uintptr_t rva : rvas) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>((exeBase + rva) & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 42: commit singleton page failed");
    }

    alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeMhRender(0x20000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeKb(0x4000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeMouse(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePlayer(0x16000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeMotionInput(2U * tas::addr::kPlMotionInputStride, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSEnemy(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeAiEm(0x200U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeEm(0x21000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeEmHp(0x100U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);

    const auto mhMainPtr   = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto mhRenderPtr = reinterpret_cast<std::uintptr_t>(fakeMhRender.data());
    const auto padPtr      = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr       = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr    = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr   = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());
    const auto sPlayerPtr  = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr       = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto miPtr       = reinterpret_cast<std::uintptr_t>(fakeMotionInput.data());
    const auto sEnemyPtr   = reinterpret_cast<std::uintptr_t>(fakeSEnemy.data());
    const auto aiEmPtr     = reinterpret_cast<std::uintptr_t>(fakeAiEm.data());
    const auto emPtr       = reinterpret_cast<std::uintptr_t>(fakeEm.data());
    const auto emHpPtr     = reinterpret_cast<std::uintptr_t>(fakeEmHp.data());
    const auto cmdCtrlPtr  = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
    const auto camSysPtr   = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
    const auto camUnitPtr  = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
    const auto sQuestPtr   = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = mhRenderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSEnemyPtr)      = sEnemyPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 6U;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate)    = 1U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainTargetFps)                = 60.0f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval) = 1U;
    *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
    *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
    *reinterpret_cast<std::uintptr_t*>(plPtr + tas::addr::kOffPlMotionInput)       = miPtr;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)= 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)= plPtr;
    *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)   = plPtr;

    // Wire Fatalis uEm013 in sEnemy
    *reinterpret_cast<std::uintptr_t*>(sEnemyPtr + tas::addr::kOffSEnemyList)      = aiEmPtr;
    *reinterpret_cast<std::uintptr_t*>(aiEmPtr + tas::addr::kOffAiEmParent)        = emPtr;
    *reinterpret_cast<std::uint8_t*>(emPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
    *reinterpret_cast<std::uint32_t*>(emPtr + tas::addr::kOffEmMonsterId)          = tas::addr::kMonsterIdFatalis;
    *reinterpret_cast<std::uintptr_t*>(emPtr + tas::addr::kOffEmHealthMgr)         = emHpPtr;
    *reinterpret_cast<float*>(emHpPtr + tas::addr::kOffHealthMax)                  = 66000.0f;
    *reinterpret_cast<float*>(emHpPtr + tas::addr::kOffHealthCur)                  = 55000.0f;

    // --- Part C: Accurate Hitstop (PRE/RAMP vs POST cooldown + 90 FPS scaling) ---
    {
        *reinterpret_cast<std::int32_t*>(plPtr + tas::addr::kOffPlHitstopState) = -1;
        tas::TasTelemetrySnapshot hsOff{};
        EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 0U, 0U, 0U, hsOff, 60.0f), "Test 42(C): Collect OFF failed");

        // PRE: pre=4, rampDur=4, rampCur=0, post=6, scale=0.01 -> freeze=8F @60FPS (12F @90FPS), post=6F @60FPS (9F @90FPS)
        *reinterpret_cast<std::int32_t*>(plPtr + tas::addr::kOffPlHitstopState)  = 0;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopScale)         = 0.01f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopPreRem)        = 4.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopRampDur)       = 4.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopRampCur)       = 0.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopPostRem)       = 6.0f;

        tas::TasTelemetrySnapshot hsPre60{}, hsPre90{};
        EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 1U, 0U, 0U, hsPre60, 60.0f) &&
               tas::CollectTelemetrySEH(exeBase, exeEnd, 1U, 0U, 0U, hsPre90, 90.0f),
               "Test 42(C): Collect PRE failed");
        EXPECT(std::fabs(hsPre60.hitstopRemainingFrames - 8.0f) < 1e-3f &&
               std::fabs(hsPre60.hitstopPostRemainingFrames - 6.0f) < 1e-3f &&
               std::fabs(hsPre90.hitstopRemainingFrames - 12.0f) < 1e-3f &&
               std::fabs(hsPre90.hitstopPostRemainingFrames - 9.0f) < 1e-3f,
               "Test 42(C): PRE hitstop frame scaling mismatch (60=%.1f/%.1f, 90=%.1f/%.1f)",
               hsPre60.hitstopRemainingFrames, hsPre60.hitstopPostRemainingFrames,
               hsPre90.hitstopRemainingFrames, hsPre90.hitstopPostRemainingFrames);

        // RAMP: state=1, rampCur=1, rampDur=4, scale=0.45 -> freeze=3F @60FPS, still active!
        *reinterpret_cast<std::int32_t*>(plPtr + tas::addr::kOffPlHitstopState)  = 1;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopScale)         = 0.45f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopPreRem)        = 0.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopRampCur)       = 1.0f;
        tas::TasTelemetrySnapshot hsRamp60{};
        EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 2U, 0U, 0U, hsRamp60, 60.0f) &&
               std::fabs(hsRamp60.hitstopRemainingFrames - 3.0f) < 1e-3f,
               "Test 42(C): RAMP remaining freeze mismatch (got %.2f)", hsRamp60.hitstopRemainingFrames);

        // POST: state=2, scale=1.0, post=5.0 -> freeze=0F (NOT frozen!), postCd=5F @60 (7.5F @90)
        *reinterpret_cast<std::int32_t*>(plPtr + tas::addr::kOffPlHitstopState)  = 2;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopScale)         = 1.0f;
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffPlHitstopPostRem)       = 5.0f;
        tas::TasTelemetrySnapshot hsPost60{}, hsPost90{};
        EXPECT(tas::CollectTelemetrySEH(exeBase, exeEnd, 3U, 0U, 0U, hsPost60, 60.0f) &&
               tas::CollectTelemetrySEH(exeBase, exeEnd, 3U, 0U, 0U, hsPost90, 90.0f),
               "Test 42(C): Collect POST failed");
        EXPECT(hsPost60.hitstopRemainingFrames == 0.0f &&
               std::fabs(hsPost60.hitstopPostRemainingFrames - 5.0f) < 1e-3f &&
               std::fabs(hsPost90.hitstopPostRemainingFrames - 7.5f) < 1e-3f,
               "Test 42(C): POST hitstop should have 0 freeze frames and 5.0/7.5 post cooldown");

        tas::TasCondStepSpec spHsIn{};  spHsIn.kind  = tas::TasCondStepKind::HitstopEnter;
        tas::TasCondStepSpec spHsOut{}; spHsOut.kind = tas::TasCondStepKind::HitstopExit;
        EXPECT(tas::EvaluateCondStep(spHsIn, hsOff, hsOff, hsPre60, false, 1U).triggered,
               "Test 42(C): HitstopEnter should trigger on PRE");
        EXPECT(!tas::EvaluateCondStep(spHsIn, hsOff, hsOff, hsPost60, false, 1U).triggered,
               "Test 42(C): HitstopEnter must NOT trigger on POST (scale=1.0x)");
        EXPECT(!tas::EvaluateCondStep(spHsOut, hsPre60, hsPre60, hsRamp60, true, 1U).triggered,
               "Test 42(C): HitstopExit must NOT trigger during RAMP");
        EXPECT(tas::EvaluateCondStep(spHsOut, hsPre60, hsRamp60, hsPost60, true, 2U).triggered,
               "Test 42(C): HitstopExit MUST trigger on entering POST (first 1.0x movement frame)");
        *reinterpret_cast<std::int32_t*>(plPtr + tas::addr::kOffPlHitstopState) = -1;
    }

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

    // --- Part E: Configurable Fixed Deterministic 90 FPS (Engine, Camera dt-ring, VSync bypass/restore, .mtas, INI, IPC) ---
    g_mockBiq37 = MockBiqLoadoutState{};
    g_mockBiq37.status.ready           = 1U;
    g_mockBiq37.status.enabled         = 1U;
    g_mockBiq37.status.characterLinked = 1U;
    g_mockBiq37.status.startupReady    = 1U;
    g_mockBiq37.status.stage           = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;

    BetterINQ_ApiV1 biqApi{};
    biqApi.structSize       = sizeof(BetterINQ_ApiV1);
    biqApi.version          = BETTERINQ_API_VERSION_1;
    biqApi.Release          = &MockBiq37_Release;
    biqApi.GetStatus        = &MockBiq37_GetStatus;
    biqApi.GetCommandStatus = &MockBiq37_GetCommandStatus;
    biqApi.RequestRestart   = &MockBiq37_RequestRestart;

    MhwRngHostApi host{};
    host.apiVersion      = kMhwRngApiVersion;
    host.structSize      = sizeof(MhwRngHostApi);
    host.exeBase         = exeBase;
    host.exeEnd          = exeEnd;
    host.GetSubPluginDir = &Fake_GetSubPluginDir;
    host.Log             = &Fake_Log;
    host.ChatPrint       = &Fake_ChatPrint;
    host.ChatPrintf      = &Fake_ChatPrintf;
    host.ChatPrintAsync  = &Fake_ChatPrintAsync;
    host.ChatPrintfAsync = &Fake_ChatPrintfAsync;
    host.SetEngineMode   = &Fake_SetEngineMode;
    host.GetEngineMode   = &Fake_GetEngineMode;
    host.ResetEpoch      = &Fake_ResetEpoch;
    host.GetMasterSeed   = &Fake_GetMasterSeed;

    ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
    ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\mhw_tas.ini");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ut42_fps90.mtas");
    ::DeleteFileA("build\\test_tas_engine_tmp\\tas\\ut42_fps90.fp.bin");

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&host, 1U), "Test 42(E): Init failed");
    eng.AttachCustomBetterInqForTest(biqApi, 420ULL);

    const std::string iniPath  = eng.GetTasDirectory() + "\\mhw_tas.ini";
    const std::string tapePath = eng.GetTasDirectory() + "\\ut42_fps90.mtas";
    const std::string fpPath   = eng.GetTasDirectory() + "\\ut42_fps90.fp.bin";
    struct Cleanup42 {
        tas::TasEngine& e;
        std::string ini, tape, fp;
        void* exeMem;
        ~Cleanup42() {
            e.Shutdown();
            ::DeleteFileA(ini.c_str());
            ::DeleteFileA(tape.c_str());
            ::DeleteFileA(fp.c_str());
            if (exeMem) ::VirtualFree(exeMem, 0U, MEM_RELEASE);
        }
    } cleanup42{ eng, iniPath, tapePath, fpPath, fakeExe };

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCmd  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

    // 1. Out-of-range FPS rejected; IPC `SetTargetFps(90.0f)` updates runtime, SHM, and `mhw_tas.ini`!
    std::string fpsErr;
    EXPECT(!eng.SetTargetFps(10.0f, &fpsErr) && !eng.SetTargetFps(500.0f, &fpsErr),
           "Test 42(E1): Out-of-range FPS must be rejected");
    EXPECT(std::fabs(eng.GetTargetFps() - 60.0f) < 1e-3f, "Test 42(E1): Default targetFps should be 60");

    {
        std::atomic<bool> pumpRun{ true };
        std::thread pumper([&]() {
            while (pumpRun.load(std::memory_order_acquire)) {
                callMain(mhMainPtr);
                ::Sleep(5U);
            }
        });
        studio::StudioIpcClient cli;
        struct Guard42 {
            std::atomic<bool>& r; std::thread& t; studio::StudioIpcClient& c;
            ~Guard42() { c.Disconnect(); r.store(false, std::memory_order_release); if (t.joinable()) t.join(); }
        } guard{ pumpRun, pumper, cli };

        EXPECT(cli.Connect(::GetCurrentProcessId()), "Test 42(E1): IPC connect failed: %s", cli.LastError().c_str());
        std::string rpcMsg;
        EXPECT(cli.SetTargetFps(90.0f, &rpcMsg), "Test 42(E1): IPC SetTargetFps(90) failed: %s", cli.LastError().c_str());
        ::Sleep(25U);
        tas::TasShmBody shm{};
        EXPECT(cli.PollShm(shm) && std::fabs(shm.targetFps - 90.0f) < 1e-3f,
               "Test 42(E1): SHM targetFps should be 90.0f (got %.2f)", shm.targetFps);
    }

    std::string iniText;
    EXPECT(ReadTextFileToString(iniPath.c_str(), iniText) &&
           iniText.find("target_fps = 90.00") != std::string::npos,
           "Test 42(E1): mhw_tas.ini did not persist target_fps = 90.00:\n%s", iniText.c_str());

    // 2. Record 3 frames via Frame-0 Sync Barrier at 90 FPS -> verify sMhMain regs, VSync bypass, cam dt ring, virtual clock!
    *reinterpret_cast<std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs)    = 10000ULL;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainWallFrame) = 100U;
    EXPECT(eng.StartRecord("ut42_fps90", /*viaRestart=*/true), "Test 42(E2): StartRecord -r failed");
    callMain(mhMainPtr); // IssueRequest -> WaitingLeave
    g_mockBiq37.status.loading      = 1U;
    g_mockBiq37.status.restartStage = 0;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
    callMain(mhMainPtr); // WaitingLeave -> WaitingControl
    g_mockBiq37.status.loading = 0U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
    callCmd(cmdCtrlPtr);
    callMain(mhMainPtr); // Latches Frame-0 Sync Barrier @ 90 FPS!

    // Changing FPS mid-recording MUST be rejected
    EXPECT(!eng.SetTargetFps(60.0f, &fpsErr), "Test 42(E2): SetTargetFps while Recording must fail");

    // Verify 90 FPS registers & VSync bypass (`swapInterval=0`) & camera dt ring (`1/90`)
    const float expDt60 = 60.0f / 90.0f;
    const float expDtSec = 1.0f / 90.0f;
    const std::uint64_t f0WallMs = *reinterpret_cast<const std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs);
    EXPECT(*reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate) == 0U &&
           std::fabs(*reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainFpsLimit) - 90.0f) < 1e-3f &&
           std::fabs(*reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainTargetFps) - 60.0f) < 1e-3f &&
           std::fabs(*reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainDeltaTime) - expDt60) < 1e-5f &&
           std::fabs(*reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainDeltaSec) - expDtSec) < 1e-5f &&
           *reinterpret_cast<const std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval) == 0U,
           "Test 42(E2): 90 FPS sMhMain/sMhRender timing registers mismatch (fix=%u lim=%.2f dt60=%.6f dtSec=%.6f vsync=%u)",
           static_cast<unsigned>(*reinterpret_cast<const std::uint8_t*>(mhMainPtr + tas::addr::kOffMainFixedFrameRate)),
           *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainFpsLimit),
           *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainDeltaTime),
           *reinterpret_cast<const float*>(mhMainPtr + tas::addr::kOffMainDeltaSec),
           *reinterpret_cast<const std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval));

    const auto* camRing = reinterpret_cast<const float*>(camUnitPtr + tas::addr::kOffCamDtRing);
    EXPECT(std::fabs(camRing[0] - expDtSec) < 1e-6f && std::fabs(camRing[49] - expDtSec) < 1e-6f,
           "Test 42(E2): uMhCamera 50-slot dt ring not seeded with 1/90s (slot0=%.6f slot49=%.6f)",
           camRing[0], camRing[49]);

    // Advance 3 more frames -> virtual wallMs must advance by floor(3*1000/90) = 33 ms
    callMain(mhMainPtr);
    callMain(mhMainPtr);
    callMain(mhMainPtr);
    const std::uint64_t f3WallMs = *reinterpret_cast<const std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs);
    EXPECT((f3WallMs - f0WallMs) == 33ULL,
           "Test 42(E2): 90 FPS virtual clock 3-frame delta expected 33ms, got %llu ms",
           static_cast<unsigned long long>(f3WallMs - f0WallMs));

    // Stop -> auto-saves `ut42_fps90.mtas` with `fps = 90.0000` and restores VSync `swapInterval = 1`!
    EXPECT(eng.Stop(), "Test 42(E2): Stop failed");
    callMain(mhMainPtr);
    EXPECT(*reinterpret_cast<const std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval) == 1U,
           "Test 42(E2): Stop did not restore sMhRender swapInterval=1!");

    {
        tas::PagedFrameBuffer loadedBuf;
        tas::TasTapeMeta loadedMeta{};
        std::vector<tas::TasTapeMarker> loadedMks;
        std::string loadErr;
        EXPECT(tas::LoadTapeMtas(tapePath.c_str(), loadedBuf, loadedMeta, loadedMks, &loadErr) &&
               std::fabs(loadedMeta.fps - 90.0f) < 1e-3f && loadedBuf.size() >= 3U,
               "Test 42(E3): Saved ut42_fps90.mtas did not preserve fps=90 (got %.2f, frames=%u, err=%s)",
               loadedMeta.fps, loadedBuf.size(), loadErr.c_str());
    }

    // 3. Switch back to 60 FPS -> load `ut42_fps90` -> engine auto-adopts `targetFps = 90.0f` from `[meta] fps`!
    EXPECT(eng.SetTargetFps(60.0f, &fpsErr) && std::fabs(eng.GetTargetFps() - 60.0f) < 1e-3f,
           "Test 42(E3): Reset to 60 FPS failed");
    EXPECT(eng.LoadTape("ut42_fps90"), "Test 42(E3): LoadTape(ut42_fps90) enqueue failed");
    callMain(mhMainPtr);
    const auto stAfterLoad = eng.GetStatusSnapshot();
    EXPECT(std::fabs(stAfterLoad.targetFps - 90.0f) < 1e-3f &&
           std::fabs(stAfterLoad.tapeFps - 90.0f) < 1e-3f,
           "Test 42(E3): LoadTape did not auto-adopt 90 FPS from tape [meta] fps (target=%.2f tape=%.2f)",
           stAfterLoad.targetFps, stAfterLoad.tapeFps);

    std::printf("[PASS] Granular cancel/pre-input buffer masks, accurate hitstop/Fatalis telemetry, and fixed deterministic 90 FPS verified!\n");
    return true;
}

// ---- Test 43: Safety Guardrails (Rolling Auto-Backups in tas\backups\, AbortRecord No-Overwrite,
//               and Explicit RebaselineFp / Save Desync Clear via Direct Engine & Studio IPC) ----
bool Test_AutoBackupAbortRecordAndRebaselineFp() {
    std::printf("[TEST 43] Rolling auto-backups, AbortRecord discard guardrail, and RebaselineFp...\n");

    constexpr std::size_t kFakeExeSize = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "Test 43: VirtualAlloc reserve failed");
    if (!fakeExe) return false;

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeExeSize;
    struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
    const SynthStub kStubs[tas::addr::kHookCount] = {
        { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
        { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
        { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
        { 1U, { 0xC3 } }
    };
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "Test 43: commit hook page %zu failed", i);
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
    const std::uintptr_t rvas[] = {
        tas::addr::kRvaSMhMainPtr, tas::addr::kRvaSMhRenderPtr, tas::addr::kRvaSMhPadPtr,
        tas::addr::kRvaSMhKeyboardPtr, tas::addr::kRvaSMhMousePtr, tas::addr::kRvaSMousePtr,
        tas::addr::kRvaSPlayerPtr, tas::addr::kRvaSQuestPtr
    };
    for (std::uintptr_t rva : rvas) {
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>((exeBase + rva) & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "Test 43: commit singleton page failed");
    }

    alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeMhRender(0x20000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePad(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeKb(0x4000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeMouse(0x2000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakePlayer(0x16000U, 0U);
    alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);

    const auto mhMainPtr   = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    const auto mhRenderPtr = reinterpret_cast<std::uintptr_t>(fakeMhRender.data());
    const auto padPtr      = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto kbPtr       = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto mousePtr    = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto sMousePtr   = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());
    const auto sPlayerPtr  = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto plPtr       = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto sQuestPtr   = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = mhRenderPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 6U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 6U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainTargetFps)                = 60.0f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)            = 0x0EU;
    *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)               = 0x01U;
    *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
    *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U)                             = 2U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU)                             = 66845U;
    *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U)                             = 2U;

    MhwRngHostApi host{};
    host.apiVersion      = kMhwRngApiVersion;
    host.structSize      = sizeof(MhwRngHostApi);
    host.exeBase         = exeBase;
    host.exeEnd          = exeEnd;
    host.GetSubPluginDir = &Fake_GetSubPluginDir;
    host.Log             = &Fake_Log;
    host.ChatPrint       = &Fake_ChatPrint;
    host.ChatPrintf      = &Fake_ChatPrintf;
    host.ChatPrintAsync  = &Fake_ChatPrintAsync;
    host.ChatPrintfAsync = &Fake_ChatPrintfAsync;
    host.SetEngineMode   = &Fake_SetEngineMode;
    host.GetEngineMode   = &Fake_GetEngineMode;
    host.ResetEpoch      = &Fake_ResetEpoch;
    host.GetMasterSeed   = &Fake_GetMasterSeed;

    auto& eng = tas::TasEngine::Instance();
    EXPECT(eng.Init(&host, 1U), "Test 43: Init failed");

    const std::string tasDir = eng.GetTasDirectory();
    const std::string bkDir  = tasDir + "\\backups";
    const std::string tapePath = tasDir + "\\ut43_safe.mtas";
    const std::string fpPath   = tasDir + "\\ut43_safe.fp.bin";

    auto cleanBackups = [&]() {
        WIN32_FIND_DATAA fd{};
        HANDLE h = ::FindFirstFileA((bkDir + "\\*").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0U) {
                    ::DeleteFileA((bkDir + "\\" + fd.cFileName).c_str());
                }
            } while (::FindNextFileA(h, &fd) != 0);
            ::FindClose(h);
        }
        ::RemoveDirectoryA(bkDir.c_str());
    };
    cleanBackups();
    ::DeleteFileA(tapePath.c_str());
    ::DeleteFileA(fpPath.c_str());

    struct Cleanup43 {
        tas::TasEngine& e;
        std::string tp, fp, bk;
        void* exeMem;
        ~Cleanup43() {
            e.Shutdown();
            WIN32_FIND_DATAA fd{};
            HANDLE h = ::FindFirstFileA((bk + "\\*").c_str(), &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0U) {
                        ::DeleteFileA((bk + "\\" + fd.cFileName).c_str());
                    }
                } while (::FindNextFileA(h, &fd) != 0);
                ::FindClose(h);
            }
            ::RemoveDirectoryA(bk.c_str());
            ::DeleteFileA(tp.c_str());
            ::DeleteFileA(fp.c_str());
            if (exeMem) ::VirtualFree(exeMem, 0U, MEM_RELEASE);
        }
    } cleanup43{ eng, tapePath, fpPath, bkDir, fakeExe };

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);

    // 1. Seed initial 4-frame `ut43_safe.mtas` + stale pre-fix `.fp.bin` (mismatched emHeadBreakHp = 1000.0f)
    {
        tas::PagedFrameBuffer seedBuf;
        for (int i = 0; i < 4; ++i) {
            tas::TasFrame f{};
            f.flags = tas::kTasFrameFlagHasPad0;
            f.pad[0].on = tas::kPadBitY;
            EXPECT(seedBuf.pushBack(f), "Test 43(1): seed pushBack failed");
        }
        tas::TasTapeMeta meta{};
        meta.questId = 66845U;
        meta.fps     = 60.0f;
        std::vector<tas::TasTapeMarker> mks;
        std::string err;
        EXPECT(tas::SaveTapeMtas(tapePath.c_str(), seedBuf, meta, mks, &err),
               "Test 43(1): SaveTapeMtas failed: %s", err.c_str());

        std::vector<tas::TasDesyncFingerprint> staleFps(4U);
        for (std::uint32_t i = 0U; i < 4U; ++i) {
            staleFps[i].frame = i;
            staleFps[i].emHeadBreakHp = 1000.0f; // stale pre-fix artillery topple slot!
            staleFps[i].stateHash32   = 0xDEADBEEFU + i;
        }
        EXPECT(tas::SaveFingerprintsBin(fpPath.c_str(), staleFps.data(), staleFps.size(), &err),
               "Test 43(1): SaveFingerprintsBin failed: %s", err.c_str());
    }

    // 2. Accidental Recording -> `AbortRecord()` MUST discard unsaved recording WITHOUT clobbering 4F disk tape
    //    AND automatically reload the untouched 4F disk tape back into memory!
    EXPECT(eng.StartRecord("ut43_safe", /*viaRestart=*/false), "Test 43(2): StartRecord failed");
    callMain(mhMainPtr); // Enter Recording & start F0
    callMain(mhMainPtr); // Commit F0 (1F recorded in memory, hasUnsavedRecording = true)
    EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Recording && eng.GetStatusSnapshot().totalFrames == 1U,
           "Test 43(2): Expected 1F in-memory recording");

    EXPECT(eng.AbortRecord(), "Test 43(2): AbortRecord failed");
    callMain(mhMainPtr); // Discards 1F recording, does NOT save, reloads original 4F from disk!
    {
        const auto st = eng.GetStatusSnapshot();
        EXPECT(st.mode == tas::EngineMode::Idle && st.totalFrames == 4U,
               "Test 43(2): AbortRecord did not restore original 4F tape (mode=%u frames=%u)",
               static_cast<unsigned>(st.mode), st.totalFrames);
        tas::PagedFrameBuffer diskBuf;
        tas::TasTapeMeta diskMeta{};
        std::vector<tas::TasTapeMarker> diskMks;
        std::string err;
        EXPECT(tas::LoadTapeMtas(tapePath.c_str(), diskBuf, diskMeta, diskMks, &err) && diskBuf.size() == 4U,
               "Test 43(2): AbortRecord clobbered 4F disk tape!");
    }

    // 3. Overwrite `ut43_safe` via Recording + Stop -> AutoSave MUST back up previous 4F into `tas\backups\` first!
    //    (Also test rolling backup cap <= 20 by performing 22 saves without touching sibling tape `ut43_safe_v2`!)
    {
        // Plant sibling backup `ut43_safe_v2_20260101_000000.mtas` to prove prefix-safe rolling prune!
        ::CreateDirectoryA(bkDir.c_str(), nullptr);
        FILE* sib = nullptr;
        EXPECT(fopen_s(&sib, (bkDir + "\\ut43_safe_v2_20260101_000000.mtas").c_str(), "wb") == 0 && sib != nullptr,
               "Test 43(3): create sibling backup failed");
        std::fputs("[meta]\nformat_version = 1\n", sib);
        std::fclose(sib);

        // Save 4F tape 22 times via SaveTape -> must auto-backup and cap ut43_safe backups at 20 while preserving sibling!
        for (int k = 0; k < 22; ++k) {
            EXPECT(eng.SaveTape("ut43_safe"), "Test 43(3): SaveTape #%d failed", k);
            callMain(mhMainPtr);
        }

        int ownBkCount = 0;
        bool siblingIntact = false;
        WIN32_FIND_DATAA fd{};
        HANDLE h = ::FindFirstFileA((bkDir + "\\*.mtas").c_str(), &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                const std::string fn(fd.cFileName);
                if (fn == "ut43_safe_v2_20260101_000000.mtas") {
                    siblingIntact = true;
                } else if (fn.compare(0U, 10U, "ut43_safe_") == 0) {
                    ++ownBkCount;
                }
            } while (::FindNextFileA(h, &fd) != 0);
            ::FindClose(h);
        }
        EXPECT(ownBkCount == 20 && siblingIntact,
               "Test 43(3): Rolling backup cap/prefix isolation failed (own=%d sibling=%d)",
               ownBkCount, siblingIntact ? 1 : 0);
    }

    // 4. Full Play against stale `.fp.bin` triggers Desync -> IPC `RebaselineFp` updates `.fp.bin` & clears Desync ->
    //    subsequent Play reports 0 Desyncs!
    {
        EXPECT(eng.StartPlay("ut43_safe", /*viaRestart=*/false), "Test 43(4): StartPlay #1 failed");
        // Advance 2 frames only (partial replay) -> RebaselineFp via IPC MUST reject!
        callMain(mhMainPtr); // StartPlay + F0
        callMain(mhMainPtr); // Finalize F0 (desync vs stale 1000.0!), start F1
        EXPECT(eng.GetStatusSnapshot().hasFirstDivergence,
               "Test 43(4): Replay against stale .fp.bin should report initial desync");

        // Advance remaining frames to auto-pause at F4 (full 4/4 recFingerprints_ captured!)
        callMain(mhMainPtr); // Finalize F1, start F2
        callMain(mhMainPtr); // Finalize F2, start F3 (sets pendingAutoPause_)
        callMain(mhMainPtr); // Finalize F3 (4/4!), auto-pauses at F4!
        {
            const auto st = eng.GetStatusSnapshot();
            EXPECT(st.mode == tas::EngineMode::Paused && st.recFingerprintCount == 4U && st.hasFirstDivergence,
                   "Test 43(4): Expected Paused @ F4 with 4 recFPs & stale desync (mode=%u recFp=%u div=%d)",
                   static_cast<unsigned>(st.mode), st.recFingerprintCount, st.hasFirstDivergence ? 1 : 0);
        }

        // Invoke `RebaselineFp` through real Studio IPC Named Pipe!
        std::atomic<bool> pumpRun{ true };
        std::thread pumper([&]() {
            while (pumpRun.load(std::memory_order_acquire)) {
                callMain(mhMainPtr);
                ::Sleep(5U);
            }
        });
        studio::StudioIpcClient cli;
        struct Guard43 {
            std::atomic<bool>& r; std::thread& t; studio::StudioIpcClient& c;
            ~Guard43() { c.Disconnect(); r.store(false, std::memory_order_release); if (t.joinable()) t.join(); }
        } guard{ pumpRun, pumper, cli };

        EXPECT(cli.Connect(::GetCurrentProcessId()), "Test 43(4): StudioIpcClient connect failed: %s", cli.LastError().c_str());
        std::string rbMsg;
        EXPECT(cli.RebaselineFp(&rbMsg), "Test 43(4): IPC RebaselineFp failed: %s", cli.LastError().c_str());
        ::Sleep(25U);
        tas::TasShmBody shm{};
        EXPECT(cli.PollShm(shm) &&
               (shm.flags & tas::kShmFlagHasDivergence) == 0U &&
               shm.refFpCount == 4U,
               "Test 43(4): RebaselineFp did not immediately clear SHM divergence flag / update refFpCount!");
    }

    // Re-play `ut43_safe` from F0 -> MUST match new baseline with 0 Desyncs!
    EXPECT(eng.StartPlay("ut43_safe", /*viaRestart=*/false), "Test 43(4): StartPlay #2 failed");
    for (int t = 0; t < 5; ++t) callMain(mhMainPtr);
    {
        const auto st2 = eng.GetStatusSnapshot();
        EXPECT(st2.mode == tas::EngineMode::Paused && st2.recFingerprintCount == 4U && !st2.hasFirstDivergence,
               "Test 43(4): Replay after RebaselineFp still reported desync (mode=%u recFp=%u div=%d)!",
               static_cast<unsigned>(st2.mode), st2.recFingerprintCount, st2.hasFirstDivergence ? 1 : 0);
    }

    std::printf("[PASS] Rolling auto-backups (cap 20 + prefix isolation), AbortRecord no-overwrite reload, and RebaselineFp verified!\n");
    return true;
}

// ---- Test 44: Turbo Tier-2 Backend `cDraw` Neutralizer (`sRender::dispatchRenderWorkers`),
//               `RenderSkipController`, DX11/DX12 Neutralizers, Parity Handoff,
//               9-Hook Integration, Zero-D3D-Mutation Guard, IPC SetFfMode & INI Persistence ----
struct MockDispatchRender44 {
    std::uint32_t  origCalls        = 0U;
    std::uintptr_t lastSMhRender    = 0U;
};

MockDispatchRender44 g_mockDispatch44{};

void __fastcall FakeDispatchRenderOrig44(std::uintptr_t sMhRender) {
    ++g_mockDispatch44.origCalls;
    g_mockDispatch44.lastSMhRender = sMhRender;
}

bool Test_TurboTier2RenderSkip_StateMachineHooksIpcAndIni() {
    std::printf("[TEST 44] Turbo Tier-2 Backend cDraw Neutralizer (sRender::dispatchRenderWorkers Hook #8, DX11/DX12, IPC & INI)...\n");

    // --- Part A: Pure `RenderSkipController`, Parity Handoff & DX11/DX12 `cDraw` Neutralizer Unit Tests ---
    {
        EXPECT(tas::ClampFfPreviewMs(0U, 250U) == 250U, "Test 44(A0): ClampFfPreviewMs(0) must keep current");
        EXPECT(tas::ClampFfPreviewMs(1U) == tas::kTasFfPreviewMinMs, "Test 44(A0): ClampFfPreviewMs(1) -> 16");
        EXPECT(tas::ClampFfPreviewMs(9999U) == tas::kTasFfPreviewMaxMs, "Test 44(A0): ClampFfPreviewMs(9999) -> 1000");
        EXPECT(tas::ClampFfPreviewMs(200U) == 200U, "Test 44(A0): ClampFfPreviewMs(200) -> 200");
        EXPECT(std::strcmp(tas::FfModeName(tas::TasFfMode::Render), "render") == 0 &&
               std::strcmp(tas::FfModeName(tas::TasFfMode::RenderSkip), "skip") == 0,
               "Test 44(A0): FfModeName mismatch");

        // A1. Guard rejections
        tas::RenderSkipTickInput baseIn{};
        baseIn.ffMode            = tas::TasFfMode::RenderSkip;
        baseIn.turboActive       = true;
        baseIn.modeAllowsSkip    = true;
        baseIn.isActiveSimTick   = true;
        baseIn.isRestartOrLoad   = false;
        baseIn.isPaused          = false;
        baseIn.pendingAutoPause  = false;
        baseIn.approachingStop   = false;
        baseIn.previewIntervalMs = 100U;
        baseIn.nowMs             = 0ULL;
        baseIn.drawBufParity     = 0U;
        baseIn.renderingBusy     = false;

        EXPECT(tas::RenderSkipController::EvaluateWantRenderSkip(baseIn), "Test 44(A1): baseIn should want skip");
        { auto t = baseIn; t.ffMode = tas::TasFfMode::Render;   EXPECT(!tas::RenderSkipController::EvaluateWantRenderSkip(t), "Test 44(A1): Render mode rejected"); }
        { auto t = baseIn; t.turboActive = false;               EXPECT(!tas::RenderSkipController::EvaluateWantRenderSkip(t), "Test 44(A1): !turbo rejected"); }
        { auto t = baseIn; t.modeAllowsSkip = false;            EXPECT(!tas::RenderSkipController::EvaluateWantRenderSkip(t), "Test 44(A1): Idle/Rec/Restart rejected"); }
        { auto t = baseIn; t.isActiveSimTick = false;           EXPECT(!tas::RenderSkipController::EvaluateWantRenderSkip(t), "Test 44(A1): idle sim tick rejected"); }
        { auto t = baseIn; t.isRestartOrLoad = true;            EXPECT(!tas::RenderSkipController::EvaluateWantRenderSkip(t), "Test 44(A1): restart/load rejected"); }
        { auto t = baseIn; t.isPaused = true;                   EXPECT(!tas::RenderSkipController::EvaluateWantRenderSkip(t), "Test 44(A1): paused rejected"); }

        // A2. Preview cadence, nowMs == 0 edge case, clock wrap & exit boundaries (sync mParallelRendering=0)
        tas::RenderSkipController ctrl{};
        EXPECT(!ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick() && !ctrl.ConsumeDispatchSkip(0U, false),
               "Test 44(A2): Fresh controller must be inactive and pass through");

        // First active tick (even at nowMs == 0ULL!) MUST render a full 3D preview frame
        auto in = baseIn;
        in.nowMs         = 0ULL;
        in.drawBufParity = 0U; // beginFrame flips 0 -> 1
        ctrl.OnMainTick(in);
        EXPECT(ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick() &&
               !ctrl.ConsumeDispatchSkip(/*curParity=*/1U, /*parallel=*/false) &&
               ctrl.PreviewFrameCount() == 1ULL && ctrl.SkippedFrameCount() == 0ULL,
               "Test 44(A2): First tick (nowMs=0) must render preview (act=%d skip=%d prev=%llu)",
               ctrl.IsActive() ? 1 : 0, ctrl.ShouldSkipQueuedThisTick() ? 1 : 0,
               static_cast<unsigned long long>(ctrl.PreviewFrameCount()));

        // Next 5 ticks within 100ms window MUST skip; second ConsumeDispatchSkip in same parity returns false!
        std::uint32_t parity = 1U;
        for (std::uint64_t t = 15ULL; t <= 75ULL; t += 15ULL) {
            in.nowMs         = t;
            in.drawBufParity = parity;
            ctrl.OnMainTick(in);
            parity ^= 1U; // beginFrame flip
            EXPECT(ctrl.IsActive() && ctrl.ShouldSkipQueuedThisTick(),
                   "Test 44(A2 t=%llu): Expected skip queued inside preview interval", static_cast<unsigned long long>(t));
            EXPECT(ctrl.ConsumeDispatchSkip(parity, /*parallel=*/false) &&
                   !ctrl.ConsumeDispatchSkip(parity, /*parallel=*/false),
                   "Test 44(A2 t=%llu): ConsumeDispatchSkip must consume exactly once", static_cast<unsigned long long>(t));
        }
        EXPECT(ctrl.SkippedFrameCount() == 5ULL && ctrl.PreviewFrameCount() == 1ULL,
               "Test 44(A2): Expected 5 skipped frames and 1 preview, got %llu/%llu",
               static_cast<unsigned long long>(ctrl.SkippedFrameCount()),
               static_cast<unsigned long long>(ctrl.PreviewFrameCount()));

        // At t = 100ms: preview due -> full 3D preview frame
        in.nowMs         = 100ULL;
        in.drawBufParity = parity;
        ctrl.OnMainTick(in);
        parity ^= 1U;
        EXPECT(ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick() &&
               !ctrl.ConsumeDispatchSkip(parity, false) &&
               ctrl.PreviewFrameCount() == 2ULL && ctrl.LastPreviewMs() == 100ULL,
               "Test 44(A2): Preview interval boundary must render full 3D frame");

        // Clock rollback (nowMs < lastPreviewMs) safely forces preview
        in.nowMs         = 50ULL;
        in.drawBufParity = parity;
        ctrl.OnMainTick(in);
        parity ^= 1U;
        EXPECT(ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick() &&
               !ctrl.ConsumeDispatchSkip(parity, false) &&
               ctrl.PreviewFrameCount() == 3ULL && ctrl.LastPreviewMs() == 50ULL,
               "Test 44(A2): Clock rollback must safely force preview");

        // Exit boundaries: approachingStop, pendingAutoPause, !turboActive, isRestartOrLoad, isPaused
        // MUST clear BOTH parity slots so even an in-flight parallel frame renders cleanly!
        for (int kind = 0; kind < 5; ++kind) {
            const std::uint64_t tBase = 60ULL + static_cast<std::uint64_t>(kind) * 20ULL;
            in = baseIn;
            in.nowMs         = tBase; // within 100ms of previous preview -> arms slot 1
            in.drawBufParity = 0U;
            ctrl.OnMainTick(in);
            EXPECT(ctrl.PeekParitySlotForTest(1U) == 1U, "Test 44(A2 exit %d): Expected slot 1 armed", kind);
            if (kind == 0) in.approachingStop  = true;
            if (kind == 1) in.pendingAutoPause = true;
            if (kind == 2) in.turboActive      = false;
            if (kind == 3) in.isRestartOrLoad  = true;
            if (kind == 4) in.isPaused         = true;
            in.nowMs         = tBase + 5ULL;
            in.drawBufParity = 1U;
            ctrl.OnMainTick(in);
            EXPECT(!ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick() &&
                   ctrl.PeekParitySlotForTest(0U) == 0U && ctrl.PeekParitySlotForTest(1U) == 0U &&
                   !ctrl.ConsumeDispatchSkip(0U, true) && !ctrl.ConsumeDispatchSkip(1U, true),
                   "Test 44(A2 exit %d): Exit boundary must clear BOTH parity slots", kind);
            // Re-entry after exit MUST start fresh with a preview frame (sets lastPreviewMs = tBase + 10)
            in = baseIn;
            in.nowMs         = tBase + 10ULL;
            in.drawBufParity = 0U;
            ctrl.OnMainTick(in);
            EXPECT(ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick(),
                   "Test 44(A2 re-entry %d): Re-entry after exit must force initial preview", kind);
        }

        ctrl.ResetCounters();
        EXPECT(ctrl.SkippedFrameCount() == 0ULL && ctrl.PreviewFrameCount() == 0ULL && ctrl.IsActive(),
               "Test 44(A2): ResetCounters must zero counters without clearing active state");
        ctrl.Reset();
        EXPECT(!ctrl.IsActive() && !ctrl.ShouldSkipQueuedThisTick(),
               "Test 44(A2): Reset must deactivate cleanly");

        // A3. Exact Parallel (`mParallelRendering=1`) vs Sync (`mParallelRendering=0`) & `renderingBusy=1` Parity Handoff
        {
            EXPECT(tas::RenderSkipController::ComputeTargetWriteParity(0U, false) == 1U &&
                   tas::RenderSkipController::ComputeTargetWriteParity(1U, false) == 0U &&
                   tas::RenderSkipController::ComputeTargetWriteParity(0U, true)  == 0U &&
                   tas::RenderSkipController::ComputeTargetWriteParity(1U, true)  == 1U,
                   "Test 44(A3): ComputeTargetWriteParity mismatch");
            EXPECT(tas::RenderSkipController::ComputeReadParity(0U, true)  == 1U &&
                   tas::RenderSkipController::ComputeReadParity(1U, true)  == 0U &&
                   tas::RenderSkipController::ComputeReadParity(0U, false) == 0U &&
                   tas::RenderSkipController::ComputeReadParity(1U, false) == 1U,
                   "Test 44(A3): ComputeReadParity mismatch");

            // Simulate 10 real parallel frames (N=0..9):
            //   Frame 0 (t=0):   preview -> skip[0]=false
            //   Frame 1..4 (t=10..40): skip -> skip[1..4]=true
            //   Frame 5 (t=100): preview -> skip[5]=false
            //   Frame 6..9 (t=110..140): skip -> skip[6..9]=true
            // In parallel mode, beginFrame on Tick N flips parity and wakes RenderingThread for Frame N-1!
            tas::RenderSkipController pCtrl{};
            std::uint32_t hwParity = 0U;
            const std::uint64_t times[10]    = { 0, 10, 20, 30, 40, 100, 110, 120, 130, 140 };
            const bool          expSkip[10]  = { false, true, true, true, true, false, true, true, true, true };
            for (int n = 0; n < 10; ++n) {
                tas::RenderSkipTickInput tin = baseIn;
                tin.nowMs         = times[n];
                tin.drawBufParity = hwParity;
                tin.renderingBusy = false;
                pCtrl.OnMainTick(tin);

                // beginFrame flips hwParity and wakes RenderingThread to consume Frame N-1
                hwParity ^= 1U;
                const bool dispatchedSkip = pCtrl.ConsumeDispatchSkip(hwParity, /*parallel=*/true);
                const bool wantDispatched = (n == 0) ? false : expSkip[n - 1];
                EXPECT(dispatchedSkip == wantDispatched,
                       "Test 44(A3 parallel N=%d): RenderingThread saw skip=%d expected %d (off-by-1 parity bug!)",
                       n, dispatchedSkip ? 1 : 0, wantDispatched ? 1 : 0);
            }
            // Final frame (N=9) executes on next tick's beginFrame
            hwParity ^= 1U;
            EXPECT(pCtrl.ConsumeDispatchSkip(hwParity, /*parallel=*/true) == expSkip[9],
                   "Test 44(A3 parallel flush): Final frame N=9 skip mismatch");

            // Verify renderingBusy=1 does NOT clobber RenderingThread's active readParity slot (curParity ^ 1)!
            pCtrl.Reset();
            tas::RenderSkipTickInput bin = baseIn;
            bin.nowMs = 0ULL; bin.drawBufParity = 0U; bin.renderingBusy = false;
            pCtrl.OnMainTick(bin); // Preview (writes slot 1 = 0)
            bin.nowMs = 10ULL; bin.drawBufParity = 1U; bin.renderingBusy = false;
            pCtrl.OnMainTick(bin); // Skip (writes slot 0 = 1)
            // Now hwParity = 0 (RenderingThread busy reading slot 1; busy == true, so write targets slot 0)
            bin.nowMs = 200ULL; bin.drawBufParity = 0U; bin.renderingBusy = true;
            pCtrl.OnMainTick(bin); // Preview writes slot 0 = 0; slot 1 untouched!
            EXPECT(pCtrl.PeekParitySlotForTest(0U) == 0U && pCtrl.PeekParitySlotForTest(1U) == 0U,
                   "Test 44(A3 busy): Unexpected slot state when renderingBusy=1");
            // Arm slot 1 while busy on hwParity=0 -> write goes to slot 0, leaving slot 1 intact!
            bin.nowMs = 210ULL; bin.drawBufParity = 0U; bin.renderingBusy = true;
            pCtrl.OnMainTick(bin); // Skip writes slot 0 = 1, slot 1 stays 0
            EXPECT(pCtrl.PeekParitySlotForTest(0U) == 1U && pCtrl.PeekParitySlotForTest(1U) == 0U,
                   "Test 44(A3 busy): busy=1 must write curParity (0) without clobbering curParity^1 (1)");
        }

        // A4. Pure `NeutralizeDrawEntriesDx12` Unit Tests (barriers, no-barriers, 0x8FFFFFFF, sMhGUI,
        //     unified PreserveComputeKeySet + unmatched op 0x16 mode=2 regression [#32], invalid ptrs)
        {
            struct alignas(16) FakeCmd64 { std::uint8_t b[0x60]{}; };
            auto makeCmd = [](FakeCmd64& c, std::uint32_t op, std::uint32_t upperBits,
                              std::uintptr_t barrierPtr, std::uint32_t countOrMode = 7U) {
                std::memset(&c, 0, sizeof(c));
                *reinterpret_cast<std::uint32_t*>(c.b + 0x00U) = (upperBits & ~tas::kDrawOpMask) | (op & tas::kDrawOpMask);
                *reinterpret_cast<std::uintptr_t*>(c.b + tas::kDrawCmdOffBarrierPtr) = barrierPtr;
                if (op == tas::kDrawOpBarrierSync) {
                    *reinterpret_cast<std::uint64_t*>(c.b + 0x10U) = 0ULL;
                    *reinterpret_cast<std::uint32_t*>(c.b + 0x18U) = countOrMode;
                } else {
                    *reinterpret_cast<std::uint32_t*>(c.b + tas::kDrawCmdOffOp0BCount) = countOrMode;
                }
            };
            auto readOp    = [](const FakeCmd64& c) { return (*reinterpret_cast<const std::uint32_t*>(c.b)) & tas::kDrawOpMask; };
            auto readUpper = [](const FakeCmd64& c) { return (*reinterpret_cast<const std::uint32_t*>(c.b)) & ~tas::kDrawOpMask; };
            auto readBar   = [](const FakeCmd64& c) { return *reinterpret_cast<const std::uintptr_t*>(c.b + tas::kDrawCmdOffBarrierPtr); };
            auto readCnt   = [](const FakeCmd64& c) { return *reinterpret_cast<const std::uint32_t*>(c.b + tas::kDrawCmdOffOp0BCount); };

            constexpr std::uint32_t kPass0Key       = tas::PreserveComputeKeySet::PackSortKey(0x00U, 0x000010U);
            constexpr std::uint32_t kPass3PostFxKey = tas::PreserveComputeKeySet::PackSortKey(0x03U, 0x000020U);
            constexpr std::uint32_t kNPrimUpdKey    = tas::PreserveComputeKeySet::PackSortKey(0x02U, 0x000060U);
            constexpr std::uint32_t kNPrimReflKey   = tas::PreserveComputeKeySet::PackSortKey(0x05U, 0x00009FU);
            constexpr std::uint32_t kNPrimLightKey  = tas::PreserveComputeKeySet::PackSortKey(0x06U, 0x0000C3U);
            constexpr std::uint32_t kPrimPostKey    = tas::PreserveComputeKeySet::PackSortKey(0x01U, 0x000015U);
            constexpr std::uint32_t kPassHudKey     = tas::PreserveComputeKeySet::PackSortKey(0x11U, 0x000005U);
            constexpr std::uint32_t kCopyBbKey      = tas::kDrawCopyToBackBufferSortKey; // 0x8FFFFFFF
            constexpr std::uintptr_t kFakeBar       = 0x0000000077770010ULL;

            tas::PreserveComputeKeySet keepCs{};
            keepCs.Add(kPrimPostKey);
            keepCs.Add(kNPrimUpdKey);
            keepCs.Add(kNPrimReflKey);
            keepCs.Add(kNPrimLightKey);
            keepCs.Add(kNPrimUpdKey); // duplicate ignored
            EXPECT(keepCs.count == 4U && keepCs.Contains(kNPrimUpdKey) &&
                   keepCs.Contains(kNPrimReflKey) && keepCs.Contains(kNPrimLightKey) &&
                   keepCs.Contains(kPrimPostKey) && !keepCs.Contains(kPass3PostFxKey),
                   "Test 44(A4): PreserveComputeKeySet dedup/lookup mismatch");

            FakeCmd64 cmds[21]{};
            // 0..8: all 9 graphics/clear/blit/DLSS ops (alternating no-barrier / with-barrier)
            const std::uint32_t gfxOps[9] = { 0x00U, 0x01U, 0x02U, 0x03U, 0x04U, 0x05U, 0x08U, 0x0AU, 0x17U };
            for (int i = 0; i < 9; ++i) {
                makeCmd(cmds[i], gfxOps[i], 0xABC00000U, (i & 1) ? kFakeBar : 0U, 99U);
            }
            // 9: sMhGUI HUD draw (drawPass==0x11, sortKey!=0x8FFFFFFF, with barrier) -> MUST neutralize!
            makeCmd(cmds[9], 0x01U, 0x12300000U, kFakeBar, 5U);
            // 10: System_CopyToBackBuffer Draw (sortKey == 0x8FFFFFFF) -> MUST preserve!
            makeCmd(cmds[10], 0x00U, 0x55500000U, kFakeBar, 3U);
            // 11: System_CopyToBackBuffer ClearRT (sortKey == 0x8FFFFFFF) -> MUST preserve!
            makeCmd(cmds[11], 0x08U, 0x66600000U, 0U, 4U);
            // 12: drawPass==0 compute (0x06) -> MUST preserve (skinning)
            makeCmd(cmds[12], 0x06U, 0x00000000U, kFakeBar, 8U);
            // 13: UNMATCHED op 0x16 (mode=2, NO mode=3! Default DX12 +0xA2==1, +0xA4==0 [#32 b1]) -> MUST preserve op 0x16
            //     AND must NOT leak into neutralizing subsequent post-FX compute!
            makeCmd(cmds[13], tas::kDrawOpBarrierSync, 0x00000000U, 0U, 2U);
            // 14: nPrim_update compute (0x07, kNPrimUpdKey) -> MUST preserve!
            makeCmd(cmds[14], 0x07U, 0x00000000U, kFakeBar, 12U);
            // 15: nPrim_update ClearUAV (0x09, kNPrimUpdKey) -> MUST preserve!
            makeCmd(cmds[15], 0x09U, 0x00000000U, 0U, 13U);
            // 16: nPrim Pass 2 ReflectionPass (0x06, kNPrimReflKey) -> MUST preserve!
            makeCmd(cmds[16], 0x06U, 0x00000000U, kFakeBar, 14U);
            // 17: nPrim Pass 3 LightingPass (0x06, kNPrimLightKey) -> MUST preserve!
            makeCmd(cmds[17], 0x06U, 0x00000000U, 0U, 15U);
            // 18: Post-FX 4K compute (0x06 TAA/TSAO, kPass3PostFxKey) AFTER unmatched op 0x16 mode=2, with barrier -> MUST neutralize to 0x0B+0!
            makeCmd(cmds[18], 0x06U, 0x77700000U, kFakeBar, 42U);
            // 19: Post-FX ClearUAV (0x09, kPass3PostFxKey), no barrier -> MUST neutralize to 0x11!
            makeCmd(cmds[19], 0x09U, 0x88800000U, 0U, 43U);
            // 20: UpdateSubresource / CopyBuffer (op 0x0D) -> MUST preserve!
            makeCmd(cmds[20], 0x0DU, 0x99900000U, kFakeBar, 55U);

            tas::DrawCmdEntry entries[23]{};
            for (int i = 0; i < 9; ++i) entries[i] = { kPass3PostFxKey, 0U, &cmds[i] };
            entries[9]  = { kPassHudKey,     0U, &cmds[9] };
            entries[10] = { kCopyBbKey,      0U, &cmds[10] };
            entries[11] = { kCopyBbKey,      0U, &cmds[11] };
            entries[12] = { kPass0Key,       0U, &cmds[12] };
            entries[13] = { kNPrimUpdKey,    0U, &cmds[13] };
            entries[14] = { kNPrimUpdKey,    0U, &cmds[14] };
            entries[15] = { kNPrimUpdKey,    0U, &cmds[15] };
            entries[16] = { kNPrimReflKey,   0U, &cmds[16] };
            entries[17] = { kNPrimLightKey,  0U, &cmds[17] };
            entries[18] = { kPass3PostFxKey, 0U, &cmds[18] };
            entries[19] = { kPass3PostFxKey, 0U, &cmds[19] };
            entries[20] = { kPass3PostFxKey, 0U, &cmds[20] };
            entries[21] = { kPass3PostFxKey, 0U, nullptr }; // NULL cmd
            entries[22] = { kPass3PostFxKey, 0U, reinterpret_cast<void*>(0x123ULL) }; // invalid ptr

            auto validPtr = [](std::uintptr_t p) noexcept {
                return p >= 0x10000ULL && p < 0x00007FFFFFFFFFFFULL && ((p & 0x7ULL) == 0ULL);
            };
            const auto st = tas::NeutralizeDrawEntriesDx12(entries, 23U, validPtr, &keepCs);
            EXPECT(st.visited == 23U && st.skippedInvalidPtr == 2U && !st.hitSafetyCap &&
                   st.preservedCopyToBb == 2U && st.preservedCompute == 5U && st.preservedOther == 2U &&
                   st.neutralizedToNop == 6U && st.neutralizedBarrier == 6U,
                   "Test 44(A4): Unexpected DX12 stats (vis=%u nop=%u bar=%u bb=%u cmp=%u oth=%u inv=%u)",
                   st.visited, st.neutralizedToNop, st.neutralizedBarrier,
                   st.preservedCopyToBb, st.preservedCompute, st.preservedOther, st.skippedInvalidPtr);

            for (int i = 0; i < 9; ++i) {
                EXPECT(readUpper(cmds[i]) == 0xABC00000U, "Test 44(A4): Upper header bits clobbered on cmd %d", i);
                if (i & 1) {
                    EXPECT(readOp(cmds[i]) == tas::kDrawOpBindCb && readCnt(cmds[i]) == 0U && readBar(cmds[i]) == kFakeBar,
                           "Test 44(A4): With-barrier cmd %d must become op 0x0B + count=0 preserving barrier ptr", i);
                } else {
                    EXPECT(readOp(cmds[i]) == tas::kDrawOpNop && readCnt(cmds[i]) == 99U,
                           "Test 44(A4): No-barrier cmd %d must become op 0x11 NOP", i);
                }
            }
            EXPECT(readOp(cmds[9]) == tas::kDrawOpBindCb && readCnt(cmds[9]) == 0U && readBar(cmds[9]) == kFakeBar,
                   "Test 44(A4): sMhGUI HUD draw must be neutralized to prevent 4K HDR alpha overdraw");
            EXPECT(readOp(cmds[10]) == 0x00U && readCnt(cmds[10]) == 3U &&
                   readOp(cmds[11]) == 0x08U && readCnt(cmds[11]) == 4U,
                   "Test 44(A4): System_CopyToBackBuffer (0x8FFFFFFF) must be preserved 100%%");
            EXPECT(readOp(cmds[12]) == 0x06U && readOp(cmds[13]) == tas::kDrawOpBarrierSync &&
                   readOp(cmds[14]) == 0x07U && readOp(cmds[15]) == 0x09U &&
                   readOp(cmds[16]) == 0x06U && readOp(cmds[17]) == 0x06U,
                   "Test 44(A4): drawPass==0, op 0x16, and all nPrim_post1 compute keys must be preserved");
            EXPECT(readOp(cmds[18]) == tas::kDrawOpBindCb && readCnt(cmds[18]) == 0U &&
                   readOp(cmds[19]) == tas::kDrawOpNop,
                   "Test 44(A4): Post-FX compute after unmatched op 0x16 mode=2 MUST be neutralized [#32 b1]");
            EXPECT(readOp(cmds[20]) == 0x0DU && readCnt(cmds[20]) == 55U,
                   "Test 44(A4): op 0x0D (CopyBuffer/UpdateSubresource) must be preserved");

            // Safety cap test
            const auto capSt = tas::NeutralizeDrawEntriesDx12(entries, 23U, validPtr, &keepCs, /*maxEntries=*/4U);
            EXPECT(capSt.visited == 4U && capSt.hitSafetyCap, "Test 44(A4): maxEntries safety cap not enforced");
        }

        // A5. Pure `NeutralizeDrawEntriesDx11` Unit Tests (nested op 0x12 sub-lists, unified nPrim key preservation, depth & cycle guards)
        {
            struct alignas(16) FakeCmd64 { std::uint8_t b[0x40]{}; };
            auto setOp = [](FakeCmd64& c, std::uint32_t op) {
                std::memset(&c, 0, sizeof(c));
                *reinterpret_cast<std::uint32_t*>(c.b) = 0xDE000000U | (op & tas::kDrawOpMask);
            };
            auto setSub = [](FakeCmd64& c, tas::DrawCmdEntry* sub, std::uint32_t cnt) {
                std::memset(&c, 0, sizeof(c));
                *reinterpret_cast<std::uint32_t*>(c.b) = tas::kDrawOpSubList;
                *reinterpret_cast<tas::DrawCmdEntry**>(c.b + tas::kDrawSubListOffEntries) = sub;
                *reinterpret_cast<std::uint32_t*>(c.b + tas::kDrawSubListOffCount)        = cnt;
            };
            auto getOp = [](const FakeCmd64& c) { return (*reinterpret_cast<const std::uint32_t*>(c.b)) & tas::kDrawOpMask; };

            constexpr std::uint32_t kDx11NPrimKey = tas::PreserveComputeKeySet::PackSortKey(0x04U, 0x00009FU);
            tas::PreserveComputeKeySet keepCs{};
            keepCs.Add(kDx11NPrimKey);

            FakeCmd64 cRootDraw{}, cSub1{}, cSub2{}, cLeafDraw{}, cLeafHud{}, cLeafCopy{},
                      cLeafPass0Cs{}, cLeafNPrimCs{}, cLeafPostCs{}, cBbDraw{};
            setOp(cRootDraw, 0x01U);
            setOp(cLeafDraw, 0x03U);
            setOp(cLeafHud,  0x00U);
            setOp(cLeafCopy, 0x0DU);
            setOp(cLeafPass0Cs, 0x06U);
            setOp(cLeafNPrimCs, 0x07U); // nPrim DispatchIndirect inside DX11 nested sub-list [#32 b3]
            setOp(cLeafPostCs,  0x06U);
            setOp(cBbDraw,   0x00U);

            tas::DrawCmdEntry level2[5] = {
                { (0x04U << 27U) | 1U, 0U, &cLeafDraw },
                { (0x11U << 27U) | 2U, 0U, &cLeafHud },  // sMhGUI HUD
                { (0x00U << 27U) | 3U, 0U, &cLeafPass0Cs },
                { kDx11NPrimKey,       0U, &cLeafNPrimCs },
                { (0x05U << 27U) | 4U, 0U, &cLeafPostCs }
            };
            setSub(cSub2, level2, 5U);

            tas::DrawCmdEntry level1[2] = {
                { (0x02U << 27U) | 1U, 0U, &cSub2 },
                { (0x02U << 27U) | 2U, 0U, &cLeafCopy }
            };
            setSub(cSub1, level1, 2U);

            tas::DrawCmdEntry root[3] = {
                { (0x01U << 27U) | 1U, 0U, &cRootDraw },
                { (0x01U << 27U) | 2U, 0U, &cSub1 },
                { tas::kDrawCopyToBackBufferSortKey, 0U, &cBbDraw }
            };

            auto validPtr = [](std::uintptr_t p) noexcept {
                return p >= 0x10000ULL && p < 0x00007FFFFFFFFFFFULL && ((p & 0x7ULL) == 0ULL);
            };
            const auto st = tas::NeutralizeDrawEntriesDx11(root, 3U, validPtr, &keepCs);
            EXPECT(st.visited == 10U && st.subListsDescended == 2U && !st.hitSafetyCap &&
                   st.neutralizedToNop == 4U && st.preservedCopyToBb == 1U &&
                   st.preservedCompute == 2U && st.preservedOther == 3U,
                   "Test 44(A5): Unexpected DX11 stats (vis=%u sub=%u nop=%u bb=%u cmp=%u oth=%u)",
                   st.visited, st.subListsDescended, st.neutralizedToNop,
                   st.preservedCopyToBb, st.preservedCompute, st.preservedOther);
            EXPECT(getOp(cRootDraw) == tas::kDrawOpNop && getOp(cLeafDraw) == tas::kDrawOpNop &&
                   getOp(cLeafHud) == tas::kDrawOpNop && getOp(cLeafPostCs) == tas::kDrawOpNop &&
                   getOp(cSub1) == tas::kDrawOpSubList && getOp(cSub2) == tas::kDrawOpSubList &&
                   getOp(cLeafCopy) == 0x0DU && getOp(cLeafPass0Cs) == 0x06U &&
                   getOp(cLeafNPrimCs) == 0x07U && getOp(cBbDraw) == 0x00U,
                   "Test 44(A5): DX11 nested op 0x12 neutralization / nPrim key preservation mismatch");

            // Self-referencing cyclic op 0x12 MUST terminate safely via depth/visit cap!
            FakeCmd64 cCycle{};
            tas::DrawCmdEntry cycleArr[1] = { { 0x10000000U, 0U, &cCycle } };
            setSub(cCycle, cycleArr, 1U);
            const auto cycSt = tas::NeutralizeDrawEntriesDx11(cycleArr, 1U, validPtr, &keepCs, /*maxVisited=*/64U);
            EXPECT(cycSt.hitSafetyCap && cycSt.visited <= 64U,
                   "Test 44(A5): Cyclic op 0x12 failed to trip safety cap (vis=%u cap=%d)",
                   cycSt.visited, cycSt.hitSafetyCap ? 1 : 0);

            // Invalid sub-list pointer rejected safely
            FakeCmd64 cBadSub{};
            setSub(cBadSub, reinterpret_cast<tas::DrawCmdEntry*>(0x123ULL), 5U);
            tas::DrawCmdEntry badArr[1] = { { 0x10000000U, 0U, &cBadSub } };
            const auto badSt = tas::NeutralizeDrawEntriesDx11(badArr, 1U, validPtr, &keepCs);
            EXPECT(badSt.skippedInvalidPtr == 1U && badSt.subListsDescended == 0U,
                   "Test 44(A5): Invalid op 0x12 sub-list pointer not rejected");
        }
    }

    // --- Part B: Live 9-Hook `TasEngine` Integration (`Hook_DispatchRenderWorkers @ 0x0229CD20U`,
    //             DX12 & DX11 Live Neutralization, Zero-D3D-Mutation Guard, IPC `SetFfMode`,
    //             SHM v2, `mhw_tas.ini` Persistence & Hot-Reload `Shutdown()`) ---
    {
        constexpr std::size_t kFakeExeSize = 0x05200000U;
        void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
        EXPECT(fakeExe != nullptr, "Test 44(B): VirtualAlloc reserve failed");
        if (!fakeExe) return false;

        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
        const auto exeEnd  = exeBase + kFakeExeSize;

        struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
        const SynthStub kStubs[tas::addr::kHookCount] = {
            { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
            { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }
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
            EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
                   "Test 44(B): commit hook page %zu failed", i);
            std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
            if (i == 0U) {
                emitAbsJmp(site + sp.patchLen, reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15));
            } else if (i == tas::addr::kHookDispatchRenderWorkers) {
                emitAbsJmp(site + sp.patchLen, reinterpret_cast<std::uintptr_t>(&FakeDispatchRenderOrig44));
            } else {
                std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
            }
            ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 64U);
        }

        const std::uintptr_t rvas[] = {
            tas::addr::kRvaSMhMainPtr, tas::addr::kRvaSMhRenderPtr,
            tas::addr::kRvaSMhPadPtr, tas::addr::kRvaSMhGuiPtr,
            tas::addr::kRvaSMhKeyboardPtr, tas::addr::kRvaSMhMousePtr, tas::addr::kRvaSMousePtr,
            tas::addr::kRvaSPlayerPtr, tas::addr::kRvaSQuestPtr, tas::addr::kRvaIsD3D12Flag,
            tas::addr::kRvaDrawPassKeyTable
        };
        for (std::uintptr_t rva : rvas) {
            EXPECT(::VirtualAlloc(reinterpret_cast<void*>((exeBase + rva) & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
                   "Test 44(B): commit singleton page failed");
        }

        // Seed synthetic `.rdata` drawPass/subKey table at `kRvaDrawPassKeyTable` (0x0354CB70U)
        auto* fakePassTable = reinterpret_cast<std::uint32_t*>(exeBase + tas::addr::kRvaDrawPassKeyTable);
        fakePassTable[tas::addr::kDrawPassIdxPrimPostMove]       = 0x01U;
        fakePassTable[tas::addr::kDrawPassIdxPrimPostMove + 1U]  = 0x000150U;
        fakePassTable[tas::addr::kDrawPassIdxNPrimUpdate]        = 0x02U;
        fakePassTable[tas::addr::kDrawPassIdxNPrimUpdate + 1U]   = 0x000600U;
        fakePassTable[tas::addr::kDrawPassIdxNPrimReflPass]      = 0x05U;
        fakePassTable[tas::addr::kDrawPassIdxNPrimReflPass + 1U] = 0x0009F0U;
        fakePassTable[tas::addr::kDrawPassIdxNPrimLightPass]     = 0x06U;
        fakePassTable[tas::addr::kDrawPassIdxNPrimLightPass + 1U]= 0x000C30U;
        const std::uint32_t kLiveNPrimUpdKey  = tas::PreserveComputeKeySet::PackSortKey(0x02U, 0x000600U);
        const std::uint32_t kLiveNPrimReflKey = tas::PreserveComputeKeySet::PackSortKey(0x05U, 0x0009F0U);
        const std::uint32_t kLivePostFxCsKey  = tas::PreserveComputeKeySet::PackSortKey(0x07U, 0x000EE0U);

        alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeMhRender(0x80000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakePad(0x2000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeKb(0x4000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeMouse(0x2000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakePlayer(0x16000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeGuiObj(0x15000U, 0U);

        const auto mhMainPtr   = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
        const auto mhRenderPtr = reinterpret_cast<std::uintptr_t>(fakeMhRender.data());
        const auto padPtr      = reinterpret_cast<std::uintptr_t>(fakePad.data());
        const auto kbPtr       = reinterpret_cast<std::uintptr_t>(fakeKb.data());
        const auto mousePtr    = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
        const auto sMousePtr   = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());
        const auto sPlayerPtr  = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
        const auto plPtr       = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
        const auto sQuestPtr   = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());

        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = mhRenderPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhGuiPtr)      = reinterpret_cast<std::uintptr_t>(fakeGuiObj.data());
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;
        *reinterpret_cast<std::uint8_t*>(exeBase + tas::addr::kRvaIsD3D12Flag)      = 1U; // Start in DX12 mode

        *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 1U;
        *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 1U;
        *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainTargetFps)                = 60.0f;
        *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)            = 0x0EU;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)               = 0x01U;
        *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
        *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U)                             = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU)                             = 66845U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U)                             = 2U;

        // Sentinel `sMhRender` D3D/threading registers: MUST NEVER BE MUTATED by `rng_tas.dll`!
        constexpr std::size_t kOffQueryCntSentinel = 0x1F4F8U;
        *reinterpret_cast<std::uint8_t*>(mhRenderPtr + tas::addr::kOffRenderBusy)          = 0U;
        *reinterpret_cast<std::uint8_t*>(mhRenderPtr + tas::addr::kOffRenderParallel)      = 1U;
        *reinterpret_cast<std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderDrawBufParity)= 0U;
        *reinterpret_cast<std::uint64_t*>(mhRenderPtr + kOffQueryCntSentinel)              = 77ULL;
        *reinterpret_cast<std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderSwapInterval) = 1U;

        // Live per-frame mock command buffers (re-seeded before every dispatch)
        struct alignas(16) LiveCmd { std::uint8_t b[0x60]{}; };
        LiveCmd liveDx12Cmds[7]{};
        tas::DrawCmdEntry liveDx12List[7]{};
        LiveCmd liveDx11Cmds[4]{};
        tas::DrawCmdEntry liveDx11List[2][4]{};
        constexpr std::uintptr_t kLiveFakeBar = 0x0000000055551000ULL;

        auto resetLiveCmds = [&]() {
            std::memset(liveDx12Cmds, 0, sizeof(liveDx12Cmds));
            // 0: 3D draw no-barrier (0x01)
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[0].b) = 0x01U;
            // 1: 3D draw with-barrier (0x03)
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[1].b) = 0x03U;
            *reinterpret_cast<std::uintptr_t*>(liveDx12Cmds[1].b + tas::kDrawCmdOffBarrierPtr) = kLiveFakeBar;
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[1].b + tas::kDrawCmdOffOp0BCount)   = 11U;
            // 2: sMhGUI HUD draw (0x01, drawPass 0x11, != 0x8FFFFFFF)
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[2].b) = 0x01U;
            // 3: UNMATCHED op 0x16 mode=2 (DX12 default +0xA2=1, +0xA4=0) -> preserved, must NOT disable post-FX compute neutralization!
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[3].b) = tas::kDrawOpBarrierSync;
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[3].b + 0x18U) = 2U;
            // 4: nPrim_post1 compute (0x06, kLiveNPrimUpdKey) -> MUST preserve via `.rdata` table!
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[4].b) = 0x06U;
            // 5: 4K post-FX compute (0x06, kLivePostFxCsKey) AFTER unmatched op 0x16 -> MUST neutralize!
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[5].b) = 0x06U;
            // 6: System_CopyToBackBuffer (0x00, 0x8FFFFFFF) -> MUST preserve!
            *reinterpret_cast<std::uint32_t*>(liveDx12Cmds[6].b) = 0x00U;

            liveDx12List[0] = { (0x02U << 27U) | 1U, 0U, &liveDx12Cmds[0] };
            liveDx12List[1] = { (0x02U << 27U) | 2U, 0U, &liveDx12Cmds[1] };
            liveDx12List[2] = { (0x11U << 27U) | 3U, 0U, &liveDx12Cmds[2] };
            liveDx12List[3] = { kLiveNPrimUpdKey,    0U, &liveDx12Cmds[3] };
            liveDx12List[4] = { kLiveNPrimUpdKey,    0U, &liveDx12Cmds[4] };
            liveDx12List[5] = { kLivePostFxCsKey,    0U, &liveDx12Cmds[5] };
            liveDx12List[6] = { tas::kDrawCopyToBackBufferSortKey, 0U, &liveDx12Cmds[6] };

            *reinterpret_cast<std::uintptr_t*>(mhRenderPtr + tas::addr::kOffRenderDx12FlatEntries) =
                reinterpret_cast<std::uintptr_t>(liveDx12List);
            *reinterpret_cast<std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderDx12FlatCount) = 7U;

            std::memset(liveDx11Cmds, 0, sizeof(liveDx11Cmds));
            *reinterpret_cast<std::uint32_t*>(liveDx11Cmds[0].b) = 0x01U; // 3D draw -> neutralize
            *reinterpret_cast<std::uint32_t*>(liveDx11Cmds[1].b) = 0x06U; // nPrim_post1 compute -> preserve!
            *reinterpret_cast<std::uint32_t*>(liveDx11Cmds[2].b) = 0x06U; // Post-FX compute -> neutralize!
            *reinterpret_cast<std::uint32_t*>(liveDx11Cmds[3].b) = 0x00U; // CopyToBackBuffer -> preserve!
            for (int p = 0; p < 2; ++p) {
                liveDx11List[p][0] = { (0x02U << 27U) | 1U, 0U, &liveDx11Cmds[0] };
                liveDx11List[p][1] = { kLiveNPrimReflKey,   0U, &liveDx11Cmds[1] };
                liveDx11List[p][2] = { kLivePostFxCsKey,    0U, &liveDx11Cmds[2] };
                liveDx11List[p][3] = { tas::kDrawCopyToBackBufferSortKey, 0U, &liveDx11Cmds[3] };
                *reinterpret_cast<std::uintptr_t*>(mhRenderPtr + tas::addr::kOffRenderDrawEntries +
                                                   static_cast<std::size_t>(p) * sizeof(std::uintptr_t)) =
                    reinterpret_cast<std::uintptr_t>(liveDx11List[p]);
                *reinterpret_cast<std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderDrawEntryCount +
                                                  static_cast<std::size_t>(p) * sizeof(std::uint32_t)) = 4U;
            }
        };
        resetLiveCmds();

        MhwRngHostApi host{};
        host.apiVersion      = kMhwRngApiVersion;
        host.structSize      = sizeof(MhwRngHostApi);
        host.exeBase         = exeBase;
        host.exeEnd          = exeEnd;
        host.GetSubPluginDir = &Fake_GetSubPluginDir;
        host.Log             = &Fake_Log;
        host.ChatPrint       = &Fake_ChatPrint;
        host.ChatPrintf      = &Fake_ChatPrintf;
        host.ChatPrintAsync  = &Fake_ChatPrintAsync;
        host.ChatPrintfAsync = &Fake_ChatPrintfAsync;
        host.SetEngineMode   = &Fake_SetEngineMode;
        host.GetEngineMode   = &Fake_GetEngineMode;
        host.ResetEpoch      = &Fake_ResetEpoch;
        host.GetMasterSeed   = &Fake_GetMasterSeed;

        ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
        ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
        const std::string iniPath  = "build\\test_tas_engine_tmp\\tas\\mhw_tas.ini";
        const std::string tapePath = "build\\test_tas_engine_tmp\\tas\\ut44_rskip.mtas";
        const std::string fpPath   = "build\\test_tas_engine_tmp\\tas\\ut44_rskip.fp.bin";
        ::DeleteFileA(iniPath.c_str());
        ::DeleteFileA(tapePath.c_str());
        ::DeleteFileA(fpPath.c_str());

        {
            tas::PagedFrameBuffer buf;
            for (int f = 0; f < 30; ++f) {
                tas::TasFrame fr{};
                fr.flags = tas::kTasFrameFlagHasPad0;
                fr.pad[0].on = tas::kPadBitRB;
                EXPECT(buf.pushBack(fr), "Test 44(B): seed pushBack failed");
            }
            tas::TasTapeMeta meta{};
            meta.questId = 66845U;
            meta.fps     = 60.0f;
            std::vector<tas::TasTapeMarker> mks;
            std::string err;
            EXPECT(tas::SaveTapeMtas(tapePath.c_str(), buf, meta, mks, &err),
                   "Test 44(B): SaveTapeMtas failed: %s", err.c_str());
        }

        auto& eng = tas::TasEngine::Instance();
        struct Cleanup44 {
            tas::TasEngine& e;
            std::string ini, tp, fp;
            void* exeMem;
            ~Cleanup44() {
                e.Shutdown();
                ::DeleteFileA(ini.c_str());
                ::DeleteFileA(tp.c_str());
                ::DeleteFileA(fp.c_str());
                if (exeMem) ::VirtualFree(exeMem, 0U, MEM_RELEASE);
            }
        } cleanup44{ eng, iniPath, tapePath, fpPath, fakeExe };

        EXPECT(eng.Init(&host, 1U), "Test 44(B1): Init failed on 9 hooks");
        EXPECT(eng.GetStatusSnapshot().installedHookMask == 0x1FFU,
               "Test 44(B1): Expected installedHookMask 0x1FF, got 0x%X", eng.GetStatusSnapshot().installedHookMask);
        EXPECT(eng.GetFfMode() == tas::TasFfMode::RenderSkip && eng.GetFfPreviewMs() == 100U && !eng.IsRenderSkipActive(),
               "Test 44(B1): Default ffMode should be RenderSkip/100ms/inactive");

        using TickFn     = void(__fastcall*)(std::uintptr_t);
        using DispatchFn = void(__fastcall*)(std::uintptr_t);
        const auto callMain     = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
        const auto callDispatch = reinterpret_cast<DispatchFn>(exeBase + tas::addr::kRvaDispatchRenderWorkers);

        // Emulate real MHW frame order:
        //   1. sMain::updateTiming (Hook #0 -> UpdateRenderSkipForTick writes targetWriteParity)
        //   2. sRender::beginFrame flips sMhRender+0x1F200 (when mRenderingBusy == 0)
        //   3. sRender::dispatchRenderWorkers (Hook #8 -> consumes readParity, neutralizes if skip, ALWAYS calls orig!)
        auto runFrame = [&]() {
            resetLiveCmds();
            callMain(mhMainPtr);
            auto* parityPtr = reinterpret_cast<std::uint32_t*>(mhRenderPtr + tas::addr::kOffRenderDrawBufParity);
            *parityPtr ^= 1U;
            callDispatch(mhRenderPtr);
        };

        // B2. IPC `SetFfMode` + SHM v2 + `mhw_tas.ini` persistence & reload
        {
            std::atomic<bool> pumpRun{ true };
            std::thread pumper([&]() {
                while (pumpRun.load(std::memory_order_acquire)) {
                    runFrame();
                    ::Sleep(4U);
                }
            });
            studio::StudioIpcClient cli;
            struct Guard44 {
                std::atomic<bool>& r; std::thread& t; studio::StudioIpcClient& c;
                ~Guard44() { c.Disconnect(); r.store(false, std::memory_order_release); if (t.joinable()) t.join(); }
            } guard{ pumpRun, pumper, cli };

            EXPECT(cli.Connect(::GetCurrentProcessId()), "Test 44(B2): IPC connect failed: %s", cli.LastError().c_str());
            std::string rpcMsg;
            EXPECT(!cli.SetFfMode(9U, 100U, &rpcMsg), "Test 44(B2): Out-of-range ffMode=9 must be rejected");
            EXPECT(cli.SetFfMode(static_cast<std::uint8_t>(tas::TasFfMode::Render), 250U, &rpcMsg),
                   "Test 44(B2): IPC SetFfMode(Render, 250) failed: %s", cli.LastError().c_str());
            ::Sleep(20U);
            tas::TasShmBody shm{};
            EXPECT(cli.PollShm(shm) &&
                   shm.ffMode == static_cast<std::uint8_t>(tas::TasFfMode::Render) &&
                   shm.ffPreviewMs == 250U &&
                   shm.renderSkipActive == 0U,
                   "Test 44(B2): SHM v2 mismatch after SetFfMode(Render, 250) (mode=%u ms=%u act=%u)",
                   static_cast<unsigned>(shm.ffMode), static_cast<unsigned>(shm.ffPreviewMs),
                   static_cast<unsigned>(shm.renderSkipActive));

            EXPECT(cli.SetFfMode(static_cast<std::uint8_t>(tas::TasFfMode::RenderSkip), 500U, &rpcMsg),
                   "Test 44(B2): IPC SetFfMode(RenderSkip, 500) failed: %s", cli.LastError().c_str());
            ::Sleep(20U);
            EXPECT(cli.PollShm(shm) &&
                   shm.ffMode == static_cast<std::uint8_t>(tas::TasFfMode::RenderSkip) &&
                   shm.ffPreviewMs == 500U,
                   "Test 44(B2): SHM v2 mismatch after SetFfMode(RenderSkip, 500)");
        }

        std::string iniText;
        EXPECT(ReadTextFileToString(iniPath.c_str(), iniText) &&
               iniText.find("ff_mode = skip") != std::string::npos &&
               iniText.find("ff_preview_ms = 500") != std::string::npos,
               "Test 44(B2): mhw_tas.ini missing ff_mode/ff_preview_ms:\n%s", iniText.c_str());

        eng.Shutdown();
        EXPECT(eng.Init(&host, 1U), "Test 44(B2): Re-Init failed");
        EXPECT(eng.GetFfMode() == tas::TasFfMode::RenderSkip && eng.GetFfPreviewMs() == 500U,
               "Test 44(B2): Re-Init did not restore ff_mode=skip / ff_preview_ms=500 from mhw_tas.ini");

        // B3. Recording mode MUST NEVER neutralize commands (and MUST forward orig verbatim)
        g_mockDispatch44 = MockDispatchRender44{};
        EXPECT(eng.StartRecord("ut44_rskip", false), "Test 44(B3): StartRecord failed");
        runFrame();
        runFrame();
        EXPECT(!eng.IsRenderSkipActive() &&
               g_mockDispatch44.origCalls == 2U &&
               g_mockDispatch44.lastSMhRender == mhRenderPtr &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask) == 0x01U &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[1].b) & tas::kDrawOpMask) == 0x03U,
               "Test 44(B3): Recording must pass commands through unmodified (act=%d calls=%u)",
               eng.IsRenderSkipActive() ? 1 : 0, g_mockDispatch44.origCalls);
        EXPECT(eng.AbortRecord(), "Test 44(B3): AbortRecord failed");
        runFrame();

        // B4. Live `Playing + Turbo + RenderSkip (500ms)` in DX12 parallel mode (`mParallelRendering=1`):
        //   - Frame 0: initial preview queued -> NOT neutralized
        //   - Frame 1: skip queued into parity P1; RenderingThread executes Frame 0 (NOT neutralized!)
        //   - Frame 2: skip queued into parity P0; RenderingThread executes Frame 1 -> NEUTRALIZED!
        EXPECT(eng.StartPlay("ut44_rskip", false), "Test 44(B4): StartPlay failed");
        runFrame(); // Processes StartPlay -> Playing (F0)
        EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 44(B4): SetFastForward failed");

        g_mockDispatch44 = MockDispatchRender44{};
        runFrame(); // Tick 0: initial preview queued; RenderingThread runs pre-FF frame (not neutralized)
        EXPECT(eng.IsRenderSkipActive() && g_mockDispatch44.origCalls == 1U &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask) == 0x01U,
               "Test 44(B4 T0): Initial preview tick must NOT neutralize");

        runFrame(); // Tick 1: skip queued; RenderingThread runs Tick 0 (initial preview -> NOT neutralized!)
        EXPECT(eng.IsRenderSkipActive() && g_mockDispatch44.origCalls == 2U &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask) == 0x01U,
               "Test 44(B4 T1): RenderingThread executing Tick 0 preview must NOT neutralize");

        // Tick 2..5: RenderingThread executes Tick 1..4 -> ALL MUST neutralize DX12 commands,
        // preserve nPrim_post1 compute (via `.rdata` table), neutralize post-FX compute even after
        // unmatched op 0x16 mode=2, and preserve 0x8FFFFFFF!
        for (int f = 0; f < 4; ++f) {
            runFrame();
            EXPECT(eng.IsRenderSkipActive() &&
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask) == tas::kDrawOpNop &&
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[1].b) & tas::kDrawOpMask) == tas::kDrawOpBindCb &&
                   *reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[1].b + tas::kDrawCmdOffOp0BCount) == 0U &&
                   *reinterpret_cast<const std::uintptr_t*>(liveDx12Cmds[1].b + tas::kDrawCmdOffBarrierPtr) == kLiveFakeBar &&
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[2].b) & tas::kDrawOpMask) == tas::kDrawOpNop &&
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[3].b) & tas::kDrawOpMask) == tas::kDrawOpBarrierSync &&
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[4].b) & tas::kDrawOpMask) == 0x06U &&
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[5].b) & tas::kDrawOpMask) == tas::kDrawOpNop &&
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[6].b) & tas::kDrawOpMask) == 0x00U,
                   "Test 44(B4 DX12 f=%d): Neutralization check failed (op0..6=0x%X,0x%X,0x%X,0x%X,0x%X,0x%X,0x%X)",
                   f,
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask),
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[1].b) & tas::kDrawOpMask),
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[2].b) & tas::kDrawOpMask),
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[3].b) & tas::kDrawOpMask),
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[4].b) & tas::kDrawOpMask),
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[5].b) & tas::kDrawOpMask),
                   (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[6].b) & tas::kDrawOpMask));
        }
        EXPECT(g_mockDispatch44.origCalls == 6U,
               "Test 44(B4 DX12): orig(sMhRender) must ALWAYS be called (got %u)", g_mockDispatch44.origCalls);
        EXPECT(*reinterpret_cast<const std::uint8_t*>(mhRenderPtr + tas::addr::kOffRenderParallel) == 1U &&
               *reinterpret_cast<const std::uint64_t*>(mhRenderPtr + kOffQueryCntSentinel) == 77ULL,
               "Test 44(B4): Zero-D3D-mutation guard violated (sMhRender+0x93 or +0x1F4F8 changed!)");

        // B4b. Switch to DX11 (`IsD3D12=0`, sync `mParallelRendering=0`) mid-burst -> must neutralize DX11 draw & post-FX compute
        //      while preserving nPrim_post1 compute (kLiveNPrimReflKey) and 0x8FFFFFFF!
        *reinterpret_cast<std::uint8_t*>(exeBase + tas::addr::kRvaIsD3D12Flag)         = 0U;
        *reinterpret_cast<std::uint8_t*>(mhRenderPtr + tas::addr::kOffRenderParallel)  = 0U;
        runFrame();
        EXPECT((*reinterpret_cast<const std::uint32_t*>(liveDx11Cmds[0].b) & tas::kDrawOpMask) == tas::kDrawOpNop &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx11Cmds[1].b) & tas::kDrawOpMask) == 0x06U &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx11Cmds[2].b) & tas::kDrawOpMask) == tas::kDrawOpNop &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx11Cmds[3].b) & tas::kDrawOpMask) == 0x00U,
               "Test 44(B4b DX11): DX11 draw & post-FX compute must neutralize while preserving nPrim compute & 0x8FFFFFFF");

        // Restore DX12 parallel sentinel for remaining checks
        *reinterpret_cast<std::uint8_t*>(exeBase + tas::addr::kRvaIsD3D12Flag)         = 1U;
        *reinterpret_cast<std::uint8_t*>(mhRenderPtr + tas::addr::kOffRenderParallel)  = 1U;

        // Live toggle `ff_mode` -> `Render` mid-burst must immediately clear pending skips & pass through!
        EXPECT(eng.SetFfMode(tas::TasFfMode::Render, 0U, nullptr), "Test 44(B4): SetFfMode(Render) failed");
        runFrame();
        EXPECT(!eng.IsRenderSkipActive() &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask) == 0x01U,
               "Test 44(B4 Render): Switching to Render mode must immediately stop neutralizing");

        // Switch back to RenderSkip + Pause mid-burst -> Pause MUST immediately clear BOTH parity slots!
        EXPECT(eng.SetFfMode(tas::TasFfMode::RenderSkip, 500U, nullptr), "Test 44(B4): SetFfMode(RenderSkip) failed");
        runFrame(); // Preview queued
        runFrame(); // Skip queued
        EXPECT(eng.IsRenderSkipActive(), "Test 44(B4 re-skip): Expected active skip after re-enabling RenderSkip");
        EXPECT(eng.Pause(), "Test 44(B4): Pause failed");
        runFrame();
        EXPECT(!eng.IsRenderSkipActive() &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask) == 0x01U,
               "Test 44(B4 Pause): Pause must immediately disable skip and render full 3D frame");

        // Resume + FF to end of 30-frame tape -> final frame (`approachingStop`) MUST clear both slots & render!
        EXPECT(eng.Resume(), "Test 44(B4): Resume failed");
        runFrame();
        EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 44(B4): Re-enable FF failed");
        for (int f = 0; f < 30; ++f) {
            runFrame();
            if (eng.GetStatusSnapshot().mode == tas::EngineMode::Paused) break;
        }
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused &&
               !eng.IsRenderSkipActive() &&
               (*reinterpret_cast<const std::uint32_t*>(liveDx12Cmds[0].b) & tas::kDrawOpMask) == 0x01U,
               "Test 44(B4 End): Final frame did not render full 3D preview & exit cleanly (mode=%u act=%d)",
               static_cast<unsigned>(eng.GetStatusSnapshot().mode),
               eng.IsRenderSkipActive() ? 1 : 0);

        // B5. Concurrent hot-reload `Shutdown()` while Backend cDraw Neutralizer is actively skipping
        EXPECT(eng.StartPlay("ut44_rskip", false), "Test 44(B5): StartPlay #2 failed");
        runFrame();
        EXPECT(eng.SetFastForward(false, 0xFFFFFFFFU), "Test 44(B5): SetFastForward #2 failed");
        runFrame(); // initial preview
        runFrame(); // skipping
        EXPECT(eng.IsRenderSkipActive(), "Test 44(B5): Expected active skip before Shutdown");

        std::atomic<bool> stopPump{ false };
        std::thread mainLoop([&]() {
            while (!stopPump.load(std::memory_order_acquire)) {
                runFrame();
                ::Sleep(2U);
            }
        });
        eng.Shutdown(); // Quiesces and unpatches all 9 hooks cleanly
        stopPump.store(true, std::memory_order_release);
        mainLoop.join();

        EXPECT(!eng.IsRenderSkipActive() &&
               *reinterpret_cast<const std::uint8_t*>(mhRenderPtr + tas::addr::kOffRenderParallel) == 1U &&
               *reinterpret_cast<const std::uint64_t*>(mhRenderPtr + kOffQueryCntSentinel) == 77ULL,
               "Test 44(B5): Shutdown() must leave skip inactive and D3D registers untouched");
        for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
            const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
            const std::uintptr_t site = exeBase + sp.rva;
            EXPECT(std::memcmp(reinterpret_cast<const void*>(site), sp.prologue, sp.patchLen) == 0,
                   "Test 44(B5): Hook %zu (%s) prologue not restored after Shutdown!", i, sp.name);
        }
    }

    std::printf("[PASS] Turbo Tier-2 Backend cDraw Neutralizer (sRender::dispatchRenderWorkers, DX11/DX12, Parity, IPC & INI) verified!\n");
    return true;
}

// ---- Test 45: Automatic `MasterSeed` Save / Play / F0 / `applyrng` / Restore Lifecycle ----
struct MockSeedState45 {
    std::uint64_t liveSeed           = 0x1122334455667788ULL;
    std::uint32_t setSeedCalls       = 0U;
    std::uint32_t resetEpochCalls    = 0U;
    bool          lastResetEpoch     = false;
    std::uint64_t lastSetSeed        = 0ULL;
    std::uint32_t seqCounter         = 0U;
    std::uint32_t lastSetSeedSeq     = 0U;
    std::uint32_t lastRestartReqSeq  = 0U;
    std::uint64_t seedAtRestartReq   = 0ULL;
    std::uint32_t biqRestartStage    = 0U;
    std::uint32_t biqLoading         = 0U;
};

MockSeedState45 g_mockSeed45{};

std::uint64_t __fastcall Fake45_GetMasterSeed() {
    return g_mockSeed45.liveSeed;
}

void __fastcall Fake45_SetMasterSeed(std::uint64_t seed, bool resetEpoch) {
    g_mockSeed45.liveSeed       = seed;
    g_mockSeed45.lastSetSeed    = seed;
    g_mockSeed45.lastResetEpoch = resetEpoch;
    ++g_mockSeed45.setSeedCalls;
    g_mockSeed45.lastSetSeedSeq = ++g_mockSeed45.seqCounter;
    if (resetEpoch) {
        ++g_mockSeed45.resetEpochCalls;
    }
}

std::uint64_t __fastcall Fake45_ResetEpoch() {
    return ++g_mockSeed45.resetEpochCalls;
}

std::int32_t __cdecl MockBiq45_GetStatus(BetterINQ_Session, BetterINQ_Status* outStatus) {
    if (!outStatus) return BETTERINQ_ERR_INVALID_ARG;
    std::memset(outStatus, 0, sizeof(*outStatus));
    outStatus->structSize      = sizeof(*outStatus);
    outStatus->apiVersion      = BETTERINQ_API_VERSION_1;
    outStatus->ready           = 1U;
    outStatus->enabled         = 1U;
    outStatus->characterLinked = 1U;
    outStatus->startupReady    = 1U;
    outStatus->loading         = static_cast<std::uint8_t>(g_mockSeed45.biqLoading);
    outStatus->stage           = 2U;
    outStatus->questId         = 66845;
    outStatus->activeSet       = -1;
    outStatus->food            = -1;
    outStatus->restartStage    = static_cast<std::int32_t>(g_mockSeed45.biqRestartStage);
    return BETTERINQ_OK;
}

std::int32_t __cdecl MockBiq45_RequestRestart(BetterINQ_Session,
                                              const BetterINQ_RestartParams*,
                                              std::uint64_t* outRequestId) {
    g_mockSeed45.lastRestartReqSeq = ++g_mockSeed45.seqCounter;
    g_mockSeed45.seedAtRestartReq  = g_mockSeed45.liveSeed;
    if (outRequestId) *outRequestId = 4501ULL;
    return BETTERINQ_OK;
}

std::int32_t __cdecl MockBiq45_GetCommandStatus(BetterINQ_Session,
                                                std::uint64_t,
                                                BetterINQ_CommandStatus* outStatus) {
    if (!outStatus) return BETTERINQ_ERR_INVALID_ARG;
    outStatus->structSize = sizeof(*outStatus);
    outStatus->state      = BETTERINQ_CMD_COMPLETED;
    outStatus->result     = BETTERINQ_OK;
    outStatus->reserved   = 0U;
    return BETTERINQ_OK;
}

bool Test_MasterSeedTapeRoundTripPlayF0ApplyAndRestore() {
    std::printf("[TEST 45] Automatic MasterSeed save/play/F0/applyrng/restore & legacy header compat...\n");

    // --- Part A: Pure `.mtas` serialization & parsing (`ParseTapeMtas` + `LoadTapeMtasHeaderOnly`) ---
    {
        tas::PagedFrameBuffer buf;
        tas::TasFrame f{};
        f.flags = tas::kTasFrameFlagHasPad0;
        buf.pushBack(f);
        std::vector<tas::TasTapeMarker> mks;
        std::string txt, err;

        // A1. Non-default seed 0xDEADBEEFCAFEBABE round-trip
        tas::TasTapeMeta m1{};
        m1.hasRngMasterSeed = true;
        m1.rngMasterSeed    = 0xDEADBEEFCAFEBABEULL;
        EXPECT(tas::SerializeTapeMtas(buf, m1, mks, txt, &err) &&
               txt.find("master_seed = 0xDEADBEEFCAFEBABE") != std::string::npos,
               "Test 45(A1): Serialize missing 0xDEADBEEFCAFEBABE");
        tas::PagedFrameBuffer outBuf;
        tas::TasTapeMeta outMeta{};
        std::vector<tas::TasTapeMarker> outMks;
        EXPECT(tas::ParseTapeMtas(txt, outBuf, outMeta, outMks, &err) &&
               outMeta.hasRngMasterSeed && outMeta.rngMasterSeed == 0xDEADBEEFCAFEBABEULL,
               "Test 45(A1): Parse mismatch (has=%d seed=0x%llX)",
               outMeta.hasRngMasterSeed ? 1 : 0, static_cast<unsigned long long>(outMeta.rngMasterSeed));

        // A2. Explicit zero seed (`hasRngMasterSeed = true, rngMasterSeed = 0`) MUST emit and parse back with `hasRngMasterSeed = true`!
        tas::TasTapeMeta mZero{};
        mZero.hasRngMasterSeed = true;
        mZero.rngMasterSeed    = 0ULL;
        EXPECT(tas::SerializeTapeMtas(buf, mZero, mks, txt, &err) &&
               txt.find("master_seed = 0x0000000000000000") != std::string::npos,
               "Test 45(A2): Explicit zero seed must emit master_seed = 0x0000000000000000");
        EXPECT(tas::ParseTapeMtas(txt, outBuf, outMeta, outMks, &err) &&
               outMeta.hasRngMasterSeed && outMeta.rngMasterSeed == 0ULL,
               "Test 45(A2): Explicit zero seed must parse with hasRngMasterSeed=true");

        // A3. Legacy `.mtas` omitting `master_seed` completely MUST parse with `hasRngMasterSeed = false`!
        const std::string legacyTxt =
            "[meta]\nformat_version = 1\nquest_id = 66845\nfps = 60.0000\n\n"
            "[rng]\nthk_preset = \"\"\ncrit_mode = \"vanilla\"\ncrit_rate = \"auto\"\n\n"
            "[inputs]\n    2 | NONE | L(0,0) | = | =\n";
        EXPECT(tas::ParseTapeMtas(legacyTxt, outBuf, outMeta, outMks, &err) &&
               !outMeta.hasRngMasterSeed && outMeta.rngMasterSeed == 0ULL,
               "Test 45(A3): Legacy tape omitting master_seed must parse with hasRngMasterSeed=false");

        // A4. Verify `LoadTapeMtasHeaderOnly` honors `hasRngMasterSeed` for both explicit-0 and legacy-omitted!
        ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
        const char* zeroPath   = "build\\test_tas_engine_tmp\\ut45_zero.mtas";
        const char* legacyPath = "build\\test_tas_engine_tmp\\ut45_legacy.mtas";
        EXPECT(tas::SaveTapeMtas(zeroPath, buf, mZero, mks, &err), "Test 45(A4): Save zeroPath failed");
        {
            FILE* lf = nullptr;
            EXPECT(fopen_s(&lf, legacyPath, "wb") == 0 && lf != nullptr, "Test 45(A4): open legacyPath failed");
            std::fwrite(legacyTxt.data(), 1U, legacyTxt.size(), lf);
            std::fclose(lf);
        }
        tas::TasTapeMeta hdrZero{}, hdrLegacy{};
        std::vector<tas::TasTapeMarker> hdrMks;
        EXPECT(tas::LoadTapeMtasHeaderOnly(zeroPath, hdrZero, hdrMks, &err) &&
               hdrZero.hasRngMasterSeed && hdrZero.rngMasterSeed == 0ULL,
               "Test 45(A4): HeaderOnly explicit zero seed mismatch");
        EXPECT(tas::LoadTapeMtasHeaderOnly(legacyPath, hdrLegacy, hdrMks, &err) &&
               !hdrLegacy.hasRngMasterSeed && hdrLegacy.rngMasterSeed == 0ULL,
               "Test 45(A4): HeaderOnly legacy omitted seed mismatch");
        ::DeleteFileA(zeroPath);
        ::DeleteFileA(legacyPath);
    }

    // --- Part B: Live `TasEngine` Record / Play / Restart-F0 / Legacy / Zero / `ApplyTapeRng` / Restore ---
    {
        constexpr std::size_t kFakeExeSize = 0x05200000U;
        void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
        EXPECT(fakeExe != nullptr, "Test 45(B): VirtualAlloc failed");
        if (!fakeExe) return false;
        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
        const auto exeEnd  = exeBase + kFakeExeSize;

        struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
        const SynthStub kStubs[tas::addr::kHookCount] = {
            { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
            { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }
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
            EXPECT(::VirtualAlloc(reinterpret_cast<void*>(site & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
                   "Test 45(B): commit hook page %zu failed", i);
            std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
            if (i == 0U) {
                emitAbsJmp(site + sp.patchLen, reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15));
            } else {
                std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
            }
            ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 64U);
        }

        const std::uintptr_t rvas[] = {
            tas::addr::kRvaSMhMainPtr, tas::addr::kRvaSMhRenderPtr,
            tas::addr::kRvaSPlayerPtr, tas::addr::kRvaSQuestPtr,
            tas::addr::kRvaSMhGuiPtr, tas::addr::kRvaSMhPadPtr,
            tas::addr::kRvaIsCommandAllowedA
        };
        for (std::uintptr_t rva : rvas) {
            const DWORD prot = (rva == tas::addr::kRvaIsCommandAllowedA) ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE;
            EXPECT(::VirtualAlloc(reinterpret_cast<void*>((exeBase + rva) & ~0xFFFULL), 4096U, MEM_COMMIT, prot) != nullptr,
                   "Test 45(B): commit singleton page failed");
        }
        // Stub IsCommandAllowedA -> return 1 (mov al, 1; ret)
        {
            auto* fn = reinterpret_cast<std::uint8_t*>(exeBase + tas::addr::kRvaIsCommandAllowedA);
            fn[0] = 0xB0U; fn[1] = 0x01U; fn[2] = 0xC3U;
            ::FlushInstructionCache(::GetCurrentProcess(), fn, 16U);
        }

        alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakePlayer(0x16000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeGui(0x15000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakePad(0x2000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeSCam(0x1000U, 0U);
        alignas(16) std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
        const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
        const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
        const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
        const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
        const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
        const auto sCamPtr    = reinterpret_cast<std::uintptr_t>(fakeSCam.data());
        const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
        *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner) = plPtr;
        *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)  = sCamPtr;
        *reinterpret_cast<std::uintptr_t*>(sCamPtr + tas::addr::kOffVpCameraPtr)     = camUnitPtr;
        *reinterpret_cast<std::uint8_t*>(sCamPtr + 0x0070U)                          = 1U;
        *reinterpret_cast<std::uint8_t*>(camUnitPtr + tas::addr::kOffUnitAliveFlags) = 0x0EU;

        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)   = mhMainPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr) = reinterpret_cast<std::uintptr_t>(fakeRender.data());
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)   = sPlayerPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)    = sQuestPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhGuiPtr)    = reinterpret_cast<std::uintptr_t>(fakeGui.data());
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)    = reinterpret_cast<std::uintptr_t>(fakePad.data());

        *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 1U;
        *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 1U;
        *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 1U;
        *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainTargetFps)                = 60.0f;
        *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
        *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)    = 1U;
        *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr)   = plPtr;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)            = 0x0EU;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)               = 0x01U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)           = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestId)              = 66845U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestCategory)        = 2U;

        g_mockSeed45  = MockSeedState45{};
        g_mockSvc30   = MockThkCritState30{};
        g_fakeRngMode = kMhwRngModeSelective;

        BetterINQ_ApiV1 biqApi{};
        biqApi.structSize       = sizeof(biqApi);
        biqApi.version          = BETTERINQ_API_VERSION_1;
        biqApi.GetStatus        = &MockBiq45_GetStatus;
        biqApi.RequestRestart   = &MockBiq45_RequestRestart;
        biqApi.GetCommandStatus = &MockBiq45_GetCommandStatus;

        MhwRngHostApi host{};
        host.apiVersion      = kMhwRngApiVersion;
        host.structSize      = sizeof(MhwRngHostApi);
        host.exeBase         = exeBase;
        host.exeEnd          = exeEnd;
        host.GetSubPluginDir = &Fake_GetSubPluginDir;
        host.Log             = &Fake_Log;
        host.ChatPrint       = &Fake_ChatPrint;
        host.ChatPrintf      = &Fake_ChatPrintf;
        host.ChatPrintAsync  = &Fake_ChatPrintAsync;
        host.ChatPrintfAsync = &Fake_ChatPrintfAsync;
        host.SetEngineMode   = &Fake_SetEngineMode;
        host.GetEngineMode   = &Fake_GetEngineMode;
        host.SetMasterSeed   = &Fake45_SetMasterSeed;
        host.GetMasterSeed   = &Fake45_GetMasterSeed;
        host.ResetEpoch      = &Fake45_ResetEpoch;
        host.ExecuteCommand  = &Fake_ExecuteCommand;
        host.AcquireService  = &Fake_AcquireService30;
        host.ReleaseService  = &Fake_ReleaseService30;

        ::CreateDirectoryA("build\\test_tas_engine_tmp", nullptr);
        ::CreateDirectoryA("build\\test_tas_engine_tmp\\tas", nullptr);
        const char* pSeed45   = "build\\test_tas_engine_tmp\\tas\\seed45.mtas";
        const char* pSeed45Fp = "build\\test_tas_engine_tmp\\tas\\seed45.fp.bin";
        const char* pSeed45Cp = "build\\test_tas_engine_tmp\\tas\\seed45_copy.mtas";
        const char* pSeed45CF = "build\\test_tas_engine_tmp\\tas\\seed45_copy.fp.bin";
        const char* pZero45   = "build\\test_tas_engine_tmp\\tas\\zero45.mtas";
        const char* pLegacy45 = "build\\test_tas_engine_tmp\\tas\\legacy45.mtas";
        ::DeleteFileA(pSeed45); ::DeleteFileA(pSeed45Fp); ::DeleteFileA(pSeed45Cp); ::DeleteFileA(pSeed45CF);
        ::DeleteFileA(pZero45); ::DeleteFileA(pLegacy45);

        auto& eng = tas::TasEngine::Instance();
        struct Cleanup45 {
            tas::TasEngine& e; void* mem;
            const char *a, *b, *c, *d, *f, *g;
            ~Cleanup45() {
                e.Shutdown();
                ::DeleteFileA(a); ::DeleteFileA(b); ::DeleteFileA(c); ::DeleteFileA(d); ::DeleteFileA(f); ::DeleteFileA(g);
                if (mem) ::VirtualFree(mem, 0U, MEM_RELEASE);
            }
        } cl45{ eng, fakeExe, pSeed45, pSeed45Fp, pSeed45Cp, pSeed45CF, pZero45, pLegacy45 };

        EXPECT(eng.Init(&host, 1U), "Test 45(B): Init failed");
        eng.AttachCustomBetterInqForTest(biqApi, 450ULL);
        using TickFn = void(__fastcall*)(std::uintptr_t);
        const auto callMain = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
        const auto callCmd  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

        // B1. Record with live seed 0xDEADBEEFCAFEBABE -> Stop auto-saves with exact seed & hasRngMasterSeed=true
        g_mockSeed45.liveSeed = 0xDEADBEEFCAFEBABEULL;
        g_mockSvc30.thkPreset = "seed_test_thk";
        EXPECT(eng.StartRecord("seed45", false), "Test 45(B1): StartRecord failed");
        callMain(mhMainPtr);
        callMain(mhMainPtr);
        callMain(mhMainPtr);
        EXPECT(eng.Stop(), "Test 45(B1): Stop failed");
        callMain(mhMainPtr);

        {
            tas::PagedFrameBuffer fb; tas::TasTapeMeta m{}; std::vector<tas::TasTapeMarker> mks; std::string err;
            EXPECT(tas::LoadTapeMtas(pSeed45, fb, m, mks, &err) &&
                   m.hasRngMasterSeed && m.rngMasterSeed == 0xDEADBEEFCAFEBABEULL,
                   "Test 45(B1): Saved tape missing captured MasterSeed (has=%d seed=0x%llX)",
                   m.hasRngMasterSeed ? 1 : 0, static_cast<unsigned long long>(m.rngMasterSeed));
        }

        // B2. Non-restart Play: user has distinct seed 0x1122334455667788 -> Play switches to 0xDEADBEEFCAFEBABE -> Stop restores 0x1122334455667788!
        g_mockSeed45.liveSeed     = 0x1122334455667788ULL;
        g_mockSeed45.setSeedCalls = 0U;
        g_mockSvc30.thkPreset     = "user_thk";
        EXPECT(eng.StartPlay("seed45", false), "Test 45(B2): StartPlay failed");
        callMain(mhMainPtr);
        EXPECT(g_mockSeed45.liveSeed == 0xDEADBEEFCAFEBABEULL &&
               g_mockSeed45.setSeedCalls == 1U && g_mockSeed45.lastResetEpoch,
               "Test 45(B2): StartPlay must call SetMasterSeed(0xDEADBEEFCAFEBABE, true) (live=0x%llX calls=%u)",
               static_cast<unsigned long long>(g_mockSeed45.liveSeed), g_mockSeed45.setSeedCalls);
        EXPECT(eng.Stop(), "Test 45(B2): Stop failed");
        callMain(mhMainPtr);
        EXPECT(g_mockSeed45.liveSeed == 0x1122334455667788ULL &&
               g_mockSeed45.setSeedCalls == 2U && g_mockSeed45.lastResetEpoch,
               "Test 45(B2): Stop must restore user MasterSeed 0x1122334455667788 (got 0x%llX)",
               static_cast<unsigned long long>(g_mockSeed45.liveSeed));

        // B3. Restart-Play (`viaRestart=true`): SetMasterSeed MUST run BEFORE BetterINQ RequestRestart AND at Frame-0 Sync Barrier,
        //     and Stop MUST restore user MasterSeed!
        g_mockSeed45.liveSeed          = 0x1122334455667788ULL;
        g_mockSeed45.setSeedCalls      = 0U;
        g_mockSeed45.lastSetSeedSeq    = 0U;
        g_mockSeed45.lastRestartReqSeq = 0U;
        g_mockSeed45.seedAtRestartReq  = 0ULL;
        EXPECT(eng.StartPlay("seed45", /*viaRestart=*/true), "Test 45(B3): StartPlay -r failed");
        callMain(mhMainPtr); // Enters Restarting -> IssueRequest -> ApplyTapeRngProfile (PRE-reload) -> RequestRestart!
        EXPECT(g_mockSeed45.lastRestartReqSeq > 0U &&
               g_mockSeed45.lastSetSeedSeq > 0U &&
               g_mockSeed45.lastSetSeedSeq < g_mockSeed45.lastRestartReqSeq &&
               g_mockSeed45.seedAtRestartReq == 0xDEADBEEFCAFEBABEULL,
               "Test 45(B3): SetMasterSeed must run BEFORE BetterINQ RequestRestart (seedSeq=%u reqSeq=%u seedAtReq=0x%llX)",
               g_mockSeed45.lastSetSeedSeq, g_mockSeed45.lastRestartReqSeq,
               static_cast<unsigned long long>(g_mockSeed45.seedAtRestartReq));

        // Simulate quest leave -> loading -> return -> Frame-0 Sync Barrier
        const std::uint32_t callsBeforeF0 = g_mockSeed45.setSeedCalls;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)    = 0U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestId)       = 0U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestCategory) = 0U;
        g_mockSeed45.biqLoading = 1U;
        callMain(mhMainPtr); // WaitingLeave -> WaitingControl
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestState)    = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestId)       = 66845U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + tas::addr::kOffQuestCategory) = 2U;
        g_mockSeed45.biqLoading = 0U;
        callCmd(cmdCtrlPtr); // Caches local player's cPlayerCommandController
        callMain(mhMainPtr); // WaitingControl -> ExecuteFrame0SyncBarrier!
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing &&
               g_mockSeed45.setSeedCalls > callsBeforeF0 &&
               g_mockSeed45.liveSeed == 0xDEADBEEFCAFEBABEULL &&
               g_mockSeed45.lastResetEpoch,
               "Test 45(B3 F0): ExecuteFrame0SyncBarrier must re-apply tape MasterSeed with resetEpoch=true (mode=%u calls=%u/%u)",
               static_cast<unsigned>(eng.GetStatusSnapshot().mode), g_mockSeed45.setSeedCalls, callsBeforeF0);
        EXPECT(eng.Stop(), "Test 45(B3): Stop failed");
        callMain(mhMainPtr);
        EXPECT(g_mockSeed45.liveSeed == 0x1122334455667788ULL,
               "Test 45(B3): Stop after Restart-Play must restore user MasterSeed (got 0x%llX)",
               static_cast<unsigned long long>(g_mockSeed45.liveSeed));

        // B4. Explicit zero-seed tape (`master_seed = 0x0000000000000000`) -> Play applies 0ULL -> Stop restores user seed!
        {
            tas::PagedFrameBuffer zb; tas::TasFrame zf{}; zf.flags = tas::kTasFrameFlagHasPad0; zb.pushBack(zf); zb.pushBack(zf);
            tas::TasTapeMeta zm{}; zm.hasRngMasterSeed = true; zm.rngMasterSeed = 0ULL;
            std::vector<tas::TasTapeMarker> zmks; std::string zerr;
            EXPECT(tas::SaveTapeMtas(pZero45, zb, zm, zmks, &zerr), "Test 45(B4): Save zero45 failed");
        }
        g_mockSeed45.liveSeed = 0x1122334455667788ULL;
        EXPECT(eng.StartPlay("zero45", false), "Test 45(B4): StartPlay(zero45) failed");
        callMain(mhMainPtr);
        EXPECT(g_mockSeed45.liveSeed == 0ULL,
               "Test 45(B4): Explicit zero-seed tape must set live MasterSeed to 0 (got 0x%llX)",
               static_cast<unsigned long long>(g_mockSeed45.liveSeed));
        EXPECT(eng.Stop(), "Test 45(B4): Stop(zero45) failed");
        callMain(mhMainPtr);
        EXPECT(g_mockSeed45.liveSeed == 0x1122334455667788ULL,
               "Test 45(B4): Stop(zero45) must restore user MasterSeed");

        // B5. Legacy tape omitting `master_seed` -> Play MUST NOT overwrite user's live MasterSeed with 0!
        {
            FILE* lf = nullptr;
            EXPECT(fopen_s(&lf, pLegacy45, "wb") == 0 && lf != nullptr, "Test 45(B5): open legacy45 failed");
            const char* kLeg =
                "[meta]\nformat_version = 1\nquest_id = 66845\nfps = 60.0000\n\n"
                "[rng]\nthk_preset = \"\"\ncrit_mode = \"vanilla\"\ncrit_rate = \"auto\"\n\n"
                "[inputs]\n    2 | NONE | L(0,0) | = | =\n";
            std::fwrite(kLeg, 1U, std::strlen(kLeg), lf);
            std::fclose(lf);
        }
        g_mockSeed45.liveSeed     = 0x1122334455667788ULL;
        g_mockSeed45.setSeedCalls = 0U;
        EXPECT(eng.StartPlay("legacy45", false), "Test 45(B5): StartPlay(legacy45) failed");
        callMain(mhMainPtr);
        EXPECT(g_mockSeed45.liveSeed == 0x1122334455667788ULL && g_mockSeed45.setSeedCalls == 0U,
               "Test 45(B5): Legacy tape omitting master_seed MUST NOT overwrite live seed (live=0x%llX calls=%u)",
               static_cast<unsigned long long>(g_mockSeed45.liveSeed), g_mockSeed45.setSeedCalls);
        EXPECT(eng.Stop(), "Test 45(B5): Stop(legacy45) failed");
        callMain(mhMainPtr);
        EXPECT(g_mockSeed45.liveSeed == 0x1122334455667788ULL, "Test 45(B5): Live seed altered on Stop");

        // B6. Direct IPC `ApplyTapeRng("seed45")` -> applies MasterSeed, includes `seed=0xDEADBEEFCAFEBABE` in summary, updates SHM!
        {
            std::atomic<bool> pumpRun{ true };
            std::thread pumper([&]() {
                while (pumpRun.load(std::memory_order_acquire)) {
                    callMain(mhMainPtr);
                    ::Sleep(4U);
                }
            });
            studio::StudioIpcClient cli;
            struct Guard45 {
                std::atomic<bool>& r; std::thread& t; studio::StudioIpcClient& c;
                ~Guard45() { c.Disconnect(); r.store(false, std::memory_order_release); if (t.joinable()) t.join(); }
            } g45{ pumpRun, pumper, cli };

            g_mockSeed45.liveSeed = 0x1122334455667788ULL;
            EXPECT(cli.Connect(::GetCurrentProcessId()), "Test 45(B6): IPC connect failed");
            std::string applyMsg;
            EXPECT(cli.ApplyTapeRng("seed45", &applyMsg) &&
                   applyMsg.find("seed=0xDEADBEEFCAFEBABE") != std::string::npos,
                   "Test 45(B6): ApplyTapeRng failed or missing seed in summary ('%s')", applyMsg.c_str());
            ::Sleep(25U);
            tas::TasShmBody shm{};
            EXPECT(cli.PollShm(shm) &&
                   g_mockSeed45.liveSeed == 0xDEADBEEFCAFEBABEULL &&
                   shm.masterSeed == 0xDEADBEEFCAFEBABEULL,
                   "Test 45(B6): Live/SHM MasterSeed mismatch after ApplyTapeRng (live=0x%llX shm=0x%llX)",
                   static_cast<unsigned long long>(g_mockSeed45.liveSeed),
                   static_cast<unsigned long long>(shm.masterSeed));
        }

        // B7. Pre-record fallback (`StartRecord -r`, `onlyFillDefaults=true`) MUST NOT clobber user's chosen seed!
        g_mockSeed45.liveSeed = 0x9988776655443322ULL;
        g_mockSvc30.thkPreset.clear();
        EXPECT(eng.StartRecord("seed45", /*viaRestart=*/true), "Test 45(B7): StartRecord -r failed");
        callMain(mhMainPtr);
        EXPECT(g_mockSeed45.liveSeed == 0x9988776655443322ULL,
               "Test 45(B7): Pre-record fallback must NOT overwrite user's live MasterSeed (got 0x%llX)",
               static_cast<unsigned long long>(g_mockSeed45.liveSeed));
        EXPECT(eng.Stop(), "Test 45(B7): Stop failed");
        callMain(mhMainPtr);

        // B8. Saving an edited loaded tape while Idle with a different live seed MUST preserve the tape's seed!
        EXPECT(eng.LoadTape("seed45"), "Test 45(B8): LoadTape failed");
        callMain(mhMainPtr);
        g_mockSeed45.liveSeed = 0x7777777777777777ULL;
        EXPECT(eng.SaveTape("seed45_copy"), "Test 45(B8): SaveTape failed");
        callMain(mhMainPtr);
        {
            tas::PagedFrameBuffer fb; tas::TasTapeMeta m{}; std::vector<tas::TasTapeMarker> mks; std::string err;
            EXPECT(tas::LoadTapeMtas(pSeed45Cp, fb, m, mks, &err) &&
                   m.hasRngMasterSeed && m.rngMasterSeed == 0xDEADBEEFCAFEBABEULL,
                   "Test 45(B8): SaveTape while Idle corrupted tape MasterSeed (got 0x%llX)",
                   static_cast<unsigned long long>(m.rngMasterSeed));
        }
    }

    std::printf("[PASS] Automatic MasterSeed capture, .mtas round-trip (non-zero/zero/legacy), Play/F0/applyrng & Stop restore verified!\n");
    return true;
}

} // namespace

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::printf("=== MHW:I 15.23 rng_tas Offline Verification Suite ===\n");
    bool ok = true;
    ok &= Test_HookProloguesAgainstTextBin();
    ok &= Test_PagedFrameBuffer();
    ok &= Test_MtasV1RoundTrip();
    ok &= Test_FingerprintsAndCauses();
    ok &= Test_AtomicDetourAndQuiescence();
    ok &= Test_E9ChainingAndRestore();
    ok &= Test_BetterInqClientOffline();
    ok &= Test_TasEngineAutoSaveAndRngMode();
    ok &= Test_RecordRestartVerify10AndWatchdogRechain();
    ok &= Test_Phase0Fixes_CritShortcutVerifyAndDesync();
    ok &= Test_TrueSingleThreadLockAndPadRumble();
    ok &= Test_BetterInqSetIdOverrideAndAsyncRetries();
    ok &= Test_EmoteCamDiagAndVerifyGameplaySummary();
    ok &= Test_Frame0CameraSpringAndWallProbeReset();
    ok &= Test_FastForwardRestartAndVerifyFfModes();
    ok &= Test_AutoSkipCgAndUnattendedAutoVerify();
    ok &= Test_InputIsolationAndPreFrame0Blocking();
    ok &= Test_CodeReviewHardening();
    ok &= Test_SyncNativeLoadingAndColdHubParity();
    ok &= Test_OverlayConsoleOpenDuringVerifyAndPause();
    ok &= Test_QuestTimerTelemetryHashAndDiff();
    ok &= Test_CameraPreOrigPreservationAndF0VelReset();
    ok &= Test_VerifyTrial1RefFpCheckAndAutoVerifyGate();
    ok &= Test_Frame0CameraLerpProxResetAndDiagFields();
    ok &= Test_F7548SweetspotFixes_TurboScopeRngCondAndContactCanon();
    ok &= Test_Frame0PurgeLazyWeaponAndPlayerCollNodes();
    ok &= Test_MtasRngThkPresetBodyAndSweetspotRoundTrip();
    ok &= Test_SweetspotParserAndSelector();
    ok &= Test_SweetspotConsumeContactsStackAndCollNodePlReader();
    ok &= Test_ThkCritSweetspotCapturePlayRestoreLifecycle();
    ok &= Test_ConditionGatedStepping();
    ok &= Test_PagedFrameBufferHotEdit();
    ok &= Test_IpcShmAndNamedPipeRoundTrip();
    ok &= Test_StudioIpcClientFullRoundTrip();
    ok &= Test_Phase1CodeReviewRegressions();
    ok &= Test_Option1_TakeOverSpliceHeadAimAndHeaderOnly();
    ok &= Test_BetterInqLoadoutSwitchingAndCrossUserMtas();
    ok &= Test_ExternalBetterInqRestartRestartsRecording();
    ok &= Test_EarlyCtrlF0AnchorAndLegacyCompat();
    ok &= Test_TapeRngAutoApplyBeforeRecordAndDirectRpc();
    ok &= Test_Frame0SkeletonIirResetRestartGuardAndNonMhCamera();
    ok &= Test_GranularCancelHitstopFatalisAndMultiFps90();
    ok &= Test_AutoBackupAbortRecordAndRebaselineFp();
    ok &= Test_TurboTier2RenderSkip_StateMachineHooksIpcAndIni();
    ok &= Test_MasterSeedTapeRoundTripPlayF0ApplyAndRestore();

    if (!ok || g_failed > 0) {
        std::printf("=== FAILED (%d failures) ===\n", g_failed);
        return 1;
    }
    std::printf("=== ALL 45 OFFLINE TEST SUITES PASSED ===\n");
    return 0;
}
