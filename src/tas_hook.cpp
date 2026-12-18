#include "tas_hook.h"
#include "mhw_hook/detour.h"
#include "mhw_hook/memory.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <climits>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace tas {
namespace {

constexpr std::size_t      kRelayOffset      = 0x00U;
constexpr std::size_t      kRelayTargetOff   = 0x08U; // Naturally 8-byte aligned inside 16-byte relay
constexpr std::size_t      kTrampolineOffset = 0x20U;
constexpr std::size_t      kHookPageSize     = 0x1000U;  // Isolated strict-W^X 4KB page per hook
constexpr std::size_t      kArenaReserveSize = 0x20000U; // Single 128KB OS reservation = 32 isolated 4KB pages
constexpr std::uint32_t    kPagesPerArena    = static_cast<std::uint32_t>(kArenaReserveSize / kHookPageSize); // 32
constexpr std::uint32_t    kMaxArenas        = 16U;
constexpr std::uintptr_t   kMaxRel32Span     = 0x7FFD0000ULL; // 128KB safety margin; still clears 0x1C0000000 from 0x140485D90
constexpr int              kMaxCasRetries    = 4;

static_assert(kPagesPerArena == 32U, "SharedReserveArena expects 32 isolated 4KB pages per 128KB arena");

struct SharedReserveArena {
    std::uintptr_t base              = 0U; // 128KB MEM_RESERVE base
    std::uint32_t  activeMask        = 0U; // Bit i = 4KB page i currently owned by a live detour
    std::uint32_t  leakedMask        = 0U; // Bit i = 4KB page i retained alive for unload passthrough
    std::uint32_t  retiredMask       = 0U; // Bit i = 4KB page i drained cleanly; kept committed RX and reusable
    std::uint32_t  everActivatedMask = 0U; // Bit i = 4KB page i ever became executable (NEVER MEM_DECOMMIT)
};

std::mutex         g_codePatchMx; // Serializes all code patches & relay writes (acquired before g_arenaMx)
std::mutex         g_arenaMx;
SharedReserveArena g_arenas[kMaxArenas]{};

void FormatErr(char* errBuf, std::size_t errCap, const char* fmt, ...) noexcept {
    if (!errBuf || errCap == 0U || !fmt) return;
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(errBuf, errCap, fmt, ap);
    va_end(ap);
    errBuf[errCap - 1U] = '\0';
}

bool InRel32(std::uintptr_t from, std::uintptr_t to) noexcept {
    return mhw_hook::InRel32(from, to);
}

// Emits a 16-byte relay whose target pointer sits at offset +8 (8-byte aligned):
//   +0x00: 90 90                   nop; nop
//   +0x02: FF 25 00 00 00 00       jmp qword ptr [rip + 0]
//   +0x08: <uint64_t target>
void EmitAlignedAbsJmp16(std::uint8_t* dst, std::uintptr_t target) noexcept {
    dst[0] = 0x90;
    dst[1] = 0x90;
    mhw_hook::EmitAbsJmp14(dst + 2U, target);
}

void EmitAbsJmp14(std::uint8_t* dst, std::uintptr_t target) noexcept {
    mhw_hook::EmitAbsJmp14(dst, target);
}

// Fast VirtualQuery region-leapfrogging near-arena MEM_RESERVE allocator via mhw_hook.
std::uintptr_t ReserveArena64KFast(std::uintptr_t reqMin,
                                   std::uintptr_t reqMax,
                                   std::uintptr_t anchor) noexcept {
    mhw_hook::NearAllocOptions opts{};
    opts.minAddr    = reqMin;
    opts.maxAddr    = reqMax;
    opts.anchorUp   = anchor;
    opts.anchorDown = anchor;
    opts.size       = kArenaReserveSize;
    opts.commit     = false;
    opts.executable = false;
    return mhw_hook::ReserveNearRegion(opts);
}

bool AllocIsolatedHookPage(std::uintptr_t site,
                           std::uint32_t& outArenaIdx,
                           std::uint32_t& outPageIdx,
                           std::uintptr_t& outPageAddr,
                           bool& outWasRetired) noexcept {
    outArenaIdx   = 0xFFFFFFFFU;
    outPageIdx    = 0xFFFFFFFFU;
    outPageAddr   = 0U;
    outWasRetired = false;

    std::lock_guard<std::mutex> lk(g_arenaMx);

    // 1. Prefer a fresh uncommitted 4KB page inside an existing 128KB arena within +/-2GB of `site`
    for (std::uint32_t a = 0U; a < kMaxArenas; ++a) {
        SharedReserveArena& ar = g_arenas[a];
        if (!ar.base) continue;
        const std::uint32_t usedOrRetired = ar.activeMask | ar.leakedMask | ar.retiredMask;
        if (usedOrRetired == 0xFFFFFFFFU) continue;
        for (std::uint32_t p = 0U; p < kPagesPerArena; ++p) {
            const std::uint32_t bit = (1U << p);
            if ((usedOrRetired & bit) != 0U) continue;
            const std::uintptr_t pageAddr = ar.base + static_cast<std::uintptr_t>(p) * kHookPageSize;
            if (!InRel32(site + 5U, pageAddr + kRelayOffset)) continue;
            if (::VirtualAlloc(reinterpret_cast<void*>(pageAddr), kHookPageSize,
                               MEM_COMMIT, PAGE_READWRITE)) {
                std::memset(reinterpret_cast<void*>(pageAddr), 0xCC, kHookPageSize);
                ar.activeMask |= bit;
                outArenaIdx    = a;
                outPageIdx     = p;
                outPageAddr    = pageAddr;
                outWasRetired  = false;
                return true;
            }
        }
    }

    // 2. Reserve one new 128KB arena within +/-0x7FFD0000 of `site` and commit page 0
    std::uint32_t freeArena = kMaxArenas;
    for (std::uint32_t a = 0U; a < kMaxArenas; ++a) {
        if (!g_arenas[a].base) {
            freeArena = a;
            break;
        }
    }
    if (freeArena < kMaxArenas) {
        const std::uintptr_t reqMin = (site > kMaxRel32Span) ? (site - kMaxRel32Span) : 0x10000ULL;
        const std::uintptr_t reqMax = (site <= UINTPTR_MAX - kMaxRel32Span) ? (site + kMaxRel32Span) : UINTPTR_MAX;
        const std::uintptr_t base = ReserveArena64KFast(reqMin, reqMax, site);
        if (base && InRel32(site + 5U, base + kRelayOffset)) {
            if (::VirtualAlloc(reinterpret_cast<void*>(base), kHookPageSize, MEM_COMMIT, PAGE_READWRITE)) {
                std::memset(reinterpret_cast<void*>(base), 0xCC, kHookPageSize);
                g_arenas[freeArena].base              = base;
                g_arenas[freeArena].activeMask        = 1U;
                g_arenas[freeArena].leakedMask        = 0U;
                g_arenas[freeArena].retiredMask       = 0U;
                g_arenas[freeArena].everActivatedMask = 0U;
                outArenaIdx   = freeArena;
                outPageIdx    = 0U;
                outPageAddr   = base;
                outWasRetired = false;
                return true;
            }
        }
        if (base) ::VirtualFree(reinterpret_cast<void*>(base), 0U, MEM_RELEASE);
    }

    // 3. Last resort only: recycle a retired committed RX page (keeps EXECUTE intact on rewrite)
    for (std::uint32_t a = 0U; a < kMaxArenas; ++a) {
        SharedReserveArena& ar = g_arenas[a];
        if (!ar.base || ar.retiredMask == 0U) continue;
        for (std::uint32_t p = 0U; p < kPagesPerArena; ++p) {
            const std::uint32_t bit = (1U << p);
            if ((ar.retiredMask & bit) == 0U || ((ar.activeMask | ar.leakedMask) & bit) != 0U) continue;
            const std::uintptr_t pageAddr = ar.base + static_cast<std::uintptr_t>(p) * kHookPageSize;
            if (!InRel32(site + 5U, pageAddr + kRelayOffset)) continue;
            ar.retiredMask &= ~bit;
            ar.activeMask  |= bit;
            outArenaIdx     = a;
            outPageIdx      = p;
            outPageAddr     = pageAddr;
            outWasRetired   = true;
            return true;
        }
    }
    return false;
}

bool WriteAndSealIsolatedPage(std::uintptr_t pageAddr,
                              const std::uint8_t* codeBuf,
                              std::size_t codeLen,
                              bool wasRetired) noexcept {
    if (!pageAddr || !codeBuf || codeLen == 0U || codeLen > kHookPageSize) return false;
    DWORD oldProt = 0;
    // Retired pages remain executable (RX -> RWX -> RX) so preempted threads exiting origTramp never hit DEP/0xCC.
    const DWORD writeProt = wasRetired ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE;
    if (!::VirtualProtect(reinterpret_cast<void*>(pageAddr), kHookPageSize, writeProt, &oldProt)) {
        return false;
    }
    if (!wasRetired) {
        std::memset(reinterpret_cast<void*>(pageAddr), 0xCC, kHookPageSize);
    }
    std::memcpy(reinterpret_cast<void*>(pageAddr), codeBuf, codeLen);
    if (!::VirtualProtect(reinterpret_cast<void*>(pageAddr), kHookPageSize, PAGE_EXECUTE_READ, &oldProt)) {
        return false;
    }
    ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(pageAddr), kHookPageSize);
    return true;
}

