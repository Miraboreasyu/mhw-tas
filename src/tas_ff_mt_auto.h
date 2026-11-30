#pragma once
// ============================================================================
//  MHW:I 15.23 TAS Core — Bounded Deterministic 1x Scoped-MT Auto Detector
//  Pure C++17, zero-<windows.h>, lock-free fixed-point telemetry snapshot.
//
//  Measures main-thread CPU work (Hook #0 orig exit -> Hook #9 sMhRender::move
//  exit) strictly excluding sMain::updateTiming limiter wait and DXGI Present
//  VSync wait, preventing false triggers on 60Hz VSync or GPU-bound machines.
// ============================================================================
#include <atomic>
#include <cctype>
#include <cstdint>

namespace tas {

enum class TasFfMt1xMode : std::uint8_t {
    Off  = 0, // Pure single-threaded during 1x Recording & Playback (Turbo FF only)
    Auto = 1, // Start 1T; one-way session latch ON when CPU frame budget nears overload
    On   = 2  // Always engage Scoped-MT during solo 1x Recording & Playback
};

inline constexpr std::uint32_t kFfMtAutoWarmupFrames       = 20U;
inline constexpr std::uint32_t kFfMtAutoHotIncrement       = 2U;
inline constexpr std::uint32_t kFfMtAutoCoolDecrement      = 1U;
inline constexpr std::uint32_t kFfMtAutoTriggerScore       = 12U;
inline constexpr double        kFfMtAutoCpuRatio           = 0.85;
inline constexpr double        kFfMtAutoTotalOvershootRatio = 1.06;
inline constexpr double        kFfMtAutoBorderlineCpuRatio = 0.60;
inline constexpr double        kFfMtAutoFallbackTotalRatio = 1.08;
inline constexpr double        kFfMtAutoOutlierMinMs       = 250.0;
inline constexpr double        kFfMtAutoOutlierBudgetMul   = 5.0;

inline const char* FfMt1xModeName(TasFfMt1xMode mode) noexcept {
    switch (mode) {
    case TasFfMt1xMode::Off:  return "off";
    case TasFfMt1xMode::Auto: return "auto";
    case TasFfMt1xMode::On:   return "on";
    default:                  return "auto";
    }
}

namespace detail {
inline bool FfMt1xStrIEqAscii(const char* a, const char* b) noexcept {
    if (!a || !b) return false;
    while (*a && *b) {
        if (std::tolower(static_cast<unsigned char>(*a++)) !=
            std::tolower(static_cast<unsigned char>(*b++))) {
            return false;
        }
    }
    return *a == '\0' && *b == '\0';
}

inline std::uint32_t FfMtMsToX100(double ms) noexcept {
    if (!(ms > 0.0)) return 0U;
    const double scaled = ms * 100.0 + 0.5;
    if (scaled >= 6000000.0) return 6000000U;
    return static_cast<std::uint32_t>(scaled);
}
} // namespace detail

inline bool ParseFfMt1xMode(const char* raw, TasFfMt1xMode& out, bool allowNumeric = true) noexcept {
    if (!raw || raw[0] == '\0') return false;
    if (detail::FfMt1xStrIEqAscii(raw, "off") ||
        detail::FfMt1xStrIEqAscii(raw, "ff") ||
        detail::FfMt1xStrIEqAscii(raw, "ff_only") ||
        detail::FfMt1xStrIEqAscii(raw, "ffonly") ||
        detail::FfMt1xStrIEqAscii(raw, "turbo") ||
        detail::FfMt1xStrIEqAscii(raw, "false") ||
        detail::FfMt1xStrIEqAscii(raw, "none") ||
        detail::FfMt1xStrIEqAscii(raw, "st") ||
        (allowNumeric && detail::FfMt1xStrIEqAscii(raw, "0"))) {
        out = TasFfMt1xMode::Off;
        return true;
    }
    if (detail::FfMt1xStrIEqAscii(raw, "auto") ||
        detail::FfMt1xStrIEqAscii(raw, "adaptive") ||
        detail::FfMt1xStrIEqAscii(raw, "default") ||
        (allowNumeric && detail::FfMt1xStrIEqAscii(raw, "1"))) {
        out = TasFfMt1xMode::Auto;
        return true;
    }
    if (detail::FfMt1xStrIEqAscii(raw, "on") ||
        detail::FfMt1xStrIEqAscii(raw, "all") ||
        detail::FfMt1xStrIEqAscii(raw, "always") ||
        detail::FfMt1xStrIEqAscii(raw, "true") ||
        detail::FfMt1xStrIEqAscii(raw, "1x") ||
        (allowNumeric && detail::FfMt1xStrIEqAscii(raw, "2"))) {
        out = TasFfMt1xMode::On;
        return true;
    }
    return false;
}

struct FfMtAutoSample {
    bool          valid        = false;
    bool          hasCpuWork   = false;
    double        cpuWorkMs    = 0.0;
    double        totalFrameMs = 0.0;
    double        budgetMs     = 16.6667;
    std::uint32_t frameIdx     = 0U;
};

struct FfMtAutoSnapshot {
    bool          latched         = false;
    std::uint32_t score           = 0U;
    std::uint32_t warmupRemaining = 0U;
    std::uint32_t triggerFrame    = 0U;
    double        lastCpuMs       = 0.0;
    double        lastTotalMs     = 0.0;
    double        triggerCpuMs    = 0.0;
    double        triggerTotalMs  = 0.0;
    double        triggerBudgetMs = 0.0;
    bool          triggerUsedCpu  = false;
};

// Main-thread-only QPC markers captured across Hook #0 orig exit -> Hook #9 exit -> next Hook #0 entry.
struct FfMtAutoTimingState {
    bool          prevFrameArmed  = false;
    bool          armRenderMark   = false;
    std::uint64_t prevEnterQpc    = 0ULL;
    std::uint64_t prevPostOrigQpc = 0ULL;
    std::uint64_t renderMoveEndQpc = 0ULL;
    float         prevTargetFps   = 60.0f;

