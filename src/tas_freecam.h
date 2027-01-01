#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS — Hunter-Following Replay Free-Orbit Camera
//  - Zero `<windows.h>` dependency; 100% deterministic & offline unit-testable.
//  - Strict Main-Thread Ownership: `TasFreeCamController` is mutated ONLY on
//    the game simulation/render main thread.
//  - Visual-only `sCamera::Viewport[0]` matrix override (`+0xF0` / `+0x170` /
//    `+0x44`) never mutates `.mtas` tape frames, `uMhCamera`, or `cHumanController`.
// ============================================================================
#include <cstdint>

namespace tas {

constexpr float        kFreeCamMinDistCm         = 80.0f;
constexpr float        kFreeCamMaxDistCm         = 3500.0f;
constexpr float        kFreeCamDefaultDistCm     = 420.0f;
constexpr float        kFreeCamMinPitchDeg       = -85.0f;
constexpr float        kFreeCamMaxPitchDeg       = 85.0f;
constexpr float        kFreeCamStickDeadzone     = 0.18f;
constexpr std::int64_t kFreeCamMouseDetachCounts = 8;
constexpr float        kFreeCamDetachWindowSec   = 0.15f;
constexpr float        kFreeCamMaxDtSec          = 0.10f;

constexpr float        kFreeCamMinMouseSens      = 0.01f;
constexpr float        kFreeCamMaxMouseSens      = 2.00f;
constexpr float        kFreeCamDefaultMouseSens  = 0.12f;

constexpr float        kFreeCamMinStickSens      = 20.0f;
constexpr float        kFreeCamMaxStickSens      = 720.0f;
constexpr float        kFreeCamDefaultStickSens  = 160.0f;

constexpr float        kFreeCamMinZoomStep       = 1.02f;
constexpr float        kFreeCamMaxZoomStep       = 1.50f;
constexpr float        kFreeCamDefaultZoomStep   = 1.12f;

constexpr float        kFreeCamMaxAnchorXzCm     = 500.0f;
constexpr float        kFreeCamMinAnchorYCm      = -200.0f;
constexpr float        kFreeCamMaxAnchorYCm      = 500.0f;

struct TasFreeCamConfig {
    bool  enabled   = false;
    bool  pauseOnly = false;
    bool  invertY   = false;
    float mouseSens = kFreeCamDefaultMouseSens;
    float stickSens = kFreeCamDefaultStickSens;
    float zoomStep  = kFreeCamDefaultZoomStep;
};

struct TasFreeCamSeedPose {
    float          camEye[3]{};
    float          camLookAt[3]{};
    float          plPos[3]{};
    float          origViewMat[16]{};
    std::uintptr_t camPtr = 0U;
    std::uintptr_t plPtr  = 0U;
};

struct TasFreeCamRenderStep {
    bool  overrideViewport = false;
    bool  requestCameraCut = false;
    float viewMat[16]{};
    float prevViewMat[16]{};
};

TasFreeCamConfig SanitizeFreeCamConfig(const TasFreeCamConfig& raw) noexcept;

inline TasFreeCamConfig MergeFreeCamConfigOptions(const TasFreeCamConfig& base,
                                                  int enableOpt,
                                                  int pauseOnlyOpt,
                                                  int invertYOpt,
                                                  float mouseSensOpt,
                                                  float stickSensOpt,
                                                  float zoomStepOpt) noexcept {
    TasFreeCamConfig out = base;
    if (enableOpt >= 0)    out.enabled   = (enableOpt != 0);
    if (pauseOnlyOpt >= 0) out.pauseOnly = (pauseOnlyOpt != 0);
    if (invertYOpt >= 0)   out.invertY   = (invertYOpt != 0);
    if (mouseSensOpt > 0.0f) out.mouseSens = mouseSensOpt;
    if (stickSensOpt > 0.0f) out.stickSens = stickSensOpt;
    if (zoomStepOpt > 0.0f)  out.zoomStep  = zoomStepOpt;
    return SanitizeFreeCamConfig(out);
}

constexpr std::uint32_t PackFreeCamPendingU32(int enableOpt,
                                              int pauseOnlyOpt,
                                              int invertYOpt,
                                              bool resetNow) noexcept {
    const std::uint32_t b0 = (enableOpt < 0)    ? 0xFFU : (enableOpt != 0 ? 1U : 0U);
    const std::uint32_t b1 = (pauseOnlyOpt < 0) ? 0xFFU : (pauseOnlyOpt != 0 ? 1U : 0U);
    const std::uint32_t b2 = (invertYOpt < 0)   ? 0xFFU : (invertYOpt != 0 ? 1U : 0U);
    const std::uint32_t b3 = resetNow ? 1U : 0U;
    return b0 | (b1 << 8U) | (b2 << 16U) | (b3 << 24U);
}

inline void UnpackFreeCamPendingU32(std::uint32_t packed,
                                    int& outEnableOpt,
                                    int& outPauseOnlyOpt,
                                    int& outInvertYOpt,
                                    bool& outResetNow) noexcept {
    const auto dec = [](std::uint32_t v, unsigned shift) noexcept -> int {
        const std::uint8_t b = static_cast<std::uint8_t>((v >> shift) & 0xFFU);
        return (b == 0xFFU) ? -1 : ((b != 0U) ? 1 : 0);
    };
    outEnableOpt    = dec(packed, 0U);
    outPauseOnlyOpt = dec(packed, 8U);
    outInvertYOpt   = dec(packed, 16U);
    outResetNow     = (((packed >> 24U) & 0xFFU) != 0U);
}

// Exact Right-Handed row-vector LookAt matrix matching MHW 15.23 `MtMatrix::LookAt @ 0x142170350`
// (`up = (0, 1, 0)`, camera forward along `-Z` in view space).
bool BuildLookAtRH(const float eye[3], const float target[3], float outMat[16]) noexcept;

class TasFreeCamController {
public:
    TasFreeCamController() noexcept = default;

