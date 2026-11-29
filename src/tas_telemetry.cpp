#include "tas_telemetry.h"
#include "tas_addresses.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace tas {
namespace {

// ---- Telemetry-Specific Verified 15.23 Offsets (extending `tas::addr`) ----
constexpr std::size_t kOffVpVisible             = 0x0070U; // uint8_t on sCamera viewport
constexpr std::size_t kOffActCtrlState          = 0x00A8U; // int32_t mCharacterState
constexpr std::size_t kOffPlWp00Param           = 0x7810U; // cWp00Param* on uPlayer (0x14211CAA0)
constexpr std::size_t kOffWp00ParamThreshBase   = 0x0800U; // float[5][4] (5 charge types x 4 floats)
constexpr std::size_t kOffWp00ParamCapBase      = 0x0850U; // float[5]
constexpr std::size_t kOffWp00ParamFlagBase     = 0x0864U; // uint8_t[5]
constexpr std::size_t kOffPlGuardFlagsLatch     = 0x897CU;
constexpr std::size_t kOffPlCounterFlagsLatch   = 0x8980U;
constexpr std::size_t kOffAiEmParent            = 0x0138U; // uEnemy* (uAiEm::getParent @ 0x140A16D00)
constexpr std::size_t kOffEmParamHolder         = 0x89E0U; // holder* on uEnemy (0x141CB7710)
constexpr std::size_t kOffHolderScarRes         = 0x0108U; // rEmOffset* on holder
constexpr std::size_t kOffHolderDttUnq          = 0x0148U; // dttUnq* on holder (0x141CB7710)
constexpr std::size_t kOffDttUnqEm013           = 0x00B8U; // cEmUniqueEm013* (0x1404A81F0)
constexpr std::size_t kOffEm013UnqP1P2Thresh    = 0x00C8U; // float P1->P2 nova threshold (0x1404A8200)
constexpr std::size_t kOffVftGetDti             = 0x0020U; // vft[4] -> MtDTI* getDti()
constexpr std::size_t kOffDtiName               = 0x0008U; // const char*
constexpr std::size_t kOffDtiParent             = 0x0020U; // MtDTI*

// cEmScar sub-offsets (relative to em + kOffEmScarBase == 0x1C450)
constexpr std::size_t kOffScarEntries           = 0x0008U; // 16 wound entries (stride 0x40)
constexpr std::size_t kScarEntryStride          = 0x0040U;
constexpr std::size_t kOffScarTimer1Elapsed     = 0x0008U; // float cTimer1 elapsed
constexpr std::size_t kOffScarTimer1Dur         = 0x000CU; // float cTimer1 duration
constexpr std::size_t kOffScarTimer2Elapsed     = 0x0020U; // float cTimer2 fade elapsed
constexpr std::size_t kOffScarTimer2Dur         = 0x0024U; // float cTimer2 fade duration
constexpr std::size_t kOffScarEntryPartIdx      = 0x0030U; // int32_t scarPartIdx (-1 = inactive)
constexpr std::size_t kOffScarRingIndices       = 0x0408U; // uint32_t[16]
constexpr std::size_t kOffScarRingHead          = 0x0448U; // uint64_t
constexpr std::size_t kOffScarRingCount         = 0x0450U; // uint64_t (0..16)
constexpr std::size_t kOffScarDefaultDur        = 0x04A0U; // float (180.0f)

// rEmOffset scar axis mapping (holder + 0x108)
constexpr std::size_t kOffScarResCount          = 0x0350U; // uint32_t
constexpr std::size_t kOffScarResArray          = 0x0360U; // cJointConstAxisData**
constexpr std::size_t kOffScarAxisBaseArr       = 0x0068U; // int32_t mBaseDmgGroup[k] @ +0x68 + k*0x10
constexpr std::size_t kScarAxisPairStride       = 0x0010U;
constexpr std::uint32_t kScarAxisPairMax        = 8U;

// cGeom -> cCollGeom* (`debug_hitbox/src/mhw_addresses.h:500`: cGeom+0x08 -> cCollGeom+0x10 mJnt0)
constexpr std::size_t kOffCGeomSrcCollGeom      = 0x0008U;
constexpr std::size_t kOffCollGeomJnt0          = 0x0010U;

// O(1) vtable-validated cpStaminaController cache (per-thread so Render & Sim threads never race)
thread_local std::uintptr_t g_cachedStamPl   = 0U;
thread_local std::uintptr_t g_cachedStamComp = 0U;
thread_local std::uintptr_t g_cachedStamVft  = 0U;

inline bool IsCanonicalPtr(std::uintptr_t p) noexcept {
    return p >= 0x100000ULL && p <= 0x00007FFFFFFF0000ULL;
}

inline bool IsAlignedPtr(std::uintptr_t p) noexcept {
    return IsCanonicalPtr(p) && ((p & 0x7ULL) == 0ULL);
}

inline bool IsValidVtableObj(std::uintptr_t obj, std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    if (!IsAlignedPtr(obj)) return false;
    if (exeEnd < exeBase || (exeEnd - exeBase) < 0x28U) return false;
    const std::uintptr_t vft = *reinterpret_cast<const std::uintptr_t*>(obj);
    return vft >= exeBase && vft <= (exeEnd - 0x28U) && ((vft & 0x7ULL) == 0ULL);
}

std::uintptr_t GetObjectDtiFast(std::uintptr_t obj, std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    if (!IsValidVtableObj(obj, exeBase, exeEnd)) return 0U;
    const std::uintptr_t vft = *reinterpret_cast<const std::uintptr_t*>(obj);
    const std::uintptr_t fnGetDti = *reinterpret_cast<const std::uintptr_t*>(vft + kOffVftGetDti);
    if (exeEnd < exeBase || (exeEnd - exeBase) < 8U || fnGetDti < exeBase || fnGetDti > (exeEnd - 8U)) return 0U;
    const auto* code = reinterpret_cast<const std::uint8_t*>(fnGetDti);
    // `lea rax, [rip + disp32]; ret`
    if (code[0] == 0x48U && code[1] == 0x8DU && code[2] == 0x05U && code[7] == 0xC3U) {
        std::int32_t disp = 0;
        std::memcpy(&disp, code + 3, 4);
        const std::uintptr_t dti = static_cast<std::uintptr_t>(
            static_cast<std::intptr_t>(fnGetDti + 7U) + disp);
        if ((exeEnd - exeBase) >= 0x38U && dti >= exeBase && dti <= (exeEnd - 0x38U)) return dti;
    }
    return 0U;
}

const char* GetObjectDtiNameFast(std::uintptr_t obj, std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    const std::uintptr_t dti = GetObjectDtiFast(obj, exeBase, exeEnd);
    if (!IsAlignedPtr(dti)) return nullptr;
    const char* name = *reinterpret_cast<const char* const*>(dti + kOffDtiName);
    if (!name || !IsCanonicalPtr(reinterpret_cast<std::uintptr_t>(name))) return nullptr;
    return name;
}

bool ObjectHasDtiName(std::uintptr_t obj,
                      std::uintptr_t exeBase,
                      std::uintptr_t exeEnd,
                      const char* targetName) noexcept {
    std::uintptr_t curDti = GetObjectDtiFast(obj, exeBase, exeEnd);
    for (int depth = 0; depth < 8 && IsAlignedPtr(curDti); ++depth) {
        const char* name = *reinterpret_cast<const char* const*>(curDti + kOffDtiName);
        if (name && IsCanonicalPtr(reinterpret_cast<std::uintptr_t>(name))) {
            if (std::strcmp(name, targetName) == 0) return true;
        }
        curDti = *reinterpret_cast<const std::uintptr_t*>(curDti + kOffDtiParent);
    }
    return false;
}

std::uintptr_t ReadCurrentActionPtr(std::uintptr_t actCtrlBase,
                                    std::int32_t& outState,
                                    std::int32_t& outSet,
                                    std::int32_t& outId,
                                    float& outTime) noexcept {
    outState = *reinterpret_cast<const std::int32_t*>(actCtrlBase + kOffActCtrlState);
    outSet   = *reinterpret_cast<const std::int32_t*>(actCtrlBase + addr::kOffActCtrlCurSet);
    outId    = *reinterpret_cast<const std::int32_t*>(actCtrlBase + addr::kOffActCtrlCurId);
    outTime  = 0.0f;
    if (outSet < 0 || outSet >= 16 || outId < 0 || outId >= 4096) return 0U;

    const std::uintptr_t setArr = *reinterpret_cast<const std::uintptr_t*>(
        actCtrlBase + addr::kOffActCtrlTableBase + static_cast<std::size_t>(outSet) * 16U);
    if (!IsAlignedPtr(setArr)) return 0U;

    const std::uintptr_t curAct = *reinterpret_cast<const std::uintptr_t*>(
        setArr + static_cast<std::size_t>(outId) * 8U);
    if (!IsAlignedPtr(curAct)) return 0U;

    outTime = *reinterpret_cast<const float*>(curAct + addr::kOffActionBaseTime);
    return curAct;
}

std::uintptr_t FindStaminaComponentFast(std::uintptr_t pl,
                                        std::uintptr_t exeBase,
                                        std::uintptr_t exeEnd) noexcept {
    if (!IsAlignedPtr(pl)) return 0U;
    if (pl == g_cachedStamPl &&
        IsAlignedPtr(g_cachedStamComp) &&
        *reinterpret_cast<const std::uintptr_t*>(g_cachedStamComp) == g_cachedStamVft) {
        return g_cachedStamComp;
    }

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
    return 0U;
}

inline std::uint32_t Fnv1aUpdate(std::uint32_t h, const void* data, std::size_t len) noexcept {
    const auto* p = static_cast<const std::uint8_t*>(data);
    for (std::size_t i = 0U; i < len; ++i) {
        h ^= static_cast<std::uint32_t>(p[i]);
        h *= 16777619U;
    }
    return h;
}

inline std::uint16_t Quantize100(float val) noexcept {
    if (!(val > 0.0f)) return 0U;
    const float scaled = val * 100.0f;
    if (scaled >= 65535.0f) return 65535U;
    return static_cast<std::uint16_t>(scaled + 0.5f);
}

inline bool FloatBitsEqual(float a, float b) noexcept {
    // Normalize -0.0f == +0.0f while remaining exact for all finite/NaN values
    if (a == 0.0f && b == 0.0f) return true;
    std::uint32_t ua = 0U, ub = 0U;
    std::memcpy(&ua, &a, 4U);
    std::memcpy(&ub, &b, 4U);
    return ua == ub;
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

        // Greatsword uWp00
        const std::uintptr_t wp = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffPlWeapon);
        if (IsAlignedPtr(wp)) {
            out.uWpPtr          = wp;
            out.plSharpness     = *reinterpret_cast<const std::int32_t*>(wp + addr::kOffWpSharpness);
            const char* wpName  = GetObjectDtiNameFast(wp, exeBase, exeEnd);
            const bool isGs     = (wpName == nullptr) || (std::strstr(wpName, "uWp00") != nullptr);
            if (isGs) {
                out.hasGsWeapon      = 1U;
                out.gsChargeTimer    = *reinterpret_cast<const float*>(wp + addr::kOffWp00ChargeTimer);
                out.gsOverchargeTime = *reinterpret_cast<const float*>(wp + addr::kOffWp00OverchargeTime);
                out.gsChargeLevel    = *reinterpret_cast<const std::int32_t*>(wp + addr::kOffWp00ChargeLevel);
                out.gsChargeType     = *reinterpret_cast<const std::int32_t*>(wp + addr::kOffWp00ChargeType);
                out.gsAuraLevel      = *reinterpret_cast<const std::int32_t*>(wp + addr::kOffWp00AuraState);
                out.gsTcsExFlag      = *reinterpret_cast<const std::uint8_t*>(wp + addr::kOffWp00TcsExFlag);
            }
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

void ReadFatalisHeadBoneAndAngle(std::uintptr_t em, TasTelemetrySnapshot& out) noexcept {
    out.emHeadJointId = -1;
    const std::uintptr_t coll = *reinterpret_cast<const std::uintptr_t*>(em + addr::kOffModelPrimaryColl);
    if (!IsAlignedPtr(coll)) return;

    const std::uint32_t nodeCount = *reinterpret_cast<const std::uint32_t*>(coll + addr::kOffObjCollNodeCount);
    const std::uintptr_t nodeArr  = *reinterpret_cast<const std::uintptr_t*>(coll + addr::kOffObjCollNodeArray);
    if (!IsAlignedPtr(nodeArr) || nodeCount == 0U) return;
    const std::uint32_t clampedNodes = (nodeCount > 256U) ? 256U : nodeCount;

    std::int32_t foundJnt = -1;
    for (std::uint32_t i = 0U; i < clampedNodes && foundJnt < 0; ++i) {
        const std::uintptr_t node = *reinterpret_cast<const std::uintptr_t*>(nodeArr + static_cast<std::size_t>(i) * 8U);
        if (!IsAlignedPtr(node)) continue;
        if (*reinterpret_cast<const std::uint8_t*>(node + addr::kOffCNodeDestroyReq) != 0U) continue;
        if (*reinterpret_cast<const std::uintptr_t*>(node + addr::kOffCNodeAttackParam) != 0U) continue; // hurtboxes only

        const std::uintptr_t resNode = *reinterpret_cast<const std::uintptr_t*>(node + addr::kOffCNodeResCollNode);
        if (!IsAlignedPtr(resNode)) continue;
        const std::int32_t baseGrp = *reinterpret_cast<const std::int32_t*>(resNode + addr::kOffCollNodeEmPartIdx);
        if (baseGrp != 0) continue; // baseGrp == 0 is Fatalis Head

        const std::uint32_t geomCnt = *reinterpret_cast<const std::uint32_t*>(node + addr::kOffCNodeGeomCount);
        const std::uintptr_t geomArr = *reinterpret_cast<const std::uintptr_t*>(node + addr::kOffCNodeGeomArray);
        if (!IsAlignedPtr(geomArr) || geomCnt == 0U) continue;
        const std::uint32_t clampedGeoms = (geomCnt > 32U) ? 32U : geomCnt;

        for (std::uint32_t g = 0U; g < clampedGeoms; ++g) {
            const std::uintptr_t geom = *reinterpret_cast<const std::uintptr_t*>(geomArr + static_cast<std::size_t>(g) * 8U);
            if (!IsAlignedPtr(geom)) continue;
            const std::uintptr_t srcCollGeom = *reinterpret_cast<const std::uintptr_t*>(geom + kOffCGeomSrcCollGeom);
            if (!IsAlignedPtr(srcCollGeom)) continue;
            const std::int16_t jnt0 = *reinterpret_cast<const std::int16_t*>(srcCollGeom + kOffCollGeomJnt0);
            if (jnt0 >= 0) {
                foundJnt = static_cast<std::int32_t>(jnt0);
                break;
            }
        }
    }

    if (foundJnt < 0) return;

    const std::uintptr_t jntMap = *reinterpret_cast<const std::uintptr_t*>(em + addr::kOffModelJointMap);
    const std::uintptr_t jntArr = *reinterpret_cast<const std::uintptr_t*>(em + addr::kOffModelJointArray);
    if (!IsCanonicalPtr(jntMap) || !IsAlignedPtr(jntArr)) return;

    const std::uint8_t mappedIdx = *reinterpret_cast<const std::uint8_t*>(
        jntMap + static_cast<std::size_t>(foundJnt & 0x1FF));
    if (mappedIdx == 0xFFU) return;

    const std::uintptr_t jointPtr = jntArr + static_cast<std::size_t>(mappedIdx) * addr::kJointStride;
    std::memcpy(out.emHeadPos, reinterpret_cast<const void*>(jointPtr + addr::kOffJointWorldPos), 12U);
    out.emHeadJointId = foundJnt;
    out.hasHeadBone   = 1U;

    if (out.hasPlayer != 0U) {
        const float dx = out.emHeadPos[0] - out.plPos[0];
        const float dy = out.emHeadPos[1] - out.plPos[1];
        const float dz = out.emHeadPos[2] - out.plPos[2];
        out.headDeltaY   = dy;
        out.distToHeadXZ = std::sqrt(dx * dx + dz * dz);
        out.distToHead3D = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (out.distToHeadXZ > 1e-4f) {
            const float fx = out.plForward[0];
            const float fz = out.plForward[2];
            const float dot   = fx * dx + fz * dz;
            const float cross = fx * dz - fz * dx;
            out.headYawOffsetRad = std::atan2(cross, dot);
        }
    }
}

bool IsLargeMonsterSEH(std::uintptr_t exeBase,
                       std::uintptr_t exeEnd,
                       std::uintptr_t em,
                       std::uint32_t emId) noexcept {
    if (emId == addr::kMonsterIdFatalis) return true;

    // Authoritative 15.23 `Monster::isLargeMonster @ 0x14139FD10` table (`exeBase + 0x03255990`):
    //   1 = Large Monster, 2 = Elder Dragon, 0 = Small Monster.
    // Validate table presence via Fatalis (`0x65` -> 2) so offline tests with unmapped/zeroed `.rdata`
    // cleanly fall back to checking active `cEmDamageCheck` parts & HP.
    if (exeBase != 0U &&
        (exeBase + addr::kRvaMonsterClassTable + static_cast<std::size_t>(addr::kMonsterClassTableCount) * 4U) <= exeEnd) {
        bool tableValid = false;
        bool isLarge    = false;
        __try {
            const auto* clsTbl = reinterpret_cast<const std::uint32_t*>(exeBase + addr::kRvaMonsterClassTable);
            const std::uint32_t fatCls = clsTbl[addr::kMonsterIdFatalis];
            if (fatCls == 1U || fatCls == 2U) {
                tableValid = true;
                if (emId < addr::kMonsterClassTableCount) {
                    const std::uint32_t c = clsTbl[emId];
                    isLarge = (c == 1U || c == 2U);
                }
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            tableValid = false;
        }
        if (tableValid) return isLarge;
    }

    // Fallback (offline unit tests without `.rdata` table): large monsters have active `cEmDamageCheck` groups.
    __try {
        const std::uint64_t grpCnt = *reinterpret_cast<const std::uint64_t*>(
            em + addr::kOffEmDamageCheck + addr::kOffEmDmgGroupCount);
        if (grpCnt > 0ULL && grpCnt <= kTasMaxMonsterParts) return true;
        const std::uintptr_t hpMgr = *reinterpret_cast<const std::uintptr_t*>(em + addr::kOffEmHealthMgr);
        if (IsAlignedPtr(hpMgr)) {
            const float maxHp = *reinterpret_cast<const float*>(hpMgr + addr::kOffHealthMax);
            if (std::isfinite(maxHp) && maxHp >= 1000.0f) return true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return false;
}

void ReadMonsterBlockSEH(std::uintptr_t exeBase,
                         std::uintptr_t exeEnd,
                         std::uintptr_t em,
                         TasTelemetrySnapshot& out) noexcept {
    __try {
        out.hasMonster  = 1U;
        out.emPtr       = em;
        out.emMonsterId = *reinterpret_cast<const std::uint32_t*>(em + addr::kOffEmMonsterId);
        out.hasFatalis  = (out.emMonsterId == addr::kMonsterIdFatalis) ? 1U : 0U;

        std::memcpy(out.emPos,  reinterpret_cast<const void*>(em + addr::kOffModelPosition), 12U);
        std::memcpy(out.emQuat, reinterpret_cast<const void*>(em + addr::kOffModelRotation), 16U);

        // Health (base `uEnemy + 0x7670`)
        const std::uintptr_t hpMgr = *reinterpret_cast<const std::uintptr_t*>(em + addr::kOffEmHealthMgr);
        if (IsAlignedPtr(hpMgr)) {
            out.emMaxHp = *reinterpret_cast<const float*>(hpMgr + addr::kOffHealthMax);
            out.emCurHp = *reinterpret_cast<const float*>(hpMgr + addr::kOffHealthCur);
        }

        const std::uintptr_t holder = *reinterpret_cast<const std::uintptr_t*>(em + kOffEmParamHolder);

        // Fatalis (`uEm013`) subclass-specific fields ONLY — never read past `sizeof(uEnemy)` on other monsters!
        if (out.hasFatalis != 0U) {
            out.emFinalMode = static_cast<std::int32_t>(
                *reinterpret_cast<const std::uint8_t*>(em + addr::kOffEm013FinalMode));
            out.emPhase = *reinterpret_cast<const std::int32_t*>(em + addr::kOffEm013PhaseState);
            out.emHeadBreakExtraCarry = static_cast<float>(
                *reinterpret_cast<const std::int32_t*>(em + addr::kOffEm013ExtraBreakCarry));

            // P1->P2 nova threshold (`*(Monster::getDttUnq(em) + 0xB8) + 0xC8`, scaled by `0x2F16EC4`)
            if (IsAlignedPtr(holder)) {
                const std::uintptr_t dttUnq = *reinterpret_cast<const std::uintptr_t*>(holder + kOffHolderDttUnq);
                if (IsAlignedPtr(dttUnq)) {
                    const std::uintptr_t unq013 = *reinterpret_cast<const std::uintptr_t*>(dttUnq + kOffDttUnqEm013);
                    if (IsAlignedPtr(unq013)) {
                        out.emP1ToP2ThresholdRaw = *reinterpret_cast<const float*>(unq013 + kOffEm013UnqP1P2Thresh);
                        float scale = 100.0f;
                        if (exeBase != 0U && (exeBase + addr::kRvaConstFloat100 + 4U) <= exeEnd) {
                            scale = *reinterpret_cast<const float*>(exeBase + addr::kRvaConstFloat100);
                        }
                        out.emP1ToP2HpPct = out.emP1ToP2ThresholdRaw * scale;
                    }
                }
            }
        }

        // Universal All-Parts Flinch (`cEmDamageCheck::DamageGroupParam[0..15]`, base +0x18, stride 0x1F8)
        const std::uintptr_t dmgChk = em + addr::kOffEmDamageCheck;
        const std::uint64_t rawGrpCnt = *reinterpret_cast<const std::uint64_t*>(dmgChk + addr::kOffEmDmgGroupCount);
        std::uint32_t grpCnt = (rawGrpCnt > kTasMaxMonsterParts)
            ? kTasMaxMonsterParts
            : static_cast<std::uint32_t>(rawGrpCnt);
        if (grpCnt == 0U) {
            // Legacy synthetic-test fallback where only Group 0 fields were populated without groupCount
            const float g0Max = *reinterpret_cast<const float*>(em + addr::kOffEmHeadFlinchMaxHp);
            const std::int32_t g0Cnt = *reinterpret_cast<const std::int32_t*>(em + addr::kOffEmHeadFlinchCount);
            if ((std::isfinite(g0Max) && g0Max > 0.0f) || g0Cnt > 0) {
                grpCnt = 1U;
            }
        }
        out.emPartFlinchCount = static_cast<std::uint8_t>(grpCnt);
        for (std::uint32_t i = 0U; i < grpCnt; ++i) {
            const std::uintptr_t grp = dmgChk + addr::kOffEmDmgGroupBase +
                                       static_cast<std::size_t>(i) * addr::kEmDmgGroupStride;
            const float maxHp = *reinterpret_cast<const float*>(grp + addr::kOffEmDmgPartMaxHp);
            const float curHp = *reinterpret_cast<const float*>(grp + addr::kOffEmDmgPartCurHp);
            const std::int32_t flCnt = *reinterpret_cast<const std::int32_t*>(grp + addr::kOffEmDmgPartBreakCnt);
            const std::uint8_t en    = *reinterpret_cast<const std::uint8_t*>(grp + addr::kOffEmDmgPartEnabled);
            auto& dst       = out.emPartsFlinch[i];
            dst.maxHp       = (std::isfinite(maxHp) && maxHp > 0.0f) ? maxHp : 0.0f;
            dst.curHp       = std::isfinite(curHp) ? curHp : 0.0f;
            dst.flinchCount = (flCnt >= 0) ? flCnt : 0;
            dst.enabled     = (en != 0U) ? 1U : 0U;
            dst.tenderized  = 0U;
            dst.tenderRemSec = 0.0f;
        }

        // Legacy Part 0 (Head on Fatalis & most monsters) flinch mirror
        out.emHeadFlinchCount = *reinterpret_cast<const std::int32_t*>(em + addr::kOffEmHeadFlinchCount);
        out.emHeadFlinchMaxHp = *reinterpret_cast<const float*>(em + addr::kOffEmHeadFlinchMaxHp);
        out.emHeadFlinchCurHp = *reinterpret_cast<const float*>(em + addr::kOffEmHeadFlinchCurHp);
        if (!std::isfinite(out.emHeadFlinchMaxHp)) out.emHeadFlinchMaxHp = 0.0f;
        if (!std::isfinite(out.emHeadFlinchCurHp)) out.emHeadFlinchCurHp = 0.0f;

        // Universal All-Parts Break via true `DamageBreakParts` arrays (verified 0x1402C8EA6 / 0x1402C9230):
        //   - Main breaks     : `+0x3638` (stride 0x20, count `+0x3838`) paired 1:1 with `DamageGroupParam[0..15]`
        //   - Sub-part breaks : `+0x3840 + tier*0x208` (stride 0x20, count `+0x3A40 + tier*0x208`)
        //                       paired 1:1 with `DamageSubPart[tier][0..15]`
        // Entries with `breakId < 0` (such as Fatalis's `subPartId == 0` 1000-HP siege/artillery topple)
        // are NOT part breaks and are automatically excluded!
        TasPartBreakInfo bestByBreakId[kTasMaxMonsterParts]{};
        int              bestPrioByBreakId[kTasMaxMonsterParts]{};

        auto considerBreakPair = [&](std::uintptr_t partPtr,
                                     std::uintptr_t brkPtr,
                                     std::int32_t groupIdx,
                                     bool isSubPart) noexcept {
            const std::int32_t breakId = *reinterpret_cast<const std::int32_t*>(brkPtr + addr::kOffEmDmgBreakId);
            if (breakId < 0 || breakId >= static_cast<std::int32_t>(kTasMaxMonsterParts)) return;

            const float partMaxHp = *reinterpret_cast<const float*>(partPtr + addr::kOffEmDmgPartMaxHp);
            if (!std::isfinite(partMaxHp) || partMaxHp <= 0.0f) return;

            float partCurHp = *reinterpret_cast<const float*>(partPtr + addr::kOffEmDmgPartCurHp);
            if (!std::isfinite(partCurHp) || partCurHp < 0.0f) partCurHp = 0.0f;

            std::int32_t partDepl = *reinterpret_cast<const std::int32_t*>(partPtr + addr::kOffEmDmgPartBreakCnt);
            if (partDepl < 0) partDepl = 0;

            const std::uint8_t  partEn    = *reinterpret_cast<const std::uint8_t*>(partPtr + addr::kOffEmDmgPartEnabled);
            const std::uint32_t maxBrkRaw = *reinterpret_cast<const std::uint32_t*>(brkPtr + addr::kOffEmDmgBreakMaxCnt);
            const std::uint32_t curBrkRaw = *reinterpret_cast<const std::uint32_t*>(brkPtr + addr::kOffEmDmgBreakCurCnt);
            const std::uint32_t reqRaw    = *reinterpret_cast<const std::uint32_t*>(brkPtr + addr::kOffEmDmgBreakReqDepl);
            const std::uint8_t  brkEn     = *reinterpret_cast<const std::uint8_t*>(brkPtr + addr::kOffEmDmgBreakEnabled);

            const std::int32_t ctrlBrkRaw = *reinterpret_cast<const std::int32_t*>(
                em + addr::kOffEmPartsBreakCounts + static_cast<std::size_t>(breakId) * 4U);
            const std::uint32_t ctrlBrk   = (ctrlBrkRaw > 0) ? static_cast<std::uint32_t>(ctrlBrkRaw) : 0U;
            const std::uint32_t effBreaks = (curBrkRaw > ctrlBrk) ? curBrkRaw : ctrlBrk;
            const std::uint32_t maxBreaks = (maxBrkRaw <= 65535U) ? maxBrkRaw : 65535U;
            const std::uint32_t reqDepl   = (reqRaw >= 1U && reqRaw <= 32U) ? reqRaw : 1U;
            const bool exhausted          = (maxBreaks > 0U && effBreaks >= maxBreaks);
            const bool enabled            = (brkEn != 0U && partEn != 0U);

            const float totalMaxHp = partMaxHp * static_cast<float>(reqDepl);
            float totalCurHp = 0.0f;
            if (!exhausted) {
                if (reqDepl > 1U) {
                    const std::uint32_t remFull = (reqDepl - 1U) - (static_cast<std::uint32_t>(partDepl) % reqDepl);
                    totalCurHp = static_cast<float>(remFull) * partMaxHp + partCurHp;
                } else {
                    totalCurHp = partCurHp;
                }
            }

            int prio = 1;
            if (enabled && !exhausted && totalCurHp > 0.0f) prio = 4;
            else if (enabled && !exhausted)                 prio = 3;
            else if (enabled)                               prio = 2;

            if (prio > bestPrioByBreakId[breakId]) {
                bestPrioByBreakId[breakId] = prio;
                TasPartBreakInfo& dst      = bestByBreakId[breakId];
                dst.breakId                = breakId;
                dst.groupIdx               = groupIdx;
                dst.curHp                  = totalCurHp;
                dst.maxHp                  = totalMaxHp;
                dst.breakCount             = static_cast<std::uint16_t>((effBreaks <= 65535U) ? effBreaks : 65535U);
                dst.maxBreaks              = static_cast<std::uint16_t>(maxBreaks);
                dst.reqDepl                = static_cast<std::uint8_t>(reqDepl);
                dst.isSubPart              = isSubPart ? 1U : 0U;
                dst.enabled                = enabled ? 1U : 0U;
                dst.exhausted              = exhausted ? 1U : 0U;
            }
        };

        // 1. Scan Main `DamageGroupParam[0..15]` <-> Main `DamageBreakParts[0..15]`
        {
            const std::uint64_t mainBrkCnt = *reinterpret_cast<const std::uint64_t*>(dmgChk + addr::kOffEmDmgMainBreakCount);
            const std::size_t pairCnt = static_cast<std::size_t>(
                (rawGrpCnt < mainBrkCnt)
                    ? ((rawGrpCnt > kTasMaxMonsterParts) ? kTasMaxMonsterParts : rawGrpCnt)
                    : ((mainBrkCnt > kTasMaxMonsterParts) ? kTasMaxMonsterParts : mainBrkCnt));
            for (std::size_t idx = 0U; idx < pairCnt; ++idx) {
                const std::uintptr_t partPtr = dmgChk + addr::kOffEmDmgGroupBase + idx * addr::kEmDmgGroupStride;
                const std::uintptr_t brkPtr  = dmgChk + addr::kOffEmDmgMainBreakBase + idx * addr::kEmDmgBreakEntryStride;
                considerBreakPair(partPtr, brkPtr, static_cast<std::int32_t>(idx), /*isSubPart=*/false);
            }
        }

        // 2. Scan Sub-part `DamageSubPart[tier][0..15]` <-> Sub-part `DamageBreakParts[tier][0..15]` (tier = 0..2)
        for (std::size_t tier = 0U; tier < 3U; ++tier) {
            const std::uint64_t subCnt = *reinterpret_cast<const std::uint64_t*>(
                dmgChk + addr::kOffEmDmgPartTierCount + tier * addr::kEmDmgPartTierStride);
            const std::uint64_t brkCnt = *reinterpret_cast<const std::uint64_t*>(
                dmgChk + addr::kOffEmDmgSubBreakTierCount + tier * addr::kEmDmgSubBreakTierStride);
            const std::uint64_t rawPair = (subCnt < brkCnt) ? subCnt : brkCnt;
            const std::size_t pairCnt = (rawPair > kTasMaxMonsterParts)
                ? kTasMaxMonsterParts : static_cast<std::size_t>(rawPair);
            const std::uintptr_t partTierBase = dmgChk + addr::kOffEmDmgPartTierBase + tier * addr::kEmDmgPartTierStride;
            const std::uintptr_t brkTierBase  = dmgChk + addr::kOffEmDmgSubBreakTierBase + tier * addr::kEmDmgSubBreakTierStride;
            for (std::size_t idx = 0U; idx < pairCnt; ++idx) {
                const std::uintptr_t partPtr = partTierBase + idx * addr::kEmDmgPartEntryStride;
                const std::uintptr_t brkPtr  = brkTierBase + idx * addr::kEmDmgBreakEntryStride;
                considerBreakPair(partPtr, brkPtr, static_cast<std::int32_t>(idx), /*isSubPart=*/true);
            }
        }

        std::uint8_t brkOutCnt = 0U;
        for (std::uint32_t bid = 0U; bid < kTasMaxMonsterParts; ++bid) {
            if (bestPrioByBreakId[bid] > 0) {
                out.emPartsBreak[brkOutCnt++] = bestByBreakId[bid];
            }
        }
        out.emPartBreakCount = brkOutCnt;

        // Legacy Break #0 (`breakId == 0`, Head Break on Fatalis) mirror for 64B fingerprint & compat
        out.emHeadBreakCount = *reinterpret_cast<const std::int32_t*>(em + addr::kOffEmHeadBreakCount);
        if (bestPrioByBreakId[0] > 0) {
            out.emHeadBreakMaxHp    = bestByBreakId[0].maxHp;
            out.emHeadBreakCurHp    = bestByBreakId[0].curHp;
            out.emHeadBreakEntryCnt = static_cast<std::int32_t>(bestByBreakId[0].breakCount);
        }

        // Universal All-Parts Tenderize Timers (`cEmScar` @ em + 0x1C450)
        const std::uintptr_t scar = em + addr::kOffEmScarBase;
        const std::uint64_t scarCnt = *reinterpret_cast<const std::uint64_t*>(scar + kOffScarRingCount);
        const std::uint64_t scarHead = *reinterpret_cast<const std::uint64_t*>(scar + kOffScarRingHead);
        if (scarCnt > 0ULL && IsAlignedPtr(holder)) {
            const std::uintptr_t rEmOffset = *reinterpret_cast<const std::uintptr_t*>(holder + kOffHolderScarRes);
            if (IsAlignedPtr(rEmOffset)) {
                const std::uint32_t axisCnt = *reinterpret_cast<const std::uint32_t*>(rEmOffset + kOffScarResCount);
                const std::uintptr_t axisArr = *reinterpret_cast<const std::uintptr_t*>(rEmOffset + kOffScarResArray);
                if (IsAlignedPtr(axisArr) && axisCnt > 0U) {
                    const std::size_t clampedScar = (scarCnt > 16ULL) ? 16U : static_cast<std::size_t>(scarCnt);
                    const float defDur = *reinterpret_cast<const float*>(scar + kOffScarDefaultDur);
                    for (std::size_t i = 0U; i < clampedScar; ++i) {
                        const std::size_t ringPos = static_cast<std::size_t>((scarHead + i) & 0xFULL);
                        const std::uint32_t slot = *reinterpret_cast<const std::uint32_t*>(scar + kOffScarRingIndices + ringPos * 4U);
                        if (slot >= 16U) continue;
                        const std::uintptr_t entry = scar + kOffScarEntries + static_cast<std::size_t>(slot) * kScarEntryStride;
                        const std::int32_t partIdx = *reinterpret_cast<const std::int32_t*>(entry + kOffScarEntryPartIdx);
                        if (partIdx < 0 || static_cast<std::uint32_t>(partIdx) >= axisCnt) continue;
                        const std::uintptr_t axis = *reinterpret_cast<const std::uintptr_t*>(
                            axisArr + static_cast<std::size_t>(partIdx) * 8U);
                        if (!IsAlignedPtr(axis)) continue;

                        const float t1Elap = *reinterpret_cast<const float*>(entry + kOffScarTimer1Elapsed);
                        const float t1Dur  = *reinterpret_cast<const float*>(entry + kOffScarTimer1Dur);
                        const float t2Elap = *reinterpret_cast<const float*>(entry + kOffScarTimer2Elapsed);
                        const float t2Dur  = *reinterpret_cast<const float*>(entry + kOffScarTimer2Dur);
                        const float dur    = (t1Dur > 0.0f) ? t1Dur : defDur;
                        const float rem    = (dur > t1Elap) ? (dur - t1Elap) : 0.0f;
                        const float fade   = (t2Dur > t2Elap) ? (t2Dur - t2Elap) : 0.0f;

                        for (std::uint32_t k = 0U; k < kScarAxisPairMax; ++k) {
                            const std::int32_t baseG = *reinterpret_cast<const std::int32_t*>(
                                axis + kOffScarAxisBaseArr + static_cast<std::size_t>(k) * kScarAxisPairStride);
                            if (baseG < 0 || baseG >= static_cast<std::int32_t>(kTasMaxMonsterParts)) continue;
                            auto& pf = out.emPartsFlinch[baseG];
                            pf.tenderized = 1U;
                            if (rem > pf.tenderRemSec) pf.tenderRemSec = rem;
                            if (baseG == 0 && (out.emHeadTenderized == 0U || rem > out.emHeadTenderizeRemSec)) {
                                out.emHeadTenderized          = 1U;
                                out.emHeadTenderizeDurSec     = dur;
                                out.emHeadTenderizeRemSec     = rem;
                                out.emHeadTenderizeFadeRemSec = fade;
                            }
                        }
                    }
                }
            }
        }

        // Action & recent launches
        (void)ReadCurrentActionPtr(
            em + addr::kOffActionCtrlBase, out.emActState, out.emActSet, out.emActId, out.emActTime);
        out.emPrevLaunchAct = *reinterpret_cast<const std::int32_t*>(em + addr::kOffEmPrevLaunchActPair);
        out.emLastLaunchAct = *reinterpret_cast<const std::int32_t*>(em + addr::kOffEmPrevLaunchActPair + 4U);

        // Dynamic Part 0 (Head) Bone
        ReadFatalisHeadBoneAndAngle(em, out);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ReadQuestTimerBlockSEH(std::uintptr_t exeBase,
                            std::uintptr_t exeEnd,
                            TasTelemetrySnapshot& out) noexcept {
    if (!exeBase || (exeBase + addr::kRvaSQuestPtr + 8U) > exeEnd) return;
    __try {
        const std::uintptr_t sQuest = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSQuestPtr);
        if (!IsAlignedPtr(sQuest)) return;

        const std::uint32_t qState = *reinterpret_cast<const std::uint32_t*>(sQuest + addr::kOffQuestState);
        const std::uint32_t qCat   = *reinterpret_cast<const std::uint32_t*>(sQuest + addr::kOffQuestCategory);
        if (qState < 2U || qCat < 2U) return;

        const std::uint32_t limitMin      = *reinterpret_cast<const std::uint32_t*>(sQuest + addr::kOffQuestTimeLimitMin);
        const std::uint8_t  isUnlimited   = *reinterpret_cast<const std::uint8_t*>(sQuest + addr::kOffQuestIsUnlimited);
        const std::int32_t  remainTicks   = *reinterpret_cast<const std::int32_t*>(sQuest + addr::kOffQuestRemainTicks);
        const std::int32_t  unlimTicks    = *reinterpret_cast<const std::int32_t*>(sQuest + addr::kOffQuestUnlimitedTicks);
        const float         tickAccumRaw  = *reinterpret_cast<const float*>(sQuest + addr::kOffQuestTickAccum);
        const std::int32_t  totalLimTicks = *reinterpret_cast<const std::int32_t*>(sQuest + addr::kOffQuestTotalLimitTicks);
        const std::uint8_t  stopFlag      = *reinterpret_cast<const std::uint8_t*>(sQuest + addr::kOffQuestTimerStopFlag);

        // Guard against uninitialized zeroed quest buffers (neither timed limit nor unlimited expedition)
        if (isUnlimited == 0U && totalLimTicks <= 0 && limitMin == 0U) return;

        std::int32_t totalTicks   = 0;
        std::int32_t elapsedTicks = 0;
        if (isUnlimited == 0U) {
            if (totalLimTicks > 0) {
                totalTicks = totalLimTicks;
            } else {
                const std::uint32_t clampedMin = (limitMin > 10000U) ? 10000U : limitMin;
                totalTicks = static_cast<std::int32_t>(clampedMin * 3600U);
            }
            const std::int64_t diff = static_cast<std::int64_t>(totalTicks) - static_cast<std::int64_t>(remainTicks);
            elapsedTicks = (diff > 0) ? static_cast<std::int32_t>(diff) : 0;
        } else {
            totalTicks   = 0;
            elapsedTicks = (unlimTicks > 0) ? unlimTicks : 0;
        }

        const float tickAccum = std::isfinite(tickAccumRaw) ? tickAccumRaw : 0.0f;
        const double sec = (static_cast<double>(elapsedTicks) + static_cast<double>(tickAccum)) / 60.0;

        out.hasQuestTimer     = 1U;
        out.questTimerStopped = (stopFlag != 0U) ? 1U : 0U;
        out.questIsUnlimited  = (isUnlimited != 0U) ? 1U : 0U;
        out.questElapsedTicks = elapsedTicks;
        out.questRemainTicks  = remainTicks;
        out.questTotalTicks   = totalTicks;
        out.questTickAccum    = (tickAccum == 0.0f) ? 0.0f : tickAccum;
        out.questElapsedSec   = (sec > 0.0) ? sec : 0.0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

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

std::uintptr_t FindFatalisSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    if (!exeBase || (exeBase + addr::kRvaSEnemyPtr + 8U) > exeEnd) return 0U;
    __try {
        const std::uintptr_t sEnemy = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSEnemyPtr);
        if (!IsAlignedPtr(sEnemy)) return 0U;
        for (std::size_t slot = 0U; slot < addr::kSEnemyListMax; ++slot) {
            const std::uintptr_t aiEm = *reinterpret_cast<const std::uintptr_t*>(
                sEnemy + addr::kOffSEnemyList + slot * 8U);
            if (!IsAlignedPtr(aiEm)) continue;
            const std::uintptr_t em = *reinterpret_cast<const std::uintptr_t*>(aiEm + kOffAiEmParent);
            if (!IsAlignedPtr(em)) continue;
            if ((*reinterpret_cast<const std::uint8_t*>(em + addr::kOffUnitAliveFlags) & 0x0EU) == 0U) continue;
            if (*reinterpret_cast<const std::uint32_t*>(em + addr::kOffEmMonsterId) == addr::kMonsterIdFatalis) {
                return em;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return 0U;
}

std::uintptr_t FindPrimaryMonsterSEH(std::uintptr_t exeBase,
                                     std::uintptr_t exeEnd,
                                     const float* optPlayerPos) noexcept {
    if (!exeBase || (exeBase + addr::kRvaSEnemyPtr + 8U) > exeEnd) return 0U;
    std::uintptr_t bestEm    = 0U;
    bool           bestAlive = false;
    float          bestDist2 = 1e30f;

    __try {
        const std::uintptr_t sEnemy = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSEnemyPtr);
        if (!IsAlignedPtr(sEnemy)) return 0U;
        for (std::size_t slot = 0U; slot < addr::kSEnemyListMax; ++slot) {
            const std::uintptr_t aiEm = *reinterpret_cast<const std::uintptr_t*>(
                sEnemy + addr::kOffSEnemyList + slot * 8U);
            if (!IsAlignedPtr(aiEm)) continue;
            const std::uintptr_t em = *reinterpret_cast<const std::uintptr_t*>(aiEm + kOffAiEmParent);
            if (!IsAlignedPtr(em)) continue;
            if ((*reinterpret_cast<const std::uint8_t*>(em + addr::kOffUnitAliveFlags) & 0x0EU) == 0U) continue;

            const std::uint32_t emId = *reinterpret_cast<const std::uint32_t*>(em + addr::kOffEmMonsterId);
            if (emId == addr::kMonsterIdFatalis) {
                return em;
            }
            if (!IsLargeMonsterSEH(exeBase, exeEnd, em, emId)) continue;

            bool aliveHp = true;
            const std::uintptr_t hpMgr = *reinterpret_cast<const std::uintptr_t*>(em + addr::kOffEmHealthMgr);
            if (IsAlignedPtr(hpMgr)) {
                const float curHp = *reinterpret_cast<const float*>(hpMgr + addr::kOffHealthCur);
                if (std::isfinite(curHp) && curHp <= 0.0f) aliveHp = false;
            }

            float dist2 = 0.0f;
            if (optPlayerPos) {
                float pos[3]{};
                std::memcpy(pos, reinterpret_cast<const void*>(em + addr::kOffModelPosition), 12U);
                const float dx = pos[0] - optPlayerPos[0];
                const float dy = pos[1] - optPlayerPos[1];
                const float dz = pos[2] - optPlayerPos[2];
                dist2 = dx * dx + dy * dy + dz * dz;
                if (!std::isfinite(dist2)) dist2 = 1e29f;
            }

            if (bestEm == 0U ||
                (aliveHp && !bestAlive) ||
                (aliveHp == bestAlive && optPlayerPos && dist2 < bestDist2)) {
                bestEm    = em;
                bestAlive = aliveHp;
                bestDist2 = dist2;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return bestEm;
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

void ResetTelemetryThreadCache() noexcept {
    g_cachedStamPl   = 0U;
    g_cachedStamComp = 0U;
    g_cachedStamVft  = 0U;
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
        std::snprintf(outDiff.message, sizeof(outDiff.message),
                      "F%u plPos(%.2f,%.2f,%.2f)->(%.2f,%.2f,%.2f) plAct(%u:%u %.3f)->(%u:%u %.3f) chgQ(%u->%u)",
                      expected.frame,
                      expected.plPos[0], expected.plPos[1], expected.plPos[2],
                      actual.plPos[0], actual.plPos[1], actual.plPos[2],
                      expected.plActSet, expected.plActId, expected.plActTime,
                      actual.plActSet, actual.plActId, actual.plActTime,
                      expected.gsChargeQ, actual.gsChargeQ);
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
        std::snprintf(outDiff.message, sizeof(outDiff.message),
                      "F%u emPos(%.2f,%.2f,%.2f)->(%.2f,%.2f,%.2f) emActTimeQ(%u->%u) hasEm(%u->%u)",
                      expected.frame,
                      expected.emPos[0], expected.emPos[1], expected.emPos[2],
                      actual.emPos[0], actual.emPos[1], actual.emPos[2],
                      expected.emActTimeQ, actual.emActTimeQ,
                      expected.flags & kFpFlagHasEm013, actual.flags & kFpFlagHasEm013);
    } else {
        outDiff.cause = TasDesyncCause::HashOnlySubtle;
        std::snprintf(outDiff.message, sizeof(outDiff.message),
                      "F%u stateHash32(0x%08X->0x%08X) [sub-field quat/flinch/stamina/frostcraft/qTime drift]",
                      expected.frame, expected.stateHash32, actual.stateHash32);
    }
    return false;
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

} // namespace tas
