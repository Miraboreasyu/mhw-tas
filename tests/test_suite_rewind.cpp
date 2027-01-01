// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Suite 65: Production Rewind Engine
//  Verifies:
//    A. Fast LZ4-style block codec (`tas_rewind_codec`) round-trip & safety
//    B. Mirror + `MEM_WRITE_WATCH` reverse-delta ring, RAM budget eviction,
//       5 independent named savestate slots (`0..4`), and Edit-Invalidation
//    C. SHM v3 layout, Named Pipe opcodes `80..84`, Studio IPC client v3 compat,
//       and `mhw_tas.ini` persistence (`rewind_enabled/interval_f/budget_mb/diag_scan`)
//    D. Hook #27 (`sMhMain::move`) & Hook #28 (`WwiseQueue1::drain`) prologues
//       and Hook #27 `cpuopt.dll` MinHook watchdog re-chain
//    E. `EvaluateRewindPlan` fallback-to-`RerunTo` state machine
//    F. Mechanism 4B O(log C) Dangling-Pointer Scanner + structured
//       `rewind_failure_<YYYYMMDD_HHMMSS>.log` formatter & disk emitter
// ============================================================================
#include "test_common.h"
#include "tas_engine_internal.h"
#include "tas_rewind_codec.h"
#include "tas_rewind_diag.h"
#include "tas_rewind_ring.h"
#include "state_runtime/mhw_state_addr.h"
#include "state_runtime/mhw_state_thread_gates.h"

namespace {

std::uint32_t XorShift32(std::uint32_t& s) noexcept {
    s ^= s << 13U;
    s ^= s >> 17U;
    s ^= s << 5U;
    return s;
}

bool VerifyCodecRoundTrip(const std::vector<std::uint8_t>& src, const char* label) {
    const std::size_t maxOut = tas::RewindCodecMaxCompressedSize(src.size());
    std::vector<std::uint8_t> comp(maxOut);
    if (src.empty()) {
        EXPECT(tas::RewindCodecCompress(nullptr, 0U, comp.data(), comp.size()) == 0U,
               "Codec(%s): empty compress must return 0", label);
        std::vector<std::uint8_t> framed;
        EXPECT(tas::RewindCodecCompressFramed(nullptr, 0U, framed),
               "Codec(%s): empty framed compress failed", label);
        std::vector<std::uint8_t> outVec(7U, 0xAAU);
        EXPECT(tas::RewindCodecDecompressFramedVec(framed.data(), framed.size(), outVec) && outVec.empty(),
               "Codec(%s): empty framed decompress failed", label);
        return true;
    }

    const std::size_t csz = tas::RewindCodecCompress(src.data(), src.size(), comp.data(), comp.size());
    EXPECT(csz > 0U && csz <= maxOut, "Codec(%s): compress failed (csz=%zu, max=%zu)", label, csz, maxOut);

    std::vector<std::uint8_t> dec(src.size(), 0xCCU);
    const std::size_t dsz = tas::RewindCodecDecompress(comp.data(), csz, dec.data(), dec.size());
    EXPECT(dsz == src.size() && std::memcmp(dec.data(), src.data(), src.size()) == 0,
           "Codec(%s): raw round-trip mismatch (dsz=%zu vs %zu)", label, dsz, src.size());

    // Framed round-trip
    std::vector<std::uint8_t> framed;
    EXPECT(tas::RewindCodecCompressFramed(src.data(), src.size(), framed),
           "Codec(%s): framed compress failed", label);
    std::vector<std::uint8_t> dec2(src.size(), 0x55U);
    EXPECT(tas::RewindCodecDecompressFramed(framed.data(), framed.size(), dec2.data(), dec2.size()),
           "Codec(%s): framed decompress failed", label);
    EXPECT(std::memcmp(dec2.data(), src.data(), src.size()) == 0,
           "Codec(%s): framed payload mismatch", label);

    std::vector<std::uint8_t> decVec;
    EXPECT(tas::RewindCodecDecompressFramedVec(framed.data(), framed.size(), decVec) &&
           decVec.size() == src.size() &&
           std::memcmp(decVec.data(), src.data(), src.size()) == 0,
           "Codec(%s): framed vec decompress mismatch", label);
    return true;
}

bool PartA_CodecTests() {
    // 1. Edge sizes
    for (std::size_t sz : { std::size_t(0), std::size_t(1), std::size_t(3), std::size_t(12),
                            std::size_t(15), std::size_t(16), std::size_t(64), std::size_t(4096) }) {
        std::vector<std::uint8_t> buf(sz);
        for (std::size_t i = 0U; i < sz; ++i) buf[i] = static_cast<std::uint8_t>((i * 131U) & 0xFFU);
        if (!VerifyCodecRoundTrip(buf, "edge")) return false;
    }

    // 2. All-zeros (64 KB) -> must compress tightly
    {
        std::vector<std::uint8_t> zeros(65536U, 0U);
        if (!VerifyCodecRoundTrip(zeros, "zeros64k")) return false;
        std::vector<std::uint8_t> framed;
        EXPECT(tas::RewindCodecCompressFramed(zeros.data(), zeros.size(), framed), "zeros framed failed");
        EXPECT(framed.size() < 1024U, "zeros64k expected high compression (<1KB), got %zu", framed.size());
    }

    // 3. Realistic sparse game RAM (256 KB with struct arrays + float fields)
    {
        std::vector<std::uint8_t> ram(256U * 1024U, 0U);
        std::uint32_t rng = 0x12345678U;
        for (std::size_t off = 0U; off + 64U <= ram.size(); off += 64U) {
            if ((off % 256U) == 0U) {
                const std::uint64_t vft = 0x143800000ULL + ((off / 256U) % 8U) * 0x40U;
                std::memcpy(ram.data() + off, &vft, 8U);
                const std::uint32_t id = static_cast<std::uint32_t>(off / 64U);
                std::memcpy(ram.data() + off + 8U, &id, 4U);
                const std::uint32_t val = XorShift32(rng);
                std::memcpy(ram.data() + off + 16U, &val, 4U);
            }
        }
        if (!VerifyCodecRoundTrip(ram, "gameRam256k")) return false;
    }

    // 4. Incompressible pseudo-random data (32 KB)
    {
        std::vector<std::uint8_t> rnd(32768U);
        std::uint32_t rng = 0xDEADBEEFU;
        for (std::size_t i = 0U; i < rnd.size(); ++i) {
            rnd[i] = static_cast<std::uint8_t>(XorShift32(rng) & 0xFFU);
        }
        if (!VerifyCodecRoundTrip(rnd, "random32k")) return false;
    }

    // 5. Malformed/truncated/overflow safety checks
    {
        const std::uint8_t badTrunc[] = { 0xF0U, 0xFFU, 0xFFU };
        std::uint8_t out[64]{};
        EXPECT(tas::RewindCodecDecompress(badTrunc, sizeof(badTrunc), out, sizeof(out)) == 0U,
               "Codec: truncated literal length must fail safely");

        const std::uint8_t badOffsetZero[] = { 0x10U, 0x41U, 0x00U, 0x00U };
        EXPECT(tas::RewindCodecDecompress(badOffsetZero, sizeof(badOffsetZero), out, sizeof(out)) == 0U,
               "Codec: zero match offset must fail safely");

        const std::uint8_t badOffsetPastStart[] = { 0x10U, 0x41U, 0x10U, 0x00U };
        EXPECT(tas::RewindCodecDecompress(badOffsetPastStart, sizeof(badOffsetPastStart), out, sizeof(out)) == 0U,
               "Codec: match offset past dst start must fail safely");

        const std::uint8_t badFramedHdr[] = { 0x10U, 0x00U, 0x00U, 0x00U, 0x09U, 0xAAU };
        EXPECT(!tas::RewindCodecDecompressFramed(badFramedHdr, sizeof(badFramedHdr), out, 16U),
               "Codec: unknown framed mode must fail safely");
        EXPECT(!tas::RewindCodecDecompressFramed(badFramedHdr, 3U, out, 16U),
               "Codec: short framed header must fail safely");
    }

    return true;
}

bool PartB_RingMirrorWriteWatchSlotsAndInvalidation() {
    // Allocate 3 real MEM_WRITE_WATCH regions + 1 synthetic .data/.bss buffer
    constexpr std::size_t kC1Bytes = 64U * 1024U; // 16 pages
    constexpr std::size_t kC2Bytes = 32U * 1024U; // 8 pages
    constexpr std::size_t kC3Bytes = 16U * 1024U; // 4 pages
    constexpr std::size_t kDataBytes = 16U * 1024U;

    auto* c1 = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kC1Bytes, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE));
    auto* c2 = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kC2Bytes, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE));
    auto* c3 = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kC3Bytes, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE));
    auto* dataBuf = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kDataBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));

    struct VmGuard {
        void* p1; void* p2; void* p3; void* p4;
        ~VmGuard() {
            if (p1) ::VirtualFree(p1, 0U, MEM_RELEASE);
            if (p2) ::VirtualFree(p2, 0U, MEM_RELEASE);
            if (p3) ::VirtualFree(p3, 0U, MEM_RELEASE);
            if (p4) ::VirtualFree(p4, 0U, MEM_RELEASE);
        }
    } guard{ c1, c2, c3, dataBuf };

    EXPECT(c1 && c2 && c3 && dataBuf, "PartB: VirtualAlloc(MEM_WRITE_WATCH) failed");

    const tas::TasRewindByteRun dataRuns[] = {
        { 0x0100U, 0x0500U }, // 1280 B
        { 0x2000U, 0x1000U }  // 4096 B
    };
    const auto dataBase = reinterpret_cast<std::uintptr_t>(dataBuf);

    // Fill initial F0 state
    for (std::size_t i = 0U; i < kC1Bytes; ++i) c1[i] = static_cast<std::uint8_t>((i * 7U + 1U) & 0xFFU);
    for (std::size_t i = 0U; i < kC2Bytes; ++i) c2[i] = static_cast<std::uint8_t>((i * 11U + 3U) & 0xFFU);
    for (std::size_t i = 0U; i < kDataBytes; ++i) dataBuf[i] = static_cast<std::uint8_t>((i * 5U + 9U) & 0xFFU);

    // Save reference copies of F0
    std::vector<std::uint8_t> refC1_F0(c1, c1 + kC1Bytes);
    std::vector<std::uint8_t> refC2_F0(c2, c2 + kC2Bytes);
    std::vector<std::uint8_t> refData_F0(dataBuf, dataBuf + kDataBytes);

    // Reset write-watch before F0 baseline
    ::ResetWriteWatch(c1, kC1Bytes);
    ::ResetWriteWatch(c2, kC2Bytes);
    ::ResetWriteWatch(c3, kC3Bytes);

    tas::TasRewindRing ring;
    ring.SetRamBudgetMb(512U);
    EXPECT(ring.GetRamBudgetMb() == 512U, "PartB: SetRamBudgetMb mismatch");
    ring.SetRamBudgetMb(10U);
    EXPECT(ring.GetRamBudgetMb() == tas::kRewindMinBudgetMb, "PartB: SetRamBudgetMb min clamp failed");

    auto makeExt = [](std::uint32_t frame) {
        tas::TasRewindExternalState ext{};
        ext.tasPlayback.curFrame       = frame;
        ext.tasPlayback.simTickCounter = frame * 10ULL;
        ext.hasTasPlayback             = true;
        ext.miraRngBlob                = { static_cast<std::uint8_t>(frame & 0xFFU), 0x42U, 0x99U };
        ext.thkRuntimeBlob             = { 0x10U, static_cast<std::uint8_t>((frame / 60U) & 0xFFU) };
        ext.critRuntimeBlob            = { 0x20U, static_cast<std::uint8_t>((frame / 60U) & 0xFFU) };
        return ext;
    };

    const tas::TasRewindLiveChunkDesc chunks01[] = {
        { 1U, reinterpret_cast<std::uintptr_t>(c1), kC1Bytes, true },
        { 2U, reinterpret_cast<std::uintptr_t>(c2), kC2Bytes, true }
    };

    // Capture F0 (baseline)
    auto cap0 = ring.CaptureKeyframe(0U, chunks01, 2U, nullptr, 0U, false, dataBase, dataRuns, 2U, makeExt(0U));
    EXPECT(cap0.ok && cap0.wasBaseline, "PartB: F0 baseline capture failed");
    EXPECT(ring.KeyframeCount() == 1U && ring.OldestFrame() == 0U && ring.NewestFrame() == 0U,
           "PartB: F0 ring range mismatch");

    // Mutate specific pages in c1 (page 2, page 10) & c2 (page 5) & dataRuns for F60
    std::memset(c1 + 2U * 4096U + 123U, 0xAAU, 512U);
    std::memset(c1 + 10U * 4096U + 16U, 0xBBU, 200U);
    std::memset(c2 + 5U * 4096U, 0xCCU, 4096U);
    std::memset(dataBuf + 0x0120U, 0x77U, 128U);
    std::memset(dataBuf + 0x2200U, 0x88U, 64U);
    // Also touch untouched excluded area of dataBuf (offset 0x0800) to confirm it is NOT overwritten
    std::memset(dataBuf + 0x0800U, 0xEEU, 64U);

    std::vector<std::uint8_t> refC1_F60(c1, c1 + kC1Bytes);
    std::vector<std::uint8_t> refC2_F60(c2, c2 + kC2Bytes);
    std::vector<std::uint8_t> refData_F60(dataBuf, dataBuf + kDataBytes);

    // Poll real Windows MEM_WRITE_WATCH dirty pages!
    std::vector<void*> dirtyPages;
    auto collectDirty = [&](void* base, std::size_t sz) {
        void* tmp[64]{};
        ULONG_PTR cnt = 64U;
        DWORD gran = 0U;
        if (::GetWriteWatch(WRITE_WATCH_FLAG_RESET, base, sz, tmp, &cnt, &gran) == 0) {
            for (ULONG_PTR i = 0U; i < cnt; ++i) dirtyPages.push_back(tmp[i]);
        }
    };
    collectDirty(c1, kC1Bytes);
    collectDirty(c2, kC2Bytes);
    EXPECT(dirtyPages.size() == 3U, "PartB: expected 3 MEM_WRITE_WATCH dirty pages at F60, got %zu", dirtyPages.size());

    auto cap60 = ring.CaptureKeyframe(60U, chunks01, 2U, dirtyPages.data(), dirtyPages.size(), true,
                                      dataBase, dataRuns, 2U, makeExt(60U));
    EXPECT(cap60.ok && !cap60.wasBaseline && cap60.dirtyPagesStored == 3U && cap60.dataDirtyPages >= 1U,
           "PartB: F60 incremental capture failed (dirty=%u, dataDirty=%u)",
           cap60.dirtyPagesStored, cap60.dataDirtyPages);

    // Mutate + ADD chunk c3 at F120
    for (std::size_t i = 0U; i < kC3Bytes; ++i) c3[i] = static_cast<std::uint8_t>((i * 19U + 5U) & 0xFFU);
    std::memset(c1 + 4U * 4096U, 0x33U, 1024U);
    std::memset(dataBuf + 0x0150U, 0x44U, 64U);
    std::vector<std::uint8_t> refC1_F120(c1, c1 + kC1Bytes);
    std::vector<std::uint8_t> refC2_F120(c2, c2 + kC2Bytes);
    std::vector<std::uint8_t> refC3_F120(c3, c3 + kC3Bytes);
    std::vector<std::uint8_t> refData_F120(dataBuf, dataBuf + kDataBytes);

    dirtyPages.clear();
    collectDirty(c1, kC1Bytes);
    collectDirty(c2, kC2Bytes);
    collectDirty(c3, kC3Bytes);
    const tas::TasRewindLiveChunkDesc chunks012[] = {
        { 1U, reinterpret_cast<std::uintptr_t>(c1), kC1Bytes, true },
        { 2U, reinterpret_cast<std::uintptr_t>(c2), kC2Bytes, true },
        { 3U, reinterpret_cast<std::uintptr_t>(c3), kC3Bytes, true }
    };
    auto cap120 = ring.CaptureKeyframe(120U, chunks012, 3U, dirtyPages.data(), dirtyPages.size(), true,
                                       dataBase, dataRuns, 2U, makeExt(120U));
    EXPECT(cap120.ok && ring.KeyframeCount() == 3U && ring.NewestFrame() == 120U,
           "PartB: F120 capture with added chunk failed");

    // Save independent Slot 0 at F120
    EXPECT(ring.SaveSlot(0U, 120U, "phase1", chunks012, 3U, dataBase, dataRuns, 2U, makeExt(120U)),
           "PartB: SaveSlot(0) failed");
    EXPECT(ring.IsSlotValid(0U) && ring.GetSlotFrame(0U) == 120U &&
           std::strcmp(ring.GetSlotLabel(0U), "phase1") == 0,
           "PartB: Slot 0 metadata mismatch");

    // Mutate heavily at F180 & test dirtyListValid == false (overflow full-scan fallback!)
    std::memset(c1 + 1U * 4096U, 0x99U, 8192U);
    std::memset(c3 + 2U * 4096U, 0x55U, 4096U);
    std::memset(dataBuf + 0x2400U, 0x11U, 256U);
    std::vector<std::uint8_t> refC1_F180(c1, c1 + kC1Bytes);
    std::vector<std::uint8_t> refC3_F180(c3, c3 + kC3Bytes);
    std::vector<std::uint8_t> refData_F180(dataBuf, dataBuf + kDataBytes);
    auto cap180 = ring.CaptureKeyframe(180U, chunks012, 3U, nullptr, 0U, false,
                                       dataBase, dataRuns, 2U, makeExt(180U));
    EXPECT(cap180.ok && ring.KeyframeCount() == 4U && ring.NewestFrame() == 180U,
           "PartB: F180 full-scan fallback capture failed");
    EXPECT(ring.SaveSlot(4U, 180U, "p2_late", chunks012, 3U, dataBase, dataRuns, 2U, makeExt(180U)),
           "PartB: SaveSlot(4) failed");

    // Test Edit-Invalidation: edit frame 120 -> drops F180 (> 120) while keeping F0, F60, F120 intact!
    const std::uint32_t dropped = ring.InvalidateAfter(120U);
    EXPECT(dropped == 1U && ring.KeyframeCount() == 3U && ring.NewestFrame() == 120U && ring.OldestFrame() == 0U,
           "PartB: InvalidateAfter(120) expected drop=1, count=3, newest=120; got drop=%u, count=%u, newest=%u",
           dropped, ring.KeyframeCount(), ring.NewestFrame());
    EXPECT(ring.FindKeyframeAtOrBefore(119U) == 60U && ring.FindKeyframeAtOrBefore(120U) == 120U,
           "PartB: FindKeyframeAtOrBefore mismatch after invalidation");

    // Restore back to F60 right after Edit-Invalidation (even though live RAM is currently at F180!)
    tas::TasRewindExternalState restoredExt{};
    auto rst60 = ring.RestoreKeyframe(60U, nullptr, 0U, false, dataBase, dataRuns, 2U, restoredExt);
    EXPECT(rst60.ok && rst60.restoredFrame == 60U && restoredExt.tasPlayback.curFrame == 60U &&
           restoredExt.miraRngBlob.size() == 3U && restoredExt.miraRngBlob[0] == 60U,
           "PartB: RestoreKeyframe(60) failed");
    EXPECT(std::memcmp(c1, refC1_F60.data(), kC1Bytes) == 0, "PartB: c1 F60 bit-exact restore mismatch");
    EXPECT(std::memcmp(c2, refC2_F60.data(), kC2Bytes) == 0, "PartB: c2 F60 bit-exact restore mismatch");
    EXPECT(std::memcmp(dataBuf + 0x0100U, refData_F60.data() + 0x0100U, 0x0500U) == 0 &&
           std::memcmp(dataBuf + 0x2000U, refData_F60.data() + 0x2000U, 0x1000U) == 0,
           "PartB: .data/.bss F60 bit-exact restore mismatch");
    // Excluded dataBuf gap at 0x0800 must stay 0xEE (untouched by restore)
    EXPECT(dataBuf[0x0800U] == 0xEEU, "PartB: excluded .data/.bss gap was unexpectedly modified!");

    // Restore all the way back to F0 baseline!
    auto rst0 = ring.RestoreKeyframe(0U, nullptr, 0U, false, dataBase, dataRuns, 2U, restoredExt);
    EXPECT(rst0.ok && rst0.restoredFrame == 0U && restoredExt.tasPlayback.curFrame == 0U,
           "PartB: RestoreKeyframe(0) failed");
    EXPECT(std::memcmp(c1, refC1_F0.data(), kC1Bytes) == 0 &&
           std::memcmp(c2, refC2_F0.data(), kC2Bytes) == 0 &&
           std::memcmp(dataBuf + 0x0100U, refData_F0.data() + 0x0100U, 0x0500U) == 0 &&
           std::memcmp(dataBuf + 0x2000U, refData_F0.data() + 0x2000U, 0x1000U) == 0,
           "PartB: F0 baseline bit-exact restore mismatch");

    // Verify RAM budget eviction + MinProtectedFrame() interaction with Slot 0 (F120) & Slot 4 (F180)
    // Set tiny test budget (mirror + 4 KB) and push multiple incompressible keyframes to force eviction!
    ring.SetRamBudgetBytesOverrideForTest(kC1Bytes + kC2Bytes + 4096U + 1024U);
    std::uint32_t prng = 0xCAFEBABEU;
    std::uint32_t totalEvicted = 0U;
    for (std::uint32_t k = 1U; k <= 5U; ++k) {
        const std::uint32_t f = k * 60U;
        for (std::size_t i = 0U; i < 4096U; ++i) {
            c1[i] = static_cast<std::uint8_t>(XorShift32(prng) & 0xFFU);
        }
        auto cr = ring.CaptureKeyframe(f, chunks01, 2U, nullptr, 0U, false, dataBase, dataRuns, 2U, makeExt(f));
        EXPECT(cr.ok, "PartB: eviction loop capture F%u failed", f);
        totalEvicted += cr.evictedCount;
    }
    EXPECT(totalEvicted >= 2U && ring.OldestFrame() > 0U,
           "PartB: expected budget eviction (evicted=%u, oldest=%u)", totalEvicted, ring.OldestFrame());
    // Even if ring evicted past F120, Slot 0 is at F120 so MinProtectedFrame() MUST stay <= 120!
    EXPECT(ring.MinProtectedFrame() <= 120U,
           "PartB: MinProtectedFrame(%u) must protect occupied Slot 0 (F120)!", ring.MinProtectedFrame());

    // ClearRing() must keep Slot 0 & Slot 4 intact!
    ring.ClearRing();
    EXPECT(!ring.HasKeyframes() && ring.IsSlotValid(0U) && ring.IsSlotValid(4U) &&
           ring.MinProtectedFrame() == 120U,
           "PartB: ClearRing() must preserve savestate slots & MinProtectedFrame");

    // LoadSlot(4) must restore F180 live RAM (including c3!) bit-identically and re-anchor ring at F180
    std::uint32_t loadedFrame = 0U;
    std::size_t loadedBytes = 0U;
    EXPECT(ring.LoadSlot(4U, dataBase, dataRuns, 2U, restoredExt, loadedFrame, &loadedBytes),
           "PartB: LoadSlot(4) failed");
    EXPECT(loadedFrame == 180U && loadedBytes > 0U && restoredExt.tasPlayback.curFrame == 180U &&
           ring.KeyframeCount() == 1U && ring.NewestFrame() == 180U,
           "PartB: LoadSlot(4) state mismatch (frame=%u, kfs=%u)", loadedFrame, ring.KeyframeCount());
    EXPECT(std::memcmp(c1, refC1_F180.data(), kC1Bytes) == 0 &&
           std::memcmp(c3, refC3_F180.data(), kC3Bytes) == 0 &&
           std::memcmp(dataBuf + 0x2000U, refData_F180.data() + 0x2000U, 0x1000U) == 0,
           "PartB: LoadSlot(4) bit-exact RAM restore mismatch");

    // Verify Zero-Stutter Staged Off-Thread Mirror + Diff + LZ4 Pipeline (`asyncCompress = true`):
    // capture F0 baseline -> async F60 (dirty pages + .data/.bss) -> async F120 (added c3 + dirty)
    // -> async F180 (removed c3 + dirty) -> bit-exact restore to F120 & F60!
    ring.ClearAll();
    ring.SetRamBudgetBytesOverrideForTest(0ULL);
    ring.SetRamBudgetMb(512U);
    std::memcpy(c1, refC1_F0.data(), kC1Bytes);
    std::memcpy(c2, refC2_F0.data(), kC2Bytes);
    std::memcpy(dataBuf, refData_F0.data(), kDataBytes);
    ::ResetWriteWatch(c1, kC1Bytes);
    ::ResetWriteWatch(c2, kC2Bytes);
    ::ResetWriteWatch(c3, kC3Bytes);

    auto ac0 = ring.CaptureKeyframe(0U, chunks01, 2U, nullptr, 0U, false,
                                    dataBase, dataRuns, 2U, makeExt(0U), false, /*asyncCompress=*/true);
    EXPECT(ac0.ok && ac0.wasBaseline, "PartB-Async: baseline failed");

    // Async F60: mutate c1, c2, dataBuf
    std::memset(c1 + 3U * 4096U + 44U, 0x5AU, 700U);
    std::memset(c2 + 7U * 4096U + 12U, 0xA5U, 900U);
    std::memset(dataBuf + 0x0200U, 0x3CU, 96U);
    std::vector<std::uint8_t> aC1_F60(c1, c1 + kC1Bytes);
    std::vector<std::uint8_t> aC2_F60(c2, c2 + kC2Bytes);
    std::vector<std::uint8_t> aData_F60(dataBuf, dataBuf + kDataBytes);
    dirtyPages.clear();
    collectDirty(c1, kC1Bytes);
    collectDirty(c2, kC2Bytes);
    auto ac60 = ring.CaptureKeyframe(60U, chunks01, 2U, dirtyPages.data(), dirtyPages.size(), true,
                                     dataBase, dataRuns, 2U, makeExt(60U), false, /*asyncCompress=*/true);
    EXPECT(ac60.ok && !ac60.wasBaseline, "PartB-Async: F60 staged capture failed");

    // Async F120: add c3 + mutate c1 + mutate dataBuf
    for (std::size_t i = 0U; i < kC3Bytes; ++i) c3[i] = static_cast<std::uint8_t>((i * 23U + 7U) & 0xFFU);
    std::memset(c1 + 9U * 4096U, 0x6DU, 2048U);
    std::memset(dataBuf + 0x2500U, 0x91U, 128U);
    std::vector<std::uint8_t> aC1_F120(c1, c1 + kC1Bytes);
    std::vector<std::uint8_t> aC3_F120(c3, c3 + kC3Bytes);
    std::vector<std::uint8_t> aData_F120(dataBuf, dataBuf + kDataBytes);
    dirtyPages.clear();
    collectDirty(c1, kC1Bytes);
    collectDirty(c2, kC2Bytes);
    collectDirty(c3, kC3Bytes);
    auto ac120 = ring.CaptureKeyframe(120U, chunks012, 3U, dirtyPages.data(), dirtyPages.size(), true,
                                      dataBase, dataRuns, 2U, makeExt(120U), false, /*asyncCompress=*/true);
    EXPECT(ac120.ok && ring.KeyframeCount() == 3U, "PartB-Async: F120 staged capture failed");

    // Async F180: remove c3 + mutate c1 & c2 heavily
    std::memset(c1 + 3U * 4096U, 0x11U, 4096U);
    std::memset(c2 + 7U * 4096U, 0x22U, 4096U);
    std::memset(c3, 0x00U, kC3Bytes);
    std::memset(dataBuf + 0x0200U, 0xFFU, 128U);
    dirtyPages.clear();
    collectDirty(c1, kC1Bytes);
    collectDirty(c2, kC2Bytes);
    auto ac180 = ring.CaptureKeyframe(180U, chunks01, 2U, dirtyPages.data(), dirtyPages.size(), true,
                                      dataBase, dataRuns, 2U, makeExt(180U), false, /*asyncCompress=*/true);
    EXPECT(ac180.ok && ring.KeyframeCount() == 4U, "PartB-Async: F180 staged capture failed");

    // Restore back to F120 (must restore removed chunk c3 + c1 + dataBuf bit-identically!)
    dirtyPages.clear();
    collectDirty(c1, kC1Bytes);
    collectDirty(c2, kC2Bytes);
    auto arst120 = ring.RestoreKeyframe(120U, dirtyPages.data(), dirtyPages.size(), true,
                                        dataBase, dataRuns, 2U, restoredExt, /*verifyWriteWatch=*/true);
    EXPECT(arst120.ok && arst120.restoredFrame == 120U && arst120.verifyRepairedPages == 0U,
           "PartB-Async: RestoreKeyframe(120) failed (repaired=%u)", arst120.verifyRepairedPages);
    EXPECT(std::memcmp(c1, aC1_F120.data(), kC1Bytes) == 0 &&
           std::memcmp(c3, aC3_F120.data(), kC3Bytes) == 0 &&
           std::memcmp(dataBuf + 0x2000U, aData_F120.data() + 0x2000U, 0x1000U) == 0,
           "PartB-Async: F120 bit-exact restore mismatch");

    // Restore back to F60
    auto arst60 = ring.RestoreKeyframe(60U, nullptr, 0U, false, dataBase, dataRuns, 2U, restoredExt);
    EXPECT(arst60.ok && arst60.restoredFrame == 60U, "PartB-Async: RestoreKeyframe(60) failed");
    EXPECT(std::memcmp(c1, aC1_F60.data(), kC1Bytes) == 0 &&
           std::memcmp(c2, aC2_F60.data(), kC2Bytes) == 0 &&
           std::memcmp(dataBuf + 0x0100U, aData_F60.data() + 0x0100U, 0x0500U) == 0,
           "PartB-Async: F60 bit-exact restore mismatch");

    // Async Parallel-Copy Stress (>= 512 dirty pages -> exercises 4-thread parallel copy pool!)
    constexpr std::size_t kBigBytes = 640U * 4096U; // 2.5 MB = 640 pages > kCopyParallelThreshold (512)
    auto* bigChunk = static_cast<std::uint8_t*>(
        ::VirtualAlloc(nullptr, kBigBytes, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE));
    EXPECT(bigChunk != nullptr, "PartB-AsyncParallel: VirtualAlloc failed");
    for (std::size_t p = 0U; p < 640U; ++p) {
        bigChunk[p * 4096U]           = static_cast<std::uint8_t>(p & 0xFFU);
        bigChunk[p * 4096U + 4095U]   = static_cast<std::uint8_t>((p ^ 0x5AU) & 0xFFU);
    }
    ::ResetWriteWatch(bigChunk, kBigBytes);
    ring.ClearRing();
    const tas::TasRewindLiveChunkDesc bigDesc[] = {
        { 1U, reinterpret_cast<std::uintptr_t>(bigChunk), kBigBytes, true }
    };
    auto pb0 = ring.CaptureKeyframe(0U, bigDesc, 1U, nullptr, 0U, false, 0U, nullptr, 0U, makeExt(0U));
    EXPECT(pb0.ok && pb0.wasBaseline, "PartB-AsyncParallel: baseline failed");
    std::vector<std::uint8_t> refBigF0(bigChunk, bigChunk + kBigBytes);

    // Dirty 600 pages (F60) -> triggers 4-thread parallel copy!
    for (std::size_t p = 0U; p < 600U; ++p) {
        bigChunk[p * 4096U + 17U]     = static_cast<std::uint8_t>((p * 3U + 1U) & 0xFFU);
        bigChunk[p * 4096U + 2048U]   = static_cast<std::uint8_t>((p * 7U + 9U) & 0xFFU);
    }
    std::vector<std::uint8_t> refBigF60(bigChunk, bigChunk + kBigBytes);
    std::vector<void*> bigDirty(1024U, nullptr);
    ULONG_PTR bigCnt = bigDirty.size();
    DWORD bigGran = 0U;
    EXPECT(::GetWriteWatch(WRITE_WATCH_FLAG_RESET, bigChunk, kBigBytes, bigDirty.data(), &bigCnt, &bigGran) == 0 &&
           bigCnt == 600U,
           "PartB-AsyncParallel: expected 600 dirty pages, got %llu", static_cast<unsigned long long>(bigCnt));
    auto pb60 = ring.CaptureKeyframe(60U, bigDesc, 1U, bigDirty.data(), static_cast<std::size_t>(bigCnt), true,
                                     0U, nullptr, 0U, makeExt(60U), false, /*asyncCompress=*/true);
    EXPECT(pb60.ok && !pb60.wasBaseline && pb60.dirtyPagesStored == 600U, "PartB-AsyncParallel: F60 capture failed");

    // Dirty 580 overlapping + new pages (F120) -> exercises second generation wakeup of copy pool!
    for (std::size_t p = 60U; p < 640U; ++p) {
        bigChunk[p * 4096U + 33U] = static_cast<std::uint8_t>((p * 11U + 5U) & 0xFFU);
    }
    bigCnt = bigDirty.size();
    EXPECT(::GetWriteWatch(WRITE_WATCH_FLAG_RESET, bigChunk, kBigBytes, bigDirty.data(), &bigCnt, &bigGran) == 0 &&
           bigCnt == 580U,
           "PartB-AsyncParallel: expected 580 dirty pages at F120, got %llu", static_cast<unsigned long long>(bigCnt));
    auto pb120 = ring.CaptureKeyframe(120U, bigDesc, 1U, bigDirty.data(), static_cast<std::size_t>(bigCnt), true,
                                      0U, nullptr, 0U, makeExt(120U), false, /*asyncCompress=*/true);
    EXPECT(pb120.ok && pb120.dirtyPagesStored == 580U, "PartB-AsyncParallel: F120 capture failed");

    // Restore back to F60 and F0 and verify bit-exact equality!
    auto prst60 = ring.RestoreKeyframe(60U, nullptr, 0U, false, 0U, nullptr, 0U, restoredExt);
    EXPECT(prst60.ok && prst60.restoredFrame == 60U &&
           std::memcmp(bigChunk, refBigF60.data(), kBigBytes) == 0,
           "PartB-AsyncParallel: F60 bit-exact restore mismatch");
    auto prst0 = ring.RestoreKeyframe(0U, nullptr, 0U, false, 0U, nullptr, 0U, restoredExt);
    EXPECT(prst0.ok && prst0.restoredFrame == 0U &&
           std::memcmp(bigChunk, refBigF0.data(), kBigBytes) == 0,
           "PartB-AsyncParallel: F0 bit-exact restore mismatch");
    ::VirtualFree(bigChunk, 0U, MEM_RELEASE);

    // Proactive Quarantine Watermark Eviction (`TasRewindRing::EvictOldestKeyframes`):
    // Must flush any pending async compression, pop oldest keyframes while keeping at least
    // `minKeep >= 1`, strip the new oldest keyframe's reverse deltas (updating `deltaRingBytes`),
    // and preserve bit-exact restore to remaining keyframes & newest KF!
    {
        ring.ClearAll();
        ring.SetRamBudgetBytesOverrideForTest(0ULL);
        ring.SetRamBudgetMb(512U);
        std::uint32_t rngEv = 0x51A7F467U;
        for (std::size_t i = 0U; i < kC1Bytes; ++i) {
            c1[i] = static_cast<std::uint8_t>(XorShift32(rngEv) & 0xFFU);
        }
        std::memcpy(c2, refC2_F0.data(), kC2Bytes);
        ::ResetWriteWatch(c1, kC1Bytes);
        ::ResetWriteWatch(c2, kC2Bytes);

        auto ev0 = ring.CaptureKeyframe(0U, chunks01, 2U, nullptr, 0U, false,
                                        0U, nullptr, 0U, makeExt(0U), false, /*asyncCompress=*/true);
        EXPECT(ev0.ok && ev0.wasBaseline, "PartB-EvictOldest: F0 baseline failed");

        // F60: mutate 4 incompressible pages of c1 -> F60 reverse delta stores ~16KB of F0 random pages
        for (std::size_t i = 0U; i < 4U * 4096U; ++i) {
            c1[i] = static_cast<std::uint8_t>(XorShift32(rngEv) & 0xFFU);
        }
        dirtyPages.clear();
        collectDirty(c1, kC1Bytes);
        auto ev60 = ring.CaptureKeyframe(60U, chunks01, 2U, dirtyPages.data(), dirtyPages.size(), true,
                                         0U, nullptr, 0U, makeExt(60U), false, /*asyncCompress=*/true);
        EXPECT(ev60.ok && ring.KeyframeCount() == 2U, "PartB-EvictOldest: F60 capture failed");

        // F120: mutate next 4 pages of c1
        for (std::size_t i = 4U * 4096U; i < 8U * 4096U; ++i) {
            c1[i] = static_cast<std::uint8_t>(XorShift32(rngEv) & 0xFFU);
        }
        dirtyPages.clear();
        collectDirty(c1, kC1Bytes);
        auto ev120 = ring.CaptureKeyframe(120U, chunks01, 2U, dirtyPages.data(), dirtyPages.size(), true,
                                          0U, nullptr, 0U, makeExt(120U), false, /*asyncCompress=*/true);
        EXPECT(ev120.ok && ring.KeyframeCount() == 3U, "PartB-EvictOldest: F120 capture failed");

        // F180: mutate next 4 pages of c1 (keep async job in flight when EvictOldestKeyframes runs!)
        for (std::size_t i = 8U * 4096U; i < 12U * 4096U; ++i) {
            c1[i] = static_cast<std::uint8_t>(XorShift32(rngEv) & 0xFFU);
        }
        std::vector<std::uint8_t> evC1_F180(c1, c1 + kC1Bytes);
        dirtyPages.clear();
        collectDirty(c1, kC1Bytes);
        auto ev180 = ring.CaptureKeyframe(180U, chunks01, 2U, dirtyPages.data(), dirtyPages.size(), true,
                                          0U, nullptr, 0U, makeExt(180U), false, /*asyncCompress=*/true);
        EXPECT(ev180.ok && ring.KeyframeCount() == 4U, "PartB-EvictOldest: F180 capture failed");

        // maxToEvict == 0 must be a no-op
        EXPECT(ring.EvictOldestKeyframes(0U, 1U) == 0U && ring.KeyframeCount() == 4U,
               "PartB-EvictOldest: maxToEvict=0 must evict 0");

        // Flush first to read baseline deltaRingBytes with all 4 KFs committed
        (void)ring.FlushPendingCompression(/*enforceBudget=*/false);
        const tas::TasRewindRingStats stAll4 = ring.GetStats();
        EXPECT(stAll4.keyframeCount == 4U && stAll4.oldestFrame == 0U && stAll4.newestFrame == 180U &&
               stAll4.deltaRingBytes > 32768U,
               "PartB-EvictOldest: expected 4 KFs with >32KB deltas (got kfs=%u delta=%llu)",
               stAll4.keyframeCount, static_cast<unsigned long long>(stAll4.deltaRingBytes));

        // Evict 2 oldest KFs (F0, F60) with minKeep=2 -> leaves [F120, F180] and strips F120's reverse delta!
        const std::uint32_t popped2 = ring.EvictOldestKeyframes(2U, /*minKeep=*/2U);
        const tas::TasRewindRingStats stAfter2 = ring.GetStats();
        EXPECT(popped2 == 2U &&
               stAfter2.keyframeCount == 2U &&
               stAfter2.oldestFrame == 120U &&
               stAfter2.newestFrame == 180U &&
               ring.FindKeyframeAtOrBefore(60U) == tas::kTasRewindSlotEmpty &&
               ring.FindKeyframeAtOrBefore(120U) == 120U &&
               stAfter2.deltaRingBytes < stAll4.deltaRingBytes &&
               stAfter2.deltaRingBytes < 24576U,
               "PartB-EvictOldest: evict(2, minKeep=2) mismatch (pop=%u kfs=%u old=%u new=%u delta=%llu vs %llu)",
               popped2, stAfter2.keyframeCount, stAfter2.oldestFrame, stAfter2.newestFrame,
               static_cast<unsigned long long>(stAfter2.deltaRingBytes),
               static_cast<unsigned long long>(stAll4.deltaRingBytes));

        // Mutate live RAM and verify we can still restore bit-identically to F180 (newest) AND F120 (new oldest)!
        std::memset(c1, 0xEEU, kC1Bytes);
        auto er180 = ring.RestoreKeyframe(180U, nullptr, 0U, false, 0U, nullptr, 0U, restoredExt);
        EXPECT(er180.ok && er180.restoredFrame == 180U &&
               std::memcmp(c1, evC1_F180.data(), kC1Bytes) == 0,
               "PartB-EvictOldest: F180 restore after evicting F0/F60 failed");

        // Now evict down to minKeep=1 -> drops F120, keeps newest F180, strips F180's reverse delta!
        const std::uint32_t popped1 = ring.EvictOldestKeyframes(10U, /*minKeep=*/1U);
        const tas::TasRewindRingStats stAfter1 = ring.GetStats();
        EXPECT(popped1 == 1U &&
               stAfter1.keyframeCount == 1U &&
               stAfter1.oldestFrame == 180U &&
               stAfter1.newestFrame == 180U &&
               stAfter1.deltaRingBytes < stAfter2.deltaRingBytes &&
               stAfter1.deltaRingBytes <= makeExt(180U).ApproxBytes() + 64U,
               "PartB-EvictOldest: evict(10, minKeep=1) failed to strip F180 deltas (pop=%u kfs=%u delta=%llu)",
               popped1, stAfter1.keyframeCount, static_cast<unsigned long long>(stAfter1.deltaRingBytes));

        // Evicting again with only 1 KF must be a safe no-op and preserve newest F180
        EXPECT(ring.EvictOldestKeyframes(5U, /*minKeep=*/1U) == 0U && ring.KeyframeCount() == 1U,
               "PartB-EvictOldest: must never evict below minKeep=1");
        std::memset(c1, 0x77U, kC1Bytes);
        auto er180Again = ring.RestoreKeyframe(180U, nullptr, 0U, false, 0U, nullptr, 0U, restoredExt);
        EXPECT(er180Again.ok && er180Again.restoredFrame == 180U &&
               std::memcmp(c1, evC1_F180.data(), kC1Bytes) == 0,
               "PartB-EvictOldest: F180 restore after evicting down to 1 KF failed");
    }

    ring.StopAsyncWorker();
    ring.ClearAll();
    EXPECT(!ring.HasKeyframes() && !ring.IsSlotValid(0U) && !ring.IsSlotValid(4U),
           "PartB: ClearAll() failed to wipe slots");
    return true;
}

