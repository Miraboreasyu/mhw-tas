#pragma once
// ============================================================================
//  MHW:I 15.23 TAS Core — Deterministic Scope-MT Fast-Forward Controller
//  Pure C++17, zero-<windows.h>, offline-testable gating, thread clamping,
//  snow-map RNG exemption list, and foreign-thread RNG tripwire state.
//
//  Architecture (Tier 1a + Tier 1b, 0-ULP determinism verified by audit):
//    During active Turbo FF in Playing / Verify10 — OR during unpaused non-SlowMo
//    1x Recording / Playing when `ff_mt_1x` is `on` or `auto`-latched on CPU overload
//    (Verify10 1x trials ALWAYS remain strictly 1T serial; NEVER Idle / Paused /
//    SlowMo / Restart / Load) — selected provably-safe main-thread sub-scopes
//    transiently restore `sMain+0xCC mThreadNum` (NEVER `+0xD0`!) or
//    `sUmbra+0x30A418` for the duration of a single function call and
//    unconditionally restore `1` via SEH `__finally` before returning:
//      Tier 1a (default ON):
//        - Hook #9  `sMhRender::move`         @ 0x0229A080 (requires Patch P1)
//        - Hook #10 `sUmbra::shadowCull`      @ 0x026E4280 (`sUmbra+0x30A418`)
//        - Hook #12 `sMhScene::move`          @ 0x02283BA0 (`sMain+0xCC`)
//        - Hook #13 `sMhSpeedTree.v30`        @ 0x026D9090 (`sMain+0xCC`)
//      Tier 1b (opt-in):
//        - All Tier 1a scopes PLUS
//        - Hook #11 `sUmbra::cameraCull`      @ 0x026E3D20 (`sUmbra+0x30A418`)
//      Strictly Serial (`kFfMtUnitMoveAfterAllowMask = 0ULL`):
//        - Hook #14 `sMhUnit.v50` (moveAfter) @ 0x0221B400 — disabled in Tier1a/1b
//          because character `moveAfter` (`uEnemy` L8, `uPlayer` L10, `uOtomo`/`uNpc`
//          L12 via `0x141BFE980 -> cpContactManager -> cMhEfcParam::ctor ->
//          sEffect::createEffect +0x0232FFDF`) spawns real simulation `uMhEffect`
//          units with global `MtRandom` (`src=1`), and all 64 lines total only ~2.26%.
//
//  Safety net:
//    A MIRA v3.5 global RNG observer checks every RNG draw; if any foreign
//    (non-main) thread draws RNG while any FF-MT scope is active — outside
//    the 5 verified Hoarfrost Reach `nSnowParticle::update` cosmetic private-
//    MtRandom RVAs and Render-only `MtRandom`-family (`src=1..6`) draws inside
//    Hook #15 (`cGUIObjEffect::vft+0x78 @ 0x00B964A0`, tracked per-thread via
//    SEH depth counter) — the tripwire immediately disables FF-MT and records
//    the offending RVA + 1-shot stack.
// ============================================================================
#include "tas_config_macros.h"
#include "tas_ff_mt_auto.h"

#include <atomic>
#include <cctype>
#include <cstddef>
#include <cstdint>