bool WriteRelayTargetSEH(std::uintptr_t pageAddr, std::uintptr_t newTarget) noexcept {
    __try {
        auto* targetSlot = reinterpret_cast<volatile LONG64*>(pageAddr + kRelayTargetOff);
        _InterlockedExchange64(targetSlot, static_cast<LONG64>(newTarget));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void RedirectIsolatedPageRelayLocked(std::uintptr_t pageAddr, std::uintptr_t newTarget) noexcept {
    if (!pageAddr) return;
    DWORD oldProt = 0;
    // Page is live (threads may execute its relay): flip RX -> RWX -> RX (never dropping EXECUTE)
    if (::VirtualProtect(reinterpret_cast<void*>(pageAddr), 64U, PAGE_EXECUTE_READWRITE, &oldProt)) {
        const bool ok = WriteRelayTargetSEH(pageAddr, newTarget);
        DWORD tmpProt = 0;
        ::VirtualProtect(reinterpret_cast<void*>(pageAddr), 64U, oldProt, &tmpProt);
        if (ok) {
            ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(pageAddr), 64U);
        }
    }
}

void ReleaseIsolatedHookPage(std::uint32_t arenaIdx,
                             std::uint32_t pageIdx,
                             bool retainLeaked,
                             bool neverActivated = false) noexcept {
    std::lock_guard<std::mutex> lk(g_arenaMx);
    if (arenaIdx >= kMaxArenas || pageIdx >= kPagesPerArena) return;
    SharedReserveArena& ar = g_arenas[arenaIdx];
    if (!ar.base) return;
    const std::uint32_t bit = (1U << pageIdx);
    ar.activeMask &= ~bit;
    if (retainLeaked) {
        ar.leakedMask |= bit;
        return;
    }
    if (!neverActivated) {
        // Never MEM_DECOMMIT a page that live game threads could still be exiting from.
        ar.everActivatedMask |= bit;
        ar.retiredMask       |= bit;
        return;
    }
    if ((ar.everActivatedMask & bit) != 0U) {
        ar.retiredMask |= bit;
        return;
    }
    const std::uintptr_t pageAddr = ar.base + static_cast<std::uintptr_t>(pageIdx) * kHookPageSize;
    ::VirtualFree(reinterpret_cast<void*>(pageAddr), kHookPageSize, MEM_DECOMMIT);
    if (ar.activeMask == 0U && ar.leakedMask == 0U && ar.retiredMask == 0U && ar.everActivatedMask == 0U) {
        ::VirtualFree(reinterpret_cast<void*>(ar.base), 0U, MEM_RELEASE);
        ar.base = 0U;
    }
}

bool TryReadBytesSEH(std::uintptr_t addr, std::uint8_t* dst, std::size_t len) noexcept {
    return mhw_hook::CopyBytesSEH(addr, dst, len);
}

bool IsCanonicalExecutableAddr(std::uintptr_t addr) noexcept {
    if (!mhw_hook::IsCanonicalUserPtr(addr)) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (::VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0U) return false;
    if (mbi.State != MEM_COMMIT) return false;
    constexpr DWORD kExecMask =
        PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    return (mbi.Protect & kExecMask) != 0U;
}

bool CompareAndPatchBytesAtomicLocked(std::uintptr_t      site,
                                      const std::uint8_t* expected,
                                      const std::uint8_t* desired,
                                      std::size_t         len) noexcept {
    if (!site || !expected || !desired || len < 5U || len > 15U) return false;
    // Reject patches crossing a 16-byte atomic cmpxchg16b boundary (never fall back to non-atomic memcpy)
    if ((site & 15ULL) + len > 16U) {
        return false;
    }
    return mhw_hook::CompareAndPatchBytes(site, expected, desired, len);
}

} // namespace