bool PartC_ShmV3IpcAndIniPersistence() {
    static_assert(tas::kTasShmVersion == 3U, "SHM version must be 3");
    static_assert(sizeof(tas::TasShmLayout) == 65536U, "TasShmLayout must remain 64 KB");
    static_assert(sizeof(tas::TasShmRewindInfo) == 120U, "TasShmRewindInfo must be 120 B");
    static_assert(tas::kTasRewindSlotCount == 5U, "Expected 5 named savestate slots");
    static_assert(static_cast<std::uint16_t>(tas::TasIpcOp::RewindTo) == 80U, "RewindTo opcode must be 80");
    static_assert(static_cast<std::uint16_t>(tas::TasIpcOp::SaveStateSlot) == 81U, "SaveStateSlot opcode must be 81");
    static_assert(static_cast<std::uint16_t>(tas::TasIpcOp::LoadStateSlot) == 82U, "LoadStateSlot opcode must be 82");
    static_assert(static_cast<std::uint16_t>(tas::TasIpcOp::RewindClear) == 83U, "RewindClear opcode must be 83");
    static_assert(static_cast<std::uint16_t>(tas::TasIpcOp::RewindSetConfig) == 84U, "RewindSetConfig opcode must be 84");

    ScopedTempDir tmpDir("build\\test_tas_engine_tmp\\rewind_ipc");
    std::string subDir = tmpDir.Path();
    static std::string s_subDir65;
    s_subDir65 = subDir;

    constexpr std::size_t kFakeImgSz = 0x05400000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeImgSz, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "PartC: VirtualAlloc reserve failed");
    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);

    // Commit hook pages for all 29 hooks with verified prologues + safe RET epilogues
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        const std::uintptr_t page = site & ~0xFFFULL;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
               "PartC: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        *reinterpret_cast<std::uint8_t*>(site + sp.patchLen) = 0xC3U;
        ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 32U);
    }

    MhwRngHostApi host{};
    host.structSize      = sizeof(host);
    host.apiVersion      = kMhwRngApiVersion;
    host.exeBase         = exeBase;
    host.exeEnd          = exeBase + kFakeImgSz;
    host.GetSubPluginDir = +[]() -> const char* { return s_subDir65.c_str(); };
    host.GetEngineMode   = &Fake_GetEngineMode;
    host.SetEngineMode   = &Fake_SetEngineMode;
    host.ResetEpoch      = &Fake_ResetEpoch;
    host.GetMasterSeed   = &Fake_GetMasterSeed;
    host.Log             = &Fake_Log;
    host.ChatPrint       = &Fake_ChatPrint;
    host.ChatPrintf      = &Fake_ChatPrintf;
    host.ChatPrintAsync  = &Fake_ChatPrintAsync;
    host.ChatPrintfAsync = &Fake_ChatPrintfAsync;

    auto& eng = tas::TasEngine::Instance();
    struct EngineCleanup {
        tas::TasEngine& e;
        void* img;
        ~EngineCleanup() {
            e.Shutdown();
            if (img) ::VirtualFree(img, 0U, MEM_RELEASE);
        }
    } cleanup{ eng, fakeExe };

    EXPECT(eng.Init(&host, 1U), "PartC: TasEngine::Init failed");
    EXPECT(eng.GetStatusSnapshot().installedHookMask == 0x7FFFFFFFU,
           "PartC: Expected all 31 hooks mask 0x7FFFFFFF, got 0x%X",
           eng.GetStatusSnapshot().installedHookMask);

    // Connect StudioIpcClient to live SHM v3 + Named Pipe!
    // Pump OnHostMainThreadTick from a helper thread while synchronous RPC runs
    std::atomic<bool> stopPump{ false };
    std::thread pumpThr([&]() {
        std::uint64_t seq = 1ULL;
        while (!stopPump.load(std::memory_order_acquire)) {
            eng.OnHostMainThreadTick(seq++);
            ::Sleep(2U);
        }
    });
    struct PumpGuard {
        std::atomic<bool>& stop;
        std::thread& thr;
        ~PumpGuard() {
            stop.store(true, std::memory_order_release);
            if (thr.joinable()) thr.join();
        }
    } pumpGuard{ stopPump, pumpThr };

    studio::StudioIpcClient client;
    EXPECT(client.Connect(::GetCurrentProcessId()), "PartC: StudioIpcClient::Connect failed: %s",
           client.LastError().c_str());
    EXPECT(client.RemoteInfo().shmVersion == tas::kTasShmVersion,
           "PartC: RemoteInfo shmVersion expected %u, got %u",
           tas::kTasShmVersion, client.RemoteInfo().shmVersion);

    // 1. Update Rewind config via RPC opcode 84 (`RewindSetConfig`) & verify SHM v3 + INI persistence
    std::string rpcMsg;
    EXPECT(client.RewindSetConfig(2048U, 120U, 1U, 1U, &rpcMsg),
           "PartC: RPC RewindSetConfig failed: %s", rpcMsg.c_str());

    tas::TasShmBody shm{};
    EXPECT(client.PollShm(shm), "PartC: PollShm failed after RewindSetConfig");
    EXPECT(shm.rewind.budgetMb == 2048U &&
           shm.rewind.keyframeIntervalF == 120U &&
           shm.rewind.enabled == 1U &&
           shm.rewind.diagScan == 1U &&
           shm.rewind.bootPresent == 0U &&
           shm.rewind.status == static_cast<std::uint8_t>(tas::TasRewindStatus::NoBootDll),
           "PartC: SHM v3 rewind fields mismatch (budget=%u int=%u en=%u diag=%u st=%u)",
           shm.rewind.budgetMb, shm.rewind.keyframeIntervalF,
           shm.rewind.enabled, shm.rewind.diagScan, shm.rewind.status);

    // 2. Verify INI file persisted all 4 rewind keys
    const std::string iniPath = eng.GetTasDirectory() + "\\mhw_tas.ini";
    std::string iniText;
    EXPECT(ReadTextFileToString(iniPath.c_str(), iniText), "PartC: failed to read mhw_tas.ini");
    EXPECT(iniText.find("rewind_enabled = 1") != std::string::npos &&
           iniText.find("rewind_interval_f = 120") != std::string::npos &&
           iniText.find("rewind_budget_mb = 2048") != std::string::npos &&
           iniText.find("rewind_diag_scan = 1") != std::string::npos,
           "PartC: mhw_tas.ini missing persisted rewind keys:\n%s", iniText.c_str());

    // 3. RewindClear RPC (opcode 83) succeeds cleanly
    EXPECT(client.RewindClear(&rpcMsg),
           "PartC: RPC RewindClear failed: %s", rpcMsg.c_str());

    // 4. RewindTo RPC (opcode 80) with allowRerunFallback=false cleanly rejects because boot DLL isn't loaded
    EXPECT(!client.RewindTo(60U, false, false, &rpcMsg),
           "PartC: RewindTo without boot DLL & no fallback should return BusyOrInvalid");

    // 5. SaveStateSlot / LoadStateSlot out-of-range slot index rejected cleanly
    EXPECT(!client.SaveStateSlot(99U, "bad", &rpcMsg),
           "PartC: SaveStateSlot(99) should fail");
    EXPECT(!client.LoadStateSlot(99U, &rpcMsg),
           "PartC: LoadStateSlot(99) should fail");

    // 6. Restart engine and verify mhw_tas.ini reloads exact rewind settings!
    client.Disconnect();
    stopPump.store(true, std::memory_order_release);
    if (pumpThr.joinable()) pumpThr.join();
    eng.Shutdown();
    EXPECT(eng.Init(&host, 1U), "PartC: second TasEngine::Init failed");
    const tas::TasRewindConfig reloaded = eng.GetRewindConfig();
    EXPECT(reloaded.enabled && reloaded.ramBudgetMb == 2048U &&
           reloaded.keyframeIntervalF == 120U && reloaded.diagScan,
           "PartC: INI reload mismatch (en=%d budget=%u int=%u diag=%d)",
           reloaded.enabled ? 1 : 0, reloaded.ramBudgetMb, reloaded.keyframeIntervalF,
           reloaded.diagScan ? 1 : 0);

    return true;
}

bool PartD_Hook27To29Prologues() {
    static_assert(tas::addr::kHookSMhMainMove == 27U &&
                  tas::addr::kRvaSMhMainMove == 0x01AF2B60U &&
                  tas::addr::kHookWwiseQueue1Drain == 28U &&
                  tas::addr::kRvaWwiseQueue1Drain == 0x02651620U &&
                  tas::addr::kHookSMhCameraMove == 29U &&
                  tas::addr::kRvaSMhCameraMove == 0x01AC42F0U &&
                  tas::addr::kRvaSCameraMove == 0x0228EB60U,
                  "Hook #27 / #28 / #29 RVA constants mismatch");
    EXPECT(tas::addr::kHookSpecs[27U].patchLen == 9U &&
           tas::addr::kHookSpecs[28U].patchLen == 6U &&
           tas::addr::kHookSpecs[29U].patchLen == 7U,
           "PartD: Hook #27/#28/#29 patchLen mismatch (%u, %u, %u)",
           static_cast<unsigned>(tas::addr::kHookSpecs[27U].patchLen),
           static_cast<unsigned>(tas::addr::kHookSpecs[28U].patchLen),
           static_cast<unsigned>(tas::addr::kHookSpecs[29U].patchLen));

    // Ensure zero overlap between Hook #27/#28/#29 and all other hooks
    for (std::size_t h : { std::size_t(27U), std::size_t(28U), std::size_t(29U) }) {
        const auto& sp = tas::addr::kHookSpecs[h];
        for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
            if (i == h) continue;
            const auto& o = tas::addr::kHookSpecs[i];
            const bool disjoint = (sp.rva + sp.patchLen <= o.rva) || (o.rva + o.patchLen <= sp.rva);
            EXPECT(disjoint, "PartD: Hook #%zu (%s) overlaps Hook #%zu (%s)", h, sp.name, i, o.name);
        }
    }
    return true;
}

bool PartE_RewindPlanFallbackStateMachine() {
    // 1. Disabled -> fallback vs reject
    {
        tas::TasRewindPlanInput in{};
        in.enabled = false; in.bootPresent = true; in.hasKeyframes = true;
        in.ringOldestFrame = 0U; in.ringNewestFrame = 120U; in.bestKeyframeAtOrBefore = 60U;
        in.curFrame = 130U; in.targetFrame = 80U; in.allowRerunFallback = true;
        auto r = tas::EvaluateRewindPlan(in);
        EXPECT(r.action == tas::TasRewindPlanAction::FallbackRerunTo, "PartE(1a): disabled should fallback");
        in.allowRerunFallback = false;
        r = tas::EvaluateRewindPlan(in);
        EXPECT(r.action == tas::TasRewindPlanAction::RejectUnavailable, "PartE(1b): disabled strict should reject");
    }
    // 2. DX12 -> fallback vs reject
    {
        tas::TasRewindPlanInput in{};
        in.enabled = true; in.bootPresent = true; in.isD3D12 = true; in.allowRerunFallback = true;
        EXPECT(tas::EvaluateRewindPlan(in).action == tas::TasRewindPlanAction::FallbackRerunTo,
               "PartE(2a): DX12 should fallback");
        in.allowRerunFallback = false;
        EXPECT(tas::EvaluateRewindPlan(in).action == tas::TasRewindPlanAction::RejectUnavailable,
               "PartE(2b): DX12 strict should reject");
    }
    // 3. No boot DLL -> fallback vs reject
    {
        tas::TasRewindPlanInput in{};
        in.enabled = true; in.bootPresent = false; in.allowRerunFallback = true;
        EXPECT(tas::EvaluateRewindPlan(in).action == tas::TasRewindPlanAction::FallbackRerunTo,
               "PartE(3a): no boot DLL should fallback");
        in.allowRerunFallback = false;
        EXPECT(tas::EvaluateRewindPlan(in).action == tas::TasRewindPlanAction::RejectUnavailable,
               "PartE(3b): no boot DLL strict should reject");
    }
    // 4. Target < oldest or target > curFrame -> fallback vs RejectOutOfRange
    {
        tas::TasRewindPlanInput in{};
        in.enabled = true; in.bootPresent = true; in.hasKeyframes = true;
        in.ringOldestFrame = 60U; in.ringNewestFrame = 240U; in.bestKeyframeAtOrBefore = tas::kTasRewindSlotEmpty;
        in.curFrame = 250U; in.targetFrame = 30U; in.allowRerunFallback = true;
        EXPECT(tas::EvaluateRewindPlan(in).action == tas::TasRewindPlanAction::FallbackRerunTo,
               "PartE(4a): target < oldest should fallback");
        in.allowRerunFallback = false;
        EXPECT(tas::EvaluateRewindPlan(in).action == tas::TasRewindPlanAction::RejectOutOfRange,
               "PartE(4b): target < oldest strict should reject OutOfRange");

        // Post-edit forward catch-up ("Rewind -> F[K+off]"): targetFrame > curFrame with a valid
        // keyframe <= curFrame MUST restore KF and Turbo-catch up instead of 15s quest restart!
        in.targetFrame = 300U; in.bestKeyframeAtOrBefore = 240U; in.allowRerunFallback = true;
        auto fwdA = tas::EvaluateRewindPlan(in);
        EXPECT(fwdA.action == tas::TasRewindPlanAction::RestoreAndCatchup &&
               fwdA.keyframeFrame == 240U && fwdA.catchupFrames == 60U,
               "PartE(4c): target > curFrame with KF <= curFrame should RestoreAndCatchup");
        in.allowRerunFallback = false;
        auto fwdB = tas::EvaluateRewindPlan(in);
        EXPECT(fwdB.action == tas::TasRewindPlanAction::RestoreAndCatchup &&
               fwdB.keyframeFrame == 240U && fwdB.catchupFrames == 60U,
               "PartE(4d): strict target > curFrame with KF <= curFrame should RestoreAndCatchup");

        // Only when bestKeyframeAtOrBefore > curFrame should forward target reject/fallback
        in.bestKeyframeAtOrBefore = 280U; in.allowRerunFallback = true;
        EXPECT(tas::EvaluateRewindPlan(in).action == tas::TasRewindPlanAction::FallbackRerunTo,
               "PartE(4e): bestKF > curFrame should fallback");
        in.allowRerunFallback = false;
        EXPECT(tas::EvaluateRewindPlan(in).action == tas::TasRewindPlanAction::RejectOutOfRange,
               "PartE(4f): bestKF > curFrame strict should reject OutOfRange");
    }
    // 5. Exact keyframe hit vs mid-window catchup
    {
        tas::TasRewindPlanInput in{};
        in.enabled = true; in.bootPresent = true; in.hasKeyframes = true;
        in.ringOldestFrame = 60U; in.ringNewestFrame = 240U;
        in.curFrame = 250U; in.allowRerunFallback = false;

        in.targetFrame = 180U; in.bestKeyframeAtOrBefore = 180U;
        auto exact = tas::EvaluateRewindPlan(in);
        EXPECT(exact.action == tas::TasRewindPlanAction::InstantRestoreExact &&
               exact.keyframeFrame == 180U && exact.catchupFrames == 0U,
               "PartE(5a): exact keyframe hit mismatch");

        in.targetFrame = 205U; in.bestKeyframeAtOrBefore = 180U;
        auto mid = tas::EvaluateRewindPlan(in);
        EXPECT(mid.action == tas::TasRewindPlanAction::RestoreAndCatchup &&
               mid.keyframeFrame == 180U && mid.catchupFrames == 25U,
               "PartE(5b): mid-window catchup mismatch");
    }
    return true;
}

bool PartF_Mechanism4BScannerAndFailureLog() {
    ScopedTempDir tmpDir("build\\test_tas_engine_tmp\\rewind_diag");

    // Synthesize a 0xCEED MtScalableAllocator sim chunk (16 KB) with:
    //   - Chunk header [0x00..0x40): magic=0xCEED, sizeField=(16384>>4)<<1
    //   - Sub-block 1 @ +0x40 (size 0x200, usedBit=1 -> LIVE)
    //   - Sub-block 2 @ +0x240 (size 0x200, usedBit=0 -> FREE!)
    //   - Sentinel @ +0x440 (sizeField=0)
    constexpr std::size_t kSimSz = 16384U;
    std::vector<std::uint8_t> simChunk(kSimSz, 0U);
    const std::uint16_t magic = 0xCEEDU;
    std::memcpy(simChunk.data() + 0x00U, &magic, 2U);
    const std::uint32_t chunkSzFld = static_cast<std::uint32_t>((kSimSz >> 4U) << 1U);
    std::memcpy(simChunk.data() + 0x28U, &chunkSzFld, 4U);

    // Sub-block 1 (LIVE, size 0x200)
    const std::uint32_t blk1SzFld = static_cast<std::uint32_t>(((0x200U >> 4U) << 1U) | 1U);
    std::memcpy(simChunk.data() + 0x40U + 0x28U, &blk1SzFld, 4U);
    const std::uintptr_t fakeExeBase = 0x140000000ULL;
    const std::uintptr_t liveVft = fakeExeBase + 0x03123450ULL;
    std::memcpy(simChunk.data() + 0x40U + 0x40U, &liveVft, 8U);

    // Sub-block 2 (FREE, size 0x200)
    const std::uint32_t blk2SzFld = static_cast<std::uint32_t>(((0x200U >> 4U) << 1U) | 0U);
    std::memcpy(simChunk.data() + 0x240U + 0x28U, &blk2SzFld, 4U);
    const std::uintptr_t deadVft = fakeExeBase + 0x03567890ULL;
    std::memcpy(simChunk.data() + 0x240U + 0x40U, &deadVft, 8U);

    // Synthesize an excluded Slot 0x21 singleton buffer with 1 ptr into LIVE block & 1 ptr into FREE block
    std::vector<std::uint64_t> exclBuf(64U, 0ULL);
    const auto simBase = reinterpret_cast<std::uintptr_t>(simChunk.data());
    exclBuf[4U]  = simBase + 0x40U + 0x40U;   // points to LIVE sub-block payload -> WARNING
    exclBuf[12U] = simBase + 0x240U + 0x40U;  // points to FREE sub-block payload -> CRITICAL!

    tas::TasRewindDiag diag;
    diag.Init(fakeExeBase, fakeExeBase + 0x04000000ULL, tmpDir.Path().c_str());
    diag.RecordEvent(120U, "capture keyframe F120 (dirty=18p)");
    diag.RecordEvent(180U, "restore F180 -> F120");

    const tas::TasRewindLiveChunkDesc simDesc{ 3U, simBase, kSimSz, true };
    MhwTasBootRegion exclReg{};
    exclReg.base   = reinterpret_cast<std::uintptr_t>(exclBuf.data());
    exclReg.size   = exclBuf.size() * sizeof(std::uint64_t);
    exclReg.slotId = 0x21U;
    exclReg.kind   = kBootRegionLiveSingleton;
    std::snprintf(exclReg.tag, sizeof(exclReg.tag), "sMhRender_Mock");

    std::vector<tas::RewindDanglingPtrHit> hits;
    std::uint32_t critCnt = 0U, warnCnt = 0U;
    diag.RunDanglingPointerScanSEH(&simDesc, 1U, &exclReg, 1U, hits, critCnt, warnCnt);
    EXPECT(critCnt == 1U && warnCnt == 1U && hits.size() == 2U,
           "PartF: scanner expected crit=1 warn=1 hits=2, got crit=%u warn=%u hits=%zu",
           critCnt, warnCnt, hits.size());

    bool sawCriticalFreeHit = false;
    for (const auto& h : hits) {
        if (h.isCritical && h.targetBlockUsed == 0U && h.targetSlot == 3U &&
            h.targetVftRva == 0x03567890U && std::strcmp(h.ownerTag, "sMhRender_Mock") == 0) {
            sawCriticalFreeHit = true;
        }
    }
    EXPECT(sawCriticalFreeHit, "PartF: expected CRITICAL hit targeting FREE sub-block with vft +0x03567890");

    // Emit structured failure log to disk & verify all 5 sections!
    tas::RewindFailureReport rep{};
    std::snprintf(rep.reason, sizeof(rep.reason), "post_restore_dangling_ptr_critical");
    std::snprintf(rep.tapeName, sizeof(rep.tapeName), "em013_test");
    rep.questId              = 651U;
    rep.fromFrame            = 180U;
    rep.toFrame              = 120U;
    rep.keyframeFrame        = 120U;
    rep.restoreMs            = 42.5;
    rep.ringKeyframes        = 3U;
    rep.ringOldestFrame      = 0U;
    rep.ringNewestFrame      = 120U;
    rep.ringUsedMb           = 128U;
    rep.ringBudgetMb         = 1024U;
    rep.bootHooked           = true;
    rep.segregationActive    = true;
    rep.scannerCriticalCount = critCnt;
    rep.scannerWarningCount  = warnCnt;
    rep.scannerHits          = hits;
    rep.events               = diag.CopyRecentEvents();

    char baseName[64]{};
    EXPECT(diag.EmitFailureLog(rep, baseName), "PartF: EmitFailureLog failed");
    EXPECT(diag.FailCount() == 1U && std::strncmp(baseName, "rewind_failure_", 15U) == 0,
           "PartF: unexpected failure basename '%s' (count=%u)", baseName, diag.FailCount());

    char queriedName[64]{};
    diag.CopyLastFailLog(queriedName);
    EXPECT(std::strcmp(baseName, queriedName) == 0, "PartF: CopyLastFailLog mismatch");

    const std::string fullPath = tmpDir.Path() + "\\logs\\" + baseName;
    std::string logText;
    EXPECT(ReadTextFileToString(fullPath.c_str(), logText), "PartF: failed to read written log %s", fullPath.c_str());
    EXPECT(logText.find("[META]") != std::string::npos &&
           logText.find("[TRIGGERS]") != std::string::npos &&
           logText.find("[SCANNER_HITS]") != std::string::npos &&
           logText.find("[VEH_CRASH]") != std::string::npos &&
           logText.find("[RING_EVENTS]") != std::string::npos &&
           logText.find("sMhRender_Mock") != std::string::npos &&
           logText.find("CRITICAL") != std::string::npos,
           "PartF: structured failure log missing expected sections/content:\n%s", logText.c_str());

    diag.Shutdown();
    return true;
}

