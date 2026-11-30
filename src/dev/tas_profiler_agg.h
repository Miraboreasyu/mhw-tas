#pragma once
// ============================================================================
//  MHW:I 15.23 TAS Dev Tools — Main-Thread Phase Profiler Aggregators & Report
//  Compiled ONLY when `TAS_DEV_TOOLS == 1`.
// ============================================================================
#include "tas_profiler_specs.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace tas::prof {

enum ExactPhase : std::uint32_t {
    kPhTasPre        = 0U,
    kPhUpdateTiming  = 1U,
    kPhTasPost       = 2U,
    kPhFrameHead     = 3U,
    kPhInput         = 4U,
    kPhSim           = 5U,
    kPhSortWindow    = 6U,
    kPhRenderTail    = 7U,
    kExactPhaseCount = 8U
};

inline const char* ExactPhaseName(std::uint32_t ph) noexcept {
    static constexpr const char* kNames[kExactPhaseCount] = {
        "tas_pre", "updateTiming", "tas_post", "frame_head", "input", "sim", "sort_window", "render_tail"
    };
    return (ph < kExactPhaseCount) ? kNames[ph] : "?";
}

inline const char* ExactPhaseDesc(std::uint32_t ph) noexcept {
    static constexpr const char* kDesc[kExactPhaseCount] = {
        "Hook#0 TAS logic before orig updateTiming",
        "orig sMain::updateTiming (frame limiter/pacing)",
        "Hook#0 TAS logic after orig",
        "Hook#0 exit -> keyboard (incl. sRender::beginFrame)",
        "sMhKeyboard/sMhMouse/sMhPad::move (TAS input injection)",
        "pad exit -> sortMoveLine (units, collision, umbra, GUI, scene, AI, cam, wwise, net)",
        "sMhUnit sortMoveLine window (Hook#1)",
        "sMhRender::move (cDraw record) + endFrameAndPresent + tail",
    };
    return (ph < kExactPhaseCount) ? kDesc[ph] : "?";
}

struct FrameMarks {
    std::uint64_t h0Enter        = 0ULL;
    std::uint64_t origBegin      = 0ULL;
    std::uint64_t origEnd        = 0ULL;
    std::uint64_t h0Exit         = 0ULL;
    std::uint64_t kbEnter        = 0ULL;
    std::uint64_t inputExit      = 0ULL;
    std::uint64_t sortFirstEnter = 0ULL;
    std::uint64_t sortLastExit   = 0ULL;
};

constexpr std::uint32_t kComputeInvalid = 0xFFFFFFFFU;

inline std::uint32_t ComputeExactPhases(const FrameMarks& m,
                                        std::uint64_t nextH0Enter,
                                        std::uint64_t out[kExactPhaseCount]) noexcept {
    for (std::uint32_t i = 0U; i < kExactPhaseCount; ++i) out[i] = 0ULL;
    if (m.h0Enter == 0ULL || nextH0Enter <= m.h0Enter) return kComputeInvalid;
    std::uint64_t p[kExactPhaseCount + 1U] = {
        m.h0Enter, m.origBegin, m.origEnd, m.h0Exit, m.kbEnter, m.inputExit, m.sortFirstEnter, m.sortLastExit,
        nextH0Enter
    };
    std::uint32_t missing = 0U;
    for (std::uint32_t i = kExactPhaseCount - 1U; i >= 1U; --i) {
        if (p[i] == 0ULL || p[i] < p[0] || p[i] > p[i + 1U]) {
            p[i] = p[i + 1U];
            missing |= (1U << i);
        }
    }
    for (std::uint32_t i = 0U; i < kExactPhaseCount; ++i) out[i] = p[i + 1U] - p[i];
    return missing;
}

