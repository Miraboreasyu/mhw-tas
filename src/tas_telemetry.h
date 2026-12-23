#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS Plugin — Read-Only SEH Telemetry, 64-Byte
//  Desync Fingerprinting, Cause Classification & Phase-0 Live Probe Dumper
// ============================================================================
#include "tas_config_macros.h"
#include "tas_diag_types.h"
#include "tas_types.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace tas {

// Finds the active local player unit (`uPlayer*`) via `sPlayer::getMainPlayer` (SEH-safe, read-only).
// Returns 0 if unavailable or not alive (`(flags & 0x0E) == 0`).
std::uintptr_t FindMainPlayerSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept;

// Finds the active Fatalis (`uEm013`, `mEmId == 101 == 0x65`) in `sEnemy` (SEH-safe, read-only).
// Returns 0 if no alive Fatalis is present.
std::uintptr_t FindFatalisSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept;

// Finds the primary active large monster (`uEnemy`) in `sEnemy` (SEH-safe, read-only).
// Prefers Fatalis (`0x65`) if present; otherwise picks the closest alive large monster
// using `0x143255990` (`Monster::isLargeMonster`) with SEH fallback to active `cEmDamageCheck` parts.
std::uintptr_t FindPrimaryMonsterSEH(std::uintptr_t exeBase,
                                     std::uintptr_t exeEnd,
                                     const float* optPlayerPos = nullptr) noexcept;

// Finds the active visible `uMhCamera*` from `sMhMain -> sMhCamera` viewports (SEH-safe, read-only).
std::uintptr_t FindActiveCameraSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept;

// Resets the calling thread's cached `cpStaminaController` lookup tuple (call in `TasEngine::Init()`).
void ResetTelemetryThreadCache() noexcept;

// Pure read-only SEH telemetry collector for Greatsword (`uWp00`, `PlMotionInput`,
// hitstop, Frostcraft, sharpness, stamina, defense/tackle) and Fatalis (`uEm013`
// HP, phase, P1->P2 threshold, head break count/HP, flinch HP, tenderize timer,
// action, position, dynamically resolved head bone distance & yaw angle).
bool CollectTelemetrySEH(std::uintptr_t exeBase,
                         std::uintptr_t exeEnd,
                         std::uint32_t frame,
                         std::uint16_t thkSeq,
                         std::uint16_t critSeq,
                         TasTelemetrySnapshot& out,
                         float targetFps = 60.0f) noexcept;

// Computes the exact 32-bit FNV-1a digest over `fp[0x04..0x3B]` plus unpacked
// sub-fields (`plQuat`, `emQuat`, `emHeadFlinchCurHp`, `plCurStamina`,
// `frostcraftGauge`, `emHeadBreakCount`) matching #8 §4.
std::uint32_t ComputeFingerprintHash32(const TasDesyncFingerprint& fp,
                                       const TasTelemetrySnapshot& snap) noexcept;

// Packs a `TasTelemetrySnapshot` into a compact 64-byte `TasDesyncFingerprint`.
void BuildFingerprintFromSnapshot(const TasTelemetrySnapshot& snap,
                                  TasDesyncFingerprint& outFp) noexcept;

// Captures a live 64-byte `TasDesyncFingerprint` via SEH-protected read-only
// telemetry (optionally also returning the full `TasTelemetrySnapshot`).
bool CaptureFingerprintSEH(std::uintptr_t exeBase,
                           std::uintptr_t exeEnd,
                           std::uint32_t frame,
                           std::uint16_t thkSeq,
                           std::uint16_t critSeq,
                           TasDesyncFingerprint& outFp,
                           TasTelemetrySnapshot* outOptionalSnap = nullptr,
                           float targetFps = 60.0f) noexcept;

// Compares two 64-byte fingerprints.
// Returns `true` if bit-identical (including `stateHash32`), or `false` if diverged
// and populates `outDiff` with the exact cause class (`TasDesyncCause`), diff mask,
// and human-readable diagnostic summary.
bool CompareFingerprints(const TasDesyncFingerprint& expected,
                         const TasDesyncFingerprint& actual,
                         TasFingerprintDiff& outDiff) noexcept;

const char* DesyncCauseName(TasDesyncCause cause) noexcept;

// Computes exact IEEE-754 ordered signed ULP distance (`ordered(actual) - ordered(expected)`),
// canonicalizing `-0.0f` and `+0.0f` to `0x00000000U`.
// Populates `outExpBits` and `outActBits` with canonicalized raw IEEE-754 bits.
// Returns `false` (with `outSignedUlp = 0`) if either input is NaN or Inf.
bool ComputeSignedFloatUlpDiff(float expected,
                               float actual,
                               std::int64_t& outSignedUlp,
                               std::uint32_t& outExpBits,
                               std::uint32_t& outActBits) noexcept;