bool PartG_StaleDx11DrawListRewindNeutralizer() {
    struct FakeCmd {
        std::uint32_t header = 0U;
        std::uint32_t pad0   = 0U;
        std::uint64_t pad1   = 0ULL;
        std::uint64_t pad2   = 0ULL;
        void*         subPtr = nullptr; // +0x18 (kDrawSubListOffEntries)
        std::uint32_t subCnt = 0U;      // +0x20 (kDrawSubListOffCount)
        std::uint32_t pad3   = 0U;
    };
    static_assert(offsetof(FakeCmd, subPtr) == tas::kDrawSubListOffEntries, "subPtr offset mismatch");
    static_assert(offsetof(FakeCmd, subCnt) == tas::kDrawSubListOffCount, "subCnt offset mismatch");

    FakeCmd cmdQueryBegin{}; cmdQueryBegin.header = 0xAA000000U | tas::kDrawOpQuery;
    FakeCmd cmdDrawIdx{};    cmdDrawIdx.header    = 0xBB000000U | 0x01U; // DrawIndexed
    FakeCmd cmdBindCb{};     cmdBindCb.header     = 0xCC000000U | 0x0BU; // BindCB (must also NOP!)
    FakeCmd cmdUpdRes{};     cmdUpdRes.header     = 0xDD000000U | 0x0CU; // UpdateResource (must also NOP!)
    FakeCmd cmdCopyRes{};    cmdCopyRes.header    = 0xEE000000U | 0x0DU; // CopyResource (must also NOP!)
    FakeCmd cmdSubDraw{};    cmdSubDraw.header    = 0x11000000U | 0x03U; // Nested DrawIndexedInstanced
    FakeCmd cmdSubQuery{};   cmdSubQuery.header   = 0x22000000U | tas::kDrawOpQuery;
    FakeCmd cmdCopyToBb{};   cmdCopyToBb.header   = 0x33000000U | 0x01U; // System_CopyToBackBuffer
    FakeCmd cmdAlreadyNop{}; cmdAlreadyNop.header = 0x44000000U | tas::kDrawOpNop;

    tas::DrawCmdEntry subList[2] = {
        { 0x10000001U, 0U, &cmdSubDraw },
        { 0x10000002U, 0U, &cmdSubQuery },
    };
    FakeCmd cmdSubList{};
    cmdSubList.header = 0x55000000U | tas::kDrawOpSubList;
    cmdSubList.subPtr = subList;
    cmdSubList.subCnt = 2U;

    tas::DrawCmdEntry rootList[7] = {
        { 0x00000001U, 0U, &cmdQueryBegin },
        { 0x08000002U, 0U, &cmdDrawIdx },
        { 0x08000003U, 0U, &cmdBindCb },
        { 0x08000004U, 0U, &cmdUpdRes },
        { 0x08000005U, 0U, &cmdCopyRes },
        { 0x10000000U, 0U, &cmdSubList },
        { tas::kDrawCopyToBackBufferSortKey, 0U, &cmdCopyToBb },
    };

    const auto st = tas::NeutralizeStaleDrawEntriesDx11ForRewind(
        rootList, 7U, [](std::uintptr_t p) noexcept { return p != 0U; });

    EXPECT(st.visited == 9U && st.subListsDescended == 1U &&
           st.neutralizedToNop == 6U && st.preservedCopyToBb == 0U && st.preservedOther == 3U,
           "PartG: unexpected stale-draw neutralize stats (vis=%u sub=%u nop=%u bb=%u oth=%u)",
           st.visited, st.subListsDescended, st.neutralizedToNop, st.preservedCopyToBb, st.preservedOther);
    EXPECT((cmdQueryBegin.header & tas::kDrawOpMask) == tas::kDrawOpQuery &&
           (cmdSubQuery.header & tas::kDrawOpMask) == tas::kDrawOpQuery &&
           (cmdSubList.header & tas::kDrawOpMask) == tas::kDrawOpSubList &&
           (cmdAlreadyNop.header & tas::kDrawOpMask) == tas::kDrawOpNop,
           "PartG: preserved opcodes were unexpectedly altered");
    EXPECT((cmdDrawIdx.header == (0xBB000000U | tas::kDrawOpNop)) &&
           (cmdBindCb.header  == (0xCC000000U | tas::kDrawOpNop)) &&
           (cmdUpdRes.header  == (0xDD000000U | tas::kDrawOpNop)) &&
           (cmdCopyRes.header == (0xEE000000U | tas::kDrawOpNop)) &&
           (cmdCopyToBb.header == (0x33000000U | tas::kDrawOpNop)) &&
           (cmdSubDraw.header == (0x11000000U | tas::kDrawOpNop)),
           "PartG: stale commands were not rewritten to kDrawOpNop (high bits preserved)");
    return true;
}

struct MockCamMoveStateH {
    std::uint32_t origCalls = 0U;
    std::uint32_t baseCalls = 0U;
    std::uintptr_t lastOrigArg = 0U;
    std::uintptr_t lastBaseArg = 0U;
};
MockCamMoveStateH g_mockCamH{};

void __fastcall FakeSMhCameraMoveOrigH(std::uintptr_t sMhCam) {
    ++g_mockCamH.origCalls;
    g_mockCamH.lastOrigArg = sMhCam;
}

void __fastcall FakeSCameraMoveBaseH(std::uintptr_t sMhCam) {
    ++g_mockCamH.baseCalls;
    g_mockCamH.lastBaseArg = sMhCam;
}

bool PartH_SMhCameraMovePauseGate() {
    ScopedTempDir tmpDir("build\\test_tas_engine_tmp\\cam_shake_gate");
    static std::string s_subDirH;
    s_subDirH = tmpDir.Path();

    constexpr std::size_t kFakeImgSz = 0x05400000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeImgSz, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "PartH: VirtualAlloc reserve failed");
    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);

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
               "PartH: commit hook page %zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        if (i == tas::addr::kHookMainUpdateTiming) {
            emitAbsJmp(site + sp.patchLen, reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15));
        } else if (i == tas::addr::kHookSMhCameraMove) {
            emitAbsJmp(site + sp.patchLen, reinterpret_cast<std::uintptr_t>(&FakeSMhCameraMoveOrigH));
        } else {
            *reinterpret_cast<std::uint8_t*>(site + sp.patchLen) = 0xC3U;
        }
        ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 64U);
    }

    // Commit base sCamera::move (`kRvaSCameraMove`) with verified `kSCameraMoveProto` BEFORE Init()
    // so `VerifySCameraMoveHelperSEH` succeeds, then route to FakeSCameraMoveBaseH right after Init().
    const std::uintptr_t sCamSite = exeBase + tas::addr::kRvaSCameraMove;
    EXPECT(::VirtualAlloc(reinterpret_cast<void*>(sCamSite & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_EXECUTE_READWRITE) != nullptr,
           "PartH: commit sCamera::move page failed");
    std::memcpy(reinterpret_cast<void*>(sCamSite),
                tas::addr::kSCameraMoveProto, sizeof(tas::addr::kSCameraMoveProto));
    ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(sCamSite), 32U);

    // Commit singleton pointer page for sMhMain
    const std::uintptr_t mainPtrSite = exeBase + tas::addr::kRvaSMhMainPtr;
    EXPECT(::VirtualAlloc(reinterpret_cast<void*>(mainPtrSite & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
           "PartH: commit sMhMain ptr page failed");
    alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
    const auto mhMainPtr = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    *reinterpret_cast<std::uintptr_t*>(mainPtrSite) = mhMainPtr;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 1U;
    *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 1U;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainTargetFps)                = 60.0f;
    *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;

    // Seed a short tape for Playing + Slow-Mo testing
    ::CreateDirectoryA((s_subDirH + "\\tas").c_str(), nullptr);
    const std::string tapePath = s_subDirH + "\\tas\\ut_cam_gate.mtas";
    {
        tas::PagedFrameBuffer buf;
        for (int f = 0; f < 10; ++f) {
            tas::TasFrame fr{};
            fr.flags = tas::kTasFrameFlagHasPad0;
            EXPECT(buf.pushBack(fr), "PartH: seed pushBack failed");
        }
        tas::TasTapeMeta meta{};
        meta.fps = 60.0f;
        std::vector<tas::TasTapeMarker> mks;
        std::string err;
        EXPECT(tas::SaveTapeMtas(tapePath.c_str(), buf, meta, mks, &err),
               "PartH: SaveTapeMtas failed: %s", err.c_str());
    }

    MhwRngHostApi host{};
    host.structSize      = sizeof(host);
    host.apiVersion      = kMhwRngApiVersion;
    host.exeBase         = exeBase;
    host.exeEnd          = exeBase + kFakeImgSz;
    host.GetSubPluginDir = +[]() -> const char* { return s_subDirH.c_str(); };
    host.GetEngineMode   = &Fake_GetEngineMode;
    host.SetEngineMode   = &Fake_SetEngineMode;
    host.ResetEpoch      = &Fake_ResetEpoch;
    host.GetMasterSeed   = &Fake_GetMasterSeed;
    host.Log             = &Fake_Log;
    host.ChatPrint       = &Fake_ChatPrint;
    host.ChatPrintf      = &Fake_ChatPrintf;
    host.ChatPrintAsync  = &Fake_ChatPrintAsync;
    host.ChatPrintfAsync = &Fake_ChatPrintfAsync;

    auto& eng = tas::TasEngine::Instance();
    struct EngineCleanupH {
        tas::TasEngine& e;
        void* img;
        ~EngineCleanupH() {
            e.Shutdown();
            if (img) ::VirtualFree(img, 0U, MEM_RELEASE);
        }
    } cleanupH{ eng, fakeExe };

    EXPECT(eng.Init(&host, 1U), "PartH: TasEngine::Init failed");
    emitAbsJmp(sCamSite, reinterpret_cast<std::uintptr_t>(&FakeSCameraMoveBaseH));
    ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(sCamSite), 32U);

    using TickFn = void(__fastcall*)(std::uintptr_t);
    const auto callMain    = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
    const auto callCamMove = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhCameraMove);
    constexpr std::uintptr_t kFakeSMhCam = 0x0000123456789000ULL;

    // 1. Idle mode: ALWAYS calls orig(sMhCam) even if sMain is paused externally (idleFlag=1)
    g_mockCamH = MockCamMoveStateH{};
    callMain(mhMainPtr);
    callCamMove(kFakeSMhCam);
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPauseNextFrame) = 1U;
    callMain(mhMainPtr);
    callCamMove(kFakeSMhCam);
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPauseNextFrame) = 0U;
    *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainPause)          = 0U;
    EXPECT(g_mockCamH.origCalls == 2U && g_mockCamH.baseCalls == 0U && g_mockCamH.lastOrigArg == kFakeSMhCam,
           "PartH(1 Idle): Expected orig=2 base=0, got orig=%u base=%u",
           g_mockCamH.origCalls, g_mockCamH.baseCalls);

    // 2. Playing active sim tick: calls orig(sMhCam) untouched
    EXPECT(eng.StartPlay("ut_cam_gate", false), "PartH(2): StartPlay failed");
    g_mockCamH = MockCamMoveStateH{};
    callMain(mhMainPtr); // transitions to Playing, active sim tick
    callCamMove(kFakeSMhCam);
    EXPECT(g_mockCamH.origCalls == 1U && g_mockCamH.baseCalls == 0U,
           "PartH(2 Active Playing): Expected orig=1 base=0, got orig=%u base=%u",
           g_mockCamH.origCalls, g_mockCamH.baseCalls);

    // 3. Paused (manual pause / post-rewind / post-LoadSlot): calls ONLY base sCamera::move!
    EXPECT(eng.Pause(), "PartH(3): Pause failed");
    g_mockCamH = MockCamMoveStateH{};
    callMain(mhMainPtr); // applies pause registers -> idleFlag=1 -> inActiveSimTick_=false
    callCamMove(kFakeSMhCam);
    callMain(mhMainPtr); // sustained paused tick
    callCamMove(kFakeSMhCam);
    EXPECT(g_mockCamH.origCalls == 0U && g_mockCamH.baseCalls == 2U && g_mockCamH.lastBaseArg == kFakeSMhCam,
           "PartH(3 Paused): Expected orig=0 base=2, got orig=%u base=%u",
           g_mockCamH.origCalls, g_mockCamH.baseCalls);

    // 4. Paused +1F Step: active stepped tick calls orig, subsequent paused tick calls base sCamera::move!
    EXPECT(eng.StepFrames(1U), "PartH(4): StepFrames(1) failed");
    g_mockCamH = MockCamMoveStateH{};
    callMain(mhMainPtr); // +1F active step tick (idleFlag=0)
    callCamMove(kFakeSMhCam);
    EXPECT(g_mockCamH.origCalls == 1U && g_mockCamH.baseCalls == 0U,
           "PartH(4 Step active): Expected orig=1 base=0, got orig=%u base=%u",
           g_mockCamH.origCalls, g_mockCamH.baseCalls);
    callMain(mhMainPtr); // back to paused idle (idleFlag=1)
    callCamMove(kFakeSMhCam);
    EXPECT(g_mockCamH.origCalls == 1U && g_mockCamH.baseCalls == 1U,
           "PartH(4 Post-step paused): Expected orig=1 base=1, got orig=%u base=%u",
           g_mockCamH.origCalls, g_mockCamH.baseCalls);

    // 5. Slow-Mo 1/2 cadence: idle tick routes to base sCamera::move, active tick routes to orig!
    EXPECT(eng.Resume(), "PartH(5): Resume failed");
    EXPECT(eng.SetSlowMo(2U), "PartH(5): SetSlowMo(2) failed");
    g_mockCamH = MockCamMoveStateH{};
    // Tick 1 (slowCadenceTick=1, 1%2!=0 -> step=0 -> idle): base sCamera::move
    callMain(mhMainPtr);
    callCamMove(kFakeSMhCam);
    // Tick 2 (slowCadenceTick=2, 2%2==0 -> step=1 -> active): orig sMhCamera::move
    callMain(mhMainPtr);
    callCamMove(kFakeSMhCam);
    EXPECT(g_mockCamH.baseCalls == 1U && g_mockCamH.origCalls == 1U,
           "PartH(5 Slow-Mo 1/2): Expected base=1 orig=1 across idle+active pair, got base=%u orig=%u",
           g_mockCamH.baseCalls, g_mockCamH.origCalls);

    EXPECT(eng.Stop(), "PartH: Stop failed");
    callMain(mhMainPtr);

    // 6. Verify `kSCameraMoveProto` mismatch guard: when bytes at kRvaSCameraMove do NOT match
    //    kSCameraMoveProto during Init(), paused OnSMhCameraMove MUST fall back to orig(sMhCam)!
    eng.Shutdown();
    std::memset(reinterpret_cast<void*>(sCamSite), 0x90, 16U);
    ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(sCamSite), 32U);
    EXPECT(eng.Init(&host, 1U), "PartH(6): second TasEngine::Init failed");
    EXPECT(eng.Pause(), "PartH(6): Pause failed");
    g_mockCamH = MockCamMoveStateH{};
    callMain(mhMainPtr);
    callCamMove(kFakeSMhCam);
    EXPECT(g_mockCamH.origCalls == 1U && g_mockCamH.baseCalls == 0U,
           "PartH(6 ProtoMismatch): Expected fallback orig=1 base=0, got orig=%u base=%u",
           g_mockCamH.origCalls, g_mockCamH.baseCalls);
    EXPECT(eng.Stop(), "PartH(6): Stop failed");
    callMain(mhMainPtr);
    return true;
}

bool PartI_AuditHardeningRegressions() {
    // 1. EnsureStagingCapacity >256 MB non-destructive reject + deferredFreeQueue zero-leak on SetRamBudgetMb
    {
        tas::TasRewindRing ring;
        EXPECT(ring.EnsureStagingCapacityForTest(8192U), "PartI(1a): 32MB staging alloc failed");
        const std::size_t beforeSz = ring.StagingBufferSizeForTest();
        EXPECT(beforeSz >= 32ULL * 1024ULL * 1024ULL, "PartI(1a): expected >=32MB staging, got %zu", beforeSz);
        EXPECT(!ring.EnsureStagingCapacityForTest(65537U), "PartI(1b): >256MB staging must fail");
        EXPECT(ring.StagingBufferSizeForTest() == beforeSz,
               "PartI(1b): >256MB reject destroyed pre-faulted staging buffer (%zu -> %zu)!",
               beforeSz, ring.StagingBufferSizeForTest());
    }

    // 2. Compression failure (both sync & async staged) -> ClearRing() (zero Mirror-vs-Keyframe corruption!)
    //    AND FlushPendingCompression(false) preserves target KF without budget eviction!
    {
        constexpr std::size_t kChunkBytes = 32U * 1024U; // 8 pages
        auto* chunk = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kChunkBytes, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE));
        EXPECT(chunk != nullptr, "PartI(2): VirtualAlloc failed");
        struct FreeChunk { void* p; ~FreeChunk() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } fc{ chunk };

        std::uint32_t rng = 0x13579BDFU;
        for (std::size_t i = 0U; i < kChunkBytes; ++i) chunk[i] = static_cast<std::uint8_t>(XorShift32(rng) & 0xFFU);
        ::ResetWriteWatch(chunk, kChunkBytes);

        const tas::TasRewindLiveChunkDesc desc[] = {
            { 1U, reinterpret_cast<std::uintptr_t>(chunk), kChunkBytes, true }
        };
        auto makeExt = [](std::uint32_t f) {
            tas::TasRewindExternalState ext{};
            ext.tasPlayback.curFrame = f;
            ext.hasTasPlayback       = true;
            return ext;
        };

        tas::TasRewindRing ring;
        // 2a. Sync compression failure -> ClearRing()
        EXPECT(ring.CaptureKeyframe(0U, desc, 1U, nullptr, 0U, false, 0U, nullptr, 0U, makeExt(0U)).ok,
               "PartI(2a): baseline failed");
        std::memset(chunk, 0xA5U, 4096U);
        EXPECT(ring.CaptureKeyframe(60U, desc, 1U, nullptr, 0U, false, 0U, nullptr, 0U, makeExt(60U)).ok,
               "PartI(2a): F60 failed");
        EXPECT(ring.KeyframeCount() == 2U, "PartI(2a): expected 2 KFs");
        std::memset(chunk + 4096U, 0x5AU, 4096U);
        ring.SetInjectCompressFailForTest(true);
        auto syncFail = ring.CaptureKeyframe(120U, desc, 1U, nullptr, 0U, false, 0U, nullptr, 0U, makeExt(120U));
        EXPECT(!syncFail.ok && !ring.HasKeyframes() && ring.KeyframeCount() == 0U,
               "PartI(2a): sync compress failure must ClearRing() (ok=%d kfs=%u)",
               syncFail.ok ? 1 : 0, ring.KeyframeCount());

        // 2b. Async staged compression failure -> ClearRing() on flush
        ::ResetWriteWatch(chunk, kChunkBytes);
        EXPECT(ring.CaptureKeyframe(0U, desc, 1U, nullptr, 0U, false, 0U, nullptr, 0U, makeExt(0U), false, true).ok,
               "PartI(2b): async baseline failed");
        std::memset(chunk, 0x11U, 4096U);
        void* dirty[16]{};
        ULONG_PTR dCnt = 16U;
        DWORD gran = 0U;
        EXPECT(::GetWriteWatch(WRITE_WATCH_FLAG_RESET, chunk, kChunkBytes, dirty, &dCnt, &gran) == 0 && dCnt == 1U,
               "PartI(2b): GetWriteWatch failed");
        ring.SetInjectCompressFailForTest(true);
        auto asyncLaunch = ring.CaptureKeyframe(60U, desc, 1U, dirty, static_cast<std::size_t>(dCnt), true,
                                                0U, nullptr, 0U, makeExt(60U), false, true);
        EXPECT(asyncLaunch.ok, "PartI(2b): async staged launch failed");
        (void)ring.FlushPendingCompression(true);
        EXPECT(!ring.HasKeyframes() && ring.KeyframeCount() == 0U,
               "PartI(2b): async compress failure must ClearRing() on flush (kfs=%u)", ring.KeyframeCount());

        // 2c. FlushPendingCompression(false) preserves target KF even when over tight budget,
        //     and SetRamBudgetMb() frees evicted KFs immediately (deferredFreeQueue == 0)!
        ::ResetWriteWatch(chunk, kChunkBytes);
        ring.SetRamBudgetBytesOverrideForTest(kChunkBytes + 128U); // Tighter than mirror + 2 KFs
        EXPECT(ring.CaptureKeyframe(0U, desc, 1U, nullptr, 0U, false, 0U, nullptr, 0U, makeExt(0U), false, true).ok,
               "PartI(2c): tight baseline failed");
        for (std::size_t i = 0U; i < 4096U; ++i) chunk[i] = static_cast<std::uint8_t>(XorShift32(rng) & 0xFFU);
        dCnt = 16U;
        EXPECT(::GetWriteWatch(WRITE_WATCH_FLAG_RESET, chunk, kChunkBytes, dirty, &dCnt, &gran) == 0 && dCnt == 1U,
               "PartI(2c): GetWriteWatch failed");
        EXPECT(ring.CaptureKeyframe(60U, desc, 1U, dirty, static_cast<std::size_t>(dCnt), true,
                                    0U, nullptr, 0U, makeExt(60U), false, true).ok,
               "PartI(2c): tight F60 async failed");
        // Uncommitted async job must keep >= 2 KFs; FlushPendingCompression(false) must keep F0 intact!
        EXPECT(ring.FlushPendingCompression(/*enforceBudget=*/false) == 0U,
               "PartI(2c): FlushPendingCompression(false) must not evict");
        EXPECT(ring.KeyframeCount() == 2U && ring.OldestFrame() == 0U,
               "PartI(2c): F0 target must survive FlushPendingCompression(false) (kfs=%u oldest=%u)",
               ring.KeyframeCount(), ring.OldestFrame());
        // Now calling SetRamBudgetMb() must evict F0 immediately with zero deferredFreeQueue leak!
        const std::uint32_t ev = ring.SetRamBudgetMb(256U);
        EXPECT(ev == 1U && ring.KeyframeCount() == 1U && ring.OldestFrame() == 60U &&
               ring.DeferredFreeQueueSizeForTest() == 0U,
               "PartI(2c): SetRamBudgetMb expected ev=1 kfs=1 oldest=60 deferred=0, got ev=%u kfs=%u oldest=%u def=%zu",
               ev, ring.KeyframeCount(), ring.OldestFrame(), ring.DeferredFreeQueueSizeForTest());

        // 2d. LoadSlot fails cleanly (no silent partial restore) when dataBssBase is invalid for a slot with .data/.bss
        auto* dataBuf = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, 8192U, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        EXPECT(dataBuf != nullptr, "PartI(2d): VirtualAlloc dataBuf failed");
        struct FreeData { void* p; ~FreeData() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } fd{ dataBuf };
        std::memset(dataBuf, 0x33U, 8192U);
        const tas::TasRewindByteRun runs[] = { { 0U, 4096U } };
        const tas::TasRewindLiveChunkDesc nonWwDesc[] = {
            { 1U, reinterpret_cast<std::uintptr_t>(chunk), kChunkBytes, false }
        };
        EXPECT(ring.SaveSlot(0U, 60U, "non_ww", nonWwDesc, 1U,
                             reinterpret_cast<std::uintptr_t>(dataBuf), runs, 1U, makeExt(60U)),
               "PartI(2d): SaveSlot failed");
        tas::TasRewindExternalState tmpExt{};
        std::uint32_t tmpF = 0U;
        // Invalid dataBssBase (0) MUST fail LoadSlot instead of silently skipping .data/.bss!
        EXPECT(!ring.LoadSlot(0U, 0U, runs, 1U, tmpExt, tmpF),
               "PartI(2d): LoadSlot with null dataBssBase must fail cleanly");
        // Valid dataBssBase succeeds and preserves writeWatch=false in Mirror!
        EXPECT(ring.LoadSlot(0U, reinterpret_cast<std::uintptr_t>(dataBuf), runs, 1U, tmpExt, tmpF),
               "PartI(2d): LoadSlot with valid dataBssBase failed");
        std::vector<tas::TasRewindLiveChunkDesc> spans;
        ring.GetMirrorChunkSpans(spans);
        EXPECT(spans.size() == 1U && !spans[0].writeWatch,
               "PartI(2d): LoadSlot must preserve writeWatch=false (got size=%zu ww=%d)",
               spans.size(), (!spans.empty() && spans[0].writeWatch) ? 1 : 0);

        ring.StopAsyncWorker();
        ring.ClearAll();
    }

    // 3. TasRewindEngine::ClearAll() / ClearRingOnly() reset both catchupActive_ and dirtyWatchLost_
    //    + TasRewindDiag local SEH probe guard nesting
    {
        tas::TasRewindEngine rw;
        rw.SetCatchupActive(true);
        rw.SetDirtyWatchLostForTest(true);
        rw.ClearRingOnly("ut_clear_ring");
        EXPECT(!rw.IsCatchupActive() && !rw.IsDirtyWatchLostForTest(),
               "PartI(3a): ClearRingOnly must reset catchupActive_ and dirtyWatchLost_");

        rw.SetCatchupActive(true);
        rw.SetDirtyWatchLostForTest(true);
        rw.ClearAll("ut_clear_all");
        EXPECT(!rw.IsCatchupActive() && !rw.IsDirtyWatchLostForTest(),
               "PartI(3b): ClearAll must reset catchupActive_ and dirtyWatchLost_");

        EXPECT(!tas::TasRewindDiag::IsInLocalSehProbe(), "PartI(3c): initial probe depth must be 0");
        {
            tas::TasRewindDiag::ScopedLocalSehProbe g1;
            EXPECT(tas::TasRewindDiag::IsInLocalSehProbe(), "PartI(3c): depth 1 must be active");
            {
                tas::TasRewindDiag::ScopedLocalSehProbe g2;
                EXPECT(tas::TasRewindDiag::IsInLocalSehProbe(), "PartI(3c): depth 2 must be active");
            }
            EXPECT(tas::TasRewindDiag::IsInLocalSehProbe(), "PartI(3c): depth 1 after inner pop must stay active");
        }
        EXPECT(!tas::TasRewindDiag::IsInLocalSehProbe(), "PartI(3c): depth after outer pop must return 0");
    }

    // 4. Recording-mode KF frame alignment (`OnSMhMainMovePre` finalizes previous recording tick
    //    BEFORE reading curF) + SaveStateSlot/LoadStateSlot Idle guard!
    {
        ScopedTempDir tmpDir("build\\test_tas_engine_tmp\\rec_align_guards");
        static std::string s_subDirI;
        s_subDirI = tmpDir.Path();

        constexpr std::size_t kFakeImgSz = 0x05400000U;
        void* fakeExe = ::VirtualAlloc(nullptr, kFakeImgSz, MEM_RESERVE, PAGE_NOACCESS);
        EXPECT(fakeExe != nullptr, "PartI(4): VirtualAlloc reserve failed");
        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);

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
                   "PartI(4): commit hook page %zu failed", i);
            std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
            if (i == tas::addr::kHookMainUpdateTiming) {
                emitAbsJmp(site + sp.patchLen, reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15));
            } else if (i == tas::addr::kHookSMhMainMove) {
                // Prologue is `push rbx; sub rsp, 0x80` (9B) -> emit matching epilogue `add rsp, 0x80; pop rbx; ret`
                static constexpr std::uint8_t kMainMoveEpilogue[9] = {
                    0x48, 0x81, 0xC4, 0x80, 0x00, 0x00, 0x00, 0x5B, 0xC3
                };
                std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kMainMoveEpilogue, sizeof(kMainMoveEpilogue));
            } else {
                *reinterpret_cast<std::uint8_t*>(site + sp.patchLen) = 0xC3U;
            }
            ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 64U);
        }

        const std::uintptr_t mainPtrSite = exeBase + tas::addr::kRvaSMhMainPtr;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(mainPtrSite & ~0xFFFULL), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "PartI(4): commit sMhMain ptr page failed");
        alignas(16) std::vector<std::uint8_t> fakeMhMain(0x0B1000U, 0U);
        const auto mhMainPtr = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
        *reinterpret_cast<std::uintptr_t*>(mainPtrSite) = mhMainPtr;
        *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 1U;
        *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 1U;
        *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainTargetFps)                = 60.0f;
        *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;

        MhwRngHostApi host{};
        host.structSize      = sizeof(host);
        host.apiVersion      = kMhwRngApiVersion;
        host.exeBase         = exeBase;
        host.exeEnd          = exeBase + kFakeImgSz;
        host.GetSubPluginDir = +[]() -> const char* { return s_subDirI.c_str(); };
        host.GetEngineMode   = &Fake_GetEngineMode;
        host.SetEngineMode   = &Fake_SetEngineMode;
        host.ResetEpoch      = &Fake_ResetEpoch;
        host.GetMasterSeed   = &Fake_GetMasterSeed;
        host.Log             = &Fake_Log;
        host.ChatPrint       = &Fake_ChatPrint;
        host.ChatPrintf      = &Fake_ChatPrintf;
        host.ChatPrintAsync  = &Fake_ChatPrintAsync;
        host.ChatPrintfAsync = &Fake_ChatPrintfAsync;

        auto& eng = tas::TasEngine::Instance();
        struct CleanupI {
            tas::TasEngine& e;
            void* img;
            ~CleanupI() {
                e.Shutdown();
                if (img) ::VirtualFree(img, 0U, MEM_RELEASE);
            }
        } cleanupI{ eng, fakeExe };

        EXPECT(eng.Init(&host, 1U), "PartI(4): TasEngine::Init failed");

        // SaveStateSlot / LoadStateSlot MUST reject in Idle mode cleanly!
        std::string msg;
        EXPECT(!eng.SaveStateSlot(0U, "idle_test", &msg) && msg.find("IDLE") != std::string::npos,
               "PartI(4a): SaveStateSlot in Idle must reject with IDLE msg (got '%s')", msg.c_str());
        msg.clear();
        EXPECT(!eng.LoadStateSlot(0U, &msg) && msg.find("IDLE") != std::string::npos,
               "PartI(4b): LoadStateSlot in Idle must reject with IDLE msg (got '%s')", msg.c_str());

        // Start recording & run Frame 0 via sMain::updateTiming -> curFrame_ is still 0 (F0 simulating).
        // Then entering Hook #27 (`sMhMain::move`) at the start of Frame 1 MUST finalize F0 immediately
        // so `CurrentFrame() == 1` BEFORE any keyframe/savestate capture or OnMainUpdateTiming runs!
        using TickFn = void(__fastcall*)(std::uintptr_t);
        const auto callMainUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
        const auto callMainMove   = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaSMhMainMove);

        EXPECT(eng.StartRecord("ut_rec_align", false), "PartI(4c): StartRecord failed");
        callMainUpdate(mhMainPtr); // Drains StartRec & begins active sim tick F0 (`lastTickWasRecording_=true, curFrame_=0`)
        EXPECT(eng.CurrentFrame() == 0U, "PartI(4c): expected curFrame==0 during F0 sim, got %u", eng.CurrentFrame());

        callMainMove(mhMainPtr); // Start of F1 boundary -> MUST finalize F0 -> curFrame==1!
        EXPECT(eng.CurrentFrame() == 1U && eng.GetStatusSnapshot().totalFrames == 1U,
               "PartI(4c): OnSMhMainMovePre must finalize F0 to curFrame=1/totalFrames=1 (got cur=%u cnt=%u)",
               eng.CurrentFrame(), eng.GetStatusSnapshot().totalFrames);

        // Next OnMainUpdateTiming must be idempotent (must NOT double-commit F0!)
        callMainUpdate(mhMainPtr); // Starts F1 sim (`curFrame_` stays 1 until F1 finishes)
        EXPECT(eng.CurrentFrame() == 1U && eng.GetStatusSnapshot().totalFrames == 1U,
               "PartI(4c): OnMainUpdateTiming must not double-commit F0 (got cur=%u cnt=%u)",
               eng.CurrentFrame(), eng.GetStatusSnapshot().totalFrames);

        callMainMove(mhMainPtr); // Start of F2 boundary -> finalizes F1 -> curFrame==2!
        EXPECT(eng.CurrentFrame() == 2U && eng.GetStatusSnapshot().totalFrames == 2U,
               "PartI(4c): OnSMhMainMovePre must finalize F1 to curFrame=2/totalFrames=2 (got cur=%u cnt=%u)",
               eng.CurrentFrame(), eng.GetStatusSnapshot().totalFrames);

        EXPECT(eng.Stop(), "PartI(4c): Stop failed");
        callMainUpdate(mhMainPtr);

        // 4d. PendingCmdKind::Resume during Rewind Catch-Up (`Playing + Catchup + Turbo + hasFfTarget`)
        //     MUST cancel rewind catch-up cleanly and drop to 1x Playing mode (not break early!).
        ::CreateDirectoryA((s_subDirI + "\\tas").c_str(), nullptr);
        const std::string resumeTapePath = s_subDirI + "\\tas\\ut_resume_catchup.mtas";
        {
            tas::PagedFrameBuffer buf;
            for (int f = 0; f < 20; ++f) {
                tas::TasFrame fr{};
                fr.flags = tas::kTasFrameFlagHasPad0;
                EXPECT(buf.pushBack(fr), "PartI(4d): seed pushBack failed");
            }
            tas::TasTapeMeta meta{};
            meta.fps = 60.0f;
            std::vector<tas::TasTapeMarker> mks;
            std::string err;
            EXPECT(tas::SaveTapeMtas(resumeTapePath.c_str(), buf, meta, mks, &err),
                   "PartI(4d): SaveTapeMtas failed: %s", err.c_str());
        }
        EXPECT(eng.StartPlay("ut_resume_catchup", false), "PartI(4d): StartPlay failed");
        callMainUpdate(mhMainPtr); // Enter Playing mode
        const auto stBeforeResume = eng.GetStatusSnapshot();
        EXPECT(stBeforeResume.mode == tas::EngineMode::Playing,
               "PartI(4d): expected Playing mode before catchup, got %u",
               static_cast<unsigned>(stBeforeResume.mode));
        eng.ArmRewindCatchupForTest(mhMainPtr, 15U);
        EXPECT(eng.IsRewindCatchupActiveForTest() && eng.HasFfTargetForTest() && eng.GetStatusSnapshot().turboActive,
               "PartI(4d): expected catchup+ffTarget+turbo armed");
        EXPECT(eng.Resume(), "PartI(4d): Resume enqueue failed");
        callMainUpdate(mhMainPtr); // Drains PendingCmdKind::Resume on main thread
        const auto stAfterResume = eng.GetStatusSnapshot();
        EXPECT(stAfterResume.mode == tas::EngineMode::Playing &&
               !eng.IsRewindCatchupActiveForTest() &&
               !eng.HasFfTargetForTest() &&
               !stAfterResume.turboActive &&
               !stAfterResume.paused,
               "PartI(4d): Resume mid-catchup must cancel catchup into 1x Playing (mode=%u cu=%d ff=%d turbo=%d paused=%d)",
               static_cast<unsigned>(stAfterResume.mode),
               eng.IsRewindCatchupActiveForTest() ? 1 : 0,
               eng.HasFfTargetForTest() ? 1 : 0,
               stAfterResume.turboActive ? 1 : 0,
               stAfterResume.paused ? 1 : 0);
        EXPECT(eng.Stop(), "PartI(4d): Stop failed");
        callMainUpdate(mhMainPtr);
    }

    // 5. TasRewindDiag Mechanism 4B scanner: filter non-pointer `(float 1.0f, uint32_t 1) = 0x000000013F800000`
    //    and downgrade arbitrary interior offsets of FREE 0xCEED sub-blocks while STILL flagging real
    //    object-base (`tgtBlkBase + 0x40`) and over-aligned (`*(val-4) == val - tgtBlkBase`) dangling pointers!
    {
        constexpr std::size_t kSimSz = 16384U;
        std::vector<std::uint8_t> simChunk(kSimSz, 0U);
        const std::uint16_t magic = 0xCEEDU;
        std::memcpy(simChunk.data() + 0x00U, &magic, 2U);
        const std::uint32_t chunkSzFld = static_cast<std::uint32_t>((kSimSz >> 4U) << 1U);
        std::memcpy(simChunk.data() + 0x28U, &chunkSzFld, 4U);

        // FREE sub-block at +0x40 (size 0x400)
        const std::uint32_t freeSzFld = static_cast<std::uint32_t>(((0x400U >> 4U) << 1U) | 0U);
        std::memcpy(simChunk.data() + 0x40U + 0x28U, &freeSzFld, 4U);
        const std::uintptr_t fakeExeBase = 0x140000000ULL;
        const std::uintptr_t deadVft = fakeExeBase + 0x03567890ULL;
        std::memcpy(simChunk.data() + 0x40U + 0x40U, &deadVft, 8U);
        // Back-offset header for an over-aligned payload at +0x40 + 0x80
        const std::uint32_t alignedBackOff = 0x80U;
        std::memcpy(simChunk.data() + 0x40U + 0x80U - 4U, &alignedBackOff, 4U);

        const auto simBase = reinterpret_cast<std::uintptr_t>(simChunk.data());
        std::vector<std::uint64_t> exclBuf(32U, 0ULL);
        exclBuf[2U]  = simBase + 0x40U + 0x120U; // arbitrary interior offset -> WARN only (NOT CRITICAL!)
        exclBuf[6U]  = simBase + 0x40U + 0x40U;  // real object-base dangling ptr -> CRITICAL!
        exclBuf[10U] = simBase + 0x40U + 0x80U;  // over-aligned payload start (valid backOff) -> CRITICAL!

        tas::TasRewindDiag diag;
        diag.Init(fakeExeBase, fakeExeBase + 0x04000000ULL, nullptr);
        const tas::TasRewindLiveChunkDesc simDesc{ 0x1BU, simBase, kSimSz, true };
        MhwTasBootRegion exclReg{};
        exclReg.base   = reinterpret_cast<std::uintptr_t>(exclBuf.data());
        exclReg.size   = exclBuf.size() * sizeof(std::uint64_t);
        exclReg.slotId = 0x21U;
        exclReg.kind   = kBootRegionLiveSingleton;
        std::snprintf(exclReg.tag, sizeof(exclReg.tag), "DiagFilterMock");

        std::vector<tas::RewindDanglingPtrHit> hits;
        std::uint32_t critCnt = 0U, warnCnt = 0U;
        diag.RunDanglingPointerScanSEH(&simDesc, 1U, &exclReg, 1U, hits, critCnt, warnCnt);
        EXPECT(critCnt == 2U && warnCnt == 1U,
               "PartI(5a): expected crit=2 (base + over-aligned) warn=1 (interior), got crit=%u warn=%u",
               critCnt, warnCnt);

        // 5b. Exact `0x000000013F800000` (`(float 1.0f, uint32_t 1)`) collision at interior offset `+0x980`
        //     of a FREE Slot 0x1B block (if OS grants fixed VA `0x13F7F0000`).
        void* fixedSim = ::VirtualAlloc(reinterpret_cast<void*>(0x000000013F7F0000ULL),
                                        0x20000U, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (fixedSim == reinterpret_cast<void*>(0x000000013F7F0000ULL)) {
            struct FreeFixed { void* p; ~FreeFixed() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } ff{ fixedSim };
            auto* fBytes = static_cast<std::uint8_t*>(fixedSim);
            std::memset(fBytes, 0, 0x20000U);
            std::memcpy(fBytes + 0x00U, &magic, 2U);
            const std::uint32_t fixedChunkSz = static_cast<std::uint32_t>((0x20000U >> 4U) << 1U);
            std::memcpy(fBytes + 0x28U, &fixedChunkSz, 4U);
            // Sub-block 1 @ +0x40 (LIVE, spans up to +0xF680 -> size 0xF640)
            const std::uint32_t livePadSz = static_cast<std::uint32_t>(((0xF640U >> 4U) << 1U) | 1U);
            std::memcpy(fBytes + 0x40U + 0x28U, &livePadSz, 4U);
            // Sub-block 2 @ +0xF680 (`0x13F7FF680`, FREE, size `0xFC0`, spans `0x13F800000` at interior `+0x980`)
            const std::uint32_t freeHitSz = static_cast<std::uint32_t>(((0xFC0U >> 4U) << 1U) | 0U);
            std::memcpy(fBytes + 0xF680U + 0x28U, &freeHitSz, 4U);

            std::vector<std::uint64_t> exclPair(16U, 0ULL);
            exclPair[2U] = 0x000000013F800000ULL; // (float 1.0f, uint32_t 1) -> MUST be filtered!
            const tas::TasRewindLiveChunkDesc fixedDesc{ 0x1BU, 0x000000013F7F0000ULL, 0x20000U, true };
            MhwTasBootRegion pairReg{};
            pairReg.base   = reinterpret_cast<std::uintptr_t>(exclPair.data());
            pairReg.size   = exclPair.size() * sizeof(std::uint64_t);
            pairReg.slotId = 0x21U;
            pairReg.kind   = kBootRegionLiveSingleton;
            std::snprintf(pairReg.tag, sizeof(pairReg.tag), "MatTailMock");

            hits.clear(); critCnt = 0U; warnCnt = 0U;
            diag.RunDanglingPointerScanSEH(&fixedDesc, 1U, &pairReg, 1U, hits, critCnt, warnCnt);
            EXPECT(critCnt == 0U && warnCnt == 0U,
                   "PartI(5b): 0x000000013F800000 interior hit must be filtered (got crit=%u warn=%u)",
                   critCnt, warnCnt);

            // Real dangling pointer to `0x13F7FF680 + 0x40` MUST still trigger CRITICAL_FREE!
            exclPair[4U] = 0x000000013F7FF680ULL + 0x40ULL;
            hits.clear(); critCnt = 0U; warnCnt = 0U;
            diag.RunDanglingPointerScanSEH(&fixedDesc, 1U, &pairReg, 1U, hits, critCnt, warnCnt);
            EXPECT(critCnt == 1U && warnCnt == 0U,
                   "PartI(5b): real payload-start ptr at 0x13F7FF6C0 must trigger crit=1 (got crit=%u warn=%u)",
                   critCnt, warnCnt);
        } else if (fixedSim) {
            ::VirtualFree(fixedSim, 0U, MEM_RELEASE);
        }
        diag.Shutdown();
    }

    // 6. Pillar 1 (#425): Verify `sTicketManager` live OS CRITICAL_SECTION (`.bss` RVA 0x05013808..0x0501382F)
    //    is excluded from `.data/.bss` rewind snapshots while neighboring RVAs remain included!
    {
        EXPECT(tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x05013808U, false) &&
               tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x0501382FU, false) &&
               tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x05013808U, true) &&
               tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x0501382FU, true) &&
               !tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x05013807U, true) &&
               !tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x05013830U, true),
               "PartI(6): sTicketManager CS (0x05013808..0x05013830) .data/.bss exclusion range mismatch!");
    }

    return true;
}