namespace tas {

enum class TasFfMtMode : std::uint8_t {
    Off    = 0, // Pure single-threaded FF (legacy baseline)
    Tier1a = 1, // Default ON: RenderMove (w/ Patch P1) + UmbraShadow + SceneMove + SpeedTree
    Tier1b = 2  // Opt-in: Tier 1a + UmbraCameraCull
};

enum FfMtScope : std::size_t {
    kFfMtScopeRenderMove    = 0,
    kFfMtScopeUmbraShadow   = 1,
    kFfMtScopeUmbraCamera   = 2,
    kFfMtScopeSceneMove     = 3,
    kFfMtScopeSpeedTree     = 4,
    kFfMtScopeInstancingV50 = 5,
    kFfMtScopeMoveLine15    = 6,
    kFfMtScopeMoveLine10    = 7,
    kFfMtScopeMoveLine19    = 8,
    kFfMtScopeMoveLine34    = 9,
    kFfMtScopeCount         = 10
};

constexpr std::uint32_t kFfMtThreadsAuto             = 0U;
constexpr std::uint32_t kFfMtMinThreads              = 2U;
constexpr std::uint32_t kFfMtAutoMaxThreads          = 8U;  // Default `auto` cap: min(8, availablePoolThreads)
constexpr std::uint32_t kFfMtMaxThreads              = 15U; // Manual override ceiling (`2..15`, clamped to live workers)
constexpr std::uint32_t kFfMtMaxUmbraThreads         = 4U;  // sUmbra+0x30A358 allocates at most 4 worker slots
constexpr std::uint32_t kFfMtMoveLineMax             = 64U;
constexpr std::uint32_t kFfMtLine10Index             = 10U;
constexpr std::uint32_t kFfMtLine15Index             = 15U;
constexpr std::uint32_t kFfMtLine10MinPureBatch      = 16U; // Minimum pure uBind* batch on Line 10 to dispatch via executeJob
constexpr std::uint32_t kFfMtLine15MinPureBatch      = 16U; // Minimum pure unit batch on Line 15 to dispatch via executeJob
constexpr std::uint32_t kFfMtLine19Index             = 19U;
constexpr std::uint32_t kFfMtLine34Index             = 34U;
constexpr std::uint32_t kFfMtLine19MinPureBatch      = 16U; // Minimum pure uMhEffect/uBindMhEffect batch on Line 19
constexpr std::uint32_t kFfMtLine34MinPureBatch      = 16U; // Minimum pure uMhEffect/uBindMhEffect batch on Line 34
constexpr std::uint64_t kNetMoveOnlineLobbyIntervalMs = 100ULL; // 10 Hz Steam heartbeat ceiling for solo quests in online lobby

// Exact 32-byte `sMain::executeJob @ 0x14225E840` job item layout (verified @ 0x14221B285..0x14221B294).
struct UnitJobItem {
    std::uintptr_t arg0  = 0U; // cUnit*
    std::uintptr_t fn    = 0U; // cUnit::genericMove @ 0x142228F50
    std::uintptr_t pad10 = 0U;
    std::uint32_t  flags = 0U; // 0
    std::uint32_t  pad1C = 0U;
};
static_assert(sizeof(UnitJobItem) == 32U, "UnitJobItem must match 32-byte MHW executeJob entry");

enum class Line15UnitKind : std::uint8_t {
    Other                   = 0,
    GimmickModel            = 1, // uGimmickModel::vft (0x1434543C8), inherits uMhModel::move @ 0x141FBCCD0
    GimmickSpeedTree        = 2, // uGimmickSpeedTree::vft (0x143454690), uGimmickSpeedTree::move @ 0x141CF0A80
    IvyRope                 = 3, // uIvyRope::vft (0x143493160), uIvyRope::move @ 0x141F7FDD0
    BindBaseModelInstance   = 4, // uBindBaseModelInstance::vft (0x14341F728)
    BindSpeedTree           = 5, // uBindSpeedTree::vft (0x14341FAE8)
    BindBaseModelNoInstance = 6, // uBindBaseModelNoInstance::vft (0x14341F920)
    BindSpeedTreeNoInstance = 7  // uBindSpeedTreeNoInstance::vft (0x14341FCE0)
};

// Pure helper checking `uMhModel` pre/post/tail callback slots (`+0x8F8/+0x928/+0x958`):
// `uMhModel::ctor @ 0x141FBC60D..0x141FBC687` unconditionally sets count=1, target=unit, fn[0]=defaultThunk.
inline bool IsDefaultMhModelCbPure(std::uint64_t count,
                                   std::uintptr_t target,
                                   std::uintptr_t fn0,
                                   std::uintptr_t unit,
                                   std::uintptr_t expectedDefaultFn) noexcept {
    if (count == 0ULL) return true;
    return (count == 1ULL) && (target == unit) && (fn0 == expectedDefaultFn);
}

// Pure, offline-testable Line 15 & Line 10 split-pass purity predicate (0-ULP proof):
//   - uGimmickSpeedTree: !hasActiveColl && compListPure (every +0x88 node is pure-inactive cpObjCollision)
//   - uGimmickModel: !hasActiveColl && compListPure (pure-inactive cpObjCollision / empty cpChainManager)
//                    && customMode (+0x561) == 0 && secondaryCtrl (+0x6B0) == 0
//                    && pre/post/tail callbacks are 0 or ctor default thunks
//                    && extraCtrl (+0x9B8) == 0 && chainMgr (+0x9D8) is null or empty cpChainManager
//   - uIvyRope: idle/ungrabbed only (state +0x600 == 0 && parent +0x568 == 0);
//               `uIvyRope::move @ 0x141F7FDD0` NEVER walks `unit + 0x88` (`cpRope`), so compList is ignored!
//   - uBindBaseModelInstance / uBindSpeedTree: compListPure (idle cpBindInstanceController / inactive
//               cpBindConstraintLightController) && bindDirtyFlag == 0 && bindCtrlPure (direct ctrl idle/null)
//   - uBindBaseModelNoInstance / uBindSpeedTreeNoInstance: compListPure
//   - Any other class (incl. uPlayer, uOtomo, uHumanClaw) or active/dirty unit stays in the strict-order serial tail.
struct Line15UnitPurityInput {
    Line15UnitKind kind           = Line15UnitKind::Other;
    std::uintptr_t compListHead   = 0U;   // *(uintptr_t*)(unit + 0x88) (diagnostic counter)
    bool           compListPure   = true; // validated by SEH walker of unit + 0x88 (+0x10 next)
    bool           hasActiveColl  = false;
    std::uint8_t   customModeFlag = 0U;   // *(uint8_t*)(unit + 0x561) [uGimmickModel]
    std::uintptr_t secondaryCtrl  = 0U;   // *(uintptr_t*)(unit + 0x6B0) [uGimmickModel]
    std::uint64_t  preCbCount     = 0U;   // *(uint64_t*)(unit + 0x920) [diagnostic]
    std::uint64_t  postCbCount    = 0U;   // *(uint64_t*)(unit + 0x950) [diagnostic]
    std::uint64_t  tailCbCount    = 0U;   // *(uint64_t*)(unit + 0x980) [diagnostic]
    bool           preCbPure      = true; // IsDefaultMhModelCbPure(+0x920/+0x8F8/+0x900)
    bool           postCbPure     = true; // IsDefaultMhModelCbPure(+0x950/+0x928/+0x930)
    bool           tailCbPure     = true; // IsDefaultMhModelCbPure(+0x980/+0x958/+0x960)
    std::uintptr_t extraCtrl      = 0U;   // *(uintptr_t*)(unit + 0x9B8) [uGimmickModel]
    bool           chainMgrPure   = true; // *(uintptr_t*)(unit + 0x9D8) == 0 or empty cpChainManager
    std::uint32_t  ivyState       = 0U;   // *(uint32_t*)(unit + 0x600) [uIvyRope]
    std::uintptr_t ivyParent      = 0U;   // *(uintptr_t*)(unit + 0x568) [uIvyRope]
    std::uint8_t   bindDirtyFlag  = 0U;   // +0x550 (BindBaseModelInstance) / +0x570 (BindSpeedTree)
    bool           bindCtrlPure   = true; // +0x560 / +0x580 == 0 or idle cpBindInstanceController
};

inline bool IsLine15UnitPureForMt(const Line15UnitPurityInput& in) noexcept {
    switch (in.kind) {
    case Line15UnitKind::GimmickSpeedTree:
        return in.compListPure && !in.hasActiveColl;
    case Line15UnitKind::GimmickModel:
        return in.compListPure &&
               !in.hasActiveColl &&
               in.customModeFlag == 0U &&
               in.secondaryCtrl == 0U &&
               in.preCbPure &&
               in.postCbPure &&
               in.tailCbPure &&
               in.extraCtrl == 0U &&
               in.chainMgrPure;
    case Line15UnitKind::IvyRope:
        return in.ivyState == 0U && in.ivyParent == 0U;
    case Line15UnitKind::BindBaseModelInstance:
    case Line15UnitKind::BindSpeedTree:
        return in.compListPure && in.bindDirtyFlag == 0U && in.bindCtrlPure;
    case Line15UnitKind::BindBaseModelNoInstance:
    case Line15UnitKind::BindSpeedTreeNoInstance:
        return in.compListPure;
    default:
        return false;
    }
}

// Stage P2-B VFX split-pass purity predicate (Line 19 & Line 34 ONLY; NEVER Line 10/15):
//   - Whitelist ONLY uMhEffect (+0x03498318) and uBindMhEffect (+0x031EB888, inherits uMhEffect, sizeof=0x6B0).
//   - uEpv (+0x03512F30) MUST stay strictly serial (timer expiry spawns child uEffect via sMhEffect->vft[+0x108]).
//   - Requires unit+0x88 == 0 (no attached cpWwise* or custom components),
//     byte[unit+0x5E0] == 0 (no decal update 0x141FAFA00),
//     byte[unit+0x5E2] != 0 (1-shot decal scan 0x141FB0040 already finished),
//     qword[unit+0x5F8] == 0 (no attached cWwiseContainer* touched by 0x141FAF880/0x141FAF400), and
//     dword[unit+0x650] == 0 (no SE trigger array entries).
enum class VfxUnitKind : std::uint8_t {
    Other        = 0,
    MhEffect     = 1,
    BindMhEffect = 2
};

struct VfxUnitPurityInput {
    VfxUnitKind    kind           = VfxUnitKind::Other;
    std::uintptr_t compListHead   = 0U; // *(uintptr_t*)(unit + 0x88)
    std::uint8_t   decalActive    = 0U; // *(uint8_t*)(unit + 0x5E0)
    std::uint8_t   decalInited    = 0U; // *(uint8_t*)(unit + 0x5E2)
    std::uintptr_t wwiseContainer = 0U; // *(uintptr_t*)(unit + 0x5F8) (cWwiseContainer*)
    std::uint32_t  seTriggerCount = 0U; // *(uint32_t*)(unit + 0x650) (MtArray<SeElement*> count)
};

inline bool IsVfxUnitPureForMt(const VfxUnitPurityInput& in) noexcept {
    return (in.kind == VfxUnitKind::MhEffect || in.kind == VfxUnitKind::BindMhEffect) &&
           in.compListHead == 0U &&
           in.decalActive == 0U &&
           in.decalInited != 0U &&
           in.wwiseContainer == 0U &&
           in.seTriggerCount == 0U;
}
constexpr std::size_t   kFfMtMaxTripFrames          = 16U;

inline constexpr std::uint32_t FfMtScopeBit(FfMtScope scope) noexcept {
    return (scope < kFfMtScopeCount) ? (1U << static_cast<std::uint32_t>(scope)) : 0U;
}

inline const char* FfMtScopeShortName(std::size_t scope) noexcept {
    static constexpr const char* kShortNames[kFfMtScopeCount] = {
        "Render", "UmbraSh", "UmbraCam", "Scene", "SpeedTree", "InstV50", "MoveL15", "MoveL10",
        "MoveL19", "MoveL34"
    };
    return (scope < kFfMtScopeCount) ? kShortNames[scope] : "?";
}

inline void FormatFfMtScopeMask(std::uint32_t mask, char* buf, std::size_t bufSz) noexcept {
    if (!buf || bufSz == 0U) return;
    std::size_t pos = 0U;
    auto appendStr = [&](const char* s) noexcept {
        while (s && *s && pos + 1U < bufSz) {
            buf[pos++] = *s++;
        }
    };
    bool any = false;
    for (std::size_t i = 0U; i < kFfMtScopeCount; ++i) {
        if ((mask & (1U << static_cast<std::uint32_t>(i))) != 0U) {
            if (any) appendStr("|");
            appendStr(FfMtScopeShortName(i));
            any = true;
        }
    }
    if (!any) appendStr("none");
    buf[pos] = '\0';
}

// Re-entrancy-safe, lock-free active-scope bitmask & total depth tracker.
// Mutated exclusively on the main sim thread inside SEH scope wrappers;
// read lock-free on any thread inside `OnGlobalRngObserver`.
struct FfMtScopeState {
    std::atomic<std::uint32_t> totalDepth{ 0U };
    std::atomic<std::uint32_t> activeMask{ 0U };
    std::atomic<std::uint32_t> perScopeDepth[kFfMtScopeCount]{};