struct FrameExtras {
    std::uint64_t plCmdTicks          = 0ULL;
    std::uint64_t camMoveTicks        = 0ULL;
    std::uint64_t contactsTicks       = 0ULL;
    std::uint32_t contactsCalls       = 0U;
    std::uint32_t sortCalls           = 0U;
    std::uint64_t dispatchMainTicks   = 0ULL;
    std::uint64_t dispatchRenderTicks = 0ULL;
    std::uint32_t dispatchMainCalls   = 0U;
    std::uint32_t dispatchRenderCalls = 0U;
    bool          activeSim           = false;
    bool          turbo               = false;
    bool          renderBusyAtStart   = false;
    bool          renderInfoValid     = false;
    float         gameRenderWaitMs    = 0.0f;
    std::uint32_t lineCount           = 0U;
    std::uint64_t lineValidMask       = 0ULL;
    std::uint32_t lineUs[kMoveLineMax]{};
    std::uint32_t lineAfterUs[kMoveLineMax]{};
    std::uint16_t lineUnits[kMoveLineMax]{};
};

class FrameAggregator {
public:
    static constexpr std::uint32_t kRing = 256U;

    void Reset(std::uint64_t qpcFreq, std::uint64_t nowQpc) noexcept {
        *this = FrameAggregator{};
        qpcFreq_  = (qpcFreq != 0ULL) ? qpcFreq : 1ULL;
        startQpc_ = nowQpc;
        lastQpc_  = nowQpc;
    }

    void AddFrame(const std::uint64_t ph[kExactPhaseCount],
                  std::uint32_t missingMask,
                  const FrameExtras& ex,
                  std::uint64_t frameEndQpc) noexcept {
        if (missingMask == kComputeInvalid) {
            ++invalidFrames_;
            return;
        }
        std::uint64_t total = 0ULL;
        for (std::uint32_t i = 0U; i < kExactPhaseCount; ++i) {
            phaseTicks_[i] += ph[i];
            if (ex.activeSim) phaseTicksActive_[i] += ph[i];
            total += ph[i];
            if ((missingMask >> i) & 1U) ++missingCounts_[i];
        }
        ++frames_;
        frameTicks_ += total;
        if (ex.activeSim) {
            ++activeFrames_;
            frameTicksActive_ += total;
        }
        if (ex.turbo) ++turboFrames_;
        if (frames_ == 1ULL || total < frameTicksMin_) frameTicksMin_ = total;
        if (total > frameTicksMax_) frameTicksMax_ = total;
        if (frameEndQpc > lastQpc_) lastQpc_ = frameEndQpc;

        plCmdTicks_          += ex.plCmdTicks;
        camMoveTicks_        += ex.camMoveTicks;
        contactsTicks_       += ex.contactsTicks;
        contactsCalls_       += ex.contactsCalls;
        sortCalls_           += ex.sortCalls;
        dispatchMainTicks_   += ex.dispatchMainTicks;
        dispatchRenderTicks_ += ex.dispatchRenderTicks;
        dispatchMainCalls_   += ex.dispatchMainCalls;
        dispatchRenderCalls_ += ex.dispatchRenderCalls;
        if (ex.renderInfoValid) {
            ++renderInfoFrames_;
            if (ex.renderBusyAtStart) ++renderBusyStartFrames_;
            if (ex.gameRenderWaitMs > 0.0f && ex.gameRenderWaitMs < 10000.0f) {
                gameRenderWaitMsSum_ += static_cast<double>(ex.gameRenderWaitMs);
                ++gameRenderWaitFrames_;
            }
        }
        if (ex.activeSim && ex.lineCount > 0U) {
            ++lineFrames_;
            const std::uint32_t n = (ex.lineCount < kMoveLineMax) ? ex.lineCount : kMoveLineMax;
            if (n > maxLineCount_) maxLineCount_ = n;
            for (std::uint32_t i = 0U; i < n; ++i) {
                if (((ex.lineValidMask >> i) & 1ULL) == 0ULL) continue;
                lineUsSum_[i]      += ex.lineUs[i];
                lineAfterUsSum_[i] += ex.lineAfterUs[i];
                lineUnitsSum_[i]   += ex.lineUnits[i];
                ++lineValidFrames_[i];
                if (ex.lineUs[i] > lineUsMax_[i]) lineUsMax_[i] = ex.lineUs[i];
                if (ex.lineAfterUs[i] > lineAfterUsMax_[i]) lineAfterUsMax_[i] = ex.lineAfterUs[i];
            }
        }

        RingEntry& r = ring_[ringPos_];
        r.frameUs = TicksToUs32(total);
        for (std::uint32_t i = 0U; i < kExactPhaseCount; ++i) r.phaseUs[i] = TicksToUs32(ph[i]);
        r.active = ex.activeSim;
        ringPos_ = (ringPos_ + 1U) % kRing;
        if (ringFill_ < kRing) ++ringFill_;
    }