std::size_t RelocatePrologueX64(std::uintptr_t      srcAddr,
                                const std::uint8_t* srcBytes,
                                std::size_t         srcLen,
                                std::uintptr_t      dstAddr,
                                std::uint8_t*       dstBuf,
                                std::size_t         dstCap) noexcept {
    return mhw_hook::RelocatePrologueX64(srcAddr, srcBytes, srcLen, dstAddr, dstBuf, dstCap);
}

std::uintptr_t ReserveHookArena(std::uintptr_t minSite, std::uintptr_t maxSite) noexcept {
    if (!minSite || maxSite < minSite) return 0U;
    const std::uintptr_t reqMin = (maxSite > kMaxRel32Span) ? (maxSite - kMaxRel32Span) : 0x10000ULL;
    const std::uintptr_t reqMax = (minSite <= UINTPTR_MAX - kMaxRel32Span) ? (minSite + kMaxRel32Span) : UINTPTR_MAX;
    if (reqMax <= reqMin + kArenaReserveSize) return 0U;

    std::lock_guard<std::mutex> lk(g_arenaMx);
    // Reuse an existing arena if one already covers [minSite, maxSite] and has free pages
    for (std::uint32_t a = 0U; a < kMaxArenas; ++a) {
        const SharedReserveArena& ar = g_arenas[a];
        if (!ar.base) continue;
        if ((ar.activeMask | ar.leakedMask) == 0xFFFFFFFFU) continue;
        if (InRel32(minSite + 5U, ar.base + kArenaReserveSize - kHookPageSize) &&
            InRel32(maxSite + 5U, ar.base)) {
            return ar.base;
        }
    }

    std::uint32_t freeArena = kMaxArenas;
    for (std::uint32_t a = 0U; a < kMaxArenas; ++a) {
        if (!g_arenas[a].base) {
            freeArena = a;
            break;
        }
    }
    if (freeArena >= kMaxArenas) return 0U;

    const std::uintptr_t base = ReserveArena64KFast(reqMin, reqMax, maxSite);
    if (!base) return 0U;

    g_arenas[freeArena].base        = base;
    g_arenas[freeArena].activeMask  = 0U;
    g_arenas[freeArena].leakedMask  = 0U;
    g_arenas[freeArena].retiredMask = 0U;
    return base;
}

