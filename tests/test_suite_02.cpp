// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 02
// ============================================================================
#include "test_common.h"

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
        { 1U, { 0xC3 } },                                                  // 8: sRender::dispatchRenderWorkers (5B mov [rsp+10],rbx -> ret)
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
    EXPECT(stInit.installedHookMask == 0x7FFFFFFFU, "Expected 31 hooks mask 0x7FFFFFFF, got 0x%X", stInit.installedHookMask);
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
