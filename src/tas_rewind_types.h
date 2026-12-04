#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS — Rewind Engine Shared Types & Constants
//  - Zero `<windows.h>` dependency so unit tests & engine headers stay clean.
// ============================================================================
#include "state_runtime/mhw_state_types.h"
#include "tas_ipc_protocol.h"
#include "tas_sweetspot.h"
#include "tas_telemetry.h"
#include "tas_types.h"
#include "addr/tas_addr_input.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace tas {

constexpr std::uint32_t kRewindMinBudgetMb      = 256U;
constexpr std::uint32_t kRewindMaxBudgetMb      = 4096U;
constexpr std::uint32_t kRewindDefaultBudgetMb  = 2048U;
constexpr std::uint16_t kRewindMinIntervalF     = 15U;
constexpr std::uint16_t kRewindMaxIntervalF     = 600U;
constexpr std::uint16_t kRewindDefaultIntervalF = 120U;

constexpr std::size_t   kRewindPageSize         = mhw_state::kPageSize;
constexpr std::size_t   kRewindAllocHeaderSize  = mhw_state::kAllocHeaderSize;
constexpr std::uint32_t kRewindPlaybackMagic    = 0x54525031U; // 'TRP1'

inline std::uint32_t ClampRewindBudgetMb(std::uint32_t mb) noexcept {
    if (mb < kRewindMinBudgetMb) return kRewindMinBudgetMb;
    if (mb > kRewindMaxBudgetMb) return kRewindMaxBudgetMb;
    return mb;
}

inline std::uint16_t ClampRewindIntervalF(std::uint32_t intervalF) noexcept {
    if (intervalF < kRewindMinIntervalF) return kRewindMinIntervalF;
    if (intervalF > kRewindMaxIntervalF) return kRewindMaxIntervalF;
    return static_cast<std::uint16_t>(intervalF);
}

inline const char* RewindStatusName(TasRewindStatus st) noexcept {
    switch (st) {
        case TasRewindStatus::Disabled:        return "DISABLED";
        case TasRewindStatus::NoBootDll:       return "NO_BOOT";
        case TasRewindStatus::Dx12Unsupported: return "DX12_RERUN_ONLY";
        case TasRewindStatus::Ready:           return "READY";
        case TasRewindStatus::Capturing:       return "CAPTURING";
        case TasRewindStatus::Restoring:       return "RESTORING";
        case TasRewindStatus::CatchingUp:      return "CATCHING_UP";
        case TasRewindStatus::Failed:          return "FAILED";
        default:                               return "UNKNOWN";
    }
}

struct TasRewindConfig {
    bool          enabled               = true;
    std::uint16_t keyframeIntervalF     = kRewindDefaultIntervalF;
    std::uint32_t ramBudgetMb           = kRewindDefaultBudgetMb;
    bool          diagScan              = false;
    bool          allowLegacyRngPlugins = false;
};

// Direct in-process snapshot of TasEngine playback/recording runtime state
// (replaces Probe 3's external `mhw.tas.probe_state` MIRA service completely).
struct alignas(8) TasRewindPlaybackState {
    std::uint32_t magic;
    std::uint32_t structSize;

    std::uint32_t curFrame;
    std::uint32_t lastActiveFrame;
    std::uint32_t recFpCount;
    std::uint32_t recSnapsCount;

    std::uint64_t virtualSimFrames;
    std::uint64_t virtualBaseMs;
    std::uint32_t virtualBaseWallFrame;
    std::uint8_t  virtualClockAnchored;
    std::uint8_t  lastTickWasActiveSim;
    std::uint8_t  lastTickWasRecording;
    std::uint8_t  lastTickWasPlaying;

    std::uint8_t  lastTickWasLatchStep;
    std::uint8_t  inActiveSimTick;
    std::uint8_t  hasActiveInjectFrame;
    std::uint8_t  hasPrevPlaySnap;
    std::uint8_t  hasFirstDivergence;
    std::uint8_t  latchReleasePending;
    std::uint8_t  pausedFromRecording;
    std::uint8_t  pausedFromPlaying;

    std::uint32_t latchPrevPadOn;
    std::uint16_t latchPrevHotbarOn;
    std::uint8_t  splicedRecording;
    std::uint8_t  pad0;

    std::uint64_t simTickCounter;
    std::uint64_t slowCadenceTick;
    std::uint64_t lastPadTick;
    std::uint64_t lastKbTick;
    std::uint64_t lastMouseTick;
    std::uint64_t lastCmdTick;
    std::uint64_t lastCamTick;
    std::uint64_t lastMainCmdCtrlTick;

    float         padHoldSec[2][32];
    float         kbmHoldSec[addr::kKbActionHoldCount];
    SweetspotStats sweetspotStats;

    TasFrame             activeInjectFrame;
    TasFrame             recTickFrame;
    TasDesyncFingerprint prevPlayFp;
    TasTelemetrySnapshot prevPlaySnap;
    TasFingerprintDiff   firstDivergence;
};
static_assert(std::is_trivially_copyable_v<TasRewindPlaybackState>, "TasRewindPlaybackState must be POD");

using TasRewindArenaHeader   = mhw_state::ArenaHeader;
using TasRewindLiveChunkDesc = mhw_state::LiveChunkDesc;
using TasRewindByteRun       = mhw_state::ByteRun;