    std::uint64_t QpcFreq()              const noexcept { return qpcFreq_; }
    std::uint64_t Frames()               const noexcept { return frames_; }
    std::uint64_t ActiveFrames()         const noexcept { return activeFrames_; }
    std::uint64_t TurboFrames()          const noexcept { return turboFrames_; }
    std::uint64_t InvalidFrames()        const noexcept { return invalidFrames_; }
    std::uint64_t PhaseTicks(std::uint32_t i)       const noexcept { return (i < kExactPhaseCount) ? phaseTicks_[i] : 0ULL; }
    std::uint64_t PhaseTicksActive(std::uint32_t i) const noexcept { return (i < kExactPhaseCount) ? phaseTicksActive_[i] : 0ULL; }
    std::uint64_t MissingCount(std::uint32_t i)     const noexcept { return (i < kExactPhaseCount) ? missingCounts_[i] : 0ULL; }
    std::uint64_t FrameTicks()           const noexcept { return frameTicks_; }
    std::uint64_t FrameTicksActive()     const noexcept { return frameTicksActive_; }
    std::uint64_t FrameTicksMin()        const noexcept { return frameTicksMin_; }
    std::uint64_t FrameTicksMax()        const noexcept { return frameTicksMax_; }
    std::uint64_t WallTicks()            const noexcept { return (lastQpc_ > startQpc_) ? (lastQpc_ - startQpc_) : 0ULL; }
    std::uint64_t PlCmdTicks()           const noexcept { return plCmdTicks_; }
    std::uint64_t CamMoveTicks()         const noexcept { return camMoveTicks_; }
    std::uint64_t ContactsTicks()        const noexcept { return contactsTicks_; }
    std::uint64_t ContactsCalls()        const noexcept { return contactsCalls_; }
    std::uint64_t SortCalls()            const noexcept { return sortCalls_; }
    std::uint64_t DispatchMainTicks()    const noexcept { return dispatchMainTicks_; }
    std::uint64_t DispatchRenderTicks()  const noexcept { return dispatchRenderTicks_; }
    std::uint64_t DispatchMainCalls()    const noexcept { return dispatchMainCalls_; }
    std::uint64_t DispatchRenderCalls()  const noexcept { return dispatchRenderCalls_; }
    std::uint64_t RenderInfoFrames()     const noexcept { return renderInfoFrames_; }
    std::uint64_t RenderBusyStartFrames() const noexcept { return renderBusyStartFrames_; }
    double        GameRenderWaitMsAvg()  const noexcept {
        return (gameRenderWaitFrames_ > 0ULL) ? (gameRenderWaitMsSum_ / static_cast<double>(gameRenderWaitFrames_)) : 0.0;
    }
    std::uint64_t GameRenderWaitFrames() const noexcept { return gameRenderWaitFrames_; }
    std::uint64_t LineFrames()           const noexcept { return lineFrames_; }
    std::uint32_t MaxLineCount()         const noexcept { return maxLineCount_; }
    std::uint64_t LineUsSum(std::uint32_t i)       const noexcept { return (i < kMoveLineMax) ? lineUsSum_[i] : 0ULL; }
    std::uint64_t LineAfterUsSum(std::uint32_t i)  const noexcept { return (i < kMoveLineMax) ? lineAfterUsSum_[i] : 0ULL; }
    std::uint64_t LineUnitsSum(std::uint32_t i)    const noexcept { return (i < kMoveLineMax) ? lineUnitsSum_[i] : 0ULL; }
    std::uint64_t LineValidFrames(std::uint32_t i) const noexcept { return (i < kMoveLineMax) ? lineValidFrames_[i] : 0ULL; }
    std::uint32_t LineUsMax(std::uint32_t i)       const noexcept { return (i < kMoveLineMax) ? lineUsMax_[i] : 0U; }
    std::uint32_t LineAfterUsMax(std::uint32_t i)  const noexcept { return (i < kMoveLineMax) ? lineAfterUsMax_[i] : 0U; }
    std::uint32_t RingFill()             const noexcept { return ringFill_; }

