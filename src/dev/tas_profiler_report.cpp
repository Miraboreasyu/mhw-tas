#include "tas_config_macros.h"

#if TAS_DEV_TOOLS

#include "dev/tas_profiler_agg.h"

#include <cstdio>

namespace tas::prof {

namespace {

inline void AppendLine(std::string& out, const char* s) {
    out += s;
    out += '\n';
}

inline void CopyDtiTruncated(char* dst, std::size_t dstCap, const char* src) noexcept {
    std::size_t n = 0U;
    while (n + 1U < dstCap && src[n] != '\0') {
        dst[n] = src[n];
        ++n;
    }
    dst[n] = '\0';
}

} // namespace

void MoveLineCensusLine::AddClass(const char* dtiName) noexcept {
    const char* safe = (dtiName && dtiName[0] != '\0') ? dtiName : "(unknown)";
    for (std::uint32_t i = 0U; i < used; ++i) {
        if (std::strncmp(entries[i].name, safe, sizeof(entries[i].name) - 1U) == 0) {
            ++entries[i].count;
            return;
        }
    }
    if (used < kCap) {
        CopyDtiTruncated(entries[used].name, sizeof(entries[used].name), safe);
        entries[used].count = 1U;
        ++used;
        return;
    }
    ++otherUnits;
}

void MoveLineCensusLine::AddRejectedComp(const char* dtiName) noexcept {
    const char* safe = (dtiName && dtiName[0] != '\0') ? dtiName : "(unknown)";
    for (std::uint32_t i = 0U; i < rejectedCompUsed; ++i) {
        if (std::strncmp(rejectedComps[i].name, safe, sizeof(rejectedComps[i].name) - 1U) == 0) {
            ++rejectedComps[i].count;
            return;
        }
    }
    if (rejectedCompUsed < kRejCompCap) {
        CopyDtiTruncated(rejectedComps[rejectedCompUsed].name, sizeof(rejectedComps[rejectedCompUsed].name), safe);
        rejectedComps[rejectedCompUsed].count = 1U;
        ++rejectedCompUsed;
        return;
    }
    ++rejectedCompOther;
}

std::vector<MoveLineDtiEntry> MoveLineCensusLine::Sorted() const {
    std::vector<MoveLineDtiEntry> v(entries, entries + used);
    std::sort(v.begin(), v.end(), [](const MoveLineDtiEntry& a, const MoveLineDtiEntry& b) {
        if (a.count != b.count) return a.count > b.count;
        return std::strcmp(a.name, b.name) < 0;
    });
    return v;
}

std::vector<MoveLineDtiEntry> MoveLineCensusLine::SortedRejectedComps() const {
    std::vector<MoveLineDtiEntry> v(rejectedComps, rejectedComps + rejectedCompUsed);
    std::sort(v.begin(), v.end(), [](const MoveLineDtiEntry& a, const MoveLineDtiEntry& b) {
        if (a.count != b.count) return a.count > b.count;
        return std::strcmp(a.name, b.name) < 0;
    });
    return v;
}

void MoveLineClassProfile::AddUnit(const char* dtiName, std::uint64_t ticks) noexcept {
    ++totalUnits;
    const char* safe = (dtiName && dtiName[0] != '\0') ? dtiName : "(unknown)";
    for (std::uint32_t i = 0U; i < used; ++i) {
        if (std::strncmp(entries[i].name, safe, sizeof(entries[i].name) - 1U) == 0) {
            ++entries[i].count;
            entries[i].totalTicks += ticks;
            if (ticks > entries[i].maxTicks) entries[i].maxTicks = ticks;
            return;
        }
    }
    if (used < kCap) {
        CopyDtiTruncated(entries[used].name, sizeof(entries[used].name), safe);
        entries[used].count      = 1U;
        entries[used].totalTicks = ticks;
        entries[used].maxTicks   = ticks;
        ++used;
        return;
    }
    ++otherUnits;
    otherTicks += ticks;
}

std::vector<MoveLineClassTimingEntry> MoveLineClassProfile::Sorted() const {
    std::vector<MoveLineClassTimingEntry> v(entries, entries + used);
    std::sort(v.begin(), v.end(), [](const MoveLineClassTimingEntry& a, const MoveLineClassTimingEntry& b) {
        if (a.totalTicks != b.totalTicks) return a.totalTicks > b.totalTicks;
        if (a.count != b.count) return a.count > b.count;
        return std::strcmp(a.name, b.name) < 0;
    });
    return v;
}

std::string FormatClassProfileReport(const MoveLineClassProfile& p, std::string* outBrief) {
    std::string out;
    out.reserve(4096U);
    char buf[512];

    const double lineMs = p.TicksToUs(p.lineTotalTicks) / 1000.0;
    std::uint64_t sumTicks = p.otherTicks;
    for (std::uint32_t i = 0U; i < p.used; ++i) sumTicks += p.entries[i].totalTicks;
    const double sumMs = p.TicksToUs(sumTicks) / 1000.0;

    std::snprintf(buf, sizeof(buf),
                  "=== rng_tas 1-shot MoveLine %u per-class CPU profile (mode=%s, units=%u, classes=%u%s) ===\n"
                  "line_total=%.3f ms | sum_classes=%.3f ms\n"
                  "  %-40s %6s %9s %7s %9s %9s\n",
                  static_cast<unsigned>(p.lineIdx),
                  p.qpcMode ? "qpc" : "cUnit+0x28",
                  static_cast<unsigned>(p.totalUnits),
                  static_cast<unsigned>(p.used),
                  p.truncated ? ", TRUNCATED" : "",
                  lineMs, sumMs,
                  "DTI Class", "Units", "Total(ms)", "Share%", "Avg(us)", "Max(us)");
    out += buf;

    const std::vector<MoveLineClassTimingEntry> sorted = p.Sorted();
    std::string brief;
    std::snprintf(buf, sizeof(buf), "L%u(%s,%uu,%.3fms)",
                  static_cast<unsigned>(p.lineIdx),
                  p.qpcMode ? "qpc" : "u28",
                  static_cast<unsigned>(p.totalUnits),
                  lineMs);
    brief = buf;

    const double denomUs = (sumTicks > 0ULL) ? p.TicksToUs(sumTicks) : 0.0;
    for (std::size_t i = 0U; i < sorted.size(); ++i) {
        const MoveLineClassTimingEntry& e = sorted[i];
        const double totUs = p.TicksToUs(e.totalTicks);
        const double maxUs = p.TicksToUs(e.maxTicks);
        const double avgUs = (e.count > 0U) ? (totUs / static_cast<double>(e.count)) : 0.0;
        const double pct   = (denomUs > 0.0) ? (100.0 * totUs / denomUs) : 0.0;
        std::snprintf(buf, sizeof(buf), "  %-40s %6u %9.3f %6.1f%% %9.2f %9.2f\n",
                      e.name, static_cast<unsigned>(e.count), totUs / 1000.0, pct, avgUs, maxUs);
        out += buf;
        if (i < 4U) {
            std::snprintf(buf, sizeof(buf), " %s:%ux/%.3fms(%.0f%%)",
                          e.name, static_cast<unsigned>(e.count), totUs / 1000.0, pct);
            brief += buf;
        }
    }
    if (p.otherUnits > 0U) {
        const double totUs = p.TicksToUs(p.otherTicks);
        const double avgUs = totUs / static_cast<double>(p.otherUnits);
        const double pct   = (denomUs > 0.0) ? (100.0 * totUs / denomUs) : 0.0;
        std::snprintf(buf, sizeof(buf), "  %-40s %6u %9.3f %6.1f%% %9.2f %9s\n",
                      "(other classes)", static_cast<unsigned>(p.otherUnits), totUs / 1000.0, pct, avgUs, "-");
        out += buf;
    }
    if (outBrief) *outBrief = brief;
    return out;
}

std::string FormatReport(const FrameAggregator& fa,
                         const SampleAggregator& sa,
                         const ReportOptions& opt) {
    std::string out;
    out.reserve(16384U);
    char buf[512];

    AppendLine(out, "=== rng_tas phase profiler (MHW:I 15.23, ST main thread) ===");
    if (opt.header && opt.header[0]) AppendLine(out, opt.header);
    if (opt.ffMtDiag && opt.ffMtDiag[0]) AppendLine(out, opt.ffMtDiag);

    const double wallMs   = fa.TicksToMs(fa.WallTicks());
    const double frames   = static_cast<double>(fa.Frames());
    const double avgFrame = (fa.Frames() > 0ULL) ? fa.TicksToMs(fa.FrameTicks()) / frames : 0.0;
    const double loopFps  = (wallMs > 0.0) ? frames * 1000.0 / wallMs : 0.0;
    const double simFps   = (wallMs > 0.0) ? static_cast<double>(fa.ActiveFrames()) * 1000.0 / wallMs : 0.0;
    std::snprintf(buf, sizeof(buf),
                  "window %.2f s | frames %llu (active sim %llu, turbo %llu, invalid %llu) | loop FPS %.1f | sim FPS %.1f",
                  wallMs / 1000.0,
                  static_cast<unsigned long long>(fa.Frames()),
                  static_cast<unsigned long long>(fa.ActiveFrames()),
                  static_cast<unsigned long long>(fa.TurboFrames()),
                  static_cast<unsigned long long>(fa.InvalidFrames()),
                  loopFps, simFps);
    AppendLine(out, buf);
    std::snprintf(buf, sizeof(buf), "frame ms: avg %.3f | min %.3f | max %.3f",
                  avgFrame, fa.TicksToMs(fa.FrameTicksMin()), fa.TicksToMs(fa.FrameTicksMax()));
    AppendLine(out, buf);
    const FrameAggregator::Rolling roll = fa.ComputeRolling();
    if (roll.frames > 0U) {
        std::snprintf(buf, sizeof(buf), "rolling last %u frames: avg %.3f ms (%.1f FPS) | p50 %.3f | p95 %.3f | p99 %.3f | max %.3f ms",
                      roll.frames, roll.frameUsAvg / 1000.0,
                      (roll.frameUsAvg > 0.0) ? 1.0e6 / roll.frameUsAvg : 0.0,
                      roll.frameUsP50 / 1000.0, roll.frameUsP95 / 1000.0, roll.frameUsP99 / 1000.0, roll.frameUsMax / 1000.0);
        AppendLine(out, buf);
    }

    AppendLine(out, "");
    AppendLine(out, "[A] EXACT phases (QPC inside existing hooks; ms/frame | % of frame | rolling ms | description)");
    for (std::uint32_t i = 0U; i < kExactPhaseCount; ++i) {
        const double ms  = (fa.Frames() > 0ULL) ? fa.TicksToMs(fa.PhaseTicks(i)) / frames : 0.0;
        const double pct = (fa.FrameTicks() > 0ULL) ? 100.0 * static_cast<double>(fa.PhaseTicks(i)) / static_cast<double>(fa.FrameTicks()) : 0.0;
        std::snprintf(buf, sizeof(buf), "  %-12s %8.3f ms %6.2f%%  roll %8.3f  %s%s",
                      ExactPhaseName(i), ms, pct, (roll.frames > 0U) ? roll.phaseUsAvg[i] / 1000.0 : 0.0,
                      ExactPhaseDesc(i),
                      (i > 0U && fa.MissingCount(i) > 0ULL) ? "  [start mark missing in some frames]" : "");
        AppendLine(out, buf);
    }
    {
        std::string miss;
        for (std::uint32_t i = 1U; i < kExactPhaseCount; ++i) {
            if (fa.MissingCount(i) == 0ULL) continue;
            std::snprintf(buf, sizeof(buf), " %s=%llu", ExactPhaseName(i), static_cast<unsigned long long>(fa.MissingCount(i)));
            miss += buf;
        }
        if (!miss.empty()) {
            AppendLine(out, ("  missing start marks (time absorbed by previous phase):" + miss).c_str());
        }
    }
    if (fa.Frames() > 0ULL) {
        std::snprintf(buf, sizeof(buf),
                      "  inside sim: PlCmdCtrl::update %.3f ms | uMhCamera::move %.3f ms | consumeContacts %.3f ms (%.1f calls/frame) | sortMoveLine calls/frame %.1f",
                      fa.TicksToMs(fa.PlCmdTicks()) / frames, fa.TicksToMs(fa.CamMoveTicks()) / frames,
                      fa.TicksToMs(fa.ContactsTicks()) / frames, static_cast<double>(fa.ContactsCalls()) / frames,
                      static_cast<double>(fa.SortCalls()) / frames);
        AppendLine(out, buf);
        std::snprintf(buf, sizeof(buf),
                      "  RenderingThread: dispatchRenderWorkers busy %.3f ms/frame (%.1f%% of frame, %.2f calls/frame) | main-thread sync dispatch %.3f ms/frame (%.2f calls/frame)",
                      fa.TicksToMs(fa.DispatchRenderTicks()) / frames,
                      (fa.FrameTicks() > 0ULL) ? 100.0 * static_cast<double>(fa.DispatchRenderTicks()) / static_cast<double>(fa.FrameTicks()) : 0.0,
                      static_cast<double>(fa.DispatchRenderCalls()) / frames,
                      fa.TicksToMs(fa.DispatchMainTicks()) / frames,
                      static_cast<double>(fa.DispatchMainCalls()) / frames);
        AppendLine(out, buf);
        std::snprintf(buf, sizeof(buf),
                      "  mRenderingBusy(+0x90) at frame start: %.1f%% of %llu frames | game wait-on-RenderingThread (+0x1F5C8) avg %.3f ms over %llu frames",
                      (fa.RenderInfoFrames() > 0ULL) ? 100.0 * static_cast<double>(fa.RenderBusyStartFrames()) / static_cast<double>(fa.RenderInfoFrames()) : 0.0,
                      static_cast<unsigned long long>(fa.RenderInfoFrames()),
                      fa.GameRenderWaitMsAvg(),
                      static_cast<unsigned long long>(fa.GameRenderWaitFrames()));
        AppendLine(out, buf);
    }

    AppendLine(out, "");
    std::snprintf(buf, sizeof(buf),
                  "[B] MOVE LINES (game-measured QPC us at sMhUnit+0x38+i*0xF8+0x70; %llu active frames)",
                  static_cast<unsigned long long>(fa.LineFrames()));
    AppendLine(out, buf);
    {
        struct LineRow { std::uint32_t idx; double msAvg; double msPerFrame; double units; double maxMs; };
        std::vector<LineRow> rows;
        double totalPerFrame = 0.0;
        const double lf = static_cast<double>(fa.LineFrames());
        for (std::uint32_t i = 0U; i < fa.MaxLineCount(); ++i) {
            if (fa.LineValidFrames(i) == 0ULL || lf <= 0.0) continue;
            const double vf = static_cast<double>(fa.LineValidFrames(i));
            LineRow r{};
            r.idx        = i;
            r.msAvg      = static_cast<double>(fa.LineUsSum(i)) / vf / 1000.0;
            r.msPerFrame = static_cast<double>(fa.LineUsSum(i)) / lf / 1000.0;
            r.units      = static_cast<double>(fa.LineUnitsSum(i)) / vf;
            r.maxMs      = fa.LineUsMax(i) / 1000.0;
            totalPerFrame += r.msPerFrame;
            rows.push_back(r);
        }
        std::sort(rows.begin(), rows.end(), [](const LineRow& a, const LineRow& b) { return a.msPerFrame > b.msPerFrame; });
        const double activeAvgFrame = (fa.ActiveFrames() > 0ULL) ? fa.TicksToMs(fa.FrameTicksActive()) / static_cast<double>(fa.ActiveFrames()) : 0.0;
        std::snprintf(buf, sizeof(buf), "  total of all lines: %.3f ms/frame (%.1f%% of active frame %.3f ms)",
                      totalPerFrame, (activeAvgFrame > 0.0) ? 100.0 * totalPerFrame / activeAvgFrame : 0.0, activeAvgFrame);
        AppendLine(out, buf);
        for (const LineRow& r : rows) {
            if (r.msPerFrame < 0.0005) continue;
            const std::uint64_t sl = sa.Line(r.idx);
            const double sampPct = (sa.LineTotal() > 0ULL) ? 100.0 * static_cast<double>(sl) / static_cast<double>(sa.LineTotal()) : 0.0;
            std::snprintf(buf, sizeof(buf), "  line %2u  %8.3f ms/frame %6.2f%%  (avg %.3f ms, max %.3f, units %.1f) | sampler %.1f%%",
                          r.idx, r.msPerFrame, (activeAvgFrame > 0.0) ? 100.0 * r.msPerFrame / activeAvgFrame : 0.0,
                          r.msAvg, r.maxMs, r.units, sampPct);
            AppendLine(out, buf);
        }
    }

    AppendLine(out, "");
    std::snprintf(buf, sizeof(buf),
                  "[B2] MOVE-AFTER (v50) LINES (%llu active frames)",
                  static_cast<unsigned long long>(fa.LineFrames()));
    AppendLine(out, buf);
    {
        struct AfterRow { std::uint32_t idx; double msAvg; double msPerFrame; double units; double maxMs; };
        std::vector<AfterRow> rows;
        double totalPerFrame = 0.0;
        const double lf = static_cast<double>(fa.LineFrames());
        for (std::uint32_t i = 0U; i < fa.MaxLineCount(); ++i) {
            if (fa.LineValidFrames(i) == 0ULL || lf <= 0.0) continue;
            const double vf = static_cast<double>(fa.LineValidFrames(i));
            AfterRow r{};
            r.idx        = i;
            r.msAvg      = static_cast<double>(fa.LineAfterUsSum(i)) / vf / 1000.0;
            r.msPerFrame = static_cast<double>(fa.LineAfterUsSum(i)) / lf / 1000.0;
            r.units      = static_cast<double>(fa.LineUnitsSum(i)) / vf;
            r.maxMs      = fa.LineAfterUsMax(i) / 1000.0;
            totalPerFrame += r.msPerFrame;
            rows.push_back(r);
        }
        std::sort(rows.begin(), rows.end(), [](const AfterRow& a, const AfterRow& b) { return a.msPerFrame > b.msPerFrame; });
        const double activeAvgFrame = (fa.ActiveFrames() > 0ULL) ? fa.TicksToMs(fa.FrameTicksActive()) / static_cast<double>(fa.ActiveFrames()) : 0.0;
        std::snprintf(buf, sizeof(buf), "  total of all v50 lines: %.3f ms/frame (%.1f%% of active frame %.3f ms)",
                      totalPerFrame, (activeAvgFrame > 0.0) ? 100.0 * totalPerFrame / activeAvgFrame : 0.0, activeAvgFrame);
        AppendLine(out, buf);
        for (const AfterRow& r : rows) {
            if (r.msPerFrame < 0.0005) continue;
            std::snprintf(buf, sizeof(buf), "  line %2u  %8.3f ms/frame %6.2f%%  (avg %.3f ms, max %.3f, units %.1f)",
                          r.idx, r.msPerFrame, (activeAvgFrame > 0.0) ? 100.0 * r.msPerFrame / activeAvgFrame : 0.0,
                          r.msAvg, r.maxMs, r.units);
            AppendLine(out, buf);
        }
    }

    AppendLine(out, "");
    const double sWallMs = fa.TicksToMs(opt.samplerWallTicks);
    std::snprintf(buf, sizeof(buf),
                  "[C] SAMPLER (%llu samples, %.2f kHz, period %u us, slot %s, level-2 %u/%zu, line slot %s)",
                  static_cast<unsigned long long>(sa.Total()),
                  (sWallMs > 0.0) ? static_cast<double>(sa.Total()) / sWallMs : 0.0,
                  opt.samplerPeriodUs, opt.slotResolved ? "resolved" : "UNRESOLVED",
                  opt.level2OkCount, kLevel2SpecCount, opt.lineL3Ok ? "ok" : "off");
    AppendLine(out, buf);
    if (sa.Total() > 0ULL) {
        std::vector<std::size_t> bins;
        for (std::size_t b = 0U; b < SampleAggregator::kBinCount; ++b) {
            if (sa.Count(b) > 0ULL) bins.push_back(b);
        }
        std::sort(bins.begin(), bins.end(), [&](std::size_t a, std::size_t b) {
            return (sa.Count(a) != sa.Count(b)) ? (sa.Count(a) > sa.Count(b)) : (a < b);
        });
        const double tot = static_cast<double>(sa.Total());
        std::uint32_t shown = 0U;
        for (std::size_t b : bins) {
            if (shown >= opt.topSites) break;
            ++shown;
            const std::uint64_t cnt = sa.Count(b);
            const double pct = 100.0 * static_cast<double>(cnt) / tot;
            const double busy = (cnt > 0ULL) ? (100.0 * static_cast<double>(sa.Busy(b)) / static_cast<double>(cnt)) : 0.0;
            if (b < kStSiteCount) {
                std::snprintf(buf, sizeof(buf), "  %6.2f%%  %8.3f ms  rtBusy %5.1f%%  ra 0x%09llX  %s",
                              pct, pct * avgFrame / 100.0, busy,
                              static_cast<unsigned long long>(0x140000000ULL + kStSites[b].raRva),
                              kStSites[b].label);
            } else {
                std::snprintf(buf, sizeof(buf), "  %6.2f%%  %8.3f ms  rtBusy %5.1f%%  %-14s %s",
                              pct, pct * avgFrame / 100.0, busy, "", SampleAggregator::BinLabel(b));
            }
            AppendLine(out, buf);

            if (b < kStSiteCount && pct >= opt.level2MinPct) {
                const int si = FindLevel2SpecForSite(kStSites[b].raRva);
                if (si >= 0) {
                    const RaCounter<SampleAggregator::kL2Cap>& c = sa.Level2(static_cast<std::size_t>(si));
                    if (c.total > 0ULL) {
                        const std::vector<RaCount> v = c.Sorted();
                        std::uint32_t k = 0U;
                        for (const RaCount& rc : v) {
                            if (k++ >= opt.topLevel2) break;
                            const double sub = 100.0 * static_cast<double>(rc.n) / static_cast<double>(c.total);
                            const char* lab = (rc.ra != 0U) ? FindLevel2Label(rc.ra) : "(not in exe: stale/self)";
                            std::uint32_t callee = 0U;
                            if (rc.ra != 0U && opt.resolveCallee) callee = opt.resolveCallee(opt.resolveCtx, rc.ra);
                            char calleeBuf[48] = "";
                            if (callee != 0U) {
                                std::snprintf(calleeBuf, sizeof(calleeBuf), " -> 0x%09llX",
                                              static_cast<unsigned long long>(0x140000000ULL + callee));
                            }
                            if (rc.ra != 0U) {
                                std::snprintf(buf, sizeof(buf), "      |- %5.1f%% (%7.3f ms)  ra 0x%09llX%s %s",
                                              sub, sub * pct * avgFrame / 10000.0,
                                              static_cast<unsigned long long>(0x140000000ULL + rc.ra),
                                              calleeBuf, lab ? lab : "");
                            } else {
                                std::snprintf(buf, sizeof(buf), "      |- %5.1f%% (%7.3f ms)  ra (outside)   %s",
                                              sub, sub * pct * avgFrame / 10000.0, lab ? lab : "");
                            }
                            AppendLine(out, buf);
                        }
                        if (c.other > 0ULL) {
                            std::snprintf(buf, sizeof(buf), "      |- %5.1f%% other sub-sites",
                                          100.0 * static_cast<double>(c.other) / static_cast<double>(c.total));
                            AppendLine(out, buf);
                        }
                    }
                }
            }
        }
        if (sa.Unknown().total > 0ULL) {
            AppendLine(out, "  top unknown RAs (exe VA):");
            const std::vector<RaCount> v = sa.Unknown().Sorted();
            std::uint32_t k = 0U;
            for (const RaCount& rc : v) {
                if (k++ >= 8U) break;
                std::snprintf(buf, sizeof(buf), "      0x%09llX x%llu",
                              static_cast<unsigned long long>(0x140000000ULL + rc.ra),
                              static_cast<unsigned long long>(rc.n));
                AppendLine(out, buf);
            }
        }
    }
    if (opt.census && opt.census->captured) {
        AppendLine(out, "");
        std::snprintf(buf, sizeof(buf),
                      "[D] MOVELINE DTI CENSUS (%u lines scanned)",
                      static_cast<unsigned>(opt.census->lineCount));
        AppendLine(out, buf);
        auto emitLine = [&](const MoveLineCensusLine& cl, bool includeColl) {
            if (!cl.hasData) return;
            std::snprintf(buf, sizeof(buf),
                          "  line %2u: walked=%u declared=%u lateMove=%u classes=%u%s%s",
                          static_cast<unsigned>(cl.lineIdx),
                          static_cast<unsigned>(cl.walkedUnits),
                          static_cast<unsigned>(cl.declaredUnits),
                          static_cast<unsigned>(cl.lateMoveCount),
                          static_cast<unsigned>(cl.used),
                          (cl.otherUnits > 0U) ? " (+other)" : "",
                          cl.truncated ? " [TRUNCATED]" : "");
            AppendLine(out, buf);
            for (const MoveLineDtiEntry& e : cl.Sorted()) {
                std::snprintf(buf, sizeof(buf), "    %-40s x%u", e.name, static_cast<unsigned>(e.count));
                AppendLine(out, buf);
            }
            if (cl.otherUnits > 0U) {
                std::snprintf(buf, sizeof(buf), "    %-40s x%u", "(other classes)", static_cast<unsigned>(cl.otherUnits));
                AppendLine(out, buf);
            }
            auto emitRejectedComps = [&](const MoveLineCensusLine& rline) {
                if (rline.rejectedCompUsed == 0U && rline.rejectedCompOther == 0U) return;
                std::string rcLine = "    rejectedComp(+88): ";
                const std::vector<MoveLineDtiEntry> rsorted = rline.SortedRejectedComps();
                for (std::size_t ri = 0U; ri < rsorted.size(); ++ri) {
                    std::snprintf(buf, sizeof(buf), "%s%s x%u", (ri == 0U) ? "" : ", ",
                                  rsorted[ri].name, static_cast<unsigned>(rsorted[ri].count));
                    rcLine += buf;
                }
                if (rline.rejectedCompOther > 0U) {
                    std::snprintf(buf, sizeof(buf), "%s(other) x%u", rsorted.empty() ? "" : ", ",
                                  static_cast<unsigned>(rline.rejectedCompOther));
                    rcLine += buf;
                }
                AppendLine(out, rcLine.c_str());
            };
            if (includeColl) {
                std::snprintf(buf, sizeof(buf),
                              "    cpObjCollision (recognized vft): checked=%u | activeFlag(+0x5C&1)=%u | withNodes(+0x158>0)=%u | totalNodes=%u",
                              static_cast<unsigned>(cl.collCheckedUnits),
                              static_cast<unsigned>(cl.activeCollFlagUnits),
                              static_cast<unsigned>(cl.activeCollNodeUnits),
                              static_cast<unsigned>(cl.activeCollNodesSum));
                AppendLine(out, buf);
                std::snprintf(buf, sizeof(buf),
                              "    uGimmickModel fields (n=%u): comp(+88)=%u secCtrl(+6B0)=%u preCb(+920)=%u postCb(+950)=%u tailCb(+980)=%u custom(+561)=%u | pureMtEligible=%u/%u",
                              static_cast<unsigned>(cl.gimmickModelTotal),
                              static_cast<unsigned>(cl.gimmickModelCompNonNull),
                              static_cast<unsigned>(cl.gimmickModelSecCtrlNonNull),
                              static_cast<unsigned>(cl.gimmickModelPreCbNonZero),
                              static_cast<unsigned>(cl.gimmickModelPostCbNonZero),
                              static_cast<unsigned>(cl.gimmickModelTailCbNonZero),
                              static_cast<unsigned>(cl.gimmickModelCustomMode),
                              static_cast<unsigned>(cl.line15PureEligible),
                              static_cast<unsigned>(cl.walkedUnits));
                AppendLine(out, buf);
                emitRejectedComps(cl);
            } else if (cl.lineIdx == 10U) {
                std::snprintf(buf, sizeof(buf),
                              "    split-pass MT audit: pureMtEligible=%u/%u",
                              static_cast<unsigned>(cl.line15PureEligible),
                              static_cast<unsigned>(cl.walkedUnits));
                AppendLine(out, buf);
                emitRejectedComps(cl);
            }
        };
        for (std::size_t ci = 0U; ci < kCensusLineCount; ++ci) {
            const MoveLineCensusLine& cl = opt.census->lines[ci];
            emitLine(cl, cl.lineIdx == 15U);
        }
        std::string lm;
        std::uint32_t lmTotal = 0U;
        for (std::uint32_t i = 0U; i < kMoveLineMax; ++i) {
            if (opt.census->lateMoveCounts[i] == 0U) continue;
            lmTotal += opt.census->lateMoveCounts[i];
            std::snprintf(buf, sizeof(buf), "%sL%u=%u", lm.empty() ? "" : ", ",
                          static_cast<unsigned>(i), static_cast<unsigned>(opt.census->lateMoveCounts[i]));
            lm += buf;
        }
        if (lmTotal == 0U) {
            AppendLine(out, "  mLateMoveArray (+0xB8): none across lines 0..63");
        } else {
            std::snprintf(buf, sizeof(buf), "  mLateMoveArray (+0xB8): total=%u | %s", static_cast<unsigned>(lmTotal), lm.c_str());
            AppendLine(out, buf);
        }
        if (opt.census->waterWaveTotal == 0U) {
            std::snprintf(buf, sizeof(buf),
                          "  uWaterWave (vft +0x03523AD0): none across lines 0..%u (mask=0x0)",
                          (opt.census->lineCount > 0U) ? static_cast<unsigned>(opt.census->lineCount - 1U) : 0U);
            AppendLine(out, buf);
        } else {
            std::string ww;
            for (std::uint32_t i = 0U; i < kMoveLineMax; ++i) {
                if (opt.census->waterWaveCounts[i] == 0U) continue;
                std::snprintf(buf, sizeof(buf), "%sline %u (x%u)",
                              ww.empty() ? "" : ", ",
                              static_cast<unsigned>(i),
                              static_cast<unsigned>(opt.census->waterWaveCounts[i]));
                ww += buf;
            }
            std::snprintf(buf, sizeof(buf),
                          "  uWaterWave (vft +0x03523AD0): total=%u | mask=0x%016llX | %s",
                          static_cast<unsigned>(opt.census->waterWaveTotal),
                          static_cast<unsigned long long>(opt.census->waterWaveMask),
                          ww.c_str());
            AppendLine(out, buf);
        }
    }
    AppendLine(out, "(RVA columns use ImageBase 0x140000000)");
    return out;
}

} // namespace tas::prof

#endif // TAS_DEV_TOOLS
