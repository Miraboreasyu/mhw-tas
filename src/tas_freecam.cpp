#include "tas_freecam.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace tas {
namespace {

constexpr float kPi       = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;

inline float ClampFloat(float v, float lo, float hi, float fallback) noexcept {
    if (!std::isfinite(v)) return fallback;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

inline float WrapDeg180(float deg) noexcept {
    if (!std::isfinite(deg)) return 0.0f;
    float w = std::fmod(deg + 180.0f, 360.0f);
    if (w < 0.0f) w += 360.0f;
    return w - 180.0f;
}

inline std::int32_t SaturatingAddI32(std::int32_t a, std::int32_t b) noexcept {
    const std::int64_t sum = static_cast<std::int64_t>(a) + static_cast<std::int64_t>(b);
    constexpr std::int64_t kMin = static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::min());
    constexpr std::int64_t kMax = static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max());
    if (sum < kMin) return std::numeric_limits<std::int32_t>::min();
    if (sum > kMax) return std::numeric_limits<std::int32_t>::max();
    return static_cast<std::int32_t>(sum);
}

inline bool IsFiniteVec3(const float v[3]) noexcept {
    return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
}

inline bool IsFiniteMat16(const float m[16]) noexcept {
    for (int i = 0; i < 16; ++i) {
        if (!std::isfinite(m[i])) return false;
    }
    return true;
}

} // namespace

TasFreeCamConfig SanitizeFreeCamConfig(const TasFreeCamConfig& raw) noexcept {
    TasFreeCamConfig out = raw;
    out.mouseSens = ClampFloat(raw.mouseSens, kFreeCamMinMouseSens, kFreeCamMaxMouseSens, kFreeCamDefaultMouseSens);
    out.stickSens = ClampFloat(raw.stickSens, kFreeCamMinStickSens, kFreeCamMaxStickSens, kFreeCamDefaultStickSens);
    out.zoomStep  = ClampFloat(raw.zoomStep,  kFreeCamMinZoomStep,  kFreeCamMaxZoomStep,  kFreeCamDefaultZoomStep);
    return out;
}

bool BuildLookAtRH(const float eye[3], const float target[3], float outMat[16]) noexcept {
    if (!eye || !target || !outMat || !IsFiniteVec3(eye) || !IsFiniteVec3(target)) {
        return false;
    }
    float fx = target[0] - eye[0];
    float fy = target[1] - eye[1];
    float fz = target[2] - eye[2];
    const float fLen = std::sqrt(fx * fx + fy * fy + fz * fz);
    if (!std::isfinite(fLen) || fLen < 1.0e-4f) {
        return false;
    }
    const float invFLen = 1.0f / fLen;
    fx *= invFLen;
    fy *= invFLen;
    fz *= invFLen;

    // Right vector r = normalize(cross(f, (0, 1, 0))) = normalize((-fz, 0, fx))
    float rx = -fz;
    float ry = 0.0f;
    float rz = fx;
    const float rLen = std::sqrt(rx * rx + rz * rz);
    if (std::isfinite(rLen) && rLen > 1.0e-5f) {
        const float invRLen = 1.0f / rLen;
        rx *= invRLen;
        rz *= invRLen;
    } else {
        rx = 1.0f;
        ry = 0.0f;
        rz = 0.0f;
    }

    // True camera up vector u = cross(r, f)
    const float ux = ry * fz - rz * fy;
    const float uy = rz * fx - rx * fz;
    const float uz = rx * fy - ry * fx;

    outMat[0]  = rx;
    outMat[1]  = ux;
    outMat[2]  = -fx;
    outMat[3]  = 0.0f;

    outMat[4]  = ry;
    outMat[5]  = uy;
    outMat[6]  = -fy;
    outMat[7]  = 0.0f;

    outMat[8]  = rz;
    outMat[9]  = uz;
    outMat[10] = -fz;
    outMat[11] = 0.0f;

    outMat[12] = -(eye[0] * rx + eye[1] * ry + eye[2] * rz);
    outMat[13] = -(eye[0] * ux + eye[1] * uy + eye[2] * uz);
    outMat[14] =  (eye[0] * fx + eye[1] * fy + eye[2] * fz);
    outMat[15] = 1.0f;
    return IsFiniteMat16(outMat);
}

