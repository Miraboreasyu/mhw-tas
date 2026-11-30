#pragma once
// ============================================================================
//  MHW:I 15.23 Generic Weapon Sweetspot ("刃中运") Tie-Break Controller
//  - Zero new detours; runs inside existing MIRA Pre-hook on RVA 0x012DF4E9
//    (`cpObjCollision::consumeContacts` tie-break draw).
//  - Pure read-only inline memory lookup mirroring `FUN_140462700`
//    (`0x140462700..0x14046271C`) and `FUN_141F66DD0` (`0x141F67D5D..0x141F67DB8`)
//    with zero game function calls and zero `ContactRecord` / `cUnitWeakRef` writes.
//  - Strict fairness invariant: ONLY steers when BOTH a sweetspot contact and a
//    non-sweetspot contact co-exist in the same tie-break group (`sweetCount > 0
//    && normalCount > 0`) AND the local player's active weapon has sweetspot
//    multiplier > 1.0001f (e.g. GS/LS `1.03f`).
// ============================================================================
#include "mhw_1523_world.h"
#include "tas_addresses.h"

#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace tas {

enum class SweetspotMode : std::uint8_t {
    Vanilla = 0,
    Always  = 1,
    Never   = 2,
    Seq     = 3,
    Rate    = 4
};

enum class SweetspotSeqEnd : std::uint8_t {
    Loop    = 0,
    Hold    = 1,
    Vanilla = 2
};

struct SweetspotConfig {
    static constexpr std::size_t kMaxSeqLen = 64U;

    SweetspotMode   mode    = SweetspotMode::Vanilla;
    SweetspotSeqEnd seqEnd  = SweetspotSeqEnd::Loop;
    std::uint8_t    seqLen  = 0U;
    std::uint8_t    ratePct = 50U;
    std::uint8_t    seqPat[kMaxSeqLen]{};

    bool IsSteeringActive() const noexcept {
        return mode != SweetspotMode::Vanilla;
    }
};

struct SweetspotStats {
    std::uint64_t mixedTieBreaks = 0ULL;
    std::uint64_t sweetWins      = 0ULL;
    std::uint64_t normalWins     = 0ULL;
    std::uint64_t seqCursor      = 0ULL;
};

struct SweetspotTieGroup {
    std::uint32_t tieCount     = 0U;
    std::uint32_t sweetCount   = 0U;
    std::uint32_t normalCount  = 0U;
    std::uint32_t unknownCount = 0U;
    std::uint32_t sweetSlots[addr::kObjColContactMax]{};
    std::uint32_t normalSlots[addr::kObjColContactMax]{};
};

using SweetspotRngDrawFn = std::uint32_t(*)(void* ctx) noexcept;