    double TicksToMs(std::uint64_t t) const noexcept {
        return (qpcFreq_ > 0ULL) ? (static_cast<double>(t) * 1000.0 / static_cast<double>(qpcFreq_)) : 0.0;
    }

    struct Rolling {
        std::uint32_t frames = 0U;
        double        frameUsAvg = 0.0;
        double        phaseUsAvg[kExactPhaseCount]{};
        std::uint32_t frameUsP50 = 0U;
        std::uint32_t frameUsP95 = 0U;
        std::uint32_t frameUsP99 = 0U;
        std::uint32_t frameUsMax = 0U;
    };

    Rolling ComputeRolling() const {
        Rolling r{};
        r.frames = ringFill_;
        if (ringFill_ == 0U) return r;
        std::vector<std::uint32_t> ft;
        ft.reserve(ringFill_);
        double sum = 0.0;
        double ps[kExactPhaseCount]{};
        for (std::uint32_t k = 0U; k < ringFill_; ++k) {
            const RingEntry& e = ring_[k];
            ft.push_back(e.frameUs);
            sum += e.frameUs;
            for (std::uint32_t i = 0U; i < kExactPhaseCount; ++i) ps[i] += e.phaseUs[i];
        }
        r.frameUsAvg = sum / ringFill_;
        for (std::uint32_t i = 0U; i < kExactPhaseCount; ++i) r.phaseUsAvg[i] = ps[i] / ringFill_;
        std::sort(ft.begin(), ft.end());
        auto pct = [&](double q) -> std::uint32_t {
            std::size_t idx = static_cast<std::size_t>(q * static_cast<double>(ft.size() - 1U) + 0.5);
            if (idx >= ft.size()) idx = ft.size() - 1U;
            return ft[idx];
        };
        r.frameUsP50 = pct(0.50);
        r.frameUsP95 = pct(0.95);
        r.frameUsP99 = pct(0.99);
        r.frameUsMax = ft.back();
        return r;
    }

private:
    std::uint32_t TicksToUs32(std::uint64_t t) const noexcept {
        const std::uint64_t f = (qpcFreq_ > 0ULL) ? qpcFreq_ : 1ULL;
        const double us = (static_cast<double>(t) * 1.0e6) / static_cast<double>(f);
        return (us >= 4294967295.0) ? 0xFFFFFFFFU : static_cast<std::uint32_t>(us);
    }

    struct RingEntry {
        std::uint32_t frameUs = 0U;
        std::uint32_t phaseUs[kExactPhaseCount]{};
        bool          active = false;
    };

