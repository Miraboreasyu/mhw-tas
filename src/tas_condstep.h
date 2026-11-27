#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS Plugin — Condition-Gated Stepping (Zero Hooks)
//  Evaluates deterministic GS / Fatalis telemetry predicates at the end of each
//  simulated tick (`FinalizePreviousActiveSimTick`) for exact 0-overshoot stop.
//  Zero `<windows.h>` dependency; shared by runtime, offline tests & Studio.
// ============================================================================
#include "tas_types.h"

#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace tas {

enum class TasCondStepKind : std::uint8_t {
    None               = 0,
    GsChargeLevel      = 1,  // param = 1..3: stop when gsChargeLevel >= param
    GsOverchargeMargin = 2,  // param = N frames: stop when (overcharge - chargeTimer)*60 <= N
    CancelWindowOpen   = 3,  // stop when cancelOpen != 0 (rising edge if already open at start)
    PlayerActionChange = 4,  // param == 0: plActSet/plActId changed; param > 0: plActId == param
    PlayerIdle         = 5,  // stop when player returns to idle (plActSet==1 && plActId==0)
    HitstopEnter       = 6,  // stop on first frame entering hitstop (hitstopState >= 0 && rem > 0)
    HitstopExit        = 7,  // stop on first frame leaving hitstop (after being inside hitstop)
    EmActionChange     = 8,  // param == 0: emActId changed; param > 0: emActId == param
    EmHeadFlinch       = 9,  // stop when Fatalis head flinch triggers (flinch HP resets upward or hits <= 0)
    EmHeadBreak        = 10, // stop when emHeadBreakCount > start.emHeadBreakCount
    EmPhaseChange      = 11  // stop when emPhase != start.emPhase
};

struct TasCondStepSpec {
    TasCondStepKind kind      = TasCondStepKind::None;
    std::uint8_t    pad0[3]{};
    std::uint32_t   param     = 0U;   // level (1..3), margin frames, or target actId (0 = any change)
    std::uint32_t   maxFrames = 600U; // safety cap (1..36000)
};
static_assert(std::is_trivially_copyable_v<TasCondStepSpec>, "TasCondStepSpec must be POD");
static_assert(sizeof(TasCondStepSpec) == 12, "TasCondStepSpec expected 12 bytes");

struct TasCondStepEvalResult {
    bool triggered = false;
    bool timedOut  = false;
    char reason[128]{};
};

inline const char* CondStepKindName(TasCondStepKind kind) noexcept {
    switch (kind) {
        case TasCondStepKind::None:               return "none";
        case TasCondStepKind::GsChargeLevel:      return "charge";
        case TasCondStepKind::GsOverchargeMargin: return "overcharge";
        case TasCondStepKind::CancelWindowOpen:   return "cancel";
        case TasCondStepKind::PlayerActionChange: return "plact";
        case TasCondStepKind::PlayerIdle:         return "idle";
        case TasCondStepKind::HitstopEnter:       return "hitstop";
        case TasCondStepKind::HitstopExit:        return "hitstop_end";
        case TasCondStepKind::EmActionChange:     return "emact";
        case TasCondStepKind::EmHeadFlinch:       return "flinch";
        case TasCondStepKind::EmHeadBreak:        return "headbreak";
        case TasCondStepKind::EmPhaseChange:      return "phase";
    }
    return "unknown";
}

inline std::uint32_t ClampCondStepMaxFrames(std::uint32_t maxFrames) noexcept {
    if (maxFrames == 0U) return 600U;
    if (maxFrames > 36000U) return 36000U;
    return maxFrames;
}

inline std::string FormatCondStepSpec(const TasCondStepSpec& spec) {
    char buf[96]{};
    switch (spec.kind) {
        case TasCondStepKind::None:
            return "none";
        case TasCondStepKind::GsChargeLevel:
            std::snprintf(buf, sizeof(buf), "charge %u (max %uF)",
                          static_cast<unsigned>(spec.param), static_cast<unsigned>(spec.maxFrames));
            return std::string(buf);
        case TasCondStepKind::GsOverchargeMargin:
            std::snprintf(buf, sizeof(buf), "overcharge %uF (max %uF)",
                          static_cast<unsigned>(spec.param), static_cast<unsigned>(spec.maxFrames));
            return std::string(buf);
        case TasCondStepKind::PlayerActionChange:
        case TasCondStepKind::EmActionChange:
            if (spec.param > 0U) {
                std::snprintf(buf, sizeof(buf), "%s %u (max %uF)",
                              CondStepKindName(spec.kind),
                              static_cast<unsigned>(spec.param),
                              static_cast<unsigned>(spec.maxFrames));
            } else {
                std::snprintf(buf, sizeof(buf), "%s any (max %uF)",
                              CondStepKindName(spec.kind),
                              static_cast<unsigned>(spec.maxFrames));
            }
            return std::string(buf);
        default:
            std::snprintf(buf, sizeof(buf), "%s (max %uF)",
                          CondStepKindName(spec.kind),
                          static_cast<unsigned>(spec.maxFrames));
            return std::string(buf);
    }
}