namespace sweetspot_detail {

inline std::string ToLowerAscii(const std::string& s) {
    std::string out = s;
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

inline std::vector<std::string> SplitWs(const char* raw) {
    std::vector<std::string> toks;
    if (!raw) return toks;
    const char* p = raw;
    while (*p != '\0') {
        while (*p != '\0' && std::isspace(static_cast<unsigned char>(*p))) ++p;
        if (*p == '\0') break;
        const char* start = p;
        while (*p != '\0' && !std::isspace(static_cast<unsigned char>(*p))) ++p;
        toks.emplace_back(start, static_cast<std::size_t>(p - start));
    }
    return toks;
}

inline bool ParseRatePctToken(const std::string& tok, std::uint8_t& outPct) noexcept {
    if (tok.empty()) return false;
    std::size_t len = tok.size();
    if (tok.back() == '%') {
        if (len <= 1U) return false;
        --len;
    }
    std::uint32_t val = 0U;
    for (std::size_t i = 0U; i < len; ++i) {
        const unsigned char c = static_cast<unsigned char>(tok[i]);
        if (c < '0' || c > '9') return false;
        val = val * 10U + static_cast<std::uint32_t>(c - '0');
        if (val > 100U) return false;
    }
    outPct = static_cast<std::uint8_t>(val);
    return true;
}

inline bool IsSweetUserPtr(std::uintptr_t p) noexcept {
    return mhw_sdk::IsValidUserPtr(p, 0x7ULL);
}

inline std::uintptr_t FindLocalPlayerForSweetspotSEH(std::uintptr_t exeBase,
                                                     std::uintptr_t exeEnd) noexcept {
    if (!exeBase || exeEnd <= exeBase) return 0U;
    __try {
        if (exeBase + addr::kRvaSPlayerPtr + 8U <= exeEnd) {
            const std::uintptr_t sPl = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSPlayerPtr);
            if (IsSweetUserPtr(sPl)) {
                const std::uint32_t cnt = *reinterpret_cast<const std::uint32_t*>(sPl + addr::kOffSPlayerGlobalCnt);
                const std::uint32_t n   = (cnt <= 4U) ? cnt : 4U;
                for (std::uint32_t i = 0U; i < n; ++i) {
                    const std::uintptr_t pl = *reinterpret_cast<const std::uintptr_t*>(
                        sPl + addr::kOffSPlayerGlobalArr + static_cast<std::size_t>(i) * 8U);
                    if (!IsSweetUserPtr(pl)) continue;
                    const std::uint8_t mf = *reinterpret_cast<const std::uint8_t*>(pl + addr::kOffPlMainFlags);
                    if ((mf & 0x01U) != 0U) return pl;
                }
            }
        }
        if (exeBase + addr::kRvaSPlayerLegacyPtr + 8U <= exeEnd) {
            const std::uintptr_t sLeg = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSPlayerLegacyPtr);
            if (IsSweetUserPtr(sLeg)) {
                const std::uintptr_t pl = *reinterpret_cast<const std::uintptr_t*>(sLeg + addr::kOffSPlayerLegacyLocal);
                if (IsSweetUserPtr(pl)) return pl;
            }
        }
    } __except (1) {
    }
    return 0U;
}

} // namespace sweetspot_detail

inline bool ParseSweetspotModeSpec(const char* rawSpec,
                                   SweetspotConfig& outCfg,
                                   std::string* outErr = nullptr) {
    SweetspotConfig cfg{};
    const std::vector<std::string> toks = sweetspot_detail::SplitWs(rawSpec);
    if (toks.empty()) {
        outCfg = cfg;
        return true;
    }

    const std::string cmd = sweetspot_detail::ToLowerAscii(toks[0]);
    if (cmd == "vanilla" || cmd == "off" || cmd == "default") {
        if (toks.size() > 1U) {
            if (outErr) *outErr = "Unexpected extra argument after '" + toks[0] + "'";
            return false;
        }
        cfg.mode = SweetspotMode::Vanilla;
        outCfg   = cfg;
        return true;
    }

    if (cmd == "always" || cmd == "on" || cmd == "sweet" || cmd == "1") {
        if (toks.size() > 1U) {
            if (outErr) *outErr = "Unexpected extra argument after '" + toks[0] + "'";
            return false;
        }
        cfg.mode = SweetspotMode::Always;
        outCfg   = cfg;
        return true;
    }

    if (cmd == "never" || cmd == "normal" || cmd == "0") {
        if (toks.size() > 1U) {
            if (outErr) *outErr = "Unexpected extra argument after '" + toks[0] + "'";
            return false;
        }
        cfg.mode = SweetspotMode::Never;
        outCfg   = cfg;
        return true;
    }

    if (cmd == "seq") {
        if (toks.size() < 2U || toks.size() > 3U) {
            if (outErr) *outErr = "Usage: seq <pattern 0/1> [loop|hold|vanilla]";
            return false;
        }
        const std::string& pat = toks[1];
        if (pat.empty() || pat.size() > SweetspotConfig::kMaxSeqLen) {
            if (outErr) *outErr = "Sequence pattern length must be 1..64";
            return false;
        }
        cfg.mode   = SweetspotMode::Seq;
        cfg.seqLen = static_cast<std::uint8_t>(pat.size());
        for (std::size_t i = 0U; i < pat.size(); ++i) {
            const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(pat[i])));
            if (c == '1' || c == 's' || c == 'y') {
                cfg.seqPat[i] = 1U;
            } else if (c == '0' || c == 'n') {
                cfg.seqPat[i] = 0U;
            } else {
                if (outErr) *outErr = "Sequence pattern must only contain 0/1 (or s/n)";
                return false;
            }
        }
        cfg.seqEnd = SweetspotSeqEnd::Loop;
        if (toks.size() == 3U) {
            const std::string pol = sweetspot_detail::ToLowerAscii(toks[2]);
            if (pol == "loop") {
                cfg.seqEnd = SweetspotSeqEnd::Loop;
            } else if (pol == "hold") {
                cfg.seqEnd = SweetspotSeqEnd::Hold;
            } else if (pol == "vanilla" || pol == "off") {
                cfg.seqEnd = SweetspotSeqEnd::Vanilla;
            } else {
                if (outErr) *outErr = "Invalid seq end policy '" + toks[2] + "' (expected loop|hold|vanilla)";
                return false;
            }
        }
        outCfg = cfg;
        return true;
    }

    if (cmd == "rate") {
        if (toks.size() != 2U) {
            if (outErr) *outErr = "Usage: rate <0..100>";
            return false;
        }
        std::uint8_t pct = 0U;
        if (!sweetspot_detail::ParseRatePctToken(toks[1], pct)) {
            if (outErr) *outErr = "Invalid rate '" + toks[1] + "' (expected integer 0..100)";
            return false;
        }
        cfg.mode    = SweetspotMode::Rate;
        cfg.ratePct = pct;
        outCfg      = cfg;
        return true;
    }

    if (outErr) *outErr = "Unknown sweetspot mode '" + toks[0] + "' (expected vanilla|always|never|seq|rate)";
    return false;
}