void TasFreeCamController::SetConfig(const TasFreeCamConfig& cfg) noexcept {
    cfg_ = SanitizeFreeCamConfig(cfg);
    if (!cfg_.enabled) {
        Invalidate(/*emitCutIfDetached=*/true);
    }
}

void TasFreeCamController::Invalidate(bool emitCutIfDetached) noexcept {
    if (detached_ && emitCutIfDetached) {
        pendingCameraCut_ = true;
    }
    detached_         = false;
    hasPrevViewMat_   = false;
    pendingSnapBack_  = false;
    boundCamPtr_      = 0U;
    boundPlPtr_       = 0U;
    ClearInputAccumulators();
    detachBumpCounts_ = 0;
    detachBumpAgeSec_ = 0.0f;
    liveStickRx_      = 0.0f;
    liveStickRy_      = 0.0f;
}

void TasFreeCamController::OnPhysicalPadSample(float rx,
                                               float ry,
                                               bool r3Down,
                                               bool uiOwnsInput) noexcept {
    // Always track R3 edge before UI gate so closing an overlay while holding R3 never false-triggers.
    const bool r3Rising = (!prevPhysR3Down_ && r3Down);
    prevPhysR3Down_ = r3Down;

    if (uiOwnsInput) {
        liveStickRx_ = 0.0f;
        liveStickRy_ = 0.0f;
        return;
    }

    if (r3Rising && detached_) {
        pendingSnapBack_ = true;
    }

    const float cleanX = ClampFloat(rx, -1.0f, 1.0f, 0.0f);
    const float cleanY = ClampFloat(ry, -1.0f, 1.0f, 0.0f);
    const float mag    = std::hypot(cleanX, cleanY);
    if (!std::isfinite(mag) || mag <= kFreeCamStickDeadzone) {
        liveStickRx_ = 0.0f;
        liveStickRy_ = 0.0f;
        return;
    }

    const float scaledMag = ClampFloat(
        (mag - kFreeCamStickDeadzone) / (1.0f - kFreeCamStickDeadzone),
        0.0f, 1.0f, 0.0f);
    const float scale = scaledMag / mag;
    liveStickRx_ = cleanX * scale;
    liveStickRy_ = cleanY * scale;
}

void TasFreeCamController::OnPhysicalMouseSample(std::int32_t rawDx,
                                                 std::int32_t rawDy,
                                                 std::int32_t rawWheel,
                                                 bool uiOwnsInput) noexcept {
    if (uiOwnsInput) {
        ClearInputAccumulators();
        detachBumpCounts_ = 0;
        detachBumpAgeSec_ = 0.0f;
        return;
    }
    accumMouseDx_ = SaturatingAddI32(accumMouseDx_, rawDx);
    accumMouseDy_ = SaturatingAddI32(accumMouseDy_, rawDy);
    accumWheel_   = SaturatingAddI32(accumWheel_,   rawWheel);
}

