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
    GsOverchargeMargin = 2,  // param = N frames: stop when (overcharge - chargeTimer)*targetFps <= N
    CancelWindowOpen   = 3,  // param = TasCancelStepFilter (0=AnyExec, 1=ChargeY, 2=ChargeYBuf, 3=TackleB, ...)
    PlayerActionChange = 4,  // param == 0: plActSet/plActId changed; param > 0: plActId == param
    PlayerIdle         = 5,  // stop when player returns to idle (plActSet==1 && plActId==0)
    HitstopEnter       = 6,  // stop on first frame entering true hitstop freeze/ramp (excludes Post scale=1.0)
    HitstopExit        = 7,  // stop on first active frame leaving hitstop freeze/ramp (excludes Post)
    EmActionChange     = 8,  // param == 0: emActId changed; param > 0: emActId == param
    EmHeadFlinch       = 9,  // Universal Part Flinch: param = 0..15 (Part 1..16) or kCondPartAny (any part)
    EmHeadBreak        = 10, // Universal Part Break : param = 0..15 (Break #1..16 / breakId) or kCondPartAny (any break)
    EmPhaseChange      = 11  // Fatalis phase change: stop when emPhase != start.emPhase
};

// Sentinel `TasCondStepSpec::param` for EmHeadFlinch / EmHeadBreak matching ANY monster part
constexpr std::uint32_t kCondPartAny = 0xFFFFFFFFU;

// Granular sub-type for `TasCondStepKind::CancelWindowOpen` passed in `TasCondStepSpec::param`
enum class TasCancelStepFilter : std::uint32_t {
    AnyExec    = 0U,  // Any combat cancel/derive EXEC window (kCancelMaskAllCombat)
    ChargeY    = 1U,  // Next Charge / Primary Attack EXEC (Y / LMB)
    ChargeYBuf = 2U,  // Next Charge / Primary Attack PRE-INPUT BUFFER (Y / LMB)
    TackleB    = 3U,  // Tackle / Wide Slash EXEC (B / RMB)
    TackleBBuf = 4U,  // Tackle / Wide Slash PRE-INPUT BUFFER (B / RMB)
    RollA      = 5U,  // Dodge / Roll / Hop EXEC (A / Space)
    RollABuf   = 6U,  // Dodge / Roll / Hop PRE-INPUT BUFFER (A / Space)
    Slinger    = 7U,  // Slinger Burst / Aim Combo EXEC (LT / L2)
    GuardRT    = 8U,  // Guard / Special EXEC (RT / R2)
    SheatheRB  = 9U,  // Sheathe / Dash / Item EXEC (RB / X)
    Move       = 10U, // Walk / Move Recovery EXEC (L-Stick)
    YB         = 11U  // Rising Slash / Kick EXEC (Y+B)
};

inline const char* CancelStepFilterName(std::uint32_t param) noexcept {
    switch (static_cast<TasCancelStepFilter>(param)) {
        case TasCancelStepFilter::AnyExec:    return "any";
        case TasCancelStepFilter::ChargeY:    return "charge";
        case TasCancelStepFilter::ChargeYBuf: return "charge_buf";
        case TasCancelStepFilter::TackleB:    return "tackle";
        case TasCancelStepFilter::TackleBBuf: return "tackle_buf";
        case TasCancelStepFilter::RollA:      return "roll";
        case TasCancelStepFilter::RollABuf:   return "roll_buf";
        case TasCancelStepFilter::Slinger:    return "slinger";
        case TasCancelStepFilter::GuardRT:    return "guard";
        case TasCancelStepFilter::SheatheRB:  return "sheathe";
        case TasCancelStepFilter::Move:       return "move";
        case TasCancelStepFilter::YB:         return "yb";
    }
    return "any";
}