inline std::string FormatSweetspotModeSpec(const SweetspotConfig& cfg) {
    switch (cfg.mode) {
        case SweetspotMode::Vanilla:
            return "vanilla";
        case SweetspotMode::Always:
            return "always";
        case SweetspotMode::Never:
            return "never";
        case SweetspotMode::Seq: {
            std::string out = "seq ";
            const std::size_t n = (cfg.seqLen <= SweetspotConfig::kMaxSeqLen)
                ? static_cast<std::size_t>(cfg.seqLen)
                : SweetspotConfig::kMaxSeqLen;
            for (std::size_t i = 0U; i < n; ++i) {
                out.push_back(cfg.seqPat[i] ? '1' : '0');
            }
            out.push_back(' ');
            switch (cfg.seqEnd) {
                case SweetspotSeqEnd::Loop:    out += "loop";    break;
                case SweetspotSeqEnd::Hold:    out += "hold";    break;
                case SweetspotSeqEnd::Vanilla: out += "vanilla"; break;
            }
            return out;
        }
        case SweetspotMode::Rate: {
            char buf[32]{};
            std::snprintf(buf, sizeof(buf), "rate %u", static_cast<unsigned>(cfg.ratePct));
            return std::string(buf);
        }
    }
    return "vanilla";
}

// Pure deterministic tie-break slot selector.
// Strict fairness guarantee: returns `false` (vanilla passthrough) whenever
// `cfg.mode == Vanilla`, `sweetCount == 0`, `normalCount == 0`, or an exhausted
// `Seq` with `Vanilla` end policy.
inline bool SelectSweetspotSlot(const SweetspotConfig& cfg,
                                const std::uint32_t* sweetSlots,
                                std::uint32_t sweetCount,
                                const std::uint32_t* normalSlots,
                                std::uint32_t normalCount,
                                SweetspotStats& ioStats,
                                SweetspotRngDrawFn drawFn,
                                void* drawCtx,
                                std::uint32_t& outChosenSlot) noexcept {
    if (cfg.mode == SweetspotMode::Vanilla) return false;
    if (!sweetSlots || !normalSlots || sweetCount == 0U || normalCount == 0U) return false;

    int wantSweet = -1; // 1 = sweet, 0 = normal, -1 = passthrough vanilla
    switch (cfg.mode) {
        case SweetspotMode::Always:
            wantSweet = 1;
            break;
        case SweetspotMode::Never:
            wantSweet = 0;
            break;
        case SweetspotMode::Seq: {
            if (cfg.seqLen == 0U || cfg.seqLen > SweetspotConfig::kMaxSeqLen) {
                return false;
            }
            const std::uint64_t cur = ioStats.seqCursor;
            if (cur < cfg.seqLen) {
                wantSweet = (cfg.seqPat[cur] != 0U) ? 1 : 0;
                ioStats.seqCursor = cur + 1ULL;
            } else {
                switch (cfg.seqEnd) {
                    case SweetspotSeqEnd::Loop: {
                        const std::size_t idx = static_cast<std::size_t>(cur % cfg.seqLen);
                        wantSweet = (cfg.seqPat[idx] != 0U) ? 1 : 0;
                        ioStats.seqCursor = cur + 1ULL;
                        break;
                    }
                    case SweetspotSeqEnd::Hold:
                        wantSweet = (cfg.seqPat[cfg.seqLen - 1U] != 0U) ? 1 : 0;
                        ioStats.seqCursor = cur + 1ULL;
                        break;
                    case SweetspotSeqEnd::Vanilla:
                        return false;
                }
            }
            break;
        }
        case SweetspotMode::Rate: {
            if (cfg.ratePct == 0U) {
                wantSweet = 0;
            } else if (cfg.ratePct >= 100U) {
                wantSweet = 1;
            } else {
                const std::uint32_t r = drawFn ? drawFn(drawCtx) : 0U;
                wantSweet = ((r % 100U) < static_cast<std::uint32_t>(cfg.ratePct)) ? 1 : 0;
            }
            break;
        }
        case SweetspotMode::Vanilla:
        default:
            return false;
    }

    if (wantSweet < 0) return false;

    if (wantSweet > 0) {
        if (sweetCount == 1U) {
            outChosenSlot = sweetSlots[0];
        } else {
            const std::uint32_t r = drawFn ? drawFn(drawCtx) : 0U;
            outChosenSlot = sweetSlots[r % sweetCount];
        }
        ++ioStats.mixedTieBreaks;
        ++ioStats.sweetWins;
    } else {
        if (normalCount == 1U) {
            outChosenSlot = normalSlots[0];
        } else {
            const std::uint32_t r = drawFn ? drawFn(drawCtx) : 0U;
            outChosenSlot = normalSlots[r % normalCount];
        }
        ++ioStats.mixedTieBreaks;
        ++ioStats.normalWins;
    }
    return true;
}

