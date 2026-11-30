#include "tas_telemetry_internal.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdio>

namespace tas::telemetry_detail {

std::uintptr_t ReadCurrentActionPtr(std::uintptr_t actCtrlBase,
                                    std::int32_t& outState,
                                    std::int32_t& outSet,
                                    std::int32_t& outId,
                                    float& outTime) noexcept {
    outState = *reinterpret_cast<const std::int32_t*>(actCtrlBase + kOffActCtrlState);
    outSet   = *reinterpret_cast<const std::int32_t*>(actCtrlBase + addr::kOffActCtrlCurSet);
    outId    = *reinterpret_cast<const std::int32_t*>(actCtrlBase + addr::kOffActCtrlCurId);
    outTime  = 0.0f;
    if (outSet < 0 || static_cast<std::uint32_t>(outSet) >= addr::kActCtrlSetCount ||
        outId < 0 || static_cast<std::uint32_t>(outId) >= addr::kActCtrlMaxActionsPerSet) {
        return 0U;
    }

    const std::size_t entryOff =
        static_cast<std::size_t>(outSet) * addr::kActCtrlSetEntryStride;
    const std::uintptr_t setArr = *reinterpret_cast<const std::uintptr_t*>(
        actCtrlBase + addr::kOffActCtrlTableBase + entryOff);
    const std::uint32_t setCount = *reinterpret_cast<const std::uint32_t*>(
        actCtrlBase + addr::kOffActCtrlTableCount + entryOff);
    if (!IsAlignedPtr(setArr) || static_cast<std::uint32_t>(outId) >= setCount) return 0U;

    const std::uintptr_t curAct = *reinterpret_cast<const std::uintptr_t*>(
        setArr + static_cast<std::size_t>(outId) * 8U);
    if (!IsAlignedPtr(curAct)) return 0U;

    outTime = *reinterpret_cast<const float*>(curAct + addr::kOffActionBaseTime);
    return curAct;
}

} // namespace tas::telemetry_detail

