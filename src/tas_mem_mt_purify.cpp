#include "tas_engine_internal.h"

namespace tas::engine_detail {

bool IsObjCollisionPureInactiveUnsafe(std::uintptr_t exeBase, std::uintptr_t comp) noexcept {
    if (!IsUserPtr(comp)) return false;
    const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(comp);
    if (vft != exeBase + addr::kRvaCompObjCollisionVft) return false;
    const std::uint8_t af = *reinterpret_cast<const volatile std::uint8_t*>(comp + addr::kOffObjCollActiveFlag);
    if ((af & 1U) != 0U) return false;
    if (*reinterpret_cast<const volatile std::uintptr_t*>(comp + addr::kOffObjCollHitBuf) != 0U) return false;
    for (std::uint32_t i = 0U; i < addr::kObjCollHitSlotCount; ++i) {
        const std::size_t off = addr::kOffObjCollHitSlotBase + static_cast<std::size_t>(i) * addr::kOffObjCollHitSlotStride;
        if (*reinterpret_cast<const volatile std::uint32_t*>(comp + off) != 0U) return false;
    }
    for (std::uint32_t i = 0U; i < addr::kObjCollCoolSlotCount; ++i) {
        const std::size_t off = addr::kOffObjCollCoolRefBase + static_cast<std::size_t>(i) * addr::kOffObjCollHitSlotStride;
        if (*reinterpret_cast<const volatile std::uintptr_t*>(comp + off) != 0U) return false;
    }
    return true;
}

bool IsChainManagerPureEmptyUnsafe(std::uintptr_t exeBase, std::uintptr_t comp) noexcept {
    if (!IsUserPtr(comp)) return false;
    const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(comp);
    if (vft != exeBase + addr::kRvaCompChainManagerVft) return false;
    return *reinterpret_cast<const volatile std::uint64_t*>(comp + addr::kOffChainMgrCount) == 0ULL;
}

bool IsBindInstCtrlPureUnsafe(std::uintptr_t exeBase, std::uintptr_t comp) noexcept {
    if (!IsUserPtr(comp)) return false;
    const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(comp);
    if (vft != exeBase + addr::kRvaCompBindInstCtrlVft) return false;
    if (*reinterpret_cast<const volatile std::uint8_t*>(comp + addr::kOffBindCtrlInitFlag) != 0U) return false;
    if (*reinterpret_cast<const volatile std::uint32_t*>(comp + addr::kOffBindCtrlListCount) != 0U) return false;
    if (*reinterpret_cast<const volatile std::uint64_t*>(comp + addr::kOffBindCtrlTrack0) != 0ULL) return false;
    return true;
}

bool IsBindLightCtrlPureUnsafe(std::uintptr_t exeBase, std::uintptr_t comp) noexcept {
    if (!IsUserPtr(comp)) return false;
    const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(comp);
    if (vft != exeBase + addr::kRvaCompBindLightCtrlVft) return false;
    return *reinterpret_cast<const volatile std::uint8_t*>(comp + addr::kOffBindLightActiveFlag) == 0U;
}

bool ReadWwiseListenerPosSEH(std::uintptr_t exeBase,
                             std::uintptr_t exeEnd,
                             float outPos[3]) noexcept {
    outPos[0] = 0.0f;
    outPos[1] = 0.0f;
    outPos[2] = 0.0f;
    if (exeBase == 0U || exeBase + addr::kRvaSWwiseListenerPtr + sizeof(std::uintptr_t) > exeEnd) {
        return false;
    }
    __try {
        const std::uintptr_t listener = *reinterpret_cast<const volatile std::uintptr_t*>(
            exeBase + addr::kRvaSWwiseListenerPtr);
        if (!IsUserPtr(listener)) return false;
        const float x = *reinterpret_cast<const volatile float*>(listener + addr::kOffWwiseListenerPos + 0U);
        const float y = *reinterpret_cast<const volatile float*>(listener + addr::kOffWwiseListenerPos + 4U);
        const float z = *reinterpret_cast<const volatile float*>(listener + addr::kOffWwiseListenerPos + 8U);
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return false;
        outPos[0] = x;
        outPos[1] = y;
        outPos[2] = z;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outPos[0] = 0.0f;
        outPos[1] = 0.0f;
        outPos[2] = 0.0f;
        return false;
    }
}

// Pure early-out check for `cpWwiseTimeline::vft+0x30 @ 0x14130AE50` (called inside ReadLine15UnitPuritySEH __try):
//   1. byte[comp+0xA0] == 0 || !(byte[comp+0x5C] & 1) -> immediate ret @ 0x14130AE67/71 (writes only comp+0x8D)
//   2. dword[comp+0x80] == 0 -> immediate ret in both main (0x14130AF48) & cull helper 0x14130B740 (0x14130B755)
//   3. byte[comp+0x8C] != 0 (already culled), valid static owning unit (owner == unit, (state&0xE)!=0, custom==0),
//      cullDist > 0, and distSq(owner+0x240..+0x248, listenerPos) > cullDist^2 -> skips 0x14130B740 & returns @ 0x14130AF32!
bool IsWwiseTimelinePureUnsafe(std::uintptr_t exeBase,
                               std::uintptr_t unit,
                               std::uintptr_t comp,
                               bool hasListenerPos,
                               const float listenerPos[3]) noexcept {
    if (!IsUserPtr(comp)) return false;
    const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(comp);
    if (vft != exeBase + addr::kRvaCompWwiseTimelineVft) return false;
    const std::uint8_t initFlag   = *reinterpret_cast<const volatile std::uint8_t*>(comp + addr::kOffWwiseTimelineInitFlag);
    const std::uint8_t activeFlag = *reinterpret_cast<const volatile std::uint8_t*>(comp + addr::kOffWwiseTimelineActiveFlag);
    if (initFlag == 0U || (activeFlag & 1U) == 0U) return true;
    const std::uint32_t groupCnt = *reinterpret_cast<const volatile std::uint32_t*>(comp + addr::kOffWwiseTimelineGroupCount);
    if (groupCnt == 0U) return true;
    const std::uint8_t culledFlag = *reinterpret_cast<const volatile std::uint8_t*>(comp + addr::kOffWwiseTimelineCulledFlag);
    if (culledFlag == 0U || !hasListenerPos || !listenerPos) return false;
    const std::uintptr_t owner = *reinterpret_cast<const volatile std::uintptr_t*>(comp + addr::kOffWwiseTimelineOwner);
    if (!IsUserPtr(owner) || owner != unit) return false;
    const std::uint8_t ownerState = *reinterpret_cast<const volatile std::uint8_t*>(owner + addr::kOffUnitState);
    if ((ownerState & 0x0EU) == 0U) return false;
    const std::uint8_t ownerCustom = *reinterpret_cast<const volatile std::uint8_t*>(owner + addr::kOffMhModelCustomModeFlag);
    if (ownerCustom != 0U) return false;
    const float cullDist = *reinterpret_cast<const volatile float*>(comp + addr::kOffWwiseTimelineCullDist);
    if (!std::isfinite(cullDist) || !(cullDist > 0.0f)) return false;
    const float ox = *reinterpret_cast<const volatile float*>(owner + addr::kOffModelWorldPos + 0U);
    const float oy = *reinterpret_cast<const volatile float*>(owner + addr::kOffModelWorldPos + 4U);
    const float oz = *reinterpret_cast<const volatile float*>(owner + addr::kOffModelWorldPos + 8U);
    if (!std::isfinite(ox) || !std::isfinite(oy) || !std::isfinite(oz)) return false;
    // Exact FP operation order matching 0x14130AEAF..0x14130AEF2: ((dy^2 + dx^2) + dz^2) > cullDist^2
    const float dx = ox - listenerPos[0];
    const float dy = oy - listenerPos[1];
    const float dz = oz - listenerPos[2];
    const float distSq = ((dy * dy) + (dx * dx)) + (dz * dz);
    const float rSq    = cullDist * cullDist;
    return std::isfinite(distSq) && std::isfinite(rSq) && (distSq > rSq);
}

// Pure early-out check for `cpConstraintLightController::vft+0x30 @ 0x1411FF270 -> 0x141200B60`:
//   qword[comp+0x90] == 0 (mParamRes == null) -> immediate ret @ 0x141200B74.
bool IsConstraintLightCtrlPureUnsafe(std::uintptr_t exeBase, std::uintptr_t comp) noexcept {
    if (!IsUserPtr(comp)) return false;
    const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(comp);
    if (vft != exeBase + addr::kRvaCompConstraintLightCtrlVft) return false;
    return *reinterpret_cast<const volatile std::uintptr_t*>(comp + addr::kOffConstraintLightParamRes) == 0U;
}

bool WalkCompMoveListPureUnsafe(std::uintptr_t exeBase,
                                std::uintptr_t unit,
                                std::uintptr_t head,
                                bool allowObjColl,
                                bool allowChainMgr,
                                bool allowBindCtrl,
                                bool allowBindLight,
                                bool allowWwiseTimeline,
                                bool allowConstraintLight,
                                bool hasListenerPos,
                                const float listenerPos[3],
                                std::uintptr_t* outRejectedComp) noexcept {
    if (head == 0U) return true;
    constexpr std::uint32_t kMaxNodes = 8U;
    std::uintptr_t visited[kMaxNodes]{};
    std::uintptr_t cur = head;
    for (std::uint32_t step = 0U; step < kMaxNodes; ++step) {
        if (cur == 0U) return true;
        if (!IsUserPtr(cur)) {
            if (outRejectedComp && *outRejectedComp == 0U) *outRejectedComp = cur;
            return false;
        }
        for (std::uint32_t p = 0U; p < step; ++p) {
            if (visited[p] == cur) {
                if (outRejectedComp && *outRejectedComp == 0U) *outRejectedComp = cur;
                return false;
            }
        }
        visited[step] = cur;
        const std::uintptr_t cVft = *reinterpret_cast<const volatile std::uintptr_t*>(cur);
        bool nodeOk = false;
        if (allowObjColl && cVft == exeBase + addr::kRvaCompObjCollisionVft) {
            nodeOk = IsObjCollisionPureInactiveUnsafe(exeBase, cur);
        } else if (allowChainMgr && cVft == exeBase + addr::kRvaCompChainManagerVft) {
            nodeOk = IsChainManagerPureEmptyUnsafe(exeBase, cur);
        } else if (allowBindCtrl && cVft == exeBase + addr::kRvaCompBindInstCtrlVft) {
            nodeOk = IsBindInstCtrlPureUnsafe(exeBase, cur);
        } else if (allowBindLight && cVft == exeBase + addr::kRvaCompBindLightCtrlVft) {
            nodeOk = IsBindLightCtrlPureUnsafe(exeBase, cur);
        } else if (allowWwiseTimeline && cVft == exeBase + addr::kRvaCompWwiseTimelineVft) {
            nodeOk = IsWwiseTimelinePureUnsafe(exeBase, unit, cur, hasListenerPos, listenerPos);
        } else if (allowConstraintLight && cVft == exeBase + addr::kRvaCompConstraintLightCtrlVft) {
            nodeOk = IsConstraintLightCtrlPureUnsafe(exeBase, cur);
        }
        if (!nodeOk) {
            if (outRejectedComp && *outRejectedComp == 0U) *outRejectedComp = cur;
            return false;
        }
        cur = *reinterpret_cast<const volatile std::uintptr_t*>(cur + addr::kOffCompMoveNext);
    }
    if (cur != 0U) {
        if (outRejectedComp && *outRejectedComp == 0U) *outRejectedComp = cur;
        return false;
    }
    return true;
}

// Pure SEH reader for Line 15 & Line 10 split-pass purity classification (0-ULP predicate in tas_ff_mt.h).
bool ReadLine15UnitPuritySEH(std::uintptr_t exeBase,
                             std::uintptr_t unit,
                             Line15UnitPurityInput& outIn,
                             bool hasListenerPos,
                             const float listenerPos[3],
                             std::uintptr_t* outRejectedComp) noexcept {
    outIn = Line15UnitPurityInput{};
    if (outRejectedComp) *outRejectedComp = 0U;
    if (!IsUserPtr(unit) || exeBase == 0U) return false;
    __try {
        const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(unit);
        if (!IsUserPtr(vft)) return false;
        outIn.compListHead = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffUnitCompListHead);

        const std::uintptr_t gmVft       = exeBase + addr::kRvaGimmickModelVft;
        const std::uintptr_t stVft       = exeBase + addr::kRvaGimmickSpeedTreeVft;
        const std::uintptr_t ropeVft     = exeBase + addr::kRvaIvyRopeVft;
        const std::uintptr_t bindMIvft   = exeBase + addr::kRvaBindBaseModelInstanceVft;
        const std::uintptr_t bindMNIvft  = exeBase + addr::kRvaBindBaseModelNoInstanceVft;
        const std::uintptr_t bindSTvft   = exeBase + addr::kRvaBindSpeedTreeVft;
        const std::uintptr_t bindSTNIvft = exeBase + addr::kRvaBindSpeedTreeNoInstanceVft;

        if (vft == gmVft) {
            outIn.kind = Line15UnitKind::GimmickModel;
            const std::uintptr_t colPtr = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffModelPrimaryColl);
            if (IsUserPtr(colPtr)) {
                const std::uint8_t af = *reinterpret_cast<const volatile std::uint8_t*>(colPtr + addr::kOffObjCollActiveFlag);
                outIn.hasActiveColl = ((af & 1U) != 0U);
            }
            outIn.customModeFlag = *reinterpret_cast<const volatile std::uint8_t*>(unit + addr::kOffMhModelCustomModeFlag);
            outIn.secondaryCtrl  = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffMhModelSecondaryCtrl);
            outIn.preCbCount     = *reinterpret_cast<const volatile std::uint64_t*>(unit + addr::kOffMhModelPreCbCount);
            outIn.postCbCount    = *reinterpret_cast<const volatile std::uint64_t*>(unit + addr::kOffMhModelPostCbCount);
            outIn.tailCbCount    = *reinterpret_cast<const volatile std::uint64_t*>(unit + addr::kOffMhModelTailCbCount);