// Pure read-only inline equivalent of `FUN_140462700` (`0x140462700..0x14046271C`)
// as called from `dispatchHit` (`0x1412DA96D..0x1412DA97B`):
//   collIndex = *(attNode + 0x98), idx = *(uint32_t*)(collIndex + 0x30)
//   resHolder = *(attNode + 0xC8), count = *(uint32_t*)(resHolder + 0xB8)
//   if (idx < count) nodePl = (*(cCollNodePl***)(resHolder + 0xC8))[idx]
inline bool TryResolveCollNodePlSEH(std::uintptr_t attNode,
                                    std::uintptr_t& outNodePl) noexcept {
    outNodePl = 0U;
    if (!sweetspot_detail::IsSweetUserPtr(attNode)) return false;
    __try {
        const std::uintptr_t collIndex = *reinterpret_cast<const std::uintptr_t*>(
            attNode + addr::kOffCNodeCollIndex);
        const std::uintptr_t resHolder = *reinterpret_cast<const std::uintptr_t*>(
            attNode + addr::kOffCNodeResPlHolder);
        if (!sweetspot_detail::IsSweetUserPtr(collIndex) ||
            !sweetspot_detail::IsSweetUserPtr(resHolder)) {
            return false;
        }
        const std::uint32_t idx   = *reinterpret_cast<const std::uint32_t*>(
            collIndex + addr::kOffCollIndexPlNodeIdx);
        const std::uint32_t count = *reinterpret_cast<const std::uint32_t*>(
            resHolder + addr::kOffResPlHolderCount);
        if (static_cast<std::int32_t>(idx) < 0 || idx >= count) {
            return false;
        }
        const std::uintptr_t arr = *reinterpret_cast<const std::uintptr_t*>(
            resHolder + addr::kOffResPlHolderArray);
        if (!sweetspot_detail::IsSweetUserPtr(arr)) {
            return false;
        }
        const std::uintptr_t nodePl = *reinterpret_cast<const std::uintptr_t*>(
            arr + static_cast<std::size_t>(idx) * sizeof(std::uintptr_t));
        if (!sweetspot_detail::IsSweetUserPtr(nodePl)) {
            return false;
        }
        outNodePl = nodePl;
        return true;
    } __except (1) {
        outNodePl = 0U;
        return false;
    }
}

