#pragma once
#include "tas_telemetry.h"
#include "tas_addresses.h"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace tas::telemetry_detail {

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

inline std::uintptr_t GetObjectDtiFast(std::uintptr_t obj, std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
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

inline const char* GetObjectDtiNameFast(std::uintptr_t obj, std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    const std::uintptr_t dti = GetObjectDtiFast(obj, exeBase, exeEnd);
    if (!IsAlignedPtr(dti)) return nullptr;
    const char* name = *reinterpret_cast<const char* const*>(dti + kOffDtiName);
    if (!name || !IsCanonicalPtr(reinterpret_cast<std::uintptr_t>(name))) return nullptr;
    return name;
}

inline bool ObjectHasDtiName(std::uintptr_t obj,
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

std::uintptr_t ReadCurrentActionPtr(std::uintptr_t actCtrlBase,
                                    std::int32_t& outState,
                                    std::int32_t& outSet,
                                    std::int32_t& outId,
                                    float& outTime) noexcept;

void ReadMonsterBlockSEH(std::uintptr_t exeBase,
                         std::uintptr_t exeEnd,
                         std::uintptr_t em,
                         TasTelemetrySnapshot& out) noexcept;

void ReadQuestTimerBlockSEH(std::uintptr_t exeBase,
                            std::uintptr_t exeEnd,
                            TasTelemetrySnapshot& out) noexcept;

} // namespace tas::telemetry_detail
