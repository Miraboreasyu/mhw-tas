#pragma once
// ============================================================================
//  MHW:I 15.23 TAS Core — Deterministic Scope-MT Fast-Forward Controller
//  Pure C++17, zero-<windows.h>, offline-testable gating, thread clamping,
//  snow-map RNG exemption list, and foreign-thread RNG tripwire state.
//
//  Architecture (Tier 1a + Tier 1b, 0-ULP determinism verified by audit):
//    During active Turbo FF in Playing / Verify10 (NEVER Idle / Record /
//    Paused / 1x / Restart / Load), selected provably-safe main-thread
//    sub-scopes transiently restore `sMain+0xCC mThreadNum` (NEVER `+0xD0`!)
//    or `sUmbra+0x30A418` for the duration of a single function call and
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
#include <atomic>
#include <cctype>
#include <cstddef>
#include <cstdint>

namespace tas {

enum class TasFfMtMode : std::uint8_t {
    Off    = 0, // Pure single-threaded FF (legacy baseline)
    Tier1a = 1, // Default ON: RenderMove (w/ Patch P1) + UmbraShadow + SceneMove + SpeedTree (UnitV50 kept serial)
    Tier1b = 2  // Opt-in: Tier 1a + UmbraCameraCull
};

enum FfMtScope : std::size_t {
    kFfMtScopeRenderMove    = 0,
    kFfMtScopeUmbraShadow   = 1,
    kFfMtScopeUmbraCamera   = 2,
    kFfMtScopeSceneMove     = 3,
    kFfMtScopeSpeedTree     = 4,
    kFfMtScopeUnitMoveAfter = 5,
    kFfMtScopeCount         = 6
};

constexpr std::uint32_t kFfMtThreadsAuto           = 0U;
constexpr std::uint32_t kFfMtMinThreads            = 2U;
constexpr std::uint32_t kFfMtAutoMaxThreads        = 8U;  // Default `auto` cap: min(8, availablePoolThreads)
constexpr std::uint32_t kFfMtMaxThreads            = 15U; // Manual override ceiling (`2..15`, clamped to live workers)
constexpr std::uint32_t kFfMtMaxUmbraThreads       = 4U;  // sUmbra+0x30A358 allocates at most 4 worker slots
constexpr std::uint32_t kFfMtMoveLineMax           = 64U;
// Strict proven-safe MoveLine allowlist bitmask for Hook #14 (`sMhUnit.v50` / `cUnit::moveAfter`).
// Currently EMPTY (`0ULL` -> all 64 MoveLines stay strictly serial in Tier1a & Tier1b):
//   - Character `moveAfter` (`uEnemy` L8, `uPlayer`/`uHuman` L10, `uOtomo`/`uNpc`/`uPugee` L10/L12)
//     calls `0x141BFE980 -> cpContactManager (0x141203B90/470/930) -> cMhEfcParam::ctor ->
//     sEffect::createEffect -> 0x14232F940 (+0x0232FFDF, global MtRandom src=1)`, spawning real
//     simulation `uMhEffect` units.
//   - Total `sMhUnit.v58` cost across all 64 lines is only ~2.26% (0.242 ms/frame), so keeping
//     `UnitV50` serial preserves 100% of the ~39% zero-trip Render+Umbra+Scene+SpeedTree gain
//     with zero risk across all maps/quests.
constexpr std::uint64_t kFfMtUnitMoveAfterAllowMask = 0ULL;
constexpr std::size_t   kFfMtMaxTripFrames          = 16U;

inline constexpr std::uint32_t FfMtScopeBit(FfMtScope scope) noexcept {
    return (scope < kFfMtScopeCount) ? (1U << static_cast<std::uint32_t>(scope)) : 0U;
}

inline const char* FfMtScopeShortName(std::size_t scope) noexcept {
    static constexpr const char* kShortNames[kFfMtScopeCount] = {
        "Render", "UmbraSh", "UmbraCam", "Scene", "SpeedTree", "UnitV50"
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
    std::atomic<std::uint32_t> activeUnitV50Line{ 0xFFFFFFFFU };

    void Reset() noexcept {
        totalDepth.store(0U, std::memory_order_release);
        activeMask.store(0U, std::memory_order_release);
        for (std::size_t i = 0U; i < kFfMtScopeCount; ++i) {
            perScopeDepth[i].store(0U, std::memory_order_release);
        }
        activeUnitV50Line.store(0xFFFFFFFFU, std::memory_order_release);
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

    std::uint32_t ActiveUnitV50Line() const noexcept {
        return activeUnitV50Line.load(std::memory_order_acquire);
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

inline bool IsUnitMoveAfterLineStaticAllowed(std::uint32_t lineIdx) noexcept {
    return lineIdx < kFfMtMoveLineMax &&
           ((kFfMtUnitMoveAfterAllowMask & (1ULL << lineIdx)) != 0ULL);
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
        "RenderMove", "UmbraShadow", "UmbraCamera", "SceneMove", "SpeedTree", "UnitMoveAfter"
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

inline bool ParseFfMtMode(const char* raw, TasFfMtMode& out) noexcept {
    if (!raw || raw[0] == '\0') return false;
    if (detail::FfMtStrIEqAscii(raw, "off") ||
        detail::FfMtStrIEqAscii(raw, "0") ||
        detail::FfMtStrIEqAscii(raw, "false") ||
        detail::FfMtStrIEqAscii(raw, "none") ||
        detail::FfMtStrIEqAscii(raw, "st")) {
        out = TasFfMtMode::Off;
        return true;
    }
    if (detail::FfMtStrIEqAscii(raw, "tier1a") ||
        detail::FfMtStrIEqAscii(raw, "1a") ||
        detail::FfMtStrIEqAscii(raw, "on") ||
        detail::FfMtStrIEqAscii(raw, "1") ||
        detail::FfMtStrIEqAscii(raw, "true") ||
        detail::FfMtStrIEqAscii(raw, "default")) {
        out = TasFfMtMode::Tier1a;
        return true;
    }
    if (detail::FfMtStrIEqAscii(raw, "tier1b") ||
        detail::FfMtStrIEqAscii(raw, "1b") ||
        detail::FfMtStrIEqAscii(raw, "all") ||
        detail::FfMtStrIEqAscii(raw, "2")) {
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
    None              = 0,
    ModeOff           = 1,
    Tripwire          = 2,
    ThreadsNotCreated = 3,
    NoLiveWorkers     = 4,
    NotTurbo          = 5,
    ModeDisallowed    = 6,
    NotActiveSimTick  = 7,
    Paused            = 8,
    PendingAutoPause  = 9,
    ApproachingStop   = 10,
    RestartOrLoad     = 11,
    EffectiveLt2      = 12
};

inline const char* FfMtBlockReasonName(FfMtBlockReason r) noexcept {
    switch (r) {
    case FfMtBlockReason::None:              return "none";
    case FfMtBlockReason::ModeOff:           return "mode_off";
    case FfMtBlockReason::Tripwire:          return "tripwire";
    case FfMtBlockReason::ThreadsNotCreated: return "threads_not_created";
    case FfMtBlockReason::NoLiveWorkers:     return "no_live_workers";
    case FfMtBlockReason::NotTurbo:          return "not_turbo";
    case FfMtBlockReason::ModeDisallowed:    return "mode_disallowed";
    case FfMtBlockReason::NotActiveSimTick:  return "not_active_sim";
    case FfMtBlockReason::Paused:            return "paused";
    case FfMtBlockReason::PendingAutoPause:  return "pending_autopause";
    case FfMtBlockReason::ApproachingStop:   return "approaching_stop";
    case FfMtBlockReason::RestartOrLoad:     return "restart_or_load";
    case FfMtBlockReason::EffectiveLt2:      return "eff_lt_2";
    default:                                 return "unknown";
    }
}

struct FfMtTickInput {
    TasFfMtMode   mode             = TasFfMtMode::Tier1a;
    std::uint32_t requestedThreads = kFfMtThreadsAuto;
    std::uint32_t availableThreads = 1U;    // 1 + liveSpawnedWorkers (clamped by saved sMain+0xCC)
    std::uint32_t liveWorkers      = 0U;    // live worker slots counted from sMain+0x9E8F8+i*0x48
    bool          threadsCreated   = false; // sMain+0x90 != 0
    bool          turboActive      = false;
    bool          modeAllowsMt     = false; // Playing || (Verify10 && RestartStage::None && verify10Active)
    bool          isActiveSimTick  = false;
    bool          isPaused         = false;
    bool          pendingAutoPause = false;
    bool          approachingStop  = false;
    bool          isRestartOrLoad  = false;
    bool          tripwireTripped  = false;
};

struct FfMtStatusSnapshot {
    TasFfMtMode     configMode         = TasFfMtMode::Tier1a;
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
    std::uint64_t   scopeEntries[kFfMtScopeCount]{};
    FfMtTripDiag    tripDiag{};
};

class FfMtController {
public:
    FfMtController() noexcept = default;

    void ResetAll() noexcept {
        configMode_.store(static_cast<std::uint8_t>(TasFfMtMode::Tier1a), std::memory_order_release);
        requestedThreads_.store(kFfMtThreadsAuto, std::memory_order_release);
        active_.store(false, std::memory_order_release);
        activeMode_.store(static_cast<std::uint8_t>(TasFfMtMode::Off), std::memory_order_release);
        effectiveThreads_.store(1U, std::memory_order_release);
        lastLiveWorkers_.store(0U, std::memory_order_release);
        lastBlockedReason_.store(static_cast<std::uint8_t>(FfMtBlockReason::NotTurbo), std::memory_order_release);
        ResetTripwire();
        ResetCounters();
    }

    void ResetCounters() noexcept {
        exemptSnowHits_.store(0ULL, std::memory_order_release);
        exemptVfxHits_.store(0ULL, std::memory_order_release);
        maxEffThreads_.store(1U, std::memory_order_release);
        lastTurboBlockedReason_.store(static_cast<std::uint8_t>(FfMtBlockReason::None), std::memory_order_release);
        for (std::size_t i = 0U; i < kFfMtScopeCount; ++i) {
            scopeEntries_[i].store(0ULL, std::memory_order_release);
        }
    }

    TasFfMtMode ConfigMode() const noexcept {
        return static_cast<TasFfMtMode>(configMode_.load(std::memory_order_acquire));
    }

    std::uint32_t RequestedThreads() const noexcept {
        return requestedThreads_.load(std::memory_order_acquire);
    }

    void SetConfigMode(TasFfMtMode mode) noexcept {
        if (mode != TasFfMtMode::Off && mode != TasFfMtMode::Tier1a && mode != TasFfMtMode::Tier1b) {
            mode = TasFfMtMode::Off;
        }
        configMode_.store(static_cast<std::uint8_t>(mode), std::memory_order_release);
        if (mode == TasFfMtMode::Off) {
            Deactivate();
            lastBlockedReason_.store(static_cast<std::uint8_t>(FfMtBlockReason::ModeOff), std::memory_order_release);
        }
    }

    void SetRequestedThreads(std::uint32_t threads) noexcept {
        requestedThreads_.store(ClampFfMtRequestedThreads(threads), std::memory_order_release);
    }

    // Evaluates once per main sim tick (right beside UpdateRenderSkipForTick).
    bool EvaluateTick(const FfMtTickInput& in) noexcept {
        const bool tripped = in.tripwireTripped || tripwireTripped_.load(std::memory_order_acquire);
        const std::uint32_t eff = ComputeFfMtEffectiveThreads(in.requestedThreads, in.availableThreads);

        lastLiveWorkers_.store(in.liveWorkers, std::memory_order_release);

        FfMtBlockReason reason = FfMtBlockReason::None;
        if (in.mode != TasFfMtMode::Tier1a && in.mode != TasFfMtMode::Tier1b) {
            reason = FfMtBlockReason::ModeOff;
        } else if (tripped) {
            reason = FfMtBlockReason::Tripwire;
        } else if (!in.threadsCreated) {
            reason = FfMtBlockReason::ThreadsNotCreated;
        } else if (in.availableThreads < kFfMtMinThreads) {
            reason = (in.liveWorkers == 0U) ? FfMtBlockReason::NoLiveWorkers : FfMtBlockReason::EffectiveLt2;
        } else if (eff < kFfMtMinThreads) {
            reason = FfMtBlockReason::EffectiveLt2;
        } else if (!in.modeAllowsMt) {
            reason = FfMtBlockReason::ModeDisallowed;
        } else if (in.isRestartOrLoad) {
            reason = FfMtBlockReason::RestartOrLoad;
        } else if (in.isPaused) {
            reason = FfMtBlockReason::Paused;
        } else if (!in.turboActive) {
            reason = FfMtBlockReason::NotTurbo;
        } else if (!in.isActiveSimTick) {
            reason = FfMtBlockReason::NotActiveSimTick;
        } else if (in.pendingAutoPause) {
            reason = FfMtBlockReason::PendingAutoPause;
        } else if (in.approachingStop) {
            reason = FfMtBlockReason::ApproachingStop;
        }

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

    std::uint64_t ScopeEntries(FfMtScope sc) const noexcept {
        return (sc < kFfMtScopeCount) ? scopeEntries_[sc].load(std::memory_order_relaxed) : 0ULL;
    }

    FfMtStatusSnapshot Snapshot() const noexcept {
        FfMtStatusSnapshot s{};
        s.configMode         = ConfigMode();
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
        for (std::size_t i = 0U; i < kFfMtScopeCount; ++i) {
            s.scopeEntries[i] = scopeEntries_[i].load(std::memory_order_relaxed);
        }
        s.tripDiag           = ReadTripDiag();
        return s;
    }

private:
    std::atomic<std::uint8_t>  configMode_{ static_cast<std::uint8_t>(TasFfMtMode::Tier1a) };
    std::atomic<std::uint32_t> requestedThreads_{ kFfMtThreadsAuto };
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
    std::atomic<std::uint64_t> scopeEntries_[kFfMtScopeCount]{};
    std::atomic<std::uint32_t> tripDiagSeq_{ 0U };
    std::atomic<bool>          tripDiagLogPending_{ false };
    FfMtTripDiag               tripDiag_{};
};

} // namespace tas