    void Reset() noexcept {
        totalDepth.store(0U, std::memory_order_release);
        activeMask.store(0U, std::memory_order_release);
        for (std::size_t i = 0U; i < kFfMtScopeCount; ++i) {
            perScopeDepth[i].store(0U, std::memory_order_release);
        }
    }

    void Enter(FfMtScope scope) noexcept {
        if (scope >= kFfMtScopeCount) return;
        const std::uint32_t prev = perScopeDepth[scope].fetch_add(1U, std::memory_order_acq_rel);
        if (prev == 0U) {
            activeMask.fetch_or(FfMtScopeBit(scope), std::memory_order_acq_rel);
        }
        // Increment totalDepth LAST so any worker observing Depth() > 0 sees the activeMask bit.
        totalDepth.fetch_add(1U, std::memory_order_acq_rel);
    }

    void Leave(FfMtScope scope) noexcept {
        if (scope >= kFfMtScopeCount) return;
        // Decrement totalDepth FIRST before clearing the activeMask bit.
        totalDepth.fetch_sub(1U, std::memory_order_acq_rel);
        const std::uint32_t prev = perScopeDepth[scope].fetch_sub(1U, std::memory_order_acq_rel);
        if (prev == 1U) {
            activeMask.fetch_and(~FfMtScopeBit(scope), std::memory_order_acq_rel);
        }
    }

    std::uint32_t Depth() const noexcept {
        return totalDepth.load(std::memory_order_acquire);
    }