    void SetConfig(const TasFreeCamConfig& cfg) noexcept;
    TasFreeCamConfig GetConfig() const noexcept { return cfg_; }

    void Invalidate(bool emitCutIfDetached = false) noexcept;
    void RequestSnapBack() noexcept { pendingSnapBack_ = true; }

    bool IsDetached() const noexcept { return detached_; }
    float OrbitYawDeg() const noexcept { return orbitYawDeg_; }
    float OrbitPitchDeg() const noexcept { return orbitPitchDeg_; }
    float OrbitDistCm() const noexcept { return orbitDistCm_; }
    const float* AnchorOffsetCm() const noexcept { return anchorOffset_; }

    void OnPhysicalPadSample(float rx, float ry, bool r3Down, bool uiOwnsInput) noexcept;
    void OnPhysicalMouseSample(std::int32_t rawDx,
                               std::int32_t rawDy,
                               std::int32_t rawWheel,
                               bool uiOwnsInput) noexcept;

    TasFreeCamRenderStep EvaluateRenderFrame(bool eligible,
                                             bool isActiveSimTick,
                                             float renderDtSec,
                                             bool seedValid,
                                             const TasFreeCamSeedPose& seed) noexcept;

private:
    bool ConsumePendingCut() noexcept {
        const bool v = pendingCameraCut_;
        pendingCameraCut_ = false;
        return v;
    }
    void ClearInputAccumulators() noexcept {
        accumMouseDx_ = 0;
        accumMouseDy_ = 0;
        accumWheel_   = 0;
    }

    TasFreeCamConfig cfg_{};
    bool             detached_         = false;
    bool             hasPrevViewMat_   = false;
    bool             pendingSnapBack_  = false;
    bool             pendingCameraCut_ = false;
    bool             prevPhysR3Down_   = false;

    float            orbitYawDeg_      = 0.0f;
    float            orbitPitchDeg_    = 0.0f;
    float            orbitDistCm_      = kFreeCamDefaultDistCm;
    float            anchorOffset_[3]  = { 0.0f, 120.0f, 0.0f };
    float            prevViewMat_[16]{};

    std::uintptr_t   boundCamPtr_      = 0U;
    std::uintptr_t   boundPlPtr_       = 0U;

    std::int32_t     accumMouseDx_     = 0;
    std::int32_t     accumMouseDy_     = 0;
    std::int32_t     accumWheel_       = 0;
    std::int64_t     detachBumpCounts_ = 0;
    float            detachBumpAgeSec_ = 0.0f;

    float            liveStickRx_      = 0.0f;
    float            liveStickRy_      = 0.0f;
};

} // namespace tas
