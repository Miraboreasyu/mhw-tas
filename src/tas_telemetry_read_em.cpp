#include "tas_telemetry_internal.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cstdio>

namespace tas {
using namespace telemetry_detail;

namespace {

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

} // namespace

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

namespace telemetry_detail {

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
                considerBreakPair(partPtr, brkPtr, -1, /*isSubPart=*/true);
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

} // namespace telemetry_detail

} // namespace tas