    std::uint64_t qpcFreq_ = 1ULL;
    std::uint64_t startQpc_ = 0ULL;
    std::uint64_t lastQpc_  = 0ULL;
    std::uint64_t frames_ = 0ULL, activeFrames_ = 0ULL, turboFrames_ = 0ULL, invalidFrames_ = 0ULL;
    std::uint64_t phaseTicks_[kExactPhaseCount]{};
    std::uint64_t phaseTicksActive_[kExactPhaseCount]{};
    std::uint64_t missingCounts_[kExactPhaseCount]{};
    std::uint64_t frameTicks_ = 0ULL, frameTicksActive_ = 0ULL, frameTicksMin_ = 0ULL, frameTicksMax_ = 0ULL;
    std::uint64_t plCmdTicks_ = 0ULL, camMoveTicks_ = 0ULL, contactsTicks_ = 0ULL, contactsCalls_ = 0ULL, sortCalls_ = 0ULL;
    std::uint64_t dispatchMainTicks_ = 0ULL, dispatchRenderTicks_ = 0ULL, dispatchMainCalls_ = 0ULL, dispatchRenderCalls_ = 0ULL;
    std::uint64_t renderInfoFrames_ = 0ULL, renderBusyStartFrames_ = 0ULL, gameRenderWaitFrames_ = 0ULL;
    double        gameRenderWaitMsSum_ = 0.0;
    std::uint64_t lineFrames_ = 0ULL;
    std::uint32_t maxLineCount_ = 0U;
    std::uint64_t lineUsSum_[kMoveLineMax]{};
    std::uint64_t lineAfterUsSum_[kMoveLineMax]{};
    std::uint64_t lineUnitsSum_[kMoveLineMax]{};
    std::uint64_t lineValidFrames_[kMoveLineMax]{};
    std::uint32_t lineUsMax_[kMoveLineMax]{};
    std::uint32_t lineAfterUsMax_[kMoveLineMax]{};
    RingEntry     ring_[kRing]{};
    std::uint32_t ringPos_ = 0U;
    std::uint32_t ringFill_ = 0U;
};

struct RaCount {
    std::uint32_t ra = 0U;
    std::uint64_t n  = 0ULL;
};

template <std::size_t Cap>
struct RaCounter {
    RaCount       e[Cap]{};
    std::uint32_t used  = 0U;
    std::uint64_t other = 0ULL;
    std::uint64_t total = 0ULL;

    void Add(std::uint32_t ra) noexcept {
        ++total;
        for (std::uint32_t i = 0U; i < used; ++i) {
            if (e[i].ra == ra) { ++e[i].n; return; }
        }
        if (used < Cap) {
            e[used].ra = ra;
            e[used].n  = 1ULL;
            ++used;
            return;
        }
        ++other;
    }

    std::vector<RaCount> Sorted() const {
        std::vector<RaCount> v(e, e + used);
        std::sort(v.begin(), v.end(), [](const RaCount& a, const RaCount& b) {
            return (a.n != b.n) ? (a.n > b.n) : (a.ra < b.ra);
        });
        return v;
    }
};

class SampleAggregator {
public:
    static constexpr std::size_t kBinUnknownRa  = kStSiteCount;
    static constexpr std::size_t kBinOutsideExe = kStSiteCount + 1U;
    static constexpr std::size_t kBinNoSlot     = kStSiteCount + 2U;
    static constexpr std::size_t kBinCount      = kStSiteCount + 3U;
    static constexpr std::size_t kL2Cap         = 24U;
    static constexpr std::size_t kUnkCap        = 16U;

    void Reset() noexcept { *this = SampleAggregator{}; }

    void AddSample(std::size_t bin, bool renderBusy) noexcept {
        if (bin >= kBinCount) bin = kBinNoSlot;
        ++counts_[bin];
        if (renderBusy) ++busy_[bin];
        ++total_;
    }
    void AddLevel2(std::size_t specIdx, std::uint32_t ra2Rva) noexcept {
        if (specIdx < kLevel2SpecCount) l2_[specIdx].Add(ra2Rva);
    }
    void AddLine(std::int64_t lineIdx) noexcept {
        if (lineIdx >= 0 && lineIdx < static_cast<std::int64_t>(kMoveLineMax)) ++line_[lineIdx];
        else ++lineBad_;
    }
    void AddUnknownRa(std::uint32_t rva) noexcept { unk_.Add(rva); }