            const std::uintptr_t preTarget  = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffMhModelPreCbTarget);
            const std::uintptr_t preFn0     = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffMhModelPreCbFn0);
            const std::uintptr_t postTarget = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffMhModelPostCbTarget);
            const std::uintptr_t postFn0    = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffMhModelPostCbFn0);
            const std::uintptr_t tailTarget = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffMhModelTailCbTarget);
            const std::uintptr_t tailFn0    = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffMhModelTailCbFn0);

            outIn.preCbPure  = IsDefaultMhModelCbPure(outIn.preCbCount, preTarget, preFn0, unit, exeBase + addr::kRvaMhModelDefaultPreCbFn);
            outIn.postCbPure = IsDefaultMhModelCbPure(outIn.postCbCount, postTarget, postFn0, unit, exeBase + addr::kRvaMhModelDefaultPostCbFn);
            outIn.tailCbPure = IsDefaultMhModelCbPure(outIn.tailCbCount, tailTarget, tailFn0, unit, exeBase + addr::kRvaMhModelDefaultTailCbFn);
            outIn.extraCtrl  = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffGimmickModelExtraCtrl);

            const std::uintptr_t chainMgr = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffGimmickModelChainMgr);
            outIn.chainMgrPure = (chainMgr == 0U) || IsChainManagerPureEmptyUnsafe(exeBase, chainMgr);
            if (!outIn.chainMgrPure && outRejectedComp && *outRejectedComp == 0U) {
                *outRejectedComp = chainMgr;
            }
            outIn.compListPure = WalkCompMoveListPureUnsafe(
                exeBase, unit, outIn.compListHead,
                /*allowObjColl=*/true, /*allowChainMgr=*/true,
                /*allowBindCtrl=*/false, /*allowBindLight=*/false,
                /*allowWwiseTimeline=*/true, /*allowConstraintLight=*/true,
                hasListenerPos, listenerPos,
                outRejectedComp);
            return true;
        }
        if (vft == stVft) {
            outIn.kind = Line15UnitKind::GimmickSpeedTree;
            const std::uintptr_t colPtr = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffSpeedTreeColl);
            if (IsUserPtr(colPtr)) {
                const std::uint8_t af = *reinterpret_cast<const volatile std::uint8_t*>(colPtr + addr::kOffObjCollActiveFlag);
                outIn.hasActiveColl = ((af & 1U) != 0U);
            }
            outIn.compListPure = WalkCompMoveListPureUnsafe(
                exeBase, unit, outIn.compListHead,
                /*allowObjColl=*/true, /*allowChainMgr=*/false,
                /*allowBindCtrl=*/false, /*allowBindLight=*/false,
                /*allowWwiseTimeline=*/true, /*allowConstraintLight=*/true,
                hasListenerPos, listenerPos,
                outRejectedComp);
            return true;
        }
        if (vft == ropeVft) {
            // uIvyRope::move @ 0x141F7FDD0 NEVER calls cComponentManager::move (+0x88 / cpRope).
            outIn.kind         = Line15UnitKind::IvyRope;
            outIn.compListPure = true;
            outIn.ivyState     = *reinterpret_cast<const volatile std::uint32_t*>(unit + addr::kOffIvyRopeState);
            outIn.ivyParent    = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffIvyRopeParentUnit);
            return true;
        }
        if (vft == bindMIvft || vft == bindSTvft) {
            const bool isSpeedTree = (vft == bindSTvft);
            outIn.kind = isSpeedTree ? Line15UnitKind::BindSpeedTree : Line15UnitKind::BindBaseModelInstance;
            outIn.bindDirtyFlag = *reinterpret_cast<const volatile std::uint8_t*>(
                unit + (isSpeedTree ? addr::kOffBindSpeedTreeDirtyFlag : addr::kOffBindModelDirtyFlag));
            const std::uintptr_t directCtrl = *reinterpret_cast<const volatile std::uintptr_t*>(
                unit + (isSpeedTree ? addr::kOffBindSpeedTreeCtrl : addr::kOffBindModelCtrl));
            outIn.bindCtrlPure = (directCtrl == 0U) || IsBindInstCtrlPureUnsafe(exeBase, directCtrl);
            if (!outIn.bindCtrlPure && outRejectedComp && *outRejectedComp == 0U) {
                *outRejectedComp = directCtrl;
            }
            outIn.compListPure = WalkCompMoveListPureUnsafe(
                exeBase, unit, outIn.compListHead,
                /*allowObjColl=*/false, /*allowChainMgr=*/false,
                /*allowBindCtrl=*/true, /*allowBindLight=*/true,
                /*allowWwiseTimeline=*/false, /*allowConstraintLight=*/false,
                false, nullptr,
                outRejectedComp);
            return true;
        }
        if (vft == bindMNIvft || vft == bindSTNIvft) {
            outIn.kind = (vft == bindSTNIvft)
                ? Line15UnitKind::BindSpeedTreeNoInstance
                : Line15UnitKind::BindBaseModelNoInstance;
            outIn.compListPure = WalkCompMoveListPureUnsafe(
                exeBase, unit, outIn.compListHead,
                /*allowObjColl=*/false, /*allowChainMgr=*/false,
                /*allowBindCtrl=*/true, /*allowBindLight=*/true,
                /*allowWwiseTimeline=*/false, /*allowConstraintLight=*/false,
                false, nullptr,
                outRejectedComp);
            return true;
        }
        outIn.kind = Line15UnitKind::Other;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outIn = Line15UnitPurityInput{};
        if (outRejectedComp) *outRejectedComp = 0U;
        return false;
    }
}