    std::uint32_t ActiveMask() const noexcept {
        return activeMask.load(std::memory_order_acquire);
    }
};

// Lock-free 1-shot diagnostic payload captured on the FIRST foreign-thread RNG trip.
struct FfMtTripDiag {
    bool           valid         = false;
    std::uint32_t  rva           = 0U;
    std::uint32_t  origRva       = 0U;
    std::uint32_t  srcKind       = 0U;
    std::uint32_t  scopeMask     = 0U;
    std::uint32_t  scopeDepth    = 0U;
    std::uint32_t  unitV50Line   = 0xFFFFFFFFU;
    std::uint32_t  tid           = 0U;
    std::uint32_t  mainTid       = 0U;
    std::uint32_t  mainThreadsCC = 0U;
    std::uint32_t  mainThreadsD0 = 0U;
    std::uint32_t  workerIdx     = 0U; // 1..31 if matched sMain worker slot, else 0
    std::uint32_t  frameCount    = 0U; // <= kFfMtMaxTripFrames
    std::uintptr_t frames[kFfMtMaxTripFrames]{};
};

// Verified 15.23 RVAs of the 5 cosmetic `nSnowParticle::update` (`0x1423EDF00`)
// private-MtRandom draws executed on worker threads inside `sMhScene::move`.
// Zero gameplay state reads snow particles; exempted from foreign-thread RNG tripwire.
inline constexpr std::uint32_t kFfMtExemptSnowRngRvas[] = {
    0x023EE001U,
    0x023EE00AU,
    0x023EE02CU,
    0x023EE045U,
    0x023EE05EU
};
constexpr std::size_t kFfMtExemptSnowRngRvaCount =
    sizeof(kFfMtExemptSnowRngRvas) / sizeof(kFfMtExemptSnowRngRvas[0]);

inline bool IsFfMtExemptSnowRngRva(std::uint32_t rva) noexcept {
    for (std::uint32_t ex : kFfMtExemptSnowRngRvas) {
        if (ex == rva) return true;
    }
    return false;
}

// Dynamic Render-only `cGUIObjEffect::vft+0x78` (`0x140B964A0`, Hook #15)
// VFX exemption for all `nEffect` modules (`uMhEffect::move` on isolated GUI
// MoveLine 0x18 / groupBits 0x40000000). Every `nEffect` particle/emitter
// module draws purely cosmetic VFX randomness from `MtRandom` (`src 1..6`:
// global/private `nrand`, `ctor(seed)`, `ctor_default`, `srand`, `randUnitSphere`).
// Zero gameplay consumers; MIRA TAKEOVER isolates every callSiteRva in its own
// `SlotSpinGuard`-protected slot. Strictly requires ALL THREE predicates:
//   1. Current worker thread is actively inside Hook #15 (`guiObjEffectDrawDepth > 0`)
//   2. Active FF-MT scope mask is PURELY `kFfMtScopeRenderMove` (never Scene/UnitV50/etc.)
//   3. Source kind is in the `MtRandom` family (`1..6`), rejecting `std::_Random_device` (7),
//      `mt19937` (8..10), `CRT rand()` (11), and unknown (0).
constexpr std::uint32_t kFfMtMtRandomSrcMin = 1U; // kMhwRngSrcMtNrandGlobal
constexpr std::uint32_t kFfMtMtRandomSrcMax = 6U; // kMhwRngSrcMtSphere

inline bool IsFfMtMtRandomSrc(std::uint32_t srcKind) noexcept {
    return srcKind >= kFfMtMtRandomSrcMin && srcKind <= kFfMtMtRandomSrcMax;
}

inline bool IsFfMtExemptGuiEffectVfxRng(std::uint32_t srcKind,
                                        std::uint32_t scopeMask,
                                        std::uint32_t guiObjEffectDrawDepth) noexcept {
    return guiObjEffectDrawDepth > 0U &&
           scopeMask == FfMtScopeBit(kFfMtScopeRenderMove) &&
           IsFfMtMtRandomSrc(srcKind);
}

// Line 19 / Line 34 VFX MoveLine (`uMhEffect` / `uBindMhEffect`) MtRandom exemption.
// Requires ALL THREE predicates:
//   1. Worker thread is inside `VfxUnitMoveTrampoline` (`vfxUnitMoveDepth > 0`)
//   2. Active FF-MT scope mask is PURELY `kFfMtScopeMoveLine19` or `kFfMtScopeMoveLine34`
//   3. Source kind is in the `MtRandom` family (`1..6`, rejecting `std::_Random_device` / `mt19937` / CRT)
inline bool IsFfMtExemptVfxMoveLineRng(std::uint32_t srcKind,
                                       std::uint32_t scopeMask,
                                       std::uint32_t vfxUnitMoveDepth) noexcept {
    return vfxUnitMoveDepth > 0U &&
           (scopeMask == FfMtScopeBit(kFfMtScopeMoveLine19) ||
            scopeMask == FfMtScopeBit(kFfMtScopeMoveLine34)) &&
           IsFfMtMtRandomSrc(srcKind);
}

inline const char* FfMtModeName(TasFfMtMode mode) noexcept {
    switch (mode) {
    case TasFfMtMode::Off:    return "off";
    case TasFfMtMode::Tier1a: return "tier1a";
    case TasFfMtMode::Tier1b: return "tier1b";
    default:                  return "off";
    }
}

inline const char* FfMtScopeName(std::size_t scope) noexcept {
    static constexpr const char* kNames[kFfMtScopeCount] = {
        "RenderMove", "UmbraShadow", "UmbraCamera", "SceneMove", "SpeedTree", "InstancingV50", "MoveLine15", "MoveLine10",
        "MoveLine19", "MoveLine34"
    };
    return (scope < kFfMtScopeCount) ? kNames[scope] : "?";
}

namespace detail {
inline bool FfMtStrIEqAscii(const char* a, const char* b) noexcept {
    if (!a || !b) return false;
    while (*a && *b) {
        const auto ca = static_cast<unsigned char>(*a++);
        const auto cb = static_cast<unsigned char>(*b++);
        if (std::tolower(ca) != std::tolower(cb)) return false;
    }
    return *a == '\0' && *b == '\0';
}
} // namespace detail

inline bool ParseFfMtMode(const char* raw, TasFfMtMode& out, bool allowNumeric = true) noexcept {
    if (!raw || raw[0] == '\0') return false;
    if (detail::FfMtStrIEqAscii(raw, "off") ||
        (allowNumeric && detail::FfMtStrIEqAscii(raw, "0")) ||
        detail::FfMtStrIEqAscii(raw, "false") ||
        detail::FfMtStrIEqAscii(raw, "none") ||
        detail::FfMtStrIEqAscii(raw, "st")) {
        out = TasFfMtMode::Off;
        return true;
    }
    if (detail::FfMtStrIEqAscii(raw, "tier1a") ||
        detail::FfMtStrIEqAscii(raw, "1a") ||
        detail::FfMtStrIEqAscii(raw, "on") ||
        (allowNumeric && detail::FfMtStrIEqAscii(raw, "1")) ||
        detail::FfMtStrIEqAscii(raw, "true") ||
        detail::FfMtStrIEqAscii(raw, "default")) {
        out = TasFfMtMode::Tier1a;
        return true;
    }
    if (detail::FfMtStrIEqAscii(raw, "tier1b") ||
        detail::FfMtStrIEqAscii(raw, "1b") ||
        detail::FfMtStrIEqAscii(raw, "all") ||
        (allowNumeric && detail::FfMtStrIEqAscii(raw, "2"))) {
        out = TasFfMtMode::Tier1b;
        return true;
    }
    return false;
}

// Clamps a persisted / user-requested thread count:
//   0 => Auto (use full available worker pool up to kFfMtMaxThreads)
//   1 => clamped up to kFfMtMinThreads (2)
//   > kFfMtMaxThreads => clamped down to kFfMtMaxThreads (15)
inline std::uint32_t ClampFfMtRequestedThreads(std::uint32_t requested) noexcept {
    if (requested == kFfMtThreadsAuto) return kFfMtThreadsAuto;
    if (requested < kFfMtMinThreads) return kFfMtMinThreads;
    if (requested > kFfMtMaxThreads) return kFfMtMaxThreads;
    return requested;
}

// Computes the effective worker thread count given user request and the
// game's actual live worker pool size (`1 + liveSpawnedWorkers`).
//   - `auto` (`0`): caps at `min(kFfMtAutoMaxThreads [8], availablePoolThreads)`.
//   - Manual (`2..15`): caps at `min(requested, availablePoolThreads, kFfMtMaxThreads [15])`.
// Returns 1 if the host worker pool has fewer than 2 threads (MT impossible).
inline std::uint32_t ComputeFfMtEffectiveThreads(std::uint32_t requested,
                                                 std::uint32_t availablePoolThreads) noexcept {
    if (availablePoolThreads < kFfMtMinThreads) return 1U;
    const std::uint32_t maxAvail =
        (availablePoolThreads > kFfMtMaxThreads) ? kFfMtMaxThreads : availablePoolThreads;
    if (requested == kFfMtThreadsAuto) {
        return (maxAvail > kFfMtAutoMaxThreads) ? kFfMtAutoMaxThreads : maxAvail;
    }
    const std::uint32_t clamped = ClampFfMtRequestedThreads(requested);
    return (clamped > maxAvail) ? maxAvail : clamped;
}

enum class FfMtBlockReason : std::uint8_t {
    None                = 0,
    ModeOff             = 1,
    Tripwire            = 2,
    ThreadsNotCreated   = 3,
    NoLiveWorkers       = 4,
    NotTurbo            = 5,
    ModeDisallowed      = 6,
    NotActiveSimTick    = 7,
    Paused              = 8,
    PendingAutoPause    = 9,
    ApproachingStop     = 10,
    RestartOrLoad       = 11,
    EffectiveLt2        = 12,
    ObserverUnavailable = 13,
    AutoStandby         = 14,
    SlowMo              = 15
};

inline const char* FfMtBlockReasonName(FfMtBlockReason r) noexcept {
    switch (r) {
    case FfMtBlockReason::None:                return "none";
    case FfMtBlockReason::ModeOff:             return "mode_off";
    case FfMtBlockReason::Tripwire:            return "tripwire";
    case FfMtBlockReason::ThreadsNotCreated:   return "threads_not_created";
    case FfMtBlockReason::NoLiveWorkers:       return "no_live_workers";
    case FfMtBlockReason::NotTurbo:            return "not_turbo";
    case FfMtBlockReason::ModeDisallowed:      return "mode_disallowed";
    case FfMtBlockReason::NotActiveSimTick:    return "not_active_sim";
    case FfMtBlockReason::Paused:              return "paused";
    case FfMtBlockReason::PendingAutoPause:    return "pending_autopause";
    case FfMtBlockReason::ApproachingStop:     return "approaching_stop";
    case FfMtBlockReason::RestartOrLoad:       return "restart_or_load";
    case FfMtBlockReason::EffectiveLt2:        return "eff_lt_2";
    case FfMtBlockReason::ObserverUnavailable: return "observer_unavailable";
    case FfMtBlockReason::AutoStandby:         return "auto_standby";
    case FfMtBlockReason::SlowMo:              return "slow_mo";
    default:                                   return "unknown";
    }
}

struct FfMtTickInput {
    TasFfMtMode   mode               = TasFfMtMode::Tier1a;
    TasFfMt1xMode mode1x             = TasFfMt1xMode::Off;
    std::uint32_t requestedThreads   = kFfMtThreadsAuto;
    std::uint32_t availableThreads   = 1U;    // 1 + liveSpawnedWorkers (clamped by saved sMain+0xCC)
    std::uint32_t liveWorkers        = 0U;    // live worker slots counted from sMain+0x9E8F8+i*0x48
    bool          threadsCreated     = false; // sMain+0x90 != 0
    bool          turboActive        = false;
    bool          modeAllowsMt       = false; // Recording || Playing || (Verify10 && RestartStage::None && verify10Active)
    bool          allow1xForMode     = false; // True only for solo Recording || Playing (false keeps Verify10 1x strictly 1T)
    bool          isSlowMo           = false;
    bool          pausedSessionCanMt = false; // True when Paused from Recording/Playing (keeps observer armed across pauses)
    bool          isActiveSimTick    = false;
    bool          isPaused           = false;
    bool          pendingAutoPause   = false;
    bool          approachingStop    = false;
    bool          isRestartOrLoad    = false;
    bool          tripwireTripped    = false;
    bool          observerArmed      = true;  // fail-closed gate: global RNG tripwire observer must be armed
};

struct FfMtStatusSnapshot {
    TasFfMtMode     configMode         = TasFfMtMode::Tier1a;
    TasFfMt1xMode   config1xMode       = TasFfMt1xMode::Auto;
    std::uint32_t   requestedThreads   = kFfMtThreadsAuto;
    std::uint32_t   effectiveThreads   = 1U;
    std::uint32_t   liveWorkers        = 0U;
    std::uint32_t   maxEffThreads      = 1U;
    FfMtBlockReason gateBlockedReason  = FfMtBlockReason::NotTurbo;
    FfMtBlockReason turboBlockedReason = FfMtBlockReason::None;
    bool            activeThisTick     = false;
    bool            tripwireTripped    = false;
    std::uint32_t   tripwireRva        = 0U;
    std::uint32_t   tripwireSrcKind    = 0U;
    std::uint64_t   tripwireHits       = 0ULL;
    std::uint64_t   exemptSnowHits     = 0ULL;
    std::uint64_t   exemptVfxHits      = 0ULL;
    std::uint64_t   l15MtUnits         = 0ULL;
    std::uint64_t   l15SerialUnits     = 0ULL;
    std::uint64_t   l10MtUnits         = 0ULL;
    std::uint64_t   l10SerialUnits     = 0ULL;
    bool            vfxLinesEnabled    = true;
    std::uint64_t   l19MtUnits         = 0ULL;
    std::uint64_t   l19SerialUnits     = 0ULL;
    std::uint64_t   l34MtUnits         = 0ULL;
    std::uint64_t   l34SerialUnits     = 0ULL;
    std::uint64_t   scopeEntries[kFfMtScopeCount]{};
    FfMtTripDiag    tripDiag{};
    FfMtAutoSnapshot autoState{};
};

class FfMtController {
public:
    FfMtController() noexcept = default;

