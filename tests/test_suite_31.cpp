// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 31
// ============================================================================
#include "test_t52_helpers.h"

// ---- Test 51: Phase Profiler Aggregation, Rolling Percentiles, Sampler & `text_1523.bin` Byte Verification ----

bool Test_PhaseProfilerAggregationAndBinaryTables() {
    namespace P = tas::prof;

    // 1. Exact phase computation: normal frame & invariant sum == nextH0 - h0
    {
        P::FrameMarks m{};
        m.h0Enter        = 1000ULL;
        m.origBegin      = 1050ULL; // +50  tas_pre
        m.origEnd        = 1200ULL; // +150 updateTiming
        m.h0Exit         = 1230ULL; // +30  tas_post
        m.kbEnter        = 1600ULL; // +370 frame_head
        m.inputExit      = 1700ULL; // +100 input
        m.sortFirstEnter = 6700ULL; // +5000 sim
        m.sortLastExit   = 6720ULL; // +20  sort_window
        const std::uint64_t nextH0 = 11000ULL; // +4280 render_tail (total = 10000)
        std::uint64_t ph[P::kExactPhaseCount]{};
        const std::uint32_t miss = P::ComputeExactPhases(m, nextH0, ph);
        EXPECT(miss == 0U, "Test 51(1): expected 0 missing marks, got 0x%X", miss);
        EXPECT(ph[P::kPhTasPre]       == 50ULL   &&
               ph[P::kPhUpdateTiming] == 150ULL  &&
               ph[P::kPhTasPost]      == 30ULL   &&
               ph[P::kPhFrameHead]    == 370ULL  &&
               ph[P::kPhInput]        == 100ULL  &&
               ph[P::kPhSim]          == 5000ULL &&
               ph[P::kPhSortWindow]   == 20ULL   &&
               ph[P::kPhRenderTail]   == 4280ULL,
               "Test 51(1): exact phase breakdown mismatch");
        std::uint64_t sum = 0ULL;
        for (std::uint32_t i = 0U; i < P::kExactPhaseCount; ++i) sum += ph[i];
        EXPECT(sum == nextH0 - m.h0Enter, "Test 51(1): phase sum != total frame ticks");
    }

    // 2. Missing intermediate marks (e.g. sortMoveLine skipped & kb missing): back-filled cleanly, sum preserved
    {
        P::FrameMarks m{};
        m.h0Enter   = 2000ULL;
        m.origBegin = 2100ULL;
        m.origEnd   = 2300ULL;
        m.h0Exit    = 2400ULL;
        m.kbEnter   = 0ULL; // missing -> absorbed into frame_head
        m.inputExit = 2600ULL;
        // sortFirstEnter / sortLastExit both 0 -> absorbed into sim
        const std::uint64_t nextH0 = 5000ULL;
        std::uint64_t ph[P::kExactPhaseCount]{};
        const std::uint32_t miss = P::ComputeExactPhases(m, nextH0, ph);
        EXPECT(miss != P::kComputeInvalid && ((miss & (1U << 4U)) != 0U) &&
               ((miss & (1U << 6U)) != 0U) && ((miss & (1U << 7U)) != 0U),
               "Test 51(2): expected missing bits 4,6,7 (got 0x%X)", miss);
        EXPECT(ph[P::kPhFrameHead] == 200ULL && ph[P::kPhInput] == 0ULL &&
               ph[P::kPhSim] == 2400ULL && ph[P::kPhSortWindow] == 0ULL && ph[P::kPhRenderTail] == 0ULL,
               "Test 51(2): missing-mark absorption mismatch");
        std::uint64_t sum = 0ULL;
        for (std::uint32_t i = 0U; i < P::kExactPhaseCount; ++i) sum += ph[i];
        EXPECT(sum == nextH0 - m.h0Enter, "Test 51(2): sum invariant violated");
    }

    // 3. Invalid / non-monotonic frame rejected
    {
        P::FrameMarks m{};
        m.h0Enter = 5000ULL;
        std::uint64_t ph[P::kExactPhaseCount]{};
        EXPECT(P::ComputeExactPhases(m, 5000ULL, ph) == P::kComputeInvalid, "Test 51(3): equal nextH0 must be invalid");
        EXPECT(P::ComputeExactPhases(m, 4000ULL, ph) == P::kComputeInvalid, "Test 51(3): backwards nextH0 must be invalid");
        m.h0Enter = 0ULL;
        EXPECT(P::ComputeExactPhases(m, 6000ULL, ph) == P::kComputeInvalid, "Test 51(3): zero h0Enter must be invalid");
    }

    // 4. FrameAggregator: rolling ring wrap (>256 frames), percentiles, active/turbo, move lines, render wait
    {
        constexpr std::uint64_t kFreq = 10000000ULL; // 10 MHz (10000 ticks = 1 ms)
        P::FrameAggregator fa;
        fa.Reset(kFreq, 0ULL);

        // Push 300 frames: first 44 are slow (20 ms, will be evicted from 256-entry ring),
        // last 256 have frame time 1..256 * 100 us (0.1 ms .. 25.6 ms)
        std::uint64_t t = 0ULL;
        for (std::uint32_t f = 0U; f < 300U; ++f) {
            const std::uint64_t frameTicks = (f < 44U) ? 200000ULL : static_cast<std::uint64_t>(f - 43U) * 1000ULL;
            std::uint64_t ph[P::kExactPhaseCount]{};
            ph[P::kPhSim]        = (frameTicks * 6ULL) / 10ULL;
            ph[P::kPhRenderTail] = frameTicks - ph[P::kPhSim];
            P::FrameExtras ex{};
            ex.activeSim           = (f % 2U == 0U);
            ex.turbo               = true;
            ex.renderInfoValid     = true;
            ex.renderBusyAtStart   = (f % 4U == 0U);
            ex.gameRenderWaitMs    = 0.75f;
            ex.dispatchRenderTicks = 5000ULL; // 0.5 ms
            ex.dispatchRenderCalls = 1U;
            ex.lineCount           = 20U;
            ex.lineValidMask       = (1ULL << 3U) | (1ULL << 14U);
            ex.lineUs[3]           = 1200U;
            ex.lineUnits[3]        = 40U;
            ex.lineUs[14]          = 3500U;
            ex.lineUnits[14]       = 120U;
            t += frameTicks;
            fa.AddFrame(ph, 0U, ex, t);
        }
        // Invalid frame should increment InvalidFrames() only
        {
            std::uint64_t dummy[P::kExactPhaseCount]{};
            P::FrameExtras ex{};
            fa.AddFrame(dummy, P::kComputeInvalid, ex, t);
        }

        EXPECT(fa.Frames() == 300ULL && fa.ActiveFrames() == 150ULL && fa.TurboFrames() == 300ULL &&
               fa.InvalidFrames() == 1ULL && fa.RingFill() == P::FrameAggregator::kRing,
               "Test 51(4): aggregate frame counts mismatch");
        EXPECT(fa.RenderInfoFrames() == 300ULL && fa.RenderBusyStartFrames() == 75ULL &&
               std::fabs(fa.GameRenderWaitMsAvg() - 0.75) < 1e-4,
               "Test 51(4): render busy / wait stats mismatch");
        EXPECT(fa.LineFrames() == 150ULL && fa.LineValidFrames(14U) == 150ULL &&
               fa.LineUsMax(14U) == 3500U && fa.LineUsSum(3U) == 150ULL * 1200ULL,
               "Test 51(4): move-line aggregation mismatch");

        const P::FrameAggregator::Rolling roll = fa.ComputeRolling();
        EXPECT(roll.frames == 256U, "Test 51(4): rolling frame count must be 256");
        // Last 256 frames are 100, 200, ..., 25600 us -> avg = 12850 us, max = 25600 us, p50 ~ 12900 us, p95 ~ 24300 us
        EXPECT(std::fabs(roll.frameUsAvg - 12850.0) < 1.0 && roll.frameUsMax == 25600U &&
               roll.frameUsP50 >= 12800U && roll.frameUsP50 <= 12900U &&
               roll.frameUsP95 >= 24200U && roll.frameUsP95 <= 24400U &&
               roll.frameUsP99 >= 25300U && roll.frameUsP99 <= 25500U,
               "Test 51(4): rolling stats/percentiles mismatch (avg=%.1f p50=%u p95=%u p99=%u max=%u)",
               roll.frameUsAvg, roll.frameUsP50, roll.frameUsP95, roll.frameUsP99, roll.frameUsMax);

        // 5. SampleAggregator + Report formatting
        P::SampleAggregator sa;
        const int unitSite = P::FindStSite(0x01AF3B92U);
        const int rndSite  = P::FindStSite(0x01AF3E0DU);
        const int endSite  = P::FindStSite(0x01AF3E19U);
        const int unitL2   = P::FindLevel2SpecForSite(0x01AF3B92U);
        const int endL2    = P::FindLevel2SpecForSite(0x01AF3E19U);
        EXPECT(unitSite >= 0 && rndSite >= 0 && endSite >= 0 && unitL2 >= 0 && endL2 >= 0,
               "Test 51(5): key ST sites / level-2 specs missing");
        EXPECT(P::FindStSite(0x00001234U) == -1, "Test 51(5): non-site RVA must return -1");

        for (int i = 0; i < 60; ++i) {
            sa.AddSample(static_cast<std::size_t>(unitSite), (i % 2 == 0));
            sa.AddLevel2(static_cast<std::size_t>(unitL2), P::kRvaUnitMovePerLineRa);
            sa.AddLine((i < 40) ? 14 : 3);
        }
        for (int i = 0; i < 30; ++i) sa.AddSample(static_cast<std::size_t>(rndSite), false);
        for (int i = 0; i < 10; ++i) {
            sa.AddSample(static_cast<std::size_t>(endSite), true);
            sa.AddLevel2(static_cast<std::size_t>(endL2), (i < 7) ? 0x0229818FU : 0U);
        }
        // Test level-2 overflow into .other (> kL2Cap distinct RAs)
        for (std::uint32_t k = 0U; k < static_cast<std::uint32_t>(P::SampleAggregator::kL2Cap) + 5U; ++k) {
            sa.AddLevel2(static_cast<std::size_t>(endL2), 0x02290000U + k * 4U);
        }
        sa.AddLine(-1); // bad line index
        sa.AddLine(99); // out of range line index
        EXPECT(sa.Total() == 100ULL && sa.Busy(static_cast<std::size_t>(unitSite)) == 30ULL &&
               sa.Line(14U) == 40ULL && sa.Line(3U) == 20ULL && sa.LineBad() == 2ULL &&
               sa.Level2(static_cast<std::size_t>(endL2)).other == 7ULL,
               "Test 51(5): SampleAggregator counts/overflow mismatch");

        P::ReportOptions opt{};
        opt.header           = "test header";
        opt.slotResolved     = true;
        opt.level2OkCount    = static_cast<std::uint32_t>(P::kLevel2SpecCount);
        opt.lineL3Ok         = true;
        opt.samplerWallTicks = kFreq / 2ULL; // 500 ms
        opt.samplerPeriodUs  = 500U;
        opt.resolveCallee    = [](void*, std::uint32_t ra) noexcept -> std::uint32_t {
            return (ra == 0x0229818FU) ? 0x0229CBF0U : 0U;
        };
        const std::string rep = P::FormatReport(fa, sa, opt);
        EXPECT(rep.find("[A] EXACT phases") != std::string::npos &&
               rep.find("[B] MOVE LINES") != std::string::npos &&
               rep.find("[C] SAMPLER") != std::string::npos &&
               rep.find("sMhUnit::move") != std::string::npos &&
               rep.find("sMhRender::move") != std::string::npos &&
               rep.find("0x14229CBF0") != std::string::npos &&
               rep.find("ra (outside)") != std::string::npos &&
               rep.find("0x100000000") == std::string::npos &&
               rep.find("line 14") != std::string::npos,
               "Test 51(5): FormatReport missing expected sections/formatting");

        fa.Reset(kFreq, 1234ULL);
        sa.Reset();
        EXPECT(fa.Frames() == 0ULL && fa.RingFill() == 0U && sa.Total() == 0ULL,
               "Test 51(5): Reset did not clear state");
    }

    // 6. Verify kStSites sorted & unique, and byte-check ALL profiler RVAs/prologues against `text_1523.bin`
    {
        for (std::size_t i = 1U; i < P::kStSiteCount; ++i) {
            EXPECT(P::kStSites[i - 1U].raRva < P::kStSites[i].raRva,
                   "Test 51(6): kStSites not strictly sorted at index %zu", i);
        }
        const std::string textPath = GetTextBinPathFromEnv();
        if (textPath.empty()) {
            std::printf("  [SKIP] Test 51(6): MHW_TEXT_BIN not set -- skipping profiler RVA/prologue byte check.\n");
        } else {
        FILE* f = nullptr;
        EXPECT(fopen_s(&f, textPath.c_str(), "rb") == 0 && f != nullptr, "Test 51(6): open text_1523.bin");
        std::fseek(f, 0, SEEK_END);
        const long fileSize = std::ftell(f);
        std::rewind(f);
        constexpr std::uint32_t kTextRva = 0x00001000U;
        auto readAt = [&](std::uint32_t rva, std::uint8_t* dst, std::size_t len) -> bool {
            if (rva < kTextRva) return false;
            const long off = static_cast<long>(rva - kTextRva);
            if (off + static_cast<long>(len) > fileSize) return false;
            std::fseek(f, off, SEEK_SET);
            return std::fread(dst, 1U, len, f) == len;
        };

        // (a) Hook #0 call site inside sMhMain::move: E8 rel32 -> sMain::updateTiming, RA = kRvaHook0ReturnAddress
        std::uint8_t call5[5]{};
        EXPECT(readAt(P::kRvaMhMainCallUpdTiming, call5, 5U) && call5[0] == 0xE8U,
               "Test 51(6a): expected E8 at kRvaMhMainCallUpdTiming");
        std::int32_t rel = 0;
        std::memcpy(&rel, call5 + 1, 4U);
        EXPECT(static_cast<std::uint32_t>(static_cast<std::int32_t>(P::kRvaHook0ReturnAddress) + rel) ==
               tas::addr::kRvaMainUpdateTiming,
               "Test 51(6a): E8 target at 0x%X does not match kRvaMainUpdateTiming", P::kRvaMhMainCallUpdTiming);

        // (b) Every kStSites[i].raRva is preceded by a real call instruction (E8 rel32, FF 50 xx, or FF D2)
        for (std::size_t i = 0U; i < P::kStSiteCount; ++i) {
            const std::uint32_t ra = P::kStSites[i].raRva;
            std::uint8_t pre[5]{};
            EXPECT(readAt(ra - 5U, pre, 5U), "Test 51(6b): readAt failed for site %zu", i);
            const bool isRelCall = (pre[0] == 0xE8U);
            const bool isVcall   = (pre[2] == 0xFFU && pre[3] == 0x50U);
            const bool isCallRdx = (pre[3] == 0xFFU && pre[4] == 0xD2U);
            EXPECT(isRelCall || isVcall || isCallRdx,
                   "Test 51(6b): site %zu (%s) ra=0x%X not preceded by call (bytes %02X %02X %02X %02X %02X)",
                   i, P::kStSites[i].label, ra, pre[0], pre[1], pre[2], pre[3], pre[4]);
        }

        // (c) Every kLevel2Specs[i] prologue matches text_1523.bin byte-for-byte
        for (std::size_t i = 0U; i < P::kLevel2SpecCount; ++i) {
            const P::Level2Spec& s = P::kLevel2Specs[i];
            EXPECT(P::FindStSite(s.siteRaRva) >= 0, "Test 51(6c): level2[%zu] siteRaRva 0x%X not in kStSites", i, s.siteRaRva);
            EXPECT(s.protoLen > 0U && s.protoLen <= sizeof(s.proto), "Test 51(6c): bad protoLen at %zu", i);
            std::uint8_t disk[32]{};
            EXPECT(readAt(s.targetRva, disk, s.protoLen) && std::memcmp(disk, s.proto, s.protoLen) == 0,
                   "Test 51(6c): level2[%zu] targetRva=0x%X prologue mismatch against text_1523.bin", i, s.targetRva);
        }

        // (d) Move-line level-3 & game µs-store instruction verification
        static constexpr std::uint8_t kMoveLineProto[16] = {
            0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x70
        };
        static constexpr std::uint8_t kLeaRbp[5]      = { 0x48, 0x8D, 0x6C, 0x24, 0x30 };
        static constexpr std::uint8_t kIdxStore[4]    = { 0x48, 0x89, 0x45, 0x00 };
        static constexpr std::uint8_t kPerLineCall[3] = { 0xFF, 0x50, 0x48 };
        static constexpr std::uint8_t kUsStore[7]     = { 0x89, 0x84, 0x3E, 0xA8, 0x00, 0x00, 0x00 };
        std::uint8_t b[16]{};
        EXPECT(readAt(P::kRvaUnitMoveLine, b, 16U) && std::memcmp(b, kMoveLineProto, 16U) == 0,
               "Test 51(6d): moveLine prologue mismatch");
        EXPECT(readAt(P::kRvaUnitMoveLine + 0x10U, b, 5U) && std::memcmp(b, kLeaRbp, 5U) == 0,
               "Test 51(6d): moveLine lea rbp,[rsp+30h] mismatch");
        EXPECT(readAt(P::kRvaUnitMoveLineIdxStore, b, 4U) && std::memcmp(b, kIdxStore, 4U) == 0,
               "Test 51(6d): moveLine mov [rbp],rax mismatch");
        EXPECT(readAt(P::kRvaUnitMovePerLineCall, b, 3U) && std::memcmp(b, kPerLineCall, 3U) == 0,
               "Test 51(6d): sUnit::move per-line call [rax+48h] mismatch");
        EXPECT(readAt(P::kRvaUnitMoveLineUsStore, b, 7U) && std::memcmp(b, kUsStore, 7U) == 0,
               "Test 51(6d): moveLine mov [rsi+rdi+0A8h],eax (µs store) mismatch");

        std::fclose(f);
        }
    }

    // 7. Stack-bounds & underflow-safe guard (`PAGE_GUARD` protection)
    {
        constexpr std::uintptr_t kLimit = 0x0000001000004000ULL; // committed bottom (above PAGE_GUARD at 0x...3000)
        constexpr std::uintptr_t kBase  = 0x0000001000010000ULL; // StackBase (exclusive)
        EXPECT(P::IsAddrInStackBounds(kLimit, 8U, kLimit, kBase), "Test 51(7): StackLimit inclusive must pass");
        EXPECT(P::IsAddrInStackBounds(kBase - 8U, 8U, kLimit, kBase), "Test 51(7): StackBase-8 must pass");
        EXPECT(!P::IsAddrInStackBounds(kLimit - 8U, 8U, kLimit, kBase), "Test 51(7): PAGE_GUARD below StackLimit must fail");
        EXPECT(!P::IsAddrInStackBounds(kBase - 4U, 8U, kLimit, kBase), "Test 51(7): straddling StackBase must fail");
        EXPECT(!P::IsAddrInStackBounds(kBase, 8U, kLimit, kBase), "Test 51(7): StackBase exclusive must fail");
        EXPECT(!P::IsAddrInStackBounds(kLimit + 4U, 8U, kLimit, kBase), "Test 51(7): misaligned slot must fail");
        EXPECT(!P::IsAddrInStackBounds(kLimit, 8U, kBase, kLimit), "Test 51(7): inverted bounds must fail");
        EXPECT(!P::IsAddrInStackBounds(0x1000U, 8U, 0x0ULL, kBase), "Test 51(7): low/null StackLimit must fail");

        std::uintptr_t out = 0U;
        EXPECT(P::SafeSubInStackBounds(kLimit + 0x100U, 0x80U, 8U, kLimit, kBase, out) && out == kLimit + 0x80U,
               "Test 51(7): valid SafeSubInStackBounds failed");
        EXPECT(!P::SafeSubInStackBounds(kLimit + 0x40U, 0x80U, 8U, kLimit, kBase, out) && out == 0U,
               "Test 51(7): SafeSubInStackBounds crossing into PAGE_GUARD must fail");
        EXPECT(!P::SafeSubInStackBounds(0x40U, 0x80U, 8U, kLimit, kBase, out) && out == 0U,
               "Test 51(7): SafeSubInStackBounds integer underflow must fail");
    }

    // 8. Concurrent ProfStart / ProfStop / ProfDump / Shutdown lifecycle race & clean thread join
    {
        auto& eng = tas::TasEngine::Instance();
        eng.Shutdown();
        std::string msg;
        EXPECT(!eng.ProfStart(500U, &msg), "Test 51(8): ProfStart must fail when uninitialized");

        constexpr std::size_t kFakeExeSize = 0x05200000U;
        void* fakeExe = ::VirtualAlloc(nullptr, kFakeExeSize, MEM_RESERVE, PAGE_NOACCESS);
        EXPECT(fakeExe != nullptr, "Test 51(8): VirtualAlloc reserve failed");
        if (!fakeExe) return false;
        struct FreeExe51 {
            void* p;
            ~FreeExe51() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); }
        } freeExe51{ fakeExe };

        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
        const auto exeEnd  = exeBase + kFakeExeSize;
        auto commitPage = [&](std::uintptr_t va, DWORD prot) -> bool {
            return ::VirtualAlloc(reinterpret_cast<void*>(va & ~0xFFFULL), 4096U, MEM_COMMIT, prot) != nullptr;
        };
        struct SynthStub { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
        const SynthStub kStubs[tas::addr::kHookCount] = {
            { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
            { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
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
            EXPECT(commitPage(site, PAGE_EXECUTE_READWRITE), "Test 51(8): commit hook %zu", i);
            std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
            std::memcpy(reinterpret_cast<void*>(site + sp.patchLen), kStubs[i].epilogue, kStubs[i].epilogueLen);
        }

        const std::string rootDir = "build\\test_tas_engine_tmp";
        const std::string tasDir  = rootDir + "\\tas";
        ::CreateDirectoryA(rootDir.c_str(), nullptr);
        ::CreateDirectoryA(tasDir.c_str(), nullptr);

        MhwRngHostApi host{};
        host.apiVersion      = kMhwRngApiVersion;
        host.structSize      = sizeof(MhwRngHostApi);
        host.exeBase         = exeBase;
        host.exeEnd          = exeEnd;
        host.GetSubPluginDir = &Fake_GetSubPluginDir;
        host.Log             = &CaptureLog48;
        host.ChatPrint       = &Fake_ChatPrint;
        host.ChatPrintf      = &Fake_ChatPrintf;
        host.ChatPrintAsync  = &Fake_ChatPrintAsync;
        host.ChatPrintfAsync = &CaptureChatPrintfAsync48;
        EXPECT(eng.Init(&host, 51U), "Test 51(8): Init failed");

        std::atomic<bool> go{ false };
        std::thread tStart([&]() {
            while (!go.load(std::memory_order_acquire)) {}
            for (int i = 0; i < 8; ++i) {
                std::string m;
                (void)eng.ProfStart(200U, &m);
                ::Sleep(1);
            }
        });
        std::thread tStop([&]() {
            while (!go.load(std::memory_order_acquire)) {}
            for (int i = 0; i < 8; ++i) {
                std::string p, b;
                (void)eng.ProfStop(&p, &b);
                ::Sleep(1);
            }
        });
        go.store(true, std::memory_order_release);
        tStart.join();
        tStop.join();

        // Start cleanly, invoke Hook #0 a few times to exercise ProfOnFrameStart + NT_TIB stack bounds,
        // dump while ON, then race ProfStart against Shutdown() to prove zero UAF / leaked thread.
        EXPECT(eng.ProfStart(200U, &msg) && eng.IsProfEnabled(), "Test 51(8): ProfStart after concurrent start/stop");
        std::vector<std::uint8_t> fakeMain(0x400U, 0U);
        const auto callMain = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaMainUpdateTiming);
        for (int f = 0; f < 4; ++f) {
            callMain(reinterpret_cast<std::uintptr_t>(fakeMain.data()));
            ::Sleep(1);
        }
        std::string dumpPath, dumpBrief;
        EXPECT(eng.ProfDump(&dumpPath, &dumpBrief), "Test 51(8): ProfDump while ON");
        EXPECT(dumpPath.find("prof_last.txt") != std::string::npos, "Test 51(8): dumpPath mismatch");
        eng.ProfReset();

        std::atomic<bool> goShut{ false };
        std::thread tLateStart([&]() {
            while (!goShut.load(std::memory_order_acquire)) {}
            for (int i = 0; i < 12; ++i) {
                std::string m;
                (void)eng.ProfStart(200U, &m);
            }
        });
        goShut.store(true, std::memory_order_release);
        eng.Shutdown();
        tLateStart.join();

        EXPECT(!eng.IsProfEnabled(), "Test 51(8): profiler must be OFF after Shutdown");
        EXPECT(!eng.ProfStart(200U, &msg), "Test 51(8): ProfStart must be rejected after Shutdown");
        ::DeleteFileA(dumpPath.c_str());
    }

    std::printf("[PASS] Phase profiler aggregation, rolling percentiles, stack-bounds/lifecycle safety & all %zu ST sites + %zu level-2 frames verified against text_1523.bin!\n",
                P::kStSiteCount, P::kLevel2SpecCount);
    return true;
}