// Formats compact `field=0xEXP->0xACT(ulp=+N,d=...)` entries for all differing unpacked floats
// in `TasDesyncFingerprint` (`plPos.x/y/z`, `plActTime`, `emPos.x/y/z`, `emCurHp`, `emHeadBreakHp`)
// plus `stateHash32=0xEXP->0xACT` if `stateHash32` differs. Writes `<none>` when 0 items differ.
// Returns the count of differing items emitted.
std::uint32_t FormatFingerprintUlpHexDiff(const TasDesyncFingerprint& expected,
                                          const TasDesyncFingerprint& actual,
                                          char* outBuf,
                                          std::size_t outCap) noexcept;

// Evaluates whether a `CompareFingerprints` mismatch (`diff.diverged == true`) is strictly
// a benign sub-millimeter float ULP drift with 100% matching discrete actions/flags/HP/RNG
// and verified `stateHash32` sub-fields (32-bit FNV-1a sub-field integrity check when `expSnapOrNull == nullptr`,
// or direct sub-field check when `expSnapOrNull != nullptr`).
bool IsBenignSubMmUlpDrift(const TasFingerprintDiff& diff,
                           const TasTelemetrySnapshot* expSnapOrNull,
                           const TasTelemetrySnapshot* actSnapOrNull) noexcept;

// Compares two full `TasTelemetrySnapshot`s (all `stateHash32` sub-fields plus primary
// gameplay/camera/headbone state) and formats exact `field=(expected -> actual)` diffs
// into `outBuf`. Returns the number of differing fields found (0 if identical).
std::uint32_t FormatSnapshotFieldDiff(const TasTelemetrySnapshot& expected,
                                      const TasTelemetrySnapshot& actual,
                                      char* outBuf,
                                      std::size_t outCap) noexcept;

// Formats a compact single-line state summary of `snap` (for `verify10_report.txt` & logs).
void FormatSnapshotSummaryLine(const TasTelemetrySnapshot& snap,
                               char* outBuf,
                               std::size_t outCap) noexcept;

// Formats elapsed quest seconds into `MM:SS.cc` (e.g. `01:40.41`).
void FormatQuestTimeMMSScc(double elapsedSec,
                           char* outBuf,
                           std::size_t outCap) noexcept;

// Formats a compact IEEE-754 hex diff/dump line comparing `expected` vs `actual`
// `TasEmoteCamDiag` (`emote`, `aimMode`, `slerp`, `turn`, `aimA`, `aimB`, `eye`,
// `look`, `fwd`, `smooth`, `stEye`, `eyeT`, `prox`, `spr`, `off560`, `shld`,
// `dtIdx`, `wf`, `wms`, `thr`), flagging any differing sub-fields.
// Returns the count of differing diagnostic sub-fields (0 if identical modulo aligned clock bases).
std::uint32_t FormatEmoteCamDiagDiff(const TasEmoteCamDiag& expected,
                                     const TasEmoteCamDiag& actual,
                                     char* outBuf,
                                     std::size_t outCap) noexcept;

// Pure read-only SEH reader for player `cpAnimationLayer` / `cpAnimationTree` / `SyncBlend`
// Layer-0 state (slots, `overFrame`, `prevStep`, `posDelta`, `prevRootPos`, `TransState`, `SyncBlend`).
bool ReadPlayerAnimDiagSEH(std::uintptr_t exeBase,
                           std::uintptr_t exeEnd,
                           TasAnimDiag& out,
                           bool turboActive = false,
                           std::uint8_t ffMtThreads = 1U,
                           std::uint32_t f0DispState = 0U,
                           std::int32_t f0QuestTicks = 0,
                           std::uint32_t f0WaitTicks = 0U) noexcept;

// Formats a compact IEEE-754 hex diff/dump comparing `expected` vs `actual` `TasAnimDiag`.
// Pass the same struct for both arguments to emit a single-snapshot dump (`DIFFS=[NONE]`).
// Returns the number of differing diagnostic field groups.
std::uint32_t FormatAnimDiagDiff(const TasAnimDiag& expected,
                                 const TasAnimDiag& actual,
                                 char* outBuf,
                                 std::size_t outCap) noexcept;