    void ResetAll() noexcept {
        configMode_.store(static_cast<std::uint8_t>(TasFfMtMode::Tier1a), std::memory_order_release);
        config1xMode_.store(static_cast<std::uint8_t>(TasFfMt1xMode::Auto), std::memory_order_release);
        requestedThreads_.store(kFfMtThreadsAuto, std::memory_order_release);
        vfxLinesEnabled_.store(true, std::memory_order_release);
        active_.store(false, std::memory_order_release);
        activeMode_.store(static_cast<std::uint8_t>(TasFfMtMode::Off), std::memory_order_release);
        effectiveThreads_.store(1U, std::memory_order_release);
        lastLiveWorkers_.store(0U, std::memory_order_release);
        lastBlockedReason_.store(static_cast<std::uint8_t>(FfMtBlockReason::NotTurbo), std::memory_order_release);
        autoDetector_.ResetSession();
        ResetTripwire();
        ResetCounters();
    }

    void ResetCounters() noexcept {
        exemptSnowHits_.store(0ULL, std::memory_order_release);
        l15MtUnits_.store(0ULL, std::memory_order_release);
        l15SerialUnits_.store(0ULL, std::memory_order_release);
        l10MtUnits_.store(0ULL, std::memory_order_release);
        l10SerialUnits_.store(0ULL, std::memory_order_release);
        exemptVfxHits_.store(0ULL, std::memory_order_release);
        l19MtUnits_.store(0ULL, std::memory_order_release);
        l19SerialUnits_.store(0ULL, std::memory_order_release);
        l34MtUnits_.store(0ULL, std::memory_order_release);
        l34SerialUnits_.store(0ULL, std::memory_order_release);
        maxEffThreads_.store(1U, std::memory_order_release);
        lastTurboBlockedReason_.store(static_cast<std::uint8_t>(FfMtBlockReason::None), std::memory_order_release);
        for (std::size_t i = 0U; i < kFfMtScopeCount; ++i) {
            scopeEntries_[i].store(0ULL, std::memory_order_release);
        }
    }

    TasFfMtMode ConfigMode() const noexcept {
        return static_cast<TasFfMtMode>(configMode_.load(std::memory_order_acquire));
    }

    TasFfMt1xMode Config1xMode() const noexcept {
        return static_cast<TasFfMt1xMode>(config1xMode_.load(std::memory_order_acquire));
    }

    void SetConfig1xMode(TasFfMt1xMode mode) noexcept {
        if (mode != TasFfMt1xMode::Off && mode != TasFfMt1xMode::Auto && mode != TasFfMt1xMode::On) {
            mode = TasFfMt1xMode::Auto;
        }
        config1xMode_.store(static_cast<std::uint8_t>(mode), std::memory_order_release);
        autoDetector_.ResetSession();
    }

    bool IsAutoLatched() const noexcept {
        return autoDetector_.IsLatched();
    }

