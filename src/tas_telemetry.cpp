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
                        TasTelemetrySnapshot& out) noexcept {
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

        // PlMotionInput[2]
        const std::uintptr_t miBase = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffPlMotionInput);
        if (IsAlignedPtr(miBase)) {
            std::uint32_t anyBit = 0U;
            for (int slot = 0; slot < 2; ++slot) {
                const std::uintptr_t slotPtr = miBase + static_cast<std::size_t>(slot) * addr::kPlMotionInputStride + 0x08U;
                for (int w = 0; w < 8; ++w) {
                    const std::uint32_t v = *reinterpret_cast<const std::uint32_t*>(slotPtr + static_cast<std::size_t>(w) * 4U);
                    out.motionInputFlags[slot][w] = v;
                    anyBit |= v;
                }
            }
            out.cancelOpen = (anyBit != 0U) ? 1U : 0U;
        }

        // Hitstop
        out.hitstopState   = *reinterpret_cast<const std::int32_t*>(pl + addr::kOffPlHitstopState);
        out.hitstopScale   = *reinterpret_cast<const float*>(pl + addr::kOffPlHitstopScale);
        out.hitstopRampCur = *reinterpret_cast<const float*>(pl + addr::kOffPlHitstopRampCur);
        out.hitstopRampDur = *reinterpret_cast<const float*>(pl + addr::kOffPlHitstopRampDur);
        out.hitstopPre     = *reinterpret_cast<const float*>(pl + addr::kOffPlHitstopPreRem);
        out.hitstopPost    = *reinterpret_cast<const float*>(pl + addr::kOffPlHitstopPostRem);
        const float rampRem = (out.hitstopRampDur > out.hitstopRampCur) ? (out.hitstopRampDur - out.hitstopRampCur) : 0.0f;
        if (out.hitstopState == 0) {
            out.hitstopRemainingFrames = (out.hitstopPre > 0.0f ? out.hitstopPre : 0.0f) + rampRem +
                                         (out.hitstopPost > 0.0f ? out.hitstopPost : 0.0f);
        } else if (out.hitstopState == 1) {
            out.hitstopRemainingFrames = rampRem + (out.hitstopPost > 0.0f ? out.hitstopPost : 0.0f);
        } else if (out.hitstopState == 2) {
            out.hitstopRemainingFrames = (out.hitstopPost > 0.0f ? out.hitstopPost : 0.0f);
        } else {
            out.hitstopRemainingFrames = 0.0f;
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

void ReadFatalisBlockSEH(std::uintptr_t exeBase,
                         std::uintptr_t exeEnd,
                         std::uintptr_t em,
                         TasTelemetrySnapshot& out) noexcept {
    __try {
        out.hasFatalis  = 1U;
        out.emPtr       = em;
        out.emMonsterId = *reinterpret_cast<const std::uint32_t*>(em + addr::kOffEmMonsterId);

        std::memcpy(out.emPos,  reinterpret_cast<const void*>(em + addr::kOffModelPosition), 12U);
        std::memcpy(out.emQuat, reinterpret_cast<const void*>(em + addr::kOffModelRotation), 16U);

        // Health
        const std::uintptr_t hpMgr = *reinterpret_cast<const std::uintptr_t*>(em + addr::kOffEmHealthMgr);
        if (IsAlignedPtr(hpMgr)) {
            out.emMaxHp = *reinterpret_cast<const float*>(hpMgr + addr::kOffHealthMax);
            out.emCurHp = *reinterpret_cast<const float*>(hpMgr + addr::kOffHealthCur);
        }

        // Phase & Blue Flame final mode
        out.emFinalMode = static_cast<std::int32_t>(
            *reinterpret_cast<const std::uint8_t*>(em + addr::kOffEm013FinalMode));
        out.emPhase = *reinterpret_cast<const std::int32_t*>(em + addr::kOffEm013PhaseState);

        // P1->P2 nova threshold (`*(Monster::getDttUnq(em) + 0xB8) + 0xC8`, scaled by `0x2F16EC4`)
        const std::uintptr_t holder = *reinterpret_cast<const std::uintptr_t*>(em + kOffEmParamHolder);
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

        // Head break count & flinch HP (baseGrp == 0)
        out.emHeadBreakCount  = *reinterpret_cast<const std::int32_t*>(em + addr::kOffEmHeadBreakCount);
        out.emHeadFlinchMaxHp = *reinterpret_cast<const float*>(em + addr::kOffEmHeadFlinchMaxHp);
        out.emHeadFlinchCurHp = *reinterpret_cast<const float*>(em + addr::kOffEmHeadFlinchCurHp);
        out.emHeadBreakExtraCarry = *reinterpret_cast<const float*>(em + addr::kOffEm013ExtraBreakCarry);

        // Head breakable part HP (scan tier 0..2 inside cEmDamageCheck @ em + 0x14520)
        const std::uintptr_t dmgChk = em + addr::kOffEmDamageCheck;
        bool foundHeadBreakPart = false;
        for (std::size_t tier = 0U; tier < 3U && !foundHeadBreakPart; ++tier) {
            const std::uint64_t cnt = *reinterpret_cast<const std::uint64_t*>(
                dmgChk + addr::kOffEmDmgPartTierCount + tier * addr::kEmDmgPartTierStride);
            const std::size_t clampedCnt = (cnt > 16ULL) ? 16U : static_cast<std::size_t>(cnt);
            const std::uintptr_t tierBase = dmgChk + addr::kOffEmDmgPartTierBase + tier * addr::kEmDmgPartTierStride;
            for (std::size_t idx = 0U; idx < clampedCnt; ++idx) {
                const std::uintptr_t entry = tierBase + idx * addr::kEmDmgPartEntryStride;
                const std::int32_t baseGrp = *reinterpret_cast<const std::int32_t*>(entry + addr::kOffEmDmgPartBaseGrp);
                if (baseGrp == 0) {
                    out.emHeadBreakMaxHp    = *reinterpret_cast<const float*>(entry + addr::kOffEmDmgPartMaxHp);
                    out.emHeadBreakCurHp    = *reinterpret_cast<const float*>(entry + addr::kOffEmDmgPartCurHp);
                    out.emHeadBreakEntryCnt = *reinterpret_cast<const std::int32_t*>(entry + addr::kOffEmDmgPartBreakCnt);
                    foundHeadBreakPart      = true;
                    break;
                }
            }
        }

        // Head tenderize timer (`cEmScar` @ em + 0x1C450)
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

                        bool matchesHead = false;
                        for (std::uint32_t k = 0U; k < kScarAxisPairMax; ++k) {
                            const std::int32_t baseG = *reinterpret_cast<const std::int32_t*>(
                                axis + kOffScarAxisBaseArr + static_cast<std::size_t>(k) * kScarAxisPairStride);
                            if (baseG == 0) {
                                matchesHead = true;
                                break;
                            }
                        }
                        if (matchesHead) {
                            const float t1Elap = *reinterpret_cast<const float*>(entry + kOffScarTimer1Elapsed);
                            const float t1Dur  = *reinterpret_cast<const float*>(entry + kOffScarTimer1Dur);
                            const float t2Elap = *reinterpret_cast<const float*>(entry + kOffScarTimer2Elapsed);
                            const float t2Dur  = *reinterpret_cast<const float*>(entry + kOffScarTimer2Dur);
                            const float dur    = (t1Dur > 0.0f) ? t1Dur : defDur;
                            out.emHeadTenderized         = 1U;
                            out.emHeadTenderizeDurSec    = dur;
                            out.emHeadTenderizeRemSec    = (dur > t1Elap) ? (dur - t1Elap) : 0.0f;
                            out.emHeadTenderizeFadeRemSec = (t2Dur > t2Elap) ? (t2Dur - t2Elap) : 0.0f;
                            break;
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

        // Dynamic Head Bone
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
                         TasTelemetrySnapshot& out) noexcept {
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
        ReadPlayerBlockSEH(exeBase, exeEnd, pl, out);
        ReadPlayerDiagSEH(pl, out.diag);
    }

    const std::uintptr_t cam = FindActiveCameraSEH(exeBase, exeEnd);
    if (IsAlignedPtr(cam)) {
        ReadCameraBlockSEH(exeBase, exeEnd, cam, out);
        ReadCameraDiagSEH(exeBase, exeEnd, cam, out.diag);
    }

    ReadMainClockDiagSEH(exeBase, exeEnd, out.diag);

    const std::uintptr_t em = FindFatalisSEH(exeBase, exeEnd);
    if (IsAlignedPtr(em)) {
        ReadFatalisBlockSEH(exeBase, exeEnd, em, out);
    }

    ReadQuestTimerBlockSEH(exeBase, exeEnd, out);

    return out.hasPlayer != 0U || out.hasFatalis != 0U || out.hasQuestTimer != 0U;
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
        snap.hasFatalis != 0U,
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
                           TasTelemetrySnapshot* outOptionalSnap) noexcept {
    TasTelemetrySnapshot snap{};
    const bool ok = CollectTelemetrySEH(exeBase, exeEnd, frame, thkSeq, critSeq, snap);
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
