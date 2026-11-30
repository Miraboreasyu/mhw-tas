#include "tas_telemetry_internal.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdio>

namespace tas {
using namespace telemetry_detail;

std::uint32_t FormatEmoteCamDiagDiff(const TasEmoteCamDiag& expected,
                                     const TasEmoteCamDiag& actual,
                                     char* outBuf,
                                     std::size_t outCap) noexcept {
    if (outBuf && outCap > 0U) outBuf[0] = '\0';

    auto fbits = [](float v) noexcept -> std::uint32_t {
        std::uint32_t u = 0U;
        std::memcpy(&u, &v, sizeof(u));
        return u;
    };
    auto vec3Diff = [&](const float a[3], const float b[3]) noexcept -> bool {
        return fbits(a[0]) != fbits(b[0]) ||
               fbits(a[1]) != fbits(b[1]) ||
               fbits(a[2]) != fbits(b[2]);
    };

    const bool dEmote    = (expected.emoteId != actual.emoteId);
    const bool dAimMode  = (expected.aimMode != actual.aimMode);
    const bool dSlerp    = (expected.slerpMode != actual.slerpMode);
    const bool dTurn     = (expected.turnActive != actual.turnActive) ||
                           (fbits(expected.turnAngleDeg) != fbits(actual.turnAngleDeg)) ||
                           (fbits(expected.turnAppliedDeg) != fbits(actual.turnAppliedDeg));
    const bool dAimA     = vec3Diff(expected.aimPosA, actual.aimPosA);
    const bool dAimB     = vec3Diff(expected.aimPosB, actual.aimPosB);
    const bool dEye      = vec3Diff(expected.camEyePos, actual.camEyePos);
    const bool dLook     = vec3Diff(expected.camLookAt, actual.camLookAt);
    const bool dFwd      = vec3Diff(expected.camFwd, actual.camFwd);
    const bool dSmooth   = vec3Diff(expected.camSmoothTarget, actual.camSmoothTarget);
    const bool dStEye    = vec3Diff(expected.camStartEye, actual.camStartEye);
    const bool dEyeT     = (fbits(expected.camEyeLerpT) != fbits(actual.camEyeLerpT));
    const bool dProx     = vec3Diff(expected.camProxOff, actual.camProxOff);
    const bool dSpr      = vec3Diff(expected.camSpringPos, actual.camSpringPos);
    const bool dOff560   = vec3Diff(expected.camWorldOff, actual.camWorldOff);
    const bool dShld     = (fbits(expected.camShoulderOffset) != fbits(actual.camShoulderOffset));
    const bool dDtIdx    = (expected.camDtRingIdx != actual.camDtRingIdx);
    const bool dWfPhase  = ((expected.wallFrame % 420000U) != (actual.wallFrame % 420000U));
    const bool dWmsPhase = ((expected.wallMs % 60000ULL) != (actual.wallMs % 60000ULL));
    const bool dThr      = (expected.threadNum != actual.threadNum);

    std::uint32_t diffCount = 0U;
    char diffList[256]{};
    std::size_t dlOff = 0U;
    auto pushDiffTag = [&](bool cond, const char* tag) noexcept {
        if (!cond) return;
        ++diffCount;
        const std::size_t avail = (dlOff + 1U < sizeof(diffList)) ? (sizeof(diffList) - 1U - dlOff) : 0U;
        if (avail == 0U) return;
        if (diffCount > 1U && avail > 1U) {
            diffList[dlOff++] = ',';
        }
        const std::size_t rem = (dlOff + 1U < sizeof(diffList)) ? (sizeof(diffList) - 1U - dlOff) : 0U;
        const std::size_t n = std::strlen(tag);
        const std::size_t cp = (n < rem) ? n : rem;
        if (cp > 0U) {
            std::memcpy(diffList + dlOff, tag, cp);
            dlOff += cp;
            diffList[dlOff] = '\0';
        }
    };

    pushDiffTag(dEmote,    "emote");
    pushDiffTag(dAimMode,  "aimMode");
    pushDiffTag(dSlerp,    "slerp");
    pushDiffTag(dTurn,     "turn");
    pushDiffTag(dAimA,     "aimA");
    pushDiffTag(dAimB,     "aimB");
    pushDiffTag(dEye,      "eye");
    pushDiffTag(dLook,     "look");
    pushDiffTag(dFwd,      "fwd");
    pushDiffTag(dSmooth,   "smooth");
    pushDiffTag(dStEye,    "stEye");
    pushDiffTag(dEyeT,     "eyeT");
    pushDiffTag(dProx,     "prox");
    pushDiffTag(dSpr,      "spr");
    pushDiffTag(dOff560,   "off560");
    pushDiffTag(dShld,     "shld");
    pushDiffTag(dDtIdx,    "dtIdx");
    pushDiffTag(dWfPhase,  "wfPhase");
    pushDiffTag(dWmsPhase, "wmsPhase");
    pushDiffTag(dThr,      "thr");

    if (!outBuf || outCap == 0U) return diffCount;

    std::size_t off = 0U;
    auto emit = [&](const char* s) noexcept {
        if (!s || off + 1U >= outCap) return;
        const std::size_t avail = outCap - 1U - off;
        const std::size_t n = std::strlen(s);
        const std::size_t cp = (n < avail) ? n : avail;
        if (cp > 0U) {
            std::memcpy(outBuf + off, s, cp);
            off += cp;
            outBuf[off] = '\0';
        }
    };

    char tmp[320]{};
    std::snprintf(tmp, sizeof(tmp), "DIFFS=[%s] has=0x%X/0x%X",
                  (diffCount > 0U) ? diffList : "NONE",
                  static_cast<unsigned>(expected.hasDiag),
                  static_cast<unsigned>(actual.hasDiag));
    emit(tmp);

    if (dEmote) {
        std::snprintf(tmp, sizeof(tmp), " *emote=0x%X->0x%X", expected.emoteId, actual.emoteId);
    } else {
        std::snprintf(tmp, sizeof(tmp), " emote=0x%X", expected.emoteId);
    }
    emit(tmp);

    if (dAimMode) {
        std::snprintf(tmp, sizeof(tmp), " *aimMode=%u->%u", expected.aimMode, actual.aimMode);
    } else {
        std::snprintf(tmp, sizeof(tmp), " aimMode=%u", expected.aimMode);
    }
    emit(tmp);

    if (dSlerp) {
        std::snprintf(tmp, sizeof(tmp), " *slerp=%u->%u", expected.slerpMode, actual.slerpMode);
    } else {
        std::snprintf(tmp, sizeof(tmp), " slerp=%u", expected.slerpMode);
    }
    emit(tmp);

    if (dTurn) {
        std::snprintf(tmp, sizeof(tmp),
                      " *turn=(act=%u->%u ang=0x%08X(%.4f)->0x%08X(%.4f) app=0x%08X->0x%08X)",
                      static_cast<unsigned>(expected.turnActive), static_cast<unsigned>(actual.turnActive),
                      fbits(expected.turnAngleDeg), expected.turnAngleDeg,
                      fbits(actual.turnAngleDeg), actual.turnAngleDeg,
                      fbits(expected.turnAppliedDeg), fbits(actual.turnAppliedDeg));
    } else {
        std::snprintf(tmp, sizeof(tmp),
                      " turn=(act=%u ang=0x%08X(%.4f) app=0x%08X)",
                      static_cast<unsigned>(expected.turnActive),
                      fbits(expected.turnAngleDeg), expected.turnAngleDeg,
                      fbits(expected.turnAppliedDeg));
    }
    emit(tmp);

    auto emitVec3 = [&](const char* name, bool diff, const float a[3], const float b[3]) noexcept {
        if (diff) {
            std::snprintf(tmp, sizeof(tmp),
                          " *%s=(%08X,%08X,%08X)->(%08X,%08X,%08X)",
                          name,
                          fbits(a[0]), fbits(a[1]), fbits(a[2]),
                          fbits(b[0]), fbits(b[1]), fbits(b[2]));
        } else {
            std::snprintf(tmp, sizeof(tmp),
                          " %s=(%08X,%08X,%08X)",
                          name,
                          fbits(a[0]), fbits(a[1]), fbits(a[2]));
        }
        emit(tmp);
    };

    emitVec3("aimA",   dAimA,   expected.aimPosA,         actual.aimPosA);
    emitVec3("aimB",   dAimB,   expected.aimPosB,         actual.aimPosB);
    emitVec3("eye",    dEye,    expected.camEyePos,       actual.camEyePos);
    emitVec3("look",   dLook,   expected.camLookAt,       actual.camLookAt);
    emitVec3("fwd",    dFwd,    expected.camFwd,          actual.camFwd);
    emitVec3("smooth", dSmooth, expected.camSmoothTarget, actual.camSmoothTarget);
    emitVec3("stEye",  dStEye,  expected.camStartEye,     actual.camStartEye);

    if (dEyeT) {
        std::snprintf(tmp, sizeof(tmp), " *eyeT=0x%08X(%.4f)->0x%08X(%.4f)",
                      fbits(expected.camEyeLerpT), static_cast<double>(expected.camEyeLerpT),
                      fbits(actual.camEyeLerpT), static_cast<double>(actual.camEyeLerpT));
    } else {
        std::snprintf(tmp, sizeof(tmp), " eyeT=0x%08X(%.4f)",
                      fbits(expected.camEyeLerpT), static_cast<double>(expected.camEyeLerpT));
    }
    emit(tmp);

    emitVec3("prox",   dProx,   expected.camProxOff,      actual.camProxOff);
    emitVec3("spr",    dSpr,    expected.camSpringPos,    actual.camSpringPos);
    emitVec3("off560", dOff560, expected.camWorldOff,     actual.camWorldOff);

    if (dShld) {
        std::snprintf(tmp, sizeof(tmp), " *shld=0x%08X(%.4f)->0x%08X(%.4f)",
                      fbits(expected.camShoulderOffset), static_cast<double>(expected.camShoulderOffset),
                      fbits(actual.camShoulderOffset), static_cast<double>(actual.camShoulderOffset));
    } else {
        std::snprintf(tmp, sizeof(tmp), " shld=0x%08X(%.4f)",
                      fbits(expected.camShoulderOffset), static_cast<double>(expected.camShoulderOffset));
    }
    emit(tmp);

    if (dDtIdx) {
        std::snprintf(tmp, sizeof(tmp), " *dtIdx=%u->%u", expected.camDtRingIdx, actual.camDtRingIdx);
    } else {
        std::snprintf(tmp, sizeof(tmp), " dtIdx=%u", expected.camDtRingIdx);
    }
    emit(tmp);

    if (expected.wallFrame != actual.wallFrame) {
        std::snprintf(tmp, sizeof(tmp), " %swf=%u(m3=%u)->%u(m3=%u)",
                      dWfPhase ? "*" : "",
                      expected.wallFrame, expected.wallFrame % 3U,
                      actual.wallFrame, actual.wallFrame % 3U);
    } else {
        std::snprintf(tmp, sizeof(tmp), " wf=%u(m3=%u)",
                      expected.wallFrame, expected.wallFrame % 3U);
    }
    emit(tmp);

    if (expected.wallMs != actual.wallMs) {
        std::snprintf(tmp, sizeof(tmp), " %swms=%llu->%llu",
                      dWmsPhase ? "*" : "",
                      static_cast<unsigned long long>(expected.wallMs),
                      static_cast<unsigned long long>(actual.wallMs));
    } else {
        std::snprintf(tmp, sizeof(tmp), " wms=%llu",
                      static_cast<unsigned long long>(expected.wallMs));
    }
    emit(tmp);

    if (dThr) {
        std::snprintf(tmp, sizeof(tmp), " *thr=%u->%u", expected.threadNum, actual.threadNum);
    } else {
        std::snprintf(tmp, sizeof(tmp), " thr=%u", expected.threadNum);
    }
    emit(tmp);

    return diffCount;
}

namespace {

void ReadAnimSlotRaw(std::uintptr_t slotBase, TasAnimSlotDiag& dst) noexcept {
    dst.motId          = *reinterpret_cast<const std::int16_t*>(slotBase + addr::kOffAnimSlotMotId);
    dst.state          = *reinterpret_cast<const std::uint16_t*>(slotBase + addr::kOffAnimSlotState);
    dst.prevState      = *reinterpret_cast<const std::uint16_t*>(slotBase + addr::kOffAnimSlotPrevState);
    dst.flags          = *reinterpret_cast<const std::uint64_t*>(slotBase + addr::kOffAnimSlotFlags);
    dst.startFrame     = *reinterpret_cast<const float*>(slotBase + addr::kOffAnimSlotStartFrame);
    dst.overFrame      = *reinterpret_cast<const float*>(slotBase + addr::kOffAnimSlotOverFrame);
    dst.prevStep       = *reinterpret_cast<const float*>(slotBase + addr::kOffAnimSlotPrevStep);
    dst.weight         = *reinterpret_cast<const float*>(slotBase + addr::kOffAnimSlotWeight);
    dst.mFrame         = *reinterpret_cast<const float*>(slotBase + addr::kOffAnimSlotFrame);
    dst.mPrevFrame     = *reinterpret_cast<const float*>(slotBase + addr::kOffAnimSlotPrevFrame);
    dst.mFrameMax      = *reinterpret_cast<const float*>(slotBase + addr::kOffAnimSlotFrameMax);
    dst.mSpeed         = *reinterpret_cast<const float*>(slotBase + addr::kOffAnimSlotSpeed);
    dst.mEvalFrame     = *reinterpret_cast<const float*>(slotBase + addr::kOffAnimSlotEvalFrame);
    dst.mNextFrame     = *reinterpret_cast<const float*>(slotBase + addr::kOffAnimSlotNextFrame);
    const auto* pd     = reinterpret_cast<const float*>(slotBase + addr::kOffAnimSlotPosDelta);
    dst.posDelta[0]    = pd[0];
    dst.posDelta[1]    = pd[1];
    dst.posDelta[2]    = pd[2];
    const auto* pr     = reinterpret_cast<const float*>(slotBase + addr::kOffAnimSlotPrevRootPos);
    dst.prevRootPos[0] = pr[0];
    dst.prevRootPos[1] = pr[1];
    dst.prevRootPos[2] = pr[2];
}

void ReadSyncBlendRaw(std::uintptr_t sbBase, TasSyncBlendDiag& dst) noexcept {
    dst.flags    = *reinterpret_cast<const std::uint32_t*>(sbBase + addr::kOffSyncBlendFlags);
    dst.segLenA  = *reinterpret_cast<const float*>(sbBase + addr::kOffSyncBlendSegLenA);
    dst.segLenB  = *reinterpret_cast<const float*>(sbBase + addr::kOffSyncBlendSegLenB);
    dst.segCurA  = *reinterpret_cast<const float*>(sbBase + addr::kOffSyncBlendSegCurA);
    dst.segCurB  = *reinterpret_cast<const float*>(sbBase + addr::kOffSyncBlendSegCurB);
    dst.param    = *reinterpret_cast<const float*>(sbBase + addr::kOffSyncBlendParam);
    dst.normPrev = *reinterpret_cast<const float*>(sbBase + addr::kOffSyncBlendNormPrev);
    dst.normNext = *reinterpret_cast<const float*>(sbBase + addr::kOffSyncBlendNormNext);
    dst.idx0     = *reinterpret_cast<const std::uint32_t*>(sbBase + addr::kOffSyncBlendIdx0);
    dst.idx1     = *reinterpret_cast<const std::uint32_t*>(sbBase + addr::kOffSyncBlendIdx1);
    dst.idx2     = *reinterpret_cast<const std::uint32_t*>(sbBase + addr::kOffSyncBlendIdx2);
}

void ReadPlayerAnimDiagInnerSEH(std::uintptr_t exeBase,
                                std::uintptr_t exeEnd,
                                std::uintptr_t pl,
                                TasAnimDiag& out) noexcept {
    __try {
        out.hasDiag        |= 1U;
        out.mDeltaSec       = *reinterpret_cast<const float*>(pl + addr::kOffUnitDeltaTime);
        out.mDeltaFrame     = *reinterpret_cast<const float*>(pl + addr::kOffUnitDeltaFrame);
        out.lastMotId       = *reinterpret_cast<const std::uint32_t*>(pl + addr::kOffPlLastMotId);
        out.lastMotOvr      = *reinterpret_cast<const std::uint32_t*>(pl + addr::kOffPlLastMotOvr);
        out.slope           = *reinterpret_cast<const float*>(pl + addr::kOffPlSlopeAngle);
        const auto* ms      = reinterpret_cast<const float*>(pl + addr::kOffPlMotSpeedBase);
        out.motSpeed[0]     = ms[0];
        out.motSpeed[1]     = ms[1];
        out.motSpeed[2]     = ms[2];
        out.savedRunPhase   = *reinterpret_cast<const float*>(pl + addr::kOffPlSavedRunWalkPhase);

        const std::uintptr_t ctrl0 = pl + addr::kOffActionCtrlBase;
        out.ctrl0Flags = *reinterpret_cast<const std::uint64_t*>(ctrl0 + addr::kOffActCtrlFlags);
        std::int32_t st0 = 0, set0 = -1, id0 = -1;
        float t0 = 0.0f;
        const std::uintptr_t curAct0 = ReadCurrentActionPtr(ctrl0, st0, set0, id0, t0);
        if (IsAlignedPtr(curAct0)) {
            out.actSubMode  = *reinterpret_cast<const std::int32_t*>(curAct0 + addr::kOffActSubMode);
            out.actSubPhase = *reinterpret_cast<const std::int32_t*>(curAct0 + addr::kOffActSubPhase);
        }

        const std::uintptr_t ctrl1 = pl + addr::kOffActionCtrlBase + addr::kActionCtrlStride;
        out.bustSet = *reinterpret_cast<const std::int32_t*>(ctrl1 + addr::kOffActCtrlCurSet);
        out.bustId  = *reinterpret_cast<const std::int32_t*>(ctrl1 + addr::kOffActCtrlCurId);

        const std::uintptr_t animLayer = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffPlAnimLayer);
        if (IsAlignedPtr(animLayer) && IsValidVtableObj(animLayer, exeBase, exeEnd)) {
            out.hasDiag |= 2U;
            const auto* rm = reinterpret_cast<const float*>(animLayer + addr::kOffAnimLayerRootMoveDelta);
            out.rootMoveDelta[0] = rm[0];
            out.rootMoveDelta[1] = rm[1];
            out.rootMoveDelta[2] = rm[2];
            out.frameSkip        = *reinterpret_cast<const std::uint32_t*>(animLayer + addr::kOffAnimLayerFrameSkip);
            out.dtAccum          = *reinterpret_cast<const float*>(animLayer + addr::kOffAnimLayerDtAccum);

            const std::uintptr_t l0 = animLayer + addr::kOffAnimLayerArrayBase;
            out.l0ActFlags = *reinterpret_cast<const std::uint32_t*>(l0 + addr::kOffMotionLayerActFlags);
            out.l0OldFlags = *reinterpret_cast<const std::uint32_t*>(l0 + addr::kOffMotionLayerOldFlags);

            const std::uintptr_t tr = l0 + addr::kOffMotionLayerTransState;
            out.transFlags     = *reinterpret_cast<const std::uint32_t*>(tr + addr::kOffTransStateFlags);
            out.transDur       = *reinterpret_cast<const float*>(tr + addr::kOffTransStateDur);
            out.transElap      = *reinterpret_cast<const float*>(tr + addr::kOffTransStateElap);
            out.transWeight    = *reinterpret_cast<const float*>(tr + addr::kOffTransStateWeight);
            out.transSyncPhase = *reinterpret_cast<const float*>(tr + addr::kOffTransStateSyncPhase);
            out.transNewIdx    = *reinterpret_cast<const std::uint32_t*>(tr + addr::kOffTransStateNewIdx);
            out.transOldIdx    = *reinterpret_cast<const std::uint32_t*>(tr + addr::kOffTransStateOldIdx);

            ReadAnimSlotRaw(l0 + addr::kOffMotionLayerActSlots, out.actSlot[0]);
            ReadAnimSlotRaw(l0 + addr::kOffMotionLayerActSlots + addr::kAnimSlotStride, out.actSlot[1]);
            ReadAnimSlotRaw(l0 + addr::kOffMotionLayerOldSlots, out.oldSlot[0]);
            ReadAnimSlotRaw(l0 + addr::kOffMotionLayerOldSlots + addr::kAnimSlotStride, out.oldSlot[1]);
            ReadSyncBlendRaw(l0 + addr::kOffMotionLayerActSyncBlend, out.actSb);
            ReadSyncBlendRaw(l0 + addr::kOffMotionLayerOldSyncBlend, out.oldSb);
        }

        const std::uintptr_t animTree = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffPlAnimTree);
        if (IsAlignedPtr(animTree) && IsValidVtableObj(animTree, exeBase, exeEnd)) {
            out.hasDiag    |= 4U;
            out.atElap      = *reinterpret_cast<const float*>(animTree + addr::kOffAnimTreeElap0);
            out.atBlendDur  = *reinterpret_cast<const float*>(animTree + addr::kOffAnimTreeBlendDur0);
            const std::uintptr_t curSt = *reinterpret_cast<const std::uintptr_t*>(animTree + addr::kOffAnimTreeCurState0);
            if (IsAlignedPtr(curSt)) {
                out.atCurStateFlags = *reinterpret_cast<const std::uint32_t*>(curSt + addr::kOffAnimTreeStateFlags);
                out.atCurStateId    = *reinterpret_cast<const std::uint32_t*>(curSt + addr::kOffAnimTreeStateId) & 0x1FFU;
            }
            const std::uintptr_t oldSt = *reinterpret_cast<const std::uintptr_t*>(animTree + addr::kOffAnimTreeOldState0);
            if (IsAlignedPtr(oldSt)) {
                out.atOldStateFlags = *reinterpret_cast<const std::uint32_t*>(oldSt + addr::kOffAnimTreeStateFlags);
                out.atOldStateId    = *reinterpret_cast<const std::uint32_t*>(oldSt + addr::kOffAnimTreeStateId) & 0x1FFU;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

} // namespace

bool ReadPlayerAnimDiagSEH(std::uintptr_t exeBase,
                           std::uintptr_t exeEnd,
                           TasAnimDiag& out,
                           bool turboActive,
                           std::uint8_t ffMtThreads,
                           std::uint32_t f0DispState,
                           std::int32_t f0QuestTicks,
                           std::uint32_t f0WaitTicks) noexcept {
    std::memset(&out, 0, sizeof(out));
    out.bustSet      = -1;
    out.bustId       = -1;
    out.atCurStateId = 0xFFFFU;
    out.atOldStateId = 0xFFFFU;
    out.actSlot[0].motId = -1;
    out.actSlot[1].motId = -1;
    out.oldSlot[0].motId = -1;
    out.oldSlot[1].motId = -1;
    out.turboActive  = turboActive ? 1U : 0U;
    out.ffMtThreads  = ffMtThreads;
    out.f0DispState  = f0DispState;
    out.f0QuestTicks = f0QuestTicks;
    out.f0WaitTicks  = f0WaitTicks;

    if (!exeBase || exeEnd <= exeBase) return false;
    const std::uintptr_t pl = FindMainPlayerSEH(exeBase, exeEnd);
    if (!IsAlignedPtr(pl)) return false;

    ReadPlayerAnimDiagInnerSEH(exeBase, exeEnd, pl, out);
    return (out.hasDiag & 1U) != 0U;
}

std::uint32_t FormatAnimDiagDiff(const TasAnimDiag& expected,
                                 const TasAnimDiag& actual,
                                 char* outBuf,
                                 std::size_t outCap) noexcept {
    if (outBuf && outCap > 0U) outBuf[0] = '\0';

    auto fbits = [](float v) noexcept -> std::uint32_t {
        std::uint32_t u = 0U;
        std::memcpy(&u, &v, sizeof(u));
        return u;
    };
    auto slotDiff = [&](const TasAnimSlotDiag& a, const TasAnimSlotDiag& b) noexcept -> bool {
        return a.motId != b.motId ||
               a.state != b.state ||
               a.prevState != b.prevState ||
               a.flags != b.flags ||
               fbits(a.startFrame) != fbits(b.startFrame) ||
               fbits(a.overFrame) != fbits(b.overFrame) ||
               fbits(a.prevStep) != fbits(b.prevStep) ||
               fbits(a.weight) != fbits(b.weight) ||
               fbits(a.mFrame) != fbits(b.mFrame) ||
               fbits(a.mPrevFrame) != fbits(b.mPrevFrame) ||
               fbits(a.mFrameMax) != fbits(b.mFrameMax) ||
               fbits(a.mSpeed) != fbits(b.mSpeed) ||
               fbits(a.mEvalFrame) != fbits(b.mEvalFrame) ||
               fbits(a.mNextFrame) != fbits(b.mNextFrame) ||
               fbits(a.posDelta[0]) != fbits(b.posDelta[0]) ||
               fbits(a.posDelta[1]) != fbits(b.posDelta[1]) ||
               fbits(a.posDelta[2]) != fbits(b.posDelta[2]) ||
               fbits(a.prevRootPos[0]) != fbits(b.prevRootPos[0]) ||
               fbits(a.prevRootPos[1]) != fbits(b.prevRootPos[1]) ||
               fbits(a.prevRootPos[2]) != fbits(b.prevRootPos[2]);
    };
    auto sbDiff = [&](const TasSyncBlendDiag& a, const TasSyncBlendDiag& b) noexcept -> bool {
        return a.flags != b.flags ||
               fbits(a.segLenA) != fbits(b.segLenA) ||
               fbits(a.segLenB) != fbits(b.segLenB) ||
               fbits(a.segCurA) != fbits(b.segCurA) ||
               fbits(a.segCurB) != fbits(b.segCurB) ||
               fbits(a.param) != fbits(b.param) ||
               fbits(a.normPrev) != fbits(b.normPrev) ||
               fbits(a.normNext) != fbits(b.normNext) ||
               a.idx0 != b.idx0 || a.idx1 != b.idx1 || a.idx2 != b.idx2;
    };

    const bool dCtx   = (expected.turboActive != actual.turboActive) ||
                        (expected.ffMtThreads != actual.ffMtThreads) ||
                        (expected.f0DispState != actual.f0DispState) ||
                        (expected.f0QuestTicks != actual.f0QuestTicks) ||
                        (expected.f0WaitTicks != actual.f0WaitTicks);
    const bool dDt    = (fbits(expected.mDeltaSec) != fbits(actual.mDeltaSec)) ||
                        (fbits(expected.mDeltaFrame) != fbits(actual.mDeltaFrame)) ||
                        (fbits(expected.dtAccum) != fbits(actual.dtAccum)) ||
                        (expected.frameSkip != actual.frameSkip);
    const bool dPl    = (expected.lastMotId != actual.lastMotId) ||
                        (expected.lastMotOvr != actual.lastMotOvr) ||
                        (expected.bustSet != actual.bustSet) ||
                        (expected.bustId != actual.bustId) ||
                        (expected.actSubMode != actual.actSubMode) ||
                        (expected.actSubPhase != actual.actSubPhase) ||
                        (expected.ctrl0Flags != actual.ctrl0Flags) ||
                        (fbits(expected.slope) != fbits(actual.slope)) ||
                        (fbits(expected.motSpeed[0]) != fbits(actual.motSpeed[0])) ||
                        (fbits(expected.motSpeed[1]) != fbits(actual.motSpeed[1])) ||
                        (fbits(expected.motSpeed[2]) != fbits(actual.motSpeed[2])) ||
                        (fbits(expected.savedRunPhase) != fbits(actual.savedRunPhase));
    const bool dAt    = (expected.atCurStateId != actual.atCurStateId) ||
                        (expected.atCurStateFlags != actual.atCurStateFlags) ||
                        (expected.atOldStateId != actual.atOldStateId) ||
                        (expected.atOldStateFlags != actual.atOldStateFlags) ||
                        (fbits(expected.atElap) != fbits(actual.atElap)) ||
                        (fbits(expected.atBlendDur) != fbits(actual.atBlendDur));
    const bool dRoot  = (fbits(expected.rootMoveDelta[0]) != fbits(actual.rootMoveDelta[0])) ||
                        (fbits(expected.rootMoveDelta[1]) != fbits(actual.rootMoveDelta[1])) ||
                        (fbits(expected.rootMoveDelta[2]) != fbits(actual.rootMoveDelta[2])) ||
                        (expected.l0ActFlags != actual.l0ActFlags) ||
                        (expected.l0OldFlags != actual.l0OldFlags);
    const bool dTr    = (expected.transFlags != actual.transFlags) ||
                        (fbits(expected.transDur) != fbits(actual.transDur)) ||
                        (fbits(expected.transElap) != fbits(actual.transElap)) ||
                        (fbits(expected.transWeight) != fbits(actual.transWeight)) ||
                        (fbits(expected.transSyncPhase) != fbits(actual.transSyncPhase)) ||
                        (expected.transNewIdx != actual.transNewIdx) ||
                        (expected.transOldIdx != actual.transOldIdx);
    const bool dAct0  = slotDiff(expected.actSlot[0], actual.actSlot[0]);
    const bool dAct1  = slotDiff(expected.actSlot[1], actual.actSlot[1]);
    const bool dOld0  = slotDiff(expected.oldSlot[0], actual.oldSlot[0]);
    const bool dOld1  = slotDiff(expected.oldSlot[1], actual.oldSlot[1]);
    const bool dActSb = sbDiff(expected.actSb, actual.actSb);
    const bool dOldSb = sbDiff(expected.oldSb, actual.oldSb);

    std::uint32_t diffCount = 0U;
    char diffList[256]{};
    std::size_t dlOff = 0U;
    auto pushTag = [&](bool cond, const char* tag) noexcept {
        if (!cond) return;
        ++diffCount;
        const std::size_t avail = (dlOff + 1U < sizeof(diffList)) ? (sizeof(diffList) - 1U - dlOff) : 0U;
        if (avail == 0U) return;
        if (diffCount > 1U && avail > 1U) {
            diffList[dlOff++] = ',';
        }
        const std::size_t rem = (dlOff + 1U < sizeof(diffList)) ? (sizeof(diffList) - 1U - dlOff) : 0U;
        const std::size_t n = std::strlen(tag);
        const std::size_t cp = (n < rem) ? n : rem;
        if (cp > 0U) {
            std::memcpy(diffList + dlOff, tag, cp);
            dlOff += cp;
            diffList[dlOff] = '\0';
        }
    };

    pushTag(dCtx,   "ctx");
    pushTag(dDt,    "dt");
    pushTag(dPl,    "pl");
    pushTag(dAt,    "at");
    pushTag(dRoot,  "root");
    pushTag(dTr,    "trans");
    pushTag(dAct0,  "act0");
    pushTag(dAct1,  "act1");
    pushTag(dOld0,  "old0");
    pushTag(dOld1,  "old1");
    pushTag(dActSb, "actSb");
    pushTag(dOldSb, "oldSb");

    if (!outBuf || outCap == 0U) return diffCount;

    std::size_t off = 0U;
    auto emit = [&](const char* s) noexcept {
        if (!s || off + 1U >= outCap) return;
        const std::size_t avail = outCap - 1U - off;
        const std::size_t n = std::strlen(s);
        const std::size_t cp = (n < avail) ? n : avail;
        if (cp > 0U) {
            std::memcpy(outBuf + off, s, cp);
            off += cp;
            outBuf[off] = '\0';
        }
    };

    char tmp[640]{};
    std::snprintf(tmp, sizeof(tmp),
                  "DIFFS=[%s] has=0x%X/0x%X %sctx=(t=%u/%u mt=%u/%u disp=%u/%u qT=%d/%d wT=%u/%u)"
                  " %sdt=(accum=%.4f/%.4f skip=%u/%u)"
                  " %spl=(mot=0x%X/0x%X bust=%d:%d/%d:%d sub=%d:%d/%d:%d runPh=%.4f/%.4f)"
                  " %sat=(cur=0x%X/0x%X old=0x%X/0x%X elap=%.4f/%.4f dur=%.4f/%.4f)"
                  " %sroot=(%.4f,%.4f,%.4f->%.4f,%.4f,%.4f flg=0x%X:0x%X/0x%X:0x%X)"
                  " %str=(flg=0x%X/0x%X elap=%.4f/%.4f dur=%.4f/%.4f w=%.4f/%.4f ph=%.4f/%.4f idx=%u:%u/%u:%u)",
                  (diffCount > 0U) ? diffList : "NONE",
                  static_cast<unsigned>(expected.hasDiag), static_cast<unsigned>(actual.hasDiag),
                  dCtx ? "*" : "",
                  static_cast<unsigned>(expected.turboActive), static_cast<unsigned>(actual.turboActive),
                  static_cast<unsigned>(expected.ffMtThreads), static_cast<unsigned>(actual.ffMtThreads),
                  expected.f0DispState, actual.f0DispState,
                  expected.f0QuestTicks, actual.f0QuestTicks,
                  expected.f0WaitTicks, actual.f0WaitTicks,
                  dDt ? "*" : "",
                  static_cast<double>(expected.dtAccum), static_cast<double>(actual.dtAccum),
                  expected.frameSkip, actual.frameSkip,
                  dPl ? "*" : "",
                  expected.lastMotId, actual.lastMotId,
                  expected.bustSet, expected.bustId, actual.bustSet, actual.bustId,
                  expected.actSubMode, expected.actSubPhase, actual.actSubMode, actual.actSubPhase,
                  static_cast<double>(expected.savedRunPhase), static_cast<double>(actual.savedRunPhase),
                  dAt ? "*" : "",
                  expected.atCurStateId, actual.atCurStateId,
                  expected.atOldStateId, actual.atOldStateId,
                  static_cast<double>(expected.atElap), static_cast<double>(actual.atElap),
                  static_cast<double>(expected.atBlendDur), static_cast<double>(actual.atBlendDur),
                  dRoot ? "*" : "",
                  static_cast<double>(expected.rootMoveDelta[0]), static_cast<double>(expected.rootMoveDelta[1]), static_cast<double>(expected.rootMoveDelta[2]),
                  static_cast<double>(actual.rootMoveDelta[0]), static_cast<double>(actual.rootMoveDelta[1]), static_cast<double>(actual.rootMoveDelta[2]),
                  expected.l0ActFlags, expected.l0OldFlags, actual.l0ActFlags, actual.l0OldFlags,
                  dTr ? "*" : "",
                  expected.transFlags, actual.transFlags,
                  static_cast<double>(expected.transElap), static_cast<double>(actual.transElap),
                  static_cast<double>(expected.transDur), static_cast<double>(actual.transDur),
                  static_cast<double>(expected.transWeight), static_cast<double>(actual.transWeight),
                  static_cast<double>(expected.transSyncPhase), static_cast<double>(actual.transSyncPhase),
                  expected.transNewIdx, expected.transOldIdx, actual.transNewIdx, actual.transOldIdx);
    emit(tmp);

    auto emitSlot = [&](const char* name, bool diff, const TasAnimSlotDiag& a, const TasAnimSlotDiag& b) noexcept {
        if (diff) {
            std::snprintf(tmp, sizeof(tmp),
                          " *%s=(id=0x%04X->0x%04X st=0x%X:%X->0x%X:%X flg=0x%llX->0x%llX"
                          " sf=%.4f->%.4f ov=%.4f(0x%08X)->%.4f(0x%08X) ps=%.4f->%.4f"
                          " f=%.4f(0x%08X)->%.4f(0x%08X) pf=%.4f->%.4f max=%.1f->%.1f"
                          " w=%.4f->%.4f ev=%.4f->%.4f nx=%.4f->%.4f"
                          " pd=(%.3f,%.3f,%.3f)->(%.3f,%.3f,%.3f))",
                          name,
                          static_cast<unsigned>(static_cast<std::uint16_t>(a.motId)),
                          static_cast<unsigned>(static_cast<std::uint16_t>(b.motId)),
                          static_cast<unsigned>(a.state), static_cast<unsigned>(a.prevState),
                          static_cast<unsigned>(b.state), static_cast<unsigned>(b.prevState),
                          static_cast<unsigned long long>(a.flags), static_cast<unsigned long long>(b.flags),
                          static_cast<double>(a.startFrame), static_cast<double>(b.startFrame),
                          static_cast<double>(a.overFrame), fbits(a.overFrame),
                          static_cast<double>(b.overFrame), fbits(b.overFrame),
                          static_cast<double>(a.prevStep), static_cast<double>(b.prevStep),
                          static_cast<double>(a.mFrame), fbits(a.mFrame),
                          static_cast<double>(b.mFrame), fbits(b.mFrame),
                          static_cast<double>(a.mPrevFrame), static_cast<double>(b.mPrevFrame),
                          static_cast<double>(a.mFrameMax), static_cast<double>(b.mFrameMax),
                          static_cast<double>(a.weight), static_cast<double>(b.weight),
                          static_cast<double>(a.mEvalFrame), static_cast<double>(b.mEvalFrame),
                          static_cast<double>(a.mNextFrame), static_cast<double>(b.mNextFrame),
                          static_cast<double>(a.posDelta[0]), static_cast<double>(a.posDelta[1]), static_cast<double>(a.posDelta[2]),
                          static_cast<double>(b.posDelta[0]), static_cast<double>(b.posDelta[1]), static_cast<double>(b.posDelta[2]));
        } else {
            std::snprintf(tmp, sizeof(tmp),
                          " %s=(id=0x%04X st=0x%X:%X flg=0x%llX sf=%.4f ov=%.4f(0x%08X) ps=%.4f f=%.4f/%.1f w=%.4f)",
                          name,
                          static_cast<unsigned>(static_cast<std::uint16_t>(a.motId)),
                          static_cast<unsigned>(a.state), static_cast<unsigned>(a.prevState),
                          static_cast<unsigned long long>(a.flags),
                          static_cast<double>(a.startFrame),
                          static_cast<double>(a.overFrame), fbits(a.overFrame),
                          static_cast<double>(a.prevStep),
                          static_cast<double>(a.mFrame), static_cast<double>(a.mFrameMax),
                          static_cast<double>(a.weight));
        }
        emit(tmp);
    };

    emitSlot("act0", dAct0, expected.actSlot[0], actual.actSlot[0]);
    emitSlot("act1", dAct1, expected.actSlot[1], actual.actSlot[1]);
    emitSlot("old0", dOld0, expected.oldSlot[0], actual.oldSlot[0]);
    emitSlot("old1", dOld1, expected.oldSlot[1], actual.oldSlot[1]);

    auto emitSb = [&](const char* name, bool diff, const TasSyncBlendDiag& a, const TasSyncBlendDiag& b) noexcept {
        if (diff) {
            std::snprintf(tmp, sizeof(tmp),
                          " *%s=(flg=0x%X->0x%X curA=%.4f/%.4f->%.4f/%.4f p=%.4f->%.4f np=%.4f->%.4f nn=%.4f->%.4f idx=%u,%u,%u->%u,%u,%u)",
                          name, a.flags, b.flags,
                          static_cast<double>(a.segCurA), static_cast<double>(a.segLenA),
                          static_cast<double>(b.segCurA), static_cast<double>(b.segLenA),
                          static_cast<double>(a.param), static_cast<double>(b.param),
                          static_cast<double>(a.normPrev), static_cast<double>(b.normPrev),
                          static_cast<double>(a.normNext), static_cast<double>(b.normNext),
                          a.idx0, a.idx1, a.idx2, b.idx0, b.idx1, b.idx2);
        } else {
            std::snprintf(tmp, sizeof(tmp),
                          " %s=(flg=0x%X curA=%.4f/%.4f p=%.4f nn=%.4f idx=%u,%u,%u)",
                          name, a.flags,
                          static_cast<double>(a.segCurA), static_cast<double>(a.segLenA),
                          static_cast<double>(a.param), static_cast<double>(a.normNext),
                          a.idx0, a.idx1, a.idx2);
        }
        emit(tmp);
    };

    emitSb("actSb", dActSb, expected.actSb, actual.actSb);
    emitSb("oldSb", dOldSb, expected.oldSb, actual.oldSb);

    return diffCount;
}

#if TAS_DEV_TOOLS

namespace {

struct Phase0ProbePod {
    bool         hasDegToRad     = false;
    float        degToRad        = 0.0f;
    bool         hasFloat100     = false;
    float        float100        = 0.0f;

    bool         hasWp00Param    = false;
    float        wpThresh[5][4]{};
    float        wpCap[5]{};
    std::uint8_t wpFlag[5]{};

    bool         hasPlayer       = false;
    std::int32_t plActSet        = -1;
    std::int32_t plActId         = -1;
    float        plActTime       = 0.0f;
    std::int32_t gsChargeLv      = 0;
    float        gsChargeTimer   = 0.0f;
    std::int32_t gsChargeType    = -1;
    std::uint32_t miFlags[2][8]{};

    bool         hasEm013Unq     = false;
    float        em013P1P2Raw    = 0.0f;
    float        em013P1P2Pct    = 0.0f;
    float        emCurHp         = 0.0f;
    float        emMaxHp         = 0.0f;
    std::int32_t emPhase         = -1;
    std::int32_t emHeadBreakCnt  = 0;
};

void CollectPhase0ProbePodSEH(std::uintptr_t exeBase,
                              std::uintptr_t exeEnd,
                              Phase0ProbePod& out) noexcept {
    __try {
        if (exeBase != 0U && (exeBase + addr::kRvaConstDegToRad + 4U) <= exeEnd) {
            out.degToRad    = *reinterpret_cast<const float*>(exeBase + addr::kRvaConstDegToRad);
            out.hasDegToRad = true;
        }
        if (exeBase != 0U && (exeBase + addr::kRvaConstFloat100 + 4U) <= exeEnd) {
            out.float100    = *reinterpret_cast<const float*>(exeBase + addr::kRvaConstFloat100);
            out.hasFloat100 = true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }

    const std::uintptr_t pl = FindMainPlayerSEH(exeBase, exeEnd);
    if (IsAlignedPtr(pl)) {
        __try {
            out.hasPlayer = true;
            std::int32_t st = 0;
            (void)ReadCurrentActionPtr(pl + addr::kOffActionCtrlBase, st, out.plActSet, out.plActId, out.plActTime);

            const std::uintptr_t wp = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffPlWeapon);
            if (IsAlignedPtr(wp)) {
                out.gsChargeLv    = *reinterpret_cast<const std::int32_t*>(wp + addr::kOffWp00ChargeLevel);
                out.gsChargeTimer = *reinterpret_cast<const float*>(wp + addr::kOffWp00ChargeTimer);
                out.gsChargeType  = *reinterpret_cast<const std::int32_t*>(wp + addr::kOffWp00ChargeType);
            }

            const std::uintptr_t param = *reinterpret_cast<const std::uintptr_t*>(pl + kOffPlWp00Param);
            if (IsAlignedPtr(param)) {
                for (int r = 0; r < 5; ++r) {
                    const std::uintptr_t rowPtr = param + kOffWp00ParamThreshBase + static_cast<std::size_t>(r) * 0x10U;
                    for (int c = 0; c < 4; ++c) {
                        out.wpThresh[r][c] = *reinterpret_cast<const float*>(rowPtr + static_cast<std::size_t>(c) * 4U);
                    }
                    out.wpCap[r]  = *reinterpret_cast<const float*>(param + kOffWp00ParamCapBase + static_cast<std::size_t>(r) * 4U);
                    out.wpFlag[r] = *reinterpret_cast<const std::uint8_t*>(param + kOffWp00ParamFlagBase + static_cast<std::size_t>(r));
                }
                out.hasWp00Param = true;
            }

            const std::uintptr_t miBase = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffPlMotionInput);
            if (IsAlignedPtr(miBase)) {
                for (int slot = 0; slot < 2; ++slot) {
                    const std::uintptr_t p = miBase + static_cast<std::size_t>(slot) * addr::kPlMotionInputStride + 0x08U;
                    for (int w = 0; w < 8; ++w) {
                        out.miFlags[slot][w] = *reinterpret_cast<const std::uint32_t*>(p + static_cast<std::size_t>(w) * 4U);
                    }
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }

    const std::uintptr_t em = FindFatalisSEH(exeBase, exeEnd);
    if (IsAlignedPtr(em)) {
        __try {
            const std::uintptr_t hpMgr = *reinterpret_cast<const std::uintptr_t*>(em + addr::kOffEmHealthMgr);
            if (IsAlignedPtr(hpMgr)) {
                out.emMaxHp = *reinterpret_cast<const float*>(hpMgr + addr::kOffHealthMax);
                out.emCurHp = *reinterpret_cast<const float*>(hpMgr + addr::kOffHealthCur);
            }
            out.emPhase        = *reinterpret_cast<const std::int32_t*>(em + addr::kOffEm013PhaseState);
            out.emHeadBreakCnt = *reinterpret_cast<const std::int32_t*>(em + addr::kOffEmHeadBreakCount);

            const std::uintptr_t holder = *reinterpret_cast<const std::uintptr_t*>(em + kOffEmParamHolder);
            if (IsAlignedPtr(holder)) {
                const std::uintptr_t dttUnq = *reinterpret_cast<const std::uintptr_t*>(holder + kOffHolderDttUnq);
                if (IsAlignedPtr(dttUnq)) {
                    const std::uintptr_t unq013 = *reinterpret_cast<const std::uintptr_t*>(dttUnq + kOffDttUnqEm013);
                    if (IsAlignedPtr(unq013)) {
                        out.em013P1P2Raw = *reinterpret_cast<const float*>(unq013 + kOffEm013UnqP1P2Thresh);
                        out.em013P1P2Pct = out.em013P1P2Raw * (out.hasFloat100 ? out.float100 : 100.0f);
                        out.hasEm013Unq  = true;
                    }
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
}

} // namespace

bool DumpPhase0ProbeSEH(std::uintptr_t exeBase,
                        std::uintptr_t exeEnd,
                        char* outBuf,
                        std::size_t outCap) noexcept {
    if (!outBuf || outCap == 0U) return false;
    outBuf[0] = '\0';

    Phase0ProbePod pod{};
    CollectPhase0ProbePodSEH(exeBase, exeEnd, pod);

    std::size_t off = 0U;
    auto emit = [&](const char* line) {
        if (off + 1U >= outCap) return;
        const std::size_t n = std::strlen(line);
        const std::size_t avail = outCap - 1U - off;
        const std::size_t copyLen = (n < avail) ? n : avail;
        if (copyLen > 0U) {
            std::memcpy(outBuf + off, line, copyLen);
            off += copyLen;
            outBuf[off] = '\0';
        }
    };

    char tmp[320]{};
    // 1. `.rdata` constants (`FLOAT_142f0ff30` & `FLOAT_142f16ec4`)
    std::snprintf(tmp, sizeof(tmp),
                  "[Phase0Probe] rdata: FLOAT_142f0ff30=%s(%.9f) FLOAT_142f16ec4=%s(%.4f)\n",
                  pod.hasDegToRad ? "OK" : "N/A", pod.degToRad,
                  pod.hasFloat100 ? "OK" : "N/A", pod.float100);
    emit(tmp);

    // 2. `cWp00Param` Lv1-3 charge thresholds (`*(uPlayer+0x7810)+0x800..+0x868`)
    if (pod.hasWp00Param) {
        std::snprintf(tmp, sizeof(tmp),
                      "  cWp00Param (uWp00 lv=%d timer=%.3f type=%d):\n",
                      pod.gsChargeLv, pod.gsChargeTimer, pod.gsChargeType);
        emit(tmp);
        for (int r = 0; r < 5; ++r) {
            std::snprintf(tmp, sizeof(tmp),
                          "    row[%d]: thresh=[%.3f, %.3f, %.3f, %.3f] cap=%.3f flag=%u\n",
                          r, pod.wpThresh[r][0], pod.wpThresh[r][1], pod.wpThresh[r][2], pod.wpThresh[r][3],
                          pod.wpCap[r], static_cast<unsigned>(pod.wpFlag[r]));
            emit(tmp);
        }
    } else {
        emit("  cWp00Param: N/A (not in scene or non-GS)\n");
    }

    // 3. `PlMotionInput` GS derive bits
    if (pod.hasPlayer) {
        std::snprintf(tmp, sizeof(tmp),
                      "  PlMotionInput (plAct=%d:%d t=%.3f):",
                      pod.plActSet, pod.plActId, pod.plActTime);
        emit(tmp);
        bool anySet = false;
        for (int slot = 0; slot < 2; ++slot) {
            for (int w = 0; w < 8; ++w) {
                const std::uint32_t bits = pod.miFlags[slot][w];
                if (bits == 0U) continue;
                for (int b = 0; b < 32; ++b) {
                    if (((bits >> b) & 1U) != 0U) {
                        std::snprintf(tmp, sizeof(tmp), " s%d:%d", slot, w * 32 + b);
                        emit(tmp);
                        anySet = true;
                    }
                }
            }
        }
        emit(anySet ? "\n" : " <none>\n");
    } else {
        emit("  PlMotionInput: N/A\n");
    }

    // 4. `cEmUniqueEm013 + 0xC8`
    if (pod.hasEm013Unq) {
        std::snprintf(tmp, sizeof(tmp),
                      "  cEmUniqueEm013+0xC8: raw=%.6f scaledPct=%.3f%% (emHp=%.1f/%.1f phase=%d headBrk=%d)\n",
                      pod.em013P1P2Raw, pod.em013P1P2Pct,
                      pod.emCurHp, pod.emMaxHp, pod.emPhase, pod.emHeadBreakCnt);
        emit(tmp);
    } else {
        emit("  cEmUniqueEm013+0xC8: N/A (Fatalis not spawned)\n");
    }

    return pod.hasDegToRad || pod.hasPlayer || pod.hasEm013Unq;
}

#endif // TAS_DEV_TOOLS

} // namespace tas