    bool NeedsAutoSample() const noexcept {
        const TasFfMtMode tier = ConfigMode();
        return (tier == TasFfMtMode::Tier1a || tier == TasFfMtMode::Tier1b) &&
               Config1xMode() == TasFfMt1xMode::Auto &&
               !autoDetector_.IsLatched() &&
               !IsTripwireTripped();
    }

    void ResetAutoSession() noexcept { autoDetector_.ResetSession(); }
    void ResetAutoTransient() noexcept { autoDetector_.ResetTransient(); }
    bool ObserveAutoSample(const FfMtAutoSample& s) noexcept { return autoDetector_.ObserveSample(s); }

    std::uint32_t RequestedThreads() const noexcept {
        return requestedThreads_.load(std::memory_order_acquire);
    }

    bool VfxLinesEnabled() const noexcept {
        return vfxLinesEnabled_.load(std::memory_order_acquire);
    }

    void SetVfxLinesEnabled(bool enable) noexcept {
        vfxLinesEnabled_.store(enable, std::memory_order_release);
    }

    void SetConfigMode(TasFfMtMode mode) noexcept {
        if (mode != TasFfMtMode::Off && mode != TasFfMtMode::Tier1a && mode != TasFfMtMode::Tier1b) {
            mode = TasFfMtMode::Off;
        }
        configMode_.store(static_cast<std::uint8_t>(mode), std::memory_order_release);
        if (mode == TasFfMtMode::Off) {
            autoDetector_.ResetSession();
            Deactivate();
            lastBlockedReason_.store(static_cast<std::uint8_t>(FfMtBlockReason::ModeOff), std::memory_order_release);
        }
    }

    void SetRequestedThreads(std::uint32_t threads) noexcept {
        requestedThreads_.store(ClampFfMtRequestedThreads(threads), std::memory_order_release);
    }

    // Pure gate evaluation helper (no state mutation) so caller can arm/disarm
    // the on-demand global RNG tripwire observer BEFORE activating FF-MT.
    FfMtBlockReason ComputeBlockReason(const FfMtTickInput& in, std::uint32_t* outEff = nullptr) const noexcept {
        const bool tripped = in.tripwireTripped || tripwireTripped_.load(std::memory_order_acquire);
        const std::uint32_t eff = ComputeFfMtEffectiveThreads(in.requestedThreads, in.availableThreads);
        if (outEff) *outEff = eff;

        if (in.mode != TasFfMtMode::Tier1a && in.mode != TasFfMtMode::Tier1b) {
            return FfMtBlockReason::ModeOff;
        }
        if (tripped) {
            return FfMtBlockReason::Tripwire;
        }
        if (!in.threadsCreated) {
            return FfMtBlockReason::ThreadsNotCreated;
        }
        if (in.availableThreads < kFfMtMinThreads) {
            return (in.liveWorkers == 0U) ? FfMtBlockReason::NoLiveWorkers : FfMtBlockReason::EffectiveLt2;
        }
        if (eff < kFfMtMinThreads) {
            return FfMtBlockReason::EffectiveLt2;
        }
        if (!in.modeAllowsMt) {
            return FfMtBlockReason::ModeDisallowed;
        }
        if (in.isRestartOrLoad) {
            return FfMtBlockReason::RestartOrLoad;
        }
        if (in.isPaused) {
            return FfMtBlockReason::Paused;
        }
        if (!in.turboActive) {
            if (!in.allow1xForMode || in.mode1x == TasFfMt1xMode::Off) {
                return FfMtBlockReason::NotTurbo;
            }
            if (in.isSlowMo) {
                return FfMtBlockReason::SlowMo;
            }
            if (in.mode1x == TasFfMt1xMode::Auto && !autoDetector_.IsLatched()) {
                return FfMtBlockReason::AutoStandby;
            }
        }
        if (!in.isActiveSimTick) {
            return FfMtBlockReason::NotActiveSimTick;
        }
        if (in.pendingAutoPause) {
            return FfMtBlockReason::PendingAutoPause;
        }
        if (in.approachingStop) {
            return FfMtBlockReason::ApproachingStop;
        }
        if (!in.observerArmed) {
            return FfMtBlockReason::ObserverUnavailable;
        }
        return FfMtBlockReason::None;
    }

    bool WouldActivate(const FfMtTickInput& in) const noexcept {
        return ComputeBlockReason(in) == FfMtBlockReason::None;
    }

    // Session-lifetime observer hold check: avoids Register/UnregisterGlobalObserver thrashing
    // during Slow-Mo alternating idle ticks, brief pauses, or single-stepping while still
    // disarming immediately on ModeOff / Tripwire / NoLiveWorkers / Idle / Load / Stop.
    bool ShouldKeepObserverArmed(const FfMtTickInput& in, bool currentlyArmed) const noexcept {
        if (!currentlyArmed) return false;
        const bool tripped = in.tripwireTripped || tripwireTripped_.load(std::memory_order_acquire);
        const std::uint32_t eff = ComputeFfMtEffectiveThreads(in.requestedThreads, in.availableThreads);
        if ((in.mode != TasFfMtMode::Tier1a && in.mode != TasFfMtMode::Tier1b) ||
            tripped ||
            !in.threadsCreated ||
            in.availableThreads < kFfMtMinThreads ||
            eff < kFfMtMinThreads ||
            in.isRestartOrLoad) {
            return false;
        }
        if (!in.modeAllowsMt && !in.pausedSessionCanMt) {
            return false;
        }
        if (in.turboActive) {
            return true;
        }
        const bool session1xAllowed = in.allow1xForMode || in.pausedSessionCanMt;
        if (!session1xAllowed) return false;
        return (in.mode1x == TasFfMt1xMode::On) ||
               (in.mode1x == TasFfMt1xMode::Auto && autoDetector_.IsLatched());
    }

    // Evaluates once per main sim tick (right beside UpdateRenderSkipForTick).
    bool EvaluateTick(const FfMtTickInput& in) noexcept {
        std::uint32_t eff = 1U;
        const FfMtBlockReason reason = ComputeBlockReason(in, &eff);

        lastLiveWorkers_.store(in.liveWorkers, std::memory_order_release);
        lastBlockedReason_.store(static_cast<std::uint8_t>(reason), std::memory_order_release);

        if (reason == FfMtBlockReason::None) {
            effectiveThreads_.store(eff, std::memory_order_release);
            activeMode_.store(static_cast<std::uint8_t>(in.mode), std::memory_order_release);
            active_.store(true, std::memory_order_release);
            std::uint32_t prevMax = maxEffThreads_.load(std::memory_order_relaxed);
            while (eff > prevMax &&
                   !maxEffThreads_.compare_exchange_weak(prevMax, eff, std::memory_order_acq_rel, std::memory_order_relaxed)) {
            }
            if (in.turboActive) {
                lastTurboBlockedReason_.store(static_cast<std::uint8_t>(FfMtBlockReason::None), std::memory_order_release);
            }
            return true;
        }

        if (in.turboActive) {
            if ((!in.approachingStop && !in.pendingAutoPause) ||
                maxEffThreads_.load(std::memory_order_acquire) < kFfMtMinThreads) {
                lastTurboBlockedReason_.store(static_cast<std::uint8_t>(reason), std::memory_order_release);
            }
        }

        active_.store(false, std::memory_order_release);
        activeMode_.store(static_cast<std::uint8_t>(TasFfMtMode::Off), std::memory_order_release);
        effectiveThreads_.store(1U, std::memory_order_release);
        return false;
    }