namespace tas {
using namespace telemetry_detail;

namespace {

// O(1) vtable-validated cpStaminaController cache (per-thread so Render & Sim threads never race)
thread_local std::uintptr_t g_cachedStamPl   = 0U;
thread_local std::uintptr_t g_cachedStamComp = 0U;
thread_local std::uintptr_t g_cachedStamVft  = 0U;

bool TryReadCachedStamVftSEH(std::uintptr_t compPtr, std::uintptr_t expectedVft) noexcept {
    __try {
        return (*reinterpret_cast<const std::uintptr_t*>(compPtr) == expectedVft);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::uintptr_t FindStaminaComponentFast(std::uintptr_t pl,
                                        std::uintptr_t exeBase,
                                        std::uintptr_t exeEnd) noexcept {
    if (!IsAlignedPtr(pl)) return 0U;
    if (pl == g_cachedStamPl && IsAlignedPtr(g_cachedStamComp)) {
        if (TryReadCachedStamVftSEH(g_cachedStamComp, g_cachedStamVft)) {
            return g_cachedStamComp;
        }
        g_cachedStamPl   = 0U;
        g_cachedStamComp = 0U;
        g_cachedStamVft  = 0U;
    }
    __try {
        std::uintptr_t comp = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffUnitCompMgrHead);
        for (int guard = 0; guard < 64 && IsAlignedPtr(comp); ++guard) {
            const std::uintptr_t nextComp = *reinterpret_cast<const std::uintptr_t*>(comp + addr::kOffCompNext);
            if (ObjectHasDtiName(comp, exeBase, exeEnd, "cpStaminaController")) {
                g_cachedStamPl   = pl;
                g_cachedStamComp = comp;
                g_cachedStamVft  = *reinterpret_cast<const std::uintptr_t*>(comp);
                return comp;
            }
            comp = nextComp;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_cachedStamPl   = 0U;
        g_cachedStamComp = 0U;
        g_cachedStamVft  = 0U;
    }
    return 0U;
}

void ReadGreatswordWeaponSEH(std::uintptr_t exeBase,
                             std::uintptr_t exeEnd,
                             std::uintptr_t wp,
                             TasTelemetrySnapshot& out) noexcept {
    __try {
        const char* wpName = GetObjectDtiNameFast(wp, exeBase, exeEnd);
        const bool isGs =
            (wpName != nullptr && std::strstr(wpName, "uWp00") != nullptr) ||
            (exeBase == 0U);
        if (!isGs) return;
        out.hasGsWeapon      = 1U;
        out.gsChargeTimer    = *reinterpret_cast<const float*>(wp + addr::kOffWp00ChargeTimer);
        out.gsOverchargeTime = *reinterpret_cast<const float*>(wp + addr::kOffWp00OverchargeTime);
        out.gsChargeLevel    = *reinterpret_cast<const std::int32_t*>(wp + addr::kOffWp00ChargeLevel);
        out.gsChargeType     = *reinterpret_cast<const std::int32_t*>(wp + addr::kOffWp00ChargeType);
        out.gsAuraLevel      = *reinterpret_cast<const std::int32_t*>(wp + addr::kOffWp00AuraState);
        out.gsTcsExFlag      = *reinterpret_cast<const std::uint8_t*>(wp + addr::kOffWp00TcsExFlag);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ReadPlayerBlockSEH(std::uintptr_t exeBase,
                        std::uintptr_t exeEnd,
                        std::uintptr_t pl,
                        TasTelemetrySnapshot& out,
                        float targetFps) noexcept {
    __try {
        out.hasPlayer  = 1U;
        out.uPlayerPtr = pl;

        std::memcpy(out.plPos,         reinterpret_cast<const void*>(pl + addr::kOffModelPosition), 12U);
        std::memcpy(out.plQuat,        reinterpret_cast<const void*>(pl + addr::kOffModelRotation), 16U);
        std::memcpy(out.plForward,     reinterpret_cast<const void*>(pl + addr::kOffModelForward),  12U);
        std::memcpy(out.plCamHorizFwd, reinterpret_cast<const void*>(pl + addr::kOffPlCamHorizFwd), 12U);

        const std::uintptr_t curAct = ReadCurrentActionPtr(
            pl + addr::kOffActionCtrlBase, out.plActState, out.plActSet, out.plActId, out.plActTime);
        if (curAct) {
            const char* actName = GetObjectDtiNameFast(curAct, exeBase, exeEnd);
            if (actName && std::strncmp(actName, "cSpiritTackle", 13U) == 0) {
                out.isTackle = 1U;
            }
        }

        const std::uintptr_t hpMgr = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffPlHealthMgr);
        if (IsAlignedPtr(hpMgr)) {
            out.plMaxHp = *reinterpret_cast<const float*>(hpMgr + addr::kOffHealthMax);
            out.plCurHp = *reinterpret_cast<const float*>(hpMgr + addr::kOffHealthCur);
        }

        const std::uintptr_t stamComp = FindStaminaComponentFast(pl, exeBase, exeEnd);
        if (IsAlignedPtr(stamComp)) {
            out.plCurStamina = *reinterpret_cast<const float*>(stamComp + addr::kOffStaminaCur);
            out.plMaxStamina = *reinterpret_cast<const float*>(stamComp + addr::kOffStaminaMax);
        }

        // Base weapon sharpness (`uWeaponMain`) + isolated Greatsword (`uWp00`) telemetry
        const std::uintptr_t wp = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffPlWeapon);
        if (IsAlignedPtr(wp)) {
            out.uWpPtr      = wp;
            out.plSharpness = *reinterpret_cast<const std::int32_t*>(wp + addr::kOffWpSharpness);
            ReadGreatswordWeaponSEH(exeBase, exeEnd, wp, out);
        }

        // PlMotionInput[2] + commandRestrictFlag (+0xE44C)
        out.commandRestrictFlag = *reinterpret_cast<const std::uint8_t*>(pl + addr::kOffPlCommandRestrictFlag);
        const std::uintptr_t miBase = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffPlMotionInput);
        if (IsAlignedPtr(miBase)) {
            for (int slot = 0; slot < 2; ++slot) {
                const std::uintptr_t slotPtr = miBase + static_cast<std::size_t>(slot) * addr::kPlMotionInputStride + 0x08U;
                for (int w = 0; w < 8; ++w) {
                    out.motionInputFlags[slot][w] =
                        *reinterpret_cast<const std::uint32_t*>(slotPtr + static_cast<std::size_t>(w) * 4U);
                }
            }
            DecodePlMotionInputMasks(out.motionInputFlags, out.commandRestrictFlag,
                                     out.cancelExecMask, out.cancelBufMask);
            out.cancelOpen = ((out.cancelExecMask & kCancelMaskAllCombat) != 0U) ? 1U : 0U;
        }

        // Hitstop (`uPlayer + 0xB2E0..+0xB314`, timers in 60Hz engine ticks):
        //   state 0 (PRE)  : full freeze/slowdown (`hitstopScale < 1.0f`)
        //   state 1 (RAMP) : easing back to 1.0x (`hitstopScale` ramps to 1.0f)
        //   state 2 (POST) : `hitstopScale` is ALREADY 1.0f (normal speed; NOT frozen!)
        const float safeFps  = (std::isfinite(targetFps) && targetFps >= 30.0f && targetFps <= 240.0f)
            ? targetFps : 60.0f;
        const float fpsScale = safeFps / 60.0f;
        out.hitstopState   = *reinterpret_cast<const std::int32_t*>(pl + addr::kOffPlHitstopState);
        out.hitstopScale   = *reinterpret_cast<const float*>(pl + addr::kOffPlHitstopScale);
        out.hitstopRampCur = *reinterpret_cast<const float*>(pl + addr::kOffPlHitstopRampCur);
        out.hitstopRampDur = *reinterpret_cast<const float*>(pl + addr::kOffPlHitstopRampDur);
        out.hitstopPre     = *reinterpret_cast<const float*>(pl + addr::kOffPlHitstopPreRem);
        out.hitstopPost    = *reinterpret_cast<const float*>(pl + addr::kOffPlHitstopPostRem);
        const float rampRemTicks = (out.hitstopRampDur > out.hitstopRampCur)
            ? (out.hitstopRampDur - out.hitstopRampCur) : 0.0f;
        const float preRemTicks  = (out.hitstopPre  > 0.0f) ? out.hitstopPre  : 0.0f;
        const float postRemTicks = (out.hitstopPost > 0.0f) ? out.hitstopPost : 0.0f;
        if (out.hitstopState == 0) {
            out.hitstopRemainingFrames     = (preRemTicks + rampRemTicks) * fpsScale;
            out.hitstopPostRemainingFrames = postRemTicks * fpsScale;
        } else if (out.hitstopState == 1) {
            out.hitstopRemainingFrames     = (out.hitstopScale < 0.999f) ? (rampRemTicks * fpsScale) : 0.0f;
            out.hitstopPostRemainingFrames = postRemTicks * fpsScale;
        } else if (out.hitstopState == 2) {
            out.hitstopRemainingFrames     = 0.0f;
            out.hitstopPostRemainingFrames = postRemTicks * fpsScale;
        } else {
            out.hitstopRemainingFrames     = 0.0f;
            out.hitstopPostRemainingFrames = 0.0f;
        }

        // Frostcraft (cHumStatusManager)
        const std::uintptr_t statusMgr = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffPlStatusMgr);
        if (IsAlignedPtr(statusMgr)) {
            out.frostcraftGauge = *reinterpret_cast<const float*>(statusMgr + addr::kOffStatusFrostcraftGauge);
            out.frostcraftTier  = *reinterpret_cast<const std::int32_t*>(statusMgr + addr::kOffStatusFrostcraftTier);
        }

        // Defense / i-Frame / Hyper-Armor / Mantle
        out.defFlags          = *reinterpret_cast<const std::uint32_t*>(pl + addr::kOffPlDefFlags);
        out.guardFlags        = *reinterpret_cast<const std::uint32_t*>(pl + addr::kOffPlGuardFlags);
        out.counterFlags      = *reinterpret_cast<const std::uint32_t*>(pl + addr::kOffPlCounterFlags);
        out.defFlagsLatch     = *reinterpret_cast<const std::uint32_t*>(pl + addr::kOffPlDefFlagsLatch);
        out.guardFlagsLatch   = *reinterpret_cast<const std::uint32_t*>(pl + kOffPlGuardFlagsLatch);
        out.counterFlagsLatch = *reinterpret_cast<const std::uint32_t*>(pl + kOffPlCounterFlagsLatch);
        out.superArmorSec     = *reinterpret_cast<const float*>(pl + addr::kOffPlSuperArmorSec);
        out.hyperArmorSec     = *reinterpret_cast<const float*>(pl + addr::kOffPlHyperArmorSec);
        out.noHitSec          = *reinterpret_cast<const float*>(pl + addr::kOffPlNoHitSec);
        out.evadeIframeFrames = *reinterpret_cast<const float*>(pl + addr::kOffPlEvadeIframeFrames);

        const std::uintptr_t mantleCtrl = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffPlMantleCtrl);
        if (IsAlignedPtr(mantleCtrl)) {
            out.activeMantleId = *reinterpret_cast<const std::int32_t*>(mantleCtrl + addr::kOffMantleActiveId);
        } else {
            out.activeMantleId = -1;
        }

        const std::uintptr_t mcPtr = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffPlMotionCommon);
        if (IsAlignedPtr(mcPtr)) {
            const std::uint32_t mcBits = *reinterpret_cast<const std::uint32_t*>(mcPtr + 0x08U);
            out.motionCommonNoHit = ((mcBits & (1U << 26)) != 0U) ? 1U : 0U;
        }