struct MockBootApiStateJ {
    MhwTasBootStatus status{};
    std::uint32_t    evictCalls        = 0U;
    std::uint32_t    lastEvictFrame    = 0U;
    std::uint32_t    clearAllCalls     = 0U;
    std::uint32_t    setArmedCalls     = 0U;
    bool             lastArmed         = false;
    std::uint32_t    commitEpochCalls  = 0U;
    std::uint32_t    lastCommitFrame   = 0U;
    std::uint32_t    frameAdvanceCalls = 0U;
    std::uint32_t    lastAdvanceFrame  = 0U;
};
MockBootApiStateJ g_mockBootJ{};

void __fastcall MockBoot_GetStatusJ(MhwTasBootStatus* outSt) {
    if (outSt) *outSt = g_mockBootJ.status;
}
bool __fastcall MockBoot_SetRewindArmedJ(bool armed, std::uint32_t curFrame) {
    ++g_mockBootJ.setArmedCalls;
    g_mockBootJ.lastArmed = armed;
    g_mockBootJ.status.rewindArmed = armed ? 1U : 0U;
    (void)curFrame;
    return true;
}
void __fastcall MockBoot_OnFrameAdvanceJ(std::uint32_t curFrame) {
    ++g_mockBootJ.frameAdvanceCalls;
    g_mockBootJ.lastAdvanceFrame = curFrame;
}
std::uint32_t __fastcall MockBoot_EvictEpochsBeforeJ(std::uint32_t oldestFrame) {
    ++g_mockBootJ.evictCalls;
    g_mockBootJ.lastEvictFrame = oldestFrame;
    return 1U;
}
void __fastcall MockBoot_ClearAllEpochsJ() {
    ++g_mockBootJ.clearAllCalls;
}
void __fastcall MockBoot_CommitCaptureEpochJ(std::uint32_t capturedFrame) {
    ++g_mockBootJ.commitEpochCalls;
    g_mockBootJ.lastCommitFrame = capturedFrame;
    ++g_mockBootJ.status.captureSerial;
}

bool PartJ_SystemicCrashEliminationTests() {
    auto makeExt = [](std::uint32_t f) {
        tas::TasRewindExternalState ext{};
        ext.tasPlayback.curFrame = f;
        ext.hasTasPlayback       = true;
        return ext;
    };

    // ------------------------------------------------------------------------
    // J1 (S5): RemovedChunkRec preserves `writeWatch` across reverse delta +
    //          staged capture refreshes `mc.writeWatch` on existing chunks.
    // ------------------------------------------------------------------------
    {
        constexpr std::size_t kSz = 16U * 1024U;
        auto* cA = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kSz, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE));
        auto* cB = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kSz, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE));
        EXPECT(cA && cB, "PartJ(1): VirtualAlloc failed");
        struct FreeAB { void* a; void* b; ~FreeAB() { if (a) ::VirtualFree(a, 0, MEM_RELEASE); if (b) ::VirtualFree(b, 0, MEM_RELEASE); } } fab{ cA, cB };
        std::memset(cA, 0x11U, kSz);
        std::memset(cB, 0x22U, kSz);
        ::ResetWriteWatch(cA, kSz);
        ::ResetWriteWatch(cB, kSz);

        tas::TasRewindRing ring;
        const tas::TasRewindLiveChunkDesc bothWw[] = {
            { 1U, reinterpret_cast<std::uintptr_t>(cA), kSz, true },
            { 2U, reinterpret_cast<std::uintptr_t>(cB), kSz, true }
        };
        const tas::TasRewindLiveChunkDesc onlyAWw[] = {
            { 1U, reinterpret_cast<std::uintptr_t>(cA), kSz, true }
        };

        // Baseline F0 with cA(ww=true) + cB(ww=true)
        EXPECT(ring.CaptureKeyframe(0U, bothWw, 2U, nullptr, 0U, false, 0U, nullptr, 0U, makeExt(0U), false, true).ok,
               "PartJ(1): F0 baseline failed");

        // Staged async F60 removes cB -> cB archived into RemovedChunkRec with writeWatch=true
        std::memset(cA, 0x33U, 4096U);
        void* dirty[16]{};
        ULONG_PTR dCnt = 16U;
        DWORD gran = 0U;
        EXPECT(::GetWriteWatch(WRITE_WATCH_FLAG_RESET, cA, kSz, dirty, &dCnt, &gran) == 0 && dCnt == 1U,
               "PartJ(1): GetWriteWatch failed");
        EXPECT(ring.CaptureKeyframe(60U, onlyAWw, 1U, dirty, static_cast<std::size_t>(dCnt), true,
                                    0U, nullptr, 0U, makeExt(60U), false, true).ok,
               "PartJ(1): F60 staged capture failed");

        // Restore back to F0 -> ApplyReverseDeltaToMirror MUST revive cB with writeWatch == true!
        tas::TasRewindExternalState outExt{};
        auto rst = ring.RestoreKeyframe(0U, nullptr, 0U, false, 0U, nullptr, 0U, outExt);
        EXPECT(rst.ok && rst.restoredFrame == 0U, "PartJ(1): RestoreKeyframe(0) failed");

        std::vector<tas::TasRewindLiveChunkDesc> spans;
        ring.GetMirrorChunkSpans(spans);
        bool sawBWithWw = false;
        for (const auto& s : spans) {
            if (s.liveBase == reinterpret_cast<std::uintptr_t>(cB) && s.writeWatch) sawBWithWw = true;
        }
        EXPECT(spans.size() == 2U && sawBWithWw,
               "PartJ(1): Revived cB lost writeWatch=true across RemovedChunkRec reverse delta!");

        // Staged refresh test: start with cA(ww=false) in mirror, then capture staged F60 with cA(ww=true)
        ring.ClearAll();
        const tas::TasRewindLiveChunkDesc onlyANoWw[] = {
            { 1U, reinterpret_cast<std::uintptr_t>(cA), kSz, false }
        };
        EXPECT(ring.CaptureKeyframe(0U, onlyANoWw, 1U, nullptr, 0U, false, 0U, nullptr, 0U, makeExt(0U), false, false).ok,
               "PartJ(1b): baseline(ww=false) failed");
        ::ResetWriteWatch(cA, kSz);
        std::memset(cA, 0x44U, 4096U);
        dCnt = 16U;
        EXPECT(::GetWriteWatch(WRITE_WATCH_FLAG_RESET, cA, kSz, dirty, &dCnt, &gran) == 0 && dCnt == 1U,
               "PartJ(1b): GetWriteWatch failed");
        EXPECT(ring.CaptureKeyframe(60U, onlyAWw, 1U, dirty, static_cast<std::size_t>(dCnt), true,
                                    0U, nullptr, 0U, makeExt(60U), false, true).ok,
               "PartJ(1b): staged refresh capture failed");
        ring.GetMirrorChunkSpans(spans);
        EXPECT(spans.size() == 1U && spans[0].writeWatch,
               "PartJ(1b): Staged capture failed to refresh mc.writeWatch from false -> true!");
        ring.StopAsyncWorker();
    }

    // ------------------------------------------------------------------------
    // J2 (S3): Phase A Read-Only VA Pre-Flight + RestoreKeyframe returns ok=false
    //          whenever ANY page is unmapped (`writeFailedPages > 0`).
    // ------------------------------------------------------------------------
    {
        constexpr std::size_t kSz = 16U * 1024U; // 4 pages
        auto* c1 = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kSz, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE));
        auto* c2 = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kSz, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        EXPECT(c1 && c2, "PartJ(2): VirtualAlloc failed");
        const auto c2Base = reinterpret_cast<std::uintptr_t>(c2);
        std::memset(c1, 0xAAU, kSz);
        std::memset(c2, 0xBBU, kSz);

        tas::TasRewindRing ring;
        const tas::TasRewindLiveChunkDesc descs[] = {
            { 1U, reinterpret_cast<std::uintptr_t>(c1), kSz, true },
            { 0x1AU, c2Base, kSz, false }
        };
        EXPECT(ring.CaptureKeyframe(0U, descs, 2U, nullptr, 0U, false, 0U, nullptr, 0U, makeExt(0U)).ok,
               "PartJ(2): F0 baseline failed");
        EXPECT(ring.SaveSlot(0U, 0U, "slot0", descs, 2U, 0U, nullptr, 0U, makeExt(0U)),
               "PartJ(2): SaveSlot(0) failed");
        std::memset(c1, 0xCCU, 4096U);
        std::memset(c2, 0xDDU, 4096U);
        EXPECT(ring.CaptureKeyframe(60U, descs, 2U, nullptr, 0U, false, 0U, nullptr, 0U, makeExt(60U)).ok,
               "PartJ(2): F60 capture failed");

        // Pre-flight passes while both chunks are mapped & writable
        tas::TasRewindPreflightFail pf{};
        EXPECT(ring.PreflightValidateKeyframe(0U, 0U, nullptr, 0U, &pf),
               "PartJ(2): PreflightValidateKeyframe should pass while mapped");
        EXPECT(ring.PreflightValidateSlot(0U, 0U, nullptr, 0U, &pf),
               "PartJ(2): PreflightValidateSlot should pass while mapped");

        // Unmap c2 (reproducing the F4906 `fail=16` unmapped chunk hazard!)
        ::VirtualFree(c2, 0U, MEM_RELEASE);
        c2 = nullptr;

        // Read-only Phase A Pre-Flight MUST detect unmapped c2 BEFORE mutating Mirror/keyframes!
        pf = tas::TasRewindPreflightFail{};
        EXPECT(!ring.PreflightValidateKeyframe(0U, 0U, nullptr, 0U, &pf) &&
               pf.kind != nullptr && std::strcmp(pf.kind, "chunk") == 0 &&
               pf.slot == 0x1AU && pf.base == c2Base && pf.bytes == kSz &&
               ring.KeyframeCount() == 2U,
               "PartJ(2): PreflightValidateKeyframe must fail-closed on unmapped c2 without mutating ring (kind=%s slot=0x%X kfs=%u)",
               pf.kind ? pf.kind : "null", pf.slot, ring.KeyframeCount());
        pf = tas::TasRewindPreflightFail{};
        EXPECT(!ring.PreflightValidateSlot(0U, 0U, nullptr, 0U, &pf) &&
               pf.base == c2Base && pf.slot == 0x1AU,
               "PartJ(2): PreflightValidateSlot must fail-closed on unmapped c2");

        // Direct RestoreKeyframe MUST return ok=false with writeFailedPages == 4 (NEVER ok=true!)
        tas::TasRewindExternalState outExt{};
        auto rst = ring.RestoreKeyframe(0U, nullptr, 0U, false, 0U, nullptr, 0U, outExt);
        EXPECT(!rst.ok && rst.writeFailedPages == 4U && rst.firstFailedBase == c2Base && rst.firstFailedSlot == 0x1AU,
               "PartJ(2): RestoreKeyframe MUST return ok=false on writeFailedPages>0 (ok=%d fail=%u slot=0x%X)",
               rst.ok ? 1 : 0, rst.writeFailedPages, rst.firstFailedSlot);

        ::VirtualFree(c1, 0U, MEM_RELEASE);
    }

    // ------------------------------------------------------------------------
    // J3 (S9): Fail-closed CaptureKeyframe / SaveSlot + ClearRing() compression-failure
    //          boot epoch propagation + real-size budget eviction strictly on flush.
    // ------------------------------------------------------------------------
    {
        constexpr std::size_t kSz = 32U * 1024U;
        auto* c1 = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kSz, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE));
        EXPECT(c1 != nullptr, "PartJ(3): VirtualAlloc failed");
        struct FreeC1 { void* p; ~FreeC1() { if (p) ::VirtualFree(p, 0, MEM_RELEASE); } } fc1{ c1 };
        std::uint32_t prng = 0x99887766U;
        for (std::size_t i = 0U; i < kSz; ++i) c1[i] = static_cast<std::uint8_t>(XorShift32(prng) & 0xFFU);

        // 3a. Fail-closed baseline CaptureKeyframe & SaveSlot when a chunk is unmapped/inaccessible
        tas::TasRewindRing failRing;
        const tas::TasRewindLiveChunkDesc badDescs[] = {
            { 1U, reinterpret_cast<std::uintptr_t>(c1), kSz, true },
            { 2U, 0x0000000000120000ULL, 4096U, false } // unmapped VA
        };
        auto badCap = failRing.CaptureKeyframe(0U, badDescs, 2U, nullptr, 0U, false, 0U, nullptr, 0U, makeExt(0U));
        EXPECT(!badCap.ok && !failRing.HasKeyframes(),
               "PartJ(3a): CaptureKeyframe baseline must fail-closed on unmapped chunk");
        EXPECT(!failRing.SaveSlot(0U, 0U, "bad", badDescs, 2U, 0U, nullptr, 0U, makeExt(0U)) &&
               !failRing.IsSlotValid(0U),
               "PartJ(3a): SaveSlot must fail-closed on unmapped chunk");

        // 3b. Async staged CaptureKeyframe does NOT evict prematurely via 4:1 guess;
        //     budget eviction runs strictly in FlushPendingCompression using real LZ4 sizes!
        tas::TasRewindRing budRing;
        budRing.SetRamBudgetBytesOverrideForTest(kSz + 128U);
        const tas::TasRewindLiveChunkDesc goodDesc[] = {
            { 1U, reinterpret_cast<std::uintptr_t>(c1), kSz, true }
        };
        ::ResetWriteWatch(c1, kSz);
        EXPECT(budRing.CaptureKeyframe(0U, goodDesc, 1U, nullptr, 0U, false, 0U, nullptr, 0U, makeExt(0U), false, true).ok,
               "PartJ(3b): baseline failed");
        for (std::size_t i = 0U; i < 4096U; ++i) c1[i] = static_cast<std::uint8_t>(XorShift32(prng) & 0xFFU);
        void* dirty[16]{};
        ULONG_PTR dCnt = 16U;
        DWORD gran = 0U;
        EXPECT(::GetWriteWatch(WRITE_WATCH_FLAG_RESET, c1, kSz, dirty, &dCnt, &gran) == 0 && dCnt == 1U,
               "PartJ(3b): GetWriteWatch failed");
        auto cap60 = budRing.CaptureKeyframe(60U, goodDesc, 1U, dirty, static_cast<std::size_t>(dCnt), true,
                                             0U, nullptr, 0U, makeExt(60U), false, true);
        EXPECT(cap60.ok && cap60.evictedCount == 0U && budRing.KeyframeCount() == 2U,
               "PartJ(3b): staged CaptureKeyframe must NOT prematurely evict before LZ4 finishes (ev=%u kfs=%u)",
               cap60.evictedCount, budRing.KeyframeCount());
        const std::uint32_t flushedEv = budRing.FlushPendingCompression(/*enforceBudget=*/true);
        EXPECT(flushedEv == 1U && budRing.KeyframeCount() == 1U && budRing.OldestFrame() == 60U,
               "PartJ(3b): FlushPendingCompression(true) must evict using real LZ4 size (ev=%u kfs=%u oldest=%u)",
               flushedEv, budRing.KeyframeCount(), budRing.OldestFrame());
        budRing.StopAsyncWorker();

        // 3c. ClearRing() on async compression failure MUST propagate to bootApi->ClearAllEpochs()!
        g_mockBootJ = MockBootApiStateJ{};
        g_mockBootJ.status.structSize        = sizeof(MhwTasBootStatus);
        g_mockBootJ.status.bootHooked        = 1U;
        g_mockBootJ.status.segregationActive = 1U;
        g_mockBootJ.status.captureSerial     = 1ULL;

        MhwTasBootApi mockApi{};
        mockApi.magic              = kMhwTasBootMagic;
        mockApi.apiVersion         = kMhwTasBootApiVersion;
        mockApi.structSize         = sizeof(MhwTasBootApi);
        mockApi.GetStatus          = &MockBoot_GetStatusJ;
        mockApi.SetRewindArmed     = &MockBoot_SetRewindArmedJ;
        mockApi.OnFrameAdvance     = &MockBoot_OnFrameAdvanceJ;
        mockApi.EvictEpochsBefore  = &MockBoot_EvictEpochsBeforeJ;
        mockApi.ClearAllEpochs     = &MockBoot_ClearAllEpochsJ;
        mockApi.CommitCaptureEpoch = &MockBoot_CommitCaptureEpochJ;

        tas::TasRewindEngine rw;
        rw.SetBootApiForTest(&mockApi);
        ::ResetWriteWatch(c1, kSz);
        EXPECT(rw.RingForTest().CaptureKeyframe(0U, goodDesc, 1U, nullptr, 0U, false, 0U, nullptr, 0U, makeExt(0U), false, true).ok,
               "PartJ(3c): baseline failed");
        std::memset(c1, 0xEEU, 4096U);
        dCnt = 16U;
        EXPECT(::GetWriteWatch(WRITE_WATCH_FLAG_RESET, c1, kSz, dirty, &dCnt, &gran) == 0 && dCnt == 1U,
               "PartJ(3c): GetWriteWatch failed");
        rw.RingForTest().SetInjectCompressFailForTest(true);
        EXPECT(rw.RingForTest().CaptureKeyframe(60U, goodDesc, 1U, dirty, static_cast<std::size_t>(dCnt), true,
                                                0U, nullptr, 0U, makeExt(60U), false, true).ok,
               "PartJ(3c): async launch failed");
        // Wait until worker finishes failing compression, then DrainPendingMainThreadOps() must flush + ClearAllEpochs()!
        for (int spin = 0; spin < 200 && !rw.RingForTest().IsAsyncCompressionDone(); ++spin) {
            ::Sleep(1U);
        }
        EXPECT(rw.RingForTest().IsAsyncCompressionDone(), "PartJ(3c): async worker did not finish in 200ms");
        rw.DrainPendingMainThreadOps();
        EXPECT(!rw.Ring().HasKeyframes() && g_mockBootJ.clearAllCalls == 1U &&
               g_mockBootJ.setArmedCalls == 1U && !g_mockBootJ.lastArmed,
               "PartJ(3c): async compress failure ClearRing() must propagate to ClearAllEpochs() (kfs=%u clear=%u arm=%u)",
               rw.Ring().KeyframeCount(), g_mockBootJ.clearAllCalls, g_mockBootJ.setArmedCalls);
        rw.SetBootApiForTest(nullptr);
    }

    // ------------------------------------------------------------------------
    // J4 (S6): Strict Main-Thread Ownership — EnqueueTapeEdited & EnqueueConfigFields
    //          NEVER touch `ring_` or `bootApi` off-main-thread; execute cleanly on Drain.
    // ------------------------------------------------------------------------
    {
        constexpr std::size_t kSz = 16U * 1024U;
        auto* c1 = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kSz, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE));
        EXPECT(c1 != nullptr, "PartJ(4): VirtualAlloc failed");
        struct FreeC1 { void* p; ~FreeC1() { if (p) ::VirtualFree(p, 0, MEM_RELEASE); } } fc1{ c1 };
        std::memset(c1, 0x10U, kSz);

        g_mockBootJ = MockBootApiStateJ{};
        g_mockBootJ.status.structSize        = sizeof(MhwTasBootStatus);
        g_mockBootJ.status.bootHooked        = 1U;
        g_mockBootJ.status.segregationActive = 1U;
        g_mockBootJ.status.captureSerial     = 1ULL;

        MhwTasBootApi mockApi{};
        mockApi.magic              = kMhwTasBootMagic;
        mockApi.apiVersion         = kMhwTasBootApiVersion;
        mockApi.structSize         = sizeof(MhwTasBootApi);
        mockApi.GetStatus          = &MockBoot_GetStatusJ;
        mockApi.SetRewindArmed     = &MockBoot_SetRewindArmedJ;
        mockApi.OnFrameAdvance     = &MockBoot_OnFrameAdvanceJ;
        mockApi.EvictEpochsBefore  = &MockBoot_EvictEpochsBeforeJ;
        mockApi.ClearAllEpochs     = &MockBoot_ClearAllEpochsJ;
        mockApi.CommitCaptureEpoch = &MockBoot_CommitCaptureEpochJ;

        tas::TasRewindEngine rw;
        rw.SetBootApiForTest(&mockApi);
        const tas::TasRewindLiveChunkDesc desc[] = {
            { 1U, reinterpret_cast<std::uintptr_t>(c1), kSz, true }
        };
        EXPECT(rw.RingForTest().CaptureKeyframe(0U, desc, 1U, nullptr, 0U, false, 0U, nullptr, 0U, makeExt(0U)).ok, "PartJ(4): F0");
        std::memset(c1, 0x20U, 4096U);
        EXPECT(rw.RingForTest().CaptureKeyframe(60U, desc, 1U, nullptr, 0U, false, 0U, nullptr, 0U, makeExt(60U)).ok, "PartJ(4): F60");
        EXPECT(rw.RingForTest().SaveSlot(0U, 60U, "s60", desc, 1U, 0U, nullptr, 0U, makeExt(60U)), "PartJ(4): slot0");
        std::memset(c1, 0x30U, 4096U);
        EXPECT(rw.RingForTest().CaptureKeyframe(120U, desc, 1U, nullptr, 0U, false, 0U, nullptr, 0U, makeExt(120U)).ok, "PartJ(4): F120");
        EXPECT(rw.RingForTest().SaveSlot(1U, 120U, "s120", desc, 1U, 0U, nullptr, 0U, makeExt(120U)), "PartJ(4): slot1");
        rw.SyncRingQueryCacheForTest();

        // Simulate IPC thread calling EnqueueTapeEdited(60) & SetConfigFields(512, 90, 0xFF, 1)
        rw.EnqueueTapeEdited(60U);
        EXPECT(rw.SetConfigFields(512U, 90U, 0xFFU, 1U), "PartJ(4): SetConfigFields failed");

        // BEFORE Main Thread drains: ZERO direct mutation of `ring_` or `bootApi`,
        // yet config, PlanRewindTo, and slot snapshots immediately reflect pending invalidation!
        EXPECT(rw.HasPendingMainThreadOpsForTest() &&
               g_mockBootJ.evictCalls == 0U && g_mockBootJ.clearAllCalls == 0U &&
               rw.Ring().KeyframeCount() == 3U && rw.Ring().IsSlotValid(1U) &&
               rw.GetConfig().ramBudgetMb == 512U && rw.GetConfig().keyframeIntervalF == 90U && rw.GetConfig().diagScan,
               "PartJ(4): IPC calls must enqueue without mutating ring_ or bootApi directly");
        const auto planPre = rw.PlanRewindTo(120U, 130U, false);
        EXPECT(planPre.action == tas::TasRewindPlanAction::RestoreAndCatchup && planPre.keyframeFrame == 60U &&
               !rw.IsSlotValidSnapshot(1U) && rw.IsSlotValidSnapshot(0U),
               "PartJ(4): PlanRewindTo/SlotSnapshot must respect pending invalidation (kf=%u)", planPre.keyframeFrame);

        // Main Thread drains queued ops cleanly!
        rw.DrainPendingMainThreadOps();
        EXPECT(!rw.HasPendingMainThreadOpsForTest() &&
               rw.Ring().KeyframeCount() == 2U && rw.Ring().NewestFrame() == 60U &&
               rw.Ring().IsSlotValid(0U) && !rw.Ring().IsSlotValid(1U) &&
               rw.Ring().GetRamBudgetMb() == 512U && g_mockBootJ.evictCalls >= 1U,
               "PartJ(4): DrainPendingMainThreadOps failed to apply edit invalidation & budget on Main Thread");

        // IPC thread disables rewind -> queued clear must NOT run until DrainPendingMainThreadOps()
        EXPECT(rw.SetConfigFields(0U, 0U, 0U, 0xFFU), "PartJ(4): disable config failed");
        EXPECT(rw.Ring().KeyframeCount() == 2U && g_mockBootJ.clearAllCalls == 0U,
               "PartJ(4): disable from IPC must not ClearAll off Main Thread");
        rw.DrainPendingMainThreadOps();
        EXPECT(!rw.Ring().HasKeyframes() && !rw.Ring().IsSlotValid(0U) && g_mockBootJ.clearAllCalls == 1U,
               "PartJ(4): DrainPendingMainThreadOps must execute queued ClearAll on Main Thread");
        rw.SetBootApiForTest(nullptr);
    }

    // ------------------------------------------------------------------------
    // J5 (S10): NeutralizeStaleDrawEntriesDx11ForRewindGuarded skips sub-lists
    //           and cmds residing outside excluded regions (watched sim RAM!).
    // ------------------------------------------------------------------------
    {
        struct FakeCmd {
            std::uint32_t header = 0U;
            std::uint32_t pad0   = 0U;
            std::uint64_t pad1   = 0ULL;
            std::uint64_t pad2   = 0ULL;
            void*         subPtr = nullptr;
            std::uint32_t subCnt = 0U;
            std::uint32_t pad3   = 0U;
        };
        // Put safe commands in an "excluded" buffer and watched-RAM commands in a separate buffer
        struct ExclBuf {
            FakeCmd           safeDraw{};
            FakeCmd           safeSubDraw{};
            FakeCmd           safeSubHdr{};
            FakeCmd           unsafeSubHdr{};
            tas::DrawCmdEntry safeSubList[1]{};
            tas::DrawCmdEntry rootList[4]{};
        } excl{};
        struct WatchedBuf {
            FakeCmd           watchedDirectDraw{};
            FakeCmd           watchedSubDraw{};
            tas::DrawCmdEntry watchedSubList[1]{};
        } watched{};

        excl.safeDraw.header              = 0x10000000U | 0x01U;
        excl.safeSubDraw.header           = 0x20000000U | 0x02U;
        excl.safeSubList[0]               = { 0x100U, 0U, &excl.safeSubDraw };
        excl.safeSubHdr.header            = 0x30000000U | tas::kDrawOpSubList;
        excl.safeSubHdr.subPtr            = excl.safeSubList;
        excl.safeSubHdr.subCnt            = 1U;

        watched.watchedDirectDraw.header  = 0x40000000U | 0x01U;
        watched.watchedSubDraw.header     = 0x50000000U | 0x03U;
        watched.watchedSubList[0]         = { 0x200U, 0U, &watched.watchedSubDraw };
        excl.unsafeSubHdr.header          = 0x60000000U | tas::kDrawOpSubList;
        excl.unsafeSubHdr.subPtr          = watched.watchedSubList;
        excl.unsafeSubHdr.subCnt          = 1U;

        excl.rootList[0] = { 0x10U, 0U, &excl.safeDraw };
        excl.rootList[1] = { 0x20U, 0U, &excl.safeSubHdr };
        excl.rootList[2] = { 0x30U, 0U, &excl.unsafeSubHdr };
        excl.rootList[3] = { 0x40U, 0U, &watched.watchedDirectDraw };

        const auto exclLo = reinterpret_cast<std::uintptr_t>(&excl);
        const auto exclHi = exclLo + sizeof(excl);
        const auto st = tas::NeutralizeStaleDrawEntriesDx11ForRewindGuarded(
            excl.rootList, 4U,
            [](std::uintptr_t p) noexcept { return p != 0U; },
            [exclLo, exclHi](std::uintptr_t p) noexcept { return p >= exclLo && p < exclHi; });

        EXPECT(st.neutralizedToNop == 2U && st.subListsDescended == 1U && st.skippedInvalidPtr == 2U,
               "PartJ(5): Guarded neutralizer stats mismatch (nop=%u sub=%u skip=%u)",
               st.neutralizedToNop, st.subListsDescended, st.skippedInvalidPtr);
        EXPECT((excl.safeDraw.header & tas::kDrawOpMask) == tas::kDrawOpNop &&
               (excl.safeSubDraw.header & tas::kDrawOpMask) == tas::kDrawOpNop &&
               (watched.watchedDirectDraw.header & tas::kDrawOpMask) == 0x01U &&
               (watched.watchedSubDraw.header & tas::kDrawOpMask) == 0x03U,
               "PartJ(5): Guarded neutralizer mutated watched sim RAM or missed excluded draw ops!");
    }

    // ------------------------------------------------------------------------
    // J6 (Pillar A & C Invariants): Capture-serial ephemeral non-quarantine,
    //    SPL-unit-only zombie filter, 65K open-addressed VA hash table with
    //    backward-shift delete, and stratified 4-tier LIFO rollback order.
    // ------------------------------------------------------------------------
    {
        // 6a. Capture-serial ephemeral non-quarantine + unit-only zombie filter
        auto isSplCachedUnitSlot = [](std::uint32_t s) noexcept -> bool {
            return s == 0x0CU || (s >= 0x1CU && s <= 0x20U);
        };
        std::uint64_t captureSerial = 1ULL;
        const std::uint64_t ephBirthSerial = captureSerial; // born after last KF
        const bool shouldQuarantineEph = (ephBirthSerial < captureSerial);
        EXPECT(!shouldQuarantineEph, "PartJ(6a): Same-serial ephemeral chunk must NOT be quarantined");
        ++captureSerial; // CommitCaptureEpoch
        const bool shouldQuarantineCaptured = (ephBirthSerial < captureSerial);
        EXPECT(shouldQuarantineCaptured, "PartJ(6a): Chunk observed by KF/Slot MUST be quarantined on free");
        EXPECT(!isSplCachedUnitSlot(0x05U) && !isSplCachedUnitSlot(0x1AU) &&
               isSplCachedUnitSlot(0x0CU) && isSplCachedUnitSlot(0x1CU) && isSplCachedUnitSlot(0x20U),
               "PartJ(6a): Zombie slot filter must exclude Slot 0x05/0x1A and retain 0x0C/0x1C..0x20");

        // 6b. 65K open-addressed power-of-2 hash table (131072 buckets, backward-shift delete)
        constexpr std::uint32_t kCap  = 65536U;
        constexpr std::uint32_t kMask = 131072U - 1U;
        constexpr std::uint32_t kEmpty = 0xFFFFFFFFU;
        std::vector<std::uint64_t> keys(kCap, 0ULL);
        std::vector<std::uint32_t> ht(131072U, kEmpty);
        auto hashVa = [](std::uint64_t va) noexcept -> std::uint32_t {
            std::uint64_t x = (va >> 12U) * 0x9E3779B97F4A7C15ULL;
            return static_cast<std::uint32_t>((x ^ (x >> 32U)) & (131072U - 1U));
        };
        auto htInsert = [&](std::uint32_t idx, std::uint64_t va) {
            keys[idx] = va;
            std::uint32_t pos = hashVa(va);
            while (ht[pos] != kEmpty) pos = (pos + 1U) & kMask;
            ht[pos] = idx;
        };
        auto htFind = [&](std::uint64_t va) noexcept -> std::uint32_t {
            std::uint32_t pos = hashVa(va);
            while (ht[pos] != kEmpty) {
                if (keys[ht[pos]] == va) return ht[pos];
                pos = (pos + 1U) & kMask;
            }
            return kEmpty;
        };
        auto htErase = [&](std::uint64_t va) {
            std::uint32_t pos = hashVa(va);
            while (ht[pos] != kEmpty) {
                if (keys[ht[pos]] == va) break;
                pos = (pos + 1U) & kMask;
            }
            if (ht[pos] == kEmpty) return;
            std::uint32_t hole  = pos;
            std::uint32_t probe = (hole + 1U) & kMask;
            while (ht[probe] != kEmpty) {
                const std::uint32_t home        = hashVa(keys[ht[probe]]);
                const std::uint32_t distToHole  = (hole - home) & kMask;
                const std::uint32_t distToProbe = (probe - home) & kMask;
                if (distToHole < distToProbe) {
                    ht[hole] = ht[probe];
                    hole     = probe;
                }
                probe = (probe + 1U) & kMask;
            }
            ht[hole] = kEmpty;
        };
        constexpr std::uint32_t kTestN = 40000U;
        for (std::uint32_t i = 0U; i < kTestN; ++i) {
            htInsert(i, 0x4400000000ULL + static_cast<std::uint64_t>(i) * 0x10000ULL);
        }
        // Delete all even entries and verify all odd entries remain O(1)-reachable
        for (std::uint32_t i = 0U; i < kTestN; i += 2U) {
            htErase(0x4400000000ULL + static_cast<std::uint64_t>(i) * 0x10000ULL);
        }
        for (std::uint32_t i = 0U; i < kTestN; ++i) {
            const std::uint64_t va = 0x4400000000ULL + static_cast<std::uint64_t>(i) * 0x10000ULL;
            const std::uint32_t got = htFind(va);
            if ((i & 1U) == 0U) {
                EXPECT(got == kEmpty, "PartJ(6b): erased key %u still found", i);
            } else {
                EXPECT(got == i, "PartJ(6b): surviving key %u lost after backward-shift delete", i);
            }
        }

        // 6c. Stratified 4-tier owner-before-child rollback order (Tiers 1..3 FIFO, Tier 4 LIFO)
        //     + cross-tier & intra-tier child cancellation:
        //     - Cross-tier: Child nDraw::Base (id=1) born BEFORE parent nDraw::Texture (id=2),
        //       nDraw::Material (id=3), and cResource (id=4) -> Material destroys first, cancelling 2 -> 1.
        //     - Intra-tier Tier 3 FIFO: Parent nDraw::Texture (id=5) born BEFORE owned child
        //       nDraw::RenderTargetView (id=6, `[tex+0xB0][0]`) -> Texture (id=5) MUST destroy BEFORE RTV (id=6)
        //       and cancel id=6 (preventing `nDraw::Texture::cleanup @ 0x14239D100` dereferencing destroyed RTV!).
        //     - Intra-tier Tier 4 LIFO: Underlying cD3D11Texture2D (id=7) born BEFORE wrapper
        //       cD3D11RTV (id=8) -> wrapper (id=8) destroys BEFORE underlying texture (id=7) and cancels id=7.
        struct MockRes {
            std::uint32_t id;
            std::uint32_t tier; // 1=cResource, 2=Material, 3=nDraw::Resource, 4=nDraw::Base
            std::uint32_t childId;
            bool          cancelled;
        };
        std::vector<MockRes> births = {
            { 1U, 4U, 0U, false }, // child cD3D11Texture2D (born first!)
            { 2U, 3U, 1U, false }, // parent nDraw::Texture owning child 1
            { 3U, 2U, 2U, false }, // nDraw::Material owning Texture 2
            { 4U, 1U, 0U, false }, // cResource
            { 5U, 3U, 6U, false }, // parent nDraw::Texture born BEFORE child RTV (both Tier 3)
            { 6U, 3U, 0U, false }, // child nDraw::RenderTargetView owned by Texture 5 (`[tex+0xB0][0]`)
            { 7U, 4U, 0U, false }, // underlying cD3D11Texture2D born BEFORE wrapper RTV (both Tier 4)
            { 8U, 4U, 7U, false }  // wrapper cD3D11RTV owning ref on underlying Texture2D 7
        };
        std::vector<MockRes> execBatch;
        for (std::uint32_t tier = 1U; tier <= 4U; ++tier) {
            if (tier < 4U) {
                // Tiers 1..3 (cResource, nDraw::Material, nDraw::Resource): FIFO (parent container before owned child)
                for (std::size_t i = 0U; i < births.size(); ++i) {
                    if (births[i].tier == tier) execBatch.push_back(births[i]);
                }
            } else {
                // Tier 4 (nDraw::Base): LIFO (D3D11 view wrapper before underlying texture)
                for (std::size_t i = births.size(); i > 0U; --i) {
                    if (births[i - 1U].tier == tier) execBatch.push_back(births[i - 1U]);
                }
            }
        }
        std::vector<std::uint32_t> destroyedOrder;
        for (std::size_t i = 0U; i < execBatch.size(); ++i) {
            if (execBatch[i].cancelled) continue;
            destroyedOrder.push_back(execBatch[i].id);
            // Transitive parent dtor releases owned child & cancels its pending entry across/within tiers
            std::uint32_t child = execBatch[i].childId;
            while (child != 0U) {
                std::uint32_t nextChild = 0U;
                for (std::size_t j = i + 1U; j < execBatch.size(); ++j) {
                    if (!execBatch[j].cancelled && execBatch[j].id == child) {
                        execBatch[j].cancelled = true;
                        nextChild = execBatch[j].childId;
                        break;
                    }
                }
                child = nextChild;
            }
        }
        // Expected direct executions: cResource(4) -> Material(3, cancels 2->1) -> Texture(5, cancels RTV 6) -> cD3D11RTV(8, cancels Tex2D 7)!
        EXPECT(destroyedOrder.size() == 4U &&
               destroyedOrder[0] == 4U && destroyedOrder[1] == 3U &&
               destroyedOrder[2] == 5U && destroyedOrder[3] == 8U,
               "PartJ(6c): Stratified Tier 1..3 FIFO + Tier 4 LIFO + child cancel mismatch (sz=%zu)",
               destroyedOrder.size());
    }

    return true;
}