    void Clear() noexcept {
        prevFrameArmed   = false;
        armRenderMark    = false;
        prevEnterQpc     = 0ULL;
        prevPostOrigQpc  = 0ULL;
        renderMoveEndQpc = 0ULL;
        prevTargetFps    = 60.0f;
    }
};

class FfMtAutoDetector {
public:
    FfMtAutoDetector() noexcept = default;

    // Resets the entire session state (called on Stop/Abort/Idle/QuestLeave/StartRec/StartPlay/Frame0/Reset).
    void ResetSession() noexcept {
        latched_.store(false, std::memory_order_release);
        score_.store(0U, std::memory_order_release);
        warmupRemaining_.store(kFfMtAutoWarmupFrames, std::memory_order_release);
        triggerFrame_.store(0U, std::memory_order_release);
        lastCpuX100_.store(0U, std::memory_order_release);
        lastTotalX100_.store(0U, std::memory_order_release);
        triggerCpuX100_.store(0U, std::memory_order_release);
        triggerTotalX100_.store(0U, std::memory_order_release);
        triggerBudgetX100_.store(0U, std::memory_order_release);
        triggerUsedCpu_.store(false, std::memory_order_release);
    }

    // Clears only transient sampling window/score (preserves one-way latch across Pause/Step/TakeOver).
    void ResetTransient() noexcept {
        score_.store(0U, std::memory_order_release);
        warmupRemaining_.store(kFfMtAutoWarmupFrames, std::memory_order_release);
    }

    bool IsLatched() const noexcept {
        return latched_.load(std::memory_order_acquire);
    }