bool Test52_Parts1And2() {
    // 1. Patch P1 16B CAS apply, idempotency, live multi-threaded execution, and restore
    {
        void* page = ::VirtualAlloc(nullptr, 4096U, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        EXPECT(page != nullptr, "Test 52(1): VirtualAlloc failed");
        struct FreeP1 { void* p; ~FreeP1() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } fp1{ page };

        const auto site = reinterpret_cast<std::uintptr_t>(page);
        std::memcpy(page, tas::addr::kPatchP1OrigBytes, 16U);

        bool applied = false, already = false;
        EXPECT(tas::TasEngine::ApplyPatchP1ForTest(site, applied, already) && applied && !already,
               "Test 52(1): initial Patch P1 apply failed");
        EXPECT(std::memcmp(page, tas::addr::kPatchP1PatchedBytes, 16U) == 0,
               "Test 52(1): patched bytes mismatch");

        bool applied2 = false, already2 = false;
        EXPECT(tas::TasEngine::ApplyPatchP1ForTest(site, applied2, already2) && !applied2 && already2,
               "Test 52(1): idempotent Patch P1 check failed");

        // Live execution of patched `lock or [rcx+0x54], eax; ret` across 4 concurrent threads
        std::vector<std::uint8_t> fakeUnit(0x100U, 0U);
        auto fn = reinterpret_cast<void(__fastcall*)(void*, void*)>(site);
        std::uint8_t ctxBuf[4][0x160]{};
        for (int t = 0; t < 4; ++t) {
            *reinterpret_cast<std::uint16_t*>(ctxBuf[t] + 0x152U) = static_cast<std::uint16_t>(1U << t);
        }
        std::thread thrs[4];
        for (int t = 0; t < 4; ++t) {
            thrs[t] = std::thread([&, t]() {
                for (int k = 0; k < 2000; ++k) fn(fakeUnit.data(), ctxBuf[t]);
            });
        }
        for (int t = 0; t < 4; ++t) thrs[t].join();
        const std::uint32_t mask = *reinterpret_cast<const std::uint32_t*>(fakeUnit.data() + tas::addr::kOffUnitDrawnPassMask);
        EXPECT(mask == 0x0FU, "Test 52(1): expected drawnPassMask 0x0F, got 0x%X", mask);

        EXPECT(tas::TasEngine::RestorePatchP1ForTest(site), "Test 52(1): Patch P1 restore failed");
        EXPECT(std::memcmp(page, tas::addr::kPatchP1OrigBytes, 16U) == 0,
               "Test 52(1): restored bytes mismatch");

        // Non-matching bytes must fail cleanly without corrupting memory
        std::memset(page, 0x90, 16U);
        EXPECT(!tas::TasEngine::ApplyPatchP1ForTest(site, applied, already),
               "Test 52(1): mismatched bytes should fail apply");
    }

    // 2. Pure FfMtController truth table, clamping, parser, line whitelist, snow RVA exemption
    {
        tas::TasFfMtMode parsed = tas::TasFfMtMode::Off;
        EXPECT(tas::ParseFfMtMode("off", parsed) && parsed == tas::TasFfMtMode::Off, "Test 52(2): parse off");
        EXPECT(tas::ParseFfMtMode("tier1a", parsed) && parsed == tas::TasFfMtMode::Tier1a, "Test 52(2): parse tier1a");
        EXPECT(tas::ParseFfMtMode("on", parsed) && parsed == tas::TasFfMtMode::Tier1a, "Test 52(2): parse on");
        EXPECT(tas::ParseFfMtMode("tier1b", parsed) && parsed == tas::TasFfMtMode::Tier1b, "Test 52(2): parse tier1b");
        EXPECT(tas::ParseFfMtMode("all", parsed) && parsed == tas::TasFfMtMode::Tier1b, "Test 52(2): parse all");
        EXPECT(!tas::ParseFfMtMode("bogus", parsed), "Test 52(2): bogus parse should fail");

        EXPECT(tas::ClampFfMtRequestedThreads(0U) == 0U, "Test 52(2): clamp 0");
        EXPECT(tas::ClampFfMtRequestedThreads(1U) == 2U, "Test 52(2): clamp 1->2");
        EXPECT(tas::ClampFfMtRequestedThreads(6U) == 6U, "Test 52(2): clamp 6");
        EXPECT(tas::ClampFfMtRequestedThreads(99U) == 15U, "Test 52(2): clamp 99->15");

        EXPECT(tas::ComputeFfMtEffectiveThreads(0U, 15U) == 8U, "Test 52(2): eff auto/15 must cap at 8");
        EXPECT(tas::ComputeFfMtEffectiveThreads(0U, 6U) == 6U, "Test 52(2): eff auto/6");
        EXPECT(tas::ComputeFfMtEffectiveThreads(12U, 15U) == 12U, "Test 52(2): eff manual 12/15");
        EXPECT(tas::ComputeFfMtEffectiveThreads(4U, 15U) == 4U, "Test 52(2): eff 4/15");
        EXPECT(tas::ComputeFfMtEffectiveThreads(12U, 8U) == 8U, "Test 52(2): eff 12/8");
        EXPECT(tas::ComputeFfMtEffectiveThreads(0U, 1U) == 1U, "Test 52(2): eff auto/1");
        EXPECT(tas::ComputeFfMtEffectiveThreads(4U, 1U) == 1U, "Test 52(2): eff 4/1");
        static_assert(tas::kFfMtMaxUmbraThreads == 4U, "Test 52(2): sUmbra worker pool max must be 4");

        // Hook #14 (UnitV50) removed in v1.0.0; kFfMtScopeCount excludes it.

        for (std::uint32_t rva : tas::kFfMtExemptSnowRngRvas) {
            EXPECT(tas::IsFfMtExemptSnowRngRva(rva), "Test 52(2): snow RVA 0x%X should be exempt", rva);
        }
        EXPECT(!tas::IsFfMtExemptSnowRngRva(0U) && !tas::IsFfMtExemptSnowRngRva(0x012DF4E9U),
               "Test 52(2): non-snow RVA must not be exempt");

        // Dynamic Hook #15 (`cGUIObjEffect::vft+0x78 @ 0x00B964A0`) Render-only VFX exemption:
        // strictly requires `guiObjEffectDrawDepth > 0 && scopeMask == Render && IsFfMtMtRandomSrc(src)` (1..6).
        const std::uint32_t kRenderMask   = tas::FfMtScopeBit(tas::kFfMtScopeRenderMove);
        const std::uint32_t kSceneMask    = tas::FfMtScopeBit(tas::kFfMtScopeSceneMove);
        const std::uint32_t kUmbraShMask  = tas::FfMtScopeBit(tas::kFfMtScopeUmbraShadow);
        const std::uint32_t kUmbraCamMask = tas::FfMtScopeBit(tas::kFfMtScopeUmbraCamera);
        const std::uint32_t kSpeedMask    = tas::FfMtScopeBit(tas::kFfMtScopeSpeedTree);
        const std::uint32_t kMultiMask    = kRenderMask | kSceneMask;
        EXPECT(!tas::IsFfMtMtRandomSrc(0U), "Test 52(2): src=0 (Unknown) must not be MtRandom");
        for (std::uint32_t src = 1U; src <= 6U; ++src) {
            EXPECT(tas::IsFfMtMtRandomSrc(src), "Test 52(2): src=%u must be MtRandom", src);
            EXPECT(tas::IsFfMtExemptGuiEffectVfxRng(src, kRenderMask, 1U) &&
                   tas::IsFfMtExemptGuiEffectVfxRng(src, kRenderMask, 2U),
                   "Test 52(2): src=%u inside Hook #15 + Render must be exempt", src);
            EXPECT(!tas::IsFfMtExemptGuiEffectVfxRng(src, kRenderMask, 0U),
                   "Test 52(2): src=%u with guiObjEffectDrawDepth==0 must NOT be exempt", src);
            EXPECT(!tas::IsFfMtExemptGuiEffectVfxRng(src, 0U, 1U) &&
                   !tas::IsFfMtExemptGuiEffectVfxRng(src, kSceneMask, 1U) &&
                   !tas::IsFfMtExemptGuiEffectVfxRng(src, kUmbraShMask, 1U) &&
                   !tas::IsFfMtExemptGuiEffectVfxRng(src, kUmbraCamMask, 1U) &&
                   !tas::IsFfMtExemptGuiEffectVfxRng(src, kSpeedMask, 1U) &&
                   !tas::IsFfMtExemptGuiEffectVfxRng(src, kMultiMask, 1U),
                   "Test 52(2): src=%u outside pure Render scope must NOT be exempt even when depth>0", src);
        }
        for (std::uint32_t nonMt : { 0U, 7U, 8U, 9U, 10U, 11U, 99U }) {
            EXPECT(!tas::IsFfMtMtRandomSrc(nonMt) &&
                   !tas::IsFfMtExemptGuiEffectVfxRng(nonMt, kRenderMask, 1U),
                   "Test 52(2): non-MtRandom src=%u must NEVER be exempt even inside Hook #15 + Render", nonMt);
        }

        tas::FfMtController ctrl;
        ctrl.NoteExemptVfxHit();
        EXPECT(ctrl.ExemptVfxHits() == 1ULL && ctrl.Snapshot().exemptVfxHits == 1ULL,
               "Test 52(2): exemptVfxHits increment");
        ctrl.ResetCounters();
        EXPECT(ctrl.ExemptVfxHits() == 0ULL && ctrl.Snapshot().exemptVfxHits == 0ULL,
               "Test 52(2): ResetCounters must clear exemptVfxHits");
        EXPECT(ctrl.ConfigMode() == tas::TasFfMtMode::Tier1a, "Test 52(2): default mode must be Tier1a");
        tas::FfMtTickInput okIn{};
        okIn.mode             = tas::TasFfMtMode::Tier1a;
        okIn.requestedThreads = 0U;
        okIn.availableThreads = 12U;
        okIn.liveWorkers      = 11U;
        okIn.threadsCreated   = true;
        okIn.turboActive      = true;
        okIn.modeAllowsMt     = true;
        okIn.isActiveSimTick  = true;
        EXPECT(ctrl.EvaluateTick(okIn) && ctrl.IsActive() && ctrl.EffectiveThreads() == 8U &&
               ctrl.LiveWorkers() == 11U && ctrl.MaxEffThreads() == 8U &&
               ctrl.GateBlockedReason() == tas::FfMtBlockReason::None &&
               ctrl.TurboBlockedReason() == tas::FfMtBlockReason::None,
               "Test 52(2): all-true auto gate should activate capped at 8T with clean diagnostics");
        EXPECT(ctrl.AllowsTier1a() && !ctrl.AllowsTier1b(), "Test 52(2): Tier1a vs Tier1b");
        EXPECT(ctrl.AllowsRenderMove(true) && !ctrl.AllowsRenderMove(false),
               "Test 52(2): RenderMove requires Patch P1");

        // Flip every single gate condition individually -> MUST deactivate with exact gateBlockedReason
        auto checkOff = [&](tas::FfMtTickInput mod, tas::FfMtBlockReason expectReason, const char* why) -> bool {
            const bool act = ctrl.EvaluateTick(mod);
            EXPECT(!act && !ctrl.IsActive() && ctrl.EffectiveThreads() == 1U &&
                   ctrl.GateBlockedReason() == expectReason,
                   "Test 52(2): gate must be OFF (%s, got %s) when %s",
                   tas::FfMtBlockReasonName(expectReason),
                   tas::FfMtBlockReasonName(ctrl.GateBlockedReason()), why);
            return true;
        };
        { auto x = okIn; x.mode = tas::TasFfMtMode::Off;         if (!checkOff(x, tas::FfMtBlockReason::ModeOff,           "mode==Off")) return false; }
        { auto x = okIn; x.tripwireTripped = true;               if (!checkOff(x, tas::FfMtBlockReason::Tripwire,          "tripwireTripped")) return false; }
        { auto x = okIn; x.threadsCreated = false;               if (!checkOff(x, tas::FfMtBlockReason::ThreadsNotCreated, "!threadsCreated")) return false; }
        { auto x = okIn; x.availableThreads = 1U; x.liveWorkers = 0U; if (!checkOff(x, tas::FfMtBlockReason::NoLiveWorkers, "liveWorkers==0")) return false; }
        { auto x = okIn; x.availableThreads = 1U; x.liveWorkers = 4U; if (!checkOff(x, tas::FfMtBlockReason::EffectiveLt2,  "avail<2")) return false; }
        { auto x = okIn; x.modeAllowsMt = false;                 if (!checkOff(x, tas::FfMtBlockReason::ModeDisallowed,    "!modeAllowsMt")) return false; }
        { auto x = okIn; x.isRestartOrLoad = true;               if (!checkOff(x, tas::FfMtBlockReason::RestartOrLoad,     "isRestartOrLoad")) return false; }
        { auto x = okIn; x.isPaused = true;                      if (!checkOff(x, tas::FfMtBlockReason::Paused,            "isPaused")) return false; }
        { auto x = okIn; x.turboActive = false;                  if (!checkOff(x, tas::FfMtBlockReason::NotTurbo,          "!turboActive")) return false; }
        { auto x = okIn; x.isActiveSimTick = false;              if (!checkOff(x, tas::FfMtBlockReason::NotActiveSimTick,  "!isActiveSimTick")) return false; }
        { auto x = okIn; x.pendingAutoPause = true;              if (!checkOff(x, tas::FfMtBlockReason::PendingAutoPause,    "pendingAutoPause")) return false; }
        { auto x = okIn; x.approachingStop = true;               if (!checkOff(x, tas::FfMtBlockReason::ApproachingStop,     "approachingStop")) return false; }
        { auto x = okIn; x.observerArmed = false;                if (!checkOff(x, tas::FfMtBlockReason::ObserverUnavailable, "!observerArmed")) return false; }
    }

    return true;
}

bool Test52_CheckProfAndIniPersistence(tas::TasEngine& eng,
                                       MhwRngHostApi& host,
                                       std::uintptr_t exeBase,
                                       const std::string& tasDir,
                                       const std::string& iniPath) {
    const auto callMain = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + tas::addr::kRvaMainUpdateTiming);
        // Verify full FF-MT diagnostics snapshot & prof_last.txt emission (liveWorkers, maxEffThreads,
        // scopeHits[Render/UmbraSh/UmbraCam/Scene/SpeedTree/UnitV50], gateBlockedReason)
        {
            const tas::FfMtStatusSnapshot snap = eng.GetFfMtStatusSnapshot();
            EXPECT(snap.liveWorkers == 11U && snap.maxEffThreads == 12U &&
                   snap.scopeEntries[tas::kFfMtScopeRenderMove]    >= 1ULL &&
                   snap.scopeEntries[tas::kFfMtScopeUmbraShadow]   >= 1ULL &&
                   snap.scopeEntries[tas::kFfMtScopeUmbraCamera]   >= 1ULL &&
                   snap.scopeEntries[tas::kFfMtScopeSceneMove]     >= 1ULL &&
                   snap.scopeEntries[tas::kFfMtScopeSpeedTree]     >= 1ULL,
                   "Test 52(3): expected non-zero FF-MT scopeHits on 5 active scopes");

            std::string dumpPath, dumpBrief;
            EXPECT(eng.ProfDump(&dumpPath, &dumpBrief), "Test 52(3): ProfDump failed");
            std::FILE* pf = nullptr;
            EXPECT(::fopen_s(&pf, dumpPath.c_str(), "rb") == 0 && pf != nullptr,
                   "Test 52(3): could not read prof_last.txt");
            std::string profTxt;
            if (pf) {
                char tmp[1024];
                std::size_t nr = 0U;
                while ((nr = std::fread(tmp, 1U, sizeof(tmp), pf)) > 0U) {
                    profTxt.append(tmp, nr);
                }
                std::fclose(pf);
            }
            EXPECT(profTxt.find("ff_mt_diag:") != std::string::npos &&
                   profTxt.find("liveWorkers=11") != std::string::npos &&
                   profTxt.find("maxEffThreads=12") != std::string::npos &&
                   profTxt.find("gateBlockedReason=none") != std::string::npos &&
                   profTxt.find("snowExempt=1,vfxExempt=6") != std::string::npos &&
                   profTxt.find("scopeHits[Render=") != std::string::npos &&
                   profTxt.find(",UmbraSh=") != std::string::npos &&
                   profTxt.find(",UmbraCam=") != std::string::npos &&
                   profTxt.find(",Scene=") != std::string::npos &&
                   profTxt.find(",SpeedTree=") != std::string::npos,
                   "Test 52(3): prof_last.txt missing required FF-MT diagnostics fields!");
            ::DeleteFileA(dumpPath.c_str());
        }

        // Verify `ffmt off` disarms GlobalObserver immediately on next tick, then restore Tier1b/6 for INI persistence!
        EXPECT(eng.SetFfMtConfig(tas::TasFfMtMode::Off, false, 0U), "Test 52(3): SetFfMtConfig Off");
        callMain(g_t52.fakeMain);
        EXPECT(!eng.IsFfMtActive() && !eng.IsFfMtObserverRegistered() &&
               g_t52.obsUnregCount == g_t52.obsRegCount && g_t52.regObsFn == nullptr,
               "Test 52(3): ffmt off must disarm GlobalObserver immediately");
        EXPECT(eng.SetFfMtConfig(tas::TasFfMtMode::Tier1b, true, 6U), "Test 52(3): restore Tier1b/6");
        callMain(g_t52.fakeMain);
        EXPECT(eng.IsFfMtActive() && eng.IsFfMtObserverRegistered() &&
               g_t52.obsRegCount == g_t52.obsUnregCount + 1U && g_t52.regObsFn != nullptr,
               "Test 52(3): restoring Tier1b/6 must re-arm GlobalObserver");

        // Main-thread Shutdown -> safely restores Patch P1 & unregisters active GlobalObserver
        const std::uint32_t unregBeforeShut52 = g_t52.obsUnregCount;
        eng.Shutdown();
        EXPECT(g_t52.obsUnregCount == unregBeforeShut52 + 1U &&
               g_t52.obsUnregCount == g_t52.obsRegCount &&
               g_t52.regObsFn == nullptr && !eng.IsFfMtObserverRegistered(),
               "Test 52(3): GlobalObserver not unregistered on Shutdown");
        EXPECT(std::memcmp(reinterpret_cast<const void*>(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask),
                           tas::addr::kPatchP1OrigBytes, 16U) == 0,
               "Test 52(3): Patch P1 not restored on main-thread Shutdown");

        // Re-init -> verifies INI persistence of ff_mt_mode=tier1b & ff_mt_threads=6,
        // verifies re-Init + Idle tick keep GlobalObserver unregistered,
        // AND verifies off-main-thread Shutdown leaves Patch P1 intact (avoids live RIP=+0x0B -> int3)!
        const std::uint32_t regBeforeReinit52 = g_t52.obsRegCount;
        EXPECT(eng.Init(&host, 52U), "Test 52(3): re-Init for INI check failed");
        EXPECT(eng.GetFfMtMode() == tas::TasFfMtMode::Tier1b && eng.GetFfMtRequestedThreads() == 6U,
               "Test 52(3): INI persistence failed (mode=%s, threads=%u)",
               tas::FfMtModeName(eng.GetFfMtMode()), eng.GetFfMtRequestedThreads());
        callMain(g_t52.fakeMain);
        EXPECT(g_t52.obsRegCount == regBeforeReinit52 && !eng.IsFfMtObserverRegistered(),
               "Test 52(3): re-Init + Idle tick must NOT register GlobalObserver");
        EXPECT(eng.IsPatchP1Active(), "Test 52(3): Patch P1 should apply on main thread after re-Init");
        std::thread offMainShut([&]() { eng.Shutdown(); });
        offMainShut.join();
        EXPECT(std::memcmp(reinterpret_cast<const void*>(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask),
                           tas::addr::kPatchP1PatchedBytes, 16U) == 0,
               "Test 52(3): off-main-thread Shutdown MUST leave Patch P1 intact!");
        EXPECT(tas::TasEngine::RestorePatchP1ForTest(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask),
               "Test 52(3): cleanup RestorePatchP1ForTest failed");

        // Cleanup temporary tape & INI
        ::DeleteFileA(iniPath.c_str());
        ::DeleteFileA((tasDir + "\\t52_tape.mtas").c_str());
        ::DeleteFileA((tasDir + "\\t52_tape.fp.bin").c_str());
    return true;
}