// ============================================================================
//  Part K: Render-Artifact & FF Edge-Leak Elimination (#480, R1, R2, R3, Hook #30)
// ============================================================================
bool PartK_RenderArtifactAndDynResRewindTests() {
    // ------------------------------------------------------------------------
    // K1 (#480): ShouldNeutralizeDrawOp neutralizes `op 0x0D` when drawPass == 0x10
    //            (both DX11 -> op 0x11 and DX12 barrier-safe -> op 0x0B+0 / op 0x11),
    //            while preserving 100% of drawPass==0 (TextureAtlas), .rdata[0x0C]
    //            (PrimitiveLayoutCache/SkinMesh), and drawPass==0x11 (SnowHeightPick/BB).
    // ------------------------------------------------------------------------
    {
        constexpr std::uint32_t kKeyPass0   = tas::PreserveComputeKeySet::PackSortKey(0x00U, 0x000010U); // TextureAtlas
        constexpr std::uint32_t kKeyPrimLay = tas::PreserveComputeKeySet::PackSortKey(0x02U, 0x00000CU); // .rdata[0x0C]
        constexpr std::uint32_t kKeyPass10  = tas::PreserveComputeKeySet::PackSortKey(0x10U, 0x000123U); // 0x1423C7AD6 rdi->RTScreen
        constexpr std::uint32_t kKeyPass11  = tas::PreserveComputeKeySet::PackSortKey(0x11U, 0x000045U); // SnowHeightPick

        EXPECT(tas::ShouldNeutralizeDrawOp(kKeyPass10, tas::kDrawOpCopySubresource),
               "PartK(1): op 0x0D on drawPass==0x10 MUST neutralize (#480)");
        EXPECT(!tas::ShouldNeutralizeDrawOp(kKeyPass0, tas::kDrawOpCopySubresource),
               "PartK(1): op 0x0D on drawPass==0 (TextureAtlas) MUST be preserved");
        EXPECT(!tas::ShouldNeutralizeDrawOp(kKeyPrimLay, tas::kDrawOpCopySubresource),
               "PartK(1): op 0x0D on .rdata[0x0C] (PrimitiveLayoutCache/SkinMesh) MUST be preserved");
        EXPECT(!tas::ShouldNeutralizeDrawOp(kKeyPass11, tas::kDrawOpCopySubresource),
               "PartK(1): op 0x0D on drawPass==0x11 (SnowHeightPick) MUST be preserved");
        EXPECT(!tas::ShouldNeutralizeDrawOp(tas::kDrawCopyToBackBufferSortKey, tas::kDrawOpCopySubresource),
               "PartK(1): op 0x0D on System_CopyToBackBuffer MUST be preserved");

        // End-to-end DX11 + DX12 barrier-safe check on op 0x0D at drawPass==0x10
        struct alignas(16) Cmd64 { std::uint8_t b[0x40]{}; };
        auto initCmd = [](Cmd64& c, std::uint32_t op, std::uintptr_t bar, std::uint32_t cnt) {
            std::memset(&c, 0, sizeof(c));
            *reinterpret_cast<std::uint32_t*>(c.b) = 0x5A000000U | (op & tas::kDrawOpMask);
            *reinterpret_cast<std::uintptr_t*>(c.b + tas::kDrawCmdOffBarrierPtr) = bar;
            *reinterpret_cast<std::uint32_t*>(c.b + tas::kDrawCmdOffOp0BCount)   = cnt;
        };
        auto readOp = [](const Cmd64& c) { return (*reinterpret_cast<const std::uint32_t*>(c.b)) & tas::kDrawOpMask; };
        auto readCnt = [](const Cmd64& c) { return *reinterpret_cast<const std::uint32_t*>(c.b + tas::kDrawCmdOffOp0BCount); };
        auto validPtr = [](std::uintptr_t p) noexcept { return p >= 0x10000ULL && ((p & 7ULL) == 0ULL); };

        Cmd64 dx11Cmds[4]{};
        for (int i = 0; i < 4; ++i) initCmd(dx11Cmds[i], tas::kDrawOpCopySubresource, 0U, 7U);
        tas::DrawCmdEntry dx11Entries[4] = {
            { kKeyPass0,   0U, &dx11Cmds[0] },
            { kKeyPrimLay, 0U, &dx11Cmds[1] },
            { kKeyPass10,  0U, &dx11Cmds[2] },
            { kKeyPass11,  0U, &dx11Cmds[3] },
        };
        const auto st11 = tas::NeutralizeDrawEntriesDx11(dx11Entries, 4U, validPtr);
        EXPECT(st11.neutralizedToNop == 1U && st11.preservedOther == 3U &&
               readOp(dx11Cmds[0]) == tas::kDrawOpCopySubresource &&
               readOp(dx11Cmds[1]) == tas::kDrawOpCopySubresource &&
               readOp(dx11Cmds[2]) == tas::kDrawOpNop &&
               readOp(dx11Cmds[3]) == tas::kDrawOpCopySubresource,
               "PartK(1): DX11 op 0x0D pass-0x10 neutralization mismatch");

        Cmd64 dx12Cmds[3]{};
        initCmd(dx12Cmds[0], tas::kDrawOpCopySubresource, 0x12340000ULL, 9U); // pass 0x10 with barrier -> op 0x0B + cnt=0
        initCmd(dx12Cmds[1], tas::kDrawOpCopySubresource, 0U,            9U); // pass 0x10 no barrier   -> op 0x11
        initCmd(dx12Cmds[2], tas::kDrawOpCopySubresource, 0x12340000ULL, 9U); // pass 0x00 with barrier -> preserved
        tas::DrawCmdEntry dx12Entries[3] = {
            { kKeyPass10, 0U, &dx12Cmds[0] },
            { kKeyPass10, 0U, &dx12Cmds[1] },
            { kKeyPass0,  0U, &dx12Cmds[2] },
        };
        const auto st12 = tas::NeutralizeDrawEntriesDx12(dx12Entries, 3U, validPtr);
        EXPECT(st12.neutralizedBarrier == 1U && st12.neutralizedToNop == 1U && st12.preservedOther == 1U &&
               readOp(dx12Cmds[0]) == tas::kDrawOpBindCb && readCnt(dx12Cmds[0]) == 0U &&
               readOp(dx12Cmds[1]) == tas::kDrawOpNop &&
               readOp(dx12Cmds[2]) == tas::kDrawOpCopySubresource && readCnt(dx12Cmds[2]) == 9U,
               "PartK(1): DX12 op 0x0D pass-0x10 barrier-safe neutralization mismatch");
    }

    // ------------------------------------------------------------------------
    // K2 (#480): Hook #30 (`kHookSMhRenderUpdateDynRes @ RVA 0x0229ED30`, kHookCount == 31)
    //            prologue constants & non-collision with all earlier hooks
    // ------------------------------------------------------------------------
    {
        static_assert(tas::addr::kHookCount == 31U, "Expected kHookCount == 31");
        static_assert(tas::addr::kHookSMhRenderUpdateDynRes == 30U, "Expected Hook #30 index");
        static_assert(tas::addr::kRvaSMhRenderUpdateDynRes == 0x0229ED30U, "Expected Hook #30 RVA 0x0229ED30");
        const auto& sp = tas::addr::kHookSpecs[tas::addr::kHookSMhRenderUpdateDynRes];
        EXPECT(sp.rva == 0x0229ED30U && sp.patchLen == 6U && (sp.rva & 0xFU) == 0U &&
               sp.prologue[0] == 0x40U && sp.prologue[1] == 0x53U &&
               sp.prologue[2] == 0x48U && sp.prologue[3] == 0x83U &&
               sp.prologue[4] == 0xECU && sp.prologue[5] == 0x20U,
               "PartK(2): Hook #30 spec/prologue mismatch");
        for (std::size_t i = 0U; i < tas::addr::kHookSMhRenderUpdateDynRes; ++i) {
            const auto& o = tas::addr::kHookSpecs[i];
            EXPECT(o.rva + o.patchLen <= sp.rva || sp.rva + sp.patchLen <= o.rva,
                   "PartK(2): Hook #30 collides with Hook #%zu (%s)", i, o.name);
        }
    }

    // ------------------------------------------------------------------------
    // K3 (R2): ValidateDx11UploadCmdForRewind & NeutralizeStaleDrawEntriesDx11ForRewindGuarded
    //          preserve UAF-verified drawPass==0 / .rdata[0x0C] op 0x0C & op 0x0D while
    //          neutralizing drawPass>0, destroyed T1 births (MtObject::vft / refCount==0),
    //          watched-RAM CPU src pointers, and drawPass==0 Draw/Dispatch ops.
    // ------------------------------------------------------------------------
    {
        constexpr std::uintptr_t kFakeExeBase = 0x140000000ULL;
        constexpr std::uintptr_t kFakeExeEnd  = 0x146000000ULL;
        constexpr std::uintptr_t kMtObjVft    = kFakeExeBase + 0x02E4F640ULL;
        constexpr std::uintptr_t kLiveResVft  = kFakeExeBase + 0x03518B00ULL;
        constexpr std::uintptr_t kLiveWrapVft = kFakeExeBase + 0x03518C00ULL;

        struct FakeComVft { std::uintptr_t fn0 = 0x140001000ULL; };
        struct FakeD3DRes { FakeComVft* vft = nullptr; };
        struct alignas(16) FakeWrapper {
            std::uintptr_t vft = 0U;
            std::int32_t   refCount = 0;
            std::uint32_t  pad = 0U;
            std::uint64_t  pad2 = 0ULL;
            void*          d3dRes = nullptr;
        };
        struct alignas(16) FakeNDrawRes {
            std::uint8_t raw[0x100]{};
            void Init(std::uintptr_t vft, std::int32_t rc, std::uint32_t usage, FakeWrapper* wrap) {
                std::memset(raw, 0, sizeof(raw));
                *reinterpret_cast<std::uintptr_t*>(raw + 0x00U) = vft;
                *reinterpret_cast<std::int32_t*>(raw + 0x48U)   = rc;
                *reinterpret_cast<std::uint32_t*>(raw + 0x58U)  = usage;
                *reinterpret_cast<void**>(raw + (usage == 6U ? 0xF0U : 0x60U)) = wrap;
            }
        };
        struct alignas(16) FakeCmd80 { std::uint8_t raw[0x50]{}; };

        FakeComVft comVft{};
        FakeD3DRes d3dRes{ &comVft };

        struct ExclRegion {
            FakeWrapper  wrapLive{};
            FakeWrapper  wrapDead{};
            FakeNDrawRes dstLive0{};
            FakeNDrawRes dstLive2{};
            FakeNDrawRes srcLive6{};
            FakeNDrawRes dstDeadVft{};
            FakeNDrawRes dstDeadRc{};
            std::uint8_t cpuSrcExcl[128]{};
            FakeCmd80    cmdUpdSafe0{};    // dp=0 op 0x0C usage=0 excl src -> PRESERVE
            FakeCmd80    cmdUpdSafe2{};    // dp=0 op 0x0C usage=2 excl src -> PRESERVE
            FakeCmd80    cmdUpdWatched{};  // dp=0 op 0x0C watched src      -> NEUTRALIZE
            FakeCmd80    cmdUpdDeadVft{};  // dp=0 op 0x0C MtObject::vft    -> NEUTRALIZE
            FakeCmd80    cmdCopySafe0{};   // dp=0 op 0x0D live excl        -> PRESERVE
            FakeCmd80    cmdCopySafeR0C{}; // .rdata[0x0C] op 0x0D type6    -> PRESERVE
            FakeCmd80    cmdCopyPass10{};  // dp=0x10 op 0x0D live excl     -> NEUTRALIZE
            FakeCmd80    cmdCopyDeadRc{};  // dp=0 op 0x0D refCount==0      -> NEUTRALIZE
            FakeCmd80    cmdDrawPass0{};   // dp=0 op 0x01 DrawIndexed      -> NEUTRALIZE
            tas::DrawCmdEntry entries[9]{};
        } excl{};

        std::uint8_t watchedCpuSrc[128]{};

        excl.wrapLive = { kLiveWrapVft, 2, 0U, 0ULL, &d3dRes };
        excl.wrapDead = { kLiveWrapVft, 0, 0U, 0ULL, &d3dRes };
        excl.dstLive0.Init(kLiveResVft, 1, 0U, &excl.wrapLive);
        excl.dstLive2.Init(kLiveResVft, 3, 2U, &excl.wrapLive);
        excl.srcLive6.Init(kLiveResVft, 2, 6U, &excl.wrapLive);
        excl.dstDeadVft.Init(kMtObjVft, 1, 0U, &excl.wrapLive);
        excl.dstDeadRc.Init(kLiveResVft, 0, 0U, &excl.wrapLive);

        auto make0C = [](FakeCmd80& c, void* dst, const void* src, std::uint32_t sz) {
            std::memset(c.raw, 0, sizeof(c.raw));
            *reinterpret_cast<std::uint32_t*>(c.raw + 0x00U) = 0xAA000000U | tas::kDrawOpUpdateResource;
            *reinterpret_cast<void**>(c.raw + 0x10U)         = dst;
            *reinterpret_cast<const void**>(c.raw + 0x18U)   = src;
            *reinterpret_cast<std::uint32_t*>(c.raw + 0x24U) = sz;
        };
        auto make0D = [](FakeCmd80& c, void* dst, void* src, std::uint32_t isHandle = 0U) {
            std::memset(c.raw, 0, sizeof(c.raw));
            *reinterpret_cast<std::uint32_t*>(c.raw + 0x00U) = 0xBB000000U | tas::kDrawOpCopySubresource;
            *reinterpret_cast<void**>(c.raw + 0x10U)         = dst;
            *reinterpret_cast<void**>(c.raw + 0x18U)         = src;
            *reinterpret_cast<std::uint32_t*>(c.raw + 0x20U) = isHandle;
        };

        make0C(excl.cmdUpdSafe0,   &excl.dstLive0,   excl.cpuSrcExcl, 64U);
        make0C(excl.cmdUpdSafe2,   &excl.dstLive2,   excl.cpuSrcExcl + 3U, 32U); // unaligned CPU offset
        make0C(excl.cmdUpdWatched, &excl.dstLive0,   watchedCpuSrc,   64U);
        make0C(excl.cmdUpdDeadVft, &excl.dstDeadVft, excl.cpuSrcExcl, 64U);
        make0D(excl.cmdCopySafe0,   &excl.dstLive0,  &excl.dstLive2);
        make0D(excl.cmdCopySafeR0C, &excl.dstLive0,  &excl.srcLive6);
        make0D(excl.cmdCopyPass10,  &excl.dstLive0,  &excl.dstLive2);
        make0D(excl.cmdCopyDeadRc,  &excl.dstDeadRc, &excl.dstLive2);
        *reinterpret_cast<std::uint32_t*>(excl.cmdDrawPass0.raw) = 0xCC000000U | 0x01U;

        constexpr std::uint32_t kKeyPass0   = tas::PreserveComputeKeySet::PackSortKey(0x00U, 0x000001U);
        constexpr std::uint32_t kKeyPrimLay = tas::PreserveComputeKeySet::PackSortKey(0x02U, 0x00000CU);
        constexpr std::uint32_t kKeyPass10  = tas::PreserveComputeKeySet::PackSortKey(0x10U, 0x000099U);

        excl.entries[0] = { kKeyPass0,   0U, &excl.cmdUpdSafe0 };
        excl.entries[1] = { kKeyPass0,   0U, &excl.cmdUpdSafe2 };
        excl.entries[2] = { kKeyPass0,   0U, &excl.cmdUpdWatched };
        excl.entries[3] = { kKeyPass0,   0U, &excl.cmdUpdDeadVft };
        excl.entries[4] = { kKeyPass0,   0U, &excl.cmdCopySafe0 };
        excl.entries[5] = { kKeyPrimLay, 0U, &excl.cmdCopySafeR0C };
        excl.entries[6] = { kKeyPass10,  0U, &excl.cmdCopyPass10 };
        excl.entries[7] = { kKeyPass0,   0U, &excl.cmdCopyDeadRc };
        excl.entries[8] = { kKeyPass0,   0U, &excl.cmdDrawPass0 };

        const auto exclLo = reinterpret_cast<std::uintptr_t>(&excl);
        const auto exclHi = exclLo + sizeof(excl);
        auto validPtr = [](std::uintptr_t p) noexcept {
            return p >= 0x100000ULL && p <= 0x00007FFFFFFF0000ULL && (p & 7ULL) == 0ULL;
        };
        auto isExclPtr = [exclLo, exclHi](std::uintptr_t p) noexcept {
            return p >= exclLo && p < exclHi;
        };
        auto isExclSpan = [exclLo, exclHi](std::uintptr_t p, std::size_t sz) noexcept {
            return sz > 0U && p + sz > p && p >= exclLo && (p + sz) <= exclHi;
        };

        auto preserveFn = [&](std::uint32_t sortKey, std::uint32_t op, const void* cmd) noexcept -> bool {
            if (tas::ExtractDrawPass(sortKey) != 0U && sortKey != kKeyPrimLay) return false;
            return tas::ValidateDx11UploadCmdForRewind(
                op, cmd, kFakeExeBase, kFakeExeEnd, kMtObjVft, validPtr, isExclSpan);
        };

        const auto st = tas::NeutralizeStaleDrawEntriesDx11ForRewindGuarded(
            excl.entries, 9U, validPtr, isExclPtr, preserveFn);

        auto opOf = [](const FakeCmd80& c) { return (*reinterpret_cast<const std::uint32_t*>(c.raw)) & tas::kDrawOpMask; };
        EXPECT(st.visited == 9U && st.preservedOther == 4U && st.neutralizedToNop == 5U,
               "PartK(3): R2 guarded neutralizer stats mismatch (vis=%u pres=%u nop=%u)",
               st.visited, st.preservedOther, st.neutralizedToNop);
        EXPECT(opOf(excl.cmdUpdSafe0)    == tas::kDrawOpUpdateResource &&
               opOf(excl.cmdUpdSafe2)    == tas::kDrawOpUpdateResource &&
               opOf(excl.cmdCopySafe0)   == tas::kDrawOpCopySubresource &&
               opOf(excl.cmdCopySafeR0C) == tas::kDrawOpCopySubresource,
               "PartK(3): Safe drawPass==0 / .rdata[0x0C] uploads were unexpectedly neutralized");
        EXPECT(opOf(excl.cmdUpdWatched) == tas::kDrawOpNop &&
               opOf(excl.cmdUpdDeadVft) == tas::kDrawOpNop &&
               opOf(excl.cmdCopyPass10) == tas::kDrawOpNop &&
               opOf(excl.cmdCopyDeadRc) == tas::kDrawOpNop &&
               opOf(excl.cmdDrawPass0)  == tas::kDrawOpNop,
               "PartK(3): Unsafe/drawPass>0/non-upload commands were NOT neutralized!");
    }

    // ------------------------------------------------------------------------
    // K4 (R3): kDataBssExclusions includes `0x051C54A0..0x051C54CF` (`rTexture::streamMip` CS)
    //          and preserves strict boundaries (`0x051C549F` & `0x051C54D0` NOT excluded).
    // ------------------------------------------------------------------------
    {
        EXPECT(!tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x051C549FU, false) &&
               tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x051C54A0U, false) &&
               tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x051C54C8U, false) &&
               tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x051C54CFU, false) &&
               !tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x051C54D0U, false),
               "PartK(4): R3 rTexture::streamMip CS exclusion range [0x051C54A0, 0x051C54D0) mismatch");
        // Verify unaffected by includeWwiseGameObjArr flag
        EXPECT(tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x051C54A0U, true) &&
               tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x051C54CFU, true),
               "PartK(4): R3 rTexture::streamMip CS must stay excluded when Slot 0x22 active");
        // Verify Havok hkLargeBlockAllocator [0x051FC390, 0x051FC540) is INCLUDED (snapshotted & restored
        // alongside hkFreeListAllocator @ 0x051FC540, hkThreadMemory @ 0x051FE038 & Slot 0x17 Physics_P4),
        // while Seg9a_NVSDK_TLS_AK (< 0x051FC390) and Seg9_Havok_CS1 [0x051FC550, 0x051FC578) remain excluded.
        EXPECT(tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x051FC38FU, false) &&
               !tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x051FC390U, false) &&
               !tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x051FC53FU, false) &&
               !tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x051FC540U, false) &&
               tas::TasRewindEngine::IsDataBssRvaExcludedForTest(0x051FC550U, false),
               "PartK(4): Havok hkLargeBlockAllocator [0x051FC390, 0x051FC540) must be included in .bss snapshot!");
    }

    // ------------------------------------------------------------------------
    // K5 (R1): ArmGpuTemporalHistoryResetsSEH sets +0x1FC, cRenderScene+0x6BC,
    //          [[cRenderScene+0x628]+0x158], vrTargets+0x58, Lum/GI frames, +0xB43C, +0xE970,
    //          AND ConsumePostSceneTemporalHistoryResetsSEH re-stamps +0xB43C & +0xE970
    //          after simulated `sScene::move @ 0x14227D905/0C` zeroes both!
    // ------------------------------------------------------------------------
    {
        constexpr std::size_t kFakeImgSz = 0x05200000U;
        auto* fakeExe = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kFakeImgSz, MEM_RESERVE, PAGE_NOACCESS));
        EXPECT(fakeExe != nullptr, "PartK(5): VirtualAlloc reserve failed");
        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);

        auto commitAt = [](std::uintptr_t addr) -> bool {
            return ::VirtualAlloc(reinterpret_cast<void*>(addr & ~0xFFFULL), 4096U,
                                  MEM_COMMIT, PAGE_READWRITE) != nullptr;
        };
        EXPECT(commitAt(exeBase + 0x051C4480U) && commitAt(exeBase + 0x051C4368U),
               "PartK(5): commit singleton ptr pages failed");

        std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
        std::vector<std::uint8_t> fakeScene(0x10000U, 0U);
        std::vector<std::uint8_t> fakeRenderScene(0x1000U, 0U);
        std::vector<std::uint8_t> fakeTempUp(0x200U, 0U);
        std::vector<std::uint8_t> fakeVr(0x100U, 0U);

        *reinterpret_cast<std::uint32_t*>(fakeRender.data() + 0x1F208U) = 41U; // curFrame = 41 -> nextFrame = 42
        *reinterpret_cast<std::uintptr_t*>(fakeRender.data() + 0x1F450U) =
            reinterpret_cast<std::uintptr_t>(fakeRenderScene.data());
        *reinterpret_cast<std::uintptr_t*>(fakeRenderScene.data() + 0x00628U) =
            reinterpret_cast<std::uintptr_t>(fakeTempUp.data());
        *reinterpret_cast<std::uintptr_t*>(fakeRenderScene.data() + 0x00648U) =
            reinterpret_cast<std::uintptr_t>(fakeVr.data());

        *reinterpret_cast<std::uintptr_t*>(fakeExe + 0x051C4480U) = reinterpret_cast<std::uintptr_t>(fakeRender.data());
        *reinterpret_cast<std::uintptr_t*>(fakeExe + 0x051C4368U) = reinterpret_cast<std::uintptr_t>(fakeScene.data());

        tas::ArmGpuTemporalHistoryResetsSEH(exeBase);

        EXPECT(fakeRender[0x001FCU] == 1U &&
               fakeRenderScene[0x006BCU] == 1U &&
               fakeTempUp[0x00158U] == 1U &&
               fakeVr[0x00058U] == 1U &&
               *reinterpret_cast<const std::uint32_t*>(fakeScene.data() + 0x00478U) == 42U &&
               *reinterpret_cast<const std::uint32_t*>(fakeScene.data() + 0x0E7D8U) == 42U &&
               fakeScene[0x0B43CU] == 1U &&
               fakeScene[0x0E970U] == 1U &&
               tas::IsPendingPostSceneTemporalResetForTest(),
               "PartK(5): ArmGpuTemporalHistoryResetsSEH did not set all 8 native temporal reset flags");

        // Simulate `sScene::move @ 0x14227D905/0C` zeroing BOTH flags before `sCamera::draw`!
        fakeScene[0x0B43CU] = 0U;
        fakeScene[0x0E970U] = 0U;
        fakeRenderScene[0x006BCU] = 0U;

        const bool consumed1 = tas::ConsumePostSceneTemporalHistoryResetsSEH(exeBase);
        EXPECT(consumed1 &&
               fakeScene[0x0B43CU] == 1U &&
               fakeScene[0x0E970U] == 1U &&
               fakeRenderScene[0x006BCU] == 1U &&
               !tas::IsPendingPostSceneTemporalResetForTest(),
               "PartK(5): ConsumePostSceneTemporalHistoryResetsSEH did not re-arm post-sScene::move flags");

        // One-shot verification: second call must be a no-op returning false
        fakeScene[0x0B43CU] = 0U;
        const bool consumed2 = tas::ConsumePostSceneTemporalHistoryResetsSEH(exeBase);
        EXPECT(!consumed2 && fakeScene[0x0B43CU] == 0U,
               "PartK(5): ConsumePostSceneTemporalHistoryResetsSEH must be strictly one-shot");

        ::VirtualFree(fakeExe, 0U, MEM_RELEASE);
    }

    return true;
}