    std::uint64_t Total()                     const noexcept { return total_; }
    std::uint64_t Count(std::size_t bin)      const noexcept { return (bin < kBinCount) ? counts_[bin] : 0ULL; }
    std::uint64_t Busy(std::size_t bin)       const noexcept { return (bin < kBinCount) ? busy_[bin] : 0ULL; }
    const RaCounter<kL2Cap>&  Level2(std::size_t i) const noexcept { return l2_[(i < kLevel2SpecCount) ? i : 0U]; }
    const RaCounter<kUnkCap>& Unknown()      const noexcept { return unk_; }
    std::uint64_t Line(std::uint32_t i)       const noexcept { return (i < kMoveLineMax) ? line_[i] : 0ULL; }
    std::uint64_t LineBad()                   const noexcept { return lineBad_; }
    std::uint64_t LineTotal() const noexcept {
        std::uint64_t s = lineBad_;
        for (std::uint32_t i = 0U; i < kMoveLineMax; ++i) s += line_[i];
        return s;
    }

    static const char* BinLabel(std::size_t bin) noexcept {
        if (bin < kStSiteCount) return kStSites[bin].label;
        if (bin == kBinUnknownRa) return "(RA in exe but not an ST call site: MT branch / foreign)";
        if (bin == kBinOutsideExe) return "(slot value outside exe: between frames / stack reused)";
        return "(slot unresolved / unreadable)";
    }

private:
    std::uint64_t      counts_[kBinCount]{};
    std::uint64_t      busy_[kBinCount]{};
    std::uint64_t      total_ = 0ULL;
    RaCounter<kL2Cap>  l2_[kLevel2SpecCount]{};
    RaCounter<kUnkCap> unk_{};
    std::uint64_t      line_[kMoveLineMax]{};
    std::uint64_t      lineBad_ = 0ULL;
};

inline constexpr std::uint32_t kCensusTopLines[] = { 6U, 8U, 10U, 12U, 14U, 15U, 19U, 20U, 34U };
constexpr std::size_t kCensusLineCount = sizeof(kCensusTopLines) / sizeof(kCensusTopLines[0]);

inline int FindCensusLineSlot(std::uint32_t lineIdx) noexcept {
    for (std::size_t i = 0U; i < kCensusLineCount; ++i) {
        if (kCensusTopLines[i] == lineIdx) return static_cast<int>(i);
    }
    return -1;
}

struct MoveLineDtiEntry {
    char          name[64]{};
    std::uint32_t count = 0U;
};

struct MoveLineCensusLine {
    static constexpr std::size_t kCap        = 16U;
    static constexpr std::size_t kRejCompCap = 8U;
    std::uint32_t    lineIdx                    = 0U;
    std::uint16_t    declaredUnits              = 0U;
    std::uint32_t    walkedUnits                = 0U;
    std::uint32_t    lateMoveCount              = 0U;
    std::uint32_t    used                       = 0U;
    std::uint32_t    otherUnits                 = 0U;
    std::uint32_t    collCheckedUnits           = 0U;
    std::uint32_t    activeCollFlagUnits        = 0U;
    std::uint32_t    activeCollNodeUnits        = 0U;
    std::uint32_t    activeCollNodesSum         = 0U;
    std::uint32_t    gimmickModelTotal          = 0U;
    std::uint32_t    gimmickModelCompNonNull    = 0U;
    std::uint32_t    gimmickModelSecCtrlNonNull = 0U;
    std::uint32_t    gimmickModelPreCbNonZero   = 0U;
    std::uint32_t    gimmickModelPostCbNonZero  = 0U;
    std::uint32_t    gimmickModelTailCbNonZero  = 0U;
    std::uint32_t    gimmickModelCustomMode     = 0U;
    std::uint32_t    line15PureEligible         = 0U;
    std::uint32_t    rejectedCompUsed           = 0U;
    std::uint32_t    rejectedCompOther          = 0U;
    bool             truncated                  = false;
    bool             hasData                    = false;
    MoveLineDtiEntry entries[kCap]{};
    MoveLineDtiEntry rejectedComps[kRejCompCap]{};