#if TAS_DEV_TOOLS
// Logs/formats live values for the Phase-0 micro-constants into `outBuf` (dev builds only):
//   1. `cWp00Param` (`*(uPlayer + 0x7810)`) Lv1..Lv3 charge thresholds (+0x800..+0x868)
//   2. `PlMotionInput` (`*(uPlayer + 0xE480)`) active GS derive bit indices (0..255)
//   3. `FLOAT_142f0ff30` (`exeBase + 0x2F0FF30`, deg->rad) & `FLOAT_142f16ec4` (`exeBase + 0x2F16EC4`)
//   4. `cEmUniqueEm013 + 0xC8` (P1->P2 threshold raw & scaled %)
// Pure read-only SEH; safe even outside a quest (reports unavailable sections cleanly).
bool DumpPhase0ProbeSEH(std::uintptr_t exeBase,
                        std::uintptr_t exeEnd,
                        char* outBuf,
                        std::size_t outCap) noexcept;
#endif

// ============================================================================
//  Exact MHW:I 15.23 `uMhCamera` (`0x141FA37E0` / `0x1404DA5A0`) Angle Math
//  - `camPitch` (`+0x998`) and `camYaw` (`+0x99C`) are in DEGREES:
//      fwd.x =  cos(pitch) * sin(yaw)
//      fwd.y = -sin(pitch)           (positive pitch looks DOWN)
//      fwd.z =  cos(pitch) * cos(yaw)
// ============================================================================

inline float NormalizeAngleDeg180(float deg) noexcept {
    if (!std::isfinite(deg)) return 0.0f;
    float a = std::fmod(deg + 180.0f, 360.0f);
    if (a < 0.0f) a += 360.0f;
    return a - 180.0f;
}

inline float LerpAngleDegShortest(float startDeg, float endDeg, float t) noexcept {
    const float delta = NormalizeAngleDeg180(endDeg - startDeg);
    return NormalizeAngleDeg180(startDeg + delta * t);
}

inline void ComputeCameraForwardFromDeg(float pitchDeg, float yawDeg, float outFwd[3]) noexcept {
    constexpr float kDegToRadLocal = 0.017453292519943295f;
    const float pr = pitchDeg * kDegToRadLocal;
    const float yr = yawDeg   * kDegToRadLocal;
    const float cp = std::cos(pr);
    outFwd[0] =  cp * std::sin(yr);
    outFwd[1] = -std::sin(pr);
    outFwd[2] =  cp * std::cos(yr);
}

inline bool ComputeAimAnglesDeg(const float originPos[3],
                                const float targetPos[3],
                                float yawOffsetDeg,
                                float& outPitchDeg,
                                float& outYawDeg,
                                float pitchMinDeg = -55.0f,
                                float pitchMaxDeg = 65.0f) noexcept {
    constexpr float kRadToDegLocal = 57.29577951308232f;
    const float dx = targetPos[0] - originPos[0];
    const float dy = targetPos[1] - originPos[1];
    const float dz = targetPos[2] - originPos[2];
    const float horiz = std::hypot(dx, dz);
    if (!std::isfinite(horiz) || !std::isfinite(dy) ||
        (horiz < 1e-4f && std::fabs(dy) < 1e-4f)) {
        return false;
    }
    const float rawYaw = (horiz >= 1e-4f) ? (std::atan2(dx, dz) * kRadToDegLocal) : 0.0f;
    float rawPitch = std::atan2(-dy, horiz) * kRadToDegLocal;
    if (rawPitch < pitchMinDeg) rawPitch = pitchMinDeg;
    if (rawPitch > pitchMaxDeg) rawPitch = pitchMaxDeg;
    outYawDeg   = NormalizeAngleDeg180(rawYaw + yawOffsetDeg);
    outPitchDeg = rawPitch;
    return std::isfinite(outPitchDeg) && std::isfinite(outYawDeg);
}

inline bool ComputeFatalisHeadAimAnglesDeg(const TasTelemetrySnapshot& t,
                                           float yawOffsetDeg,
                                           bool yawOnly,
                                           float& outPitchDeg,
                                           float& outYawDeg) noexcept {
    if (!t.hasPlayer || (!t.hasMonster && !t.hasFatalis) || !t.hasHeadBone) return false;
    // Use hunter XZ (`plPos`) for zero-parallax Greatsword swing alignment, and camera eye Y for vertical framing.
    const float origin[3] = {
        t.plPos[0],
        t.hasCamera ? t.camEyePos[1] : (t.plPos[1] + 160.0f),
        t.plPos[2]
    };
    float pitch = 0.0f;
    float yaw   = 0.0f;
    if (!ComputeAimAnglesDeg(origin, t.emHeadPos, yawOffsetDeg, pitch, yaw)) {
        return false;
    }
    outYawDeg   = yaw;
    outPitchDeg = yawOnly ? (t.hasCamera ? t.camPitch : 0.0f) : pitch;
    return true;
}

} // namespace tas
