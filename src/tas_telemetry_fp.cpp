#include "tas_telemetry_internal.h"

#include <cstdio>
#include <cstdlib>

namespace tas {
using namespace telemetry_detail;

std::uint32_t ComputeFingerprintHash32(const TasDesyncFingerprint& fp,
                                       const TasTelemetrySnapshot& snap) noexcept {
    auto canonF = [](float v) noexcept -> float {
        return (v == 0.0f) ? 0.0f : v; // Canonicalize -0.0f -> +0.0f before hashing (#60 §1.3)
    };

    TasDesyncFingerprint canonFp = fp;
    canonFp.plPos[0]      = canonF(canonFp.plPos[0]);
    canonFp.plPos[1]      = canonF(canonFp.plPos[1]);
    canonFp.plPos[2]      = canonF(canonFp.plPos[2]);
    canonFp.plActTime     = canonF(canonFp.plActTime);
    canonFp.emPos[0]      = canonF(canonFp.emPos[0]);
    canonFp.emPos[1]      = canonF(canonFp.emPos[1]);
    canonFp.emPos[2]      = canonF(canonFp.emPos[2]);
    canonFp.emCurHp       = canonF(canonFp.emCurHp);
    canonFp.emHeadBreakHp = canonF(canonFp.emHeadBreakHp);

    const float plQuatC[4] = {
        canonF(snap.plQuat[0]), canonF(snap.plQuat[1]), canonF(snap.plQuat[2]), canonF(snap.plQuat[3])
    };
    const float emQuatC[4] = {
        canonF(snap.emQuat[0]), canonF(snap.emQuat[1]), canonF(snap.emQuat[2]), canonF(snap.emQuat[3])
    };
    const float flinchHpC   = canonF(snap.emHeadFlinchCurHp);
    const float staminaC    = canonF(snap.plCurStamina);
    const float frostC      = canonF(snap.frostcraftGauge);

    std::uint32_t h = 2166136261U; // FNV-1a 32-bit offset basis
    const auto* raw = reinterpret_cast<const std::uint8_t*>(&canonFp);
    // Hash bytes [0x04..0x3B] inclusive (56 bytes)
    h = Fnv1aUpdate(h, raw + 0x04U, 0x38U);
    // Plus sub-fields per #8 §4
    h = Fnv1aUpdate(h, plQuatC, sizeof(plQuatC));
    h = Fnv1aUpdate(h, emQuatC, sizeof(emQuatC));
    h = Fnv1aUpdate(h, &flinchHpC, sizeof(flinchHpC));
    h = Fnv1aUpdate(h, &staminaC, sizeof(staminaC));
    h = Fnv1aUpdate(h, &frostC, sizeof(frostC));
    h = Fnv1aUpdate(h, &snap.emHeadBreakCount, sizeof(snap.emHeadBreakCount));
    if (snap.hasQuestTimer != 0U) {
        const float qAccumC = canonF(snap.questTickAccum);
        h = Fnv1aUpdate(h, &snap.questElapsedTicks, sizeof(snap.questElapsedTicks));
        h = Fnv1aUpdate(h, &qAccumC, sizeof(qAccumC));
    }
    return h;
}

void BuildFingerprintFromSnapshot(const TasTelemetrySnapshot& snap,
                                  TasDesyncFingerprint& outFp) noexcept {
    auto canonF = [](float v) noexcept -> float {
        return (v == 0.0f) ? 0.0f : v;
    };
    std::memset(&outFp, 0, sizeof(outFp));
    outFp.frame = snap.frame;
    outFp.flags = PackFingerprintFlags(
        (snap.hasMonster != 0U || snap.hasFatalis != 0U),
        snap.emHeadTenderized != 0U,
        snap.emPhase,
        snap.emFinalMode != 0,
        snap.emHeadBreakCount,
        snap.gsChargeLevel,
        snap.hitstopState,
        snap.isInvuln != 0U);

    outFp.plPos[0]    = canonF(snap.plPos[0]);
    outFp.plPos[1]    = canonF(snap.plPos[1]);
    outFp.plPos[2]    = canonF(snap.plPos[2]);
    outFp.plActSet    = static_cast<std::uint16_t>(snap.plActSet >= 0 ? snap.plActSet : 0xFFFF);
    outFp.plActId     = static_cast<std::uint16_t>(snap.plActId  >= 0 ? snap.plActId  : 0xFFFF);
    outFp.plActTime   = canonF(snap.plActTime);
    outFp.plSharpness = static_cast<std::uint16_t>(snap.plSharpness > 0 ? snap.plSharpness : 0);
    outFp.gsChargeQ   = Quantize100(snap.gsChargeTimer);

    outFp.emPos[0]      = canonF(snap.emPos[0]);
    outFp.emPos[1]      = canonF(snap.emPos[1]);
    outFp.emPos[2]      = canonF(snap.emPos[2]);
    outFp.emCurHp       = canonF(snap.emCurHp);
    outFp.emHeadBreakHp = canonF(snap.emHeadBreakCurHp);
    outFp.emActId       = static_cast<std::uint16_t>(snap.emActId >= 0 ? snap.emActId : 0xFFFF);
    outFp.emActTimeQ    = Quantize100(snap.emActTime);

    outFp.thkSeq      = snap.thkSeq;
    outFp.critSeq     = snap.critSeq;
    outFp.stateHash32 = ComputeFingerprintHash32(outFp, snap);
}

bool CaptureFingerprintSEH(std::uintptr_t exeBase,
                           std::uintptr_t exeEnd,
                           std::uint32_t frame,
                           std::uint16_t thkSeq,
                           std::uint16_t critSeq,
                           TasDesyncFingerprint& outFp,
                           TasTelemetrySnapshot* outOptionalSnap,
                           float targetFps) noexcept {
    TasTelemetrySnapshot snap{};
    const bool ok = CollectTelemetrySEH(exeBase, exeEnd, frame, thkSeq, critSeq, snap, targetFps);
    BuildFingerprintFromSnapshot(snap, outFp);
    if (outOptionalSnap) *outOptionalSnap = snap;
    return ok;
}

bool ComputeSignedFloatUlpDiff(float expected,
                               float actual,
                               std::int64_t& outSignedUlp,
                               std::uint32_t& outExpBits,
                               std::uint32_t& outActBits) noexcept {
    expected = (expected == 0.0f) ? 0.0f : expected;
    actual = (actual == 0.0f) ? 0.0f : actual;
    std::memcpy(&outExpBits, &expected, sizeof(outExpBits));
    std::memcpy(&outActBits, &actual, sizeof(outActBits));
    if (!std::isfinite(expected) || !std::isfinite(actual)) {
        outSignedUlp = 0;
        return false;
    }
    auto toOrdered = [](std::uint32_t u) noexcept -> std::int64_t {
        return ((u & 0x80000000U) != 0U) ? -static_cast<std::int64_t>(u & 0x7FFFFFFFU)
                                         : static_cast<std::int64_t>(u);
    };
    outSignedUlp = toOrdered(outActBits) - toOrdered(outExpBits);
    return true;
}

std::uint32_t FormatFingerprintUlpHexDiff(const TasDesyncFingerprint& expected,
                                          const TasDesyncFingerprint& actual,
                                          char* outBuf,
                                          std::size_t outCap) noexcept {
    if (outBuf && outCap > 0U) outBuf[0] = '\0';
    std::size_t off = 0U;
    std::uint32_t diffs = 0U;
    auto append = [&](const char* name, float expValue, float actValue) noexcept {
        if (FloatBitsEqual(expValue, actValue)) return;
        std::int64_t ulp = 0;
        std::uint32_t eb = 0U, ab = 0U;
        const bool finite = ComputeSignedFloatUlpDiff(expValue, actValue, ulp, eb, ab);
        char item[128]{};
        if (finite) {
            std::snprintf(item, sizeof(item), "%s=0x%08X->0x%08X(ulp=%+lld,d=%+.6f)",
                          name, eb, ab, static_cast<long long>(ulp),
                          static_cast<double>(actValue - expValue));
        } else {
            std::snprintf(item, sizeof(item), "%s=0x%08X->0x%08X(ulp=nan_inf)", name, eb, ab);
        }
        if (outBuf && outCap > 0U) {
            const std::size_t used = (off < outCap) ? off : outCap - 1U;
            const std::size_t remaining = outCap - 1U - used;
            const int n = std::snprintf(outBuf + used, remaining + 1U, "%s%s",
                                        diffs == 0U ? "" : "; ", item);
            if (n > 0) off = used + static_cast<std::size_t>(n < static_cast<int>(remaining + 1U) ? n : remaining);
        }
        ++diffs;
    };
    append("plPos.x", expected.plPos[0], actual.plPos[0]);
    append("plPos.y", expected.plPos[1], actual.plPos[1]);
    append("plPos.z", expected.plPos[2], actual.plPos[2]);
    append("plActTime", expected.plActTime, actual.plActTime);
    append("emPos.x", expected.emPos[0], actual.emPos[0]);
    append("emPos.y", expected.emPos[1], actual.emPos[1]);
    append("emPos.z", expected.emPos[2], actual.emPos[2]);
    append("emCurHp", expected.emCurHp, actual.emCurHp);
    append("emHeadBreakHp", expected.emHeadBreakHp, actual.emHeadBreakHp);
    if (expected.stateHash32 != actual.stateHash32) {
        char item[48]{};
        std::snprintf(item, sizeof(item), "stateHash32=0x%08X->0x%08X", expected.stateHash32, actual.stateHash32);
        if (outBuf && outCap > 0U) {
            const std::size_t used = (off < outCap) ? off : outCap - 1U;
            const std::size_t remaining = outCap - 1U - used;
            const int n = std::snprintf(outBuf + used, remaining + 1U, "%s%s",
                                        diffs == 0U ? "" : "; ", item);
            if (n > 0) off = used + static_cast<std::size_t>(n < static_cast<int>(remaining + 1U) ? n : remaining);
        }
        ++diffs;
    }
    if (diffs == 0U && outBuf && outCap > 0U) {
        std::snprintf(outBuf, outCap, "<none>");
    }
    return diffs;
}
const char* DesyncCauseName(TasDesyncCause cause) noexcept {
    switch (cause) {
    case TasDesyncCause::None:               return "NONE";
    case TasDesyncCause::FrameIndexMismatch: return "FRAME_INDEX_MISMATCH";
    case TasDesyncCause::InputOrCamera:      return "INPUT_OR_CAMERA";
    case TasDesyncCause::RngOrThk:           return "RNG_OR_THK";
    case TasDesyncCause::CritOrHitbox:       return "CRIT_OR_HITBOX";
    case TasDesyncCause::PreAnchorCampDrift: return "PRE_ANCHOR_CAMP_DRIFT";
    case TasDesyncCause::HashOnlySubtle:     return "HASH_ONLY_SUBTLE";
    default:                                 return "UNKNOWN";
    }
}

bool CompareFingerprints(const TasDesyncFingerprint& expected,
                         const TasDesyncFingerprint& actual,
                         TasFingerprintDiff& outDiff) noexcept {
    outDiff = TasFingerprintDiff{};
    if (std::memcmp(&expected, &actual, sizeof(TasDesyncFingerprint)) == 0) {
        return true;
    }

    std::uint32_t mask = kFpDiffNone;
    if (expected.frame != actual.frame) mask |= kFpDiffFrame;
    if (expected.flags != actual.flags) mask |= kFpDiffFlags;
    if (!FloatBitsEqual(expected.plPos[0], actual.plPos[0]) ||
        !FloatBitsEqual(expected.plPos[1], actual.plPos[1]) ||
        !FloatBitsEqual(expected.plPos[2], actual.plPos[2])) {
        mask |= kFpDiffPlPos;
    }
    if (expected.plActSet != actual.plActSet || expected.plActId != actual.plActId) mask |= kFpDiffPlAct;
    if (!FloatBitsEqual(expected.plActTime, actual.plActTime)) mask |= kFpDiffPlActTime;
    if (expected.plSharpness != actual.plSharpness) mask |= kFpDiffSharpness;
    if (expected.gsChargeQ != actual.gsChargeQ) mask |= kFpDiffGsCharge;
    if (!FloatBitsEqual(expected.emPos[0], actual.emPos[0]) ||
        !FloatBitsEqual(expected.emPos[1], actual.emPos[1]) ||
        !FloatBitsEqual(expected.emPos[2], actual.emPos[2])) {
        mask |= kFpDiffEmPos;
    }
    if (!FloatBitsEqual(expected.emCurHp, actual.emCurHp)) mask |= kFpDiffEmHp;
    if (!FloatBitsEqual(expected.emHeadBreakHp, actual.emHeadBreakHp)) mask |= kFpDiffEmHeadBreakHp;
    if (expected.emActId != actual.emActId) mask |= kFpDiffEmAct;
    if (expected.emActTimeQ != actual.emActTimeQ) mask |= kFpDiffEmActTime;
    if (expected.thkSeq != actual.thkSeq) mask |= kFpDiffThkSeq;
    if (expected.critSeq != actual.critSeq) mask |= kFpDiffCritSeq;
    if (expected.stateHash32 != actual.stateHash32) mask |= kFpDiffStateHash;

    // Canonicalized match (e.g. uncanonicalized -0.0f vs +0.0f where memcmp differed but all fields & hash match)
    if (mask == kFpDiffNone) {
        return true;
    }

    outDiff.diverged = true;
    outDiff.frame    = expected.frame;
    outDiff.expected = expected;
    outDiff.actual   = actual;
    outDiff.diffMask = mask;

    const std::uint32_t flagXor = expected.flags ^ actual.flags;
    const std::uint32_t kPlFlagBits = kFpFlagGsChargeLvMask | kFpFlagHitstopMask | kFpFlagPlDefInvuln;
    const std::uint32_t kCombatFlagBits = kFpFlagEmHeadTenderized | kFpFlagEmPhaseMask |
                                          kFpFlagEmFinalMode | kFpFlagEmHeadBreakMask;

    if ((mask & kFpDiffFrame) != 0U) {
        outDiff.cause = TasDesyncCause::FrameIndexMismatch;
        std::snprintf(outDiff.message, sizeof(outDiff.message),
                      "frame exp=%u act=%u", expected.frame, actual.frame);
    } else if ((mask & (kFpDiffPlPos | kFpDiffPlAct | kFpDiffPlActTime | kFpDiffGsCharge)) != 0U ||
               (flagXor & kPlFlagBits) != 0U) {
        outDiff.cause = TasDesyncCause::InputOrCamera;
        const bool onlyFloatFields =
            (mask & ~(kFpDiffPlPos | kFpDiffPlActTime | kFpDiffStateHash)) == 0U &&
            (flagXor & kPlFlagBits) == 0U;
        bool allFin = true;
        float maxPosAbs = 0.0f;
        for (std::size_t i = 0U; i < 3U; ++i) {
            allFin = allFin && std::isfinite(expected.plPos[i]) && std::isfinite(actual.plPos[i]);
            const float delta = std::fabs(actual.plPos[i] - expected.plPos[i]);
            if (delta > maxPosAbs) maxPosAbs = delta;
        }
        allFin = allFin && std::isfinite(expected.plActTime) && std::isfinite(actual.plActTime);
        const float actTimeAbs = std::fabs(actual.plActTime - expected.plActTime);
        if (onlyFloatFields && allFin && maxPosAbs < 0.01f && actTimeAbs < 0.001f) {
            std::uint32_t eb[3]{}, ab[3]{};
            std::int64_t ulp[3]{};
            for (std::size_t i = 0U; i < 3U; ++i) {
                ComputeSignedFloatUlpDiff(expected.plPos[i], actual.plPos[i], ulp[i], eb[i], ab[i]);
            }
            std::uint32_t etb = 0U, atb = 0U;
            std::int64_t tulp = 0;
            ComputeSignedFloatUlpDiff(expected.plActTime, actual.plActTime, tulp, etb, atb);
            if ((mask & kFpDiffPlPos) != 0U && (mask & kFpDiffPlActTime) == 0U) {
                std::snprintf(outDiff.message, sizeof(outDiff.message),
                              "F%u plPos[%08X,%08X,%08X->%08X,%08X,%08X ulp(%+lld,%+lld,%+lld) maxD=%.6f] plAct(%u:%u %.3f) chgQ(%u)",
                              expected.frame, eb[0], eb[1], eb[2], ab[0], ab[1], ab[2],
                              static_cast<long long>(ulp[0]), static_cast<long long>(ulp[1]), static_cast<long long>(ulp[2]),
                              static_cast<double>(maxPosAbs), expected.plActSet, expected.plActId, expected.plActTime, expected.gsChargeQ);
            } else if ((mask & kFpDiffPlActTime) != 0U && (mask & kFpDiffPlPos) == 0U) {
                std::snprintf(outDiff.message, sizeof(outDiff.message),
                              "F%u plActTime[%08X->%08X ulp(%+lld) d=%.6f] plAct(%u:%u) chgQ(%u)",
                              expected.frame, etb, atb, static_cast<long long>(tulp), static_cast<double>(actTimeAbs),
                              expected.plActSet, expected.plActId, expected.gsChargeQ);
            } else {
                std::snprintf(outDiff.message, sizeof(outDiff.message),
                              "F%u plPos[%08X,%08X,%08X->%08X,%08X,%08X ulp(%+lld,%+lld,%+lld)] plActTime[%08X->%08X ulp(%+lld)] plAct(%u:%u)",
                              expected.frame, eb[0], eb[1], eb[2], ab[0], ab[1], ab[2],
                              static_cast<long long>(ulp[0]), static_cast<long long>(ulp[1]), static_cast<long long>(ulp[2]),
                              etb, atb, static_cast<long long>(tulp), expected.plActSet, expected.plActId);
            }
        } else {
            std::snprintf(outDiff.message, sizeof(outDiff.message),
                          "F%u plPos(%.2f,%.2f,%.2f)->(%.2f,%.2f,%.2f) plAct(%u:%u %.3f)->(%u:%u %.3f) chgQ(%u->%u)",
                          expected.frame,
                          expected.plPos[0], expected.plPos[1], expected.plPos[2],
                          actual.plPos[0], actual.plPos[1], actual.plPos[2],
                          expected.plActSet, expected.plActId, expected.plActTime,
                          actual.plActSet, actual.plActId, actual.plActTime,
                          expected.gsChargeQ, actual.gsChargeQ);
        }
    } else if ((mask & (kFpDiffThkSeq | kFpDiffEmAct)) != 0U) {
        outDiff.cause = TasDesyncCause::RngOrThk;
        std::snprintf(outDiff.message, sizeof(outDiff.message),
                      "F%u thkSeq(%u->%u) emActId(%u->%u) emActTimeQ(%u->%u)",
                      expected.frame,
                      expected.thkSeq, actual.thkSeq,
                      expected.emActId, actual.emActId,
                      expected.emActTimeQ, actual.emActTimeQ);
    } else if ((mask & (kFpDiffCritSeq | kFpDiffEmHp | kFpDiffEmHeadBreakHp | kFpDiffSharpness)) != 0U ||
               (flagXor & kCombatFlagBits) != 0U) {
        outDiff.cause = TasDesyncCause::CritOrHitbox;
        std::snprintf(outDiff.message, sizeof(outDiff.message),
                      "F%u critSeq(%u->%u) emHp(%.1f->%.1f) headBrkHp(%.1f->%.1f) sharp(%u->%u)",
                      expected.frame,
                      expected.critSeq, actual.critSeq,
                      expected.emCurHp, actual.emCurHp,
                      expected.emHeadBreakHp, actual.emHeadBreakHp,
                      expected.plSharpness, actual.plSharpness);
    } else if ((mask & (kFpDiffEmPos | kFpDiffEmActTime)) != 0U ||
               (flagXor & kFpFlagHasEm013) != 0U) {
        outDiff.cause = TasDesyncCause::PreAnchorCampDrift;
        bool emFinite = true;
        float maxEmPosAbs = 0.0f;
        for (std::size_t i = 0U; i < 3U; ++i) {
            emFinite = emFinite && std::isfinite(expected.emPos[i]) && std::isfinite(actual.emPos[i]);
            const float delta = std::fabs(actual.emPos[i] - expected.emPos[i]);
            if (delta > maxEmPosAbs) maxEmPosAbs = delta;
        }
        if ((mask & ~(kFpDiffEmPos | kFpDiffStateHash)) == 0U &&
            (flagXor & kFpFlagHasEm013) == 0U && emFinite && maxEmPosAbs < 0.01f) {
            std::uint32_t eb[3]{}, ab[3]{};
            std::int64_t ulp[3]{};
            for (std::size_t i = 0U; i < 3U; ++i) {
                ComputeSignedFloatUlpDiff(expected.emPos[i], actual.emPos[i], ulp[i], eb[i], ab[i]);
            }
            std::snprintf(outDiff.message, sizeof(outDiff.message),
                          "F%u emPos[%08X,%08X,%08X->%08X,%08X,%08X ulp(%+lld,%+lld,%+lld) maxD=%.6f] emActTimeQ(%u) hasEm(%u)",
                          expected.frame, eb[0], eb[1], eb[2], ab[0], ab[1], ab[2],
                          static_cast<long long>(ulp[0]), static_cast<long long>(ulp[1]), static_cast<long long>(ulp[2]),
                          static_cast<double>(maxEmPosAbs), expected.emActTimeQ,
                          expected.flags & kFpFlagHasEm013);
        } else {
            std::snprintf(outDiff.message, sizeof(outDiff.message),
                          "F%u emPos(%.2f,%.2f,%.2f)->(%.2f,%.2f,%.2f) emActTimeQ(%u->%u) hasEm(%u->%u)",
                          expected.frame,
                          expected.emPos[0], expected.emPos[1], expected.emPos[2],
                          actual.emPos[0], actual.emPos[1], actual.emPos[2],
                          expected.emActTimeQ, actual.emActTimeQ,
                          expected.flags & kFpFlagHasEm013, actual.flags & kFpFlagHasEm013);
        }
    } else {
        outDiff.cause = TasDesyncCause::HashOnlySubtle;
        std::snprintf(outDiff.message, sizeof(outDiff.message),
                      "F%u stateHash32(0x%08X->0x%08X) [sub-field quat/flinch/stamina/frostcraft/qTime drift]",
                      expected.frame, expected.stateHash32, actual.stateHash32);
    }
    return false;
}

bool IsBenignSubMmUlpDrift(const TasFingerprintDiff& diff,
                           const TasTelemetrySnapshot* expSnapOrNull,
                           const TasTelemetrySnapshot* actSnapOrNull) noexcept {
    if (!diff.diverged || diff.diffMask == kFpDiffNone || diff.frame == 0U) return false;
    if (diff.expected.frame != diff.actual.frame || diff.expected.flags != diff.actual.flags) return false;
    constexpr std::uint32_t kUnpackedFloatMask = kFpDiffPlPos | kFpDiffPlActTime | kFpDiffEmPos;
    constexpr std::uint32_t kAllowedMask       = kUnpackedFloatMask | kFpDiffStateHash;
    if ((diff.diffMask & ~kAllowedMask) != 0U) return false;
    if ((diff.diffMask & kUnpackedFloatMask) == 0U) return false;
    const TasDesyncFingerprint& exp = diff.expected;
    const TasDesyncFingerprint& act = diff.actual;
    if (exp.plActSet != act.plActSet || exp.plActId != act.plActId ||
        exp.plSharpness != act.plSharpness || exp.gsChargeQ != act.gsChargeQ ||
        exp.emActId != act.emActId || exp.emActTimeQ != act.emActTimeQ ||
        exp.thkSeq != act.thkSeq || exp.critSeq != act.critSeq ||
        !FloatBitsEqual(exp.emCurHp, act.emCurHp) || !FloatBitsEqual(exp.emHeadBreakHp, act.emHeadBreakHp)) return false;
    auto checkVec = [](const float* e, const float* a, float maxDist) noexcept {
        float sum = 0.0f;
        for (std::size_t i = 0U; i < 3U; ++i) {
            std::int64_t ulp = 0; std::uint32_t eb = 0U, ab = 0U;
            if (!ComputeSignedFloatUlpDiff(e[i], a[i], ulp, eb, ab)) return false;
            const float d = a[i] - e[i];
            if (std::llabs(ulp) > 64LL && std::fabs(d) > 1e-3f) return false;
            sum += d * d;
        }
        return std::sqrt(sum) <= maxDist;
    };
    if (!checkVec(exp.plPos, act.plPos, 0.005f) || !checkVec(exp.emPos, act.emPos, 0.005f)) return false;
    std::int64_t timeUlp = 0; std::uint32_t teb = 0U, tab = 0U;
    if (!ComputeSignedFloatUlpDiff(exp.plActTime, act.plActTime, timeUlp, teb, tab) ||
        std::llabs(timeUlp) > 8LL || std::fabs(act.plActTime - exp.plActTime) > 1e-4f) return false;
    if (!actSnapOrNull) return false;
    if (!expSnapOrNull) {
        return ComputeFingerprintHash32(exp, *actSnapOrNull) == exp.stateHash32;
    }
    if (expSnapOrNull->emHeadBreakCount != actSnapOrNull->emHeadBreakCount ||
        expSnapOrNull->hasQuestTimer != actSnapOrNull->hasQuestTimer) return false;
    if (expSnapOrNull->hasQuestTimer != 0U &&
        (expSnapOrNull->questElapsedTicks != actSnapOrNull->questElapsedTicks ||
         !FloatBitsEqual(expSnapOrNull->questTickAccum, actSnapOrNull->questTickAccum))) return false;
    if (!FloatBitsEqual(expSnapOrNull->emHeadFlinchCurHp, actSnapOrNull->emHeadFlinchCurHp) ||
        !FloatBitsEqual(expSnapOrNull->plCurStamina, actSnapOrNull->plCurStamina) ||
        !FloatBitsEqual(expSnapOrNull->frostcraftGauge, actSnapOrNull->frostcraftGauge)) return false;
    auto checkQuat = [](const float* e, const float* a) noexcept {
        for (std::size_t i = 0U; i < 4U; ++i) {
            std::int64_t ulp = 0; std::uint32_t eb = 0U, ab = 0U;
            if (!ComputeSignedFloatUlpDiff(e[i], a[i], ulp, eb, ab) || std::llabs(ulp) > 32LL ||
                std::fabs(a[i] - e[i]) > 1e-4f) return false;
        }
        return true;
    };
    return checkQuat(expSnapOrNull->plQuat, actSnapOrNull->plQuat) &&
           checkQuat(expSnapOrNull->emQuat, actSnapOrNull->emQuat);
}
std::uint32_t FormatSnapshotFieldDiff(const TasTelemetrySnapshot& expected,
                                      const TasTelemetrySnapshot& actual,
                                      char* outBuf,
                                      std::size_t outCap) noexcept {
    if (outBuf && outCap > 0U) outBuf[0] = '\0';
    std::size_t off = 0U;
    std::uint32_t diffs = 0U;

    auto appendPart = [&](const char* part) noexcept {
        ++diffs;
        if (!outBuf || outCap == 0U || !part) return;
        const std::size_t avail = (off + 1U < outCap) ? (outCap - 1U - off) : 0U;
        if (avail == 0U) return;
        if (diffs > 1U && avail > 2U) {
            outBuf[off++] = ';';
            outBuf[off++] = ' ';
        }
        const std::size_t rem = (off + 1U < outCap) ? (outCap - 1U - off) : 0U;
        const std::size_t n = std::strlen(part);
        const std::size_t cp = (n < rem) ? n : rem;
        if (cp > 0U) {
            std::memcpy(outBuf + off, part, cp);
            off += cp;
            outBuf[off] = '\0';
        }
    };

    auto appendTinyHexVec = [](char* dst, std::size_t cap, const float* a, const float* b, int count) noexcept {
        std::size_t len = std::strlen(dst);
        for (int i = 0; i < count; ++i) {
            if (!FloatBitsEqual(a[i], b[i]) &&
                (!std::isfinite(a[i]) || !std::isfinite(b[i]) || std::fabs(a[i] - b[i]) < 1e-4f)) {
                std::uint32_t ua = 0U, ub = 0U;
                std::memcpy(&ua, &a[i], sizeof(ua));
                std::memcpy(&ub, &b[i], sizeof(ub));
                if (len + 1U < cap) {
                    const int w = std::snprintf(dst + len, cap - len, " hex[%d]=(0x%08X->0x%08X)", i, ua, ub);
                    if (w > 0) len += (static_cast<std::size_t>(w) < (cap - len)) ? static_cast<std::size_t>(w) : (cap - len - 1U);
                }
            }
        }
    };
    auto appendTinyHexScalar = [](char* dst, std::size_t cap, float a, float b) noexcept {
        if (!FloatBitsEqual(a, b) &&
            (!std::isfinite(a) || !std::isfinite(b) || std::fabs(a - b) < 1e-4f)) {
            std::uint32_t ua = 0U, ub = 0U;
            std::memcpy(&ua, &a, sizeof(ua));
            std::memcpy(&ub, &b, sizeof(ub));
            const std::size_t len = std::strlen(dst);
            if (len + 1U < cap) {
                std::snprintf(dst + len, cap - len, " hex=(0x%08X->0x%08X)", ua, ub);
            }
        }
    };

    char tmp[384]{};

    // 1. Sub-fields hashed exclusively into `stateHash32` (highest diagnostic priority!)
    if (!FloatBitsEqual(expected.emQuat[0], actual.emQuat[0]) ||
        !FloatBitsEqual(expected.emQuat[1], actual.emQuat[1]) ||
        !FloatBitsEqual(expected.emQuat[2], actual.emQuat[2]) ||
        !FloatBitsEqual(expected.emQuat[3], actual.emQuat[3])) {
        std::snprintf(tmp, sizeof(tmp),
                      "emQuat=(%.5f,%.5f,%.5f,%.5f)->(%.5f,%.5f,%.5f,%.5f)",
                      expected.emQuat[0], expected.emQuat[1], expected.emQuat[2], expected.emQuat[3],
                      actual.emQuat[0], actual.emQuat[1], actual.emQuat[2], actual.emQuat[3]);
        appendTinyHexVec(tmp, sizeof(tmp), expected.emQuat, actual.emQuat, 4);
        appendPart(tmp);
    }
    if (!FloatBitsEqual(expected.plQuat[0], actual.plQuat[0]) ||
        !FloatBitsEqual(expected.plQuat[1], actual.plQuat[1]) ||
        !FloatBitsEqual(expected.plQuat[2], actual.plQuat[2]) ||
        !FloatBitsEqual(expected.plQuat[3], actual.plQuat[3])) {
        std::snprintf(tmp, sizeof(tmp),
                      "plQuat=(%.5f,%.5f,%.5f,%.5f)->(%.5f,%.5f,%.5f,%.5f)",
                      expected.plQuat[0], expected.plQuat[1], expected.plQuat[2], expected.plQuat[3],
                      actual.plQuat[0], actual.plQuat[1], actual.plQuat[2], actual.plQuat[3]);
        appendTinyHexVec(tmp, sizeof(tmp), expected.plQuat, actual.plQuat, 4);
        appendPart(tmp);
    }
    if (!FloatBitsEqual(expected.emHeadFlinchCurHp, actual.emHeadFlinchCurHp)) {
        std::snprintf(tmp, sizeof(tmp), "emHeadFlinchHp=%.2f->%.2f",
                      expected.emHeadFlinchCurHp, actual.emHeadFlinchCurHp);
        appendTinyHexScalar(tmp, sizeof(tmp), expected.emHeadFlinchCurHp, actual.emHeadFlinchCurHp);
        appendPart(tmp);
    }
    if (!FloatBitsEqual(expected.plCurStamina, actual.plCurStamina)) {
        std::snprintf(tmp, sizeof(tmp), "plStamina=%.3f->%.3f",
                      expected.plCurStamina, actual.plCurStamina);
        appendTinyHexScalar(tmp, sizeof(tmp), expected.plCurStamina, actual.plCurStamina);
        appendPart(tmp);
    }
    if (!FloatBitsEqual(expected.frostcraftGauge, actual.frostcraftGauge)) {
        std::snprintf(tmp, sizeof(tmp), "frostcraft=%.3f->%.3f",
                      expected.frostcraftGauge, actual.frostcraftGauge);
        appendTinyHexScalar(tmp, sizeof(tmp), expected.frostcraftGauge, actual.frostcraftGauge);
        appendPart(tmp);
    }
    if (expected.emHeadBreakCount != actual.emHeadBreakCount) {
        std::snprintf(tmp, sizeof(tmp), "emHeadBreakCnt=%d->%d",
                      expected.emHeadBreakCount, actual.emHeadBreakCount);
        appendPart(tmp);
    }
    if (expected.hasQuestTimer != actual.hasQuestTimer ||
        (expected.hasQuestTimer != 0U &&
         (expected.questElapsedTicks != actual.questElapsedTicks ||
          !FloatBitsEqual(expected.questTickAccum, actual.questTickAccum) ||
          expected.questTimerStopped != actual.questTimerStopped ||
          expected.questIsUnlimited != actual.questIsUnlimited))) {
        char tExp[24]{};
        char tAct[24]{};
        FormatQuestTimeMMSScc(expected.questElapsedSec, tExp, sizeof(tExp));
        FormatQuestTimeMMSScc(actual.questElapsedSec, tAct, sizeof(tAct));
        std::snprintf(tmp, sizeof(tmp),
                      "qTime=%s(%dF+%.4f%s)->%s(%dF+%.4f%s)",
                      expected.hasQuestTimer ? tExp : "N/A",
                      expected.questElapsedTicks, static_cast<double>(expected.questTickAccum),
                      expected.questTimerStopped ? ",STOP" : "",
                      actual.hasQuestTimer ? tAct : "N/A",
                      actual.questElapsedTicks, static_cast<double>(actual.questTickAccum),
                      actual.questTimerStopped ? ",STOP" : "");
        if (expected.hasQuestTimer != 0U && actual.hasQuestTimer != 0U) {
            appendTinyHexScalar(tmp, sizeof(tmp), expected.questTickAccum, actual.questTickAccum);
        }
        appendPart(tmp);
    }

    // 2. Primary player / camera / Fatalis state fields
    if (!FloatBitsEqual(expected.plPos[0], actual.plPos[0]) ||
        !FloatBitsEqual(expected.plPos[1], actual.plPos[1]) ||
        !FloatBitsEqual(expected.plPos[2], actual.plPos[2])) {
        std::snprintf(tmp, sizeof(tmp), "plPos=(%.3f,%.3f,%.3f)->(%.3f,%.3f,%.3f)",
                      expected.plPos[0], expected.plPos[1], expected.plPos[2],
                      actual.plPos[0], actual.plPos[1], actual.plPos[2]);
        appendTinyHexVec(tmp, sizeof(tmp), expected.plPos, actual.plPos, 3);
        appendPart(tmp);
    }
    if (expected.plActSet != actual.plActSet || expected.plActId != actual.plActId ||
        !FloatBitsEqual(expected.plActTime, actual.plActTime)) {
        std::snprintf(tmp, sizeof(tmp), "plAct=%d:%d(%.4f)->%d:%d(%.4f)",
                      expected.plActSet, expected.plActId, expected.plActTime,
                      actual.plActSet, actual.plActId, actual.plActTime);
        appendTinyHexScalar(tmp, sizeof(tmp), expected.plActTime, actual.plActTime);
        appendPart(tmp);
    }
    if (!FloatBitsEqual(expected.camPitch, actual.camPitch) ||
        !FloatBitsEqual(expected.camYaw, actual.camYaw)) {
        const float expCam[2] = { expected.camPitch, expected.camYaw };
        const float actCam[2] = { actual.camPitch, actual.camYaw };
        std::snprintf(tmp, sizeof(tmp), "cam=(%.5f,%.5f)->(%.5f,%.5f)",
                      expected.camPitch, expected.camYaw, actual.camPitch, actual.camYaw);
        appendTinyHexVec(tmp, sizeof(tmp), expCam, actCam, 2);
        appendPart(tmp);
    }
    if (!FloatBitsEqual(expected.emPos[0], actual.emPos[0]) ||
        !FloatBitsEqual(expected.emPos[1], actual.emPos[1]) ||
        !FloatBitsEqual(expected.emPos[2], actual.emPos[2])) {
        std::snprintf(tmp, sizeof(tmp), "emPos=(%.3f,%.3f,%.3f)->(%.3f,%.3f,%.3f)",
                      expected.emPos[0], expected.emPos[1], expected.emPos[2],
                      actual.emPos[0], actual.emPos[1], actual.emPos[2]);
        appendTinyHexVec(tmp, sizeof(tmp), expected.emPos, actual.emPos, 3);
        appendPart(tmp);
    }
    if (expected.emActSet != actual.emActSet || expected.emActId != actual.emActId ||
        !FloatBitsEqual(expected.emActTime, actual.emActTime)) {
        std::snprintf(tmp, sizeof(tmp), "emAct=%d:%d(%.4f)->%d:%d(%.4f)",
                      expected.emActSet, expected.emActId, expected.emActTime,
                      actual.emActSet, actual.emActId, actual.emActTime);
        appendTinyHexScalar(tmp, sizeof(tmp), expected.emActTime, actual.emActTime);
        appendPart(tmp);
    }
    if (!FloatBitsEqual(expected.emHeadPos[0], actual.emHeadPos[0]) ||
        !FloatBitsEqual(expected.emHeadPos[1], actual.emHeadPos[1]) ||
        !FloatBitsEqual(expected.emHeadPos[2], actual.emHeadPos[2])) {
        std::snprintf(tmp, sizeof(tmp), "emHeadPos=(%.2f,%.2f,%.2f)->(%.2f,%.2f,%.2f)",
                      expected.emHeadPos[0], expected.emHeadPos[1], expected.emHeadPos[2],
                      actual.emHeadPos[0], actual.emHeadPos[1], actual.emHeadPos[2]);
        appendTinyHexVec(tmp, sizeof(tmp), expected.emHeadPos, actual.emHeadPos, 3);
        appendPart(tmp);
    }
    if (!FloatBitsEqual(expected.emCurHp, actual.emCurHp) ||
        !FloatBitsEqual(expected.emHeadBreakCurHp, actual.emHeadBreakCurHp)) {
        std::snprintf(tmp, sizeof(tmp), "emHp=%.1f(hd=%.1f)->%.1f(hd=%.1f)",
                      expected.emCurHp, expected.emHeadBreakCurHp,
                      actual.emCurHp, actual.emHeadBreakCurHp);
        appendPart(tmp);
    }
    if (expected.gsChargeLevel != actual.gsChargeLevel ||
        !FloatBitsEqual(expected.gsChargeTimer, actual.gsChargeTimer) ||
        expected.plSharpness != actual.plSharpness ||
        expected.hitstopState != actual.hitstopState) {
        std::snprintf(tmp, sizeof(tmp), "gs(lv=%d t=%.3f shp=%d hs=%d)->(lv=%d t=%.3f shp=%d hs=%d)",
                      expected.gsChargeLevel, expected.gsChargeTimer, expected.plSharpness, expected.hitstopState,
                      actual.gsChargeLevel, actual.gsChargeTimer, actual.plSharpness, actual.hitstopState);
        appendPart(tmp);
    }
    if (expected.thkSeq != actual.thkSeq || expected.critSeq != actual.critSeq ||
        expected.emPhase != actual.emPhase || expected.emFinalMode != actual.emFinalMode ||
        expected.emHeadTenderized != actual.emHeadTenderized) {
        std::snprintf(tmp, sizeof(tmp), "rng/phase(thk=%u crit=%u ph=%d fm=%d tend=%u)->(thk=%u crit=%u ph=%d fm=%d tend=%u)",
                      expected.thkSeq, expected.critSeq, expected.emPhase, expected.emFinalMode,
                      static_cast<unsigned>(expected.emHeadTenderized),
                      actual.thkSeq, actual.critSeq, actual.emPhase, actual.emFinalMode,
                      static_cast<unsigned>(actual.emHeadTenderized));
        appendPart(tmp);
    }

    if (diffs == 0U && outBuf && outCap > 0U) {
        std::snprintf(outBuf, outCap, "<all snapshot fields identical>");
    }
    return diffs;
}

void FormatQuestTimeMMSScc(double elapsedSec,
                           char* outBuf,
                           std::size_t outCap) noexcept {
    if (!outBuf || outCap == 0U) return;
    if (!std::isfinite(elapsedSec) || elapsedSec < 0.0) elapsedSec = 0.0;
    const std::uint64_t totalCs = static_cast<std::uint64_t>(elapsedSec * 100.0 + 1e-6);
    const std::uint64_t mins    = totalCs / 6000ULL;
    const std::uint64_t secs    = (totalCs / 100ULL) % 60ULL;
    const std::uint64_t cs      = totalCs % 100ULL;
    std::snprintf(outBuf, outCap, "%02llu:%02llu.%02llu",
                  static_cast<unsigned long long>(mins),
                  static_cast<unsigned long long>(secs),
                  static_cast<unsigned long long>(cs));
}

void FormatSnapshotSummaryLine(const TasTelemetrySnapshot& snap,
                               char* outBuf,
                               std::size_t outCap) noexcept {
    if (!outBuf || outCap == 0U) return;
    char qTimeBuf[48]{};
    if (snap.hasQuestTimer != 0U) {
        char mmss[24]{};
        FormatQuestTimeMMSScc(snap.questElapsedSec, mmss, sizeof(mmss));
        std::snprintf(qTimeBuf, sizeof(qTimeBuf), " qTime=%s(%dF%s)",
                      mmss, snap.questElapsedTicks,
                      snap.questTimerStopped ? ",STOP" : (snap.questIsUnlimited ? ",UNLIM" : ""));
    }
    std::snprintf(
        outBuf, outCap,
        "F%u%s plPos=(%.2f,%.2f,%.2f) plQuat=(%.4f,%.4f,%.4f,%.4f) plAct=%d:%d(%.3f) stam=%.1f frost=%.1f(T%d) "
        "cam=(%.4f,%.4f) | emPos=(%.2f,%.2f,%.2f) emQuat=(%.4f,%.4f,%.4f,%.4f) emAct=%d:%d(%.3f) "
        "emHp=%.1f hdBrk=%d(%.1f) flinch=%.1f hdPos=(%.1f,%.1f,%.1f) dist=%.1f",
        snap.frame, qTimeBuf,
        snap.plPos[0], snap.plPos[1], snap.plPos[2],
        snap.plQuat[0], snap.plQuat[1], snap.plQuat[2], snap.plQuat[3],
        snap.plActSet, snap.plActId, snap.plActTime,
        snap.plCurStamina, snap.frostcraftGauge, snap.frostcraftTier,
        snap.camPitch, snap.camYaw,
        snap.emPos[0], snap.emPos[1], snap.emPos[2],
        snap.emQuat[0], snap.emQuat[1], snap.emQuat[2], snap.emQuat[3],
        snap.emActSet, snap.emActId, snap.emActTime,
        snap.emCurHp, snap.emHeadBreakCount, snap.emHeadBreakCurHp, snap.emHeadFlinchCurHp,
        snap.emHeadPos[0], snap.emHeadPos[1], snap.emHeadPos[2], snap.distToHead3D);
}

} // namespace tas