    void AddClass(const char* dtiName) noexcept;
    void AddRejectedComp(const char* dtiName) noexcept;
    std::vector<MoveLineDtiEntry> Sorted() const;
    std::vector<MoveLineDtiEntry> SortedRejectedComps() const;
};

struct MoveLineCensusSnapshot {
    bool               captured       = false;
    std::uint32_t      lineCount      = 0U;
    MoveLineCensusLine lines[kCensusLineCount]{};
    std::uint32_t      lateMoveCounts[kMoveLineMax]{};
    std::uint64_t      waterWaveMask  = 0ULL;
    std::uint32_t      waterWaveTotal = 0U;
    std::uint16_t      waterWaveCounts[kMoveLineMax]{};

    MoveLineCensusLine* FindLine(std::uint32_t lineIdx) noexcept {
        const int slot = FindCensusLineSlot(lineIdx);
        return (slot >= 0) ? &lines[slot] : nullptr;
    }
    const MoveLineCensusLine* FindLine(std::uint32_t lineIdx) const noexcept {
        const int slot = FindCensusLineSlot(lineIdx);
        return (slot >= 0) ? &lines[slot] : nullptr;
    }
};

struct MoveLineClassTimingEntry {
    char          name[64]{};
    std::uint32_t count      = 0U;
    std::uint64_t totalTicks = 0ULL;
    std::uint64_t maxTicks   = 0ULL;
};

struct MoveLineClassProfile {
    static constexpr std::size_t kCap = 32U;
    std::uint32_t            lineIdx        = 0U;
    std::uint64_t            qpcFreq        = 1ULL;
    bool                     qpcMode        = true;
    std::uint32_t            totalUnits     = 0U;
    std::uint32_t            used           = 0U;
    std::uint32_t            otherUnits     = 0U;
    std::uint64_t            otherTicks     = 0ULL;
    std::uint64_t            lineTotalTicks = 0ULL;
    bool                     truncated      = false;
    MoveLineClassTimingEntry entries[kCap]{};

    void AddUnit(const char* dtiName, std::uint64_t ticks) noexcept;
    double TicksToUs(std::uint64_t t) const noexcept {
        if (!qpcMode) return static_cast<double>(t);
        const std::uint64_t f = (qpcFreq > 0ULL) ? qpcFreq : 1ULL;
        return static_cast<double>(t) * 1.0e6 / static_cast<double>(f);
    }
    std::vector<MoveLineClassTimingEntry> Sorted() const;
};

using CalleeResolverFn = std::uint32_t (*)(void* ctx, std::uint32_t raRva);

struct ReportOptions {
    const char*                   header           = nullptr;
    const char*                   ffMtDiag         = nullptr;
    bool                          slotResolved     = false;
    std::uint32_t                 level2OkCount    = 0U;
    bool                          lineL3Ok         = false;
    std::uint64_t                 samplerWallTicks = 0ULL;
    std::uint32_t                 samplerPeriodUs  = 0U;
    std::uint32_t                 topSites         = 40U;
    std::uint32_t                 topLevel2        = 8U;
    double                        level2MinPct     = 0.5;
    CalleeResolverFn              resolveCallee    = nullptr;
    void*                         resolveCtx       = nullptr;
    const MoveLineCensusSnapshot* census           = nullptr;
};

std::string FormatClassProfileReport(const MoveLineClassProfile& p, std::string* outBrief = nullptr);
std::string FormatReport(const FrameAggregator& fa,
                         const SampleAggregator& sa,
                         const ReportOptions& opt);

} // namespace tas::prof