// Inspects `cpObjCollision::consumeContacts` (`0x1412DEF10`) stack frame at
// `call 0x142174E30` (`RVA 0x012DF4E9`):
//   - `callerRbx` == `cpObjCol` (saved at `0x1412DEF2A: mov rbx, rcx`)
//   - `tieCount`  == `callerRegs->rsi` (`esi`, >= 2 && <= 128)
//   - `tieIndices[0..tieCount-1]` (`uint32_t`) at `[rbp + 0x3C0]`
//   - `validRecs[0..127]` (`ContactRecord*`) at `[rbp - 0x40]`
// Verifies local-player weapon ownership + sweetspot mult > 1.0001f + strict
// `ContactRecord` array bounds, and classifies every tie-break slot into
// `sweetSlots` vs `normalSlots`.
// Returns `true` ONLY when BOTH `sweetCount > 0` AND `normalCount > 0` AND
// `unknownCount == 0`.
inline bool ClassifySweetspotTieGroupSEH(std::uintptr_t exeBase,
                                         std::uintptr_t exeEnd,
                                         std::uintptr_t cpObjCol,
                                         std::uintptr_t callerRbp,
                                         std::uint32_t  tieCount,
                                         std::uintptr_t callerRbx,
                                         SweetspotTieGroup& outGroup) noexcept {
    outGroup = SweetspotTieGroup{};
    if (tieCount < 2U || tieCount > addr::kObjColContactMax) return false;
    if (!sweetspot_detail::IsSweetUserPtr(cpObjCol) ||
        !sweetspot_detail::IsSweetUserPtr(callerRbp)) {
        return false;
    }
    if (callerRbx != 0U && callerRbx != cpObjCol) return false;

    const std::uintptr_t pl = sweetspot_detail::FindLocalPlayerForSweetspotSEH(exeBase, exeEnd);
    if (!sweetspot_detail::IsSweetUserPtr(pl)) return false;

    __try {
        const std::uint32_t plAlive = *reinterpret_cast<const std::uint32_t*>(
            pl + addr::kOffUnitAliveFlags);
        if ((plAlive & 0x0EU) == 0U) return false;

        // 1. Collect local player & weapon unit pointers (`uPlayer` / `wpMain` / `wpSub` / `wpAux`).
        //    NOTE: In `cpObjCollision::consumeContacts`, `cpObjCol` (`rbx`) is the DEFENDER's collision
        //    component (e.g. `uEm013` Fatalis), while the ATTACKER owns `attNode` (`rec + 0x08`) via
        //    `attObjCol = *(attNode + 0x78)` -> `attOwnerUnit = *(attObjCol + 0x1A8)` (verified in
        //    `dispatchHit` @ `0x1412DA9AD..0x1412DA9C4`)!
        const std::uintptr_t wpMain = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffPlWeapon);
        std::uintptr_t wpSub = 0U;
        if (sweetspot_detail::IsSweetUserPtr(wpMain)) {
            wpSub = *reinterpret_cast<const std::uintptr_t*>(wpMain + addr::kOffWpSubModel);
        }
        const std::uintptr_t wpAux = *reinterpret_cast<const std::uintptr_t*>(pl + addr::kOffPlWeaponAux);

        // 2. Check active weapon sweetspot multiplier (`*(float*)(*(pl+0x7810)+0x35C) > 1.0001f`)
        const std::uintptr_t wpParam = *reinterpret_cast<const std::uintptr_t*>(
            pl + addr::kOffPlWeaponParam);
        if (!sweetspot_detail::IsSweetUserPtr(wpParam)) return false;
        const float sweetMult = *reinterpret_cast<const float*>(
            wpParam + addr::kOffWpParamSweetspotMult);
        if (!std::isfinite(sweetMult) || sweetMult <= 1.0001f) return false;

        // 3. Classify every tie-break slot against `cCollNodePl + 0x20` (`int16_t[2]`)
        //    and verify EVERY slot's attacker node belongs to the local player/weapon!
        const std::uintptr_t contactBase = cpObjCol + addr::kOffObjColContactArray;
        const std::uintptr_t contactEnd  = contactBase +
            static_cast<std::size_t>(addr::kObjColContactMax) * addr::kObjColContactStride;

        const std::uintptr_t tieIndicesBase = static_cast<std::uintptr_t>(
            static_cast<std::intptr_t>(callerRbp) + addr::kConsumeContactsOffTieIndices);
        const std::uintptr_t validRecsBase  = static_cast<std::uintptr_t>(
            static_cast<std::intptr_t>(callerRbp) + addr::kConsumeContactsOffValidRecs);
        if (!sweetspot_detail::IsSweetUserPtr(tieIndicesBase) ||
            !sweetspot_detail::IsSweetUserPtr(validRecsBase)) {
            return false;
        }

        for (std::uint32_t slot = 0U; slot < tieCount; ++slot) {
            const std::uint32_t validIdx = *reinterpret_cast<const std::uint32_t*>(
                tieIndicesBase + static_cast<std::size_t>(slot) * sizeof(std::uint32_t));
            if (validIdx >= addr::kObjColContactMax) {
                return false;
            }
            const std::uintptr_t rec = *reinterpret_cast<const std::uintptr_t*>(
                validRecsBase + static_cast<std::size_t>(validIdx) * sizeof(std::uintptr_t));
            if (rec < contactBase || rec >= contactEnd ||
                ((rec - contactBase) % addr::kObjColContactStride) != 0U) {
                return false;
            }

            const std::uintptr_t attNode = *reinterpret_cast<const std::uintptr_t*>(
                rec + addr::kOffContactRecAttNode);
            const std::uintptr_t attGeom = *reinterpret_cast<const std::uintptr_t*>(
                rec + addr::kOffContactRecAttGeom);
            if (!sweetspot_detail::IsSweetUserPtr(attNode) ||
                !sweetspot_detail::IsSweetUserPtr(attGeom)) {
                ++outGroup.unknownCount;
                continue;
            }

            // Attacker ownership guard (`attNode->+0x78` -> `attObjCol->+0x1A8`) + attack hitbox guard (`+0xA8 != 0`)
            const std::uintptr_t attObjCol = *reinterpret_cast<const std::uintptr_t*>(
                attNode + addr::kOffCNodeParentColl);
            if (!sweetspot_detail::IsSweetUserPtr(attObjCol)) {
                return false;
            }
            const std::uintptr_t attOwnerUnit = *reinterpret_cast<const std::uintptr_t*>(
                attObjCol + addr::kOffObjColOwnerUnit);
            const bool isLocalAttacker =
                (attOwnerUnit == pl) ||
                (sweetspot_detail::IsSweetUserPtr(wpMain) && attOwnerUnit == wpMain) ||
                (sweetspot_detail::IsSweetUserPtr(wpSub)  && attOwnerUnit == wpSub)  ||
                (sweetspot_detail::IsSweetUserPtr(wpAux)  && attOwnerUnit == wpAux);
            if (!isLocalAttacker) {
                return false;
            }
            const std::uintptr_t attParam = *reinterpret_cast<const std::uintptr_t*>(
                attNode + addr::kOffCNodeAttackParam);
            if (attParam == 0U) {
                return false;
            }

            const std::uintptr_t srcGeom = *reinterpret_cast<const std::uintptr_t*>(
                attGeom + addr::kOffCGeomResGeom);
            if (!sweetspot_detail::IsSweetUserPtr(srcGeom)) {
                ++outGroup.unknownCount;
                continue;
            }

            std::uintptr_t nodePl = 0U;
            if (!TryResolveCollNodePlSEH(attNode, nodePl)) {
                ++outGroup.unknownCount;
                continue;
            }

            const std::int16_t s0 = *reinterpret_cast<const std::int16_t*>(
                nodePl + addr::kOffCollNodePlSweetspotIdx);
            const std::int16_t s1 = *reinterpret_cast<const std::int16_t*>(
                nodePl + addr::kOffCollNodePlSweetspotIdx + 2U);
            const std::uint16_t attGeomIdx = *reinterpret_cast<const std::uint16_t*>(
                srcGeom + addr::kOffCollGeomIndex);

            const bool isSweet =
                (s0 >= 0 && attGeomIdx == static_cast<std::uint16_t>(s0)) ||
                (s1 >= 0 && attGeomIdx == static_cast<std::uint16_t>(s1));
            if (isSweet) {
                outGroup.sweetSlots[outGroup.sweetCount++] = slot;
            } else {
                outGroup.normalSlots[outGroup.normalCount++] = slot;
            }
        }

        outGroup.tieCount = tieCount;
        return (outGroup.sweetCount > 0U &&
                outGroup.normalCount > 0U &&
                outGroup.unknownCount == 0U);
    } __except (1) {
        outGroup = SweetspotTieGroup{};
        return false;
    }
}

} // namespace tas