bool AtomicDetour::Install(std::uintptr_t      site,
                           const std::uint8_t* expectedPrologue,
                           std::size_t         patchLen,
                           const void*         detourFn,
                           char*               errBuf,
                           std::size_t         errCap,
                           bool                allowChain) noexcept {
    if (installed_.load(std::memory_order_acquire)) {
        return true;
    }
    if (!site || !expectedPrologue || !detourFn || patchLen < 5U || patchLen > 15U) {
        FormatErr(errBuf, errCap, "invalid hook args (site=0x%llX len=%zu)",
                  static_cast<unsigned long long>(site), patchLen);
        return false;
    }

    std::lock_guard<std::mutex> codeLk(g_codePatchMx);
    if (installed_.load(std::memory_order_acquire)) {
        return true;
    }

    // Commit one isolated 4KB W^X page inside our shared 64KB +/-2GB reservation ONCE
    // before the CAS retry loop (zero interference with sibling live hooks, <1ms total).
    std::uint32_t  arenaIdx = 0xFFFFFFFFU;
    std::uint32_t  pageIdx  = 0xFFFFFFFFU;
    std::uintptr_t pageAddr = 0U;
    bool           wasRetired = false;
    if (!AllocIsolatedHookPage(site, arenaIdx, pageIdx, pageAddr, wasRetired)) {
        FormatErr(errBuf, errCap, "failed to allocate +/-2GB relay near 0x%llX",
                  static_cast<unsigned long long>(site));
        return false;
    }

    const std::uintptr_t trampAddr = pageAddr + kTrampolineOffset;

    for (int attempt = 0; attempt < kMaxCasRetries; ++attempt) {
        std::uint8_t curBytes[16]{};
        if (!TryReadBytesSEH(site, curBytes, patchLen)) {
            ReleaseIsolatedHookPage(arenaIdx, pageIdx, false, /*neverActivated=*/true);
            FormatErr(errBuf, errCap, "unreadable target at 0x%llX", static_cast<unsigned long long>(site));
            return false;
        }

        const bool     matchesExpected   = (std::memcmp(curBytes, expectedPrologue, patchLen) == 0);
        bool           isChained         = false;
        std::uintptr_t prevTarget        = 0U;
        std::size_t    effectivePatchLen = patchLen;

        if (!matchesExpected) {
            if (allowChain && curBytes[0] == 0xE9U) {
                std::int32_t prevRel = 0;
                std::memcpy(&prevRel, curBytes + 1U, sizeof(prevRel));
                prevTarget = static_cast<std::uintptr_t>(
                    static_cast<std::int64_t>(site + 5U) + static_cast<std::int64_t>(prevRel));
                if (!IsCanonicalExecutableAddr(prevTarget)) {
                    ReleaseIsolatedHookPage(arenaIdx, pageIdx, false, /*neverActivated=*/true);
                    FormatErr(errBuf, errCap,
                              "chained E9 target 0x%llX at 0x%llX is not canonical executable memory",
                              static_cast<unsigned long long>(prevTarget),
                              static_cast<unsigned long long>(site));
                    return false;
                }
                isChained         = true;
                effectivePatchLen = 5U; // Preserve bytes [5..] verbatim when chaining over prior E9
            } else if (allowChain && curBytes[0] == 0xFFU && curBytes[1] == 0x25U) {
                std::uint8_t ind6[6]{};
                if (TryReadBytesSEH(site, ind6, sizeof(ind6))) {
                    std::int32_t disp = 0;
                    std::memcpy(&disp, ind6 + 2U, sizeof(disp));
                    const auto ptrAddr = static_cast<std::uintptr_t>(
                        static_cast<std::int64_t>(site + 6U) + static_cast<std::int64_t>(disp));
                    std::uint8_t ptrBytes[8]{};
                    if (TryReadBytesSEH(ptrAddr, ptrBytes, sizeof(ptrBytes))) {
                        std::memcpy(&prevTarget, ptrBytes, sizeof(prevTarget));
                    }
                }
                if (!IsCanonicalExecutableAddr(prevTarget)) {
                    ReleaseIsolatedHookPage(arenaIdx, pageIdx, false, /*neverActivated=*/true);
                    FormatErr(errBuf, errCap,
                              "chained FF 25 target 0x%llX at 0x%llX is not canonical executable memory",
                              static_cast<unsigned long long>(prevTarget),
                              static_cast<unsigned long long>(site));
                    return false;
                }
                isChained         = true;
                effectivePatchLen = 5U; // Restore exact first 5 bytes on uninstall (byte [5] untouched)
            } else {
                ReleaseIsolatedHookPage(arenaIdx, pageIdx, false, /*neverActivated=*/true);
                FormatErr(errBuf, errCap,
                          "prologue mismatch at 0x%llX (got %02X %02X %02X %02X %02X, exp %02X %02X %02X %02X %02X)",
                          static_cast<unsigned long long>(site),
                          curBytes[0], curBytes[1], curBytes[2], curBytes[3], curBytes[4],
                          expectedPrologue[0], expectedPrologue[1], expectedPrologue[2],
                          expectedPrologue[3], expectedPrologue[4]);
                return false;
            }
        }

        std::uint8_t pageBuf[256];
        std::memset(pageBuf, 0xCC, sizeof(pageBuf));

        // Relay at page + 0x00: 16B aligned abs-jmp to detourFn
        EmitAlignedAbsJmp16(pageBuf + kRelayOffset, reinterpret_cast<std::uintptr_t>(detourFn));

        // Trampoline at page + 0x20:
        //   - Chained: direct 14B abs-jmp to prior hook (`prevTarget`), no prologue copy needed
        //   - Vanilla: relocated stolen prologue + 14B abs-jmp back to `site + patchLen`
        if (isChained) {
            EmitAbsJmp14(pageBuf + kTrampolineOffset, prevTarget);
        } else {
            const std::size_t relocLen = RelocatePrologueX64(
                site, expectedPrologue, patchLen,
                trampAddr, pageBuf + kTrampolineOffset, sizeof(pageBuf) - kTrampolineOffset - 16U);
            if (relocLen == 0U) {
                ReleaseIsolatedHookPage(arenaIdx, pageIdx, false, /*neverActivated=*/true);
                FormatErr(errBuf, errCap, "failed to relocate %zu-byte prologue at 0x%llX",
                          patchLen, static_cast<unsigned long long>(site));
                return false;
            }
            EmitAbsJmp14(pageBuf + kTrampolineOffset + relocLen, site + patchLen);
        }

        if (!WriteAndSealIsolatedPage(pageAddr, pageBuf, sizeof(pageBuf), wasRetired)) {
            ReleaseIsolatedHookPage(arenaIdx, pageIdx, false, /*neverActivated=*/true);
            FormatErr(errBuf, errCap, "WriteAndSealIsolatedPage failed at 0x%llX",
                      static_cast<unsigned long long>(pageAddr));
            return false;
        }

        std::memset(origBytes_, 0, sizeof(origBytes_));
        std::memset(patchBytes_, 0x90, sizeof(patchBytes_));
        std::memcpy(origBytes_, curBytes, effectivePatchLen);

        patchBytes_[0] = 0xE9U;
        const auto rel32 = static_cast<std::int32_t>(
            static_cast<std::int64_t>(pageAddr + kRelayOffset) - static_cast<std::int64_t>(site + 5U));
        std::memcpy(patchBytes_ + 1U, &rel32, sizeof(rel32));

        shuttingDown_.store(false, std::memory_order_release);
        origTramp_.store(reinterpret_cast<void*>(trampAddr), std::memory_order_release);

        if (CompareAndPatchBytesAtomicLocked(site, origBytes_, patchBytes_, effectivePatchLen)) {
            site_          = site;
            slotAddr_      = pageAddr;
            arenaIdx_      = arenaIdx;
            slotIdx_       = pageIdx;
            chainedTarget_ = prevTarget;
            patchLen_      = effectivePatchLen;
            lastUninstallPinned_.store(false, std::memory_order_release);
            chained_.store(isChained, std::memory_order_release);
            installed_.store(true, std::memory_order_release);
            return true;
        }

        // Concurrent patcher raced us (e.g. cpuopt.dll at boot): re-read & retry cleanly!
        origTramp_.store(nullptr, std::memory_order_release);
        ::_mm_pause();
    }

    ReleaseIsolatedHookPage(arenaIdx, pageIdx, false, /*neverActivated=*/true);
    FormatErr(errBuf, errCap, "atomic CAS patch failed after %d retries at 0x%llX",
              kMaxCasRetries, static_cast<unsigned long long>(site));
    return false;
}

