#include "tas_engine_internal.h"

namespace tas::engine_detail {

bool ResetHumanControllerWallProbeSEH(std::uintptr_t uPlayer) noexcept {
    if (!IsUserPtr(uPlayer)) return false;
    __try {
        const std::uintptr_t padCtrl = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlPadCtrl);
        if (!IsUserPtr(padCtrl)) return false;
        const std::uintptr_t hmCtrl = padCtrl + addr::kOffHmCtrlSub;

        // Mandatory self-pointer guard (#124): never touch +0x2DB0/+0x2DD8 (buffer ptrs)
        // or +0x2DC0/+0x2DE8 (cAverageBuffer vtables 0x142F14D30).
        const std::uintptr_t ptrL = *reinterpret_cast<const std::uintptr_t*>(hmCtrl + addr::kOffHmCtrlAvgLPtr);
        const std::uintptr_t ptrR = *reinterpret_cast<const std::uintptr_t*>(hmCtrl + addr::kOffHmCtrlAvgRPtr);
        if (ptrL != (hmCtrl + addr::kOffHmCtrlWallRingL) ||
            ptrR != (hmCtrl + addr::kOffHmCtrlWallRingR)) {
            return false;
        }

        auto* ringL = reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlWallRingL);
        auto* ringR = reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlWallRingR);
        for (std::uint32_t i = 0U; i < addr::kHmCtrlWallRingCount; ++i) {
            ringL[i] = 1.0f;
            ringR[i] = 1.0f;
        }
        *reinterpret_cast<volatile std::uint32_t*>(hmCtrl + addr::kOffHmCtrlWallRingLIdx) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(hmCtrl + addr::kOffHmCtrlWallRingRIdx) = 0U;

        // Exact ctor 0x141292510 (0x141292C01..0x141292C8B) cAverageBuffer scalar values
        *reinterpret_cast<volatile std::uint32_t*>(hmCtrl + addr::kOffHmCtrlAvgLCount)  = 1U;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlAvgLWindow)         = 6.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlAvgLCur)            = 1.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlAvgLTarget)         = 1.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlAvgLWeight)         = 2.0f;

        *reinterpret_cast<volatile std::uint32_t*>(hmCtrl + addr::kOffHmCtrlAvgRCount)  = 1U;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlAvgRWindow)         = 6.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlAvgRCur)            = 1.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlAvgRTarget)         = 1.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlAvgRWeight)         = 2.0f;

        *reinterpret_cast<volatile std::uint32_t*>(hmCtrl + addr::kOffHmCtrlWallProbeCounter)    = 0U;
        *reinterpret_cast<volatile std::uint16_t*>(hmCtrl + addr::kOffHmCtrlWallProbeSideToggle) = 0U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetCameraAutoFramingSpringSEH(std::uintptr_t camUnit) noexcept {
    if (!IsUserPtr(camUnit)) return false;
    __try {
        // Exact ctor 0x141F9CC00..0x141F9CF75 spring damper state (#124); DO NOT touch +0x16E0 vtable/ptr!
        *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamSpringSnapFlag) = 1U;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSpringStiffness)       = 5.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSpringDamping)         = 3.0f;
        auto* pCur  = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSpringCur);
        auto* pTgt  = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSpringTarget);
        auto* pPrev = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSpringPrevTarget);
        auto* pAcc  = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSpringAccum);
        for (int i = 0; i < 4; ++i) {
            pCur[i]  = 0.0f;
            pTgt[i]  = 0.0f;
            pPrev[i] = 0.0f;
            pAcc[i]  = 0.0f;
        }
        *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamSpringSkipFlag) = 0U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetCameraDtRingSEH(std::uintptr_t camUnit, float dtSec) noexcept {
    if (!IsUserPtr(camUnit)) return false;
    __try {
        // 50-frame dt ring buffer (#176 Bug B; ctor 0x141F9CF7D = 1/60s, scaled to active fixed FPS)
        auto* dtRing = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamDtRing);
        for (std::uint32_t i = 0U; i < addr::kCamDtRingCount; ++i) {
            dtRing[i] = dtSec;
        }
        *reinterpret_cast<volatile std::uint32_t*>(camUnit + addr::kOffCamDtRingIdx)   = 0U;
        *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamDtSpikeFlag)  = 0U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetCameraShoulderOffsetSEH(std::uintptr_t camUnit) noexcept {
    if (!IsUserPtr(camUnit)) return false;
    __try {
        // Exact ctor 0x141F9C5F0..0x141F9C62D horizontal shoulder-lead IIR state (#180/#183)
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamShoulderOffset) = 0.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamShoulderTimer)  = 0.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamShoulderWeight) = 0.5f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetCameraLerpAndOffsetsSEH(std::uintptr_t camUnit) noexcept {
    if (!IsUserPtr(camUnit)) return false;
    __try {
        // Binary-verified uMhCamera::ctor (0x141F9B850) / 0x141FA5C80 / 0x141FA2D44 (#228/#229):
        // Zero startSmooth (+0x440..+0x44C) & startEye (+0x480..+0x48C) so unconditional IEEE-754 lerp
        // `fl(fl(rayResult - A) * 1.0f + A)` is bit-exact across restarts, finish both cEaseValue lerps
        // cleanly (NEVER touch +0x450/+0x490 vtables or +0x458/+0x498 easing fn ptrs!), clear reset
        // countdown (+0x17B0), and zero world/proximity offsets (+0x540..+0x54C, +0x560..+0x56C,
        // +0x7B0..+0x7C0; NEVER touch +0x7A0 cViewParam::vft!).
        auto* pStartSmooth = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamStartSmooth);
        pStartSmooth[0] = 0.0f;
        pStartSmooth[1] = 0.0f;
        pStartSmooth[2] = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(camUnit + addr::kOffCamStartSmoothPad) = 0U;

        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSmoothLerpCur)            = 1.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSmoothLerpStart)          = 0.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSmoothLerpTarget)         = 1.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSmoothLerpElapsed)        = 0.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSmoothLerpDur)            = 0.0f;
        *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamSmoothLerpDoneEdge) = 0U;

        auto* pStartEye = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamStartEye);
        pStartEye[0] = 0.0f;
        pStartEye[1] = 0.0f;
        pStartEye[2] = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(camUnit + addr::kOffCamStartEyePad) = 0U;

        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamEyeLerpCur)            = 1.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamEyeLerpStart)          = 0.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamEyeLerpTarget)         = 1.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamEyeLerpElapsed)        = 0.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamEyeLerpDur)            = 0.0f;
        *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamEyeLerpDoneEdge) = 0U;

        *reinterpret_cast<volatile std::int32_t*>(camUnit + addr::kOffCamResetLerpCountdown) = 0;

        auto* pWorldA = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamWorldOffA);
        pWorldA[0] = 0.0f;
        pWorldA[1] = 0.0f;
        pWorldA[2] = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(camUnit + addr::kOffCamWorldOffAPad) = 0U;

        auto* pWorldB = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamWorldOffB);
        pWorldB[0] = 0.0f;
        pWorldB[1] = 0.0f;
        pWorldB[2] = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(camUnit + addr::kOffCamWorldOffBPad) = 0U;

        auto* pProx = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamProxOff);
        pProx[0] = 0.0f;
        pProx[1] = 0.0f;
        pProx[2] = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(camUnit + addr::kOffCamProxOffPad) = 0U;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamProxOffDist)        = 0.0f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetHumanControllerProxOffsetSEH(std::uintptr_t uPlayer) noexcept {
    if (!IsUserPtr(uPlayer)) return false;
    __try {
        const std::uintptr_t padCtrl = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlPadCtrl);
        if (!IsUserPtr(padCtrl)) return false;
        const std::uintptr_t hmCtrl = padCtrl + addr::kOffHmCtrlSub;

        // Same self-pointer guard as ResetHumanControllerWallProbeSEH (#124): proves genuine
        // cHumanController layout before zeroing proximity cache +0x2630..+0x2640 & state +0x2650
        // (NEVER touch +0x2620 cViewParam::vft!).
        const std::uintptr_t ptrL = *reinterpret_cast<const std::uintptr_t*>(hmCtrl + addr::kOffHmCtrlAvgLPtr);
        const std::uintptr_t ptrR = *reinterpret_cast<const std::uintptr_t*>(hmCtrl + addr::kOffHmCtrlAvgRPtr);
        if (ptrL != (hmCtrl + addr::kOffHmCtrlWallRingL) ||
            ptrR != (hmCtrl + addr::kOffHmCtrlWallRingR)) {
            return false;
        }

        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlProxOffX)         = 0.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlProxOffY)         = 0.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlProxOffZ)         = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(hmCtrl + addr::kOffHmCtrlProxOffPad) = 0U;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlProxOffDist)      = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(hmCtrl + addr::kOffHmCtrlProxState) = 0U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetPlayerEmoteIdSEH(std::uintptr_t uPlayer) noexcept {
    if (!IsUserPtr(uPlayer)) return false;
    __try {
        // Exact uPlayer::ctor 0x142032284 (`mov dword ptr [rbx + 0x13cc0], 0xffffffff`, #176 Bug B)
        *reinterpret_cast<volatile std::uint32_t*>(uPlayer + addr::kOffPlEmoteId) = 0xFFFFFFFFU;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadNativeLoadingDispStateSEH(std::uintptr_t exeBase,
                                   std::uintptr_t exeEnd,
                                   std::uint32_t& outDispState) noexcept {
    outDispState = 0U;
    if (!exeBase || exeEnd < exeBase + addr::kRvaSMhGuiPtr + 8U) return false;
    __try {
        // Synchronous main-thread uGUINowLoading state (`0x141ADEC0D..0x141ADEC27`, `0x14107DA06`, #176 Bug A;
        // `uGUIBase` dispState machine: `0x141FB79C4`=1 fade-in, `0x141FB6F37`=2 solid load,
        // `0x141FB55FB`=3 fade-out, `0x141FB89CB`=0 idle).
        const std::uintptr_t gui = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhGuiPtr);
        if (!IsUserPtr(gui)) return false;
        const std::uint32_t guiCnt = *reinterpret_cast<const std::uint32_t*>(gui + addr::kOffMhGuiListCount);
        if (guiCnt <= 4U) return false;
        const std::uintptr_t guiArr = *reinterpret_cast<const std::uintptr_t*>(gui + addr::kOffMhGuiListArray);
        if (!IsUserPtr(guiArr)) return false;
        const std::uintptr_t loadGui = *reinterpret_cast<const std::uintptr_t*>(guiArr + addr::kOffMhGuiLoadingSlotOff);
        if (!IsUserPtr(loadGui)) return false;
        outDispState = *reinterpret_cast<const std::uint32_t*>(loadGui + addr::kOffGuiDispState);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outDispState = 0U;
        return false;
    }
}

bool ReadNativeLoadingStateSEH(std::uintptr_t exeBase,
                               std::uintptr_t exeEnd,
                               bool&          outLoading) noexcept {
    std::uint32_t dispState = 0U;
    if (!ReadNativeLoadingDispStateSEH(exeBase, exeEnd, dispState)) {
        outLoading = false;
        return false;
    }
    outLoading = (dispState != 0U);
    return true;
}

void ClearNodeHitHistorySEH(std::uintptr_t cpObjCol, std::uintptr_t cNode) noexcept {
    __try {
        for (std::uint32_t k = 0U; k < addr::kObjColHitHistoryCount; ++k) {
            const std::uintptr_t slot = cpObjCol + addr::kOffObjColHitHistory +
                                        static_cast<std::size_t>(k) * addr::kObjColHitHistoryStride;
            if (*reinterpret_cast<const std::uintptr_t*>(slot) == cNode) {
                *reinterpret_cast<volatile std::uint64_t*>(slot + 0x00U) = 0ULL;
                *reinterpret_cast<volatile std::uint64_t*>(slot + 0x08U) = 0ULL;
                *reinterpret_cast<volatile std::uint32_t*>(slot + 0x10U) = 0U;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool PurgeSingleLazyCollNodeSEH(std::uintptr_t cpObjCol, std::uintptr_t cNode) noexcept {
    if (!IsUserPtr(cNode)) return false;
    __try {
        if (*reinterpret_cast<const std::uintptr_t*>(cNode + addr::kOffCNodeParentColl) != cpObjCol) {
            return false;
        }
        const std::uintptr_t collIdx = *reinterpret_cast<const std::uintptr_t*>(cNode + addr::kOffCNodeCollIndex);
        if (!IsUserPtr(collIdx)) return false;
        const std::int32_t linkId = *reinterpret_cast<const std::int32_t*>(collIdx + addr::kOffCollIndexLinkId);
        const std::uint8_t isActive = *reinterpret_cast<const std::uint8_t*>(cNode + addr::kOffCNodeIsActive);
        // Exact inverse of `cpObjCollision::setCollResource` (0x1412DEB9A: mLinkId == -1 created at init):
        // purge inactive cached lazy attack nodes (`mLinkId != -1 && isActive == 0`) via native GC (#268/#269).
        if (linkId == -1 || isActive != 0U) return false;

        ClearNodeHitHistorySEH(cpObjCol, cNode);
        if (*reinterpret_cast<const std::uint8_t*>(cNode + addr::kOffCNodeDestroyReq) == 0U) {
            *reinterpret_cast<volatile std::uint8_t*>(cNode + addr::kOffCNodeDestroyReq) = 1U;
            return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::uint32_t PurgeUnitLazyCollNodesSEH(std::uintptr_t unit) noexcept {
    if (!IsUserPtr(unit)) return 0U;
    std::uint32_t purged = 0U;
    __try {
        if ((*reinterpret_cast<const std::uint32_t*>(unit + addr::kOffUnitAliveFlags) & 0x0EU) == 0U) {
            return 0U;
        }
        const std::uintptr_t cpObjCol = *reinterpret_cast<const std::uintptr_t*>(unit + addr::kOffModelPrimaryColl);
        if (!IsUserPtr(cpObjCol)) return 0U;
        if (*reinterpret_cast<const std::uintptr_t*>(cpObjCol + addr::kOffObjColOwnerUnit) != unit) {
            return 0U;
        }
        const std::uint32_t cnt = *reinterpret_cast<const std::uint32_t*>(cpObjCol + addr::kOffObjCollNodeCount);
        const std::uintptr_t arr = *reinterpret_cast<const std::uintptr_t*>(cpObjCol + addr::kOffObjCollNodeArray);
        if (cnt == 0U || cnt > 256U || !IsUserPtr(arr)) return 0U;

        for (std::uint32_t i = 0U; i < cnt; ++i) {
            const std::uintptr_t cNode = *reinterpret_cast<const std::uintptr_t*>(
                arr + static_cast<std::size_t>(i) * 8U);
            if (PurgeSingleLazyCollNodeSEH(cpObjCol, cNode)) {
                ++purged;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return purged;
}

std::uint32_t PurgeLazyWeaponAndPlayerCollNodesSEH(std::uintptr_t uPlayer) noexcept {
    if (!IsUserPtr(uPlayer)) return 0U;
    std::uintptr_t units[4]{ uPlayer, 0U, 0U, 0U };
    __try {
        const std::uintptr_t wpMain = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlWeapon);
        if (IsUserPtr(wpMain)) {
            units[1] = wpMain;
            const std::uintptr_t wpSub = *reinterpret_cast<const std::uintptr_t*>(wpMain + addr::kOffWpSubModel);
            if (IsUserPtr(wpSub)) units[2] = wpSub;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    __try {
        const std::uintptr_t wpAux = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlWeaponAux);
        if (IsUserPtr(wpAux)) units[3] = wpAux;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }

    std::uint32_t totalPurged = 0U;
    for (std::size_t i = 0U; i < 4U; ++i) {
        const std::uintptr_t u = units[i];
        if (!IsUserPtr(u)) continue;
        bool dup = false;
        for (std::size_t prev = 0U; prev < i; ++prev) {
            if (units[prev] == u) {
                dup = true;
                break;
            }
        }
        if (dup) continue;
        totalPurged += PurgeUnitLazyCollNodesSEH(u);
    }
    return totalPurged;
}

bool ResetPlayerLookAtSEH(std::uintptr_t uPlayer, std::uint32_t* outJointsReset) noexcept {
    if (outJointsReset) *outJointsReset = 0U;
    if (!IsUserPtr(uPlayer)) return false;
    __try {
        const std::uintptr_t lookAt = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlLookAt);
        if (!IsUserPtr(lookAt)) return false;
        // Self-pointer guard verified @ 0x1412C055E (`cpLookAt+0x140 == uPlayer`) and joint count <= 10.
        if (*reinterpret_cast<const std::uintptr_t*>(lookAt + addr::kOffLookAtOwner) != uPlayer) {
            return false;
        }
        const std::uint32_t jntCnt = *reinterpret_cast<const std::uint32_t*>(lookAt + addr::kOffLookAtJointCount);
        if (jntCnt > addr::kLookAtJointMax) return false;

        // Exact cpLookAt::ctor (0x1412BB3F0) runtime defaults; NEVER touch +0x00 vft, +0x5C..+0x158 resources,
        // +0x1A50..+0x1AA0 joint map/count, or +0x1AE0 initialized byte!
        auto* pTarget = reinterpret_cast<volatile float*>(lookAt + addr::kOffLookAtTargetPos);
        pTarget[0] = 0.0f;
        pTarget[1] = 0.0f;
        pTarget[2] = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(lookAt + addr::kOffLookAtTargetPos + 0x0CU) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(lookAt + addr::kOffLookAtFlagsA)  = 0x800U;
        *reinterpret_cast<volatile std::uint32_t*>(lookAt + addr::kOffLookAtFlagsB)  = 0x800U;
        *reinterpret_cast<volatile std::uint32_t*>(lookAt + addr::kOffLookAtFlagsC)  = 0x822U;
        *reinterpret_cast<volatile std::uint32_t*>(lookAt + addr::kOffLookAtMinAngA) = 0x3AE4C389U; // 0.0017453292f
        *reinterpret_cast<volatile std::uint32_t*>(lookAt + addr::kOffLookAtMinAngB) = 0x3AE4C389U;
        *reinterpret_cast<volatile std::uint32_t*>(lookAt + addr::kOffLookAtStateA)  = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(lookAt + addr::kOffLookAtStateB)  = 0U;
        *reinterpret_cast<volatile float*>(lookAt + addr::kOffLookAtWeightA)         = 1.0f;
        *reinterpret_cast<volatile float*>(lookAt + addr::kOffLookAtWeightB)         = 1.0f;
        *reinterpret_cast<volatile float*>(lookAt + addr::kOffLookAtWeightC)         = 1.0f;
        *reinterpret_cast<volatile float*>(lookAt + addr::kOffLookAtBlend)           = 0.0f;

        std::uint32_t resetCnt = 0U;
        for (std::uint32_t i = 0U; i < jntCnt; ++i) {
            const std::uintptr_t j = lookAt + addr::kOffLookAtJointArray +
                                     static_cast<std::size_t>(i) * addr::kLookAtJointStride;
            if (*reinterpret_cast<const std::uintptr_t*>(j + addr::kOffCnsJointSelfPtr) != j ||
                *reinterpret_cast<const std::uintptr_t*>(j + addr::kOffCnsJointOwnerPtr) != uPlayer) {
                continue;
            }
            // Exact uCnsLookAtJoint::ctor (0x141C16E50): snap exponential IIR curQuat/targetQuat/prevQuat -> identity!
            // NEVER touch +0x00/+0x138 vfts, +0x140 self, +0x158 cJoint*, +0x170 owner, +0x180/+0x181/+0x188/+0x18C!
            *reinterpret_cast<volatile std::uint32_t*>(j + addr::kOffCnsJointSpeed) = 0x3CA3D70AU; // 0.02f
            *reinterpret_cast<volatile float*>(j + addr::kOffCnsJointWeight)        = 1.0f;
            auto* pEuler = reinterpret_cast<volatile float*>(j + addr::kOffCnsJointEuler);
            pEuler[0] = 0.0f; pEuler[1] = 0.0f; pEuler[2] = 0.0f; pEuler[3] = 0.0f;
            auto* pTgtQ = reinterpret_cast<volatile float*>(j + addr::kOffCnsJointTargetQuat);
            pTgtQ[0] = 0.0f; pTgtQ[1] = 0.0f; pTgtQ[2] = 0.0f; pTgtQ[3] = 1.0f;
            auto* pCurQ = reinterpret_cast<volatile float*>(j + addr::kOffCnsJointCurQuat);
            pCurQ[0] = 0.0f; pCurQ[1] = 0.0f; pCurQ[2] = 0.0f; pCurQ[3] = 1.0f;
            auto* pPrvQ = reinterpret_cast<volatile float*>(j + addr::kOffCnsJointPrevQuat);
            pPrvQ[0] = 0.0f; pPrvQ[1] = 0.0f; pPrvQ[2] = 0.0f; pPrvQ[3] = 1.0f;
            ++resetCnt;
        }
        if (outJointsReset) *outJointsReset = resetCnt;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetPlayerLookAtCtrlSEH(std::uintptr_t uPlayer) noexcept {
    if (!IsUserPtr(uPlayer)) return false;
    __try {
        const std::uintptr_t lookAt   = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlLookAt);
        const std::uintptr_t plLookAt = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlLookAtCtrl);
        if (!IsUserPtr(lookAt) || !IsUserPtr(plLookAt)) return false;
        // Double pointer guard verified @ 0x1412F4EF5 (`+0x30 == uPlayer`) & 0x1412F54BD (`+0x88 == cpLookAt`).
        if (*reinterpret_cast<const std::uintptr_t*>(plLookAt + addr::kOffPlLookAtCtrlOwner) != uPlayer ||
            *reinterpret_cast<const std::uintptr_t*>(plLookAt + addr::kOffPlLookAtCtrlLookAtPtr) != lookAt) {
            return false;
        }
        // Exact cpPlLookAtController::ctor (0x1412F4B20) runtime scalars; NEVER touch +0x00 vft, +0x30 owner,
        // +0x60/+0x68 cEaseValue vft/fn, +0x88 cpLookAt*, +0x90 refcounted target, +0xA8, +0xF0..+0x168, +0x178/+0x190 vfts!
        auto* pEase = reinterpret_cast<volatile float*>(plLookAt + addr::kOffPlLookAtCtrlEaseCur);
        pEase[0] = 0.0f; pEase[1] = 0.0f; pEase[2] = 0.0f; pEase[3] = 0.0f; pEase[4] = 0.0f;
        *reinterpret_cast<volatile std::uint8_t*>(plLookAt + addr::kOffPlLookAtCtrlEaseDone) = 0U;

        auto* pVecC0 = reinterpret_cast<volatile float*>(plLookAt + addr::kOffPlLookAtCtrlVecC0);
        pVecC0[0] = 0.0f; pVecC0[1] = 0.0f; pVecC0[2] = 0.0f; pVecC0[3] = 0.0f;

        auto* pDist = reinterpret_cast<volatile std::uint32_t*>(plLookAt + addr::kOffPlLookAtCtrlDistD0);
        pDist[0] = 0x7F7FFFFFU; // FLT_MAX
        pDist[1] = 0x7F7FFFFFU;
        pDist[2] = 0x7F7FFFFFU;
        *reinterpret_cast<volatile std::uint32_t*>(plLookAt + addr::kOffPlLookAtCtrlPadDC)   = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(plLookAt + addr::kOffPlLookAtCtrlStateE0) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(plLookAt + addr::kOffPlLookAtCtrlFlag170) = 0U;

        auto* pRampA = reinterpret_cast<volatile float*>(plLookAt + addr::kOffPlLookAtCtrlRampA);
        pRampA[0] = 0.0f; pRampA[1] = 0.0f; pRampA[2] = 1.0f;
        auto* pRampB = reinterpret_cast<volatile float*>(plLookAt + addr::kOffPlLookAtCtrlRampB);
        pRampB[0] = 0.0f; pRampB[1] = 0.0f; pRampB[2] = 1.0f;

        *reinterpret_cast<volatile float*>(plLookAt + addr::kOffPlLookAtCtrlWeight1B0)        = 1.0f;
        *reinterpret_cast<volatile std::uint32_t*>(plLookAt + addr::kOffPlLookAtCtrlFlag1B4)  = 0U;
        *reinterpret_cast<volatile float*>(plLookAt + addr::kOffPlLookAtCtrlOverrideTimer)    = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(plLookAt + addr::kOffPlLookAtCtrlFlag1BC)  = 0U;
        auto* pOvrPos = reinterpret_cast<volatile float*>(plLookAt + addr::kOffPlLookAtCtrlOverridePos);
        pOvrPos[0] = 0.0f; pOvrPos[1] = 0.0f; pOvrPos[2] = 0.0f; pOvrPos[3] = 0.0f;
        *reinterpret_cast<volatile float*>(plLookAt + addr::kOffPlLookAtCtrlBlend1D0)         = 0.0f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetPlayerUpperBodyAdjustSEH(std::uintptr_t uPlayer, std::uint32_t* outJointsReset) noexcept {
    if (outJointsReset) *outJointsReset = 0U;
    if (!IsUserPtr(uPlayer)) return false;
    __try {
        const std::uintptr_t uba = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlUpperBodyAdjust);
        if (!IsUserPtr(uba)) return false;
        if (*reinterpret_cast<const std::uintptr_t*>(uba + addr::kOffUbaOwner) != uPlayer) {
            return false;
        }
        const std::uint32_t jntCnt = *reinterpret_cast<const std::uint32_t*>(uba + addr::kOffUbaJointCount);
        if (jntCnt > addr::kUbaJointMax) return false;

        std::uint32_t resetCnt = 0U;
        for (std::uint32_t i = 0U; i < jntCnt; ++i) {
            const std::uintptr_t j = uba + addr::kOffUbaJointArray +
                                     static_cast<std::size_t>(i) * addr::kUbaJointStride;
            if (*reinterpret_cast<const std::uintptr_t*>(j + addr::kOffCnsJointSelfPtr) != j ||
                *reinterpret_cast<const std::uintptr_t*>(j + addr::kOffCnsJointOwnerPtr) != uPlayer) {
                continue;
            }
            // Exact uCnsUBAdJoint::ctor (0x141C26140): snap slerped curQuat/targetQuat -> identity!
            *reinterpret_cast<volatile std::uint32_t*>(j + addr::kOffCnsJointSpeed) = 0x3CA3D70AU; // 0.02f
            *reinterpret_cast<volatile float*>(j + addr::kOffCnsJointWeight)        = 1.0f;
            auto* pEuler = reinterpret_cast<volatile float*>(j + addr::kOffCnsJointEuler);
            pEuler[0] = 0.0f; pEuler[1] = 0.0f; pEuler[2] = 0.0f; pEuler[3] = 0.0f;
            auto* pTgtQ = reinterpret_cast<volatile float*>(j + addr::kOffCnsJointTargetQuat);
            pTgtQ[0] = 0.0f; pTgtQ[1] = 0.0f; pTgtQ[2] = 0.0f; pTgtQ[3] = 1.0f;
            auto* pCurQ = reinterpret_cast<volatile float*>(j + addr::kOffCnsJointCurQuat);
            pCurQ[0] = 0.0f; pCurQ[1] = 0.0f; pCurQ[2] = 0.0f; pCurQ[3] = 1.0f;
            ++resetCnt;
        }
        if (outJointsReset) *outJointsReset = resetCnt;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetPlayerPendulumSEH(std::uintptr_t uPlayer) noexcept {
    if (!IsUserPtr(uPlayer)) return false;
    __try {
        const std::uintptr_t pend = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlPendulum);
        if (!IsUserPtr(pend)) return false;
        // Owner guard verified @ 0x1422275FB (`cpComponent+0x30 == uPlayer`).
        if (*reinterpret_cast<const std::uintptr_t*>(pend + addr::kOffPendOwner) != uPlayer) {
            return false;
        }
        // Exact cpPendulum::ctor (0x1412E88D0) runtime defaults; NEVER touch +0x00 vft,
        // +0x88/+0x90 or +0xB0/+0xB8 cEaseValue vft/fn!
        auto* pAnchor = reinterpret_cast<volatile float*>(pend + addr::kOffPendAnchorPos);
        pAnchor[0] = 0.0f; pAnchor[1] = 0.0f; pAnchor[2] = 0.0f; pAnchor[3] = 0.0f;
        auto* pBob = reinterpret_cast<volatile float*>(pend + addr::kOffPendBobPos);
        pBob[0] = 0.0f; pBob[1] = 0.0f; pBob[2] = 0.0f; pBob[3] = 0.0f;
        *reinterpret_cast<volatile float*>(pend + addr::kOffPendScalar80) = 0.0f;

        auto* pEase1 = reinterpret_cast<volatile float*>(pend + addr::kOffPendEase1Cur);
        pEase1[0] = 0.0f; pEase1[1] = 0.0f; pEase1[2] = 0.0f; pEase1[3] = 0.0f; pEase1[4] = 0.0f;
        *reinterpret_cast<volatile std::uint8_t*>(pend + addr::kOffPendEase1Done) = 0U;

        auto* pEase2 = reinterpret_cast<volatile float*>(pend + addr::kOffPendEase2Cur);
        pEase2[0] = 45.0f; pEase2[1] = 45.0f; pEase2[2] = 45.0f;
        auto* pEase2Elap = reinterpret_cast<volatile float*>(pend + addr::kOffPendEase2Elap);
        pEase2Elap[0] = 0.0f; pEase2Elap[1] = 0.0f;
        *reinterpret_cast<volatile std::uint8_t*>(pend + addr::kOffPendEase2Done) = 0U;

        auto* pFlags = reinterpret_cast<volatile std::uint8_t*>(pend + addr::kOffPendFlagsD8);
        pFlags[0] = 1U; pFlags[1] = 0U; pFlags[2] = 0U; pFlags[3] = 0U; pFlags[4] = 0U; pFlags[5] = 0U;
        *reinterpret_cast<volatile float*>(pend + addr::kOffPendAngleE0)  = 45.0f;
        *reinterpret_cast<volatile float*>(pend + addr::kOffPendScalarE4) = 0.0f;
        *reinterpret_cast<volatile float*>(pend + addr::kOffPendScaleE8)  = 1.0f;
        *reinterpret_cast<volatile float*>(pend + addr::kOffPendScaleEC)  = 1.0f;
        *reinterpret_cast<volatile float*>(pend + addr::kOffPendLengthF0) = 200.0f;

        // Exact uHuman::ctor (0x141F4E236..0x141F4E29E) embedded pendulum eases & flags;
        // NEVER touch +0xE550/+0xE558 or +0xE578/+0xE580 cEaseValue vft/fn!
        auto* pPlEaseA = reinterpret_cast<volatile float*>(uPlayer + addr::kOffPlPendEaseACur);
        pPlEaseA[0] = 0.0f; pPlEaseA[1] = 0.0f; pPlEaseA[2] = 0.0f; pPlEaseA[3] = 0.0f; pPlEaseA[4] = 0.0f;
        *reinterpret_cast<volatile std::uint8_t*>(uPlayer + addr::kOffPlPendEaseADoneEdge) = 0U;
        auto* pPlEaseB = reinterpret_cast<volatile float*>(uPlayer + addr::kOffPlPendEaseBCur);
        pPlEaseB[0] = 0.0f; pPlEaseB[1] = 0.0f; pPlEaseB[2] = 0.0f; pPlEaseB[3] = 0.0f; pPlEaseB[4] = 0.0f;
        *reinterpret_cast<volatile std::uint8_t*>(uPlayer + addr::kOffPlPendEaseBDoneEdge) = 0U;
        *reinterpret_cast<volatile std::uint8_t*>(uPlayer + addr::kOffPlPendFlagA)         = 0U;
        *reinterpret_cast<volatile std::uint8_t*>(uPlayer + addr::kOffPlPendFlagB)         = 0U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool IsPersistentBlendWalkVft(std::uintptr_t exeBase, std::uintptr_t vft) noexcept {
    if (!exeBase || !vft) return false;
    for (std::uint32_t rva : addr::kPersistentBlendWalkVftRvas) {
        if (vft == (exeBase + static_cast<std::uintptr_t>(rva))) {
            return true;
        }
    }
    return false;
}

bool ResetPlayerPersistentBlendWalkActionsSEH(std::uintptr_t exeBase,
                                              std::uintptr_t uPlayer,
                                              std::uint32_t* outResetCount) noexcept {
    if (outResetCount) *outResetCount = 0U;
    if (!exeBase || !IsUserPtr(uPlayer)) return false;
    __try {
        const std::uintptr_t expectedEaseVft = exeBase + static_cast<std::uintptr_t>(addr::kRvaCEaseValueVft);
        std::uint32_t resetCnt = 0U;
        for (std::uint32_t ctrlIdx = 0U; ctrlIdx < addr::kActionCtrlCount; ++ctrlIdx) {
            const std::uintptr_t ctrl = uPlayer + addr::kOffActionCtrlBase +
                                        static_cast<std::size_t>(ctrlIdx) * addr::kActionCtrlStride;
            const std::int32_t curSet = *reinterpret_cast<const std::int32_t*>(ctrl + addr::kOffActCtrlCurSet);
            const std::int32_t curId  = *reinterpret_cast<const std::int32_t*>(ctrl + addr::kOffActCtrlCurId);

            for (std::uint32_t setIdx = 0U; setIdx < addr::kActCtrlSetCount; ++setIdx) {
                const std::size_t setOff = static_cast<std::size_t>(setIdx) * addr::kActCtrlSetEntryStride;
                const std::uintptr_t arrPtr = *reinterpret_cast<const std::uintptr_t*>(
                    ctrl + addr::kOffActCtrlTableBase + setOff);
                const std::uint32_t cnt = *reinterpret_cast<const std::uint32_t*>(
                    ctrl + addr::kOffActCtrlTableCount + setOff);
                if (!IsUserPtr(arrPtr) || cnt == 0U || cnt > addr::kActCtrlMaxActionsPerSet) {
                    continue;
                }

                for (std::uint32_t id = 0U; id < cnt; ++id) {
                    // Never mutate the currently active action on Frame-0.
                    if (static_cast<std::int32_t>(setIdx) == curSet &&
                        static_cast<std::int32_t>(id) == curId) {
                        continue;
                    }
                    const std::uintptr_t act = *reinterpret_cast<const std::uintptr_t*>(
                        arrPtr + static_cast<std::size_t>(id) * sizeof(std::uintptr_t));
                    if (!IsUserPtr(act)) continue;

                    // Double-guard: verified 15.23 vtable AND embedded `cEaseValue::vft` at +0x68.
                    const std::uintptr_t vft = *reinterpret_cast<const std::uintptr_t*>(act);
                    if (!IsPersistentBlendWalkVft(exeBase, vft)) continue;
                    const std::uintptr_t easeVft = *reinterpret_cast<const std::uintptr_t*>(
                        act + addr::kOffBlendWalkEaseVft);
                    if (easeVft != expectedEaseVft) continue;

                    // Exact ctor-zeroed blend state (`cActBlendWalk4::ctor 0x14177F310` &
                    // `cActWpOnSlingerAimWalk::ctor 0x14177FAE0`); NEVER touch +0x00 vft,
                    // +0x08..+0x5B config/motion IDs, +0x68 cEaseValue vft, or +0x70 curve fn!
                    *reinterpret_cast<volatile std::uint8_t*>(act + addr::kOffBlendWalkStarted)     = 0U;
                    *reinterpret_cast<volatile float*>(act + addr::kOffBlendWalkPrevWeight)         = 0.0f;
                    *reinterpret_cast<volatile float*>(act + addr::kOffBlendWalkStartWeight)        = 0.0f;
                    auto* pEase = reinterpret_cast<volatile float*>(act + addr::kOffBlendWalkEaseCur);
                    pEase[0] = 0.0f;
                    pEase[1] = 0.0f;
                    pEase[2] = 0.0f;
                    pEase[3] = 0.0f;
                    pEase[4] = 0.0f;
                    *reinterpret_cast<volatile std::uint8_t*>(act + addr::kOffBlendWalkEaseDone)    = 0U;
                    *reinterpret_cast<volatile std::int32_t*>(act + addr::kOffBlendWalkPrevSector)  = 0;
                    ++resetCnt;
                }
            }
        }
        if (outResetCount) *outResetCount = resetCnt;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Reset stale `nAnimation::Motion` slot state on `uPlayer->mpAnimationLayer` (`uPlayer + 0x468`):
// `uPlayer` & `cpAnimationLayer` are allocated once (`uCharacterModel::setup @ 0x141BFD760`) and
// reused across quests/QuickRestarts. When a slot deactivates (`doAnimation(..., 0xFFFF)` @
// `0x142369460`/`0x142369710`), Capcom never zeroes `overFrame (+0x24)` or resets `prevStep (+0x28)`.
// Later `FUN_142588630` -> `FUN_14236A0D0` copies Active -> Old with bit 17 (`0x20000`) set and adds
// stale `oldSlot.overFrame` (e.g. `2 * dt_anim = 1.3333f` @ 90fps) to `mFrame` while leaving
// `startFrame (+0x20)` unshifted — causing an intermittent 2-state root-motion jump on the first
// SyncBlend transition (e.g. F43 `1:4 cActRun -> 1:13 cActWalk`).
// Triple vtable guard (`cpAnimationLayer::vft`, `MotionLayer::vft`, `nAnimation::Motion::vft`).
// - On ALL 48 slots (6 layers x 4 Active + 4 Old): zero pre-F0 `overFrame (+0x24)` (ctor 0.0f).
// - On INACTIVE slots (`motId == -1`) ONLY: also restore `prevStep = 1.0f`, `rotDelta = (0,0,0,1)`,
//   `posDelta = (0,0,0,0)`, `mEvalFrame = 0.0f`, `mNextFrame = 0.0f` matching `Motion::ctor @ 0x1423B7F40`.
bool ResetPlayerInactiveAnimSlotsSEH(std::uintptr_t exeBase,
                                     std::uintptr_t uPlayer,
                                     std::uint32_t* outInactiveResetCount,
                                     std::uint32_t* outInactiveNzOverCount,
                                     std::uint32_t* outActiveNzOverCount,
                                     float* outMaxOverFrame) noexcept {
    if (outInactiveResetCount)  *outInactiveResetCount  = 0U;
    if (outInactiveNzOverCount) *outInactiveNzOverCount = 0U;
    if (outActiveNzOverCount)   *outActiveNzOverCount   = 0U;
    if (outMaxOverFrame)        *outMaxOverFrame        = 0.0f;
    if (!exeBase || !IsUserPtr(uPlayer)) return false;
    __try {
        const std::uintptr_t animLayer = *reinterpret_cast<const std::uintptr_t*>(
            uPlayer + addr::kOffPlAnimLayer);
        if (!IsUserPtr(animLayer)) return false;
        const std::uintptr_t expLayerVft = exeBase + static_cast<std::uintptr_t>(addr::kRvaCpAnimationLayerVft);
        if (*reinterpret_cast<const std::uintptr_t*>(animLayer) != expLayerVft) return false;

        const std::uintptr_t expMlVft  = exeBase + static_cast<std::uintptr_t>(addr::kRvaMotionLayerVft);
        const std::uintptr_t expMotVft = exeBase + static_cast<std::uintptr_t>(addr::kRvaAnimationMotionVft);

        std::uint32_t inactiveReset = 0U;
        std::uint32_t inactiveNzOv  = 0U;
        std::uint32_t activeNzOv    = 0U;
        float         maxOver       = 0.0f;

        for (std::uint32_t li = 0U; li < addr::kAnimLayerCount; ++li) {
            const std::uintptr_t ml = animLayer + addr::kOffAnimLayerArrayBase +
                                      static_cast<std::size_t>(li) * addr::kAnimLayerStride;
            if (*reinterpret_cast<const std::uintptr_t*>(ml) != expMlVft) continue;

            const std::size_t setBases[2] = {
                addr::kOffMotionLayerActSlots,
                addr::kOffMotionLayerOldSlots
            };
            for (std::uint32_t siSet = 0U; siSet < 2U; ++siSet) {
                for (std::uint32_t s = 0U; s < addr::kAnimSlotCount; ++s) {
                    const std::uintptr_t slot = ml + setBases[siSet] +
                                                static_cast<std::size_t>(s) * addr::kAnimSlotStride;
                    if (*reinterpret_cast<const std::uintptr_t*>(slot) != expMotVft) continue;

                    const std::int16_t motId = *reinterpret_cast<const std::int16_t*>(
                        slot + addr::kOffAnimSlotMotId);
                    const float curOver = *reinterpret_cast<const float*>(
                        slot + addr::kOffAnimSlotOverFrame);
                    const bool overNz = (!std::isfinite(curOver) || curOver != 0.0f);
                    if (overNz) {
                        if (std::isfinite(curOver)) {
                            const float absOv = std::fabs(curOver);
                            if (absOv > maxOver) maxOver = absOv;
                        }
                        if (motId == -1) ++inactiveNzOv;
                        else             ++activeNzOv;
                    }
                    // Always clear stale pre-F0 overFrame (+0x24) on all slots so neither
                    // dormant slots nor an active slot cancelled on F0 can leak into Bit-17 `doAnimation`.
                    *reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotOverFrame) = 0.0f;

                    if (motId == -1) {
                        *reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotPrevStep)  = 1.0f;
                        auto* rot = reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotRotDelta);
                        rot[0] = 0.0f; rot[1] = 0.0f; rot[2] = 0.0f; rot[3] = 1.0f;
                        auto* pos = reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotPosDelta);
                        pos[0] = 0.0f; pos[1] = 0.0f; pos[2] = 0.0f; pos[3] = 0.0f;
                        *reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotEvalFrame) = 0.0f;
                        *reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotNextFrame) = 0.0f;
                        ++inactiveReset;
                    }
                }
            }
        }
        if (outInactiveResetCount)  *outInactiveResetCount  = inactiveReset;
        if (outInactiveNzOverCount) *outInactiveNzOverCount = inactiveNzOv;
        if (outActiveNzOverCount)   *outActiveNzOverCount   = activeNzOv;
        if (outMaxOverFrame)        *outMaxOverFrame        = maxOver;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Strictly non-destructive `uEnemy` (`uCharacterModel + 0x468 mpAnimationLayer`) inactive-slot reset:
// - Verified via `uCharacterModel::setup @ 0x141BFD760`: `param_1[0x8d] (+0x468) = cpAnimationLayer*`.
// - Triple vtable guard (`cpAnimationLayer::vft`, `MotionLayer::vft`, `nAnimation::Motion::vft`).
// - Touches ONLY inactive slots (`motId == -1`), restoring `Motion::ctor @ 0x1423B7F40` defaults.
// - NEVER writes to active slots (`motId != -1`, preserving active F0 monster pose & existing `.fp.bin`),
//   NEVER touches `frameSkip (+0xE278)` / `dtAccum (+0xE27C)`, and NEVER touches `cpLookAt` / `cpUpperBodyAdjust`.
bool ResetEnemyInactiveAnimSlotsOnlySEH(std::uintptr_t exeBase,
                                        std::uintptr_t em,
                                        std::uint32_t* outInactiveResetCount,
                                        std::uint32_t* outInactiveNzOverCount) noexcept {
    if (outInactiveResetCount)  *outInactiveResetCount  = 0U;
    if (outInactiveNzOverCount) *outInactiveNzOverCount = 0U;
    if (!exeBase || !IsUserPtr(em) || (em & 7U) != 0U) return false;
    __try {
        const std::uintptr_t animLayer = *reinterpret_cast<const std::uintptr_t*>(
            em + addr::kOffPlAnimLayer);
        if (!IsUserPtr(animLayer) || (animLayer & 7U) != 0U) return false;
        const std::uintptr_t expLayerVft = exeBase + static_cast<std::uintptr_t>(addr::kRvaCpAnimationLayerVft);
        if (*reinterpret_cast<const std::uintptr_t*>(animLayer) != expLayerVft) return false;

        const std::uintptr_t expMlVft  = exeBase + static_cast<std::uintptr_t>(addr::kRvaMotionLayerVft);
        const std::uintptr_t expMotVft = exeBase + static_cast<std::uintptr_t>(addr::kRvaAnimationMotionVft);

        std::uint32_t inactiveReset = 0U;
        std::uint32_t inactiveNzOv  = 0U;

        for (std::uint32_t li = 0U; li < addr::kAnimLayerCount; ++li) {
            const std::uintptr_t ml = animLayer + addr::kOffAnimLayerArrayBase +
                                      static_cast<std::size_t>(li) * addr::kAnimLayerStride;
            if (*reinterpret_cast<const std::uintptr_t*>(ml) != expMlVft) continue;

            const std::size_t setBases[2] = {
                addr::kOffMotionLayerActSlots,
                addr::kOffMotionLayerOldSlots
            };
            for (std::uint32_t siSet = 0U; siSet < 2U; ++siSet) {
                for (std::uint32_t s = 0U; s < addr::kAnimSlotCount; ++s) {
                    const std::uintptr_t slot = ml + setBases[siSet] +
                                                static_cast<std::size_t>(s) * addr::kAnimSlotStride;
                    if (*reinterpret_cast<const std::uintptr_t*>(slot) != expMotVft) continue;

                    const std::int16_t motId = *reinterpret_cast<const std::int16_t*>(
                        slot + addr::kOffAnimSlotMotId);
                    if (motId != -1) {
                        continue;
                    }

                    const float curOver = *reinterpret_cast<const float*>(
                        slot + addr::kOffAnimSlotOverFrame);
                    if (!std::isfinite(curOver) || curOver != 0.0f) {
                        ++inactiveNzOv;
                    }
                    *reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotOverFrame) = 0.0f;
                    *reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotPrevStep)  = 1.0f;
                    auto* rot = reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotRotDelta);
                    rot[0] = 0.0f; rot[1] = 0.0f; rot[2] = 0.0f; rot[3] = 1.0f;
                    auto* pos = reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotPosDelta);
                    pos[0] = 0.0f; pos[1] = 0.0f; pos[2] = 0.0f; pos[3] = 0.0f;
                    *reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotEvalFrame) = 0.0f;
                    *reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotNextFrame) = 0.0f;
                    ++inactiveReset;
                }
            }
        }
        if (outInactiveResetCount)  *outInactiveResetCount  = inactiveReset;
        if (outInactiveNzOverCount) *outInactiveNzOverCount = inactiveNzOv;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

namespace {

bool ReadAliveEnemySlotSEH(std::uintptr_t sEnemy,
                           std::size_t slot,
                           std::uintptr_t& outEm) noexcept {
    outEm = 0U;
    __try {
        const std::uintptr_t aiEm = *reinterpret_cast<const std::uintptr_t*>(
            sEnemy + addr::kOffSEnemyList + slot * sizeof(std::uintptr_t));
        if (!IsUserPtr(aiEm) || (aiEm & 7U) != 0U) return false;
        const std::uintptr_t em = *reinterpret_cast<const std::uintptr_t*>(
            aiEm + addr::kOffAiEmParent);
        if (!IsUserPtr(em) || (em & 7U) != 0U) return false;
        if ((*reinterpret_cast<const std::uint32_t*>(em + addr::kOffUnitAliveFlags) & 0x0EU) == 0U) {
            return false;
        }
        outEm = em;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outEm = 0U;
        return false;
    }
}

} // namespace

bool ResetActiveEnemiesF0StateSEH(std::uintptr_t exeBase,
                                  std::uintptr_t exeEnd,
                                  std::uint32_t* outEnemyCount,
                                  std::uint32_t* outAnimSlotsReset,
                                  std::uint32_t* outAnimNzOver,
                                  std::uint32_t* outPurgedCollNodes) noexcept {
    if (outEnemyCount)      *outEnemyCount      = 0U;
    if (outAnimSlotsReset)  *outAnimSlotsReset  = 0U;
    if (outAnimNzOver)      *outAnimNzOver      = 0U;
    if (outPurgedCollNodes) *outPurgedCollNodes = 0U;
    if (!exeBase || exeEnd <= exeBase ||
        (exeEnd - exeBase) < (static_cast<std::uintptr_t>(addr::kRvaSEnemyPtr) + sizeof(std::uintptr_t))) {
        return false;
    }

    std::uintptr_t seen[addr::kSEnemyListMax]{};
    std::uint32_t  seenCnt       = 0U;
    std::uint32_t  animRstTotal  = 0U;
    std::uint32_t  animNzTotal   = 0U;
    std::uint32_t  purgedTotal   = 0U;

    __try {
        const std::uintptr_t sEnemy = *reinterpret_cast<const std::uintptr_t*>(
            exeBase + addr::kRvaSEnemyPtr);
        if (!IsUserPtr(sEnemy) || (sEnemy & 7U) != 0U) return false;

        for (std::size_t slot = 0U; slot < addr::kSEnemyListMax; ++slot) {
            std::uintptr_t em = 0U;
            if (!ReadAliveEnemySlotSEH(sEnemy, slot, em)) continue;

            bool dup = false;
            for (std::uint32_t i = 0U; i < seenCnt; ++i) {
                if (seen[i] == em) {
                    dup = true;
                    break;
                }
            }
            if (dup) continue;
            seen[seenCnt++] = em;

            std::uint32_t unitSlots = 0U;
            std::uint32_t unitNz    = 0U;
            (void)ResetEnemyInactiveAnimSlotsOnlySEH(exeBase, em, &unitSlots, &unitNz);
            animRstTotal += unitSlots;
            animNzTotal  += unitNz;
            purgedTotal  += PurgeUnitLazyCollNodesSEH(em);
        }

        if (outEnemyCount)      *outEnemyCount      = seenCnt;
        if (outAnimSlotsReset)  *outAnimSlotsReset  = animRstTotal;
        if (outAnimNzOver)      *outAnimNzOver      = animNzTotal;
        if (outPurgedCollNodes) *outPurgedCollNodes = purgedTotal;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (outEnemyCount)      *outEnemyCount      = seenCnt;
        if (outAnimSlotsReset)  *outAnimSlotsReset  = animRstTotal;
        if (outAnimNzOver)      *outAnimNzOver      = animNzTotal;
        if (outPurgedCollNodes) *outPurgedCollNodes = purgedTotal;
        return false;
    }
}

// Clear spurious `cpPlCombineArmorCtrl + 0x572` (`mMantleDirty`) when no mantle is attached or requested:
// On quest restart (`0x14119A050 -> 0x142038C50`), `0x1412EF060` already removes the mantle model and clears
// `+0x570/+0x571/+0x572 = 0`, then `0x14118F640 -> vft+0x80 (0x141195720) -> 0x1412EF530` spuriously re-sets
// `+0x572 = 1` (Capcom cleared it at `0x14119A0D1` only for Q51612 `0xC99C`). On all other quests, after
// `uPlayer+0x13D98` holdoff drops to 0 on `qT=1`, `uPlayer::vft+0x228` (`0x142039CFB`) redundantly executes
// `0x1412ED250 -> 0x1412EF060 -> uModel::setModel -> cpAnimationLayer::initModel -> 0x142246340`, setting
// `act0.mState |= 2` and stalling the arrival motion by 1 frame.
bool ClearSpuriousMantleDirtyFlagSEH(std::uintptr_t exeBase, std::uintptr_t uPlayer) noexcept {
    if (!exeBase || !IsUserPtr(uPlayer)) return false;
    __try {
        if ((*reinterpret_cast<const std::uint32_t*>(uPlayer + addr::kOffUnitAliveFlags) & 0x0EU) == 0U) {
            return false;
        }
        const std::uintptr_t parts = *reinterpret_cast<const std::uintptr_t*>(
            uPlayer + addr::kOffPlCombineArmorCtrl);
        if (!IsUserPtr(parts)) return false;

        const std::uintptr_t expVft = exeBase + static_cast<std::uintptr_t>(addr::kRvaCpPlCombineArmorCtrlVft);
        if (*reinterpret_cast<const std::uintptr_t*>(parts) != expVft) return false;
        if (*reinterpret_cast<const std::uintptr_t*>(parts + addr::kOffCombineArmorOwner) != uPlayer) {
            return false;
        }

        const std::uint8_t active = *reinterpret_cast<const std::uint8_t*>(
            parts + addr::kOffCombineArmorMantleActive);
        const std::uint8_t equip  = *reinterpret_cast<const std::uint8_t*>(
            parts + addr::kOffCombineArmorMantleEquipReq);
        const std::uint8_t dirty  = *reinterpret_cast<const std::uint8_t*>(
            parts + addr::kOffCombineArmorMantleDirty);
        if (active == 0U && equip == 0U && dirty != 0U) {
            *reinterpret_cast<volatile std::uint8_t*>(parts + addr::kOffCombineArmorMantleDirty) = 0U;
            return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ForceUnequipMantleBeforeRestartSEH(std::uintptr_t exeBase,
                                        std::uintptr_t exeEnd,
                                        std::uintptr_t uPlayer,
                                        bool allowNativeCall,
                                        MantleCleanupDiag* outDiag) noexcept {
    if (outDiag) *outDiag = MantleCleanupDiag{};
    if (!exeBase || !IsUserPtr(uPlayer)) return false;

    auto validateMantleNativePrereqs = [](std::uintptr_t pl,
                                          std::uintptr_t parts,
                                          std::int32_t& outActiveToolId) noexcept -> bool {
        outActiveToolId = -1;
        const std::uintptr_t toolMgr   = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffPlToolMgr);
        const std::uintptr_t statusMgr = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffPlStatusMgr);
        if (!IsUserPtr(toolMgr) || !IsUserPtr(statusMgr)) return false;
        const std::uintptr_t toolVft = *reinterpret_cast<const std::uintptr_t*>(toolMgr);
        if (!IsUserPtr(toolVft)) return false;
        if (*reinterpret_cast<const std::uintptr_t*>(toolMgr + 0xD90U) != pl ||
            *reinterpret_cast<const std::uintptr_t*>(toolMgr + 0xDB0U) != pl) {
            return false;
        }
        outActiveToolId = *reinterpret_cast<const std::int32_t*>(toolMgr + 0xE04U);

        // Additional pointers dereferenced by 0x142038C50 / 0x1412ED250 during model/VFX teardown.
        const std::uintptr_t jntArr  = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffModelJointArray);
        const std::uintptr_t jntMap  = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffModelJointMap);
        const std::uintptr_t eec0Ptr = *reinterpret_cast<const std::uintptr_t*>(pl + 0xEEC0U);
        const std::uintptr_t epvPtr  = *reinterpret_cast<const std::uintptr_t*>(pl + 0x126D0U);
        const std::uintptr_t d58Ptr  = *reinterpret_cast<const std::uintptr_t*>(pl + 0x13D58U);
        if (!IsUserPtr(jntArr) || !IsUserPtr(jntMap) || !IsUserPtr(eec0Ptr) ||
            !IsUserPtr(epvPtr) || !IsUserPtr(d58Ptr)) {
            return false;
        }

        const std::uintptr_t slotOffsets[3] = {
            addr::kOffCombineArmorSlot0Unit,
            addr::kOffCombineArmorSlot1Unit,
            addr::kOffCombineArmorSlot6Unit
        };
        for (std::size_t off : slotOffsets) {
            const std::uintptr_t slot = *reinterpret_cast<const std::uintptr_t*>(parts + off);
            if (!IsUserPtr(slot)) return false;
            if ((*reinterpret_cast<const std::uint32_t*>(slot + addr::kOffUnitAliveFlags) & 0x0EU) == 0U) {
                return false;
            }
        }
        return true;
    };

    auto hasCodeSpan = [exeBase, exeEnd](std::uint32_t rva, std::size_t len) noexcept -> bool {
        return (exeEnd > exeBase) && ((exeEnd - exeBase) >= (static_cast<std::uintptr_t>(rva) + len));
    };

    __try {
        if ((*reinterpret_cast<const std::uint32_t*>(uPlayer + addr::kOffUnitAliveFlags) & 0x0EU) == 0U) {
            return false;
        }
        const std::uintptr_t parts = *reinterpret_cast<const std::uintptr_t*>(
            uPlayer + addr::kOffPlCombineArmorCtrl);
        if (!IsUserPtr(parts)) return false;

        const std::uintptr_t expVft = exeBase + static_cast<std::uintptr_t>(addr::kRvaCpPlCombineArmorCtrlVft);
        if (*reinterpret_cast<const std::uintptr_t*>(parts) != expVft) return false;
        if (*reinterpret_cast<const std::uintptr_t*>(parts + addr::kOffCombineArmorOwner) != uPlayer) {
            return false;
        }

        std::uint8_t active = *reinterpret_cast<const std::uint8_t*>(parts + addr::kOffCombineArmorMantleActive);
        std::uint8_t equip  = *reinterpret_cast<const std::uint8_t*>(parts + addr::kOffCombineArmorMantleEquipReq);
        std::uint8_t dirty  = *reinterpret_cast<const std::uint8_t*>(parts + addr::kOffCombineArmorMantleDirty);

        MantleCleanupDiag diag{};
        diag.activeBefore = active;
        diag.equipBefore  = equip;
        diag.dirtyBefore  = dirty;
        diag.activeAfter  = active;
        diag.equipAfter   = equip;
        diag.dirtyAfter   = dirty;
        if (outDiag) *outDiag = diag;

        if (active == 0U && equip == 0U && dirty == 0U) {
            return false;
        }

        std::uint8_t actionMask = 0U;
        std::int32_t activeToolId = -1;
        if (allowNativeCall && (active != 0U || equip != 0U) &&
            validateMantleNativePrereqs(uPlayer, parts, activeToolId)) {
            if (activeToolId != -1 &&
                hasCodeSpan(addr::kRvaForceUnequipMantleImmediate, sizeof(addr::kForceUnequipMantlePrologueBytes)) &&
                std::memcmp(
                    reinterpret_cast<const void*>(exeBase + addr::kRvaForceUnequipMantleImmediate),
                    addr::kForceUnequipMantlePrologueBytes,
                    sizeof(addr::kForceUnequipMantlePrologueBytes)) == 0) {
                const std::uint8_t prevA = active, prevE = equip, prevD = dirty;
                using FnForceUnequip = void(__fastcall*)(std::uintptr_t);
                auto fn = reinterpret_cast<FnForceUnequip>(exeBase + addr::kRvaForceUnequipMantleImmediate);
                fn(uPlayer);
                active = *reinterpret_cast<const std::uint8_t*>(parts + addr::kOffCombineArmorMantleActive);
                equip  = *reinterpret_cast<const std::uint8_t*>(parts + addr::kOffCombineArmorMantleEquipReq);
                dirty  = *reinterpret_cast<const std::uint8_t*>(parts + addr::kOffCombineArmorMantleDirty);
                if (active != prevA || equip != prevE || dirty != prevD) {
                    actionMask |= 1U;
                }
            }

            if (active != 0U && equip == 0U && dirty != 0U &&
                hasCodeSpan(addr::kRvaApplyPendingMantleSwap, sizeof(addr::kApplyPendingMantleSwapPrologueBytes)) &&
                std::memcmp(
                    reinterpret_cast<const void*>(exeBase + addr::kRvaApplyPendingMantleSwap),
                    addr::kApplyPendingMantleSwapPrologueBytes,
                    sizeof(addr::kApplyPendingMantleSwapPrologueBytes)) == 0) {
                const std::uint8_t prevA = active, prevE = equip, prevD = dirty;
                using FnApplySwap = void(__fastcall*)(std::uintptr_t);
                auto fnSwap = reinterpret_cast<FnApplySwap>(exeBase + addr::kRvaApplyPendingMantleSwap);
                fnSwap(parts);
                active = *reinterpret_cast<const std::uint8_t*>(parts + addr::kOffCombineArmorMantleActive);
                equip  = *reinterpret_cast<const std::uint8_t*>(parts + addr::kOffCombineArmorMantleEquipReq);
                dirty  = *reinterpret_cast<const std::uint8_t*>(parts + addr::kOffCombineArmorMantleDirty);
                if (active != prevA || equip != prevE || dirty != prevD) {
                    actionMask |= 2U;
                }
            }
        }

        if (active == 0U && equip == 0U && dirty != 0U) {
            *reinterpret_cast<volatile std::uint8_t*>(parts + addr::kOffCombineArmorMantleDirty) = 0U;
            actionMask |= 4U;
            active = *reinterpret_cast<const std::uint8_t*>(parts + addr::kOffCombineArmorMantleActive);
            equip  = *reinterpret_cast<const std::uint8_t*>(parts + addr::kOffCombineArmorMantleEquipReq);
            dirty  = *reinterpret_cast<const std::uint8_t*>(parts + addr::kOffCombineArmorMantleDirty);
        }

        diag.activeAfter = active;
        diag.equipAfter  = equip;
        diag.dirtyAfter  = dirty;
        diag.actionMask  = actionMask;
        if (outDiag) *outDiag = diag;
        return (actionMask != 0U);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

} // namespace tas::engine_detail