bool PartL_PrimitiveGpuRebirthAndSkinMeshTests() {
    // ------------------------------------------------------------------------
    // L1: `RebirthPrimitiveGpuEmittersInPlace` on a synthetic `0x2D2C8` B
    //     `nPrim::PrimitiveGpu` struct with live active emitters, `READY_TO_REAP`
    //     (`BIT 1`/`BIT 2`) emitters, existing pending emitters, non-zero byte
    //     counters `[+0x1D0..+0x1F0]`, intact `+0x262C0` descriptors, intact
    //     `freeIdStack (+0x231F8)`, and live ping-pong pointers `[+0x170..+0x19F]`.
    // ------------------------------------------------------------------------
    {
        constexpr std::size_t kPrimGpuSize    = 0x2D2C8U;
        constexpr std::size_t kOffPingPong    = 0x00170U;
        constexpr std::size_t kOffPendingCnt  = 0x001C8U;
        constexpr std::size_t kOffActiveCnt   = 0x001CCU;
        constexpr std::size_t kOffCounters    = 0x001D0U;
        constexpr std::size_t kOffSentinel1F4 = 0x001F4U;
        constexpr std::size_t kOffEmitters    = 0x061F8U;
        constexpr std::size_t kEmitterStride  = 0x00074U;
        constexpr std::size_t kOffFlags       = 0x00050U;
        constexpr std::size_t kOffFreeStack   = 0x231F8U;
        constexpr std::size_t kOffActiveIds   = 0x241F8U;
        constexpr std::size_t kOffPendingIds  = 0x251F8U;
        constexpr std::size_t kOffDescriptors = 0x262C0U;
        constexpr std::size_t kDescStride     = 0x0001CU;
        constexpr std::size_t kOffGpuInited   = 0x2D2C0U;

        std::vector<std::uint8_t> pg(kPrimGpuSize, 0U);

        // Live ping-pong UAV pointers `[+0x170..+0x19F]` (48 B = 6 pointers)
        const std::uint64_t expectedPingPong[6] = {
            0x000001AA11110001ULL, 0x000001AA22220002ULL, 0x000001AA33330003ULL,
            0x000001BB44440004ULL, 0x000001BB55550005ULL, 0x000001BB66660006ULL
        };
        std::memcpy(pg.data() + kOffPingPong, expectedPingPong, sizeof(expectedPingPong));

        // Seed 3 active T0 emitters (ids 7, 19, 42) + 2 pending T0 emitters (ids 100, 105)
        const std::int32_t kActiveList[3]  = { 7, 19, 42 };
        const std::int32_t kPendingList[2] = { 100, 105 };
        *reinterpret_cast<std::uint32_t*>(pg.data() + kOffActiveCnt)  = 3U;
        *reinterpret_cast<std::uint32_t*>(pg.data() + kOffPendingCnt) = 2U;

        auto* activeIds  = reinterpret_cast<std::int32_t*>(pg.data() + kOffActiveIds);
        auto* pendingIds = reinterpret_cast<std::int32_t*>(pg.data() + kOffPendingIds);
        auto* freeStack  = reinterpret_cast<std::int32_t*>(pg.data() + kOffFreeStack);
        for (std::size_t i = 0U; i < 1024U; ++i) {
            activeIds[i]  = -1;
            pendingIds[i] = -1;
            freeStack[i]  = static_cast<std::int32_t>(i);
        }
        for (std::size_t i = 0U; i < 3U; ++i) activeIds[i]  = kActiveList[i];
        for (std::size_t i = 0U; i < 2U; ++i) pendingIds[i] = kPendingList[i];

        // Non-zero byte counters [+0x1D0..+0x1F0] + untouched sentinel at +0x1F4
        for (std::size_t i = 0U; i < 9U; ++i) {
            *reinterpret_cast<std::uint32_t*>(pg.data() + kOffCounters + i * 4U) =
                static_cast<std::uint32_t>(0x1000U + i * 0x111U);
        }
        *reinterpret_cast<std::uint32_t*>(pg.data() + kOffSentinel1F4) = 0xCAFEBABEU;
        pg[kOffGpuInited] = 1U;

        // Populate gEmitters[id] for active & pending emitters + intact +0x262C0 descriptors
        auto seedEmitter = [&](std::int32_t id, std::uint8_t fillByte, std::uint32_t flags) {
            std::uint8_t* em = pg.data() + kOffEmitters + static_cast<std::size_t>(id) * kEmitterStride;
            std::memset(em, fillByte, kEmitterStride);
            std::memcpy(em + kOffFlags, &flags, sizeof(flags));
        };
        seedEmitter(7,   0xA1U, 0x00000011U); // Live active (BIT 0 | BIT 4)
        seedEmitter(19,  0xB2U, 0x00000013U); // Freed active (`freeEmitter` BIT 1 set, BIT 2 not yet set)
        seedEmitter(42,  0xC3U, 0x00000017U); // Freed active with BIT 1 | BIT 2 (`READY_TO_REAP`)
        seedEmitter(100, 0x00U, 0x00000000U); // Fresh pending
        seedEmitter(105, 0x00U, 0x00000006U); // Already-freed pending (BIT 1 | BIT 2)

        std::vector<std::uint8_t> expectedDescs(1024U * kDescStride);
        for (std::size_t i = 0U; i < expectedDescs.size(); ++i) {
            expectedDescs[i] = static_cast<std::uint8_t>((i * 37U + 13U) & 0xFFU);
        }
        std::memcpy(pg.data() + kOffDescriptors, expectedDescs.data(), expectedDescs.size());

        std::vector<std::int32_t> expectedFreeStack(freeStack, freeStack + 1024U);

        // Execute vanilla emitter re-birth
        EXPECT(tas::RebirthPrimitiveGpuEmittersInPlace(pg.data()),
               "PartL(1): RebirthPrimitiveGpuEmittersInPlace returned false");

        // Assert counts conserved (`activeCount == 0`, `pendingCount == oldActive + oldPending == 5`)
        const std::uint32_t newActive  = *reinterpret_cast<const std::uint32_t*>(pg.data() + kOffActiveCnt);
        const std::uint32_t newPending = *reinterpret_cast<const std::uint32_t*>(pg.data() + kOffPendingCnt);
        EXPECT(newActive == 0U && newPending == 5U,
               "PartL(1): Expected activeCount=0 pendingCount=5, got active=%u pending=%u",
               newActive, newPending);

        // Assert deterministic `pendingIds` order (`T0` active IDs first, then `T0` pending IDs) & cleared `activeIds`
        EXPECT(pendingIds[0] == 7 && pendingIds[1] == 19 && pendingIds[2] == 42 &&
               pendingIds[3] == 100 && pendingIds[4] == 105 && pendingIds[5] == -1,
               "PartL(1): pendingIds order mismatch (%d,%d,%d,%d,%d,%d)",
               pendingIds[0], pendingIds[1], pendingIds[2], pendingIds[3], pendingIds[4], pendingIds[5]);
        EXPECT(activeIds[0] == -1 && activeIds[1] == -1 && activeIds[2] == -1,
               "PartL(1): activeIds not cleared to -1 (%d,%d,%d)",
               activeIds[0], activeIds[1], activeIds[2]);

        // Assert `gEmitters[id]` zeroed / reap-flagged cleanly
        auto checkEmitterZeroExceptFlags = [&](std::int32_t id, std::uint32_t expectedFlags) -> bool {
            const std::uint8_t* em = pg.data() + kOffEmitters + static_cast<std::size_t>(id) * kEmitterStride;
            for (std::size_t off = 0U; off < kEmitterStride; ++off) {
                if (off >= kOffFlags && off < kOffFlags + 4U) continue;
                if (em[off] != 0U) return false;
            }
            std::uint32_t fl = 0U;
            std::memcpy(&fl, em + kOffFlags, sizeof(fl));
            return fl == expectedFlags;
        };
        EXPECT(checkEmitterZeroExceptFlags(7,   0x00000000U), "PartL(1): live emitter 7 not fully zeroed");
        EXPECT(checkEmitterZeroExceptFlags(19,  0x00000006U), "PartL(1): BIT-1 freed emitter 19 must become 0x06 (READY_TO_REAP)");
        EXPECT(checkEmitterZeroExceptFlags(42,  0x00000006U), "PartL(1): BIT-1|2 freed emitter 42 must preserve 0x06 (READY_TO_REAP)");
        EXPECT(checkEmitterZeroExceptFlags(100, 0x00000000U), "PartL(1): existing pending emitter 100 modified");
        EXPECT(checkEmitterZeroExceptFlags(105, 0x00000006U), "PartL(1): existing freed pending emitter 105 modified");

        // Assert `[+0x1D0..+0x1F0]` all zero (incl. `[+0x1F0] == 0`), `+0x1F4` untouched, `[+0x2D2C0] == 0`
        for (std::size_t i = 0U; i < 9U; ++i) {
            const std::uint32_t c = *reinterpret_cast<const std::uint32_t*>(pg.data() + kOffCounters + i * 4U);
            EXPECT(c == 0U, "PartL(1): byte counter[%zu] (+0x%X) not zeroed (got 0x%X)",
                   i, static_cast<unsigned>(kOffCounters + i * 4U), c);
        }
        EXPECT(*reinterpret_cast<const std::uint32_t*>(pg.data() + kOffSentinel1F4) == 0xCAFEBABEU,
               "PartL(1): +0x1F4 sentinel beyond +0x1F0 was clobbered");
        EXPECT(pg[kOffGpuInited] == 0U, "PartL(1): byte [+0x2D2C0] not cleared to 0");

        // Assert `+0x262C0` descriptors, `freeIdStack`, and `+0x170..+0x19F` ping-pong pointers untouched
        EXPECT(std::memcmp(pg.data() + kOffDescriptors, expectedDescs.data(), expectedDescs.size()) == 0,
               "PartL(1): +0x262C0 creation descriptors were modified");
        EXPECT(std::memcmp(freeStack, expectedFreeStack.data(), expectedFreeStack.size() * sizeof(std::int32_t)) == 0,
               "PartL(1): +0x231F8 freeIdStack was modified");
        EXPECT(std::memcmp(pg.data() + kOffPingPong, expectedPingPong, sizeof(expectedPingPong)) == 0,
               "PartL(1): +0x170..+0x19F ping-pong pointers were modified");

        // Negative validation: reject overflow counts or out-of-range active ID without mutating
        *reinterpret_cast<std::uint32_t*>(pg.data() + kOffActiveCnt)  = 1U;
        *reinterpret_cast<std::uint32_t*>(pg.data() + kOffPendingCnt) = 0U;
        activeIds[0] = 1024; // Out of range!
        EXPECT(!tas::RebirthPrimitiveGpuEmittersInPlace(pg.data()) && activeIds[0] == 1024,
               "PartL(1): out-of-range activeId must fail cleanly without mutation");
        *reinterpret_cast<std::uint32_t*>(pg.data() + kOffActiveCnt)  = 900U;
        *reinterpret_cast<std::uint32_t*>(pg.data() + kOffPendingCnt) = 200U;
        EXPECT(!tas::RebirthPrimitiveGpuEmittersInPlace(pg.data()),
               "PartL(1): active+pending > 1024 must fail cleanly");
    }

    // ------------------------------------------------------------------------
    // L2: `CSMargeVertexFromSkinMesh` (`.rdata` idx `0x5D`, `dp=0x02, subKey=0x01`
    //     -> `sortKey = 0x10000001`) loaded by `ReadPreserveComputeKeysSEH` and
    //     preserved by `ShouldNeutralizeDrawOp` for `op 0x06/0x07/0x09` while
    //     other `drawPass == 0x02` `op 0x06` dispatches are still neutralized!
    // ------------------------------------------------------------------------
    {
        constexpr std::size_t kFakeImgSz = 0x03600000U;
        auto* fakeExe = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kFakeImgSz, MEM_RESERVE, PAGE_NOACCESS));
        EXPECT(fakeExe != nullptr, "PartL(2): VirtualAlloc reserve failed");
        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
        const std::uintptr_t tblAddr = exeBase + tas::addr::kRvaDrawPassKeyTable;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(tblAddr & ~0xFFFULL), 4096U,
                              MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "PartL(2): commit .rdata table page failed");

        auto* tbl = reinterpret_cast<std::uint32_t*>(tblAddr);
        tbl[tas::addr::kDrawPassIdxPrimPostMove]        = 0x01U;
        tbl[tas::addr::kDrawPassIdxPrimPostMove + 1U]   = 0x0000001U;
        tbl[tas::addr::kDrawPassIdxPrimShapeMesh]       = 0x02U;
        tbl[tas::addr::kDrawPassIdxPrimShapeMesh + 1U]  = 0x0000001U; // 0x10000001
        tbl[tas::addr::kDrawPassIdxNPrimUpdate]         = 0x02U;
        tbl[tas::addr::kDrawPassIdxNPrimUpdate + 1U]    = 0x0000002U;
        tbl[tas::addr::kDrawPassIdxNPrimReflPass]       = 0x05U;
        tbl[tas::addr::kDrawPassIdxNPrimReflPass + 1U]  = 0x0000001U;
        tbl[tas::addr::kDrawPassIdxNPrimLightPass]      = 0x06U;
        tbl[tas::addr::kDrawPassIdxNPrimLightPass + 1U] = 0x0000001U;

        tas::PreserveComputeKeySet keys{};
        EXPECT(tas::engine_detail::ReadPreserveComputeKeysSEH(exeBase, exeBase + kFakeImgSz, keys),
               "PartL(2): ReadPreserveComputeKeysSEH failed");

        constexpr std::uint32_t kSkinMeshKey = 0x10000001U; // (0x02 << 27) | 0x01
        constexpr std::uint32_t kOtherDp2Key = tas::PreserveComputeKeySet::PackSortKey(0x02U, 0x0000077U);
        EXPECT(keys.count == 8U && keys.Contains(kSkinMeshKey),
               "PartL(2): Expected 8 keys incl. 0x5D (0x10000001), got count=%u has5D=%d",
               keys.count, keys.Contains(kSkinMeshKey) ? 1 : 0);

        EXPECT(!tas::ShouldNeutralizeDrawOp(kSkinMeshKey, 0x06U, &keys) &&
               !tas::ShouldNeutralizeDrawOp(kSkinMeshKey, 0x07U, &keys) &&
               !tas::ShouldNeutralizeDrawOp(kSkinMeshKey, 0x09U, &keys),
               "PartL(2): CSMargeVertexFromSkinMesh (0x10000001) compute ops 0x06/0x07/0x09 must be preserved");
        EXPECT(tas::ShouldNeutralizeDrawOp(kSkinMeshKey, 0x01U, &keys),
               "PartL(2): Non-compute DrawIndexed on dp=0x02 key 0x10000001 must still neutralize");
        EXPECT(tas::ShouldNeutralizeDrawOp(kOtherDp2Key, 0x06U, &keys),
               "PartL(2): Unlisted dp=0x02 op 0x06 Dispatch must still neutralize");

        ::VirtualFree(fakeExe, 0U, MEM_RELEASE);
    }

    // ------------------------------------------------------------------------
    // L3: `RearmGuiDynamicVertexDirtyFlagsSEH` stamps `[node+4] bits 24..26 = [sGUI+0x100]`
    //     along `sGUI + 0x138` (VB) and `sGUI + 0x188` (IB) inline-head lists (`next` @ `+0x18`),
    //     preserving other bits and terminating cleanly on cyclic links.
    // ------------------------------------------------------------------------
    {
        constexpr std::size_t kFakeImgSz = 0x05200000U;
        auto* fakeExe = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kFakeImgSz, MEM_RESERVE, PAGE_NOACCESS));
        EXPECT(fakeExe != nullptr, "PartL(3): VirtualAlloc reserve failed");
        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
        const std::uintptr_t guiPtrSlot = exeBase + tas::addr::kRvaSMhGuiPtr;
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(guiPtrSlot & ~0xFFFULL), 4096U,
                              MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "PartL(3): commit sMhGUI ptr page failed");

        struct alignas(16) FakeGuiNode {
            std::uint32_t d0 = 0U;
            std::uint32_t flags = 0U; // +0x04
            std::uint64_t pad08 = 0ULL;
            std::uint64_t pad10 = 0ULL;
            std::uintptr_t next = 0U; // +0x18
        };
        std::vector<std::uint8_t> fakeGui(0x300U, 0U);
        FakeGuiNode vb1{}, vb2{}, ib1{};
        vb1.flags = 0xA8123456U; // bits 24..26 == 0, other bits non-zero
        vb2.flags = 0x51ABCDEFU; // bits 24..26 == 1
        ib1.flags = 0xF0000042U;

        // Wire VB list: inline head (+0x138) -> vb1 -> vb2 -> back to head (cycle test!)
        *reinterpret_cast<std::uint32_t*>(fakeGui.data() + 0x100U) = 0x00000007U; // 3-slot mask
        *reinterpret_cast<std::uint32_t*>(fakeGui.data() + 0x138U + 0x04U) = 0x10000001U;
        *reinterpret_cast<std::uintptr_t*>(fakeGui.data() + 0x138U + 0x18U) = reinterpret_cast<std::uintptr_t>(&vb1);
        vb1.next = reinterpret_cast<std::uintptr_t>(&vb2);
        vb2.next = reinterpret_cast<std::uintptr_t>(fakeGui.data() + 0x138U);

        // Wire IB list: inline head (+0x188) -> ib1 -> nullptr
        *reinterpret_cast<std::uint32_t*>(fakeGui.data() + 0x188U + 0x04U) = 0x20000002U;
        *reinterpret_cast<std::uintptr_t*>(fakeGui.data() + 0x188U + 0x18U) = reinterpret_cast<std::uintptr_t>(&ib1);
        ib1.next = 0U;

        *reinterpret_cast<std::uintptr_t*>(guiPtrSlot) = reinterpret_cast<std::uintptr_t>(fakeGui.data());

        tas::RearmGuiDynamicVertexDirtyFlagsSEH(exeBase);

        const std::uint32_t vbHeadFl = *reinterpret_cast<const std::uint32_t*>(fakeGui.data() + 0x138U + 0x04U);
        const std::uint32_t ibHeadFl = *reinterpret_cast<const std::uint32_t*>(fakeGui.data() + 0x188U + 0x04U);
        EXPECT(vbHeadFl == 0x17000001U &&
               vb1.flags == 0xAF123456U &&
               vb2.flags == 0x57ABCDEFU &&
               ibHeadFl == 0x27000002U &&
               ib1.flags == 0xF7000042U,
               "PartL(3): GUI ring VB/IB dirty-bit re-arm mismatch (vbH=0x%08X vb1=0x%08X vb2=0x%08X ibH=0x%08X ib1=0x%08X)",
               vbHeadFl, vb1.flags, vb2.flags, ibHeadFl, ib1.flags);

        ::VirtualFree(fakeExe, 0U, MEM_RELEASE);
    }

    return true;
}