    void Deactivate() noexcept {
        active_.store(false, std::memory_order_release);
        activeMode_.store(static_cast<std::uint8_t>(TasFfMtMode::Off), std::memory_order_release);
        effectiveThreads_.store(1U, std::memory_order_release);
    }

    bool IsActive() const noexcept {
        return active_.load(std::memory_order_acquire) &&
               !tripwireTripped_.load(std::memory_order_acquire);
    }

    std::uint32_t EffectiveThreads() const noexcept {
        return IsActive() ? effectiveThreads_.load(std::memory_order_acquire) : 1U;
    }

    std::uint32_t LiveWorkers() const noexcept {
        return lastLiveWorkers_.load(std::memory_order_acquire);
    }

    std::uint32_t MaxEffThreads() const noexcept {
        return maxEffThreads_.load(std::memory_order_acquire);
    }

    FfMtBlockReason GateBlockedReason() const noexcept {
        return static_cast<FfMtBlockReason>(lastBlockedReason_.load(std::memory_order_acquire));
    }

    FfMtBlockReason TurboBlockedReason() const noexcept {
        return static_cast<FfMtBlockReason>(lastTurboBlockedReason_.load(std::memory_order_acquire));
    }

    bool AllowsTier1a() const noexcept {
        if (!IsActive()) return false;
        const auto m = static_cast<TasFfMtMode>(activeMode_.load(std::memory_order_acquire));
        return (m == TasFfMtMode::Tier1a || m == TasFfMtMode::Tier1b) &&
               effectiveThreads_.load(std::memory_order_acquire) >= kFfMtMinThreads;
    }

    bool AllowsTier1b() const noexcept {
        if (!IsActive()) return false;
        const auto m = static_cast<TasFfMtMode>(activeMode_.load(std::memory_order_acquire));
        return (m == TasFfMtMode::Tier1b) &&
               effectiveThreads_.load(std::memory_order_acquire) >= kFfMtMinThreads;
    }

    bool AllowsRenderMove(bool patchP1Ok) const noexcept {
        return patchP1Ok && AllowsTier1a();
    }

    // Foreign-thread RNG tripwire: immediately disables FF-MT.
    // Returns true ONLY on the first trip since last reset.
    bool TripForeignRng(std::uint32_t rva, std::uint32_t srcKind) noexcept {
        tripwireHits_.fetch_add(1ULL, std::memory_order_relaxed);
        const bool wasTripped = tripwireTripped_.exchange(true, std::memory_order_acq_rel);
        if (!wasTripped) {
            tripwireRva_.store(rva, std::memory_order_release);
            tripwireSrcKind_.store(srcKind, std::memory_order_release);
        }
        lastBlockedReason_.store(static_cast<std::uint8_t>(FfMtBlockReason::Tripwire), std::memory_order_release);
        lastTurboBlockedReason_.store(static_cast<std::uint8_t>(FfMtBlockReason::Tripwire), std::memory_order_release);
        Deactivate();
        return !wasTripped;
    }

    // Publishes the 1-shot diagnostic captured by the first worker that tripped `TripForeignRng`.
    // Lock-free CAS-serialized seqlock (safe even under concurrent `ResetTripwire` / `Snapshot`).
    void PublishTripDiag(const FfMtTripDiag& diag) noexcept {
        std::uint32_t s = tripDiagSeq_.load(std::memory_order_acquire);
        for (;;) {
            if ((s & 1U) != 0U) {
                s = tripDiagSeq_.load(std::memory_order_acquire);
                continue;
            }
            if (tripDiagSeq_.compare_exchange_weak(
                    s, s + 1U, std::memory_order_acq_rel, std::memory_order_acquire)) {
                break;
            }
        }
        bool published = false;
        if (tripwireTripped_.load(std::memory_order_acquire)) {
            tripDiag_ = diag;
            published = diag.valid;
        }
        tripDiagSeq_.store(s + 2U, std::memory_order_release);
        if (published) {
            tripDiagLogPending_.store(true, std::memory_order_release);
        }
    }

    FfMtTripDiag ReadTripDiag() const noexcept {
        FfMtTripDiag out{};
        for (std::uint32_t attempt = 0U; attempt < 64U; ++attempt) {
            const std::uint32_t s1 = tripDiagSeq_.load(std::memory_order_acquire);
            if ((s1 & 1U) != 0U) continue;
            std::atomic_thread_fence(std::memory_order_acquire);
            out = tripDiag_;
            std::atomic_thread_fence(std::memory_order_acquire);
            const std::uint32_t s2 = tripDiagSeq_.load(std::memory_order_acquire);
            if (s1 == s2) return out;
        }
        return FfMtTripDiag{};
    }

    // Consumes the 1-shot main-thread resolved-stack log flag (true once after first trip).
    bool ConsumeTripDiagLogPending(FfMtTripDiag& outDiag) noexcept {
        if (!tripDiagLogPending_.exchange(false, std::memory_order_acq_rel)) {
            return false;
        }
        outDiag = ReadTripDiag();
        return outDiag.valid;
    }

    void ResetTripwire() noexcept {
        tripDiagLogPending_.store(false, std::memory_order_release);
        std::uint32_t s = tripDiagSeq_.load(std::memory_order_acquire);
        for (;;) {
            if ((s & 1U) != 0U) {
                s = tripDiagSeq_.load(std::memory_order_acquire);
                continue;
            }
            if (tripDiagSeq_.compare_exchange_weak(
                    s, s + 1U, std::memory_order_acq_rel, std::memory_order_acquire)) {
                break;
            }
        }
        tripDiag_ = FfMtTripDiag{};
        tripDiagSeq_.store(s + 2U, std::memory_order_release);
        tripwireRva_.store(0U, std::memory_order_release);
        tripwireSrcKind_.store(0U, std::memory_order_release);
        tripwireHits_.store(0ULL, std::memory_order_release);
        tripwireTripped_.store(false, std::memory_order_release);
    }

    bool          IsTripwireTripped() const noexcept { return tripwireTripped_.load(std::memory_order_acquire); }
    std::uint32_t TripwireRva()       const noexcept { return tripwireRva_.load(std::memory_order_acquire); }
    std::uint32_t TripwireSrcKind()   const noexcept { return tripwireSrcKind_.load(std::memory_order_acquire); }
    std::uint64_t TripwireHits()      const noexcept { return tripwireHits_.load(std::memory_order_acquire); }
    std::uint64_t ExemptSnowHits()    const noexcept { return exemptSnowHits_.load(std::memory_order_acquire); }
    std::uint64_t ExemptVfxHits()     const noexcept { return exemptVfxHits_.load(std::memory_order_acquire); }

    void NoteExemptSnowHit() noexcept {
        exemptSnowHits_.fetch_add(1ULL, std::memory_order_relaxed);
    }

    void NoteExemptVfxHit() noexcept {
        exemptVfxHits_.fetch_add(1ULL, std::memory_order_relaxed);
    }