namespace condstep_detail {

inline std::string ToLowerAscii(const char* s) {
    std::string out;
    if (!s) return out;
    while (*s != '\0') {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*s))));
        ++s;
    }
    return out;
}

inline bool ParseU32Strict(const char* s, std::uint32_t& out) noexcept {
    if (!s || s[0] == '\0') return false;
    std::uint64_t acc = 0ULL;
    for (const char* p = s; *p != '\0'; ++p) {
        if (*p < '0' || *p > '9') return false;
        acc = acc * 10ULL + static_cast<std::uint64_t>(*p - '0');
        if (acc > 0xFFFFFFFFULL) return false;
    }
    out = static_cast<std::uint32_t>(acc);
    return true;
}

inline bool IsHitstopActive(const TasTelemetrySnapshot& s) noexcept {
    return s.hasPlayer != 0U && s.hitstopState >= 0 && s.hitstopRemainingFrames > 0.0f;
}

} // namespace condstep_detail

// Parses CLI tokens for `$rng tas stepuntil <cond> [param] [maxF]`.
inline bool ParseCondStepArgs(int argc,
                              const char* const* argv,
                              TasCondStepSpec& outSpec,
                              std::string* outErr = nullptr) {
    outSpec = TasCondStepSpec{};
    if (argc <= 0 || !argv || !argv[0]) {
        if (outErr) *outErr = "Missing condition (charge|overcharge|cancel|plact|idle|hitstop|hitstop_end|emact|flinch|headbreak|phase)";
        return false;
    }

    const std::string k = condstep_detail::ToLowerAscii(argv[0]);
    int nextIdx = 1;

    if (k == "charge" || k == "chg" || k == "lv") {
        outSpec.kind  = TasCondStepKind::GsChargeLevel;
        outSpec.param = 3U;
        if (nextIdx < argc && argv[nextIdx]) {
            std::uint32_t lv = 0U;
            if (!condstep_detail::ParseU32Strict(argv[nextIdx], lv) || lv < 1U || lv > 3U) {
                if (outErr) *outErr = "Charge level must be 1, 2, or 3";
                return false;
            }
            outSpec.param = lv;
            ++nextIdx;
        }
    } else if (k == "overcharge" || k == "oc") {
        outSpec.kind  = TasCondStepKind::GsOverchargeMargin;
        outSpec.param = 3U;
        if (nextIdx < argc && argv[nextIdx]) {
            std::uint32_t n = 0U;
            if (!condstep_detail::ParseU32Strict(argv[nextIdx], n) || n > 120U) {
                if (outErr) *outErr = "Overcharge margin must be 0..120 frames";
                return false;
            }
            outSpec.param = n;
            ++nextIdx;
        }
    } else if (k == "cancel" || k == "derive" || k == "window") {
        outSpec.kind = TasCondStepKind::CancelWindowOpen;
    } else if (k == "plact" || k == "pl_act") {
        outSpec.kind  = TasCondStepKind::PlayerActionChange;
        outSpec.param = 0U;
        if (nextIdx < argc && argv[nextIdx]) {
            const std::string t = condstep_detail::ToLowerAscii(argv[nextIdx]);
            if (t == "any" || t == "*") {
                ++nextIdx;
            } else {
                std::uint32_t id = 0U;
                if (!condstep_detail::ParseU32Strict(argv[nextIdx], id)) {
                    if (outErr) *outErr = "Invalid player action ID";
                    return false;
                }
                outSpec.param = id;
                ++nextIdx;
            }
        }
    } else if (k == "idle" || k == "plidle") {
        outSpec.kind = TasCondStepKind::PlayerIdle;
    } else if (k == "hitstop" || k == "hs" || k == "hit") {
        outSpec.kind = TasCondStepKind::HitstopEnter;
    } else if (k == "hitstop_end" || k == "hs_end" || k == "hsend" || k == "hit_end") {
        outSpec.kind = TasCondStepKind::HitstopExit;
    } else if (k == "emact" || k == "em_act") {
        outSpec.kind  = TasCondStepKind::EmActionChange;
        outSpec.param = 0U;
        if (nextIdx < argc && argv[nextIdx]) {
            const std::string t = condstep_detail::ToLowerAscii(argv[nextIdx]);
            if (t == "any" || t == "*") {
                ++nextIdx;
            } else {
                std::uint32_t id = 0U;
                if (!condstep_detail::ParseU32Strict(argv[nextIdx], id)) {
                    if (outErr) *outErr = "Invalid monster action ID";
                    return false;
                }
                outSpec.param = id;
                ++nextIdx;
            }
        }
    } else if (k == "flinch" || k == "headflinch") {
        outSpec.kind = TasCondStepKind::EmHeadFlinch;
    } else if (k == "headbreak" || k == "hb" || k == "break") {
        outSpec.kind = TasCondStepKind::EmHeadBreak;
    } else if (k == "phase" || k == "emphase") {
        outSpec.kind = TasCondStepKind::EmPhaseChange;
    } else {
        if (outErr) *outErr = "Unknown condition '" + std::string(argv[0]) + "'";
        return false;
    }

    // Optional trailing maxFrames
    if (nextIdx < argc && argv[nextIdx]) {
        std::uint32_t maxF = 0U;
        if (!condstep_detail::ParseU32Strict(argv[nextIdx], maxF) || maxF == 0U || maxF > 36000U) {
            if (outErr) *outErr = "Invalid maxFrames (expected 1..36000)";
            return false;
        }
        outSpec.maxFrames = maxF;
        ++nextIdx;
    } else {
        outSpec.maxFrames = 600U;
    }

    if (nextIdx < argc) {
        if (outErr) *outErr = "Unexpected extra argument '" + std::string(argv[nextIdx]) + "'";
        return false;
    }
    return true;
}