static void PinCurrentModuleForActiveStack() noexcept {
    HMODULE pinnedMod = nullptr;
    (void)::GetModuleHandleExA(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCSTR>(&PinCurrentModuleForActiveStack),
        &pinnedMod);
}

bool AtomicDetour::Uninstall(std::uint32_t maxDrainMs) noexcept {
    if (!installed_.load(std::memory_order_acquire)) {
        return true;
    }

    shuttingDown_.store(true, std::memory_order_release);

    bool unpatched = false;
    {
        std::lock_guard<std::mutex> codeLk(g_codePatchMx);
        // Cut off new callers immediately at the isolated relay BEFORE unpatching & draining.
        void* const tramp = origTramp_.load(std::memory_order_acquire);
        if (tramp && slotAddr_) {
            RedirectIsolatedPageRelayLocked(slotAddr_, reinterpret_cast<std::uintptr_t>(tramp));
        }
        unpatched = CompareAndPatchBytesAtomicLocked(site_, patchBytes_, origBytes_, patchLen_);
    }

    // Give any thread that already branched through the relay a moment to enter/exit ScopedCall.
    for (int spin = 0; spin < 64; ++spin) {
        ::_mm_pause();
    }
    if (inFlight_.load(std::memory_order_acquire) == 0U) {
        ::Sleep(1);
    }

    const std::uint32_t limitMs = (maxDrainMs == 0U) ? 1U : maxDrainMs;
    for (std::uint32_t elapsed = 0U;
         elapsed < limitMs && inFlight_.load(std::memory_order_acquire) > 0U;
         ++elapsed) {
        ::Sleep(1);
    }

    const bool drained = (inFlight_.load(std::memory_order_acquire) == 0U);
    if (unpatched && drained) {
        lastUninstallPinned_.store(false, std::memory_order_release);
        origTramp_.store(nullptr, std::memory_order_release);
        ReleaseIsolatedHookPage(arenaIdx_, slotIdx_, /*retainLeaked=*/false, /*neverActivated=*/false);
    } else {
        if (!drained) {
            // Pin module so FreeLibrary NEVER unmaps an active call stack on drain timeout.
            PinCurrentModuleForActiveStack();
            lastUninstallPinned_.store(true, std::memory_order_release);
        } else {
            lastUninstallPinned_.store(false, std::memory_order_release);
        }
        ReleaseIsolatedHookPage(arenaIdx_, slotIdx_, /*retainLeaked=*/true, /*neverActivated=*/false);
    }

    // Publish installed_=false BEFORE clearing site_/patchLen_ so lock-free readers never observe
    // zeroed metadata while installed_ is still true (P0-4).
    installed_.store(false, std::memory_order_release);
    chained_.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> codeLk(g_codePatchMx);
        slotAddr_      = 0U;
        arenaIdx_      = 0xFFFFFFFFU;
        slotIdx_       = 0xFFFFFFFFU;
        site_          = 0U;
        chainedTarget_ = 0U;
        patchLen_      = 0U;
    }
    return unpatched && drained;
}

bool AtomicDetour::MatchesInstalledPatchAtSite() const noexcept {
    std::lock_guard<std::mutex> codeLk(g_codePatchMx);
    if (!installed_.load(std::memory_order_acquire) || !site_ || patchLen_ < 5U || patchLen_ > 15U) {
        return false;
    }
    std::uint8_t live[16]{};
    if (!TryReadBytesSEH(site_, live, patchLen_)) {
        return false;
    }
    return std::memcmp(live, patchBytes_, patchLen_) == 0;
}

bool AtomicDetour::ReadLiveSiteBytes(std::uint8_t outBytes[8], std::size_t& outLen) const noexcept {
    outLen = 0U;
    if (!outBytes) return false;
    std::memset(outBytes, 0, 8U);
    std::lock_guard<std::mutex> codeLk(g_codePatchMx);
    if (!installed_.load(std::memory_order_acquire) || !site_) return false;
    const std::size_t n = (patchLen_ >= 5U && patchLen_ <= 8U) ? patchLen_ : 8U;
    if (!TryReadBytesSEH(site_, outBytes, n)) return false;
    outLen = n;
    return true;
}

} // namespace tas