    void NoteScopeEntry(FfMtScope sc) noexcept {
        if (sc < kFfMtScopeCount) {
            scopeEntries_[sc].fetch_add(1ULL, std::memory_order_relaxed);
        }
    }

    void NoteLine15SplitUnits(std::uint64_t mtUnits, std::uint64_t serialUnits) noexcept {
        l15MtUnits_.fetch_add(mtUnits, std::memory_order_relaxed);
        l15SerialUnits_.fetch_add(serialUnits, std::memory_order_relaxed);
    }

    void NoteLine10SplitUnits(std::uint64_t mtUnits, std::uint64_t serialUnits) noexcept {
        l10MtUnits_.fetch_add(mtUnits, std::memory_order_relaxed);
        l10SerialUnits_.fetch_add(serialUnits, std::memory_order_relaxed);
    }

    std::uint64_t Line15MtUnits() const noexcept {
        return l15MtUnits_.load(std::memory_order_relaxed);
    }

    std::uint64_t Line15SerialUnits() const noexcept {
        return l15SerialUnits_.load(std::memory_order_relaxed);
    }

    std::uint64_t Line10MtUnits() const noexcept {
        return l10MtUnits_.load(std::memory_order_relaxed);
    }

    std::uint64_t Line10SerialUnits() const noexcept {
        return l10SerialUnits_.load(std::memory_order_relaxed);
    }

    void NoteLine19SplitUnits(std::uint64_t mtUnits, std::uint64_t serialUnits) noexcept {
        l19MtUnits_.fetch_add(mtUnits, std::memory_order_relaxed);
        l19SerialUnits_.fetch_add(serialUnits, std::memory_order_relaxed);
    }

    void NoteLine34SplitUnits(std::uint64_t mtUnits, std::uint64_t serialUnits) noexcept {
        l34MtUnits_.fetch_add(mtUnits, std::memory_order_relaxed);
        l34SerialUnits_.fetch_add(serialUnits, std::memory_order_relaxed);
    }

    std::uint64_t Line19MtUnits() const noexcept {
        return l19MtUnits_.load(std::memory_order_relaxed);
    }

    std::uint64_t Line19SerialUnits() const noexcept {
        return l19SerialUnits_.load(std::memory_order_relaxed);
    }

    std::uint64_t Line34MtUnits() const noexcept {
        return l34MtUnits_.load(std::memory_order_relaxed);
    }

    std::uint64_t Line34SerialUnits() const noexcept {
        return l34SerialUnits_.load(std::memory_order_relaxed);
    }

    std::uint64_t ScopeEntries(FfMtScope sc) const noexcept {
        return (sc < kFfMtScopeCount) ? scopeEntries_[sc].load(std::memory_order_relaxed) : 0ULL;
    }

    FfMtStatusSnapshot Snapshot() const noexcept {
        FfMtStatusSnapshot s{};
        s.configMode         = ConfigMode();
        s.config1xMode       = Config1xMode();
        s.requestedThreads   = RequestedThreads();
        s.effectiveThreads   = EffectiveThreads();
        s.liveWorkers        = LiveWorkers();
        s.maxEffThreads      = MaxEffThreads();
        s.gateBlockedReason  = GateBlockedReason();
        s.turboBlockedReason = TurboBlockedReason();
        s.activeThisTick     = IsActive();
        s.tripwireTripped    = IsTripwireTripped();
        s.tripwireRva        = TripwireRva();
        s.tripwireSrcKind    = TripwireSrcKind();
        s.tripwireHits       = TripwireHits();
        s.exemptSnowHits     = ExemptSnowHits();
        s.exemptVfxHits      = ExemptVfxHits();
        s.l15MtUnits         = Line15MtUnits();
        s.l15SerialUnits     = Line15SerialUnits();
        s.l10MtUnits         = Line10MtUnits();
        s.l10SerialUnits     = Line10SerialUnits();
        s.vfxLinesEnabled    = VfxLinesEnabled();
        s.l19MtUnits         = Line19MtUnits();
        s.l19SerialUnits     = Line19SerialUnits();
        s.l34MtUnits         = Line34MtUnits();
        s.l34SerialUnits     = Line34SerialUnits();
        for (std::size_t i = 0U; i < kFfMtScopeCount; ++i) {
            s.scopeEntries[i] = scopeEntries_[i].load(std::memory_order_relaxed);
        }
        s.tripDiag           = ReadTripDiag();
        s.autoState          = autoDetector_.Snapshot();
        return s;
    }

private:
    std::atomic<std::uint8_t>  configMode_{ static_cast<std::uint8_t>(TasFfMtMode::Tier1a) };
    std::atomic<std::uint8_t>  config1xMode_{ static_cast<std::uint8_t>(TasFfMt1xMode::Auto) };
    std::atomic<std::uint32_t> requestedThreads_{ kFfMtThreadsAuto };
    FfMtAutoDetector           autoDetector_{};
    std::atomic<bool>          active_{ false };
    std::atomic<std::uint8_t>  activeMode_{ static_cast<std::uint8_t>(TasFfMtMode::Off) };
    std::atomic<std::uint32_t> effectiveThreads_{ 1U };
    std::atomic<std::uint32_t> lastLiveWorkers_{ 0U };
    std::atomic<std::uint32_t> maxEffThreads_{ 1U };
    std::atomic<std::uint8_t>  lastBlockedReason_{ static_cast<std::uint8_t>(FfMtBlockReason::NotTurbo) };
    std::atomic<std::uint8_t>  lastTurboBlockedReason_{ static_cast<std::uint8_t>(FfMtBlockReason::None) };
    std::atomic<bool>          tripwireTripped_{ false };
    std::atomic<std::uint32_t> tripwireRva_{ 0U };
    std::atomic<std::uint32_t> tripwireSrcKind_{ 0U };
    std::atomic<std::uint64_t> tripwireHits_{ 0ULL };
    std::atomic<std::uint64_t> exemptSnowHits_{ 0ULL };
    std::atomic<std::uint64_t> exemptVfxHits_{ 0ULL };
    std::atomic<std::uint64_t> l15MtUnits_{ 0ULL };
    std::atomic<std::uint64_t> l15SerialUnits_{ 0ULL };
    std::atomic<std::uint64_t> l10MtUnits_{ 0ULL };
    std::atomic<std::uint64_t> l10SerialUnits_{ 0ULL };
    std::atomic<bool>          vfxLinesEnabled_{ true };
    std::atomic<std::uint64_t> l19MtUnits_{ 0ULL };
    std::atomic<std::uint64_t> l19SerialUnits_{ 0ULL };
    std::atomic<std::uint64_t> l34MtUnits_{ 0ULL };
    std::atomic<std::uint64_t> l34SerialUnits_{ 0ULL };
    std::atomic<std::uint64_t> scopeEntries_[kFfMtScopeCount]{};
    std::atomic<std::uint32_t> tripDiagSeq_{ 0U };
    std::atomic<bool>          tripDiagLogPending_{ false };
    FfMtTripDiag               tripDiag_{};
};

} // namespace tas