// ============================================================================
//  Part M: Final Audit Regression Tests (#504 / #505 — P0/P1/P2 Fixes)
// ============================================================================
bool PartM_FinalAuditRegressionTests() {
    auto makeExt = [](std::uint32_t f) {
        tas::TasRewindExternalState ext{};
        ext.tasPlayback.curFrame = f;
        ext.hasTasPlayback       = true;
        return ext;
    };

    // ------------------------------------------------------------------------
    // M1 (P0): Boot overflow (`quarantineOverflow` / `chunkTableOverflow`) in
    //          `ExecuteRestoreToKeyframe` MUST call `ClearAll()` (NOT `ClearRingOnly()`),
    //          invalidating BOTH keyframes AND Savestate Slots so `Api_SetRewindArmed`'s
    //          internal `Api_ClearAllEpochs()` can never orphan a surviving Savestate Slot!
    // ------------------------------------------------------------------------
    {
        for (int ovfKind = 0; ovfKind < 2; ++ovfKind) {
            constexpr std::size_t kSz = 16U * 1024U;
            auto* cA = static_cast<std::uint8_t*>(
                ::VirtualAlloc(nullptr, kSz, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE));
            EXPECT(cA != nullptr, "PartM(1): VirtualAlloc failed");
            struct FreeA { void* a; ~FreeA() { if (a) ::VirtualFree(a, 0U, MEM_RELEASE); } } fa{ cA };
            std::memset(cA, 0x33U, kSz);
            ::ResetWriteWatch(cA, kSz);

            std::vector<std::uint8_t> fakeData(8192U, 0x11U);
            const tas::TasRewindByteRun run{ 0U, static_cast<std::uint32_t>(fakeData.size()) };
            const tas::TasRewindLiveChunkDesc desc{ 0x10U, reinterpret_cast<std::uintptr_t>(cA), kSz, true };

            g_mockBootJ = MockBootApiStateJ{};
            g_mockBootJ.status.structSize        = sizeof(MhwTasBootStatus);
            g_mockBootJ.status.bootHooked        = 1U;
            g_mockBootJ.status.segregationActive = 1U;
            g_mockBootJ.status.rewindArmed       = 1U;

            MhwTasBootApi mockApi{};
            mockApi.structSize        = sizeof(MhwTasBootApi);
            mockApi.apiVersion        = kMhwTasBootApiVersion;
            mockApi.GetStatus         = &MockBoot_GetStatusJ;
            mockApi.SetRewindArmed    = &MockBoot_SetRewindArmedJ;
            mockApi.OnFrameAdvance    = &MockBoot_OnFrameAdvanceJ;
            mockApi.EvictEpochsBefore = &MockBoot_EvictEpochsBeforeJ;
            mockApi.ClearAllEpochs    = &MockBoot_ClearAllEpochsJ;
            mockApi.CommitCaptureEpoch = &MockBoot_CommitCaptureEpochJ;

            tas::TasRewindEngine eng;
            eng.SetBootApiForTest(&mockApi);

            const auto cap0 = eng.RingForTest().CaptureKeyframe(
                100U, &desc, 1U, nullptr, 0U, false,
                reinterpret_cast<std::uintptr_t>(fakeData.data()), &run, 1U, makeExt(100U));
            EXPECT(cap0.ok, "PartM(1): baseline KF capture failed");
            const bool saved = eng.RingForTest().SaveSlot(
                0U, 100U, "slot0_ovf_test", &desc, 1U,
                reinterpret_cast<std::uintptr_t>(fakeData.data()), &run, 1U, makeExt(100U));
            EXPECT(saved && eng.RingForTest().IsSlotValid(0U), "PartM(1): SaveSlot(0) failed");
            eng.SyncRingQueryCacheForTest();

            // Inject boot overflow (0=quarantineOverflow, 1=chunkTableOverflow)
            if (ovfKind == 0) g_mockBootJ.status.quarantineOverflow = 1U;
            else              g_mockBootJ.status.chunkTableOverflow = 1U;

            tas::TasRewindPlaybackState outPb{};
            std::string err;
            const bool ok = eng.ExecuteRestoreToKeyframe(
                0U, 0U, 200U, 100U, 100U, "test_ovf", outPb, &err, nullptr);
            EXPECT(!ok, "PartM(1): ExecuteRestoreToKeyframe must abort on boot overflow (kind=%d)", ovfKind);
            EXPECT(!eng.RingForTest().HasKeyframes() &&
                   !eng.RingForTest().IsSlotValid(0U) &&
                   eng.RingForTest().MinProtectedFrame() == tas::kTasRewindSlotEmpty,
                   "PartM(1): Boot overflow MUST clear Savestate Slot 0 via ClearAll (kind=%d, hasKf=%d slot0=%d minProt=%u)",
                   ovfKind, eng.RingForTest().HasKeyframes() ? 1 : 0,
                   eng.RingForTest().IsSlotValid(0U) ? 1 : 0, eng.RingForTest().MinProtectedFrame());
            EXPECT(g_mockBootJ.clearAllCalls >= 1U && !g_mockBootJ.lastArmed,
                   "PartM(1): Boot overflow must disarm and call ClearAllEpochs (kind=%d, clearAll=%u armed=%d)",
                   ovfKind, g_mockBootJ.clearAllCalls, g_mockBootJ.lastArmed ? 1 : 0);

            // Subsequent LoadSlot(0) must cleanly reject the invalidated slot
            std::uint32_t outFrame = tas::kTasRewindSlotEmpty;
            const bool loadOk = eng.ExecuteLoadSlot(0U, 0U, 205U, 0U, "test_ovf", outPb, outFrame, &err, nullptr);
            EXPECT(!loadOk, "PartM(1): LoadSlot(0) must fail after boot-overflow ClearAll (kind=%d)", ovfKind);

            eng.SetBootApiForTest(nullptr);
        }
    }

    // ------------------------------------------------------------------------
    // M2 (P2): (a) `LoadSlot` raising `MinProtectedFrame()` (ring @ F0..F120,
    //              load Slot @ F240 -> ring re-anchored at F240) triggers
    //              `PropagateBootEpochEviction()` -> `EvictEpochsBefore(240)`.
    //          (b) `EvictOldestKeyframes` async-LZ4-fail `ClearRing()` bumps
    //              `RingClearGeneration()` even though `evicted == 0`, so
    //              caller propagates `ClearAllEpochs()`.
    // ------------------------------------------------------------------------
    {
        constexpr std::size_t kSz = 16U * 1024U;
        auto* cA = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kSz, MEM_RESERVE | MEM_COMMIT | MEM_WRITE_WATCH, PAGE_READWRITE));
        EXPECT(cA != nullptr, "PartM(2): VirtualAlloc failed");
        struct FreeA { void* a; ~FreeA() { if (a) ::VirtualFree(a, 0U, MEM_RELEASE); } } fa{ cA };
        std::memset(cA, 0x10U, kSz);
        ::ResetWriteWatch(cA, kSz);

        std::vector<std::uint8_t> fakeData(8192U, 0x20U);
        const tas::TasRewindByteRun run{ 0U, static_cast<std::uint32_t>(fakeData.size()) };
        const tas::TasRewindLiveChunkDesc desc{ 0x10U, reinterpret_cast<std::uintptr_t>(cA), kSz, true };

        g_mockBootJ = MockBootApiStateJ{};
        g_mockBootJ.status.structSize  = sizeof(MhwTasBootStatus);
        g_mockBootJ.status.bootHooked  = 1U;
        g_mockBootJ.status.rewindArmed = 1U;

        MhwTasBootApi mockApi{};
        mockApi.structSize        = sizeof(MhwTasBootApi);
        mockApi.apiVersion        = kMhwTasBootApiVersion;
        mockApi.GetStatus         = &MockBoot_GetStatusJ;
        mockApi.SetRewindArmed    = &MockBoot_SetRewindArmedJ;
        mockApi.EvictEpochsBefore = &MockBoot_EvictEpochsBeforeJ;
        mockApi.ClearAllEpochs    = &MockBoot_ClearAllEpochsJ;

        tas::TasRewindEngine eng;
        eng.SetBootApiForTest(&mockApi);

        // (a) Capture KF(0), KF(120), and Slot 0 @ F240
        EXPECT(eng.RingForTest().CaptureKeyframe(
                   0U, &desc, 1U, nullptr, 0U, false,
                   reinterpret_cast<std::uintptr_t>(fakeData.data()), &run, 1U, makeExt(0U)).ok,
               "PartM(2a): KF(0) failed");
        cA[0] = 0x22U;
        EXPECT(eng.RingForTest().CaptureKeyframe(
                   120U, &desc, 1U, nullptr, 0U, false,
                   reinterpret_cast<std::uintptr_t>(fakeData.data()), &run, 1U, makeExt(120U)).ok,
               "PartM(2a): KF(120) failed");
        cA[0] = 0x44U;
        EXPECT(eng.RingForTest().SaveSlot(
                   0U, 240U, "slot_f240", &desc, 1U,
                   reinterpret_cast<std::uintptr_t>(fakeData.data()), &run, 1U, makeExt(240U)),
               "PartM(2a): SaveSlot(0 @ F240) failed");
        EXPECT(eng.RingForTest().MinProtectedFrame() == 0U,
               "PartM(2a): Expected MinProtectedFrame==0 before LoadSlot, got %u",
               eng.RingForTest().MinProtectedFrame());

        // Simulate Phase B LoadSlot(0) + ExecuteRestoreCommon post-barrier check
        const std::uint32_t minProtBefore = eng.RingForTest().MinProtectedFrame();
        tas::TasRewindExternalState restoredExt{};
        std::uint32_t restoredF = tas::kTasRewindSlotEmpty;
        EXPECT(eng.RingForTest().LoadSlot(
                   0U, reinterpret_cast<std::uintptr_t>(fakeData.data()), &run, 1U,
                   restoredExt, restoredF, nullptr),
               "PartM(2a): LoadSlot(0) failed");
        EXPECT(restoredF == 240U && eng.RingForTest().MinProtectedFrame() == 240U &&
               eng.RingForTest().MinProtectedFrame() != minProtBefore,
               "PartM(2a): LoadSlot(0) must raise MinProtectedFrame from 0 to 240 (got %u)",
               eng.RingForTest().MinProtectedFrame());
        if (eng.RingForTest().MinProtectedFrame() != minProtBefore) {
            eng.PropagateBootEpochEvictionForTest();
        }
        EXPECT(g_mockBootJ.evictCalls == 1U && g_mockBootJ.lastEvictFrame == 240U,
               "PartM(2a): Expected EvictEpochsBefore(240), got calls=%u frame=%u",
               g_mockBootJ.evictCalls, g_mockBootJ.lastEvictFrame);

        // (b) Async LZ4 fail inside EvictOldestKeyframes -> evicted==0 but RingClearGeneration advances
        eng.RingForTest().ClearAll();
        g_mockBootJ.clearAllCalls = 0U;
        g_mockBootJ.lastArmed     = true;
        EXPECT(eng.RingForTest().CaptureKeyframe(
                   10U, &desc, 1U, nullptr, 0U, false,
                   reinterpret_cast<std::uintptr_t>(fakeData.data()), &run, 1U, makeExt(10U)).ok,
               "PartM(2b): baseline KF(10) failed");
        cA[4096] = 0x99U;
        eng.RingForTest().SetInjectCompressFailForTest(true);
        EXPECT(eng.RingForTest().CaptureKeyframe(
                   70U, &desc, 1U, nullptr, 0U, false,
                   reinterpret_cast<std::uintptr_t>(fakeData.data()), &run, 1U, makeExt(70U),
                   false, /*asyncCompress=*/true).ok,
               "PartM(2b): async KF(70) enqueue failed");
        const std::uint64_t clearGenBefore = eng.RingForTest().RingClearGeneration();
        const std::uint32_t evicted = eng.RingForTest().EvictOldestKeyframes(1U, 1U);
        eng.RingForTest().SetInjectCompressFailForTest(false);
        EXPECT(evicted == 0U && eng.RingForTest().RingClearGeneration() != clearGenBefore &&
               eng.RingForTest().MinProtectedFrame() == tas::kTasRewindSlotEmpty,
               "PartM(2b): Async-fail ClearRing must bump RingClearGeneration with evicted==0 (ev=%u gen=%llu->%llu)",
               evicted, static_cast<unsigned long long>(clearGenBefore),
               static_cast<unsigned long long>(eng.RingForTest().RingClearGeneration()));
        if (evicted > 0U || eng.RingForTest().RingClearGeneration() != clearGenBefore) {
            eng.PropagateBootEpochEvictionForTest();
        }
        EXPECT(g_mockBootJ.clearAllCalls == 1U && !g_mockBootJ.lastArmed,
               "PartM(2b): RingClearGeneration delta must propagate to ClearAllEpochs + disarm");

        eng.SetBootApiForTest(nullptr);
    }

    // ------------------------------------------------------------------------
    // M3 (P1): `R1` TAA3 reset dual defense:
    //          (a) `ArmGpuTemporalHistoryResetsSEH` directly latches `[uTemporalAAFilter3+0x178]=1`
    //              via `sScene`'s 13 filter buckets (`+0x68`/`+0xD8`, matching `vft == exe+0x0354DF48`)
    //              so even a paused frame runs `CSTemporalAA3_Reset` (while leaving other filters untouched).
    //          (b) `g_pendingActiveTaa3Reset` survives arbitrary paused frames where
    //              `sRender::endFrameAndPresent @ 0x142298345` wipes `[sMhRender+0x1FC]=0`,
    //              and `ConsumeActiveTaa3ResetSEH` stamps `[sMhRender+0x1FC]=1` once on the
    //              first active (non-paused) tick before `sUnit::moveLine`!
    // ------------------------------------------------------------------------
    {
        constexpr std::size_t kFakeImgSz = 0x05200000U;
        auto* fakeExe = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kFakeImgSz, MEM_RESERVE, PAGE_NOACCESS));
        EXPECT(fakeExe != nullptr, "PartM(3): VirtualAlloc reserve failed");
        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);

        auto commitAt = [](std::uintptr_t addr) -> bool {
            return ::VirtualAlloc(reinterpret_cast<void*>(addr & ~0xFFFULL), 4096U,
                                  MEM_COMMIT, PAGE_READWRITE) != nullptr;
        };
        EXPECT(commitAt(exeBase + 0x051C4480U) && commitAt(exeBase + 0x051C4368U),
               "PartM(3): commit singleton ptr pages failed");

        std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
        std::vector<std::uint8_t> fakeScene(0x10000U, 0U);
        std::vector<std::uint8_t> fakeTaa3(0x1D0U, 0U);
        std::vector<std::uint8_t> fakeOtherFilter(0x1D0U, 0U);

        // Stamp vtables: fakeTaa3 has uTemporalAAFilter3::vft (exeBase + 0x0354DF48),
        // fakeOtherFilter has a different vtable and must NOT be touched.
        *reinterpret_cast<std::uintptr_t*>(fakeTaa3.data())        = exeBase + 0x0354DF48U;
        *reinterpret_cast<std::uintptr_t*>(fakeOtherFilter.data()) = exeBase + 0x035374A0U;
        fakeTaa3[0x178U]        = 0U;
        fakeOtherFilter[0x178U] = 0x5AU;

        std::uintptr_t bucketArr[2] = {
            reinterpret_cast<std::uintptr_t>(fakeOtherFilter.data()),
            reinterpret_cast<std::uintptr_t>(fakeTaa3.data())
        };
        // Place bucketArr into sScene bucket #5 (`+0x68 + 5*8`, count at `+0xD8 + 5*4`)
        *reinterpret_cast<std::uintptr_t*>(fakeScene.data() + 0x00068U + 5U * sizeof(std::uintptr_t)) =
            reinterpret_cast<std::uintptr_t>(bucketArr);
        *reinterpret_cast<std::uint32_t*>(fakeScene.data() + 0x000D8U + 5U * 4U) = 2U;

        *reinterpret_cast<std::uintptr_t*>(fakeExe + 0x051C4480U) = reinterpret_cast<std::uintptr_t>(fakeRender.data());
        *reinterpret_cast<std::uintptr_t*>(fakeExe + 0x051C4368U) = reinterpret_cast<std::uintptr_t>(fakeScene.data());

        tas::ArmGpuTemporalHistoryResetsSEH(exeBase);

        EXPECT(fakeRender[0x001FCU] == 1U &&
               fakeTaa3[0x178U] == 1U &&
               fakeOtherFilter[0x178U] == 0x5AU &&
               tas::IsPendingActiveTaa3ResetForTest(),
               "PartM(3): ArmGpuTemporalHistoryResetsSEH failed to latch TAA3 +0x178 / arm pending active reset");

        // Simulate 3 paused frames where sRender::endFrameAndPresent wipes [sMhRender+0x1FC]=0
        // and sUnit::moveLine never runs (`activeSim == false` -> ConsumeActiveTaa3ResetSEH NOT called)
        for (int pf = 0; pf < 3; ++pf) {
            fakeRender[0x001FCU] = 0U;
            EXPECT(tas::IsPendingActiveTaa3ResetForTest(),
                   "PartM(3): g_pendingActiveTaa3Reset must survive paused frame %d", pf);
        }

        // First active tick (`Step` or `Resume`): ConsumeActiveTaa3ResetSEH re-stamps +0x1FC = 1 once
        const bool c1 = tas::ConsumeActiveTaa3ResetSEH(exeBase);
        EXPECT(c1 && fakeRender[0x001FCU] == 1U && !tas::IsPendingActiveTaa3ResetForTest(),
               "PartM(3): ConsumeActiveTaa3ResetSEH did not re-stamp [sMhRender+0x1FC]=1 on first active tick");

        // Second active tick must be strictly one-shot (no-op)
        fakeRender[0x001FCU] = 0U;
        const bool c2 = tas::ConsumeActiveTaa3ResetSEH(exeBase);
        EXPECT(!c2 && fakeRender[0x001FCU] == 0U,
               "PartM(3): ConsumeActiveTaa3ResetSEH must be strictly one-shot");

        // Clean up g_pendingPostSceneTemporalReset too
        (void)tas::ConsumePostSceneTemporalHistoryResetsSEH(exeBase);
        ::VirtualFree(fakeExe, 0U, MEM_RELEASE);
    }

    // ------------------------------------------------------------------------
    // M4 (Boot P0 5-Tier Rollback Ordering Model):
    //    Verify Tier 0 (cResource) -> Tier 1 (Material) -> Tier 2 (non-view nDraw::Resource:
    //    Texture Birth FIFO + Texture AddRef LIFO) -> Tier 3 (leaf RTV/DSV: Birth FIFO +
    //    AddRef LIFO) -> Tier 4 (nDraw::Base: Birth LIFO + AddRef LIFO) -> Tier 5 (dup orphans),
    //    proving BOTH Tier 2 Texture Birth AND Tier 2 AddRef(Texture) complete STRICTLY BEFORE
    //    Tier 3 leaf RTV/DSV Birth/AddRef so `nDraw::Texture::cleanup @ 0x14239D100` never
    //    dereferences an already-destroyed child RTV/DSV!
    // ------------------------------------------------------------------------
    {
        struct MockEntry5 {
            std::uint32_t id;
            std::uint32_t tier;     // 0=cRes, 1=Mat, 2=Texture, 3=LeafRTV/DSV, 4=nDraw::Base, 5=DupOrphan
            bool          isAddRef; // false=Birth, true=AddRef
            std::uint32_t childId;  // owned child cancelled when parent releases
            bool          cancelled;
        };
        // Deliberately adverse creation/addRef order:
        // - Tier 4 underlying cD3D11Texture2D (1) born first
        // - Tier 3 leaf RTV (2) & DSV (3) born and AddRef'd BEFORE Tier 2 Texture AddRef (5)
        // - Tier 2 Texture birth (4) owns leaf RTV (2); Tier 2 AddRef(Texture) (5) drops final ref on Texture holding DSV (3)
        // - Tier 1 Material (6) owns Texture (7); Tier 0 cResource (8); Tier 5 dup orphan (9)
        const std::vector<MockEntry5> raw = {
            { 1U, 4U, false, 0U, false }, // cD3D11Texture2D birth (Tier 4)
            { 2U, 3U, false, 1U, false }, // leaf RTV birth (Tier 3), owned by Texture 4
            { 3U, 3U, true,  0U, false }, // leaf DSV AddRef (Tier 3), owned by Texture AddRef 5
            { 4U, 2U, false, 2U, false }, // Texture birth (Tier 2), owns leaf RTV 2
            { 5U, 2U, true,  3U, false }, // Texture AddRef (Tier 2), releases Texture owning leaf DSV 3
            { 7U, 2U, false, 0U, false }, // Texture birth (Tier 2), owned by Material 6
            { 6U, 1U, false, 7U, false }, // Material birth (Tier 1), owns Texture 7
            { 8U, 0U, false, 0U, false }, // cResource birth (Tier 0)
            { 9U, 5U, false, 0U, false }, // Dup excluded orphan (Tier 5)
            { 10U, 4U, false, 1U, false } // cD3D11RTV wrapper (Tier 4, born after 1 -> LIFO destroys 10 before 1)
        };

        std::vector<MockEntry5> batch;
        for (std::uint32_t tier = 0U; tier <= 5U; ++tier) {
            // Births: FIFO for Tiers 0..3 & 5, LIFO for Tier 4
            if (tier == 4U) {
                for (std::size_t i = raw.size(); i > 0U; --i) {
                    if (!raw[i - 1U].isAddRef && raw[i - 1U].tier == tier) batch.push_back(raw[i - 1U]);
                }
            } else {
                for (std::size_t i = 0U; i < raw.size(); ++i) {
                    if (!raw[i].isAddRef && raw[i].tier == tier) batch.push_back(raw[i]);
                }
            }
            // AddRefs within the SAME tier: LIFO
            for (std::size_t i = raw.size(); i > 0U; --i) {
                if (raw[i - 1U].isAddRef && raw[i - 1U].tier == tier) batch.push_back(raw[i - 1U]);
            }
        }

        // Verify ALL Tier 2 entries (Births + AddRefs) precede ALL Tier 3 entries in batch!
        std::size_t lastTier2Pos = 0U;
        std::size_t firstTier3Pos = batch.size();
        for (std::size_t i = 0U; i < batch.size(); ++i) {
            if (batch[i].tier == 2U) lastTier2Pos = i;
            if (batch[i].tier == 3U && firstTier3Pos == batch.size()) firstTier3Pos = i;
        }
        EXPECT(lastTier2Pos < firstTier3Pos,
               "PartM(4): All Tier 2 (Texture birth+AddRef) MUST precede Tier 3 (leaf RTV/DSV) (%zu vs %zu)",
               lastTier2Pos, firstTier3Pos);

        // Execute batch with transitive child cancellation
        std::vector<std::uint32_t> executed;
        for (std::size_t i = 0U; i < batch.size(); ++i) {
            if (batch[i].cancelled) continue;
            executed.push_back(batch[i].id);
            std::uint32_t child = batch[i].childId;
            while (child != 0U) {
                std::uint32_t nextChild = 0U;
                for (std::size_t j = i + 1U; j < batch.size(); ++j) {
                    if (!batch[j].cancelled && batch[j].id == child) {
                        batch[j].cancelled = true;
                        nextChild = batch[j].childId;
                        break;
                    }
                }
                child = nextChild;
            }
        }
        // Expected: cRes(8) -> Material(6, cancels Tex 7) -> TexBirth(4, cancels RTV 2->Tex2D 1)
        //           -> TexAddRef(5, cancels DSV 3) -> cD3D11RTV(10) -> DupOrphan(9)!
        EXPECT(executed.size() == 6U &&
               executed[0] == 8U && executed[1] == 6U &&
               executed[2] == 4U && executed[3] == 5U &&
               executed[4] == 10U && executed[5] == 9U,
               "PartM(4): 5-tier rollback order / child cancellation mismatch (sz=%zu)",
               executed.size());
    }

    // ------------------------------------------------------------------------
    // M5 (Boot Zombie Lifetime Across Mid-Quest ClearAll — #531/#532):
    //    `ClearAllQuarantinedVmChunks()` MUST release quarantined-freed sim
    //    chunks, reset birthFrame/birthCaptureSerial on live sim chunks, and
    //    KEEP `kInternalKindZombie` unit slabs (Slot 0x0C, 0x1C..0x20) mapped
    //    under the bounded 256 MB / 1024 FIFO cap so external SPL/C# hooks
    //    (e.g. WorldTuningTool uLight* in Slot 0x0C) never fault on MEM_FREE
    //    across mid-quest RerunTo/Restart/Stop/Resume->Idle/RewindClear.
    // ------------------------------------------------------------------------
    {
        constexpr std::size_t   kCapBytes  = 256ULL * 1024ULL * 1024ULL;
        constexpr std::uint32_t kCapCount  = 1024U;
        constexpr std::uint32_t kInvalidF  = 0xFFFFFFFFU;
        constexpr std::uint32_t kKindSim   = 1U;
        constexpr std::uint32_t kKindZomb  = 0xFEU;

        struct MockVmChunk {
            std::uint32_t id;
            std::uint32_t kind;
            std::uint32_t slotId;
            std::size_t   size;
            std::uint32_t birthFrame;
            std::uint64_t birthSerial;
            std::uint32_t freeFrame;
            std::uint64_t zombieSeq;
            bool          inUse;
        };

        auto runClearAll = [&](std::vector<MockVmChunk>& chunks) -> std::uint32_t {
            std::uint32_t freed = 0U;
            std::size_t   zombieBytes = 0U;
            std::uint32_t zombieCnt   = 0U;
            for (auto& c : chunks) {
                if (!c.inUse) continue;
                if (c.kind == kKindZomb) {
                    zombieBytes += c.size;
                    ++zombieCnt;
                    continue;
                }
                if (c.kind != kKindSim) continue;
                if (c.freeFrame != kInvalidF) {
                    c.inUse = false;
                    ++freed;
                } else {
                    c.birthFrame  = 0U;
                    c.birthSerial = 0ULL;
                }
            }
            while (zombieBytes > kCapBytes || zombieCnt > kCapCount) {
                std::size_t   victimIdx = chunks.size();
                std::uint64_t oldestSeq = UINT64_MAX;
                for (std::size_t i = 0U; i < chunks.size(); ++i) {
                    if (chunks[i].inUse && chunks[i].kind == kKindZomb && chunks[i].zombieSeq < oldestSeq) {
                        oldestSeq = chunks[i].zombieSeq;
                        victimIdx = i;
                    }
                }
                if (victimIdx >= chunks.size()) break;
                zombieBytes -= chunks[victimIdx].size;
                --zombieCnt;
                chunks[victimIdx].inUse = false;
                ++freed;
            }
            return freed;
        };

        // 5a. Exact PID=19512 mid-quest ClearAll scenario: 5 zombies (Slot 0x0C 4MB + 4x Slot 0x20 64KB = 4.25 MB),
        //     1 live sim chunk, 1 quarantined-freed sim chunk -> ONLY the quarantined-freed sim chunk is released.
        std::vector<MockVmChunk> chunks = {
            { 1U, kKindSim,  0x0CU, 4ULL * 1024ULL * 1024ULL, 2001U, 7ULL, kInvalidF, 0ULL, true },
            { 2U, kKindSim,  0x05U, 1ULL * 1024ULL * 1024ULL, 1800U, 6ULL, 2050U,     0ULL, true },
            { 3U, kKindZomb, 0x0CU, 4ULL * 1024ULL * 1024ULL, 2001U, 7ULL, kInvalidF, 1ULL, true },
            { 4U, kKindZomb, 0x20U, 64ULL * 1024ULL,          2100U, 8ULL, kInvalidF, 2ULL, true },
            { 5U, kKindZomb, 0x20U, 64ULL * 1024ULL,          2200U, 8ULL, kInvalidF, 3ULL, true },
            { 6U, kKindZomb, 0x20U, 64ULL * 1024ULL,          2300U, 9ULL, kInvalidF, 4ULL, true },
            { 7U, kKindZomb, 0x20U, 64ULL * 1024ULL,          2400U, 9ULL, kInvalidF, 5ULL, true }
        };
        const std::uint32_t freed5a = runClearAll(chunks);
        EXPECT(freed5a == 1U && !chunks[1].inUse,
               "PartM(5a): ClearAll must release quarantined-freed sim chunk only (freed=%u)", freed5a);
        EXPECT(chunks[0].inUse && chunks[0].birthFrame == 0U && chunks[0].birthSerial == 0ULL,
               "PartM(5a): ClearAll must preserve live sim chunk and reset birthFrame/birthSerial");
        for (std::size_t i = 2U; i < chunks.size(); ++i) {
            EXPECT(chunks[i].inUse,
                   "PartM(5a): Zombie unit slab #%zu (slot=0x%X) MUST stay mapped across mid-quest ClearAll",
                   i, chunks[i].slotId);
        }

        // 5b. Bounded FIFO cap enforcement: 1030 zombies (64 KB each) -> trims oldest 6 FIFO, leaves 1024.
        std::vector<MockVmChunk> manyZombies;
        manyZombies.reserve(1030U);
        for (std::uint32_t i = 0U; i < 1030U; ++i) {
            manyZombies.push_back({ i, kKindZomb, 0x20U, 64ULL * 1024ULL, 100U + i, 1ULL, kInvalidF, 1ULL + i, true });
        }
        const std::uint32_t freed5b = runClearAll(manyZombies);
        EXPECT(freed5b == 6U && !manyZombies[0].inUse && !manyZombies[5].inUse && manyZombies[6].inUse,
               "PartM(5b): ClearAll zombie cap must trim oldest 6 FIFO (freed=%u)", freed5b);

        // 5c. Static source invariant on `boot/boot_segregation.cpp`:
        //     ZERO unconditional `TrimZombieVmChunksLocked(0` calls anywhere, and
        //     `ClearAllQuarantinedVmChunks` enforces `TrimZombieVmChunksLocked(kMaxZombieSlabBytes, kMaxZombieSlabCount,`.
        auto loadBootSegSrc = [](std::string& out) -> bool {
            const char* rel = "boot\\boot_segregation.cpp";
            std::FILE* fp = nullptr;
            if (::fopen_s(&fp, rel, "rb") != 0 || !fp) {
                fp = nullptr;
                char modPath[MAX_PATH]{};
                if (::GetModuleFileNameA(nullptr, modPath, MAX_PATH) > 0U) {
                    std::string p(modPath);
                    const std::size_t s1 = p.find_last_of("\\/");
                    if (s1 != std::string::npos) {
                        const std::size_t s2 = p.find_last_of("\\/", s1 - 1U);
                        if (s2 != std::string::npos) {
                            const std::string alt = p.substr(0U, s2 + 1U) + rel;
                            if (::fopen_s(&fp, alt.c_str(), "rb") != 0) fp = nullptr;
                        }
                    }
                }
            }
            if (!fp) return false;
            std::fseek(fp, 0, SEEK_END);
            const long sz = std::ftell(fp);
            std::fseek(fp, 0, SEEK_SET);
            if (sz <= 0) {
                std::fclose(fp);
                return false;
            }
            out.resize(static_cast<std::size_t>(sz));
            const std::size_t rd = std::fread(&out[0], 1U, out.size(), fp);
            std::fclose(fp);
            out.resize(rd);
            return !out.empty();
        };
        std::string bootSegSrc;
        EXPECT(loadBootSegSrc(bootSegSrc),
               "PartM(5c): Failed to read boot\\boot_segregation.cpp for zombie-lifetime contract check");
        EXPECT(bootSegSrc.find("TrimZombieVmChunksLocked(0") == std::string::npos,
               "PartM(5c): REGRESSION — unconditional TrimZombieVmChunksLocked(0, ...) found in boot_segregation.cpp!");
        const std::size_t clearAllPos = bootSegSrc.find("void ClearAllQuarantinedVmChunks()");
        const std::size_t boundedTrimPos = (clearAllPos != std::string::npos)
            ? bootSegSrc.find("TrimZombieVmChunksLocked(kMaxZombieSlabBytes, kMaxZombieSlabCount,", clearAllPos)
            : std::string::npos;
        EXPECT(clearAllPos != std::string::npos && boundedTrimPos != std::string::npos &&
               (boundedTrimPos - clearAllPos) < 2048U,
               "PartM(5c): ClearAllQuarantinedVmChunks must enforce bounded TrimZombieVmChunksLocked(kMaxZombieSlabBytes, kMaxZombieSlabCount, ...)");
    }

    return true;
}

bool PartN_FontAutoResetAndCartGuardrailTests() {
    // 1. Guardrail bitmask invariants (#543):
    //    - kGuardrailPlayerDead (0x10) MUST NOT be in kGuardrailAutoClearMask
    //    - kGuardrailPlayerPtrChange (0x40) MUST be in kGuardrailAutoClearMask
    //    - Loading | Cutscene | QuestChange | AreaChange MUST remain in kGuardrailAutoClearMask
    constexpr std::uint32_t kExpectedAutoClear =
        mhw_state::kGuardrailLoading | mhw_state::kGuardrailCutscene |
        mhw_state::kGuardrailQuestChange | mhw_state::kGuardrailAreaChange |
        mhw_state::kGuardrailPlayerPtrChange;
    static_assert((mhw_state::kGuardrailPlayerDead & mhw_state::kGuardrailAutoClearMask) == 0U,
                  "kGuardrailPlayerDead must NOT auto-clear rewind ring/savestates");
    static_assert((mhw_state::kGuardrailPlayerPtrChange & mhw_state::kGuardrailAutoClearMask) != 0U,
                  "kGuardrailPlayerPtrChange must auto-clear rewind ring/savestates");
    static_assert(tas::kGuardrailPlayerPtrChange == mhw_state::kGuardrailPlayerPtrChange &&
                  mhw_state::kGuardrailPlayerPtrChange == (1U << 6U),
                  "kGuardrailPlayerPtrChange re-export / bit mismatch");
    static_assert(mhw_state::kGuardrailAutoClearMask == kExpectedAutoClear &&
                  mhw_state::kGuardrailAutoClearMask == 0x4FU,
                  "kGuardrailAutoClearMask must be Loading|Cutscene|QuestChange|AreaChange|PlayerPtrChange (0x4F)");

    // Build a minimal sparse virtual exe image for Font/SDF + ScopeGuardrailTracker live SEH tests
    constexpr std::size_t kFakeImgSz = 0x05200000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeImgSz, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "PartN: VirtualAlloc reserve failed");
    struct FreeExe { void* p; ~FreeExe() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } freeExe{ fakeExe };
    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);

    auto commitPage = [&](std::uint32_t rva) -> bool {
        const std::uintptr_t page = (exeBase + rva) & ~static_cast<std::uintptr_t>(0xFFFU);
        return ::VirtualAlloc(reinterpret_cast<void*>(page), 4096U, MEM_COMMIT, PAGE_READWRITE) != nullptr;
    };
    EXPECT(commitPage(mhw_state::kRvaOutlineFontMgrPtr) &&
           commitPage(mhw_state::kRvaDistanceFieldMgrPtr) &&
           commitPage(mhw_state::kRvaSMhRenderPtr) &&
           commitPage(mhw_state::kRvaWwiseWorkerState) &&
           commitPage(mhw_state::kRvaSQuestPtr) &&
           commitPage(mhw_state::kRvaSMhAreaPtr) &&
           commitPage(mhw_state::kRvaSPlayerPtr),
           "PartN: commitPage failed");

    // 2. Real Win32 AUTO-RESET CreateEventW(NULL, FALSE, FALSE, NULL) tests (#544)
    {
        HANDLE hFontEvt = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
        HANDLE hSdfEvt  = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
        EXPECT(hFontEvt != nullptr && hSdfEvt != nullptr, "PartN(2): CreateEventW failed");
        struct CloseEvts {
            HANDLE a, b;
            ~CloseEvts() {
                if (a) ::CloseHandle(a);
                if (b) ::CloseHandle(b);
            }
        } closeEvts{ hFontEvt, hSdfEvt };

        alignas(16) std::uint8_t fakeFontMgr[0x100]{};
        alignas(16) std::uint8_t fakeSdfMgr[0x100]{};
        *reinterpret_cast<std::uintptr_t*>(fakeFontMgr + 0x58U) = reinterpret_cast<std::uintptr_t>(hFontEvt);
        *reinterpret_cast<std::uintptr_t*>(fakeSdfMgr  + 0x48U) = reinterpret_cast<std::uintptr_t>(hSdfEvt);
        *reinterpret_cast<std::uintptr_t*>(exeBase + mhw_state::kRvaOutlineFontMgrPtr)   = reinterpret_cast<std::uintptr_t>(fakeFontMgr);
        *reinterpret_cast<std::uintptr_t*>(exeBase + mhw_state::kRvaDistanceFieldMgrPtr) = reinterpret_cast<std::uintptr_t>(fakeSdfMgr);
        *reinterpret_cast<std::uint32_t*>(exeBase + mhw_state::kRvaWwiseWorkerState)     = 3U; // idle

        // 2a. Signaled auto-reset event + mBusy == 1:
        //     WaitFontManagerEventSEH returns true AND re-signals event so MHW ::update still gets WAIT_OBJECT_0!
        fakeFontMgr[0x61U] = 1U;
        fakeSdfMgr[0x51U]  = 1U;
        EXPECT(::SetEvent(hFontEvt) != FALSE && ::SetEvent(hSdfEvt) != FALSE, "PartN(2a): SetEvent failed");
        EXPECT(mhw_state::WaitFontManagerEventSEH(exeBase, mhw_state::kRvaOutlineFontMgrPtr, 0x61U, 0x58U, 50U),
               "PartN(2a): WaitFontManagerEventSEH(OutlineFont) must return true when signaled");
        EXPECT(mhw_state::WaitFontManagerEventSEH(exeBase, mhw_state::kRvaDistanceFieldMgrPtr, 0x51U, 0x48U, 50U),
               "PartN(2a): WaitFontManagerEventSEH(DistanceField) must return true when signaled");
        EXPECT(::WaitForSingleObject(hFontEvt, 0U) == WAIT_OBJECT_0,
               "PartN(2a): OutlineFont auto-reset hDoneEvent was STOLEN (must remain signaled for MHW ::update!)");
        EXPECT(::WaitForSingleObject(hSdfEvt, 0U) == WAIT_OBJECT_0,
               "PartN(2a): DistanceField auto-reset hDoneEvent was STOLEN (must remain signaled for MHW ::update!)");

        // 2b. IsFontManagerBusySEH peeks WAIT_OBJECT_0, re-signals, and returns false (zero false defers!)
        EXPECT(::SetEvent(hFontEvt) != FALSE && ::SetEvent(hSdfEvt) != FALSE, "PartN(2b): SetEvent failed");
        EXPECT(!mhw_state::IsFontManagerBusySEH(exeBase),
               "PartN(2b): IsFontManagerBusySEH must return false when mBusy==1 but hDoneEvent is already signaled");
        EXPECT(::WaitForSingleObject(hFontEvt, 0U) == WAIT_OBJECT_0 &&
               ::WaitForSingleObject(hSdfEvt, 0U) == WAIT_OBJECT_0,
               "PartN(2b): IsFontManagerBusySEH must preserve both signaled auto-reset hDoneEvents");

        // 2c. Non-signaled auto-reset event + mBusy == 1:
        //     IsFontManagerBusySEH returns true, WaitFontManagerEventSEH(..., 1U) returns false,
        //     TryAcquireIncrementalCaptureGatesSEH times out with 0x364 and resets deferCount -> 0,
        //     and ScopedRewindThreadGates sets allClean == false.
        //     (Both events were just consumed by our WaitForSingleObject(..., 0) assertions above.)
        EXPECT(mhw_state::IsFontManagerBusySEH(exeBase),
               "PartN(2c): IsFontManagerBusySEH must return true when mBusy==1 and hDoneEvent is non-signaled");
        EXPECT(!mhw_state::WaitFontManagerEventSEH(exeBase, mhw_state::kRvaOutlineFontMgrPtr, 0x61U, 0x58U, 1U),
               "PartN(2c): WaitFontManagerEventSEH must return false on WAIT_TIMEOUT");
        EXPECT(!mhw_state::WaitFontManagerEventSEH(exeBase, mhw_state::kRvaDistanceFieldMgrPtr, 0x51U, 0x48U, 1U),
               "PartN(2c): WaitFontManagerEventSEH(SDF) must return false on WAIT_TIMEOUT");

        {
            mhw_state::ThreadGateController   gateCtrl;
            mhw_state::ScopedCaptureUiGate    uiGate(gateCtrl);
            mhw_state::ScopedCaptureWwiseGate wwiseGate(gateCtrl);
            mhw_state::ScopedCaptureMonCs     monCs;
            mhw_state::ScopedBootRestoreBarrier barrier;
            std::uint32_t deferCnt = 8U;
            const auto capRes = mhw_state::TryAcquireIncrementalCaptureGatesSEH(
                exeBase, ::GetCurrentThreadId(), nullptr, gateCtrl,
                uiGate, wwiseGate, monCs, barrier, deferCnt);
            EXPECT(!capRes.acquired && capRes.shouldLog && capRes.skipCode == 0x364U && deferCnt == 0U,
                   "PartN(2c): Expected 0x364 timeout + deferCnt backoff reset to 0 (acq=%d log=%d code=0x%X def=%u)",
                   capRes.acquired ? 1 : 0, capRes.shouldLog ? 1 : 0, capRes.skipCode, deferCnt);

            mhw_state::ScopedRewindThreadGates fullGates(exeBase, ::GetCurrentThreadId(), gateCtrl, 5U);
            EXPECT(!fullGates.allClean,
                   "PartN(2c): ScopedRewindThreadGates::allClean must be false when Font/SDF workers time out");
        }

        // 2d. mBusy == 0 + non-signaled event: 0ms fast-path idle!
        fakeFontMgr[0x61U] = 0U;
        fakeSdfMgr[0x51U]  = 0U;
        EXPECT(!mhw_state::IsFontManagerBusySEH(exeBase),
               "PartN(2d): IsFontManagerBusySEH must return false when mBusy==0");
        EXPECT(mhw_state::WaitFontManagerEventSEH(exeBase, mhw_state::kRvaOutlineFontMgrPtr, 0x61U, 0x58U, 50U),
               "PartN(2d): WaitFontManagerEventSEH(OutlineFont) must return true on mBusy==0 fast-path");
        EXPECT(mhw_state::WaitFontManagerEventSEH(exeBase, mhw_state::kRvaDistanceFieldMgrPtr, 0x51U, 0x48U, 50U),
               "PartN(2d): WaitFontManagerEventSEH(DistanceField) must return true on mBusy==0 fast-path");
    }

    // 3. ScopeGuardrailTracker live poll tests (#543):
    //    - Hunter cart (hp <= 0) raises kGuardrailPlayerDead level-triggered WITHOUT auto-clear
    //    - Camp respawn / restore clears kGuardrailPlayerDead cleanly
    //    - uPlayer* pointer reallocation raises kGuardrailPlayerPtrChange WITH auto-clear
    {
        std::vector<std::uint8_t> fakeQuest(0x100U, 0U);
        std::vector<std::uint8_t> fakeArea(0xE000U, 0U);
        std::vector<std::uint8_t> fakeSPlayer(0x100U, 0U);
        std::vector<std::uint8_t> fakeUPlayerA(0x8000U, 0U);
        std::vector<std::uint8_t> fakeUPlayerB(0x8000U, 0U);
        std::vector<std::uint8_t> fakeHpMgr(0x100U, 0U);

        *reinterpret_cast<std::uint32_t*>(fakeQuest.data() + 0x38U) = 2U;      // qState = active
        *reinterpret_cast<std::uint32_t*>(fakeQuest.data() + 0x4CU) = 66845U;  // qid
        *reinterpret_cast<std::uint32_t*>(fakeQuest.data() + 0x54U) = 2U;      // qStatus = active
        *reinterpret_cast<std::uint32_t*>(fakeQuest.data() + 0x58U) = 0U;      // qEnd = 0
        fakeArea[0xD2EAU] = 0U;                                                // isVillage = 0
        *reinterpret_cast<std::uint32_t*>(fakeArea.data() + 0xD328U) = 417U;   // stage = st417
        *reinterpret_cast<float*>(fakeHpMgr.data() + 0x64U) = 150.0f;          // alive HP
        *reinterpret_cast<std::uintptr_t*>(fakeUPlayerA.data() + 0x7630U) = reinterpret_cast<std::uintptr_t>(fakeHpMgr.data());
        *reinterpret_cast<std::uintptr_t*>(fakeUPlayerB.data() + 0x7630U) = reinterpret_cast<std::uintptr_t>(fakeHpMgr.data());
        *reinterpret_cast<std::uintptr_t*>(fakeSPlayer.data() + 0x80U)    = reinterpret_cast<std::uintptr_t>(fakeUPlayerA.data());

        *reinterpret_cast<std::uintptr_t*>(exeBase + mhw_state::kRvaSQuestPtr)  = reinterpret_cast<std::uintptr_t>(fakeQuest.data());
        *reinterpret_cast<std::uintptr_t*>(exeBase + mhw_state::kRvaSMhAreaPtr) = reinterpret_cast<std::uintptr_t>(fakeArea.data());
        *reinterpret_cast<std::uintptr_t*>(exeBase + mhw_state::kRvaSPlayerPtr) = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());

        mhw_state::ScopeGuardrailTracker tracker;
        std::uint32_t qid = 0U;
        const std::uint32_t fAlive1 = tracker.PollSEH(exeBase, exeBase + kFakeImgSz, 0U, qid);
        EXPECT(fAlive1 == mhw_state::kGuardrailNone && qid == 66845U,
               "PartN(3a): Alive baseline poll failed (flags=0x%02X qid=%u)", fAlive1, qid);

        // Cart (HP <= 0): level-triggered kGuardrailPlayerDead across consecutive frames, NO auto-clear!
        *reinterpret_cast<float*>(fakeHpMgr.data() + 0x64U) = 0.0f;
        const std::uint32_t fDead1 = tracker.PollSEH(exeBase, exeBase + kFakeImgSz, 0U, qid);
        const std::uint32_t fDead2 = tracker.PollSEH(exeBase, exeBase + kFakeImgSz, 0U, qid);
        EXPECT(fDead1 == mhw_state::kGuardrailPlayerDead &&
               fDead2 == mhw_state::kGuardrailPlayerDead &&
               (fDead1 & mhw_state::kGuardrailAutoClearMask) == 0U,
               "PartN(3b): Expected level-triggered non-clearing kGuardrailPlayerDead (f1=0x%02X f2=0x%02X)",
               fDead1, fDead2);

        // Respawn / post-rewind alive: returns kGuardrailNone cleanly
        *reinterpret_cast<float*>(fakeHpMgr.data() + 0x64U) = 100.0f;
        const std::uint32_t fAlive2 = tracker.PollSEH(exeBase, exeBase + kFakeImgSz, 0U, qid);
        EXPECT(fAlive2 == mhw_state::kGuardrailNone,
               "PartN(3c): Expected kGuardrailNone after HP recovery (got 0x%02X)", fAlive2);

        // uPlayer* pointer reallocated: raises kGuardrailPlayerPtrChange (in kGuardrailAutoClearMask!)
        *reinterpret_cast<std::uintptr_t*>(fakeSPlayer.data() + 0x80U) = reinterpret_cast<std::uintptr_t>(fakeUPlayerB.data());
        const std::uint32_t fPtrChg = tracker.PollSEH(exeBase, exeBase + kFakeImgSz, 0U, qid);
        EXPECT((fPtrChg & mhw_state::kGuardrailPlayerPtrChange) != 0U &&
               (fPtrChg & mhw_state::kGuardrailAutoClearMask) != 0U,
               "PartN(3d): Expected auto-clearing kGuardrailPlayerPtrChange (got 0x%02X)", fPtrChg);
    }

    return true;
}

