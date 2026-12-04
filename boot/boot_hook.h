#pragma once
// ============================================================================
//  mhw_tas_boot.dll — Zero-CRT-Lock Strict-W^X Atomic Detour Installer
//  - Uses KERNEL32 SRWLOCK only (safe inside DllMain & allocator hooks)
//  - Zero dynamic heap allocations (128KB +/-2GB VirtualAlloc relay arenas)
//  - Strict prologue verification + atomic 8B/16B CAS code patching
//  - Full x64 RIP-relative & branch relocation (ModRM RIP, E8/E9, 0F 8x, EB, 7x)
// ============================================================================
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace tas_boot {

class BootDetour {
public:
    BootDetour() noexcept = default;
    ~BootDetour() noexcept = default;

    BootDetour(const BootDetour&)            = delete;
    BootDetour& operator=(const BootDetour&) = delete;

    // Verifies `expectedPrologue[0..patchLen)` at `site` (if `expectedPrologue != nullptr`),
    // relocates instructions into an isolated 4KB W^X page inside +/-2GB, and atomically
    // patches `site` with `E9 rel32` + NOP padding via 8B/16B CAS.
    bool Install(std::uintptr_t      site,
                 const std::uint8_t* expectedPrologue,
                 std::size_t         patchLen,
                 const void*         detourFn,
                 char*               errBuf = nullptr,
                 std::size_t         errCap = 0U) noexcept;

    // Installs an inline hook on a runtime Win32 API (e.g., KERNEL32!GetStartupInfoW)
    // by auto-decoding clean instruction boundaries (>= 5 bytes, <= 15 bytes, within 16B CAS).
    bool InstallDynamic(std::uintptr_t site,
                        const void*    detourFn,
                        char*          errBuf = nullptr,
                        std::size_t    errCap = 0U) noexcept;

    // Atomically restores original bytes at `site` and redirects relay to `origTramp_`
    // (retaining the RX trampoline page so concurrent callers never fault).
    bool Uninstall() noexcept;

    bool IsInstalled() const noexcept { return installed_.load(std::memory_order_acquire); }
    void* OriginalPtr() const noexcept { return origTramp_.load(std::memory_order_acquire); }

    template <typename FnPtr>
    FnPtr Original() const noexcept {
        return reinterpret_cast<FnPtr>(origTramp_.load(std::memory_order_acquire));
    }

private:
    std::atomic<bool>  installed_{ false };
    std::atomic<void*> origTramp_{ nullptr };
    std::uintptr_t     site_      = 0U;
    std::uintptr_t     pageAddr_  = 0U;
    std::size_t        patchLen_  = 0U;
    std::uint8_t       origBytes_[16]{};
    std::uint8_t       patchBytes_[16]{};
};

// Pre-reserves a shared 256KB (64 x 4KB pages) arena within +/-2GB of `[minSite, maxSite]`.
bool ReserveBootHookArena(std::uintptr_t minSite, std::uintptr_t maxSite) noexcept;

// Checks whether `[site .. site + len)` safely matches `expected[0..len)`.
bool VerifyPrologueSEH(std::uintptr_t site, const std::uint8_t* expected, std::size_t len) noexcept;

} // namespace tas_boot