bool ReadUnitMoveLineHeaderSEH(std::uintptr_t sMain,
                               std::uintptr_t sUnit,
                               std::uint32_t lineIdx,
                               UnitMoveLineHeaderInfo& out) noexcept {
    out = UnitMoveLineHeaderInfo{};
    if (!IsUserPtr(sMain) || !IsUserPtr(sUnit) || lineIdx >= kFfMtMoveLineMax) return false;
    __try {
        const std::uint8_t mainPause = *reinterpret_cast<const volatile std::uint8_t*>(sMain + addr::kOffMainPause);
        const std::uint8_t mainSkip  = *reinterpret_cast<const volatile std::uint8_t*>(sMain + addr::kOffMainSkip);
        if (mainPause == 0U && mainSkip != 0U) {
            out.skipLine = true;
            return true;
        }
        const std::uintptr_t base = sUnit + static_cast<std::uintptr_t>(lineIdx) * addr::kUnitMoveLineStride;
        const std::uint32_t flags = *reinterpret_cast<const volatile std::uint32_t*>(base + addr::kOffUnitMoveLineFlags);
        const std::uintptr_t head = *reinterpret_cast<const volatile std::uintptr_t*>(base + addr::kOffUnitMoveLineHead);
        if (((flags >> 3U) & 1U) != 0U || head == 0U) {
            out.skipLine = true;
            return true;
        }
        const std::uint32_t parSetup = *reinterpret_cast<const volatile std::uint32_t*>(base + addr::kOffUnitMoveLineParSetupCnt);
        const std::uint32_t serSetup = *reinterpret_cast<const volatile std::uint32_t*>(base + addr::kOffUnitMoveLineSerSetupCnt);
        const std::uint32_t killCnt  = *reinterpret_cast<const volatile std::uint32_t*>(base + addr::kOffUnitMoveLineKillCnt);
        out.queuesEmpty = (parSetup == 0U && serSetup == 0U && killCnt == 0U);
        out.head        = head;
        out.mainDt      = *reinterpret_cast<const volatile float*>(sMain + addr::kOffMainDeltaTime);
        out.targetFps   = *reinterpret_cast<const volatile float*>(sMain + addr::kOffMainTargetFps);
        out.scale       = *reinterpret_cast<const volatile float*>(base + addr::kOffUnitMoveLineSpeedScale);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = UnitMoveLineHeaderInfo{};
        return false;
    }
}