struct TasCondStepSpec {
    TasCondStepKind kind      = TasCondStepKind::None;
    std::uint8_t    pad0[3]{};
    std::uint32_t   param     = 0U;   // level (1..3), margin frames, cancel filter, or target actId (0 = any change)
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
        case TasCondStepKind::EmHeadBreak:        return "partbreak";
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
        case TasCondStepKind::CancelWindowOpen:
            std::snprintf(buf, sizeof(buf), "cancel:%s (max %uF)",
                          CancelStepFilterName(spec.param), static_cast<unsigned>(spec.maxFrames));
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
        case TasCondStepKind::EmHeadFlinch:
        case TasCondStepKind::EmHeadBreak:
            if (spec.param == kCondPartAny) {
                std::snprintf(buf, sizeof(buf), "%s any (max %uF)",
                              CondStepKindName(spec.kind),
                              static_cast<unsigned>(spec.maxFrames));
            } else {
                std::snprintf(buf, sizeof(buf), "%s P%u (max %uF)",
                              CondStepKindName(spec.kind),
                              static_cast<unsigned>(spec.param + 1U),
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

// Verified in `uHuman::updateHitstop` (`0x141F5F37D..0x141F5F488`):
//   state 0 (PRE)  : full freeze/slowdown (`hitstopScale` < 1.0)
//   state 1 (RAMP) : easing back toward 1.0x (`hitstopScale` < 1.0 until complete)
//   state 2 (POST) : `hitstopScale` is ALREADY `1.0f` (normal movement speed; NOT frozen!)
inline bool IsHitstopActive(const TasTelemetrySnapshot& s) noexcept {
    if (s.hasPlayer == 0U) return false;
    if (s.hitstopState == 0) return true;
    if (s.hitstopState == 1) {
        return (s.hitstopScale < 0.999f) || (s.hitstopRemainingFrames > 0.0f);
    }
    return false;
}

inline bool IsCancelFilterOpen(const TasTelemetrySnapshot& s, std::uint32_t filterParam) noexcept {
    if (s.hasPlayer == 0U) return false;
    const std::uint32_t exec = s.cancelExecMask;
    const std::uint32_t buf  = s.cancelBufMask;
    switch (static_cast<TasCancelStepFilter>(filterParam)) {
        case TasCancelStepFilter::AnyExec:
            if ((exec & kCancelMaskAllCombat) != 0U) return true;
            // Backwards compatibility for synthetic snapshots that only set `cancelOpen`
            return (exec == 0U && buf == 0U && s.cancelOpen != 0U);
        case TasCancelStepFilter::ChargeY:    return (exec & kCancelMaskChargeY) != 0U;
        case TasCancelStepFilter::ChargeYBuf: return (buf  & kCancelMaskChargeY) != 0U;
        case TasCancelStepFilter::TackleB:    return (exec & kCancelMaskTackleB) != 0U;
        case TasCancelStepFilter::TackleBBuf: return (buf  & kCancelMaskTackleB) != 0U;
        case TasCancelStepFilter::RollA:      return (exec & kCancelMaskRollA) != 0U;
        case TasCancelStepFilter::RollABuf:   return (buf  & kCancelMaskRollA) != 0U;
        case TasCancelStepFilter::Slinger:    return (exec & kCancelMaskSlinger) != 0U;
        case TasCancelStepFilter::GuardRT:    return (exec & kCancelMaskGuardRT) != 0U;
        case TasCancelStepFilter::SheatheRB:  return (exec & kCancelMaskSheatheRB) != 0U;
        case TasCancelStepFilter::Move:       return (exec & kCancelMaskMove) != 0U;
        case TasCancelStepFilter::YB:         return (exec & kCancelMaskYB) != 0U;
    }
    return (exec & kCancelMaskAllCombat) != 0U;
}

inline bool ParseCancelFilterToken(const std::string& t, std::uint32_t& outFilter) noexcept {
    if (t == "any" || t == "*" || t == "all") { outFilter = static_cast<std::uint32_t>(TasCancelStepFilter::AnyExec); return true; }
    if (t == "charge" || t == "chg" || t == "y" || t == "atk1" || t == "nextchg") { outFilter = static_cast<std::uint32_t>(TasCancelStepFilter::ChargeY); return true; }
    if (t == "charge_buf" || t == "chg_buf" || t == "y_buf" || t == "ybuf" || t == "chgbuf") { outFilter = static_cast<std::uint32_t>(TasCancelStepFilter::ChargeYBuf); return true; }
    if (t == "tackle" || t == "b" || t == "atk2" || t == "wide") { outFilter = static_cast<std::uint32_t>(TasCancelStepFilter::TackleB); return true; }
    if (t == "tackle_buf" || t == "b_buf" || t == "bbuf") { outFilter = static_cast<std::uint32_t>(TasCancelStepFilter::TackleBBuf); return true; }
    if (t == "roll" || t == "dodge" || t == "evade" || t == "a") { outFilter = static_cast<std::uint32_t>(TasCancelStepFilter::RollA); return true; }
    if (t == "roll_buf" || t == "dodge_buf" || t == "a_buf" || t == "abuf") { outFilter = static_cast<std::uint32_t>(TasCancelStepFilter::RollABuf); return true; }
    if (t == "slinger" || t == "sling" || t == "lt" || t == "aim") { outFilter = static_cast<std::uint32_t>(TasCancelStepFilter::Slinger); return true; }
    if (t == "guard" || t == "rt" || t == "block") { outFilter = static_cast<std::uint32_t>(TasCancelStepFilter::GuardRT); return true; }
    if (t == "sheathe" || t == "dash" || t == "rb" || t == "item") { outFilter = static_cast<std::uint32_t>(TasCancelStepFilter::SheatheRB); return true; }
    if (t == "move" || t == "walk") { outFilter = static_cast<std::uint32_t>(TasCancelStepFilter::Move); return true; }
    if (t == "yb" || t == "y+b" || t == "kick" || t == "rising") { outFilter = static_cast<std::uint32_t>(TasCancelStepFilter::YB); return true; }
    return false;
}

inline bool ParsePartSelectorToken(const std::string& t, std::uint32_t& outPartIdx) noexcept {
    if (t == "any" || t == "*" || t == "all") {
        outPartIdx = kCondPartAny;
        return true;
    }
    if (t == "head") {
        outPartIdx = 0U;
        return true;
    }
    const char* numStr = nullptr;
    if (t.size() > 4U && t.compare(0U, 4U, "part") == 0) {
        numStr = t.c_str() + 4U;
    } else if (t.size() > 1U && (t[0] == 'p' || t[0] == '#')) {
        numStr = t.c_str() + 1U;
    }
    if (numStr != nullptr) {
        std::uint32_t n = 0U;
        if (ParseU32Strict(numStr, n) && n >= 1U && n <= kTasMaxMonsterParts) {
            outPartIdx = n - 1U;
            return true;
        }
    }
    return false;
}

inline const TasPartBreakInfo* FindPartBreakById(const TasTelemetrySnapshot& snap,
                                                 std::int32_t breakId) noexcept {
    const std::uint32_t cnt = (snap.emPartBreakCount > kTasMaxMonsterParts)
        ? kTasMaxMonsterParts : static_cast<std::uint32_t>(snap.emPartBreakCount);
    for (std::uint32_t i = 0U; i < cnt; ++i) {
        if (snap.emPartsBreak[i].breakId == breakId) {
            return &snap.emPartsBreak[i];
        }
    }
    return nullptr;
}

} // namespace condstep_detail

// Parses CLI tokens for `$rng tas stepuntil <cond> [param] [maxF]`.
inline bool ParseCondStepArgs(int argc,
                              const char* const* argv,
                              TasCondStepSpec& outSpec,
                              std::string* outErr = nullptr) {
    outSpec = TasCondStepSpec{};
    if (argc <= 0 || !argv || !argv[0]) {
        if (outErr) *outErr = "Missing condition (charge|overcharge|cancel|plact|idle|hitstop|hitstop_end|emact|flinch|partbreak|phase)";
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
        outSpec.kind  = TasCondStepKind::CancelWindowOpen;
        outSpec.param = static_cast<std::uint32_t>(TasCancelStepFilter::AnyExec);
        if (nextIdx < argc && argv[nextIdx]) {
            std::uint32_t parsedFilter = 0U;
            const std::string t = condstep_detail::ToLowerAscii(argv[nextIdx]);
            if (condstep_detail::ParseCancelFilterToken(t, parsedFilter)) {
                outSpec.param = parsedFilter;
                ++nextIdx;
            } else {
                // If not a pure integer maxFrames, reject invalid cancel sub-type explicitly
                std::uint32_t maybeMax = 0U;
                if (!condstep_detail::ParseU32Strict(argv[nextIdx], maybeMax)) {
                    if (outErr) *outErr = "Unknown cancel window filter '" + std::string(argv[nextIdx]) +
                        "' (use: any|charge|charge_buf|tackle|tackle_buf|roll|roll_buf|slinger|guard|sheathe|move|yb)";
                    return false;
                }
            }
        }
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
    } else if (k == "flinch" || k == "partflinch" || k == "headflinch") {
        outSpec.kind  = TasCondStepKind::EmHeadFlinch;
        outSpec.param = (k == "headflinch") ? 0U : kCondPartAny;
        if (nextIdx < argc && argv[nextIdx]) {
            std::uint32_t partIdx = 0U;
            const std::string t = condstep_detail::ToLowerAscii(argv[nextIdx]);
            if (condstep_detail::ParsePartSelectorToken(t, partIdx)) {
                outSpec.param = partIdx;
                ++nextIdx;
            } else {
                std::uint32_t maybeMax = 0U;
                if (!condstep_detail::ParseU32Strict(argv[nextIdx], maybeMax)) {
                    if (outErr) *outErr = "Invalid part selector '" + std::string(argv[nextIdx]) +
                        "' (use: any|p1..p16|part1..part16)";
                    return false;
                }
            }
        }
    } else if (k == "partbreak" || k == "break" || k == "headbreak" || k == "hb") {
        outSpec.kind  = TasCondStepKind::EmHeadBreak;
        outSpec.param = (k == "headbreak" || k == "hb") ? 0U : kCondPartAny;
        if (nextIdx < argc && argv[nextIdx]) {
            std::uint32_t partIdx = 0U;
            const std::string t = condstep_detail::ToLowerAscii(argv[nextIdx]);
            if (condstep_detail::ParsePartSelectorToken(t, partIdx)) {
                outSpec.param = partIdx;
                ++nextIdx;
            } else {
                std::uint32_t maybeMax = 0U;
                if (!condstep_detail::ParseU32Strict(argv[nextIdx], maybeMax)) {
                    if (outErr) *outErr = "Invalid part selector '" + std::string(argv[nextIdx]) +
                        "' (use: any|p1..p16|part1..part16)";
                    return false;
                }
            }
        }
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
                                              std::uint32_t elapsedFrames,
                                              float targetFps = 60.0f) noexcept {
    TasCondStepEvalResult res{};
    if (spec.kind == TasCondStepKind::None) return res;
    const float safeFps = (std::isfinite(targetFps) && targetFps >= 30.0f && targetFps <= 240.0f)
        ? targetFps : 60.0f;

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
                const float remFrames = (curSnap.gsOverchargeTime - curSnap.gsChargeTimer) * safeFps;
                const bool  prevAbove = (!prevSnap.hasGsWeapon || prevSnap.gsChargeLevel <= 0 ||
                                         prevSnap.gsOverchargeTime <= 0.0f ||
                                         ((prevSnap.gsOverchargeTime - prevSnap.gsChargeTimer) * safeFps) > margin);
                const bool  startAbove = (!startSnap.hasGsWeapon || startSnap.gsChargeLevel <= 0 ||
                                          startSnap.gsOverchargeTime <= 0.0f ||
                                          ((startSnap.gsOverchargeTime - startSnap.gsChargeTimer) * safeFps) > margin);
                if (remFrames >= -1.0f && remFrames <= margin && (startAbove || prevAbove)) {
                    res.triggered = true;
                    std::snprintf(res.reason, sizeof(res.reason),
                                  "GS overcharge margin %.1fF <= %uF @ %.0fFPS (Lv%d) @ F%u (+%uF)",
                                  static_cast<double>(remFrames),
                                  static_cast<unsigned>(spec.param),
                                  static_cast<double>(safeFps),
                                  curSnap.gsChargeLevel,
                                  curSnap.frame, elapsedFrames);
                    return res;
                }
            }
            break;
        }
        case TasCondStepKind::CancelWindowOpen: {
            const bool nowOpen = condstep_detail::IsCancelFilterOpen(curSnap, spec.param);
            if (nowOpen) {
                const bool startedClosed = !condstep_detail::IsCancelFilterOpen(startSnap, spec.param);
                const bool risingEdge    = !condstep_detail::IsCancelFilterOpen(prevSnap,  spec.param);
                if (startedClosed || risingEdge) {
                    res.triggered = true;
                    std::snprintf(res.reason, sizeof(res.reason),
                                  "Cancel [%s] opened (act=%d:%d) @ F%u (+%uF)",
                                  CancelStepFilterName(spec.param),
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
                              "Hitstop freeze entered (state=%d, scale=%.2fx, rem=%.1fF) @ F%u (+%uF)",
                              curSnap.hitstopState,
                              static_cast<double>(curSnap.hitstopScale),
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
                              "Hitstop freeze exited (first 1.0x frame, state=%d) @ F%u (+%uF)",
                              curSnap.hitstopState, curSnap.frame, elapsedFrames);
                return res;
            }
            break;
        }
        case TasCondStepKind::EmActionChange: {
            const bool curHasEm   = (curSnap.hasMonster != 0U || curSnap.hasFatalis != 0U);
            const bool prevHasEm  = (prevSnap.hasMonster != 0U || prevSnap.hasFatalis != 0U);
            const bool startHasEm = (startSnap.hasMonster != 0U || startSnap.hasFatalis != 0U);
            if (curHasEm) {
                if (spec.param > 0U) {
                    const std::int32_t want = static_cast<std::int32_t>(spec.param);
                    if (curSnap.emActId == want &&
                        (!startHasEm || startSnap.emActId != want ||
                         !prevHasEm  || prevSnap.emActId  != want)) {
                        res.triggered = true;
                        std::snprintf(res.reason, sizeof(res.reason),
                                      "Monster action matched %d @ F%u (+%uF)",
                                      curSnap.emActId, curSnap.frame, elapsedFrames);
                        return res;
                    }
                } else if ((startHasEm &&
                            (curSnap.emActSet != startSnap.emActSet || curSnap.emActId != startSnap.emActId)) ||
                           (!startHasEm && prevHasEm &&
                            (curSnap.emActSet != prevSnap.emActSet || curSnap.emActId != prevSnap.emActId))) {
                    const std::int32_t fromSet = startHasEm ? startSnap.emActSet : prevSnap.emActSet;
                    const std::int32_t fromId  = startHasEm ? startSnap.emActId  : prevSnap.emActId;
                    res.triggered = true;
                    std::snprintf(res.reason, sizeof(res.reason),
                                  "Monster action changed %d:%d -> %d:%d @ F%u (+%uF)",
                                  fromSet, fromId,
                                  curSnap.emActSet, curSnap.emActId,
                                  curSnap.frame, elapsedFrames);
                    return res;
                }
            }
            break;
        }
        case TasCondStepKind::EmHeadFlinch: {
            const bool curHasEm   = (curSnap.hasMonster != 0U || curSnap.hasFatalis != 0U);
            const bool prevHasEm  = (prevSnap.hasMonster != 0U || prevSnap.hasFatalis != 0U);
            const bool startHasEm = (startSnap.hasMonster != 0U || startSnap.hasFatalis != 0U);
            if (curHasEm && prevHasEm) {
                const std::uint32_t curCnt = (curSnap.emPartFlinchCount > kTasMaxMonsterParts)
                    ? kTasMaxMonsterParts : static_cast<std::uint32_t>(curSnap.emPartFlinchCount);
                const std::uint32_t prevCnt = (prevSnap.emPartFlinchCount > kTasMaxMonsterParts)
                    ? kTasMaxMonsterParts : static_cast<std::uint32_t>(prevSnap.emPartFlinchCount);
                const std::uint32_t startCnt = (startSnap.emPartFlinchCount > kTasMaxMonsterParts)
                    ? kTasMaxMonsterParts : static_cast<std::uint32_t>(startSnap.emPartFlinchCount);

                if (curCnt > 0U) {
                    auto checkPartFlinch = [&](std::uint32_t idx) -> bool {
                        if (idx >= curCnt) return false;
                        const auto& c = curSnap.emPartsFlinch[idx];
                        const bool hasP = (idx < prevCnt);
                        const bool hasS = (startHasEm && idx < startCnt);
                        const bool countInc =
                            (hasP && c.flinchCount > prevSnap.emPartsFlinch[idx].flinchCount) ||
                            (hasS && c.flinchCount > startSnap.emPartsFlinch[idx].flinchCount);
                        const bool fallbackResetUp =
                            hasP &&
                            (c.flinchCount == 0 && prevSnap.emPartsFlinch[idx].flinchCount == 0) &&
                            (prevSnap.emPartsFlinch[idx].maxHp > 0.0f) &&
                            (c.curHp > prevSnap.emPartsFlinch[idx].curHp + 1.0f);
                        if (countInc || fallbackResetUp) {
                            res.triggered = true;
                            std::snprintf(res.reason, sizeof(res.reason),
                                          "Part %u flinch #%d triggered (HP %.0f -> %.0f) @ F%u (+%uF)",
                                          static_cast<unsigned>(idx + 1U),
                                          c.flinchCount,
                                          static_cast<double>(hasP ? prevSnap.emPartsFlinch[idx].curHp : 0.0f),
                                          static_cast<double>(c.curHp),
                                          curSnap.frame, elapsedFrames);
                            return true;
                        }
                        return false;
                    };

                    if (spec.param == kCondPartAny) {
                        for (std::uint32_t idx = 0U; idx < curCnt; ++idx) {
                            if (checkPartFlinch(idx)) return res;
                        }
                    } else if (spec.param < curCnt) {
                        if (checkPartFlinch(spec.param)) return res;
                    }
                } else if (spec.param == 0U || spec.param == kCondPartAny) {
                    // Legacy synthetic snapshot fallback (only Part 0 `emHeadFlinch*` populated)
                    const bool countInc = (curSnap.emHeadFlinchCount > prevSnap.emHeadFlinchCount) ||
                                          (startHasEm && curSnap.emHeadFlinchCount > startSnap.emHeadFlinchCount);
                    const bool fallbackResetUp = (curSnap.emHeadFlinchCount == 0 && prevSnap.emHeadFlinchCount == 0) &&
                                                 (prevSnap.emHeadFlinchMaxHp > 0.0f) &&
                                                 (curSnap.emHeadFlinchCurHp > prevSnap.emHeadFlinchCurHp + 1.0f);
                    if (countInc || fallbackResetUp) {
                        res.triggered = true;
                        std::snprintf(res.reason, sizeof(res.reason),
                                      "Part 1 flinch #%d triggered (HP %.0f -> %.0f) @ F%u (+%uF)",
                                      curSnap.emHeadFlinchCount,
                                      static_cast<double>(prevSnap.emHeadFlinchCurHp),
                                      static_cast<double>(curSnap.emHeadFlinchCurHp),
                                      curSnap.frame, elapsedFrames);
                        return res;
                    }
                }
            }
            break;
        }
        case TasCondStepKind::EmHeadBreak: {
            const bool curHasEm   = (curSnap.hasMonster != 0U || curSnap.hasFatalis != 0U);
            const bool prevHasEm  = (prevSnap.hasMonster != 0U || prevSnap.hasFatalis != 0U);
            const bool startHasEm = (startSnap.hasMonster != 0U || startSnap.hasFatalis != 0U);
            if (curHasEm && startHasEm) {
                const std::uint32_t brkCnt = (curSnap.emPartBreakCount > kTasMaxMonsterParts)
                    ? kTasMaxMonsterParts : static_cast<std::uint32_t>(curSnap.emPartBreakCount);

                if (brkCnt > 0U) {
                    for (std::uint32_t i = 0U; i < brkCnt; ++i) {
                        const auto& cb = curSnap.emPartsBreak[i];
                        if (spec.param != kCondPartAny) {
                            const std::int32_t wantPart = static_cast<std::int32_t>(spec.param);
                            const bool matchGroup = (cb.groupIdx == wantPart);
                            const bool matchFallbackId = (cb.groupIdx < 0 && cb.breakId == wantPart);
                            if (!matchGroup && !matchFallbackId) continue;
                        }
                        const TasPartBreakInfo* sb = condstep_detail::FindPartBreakById(startSnap, cb.breakId);
                        const TasPartBreakInfo* pb = prevHasEm
                            ? condstep_detail::FindPartBreakById(prevSnap, cb.breakId) : nullptr;
                        const std::uint16_t startVal = sb ? sb->breakCount : 0U;
                        const std::uint16_t prevVal  = pb ? pb->breakCount : startVal;
                        if (cb.breakCount > startVal || (prevHasEm && cb.breakCount > prevVal)) {
                            const int partNum = (cb.groupIdx >= 0) ? (cb.groupIdx + 1) : (cb.breakId + 1);
                            res.triggered = true;
                            if (cb.maxBreaks > 0U) {
                                std::snprintf(res.reason, sizeof(res.reason),
                                              "Part %d break %u/%u triggered (HP=%.0f/%.0f) @ F%u (+%uF)",
                                              partNum,
                                              static_cast<unsigned>(cb.breakCount),
                                              static_cast<unsigned>(cb.maxBreaks),
                                              static_cast<double>(cb.curHp),
                                              static_cast<double>(cb.maxHp),
                                              curSnap.frame, elapsedFrames);
                            } else {
                                std::snprintf(res.reason, sizeof(res.reason),
                                              "Part %d break #%u triggered (HP=%.0f/%.0f) @ F%u (+%uF)",
                                              partNum,
                                              static_cast<unsigned>(cb.breakCount),
                                              static_cast<double>(cb.curHp),
                                              static_cast<double>(cb.maxHp),
                                              curSnap.frame, elapsedFrames);
                            }
                            return res;
                        }
                    }
                }

                // Legacy synthetic snapshot fallback (when `emPartsBreak[]` was not populated)
                if (brkCnt == 0U && (spec.param == 0U || spec.param == kCondPartAny)) {
                    const bool ctrlInc  = (curSnap.emHeadBreakCount > startSnap.emHeadBreakCount);
                    const bool entryInc = (curSnap.emHeadBreakEntryCnt > startSnap.emHeadBreakEntryCnt) &&
                                          (!prevHasEm || curSnap.emHeadBreakEntryCnt > prevSnap.emHeadBreakEntryCnt);
                    if (ctrlInc || entryInc) {
                        const std::int32_t brkNum = (curSnap.emHeadBreakCount > curSnap.emHeadBreakEntryCnt)
                            ? curSnap.emHeadBreakCount : curSnap.emHeadBreakEntryCnt;
                        res.triggered = true;
                        std::snprintf(res.reason, sizeof(res.reason),
                                      "Part 1 break #%d triggered (HP=%.0f/%.0f) @ F%u (+%uF)",
                                      brkNum,
                                      static_cast<double>(curSnap.emHeadBreakCurHp),
                                      static_cast<double>(curSnap.emHeadBreakMaxHp),
                                      curSnap.frame, elapsedFrames);
                        return res;
                    }
                }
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
