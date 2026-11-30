#pragma once
// ============================================================================
//  MHW:I 15.23 TAS Dev Tools — Opt-in Phase Profiler State Struct
// ============================================================================
#include "../tas_config_macros.h"

#if TAS_DEV_TOOLS
#include "../tas_ff_mt.h"
#include "../tas_profiler.h"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>

namespace tas {

struct TasDevProfState {
    std::atomic<bool>          enabled{ false };
    std::atomic<bool>          stopReq{ false };
    std::atomic<bool>          skipNextFrame{ true };
    std::atomic<bool>          l2Ready{ false };
    std::atomic<std::uint32_t> periodUs{ 500U };
    std::atomic<std::uint32_t> mainTid{ 0U };
    std::atomic<std::uintptr_t> mainStackBase{ 0U };
    std::atomic<std::uintptr_t> mainStackLimit{ 0U };
    std::atomic<std::uintptr_t> mainSlot{ 0U };
    std::atomic<std::uint64_t> renderDispTicks{ 0ULL };
    std::atomic<std::uint64_t> renderDispCalls{ 0ULL };
    std::atomic<bool>          renderThreadActive{ false };
    std::atomic<std::uint64_t> samplerStartQpc{ 0ULL };
    std::atomic<std::uint64_t> samplerLastQpc{ 0ULL };
    void*                      thread = nullptr;
    void*                      stopEvent = nullptr;
    std::uint64_t              qpcFreq = 1ULL;
    std::mutex                 lifecycleMx;
    mutable std::mutex         mx;
    prof::FrameAggregator      frames{};
    prof::SampleAggregator     samples{};
    std::atomic<bool>          censusNeeded{ false };
    prof::MoveLineCensusSnapshot census{};
    bool                       ffMtBaseValid = false;
    FfMtStatusSnapshot         ffMtBase{};
    std::uint64_t              shadowCullSkipBase = 0ULL;
    std::uint64_t              drawModelSkipBase = 0ULL;
    std::uint64_t              networkMoveSkipBase = 0ULL;
    std::uint64_t              matCbSkipBase = 0ULL;
    std::uint64_t              effDrawSkipBase = 0ULL;
    std::uint64_t              instDrawSkipBase = 0ULL;
    std::uint64_t              wwiseSkipBase = 0ULL;
    std::uint64_t              wwiseQ1DropBase = 0ULL;
    std::uint64_t              wwiseWaitTicksBase = 0ULL;
    std::atomic<std::uint32_t> activeMoveLine{ 0xFFFFFFFFU };
    std::atomic<std::uint32_t> classCaptureLine{ 0xFFFFFFFFU };
    std::uint32_t              classCaptureRetries = 0U;
    std::string                lastClassReport;
    std::atomic<std::uint32_t> ffMtWindowMaxEff{ 1U };
    std::atomic<std::uint8_t>  ffMtWindowTurboBlocked{ static_cast<std::uint8_t>(FfMtBlockReason::None) };
    prof::FrameMarks           marks{};
    prof::FrameExtras          extras{};
    std::uint32_t              contactsDepth = 0U;
    bool                       l2Ok[prof::kLevel2SpecCount]{};
    bool                       l2Hooked[prof::kLevel2SpecCount]{};
    std::atomic<std::uintptr_t> hookedL2Slot[prof::kLevel2SpecCount]{};
    std::int16_t               siteL2[prof::kStSiteCount]{};
    bool                       lineL3Ok = false;
    std::uint32_t              l2OkCount = 0U;
};

} // namespace tas
#endif // TAS_DEV_TOOLS