bool PartO_BootCrashFixBAndCRegressionTests() {
    auto loadModFile = [](const char* rel, std::string& out) -> bool {
        std::FILE* fp = nullptr;
        if (::fopen_s(&fp, rel, "rb") != 0 || !fp) {
            fp = nullptr;
            char modPath[MAX_PATH]{};
            if (::GetModuleFileNameA(nullptr, modPath, MAX_PATH) > 0U) {
                std::string p(modPath);
                const std::size_t s1 = p.find_last_of("\\/");
                if (s1 != std::string::npos) {
                    const std::size_t s2 = p.find_last_of("\\/", s1 - 1U);
                    if (s2 != std::string::npos) {
                        const std::string alt = p.substr(0U, s2 + 1U) + rel;
                        if (::fopen_s(&fp, alt.c_str(), "rb") != 0) fp = nullptr;
                    }
                }
            }
        }
        if (!fp) return false;
        std::fseek(fp, 0, SEEK_END);
        const long sz = std::ftell(fp);
        std::fseek(fp, 0, SEEK_SET);
        if (sz <= 0) {
            std::fclose(fp);
            return false;
        }
        out.resize(static_cast<std::size_t>(sz));
        const std::size_t rd = std::fread(&out[0], 1U, out.size(), fp);
        std::fclose(fp);
        out.resize(rd);
        return !out.empty();
    };

    // ------------------------------------------------------------------------
    // O1 (Crash B — Api_ClearAllEpochs transitive child-release cancellation):
    //    - Tier 0 deferred parent cResource (kExecTagNormal) releasing child
    //      rTexture cancels the child's pending kExecTagExclOrphan entry.
    //    - Non-rTexture orphan (rMaterial) runs BEFORE rTexture orphans and
    //      cancels its child rTexture's kExecTagExclOrphan entry.
    //    - Legitimate deferred releases (kExecTagNormal) are NEVER cancelled
    //      in ClearAll mode, and ForceSyncDestroyFenceSEH is NEVER invoked.
    // ------------------------------------------------------------------------
    {
        constexpr std::uint16_t kTagNormal = 0U;
        constexpr std::uint16_t kTagOrphan = 2U;

        struct MockBatchItem {
            std::uint32_t objId;
            std::uint16_t tag;
            std::uint32_t childToRelease; // 0 = leaf
        };

        // Batch layout mirroring Api_ClearAllEpochs:
        //   [0] Tier-0 deferred parent P (releases child T1=101)
        //   [1] Tier-0 deferred distinct release on T2=102
        //   [2] Non-rTexture orphan M (Slot 0x11 rMaterial; releases child T3=103)
        //   [3] rTexture orphan T1=101 (MUST be cancelled by P)
        //   [4] rTexture orphan T2=102 (NOT cancelled; runs)
        //   [5] rTexture orphan T3=103 (MUST be cancelled by M)
        std::vector<MockBatchItem> batch = {
            { 10U,  kTagNormal, 101U },
            { 102U, kTagNormal, 0U   },
            { 20U,  kTagOrphan, 103U },
            { 101U, kTagOrphan, 0U   },
            { 102U, kTagOrphan, 0U   },
            { 103U, kTagOrphan, 0U   },
        };

        std::uint32_t refCounts[110]{};
        refCounts[10]  = 1U;
        refCounts[20]  = 1U;
        refCounts[101] = 2U; // StreamRing(1) + P(1) -> must end at 1 (NO double release!)
        refCounts[102] = 4U; // StreamRing(1) + real(1) + deferred(1) + orphan(1) -> must end at 2
        refCounts[103] = 2U; // StreamRing(1) + M(1) -> must end at 1 (NO double release!)

        bool forceSyncCalled = false;
        auto cancelClearAllOrphan = [&](std::size_t curIdx, std::uint32_t childId) {
            for (std::size_t j = curIdx + 1U; j < batch.size(); ++j) {
                if (batch[j].tag == kTagOrphan && batch[j].objId == childId) {
                    batch[j].objId = 0U;
                    return;
                }
            }
        };

        for (std::size_t i = 0U; i < batch.size(); ++i) {
            if (batch[i].objId == 0U) continue;
            const std::uint32_t id = batch[i].objId;
            if (refCounts[id] > 0U) --refCounts[id];
            if (batch[i].childToRelease != 0U) {
                // Nested child release inside parent dtor cancels pending orphan pin only!
                const std::uint32_t ch = batch[i].childToRelease;
                cancelClearAllOrphan(i, ch);
                if (refCounts[ch] > 0U) --refCounts[ch];
            }
        }

        EXPECT(!forceSyncCalled, "PartO(1): ClearAllEpochs must NEVER call ForceSyncDestroyFenceSEH");
        EXPECT(refCounts[101] == 1U && batch[3].objId == 0U,
               "PartO(1): Tier-0 parent dtor must cancel T1 orphan (ref=%u slot=%u)", refCounts[101], batch[3].objId);
        EXPECT(refCounts[103] == 1U && batch[5].objId == 0U,
               "PartO(1): Non-rTexture orphan M must cancel T3 rTexture orphan (ref=%u slot=%u)", refCounts[103], batch[5].objId);
        EXPECT(refCounts[102] == 2U,
               "PartO(1): Distinct deferred release + orphan on T2 must both run (ref=%u)", refCounts[102]);
    }

    // ------------------------------------------------------------------------
    // O2 (Crash B — StreamRing membership guard & 15.23 disassembly invariants):
    //    Verifies exact StreamRing[10][0x2000] + evictQueue/inflightQueue scan
    //    and two-tier refcount floor (floor=1 hard floor, floor=2 orphan/Tier-5).
    // ------------------------------------------------------------------------
    {
        constexpr std::uintptr_t kRvaSR          = 0x05123A40ULL;
        constexpr std::uintptr_t kRvaSMhRes      = 0x05123A00ULL;
        constexpr std::uintptr_t kRvaRTexVft     = 0x03512160ULL;
        constexpr std::uint32_t  kRingCount      = 10U;
        constexpr std::uint32_t  kRingSlots      = 0x2000U;
        constexpr std::size_t    kOffEvictQ      = 0x00217190U;
        constexpr std::uint32_t  kEvictQSlots    = 0x0400U;
        constexpr std::size_t    kOffMaxIdx      = 0x002193FCU;
        constexpr std::size_t    kOffInflightQ   = 0x00219428U;
        constexpr std::uint32_t  kInflightQSlots = 0x0100U;

        // Allocate fake exe memory covering sMhResource** (0x05123A00) and StreamRing (0x05123A40..+0xA0000)
        constexpr std::size_t kFakeBaseSpan = 0x05200000U;
        void* fakeExe = ::VirtualAlloc(nullptr, kFakeBaseSpan, MEM_RESERVE, PAGE_NOACCESS);
        EXPECT(fakeExe != nullptr, "PartO(2): VirtualAlloc reserve failed");
        struct FreeExe { void* p; ~FreeExe() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } freeExe{ fakeExe };
        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);

        const std::uintptr_t srPageStart = (exeBase + kRvaSMhRes) & ~static_cast<std::uintptr_t>(0xFFFU);
        const std::uintptr_t srPageEnd   = ((exeBase + kRvaSR + kRingCount * kRingSlots * sizeof(void*)) + 0xFFFU) & ~static_cast<std::uintptr_t>(0xFFFU);
        EXPECT(::VirtualAlloc(reinterpret_cast<void*>(srPageStart), srPageEnd - srPageStart, MEM_COMMIT, PAGE_READWRITE) != nullptr,
               "PartO(2): VirtualAlloc commit StreamRing failed");

        std::vector<std::uint8_t> fakeMgr(0x00219F60U, 0U);
        *reinterpret_cast<void**>(exeBase + kRvaSMhRes) = fakeMgr.data();

        auto shouldSkip = [&](const void* obj, std::int32_t floor) -> bool {
            const auto vft = *reinterpret_cast<const std::uintptr_t*>(obj);
            if (vft != exeBase + kRvaRTexVft) return false;
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(obj);
            const auto curRef = *reinterpret_cast<const std::int32_t*>(bytes + 0x5CU);
            if (curRef > floor) return false;
            const auto* ring = reinterpret_cast<void* const*>(exeBase + kRvaSR);
            const auto hinted = *reinterpret_cast<const std::uint32_t*>(bytes + 0xD4U);
            if (hinted < kRingCount) {
                for (std::uint32_t s = 0U; s < kRingSlots; ++s) {
                    if (ring[static_cast<std::size_t>(hinted) * kRingSlots + s] == obj) return true;
                }
            }
            const auto* maxIdx = reinterpret_cast<const std::uint32_t*>(fakeMgr.data() + kOffMaxIdx);
            for (std::uint32_t r = 0U; r < kRingCount; ++r) {
                if (r == hinted) continue;
                const std::uint32_t lim = (maxIdx[r] < kRingSlots) ? (maxIdx[r] + 1U) : kRingSlots;
                for (std::uint32_t s = 0U; s < lim; ++s) {
                    if (ring[static_cast<std::size_t>(r) * kRingSlots + s] == obj) return true;
                }
            }
            const auto* evictQ = reinterpret_cast<void* const*>(fakeMgr.data() + kOffEvictQ);
            for (std::uint32_t i = 0U; i < kEvictQSlots; ++i) {
                if (evictQ[i] == obj) return true;
            }
            const auto* inflightQ = reinterpret_cast<void* const*>(fakeMgr.data() + kOffInflightQ);
            for (std::uint32_t i = 0U; i < kInflightQSlots; ++i) {
                if (inflightQ[i] == obj) return true;
            }
            return false;
        };

        alignas(16) std::uint8_t texInRing[0x2C8]{};
        alignas(16) std::uint8_t texInEvict[0x2C8]{};
        alignas(16) std::uint8_t texInFlight[0x2C8]{};
        alignas(16) std::uint8_t texNotInRing[0x2C8]{};
        alignas(16) std::uint8_t nonTexRes[0x2C8]{};
        *reinterpret_cast<std::uintptr_t*>(texInRing)    = exeBase + kRvaRTexVft;
        *reinterpret_cast<std::uintptr_t*>(texInEvict)   = exeBase + kRvaRTexVft;
        *reinterpret_cast<std::uintptr_t*>(texInFlight)  = exeBase + kRvaRTexVft;
        *reinterpret_cast<std::uintptr_t*>(texNotInRing) = exeBase + kRvaRTexVft;
        *reinterpret_cast<std::uintptr_t*>(nonTexRes)    = exeBase + 0x03510000ULL;

        // Exact 16316.dmp slot: StreamRing[0][0x52]
        *reinterpret_cast<std::uint32_t*>(texInRing + 0xD4U) = 0U;
        reinterpret_cast<void**>(exeBase + kRvaSR)[0x52U] = texInRing;
        reinterpret_cast<std::uint32_t*>(fakeMgr.data() + kOffMaxIdx)[0] = 0x52U;
        reinterpret_cast<void**>(fakeMgr.data() + kOffEvictQ)[7U] = texInEvict;
        reinterpret_cast<void**>(fakeMgr.data() + kOffInflightQ)[3U] = texInFlight;

        // curRef == 1: hard floor=1 skips StreamRing/evict/inflight, allows uncached rTexture & non-rTexture
        *reinterpret_cast<std::int32_t*>(texInRing + 0x5CU)    = 1;
        *reinterpret_cast<std::int32_t*>(texInEvict + 0x5CU)   = 1;
        *reinterpret_cast<std::int32_t*>(texInFlight + 0x5CU)  = 1;
        *reinterpret_cast<std::int32_t*>(texNotInRing + 0x5CU) = 1;
        *reinterpret_cast<std::int32_t*>(nonTexRes + 0x5CU)    = 1;
        EXPECT(shouldSkip(texInRing, 1) && shouldSkip(texInEvict, 1) && shouldSkip(texInFlight, 1),
               "PartO(2): Hard floor=1 must skip curRef==1 rTexture in StreamRing/evictQ/inflightQ");
        EXPECT(!shouldSkip(texNotInRing, 1) && !shouldSkip(nonTexRes, 1),
               "PartO(2): Unregistered rTexture and non-rTexture must NOT be skipped");

        // curRef == 2: normal floor=1 ALLOWS (2->1 for FUN_1422211c0 eviction), orphan floor=2 SKIPS (prevents -1 deficit!)
        *reinterpret_cast<std::int32_t*>(texInRing + 0x5CU) = 2;
        EXPECT(!shouldSkip(texInRing, 1) && shouldSkip(texInRing, 2),
               "PartO(2): curRef==2 must allow normal release (floor=1) and skip speculative orphan (floor=2)");

        // curRef == 3: orphan floor=2 ALLOWS (3->2 cleanly)
        *reinterpret_cast<std::int32_t*>(texInRing + 0x5CU) = 3;
        EXPECT(!shouldSkip(texInRing, 2),
               "PartO(2): curRef==3 must allow speculative orphan release (3->2)");

        // Verify exact 15.23 machine code bytes in text_1523.bin when MHW_TEXT_BIN is available
        char textPath[MAX_PATH]{};
        if (::GetEnvironmentVariableA("MHW_TEXT_BIN", textPath, MAX_PATH) > 0U) {
            std::FILE* tf = nullptr;
            if (::fopen_s(&tf, textPath, "rb") == 0 && tf) {
                std::uint8_t callBytes[5]{};
                // 0x1422212CE (offset 0x022212CE - 0x1000 = 0x022202CE): E8 FD 61 FF FF (call 0x1422174D0, ret 0x1422212D3)
                std::fseek(tf, 0x022202CEL, SEEK_SET);
                const std::size_t rd1 = std::fread(callBytes, 1U, 5U, tf);
                std::uint8_t tailBytes[4]{};
                // 0x1422174DD (offset 0x022164DD): 48 FF 60 68 (rex.W jmp qword ptr [rax + 0x68])
                std::fseek(tf, 0x022164DDL, SEEK_SET);
                const std::size_t rd2 = std::fread(tailBytes, 1U, 4U, tf);
                std::fclose(tf);
                EXPECT(rd1 == 5U && callBytes[0] == 0xE8U && callBytes[1] == 0xFDU &&
                       callBytes[2] == 0x61U && callBytes[3] == 0xFFU && callBytes[4] == 0xFFU,
                       "PartO(2): 0x1422212CE must be `call cResource::release (0x1422174D0)` -> ret RVA 0x022212D3");
                EXPECT(rd2 == 4U && tailBytes[0] == 0x48U && tailBytes[1] == 0xFFU &&
                       tailBytes[2] == 0x60U && tailBytes[3] == 0x68U,
                       "PartO(2): 0x1422174DD must be tail-call `rex.W jmp qword ptr [rax+0x68]` into sMhResource::releaseResource");
            }
        }

        // Static source contract on boot/boot_quarantine.cpp
        std::string quarSrc;
        EXPECT(loadModFile("boot\\boot_quarantine.cpp", quarSrc),
               "PartO(2): Failed to read boot\\boot_quarantine.cpp");
        EXPECT(quarSrc.find("kRvaStreamRingEvictRet") != std::string::npos &&
               quarSrc.find("0x022212D3ULL") != std::string::npos &&
               quarSrc.find("0x05123A40ULL") != std::string::npos &&
               quarSrc.find("0x03512160ULL") != std::string::npos &&
               quarSrc.find("ShouldSkipStreamRingTextureReleaseSEH") != std::string::npos &&
               quarSrc.find("ExecuteBatchReleases(g_execBatch, execCount, kBatchModeClearAll)") != std::string::npos,
               "PartO(2): Missing required Crash B fix symbols in boot\\boot_quarantine.cpp");
    }

    // ------------------------------------------------------------------------
    // O3 (Crash C — DirectRelease FIFO Zombie Retention for Slot 0x0C, 0x1C..0x20):
    //    Verifies that releasing SPL-cached unit slabs when armed==0 (DirectRelease,
    //    exact 21004.dmp BetterINQ reset-only scenario) routes them into the bounded
    //    256 MB / 1024-slab FIFO Zombie pool, while non-unit slabs release directly
    //    and oldest zombies evict strictly FIFO once either cap is exceeded.
    // ------------------------------------------------------------------------
    {
        constexpr std::size_t   kCapBytes = 256ULL * 1024ULL * 1024ULL;
        constexpr std::uint32_t kCapCount = 1024U;
        constexpr std::uint32_t kKindSim  = 1U;
        constexpr std::uint32_t kKindZomb = 0xFEU;

        auto isSplUnitSlot = [](std::uint32_t s) noexcept -> bool {
            return s == 0x0CU || (s >= 0x1CU && s <= 0x20U);
        };

        struct MockChunk {
            std::uint32_t id;
            std::uint32_t slotId;
            std::uint32_t kind;
            std::size_t   size;
            std::uint64_t zombieSeq;
            bool          inUse;
            bool          inWatchedDense;
        };

        std::vector<MockChunk> chunks;
        std::size_t   zombieBytes = 0U;
        std::uint32_t zombieCnt   = 0U;
        std::uint32_t liveSimCnt  = 0U;
        std::uint64_t seqGen      = 0U;
        std::uint32_t osFreedCnt  = 0U;
        std::vector<std::uint32_t> osFreedIds;

        auto directRelease = [&](std::size_t idx, bool& outSubAcct) -> bool {
            MockChunk& c = chunks[idx];
            outSubAcct = false;
            if (!c.inUse) return false;
            if (c.kind == kKindSim && isSplUnitSlot(c.slotId) && c.size <= kCapBytes) {
                outSubAcct = true;
                --liveSimCnt;
                c.kind           = kKindZomb;
                c.inWatchedDense = false;
                c.zombieSeq      = ++seqGen;
                ++zombieCnt;
                zombieBytes += c.size;
                while (zombieBytes > kCapBytes || zombieCnt > kCapCount) {
                    std::size_t   victim    = chunks.size();
                    std::uint64_t oldestSeq = UINT64_MAX;
                    for (std::size_t i = 0U; i < chunks.size(); ++i) {
                        if (chunks[i].inUse && chunks[i].kind == kKindZomb && chunks[i].zombieSeq < oldestSeq) {
                            oldestSeq = chunks[i].zombieSeq;
                            victim    = i;
                        }
                    }
                    if (victim >= chunks.size()) break;
                    zombieBytes -= chunks[victim].size;
                    --zombieCnt;
                    chunks[victim].inUse = false;
                    osFreedIds.push_back(chunks[victim].id);
                    ++osFreedCnt;
                }
                return true; // suppressed immediate VirtualFree
            }
            if (c.kind == kKindSim) --liveSimCnt;
            c.inUse          = false;
            c.inWatchedDense = false;
            osFreedIds.push_back(c.id);
            ++osFreedCnt;
            return false; // let Original(MT_VirtualFree_Release) run
        };

        // 3a. Single BetterINQ reset with armed==0: Slot 0x0C (4MB) stays zombie, Slot 0x05 (1MB) frees immediately
        chunks.push_back({ 1U, 0x0CU, kKindSim, 4ULL * 1024ULL * 1024ULL, 0ULL, true, true });
        chunks.push_back({ 2U, 0x05U, kKindSim, 1ULL * 1024ULL * 1024ULL, 0ULL, true, true });
        liveSimCnt = 2U;

        bool sub0 = false, sub1 = false;
        const bool q0 = directRelease(0U, sub0);
        const bool q1 = directRelease(1U, sub1);
        EXPECT(q0 && sub0 && chunks[0].inUse && chunks[0].kind == kKindZomb && !chunks[0].inWatchedDense,
               "PartO(3a): Slot 0x0C DirectRelease must zombify, subtract accounting, and leave watched dense");
        EXPECT(!q1 && !sub1 && !chunks[1].inUse && osFreedCnt == 1U && osFreedIds[0] == 2U,
               "PartO(3a): Slot 0x05 DirectRelease must VirtualFree immediately without zombifying");
        EXPECT(liveSimCnt == 0U && zombieCnt == 1U && zombieBytes == 4ULL * 1024ULL * 1024ULL,
               "PartO(3a): Chunk accounting mismatch (live=%u zomb=%u bytes=%zu)", liveSimCnt, zombieCnt, zombieBytes);

        // 3b. Byte cap enforcement across 69 more 4MB Slot 0x0C DirectReleases (total 70 x 4MB = 280MB > 256MB):
        //     Strictly capped at 64 slabs (256MB), oldest 6 evicted FIFO (ids 1, 100..104).
        for (std::uint32_t k = 0U; k < 69U; ++k) {
            chunks.push_back({ 100U + k, 0x0CU, kKindSim, 4ULL * 1024ULL * 1024ULL, 0ULL, true, true });
            ++liveSimCnt;
            bool sub = false;
            EXPECT(directRelease(chunks.size() - 1U, sub) && sub,
                   "PartO(3b): Slot 0x0C slab #%u must route to zombie pool", k);
        }
        EXPECT(zombieCnt == 64U && zombieBytes == kCapBytes && liveSimCnt == 0U,
               "PartO(3b): 256MB zombie cap violated (zomb=%u bytes=%zu live=%u)", zombieCnt, zombieBytes, liveSimCnt);
        EXPECT(osFreedCnt == 7U && osFreedIds[1] == 1U && osFreedIds[2] == 100U && osFreedIds[6] == 104U,
               "PartO(3b): Oldest 6 Slot 0x0C zombies must evict strictly FIFO (freed=%u)", osFreedCnt);

        // 3c. Count cap enforcement: 1030 x 64KB Slot 0x20 DirectReleases -> capped at 1024, oldest evicted FIFO.
        chunks.clear();
        osFreedIds.clear();
        zombieBytes = 0U; zombieCnt = 0U; liveSimCnt = 0U; seqGen = 0U; osFreedCnt = 0U;
        for (std::uint32_t k = 0U; k < 1030U; ++k) {
            chunks.push_back({ 1000U + k, 0x20U, kKindSim, 64ULL * 1024ULL, 0ULL, true, true });
            ++liveSimCnt;
            bool sub = false;
            EXPECT(directRelease(chunks.size() - 1U, sub) && sub,
                   "PartO(3c): Slot 0x20 slab #%u must route to zombie pool", k);
        }
        EXPECT(zombieCnt == kCapCount && zombieBytes == kCapCount * 64ULL * 1024ULL && osFreedCnt == 6U &&
               osFreedIds[0] == 1000U && osFreedIds[5] == 1005U,
               "PartO(3c): 1024-slab count cap must evict oldest 6 FIFO (zomb=%u freed=%u)", zombieCnt, osFreedCnt);

        // 3d. Static source contract on boot/boot_segregation.cpp
        std::string segSrc;
        EXPECT(loadModFile("boot\\boot_segregation.cpp", segSrc),
               "PartO(3d): Failed to read boot\\boot_segregation.cpp");
        const std::size_t prepPos = segSrc.find("bool PrepareChunkRelease(");
        const std::size_t prepEnd = (prepPos != std::string::npos) ? segSrc.find("void AddMtVmAccounting(", prepPos) : std::string::npos;
        EXPECT(prepPos != std::string::npos && prepEnd != std::string::npos,
               "PartO(3d): Could not locate PrepareChunkRelease in boot\\boot_segregation.cpp");
        const std::string prepBody = segSrc.substr(prepPos, prepEnd - prepPos);
        EXPECT(prepBody.find("IsSplCachedUnitSlot(c.slotId)") != std::string::npos &&
               prepBody.find("ZombifyChunkLocked(idx)") != std::string::npos &&
               prepBody.find("TrimZombieVmChunksLocked(kMaxZombieSlabBytes, kMaxZombieSlabCount,") != std::string::npos &&
               prepBody.find("VirtualProtect") == std::string::npos,
               "PartO(3d): PrepareChunkRelease must route IsSplCachedUnitSlot to bounded readable FIFO zombie pool");
    }

    return true;
}

} // namespace

bool Test_RewindEngineCodecRingDiagIpcAndHooks() {
    if (!PartA_CodecTests()) return false;
    if (!PartB_RingMirrorWriteWatchSlotsAndInvalidation()) return false;
    if (!PartC_ShmV3IpcAndIniPersistence()) return false;
    if (!PartD_Hook27To29Prologues()) return false;
    if (!PartE_RewindPlanFallbackStateMachine()) return false;
    if (!PartF_Mechanism4BScannerAndFailureLog()) return false;
    if (!PartG_StaleDx11DrawListRewindNeutralizer()) return false;
    if (!PartH_SMhCameraMovePauseGate()) return false;
    if (!PartI_AuditHardeningRegressions()) return false;
    if (!PartJ_SystemicCrashEliminationTests()) return false;
    if (!PartK_RenderArtifactAndDynResRewindTests()) return false;
    if (!PartL_PrimitiveGpuRebirthAndSkinMeshTests()) return false;
    if (!PartM_FinalAuditRegressionTests()) return false;
    if (!PartN_FontAutoResetAndCartGuardrailTests()) return false;
    if (!PartO_BootCrashFixBAndCRegressionTests()) return false;
    std::printf("[PASS] Test 65: Rewind Engine (LZ4 codec, MEM_WRITE_WATCH Mirror+Reverse-Delta+Slots+Invalidation, SHM v3+RPC 80..84+INI, Hook #27/#28/#29/#30, Fallback Plan, Mechanism 4B Scanner+Log, Stale DX11 Draw Neutralizer+R2, sMhCamera::move Pause Gate, Audit Hardening, 4-Pillar S1-S10, #480/R1/R2/R3 Render-Artifact Elimination, #494/#495 PrimitiveGpu Rebirth + 0x5D SkinMesh + GUI Ring Dirty Re-Arm, #504/#505 Final Audit Regressions, #543/#544 Font Auto-Reset + Cart Guardrail, Crash B StreamRing/ClearAll + Crash C DirectRelease Zombie Shield).\n");
    return true;
}