        const std::uint32_t effDef = out.defFlags | out.defFlagsLatch;
        out.isInvuln     = ((effDef & 0x18000000U) != 0U || out.evadeIframeFrames > 0.0f ||
                            out.noHitSec > 0.0f || out.motionCommonNoHit != 0U) ? 1U : 0U;
        out.isHyperArmor = ((effDef & 0x01800000U) != 0U || out.hyperArmorSec > 0.0f ||
                            out.activeMantleId == 3 || out.isTackle != 0U) ? 1U : 0U;
        out.isSuperArmor = ((effDef & 0x00400000U) != 0U || out.superArmorSec > 0.0f) ? 1U : 0U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ReadCameraBlockSEH(std::uintptr_t exeBase,
                        std::uintptr_t exeEnd,
                        std::uintptr_t cam,
                        TasTelemetrySnapshot& out) noexcept {
    __try {
        out.hasCamera = 1U;
        std::memcpy(out.camEyePos,    reinterpret_cast<const void*>(cam + addr::kOffCamEyePos),    12U);
        std::memcpy(out.camLookAtPos, reinterpret_cast<const void*>(cam + addr::kOffCamLookAtPos), 12U);
        // Only read uMhCamera-specific pitch/yaw (+0x998/+0x99C) when the camera is uMhCamera
        // (or has no DTI in offline unit-test mocks); non-uMhCamera cutscene/wingdrake cameras
        // are smaller objects where +0x998 reads adjacent heap memory.
        const bool knownNonMhCam = (GetObjectDtiFast(cam, exeBase, exeEnd) != 0U) &&
                                   !ObjectHasDtiName(cam, exeBase, exeEnd, "uMhCamera");
        if (!knownNonMhCam) {
            out.camPitch = *reinterpret_cast<const float*>(cam + addr::kOffCamPitch);
            out.camYaw   = *reinterpret_cast<const float*>(cam + addr::kOffCamYaw);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ReadPlayerDiagSEH(std::uintptr_t pl, TasEmoteCamDiag& out) noexcept {
    if (!IsAlignedPtr(pl)) return;
    __try {
        std::memcpy(out.aimPosA, reinterpret_cast<const void*>(pl + addr::kOffPlAimPosA), 12U);
        std::memcpy(out.aimPosB, reinterpret_cast<const void*>(pl + addr::kOffPlAimPosB), 12U);
        out.turnAngleDeg   = *reinterpret_cast<const float*>(pl + addr::kOffPlTurnAngleDeg);
        out.turnAppliedDeg = *reinterpret_cast<const float*>(pl + addr::kOffPlTurnAppliedDeg);
        out.turnActive     = *reinterpret_cast<const std::uint8_t*>(pl + addr::kOffPlTurnActive);
        out.slerpMode      = *reinterpret_cast<const std::uint32_t*>(pl + addr::kOffPlSlerpMode);
        out.hasDiag       |= 0x01U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    __try {
        out.aimMode        = *reinterpret_cast<const std::uint32_t*>(pl + addr::kOffPlAimMode);
        out.emoteId        = *reinterpret_cast<const std::uint32_t*>(pl + addr::kOffPlEmoteId);
        out.hasDiag       |= 0x01U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ReadCameraDiagSEH(std::uintptr_t exeBase,
                       std::uintptr_t exeEnd,
                       std::uintptr_t cam,
                       TasEmoteCamDiag& out) noexcept {
    if (!IsAlignedPtr(cam)) return;
    bool knownNonMhCam = false;
    __try {
        std::memcpy(out.camEyePos, reinterpret_cast<const void*>(cam + addr::kOffCamEyePos), 12U);
        std::memcpy(out.camLookAt, reinterpret_cast<const void*>(cam + addr::kOffCamLookAt), 12U);
        out.hasDiag |= 0x02U;
        knownNonMhCam = (GetObjectDtiFast(cam, exeBase, exeEnd) != 0U) &&
                        !ObjectHasDtiName(cam, exeBase, exeEnd, "uMhCamera");
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
    if (knownNonMhCam) return;
    __try {
        std::memcpy(out.camFwd,          reinterpret_cast<const void*>(cam + addr::kOffCamForward),      12U);
        std::memcpy(out.camSmoothTarget, reinterpret_cast<const void*>(cam + addr::kOffCamSmoothTarget), 12U);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    __try {
        out.camShoulderOffset = *reinterpret_cast<const float*>(cam + addr::kOffCamShoulderOffset);
        out.camDtRingIdx      = *reinterpret_cast<const std::uint32_t*>(cam + addr::kOffCamDtRingIdx);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    __try {
        std::memcpy(out.camStartEye,  reinterpret_cast<const void*>(cam + addr::kOffCamStartEye),  12U);
        out.camEyeLerpT = *reinterpret_cast<const float*>(cam + addr::kOffCamEyeLerpCur);
        std::memcpy(out.camProxOff,   reinterpret_cast<const void*>(cam + addr::kOffCamProxOff),   12U);
        std::memcpy(out.camSpringPos, reinterpret_cast<const void*>(cam + addr::kOffCamSpringCur), 12U);
        std::memcpy(out.camWorldOff,  reinterpret_cast<const void*>(cam + addr::kOffCamWorldOffB), 12U);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ReadMainClockDiagSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, TasEmoteCamDiag& out) noexcept {
    if (!exeBase || (exeBase + addr::kRvaSMhMainPtr + 8U) > exeEnd) return;
    __try {
        const std::uintptr_t mhMain = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhMainPtr);
        if (!IsAlignedPtr(mhMain)) return;
        out.wallMs    = *reinterpret_cast<const std::uint64_t*>(mhMain + addr::kOffMainWallMs);
        out.wallFrame = *reinterpret_cast<const std::uint32_t*>(mhMain + addr::kOffMainWallFrame);
        out.threadNum = *reinterpret_cast<const std::uint32_t*>(mhMain + addr::kOffMainThreadNum);
        out.hasDiag  |= 0x04U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

} // namespace

std::uintptr_t FindMainPlayerSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    if (!exeBase) return 0U;
    __try {
        if ((exeBase + addr::kRvaSPlayerPtr + 8U) <= exeEnd) {
            const std::uintptr_t sPlayer = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSPlayerPtr);
            if (IsAlignedPtr(sPlayer)) {
                std::uint32_t cnt = *reinterpret_cast<const std::uint32_t*>(sPlayer + addr::kOffSPlayerGlobalCnt);
                if (cnt > 4U) cnt = 4U;
                for (std::uint32_t i = 0U; i < cnt; ++i) {
                    const std::uintptr_t pl = *reinterpret_cast<const std::uintptr_t*>(
                        sPlayer + addr::kOffSPlayerGlobalArr + static_cast<std::size_t>(i) * 8U);
                    if (!IsAlignedPtr(pl)) continue;
                    if ((*reinterpret_cast<const std::uint8_t*>(pl + addr::kOffUnitAliveFlags) & 0x0EU) == 0U) continue;
                    if ((*reinterpret_cast<const std::uint8_t*>(pl + addr::kOffPlMainFlags) & 0x01U) != 0U) {
                        return pl;
                    }
                }
            }
        }
        if ((exeBase + addr::kRvaSPlayerLegacyPtr + 8U) <= exeEnd) {
            const std::uintptr_t spLeg = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSPlayerLegacyPtr);
            if (IsAlignedPtr(spLeg)) {
                const std::uintptr_t pl = *reinterpret_cast<const std::uintptr_t*>(spLeg + addr::kOffSPlayerLegacyLocal);
                if (IsAlignedPtr(pl) &&
                    (*reinterpret_cast<const std::uint8_t*>(pl + addr::kOffUnitAliveFlags) & 0x0EU) != 0U) {
                    return pl;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return 0U;
}

std::uintptr_t FindActiveCameraSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    if (!exeBase || (exeBase + addr::kRvaSMhMainPtr + 8U) > exeEnd) return 0U;
    __try {
        const std::uintptr_t mhMain = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhMainPtr);
        if (!IsAlignedPtr(mhMain)) return 0U;
        const std::uintptr_t camSys = *reinterpret_cast<const std::uintptr_t*>(mhMain + addr::kOffMhMainCamera);
        if (!IsAlignedPtr(camSys)) return 0U;
        for (std::size_t vpIdx = 0U; vpIdx < 8U; ++vpIdx) {
            const std::uintptr_t vp = camSys + vpIdx * addr::kCameraViewportStride;
            if (*reinterpret_cast<const std::uint8_t*>(vp + kOffVpVisible) == 0U) continue;
            const std::uintptr_t cam = *reinterpret_cast<const std::uintptr_t*>(vp + addr::kOffVpCameraPtr);
            if (IsAlignedPtr(cam)) return cam;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return 0U;
}

bool CollectTelemetrySEH(std::uintptr_t exeBase,
                         std::uintptr_t exeEnd,
                         std::uint32_t frame,
                         std::uint16_t thkSeq,
                         std::uint16_t critSeq,
                         TasTelemetrySnapshot& out,
                         float targetFps) noexcept {
    std::memset(&out, 0, sizeof(out));
    out.frame          = frame;
    out.thkSeq         = thkSeq;
    out.critSeq        = critSeq;
    out.plActSet       = -1;
    out.plActId        = -1;
    out.gsChargeType   = -1;
    out.hitstopState   = -1;
    out.activeMantleId = -1;
    out.emPhase        = -1;
    out.emActSet       = -1;
    out.emActId        = -1;
    out.emHeadJointId  = -1;

    if (!exeBase || exeEnd <= exeBase) return false;

    const std::uintptr_t pl = FindMainPlayerSEH(exeBase, exeEnd);
    if (IsAlignedPtr(pl)) {
        ReadPlayerBlockSEH(exeBase, exeEnd, pl, out, targetFps);
        ReadPlayerDiagSEH(pl, out.diag);
    }

    const std::uintptr_t cam = FindActiveCameraSEH(exeBase, exeEnd);
    if (IsAlignedPtr(cam)) {
        ReadCameraBlockSEH(exeBase, exeEnd, cam, out);
        ReadCameraDiagSEH(exeBase, exeEnd, cam, out.diag);
    }

    ReadMainClockDiagSEH(exeBase, exeEnd, out.diag);

    const std::uintptr_t em = FindPrimaryMonsterSEH(
        exeBase, exeEnd, out.hasPlayer ? out.plPos : nullptr);
    if (IsAlignedPtr(em)) {
        ReadMonsterBlockSEH(exeBase, exeEnd, em, out);
    }

    ReadQuestTimerBlockSEH(exeBase, exeEnd, out);

    return out.hasPlayer != 0U || out.hasMonster != 0U || out.hasFatalis != 0U || out.hasQuestTimer != 0U;
}

void ResetTelemetryThreadCache() noexcept {
    g_cachedStamPl   = 0U;
    g_cachedStamComp = 0U;
    g_cachedStamVft  = 0U;
}

} // namespace tas