// Evaluates condition-gated stepping after a simulated tick completes.
// `elapsedFrames` is 1-based (1 after the first stepped frame).
inline TasCondStepEvalResult EvaluateCondStep(const TasCondStepSpec& spec,
                                              const TasTelemetrySnapshot& startSnap,
                                              const TasTelemetrySnapshot& prevSnap,
                                              const TasTelemetrySnapshot& curSnap,
                                              bool sawInsideHitstop,
                                              std::uint32_t elapsedFrames) noexcept {
    TasCondStepEvalResult res{};
    if (spec.kind == TasCondStepKind::None) return res;

    switch (spec.kind) {
        case TasCondStepKind::GsChargeLevel: {
            const std::int32_t targetLv = static_cast<std::int32_t>(
                (spec.param < 1U) ? 1U : ((spec.param > 3U) ? 3U : spec.param));
            if (curSnap.hasGsWeapon && curSnap.gsChargeLevel >= targetLv) {
                const bool startedBelow = (!startSnap.hasGsWeapon || startSnap.gsChargeLevel < targetLv);
                const bool reEntered    = (!prevSnap.hasGsWeapon  || prevSnap.gsChargeLevel < targetLv);
                if (startedBelow || reEntered) {
                    res.triggered = true;
                    std::snprintf(res.reason, sizeof(res.reason),
                                  "GS charge reached Lv%d (timer=%.3f/%.3f) @ F%u (+%uF)",
                                  curSnap.gsChargeLevel,
                                  static_cast<double>(curSnap.gsChargeTimer),
                                  static_cast<double>(curSnap.gsOverchargeTime),
                                  curSnap.frame, elapsedFrames);
                    return res;
                }
            }
            break;
        }
        case TasCondStepKind::GsOverchargeMargin: {
            if (curSnap.hasGsWeapon &&
                curSnap.gsChargeLevel > 0 &&
                curSnap.gsChargeTimer > 0.0f &&
                curSnap.gsOverchargeTime > 0.0f) {
                const float margin    = static_cast<float>(spec.param) + 1e-4f;
                const float remFrames = (curSnap.gsOverchargeTime - curSnap.gsChargeTimer) * 60.0f;
                const bool  prevAbove = (!prevSnap.hasGsWeapon || prevSnap.gsChargeLevel <= 0 ||
                                         prevSnap.gsOverchargeTime <= 0.0f ||
                                         ((prevSnap.gsOverchargeTime - prevSnap.gsChargeTimer) * 60.0f) > margin);
                const bool  startAbove = (!startSnap.hasGsWeapon || startSnap.gsChargeLevel <= 0 ||
                                          startSnap.gsOverchargeTime <= 0.0f ||
                                          ((startSnap.gsOverchargeTime - startSnap.gsChargeTimer) * 60.0f) > margin);
                if (remFrames >= -1.0f && remFrames <= margin && (startAbove || prevAbove)) {
                    res.triggered = true;
                    std::snprintf(res.reason, sizeof(res.reason),
                                  "GS overcharge margin %.1fF <= %uF (Lv%d) @ F%u (+%uF)",
                                  static_cast<double>(remFrames),
                                  static_cast<unsigned>(spec.param),
                                  curSnap.gsChargeLevel,
                                  curSnap.frame, elapsedFrames);
                    return res;
                }
            }
            break;
        }
        case TasCondStepKind::CancelWindowOpen: {
            if (curSnap.hasPlayer && curSnap.cancelOpen != 0U) {
                const bool startedClosed = (!startSnap.hasPlayer || startSnap.cancelOpen == 0U);
                const bool risingEdge    = (!prevSnap.hasPlayer  || prevSnap.cancelOpen == 0U);
                if (startedClosed || risingEdge) {
                    res.triggered = true;
                    std::snprintf(res.reason, sizeof(res.reason),
                                  "PlMotionInput cancel window opened (act=%d:%d) @ F%u (+%uF)",
                                  curSnap.plActSet, curSnap.plActId, curSnap.frame, elapsedFrames);
                    return res;
                }
            }
            break;
        }
        case TasCondStepKind::PlayerActionChange: {
            if (curSnap.hasPlayer) {
                if (spec.param > 0U) {
                    const std::int32_t want = static_cast<std::int32_t>(spec.param);
                    if (curSnap.plActId == want &&
                        (!startSnap.hasPlayer || startSnap.plActId != want ||
                         !prevSnap.hasPlayer  || prevSnap.plActId  != want)) {
                        res.triggered = true;
                        std::snprintf(res.reason, sizeof(res.reason),
                                      "Player action matched %d:%d @ F%u (+%uF)",
                                      curSnap.plActSet, curSnap.plActId, curSnap.frame, elapsedFrames);
                        return res;
                    }
                } else if ((startSnap.hasPlayer &&
                            (curSnap.plActSet != startSnap.plActSet || curSnap.plActId != startSnap.plActId)) ||
                           (!startSnap.hasPlayer && prevSnap.hasPlayer &&
                            (curSnap.plActSet != prevSnap.plActSet || curSnap.plActId != prevSnap.plActId))) {
                    const std::int32_t fromSet = startSnap.hasPlayer ? startSnap.plActSet : prevSnap.plActSet;
                    const std::int32_t fromId  = startSnap.hasPlayer ? startSnap.plActId  : prevSnap.plActId;
                    res.triggered = true;
                    std::snprintf(res.reason, sizeof(res.reason),
                                  "Player action changed %d:%d -> %d:%d @ F%u (+%uF)",
                                  fromSet, fromId,
                                  curSnap.plActSet, curSnap.plActId,
                                  curSnap.frame, elapsedFrames);
                    return res;
                }
            }
            break;
        }
        case TasCondStepKind::PlayerIdle: {
            if (curSnap.hasPlayer && curSnap.plActSet == 1 && curSnap.plActId == 0) {
                const bool startedBusy = (!startSnap.hasPlayer || startSnap.plActSet != 1 || startSnap.plActId != 0);
                const bool prevBusy    = (!prevSnap.hasPlayer  || prevSnap.plActSet  != 1 || prevSnap.plActId  != 0);
                if (startedBusy || prevBusy) {
                    res.triggered = true;
                    std::snprintf(res.reason, sizeof(res.reason),
                                  "Player returned to idle (1:0) @ F%u (+%uF)",
                                  curSnap.frame, elapsedFrames);
                    return res;
                }
            }
            break;
        }
        case TasCondStepKind::HitstopEnter: {
            const bool nowIn = condstep_detail::IsHitstopActive(curSnap);
            const bool prevIn = condstep_detail::IsHitstopActive(prevSnap);
            const bool startIn = condstep_detail::IsHitstopActive(startSnap);
            if (nowIn && (!startIn || !prevIn)) {
                res.triggered = true;
                std::snprintf(res.reason, sizeof(res.reason),
                              "Hitstop entered (state=%d, rem=%.1fF) @ F%u (+%uF)",
                              curSnap.hitstopState,
                              static_cast<double>(curSnap.hitstopRemainingFrames),
                              curSnap.frame, elapsedFrames);
                return res;
            }
            break;
        }
        case TasCondStepKind::HitstopExit: {
            const bool nowIn = condstep_detail::IsHitstopActive(curSnap);
            if (sawInsideHitstop && !nowIn) {
                res.triggered = true;
                std::snprintf(res.reason, sizeof(res.reason),
                              "Hitstop exited (first active frame) @ F%u (+%uF)",
                              curSnap.frame, elapsedFrames);
                return res;
            }
            break;
        }
        case TasCondStepKind::EmActionChange: {
            if (curSnap.hasFatalis) {
                if (spec.param > 0U) {
                    const std::int32_t want = static_cast<std::int32_t>(spec.param);
                    if (curSnap.emActId == want &&
                        (!startSnap.hasFatalis || startSnap.emActId != want ||
                         !prevSnap.hasFatalis  || prevSnap.emActId  != want)) {
                        res.triggered = true;
                        std::snprintf(res.reason, sizeof(res.reason),
                                      "Fatalis action matched %d @ F%u (+%uF)",
                                      curSnap.emActId, curSnap.frame, elapsedFrames);
                        return res;
                    }
                } else if (startSnap.hasFatalis && curSnap.emActId != startSnap.emActId) {
                    res.triggered = true;
                    std::snprintf(res.reason, sizeof(res.reason),
                                  "Fatalis action changed %d -> %d @ F%u (+%uF)",
                                  startSnap.emActId, curSnap.emActId, curSnap.frame, elapsedFrames);
                    return res;
                }
            }
            break;
        }
        case TasCondStepKind::EmHeadFlinch: {
            if (curSnap.hasFatalis && prevSnap.hasFatalis &&
                prevSnap.emHeadFlinchMaxHp > 0.0f && prevSnap.emHeadFlinchCurHp > 0.0f) {
                // Fatalis head flinch resets curFlinchHp upward (back to maxHp) or drops <= 0
                const bool resetUp = (curSnap.emHeadFlinchCurHp > prevSnap.emHeadFlinchCurHp + 1.0f);
                const bool hitZero = (curSnap.emHeadFlinchCurHp <= 0.0f);
                if (resetUp || hitZero) {
                    res.triggered = true;
                    std::snprintf(res.reason, sizeof(res.reason),
                                  "Fatalis head flinch triggered (%.0f -> %.0f) @ F%u (+%uF)",
                                  static_cast<double>(prevSnap.emHeadFlinchCurHp),
                                  static_cast<double>(curSnap.emHeadFlinchCurHp),
                                  curSnap.frame, elapsedFrames);
                    return res;
                }
            }
            break;
        }
        case TasCondStepKind::EmHeadBreak: {
            if (curSnap.hasFatalis && startSnap.hasFatalis &&
                curSnap.emHeadBreakCount > startSnap.emHeadBreakCount) {
                res.triggered = true;
                std::snprintf(res.reason, sizeof(res.reason),
                              "Fatalis head break #%d triggered @ F%u (+%uF)",
                              curSnap.emHeadBreakCount, curSnap.frame, elapsedFrames);
                return res;
            }
            break;
        }
        case TasCondStepKind::EmPhaseChange: {
            if (curSnap.hasFatalis && startSnap.hasFatalis &&
                curSnap.emPhase != startSnap.emPhase) {
                res.triggered = true;
                std::snprintf(res.reason, sizeof(res.reason),
                              "Fatalis phase changed P%d -> P%d @ F%u (+%uF)",
                              startSnap.emPhase + 1, curSnap.emPhase + 1,
                              curSnap.frame, elapsedFrames);
                return res;
            }
            break;
        }
        case TasCondStepKind::None:
        default:
            break;
    }

    const std::uint32_t maxF = ClampCondStepMaxFrames(spec.maxFrames);
    if (elapsedFrames >= maxF) {
        res.timedOut = true;
        std::snprintf(res.reason, sizeof(res.reason),
                      "Condition '%s' timed out after %uF @ F%u",
                      CondStepKindName(spec.kind),
                      static_cast<unsigned>(elapsedFrames),
                      curSnap.frame);
    }
    return res;
}

} // namespace tas