// External metadata attached to every keyframe and savestate slot
struct TasRewindExternalState {
    std::vector<TasRewindArenaHeader> arenaHeaders;
    std::vector<std::uint64_t>        wwiseGameObjIds;
    std::vector<std::uint8_t>         miraRngBlob;
    std::vector<std::uint8_t>         thkRuntimeBlob;
    std::vector<std::uint8_t>         critRuntimeBlob;
    TasRewindPlaybackState            tasPlayback{};
    bool                              hasTasPlayback = false;

    std::size_t ApproxBytes() const noexcept {
        return arenaHeaders.size() * sizeof(TasRewindArenaHeader) +
               wwiseGameObjIds.size() * sizeof(std::uint64_t) +
               miraRngBlob.size() + thkRuntimeBlob.size() + critRuntimeBlob.size() +
               sizeof(TasRewindPlaybackState);
    }
};

// Scope guardrail bitmask (Mechanism 4A — re-exported from state_runtime/mhw_state_types.h)
using TasRewindGuardrailFlags = mhw_state::GuardrailFlags;
using mhw_state::kGuardrailNone;
using mhw_state::kGuardrailLoading;
using mhw_state::kGuardrailCutscene;
using mhw_state::kGuardrailQuestChange;
using mhw_state::kGuardrailAreaChange;
using mhw_state::kGuardrailPlayerDead;
using mhw_state::kGuardrailAsyncLoading;
using mhw_state::kGuardrailPlayerPtrChange;
using mhw_state::kGuardrailAutoClearMask;

// Pure Rewind vs RerunTo fallback decision state machine (100% unit-testable)
enum class TasRewindPlanAction : std::uint8_t {
    InstantRestoreExact = 0, // K_target == targetFrame -> instant restore + pause
    RestoreAndCatchup   = 1, // K_target < targetFrame  -> restore K_target + Turbo catch-up
    FallbackRerunTo     = 2, // Fall back cleanly to full RerunTo(targetFrame)
    RejectUnavailable   = 3, // Rewind unavailable & allowRerunFallback == false
    RejectOutOfRange    = 4  // Target outside greenzone / ahead & allowRerunFallback == false
};

struct TasRewindPlanInput {
    bool          enabled            = true;
    bool          bootPresent        = false;
    bool          isD3D12            = false;
    bool          hasKeyframes       = false;
    std::uint32_t ringOldestFrame    = kTasRewindSlotEmpty;
    std::uint32_t ringNewestFrame    = kTasRewindSlotEmpty;
    std::uint32_t bestKeyframeAtOrBefore = kTasRewindSlotEmpty; // Highest keyframe <= targetFrame
    std::uint32_t curFrame           = 0U;
    std::uint32_t targetFrame        = 0U;
    bool          allowRerunFallback = true;
};

struct TasRewindPlanResult {
    TasRewindPlanAction action        = TasRewindPlanAction::RejectUnavailable;
    std::uint32_t       keyframeFrame = kTasRewindSlotEmpty;
    std::uint32_t       catchupFrames = 0U;
    const char*         reason        = "";
};

inline TasRewindPlanResult EvaluateRewindPlan(const TasRewindPlanInput& in) noexcept {
    TasRewindPlanResult out{};
    if (!in.enabled) {
        out.action = in.allowRerunFallback ? TasRewindPlanAction::FallbackRerunTo
                                           : TasRewindPlanAction::RejectUnavailable;
        out.reason = "rewind disabled";
        return out;
    }
    if (in.isD3D12) {
        out.action = in.allowRerunFallback ? TasRewindPlanAction::FallbackRerunTo
                                           : TasRewindPlanAction::RejectUnavailable;
        out.reason = "DX12 unsupported (rerun only)";
        return out;
    }
    if (!in.bootPresent) {
        out.action = in.allowRerunFallback ? TasRewindPlanAction::FallbackRerunTo
                                           : TasRewindPlanAction::RejectUnavailable;
        out.reason = "mhw_tas_boot.dll not active";
        return out;
    }
    if (!in.hasKeyframes || in.ringOldestFrame == kTasRewindSlotEmpty ||
        in.targetFrame < in.ringOldestFrame ||
        in.bestKeyframeAtOrBefore == kTasRewindSlotEmpty ||
        in.bestKeyframeAtOrBefore > in.targetFrame) {
        out.action = in.allowRerunFallback ? TasRewindPlanAction::FallbackRerunTo
                                           : TasRewindPlanAction::RejectOutOfRange;
        out.reason = "target before rewind window";
        return out;
    }
    if (in.targetFrame > in.curFrame) {
        // Allow post-edit forward catch-up ("Rewind -> F[K+off]") whenever a valid keyframe
        // exists at or before curFrame: restoring bestKeyframeAtOrBefore and Turbo-catching up
        // to targetFrame avoids a 15-second full quest restart.
        if (in.bestKeyframeAtOrBefore > in.curFrame) {
            out.action = in.allowRerunFallback ? TasRewindPlanAction::FallbackRerunTo
                                               : TasRewindPlanAction::RejectOutOfRange;
            out.reason = "target ahead of current frame";
            return out;
        }
    }

    out.keyframeFrame = in.bestKeyframeAtOrBefore;
    out.catchupFrames = in.targetFrame - in.bestKeyframeAtOrBefore;
    if (out.catchupFrames == 0U) {
        out.action = TasRewindPlanAction::InstantRestoreExact;
        out.reason = "exact keyframe hit";
    } else if (in.targetFrame > in.curFrame) {
        out.action = TasRewindPlanAction::RestoreAndCatchup;
        out.reason = "keyframe restore + forward catch-up";
    } else {
        out.action = TasRewindPlanAction::RestoreAndCatchup;
        out.reason = "keyframe restore + short catch-up";
    }
    return out;
}

} // namespace tas