TasFreeCamRenderStep TasFreeCamController::EvaluateRenderFrame(bool eligible,
                                                               bool isActiveSimTick,
                                                               float renderDtSec,
                                                               bool seedValid,
                                                               const TasFreeCamSeedPose& seed) noexcept {
    TasFreeCamRenderStep out{};
    const float dt = ClampFloat(renderDtSec, 0.0f, kFreeCamMaxDtSec, 0.0f);

    const bool effectiveEligible =
        cfg_.enabled && eligible && !(cfg_.pauseOnly && isActiveSimTick);
    if (!effectiveEligible) {
        Invalidate(/*emitCutIfDetached=*/true);
        out.requestCameraCut = ConsumePendingCut();
        return out;
    }

    if (pendingSnapBack_) {
        pendingSnapBack_ = false;
        Invalidate(/*emitCutIfDetached=*/true);
        out.requestCameraCut = ConsumePendingCut();
        return out;
    }

    const bool seedUsable =
        seedValid &&
        seed.camPtr != 0U &&
        seed.plPtr != 0U &&
        IsFiniteVec3(seed.camEye) &&
        IsFiniteVec3(seed.camLookAt) &&
        IsFiniteVec3(seed.plPos) &&
        IsFiniteMat16(seed.origViewMat);

    if (detached_ &&
        (!seedUsable || seed.camPtr != boundCamPtr_ || seed.plPtr != boundPlPtr_)) {
        Invalidate(/*emitCutIfDetached=*/true);
        out.requestCameraCut = ConsumePendingCut();
        return out;
    }

    bool justDetached = false;
    if (!detached_) {
        const bool stickActive = (liveStickRx_ != 0.0f || liveStickRy_ != 0.0f);
        const bool wheelActive = (accumWheel_ != 0);

        const std::int64_t frameCounts =
            std::llabs(static_cast<std::int64_t>(accumMouseDx_)) +
            std::llabs(static_cast<std::int64_t>(accumMouseDy_));
        if (frameCounts > 0) {
            if (detachBumpCounts_ > 0 && (detachBumpAgeSec_ + dt) > kFreeCamDetachWindowSec) {
                detachBumpCounts_ = 0;
                detachBumpAgeSec_ = 0.0f;
            } else if (detachBumpCounts_ > 0) {
                detachBumpAgeSec_ += dt;
            } else {
                detachBumpAgeSec_ = 0.0f;
            }
            if (detachBumpCounts_ > (std::numeric_limits<std::int64_t>::max() - frameCounts)) {
                detachBumpCounts_ = std::numeric_limits<std::int64_t>::max();
            } else {
                detachBumpCounts_ += frameCounts;
            }
        } else if (detachBumpCounts_ > 0) {
            detachBumpAgeSec_ += dt;
            if (detachBumpAgeSec_ > kFreeCamDetachWindowSec) {
                detachBumpCounts_ = 0;
                detachBumpAgeSec_ = 0.0f;
            }
        }
        const bool mouseActive = (detachBumpCounts_ >= kFreeCamMouseDetachCounts);

        if (!(stickActive || wheelActive || mouseActive) || !seedUsable) {
            ClearInputAccumulators();
            out.requestCameraCut = ConsumePendingCut();
            return out;
        }

        // First-detach 0-pixel-jump seeding from active uMhCamera & uPlayer
        const float vx = seed.camLookAt[0] - seed.camEye[0];
        const float vy = seed.camLookAt[1] - seed.camEye[1];
        const float vz = seed.camLookAt[2] - seed.camEye[2];
        const float dist = std::sqrt(vx * vx + vy * vy + vz * vz);
        if (!std::isfinite(dist) || dist < 1.0f) {
            ClearInputAccumulators();
            out.requestCameraCut = ConsumePendingCut();
            return out;
        }

        orbitDistCm_ = ClampFloat(dist, kFreeCamMinDistCm, kFreeCamMaxDistCm, kFreeCamDefaultDistCm);
        const float invDist = 1.0f / dist;
        const float fwdX = vx * invDist;
        const float fwdY = vy * invDist;
        const float fwdZ = vz * invDist;

        // MHW camera convention: positive pitch looks DOWN, fwd = (cos(p)*sin(y), -sin(p), cos(p)*cos(y))
        const float sinPitch = ClampFloat(-fwdY, -1.0f, 1.0f, 0.0f);
        orbitPitchDeg_ = ClampFloat(std::asin(sinPitch) * kRadToDeg,
                                    kFreeCamMinPitchDeg, kFreeCamMaxPitchDeg, 0.0f);
        const float horiz = std::hypot(fwdX, fwdZ);
        orbitYawDeg_ = (horiz > 1.0e-4f) ? WrapDeg180(std::atan2(fwdX, fwdZ) * kRadToDeg) : 0.0f;

        float offX = seed.camLookAt[0] - seed.plPos[0];
        float offY = seed.camLookAt[1] - seed.plPos[1];
        float offZ = seed.camLookAt[2] - seed.plPos[2];
        const float offXz = std::hypot(offX, offZ);
        if (std::isfinite(offXz) && offXz > kFreeCamMaxAnchorXzCm && offXz > 1.0e-4f) {
            const float s = kFreeCamMaxAnchorXzCm / offXz;
            offX *= s;
            offZ *= s;
        }
        anchorOffset_[0] = ClampFloat(offX, -kFreeCamMaxAnchorXzCm, kFreeCamMaxAnchorXzCm, 0.0f);
        anchorOffset_[1] = ClampFloat(offY, kFreeCamMinAnchorYCm,   kFreeCamMaxAnchorYCm,   120.0f);
        anchorOffset_[2] = ClampFloat(offZ, -kFreeCamMaxAnchorXzCm, kFreeCamMaxAnchorXzCm, 0.0f);

        std::memcpy(prevViewMat_, seed.origViewMat, sizeof(prevViewMat_));
        hasPrevViewMat_   = true;
        boundCamPtr_      = seed.camPtr;
        boundPlPtr_       = seed.plPtr;
        detached_         = true;
        justDetached      = true;
        detachBumpCounts_ = 0;
        detachBumpAgeSec_ = 0.0f;
        // Drain initial mouse motion on frame 1 so detach pose matches camEye -> camLookAt with 0 jump;
        // keep accumWheel_ if wheel triggered detach so a single scroll notch zooms immediately.
        accumMouseDx_ = 0;
        accumMouseDy_ = 0;
    }

    if (!justDetached) {
        const float ySign = cfg_.invertY ? -1.0f : 1.0f;
        const float dYaw =
            static_cast<float>(accumMouseDx_) * cfg_.mouseSens +
            liveStickRx_ * cfg_.stickSens * dt;
        const float dPitch = ySign * (
            static_cast<float>(accumMouseDy_) * cfg_.mouseSens -
            liveStickRy_ * cfg_.stickSens * dt);
        orbitYawDeg_   = WrapDeg180(orbitYawDeg_ + dYaw);
        orbitPitchDeg_ = ClampFloat(orbitPitchDeg_ + dPitch,
                                    kFreeCamMinPitchDeg, kFreeCamMaxPitchDeg, orbitPitchDeg_);
    }

    if (accumWheel_ != 0) {
        const float notches = static_cast<float>(accumWheel_) / 120.0f;
        const float factor  = std::pow(cfg_.zoomStep, -notches);
        if (std::isfinite(factor) && factor > 0.0f) {
            orbitDistCm_ = ClampFloat(orbitDistCm_ * factor,
                                      kFreeCamMinDistCm, kFreeCamMaxDistCm, orbitDistCm_);
        }
    }
    ClearInputAccumulators();

    const float target[3] = {
        seed.plPos[0] + anchorOffset_[0],
        seed.plPos[1] + anchorOffset_[1],
        seed.plPos[2] + anchorOffset_[2]
    };
    const float pitchRad = orbitPitchDeg_ * kDegToRad;
    const float yawRad   = orbitYawDeg_   * kDegToRad;
    const float cosPitch = std::cos(pitchRad);
    const float fwd[3] = {
        cosPitch * std::sin(yawRad),
        -std::sin(pitchRad),
        cosPitch * std::cos(yawRad)
    };
    const float eye[3] = {
        target[0] - fwd[0] * orbitDistCm_,
        target[1] - fwd[1] * orbitDistCm_,
        target[2] - fwd[2] * orbitDistCm_
    };

    float curMat[16]{};
    if (!BuildLookAtRH(eye, target, curMat)) {
        Invalidate(/*emitCutIfDetached=*/true);
        out.requestCameraCut = ConsumePendingCut();
        return out;
    }

    std::memcpy(out.viewMat, curMat, sizeof(out.viewMat));
    if (hasPrevViewMat_) {
        std::memcpy(out.prevViewMat, prevViewMat_, sizeof(out.prevViewMat));
    } else {
        std::memcpy(out.prevViewMat, curMat, sizeof(out.prevViewMat));
    }
    std::memcpy(prevViewMat_, curMat, sizeof(prevViewMat_));
    hasPrevViewMat_      = true;
    out.overrideViewport = true;
    out.requestCameraCut = ConsumePendingCut();
    return out;
}

} // namespace tas