bool WriteUnitMoveLineDeltasSEH(std::uintptr_t sUnit,
                                std::uint32_t lineIdx,
                                float mainDt,
                                float targetFps,
                                float scale) noexcept {
    if (!IsUserPtr(sUnit) || lineIdx >= kFfMtMoveLineMax) return false;
    __try {
        const std::uintptr_t base = sUnit + static_cast<std::uintptr_t>(lineIdx) * addr::kUnitMoveLineStride;
        const float lineDt    = mainDt * scale;
        const float lineDtSec = lineDt / targetFps;
        *reinterpret_cast<volatile float*>(base + addr::kOffUnitMoveLineDeltaTime) = lineDt;
        *reinterpret_cast<volatile float*>(base + addr::kOffUnitMoveLineDeltaSec)  = lineDtSec;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void WriteUnitMoveLineElapsedUsSEH(std::uintptr_t sUnit,
                                   std::uint32_t lineIdx,
                                   std::uint32_t elapsedUs) noexcept {
    if (!IsUserPtr(sUnit) || lineIdx >= kFfMtMoveLineMax) return;
    __try {
        const std::uintptr_t base = sUnit + static_cast<std::uintptr_t>(lineIdx) * addr::kUnitMoveLineStride;
        *reinterpret_cast<volatile std::uint32_t*>(base + addr::kOffUnitMoveLineMoveUs) = elapsedUs;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool ReadUnitNextSEH(std::uintptr_t unit, std::uintptr_t& outNext) noexcept {
    outNext = 0U;
    if (!IsUserPtr(unit)) return false;
    __try {
        outNext = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffUnitNext);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outNext = 0U;
        return false;
    }
}

bool ReadUnitNextAndStateSEH(std::uintptr_t unit,
                             std::uintptr_t& outNext,
                             std::uint32_t& outState) noexcept {
    outNext  = 0U;
    outState = 0U;
    if (!IsUserPtr(unit)) return false;
    __try {
        outNext  = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffUnitNext);
        outState = *reinterpret_cast<const volatile std::uint32_t*>(unit + addr::kOffUnitState);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outNext  = 0U;
        outState = 0U;
        return false;
    }
}

bool ReadUnitMoveLineHeadSEH(std::uintptr_t sUnit,
                             std::uint32_t lineIdx,
                             std::uintptr_t& outHead) noexcept {
    outHead = 0U;
    if (!IsUserPtr(sUnit) || lineIdx >= kFfMtMoveLineMax) return false;
    __try {
        const std::uintptr_t base = sUnit + static_cast<std::uintptr_t>(lineIdx) * addr::kUnitMoveLineStride;
        outHead = *reinterpret_cast<const volatile std::uintptr_t*>(base + addr::kOffUnitMoveLineHead);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outHead = 0U;
        return false;
    }
}

bool VerifyUnitQueueHelpersSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    if (exeBase == 0U || exeEnd <= exeBase) return false;
    auto checkOne = [&](std::uint32_t rva, const std::uint8_t* proto, std::size_t len) noexcept -> bool {
        if (exeBase + rva + len > exeEnd) return false;
        return std::memcmp(reinterpret_cast<const void*>(exeBase + rva), proto, len) == 0;
    };
    __try {
        return checkOne(addr::kRvaUnitGenericSetup, addr::kUnitGenericSetupProto, sizeof(addr::kUnitGenericSetupProto)) &&
               checkOne(addr::kRvaUnitOnKill,       addr::kUnitOnKillProto,       sizeof(addr::kUnitOnKillProto)) &&
               checkOne(addr::kRvaMtArrayRemovePtr, addr::kMtArrayRemovePtrProto, sizeof(addr::kMtArrayRemovePtrProto)) &&
               checkOne(addr::kRvaMtArrayGrowPtr,   addr::kMtArrayGrowPtrProto,   sizeof(addr::kMtArrayGrowPtrProto));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool CanDrainMoveLineQueuesSEH(std::uintptr_t sUnit, std::uint32_t lineIdx) noexcept {
    if (!IsUserPtr(sUnit) || lineIdx >= kFfMtMoveLineMax) return false;
    __try {
        const std::uintptr_t base = sUnit + static_cast<std::uintptr_t>(lineIdx) * addr::kUnitMoveLineStride;
        const std::size_t arrOffs[3] = {
            addr::kOffUnitMoveLineParSetupArr,
            addr::kOffUnitMoveLineSerSetupArr,
            addr::kOffUnitMoveLineKillArr
        };
        for (std::size_t off : arrOffs) {
            const std::uintptr_t arr = base + off;
            const std::uint32_t  cnt = *reinterpret_cast<const volatile std::uint32_t*>(arr + addr::kOffMtArrayCount);
            if (cnt > 65536U) return false;
            if (cnt > 0U) {
                const std::uintptr_t data = *reinterpret_cast<const volatile std::uintptr_t*>(arr + addr::kOffMtArrayData);
                if (!IsUserPtr(data)) return false;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadMainMtActiveFlagSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    if (exeBase == 0U || exeBase + addr::kRvaMainMtActiveFlag + 1U > exeEnd) return false;
    __try {
        return *reinterpret_cast<const volatile std::uint8_t*>(exeBase + addr::kRvaMainMtActiveFlag) != 0U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadUnitActiveMaskSEH(std::uintptr_t sUnit, std::uint64_t& outMask) noexcept {
    outMask = 0ULL;
    if (!IsUserPtr(sUnit)) return false;
    __try {
        outMask = *reinterpret_cast<const volatile std::uint64_t*>(sUnit + addr::kOffUnitActiveMask);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outMask = 0ULL;
        return false;
    }
}

bool ReadMtArrayCountAndDataSEH(std::uintptr_t arr,
                                std::uint32_t& outCount,
                                std::uintptr_t& outData) noexcept {
    outCount = 0U;
    outData  = 0U;
    if (!IsUserPtr(arr)) return false;
    __try {
        outCount = *reinterpret_cast<const volatile std::uint32_t*>(arr + addr::kOffMtArrayCount);
        outData  = *reinterpret_cast<const volatile std::uintptr_t*>(arr + addr::kOffMtArrayData);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outCount = 0U;
        outData  = 0U;
        return false;
    }
}

bool ReadMtArrayElemSEH(std::uintptr_t data,
                        std::uint32_t idx,
                        std::uintptr_t& outElem) noexcept {
    outElem = 0U;
    if (!IsUserPtr(data)) return false;
    __try {
        outElem = *reinterpret_cast<const volatile std::uintptr_t*>(
            data + static_cast<std::uintptr_t>(idx) * sizeof(std::uintptr_t));
        return IsUserPtr(outElem);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outElem = 0U;
        return false;
    }
}

bool ReadUnitStateAndMaskSEH(std::uintptr_t unit,
                             std::uint32_t& outState,
                             std::uint64_t& outGroupMask) noexcept {
    outState     = 0U;
    outGroupMask = 0ULL;
    if (!IsUserPtr(unit)) return false;
    __try {
        outState     = *reinterpret_cast<const volatile std::uint32_t*>(unit + addr::kOffUnitState);
        outGroupMask = *reinterpret_cast<const volatile std::uint64_t*>(unit + addr::kOffUnitGroupMask);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outState     = 0U;
        outGroupMask = 0ULL;
        return false;
    }
}

bool WriteUnitStateSEH(std::uintptr_t unit, std::uint32_t newState) noexcept {
    if (!IsUserPtr(unit)) return false;
    __try {
        *reinterpret_cast<volatile std::uint32_t*>(unit + addr::kOffUnitState) = newState;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool PushMainQueuedJobSEH(std::uintptr_t mhMain,
                          std::uintptr_t arg0,
                          std::uintptr_t fnAddr,
                          bool& outFull) noexcept {
    outFull = false;
    if (!IsUserPtr(mhMain)) return false;
    __try {
        auto* pCnt = reinterpret_cast<volatile std::uint32_t*>(mhMain + addr::kOffMainQueuedJobCount);
        const std::uint32_t cnt = *pCnt;
        if (cnt >= addr::kMainQueuedJobCap) {
            outFull = true;
            return false;
        }
        const std::uintptr_t slot = mhMain + addr::kOffMainQueuedJobBase +
                                    static_cast<std::uintptr_t>(cnt) * sizeof(UnitJobItem);
        *reinterpret_cast<volatile std::uintptr_t*>(slot + 0x00U) = arg0;
        *reinterpret_cast<volatile std::uintptr_t*>(slot + 0x08U) = fnAddr;
        *reinterpret_cast<volatile std::uint32_t*>(slot + 0x18U)  = 0U;
        *pCnt = cnt + 1U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void ClearMtArrayCountSEH(std::uintptr_t arr) noexcept {
    if (!IsUserPtr(arr)) return;
    __try {
        *reinterpret_cast<volatile std::uint32_t*>(arr + addr::kOffMtArrayCount) = 0U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void AppendMtArrayDeferredSEH(std::uintptr_t arr,
                              std::uintptr_t elem,
                              TasEngine::MtArrayGrowPtrFn growFn) noexcept {
    if (!IsUserPtr(arr)) return;
    __try {
        auto* pCnt = reinterpret_cast<volatile std::uint32_t*>(arr + addr::kOffMtArrayCount);
        auto* pCap = reinterpret_cast<volatile std::uint32_t*>(arr + addr::kOffMtArrayCap);
        std::uint32_t cnt = *pCnt;
        std::uint32_t cap = *pCap;
        if (cnt >= cap) {
            if (!growFn) return;
            growFn(arr, cap + 0x20U);
            cnt = *pCnt;
            cap = *pCap;
            if (cnt >= cap) return;
        }
        const std::uintptr_t data = *reinterpret_cast<const volatile std::uintptr_t*>(arr + addr::kOffMtArrayData);
        if (!IsUserPtr(data)) return;
        *reinterpret_cast<volatile std::uintptr_t*>(
            data + static_cast<std::uintptr_t>(cnt) * sizeof(std::uintptr_t)) = elem;
        *pCnt = cnt + 1U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// Isolated SEH invalidation of `sUnit+0x3DD870/+0x3DDD70` cached MoveLine job counts (0x14221B129..0x14221B137).
// Kept standalone so small offline mock `fakeUnit` buffers that do not extend to +0x3DE000 never fault the unlink.
void InvalidateMoveLineJobCacheSEH(std::uintptr_t sUnit, std::uint32_t uLine) noexcept {
    if (!IsUserPtr(sUnit) || uLine >= kFfMtMoveLineMax) return;
    __try {
        *reinterpret_cast<volatile std::int32_t*>(
            sUnit + addr::kOffUnitCachedMoveCnt + static_cast<std::uintptr_t>(uLine) * 4U) = -1;
        *reinterpret_cast<volatile std::int32_t*>(
            sUnit + addr::kOffUnitCachedMoveAfterCnt + static_cast<std::uintptr_t>(uLine) * 4U) = -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// Exact vanilla Queue 3 state 0x20 -> 1 unlink under `sUnit+0x08` CS (matches 0x14221B05B..0x14221B169).
void UnlinkKilledUnitSEH(bool mainMtActive,
                         std::uintptr_t sUnit,
                         std::uintptr_t unit,
                         TasEngine::MtArrayRemovePtrFn removeLateFn) {
    if (!IsUserPtr(sUnit) || !IsUserPtr(unit)) return;
    bool locked = false;
    __try {
        *reinterpret_cast<volatile std::uint32_t*>(unit + addr::kOffUnitState) = addr::kUnitStateDead;
        const bool needLock =
            (*reinterpret_cast<const volatile std::uint8_t*>(sUnit + addr::kOffUnitUseLock) != 0U) ||
            mainMtActive;
        if (needLock) {
            ::EnterCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(sUnit + addr::kOffUnitCs));
            locked = true;
        }
        const std::uint32_t uLine = *reinterpret_cast<const volatile std::uint32_t*>(unit + addr::kOffUnitLineIdx);
        if (uLine != addr::kUnitLineIdxUnlinked && uLine < kFfMtMoveLineMax) {
            const std::uintptr_t uPrev = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffUnitPrev);
            const std::uintptr_t uNext = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffUnitNext);
            const std::uintptr_t uLineBase = sUnit + static_cast<std::uintptr_t>(uLine) * addr::kUnitMoveLineStride;
            if (uPrev != 0U) {
                *reinterpret_cast<volatile std::uintptr_t*>(uPrev + addr::kOffUnitNext) = uNext;
            } else {
                *reinterpret_cast<volatile std::uintptr_t*>(uLineBase + addr::kOffUnitMoveLineHead) = uNext;
            }
            if (uNext != 0U) {
                *reinterpret_cast<volatile std::uintptr_t*>(uNext + addr::kOffUnitPrev) = uPrev;
            } else {
                *reinterpret_cast<volatile std::uintptr_t*>(uLineBase + addr::kOffUnitMoveLineTail) = uPrev;
            }
            const std::uint8_t flags18 = *reinterpret_cast<const volatile std::uint8_t*>(unit + addr::kOffUnitFlags18);
            if ((flags18 & 2U) != 0U && removeLateFn != nullptr) {
                removeLateFn(uLineBase + addr::kOffUnitMoveLineLateArr, unit);
            }
            auto* pCnt = reinterpret_cast<volatile std::uint16_t*>(uLineBase + addr::kOffUnitMoveLineUnitCount);
            *pCnt = static_cast<std::uint16_t>(*pCnt - 1U);
            InvalidateMoveLineJobCacheSEH(sUnit, uLine);
            *reinterpret_cast<volatile std::uintptr_t*>(unit + addr::kOffUnitNext) = 0U;
            *reinterpret_cast<volatile std::uintptr_t*>(unit + addr::kOffUnitPrev) = 0U;
            *reinterpret_cast<volatile std::uint32_t*>(unit + addr::kOffUnitLineIdx) = addr::kUnitLineIdxUnlinked;
        }
    } __finally {
        if (locked) {
            ::LeaveCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(sUnit + addr::kOffUnitCs));
        }
    }
}

using UnitDeletingDtorFn = void(__fastcall*)(std::uintptr_t unit, std::uint32_t flags);

bool ReadUnitDeletingDtorSEH(std::uintptr_t unit, UnitDeletingDtorFn& outDtor) noexcept {
    outDtor = nullptr;
    if (!IsUserPtr(unit)) return false;
    __try {
        const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(unit);
        if (!IsUserPtr(vft)) return false;
        const std::uintptr_t dtorAddr = *reinterpret_cast<const volatile std::uintptr_t*>(vft);
        if (!IsUserPtr(dtorAddr)) return false;
        outDtor = reinterpret_cast<UnitDeletingDtorFn>(dtorAddr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outDtor = nullptr;
        return false;
    }
}

// Exact bit-for-bit main-thread replica of `sUnit::moveLine` Queue 1/2/3 drain (`0x14221ADE1..0x14221B1AC`).
// Executed strictly on main thread at `sMain+0xCC == 1` BEFORE the split-pass walk so Lines 19/34/15/10
// can dispatch pure MT batches on 100% of frames even during continuous combat VFX spawn/kill churn.
void DrainMoveLineQueuesOnMainThread(std::uintptr_t exeBase,
                                     std::uintptr_t exeEnd,
                                     std::uintptr_t mhMain,
                                     std::uintptr_t sUnit,
                                     std::uint32_t lineIdx,
                                     TasEngine::ExecuteJobFn execJobFn,
                                     TasEngine::UnitGenericSetupFn setupFn,
                                     TasEngine::UnitOnKillFn onKillFn,
                                     TasEngine::MtArrayRemovePtrFn removeLateFn,
                                     TasEngine::MtArrayGrowPtrFn growArrayFn,
                                     std::vector<std::uintptr_t>& deferred) {
    std::uint64_t activeMask = 0ULL;
    if (!ReadUnitActiveMaskSEH(sUnit, activeMask)) return;
    const std::uint64_t inactiveMask = ~activeMask;
    const std::uintptr_t lineBase = sUnit + static_cast<std::uintptr_t>(lineIdx) * addr::kUnitMoveLineStride;

    // ---- Queue 1 (`+0xF0` mAddQueue): state 2 -> 8, batch via sMain+0xF0 & ST executeJob(mhMain,0,0,0,0) ----
    {
        const std::uintptr_t arr = lineBase + addr::kOffUnitMoveLineParSetupArr;
        std::uint32_t cnt = 0U;
        std::uintptr_t data = 0U;
        if (ReadMtArrayCountAndDataSEH(arr, cnt, data) && cnt > 0U) {
            deferred.clear();
            bool pushedAny = false;
            const std::uintptr_t setupFnAddr = reinterpret_cast<std::uintptr_t>(setupFn);
            for (std::uint32_t i = 0U; i < 65536U; ++i) {
                if (!ReadMtArrayCountAndDataSEH(arr, cnt, data) || i >= cnt) break;
                std::uintptr_t u = 0U;
                if (!ReadMtArrayElemSEH(data, i, u)) continue;
                std::uint32_t uState = 0U;
                std::uint64_t uMask  = 0ULL;
                if (!ReadUnitStateAndMaskSEH(u, uState, uMask)) continue;
                if ((uMask & inactiveMask) != 0ULL) {
                    deferred.push_back(u);
                } else if (uState == addr::kUnitStateSetup) {
                    (void)WriteUnitStateSEH(u, addr::kUnitStateActive);
                    bool full = false;
                    if (!PushMainQueuedJobSEH(mhMain, u, setupFnAddr, full) && full) {
                        execJobFn(mhMain, 0U, nullptr, 0U, 0U);
                        (void)PushMainQueuedJobSEH(mhMain, u, setupFnAddr, full);
                    }
                    pushedAny = true;
                }
            }
            if (pushedAny) {
                execJobFn(mhMain, 0U, nullptr, 0U, 0U);
            }
            ClearMtArrayCountSEH(arr);
            for (std::uintptr_t du : deferred) {
                AppendMtArrayDeferredSEH(arr, du, growArrayFn);
            }
        }
    }

    // ---- Queue 2 (`+0xD0` mSetupSerialQueue): state 2 -> 8, direct main-thread setupFn(u) ----
    {
        const std::uintptr_t arr = lineBase + addr::kOffUnitMoveLineSerSetupArr;
        std::uint32_t cnt = 0U;
        std::uintptr_t data = 0U;
        if (ReadMtArrayCountAndDataSEH(arr, cnt, data) && cnt > 0U) {
            deferred.clear();
            for (std::uint32_t i = 0U; i < 65536U; ++i) {
                if (!ReadMtArrayCountAndDataSEH(arr, cnt, data) || i >= cnt) break;
                std::uintptr_t u = 0U;
                if (!ReadMtArrayElemSEH(data, i, u)) continue;
                std::uint32_t uState = 0U;
                std::uint64_t uMask  = 0ULL;
                if (!ReadUnitStateAndMaskSEH(u, uState, uMask)) continue;
                if ((uMask & inactiveMask) != 0ULL) {
                    deferred.push_back(u);
                } else if (uState == addr::kUnitStateSetup) {
                    (void)WriteUnitStateSEH(u, addr::kUnitStateActive);
                    setupFn(u);
                }
            }
            ClearMtArrayCountSEH(arr);
            for (std::uintptr_t du : deferred) {
                AppendMtArrayDeferredSEH(arr, du, growArrayFn);
            }
        }
    }

    // ---- Queue 3 (`+0x110` mKillQueue): 2-frame kill (0x10->0x20+onKill+defer; 0x20->1+unlink+dtor(u,1)) ----
    {
        const std::uintptr_t arr = lineBase + addr::kOffUnitMoveLineKillArr;
        std::uint32_t cnt = 0U;
        std::uintptr_t data = 0U;
        if (ReadMtArrayCountAndDataSEH(arr, cnt, data) && cnt > 0U) {
            deferred.clear();
            const bool mainMtActive = ReadMainMtActiveFlagSEH(exeBase, exeEnd);
            for (std::uint32_t i = 0U; i < 65536U; ++i) {
                if (!ReadMtArrayCountAndDataSEH(arr, cnt, data) || i >= cnt) break;
                std::uintptr_t u = 0U;
                if (!ReadMtArrayElemSEH(data, i, u)) continue;
                std::uint32_t uState = 0U;
                std::uint64_t uMask  = 0ULL;
                if (!ReadUnitStateAndMaskSEH(u, uState, uMask)) continue;
                if ((uMask & inactiveMask) != 0ULL) {
                    deferred.push_back(u);
                } else if (uState == addr::kUnitStateKill1) {
                    (void)WriteUnitStateSEH(u, addr::kUnitStateKill2);
                    onKillFn(sUnit, u);
                    deferred.push_back(u);
                } else if (uState == addr::kUnitStateKill2) {
                    UnlinkKilledUnitSEH(mainMtActive, sUnit, u, removeLateFn);
                    UnitDeletingDtorFn dtorFn = nullptr;
                    if (ReadUnitDeletingDtorSEH(u, dtorFn) && dtorFn != nullptr) {
                        dtorFn(u, 1U);
                    }
                }
            }
            ClearMtArrayCountSEH(arr);
            for (std::uintptr_t du : deferred) {
                AppendMtArrayDeferredSEH(arr, du, growArrayFn);
            }
        }
    }
}

} // namespace tas::engine_detail