    // Evaluates one completed 1x frame sample. Returns true ONLY on the frame
    // that transitions `latched_` from false to true.
    bool ObserveSample(const FfMtAutoSample& s) noexcept {
        if (!s.valid || latched_.load(std::memory_order_acquire) || !(s.budgetMs > 0.1)) {
            return false;
        }
        const double scaledOutlier = s.budgetMs * kFfMtAutoOutlierBudgetMul;
        const double outlierMax = (scaledOutlier > kFfMtAutoOutlierMinMs) ? scaledOutlier : kFfMtAutoOutlierMinMs;
        if (!(s.totalFrameMs > 0.0) || s.totalFrameMs > outlierMax) {
            return false;
        }
        if (s.hasCpuWork && (!(s.cpuWorkMs > 0.0) || s.cpuWorkMs > outlierMax)) {
            return false;
        }

        lastTotalX100_.store(detail::FfMtMsToX100(s.totalFrameMs), std::memory_order_release);
        if (s.hasCpuWork) {
            lastCpuX100_.store(detail::FfMtMsToX100(s.cpuWorkMs), std::memory_order_release);
        }

        const std::uint32_t warm = warmupRemaining_.load(std::memory_order_acquire);
        if (warm > 0U) {
            warmupRemaining_.store(warm - 1U, std::memory_order_release);
            return false;
        }

        const bool hot = s.hasCpuWork
            ? ((s.cpuWorkMs >= s.budgetMs * kFfMtAutoCpuRatio) ||
               (s.totalFrameMs >= s.budgetMs * kFfMtAutoTotalOvershootRatio &&
                s.cpuWorkMs >= s.budgetMs * kFfMtAutoBorderlineCpuRatio))
            : (s.totalFrameMs >= s.budgetMs * kFfMtAutoFallbackTotalRatio);

        std::uint32_t sc = score_.load(std::memory_order_acquire);
        if (hot) {
            sc += kFfMtAutoHotIncrement;
            if (sc > kFfMtAutoTriggerScore) sc = kFfMtAutoTriggerScore;
        } else {
            sc = (sc > kFfMtAutoCoolDecrement) ? (sc - kFfMtAutoCoolDecrement) : 0U;
        }
        score_.store(sc, std::memory_order_release);

        if (sc >= kFfMtAutoTriggerScore) {
            triggerFrame_.store(s.frameIdx, std::memory_order_release);
            triggerCpuX100_.store(s.hasCpuWork ? detail::FfMtMsToX100(s.cpuWorkMs) : 0U, std::memory_order_release);
            triggerTotalX100_.store(detail::FfMtMsToX100(s.totalFrameMs), std::memory_order_release);
            triggerBudgetX100_.store(detail::FfMtMsToX100(s.budgetMs), std::memory_order_release);
            triggerUsedCpu_.store(s.hasCpuWork, std::memory_order_release);
            latched_.store(true, std::memory_order_release);
            return true;
        }
        return false;
    }

    FfMtAutoSnapshot Snapshot() const noexcept {
        FfMtAutoSnapshot out{};
        out.latched         = latched_.load(std::memory_order_acquire);
        out.score           = score_.load(std::memory_order_acquire);
        out.warmupRemaining = warmupRemaining_.load(std::memory_order_acquire);
        out.triggerFrame    = triggerFrame_.load(std::memory_order_acquire);
        out.lastCpuMs       = static_cast<double>(lastCpuX100_.load(std::memory_order_acquire)) / 100.0;
        out.lastTotalMs     = static_cast<double>(lastTotalX100_.load(std::memory_order_acquire)) / 100.0;
        out.triggerCpuMs    = static_cast<double>(triggerCpuX100_.load(std::memory_order_acquire)) / 100.0;
        out.triggerTotalMs  = static_cast<double>(triggerTotalX100_.load(std::memory_order_acquire)) / 100.0;
        out.triggerBudgetMs = static_cast<double>(triggerBudgetX100_.load(std::memory_order_acquire)) / 100.0;
        out.triggerUsedCpu  = triggerUsedCpu_.load(std::memory_order_acquire);
        return out;
    }

private:
    std::atomic<bool>          latched_{ false };
    std::atomic<std::uint32_t> score_{ 0U };
    std::atomic<std::uint32_t> warmupRemaining_{ kFfMtAutoWarmupFrames };
    std::atomic<std::uint32_t> triggerFrame_{ 0U };
    std::atomic<std::uint32_t> lastCpuX100_{ 0U };
    std::atomic<std::uint32_t> lastTotalX100_{ 0U };
    std::atomic<std::uint32_t> triggerCpuX100_{ 0U };
    std::atomic<std::uint32_t> triggerTotalX100_{ 0U };
    std::atomic<std::uint32_t> triggerBudgetX100_{ 0U };
    std::atomic<bool>          triggerUsedCpu_{ false };
};

} // namespace tas
