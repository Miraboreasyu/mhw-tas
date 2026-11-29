#include "tas_engine.h"

#include "mhw_1523_world.h"
#include "mhw_rng_math.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <intrin.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>

namespace tas {
namespace {

constexpr float         kFixedFps               = 60.0f;
constexpr float         kFixedDeltaTime         = 1.0f;
constexpr float         kFixedDeltaSec          = 1.0f / 60.0f;
constexpr float         kMinTargetFps           = 30.0f;
constexpr float         kMaxTargetFps           = 240.0f;
constexpr float         kTurboFpsLimit          = 1000000.0f; // Never 0.0f (div-by-zero hang in updateTiming)

inline float SanitizeTargetFps(float fps) noexcept {
    if (!std::isfinite(fps) || fps < kMinTargetFps) return kFixedFps;
    if (fps > kMaxTargetFps) return kMaxTargetFps;
    return fps;
}

inline bool IsLegacyFixed60Fps(float fps) noexcept {
    return std::fabs(fps - 60.0f) < 0.01f;
}

inline float ComputeFixedDt60(float targetFps) noexcept {
    const float safeFps = SanitizeTargetFps(targetFps);
    return IsLegacyFixed60Fps(safeFps) ? kFixedDeltaTime : (60.0f / safeFps);
}

inline float ComputeFixedDtSec(float targetFps) noexcept {
    const float safeFps = SanitizeTargetFps(targetFps);
    return IsLegacyFixed60Fps(safeFps) ? kFixedDeltaSec : ((60.0f / safeFps) / 60.0f);
}

inline std::uint64_t ComputeVirtualClockMs(std::uint64_t baseMs,
                                           std::uint64_t simFrames,
                                           float targetFps) noexcept {
    const float safeFps = SanitizeTargetFps(targetFps);
    if (IsLegacyFixed60Fps(safeFps)) {
        return baseMs + (simFrames * 1000ULL) / 60ULL;
    }
    return baseMs + static_cast<std::uint64_t>(
        (static_cast<double>(simFrames) * 1000.0) / static_cast<double>(safeFps));
}
constexpr std::uint32_t kDefaultVerify10Frames  = 120U;       // 2.0s neutral check when no tape loaded
constexpr std::uint64_t kRestartTimeoutMs       = 45000ULL;   // Outer safety net for cold Hub load + retries (#110)
// Canonical monotonic phase alignment (#103): 420000 = 7 * 60000 is divisible by
// 2, 3, 4, 5, 6, 7, 8, 10, 12, 14, 15, 16, 20, 25, 30, 60, 100, 120, 600, 1000
// so uMhCamera (% 3), cPlayerTarget (& 1), 0x1411DF570 (% N), and % 100 share exact phase on every run!
constexpr std::uint32_t kWallFramePhaseAlign    = 420000U;
constexpr std::uint64_t kWallMsPhaseAlign       = 60000ULL;

inline void AlignVirtualClockBases(std::uint64_t  rawWallMs,
                                   std::uint32_t  rawWallFrame,
                                   std::uint64_t& outBaseMs,
                                   std::uint32_t& outBaseWf) noexcept {
    const std::uint64_t alignedWf =
        ((static_cast<std::uint64_t>(rawWallFrame) / static_cast<std::uint64_t>(kWallFramePhaseAlign)) + 1ULL) *
        static_cast<std::uint64_t>(kWallFramePhaseAlign);
    outBaseWf = static_cast<std::uint32_t>(alignedWf);
    outBaseMs = ((rawWallMs / kWallMsPhaseAlign) + 1ULL) * kWallMsPhaseAlign;
}

using MainUpdateTimingFn = void(__fastcall*)(std::uintptr_t mhMain);
using UnitSortMoveLineFn = void(__fastcall*)(std::uintptr_t moveLine,
                                             std::uintptr_t outJobArray,
                                             std::uint32_t* outJobCount);
using SMhPadMoveFn       = void(__fastcall*)(std::uintptr_t sMhPad);
using SMhKeyboardMoveFn  = void(__fastcall*)(std::uintptr_t sMhKb);
using SMhMouseMoveFn     = void(__fastcall*)(std::uintptr_t sMhMouse);
using PlCmdCtrlUpdateFn        = void(__fastcall*)(std::uintptr_t cmdCtrl);
using CameraMoveFn             = void(__fastcall*)(std::uintptr_t camUnit);
using ObjColConsumeContactsFn  = void(__fastcall*)(std::uintptr_t cpObjCol);
using DispatchRenderWorkersFn  = void(__fastcall*)(std::uintptr_t sMhRender);
using SMhRenderMoveFn          = void(__fastcall*)(std::uintptr_t sMhRender);
using UmbraShadowCullFn        = std::uint8_t(__fastcall*)(std::uintptr_t sUmbra,
                                                           std::uintptr_t camData,
                                                           std::uintptr_t shadowData);
using UmbraCameraCullFn        = std::uint8_t(__fastcall*)(std::uintptr_t sUmbra,
                                                           std::uintptr_t camData);
using SMhSceneMoveFn           = void(__fastcall*)(std::uintptr_t sMhScene);
using SMhSpeedTreeMoveFn       = void(__fastcall*)(std::uintptr_t sMhSpeedTree);
using SMhUnitMoveAfterLineFn   = void(__fastcall*)(std::uintptr_t sUnit, std::uint32_t lineIdx);
using GuiObjEffectDrawFn       = void(__fastcall*)(std::uintptr_t guiObjEffect, std::uintptr_t guiDrawCtx);
using BaseModelDrawModelFn     = void(__fastcall*)(std::uintptr_t model,
                                                   std::uintptr_t cDraw,
                                                   std::uintptr_t modelRes,
                                                   std::uintptr_t matRes,
                                                   std::uintptr_t drawCtx);
using SMhInstancingV50Fn       = void(__fastcall*)(std::uintptr_t sMhInstancing);
using NetworkMoveFn            = void(__fastcall*)(std::uintptr_t sNet);
using UnitMoveLineFn           = void(__fastcall*)(std::uintptr_t sUnit, std::uint32_t lineIdx);
using IsCommandAllowedFn       = std::uint8_t(__fastcall*)(std::uintptr_t cmdCtrl, std::int32_t cmdId);

std::uint64_t GetQpcFreqCached() noexcept {
    static std::atomic<std::uint64_t> sFreq{ 0ULL };
    std::uint64_t f = sFreq.load(std::memory_order_acquire);
    if (f == 0ULL) {
        LARGE_INTEGER li{};
        ::QueryPerformanceFrequency(&li);
        f = (li.QuadPart > 0) ? static_cast<std::uint64_t>(li.QuadPart) : 1ULL;
        sFreq.store(f, std::memory_order_release);
    }
    return f;
}

inline bool HostSupportsEngineMode(const MhwRngHostApi* host) noexcept {
    return host != nullptr &&
           host->structSize >= (offsetof(MhwRngHostApi, GetEngineMode) + sizeof(host->GetEngineMode)) &&
           host->SetEngineMode != nullptr &&
           host->GetEngineMode != nullptr;
}

inline bool HostSupportsSetMasterSeed(const MhwRngHostApi* host) noexcept {
    return host != nullptr &&
           host->structSize >= (offsetof(MhwRngHostApi, SetMasterSeed) + sizeof(host->SetMasterSeed)) &&
           host->SetMasterSeed != nullptr;
}

inline bool IsUserPtr(std::uintptr_t p) noexcept {
    return mhw_sdk::IsValidUserPtr(p, 0x7ULL);
}

inline float ClampUnit(float v) noexcept {
    if (!std::isfinite(v)) return 0.0f;
    if (v < -1.0f) return -1.0f;
    if (v >  1.0f) return  1.0f;
    return v;
}

inline float Clamp01(float v) noexcept {
    if (!std::isfinite(v)) return 0.0f;
    if (v < 0.0f) return 0.0f;
    if (v > 1.0f) return 1.0f;
    return v;
}

inline float StickMag(float x, float y) noexcept {
    const float m = std::sqrt(x * x + y * y);
    return (m > 1.0f) ? 1.0f : m;
}

// ---- Pure SEH-Safe Low-Level Game Memory Helpers (ZERO C++ unwind objects!) ----

// Patch P1 (`cUnit::stampCurFrameDrawnPassMask @ 0x1422290F0`, 16B-aligned):
// Atomic 16-byte CAS converting `or [rcx+0x54], eax; ret` -> `lock or [rcx+0x54], eax; ret`.
bool ApplyPatchP1AtomicSEH(std::uintptr_t site,
                           bool& outAppliedByUs,
                           bool& outAlreadyPatched) noexcept {
    outAppliedByUs    = false;
    outAlreadyPatched = false;
    if (!IsUserPtr(site) || (site & 0xFULL) != 0ULL) return false;

    std::uint8_t cur[16]{};
    __try {
        std::memcpy(cur, reinterpret_cast<const void*>(site), 16U);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }

    if (std::memcmp(cur, addr::kPatchP1PatchedBytes, 16U) == 0) {
        outAlreadyPatched = true;
        return true;
    }
    if (std::memcmp(cur, addr::kPatchP1OrigBytes, 16U) != 0) {
        return false;
    }

    DWORD oldProt = 0UL;
    void* ptr = reinterpret_cast<void*>(site);
    if (!::VirtualProtect(ptr, 16U, PAGE_EXECUTE_READWRITE, &oldProt)) {
        return false;
    }

    alignas(16) long long expected[2]{};
    alignas(16) long long desired[2]{};
    std::memcpy(expected, addr::kPatchP1OrigBytes, 16U);
    std::memcpy(desired, addr::kPatchP1PatchedBytes, 16U);

    unsigned char ok = 0U;
    __try {
        ok = _InterlockedCompareExchange128(reinterpret_cast<volatile long long*>(site),
                                            desired[1], desired[0], expected);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0U;
    }

    DWORD dummyProt = 0UL;
    (void)::VirtualProtect(ptr, 16U, oldProt, &dummyProt);
    (void)::FlushInstructionCache(::GetCurrentProcess(), ptr, 16U);

    if (ok != 0U) {
        outAppliedByUs = true;
        return true;
    }
    if (std::memcmp(expected, addr::kPatchP1PatchedBytes, 16U) == 0) {
        outAlreadyPatched = true;
        return true;
    }
    return false;
}

bool RestorePatchP1AtomicSEH(std::uintptr_t site) noexcept {
    if (!IsUserPtr(site) || (site & 0xFULL) != 0ULL) return false;

    std::uint8_t cur[16]{};
    __try {
        std::memcpy(cur, reinterpret_cast<const void*>(site), 16U);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (std::memcmp(cur, addr::kPatchP1OrigBytes, 16U) == 0) {
        return true;
    }
    if (std::memcmp(cur, addr::kPatchP1PatchedBytes, 16U) != 0) {
        return false;
    }

    DWORD oldProt = 0UL;
    void* ptr = reinterpret_cast<void*>(site);
    if (!::VirtualProtect(ptr, 16U, PAGE_EXECUTE_READWRITE, &oldProt)) {
        return false;
    }

    alignas(16) long long expected[2]{};
    alignas(16) long long desired[2]{};
    std::memcpy(expected, addr::kPatchP1PatchedBytes, 16U);
    std::memcpy(desired, addr::kPatchP1OrigBytes, 16U);

    unsigned char ok = 0U;
    __try {
        ok = _InterlockedCompareExchange128(reinterpret_cast<volatile long long*>(site),
                                            desired[1], desired[0], expected);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ok = 0U;
    }

    DWORD dummyProt = 0UL;
    (void)::VirtualProtect(ptr, 16U, oldProt, &dummyProt);
    (void)::FlushInstructionCache(::GetCurrentProcess(), ptr, 16U);
    return (ok != 0U) || (std::memcmp(expected, addr::kPatchP1OrigBytes, 16U) == 0);
}

bool CountLiveMainWorkersSEH(std::uintptr_t mhMain, std::uint32_t& outLiveWorkers) noexcept {
    outLiveWorkers = 0U;
    if (!IsUserPtr(mhMain)) return false;
    __try {
        std::uint32_t cnt = 0U;
        for (std::uint32_t i = 1U; i <= addr::kMainWorkerSlotMax; ++i) {
            const std::uintptr_t slotBase =
                mhMain + static_cast<std::uintptr_t>(i) * addr::kMainWorkerSlotStride;
            // sMain::executeJob @ 0x14225E8B4..0x14225E940 stores a Win32 CreateThread HANDLE
            // (small kernel handle like 0x0A4C < 0x10000, 4B-aligned — NOT an IsUserPtr!) at
            // +0x9E8F8+i*0x48, alongside workerIdx==i (+0x9E928), activeFlag==1 (+0x9E92C),
            // shutdownFlag==0 (+0x9E930), 16B-aligned heap eventBox* (+0x9E908), and the
            // worker's Win32 threadId (+0x9E900, written by worker proc @ 0x14225F2C3 before SetEvent).
            const std::uintptr_t hThread     = *reinterpret_cast<const volatile std::uintptr_t*>(slotBase + addr::kOffMainWorkerSlotBase);
            const std::uint32_t  threadId    = *reinterpret_cast<const volatile std::uint32_t*>(slotBase + addr::kOffMainWorkerThreadIdOff);
            const std::uintptr_t eventBox    = *reinterpret_cast<const volatile std::uintptr_t*>(slotBase + addr::kOffMainWorkerEventBoxOff);
            const std::uint32_t  workerIdx   = *reinterpret_cast<const volatile std::uint32_t*>(slotBase + addr::kOffMainWorkerIndexOff);
            const std::uint32_t  activeFlag  = *reinterpret_cast<const volatile std::uint32_t*>(slotBase + addr::kOffMainWorkerActiveOff);
            const std::uint8_t   shutdownFlg = *reinterpret_cast<const volatile std::uint8_t*>(slotBase + addr::kOffMainWorkerShutdownOff);
            if (hThread == 0U || hThread == static_cast<std::uintptr_t>(-1) ||
                threadId == 0U || !IsUserPtr(eventBox) ||
                workerIdx != i || activeFlag != 1U || shutdownFlg != 0U) {
                break;
            }
            ++cnt;
        }
        outLiveWorkers = cnt;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outLiveWorkers = 0U;
        return false;
    }
}

bool TryRaiseMainThreadNumForScopeSEH(std::uintptr_t mhMain,
                                      std::uint32_t targetThreads,
                                      std::uint32_t& outSavedCC) noexcept {
    outSavedCC = 1U;
    if (!IsUserPtr(mhMain) || targetThreads < kFfMtMinThreads || targetThreads > kFfMtMaxThreads) {
        return false;
    }
    __try {
        const std::uint8_t created = *reinterpret_cast<const volatile std::uint8_t*>(mhMain + addr::kOffMainThreadsCreated);
        if (created == 0U) return false;
        const std::uint32_t cur = *reinterpret_cast<const volatile std::uint32_t*>(mhMain + addr::kOffMainThreadNum);
        if (cur != 1U) return false; // Only raise from locked ST=1 (never clobber nested/external value)
        outSavedCC = cur;
        // Transiently raise ONLY sMain+0xCC mThreadNum; NEVER touch +0xD0 mRequestThreadNum!
        *reinterpret_cast<volatile std::uint32_t*>(mhMain + addr::kOffMainThreadNum) = targetThreads;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void RestoreMainThreadNumAfterScopeSEH(std::uintptr_t mhMain, std::uint32_t savedCC) noexcept {
    if (!IsUserPtr(mhMain)) return;
    __try {
        *reinterpret_cast<volatile std::uint32_t*>(mhMain + addr::kOffMainThreadNum) = savedCC;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

__declspec(noinline) std::uintptr_t ProfCaptureCallSlot() noexcept {
    return reinterpret_cast<std::uintptr_t>(_AddressOfReturnAddress());
}

void Invoke1ArgWithProfSlotSEH(void(__fastcall* orig)(std::uintptr_t),
                               std::uintptr_t arg,
                               std::atomic<std::uintptr_t>* profBaseSlot) {
    if (profBaseSlot) {
        profBaseSlot->store(ProfCaptureCallSlot(), std::memory_order_release);
    }
    __try {
        orig(arg);
    } __finally {
        if (profBaseSlot) {
            profBaseSlot->store(0U, std::memory_order_release);
        }
    }
}

void InvokeMainThreadScope1ArgSEH(void(__fastcall* orig)(std::uintptr_t),
                                  std::uintptr_t arg,
                                  std::uintptr_t mhMain,
                                  std::uint32_t targetThreads,
                                  FfMtScopeState* scopeState,
                                  FfMtScope scope,
                                  bool& outRaised,
                                  std::atomic<std::uintptr_t>* profBaseSlot = nullptr) {
    outRaised = false;
    std::uint32_t savedCC = 1U;
    const bool raised = TryRaiseMainThreadNumForScopeSEH(mhMain, targetThreads, savedCC);
    if (!raised) {
        if (profBaseSlot) {
            profBaseSlot->store(ProfCaptureCallSlot(), std::memory_order_release);
        }
        __try {
            orig(arg);
        } __finally {
            if (profBaseSlot) {
                profBaseSlot->store(0U, std::memory_order_release);
            }
        }
        return;
    }
    outRaised = true;
    if (scopeState) scopeState->Enter(scope);
    if (profBaseSlot) {
        profBaseSlot->store(ProfCaptureCallSlot(), std::memory_order_release);
    }
    __try {
        orig(arg);
    } __finally {
        if (profBaseSlot) {
            profBaseSlot->store(0U, std::memory_order_release);
        }
        RestoreMainThreadNumAfterScopeSEH(mhMain, savedCC);
        if (scopeState) scopeState->Leave(scope);
    }
}

bool TryRaiseUmbraThreadsForScopeSEH(std::uintptr_t sUmbra,
                                     std::uint32_t maxTargetThreads,
                                     std::uint32_t& outSavedActive) noexcept {
    outSavedActive = 1U;
    if (!IsUserPtr(sUmbra) || maxTargetThreads < kFfMtMinThreads) return false;
    __try {
        const std::uint32_t curActive = *reinterpret_cast<const volatile std::uint32_t*>(sUmbra + addr::kOffUmbraActiveThreads);
        const std::uint32_t maxPool   = *reinterpret_cast<const volatile std::uint32_t*>(sUmbra + addr::kOffUmbraMaxThreads);
        if (curActive != 1U || maxPool < kFfMtMinThreads || maxPool > kFfMtMaxUmbraThreads) {
            return false;
        }
        // `sUmbra::dispatch @ 0x1426E5441` unconditionally iterates all 4 worker slots (`ebp = 4`)
        // at `sUmbra + 0x30A358 + j*8`; verify all 4 pointers are valid before enabling MT dispatch.
        for (std::uint32_t j = 0U; j < kFfMtMaxUmbraThreads; ++j) {
            const std::uintptr_t jobThr = *reinterpret_cast<const volatile std::uintptr_t*>(
                sUmbra + addr::kOffUmbraWorkerSlots + static_cast<std::uintptr_t>(j) * sizeof(std::uintptr_t));
            if (!IsUserPtr(jobThr)) return false;
        }
        const std::uint32_t desired = (maxTargetThreads < maxPool) ? maxTargetThreads : maxPool;
        if (desired < kFfMtMinThreads) return false;
        outSavedActive = curActive;
        *reinterpret_cast<volatile std::uint32_t*>(sUmbra + addr::kOffUmbraActiveThreads) = desired;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void RestoreUmbraThreadsAfterScopeSEH(std::uintptr_t sUmbra, std::uint32_t savedActive) noexcept {
    if (!IsUserPtr(sUmbra)) return;
    __try {
        *reinterpret_cast<volatile std::uint32_t*>(sUmbra + addr::kOffUmbraActiveThreads) = savedActive;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

std::uint8_t InvokeUmbraShadowScopeSEH(UmbraShadowCullFn orig,
                                       std::uintptr_t sUmbra,
                                       std::uintptr_t camData,
                                       std::uintptr_t shadowData,
                                       std::uint32_t maxTargetThreads,
                                       FfMtScopeState* scopeState,
                                       bool& outRaised) {
    outRaised = false;
    std::uint32_t savedActive = 1U;
    const bool raised = TryRaiseUmbraThreadsForScopeSEH(sUmbra, maxTargetThreads, savedActive);
    if (!raised) {
        return orig(sUmbra, camData, shadowData);
    }
    outRaised = true;
    std::uint8_t ret = 0U;
    if (scopeState) scopeState->Enter(kFfMtScopeUmbraShadow);
    __try {
        ret = orig(sUmbra, camData, shadowData);
    } __finally {
        RestoreUmbraThreadsAfterScopeSEH(sUmbra, savedActive);
        if (scopeState) scopeState->Leave(kFfMtScopeUmbraShadow);
    }
    return ret;
}

std::uint8_t InvokeUmbraCameraScopeSEH(UmbraCameraCullFn orig,
                                       std::uintptr_t sUmbra,
                                       std::uintptr_t camData,
                                       std::uint32_t maxTargetThreads,
                                       FfMtScopeState* scopeState,
                                       bool& outRaised) {
    outRaised = false;
    std::uint32_t savedActive = 1U;
    const bool raised = TryRaiseUmbraThreadsForScopeSEH(sUmbra, maxTargetThreads, savedActive);
    if (!raised) {
        return orig(sUmbra, camData);
    }
    outRaised = true;
    std::uint8_t ret = 0U;
    if (scopeState) scopeState->Enter(kFfMtScopeUmbraCamera);
    __try {
        ret = orig(sUmbra, camData);
    } __finally {
        RestoreUmbraThreadsAfterScopeSEH(sUmbra, savedActive);
        if (scopeState) scopeState->Leave(kFfMtScopeUmbraCamera);
    }
    return ret;
}

void InvokeGuiObjEffectDrawSEH(GuiObjEffectDrawFn orig,
                               std::uintptr_t guiObjEffect,
                               std::uintptr_t guiDrawCtx,
                               std::uint32_t* depthSlot,
                               const MhwRngHostApi* fastBypassHost) {
    ++(*depthSlot);
    const bool fastBypassPushed = MhwRng_HostPushThreadFastBypass(fastBypassHost);
    __try {
        orig(guiObjEffect, guiDrawCtx);
    } __finally {
        if (fastBypassPushed) {
            (void)MhwRng_HostPopThreadFastBypass(fastBypassHost);
        }
        if (*depthSlot > 0U) --(*depthSlot);
    }
}

bool ReadUnitMoveLineMetaSEH(std::uintptr_t sUnit,
                             std::uint32_t lineIdx,
                             std::uintptr_t& outHead,
                             std::uint32_t& outFlags,
                             std::uint16_t& outCount) noexcept {
    outHead  = 0U;
    outFlags = 0U;
    outCount = 0U;
    if (!IsUserPtr(sUnit) || lineIdx >= kFfMtMoveLineMax) return false;
    __try {
        const std::uintptr_t off = static_cast<std::uintptr_t>(lineIdx) * addr::kUnitMoveLineStride;
        outHead  = *reinterpret_cast<const volatile std::uintptr_t*>(sUnit + off + addr::kOffUnitMoveLineHead);
        outFlags = *reinterpret_cast<const volatile std::uint32_t*>(sUnit + off + addr::kOffUnitMoveLineFlags);
        outCount = *reinterpret_cast<const volatile std::uint16_t*>(sUnit + off + addr::kOffUnitMoveLineUnitCount);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outHead  = 0U;
        outFlags = 0U;
        outCount = 0U;
        return false;
    }
}

bool ScanUnitLineForWaterWaveSEH(std::uintptr_t head,
                                 std::uintptr_t waterWaveVft,
                                 bool& outHasWaterWave) noexcept {
    outHasWaterWave = false;
    if (head == 0U) return true;
    if (!IsUserPtr(head)) {
        outHasWaterWave = true; // Fail-safe to serial on suspicious pointer
        return false;
    }
    __try {
        std::uintptr_t cur = head;
        for (std::uint32_t iter = 0U; iter < 4096U && cur != 0U; ++iter) {
            if (!IsUserPtr(cur)) {
                outHasWaterWave = true;
                return false;
            }
            const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(cur);
            if (vft == waterWaveVft) {
                outHasWaterWave = true;
                return true;
            }
            cur = *reinterpret_cast<const volatile std::uintptr_t*>(cur + addr::kOffUnitNext);
        }
        if (cur != 0U) {
            // List exceeded sanity cap -> fail-safe to serial
            outHasWaterWave = true;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outHasWaterWave = true;
        return false;
    }
}

bool TryRaiseUnitMoveAfterScopeSEH(std::uintptr_t mhMain,
                                   std::uintptr_t sUnit,
                                   std::uint32_t lineIdx,
                                   std::uint32_t targetThreads,
                                   std::uint32_t& outSavedCC,
                                   std::uint32_t& outSavedThresh,
                                   std::uint32_t& outSavedAfterUs) noexcept {
    outSavedCC      = 1U;
    outSavedThresh  = 0U;
    outSavedAfterUs = 0U;
    if (!IsUserPtr(mhMain) || !IsUserPtr(sUnit) || lineIdx >= kFfMtMoveLineMax ||
        targetThreads < kFfMtMinThreads || targetThreads > kFfMtMaxThreads) {
        return false;
    }
    __try {
        const std::uint8_t created = *reinterpret_cast<const volatile std::uint8_t*>(mhMain + addr::kOffMainThreadsCreated);
        if (created == 0U) return false;
        const std::uint32_t curCC = *reinterpret_cast<const volatile std::uint32_t*>(mhMain + addr::kOffMainThreadNum);
        if (curCC != 1U) return false;

        const std::uintptr_t afterUsAddr = sUnit + static_cast<std::uintptr_t>(lineIdx) * addr::kUnitMoveLineStride + addr::kOffUnitMoveLineAfterUs;
        const std::uint32_t savedThresh  = *reinterpret_cast<const volatile std::uint32_t*>(sUnit + addr::kOffUnitParallelThresholdUs);
        const std::uint32_t savedAfterUs = *reinterpret_cast<const volatile std::uint32_t*>(afterUsAddr);

        outSavedCC      = curCC;
        outSavedThresh  = savedThresh;
        outSavedAfterUs = savedAfterUs;

        *reinterpret_cast<volatile std::uint32_t*>(mhMain + addr::kOffMainThreadNum) = targetThreads;
        *reinterpret_cast<volatile std::uint32_t*>(sUnit + addr::kOffUnitParallelThresholdUs) = 0U;
        if (savedAfterUs == 0U) {
            // `0x14221B47E` uses `jbe` (`afterUs > threshold`), so ensure 1 > 0 even on Frame 0!
            *reinterpret_cast<volatile std::uint32_t*>(afterUsAddr) = 1U;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void RestoreUnitMoveAfterScopeSEH(std::uintptr_t mhMain,
                                  std::uintptr_t sUnit,
                                  std::uint32_t lineIdx,
                                  std::uint32_t savedCC,
                                  std::uint32_t savedThresh,
                                  std::uint32_t savedAfterUs) noexcept {
    __try {
        if (IsUserPtr(sUnit) && lineIdx < kFfMtMoveLineMax) {
            const std::uintptr_t afterUsAddr = sUnit + static_cast<std::uintptr_t>(lineIdx) * addr::kUnitMoveLineStride + addr::kOffUnitMoveLineAfterUs;
            *reinterpret_cast<volatile std::uint32_t*>(sUnit + addr::kOffUnitParallelThresholdUs) = savedThresh;
            *reinterpret_cast<volatile std::uint32_t*>(afterUsAddr) = savedAfterUs;
        }
        if (IsUserPtr(mhMain)) {
            *reinterpret_cast<volatile std::uint32_t*>(mhMain + addr::kOffMainThreadNum) = savedCC;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void InvokeUnitMoveAfterScopeSEH(SMhUnitMoveAfterLineFn orig,
                                 std::uintptr_t sUnit,
                                 std::uint32_t lineIdx,
                                 std::uintptr_t mhMain,
                                 std::uint32_t targetThreads,
                                 FfMtScopeState* scopeState,
                                 bool& outRaised) {
    outRaised = false;
    std::uint32_t savedCC      = 1U;
    std::uint32_t savedThresh  = 0U;
    std::uint32_t savedAfterUs = 0U;
    const bool raised = TryRaiseUnitMoveAfterScopeSEH(mhMain, sUnit, lineIdx, targetThreads,
                                                      savedCC, savedThresh, savedAfterUs);
    if (!raised) {
        orig(sUnit, lineIdx);
        return;
    }
    outRaised = true;
    std::uint32_t prevLine = 0xFFFFFFFFU;
    if (scopeState) {
        prevLine = scopeState->activeUnitV50Line.exchange(lineIdx, std::memory_order_acq_rel);
        scopeState->Enter(kFfMtScopeUnitMoveAfter);
    }
    __try {
        orig(sUnit, lineIdx);
    } __finally {
        RestoreUnitMoveAfterScopeSEH(mhMain, sUnit, lineIdx, savedCC, savedThresh, savedAfterUs);
        if (scopeState) {
            scopeState->Leave(kFfMtScopeUnitMoveAfter);
            scopeState->activeUnitV50Line.store(prevLine, std::memory_order_release);
        }
    }
}

// Classify sNetwork session state across ALL 4 session slots (+0x258/+0x260/+0x268/+0x270,
// matching sNetwork::move @ 0x1422ADB7A's r14d=4 loop: Quest, Lobby, & auxiliary sessions).
//   - StrictlyOffline: valid sNet and NO session has online flag (+0xBFF0 & 1) active -> full skip.
//   - OnlineSession:   valid sNet and >=1 session online -> 10Hz (100ms) throttle iff solo (!IsMultiplayerQuestLive).
//   - FaultOrUnknown:  invalid pointer or SEH fault -> fail safe (never skip/throttle).
enum class NetSessionStatus : std::uint8_t {
    FaultOrUnknown  = 0,
    StrictlyOffline = 1,
    OnlineSession   = 2
};

NetSessionStatus ClassifyNetworkSessionSEH(std::uintptr_t sNet) noexcept {
    if (!IsUserPtr(sNet)) return NetSessionStatus::FaultOrUnknown;
    __try {
        for (std::size_t k = 0U; k < 4U; ++k) {
            const std::size_t off = addr::kOffNetworkQuestSession + k * sizeof(std::uintptr_t);
            const std::uintptr_t wrap = *reinterpret_cast<const volatile std::uintptr_t*>(sNet + off);
            if (!IsUserPtr(wrap)) continue;
            const std::uintptr_t db = *reinterpret_cast<const volatile std::uintptr_t*>(wrap + addr::kOffSessionWrapperDb);
            if (!IsUserPtr(db)) continue;
            const std::uint8_t flags = *reinterpret_cast<const volatile std::uint8_t*>(db + addr::kOffSessionDbOnlineFlags);
            if ((flags & 1U) != 0U) return NetSessionStatus::OnlineSession;
        }
        return NetSessionStatus::StrictlyOffline;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return NetSessionStatus::FaultOrUnknown;
    }
}

// Pure POD SEH helpers for auto-neutralizing `cpuopt` `parallel_contacts = on` during active TAS.
// Validates `sMhCollision` vtable (`0x033F8330`) and `Collider+0x40 <= 1` (`+0x8528`) before touching any byte.
bool NeutralizeParallelContactsSEH(std::uintptr_t exeBase,
                                   std::uintptr_t mhMain,
                                   bool captureOrig,
                                   std::uint8_t outOrig[3],
                                   bool& outCaptured,
                                   bool& outWroteNonZero) noexcept {
    outCaptured     = false;
    outWroteNonZero = false;
    if (exeBase == 0U || !IsUserPtr(mhMain)) return false;
    __try {
        const std::uintptr_t sColl = *reinterpret_cast<const volatile std::uintptr_t*>(mhMain + addr::kOffMhMainCollision);
        if (!IsUserPtr(sColl)) return false;
        const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(sColl);
        if (vft != exeBase + addr::kRvaMhCollisionVft) return false;
        const std::uint8_t en = *reinterpret_cast<const volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderEnabledFlag);
        if (en > 1U) return false;

        const std::uint8_t b0 = *reinterpret_cast<const volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderSetupParallel);
        const std::uint8_t b1 = *reinterpret_cast<const volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderContactParallel);
        const std::uint8_t b2 = *reinterpret_cast<const volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderPhase3Parallel);
        if (captureOrig && outOrig) {
            outOrig[0]  = b0;
            outOrig[1]  = b1;
            outOrig[2]  = b2;
            outCaptured = true;
        }
        *reinterpret_cast<volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderSetupParallel)   = 0U;
        *reinterpret_cast<volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderContactParallel) = 0U;
        *reinterpret_cast<volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderPhase3Parallel)  = 0U;
        outWroteNonZero = (b0 != 0U || b1 != 0U || b2 != 0U);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool RestoreParallelContactsSEH(std::uintptr_t exeBase,
                                std::uintptr_t mhMain,
                                const std::uint8_t saved[3]) noexcept {
    if (exeBase == 0U || !IsUserPtr(mhMain) || !saved) return false;
    __try {
        const std::uintptr_t sColl = *reinterpret_cast<const volatile std::uintptr_t*>(mhMain + addr::kOffMhMainCollision);
        if (!IsUserPtr(sColl)) return false;
        const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(sColl);
        if (vft != exeBase + addr::kRvaMhCollisionVft) return false;
        const std::uint8_t en = *reinterpret_cast<const volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderEnabledFlag);
        if (en > 1U) return false;

        *reinterpret_cast<volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderSetupParallel)   = saved[0];
        *reinterpret_cast<volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderContactParallel) = saved[1];
        *reinterpret_cast<volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderPhase3Parallel)  = saved[2];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Pure POD SEH helpers for temporary Steam session/quest join blocking (#244, 0 new hooks, KERNEL32-only).
struct SteamSessionSlotInfo {
    bool           valid        = false;
    bool           hostOnline   = false;
    std::uintptr_t steamSession = 0U;
    std::uint64_t  lobbyId      = 0ULL;
    std::uint8_t   isLocked     = 0U;
    std::uint8_t   isHost       = 0U;
    std::uint8_t   isOnline     = 0U;
    std::uint32_t  lobbyType    = 0U;
};

bool ReadSteamSessionSlotSEH(std::uintptr_t exeBase,
                             std::uintptr_t exeEnd,
                             std::size_t slot,
                             SteamSessionSlotInfo& out) noexcept {
    out = SteamSessionSlotInfo{};
    if (slot >= 2U || exeBase == 0U || (exeBase + addr::kRvaSNetworkPtr + sizeof(std::uintptr_t)) > exeEnd) {
        return false;
    }
    __try {
        const std::uintptr_t sNet = *reinterpret_cast<const volatile std::uintptr_t*>(exeBase + addr::kRvaSNetworkPtr);
        if (!IsUserPtr(sNet)) return false;
        const std::size_t sessOff = addr::kOffNetworkQuestSession + slot * sizeof(std::uintptr_t);
        const std::uintptr_t sess = *reinterpret_cast<const volatile std::uintptr_t*>(sNet + sessOff);
        if (!IsUserPtr(sess)) return false;
        const std::uintptr_t sessVft = *reinterpret_cast<const volatile std::uintptr_t*>(sess);
        if (sessVft != exeBase + addr::kRvaNetworkSessionVft) return false;
        const std::uintptr_t ss = *reinterpret_cast<const volatile std::uintptr_t*>(sess + addr::kOffNetworkSessionSteamDriver);
        if (!IsUserPtr(ss)) return false;
        const std::uintptr_t ssVft = *reinterpret_cast<const volatile std::uintptr_t*>(ss);
        if (ssVft != exeBase + addr::kRvaSteamSessionVft) return false;

        const std::uint8_t  isLocked  = *reinterpret_cast<const volatile std::uint8_t*>(ss + addr::kOffSteamSessionIsLocked);
        const std::uint8_t  isHost    = *reinterpret_cast<const volatile std::uint8_t*>(ss + addr::kOffSteamSessionIsHost);
        const std::uint8_t  isOnline  = *reinterpret_cast<const volatile std::uint8_t*>(ss + addr::kOffSteamSessionIsOnline);
        const std::uint32_t lobbyType = *reinterpret_cast<const volatile std::uint32_t*>(ss + addr::kOffSteamSessionLobbyType);
        const std::uint64_t lobbyId   = *reinterpret_cast<const volatile std::uint64_t*>(ss + addr::kOffSteamSessionLobbyId);
        if (isLocked > 1U || isHost > 1U || isOnline > 1U || lobbyType > 2U) return false;

        out.valid        = true;
        out.steamSession = ss;
        out.lobbyId      = lobbyId;
        out.isLocked     = isLocked;
        out.isHost       = isHost;
        out.isOnline     = isOnline;
        out.lobbyType    = lobbyType;
        out.hostOnline   = (isOnline == 1U && isHost == 1U && lobbyId != 0ULL);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = SteamSessionSlotInfo{};
        return false;
    }
}

bool ApplySteamSessionLockSEH(std::uintptr_t exeBase,
                              std::uintptr_t exeEnd,
                              std::uintptr_t steamSession,
                              std::uint8_t targetLocked,
                              std::uint32_t curLobbyType,
                              std::uint32_t targetLobbyType,
                              TasEngine::SteamSessionApplyLobbyTypeFn testFnOrNull) noexcept {
    if (!IsUserPtr(steamSession)) return false;
    __try {
        *reinterpret_cast<volatile std::uint8_t*>(steamSession + addr::kOffSteamSessionIsLocked) = targetLocked;
        if (curLobbyType != targetLobbyType) {
            if (testFnOrNull != nullptr) {
                testFnOrNull(steamSession, targetLobbyType);
            } else if (exeBase != 0U &&
                       exeBase + addr::kRvaSteamSessionApplyLobbyType + sizeof(addr::kSteamSessionApplyLobbyTypeProto) <= exeEnd) {
                const std::uintptr_t fnAddr = exeBase + addr::kRvaSteamSessionApplyLobbyType;
                if (std::memcmp(reinterpret_cast<const void*>(fnAddr),
                                addr::kSteamSessionApplyLobbyTypeProto,
                                sizeof(addr::kSteamSessionApplyLobbyTypeProto)) == 0) {
                    const auto applyFn = reinterpret_cast<TasEngine::SteamSessionApplyLobbyTypeFn>(fnAddr);
                    applyFn(steamSession, targetLobbyType);
                }
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Inner volatile readers called EXCLUSIVELY inside ReadLine15UnitPuritySEH's __try block.
// NOTE: `mNodeCount (+0x158)` is intentionally NOT checked here (verified against mhw_15.23):
//   - `uMhModel::move @ 0x141FBCD4E` skips `0x1412DD9A0` when `!(+0x5C & 1)`.
//   - `uMhModel::move @ 0x141FBD001` & `uGimmickSpeedTree::move @ 0x141CF0ABB` tail-call `0x1412E0020`,
//     whose first instruction (`0x1412E0026`) immediately returns when `!(+0x5C & 1)`.
//   - `cpObjCollision::move @ 0x1412DD520` calls `vft[+0x78]` (`0x14023D430` ret no-op) and NEVER
//     reads `+0x158` or `+0x168` (static gimmicks keep pre-built static nodes in `+0x158` while inactive).
bool IsObjCollisionPureInactiveUnsafe(std::uintptr_t exeBase, std::uintptr_t comp) noexcept {
    if (!IsUserPtr(comp)) return false;
    const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(comp);
    if (vft != exeBase + addr::kRvaCompObjCollisionVft) return false;
    const std::uint8_t af = *reinterpret_cast<const volatile std::uint8_t*>(comp + addr::kOffObjCollActiveFlag);
    if ((af & 1U) != 0U) return false;
    if (*reinterpret_cast<const volatile std::uintptr_t*>(comp + addr::kOffObjCollHitBuf) != 0U) return false;
    for (std::uint32_t i = 0U; i < addr::kObjCollHitSlotCount; ++i) {
        const std::size_t off = addr::kOffObjCollHitSlotBase + static_cast<std::size_t>(i) * addr::kOffObjCollHitSlotStride;
        if (*reinterpret_cast<const volatile std::uint32_t*>(comp + off) != 0U) return false;
    }
    for (std::uint32_t i = 0U; i < addr::kObjCollCoolSlotCount; ++i) {
        const std::size_t off = addr::kOffObjCollCoolRefBase + static_cast<std::size_t>(i) * addr::kOffObjCollHitSlotStride;
        if (*reinterpret_cast<const volatile std::uintptr_t*>(comp + off) != 0U) return false;
    }
    return true;
}

bool IsChainManagerPureEmptyUnsafe(std::uintptr_t exeBase, std::uintptr_t comp) noexcept {
    if (!IsUserPtr(comp)) return false;
    const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(comp);
    if (vft != exeBase + addr::kRvaCompChainManagerVft) return false;
    return *reinterpret_cast<const volatile std::uint64_t*>(comp + addr::kOffChainMgrCount) == 0ULL;
}

bool IsBindInstCtrlPureUnsafe(std::uintptr_t exeBase, std::uintptr_t comp) noexcept {
    if (!IsUserPtr(comp)) return false;
    const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(comp);
    if (vft != exeBase + addr::kRvaCompBindInstCtrlVft) return false;
    if (*reinterpret_cast<const volatile std::uint8_t*>(comp + addr::kOffBindCtrlInitFlag) != 0U) return false;
    if (*reinterpret_cast<const volatile std::uint32_t*>(comp + addr::kOffBindCtrlListCount) != 0U) return false;
    if (*reinterpret_cast<const volatile std::uint64_t*>(comp + addr::kOffBindCtrlTrack0) != 0ULL) return false;
    return true;
}

bool IsBindLightCtrlPureUnsafe(std::uintptr_t exeBase, std::uintptr_t comp) noexcept {
    if (!IsUserPtr(comp)) return false;
    const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(comp);
    if (vft != exeBase + addr::kRvaCompBindLightCtrlVft) return false;
    return *reinterpret_cast<const volatile std::uint8_t*>(comp + addr::kOffBindLightActiveFlag) == 0U;
}

bool ReadWwiseListenerPosSEH(std::uintptr_t exeBase,
                             std::uintptr_t exeEnd,
                             float outPos[3]) noexcept {
    outPos[0] = 0.0f;
    outPos[1] = 0.0f;
    outPos[2] = 0.0f;
    if (exeBase == 0U || exeBase + addr::kRvaSWwiseListenerPtr + sizeof(std::uintptr_t) > exeEnd) {
        return false;
    }
    __try {
        const std::uintptr_t listener = *reinterpret_cast<const volatile std::uintptr_t*>(
            exeBase + addr::kRvaSWwiseListenerPtr);
        if (!IsUserPtr(listener)) return false;
        const float x = *reinterpret_cast<const volatile float*>(listener + addr::kOffWwiseListenerPos + 0U);
        const float y = *reinterpret_cast<const volatile float*>(listener + addr::kOffWwiseListenerPos + 4U);
        const float z = *reinterpret_cast<const volatile float*>(listener + addr::kOffWwiseListenerPos + 8U);
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) return false;
        outPos[0] = x;
        outPos[1] = y;
        outPos[2] = z;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outPos[0] = 0.0f;
        outPos[1] = 0.0f;
        outPos[2] = 0.0f;
        return false;
    }
}

// Pure early-out check for `cpWwiseTimeline::vft+0x30 @ 0x14130AE50` (called inside ReadLine15UnitPuritySEH __try):
//   1. byte[comp+0xA0] == 0 || !(byte[comp+0x5C] & 1) -> immediate ret @ 0x14130AE67/71 (writes only comp+0x8D)
//   2. dword[comp+0x80] == 0 -> immediate ret in both main (0x14130AF48) & cull helper 0x14130B740 (0x14130B755)
//   3. byte[comp+0x8C] != 0 (already culled), valid static owning unit (owner == unit, (state&0xE)!=0, custom==0),
//      cullDist > 0, and distSq(owner+0x240..+0x248, listenerPos) > cullDist^2 -> skips 0x14130B740 & returns @ 0x14130AF32!
bool IsWwiseTimelinePureUnsafe(std::uintptr_t exeBase,
                               std::uintptr_t unit,
                               std::uintptr_t comp,
                               bool hasListenerPos,
                               const float listenerPos[3]) noexcept {
    if (!IsUserPtr(comp)) return false;
    const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(comp);
    if (vft != exeBase + addr::kRvaCompWwiseTimelineVft) return false;
    const std::uint8_t initFlag   = *reinterpret_cast<const volatile std::uint8_t*>(comp + addr::kOffWwiseTimelineInitFlag);
    const std::uint8_t activeFlag = *reinterpret_cast<const volatile std::uint8_t*>(comp + addr::kOffWwiseTimelineActiveFlag);
    if (initFlag == 0U || (activeFlag & 1U) == 0U) return true;
    const std::uint32_t groupCnt = *reinterpret_cast<const volatile std::uint32_t*>(comp + addr::kOffWwiseTimelineGroupCount);
    if (groupCnt == 0U) return true;
    const std::uint8_t culledFlag = *reinterpret_cast<const volatile std::uint8_t*>(comp + addr::kOffWwiseTimelineCulledFlag);
    if (culledFlag == 0U || !hasListenerPos || !listenerPos) return false;
    const std::uintptr_t owner = *reinterpret_cast<const volatile std::uintptr_t*>(comp + addr::kOffWwiseTimelineOwner);
    if (!IsUserPtr(owner) || owner != unit) return false;
    const std::uint8_t ownerState = *reinterpret_cast<const volatile std::uint8_t*>(owner + addr::kOffUnitState);
    if ((ownerState & 0x0EU) == 0U) return false;
    const std::uint8_t ownerCustom = *reinterpret_cast<const volatile std::uint8_t*>(owner + addr::kOffMhModelCustomModeFlag);
    if (ownerCustom != 0U) return false;
    const float cullDist = *reinterpret_cast<const volatile float*>(comp + addr::kOffWwiseTimelineCullDist);
    if (!std::isfinite(cullDist) || !(cullDist > 0.0f)) return false;
    const float ox = *reinterpret_cast<const volatile float*>(owner + addr::kOffModelWorldPos + 0U);
    const float oy = *reinterpret_cast<const volatile float*>(owner + addr::kOffModelWorldPos + 4U);
    const float oz = *reinterpret_cast<const volatile float*>(owner + addr::kOffModelWorldPos + 8U);
    if (!std::isfinite(ox) || !std::isfinite(oy) || !std::isfinite(oz)) return false;
    // Exact FP operation order matching 0x14130AEAF..0x14130AEF2: ((dy^2 + dx^2) + dz^2) > cullDist^2
    const float dx = ox - listenerPos[0];
    const float dy = oy - listenerPos[1];
    const float dz = oz - listenerPos[2];
    const float distSq = ((dy * dy) + (dx * dx)) + (dz * dz);
    const float rSq    = cullDist * cullDist;
    return std::isfinite(distSq) && std::isfinite(rSq) && (distSq > rSq);
}

// Pure early-out check for `cpConstraintLightController::vft+0x30 @ 0x1411FF270 -> 0x141200B60`:
//   qword[comp+0x90] == 0 (mParamRes == null) -> immediate ret @ 0x141200B74.
bool IsConstraintLightCtrlPureUnsafe(std::uintptr_t exeBase, std::uintptr_t comp) noexcept {
    if (!IsUserPtr(comp)) return false;
    const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(comp);
    if (vft != exeBase + addr::kRvaCompConstraintLightCtrlVft) return false;
    return *reinterpret_cast<const volatile std::uintptr_t*>(comp + addr::kOffConstraintLightParamRes) == 0U;
}

bool WalkCompMoveListPureUnsafe(std::uintptr_t exeBase,
                                std::uintptr_t unit,
                                std::uintptr_t head,
                                bool allowObjColl,
                                bool allowChainMgr,
                                bool allowBindCtrl,
                                bool allowBindLight,
                                bool allowWwiseTimeline,
                                bool allowConstraintLight,
                                bool hasListenerPos,
                                const float listenerPos[3],
                                std::uintptr_t* outRejectedComp) noexcept {
    if (head == 0U) return true;
    constexpr std::uint32_t kMaxNodes = 8U;
    std::uintptr_t visited[kMaxNodes]{};
    std::uintptr_t cur = head;
    for (std::uint32_t step = 0U; step < kMaxNodes; ++step) {
        if (cur == 0U) return true;
        if (!IsUserPtr(cur)) {
            if (outRejectedComp && *outRejectedComp == 0U) *outRejectedComp = cur;
            return false;
        }
        for (std::uint32_t p = 0U; p < step; ++p) {
            if (visited[p] == cur) {
                if (outRejectedComp && *outRejectedComp == 0U) *outRejectedComp = cur;
                return false;
            }
        }
        visited[step] = cur;
        const std::uintptr_t cVft = *reinterpret_cast<const volatile std::uintptr_t*>(cur);
        bool nodeOk = false;
        if (allowObjColl && cVft == exeBase + addr::kRvaCompObjCollisionVft) {
            nodeOk = IsObjCollisionPureInactiveUnsafe(exeBase, cur);
        } else if (allowChainMgr && cVft == exeBase + addr::kRvaCompChainManagerVft) {
            nodeOk = IsChainManagerPureEmptyUnsafe(exeBase, cur);
        } else if (allowBindCtrl && cVft == exeBase + addr::kRvaCompBindInstCtrlVft) {
            nodeOk = IsBindInstCtrlPureUnsafe(exeBase, cur);
        } else if (allowBindLight && cVft == exeBase + addr::kRvaCompBindLightCtrlVft) {
            nodeOk = IsBindLightCtrlPureUnsafe(exeBase, cur);
        } else if (allowWwiseTimeline && cVft == exeBase + addr::kRvaCompWwiseTimelineVft) {
            nodeOk = IsWwiseTimelinePureUnsafe(exeBase, unit, cur, hasListenerPos, listenerPos);
        } else if (allowConstraintLight && cVft == exeBase + addr::kRvaCompConstraintLightCtrlVft) {
            nodeOk = IsConstraintLightCtrlPureUnsafe(exeBase, cur);
        }
        if (!nodeOk) {
            if (outRejectedComp && *outRejectedComp == 0U) *outRejectedComp = cur;
            return false;
        }
        cur = *reinterpret_cast<const volatile std::uintptr_t*>(cur + addr::kOffCompMoveNext);
    }
    if (cur != 0U) {
        if (outRejectedComp && *outRejectedComp == 0U) *outRejectedComp = cur;
        return false;
    }
    return true;
}

// Pure SEH reader for Line 15 & Line 10 split-pass purity classification (0-ULP predicate in tas_ff_mt.h).
bool ReadLine15UnitPuritySEH(std::uintptr_t exeBase,
                             std::uintptr_t unit,
                             Line15UnitPurityInput& outIn,
                             bool hasListenerPos = false,
                             const float listenerPos[3] = nullptr,
                             std::uintptr_t* outRejectedComp = nullptr) noexcept {
    outIn = Line15UnitPurityInput{};
    if (outRejectedComp) *outRejectedComp = 0U;
    if (!IsUserPtr(unit) || exeBase == 0U) return false;
    __try {
        const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(unit);
        if (!IsUserPtr(vft)) return false;
        outIn.compListHead = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffUnitCompListHead);

        const std::uintptr_t gmVft       = exeBase + addr::kRvaGimmickModelVft;
        const std::uintptr_t stVft       = exeBase + addr::kRvaGimmickSpeedTreeVft;
        const std::uintptr_t ropeVft     = exeBase + addr::kRvaIvyRopeVft;
        const std::uintptr_t bindMIvft   = exeBase + addr::kRvaBindBaseModelInstanceVft;
        const std::uintptr_t bindMNIvft  = exeBase + addr::kRvaBindBaseModelNoInstanceVft;
        const std::uintptr_t bindSTvft   = exeBase + addr::kRvaBindSpeedTreeVft;
        const std::uintptr_t bindSTNIvft = exeBase + addr::kRvaBindSpeedTreeNoInstanceVft;

        if (vft == gmVft) {
            outIn.kind = Line15UnitKind::GimmickModel;
            const std::uintptr_t colPtr = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffModelPrimaryColl);
            if (IsUserPtr(colPtr)) {
                const std::uint8_t af = *reinterpret_cast<const volatile std::uint8_t*>(colPtr + addr::kOffObjCollActiveFlag);
                outIn.hasActiveColl = ((af & 1U) != 0U);
            }
            outIn.customModeFlag = *reinterpret_cast<const volatile std::uint8_t*>(unit + addr::kOffMhModelCustomModeFlag);
            outIn.secondaryCtrl  = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffMhModelSecondaryCtrl);
            outIn.preCbCount     = *reinterpret_cast<const volatile std::uint64_t*>(unit + addr::kOffMhModelPreCbCount);
            outIn.postCbCount    = *reinterpret_cast<const volatile std::uint64_t*>(unit + addr::kOffMhModelPostCbCount);
            outIn.tailCbCount    = *reinterpret_cast<const volatile std::uint64_t*>(unit + addr::kOffMhModelTailCbCount);

            const std::uintptr_t preTarget  = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffMhModelPreCbTarget);
            const std::uintptr_t preFn0     = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffMhModelPreCbFn0);
            const std::uintptr_t postTarget = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffMhModelPostCbTarget);
            const std::uintptr_t postFn0    = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffMhModelPostCbFn0);
            const std::uintptr_t tailTarget = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffMhModelTailCbTarget);
            const std::uintptr_t tailFn0    = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffMhModelTailCbFn0);

            outIn.preCbPure  = IsDefaultMhModelCbPure(outIn.preCbCount, preTarget, preFn0, unit, exeBase + addr::kRvaMhModelDefaultPreCbFn);
            outIn.postCbPure = IsDefaultMhModelCbPure(outIn.postCbCount, postTarget, postFn0, unit, exeBase + addr::kRvaMhModelDefaultPostCbFn);
            outIn.tailCbPure = IsDefaultMhModelCbPure(outIn.tailCbCount, tailTarget, tailFn0, unit, exeBase + addr::kRvaMhModelDefaultTailCbFn);
            outIn.extraCtrl  = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffGimmickModelExtraCtrl);

            const std::uintptr_t chainMgr = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffGimmickModelChainMgr);
            outIn.chainMgrPure = (chainMgr == 0U) || IsChainManagerPureEmptyUnsafe(exeBase, chainMgr);
            if (!outIn.chainMgrPure && outRejectedComp && *outRejectedComp == 0U) {
                *outRejectedComp = chainMgr;
            }
            outIn.compListPure = WalkCompMoveListPureUnsafe(
                exeBase, unit, outIn.compListHead,
                /*allowObjColl=*/true, /*allowChainMgr=*/true,
                /*allowBindCtrl=*/false, /*allowBindLight=*/false,
                /*allowWwiseTimeline=*/true, /*allowConstraintLight=*/true,
                hasListenerPos, listenerPos,
                outRejectedComp);
            return true;
        }
        if (vft == stVft) {
            outIn.kind = Line15UnitKind::GimmickSpeedTree;
            const std::uintptr_t colPtr = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffSpeedTreeColl);
            if (IsUserPtr(colPtr)) {
                const std::uint8_t af = *reinterpret_cast<const volatile std::uint8_t*>(colPtr + addr::kOffObjCollActiveFlag);
                outIn.hasActiveColl = ((af & 1U) != 0U);
            }
            outIn.compListPure = WalkCompMoveListPureUnsafe(
                exeBase, unit, outIn.compListHead,
                /*allowObjColl=*/true, /*allowChainMgr=*/false,
                /*allowBindCtrl=*/false, /*allowBindLight=*/false,
                /*allowWwiseTimeline=*/true, /*allowConstraintLight=*/true,
                hasListenerPos, listenerPos,
                outRejectedComp);
            return true;
        }
        if (vft == ropeVft) {
            // uIvyRope::move @ 0x141F7FDD0 NEVER calls cComponentManager::move (+0x88 / cpRope).
            outIn.kind         = Line15UnitKind::IvyRope;
            outIn.compListPure = true;
            outIn.ivyState     = *reinterpret_cast<const volatile std::uint32_t*>(unit + addr::kOffIvyRopeState);
            outIn.ivyParent    = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffIvyRopeParentUnit);
            return true;
        }
        if (vft == bindMIvft || vft == bindSTvft) {
            const bool isSpeedTree = (vft == bindSTvft);
            outIn.kind = isSpeedTree ? Line15UnitKind::BindSpeedTree : Line15UnitKind::BindBaseModelInstance;
            outIn.bindDirtyFlag = *reinterpret_cast<const volatile std::uint8_t*>(
                unit + (isSpeedTree ? addr::kOffBindSpeedTreeDirtyFlag : addr::kOffBindModelDirtyFlag));
            const std::uintptr_t directCtrl = *reinterpret_cast<const volatile std::uintptr_t*>(
                unit + (isSpeedTree ? addr::kOffBindSpeedTreeCtrl : addr::kOffBindModelCtrl));
            outIn.bindCtrlPure = (directCtrl == 0U) || IsBindInstCtrlPureUnsafe(exeBase, directCtrl);
            if (!outIn.bindCtrlPure && outRejectedComp && *outRejectedComp == 0U) {
                *outRejectedComp = directCtrl;
            }
            outIn.compListPure = WalkCompMoveListPureUnsafe(
                exeBase, unit, outIn.compListHead,
                /*allowObjColl=*/false, /*allowChainMgr=*/false,
                /*allowBindCtrl=*/true, /*allowBindLight=*/true,
                /*allowWwiseTimeline=*/false, /*allowConstraintLight=*/false,
                false, nullptr,
                outRejectedComp);
            return true;
        }
        if (vft == bindMNIvft || vft == bindSTNIvft) {
            outIn.kind = (vft == bindSTNIvft)
                ? Line15UnitKind::BindSpeedTreeNoInstance
                : Line15UnitKind::BindBaseModelNoInstance;
            outIn.compListPure = WalkCompMoveListPureUnsafe(
                exeBase, unit, outIn.compListHead,
                /*allowObjColl=*/false, /*allowChainMgr=*/false,
                /*allowBindCtrl=*/true, /*allowBindLight=*/true,
                /*allowWwiseTimeline=*/false, /*allowConstraintLight=*/false,
                false, nullptr,
                outRejectedComp);
            return true;
        }
        outIn.kind = Line15UnitKind::Other;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outIn = Line15UnitPurityInput{};
        if (outRejectedComp) *outRejectedComp = 0U;
        return false;
    }
}

struct UnitMoveLineHeaderInfo {
    bool           skipLine    = false;
    bool           queuesEmpty = false;
    std::uintptr_t head        = 0U;
    float          mainDt      = 0.0f;
    float          targetFps   = 60.0f;
    float          scale       = 1.0f;
};

bool ReadUnitMoveLineHeaderSEH(std::uintptr_t sMain,
                               std::uintptr_t sUnit,
                               std::uint32_t lineIdx,
                               UnitMoveLineHeaderInfo& out) noexcept {
    out = UnitMoveLineHeaderInfo{};
    if (!IsUserPtr(sMain) || !IsUserPtr(sUnit) || lineIdx >= kFfMtMoveLineMax) return false;
    __try {
        const std::uint8_t mainPause = *reinterpret_cast<const volatile std::uint8_t*>(sMain + addr::kOffMainPause);
        const std::uint8_t mainSkip  = *reinterpret_cast<const volatile std::uint8_t*>(sMain + addr::kOffMainSkip);
        if (mainPause == 0U && mainSkip != 0U) {
            out.skipLine = true;
            return true;
        }
        const std::uintptr_t base = sUnit + static_cast<std::uintptr_t>(lineIdx) * addr::kUnitMoveLineStride;
        const std::uint32_t flags = *reinterpret_cast<const volatile std::uint32_t*>(base + addr::kOffUnitMoveLineFlags);
        const std::uintptr_t head = *reinterpret_cast<const volatile std::uintptr_t*>(base + addr::kOffUnitMoveLineHead);
        if (((flags >> 3U) & 1U) != 0U || head == 0U) {
            out.skipLine = true;
            return true;
        }
        const std::uint32_t parSetup = *reinterpret_cast<const volatile std::uint32_t*>(base + addr::kOffUnitMoveLineParSetupCnt);
        const std::uint32_t serSetup = *reinterpret_cast<const volatile std::uint32_t*>(base + addr::kOffUnitMoveLineSerSetupCnt);
        const std::uint32_t killCnt  = *reinterpret_cast<const volatile std::uint32_t*>(base + addr::kOffUnitMoveLineKillCnt);
        out.queuesEmpty = (parSetup == 0U && serSetup == 0U && killCnt == 0U);
        out.head        = head;
        out.mainDt      = *reinterpret_cast<const volatile float*>(sMain + addr::kOffMainDeltaTime);
        out.targetFps   = *reinterpret_cast<const volatile float*>(sMain + addr::kOffMainTargetFps);
        out.scale       = *reinterpret_cast<const volatile float*>(base + addr::kOffUnitMoveLineSpeedScale);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = UnitMoveLineHeaderInfo{};
        return false;
    }
}

bool WriteUnitMoveLineDeltasSEH(std::uintptr_t sUnit,
                                std::uint32_t lineIdx,
                                float mainDt,
                                float targetFps,
                                float scale) noexcept {
    if (!IsUserPtr(sUnit) || lineIdx >= kFfMtMoveLineMax) return false;
    __try {
        const std::uintptr_t base = sUnit + static_cast<std::uintptr_t>(lineIdx) * addr::kUnitMoveLineStride;
        const float lineDt    = mainDt * scale;
        const float lineDtSec = lineDt / targetFps;
        *reinterpret_cast<volatile float*>(base + addr::kOffUnitMoveLineDeltaTime) = lineDt;
        *reinterpret_cast<volatile float*>(base + addr::kOffUnitMoveLineDeltaSec)  = lineDtSec;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void WriteUnitMoveLineElapsedUsSEH(std::uintptr_t sUnit,
                                   std::uint32_t lineIdx,
                                   std::uint32_t elapsedUs) noexcept {
    if (!IsUserPtr(sUnit) || lineIdx >= kFfMtMoveLineMax) return;
    __try {
        const std::uintptr_t base = sUnit + static_cast<std::uintptr_t>(lineIdx) * addr::kUnitMoveLineStride;
        *reinterpret_cast<volatile std::uint32_t*>(base + addr::kOffUnitMoveLineMoveUs) = elapsedUs;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool ReadUnitNextSEH(std::uintptr_t unit, std::uintptr_t& outNext) noexcept {
    outNext = 0U;
    if (!IsUserPtr(unit)) return false;
    __try {
        outNext = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffUnitNext);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outNext = 0U;
        return false;
    }
}

bool ReadUnitNextAndStateSEH(std::uintptr_t unit,
                             std::uintptr_t& outNext,
                             std::uint32_t& outState) noexcept {
    outNext  = 0U;
    outState = 0U;
    if (!IsUserPtr(unit)) return false;
    __try {
        outNext  = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffUnitNext);
        outState = *reinterpret_cast<const volatile std::uint32_t*>(unit + addr::kOffUnitState);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outNext  = 0U;
        outState = 0U;
        return false;
    }
}

bool ReadUnitMoveLineHeadSEH(std::uintptr_t sUnit,
                             std::uint32_t lineIdx,
                             std::uintptr_t& outHead) noexcept {
    outHead = 0U;
    if (!IsUserPtr(sUnit) || lineIdx >= kFfMtMoveLineMax) return false;
    __try {
        const std::uintptr_t base = sUnit + static_cast<std::uintptr_t>(lineIdx) * addr::kUnitMoveLineStride;
        outHead = *reinterpret_cast<const volatile std::uintptr_t*>(base + addr::kOffUnitMoveLineHead);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outHead = 0U;
        return false;
    }
}

bool VerifyUnitQueueHelpersSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    if (exeBase == 0U || exeEnd <= exeBase) return false;
    auto checkOne = [&](std::uint32_t rva, const std::uint8_t* proto, std::size_t len) noexcept -> bool {
        if (exeBase + rva + len > exeEnd) return false;
        return std::memcmp(reinterpret_cast<const void*>(exeBase + rva), proto, len) == 0;
    };
    __try {
        return checkOne(addr::kRvaUnitGenericSetup, addr::kUnitGenericSetupProto, sizeof(addr::kUnitGenericSetupProto)) &&
               checkOne(addr::kRvaUnitOnKill,       addr::kUnitOnKillProto,       sizeof(addr::kUnitOnKillProto)) &&
               checkOne(addr::kRvaMtArrayRemovePtr, addr::kMtArrayRemovePtrProto, sizeof(addr::kMtArrayRemovePtrProto)) &&
               checkOne(addr::kRvaMtArrayGrowPtr,   addr::kMtArrayGrowPtrProto,   sizeof(addr::kMtArrayGrowPtrProto));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool CanDrainMoveLineQueuesSEH(std::uintptr_t sUnit, std::uint32_t lineIdx) noexcept {
    if (!IsUserPtr(sUnit) || lineIdx >= kFfMtMoveLineMax) return false;
    __try {
        const std::uintptr_t base = sUnit + static_cast<std::uintptr_t>(lineIdx) * addr::kUnitMoveLineStride;
        const std::size_t arrOffs[3] = {
            addr::kOffUnitMoveLineParSetupArr,
            addr::kOffUnitMoveLineSerSetupArr,
            addr::kOffUnitMoveLineKillArr
        };
        for (std::size_t off : arrOffs) {
            const std::uintptr_t arr = base + off;
            const std::uint32_t  cnt = *reinterpret_cast<const volatile std::uint32_t*>(arr + addr::kOffMtArrayCount);
            if (cnt > 65536U) return false;
            if (cnt > 0U) {
                const std::uintptr_t data = *reinterpret_cast<const volatile std::uintptr_t*>(arr + addr::kOffMtArrayData);
                if (!IsUserPtr(data)) return false;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadMainMtActiveFlagSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    if (exeBase == 0U || exeBase + addr::kRvaMainMtActiveFlag + 1U > exeEnd) return false;
    __try {
        return *reinterpret_cast<const volatile std::uint8_t*>(exeBase + addr::kRvaMainMtActiveFlag) != 0U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadUnitActiveMaskSEH(std::uintptr_t sUnit, std::uint64_t& outMask) noexcept {
    outMask = 0ULL;
    if (!IsUserPtr(sUnit)) return false;
    __try {
        outMask = *reinterpret_cast<const volatile std::uint64_t*>(sUnit + addr::kOffUnitActiveMask);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outMask = 0ULL;
        return false;
    }
}

bool ReadMtArrayCountAndDataSEH(std::uintptr_t arr,
                                std::uint32_t& outCount,
                                std::uintptr_t& outData) noexcept {
    outCount = 0U;
    outData  = 0U;
    if (!IsUserPtr(arr)) return false;
    __try {
        outCount = *reinterpret_cast<const volatile std::uint32_t*>(arr + addr::kOffMtArrayCount);
        outData  = *reinterpret_cast<const volatile std::uintptr_t*>(arr + addr::kOffMtArrayData);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outCount = 0U;
        outData  = 0U;
        return false;
    }
}

bool ReadMtArrayElemSEH(std::uintptr_t data,
                        std::uint32_t idx,
                        std::uintptr_t& outElem) noexcept {
    outElem = 0U;
    if (!IsUserPtr(data)) return false;
    __try {
        outElem = *reinterpret_cast<const volatile std::uintptr_t*>(
            data + static_cast<std::uintptr_t>(idx) * sizeof(std::uintptr_t));
        return IsUserPtr(outElem);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outElem = 0U;
        return false;
    }
}

bool ReadUnitStateAndMaskSEH(std::uintptr_t unit,
                             std::uint32_t& outState,
                             std::uint64_t& outGroupMask) noexcept {
    outState     = 0U;
    outGroupMask = 0ULL;
    if (!IsUserPtr(unit)) return false;
    __try {
        outState     = *reinterpret_cast<const volatile std::uint32_t*>(unit + addr::kOffUnitState);
        outGroupMask = *reinterpret_cast<const volatile std::uint64_t*>(unit + addr::kOffUnitGroupMask);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outState     = 0U;
        outGroupMask = 0ULL;
        return false;
    }
}

bool WriteUnitStateSEH(std::uintptr_t unit, std::uint32_t newState) noexcept {
    if (!IsUserPtr(unit)) return false;
    __try {
        *reinterpret_cast<volatile std::uint32_t*>(unit + addr::kOffUnitState) = newState;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool PushMainQueuedJobSEH(std::uintptr_t mhMain,
                          std::uintptr_t arg0,
                          std::uintptr_t fnAddr,
                          bool& outFull) noexcept {
    outFull = false;
    if (!IsUserPtr(mhMain)) return false;
    __try {
        auto* pCnt = reinterpret_cast<volatile std::uint32_t*>(mhMain + addr::kOffMainQueuedJobCount);
        const std::uint32_t cnt = *pCnt;
        if (cnt >= addr::kMainQueuedJobCap) {
            outFull = true;
            return false;
        }
        const std::uintptr_t slot = mhMain + addr::kOffMainQueuedJobBase +
                                    static_cast<std::uintptr_t>(cnt) * sizeof(UnitJobItem);
        *reinterpret_cast<volatile std::uintptr_t*>(slot + 0x00U) = arg0;
        *reinterpret_cast<volatile std::uintptr_t*>(slot + 0x08U) = fnAddr;
        *reinterpret_cast<volatile std::uint32_t*>(slot + 0x18U)  = 0U;
        *pCnt = cnt + 1U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void ClearMtArrayCountSEH(std::uintptr_t arr) noexcept {
    if (!IsUserPtr(arr)) return;
    __try {
        *reinterpret_cast<volatile std::uint32_t*>(arr + addr::kOffMtArrayCount) = 0U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void AppendMtArrayDeferredSEH(std::uintptr_t arr,
                              std::uintptr_t elem,
                              TasEngine::MtArrayGrowPtrFn growFn) noexcept {
    if (!IsUserPtr(arr)) return;
    __try {
        auto* pCnt = reinterpret_cast<volatile std::uint32_t*>(arr + addr::kOffMtArrayCount);
        auto* pCap = reinterpret_cast<volatile std::uint32_t*>(arr + addr::kOffMtArrayCap);
        std::uint32_t cnt = *pCnt;
        std::uint32_t cap = *pCap;
        if (cnt >= cap) {
            if (!growFn) return;
            growFn(arr, cap + 0x20U);
            cnt = *pCnt;
            cap = *pCap;
            if (cnt >= cap) return;
        }
        const std::uintptr_t data = *reinterpret_cast<const volatile std::uintptr_t*>(arr + addr::kOffMtArrayData);
        if (!IsUserPtr(data)) return;
        *reinterpret_cast<volatile std::uintptr_t*>(
            data + static_cast<std::uintptr_t>(cnt) * sizeof(std::uintptr_t)) = elem;
        *pCnt = cnt + 1U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// Isolated SEH invalidation of `sUnit+0x3DD870/+0x3DDD70` cached MoveLine job counts (0x14221B129..0x14221B137).
// Kept standalone so small offline mock `fakeUnit` buffers that do not extend to +0x3DE000 never fault the unlink.
void InvalidateMoveLineJobCacheSEH(std::uintptr_t sUnit, std::uint32_t uLine) noexcept {
    if (!IsUserPtr(sUnit) || uLine >= kFfMtMoveLineMax) return;
    __try {
        *reinterpret_cast<volatile std::int32_t*>(
            sUnit + addr::kOffUnitCachedMoveCnt + static_cast<std::uintptr_t>(uLine) * 4U) = -1;
        *reinterpret_cast<volatile std::int32_t*>(
            sUnit + addr::kOffUnitCachedMoveAfterCnt + static_cast<std::uintptr_t>(uLine) * 4U) = -1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// Exact vanilla Queue 3 state 0x20 -> 1 unlink under `sUnit+0x08` CS (matches 0x14221B05B..0x14221B169).
void UnlinkKilledUnitSEH(bool mainMtActive,
                         std::uintptr_t sUnit,
                         std::uintptr_t unit,
                         TasEngine::MtArrayRemovePtrFn removeLateFn) {
    if (!IsUserPtr(sUnit) || !IsUserPtr(unit)) return;
    bool locked = false;
    __try {
        *reinterpret_cast<volatile std::uint32_t*>(unit + addr::kOffUnitState) = addr::kUnitStateDead;
        const bool needLock =
            (*reinterpret_cast<const volatile std::uint8_t*>(sUnit + addr::kOffUnitUseLock) != 0U) ||
            mainMtActive;
        if (needLock) {
            ::EnterCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(sUnit + addr::kOffUnitCs));
            locked = true;
        }
        const std::uint32_t uLine = *reinterpret_cast<const volatile std::uint32_t*>(unit + addr::kOffUnitLineIdx);
        if (uLine != addr::kUnitLineIdxUnlinked && uLine < kFfMtMoveLineMax) {
            const std::uintptr_t uPrev = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffUnitPrev);
            const std::uintptr_t uNext = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffUnitNext);
            const std::uintptr_t uLineBase = sUnit + static_cast<std::uintptr_t>(uLine) * addr::kUnitMoveLineStride;
            if (uPrev != 0U) {
                *reinterpret_cast<volatile std::uintptr_t*>(uPrev + addr::kOffUnitNext) = uNext;
            } else {
                *reinterpret_cast<volatile std::uintptr_t*>(uLineBase + addr::kOffUnitMoveLineHead) = uNext;
            }
            if (uNext != 0U) {
                *reinterpret_cast<volatile std::uintptr_t*>(uNext + addr::kOffUnitPrev) = uPrev;
            } else {
                *reinterpret_cast<volatile std::uintptr_t*>(uLineBase + addr::kOffUnitMoveLineTail) = uPrev;
            }
            const std::uint8_t flags18 = *reinterpret_cast<const volatile std::uint8_t*>(unit + addr::kOffUnitFlags18);
            if ((flags18 & 2U) != 0U && removeLateFn != nullptr) {
                removeLateFn(uLineBase + addr::kOffUnitMoveLineLateArr, unit);
            }
            auto* pCnt = reinterpret_cast<volatile std::uint16_t*>(uLineBase + addr::kOffUnitMoveLineUnitCount);
            *pCnt = static_cast<std::uint16_t>(*pCnt - 1U);
            InvalidateMoveLineJobCacheSEH(sUnit, uLine);
            *reinterpret_cast<volatile std::uintptr_t*>(unit + addr::kOffUnitNext) = 0U;
            *reinterpret_cast<volatile std::uintptr_t*>(unit + addr::kOffUnitPrev) = 0U;
            *reinterpret_cast<volatile std::uint32_t*>(unit + addr::kOffUnitLineIdx) = addr::kUnitLineIdxUnlinked;
        }
    } __finally {
        if (locked) {
            ::LeaveCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(sUnit + addr::kOffUnitCs));
        }
    }
}

using UnitDeletingDtorFn = void(__fastcall*)(std::uintptr_t unit, std::uint32_t flags);

bool ReadUnitDeletingDtorSEH(std::uintptr_t unit, UnitDeletingDtorFn& outDtor) noexcept {
    outDtor = nullptr;
    if (!IsUserPtr(unit)) return false;
    __try {
        const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(unit);
        if (!IsUserPtr(vft)) return false;
        const std::uintptr_t dtorAddr = *reinterpret_cast<const volatile std::uintptr_t*>(vft);
        if (!IsUserPtr(dtorAddr)) return false;
        outDtor = reinterpret_cast<UnitDeletingDtorFn>(dtorAddr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outDtor = nullptr;
        return false;
    }
}

// Exact bit-for-bit main-thread replica of `sUnit::moveLine` Queue 1/2/3 drain (`0x14221ADE1..0x14221B1AC`).
// Executed strictly on main thread at `sMain+0xCC == 1` BEFORE the split-pass walk so Lines 19/34/15/10
// can dispatch pure MT batches on 100% of frames even during continuous combat VFX spawn/kill churn.
void DrainMoveLineQueuesOnMainThread(std::uintptr_t exeBase,
                                     std::uintptr_t exeEnd,
                                     std::uintptr_t mhMain,
                                     std::uintptr_t sUnit,
                                     std::uint32_t lineIdx,
                                     TasEngine::ExecuteJobFn execJobFn,
                                     TasEngine::UnitGenericSetupFn setupFn,
                                     TasEngine::UnitOnKillFn onKillFn,
                                     TasEngine::MtArrayRemovePtrFn removeLateFn,
                                     TasEngine::MtArrayGrowPtrFn growArrayFn,
                                     std::vector<std::uintptr_t>& deferred) {
    std::uint64_t activeMask = 0ULL;
    if (!ReadUnitActiveMaskSEH(sUnit, activeMask)) return;
    const std::uint64_t inactiveMask = ~activeMask;
    const std::uintptr_t lineBase = sUnit + static_cast<std::uintptr_t>(lineIdx) * addr::kUnitMoveLineStride;

    // ---- Queue 1 (`+0xF0` mAddQueue): state 2 -> 8, batch via sMain+0xF0 & ST executeJob(mhMain,0,0,0,0) ----
    {
        const std::uintptr_t arr = lineBase + addr::kOffUnitMoveLineParSetupArr;
        std::uint32_t cnt = 0U;
        std::uintptr_t data = 0U;
        if (ReadMtArrayCountAndDataSEH(arr, cnt, data) && cnt > 0U) {
            deferred.clear();
            bool pushedAny = false;
            const std::uintptr_t setupFnAddr = reinterpret_cast<std::uintptr_t>(setupFn);
            for (std::uint32_t i = 0U; i < 65536U; ++i) {
                if (!ReadMtArrayCountAndDataSEH(arr, cnt, data) || i >= cnt) break;
                std::uintptr_t u = 0U;
                if (!ReadMtArrayElemSEH(data, i, u)) continue;
                std::uint32_t uState = 0U;
                std::uint64_t uMask  = 0ULL;
                if (!ReadUnitStateAndMaskSEH(u, uState, uMask)) continue;
                if ((uMask & inactiveMask) != 0ULL) {
                    deferred.push_back(u);
                } else if (uState == addr::kUnitStateSetup) {
                    (void)WriteUnitStateSEH(u, addr::kUnitStateActive);
                    bool full = false;
                    if (!PushMainQueuedJobSEH(mhMain, u, setupFnAddr, full) && full) {
                        execJobFn(mhMain, 0U, nullptr, 0U, 0U);
                        (void)PushMainQueuedJobSEH(mhMain, u, setupFnAddr, full);
                    }
                    pushedAny = true;
                }
            }
            if (pushedAny) {
                execJobFn(mhMain, 0U, nullptr, 0U, 0U);
            }
            ClearMtArrayCountSEH(arr);
            for (std::uintptr_t du : deferred) {
                AppendMtArrayDeferredSEH(arr, du, growArrayFn);
            }
        }
    }

    // ---- Queue 2 (`+0xD0` mSetupSerialQueue): state 2 -> 8, direct main-thread setupFn(u) ----
    {
        const std::uintptr_t arr = lineBase + addr::kOffUnitMoveLineSerSetupArr;
        std::uint32_t cnt = 0U;
        std::uintptr_t data = 0U;
        if (ReadMtArrayCountAndDataSEH(arr, cnt, data) && cnt > 0U) {
            deferred.clear();
            for (std::uint32_t i = 0U; i < 65536U; ++i) {
                if (!ReadMtArrayCountAndDataSEH(arr, cnt, data) || i >= cnt) break;
                std::uintptr_t u = 0U;
                if (!ReadMtArrayElemSEH(data, i, u)) continue;
                std::uint32_t uState = 0U;
                std::uint64_t uMask  = 0ULL;
                if (!ReadUnitStateAndMaskSEH(u, uState, uMask)) continue;
                if ((uMask & inactiveMask) != 0ULL) {
                    deferred.push_back(u);
                } else if (uState == addr::kUnitStateSetup) {
                    (void)WriteUnitStateSEH(u, addr::kUnitStateActive);
                    setupFn(u);
                }
            }
            ClearMtArrayCountSEH(arr);
            for (std::uintptr_t du : deferred) {
                AppendMtArrayDeferredSEH(arr, du, growArrayFn);
            }
        }
    }

    // ---- Queue 3 (`+0x110` mKillQueue): 2-frame kill (0x10->0x20+onKill+defer; 0x20->1+unlink+dtor(u,1)) ----
    {
        const std::uintptr_t arr = lineBase + addr::kOffUnitMoveLineKillArr;
        std::uint32_t cnt = 0U;
        std::uintptr_t data = 0U;
        if (ReadMtArrayCountAndDataSEH(arr, cnt, data) && cnt > 0U) {
            deferred.clear();
            const bool mainMtActive = ReadMainMtActiveFlagSEH(exeBase, exeEnd);
            for (std::uint32_t i = 0U; i < 65536U; ++i) {
                if (!ReadMtArrayCountAndDataSEH(arr, cnt, data) || i >= cnt) break;
                std::uintptr_t u = 0U;
                if (!ReadMtArrayElemSEH(data, i, u)) continue;
                std::uint32_t uState = 0U;
                std::uint64_t uMask  = 0ULL;
                if (!ReadUnitStateAndMaskSEH(u, uState, uMask)) continue;
                if ((uMask & inactiveMask) != 0ULL) {
                    deferred.push_back(u);
                } else if (uState == addr::kUnitStateKill1) {
                    (void)WriteUnitStateSEH(u, addr::kUnitStateKill2);
                    onKillFn(sUnit, u);
                    deferred.push_back(u);
                } else if (uState == addr::kUnitStateKill2) {
                    UnlinkKilledUnitSEH(mainMtActive, sUnit, u, removeLateFn);
                    UnitDeletingDtorFn dtorFn = nullptr;
                    if (ReadUnitDeletingDtorSEH(u, dtorFn) && dtorFn != nullptr) {
                        dtorFn(u, 1U);
                    }
                }
            }
            ClearMtArrayCountSEH(arr);
            for (std::uintptr_t du : deferred) {
                AppendMtArrayDeferredSEH(arr, du, growArrayFn);
            }
        }
    }
}

bool ReadUnitVftSEH(std::uintptr_t unit, std::uintptr_t& outVft) noexcept {
    outVft = 0U;
    if (!IsUserPtr(unit)) return false;
    __try {
        outVft = *reinterpret_cast<const volatile std::uintptr_t*>(unit);
        return IsUserPtr(outVft);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outVft = 0U;
        return false;
    }
}

bool ReadUnitPerfCountersSEH(std::uintptr_t unit,
                             std::uint32_t& outUs,
                             std::uint32_t& outCnt) noexcept {
    outUs  = 0U;
    outCnt = 0U;
    if (!IsUserPtr(unit)) return false;
    __try {
        outUs  = *reinterpret_cast<const volatile std::uint32_t*>(unit + addr::kOffUnitPerfUsAccum);
        outCnt = *reinterpret_cast<const volatile std::uint32_t*>(unit + addr::kOffUnitPerfCallCount);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outUs  = 0U;
        outCnt = 0U;
        return false;
    }
}

// Pure SEH reader for opt-in Line 19 & Line 34 VFX split-pass purity (`uMhEffect` & `uBindMhEffect`).
bool ReadVfxUnitPuritySEH(std::uintptr_t exeBase,
                          std::uintptr_t unit,
                          VfxUnitPurityInput& outIn) noexcept {
    outIn = VfxUnitPurityInput{};
    if (!IsUserPtr(unit) || exeBase == 0U) return false;
    __try {
        const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(unit);
        if (!IsUserPtr(vft)) return false;
        if (vft == exeBase + addr::kRvaMhEffectVft) {
            outIn.kind = VfxUnitKind::MhEffect;
        } else if (vft == exeBase + addr::kRvaBindMhEffectVft) {
            outIn.kind = VfxUnitKind::BindMhEffect;
        } else {
            outIn.kind = VfxUnitKind::Other;
            return true;
        }
        outIn.compListHead   = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffUnitCompListHead);
        outIn.decalActive    = *reinterpret_cast<const volatile std::uint8_t*>(unit + addr::kOffMhEffectDecalActive);
        outIn.decalInited    = *reinterpret_cast<const volatile std::uint8_t*>(unit + addr::kOffMhEffectDecalInited);
        outIn.wwiseContainer = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffMhEffectWwiseContainer);
        outIn.seTriggerCount = *reinterpret_cast<const volatile std::uint32_t*>(unit + addr::kOffMhEffectSeTriggerCount);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outIn = VfxUnitPurityInput{};
        return false;
    }
}

// ---- Wwise Queue1 backpressure, telemetry & monotonic mWallMs SEH helpers (#285/#286) ----
constexpr std::uint32_t kWwiseQ1WakeThreshold         = 256U;
constexpr std::uint32_t kWwiseQ1BackpressureThreshold = 512U;
constexpr std::uint64_t kWwiseQ1BackpressureMaxWaitMs = 200ULL;

inline void UpdateAtomicMaxU32(std::atomic<std::uint32_t>& dst, std::uint32_t val) noexcept {
    std::uint32_t cur = dst.load(std::memory_order_relaxed);
    while (val > cur && !dst.compare_exchange_weak(cur, val, std::memory_order_acq_rel, std::memory_order_relaxed)) {
    }
}

bool VerifyWwiseWakeHelperSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    if (exeBase == 0U || exeEnd <= exeBase) return false;
    if (exeBase + addr::kRvaWwiseUpdateThreadWake + sizeof(addr::kWwiseUpdateThreadWakeProto) > exeEnd) {
        return false;
    }
    __try {
        return std::memcmp(reinterpret_cast<const void*>(exeBase + addr::kRvaWwiseUpdateThreadWake),
                           addr::kWwiseUpdateThreadWakeProto,
                           sizeof(addr::kWwiseUpdateThreadWakeProto)) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadWwiseQueue1UsageSEH(std::uintptr_t queue, std::uint32_t& outUsed) noexcept {
    outUsed = 0U;
    if (!IsUserPtr(queue)) return false;
    __try {
        const std::uint32_t w   = *reinterpret_cast<const volatile std::uint32_t*>(queue + addr::kOffWwiseQueue1WriteIdx);
        const std::uint32_t r   = *reinterpret_cast<const volatile std::uint32_t*>(queue + addr::kOffWwiseQueue1ReadIdx);
        const std::uint32_t cap = *reinterpret_cast<const volatile std::uint32_t*>(queue + addr::kOffWwiseQueue1Cap);
        return ComputeWwiseQueueUsed(w, r, cap, outUsed);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outUsed = 0U;
        return false;
    }
}

bool ReadWwiseReqOpcodeSEH(std::uintptr_t req, std::uint32_t& outOpcode) noexcept {
    outOpcode = 0U;
    if (!IsUserPtr(req)) return false;
    __try {
        outOpcode = *reinterpret_cast<const volatile std::uint32_t*>(req + addr::kOffWwiseReqOpcode);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outOpcode = 0U;
        return false;
    }
}

bool InvokeWwiseWakeSEH(std::uintptr_t exeBase,
                        std::uintptr_t exeEnd,
                        TasEngine::WwiseWakeFn wakeFn) noexcept {
    if (!wakeFn || exeBase == 0U || exeBase + addr::kRvaSWwiseDriverPtr + sizeof(std::uintptr_t) > exeEnd) {
        return false;
    }
    __try {
        const std::uintptr_t drv = *reinterpret_cast<const volatile std::uintptr_t*>(
            exeBase + addr::kRvaSWwiseDriverPtr);
        if (!IsUserPtr(drv)) return false;
        wakeFn(drv + addr::kOffWwiseDriverUpdateThread);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadWwiseManagerStatsSEH(std::uintptr_t exeBase,
                              std::uintptr_t exeEnd,
                              std::uint32_t& outGameObj,
                              std::uint32_t& outCulling,
                              std::uint32_t& outPendingStop) noexcept {
    outGameObj     = 0U;
    outCulling     = 0U;
    outPendingStop = 0U;
    if (exeBase == 0U || exeBase + addr::kRvaSWwiseManagerPtr + sizeof(std::uintptr_t) > exeEnd) {
        return false;
    }
    __try {
        const std::uintptr_t mgr = *reinterpret_cast<const volatile std::uintptr_t*>(
            exeBase + addr::kRvaSWwiseManagerPtr);
        if (!IsUserPtr(mgr)) return false;
        outGameObj     = *reinterpret_cast<const volatile std::uint32_t*>(mgr + addr::kOffWwiseMgrGameObjCount);
        outCulling     = *reinterpret_cast<const volatile std::uint32_t*>(mgr + addr::kOffWwiseMgrCullingCount);
        outPendingStop = *reinterpret_cast<const volatile std::uint32_t*>(mgr + addr::kOffWwiseMgrPendingStopCnt);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outGameObj     = 0U;
        outCulling     = 0U;
        outPendingStop = 0U;
        return false;
    }
}

bool PreserveMonotonicWallClockSEH(std::uintptr_t mhMain) noexcept {
    if (!IsUserPtr(mhMain)) return false;
    LARGE_INTEGER nowLi{};
    if (!::QueryPerformanceCounter(&nowLi)) return false;
    __try {
        const std::int64_t  qpcFreq    = *reinterpret_cast<const volatile std::int64_t*>(mhMain + addr::kOffMainQpcFreq);
        const std::int64_t  startTick  = *reinterpret_cast<const volatile std::int64_t*>(mhMain + addr::kOffMainStartQpcTick);
        const std::uint64_t curWallMs  = *reinterpret_cast<const volatile std::uint64_t*>(mhMain + addr::kOffMainWallMs);
        std::int64_t newStartTick = startTick;
        if (!ComputeMonotonicStartQpcTick(nowLi.QuadPart, startTick, qpcFreq, curWallMs, newStartTick)) {
            return false;
        }
        *reinterpret_cast<volatile std::int64_t*>(mhMain + addr::kOffMainStartQpcTick) = newStartTick;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool TryForceUnitUseLockSEH(std::uintptr_t sUnit, std::uint8_t& outSavedLock) noexcept {
    outSavedLock = 0U;
    if (!IsUserPtr(sUnit)) return false;
    __try {
        outSavedLock = *reinterpret_cast<const volatile std::uint8_t*>(sUnit + addr::kOffUnitUseLock);
        *reinterpret_cast<volatile std::uint8_t*>(sUnit + addr::kOffUnitUseLock) = 1U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outSavedLock = 0U;
        return false;
    }
}

void RestoreUnitUseLockSEH(std::uintptr_t sUnit, std::uint8_t savedLock) noexcept {
    if (!IsUserPtr(sUnit)) return;
    __try {
        *reinterpret_cast<volatile std::uint8_t*>(sUnit + addr::kOffUnitUseLock) = savedLock;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void InvokeMoveLineExecuteJobScopeSEH(TasEngine::ExecuteJobFn execFn,
                                      std::uintptr_t mhMain,
                                      UnitJobItem* jobs,
                                      std::uint32_t jobCount,
                                      std::uint32_t targetThreads,
                                      FfMtScopeState* scopeState,
                                      FfMtScope scope,
                                      bool& outRaised) {
    outRaised = false;
    if (!execFn || !jobs || jobCount == 0U) return;
    std::uint32_t savedCC = 1U;
    const bool raised = TryRaiseMainThreadNumForScopeSEH(mhMain, targetThreads, savedCC);
    if (!raised) return;
    outRaised = true;
    if (scopeState) scopeState->Enter(scope);
    __try {
        execFn(mhMain, 0U, jobs, jobCount, 0U);
    } __finally {
        RestoreMainThreadNumAfterScopeSEH(mhMain, savedCC);
        if (scopeState) scopeState->Leave(scope);
    }
}

// Opt-in Line 19 / Line 34 VFX executeJob wrapper: additionally forces `sMhUnit+0x30 = 1`
// inside SEH `__finally` so concurrent `cUnit::kill -> sMhUnit::kill @ 0x142219370` ALWAYS
// acquires `sMhUnit+0x08` CriticalSection before mutating `mKillQueue`.
void InvokeVfxMoveLineExecuteJobScopeSEH(TasEngine::ExecuteJobFn execFn,
                                         std::uintptr_t mhMain,
                                         std::uintptr_t sUnit,
                                         UnitJobItem* jobs,
                                         std::uint32_t jobCount,
                                         std::uint32_t targetThreads,
                                         FfMtScopeState* scopeState,
                                         FfMtScope scope,
                                         bool& outRaised) {
    outRaised = false;
    if (!execFn || !jobs || jobCount == 0U) return;
    std::uint32_t savedCC = 1U;
    if (!TryRaiseMainThreadNumForScopeSEH(mhMain, targetThreads, savedCC)) return;
    std::uint8_t savedUseLock = 0U;
    if (!TryForceUnitUseLockSEH(sUnit, savedUseLock)) {
        RestoreMainThreadNumAfterScopeSEH(mhMain, savedCC);
        return;
    }
    outRaised = true;
    if (scopeState) scopeState->Enter(scope);
    __try {
        execFn(mhMain, 0U, jobs, jobCount, 0U);
    } __finally {
        RestoreUnitUseLockSEH(sUnit, savedUseLock);
        RestoreMainThreadNumAfterScopeSEH(mhMain, savedCC);
        if (scopeState) scopeState->Leave(scope);
    }
}

void CaptureTripMainInfoSEH(std::uintptr_t mhMain,
                            std::uint32_t curTid,
                            std::uint32_t& outCC,
                            std::uint32_t& outD0,
                            std::uint32_t& outWorkerIdx) noexcept {
    outCC        = 0U;
    outD0        = 0U;
    outWorkerIdx = 0U;
    if (!IsUserPtr(mhMain)) return;
    __try {
        outCC = *reinterpret_cast<const volatile std::uint32_t*>(mhMain + addr::kOffMainThreadNum);
        outD0 = *reinterpret_cast<const volatile std::uint32_t*>(mhMain + addr::kOffMainRequestThreadNum);
        for (std::uint32_t i = 1U; i <= addr::kMainWorkerSlotMax; ++i) {
            const std::uintptr_t slotBase =
                mhMain + static_cast<std::uintptr_t>(i) * addr::kMainWorkerSlotStride;
            const std::uintptr_t hThread = *reinterpret_cast<const volatile std::uintptr_t*>(
                slotBase + addr::kOffMainWorkerSlotBase);
            const std::uint32_t threadId = *reinterpret_cast<const volatile std::uint32_t*>(
                slotBase + addr::kOffMainWorkerThreadIdOff);
            const std::uint32_t workerIdx = *reinterpret_cast<const volatile std::uint32_t*>(
                slotBase + addr::kOffMainWorkerIndexOff);
            const std::uint32_t activeFlag = *reinterpret_cast<const volatile std::uint32_t*>(
                slotBase + addr::kOffMainWorkerActiveOff);
            const std::uint8_t shutdownFlg = *reinterpret_cast<const volatile std::uint8_t*>(
                slotBase + addr::kOffMainWorkerShutdownOff);
            if (hThread == 0U || hThread == static_cast<std::uintptr_t>(-1) ||
                workerIdx != i || activeFlag != 1U || shutdownFlg != 0U) {
                continue;
            }
            if (threadId == curTid) {
                outWorkerIdx = i;
                break;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

std::uint32_t CaptureTripStackBackTraceSEH(std::uintptr_t* outFrames,
                                           std::uint32_t maxFrames) noexcept {
    if (!outFrames || maxFrames == 0U) return 0U;
    const std::uint32_t cap = (maxFrames > kFfMtMaxTripFrames)
        ? static_cast<std::uint32_t>(kFfMtMaxTripFrames)
        : maxFrames;
    void* raw[kFfMtMaxTripFrames]{};
    std::uint32_t count = 0U;
    __try {
        const USHORT n = ::RtlCaptureStackBackTrace(0U, static_cast<DWORD>(cap), raw, nullptr);
        count = (n > cap) ? cap : static_cast<std::uint32_t>(n);
        for (std::uint32_t i = 0U; i < count; ++i) {
            outFrames[i] = reinterpret_cast<std::uintptr_t>(raw[i]);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        count = 0U;
    }
    return count;
}

bool ReadMainTimingFieldsSEH(std::uintptr_t mhMain,
                             std::uint64_t& outWallMs,
                             std::uint32_t& outWallFrame,
                             std::uint8_t&  outFixedFr,
                             float&         outFpsLimit,
                             std::uint32_t& outReqThreads,
                             std::uint8_t&  outPauseNext,
                             std::uint8_t&  outPausedIdle) noexcept {
    if (!IsUserPtr(mhMain)) return false;
    __try {
        outWallMs     = *reinterpret_cast<const std::uint64_t*>(mhMain + addr::kOffMainWallMs);
        outWallFrame  = *reinterpret_cast<const std::uint32_t*>(mhMain + addr::kOffMainWallFrame);
        outFixedFr    = *reinterpret_cast<const std::uint8_t*>(mhMain + addr::kOffMainFixedFrameRate);
        outFpsLimit   = *reinterpret_cast<const float*>(mhMain + addr::kOffMainFpsLimit);
        outReqThreads = *reinterpret_cast<const std::uint32_t*>(mhMain + addr::kOffMainRequestThreadNum);
        outPauseNext  = *reinterpret_cast<const std::uint8_t*>(mhMain + addr::kOffMainPauseNextFrame);
        outPausedIdle = *reinterpret_cast<const std::uint8_t*>(mhMain + addr::kOffMainPausedIdleFrame);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadMainThreadFieldsSEH(std::uintptr_t mhMain,
                             std::uint8_t&  outCreated,
                             std::uint32_t& outThreadNum,
                             std::uint32_t& outReqThreadNum) noexcept {
    outCreated      = 0U;
    outThreadNum    = 0U;
    outReqThreadNum = 0U;
    if (!IsUserPtr(mhMain)) return false;
    __try {
        outCreated      = *reinterpret_cast<const std::uint8_t*>(mhMain + addr::kOffMainThreadsCreated);
        outThreadNum    = *reinterpret_cast<const std::uint32_t*>(mhMain + addr::kOffMainThreadNum);
        outReqThreadNum = *reinterpret_cast<const std::uint32_t*>(mhMain + addr::kOffMainRequestThreadNum);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool WriteMainThreadNumsSEH(std::uintptr_t mhMain,
                            bool           writeActiveThreadNum,
                            std::uint32_t  activeThreadNum,
                            std::uint32_t  reqThreadNum) noexcept {
    if (!IsUserPtr(mhMain)) return false;
    __try {
        *reinterpret_cast<volatile std::uint32_t*>(mhMain + addr::kOffMainRequestThreadNum) = reqThreadNum;
        if (writeActiveThreadNum &&
            *reinterpret_cast<const std::uint8_t*>(mhMain + addr::kOffMainThreadsCreated) != 0U) {
            *reinterpret_cast<volatile std::uint32_t*>(mhMain + addr::kOffMainThreadNum) = activeThreadNum;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool StopPadVibrationSEH(std::uintptr_t sMhPad, bool resetPrevWallMs) noexcept {
    if (!IsUserPtr(sMhPad)) return false;
    __try {
        *reinterpret_cast<volatile std::uint8_t*>(sMhPad + addr::kOffSMhPadStopVibReq0) = 1U;
        *reinterpret_cast<volatile std::uint8_t*>(sMhPad + addr::kOffSMhPadStopVibReq1) = 1U;
        *reinterpret_cast<volatile std::uint8_t*>(sMhPad + addr::kOffSMhPadStopVibReq2) = 1U;
        *reinterpret_cast<volatile std::uint8_t*>(sMhPad + addr::kOffSMhPadStopVibReq3) = 1U;
        if (resetPrevWallMs) {
            *reinterpret_cast<volatile std::uint64_t*>(sMhPad + addr::kOffSMhPadPrevWallMs) = 0ULL;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void StopPadVibrationViaExeSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, bool resetPrevWallMs) noexcept {
    if (!exeBase || (exeBase + addr::kRvaSMhPadPtr + 8U) > exeEnd) return;
    __try {
        const std::uintptr_t pad = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhPadPtr);
        if (IsUserPtr(pad)) {
            (void)StopPadVibrationSEH(pad, resetPrevWallMs);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ClampPadPrevWallMsSEH(std::uintptr_t sMhPad, std::uintptr_t mhMain) noexcept {
    if (!IsUserPtr(sMhPad) || !IsUserPtr(mhMain)) return;
    __try {
        const std::uint64_t wallMs = *reinterpret_cast<const std::uint64_t*>(mhMain + addr::kOffMainWallMs);
        const std::uint64_t prevMs = *reinterpret_cast<const std::uint64_t*>(sMhPad + addr::kOffSMhPadPrevWallMs);
        if (prevMs > wallMs) {
            *reinterpret_cast<volatile std::uint64_t*>(sMhPad + addr::kOffSMhPadPrevWallMs) = 0ULL;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool WriteMainPauseRegsSEH(std::uintptr_t mhMain,
                           std::uint8_t   skip,
                           std::uint8_t   pause,
                           std::uint8_t   pauseNext,
                           std::int32_t   stepCount) noexcept {
    if (!IsUserPtr(mhMain)) return false;
    __try {
        *reinterpret_cast<volatile std::int32_t*>(mhMain + addr::kOffMainStepCount)      = stepCount;
        *reinterpret_cast<volatile std::uint8_t*>(mhMain + addr::kOffMainPauseNextFrame) = pauseNext;
        *reinterpret_cast<volatile std::uint8_t*>(mhMain + addr::kOffMainSkip)           = skip;
        *reinterpret_cast<volatile std::uint8_t*>(mhMain + addr::kOffMainPause)          = pause;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool WriteMainTurboRegsSEH(std::uintptr_t exeBase,
                           std::uintptr_t mhMain,
                           std::uint8_t   fixedFr,
                           float          fpsLimit,
                           std::uint32_t  swapInterval) noexcept {
    if (!IsUserPtr(mhMain)) return false;
    __try {
        *reinterpret_cast<volatile std::uint8_t*>(mhMain + addr::kOffMainFixedFrameRate) = fixedFr;
        *reinterpret_cast<volatile float*>(mhMain + addr::kOffMainFpsLimit)              = fpsLimit;
        if (exeBase) {
            const std::uintptr_t render = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhRenderPtr);
            if (IsUserPtr(render)) {
                *reinterpret_cast<volatile std::uint32_t*>(render + addr::kOffRenderSwapInterval) = swapInterval;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool WriteRenderSwapIntervalSEH(std::uintptr_t exeBase, std::uint32_t swapInterval) noexcept {
    if (!exeBase) return false;
    __try {
        const std::uintptr_t render = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhRenderPtr);
        if (!IsUserPtr(render)) return false;
        *reinterpret_cast<volatile std::uint32_t*>(render + addr::kOffRenderSwapInterval) = swapInterval;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadSwapIntervalSEH(std::uintptr_t exeBase, std::uint32_t& outSwapInterval) noexcept {
    outSwapInterval = 1U;
    if (!exeBase) return false;
    __try {
        const std::uintptr_t render = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhRenderPtr);
        if (!IsUserPtr(render)) return false;
        outSwapInterval = *reinterpret_cast<const std::uint32_t*>(render + addr::kOffRenderSwapInterval);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool EnforceFixedFpsAndVirtualClockSEH(std::uintptr_t mhMain,
                                       float          targetFps,
                                       std::uint64_t  virtualMs,
                                       std::uint32_t  virtualWallFrame) noexcept {
    if (!IsUserPtr(mhMain)) return false;
    const float        safeFps = SanitizeTargetFps(targetFps);
    const std::uint8_t fixReg  = IsLegacyFixed60Fps(safeFps) ? 1U : 0U;
    const float        dt60    = ComputeFixedDt60(safeFps);
    const float        dtSec   = ComputeFixedDtSec(safeFps);
    __try {
        // Restore deterministic FPS/delta immediately post-orig (#236/#237) so FUN_14248D760 (0x14248D785)
        // and all sMain::move/render subsystems see 100% bit-identical sMhMain in 1x, RECORD, and TURBO!
        // Note: +0x58 (`mTargetFps`) stays 60.0f (engine base tick unit); +0x5C = safeFps,
        // +0x60 = 1U at 60 FPS (bit-exact legacy) or 0U at non-60 FPS (e.g. 90 FPS -> dt60 = 60/90).
        *reinterpret_cast<volatile float*>(mhMain + addr::kOffMainFpsLimit)              = safeFps;
        *reinterpret_cast<volatile std::uint8_t*>(mhMain + addr::kOffMainFixedFrameRate) = fixReg;
        *reinterpret_cast<volatile float*>(mhMain + addr::kOffMainAvgFps)                = safeFps;
        *reinterpret_cast<volatile float*>(mhMain + addr::kOffMainInstFps)               = safeFps;
        *reinterpret_cast<volatile float*>(mhMain + addr::kOffMainDeltaTime)             = dt60;
        *reinterpret_cast<volatile float*>(mhMain + addr::kOffMainDeltaSec)              = dtSec;
        *reinterpret_cast<volatile float*>(mhMain + addr::kOffMainGlobalSpeed)           = 1.0f;
        *reinterpret_cast<volatile float*>(mhMain + addr::kOffMainDeltaAccum)            = 0.0f;
        *reinterpret_cast<volatile std::uint64_t*>(mhMain + addr::kOffMainWallMs)        = virtualMs;
        *reinterpret_cast<volatile std::uint64_t*>(mhMain + addr::kOffMainGameMs)        = virtualMs;
        *reinterpret_cast<volatile std::uint32_t*>(mhMain + addr::kOffMainWallFrame)     = virtualWallFrame;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Per-thread combat-context scope for `Hook_ObjColConsumeContacts` -> `OnObjColTieBreakRngPre` (#241/#282)
thread_local int            g_consumeContactsDepth    = 0;
thread_local bool           g_consumeContactsIsCombat = true;
thread_local std::uintptr_t g_consumeContactsObjCol   = 0U;

// Per-thread GUI VFX draw scope for Hook #15 (`cGUIObjEffect::vft+0x78 @ 0x140B964A0`) -> `OnGlobalRngObserver`
thread_local std::uint32_t  g_guiObjEffectDrawDepth   = 0U;
// Per-thread opt-in Line 19/34 VFX MoveLine scope (`VfxUnitMoveTrampoline`) -> `OnGlobalRngObserver` & MIRA v3.7 TLS FastBypass
thread_local std::uint32_t  g_vfxUnitMoveDepth        = 0U;
std::atomic<TasEngine::UnitGenericMoveFn> g_vfxActiveGenMoveFn{ nullptr };
std::atomic<const MhwRngHostApi*>         g_vfxActiveHost{ nullptr };

void __fastcall VfxUnitMoveTrampoline(std::uintptr_t unit) {
    const TasEngine::UnitGenericMoveFn fn = g_vfxActiveGenMoveFn.load(std::memory_order_acquire);
    if (!fn) return;
    const MhwRngHostApi* host = g_vfxActiveHost.load(std::memory_order_acquire);
    ++g_vfxUnitMoveDepth;
    const bool fastBypassPushed = MhwRng_HostPushThreadFastBypass(host);
    __try {
        fn(unit);
    } __finally {
        if (fastBypassPushed) {
            (void)MhwRng_HostPopThreadFastBypass(host);
        }
        if (g_vfxUnitMoveDepth > 0U) --g_vfxUnitMoveDepth;
    }
}

bool IsUnitInEnemyList(std::uintptr_t unit, std::uintptr_t sEnemy) noexcept {
    if (!IsUserPtr(unit) || !IsUserPtr(sEnemy)) return false;
    for (std::size_t slot = 0U; slot < addr::kSEnemyListMax; ++slot) {
        const std::uintptr_t aiEm = *reinterpret_cast<const std::uintptr_t*>(
            sEnemy + addr::kOffSEnemyList + slot * 8U);
        if (!IsUserPtr(aiEm)) continue;
        const std::uintptr_t em = *reinterpret_cast<const std::uintptr_t*>(aiEm + addr::kOffAiEmParent);
        if (em == unit) return true;
    }
    return false;
}

bool IsCombatUnit(std::uintptr_t u,
                  std::uintptr_t mainPlayer,
                  std::uintptr_t mainWeapon,
                  std::uintptr_t subWeapon,
                  std::uintptr_t auxWeapon,
                  std::uintptr_t sEnemy) noexcept {
    if (!IsUserPtr(u)) return false;
    if (mainPlayer != 0U && u == mainPlayer) return true;
    if (mainWeapon != 0U && u == mainWeapon) return true;
    if (subWeapon  != 0U && u == subWeapon)  return true;
    if (auxWeapon  != 0U && u == auxWeapon)  return true;
    return IsUnitInEnemyList(u, sEnemy);
}

bool IsCombatCollisionSEH(std::uintptr_t exeBase,
                          std::uintptr_t exeEnd,
                          std::uintptr_t cpObjCol) noexcept {
    if (!IsUserPtr(cpObjCol) || !exeBase || exeEnd <= exeBase) return true; // Safe default: combat (condId=0)
    __try {
        const std::uintptr_t mainPlayer = FindMainPlayerSEH(exeBase, exeEnd);
        std::uintptr_t mainWeapon = 0U;
        std::uintptr_t subWeapon  = 0U;
        std::uintptr_t auxWeapon  = 0U;
        if (IsUserPtr(mainPlayer)) {
            const std::uintptr_t wp = *reinterpret_cast<const std::uintptr_t*>(mainPlayer + addr::kOffPlWeapon);
            if (IsUserPtr(wp)) {
                mainWeapon = wp;
                const std::uintptr_t wsub = *reinterpret_cast<const std::uintptr_t*>(wp + addr::kOffWpSubModel);
                if (IsUserPtr(wsub)) subWeapon = wsub;
            }
            const std::uintptr_t waux = *reinterpret_cast<const std::uintptr_t*>(mainPlayer + addr::kOffPlWeaponAux);
            if (IsUserPtr(waux)) auxWeapon = waux;
        }
        std::uintptr_t sEnemy = 0U;
        if ((exeBase + addr::kRvaSEnemyPtr + 8U) <= exeEnd) {
            const std::uintptr_t se = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSEnemyPtr);
            if (IsUserPtr(se)) sEnemy = se;
        }
        if (mainPlayer == 0U && sEnemy == 0U) return true; // Safe fallback when world singletons unavailable

        const std::uintptr_t ownerUnit = *reinterpret_cast<const std::uintptr_t*>(
            cpObjCol + addr::kOffObjColOwnerUnit);
        if (IsCombatUnit(ownerUnit, mainPlayer, mainWeapon, subWeapon, auxWeapon, sEnemy)) return true;

        // Also check active contact targets (+0x28) so hunter projectiles/Clutch Claw/slinger
        // units colliding with a monster (or any attack hitting the hunter) stay on condId=0!
        const std::int32_t rawCount = *reinterpret_cast<const std::int32_t*>(cpObjCol + addr::kOffObjColContactCount);
        if (rawCount > 0) {
            const std::uint32_t count = (rawCount > static_cast<std::int32_t>(addr::kObjColContactMax))
                                            ? addr::kObjColContactMax
                                            : static_cast<std::uint32_t>(rawCount);
            const auto* base = reinterpret_cast<const std::uint8_t*>(cpObjCol + addr::kOffObjColContactArray);
            for (std::uint32_t i = 0U; i < count; ++i) {
                const std::uintptr_t rec = reinterpret_cast<std::uintptr_t>(
                    base + static_cast<std::size_t>(i) * addr::kObjColContactStride);
                if (*reinterpret_cast<const std::uint32_t*>(rec + addr::kOffContactRecTier) == 0U) continue;
                const std::uintptr_t tgt = *reinterpret_cast<const std::uintptr_t*>(
                    rec + addr::kOffContactRecTargetUnit);
                if (IsCombatUnit(tgt, mainPlayer, mainWeapon, subWeapon, auxWeapon, sEnemy)) return true;
            }
        }
        return false; // Non-combat ambient endemic life / stage prop collision
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return true; // Safe default on fault: preserve condId=0
    }
}

bool ReadPausedIdleFlagSEH(std::uintptr_t mhMain, std::uint8_t& outIdle) noexcept {
    outIdle = 0U;
    if (!IsUserPtr(mhMain)) return false;
    __try {
        outIdle = *reinterpret_cast<const std::uint8_t*>(mhMain + addr::kOffMainPausedIdleFrame);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadPauseNextFrameSEH(std::uintptr_t mhMain, std::uint8_t& outPauseNext) noexcept {
    outPauseNext = 0U;
    if (!IsUserPtr(mhMain)) return false;
    __try {
        outPauseNext = *reinterpret_cast<const std::uint8_t*>(mhMain + addr::kOffMainPauseNextFrame);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool ShouldEnforceGamepadUiMode(const TasFrame& frame) noexcept {
    if (frame.activeDevice != 0U) return false;
    if ((frame.flags & kTasFrameFlagHasMouse) != 0U &&
        (TasMouseStatePlAny(frame.mouse) || TasMouseStateUiAny(frame.mouse))) {
        return false;
    }
    if ((frame.kbmHotbarOn | frame.kbmHotbarTrig) != 0U) return false;
    for (int i = 0; i < 4; ++i) {
        if (frame.kbm.plTrig[i] != 0U) return false;
    }
    if (frame.kbm.uiTrig != 0ULL) return false;
    return true;
}


bool ReadGuiInputModeSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint32_t& outMode) noexcept {
    outMode = 0U;
    if (!exeBase || (exeBase + addr::kRvaSMhGuiPtr + 8U) > exeEnd) return false;
    __try {
        const std::uintptr_t gui = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhGuiPtr);
        if (!IsUserPtr(gui)) return false;
        outMode = *reinterpret_cast<const std::uint32_t*>(gui + addr::kOffMhGuiInputMode);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outMode = 0U;
        return false;
    }
}

bool WriteGuiInputModeSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint32_t mode) noexcept {
    if (!exeBase || (exeBase + addr::kRvaSMhGuiPtr + 8U) > exeEnd) return false;
    __try {
        const std::uintptr_t gui = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhGuiPtr);
        if (!IsUserPtr(gui)) return false;
        *reinterpret_cast<volatile std::uint32_t*>(gui + addr::kOffMhGuiInputMode)  = mode;
        *reinterpret_cast<volatile std::uint32_t*>(gui + addr::kOffMhGuiButtonMode) = mode;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void EnforceGamepadUiModeSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    if (!exeBase) return;
    __try {
        if ((exeBase + addr::kRvaSMhGuiPtr + 8U) <= exeEnd) {
            const std::uintptr_t gui = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhGuiPtr);
            if (IsUserPtr(gui)) {
                *reinterpret_cast<volatile std::uint32_t*>(gui + addr::kOffMhGuiInputMode)  = 0U;
                *reinterpret_cast<volatile std::uint32_t*>(gui + addr::kOffMhGuiButtonMode) = 0U;
            }
        }
        if ((exeBase + addr::kRvaSMhKeyboardPtr + 8U) <= exeEnd) {
            const std::uintptr_t sKb = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhKeyboardPtr);
            if (IsUserPtr(sKb)) {
                *reinterpret_cast<volatile std::uint8_t*>(sKb + addr::kOffKbActiveDeviceFlag) = 0U;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void SuppressLiveMouseAndKbCamSEH(std::uintptr_t exeBase, bool suppressMouseButtons) noexcept {
    if (!exeBase) return;
    __try {
        const std::uintptr_t sMouse = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMousePtr);
        if (IsUserPtr(sMouse)) {
            *reinterpret_cast<volatile std::uint8_t*>(sMouse + addr::kOffSMouseDiscardDelta) = 1U;
        }
        const std::uintptr_t mhMouse = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhMousePtr);
        if (IsUserPtr(mhMouse)) {
            // Equalize prev=cur OS cursor pos so 0x140488C80 (`+0x160 != +0x1E0`) & 0x140489AC0
            // never flip sMhGUI+0x15D74 to Mouse (1) or sMhKeyboard+0x2C20 to 1 (#85/#91).
            const std::uint64_t uiPos = *reinterpret_cast<const std::uint64_t*>(mhMouse + addr::kOffSMhMouseUiPos);
            const std::uint64_t plPos = *reinterpret_cast<const std::uint64_t*>(mhMouse + addr::kOffSMhMousePlPos);
            *reinterpret_cast<volatile std::uint64_t*>(mhMouse + addr::kOffSMhMouseUiPrevPos) = uiPos;
            *reinterpret_cast<volatile std::uint64_t*>(mhMouse + addr::kOffSMhMousePlPrevPos) = plPos;

            *reinterpret_cast<volatile std::int32_t*>(mhMouse + addr::kOffSMhMouseDeltaX)  = 0;
            *reinterpret_cast<volatile std::int32_t*>(mhMouse + addr::kOffSMhMouseDeltaY)  = 0;
            *reinterpret_cast<volatile std::int32_t*>(mhMouse + addr::kOffSMhMouseDelta2X) = 0;
            *reinterpret_cast<volatile std::int32_t*>(mhMouse + addr::kOffSMhMouseDelta2Y) = 0;
            *reinterpret_cast<volatile std::int32_t*>(mhMouse + addr::kOffSMhMouseAccumX)  = 0;
            *reinterpret_cast<volatile std::int32_t*>(mhMouse + addr::kOffSMhMouseAccumY)  = 0;
            if (suppressMouseButtons) {
                *reinterpret_cast<volatile std::int32_t*>(mhMouse + addr::kOffSMhMouseWheel)      = 0;
                *reinterpret_cast<volatile std::uint32_t*>(mhMouse + addr::kOffSMhMouseBtnOn)     = 0U;
                *reinterpret_cast<volatile std::uint32_t*>(mhMouse + addr::kOffSMhMouseBtnTrig)   = 0U;
                *reinterpret_cast<volatile std::uint32_t*>(mhMouse + addr::kOffSMhMouseBtnRel)    = 0U;
                *reinterpret_cast<volatile std::uint32_t*>(mhMouse + addr::kOffSMhMouseBtnRep)    = 0U;
                *reinterpret_cast<volatile std::int32_t*>(mhMouse + addr::kOffSMhMouseUiWheel)    = 0;
                *reinterpret_cast<volatile std::uint32_t*>(mhMouse + addr::kOffSMhMouseUiBtnOn)   = 0U;
                *reinterpret_cast<volatile std::uint32_t*>(mhMouse + addr::kOffSMhMouseUiBtnTrig) = 0U;
                *reinterpret_cast<volatile std::uint32_t*>(mhMouse + addr::kOffSMhMouseUiBtnRel)  = 0U;
                *reinterpret_cast<volatile std::uint32_t*>(mhMouse + addr::kOffSMhMouseUiBtnRep)  = 0U;
            }
        }
        const std::uintptr_t sKb = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhKeyboardPtr);
        if (IsUserPtr(sKb)) {
            *reinterpret_cast<volatile float*>(sKb + addr::kOffKbCamYaw)   = 0.0f;
            *reinterpret_cast<volatile float*>(sKb + addr::kOffKbCamPitch) = 0.0f;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ClearUnfocusedPadLockoutSEH(std::uintptr_t sMhPad) noexcept {
    if (!IsUserPtr(sMhPad)) return;
    __try {
        auto* pA = reinterpret_cast<volatile std::uint32_t*>(sMhPad + addr::kOffSMhPadLockMaskA);
        auto* pB = reinterpret_cast<volatile std::uint32_t*>(sMhPad + addr::kOffSMhPadLockMaskB);
        if (*pA == 0xFFFFFFFFU) *pA = 0U;
        if (*pB == 0xFFFFFFFFU) *pB = 0U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool CapturePadChannelsSEH(std::uintptr_t sMhPad, TasPadChannel outCh[2]) noexcept {
    if (!IsUserPtr(sMhPad)) return false;
    __try {
        const std::uintptr_t bases[2] = { sMhPad + addr::kOffSMhPadGame, sMhPad + addr::kOffSMhPadUi };
        for (int i = 0; i < 2; ++i) {
            const std::uintptr_t p = bases[i];
            outCh[i].on   = *reinterpret_cast<const std::uint32_t*>(p + addr::kOffCPadOn);
            outCh[i].trg  = *reinterpret_cast<const std::uint32_t*>(p + addr::kOffCPadTrig);
            outCh[i].rel  = *reinterpret_cast<const std::uint32_t*>(p + addr::kOffCPadRel);
            outCh[i].rep  = *reinterpret_cast<const std::uint32_t*>(p + addr::kOffCPadRep);
            outCh[i].lx   = *reinterpret_cast<const float*>(p + addr::kOffCPadLx);
            outCh[i].ly   = *reinterpret_cast<const float*>(p + addr::kOffCPadLy);
            outCh[i].rx   = *reinterpret_cast<const float*>(p + addr::kOffCPadRx);
            outCh[i].ry   = *reinterpret_cast<const float*>(p + addr::kOffCPadRy);
            outCh[i].lMag = *reinterpret_cast<const float*>(p + addr::kOffCPadLMag);
            outCh[i].rMag = *reinterpret_cast<const float*>(p + addr::kOffCPadRMag);
            outCh[i].lt   = *reinterpret_cast<const float*>(p + addr::kOffCPadLt);
            outCh[i].rt   = *reinterpret_cast<const float*>(p + addr::kOffCPadRt);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool InjectPadChannelsSEH(std::uintptr_t exeBase,
                          std::uintptr_t exeEnd,
                          std::uintptr_t sMhPad,
                          const TasFrame& frame,
                          float holdSec[2][32],
                          float dtSec) noexcept {
    if (!IsUserPtr(sMhPad)) return false;
    __try {
        // Note: unfocused/overlay 0xFFFFFFFF lockout on +0xE58/+0xE68 is cleared post-orig in
        // OnSMhPadMove before the !inActiveSimTick_ early return (covering active, idle & WaitingControl ticks).
        const std::uintptr_t bases[2] = { sMhPad + addr::kOffSMhPadGame, sMhPad + addr::kOffSMhPadUi };
        for (int ch = 0; ch < 2; ++ch) {
            const std::uintptr_t p  = bases[ch];
            const TasPadChannel& src = frame.pad[ch];
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadOn)   = src.on;
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadTrig) = src.trg;
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadRel)  = src.rel;
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadRep)  = src.rep;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadLx)           = src.lx;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadLy)           = src.ly;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRx)           = src.rx;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRy)           = src.ry;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadLMag)         = src.lMag;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRMag)         = src.rMag;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadLt)           = src.lt;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRt)           = src.rt;

            auto* pHold = reinterpret_cast<volatile float*>(p + addr::kOffCPadHoldSec);
            for (std::uint32_t b = 0U; b < 32U; ++b) {
                if (((src.on >> b) & 1U) != 0U) {
                    holdSec[ch][b] += dtSec;
                } else {
                    holdSec[ch][b] = 0.0f;
                }
                pHold[b] = holdSec[ch][b];
            }
        }

        // Leak #3 (#144/#145): mirror gameplay pad[0] into merged cPad (+0xC28) so no stray reader sees live pad state
        {
            const std::uintptr_t pMerged = sMhPad + addr::kOffSMhPadMerged;
            const TasPadChannel& src     = frame.pad[0];
            *reinterpret_cast<volatile std::uint32_t*>(pMerged + addr::kOffCPadOn)   = src.on;
            *reinterpret_cast<volatile std::uint32_t*>(pMerged + addr::kOffCPadTrig) = src.trg;
            *reinterpret_cast<volatile std::uint32_t*>(pMerged + addr::kOffCPadRel)  = src.rel;
            *reinterpret_cast<volatile std::uint32_t*>(pMerged + addr::kOffCPadRep)  = src.rep;
            *reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadLx)           = src.lx;
            *reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadLy)           = src.ly;
            *reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadRx)           = src.rx;
            *reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadRy)           = src.ry;
            *reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadLMag)         = src.lMag;
            *reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadRMag)         = src.rMag;
            *reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadLt)           = src.lt;
            *reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadRt)           = src.rt;
            auto* pHold = reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadHoldSec);
            for (std::uint32_t b = 0U; b < 32U; ++b) {
                pHold[b] = holdSec[0][b];
            }
        }

        // Ordering guard (#60 §2.3): zero live mouse/kb camera deltas & equalize mouse prev=cur ONLY
        // (do NOT clobber Hook #6's injected PL/UI mouse buttons or wheel!).
        SuppressLiveMouseAndKbCamSEH(exeBase, false);

        // Keep sMhGUI+0x15D74/+0x15D78 and sMhKeyboard+0x2C20 locked to Gamepad (0) on gamepad frames
        // so uGUIHudItemRingShortcut uses R-stick+R3 instead of Mouse Middle Click (#85/#91).
        if (ShouldEnforceGamepadUiMode(frame)) {
            EnforceGamepadUiModeSEH(exeBase, exeEnd);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void ZeroAllPadChannelsSEH(std::uintptr_t sMhPad) noexcept {
    if (!IsUserPtr(sMhPad)) return;
    __try {
        const std::uintptr_t bases[3] = {
            sMhPad + addr::kOffSMhPadMerged,
            sMhPad + addr::kOffSMhPadGame,
            sMhPad + addr::kOffSMhPadUi
        };
        for (int i = 0; i < 3; ++i) {
            const std::uintptr_t p = bases[i];
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadOn)   = 0U;
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadTrig) = 0U;
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadRel)  = 0U;
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadRep)  = 0U;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadLx)           = 0.0f;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadLy)           = 0.0f;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRx)           = 0.0f;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRy)           = 0.0f;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadLMag)         = 0.0f;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRMag)         = 0.0f;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadLt)           = 0.0f;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRt)           = 0.0f;
            auto* pHold = reinterpret_cast<volatile float*>(p + addr::kOffCPadHoldSec);
            for (std::uint32_t b = 0U; b < 32U; ++b) {
                pHold[b] = 0.0f;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void SetKeyboardSuppressPreOrigSEH(std::uintptr_t sMhKb) noexcept {
    if (!IsUserPtr(sMhKb)) return;
    __try {
        auto* pMask = reinterpret_cast<volatile std::uint32_t*>(sMhKb + addr::kOffKbSuppressMask);
        *pMask = (*pMask) | 1U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool CaptureKeyboardFullSEH(std::uintptr_t sMhKb, TasFrame& ioFrame) noexcept {
    if (!IsUserPtr(sMhKb)) return false;
    __try {
        const auto* pOn  = reinterpret_cast<const std::uint32_t*>(sMhKb + addr::kOffKbActionOnBase);
        const auto* pTrg = reinterpret_cast<const std::uint32_t*>(sMhKb + addr::kOffKbActionTrigBase);
        const auto* pRel = reinterpret_cast<const std::uint32_t*>(sMhKb + addr::kOffKbActionRelBase);
        const auto* pRep = reinterpret_cast<const std::uint32_t*>(sMhKb + addr::kOffKbActionRepBase);

        for (int i = 0; i < 4; ++i) {
            ioFrame.kbm.plOn[i]   = pOn[i];
            ioFrame.kbm.plTrig[i] = pTrg[i];
            ioFrame.kbm.plRel[i]  = pRel[i];
            ioFrame.kbm.plRep[i]  = pRep[i];
        }
        ioFrame.kbm.uiOn   = *reinterpret_cast<const std::uint64_t*>(sMhKb + addr::kOffKbUiOn);
        ioFrame.kbm.uiTrig = *reinterpret_cast<const std::uint64_t*>(sMhKb + addr::kOffKbUiTrig);
        ioFrame.kbm.uiRel  = *reinterpret_cast<const std::uint64_t*>(sMhKb + addr::kOffKbUiRel);
        ioFrame.kbm.uiRep  = *reinterpret_cast<const std::uint64_t*>(sMhKb + addr::kOffKbUiRep);
        ioFrame.activeDevice = *reinterpret_cast<const std::uint8_t*>(sMhKb + addr::kOffKbActiveDeviceFlag);
        ioFrame.flags |= kTasFrameFlagHasKbmFull;

        // Keep legacy F1..F4 + 1..8 hotbar summary synchronized with dword[1] bits 14..25
        ioFrame.kbmHotbarOn   = static_cast<std::uint16_t>((ioFrame.kbm.plOn[1]   >> addr::kKbmHotbarBitShift) & addr::kKbmHotbarMask12);
        ioFrame.kbmHotbarTrig = static_cast<std::uint16_t>((ioFrame.kbm.plTrig[1] >> addr::kKbmHotbarBitShift) & addr::kKbmHotbarMask12);
        ioFrame.kbmHotbarRel  = static_cast<std::uint16_t>((ioFrame.kbm.plRel[1]  >> addr::kKbmHotbarBitShift) & addr::kKbmHotbarMask12);
        ioFrame.kbmHotbarRep  = static_cast<std::uint16_t>((ioFrame.kbm.plRep[1]  >> addr::kKbmHotbarBitShift) & addr::kKbmHotbarMask12);
        if ((ioFrame.kbmHotbarOn | ioFrame.kbmHotbarTrig | ioFrame.kbmHotbarRel | ioFrame.kbmHotbarRep) != 0U) {
            ioFrame.flags |= kTasFrameFlagHasKbm;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool InjectKeyboardFullSEH(std::uintptr_t exeBase,
                           std::uintptr_t exeEnd,
                           std::uintptr_t sMhKb,
                           const TasFrame& frame,
                           float kbmHoldSec[addr::kKbActionHoldCount],
                           float dtSec) noexcept {
    if (!IsUserPtr(sMhKb)) return false;
    __try {
        // Also ensure unfocused lockout on sMhPad doesn't reject sMhKeyboard getters or close shortcut bar
        if (exeBase) {
            const std::uintptr_t pad = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhPadPtr);
            if (IsUserPtr(pad)) {
                auto* pA = reinterpret_cast<volatile std::uint32_t*>(pad + addr::kOffSMhPadLockMaskA);
                auto* pB = reinterpret_cast<volatile std::uint32_t*>(pad + addr::kOffSMhPadLockMaskB);
                if (*pA == 0xFFFFFFFFU) *pA = 0U;
                if (*pB == 0xFFFFFFFFU) *pB = 0U;
            }
        }

        std::uint32_t plOn[4]{};
        std::uint32_t plTrg[4]{};
        std::uint32_t plRel[4]{};
        std::uint32_t plRep[4]{};
        std::uint64_t uiOn  = 0ULL;
        std::uint64_t uiTrg = 0ULL;
        std::uint64_t uiRel = 0ULL;
        std::uint64_t uiRep = 0ULL;

        const bool hasFull = (frame.flags & kTasFrameFlagHasKbmFull) != 0U;
        if (hasFull) {
            for (int i = 0; i < 4; ++i) {
                plOn[i]  = frame.kbm.plOn[i];
                plTrg[i] = frame.kbm.plTrig[i];
                plRel[i] = frame.kbm.plRel[i];
                plRep[i] = frame.kbm.plRep[i];
            }
            uiOn  = frame.kbm.uiOn;
            uiTrg = frame.kbm.uiTrig;
            uiRel = frame.kbm.uiRel;
            uiRep = frame.kbm.uiRep;
        }

        // Overlay F1..F4 + 1..8 hotbar bits for hand-authored `.mtas` & `$rng tas latch hotbar`
        if (!hasFull || (frame.flags & kTasFrameFlagHasKbm) != 0U) {
            const std::uint16_t on12  = static_cast<std::uint16_t>(frame.kbmHotbarOn   & addr::kKbmHotbarMask12);
            const std::uint16_t trg12 = static_cast<std::uint16_t>(frame.kbmHotbarTrig & addr::kKbmHotbarMask12);
            const std::uint16_t rel12 = static_cast<std::uint16_t>(frame.kbmHotbarRel  & addr::kKbmHotbarMask12);
            const std::uint16_t rep12 = static_cast<std::uint16_t>(frame.kbmHotbarRep  & addr::kKbmHotbarMask12);
            plOn[1]  = (plOn[1]  & ~addr::kKbmHotbarShiftedMask) | (static_cast<std::uint32_t>(on12)  << addr::kKbmHotbarBitShift);
            plTrg[1] = (plTrg[1] & ~addr::kKbmHotbarShiftedMask) | (static_cast<std::uint32_t>(trg12) << addr::kKbmHotbarBitShift);
            plRel[1] = (plRel[1] & ~addr::kKbmHotbarShiftedMask) | (static_cast<std::uint32_t>(rel12) << addr::kKbmHotbarBitShift);
            plRep[1] = (plRep[1] & ~addr::kKbmHotbarShiftedMask) | (static_cast<std::uint32_t>(rep12) << addr::kKbmHotbarBitShift);
        }

        auto* dstOn  = reinterpret_cast<volatile std::uint32_t*>(sMhKb + addr::kOffKbActionOnBase);
        auto* dstTrg = reinterpret_cast<volatile std::uint32_t*>(sMhKb + addr::kOffKbActionTrigBase);
        auto* dstRel = reinterpret_cast<volatile std::uint32_t*>(sMhKb + addr::kOffKbActionRelBase);
        auto* dstRep = reinterpret_cast<volatile std::uint32_t*>(sMhKb + addr::kOffKbActionRepBase);
        for (int i = 0; i < 4; ++i) {
            dstOn[i]  = plOn[i];
            dstTrg[i] = plTrg[i];
            dstRel[i] = plRel[i];
            dstRep[i] = plRep[i];
        }

        *reinterpret_cast<volatile std::uint64_t*>(sMhKb + addr::kOffKbUiOn)   = uiOn;
        *reinterpret_cast<volatile std::uint64_t*>(sMhKb + addr::kOffKbUiTrig) = uiTrg;
        *reinterpret_cast<volatile std::uint64_t*>(sMhKb + addr::kOffKbUiRel)  = uiRel;
        *reinterpret_cast<volatile std::uint64_t*>(sMhKb + addr::kOffKbUiRep)  = uiRep;

        if (hasFull) {
            *reinterpret_cast<volatile std::uint8_t*>(sMhKb + addr::kOffKbActiveDeviceFlag) = frame.activeDevice;
        }

        auto* pHold = reinterpret_cast<volatile float*>(sMhKb + addr::kOffKbActionHoldBase);
        for (std::uint32_t id = 0U; id < addr::kKbActionHoldCount; ++id) {
            const std::uint32_t word = plOn[id >> 5U];
            const std::uint32_t bit  = id & 31U;
            if (((word >> bit) & 1U) != 0U) {
                kbmHoldSec[id] += dtSec;
            } else {
                kbmHoldSec[id] = 0.0f;
            }
            pHold[id] = kbmHoldSec[id];
        }

        *reinterpret_cast<volatile float*>(sMhKb + addr::kOffKbCamYaw)   = 0.0f;
        *reinterpret_cast<volatile float*>(sMhKb + addr::kOffKbCamPitch) = 0.0f;
        // Deltas & prev=cur ONLY (do NOT clobber Hook #6 mouse buttons/wheel!)
        SuppressLiveMouseAndKbCamSEH(exeBase, false);
        if (ShouldEnforceGamepadUiMode(frame)) {
            EnforceGamepadUiModeSEH(exeBase, exeEnd);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool CaptureMouseStateSEH(std::uintptr_t sMhMouse, TasFrame& ioFrame) noexcept {
    if (!IsUserPtr(sMhMouse)) return false;
    __try {
        ioFrame.mouse.plWheel = *reinterpret_cast<const std::int32_t*>(sMhMouse + addr::kOffSMhMouseWheel);
        ioFrame.mouse.plOn    = *reinterpret_cast<const std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnOn);
        ioFrame.mouse.plTrig  = *reinterpret_cast<const std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnTrig);
        ioFrame.mouse.plRel   = *reinterpret_cast<const std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnRel);
        ioFrame.mouse.plRep   = *reinterpret_cast<const std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnRep);
        ioFrame.mouse.uiWheel = *reinterpret_cast<const std::int32_t*>(sMhMouse + addr::kOffSMhMouseUiWheel);
        ioFrame.mouse.uiOn    = *reinterpret_cast<const std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnOn);
        ioFrame.mouse.uiTrig  = *reinterpret_cast<const std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnTrig);
        ioFrame.mouse.uiRel   = *reinterpret_cast<const std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnRel);
        ioFrame.mouse.uiRep   = *reinterpret_cast<const std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnRep);
        ioFrame.flags |= kTasFrameFlagHasMouse;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool InjectMouseStateSEH(std::uintptr_t exeBase,
                         std::uintptr_t exeEnd,
                         std::uintptr_t sMhMouse,
                         const TasFrame& frame) noexcept {
    if (!IsUserPtr(sMhMouse)) return false;
    __try {
        if (exeBase) {
            const std::uintptr_t sMouse = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMousePtr);
            if (IsUserPtr(sMouse)) {
                *reinterpret_cast<volatile std::uint8_t*>(sMouse + addr::kOffSMouseDiscardDelta) = 1U;
            }
        }
        // Equalize prev=cur OS cursor pos so 0x140488C80 (`+0x160 != +0x1E0`) & 0x140489AC0
        // never falsely switch sMhGUI+0x15D74 to Mouse (1) or sMhKeyboard+0x2C20 to 1 (#85/#91).
        const std::uint64_t uiPos = *reinterpret_cast<const std::uint64_t*>(sMhMouse + addr::kOffSMhMouseUiPos);
        const std::uint64_t plPos = *reinterpret_cast<const std::uint64_t*>(sMhMouse + addr::kOffSMhMousePlPos);
        *reinterpret_cast<volatile std::uint64_t*>(sMhMouse + addr::kOffSMhMouseUiPrevPos) = uiPos;
        *reinterpret_cast<volatile std::uint64_t*>(sMhMouse + addr::kOffSMhMousePlPrevPos) = plPos;

        // Always zero physical mouse motion deltas & raw button slots (+0x4C..+0x58, #144/#145)
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn0) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn1) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn2) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn3) = 0U;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDeltaX)  = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDeltaY)  = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDelta2X) = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDelta2Y) = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseAccumX)  = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseAccumY)  = 0;

        const bool hasMouse = (frame.flags & kTasFrameFlagHasMouse) != 0U;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseWheel)      = hasMouse ? frame.mouse.plWheel : 0;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnOn)     = hasMouse ? frame.mouse.plOn    : 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnTrig)   = hasMouse ? frame.mouse.plTrig  : 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnRel)    = hasMouse ? frame.mouse.plRel   : 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnRep)    = hasMouse ? frame.mouse.plRep   : 0U;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseUiWheel)    = hasMouse ? frame.mouse.uiWheel : 0;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnOn)   = hasMouse ? frame.mouse.uiOn    : 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnTrig) = hasMouse ? frame.mouse.uiTrig  : 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnRel)  = hasMouse ? frame.mouse.uiRel   : 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnRep)  = hasMouse ? frame.mouse.uiRep   : 0U;

        // Leak #2 (#144/#145): sMhMouse::move (0x140489892) sets sMhKeyboard+0x2C20=1 on live raw mouse clicks;
        // restore frame.activeDevice cleanly whenever full KBM state is present (even on hybrid frames).
        if ((frame.flags & kTasFrameFlagHasKbmFull) != 0U && exeBase && (exeBase + addr::kRvaSMhKeyboardPtr + 8U) <= exeEnd) {
            const std::uintptr_t sKb = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhKeyboardPtr);
            if (IsUserPtr(sKb)) {
                *reinterpret_cast<volatile std::uint8_t*>(sKb + addr::kOffKbActiveDeviceFlag) = frame.activeDevice;
            }
        }

        if (ShouldEnforceGamepadUiMode(frame)) {
            EnforceGamepadUiModeSEH(exeBase, exeEnd);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void ZeroMouseForRestartBlockSEH(std::uintptr_t exeBase, std::uintptr_t sMhMouse) noexcept {
    if (!IsUserPtr(sMhMouse)) return;
    __try {
        if (exeBase) {
            const std::uintptr_t sMouse = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMousePtr);
            if (IsUserPtr(sMouse)) {
                *reinterpret_cast<volatile std::uint8_t*>(sMouse + addr::kOffSMouseDiscardDelta) = 1U;
            }
        }
        const std::uint64_t uiPos = *reinterpret_cast<const std::uint64_t*>(sMhMouse + addr::kOffSMhMouseUiPos);
        const std::uint64_t plPos = *reinterpret_cast<const std::uint64_t*>(sMhMouse + addr::kOffSMhMousePlPos);
        *reinterpret_cast<volatile std::uint64_t*>(sMhMouse + addr::kOffSMhMouseUiPrevPos) = uiPos;
        *reinterpret_cast<volatile std::uint64_t*>(sMhMouse + addr::kOffSMhMousePlPrevPos) = plPos;

        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn0) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn1) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn2) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn3) = 0U;

        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDeltaX)  = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDeltaY)  = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDelta2X) = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDelta2Y) = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseAccumX)  = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseAccumY)  = 0;

        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseWheel)      = 0;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnOn)     = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnTrig)   = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnRel)    = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnRep)    = 0U;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseUiWheel)    = 0;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnOn)   = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnTrig) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnRel)  = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnRep)  = 0U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ClearPreRestartInputBlockSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    if (!exeBase || exeEnd <= exeBase) return;
    __try {
        if (exeBase + addr::kRvaSMhKeyboardPtr + 8U <= exeEnd) {
            const std::uintptr_t sKb = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhKeyboardPtr);
            if (IsUserPtr(sKb)) {
                auto* pMask = reinterpret_cast<volatile std::uint32_t*>(sKb + addr::kOffKbSuppressMask);
                *pMask = (*pMask) & ~1U;
            }
        }
        if (exeBase + addr::kRvaSMousePtr + 8U <= exeEnd) {
            const std::uintptr_t sMouse = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMousePtr);
            if (IsUserPtr(sMouse)) {
                *reinterpret_cast<volatile std::uint8_t*>(sMouse + addr::kOffSMouseDiscardDelta) = 0U;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ReadControllabilityDiagSEH(std::uintptr_t exeBase,
                                std::uintptr_t uPlayer,
                                std::uint32_t& outGameLock,
                                std::uint8_t&  outRestrictFlag) noexcept {
    outGameLock     = 0U;
    outRestrictFlag = 0U;
    __try {
        if (exeBase) {
            const std::uintptr_t pad = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhPadPtr);
            if (IsUserPtr(pad)) {
                outGameLock = *reinterpret_cast<const std::uint32_t*>(pad + addr::kOffSMhPadGameLockA);
            }
        }
        if (IsUserPtr(uPlayer)) {
            outRestrictFlag = *reinterpret_cast<const std::uint8_t*>(uPlayer + addr::kOffPlCommandRestrictFlag);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool CheckIsMainPlayerCmdCtrlSEH(std::uintptr_t cmdCtrl, std::uintptr_t& outOwner) noexcept {
    outOwner = 0U;
    if (!IsUserPtr(cmdCtrl)) return false;
    __try {
        const std::uintptr_t owner = *reinterpret_cast<const std::uintptr_t*>(cmdCtrl + addr::kOffCmdCtrlOwner);
        if (!IsUserPtr(owner)) return false;
        const std::uint8_t flags = *reinterpret_cast<const std::uint8_t*>(owner + addr::kOffPlMainFlags);
        if ((flags & 1U) == 0U) return false;
        outOwner = owner;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void ZeroHumanControllerMouseDeltasSEH(std::uintptr_t uPlayer) noexcept {
    if (!IsUserPtr(uPlayer)) return;
    __try {
        const std::uintptr_t padCtrl = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlPadCtrl);
        if (!IsUserPtr(padCtrl)) return;
        const std::uintptr_t hmCtrl = padCtrl + addr::kOffHmCtrlSub;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlMouseSmoothX) = 0.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlMouseSmoothY) = 0.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlMouseDeltaY)  = 0.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlMouseDeltaX)  = 0.0f;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool CaptureCmdCtrlSEH(std::uintptr_t cmdCtrl, TasFrame& ioFrame) noexcept {
    if (!IsUserPtr(cmdCtrl)) return false;
    __try {
        ioFrame.cmdButtons = (*reinterpret_cast<const std::uint64_t*>(cmdCtrl + addr::kOffCmdCtrlButtons)) &
                             addr::kCmdCtrlButtonsMask;
        ioFrame.cmdLx = *reinterpret_cast<const float*>(cmdCtrl + addr::kOffCmdCtrlStickLX);
        ioFrame.cmdLy = *reinterpret_cast<const float*>(cmdCtrl + addr::kOffCmdCtrlStickLY);
        ioFrame.cmdRx = *reinterpret_cast<const float*>(cmdCtrl + addr::kOffCmdCtrlStickRX);
        ioFrame.cmdRy = *reinterpret_cast<const float*>(cmdCtrl + addr::kOffCmdCtrlStickRY);
        ioFrame.flags |= kTasFrameFlagHasCmdCtrl;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool InjectCmdCtrlPreOrigSEH(std::uintptr_t cmdCtrl, std::uintptr_t owner, const TasFrame& frame) noexcept {
    if (!IsUserPtr(cmdCtrl)) return false;
    __try {
        ZeroHumanControllerMouseDeltasSEH(owner);
        if ((frame.flags & kTasFrameFlagHasCmdCtrl) != 0U) {
            // Strict full-overwrite (=, never |=) per #9 #2
            *reinterpret_cast<volatile std::uint64_t*>(cmdCtrl + addr::kOffCmdCtrlButtons) =
                frame.cmdButtons & addr::kCmdCtrlButtonsMask;
            *reinterpret_cast<volatile float*>(cmdCtrl + addr::kOffCmdCtrlStickLX) = frame.cmdLx;
            *reinterpret_cast<volatile float*>(cmdCtrl + addr::kOffCmdCtrlStickLY) = frame.cmdLy;
            *reinterpret_cast<volatile float*>(cmdCtrl + addr::kOffCmdCtrlStickRX) = frame.cmdRx;
            *reinterpret_cast<volatile float*>(cmdCtrl + addr::kOffCmdCtrlStickRY) = frame.cmdRy;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetHumanControllerWallProbeSEH(std::uintptr_t uPlayer) noexcept {
    if (!IsUserPtr(uPlayer)) return false;
    __try {
        const std::uintptr_t padCtrl = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlPadCtrl);
        if (!IsUserPtr(padCtrl)) return false;
        const std::uintptr_t hmCtrl = padCtrl + addr::kOffHmCtrlSub;

        // Mandatory self-pointer guard (#124): never touch +0x2DB0/+0x2DD8 (buffer ptrs)
        // or +0x2DC0/+0x2DE8 (cAverageBuffer vtables 0x142F14D30).
        const std::uintptr_t ptrL = *reinterpret_cast<const std::uintptr_t*>(hmCtrl + addr::kOffHmCtrlAvgLPtr);
        const std::uintptr_t ptrR = *reinterpret_cast<const std::uintptr_t*>(hmCtrl + addr::kOffHmCtrlAvgRPtr);
        if (ptrL != (hmCtrl + addr::kOffHmCtrlWallRingL) ||
            ptrR != (hmCtrl + addr::kOffHmCtrlWallRingR)) {
            return false;
        }

        auto* ringL = reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlWallRingL);
        auto* ringR = reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlWallRingR);
        for (std::uint32_t i = 0U; i < addr::kHmCtrlWallRingCount; ++i) {
            ringL[i] = 1.0f;
            ringR[i] = 1.0f;
        }
        *reinterpret_cast<volatile std::uint32_t*>(hmCtrl + addr::kOffHmCtrlWallRingLIdx) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(hmCtrl + addr::kOffHmCtrlWallRingRIdx) = 0U;

        // Exact ctor 0x141292510 (0x141292C01..0x141292C8B) cAverageBuffer scalar values
        *reinterpret_cast<volatile std::uint32_t*>(hmCtrl + addr::kOffHmCtrlAvgLCount)  = 1U;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlAvgLWindow)         = 6.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlAvgLCur)            = 1.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlAvgLTarget)         = 1.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlAvgLWeight)         = 2.0f;

        *reinterpret_cast<volatile std::uint32_t*>(hmCtrl + addr::kOffHmCtrlAvgRCount)  = 1U;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlAvgRWindow)         = 6.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlAvgRCur)            = 1.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlAvgRTarget)         = 1.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlAvgRWeight)         = 2.0f;

        *reinterpret_cast<volatile std::uint32_t*>(hmCtrl + addr::kOffHmCtrlWallProbeCounter)    = 0U;
        *reinterpret_cast<volatile std::uint16_t*>(hmCtrl + addr::kOffHmCtrlWallProbeSideToggle) = 0U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetCameraAutoFramingSpringSEH(std::uintptr_t camUnit) noexcept {
    if (!IsUserPtr(camUnit)) return false;
    __try {
        // Exact ctor 0x141F9CC00..0x141F9CF75 spring damper state (#124); DO NOT touch +0x16E0 vtable/ptr!
        *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamSpringSnapFlag) = 1U;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSpringStiffness)       = 5.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSpringDamping)         = 3.0f;
        auto* pCur  = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSpringCur);
        auto* pTgt  = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSpringTarget);
        auto* pPrev = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSpringPrevTarget);
        auto* pAcc  = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSpringAccum);
        for (int i = 0; i < 4; ++i) {
            pCur[i]  = 0.0f;
            pTgt[i]  = 0.0f;
            pPrev[i] = 0.0f;
            pAcc[i]  = 0.0f;
        }
        *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamSpringSkipFlag) = 0U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetCameraDtRingSEH(std::uintptr_t camUnit, float dtSec = kFixedDeltaSec) noexcept {
    if (!IsUserPtr(camUnit)) return false;
    __try {
        // 50-frame dt ring buffer (#176 Bug B; ctor 0x141F9CF7D = 1/60s, scaled to active fixed FPS)
        auto* dtRing = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamDtRing);
        for (std::uint32_t i = 0U; i < addr::kCamDtRingCount; ++i) {
            dtRing[i] = dtSec;
        }
        *reinterpret_cast<volatile std::uint32_t*>(camUnit + addr::kOffCamDtRingIdx)   = 0U;
        *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamDtSpikeFlag)  = 0U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetCameraShoulderOffsetSEH(std::uintptr_t camUnit) noexcept {
    if (!IsUserPtr(camUnit)) return false;
    __try {
        // Exact ctor 0x141F9C5F0..0x141F9C62D horizontal shoulder-lead IIR state (#180/#183)
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamShoulderOffset) = 0.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamShoulderTimer)  = 0.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamShoulderWeight) = 0.5f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetCameraLerpAndOffsetsSEH(std::uintptr_t camUnit) noexcept {
    if (!IsUserPtr(camUnit)) return false;
    __try {
        // Binary-verified uMhCamera::ctor (0x141F9B850) / 0x141FA5C80 / 0x141FA2D44 (#228/#229):
        // Zero startSmooth (+0x440..+0x44C) & startEye (+0x480..+0x48C) so unconditional IEEE-754 lerp
        // `fl(fl(rayResult - A) * 1.0f + A)` is bit-exact across restarts, finish both cEaseValue lerps
        // cleanly (NEVER touch +0x450/+0x490 vtables or +0x458/+0x498 easing fn ptrs!), clear reset
        // countdown (+0x17B0), and zero world/proximity offsets (+0x540..+0x54C, +0x560..+0x56C,
        // +0x7B0..+0x7C0; NEVER touch +0x7A0 cViewParam::vft!).
        auto* pStartSmooth = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamStartSmooth);
        pStartSmooth[0] = 0.0f;
        pStartSmooth[1] = 0.0f;
        pStartSmooth[2] = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(camUnit + addr::kOffCamStartSmoothPad) = 0U;

        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSmoothLerpCur)            = 1.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSmoothLerpStart)          = 0.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSmoothLerpTarget)         = 1.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSmoothLerpElapsed)        = 0.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamSmoothLerpDur)            = 0.0f;
        *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamSmoothLerpDoneEdge) = 0U;

        auto* pStartEye = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamStartEye);
        pStartEye[0] = 0.0f;
        pStartEye[1] = 0.0f;
        pStartEye[2] = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(camUnit + addr::kOffCamStartEyePad) = 0U;

        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamEyeLerpCur)            = 1.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamEyeLerpStart)          = 0.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamEyeLerpTarget)         = 1.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamEyeLerpElapsed)        = 0.0f;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamEyeLerpDur)            = 0.0f;
        *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamEyeLerpDoneEdge) = 0U;

        *reinterpret_cast<volatile std::int32_t*>(camUnit + addr::kOffCamResetLerpCountdown) = 0;

        auto* pWorldA = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamWorldOffA);
        pWorldA[0] = 0.0f;
        pWorldA[1] = 0.0f;
        pWorldA[2] = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(camUnit + addr::kOffCamWorldOffAPad) = 0U;

        auto* pWorldB = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamWorldOffB);
        pWorldB[0] = 0.0f;
        pWorldB[1] = 0.0f;
        pWorldB[2] = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(camUnit + addr::kOffCamWorldOffBPad) = 0U;

        auto* pProx = reinterpret_cast<volatile float*>(camUnit + addr::kOffCamProxOff);
        pProx[0] = 0.0f;
        pProx[1] = 0.0f;
        pProx[2] = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(camUnit + addr::kOffCamProxOffPad) = 0U;
        *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamProxOffDist)        = 0.0f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetHumanControllerProxOffsetSEH(std::uintptr_t uPlayer) noexcept {
    if (!IsUserPtr(uPlayer)) return false;
    __try {
        const std::uintptr_t padCtrl = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlPadCtrl);
        if (!IsUserPtr(padCtrl)) return false;
        const std::uintptr_t hmCtrl = padCtrl + addr::kOffHmCtrlSub;

        // Same self-pointer guard as ResetHumanControllerWallProbeSEH (#124): proves genuine
        // cHumanController layout before zeroing proximity cache +0x2630..+0x2640 & state +0x2650
        // (NEVER touch +0x2620 cViewParam::vft!).
        const std::uintptr_t ptrL = *reinterpret_cast<const std::uintptr_t*>(hmCtrl + addr::kOffHmCtrlAvgLPtr);
        const std::uintptr_t ptrR = *reinterpret_cast<const std::uintptr_t*>(hmCtrl + addr::kOffHmCtrlAvgRPtr);
        if (ptrL != (hmCtrl + addr::kOffHmCtrlWallRingL) ||
            ptrR != (hmCtrl + addr::kOffHmCtrlWallRingR)) {
            return false;
        }

        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlProxOffX)         = 0.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlProxOffY)         = 0.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlProxOffZ)         = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(hmCtrl + addr::kOffHmCtrlProxOffPad) = 0U;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlProxOffDist)      = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(hmCtrl + addr::kOffHmCtrlProxState) = 0U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetPlayerEmoteIdSEH(std::uintptr_t uPlayer) noexcept {
    if (!IsUserPtr(uPlayer)) return false;
    __try {
        // Exact uPlayer::ctor 0x142032284 (`mov dword ptr [rbx + 0x13cc0], 0xffffffff`, #176 Bug B)
        *reinterpret_cast<volatile std::uint32_t*>(uPlayer + addr::kOffPlEmoteId) = 0xFFFFFFFFU;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadNativeLoadingDispStateSEH(std::uintptr_t exeBase,
                                   std::uintptr_t exeEnd,
                                   std::uint32_t& outDispState) noexcept {
    outDispState = 0U;
    if (!exeBase || exeEnd < exeBase + addr::kRvaSMhGuiPtr + 8U) return false;
    __try {
        // Synchronous main-thread uGUINowLoading state (`0x141ADEC0D..0x141ADEC27`, `0x14107DA06`, #176 Bug A;
        // `uGUIBase` dispState machine: `0x141FB79C4`=1 fade-in, `0x141FB6F37`=2 solid load,
        // `0x141FB55FB`=3 fade-out, `0x141FB89CB`=0 idle).
        const std::uintptr_t gui = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhGuiPtr);
        if (!IsUserPtr(gui)) return false;
        const std::uint32_t guiCnt = *reinterpret_cast<const std::uint32_t*>(gui + addr::kOffMhGuiListCount);
        if (guiCnt <= 4U) return false;
        const std::uintptr_t guiArr = *reinterpret_cast<const std::uintptr_t*>(gui + addr::kOffMhGuiListArray);
        if (!IsUserPtr(guiArr)) return false;
        const std::uintptr_t loadGui = *reinterpret_cast<const std::uintptr_t*>(guiArr + addr::kOffMhGuiLoadingSlotOff);
        if (!IsUserPtr(loadGui)) return false;
        outDispState = *reinterpret_cast<const std::uint32_t*>(loadGui + addr::kOffGuiDispState);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outDispState = 0U;
        return false;
    }
}

bool ReadNativeLoadingStateSEH(std::uintptr_t exeBase,
                               std::uintptr_t exeEnd,
                               bool&          outLoading) noexcept {
    std::uint32_t dispState = 0U;
    if (!ReadNativeLoadingDispStateSEH(exeBase, exeEnd, dispState)) {
        outLoading = false;
        return false;
    }
    outLoading = (dispState != 0U);
    return true;
}

void ClearNodeHitHistorySEH(std::uintptr_t cpObjCol, std::uintptr_t cNode) noexcept {
    __try {
        for (std::uint32_t k = 0U; k < addr::kObjColHitHistoryCount; ++k) {
            const std::uintptr_t slot = cpObjCol + addr::kOffObjColHitHistory +
                                        static_cast<std::size_t>(k) * addr::kObjColHitHistoryStride;
            if (*reinterpret_cast<const std::uintptr_t*>(slot) == cNode) {
                *reinterpret_cast<volatile std::uint64_t*>(slot + 0x00U) = 0ULL;
                *reinterpret_cast<volatile std::uint64_t*>(slot + 0x08U) = 0ULL;
                *reinterpret_cast<volatile std::uint32_t*>(slot + 0x10U) = 0U;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool PurgeSingleLazyCollNodeSEH(std::uintptr_t cpObjCol, std::uintptr_t cNode) noexcept {
    if (!IsUserPtr(cNode)) return false;
    __try {
        if (*reinterpret_cast<const std::uintptr_t*>(cNode + addr::kOffCNodeParentColl) != cpObjCol) {
            return false;
        }
        const std::uintptr_t collIdx = *reinterpret_cast<const std::uintptr_t*>(cNode + addr::kOffCNodeCollIndex);
        if (!IsUserPtr(collIdx)) return false;
        const std::int32_t linkId = *reinterpret_cast<const std::int32_t*>(collIdx + addr::kOffCollIndexLinkId);
        const std::uint8_t isActive = *reinterpret_cast<const std::uint8_t*>(cNode + addr::kOffCNodeIsActive);
        // Exact inverse of `cpObjCollision::setCollResource` (0x1412DEB9A: mLinkId == -1 created at init):
        // purge inactive cached lazy attack nodes (`mLinkId != -1 && isActive == 0`) via native GC (#268/#269).
        if (linkId == -1 || isActive != 0U) return false;

        ClearNodeHitHistorySEH(cpObjCol, cNode);
        if (*reinterpret_cast<const std::uint8_t*>(cNode + addr::kOffCNodeDestroyReq) == 0U) {
            *reinterpret_cast<volatile std::uint8_t*>(cNode + addr::kOffCNodeDestroyReq) = 1U;
            return true;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::uint32_t PurgeUnitLazyCollNodesSEH(std::uintptr_t unit) noexcept {
    if (!IsUserPtr(unit)) return 0U;
    std::uint32_t purged = 0U;
    __try {
        if ((*reinterpret_cast<const std::uint32_t*>(unit + addr::kOffUnitAliveFlags) & 0x0EU) == 0U) {
            return 0U;
        }
        const std::uintptr_t cpObjCol = *reinterpret_cast<const std::uintptr_t*>(unit + addr::kOffModelPrimaryColl);
        if (!IsUserPtr(cpObjCol)) return 0U;
        if (*reinterpret_cast<const std::uintptr_t*>(cpObjCol + addr::kOffObjColOwnerUnit) != unit) {
            return 0U;
        }
        const std::uint32_t cnt = *reinterpret_cast<const std::uint32_t*>(cpObjCol + addr::kOffObjCollNodeCount);
        const std::uintptr_t arr = *reinterpret_cast<const std::uintptr_t*>(cpObjCol + addr::kOffObjCollNodeArray);
        if (cnt == 0U || cnt > 256U || !IsUserPtr(arr)) return 0U;

        for (std::uint32_t i = 0U; i < cnt; ++i) {
            const std::uintptr_t cNode = *reinterpret_cast<const std::uintptr_t*>(
                arr + static_cast<std::size_t>(i) * 8U);
            if (PurgeSingleLazyCollNodeSEH(cpObjCol, cNode)) {
                ++purged;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    return purged;
}

std::uint32_t PurgeLazyWeaponAndPlayerCollNodesSEH(std::uintptr_t uPlayer) noexcept {
    if (!IsUserPtr(uPlayer)) return 0U;
    std::uintptr_t units[4]{ uPlayer, 0U, 0U, 0U };
    __try {
        const std::uintptr_t wpMain = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlWeapon);
        if (IsUserPtr(wpMain)) {
            units[1] = wpMain;
            const std::uintptr_t wpSub = *reinterpret_cast<const std::uintptr_t*>(wpMain + addr::kOffWpSubModel);
            if (IsUserPtr(wpSub)) units[2] = wpSub;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    __try {
        const std::uintptr_t wpAux = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlWeaponAux);
        if (IsUserPtr(wpAux)) units[3] = wpAux;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }

    std::uint32_t totalPurged = 0U;
    for (std::size_t i = 0U; i < 4U; ++i) {
        const std::uintptr_t u = units[i];
        if (!IsUserPtr(u)) continue;
        bool dup = false;
        for (std::size_t prev = 0U; prev < i; ++prev) {
            if (units[prev] == u) {
                dup = true;
                break;
            }
        }
        if (dup) continue;
        totalPurged += PurgeUnitLazyCollNodesSEH(u);
    }
    return totalPurged;
}

bool ResetPlayerLookAtSEH(std::uintptr_t uPlayer, std::uint32_t* outJointsReset = nullptr) noexcept {
    if (outJointsReset) *outJointsReset = 0U;
    if (!IsUserPtr(uPlayer)) return false;
    __try {
        const std::uintptr_t lookAt = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlLookAt);
        if (!IsUserPtr(lookAt)) return false;
        // Self-pointer guard verified @ 0x1412C055E (`cpLookAt+0x140 == uPlayer`) and joint count <= 10.
        if (*reinterpret_cast<const std::uintptr_t*>(lookAt + addr::kOffLookAtOwner) != uPlayer) {
            return false;
        }
        const std::uint32_t jntCnt = *reinterpret_cast<const std::uint32_t*>(lookAt + addr::kOffLookAtJointCount);
        if (jntCnt > addr::kLookAtJointMax) return false;

        // Exact cpLookAt::ctor (0x1412BB3F0) runtime defaults; NEVER touch +0x00 vft, +0x5C..+0x158 resources,
        // +0x1A50..+0x1AA0 joint map/count, or +0x1AE0 initialized byte!
        auto* pTarget = reinterpret_cast<volatile float*>(lookAt + addr::kOffLookAtTargetPos);
        pTarget[0] = 0.0f;
        pTarget[1] = 0.0f;
        pTarget[2] = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(lookAt + addr::kOffLookAtTargetPos + 0x0CU) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(lookAt + addr::kOffLookAtFlagsA)  = 0x800U;
        *reinterpret_cast<volatile std::uint32_t*>(lookAt + addr::kOffLookAtFlagsB)  = 0x800U;
        *reinterpret_cast<volatile std::uint32_t*>(lookAt + addr::kOffLookAtFlagsC)  = 0x822U;
        *reinterpret_cast<volatile std::uint32_t*>(lookAt + addr::kOffLookAtMinAngA) = 0x3AE4C389U; // 0.0017453292f
        *reinterpret_cast<volatile std::uint32_t*>(lookAt + addr::kOffLookAtMinAngB) = 0x3AE4C389U;
        *reinterpret_cast<volatile std::uint32_t*>(lookAt + addr::kOffLookAtStateA)  = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(lookAt + addr::kOffLookAtStateB)  = 0U;
        *reinterpret_cast<volatile float*>(lookAt + addr::kOffLookAtWeightA)         = 1.0f;
        *reinterpret_cast<volatile float*>(lookAt + addr::kOffLookAtWeightB)         = 1.0f;
        *reinterpret_cast<volatile float*>(lookAt + addr::kOffLookAtWeightC)         = 1.0f;
        *reinterpret_cast<volatile float*>(lookAt + addr::kOffLookAtBlend)           = 0.0f;

        std::uint32_t resetCnt = 0U;
        for (std::uint32_t i = 0U; i < jntCnt; ++i) {
            const std::uintptr_t j = lookAt + addr::kOffLookAtJointArray +
                                     static_cast<std::size_t>(i) * addr::kLookAtJointStride;
            if (*reinterpret_cast<const std::uintptr_t*>(j + addr::kOffCnsJointSelfPtr) != j ||
                *reinterpret_cast<const std::uintptr_t*>(j + addr::kOffCnsJointOwnerPtr) != uPlayer) {
                continue;
            }
            // Exact uCnsLookAtJoint::ctor (0x141C16E50): snap exponential IIR curQuat/targetQuat/prevQuat -> identity!
            // NEVER touch +0x00/+0x138 vfts, +0x140 self, +0x158 cJoint*, +0x170 owner, +0x180/+0x181/+0x188/+0x18C!
            *reinterpret_cast<volatile std::uint32_t*>(j + addr::kOffCnsJointSpeed) = 0x3CA3D70AU; // 0.02f
            *reinterpret_cast<volatile float*>(j + addr::kOffCnsJointWeight)        = 1.0f;
            auto* pEuler = reinterpret_cast<volatile float*>(j + addr::kOffCnsJointEuler);
            pEuler[0] = 0.0f; pEuler[1] = 0.0f; pEuler[2] = 0.0f; pEuler[3] = 0.0f;
            auto* pTgtQ = reinterpret_cast<volatile float*>(j + addr::kOffCnsJointTargetQuat);
            pTgtQ[0] = 0.0f; pTgtQ[1] = 0.0f; pTgtQ[2] = 0.0f; pTgtQ[3] = 1.0f;
            auto* pCurQ = reinterpret_cast<volatile float*>(j + addr::kOffCnsJointCurQuat);
            pCurQ[0] = 0.0f; pCurQ[1] = 0.0f; pCurQ[2] = 0.0f; pCurQ[3] = 1.0f;
            auto* pPrvQ = reinterpret_cast<volatile float*>(j + addr::kOffCnsJointPrevQuat);
            pPrvQ[0] = 0.0f; pPrvQ[1] = 0.0f; pPrvQ[2] = 0.0f; pPrvQ[3] = 1.0f;
            ++resetCnt;
        }
        if (outJointsReset) *outJointsReset = resetCnt;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetPlayerLookAtCtrlSEH(std::uintptr_t uPlayer) noexcept {
    if (!IsUserPtr(uPlayer)) return false;
    __try {
        const std::uintptr_t lookAt   = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlLookAt);
        const std::uintptr_t plLookAt = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlLookAtCtrl);
        if (!IsUserPtr(lookAt) || !IsUserPtr(plLookAt)) return false;
        // Double pointer guard verified @ 0x1412F4EF5 (`+0x30 == uPlayer`) & 0x1412F54BD (`+0x88 == cpLookAt`).
        if (*reinterpret_cast<const std::uintptr_t*>(plLookAt + addr::kOffPlLookAtCtrlOwner) != uPlayer ||
            *reinterpret_cast<const std::uintptr_t*>(plLookAt + addr::kOffPlLookAtCtrlLookAtPtr) != lookAt) {
            return false;
        }
        // Exact cpPlLookAtController::ctor (0x1412F4B20) runtime scalars; NEVER touch +0x00 vft, +0x30 owner,
        // +0x60/+0x68 cEaseValue vft/fn, +0x88 cpLookAt*, +0x90 refcounted target, +0xA8, +0xF0..+0x168, +0x178/+0x190 vfts!
        auto* pEase = reinterpret_cast<volatile float*>(plLookAt + addr::kOffPlLookAtCtrlEaseCur);
        pEase[0] = 0.0f; pEase[1] = 0.0f; pEase[2] = 0.0f; pEase[3] = 0.0f; pEase[4] = 0.0f;
        *reinterpret_cast<volatile std::uint8_t*>(plLookAt + addr::kOffPlLookAtCtrlEaseDone) = 0U;

        auto* pVecC0 = reinterpret_cast<volatile float*>(plLookAt + addr::kOffPlLookAtCtrlVecC0);
        pVecC0[0] = 0.0f; pVecC0[1] = 0.0f; pVecC0[2] = 0.0f; pVecC0[3] = 0.0f;

        auto* pDist = reinterpret_cast<volatile std::uint32_t*>(plLookAt + addr::kOffPlLookAtCtrlDistD0);
        pDist[0] = 0x7F7FFFFFU; // FLT_MAX
        pDist[1] = 0x7F7FFFFFU;
        pDist[2] = 0x7F7FFFFFU;
        *reinterpret_cast<volatile std::uint32_t*>(plLookAt + addr::kOffPlLookAtCtrlPadDC)   = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(plLookAt + addr::kOffPlLookAtCtrlStateE0) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(plLookAt + addr::kOffPlLookAtCtrlFlag170) = 0U;

        auto* pRampA = reinterpret_cast<volatile float*>(plLookAt + addr::kOffPlLookAtCtrlRampA);
        pRampA[0] = 0.0f; pRampA[1] = 0.0f; pRampA[2] = 1.0f;
        auto* pRampB = reinterpret_cast<volatile float*>(plLookAt + addr::kOffPlLookAtCtrlRampB);
        pRampB[0] = 0.0f; pRampB[1] = 0.0f; pRampB[2] = 1.0f;

        *reinterpret_cast<volatile float*>(plLookAt + addr::kOffPlLookAtCtrlWeight1B0)        = 1.0f;
        *reinterpret_cast<volatile std::uint32_t*>(plLookAt + addr::kOffPlLookAtCtrlFlag1B4)  = 0U;
        *reinterpret_cast<volatile float*>(plLookAt + addr::kOffPlLookAtCtrlOverrideTimer)    = 0.0f;
        *reinterpret_cast<volatile std::uint32_t*>(plLookAt + addr::kOffPlLookAtCtrlFlag1BC)  = 0U;
        auto* pOvrPos = reinterpret_cast<volatile float*>(plLookAt + addr::kOffPlLookAtCtrlOverridePos);
        pOvrPos[0] = 0.0f; pOvrPos[1] = 0.0f; pOvrPos[2] = 0.0f; pOvrPos[3] = 0.0f;
        *reinterpret_cast<volatile float*>(plLookAt + addr::kOffPlLookAtCtrlBlend1D0)         = 0.0f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetPlayerUpperBodyAdjustSEH(std::uintptr_t uPlayer, std::uint32_t* outJointsReset = nullptr) noexcept {
    if (outJointsReset) *outJointsReset = 0U;
    if (!IsUserPtr(uPlayer)) return false;
    __try {
        const std::uintptr_t uba = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlUpperBodyAdjust);
        if (!IsUserPtr(uba)) return false;
        if (*reinterpret_cast<const std::uintptr_t*>(uba + addr::kOffUbaOwner) != uPlayer) {
            return false;
        }
        const std::uint32_t jntCnt = *reinterpret_cast<const std::uint32_t*>(uba + addr::kOffUbaJointCount);
        if (jntCnt > addr::kUbaJointMax) return false;

        std::uint32_t resetCnt = 0U;
        for (std::uint32_t i = 0U; i < jntCnt; ++i) {
            const std::uintptr_t j = uba + addr::kOffUbaJointArray +
                                     static_cast<std::size_t>(i) * addr::kUbaJointStride;
            if (*reinterpret_cast<const std::uintptr_t*>(j + addr::kOffCnsJointSelfPtr) != j ||
                *reinterpret_cast<const std::uintptr_t*>(j + addr::kOffCnsJointOwnerPtr) != uPlayer) {
                continue;
            }
            // Exact uCnsUBAdJoint::ctor (0x141C26140): snap slerped curQuat/targetQuat -> identity!
            *reinterpret_cast<volatile std::uint32_t*>(j + addr::kOffCnsJointSpeed) = 0x3CA3D70AU; // 0.02f
            *reinterpret_cast<volatile float*>(j + addr::kOffCnsJointWeight)        = 1.0f;
            auto* pEuler = reinterpret_cast<volatile float*>(j + addr::kOffCnsJointEuler);
            pEuler[0] = 0.0f; pEuler[1] = 0.0f; pEuler[2] = 0.0f; pEuler[3] = 0.0f;
            auto* pTgtQ = reinterpret_cast<volatile float*>(j + addr::kOffCnsJointTargetQuat);
            pTgtQ[0] = 0.0f; pTgtQ[1] = 0.0f; pTgtQ[2] = 0.0f; pTgtQ[3] = 1.0f;
            auto* pCurQ = reinterpret_cast<volatile float*>(j + addr::kOffCnsJointCurQuat);
            pCurQ[0] = 0.0f; pCurQ[1] = 0.0f; pCurQ[2] = 0.0f; pCurQ[3] = 1.0f;
            ++resetCnt;
        }
        if (outJointsReset) *outJointsReset = resetCnt;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetPlayerPendulumSEH(std::uintptr_t uPlayer) noexcept {
    if (!IsUserPtr(uPlayer)) return false;
    __try {
        const std::uintptr_t pend = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlPendulum);
        if (!IsUserPtr(pend)) return false;
        // Owner guard verified @ 0x1422275FB (`cpComponent+0x30 == uPlayer`).
        if (*reinterpret_cast<const std::uintptr_t*>(pend + addr::kOffPendOwner) != uPlayer) {
            return false;
        }
        // Exact cpPendulum::ctor (0x1412E88D0) runtime defaults; NEVER touch +0x00 vft,
        // +0x88/+0x90 or +0xB0/+0xB8 cEaseValue vft/fn!
        auto* pAnchor = reinterpret_cast<volatile float*>(pend + addr::kOffPendAnchorPos);
        pAnchor[0] = 0.0f; pAnchor[1] = 0.0f; pAnchor[2] = 0.0f; pAnchor[3] = 0.0f;
        auto* pBob = reinterpret_cast<volatile float*>(pend + addr::kOffPendBobPos);
        pBob[0] = 0.0f; pBob[1] = 0.0f; pBob[2] = 0.0f; pBob[3] = 0.0f;
        *reinterpret_cast<volatile float*>(pend + addr::kOffPendScalar80) = 0.0f;

        auto* pEase1 = reinterpret_cast<volatile float*>(pend + addr::kOffPendEase1Cur);
        pEase1[0] = 0.0f; pEase1[1] = 0.0f; pEase1[2] = 0.0f; pEase1[3] = 0.0f; pEase1[4] = 0.0f;
        *reinterpret_cast<volatile std::uint8_t*>(pend + addr::kOffPendEase1Done) = 0U;

        auto* pEase2 = reinterpret_cast<volatile float*>(pend + addr::kOffPendEase2Cur);
        pEase2[0] = 45.0f; pEase2[1] = 45.0f; pEase2[2] = 45.0f;
        auto* pEase2Elap = reinterpret_cast<volatile float*>(pend + addr::kOffPendEase2Elap);
        pEase2Elap[0] = 0.0f; pEase2Elap[1] = 0.0f;
        *reinterpret_cast<volatile std::uint8_t*>(pend + addr::kOffPendEase2Done) = 0U;

        auto* pFlags = reinterpret_cast<volatile std::uint8_t*>(pend + addr::kOffPendFlagsD8);
        pFlags[0] = 1U; pFlags[1] = 0U; pFlags[2] = 0U; pFlags[3] = 0U; pFlags[4] = 0U; pFlags[5] = 0U;
        *reinterpret_cast<volatile float*>(pend + addr::kOffPendAngleE0)  = 45.0f;
        *reinterpret_cast<volatile float*>(pend + addr::kOffPendScalarE4) = 0.0f;
        *reinterpret_cast<volatile float*>(pend + addr::kOffPendScaleE8)  = 1.0f;
        *reinterpret_cast<volatile float*>(pend + addr::kOffPendScaleEC)  = 1.0f;
        *reinterpret_cast<volatile float*>(pend + addr::kOffPendLengthF0) = 200.0f;

        // Exact uHuman::ctor (0x141F4E236..0x141F4E29E) embedded pendulum eases & flags;
        // NEVER touch +0xE550/+0xE558 or +0xE578/+0xE580 cEaseValue vft/fn!
        auto* pPlEaseA = reinterpret_cast<volatile float*>(uPlayer + addr::kOffPlPendEaseACur);
        pPlEaseA[0] = 0.0f; pPlEaseA[1] = 0.0f; pPlEaseA[2] = 0.0f; pPlEaseA[3] = 0.0f; pPlEaseA[4] = 0.0f;
        *reinterpret_cast<volatile std::uint8_t*>(uPlayer + addr::kOffPlPendEaseADoneEdge) = 0U;
        auto* pPlEaseB = reinterpret_cast<volatile float*>(uPlayer + addr::kOffPlPendEaseBCur);
        pPlEaseB[0] = 0.0f; pPlEaseB[1] = 0.0f; pPlEaseB[2] = 0.0f; pPlEaseB[3] = 0.0f; pPlEaseB[4] = 0.0f;
        *reinterpret_cast<volatile std::uint8_t*>(uPlayer + addr::kOffPlPendEaseBDoneEdge) = 0U;
        *reinterpret_cast<volatile std::uint8_t*>(uPlayer + addr::kOffPlPendFlagA)         = 0U;
        *reinterpret_cast<volatile std::uint8_t*>(uPlayer + addr::kOffPlPendFlagB)         = 0U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool IsPersistentBlendWalkVft(std::uintptr_t exeBase, std::uintptr_t vft) noexcept {
    if (!exeBase || !vft) return false;
    for (std::uint32_t rva : addr::kPersistentBlendWalkVftRvas) {
        if (vft == (exeBase + static_cast<std::uintptr_t>(rva))) {
            return true;
        }
    }
    return false;
}

bool ResetPlayerPersistentBlendWalkActionsSEH(std::uintptr_t exeBase,
                                              std::uintptr_t uPlayer,
                                              std::uint32_t* outResetCount = nullptr) noexcept {
    if (outResetCount) *outResetCount = 0U;
    if (!exeBase || !IsUserPtr(uPlayer)) return false;
    __try {
        const std::uintptr_t expectedEaseVft = exeBase + static_cast<std::uintptr_t>(addr::kRvaCEaseValueVft);
        std::uint32_t resetCnt = 0U;
        for (std::uint32_t ctrlIdx = 0U; ctrlIdx < addr::kActionCtrlCount; ++ctrlIdx) {
            const std::uintptr_t ctrl = uPlayer + addr::kOffActionCtrlBase +
                                        static_cast<std::size_t>(ctrlIdx) * addr::kActionCtrlStride;
            const std::int32_t curSet = *reinterpret_cast<const std::int32_t*>(ctrl + addr::kOffActCtrlCurSet);
            const std::int32_t curId  = *reinterpret_cast<const std::int32_t*>(ctrl + addr::kOffActCtrlCurId);

            for (std::uint32_t setIdx = 0U; setIdx < addr::kActCtrlSetCount; ++setIdx) {
                const std::size_t setOff = static_cast<std::size_t>(setIdx) * addr::kActCtrlSetEntryStride;
                const std::uintptr_t arrPtr = *reinterpret_cast<const std::uintptr_t*>(
                    ctrl + addr::kOffActCtrlTableBase + setOff);
                const std::uint32_t cnt = *reinterpret_cast<const std::uint32_t*>(
                    ctrl + addr::kOffActCtrlTableCount + setOff);
                if (!IsUserPtr(arrPtr) || cnt == 0U || cnt > addr::kActCtrlMaxActionsPerSet) {
                    continue;
                }

                for (std::uint32_t id = 0U; id < cnt; ++id) {
                    // Never mutate the currently active action on Frame-0.
                    if (static_cast<std::int32_t>(setIdx) == curSet &&
                        static_cast<std::int32_t>(id) == curId) {
                        continue;
                    }
                    const std::uintptr_t act = *reinterpret_cast<const std::uintptr_t*>(
                        arrPtr + static_cast<std::size_t>(id) * sizeof(std::uintptr_t));
                    if (!IsUserPtr(act)) continue;

                    // Double-guard: verified 15.23 vtable AND embedded `cEaseValue::vft` at +0x68.
                    const std::uintptr_t vft = *reinterpret_cast<const std::uintptr_t*>(act);
                    if (!IsPersistentBlendWalkVft(exeBase, vft)) continue;
                    const std::uintptr_t easeVft = *reinterpret_cast<const std::uintptr_t*>(
                        act + addr::kOffBlendWalkEaseVft);
                    if (easeVft != expectedEaseVft) continue;

                    // Exact ctor-zeroed blend state (`cActBlendWalk4::ctor 0x14177F310` &
                    // `cActWpOnSlingerAimWalk::ctor 0x14177FAE0`); NEVER touch +0x00 vft,
                    // +0x08..+0x5B config/motion IDs, +0x68 cEaseValue vft, or +0x70 curve fn!
                    *reinterpret_cast<volatile std::uint8_t*>(act + addr::kOffBlendWalkStarted)     = 0U;
                    *reinterpret_cast<volatile float*>(act + addr::kOffBlendWalkPrevWeight)         = 0.0f;
                    *reinterpret_cast<volatile float*>(act + addr::kOffBlendWalkStartWeight)        = 0.0f;
                    auto* pEase = reinterpret_cast<volatile float*>(act + addr::kOffBlendWalkEaseCur);
                    pEase[0] = 0.0f;
                    pEase[1] = 0.0f;
                    pEase[2] = 0.0f;
                    pEase[3] = 0.0f;
                    pEase[4] = 0.0f;
                    *reinterpret_cast<volatile std::uint8_t*>(act + addr::kOffBlendWalkEaseDone)    = 0U;
                    *reinterpret_cast<volatile std::int32_t*>(act + addr::kOffBlendWalkPrevSector)  = 0;
                    ++resetCnt;
                }
            }
        }
        if (outResetCount) *outResetCount = resetCnt;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Reset stale `nAnimation::Motion` slot state on `uPlayer->mpAnimationLayer` (`uPlayer + 0x468`):
// `uPlayer` & `cpAnimationLayer` are allocated once (`uCharacterModel::setup @ 0x141BFD760`) and
// reused across quests/QuickRestarts. When a slot deactivates (`doAnimation(..., 0xFFFF)` @
// `0x142369460`/`0x142369710`), Capcom never zeroes `overFrame (+0x24)` or resets `prevStep (+0x28)`.
// Later `FUN_142588630` -> `FUN_14236A0D0` copies Active -> Old with bit 17 (`0x20000`) set and adds
// stale `oldSlot.overFrame` (e.g. `2 * dt_anim = 1.3333f` @ 90fps) to `mFrame` while leaving
// `startFrame (+0x20)` unshifted — causing an intermittent 2-state root-motion jump on the first
// SyncBlend transition (e.g. F43 `1:4 cActRun -> 1:13 cActWalk`).
// Triple vtable guard (`cpAnimationLayer::vft`, `MotionLayer::vft`, `nAnimation::Motion::vft`).
// - On ALL 48 slots (6 layers x 4 Active + 4 Old): zero pre-F0 `overFrame (+0x24)` (ctor 0.0f).
// - On INACTIVE slots (`motId == -1`) ONLY: also restore `prevStep = 1.0f`, `rotDelta = (0,0,0,1)`,
//   `posDelta = (0,0,0,0)`, `mEvalFrame = 0.0f`, `mNextFrame = 0.0f` matching `Motion::ctor @ 0x1423B7F40`.
bool ResetPlayerInactiveAnimSlotsSEH(std::uintptr_t exeBase,
                                     std::uintptr_t uPlayer,
                                     std::uint32_t* outInactiveResetCount = nullptr,
                                     std::uint32_t* outInactiveNzOverCount = nullptr,
                                     std::uint32_t* outActiveNzOverCount = nullptr,
                                     float* outMaxOverFrame = nullptr) noexcept {
    if (outInactiveResetCount)  *outInactiveResetCount  = 0U;
    if (outInactiveNzOverCount) *outInactiveNzOverCount = 0U;
    if (outActiveNzOverCount)   *outActiveNzOverCount   = 0U;
    if (outMaxOverFrame)        *outMaxOverFrame        = 0.0f;
    if (!exeBase || !IsUserPtr(uPlayer)) return false;
    __try {
        const std::uintptr_t animLayer = *reinterpret_cast<const std::uintptr_t*>(
            uPlayer + addr::kOffPlAnimLayer);
        if (!IsUserPtr(animLayer)) return false;
        const std::uintptr_t expLayerVft = exeBase + static_cast<std::uintptr_t>(addr::kRvaCpAnimationLayerVft);
        if (*reinterpret_cast<const std::uintptr_t*>(animLayer) != expLayerVft) return false;

        const std::uintptr_t expMlVft  = exeBase + static_cast<std::uintptr_t>(addr::kRvaMotionLayerVft);
        const std::uintptr_t expMotVft = exeBase + static_cast<std::uintptr_t>(addr::kRvaAnimationMotionVft);

        std::uint32_t inactiveReset = 0U;
        std::uint32_t inactiveNzOv  = 0U;
        std::uint32_t activeNzOv    = 0U;
        float         maxOver       = 0.0f;

        for (std::uint32_t li = 0U; li < addr::kAnimLayerCount; ++li) {
            const std::uintptr_t ml = animLayer + addr::kOffAnimLayerArrayBase +
                                      static_cast<std::size_t>(li) * addr::kAnimLayerStride;
            if (*reinterpret_cast<const std::uintptr_t*>(ml) != expMlVft) continue;

            const std::size_t setBases[2] = {
                addr::kOffMotionLayerActSlots,
                addr::kOffMotionLayerOldSlots
            };
            for (std::uint32_t siSet = 0U; siSet < 2U; ++siSet) {
                for (std::uint32_t s = 0U; s < addr::kAnimSlotCount; ++s) {
                    const std::uintptr_t slot = ml + setBases[siSet] +
                                                static_cast<std::size_t>(s) * addr::kAnimSlotStride;
                    if (*reinterpret_cast<const std::uintptr_t*>(slot) != expMotVft) continue;

                    const std::int16_t motId = *reinterpret_cast<const std::int16_t*>(
                        slot + addr::kOffAnimSlotMotId);
                    const float curOver = *reinterpret_cast<const float*>(
                        slot + addr::kOffAnimSlotOverFrame);
                    const bool overNz = (!std::isfinite(curOver) || curOver != 0.0f);
                    if (overNz) {
                        if (std::isfinite(curOver)) {
                            const float absOv = std::fabs(curOver);
                            if (absOv > maxOver) maxOver = absOv;
                        }
                        if (motId == -1) ++inactiveNzOv;
                        else             ++activeNzOv;
                    }
                    // Always clear stale pre-F0 overFrame (+0x24) on all slots so neither
                    // dormant slots nor an active slot cancelled on F0 can leak into Bit-17 `doAnimation`.
                    *reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotOverFrame) = 0.0f;

                    if (motId == -1) {
                        *reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotPrevStep)  = 1.0f;
                        auto* rot = reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotRotDelta);
                        rot[0] = 0.0f; rot[1] = 0.0f; rot[2] = 0.0f; rot[3] = 1.0f;
                        auto* pos = reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotPosDelta);
                        pos[0] = 0.0f; pos[1] = 0.0f; pos[2] = 0.0f; pos[3] = 0.0f;
                        *reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotEvalFrame) = 0.0f;
                        *reinterpret_cast<volatile float*>(slot + addr::kOffAnimSlotNextFrame) = 0.0f;
                        ++inactiveReset;
                    }
                }
            }
        }
        if (outInactiveResetCount)  *outInactiveResetCount  = inactiveReset;
        if (outInactiveNzOverCount) *outInactiveNzOverCount = inactiveNzOv;
        if (outActiveNzOverCount)   *outActiveNzOverCount   = activeNzOv;
        if (outMaxOverFrame)        *outMaxOverFrame        = maxOver;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void FlushCmdCtrlAndCameraSEH(std::uintptr_t exeBase,
                              std::uintptr_t uPlayer,
                              std::uintptr_t cmdCtrl,
                              std::uintptr_t camUnit,
                              float          dtSec                      = kFixedDeltaSec,
                              bool* outWallProbeReset           = nullptr,
                              bool* outCamSpringReset           = nullptr,
                              bool* outCamDtRingReset           = nullptr,
                              bool* outCamShoulderReset         = nullptr,
                              bool* outEmoteReset               = nullptr,
                              bool* outCamLerpReset             = nullptr,
                              bool* outHmProxReset              = nullptr,
                              std::uint32_t* outPurgedCollNodes = nullptr,
                              bool* outLookAtReset              = nullptr,
                              std::uint32_t* outLookAtJoints    = nullptr,
                              bool* outPlLookAtCtrlReset        = nullptr,
                              bool* outUbaReset                 = nullptr,
                              std::uint32_t* outUbaJoints       = nullptr,
                              bool* outPendulumReset            = nullptr,
                              std::uint32_t* outActBlendReset   = nullptr,
                              std::uint32_t* outAnimSlotsReset  = nullptr,
                              std::uint32_t* outAnimNzOver      = nullptr,
                              std::uint32_t* outAnimActNzOver   = nullptr,
                              float* outAnimMaxOver             = nullptr) noexcept {
    bool wpReset = false;
    bool spReset = false;
    bool dtReset = false;
    bool shReset = false;
    bool emReset = false;
    bool clReset = false;
    bool hpReset = false;
    std::uint32_t purgedCollNodes = 0U;
    bool laReset = false;
    std::uint32_t laJoints = 0U;
    bool plcReset = false;
    bool ubaReset = false;
    std::uint32_t ubaJoints = 0U;
    bool pendReset = false;
    std::uint32_t actBlendReset = 0U;
    std::uint32_t animSlotsReset = 0U;
    std::uint32_t animNzOver     = 0U;
    std::uint32_t animActNzOver  = 0U;
    float         animMaxOver    = 0.0f;
    __try {
        SuppressLiveMouseAndKbCamSEH(exeBase, true);
        if (IsUserPtr(uPlayer)) {
            ZeroHumanControllerMouseDeltasSEH(uPlayer);
        }
        if (IsUserPtr(cmdCtrl)) {
            *reinterpret_cast<volatile std::uint64_t*>(cmdCtrl + addr::kOffCmdCtrlButtons) = 0ULL;
            *reinterpret_cast<volatile float*>(cmdCtrl + addr::kOffCmdCtrlStickLX)         = 0.0f;
            *reinterpret_cast<volatile float*>(cmdCtrl + addr::kOffCmdCtrlStickLY)         = 0.0f;
            *reinterpret_cast<volatile float*>(cmdCtrl + addr::kOffCmdCtrlStickRX)         = 0.0f;
            *reinterpret_cast<volatile float*>(cmdCtrl + addr::kOffCmdCtrlStickRY)         = 0.0f;
            *reinterpret_cast<volatile std::uint8_t*>(cmdCtrl + addr::kOffCmdCtrlResetRel) = 1U;
        }
        if (IsUserPtr(camUnit)) {
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamInputPitch)           = 0.0f;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamInputYaw)             = 0.0f;
            *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamPadInputFlag0) = 0U;
            *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamPadInputFlag1) = 0U;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamPadPitch)             = 0.0f;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamPadYaw)               = 0.0f;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamPadSmoothPitch)       = 0.0f;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamPadSmoothYaw)         = 0.0f;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamPadVelPitch)          = 0.0f;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamPadVelYaw)            = 0.0f;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    // Isolated SEH resets for side-wall raycast probe, auto-framing spring damper (#124),
    // 50-frame camera dt ring, horizontal shoulder-lead IIR, player emoteId (#176/#183),
    // camera smooth/eye transition lerp anchors + world/proximity offsets (#228/#229),
    // cached inactive lazy attack collision nodes across QuickReset (#268/#269),
    // persistent skeleton constraint IIR / look-at / pendulum state, and persistent
    // 14-weapon 4-way blend-walk action objects across quests on reused `uPlayer` (#114)!
    wpReset         = ResetHumanControllerWallProbeSEH(uPlayer);
    spReset         = ResetCameraAutoFramingSpringSEH(camUnit);
    dtReset         = ResetCameraDtRingSEH(camUnit, dtSec);
    shReset         = ResetCameraShoulderOffsetSEH(camUnit);
    emReset         = ResetPlayerEmoteIdSEH(uPlayer);
    clReset         = ResetCameraLerpAndOffsetsSEH(camUnit);
    hpReset         = ResetHumanControllerProxOffsetSEH(uPlayer);
    purgedCollNodes = PurgeLazyWeaponAndPlayerCollNodesSEH(uPlayer);
    laReset         = ResetPlayerLookAtSEH(uPlayer, &laJoints);
    plcReset        = ResetPlayerLookAtCtrlSEH(uPlayer);
    ubaReset        = ResetPlayerUpperBodyAdjustSEH(uPlayer, &ubaJoints);
    pendReset       = ResetPlayerPendulumSEH(uPlayer);
    (void)ResetPlayerPersistentBlendWalkActionsSEH(exeBase, uPlayer, &actBlendReset);
    (void)ResetPlayerInactiveAnimSlotsSEH(exeBase, uPlayer, &animSlotsReset, &animNzOver, &animActNzOver, &animMaxOver);
    if (outWallProbeReset)    *outWallProbeReset    = wpReset;
    if (outCamSpringReset)    *outCamSpringReset    = spReset;
    if (outCamDtRingReset)    *outCamDtRingReset    = dtReset;
    if (outCamShoulderReset)  *outCamShoulderReset  = shReset;
    if (outEmoteReset)        *outEmoteReset        = emReset;
    if (outCamLerpReset)      *outCamLerpReset      = clReset;
    if (outHmProxReset)       *outHmProxReset       = hpReset;
    if (outPurgedCollNodes)   *outPurgedCollNodes   = purgedCollNodes;
    if (outLookAtReset)       *outLookAtReset       = laReset;
    if (outLookAtJoints)      *outLookAtJoints      = laJoints;
    if (outPlLookAtCtrlReset) *outPlLookAtCtrlReset = plcReset;
    if (outUbaReset)          *outUbaReset          = ubaReset;
    if (outUbaJoints)         *outUbaJoints         = ubaJoints;
    if (outPendulumReset)     *outPendulumReset     = pendReset;
    if (outActBlendReset)     *outActBlendReset     = actBlendReset;
    if (outAnimSlotsReset)    *outAnimSlotsReset    = animSlotsReset;
    if (outAnimNzOver)        *outAnimNzOver        = animNzOver;
    if (outAnimActNzOver)     *outAnimActNzOver     = animActNzOver;
    if (outAnimMaxOver)       *outAnimMaxOver       = animMaxOver;
}

void ApplyCameraPreOrigSEH(std::uintptr_t exeBase, std::uintptr_t camUnit, const TasFrame& frame) noexcept {
    if (!IsUserPtr(camUnit)) return;
    __try {
        SuppressLiveMouseAndKbCamSEH(exeBase, false);
        // Do NOT zero +0xA78/+0xA7C/+0xA90/+0xA94 per frame (#214/#215): those fields come strictly
        // from injected cmdCtrl / deterministic recoil and feed uMhCamera::collectInputs -> +0xAA0/+0xAA4
        // -> shoulder-lead IIR (+0xF74); +0xA10=1 still unconditionally force-syncs camPitch/Yaw/Quat.
        if (frame.hasCamOverride != 0U && std::isfinite(frame.camPitch) && std::isfinite(frame.camYaw)) {
            *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamAutoTerrainPitch) = 0U;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamForcePitch)              = frame.camPitch;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamForceYaw)                = frame.camYaw;
            *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamForceReq)         = 1U;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool CaptureCameraPostOrigSEH(std::uintptr_t camUnit, TasFrame& ioFrame) noexcept {
    if (!IsUserPtr(camUnit)) return false;
    __try {
        const float pitch = *reinterpret_cast<const float*>(camUnit + addr::kOffCamPitch);
        const float yaw   = *reinterpret_cast<const float*>(camUnit + addr::kOffCamYaw);
        if (!std::isfinite(pitch) || !std::isfinite(yaw)) return false;
        ioFrame.camPitch       = pitch;
        ioFrame.camYaw         = yaw;
        ioFrame.hasCamOverride = 1U;
        ioFrame.flags         |= kTasFrameFlagHasCam;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool CheckPlayerControllableSEH(std::uintptr_t exeBase,
                                std::uintptr_t exeEnd,
                                std::uintptr_t uPlayer,
                                std::uintptr_t cmdCtrl) noexcept {
    if (!exeBase || !IsUserPtr(uPlayer) || !IsUserPtr(cmdCtrl)) return false;
    __try {
        const std::uintptr_t owner = *reinterpret_cast<const std::uintptr_t*>(cmdCtrl + addr::kOffCmdCtrlOwner);
        if (owner != uPlayer) return false;

        // Check game/cutscene input lock on sMhPad (+0xE78)
        const std::uintptr_t pad = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhPadPtr);
        if (IsUserPtr(pad)) {
            const std::uint32_t gameLock = *reinterpret_cast<const std::uint32_t*>(pad + addr::kOffSMhPadGameLockA);
            if ((gameLock & 1U) != 0U) return false;
        }

        // Fast-path check matching 0x141230010 (`cmp byte ptr [uPlayer + 0xE44C], 0 -> return 1`)
        const std::uint8_t restrictFlag = *reinterpret_cast<const std::uint8_t*>(
            uPlayer + addr::kOffPlCommandRestrictFlag);
        if (restrictFlag == 0U) return true;

        // Fallback to native `cPlayerCommandController::isCommandAllowedA(cmdCtrl, 0)`
        const std::uintptr_t fnAddr = exeBase + addr::kRvaIsCommandAllowedA;
        if (fnAddr >= exeBase && fnAddr < exeEnd) {
            const auto fn = reinterpret_cast<IsCommandAllowedFn>(fnAddr);
            return fn(cmdCtrl, 0) != 0U;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool TryReadArenaShortcutPageSEH(std::uintptr_t sUserData, std::uint32_t& outPage) noexcept {
    outPage = 0U;
    if (!IsUserPtr(sUserData)) return false;
    __try {
        const std::uint32_t pg = *reinterpret_cast<const std::uint32_t*>(
            sUserData + addr::kOffSUserDataArenaShortcutPage);
        outPage = (pg < 4U) ? pg : 0U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outPage = 0U;
        return false;
    }
}

bool TryWriteArenaShortcutPageSEH(std::uintptr_t sUserData, std::uint32_t page) noexcept {
    if (!IsUserPtr(sUserData)) return false;
    const std::uint32_t clamped = (page < 4U) ? page : 0U;
    __try {
        *reinterpret_cast<volatile std::uint32_t*>(
            sUserData + addr::kOffSUserDataArenaShortcutPage) = clamped;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadShortcutPageSEH(std::uintptr_t exeBase,
                         std::uintptr_t exeEnd,
                         std::uint32_t& outPage,
                         std::uint32_t* outArenaPage = nullptr,
                         bool*          outHasArena  = nullptr) noexcept {
    outPage = 0U;
    if (outArenaPage) *outArenaPage = 0U;
    if (outHasArena) *outHasArena = false;
    if (!exeBase || (exeBase + addr::kRvaSUserDataPtr + 8U) > exeEnd) return false;
    std::uintptr_t ud = 0U;
    bool okMain = false;
    __try {
        ud = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSUserDataPtr);
        if (!IsUserPtr(ud)) return false;
        const std::int32_t slotIdx = *reinterpret_cast<const std::int32_t*>(ud + addr::kOffUserDataSlotIdx);
        if (slotIdx < 0 || slotIdx >= 3) return false;
        const std::uintptr_t saveBase = *reinterpret_cast<const std::uintptr_t*>(ud + addr::kOffUserDataSaveArray);
        if (!IsUserPtr(saveBase)) return false;
        const std::uintptr_t activeSave =
            saveBase + static_cast<std::size_t>(slotIdx) * addr::kSaveSlotStride;
        const std::uint32_t pg = *reinterpret_cast<const std::uint32_t*>(activeSave + addr::kOffSaveShortcutPage);
        outPage = (pg < 4U) ? pg : 0U;
        okMain = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outPage = 0U;
        return false;
    }
    if (okMain && outArenaPage && outHasArena) {
        std::uint32_t arenaPg = 0U;
        if (TryReadArenaShortcutPageSEH(ud, arenaPg)) {
            *outArenaPage = arenaPg;
            *outHasArena  = true;
        }
    }
    return okMain;
}

bool WriteShortcutPageSEH(std::uintptr_t exeBase,
                          std::uintptr_t exeEnd,
                          std::uint32_t  page,
                          bool           writeArena = true,
                          std::uint32_t  arenaPage  = 0xFFFFFFFFU) noexcept {
    if (!exeBase || (exeBase + addr::kRvaSUserDataPtr + 8U) > exeEnd) return false;
    const std::uint32_t clamped = (page < 4U) ? page : 0U;
    std::uintptr_t ud = 0U;
    bool okMain = false;
    __try {
        ud = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSUserDataPtr);
        if (!IsUserPtr(ud)) return false;
        const std::int32_t slotIdx = *reinterpret_cast<const std::int32_t*>(ud + addr::kOffUserDataSlotIdx);
        if (slotIdx < 0 || slotIdx >= 3) return false;
        const std::uintptr_t saveBase = *reinterpret_cast<const std::uintptr_t*>(ud + addr::kOffUserDataSaveArray);
        if (!IsUserPtr(saveBase)) return false;
        const std::uintptr_t activeSave =
            saveBase + static_cast<std::size_t>(slotIdx) * addr::kSaveSlotStride;
        *reinterpret_cast<volatile std::uint32_t*>(activeSave + addr::kOffSaveShortcutPage) = clamped;
        okMain = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (okMain && writeArena) {
        const std::uint32_t targetArena = (arenaPage < 4U) ? arenaPage : clamped;
        (void)TryWriteArenaShortcutPageSEH(ud, targetArena);
    }
    return okMain;
}

bool ReadKbActiveDeviceSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint8_t& outDev) noexcept {
    outDev = 0U;
    if (!exeBase || (exeBase + addr::kRvaSMhKeyboardPtr + 8U) > exeEnd) return false;
    __try {
        const std::uintptr_t sKb = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhKeyboardPtr);
        if (!IsUserPtr(sKb)) return false;
        const std::uint8_t v = *reinterpret_cast<const std::uint8_t*>(sKb + addr::kOffKbActiveDeviceFlag);
        outDev = (v != 0U) ? 1U : 0U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outDev = 0U;
        return false;
    }
}

bool WriteKbActiveDeviceSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint8_t dev) noexcept {
    if (!exeBase || (exeBase + addr::kRvaSMhKeyboardPtr + 8U) > exeEnd) return false;
    __try {
        const std::uintptr_t sKb = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhKeyboardPtr);
        if (!IsUserPtr(sKb)) return false;
        *reinterpret_cast<volatile std::uint8_t*>(sKb + addr::kOffKbActiveDeviceFlag) = (dev != 0U) ? 1U : 0U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadQuestOutcomeSEH(std::uintptr_t exeBase,
                         std::uintptr_t exeEnd,
                         std::uint32_t& outState,
                         std::uint32_t& outStatus,
                         std::uint32_t& outEndResult,
                         std::uint32_t& outQuestId) noexcept {
    outState     = 0U;
    outStatus    = 0U;
    outEndResult = 0U;
    outQuestId   = 0U;
    if (!exeBase || (exeBase + addr::kRvaSQuestPtr + 8U) > exeEnd) return false;
    __try {
        const std::uintptr_t sq = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSQuestPtr);
        if (!IsUserPtr(sq)) return false;
        outState     = *reinterpret_cast<const std::uint32_t*>(sq + addr::kOffQuestState);
        outQuestId   = *reinterpret_cast<const std::uint32_t*>(sq + addr::kOffQuestId);
        outStatus    = *reinterpret_cast<const std::uint32_t*>(sq + addr::kOffQuestCategory);
        outEndResult = *reinterpret_cast<const std::uint32_t*>(sq + addr::kOffQuestEndResult);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool IsQuestClearOutcome(std::uint32_t qState, std::uint32_t qStatus, std::uint32_t qEndResult) noexcept {
    if (qState == addr::kQuestStateEndCountdown &&
        (qEndResult == addr::kQuestEndResultClear || qStatus == addr::kQuestStatusClear)) {
        return true;
    }
    return ((qState - 2U) <= 10U) && (qStatus == addr::kQuestStatusClear);
}

bool IsQuestFailOutcome(std::uint32_t qState, std::uint32_t qStatus, std::uint32_t qEndResult) noexcept {
    if (qState == addr::kQuestStateEndCountdown &&
        (qEndResult == addr::kQuestEndResultFail || qStatus == addr::kQuestStatusFail)) {
        return true;
    }
    return ((qState - 2U) <= 10U) && (qStatus == addr::kQuestStatusFail);
}

// Shared post-quest Clear/Fail/Reward/Settlement detector (#114/#126/#127):
// `sQuest+0x38` in `4..12` covers EndCountdown (4), post-countdown transition (5), and
// Reward/Settlement screen (7) while explicitly excluding Expedition / Guiding Lands (`0x0D` = 13)!
bool ReadQuestEndedStateSEH(std::uintptr_t exeBase,
                            std::uintptr_t exeEnd,
                            bool gotBiSt,
                            const BetterINQ_Status& biSt,
                            std::uint32_t* outQState = nullptr,
                            std::uint32_t* outQStatus = nullptr,
                            std::uint32_t* outQEndResult = nullptr,
                            std::uint32_t* outQRawId = nullptr) noexcept {
    std::uint32_t qState     = 0U;
    std::uint32_t qStatus    = 0U;
    std::uint32_t qEndResult = 0U;
    std::uint32_t qRawId     = 0U;
    const bool hasQuestMem = ReadQuestOutcomeSEH(exeBase, exeEnd, qState, qStatus, qEndResult, qRawId);
    if (outQState)     *outQState     = qState;
    if (outQStatus)    *outQStatus    = qStatus;
    if (outQEndResult) *outQEndResult = qEndResult;
    if (outQRawId)     *outQRawId     = qRawId;
    const bool nativeEnded = hasQuestMem &&
                             ((qState >= addr::kQuestStateEndCountdown && qState <= 12U) ||
                              IsQuestClearOutcome(qState, qStatus, qEndResult) ||
                              IsQuestFailOutcome(qState, qStatus, qEndResult));
    const bool biqEnded = gotBiSt && (biSt.stage == 4U || biSt.stage == 5U);
    return nativeEnded || biqEnded;
}

bool ReadIsVillageSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, bool& outIsVillage) noexcept {
    outIsVillage = false;
    if (!exeBase || (exeBase + addr::kRvaSMhAreaPtr + 8U) > exeEnd) return false;
    __try {
        const std::uintptr_t area = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhAreaPtr);
        if (!IsUserPtr(area)) return false;
        const std::uint8_t vil = *reinterpret_cast<const std::uint8_t*>(area + mhw1523::kOffAreaIsVillage);
        outIsVillage = (vil != 0U);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outIsVillage = false;
        return false;
    }
}

struct QuestMultiplayerState {
    bool          hasNetwork         = false;
    bool          questSessionOnline = false;
    bool          isGuest            = false;
    bool          isVillage          = false;
    std::uint32_t questMemberCount   = 0U;
    std::uint32_t hostIdx            = 0xFFFFFFFFU;
    std::uint32_t selfIdx            = 0xFFFFFFFFU;
    std::uint32_t aliveQuestPlayers  = 0U;
    std::uint32_t localQuestPlayers  = 0U;
    std::uint32_t remoteQuestPlayers = 0U;
    bool          isMultiplayer      = false;
};

bool ReadQuestMultiplayerStateSEH(std::uintptr_t exeBase,
                                  std::uintptr_t exeEnd,
                                  bool inQuest,
                                  QuestMultiplayerState& out,
                                  bool allowPlayerUnitScan = true) noexcept {
    out = QuestMultiplayerState{};
    if (!exeBase || exeEnd <= exeBase) return false;
    (void)ReadIsVillageSEH(exeBase, exeEnd, out.isVillage);
    __try {
        // Signal 1: sNetwork Session 0 (+0x258 = 4P Quest Session ONLY; NEVER +0x260 16P Hub Lobby!)
        if ((exeBase + addr::kRvaSNetworkPtr + 8U) <= exeEnd) {
            const std::uintptr_t sNet = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSNetworkPtr);
            if (IsUserPtr(sNet)) {
                out.hasNetwork = true;
                const std::uintptr_t qWrap = *reinterpret_cast<const std::uintptr_t*>(sNet + addr::kOffNetworkQuestSession);
                if (IsUserPtr(qWrap)) {
                    const std::uintptr_t qDb = *reinterpret_cast<const std::uintptr_t*>(qWrap + addr::kOffSessionWrapperDb);
                    if (IsUserPtr(qDb)) {
                        const std::uint8_t flags = *reinterpret_cast<const std::uint8_t*>(qDb + addr::kOffSessionDbOnlineFlags);
                        if ((flags & 1U) != 0U) {
                            out.questSessionOnline = true;
                            const std::uint32_t memCnt  = *reinterpret_cast<const std::uint32_t*>(qDb + addr::kOffSessionDbMemberCount);
                            const std::uint32_t hostIdx = *reinterpret_cast<const std::uint32_t*>(qDb + addr::kOffSessionDbHostIdx);
                            const std::uint32_t selfIdx = *reinterpret_cast<const std::uint32_t*>(qDb + addr::kOffSessionDbSelfIdx);
                            out.questMemberCount = memCnt;
                            out.hostIdx          = hostIdx;
                            out.selfIdx          = selfIdx;
                            if (memCnt >= 1U && hostIdx <= 15U && selfIdx <= 15U && hostIdx != selfIdx) {
                                out.isGuest = true;
                            }
                            if ((memCnt > 1U && memCnt <= 16U) || out.isGuest) {
                                out.isMultiplayer = true;
                            }
                        }
                    }
                }
            }
        }

        // Signal 2 (quest map ONLY: `allowPlayerUnitScan && inQuest && !isVillage`):
        // live remote human uPlayer* units in sPlayer+0xAE48.
        // 1) MUST skip while `isVillage == true` (Gathering Hub holds up to 16 Hub players in sPlayer+0xAE48)
        //    and while `allowPlayerUnitScan == false` (WaitingControl loading transition).
        // 2) MUST require `aliveQuestPlayers > 1U && localQuestPlayers > 0U && remoteQuestPlayers > 0U`:
        //    on quests with an opening CG (e.g. Q66845 Fatalis), right after `Auto-skipped opening quest CG`,
        //    the newly spawned solo local uPlayer appears in sPlayer+0xAE48 for ~1-2 frames (~29ms) BEFORE
        //    `0x1411A2860` runs its first tick to call `uHuman::setSpecialFlag(uPlayer, 0)` (setting bit 0 of
        //    `uPlayer+0x8938`). Without requiring a live local player AND >=2 total alive players, that sole
        //    uninitialized local uPlayer (`alive=1, local=0, remote=1`) falsely tripped multiplayer detection!
        if (allowPlayerUnitScan && inQuest && !out.isVillage && (exeBase + addr::kRvaSPlayerPtr + 8U) <= exeEnd) {
            const std::uintptr_t sPl = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSPlayerPtr);
            if (IsUserPtr(sPl)) {
                std::uint32_t cnt = *reinterpret_cast<const std::uint32_t*>(sPl + addr::kOffSPlayerGlobalCnt);
                if (cnt > 4U) cnt = 4U;
                for (std::uint32_t i = 0U; i < cnt; ++i) {
                    const std::uintptr_t up = *reinterpret_cast<const std::uintptr_t*>(
                        sPl + addr::kOffSPlayerGlobalArr + static_cast<std::size_t>(i) * 8U);
                    if (!IsUserPtr(up)) continue;
                    const std::uint32_t alive = *reinterpret_cast<const std::uint32_t*>(up + addr::kOffUnitAliveFlags);
                    if ((alive & 0x0EU) == 0U) continue;
                    ++out.aliveQuestPlayers;
                    const std::uint8_t plFlags = *reinterpret_cast<const std::uint8_t*>(up + addr::kOffPlMainFlags);
                    if ((plFlags & 1U) != 0U) {
                        ++out.localQuestPlayers;
                    } else {
                        ++out.remoteQuestPlayers;
                    }
                }
                if (out.aliveQuestPlayers > 1U && out.localQuestPlayers > 0U && out.remoteQuestPlayers > 0U) {
                    out.isMultiplayer = true;
                }
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::uint64_t GenerateFallbackRandomSeed64() noexcept {
    static std::atomic<std::uint64_t> s_seq{ 0x9E3779B97F4A7C15ULL };
    LARGE_INTEGER qpc{};
    ::QueryPerformanceCounter(&qpc);
    std::uint64_t x = static_cast<std::uint64_t>(qpc.QuadPart);
    x ^= static_cast<std::uint64_t>(::GetTickCount64()) << 17U;
    x ^= (static_cast<std::uint64_t>(::GetCurrentProcessId()) << 32U) ^
         static_cast<std::uint64_t>(::GetCurrentThreadId());
    x += s_seq.fetch_add(0x9E3779B97F4A7C15ULL, std::memory_order_relaxed);
    // SplitMix64 avalanche
    x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27U)) * 0x94D049BB133111EBULL;
    x = x ^ (x >> 31U);
    return (x != 0ULL) ? x : 0xD1B54A32D192ED03ULL;
}

bool IsAutoCleanTapeName(const std::string& cleanName) noexcept {
    return cleanName.size() > 5U && cleanName.compare(0U, 5U, "auto/") == 0;
}

std::string BuildTapeBasePathFromClean(const std::string& tasDir, const std::string& cleanName) {
    if (IsAutoCleanTapeName(cleanName)) {
        return tasDir + "\\auto\\" + cleanName.substr(5U);
    }
    return tasDir + "\\" + cleanName;
}

std::string FlattenBackupPrefix(const std::string& cleanName) {
    std::string flat = cleanName;
    for (char& c : flat) {
        if (c == '/' || c == '\\') c = '_';
    }
    return flat;
}

void MakeDirectoryRecursiveA(const std::string& path) {
    if (path.empty()) return;
    std::string cur;
    cur.reserve(path.size());
    for (std::size_t i = 0U; i < path.size(); ++i) {
        const char c = path[i];
        cur.push_back(c);
        if ((c == '\\' || c == '/') && cur.size() > 1U) {
            if (cur.size() == 3U && cur[1] == ':') continue;
            if (cur == "\\\\") continue;
            ::CreateDirectoryA(cur.c_str(), nullptr);
        }
    }
    ::CreateDirectoryA(cur.c_str(), nullptr);
}

void EnsureTapeParentDirA(const std::string& tasDir, const std::string& cleanName) {
    MakeDirectoryRecursiveA(tasDir);
    if (IsAutoCleanTapeName(cleanName)) {
        MakeDirectoryRecursiveA(tasDir + "\\auto");
    }
}

bool FileExistsNonEmptyA(const std::string& path) noexcept {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!::GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &fad)) return false;
    if ((fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) return false;
    return (fad.nFileSizeHigh != 0U) || (fad.nFileSizeLow != 0U);
}

bool IsBackupTimestampSuffix(const std::string& stem, const std::string& cleanName) noexcept {
    // Expects `<cleanName>_YYYYMMDD_HHMMSS` optionally followed by `_<digits>`
    const std::size_t prefLen = cleanName.size() + 1U;
    if (stem.size() < prefLen + 15U) return false;
    if (stem.compare(0U, cleanName.size(), cleanName) != 0 || stem[cleanName.size()] != '_') return false;
    auto isDig = [](char c) noexcept { return c >= '0' && c <= '9'; };
    for (std::size_t i = 0U; i < 8U; ++i) {
        if (!isDig(stem[prefLen + i])) return false;
    }
    if (stem[prefLen + 8U] != '_') return false;
    for (std::size_t i = 0U; i < 6U; ++i) {
        if (!isDig(stem[prefLen + 9U + i])) return false;
    }
    if (stem.size() > prefLen + 15U) {
        if (stem[prefLen + 15U] != '_') return false;
        if (stem.size() == prefLen + 16U) return false;
        for (std::size_t i = prefLen + 16U; i < stem.size(); ++i) {
            if (!isDig(stem[i])) return false;
        }
    }
    return true;
}

// Archives any existing `<cleanName>.mtas` / `<cleanName>.fp.bin` into `<tasDir>\backups\`
// before an overwrite, retaining the newest `kMaxBackupsPerTape` snapshots per tape.
bool BackupExistingTapeFilesA(const std::string& tasDir,
                              const std::string& cleanName,
                              bool backupMtas,
                              bool backupFp,
                              std::string* outBackupStem = nullptr) noexcept {
    constexpr std::size_t kMaxBackupsPerTape = 20U;
    if (outBackupStem) outBackupStem->clear();
    if (tasDir.empty() || cleanName.empty()) return false;
    try {
        const std::string basePath = BuildTapeBasePathFromClean(tasDir, cleanName);
        const std::string mtasPath = basePath + ".mtas";
        const std::string fpPath   = basePath + ".fp.bin";
        const bool hasMtas = backupMtas && FileExistsNonEmptyA(mtasPath);
        const bool hasFp   = backupFp   && FileExistsNonEmptyA(fpPath);
        if (!hasMtas && !hasFp) return false;

        const std::string bkDir = tasDir + "\\backups";
        MakeDirectoryRecursiveA(bkDir);
        const std::string bkPrefix = FlattenBackupPrefix(cleanName);

        SYSTEMTIME st{};
        ::GetLocalTime(&st);
        char tsBuf[32]{};
        std::snprintf(tsBuf, sizeof(tsBuf), "%04u%02u%02u_%02u%02u%02u",
                      static_cast<unsigned>(st.wYear), static_cast<unsigned>(st.wMonth),
                      static_cast<unsigned>(st.wDay), static_cast<unsigned>(st.wHour),
                      static_cast<unsigned>(st.wMinute), static_cast<unsigned>(st.wSecond));

        std::string bkStem = bkPrefix + "_" + tsBuf;
        for (int suffix = 1; suffix <= 99; ++suffix) {
            const std::string candMtas = bkDir + "\\" + bkStem + ".mtas";
            const std::string candFp   = bkDir + "\\" + bkStem + ".fp.bin";
            if (::GetFileAttributesA(candMtas.c_str()) == INVALID_FILE_ATTRIBUTES &&
                ::GetFileAttributesA(candFp.c_str()) == INVALID_FILE_ATTRIBUTES) {
                break;
            }
            char sbuf[16]{};
            std::snprintf(sbuf, sizeof(sbuf), "_%02d", suffix);
            bkStem = bkPrefix + "_" + tsBuf + sbuf;
        }

        bool copiedAny = false;
        if (hasMtas) {
            if (::CopyFileA(mtasPath.c_str(), (bkDir + "\\" + bkStem + ".mtas").c_str(), FALSE) != 0) {
                copiedAny = true;
            }
        }
        if (hasFp) {
            if (::CopyFileA(fpPath.c_str(), (bkDir + "\\" + bkStem + ".fp.bin").c_str(), FALSE) != 0) {
                copiedAny = true;
            }
        }
        if (!copiedAny) return false;
        if (outBackupStem) *outBackupStem = bkStem;

        // Rolling prune: keep newest kMaxBackupsPerTape backups for this exact `bkPrefix`
        std::vector<std::string> stems;
        const std::string pattern = bkDir + "\\" + bkPrefix + "_*.mtas";
        WIN32_FIND_DATAA fd{};
        HANDLE hFind = ::FindFirstFileA(pattern.c_str(), &fd);
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) continue;
                std::string fn(fd.cFileName);
                if (fn.size() > 5U) {
                    const std::string stem = fn.substr(0U, fn.size() - 5U);
                    if (IsBackupTimestampSuffix(stem, bkPrefix)) {
                        stems.push_back(stem);
                    }
                }
            } while (::FindNextFileA(hFind, &fd) != 0);
            ::FindClose(hFind);
        }
        for (std::size_t i = 1U; i < stems.size(); ++i) {
            std::string key = std::move(stems[i]);
            std::size_t j = i;
            while (j > 0U && stems[j - 1U] > key) {
                stems[j] = std::move(stems[j - 1U]);
                --j;
            }
            stems[j] = std::move(key);
        }
        if (stems.size() > kMaxBackupsPerTape) {
            const std::size_t toDel = stems.size() - kMaxBackupsPerTape;
            for (std::size_t i = 0U; i < toDel; ++i) {
                ::DeleteFileA((bkDir + "\\" + stems[i] + ".mtas").c_str());
                ::DeleteFileA((bkDir + "\\" + stems[i] + ".fp.bin").c_str());
            }
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool IsReservedWin32DeviceName(const std::string& name) noexcept {
    const std::size_t dot     = name.find('.');
    const std::size_t stemLen = (dot == std::string::npos) ? name.size() : dot;
    if (stemLen < 3U || stemLen > 4U) return false;
    char upper[5]{};
    for (std::size_t i = 0U; i < stemLen; ++i) {
        unsigned char ch = static_cast<unsigned char>(name[i]);
        if (ch >= 'a' && ch <= 'z') ch = static_cast<unsigned char>(ch - 32U);
        upper[i] = static_cast<char>(ch);
    }
    if (stemLen == 3U) {
        return std::strcmp(upper, "CON") == 0 ||
               std::strcmp(upper, "PRN") == 0 ||
               std::strcmp(upper, "AUX") == 0 ||
               std::strcmp(upper, "NUL") == 0;
    }
    const bool isCom = (upper[0] == 'C' && upper[1] == 'O' && upper[2] == 'M');
    const bool isLpt = (upper[0] == 'L' && upper[1] == 'P' && upper[2] == 'T');
    return (isCom || isLpt) && (upper[3] >= '1' && upper[3] <= '9');
}

std::string SanitizeTapeNameImpl(const char* raw) {
    if (!raw || raw[0] == '\0') return "default";
    // Allow ONLY exact leading `auto/` or `auto\` virtual prefix (zero nested subdirs or `..` traversal!).
    bool isAuto = false;
    const char* p = raw;
    if ((p[0] == 'a' || p[0] == 'A') &&
        (p[1] == 'u' || p[1] == 'U') &&
        (p[2] == 't' || p[2] == 'T') &&
        (p[3] == 'o' || p[3] == 'O') &&
        (p[4] == '/' || p[4] == '\\')) {
        isAuto = true;
        p += 5;
    }

    std::string out;
    for (; *p != '\0'; ++p) {
        const unsigned char c = static_cast<unsigned char>(*p);
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.') {
            out.push_back(static_cast<char>(c));
        }
    }
    // Strip trailing ".mtas" case-insensitively BEFORE dot/traversal trimming & BEFORE length cap (P1-10)
    while (out.size() >= 5U) {
        const std::size_t n = out.size();
        if (out[n - 5U] == '.' &&
            (out[n - 4U] == 'm' || out[n - 4U] == 'M') &&
            (out[n - 3U] == 't' || out[n - 3U] == 'T') &&
            (out[n - 2U] == 'a' || out[n - 2U] == 'A') &&
            (out[n - 1U] == 's' || out[n - 1U] == 'S')) {
            out.resize(n - 5U);
        } else {
            break;
        }
    }
    // Trim leading/trailing dots & spaces
    std::size_t first = 0U;
    while (first < out.size() && (out[first] == '.' || out[first] == ' ')) ++first;
    std::size_t last = out.size();
    while (last > first && (out[last - 1U] == '.' || out[last - 1U] == ' ')) --last;
    out = out.substr(first, last - first);

    // Keep `"auto/" + stem` <= 63 chars so it ALWAYS fits `char tapeName[64]` cleanly!
    const std::size_t maxStemLen = isAuto ? 58U : 64U;
    if (out.size() > maxStemLen) {
        out.resize(maxStemLen);
        while (!out.empty() && (out.back() == '.' || out.back() == ' ')) {
            out.pop_back();
        }
    }
    if (out.empty() || out == "." || out == "..") return "default";
    if (IsReservedWin32DeviceName(out)) {
        out = "tape_" + out;
        if (out.size() > maxStemLen) out.resize(maxStemLen);
    }
    return isAuto ? ("auto/" + out) : out;
}

bool ContainsAsciiICase(const std::string& haystack, const char* needle) noexcept {
    if (!needle || needle[0] == '\0') return false;
    const std::size_t nLen = std::strlen(needle);
    if (haystack.size() < nLen) return false;
    for (std::size_t i = 0U; i + nLen <= haystack.size(); ++i) {
        bool match = true;
        for (std::size_t j = 0U; j < nLen; ++j) {
            unsigned char a = static_cast<unsigned char>(haystack[i + j]);
            unsigned char b = static_cast<unsigned char>(needle[j]);
            if (a >= 'A' && a <= 'Z') a = static_cast<unsigned char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<unsigned char>(b - 'A' + 'a');
            if (a != b) { match = false; break; }
        }
        if (match) return true;
    }
    return false;
}

// Extracts `YYYYMMDD_HHMMSS` timestamp from `Q<id>_YYYYMMDD_HHMMSS_<tag>_<N>F[_NN]` for cross-quest chronological sorting.
std::string ExtractAutoRecTimestampKey(const std::string& stem) {
    auto isDig = [](char c) noexcept { return c >= '0' && c <= '9'; };
    for (std::size_t i = 0U; i + 15U <= stem.size(); ++i) {
        bool ok = true;
        for (std::size_t j = 0U; j < 8U; ++j) {
            if (!isDig(stem[i + j])) { ok = false; break; }
        }
        if (!ok || stem[i + 8U] != '_') continue;
        for (std::size_t j = 0U; j < 6U; ++j) {
            if (!isDig(stem[i + 9U + j])) { ok = false; break; }
        }
        if (ok) {
            // Append trailing collision suffix (e.g. `_01`) if present at end of stem
            std::string key = stem.substr(i, 15U);
            if (stem.size() >= 3U && stem[stem.size() - 3U] == '_' &&
                isDig(stem[stem.size() - 2U]) && isDig(stem[stem.size() - 1U])) {
                key += stem.substr(stem.size() - 3U);
            } else {
                key += "_00";
            }
            key += "|";
            key += stem;
            return key;
        }
    }
    return "00000000_000000_00|" + stem;
}

// Rolling prune for `<tasDir>\auto\`: NEVER deletes `_clear_` tapes; keeps newest `maxResets` non-clear tapes.
std::uint32_t PruneAutoRecTapesA(const std::string& tasDir, std::uint32_t maxResets) noexcept {
    if (tasDir.empty()) return 0U;
    if (maxResets < TasEngine::kMinAutoRecMaxResets) maxResets = TasEngine::kMinAutoRecMaxResets;
    std::uint32_t deleted = 0U;
    try {
        const std::string autoDir = tasDir + "\\auto";
        const std::string pattern = autoDir + "\\*.mtas";
        struct AutoEntry {
            std::string stem;
            std::string sortKey;
            std::uint64_t writeTime = 0ULL;
        };
        std::vector<AutoEntry> nonClear;
        WIN32_FIND_DATAA fd{};
        HANDLE hFind = ::FindFirstFileA(pattern.c_str(), &fd);
        if (hFind == INVALID_HANDLE_VALUE) return 0U;
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) continue;
            std::string fn(fd.cFileName);
            if (fn.size() <= 5U) continue;
            const std::string stem = fn.substr(0U, fn.size() - 5U);
            // `_clear_` runs are ALWAYS preserved forever!
            if (ContainsAsciiICase(stem, "_clear_")) continue;
            AutoEntry e{};
            e.stem      = stem;
            e.sortKey   = ExtractAutoRecTimestampKey(stem);
            e.writeTime = (static_cast<std::uint64_t>(fd.ftLastWriteTime.dwHighDateTime) << 32U) |
                          static_cast<std::uint64_t>(fd.ftLastWriteTime.dwLowDateTime);
            nonClear.push_back(std::move(e));
        } while (::FindNextFileA(hFind, &fd) != 0);
        ::FindClose(hFind);

        if (nonClear.size() <= static_cast<std::size_t>(maxResets)) return 0U;
        std::sort(nonClear.begin(), nonClear.end(), [](const AutoEntry& a, const AutoEntry& b) {
            if (a.sortKey != b.sortKey) return a.sortKey < b.sortKey;
            return a.writeTime < b.writeTime;
        });
        const std::size_t toDel = nonClear.size() - static_cast<std::size_t>(maxResets);
        for (std::size_t i = 0U; i < toDel; ++i) {
            const std::string base = autoDir + "\\" + nonClear[i].stem;
            if (::DeleteFileA((base + ".mtas").c_str()) != 0) {
                ++deleted;
            }
            ::DeleteFileA((base + ".fp.bin").c_str());
        }
    } catch (...) {
    }
    return deleted;
}

bool ParseIniDecU32(const std::string& val, std::uint32_t& out) noexcept {
    if (val.empty()) return false;
    if (val[0] == '-' || val[0] == '+' || val[0] == ' ' || val[0] == '\t') return false;
    errno = 0;
    char* end = nullptr;
    const unsigned long v = std::strtoul(val.c_str(), &end, 10);
    if (errno == ERANGE || !end || end == val.c_str() || *end != '\0' || v > 0xFFFFFFFFUL) {
        return false;
    }
    out = static_cast<std::uint32_t>(v);
    return true;
}

bool WriteTextFileAtomic(const std::string& finalPath, const std::string& text) noexcept {
    if (finalPath.empty()) return false;
    try {
        static std::atomic<std::uint32_t> s_tmpSeq{ 0U };
        const std::uint32_t tid = static_cast<std::uint32_t>(::GetCurrentThreadId());
        const std::uint32_t seq = s_tmpSeq.fetch_add(1U, std::memory_order_relaxed);
        char suffix[48]{};
        std::snprintf(suffix, sizeof(suffix), ".tmp.%u.%u", tid, seq);
        const std::string tmpPath = finalPath + suffix;

        auto writeFullAndClose = [&](FILE* fp) noexcept -> bool {
            const bool writeOk = text.empty() || (std::fwrite(text.data(), 1U, text.size(), fp) == text.size());
            const bool flushOk = (std::fflush(fp) == 0);
            const bool noErr   = (std::ferror(fp) == 0);
            const bool closeOk = (std::fclose(fp) == 0);
            return writeOk && flushOk && noErr && closeOk;
        };

        FILE* f = nullptr;
        if (fopen_s(&f, tmpPath.c_str(), "wb") != 0 || !f) {
            if (fopen_s(&f, finalPath.c_str(), "wb") != 0 || !f) {
                return false;
            }
            return writeFullAndClose(f);
        }

        if (!writeFullAndClose(f)) {
            ::DeleteFileA(tmpPath.c_str());
            return false;
        }

        if (!::MoveFileExA(tmpPath.c_str(), finalPath.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            FILE* dst = nullptr;
            if (fopen_s(&dst, finalPath.c_str(), "wb") == 0 && dst) {
                const bool ok = writeFullAndClose(dst);
                ::DeleteFileA(tmpPath.c_str());
                return ok;
            }
            ::DeleteFileA(tmpPath.c_str());
            return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool ReadTextFileSimple(const std::string& path, std::string& out) noexcept {
    out.clear();
    if (path.empty()) return false;
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) return false;
    if (_fseeki64(f, 0, SEEK_END) != 0) {
        std::fclose(f);
        return false;
    }
    const std::int64_t sz = _ftelli64(f);
    if (sz < 0 || sz > 1048576LL) {
        std::fclose(f);
        return false;
    }
    if (_fseeki64(f, 0, SEEK_SET) != 0) {
        std::fclose(f);
        return false;
    }
    if (sz > 0) {
        try {
            out.resize(static_cast<std::size_t>(sz));
            const std::size_t got = std::fread(&out[0], 1U, static_cast<std::size_t>(sz), f);
            if (std::ferror(f)) {
                std::fclose(f);
                out.clear();
                return false;
            }
            out.resize(got);
        } catch (...) {
            std::fclose(f);
            out.clear();
            return false;
        }
    }
    std::fclose(f);
    return true;
}

std::string TrimAscii(const std::string& s) {
    std::size_t b = 0U;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    std::size_t e = s.size();
    while (e > b && (s[e - 1U] == ' ' || s[e - 1U] == '\t' || s[e - 1U] == '\r' || s[e - 1U] == '\n')) --e;
    return s.substr(b, e - b);
}

bool StrIEqAscii(const std::string& a, const char* b) noexcept {
    if (!b) return false;
    const std::size_t n = std::strlen(b);
    if (a.size() != n) return false;
    for (std::size_t i = 0U; i < n; ++i) {
        unsigned char ca = static_cast<unsigned char>(a[i]);
        unsigned char cb = static_cast<unsigned char>(b[i]);
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca + 32U);
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb + 32U);
        if (ca != cb) return false;
    }
    return true;
}

bool ParseIniBoolVal(const std::string& val, bool defaultVal) noexcept {
    if (StrIEqAscii(val, "1") || StrIEqAscii(val, "true") || StrIEqAscii(val, "on") || StrIEqAscii(val, "yes")) {
        return true;
    }
    if (StrIEqAscii(val, "0") || StrIEqAscii(val, "false") || StrIEqAscii(val, "off") || StrIEqAscii(val, "no")) {
        return false;
    }
    return defaultVal;
}

bool ReadGuiOverlayBlockSEH(std::uintptr_t exeBase,
                            std::uintptr_t exeEnd,
                            std::uint8_t&  outBlocked) noexcept {
    outBlocked = 0U;
    if (!exeBase || (exeBase + addr::kRvaSMhGuiPtr + 8U) > exeEnd) return false;
    __try {
        const std::uintptr_t gui = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhGuiPtr);
        if (!IsUserPtr(gui)) return false;
        outBlocked = *reinterpret_cast<const std::uint8_t*>(gui + addr::kOffMhGuiOverlayBlock);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outBlocked = 0U;
        return false;
    }
}

bool CheckSkippableQuestCutsceneSEH(std::uintptr_t exeBase,
                                    std::uintptr_t exeEnd,
                                    std::uintptr_t mhMain,
                                    char& outPath) noexcept {
    outPath = 0;
    if (!exeBase || exeEnd <= exeBase) return false;
    __try {
        // Respect overlay / chat block flag (`sMhGUI + 0x146CA == 0`, #137/#138)
        if ((exeBase + addr::kRvaSMhGuiPtr + 8U) <= exeEnd) {
            const std::uintptr_t gui = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhGuiPtr);
            if (IsUserPtr(gui)) {
                const std::uint8_t blocked = *reinterpret_cast<const std::uint8_t*>(gui + addr::kOffMhGuiOverlayBlock);
                if (blocked != 0U) return false;
            }
        }

        if (!IsUserPtr(mhMain) && (exeBase + addr::kRvaSMhMainPtr + 8U) <= exeEnd) {
            mhMain = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhMainPtr);
        }
        if (!IsUserPtr(mhMain)) return false;

        const std::uintptr_t evDemo = *reinterpret_cast<const std::uintptr_t*>(mhMain + addr::kOffMhMainEventDemo);
        if (!IsUserPtr(evDemo)) return false;

        // Path A — Event Cutscenes (Fatalis Q66845 etc.): state==5, obj!=0, locked==0, skipReq==0
        const std::uint32_t  stA    = *reinterpret_cast<const std::uint32_t*>(evDemo + addr::kOffEventDemoState);
        const std::uintptr_t objA   = *reinterpret_cast<const std::uintptr_t*>(evDemo + addr::kOffEventDemoObj);
        const std::uint8_t   lockA  = *reinterpret_cast<const std::uint8_t*>(evDemo + addr::kOffEventDemoLocked);
        const std::uint8_t   skipA  = *reinterpret_cast<const std::uint8_t*>(evDemo + addr::kOffEventDemoSkipReq);
        if (stA == 5U && IsUserPtr(objA) && lockA == 0U && skipA == 0U) {
            outPath = 'A';
            return true;
        }

        // Path B — Short Quest/Arrival Mini-Demos: miniState==2, miniSkipReq==0, miniObj alive
        const std::uint32_t  stB   = *reinterpret_cast<const std::uint32_t*>(evDemo + addr::kOffEventDemoMiniState);
        const std::uint8_t   skipB = *reinterpret_cast<const std::uint8_t*>(evDemo + addr::kOffEventDemoMiniSkipReq);
        const std::uintptr_t objB  = *reinterpret_cast<const std::uintptr_t*>(evDemo + addr::kOffEventDemoMiniObj);
        if (stB == 2U && skipB == 0U && IsUserPtr(objB)) {
            const std::uint8_t aliveB = *reinterpret_cast<const std::uint8_t*>(objB + addr::kOffUnitAliveFlags);
            if ((aliveB & 0x0EU) != 0U) {
                outPath = 'B';
                return true;
            }
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outPath = 0;
        return false;
    }
}

// Exact match to `sEventDemo::isPlaying()` @ 0x141A839C0..0x141A83A13:
// returns true while any Path A event cutscene (`state > 1`), sub-demo slot, or Path B mini-demo (`miniState != 0`) is active.
bool IsEventDemoActiveSEH(std::uintptr_t exeBase,
                          std::uintptr_t exeEnd,
                          std::uintptr_t mhMain) noexcept {
    if (!exeBase || exeEnd <= exeBase) return false;
    __try {
        if (!IsUserPtr(mhMain) && (exeBase + addr::kRvaSMhMainPtr + 8U) <= exeEnd) {
            mhMain = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhMainPtr);
        }
        if (!IsUserPtr(mhMain)) return false;
        const std::uintptr_t evDemo = *reinterpret_cast<const std::uintptr_t*>(mhMain + addr::kOffMhMainEventDemo);
        if (!IsUserPtr(evDemo)) return false;

        if (*reinterpret_cast<const std::uint32_t*>(evDemo + addr::kOffEventDemoState) > 1U) return true;
        if (*reinterpret_cast<const std::uint32_t*>(evDemo + 0x00F8U) != 0U) return true;
        if (*reinterpret_cast<const std::uint32_t*>(evDemo + 0x0228U) != 0U) return true;
        if (*reinterpret_cast<const std::uint32_t*>(evDemo + 0x03B8U) != 0U) return true;
        if (*reinterpret_cast<const std::uint32_t*>(evDemo + 0x03DCU) != 0U) return true;
        if (*reinterpret_cast<const std::uint32_t*>(evDemo + 0x03E4U) != 0U) return true;
        if (*reinterpret_cast<const std::uint32_t*>(evDemo + 0x043CU) != 0U) return true;
        if (*reinterpret_cast<const std::uint32_t*>(evDemo + 0x0444U) != 0U) return true;
        if (*reinterpret_cast<const std::uint32_t*>(evDemo + addr::kOffEventDemoMiniState) != 0U) return true;
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::int32_t ReadQuestElapsedTicksQuickSEH(std::uintptr_t exeBase,
                                           std::uintptr_t exeEnd) noexcept {
    if (!exeBase || (exeBase + addr::kRvaSQuestPtr + 8U) > exeEnd) return -1;
    __try {
        const std::uintptr_t sQuest = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSQuestPtr);
        if (!IsUserPtr(sQuest)) return -1;
        const std::uint32_t qState = *reinterpret_cast<const std::uint32_t*>(sQuest + addr::kOffQuestState);
        const std::uint32_t qCat   = *reinterpret_cast<const std::uint32_t*>(sQuest + addr::kOffQuestCategory);
        if (qState < 2U || qCat < 2U) return -1;
        const std::uint8_t isUnlim = *reinterpret_cast<const std::uint8_t*>(sQuest + addr::kOffQuestIsUnlimited);
        if (isUnlim != 0U) {
            const std::int32_t ut = *reinterpret_cast<const std::int32_t*>(sQuest + addr::kOffQuestUnlimitedTicks);
            return (ut > 0) ? ut : 0;
        }
        const std::int32_t totalLim = *reinterpret_cast<const std::int32_t*>(sQuest + addr::kOffQuestTotalLimitTicks);
        const std::uint32_t limMin  = *reinterpret_cast<const std::uint32_t*>(sQuest + addr::kOffQuestTimeLimitMin);
        if (totalLim <= 0 && limMin == 0U) return -1;
        const std::int32_t total = (totalLim > 0)
            ? totalLim
            : static_cast<std::int32_t>(((limMin > 10000U) ? 10000U : limMin) * 3600U);
        const std::int32_t remain = *reinterpret_cast<const std::int32_t*>(sQuest + addr::kOffQuestRemainTicks);
        const std::int64_t diff   = static_cast<std::int64_t>(total) - static_cast<std::int64_t>(remain);
        return (diff > 0) ? static_cast<std::int32_t>(diff) : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool PulseCutsceneSkipButtonSEH(std::uintptr_t sMhPad, std::uint32_t& outMask) noexcept {
    outMask = 0U;
    if (!IsUserPtr(sMhPad)) return false;
    __try {
        std::uint32_t mask = *reinterpret_cast<const std::uint32_t*>(sMhPad + addr::kOffSMhPadActionSkipMask);
        if (mask == 0U) mask = kPadBitStart; // Fallback 0x10 if remap mask uninitialized
        const std::uintptr_t uiPad = sMhPad + addr::kOffSMhPadUi;
        *reinterpret_cast<volatile std::uint32_t*>(uiPad + addr::kOffCPadOn)   |= mask;
        *reinterpret_cast<volatile std::uint32_t*>(uiPad + addr::kOffCPadTrig) |= mask;
        outMask = mask;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outMask = 0U;
        return false;
    }
}

struct AutoExitThreadArgs {
    std::uint32_t exitCode;
};

DWORD WINAPI AutoExitThreadProc(LPVOID param) {
    const auto* args = static_cast<const AutoExitThreadArgs*>(param);
    const std::uint32_t code = args ? args->exitCode : 1U;
    delete args;
    ::Sleep(300U);
    ::TerminateProcess(::GetCurrentProcess(), code);
    return code;
}

void FormatFingerprintSummaryLine(const TasDesyncFingerprint& fp, char* buf, std::size_t cap) noexcept {
    if (!buf || cap == 0U) return;
    std::snprintf(buf, cap,
                  "F%u hash=0x%08X plPos=(%.3f,%.3f,%.3f) plAct=%u:%u(%.4f) emPos=(%.3f,%.3f,%.3f) emHp=%.1f emHdBrk=%.1f emAct=%u(%.2f) thk=%u crit=%u",
                  fp.frame, fp.stateHash32,
                  static_cast<double>(fp.plPos[0]), static_cast<double>(fp.plPos[1]), static_cast<double>(fp.plPos[2]),
                  static_cast<unsigned>(fp.plActSet), static_cast<unsigned>(fp.plActId), static_cast<double>(fp.plActTime),
                  static_cast<double>(fp.emPos[0]), static_cast<double>(fp.emPos[1]), static_cast<double>(fp.emPos[2]),
                  static_cast<double>(fp.emCurHp), static_cast<double>(fp.emHeadBreakHp),
                  static_cast<unsigned>(fp.emActId), static_cast<double>(fp.emActTimeQ) * 0.01,
                  static_cast<unsigned>(fp.thkSeq), static_cast<unsigned>(fp.critSeq));
}

void FormatInputSummaryLine(const TasFrame& fr, char* buf, std::size_t cap) noexcept {
    if (!buf || cap == 0U) return;
    std::snprintf(buf, cap,
                  "flags=0x%02X dev=%u P0(on=0x%X trg=0x%X L=%.6f,%.6f R=%.6f,%.6f T=%.4f,%.4f) CMD(0x%llX L=%.6f,%.6f R=%.6f,%.6f) KBM(hb=0x%03X pl0=0x%X,0x%X) CAM(en=%u %.6f,%.6f)",
                  static_cast<unsigned>(fr.flags), static_cast<unsigned>(fr.activeDevice),
                  fr.pad[0].on, fr.pad[0].trg,
                  static_cast<double>(fr.pad[0].lx), static_cast<double>(fr.pad[0].ly),
                  static_cast<double>(fr.pad[0].rx), static_cast<double>(fr.pad[0].ry),
                  static_cast<double>(fr.pad[0].lt), static_cast<double>(fr.pad[0].rt),
                  static_cast<unsigned long long>(fr.cmdButtons),
                  static_cast<double>(fr.cmdLx), static_cast<double>(fr.cmdLy),
                  static_cast<double>(fr.cmdRx), static_cast<double>(fr.cmdRy),
                  static_cast<unsigned>(fr.kbmHotbarOn), fr.kbm.plOn[0], fr.kbm.plOn[1],
                  static_cast<unsigned>(fr.hasCamOverride),
                  static_cast<double>(fr.camPitch), static_cast<double>(fr.camYaw));
}

} // namespace

// ============================================================================
//  TasEngine Singleton & Lifecycle
// ============================================================================

TasEngine& TasEngine::Instance() noexcept {
    static TasEngine s_inst;
    return s_inst;
}

const char* TasEngine::ModeName(EngineMode m) noexcept {
    switch (m) {
        case EngineMode::Idle:       return "IDLE";
        case EngineMode::Recording:  return "RECORDING";
        case EngineMode::Playing:    return "PLAYING";
        case EngineMode::Paused:     return "PAUSED";
        case EngineMode::Restarting: return "RESTARTING";
        case EngineMode::Verify10:   return "VERIFY10";
        default:                     return "UNKNOWN";
    }
}

const char* TasEngine::RngModeName(std::uint32_t mode) noexcept {
    switch (mode) {
        case kMhwRngModeOff:         return "OFF";
        case kMhwRngModeObserveOnly: return "OBSERVE";
        case kMhwRngModeTakeover:    return "TAKEOVER";
        case kMhwRngModeSelective:   return "SELECTIVE";
        default:                     return "UNKNOWN";
    }
}

const char* TasEngine::Hook0HealthName(Hook0Health h) noexcept {
    switch (h) {
        case Hook0Health::NotInstalled: return "NOT_INSTALLED";
        case Hook0Health::Ok:           return "OK";
        case Hook0Health::ChainedOk:    return "CHAINED";
        case Hook0Health::Orphaned:     return "ORPHANED";
        default:                        return "UNKNOWN";
    }
}

const char* TasEngine::PostRestartActionName(PostRestartAction a) noexcept {
    switch (a) {
        case PostRestartAction::Pause:            return "PAUSE";
        case PostRestartAction::Record:           return "RECORD";
        case PostRestartAction::Play:             return "PLAY";
        case PostRestartAction::Verify10:         return "VERIFY10";
        case PostRestartAction::AutoVerifyWarmup: return "AUTOVERIFY_WARMUP";
        default:                                  return "UNKNOWN";
    }
}

const char* TasEngine::VerifyFfModeName(VerifyFfMode m) noexcept {
    switch (m) {
        case VerifyFfMode::Off:     return "1x";
        case VerifyFfMode::Compare: return "--ff (1x vs TURBO)";
        case VerifyFfMode::All:     return "--ff-all (TURBO)";
        default:                    return "1x";
    }
}

const char* TasEngine::RefFpStatusName(RefFpStatus s) noexcept {
    switch (s) {
        case RefFpStatus::Exact: return "EXACT";
        case RefFpStatus::Diff:  return "DIFF";
        case RefFpStatus::None:
        default:                 return "NONE";
    }
}

std::string TasEngine::SanitizeTapeName(const char* raw) {
    return SanitizeTapeNameImpl(raw);
}

std::vector<std::string> TasEngine::ListTapeNames(const std::string& tasDir) {
    std::vector<std::string> out;
    if (tasDir.empty()) return out;
    try {
        std::vector<std::string> manualNames;
        {
            WIN32_FIND_DATAA fd{};
            HANDLE hFind = ::FindFirstFileA((tasDir + "\\*.mtas").c_str(), &fd);
            if (hFind != INVALID_HANDLE_VALUE) {
                do {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) continue;
                    const std::string clean = SanitizeTapeNameImpl(fd.cFileName);
                    if (!clean.empty()) manualNames.push_back(clean);
                } while (::FindNextFileA(hFind, &fd) != 0);
                ::FindClose(hFind);
            }
        }
        std::sort(manualNames.begin(), manualNames.end());
        manualNames.erase(std::unique(manualNames.begin(), manualNames.end()), manualNames.end());

        struct AutoItem {
            std::string name;
            std::string key;
        };
        std::vector<AutoItem> autoItems;
        {
            WIN32_FIND_DATAA fd{};
            HANDLE hFind = ::FindFirstFileA((tasDir + "\\auto\\*.mtas").c_str(), &fd);
            if (hFind != INVALID_HANDLE_VALUE) {
                do {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) continue;
                    const std::string prefixed = std::string("auto/") + fd.cFileName;
                    const std::string clean = SanitizeTapeNameImpl(prefixed.c_str());
                    if (IsAutoCleanTapeName(clean)) {
                        AutoItem it{};
                        it.name = clean;
                        it.key  = ExtractAutoRecTimestampKey(clean.substr(5U));
                        autoItems.push_back(std::move(it));
                    }
                } while (::FindNextFileA(hFind, &fd) != 0);
                ::FindClose(hFind);
            }
        }
        std::sort(autoItems.begin(), autoItems.end(), [](const AutoItem& a, const AutoItem& b) {
            return a.key > b.key; // Newest auto recordings first
        });

        out.reserve(manualNames.size() + autoItems.size());
        for (auto& s : manualNames) out.push_back(std::move(s));
        for (auto& a : autoItems)   out.push_back(std::move(a.name));
    } catch (...) {
    }
    return out;
}

bool TasEngine::ResolveMarkerFrameLocked(const char* markerName, std::uint32_t& outFrame) const noexcept {
    if (!markerName || markerName[0] == '\0') return false;
    auto ieq = [](const std::string& a, const char* b) noexcept -> bool {
        const std::size_t n = std::strlen(b);
        if (a.size() != n) return false;
        for (std::size_t i = 0U; i < n; ++i) {
            unsigned char ca = static_cast<unsigned char>(a[i]);
            unsigned char cb = static_cast<unsigned char>(b[i]);
            if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca + 32U);
            if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb + 32U);
            if (ca != cb) return false;
        }
        return true;
    };
    for (const auto& mk : tapeMarkers_) {
        if (ieq(mk.name, markerName)) {
            outFrame = mk.frame;
            return true;
        }
    }
    return false;
}

bool TasEngine::ShouldUseTurboForVerifyTrial(std::uint32_t trialZeroBased) const noexcept {
    if (verify10FfMode_ == VerifyFfMode::All) return true;
    if (verify10FfMode_ == VerifyFfMode::Compare) return trialZeroBased > 0U;
    return false;
}

bool TasEngine::ShouldBlockLiveInputDuringRestart(EngineMode curMode) const noexcept {
    // Block live physical pad/keyboard/mouse across ALL pre-Frame-0 restarts — INCLUDING
    // `PostRestartAction::Record`! During the ~18-frame post-CG fade-in while `uGUINowLoading`
    // is still non-zero, MHW already unlocks `cPlayer` before Frame-0 latches: any live stick or
    // mouse input leaked before F0 during `Rec -r` moves the hunter unrecorded and guarantees an
    // instant F0 desync on playback (`plPos` / `plAct 0.300 -> 0.017`). Auto-Skip CG still fires
    // cleanly because `ZeroAllPadChannelsSEH` runs strictly before `PulseCutsceneSkipButtonSEH`.
    if (curMode == EngineMode::Restarting) {
        const PostRestartAction post = GetPostRestartAction();
        return post == PostRestartAction::Play ||
               post == PostRestartAction::Record ||
               post == PostRestartAction::Pause ||
               post == PostRestartAction::Verify10 ||
               post == PostRestartAction::AutoVerifyWarmup;
    }
    if (curMode == EngineMode::Verify10 && GetRestartStage() != RestartStage::None) {
        return true;
    }
    return false;
}

void TasEngine::CheckAndWarnNativeChatOpenOnMainThread() noexcept {
    if (warnedNativeChatOpen_) return;
    std::uint8_t blocked = 0U;
    if (ReadGuiOverlayBlockSEH(exeBase_, exeEnd_, blocked) && blocked != 0U) {
        warnedNativeChatOpen_ = true;
        static constexpr const char* kWarnMsg =
            "[tas] Warning: MHW native chat is open (sMhGUI+0x146CA=1) - close chat to avoid CG-skip/input desync.";
        if (host_ && host_->Log) {
            host_->Log(selfId_, "%s", kWarnMsg);
        }
        if (host_ && host_->ChatPrintAsync) {
            host_->ChatPrintAsync(kWarnMsg);
        }
    }
}

bool TasEngine::CheckCanEnableFastForward(EngineMode curM, bool asyncChat) const noexcept {
    auto emitMsg = [&](const char* msg) noexcept {
        if (!host_ || !msg) return;
        if (asyncChat) {
            if (host_->ChatPrintAsync) host_->ChatPrintAsync(msg);
        } else {
            if (host_->ChatPrint) host_->ChatPrint(msg);
        }
    };
    if (curM == EngineMode::Idle) {
        emitMsg(MhwRng_HostIsEnglish(host_)
                    ? "[tas] Engine is IDLE; to restart & fast-forward a tape use: $rng tas ff -r <tape> [frame|marker]"
                    : u8"[tas] 当前空闲；要重启并加速回放请用: $rng tas ff -r <录像名> [目标帧|标记]");
        return false;
    }
    if (curM == EngineMode::Restarting ||
        GetRestartStage() != RestartStage::None ||
        restartInProgress_.load(std::memory_order_acquire)) {
        emitMsg(MhwRng_HostIsEnglish(host_)
                    ? "[tas] Cannot enable FF while restarting/loading (use 'ff -r' or 'verify --ff' for post-Frame-0 Turbo)."
                    : u8"[tas] 正在重开/加载任务中，不能开启加速（请用 'ff -r' 或 'verify --ff' 在 Frame-0 后自动加速）。");
        return false;
    }
    if (curM == EngineMode::Recording) {
        emitMsg(MhwRng_HostIsEnglish(host_)
                    ? "[tas] Cannot enable FF while recording."
                    : u8"[tas] 录制中不支持开启加速。");
        return false;
    }
    if (curM == EngineMode::Paused &&
        (pausedFromRecording_.load(std::memory_order_acquire) ||
         curFrame_.load(std::memory_order_acquire) >= frameCount_.load(std::memory_order_acquire))) {
        emitMsg(MhwRng_HostIsEnglish(host_)
                    ? "[tas] Cannot enable FF while paused at tape end or during recording (use '$rng tas ff -r <tape>' to replay)."
                    : u8"[tas] 当前暂停在录像末尾或录制暂停态，无法加速（请用 '$rng tas ff -r <录像名>' 重开回放）。");
        return false;
    }
    return true;
}


void TasEngine::AttachCustomBetterInqForTest(const BetterINQ_ApiV1& api, BetterINQ_Session session) noexcept {
    betterInq_.AttachCustomApiForTest(api, session);
    lastAppliedBiqSetId_       = -1;
    lastObservedBiqActiveSet_  = -1;
    biqActiveSetPatchedToNone_ = false;
    biqSawPatchedNone_         = false;
    cachedShmBiqStatus_        = BetterINQ_Status{};
    lastShmBiqPollMs_          = 0ULL;
    lastShmBiqConnectTryMs_    = 0ULL;
}

void TasEngine::SetCustomProcessExitForTest(ProcessExitCallback cb, void* userCtx) noexcept {
    customExitCb_  = cb;
    customExitCtx_ = userCtx;
}

bool TasEngine::SetAutoSkipCg(bool enable) {
    autoSkipCg_.store(enable, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Config auto_skip_cg set to %s", enable ? "ON" : "OFF");
    }
    return SaveConfigIni();
}

bool TasEngine::SetJoinBlockEnabled(bool enable) {
    joinBlockEnabled_.store(enable, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Config join_block set to %s", enable ? "ON" : "OFF");
    }
    return SaveConfigIni();
}

bool TasEngine::SetAutoRec(bool enable, std::string* outMsg) {
    if (!IsInitialized()) {
        if (outMsg) *outMsg = "TAS engine not initialized";
        return false;
    }
    autoRecEnabled_.store(enable, std::memory_order_release);
    (void)SaveConfigIni();
    shmDirty_.store(true, std::memory_order_release);

    PendingCmd cmd{};
    cmd.kind    = PendingCmdKind::SetAutoRec;
    cmd.argBool = enable;
    EnqueuePendingCmd(cmd);

    bool inQuestNow = false;
    std::uint32_t qidNow = 0U;
    std::uintptr_t plNow = 0U;
    PollRestartWorldState(inQuestNow, qidNow, plNow);
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));

    if (outMsg) {
        if (enable) {
            if (inQuestNow && curM == EngineMode::Idle) {
                *outMsg = "Auto-Record armed — will start on next quest / reset";
            } else {
                *outMsg = "Auto-Record ON (solo quests auto-saved to tas\\auto\\)";
            }
        } else {
            *outMsg = "Auto-Record OFF";
        }
    }
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] AutoRec toggled -> %s (inQuest=%d mode=%s)",
                   enable ? "ON" : "OFF", inQuestNow ? 1 : 0, ModeName(curM));
    }
    return true;
}

bool TasEngine::SetAutoRecMaxResets(std::uint32_t maxResets) {
    if (maxResets < kMinAutoRecMaxResets) maxResets = kMinAutoRecMaxResets;
    if (maxResets > kMaxAutoRecMaxResets) maxResets = kMaxAutoRecMaxResets;
    autoRecMaxResets_.store(maxResets, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Config auto_rec_max_resets set to %u", maxResets);
    }
    return SaveConfigIni();
}

bool TasEngine::IsMultiplayerQuestLive() const noexcept {
    bool inQuest = false;
    std::uint32_t qid = 0U;
    std::uintptr_t pl = 0U;
    PollRestartWorldState(inQuest, qid, pl);
    return CheckMultiplayerQuestNow(inQuest);
}

void TasEngine::LoadConfigIni() noexcept {
    autoSkipCg_.store(true, std::memory_order_release); // Default ON per #138
    joinBlockEnabled_.store(true, std::memory_order_release); // Default ON per #245
    autoRecEnabled_.store(false, std::memory_order_release);
    autoRecActiveAtomic_.store(false, std::memory_order_release);
    autoRecMaxResets_.store(kDefaultAutoRecMaxResets, std::memory_order_release);
    autoRecActive_                   = false;
    autoRecSuppressedUntilNextQuest_ = false;
    autoRecMultiWarned_              = false;
    autoRecWatcherInit_              = false;
    autoRecPrevInQuest_              = false;
    autoRecPrevBiqRestartStage_      = -1;
    autoRecPrevWorldEnterSeq_        = 0U;
    autoRecQuestId_                  = 0U;
    recSawInQuest_                   = false;
    recSawClear_                     = false;
    recSawFail_                      = false;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        lastAutoSavedTape_.clear();
    }
    targetFps_.store(kFixedFps, std::memory_order_release);
    ffMode_.store(static_cast<std::uint8_t>(TasFfMode::RenderSkip), std::memory_order_release);
    ffPreviewMs_.store(kTasFfPreviewDefaultMs, std::memory_order_release);
    ffMtCtrl_.SetConfigMode(TasFfMtMode::Tier1a);
    ffMtCtrl_.SetRequestedThreads(kFfMtThreadsAuto);
    ffMtCtrl_.SetVfxLinesEnabled(false); // Stage P2-B opt-in: default OFF until verified 0-ULP
    try {
        const std::string cfgPath = tasDir_ + "\\mhw_tas.ini";
        std::string content;
        if (!ReadTextFileSimple(cfgPath, content)) return;

        std::size_t pos = 0U;
        while (pos < content.size()) {
            const std::size_t nl = content.find('\n', pos);
            std::string line = (nl == std::string::npos) ? content.substr(pos) : content.substr(pos, nl - pos);
            pos = (nl == std::string::npos) ? content.size() : (nl + 1U);

            const std::size_t hashPos = line.find_first_of("#;");
            if (hashPos != std::string::npos) line.resize(hashPos);
            line = TrimAscii(line);
            if (line.empty() || line[0] == '[') continue;
            const std::size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string key = TrimAscii(line.substr(0U, eq));
            const std::string val = TrimAscii(line.substr(eq + 1U));
            if (StrIEqAscii(key, "auto_skip_cg")) {
                autoSkipCg_.store(ParseIniBoolVal(val, true), std::memory_order_release);
            } else if (StrIEqAscii(key, "join_block")) {
                joinBlockEnabled_.store(ParseIniBoolVal(val, true), std::memory_order_release);
            } else if (StrIEqAscii(key, "auto_rec")) {
                autoRecEnabled_.store(ParseIniBoolVal(val, false), std::memory_order_release);
            } else if (StrIEqAscii(key, "auto_rec_max_resets")) {
                std::uint32_t parsed = 0U;
                if (ParseIniDecU32(val, parsed)) {
                    if (parsed < kMinAutoRecMaxResets) parsed = kMinAutoRecMaxResets;
                    if (parsed > kMaxAutoRecMaxResets) parsed = kMaxAutoRecMaxResets;
                    autoRecMaxResets_.store(parsed, std::memory_order_release);
                }
            } else if (StrIEqAscii(key, "target_fps")) {
                char* endp = nullptr;
                const float parsed = std::strtof(val.c_str(), &endp);
                if (endp && endp != val.c_str() && std::isfinite(parsed) &&
                    parsed >= kMinTargetFps && parsed <= kMaxTargetFps) {
                    targetFps_.store(parsed, std::memory_order_release);
                }
            } else if (StrIEqAscii(key, "ff_mode")) {
                if (StrIEqAscii(val, "render") || StrIEqAscii(val, "tier1") || val == "0") {
                    ffMode_.store(static_cast<std::uint8_t>(TasFfMode::Render), std::memory_order_release);
                } else if (StrIEqAscii(val, "skip") || StrIEqAscii(val, "renderskip") ||
                           StrIEqAscii(val, "render_skip") || StrIEqAscii(val, "tier2") || val == "1") {
                    ffMode_.store(static_cast<std::uint8_t>(TasFfMode::RenderSkip), std::memory_order_release);
                }
            } else if (StrIEqAscii(key, "ff_preview_ms")) {
                char* endp = nullptr;
                const unsigned long parsed = std::strtoul(val.c_str(), &endp, 10);
                if (endp && endp != val.c_str() && parsed > 0UL) {
                    ffPreviewMs_.store(ClampFfPreviewMs(static_cast<std::uint32_t>(parsed)), std::memory_order_release);
                }
            } else if (StrIEqAscii(key, "ff_mt_mode")) {
                TasFfMtMode parsedMt = TasFfMtMode::Tier1a;
                if (ParseFfMtMode(val.c_str(), parsedMt)) {
                    ffMtCtrl_.SetConfigMode(parsedMt);
                }
            } else if (StrIEqAscii(key, "ff_mt_threads")) {
                if (StrIEqAscii(val, "auto")) {
                    ffMtCtrl_.SetRequestedThreads(kFfMtThreadsAuto);
                } else {
                    std::uint32_t parsed = 0U;
                    if (ParseIniDecU32(val, parsed)) {
                        ffMtCtrl_.SetRequestedThreads(ClampFfMtRequestedThreads(parsed));
                    }
                }
            } else if (StrIEqAscii(key, "ff_mt_vfx_lines")) {
                ffMtCtrl_.SetVfxLinesEnabled(ParseIniBoolVal(val, false));
            }
        }
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Loaded %s (auto_skip_cg=%d, join_block=%d, auto_rec=%d, auto_rec_max_resets=%u, target_fps=%.1f, ff_mode=%s, ff_preview_ms=%u, ff_mt_mode=%s, ff_mt_threads=%u, ff_mt_vfx_lines=%d)",
                       cfgPath.c_str(),
                       autoSkipCg_.load(std::memory_order_acquire) ? 1 : 0,
                       joinBlockEnabled_.load(std::memory_order_acquire) ? 1 : 0,
                       autoRecEnabled_.load(std::memory_order_acquire) ? 1 : 0,
                       autoRecMaxResets_.load(std::memory_order_acquire),
                       static_cast<double>(GetTargetFps()),
                       FfModeName(GetFfMode()),
                       static_cast<unsigned>(GetFfPreviewMs()),
                       FfMtModeName(GetFfMtMode()),
                       static_cast<unsigned>(GetFfMtRequestedThreads()),
                       GetFfMtVfxLinesEnabled() ? 1 : 0);
        }
    } catch (...) {
    }
}

bool TasEngine::SaveConfigIni() const noexcept {
    try {
        if (tasDir_.empty()) return false;
        MakeDirectoryRecursiveA(tasDir_);
        const std::string cfgPath = tasDir_ + "\\mhw_tas.ini";
        char buf[512]{};
        std::snprintf(buf, sizeof(buf),
                      "# MHW:I 15.23 rng_tas persistent config\n"
                      "[tas]\n"
                      "auto_skip_cg = %d\n"
                      "join_block = %d\n"
                      "auto_rec = %d\n"
                      "auto_rec_max_resets = %u\n"
                      "target_fps = %.2f\n"
                      "ff_mode = %s\n"
                      "ff_preview_ms = %u\n"
                      "ff_mt_mode = %s\n"
                      "ff_mt_threads = %u\n"
                      "ff_mt_vfx_lines = %d\n",
                      autoSkipCg_.load(std::memory_order_acquire) ? 1 : 0,
                      joinBlockEnabled_.load(std::memory_order_acquire) ? 1 : 0,
                      autoRecEnabled_.load(std::memory_order_acquire) ? 1 : 0,
                      autoRecMaxResets_.load(std::memory_order_acquire),
                      static_cast<double>(GetTargetFps()),
                      FfModeName(GetFfMode()),
                      static_cast<unsigned>(GetFfPreviewMs()),
                      FfMtModeName(GetFfMtMode()),
                      static_cast<unsigned>(GetFfMtRequestedThreads()),
                      GetFfMtVfxLinesEnabled() ? 1 : 0);
        return WriteTextFileAtomic(cfgPath, buf);
    } catch (...) {
        return false;
    }
}

void TasEngine::LoadAutoVerifyJobIni() noexcept {
    autoVerifyJob_                = AutoVerifyJobConfig{};
    autoVerifyArmed_.store(false, std::memory_order_release);
    autoVerifyExitOnComplete_     = false;
    autoVerifyAutoSkipCgOverride_ = false;
    autoVerifyReadySinceMs_       = 0ULL;
    try {
        const std::string jobPath = tasDir_ + "\\autoverify.ini";
        std::string content;
        if (!ReadTextFileSimple(jobPath, content)) return;

        AutoVerifyJobConfig job{};
        std::size_t pos = 0U;
        while (pos < content.size()) {
            const std::size_t nl = content.find('\n', pos);
            std::string line = (nl == std::string::npos) ? content.substr(pos) : content.substr(pos, nl - pos);
            pos = (nl == std::string::npos) ? content.size() : (nl + 1U);

            const std::size_t hashPos = line.find_first_of("#;");
            if (hashPos != std::string::npos) line.resize(hashPos);
            line = TrimAscii(line);
            if (line.empty() || line[0] == '[') continue;
            const std::size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string key = TrimAscii(line.substr(0U, eq));
            const std::string val = TrimAscii(line.substr(eq + 1U));

            if (StrIEqAscii(key, "enabled")) {
                job.enabled = ParseIniBoolVal(val, false);
            } else if (StrIEqAscii(key, "oneshot")) {
                job.oneshot = ParseIniBoolVal(val, true);
            } else if (StrIEqAscii(key, "tape")) {
                job.tape = val.empty() ? std::string() : SanitizeTapeNameImpl(val.c_str());
            } else if (StrIEqAscii(key, "trials")) {
                std::uint32_t v = 0U;
                job.trials = (ParseIniDecU32(val, v) && v >= 2U && v <= 100U) ? v : 2U;
            } else if (StrIEqAscii(key, "ff")) {
                if (StrIEqAscii(val, "all") || StrIEqAscii(val, "ff-all") || StrIEqAscii(val, "turbo") || StrIEqAscii(val, "2")) {
                    job.ffMode = VerifyFfMode::All;
                } else if (StrIEqAscii(val, "off") || StrIEqAscii(val, "1x") || StrIEqAscii(val, "0")) {
                    job.ffMode = VerifyFfMode::Off;
                } else {
                    job.ffMode = VerifyFfMode::Compare;
                }
            } else if (StrIEqAscii(key, "quest_id")) {
                std::uint32_t v = 0U;
                if (ParseIniDecU32(val, v)) {
                    job.questId = v;
                }
            } else if (StrIEqAscii(key, "auto_exit")) {
                job.autoExit = ParseIniBoolVal(val, true);
            } else if (StrIEqAscii(key, "auto_skip_cg")) {
                job.autoSkipCg = ParseIniBoolVal(val, true);
            } else if (StrIEqAscii(key, "check_ref_fp")) {
                job.checkRefFp = ParseIniBoolVal(val, false);
            } else if (StrIEqAscii(key, "ready_settle_ms")) {
                std::uint32_t ms = 0U;
                job.readySettleMs = (ParseIniDecU32(val, ms) && ms <= 60000U) ? ms : 1500U;
            }
        }

        if (!job.enabled) return;
        autoVerifyJob_ = job;
        autoVerifyArmed_.store(true, std::memory_order_release);
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Armed autoverify job from %s (tape='%s', trials=%u, ff=%s, qid=%u, oneshot=%d, auto_exit=%d, auto_skip_cg=%d, check_ref_fp=%d, settle=%ums)",
                       jobPath.c_str(), job.tape.c_str(), job.trials, VerifyFfModeName(job.ffMode),
                       job.questId, job.oneshot ? 1 : 0, job.autoExit ? 1 : 0,
                       job.autoSkipCg ? 1 : 0, job.checkRefFp ? 1 : 0, job.readySettleMs);
        }
    } catch (...) {
    }
}

void TasEngine::ConsumeAutoVerifyOneshotIni() noexcept {
    if (!autoVerifyJob_.oneshot || tasDir_.empty()) return;
    try {
        const std::string jobPath = tasDir_ + "\\autoverify.ini";
        const char* ffStr = (autoVerifyJob_.ffMode == VerifyFfMode::All)     ? "all"
                          : (autoVerifyJob_.ffMode == VerifyFfMode::Compare) ? "compare"
                                                                             : "off";
        char buf[768]{};
        std::snprintf(buf, sizeof(buf),
                      "# Consumed oneshot autoverify job (enabled set to 0 atomically)\n"
                      "[autoverify]\n"
                      "enabled = 0\n"
                      "oneshot = 1\n"
                      "tape = %s\n"
                      "trials = %u\n"
                      "ff = %s\n"
                      "quest_id = %u\n"
                      "auto_exit = %d\n"
                      "auto_skip_cg = %d\n"
                      "check_ref_fp = %d\n"
                      "ready_settle_ms = %u\n",
                      autoVerifyJob_.tape.c_str(),
                      autoVerifyJob_.trials,
                      ffStr,
                      autoVerifyJob_.questId,
                      autoVerifyJob_.autoExit ? 1 : 0,
                      autoVerifyJob_.autoSkipCg ? 1 : 0,
                      autoVerifyJob_.checkRefFp ? 1 : 0,
                      autoVerifyJob_.readySettleMs);
        if (WriteTextFileAtomic(jobPath, buf) && host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Consumed oneshot autoverify.ini (enabled=0 written atomically).");
        }
    } catch (...) {
    }
}

void TasEngine::TriggerAutoVerifyExitIfArmed(std::uintptr_t /*mhMain*/, bool passedAll, const char* reasonTag) noexcept {
    if (!autoVerifyExitOnComplete_) return;
    autoVerifyExitOnComplete_     = false;
    autoVerifyAutoSkipCgOverride_ = false;
    verify10RequireRefFp_         = false;
    const std::uint32_t exitCode  = passedAll ? 0U : 1U;
    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] Auto-verify finished (%s, passed=%u/%u) -> exiting process with code %u",
                   reasonTag ? reasonTag : "DONE",
                   verify10Passed_.load(std::memory_order_acquire),
                   verify10TotalTrials_.load(std::memory_order_acquire),
                   exitCode);
    }
    if (customExitCb_) {
        customExitCb_(exitCode, customExitCtx_);
        return;
    }
    // Pin DLL before spawning detached exit thread so FreeLibrary within 300ms cannot unmap AutoExitThreadProc (P0-7).
    HMODULE pinnedMod = nullptr;
    (void)::GetModuleHandleExA(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
        reinterpret_cast<LPCSTR>(&AutoExitThreadProc),
        &pinnedMod);
    auto* args = new (std::nothrow) AutoExitThreadArgs{ exitCode };
    HANDLE h = ::CreateThread(nullptr, 0U, &AutoExitThreadProc, args, 0U, nullptr);
    if (h) {
        ::CloseHandle(h);
    } else {
        delete args;
        ::Sleep(300U);
        ::TerminateProcess(::GetCurrentProcess(), exitCode);
    }
}

void TasEngine::StepAutoVerifyTriggerOnMainThread(std::uintptr_t mhMain) noexcept {
    if (!autoVerifyArmed_.load(std::memory_order_acquire)) return;
    if (static_cast<EngineMode>(mode_.load(std::memory_order_acquire)) != EngineMode::Idle ||
        GetRestartStage() != RestartStage::None) {
        return;
    }

    bool readyNow = false;
    if (betterInq_.EnsureConnected()) {
        BetterINQ_Status st{};
        if (betterInq_.GetStatus(st) &&
            st.ready && st.enabled && st.characterLinked && st.startupReady &&
            st.loading == 0U && st.restartStage == 0) {
            if (FindMainPlayerSEH(exeBase_, exeEnd_) != 0U) {
                readyNow = true;
            }
        }
    }

    if (!readyNow) {
        autoVerifyReadySinceMs_ = 0ULL;
        return;
    }

    const std::uint64_t nowMs = ::GetTickCount64();
    if (autoVerifyReadySinceMs_ == 0ULL) {
        autoVerifyReadySinceMs_ = nowMs;
        if (autoVerifyJob_.readySettleMs > 0U) return;
    }
    if ((nowMs - autoVerifyReadySinceMs_) < static_cast<std::uint64_t>(autoVerifyJob_.readySettleMs)) {
        return;
    }

    // Ready gate settled: disarm & consume oneshot atomically BEFORE touching tape/verify!
    autoVerifyArmed_.store(false, std::memory_order_release);
    autoVerifyReadySinceMs_       = 0ULL;
    ConsumeAutoVerifyOneshotIni();
    autoVerifyExitOnComplete_     = autoVerifyJob_.autoExit;
    autoVerifyAutoSkipCgOverride_ = autoVerifyJob_.autoSkipCg;
    verify10RequireRefFp_         = autoVerifyJob_.checkRefFp;

    if (!autoVerifyJob_.tape.empty()) {
        std::string loadErr;
        if (!LoadTapeOnMainThread(autoVerifyJob_.tape, &loadErr)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Auto-verify load '%s' FAILED: %s",
                           autoVerifyJob_.tape.c_str(), loadErr.c_str());
            }
            verify10Trial_.store(0U, std::memory_order_release);
            verify10TotalTrials_.store(autoVerifyJob_.trials, std::memory_order_release);
            verify10Passed_.store(0U, std::memory_order_release);
            verify10FfMode_              = autoVerifyJob_.ffMode;
            verify10TargetFrames_        = 0U;
            verify10HasRef_              = false;
            verify10RefFpStatus_         = RefFpStatus::None;
            verify10RefFpCheckActive_    = false;
            verify10RefFpDiffFound_      = false;
            verify10RefFpMatchedFrames_  = 0U;
            verify10RefFpTotalFrames_    = 0U;
            verify10RefFpFirstDiffFrame_ = 0U;
            try { verify10RefFpDetail_ = "tape_load_failed"; } catch (...) {}
            verify10ReportLines_.clear();
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                tapeName_ = autoVerifyJob_.tape;
            }
            try {
                verify10ReportLines_.push_back(
                    std::string("[abort] Failed to load tape '") + autoVerifyJob_.tape + "': " + loadErr);
            } catch (...) {
            }
            WriteVerify10ReportFile(false, "ABORTED_LOAD_FAIL");
            RestoreAllEngineOverrides(mhMain);
            TriggerAutoVerifyExitIfArmed(mhMain, false, "ABORTED_LOAD_FAIL");
            return;
        }
    }

    std::uint32_t qid = autoVerifyJob_.questId;
    if (qid == 0U && !autoVerifyJob_.tape.empty()) {
        std::lock_guard<std::mutex> lk(stateMx_);
        qid = tapeMeta_.questId;
    }
    if (qid == 0U) qid = addr::kQuestIdFatalis;

    // Hub warm-up entry (#189): when triggered from Seliana/Astera Hub (`!inQuest`), perform 1 warm-up
    // quest entry first so ALL 1..N verify trials execute the identical in-quest QuickReset path!
    bool           inQuestNow = false;
    std::uint32_t  questIdNow = 0U;
    std::uintptr_t curPlNow   = 0U;
    PollRestartWorldState(inQuestNow, questIdNow, curPlNow);
    if (!inQuestNow) {
        autoVerifyWarmupQuestId_ = qid;
        autoVerifyWarmupTrials_  = autoVerifyJob_.trials;
        autoVerifyWarmupFfMode_  = autoVerifyJob_.ffMode;
        verify10Active_.store(false, std::memory_order_release);
        verify10Trial_.store(0U, std::memory_order_release);
        verify10TotalTrials_.store(autoVerifyJob_.trials, std::memory_order_release);
        verify10Passed_.store(0U, std::memory_order_release);
        verify10FfMode_       = autoVerifyJob_.ffMode;
        verify10TargetFrames_        = !frames_.empty() ? frames_.size() : kDefaultVerify10Frames;
        verify10HasRef_              = false;
        verify10RefFpStatus_         = RefFpStatus::None;
        verify10RefFpCheckActive_    = false;
        verify10RefFpDiffFound_      = false;
        verify10RefFpMatchedFrames_  = 0U;
        verify10RefFpTotalFrames_    = frames_.size();
        verify10RefFpFirstDiffFrame_ = 0U;
        try { verify10RefFpDetail_ = "pending_warmup"; } catch (...) {}
        verify10ReportLines_.clear();
        BeginRestartSequence(qid, PostRestartAction::AutoVerifyWarmup);
        hasActiveInjectFrame_.store(false, std::memory_order_release);
        ApplyTurboState(mhMain, false);
        ApplyPauseRegisters(mhMain, false, 0);
        mode_.store(static_cast<std::uint8_t>(EngineMode::Restarting), std::memory_order_release);
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Auto-verify triggered in Hub (!inQuest) -> starting warm-up entry into Q%u before %u-trial verify...",
                       qid, autoVerifyJob_.trials);
        }
        return;
    }

    StartVerify10OnMainThread(mhMain, qid, autoVerifyJob_.trials, autoVerifyJob_.ffMode);
}

Hook0Health TasEngine::GetHook0Health(std::uint8_t outLiveBytes[8], bool* outHasBytes) const noexcept {
    if (outHasBytes) *outHasBytes = false;
    if (outLiveBytes) std::memset(outLiveBytes, 0, 8U);

    std::lock_guard<std::mutex> lk(hook0Mx_);
    const AtomicDetour& h0 = hooks_[addr::kHookMainUpdateTiming];
    if (!h0.IsInstalled()) {
        return Hook0Health::NotInstalled;
    }

    std::uint8_t live[8]{};
    std::size_t  liveLen = 0U;
    const bool hasLive = h0.ReadLiveSiteBytes(live, liveLen);
    if (outHasBytes) *outHasBytes = hasLive;
    if (outLiveBytes && hasLive) std::memcpy(outLiveBytes, live, 8U);

    if (h0.MatchesInstalledPatchAtSite()) {
        return Hook0Health::Ok;
    }

    const std::uint64_t ticks = mainTimingTicks_.load(std::memory_order_acquire);
    const std::uint32_t stall = watchdogStallTicks_.load(std::memory_order_acquire);
    if (ticks > 0ULL && stall < 5U) {
        return Hook0Health::ChainedOk;
    }
    return Hook0Health::Orphaned;
}

bool ReadPreserveComputeKeysSEH(std::uintptr_t exeBase,
                                std::uintptr_t exeEnd,
                                PreserveComputeKeySet& outKeys) noexcept;

bool TasEngine::Init(const MhwRngHostApi* host, MhwRngPluginId selfId) noexcept {
    if (initialized_.load(std::memory_order_acquire)) return true;
    if (!host || !host->exeBase || host->exeEnd <= host->exeBase) return false;

    host_                    = host;
    selfId_                  = selfId;
    exeBase_                 = host->exeBase;
    exeEnd_                  = host->exeEnd;
    unitQueueHelpersVerified_= VerifyUnitQueueHelpersSEH(exeBase_, exeEnd_);
    wwiseWakeVerified_       = VerifyWwiseWakeHelperSEH(exeBase_, exeEnd_);
    shuttingDown_.store(false, std::memory_order_release);

    // Reset ALL per-session runtime state cleanly (hot-reload / in-process re-Init safe, P1-3)
    mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
    determinismActive_.store(false, std::memory_order_release);
    inActiveSimTick_.store(false, std::memory_order_release);
    hasActiveInjectFrame_.store(false, std::memory_order_release);
    hasUnsavedRecording_.store(false, std::memory_order_release);
    hasUnsavedEdits_.store(false, std::memory_order_release);
    splicedRecording_ = false;
    kernelAutoReseedSuppressed_ = false;
    restartRecAutoReseedRolled_ = false;
    restartInProgress_.store(false, std::memory_order_release);
    paused_.store(false, std::memory_order_release);
    pausedFromRecording_.store(false, std::memory_order_release);
    pausedFromPlaying_.store(false, std::memory_order_release);
    turboActive_.store(false, std::memory_order_release);
    renderSkipActive_.store(false, std::memory_order_release);
    liveSimFps_.store(0.0f, std::memory_order_release);
    hasFfTarget_.store(false, std::memory_order_release);
    ffTargetFrame_.store(0U, std::memory_order_release);
    slowFactor_.store(1U, std::memory_order_release);
    curFrame_.store(0U, std::memory_order_release);
    frameCount_.store(0U, std::memory_order_release);
    recFpCount_.store(0U, std::memory_order_release);
    refFpCount_.store(0U, std::memory_order_release);
    objColRngHookHandle_ = kMhwRngInvalidHandle;
    SetRestartStage(RestartStage::None);
    SetPostRestartAction(PostRestartAction::Pause);
    latchReleasePending_.store(false, std::memory_order_release);
    externalPauseWarned_.store(false, std::memory_order_release);
    verify10Active_.store(false, std::memory_order_release);
    verify10Trial_.store(0U, std::memory_order_release);
    verify10TotalTrials_.store(10U, std::memory_order_release);
    verify10Passed_.store(0U, std::memory_order_release);
    autoVerifyArmed_.store(false, std::memory_order_release);

    mainTimingTicks_.store(0ULL, std::memory_order_release);
    simTickCounter_.store(0ULL, std::memory_order_release);
    lastMainCmdCtrlTick_.store(0ULL, std::memory_order_release);
    worldLeaveEvents_.store(0U, std::memory_order_release);
    worldEnterEvents_.store(0U, std::memory_order_release);
    cachedMhMain_.store(0U, std::memory_order_release);
    cachedMainCmdCtrl_.store(0U, std::memory_order_release);
    cachedActiveCam_.store(0U, std::memory_order_release);
    watchdogStallTicks_.store(0U, std::memory_order_release);
    hook0RechainCount_.store(0U, std::memory_order_release);

    {
        std::lock_guard<std::mutex> lk(stateMx_);
        pendingCmds_.clear();
        latch_          = TasLatchState{};
        tapeName_       = "default";
        tapeMeta_       = TasTapeMeta{};
        tapeMarkers_.clear();
        firstDivergence_ = TasFingerprintDiff{};
        hasFirstDivergence_.store(false, std::memory_order_release);
    }

    frames_.clear();
    recFingerprints_.clear();
    refFingerprints_.clear();
    recSnaps_.clear();
    refSnaps_.clear();
    recTickFrame_                  = TasFrame{};
    activeInjectFrame_             = TasFrame{};
    prevPlayFp_                    = TasDesyncFingerprint{};
    prevPlaySnap_                  = TasTelemetrySnapshot{};
    hasPrevPlaySnap_               = false;
    verify10RefAnchorA_            = TasDesyncFingerprint{};
    verify10RefArena_              = TasDesyncFingerprint{};
    verify10CurAnchorA_            = TasDesyncFingerprint{};
    verify10CurArena_              = TasDesyncFingerprint{};
    verify10RefAnchorASnap_        = TasTelemetrySnapshot{};
    verify10RefArenaSnap_          = TasTelemetrySnapshot{};
    verify10CurAnchorASnap_        = TasTelemetrySnapshot{};
    verify10CurArenaSnap_          = TasTelemetrySnapshot{};
    verify10RefStream_.clear();
    verify10CurStream_.clear();
    verify10RefSnaps_.clear();
    verify10CurSnaps_.clear();
    f0PreAnimDiag_                 = TasAnimDiag{};
    prevPlayAnimDiag_              = TasAnimDiag{};
    curPlayAnimDiag_               = TasAnimDiag{};
    verify10RefF0PreAnimDiag_      = TasAnimDiag{};
    verify10CurF0PreAnimDiag_      = TasAnimDiag{};
    verify10RefAnimDiags_.clear();
    verify10CurAnimDiags_.clear();
    hasF0PreAnimDiag_              = false;
    hasPrevPlayAnimDiag_           = false;
    hasCurPlayAnimDiag_            = false;
    waitingControlPlTicks_         = 0U;
    f0DispState_                   = 0U;
    f0QuestTicks_                  = 0;
    f0WaitTicks_                   = 0U;
    verify10ReportLines_.clear();
    verify10TargetFrames_          = kDefaultVerify10Frames;
    verify10ArenaFrame_            = 0xFFFFFFFFU;
    verify10RefArenaFrame_         = 0xFFFFFFFFU;
    verify10CurArenaFrame_         = 0xFFFFFFFFU;
    verify10HasRef_                = false;
    verify10HasRefArena_           = false;
    verify10CurHasAnchorA_         = false;
    verify10CurHasArena_           = false;
    verify10FfMode_                = VerifyFfMode::Off;
    verify10TrialUsedTurbo_        = false;
    verify10TrialFfMode_           = TasFfMode::RenderSkip;
    verify10TrialSkipBase_         = 0ULL;
    renderSkipCtrl_.Reset();
    preserveComputeKeys_.Clear();
    simFpsWindowStartMs_           = 0ULL;
    simFpsWindowFrames_            = 0U;
    verify10TrialStartMs_          = 0ULL;
    verify10RefFpStatus_           = RefFpStatus::None;
    verify10RefFpCheckActive_      = false;
    verify10RefFpDiffFound_        = false;
    verify10RequireRefFp_          = false;
    verify10RefFpMatchedFrames_    = 0U;
    verify10RefFpTotalFrames_      = 0U;
    verify10RefFpFirstDiffFrame_   = 0U;
    verify10RefFpDetail_.clear();

    slowCadenceTick_               = 0ULL;
    virtualBaseMs_                 = 0ULL;
    virtualSimFrames_              = 0ULL;
    virtualBaseWallFrame_          = 0U;
    virtualClockAnchored_          = false;
    watchdogLastMainTicks_         = 0ULL;
    watchdogRechainAttempts_       = 0U;
    watchdogStaticWarned_          = false;
    lastPadTick_                   = 0ULL;
    lastKbTick_                    = 0ULL;
    lastMouseTick_                 = 0ULL;
    lastCmdTick_                   = 0ULL;
    lastCamTick_                   = 0ULL;
    lastActiveFrame_               = 0U;
    lastTickWasActiveSim_          = false;
    lastTickWasRecording_          = false;
    lastTickWasPlaying_            = false;
    lastTickWasLatchStep_          = false;
    pendingAutoPause_              = false;
    tasOwnsPause_                  = false;
    ResetInputPlaybackTrackers();

    preRestartPlayerPtr_           = 0U;
    restartStartMs_                = 0ULL;
    restartInactiveMs_             = 0ULL;
    restartReqId_                  = 0ULL;
    restartCmdIssuedMs_            = 0ULL;
    restartNextRetryMs_            = 0ULL;
    restartQuestId_                = addr::kQuestIdFatalis;
    preRestartLeaveSeq_            = 0U;
    preRestartEnterSeq_            = 0U;
    restartCmdResult_              = BETTERINQ_PENDING;
    restartRetryCount_             = 0U;
    restartAbortRetryCount_        = 0U;
    restartCmdDone_                = false;
    preRestartInQuest_             = false;
    restartWaitLogged_             = false;
    restartStage1NudgeSent_        = false;
    sawRestartActive_              = false;
    sawRestartLeave_               = false;
    sawLoadingAfterLeave_          = false;
    sawLoadingFallToZero_          = false;
    prevCmdAllowed_                = false;
    postRestartTurbo_              = false;
    postRestartHasFfTarget_        = false;
    postRestartFfTargetFrame_      = 0xFFFFFFFFU;
    restartRequestedBiqSetId_      = kBiqSetAuto;
    restartResolvedBiqSetId_       = kBiqSetSkip;
    restartResolvedBiqSetName_.clear();
    restartLoadoutPrepared_        = false;
    restartHubPouchRefillOnly_     = false;
    restartHubRefillItemStore_     = 0;
    restartHubRefillFood_          = 0;
    restartHubRefillLinkRadial_    = false;
    restartExternalBiq_            = false;
    sawHubReturnLeave_             = false;
    prevRecBiqRestartStage_        = -1;
    hubLoadoutSettleStartMs_       = 0ULL;
    hubLoadoutSettleMs_            = kDefaultHubLoadoutSettleMs;
    extBiqHubIdleSinceMs_          = 0ULL;
    extBiqHubIdleMs_               = kDefaultExtBiqHubIdleMs;
    questMismatchSinceMs_          = 0ULL;
    questMismatchGraceMs_          = kDefaultQuestMismatchGraceMs;
    lastAppliedBiqSetId_           = -1;
    lastObservedBiqActiveSet_      = -1;
    biqActiveSetPatchedToNone_     = false;
    biqSawPatchedNone_             = false;
    cachedShmBiqStatus_            = BetterINQ_Status{};
    lastShmBiqPollMs_              = 0ULL;
    lastShmBiqConnectTryMs_        = 0ULL;
    lastAutoSkipPulseTick_         = 0ULL;
    lastAutoSkipLogPath_           = 0;
    lastAutoSkipLogQuest_          = 0U;
    autoVerifyReadySinceMs_        = 0ULL;
    autoVerifyExitOnComplete_      = false;
    autoVerifyAutoSkipCgOverride_  = false;
    warnedNativeChatOpen_          = false;
    autoVerifyJob_                 = AutoVerifyJobConfig{};
    autoVerifyWarmupQuestId_       = addr::kQuestIdFatalis;
    autoVerifyWarmupTrials_        = 2U;
    autoVerifyWarmupFfMode_        = VerifyFfMode::Compare;
    customExitCb_                  = nullptr;
    customExitCtx_                 = nullptr;
    savedThreadNum_                = 0U;
    savedReqThreadNum_             = 0U;
    savedRngMode_                  = kMhwRngModeSelective;
    savedFpsLimit_                 = 60.0f;
    savedSwapInterval_             = 1U;
    savedFixedFrameRate_           = 0U;
    hasSavedThreadNum_             = false;
    hasSavedActiveThreadNum_       = false;
    hasSavedRngMode_               = false;
    hasSavedTurboSettings_         = false;
    savedUserShortcutPage_         = 0U;
    savedUserArenaShortcutPage_    = 0U;
    hasSavedUserShortcutPage_      = false;
    hasSavedUserArenaShortcutPage_ = false;
    hasSavedUserRngProfile_        = false;
    rngProfileCapturedAtF0_        = false;
    savedUserRngProfile_           = TasRngProfile{};
    tapeEditGen_.store(1ULL, std::memory_order_release);
    CancelCondStepInternal();
    condStepLastReason_.clear();
    condStepTriggered_             = false;
    condStepTimedOut_              = false;
    shmScratch_                    = TasShmBody{};
    lastPublishedSnap_             = TasTelemetrySnapshot{};
    hasLastPublishedSnap_          = false;
    shmDirty_                      = true;
    shmLastPublishMs_              = 0ULL;
    shmFpRingWriteCount_           = 0ULL;
    {
        std::lock_guard<std::mutex> lk(sweetspotMx_);
        sweetspotCfg_   = SweetspotConfig{};
        sweetspotStats_ = SweetspotStats{};
        sweetspotActive_.store(false, std::memory_order_release);
    }
    ResetTelemetryThreadCache();

    // Resolve tape directory under `<subPluginDir>\tas`
    const char* subDir = (host->GetSubPluginDir) ? host->GetSubPluginDir() : nullptr;
    if (subDir && subDir[0] != '\0') {
        tasDir_ = std::string(subDir) + "\\tas";
    } else {
        tasDir_ = "nativePC\\plugins\\mhw_rng\\tas";
    }
    MakeDirectoryRecursiveA(tasDir_);
    LoadConfigIni();
    LoadAutoVerifyJobIni();

    // Prewarm 2 frame pages (8,192 frames ~ 2.27 min) for zero-alloc recording start
    frames_.prewarmPages(2U);

    // Snapshot the 4 immutable `.rdata` `nPrim_post1`/`sPrimitive_postMove` compute sortKeys
    // once BEFORE installing Hook #8 (graceful empty fallback if page unmapped in offline tests).
    (void)ReadPreserveComputeKeysSEH(exeBase_, exeEnd_, preserveComputeKeys_);

    // Reset FF-MT runtime state (config mode/threads already loaded by LoadConfigIni).
    // IMPORTANT: Do NOT apply Patch P1 here on InitWorker! `mhw_rng.dll` initializes
    // plugins on a background thread while `sMhRender::move` -> `sUnit::draw` may
    // concurrently execute `0x1422290F0` (shifting `ret` from +0x0A to +0x0B under live
    // RIP=+0x0A would fetch `54 C3` = `push rsp; ret`). Patch P1 is applied lazily once
    // on the main sim thread inside `OnMainUpdateTiming` (top of frame, strictly outside
    // `sMhRender::move`).
    ffMtCtrl_.Deactivate();
    ffMtCtrl_.ResetTripwire();
    ffMtCtrl_.ResetCounters();
    {
        std::lock_guard<std::mutex> obsLk(ffMtObserverMx_);
        ffMtRngObserverHandle_.store(kMhwRngInvalidHandle, std::memory_order_release);
        ffMtObserverFailLogged_ = false;
    }
    {
        std::lock_guard<std::mutex> lk(profMx_);
        profFfMtBaseValid_       = false;
        profFfMtBase_            = FfMtStatusSnapshot{};
        profShadowCullSkipBase_  = 0ULL;
        profDrawModelSkipBase_   = 0ULL;
        profNetworkMoveSkipBase_ = 0ULL;
        profMatCbSkipBase_       = 0ULL;
        profEffDrawSkipBase_     = 0ULL;
        profInstDrawSkipBase_    = 0ULL;
        profWwiseSkipBase_       = 0ULL;
        profWwiseQ1DropBase_     = 0ULL;
        profWwiseWaitTicksBase_  = 0ULL;
        profLastClassReport_.clear();
    }
    wwiseQ1DropCount_.store(0ULL, std::memory_order_release);
    wwiseQ1MaxUsed_.store(0U, std::memory_order_release);
    wwiseWaitTicks_.store(0ULL, std::memory_order_release);
    wwiseWakeCount_.store(0ULL, std::memory_order_release);
    profActiveMoveLine_.store(0xFFFFFFFFU, std::memory_order_release);
    profClassCaptureLine_.store(0xFFFFFFFFU, std::memory_order_release);
    profClassCaptureRetries_ = 0U;
    for (std::size_t i = 0U; i < prof::kLevel2SpecCount; ++i) {
        profL2Ok_[i]     = false;
        profL2Hooked_[i] = false;
        profHookedL2Slot_[i].store(0U, std::memory_order_release);
    }
    savedSessionLocks_[0] = SavedSessionLock{};
    savedSessionLocks_[1] = SavedSessionLock{};
    joinBlockLockedMask_.store(0U, std::memory_order_release);
    hasSavedParallelContacts_          = false;
    savedParallelContacts_[0]          = 0U;
    savedParallelContacts_[1]          = 0U;
    savedParallelContacts_[2]          = 0U;
    parallelContactsNeutralizedLogged_ = false;
    lastNetMoveMs_ = 0ULL;
    l15PureJobs_.clear();
    l15SerialUnits_.clear();
    profFfMtWindowMaxEff_.store(1U, std::memory_order_release);
    profFfMtWindowTurboBlocked_.store(static_cast<std::uint8_t>(FfMtBlockReason::None), std::memory_order_release);
    ffMtScopeState_.Reset();
    ffMtMainTid_.store(0U, std::memory_order_release);
    patchP1Applied_.store(false, std::memory_order_release);
    patchP1AlreadyPatched_.store(false, std::memory_order_release);
    patchP1AttemptedOnMain_ = false;

    // Install all 31 verified hooks atomically; rollback cleanly on any failure
    const void* hookFns[addr::kHookCount] = {
        reinterpret_cast<const void*>(&TasEngine::Hook_MainUpdateTiming),
        reinterpret_cast<const void*>(&TasEngine::Hook_UnitSortMoveLine),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhPadMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhKeyboardMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_PlCmdCtrlUpdate),
        reinterpret_cast<const void*>(&TasEngine::Hook_CameraMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhMouseMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_ObjColConsumeContacts),
        reinterpret_cast<const void*>(&TasEngine::Hook_DispatchRenderWorkers),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhRenderMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_UmbraShadowCull),
        reinterpret_cast<const void*>(&TasEngine::Hook_UmbraCameraCull),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhSceneMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhSpeedTreeMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhUnitMoveAfterLine),
        reinterpret_cast<const void*>(&TasEngine::Hook_GuiObjEffectDraw),
        reinterpret_cast<const void*>(&TasEngine::Hook_UmbraShadowCull2),
        reinterpret_cast<const void*>(&TasEngine::Hook_BaseModelDrawModel),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhInstancingV50),
        reinterpret_cast<const void*>(&TasEngine::Hook_NetworkMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_UnitMoveLine),
        reinterpret_cast<const void*>(&TasEngine::Hook_BaseModelMatCb),
        reinterpret_cast<const void*>(&TasEngine::Hook_SpeedTreeMatCb),
        reinterpret_cast<const void*>(&TasEngine::Hook_EffEmitterDrawA),
        reinterpret_cast<const void*>(&TasEngine::Hook_EffEmitterDrawB),
        reinterpret_cast<const void*>(&TasEngine::Hook_InstancingLightCb),
        reinterpret_cast<const void*>(&TasEngine::Hook_SMhWwiseManagerMove),
        reinterpret_cast<const void*>(&TasEngine::Hook_WwiseQueue1Push)
    };

    // Pre-reserve ONE 128KB (32 x isolated 4KB W^X pages) arena inside the common +/-2GB
    // intersection of all 21 hooks so even late hot-reload (`0x1C0000000+`) succeeds in <1ms!
    std::uintptr_t minHookSite = exeBase_ + addr::kHookSpecs[0].rva;
    std::uintptr_t maxHookSite = minHookSite;
    for (std::size_t i = 1U; i < addr::kHookCount; ++i) {
        const std::uintptr_t s = exeBase_ + addr::kHookSpecs[i].rva;
        if (s < minHookSite) minHookSite = s;
        if (s > maxHookSite) maxHookSite = s;
    }
    const std::uintptr_t arenaBase = ReserveHookArena(minHookSite, maxHookSite);
    if (host_->Log) {
        host_->Log(selfId_, "[tas] Reserved shared 128KB hook arena @ 0x%llX (span 0x%llX..0x%llX)",
                   static_cast<unsigned long long>(arenaBase),
                   static_cast<unsigned long long>(minHookSite),
                   static_cast<unsigned long long>(maxHookSite));
    }

    std::uint32_t mask = 0U;
    for (std::size_t i = 0U; i < addr::kHookCount; ++i) {
        const HookSpec& spec = addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase_ + spec.rva;
        char err[256]{};
        if (!hooks_[i].Install(site, spec.prologue, spec.patchLen, hookFns[i], err, sizeof(err))) {
            if (host_->Log) {
                host_->Log(selfId_, "[tas] Hook #%zu (%s @ +0x%X) install FAILED: %s",
                           i, spec.name, spec.rva, err);
            }
            for (std::size_t j = i; j > 0U; --j) {
                hooks_[j - 1U].Uninstall(500U);
            }
            installedHookMask_.store(0U, std::memory_order_release);
            profL2Ready_.store(false, std::memory_order_release);
            return false;
        }
        mask |= (1U << i);
        if (host_->Log) {
            if (hooks_[i].WasChained()) {
                host_->Log(selfId_, "[tas] Hook #%zu (%s @ +0x%X, 5B) installed (chained -> 0x%llX, relay=0x%llX)",
                           i, spec.name, spec.rva,
                           static_cast<unsigned long long>(hooks_[i].ChainedTarget()),
                           static_cast<unsigned long long>(hooks_[i].RelayAddr()));
            } else {
                host_->Log(selfId_, "[tas] Hook #%zu (%s @ +0x%X, %uB) installed (vanilla, relay=0x%llX)",
                           i, spec.name, spec.rva, static_cast<unsigned>(spec.patchLen),
                           static_cast<unsigned long long>(hooks_[i].RelayAddr()));
            }
        }
    }
    installedHookMask_.store(mask, std::memory_order_release);

    // Fix #2a (#236/#237): Register MIRA v3.5 Pre-hook on cpObjCollision tie-break RNG
    // (`RVA 0x012DF4E9`) to isolate draws per TAS sim frame (`condId = activeSimFrame + 1U`,
    // passthrough when idle). Zero impact if host doesn't expose RegisterSlotHookEx.
    if (host_->structSize >= (offsetof(MhwRngHostApi, UnregisterSlotHookHandle) + sizeof(host_->UnregisterSlotHookHandle)) &&
        host_->RegisterSlotHookEx != nullptr) {
        MhwRngHookDesc desc{};
        desc.structSize = sizeof(MhwRngHookDesc);
        desc.rva        = addr::kRvaObjColTieBreakRng;
        desc.priority   = 0;
        desc.flags      = kMhwRngHookPre;
        desc.preFn      = &TasEngine::OnObjColTieBreakRngPre;
        desc.postFn     = nullptr;
        desc.userData   = this;
        objColRngHookHandle_ = host_->RegisterSlotHookEx(selfId_, &desc);
        if (host_->Log) {
            host_->Log(selfId_, "[tas] Registered cpObjCollision tie-break RNG condition hook @ +0x%X (handle=%u)",
                       addr::kRvaObjColTieBreakRng, objColRngHookHandle_);
        }
    }

    // FF-MT foreign-thread RNG tripwire observer is intentionally NOT registered at Init():
    // keeping mhw_rng.dll's `g_obsCount == 0` outside active FF-MT eliminates 15-core
    // `g_inFlightHookCalls` cache-line contention in normal multiplayer / Hub / Idle /
    // Recording / 1x Playback. `UpdateFfMtForTick` arms & disarms it strictly on demand
    // via `SyncFfMtTripwireObserverOnMainThread` (failing closed to serial if unavailable).

    // Attempt opportunistic Better-IN-Q session acquire (non-fatal if BetterINQ not loaded yet)
    if (betterInq_.EnsureConnected()) {
        if (host_->Log) host_->Log(selfId_, "[tas] Better-IN-Q ApiV1 session acquired.");
    } else if (host_->Log) {
        host_->Log(selfId_, "[tas] Better-IN-Q not connected at init (%s); will retry on restart.",
                   BetterInqClient::ResultName(betterInq_.LastAcquireError()));
    }

    // Start Phase-1A Dual-Channel IPC (64KB Seqlock SHM + Named Pipe RPC; non-fatal if unavailable)
    const std::uint32_t curPid = static_cast<std::uint32_t>(::GetCurrentProcessId());
    if (ipcServer_.Start(curPid, &TasEngine::DispatchIpcRpcStatic, this)) {
        if (host_->Log) {
            host_->Log(selfId_, "[tas] IPC server started (SHM=%s, Pipe=%s)",
                       ipcServer_.ShmName().c_str(), ipcServer_.PipeName().c_str());
        }
    } else if (host_->Log) {
        host_->Log(selfId_, "[tas] WARNING: IPC server failed to start (pid=%u); CLI still functional.", curPid);
    }

    initialized_.store(true, std::memory_order_release);
    PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
    return true;
}


void TasEngine::Shutdown() noexcept {
    if (!initialized_.exchange(false, std::memory_order_acq_rel)) return;

    shuttingDown_.store(true, std::memory_order_release);
    // Opt-in profiler: serialize against concurrent ProfStart/ProfStop and join sampler thread
    // BEFORE anything else so no code of this module keeps running once the DLL may be unmapped.
    {
        std::lock_guard<std::mutex> lifeLk(profLifecycleMx_);
        profEnabled_.store(false, std::memory_order_release);
        ProfStopSamplerThreadLocked(5000U, /*pinOnTimeout=*/true);
    }
    renderSkipCtrl_.ClearPendingSkips();
    renderSkipActive_.store(false, std::memory_order_release);
    lastNetMoveMs_ = 0ULL;
    ffMtCtrl_.Deactivate();
    liveSimFps_.store(0.0f, std::memory_order_release);
    CancelCondStepInternal();
    // Signal IPC pipe thread to stop early (non-blocking); join/unmap SHM ONLY AFTER
    // watchdog & all 9 hooks have quiescence-drained so no callback touches shmView_!
    ipcServer_.SignalStop();
    autoVerifyArmed_.store(false, std::memory_order_release);
    autoVerifyExitOnComplete_     = false;
    autoVerifyAutoSkipCgOverride_ = false;
    verify10RequireRefFp_         = false;
    customExitCb_                 = nullptr;
    customExitCtx_                = nullptr;
    mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
    determinismActive_.store(false, std::memory_order_release);
    hasActiveInjectFrame_.store(false, std::memory_order_release);
    inActiveSimTick_.store(false, std::memory_order_release);

    // 0. Drain any in-flight main-thread watchdog callback before touching hooks_
    for (std::uint32_t ms = 0U; ms < 500U && watchdogInFlight_.load(std::memory_order_acquire) > 0U; ++ms) {
        ::Sleep(1);
    }

    // 0b. Unregister MIRA RNG condition hook & on-demand FF-MT global observer cleanly before unloading
    if (objColRngHookHandle_ != kMhwRngInvalidHandle) {
        if (host_ &&
            host_->structSize >= (offsetof(MhwRngHostApi, UnregisterSlotHookHandle) + sizeof(host_->UnregisterSlotHookHandle)) &&
            host_->UnregisterSlotHookHandle != nullptr) {
            host_->UnregisterSlotHookHandle(selfId_, objColRngHookHandle_);
        }
        objColRngHookHandle_ = kMhwRngInvalidHandle;
    }
    (void)SyncFfMtTripwireObserverOnMainThread(false);

    // 1. Quiescence-unpatch & drain ALL 21 hooks FIRST so no sim thread can race
    //    and re-write Pause/Turbo/ThreadNum registers or mutate frames_ while we save/restore.
    for (std::size_t i = addr::kHookCount; i > 0U; --i) {
        const std::size_t idx = i - 1U;
        bool clean = false;
        if (idx == addr::kHookMainUpdateTiming) {
            std::lock_guard<std::mutex> lk(hook0Mx_);
            clean = hooks_[idx].Uninstall(500U);
        } else {
            clean = hooks_[idx].Uninstall(500U);
        }
        if (host_ && host_->Log) {
            if (hooks_[idx].LastUninstallPinned()) {
                host_->Log(selfId_,
                           "[tas] WARNING: Hook #%zu (%s) did not drain in-flight callers (inFlight=%u) — DLL pinned to prevent unmap crash!",
                           idx, addr::kHookSpecs[idx].name, hooks_[idx].InFlightCount());
            } else {
                host_->Log(selfId_, "[tas] Hook #%zu (%s) uninstalled (clean=%d)",
                           idx, addr::kHookSpecs[idx].name, clean ? 1 : 0);
            }
        }
    }
    installedHookMask_.store(0U, std::memory_order_release);
    (void)SyncFfMtTripwireObserverOnMainThread(false);
    profL2Ready_.store(false, std::memory_order_release);
    profActiveMoveLine_.store(0xFFFFFFFFU, std::memory_order_release);
    profClassCaptureLine_.store(0xFFFFFFFFU, std::memory_order_release);
    profClassCaptureRetries_ = 0U;
    unitQueueHelpersVerified_ = false;
    l15QueueDeferred_.clear();
    g_vfxActiveHost.store(nullptr, std::memory_order_release);
    for (std::size_t i = 0U; i < prof::kLevel2SpecCount; ++i) {
        profL2Ok_[i]     = false;
        profL2Hooked_[i] = false;
        profHookedL2Slot_[i].store(0U, std::memory_order_release);
    }

    // 1a. Restore Patch P1 ONLY if provably quiescent on the main sim thread and
    //     Hook #9 (`sMhRender::move`) did NOT pin. Off-main-thread restoration could
    //     race a live `sUnit::draw` worker at RIP=+0x0B -> restored `0xCC` (`int3`);
    //     leaving the self-contained `lock or [rcx+0x54], eax; ret` intact is 100% safe
    //     with zero reference to `rng_tas.dll`.
    const std::uint32_t savedMainTid = ffMtMainTid_.load(std::memory_order_acquire);
    const bool onMainThread = (savedMainTid != 0U) &&
                              (static_cast<std::uint32_t>(::GetCurrentThreadId()) == savedMainTid);
    if (patchP1Applied_.load(std::memory_order_acquire) && exeBase_ != 0U) {
        if (onMainThread && !hooks_[addr::kHookSMhRenderMove].LastUninstallPinned()) {
            const bool restoredP1 = RestorePatchP1AtomicSEH(exeBase_ + addr::kRvaStampCurFrameDrawnPassMask);
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Patch P1 (@ +0x%X) restored on main thread (ok=%d)",
                           addr::kRvaStampCurFrameDrawnPassMask, restoredP1 ? 1 : 0);
            }
        } else if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Patch P1 (@ +0x%X) left intact (onMain=%d, pinned=%d; self-contained lock or, zero DLL ref)",
                       addr::kRvaStampCurFrameDrawnPassMask,
                       onMainThread ? 1 : 0,
                       hooks_[addr::kHookSMhRenderMove].LastUninstallPinned() ? 1 : 0);
        }
    }
    patchP1Applied_.store(false, std::memory_order_release);
    patchP1AlreadyPatched_.store(false, std::memory_order_release);
    patchP1AttemptedOnMain_ = false;
    ffMtScopeState_.Reset();
    ffMtMainTid_.store(0U, std::memory_order_release);

    // 1b. Now that watchdog & all 8 hooks have drained, safely join IPC thread and unmap SHM
    ipcServer_.JoinAndCleanup();

    // 2. Auto-save any active AutoRec run OR unsaved manual recording before releasing buffers (#57 #1, #65)
    FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/true);
    AutoSaveRecordedTapeOnMainThread("shutdown");
    autoRecWatcherInit_              = false;
    autoRecSuppressedUntilNextQuest_ = false;
    autoRecMultiWarned_              = false;
    recSawInQuest_                   = false;
    recSawClear_                     = false;
    recSawFail_                      = false;
    if (verify10Active_.load(std::memory_order_acquire) &&
        verify10Trial_.load(std::memory_order_acquire) > 0U) {
        WriteVerify10ReportFile(false, "ABORTED_SHUTDOWN");
    }

    // 3. Now safely restore sMhMain pause / thread count / Turbo / VSync / RNG mode with zero hook contention.
    std::uintptr_t mhMain = cachedMhMain_.load(std::memory_order_acquire);
    if (!IsUserPtr(mhMain) && exeBase_) {
        (void)mhw_sdk::TryReadPtrSEH(exeBase_ + addr::kRvaSMhMainPtr, mhMain);
    }
    RestoreAllEngineOverrides(mhMain);
    testApplyLobbyTypeFn_ = nullptr;

    // 4. Release Better-IN-Q ApiV1 session cleanly before DLL unload.
    betterInq_.Shutdown();
    lastAppliedBiqSetId_       = -1;
    lastObservedBiqActiveSet_  = -1;
    biqActiveSetPatchedToNone_ = false;
    biqSawPatchedNone_         = false;
    restartLoadoutPrepared_    = false;
    cachedShmBiqStatus_        = BetterINQ_Status{};

    {
        std::lock_guard<std::mutex> lk(stateMx_);
        pendingCmds_.clear();
        frames_.freeAllPages();
        frameCount_.store(0U, std::memory_order_release);
        recFingerprints_.clear();
        recFpCount_.store(0U, std::memory_order_release);
        refFingerprints_.clear();
        refFpCount_.store(0U, std::memory_order_release);
        recSnaps_.clear();
        refSnaps_.clear();
        hasPrevPlaySnap_ = false;
        verify10RefStream_.clear();
        verify10CurStream_.clear();
        verify10RefSnaps_.clear();
        verify10CurSnaps_.clear();
        verify10ReportLines_.clear();
        tapeMarkers_.clear();
        latch_           = TasLatchState{};
        firstDivergence_ = TasFingerprintDiff{};
        hasFirstDivergence_.store(false, std::memory_order_release);
        latchReleasePending_.store(false, std::memory_order_release);
    }

    host_    = nullptr;
    selfId_  = 0U;
    exeBase_ = 0U;
    exeEnd_  = 0U;
}

void TasEngine::OnWorldEvent(const MhwRngCustomEvent* ev) noexcept {
    if (!ev || !ev->topic || shuttingDown_.load(std::memory_order_acquire)) return;
    if (std::strcmp(ev->topic, kMhwWorldEvQuestLeave) == 0 ||
        std::strcmp(ev->topic, kMhwWorldEvTitleReturn) == 0) {
        worldLeaveEvents_.fetch_add(1U, std::memory_order_release);
    } else if (std::strcmp(ev->topic, kMhwWorldEvQuestEnter) == 0) {
        worldEnterEvents_.fetch_add(1U, std::memory_order_release);
    }
}

void TasEngine::OnHostMainThreadTick(std::uint64_t /*tickSeq*/) noexcept {
    struct ScopedWatchdogGuard {
        std::atomic<std::uint32_t>& cnt;
        explicit ScopedWatchdogGuard(std::atomic<std::uint32_t>& c) noexcept : cnt(c) {
            cnt.fetch_add(1U, std::memory_order_acq_rel);
        }
        ~ScopedWatchdogGuard() noexcept {
            cnt.fetch_sub(1U, std::memory_order_acq_rel);
        }
    } guard(watchdogInFlight_);

    if (!initialized_.load(std::memory_order_acquire) ||
        shuttingDown_.load(std::memory_order_acquire)) {
        return;
    }

    const std::uint64_t curTicks = mainTimingTicks_.load(std::memory_order_acquire);
    if (curTicks != watchdogLastMainTicks_) {
        watchdogLastMainTicks_ = curTicks;
        watchdogStallTicks_.store(0U, std::memory_order_release);
        watchdogStaticWarned_ = false;
        return;
    }

    const std::uint32_t stall = watchdogStallTicks_.fetch_add(1U, std::memory_order_acq_rel) + 1U;

    // If Hook #0 is idle (e.g. title/loading screen), pump IPC & SHM cleanly from host main-thread tick
    if (stall >= 3U) {
        if (ipcServer_.PumpMainThreadRpc() > 0U) {
            shmDirty_ = true;
        }
        PublishShmOnMainThread(nullptr, nullptr, false);
    }

    // Normally wait 30 consecutive main-thread ticks (~0.5s) to be 100% certain Hook #0 is orphaned;
    // accelerate to 5 ticks (~83ms) when a user CLI command is actively waiting to drain.
    bool hasPending = false;
    if (stall >= 5U && stall < 30U) {
        std::lock_guard<std::mutex> lk(stateMx_);
        hasPending = !pendingCmds_.empty();
    }
    const std::uint32_t threshold = hasPending ? 5U : 30U;
    if (stall < threshold) {
        return;
    }

    watchdogStallTicks_.store(0U, std::memory_order_release);

    AtomicDetour& h0 = hooks_[addr::kHookMainUpdateTiming];
    bool patchIntact = false;
    std::uintptr_t intactSite = 0U;
    std::uint8_t live[8]{};
    std::size_t  liveLen = 0U;
    {
        std::lock_guard<std::mutex> lk(hook0Mx_);
        patchIntact = h0.MatchesInstalledPatchAtSite();
        intactSite  = h0.Site();
        if (!patchIntact) {
            (void)h0.ReadLiveSiteBytes(live, liveLen);
        }
    }
    if (patchIntact) {
        // Our E9 patch is still intact at sMain::updateTiming — do not churn hooks.
        if (!watchdogStaticWarned_ && host_ && host_->Log) {
            watchdogStaticWarned_ = true;
            host_->Log(selfId_,
                       "[tas] Watchdog: Hook #0 patch intact at 0x%llX but ticks stalled at %llu.",
                       static_cast<unsigned long long>(intactSite),
                       static_cast<unsigned long long>(curTicks));
        }
        return;
    }

    if (watchdogRechainAttempts_ >= 4U) {
        if (!watchdogStaticWarned_) {
            watchdogStaticWarned_ = true;
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Watchdog: Hook #0 still orphaned (ticks=%llu) after %u rechain attempts; giving up.",
                           static_cast<unsigned long long>(curTicks), watchdogRechainAttempts_);
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync(
                    "[tas] ERROR: Hook #0 (sMain::updateTiming) orphaned after %u rechain attempts (ticks=%llu).",
                    watchdogRechainAttempts_, static_cast<unsigned long long>(curTicks));
            }
        }
        return;
    }

    ++watchdogRechainAttempts_;

    const HookSpec& spec = addr::kHookSpecs[addr::kHookMainUpdateTiming];
    const std::uintptr_t site = exeBase_ + spec.rva;
    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] Watchdog: Hook #0 orphaned (ticks=%llu, live=%02X %02X %02X %02X %02X) — auto-rechaining (%u/4)...",
                   static_cast<unsigned long long>(curTicks),
                   live[0], live[1], live[2], live[3], live[4],
                   watchdogRechainAttempts_);
    }

    // Safely detach orphaned old relay (CAS fails harmlessly -> redirects old relay to old trampoline
    // & retains leaked 4KB page so zero UAF and zero recursion cycle), then atomically chain over the
    // live outer hook (e.g. cpuopt.dll MinHook TOCTOU overwrite), serialized against GetHook0Health via hook0Mx_ (P0-4).
    char err[256]{};
    bool installedOk = false;
    bool wasChained  = false;
    std::uintptr_t chainedTarget = 0U;
    std::uintptr_t relayAddr     = 0U;
    {
        std::lock_guard<std::mutex> lk(hook0Mx_);
        (void)h0.Uninstall(50U);
        installedOk = h0.Install(site, spec.prologue, spec.patchLen,
                                 reinterpret_cast<const void*>(&TasEngine::Hook_MainUpdateTiming),
                                 err, sizeof(err), /*allowChain=*/true);
        if (installedOk) {
            wasChained    = h0.WasChained();
            chainedTarget = h0.ChainedTarget();
            relayAddr     = h0.RelayAddr();
        }
    }

    if (installedOk) {
        installedHookMask_.fetch_or(1U << addr::kHookMainUpdateTiming, std::memory_order_release);
        hook0RechainCount_.fetch_add(1U, std::memory_order_release);
        watchdogStaticWarned_ = false;
        if (wasChained) {
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Watchdog: Hook #0 auto-rechained over 0x%llX (relay=0x%llX, attempt=%u).",
                           static_cast<unsigned long long>(chainedTarget),
                           static_cast<unsigned long long>(relayAddr),
                           watchdogRechainAttempts_);
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync(
                    "[tas] Watchdog recovered orphaned Hook #0 (chained -> 0x%llX).",
                    static_cast<unsigned long long>(chainedTarget));
            }
        } else {
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Watchdog: Hook #0 re-installed on vanilla site (relay=0x%llX, attempt=%u).",
                           static_cast<unsigned long long>(relayAddr),
                           watchdogRechainAttempts_);
            }
            if (host_ && host_->ChatPrintAsync) {
                host_->ChatPrintAsync("[tas] Watchdog recovered Hook #0 (re-installed on vanilla site).");
            }
        }
    } else {
        installedHookMask_.fetch_and(~(1U << addr::kHookMainUpdateTiming), std::memory_order_release);
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Watchdog: Hook #0 auto-rechain FAILED: %s", err);
        }
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync("[tas] ERROR: Hook #0 auto-rechain FAILED: %s", err);
        }
    }
}

// ============================================================================
//  Static Hook Dispatchers
// ============================================================================

void __fastcall TasEngine::Hook_MainUpdateTiming(std::uintptr_t mhMain) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookMainUpdateTiming];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<MainUpdateTimingFn>();
    if (!orig) return;
    if (d.IsShuttingDown() || self.shuttingDown_.load(std::memory_order_acquire)) {
        orig(mhMain);
        return;
    }
    const bool prof = self.profEnabled_.load(std::memory_order_relaxed);
    if (prof) self.ProfOnFrameStart(mhMain, _AddressOfReturnAddress());
    self.OnMainUpdateTiming(mhMain);
    if (prof) self.profMarks_.h0Exit = ProfNow();
}

void __fastcall TasEngine::Hook_UnitSortMoveLine(std::uintptr_t moveLine,
                                                 std::uintptr_t outJobArray,
                                                 std::uint32_t* outJobCount) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookUnitSortMoveLine];
    AtomicDetour::ScopedCall callGuard(d);
    const bool prof = self.profEnabled_.load(std::memory_order_relaxed) && self.ProfOnMainThread();
    if (prof) {
        const std::uint64_t t = ProfNow();
        if (self.profMarks_.sortFirstEnter == 0ULL) self.profMarks_.sortFirstEnter = t;
        ++self.profExtras_.sortCalls;
    }
    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        self.determinismActive_.load(std::memory_order_acquire)) {
        if (prof) self.profMarks_.sortLastExit = ProfNow();
        return; // Eliminate QPC-driven qsort unit reordering during TAS
    }
    const auto orig = d.Original<UnitSortMoveLineFn>();
    if (orig) orig(moveLine, outJobArray, outJobCount);
    if (prof) self.profMarks_.sortLastExit = ProfNow();
}

void __fastcall TasEngine::Hook_SMhPadMove(std::uintptr_t sMhPad) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookPadMove];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<SMhPadMoveFn>();
    if (!orig) return;
    if (d.IsShuttingDown() || self.shuttingDown_.load(std::memory_order_acquire)) {
        orig(sMhPad);
        return;
    }
    self.OnSMhPadMove(sMhPad);
    if (self.profEnabled_.load(std::memory_order_relaxed) && self.ProfOnMainThread()) {
        self.profMarks_.inputExit = ProfNow();
    }
}

void __fastcall TasEngine::Hook_SMhKeyboardMove(std::uintptr_t sMhKb) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookKeyboardMove];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<SMhKeyboardMoveFn>();
    if (!orig) return;
    if (self.profEnabled_.load(std::memory_order_relaxed) && self.ProfOnMainThread() &&
        self.profMarks_.kbEnter == 0ULL) {
        self.profMarks_.kbEnter = ProfNow();
    }
    if (d.IsShuttingDown() || self.shuttingDown_.load(std::memory_order_acquire)) {
        orig(sMhKb);
        return;
    }
    self.OnSMhKeyboardMove(sMhKb);
}

void __fastcall TasEngine::Hook_PlCmdCtrlUpdate(std::uintptr_t cmdCtrl) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookPlCmdCtrlUpdate];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<PlCmdCtrlUpdateFn>();
    if (!orig) return;
    if (d.IsShuttingDown() || self.shuttingDown_.load(std::memory_order_acquire)) {
        orig(cmdCtrl);
        return;
    }
    const bool prof = self.profEnabled_.load(std::memory_order_relaxed) && self.ProfOnMainThread();
    const std::uint64_t t0 = prof ? ProfNow() : 0ULL;
    self.OnPlCmdCtrlUpdate(cmdCtrl);
    if (prof) self.profExtras_.plCmdTicks += ProfNow() - t0;
}

void __fastcall TasEngine::Hook_CameraMove(std::uintptr_t camUnit) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookCameraMove];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<CameraMoveFn>();
    if (!orig) return;
    if (d.IsShuttingDown() || self.shuttingDown_.load(std::memory_order_acquire)) {
        orig(camUnit);
        return;
    }
    const bool prof = self.profEnabled_.load(std::memory_order_relaxed) && self.ProfOnMainThread();
    const std::uint64_t t0 = prof ? ProfNow() : 0ULL;
    self.OnCameraMove(camUnit);
    if (prof) self.profExtras_.camMoveTicks += ProfNow() - t0;
}

void __fastcall TasEngine::Hook_SMhMouseMove(std::uintptr_t sMhMouse) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookMouseMove];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<SMhMouseMoveFn>();
    if (!orig) return;
    orig(sMhMouse);
    if (d.IsShuttingDown() || self.shuttingDown_.load(std::memory_order_acquire)) return;
    self.OnSMhMouseMove(sMhMouse);
    if (self.profEnabled_.load(std::memory_order_relaxed) && self.ProfOnMainThread()) {
        self.profMarks_.inputExit = ProfNow();
    }
}

void __fastcall TasEngine::Hook_ObjColConsumeContacts(std::uintptr_t cpObjCol) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookObjColConsumeContacts];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<ObjColConsumeContactsFn>();
    if (!orig) return;
    // Opt-in profiler: top-level duration only (main thread), zero effect on the call itself.
    struct ProfContactsScope {
        TasEngine&    s;
        bool          counted = false;
        bool          top     = false;
        std::uint64_t t0      = 0ULL;
        explicit ProfContactsScope(TasEngine& e) noexcept : s(e) {
            if (s.profEnabled_.load(std::memory_order_relaxed) && s.ProfOnMainThread()) {
                counted = true;
                top     = (s.profContactsDepth_ == 0U);
                ++s.profContactsDepth_;
                if (top) t0 = ProfNow();
            }
        }
        ~ProfContactsScope() noexcept {
            if (!counted) return;
            if (s.profContactsDepth_ > 0U) --s.profContactsDepth_;
            if (top) {
                s.profExtras_.contactsTicks += ProfNow() - t0;
                ++s.profExtras_.contactsCalls;
            }
        }
    } profScope(self);
    if (!d.IsShuttingDown() && !self.shuttingDown_.load(std::memory_order_acquire) &&
        (self.IsActiveTasSimTickForHooks() || self.IsSweetspotSteeringActive())) {
        struct ScopedConsumeContext {
            int            prevDepth;
            bool           prevCombat;
            std::uintptr_t prevObjCol;
            explicit ScopedConsumeContext(bool isCombat, std::uintptr_t objCol) noexcept
                : prevDepth(g_consumeContactsDepth),
                  prevCombat(g_consumeContactsIsCombat),
                  prevObjCol(g_consumeContactsObjCol) {
                g_consumeContactsDepth    = prevDepth + 1;
                g_consumeContactsIsCombat = isCombat;
                g_consumeContactsObjCol   = objCol;
            }
            ~ScopedConsumeContext() noexcept {
                g_consumeContactsDepth    = prevDepth;
                g_consumeContactsIsCombat = prevCombat;
                g_consumeContactsObjCol   = prevObjCol;
            }
        };
        const bool isCombat = IsCombatCollisionSEH(self.exeBase_, self.exeEnd_, cpObjCol);
        ScopedConsumeContext ctxGuard(isCombat, cpObjCol);
        orig(cpObjCol);
        return;
    }
    orig(cpObjCol);
}

bool ReadPreserveComputeKeysSEH(std::uintptr_t exeBase,
                                std::uintptr_t exeEnd,
                                PreserveComputeKeySet& outKeys) noexcept {
    outKeys.Clear();
    constexpr std::uint32_t kIndices[kMaxPreserveComputeKeys] = {
        addr::kDrawPassIdxPrimPostMove,
        addr::kDrawPassIdxNPrimUpdate,
        addr::kDrawPassIdxNPrimReflPass,
        addr::kDrawPassIdxNPrimLightPass
    };
    const std::size_t tableBytes = static_cast<std::size_t>(addr::kDrawPassTableMinDwords) * sizeof(std::uint32_t);
    if (!exeBase || exeBase + addr::kRvaDrawPassKeyTable + tableBytes > exeEnd) return false;
    __try {
        const auto* table = reinterpret_cast<const std::uint32_t*>(exeBase + addr::kRvaDrawPassKeyTable);
        for (std::uint32_t idx : kIndices) {
            const std::uint32_t drawPass = table[idx];
            const std::uint32_t subKey   = table[idx + 1U];
            outKeys.Add(PreserveComputeKeySet::PackSortKey(drawPass, subKey));
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outKeys.Clear();
        return false;
    }
}

bool ReadRenderParityAndBusySEH(std::uintptr_t exeBase,
                                std::uintptr_t exeEnd,
                                std::uint32_t& outParity,
                                bool& outBusy) noexcept {
    outParity = 0U;
    outBusy   = false;
    if (!exeBase || exeBase + addr::kRvaSMhRenderPtr + sizeof(std::uintptr_t) > exeEnd) return false;
    __try {
        const std::uintptr_t sMhRender = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhRenderPtr);
        if (!IsUserPtr(sMhRender)) return false;
        outParity = *reinterpret_cast<const std::uint32_t*>(sMhRender + addr::kOffRenderDrawBufParity) & 1U;
        outBusy   = (*reinterpret_cast<const std::uint8_t*>(sMhRender + addr::kOffRenderBusy) != 0U);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outParity = 0U;
        outBusy   = false;
        return false;
    }
}

bool ReadRenderDispatchMetaSEH(std::uintptr_t exeBase,
                               std::uintptr_t exeEnd,
                               std::uintptr_t sMhRender,
                               std::uint32_t& outCurParity,
                               bool& outParallel,
                               bool& outIsD3D12) noexcept {
    outCurParity = 0U;
    outParallel  = true;
    outIsD3D12   = false;
    if (!IsUserPtr(sMhRender)) return false;
    if (!exeBase || exeBase + addr::kRvaIsD3D12Flag + 1U > exeEnd) return false;
    __try {
        outCurParity = *reinterpret_cast<const std::uint32_t*>(sMhRender + addr::kOffRenderDrawBufParity) & 1U;
        outParallel  = (*reinterpret_cast<const std::uint8_t*>(sMhRender + addr::kOffRenderParallel) != 0U);
        outIsD3D12   = (*reinterpret_cast<const std::uint8_t*>(exeBase + addr::kRvaIsD3D12Flag) != 0U);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool NeutralizeRenderDrawListsSEH(std::uintptr_t sMhRender,
                                  std::uint32_t readParity,
                                  bool isD3D12,
                                  const PreserveComputeKeySet* preserveComputeKeys,
                                  DrawNeutralizeStats& outStats) noexcept {
    outStats = DrawNeutralizeStats{};
    if (!IsUserPtr(sMhRender)) return false;
    __try {
        if (isD3D12) {
            const std::uintptr_t flatPtr = *reinterpret_cast<const std::uintptr_t*>(
                sMhRender + addr::kOffRenderDx12FlatEntries);
            const std::uint32_t flatCnt = *reinterpret_cast<const std::uint32_t*>(
                sMhRender + addr::kOffRenderDx12FlatCount);
            if (IsUserPtr(flatPtr) && flatCnt > 0U) {
                outStats = NeutralizeDrawEntriesDx12(
                    reinterpret_cast<DrawCmdEntry*>(flatPtr), flatCnt, &IsUserPtr, preserveComputeKeys);
            }
        } else {
            const std::size_t p = static_cast<std::size_t>(readParity & 1U);
            const std::uintptr_t listPtr = *reinterpret_cast<const std::uintptr_t*>(
                sMhRender + addr::kOffRenderDrawEntries + p * sizeof(std::uintptr_t));
            const std::uint32_t listCnt = *reinterpret_cast<const std::uint32_t*>(
                sMhRender + addr::kOffRenderDrawEntryCount + p * sizeof(std::uint32_t));
            if (IsUserPtr(listPtr) && listCnt > 0U) {
                outStats = NeutralizeDrawEntriesDx11(
                    reinterpret_cast<DrawCmdEntry*>(listPtr), listCnt, &IsUserPtr, preserveComputeKeys);
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void __fastcall TasEngine::Hook_DispatchRenderWorkers(std::uintptr_t sMhRender) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookDispatchRenderWorkers];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<DispatchRenderWorkersFn>();
    if (!orig) return;

    struct ProfDispatchScope {
        TasEngine&    s;
        bool          on;
        bool          isMain;
        std::uint64_t t0;
        explicit ProfDispatchScope(TasEngine& e) noexcept
            : s(e), on(e.profEnabled_.load(std::memory_order_relaxed)), isMain(false), t0(0ULL) {
            if (on) {
                isMain = s.ProfOnMainThread();
                if (!isMain) s.profRenderThreadActive_.store(true, std::memory_order_relaxed);
                t0 = ProfNow();
            }
        }
        ~ProfDispatchScope() noexcept {
            if (!on) return;
            const std::uint64_t dt = ProfNow() - t0;
            if (isMain) {
                s.profExtras_.dispatchMainTicks += dt;
                ++s.profExtras_.dispatchMainCalls;
            } else {
                s.profRenderThreadActive_.store(false, std::memory_order_relaxed);
                s.profRenderDispTicks_.fetch_add(dt, std::memory_order_relaxed);
                s.profRenderDispCalls_.fetch_add(1ULL, std::memory_order_relaxed);
            }
        }
    } profDispatch(self);

    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        IsUserPtr(sMhRender)) {
        std::uint32_t curParity = 0U;
        bool parallel = true;
        bool isD3D12  = false;
        if (ReadRenderDispatchMetaSEH(self.exeBase_, self.exeEnd_, sMhRender,
                                      curParity, parallel, isD3D12) &&
            self.renderSkipCtrl_.ConsumeDispatchSkip(curParity, parallel)) {
            const std::uint32_t readParity = RenderSkipController::ComputeReadParity(curParity, parallel);
            DrawNeutralizeStats stats{};
            (void)NeutralizeRenderDrawListsSEH(sMhRender, readParity, isD3D12, &self.preserveComputeKeys_, stats);
        }
    }

    // ALWAYS forward to orig(sMhRender): DX12 workers/barriers/cmdList closes, DX11 executor,
    // System_CopyToBackBuffer (sortKey == 0x8FFFFFFF), and SPL/ImGui run 100% vanilla.
    orig(sMhRender);
}

// ---- Hooks #9..#14: Deterministic Scope-MT Fast-Forward Wrappers ----

void __fastcall TasEngine::Hook_SMhRenderMove(std::uintptr_t sMhRender) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookSMhRenderMove];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<SMhRenderMoveFn>();
    if (!orig) return;

    std::atomic<std::uintptr_t>* profSlot = nullptr;
    if (self.profEnabled_.load(std::memory_order_relaxed) && self.ProfOnMainThread()) {
        const int l2Idx = prof::FindLevel2SpecForSite(0x01AF3E0DU);
        if (l2Idx >= 0) profSlot = &self.profHookedL2Slot_[l2Idx];
    }

    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        self.ffMtCtrl_.AllowsRenderMove(self.IsPatchP1Active()) &&
        static_cast<std::uint32_t>(::GetCurrentThreadId()) == self.ffMtMainTid_.load(std::memory_order_relaxed)) {
        const std::uintptr_t mhMain = self.cachedMhMain_.load(std::memory_order_acquire);
        const std::uint32_t  effThr = self.ffMtCtrl_.EffectiveThreads();
        bool raised = false;
        InvokeMainThreadScope1ArgSEH(orig, sMhRender, mhMain, effThr,
                                     &self.ffMtScopeState_, kFfMtScopeRenderMove, raised, profSlot);
        if (raised) self.ffMtCtrl_.NoteScopeEntry(kFfMtScopeRenderMove);
        return;
    }
    if (profSlot) {
        Invoke1ArgWithProfSlotSEH(orig, sMhRender, profSlot);
        return;
    }
    orig(sMhRender);
}

std::uint8_t __fastcall TasEngine::Hook_UmbraShadowCull(std::uintptr_t sUmbra,
                                                        std::uintptr_t camData,
                                                        std::uintptr_t shadowData) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookUmbraShadowCull];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<UmbraShadowCullFn>();
    if (!orig) return 0U;

    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire)) {
        // P2-A: strictly on non-preview ff_mode=skip frames, shadow Umbra culling has zero
        // impact on cUnit+0x54 gameplay masks (sInstancing tests bit 1 only; uModel/uSpeedTree
        // test bit 1 only; uMhEffect+0x50 is unread in move). Return 0 cleanly so [cDraw+0x190]&2==0.
        if (self.renderSkipCtrl_.ShouldSkipQueuedThisTick()) {
            self.renderSkipCtrl_.NoteShadowCullSkipped();
            return 0U;
        }
        // Preview frames or ff_mode=render: preserve 4-thread UmbraShadow MT behavior!
        if (self.ffMtCtrl_.AllowsTier1a() &&
            static_cast<std::uint32_t>(::GetCurrentThreadId()) == self.ffMtMainTid_.load(std::memory_order_relaxed)) {
            const std::uint32_t effThr = self.ffMtCtrl_.EffectiveThreads();
            bool raised = false;
            const std::uint8_t ret = InvokeUmbraShadowScopeSEH(orig, sUmbra, camData, shadowData,
                                                               effThr, &self.ffMtScopeState_, raised);
            if (raised) self.ffMtCtrl_.NoteScopeEntry(kFfMtScopeUmbraShadow);
            return ret;
        }
    }
    return orig(sUmbra, camData, shadowData);
}

std::uint8_t __fastcall TasEngine::Hook_UmbraCameraCull(std::uintptr_t sUmbra,
                                                        std::uintptr_t camData) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookUmbraCameraCull];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<UmbraCameraCullFn>();
    if (!orig) return 0U;

    // Strictly Tier 1b ONLY (Tier 1a keeps cameraCull serial!)
    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        self.ffMtCtrl_.AllowsTier1b() &&
        static_cast<std::uint32_t>(::GetCurrentThreadId()) == self.ffMtMainTid_.load(std::memory_order_relaxed)) {
        const std::uint32_t effThr = self.ffMtCtrl_.EffectiveThreads();
        bool raised = false;
        const std::uint8_t ret = InvokeUmbraCameraScopeSEH(orig, sUmbra, camData,
                                                           effThr, &self.ffMtScopeState_, raised);
        if (raised) self.ffMtCtrl_.NoteScopeEntry(kFfMtScopeUmbraCamera);
        return ret;
    }
    return orig(sUmbra, camData);
}

void __fastcall TasEngine::Hook_SMhSceneMove(std::uintptr_t sMhScene) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookSMhSceneMove];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<SMhSceneMoveFn>();
    if (!orig) return;

    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        self.ffMtCtrl_.AllowsTier1a() &&
        static_cast<std::uint32_t>(::GetCurrentThreadId()) == self.ffMtMainTid_.load(std::memory_order_relaxed)) {
        const std::uintptr_t mhMain = self.cachedMhMain_.load(std::memory_order_acquire);
        const std::uint32_t  effThr = self.ffMtCtrl_.EffectiveThreads();
        bool raised = false;
        InvokeMainThreadScope1ArgSEH(orig, sMhScene, mhMain, effThr,
                                     &self.ffMtScopeState_, kFfMtScopeSceneMove, raised);
        if (raised) self.ffMtCtrl_.NoteScopeEntry(kFfMtScopeSceneMove);
        return;
    }
    orig(sMhScene);
}

void __fastcall TasEngine::Hook_SMhSpeedTreeMove(std::uintptr_t sMhSpeedTree) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookSMhSpeedTreeMove];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<SMhSpeedTreeMoveFn>();
    if (!orig) return;

    std::atomic<std::uintptr_t>* profSlot = nullptr;
    if (self.profEnabled_.load(std::memory_order_relaxed) && self.ProfOnMainThread()) {
        const int l2Idx = prof::FindLevel2SpecForSite(0x01AF3D76U);
        if (l2Idx >= 0) profSlot = &self.profHookedL2Slot_[l2Idx];
    }

    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        self.ffMtCtrl_.AllowsTier1a() &&
        static_cast<std::uint32_t>(::GetCurrentThreadId()) == self.ffMtMainTid_.load(std::memory_order_relaxed)) {
        const std::uintptr_t mhMain = self.cachedMhMain_.load(std::memory_order_acquire);
        const std::uint32_t  effThr = self.ffMtCtrl_.EffectiveThreads();
        bool raised = false;
        InvokeMainThreadScope1ArgSEH(orig, sMhSpeedTree, mhMain, effThr,
                                     &self.ffMtScopeState_, kFfMtScopeSpeedTree, raised, profSlot);
        if (raised) self.ffMtCtrl_.NoteScopeEntry(kFfMtScopeSpeedTree);
        return;
    }
    if (profSlot) {
        Invoke1ArgWithProfSlotSEH(orig, sMhSpeedTree, profSlot);
        return;
    }
    orig(sMhSpeedTree);
}

bool TasEngine::ShouldParallelizeUnitMoveAfterLineOnMainThread(std::uintptr_t sUnit,
                                                               std::uint32_t lineIdx) const noexcept {
    if (lineIdx >= kFfMtMoveLineMax || exeBase_ == 0U) return false;
    std::uintptr_t head  = 0U;
    std::uint32_t  flags = 0U;
    std::uint16_t  count = 0U;
    if (!ReadUnitMoveLineMetaSEH(sUnit, lineIdx, head, flags, count)) {
        return false; // Fail-safe to serial if unreadable
    }
    // Mirror `sMhUnit.v50 @ 0x14221B400` early-outs & serial guards:
    //   - disabled line: `(flags >> 3) & 1`
    //   - empty line: `head == 0`
    //   - serial-only line: `(flags & 1) == 0`
    //   - fewer than 2 units: `count < 2`
    if (head == 0U || count < 2U || (flags & 1U) == 0U || ((flags >> 3U) & 1U) != 0U) {
        return false;
    }
    // Directly scan qualifying parallel line for `uWaterWave` (`vft RVA 0x03523AD0`) —
    // zero cache aliasing even on mid-list swap with identical (head, tail, count).
    bool hasWw = false;
    if (!ScanUnitLineForWaterWaveSEH(head, exeBase_ + addr::kRvaWaterWaveVft, hasWw) || hasWw) {
        return false;
    }
    return true;
}

void __fastcall TasEngine::Hook_SMhUnitMoveAfterLine(std::uintptr_t sUnit, std::uint32_t lineIdx) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookSMhUnitMoveAfterLine];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<SMhUnitMoveAfterLineFn>();
    if (!orig) return;

    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        self.ffMtCtrl_.AllowsTier1a() &&
        IsUnitMoveAfterLineStaticAllowed(lineIdx) &&
        static_cast<std::uint32_t>(::GetCurrentThreadId()) == self.ffMtMainTid_.load(std::memory_order_relaxed) &&
        self.ShouldParallelizeUnitMoveAfterLineOnMainThread(sUnit, lineIdx)) {
        const std::uintptr_t mhMain = self.cachedMhMain_.load(std::memory_order_acquire);
        const std::uint32_t  effThr = self.ffMtCtrl_.EffectiveThreads();
        bool raised = false;
        InvokeUnitMoveAfterScopeSEH(orig, sUnit, lineIdx, mhMain, effThr, &self.ffMtScopeState_, raised);
        if (raised) self.ffMtCtrl_.NoteScopeEntry(kFfMtScopeUnitMoveAfter);
        return;
    }
    orig(sUnit, lineIdx);
}

// ---- Hook #15: cGUIObjEffect::vft+0x78 (`0x140B964A0`) — Render-only VFX TLS Scope ----
void __fastcall TasEngine::Hook_GuiObjEffectDraw(std::uintptr_t guiObjEffect,
                                                 std::uintptr_t guiDrawCtx) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookGuiObjEffectDraw];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<GuiObjEffectDrawFn>();
    if (!orig) return;

    // Ultra-fast single acquire load when outside FF-MT scopes (100% of 1x / Record / Idle / serial sim)
    if (d.IsShuttingDown() ||
        self.shuttingDown_.load(std::memory_order_acquire) ||
        self.ffMtScopeState_.Depth() == 0U) {
        orig(guiObjEffect, guiDrawCtx);
        return;
    }

    const bool useFastBypass = (self.ffMtScopeState_.ActiveMask() == FfMtScopeBit(kFfMtScopeRenderMove));
    InvokeGuiObjEffectDrawSEH(orig, guiObjEffect, guiDrawCtx, &g_guiObjEffectDrawDepth,
                              useFastBypass ? self.host_ : nullptr);
}

// ---- Hook #16: sUmbra::shadowCull2 (`0x1426E44C0`) — Non-Preview Skip + 4T Preview MT ----
std::uint8_t __fastcall TasEngine::Hook_UmbraShadowCull2(std::uintptr_t sUmbra,
                                                         std::uintptr_t camData,
                                                         std::uintptr_t shadowData) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookUmbraShadowCull2];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<UmbraShadowCullFn>();
    if (!orig) return 0U;

    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire)) {
        if (self.renderSkipCtrl_.ShouldSkipQueuedThisTick()) {
            self.renderSkipCtrl_.NoteShadowCullSkipped();
            return 0U;
        }
        if (self.ffMtCtrl_.AllowsTier1a() &&
            static_cast<std::uint32_t>(::GetCurrentThreadId()) == self.ffMtMainTid_.load(std::memory_order_relaxed)) {
            const std::uint32_t effThr = self.ffMtCtrl_.EffectiveThreads();
            bool raised = false;
            const std::uint8_t ret = InvokeUmbraShadowScopeSEH(orig, sUmbra, camData, shadowData,
                                                               effThr, &self.ffMtScopeState_, raised);
            if (raised) self.ffMtCtrl_.NoteScopeEntry(kFfMtScopeUmbraShadow);
            return ret;
        }
    }
    return orig(sUmbra, camData, shadowData);
}

// ---- Hook #17: uBaseModel::drawModel (`0x14222E630`, vft+0x1A0) — Non-Preview `cDraw` Command Strip ----
void __fastcall TasEngine::Hook_BaseModelDrawModel(std::uintptr_t model,
                                                   std::uintptr_t cDraw,
                                                   std::uintptr_t modelRes,
                                                   std::uintptr_t matRes,
                                                   std::uintptr_t drawCtx) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookBaseModelDrawModel];
    AtomicDetour::ScopedCall callGuard(d);

    // Single atomic load fast-path: strictly skips mesh cDraw recording ONLY on non-preview
    // ff_mode=skip frames while preserving 0x142231AC0 cull, vft+0x150/0x142236DF0 bone ring,
    // 0x1422290F0 cUnit+0x54 stamp, sCamera RNG, nPrim, and preview frames.
    if (self.renderSkipCtrl_.ShouldSkipQueuedThisTick() &&
        !d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire)) {
        self.renderSkipCtrl_.NoteDrawModelSkipped();
        return;
    }

    const auto orig = d.Original<BaseModelDrawModelFn>();
    if (orig) {
        orig(model, cDraw, modelRes, matRes, drawCtx);
    }
}

// ---- Hook #18: sMhInstancing.v50 (`0x1422E2210`) — Tier 1a/1b Scoped-MT ----
void __fastcall TasEngine::Hook_SMhInstancingV50(std::uintptr_t sMhInstancing) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookSMhInstancingV50];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<SMhInstancingV50Fn>();
    if (!orig) return;

    std::atomic<std::uintptr_t>* profSlot = nullptr;
    if (self.profEnabled_.load(std::memory_order_relaxed) && self.ProfOnMainThread()) {
        const int l2Idx = prof::FindLevel2SpecForSite(0x01AF3D69U);
        if (l2Idx >= 0) profSlot = &self.profHookedL2Slot_[l2Idx];
    }

    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        self.ffMtCtrl_.AllowsTier1a() &&
        static_cast<std::uint32_t>(::GetCurrentThreadId()) == self.ffMtMainTid_.load(std::memory_order_relaxed)) {
        const std::uintptr_t mhMain = self.cachedMhMain_.load(std::memory_order_acquire);
        const std::uint32_t  effThr = self.ffMtCtrl_.EffectiveThreads();
        bool raised = false;
        InvokeMainThreadScope1ArgSEH(orig, sMhInstancing, mhMain, effThr,
                                     &self.ffMtScopeState_, kFfMtScopeInstancingV50, raised, profSlot);
        if (raised) self.ffMtCtrl_.NoteScopeEntry(kFfMtScopeInstancingV50);
        return;
    }
    if (profSlot) {
        Invoke1ArgWithProfSlotSEH(orig, sMhInstancing, profSlot);
        return;
    }
    orig(sMhInstancing);
}

// ---- Hook #19: sNetwork::move (`0x1422ADAE0`) — Dual-Tier Non-Preview Throttle ----
// Tier 1 (Strictly Offline — all 4 session slots offline): skip unconditionally on non-preview FF ticks.
// Tier 2 (Solo quest in Online Steam Lobby — >=1 session online & !IsMultiplayerQuestLive()):
//   rate-limit to 10 Hz (`kNetMoveOnlineLobbyIntervalMs = 100 ms` wall-clock) so Steamworks
//   `RunCallbacks` + lobby heartbeats stay well inside Steam's 30s timeout while cutting CPU ~93%.
// Multiplayer quest (`IsMultiplayerQuestLive()`), preview frames, non-FF, or SEH fault: passthrough.
void __fastcall TasEngine::Hook_NetworkMove(std::uintptr_t sNet) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookNetworkMove];
    AtomicDetour::ScopedCall callGuard(d);

    const bool skipTick = self.renderSkipCtrl_.ShouldSkipQueuedThisTick() &&
                          !d.IsShuttingDown() &&
                          !self.shuttingDown_.load(std::memory_order_acquire);
    if (skipTick) {
        if (!self.IsMultiplayerQuestLive()) {
            const NetSessionStatus netSt = ClassifyNetworkSessionSEH(sNet);
            if (netSt == NetSessionStatus::StrictlyOffline) {
                self.renderSkipCtrl_.NoteNetworkMoveSkipped();
                return;
            }
            if (netSt == NetSessionStatus::OnlineSession) {
                const std::uint64_t nowMs = ::GetTickCount64();
                if (self.lastNetMoveMs_ != 0ULL &&
                    nowMs >= self.lastNetMoveMs_ &&
                    (nowMs - self.lastNetMoveMs_) < kNetMoveOnlineLobbyIntervalMs) {
                    self.renderSkipCtrl_.NoteNetworkMoveSkipped();
                    return;
                }
                self.lastNetMoveMs_ = nowMs;
            }
        } else {
            self.lastNetMoveMs_ = 0ULL;
        }
    } else if (!self.renderSkipCtrl_.IsActive()) {
        self.lastNetMoveMs_ = 0ULL;
    } else {
        // Active ff_mode=skip preview frame: update throttle clock after running orig so the
        // immediately following non-preview tick doesn't double-poll sNetwork::move 7ms later.
        self.lastNetMoveMs_ = ::GetTickCount64();
    }

    const auto orig = d.Original<NetworkMoveFn>();
    if (orig) {
        orig(sNet);
    }
}

namespace {
bool ProfResolveUnitDtiNameSEH(std::uintptr_t exeBase,
                               std::uintptr_t exeEnd,
                               std::uintptr_t unit,
                               char outName[64],
                               std::uintptr_t& outVft) noexcept;
} // namespace

// ---- Hook #20: sUnit::moveLine (`0x14221ACE0`) — Line 15 Split-Pass MT & 1-shot Class Micro-Profiler ----
void __fastcall TasEngine::Hook_UnitMoveLine(std::uintptr_t sUnit, std::uint32_t lineIdx) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookUnitMoveLine];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<UnitMoveLineFn>();
    if (!orig) return;

    const bool shuttingDown = d.IsShuttingDown() || self.shuttingDown_.load(std::memory_order_acquire);
    const std::uint32_t curTid = static_cast<std::uint32_t>(::GetCurrentThreadId());
    const bool onMainThread = (curTid == self.ffMtMainTid_.load(std::memory_order_relaxed)) ||
                              (curTid == self.profMainTid_.load(std::memory_order_relaxed));

    // Track active MoveLine for [C] sampler while profiler is ON (zero cost when OFF).
    struct ActiveLineGuard {
        std::atomic<std::uint32_t>* slot = nullptr;
        ~ActiveLineGuard() noexcept {
            if (slot) slot->store(0xFFFFFFFFU, std::memory_order_relaxed);
        }
    } activeLineGuard;
    if (!shuttingDown && onMainThread && self.profEnabled_.load(std::memory_order_relaxed)) {
        self.profActiveMoveLine_.store(lineIdx, std::memory_order_relaxed);
        activeLineGuard.slot = &self.profActiveMoveLine_;
    }

    if (shuttingDown || !onMainThread || lineIdx >= kFfMtMoveLineMax) {
        orig(sUnit, lineIdx);
        return;
    }

    // Fast-path: check 1-shot `$rng tas prof classes <line>` and Split-Pass MT (L15/L10 + opt-in L19/L34 VFX).
    const bool wantProfClasses = (self.profClassCaptureLine_.load(std::memory_order_acquire) == lineIdx);
    const bool isCoreSplitLine = (lineIdx == kFfMtLine15Index) || (lineIdx == kFfMtLine10Index);
    const bool isVfxSplitLine  = (lineIdx == kFfMtLine19Index) || (lineIdx == kFfMtLine34Index);
    const bool mtReady         = !wantProfClasses &&
                                 self.ffMtCtrl_.AllowsTier1a() &&
                                 (self.ffMtCtrl_.EffectiveThreads() >= kFfMtMinThreads);
    const bool wantCoreSplitMt = isCoreSplitLine && mtReady;
    const bool wantVfxSplitMt  = isVfxSplitLine && mtReady &&
                                 self.ffMtCtrl_.VfxLinesEnabled() &&
                                 self.IsRngTakeoverActiveForFfMt();

    if (!wantProfClasses && !wantCoreSplitMt && !wantVfxSplitMt) {
        orig(sUnit, lineIdx);
        return;
    }

    const std::uintptr_t mhMain = self.cachedMhMain_.load(std::memory_order_acquire);
    UnitMoveLineHeaderInfo hdr{};
    if (!ReadUnitMoveLineHeaderSEH(mhMain, sUnit, lineIdx, hdr)) {
        orig(sUnit, lineIdx);
        return;
    }
    if (hdr.skipLine) {
        return;
    }

    const UnitGenericMoveFn genMoveFn = self.testUnitGenericMoveFn_
        ? self.testUnitGenericMoveFn_
        : ((self.exeBase_ != 0U)
               ? reinterpret_cast<UnitGenericMoveFn>(self.exeBase_ + addr::kRvaUnitGenericMove)
               : nullptr);
    const ExecuteJobFn execJobFn = self.testExecuteJobFn_
        ? self.testExecuteJobFn_
        : ((self.exeBase_ != 0U)
               ? reinterpret_cast<ExecuteJobFn>(self.exeBase_ + addr::kRvaMainExecuteJob)
               : nullptr);

    // ---- Mode 1: 1-shot Opt-in Per-Class CPU Micro-Profiler (`$rng tas prof classes <line>`) ----
    if (wantProfClasses) {
        const std::uint64_t qpcFreq = GetQpcFreqCached();
        if (!hdr.queuesEmpty) {
            // Wait up to 8 frames for a clean (no-spawn/no-kill) frame for 100ns QPC precision;
            // on retry 8 (e.g. VFX lines spawning every frame), fall back to before/after cUnit+0x28 delta.
            if (self.profClassCaptureRetries_ < 8U) {
                ++self.profClassCaptureRetries_;
                orig(sUnit, lineIdx);
                return;
            }
            struct PreSnap {
                std::uintptr_t unit;
                std::uint32_t  us;
                std::uint32_t  cnt;
            };
            std::vector<PreSnap> pre;
            pre.reserve(256U);
            std::uintptr_t cur = hdr.head;
            for (std::uint32_t iter = 0U; iter < 4096U && cur != 0U; ++iter) {
                std::uint32_t uUs = 0U, uCnt = 0U;
                std::uintptr_t nxt = 0U;
                if (!ReadUnitPerfCountersSEH(cur, uUs, uCnt) || !ReadUnitNextSEH(cur, nxt)) break;
                pre.push_back(PreSnap{ cur, uUs, uCnt });
                cur = nxt;
            }
            const std::uint64_t tLine0 = ProfNow();
            orig(sUnit, lineIdx);
            const std::uint64_t tLine1 = ProfNow();

            prof::MoveLineClassProfile profData{};
            profData.lineIdx        = lineIdx;
            profData.qpcFreq        = qpcFreq;
            profData.qpcMode        = false;
            profData.lineTotalTicks = (tLine1 > tLine0)
                ? ((tLine1 - tLine0) * 1000000ULL / qpcFreq)
                : 0ULL;

            UnitMoveLineHeaderInfo postHdr{};
            if (ReadUnitMoveLineHeaderSEH(mhMain, sUnit, lineIdx, postHdr) && !postHdr.skipLine) {
                cur = postHdr.head;
                std::uint32_t walked = 0U;
                while (cur != 0U && walked < 4096U) {
                    std::uint32_t aUs = 0U, aCnt = 0U;
                    std::uintptr_t nxt = 0U;
                    if (!ReadUnitPerfCountersSEH(cur, aUs, aCnt) || !ReadUnitNextSEH(cur, nxt)) break;
                    std::uint32_t bUs = 0U, bCnt = 0U;
                    for (const PreSnap& ps : pre) {
                        if (ps.unit == cur) {
                            bUs  = ps.us;
                            bCnt = ps.cnt;
                            break;
                        }
                    }
                    const std::uint32_t deltaUs = (aCnt != bCnt) ? static_cast<std::uint32_t>(aUs - bUs) : 0U;
                    char nameBuf[64]{};
                    std::uintptr_t resolvedVft = 0U;
                    (void)ProfResolveUnitDtiNameSEH(self.exeBase_, self.exeEnd_, cur, nameBuf, resolvedVft);
                    profData.AddUnit(nameBuf, static_cast<std::uint64_t>(deltaUs));
                    ++walked;
                    cur = nxt;
                }
                if (cur != 0U) profData.truncated = true;
            }

            self.profClassCaptureLine_.store(0xFFFFFFFFU, std::memory_order_release);
            self.profClassCaptureRetries_ = 0U;

            std::string brief;
            const std::string report = prof::FormatClassProfileReport(profData, &brief);
            {
                std::lock_guard<std::mutex> lk(self.profMx_);
                self.profLastClassReport_ = report;
            }
            const std::string outPath = self.GetTasDirectory() + "\\prof_classes_last.txt";
            (void)WriteTextFileAtomic(outPath, report);
            if (self.host_) {
                if (self.host_->Log) {
                    self.host_->Log(self.selfId_, "[tas] prof classes L%u -> %s | %s",
                                    static_cast<unsigned>(lineIdx), outPath.c_str(), brief.c_str());
                }
                if (self.host_->ChatPrintfAsync) {
                    self.host_->ChatPrintfAsync("[tas] prof classes -> %s | %s", outPath.c_str(), brief.c_str());
                }
            }
            return;
        }

        if (!genMoveFn || !WriteUnitMoveLineDeltasSEH(sUnit, lineIdx, hdr.mainDt, hdr.targetFps, hdr.scale)) {
            orig(sUnit, lineIdx);
            return;
        }

        prof::MoveLineClassProfile profData{};
        profData.lineIdx = lineIdx;
        profData.qpcFreq = qpcFreq;
        profData.qpcMode = true;

        // Small per-vft name cache to avoid redundant DTI chases across 1,000+ homogeneous units.
        struct VftNameCache {
            std::uintptr_t vft = 0U;
            char           name[64]{};
        };
        VftNameCache cache[32]{};
        std::size_t  cacheUsed = 0U;

        const std::uint64_t tLine0 = ProfNow();
        std::uintptr_t cur = hdr.head;
        std::uint32_t walked = 0U;
        while (cur != 0U && walked < 65536U) {
            std::uintptr_t nxt = 0U;
            if (!ReadUnitNextSEH(cur, nxt)) break;
            if (walked < 4096U) {
                char nameBuf[64]{};
                const char* useName = "(unknown)";
                std::uintptr_t unitVft = 0U;
                bool cacheHit = false;
                if (ReadUnitVftSEH(cur, unitVft)) {
                    for (std::size_t ci = 0U; ci < cacheUsed; ++ci) {
                        if (cache[ci].vft == unitVft) {
                            useName  = cache[ci].name;
                            cacheHit = true;
                            break;
                        }
                    }
                }
                if (!cacheHit && ProfResolveUnitDtiNameSEH(self.exeBase_, self.exeEnd_, cur, nameBuf, unitVft)) {
                    if (cacheUsed < 32U && unitVft != 0U) {
                        cache[cacheUsed].vft = unitVft;
                        std::size_t len = std::strlen(nameBuf);
                        if (len >= sizeof(cache[cacheUsed].name)) len = sizeof(cache[cacheUsed].name) - 1U;
                        std::memcpy(cache[cacheUsed].name, nameBuf, len);
                        cache[cacheUsed].name[len] = '\0';
                        useName = cache[cacheUsed].name;
                        ++cacheUsed;
                    } else {
                        useName = nameBuf;
                    }
                }
                const std::uint64_t t0 = ProfNow();
                genMoveFn(cur);
                const std::uint64_t t1 = ProfNow();
                profData.AddUnit(useName, (t1 > t0) ? (t1 - t0) : 0ULL);
            } else {
                // Beyond the 4096-unit profiling cap, ALWAYS continue executing every remaining unit
                // verbatim so read-only profiling never drops a single cUnit::genericMove call.
                profData.truncated = true;
                genMoveFn(cur);
            }
            ++walked;
            cur = nxt;
        }
        if (cur != 0U) profData.truncated = true;
        const std::uint64_t tLine1 = ProfNow();
        profData.lineTotalTicks = (tLine1 > tLine0) ? (tLine1 - tLine0) : 0ULL;
        const std::uint64_t elapsedUs64 = (profData.lineTotalTicks * 1000000ULL) / qpcFreq;
        WriteUnitMoveLineElapsedUsSEH(sUnit, lineIdx,
                                      (elapsedUs64 > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : static_cast<std::uint32_t>(elapsedUs64));

        self.profClassCaptureLine_.store(0xFFFFFFFFU, std::memory_order_release);
        self.profClassCaptureRetries_ = 0U;

        std::string brief;
        const std::string report = prof::FormatClassProfileReport(profData, &brief);
        {
            std::lock_guard<std::mutex> lk(self.profMx_);
            self.profLastClassReport_ = report;
        }
        const std::string outPath = self.GetTasDirectory() + "\\prof_classes_last.txt";
        (void)WriteTextFileAtomic(outPath, report);
        if (self.host_) {
            if (self.host_->Log) {
                self.host_->Log(self.selfId_, "[tas] prof classes L%u -> %s | %s",
                                static_cast<unsigned>(lineIdx), outPath.c_str(), brief.c_str());
            }
            if (self.host_->ChatPrintfAsync) {
                self.host_->ChatPrintfAsync("[tas] prof classes -> %s | %s", outPath.c_str(), brief.c_str());
            }
        }
        return;
    }

    // ---- Mode 2: Split-Pass Selective MT (L15/L10 core + opt-in L19/L34 VFX; pure batch 8T + strict-order serial tail) ----
    if (!genMoveFn || !execJobFn) {
        orig(sUnit, lineIdx);
        return;
    }

    bool drainedQueues = false;
    bool deltasWritten = false;
    std::uintptr_t walkHead = hdr.head;
    if (!hdr.queuesEmpty) {
        UnitGenericSetupFn setupFn      = nullptr;
        UnitOnKillFn       onKillFn     = nullptr;
        MtArrayRemovePtrFn removeLateFn = nullptr;
        MtArrayGrowPtrFn   growArrayFn  = nullptr;
        if (self.testUnitGenericMoveFn_ != nullptr) {
            setupFn      = self.testUnitGenericSetupFn_;
            onKillFn     = self.testUnitOnKillFn_;
            removeLateFn = self.testMtArrayRemovePtrFn_;
            growArrayFn  = self.testMtArrayGrowPtrFn_;
        } else if (self.exeBase_ != 0U && self.unitQueueHelpersVerified_) {
            setupFn      = reinterpret_cast<UnitGenericSetupFn>(self.exeBase_ + addr::kRvaUnitGenericSetup);
            onKillFn     = reinterpret_cast<UnitOnKillFn>(self.exeBase_ + addr::kRvaUnitOnKill);
            removeLateFn = reinterpret_cast<MtArrayRemovePtrFn>(self.exeBase_ + addr::kRvaMtArrayRemovePtr);
            growArrayFn  = reinterpret_cast<MtArrayGrowPtrFn>(self.exeBase_ + addr::kRvaMtArrayGrowPtr);
        }
        if (!setupFn || !onKillFn || !removeLateFn || !growArrayFn ||
            !CanDrainMoveLineQueuesSEH(sUnit, lineIdx) ||
            !WriteUnitMoveLineDeltasSEH(sUnit, lineIdx, hdr.mainDt, hdr.targetFps, hdr.scale)) {
            orig(sUnit, lineIdx);
            return;
        }
        deltasWritten = true;
        DrainMoveLineQueuesOnMainThread(self.exeBase_,
                                        self.exeEnd_,
                                        mhMain,
                                        sUnit,
                                        lineIdx,
                                        execJobFn,
                                        setupFn,
                                        onKillFn,
                                        removeLateFn,
                                        growArrayFn,
                                        self.l15QueueDeferred_);
        drainedQueues = true;

        // Re-read post-drain head (Queue 3 may have unlinked previous head or emptied the line).
        if (!ReadUnitMoveLineHeadSEH(sUnit, lineIdx, walkHead) || walkHead == 0U) {
            WriteUnitMoveLineElapsedUsSEH(sUnit, lineIdx, 0U);
            return;
        }
    }

    auto runSerialFallbackAfterDrain = [&]() {
        // NEVER invoke orig(sUnit, lineIdx) after DrainMoveLineQueuesOnMainThread already ran
        // (would double-drain Queue 3 0x10->0x20->dtor on the same frame!).
        const std::uint64_t ts0 = ProfNow();
        std::uintptr_t u = walkHead;
        std::uint32_t steps = 0U;
        while (u != 0U && steps < 65536U) {
            std::uintptr_t nextU = 0U;
            if (!ReadUnitNextSEH(u, nextU)) break;
            genMoveFn(u);
            ++steps;
            u = nextU;
        }
        const std::uint64_t ts1 = ProfNow();
        const std::uint64_t qpcFreq = GetQpcFreqCached();
        const std::uint64_t us64 = (ts1 > ts0) ? (((ts1 - ts0) * 1000000ULL) / qpcFreq) : 0ULL;
        WriteUnitMoveLineElapsedUsSEH(sUnit, lineIdx,
                                      (us64 > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : static_cast<std::uint32_t>(us64));
    };

    const bool isVfxMode = wantVfxSplitMt;
    const FfMtScope splitScope = isVfxMode
        ? ((lineIdx == kFfMtLine19Index) ? kFfMtScopeMoveLine19 : kFfMtScopeMoveLine34)
        : ((lineIdx == kFfMtLine10Index) ? kFfMtScopeMoveLine10 : kFfMtScopeMoveLine15);
    const std::uint32_t minBatch = isVfxMode
        ? ((lineIdx == kFfMtLine19Index) ? kFfMtLine19MinPureBatch : kFfMtLine34MinPureBatch)
        : ((lineIdx == kFfMtLine10Index) ? kFfMtLine10MinPureBatch : kFfMtLine15MinPureBatch);

    float listenerPos[3]{};
    const bool hasListenerPos = (!isVfxMode && lineIdx == kFfMtLine15Index)
        ? ReadWwiseListenerPosSEH(self.exeBase_, self.exeEnd_, listenerPos)
        : false;

    self.l15PureJobs_.clear();
    self.l15SerialUnits_.clear();
    const std::uintptr_t jobFnAddr = isVfxMode
        ? reinterpret_cast<std::uintptr_t>(&VfxUnitMoveTrampoline)
        : reinterpret_cast<std::uintptr_t>(genMoveFn);

    std::uintptr_t cur = walkHead;
    std::uint32_t walked = 0U;
    bool walkOk = true;
    while (cur != 0U && walked < 4096U) {
        std::uintptr_t nxt = 0U;
        std::uint32_t uState = 0U;
        if (!ReadUnitNextAndStateSEH(cur, nxt, uState)) {
            walkOk = false;
            break;
        }
        bool pureOk = false;
        // Route any non-active unit (e.g. state==0x20 mid-kill or state==2 deferred setup) to serial tail!
        if (uState == addr::kUnitStateActive) {
            if (isVfxMode) {
                VfxUnitPurityInput vpur{};
                pureOk = ReadVfxUnitPuritySEH(self.exeBase_, cur, vpur) &&
                         IsVfxUnitPureForMt(vpur);
            } else {
                Line15UnitPurityInput pur{};
                pureOk = ReadLine15UnitPuritySEH(self.exeBase_, cur, pur, hasListenerPos, listenerPos) &&
                         IsLine15UnitPureForMt(pur);
            }
        }
        if (pureOk) {
            self.l15PureJobs_.push_back(UnitJobItem{ cur, jobFnAddr, 0U, 0U, 0U });
        } else {
            self.l15SerialUnits_.push_back(cur);
        }
        ++walked;
        cur = nxt;
    }
    if (!walkOk || cur != 0U || self.l15PureJobs_.size() < minBatch) {
        if (drainedQueues) {
            runSerialFallbackAfterDrain();
        } else {
            orig(sUnit, lineIdx);
        }
        return;
    }

    if (!deltasWritten && !WriteUnitMoveLineDeltasSEH(sUnit, lineIdx, hdr.mainDt, hdr.targetFps, hdr.scale)) {
        orig(sUnit, lineIdx);
        return;
    }

    const std::uint32_t effThr = self.ffMtCtrl_.EffectiveThreads();
    const std::uint64_t t0 = ProfNow();
    bool raised = false;
    if (isVfxMode) {
        g_vfxActiveGenMoveFn.store(genMoveFn, std::memory_order_release);
        g_vfxActiveHost.store(self.host_, std::memory_order_release);
        InvokeVfxMoveLineExecuteJobScopeSEH(execJobFn,
                                            mhMain,
                                            sUnit,
                                            self.l15PureJobs_.data(),
                                            static_cast<std::uint32_t>(self.l15PureJobs_.size()),
                                            effThr,
                                            &self.ffMtScopeState_,
                                            splitScope,
                                            raised);
    } else {
        InvokeMoveLineExecuteJobScopeSEH(execJobFn,
                                         mhMain,
                                         self.l15PureJobs_.data(),
                                         static_cast<std::uint32_t>(self.l15PureJobs_.size()),
                                         effThr,
                                         &self.ffMtScopeState_,
                                         splitScope,
                                         raised);
    }
    if (!raised) {
        // Failed to raise sMain+0xCC before executing any pure unit -> fall back safely to serial!
        if (drainedQueues) {
            runSerialFallbackAfterDrain();
        } else {
            orig(sUnit, lineIdx);
        }
        return;
    }

    self.ffMtCtrl_.NoteScopeEntry(splitScope);
    if (lineIdx == kFfMtLine10Index) {
        self.ffMtCtrl_.NoteLine10SplitUnits(self.l15PureJobs_.size(), self.l15SerialUnits_.size());
    } else if (lineIdx == kFfMtLine19Index) {
        self.ffMtCtrl_.NoteLine19SplitUnits(self.l15PureJobs_.size(), self.l15SerialUnits_.size());
    } else if (lineIdx == kFfMtLine34Index) {
        self.ffMtCtrl_.NoteLine34SplitUnits(self.l15PureJobs_.size(), self.l15SerialUnits_.size());
    } else {
        self.ffMtCtrl_.NoteLine15SplitUnits(self.l15PureJobs_.size(), self.l15SerialUnits_.size());
    }

    // Strict-order serial tail on main thread (`sMain+0xCC` already restored to 1 by __finally).
    for (std::uintptr_t su : self.l15SerialUnits_) {
        genMoveFn(su);
    }

    const std::uint64_t t1 = ProfNow();
    const std::uint64_t qpcFreq = GetQpcFreqCached();
    const std::uint64_t elapsedUs64 = (t1 > t0) ? (((t1 - t0) * 1000000ULL) / qpcFreq) : 0ULL;
    WriteUnitMoveLineElapsedUsSEH(sUnit, lineIdx,
                                  (elapsedUs64 > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : static_cast<std::uint32_t>(elapsedUs64));
}

using Draw3ArgSkipFn = void(__fastcall*)(std::uintptr_t, std::uintptr_t, std::uintptr_t);

// ---- Hook #21: uBaseModel::setupMaterialConstants (`0x1422302B0`, vft+0x150) — Non-Preview `cDraw` CB Skip (B2-a) ----
void __fastcall TasEngine::Hook_BaseModelMatCb(std::uintptr_t model,
                                               std::uintptr_t cDraw,
                                               std::uintptr_t drawCtx) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookBaseModelMatCb];
    AtomicDetour::ScopedCall callGuard(d);
    if (self.renderSkipCtrl_.ShouldSkipQueuedThisTick() &&
        !d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire)) {
        self.renderSkipCtrl_.NoteMatCbSkipped();
        return;
    }
    const auto orig = d.Original<Draw3ArgSkipFn>();
    if (orig) orig(model, cDraw, drawCtx);
}

// ---- Hook #22: uSpeedTree::setupMaterialConstants (`0x1426DC690`, vft+0x150) — Non-Preview `cDraw` CB Skip (B2-a) ----
void __fastcall TasEngine::Hook_SpeedTreeMatCb(std::uintptr_t tree,
                                               std::uintptr_t cDraw,
                                               std::uintptr_t drawCtx) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookSpeedTreeMatCb];
    AtomicDetour::ScopedCall callGuard(d);
    if (self.renderSkipCtrl_.ShouldSkipQueuedThisTick() &&
        !d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire)) {
        self.renderSkipCtrl_.NoteMatCbSkipped();
        return;
    }
    const auto orig = d.Original<Draw3ArgSkipFn>();
    if (orig) orig(tree, cDraw, drawCtx);
}

// ---- Hook #23: cEffectEmitter::drawSubA (`0x14262DFE0`) — Post-Stamp Non-Preview Particle Draw Skip (B2-b) ----
void __fastcall TasEngine::Hook_EffEmitterDrawA(std::uintptr_t cDraw,
                                                std::uintptr_t arg2,
                                                std::uintptr_t emitter) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookEffEmitterDrawA];
    AtomicDetour::ScopedCall callGuard(d);
    if (self.renderSkipCtrl_.ShouldSkipQueuedThisTick() &&
        !d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire)) {
        self.renderSkipCtrl_.NoteEffDrawSkipped();
        return;
    }
    const auto orig = d.Original<Draw3ArgSkipFn>();
    if (orig) orig(cDraw, arg2, emitter);
}

// ---- Hook #24: cEffectEmitter::drawSubB (`0x14262E8B0`) — Post-Stamp Non-Preview Particle Draw Skip (B2-b) ----
void __fastcall TasEngine::Hook_EffEmitterDrawB(std::uintptr_t cDraw,
                                                std::uintptr_t arg2,
                                                std::uintptr_t emitter) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookEffEmitterDrawB];
    AtomicDetour::ScopedCall callGuard(d);
    if (self.renderSkipCtrl_.ShouldSkipQueuedThisTick() &&
        !d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire)) {
        self.renderSkipCtrl_.NoteEffDrawSkipped();
        return;
    }
    const auto orig = d.Original<Draw3ArgSkipFn>();
    if (orig) orig(cDraw, arg2, emitter);
}

// ---- Hook #25: uBaseModel::uploadInstanceLightCb (`0x142231130`) — Non-Preview `sInstancing` CB Upload Skip (B2-d) ----
void __fastcall TasEngine::Hook_InstancingLightCb(std::uintptr_t model,
                                                  std::uintptr_t cDraw,
                                                  std::uintptr_t drawCtx) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookInstancingLightCb];
    AtomicDetour::ScopedCall callGuard(d);
    if (self.renderSkipCtrl_.ShouldSkipQueuedThisTick() &&
        !d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire)) {
        self.renderSkipCtrl_.NoteInstDrawSkipped();
        return;
    }
    const auto orig = d.Original<Draw3ArgSkipFn>();
    if (orig) orig(model, cDraw, drawCtx);
}

using Wwise1ArgFn    = void(__fastcall*)(std::uintptr_t);
using WwiseQueue1Fn  = std::uint8_t(__fastcall*)(std::uintptr_t, std::uintptr_t);

double TasEngine::GetWwiseWaitMs() const noexcept {
    const std::uint64_t ticks = wwiseWaitTicks_.load(std::memory_order_acquire);
    if (ticks == 0ULL) return 0.0;
    const std::uint64_t freq = GetQpcFreqCached();
    return (static_cast<double>(ticks) * 1000.0) / static_cast<double>(freq);
}

bool TasEngine::ShouldApplyWwiseBackpressure() const noexcept {
    const EngineMode curMode = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    const bool playbackFamily =
        (curMode == EngineMode::Playing) ||
        (curMode == EngineMode::Verify10 && GetRestartStage() == RestartStage::None) ||
        (curMode == EngineMode::Paused && !pausedFromRecording_.load(std::memory_order_acquire));
    if (!playbackFamily) return false;
    return !IsMultiplayerQuestLive();
}

void TasEngine::TryWakeWwiseUpdateThread() noexcept {
    WwiseWakeFn wakeFn = testWwiseWakeFn_;
    if (!wakeFn && exeBase_ != 0U && wwiseWakeVerified_) {
        wakeFn = reinterpret_cast<WwiseWakeFn>(exeBase_ + addr::kRvaWwiseUpdateThreadWake);
    }
    if (!wakeFn) return;
    if (InvokeWwiseWakeSEH(exeBase_, exeEnd_, wakeFn)) {
        wwiseWakeCount_.fetch_add(1ULL, std::memory_order_relaxed);
    }
}

void TasEngine::LogWwiseHealthOnMainThread(const char* tag) noexcept {
    if (!host_ || !host_->Log) return;
    std::uint32_t q1Used = 0U;
    const bool gotQ1 = (exeBase_ != 0U) && ReadWwiseQueue1UsageSEH(exeBase_ + addr::kRvaWwiseQueue1, q1Used);
    std::uint32_t gameObj = 0U;
    std::uint32_t culling = 0U;
    std::uint32_t pendingStop = 0U;
    const bool gotMgr = ReadWwiseManagerStatsSEH(exeBase_, exeEnd_, gameObj, culling, pendingStop);
    const std::uint32_t q1Max   = wwiseQ1MaxUsed_.load(std::memory_order_acquire);
    const std::uint64_t q1Drops = wwiseQ1DropCount_.load(std::memory_order_acquire);
    const std::uint64_t wSkip   = renderSkipCtrl_.WwiseSkippedCount();
    const std::uint64_t wakes   = wwiseWakeCount_.load(std::memory_order_acquire);
    const double        waitMs  = GetWwiseWaitMs();
    if (!gotQ1 && !gotMgr && q1Max == 0U && q1Drops == 0ULL && wSkip == 0ULL) return;
    host_->Log(selfId_,
               "[tas] Wwise health (%s): q1Used=%u q1Max=%u q1Drops=%llu wwiseSkip=%llu wakes=%llu wwiseWaitMs=%.2f | sWwiseMgr[ok=%d,gameObj=%u,culling=%u,pendingStop=%u]",
               tag ? tag : "status",
               static_cast<unsigned>(q1Used),
               static_cast<unsigned>(q1Max),
               static_cast<unsigned long long>(q1Drops),
               static_cast<unsigned long long>(wSkip),
               static_cast<unsigned long long>(wakes),
               waitMs,
               gotMgr ? 1 : 0,
               static_cast<unsigned>(gameObj),
               static_cast<unsigned>(culling),
               static_cast<unsigned>(pendingStop));
}

// ---- Hook #26: sMhWwiseManager::move (`0x141B20030`) — Deadlock-Free Queue1 Backpressure (0 Wwise CS held) ----
void __fastcall TasEngine::Hook_SMhWwiseManagerMove(std::uintptr_t sMhWwiseMgr) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookSMhWwiseManagerMove];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<Wwise1ArgFn>();
    if (!orig) return;

    std::atomic<std::uintptr_t>* profSlot = nullptr;
    if (self.profEnabled_.load(std::memory_order_relaxed) && self.ProfOnMainThread()) {
        const int l2Idx = prof::FindLevel2SpecForSite(0x01AF3CE8U);
        if (l2Idx >= 0) profSlot = &self.profHookedL2Slot_[l2Idx];
    }

    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        self.exeBase_ != 0U &&
        self.ShouldApplyWwiseBackpressure()) {
        const std::uintptr_t q1Addr = self.exeBase_ + addr::kRvaWwiseQueue1;
        std::uint32_t used = 0U;
        if (ReadWwiseQueue1UsageSEH(q1Addr, used)) {
            UpdateAtomicMaxU32(self.wwiseQ1MaxUsed_, used);
            if (used >= kWwiseQ1WakeThreshold) {
                self.TryWakeWwiseUpdateThread();
            }
            if (used >= kWwiseQ1BackpressureThreshold) {
                const std::uint64_t t0      = ProfNow();
                const std::uint64_t startMs = ::GetTickCount64();
                std::uint32_t       iters   = 0U;
                while (!d.IsShuttingDown() &&
                       !self.shuttingDown_.load(std::memory_order_acquire) &&
                       (::GetTickCount64() - startMs) < kWwiseQ1BackpressureMaxWaitMs) {
                    self.TryWakeWwiseUpdateThread();
                    if (iters < 2U) {
                        ::SwitchToThread();
                    } else {
                        ::Sleep(1U);
                    }
                    ++iters;
                    std::uint32_t curUsed = 0U;
                    if (!ReadWwiseQueue1UsageSEH(q1Addr, curUsed)) break;
                    UpdateAtomicMaxU32(self.wwiseQ1MaxUsed_, curUsed);
                    if (curUsed < kWwiseQ1BackpressureThreshold) break;
                }
                const std::uint64_t t1 = ProfNow();
                if (t1 > t0) {
                    self.wwiseWaitTicks_.fetch_add(t1 - t0, std::memory_order_relaxed);
                }
            }
        }
    }

    if (profSlot) {
        Invoke1ArgWithProfSlotSEH(orig, sMhWwiseMgr, profSlot);
        return;
    }
    orig(sMhWwiseMgr);
}

// ---- Hook #27: Queue1::push (`0x142650C50`) — Stateless {4,5,6,17} Filter + Overflow/Wake Telemetry ----
// NEVER spin-waits inside Queue1::push (callers may hold sWwiseManager+0x110/+0x88/+0x308).
// Verified deadlock-free wake: `cWwiseUpdateThread+0x08` is a leaf CS never held by WwiseWorkerThread
// during Queue1::drain (`0x142652312..0x14265238E`), and `0x142652120` only waits when workerRunning==0.
// NOTE (#292/#293): `sWwiseManager::updatePositions` (`0x14230FEB0`), `updateRTPCs` (`0x14230FC10`),
// and `updateListener` (`0x141B20A10`) MUST run every frame for dying-unit `[rdi+0x88]=0` detachment,
// RTPC GC, and listener pos/matrix sync; filtering stateless scalar opcodes {4,5,6,17} here keeps
// 100% of vanilla lifecycle cleanup intact while preventing Queue1 ring overflow.
std::uint8_t __fastcall TasEngine::Hook_WwiseQueue1Push(std::uintptr_t queue, std::uintptr_t req) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookWwiseQueue1Push];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<WwiseQueue1Fn>();
    if (!orig) return 0U;

    const bool isQueue1 = (self.exeBase_ != 0U) && (queue == self.exeBase_ + addr::kRvaWwiseQueue1);
    const bool active   = isQueue1 &&
                          !d.IsShuttingDown() &&
                          !self.shuttingDown_.load(std::memory_order_acquire);
    if (active && self.renderSkipCtrl_.ShouldSkipQueuedThisTick()) {
        std::uint32_t op = 0U;
        if (ReadWwiseReqOpcodeSEH(req, op) && IsWwiseStatelessTelemetryOpcode(op)) {
            self.renderSkipCtrl_.NoteWwiseSkipped();
            return 1U;
        }
    }

    const std::uint8_t ok = orig(queue, req);
    if (active && self.ShouldApplyWwiseBackpressure()) {
        std::uint32_t used = 0U;
        const bool gotUsed = ReadWwiseQueue1UsageSEH(queue, used);
        if (gotUsed) {
            UpdateAtomicMaxU32(self.wwiseQ1MaxUsed_, used);
        }
        if (ok == 0U) {
            self.wwiseQ1DropCount_.fetch_add(1ULL, std::memory_order_relaxed);
        }
        if (ok == 0U || (gotUsed && used >= kWwiseQ1WakeThreshold)) {
            self.TryWakeWwiseUpdateThread();
        }
    }
    return ok;
}

std::string TasEngine::FormatFfMtTripDiag(const FfMtTripDiag& diag, bool resolveNonExeModules) const {
    if (!diag.valid) return {};
    char scopeBuf[64]{};
    FormatFfMtScopeMask(diag.scopeMask, scopeBuf, sizeof(scopeBuf));
    char linePart[24]{};
    if (diag.unitV50Line != 0xFFFFFFFFU) {
        std::snprintf(linePart, sizeof(linePart), "(L%u)", static_cast<unsigned>(diag.unitV50Line));
    }

    char head[320]{};
    std::snprintf(head, sizeof(head),
                  "scope=0x%02X(%s%s) depth=%u tid=%u(main=%u,workerIdx=%u) sMain[CC=%u,D0=%u] rva=+0x%08X(orig=+0x%08X,src=%u) stack[%u]=[",
                  static_cast<unsigned>(diag.scopeMask),
                  scopeBuf,
                  linePart,
                  static_cast<unsigned>(diag.scopeDepth),
                  static_cast<unsigned>(diag.tid),
                  static_cast<unsigned>(diag.mainTid),
                  static_cast<unsigned>(diag.workerIdx),
                  static_cast<unsigned>(diag.mainThreadsCC),
                  static_cast<unsigned>(diag.mainThreadsD0),
                  diag.rva,
                  diag.origRva,
                  static_cast<unsigned>(diag.srcKind),
                  static_cast<unsigned>(diag.frameCount));

    std::string out(head);
    const std::uint32_t count = (diag.frameCount > kFfMtMaxTripFrames)
        ? static_cast<std::uint32_t>(kFfMtMaxTripFrames)
        : diag.frameCount;
    for (std::uint32_t i = 0U; i < count; ++i) {
        if (i > 0U) out += ",";
        const std::uintptr_t ip = diag.frames[i];
        char fbuf[128]{};
        if (exeBase_ != 0U && ip >= exeBase_ && ip < exeEnd_) {
            std::snprintf(fbuf, sizeof(fbuf), "+0x%08X", static_cast<std::uint32_t>(ip - exeBase_));
        } else if (resolveNonExeModules && ip != 0U) {
            HMODULE hMod = nullptr;
            if (::GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                         GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                     reinterpret_cast<LPCSTR>(ip), &hMod) &&
                hMod != nullptr) {
                char pathBuf[MAX_PATH]{};
                const DWORD nLen = ::GetModuleFileNameA(hMod, pathBuf, MAX_PATH);
                const char* baseName = "mod";
                if (nLen > 0U && nLen < MAX_PATH) {
                    baseName = pathBuf;
                    for (const char* p = pathBuf; *p; ++p) {
                        if (*p == '\\' || *p == '/') baseName = p + 1;
                    }
                }
                const auto modBase = reinterpret_cast<std::uintptr_t>(hMod);
                std::snprintf(fbuf, sizeof(fbuf), "%s+0x%llX",
                              baseName,
                              static_cast<unsigned long long>(ip >= modBase ? (ip - modBase) : 0ULL));
            } else {
                std::snprintf(fbuf, sizeof(fbuf), "0x%llX", static_cast<unsigned long long>(ip));
            }
        } else {
            std::snprintf(fbuf, sizeof(fbuf), "0x%llX", static_cast<unsigned long long>(ip));
        }
        out += fbuf;
    }
    out += "]";
    return out;
}

void __fastcall TasEngine::OnGlobalRngObserver(const MhwRngDrawContext* ctx, void* userData) {
    static_assert(kFfMtMtRandomSrcMin == static_cast<std::uint32_t>(kMhwRngSrcMtNrandGlobal) &&
                  kFfMtMtRandomSrcMax == static_cast<std::uint32_t>(kMhwRngSrcMtSphere) &&
                  static_cast<std::uint32_t>(kMhwRngSrcMtNrandPrivate) >= kFfMtMtRandomSrcMin &&
                  static_cast<std::uint32_t>(kMhwRngSrcMtCtorSeed)     >= kFfMtMtRandomSrcMin &&
                  static_cast<std::uint32_t>(kMhwRngSrcMtCtorDefault)  >= kFfMtMtRandomSrcMin &&
                  static_cast<std::uint32_t>(kMhwRngSrcMtSrand)        <= kFfMtMtRandomSrcMax &&
                  static_cast<std::uint32_t>(kMhwRngSrcUnknown)         < kFfMtMtRandomSrcMin &&
                  static_cast<std::uint32_t>(kMhwRngSrcStdRandomDevice) > kFfMtMtRandomSrcMax &&
                  static_cast<std::uint32_t>(kMhwRngSrcMt19937Range)    > kFfMtMtRandomSrcMax &&
                  static_cast<std::uint32_t>(kMhwRngSrcMt19937HeapInit) > kFfMtMtRandomSrcMax &&
                  static_cast<std::uint32_t>(kMhwRngSrcMt19937HeapDraw) > kFfMtMtRandomSrcMax &&
                  static_cast<std::uint32_t>(kMhwRngSrcCrtRand)         > kFfMtMtRandomSrcMax,
                  "kFfMtMtRandomSrcMin..Max must match MIRA MtRandom family (1..6) exclusively");
    auto* self = static_cast<TasEngine*>(userData);
    if (!self) return;
    // Ultra-fast single-load exit when outside FF-MT scopes (100% of 1x / Record / Idle / serial sim)
    const std::uint32_t depth = self->ffMtScopeState_.Depth();
    if (depth == 0U) return;
    if (self->shuttingDown_.load(std::memory_order_acquire)) return;

    const std::uint32_t mainTid = self->ffMtMainTid_.load(std::memory_order_relaxed);
    const std::uint32_t curTid  = static_cast<std::uint32_t>(::GetCurrentThreadId());
    if (mainTid == 0U || curTid == mainTid) return;

    const std::uint32_t rva     = ctx ? ctx->callSiteRva : 0U;
    const std::uint32_t origRva = ctx ? ctx->origReturnRva : 0U;
    if (IsFfMtExemptSnowRngRva(rva) || IsFfMtExemptSnowRngRva(origRva)) {
        self->ffMtCtrl_.NoteExemptSnowHit();
        return;
    }

    // Snapshot active scope mask BEFORE exemption/tripping (and before main thread can leave scope).
    const std::uint32_t scopeMask   = self->ffMtScopeState_.ActiveMask();
    const std::uint32_t srcKind     = ctx ? static_cast<std::uint32_t>(ctx->sourceKind) : 0U;
    if (IsFfMtExemptGuiEffectVfxRng(srcKind, scopeMask, g_guiObjEffectDrawDepth) ||
        IsFfMtExemptVfxMoveLineRng(srcKind, scopeMask, g_vfxUnitMoveDepth)) {
        self->ffMtCtrl_.NoteExemptVfxHit();
        return;
    }

    const std::uint32_t unitV50Line = self->ffMtScopeState_.ActiveUnitV50Line();
    if (self->ffMtCtrl_.TripForeignRng(rva, srcKind)) {
        FfMtTripDiag diag{};
        diag.valid       = true;
        diag.rva         = rva;
        diag.origRva     = origRva;
        diag.srcKind     = srcKind;
        diag.scopeMask   = scopeMask;
        diag.scopeDepth  = depth;
        diag.unitV50Line = unitV50Line;
        diag.tid         = curTid;
        diag.mainTid     = mainTid;
        CaptureTripMainInfoSEH(self->cachedMhMain_.load(std::memory_order_acquire),
                               curTid, diag.mainThreadsCC, diag.mainThreadsD0, diag.workerIdx);
        diag.frameCount = CaptureTripStackBackTraceSEH(
            diag.frames, static_cast<std::uint32_t>(kFfMtMaxTripFrames));
        self->ffMtCtrl_.PublishTripDiag(diag);

        // Lock-free formatting on worker thread (resolveNonExeModules=false: ZERO loader locks!).
        // Main thread logs the full GetModuleHandleExA-resolved stack on next tick.
        const std::string rawDiag = self->FormatFfMtTripDiag(diag, /*resolveNonExeModules=*/false);
        if (self->host_ && self->host_->Log) {
            self->host_->Log(self->selfId_,
                             "[tas] WARNING: FF-MT foreign-thread RNG tripwire tripped! %s — FF-MT auto-disabled; run '$rng tas ffmt reset' to re-arm.",
                             rawDiag.c_str());
        }
        if (self->host_ && self->host_->ChatPrintfAsync) {
            char scopeBuf[64]{};
            FormatFfMtScopeMask(scopeMask, scopeBuf, sizeof(scopeBuf));
            self->host_->ChatPrintfAsync(
                "[tas] WARNING: FF-MT tripwire (+0x%08X, src=%u, scope=0x%02X[%s], tid=%u, workerIdx=%u, CC=%u/D0=%u) — FF-MT auto-disabled! Run '$rng tas ffmt status' for stack.",
                rva, srcKind,
                static_cast<unsigned>(scopeMask), scopeBuf,
                static_cast<unsigned>(curTid), static_cast<unsigned>(diag.workerIdx),
                static_cast<unsigned>(diag.mainThreadsCC), static_cast<unsigned>(diag.mainThreadsD0));
        }
    }
}

bool TasEngine::ApplyPatchP1ForTest(std::uintptr_t site,
                                    bool& outAppliedByUs,
                                    bool& outAlreadyPatched) noexcept {
    return ApplyPatchP1AtomicSEH(site, outAppliedByUs, outAlreadyPatched);
}

bool TasEngine::RestorePatchP1ForTest(std::uintptr_t site) noexcept {
    return RestorePatchP1AtomicSEH(site);
}

void TasEngine::SimulateGlobalRngObserverForTest(const MhwRngDrawContext* ctx) noexcept {
    OnGlobalRngObserver(ctx, this);
}

std::uint32_t TasEngine::GetGuiObjEffectDrawDepthForTest() noexcept {
    return g_guiObjEffectDrawDepth;
}

std::uint32_t TasEngine::GetVfxUnitMoveDepthForTest() noexcept {
    return g_vfxUnitMoveDepth;
}

bool TasEngine::IsRngTakeoverActiveForFfMt() const noexcept {
    if (!host_) return false;
    if (HostSupportsEngineMode(host_)) {
        return host_->GetEngineMode() == kMhwRngModeTakeover;
    }
    return false;
}

bool TasEngine::IsActiveTasSimTickForHooks() const noexcept {
    if (!inActiveSimTick_.load(std::memory_order_acquire)) return false;
    const EngineMode curMode = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (curMode == EngineMode::Recording || curMode == EngineMode::Playing) return true;
    if (curMode == EngineMode::Verify10 && GetRestartStage() == RestartStage::None) return true;
    if (curMode == EngineMode::Paused &&
        (pausedFromRecording_.load(std::memory_order_acquire) ||
         pausedFromPlaying_.load(std::memory_order_acquire))) {
        return true;
    }
    return false;
}

void __fastcall TasEngine::OnObjColTieBreakRngPre(const MhwRngDrawContext* ctx,
                                                  MhwRngHookDecision*      ioDecision,
                                                  void*                    userData) {
    if (!ioDecision) return;
    auto* self = static_cast<TasEngine*>(userData);
    if (!self || self->shuttingDown_.load(std::memory_order_acquire) || g_consumeContactsDepth <= 0) {
        ioDecision->action = kMhwRngActionContinue;
        return;
    }

    // 1. Fix #2a (#241): Isolate ONLY non-combat ambient prop/endemic collisions into 'AMB0' during active TAS ticks.
    if (!g_consumeContactsIsCombat) {
        if (self->IsActiveTasSimTickForHooks()) {
            ioDecision->action = kMhwRngActionClaimCondition;
            ioDecision->condId = addr::kObjColAmbientRngCondId;
        } else {
            ioDecision->action = kMhwRngActionContinue;
        }
        return;
    }

    // 2. Generic Weapon Sweetspot ("刃中运") steering (#282): runs in both pre-record practice and TAS playback.
    //    Zero intervention & strict condId=0 passthrough when mode == Vanilla or tie-group is not mixed!
    if (self->IsSweetspotSteeringActive() &&
        ctx != nullptr &&
        (ctx->callFlags & kMhwRngDrawFlagHasRegs) != 0U &&
        ctx->callerRegs != nullptr) {
        const std::uintptr_t cpObjCol  = g_consumeContactsObjCol;
        const std::uintptr_t callerRbp = static_cast<std::uintptr_t>(ctx->callerRegs->rbp);
        const std::uint32_t  tieCount  = static_cast<std::uint32_t>(ctx->callerRegs->rsi);
        const std::uintptr_t callerRbx = static_cast<std::uintptr_t>(ctx->callerRegs->rbx);

        SweetspotTieGroup group{};
        if (ClassifySweetspotTieGroupSEH(self->exeBase_, self->exeEnd_,
                                         cpObjCol, callerRbp, tieCount, callerRbx, group)) {
            struct DrawBridge {
                const MhwRngDrawContext* drawCtx;
                static std::uint32_t Draw(void* p) noexcept {
                    auto* b = static_cast<DrawBridge*>(p);
                    if (b && b->drawCtx && b->drawCtx->DrawDeterministic) {
                        return b->drawCtx->DrawDeterministic(addr::kRvaObjColTieBreakRng,
                                                             addr::kObjColSweetspotRngCondId);
                    }
                    return 0U;
                }
            } bridge{ ctx };

            std::uint32_t chosenSlot = 0U;
            bool steered = false;
            {
                std::lock_guard<std::mutex> lk(self->sweetspotMx_);
                steered = SelectSweetspotSlot(self->sweetspotCfg_,
                                              group.sweetSlots, group.sweetCount,
                                              group.normalSlots, group.normalCount,
                                              self->sweetspotStats_,
                                              &DrawBridge::Draw, &bridge,
                                              chosenSlot);
            }
            if (steered && chosenSlot < tieCount) {
                ioDecision->action = kMhwRngActionReturnValue;
                ioDecision->value0 = chosenSlot;
                return;
            }
        }
    }

    ioDecision->action = kMhwRngActionContinue;
}

// ============================================================================
//  Internal Engine State & Timing Helpers (Main Sim Thread)
// ============================================================================

void TasEngine::EnsureSingleThreadEnabled(std::uintptr_t mhMain) noexcept {
    if (!IsUserPtr(mhMain)) return;
    std::uint8_t  created = 0U;
    std::uint32_t curThr  = 0U;
    std::uint32_t reqThr  = 0U;
    if (ReadMainThreadFieldsSEH(mhMain, created, curThr, reqThr)) {
        if (!hasSavedThreadNum_) {
            savedReqThreadNum_ = reqThr;
            hasSavedThreadNum_ = true;
        }
        if (created != 0U && !hasSavedActiveThreadNum_) {
            const std::uint32_t validCur = (curThr >= 1U && curThr <= 64U)
                ? curThr
                : ((reqThr >= 1U && reqThr <= 64U) ? reqThr : 1U);
            savedThreadNum_          = validCur;
            hasSavedActiveThreadNum_ = true;
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Single-thread lock engaged: sMain+0xCC mThreadNum %u->1 (+0xD0 %u->1)",
                           curThr, reqThr);
            }
        }
    }
    WriteMainThreadNumsSEH(mhMain, /*writeActiveThreadNum=*/true, 1U, 1U);
    determinismActive_.store(true, std::memory_order_release);
}

void TasEngine::RestoreSingleThreadIfSaved(std::uintptr_t mhMain) noexcept {
    determinismActive_.store(false, std::memory_order_release);
    RestoreParallelContactsIfSaved(mhMain);
    if (!IsUserPtr(mhMain)) {
        hasSavedThreadNum_       = false;
        hasSavedActiveThreadNum_ = false;
        return;
    }
    if (hasSavedThreadNum_ || hasSavedActiveThreadNum_) {
        const std::uint32_t reqRestore = hasSavedThreadNum_ ? savedReqThreadNum_ : savedThreadNum_;
        const std::uint32_t thrRestore = (hasSavedActiveThreadNum_ && savedThreadNum_ >= 1U && savedThreadNum_ <= 64U)
            ? savedThreadNum_
            : ((reqRestore >= 1U && reqRestore <= 64U) ? reqRestore : 1U);
        const bool restoreActive = hasSavedActiveThreadNum_;
        hasSavedThreadNum_       = false;
        hasSavedActiveThreadNum_ = false;
        WriteMainThreadNumsSEH(mhMain, restoreActive, thrRestore, reqRestore);
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Restored thread concurrency: sMain+0xCC=%u (applied=%d), +0xD0=%u",
                       thrRestore, restoreActive ? 1 : 0, reqRestore);
        }
    }
}

void TasEngine::EnsureParallelContactsDisabled(std::uintptr_t mhMain) noexcept {
    if (!IsUserPtr(mhMain) || exeBase_ == 0U) return;
    std::uint8_t snap[3]{};
    bool captured     = false;
    bool wroteNonZero = false;
    if (!NeutralizeParallelContactsSEH(exeBase_, mhMain, !hasSavedParallelContacts_, snap, captured, wroteNonZero)) {
        return;
    }
    if (captured) {
        savedParallelContacts_[0] = snap[0];
        savedParallelContacts_[1] = snap[1];
        savedParallelContacts_[2] = snap[2];
        hasSavedParallelContacts_ = true;
    }
    if (wroteNonZero && !parallelContactsNeutralizedLogged_) {
        parallelContactsNeutralizedLogged_ = true;
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Neutralized sMhCollision parallel_contacts (+0x8524..+0x8526: %u,%u,%u -> 0,0,0; cpuopt compatibility)",
                       static_cast<unsigned>(savedParallelContacts_[0]),
                       static_cast<unsigned>(savedParallelContacts_[1]),
                       static_cast<unsigned>(savedParallelContacts_[2]));
        }
    }
}

void TasEngine::RestoreParallelContactsIfSaved(std::uintptr_t mhMain) noexcept {
    if (!hasSavedParallelContacts_) {
        parallelContactsNeutralizedLogged_ = false;
        return;
    }
    const std::uint8_t saved[3] = {
        savedParallelContacts_[0],
        savedParallelContacts_[1],
        savedParallelContacts_[2]
    };
    const bool hadNonZero = (saved[0] != 0U || saved[1] != 0U || saved[2] != 0U);
    hasSavedParallelContacts_          = false;
    savedParallelContacts_[0]          = 0U;
    savedParallelContacts_[1]          = 0U;
    savedParallelContacts_[2]          = 0U;
    parallelContactsNeutralizedLogged_ = false;
    if (IsUserPtr(mhMain) && exeBase_ != 0U && RestoreParallelContactsSEH(exeBase_, mhMain, saved)) {
        if (hadNonZero && host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Restored sMhCollision parallel_contacts (+0x8524..+0x8526 -> %u,%u,%u)",
                       static_cast<unsigned>(saved[0]),
                       static_cast<unsigned>(saved[1]),
                       static_cast<unsigned>(saved[2]));
        }
    }
}

bool TasEngine::ShouldBlockJoinsForCurrentMode() const noexcept {
    const EngineMode m = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (m == EngineMode::Recording || m == EngineMode::Playing ||
        m == EngineMode::Verify10  || m == EngineMode::Paused) {
        return true;
    }
    if (m == EngineMode::Restarting) {
        const PostRestartAction post = GetPostRestartAction();
        return post == PostRestartAction::Record ||
               post == PostRestartAction::Play   ||
               post == PostRestartAction::Verify10 ||
               post == PostRestartAction::Pause  ||
               post == PostRestartAction::AutoVerifyWarmup;
    }
    return false;
}

void TasEngine::RestoreJoinBlocksIfSaved() noexcept {
    static constexpr const char* kSlotNames[2] = { "Quest", "HubLobby" };
    for (std::size_t s = 0U; s < 2U; ++s) {
        const SavedSessionLock saved = savedSessionLocks_[s];
        savedSessionLocks_[s] = SavedSessionLock{};
        if (!saved.valid || !saved.lockedByTas) continue;
        SteamSessionSlotInfo info{};
        if (ReadSteamSessionSlotSEH(exeBase_, exeEnd_, s, info) &&
            info.hostOnline && info.lobbyId == saved.lobbyId) {
            (void)ApplySteamSessionLockSEH(exeBase_, exeEnd_, info.steamSession,
                                           saved.origLocked, info.lobbyType, saved.origLobbyType,
                                           testApplyLobbyTypeFn_);
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] JoinBlock: restored %s session (lobbyId=0x%llX, locked->%u type->%u)",
                           kSlotNames[s],
                           static_cast<unsigned long long>(saved.lobbyId),
                           static_cast<unsigned>(saved.origLocked),
                           static_cast<unsigned>(saved.origLobbyType));
            }
        }
    }
    joinBlockLockedMask_.store(0U, std::memory_order_release);
}

void TasEngine::SyncJoinBlockOnMainThread(bool wantBlock) noexcept {
    static constexpr const char* kSlotNames[2] = { "Quest", "HubLobby" };
    const bool enabled = joinBlockEnabled_.load(std::memory_order_acquire);
    const bool anySaved = savedSessionLocks_[0].valid || savedSessionLocks_[1].valid;

    // Zero-overhead fast-path in Idle (normal / multiplayer play): zero memory reads!
    if ((!wantBlock || !enabled) && !anySaved) {
        if (joinBlockLockedMask_.load(std::memory_order_relaxed) != 0U) {
            joinBlockLockedMask_.store(0U, std::memory_order_release);
        }
        return;
    }

    const bool effectiveBlock = wantBlock && enabled && !IsMultiplayerQuestLive();
    if (!effectiveBlock) {
        RestoreJoinBlocksIfSaved();
        return;
    }

    std::uint8_t lockedMask = 0U;
    for (std::size_t s = 0U; s < 2U; ++s) {
        SteamSessionSlotInfo info{};
        if (!ReadSteamSessionSlotSEH(exeBase_, exeEnd_, s, info) || !info.hostOnline) {
            savedSessionLocks_[s] = SavedSessionLock{};
            continue;
        }
        SavedSessionLock& slotState = savedSessionLocks_[s];
        if (!slotState.valid || slotState.lobbyId != info.lobbyId) {
            // First encounter or QuickReset created a fresh Session 0 CSteamID.
            slotState.valid         = true;
            slotState.lockedByTas   = false;
            slotState.origLocked    = info.isLocked;
            slotState.origLobbyType = info.lobbyType;
            slotState.lobbyId       = info.lobbyId;
            if (info.isLocked == 0U) {
                if (ApplySteamSessionLockSEH(exeBase_, exeEnd_, info.steamSession,
                                             1U, info.lobbyType, 0U,
                                             testApplyLobbyTypeFn_)) {
                    slotState.lockedByTas = true;
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] JoinBlock: locked %s session (lobbyId=0x%llX, saved locked=%u type=%u -> locked=1 type=0)",
                                   kSlotNames[s],
                                   static_cast<unsigned long long>(info.lobbyId),
                                   static_cast<unsigned>(slotState.origLocked),
                                   static_cast<unsigned>(slotState.origLobbyType));
                    }
                }
            }
        } else if (slotState.lockedByTas) {
            // Re-assert silently if game mutated +0x398 or +0x14C8 on the same lobbyId.
            if (info.isLocked == 0U || info.lobbyType != 0U) {
                (void)ApplySteamSessionLockSEH(exeBase_, exeEnd_, info.steamSession,
                                               1U, info.lobbyType, 0U,
                                               testApplyLobbyTypeFn_);
            }
        }
        if (slotState.lockedByTas) {
            lockedMask |= static_cast<std::uint8_t>(1U << s);
        }
    }
    joinBlockLockedMask_.store(lockedMask, std::memory_order_release);
}

void TasEngine::SetKernelAutoReseedSuppressed(bool suppressed) noexcept {
    if (!host_) {
        if (!suppressed) kernelAutoReseedSuppressed_ = false;
        return;
    }
    if (suppressed == kernelAutoReseedSuppressed_) return;
    const bool ok = MhwRng_HostSetAutoReseedSuppressed(host_, selfId_, suppressed);
    if (ok) {
        kernelAutoReseedSuppressed_ = suppressed;
        if (host_->Log) {
            host_->Log(selfId_, "[tas] Kernel AutoReseedOnQuest suppression -> %s",
                       suppressed ? "ON" : "OFF");
        }
    } else if (!suppressed) {
        kernelAutoReseedSuppressed_ = false;
    }
}

bool TasEngine::RollRandomMasterSeedIfAutoReseedEnabledOnMainThread(const char* reasonTag) noexcept {
    if (!host_ || shuttingDown_.load(std::memory_order_acquire)) return false;
    if (!MhwRng_HostIsAutoReseedOnQuestEnabled(host_)) return false;
    if (!HostSupportsSetMasterSeed(host_)) return false;
    const std::uint64_t nextSeed = MhwRng_HostGenerateRandomSeed(host_);
    if (nextSeed == 0ULL) return false;
    const std::uint64_t prevSeed = host_->GetMasterSeed ? host_->GetMasterSeed() : 0ULL;
    host_->SetMasterSeed(nextSeed, /*resetEpoch=*/true);
    if (host_->Log) {
        host_->Log(selfId_,
                   "[tas] AutoReseedOnQuest active (%s): rolled fresh MasterSeed=0x%016llX (%llu, prev=0x%016llX)",
                   reasonTag ? reasonTag : "rec",
                   static_cast<unsigned long long>(nextSeed),
                   static_cast<unsigned long long>(nextSeed),
                   static_cast<unsigned long long>(prevSeed));
    }
    return true;
}

bool TasEngine::RollAutoRecRandomSeedOnMainThread(const char* reasonTag) noexcept {
    if (!host_ || shuttingDown_.load(std::memory_order_acquire)) return false;
    if (!HostSupportsSetMasterSeed(host_)) return false;
    std::uint64_t nextSeed = MhwRng_HostGenerateRandomSeed(host_);
    if (nextSeed == 0ULL) {
        nextSeed = GenerateFallbackRandomSeed64();
    }
    const std::uint64_t prevSeed = host_->GetMasterSeed ? host_->GetMasterSeed() : 0ULL;
    host_->SetMasterSeed(nextSeed, /*resetEpoch=*/true);
    if (host_->Log) {
        host_->Log(selfId_,
                   "[tas] AutoRec (%s): rolled fresh MasterSeed=0x%016llX (%llu, prev=0x%016llX)",
                   reasonTag ? reasonTag : "autorec",
                   static_cast<unsigned long long>(nextSeed),
                   static_cast<unsigned long long>(nextSeed),
                   static_cast<unsigned long long>(prevSeed));
    }
    return true;
}

bool TasEngine::CheckMultiplayerQuestNow(bool inQuest,
                                         std::uint32_t* outMembers,
                                         bool* outIsGuest,
                                         bool allowPlayerUnitScan,
                                         char* outDiagBuf,
                                         std::size_t diagBufSz) const noexcept {
    QuestMultiplayerState st{};
    (void)ReadQuestMultiplayerStateSEH(exeBase_, exeEnd_, inQuest, st, allowPlayerUnitScan);
    if (outMembers) {
        const std::uint32_t plMembers =
            (st.aliveQuestPlayers > 1U && st.localQuestPlayers > 0U && st.remoteQuestPlayers > 0U)
                ? st.aliveQuestPlayers
                : 0U;
        *outMembers = (st.questMemberCount > plMembers) ? st.questMemberCount : plMembers;
    }
    if (outIsGuest) *outIsGuest = st.isGuest;
    if (outDiagBuf && diagBufSz > 0U) {
        std::snprintf(outDiagBuf, diagBufSz,
                      "sessOn=%d mem=%u host=%u self=%u guest=%d vil=%d inQ=%d scan=%d pl(alive=%u,local=%u,remote=%u)",
                      st.questSessionOnline ? 1 : 0,
                      st.questMemberCount,
                      st.hostIdx,
                      st.selfIdx,
                      st.isGuest ? 1 : 0,
                      st.isVillage ? 1 : 0,
                      inQuest ? 1 : 0,
                      allowPlayerUnitScan ? 1 : 0,
                      st.aliveQuestPlayers,
                      st.localQuestPlayers,
                      st.remoteQuestPlayers);
    }
    return st.isMultiplayer;
}

void TasEngine::EnsureRngTakeoverEnabled(bool resetEpoch) noexcept {
    if (!host_) return;
    SetKernelAutoReseedSuppressed(true);
    if (HostSupportsEngineMode(host_)) {
        const std::uint32_t curMode = host_->GetEngineMode();
        if (!hasSavedRngMode_) {
            savedRngMode_    = curMode;
            hasSavedRngMode_ = true;
        }
        if (curMode != kMhwRngModeTakeover) {
            host_->SetEngineMode(kMhwRngModeTakeover);
            if (host_->Log) {
                host_->Log(selfId_, "[tas] Switched mhw_rng mode %s -> TAKEOVER for deterministic TAS",
                           RngModeName(curMode));
            }
        }
    } else if (host_->SetTakeoverEnabled) {
        host_->SetTakeoverEnabled(true);
    }
    if (resetEpoch && host_->ResetEpoch) {
        (void)host_->ResetEpoch();
    }
}

void TasEngine::RestoreRngModeIfSaved() noexcept {
    if (!hasSavedRngMode_) return;
    hasSavedRngMode_ = false;
    if (HostSupportsEngineMode(host_)) {
        host_->SetEngineMode(savedRngMode_);
        if (host_->Log) {
            host_->Log(selfId_, "[tas] Restored mhw_rng mode -> %s", RngModeName(savedRngMode_));
        }
    }
}

void TasEngine::QueryLiveThkCritSeq(std::uint16_t& outThkSeq,
                                    std::uint16_t& outCritSeq) const noexcept {
    outThkSeq  = 0U;
    outCritSeq = 0U;
    if (!host_ || shuttingDown_.load(std::memory_order_acquire)) return;
    std::uint64_t thkDec = 0ULL;
    if (MhwThk_TryGetTotalDecisions(host_, &thkDec)) {
        outThkSeq = static_cast<std::uint16_t>(thkDec & 0xFFFFULL);
    }
    std::uint64_t critHits = 0ULL;
    if (MhwCrit_TryGetTotalHits(host_, &critHits)) {
        outCritSeq = static_cast<std::uint16_t>(critHits & 0xFFFFULL);
    }
}

void TasEngine::ApplySweetspotConfig(const SweetspotConfig& cfg, bool resetStats) noexcept {
    std::lock_guard<std::mutex> lk(sweetspotMx_);
    sweetspotCfg_ = cfg;
    if (resetStats) {
        sweetspotStats_ = SweetspotStats{};
    }
    sweetspotActive_.store(cfg.IsSteeringActive(), std::memory_order_release);
}

bool TasEngine::SetSweetspotMode(const char* rawSpec,
                                 std::string* outAppliedSpec,
                                 std::string* outErr) {
    SweetspotConfig cfg{};
    if (!ParseSweetspotModeSpec(rawSpec, cfg, outErr)) {
        return false;
    }
    ApplySweetspotConfig(cfg, /*resetStats=*/true);
    const std::string formatted = FormatSweetspotModeSpec(cfg);
    if (outAppliedSpec) {
        *outAppliedSpec = formatted;
    }

    // When enabling non-vanilla sweetspot steering outside TAS playback (pre-record practice),
    // ensure MIRA is at least SELECTIVE (never downgrade TAKEOVER!).
    if (cfg.IsSteeringActive() && HostSupportsEngineMode(host_)) {
        const std::uint32_t curRng = host_->GetEngineMode();
        if (curRng == kMhwRngModeOff || curRng == kMhwRngModeObserveOnly) {
            host_->SetEngineMode(kMhwRngModeSelective);
            if (host_->Log) {
                host_->Log(selfId_,
                           "[tas] Raised mhw_rng mode %s -> SELECTIVE for sweetspot steering (%s)",
                           RngModeName(curRng), formatted.c_str());
            }
        }
    }
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Sweetspot mode set -> %s", formatted.c_str());
    }
    return true;
}

void TasEngine::ResetSweetspotStats() {
    std::lock_guard<std::mutex> lk(sweetspotMx_);
    sweetspotStats_ = SweetspotStats{};
}

void TasEngine::GetSweetspotSnapshot(std::string& outModeStr, SweetspotStats& outStats) const {
    SweetspotConfig cfg{};
    {
        std::lock_guard<std::mutex> lk(sweetspotMx_);
        cfg      = sweetspotCfg_;
        outStats = sweetspotStats_;
    }
    outModeStr = FormatSweetspotModeSpec(cfg);
}

bool TasEngine::SnapshotLiveRngProfile(TasRngProfile& outProfile) const noexcept {
    outProfile = TasRngProfile{};
    {
        std::lock_guard<std::mutex> lk(sweetspotMx_);
        outProfile.sweetspot = sweetspotCfg_;
    }
    if (!host_ || shuttingDown_.load(std::memory_order_acquire)) return true;

    if (host_->GetMasterSeed) {
        outProfile.hasMasterSeed = true;
        outProfile.masterSeed    = host_->GetMasterSeed();
    }

    try {
        // Two-pass probe of optional `mhw.thk` v1 service (NEVER holds stateMx_!)
        {
            MhwRngServiceGuard<MhwThkServiceApi> thk(host_, kMhwThkServiceName, kMhwThkApiVersion);
            if (thk && thk->GetConfigSnapshot) {
                char presetName[128]{};
                char presetSha[80]{};
                char disabledTags[512]{};
                std::size_t bodyNeed = 0U;
                std::size_t cmdsNeed = 0U;
                (void)thk->GetConfigSnapshot(presetName, sizeof(presetName),
                                             presetSha, sizeof(presetSha),
                                             disabledTags, sizeof(disabledTags),
                                             nullptr, 0U, &bodyNeed,
                                             nullptr, 0U, &cmdsNeed);
                outProfile.hasThk          = true;
                outProfile.thkPreset       = presetName;
                outProfile.thkSha256       = presetSha;
                outProfile.thkDisabledTags = disabledTags;

                constexpr std::size_t kMaxBodyCap = 8U * 1024U * 1024U;
                constexpr std::size_t kMaxCmdsCap = 1U * 1024U * 1024U;
                const bool wantBody = (bodyNeed > 1U && bodyNeed <= kMaxBodyCap);
                const bool wantCmds = (cmdsNeed > 1U && cmdsNeed <= kMaxCmdsCap);
                if (wantBody || wantCmds) {
                    std::string bodyBuf(wantBody ? bodyNeed : 0U, '\0');
                    std::string cmdsBuf(wantCmds ? cmdsNeed : 0U, '\0');
                    std::size_t bodyNeed2 = 0U;
                    std::size_t cmdsNeed2 = 0U;
                    const bool ok2 = thk->GetConfigSnapshot(
                        nullptr, 0U, nullptr, 0U, nullptr, 0U,
                        bodyBuf.empty() ? nullptr : &bodyBuf[0], bodyBuf.size(), &bodyNeed2,
                        cmdsBuf.empty() ? nullptr : &cmdsBuf[0], cmdsBuf.size(), &cmdsNeed2);
                    if (!ok2 &&
                        ((bodyNeed2 > bodyBuf.size() && bodyNeed2 <= kMaxBodyCap) ||
                         (cmdsNeed2 > cmdsBuf.size() && cmdsNeed2 <= kMaxCmdsCap))) {
                        if (bodyNeed2 > bodyBuf.size() && bodyNeed2 <= kMaxBodyCap) {
                            bodyBuf.assign(bodyNeed2, '\0');
                        }
                        if (cmdsNeed2 > cmdsBuf.size() && cmdsNeed2 <= kMaxCmdsCap) {
                            cmdsBuf.assign(cmdsNeed2, '\0');
                        }
                        (void)thk->GetConfigSnapshot(
                            nullptr, 0U, nullptr, 0U, nullptr, 0U,
                            bodyBuf.empty() ? nullptr : &bodyBuf[0], bodyBuf.size(), &bodyNeed2,
                            cmdsBuf.empty() ? nullptr : &cmdsBuf[0], cmdsBuf.size(), &cmdsNeed2);
                    }
                    if (!bodyBuf.empty()) {
                        outProfile.thkPresetBody = bodyBuf.c_str();
                    }
                    if (!cmdsBuf.empty()) {
                        outProfile.thkCustomCmdsJoined = cmdsBuf.c_str();
                    }
                }
            }
        }

        // Probe optional `mhw.crit` v1 service (NEVER holds stateMx_!)
        {
            MhwRngServiceGuard<MhwCritServiceApi> crit(host_, kMhwCritServiceName, kMhwCritApiVersion);
            if (crit && crit->GetConfigSnapshot) {
                char critMode[256]{};
                char critRate[64]{};
                if (crit->GetConfigSnapshot(critMode, sizeof(critMode), critRate, sizeof(critRate))) {
                    outProfile.hasCrit  = true;
                    outProfile.critMode = critMode;
                    outProfile.critRate = (critRate[0] != '\0') ? critRate : "auto";
                }
            }
        }
    } catch (...) {
        return false;
    }
    return true;
}

void TasEngine::SnapshotLiveRngProfileIntoMeta(bool isFrame0Latch) noexcept {
    try {
        TasRngProfile prof{};
        (void)SnapshotLiveRngProfile(prof);
        const std::string swspStr = FormatSweetspotModeSpec(prof.sweetspot);

        std::vector<std::string> customCmds;
        if (prof.hasThk && !prof.thkCustomCmdsJoined.empty()) {
            const std::string& src = prof.thkCustomCmdsJoined;
            std::size_t pos = 0U;
            while (pos < src.size()) {
                std::size_t nl = src.find('\n', pos);
                if (nl == std::string::npos) nl = src.size();
                std::size_t end = nl;
                while (end > pos && (src[end - 1U] == '\r' || src[end - 1U] == ' ' || src[end - 1U] == '\t')) {
                    --end;
                }
                while (pos < end && (src[pos] == ' ' || src[pos] == '\t')) {
                    ++pos;
                }
                if (end > pos) {
                    customCmds.emplace_back(src.data() + pos, end - pos);
                }
                pos = (nl < src.size()) ? (nl + 1U) : src.size();
            }
        }

        const std::size_t bodyBytes = prof.thkPresetBody.size();
        const std::size_t cmdCount  = customCmds.size();
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            if (prof.hasMasterSeed) {
                tapeMeta_.rngMasterSeed    = prof.masterSeed;
                tapeMeta_.hasRngMasterSeed = true;
            }
            if (prof.hasThk) {
                tapeMeta_.rngThkPreset       = prof.thkPreset;
                tapeMeta_.rngThkPresetSha256 = prof.thkSha256;
                tapeMeta_.rngThkDisabledTags = prof.thkDisabledTags;
                tapeMeta_.rngThkPresetBody   = prof.thkPresetBody;
                tapeMeta_.rngThkCustomCmds   = std::move(customCmds);
            } else {
                tapeMeta_.rngThkPreset.clear();
                tapeMeta_.rngThkPresetSha256.clear();
                tapeMeta_.rngThkDisabledTags.clear();
                tapeMeta_.rngThkPresetBody.clear();
                tapeMeta_.rngThkCustomCmds.clear();
            }
            if (prof.hasCrit) {
                tapeMeta_.rngCritMode = prof.critMode;
                tapeMeta_.rngCritRate = prof.critRate.empty() ? "auto" : prof.critRate;
            } else {
                tapeMeta_.rngCritMode.clear();
                tapeMeta_.rngCritRate = "auto";
            }
            tapeMeta_.rngSweetspotMode = swspStr;
        }
        rngProfileCapturedAtF0_ = isFrame0Latch;

        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Captured %s RNG profile: seed=0x%llX(has=%d) thk='%s'(body=%zuB,cmds=%zu,has=%d) crit='%s'(rate=%s,has=%d) sweetspot='%s'",
                       isFrame0Latch ? "F0" : "live",
                       static_cast<unsigned long long>(prof.masterSeed), prof.hasMasterSeed ? 1 : 0,
                       prof.thkPreset.c_str(), bodyBytes, cmdCount, prof.hasThk ? 1 : 0,
                       prof.critMode.c_str(), prof.critRate.c_str(), prof.hasCrit ? 1 : 0,
                       swspStr.c_str());
        }
    } catch (...) {
    }
}

void TasEngine::SaveUserRngProfileIfNeeded() noexcept {
    SetKernelAutoReseedSuppressed(true);
    if (hasSavedUserRngProfile_) return;
    (void)SnapshotLiveRngProfile(savedUserRngProfile_);
    hasSavedUserRngProfile_ = true;
    if (host_ && host_->Log) {
        const std::string swsp = FormatSweetspotModeSpec(savedUserRngProfile_.sweetspot);
        host_->Log(selfId_,
                   "[tas] Saved user RNG profile before playback: seed=0x%llX(has=%d) thk='%s'(has=%d) crit='%s'(rate=%s,has=%d) sweetspot='%s'",
                   static_cast<unsigned long long>(savedUserRngProfile_.masterSeed),
                   savedUserRngProfile_.hasMasterSeed ? 1 : 0,
                   savedUserRngProfile_.thkPreset.c_str(), savedUserRngProfile_.hasThk ? 1 : 0,
                   savedUserRngProfile_.critMode.c_str(), savedUserRngProfile_.critRate.c_str(),
                   savedUserRngProfile_.hasCrit ? 1 : 0, swsp.c_str());
    }
}

void TasEngine::ResetRngPluginsRuntimeOnMainThread() noexcept {
    ResetSweetspotStats();
    if (!shuttingDown_.load(std::memory_order_acquire) && host_ && host_->ExecuteCommand) {
        (void)host_->ExecuteCommand("thk reset");
        if (!shuttingDown_.load(std::memory_order_acquire)) {
            (void)host_->ExecuteCommand("crit reset");
        }
    }
}

bool TasEngine::ApplyRngMetaToLivePluginsOnMainThread(const TasTapeMeta& meta,
                                                      bool onlyFillDefaults,
                                                      bool emitChatWarnings,
                                                      std::string* outAppliedSummary) noexcept {
    if (outAppliedSummary) {
        try { outAppliedSummary->clear(); } catch (...) {}
    }

    TasRngProfile live{};
    if (onlyFillDefaults) {
        (void)SnapshotLiveRngProfile(live);
    }

    const bool metaHasSeed = meta.hasRngMasterSeed || (meta.rngMasterSeed != 0ULL);
    const bool applySeed   = (!onlyFillDefaults) && metaHasSeed;

    const bool metaHasThk = !meta.rngThkPreset.empty() || !meta.rngThkPresetBody.empty() ||
                            !meta.rngThkCustomCmds.empty();
    const bool liveThkIsDefault = !live.hasThk ||
                                  (live.thkPreset.empty() && live.thkCustomCmdsJoined.empty());
    const bool applyThk = (!onlyFillDefaults) || (metaHasThk && liveThkIsDefault);

    const std::string metaCritLow = sweetspot_detail::ToLowerAscii(meta.rngCritMode);
    const bool metaHasCrit = !metaCritLow.empty() && metaCritLow != "vanilla";
    const std::string liveCritLow = sweetspot_detail::ToLowerAscii(live.critMode);
    const bool liveCritIsDefault = !live.hasCrit || liveCritLow.empty() || liveCritLow == "vanilla";
    const bool applyCrit = (!onlyFillDefaults) || (metaHasCrit && liveCritIsDefault);

    const std::string metaSwLow = sweetspot_detail::ToLowerAscii(meta.rngSweetspotMode);
    const bool metaHasSw = !metaSwLow.empty() && metaSwLow != "vanilla";
    const bool liveSwIsDefault = (FormatSweetspotModeSpec(live.sweetspot) == "vanilla");
    const bool applySw = (!onlyFillDefaults) || (metaHasSw && liveSwIsDefault);

    if (onlyFillDefaults && !applyThk && !applyCrit && !applySw) {
        return false;
    }

    const bool allowChatWarn = emitChatWarnings;
    bool appliedAny = false;
    std::string summary;
    auto appendSummary = [&](const std::string& part) {
        try {
            if (!summary.empty()) summary += ", ";
            summary += part;
        } catch (...) {
        }
    };

    // 0. Apply tape MasterSeed FIRST (before `mhw.thk` / `mhw.crit` ApplyConfig because
    //    `SetMasterSeed(..., true)` resets the MIRA RNG epoch and notifies plugins).
    //    Skipped when `onlyFillDefaults == true` so pre-record fallback never clobbers the user's chosen seed.
    if (applySeed && host_ && !shuttingDown_.load(std::memory_order_acquire) &&
        HostSupportsSetMasterSeed(host_)) {
        const std::uint64_t prevSeed = host_->GetMasterSeed ? host_->GetMasterSeed() : 0ULL;
        host_->SetMasterSeed(meta.rngMasterSeed, /*resetEpoch=*/true);
        appliedAny = true;
        char seedBuf[40]{};
        std::snprintf(seedBuf, sizeof(seedBuf), "seed=0x%llX",
                      static_cast<unsigned long long>(meta.rngMasterSeed));
        appendSummary(seedBuf);
        if (host_->Log) {
            host_->Log(selfId_, "[tas] Applied tape MasterSeed: 0x%016llX (prev=0x%016llX)",
                       static_cast<unsigned long long>(meta.rngMasterSeed),
                       static_cast<unsigned long long>(prevSeed));
        }
    }

    // 1. Apply `mhw.thk` config (or fall back to `thk reset` if service unavailable & !onlyFillDefaults)
    if (applyThk) {
        bool appliedViaThkSvc = false;
        if (host_ && !shuttingDown_.load(std::memory_order_acquire)) {
            MhwRngServiceGuard<MhwThkServiceApi> thk(host_, kMhwThkServiceName, kMhwThkApiVersion);
            if (thk && thk->ApplyConfig) {
                appliedViaThkSvc = true;
                std::string cmdsJoined;
                try {
                    for (std::size_t i = 0U; i < meta.rngThkCustomCmds.size(); ++i) {
                        if (meta.rngThkCustomCmds[i].empty()) continue;
                        if (!cmdsJoined.empty()) cmdsJoined.push_back('\n');
                        cmdsJoined += meta.rngThkCustomCmds[i];
                    }
                } catch (...) {
                }
                const bool hasPreset = !meta.rngThkPreset.empty() || !meta.rngThkPresetBody.empty();
                const char* presetName   = meta.rngThkPreset.c_str();
                const char* presetBody   = meta.rngThkPresetBody.empty() ? nullptr : meta.rngThkPresetBody.c_str();
                const char* disabledTags = !meta.rngThkDisabledTags.empty()
                    ? meta.rngThkDisabledTags.c_str()
                    : (hasPreset ? nullptr : "");
                const char* customCmds   = cmdsJoined.empty() ? nullptr : cmdsJoined.c_str();
                char errBuf[256]{};
                const bool ok = thk->ApplyConfig(presetName, presetBody, disabledTags, customCmds, errBuf, sizeof(errBuf));
                if (!ok) {
                    if (host_->Log) {
                        host_->Log(selfId_, "[tas] WARNING: mhw.thk ApplyConfig('%s') failed: %s",
                                   presetName, errBuf);
                    }
                    if (allowChatWarn && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync("[tas] WARNING: Failed to apply tape THK config ('%s'): %s",
                                               presetName, errBuf);
                    }
                } else {
                    appliedAny = true;
                    appendSummary(std::string("thk=") + (meta.rngThkPreset.empty() ? "(off)" : meta.rngThkPreset));
                    if (meta.rngThkPresetBody.empty() && !meta.rngThkPreset.empty() &&
                        !meta.rngThkPresetSha256.empty() && thk->GetConfigSnapshot) {
                        char loadedSha[80]{};
                        (void)thk->GetConfigSnapshot(nullptr, 0U, loadedSha, sizeof(loadedSha),
                                                     nullptr, 0U, nullptr, 0U, nullptr, nullptr, 0U, nullptr);
                        const std::string expectLow = sweetspot_detail::ToLowerAscii(meta.rngThkPresetSha256);
                        const std::string actualLow = sweetspot_detail::ToLowerAscii(std::string(loadedSha));
                        if (!actualLow.empty() && actualLow != expectLow) {
                            if (host_->Log) {
                                host_->Log(selfId_,
                                           "[tas] WARNING: Disk THK preset '%s' SHA-256 mismatch (tape=%s disk=%s)",
                                           meta.rngThkPreset.c_str(), expectLow.c_str(), actualLow.c_str());
                            }
                            if (allowChatWarn && host_->ChatPrintfAsync) {
                                host_->ChatPrintfAsync(
                                    "[tas] WARNING: Disk THK preset '%s' SHA-256 mismatch (tape=%.12s.. disk=%.12s..) — replay may desync!",
                                    meta.rngThkPreset.c_str(), expectLow.c_str(), actualLow.c_str());
                            }
                        }
                    }
                }
            }
        }
        if (!onlyFillDefaults && !appliedViaThkSvc && !shuttingDown_.load(std::memory_order_acquire) &&
            host_ && host_->ExecuteCommand) {
            (void)host_->ExecuteCommand("thk reset");
        }
    }

    // 2. Apply `mhw.crit` config
    if (applyCrit) {
        bool appliedViaCritSvc = false;
        if (host_ && !shuttingDown_.load(std::memory_order_acquire)) {
            MhwRngServiceGuard<MhwCritServiceApi> crit(host_, kMhwCritServiceName, kMhwCritApiVersion);
            if (crit && crit->ApplyConfig) {
                appliedViaCritSvc = true;
                const char* modeStr = meta.rngCritMode.empty() ? "vanilla" : meta.rngCritMode.c_str();
                const char* rateStr = meta.rngCritRate.empty() ? "auto" : meta.rngCritRate.c_str();
                char errBuf[256]{};
                if (!crit->ApplyConfig(modeStr, rateStr, errBuf, sizeof(errBuf))) {
                    if (host_->Log) {
                        host_->Log(selfId_, "[tas] WARNING: mhw.crit ApplyConfig('%s', rate='%s') failed: %s",
                                   modeStr, rateStr, errBuf);
                    }
                    if (allowChatWarn && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync("[tas] WARNING: Failed to apply tape Crit config ('%s'): %s",
                                               modeStr, errBuf);
                    }
                } else {
                    appliedAny = true;
                    appendSummary(std::string("crit=") + modeStr + "(" + rateStr + ")");
                }
            }
        }
        if (!onlyFillDefaults && !appliedViaCritSvc && !shuttingDown_.load(std::memory_order_acquire) &&
            host_ && host_->ExecuteCommand) {
            (void)host_->ExecuteCommand("crit reset");
        }
    }

    // 3. Apply tape sweetspot mode (default `vanilla`) and reset cursor + stats
    if (applySw) {
        SweetspotConfig swspCfg{};
        std::string swspErr;
        const char* swspSpec = meta.rngSweetspotMode.empty() ? "vanilla" : meta.rngSweetspotMode.c_str();
        if (!ParseSweetspotModeSpec(swspSpec, swspCfg, &swspErr)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] WARNING: Invalid tape sweetspot_mode '%s' (%s); falling back to vanilla",
                           swspSpec, swspErr.c_str());
            }
            if (allowChatWarn && host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] WARNING: Invalid tape sweetspot_mode '%s'; using vanilla.", swspSpec);
            }
            swspCfg = SweetspotConfig{};
        }
        ApplySweetspotConfig(swspCfg, /*resetStats=*/true);
        appliedAny = true;
        appendSummary(std::string("sweetspot=") + FormatSweetspotModeSpec(swspCfg));
    }

    lastShmRngPollMs_ = 0ULL;
    shmDirty_.store(true, std::memory_order_release);
    if (outAppliedSummary) {
        try { *outAppliedSummary = summary; } catch (...) {}
    }
    return appliedAny;
}

void TasEngine::ApplyTapeRngFallbackBeforeRecordOnMainThread(const std::string& targetTapeName) noexcept {
    try {
        TasTapeMeta srcMeta{};
        bool haveSrc = false;

        {
            std::lock_guard<std::mutex> lk(stateMx_);
            if (targetTapeName.empty() || targetTapeName == tapeName_) {
                const std::string critLow = sweetspot_detail::ToLowerAscii(tapeMeta_.rngCritMode);
                const std::string swLow   = sweetspot_detail::ToLowerAscii(tapeMeta_.rngSweetspotMode);
                const bool hasAny = !tapeMeta_.rngThkPreset.empty() ||
                                    !tapeMeta_.rngThkPresetBody.empty() ||
                                    !tapeMeta_.rngThkCustomCmds.empty() ||
                                    (!critLow.empty() && critLow != "vanilla") ||
                                    (!swLow.empty() && swLow != "vanilla");
                if (hasAny) {
                    srcMeta = tapeMeta_;
                    haveSrc = true;
                }
            }
        }

        if (!haveSrc && !targetTapeName.empty() && !tasDir_.empty()) {
            const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, targetTapeName) + ".mtas";
            TasTapeMeta diskMeta{};
            std::vector<TasTapeMarker> diskMks;
            if (LoadTapeMtasHeaderOnly(mtasPath.c_str(), diskMeta, diskMks, nullptr)) {
                const std::string critLow = sweetspot_detail::ToLowerAscii(diskMeta.rngCritMode);
                const std::string swLow   = sweetspot_detail::ToLowerAscii(diskMeta.rngSweetspotMode);
                const bool hasAny = !diskMeta.rngThkPreset.empty() ||
                                    !diskMeta.rngThkPresetBody.empty() ||
                                    !diskMeta.rngThkCustomCmds.empty() ||
                                    (!critLow.empty() && critLow != "vanilla") ||
                                    (!swLow.empty() && swLow != "vanilla");
                if (hasAny) {
                    srcMeta = std::move(diskMeta);
                    haveSrc = true;
                }
            }
        }

        if (!haveSrc) return;

        std::string appliedSummary;
        if (ApplyRngMetaToLivePluginsOnMainThread(srcMeta, /*onlyFillDefaults=*/true,
                                                  /*emitChatWarnings=*/true, &appliedSummary)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Auto-applied saved [rng] before recording '%s': %s",
                           targetTapeName.c_str(), appliedSummary.c_str());
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] Auto-applied '%s' [rng] for recording: %s",
                                       targetTapeName.c_str(), appliedSummary.c_str());
            }
        }
    } catch (...) {
    }
}

bool TasEngine::ApplyTapeRngDirectOnMainThread(const std::string& tapeNameOrEmpty,
                                               std::string* outSummary,
                                               std::string* outErr) noexcept {
    try {
        TasTapeMeta srcMeta{};
        bool haveSrc = false;
        std::string resolvedName;

        const std::string reqClean = tapeNameOrEmpty.empty()
            ? std::string()
            : SanitizeTapeName(tapeNameOrEmpty.c_str());

        if (!reqClean.empty() && !tasDir_.empty()) {
            const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, reqClean) + ".mtas";
            std::vector<TasTapeMarker> mks;
            if (LoadTapeMtasHeaderOnly(mtasPath.c_str(), srcMeta, mks, nullptr)) {
                haveSrc      = true;
                resolvedName = reqClean;
            }
        }
        if (!haveSrc) {
            std::lock_guard<std::mutex> lk(stateMx_);
            if (reqClean.empty() || reqClean == tapeName_) {
                srcMeta      = tapeMeta_;
                resolvedName = tapeName_;
                haveSrc      = true;
            }
        }
        if (!haveSrc && !reqClean.empty()) {
            if (outErr) *outErr = "Tape '" + reqClean + ".mtas' not found";
            return false;
        }
        if (!haveSrc) {
            if (outErr) *outErr = "No tape loaded or specified";
            return false;
        }

        std::string summary;
        (void)ApplyRngMetaToLivePluginsOnMainThread(srcMeta, /*onlyFillDefaults=*/false,
                                                    /*emitChatWarnings=*/true, &summary);
        if (outSummary) {
            *outSummary = summary.empty() ? ("applied '" + resolvedName + "' [rng]") : summary;
        }
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Directly applied '%s' [rng] to live game: %s",
                       resolvedName.c_str(), summary.c_str());
        }
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync("[tas] Applied '%s' [rng] -> %s",
                                   resolvedName.c_str(),
                                   summary.empty() ? "done" : summary.c_str());
        }
        return true;
    } catch (...) {
        if (outErr) {
            try { *outErr = "Exception applying tape [rng]"; } catch (...) {}
        }
        return false;
    }
}

void TasEngine::ApplyTapeRngProfileOnMainThread(bool emitChatWarnings) noexcept {
    SaveUserRngProfileIfNeeded();

    TasTapeMeta meta{};
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        meta = tapeMeta_;
    }

    std::string summary;
    (void)ApplyRngMetaToLivePluginsOnMainThread(meta, /*onlyFillDefaults=*/false,
                                                emitChatWarnings, &summary);
    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] Applied tape RNG profile: %s (body=%zuB, cmds=%zu)",
                   summary.c_str(), meta.rngThkPresetBody.size(), meta.rngThkCustomCmds.size());
    }
}

void TasEngine::RestoreUserRngProfileIfSaved() noexcept {
    if (!hasSavedUserRngProfile_) return;
    TasRngProfile saved = std::move(savedUserRngProfile_);
    savedUserRngProfile_    = TasRngProfile{};
    hasSavedUserRngProfile_ = false;

    ApplySweetspotConfig(saved.sweetspot, /*resetStats=*/true);
    lastShmRngPollMs_ = 0ULL;
    shmDirty_.store(true, std::memory_order_release);

    if (host_) {
        if (saved.hasMasterSeed && HostSupportsSetMasterSeed(host_)) {
            host_->SetMasterSeed(saved.masterSeed, /*resetEpoch=*/true);
        }
        if (saved.hasThk) {
            MhwRngServiceGuard<MhwThkServiceApi> thk(host_, kMhwThkServiceName, kMhwThkApiVersion);
            if (thk && thk->ApplyConfig) {
                const char* bodyPtr = saved.thkPresetBody.empty() ? nullptr : saved.thkPresetBody.c_str();
                const char* cmdsPtr = saved.thkCustomCmdsJoined.empty() ? nullptr : saved.thkCustomCmdsJoined.c_str();
                char errBuf[256]{};
                if (!thk->ApplyConfig(saved.thkPreset.c_str(), bodyPtr,
                                      saved.thkDisabledTags.c_str(), cmdsPtr,
                                      errBuf, sizeof(errBuf)) && host_->Log) {
                    host_->Log(selfId_, "[tas] WARNING: Restoring user THK profile '%s' failed: %s",
                               saved.thkPreset.c_str(), errBuf);
                }
            }
        }
        if (saved.hasCrit) {
            MhwRngServiceGuard<MhwCritServiceApi> crit(host_, kMhwCritServiceName, kMhwCritApiVersion);
            if (crit && crit->ApplyConfig) {
                const char* modeStr = saved.critMode.empty() ? "vanilla" : saved.critMode.c_str();
                const char* rateStr = saved.critRate.empty() ? "auto" : saved.critRate.c_str();
                char errBuf[256]{};
                if (!crit->ApplyConfig(modeStr, rateStr, errBuf, sizeof(errBuf)) && host_->Log) {
                    host_->Log(selfId_, "[tas] WARNING: Restoring user Crit profile '%s' failed: %s",
                               modeStr, errBuf);
                }
            }
        }
        if (host_->Log) {
            host_->Log(selfId_,
                       "[tas] Restored user RNG profile: seed=0x%llX(has=%d) thk='%s'(has=%d) crit='%s'(rate=%s,has=%d) sweetspot='%s'",
                       static_cast<unsigned long long>(saved.masterSeed), saved.hasMasterSeed ? 1 : 0,
                       saved.thkPreset.c_str(), saved.hasThk ? 1 : 0,
                       saved.critMode.c_str(), saved.critRate.c_str(), saved.hasCrit ? 1 : 0,
                       FormatSweetspotModeSpec(saved.sweetspot).c_str());
        }
    }
}

void TasEngine::SaveUserShortcutPageIfNeeded() noexcept {
    if (hasSavedUserShortcutPage_) return;
    std::uint32_t pg = 0U;
    std::uint32_t arenaPg = 0U;
    bool hasArena = false;
    if (ReadShortcutPageSEH(exeBase_, exeEnd_, pg, &arenaPg, &hasArena)) {
        savedUserShortcutPage_         = pg;
        savedUserArenaShortcutPage_    = arenaPg;
        hasSavedUserShortcutPage_      = true;
        hasSavedUserArenaShortcutPage_ = hasArena;
    }
}

void TasEngine::RestoreUserShortcutPageIfSaved() noexcept {
    if (!hasSavedUserShortcutPage_) return;
    const std::uint32_t pg      = savedUserShortcutPage_;
    const std::uint32_t arenaPg = savedUserArenaShortcutPage_;
    const bool          hadArena = hasSavedUserArenaShortcutPage_;
    hasSavedUserShortcutPage_      = false;
    hasSavedUserArenaShortcutPage_ = false;
    if (WriteShortcutPageSEH(exeBase_, exeEnd_, pg, hadArena, arenaPg)) {
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Restored user shortcut_page -> %u (arena=%d:%u)",
                       pg, hadArena ? 1 : 0, arenaPg);
        }
    }
}

void TasEngine::SnapshotInitialUiStateIntoMeta() noexcept {
    std::uint32_t pg = 0U;
    const bool gotPg = ReadShortcutPageSEH(exeBase_, exeEnd_, pg);
    std::uint8_t dev = 0U;
    const bool gotDev = ReadKbActiveDeviceSEH(exeBase_, exeEnd_, dev);
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        tapeMeta_.shortcutPage        = gotPg ? static_cast<std::int32_t>(pg) : 0;
        tapeMeta_.initialActiveDevice = gotDev ? dev : 0U;
    }
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Captured F0 initial UI state: shortcut_page=%u(ok=%d) active_device=%u(ok=%d)",
                   pg, gotPg ? 1 : 0, static_cast<unsigned>(dev), gotDev ? 1 : 0);
    }
}

void TasEngine::ApplyTapeInitialUiState() noexcept {
    SaveUserShortcutPageIfNeeded();
    std::int32_t rawPage = 0;
    std::uint8_t targetDev = 0U;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        rawPage   = tapeMeta_.shortcutPage;
        targetDev = tapeMeta_.initialActiveDevice;
    }
    const std::uint32_t targetPage = (rawPage >= 0 && rawPage < 4) ? static_cast<std::uint32_t>(rawPage) : 0U;
    const std::uint32_t guiMode    = (targetDev != 0U) ? 2U : 0U;
    const bool okPg  = WriteShortcutPageSEH(exeBase_, exeEnd_, targetPage, true, targetPage);
    const bool okDev = WriteKbActiveDeviceSEH(exeBase_, exeEnd_, targetDev);
    const bool okGui = WriteGuiInputModeSEH(exeBase_, exeEnd_, guiMode);
    SuppressLiveMouseAndKbCamSEH(exeBase_, false);
    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] Applied tape initial UI state: shortcut_page=%u(ok=%d) active_device=%u(ok=%d) gui_mode=%u(ok=%d)",
                   targetPage, okPg ? 1 : 0, static_cast<unsigned>(targetDev), okDev ? 1 : 0,
                   guiMode, okGui ? 1 : 0);
    }
}

void TasEngine::SaveUserTurboSettingsIfNeeded(std::uintptr_t mhMain) noexcept {
    if (hasSavedTurboSettings_ || !IsUserPtr(mhMain)) return;
    std::uint64_t wallMs = 0ULL;
    std::uint32_t wallF  = 0U;
    std::uint8_t  fixFr  = 0U;
    float         fpsLim = 60.0f;
    std::uint32_t reqThr = 0U;
    std::uint8_t  pNext  = 0U;
    std::uint8_t  pIdle  = 0U;
    if (ReadMainTimingFieldsSEH(mhMain, wallMs, wallF, fixFr, fpsLim, reqThr, pNext, pIdle)) {
        savedFixedFrameRate_ = fixFr;
        savedFpsLimit_       = (fpsLim > 1.0f && fpsLim < 10000.0f) ? fpsLim : 60.0f;
    }
    (void)ReadSwapIntervalSEH(exeBase_, savedSwapInterval_);
    hasSavedTurboSettings_ = true;
}

void TasEngine::ApplyTurboState(std::uintptr_t mhMain, bool enable) noexcept {
    if (!IsUserPtr(mhMain)) return;
    if (enable) {
        SaveUserTurboSettingsIfNeeded(mhMain);
        // Disable VSync immediately for uncapped Present; +0x60=0 / +0x5C=1e6f are scoped
        // strictly around orig(mhMain) in OnMainUpdateTiming (#236/#237) so sMain::move/render
        // never see an exposed 1e6f cap!
        WriteRenderSwapIntervalSEH(exeBase_, 0U);
        turboActive_.store(true, std::memory_order_release);
    } else {
        if (hasSavedTurboSettings_) {
            WriteMainTurboRegsSEH(exeBase_, mhMain, savedFixedFrameRate_, savedFpsLimit_, savedSwapInterval_);
            if (!determinismActive_.load(std::memory_order_acquire)) {
                hasSavedTurboSettings_ = false;
            }
        }
        turboActive_.store(false, std::memory_order_release);
    }
}

void TasEngine::ApplyPauseRegisters(std::uintptr_t mhMain, bool freeze, std::int32_t stepCount) noexcept {
    if (!IsUserPtr(mhMain)) return;
    if (freeze) {
        WriteMainPauseRegsSEH(mhMain, 1U, 0U, 1U, stepCount);
        tasOwnsPause_ = true;
    } else {
        WriteMainPauseRegsSEH(mhMain, 0U, 0U, 0U, 0);
        tasOwnsPause_ = false;
    }
}

void TasEngine::RestoreAllEngineOverrides(std::uintptr_t mhMain) noexcept {
    // Keep `sMain+0x38` (`mWallMs`) strictly monotonic when leaving virtual clock after Turbo FF (#284/#285/#286),
    // preventing false unsigned timeouts in `cWorldExtraSavedataPc @ 0x14032EA30` & 45s lobby stalls.
    if (virtualClockAnchored_ && IsUserPtr(mhMain)) {
        (void)PreserveMonotonicWallClockSEH(mhMain);
    }
    // Kick Wwise worker once non-blockingly if Queue1 still has backlog on stop/restore.
    if (exeBase_ != 0U) {
        std::uint32_t q1Used = 0U;
        if (ReadWwiseQueue1UsageSEH(exeBase_ + addr::kRvaWwiseQueue1, q1Used) &&
            q1Used >= kWwiseQ1WakeThreshold) {
            TryWakeWwiseUpdateThread();
        }
    }
    wwiseQ1DropCount_.store(0ULL, std::memory_order_release);
    wwiseQ1MaxUsed_.store(0U, std::memory_order_release);
    wwiseWaitTicks_.store(0ULL, std::memory_order_release);
    wwiseWakeCount_.store(0ULL, std::memory_order_release);
    renderSkipCtrl_.Reset();
    renderSkipActive_.store(false, std::memory_order_release);
    lastNetMoveMs_ = 0ULL;
    ffMtCtrl_.Deactivate();
    (void)SyncFfMtTripwireObserverOnMainThread(false);
    StopPadVibrationViaExeSEH(exeBase_, exeEnd_, true);
    ClearPreRestartInputBlockSEH(exeBase_, exeEnd_);
    if (IsUserPtr(mhMain)) {
        RestoreSingleThreadIfSaved(mhMain);
        ApplyTurboState(mhMain, false);
        hasSavedTurboSettings_ = false;
        ApplyPauseRegisters(mhMain, false, 0);
    } else {
        determinismActive_.store(false, std::memory_order_release);
        RestoreParallelContactsIfSaved(0U);
        // Unconditionally clear saved override flags even when mhMain == 0 (P1-3)
        hasSavedThreadNum_       = false;
        hasSavedActiveThreadNum_ = false;
        hasSavedTurboSettings_   = false;
        turboActive_.store(false, std::memory_order_release);
        tasOwnsPause_            = false;
    }
    RestoreJoinBlocksIfSaved();
    RestoreUserShortcutPageIfSaved();
    RestoreUserRngProfileIfSaved();
    RestoreRngModeIfSaved();
    SetKernelAutoReseedSuppressed(false);
    restartRecAutoReseedRolled_ = false;
    paused_.store(false, std::memory_order_release);
    pausedFromRecording_.store(false, std::memory_order_release);
    pausedFromPlaying_.store(false, std::memory_order_release);
    hasFfTarget_.store(false, std::memory_order_release);
    ffTargetFrame_.store(0U, std::memory_order_release);
    postRestartTurbo_        = false;
    postRestartHasFfTarget_  = false;
    postRestartFfTargetFrame_= 0xFFFFFFFFU;
    verify10TrialUsedTurbo_  = false;
    restartInProgress_.store(false, std::memory_order_release);
    pendingAutoPause_        = false;
    slowFactor_.store(1U, std::memory_order_release);
    slowCadenceTick_         = 0ULL;
    virtualClockAnchored_    = false;
    externalPauseWarned_.store(false, std::memory_order_release);
    warnedNativeChatOpen_    = false;
    // Bug A1 (#114): ALWAYS force AutoRec watchdog re-seed on the first IDLE tick after ANY
    // abort / stop / cancel / quest leave so a stale Hub `autoRecPrevInQuest_ = false` can NEVER
    // fire a phantom `QuestEnter -> WaitingControl` input lockout mid-quest or on Reward screens!
    autoRecWatcherInit_      = false;
}

void TasEngine::AutoSaveRecordedTapeOnMainThread(const char* reasonTag, bool forceSave) noexcept {
    if ((!forceSave && !hasUnsavedRecording_.load(std::memory_order_acquire)) || frames_.empty()) return;
    try {
        if (!rngProfileCapturedAtF0_) {
            SnapshotLiveRngProfileIntoMeta(/*isFrame0Latch=*/false);
        }
        std::string curName;
        TasTapeMeta meta{};
        std::vector<TasTapeMarker> markers;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            curName = tapeName_;
            meta    = tapeMeta_;
            markers = tapeMarkers_;
        }

        EnsureTapeParentDirA(tasDir_, curName);
        const std::string basePath = BuildTapeBasePathFromClean(tasDir_, curName);
        const std::string mtasPath = basePath + ".mtas";
        const std::string fpPath   = basePath + ".fp.bin";

        meta.fps         = GetTargetFps();
        meta.totalFrames = frames_.size();
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            tapeMeta_.fps = meta.fps;
        }
        if (host_ && host_->GetMasterSeed && (!rngProfileCapturedAtF0_ || !meta.hasRngMasterSeed)) {
            meta.rngMasterSeed    = host_->GetMasterSeed();
            meta.hasRngMasterSeed = true;
        }

        std::string bkStem;
        if (BackupExistingTapeFilesA(tasDir_, curName, /*backupMtas=*/true, /*backupFp=*/true, &bkStem)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Auto-backed up previous '%s' -> backups\\%s.mtas",
                           curName.c_str(), bkStem.c_str());
            }
        }

        const TasInputCoverageStats cov = ComputeInputCoverageStats(frames_);
        std::string err;
        if (SaveTapeMtas(mtasPath.c_str(), frames_, meta, markers, &err)) {
            hasUnsavedRecording_.store(false, std::memory_order_release);
            hasUnsavedEdits_.store(false, std::memory_order_release);
            if (!recFingerprints_.empty() && recFingerprints_.size() == frames_.size()) {
                std::string fpErr;
                (void)SaveFingerprintsBin(fpPath.c_str(), recFingerprints_.data(), recFingerprints_.size(), &fpErr);
                refFingerprints_ = recFingerprints_;
                refFpCount_.store(static_cast<std::uint32_t>(refFingerprints_.size()), std::memory_order_release);
            } else if (!recFingerprints_.empty() && !splicedRecording_) {
                std::string fpErr;
                (void)SaveFingerprintsBin(fpPath.c_str(), recFingerprints_.data(), recFingerprints_.size(), &fpErr);
                refFingerprints_ = recFingerprints_;
                refFpCount_.store(static_cast<std::uint32_t>(refFingerprints_.size()), std::memory_order_release);
            }
            if (!recSnaps_.empty() && (!splicedRecording_ || recSnaps_.size() == frames_.size())) {
                refSnaps_ = recSnaps_;
            }
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Auto-saved '%s' (%s) -> %s (%uF | pad=%u cmd=%u kbm=%u hotbar=%u mouse=%u cam=%u, fps=%zu)",
                           curName.c_str(), reasonTag ? reasonTag : "auto", mtasPath.c_str(),
                           cov.totalFrames, cov.padFrames, cov.cmdFrames, cov.kbmFullFrames,
                           cov.hotbarFrames, cov.mouseFrames, cov.camFrames, recFingerprints_.size());
            }
            if (host_ && host_->ChatPrintfAsync && (!reasonTag || std::strcmp(reasonTag, "shutdown") != 0)) {
                host_->ChatPrintfAsync(
                    "[tas] Auto-saved '%s' (%uF | pad=%u cmd=%u kbm=%u hotbar=%u mouse=%u cam=%u) -> %s",
                    curName.c_str(), cov.totalFrames, cov.padFrames, cov.cmdFrames,
                    cov.kbmFullFrames, cov.hotbarFrames, cov.mouseFrames, cov.camFrames,
                    mtasPath.c_str());
            }
        } else {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Auto-save '%s' FAILED (%s): %s",
                           curName.c_str(), reasonTag ? reasonTag : "auto", err.c_str());
            }
            if (host_ && host_->ChatPrintfAsync && (!reasonTag || std::strcmp(reasonTag, "shutdown") != 0)) {
                host_->ChatPrintfAsync("[tas] ERROR: Auto-save '%s' FAILED: %s", curName.c_str(), err.c_str());
            }
        }
    } catch (...) {
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Auto-save FAILED (%s): out of memory", reasonTag ? reasonTag : "auto");
        }
    }
}

bool TasEngine::SaveAutoRecTapeOnMainThread(const char* defaultTag) noexcept {
    if (!autoRecActive_ || frames_.empty()) {
        recSawClear_ = false;
        recSawFail_  = false;
        return false;
    }
    try {
        if (!rngProfileCapturedAtF0_) {
            SnapshotLiveRngProfileIntoMeta(/*isFrame0Latch=*/false);
        }

        const char* finalTag = recSawClear_ ? "clear"
                             : recSawFail_  ? "fail"
                                            : (defaultTag && defaultTag[0] != '\0' ? defaultTag : "stop");

        TasTapeMeta meta{};
        std::vector<TasTapeMarker> markers;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            meta    = tapeMeta_;
            markers = tapeMarkers_;
        }

        const std::uint32_t qid = (autoRecQuestId_ > 0U)
                                    ? autoRecQuestId_
                                    : ((meta.questId > 0U) ? meta.questId
                                                           : ((restartQuestId_ > 0U) ? restartQuestId_ : addr::kQuestIdFatalis));
        meta.questId     = qid;
        meta.fps         = GetTargetFps();
        meta.totalFrames = frames_.size();
        // CRITICAL INVARIANT: preserve the outgoing run's latched Frame-0 MasterSeed!
        // Only query live host seed if F0 capture somehow didn't run.
        if (host_ && host_->GetMasterSeed && (!rngProfileCapturedAtF0_ || !meta.hasRngMasterSeed)) {
            meta.rngMasterSeed    = host_->GetMasterSeed();
            meta.hasRngMasterSeed = true;
        }

        const std::string autoDir = tasDir_ + "\\auto";
        MakeDirectoryRecursiveA(autoDir);

        SYSTEMTIME st{};
        ::GetLocalTime(&st);
        char baseStemBuf[96]{};
        std::snprintf(baseStemBuf, sizeof(baseStemBuf),
                      "Q%u_%04u%02u%02u_%02u%02u%02u_%s_%uF",
                      qid,
                      static_cast<unsigned>(st.wYear), static_cast<unsigned>(st.wMonth),
                      static_cast<unsigned>(st.wDay), static_cast<unsigned>(st.wHour),
                      static_cast<unsigned>(st.wMinute), static_cast<unsigned>(st.wSecond),
                      finalTag, frames_.size());

        std::string stem = baseStemBuf;
        for (int suffix = 1; suffix <= 99; ++suffix) {
            const std::string candMtas = autoDir + "\\" + stem + ".mtas";
            const std::string candFp   = autoDir + "\\" + stem + ".fp.bin";
            if (::GetFileAttributesA(candMtas.c_str()) == INVALID_FILE_ATTRIBUTES &&
                ::GetFileAttributesA(candFp.c_str()) == INVALID_FILE_ATTRIBUTES) {
                break;
            }
            char sbuf[16]{};
            std::snprintf(sbuf, sizeof(sbuf), "_%02d", suffix);
            stem = std::string(baseStemBuf) + sbuf;
        }

        // Enforce 58-char stem cap cleanly while keeping `_<tag>_<frames>F` intact
        const std::string cleanAutoName = SanitizeTapeNameImpl(("auto/" + stem).c_str());
        const std::string basePath      = BuildTapeBasePathFromClean(tasDir_, cleanAutoName);
        const std::string mtasPath      = basePath + ".mtas";
        const std::string fpPath        = basePath + ".fp.bin";

        std::string err;
        if (!SaveTapeMtas(mtasPath.c_str(), frames_, meta, markers, &err)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] AutoRec save '%s' FAILED: %s", cleanAutoName.c_str(), err.c_str());
            }
            if (host_ && host_->ChatPrintfAsync && (!defaultTag || std::strcmp(defaultTag, "shutdown") != 0)) {
                host_->ChatPrintfAsync("[tas] ERROR: AutoRec save '%s' FAILED: %s", cleanAutoName.c_str(), err.c_str());
            }
            return false;
        }

        if (!recFingerprints_.empty()) {
            std::string fpErr;
            (void)SaveFingerprintsBin(fpPath.c_str(), recFingerprints_.data(), recFingerprints_.size(), &fpErr);
        }

        hasUnsavedRecording_.store(false, std::memory_order_release);
        recSawClear_ = false;
        recSawFail_  = false;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            lastAutoSavedTape_ = cleanAutoName;
        }

        const std::uint32_t pruned = PruneAutoRecTapesA(tasDir_, autoRecMaxResets_.load(std::memory_order_acquire));
        shmDirty_.store(true, std::memory_order_release);

        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] AutoRec saved '%s' (%uF, seed=0x%016llX, fp=%zu, pruned=%u) -> %s",
                       cleanAutoName.c_str(), frames_.size(),
                       static_cast<unsigned long long>(meta.rngMasterSeed),
                       recFingerprints_.size(), pruned, mtasPath.c_str());
        }
        if (host_ && host_->ChatPrintfAsync &&
            !shuttingDown_.load(std::memory_order_acquire) &&
            (!defaultTag || std::strcmp(defaultTag, "shutdown") != 0)) {
            host_->ChatPrintfAsync("[tas] AutoRec saved '%s' (%uF, tag=%s, seed=0x%llX).",
                                   cleanAutoName.c_str(), frames_.size(), finalTag,
                                   static_cast<unsigned long long>(meta.rngMasterSeed));
        }
        return true;
    } catch (...) {
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] AutoRec save FAILED: out of memory");
        }
        return false;
    }
}

void TasEngine::FlushActiveAutoRecOnMainThread(const char* tag, bool saveFrames) noexcept {
    if (!autoRecActive_) return;
    if (saveFrames && !frames_.empty()) {
        (void)SaveAutoRecTapeOnMainThread(tag ? tag : "stop");
    }
    autoRecActive_ = false;
    autoRecActiveAtomic_.store(false, std::memory_order_release);
    autoRecQuestId_ = 0U;
    recSawInQuest_  = false;
    recSawClear_    = false;
    recSawFail_     = false;
    frames_.clear();
    frameCount_.store(0U, std::memory_order_release);
    curFrame_.store(0U, std::memory_order_release);
    recFingerprints_.clear();
    recFpCount_.store(0U, std::memory_order_release);
    recSnaps_.clear();
    hasUnsavedRecording_.store(false, std::memory_order_release);
    hasUnsavedEdits_.store(false, std::memory_order_release);
    splicedRecording_ = false;
    tapeEditGen_.fetch_add(1ULL, std::memory_order_acq_rel);
    shmDirty_.store(true, std::memory_order_release);
}

bool TasEngine::SaveTapeOnMainThread(const std::string& cleanNameOrEmpty) noexcept {
    try {
        if (frames_.empty()) {
            if (host_ && host_->ChatPrintAsync) {
                host_->ChatPrintAsync("[tas] Save failed: no frames to save.");
            }
            return false;
        }

        MakeDirectoryRecursiveA(tasDir_);
        const EngineMode curModeSave = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
        const bool isMidQuestRecSave = !rngProfileCapturedAtF0_ &&
            (curModeSave == EngineMode::Recording ||
             (curModeSave == EngineMode::Paused && pausedFromRecording_.load(std::memory_order_acquire)) ||
             hasUnsavedRecording_.load(std::memory_order_acquire));
        if (isMidQuestRecSave) {
            SnapshotLiveRngProfileIntoMeta(/*isFrame0Latch=*/false);
        }
        std::string curName;
        TasTapeMeta meta{};
        std::vector<TasTapeMarker> markers;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            if (!cleanNameOrEmpty.empty()) {
                tapeName_ = cleanNameOrEmpty;
            }
            curName = tapeName_;
            meta    = tapeMeta_;
            markers = tapeMarkers_;
        }

        EnsureTapeParentDirA(tasDir_, curName);
        const std::string basePath = BuildTapeBasePathFromClean(tasDir_, curName);
        const std::string mtasPath = basePath + ".mtas";
        const std::string fpPath   = basePath + ".fp.bin";

        meta.fps         = GetTargetFps();
        meta.totalFrames = frames_.size();
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            tapeMeta_.fps = meta.fps;
        }
        if (host_ && host_->GetMasterSeed && (isMidQuestRecSave || !meta.hasRngMasterSeed)) {
            meta.rngMasterSeed    = host_->GetMasterSeed();
            meta.hasRngMasterSeed = true;
        }

        std::string bkStem;
        if (BackupExistingTapeFilesA(tasDir_, curName, /*backupMtas=*/true, /*backupFp=*/true, &bkStem)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Backed up previous '%s' -> backups\\%s.mtas",
                           curName.c_str(), bkStem.c_str());
            }
        }

        std::string err;
        if (!SaveTapeMtas(mtasPath.c_str(), frames_, meta, markers, &err)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Save '%s' FAILED: %s", curName.c_str(), err.c_str());
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] Save failed: %s", err.c_str());
            }
            return false;
        }

        hasUnsavedRecording_.store(false, std::memory_order_release);
        hasUnsavedEdits_.store(false, std::memory_order_release);
        splicedRecording_ = false;
        shmDirty_.store(true, std::memory_order_release);
        // Only overwrite `.fp.bin` when recorded fingerprints cover the full tape (never truncate on partial RerunTo!)
        if (!recFingerprints_.empty() && recFingerprints_.size() == frames_.size()) {
            std::string fpErr;
            (void)SaveFingerprintsBin(fpPath.c_str(), recFingerprints_.data(), recFingerprints_.size(), &fpErr);
            refFingerprints_ = recFingerprints_;
            refFpCount_.store(static_cast<std::uint32_t>(refFingerprints_.size()), std::memory_order_release);
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                firstDivergence_ = TasFingerprintDiff{};
                hasFirstDivergence_.store(false, std::memory_order_release);
            }
        }
        if (!recSnaps_.empty() && recSnaps_.size() == frames_.size()) {
            refSnaps_ = recSnaps_;
        }

        const TasInputCoverageStats cov = ComputeInputCoverageStats(frames_);
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Saved '%s' -> %s (%uF | pad=%u cmd=%u kbm=%u hotbar=%u mouse=%u cam=%u, fps=%zu)",
                       curName.c_str(), mtasPath.c_str(),
                       cov.totalFrames, cov.padFrames, cov.cmdFrames, cov.kbmFullFrames,
                       cov.hotbarFrames, cov.mouseFrames, cov.camFrames, recFingerprints_.size());
        }
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync("[tas] Saved tape: %s (%uF, fps=%zu)",
                                   mtasPath.c_str(), cov.totalFrames, recFingerprints_.size());
        }
        return true;
    } catch (...) {
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Save failed: out of memory");
        }
        if (host_ && host_->ChatPrintAsync) {
            host_->ChatPrintAsync("[tas] Save failed: out of memory.");
        }
        return false;
    }
}

bool TasEngine::RebaselineFpOnMainThread(std::string* outMsg, std::string* outErr) noexcept {
    if (outMsg) outMsg->clear();
    if (outErr) outErr->clear();
    try {
        if (frames_.empty()) {
            if (outErr) *outErr = "No frames loaded in memory.";
            return false;
        }
        const std::vector<TasDesyncFingerprint>* srcFps = nullptr;
        const std::vector<TasTelemetrySnapshot>* srcSnaps = nullptr;
        const char* srcTag = "replay";
        if (!recFingerprints_.empty() && recFingerprints_.size() == frames_.size()) {
            srcFps = &recFingerprints_;
            if (recSnaps_.size() == frames_.size()) srcSnaps = &recSnaps_;
        } else if (!verify10RefStream_.empty() &&
                   verify10RefStream_.size() == frames_.size() &&
                   verify10TotalTrials_.load(std::memory_order_acquire) > 0U &&
                   verify10Passed_.load(std::memory_order_acquire) >=
                       verify10TotalTrials_.load(std::memory_order_acquire)) {
            srcFps = &verify10RefStream_;
            if (verify10RefSnaps_.size() == frames_.size()) srcSnaps = &verify10RefSnaps_;
            srcTag = "verify";
        }
        if (!srcFps) {
            char errBuf[160]{};
            std::snprintf(errBuf, sizeof(errBuf),
                          "Need a full replay first (captured %zu/%uF; run Play -r or FF -r to end)",
                          recFingerprints_.size(), frames_.size());
            if (outErr) *outErr = errBuf;
            return false;
        }

        std::string curName;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            curName = tapeName_.empty() ? std::string("default") : tapeName_;
        }
        EnsureTapeParentDirA(tasDir_, curName);
        std::string bkStem;
        (void)BackupExistingTapeFilesA(tasDir_, curName, /*backupMtas=*/false, /*backupFp=*/true, &bkStem);

        const std::string fpPath = BuildTapeBasePathFromClean(tasDir_, curName) + ".fp.bin";
        std::string fpErr;
        if (!SaveFingerprintsBin(fpPath.c_str(), srcFps->data(), srcFps->size(), &fpErr)) {
            if (outErr) *outErr = fpErr.empty() ? "Failed to write .fp.bin" : fpErr;
            return false;
        }

        refFingerprints_ = *srcFps;
        refFpCount_.store(static_cast<std::uint32_t>(refFingerprints_.size()), std::memory_order_release);
        if (srcSnaps) {
            refSnaps_ = *srcSnaps;
        }
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            firstDivergence_ = TasFingerprintDiff{};
            hasFirstDivergence_.store(false, std::memory_order_release);
        }
        shmDirty_.store(true, std::memory_order_release);

        char okBuf[192]{};
        std::snprintf(okBuf, sizeof(okBuf),
                      "Updated baseline '%s.fp.bin' (%zuF from %s; desync cleared)",
                      curName.c_str(), refFingerprints_.size(), srcTag);
        if (outMsg) *outMsg = okBuf;
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] %s%s%s", okBuf,
                       bkStem.empty() ? "" : " | prev backed up -> backups\\",
                       bkStem.empty() ? "" : (bkStem + ".fp.bin").c_str());
        }
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync("[tas] %s", okBuf);
        }
        return true;
    } catch (...) {
        if (outErr) *outErr = "Out of memory during re-baseline";
        return false;
    }
}

bool TasEngine::LoadTapeOnMainThread(const std::string& cleanName, std::string* outErr) noexcept {
    try {
        const std::string basePath = BuildTapeBasePathFromClean(tasDir_, cleanName);
        const std::string mtasPath = basePath + ".mtas";
        const std::string fpPath   = basePath + ".fp.bin";

        TasTapeMeta meta{};
        std::vector<TasTapeMarker> markers;
        if (!LoadTapeMtas(mtasPath.c_str(), frames_, meta, markers, outErr)) {
            return false;
        }

        frameCount_.store(frames_.size(), std::memory_order_release);
        const float loadedFps = SanitizeTargetFps(meta.fps);
        meta.fps = loadedFps;
        targetFps_.store(loadedFps, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            tapeName_        = cleanName;
            tapeMeta_        = meta;
            tapeMarkers_     = markers;
            firstDivergence_ = TasFingerprintDiff{};
            hasFirstDivergence_.store(false, std::memory_order_release);
        }

        hasUnsavedRecording_.store(false, std::memory_order_release);
        hasUnsavedEdits_.store(false, std::memory_order_release);
        splicedRecording_ = false;
        rngProfileCapturedAtF0_ = true; // Preserve loaded tape's [rng] metadata across re-saves
        refFingerprints_.clear();
        refSnaps_.clear();
        hasPrevPlaySnap_ = false;
        std::string fpErr;
        (void)LoadFingerprintsBin(fpPath.c_str(), refFingerprints_, &fpErr);
        refFpCount_.store(static_cast<std::uint32_t>(refFingerprints_.size()), std::memory_order_release);

        curFrame_.store(0U, std::memory_order_release);
        tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
        shmDirty_.store(true, std::memory_order_release);
        return true;
    } catch (...) {
        if (outErr) {
            try { *outErr = "Out of memory while loading tape"; } catch (...) {}
        }
        return false;
    }
}


void TasEngine::WriteVerify10ReportFile(bool announceToChat, const char* statusLabel) noexcept {
    try {
        MakeDirectoryRecursiveA(tasDir_);
        const std::string reportPath = tasDir_ + "\\verify10_report.txt";

        std::string curName;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            curName = tapeName_;
        }
        const std::uint32_t curTrial    = verify10Trial_.load(std::memory_order_acquire);
        const std::uint32_t totalTrials = verify10TotalTrials_.load(std::memory_order_acquire);
        const std::uint32_t passedCnt   = verify10Passed_.load(std::memory_order_acquire);
        const TasInputCoverageStats cov = ComputeInputCoverageStats(frames_);
        const std::uint64_t seed = (host_ && host_->GetMasterSeed) ? host_->GetMasterSeed() : 0ULL;
        const char* rngStr = HostSupportsEngineMode(host_) ? RngModeName(host_->GetEngineMode()) : "N/A";
        const char* statusStr = statusLabel
            ? statusLabel
            : ((curTrial >= totalTrials) ? "COMPLETE" : "IN_PROGRESS");

        std::string out;
        out.reserve(4096U + verify10ReportLines_.size() * 384U);
        char lineBuf[2048]{};

        const char* refFpStatStr = RefFpStatusName(verify10RefFpStatus_);
        const char* refFpDetStr  = verify10RefFpDetail_.empty() ? "not_loaded" : verify10RefFpDetail_.c_str();

        const FfMtStatusSnapshot ffMtSnap = ffMtCtrl_.Snapshot();

        std::snprintf(lineBuf, sizeof(lineBuf),
                      "# MHW:I 15.23 rng_tas verify Determinism Report\n"
                      "status = %s\n"
                      "tape = %s\n"
                      "quest_id = %u\n"
                      "target_fps = %.2f\n"
                      "target_frames = %u\n"
                      "ff_mode = %s\n"
                      "turbo_ff_mode = %s\n"
                      "turbo_preview_ms = %u\n"
                      "ff_mt_mode = %s\n"
                      "ff_mt_threads = %u\n"
                      "ff_mt_vfx_lines = %d\n"
                      "ff_mt_live_workers = %u\n"
                      "ff_mt_max_eff_threads = %u\n"
                      "ff_mt_gate_blocked = %s(turbo=%s)\n"
                      "ff_mt_patch_p1 = %s\n"
                      "ff_mt_tripwire = %s(rva=+0x%08X,hits=%llu,snowExempt=%llu,vfxExempt=%llu)\n"
                      "ff_mt_scopes = Render:%llu UmbraSh:%llu UmbraCam:%llu Scene:%llu SpeedTree:%llu UnitV50:%llu InstV50:%llu MoveL15:%llu MoveL10:%llu MoveL19:%llu MoveL34:%llu\n"
                      "ff_mt_l15_split = mt:%llu ser:%llu\n"
                      "ff_mt_l10_split = mt:%llu ser:%llu\n"
                      "ff_mt_l19_split = mt:%llu ser:%llu\n"
                      "ff_mt_l34_split = mt:%llu ser:%llu\n"
                      "ff_skip_hits = shadowCull:%llu drawModel:%llu netMove:%llu\n"
                      "trials_completed = %u / %u\n"
                      "trials_passed = %u / %u\n"
                      "ref_fp_status = %s\n"
                      "ref_fp_matched = %u/%u\n"
                      "require_ref_fp = %d\n"
                      "rng_mode = %s\n"
                      "master_seed = 0x%016llX\n"
                      "input_coverage = total:%u pad:%u cmd:%u kbm:%u hotbar:%u mouse:%u cam:%u\n",
                      statusStr, curName.c_str(), restartQuestId_,
                      static_cast<double>(GetTargetFps()), verify10TargetFrames_,
                      VerifyFfModeName(verify10FfMode_),
                      FfModeName(GetFfMode()),
                      static_cast<unsigned>(GetFfPreviewMs()),
                      FfMtModeName(ffMtSnap.configMode),
                      static_cast<unsigned>(ffMtSnap.requestedThreads),
                      ffMtSnap.vfxLinesEnabled ? 1 : 0,
                      static_cast<unsigned>(ffMtSnap.liveWorkers),
                      static_cast<unsigned>(ffMtSnap.maxEffThreads),
                      FfMtBlockReasonName(ffMtSnap.gateBlockedReason),
                      FfMtBlockReasonName(ffMtSnap.turboBlockedReason),
                      IsPatchP1Active() ? "OK" : "OFF",
                      ffMtSnap.tripwireTripped ? "TRIPPED" : "ARMED",
                      ffMtSnap.tripwireRva,
                      static_cast<unsigned long long>(ffMtSnap.tripwireHits),
                      static_cast<unsigned long long>(ffMtSnap.exemptSnowHits),
                      static_cast<unsigned long long>(ffMtSnap.exemptVfxHits),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeRenderMove]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeUmbraShadow]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeUmbraCamera]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeSceneMove]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeSpeedTree]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeUnitMoveAfter]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeInstancingV50]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeMoveLine15]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeMoveLine10]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeMoveLine19]),
                      static_cast<unsigned long long>(ffMtSnap.scopeEntries[kFfMtScopeMoveLine34]),
                      static_cast<unsigned long long>(ffMtSnap.l15MtUnits),
                      static_cast<unsigned long long>(ffMtSnap.l15SerialUnits),
                      static_cast<unsigned long long>(ffMtSnap.l10MtUnits),
                      static_cast<unsigned long long>(ffMtSnap.l10SerialUnits),
                      static_cast<unsigned long long>(ffMtSnap.l19MtUnits),
                      static_cast<unsigned long long>(ffMtSnap.l19SerialUnits),
                      static_cast<unsigned long long>(ffMtSnap.l34MtUnits),
                      static_cast<unsigned long long>(ffMtSnap.l34SerialUnits),
                      static_cast<unsigned long long>(renderSkipCtrl_.ShadowCullSkippedCount()),
                      static_cast<unsigned long long>(renderSkipCtrl_.DrawModelSkippedCount()),
                      static_cast<unsigned long long>(renderSkipCtrl_.NetworkMoveSkippedCount()),
                      curTrial, totalTrials, passedCnt, curTrial,
                      refFpStatStr, verify10RefFpMatchedFrames_, verify10RefFpTotalFrames_,
                      verify10RequireRefFp_ ? 1 : 0,
                      rngStr, static_cast<unsigned long long>(seed),
                      cov.totalFrames, cov.padFrames, cov.cmdFrames, cov.kbmFullFrames,
                      cov.hotbarFrames, cov.mouseFrames, cov.camFrames);
        out += lineBuf;
        if (ffMtSnap.tripDiag.valid) {
            out += "ff_mt_trip_diag = ";
            out += FormatFfMtTripDiag(ffMtSnap.tripDiag, /*resolveNonExeModules=*/true);
            out += "\n";
        }
        out += "ref_fp_detail = ";
        out += refFpDetStr;
        out += "\n\n";

        if (verify10HasRef_) {
            char snapBuf[512]{};
            FormatSnapshotSummaryLine(verify10RefAnchorASnap_, snapBuf, sizeof(snapBuf));
            std::snprintf(lineBuf, sizeof(lineBuf), "[baseline_anchor_a] hash=0x%08X %s\n",
                          verify10RefAnchorA_.stateHash32, snapBuf);
            out += lineBuf;
            if (verify10HasRefArena_) {
                FormatSnapshotSummaryLine(verify10RefArenaSnap_, snapBuf, sizeof(snapBuf));
                std::snprintf(lineBuf, sizeof(lineBuf), "[baseline_arena] frame=%u hash=0x%08X %s\n\n",
                              verify10RefArenaFrame_, verify10RefArena_.stateHash32, snapBuf);
                out += lineBuf;
            } else {
                out += "[baseline_arena] N/A\n\n";
            }
        }

        for (const std::string& entry : verify10ReportLines_) {
            out += entry;
            out.push_back('\n');
        }

        if (!WriteTextFileAtomic(reportPath, out)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Failed to flush verify report: %s", reportPath.c_str());
            }
            return;
        }

        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] verify report flushed (%s, %u/%u) -> %s",
                       statusStr, curTrial, totalTrials, reportPath.c_str());
        }
        if (announceToChat && host_ && host_->ChatPrintfAsync &&
            !shuttingDown_.load(std::memory_order_acquire)) {
            host_->ChatPrintfAsync("[tas] verify report saved -> %s", reportPath.c_str());
        }
    } catch (...) {
    }
}

void TasEngine::WriteDesyncLastFile(std::uint32_t frame,
                                    const TasFingerprintDiff& diff,
                                    const TasDesyncFingerprint& curFp,
                                    const TasTelemetrySnapshot& curSnap) noexcept {
    try {
        MakeDirectoryRecursiveA(tasDir_);
        const std::string path = tasDir_ + "\\desync_last.txt";

        std::string curName;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            curName = tapeName_;
        }
        const std::uint64_t seed = (host_ && host_->GetMasterSeed) ? host_->GetMasterSeed() : 0ULL;
        const char* rngStr = HostSupportsEngineMode(host_) ? RngModeName(host_->GetEngineMode()) : "N/A";
        const bool hasRefSnapF = (frame < refSnaps_.size());
        const bool hasRefSnapPrev = (frame > 0U && (frame - 1U) < refSnaps_.size());

        std::string out;
        out.reserve(4096U);
        char lineBuf[1024]{};

        std::snprintf(lineBuf, sizeof(lineBuf),
                      "# MHW:I 15.23 rng_tas Playback Desync Report\n"
                      "tape = %s\n"
                      "quest_id = %u\n"
                      "frame = %u\n"
                      "cause = %s\n"
                      "message = %s\n"
                      "rng_mode = %s\n"
                      "master_seed = 0x%016llX\n"
                      "ref_snaps_available = %s\n",
                      curName.c_str(), restartQuestId_, frame,
                      DesyncCauseName(diff.cause), diff.message,
                      rngStr, static_cast<unsigned long long>(seed),
                      hasRefSnapF ? "YES" : "NO");
        out += lineBuf;

        if (hasRefSnapF) {
            char fieldBuf[768]{};
            (void)FormatSnapshotFieldDiff(refSnaps_[frame], curSnap, fieldBuf, sizeof(fieldBuf));
            out += "fields = ";
            out += (fieldBuf[0] != '\0') ? fieldBuf : "<none>";
            out.push_back('\n');
        }
        out.push_back('\n');

        char snapBuf[768]{};
        if (frame > 0U) {
            if (hasRefSnapPrev) {
                FormatSnapshotSummaryLine(refSnaps_[frame - 1U], snapBuf, sizeof(snapBuf));
                out += "ref[F-1]: ";
                out += snapBuf;
                out.push_back('\n');
            }
            if ((frame - 1U) < refFingerprints_.size()) {
                FormatFingerprintSummaryLine(refFingerprints_[frame - 1U], snapBuf, sizeof(snapBuf));
                out += "ref_fp[F-1]: ";
                out += snapBuf;
                out.push_back('\n');
            }
            if (hasPrevPlaySnap_) {
                FormatSnapshotSummaryLine(prevPlaySnap_, snapBuf, sizeof(snapBuf));
                out += "cur[F-1]: ";
                out += snapBuf;
                out.push_back('\n');
                FormatFingerprintSummaryLine(prevPlayFp_, snapBuf, sizeof(snapBuf));
                out += "cur_fp[F-1]: ";
                out += snapBuf;
                out.push_back('\n');
            }
            out.push_back('\n');
        }

        if (hasRefSnapF) {
            FormatSnapshotSummaryLine(refSnaps_[frame], snapBuf, sizeof(snapBuf));
            out += "ref[F  ]: ";
            out += snapBuf;
            out.push_back('\n');
        }
        if (frame < refFingerprints_.size()) {
            FormatFingerprintSummaryLine(refFingerprints_[frame], snapBuf, sizeof(snapBuf));
            out += "ref_fp[F  ]: ";
            out += snapBuf;
            out.push_back('\n');
        }
        FormatSnapshotSummaryLine(curSnap, snapBuf, sizeof(snapBuf));
        out += "cur[F  ]: ";
        out += snapBuf;
        out.push_back('\n');
        FormatFingerprintSummaryLine(curFp, snapBuf, sizeof(snapBuf));
        out += "cur_fp[F  ]: ";
        out += snapBuf;
        out.push_back('\n');

        // 1-shot read-only Emote / Turn / Camera IIR / Shoulder / DtRing / Clock hex diagnostics (#213/#215)
        {
            char dLine[2048]{};
            if (frame > 0U && hasPrevPlaySnap_) {
                if (hasRefSnapPrev) {
                    (void)FormatEmoteCamDiagDiff(refSnaps_[frame - 1U].diag, prevPlaySnap_.diag, dLine, sizeof(dLine));
                    out += "diag[F-1]: ";
                } else {
                    (void)FormatEmoteCamDiagDiff(prevPlaySnap_.diag, prevPlaySnap_.diag, dLine, sizeof(dLine));
                    out += "cur_diag[F-1]: ";
                }
                out += dLine;
                out.push_back('\n');
            }
            if (hasRefSnapF) {
                (void)FormatEmoteCamDiagDiff(refSnaps_[frame].diag, curSnap.diag, dLine, sizeof(dLine));
                out += "diag[F  ]: ";
            } else {
                (void)FormatEmoteCamDiagDiff(curSnap.diag, curSnap.diag, dLine, sizeof(dLine));
                out += "cur_diag[F  ]: ";
            }
            out += dLine;
            out.push_back('\n');

            auto fbits = [](float v) noexcept -> std::uint32_t {
                std::uint32_t u = 0U;
                std::memcpy(&u, &v, sizeof(u));
                return u;
            };
            char qHex[256]{};
            if (hasRefSnapF) {
                const auto& rq = refSnaps_[frame].plQuat;
                const auto& cq = curSnap.plQuat;
                std::snprintf(qHex, sizeof(qHex),
                              "plQuat_hex[F]: ref=(%08X,%08X,%08X,%08X) cur=(%08X,%08X,%08X,%08X)\n",
                              fbits(rq[0]), fbits(rq[1]), fbits(rq[2]), fbits(rq[3]),
                              fbits(cq[0]), fbits(cq[1]), fbits(cq[2]), fbits(cq[3]));
            } else {
                const auto& cq = curSnap.plQuat;
                std::snprintf(qHex, sizeof(qHex),
                              "plQuat_hex[F]: cur=(%08X,%08X,%08X,%08X)\n",
                              fbits(cq[0]), fbits(cq[1]), fbits(cq[2]), fbits(cq[3]));
            }
            out += qHex;

            // Read-only Animation / SyncBlend Layer-0 diagnostics (F0_pre, F-1, F)
            char aLine[3072]{};
            if (hasF0PreAnimDiag_) {
                (void)FormatAnimDiagDiff(f0PreAnimDiag_, f0PreAnimDiag_, aLine, sizeof(aLine));
                out += "anim[F0_pre]: ";
                out += aLine;
                out.push_back('\n');
            }
            if (frame > 0U && hasPrevPlayAnimDiag_) {
                (void)FormatAnimDiagDiff(prevPlayAnimDiag_, prevPlayAnimDiag_, aLine, sizeof(aLine));
                out += "anim[F-1]: ";
                out += aLine;
                out.push_back('\n');
            }
            if (hasCurPlayAnimDiag_) {
                (void)FormatAnimDiagDiff(curPlayAnimDiag_, curPlayAnimDiag_, aLine, sizeof(aLine));
                out += "anim[F  ]: ";
                out += aLine;
                out.push_back('\n');
            }
        }

        if (frame > 0U && (frame - 1U) < frames_.size()) {
            FormatInputSummaryLine(frames_[frame - 1U], snapBuf, sizeof(snapBuf));
            out += "\ninput[F-1]: ";
            out += snapBuf;
            out.push_back('\n');
        }
        if (frame < frames_.size()) {
            FormatInputSummaryLine(frames_[frame], snapBuf, sizeof(snapBuf));
            out += "input[F  ]: ";
            out += snapBuf;
            out.push_back('\n');
        }

        if (WriteTextFileAtomic(path, out)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Desync report flushed -> %s (F%u)", path.c_str(), frame);
            }
        } else if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Failed to flush desync report: %s", path.c_str());
        }
    } catch (...) {
    }
}

void TasEngine::ResetInputPlaybackTrackers() noexcept {
    std::memset(padHoldSec_, 0, sizeof(padHoldSec_));
    std::memset(kbmHoldSec_, 0, sizeof(kbmHoldSec_));
    latchPrevPadOn_    = 0U;
    latchPrevHotbarOn_ = 0U;
    latchReleasePending_.store(false, std::memory_order_release);
}

void TasEngine::BuildLatchFrame(TasFrame& outFrame) noexcept {
    TasLatchState l{};
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        l = latch_;
    }

    outFrame = TasFrame{};
    std::uint32_t padOn = (l.holdPadButtons | l.pulsePadButtons) & 0xFFFFU;
    float lx = l.hasStick ? ClampUnit(l.lx) : 0.0f;
    float ly = l.hasStick ? ClampUnit(l.ly) : 0.0f;
    float rx = l.hasStick ? ClampUnit(l.rx) : 0.0f;
    float ry = l.hasStick ? ClampUnit(l.ry) : 0.0f;
    float lt = l.hasStick ? Clamp01(l.lt) : 0.0f;
    float rt = l.hasStick ? Clamp01(l.rt) : 0.0f;

    if ((padOn & kPadBitLT) != 0U && lt < 0.5f) lt = 1.0f;
    if ((padOn & kPadBitRT) != 0U && rt < 0.5f) rt = 1.0f;
    if (lt > 0.25f) padOn |= kPadBitLT;
    if (rt > 0.25f) padOn |= kPadBitRT;

    constexpr float kDirThresh = 0.35f;
    if (ly >  kDirThresh) padOn |= 0x00010000U;
    if (lx >  kDirThresh) padOn |= 0x00020000U;
    if (ly < -kDirThresh) padOn |= 0x00040000U;
    if (lx < -kDirThresh) padOn |= 0x00080000U;
    if (ry >  kDirThresh) padOn |= 0x00100000U;
    if (rx >  kDirThresh) padOn |= 0x00200000U;
    if (ry < -kDirThresh) padOn |= 0x00400000U;
    if (rx < -kDirThresh) padOn |= 0x00800000U;

    const std::uint32_t padTrg = padOn & ~latchPrevPadOn_;
    const std::uint32_t padRel = (~padOn) & latchPrevPadOn_;
    latchPrevPadOn_ = padOn;

    const float lMag = StickMag(lx, ly);
    const float rMag = StickMag(rx, ry);
    for (int ch = 0; ch < 2; ++ch) {
        outFrame.pad[ch].on   = padOn;
        outFrame.pad[ch].trg  = padTrg;
        outFrame.pad[ch].rel  = padRel;
        outFrame.pad[ch].rep  = padTrg;
        outFrame.pad[ch].lx   = lx;
        outFrame.pad[ch].ly   = ly;
        outFrame.pad[ch].rx   = rx;
        outFrame.pad[ch].ry   = ry;
        outFrame.pad[ch].lMag = lMag;
        outFrame.pad[ch].rMag = rMag;
        outFrame.pad[ch].lt   = lt;
        outFrame.pad[ch].rt   = rt;
    }
    outFrame.flags = static_cast<std::uint8_t>(kTasFrameFlagHasPad0 | kTasFrameFlagHasPad1);

    if (l.hasCmdOverride) {
        outFrame.cmdButtons = l.cmdButtons & addr::kCmdCtrlButtonsMask;
        outFrame.cmdLx      = lx;
        outFrame.cmdLy      = ly;
        outFrame.cmdRx      = rx;
        outFrame.cmdRy      = ry;
        outFrame.flags     |= kTasFrameFlagHasCmdCtrl;
    }

    const std::uint16_t kbOn  = static_cast<std::uint16_t>((l.holdHotbar | l.pulseHotbar) & kHotbarAllMask);
    const std::uint16_t kbTrg = static_cast<std::uint16_t>(kbOn & ~latchPrevHotbarOn_);
    const std::uint16_t kbRel = static_cast<std::uint16_t>((~kbOn) & latchPrevHotbarOn_);
    latchPrevHotbarOn_ = kbOn;

    outFrame.kbmHotbarOn   = kbOn;
    outFrame.kbmHotbarTrig = kbTrg;
    outFrame.kbmHotbarRel  = kbRel;
    outFrame.kbmHotbarRep  = kbTrg;
    if ((kbOn | kbTrg | kbRel) != 0U) {
        outFrame.flags |= kTasFrameFlagHasKbm;
    }

    if (l.hasCam && std::isfinite(l.camPitch) && std::isfinite(l.camYaw)) {
        outFrame.camPitch       = l.camPitch;
        outFrame.camYaw         = l.camYaw;
        outFrame.hasCamOverride = 1U;
        outFrame.flags         |= kTasFrameFlagHasCam;
    }
}

void TasEngine::DisarmLatchPulsesAfterTick() noexcept {
    bool stillArmed = false;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        latch_.pulsePadButtons = 0U;
        latch_.pulseHotbar     = 0U;
        if (latch_.holdPadButtons == 0U && latch_.holdHotbar == 0U &&
            !latch_.hasStick && !latch_.hasCam && !latch_.hasCmdOverride) {
            latch_.armed = false;
        }
        stillArmed = latch_.armed;
    }
    // If a sole 1F pulse just fired and disarmed the latch, queue 1 trailing neutral release
    // tick so the next stepped frame injects exact falling edges (`mRel`/`kbmHotbarRel`) and
    // keeps unfocused `+0xE58/+0xE68` neutralized (#22 #3).
    if (!stillArmed && (latchPrevPadOn_ != 0U || latchPrevHotbarOn_ != 0U)) {
        latchReleasePending_.store(true, std::memory_order_release);
    }
}

// ============================================================================
//  Hook 0: `sMain::updateTiming` (`0x225F9F0`) — Master Simulation Heartbeat
// ============================================================================

void TasEngine::FinalizePreviousActiveSimTick() noexcept {
    if (!lastTickWasActiveSim_) return;
    lastTickWasActiveSim_ = false;

    if (lastTickWasLatchStep_) {
        DisarmLatchPulsesAfterTick();
        lastTickWasLatchStep_ = false;
    }

    const EngineMode curMode = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));

    if (lastTickWasRecording_) {
        lastTickWasRecording_ = false;
        (void)frames_.pushBack(recTickFrame_);
        const std::uint32_t newSz = frames_.size();
        frameCount_.store(newSz, std::memory_order_release);
        curFrame_.store(newSz, std::memory_order_release);
        tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
        if (splicedRecording_) {
            hasUnsavedEdits_.store(true, std::memory_order_release);
        } else {
            hasUnsavedRecording_.store(true, std::memory_order_release);
        }

        TasDesyncFingerprint fp{};
        TasTelemetrySnapshot snap{};
        std::uint16_t liveThkSeq  = 0U;
        std::uint16_t liveCritSeq = 0U;
        QueryLiveThkCritSeq(liveThkSeq, liveCritSeq);
        const bool gotSnap = CaptureFingerprintSEH(exeBase_, exeEnd_, lastActiveFrame_, liveThkSeq, liveCritSeq, fp, &snap, GetTargetFps());
        if (gotSnap) {
            try {
                recFingerprints_.push_back(fp);
                recFpCount_.store(static_cast<std::uint32_t>(recFingerprints_.size()), std::memory_order_release);
                if (recSnaps_.size() < 108000U) {
                    recSnaps_.push_back(snap);
                }
            } catch (...) {
            }
            if (condStepActive_.load(std::memory_order_acquire)) {
                EvaluateCondStepAfterTick(snap, curMode);
            }
            PublishShmOnMainThread(&snap, &fp, /*forcePublish=*/true);
        }
        return;
    }

    if (lastTickWasPlaying_) {
        lastTickWasPlaying_ = false;
        TasDesyncFingerprint fp{};
        TasTelemetrySnapshot snap{};
        std::uint16_t liveThkSeq  = 0U;
        std::uint16_t liveCritSeq = 0U;
        QueryLiveThkCritSeq(liveThkSeq, liveCritSeq);
        const bool gotFp = CaptureFingerprintSEH(exeBase_, exeEnd_, lastActiveFrame_, liveThkSeq, liveCritSeq, fp, &snap, GetTargetFps());
        TasAnimDiag curAnim{};
        const bool gotAnim = gotFp && ReadPlayerAnimDiagSEH(
            exeBase_, exeEnd_, curAnim,
            turboActive_.load(std::memory_order_acquire),
            static_cast<std::uint8_t>(ffMtCtrl_.Snapshot().maxEffThreads),
            f0DispState_, f0QuestTicks_, f0WaitTicks_);
        if (gotAnim) {
            curPlayAnimDiag_    = curAnim;
            hasCurPlayAnimDiag_ = true;
        }

        if (curMode == EngineMode::Verify10 &&
            verify10Active_.load(std::memory_order_acquire) &&
            GetRestartStage() == RestartStage::None && gotFp) {
            if (lastActiveFrame_ == 0U) {
                verify10CurAnchorA_     = fp;
                verify10CurAnchorASnap_ = snap;
                verify10CurHasAnchorA_  = true;
            }
            // Anchor B (Arena entry, #60 §3): Castle Schrade Camp Y~4537; dropping >4m in Y is
            // unambiguous arena landing (no <6000cm head-distance gate since arena spans 80-100m).
            if ((verify10ArenaFrame_ != 0xFFFFFFFFU && lastActiveFrame_ == verify10ArenaFrame_) ||
                (!verify10CurHasArena_ && verify10CurHasAnchorA_ &&
                 snap.hasFatalis && snap.hasPlayer &&
                 snap.plPos[1] < (verify10CurAnchorA_.plPos[1] - 400.0f))) {
                verify10CurArena_      = fp;
                verify10CurArenaSnap_  = snap;
                verify10CurHasArena_   = true;
                verify10CurArenaFrame_ = lastActiveFrame_;
            }
            try {
                verify10CurStream_.push_back(fp);
                if (verify10CurSnaps_.size() < 108000U) {
                    verify10CurSnaps_.push_back(snap);
                }
                if (verify10CurAnimDiags_.size() < 108000U) {
                    verify10CurAnimDiags_.push_back(curAnim);
                }
            } catch (...) {
            }

            // Step 1 (#219): During Trial 1 (trialIdx == 0), compare EVERY frame against loaded `<tape>.fp.bin`!
            if (verify10Trial_.load(std::memory_order_acquire) == 0U &&
                verify10RefFpCheckActive_ &&
                lastActiveFrame_ < refFingerprints_.size()) {
                TasFingerprintDiff refDiff{};
                if (CompareFingerprints(refFingerprints_[lastActiveFrame_], fp, refDiff)) {
                    ++verify10RefFpMatchedFrames_;
                } else if (!verify10RefFpDiffFound_) {
                    verify10RefFpDiffFound_      = true;
                    verify10RefFpFirstDiffFrame_ = lastActiveFrame_;
                    verify10RefFpStatus_         = RefFpStatus::Diff;
                    {
                        std::lock_guard<std::mutex> lk(stateMx_);
                        firstDivergence_ = refDiff;
                        hasFirstDivergence_.store(true, std::memory_order_release);
                    }
                    try {
                        char detBuf[512]{};
                        if (lastActiveFrame_ < refSnaps_.size()) {
                            char fBuf[256]{};
                            (void)FormatSnapshotFieldDiff(refSnaps_[lastActiveFrame_], snap, fBuf, sizeof(fBuf));
                            std::snprintf(detBuf, sizeof(detBuf), "F%u [%s] %s | fields: %s",
                                          lastActiveFrame_, DesyncCauseName(refDiff.cause),
                                          refDiff.message, fBuf);
                        } else {
                            std::snprintf(detBuf, sizeof(detBuf), "F%u [%s] %s",
                                          lastActiveFrame_, DesyncCauseName(refDiff.cause),
                                          refDiff.message);
                        }
                        verify10RefFpDetail_ = detBuf;
                    } catch (...) {
                    }
                    WriteDesyncLastFile(lastActiveFrame_, refDiff, fp, snap);
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] verify Trial 1 RefFp DIFF @ F%u (%s): %s (saved desync_last.txt; continuing verify)",
                                   lastActiveFrame_, DesyncCauseName(refDiff.cause), refDiff.message);
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync(
                            "[tas] verify Trial 1 RefFp DIFF @ F%u (%s): %s (saved desync_last.txt; continuing)",
                            lastActiveFrame_, DesyncCauseName(refDiff.cause), refDiff.message);
                    }
                }
            }
            prevPlayFp_          = fp;
            prevPlaySnap_        = snap;
            hasPrevPlaySnap_     = true;
            prevPlayAnimDiag_    = curAnim;
            hasPrevPlayAnimDiag_ = gotAnim;
            PublishShmOnMainThread(&snap, &fp, /*forcePublish=*/false);
        } else if (gotFp) {
            try {
                recFingerprints_.push_back(fp);
                recFpCount_.store(static_cast<std::uint32_t>(recFingerprints_.size()), std::memory_order_release);
            } catch (...) {
            }
            if (!hasFirstDivergence_.load(std::memory_order_acquire) && lastActiveFrame_ < refFingerprints_.size()) {
                TasFingerprintDiff diff{};
                if (!CompareFingerprints(refFingerprints_[lastActiveFrame_], fp, diff)) {
                    {
                        std::lock_guard<std::mutex> lk(stateMx_);
                        firstDivergence_ = diff;
                        hasFirstDivergence_.store(true, std::memory_order_release);
                    }
                    WriteDesyncLastFile(lastActiveFrame_, diff, fp, snap);
                    if (host_ && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync("[tas] DESYNC @ F%u (%s): %s (saved desync_last.txt)",
                                               diff.frame, DesyncCauseName(diff.cause), diff.message);
                    }
                    if (host_ && host_->Log) {
                        char snapLine[512]{};
                        FormatSnapshotSummaryLine(snap, snapLine, sizeof(snapLine));
                        host_->Log(selfId_, "[tas] DESYNC @ F%u (%s): %s | %s",
                                   diff.frame, DesyncCauseName(diff.cause), diff.message, snapLine);
                    }
                }
            }
            prevPlayFp_          = fp;
            prevPlaySnap_        = snap;
            hasPrevPlaySnap_     = true;
            prevPlayAnimDiag_    = curAnim;
            hasPrevPlayAnimDiag_ = gotAnim;
            if (condStepActive_.load(std::memory_order_acquire)) {
                EvaluateCondStepAfterTick(snap, curMode);
            }
            PublishShmOnMainThread(&snap, &fp, /*forcePublish=*/!turboActive_.load(std::memory_order_acquire));
        }
        return;
    }

    // Standalone Paused/Latch stepping (neither Recording nor Playing): still evaluate CondStep & publish SHM!
    if (condStepActive_.load(std::memory_order_acquire) || curMode == EngineMode::Paused) {
        TasTelemetrySnapshot snap{};
        std::uint16_t liveThkSeq  = 0U;
        std::uint16_t liveCritSeq = 0U;
        QueryLiveThkCritSeq(liveThkSeq, liveCritSeq);
        const std::uint32_t fNow = curFrame_.load(std::memory_order_acquire);
        const bool gotSnap = CollectTelemetrySEH(exeBase_, exeEnd_, fNow, liveThkSeq, liveCritSeq, snap, GetTargetFps());
        if (condStepActive_.load(std::memory_order_acquire)) {
            EvaluateCondStepAfterTick(snap, curMode);
        }
        if (gotSnap) {
            PublishShmOnMainThread(&snap, nullptr, /*forcePublish=*/true);
        } else {
            PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
        }
    }
}

void TasEngine::EnqueuePendingCmd(const PendingCmd& cmd) {
    std::lock_guard<std::mutex> lk(stateMx_);
    pendingCmds_.push_back(cmd);
}

void TasEngine::ProcessPendingActionOnMainThread(std::uintptr_t mhMain) noexcept {
    std::vector<PendingCmd> batch;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        if (pendingCmds_.empty()) return;
        batch.swap(pendingCmds_);
    }

    auto clearManualAutoVerify = [&]() noexcept {
        autoVerifyArmed_.store(false, std::memory_order_release);
        autoVerifyExitOnComplete_     = false;
        autoVerifyAutoSkipCgOverride_ = false;
        verify10RequireRefFp_         = false;
        autoVerifyReadySinceMs_       = 0ULL;
    };

    auto copyTapeNameLocked = [&]() -> std::string {
        std::lock_guard<std::mutex> lk(stateMx_);
        return tapeName_;
    };

    for (const PendingCmd& cmd : batch) {
    switch (cmd.kind) {
        case PendingCmdKind::Stop: {
            CancelCondStepInternal();
            FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/true);
            AutoSaveRecordedTapeOnMainThread("stop");
            recSawInQuest_ = false;
            recSawClear_   = false;
            recSawFail_    = false;
            if (verify10Active_.load(std::memory_order_acquire) &&
                verify10Trial_.load(std::memory_order_acquire) > 0U) {
                WriteVerify10ReportFile(true, "STOPPED");
            }
            verify10Active_.store(false, std::memory_order_release);
            clearManualAutoVerify();
            restartExternalBiq_     = false;
            prevRecBiqRestartStage_ = -1;
            SetRestartStage(RestartStage::None);
            latchReleasePending_.store(false, std::memory_order_release);
            hasPrevPlaySnap_     = false;
            hasActiveInjectFrame_.store(false, std::memory_order_release);
            if (determinismActive_.load(std::memory_order_acquire) ||
                wwiseQ1MaxUsed_.load(std::memory_order_acquire) > 0U ||
                wwiseQ1DropCount_.load(std::memory_order_acquire) > 0ULL ||
                renderSkipCtrl_.WwiseSkippedCount() > 0ULL) {
                LogWwiseHealthOnMainThread("stop");
            }
            RestoreAllEngineOverrides(mhMain);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
            if (host_ && host_->ChatPrintAsync) {
                host_->ChatPrintAsync(MhwRng_HostIsEnglish(host_) ? "[tas] Stopped (IDLE)." : u8"[tas] 已停止 (IDLE)。");
            }
            break;
        }
        case PendingCmdKind::AbortRecord: {
            CancelCondStepInternal();
            // Discard ALL unsaved recording/in-flight state WITHOUT overwriting disk `.mtas` / `.fp.bin`!
            FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/false);
            hasUnsavedRecording_.store(false, std::memory_order_release);
            hasUnsavedEdits_.store(false, std::memory_order_release);
            splicedRecording_       = false;
            recSawInQuest_          = false;
            recSawClear_            = false;
            recSawFail_             = false;
            lastTickWasActiveSim_   = false;
            lastTickWasRecording_   = false;
            lastTickWasPlaying_     = false;
            lastTickWasLatchStep_   = false;
            recTickFrame_           = TasFrame{};
            verify10Active_.store(false, std::memory_order_release);
            clearManualAutoVerify();
            restartExternalBiq_     = false;
            prevRecBiqRestartStage_ = -1;
            SetRestartStage(RestartStage::None);
            latchReleasePending_.store(false, std::memory_order_release);
            hasPrevPlaySnap_        = false;
            hasActiveInjectFrame_.store(false, std::memory_order_release);
            RestoreAllEngineOverrides(mhMain);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);

            const std::string curName = copyTapeNameLocked();
            bool reloaded = false;
            const std::string diskPath = BuildTapeBasePathFromClean(tasDir_, curName) + ".mtas";
            if (!curName.empty() && FileExistsNonEmptyA(diskPath)) {
                reloaded = LoadTapeOnMainThread(curName, nullptr);
            } else {
                frames_.clear();
                frameCount_.store(0U, std::memory_order_release);
                recFingerprints_.clear();
                recFpCount_.store(0U, std::memory_order_release);
                recSnaps_.clear();
                tapeEditGen_.fetch_add(1ULL, std::memory_order_acq_rel);
            }
            shmDirty_.store(true, std::memory_order_release);
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Aborted recording (discarded unsaved frames; disk '%s' untouched%s).",
                           curName.c_str(), reloaded ? ", reloaded original" : "");
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] Aborted recording (discarded unsaved frames; disk '%s' untouched%s).",
                                       curName.c_str(), reloaded ? ", reloaded original" : "");
            }
            break;
        }
        case PendingCmdKind::RebaselineFp: {
            std::string okMsg, errMsg;
            if (!RebaselineFpOnMainThread(&okMsg, &errMsg)) {
                if (host_ && host_->ChatPrintfAsync) {
                    host_->ChatPrintfAsync("[tas] Re-baseline failed: %s", errMsg.c_str());
                }
            }
            break;
        }
        case PendingCmdKind::Pause: {
            CancelCondStepInternal();
            const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
            if (curM == EngineMode::Restarting || curM == EngineMode::Verify10 ||
                GetRestartStage() != RestartStage::None) {
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot pause while restarting or running verify.");
                }
                break;
            }
            ApplyTurboState(mhMain, false);
            EnsureSingleThreadEnabled(mhMain);
            SetKernelAutoReseedSuppressed(true);
            paused_.store(true, std::memory_order_release);
            // Preserve pausedFromRecording_/pausedFromPlaying_ if already Paused (P1-1)
            if (curM != EngineMode::Paused) {
                pausedFromRecording_.store(curM == EngineMode::Recording, std::memory_order_release);
                pausedFromPlaying_.store(curM == EngineMode::Playing, std::memory_order_release);
            }
            pendingAutoPause_ = false;
            hasFfTarget_.store(false, std::memory_order_release);
            ApplyPauseRegisters(mhMain, true, 0);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
            break;
        }
        case PendingCmdKind::Resume: {
            CancelCondStepInternal();
            const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
            if (curM != EngineMode::Paused || GetRestartStage() != RestartStage::None) {
                break;
            }
            paused_.store(false, std::memory_order_release);
            pendingAutoPause_ = false;
            ApplyPauseRegisters(mhMain, false, 0);
            const std::uint32_t curF = curFrame_.load(std::memory_order_acquire);
            if (pausedFromRecording_.load(std::memory_order_acquire)) {
                pausedFromRecording_.store(false, std::memory_order_release);
                pausedFromPlaying_.store(false, std::memory_order_release);
                mode_.store(static_cast<std::uint8_t>(EngineMode::Recording), std::memory_order_release);
            } else if ((pausedFromPlaying_.load(std::memory_order_acquire) || curF < frames_.size()) &&
                       !frames_.empty() && curF < frames_.size()) {
                pausedFromPlaying_.store(false, std::memory_order_release);
                mode_.store(static_cast<std::uint8_t>(EngineMode::Playing), std::memory_order_release);
            } else {
                RestoreAllEngineOverrides(mhMain);
                mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
            }
            break;
        }
        case PendingCmdKind::Step: {
            CancelCondStepInternal();
            const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
            if (curM == EngineMode::Restarting || curM == EngineMode::Verify10 ||
                GetRestartStage() != RestartStage::None) {
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot step while restarting or running verify.");
                }
                break;
            }
            const std::int32_t n = static_cast<std::int32_t>(
                (cmd.argU32 == 0U) ? 1U : ((cmd.argU32 > 600U) ? 600U : cmd.argU32));
            ApplyTurboState(mhMain, false);
            EnsureSingleThreadEnabled(mhMain);
            SetKernelAutoReseedSuppressed(true);
            paused_.store(true, std::memory_order_release);
            // If stepping directly from Recording/Playing/Idle, capture origin and transition to Paused (P1-1)
            if (curM != EngineMode::Paused) {
                pausedFromRecording_.store(curM == EngineMode::Recording, std::memory_order_release);
                pausedFromPlaying_.store(curM == EngineMode::Playing, std::memory_order_release);
                mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
            }
            pendingAutoPause_ = false;
            hasFfTarget_.store(false, std::memory_order_release);
            ApplyPauseRegisters(mhMain, true, n);
            break;
        }
        case PendingCmdKind::StartRec: {
            bool inQuestRec = false;
            std::uint32_t qidRec = 0U;
            std::uintptr_t plRec = 0U;
            PollRestartWorldState(inQuestRec, qidRec, plRec);
            if (CheckMultiplayerQuestNow(inQuestRec)) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] StartRec rejected: multiplayer quest active (solo only).");
                }
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot record in multiplayer quest (solo only).");
                }
                break;
            }
            CancelCondStepInternal();
            clearManualAutoVerify();
            FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/true);
            AutoSaveRecordedTapeOnMainThread("new_record");
            std::string activeName;
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                if (!cmd.argStr.empty()) {
                    tapeName_ = cmd.argStr;
                }
                activeName       = tapeName_;
                tapeMeta_.fps    = GetTargetFps();
                firstDivergence_ = TasFingerprintDiff{};
                hasFirstDivergence_.store(false, std::memory_order_release);
            }
            verify10Active_.store(false, std::memory_order_release);
            restartExternalBiq_     = false;
            {
                BetterINQ_Status curBiSt{};
                prevRecBiqRestartStage_ = (betterInq_.IsConnected() && betterInq_.GetStatus(curBiSt))
                                            ? curBiSt.restartStage
                                            : -1;
            }
            SetRestartStage(RestartStage::None);
            paused_.store(false, std::memory_order_release);
            pausedFromRecording_.store(false, std::memory_order_release);
            pausedFromPlaying_.store(false, std::memory_order_release);
            pendingAutoPause_ = false;
            hasFfTarget_.store(false, std::memory_order_release);
            ffTargetFrame_.store(0U, std::memory_order_release);
            slowFactor_.store(1U, std::memory_order_release);
            slowCadenceTick_ = 0ULL;
            ApplyTurboState(mhMain, false);
            ApplyPauseRegisters(mhMain, false, 0);
            SaveUserRngProfileIfNeeded();
            EnsureSingleThreadEnabled(mhMain);
            EnsureRngTakeoverEnabled(true);
            (void)RollRandomMasterSeedIfAutoReseedEnabledOnMainThread("start_rec");
            ApplyTapeRngFallbackBeforeRecordOnMainThread(activeName);
            ResetRngPluginsRuntimeOnMainThread();
            SaveUserShortcutPageIfNeeded();
            SnapshotInitialUiStateIntoMeta();
            SnapshotLiveRngProfileIntoMeta(/*isFrame0Latch=*/false);
            SnapshotBetterInqIntoTapeMetaOnMainThread(cmd.argI32);
            ResetInputPlaybackTrackers();
            frames_.clear();
            frameCount_.store(0U, std::memory_order_release);
            recFingerprints_.clear();
            recFpCount_.store(0U, std::memory_order_release);
            recSnaps_.clear();
            hasPrevPlaySnap_      = false;
            hasUnsavedRecording_.store(false, std::memory_order_release);
            hasUnsavedEdits_.store(false, std::memory_order_release);
            splicedRecording_     = false;
            recSawInQuest_        = inQuestRec;
            recSawClear_          = false;
            recSawFail_           = false;
            autoRecQuestId_       = qidRec;
            curFrame_.store(0U, std::memory_order_release);
            virtualClockAnchored_ = false;
            warnedNativeChatOpen_ = false;
            mode_.store(static_cast<std::uint8_t>(EngineMode::Recording), std::memory_order_release);
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Main-thread StartRec active (tape='%s', rng=%s)",
                           activeName.c_str(),
                           HostSupportsEngineMode(host_) ? RngModeName(host_->GetEngineMode()) : "N/A");
            }
            NotifyManualRecordOverridesAutoRecOnMainThread(activeName);
            break;
        }
        case PendingCmdKind::StartPlay: {
            CancelCondStepInternal();
            clearManualAutoVerify();
            FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/true);
            AutoSaveRecordedTapeOnMainThread("play");
            if (!cmd.argStr.empty()) {
                std::string loadErr;
                if (!LoadTapeOnMainThread(cmd.argStr, &loadErr)) {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_, "[tas] StartPlay load '%s' FAILED: %s", cmd.argStr.c_str(), loadErr.c_str());
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync("[tas] Load '%s' failed: %s", cmd.argStr.c_str(), loadErr.c_str());
                    }
                    break;
                }
            }
            if (frames_.empty()) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] StartPlay aborted: 0 frames loaded.");
                }
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot play: no frames loaded.");
                }
                break;
            }
            verify10Active_.store(false, std::memory_order_release);
            restartExternalBiq_     = false;
            {
                BetterINQ_Status curBiSt{};
                prevRecBiqRestartStage_ = (betterInq_.IsConnected() && betterInq_.GetStatus(curBiSt))
                                            ? curBiSt.restartStage
                                            : -1;
            }
            SetRestartStage(RestartStage::None);
            paused_.store(false, std::memory_order_release);
            pausedFromRecording_.store(false, std::memory_order_release);
            pausedFromPlaying_.store(false, std::memory_order_release);
            pendingAutoPause_ = false;
            slowFactor_.store(1U, std::memory_order_release);
            slowCadenceTick_  = 0ULL;
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                targetFps_.store(SanitizeTargetFps(tapeMeta_.fps), std::memory_order_release);
                firstDivergence_ = TasFingerprintDiff{};
                hasFirstDivergence_.store(false, std::memory_order_release);
            }
            recFingerprints_.clear();
            recFpCount_.store(0U, std::memory_order_release);
            recSnaps_.clear();
            hasPrevPlaySnap_      = false;
            ApplyPauseRegisters(mhMain, false, 0);
            EnsureSingleThreadEnabled(mhMain);
            EnsureRngTakeoverEnabled(true);
            ApplyTapeInitialUiState();
            ApplyTapeRngProfileOnMainThread();
            ResetInputPlaybackTrackers();
            curFrame_.store(0U, std::memory_order_release);
            virtualClockAnchored_ = false;
            warnedNativeChatOpen_ = false;
            if (cmd.argBool) {
                hasFfTarget_.store(cmd.argBool2, std::memory_order_release);
                ffTargetFrame_.store(cmd.argBool2 ? cmd.argU32 : 0U, std::memory_order_release);
                ApplyTurboState(mhMain, true);
            } else {
                hasFfTarget_.store(false, std::memory_order_release);
                ffTargetFrame_.store(0U, std::memory_order_release);
                ApplyTurboState(mhMain, false);
            }
            mode_.store(static_cast<std::uint8_t>(EngineMode::Playing), std::memory_order_release);
            if (host_ && host_->Log) {
                const std::string activeTape = copyTapeNameLocked();
                host_->Log(selfId_, "[tas] Main-thread StartPlay active (tape='%s', %uF)",
                           activeTape.c_str(), frames_.size());
            }
            break;
        }
        case PendingCmdKind::Restart: {
            if (GetRestartStage() != RestartStage::None) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Ignored Restart(%s) while restart is already in progress (stage=%d).",
                               PostRestartActionName(cmd.postAction), static_cast<int>(GetRestartStage()));
                }
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Restart already in progress — wait for Frame 0 or Stop first.");
                }
                break;
            }
            // Issue 1B (#126/#127): NEVER invoke BetterINQ::RequestRestart during Quest Clear countdown /
            // Reward / Settlement screen (BetterINQ 0x180011E94 skips countdown straight into Reward screen
            // and drops restartStage=0, causing a 5.4s input-lockout retry storm!). Preserve current state.
            {
                BetterINQ_Status endBiSt{};
                const bool gotEndBiSt = betterInq_.IsConnected() && betterInq_.GetStatus(endBiSt);
                std::uint32_t eState = 0U, eStatus = 0U, eEndRes = 0U;
                if (ReadQuestEndedStateSEH(exeBase_, exeEnd_, gotEndBiSt, endBiSt, &eState, &eStatus, &eEndRes)) {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] Restart(%s) rejected: quest clear/reward screen active (st=%u/%u/%u, biqStage=%u).",
                                   PostRestartActionName(cmd.postAction), eState, eStatus, eEndRes,
                                   gotEndBiSt ? endBiSt.stage : 0U);
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        if (MhwRng_HostIsEnglish(host_)) {
                            host_->ChatPrintfAsync(
                                "[tas] Cannot restart during quest clear/reward screen (st=%u/%u/%u) — finish settlement or return to Hub first.",
                                eState, eStatus, eEndRes);
                        } else {
                            host_->ChatPrintfAsync(
                                u8"[tas] 任务结算/领奖阶段不能重开 (st=%u/%u/%u) — 请先领取奖励或返回据点。",
                                eState, eStatus, eEndRes);
                        }
                    }
                    break;
                }
            }
            if (cmd.postAction == PostRestartAction::Record) {
                bool inQuestRst = false;
                std::uint32_t qidRst = 0U;
                std::uintptr_t plRst = 0U;
                PollRestartWorldState(inQuestRst, qidRst, plRst);
                if (CheckMultiplayerQuestNow(inQuestRst)) {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_, "[tas] Restart(Record) rejected: multiplayer quest active (solo only).");
                    }
                    if (host_ && host_->ChatPrintAsync) {
                        host_->ChatPrintAsync("[tas] Cannot record in multiplayer quest (solo only).");
                    }
                    break;
                }
            }
            CancelCondStepInternal();
            clearManualAutoVerify();
            FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/true);
            if (cmd.postAction == PostRestartAction::Record) {
                AutoSaveRecordedTapeOnMainThread("new_record");
                std::string recTargetName;
                {
                    std::lock_guard<std::mutex> lk(stateMx_);
                    if (!cmd.argStr.empty()) {
                        tapeName_ = cmd.argStr;
                    }
                    recTargetName = tapeName_;
                }
                SaveUserRngProfileIfNeeded();
                ApplyTapeRngFallbackBeforeRecordOnMainThread(recTargetName);
            } else {
                AutoSaveRecordedTapeOnMainThread(
                    (cmd.postAction == PostRestartAction::Play) ? "play" : "restart");
                if (cmd.postAction == PostRestartAction::Play && !cmd.argStr.empty()) {
                    std::string loadErr;
                    if (!LoadTapeOnMainThread(cmd.argStr, &loadErr)) {
                        if (host_ && host_->Log) {
                            host_->Log(selfId_, "[tas] Restart-Play load '%s' FAILED: %s",
                                       cmd.argStr.c_str(), loadErr.c_str());
                        }
                        if (host_ && host_->ChatPrintfAsync) {
                            host_->ChatPrintfAsync("[tas] Load '%s' failed: %s", cmd.argStr.c_str(), loadErr.c_str());
                        }
                        break;
                    }
                }
                if (cmd.postAction == PostRestartAction::Play && frames_.empty()) {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_, "[tas] Restart-Play aborted: 0 frames loaded.");
                    }
                    if (host_ && host_->ChatPrintAsync) {
                        host_->ChatPrintAsync("[tas] Cannot play: no frames loaded.");
                    }
                    break;
                }
            }
            bool wantPostTurbo      = false;
            bool wantPostTarget     = false;
            std::uint32_t postFrame = 0U;
            if (cmd.postAction == PostRestartAction::Play && cmd.argBool) {
                wantPostTurbo = true;
                if (!cmd.argStr2.empty()) {
                    std::uint32_t mkFrame = 0U;
                    bool foundMk = false;
                    std::string curTapeCopy;
                    {
                        std::lock_guard<std::mutex> lk(stateMx_);
                        foundMk     = ResolveMarkerFrameLocked(cmd.argStr2.c_str(), mkFrame);
                        curTapeCopy = tapeName_;
                    }
                    if (!foundMk) {
                        if (host_ && host_->Log) {
                            host_->Log(selfId_, "[tas] Restart-FF aborted: marker '%s' not found in '%s'",
                                       cmd.argStr2.c_str(), curTapeCopy.c_str());
                        }
                        if (host_ && host_->ChatPrintfAsync) {
                            host_->ChatPrintfAsync("[tas] FF marker '%s' not found in tape '%s'.",
                                                   cmd.argStr2.c_str(), curTapeCopy.c_str());
                        }
                        break;
                    }
                    // Preserve Frame-0 markers cleanly (P2-1)
                    wantPostTarget = true;
                    postFrame      = mkFrame;
                } else if (cmd.argBool2) {
                    wantPostTarget = true;
                    postFrame      = cmd.argU32_2;
                }
            }
            const bool isVer = (cmd.postAction == PostRestartAction::Verify10);
            verify10Active_.store(isVer, std::memory_order_release);
            // Replay quest-ID authority (#175/#180): once the replay tape is loaded, ALWAYS prefer
            // its `[meta] quest_id` over a stale caller `cmd.argU32` (a tape recorded on Q651 can
            // never validly replay on Q66845). Record & Pause ("Restart F0") keep caller `cmd.argU32`.
            std::uint32_t effectiveQuestId = cmd.argU32;
            if (cmd.postAction == PostRestartAction::Play) {
                std::uint32_t tapeQid = 0U;
                {
                    std::lock_guard<std::mutex> lk(stateMx_);
                    tapeQid = tapeMeta_.questId;
                }
                if (tapeQid > 0U) {
                    if (cmd.argU32 > 0U && cmd.argU32 != tapeQid && host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] WARNING: Restart-Play using tape quest_id Q%u (overriding mismatched caller Q%u)",
                                   tapeQid, cmd.argU32);
                    }
                    effectiveQuestId = tapeQid;
                }
            }
            if (effectiveQuestId == 0U) effectiveQuestId = addr::kQuestIdFatalis;
            BeginRestartSequence(effectiveQuestId, cmd.postAction, cmd.argI32);
            postRestartTurbo_         = wantPostTurbo;
            postRestartHasFfTarget_   = wantPostTarget;
            postRestartFfTargetFrame_ = postFrame;
            hasFfTarget_.store(false, std::memory_order_release);
            ffTargetFrame_.store(0U, std::memory_order_release);
            pendingAutoPause_         = false;
            paused_.store(false, std::memory_order_release);
            pausedFromRecording_.store(false, std::memory_order_release);
            pausedFromPlaying_.store(false, std::memory_order_release);
            slowFactor_.store(1U, std::memory_order_release);
            slowCadenceTick_          = 0ULL;
            // MANDATORY PRECONDITION (#9 #5, #129): unfreeze sMain, disable Turbo & disarm input overrides BEFORE RequestRestart
            hasActiveInjectFrame_.store(false, std::memory_order_release);
            ApplyTurboState(mhMain, false);
            ApplyPauseRegisters(mhMain, false, 0);
            mode_.store(static_cast<std::uint8_t>(
                isVer ? EngineMode::Verify10 : EngineMode::Restarting),
                std::memory_order_release);
            if (host_ && host_->Log) {
                const std::string activeTape = copyTapeNameLocked();
                host_->Log(selfId_, "[tas] Main-thread Restart queued (Q%u, post=%s, tape='%s', postTurbo=%d, tgt=%s%u)",
                           restartQuestId_, PostRestartActionName(GetPostRestartAction()), activeTape.c_str(),
                           postRestartTurbo_ ? 1 : 0,
                           postRestartHasFfTarget_ ? "F" : "full/",
                           postRestartHasFfTarget_ ? postRestartFfTargetFrame_ : 0U);
            }
            if (cmd.postAction == PostRestartAction::Record) {
                NotifyManualRecordOverridesAutoRecOnMainThread(copyTapeNameLocked());
            }
            break;
        }
        case PendingCmdKind::Verify10: {
            if (GetRestartStage() != RestartStage::None) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Ignored Verify10 while restart is already in progress (stage=%d).",
                               static_cast<int>(GetRestartStage()));
                }
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Restart already in progress — wait for Frame 0 or Stop first.");
                }
                break;
            }
            {
                BetterINQ_Status endBiSt{};
                const bool gotEndBiSt = betterInq_.IsConnected() && betterInq_.GetStatus(endBiSt);
                std::uint32_t eState = 0U, eStatus = 0U, eEndRes = 0U;
                if (ReadQuestEndedStateSEH(exeBase_, exeEnd_, gotEndBiSt, endBiSt, &eState, &eStatus, &eEndRes)) {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] Verify10 rejected: quest clear/reward screen active (st=%u/%u/%u, biqStage=%u).",
                                   eState, eStatus, eEndRes, gotEndBiSt ? endBiSt.stage : 0U);
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        if (MhwRng_HostIsEnglish(host_)) {
                            host_->ChatPrintfAsync(
                                "[tas] Cannot start verify during quest clear/reward screen (st=%u/%u/%u) — finish settlement or return to Hub first.",
                                eState, eStatus, eEndRes);
                        } else {
                            host_->ChatPrintfAsync(
                                u8"[tas] 任务结算/领奖阶段不能开始验证 (st=%u/%u/%u) — 请先领取奖励或返回据点。",
                                eState, eStatus, eEndRes);
                        }
                    }
                    break;
                }
            }
            CancelCondStepInternal();
            clearManualAutoVerify();
            FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/true);
            AutoSaveRecordedTapeOnMainThread("verify10");
            if (!cmd.argStr.empty()) {
                std::string loadErr;
                if (!LoadTapeOnMainThread(cmd.argStr, &loadErr)) {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_, "[tas] verify10 load '%s' FAILED: %s",
                                   cmd.argStr.c_str(), loadErr.c_str());
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync("[tas] verify10: failed to load '%s': %s",
                                               cmd.argStr.c_str(), loadErr.c_str());
                    }
                    break;
                }
            }
            std::uint32_t effectiveVerifyQid = cmd.argU32;
            if (!frames_.empty()) {
                std::uint32_t tapeQid = 0U;
                {
                    std::lock_guard<std::mutex> lk(stateMx_);
                    tapeQid = tapeMeta_.questId;
                }
                if (tapeQid > 0U) {
                    if (cmd.argU32 > 0U && cmd.argU32 != tapeQid && host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] WARNING: Verify10 using tape quest_id Q%u (overriding mismatched caller Q%u)",
                                   tapeQid, cmd.argU32);
                    }
                    effectiveVerifyQid = tapeQid;
                }
            }
            if (effectiveVerifyQid == 0U) effectiveVerifyQid = addr::kQuestIdFatalis;
            StartVerify10OnMainThread(mhMain, effectiveVerifyQid, cmd.argU32_2, cmd.verifyFf, cmd.argI32, cmd.argU32_3);
            break;
        }
        case PendingCmdKind::SetTurbo: {
            if (cmd.argBool) {
                const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
                // Guard (#129/#132): reject Idle, Restarting/loading, Recording, or Paused at tape end / from recording!
                if (!CheckCanEnableFastForward(curM, /*asyncChat=*/true)) {
                    break;
                }
                const bool hasTgt = cmd.argBool2;
                hasFfTarget_.store(hasTgt, std::memory_order_release);
                ffTargetFrame_.store(hasTgt ? cmd.argU32 : 0U, std::memory_order_release);
                const std::uint32_t curF = curFrame_.load(std::memory_order_acquire);
                if (curM == EngineMode::Paused &&
                    !pausedFromRecording_.load(std::memory_order_acquire) &&
                    curF < frames_.size()) {
                    paused_.store(false, std::memory_order_release);
                    pausedFromPlaying_.store(false, std::memory_order_release);
                    mode_.store(static_cast<std::uint8_t>(EngineMode::Playing), std::memory_order_release);
                }
                if (hasTgt && curF >= cmd.argU32) {
                    ApplyTurboState(mhMain, false);
                    ApplyPauseRegisters(mhMain, true, 0);
                    paused_.store(true, std::memory_order_release);
                    pausedFromRecording_.store(false, std::memory_order_release);
                    pausedFromPlaying_.store(curF < frames_.size(), std::memory_order_release);
                    hasFfTarget_.store(false, std::memory_order_release);
                    mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
                } else {
                    // Unfreeze in case Slow-Mo cadence had mSkip=1 latched
                    ApplyPauseRegisters(mhMain, false, 0);
                    ApplyTurboState(mhMain, true);
                }
            } else {
                hasFfTarget_.store(false, std::memory_order_release);
                ffTargetFrame_.store(0U, std::memory_order_release);
                postRestartTurbo_       = false;
                postRestartHasFfTarget_ = false;
                ApplyTurboState(mhMain, false);
            }
            break;
        }
        case PendingCmdKind::SetSlowMo: {
            std::uint32_t factor = cmd.argU32;
            if (factor < 1U) factor = 1U;
            if (factor > 60U) factor = 60U;
            slowFactor_.store(factor, std::memory_order_release);
            slowCadenceTick_ = 0ULL;
            if (factor == 1U && !paused_.load(std::memory_order_acquire)) {
                ApplyPauseRegisters(mhMain, false, 0);
            }
            break;
        }
        case PendingCmdKind::SaveTape: {
            (void)SaveTapeOnMainThread(cmd.argStr);
            break;
        }
        case PendingCmdKind::LoadTape: {
            CancelCondStepInternal();
            const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
            if ((curM != EngineMode::Idle && curM != EngineMode::Paused) ||
                GetRestartStage() != RestartStage::None) {
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Load rejected: stop or pause playback/recording first.");
                }
                break;
            }
            std::string loadErr;
            if (LoadTapeOnMainThread(cmd.argStr, &loadErr)) {
                if (curM == EngineMode::Paused) {
                    pausedFromRecording_.store(false, std::memory_order_release);
                    pausedFromPlaying_.store(!frames_.empty(), std::memory_order_release);
                }
                const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, cmd.argStr) + ".mtas";
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] Loaded tape: %s (%uF, refFPs=%zu)",
                               mtasPath.c_str(), frames_.size(), refFingerprints_.size());
                }
                if (host_ && host_->ChatPrintfAsync) {
                    host_->ChatPrintfAsync("[tas] Loaded tape: %s (%uF, refFPs=%zu)",
                                           mtasPath.c_str(), frames_.size(), refFingerprints_.size());
                }
            } else {
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] Load '%s' failed: %s", cmd.argStr.c_str(), loadErr.c_str());
                }
                if (host_ && host_->ChatPrintfAsync) {
                    host_->ChatPrintfAsync("[tas] Load failed: %s", loadErr.c_str());
                }
            }
            break;
        }
        case PendingCmdKind::StepUntil: {
            const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
            if (curM == EngineMode::Restarting || curM == EngineMode::Verify10 ||
                GetRestartStage() != RestartStage::None) {
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot step-until while restarting or running verify.");
                }
                break;
            }
            if (cmd.condSpec.kind == TasCondStepKind::None) {
                CancelCondStepInternal();
                break;
            }
            TasTelemetrySnapshot startSnap{};
            std::uint16_t liveThkSeq  = 0U;
            std::uint16_t liveCritSeq = 0U;
            QueryLiveThkCritSeq(liveThkSeq, liveCritSeq);
            const std::uint32_t fNow = curFrame_.load(std::memory_order_acquire);
            (void)CollectTelemetrySEH(exeBase_, exeEnd_, fNow, liveThkSeq, liveCritSeq, startSnap, GetTargetFps());

            condStepSpec_             = cmd.condSpec;
            condStepSpec_.maxFrames   = ClampCondStepMaxFrames(condStepSpec_.maxFrames);
            condStepStartSnap_        = startSnap;
            condStepPrevSnap_         = startSnap;
            condStepElapsed_          = 0U;
            condStepSawHitstop_       = condstep_detail::IsHitstopActive(startSnap);
            condStepTriggered_        = false;
            condStepTimedOut_         = false;
            condStepArmNextTick_      = false;
            condStepLastReason_.clear();
            condStepActive_.store(true, std::memory_order_release);
            pendingAutoPause_         = false;

            if (curM == EngineMode::Idle || curM == EngineMode::Paused) {
                ApplyTurboState(mhMain, false);
                EnsureSingleThreadEnabled(mhMain);
                SetKernelAutoReseedSuppressed(true);
                paused_.store(true, std::memory_order_release);
                if (curM != EngineMode::Paused) {
                    pausedFromRecording_.store(false, std::memory_order_release);
                    pausedFromPlaying_.store(false, std::memory_order_release);
                    mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
                }
                ApplyPauseRegisters(mhMain, true, 1);
            }
            shmDirty_.store(true, std::memory_order_release);
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] StepUntil armed: %s @ F%u (mode=%s)",
                           FormatCondStepSpec(condStepSpec_).c_str(), fNow, ModeName(curM));
            }
            break;
        }
        case PendingCmdKind::CancelStepUntil: {
            CancelCondStepInternal();
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        case PendingCmdKind::RerunTo: {
            if (GetRestartStage() != RestartStage::None) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Ignored RerunTo(F%u) while restart is already in progress (stage=%d).",
                               cmd.argU32_2, static_cast<int>(GetRestartStage()));
                }
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Restart already in progress — wait for Frame 0 or Stop first.");
                }
                break;
            }
            CancelCondStepInternal();
            clearManualAutoVerify();
            FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/true);
            if (frames_.empty()) {
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Rerun failed: 0 frames in memory.");
                }
                break;
            }
            std::uint32_t qid = cmd.argU32;
            {
                std::uint32_t tapeQid = 0U;
                {
                    std::lock_guard<std::mutex> lk(stateMx_);
                    tapeQid = tapeMeta_.questId;
                }
                if (tapeQid > 0U) {
                    if (cmd.argU32 > 0U && cmd.argU32 != tapeQid && host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] WARNING: RerunTo using tape quest_id Q%u (overriding mismatched caller Q%u)",
                                   tapeQid, cmd.argU32);
                    }
                    qid = tapeQid;
                }
            }
            if (qid == 0U) qid = addr::kQuestIdFatalis;
            const bool          useTrb  = cmd.argBool;
            const std::uint32_t tgtF    = cmd.argU32_2;
            verify10Active_.store(false, std::memory_order_release);
            BeginRestartSequence(qid, PostRestartAction::Play, cmd.argI32);
            postRestartTurbo_         = useTrb;
            postRestartHasFfTarget_   = true;
            postRestartFfTargetFrame_ = tgtF;
            hasFfTarget_.store(false, std::memory_order_release);
            ffTargetFrame_.store(0U, std::memory_order_release);
            pendingAutoPause_         = false;
            paused_.store(false, std::memory_order_release);
            pausedFromRecording_.store(false, std::memory_order_release);
            pausedFromPlaying_.store(false, std::memory_order_release);
            slowFactor_.store(1U, std::memory_order_release);
            slowCadenceTick_          = 0ULL;
            hasActiveInjectFrame_.store(false, std::memory_order_release);
            ApplyTurboState(mhMain, false);
            ApplyPauseRegisters(mhMain, false, 0);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Restarting), std::memory_order_release);
            shmDirty_.store(true, std::memory_order_release);
            if (host_ && host_->Log) {
                const std::string activeTape = copyTapeNameLocked();
                host_->Log(selfId_, "[tas] Main-thread RerunTo queued (Q%u, tape='%s', %uF in-mem, turbo=%d, tgt=F%u)",
                           qid, activeTape.c_str(), frames_.size(), useTrb ? 1 : 0, tgtF);
            }
            break;
        }
        case PendingCmdKind::TakeOverRecord: {
            if (autoRecActive_) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] TakeOverRecord rejected: active Auto-Record session.");
                }
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot TakeOver during active Auto-Record (stop/save or load an auto/ tape first).");
                }
                break;
            }
            bool inQuestTo = false;
            std::uint32_t qidTo = 0U;
            std::uintptr_t plTo = 0U;
            PollRestartWorldState(inQuestTo, qidTo, plTo);
            if (CheckMultiplayerQuestNow(inQuestTo)) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] TakeOverRecord rejected: multiplayer quest active (solo only).");
                }
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] Cannot record in multiplayer quest (solo only).");
                }
                break;
            }
            CancelCondStepInternal();
            clearManualAutoVerify();
            const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
            if ((curM != EngineMode::Paused && curM != EngineMode::Playing) ||
                GetRestartStage() != RestartStage::None ||
                verify10Active_.load(std::memory_order_acquire)) {
                if (host_ && host_->ChatPrintAsync) {
                    host_->ChatPrintAsync("[tas] TakeOver & Record requires PAUSED or PLAYING mode.");
                }
                break;
            }

            const std::uint32_t curF    = curFrame_.load(std::memory_order_acquire);
            const std::uint32_t spliceF = (curF < frames_.size()) ? curF : frames_.size();
            const std::uint32_t origLen = frames_.size();
            const bool startPaused      = cmd.argBool;
            const std::uint32_t reqSlow = cmd.argU32;

            (void)frames_.truncate(spliceF);
            frameCount_.store(spliceF, std::memory_order_release);
            curFrame_.store(spliceF, std::memory_order_release);

            std::string activeName;
            std::uint32_t newRerec = 0U;
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                tapeMarkers_.erase(
                    std::remove_if(tapeMarkers_.begin(), tapeMarkers_.end(),
                                   [spliceF](const TasTapeMarker& m) { return m.frame > spliceF; }),
                    tapeMarkers_.end());
                ++tapeMeta_.rerecords;
                newRerec         = tapeMeta_.rerecords;
                activeName       = tapeName_;
                tapeMeta_.fps    = GetTargetFps();
                firstDivergence_ = TasFingerprintDiff{};
                hasFirstDivergence_.store(false, std::memory_order_release);
            }

            if (recFingerprints_.size() > spliceF) {
                recFingerprints_.resize(spliceF);
            }
            recFpCount_.store(static_cast<std::uint32_t>(recFingerprints_.size()), std::memory_order_release);
            if (recSnaps_.size() > spliceF) {
                recSnaps_.resize(spliceF);
            }
            hasPrevPlaySnap_ = false;

            // Preserve prefix RNG/UI profile & prevent Stop from auto-overwriting disk .mtas
            rngProfileCapturedAtF0_ = true;
            splicedRecording_       = true;
            recSawInQuest_          = inQuestTo;
            recSawClear_            = false;
            recSawFail_             = false;
            autoRecQuestId_         = qidTo;
            hasUnsavedRecording_.store(false, std::memory_order_release);
            hasUnsavedEdits_.store(true, std::memory_order_release);

            EnsureSingleThreadEnabled(mhMain);
            EnsureRngTakeoverEnabled(false);
            ApplyTurboState(mhMain, false);
            hasFfTarget_.store(false, std::memory_order_release);
            ffTargetFrame_.store(0U, std::memory_order_release);
            pendingAutoPause_ = false;
            hasActiveInjectFrame_.store(false, std::memory_order_release);
            latchReleasePending_.store(false, std::memory_order_release);

            if (reqSlow >= 1U) {
                const std::uint32_t clampedSlow = (reqSlow > 60U) ? 60U : reqSlow;
                slowFactor_.store(clampedSlow, std::memory_order_release);
                slowCadenceTick_ = 0ULL;
            }

            if (startPaused) {
                paused_.store(true, std::memory_order_release);
                pausedFromRecording_.store(true, std::memory_order_release);
                pausedFromPlaying_.store(false, std::memory_order_release);
                ApplyPauseRegisters(mhMain, true, 0);
                mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
            } else {
                ClearLatch();
                paused_.store(false, std::memory_order_release);
                pausedFromRecording_.store(false, std::memory_order_release);
                pausedFromPlaying_.store(false, std::memory_order_release);
                ApplyPauseRegisters(mhMain, false, 0);
                mode_.store(static_cast<std::uint8_t>(EngineMode::Recording), std::memory_order_release);
            }

            tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
            shmDirty_.store(true, std::memory_order_release);
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] TakeOver & Record @ F%u (was %uF, tape='%s', rerec=%u, mode=%s, slow=1/%u, prefixFp=%zu)",
                           spliceF, origLen, activeName.c_str(), newRerec,
                           startPaused ? "PAUSED[REC]" : "REC",
                           slowFactor_.load(std::memory_order_acquire),
                           recFingerprints_.size());
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync(
                    "[tas] TakeOver & Record @ F%u (truncated %u->%uF, rerec=%u, %s, Slow=1/%u; Save/Fork manually).",
                    spliceF, origLen, spliceF, newRerec,
                    startPaused ? "PAUSED [REC]" : "LIVE REC",
                    slowFactor_.load(std::memory_order_acquire));
            }
            break;
        }
        case PendingCmdKind::SetAutoRec: {
            const bool enable = cmd.argBool;
            bool inQuestNow = false;
            std::uint32_t qidNow = 0U;
            std::uintptr_t plNow = 0U;
            PollRestartWorldState(inQuestNow, qidNow, plNow);
            BetterINQ_Status curBiSt{};
            const bool gotBiSt = betterInq_.IsConnected() && betterInq_.GetStatus(curBiSt);
            if (enable) {
                autoRecWatcherInit_         = true;
                autoRecPrevInQuest_         = inQuestNow;
                autoRecPrevWorldEnterSeq_   = worldEnterEvents_.load(std::memory_order_acquire);
                autoRecPrevBiqRestartStage_ = gotBiSt ? curBiSt.restartStage : -1;
                autoRecMultiWarned_         = false;
                const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
                if (inQuestNow && curM == EngineMode::Idle && GetRestartStage() == RestartStage::None) {
                    autoRecSuppressedUntilNextQuest_ = true;
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] Auto-Record armed mid-quest (Q%u) — waiting for next quest / reset.",
                                   qidNow);
                    }
                    if (host_ && host_->ChatPrintAsync) {
                        host_->ChatPrintAsync("[tas] Auto-Record armed — will start on next quest / reset.");
                    }
                } else {
                    autoRecSuppressedUntilNextQuest_ = false;
                }
            } else {
                autoRecSuppressedUntilNextQuest_ = false;
                autoRecMultiWarned_              = false;
                autoRecWatcherInit_              = false;
                if (autoRecActive_) {
                    FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/true);
                    restartExternalBiq_     = false;
                    prevRecBiqRestartStage_ = -1;
                    SetRestartStage(RestartStage::None);
                    hasActiveInjectFrame_.store(false, std::memory_order_release);
                    RestoreAllEngineOverrides(mhMain);
                    mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
                }
            }
            shmDirty_.store(true, std::memory_order_release);
            break;
        }
        default:
            break;
    }
    }
}

void TasEngine::ExecuteFrame0SyncBarrier(std::uintptr_t mhMain) noexcept {
    // 0. Multiplayer gate (#69): if a 2nd hunter joined during loading (or we joined a co-op quest),
    //    NEVER engage Record (neither AutoRec nor Manual Record); restore native overrides cleanly!
    const PostRestartAction barrierPostAct = GetPostRestartAction();
    char mpDiagF0[160]{};
    if (barrierPostAct == PostRestartAction::Record &&
        CheckMultiplayerQuestNow(/*inQuest=*/true, nullptr, nullptr, /*allowPlayerUnitScan=*/true,
                                 mpDiagF0, sizeof(mpDiagF0))) {
        const bool wasAuto = autoRecActive_;
        autoRecActive_ = false;
        autoRecActiveAtomic_.store(false, std::memory_order_release);
        autoRecMultiWarned_     = true;
        restartExternalBiq_     = false;
        prevRecBiqRestartStage_ = -1;
        SetRestartStage(RestartStage::None);
        restartInProgress_.store(false, std::memory_order_release);
        RestoreAllEngineOverrides(mhMain);
        mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
        shmDirty_.store(true, std::memory_order_release);
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Frame-0 aborted: multiplayer quest detected (%s disabled for this quest; %s).",
                       wasAuto ? "Auto-Record" : "Manual Record", mpDiagF0);
        }
        if (host_ && host_->ChatPrintAsync) {
            host_->ChatPrintAsync(
                wasAuto ? "[tas] Multiplayer quest detected — Auto-Record disabled for this quest."
                        : "[tas] Cannot record in multiplayer quest (solo only).");
        }
        return;
    }

    // 1. Atomic MIRA RNG TAKEOVER + Epoch Reset + sync `thk`/`crit`/sweetspot on main thread (#59, #60 §1, #282)
    //    Check shuttingDown_ immediately before service/command calls to avoid AB-BA with MIRA g_lifecycleMx (P0-4).
    EnsureRngTakeoverEnabled(true);
    if (barrierPostAct == PostRestartAction::Play ||
        (barrierPostAct == PostRestartAction::Pause && !frames_.empty()) ||
        (barrierPostAct == PostRestartAction::Verify10 && !frames_.empty())) {
        const bool warnOnce = !verify10Active_.load(std::memory_order_acquire) ||
                              (verify10Trial_.load(std::memory_order_acquire) == 0U);
        ApplyTapeRngProfileOnMainThread(warnOnce);
    } else {
        ResetRngPluginsRuntimeOnMainThread();
    }

    // 2. Flush command controller & camera deltas + side-wall probe / spring damper (#124)
    //    + camera 50-frame dt ring & player emoteId (#176 Bug B) + pad/kbm trackers
    const std::uintptr_t uPlayer = FindMainPlayerSEH(exeBase_, exeEnd_);
    const std::uintptr_t cmdCtrl = cachedMainCmdCtrl_.load(std::memory_order_acquire);
    const std::uintptr_t camUnit = FindActiveCameraSEH(exeBase_, exeEnd_);
    bool wallProbeReset          = false;
    bool camSpringReset          = false;
    bool camDtRingReset          = false;
    bool camShoulderReset        = false;
    bool emoteReset              = false;
    bool camLerpReset            = false;
    bool hmProxReset             = false;
    std::uint32_t purgedCollNodes = 0U;
    bool lookAtReset             = false;
    std::uint32_t lookAtJoints   = 0U;
    bool plLookAtCtrlReset       = false;
    bool ubaReset                = false;
    std::uint32_t ubaJoints      = 0U;
    bool pendulumReset           = false;
    std::uint32_t actBlendReset  = 0U;
    std::uint32_t animSlotsReset = 0U;
    std::uint32_t animNzOver     = 0U;
    std::uint32_t animActNzOver  = 0U;
    float         animMaxOver    = 0.0f;
    // Capture F0 barrier context & pre-reset player animation state BEFORE FlushCmdCtrlAndCameraSEH
    // so any pre-F0 leaked `overFrame` is visible in `anim[F0_pre]` and Frame-0 logs!
    f0DispState_ = 0U;
    (void)ReadNativeLoadingDispStateSEH(exeBase_, exeEnd_, f0DispState_);
    f0QuestTicks_ = ReadQuestElapsedTicksQuickSEH(exeBase_, exeEnd_);
    f0WaitTicks_  = waitingControlPlTicks_;
    hasF0PreAnimDiag_ = ReadPlayerAnimDiagSEH(
        exeBase_, exeEnd_, f0PreAnimDiag_,
        /*turboActive=*/false,
        static_cast<std::uint8_t>(ffMtCtrl_.Snapshot().maxEffThreads),
        f0DispState_, f0QuestTicks_, f0WaitTicks_);
    // Sync targetFps_ before Frame-0 camera dt-ring reset:
    //   - Record: keep user-selected targetFps_ and stamp into tapeMeta_.fps
    //   - Play / Verify10 / Pause(with tape): lock targetFps_ to loaded tapeMeta_.fps
    {
        const PostRestartAction postAct = GetPostRestartAction();
        std::lock_guard<std::mutex> lk(stateMx_);
        if (postAct == PostRestartAction::Record) {
            tapeMeta_.fps = GetTargetFps();
        } else if (postAct == PostRestartAction::Play || postAct == PostRestartAction::Verify10 || !frames_.empty()) {
            const float tfps = SanitizeTargetFps(tapeMeta_.fps);
            tapeMeta_.fps = tfps;
            targetFps_.store(tfps, std::memory_order_release);
        }
    }
    const float f0DtSec = ComputeFixedDtSec(GetTargetFps());
    FlushCmdCtrlAndCameraSEH(exeBase_, uPlayer, cmdCtrl, camUnit, f0DtSec,
                             &wallProbeReset, &camSpringReset, &camDtRingReset,
                             &camShoulderReset, &emoteReset, &camLerpReset, &hmProxReset,
                             &purgedCollNodes,
                             &lookAtReset, &lookAtJoints, &plLookAtCtrlReset,
                             &ubaReset, &ubaJoints, &pendulumReset, &actBlendReset,
                             &animSlotsReset, &animNzOver, &animActNzOver, &animMaxOver);
    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] Frame-0 camera/wall-probe/skeleton/anim reset: wallProbe=%d camSpring=%d camDtRing=%d camShldr=%d camLerp=%d hmProx=%d emoteRst=%d purgedCollNodes=%u lookAt=%d(%u) plLookAt=%d uba=%d(%u) pend=%d actBlendRst=%u animSlotsRst=%u(nzOver=%u,actNzOver=%u,maxOver=%.3f,wT=%u)",
                   wallProbeReset ? 1 : 0, camSpringReset ? 1 : 0,
                   camDtRingReset ? 1 : 0, camShoulderReset ? 1 : 0,
                   camLerpReset ? 1 : 0, hmProxReset ? 1 : 0, emoteReset ? 1 : 0,
                   purgedCollNodes,
                   lookAtReset ? 1 : 0, lookAtJoints,
                   plLookAtCtrlReset ? 1 : 0,
                   ubaReset ? 1 : 0, ubaJoints,
                   pendulumReset ? 1 : 0, actBlendReset,
                   animSlotsReset, animNzOver, animActNzOver,
                   static_cast<double>(animMaxOver), f0WaitTicks_);
    }
    StopPadVibrationViaExeSEH(exeBase_, exeEnd_, true);
    ResetInputPlaybackTrackers();

    // 3. Lock deterministic 60Hz single-thread baseline at Frame 0
    EnsureSingleThreadEnabled(mhMain);
    std::uint64_t wallMs = 0ULL;
    std::uint32_t wallF  = 0U;
    std::uint8_t  fixFr  = 0U;
    float         fpsLim = 60.0f;
    std::uint32_t reqThr = 0U;
    std::uint8_t  pNext  = 0U;
    std::uint8_t  pIdle  = 0U;
    if (ReadMainTimingFieldsSEH(mhMain, wallMs, wallF, fixFr, fpsLim, reqThr, pNext, pIdle)) {
        AlignVirtualClockBases(wallMs, wallF, virtualBaseMs_, virtualBaseWallFrame_);
    } else {
        AlignVirtualClockBases(virtualBaseMs_, virtualBaseWallFrame_, virtualBaseMs_, virtualBaseWallFrame_);
    }
    virtualSimFrames_     = 0ULL;
    virtualClockAnchored_ = true;
    curFrame_.store(0U, std::memory_order_release);
    slowFactor_.store(1U, std::memory_order_release);
    slowCadenceTick_      = 0ULL;
    pausedFromRecording_.store(false, std::memory_order_release);
    pausedFromPlaying_.store(false, std::memory_order_release);
    std::string activeTape;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        activeTape       = tapeName_;
        firstDivergence_ = TasFingerprintDiff{};
        hasFirstDivergence_.store(false, std::memory_order_release);
    }
    recFingerprints_.clear();
    recFpCount_.store(0U, std::memory_order_release);
    recSnaps_.clear();
    hasPrevPlaySnap_     = false;
    hasPrevPlayAnimDiag_ = false;
    hasCurPlayAnimDiag_  = false;
    restartExternalBiq_  = false;
    {
        BetterINQ_Status curBiSt{};
        prevRecBiqRestartStage_ = (betterInq_.IsConnected() && betterInq_.GetStatus(curBiSt))
                                    ? curBiSt.restartStage
                                    : -1;
    }
    const bool        usedEarlyAnchor = restartUseEarlyCtrlAnchor_;
    const char* const anchorTag       = usedEarlyAnchor ? "ctrl" : "post_load";
    std::uint32_t     f0DispState     = 0U;
    (void)ReadNativeLoadingDispStateSEH(exeBase_, exeEnd_, f0DispState);
    const std::int32_t f0QuestTicks   = ReadQuestElapsedTicksQuickSEH(exeBase_, exeEnd_);
    SetRestartStage(RestartStage::None);
    restartInProgress_.store(false, std::memory_order_release);

    // 4. Enter requested post-restart mode
    switch (GetPostRestartAction()) {
        case PostRestartAction::Pause: {
            const bool hasTape = !frames_.empty();
            if (hasTape) {
                ApplyTapeInitialUiState();
            } else {
                // Blank `Restart F0` latches at `anchorTag` so subsequent frame-by-frame authoring saves matching f0_anchor!
                std::lock_guard<std::mutex> lk(stateMx_);
                tapeMeta_.f0Anchor = anchorTag;
            }
            ApplyTurboState(mhMain, false);
            ApplyPauseRegisters(mhMain, true, 0);
            paused_.store(true, std::memory_order_release);
            pausedFromPlaying_.store(hasTape, std::memory_order_release);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
            shmDirty_.store(true, std::memory_order_release);
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Frame-0 Sync Barrier latched (Q%u, PAUSED @ F0, tape=%s, %uF, anchor=%s, dispState=%u, biqRst=%d, qTicks=%d)",
                           restartQuestId_, hasTape ? activeTape.c_str() : "none", frames_.size(),
                           anchorTag, f0DispState, prevRecBiqRestartStage_, f0QuestTicks);
            }
            if (host_ && host_->ChatPrintfAsync) {
                if (hasTape) {
                    host_->ChatPrintfAsync("[tas] Frame-0 latched -> PAUSED @ F0 ('%s', %uF, anchor=%s).",
                                           activeTape.c_str(), frames_.size(), anchorTag);
                } else {
                    host_->ChatPrintfAsync("[tas] Frame-0 Sync Barrier latched (Q%u, PAUSED @ F0, anchor=%s).",
                                           restartQuestId_, anchorTag);
                }
            }
            break;
        }
        case PostRestartAction::Record: {
            frames_.clear();
            frameCount_.store(0U, std::memory_order_release);
            hasUnsavedRecording_.store(false, std::memory_order_release);
            hasUnsavedEdits_.store(false, std::memory_order_release);
            splicedRecording_ = false;
            recSawInQuest_    = true;
            recSawClear_      = false;
            recSawFail_       = false;
            if (restartQuestId_ > 0U) {
                autoRecQuestId_ = restartQuestId_;
            }
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                if (autoRecActive_) {
                    // Clean slate for tas\auto\ saves: never inherit stale manual markers, branch, or rerecords!
                    // Leave manual `tapeName_` untouched.
                    tapeMarkers_.clear();
                    tapeMeta_     = TasTapeMeta{};
                    tapeMeta_.fps = GetTargetFps();
                }
                tapeMeta_.f0Anchor = anchorTag;
                if (restartQuestId_ > 0U) {
                    tapeMeta_.questId = restartQuestId_;
                }
            }
            SaveUserShortcutPageIfNeeded();
            SnapshotInitialUiStateIntoMeta();
            SnapshotLiveRngProfileIntoMeta(/*isFrame0Latch=*/true);
            // Issue 2A (#126/#127): AutoRec rides BetterINQ's own departure (restartRequestedBiqSetId_ == kBiqSetSkip),
            // so pass kBiqSetAuto to capture the live BetterINQ ActiveSet into `[betterinq]` metadata at Frame-0!
            SnapshotBetterInqIntoTapeMetaOnMainThread(
                (restartResolvedBiqSetId_ > 0) ? restartResolvedBiqSetId_
                                               : (autoRecActive_ ? kBiqSetAuto : restartRequestedBiqSetId_));
            ClearPreRestartInputBlockSEH(exeBase_, exeEnd_);
            ApplyTurboState(mhMain, false);
            ApplyPauseRegisters(mhMain, false, 0);
            paused_.store(false, std::memory_order_release);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Recording), std::memory_order_release);
            tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
            shmDirty_.store(true, std::memory_order_release);
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Frame-0 Sync Barrier latched -> %s '%s' @ F0 (Q%u, anchor=%s, dispState=%u, biqRst=%d, qTicks=%d)",
                           autoRecActive_ ? "AUTO-RECORDING" : "RECORDING",
                           autoRecActive_ ? "tas\\auto\\" : activeTape.c_str(), restartQuestId_,
                           anchorTag, f0DispState, prevRecBiqRestartStage_, f0QuestTicks);
            }
            if (host_ && host_->ChatPrintfAsync) {
                if (autoRecActive_) {
                    host_->ChatPrintfAsync("[tas] Auto-Record latched @ F0 (Q%u, anchor=%s).",
                                           restartQuestId_, anchorTag);
                } else {
                    host_->ChatPrintfAsync("[tas] Frame-0 Sync Barrier latched -> RECORDING '%s' @ F0 (anchor=%s).",
                                           activeTape.c_str(), anchorTag);
                }
            }
            break;
        }
        case PostRestartAction::Play: {
            ApplyTapeInitialUiState();
            const bool engageTurbo = postRestartTurbo_;
            const bool hasTgt      = postRestartHasFfTarget_;
            const std::uint32_t tgtFrame = postRestartFfTargetFrame_;
            postRestartTurbo_         = false;
            postRestartHasFfTarget_   = false;
            postRestartFfTargetFrame_ = 0xFFFFFFFFU;
            if (hasTgt && tgtFrame == 0U) {
                // Frame-0 marker target reached immediately at Frame 0 (P2-1)
                ApplyTurboState(mhMain, false);
                ApplyPauseRegisters(mhMain, true, 0);
                paused_.store(true, std::memory_order_release);
                pausedFromPlaying_.store(!frames_.empty(), std::memory_order_release);
                hasFfTarget_.store(false, std::memory_order_release);
                ffTargetFrame_.store(0U, std::memory_order_release);
                mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Frame-0 Sync Barrier latched -> auto-paused at F0 marker target ('%s', %uF, Q%u)",
                               activeTape.c_str(), frames_.size(), restartQuestId_);
                }
                if (host_ && host_->ChatPrintfAsync) {
                    host_->ChatPrintfAsync("[tas] Frame-0 latched -> auto-paused at Frame 0 ('%s', %uF).",
                                           activeTape.c_str(), frames_.size());
                }
                break;
            }
            ApplyPauseRegisters(mhMain, false, 0);
            paused_.store(false, std::memory_order_release);
            hasFfTarget_.store(hasTgt, std::memory_order_release);
            ffTargetFrame_.store(hasTgt ? tgtFrame : 0U, std::memory_order_release);
            // Engage Turbo Tier-1 ONLY AFTER Frame-0 latches (#129)
            ApplyTurboState(mhMain, engageTurbo);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Playing), std::memory_order_release);
            if (host_ && host_->Log) {
                if (engageTurbo) {
                    host_->Log(selfId_,
                               "[tas] Frame-0 Sync Barrier latched -> PLAYING '%s' (%uF, Q%u, Turbo Tier-1 tgt=%s%u, anchor=%s, dispState=%u, qTicks=%d)",
                               activeTape.c_str(), frames_.size(), restartQuestId_,
                               hasTgt ? "F" : "full/", hasTgt ? tgtFrame : 0U,
                               anchorTag, f0DispState, f0QuestTicks);
                } else if (hasTgt) {
                    host_->Log(selfId_,
                               "[tas] Frame-0 Sync Barrier latched -> PLAYING '%s' (%uF, Q%u, 1x -> F%u, anchor=%s, dispState=%u, qTicks=%d)",
                               activeTape.c_str(), frames_.size(), restartQuestId_, tgtFrame,
                               anchorTag, f0DispState, f0QuestTicks);
                } else {
                    host_->Log(selfId_,
                               "[tas] Frame-0 Sync Barrier latched -> PLAYING '%s' (%uF, Q%u, anchor=%s, dispState=%u, qTicks=%d)",
                               activeTape.c_str(), frames_.size(), restartQuestId_,
                               anchorTag, f0DispState, f0QuestTicks);
                }
            }
            if (host_ && host_->ChatPrintfAsync) {
                if (engageTurbo && hasTgt) {
                    host_->ChatPrintfAsync(
                        "[tas] Frame-0 latched -> PLAYING '%s' (%uF, Turbo Tier-1 -> F%u).",
                        activeTape.c_str(), frames_.size(), tgtFrame);
                } else if (engageTurbo) {
                    host_->ChatPrintfAsync(
                        "[tas] Frame-0 latched -> PLAYING '%s' (%uF, Turbo Tier-1 full tape).",
                        activeTape.c_str(), frames_.size());
                } else if (hasTgt) {
                    host_->ChatPrintfAsync(
                        "[tas] Frame-0 latched -> PLAYING '%s' (%uF, 1x -> F%u).",
                        activeTape.c_str(), frames_.size(), tgtFrame);
                } else {
                    host_->ChatPrintfAsync("[tas] Frame-0 Sync Barrier latched -> PLAYING '%s' (%uF).",
                                           activeTape.c_str(), frames_.size());
                }
            }
            break;
        }
        case PostRestartAction::Verify10: {
            ApplyTapeInitialUiState();
            verify10CurStream_.clear();
            verify10CurSnaps_.clear();
            verify10CurAnimDiags_.clear();
            verify10CurF0PreAnimDiag_ = f0PreAnimDiag_;
            verify10CurHasAnchorA_ = false;
            verify10CurHasArena_   = false;
            verify10CurArenaFrame_ = 0xFFFFFFFFU;
            ApplyPauseRegisters(mhMain, false, 0);
            paused_.store(false, std::memory_order_release);
            // Engage Turbo ONLY AFTER Frame-0 latches & start wall-clock timer (#129)
            const std::uint32_t curTrial = verify10Trial_.load(std::memory_order_acquire);
            const bool useTurbo    = ShouldUseTurboForVerifyTrial(curTrial);
            verify10TrialUsedTurbo_ = useTurbo;
            verify10TrialFfMode_    = GetFfMode();
            verify10TrialSkipBase_  = renderSkipCtrl_.SkippedFrameCount();
            verify10TrialStartMs_   = ::GetTickCount64();
            ApplyTurboState(mhMain, useTurbo);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Verify10), std::memory_order_release);
            if (host_ && host_->Log) {
                const char* mTag = useTurbo
                    ? ((verify10TrialFfMode_ == TasFfMode::RenderSkip) ? "TURBO_SKIP" : "TURBO_RENDER")
                    : "1x";
                host_->Log(selfId_, "[tas] verify10 trial %u/%u Frame-0 latched (Q%u, mode=%s, anchor=%s, dispState=%u, qTicks=%d)",
                           curTrial + 1U, verify10TotalTrials_.load(std::memory_order_acquire),
                           restartQuestId_, mTag,
                           anchorTag, f0DispState, f0QuestTicks);
            }
            break;
        }
        case PostRestartAction::AutoVerifyWarmup: {
            // Hub warm-up quest entry complete (opening CG auto-skipped, hunter controllable inside Q<qid>):
            // immediately launch full N-trial verify so ALL 1..N trials share the identical in-quest QuickReset path (#189)!
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Auto-verify warmup quest entry complete (Q%u) -> launching %u-trial verify...",
                           autoVerifyWarmupQuestId_, autoVerifyWarmupTrials_);
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync(
                    "[tas] Auto-verify warmup quest entry complete (Q%u) -> launching %u-trial verify...",
                    autoVerifyWarmupQuestId_, autoVerifyWarmupTrials_);
            }
            StartVerify10OnMainThread(mhMain, autoVerifyWarmupQuestId_,
                                      autoVerifyWarmupTrials_, autoVerifyWarmupFfMode_);
            break;
        }
    }
}

void TasEngine::StartVerify10OnMainThread(std::uintptr_t mhMain,
                                          std::uint32_t questId,
                                          std::uint32_t trialCount,
                                          VerifyFfMode ffMode,
                                          std::int32_t biqSetId,
                                          std::uint32_t maxFramesOverride) noexcept {
    const std::uint32_t clampedTrials = (trialCount >= 2U && trialCount <= 100U) ? trialCount : 10U;
    verify10Active_.store(true, std::memory_order_release);
    verify10Trial_.store(0U, std::memory_order_release);
    verify10TotalTrials_.store(clampedTrials, std::memory_order_release);
    verify10Passed_.store(0U, std::memory_order_release);
    verify10FfMode_           = ffMode;
    verify10TrialUsedTurbo_   = false;
    verify10TrialStartMs_     = 0ULL;
    postRestartTurbo_         = false;
    postRestartHasFfTarget_   = false;
    postRestartFfTargetFrame_ = 0xFFFFFFFFU;
    paused_.store(false, std::memory_order_release);
    pausedFromRecording_.store(false, std::memory_order_release);
    pausedFromPlaying_.store(false, std::memory_order_release);
    slowFactor_.store(1U, std::memory_order_release);
    slowCadenceTick_          = 0ULL;
    warnedNativeChatOpen_     = false;
    verify10HasRef_           = false;
    verify10HasRefArena_      = false;
    verify10RefArenaFrame_    = 0xFFFFFFFFU;
    verify10CurArenaFrame_    = 0xFFFFFFFFU;
    verify10RefStream_.clear();
    verify10CurStream_.clear();
    verify10RefSnaps_.clear();
    verify10CurSnaps_.clear();
    f0PreAnimDiag_                 = TasAnimDiag{};
    prevPlayAnimDiag_              = TasAnimDiag{};
    curPlayAnimDiag_               = TasAnimDiag{};
    verify10RefF0PreAnimDiag_      = TasAnimDiag{};
    verify10CurF0PreAnimDiag_      = TasAnimDiag{};
    verify10RefAnimDiags_.clear();
    verify10CurAnimDiags_.clear();
    hasF0PreAnimDiag_              = false;
    hasPrevPlayAnimDiag_           = false;
    hasCurPlayAnimDiag_            = false;
    waitingControlPlTicks_         = 0U;
    f0DispState_                   = 0U;
    f0QuestTicks_                  = 0;
    f0WaitTicks_                   = 0U;
    verify10ReportLines_.clear();
    verify10ArenaFrame_       = 0xFFFFFFFFU;
    std::string activeTape;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        activeTape = tapeName_;
        for (const auto& mk : tapeMarkers_) {
            if (mk.name == "arena_land" || mk.name == "arena") {
                verify10ArenaFrame_ = mk.frame;
                break;
            }
        }
    }
    const std::uint32_t fullLen  = !frames_.empty() ? frames_.size() : kDefaultVerify10Frames;
    verify10TargetFrames_        = (maxFramesOverride > 0U && maxFramesOverride < fullLen) ? maxFramesOverride : fullLen;
    verify10RefFpCheckActive_    = false;
    verify10RefFpDiffFound_      = false;
    verify10RefFpMatchedFrames_  = 0U;
    verify10RefFpTotalFrames_    = (verify10TargetFrames_ < frames_.size()) ? verify10TargetFrames_ : frames_.size();
    verify10RefFpFirstDiffFrame_ = 0U;
    verify10RefFpStatus_         = RefFpStatus::None;
    try {
        if (frames_.empty() || refFingerprints_.empty()) {
            verify10RefFpDetail_ = "not_loaded";
        } else if (refFingerprints_.size() != frames_.size()) {
            char szBuf[96]{};
            std::snprintf(szBuf, sizeof(szBuf), "size_mismatch(fp=%zu, tape=%u)",
                          refFingerprints_.size(), frames_.size());
            verify10RefFpDetail_ = szBuf;
        } else {
            verify10RefFpCheckActive_ = true;
            verify10RefFpDetail_      = "pending_trial1";
        }
    } catch (...) {
    }
    BeginRestartSequence(questId, PostRestartAction::Verify10, biqSetId);
    hasActiveInjectFrame_.store(false, std::memory_order_release);
    ApplyTurboState(mhMain, false);
    ApplyPauseRegisters(mhMain, false, 0);
    EnsureRngTakeoverEnabled(true);
    if (frames_.empty()) {
        SaveUserShortcutPageIfNeeded();
        SnapshotInitialUiStateIntoMeta();
    }
    mode_.store(static_cast<std::uint8_t>(EngineMode::Verify10), std::memory_order_release);
    const TasInputCoverageStats cov = ComputeInputCoverageStats(frames_);
    const char* rngStr = HostSupportsEngineMode(host_) ? RngModeName(host_->GetEngineMode()) : "N/A";
    if (host_ && host_->ChatPrintfAsync) {
        host_->ChatPrintfAsync(
            "[tas] verify started: %u restarts on Q%u (%uF/trial, %s, ff=%s, rng=%s | pad=%u cmd=%u kbm=%u hotbar=%u mouse=%u cam=%u)...",
            clampedTrials, restartQuestId_, verify10TargetFrames_,
            frames_.empty() ? "neutral Camp" : activeTape.c_str(),
            VerifyFfModeName(verify10FfMode_),
            rngStr, cov.padFrames, cov.cmdFrames, cov.kbmFullFrames,
            cov.hotbarFrames, cov.mouseFrames, cov.camFrames);
    }
    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] verify started: %u restarts on Q%u (%uF/trial, tape='%s', ff=%s, rng=%s | pad=%u cmd=%u kbm=%u hotbar=%u mouse=%u cam=%u)",
                   clampedTrials, restartQuestId_, verify10TargetFrames_,
                   frames_.empty() ? "neutral" : activeTape.c_str(),
                   VerifyFfModeName(verify10FfMode_),
                   rngStr, cov.padFrames, cov.cmdFrames, cov.kbmFullFrames,
                   cov.hotbarFrames, cov.mouseFrames, cov.camFrames);
    }
}

void TasEngine::AbortRestartOnMainThread(std::uintptr_t mhMain,
                                         const char* abortStatusTag,
                                         const char* reasonDetail) noexcept {
    const bool wasVerify = verify10Active_.load(std::memory_order_acquire);
    const bool wasWarmup = (GetPostRestartAction() == PostRestartAction::AutoVerifyWarmup);
    autoRecActive_ = false;
    autoRecActiveAtomic_.store(false, std::memory_order_release);
    restartExternalBiq_     = false;
    prevRecBiqRestartStage_ = 0;
    extBiqHubIdleSinceMs_   = 0ULL;
    questMismatchSinceMs_   = 0ULL;
    SetRestartStage(RestartStage::None);
    verify10Active_.store(false, std::memory_order_release);
    if (wasVerify || wasWarmup) {
        std::string statusTag;
        try {
            const char* rawTag = abortStatusTag ? abortStatusTag : "ABORTED_RESTART";
            if (wasWarmup && !wasVerify) {
                const char* suffix = (std::strncmp(rawTag, "ABORTED_", 8U) == 0) ? (rawTag + 8U) : rawTag;
                statusTag = std::string("ABORTED_WARMUP_") + suffix;
                verify10ReportLines_.push_back(
                    std::string("[abort] Warmup quest entry failed: ") + (reasonDetail ? reasonDetail : "restart aborted"));
            } else {
                statusTag = rawTag;
                verify10ReportLines_.push_back(
                    std::string("[abort] ") + (reasonDetail ? reasonDetail : "restart aborted"));
            }
        } catch (...) {
        }
        WriteVerify10ReportFile(false, statusTag.empty() ? "ABORTED_RESTART" : statusTag.c_str());
    }
    RestoreAllEngineOverrides(mhMain);
    mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
    if (wasVerify || wasWarmup) {
        TriggerAutoVerifyExitIfArmed(mhMain, false,
                                     (wasWarmup && !wasVerify)
                                         ? "ABORTED_WARMUP"
                                         : (abortStatusTag ? abortStatusTag : "ABORTED_RESTART"));
    }
}

bool TasEngine::ComputeRestartEarlyCtrlAnchor(PostRestartAction postAction) const noexcept {
    switch (postAction) {
        case PostRestartAction::Record:
            return true; // All new recordings latch on the true first controllable frame (`f0_anchor = "ctrl"`).
        case PostRestartAction::AutoVerifyWarmup:
            return false; // Warmup settles cleanly past fade-out before launching verify trials.
        case PostRestartAction::Play: {
            std::lock_guard<std::mutex> lk(stateMx_);
            return IsEarlyCtrlF0Anchor(tapeMeta_.f0Anchor);
        }
        case PostRestartAction::Pause:
        case PostRestartAction::Verify10: {
            if (frames_.empty()) {
                return true; // Blank `Restart F0` / neutral verify uses early controllable F0.
            }
            std::lock_guard<std::mutex> lk(stateMx_);
            return IsEarlyCtrlF0Anchor(tapeMeta_.f0Anchor);
        }
    }
    return false;
}

void TasEngine::BeginRestartSequence(std::uint32_t questId,
                                     PostRestartAction postAction,
                                     std::int32_t biqSetId) noexcept {
    SetKernelAutoReseedSuppressed(true);
    restartRecAutoReseedRolled_ = false;
    restartQuestId_            = (questId > 0U) ? questId : addr::kQuestIdFatalis;
    restartRequestedBiqSetId_   = biqSetId;
    restartResolvedBiqSetId_    = kBiqSetSkip;
    try { restartResolvedBiqSetName_.clear(); } catch (...) {}
    restartLoadoutPrepared_     = false;
    restartHubPouchRefillOnly_  = false;
    restartHubRefillItemStore_  = 0;
    restartHubRefillFood_       = 0;
    restartHubRefillLinkRadial_ = false;
    restartExternalBiq_         = false;
    sawHubReturnLeave_         = false;
    prevRecBiqRestartStage_    = 0;
    hubLoadoutSettleStartMs_   = 0ULL;
    extBiqHubIdleSinceMs_      = 0ULL;
    questMismatchSinceMs_      = 0ULL;
    restartUseEarlyCtrlAnchor_ = ComputeRestartEarlyCtrlAnchor(postAction);
    SetPostRestartAction(postAction);
    SetRestartStage(RestartStage::IssueRequest);
    restartInProgress_.store(true, std::memory_order_release);
    lastAutoSkipPulseTick_     = 0ULL;
    lastAutoSkipLogPath_       = 0;
    restartStartMs_            = ::GetTickCount64();
    restartInactiveMs_         = 0ULL;
    restartReqId_              = 0ULL;
    restartCmdIssuedMs_        = 0ULL;
    restartNextRetryMs_        = 0ULL;
    restartCmdResult_          = BETTERINQ_PENDING;
    restartRetryCount_         = 0U;
    restartAbortRetryCount_    = 0U;
    restartCmdDone_            = false;
    preRestartInQuest_         = false;
    restartWaitLogged_         = false;
    restartStage1NudgeSent_    = false;
    sawRestartActive_          = false;
    sawRestartLeave_           = false;
    sawLoadingAfterLeave_      = false;
    sawLoadingFallToZero_      = false;
    sawSolidLoadingAfterLeave_ = false;
    sawSolidLoadingExit_       = false;
    prevCmdAllowed_            = false;
    warnedNativeChatOpen_      = false;
}

void TasEngine::ObserveBiqStatus(const BetterINQ_Status& st) noexcept {
    if (st.activeSet > 0) {
        lastObservedBiqActiveSet_ = st.activeSet;
        if (biqSawPatchedNone_) {
            biqActiveSetPatchedToNone_ = false;
            biqSawPatchedNone_         = false;
        }
    } else if (biqActiveSetPatchedToNone_) {
        biqSawPatchedNone_ = true;
    }
}

std::int32_t TasEngine::EffectiveBiqActiveSet(const BetterINQ_Status& st) const noexcept {
    if (st.activeSet > 0) {
        return st.activeSet;
    }
    if (biqActiveSetPatchedToNone_ && lastObservedBiqActiveSet_ > 0) {
        return lastObservedBiqActiveSet_;
    }
    return -1;
}

std::int32_t TasEngine::ResolveTargetBiqSetIdOnMainThread(PostRestartAction postAct,
                                                          std::int32_t reqSetId,
                                                          const BetterINQ_Status& st,
                                                          std::string* outResolvedName,
                                                          std::string* outFailReason) noexcept {
    if (outResolvedName) { try { outResolvedName->clear(); } catch (...) {} }
    if (outFailReason)   { try { outFailReason->clear(); } catch (...) {} }

    if (reqSetId == kBiqSetSkip) {
        return kBiqSetSkip;
    }

    try {
        if (reqSetId > 0) {
            std::vector<BetterINQ_SetInfo> sets;
            if (betterInq_.ListSets(sets)) {
                for (const auto& s : sets) {
                    if (s.id == reqSetId) {
                        if (outResolvedName) *outResolvedName = s.nameUtf8;
                        return s.id;
                    }
                }
                if (outFailReason) {
                    char buf[160]{};
                    std::snprintf(buf, sizeof(buf),
                                  "BetterINQ set #%d not found in local configuration", reqSetId);
                    *outFailReason = buf;
                }
                return kBiqResolveError;
            }
            // Minimal mock or ListSets unavailable: pass explicit ID through to RequestQueueSet.
            return reqSetId;
        }

        // kBiqSetAuto (-2)
        if (postAct == PostRestartAction::Record) {
            const std::int32_t effActive = EffectiveBiqActiveSet(st);
            if (effActive <= 0) {
                return kBiqSetSkip;
            }
            std::vector<BetterINQ_SetInfo> sets;
            if (betterInq_.ListSets(sets)) {
                for (const auto& s : sets) {
                    if (s.id == effActive) {
                        if (outResolvedName) *outResolvedName = s.nameUtf8;
                        return s.id;
                    }
                }
                return kBiqSetSkip;
            }
            return effActive;
        }

        // Play / Verify10 / Pause / AutoVerifyWarmup: match tape's [betterinq] loadout safely.
        std::int32_t tapeSetId = -1;
        std::string  tapeSetName;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            tapeSetId   = tapeMeta_.biqSetId;
            tapeSetName = tapeMeta_.biqSetName;
        }
        if (tapeSetId <= 0) {
            return kBiqSetSkip;
        }

        std::vector<BetterINQ_SetInfo> sets;
        if (!betterInq_.ListSets(sets)) {
            return kBiqSetSkip;
        }

        // 1. Exact ID match (and matching name when tape recorded a name)
        for (const auto& s : sets) {
            if (s.id == tapeSetId && (tapeSetName.empty() || tapeSetName == s.nameUtf8)) {
                if (outResolvedName) *outResolvedName = s.nameUtf8;
                return s.id;
            }
        }

        // 2. Unique local name match (allows cross-user / re-numbered sets with identical name)
        if (!tapeSetName.empty()) {
            std::int32_t nameMatchId = -1;
            int          nameMatchCnt = 0;
            for (const auto& s : sets) {
                if (tapeSetName == s.nameUtf8) {
                    nameMatchId = s.id;
                    ++nameMatchCnt;
                }
            }
            if (nameMatchCnt == 1 && nameMatchId > 0) {
                if (outResolvedName) *outResolvedName = tapeSetName;
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Tape BetterINQ set #%d ('%s') remapped by unique name -> local set #%d",
                               tapeSetId, tapeSetName.c_str(), nameMatchId);
                }
                return nameMatchId;
            }
        }

        // 3. Cross-user mismatch: NEVER silently equip a different player's slot!
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] WARNING: Tape BetterINQ set #%d ('%s') does not match local BetterINQ sets — skipping auto-apply (select your local loadout in Studio).",
                       tapeSetId, tapeSetName.c_str());
        }
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync(
                "[tas] Tape loadout #%d ('%s') not matched locally -> keeping current gear (-1). Pick your BetterINQ loadout in Studio.",
                tapeSetId, tapeSetName.c_str());
        }
        return kBiqSetSkip;
    } catch (...) {
        return kBiqSetSkip;
    }
}

void TasEngine::SnapshotBetterInqIntoTapeMetaOnMainThread(std::int32_t preferredSetId) noexcept {
    try {
        if (preferredSetId == kBiqSetSkip) {
            std::lock_guard<std::mutex> lk(stateMx_);
            tapeMeta_.biqSetId     = -1;
            tapeMeta_.biqSetName.clear();
            tapeMeta_.biqEquip     = 0;
            tapeMeta_.biqItemStore = 0;
            tapeMeta_.biqFoodId    = -1;
            tapeMeta_.biqFoodName.clear();
            shmDirty_.store(true, std::memory_order_release);
            return;
        }

        if (!betterInq_.IsConnected()) {
            (void)betterInq_.EnsureConnected();
        }
        if (!betterInq_.IsConnected()) {
            return;
        }

        BetterINQ_Status st{};
        const bool gotSt = betterInq_.GetStatus(st);
        if (gotSt) {
            ObserveBiqStatus(st);
        }
        const std::int32_t effActive = gotSt ? EffectiveBiqActiveSet(st) : -1;
        std::int32_t effSetId = preferredSetId;
        if (effSetId <= 0) {
            if (lastAppliedBiqSetId_ > 0) {
                effSetId = lastAppliedBiqSetId_;
            } else if (effActive > 0) {
                effSetId = effActive;
            } else {
                effSetId = -1;
            }
        }

        std::string  setName;
        std::int32_t equipIdx  = 0;
        std::int32_t itemStore = 0;
        std::int32_t foodId    = gotSt ? st.food : -1;
        std::string  foodName;

        std::vector<BetterINQ_SetInfo> sets;
        if (effSetId > 0 && betterInq_.ListSets(sets)) {
            bool found = false;
            for (const auto& s : sets) {
                if (s.id == effSetId) {
                    setName   = s.nameUtf8;
                    equipIdx  = s.equip;
                    itemStore = s.itemStore;
                    if (s.food >= 0) {
                        foodId = s.food;
                    }
                    found = true;
                    break;
                }
            }
            if (!found && preferredSetId <= 0) {
                effSetId = -1;
            }
        }

        if (foodId >= 0) {
            std::vector<BetterINQ_FoodInfo> foods;
            if (betterInq_.ListFoods(foods)) {
                for (const auto& f : foods) {
                    if (f.id == foodId) {
                        foodName = f.nameUtf8;
                        break;
                    }
                }
            }
        }

        {
            std::lock_guard<std::mutex> lk(stateMx_);
            tapeMeta_.biqSetId     = (effSetId > 0) ? effSetId : -1;
            tapeMeta_.biqSetName   = (effSetId > 0) ? setName : std::string();
            tapeMeta_.biqEquip     = (effSetId > 0) ? equipIdx : 0;
            tapeMeta_.biqItemStore = (effSetId > 0) ? itemStore : 0;
            tapeMeta_.biqFoodId    = foodId;
            tapeMeta_.biqFoodName  = foodName;
        }
        shmDirty_.store(true, std::memory_order_release);

        if (effSetId > 0 && host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Recorded [betterinq] loadout: set=#%d ('%s') equip=%d item_store=%d food=%d ('%s')",
                       effSetId, setName.c_str(), equipIdx, itemStore, foodId, foodName.c_str());
        }
    } catch (...) {
    }
}

void TasEngine::PollRestartWorldState(bool& outInQuest,
                                      std::uint32_t& outQuestId,
                                      std::uintptr_t& outCurPl) const noexcept {
    outInQuest = false;
    outQuestId = 0U;
    outCurPl   = FindMainPlayerSEH(exeBase_, exeEnd_);

    MhwWorldState ws{};
    if (MhwWorld_TryGetState(host_, &ws)) {
        outInQuest = (ws.inQuest != 0U);
        outQuestId = ws.questId;
        if (!outCurPl && ws.localPlayerPtr) outCurPl = ws.localPlayerPtr;
    } else {
        mhw1523::WorldStateSnapshot directWs{};
        if (mhw1523::ReadWorldStateSEH(exeBase_, directWs)) {
            outInQuest = directWs.inQuest;
            outQuestId = directWs.questId;
            if (!outCurPl && directWs.localPlayerPtr) outCurPl = directWs.localPlayerPtr;
        }
    }
}

void TasEngine::CheckExternalBetterInqRestartDuringRecord(std::uintptr_t mhMain) noexcept {
    if (GetRestartStage() != RestartStage::None) return;
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    const bool isRecOrPausedRec =
        (curM == EngineMode::Recording) ||
        (curM == EngineMode::Paused && pausedFromRecording_.load(std::memory_order_acquire));
    if (!isRecOrPausedRec) {
        prevRecBiqRestartStage_ = -1;
        return;
    }

    if (!betterInq_.IsConnected()) {
        prevRecBiqRestartStage_ = -1;
        return;
    }

    BetterINQ_Status biSt{};
    if (!betterInq_.GetStatus(biSt)) {
        return;
    }

    const std::int32_t prevStage = prevRecBiqRestartStage_;
    prevRecBiqRestartStage_      = biSt.restartStage;
    if (prevStage < 0 || biSt.restartStage <= 0 || prevStage != 0) {
        return;
    }

    // External Better-IN-Q restart/reset triggered while Recording / PAUSED [REC]:
    // Runs BEFORE `FinalizePreviousActiveSimTick()` so any in-flight tick during which Better-IN-Q
    // began tearing down `sQuest` (mutating quest timer / state on the reset-hotkey frame!) is
    // cleanly discarded rather than committed as a contaminated tail frame/fingerprint.
    // Stop capturing new frames immediately (no junk frames during reset transition),
    // unfreeze sMain, lock pre-F0 input isolation & RNG, and ride Better-IN-Q's active
    // transition through WaitingLeave -> WaitingControl:
    //   - QuickRestart -> re-enters quest -> ExecuteFrame0SyncBarrier discards failed run & starts fresh Recording @ F0!
    //   - Reset-Only to Hub -> settles idle in Hub -> auto-saves recorded tape (.mtas + .fp.bin) & stops to IDLE!
    // Therefore keep `frames_`, `recFingerprints_`, `hasUnsavedRecording_`, and `splicedRecording_` intact here!
    const bool          droppedInFlightRec = (lastTickWasActiveSim_ && lastTickWasRecording_);
    const std::uint32_t droppedFrameIdx    = lastActiveFrame_;
    if (droppedInFlightRec) {
        lastTickWasActiveSim_ = false;
        lastTickWasRecording_ = false;
        lastTickWasPlaying_   = false;
        lastTickWasLatchStep_ = false;
        recTickFrame_         = TasFrame{};
    }
    CancelCondStepInternal();
    bool           inQuestNow = false;
    std::uint32_t  questIdNow = 0U;
    std::uintptr_t curPlNow   = 0U;
    PollRestartWorldState(inQuestNow, questIdNow, curPlNow);

    std::uint32_t targetQid = addr::kQuestIdFatalis;
    if (biSt.questId > 0) {
        targetQid = static_cast<std::uint32_t>(biSt.questId);
    } else if (inQuestNow && questIdNow > 0U) {
        targetQid = questIdNow;
    } else if (biSt.enteredQuest > 0) {
        targetQid = static_cast<std::uint32_t>(biSt.enteredQuest);
    } else if (restartQuestId_ > 0U) {
        targetQid = restartQuestId_;
    }

    ObserveBiqStatus(biSt);
    const std::int32_t extEffActive = EffectiveBiqActiveSet(biSt);
    std::int32_t effSetId = kBiqSetAuto;
    if (biSt.activeSet > 0) {
        effSetId = biSt.activeSet;
    } else if (lastAppliedBiqSetId_ > 0) {
        effSetId = lastAppliedBiqSetId_;
    } else if (extEffActive > 0) {
        effSetId = extEffActive;
    }

    // Check multiplayer before setting up next restart (#69)
    if (CheckMultiplayerQuestNow(inQuestNow)) {
        autoRecActive_ = false;
        autoRecActiveAtomic_.store(false, std::memory_order_release);
        autoRecMultiWarned_ = true;
        hasUnsavedRecording_.store(false, std::memory_order_release);
        recSawInQuest_ = false;
        recSawClear_   = false;
        recSawFail_    = false;
        RestoreAllEngineOverrides(mhMain);
        mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
        shmDirty_.store(true, std::memory_order_release);
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Multiplayer detected during BetterINQ reset — TAS recording stopped (solo only).");
        }
        if (host_ && host_->ChatPrintAsync) {
            host_->ChatPrintAsync("[tas] Multiplayer detected — TAS recording stopped (solo only).");
        }
        return;
    }

    // Unified Quest-Completion Auto-Save & AutoRec Reset Save (#65, #67):
    //   - AutoRec: ALWAYS save outgoing run to `tas\auto\` FIRST using its latched F0 MasterSeed,
    //     clear frames (so Hub Reset-Only won't double-save into manual `tapeName_`), then roll next
    //     fresh random seed BEFORE the incoming quest loads!
    //   - Manual Record (incl. TakeOverRecord / splicedRecording_): if `recSawClear_` was latched,
    //     auto-save cleanly with backup FIRST before restarting for the next attempt!
    if (autoRecActive_) {
        if (!frames_.empty()) {
            (void)SaveAutoRecTapeOnMainThread("reset");
        }
        frames_.clear();
        frameCount_.store(0U, std::memory_order_release);
        curFrame_.store(0U, std::memory_order_release);
        recFingerprints_.clear();
        recFpCount_.store(0U, std::memory_order_release);
        recSnaps_.clear();
        hasUnsavedRecording_.store(false, std::memory_order_release);
        hasUnsavedEdits_.store(false, std::memory_order_release);
        splicedRecording_ = false;
        recSawInQuest_    = false;
        recSawClear_      = false;
        recSawFail_       = false;
    } else if (recSawClear_ && !frames_.empty()) {
        const std::uint32_t clearedF = frames_.size();
        AutoSaveRecordedTapeOnMainThread("quest_clear_reset", /*forceSave=*/true);
        if (host_ && host_->ChatPrintfAsync) {
            std::string savedNm;
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                savedNm = tapeName_;
            }
            host_->ChatPrintfAsync("[tas] Quest cleared -> auto-saved '%s' (%uF) before reset.",
                                   savedNm.c_str(), clearedF);
        }
        frames_.clear();
        frameCount_.store(0U, std::memory_order_release);
        curFrame_.store(0U, std::memory_order_release);
        recFingerprints_.clear();
        recFpCount_.store(0U, std::memory_order_release);
        recSnaps_.clear();
        hasUnsavedRecording_.store(false, std::memory_order_release);
        hasUnsavedEdits_.store(false, std::memory_order_release);
        splicedRecording_ = false;
        recSawInQuest_    = false;
        recSawClear_      = false;
        recSawFail_       = false;
    }

    hasActiveInjectFrame_.store(false, std::memory_order_release);
    pendingAutoPause_ = false;
    paused_.store(false, std::memory_order_release);
    pausedFromRecording_.store(false, std::memory_order_release);
    pausedFromPlaying_.store(false, std::memory_order_release);
    hasFfTarget_.store(false, std::memory_order_release);
    ffTargetFrame_.store(0U, std::memory_order_release);
    slowFactor_.store(1U, std::memory_order_release);
    slowCadenceTick_ = 0ULL;
    ApplyTurboState(mhMain, false);
    ApplyPauseRegisters(mhMain, false, 0);
    EnsureSingleThreadEnabled(mhMain);
    EnsureRngTakeoverEnabled(true);

    BeginRestartSequence(targetQid, PostRestartAction::Record, effSetId);
    // Freeze the outgoing recording's live MasterSeed before rolling a new seed for the incoming
    // quest restart (so Reset-Only to Hub auto-save preserves the finished run's exact MasterSeed!).
    if (!frames_.empty() && !rngProfileCapturedAtF0_) {
        SnapshotLiveRngProfileIntoMeta(/*isFrame0Latch=*/true);
    }
    if (autoRecActive_) {
        (void)RollAutoRecRandomSeedOnMainThread("autorec_reset");
    } else {
        (void)RollRandomMasterSeedIfAutoReseedEnabledOnMainThread("ext_biq_restart");
    }
    restartRecAutoReseedRolled_ = true;
    restartExternalBiq_      = true;
    restartLoadoutPrepared_  = true;
    restartResolvedBiqSetId_ = (effSetId > 0) ? effSetId : kBiqSetSkip;
    restartCmdDone_          = true;
    restartCmdIssuedMs_      = ::GetTickCount64();
    restartCmdResult_        = BETTERINQ_OK;
    sawRestartActive_       = true;
    preRestartInQuest_      = inQuestNow || (biSt.stage == 2U);
    preRestartPlayerPtr_    = curPlNow;
    preRestartLeaveSeq_     = worldLeaveEvents_.load(std::memory_order_acquire);
    preRestartEnterSeq_     = worldEnterEvents_.load(std::memory_order_acquire);
    SetRestartStage(RestartStage::WaitingLeave);
    mode_.store(static_cast<std::uint8_t>(EngineMode::Restarting), std::memory_order_release);
    tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);

    std::string activeTape;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        activeTape = tapeName_;
    }
    if (host_ && host_->Log) {
        if (droppedInFlightRec) {
            host_->Log(selfId_,
                       "[tas] Detected external BetterINQ restart during %s (biqStage=%d, Q%u, preInQ=%d, set=%d, dropped reset-tick F%u, clean=%uF) -> WaitingLeave @ F0",
                       autoRecActive_ ? "AutoRec" : "recording",
                       biSt.restartStage, targetQid, preRestartInQuest_ ? 1 : 0, effSetId,
                       droppedFrameIdx, frames_.size());
        } else {
            host_->Log(selfId_,
                       "[tas] Detected external BetterINQ restart during %s (biqStage=%d, Q%u, preInQ=%d, set=%d) -> WaitingLeave @ F0",
                       autoRecActive_ ? "AutoRec" : "recording",
                       biSt.restartStage, targetQid, preRestartInQuest_ ? 1 : 0, effSetId);
        }
    }
    if (host_ && host_->ChatPrintfAsync) {
        if (autoRecActive_) {
            host_->ChatPrintfAsync("[tas] BetterINQ reset -> Auto-Record ready for next hunt @ F0.");
        } else {
            host_->ChatPrintfAsync("[tas] BetterINQ restart detected -> will restart recording '%s' @ F0.",
                                   activeTape.c_str());
        }
    }
}

void TasEngine::StepRecordingLifecycleOnMainThread(std::uintptr_t mhMain) noexcept {
    if (GetRestartStage() != RestartStage::None) return;
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    const bool isRecOrPausedRec =
        (curM == EngineMode::Recording) ||
        (curM == EngineMode::Paused && pausedFromRecording_.load(std::memory_order_acquire));
    if (!isRecOrPausedRec) return;

    bool inQuest = false;
    std::uint32_t qid = 0U;
    std::uintptr_t curPl = 0U;
    PollRestartWorldState(inQuest, qid, curPl);

    // 1. Mid-recording Multiplayer Guard (#69): if a 2nd player joins (or SOS/guest detected),
    //    IMMEDIATELY stop recording, restore ALL native overrides (MT, FPS, OBSERVE, MasterSeed,
    //    AutoReseed unsuppressed), and NEVER pollute `tas\auto\` or overwrite disk `.mtas`!
    std::uint32_t mpMembers = 0U;
    bool mpGuest = false;
    char mpDiagRec[160]{};
    if (CheckMultiplayerQuestNow(inQuest, &mpMembers, &mpGuest, /*allowPlayerUnitScan=*/true,
                                 mpDiagRec, sizeof(mpDiagRec))) {
        const bool wasAuto = autoRecActive_;
        lastTickWasActiveSim_ = false;
        lastTickWasRecording_ = false;
        lastTickWasPlaying_   = false;
        lastTickWasLatchStep_ = false;
        recTickFrame_         = TasFrame{};
        CancelCondStepInternal();
        if (wasAuto) {
            FlushActiveAutoRecOnMainThread("stop", /*saveFrames=*/false);
        } else {
            hasUnsavedRecording_.store(false, std::memory_order_release);
            recSawInQuest_ = false;
            recSawClear_   = false;
            recSawFail_    = false;
        }
        autoRecMultiWarned_     = true;
        autoRecSuppressedUntilNextQuest_ = inQuest;
        restartExternalBiq_     = false;
        prevRecBiqRestartStage_ = -1;
        hasActiveInjectFrame_.store(false, std::memory_order_release);
        RestoreAllEngineOverrides(mhMain);
        mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
        shmDirty_.store(true, std::memory_order_release);
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Multiplayer detected mid-recording (members=%u, guest=%d, wasAuto=%d; %s) -> stopped & restored native overrides (disk untouched).",
                       mpMembers, mpGuest ? 1 : 0, wasAuto ? 1 : 0, mpDiagRec);
        }
        if (host_ && host_->ChatPrintAsync) {
            host_->ChatPrintAsync("[tas] Multiplayer detected — TAS recording stopped (solo only).");
        }
        return;
    }

    // 2. Latch quest outcome (`Clear` / `Fail`) while continuing to record through post-quest countdown (#65, #67)
    std::uint32_t qState     = 0U;
    std::uint32_t qStatus    = 0U;
    std::uint32_t qEndResult = 0U;
    std::uint32_t qRawId     = 0U;
    const bool hasQuestMem = ReadQuestOutcomeSEH(exeBase_, exeEnd_, qState, qStatus, qEndResult, qRawId);
    if (inQuest) {
        recSawInQuest_ = true;
        const std::uint32_t effQid = (qid > 0U) ? qid : qRawId;
        if (effQid > 0U) {
            autoRecQuestId_ = effQid;
        }
    }
    if (hasQuestMem) {
        if (IsQuestClearOutcome(qState, qStatus, qEndResult)) {
            if (!recSawClear_) {
                recSawClear_ = true;
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Quest CLEAR latched during %s (Q%u, F%u, st=%u/%u/%u) — continuing until quest leave / reset.",
                               autoRecActive_ ? "AutoRec" : "Manual Record",
                               autoRecQuestId_, frames_.size(), qState, qStatus, qEndResult);
                }
            }
        } else if (IsQuestFailOutcome(qState, qStatus, qEndResult)) {
            if (!recSawFail_) {
                recSawFail_ = true;
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Quest FAIL latched during %s (Q%u, F%u, st=%u/%u/%u) — continuing until quest leave / reset.",
                               autoRecActive_ ? "AutoRec" : "Manual Record",
                               autoRecQuestId_, frames_.size(), qState, qStatus, qEndResult);
                }
            }
        }
    }

    // 3. Unified Quest-Leave Auto-Save (#65 + #67):
    //    Triggers once player actually exits the quest back to Hub (`recSawInQuest_ && !inQuest` and
    //    `sQuest` exited to Hub state `<= 1`), EXCEPT when BetterINQ is actively performing an in-quest
    //    QuickReset (`biSt.restartStage > 0`, which is handled by `CheckExternalBetterInqRestartDuringRecord`).
    BetterINQ_Status biSt{};
    const bool gotBiSt = betterInq_.IsConnected() && betterInq_.GetStatus(biSt);
    if (gotBiSt && biSt.restartStage > 0) {
        return;
    }

    const bool questExitedToHub = recSawInQuest_ && !inQuest &&
                                  (!hasQuestMem || qState <= addr::kQuestStateHub);
    if (!questExitedToHub) {
        return;
    }

    CancelCondStepInternal();
    lastTickWasActiveSim_ = false;
    lastTickWasRecording_ = false;
    lastTickWasPlaying_   = false;
    lastTickWasLatchStep_ = false;
    recTickFrame_         = TasFrame{};

    if (autoRecActive_) {
        FlushActiveAutoRecOnMainThread("leave", /*saveFrames=*/true);
        RestoreAllEngineOverrides(mhMain);
        mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
        // Reset edge tracker cleanly so returning to Hub does not re-trigger until next quest depart
        autoRecPrevInQuest_         = false;
        autoRecPrevWorldEnterSeq_   = worldEnterEvents_.load(std::memory_order_acquire);
        autoRecPrevBiqRestartStage_ = gotBiSt ? biSt.restartStage : -1;
        autoRecSuppressedUntilNextQuest_ = false;
        autoRecMultiWarned_         = false;
        shmDirty_.store(true, std::memory_order_release);
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] AutoRec quest left -> restored native Hub (IDLE, AutoRec remains armed).");
        }
        return;
    }

    // Manual Record / TakeOverRecord (#67):
    //   - If Quest Clear was observed (EVEN on TakeOverRecord / splicedRecording_!), ALWAYS auto-save
    //     cleanly with backup into `tas\backups\` and stop to IDLE so Hub idling is never appended!
    //   - If normal unsaved Manual Record left quest without Clear, auto-save cleanly & stop to IDLE!
    //   - If non-clear TakeOverRecord (`splicedRecording_ && !recSawClear_`), stop cleanly to IDLE
    //     without clobbering disk `.mtas` (preserving TakeOverRecord non-clear safety!).
    const bool wasClear = recSawClear_;
    const bool wasFail  = recSawFail_;
    const std::uint32_t savedFrames = frames_.size();
    std::string activeTape;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        activeTape = tapeName_;
    }

    if (savedFrames > 0U && (wasClear || hasUnsavedRecording_.load(std::memory_order_acquire))) {
        const char* tag = wasClear ? "quest_clear_leave" : (wasFail ? "quest_fail_leave" : "quest_leave");
        AutoSaveRecordedTapeOnMainThread(tag, /*forceSave=*/wasClear);
        splicedRecording_ = false;
        if (host_ && host_->ChatPrintfAsync) {
            if (wasClear) {
                host_->ChatPrintfAsync("[tas] Quest cleared -> auto-saved '%s' (%uF) & stopped (IDLE).",
                                       activeTape.c_str(), savedFrames);
            } else if (wasFail) {
                host_->ChatPrintfAsync("[tas] Quest failed/left -> auto-saved '%s' (%uF) & stopped (IDLE).",
                                       activeTape.c_str(), savedFrames);
            } else {
                host_->ChatPrintfAsync("[tas] Quest left -> auto-saved '%s' (%uF) & stopped (IDLE).",
                                       activeTape.c_str(), savedFrames);
            }
        }
    } else if (host_ && host_->ChatPrintAsync) {
        host_->ChatPrintAsync("[tas] Quest left -> stopped recording (IDLE).");
    }

    recSawInQuest_ = false;
    recSawClear_   = false;
    recSawFail_    = false;
    restartExternalBiq_     = false;
    prevRecBiqRestartStage_ = -1;
    hasActiveInjectFrame_.store(false, std::memory_order_release);
    RestoreAllEngineOverrides(mhMain);
    mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);
}

TasEngine::AutoRecWatchdogTrigger TasEngine::ShouldTriggerAutoRecWatchdog(
    const AutoRecWatchdogInput& in) noexcept {
    // Bug #2 fix (#89): Restrict BetterINQ departure trigger STRICTLY to Hub-origin departures!
    // In-quest BetterINQ `ResetOnly` ("回集会") ALSO transitions `restartStage 0 -> >0` while
    // `inQuest == 1` (`biqStage == 2`). Triggering AutoRec there hijacks Return-to-Hub and slams
    // `sMain+0xCC` (mThreadNum N->1) mid-quest-teardown, racing `sUnit`/`uAiEm::getParent`!
    const bool biqHubDepart =
        in.hasBiqStatus &&
        !in.prevInQuest && !in.inQuest &&
        (in.biqStage == 1U) &&
        (in.prevBiqRestartStage == 0) &&
        (in.biqRestartStage > 0);
    if (biqHubDepart) {
        return AutoRecWatchdogTrigger::BiqHubDepart;
    }

    const bool questEnter =
        !in.suppressedUntilNextQuest &&
        !in.questEnded &&
        in.inQuest &&
        (!in.prevInQuest || (in.worldEnterSeq != in.prevWorldEnterSeq));
    if (questEnter) {
        return AutoRecWatchdogTrigger::QuestEnter;
    }
    return AutoRecWatchdogTrigger::None;
}

bool TasEngine::ShouldAbortWaitingControlOnEndedQuest(PostRestartAction /*postAction*/,
                                                      bool inQuest,
                                                      bool isLoading,
                                                      bool sawLoadingAfterLeave,
                                                      bool questEnded) noexcept {
    // Issue 1C (#126/#127): widened to ALL PostRestartActions (`Play`, `Record`, `Pause`,
    // `Verify10`, `AutoVerifyWarmup`) so no restart flow can ever lock Reward-screen inputs!
    return inQuest &&
           !isLoading &&
           !sawLoadingAfterLeave &&
           questEnded;
}

std::uint32_t TasEngine::ResetPlayerPersistentBlendWalkActionsForTest(std::uintptr_t exeBase,
                                                                      std::uintptr_t uPlayer) noexcept {
    std::uint32_t cnt = 0U;
    (void)ResetPlayerPersistentBlendWalkActionsSEH(exeBase, uPlayer, &cnt);
    return cnt;
}

std::uint32_t TasEngine::ResetPlayerInactiveAnimSlotsForTest(std::uintptr_t exeBase,
                                                             std::uintptr_t uPlayer,
                                                             std::uint32_t* outNzOver,
                                                             std::uint32_t* outActNzOver,
                                                             float* outMaxOver) noexcept {
    std::uint32_t cnt = 0U;
    (void)ResetPlayerInactiveAnimSlotsSEH(exeBase, uPlayer, &cnt, outNzOver, outActNzOver, outMaxOver);
    return cnt;
}

TasEngine::WaitingControlQuestAction TasEngine::EvaluateWaitingControlQuestMatch(
    const WaitingControlQuestInput& in) noexcept {
    if (!in.inQuest || in.enteredQuestId == 0U) {
        return WaitingControlQuestAction::Matched;
    }
    if (in.enteredQuestId == in.expectedQuestId) {
        return WaitingControlQuestAction::Matched;
    }
    if (in.autoRecActive) {
        return WaitingControlQuestAction::AdoptQuestId;
    }

    const bool departedOrHubOrigin = in.sawRestartLeave || !in.preRestartInQuest;
    if (!departedOrHubOrigin || in.inVillage) {
        return WaitingControlQuestAction::Matched;
    }

    // Bug #1 fix (#89): Manual `Record` / `Pause` restarts adopt whichever quest ID was entered
    // after a genuine departure (e.g., Studio defaulted to Q66845 while BetterINQ Set entered Q66844),
    // eliminating the permanent `WaitingControl` input-lockout deadlock!
    if (in.postAction == PostRestartAction::Record ||
        in.postAction == PostRestartAction::Pause) {
        return WaitingControlQuestAction::AdoptQuestId;
    }

    // `Play` / `Verify10` / `AutoVerifyWarmup`: wait until solid loading & BetterINQ settle before judging.
    if (in.isSolidLoading || in.biqRestartActive) {
        return WaitingControlQuestAction::Matched;
    }
    if (in.tapeQuestId > 0U && in.tapeQuestId == in.enteredQuestId) {
        return WaitingControlQuestAction::AdoptQuestId;
    }
    if (in.mismatchElapsedMs >= in.mismatchGraceMs) {
        return WaitingControlQuestAction::AbortMismatch;
    }
    return WaitingControlQuestAction::WaitMismatch;
}

std::uint64_t TasEngine::ComputeWaitingLeaveStallLimitMs(bool restartExternalBiq,
                                                         bool preRestartInQuest,
                                                         bool sawRestartActive) noexcept {
    // Hub-origin external BetterINQ depart (`BiqHubDepart` AutoRec): allow 2500ms after
    // `restartStage` drops to 0 before cancelling so slow Hub quest loads never drop AutoRec (#104).
    if (restartExternalBiq && !preRestartInQuest) {
        return 2500ULL;
    }
    return sawRestartActive ? 1000ULL : 2500ULL;
}

void TasEngine::NotifyManualRecordOverridesAutoRecOnMainThread(const std::string& tapeName) const noexcept {
    if (!autoRecEnabled_.load(std::memory_order_acquire) || autoRecActive_) return;
    if (!host_) return;

    char seedBuf[48]{};
    if (MhwRng_HostIsAutoReseedOnQuestEnabled(host_)) {
        std::snprintf(seedBuf, sizeof(seedBuf), "auto-reseed");
    } else {
        const std::uint64_t liveSeed = host_->GetMasterSeed ? host_->GetMasterSeed() : 0ULL;
        std::snprintf(seedBuf, sizeof(seedBuf), "fixed 0x%llX",
                      static_cast<unsigned long long>(liveSeed));
    }

    const char* nm = tapeName.empty() ? "default" : tapeName.c_str();
    if (host_->Log) {
        host_->Log(selfId_,
                   "[tas] Manual recording '%s' overrides AutoRec (saves to '%s', NOT tas\\auto\\; seed=%s). Stop to IDLE & depart via Quest Board/BetterINQ for AutoRec.",
                   nm, nm, seedBuf);
    }
    if (host_->ChatPrintfAsync) {
        host_->ChatPrintfAsync(
            "[tas] Manual recording '%s' overrides AutoRec (saves to '%s', NOT tas\\auto\\; seed=%s). Stop to IDLE & depart via Quest Board/BetterINQ for AutoRec.",
            nm, nm, seedBuf);
    }
}

void TasEngine::StepAutoRecWatchdogOnMainThread(std::uintptr_t mhMain) noexcept {
    if (!autoRecEnabled_.load(std::memory_order_acquire)) return;
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (curM != EngineMode::Idle ||
        GetRestartStage() != RestartStage::None ||
        verify10Active_.load(std::memory_order_acquire) ||
        autoRecActive_) {
        return;
    }

    bool inQuest = false;
    std::uint32_t qid = 0U;
    std::uintptr_t curPl = 0U;
    PollRestartWorldState(inQuest, qid, curPl);

    BetterINQ_Status biSt{};
    const bool gotBiSt = betterInq_.IsConnected() && betterInq_.GetStatus(biSt);
    const std::uint32_t enterSeq = worldEnterEvents_.load(std::memory_order_acquire);

    if (!autoRecWatcherInit_) {
        autoRecWatcherInit_         = true;
        autoRecPrevInQuest_         = inQuest;
        autoRecPrevWorldEnterSeq_   = enterSeq;
        autoRecPrevBiqRestartStage_ = gotBiSt ? biSt.restartStage : -1;
        autoRecSuppressedUntilNextQuest_ = inQuest;
        autoRecMultiWarned_         = false;
        return;
    }

    const bool prevInQ     = autoRecPrevInQuest_;
    const std::int32_t prevBiq = autoRecPrevBiqRestartStage_;
    const std::uint32_t prevEnter = autoRecPrevWorldEnterSeq_;

    autoRecPrevInQuest_         = inQuest;
    autoRecPrevWorldEnterSeq_   = enterSeq;
    autoRecPrevBiqRestartStage_ = gotBiSt ? biSt.restartStage : -1;

    // Left previous quest (including QuickRestart passing through Hub): clear mid-quest arming
    // suppression & per-quest multiplayer warning WITHOUT touching ST/RNG/mode during teardown!
    if (!inQuest) {
        autoRecSuppressedUntilNextQuest_ = false;
        autoRecMultiWarned_              = false;
    }

    const bool questEnded = ReadQuestEndedStateSEH(exeBase_, exeEnd_, gotBiSt, biSt);

    AutoRecWatchdogInput wdIn{};
    wdIn.prevInQuest              = prevInQ;
    wdIn.inQuest                  = inQuest;
    wdIn.suppressedUntilNextQuest = autoRecSuppressedUntilNextQuest_;
    wdIn.questEnded               = questEnded;
    wdIn.hasBiqStatus             = gotBiSt;
    wdIn.biqStage                 = gotBiSt ? biSt.stage : 0U;
    wdIn.prevBiqRestartStage      = prevBiq;
    wdIn.biqRestartStage          = gotBiSt ? biSt.restartStage : -1;
    wdIn.prevWorldEnterSeq        = prevEnter;
    wdIn.worldEnterSeq            = enterSeq;

    const AutoRecWatchdogTrigger trig = ShouldTriggerAutoRecWatchdog(wdIn);
    if (trig == AutoRecWatchdogTrigger::None) {
        return;
    }
    const bool biqDepartTrig = (trig == AutoRecWatchdogTrigger::BiqHubDepart);

    // Multiplayer guard (#69): NEVER engage single-thread / TAKEOVER / seed roll on multiplayer quests!
    std::uint32_t mpMembers = 0U;
    bool mpGuest = false;
    char mpDiagDep[160]{};
    if (CheckMultiplayerQuestNow(inQuest, &mpMembers, &mpGuest, /*allowPlayerUnitScan=*/true,
                                 mpDiagDep, sizeof(mpDiagDep))) {
        if (!autoRecMultiWarned_) {
            autoRecMultiWarned_ = true;
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Multiplayer quest detected at departure (members=%u, guest=%d; %s) — Auto-Record disabled for this quest.",
                           mpMembers, mpGuest ? 1 : 0, mpDiagDep);
            }
            if (host_ && host_->ChatPrintAsync) {
                host_->ChatPrintAsync("[tas] Multiplayer quest detected — Auto-Record disabled for this quest.");
            }
        }
        return;
    }

    // Solo quest departure -> capture Hub RNG profile (to restore on Hub return), engage ST + TAKEOVER +
    // AutoReseed suppression, roll a fresh 64-bit random seed BEFORE loading finishes, and wait for F0!
    SaveUserRngProfileIfNeeded();
    EnsureSingleThreadEnabled(mhMain);
    EnsureRngTakeoverEnabled(true);
    (void)RollAutoRecRandomSeedOnMainThread(biqDepartTrig ? "autorec_biq_depart" : "autorec_quest_depart");

    std::uint32_t targetQid = 0U;
    if (qid > 0U) {
        targetQid = qid;
    } else if (gotBiSt && biSt.questId > 0) {
        targetQid = static_cast<std::uint32_t>(biSt.questId);
    } else if (gotBiSt && biSt.enteredQuest > 0) {
        targetQid = static_cast<std::uint32_t>(biSt.enteredQuest);
    }

    BeginRestartSequence(targetQid, PostRestartAction::Record, kBiqSetSkip);
    if (targetQid == 0U) {
        restartQuestId_ = 0U; // Dynamically adopted in WaitingControl for ANY quest ID!
    }
    autoRecActive_              = true;
    autoRecActiveAtomic_.store(true, std::memory_order_release);
    autoRecQuestId_             = targetQid;
    restartRecAutoReseedRolled_ = true;
    restartExternalBiq_         = true;
    restartLoadoutPrepared_     = true;
    restartResolvedBiqSetId_    = kBiqSetSkip;
    restartCmdDone_             = true;
    restartCmdIssuedMs_         = ::GetTickCount64();
    restartCmdResult_           = BETTERINQ_OK;
    sawRestartActive_           = biqDepartTrig;
    preRestartInQuest_          = biqDepartTrig && (prevInQ || (gotBiSt && biSt.stage == 2U));
    preRestartPlayerPtr_        = curPl;
    preRestartLeaveSeq_         = worldLeaveEvents_.load(std::memory_order_acquire);
    preRestartEnterSeq_         = enterSeq;
    recSawInQuest_              = false;
    recSawClear_                = false;
    recSawFail_                 = false;

    if (biqDepartTrig) {
        SetRestartStage(RestartStage::WaitingLeave);
    } else {
        sawRestartLeave_ = true;
        // Seed `prevCmdAllowed_` from live controllability (matching `WaitingLeave -> WaitingControl`),
        // preventing premature F0 latch while still standing controllable in Hub/Expedition before loading!
        const std::uintptr_t cmdCtrl = cachedMainCmdCtrl_.load(std::memory_order_acquire);
        bool inVillageNow = false;
        (void)ReadIsVillageSEH(exeBase_, exeEnd_, inVillageNow);
        prevCmdAllowed_ = inVillageNow ||
                          CheckPlayerControllableSEH(exeBase_, exeEnd_, curPl, cmdCtrl);
        waitingControlPlTicks_ = 0U;
        SetRestartStage(RestartStage::WaitingControl);
    }
    mode_.store(static_cast<std::uint8_t>(EngineMode::Restarting), std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);

    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] AutoRec triggered (%s, Q%u, preInQ=%d) -> %s",
                   biqDepartTrig ? "biq_depart" : "quest_depart",
                   targetQid, preRestartInQuest_ ? 1 : 0,
                   biqDepartTrig ? "WaitingLeave" : "WaitingControl");
    }
}

void TasEngine::StepRestartStateMachine(std::uintptr_t mhMain) noexcept {
    const RestartStage curStage = GetRestartStage();
    if (curStage == RestartStage::None) return;

    const std::uint64_t nowMs = ::GetTickCount64();
    if (restartStartMs_ == 0ULL) {
        restartStartMs_ = nowMs;
    }

    BetterINQ_Status biSt{};
    const bool gotBiSt = betterInq_.IsConnected() ? betterInq_.GetStatus(biSt) : false;

    // Synchronous main-thread uGUINowLoading check (#176 Bug A — eliminates BetterINQ Sleep(16) F0 race;
    // falls back to biSt.loading only if the native GUI pointer chain is unavailable).
    // dispState: 0=Idle, 1=Opening/Fade-in, 2=Open/Solid loading, 3=Closing/Fade-out (player already controllable!).
    std::uint32_t nativeDispState = 0U;
    const bool hasNativeLoading   = ReadNativeLoadingDispStateSEH(exeBase_, exeEnd_, nativeDispState);
    const bool nativeLoading      = hasNativeLoading && (nativeDispState != 0U);
    const bool isLoading          = hasNativeLoading ? nativeLoading : (biSt.loading != 0U);
    const bool isSolidLoading     = hasNativeLoading
                                      ? (nativeDispState != 0U && nativeDispState != 3U)
                                      : (biSt.loading != 0U);

    // Outer timeout safeguard across ALL stages (IssueRequest / WaitingLeave / WaitingControl)
    if (nowMs - restartStartMs_ > kRestartTimeoutMs) {
        const RestartStage failedStage = curStage;
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Restart timed out after %llus (stage=%u preInQ=%d biqOk=%d nativeLoad=%d(ok=%d) biqLoad=%u biqStage=%d startupReady=%u cmdDone=%d cmdRes=%s retries=%u/%u sawLeave=%d sawLoad=%d sawLoad0=%d).",
                       static_cast<unsigned long long>(kRestartTimeoutMs / 1000ULL),
                       static_cast<unsigned>(failedStage), preRestartInQuest_ ? 1 : 0, gotBiSt ? 1 : 0,
                       nativeLoading ? 1 : 0, hasNativeLoading ? 1 : 0,
                       static_cast<unsigned>(biSt.loading), biSt.restartStage,
                       static_cast<unsigned>(biSt.startupReady), restartCmdDone_ ? 1 : 0,
                       BetterInqClient::ResultName(restartCmdResult_),
                       restartRetryCount_, restartAbortRetryCount_,
                       sawRestartLeave_ ? 1 : 0, sawLoadingAfterLeave_ ? 1 : 0,
                       sawLoadingFallToZero_ ? 1 : 0);
        }
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync(
                "[tas] Restart timed out after %llus (stage=%u preInQ=%d load=%u biqStage=%d cmd=%s retries=%u/%u -> IDLE).",
                static_cast<unsigned long long>(kRestartTimeoutMs / 1000ULL),
                static_cast<unsigned>(failedStage), preRestartInQuest_ ? 1 : 0,
                isLoading ? 1U : 0U, biSt.restartStage,
                BetterInqClient::ResultName(restartCmdResult_),
                restartRetryCount_, restartAbortRetryCount_);
        }
        AbortRestartOnMainThread(mhMain, "ABORTED_TIMEOUT", "BetterINQ restart timed out");
        return;
    }

    if (curStage == RestartStage::IssueRequest) {
        // Double-ensure unfrozen & input overrides disarmed before touching Better-IN-Q
        hasActiveInjectFrame_.store(false, std::memory_order_release);
        ApplyTurboState(mhMain, false);
        ApplyPauseRegisters(mhMain, false, 0);

        if (!betterInq_.EnsureConnected()) {
            const std::int32_t err = betterInq_.LastAcquireError();
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Restart FAILED: BetterINQ unavailable (%s).",
                           BetterInqClient::ResultName(err));
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] Restart FAILED: BetterINQ unavailable (%s). Whitelist `tas.*.dll` in BetterINQ.ini.",
                                       BetterInqClient::ResultName(err));
            }
            AbortRestartOnMainThread(mhMain, "ABORTED_BIQ_UNAVAILABLE", BetterInqClient::ResultName(err));
            return;
        }

        BetterINQ_Status st{};
        if (!betterInq_.GetStatus(st) || !st.ready || !st.enabled) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Restart FAILED: BetterINQ not ready/enabled (ready=%u en=%u link=%u start=%u load=%u rst=%d).",
                           st.ready, st.enabled, st.characterLinked, st.startupReady,
                           static_cast<unsigned>(st.loading), st.restartStage);
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] Restart FAILED: BetterINQ not ready/enabled (ready=%u en=%u link=%u start=%u).",
                                       st.ready, st.enabled, st.characterLinked, st.startupReady);
            }
            AbortRestartOnMainThread(mhMain, "ABORTED_BIQ_NOT_READY", "BetterINQ not ready or disabled");
            return;
        }
        ObserveBiqStatus(st);

        // Pre-issue readiness wait (#110): wait for characterLinked, startupReady, loading==0,
        // restartStage==0, and retry backoff instead of firing into ERR_BUSY / CantQ().
        const bool issueLoading = (st.loading != 0U) || (hasNativeLoading && nativeLoading);
        if (!st.characterLinked || !st.startupReady || issueLoading || st.restartStage != 0 ||
            nowMs < restartNextRetryMs_) {
            if (!restartWaitLogged_ && nowMs >= restartNextRetryMs_) {
                restartWaitLogged_ = true;
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Waiting for BetterINQ readiness (link=%u startupReady=%u load=%u nativeLoad=%d biqStage=%d)...",
                               st.characterLinked, st.startupReady,
                               static_cast<unsigned>(st.loading), nativeLoading ? 1 : 0, st.restartStage);
                }
            }
            return;
        }

        const PostRestartAction postAct = GetPostRestartAction();

        // Issue 1C (#126/#127): Abort immediately if quest entered Clear/Fail countdown or Reward screen
        // before BetterINQ::RequestRestart is issued (prevents BetterINQ 0x180011E94 countdown-skip!).
        {
            std::uint32_t irQState = 0U, irQStatus = 0U, irQEndRes = 0U;
            if (ReadQuestEndedStateSEH(exeBase_, exeEnd_, /*gotBiSt=*/true, st, &irQState, &irQStatus, &irQEndRes)) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] IssueRequest aborted: quest clear/reward screen active (post=%s, st=%u/%u/%u, biqStage=%u) -> IDLE.",
                               PostRestartActionName(postAct), irQState, irQStatus, irQEndRes, st.stage);
                }
                if (host_ && host_->ChatPrintfAsync) {
                    if (MhwRng_HostIsEnglish(host_)) {
                        host_->ChatPrintfAsync(
                            "[tas] Cannot restart during quest clear/reward screen (st=%u/%u/%u) — finish settlement or return to Hub first.",
                            irQState, irQStatus, irQEndRes);
                    } else {
                        host_->ChatPrintfAsync(
                            u8"[tas] 任务结算/领奖阶段不能重开 (st=%u/%u/%u) — 请先领取奖励或返回据点。",
                            irQState, irQStatus, irQEndRes);
                    }
                }
                AbortRestartOnMainThread(mhMain, "ABORTED_QUEST_ENDED",
                                         "Cannot restart during quest clear/reward screen");
                return;
            }
        }

        // Better-IN-Q Loadout Switch & Hub Item-Pouch Refill State Machine (#126/#127):
        //   - Hub (`stage == 1`):
        //       * `targetSet > 0`  -> ALWAYS apply target set FIRST (`RequestQueueSet`: equip+item+food), settle, then depart (`setId = -1`).
        //       * `targetSet <= 0` -> If BetterINQ has an active set (`st.activeSet > 0`) with item/food, run zero-crash
        //                             item-only pouch refill (`RequestApplyLoadout(equip=0, ...)` or `RequestPouchRefill`), settle,
        //                             then depart (`setId = -1`) so Hub pre-quest pouch snapshot is 100% full without changing gear!
        //   - In-Quest (`stage == 2` or `inQuest`):
        //       * Unchanged loadout -> fast QuickReset with `setId = -1` (preserves 0x141E033A3 crash fix; MHW Abandon restores Hub pouch snapshot).
        //       * Changed loadout   -> `RequestResetOnly` back to Hub -> apply target set in Hub -> depart (`setId = -1`).
        if (!restartLoadoutPrepared_) {
            std::string resolvedName;
            std::string failReason;
            const std::int32_t targetSet = ResolveTargetBiqSetIdOnMainThread(
                postAct, restartRequestedBiqSetId_, st, &resolvedName, &failReason);
            if (targetSet == kBiqResolveError) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] Restart FAILED: %s", failReason.c_str());
                }
                if (host_ && host_->ChatPrintfAsync) {
                    host_->ChatPrintfAsync("[tas] Restart FAILED: %s", failReason.c_str());
                }
                AbortRestartOnMainThread(mhMain, "ABORTED_BIQ_SET_NOT_FOUND",
                                         failReason.empty() ? "BetterINQ set not found" : failReason.c_str());
                return;
            }

            restartResolvedBiqSetId_ = targetSet;
            try { restartResolvedBiqSetName_ = resolvedName; } catch (...) {}

            bool           inQuestChk = false;
            std::uint32_t  questIdChk = 0U;
            std::uintptr_t curPlChk   = 0U;
            PollRestartWorldState(inQuestChk, questIdChk, curPlChk);

            const bool isInQuest = inQuestChk || (st.stage == 2U);
            const bool isInHub   = (!isInQuest) && (st.stage == 1U);

            if (targetSet <= 0) {
                // Issue 2B (#126/#127): Hub departure with `set_id = -1` (AutoRec/legacy/cross-user tape or `-1 Keep Current`)
                // still refills the player's item pouch (and meal if set) via `RequestApplyLoadout(equip=0, ...)` / `RequestPouchRefill`
                // strictly BEFORE `RequestRestart(Q, setId=-1)` (which zeroes `g.departureItem` & `g.itemLoadout`).
                const std::int32_t hubActiveSet = EffectiveBiqActiveSet(st);
                if (isInHub && hubActiveSet > 0 &&
                    (betterInq_.SupportsApplyLoadout() || (st.activeSet > 0 && betterInq_.SupportsPouchRefill()))) {
                    std::vector<BetterINQ_SetInfo> hubSets;
                    const bool gotHubSets = betterInq_.ListSets(hubSets);
                    bool shouldRefill = false;
                    std::int32_t refillItem = 0;
                    std::int32_t refillFood = 0;
                    bool refillLinkRadial   = false;
                    if (gotHubSets) {
                        for (const auto& s : hubSets) {
                            if (s.id == hubActiveSet) {
                                if ((s.itemStore > 0 || s.food > 0) && betterInq_.SupportsApplyLoadout()) {
                                    shouldRefill     = true;
                                    refillItem       = (s.itemStore > 0) ? s.itemStore : 0;
                                    refillFood       = (s.food > 0) ? s.food : 0;
                                    refillLinkRadial = (s.linkRadial != 0U);
                                } else if (st.activeSet > 0 && s.itemStore > 0 && betterInq_.SupportsPouchRefill()) {
                                    shouldRefill = true;
                                }
                                break;
                            }
                        }
                    } else if (st.activeSet > 0 && betterInq_.SupportsPouchRefill()) {
                        shouldRefill = true;
                    }
                    if (shouldRefill) {
                        restartHubPouchRefillOnly_  = true;
                        restartHubRefillItemStore_  = refillItem;
                        restartHubRefillFood_       = refillFood;
                        restartHubRefillLinkRadial_ = refillLinkRadial;
                        restartRetryCount_          = 0U;
                        restartAbortRetryCount_     = 0U;
                        restartNextRetryMs_         = 0ULL;
                        restartWaitLogged_          = false;
                        if (host_ && host_->Log) {
                            host_->Log(selfId_,
                                       "[tas] Hub departure (setId=-1): refilling item pouch from BetterINQ activeSet #%d (item=#%d, food=%d, equip=0) before Q%u...",
                                       hubActiveSet, refillItem, refillFood, restartQuestId_);
                        }
                        SetRestartStage(RestartStage::HubApplyLoadout);
                        shmDirty_.store(true, std::memory_order_release);
                        return;
                    }
                }
                restartLoadoutPrepared_ = true;
            } else {
                if (isInHub) {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] Hub departure: applying BetterINQ set #%d ('%s') before Q%u...",
                                   targetSet, restartResolvedBiqSetName_.c_str(), restartQuestId_);
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync("[tas] Hub: applying BetterINQ #%d ('%s') before Q%u...",
                                               targetSet, restartResolvedBiqSetName_.c_str(), restartQuestId_);
                    }
                    restartHubPouchRefillOnly_ = false;
                    restartRetryCount_         = 0U;
                    restartAbortRetryCount_    = 0U;
                    restartNextRetryMs_        = 0ULL;
                    restartWaitLogged_         = false;
                    SetRestartStage(RestartStage::HubApplyLoadout);
                    shmDirty_.store(true, std::memory_order_release);
                    return;
                }

                if (isInQuest) {
                    const std::int32_t effActiveSet = EffectiveBiqActiveSet(st);
                    const std::int32_t currentSetId = (lastAppliedBiqSetId_ > 0) ? lastAppliedBiqSetId_ : effActiveSet;
                    if (currentSetId == targetSet) {
                        lastAppliedBiqSetId_    = targetSet;
                        restartLoadoutPrepared_ = true;
                        if (host_ && host_->Log) {
                            host_->Log(selfId_,
                                       "[tas] In-quest loadout unchanged (#%d '%s') -> fast QuickReset (setId=-1).",
                                       targetSet, restartResolvedBiqSetName_.c_str());
                        }
                    } else {
                        if (host_ && host_->Log) {
                            host_->Log(selfId_,
                                       "[tas] In-quest loadout changed (%d -> #%d '%s') -> resetting to Hub first...",
                                       currentSetId, targetSet, restartResolvedBiqSetName_.c_str());
                        }
                        if (host_ && host_->ChatPrintfAsync) {
                            host_->ChatPrintfAsync("[tas] Loadout changed (%d -> #%d '%s'): returning to Hub first...",
                                                   currentSetId, targetSet, restartResolvedBiqSetName_.c_str());
                        }
                        restartRetryCount_      = 0U;
                        restartAbortRetryCount_ = 0U;
                        restartNextRetryMs_     = 0ULL;
                        restartWaitLogged_      = false;
                        SetRestartStage(RestartStage::ResetToHub);
                        shmDirty_.store(true, std::memory_order_release);
                        return;
                    }
                } else {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] Restart FAILED: cannot apply BetterINQ set #%d in stage=%u (must be Hub=1 or Quest=2).",
                                   targetSet, st.stage);
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync(
                            "[tas] Cannot switch BetterINQ loadout #%d in stage=%u — return to Gathering Hub first.",
                            targetSet, st.stage);
                    }
                    AbortRestartOnMainThread(mhMain, "ABORTED_BIQ_UNSAFE_STAGE",
                                             "Cannot switch loadout from current game stage");
                    return;
                }
            }
        }

        // Engage single-thread + fixed 60Hz timing AND TAKEOVER + ResetEpoch PRE-restart so cold Hub
        // Trial 1 loads identically to in-quest Trials 2..N (#59, #60 §1, #176 Bug B(a))!
        EnsureSingleThreadEnabled(mhMain);
        EnsureRngTakeoverEnabled(true);

        // 0-ULP alignment for Recording + AutoReseedOnQuest: roll fresh MasterSeed strictly BEFORE
        // Better-IN-Q reloads the quest so loading-screen spawns + F0 + entire fight match Replay!
        if (postAct == PostRestartAction::Record && !restartRecAutoReseedRolled_) {
            (void)RollRandomMasterSeedIfAutoReseedEnabledOnMainThread("rec_pre_restart");
            restartRecAutoReseedRolled_ = true;
        }

        // Smoking Gun #2 (#77/#79/#80/#91, #282): restore tape's initial shortcut_page, GUI input mode,
        // and RNG (`MasterSeed` / `mhw.thk` / `mhw.crit` / sweetspot) BEFORE Better-IN-Q reloads the quest!
        if (postAct == PostRestartAction::Play ||
            postAct == PostRestartAction::Verify10 ||
            (postAct == PostRestartAction::Pause && !frames_.empty())) {
            ApplyTapeInitialUiState();
            if (postAct == PostRestartAction::Play || !frames_.empty()) {
                ApplyTapeRngProfileOnMainThread(/*emitChatWarnings=*/false);
            }
        }

        bool           inQuestNow = false;
        std::uint32_t  questIdNow = 0U;
        std::uintptr_t curPlNow   = 0U;
        PollRestartWorldState(inQuestNow, questIdNow, curPlNow);

        preRestartInQuest_      = inQuestNow;
        preRestartPlayerPtr_    = curPlNow;
        preRestartLeaveSeq_     = worldLeaveEvents_.load(std::memory_order_acquire);
        preRestartEnterSeq_     = worldEnterEvents_.load(std::memory_order_acquire);
        restartInactiveMs_      = 0ULL;
        restartCmdDone_         = false;
        restartCmdResult_       = BETTERINQ_PENDING;
        restartWaitLogged_      = false;
        restartStage1NudgeSent_ = false;
        sawRestartActive_       = false;
        sawRestartLeave_        = false;
        sawLoadingAfterLeave_   = false;
        sawLoadingFallToZero_   = false;
        prevCmdAllowed_         = false;

        // Workaround for BetterINQ.dll v0.7.4.2 bug (#194):
        //   Api::RequestRestart copies `questId`/`reset`/`acceptOnly`/`wyvern` into a temporary `runCfg`,
        //   but `inq::RequestRestart` (0x180013870) ignores all 4 fields and never calls `inq::ApplyConfig`
        //   (0x18000e390), leaving `inq::Tick` reading stale global `g.questId` (0x18019a358) — which
        //   `ApplyConfig` also unconditionally overwrites with `activeSet.Quest` whenever `activeSet > 0`.
        //   Enqueueing ephemeral `PatchSessionConfig(activeSet=-1, questId=Q, reset=0, acceptOnly=0 [, food])`
        //   strictly before `RequestRestart` executes first in the same FIFO command queue (`0x180019670`),
        //   locking `g.questId == Q` without writing INI on disk.
        const std::int32_t desiredQuest = static_cast<std::int32_t>(restartQuestId_);
        const bool needBiqSessionPatch =
            betterInq_.SupportsPatchSessionConfig() &&
            desiredQuest >= 101 && desiredQuest <= 67809 &&
            (st.activeSet != -1 || st.questId != desiredQuest || st.reset != 0U || st.acceptOnly != 0U);
        if (needBiqSessionPatch) {
            BetterINQ_ConfigPatch patch{};
            patch.structSize = sizeof(BetterINQ_ConfigPatch);
            patch.fieldMask  = BETTERINQ_PATCH_ACTIVE_SET |
                               BETTERINQ_PATCH_QUEST_ID   |
                               BETTERINQ_PATCH_RESET      |
                               BETTERINQ_PATCH_ACCEPT_ONLY;
            patch.activeSet  = -1;
            patch.questId    = desiredQuest;
            patch.food       = -1;
            patch.reset      = 0U;
            patch.acceptOnly = 0U;
            patch.wyvern     = 0U;

            // Preserve set-specific custom meal (`set.food`) so patching `activeSet=-1` does not
            // revert `g.food` (0x18019a35c) back to global `BetterINQ.ini` Food during in-quest/quest-load.
            std::int32_t preservedFood = -1;
            const std::int32_t mealSrcSet = (restartResolvedBiqSetId_ > 0)
                ? restartResolvedBiqSetId_
                : ((lastAppliedBiqSetId_ > 0) ? lastAppliedBiqSetId_ : EffectiveBiqActiveSet(st));
            if (mealSrcSet > 0) {
                std::vector<BetterINQ_SetInfo> patchSets;
                if (betterInq_.ListSets(patchSets)) {
                    for (const auto& s : patchSets) {
                        if (s.id == mealSrcSet) {
                            if (s.food > 0 && s.food != st.food) {
                                bool foodValid = true;
                                std::vector<BetterINQ_FoodInfo> patchFoods;
                                if (betterInq_.ListFoods(patchFoods) && !patchFoods.empty()) {
                                    foodValid = false;
                                    for (const auto& f : patchFoods) {
                                        if (f.id == s.food && f.deleted == 0U) {
                                            foodValid = true;
                                            break;
                                        }
                                    }
                                }
                                if (foodValid) {
                                    patch.fieldMask |= BETTERINQ_PATCH_FOOD;
                                    patch.food       = s.food;
                                    preservedFood    = s.food;
                                }
                            }
                            break;
                        }
                    }
                }
            }

            std::uint64_t patchReqId = 0ULL;
            std::int32_t  patchErr   = BETTERINQ_OK;
            if (!betterInq_.PatchSessionConfig(patch, &patchReqId, &patchErr)) {
                const bool retryable = (patchErr == BETTERINQ_ERR_BUSY ||
                                        patchErr == BETTERINQ_ERR_NOT_LINKED ||
                                        patchErr == BETTERINQ_ERR_RATE_LIMITED ||
                                        patchErr == BETTERINQ_ERR_QUEUE_FULL);
                if (retryable && restartRetryCount_ < 8U) {
                    ++restartRetryCount_;
                    restartNextRetryMs_ = nowMs + 350ULL;
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] BetterINQ PatchSessionConfig(Q%u) returned %s -> retrying (%u/8) in 350ms",
                                   restartQuestId_, BetterInqClient::ResultName(patchErr), restartRetryCount_);
                    }
                    return;
                }
                if (patchErr != BETTERINQ_ERR_BAD_VERSION) {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] BetterINQ PatchSessionConfig(Q%u) FAILED: %s (prevActiveSet=%d prevQ=%d)",
                                   restartQuestId_, BetterInqClient::ResultName(patchErr), st.activeSet, st.questId);
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync("[tas] BetterINQ session config patch (Q%u) failed: %s",
                                               restartQuestId_, BetterInqClient::ResultName(patchErr));
                    }
                    AbortRestartOnMainThread(mhMain, "ABORTED_BIQ_PATCH_FAIL", BetterInqClient::ResultName(patchErr));
                    return;
                }
            } else {
                biqActiveSetPatchedToNone_ = true;
                biqSawPatchedNone_         = false;
                if (host_ && host_->Log) {
                    if (preservedFood > 0) {
                        host_->Log(selfId_,
                                   "[tas] BetterINQ PatchSessionConfig(activeSet=-1, quest=Q%u, food=%d, reset=0, acceptOnly=0) queued (reqId=%llu, prevActiveSet=%d, prevQ=%d)",
                                   restartQuestId_, preservedFood, static_cast<unsigned long long>(patchReqId),
                                   st.activeSet, st.questId);
                    } else {
                        host_->Log(selfId_,
                                   "[tas] BetterINQ PatchSessionConfig(activeSet=-1, quest=Q%u, reset=0, acceptOnly=0) queued (reqId=%llu, prevActiveSet=%d, prevQ=%d)",
                                   restartQuestId_, static_cast<unsigned long long>(patchReqId),
                                   st.activeSet, st.questId);
                    }
                }
            }
        }

        std::uint64_t reqId  = 0ULL;
        std::int32_t  apiErr = BETTERINQ_OK;
        // Explicitly pass `kSetIdNone` (-1 with BETTERINQ_RESTART_OVERRIDE_SET) so Better-IN-Q sets
        // `runCfg.activeSet = -1` and NEVER applies an equipment set in-quest (fixes 0x141E033A3 crash #110).
        if (!betterInq_.RequestRestartQuest(static_cast<std::int32_t>(restartQuestId_),
                                            BetterInqClient::kSetIdNone, 0, 0, &reqId, &apiErr)) {
            const bool retryable = (apiErr == BETTERINQ_ERR_BUSY ||
                                    apiErr == BETTERINQ_ERR_NOT_LINKED ||
                                    apiErr == BETTERINQ_ERR_RATE_LIMITED ||
                                    apiErr == BETTERINQ_ERR_QUEUE_FULL);
            if (retryable && restartRetryCount_ < 8U) {
                ++restartRetryCount_;
                restartNextRetryMs_ = nowMs + 350ULL;
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] BetterINQ RequestRestart(Q%u) returned %s -> retrying (%u/8) in 350ms",
                               restartQuestId_, BetterInqClient::ResultName(apiErr), restartRetryCount_);
                }
                return;
            }
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] BetterINQ RequestRestart(Q%u) FAILED: %s (preInQ=%d retries=%u/%u)",
                           restartQuestId_, BetterInqClient::ResultName(apiErr),
                           preRestartInQuest_ ? 1 : 0, restartRetryCount_, restartAbortRetryCount_);
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] BetterINQ RequestRestart(Q%u) failed: %s",
                                       restartQuestId_, BetterInqClient::ResultName(apiErr));
            }
            AbortRestartOnMainThread(mhMain, "ABORTED_BIQ_REQUEST_FAIL", BetterInqClient::ResultName(apiErr));
            return;
        }

        restartReqId_       = reqId;
        restartCmdIssuedMs_ = nowMs;
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] BetterINQ RequestRestart(Q%u, setId=-1) accepted (reqId=%llu, post=%s, preInQ=%d, retries=%u/%u) -> WaitingLeave",
                       restartQuestId_, static_cast<unsigned long long>(reqId),
                       PostRestartActionName(postAct),
                       preRestartInQuest_ ? 1 : 0, restartRetryCount_, restartAbortRetryCount_);
        }
        SetRestartStage(RestartStage::WaitingLeave);
        return;
    }

    if (!gotBiSt && !autoRecActive_) return;

    bool           inQuest = false;
    std::uint32_t  questId = 0U;
    std::uintptr_t curPl   = 0U;
    PollRestartWorldState(inQuest, questId, curPl);
    if (!gotBiSt && autoRecActive_) {
        biSt.restartStage = 0;
        biSt.loading      = isLoading ? 1U : 0U;
        biSt.stage        = inQuest ? 2U : 1U;
    }

    const bool leaveEv = (worldLeaveEvents_.load(std::memory_order_acquire) != preRestartLeaveSeq_);
    const bool enterEv = (worldEnterEvents_.load(std::memory_order_acquire) != preRestartEnterSeq_);
    const bool ptrDiff = (preRestartPlayerPtr_ != 0U && curPl != 0U && curPl != preRestartPlayerPtr_);

    if (curStage == RestartStage::ResetToHub) {
        if (!biSt.characterLinked || !biSt.startupReady || isLoading || biSt.restartStage != 0 ||
            nowMs < restartNextRetryMs_) {
            return;
        }
        // If already cleanly back in Gathering Hub, proceed directly to loadout apply.
        if (!inQuest && biSt.stage == 1U) {
            lastAppliedBiqSetId_    = -1;
            restartStartMs_         = nowMs;
            restartRetryCount_      = 0U;
            restartAbortRetryCount_ = 0U;
            restartNextRetryMs_     = 0ULL;
            SetRestartStage(RestartStage::HubApplyLoadout);
            shmDirty_.store(true, std::memory_order_release);
            return;
        }

        preRestartLeaveSeq_  = worldLeaveEvents_.load(std::memory_order_acquire);
        preRestartPlayerPtr_ = curPl;
        sawHubReturnLeave_   = false;
        sawRestartActive_    = false;
        restartCmdDone_      = false;
        restartCmdResult_    = BETTERINQ_PENDING;
        restartInactiveMs_   = 0ULL;

        std::uint64_t reqId  = 0ULL;
        std::int32_t  apiErr = BETTERINQ_OK;
        if (!betterInq_.RequestResetOnly(&reqId, &apiErr)) {
            const bool retryable = (apiErr == BETTERINQ_ERR_BUSY ||
                                    apiErr == BETTERINQ_ERR_NOT_LINKED ||
                                    apiErr == BETTERINQ_ERR_RATE_LIMITED);
            if (retryable && restartRetryCount_ < 8U) {
                ++restartRetryCount_;
                restartNextRetryMs_ = nowMs + 350ULL;
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] BetterINQ RequestResetOnly returned %s -> retrying (%u/8) in 350ms",
                               BetterInqClient::ResultName(apiErr), restartRetryCount_);
                }
                return;
            }
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] BetterINQ RequestResetOnly FAILED: %s",
                           BetterInqClient::ResultName(apiErr));
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] Return-to-Hub failed: %s",
                                       BetterInqClient::ResultName(apiErr));
            }
            AbortRestartOnMainThread(mhMain, "ABORTED_BIQ_RESET_HUB_FAIL", BetterInqClient::ResultName(apiErr));
            return;
        }

        restartReqId_       = reqId;
        restartCmdIssuedMs_ = nowMs;
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] BetterINQ RequestResetOnly accepted (reqId=%llu) -> WaitingHubReturn",
                       static_cast<unsigned long long>(reqId));
        }
        SetRestartStage(RestartStage::WaitingHubReturn);
        shmDirty_.store(true, std::memory_order_release);
        return;
    }

    if (curStage == RestartStage::WaitingHubReturn) {
        if (!restartCmdDone_ && restartReqId_ != 0ULL) {
            BetterINQ_CommandStatus cmdSt{};
            if (betterInq_.PollCommandStatus(restartReqId_, cmdSt)) {
                if (cmdSt.state == BETTERINQ_CMD_COMPLETED && cmdSt.result == BETTERINQ_OK) {
                    restartCmdDone_   = true;
                    restartCmdResult_ = cmdSt.result;
                } else if (cmdSt.state == BETTERINQ_CMD_FAILED ||
                           (cmdSt.state == BETTERINQ_CMD_COMPLETED && cmdSt.result != BETTERINQ_OK)) {
                    restartCmdDone_   = true;
                    restartCmdResult_ = cmdSt.result;
                    const bool retryable = (cmdSt.result == BETTERINQ_ERR_BUSY ||
                                            cmdSt.result == BETTERINQ_ERR_NOT_LINKED);
                    if (retryable && restartRetryCount_ < 8U) {
                        ++restartRetryCount_;
                        restartNextRetryMs_ = nowMs + 350ULL;
                        restartReqId_       = 0ULL;
                        SetRestartStage(RestartStage::ResetToHub);
                        return;
                    }
                    if (host_ && host_->Log) {
                        host_->Log(selfId_, "[tas] BetterINQ ResetOnly async FAILED: %s",
                                   BetterInqClient::ResultName(cmdSt.result));
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync("[tas] Return-to-Hub async failed: %s",
                                               BetterInqClient::ResultName(cmdSt.result));
                    }
                    AbortRestartOnMainThread(mhMain, "ABORTED_BIQ_RESET_HUB_ASYNC_FAIL",
                                             BetterInqClient::ResultName(cmdSt.result));
                    return;
                }
            }
        }

        if (biSt.restartStage > 0) {
            sawRestartActive_  = true;
            restartInactiveMs_ = 0ULL;
        }
        if (leaveEv || !inQuest || isLoading || ptrDiff || biSt.stage == 1U) {
            sawHubReturnLeave_ = true;
        }

        if (sawHubReturnLeave_ && !inQuest && !isLoading &&
            biSt.stage == 1U && biSt.restartStage == 0 &&
            biSt.characterLinked && biSt.startupReady) {
            lastAppliedBiqSetId_    = -1;
            restartStartMs_         = nowMs;
            restartRetryCount_      = 0U;
            restartAbortRetryCount_ = 0U;
            restartNextRetryMs_     = 0ULL;
            restartReqId_           = 0ULL;
            restartCmdDone_         = false;
            restartCmdResult_       = BETTERINQ_PENDING;
            restartInactiveMs_      = 0ULL;
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Returned to Hub (stage=1) -> applying BetterINQ set #%d ('%s')...",
                           restartResolvedBiqSetId_, restartResolvedBiqSetName_.c_str());
            }
            SetRestartStage(RestartStage::HubApplyLoadout);
            shmDirty_.store(true, std::memory_order_release);
            return;
        }

        if (restartCmdDone_ && restartCmdResult_ == BETTERINQ_OK &&
            biSt.restartStage == 0 && !isLoading && !sawHubReturnLeave_) {
            const std::uint64_t stallLimitMs = sawRestartActive_ ? 1000ULL : 2500ULL;
            if (restartInactiveMs_ == 0ULL) {
                restartInactiveMs_ = nowMs;
            } else if ((nowMs - restartInactiveMs_) >= stallLimitMs) {
                if (restartAbortRetryCount_ < 3U) {
                    ++restartAbortRetryCount_;
                    restartNextRetryMs_ = nowMs + 400ULL;
                    restartReqId_       = 0ULL;
                    restartCmdDone_     = false;
                    restartCmdResult_   = BETTERINQ_PENDING;
                    restartInactiveMs_  = 0ULL;
                    sawRestartActive_   = false;
                    SetRestartStage(RestartStage::ResetToHub);
                    return;
                }
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] Return-to-Hub stalled after %u retries (stage=%u).",
                               restartAbortRetryCount_, biSt.stage);
                }
                if (host_ && host_->ChatPrintfAsync) {
                    host_->ChatPrintfAsync("[tas] Return-to-Hub stalled after %u retries.", restartAbortRetryCount_);
                }
                AbortRestartOnMainThread(mhMain, "ABORTED_BIQ_HUB_RETURN_STALL",
                                         "BetterINQ ResetOnly stalled without returning to Hub");
            }
        } else {
            restartInactiveMs_ = 0ULL;
        }
        return;
    }

    if (curStage == RestartStage::HubApplyLoadout) {
        if (!biSt.characterLinked || !biSt.startupReady || isLoading || biSt.restartStage != 0 ||
            nowMs < restartNextRetryMs_) {
            return;
        }
        // Strict safety guard: NEVER call QueueSet outside Gathering Hub (prevents 0x141E033A3 crash!).
        if (inQuest || biSt.stage != 1U) {
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] HubApplyLoadout aborted: not in Hub (inQuest=%d, stage=%u).",
                           inQuest ? 1 : 0, biSt.stage);
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] Loadout apply aborted: not in Gathering Hub (stage=%u).", biSt.stage);
            }
            AbortRestartOnMainThread(mhMain, "ABORTED_BIQ_NOT_IN_HUB",
                                     "Refused to call QueueSet outside Gathering Hub");
            return;
        }

        std::uint64_t reqId  = 0ULL;
        std::int32_t  apiErr = BETTERINQ_OK;
        bool issuedOk = false;
        if (restartHubPouchRefillOnly_) {
            if ((restartHubRefillItemStore_ > 0 || restartHubRefillFood_ > 0) &&
                betterInq_.SupportsApplyLoadout()) {
                BetterINQ_LoadoutParams lp{};
                lp.structSize = sizeof(BetterINQ_LoadoutParams);
                lp.equip      = 0; // STRICTLY 0: never swap gear in item-only refill mode!
                lp.item       = restartHubRefillItemStore_;
                lp.food       = restartHubRefillFood_;
                lp.flags      = 0U;
                if (lp.item > 0) {
                    lp.flags |= BETTERINQ_LOADOUT_ITEM_IS_STORE | BETTERINQ_LOADOUT_SET_LINK_RADIAL;
                    if (restartHubRefillLinkRadial_) {
                        lp.flags |= BETTERINQ_LOADOUT_LINK_RADIAL;
                    }
                }
                issuedOk = betterInq_.RequestApplyLoadout(lp, &reqId, &apiErr);
            } else {
                issuedOk = betterInq_.RequestPouchRefill(&reqId, &apiErr);
            }
        } else {
            issuedOk = betterInq_.RequestQueueSet(restartResolvedBiqSetId_, &reqId, &apiErr);
        }

        if (!issuedOk) {
            const bool retryable = (apiErr == BETTERINQ_ERR_BUSY ||
                                    apiErr == BETTERINQ_ERR_NOT_LINKED ||
                                    apiErr == BETTERINQ_ERR_RATE_LIMITED);
            if (retryable && restartRetryCount_ < 8U) {
                ++restartRetryCount_;
                restartNextRetryMs_ = nowMs + 350ULL;
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] BetterINQ %s returned %s -> retrying (%u/8) in 350ms",
                               restartHubPouchRefillOnly_ ? "HubPouchRefill" : "RequestQueueSet",
                               BetterInqClient::ResultName(apiErr), restartRetryCount_);
                }
                return;
            }
            if (restartHubPouchRefillOnly_) {
                // Non-fatal fallback: never block departure if item pouch refill is unavailable/empty!
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Hub item pouch refill skipped (%s; item=#%d, food=%d) -> proceeding directly to Q%u.",
                               BetterInqClient::ResultName(apiErr), restartHubRefillItemStore_,
                               restartHubRefillFood_, restartQuestId_);
                }
                restartHubPouchRefillOnly_ = false;
                restartLoadoutPrepared_    = true;
                restartRetryCount_         = 0U;
                restartNextRetryMs_        = 0ULL;
                SetRestartStage(RestartStage::IssueRequest);
                shmDirty_.store(true, std::memory_order_release);
                return;
            }
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] BetterINQ RequestQueueSet(#%d) FAILED: %s",
                           restartResolvedBiqSetId_, BetterInqClient::ResultName(apiErr));
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] Hub loadout apply (#%d) failed: %s",
                                       restartResolvedBiqSetId_, BetterInqClient::ResultName(apiErr));
            }
            AbortRestartOnMainThread(mhMain, "ABORTED_BIQ_QUEUE_SET_FAIL", BetterInqClient::ResultName(apiErr));
            return;
        }

        restartReqId_            = reqId;
        restartCmdIssuedMs_      = nowMs;
        restartCmdDone_          = false;
        restartCmdResult_        = BETTERINQ_PENDING;
        hubLoadoutSettleStartMs_ = 0ULL;
        if (host_ && host_->Log) {
            if (restartHubPouchRefillOnly_) {
                host_->Log(selfId_,
                           "[tas] BetterINQ Hub item pouch refill accepted (reqId=%llu, item=#%d, food=%d, equip=0) -> WaitingHubLoadout",
                           static_cast<unsigned long long>(reqId), restartHubRefillItemStore_, restartHubRefillFood_);
            } else {
                host_->Log(selfId_,
                           "[tas] BetterINQ RequestQueueSet(#%d '%s') accepted (reqId=%llu) -> WaitingHubLoadout",
                           restartResolvedBiqSetId_, restartResolvedBiqSetName_.c_str(),
                           static_cast<unsigned long long>(reqId));
            }
        }
        SetRestartStage(RestartStage::WaitingHubLoadout);
        shmDirty_.store(true, std::memory_order_release);
        return;
    }

    if (curStage == RestartStage::WaitingHubLoadout) {
        if (!restartCmdDone_ && restartReqId_ != 0ULL) {
            BetterINQ_CommandStatus cmdSt{};
            if (betterInq_.PollCommandStatus(restartReqId_, cmdSt)) {
                if (cmdSt.state == BETTERINQ_CMD_COMPLETED && cmdSt.result == BETTERINQ_OK) {
                    restartCmdDone_   = true;
                    restartCmdResult_ = cmdSt.result;
                } else if (cmdSt.state == BETTERINQ_CMD_FAILED ||
                           (cmdSt.state == BETTERINQ_CMD_COMPLETED && cmdSt.result != BETTERINQ_OK)) {
                    restartCmdDone_   = true;
                    restartCmdResult_ = cmdSt.result;
                    const bool retryable = (cmdSt.result == BETTERINQ_ERR_BUSY ||
                                            cmdSt.result == BETTERINQ_ERR_NOT_LINKED);
                    if (retryable && restartRetryCount_ < 8U) {
                        ++restartRetryCount_;
                        restartNextRetryMs_ = nowMs + 350ULL;
                        restartReqId_       = 0ULL;
                        SetRestartStage(RestartStage::HubApplyLoadout);
                        return;
                    }
                    if (restartHubPouchRefillOnly_) {
                        if (host_ && host_->Log) {
                            host_->Log(selfId_,
                                       "[tas] Hub item pouch refill async skipped (%s) -> proceeding directly to Q%u.",
                                       BetterInqClient::ResultName(cmdSt.result), restartQuestId_);
                        }
                        restartHubPouchRefillOnly_ = false;
                        restartLoadoutPrepared_    = true;
                        restartRetryCount_         = 0U;
                        restartNextRetryMs_        = 0ULL;
                        restartReqId_              = 0ULL;
                        restartCmdDone_            = false;
                        restartCmdResult_          = BETTERINQ_PENDING;
                        SetRestartStage(RestartStage::IssueRequest);
                        shmDirty_.store(true, std::memory_order_release);
                        return;
                    }
                    if (host_ && host_->Log) {
                        host_->Log(selfId_, "[tas] BetterINQ RequestQueueSet(#%d) async FAILED: %s",
                                   restartResolvedBiqSetId_, BetterInqClient::ResultName(cmdSt.result));
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync("[tas] Hub loadout apply (#%d) async failed: %s",
                                               restartResolvedBiqSetId_, BetterInqClient::ResultName(cmdSt.result));
                    }
                    AbortRestartOnMainThread(mhMain, "ABORTED_BIQ_QUEUE_SET_ASYNC_FAIL",
                                             BetterInqClient::ResultName(cmdSt.result));
                    return;
                }
            }
        }

        if (restartCmdDone_ && restartCmdResult_ == BETTERINQ_OK) {
            if (isLoading || biSt.restartStage != 0) {
                hubLoadoutSettleStartMs_ = 0ULL;
                return;
            }
            if (hubLoadoutSettleStartMs_ == 0ULL) {
                hubLoadoutSettleStartMs_ = nowMs;
            }
            if ((nowMs - hubLoadoutSettleStartMs_) >= hubLoadoutSettleMs_) {
                const bool wasRefillOnly   = restartHubPouchRefillOnly_;
                if (!wasRefillOnly) {
                    lastAppliedBiqSetId_       = restartResolvedBiqSetId_;
                    lastObservedBiqActiveSet_  = restartResolvedBiqSetId_;
                    biqActiveSetPatchedToNone_ = false;
                    biqSawPatchedNone_         = false;
                }
                restartHubPouchRefillOnly_ = false;
                restartLoadoutPrepared_    = true;
                restartStartMs_            = nowMs;
                restartRetryCount_         = 0U;
                restartAbortRetryCount_    = 0U;
                restartNextRetryMs_        = 0ULL;
                restartReqId_              = 0ULL;
                restartCmdDone_            = false;
                restartCmdResult_          = BETTERINQ_PENDING;
                if (host_ && host_->Log) {
                    if (wasRefillOnly) {
                        host_->Log(selfId_,
                                   "[tas] Hub item pouch refill settled (item=#%d, food=%d, equip=0) -> departing Q%u (setId=-1)",
                                   restartHubRefillItemStore_, restartHubRefillFood_, restartQuestId_);
                    } else {
                        host_->Log(selfId_,
                                   "[tas] Hub BetterINQ set #%d ('%s') applied & settled -> departing Q%u (setId=-1)",
                                   restartResolvedBiqSetId_, restartResolvedBiqSetName_.c_str(), restartQuestId_);
                    }
                }
                SetRestartStage(RestartStage::IssueRequest);
                shmDirty_.store(true, std::memory_order_release);
            }
        }
        return;
    }

    if (curStage == RestartStage::WaitingLeave) {
        // 1. Poll async command status until terminal (`COMPLETED`/`FAILED`) (#110)
        if (!restartCmdDone_ && restartReqId_ != 0ULL) {
            BetterINQ_CommandStatus cmdSt{};
            if (betterInq_.PollCommandStatus(restartReqId_, cmdSt)) {
                if (cmdSt.state == BETTERINQ_CMD_COMPLETED && cmdSt.result == BETTERINQ_OK) {
                    restartCmdDone_   = true;
                    restartCmdResult_ = cmdSt.result;
                    if (host_ && host_->Log) {
                        host_->Log(selfId_, "[tas] BetterINQ cmd reqId=%llu COMPLETED (biqStage=%d)",
                                   static_cast<unsigned long long>(restartReqId_), biSt.restartStage);
                    }
                } else if (cmdSt.state == BETTERINQ_CMD_FAILED ||
                           (cmdSt.state == BETTERINQ_CMD_COMPLETED && cmdSt.result != BETTERINQ_OK)) {
                    restartCmdDone_   = true;
                    restartCmdResult_ = cmdSt.result;
                    const bool retryable = (cmdSt.result == BETTERINQ_ERR_BUSY ||
                                            cmdSt.result == BETTERINQ_ERR_NOT_LINKED);
                    if (retryable && restartRetryCount_ < 8U) {
                        ++restartRetryCount_;
                        restartNextRetryMs_ = nowMs + 350ULL;
                        restartReqId_       = 0ULL;
                        SetRestartStage(RestartStage::IssueRequest);
                        if (host_ && host_->Log) {
                            host_->Log(selfId_,
                                       "[tas] BetterINQ async cmd FAILED (%s) -> retrying (%u/8) in 350ms (preInQ=%d biqStage=%d startupReady=%u)",
                                       BetterInqClient::ResultName(cmdSt.result), restartRetryCount_,
                                       preRestartInQuest_ ? 1 : 0, biSt.restartStage,
                                       static_cast<unsigned>(biSt.startupReady));
                        }
                        return;
                    }
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] Restart FAILED (BetterINQ async %s, preInQ=%d biqStage=%d startupReady=%u retries=%u/%u).",
                                   BetterInqClient::ResultName(cmdSt.result),
                                   preRestartInQuest_ ? 1 : 0, biSt.restartStage,
                                   static_cast<unsigned>(biSt.startupReady),
                                   restartRetryCount_, restartAbortRetryCount_);
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync("[tas] Restart FAILED: BetterINQ async %s (retries=%u).",
                                               BetterInqClient::ResultName(cmdSt.result), restartRetryCount_);
                    }
                    AbortRestartOnMainThread(mhMain, "ABORTED_BIQ_ASYNC_FAIL", BetterInqClient::ResultName(cmdSt.result));
                    return;
                }
            }
        }

        if (biSt.restartStage > 0) {
            sawRestartActive_  = true;
            restartInactiveMs_ = 0ULL;
        }

        // 2. 1-shot progress toast nudge if restartStage stays at 1 for >=1.5s (#110)
        if (restartCmdDone_ && restartCmdResult_ == BETTERINQ_OK &&
            biSt.restartStage == 1 && !restartStage1NudgeSent_ &&
            (nowMs - restartCmdIssuedMs_) >= 1500ULL) {
            restartStage1NudgeSent_ = true;
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] BetterINQ restartStage=1 for >=1.5s (preInQ=%d); emitting progress toast.",
                           preRestartInQuest_ ? 1 : 0);
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] Waiting for BetterINQ quest departure (Q%u, stage=1)...",
                                       restartQuestId_);
            }
        }

        // 3. Hub vs In-Quest departure check (#110, #176 Bug A, #89): NEVER exit WaitingLeave on stale `!inQuest` from Hub;
        //    accept any entered `questId > 0U` from Hub so WaitingControl handles adoption or mismatch abort cleanly.
        const bool departed = preRestartInQuest_
            ? (leaveEv || !inQuest || isLoading || ptrDiff)
            : (isLoading || enterEv || (inQuest && questId > 0U) || ptrDiff);
        if (departed) {
            sawRestartLeave_           = true;
            sawLoadingAfterLeave_      = isLoading;
            sawLoadingFallToZero_      = false;
            sawSolidLoadingAfterLeave_ = isSolidLoading;
            sawSolidLoadingExit_       = false;
            const std::uintptr_t cmdCtrl = cachedMainCmdCtrl_.load(std::memory_order_acquire);
            const bool gateNotLoading = restartUseEarlyCtrlAnchor_ ? (!isSolidLoading) : (!isLoading);
            prevCmdAllowed_ = (gateNotLoading && inQuest) &&
                              CheckPlayerControllableSEH(exeBase_, exeEnd_, curPl, cmdCtrl);
            waitingControlPlTicks_ = 0U;
            SetRestartStage(RestartStage::WaitingControl);
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Restart departed (preInQ=%d leaveEv=%d enterEv=%d inQuest=%d qid=%u nativeLoad=%d(disp=%u,ok=%d) biqLoad=%u ptrDiff=%d anchor=%s) -> WaitingControl",
                           preRestartInQuest_ ? 1 : 0, leaveEv ? 1 : 0, enterEv ? 1 : 0,
                           inQuest ? 1 : 0, questId, nativeLoading ? 1 : 0, nativeDispState,
                           hasNativeLoading ? 1 : 0, static_cast<unsigned>(biSt.loading),
                           ptrDiff ? 1 : 0, restartUseEarlyCtrlAnchor_ ? "ctrl" : "post_load");
            }
            return;
        }

        // 4. Catch CantQ() & BetterINQ 12s RestartWatchdog aborts (`restartStage == 0`) with auto-retry (up to 3x)
        if (restartCmdDone_ && restartCmdResult_ == BETTERINQ_OK &&
            biSt.restartStage == 0 && !isLoading) {
            const std::uint64_t stallLimitMs =
                ComputeWaitingLeaveStallLimitMs(restartExternalBiq_, preRestartInQuest_, sawRestartActive_);
            if (restartInactiveMs_ == 0ULL) {
                restartInactiveMs_ = nowMs;
            } else if ((nowMs - restartInactiveMs_) >= stallLimitMs) {
                if (restartExternalBiq_) {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_, "[tas] External BetterINQ restart ended without leaving quest -> IDLE.");
                    }
                    if (host_ && host_->ChatPrintAsync) {
                        host_->ChatPrintAsync("[tas] BetterINQ restart cancelled -> recording stopped (IDLE).");
                    }
                    AbortRestartOnMainThread(mhMain, "ABORTED_EXT_BIQ_CANCELLED",
                                             "External BetterINQ restart cancelled");
                    return;
                }
                const bool wasSawAct = sawRestartActive_;
                if (restartAbortRetryCount_ < 3U) {
                    ++restartAbortRetryCount_;
                    restartNextRetryMs_ = nowMs + 400ULL;
                    restartReqId_       = 0ULL;
                    restartCmdDone_     = false;
                    restartCmdResult_   = BETTERINQ_PENDING;
                    restartInactiveMs_  = 0ULL;
                    sawRestartActive_   = false;
                    SetRestartStage(RestartStage::IssueRequest);
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] BetterINQ restartStage=0 stalled (%llums, sawAct=%d) -> auto-retrying (%u/3) in 400ms (preInQ=%d startupReady=%u)",
                                   static_cast<unsigned long long>(stallLimitMs),
                                   wasSawAct ? 1 : 0, restartAbortRetryCount_,
                                   preRestartInQuest_ ? 1 : 0, static_cast<unsigned>(biSt.startupReady));
                    }
                    return;
                }
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Restart aborted after %u retries: BetterINQ restartStage=0 without departure (preInQ=%d biqStage=%d startupReady=%u cmdDone=%d cmdRes=%s retries=%u/%u).",
                               restartAbortRetryCount_, preRestartInQuest_ ? 1 : 0, biSt.restartStage,
                               static_cast<unsigned>(biSt.startupReady), restartCmdDone_ ? 1 : 0,
                               BetterInqClient::ResultName(restartCmdResult_),
                               restartRetryCount_, restartAbortRetryCount_);
                }
                if (host_ && host_->ChatPrintfAsync) {
                    host_->ChatPrintfAsync(
                        "[tas] Restart aborted: BetterINQ returned to stage 0 after %u retries (preInQ=%d, cmd=%s).",
                        restartAbortRetryCount_, preRestartInQuest_ ? 1 : 0,
                        BetterInqClient::ResultName(restartCmdResult_));
                }
                AbortRestartOnMainThread(mhMain, "ABORTED_BIQ_STAGE0_STALL", "BetterINQ returned to stage 0 without departure");
            }
        } else {
            restartInactiveMs_ = 0ULL;
        }
        return;
    }

    if (curStage == RestartStage::WaitingControl) {
        // Defensive 1-shot warning if MHW native chat (`sMhGUI+0x146CA`) is open during WaitingControl (#199/#200)
        CheckAndWarnNativeChatOpenOnMainThread();

        if (isLoading) {
            sawLoadingAfterLeave_ = true;
        } else if (sawLoadingAfterLeave_) {
            sawLoadingFallToZero_ = true;
        }
        if (isSolidLoading) {
            sawSolidLoadingAfterLeave_ = true;
        } else if (sawSolidLoadingAfterLeave_) {
            sawSolidLoadingExit_ = true;
        }
        if (curPl != 0U && inQuest && !isSolidLoading) {
            ++waitingControlPlTicks_;
        }

        // Multiplayer guard during AutoRec/Record WaitingControl (#69): if 2nd player joins during load,
        // abort back to IDLE & restore native overrides immediately!
        // Skip Signal 2 (`sPlayer+0xAE48`) while `isLoading == true` so transient Hub/stage-teardown units
        // never false-positive; Signal 1 (`sNetwork+0x258` Quest Session) still catches MP immediately.
        char mpDiagWc[160]{};
        if (GetPostRestartAction() == PostRestartAction::Record &&
            CheckMultiplayerQuestNow(inQuest, nullptr, nullptr, /*allowPlayerUnitScan=*/!isLoading,
                                     mpDiagWc, sizeof(mpDiagWc))) {
            const bool wasAuto = autoRecActive_;
            autoRecMultiWarned_ = true;
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Multiplayer quest detected during WaitingControl — %s disabled for this quest (%s).",
                           wasAuto ? "Auto-Record" : "Manual Record", mpDiagWc);
            }
            if (host_ && host_->ChatPrintAsync) {
                host_->ChatPrintAsync(
                    wasAuto ? "[tas] Multiplayer quest detected — Auto-Record disabled for this quest."
                            : "[tas] Cannot record in multiplayer quest (solo only).");
            }
            AbortRestartOnMainThread(mhMain, "ABORTED_MULTIPLAYER", "Multiplayer quest detected");
            return;
        }

        // Bug A3 / Issue 1C failsafe (#114/#126/#127): if ANY restart action is in WaitingControl on an
        // already-ended quest (Clear/Fail countdown or Reward/Settlement screen) without having seen a
        // fresh load, abort immediately to IDLE so live reward-screen input can NEVER be locked out!
        {
            std::uint32_t wcQState     = 0U;
            std::uint32_t wcQStatus    = 0U;
            std::uint32_t wcQEndResult = 0U;
            const bool wcQuestEnded = ReadQuestEndedStateSEH(
                exeBase_, exeEnd_, gotBiSt, biSt, &wcQState, &wcQStatus, &wcQEndResult);
            if (ShouldAbortWaitingControlOnEndedQuest(GetPostRestartAction(), inQuest, isLoading,
                                                      sawLoadingAfterLeave_, wcQuestEnded)) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] WaitingControl aborted: quest already ended (post=%s, Q%u, st=%u/%u/%u, biqStage=%u) -> restoring native control (IDLE).",
                               PostRestartActionName(GetPostRestartAction()),
                               questId, wcQState, wcQStatus, wcQEndResult, gotBiSt ? biSt.stage : 0U);
                }
                AbortRestartOnMainThread(mhMain, "ABORTED_QUEST_ENDED",
                                         "Quest already ended (clear/reward screen)");
                return;
            }
        }

        bool inVillage = false;
        (void)ReadIsVillageSEH(exeBase_, exeEnd_, inVillage);

        // If an external Better-IN-Q restart or AutoRec was actually a Reset-Only back to Gathering Hub
        // (`inVillage` OR `biSt.stage == 1`, with `!inQuest && !isLoading && biSt.restartStage == 0`),
        // require a continuous Hub-idle settle window (`extBiqHubIdleMs_`, default 2.5s) before stopping to IDLE!
        // During an in-quest QuickRestart, Better-IN-Q clears `g.restartStage = 0` (`0x18001274F`) right as it clicks
        // Depart in stage=1, leaving a ~80-300ms transient `stage=1, restartStage=0, dispState=0` gap BEFORE the new
        // quest loading screen starts — an instant check would falsely abort QuickRestart re-recording!
        const bool biqIdleNow = !gotBiSt || (biSt.restartStage == 0);
        const bool inHubNow   = inVillage || (gotBiSt && biSt.stage == 1U);
        if ((restartExternalBiq_ || autoRecActive_) && sawRestartLeave_ && !inQuest && !isLoading &&
            inHubNow && biqIdleNow) {
            if (extBiqHubIdleSinceMs_ == 0ULL) {
                extBiqHubIdleSinceMs_ = nowMs;
            } else if ((nowMs - extBiqHubIdleSinceMs_) >= extBiqHubIdleMs_) {
                if (autoRecActive_) {
                    // Outgoing AutoRec frames were already saved to `tas\auto\` on reset trigger;
                    // NEVER save into user's manual `tapeName_` here! Just restore native Hub & stay armed.
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] AutoRec returned to Hub (village=%d stage=%u, %llums) -> restoring native Hub (IDLE, still armed).",
                                   inVillage ? 1 : 0, gotBiSt ? biSt.stage : 0U,
                                   static_cast<unsigned long long>(nowMs - extBiqHubIdleSinceMs_));
                    }
                    autoRecPrevInQuest_              = false;
                    autoRecPrevBiqRestartStage_      = gotBiSt ? biSt.restartStage : -1;
                    autoRecSuppressedUntilNextQuest_ = false;
                    AbortRestartOnMainThread(mhMain, "AUTOREC_RETURNED_HUB",
                                             "AutoRec returned to Hub");
                    return;
                }
                std::string activeTape;
                {
                    std::lock_guard<std::mutex> lk(stateMx_);
                    activeTape = tapeName_;
                }
                const std::uint32_t recFrames = frames_.size();
                if (recFrames > 0U) {
                    const bool savedOk = SaveTapeOnMainThread("");
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] External BetterINQ reset to Hub (village=%d stage=%u, %llums) -> %s '%s' (%uF) & stopping (IDLE).",
                                   inVillage ? 1 : 0, gotBiSt ? biSt.stage : 0U,
                                   static_cast<unsigned long long>(nowMs - extBiqHubIdleSinceMs_),
                                   savedOk ? "saved" : "SAVE FAILED for",
                                   activeTape.c_str(), recFrames);
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        if (savedOk) {
                            host_->ChatPrintfAsync("[tas] BetterINQ reset to Hub -> saved '%s' (%uF) & stopped (IDLE).",
                                                   activeTape.c_str(), recFrames);
                        } else {
                            host_->ChatPrintfAsync("[tas] BetterINQ reset to Hub -> ERROR saving '%s' (%uF); stopped (IDLE).",
                                                   activeTape.c_str(), recFrames);
                        }
                    }
                } else {
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] External BetterINQ stayed idle in Hub (village=%d stage=%u, %llums, 0F recorded) -> stopping (IDLE).",
                                   inVillage ? 1 : 0, gotBiSt ? biSt.stage : 0U,
                                   static_cast<unsigned long long>(nowMs - extBiqHubIdleSinceMs_));
                    }
                    if (host_ && host_->ChatPrintAsync) {
                        host_->ChatPrintAsync("[tas] BetterINQ returned to Hub (0F recorded) -> stopped (IDLE).");
                    }
                }
                AbortRestartOnMainThread(mhMain, "EXT_BIQ_RETURNED_HUB",
                                         "External BetterINQ returned to Hub");
                return;
            }
        } else {
            extBiqHubIdleSinceMs_ = 0ULL;
        }

        // Quest-ID match / adoption / clean mismatch abort guard (#89 Bug #1):
        //   - AutoRec / Manual Record / Pause adopt whichever quest ID was entered after departure.
        //   - Play / Verify10 adopt if entered quest matches tape metadata; otherwise abort cleanly after grace.
        {
            std::uint32_t tapeQid = 0U;
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                tapeQid = tapeMeta_.questId;
            }
            const PostRestartAction postAct = GetPostRestartAction();
            WaitingControlQuestInput qmIn{};
            qmIn.postAction        = postAct;
            qmIn.autoRecActive     = autoRecActive_;
            qmIn.inQuest           = inQuest;
            qmIn.inVillage         = inVillage;
            qmIn.isSolidLoading    = isSolidLoading;
            qmIn.sawRestartLeave   = sawRestartLeave_;
            qmIn.preRestartInQuest = preRestartInQuest_;
            qmIn.biqRestartActive  = gotBiSt && (biSt.restartStage != 0);
            qmIn.enteredQuestId    = questId;
            qmIn.expectedQuestId   = restartQuestId_;
            qmIn.tapeQuestId       = tapeQid;
            qmIn.mismatchElapsedMs = (questMismatchSinceMs_ > 0ULL && nowMs >= questMismatchSinceMs_)
                                       ? (nowMs - questMismatchSinceMs_)
                                       : 0ULL;
            qmIn.mismatchGraceMs   = questMismatchGraceMs_;

            const WaitingControlQuestAction qmAct = EvaluateWaitingControlQuestMatch(qmIn);
            if (qmAct == WaitingControlQuestAction::AdoptQuestId) {
                const std::uint32_t prevQid = restartQuestId_;
                restartQuestId_       = questId;
                questMismatchSinceMs_ = 0ULL;
                if (autoRecActive_) {
                    autoRecQuestId_ = questId;
                }
                if (host_ && host_->Log && prevQid != questId) {
                    host_->Log(selfId_,
                               "[tas] Adopted entered Q%u (requested Q%u, post=%s, autoRec=%d)",
                               questId, prevQid, PostRestartActionName(postAct), autoRecActive_ ? 1 : 0);
                }
            } else if (qmAct == WaitingControlQuestAction::WaitMismatch) {
                if (questMismatchSinceMs_ == 0ULL) {
                    questMismatchSinceMs_ = nowMs;
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] WaitingControl quest mismatch: entered Q%u, expected Q%u (tape Q%u, post=%s) — waiting %llums grace...",
                                   questId, restartQuestId_, tapeQid, PostRestartActionName(postAct),
                                   static_cast<unsigned long long>(questMismatchGraceMs_));
                    }
                }
            } else if (qmAct == WaitingControlQuestAction::AbortMismatch) {
                const std::uint32_t expQid = restartQuestId_;
                questMismatchSinceMs_ = 0ULL;
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Restart aborted: entered Q%u, expected Q%u (tape Q%u, post=%s) — check Studio Q field / BetterINQ set quest; returning to IDLE.",
                               questId, expQid, tapeQid, PostRestartActionName(postAct));
                }
                if (host_ && host_->ChatPrintfAsync) {
                    host_->ChatPrintfAsync(
                        "[tas] Quest mismatch: entered Q%u, expected Q%u — check Studio Q / BetterINQ set (aborted to IDLE).",
                        questId, expQid);
                }
                AbortRestartOnMainThread(mhMain, "ABORTED_QUEST_MISMATCH",
                                         "Entered quest ID did not match expected quest ID");
                return;
            } else {
                questMismatchSinceMs_ = 0ULL;
            }
        }

        // As soon as target quest is entered (even during loading fade-in), lock single-thread & 60Hz dt (#8 §2.C)
        if (inQuest && questId == restartQuestId_) {
            EnsureSingleThreadEnabled(mhMain);
        }

        const std::uintptr_t cam     = FindActiveCameraSEH(exeBase_, exeEnd_);
        const std::uintptr_t cmdCtrl = cachedMainCmdCtrl_.load(std::memory_order_acquire);
        const bool cmdTickFresh      = (cmdCtrl != 0U) &&
                                       (simTickCounter_.load(std::memory_order_acquire) -
                                        lastMainCmdCtrlTick_.load(std::memory_order_acquire) <= 2ULL);
        const bool cmdAllowed        = cmdTickFresh && CheckPlayerControllableSEH(exeBase_, exeEnd_, curPl, cmdCtrl);

        const bool eventDemoActive = IsEventDemoActiveSEH(exeBase_, exeEnd_, mhMain);
        const bool loadingCleared  = restartUseEarlyCtrlAnchor_ ? (!isSolidLoading) : (!isLoading);

        const bool baseReady = loadingCleared &&
                               !inVillage &&
                               (!restartUseEarlyCtrlAnchor_ || !eventDemoActive) &&
                               (biSt.restartStage == 0) &&
                               inQuest &&
                               (questId == restartQuestId_) &&
                               (curPl != 0U) &&
                               (cam != 0U);

        // Post-departure fresh-instance fence + rising-edge/post-load gate (#22 #1, #110 Hub-origin):
        // - `f0_anchor = "ctrl"` (all new recordings & blank Restart F0): latches on the true first
        //   controllable frame as soon as solid loading (`dispState 1/2`) & opening CG (`sEventDemo`) end,
        //   even while black fade-out (`dispState == 3`) is still playing (~17-18F earlier, matching native MHW!).
        // - `f0_anchor = "post_load"` (legacy .mtas compatibility): waits for `dispState == 0`.
        const bool freshInstanceProof = enterEv || leaveEv || ptrDiff || sawLoadingAfterLeave_ ||
                                        (!preRestartInQuest_ && inQuest && questId == restartQuestId_);
        const bool risingOrPostLoad   = restartUseEarlyCtrlAnchor_
                                          ? ((!prevCmdAllowed_) || sawSolidLoadingExit_)
                                          : ((!prevCmdAllowed_) || sawLoadingFallToZero_);

        if (baseReady && cmdAllowed && freshInstanceProof && risingOrPostLoad) {
            // Anchor A reached: exact first controllable sim frame in Camp
            ExecuteFrame0SyncBarrier(mhMain);
            return;
        }
        prevCmdAllowed_ = cmdAllowed;
    }
}

void TasEngine::AdvanceVerify10Trial(std::uintptr_t mhMain) noexcept {
    // Disable Turbo & restore Render-Skip IMMEDIATELY on trial completion BEFORE reporting / next restart (#129)
    const std::uint64_t endMs          = ::GetTickCount64();
    const bool          trialUsedTurbo = verify10TrialUsedTurbo_;
    const TasFfMode     trialFfMode    = verify10TrialFfMode_;
    const std::uint64_t trialSkipped   = (renderSkipCtrl_.SkippedFrameCount() >= verify10TrialSkipBase_)
                                           ? (renderSkipCtrl_.SkippedFrameCount() - verify10TrialSkipBase_)
                                           : 0ULL;
    ApplyTurboState(mhMain, false);
    renderSkipCtrl_.OnMainTick(RenderSkipTickInput{});
    renderSkipActive_.store(false, std::memory_order_release);

    const std::uint64_t rawElapsedMs = (verify10TrialStartMs_ > 0ULL && endMs >= verify10TrialStartMs_)
                                         ? (endMs - verify10TrialStartMs_)
                                         : 0ULL;
    const std::uint64_t elapsedMs    = (rawElapsedMs > 0ULL) ? rawElapsedMs : 1ULL;
    const std::size_t   curFrames    = verify10CurStream_.size();
    const double        realFps      = (static_cast<double>(curFrames) * 1000.0) / static_cast<double>(elapsedMs);
    const double        speedup      = realFps / static_cast<double>(GetTargetFps());
    const char*         modeTag      = trialUsedTurbo
                                         ? ((trialFfMode == TasFfMode::RenderSkip) ? "TURBO_SKIP" : "TURBO_RENDER")
                                         : "1x";
    const char*         chatModeTag  = trialUsedTurbo
                                         ? ((trialFfMode == TasFfMode::RenderSkip) ? "Turbo-Skip" : "Turbo-Render")
                                         : "1x";
    if (host_ && host_->Log && trialUsedTurbo) {
        host_->Log(selfId_, "[tas] verify trial %u turbo stats: mode=%s skipped=%llu/%zuF simFps=%.1f speedup=%.2fx",
                   verify10Trial_.load(std::memory_order_acquire) + 1U,
                   modeTag, static_cast<unsigned long long>(trialSkipped), curFrames, realFps, speedup);
    }

    const std::uint32_t curTrial    = verify10Trial_.load(std::memory_order_acquire);
    const std::uint32_t totalTrials = verify10TotalTrials_.load(std::memory_order_acquire);
    const std::uint32_t trialNo     = curTrial + 1U;
    if (!verify10HasRef_) {
        if (verify10RefFpCheckActive_) {
            if (!verify10RefFpDiffFound_) {
                if (verify10RefFpMatchedFrames_ == verify10RefFpTotalFrames_ && verify10RefFpTotalFrames_ > 0U) {
                    verify10RefFpStatus_ = RefFpStatus::Exact;
                    try {
                        char okBuf[128]{};
                        std::snprintf(okBuf, sizeof(okBuf), "EXACT 0-diff across %u/%uF vs .fp.bin",
                                      verify10RefFpMatchedFrames_, verify10RefFpTotalFrames_);
                        verify10RefFpDetail_ = okBuf;
                    } catch (...) {
                    }
                } else {
                    verify10RefFpStatus_ = RefFpStatus::Diff;
                    try {
                        char misBuf[128]{};
                        std::snprintf(misBuf, sizeof(misBuf), "frame_count_mismatch(matched=%u/%u, stream=%zu)",
                                      verify10RefFpMatchedFrames_, verify10RefFpTotalFrames_,
                                      verify10CurStream_.size());
                        verify10RefFpDetail_ = misBuf;
                    } catch (...) {
                    }
                }
            }
            verify10RefFpCheckActive_ = false;
        }
        verify10RefAnchorA_     = verify10CurAnchorA_;
        verify10RefArena_       = verify10CurArena_;
        verify10RefAnchorASnap_ = verify10CurAnchorASnap_;
        verify10RefArenaSnap_   = verify10CurArenaSnap_;
        verify10RefArenaFrame_  = verify10CurArenaFrame_;
        verify10HasRefArena_    = verify10CurHasArena_;
        verify10RefF0PreAnimDiag_ = verify10CurF0PreAnimDiag_;
        try {
            verify10RefStream_    = verify10CurStream_;
            verify10RefSnaps_     = verify10CurSnaps_;
            verify10RefAnimDiags_ = verify10CurAnimDiags_;
        } catch (...) {
        }
        verify10HasRef_ = true;
        verify10Passed_.store(1U, std::memory_order_release);

        char arenaBuf[48]{};
        if (verify10HasRefArena_) {
            std::snprintf(arenaBuf, sizeof(arenaBuf), "YES@F%u(0x%08X)",
                          verify10RefArenaFrame_, verify10RefArena_.stateHash32);
        } else {
            std::snprintf(arenaBuf, sizeof(arenaBuf), "N/A");
        }
        char repLine[384]{};
        std::snprintf(repLine, sizeof(repLine),
                      "[trial %u/%u] BASELINE %zuF mode=%s wall_ms=%llu fps=%.1f speedup=%.2fx AnchorA=0x%08X Arena=%s",
                      trialNo, totalTrials, verify10RefStream_.size(),
                      modeTag, static_cast<unsigned long long>(elapsedMs), realFps, speedup,
                      verify10RefAnchorA_.stateHash32, arenaBuf);
        try { verify10ReportLines_.push_back(repLine); } catch (...) {}

        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] verify [1/%u] BASELINE captured (%zuF, %s %.1f fps / %.2fx, wall=%llums, AnchorA=0x%08X, Arena=%s)",
                       totalTrials, verify10RefStream_.size(),
                       chatModeTag, realFps, speedup, static_cast<unsigned long long>(elapsedMs),
                       verify10RefAnchorA_.stateHash32, arenaBuf);
        }
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync("[tas] verify [1/%u] BASELINE captured (%zuF, %s %.1f fps / %.2fx, AnchorA=0x%08X, Arena=%s)",
                                   totalTrials, verify10RefStream_.size(),
                                   chatModeTag, realFps, speedup,
                                   verify10RefAnchorA_.stateHash32, arenaBuf);
        }
    } else {
        TasFingerprintDiff anchorDiff{};
        const bool anchorOk = CompareFingerprints(verify10RefAnchorA_, verify10CurAnchorA_, anchorDiff);

        TasFingerprintDiff arenaDiff{};
        bool arenaOk = true;
        if (verify10HasRefArena_ && verify10CurHasArena_) {
            arenaOk = CompareFingerprints(verify10RefArena_, verify10CurArena_, arenaDiff);
        } else if (verify10HasRefArena_ != verify10CurHasArena_) {
            arenaOk = false;
            std::snprintf(arenaDiff.message, sizeof(arenaDiff.message),
                          "Arena landing presence mismatch (ref=%d cur=%d)",
                          verify10HasRefArena_ ? 1 : 0, verify10CurHasArena_ ? 1 : 0);
        }

        const TasBatchDiffReport streamRep = DiffFingerprintSeries(
            verify10RefStream_.data(), verify10RefStream_.size(),
            verify10CurStream_.data(), verify10CurStream_.size());

        // Scan entire stream for first gameplay diff (`cause != HASH_ONLY_SUBTLE` or pos delta > 0.01f)
        // and final-frame comparison (`F[N-1]` ref vs cur) (#117).
        const std::size_t nComp = (verify10RefStream_.size() < verify10CurStream_.size())
                                    ? verify10RefStream_.size()
                                    : verify10CurStream_.size();
        const bool lenMismatch = (verify10RefStream_.size() != verify10CurStream_.size());
        std::uint32_t totalDiffFrames    = 0U;
        std::uint32_t gameplayDiffFrames = 0U;
        bool hasGameplayDiff             = false;
        std::uint32_t firstGameplayIdx   = 0U;
        TasFingerprintDiff firstGameplayDiff{};
        for (std::size_t i = 0U; i < nComp; ++i) {
            TasFingerprintDiff fd{};
            if (!CompareFingerprints(verify10RefStream_[i], verify10CurStream_[i], fd)) {
                ++totalDiffFrames;
                const float plDx = std::fabs(verify10RefStream_[i].plPos[0] - verify10CurStream_[i].plPos[0]);
                const float plDy = std::fabs(verify10RefStream_[i].plPos[1] - verify10CurStream_[i].plPos[1]);
                const float plDz = std::fabs(verify10RefStream_[i].plPos[2] - verify10CurStream_[i].plPos[2]);
                const float emDx = std::fabs(verify10RefStream_[i].emPos[0] - verify10CurStream_[i].emPos[0]);
                const float emDy = std::fabs(verify10RefStream_[i].emPos[1] - verify10CurStream_[i].emPos[1]);
                const float emDz = std::fabs(verify10RefStream_[i].emPos[2] - verify10CurStream_[i].emPos[2]);
                const bool posDeltaGt = (plDx > 0.01f || plDy > 0.01f || plDz > 0.01f ||
                                         emDx > 0.01f || emDy > 0.01f || emDz > 0.01f);
                if (fd.cause != TasDesyncCause::HashOnlySubtle || posDeltaGt) {
                    ++gameplayDiffFrames;
                    if (!hasGameplayDiff) {
                        hasGameplayDiff   = true;
                        firstGameplayIdx  = static_cast<std::uint32_t>(i);
                        firstGameplayDiff = fd;
                    }
                }
            }
        }

        const bool hasFinalFrame = (nComp > 0U);
        const std::uint32_t finalIdx = hasFinalFrame ? static_cast<std::uint32_t>(nComp - 1U) : 0U;
        TasFingerprintDiff finalDiff{};
        const bool finalExact = hasFinalFrame &&
            CompareFingerprints(verify10RefStream_[finalIdx], verify10CurStream_[finalIdx], finalDiff);
        const char* finalTag = !hasFinalFrame ? "N/A"
                             : finalExact ? "EXACT"
                             : (finalDiff.cause == TasDesyncCause::HashOnlySubtle ? "HASH_ONLY_SUBTLE" : "DIFF");

        const bool trialOk = anchorOk && arenaOk && streamRep.allMatch;
        if (trialOk) {
            verify10Passed_.fetch_add(1U, std::memory_order_acq_rel);
            char repLine[512]{};
            std::snprintf(repLine, sizeof(repLine),
                          "[trial %u/%u] PASS 0-diff across %uF mode=%s wall_ms=%llu fps=%.1f speedup=%.2fx AnchorA=0x%08X Arena=%s | gameplay_diff=NONE (final F%u %s)",
                          trialNo, totalTrials, streamRep.comparedFrames,
                          modeTag, static_cast<unsigned long long>(elapsedMs), realFps, speedup,
                          verify10CurAnchorA_.stateHash32,
                          verify10CurHasArena_ ? "YES" : "N/A",
                          finalIdx, finalTag);
            try { verify10ReportLines_.push_back(repLine); } catch (...) {}

            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] verify [%u/%u] PASS (0-diff across %uF, %s %.1f fps / %.2fx, wall=%llums, AnchorA=0x%08X)",
                           trialNo, totalTrials, streamRep.comparedFrames,
                           chatModeTag, realFps, speedup, static_cast<unsigned long long>(elapsedMs),
                           verify10CurAnchorA_.stateHash32);
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] verify [%u/%u] PASS (0-diff across %uF, %s %.1f fps / %.2fx, AnchorA=0x%08X)",
                                       trialNo, totalTrials, streamRep.comparedFrames,
                                       chatModeTag, realFps, speedup,
                                       verify10CurAnchorA_.stateHash32);
            }
        } else {
            const char* reason = !anchorOk ? anchorDiff.message
                               : !arenaOk  ? arenaDiff.message
                                           : streamRep.firstDiff.message;
            const std::uint32_t divIdx = !anchorOk ? 0U
                                       : (!arenaOk && verify10CurHasArena_) ? verify10CurArenaFrame_
                                       : streamRep.firstDivergeIdx;

            char fieldDiffBuf[512]{};
            bool hasSnapPair = false;
            if (!anchorOk) {
                (void)FormatSnapshotFieldDiff(verify10RefAnchorASnap_, verify10CurAnchorASnap_,
                                              fieldDiffBuf, sizeof(fieldDiffBuf));
                hasSnapPair = true;
            } else if (!arenaOk && verify10HasRefArena_ && verify10CurHasArena_) {
                (void)FormatSnapshotFieldDiff(verify10RefArenaSnap_, verify10CurArenaSnap_,
                                              fieldDiffBuf, sizeof(fieldDiffBuf));
                hasSnapPair = true;
            } else if (divIdx < verify10RefSnaps_.size() && divIdx < verify10CurSnaps_.size()) {
                (void)FormatSnapshotFieldDiff(verify10RefSnaps_[divIdx], verify10CurSnaps_[divIdx],
                                              fieldDiffBuf, sizeof(fieldDiffBuf));
                hasSnapPair = true;
            }

            if (host_ && host_->ChatPrintfAsync) {
                if (hasSnapPair && fieldDiffBuf[0] != '\0') {
                    host_->ChatPrintfAsync("[tas] verify [%u/%u] DIFF (%s %.1f fps / %.2fx, anchor=%d arena=%d): %s | fields: %s",
                                           trialNo, totalTrials, chatModeTag, realFps, speedup,
                                           anchorOk ? 1 : 0, arenaOk ? 1 : 0,
                                           reason, fieldDiffBuf);
                } else {
                    host_->ChatPrintfAsync("[tas] verify [%u/%u] DIFF (%s %.1f fps / %.2fx, anchor=%d arena=%d): %s",
                                           trialNo, totalTrials, chatModeTag, realFps, speedup,
                                           anchorOk ? 1 : 0, arenaOk ? 1 : 0, reason);
                }
            }
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] verify [%u/%u] DIFF (%s %.1f fps / %.2fx, wall=%llums, anchor=%d arena=%d): %s | fields: %s",
                           trialNo, totalTrials, chatModeTag, realFps, speedup,
                           static_cast<unsigned long long>(elapsedMs),
                           anchorOk ? 1 : 0, arenaOk ? 1 : 0,
                           reason, hasSnapPair ? fieldDiffBuf : "<no snapshot>");
            }

            // Append detailed baseline vs trial F-1/F snapshots, Emote/Cam hex diagnostics,
            // gameplay_diff & final-frame summary for verify10_report.txt (#57 #3, #117, #129)
            try {
            std::string entry;
            char hdr[896]{};
            std::snprintf(hdr, sizeof(hdr),
                          "[trial %u/%u] DIFF anchor=%d arena=%d idx=%u cause=%s mode=%s wall_ms=%llu fps=%.1f speedup=%.2fx | %s\n  fields: %s",
                          trialNo, totalTrials, anchorOk ? 1 : 0, arenaOk ? 1 : 0,
                          divIdx,
                          DesyncCauseName(!anchorOk ? anchorDiff.cause : (!arenaOk ? arenaDiff.cause : streamRep.firstDiff.cause)),
                          modeTag, static_cast<unsigned long long>(elapsedMs), realFps, speedup,
                          reason,
                          hasSnapPair ? fieldDiffBuf : "<no snapshot>");
            entry = hdr;

            char sLine[512]{};
            if (divIdx > 0U && (divIdx - 1U) < verify10RefSnaps_.size() && (divIdx - 1U) < verify10CurSnaps_.size()) {
                FormatSnapshotSummaryLine(verify10RefSnaps_[divIdx - 1U], sLine, sizeof(sLine));
                entry += "\n  ref[F-1]: ";
                entry += sLine;
                FormatSnapshotSummaryLine(verify10CurSnaps_[divIdx - 1U], sLine, sizeof(sLine));
                entry += "\n  cur[F-1]: ";
                entry += sLine;
            }
            if (divIdx < verify10RefSnaps_.size() && divIdx < verify10CurSnaps_.size()) {
                FormatSnapshotSummaryLine(verify10RefSnaps_[divIdx], sLine, sizeof(sLine));
                entry += "\n  ref[F  ]: ";
                entry += sLine;
                FormatSnapshotSummaryLine(verify10CurSnaps_[divIdx], sLine, sizeof(sLine));
                entry += "\n  cur[F  ]: ";
                entry += sLine;
            }

            // 1-shot read-only Emote / Turn / Camera IIR / Clock hex diagnostics at F-1 & F (#116/#117)
            char dLine[2048]{};
            if (divIdx > 0U && (divIdx - 1U) < verify10RefSnaps_.size() && (divIdx - 1U) < verify10CurSnaps_.size()) {
                (void)FormatEmoteCamDiagDiff(verify10RefSnaps_[divIdx - 1U].diag,
                                             verify10CurSnaps_[divIdx - 1U].diag,
                                             dLine, sizeof(dLine));
                entry += "\n  diag[F-1]: ";
                entry += dLine;
            }
            if (!anchorOk) {
                (void)FormatEmoteCamDiagDiff(verify10RefAnchorASnap_.diag,
                                             verify10CurAnchorASnap_.diag,
                                             dLine, sizeof(dLine));
                entry += "\n  diag[F  ]: ";
                entry += dLine;
            } else if (divIdx < verify10RefSnaps_.size() && divIdx < verify10CurSnaps_.size()) {
                (void)FormatEmoteCamDiagDiff(verify10RefSnaps_[divIdx].diag,
                                             verify10CurSnaps_[divIdx].diag,
                                             dLine, sizeof(dLine));
                entry += "\n  diag[F  ]: ";
                entry += dLine;
            }

            // Read-only Animation / SyncBlend Layer-0 diff at F0_pre, F-1 & F
            char aLine[3072]{};
            if (verify10RefF0PreAnimDiag_.hasDiag != 0U || verify10CurF0PreAnimDiag_.hasDiag != 0U) {
                (void)FormatAnimDiagDiff(verify10RefF0PreAnimDiag_, verify10CurF0PreAnimDiag_, aLine, sizeof(aLine));
                entry += "\n  anim[F0_pre]: ";
                entry += aLine;
            }
            if (divIdx > 0U && (divIdx - 1U) < verify10RefAnimDiags_.size() && (divIdx - 1U) < verify10CurAnimDiags_.size()) {
                (void)FormatAnimDiagDiff(verify10RefAnimDiags_[divIdx - 1U],
                                         verify10CurAnimDiags_[divIdx - 1U],
                                         aLine, sizeof(aLine));
                entry += "\n  anim[F-1]: ";
                entry += aLine;
            }
            if (divIdx < verify10RefAnimDiags_.size() && divIdx < verify10CurAnimDiags_.size()) {
                (void)FormatAnimDiagDiff(verify10RefAnimDiags_[divIdx],
                                         verify10CurAnimDiags_[divIdx],
                                         aLine, sizeof(aLine));
                entry += "\n  anim[F  ]: ";
                entry += aLine;
            }

            // Post-diff gameplay summary + final-frame comparison (#117)
            char gpBuf[768]{};
            if (!hasGameplayDiff && !lenMismatch) {
                std::snprintf(gpBuf, sizeof(gpBuf),
                              "\n  gameplay_diff: NONE (diffFrames=%u/%zu all HASH_ONLY_SUBTLE; final F%u %s)",
                              totalDiffFrames, nComp, finalIdx, finalTag);
            } else if (!hasGameplayDiff && lenMismatch) {
                std::snprintf(gpBuf, sizeof(gpBuf),
                              "\n  gameplay_diff: LENGTH_MISMATCH (ref=%zuF cur=%zuF; diffFrames=%u/%zu; final F%u %s)",
                              verify10RefStream_.size(), verify10CurStream_.size(),
                              totalDiffFrames, nComp, finalIdx, finalTag);
            } else {
                std::snprintf(gpBuf, sizeof(gpBuf),
                              "\n  gameplay_diff: @F%u (%s: %s | diffFrames=%u/%zu gameplayFrames=%u; final F%u %s)",
                              firstGameplayIdx, DesyncCauseName(firstGameplayDiff.cause),
                              firstGameplayDiff.message, totalDiffFrames, nComp,
                              gameplayDiffFrames, finalIdx, finalTag);
            }
            entry += gpBuf;

            if (hasGameplayDiff && firstGameplayIdx != divIdx &&
                firstGameplayIdx < verify10RefSnaps_.size() && firstGameplayIdx < verify10CurSnaps_.size()) {
                char gpFieldBuf[512]{};
                (void)FormatSnapshotFieldDiff(verify10RefSnaps_[firstGameplayIdx],
                                              verify10CurSnaps_[firstGameplayIdx],
                                              gpFieldBuf, sizeof(gpFieldBuf));
                entry += "\n  gameplay_fields: ";
                entry += gpFieldBuf;
            }

            if (hasFinalFrame) {
                if (finalExact) {
                    std::snprintf(gpBuf, sizeof(gpBuf),
                                  "\n  final[F%u]: EXACT (stateHash32=0x%08X)",
                                  finalIdx, verify10CurStream_[finalIdx].stateHash32);
                    entry += gpBuf;
                } else {
                    char finFieldBuf[512]{};
                    bool hasFinSnap = (finalIdx < verify10RefSnaps_.size() && finalIdx < verify10CurSnaps_.size());
                    if (hasFinSnap) {
                        (void)FormatSnapshotFieldDiff(verify10RefSnaps_[finalIdx],
                                                      verify10CurSnaps_[finalIdx],
                                                      finFieldBuf, sizeof(finFieldBuf));
                    }
                    std::snprintf(gpBuf, sizeof(gpBuf),
                                  "\n  final[F%u]: %s (%s | fields: %s)",
                                  finalIdx, finalTag, finalDiff.message,
                                  hasFinSnap ? finFieldBuf : "<no snapshot>");
                    entry += gpBuf;
                }
            }

            verify10ReportLines_.push_back(std::move(entry));
            } catch (...) {
            }
        }
    }

    {
        std::string swspMode;
        SweetspotStats swspSt{};
        GetSweetspotSnapshot(swspMode, swspSt);
        if (swspMode != "vanilla" && host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Sweetspot summary (trial %u/%u): mode='%s' mixed=%llu sweet=%llu normal=%llu cursor=%llu",
                       trialNo, totalTrials, swspMode.c_str(),
                       static_cast<unsigned long long>(swspSt.mixedTieBreaks),
                       static_cast<unsigned long long>(swspSt.sweetWins),
                       static_cast<unsigned long long>(swspSt.normalWins),
                       static_cast<unsigned long long>(swspSt.seqCursor));
        }
    }

    const std::uint32_t nextTrial = verify10Trial_.fetch_add(1U, std::memory_order_acq_rel) + 1U;
    const bool finished = (nextTrial >= totalTrials);
    WriteVerify10ReportFile(/*announceToChat=*/finished, finished ? "COMPLETE" : "IN_PROGRESS");
    if (finished) {
        const std::uint32_t passedCnt = verify10Passed_.load(std::memory_order_acquire);
        const bool trialsAllPassed    = (passedCnt == totalTrials);
        const bool refFpOk            = (!verify10RequireRefFp_) || (verify10RefFpStatus_ == RefFpStatus::Exact);
        const bool allPassed          = trialsAllPassed && refFpOk;
        const char* refStatusStr      = RefFpStatusName(verify10RefFpStatus_);
        const std::uint32_t refM      = verify10RefFpMatchedFrames_;
        const std::uint32_t refT      = verify10RefFpTotalFrames_;
        const bool reqRef             = verify10RequireRefFp_;
        verify10Active_.store(false, std::memory_order_release);
        hasActiveInjectFrame_.store(false, std::memory_order_release);
        if (trialsAllPassed && !verify10RefStream_.empty() && verify10RefStream_.size() == frames_.size()) {
            try {
                recFingerprints_ = verify10RefStream_;
                recFpCount_.store(static_cast<std::uint32_t>(recFingerprints_.size()), std::memory_order_release);
                if (verify10RefSnaps_.size() == frames_.size()) recSnaps_ = verify10RefSnaps_;
            } catch (...) {
            }
        }
        RestoreAllEngineOverrides(mhMain);
        mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] verify COMPLETE: %u/%u exact matches (%s) | RefFp=%s (%u/%u)%s",
                       passedCnt, totalTrials,
                       allPassed ? "PASS" : "DIVERGED",
                       refStatusStr, refM, refT,
                       reqRef ? " [required]" : "");
        }
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync("[tas] verify COMPLETE: %u/%u exact matches (%s) | RefFp=%s (%u/%u).",
                                   passedCnt, totalTrials,
                                   allPassed ? "PASS" : "DIVERGED",
                                   refStatusStr, refM, refT);
        }
        TriggerAutoVerifyExitIfArmed(mhMain, allPassed, "COMPLETE");
        return;
    }

    // Kick off next restart cleanly (reuse requested loadout; in-quest unchanged -> fast setId=-1)
    hasActiveInjectFrame_.store(false, std::memory_order_release);
    ApplyTurboState(mhMain, false);
    ApplyPauseRegisters(mhMain, false, 0);
    BeginRestartSequence(restartQuestId_, PostRestartAction::Verify10, restartRequestedBiqSetId_);
}

void TasEngine::OnMainUpdateTiming(std::uintptr_t mhMain) noexcept {
    mainTimingTicks_.fetch_add(1ULL, std::memory_order_acq_rel);
    cachedMhMain_.store(mhMain, std::memory_order_release);
    const auto orig = hooks_[addr::kHookMainUpdateTiming].Original<MainUpdateTimingFn>();
    if (!orig) return;

    // 0. Check external Better-IN-Q restart/reset BEFORE finalizing the previous recording tick so
    //    the frame during which the reset hotkey initiated quest teardown is never committed/fingerprinted.
    CheckExternalBetterInqRestartDuringRecord(mhMain);

    // 1. Finalize the simulation frame that just finished (commit recorded frame / check fingerprint)
    FinalizePreviousActiveSimTick();

    // 1b. Drain external Studio Named Pipe RPCs strictly on the main sim thread
    if (ipcServer_.PumpMainThreadRpc() > 0U) {
        shmDirty_ = true;
    }

    // 2. Drain any pending main-thread CLI commands
    ProcessPendingActionOnMainThread(mhMain);

    // 2a0. Recording lifecycle: mid-recording multiplayer stop (#69), quest Clear/Fail latch & Quest-Leave auto-save (#65/#67)
    StepRecordingLifecycleOnMainThread(mhMain);

    // 2a1. Auto-Record watchdog: detect solo quest depart / BetterINQ reset while IDLE (#65/#69)
    StepAutoRecWatchdogOnMainThread(mhMain);

    // 2a. Unattended Hub/Quest auto-verify trigger (QoL 2, #138)
    if (autoVerifyArmed_.load(std::memory_order_acquire)) {
        StepAutoVerifyTriggerOnMainThread(mhMain);
    }

    // 2b. Advance completed verify10 trial PRE-orig so no trailing neutral tick runs (#22 #4)
    if (static_cast<EngineMode>(mode_.load(std::memory_order_acquire)) == EngineMode::Verify10 &&
        verify10Active_.load(std::memory_order_acquire) &&
        GetRestartStage() == RestartStage::None &&
        curFrame_.load(std::memory_order_acquire) >= verify10TargetFrames_) {
        AdvanceVerify10Trial(mhMain);
    }

    // 3. Evaluate 0-overshoot Auto-Pause at Frame K / tape end BEFORE calling orig
    if (pendingAutoPause_) {
        pendingAutoPause_ = false;
        const EngineMode prevMode = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
        CancelCondStepInternal();
        hasActiveInjectFrame_.store(false, std::memory_order_release);
        ApplyTurboState(mhMain, false);
        ApplyPauseRegisters(mhMain, true, 0);
        const std::uint32_t curF = curFrame_.load(std::memory_order_acquire);
        paused_.store(true, std::memory_order_release);
        const bool wasRec = (prevMode == EngineMode::Recording);
        pausedFromRecording_.store(wasRec, std::memory_order_release);
        pausedFromPlaying_.store(!wasRec && curF < frames_.size(), std::memory_order_release);
        hasFfTarget_.store(false, std::memory_order_release);
        mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
        shmDirty_.store(true, std::memory_order_release);
        LogWwiseHealthOnMainThread("auto-pause");
        if (host_ && host_->ChatPrintfAsync) {
            if (!refFingerprints_.empty() && !hasFirstDivergence_.load(std::memory_order_acquire)) {
                host_->ChatPrintfAsync(
                    "[tas] Auto-paused at Frame %u (0-frame overshoot, 0 desyncs vs %zu refFPs; type '$rng tas stop' or '$rng tas resume' to unfreeze).",
                    curF, refFingerprints_.size());
            } else {
                host_->ChatPrintfAsync(
                    "[tas] Auto-paused at Frame %u (0-frame overshoot; type '$rng tas stop' or '$rng tas resume' to unfreeze).",
                    curF);
            }
        }
    }

    // 4. Step Frame-0 Sync Barrier if restarting
    if (GetRestartStage() != RestartStage::None) {
        StepRestartStateMachine(mhMain);
    }

    const EngineMode curMode = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));

    // 5. External pause mutation detection (#9 §3)
    if (curMode != EngineMode::Idle && !tasOwnsPause_ && !externalPauseWarned_.load(std::memory_order_acquire)) {
        std::uint8_t pNext = 0U;
        if (ReadPauseNextFrameSEH(mhMain, pNext) && pNext != 0U) {
            externalPauseWarned_.store(true, std::memory_order_release);
            if (host_ && host_->ChatPrintAsync) {
                host_->ChatPrintAsync("[tas] WARNING: sMain+0x8E mutated externally (avoid mhw_hfi [I]/[O] during TAS).");
            }
        }
    }

    // 5b. Defensive 1-shot warning if MHW native chat (`sMhGUI+0x146CA`) is open during active Playing/Verify10 (#199/#200)
    if (curMode == EngineMode::Playing ||
        (curMode == EngineMode::Verify10 && GetRestartStage() == RestartStage::None)) {
        CheckAndWarnNativeChatOpenOnMainThread();
    }

    // 6. Slow-Mo exact-60Hz 1/N cadence (NEVER scales mDeltaTime!)
    const bool isPausedNow = paused_.load(std::memory_order_acquire);
    const bool isTurboNow  = turboActive_.load(std::memory_order_acquire);
    const std::uint32_t slowNow = slowFactor_.load(std::memory_order_acquire);
    if ((curMode == EngineMode::Playing || curMode == EngineMode::Recording) &&
        !isPausedNow && !isTurboNow && slowNow > 1U) {
        ++slowCadenceTick_;
        const std::int32_t step = ((slowCadenceTick_ % slowNow) == 0ULL) ? 1 : 0;
        ApplyPauseRegisters(mhMain, true, step);
    }

    // 6b. Condition-Gated Stepping in Paused mode: arm next exact 1F step
    if (condStepArmNextTick_) {
        condStepArmNextTick_ = false;
        if (condStepActive_.load(std::memory_order_acquire) &&
            !pendingAutoPause_ &&
            curMode == EngineMode::Paused) {
            ApplyPauseRegisters(mhMain, true, 1);
        }
    }

    // 7. Re-assert true single-thread (+0xCC=1 & +0xD0=1), cpuopt parallel_contacts neutralizer,
    //    temporary Steam session join-block, & FPS/Turbo Tier-1 registers right before orig while active.
    SyncJoinBlockOnMainThread(ShouldBlockJoinsForCurrentMode());
    const bool  detActive = determinismActive_.load(std::memory_order_acquire);
    const float activeFps = GetTargetFps();
    if (detActive) {
        EnsureSingleThreadEnabled(mhMain);
        SaveUserTurboSettingsIfNeeded(mhMain);
    }
    if (isTurboNow) {
        // Scope +0x60=0 / +0x5C=1e6f strictly inside orig(mhMain) (#236/#237)
        WriteMainTurboRegsSEH(exeBase_, mhMain, 0U, kTurboFpsLimit, 0U);
    } else if (detActive) {
        // Pace 1x at exact deterministic activeFps:
        //   60 FPS     -> (+0x60=1, +0x5C=60.0f) [bit-exact legacy]
        //   Non-60 FPS -> (+0x60=0, +0x5C=activeFps, VSync off above 60Hz so display VSync cannot cap 90/120 FPS!)
        const std::uint8_t  fixReg  = IsLegacyFixed60Fps(activeFps) ? 1U : 0U;
        const std::uint32_t swapInt = (activeFps > 60.5f) ? 0U : savedSwapInterval_;
        WriteMainTurboRegsSEH(exeBase_, mhMain, fixReg, activeFps, swapInt);
    }

    // 8. Invoke vanilla `sMain::updateTiming`
    const bool profOrig = profEnabled_.load(std::memory_order_relaxed);
    if (profOrig) profMarks_.origBegin = ProfNow();
    orig(mhMain);
    if (profOrig) profMarks_.origEnd = ProfNow();

    // 9. Post-orig: check whether this iteration is an active simulation tick (`+0x8F == 0`)
    std::uint8_t idleFlag = 0U;
    (void)ReadPausedIdleFlagSEH(mhMain, idleFlag);
    const bool activeSim = (idleFlag == 0U);

    // Enforce fixed activeFps delta & virtualized wall-clock whenever TAS determinism is engaged
    if (detActive) {
        if (!virtualClockAnchored_) {
            std::uint64_t wallMs = 0ULL;
            std::uint32_t wallF  = 0U;
            std::uint8_t  fixFr  = 0U;
            float         fpsLim = 60.0f;
            std::uint32_t reqThr = 0U;
            std::uint8_t  pNext  = 0U;
            std::uint8_t  pIdle  = 0U;
            if (ReadMainTimingFieldsSEH(mhMain, wallMs, wallF, fixFr, fpsLim, reqThr, pNext, pIdle)) {
                AlignVirtualClockBases(wallMs, wallF, virtualBaseMs_, virtualBaseWallFrame_);
                virtualSimFrames_     = 0ULL;
                virtualClockAnchored_ = true;
            }
        }
        if (activeSim) {
            ++virtualSimFrames_;
        }
        const std::uint64_t vMs = ComputeVirtualClockMs(virtualBaseMs_, virtualSimFrames_, activeFps);
        const std::uint32_t vWf = virtualBaseWallFrame_ + static_cast<std::uint32_t>(virtualSimFrames_);
        EnforceFixedFpsAndVirtualClockSEH(mhMain, activeFps, vMs, vWf);
        // Post-orig cpuopt parallel_contacts neutralizer (#254/#256): beats cpuopt's pre-updateTiming
        // rewrite under BOTH hook chain orders (rng_tas-outer AND cpuopt-outer) before sMhCollision::move!
        EnsureParallelContactsDisabled(mhMain);
    }

    inActiveSimTick_.store(activeSim, std::memory_order_release);
    UpdateLiveSimFpsOnMainThread(activeSim);

    bool approachingStop = false;

    if (!activeSim) {
        hasActiveInjectFrame_.store(false, std::memory_order_release);
        if (isPausedNow) {
            // Prevent live mouse drift while paused
            SuppressLiveMouseAndKbCamSEH(exeBase_, false);
        }
        PublishShmOnMainThread(nullptr, nullptr, false);
    } else {
        // Active simulation tick started
        simTickCounter_.fetch_add(1ULL, std::memory_order_acq_rel);
        lastTickWasActiveSim_ = true;
        lastTickWasRecording_ = false;
        lastTickWasPlaying_   = false;
        lastTickWasLatchStep_ = false;
        recTickFrame_         = TasFrame{};
        hasActiveInjectFrame_.store(false, std::memory_order_release);

        const std::uint32_t curF = curFrame_.load(std::memory_order_acquire);

        if (curMode == EngineMode::Recording) {
            lastActiveFrame_      = curF;
            lastTickWasRecording_ = true;
        } else if (curMode == EngineMode::Playing) {
            if (curF < frames_.size()) {
                activeInjectFrame_    = frames_[curF];
                lastActiveFrame_      = curF;
                lastTickWasPlaying_   = true;
                hasActiveInjectFrame_.store(true, std::memory_order_release);
                const std::uint32_t nextF = curF + 1U;
                curFrame_.store(nextF, std::memory_order_release);

                if (nextF >= frames_.size() ||
                    (hasFfTarget_.load(std::memory_order_acquire) &&
                     nextF >= ffTargetFrame_.load(std::memory_order_acquire))) {
                    pendingAutoPause_ = true;
                    approachingStop   = true;
                }
            } else {
                pendingAutoPause_ = true;
                approachingStop   = true;
            }
        } else if (curMode == EngineMode::Verify10 &&
                   GetRestartStage() == RestartStage::None &&
                   verify10Active_.load(std::memory_order_acquire)) {
            if (curF < verify10TargetFrames_) {
                if (curF < frames_.size()) {
                    activeInjectFrame_ = frames_[curF];
                } else {
                    activeInjectFrame_ = TasFrame{}; // Neutral deterministic hold
                    activeInjectFrame_.flags = static_cast<std::uint8_t>(
                        kTasFrameFlagHasPad0 | kTasFrameFlagHasPad1 | kTasFrameFlagHasCmdCtrl);
                }
                lastActiveFrame_    = curF;
                lastTickWasPlaying_ = true;
                hasActiveInjectFrame_.store(true, std::memory_order_release);
                const std::uint32_t nextF = curF + 1U;
                curFrame_.store(nextF, std::memory_order_release);
                if (nextF >= verify10TargetFrames_) {
                    approachingStop = true;
                }
            } else {
                approachingStop = true;
            }
        } else if (curMode == EngineMode::Paused) {
            // Stepped frame while paused! Check if Pause-Time Input Latch (or trailing 1F release) is active
            bool latchArmed = false;
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                latchArmed = latch_.armed;
            }
            const bool releasePend = latchReleasePending_.load(std::memory_order_acquire);
            if (latchArmed || releasePend) {
                const bool wasReleaseOnly = (!latchArmed && releasePend);
                latchReleasePending_.store(false, std::memory_order_release);
                BuildLatchFrame(activeInjectFrame_);
                if (wasReleaseOnly) {
                    // Guarantee kbmHotbarRel / padRel injection & unfocused neutralization on the release frame
                    activeInjectFrame_.flags |= kTasFrameFlagHasKbm;
                }
                lastTickWasLatchStep_ = true;
                hasActiveInjectFrame_.store(true, std::memory_order_release);
                if (pausedFromRecording_.load(std::memory_order_acquire)) {
                    recTickFrame_         = activeInjectFrame_;
                    lastActiveFrame_      = curF;
                    lastTickWasRecording_ = true;
                }
            } else if (pausedFromPlaying_.load(std::memory_order_acquire) && curF < frames_.size()) {
                activeInjectFrame_  = frames_[curF];
                lastActiveFrame_    = curF;
                lastTickWasPlaying_ = true;
                hasActiveInjectFrame_.store(true, std::memory_order_release);
                const std::uint32_t nextF = curF + 1U;
                curFrame_.store(nextF, std::memory_order_release);
                if (nextF >= frames_.size()) {
                    pendingAutoPause_ = true;
                }
            } else if (pausedFromRecording_.load(std::memory_order_acquire)) {
                lastActiveFrame_      = curF;
                lastTickWasRecording_ = true;
            }
        } else {
            // Idle / Restarting live telemetry refresh (throttled ~60Hz inside PublishShmOnMainThread)
            PublishShmOnMainThread(nullptr, nullptr, false);
        }
    }

    // Evaluate GPU-safe Turbo Tier-2 (Backend cDraw Neutralizer) & Deterministic Scope-MT FF
    // once per frame before `sRender::beginFrame`.
    ffMtMainTid_.store(static_cast<std::uint32_t>(::GetCurrentThreadId()), std::memory_order_release);
    if (!patchP1AttemptedOnMain_) {
        patchP1AttemptedOnMain_ = true;
        bool applied = false;
        bool already = false;
        if (exeBase_ != 0U && exeBase_ + addr::kRvaStampCurFrameDrawnPassMask + 16U <= exeEnd_) {
            (void)ApplyPatchP1AtomicSEH(exeBase_ + addr::kRvaStampCurFrameDrawnPassMask, applied, already);
        }
        patchP1Applied_.store(applied, std::memory_order_release);
        patchP1AlreadyPatched_.store(already, std::memory_order_release);
        if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Patch P1 (@ +0x%X, main-thread lazy): applied=%d alreadyPatched=%d (RenderMove MT %s)",
                       addr::kRvaStampCurFrameDrawnPassMask,
                       applied ? 1 : 0, already ? 1 : 0,
                       IsPatchP1Active() ? "READY" : "GATED OFF");
        }
    }
    UpdateRenderSkipForTick(activeSim, curMode, approachingStop);
    UpdateFfMtForTick(mhMain, activeSim, curMode, approachingStop);
    FfMtTripDiag pendingTripDiag{};
    if (ffMtCtrl_.ConsumeTripDiagLogPending(pendingTripDiag) && host_ && host_->Log) {
        const std::string resolved = FormatFfMtTripDiag(pendingTripDiag, /*resolveNonExeModules=*/true);
        host_->Log(selfId_, "[tas] FF-MT tripwire stack (resolved): %s", resolved.c_str());
    }
}

void TasEngine::UpdateLiveSimFpsOnMainThread(bool activeSim) noexcept {
    const std::uint64_t nowMs = ::GetTickCount64();
    if (activeSim) {
        ++simFpsWindowFrames_;
    }
    if (simFpsWindowStartMs_ == 0ULL || nowMs < simFpsWindowStartMs_) {
        simFpsWindowStartMs_ = nowMs;
        simFpsWindowFrames_  = activeSim ? 1U : 0U;
        return;
    }
    const std::uint64_t elapsedMs = nowMs - simFpsWindowStartMs_;
    if (elapsedMs >= 250ULL) {
        const float fps = static_cast<float>(
            (static_cast<double>(simFpsWindowFrames_) * 1000.0) / static_cast<double>(elapsedMs));
        liveSimFps_.store(fps, std::memory_order_release);
        simFpsWindowStartMs_ = nowMs;
        simFpsWindowFrames_  = 0U;
    }
}

void TasEngine::UpdateRenderSkipForTick(bool activeSim,
                                        EngineMode curMode,
                                        bool approachingStop) noexcept {
    RenderSkipTickInput in{};
    in.ffMode            = GetFfMode();
    in.turboActive       = turboActive_.load(std::memory_order_acquire);
    const RestartStage rstStage = GetRestartStage();
    in.modeAllowsSkip    = (curMode == EngineMode::Playing) ||
                           (curMode == EngineMode::Verify10 && rstStage == RestartStage::None &&
                            verify10Active_.load(std::memory_order_acquire));
    in.isActiveSimTick   = activeSim;
    in.isPaused          = paused_.load(std::memory_order_acquire);
    in.pendingAutoPause  = pendingAutoPause_;
    in.approachingStop   = approachingStop;
    in.nowMs             = ::GetTickCount64();
    in.previewIntervalMs = GetFfPreviewMs();

    bool nativeLoading = false;
    (void)ReadNativeLoadingStateSEH(exeBase_, exeEnd_, nativeLoading);
    in.isRestartOrLoad = (rstStage != RestartStage::None) ||
                         restartInProgress_.load(std::memory_order_acquire) ||
                         nativeLoading;

    std::uint32_t drawBufParity = 0U;
    bool renderingBusy = false;
    (void)ReadRenderParityAndBusySEH(exeBase_, exeEnd_, drawBufParity, renderingBusy);
    in.drawBufParity = drawBufParity;
    in.renderingBusy = renderingBusy;

    renderSkipCtrl_.OnMainTick(in);
    renderSkipActive_.store(renderSkipCtrl_.IsActive(), std::memory_order_release);
}

bool TasEngine::SyncFfMtTripwireObserverOnMainThread(bool wantRegistered) noexcept {
    // Lock-free fast path in steady state (Idle/MP/Record/1x OR steady Turbo FF):
    // a single atomic load with zero mutex traffic and zero host calls.
    const bool isReg = (ffMtRngObserverHandle_.load(std::memory_order_acquire) != kMhwRngInvalidHandle);
    if (wantRegistered == isReg) {
        return true;
    }

    std::lock_guard<std::mutex> lk(ffMtObserverMx_);
    const MhwRngHookHandle cur = ffMtRngObserverHandle_.load(std::memory_order_acquire);
    if (wantRegistered) {
        if (shuttingDown_.load(std::memory_order_acquire)) {
            return false;
        }
        if (cur != kMhwRngInvalidHandle) {
            return true;
        }
        const bool apiOk =
            (host_ != nullptr) &&
            (host_->structSize >= (offsetof(MhwRngHostApi, UnregisterGlobalObserver) + sizeof(host_->UnregisterGlobalObserver))) &&
            (host_->RegisterGlobalObserver != nullptr) &&
            (host_->UnregisterGlobalObserver != nullptr);
        if (!apiOk) {
            if (!ffMtObserverFailLogged_) {
                ffMtObserverFailLogged_ = true;
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] WARNING: FF-MT global RNG observer API unavailable — failing closed to serial (1T).");
                }
            }
            return false;
        }
        const MhwRngHookHandle h = host_->RegisterGlobalObserver(
            selfId_, /*rvaFilterOrZero=*/0U, /*sourceKindMask=*/0U,
            &TasEngine::OnGlobalRngObserver, this);
        if (h == kMhwRngInvalidHandle) {
            if (!ffMtObserverFailLogged_) {
                ffMtObserverFailLogged_ = true;
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] WARNING: FF-MT RegisterGlobalObserver returned invalid handle — failing closed to serial (1T).");
                }
            }
            return false;
        }
        ffMtRngObserverHandle_.store(h, std::memory_order_release);
        ffMtObserverFailLogged_ = false;
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Armed on-demand FF-MT foreign-thread RNG tripwire observer (handle=%u)", h);
        }
        return true;
    }

    // Disarm / unregister immediately when FF-MT is inactive or shutting down.
    if (cur == kMhwRngInvalidHandle) {
        return true;
    }
    ffMtRngObserverHandle_.store(kMhwRngInvalidHandle, std::memory_order_release);
    if (host_ &&
        host_->structSize >= (offsetof(MhwRngHostApi, UnregisterGlobalObserver) + sizeof(host_->UnregisterGlobalObserver)) &&
        host_->UnregisterGlobalObserver != nullptr) {
        host_->UnregisterGlobalObserver(selfId_, cur);
    }
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Disarmed on-demand FF-MT foreign-thread RNG tripwire observer (handle=%u)", cur);
    }
    return true;
}

void TasEngine::UpdateFfMtForTick(std::uintptr_t mhMain,
                                  bool activeSim,
                                  EngineMode curMode,
                                  bool approachingStop) noexcept {
    FfMtTickInput in{};
    in.mode             = ffMtCtrl_.ConfigMode();
    in.requestedThreads = ffMtCtrl_.RequestedThreads();
    in.turboActive      = turboActive_.load(std::memory_order_acquire);
    const RestartStage rstStage = GetRestartStage();
    in.modeAllowsMt     = (curMode == EngineMode::Playing) ||
                          (curMode == EngineMode::Verify10 && rstStage == RestartStage::None &&
                           verify10Active_.load(std::memory_order_acquire));
    in.isActiveSimTick  = activeSim;
    in.isPaused         = paused_.load(std::memory_order_acquire);
    in.pendingAutoPause = pendingAutoPause_;
    in.approachingStop  = approachingStop;
    in.tripwireTripped  = ffMtCtrl_.IsTripwireTripped();

    bool nativeLoading = false;
    (void)ReadNativeLoadingStateSEH(exeBase_, exeEnd_, nativeLoading);
    in.isRestartOrLoad = (rstStage != RestartStage::None) ||
                         restartInProgress_.load(std::memory_order_acquire) ||
                         nativeLoading;

    std::uint8_t  created     = 0U;
    std::uint32_t curThr      = 1U;
    std::uint32_t reqThr      = 1U;
    std::uint32_t liveWorkers = 0U;
    // Strictly cap `availableThreads` by `1 + liveSpawnedWorkers` read directly from
    // `sMain + 0x9E8F8 + i*0x48` (`i=1..31`, Win32 CreateThread HANDLE + slot metadata).
    // Never trust `+0xD0` (`reqThr`) over actual spawned worker threads — raising `+0xCC`
    // above `1 + liveWorkers` would spin-deadlock `sMain::executeJob @ 0x14225EAD1`!
    if (ReadMainThreadFieldsSEH(mhMain, created, curThr, reqThr) && created != 0U) {
        in.threadsCreated = true;
        if (CountLiveMainWorkersSEH(mhMain, liveWorkers) && liveWorkers >= 1U) {
            in.liveWorkers = liveWorkers;
            std::uint32_t poolCap = 1U + liveWorkers;
            if (poolCap > kFfMtMaxThreads) poolCap = kFfMtMaxThreads;
            std::uint32_t avail = poolCap;
            if (hasSavedActiveThreadNum_ && savedThreadNum_ >= kFfMtMinThreads && savedThreadNum_ < avail) {
                avail = savedThreadNum_;
            }
            in.availableThreads = avail;
        }
    }

    // Arm the MIRA global RNG observer strictly on demand BEFORE activating FF-MT,
    // and disarm immediately whenever FF-MT is inactive (zero observer cost in MP/Hub/Idle/Record/1x).
    // Fail closed (`in.observerArmed = false`) if registration fails so FF-MT NEVER runs unguarded!
    in.observerArmed = true;
    if (ffMtCtrl_.WouldActivate(in)) {
        in.observerArmed = SyncFfMtTripwireObserverOnMainThread(true);
    } else {
        (void)SyncFfMtTripwireObserverOnMainThread(false);
    }

    const bool active = ffMtCtrl_.EvaluateTick(in);
    if (profEnabled_.load(std::memory_order_relaxed)) {
        if (active) {
            const std::uint32_t eff = ffMtCtrl_.EffectiveThreads();
            std::uint32_t prevMax = profFfMtWindowMaxEff_.load(std::memory_order_relaxed);
            while (eff > prevMax &&
                   !profFfMtWindowMaxEff_.compare_exchange_weak(prevMax, eff, std::memory_order_acq_rel, std::memory_order_relaxed)) {
            }
            if (in.turboActive) {
                profFfMtWindowTurboBlocked_.store(static_cast<std::uint8_t>(FfMtBlockReason::None), std::memory_order_release);
            }
        } else if (in.turboActive) {
            if ((!in.approachingStop && !in.pendingAutoPause) ||
                profFfMtWindowMaxEff_.load(std::memory_order_acquire) < kFfMtMinThreads) {
                profFfMtWindowTurboBlocked_.store(
                    static_cast<std::uint8_t>(ffMtCtrl_.GateBlockedReason()), std::memory_order_release);
            }
        }
    }
}

// ============================================================================
//  Hooks 2, 3, 4, 5: Input & Camera Pipeline
// ============================================================================

void TasEngine::OnSMhPadMove(std::uintptr_t sMhPad) noexcept {
    const auto orig = hooks_[addr::kHookPadMove].Original<SMhPadMoveFn>();
    if (!orig) return;

    const EngineMode curMode = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (curMode != EngineMode::Idle) {
        const bool silenceRumble =
            (curMode != EngineMode::Recording) ||
            paused_.load(std::memory_order_acquire) ||
            turboActive_.load(std::memory_order_acquire) ||
            (slowFactor_.load(std::memory_order_acquire) > 1U);
        if (silenceRumble) {
            // PRE-orig: native sPad::moveVib kill-switch (+0x1CA/+0x4A2/+0x77A/+0xA52 = 1) +
            // zero mPrevWallMs (+0xB98) so motors flush cleanly to XInputSetState(0, 0) (#96/#97).
            (void)StopPadVibrationSEH(sMhPad, true);
        } else {
            // Unpaused 1x Recording: guard against negative mDeltaMs while keeping live human rumble.
            ClampPadPrevWallMsSEH(sMhPad, cachedMhMain_.load(std::memory_order_acquire));
        }
    }

    orig(sMhPad);

    // Strip MIRA `~` console / Steam Overlay / Alt-Tab `0xFFFFFFFF` pad lockout IMMEDIATELY post-orig
    // and BEFORE `!inActiveSimTick_` so it NEVER poisons next tick's `+0xE78/+0xE88` during WaitingControl,
    // Playing, Verify10, Paused, or Slow-Mo idle ticks (while preserving single-bit game/cutscene locks and
    // leaving Idle / Recording / Restarting(Record) untouched so `~` console still mutes live input while typing) (#199/#200/#207).
    const bool clearOverlayLockout =
        (curMode == EngineMode::Playing) ||
        (curMode == EngineMode::Verify10) ||
        (curMode == EngineMode::Paused) ||
        (curMode == EngineMode::Restarting && GetPostRestartAction() != PostRestartAction::Record);
    if (clearOverlayLockout) {
        ClearUnfocusedPadLockoutSEH(sMhPad);
    }

    if (!inActiveSimTick_.load(std::memory_order_acquire)) return;
    const std::uint64_t tick = simTickCounter_.load(std::memory_order_relaxed);
    if (tick == lastPadTick_) return;
    lastPadTick_ = tick;

    if (hasActiveInjectFrame_.load(std::memory_order_acquire)) {
        InjectPadChannelsSEH(exeBase_, exeEnd_, sMhPad, activeInjectFrame_, padHoldSec_,
                             ComputeFixedDtSec(GetTargetFps()));
        return;
    }

    if (lastTickWasRecording_) {
        if (CapturePadChannelsSEH(sMhPad, recTickFrame_.pad)) {
            recTickFrame_.flags |= static_cast<std::uint8_t>(kTasFrameFlagHasPad0 | kTasFrameFlagHasPad1);
        }
        return;
    }

    // Leak #1 (#144/#145): wipe live physical pad during pre-Frame-0 Play/FF/Verify restarts
    // STRICTLY BEFORE QoL 1 CG auto-skip so opening-CG pulse in cPad[1] is preserved!
    if (ShouldBlockLiveInputDuringRestart(curMode)) {
        ZeroAllPadChannelsSEH(sMhPad);
    }

    // QoL 1 (#137/#138): Auto-Skip Opening Quest Cutscenes (`sEventDemo` Path A / Path B)
    // Strictly pre-Frame-0 (`inQuest && !playerControllable`) and NEVER during active tape play/record/pause!
    const bool allowSkipMode = (curMode == EngineMode::Idle) ||
                               (curMode == EngineMode::Restarting) ||
                               (curMode == EngineMode::Verify10 && GetRestartStage() != RestartStage::None);
    if (allowSkipMode && (autoSkipCg_.load(std::memory_order_acquire) || autoVerifyAutoSkipCgOverride_)) {
        bool           inQuest = false;
        std::uint32_t  questId = 0U;
        std::uintptr_t curPl   = 0U;
        PollRestartWorldState(inQuest, questId, curPl);
        if (!inQuest) {
            lastAutoSkipLogPath_ = 0;
        } else {
            const std::uintptr_t cmdCtrl = cachedMainCmdCtrl_.load(std::memory_order_acquire);
            const bool cmdTickFresh = (cmdCtrl != 0U) &&
                                      (tick - lastMainCmdCtrlTick_.load(std::memory_order_acquire) <= 2ULL);
            const bool playerControllable =
                (curPl != 0U) && cmdTickFresh && CheckPlayerControllableSEH(exeBase_, exeEnd_, curPl, cmdCtrl);
            if (!playerControllable) {
                char cgPath = 0;
                if (CheckSkippableQuestCutsceneSEH(exeBase_, exeEnd_,
                                                   cachedMhMain_.load(std::memory_order_acquire), cgPath)) {
                    const bool cooldownOk = (lastAutoSkipPulseTick_ == 0ULL) ||
                                            (tick < lastAutoSkipPulseTick_) ||
                                            ((tick - lastAutoSkipPulseTick_) >= 10ULL);
                    if (cooldownOk) {
                        std::uint32_t skipMask = 0U;
                        if (PulseCutsceneSkipButtonSEH(sMhPad, skipMask)) {
                            lastAutoSkipPulseTick_ = tick;
                            if (lastAutoSkipLogPath_ != cgPath || lastAutoSkipLogQuest_ != questId) {
                                lastAutoSkipLogPath_  = cgPath;
                                lastAutoSkipLogQuest_ = questId;
                                if (host_ && host_->Log) {
                                    host_->Log(selfId_,
                                               "[tas] Auto-skipped opening quest CG (path=%c, mask=0x%X, Q%u)",
                                               cgPath, skipMask, questId);
                                }
                            }
                        }
                    }
                } else {
                    lastAutoSkipLogPath_ = 0;
                }
            } else {
                lastAutoSkipLogPath_ = 0;
            }
        }
    }
}

void TasEngine::OnSMhKeyboardMove(std::uintptr_t sMhKb) noexcept {
    const auto orig = hooks_[addr::kHookKeyboardMove].Original<SMhKeyboardMoveFn>();
    if (!orig) return;

    const bool activeTick = inActiveSimTick_.load(std::memory_order_acquire);
    const bool injecting  = activeTick && hasActiveInjectFrame_.load(std::memory_order_acquire);
    const EngineMode curMode = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    const bool blockRestart  = activeTick && !injecting && ShouldBlockLiveInputDuringRestart(curMode);

    // PRE-orig during playback/latch OR pre-Frame-0 Play/Verify restarts (#17 §2.D, #144/#145):
    // suppress live physical keyboard cleanly (`sKeyboard::move` still runs for MIRA `~` console!).
    if (injecting || blockRestart) {
        SetKeyboardSuppressPreOrigSEH(sMhKb);
    }

    orig(sMhKb);

    if (!activeTick) return;
    const std::uint64_t tick = simTickCounter_.load(std::memory_order_relaxed);
    if (tick == lastKbTick_) return;
    lastKbTick_ = tick;

    // POST-orig: inject full 102-action PL + 64-bit UI + F1..F4/1..8 + activeDevice
    // (survives unfocused window AND never clobbered by +0x2C24!)
    if (injecting) {
        InjectKeyboardFullSEH(exeBase_, exeEnd_, sMhKb, activeInjectFrame_, kbmHoldSec_,
                              ComputeFixedDtSec(GetTargetFps()));
        return;
    }

    if (lastTickWasRecording_) {
        CaptureKeyboardFullSEH(sMhKb, recTickFrame_);
    }
}

void TasEngine::OnPlCmdCtrlUpdate(std::uintptr_t cmdCtrl) noexcept {
    const auto orig = hooks_[addr::kHookPlCmdCtrlUpdate].Original<PlCmdCtrlUpdateFn>();
    if (!orig) return;

    std::uintptr_t owner = 0U;
    if (CheckIsMainPlayerCmdCtrlSEH(cmdCtrl, owner)) {
        cachedMainCmdCtrl_.store(cmdCtrl, std::memory_order_release);
        const std::uint64_t tick = simTickCounter_.load(std::memory_order_relaxed);
        lastMainCmdCtrlTick_.store(tick, std::memory_order_release);

        if (inActiveSimTick_.load(std::memory_order_acquire) && tick != lastCmdTick_) {
            lastCmdTick_ = tick;
            if (hasActiveInjectFrame_.load(std::memory_order_acquire)) {
                // PRE-orig: zero mouse deltas & full-overwrite +0x18 / +0x20..+0x2C (#9 #2)
                InjectCmdCtrlPreOrigSEH(cmdCtrl, owner, activeInjectFrame_);
            } else if (lastTickWasRecording_) {
                CaptureCmdCtrlSEH(cmdCtrl, recTickFrame_);
            }
        }
    }

    orig(cmdCtrl);
}

void TasEngine::OnCameraMove(std::uintptr_t camUnit) noexcept {
    const auto orig = hooks_[addr::kHookCameraMove].Original<CameraMoveFn>();
    if (!orig) return;

    cachedActiveCam_.store(camUnit, std::memory_order_release);

    const bool activeTick = inActiveSimTick_.load(std::memory_order_acquire);
    const std::uint64_t tick = simTickCounter_.load(std::memory_order_relaxed);
    if (!activeTick || tick == lastCamTick_) {
        orig(camUnit);
        return;
    }
    lastCamTick_ = tick;

    if (hasActiveInjectFrame_.load(std::memory_order_acquire)) {
        // PRE-orig: zero cam deltas, disable auto-terrain pitch, write native force-sync (+0xA08/+A0C/+A10=1)
        ApplyCameraPreOrigSEH(exeBase_, camUnit, activeInjectFrame_);
        orig(camUnit);
        return;
    }

    orig(camUnit);

    if (lastTickWasRecording_) {
        CaptureCameraPostOrigSEH(camUnit, recTickFrame_);
    }
}

void TasEngine::OnSMhMouseMove(std::uintptr_t sMhMouse) noexcept {
    if (!inActiveSimTick_.load(std::memory_order_acquire)) return;
    const std::uint64_t tick = simTickCounter_.load(std::memory_order_relaxed);
    if (tick == lastMouseTick_) return;
    lastMouseTick_ = tick;

    if (hasActiveInjectFrame_.load(std::memory_order_acquire)) {
        InjectMouseStateSEH(exeBase_, exeEnd_, sMhMouse, activeInjectFrame_);
        return;
    }

    const EngineMode curMode = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (ShouldBlockLiveInputDuringRestart(curMode)) {
        ZeroMouseForRestartBlockSEH(exeBase_, sMhMouse);
        return;
    }

    if (lastTickWasRecording_) {
        CaptureMouseStateSEH(sMhMouse, recTickFrame_);
    }
}

// ============================================================================
//  Public CLI Control API
// ============================================================================

std::string TasEngine::GetTasDirectory() const {
    return tasDir_;
}

std::string TasEngine::BuildTapeBasePath(const char* nameOrNull) const {
    std::string clean;
    if (nameOrNull && nameOrNull[0] != '\0') {
        clean = SanitizeTapeNameImpl(nameOrNull);
    } else {
        std::lock_guard<std::mutex> lk(stateMx_);
        clean = tapeName_;
    }
    return BuildTapeBasePathFromClean(tasDir_, clean);
}

bool TasEngine::StartRecord(const char* tapeNameOrNull,
                            bool viaRestart,
                            std::uint32_t questId,
                            std::int32_t biqSetId) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Record failed: TAS engine not initialized.");
        return false;
    }
    if (IsMultiplayerQuestLive()) {
        if (host_ && host_->Log) host_->Log(selfId_, "[tas] StartRecord rejected: multiplayer quest active (solo only).");
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot record in multiplayer quest (solo only).");
        return false;
    }
    PendingCmd cmd{};
    cmd.argI32 = biqSetId;
    if (tapeNameOrNull && tapeNameOrNull[0] != '\0') {
        cmd.argStr = SanitizeTapeNameImpl(tapeNameOrNull);
    }
    if (viaRestart) {
        cmd.kind       = PendingCmdKind::Restart;
        cmd.argU32     = (questId > 0U) ? questId : addr::kQuestIdFatalis;
        cmd.postAction = PostRestartAction::Record;
    } else {
        cmd.kind = PendingCmdKind::StartRec;
    }
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::StartPlay(const char* tapeNameOrNull,
                          bool viaRestart,
                          std::uint32_t questId,
                          std::int32_t biqSetId) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Play failed: TAS engine not initialized.");
        return false;
    }

    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    const bool isRec      = (curM == EngineMode::Recording) ||
                            (curM == EngineMode::Paused && pausedFromRecording_.load(std::memory_order_acquire));
    const bool unsaved    = hasUnsavedRecording_.load(std::memory_order_acquire);
    const std::uint32_t curFrames = frameCount_.load(std::memory_order_acquire);
    std::string curTape;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        curTape = tapeName_;
    }

    const bool autoRecAct = IsAutoRecActive();
    const std::string reqName = (tapeNameOrNull && tapeNameOrNull[0] != '\0')
        ? SanitizeTapeNameImpl(tapeNameOrNull)
        : (autoRecAct ? curTape : std::string());
    const bool reuseInMemory = !autoRecAct && (reqName.empty() || ((reqName == curTape) && (isRec || unsaved)));

    PendingCmd cmd{};
    cmd.argI32 = biqSetId;
    if (!reuseInMemory) {
        if (reqName.empty()) {
            if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] No tape frames in memory (record or load a tape first).");
            return false;
        }
        const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, reqName) + ".mtas";
        if (::GetFileAttributesA(mtasPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] Play failed: file not found (%s)", mtasPath.c_str());
            }
            if (host_ && host_->ChatPrintf) {
                host_->ChatPrintf("[tas] Load '%s' failed: file not found (%s)", reqName.c_str(), mtasPath.c_str());
            }
            return false;
        }
        cmd.argStr = reqName;
    } else if (curFrames == 0U && !isRec) {
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Play failed: no tape frames in memory.");
        }
        if (host_ && host_->ChatPrint) {
            host_->ChatPrint("[tas] No tape frames in memory (record or load a tape first).");
        }
        return false;
    }

    if (viaRestart) {
        cmd.kind       = PendingCmdKind::Restart;
        cmd.argU32     = questId; // 0 = resolve from loaded tape's [meta] quest_id (fallback Fatalis)
        cmd.postAction = PostRestartAction::Play;
    } else {
        cmd.kind    = PendingCmdKind::StartPlay;
        cmd.argBool = false;
    }
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::Stop() {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Stop failed: TAS engine not initialized.");
        return false;
    }
    PendingCmd cmd{};
    cmd.kind = PendingCmdKind::Stop;
    EnqueuePendingCmd(cmd);
    return true;
}

bool TasEngine::AbortRecord() {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Abort failed: TAS engine not initialized.");
        return false;
    }
    PendingCmd cmd{};
    cmd.kind = PendingCmdKind::AbortRecord;
    EnqueuePendingCmd(cmd);
    return true;
}

bool TasEngine::RebaselineFp() {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Re-baseline failed: TAS engine not initialized.");
        return false;
    }
    PendingCmd cmd{};
    cmd.kind = PendingCmdKind::RebaselineFp;
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::Pause() {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Pause failed: TAS engine not initialized.");
        return false;
    }
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (curM == EngineMode::Restarting || curM == EngineMode::Verify10 ||
        GetRestartStage() != RestartStage::None) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot pause while restarting or running verify.");
        return false;
    }
    PendingCmd cmd{};
    cmd.kind = PendingCmdKind::Pause;
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::Resume() {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Resume failed: TAS engine not initialized.");
        return false;
    }
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (curM == EngineMode::Restarting || curM == EngineMode::Verify10 ||
        GetRestartStage() != RestartStage::None) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot resume while restarting or running verify.");
        return false;
    }
    PendingCmd cmd{};
    cmd.kind = PendingCmdKind::Resume;
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::StepFrames(std::uint32_t count) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Step failed: TAS engine not initialized.");
        return false;
    }
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (curM == EngineMode::Restarting || curM == EngineMode::Verify10 ||
        GetRestartStage() != RestartStage::None) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot step while restarting or running verify.");
        return false;
    }
    PendingCmd cmd{};
    cmd.kind   = PendingCmdKind::Step;
    cmd.argU32 = (count == 0U) ? 1U : count;
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::SetFastForward(bool hasTarget, std::uint32_t targetFrame) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] FF failed: TAS engine not initialized.");
        return false;
    }
    const bool wantEnable = hasTarget || !turboActive_.load(std::memory_order_acquire);
    if (wantEnable) {
        const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
        if (!CheckCanEnableFastForward(curM, /*asyncChat=*/false)) {
            return false;
        }
    }
    PendingCmd cmd{};
    cmd.kind = PendingCmdKind::SetTurbo;
    if (hasTarget) {
        cmd.argBool = true;
        if (targetFrame != 0xFFFFFFFFU) {
            cmd.argBool2 = true;
            cmd.argU32   = targetFrame; // Preserves Frame-0 marker targets cleanly (P2-1)
        } else {
            cmd.argBool2 = false;
            cmd.argU32   = 0U;
        }
    } else {
        cmd.argBool  = wantEnable;
        cmd.argBool2 = false;
        cmd.argU32   = 0U;
    }
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::SetFastForwardMarker(const char* markerName) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] FF failed: TAS engine not initialized.");
        return false;
    }
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (!CheckCanEnableFastForward(curM, /*asyncChat=*/false)) {
        return false;
    }
    std::uint32_t mkFrame = 0U;
    bool found = false;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        found = ResolveMarkerFrameLocked(markerName, mkFrame);
    }
    if (!found) {
        if (host_ && host_->ChatPrintf) {
            host_->ChatPrintf("[tas] Invalid frame or unknown marker '%s' in current tape.",
                              markerName ? markerName : "");
        }
        return false;
    }
    return SetFastForward(true, mkFrame);
}

bool TasEngine::StartFastForwardRestart(const char* tapeNameOrNull,
                                        bool hasTarget,
                                        std::uint32_t targetFrame,
                                        const char* targetMarkerOrNull,
                                        std::uint32_t questId,
                                        std::int32_t biqSetId) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] FF failed: TAS engine not initialized.");
        return false;
    }

    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    const bool isRec      = (curM == EngineMode::Recording) ||
                            (curM == EngineMode::Paused && pausedFromRecording_.load(std::memory_order_acquire));
    const bool unsaved    = hasUnsavedRecording_.load(std::memory_order_acquire);
    const std::uint32_t curFrames = frameCount_.load(std::memory_order_acquire);
    std::string curTape;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        curTape = tapeName_;
    }

    const bool autoRecAct = IsAutoRecActive();
    const std::string reqName = (tapeNameOrNull && tapeNameOrNull[0] != '\0')
        ? SanitizeTapeNameImpl(tapeNameOrNull)
        : (autoRecAct ? curTape : std::string());
    const bool reuseInMemory = !autoRecAct && (reqName.empty() || ((reqName == curTape) && (isRec || unsaved)));

    PendingCmd cmd{};
    cmd.argI32 = biqSetId;
    if (!reuseInMemory) {
        if (reqName.empty()) {
            if (host_ && host_->ChatPrint) {
                host_->ChatPrint("[tas] No tape frames in memory (pass a tape name: $rng tas ff -r <tape> [frame|marker]).");
            }
            return false;
        }
        const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, reqName) + ".mtas";
        if (::GetFileAttributesA(mtasPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] FF -r failed: file not found (%s)", mtasPath.c_str());
            }
            if (host_ && host_->ChatPrintf) {
                host_->ChatPrintf("[tas] Load '%s' failed: file not found (%s)", reqName.c_str(), mtasPath.c_str());
            }
            return false;
        }
        cmd.argStr = reqName;
    } else if (curFrames == 0U && !isRec) {
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] FF -r failed: no tape frames in memory.");
        }
        if (host_ && host_->ChatPrint) {
            host_->ChatPrint("[tas] No tape frames in memory (pass a tape name: $rng tas ff -r <tape> [frame|marker]).");
        }
        return false;
    }

    cmd.kind       = PendingCmdKind::Restart;
    cmd.argU32     = questId; // 0 = resolve from loaded tape's [meta] quest_id (fallback Fatalis)
    cmd.argBool    = true; // Engage Turbo Tier-1 post-Frame-0 latch!
    cmd.argBool2   = hasTarget;
    cmd.argU32_2   = hasTarget ? targetFrame : 0U;
    cmd.postAction = PostRestartAction::Play;
    if (targetMarkerOrNull && targetMarkerOrNull[0] != '\0') {
        cmd.argStr2 = targetMarkerOrNull;
    }
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::DisableFastForward() {
    if (!IsInitialized()) return false;
    PendingCmd cmd{};
    cmd.kind     = PendingCmdKind::SetTurbo;
    cmd.argBool  = false;
    cmd.argBool2 = false;
    cmd.argU32   = 0U;
    EnqueuePendingCmd(cmd);
    return true;
}

bool TasEngine::SetFfMode(TasFfMode mode, std::uint32_t previewMs, std::string* outErr) {
    if (mode != TasFfMode::Render && mode != TasFfMode::RenderSkip) {
        if (outErr) *outErr = "Invalid FF mode (expected 0=Render or 1=RenderSkip)";
        return false;
    }
    ffMode_.store(static_cast<std::uint8_t>(mode), std::memory_order_release);
    if (mode == TasFfMode::Render) {
        renderSkipCtrl_.ClearPendingSkips();
    }
    if (previewMs != 0U) {
        const std::uint16_t clamped = ClampFfPreviewMs(previewMs, GetFfPreviewMs());
        ffPreviewMs_.store(clamped, std::memory_order_release);
    }
    (void)SaveConfigIni();
    shmDirty_.store(true, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] FF mode updated: mode=%s preview_ms=%u",
                   FfModeName(GetFfMode()), static_cast<unsigned>(GetFfPreviewMs()));
    }
    return true;
}

bool TasEngine::SetFfMtConfig(TasFfMtMode mode, bool updateThreads, std::uint32_t threads, std::string* outErr) {
    if (mode != TasFfMtMode::Off && mode != TasFfMtMode::Tier1a && mode != TasFfMtMode::Tier1b) {
        if (outErr) *outErr = "Invalid FF-MT mode (expected off, tier1a, or tier1b)";
        return false;
    }
    ffMtCtrl_.SetConfigMode(mode);
    if (updateThreads) {
        ffMtCtrl_.SetRequestedThreads(ClampFfMtRequestedThreads(threads));
    }
    (void)SaveConfigIni();
    shmDirty_.store(true, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] FF-MT config updated: mode=%s requested_threads=%u",
                   FfMtModeName(GetFfMtMode()),
                   static_cast<unsigned>(GetFfMtRequestedThreads()));
    }
    return true;
}

bool TasEngine::SetFfMtVfxLinesEnabled(bool enable) {
    ffMtCtrl_.SetVfxLinesEnabled(enable);
    shmDirty_.store(true, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Config ff_mt_vfx_lines set to %s", enable ? "ON" : "OFF");
    }
    return SaveConfigIni();
}

void TasEngine::ResetFfMtTripwire() noexcept {
    ffMtCtrl_.ResetTripwire();
    shmDirty_.store(true, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] FF-MT foreign-thread RNG tripwire reset & re-armed.");
    }
}


bool TasEngine::SetSlowMo(std::uint32_t factor) {
    if (!IsInitialized()) return false;
    if (factor < 1U) factor = 1U;
    if (factor > 60U) factor = 60U;
    PendingCmd cmd{};
    cmd.kind   = PendingCmdKind::SetSlowMo;
    cmd.argU32 = factor;
    EnqueuePendingCmd(cmd);
    return true;
}

float TasEngine::GetTargetFps() const noexcept {
    return SanitizeTargetFps(targetFps_.load(std::memory_order_acquire));
}

bool TasEngine::SetTargetFps(float fps, std::string* outErr) {
    if (!std::isfinite(fps) || fps < kMinTargetFps || fps > kMaxTargetFps) {
        if (outErr) *outErr = "Target FPS must be between 30 and 240 (e.g. 60, 90, 120)";
        return false;
    }
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if ((curM != EngineMode::Idle && curM != EngineMode::Paused) ||
        GetRestartStage() != RestartStage::None ||
        verify10Active_.load(std::memory_order_acquire)) {
        if (outErr) *outErr = "Stop or pause before changing target FPS";
        return false;
    }
    const float clamped = SanitizeTargetFps(fps);
    targetFps_.store(clamped, std::memory_order_release);
    if (curM == EngineMode::Idle && frames_.empty()) {
        std::lock_guard<std::mutex> lk(stateMx_);
        tapeMeta_.fps = clamped;
    }
    (void)SaveConfigIni();
    shmDirty_.store(true, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Target deterministic FPS set to %.2f (dt60=%.6f, dtSec=%.6f)",
                   static_cast<double>(clamped),
                   static_cast<double>(ComputeFixedDt60(clamped)),
                   static_cast<double>(ComputeFixedDtSec(clamped)));
    }
    return true;
}


bool TasEngine::RequestRestart(std::uint32_t questId,
                               PostRestartAction postAction,
                               std::int32_t biqSetId) {
    if (!IsInitialized()) return false;
    if (postAction == PostRestartAction::Record && IsMultiplayerQuestLive()) {
        if (host_ && host_->Log) host_->Log(selfId_, "[tas] RequestRestart(Record) rejected: multiplayer quest active (solo only).");
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot record in multiplayer quest (solo only).");
        return false;
    }
    PendingCmd cmd{};
    cmd.kind       = PendingCmdKind::Restart;
    cmd.argU32     = (questId > 0U) ? questId : addr::kQuestIdFatalis;
    cmd.argI32     = biqSetId;
    cmd.postAction = postAction;
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::StartVerify10(const char* tapeNameOrNull,
                              std::uint32_t questId,
                              std::uint32_t trialCount,
                              VerifyFfMode ffMode,
                              std::int32_t biqSetId,
                              std::uint32_t maxFramesOverride) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] verify failed: TAS engine not initialized.");
        return false;
    }
    if (trialCount == 0U) trialCount = 10U;
    if (trialCount < 2U) trialCount = 2U;
    if (trialCount > 100U) trialCount = 100U;

    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    const bool isRec      = (curM == EngineMode::Recording) ||
                            (curM == EngineMode::Paused && pausedFromRecording_.load(std::memory_order_acquire));
    const bool unsaved    = hasUnsavedRecording_.load(std::memory_order_acquire);
    std::string curTape;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        curTape = tapeName_;
    }

    const bool autoRecAct = IsAutoRecActive();
    const std::string reqName = (tapeNameOrNull && tapeNameOrNull[0] != '\0')
        ? SanitizeTapeNameImpl(tapeNameOrNull)
        : (autoRecAct ? curTape : std::string());
    const bool reuseInMemory = !autoRecAct && (reqName.empty() || ((reqName == curTape) && (isRec || unsaved)));

    PendingCmd cmd{};
    cmd.argI32 = biqSetId;
    if (!reuseInMemory && !reqName.empty()) {
        const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, reqName) + ".mtas";
        if (::GetFileAttributesA(mtasPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
            if (host_ && host_->Log) {
                host_->Log(selfId_, "[tas] verify failed: file not found (%s)", mtasPath.c_str());
            }
            if (host_ && host_->ChatPrintf) {
                host_->ChatPrintf("[tas] verify: failed to load '%s': file not found (%s)",
                                  reqName.c_str(), mtasPath.c_str());
            }
            return false;
        }
        cmd.argStr = reqName;
    }

    cmd.kind     = PendingCmdKind::Verify10;
    cmd.argU32   = questId; // 0 = resolve from loaded tape's [meta] quest_id (fallback Fatalis)
    cmd.argU32_2 = trialCount;
    cmd.argU32_3 = maxFramesOverride;
    cmd.verifyFf = ffMode;
    EnqueuePendingCmd(cmd);
    return true;
}


bool TasEngine::SaveTape(const char* tapeNameOrNull, std::string* outPath, std::string* outErr) {
    if (!IsInitialized()) {
        if (outErr) *outErr = "TAS engine not initialized";
        return false;
    }
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (frameCount_.load(std::memory_order_acquire) == 0U &&
        !hasUnsavedRecording_.load(std::memory_order_acquire) &&
        curM != EngineMode::Recording) {
        if (outErr) *outErr = "No frames to save";
        return false;
    }

    std::string targetName;
    if (tapeNameOrNull && tapeNameOrNull[0] != '\0') {
        targetName = SanitizeTapeNameImpl(tapeNameOrNull);
    } else {
        std::lock_guard<std::mutex> lk(stateMx_);
        targetName = tapeName_;
    }

    PendingCmd cmd{};
    cmd.kind = PendingCmdKind::SaveTape;
    if (tapeNameOrNull && tapeNameOrNull[0] != '\0') {
        cmd.argStr = targetName;
    }
    EnqueuePendingCmd(cmd);

    if (outPath) *outPath = BuildTapeBasePathFromClean(tasDir_, targetName) + ".mtas";
    return true;
}


bool TasEngine::LoadTape(const char* tapeNameOrNull, std::string* outPath, std::string* outErr) {
    if (!IsInitialized()) {
        if (outErr) *outErr = "TAS engine not initialized";
        return false;
    }

    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if ((curM != EngineMode::Idle && curM != EngineMode::Paused) ||
        GetRestartStage() != RestartStage::None) {
        if (outErr) *outErr = "Cannot load tape while active (stop or pause first)";
        return false;
    }

    const std::string clean = SanitizeTapeNameImpl(tapeNameOrNull);
    const std::string mtasPath = BuildTapeBasePathFromClean(tasDir_, clean) + ".mtas";
    if (::GetFileAttributesA(mtasPath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (outErr) *outErr = "File not found: " + mtasPath;
        return false;
    }

    PendingCmd cmd{};
    cmd.kind   = PendingCmdKind::LoadTape;
    cmd.argStr = clean;
    EnqueuePendingCmd(cmd);

    if (outPath) *outPath = mtasPath;
    return true;
}


// ============================================================================
//  Pause-Time Input Latch API
// ============================================================================

void TasEngine::SetLatchButtons(std::uint32_t padButtons, bool isPulse,
                                std::uint64_t cmdButtons, bool hasCmdOverride) {
    std::lock_guard<std::mutex> lk(stateMx_);
    if (isPulse) {
        latch_.pulsePadButtons = padButtons & 0xFFFFU;
    } else {
        latch_.holdPadButtons = padButtons & 0xFFFFU;
    }
    if (hasCmdOverride) {
        latch_.hasCmdOverride = true;
        latch_.cmdButtons     = cmdButtons & addr::kCmdCtrlButtonsMask;
    }
    latch_.armed = (latch_.holdPadButtons != 0U || latch_.pulsePadButtons != 0U ||
                    latch_.holdHotbar != 0U || latch_.pulseHotbar != 0U ||
                    latch_.hasStick || latch_.hasCam || latch_.hasCmdOverride);
}

void TasEngine::SetLatchStick(float lx, float ly, float rx, float ry, float lt, float rt) {
    std::lock_guard<std::mutex> lk(stateMx_);
    latch_.hasStick = true;
    latch_.lx       = ClampUnit(lx);
    latch_.ly       = ClampUnit(ly);
    latch_.rx       = ClampUnit(rx);
    latch_.ry       = ClampUnit(ry);
    latch_.lt       = Clamp01(lt);
    latch_.rt       = Clamp01(rt);
    latch_.armed    = true;
}

void TasEngine::SetLatchHotbar(std::uint16_t hotbarMask, bool isPulse) {
    std::lock_guard<std::mutex> lk(stateMx_);
    const std::uint16_t m = static_cast<std::uint16_t>(hotbarMask & kHotbarAllMask);
    if (isPulse) {
        latch_.pulseHotbar = m;
    } else {
        latch_.holdHotbar = m;
    }
    latch_.armed = (latch_.holdPadButtons != 0U || latch_.pulsePadButtons != 0U ||
                    latch_.holdHotbar != 0U || latch_.pulseHotbar != 0U ||
                    latch_.hasStick || latch_.hasCam || latch_.hasCmdOverride);
}

void TasEngine::SetLatchCam(float pitch, float yaw, bool enable) {
    std::lock_guard<std::mutex> lk(stateMx_);
    latch_.hasCam = enable && std::isfinite(pitch) && std::isfinite(yaw);
    if (latch_.hasCam) {
        latch_.camPitch = pitch;
        latch_.camYaw   = yaw;
    }
    latch_.armed = (latch_.holdPadButtons != 0U || latch_.pulsePadButtons != 0U ||
                    latch_.holdHotbar != 0U || latch_.pulseHotbar != 0U ||
                    latch_.hasStick || latch_.hasCam || latch_.hasCmdOverride);
}

void TasEngine::ClearLatch() {
    std::lock_guard<std::mutex> lk(stateMx_);
    latch_ = TasLatchState{};
    latchReleasePending_.store(false, std::memory_order_release);
}

TasLatchState TasEngine::GetLatchState() const {
    std::lock_guard<std::mutex> lk(stateMx_);
    return latch_;
}

// ============================================================================
//  Diagnostics & Phase-0 Probe
// ============================================================================

TasStatusSnapshot TasEngine::GetStatusSnapshot() {
    TasStatusSnapshot s{};
    s.mode                = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    s.paused              = paused_.load(std::memory_order_acquire);
    s.turboActive         = turboActive_.load(std::memory_order_acquire);
    s.ffMode              = GetFfMode();
    s.ffPreviewMs         = GetFfPreviewMs();
    s.renderSkipActive    = IsRenderSkipActive();
    s.ffMtMode            = GetFfMtMode();
    s.ffMtRequestedThreads = GetFfMtRequestedThreads();
    s.ffMtEffectiveThreads = GetFfMtEffectiveThreads();
    s.ffMtActive          = IsFfMtActive();
    s.ffMtTripwireTripped = IsFfMtTripwireTripped();
    s.ffMtTripwireRva     = GetFfMtTripwireRva();
    s.patchP1Active       = IsPatchP1Active();
    s.liveSimFps          = GetLiveSimFps();
    s.hasFfTarget         = hasFfTarget_.load(std::memory_order_acquire);
    s.ffTargetFrame       = ffTargetFrame_.load(std::memory_order_acquire);
    s.slowFactor          = slowFactor_.load(std::memory_order_acquire);
    s.curFrame            = curFrame_.load(std::memory_order_acquire);
    s.totalFrames         = frameCount_.load(std::memory_order_acquire);
    s.recFingerprintCount = recFpCount_.load(std::memory_order_acquire);
    s.refFingerprintCount = refFpCount_.load(std::memory_order_acquire);
    s.installedHookMask   = installedHookMask_.load(std::memory_order_acquire);
    s.mainTimingTicks     = mainTimingTicks_.load(std::memory_order_acquire);
    s.hook0RechainCount   = hook0RechainCount_.load(std::memory_order_acquire);
    s.hook0Health         = GetHook0Health(s.hook0LiveBytes, &s.hasHook0LiveBytes);
    s.hasRngMode          = HostSupportsEngineMode(host_);
    s.rngMode             = s.hasRngMode ? host_->GetEngineMode() : 0U;
    {
        std::uintptr_t mhMain = cachedMhMain_.load(std::memory_order_acquire);
        if (!IsUserPtr(mhMain) && exeBase_ && (exeBase_ + addr::kRvaSMhMainPtr + 8U) <= exeEnd_) {
            (void)mhw_sdk::TryReadPtrSEH(exeBase_ + addr::kRvaSMhMainPtr, mhMain);
        }
        std::uint8_t  created = 0U;
        std::uint32_t curThr  = 0U;
        std::uint32_t reqThr  = 0U;
        if (ReadMainThreadFieldsSEH(mhMain, created, curThr, reqThr)) {
            s.liveThreadNum    = curThr;
            s.hasLiveThreadNum = true;
        }
    }
    s.externalPauseWarned = externalPauseWarned_.load(std::memory_order_acquire);
    s.verify10Active      = verify10Active_.load(std::memory_order_acquire);
    s.verify10Trial       = verify10Trial_.load(std::memory_order_acquire);
    s.verify10TotalTrials = verify10TotalTrials_.load(std::memory_order_acquire);
    s.verify10Passed      = verify10Passed_.load(std::memory_order_acquire);
    s.autoSkipCg          = autoSkipCg_.load(std::memory_order_acquire);
    s.joinBlockEnabled    = joinBlockEnabled_.load(std::memory_order_acquire);
    s.joinBlockLockedMask = joinBlockLockedMask_.load(std::memory_order_acquire);
    s.autoVerifyArmed     = autoVerifyArmed_.load(std::memory_order_acquire);
    s.autoRecEnabled      = autoRecEnabled_.load(std::memory_order_acquire);
    s.autoRecActive       = autoRecActiveAtomic_.load(std::memory_order_acquire);
    s.autoRecMaxResets    = autoRecMaxResets_.load(std::memory_order_acquire);
    s.targetFps           = GetTargetFps();

    {
        std::lock_guard<std::mutex> lk(stateMx_);
        s.hasFirstDivergence = hasFirstDivergence_.load(std::memory_order_acquire);
        s.firstDivergence    = firstDivergence_;
        s.latch              = latch_;
        s.tapeName           = tapeName_;
        s.lastAutoSavedTape  = lastAutoSavedTape_;
        s.tapeF0Anchor       = tapeMeta_.f0Anchor;
        s.tapeFps            = SanitizeTargetFps(tapeMeta_.fps);
        s.tapeBiqSetId       = tapeMeta_.biqSetId;
        s.tapeBiqEquip       = tapeMeta_.biqEquip;
        s.tapeBiqItemStore   = tapeMeta_.biqItemStore;
        s.tapeBiqFoodId      = tapeMeta_.biqFoodId;
        s.tapeBiqSetName     = tapeMeta_.biqSetName;
        s.tapeBiqFoodName    = tapeMeta_.biqFoodName;
    }
    s.biqAppliedSetId = lastAppliedBiqSetId_;

    GetSweetspotSnapshot(s.sweetspotModeStr, s.sweetspotStats);

    s.biqConnected = betterInq_.IsConnected();
    if (!s.biqConnected) {
        s.biqConnected = betterInq_.EnsureConnected();
    }
    s.biqLastErr = betterInq_.LastAcquireError();
    if (s.biqConnected) {
        (void)betterInq_.GetStatus(s.biqStatus);
    }

    if (exeBase_ && exeEnd_ > exeBase_) {
        std::uint16_t liveThkSeq  = 0U;
        std::uint16_t liveCritSeq = 0U;
        QueryLiveThkCritSeq(liveThkSeq, liveCritSeq);
        s.hasTelemetry = CollectTelemetrySEH(exeBase_, exeEnd_, s.curFrame, liveThkSeq, liveCritSeq, s.telemetry, s.targetFps);
    }
    return s;
}

bool TasEngine::RunPhase0Probe(std::string& outReport) {
    char buf[4096]{};
    const bool ok = DumpPhase0ProbeSEH(exeBase_, exeEnd_, buf, sizeof(buf));
    outReport = buf;

    const std::uintptr_t mhMain  = cachedMhMain_.load(std::memory_order_acquire);
    const std::uintptr_t uPlayer = FindMainPlayerSEH(exeBase_, exeEnd_);
    const std::uintptr_t cmdCtrl = cachedMainCmdCtrl_.load(std::memory_order_acquire);
    const bool cmdOk = CheckPlayerControllableSEH(exeBase_, exeEnd_, uPlayer, cmdCtrl);

    std::uint32_t gameLock     = 0U;
    std::uint8_t  restrictFlag = 0U;
    ReadControllabilityDiagSEH(exeBase_, uPlayer, gameLock, restrictFlag);
    const char* rngStr = HostSupportsEngineMode(host_) ? RngModeName(host_->GetEngineMode()) : "N/A";

    std::uint8_t h0Live[8]{};
    bool         hasH0Live = false;
    const Hook0Health h0Health = GetHook0Health(h0Live, &hasH0Live);
    const std::uint64_t ticks  = mainTimingTicks_.load(std::memory_order_acquire);
    const std::uint32_t rech   = hook0RechainCount_.load(std::memory_order_acquire);

    std::uint64_t wallMs = 0ULL;
    std::uint32_t wallF  = 0U;
    std::uint8_t  fixFr  = 0U;
    float         fpsLim = 0.0f;
    std::uint32_t reqThr = 0U;
    std::uint8_t  pNext  = 0U;
    std::uint8_t  pIdle  = 0U;
    std::uint32_t swapI  = 0U;
    (void)ReadMainTimingFieldsSEH(mhMain, wallMs, wallF, fixFr, fpsLim, reqThr, pNext, pIdle);
    (void)ReadSwapIntervalSEH(exeBase_, swapI);

    std::uint32_t curShortcutPage = 0U;
    const bool hasShortcutPage = ReadShortcutPageSEH(exeBase_, exeEnd_, curShortcutPage);
    std::uint32_t curGuiMode = 0U;
    const bool hasGuiMode = ReadGuiInputModeSEH(exeBase_, exeEnd_, curGuiMode);

    std::uint8_t  thrCreated = 0U;
    std::uint32_t curThr     = 0U;
    std::uint32_t curReqThr  = 0U;
    (void)ReadMainThreadFieldsSEH(mhMain, thrCreated, curThr, curReqThr);

    char extra[1152]{};
    std::snprintf(extra, sizeof(extra),
                  "\n[Runtime] hooks=0x%06X ticks=%llu hook0=%s(rechains=%u live=%02X %02X %02X %02X %02X) mhMain=0x%llX thr=%u(req=%u,cr=%u) fixFr=%u fpsLim=%.1f swapInt=%u pNext=%u pIdle=%u cmdCtrl=0x%llX cmdOk=%d(gameLock=0x%X restrict=%u) rngMode=%s shortcutPage=%s%u guiMode=%s%u ffMode=%s/%ums(skipAct=%u,simFps=%.1f,skipped=%llu,shSkip=%llu,dmSkip=%llu,netSkip=%llu)",
                  installedHookMask_.load(std::memory_order_acquire),
                  static_cast<unsigned long long>(ticks),
                  Hook0HealthName(h0Health), rech,
                  h0Live[0], h0Live[1], h0Live[2], h0Live[3], h0Live[4],
                  static_cast<unsigned long long>(mhMain),
                  curThr, curReqThr, static_cast<unsigned>(thrCreated),
                  static_cast<unsigned>(fixFr), static_cast<double>(fpsLim),
                  swapI, static_cast<unsigned>(pNext), static_cast<unsigned>(pIdle),
                  static_cast<unsigned long long>(cmdCtrl), cmdOk ? 1 : 0,
                  gameLock, static_cast<unsigned>(restrictFlag), rngStr,
                  hasShortcutPage ? "" : "N/A/", curShortcutPage,
                  hasGuiMode ? "" : "N/A/", curGuiMode,
                  FfModeName(GetFfMode()), static_cast<unsigned>(GetFfPreviewMs()),
                  IsRenderSkipActive() ? 1U : 0U, static_cast<double>(GetLiveSimFps()),
                  static_cast<unsigned long long>(renderSkipCtrl_.SkippedFrameCount()),
                  static_cast<unsigned long long>(renderSkipCtrl_.ShadowCullSkippedCount()),
                  static_cast<unsigned long long>(renderSkipCtrl_.DrawModelSkippedCount()),
                  static_cast<unsigned long long>(renderSkipCtrl_.NetworkMoveSkippedCount()));
    outReport += extra;
    return ok;
}

// ============================================================================
//  Phase 1A: Condition-Gated Stepping, Hot-Edit, RerunTo & Dual-Channel IPC
// ============================================================================

void TasEngine::CancelCondStepInternal() noexcept {
    condStepActive_.store(false, std::memory_order_release);
    condStepSpec_        = TasCondStepSpec{};
    condStepElapsed_     = 0U;
    condStepSawHitstop_  = false;
    condStepArmNextTick_ = false;
}

void TasEngine::EvaluateCondStepAfterTick(const TasTelemetrySnapshot& curSnap,
                                          EngineMode curMode) noexcept {
    if (!condStepActive_.load(std::memory_order_acquire)) return;

    ++condStepElapsed_;
    if (condstep_detail::IsHitstopActive(curSnap)) {
        condStepSawHitstop_ = true;
    }

    const TasCondStepEvalResult res = EvaluateCondStep(
        condStepSpec_,
        condStepStartSnap_,
        condStepPrevSnap_,
        curSnap,
        condStepSawHitstop_,
        condStepElapsed_,
        GetTargetFps());
    condStepPrevSnap_ = curSnap;

    if (res.triggered || res.timedOut) {
        condStepActive_.store(false, std::memory_order_release);
        condStepTriggered_   = res.triggered;
        condStepTimedOut_    = res.timedOut;
        condStepArmNextTick_ = false;
        try {
            condStepLastReason_ = res.reason;
        } catch (...) {
        }
        if (curMode == EngineMode::Playing || curMode == EngineMode::Recording) {
            pendingAutoPause_ = true;
        }
        shmDirty_.store(true, std::memory_order_release);
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] StepUntil %s: %s",
                       res.triggered ? "TRIGGERED" : "TIMEOUT", res.reason);
        }
        if (host_ && host_->ChatPrintfAsync) {
            host_->ChatPrintfAsync("[tas] StepUntil %s: %s",
                                   res.triggered ? "stopped" : "timeout", res.reason);
        }
    } else if (curMode == EngineMode::Paused) {
        if (pausedFromPlaying_.load(std::memory_order_acquire) &&
            curFrame_.load(std::memory_order_acquire) >= frames_.size()) {
            condStepActive_.store(false, std::memory_order_release);
            condStepTimedOut_    = true;
            condStepArmNextTick_ = false;
            try {
                condStepLastReason_ = "Reached end of tape before condition triggered";
            } catch (...) {
            }
            pausedFromPlaying_.store(false, std::memory_order_release);
            shmDirty_.store(true, std::memory_order_release);
            if (host_ && host_->ChatPrintAsync) {
                host_->ChatPrintAsync("[tas] StepUntil stopped: reached end of tape.");
            }
        } else {
            condStepArmNextTick_ = true;
        }
    }
}

bool TasEngine::StepUntil(const TasCondStepSpec& spec) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] StepUntil failed: TAS engine not initialized.");
        return false;
    }
    if (spec.kind == TasCondStepKind::None) {
        return CancelStepUntil();
    }
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (curM == EngineMode::Restarting || curM == EngineMode::Verify10 ||
        GetRestartStage() != RestartStage::None) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot step-until while restarting or running verify.");
        return false;
    }
    PendingCmd cmd{};
    cmd.kind     = PendingCmdKind::StepUntil;
    cmd.condSpec = spec;
    EnqueuePendingCmd(cmd);
    return true;
}

bool TasEngine::CancelStepUntil() {
    if (!IsInitialized()) return false;
    PendingCmd cmd{};
    cmd.kind = PendingCmdKind::CancelStepUntil;
    EnqueuePendingCmd(cmd);
    return true;
}

bool TasEngine::RerunTo(std::uint32_t targetFrame,
                        bool useTurbo,
                        std::uint32_t questId,
                        std::int32_t biqSetId) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Rerun failed: TAS engine not initialized.");
        return false;
    }
    if (frameCount_.load(std::memory_order_acquire) == 0U) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Rerun failed: no frames in memory.");
        return false;
    }
    PendingCmd cmd{};
    cmd.kind     = PendingCmdKind::RerunTo;
    cmd.argU32   = questId; // 0 = resolve from loaded tape's [meta] quest_id (fallback Fatalis)
    cmd.argU32_2 = targetFrame;
    cmd.argI32   = biqSetId;
    cmd.argBool  = useTurbo;
    EnqueuePendingCmd(cmd);
    return true;
}

bool TasEngine::GetBetterInqSetsSnapshot(std::vector<TasIpcBiqSetEntry>& outSets) noexcept {
    outSets.clear();
    try {
        if (!betterInq_.IsConnected()) {
            (void)betterInq_.EnsureConnected();
        }
        if (!betterInq_.IsConnected()) {
            return false;
        }
        std::vector<BetterINQ_SetInfo> sets;
        if (!betterInq_.ListSets(sets)) {
            return false;
        }
        std::vector<BetterINQ_FoodInfo> foods;
        (void)betterInq_.ListFoods(foods);

        outSets.reserve(sets.size());
        for (const auto& s : sets) {
            TasIpcBiqSetEntry e{};
            e.id         = s.id;
            e.equip      = s.equip;
            e.itemStore  = s.itemStore;
            e.food       = s.food;
            e.quest      = s.quest;
            e.linkRadial = s.linkRadial ? 1U : 0U;
            std::snprintf(e.name, sizeof(e.name), "%s", s.nameUtf8);
            if (s.food >= 0) {
                for (const auto& f : foods) {
                    if (f.id == s.food) {
                        std::snprintf(e.foodName, sizeof(e.foodName), "%s", f.nameUtf8);
                        break;
                    }
                }
            }
            outSets.push_back(e);
        }
        return true;
    } catch (...) {
        outSets.clear();
        return false;
    }
}

bool TasEngine::SetTapeBiqMeta(const TasIpcSetTapeBiqReq& req, std::string* outErr) {
    std::lock_guard<std::mutex> lk(stateMx_);
    if (!IsHotEditAllowedLocked(outErr)) return false;

    if (req.setId <= 0) {
        tapeMeta_.biqSetId     = -1;
        tapeMeta_.biqSetName.clear();
        tapeMeta_.biqEquip     = 0;
        tapeMeta_.biqItemStore = 0;
        tapeMeta_.biqFoodId    = -1;
        tapeMeta_.biqFoodName.clear();
    } else {
        char cleanSet[128]{};
        char cleanFood[64]{};
        std::memcpy(cleanSet, req.setName, sizeof(cleanSet) - 1U);
        std::memcpy(cleanFood, req.foodName, sizeof(cleanFood) - 1U);
        cleanSet[sizeof(cleanSet) - 1U]   = '\0';
        cleanFood[sizeof(cleanFood) - 1U] = '\0';

        tapeMeta_.biqSetId     = req.setId;
        tapeMeta_.biqSetName   = cleanSet;
        tapeMeta_.biqEquip     = (req.equip >= 0) ? req.equip : 0;
        tapeMeta_.biqItemStore = (req.itemStore >= 0) ? req.itemStore : 0;
        tapeMeta_.biqFoodId    = req.foodId;
        tapeMeta_.biqFoodName  = cleanFood;
    }

    hasUnsavedEdits_.store(true, std::memory_order_release);
    tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);
    return true;
}

bool TasEngine::TakeOverRecord(bool startPaused, std::uint32_t slowFactor) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] TakeOver failed: TAS engine not initialized.");
        return false;
    }
    if (IsAutoRecActive()) {
        if (host_ && host_->Log) host_->Log(selfId_, "[tas] TakeOverRecord rejected: active Auto-Record session.");
        if (host_ && host_->ChatPrint) {
            host_->ChatPrint("[tas] Cannot TakeOver during active Auto-Record (stop/save or load an auto/ tape first).");
        }
        return false;
    }
    if (IsMultiplayerQuestLive()) {
        if (host_ && host_->Log) host_->Log(selfId_, "[tas] TakeOverRecord rejected: multiplayer quest active (solo only).");
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot record in multiplayer quest (solo only).");
        return false;
    }
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if ((curM != EngineMode::Paused && curM != EngineMode::Playing) ||
        GetRestartStage() != RestartStage::None ||
        verify10Active_.load(std::memory_order_acquire)) {
        if (host_ && host_->ChatPrint) {
            host_->ChatPrint("[tas] TakeOver & Record requires PAUSED or PLAYING mode.");
        }
        return false;
    }
    PendingCmd cmd{};
    cmd.kind    = PendingCmdKind::TakeOverRecord;
    cmd.argBool = startPaused;
    cmd.argU32  = slowFactor;
    EnqueuePendingCmd(cmd);
    return true;
}

bool TasEngine::IsHotEditAllowedLocked(std::string* outErr) const {
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if ((curM != EngineMode::Idle && curM != EngineMode::Paused) ||
        GetRestartStage() != RestartStage::None ||
        verify10Active_.load(std::memory_order_acquire) ||
        condStepActive_.load(std::memory_order_acquire)) {
        if (outErr) *outErr = "Pause or stop playback/recording before editing tape frames";
        return false;
    }
    return true;
}

std::vector<TasTapeMarker> TasEngine::GetMarkersSnapshot() const {
    std::lock_guard<std::mutex> lk(stateMx_);
    return tapeMarkers_;
}

bool TasEngine::AddOrUpdateMarker(std::uint32_t frame, const char* name, std::string* outErr) {
    if (!name || name[0] == '\0') {
        if (outErr) *outErr = "Marker name cannot be empty";
        return false;
    }
    std::string clean;
    for (const char* p = name; *p != '\0' && clean.size() < 63U; ++p) {
        const unsigned char c = static_cast<unsigned char>(*p);
        if (c >= 0x20U && c != 0x7FU && c != '"' && c != '\r' && c != '\n') {
            clean.push_back(*p);
        }
    }
    if (clean.empty()) {
        if (outErr) *outErr = "Marker name contains no valid characters";
        return false;
    }
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        bool updated = false;
        for (auto& m : tapeMarkers_) {
            if (m.name == clean) {
                m.frame = frame;
                updated = true;
                break;
            }
        }
        if (!updated) {
            constexpr std::size_t kMaxMarkers = 4096U;
            if (tapeMarkers_.size() >= kMaxMarkers) {
                if (outErr) *outErr = "Marker limit reached (max 4096)";
                return false;
            }
            TasTapeMarker mk{};
            mk.frame = frame;
            mk.name  = clean;
            tapeMarkers_.push_back(std::move(mk));
        }
        std::sort(tapeMarkers_.begin(), tapeMarkers_.end(),
                  [](const TasTapeMarker& a, const TasTapeMarker& b) {
                      if (a.frame != b.frame) return a.frame < b.frame;
                      return a.name < b.name;
                  });
    }
    hasUnsavedEdits_.store(true, std::memory_order_release);
    tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);
    return true;
}

bool TasEngine::DeleteMarker(const char* name, std::string* outErr) {
    if (!name || name[0] == '\0') {
        if (outErr) *outErr = "Marker name cannot be empty";
        return false;
    }
    bool removed = false;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        const auto oldSz = tapeMarkers_.size();
        tapeMarkers_.erase(
            std::remove_if(tapeMarkers_.begin(), tapeMarkers_.end(),
                           [name](const TasTapeMarker& m) { return m.name == name; }),
            tapeMarkers_.end());
        removed = (tapeMarkers_.size() != oldSz);
    }
    if (!removed) {
        if (outErr) *outErr = "Marker not found";
        return false;
    }
    hasUnsavedEdits_.store(true, std::memory_order_release);
    tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);
    return true;
}

bool TasEngine::EditGetFramesRange(std::uint32_t startFrame,
                                   std::uint32_t count,
                                   std::vector<TasFrame>& outFrames) const {
    outFrames.clear();
    const std::uint32_t total = frames_.size();
    if (startFrame >= total || count == 0U) return true;
    const std::uint32_t avail = total - startFrame;
    const std::uint32_t n = (count < avail) ? count : avail;
    if (n > kTasIpcMaxFrameBatch) return false;
    try {
        outFrames.resize(n);
    } catch (...) {
        return false;
    }
    for (std::uint32_t i = 0U; i < n; ++i) {
        if (!frames_.tryGet(startFrame + i, outFrames[i])) {
            outFrames.resize(i);
            break;
        }
    }
    return true;
}

bool TasEngine::EditSetFramesRange(std::uint32_t startFrame,
                                   const TasFrame* frames,
                                   std::uint32_t count,
                                   std::string* outErr) {
    if (!frames || count == 0U || count > kTasIpcMaxFrameBatch) {
        if (outErr) *outErr = "Invalid frame batch count";
        return false;
    }
    std::lock_guard<std::mutex> lk(stateMx_);
    if (!IsHotEditAllowedLocked(outErr)) return false;
    const std::uint32_t curSz = frames_.size();
    if (startFrame > curSz) {
        if (outErr) *outErr = "Start frame out of bounds (contiguous edits/appends only)";
        return false;
    }
    if (startFrame > PagedFrameBuffer::kMaxFrames ||
        count > (PagedFrameBuffer::kMaxFrames - startFrame)) {
        if (outErr) *outErr = "Frame range exceeds maximum buffer capacity";
        return false;
    }
    for (std::uint32_t i = 0U; i < count; ++i) {
        if (!frames_.setFrame(startFrame + i, frames[i])) {
            if (outErr) *outErr = "Failed to allocate frame page";
            return false;
        }
    }
    frameCount_.store(frames_.size(), std::memory_order_release);
    hasUnsavedEdits_.store(true, std::memory_order_release);
    tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);
    return true;
}

bool TasEngine::EditInsertFrames(std::uint32_t atFrame,
                                 std::uint32_t count,
                                 const TasFrame* framesOrNull,
                                 std::string* outErr) {
    if (count == 0U || count > kTasIpcMaxFrameBatch) {
        if (outErr) *outErr = "Invalid insert frame count";
        return false;
    }
    std::lock_guard<std::mutex> lk(stateMx_);
    if (!IsHotEditAllowedLocked(outErr)) return false;
    if (!frames_.insertFrames(atFrame, count, framesOrNull)) {
        if (outErr) *outErr = "Insert out of bounds or out of memory";
        return false;
    }
    for (auto& m : tapeMarkers_) {
        if (m.frame >= atFrame) {
            m.frame += count;
        }
    }
    frameCount_.store(frames_.size(), std::memory_order_release);
    hasUnsavedEdits_.store(true, std::memory_order_release);
    tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);
    return true;
}

bool TasEngine::EditDeleteFrames(std::uint32_t atFrame,
                                 std::uint32_t count,
                                 std::string* outErr) {
    if (count == 0U || count > kTasIpcMaxFrameBatch) {
        if (outErr) *outErr = "Invalid delete frame count";
        return false;
    }
    std::lock_guard<std::mutex> lk(stateMx_);
    if (!IsHotEditAllowedLocked(outErr)) return false;
    const std::uint32_t beforeSz = frames_.size();
    if (!frames_.deleteFrames(atFrame, count)) {
        if (outErr) *outErr = "Delete start frame out of bounds";
        return false;
    }
    const std::uint32_t afterSz   = frames_.size();
    const std::uint32_t actualDel = beforeSz - afterSz;
    const std::uint32_t delEnd    = atFrame + actualDel;
    tapeMarkers_.erase(
        std::remove_if(tapeMarkers_.begin(), tapeMarkers_.end(),
                       [atFrame, delEnd](const TasTapeMarker& m) {
                           return m.frame >= atFrame && m.frame < delEnd;
                       }),
        tapeMarkers_.end());
    for (auto& m : tapeMarkers_) {
        if (m.frame >= delEnd) {
            m.frame -= actualDel;
        }
    }
    if (curFrame_.load(std::memory_order_acquire) > afterSz) {
        curFrame_.store(afterSz, std::memory_order_release);
    }
    frameCount_.store(afterSz, std::memory_order_release);
    hasUnsavedEdits_.store(true, std::memory_order_release);
    tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);
    return true;
}

bool TasEngine::EditTruncateFrames(std::uint32_t newCount, std::string* outErr) {
    std::lock_guard<std::mutex> lk(stateMx_);
    if (!IsHotEditAllowedLocked(outErr)) return false;
    if (!frames_.truncate(newCount)) {
        if (outErr) *outErr = "Truncate count exceeds current tape length";
        return false;
    }
    tapeMarkers_.erase(
        std::remove_if(tapeMarkers_.begin(), tapeMarkers_.end(),
                       [newCount](const TasTapeMarker& m) { return m.frame > newCount; }),
        tapeMarkers_.end());
    if (curFrame_.load(std::memory_order_acquire) > newCount) {
        curFrame_.store(newCount, std::memory_order_release);
    }
    frameCount_.store(newCount, std::memory_order_release);
    hasUnsavedEdits_.store(true, std::memory_order_release);
    tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);
    return true;
}

void TasEngine::PublishShmOnMainThread(const TasTelemetrySnapshot* optFreshSnap,
                                       const TasDesyncFingerprint* optNewFp,
                                       bool forcePublish) noexcept {
    if (!ipcServer_.IsRunning() || shuttingDown_.load(std::memory_order_acquire)) return;

    try {
        if (optNewFp != nullptr) {
            const std::size_t slot = static_cast<std::size_t>(shmFpRingWriteCount_ % kTasShmFpRingSz);
            shmScratch_.fpRing[slot] = *optNewFp;
            ++shmFpRingWriteCount_;
            shmDirty_.store(true, std::memory_order_release);
        }
        if (optFreshSnap != nullptr) {
            lastPublishedSnap_    = *optFreshSnap;
            hasLastPublishedSnap_ = true;
            shmDirty_.store(true, std::memory_order_release);
        }

        const std::uint64_t nowMs     = ::GetTickCount64();
        const bool          highSpeed = turboActive_.load(std::memory_order_acquire) ||
                                        verify10Active_.load(std::memory_order_acquire);
        const bool          due16ms   = (nowMs - shmLastPublishMs_) >= 16ULL;
        if (!forcePublish && !due16ms && (highSpeed || !shmDirty_.load(std::memory_order_acquire))) {
            return;
        }

        // If no fresh telemetry was passed and we're due for a periodic refresh, collect read-only SEH telemetry
        if (optFreshSnap == nullptr && exeBase_ && exeEnd_ > exeBase_ && (forcePublish || due16ms)) {
            std::uint16_t liveThkSeq  = 0U;
            std::uint16_t liveCritSeq = 0U;
            QueryLiveThkCritSeq(liveThkSeq, liveCritSeq);
            TasTelemetrySnapshot liveSnap{};
            const std::uint32_t curF = curFrame_.load(std::memory_order_acquire);
            if (CollectTelemetrySEH(exeBase_, exeEnd_, curF, liveThkSeq, liveCritSeq, liveSnap, GetTargetFps())) {
                lastPublishedSnap_    = liveSnap;
                hasLastPublishedSnap_ = true;
            }
        }

        shmLastPublishMs_ = nowMs;
        shmDirty_.store(false, std::memory_order_release);

        auto copyStr = [](char* dst, std::size_t cap, const std::string& src) noexcept {
            if (!dst || cap == 0U) return;
            const std::size_t n = (src.size() < cap - 1U) ? src.size() : (cap - 1U);
            if (n > 0U) std::memcpy(dst, src.data(), n);
            dst[n] = '\0';
        };
        auto copyCStr = [](char* dst, std::size_t cap, const char* src) noexcept {
            if (!dst || cap == 0U) return;
            if (!src) { dst[0] = '\0'; return; }
            const std::size_t len = std::strlen(src);
            const std::size_t n   = (len < cap - 1U) ? len : (cap - 1U);
            if (n > 0U) std::memcpy(dst, src, n);
            dst[n] = '\0';
        };

        // Refresh Better-IN-Q live stage/activeSet for Studio (throttled; auto-connect every 2s)
        if (!betterInq_.IsConnected()) {
            if (lastShmBiqConnectTryMs_ == 0ULL || (nowMs - lastShmBiqConnectTryMs_) >= 2000ULL) {
                lastShmBiqConnectTryMs_ = nowMs;
                (void)betterInq_.EnsureConnected();
            }
        }
        const RestartStage curRstStage = GetRestartStage();
        if (betterInq_.IsConnected()) {
            if (forcePublish || curRstStage != RestartStage::None ||
                lastShmBiqPollMs_ == 0ULL || (nowMs - lastShmBiqPollMs_) >= 250ULL) {
                BetterINQ_Status liveBiSt{};
                if (betterInq_.GetStatus(liveBiSt)) {
                    ObserveBiqStatus(liveBiSt);
                    cachedShmBiqStatus_ = liveBiSt;
                    lastShmBiqPollMs_   = nowMs;
                    // If the player returned to Gathering Hub outside TAS restart, clear cached in-quest applied set
                    // so the next Hub departure always applies cleanly.
                    if (curRstStage == RestartStage::None && liveBiSt.stage == 1U) {
                        lastAppliedBiqSetId_ = -1;
                    }
                }
            }
        } else {
            cachedShmBiqStatus_ = BetterINQ_Status{};
            cachedShmBiqStatus_.activeSet = -1;
            cachedShmBiqStatus_.food      = -1;
        }

        std::uint32_t flags = kShmFlagNone;
        if (paused_.load(std::memory_order_acquire))                flags |= kShmFlagPaused;
        if (turboActive_.load(std::memory_order_acquire))           flags |= kShmFlagTurbo;
        if (hasFfTarget_.load(std::memory_order_acquire))           flags |= kShmFlagHasFfTarget;
        if (verify10Active_.load(std::memory_order_acquire))        flags |= kShmFlagVerifyActive;
        if (condStepActive_.load(std::memory_order_acquire))        flags |= kShmFlagCondStepActive;
        if (betterInq_.IsConnected())                               flags |= kShmFlagBiqConnected;
        if (hasFirstDivergence_.load(std::memory_order_acquire))    flags |= kShmFlagHasDivergence;
        if (hasLastPublishedSnap_)                                  flags |= kShmFlagHasTelemetry;
        if (hasUnsavedRecording_.load(std::memory_order_acquire) ||
            (splicedRecording_ && hasUnsavedEdits_.load(std::memory_order_acquire))) {
            flags |= kShmFlagHasUnsavedRec;
        }
        if (hasUnsavedEdits_.load(std::memory_order_acquire))       flags |= kShmFlagHasUnsavedEdits;
        if (autoSkipCg_.load(std::memory_order_acquire))            flags |= kShmFlagAutoSkipCg;
        if (pausedFromRecording_.load(std::memory_order_acquire))   flags |= kShmFlagPausedFromRec;
        if (pausedFromPlaying_.load(std::memory_order_acquire))     flags |= kShmFlagPausedFromPlay;
        if (sweetspotActive_.load(std::memory_order_acquire))       flags |= kShmFlagSweetspotActive;
        if (condStepTriggered_)                                     flags |= kShmFlagCondStepTriggered;
        if (condStepTimedOut_)                                      flags |= kShmFlagCondStepTimedOut;
        if (externalPauseWarned_.load(std::memory_order_acquire))   flags |= kShmFlagExternalPauseWarn;
        const bool skipActNow = IsRenderSkipActive();
        if (skipActNow)                                             flags |= kShmFlagRenderSkipActive;
        if (autoRecEnabled_.load(std::memory_order_acquire))        flags |= kShmFlagAutoRecEnabled;
        if (autoRecActiveAtomic_.load(std::memory_order_acquire))   flags |= kShmFlagAutoRecActive;

        shmScratch_.pid                   = static_cast<std::uint32_t>(::GetCurrentProcessId());
        shmScratch_.flags                 = flags;
        shmScratch_.exeBase               = static_cast<std::uint64_t>(exeBase_);
        shmScratch_.mainTimingTicks       = mainTimingTicks_.load(std::memory_order_acquire);
        shmScratch_.simTickCounter        = simTickCounter_.load(std::memory_order_acquire);
        shmScratch_.tapeEditGen           = tapeEditGen_.load(std::memory_order_acquire);
        shmScratch_.fpRingWriteCount      = shmFpRingWriteCount_;
        shmScratch_.curFrame              = curFrame_.load(std::memory_order_acquire);
        shmScratch_.totalFrames           = frameCount_.load(std::memory_order_acquire);
        shmScratch_.ffTargetFrame         = ffTargetFrame_.load(std::memory_order_acquire);
        shmScratch_.slowFactor            = slowFactor_.load(std::memory_order_acquire);
        shmScratch_.installedHookMask     = installedHookMask_.load(std::memory_order_acquire);
        shmScratch_.rngMode               = HostSupportsEngineMode(host_) ? host_->GetEngineMode() : 0U;
        shmScratch_.recFpCount            = recFpCount_.load(std::memory_order_acquire);
        shmScratch_.refFpCount            = refFpCount_.load(std::memory_order_acquire);
        shmScratch_.verifyTrial           = verify10Trial_.load(std::memory_order_acquire);
        shmScratch_.verifyTotalTrials     = verify10TotalTrials_.load(std::memory_order_acquire);
        shmScratch_.verifyPassed          = verify10Passed_.load(std::memory_order_acquire);
        shmScratch_.condStepParam         = condStepSpec_.param;
        shmScratch_.condStepMaxFrames     = condStepSpec_.maxFrames;
        shmScratch_.condStepElapsedFrames = condStepElapsed_;
        shmScratch_.mode                  = mode_.load(std::memory_order_acquire);
        shmScratch_.hook0Health           = static_cast<std::uint8_t>(GetHook0Health());
        shmScratch_.condStepKind          = static_cast<std::uint8_t>(condStepSpec_.kind);
        shmScratch_.masterSeed            = (host_ && host_->GetMasterSeed) ? host_->GetMasterSeed() : 0ULL;
        shmScratch_.biqStage              = betterInq_.IsConnected() ? cachedShmBiqStatus_.stage : 0U;
        shmScratch_.biqActiveSetId        = betterInq_.IsConnected() ? EffectiveBiqActiveSet(cachedShmBiqStatus_) : -1;
        shmScratch_.biqAppliedSetId       = lastAppliedBiqSetId_;
        shmScratch_.restartSubStage       = static_cast<std::uint8_t>(curRstStage);

        std::uint8_t  thrCreated = 0U;
        std::uint32_t curThr     = 0U;
        std::uint32_t curReqThr  = 0U;
        const std::uintptr_t mhMain = cachedMhMain_.load(std::memory_order_acquire);
        if (ReadMainThreadFieldsSEH(mhMain, thrCreated, curThr, curReqThr)) {
            shmScratch_.liveThreadNum = curThr;
        }

        // Refresh lightweight live `mhw.thk` / `mhw.crit` status for Studio (throttled ~4Hz or immediate on dirty)
        if (host_ && !shuttingDown_.load(std::memory_order_acquire) &&
            (forcePublish || lastShmRngPollMs_ == 0ULL || (nowMs - lastShmRngPollMs_) >= 250ULL)) {
            lastShmRngPollMs_  = nowMs;
            hasCachedLiveThk_  = false;
            hasCachedLiveCrit_ = false;
            {
                MhwRngServiceGuard<MhwThkServiceApi> thk(host_, kMhwThkServiceName, kMhwThkApiVersion);
                if (thk && thk->GetConfigSnapshot) {
                    char presetBuf[128]{};
                    (void)thk->GetConfigSnapshot(presetBuf, sizeof(presetBuf),
                                                 nullptr, 0U, nullptr, 0U,
                                                 nullptr, 0U, nullptr, nullptr, 0U, nullptr);
                    hasCachedLiveThk_    = true;
                    cachedLiveThkPreset_ = presetBuf;
                }
            }
            {
                MhwRngServiceGuard<MhwCritServiceApi> crit(host_, kMhwCritServiceName, kMhwCritApiVersion);
                if (crit && crit->GetConfigSnapshot) {
                    char modeBuf[128]{};
                    char rateBuf[32]{};
                    if (crit->GetConfigSnapshot(modeBuf, sizeof(modeBuf), rateBuf, sizeof(rateBuf))) {
                        hasCachedLiveCrit_  = true;
                        cachedLiveCritMode_ = modeBuf;
                        cachedLiveCritRate_ = (rateBuf[0] != '\0') ? rateBuf : "auto";
                    }
                }
            }
        }

        // Zero-allocation direct POD/char copy under stateMx_ (never deep-copy TasTapeMeta!)
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            shmScratch_.latch.holdPadButtons  = latch_.holdPadButtons;
            shmScratch_.latch.pulsePadButtons = latch_.pulsePadButtons;
            shmScratch_.latch.cmdButtons      = latch_.cmdButtons;
            shmScratch_.latch.lx              = latch_.lx;
            shmScratch_.latch.ly              = latch_.ly;
            shmScratch_.latch.rx              = latch_.rx;
            shmScratch_.latch.ry              = latch_.ry;
            shmScratch_.latch.lt              = latch_.lt;
            shmScratch_.latch.rt              = latch_.rt;
            shmScratch_.latch.camPitch        = latch_.camPitch;
            shmScratch_.latch.camYaw          = latch_.camYaw;
            shmScratch_.latch.holdHotbar      = latch_.holdHotbar;
            shmScratch_.latch.pulseHotbar     = latch_.pulseHotbar;
            shmScratch_.latch.armed           = latch_.armed ? 1U : 0U;
            shmScratch_.latch.hasStick        = latch_.hasStick ? 1U : 0U;
            shmScratch_.latch.hasCam          = latch_.hasCam ? 1U : 0U;
            shmScratch_.latch.hasCmdOverride  = latch_.hasCmdOverride ? 1U : 0U;

            copyStr(shmScratch_.tapeName, sizeof(shmScratch_.tapeName), tapeName_);
            if (hasCachedLiveThk_) {
                copyStr(shmScratch_.thkPreset, sizeof(shmScratch_.thkPreset), cachedLiveThkPreset_);
            } else {
                copyStr(shmScratch_.thkPreset, sizeof(shmScratch_.thkPreset), tapeMeta_.rngThkPreset);
            }
            if (hasCachedLiveCrit_) {
                copyCStr(shmScratch_.critMode, sizeof(shmScratch_.critMode),
                         cachedLiveCritMode_.empty() ? "vanilla" : cachedLiveCritMode_.c_str());
                copyCStr(shmScratch_.critRate, sizeof(shmScratch_.critRate),
                         cachedLiveCritRate_.empty() ? "auto" : cachedLiveCritRate_.c_str());
            } else {
                copyCStr(shmScratch_.critMode, sizeof(shmScratch_.critMode),
                         tapeMeta_.rngCritMode.empty() ? "vanilla" : tapeMeta_.rngCritMode.c_str());
                copyCStr(shmScratch_.critRate, sizeof(shmScratch_.critRate),
                         tapeMeta_.rngCritRate.empty() ? "auto" : tapeMeta_.rngCritRate.c_str());
            }
            shmScratch_.tapeBiqSetId     = tapeMeta_.biqSetId;
            shmScratch_.tapeBiqEquip     = tapeMeta_.biqEquip;
            shmScratch_.tapeBiqItemStore = tapeMeta_.biqItemStore;
            shmScratch_.tapeBiqFoodId    = tapeMeta_.biqFoodId;
            shmScratch_.tapeF0Anchor     = IsEarlyCtrlF0Anchor(tapeMeta_.f0Anchor) ? 1U : 0U;
            shmScratch_.ffMode           = static_cast<std::uint8_t>(GetFfMode());
            shmScratch_.renderSkipActive = skipActNow ? 1U : 0U;
            shmScratch_.targetFps        = GetTargetFps();
            shmScratch_.tapeFps          = SanitizeTargetFps(tapeMeta_.fps);
            shmScratch_.liveSimFps       = GetLiveSimFps();
            shmScratch_.ffPreviewMs      = GetFfPreviewMs();
            shmScratch_.ffPad            = 0U;
            copyStr(shmScratch_.tapeBiqSetName, sizeof(shmScratch_.tapeBiqSetName), tapeMeta_.biqSetName);
            copyStr(shmScratch_.tapeBiqFoodName, sizeof(shmScratch_.tapeBiqFoodName), tapeMeta_.biqFoodName);
            shmScratch_.firstDivergence = firstDivergence_;
        }

        std::string swspMode;
        GetSweetspotSnapshot(swspMode, shmScratch_.sweetspotStats);
        copyStr(shmScratch_.sweetspotMode, sizeof(shmScratch_.sweetspotMode), swspMode);
        copyStr(shmScratch_.lastCondStepReason, sizeof(shmScratch_.lastCondStepReason), condStepLastReason_);

        shmScratch_.telemetry = lastPublishedSnap_;

        ipcServer_.PublishShm(shmScratch_);
    } catch (...) {
    }
}

void TasEngine::DispatchIpcRpcStatic(TasIpcRpcInvocation& inv, void* userCtx) noexcept {
    auto* self = static_cast<TasEngine*>(userCtx);
    if (self) self->DispatchIpcRpcOnMainThread(inv);
}

void TasEngine::DispatchIpcRpcOnMainThread(TasIpcRpcInvocation& inv) noexcept {
    auto setResp = [&](TasIpcStatus st, const char* msg) noexcept {
        inv.respHeader.status      = static_cast<std::int32_t>(st);
        inv.respHeader.tapeEditGen = tapeEditGen_.load(std::memory_order_acquire);
        inv.respHeader.curFrame    = curFrame_.load(std::memory_order_acquire);
        inv.respHeader.totalFrames = frameCount_.load(std::memory_order_acquire);
        if (msg) {
            std::snprintf(inv.respHeader.message, sizeof(inv.respHeader.message), "%s", msg);
        } else {
            inv.respHeader.message[0] = '\0';
        }
    };

    if (!initialized_.load(std::memory_order_acquire) ||
        shuttingDown_.load(std::memory_order_acquire)) {
        setResp(TasIpcStatus::NotInitialized, "TAS engine not initialized");
        return;
    }

    auto readPod = [&](void* dst, std::size_t sz) noexcept -> bool {
        if (inv.reqPayload.size() < sz) return false;
        std::memcpy(dst, inv.reqPayload.data(), sz);
        return true;
    };

    auto finiteOrZero = [](float v) noexcept -> float {
        return std::isfinite(v) ? v : 0.0f;
    };

    try {
        switch (inv.op) {
        case TasIpcOp::GetInfo: {
            TasIpcInfoData info{};
            info.pid             = static_cast<std::uint32_t>(::GetCurrentProcessId());
            info.ipcVersion      = kTasIpcVersion;
            info.shmVersion      = kTasShmVersion;
            info.frameStructSize = static_cast<std::uint32_t>(sizeof(TasFrame));
            std::snprintf(info.tasDir, sizeof(info.tasDir), "%s", tasDir_.c_str());
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                std::snprintf(info.tapeName, sizeof(info.tapeName), "%s", tapeName_.c_str());
            }
            inv.respData.resize(sizeof(info));
            std::memcpy(inv.respData.data(), &info, sizeof(info));
            setResp(TasIpcStatus::Ok, "ok");
            break;
        }
        case TasIpcOp::Pause:
            setResp(Pause() ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, "pause queued");
            break;
        case TasIpcOp::Resume:
            setResp(Resume() ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, "resume queued");
            break;
        case TasIpcOp::Stop:
            setResp(Stop() ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, "stop queued");
            break;
        case TasIpcOp::StepFrames: {
            TasIpcStepReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad StepFrames payload"); break; }
            setResp(StepFrames(req.count) ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, "step queued");
            break;
        }
        case TasIpcOp::Record: {
            TasIpcRecPlayReq req{};
            req.biqSetId = kBiqSetAuto;
            constexpr std::size_t kLegacyRecSz = offsetof(TasIpcRecPlayReq, biqSetId);
            if (inv.reqPayload.size() >= sizeof(req)) {
                std::memcpy(&req, inv.reqPayload.data(), sizeof(req));
            } else if (inv.reqPayload.size() >= kLegacyRecSz) {
                std::memcpy(&req, inv.reqPayload.data(), kLegacyRecSz);
            } else {
                setResp(TasIpcStatus::BadRequest, "bad Record payload");
                break;
            }
            req.tapeName[sizeof(req.tapeName) - 1U] = '\0';
            if (IsMultiplayerQuestLive()) {
                setResp(TasIpcStatus::BusyOrInvalid, "Cannot record in multiplayer quest (solo only)");
                break;
            }
            const bool ok = StartRecord(req.tapeName[0] ? req.tapeName : nullptr,
                                        req.viaRestart != 0U,
                                        req.questId ? req.questId : addr::kQuestIdFatalis,
                                        req.biqSetId);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "record queued" : "record failed");
            break;
        }
        case TasIpcOp::Play: {
            TasIpcRecPlayReq req{};
            req.biqSetId = kBiqSetAuto;
            constexpr std::size_t kLegacyPlaySz = offsetof(TasIpcRecPlayReq, biqSetId);
            if (inv.reqPayload.size() >= sizeof(req)) {
                std::memcpy(&req, inv.reqPayload.data(), sizeof(req));
            } else if (inv.reqPayload.size() >= kLegacyPlaySz) {
                std::memcpy(&req, inv.reqPayload.data(), kLegacyPlaySz);
            } else {
                setResp(TasIpcStatus::BadRequest, "bad Play payload");
                break;
            }
            req.tapeName[sizeof(req.tapeName) - 1U] = '\0';
            const bool ok = StartPlay(req.tapeName[0] ? req.tapeName : nullptr,
                                      req.viaRestart != 0U,
                                      req.questId,
                                      req.biqSetId);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "play queued" : "play failed");
            break;
        }
        case TasIpcOp::SetFastForward: {
            TasIpcFfReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetFastForward payload"); break; }
            req.markerName[sizeof(req.markerName) - 1U] = '\0';
            bool ok = false;
            if (!req.enable) {
                ok = DisableFastForward();
            } else if (req.markerName[0] != '\0') {
                ok = SetFastForwardMarker(req.markerName);
            } else {
                ok = SetFastForward(true, req.hasTarget ? req.targetFrame : 0xFFFFFFFFU);
            }
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "ff updated" : "ff rejected");
            break;
        }
        case TasIpcOp::SetSlowMo: {
            TasIpcSlowMoReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetSlowMo payload"); break; }
            const bool ok = SetSlowMo(req.factor);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "slowmo updated" : "slowmo failed");
            break;
        }
        case TasIpcOp::RequestRestart: {
            TasIpcRestartReq req{};
            req.biqSetId = kBiqSetAuto;
            constexpr std::size_t kLegacyRstSz = offsetof(TasIpcRestartReq, biqSetId);
            if (inv.reqPayload.size() >= sizeof(req)) {
                std::memcpy(&req, inv.reqPayload.data(), sizeof(req));
            } else if (inv.reqPayload.size() >= kLegacyRstSz) {
                std::memcpy(&req, inv.reqPayload.data(), kLegacyRstSz);
            } else {
                setResp(TasIpcStatus::BadRequest, "bad RequestRestart payload");
                break;
            }
            const PostRestartAction act = (req.postAction <= static_cast<std::uint8_t>(PostRestartAction::Play))
                ? static_cast<PostRestartAction>(req.postAction)
                : PostRestartAction::Pause;
            if (act == PostRestartAction::Record && IsMultiplayerQuestLive()) {
                setResp(TasIpcStatus::BusyOrInvalid, "Cannot record in multiplayer quest (solo only)");
                break;
            }
            const bool ok = RequestRestart(req.questId ? req.questId : addr::kQuestIdFatalis, act, req.biqSetId);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "restart queued" : "restart failed");
            break;
        }
        case TasIpcOp::RerunTo: {
            TasIpcRerunToReq req{};
            req.biqSetId = kBiqSetAuto;
            constexpr std::size_t kLegacyRerunSz = offsetof(TasIpcRerunToReq, biqSetId);
            if (inv.reqPayload.size() >= sizeof(req)) {
                std::memcpy(&req, inv.reqPayload.data(), sizeof(req));
            } else if (inv.reqPayload.size() >= kLegacyRerunSz) {
                std::memcpy(&req, inv.reqPayload.data(), kLegacyRerunSz);
            } else {
                setResp(TasIpcStatus::BadRequest, "bad RerunTo payload");
                break;
            }
            const bool ok = RerunTo(req.targetFrame, req.useTurbo != 0U,
                                    req.questId,
                                    req.biqSetId);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "rerun queued" : "rerun failed");
            break;
        }
        case TasIpcOp::StepUntil: {
            TasCondStepSpec spec{};
            if (!readPod(&spec, sizeof(spec))) { setResp(TasIpcStatus::BadRequest, "bad StepUntil payload"); break; }
            const bool ok = StepUntil(spec);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "stepuntil armed" : "stepuntil rejected");
            break;
        }
        case TasIpcOp::CancelStepUntil:
            setResp(CancelStepUntil() ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, "stepuntil cancelled");
            break;
        case TasIpcOp::TakeOverRecord: {
            TasIpcTakeOverReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad TakeOverRecord payload"); break; }
            if (IsAutoRecActive()) {
                setResp(TasIpcStatus::BusyOrInvalid, "Cannot TakeOver during active Auto-Record (stop/save or load an auto/ tape first)");
                break;
            }
            if (IsMultiplayerQuestLive()) {
                setResp(TasIpcStatus::BusyOrInvalid, "Cannot record in multiplayer quest (solo only)");
                break;
            }
            const bool ok = TakeOverRecord(req.startPaused != 0U, req.slowFactor);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid,
                    ok ? (req.startPaused ? "takeover (paused rec) queued" : "takeover (live rec) queued")
                       : "takeover requires PAUSED or PLAYING mode");
            break;
        }
        case TasIpcOp::SetTargetFps: {
            TasIpcFpsReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetTargetFps payload"); break; }
            std::string err;
            const bool ok = SetTargetFps(req.targetFps, &err);
            char okBuf[64]{};
            std::snprintf(okBuf, sizeof(okBuf), "target FPS set to %.0f", static_cast<double>(GetTargetFps()));
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid,
                    ok ? okBuf : (err.empty() ? "failed to set FPS" : err.c_str()));
            break;
        }
        case TasIpcOp::AbortRecord: {
            const bool ok = AbortRecord();
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::NotInitialized,
                    ok ? "aborting recording (unsaved discarded, disk untouched)" : "engine not initialized");
            break;
        }
        case TasIpcOp::RebaselineFp: {
            std::string okMsg, errMsg;
            const bool ok = RebaselineFpOnMainThread(&okMsg, &errMsg);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid,
                    ok ? okMsg.c_str() : (errMsg.empty() ? "re-baseline failed" : errMsg.c_str()));
            break;
        }
        case TasIpcOp::SetFfMode: {
            TasIpcSetFfModeReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetFfMode payload"); break; }
            if (req.ffMode > static_cast<std::uint32_t>(TasFfMode::RenderSkip)) {
                setResp(TasIpcStatus::OutOfRange, "invalid ffMode (expected 0=Render or 1=RenderSkip)");
                break;
            }
            std::string err;
            const bool ok = SetFfMode(static_cast<TasFfMode>(req.ffMode), req.previewMs, &err);
            char okBuf[96]{};
            std::snprintf(okBuf, sizeof(okBuf), "ffMode=%s previewMs=%u",
                          FfModeName(GetFfMode()), static_cast<unsigned>(GetFfPreviewMs()));
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BadRequest,
                    ok ? okBuf : (err.empty() ? "failed to set ffMode" : err.c_str()));
            break;
        }
        case TasIpcOp::SetAutoRec: {
            TasIpcSetAutoRecReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetAutoRec payload"); break; }
            std::string msg;
            const bool ok = SetAutoRec(req.enabled != 0U, &msg);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::NotInitialized,
                    msg.empty() ? (ok ? "autorec updated" : "autorec failed") : msg.c_str());
            break;
        }
        case TasIpcOp::SetLatch: {
            TasShmLatchPod pod{};
            if (!readPod(&pod, sizeof(pod))) { setResp(TasIpcStatus::BadRequest, "bad SetLatch payload"); break; }
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                latch_.armed           = (pod.armed != 0U);
                latch_.holdPadButtons  = pod.holdPadButtons & 0xFFFFU;
                latch_.pulsePadButtons = pod.pulsePadButtons & 0xFFFFU;
                latch_.holdHotbar      = static_cast<std::uint16_t>(pod.holdHotbar & kHotbarAllMask);
                latch_.pulseHotbar     = static_cast<std::uint16_t>(pod.pulseHotbar & kHotbarAllMask);
                latch_.hasStick        = (pod.hasStick != 0U);
                latch_.lx              = ClampUnit(finiteOrZero(pod.lx));
                latch_.ly              = ClampUnit(finiteOrZero(pod.ly));
                latch_.rx              = ClampUnit(finiteOrZero(pod.rx));
                latch_.ry              = ClampUnit(finiteOrZero(pod.ry));
                latch_.lt              = Clamp01(finiteOrZero(pod.lt));
                latch_.rt              = Clamp01(finiteOrZero(pod.rt));
                latch_.hasCam          = (pod.hasCam != 0U);
                latch_.camPitch        = finiteOrZero(pod.camPitch);
                latch_.camYaw          = finiteOrZero(pod.camYaw);
                latch_.hasCmdOverride  = (pod.hasCmdOverride != 0U);
                latch_.cmdButtons      = pod.cmdButtons & addr::kCmdCtrlButtonsMask;
            }
            shmDirty_.store(true, std::memory_order_release);
            setResp(TasIpcStatus::Ok, "latch updated");
            break;
        }
        case TasIpcOp::ClearLatch:
            ClearLatch();
            shmDirty_.store(true, std::memory_order_release);
            setResp(TasIpcStatus::Ok, "latch cleared");
            break;
        case TasIpcOp::SaveTape: {
            TasIpcTapeNameReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SaveTape payload"); break; }
            req.tapeName[sizeof(req.tapeName) - 1U] = '\0';
            const std::string clean = req.tapeName[0] ? SanitizeTapeName(req.tapeName) : std::string();
            const bool ok = SaveTapeOnMainThread(clean);
            if (ok) {
                PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
            }
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::InternalError, ok ? "saved" : "save failed");
            break;
        }
        case TasIpcOp::LoadTape: {
            TasIpcTapeNameReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad LoadTape payload"); break; }
            req.tapeName[sizeof(req.tapeName) - 1U] = '\0';
            std::string err;
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                if (!IsHotEditAllowedLocked(&err)) {
                    setResp(TasIpcStatus::BusyOrInvalid, err.c_str());
                    break;
                }
            }
            const std::string clean = SanitizeTapeName(req.tapeName);
            const bool ok = LoadTapeOnMainThread(clean, &err);
            if (ok) {
                // Synchronously publish updated `tapeName` / `tapeBiqSetId` / `totalFrames` to SHM
                // BEFORE returning the RPC response so Studio's immediate PollShm never sees stale SHM.
                PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
            }
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::InternalError, ok ? "loaded" : err.c_str());
            break;
        }
        case TasIpcOp::GetFramesRange: {
            TasIpcFramesRangeReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad GetFramesRange payload"); break; }
            std::vector<TasFrame> slice;
            if (!EditGetFramesRange(req.startFrame, req.count, slice)) {
                setResp(TasIpcStatus::OutOfRange, "frame batch exceeds max limit");
                break;
            }
            const std::size_t bytes = slice.size() * sizeof(TasFrame);
            inv.respData.resize(bytes);
            if (bytes > 0U) {
                std::memcpy(inv.respData.data(), slice.data(), bytes);
            }
            setResp(TasIpcStatus::Ok, "ok");
            break;
        }
        case TasIpcOp::SetFramesRange: {
            TasIpcFramesRangeReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetFramesRange payload"); break; }
            const std::size_t need = sizeof(req) + static_cast<std::size_t>(req.count) * sizeof(TasFrame);
            if (req.count == 0U || req.count > kTasIpcMaxFrameBatch || inv.reqPayload.size() < need) {
                setResp(TasIpcStatus::BadRequest, "truncated SetFramesRange frames");
                break;
            }
            const auto* src = reinterpret_cast<const TasFrame*>(inv.reqPayload.data() + sizeof(req));
            std::string err;
            const bool ok = EditSetFramesRange(req.startFrame, src, req.count, &err);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "frames updated" : err.c_str());
            break;
        }
        case TasIpcOp::InsertFrames: {
            TasIpcFramesRangeReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad InsertFrames payload"); break; }
            const TasFrame* src = nullptr;
            if (inv.reqPayload.size() > sizeof(req)) {
                const std::size_t need = sizeof(req) + static_cast<std::size_t>(req.count) * sizeof(TasFrame);
                if (inv.reqPayload.size() < need) {
                    setResp(TasIpcStatus::BadRequest, "truncated InsertFrames frames");
                    break;
                }
                src = reinterpret_cast<const TasFrame*>(inv.reqPayload.data() + sizeof(req));
            }
            std::string err;
            const bool ok = EditInsertFrames(req.startFrame, req.count, src, &err);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "frames inserted" : err.c_str());
            break;
        }
        case TasIpcOp::DeleteFrames: {
            TasIpcFramesRangeReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad DeleteFrames payload"); break; }
            std::string err;
            const bool ok = EditDeleteFrames(req.startFrame, req.count, &err);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "frames deleted" : err.c_str());
            break;
        }
        case TasIpcOp::TruncateFrames: {
            TasIpcTruncateReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad TruncateFrames payload"); break; }
            std::string err;
            const bool ok = EditTruncateFrames(req.newCount, &err);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid, ok ? "frames truncated" : err.c_str());
            break;
        }
        case TasIpcOp::GetMarkers: {
            const auto mks = GetMarkersSnapshot();
            inv.respData.resize(mks.size() * sizeof(TasIpcMarkerEntry));
            auto* dst = reinterpret_cast<TasIpcMarkerEntry*>(inv.respData.data());
            for (std::size_t i = 0U; i < mks.size(); ++i) {
                dst[i] = TasIpcMarkerEntry{};
                dst[i].frame = mks[i].frame;
                std::snprintf(dst[i].name, sizeof(dst[i].name), "%s", mks[i].name.c_str());
            }
            setResp(TasIpcStatus::Ok, "ok");
            break;
        }
        case TasIpcOp::SetMarker: {
            TasIpcMarkerEntry req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetMarker payload"); break; }
            req.name[sizeof(req.name) - 1U] = '\0';
            std::string err;
            const bool ok = AddOrUpdateMarker(req.frame, req.name, &err);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BadRequest, ok ? "marker set" : err.c_str());
            break;
        }
        case TasIpcOp::DeleteMarker: {
            TasIpcMarkerEntry req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad DeleteMarker payload"); break; }
            req.name[sizeof(req.name) - 1U] = '\0';
            std::string err;
            const bool ok = DeleteMarker(req.name, &err);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::OutOfRange, ok ? "marker deleted" : err.c_str());
            break;
        }
        case TasIpcOp::SetSweetspot: {
            TasIpcTextReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetSweetspot payload"); break; }
            req.text[sizeof(req.text) - 1U] = '\0';
            std::string applied, err;
            const bool ok = SetSweetspotMode(req.text, &applied, &err);
            if (ok && !frames_.empty()) {
                std::lock_guard<std::mutex> lk(stateMx_);
                if (IsHotEditAllowedLocked(nullptr)) {
                    tapeMeta_.rngSweetspotMode = applied;
                    hasUnsavedEdits_.store(true, std::memory_order_release);
                }
            }
            shmDirty_.store(true, std::memory_order_release);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BadRequest, ok ? applied.c_str() : err.c_str());
            break;
        }
        case TasIpcOp::ExecMiraCmd: {
            TasIpcTextReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad ExecMiraCmd payload"); break; }
            req.text[sizeof(req.text) - 1U] = '\0';
            if (!host_ || !host_->ExecuteCommand || req.text[0] == '\0') {
                setResp(TasIpcStatus::NotInitialized, "MIRA ExecuteCommand unavailable");
                break;
            }
            // Reject self-lifecycle commands (`reload`/`unload`) over IPC to prevent AB-BA Shutdown self-deadlock
            std::string low = TrimAscii(req.text);
            for (char& c : low) {
                if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
            }
            if (low.rfind("$rng ", 0U) == 0U) {
                low = TrimAscii(low.substr(5U));
            }
            const bool isLifecycle =
                (low == "reload" || low == "unload" ||
                 low.rfind("reload ", 0U) == 0U || low.rfind("unload ", 0U) == 0U ||
                 low.rfind("plugin reload", 0U) == 0U || low.rfind("plugin unload", 0U) == 0U);
            if (isLifecycle) {
                setResp(TasIpcStatus::BusyOrInvalid, "Plugin reload/unload cannot be executed over TAS IPC (use in-game ~ console)");
                break;
            }
            const bool ok = host_->ExecuteCommand(req.text);
            if (ok && !frames_.empty() &&
                (low.rfind("thk ", 0U) == 0U || low.rfind("crit ", 0U) == 0U ||
                 low.rfind("seed ", 0U) == 0U)) {
                bool canPin = false;
                {
                    std::lock_guard<std::mutex> lk(stateMx_);
                    canPin = IsHotEditAllowedLocked(nullptr);
                }
                if (canPin) {
                    SnapshotLiveRngProfileIntoMeta(/*isFrame0Latch=*/false);
                    hasUnsavedEdits_.store(true, std::memory_order_release);
                }
            }
            lastShmRngPollMs_ = 0ULL;
            shmDirty_.store(true, std::memory_order_release);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BadRequest, ok ? "executed" : "command rejected");
            break;
        }
        case TasIpcOp::GetBetterInqSets: {
            std::vector<TasIpcBiqSetEntry> sets;
            if (!GetBetterInqSetsSnapshot(sets)) {
                setResp(TasIpcStatus::BusyOrInvalid, "BetterINQ unavailable or ListSets failed");
                break;
            }
            const std::size_t bytes = sets.size() * sizeof(TasIpcBiqSetEntry);
            inv.respData.resize(bytes);
            if (bytes > 0U) {
                std::memcpy(inv.respData.data(), sets.data(), bytes);
            }
            setResp(TasIpcStatus::Ok, "ok");
            break;
        }
        case TasIpcOp::SetTapeBiqMeta: {
            TasIpcSetTapeBiqReq req{};
            if (!readPod(&req, sizeof(req))) { setResp(TasIpcStatus::BadRequest, "bad SetTapeBiqMeta payload"); break; }
            req.setName[sizeof(req.setName) - 1U]   = '\0';
            req.foodName[sizeof(req.foodName) - 1U] = '\0';
            std::string err;
            const bool ok = SetTapeBiqMeta(req, &err);
            if (ok) {
                PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
            }
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid,
                    ok ? "tape loadout binding updated" : err.c_str());
            break;
        }
        case TasIpcOp::ApplyTapeRng: {
            TasIpcTextReq req{};
            if (readPod(&req, sizeof(req))) {
                req.text[sizeof(req.text) - 1U] = '\0';
            }
            std::string summary, err;
            const bool ok = ApplyTapeRngDirectOnMainThread(req.text, &summary, &err);
            setResp(ok ? TasIpcStatus::Ok : TasIpcStatus::BusyOrInvalid,
                    ok ? summary.c_str() : err.c_str());
            break;
        }
        default:
            setResp(TasIpcStatus::UnsupportedOp, "unsupported IPC op");
            break;
        }
    } catch (...) {
        inv.respData.clear();
        setResp(TasIpcStatus::InternalError, "Unhandled C++ exception in RPC dispatch");
    }
}

// ============================================================================
//  Opt-in Phase Profiler (`$rng tas prof`) — engine side (see tas_profiler.h)
//  100% read-only: no new hooks, no writes to game memory, no RNG draws.
// ============================================================================
namespace {

bool ProfReadU64SEH(std::uintptr_t addr, std::uint64_t& out) noexcept {
    out = 0ULL;
    if (addr < 0x10000ULL || (addr & 0x7ULL) != 0ULL) return false;
    __try {
        out = *reinterpret_cast<const volatile std::uint64_t*>(addr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = 0ULL;
        return false;
    }
}

bool ProfCodeMatchesSEH(std::uintptr_t addr, const std::uint8_t* bytes, std::size_t len) noexcept {
    if (addr < 0x10000ULL || !bytes || len == 0U) return false;
    __try {
        return std::memcmp(reinterpret_cast<const void*>(addr), bytes, len) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Follows up to 3 `E9 rel32` thunks that stay inside [exeBase, exeEnd).
// Stops immediately if `fn == stopAt` so an installed detour at the target body is NOT followed out to our relay.
std::uintptr_t ProfFollowJmpThunksSEH(std::uintptr_t fn, std::uintptr_t exeBase, std::uintptr_t exeEnd,
                                      std::uintptr_t stopAt = 0U) noexcept {
    __try {
        for (int i = 0; i < 3; ++i) {
            if (fn < exeBase || fn + 5U > exeEnd) return 0U;
            if (stopAt != 0U && fn == stopAt) return fn;
            const std::uint8_t op = *reinterpret_cast<const volatile std::uint8_t*>(fn);
            if (op != 0xE9U) break;
            const std::int32_t rel = *reinterpret_cast<const volatile std::int32_t*>(fn + 1U);
            fn = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(fn + 5U) + rel);
        }
        return (fn >= exeBase && fn < exeEnd) ? fn : 0U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0U;
    }
}

// Live vtable target of `[mhMain + slot]->vft[vftOff]`, thunks followed.
std::uintptr_t ProfResolveVcallSEH(std::uintptr_t mhMain, std::uint32_t slot, std::uint32_t vftOff,
                                   std::uintptr_t exeBase, std::uintptr_t exeEnd,
                                   std::uintptr_t stopAt = 0U) noexcept {
    if (!IsUserPtr(mhMain)) return 0U;
    std::uintptr_t ent = 0U;
    __try {
        const std::uintptr_t obj = *reinterpret_cast<const volatile std::uintptr_t*>(mhMain + slot);
        if (!IsUserPtr(obj)) return 0U;
        const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(obj);
        if (vft < exeBase || vft >= exeEnd) return 0U;
        ent = *reinterpret_cast<const volatile std::uintptr_t*>(vft + vftOff);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0U;
    }
    return ProfFollowJmpThunksSEH(ent, exeBase, exeEnd, stopAt);
}

bool ProfReadRenderInfoSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd,
                           bool& outBusy, float& outWaitMs) noexcept {
    outBusy   = false;
    outWaitMs = 0.0f;
    if (!exeBase || exeBase + addr::kRvaSMhRenderPtr + sizeof(std::uintptr_t) > exeEnd) return false;
    __try {
        const std::uintptr_t r = *reinterpret_cast<const volatile std::uintptr_t*>(exeBase + addr::kRvaSMhRenderPtr);
        if (!IsUserPtr(r)) return false;
        outBusy   = (*reinterpret_cast<const volatile std::uint8_t*>(r + addr::kOffRenderBusy) != 0U);
        outWaitMs = *reinterpret_cast<const volatile float*>(r + prof::kOffRenderGameWaitMs);
        if (!std::isfinite(outWaitMs)) outWaitMs = 0.0f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Reads the game's own per-move-line QPC-µs (0x14221B333) for lines that ran this frame.
bool ProfReadMoveLinesSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, prof::FrameExtras& ex) noexcept {
    ex.lineCount     = 0U;
    ex.lineValidMask = 0ULL;
    if (!exeBase || exeBase + addr::kRvaSMhUnitPtr + sizeof(std::uintptr_t) > exeEnd) return false;
    __try {
        const std::uintptr_t unit = *reinterpret_cast<const volatile std::uintptr_t*>(exeBase + addr::kRvaSMhUnitPtr);
        if (!IsUserPtr(unit)) return false;
        std::uint32_t n = *reinterpret_cast<const volatile std::uint32_t*>(unit + prof::kOffUnitMoveLineCount);
        if (n > prof::kMoveLineMax) n = prof::kMoveLineMax;
        for (std::uint32_t i = 0U; i < n; ++i) {
            const std::uintptr_t line  = unit + prof::kOffUnitMoveLines + static_cast<std::uintptr_t>(i) * prof::kMoveLineStride;
            const std::uint32_t  flags = *reinterpret_cast<const volatile std::uint32_t*>(line + prof::kOffMoveLineFlags);
            const std::uintptr_t first = *reinterpret_cast<const volatile std::uintptr_t*>(line + prof::kOffMoveLineFirstUnit);
            if (((flags >> 3U) & 1U) != 0U || first == 0U) continue; // 0x14221AD3D / 0x14221AD45 early-outs
            ex.lineUs[i]      = *reinterpret_cast<const volatile std::uint32_t*>(line + prof::kOffMoveLineMoveUs);
            ex.lineAfterUs[i] = *reinterpret_cast<const volatile std::uint32_t*>(line + prof::kOffMoveLineAfterUs);
            ex.lineUnits[i]   = *reinterpret_cast<const volatile std::uint16_t*>(line + prof::kOffMoveLineUnitCount);
            ex.lineValidMask |= (1ULL << i);
        }
        ex.lineCount = n;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ex.lineCount     = 0U;
        ex.lineValidMask = 0ULL;
        return false;
    }
}

bool ProfReadMainThreadNumSEH(std::uintptr_t mhMain, std::uint32_t& out) noexcept {
    out = 0U;
    if (!IsUserPtr(mhMain)) return false;
    __try {
        out = *reinterpret_cast<const volatile std::uint32_t*>(mhMain + 0xCCU);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

struct ProfCalleeCtx {
    std::uintptr_t exeBase;
    std::uintptr_t exeEnd;
};

std::uint32_t ProfResolveCalleeAtRaSEH(void* ctx, std::uint32_t raRva) noexcept {
    const auto* c = static_cast<const ProfCalleeCtx*>(ctx);
    if (!c || raRva < 5U) return 0U;
    const std::uintptr_t ra = c->exeBase + raRva;
    if (ra < c->exeBase + 5U || ra > c->exeEnd) return 0U;
    __try {
        if (*reinterpret_cast<const volatile std::uint8_t*>(ra - 5U) != 0xE8U) return 0U;
        const std::int32_t rel = *reinterpret_cast<const volatile std::int32_t*>(ra - 4U);
        const std::uintptr_t tgt = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(ra) + rel);
        if (tgt < c->exeBase || tgt >= c->exeEnd) return 0U;
        return static_cast<std::uint32_t>(tgt - c->exeBase);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0U;
    }
}

std::uintptr_t ProfFollowSingleJumpSEH(std::uintptr_t fn) noexcept {
    if (!IsUserPtr(fn)) return 0U;
    __try {
        if (*reinterpret_cast<const volatile std::uint8_t*>(fn) == 0xE9U) {
            const std::int32_t rel = *reinterpret_cast<const volatile std::int32_t*>(fn + 1U);
            return static_cast<std::uintptr_t>(static_cast<std::intptr_t>(fn + 5U) + rel);
        }
        return fn;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0U;
    }
}

bool ProfResolveUnitDtiNameSEH(std::uintptr_t exeBase,
                               std::uintptr_t exeEnd,
                               std::uintptr_t unit,
                               char outName[64],
                               std::uintptr_t& outVft) noexcept {
    outName[0] = '\0';
    outVft     = 0U;
    if (!IsUserPtr(unit)) return false;
    __try {
        const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(unit);
        if (!IsUserPtr(vft)) return false;
        outVft = vft;

        std::uintptr_t fn = *reinterpret_cast<const volatile std::uintptr_t*>(vft + addr::kOffUnitVftGetDti);
        fn = ProfFollowSingleJumpSEH(fn);
        std::uintptr_t dti = 0U;
        if (IsUserPtr(fn)) {
            const std::uint8_t b0 = *reinterpret_cast<const volatile std::uint8_t*>(fn + 0U);
            const std::uint8_t b1 = *reinterpret_cast<const volatile std::uint8_t*>(fn + 1U);
            const std::uint8_t b2 = *reinterpret_cast<const volatile std::uint8_t*>(fn + 2U);
            if (b0 == 0x48U && b1 == 0x8DU && b2 == 0x05U &&
                *reinterpret_cast<const volatile std::uint8_t*>(fn + 7U) == 0xC3U) {
                const std::int32_t disp = *reinterpret_cast<const volatile std::int32_t*>(fn + 3U);
                dti = static_cast<std::uintptr_t>(static_cast<std::intptr_t>(fn + 7U) + disp);
            } else if (b0 == 0x48U && b1 == 0xB8U &&
                       *reinterpret_cast<const volatile std::uint8_t*>(fn + 10U) == 0xC3U) {
                dti = *reinterpret_cast<const volatile std::uintptr_t*>(fn + 2U);
            }
        }
        if (IsUserPtr(dti)) {
            const std::uintptr_t namePtr = *reinterpret_cast<const volatile std::uintptr_t*>(dti + addr::kOffDtiName);
            if (IsUserPtr(namePtr)) {
                std::size_t k = 0U;
                while (k + 1U < 64U) {
                    const char ch = *reinterpret_cast<const volatile char*>(namePtr + k);
                    if (ch == '\0') break;
                    const auto uch = static_cast<unsigned char>(ch);
                    if (uch < 0x20U || uch >= 0x7FU) {
                        k = 0U;
                        break;
                    }
                    outName[k++] = ch;
                }
                outName[k] = '\0';
                if (k > 0U) return true;
            }
        }
        if (exeBase != 0U && vft >= exeBase && vft < exeEnd) {
            std::snprintf(outName, 64U, "vft+0x%08X", static_cast<unsigned>(vft - exeBase));
        } else {
            std::snprintf(outName, 64U, "vft@0x%llX", static_cast<unsigned long long>(vft));
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outName[0] = '\0';
        return false;
    }
}

void ProfInspectLine15UnitCollSEH(std::uintptr_t exeBase,
                                  std::uintptr_t unit,
                                  std::uintptr_t vft,
                                  prof::MoveLineCensusLine& cl) noexcept {
    if (!IsUserPtr(unit) || !IsUserPtr(vft) || exeBase == 0U) return;
    __try {
        std::uintptr_t moveFn = *reinterpret_cast<const volatile std::uintptr_t*>(vft + addr::kOffUnitVftMove);
        const std::uintptr_t animalMove = exeBase + addr::kRvaAnimalInstMove;
        const std::uintptr_t modelMove  = exeBase + addr::kRvaMhModelMove;
        if (moveFn != animalMove && moveFn != modelMove) {
            moveFn = ProfFollowSingleJumpSEH(moveFn);
        }
        std::uintptr_t colPtr = 0U;
        bool recognized = false;
        if (moveFn == animalMove) {
            recognized = true;
            colPtr = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffAnimalInstColl);
        } else if (moveFn == modelMove) {
            recognized = true;
            colPtr = *reinterpret_cast<const volatile std::uintptr_t*>(unit + addr::kOffModelPrimaryColl);
        }
        if (!recognized) return;
        ++cl.collCheckedUnits;
        if (!IsUserPtr(colPtr)) return;
        const std::uint8_t activeFlag = *reinterpret_cast<const volatile std::uint8_t*>(colPtr + addr::kOffObjCollActiveFlag);
        if ((activeFlag & 1U) != 0U) {
            ++cl.activeCollFlagUnits;
            const std::uint32_t nodeCnt = *reinterpret_cast<const volatile std::uint32_t*>(colPtr + addr::kOffObjCollNodeCount);
            if (nodeCnt > 0U && nodeCnt < 4096U) {
                ++cl.activeCollNodeUnits;
                cl.activeCollNodesSum += nodeCnt;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// Main-thread-ONLY SEH MoveLine DTI census: snapshots all top 9 MoveLines
// ({6,8,10,12,14,15,19,20,34}), mLateMoveArray (+0xB8) across lines 0..63,
// Line 15 active cpObjCollision + uGimmickModel secondary-field & pure-MT audit,
// and scans lines 0..63 for uWaterWave (vft RVA 0x03523AD0).
bool ProfCaptureMoveLineCensusSEH(std::uintptr_t exeBase,
                                  std::uintptr_t exeEnd,
                                  prof::MoveLineCensusSnapshot& outSnap) noexcept {
    outSnap = prof::MoveLineCensusSnapshot{};
    for (std::size_t ci = 0U; ci < prof::kCensusLineCount; ++ci) {
        outSnap.lines[ci].lineIdx = prof::kCensusTopLines[ci];
    }
    if (!exeBase || exeBase + addr::kRvaSMhUnitPtr + sizeof(std::uintptr_t) > exeEnd) return false;

    const std::uintptr_t waterWaveVft = exeBase + addr::kRvaWaterWaveVft;
    float listenerPos[3]{};
    const bool hasListenerPos = ReadWwiseListenerPosSEH(exeBase, exeEnd, listenerPos);
    __try {
        const std::uintptr_t sUnit = *reinterpret_cast<const volatile std::uintptr_t*>(exeBase + addr::kRvaSMhUnitPtr);
        if (!IsUserPtr(sUnit)) return false;
        std::uint32_t nLines = *reinterpret_cast<const volatile std::uint32_t*>(sUnit + addr::kOffUnitMoveLineCount);
        if (nLines > prof::kMoveLineMax) nLines = prof::kMoveLineMax;
        outSnap.lineCount = nLines;

        for (std::uint32_t i = 0U; i < nLines; ++i) {
            const std::uintptr_t lineOff = static_cast<std::uintptr_t>(i) * addr::kUnitMoveLineStride;
            const std::uintptr_t head    = *reinterpret_cast<const volatile std::uintptr_t*>(sUnit + lineOff + addr::kOffUnitMoveLineHead);
            const std::uint16_t  declCnt = *reinterpret_cast<const volatile std::uint16_t*>(sUnit + lineOff + addr::kOffUnitMoveLineUnitCount);
            const std::uint32_t  lateCnt = *reinterpret_cast<const volatile std::uint32_t*>(sUnit + lineOff + addr::kOffUnitMoveLineLateCount);
            outSnap.lateMoveCounts[i]    = lateCnt;
            prof::MoveLineCensusLine* detailLine = outSnap.FindLine(i);
            if (detailLine) {
                detailLine->lineIdx       = i;
                detailLine->declaredUnits = declCnt;
                detailLine->lateMoveCount = lateCnt;
                detailLine->hasData       = true;
            }
            if (head == 0U) continue;

            std::uintptr_t cur = head;
            std::uint32_t walked = 0U;
            while (cur != 0U && walked < 4096U) {
                if (!IsUserPtr(cur)) break;
                const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(cur);
                if (vft == waterWaveVft) {
                    if (outSnap.waterWaveCounts[i] < 0xFFFFU) ++outSnap.waterWaveCounts[i];
                    ++outSnap.waterWaveTotal;
                    outSnap.waterWaveMask |= (1ULL << i);
                }
                if (detailLine) {
                    char nameBuf[64]{};
                    std::uintptr_t resolvedVft = vft;
                    (void)ProfResolveUnitDtiNameSEH(exeBase, exeEnd, cur, nameBuf, resolvedVft);
                    detailLine->AddClass(nameBuf);
                    if (i == 15U || i == 10U) {
                        if (i == 15U) {
                            ProfInspectLine15UnitCollSEH(exeBase, cur, resolvedVft, *detailLine);
                        }
                        Line15UnitPurityInput pur{};
                        std::uintptr_t rejComp = 0U;
                        if (ReadLine15UnitPuritySEH(exeBase, cur, pur,
                                                    (i == 15U) ? hasListenerPos : false,
                                                    (i == 15U) ? listenerPos : nullptr,
                                                    &rejComp)) {
                            if (i == 15U && pur.kind == Line15UnitKind::GimmickModel) {
                                ++detailLine->gimmickModelTotal;
                                if (pur.compListHead != 0U)    ++detailLine->gimmickModelCompNonNull;
                                if (pur.secondaryCtrl != 0U)   ++detailLine->gimmickModelSecCtrlNonNull;
                                if (pur.preCbCount != 0ULL)    ++detailLine->gimmickModelPreCbNonZero;
                                if (pur.postCbCount != 0ULL)   ++detailLine->gimmickModelPostCbNonZero;
                                if (pur.tailCbCount != 0ULL)   ++detailLine->gimmickModelTailCbNonZero;
                                if (pur.customModeFlag != 0U)  ++detailLine->gimmickModelCustomMode;
                            }
                            if (IsLine15UnitPureForMt(pur)) {
                                ++detailLine->line15PureEligible;
                            } else if (rejComp != 0U) {
                                char compName[64]{};
                                std::uintptr_t compVft = 0U;
                                if (!ProfResolveUnitDtiNameSEH(exeBase, exeEnd, rejComp, compName, compVft)) {
                                    std::snprintf(compName, sizeof(compName), "(badptr)");
                                } else {
                                    const bool knownDirty =
                                        (compVft == exeBase + addr::kRvaCompObjCollisionVft) ||
                                        (compVft == exeBase + addr::kRvaCompChainManagerVft) ||
                                        (compVft == exeBase + addr::kRvaCompBindInstCtrlVft) ||
                                        (compVft == exeBase + addr::kRvaCompBindLightCtrlVft) ||
                                        (compVft == exeBase + addr::kRvaCompWwiseTimelineVft) ||
                                        (compVft == exeBase + addr::kRvaCompConstraintLightCtrlVft);
                                    if (knownDirty) {
                                        const std::size_t n = std::strlen(compName);
                                        if (n + 7U < sizeof(compName)) {
                                            std::memcpy(compName + n, "[dirty]", 8U);
                                        }
                                    }
                                }
                                detailLine->AddRejectedComp(compName);
                            }
                        }
                    }
                }
                ++walked;
                cur = *reinterpret_cast<const volatile std::uintptr_t*>(cur + addr::kOffUnitNext);
            }
            if (detailLine) {
                detailLine->walkedUnits = walked;
                if (cur != 0U) detailLine->truncated = true;
            }
        }
        outSnap.captured = true;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outSnap.captured = false;
        return false;
    }
}

} // namespace

std::uint64_t TasEngine::ProfNow() noexcept {
    LARGE_INTEGER q{};
    ::QueryPerformanceCounter(&q);
    return static_cast<std::uint64_t>(q.QuadPart);
}

bool TasEngine::ProfOnMainThread() const noexcept {
    return static_cast<std::uint32_t>(::GetCurrentThreadId()) == profMainTid_.load(std::memory_order_relaxed);
}

void TasEngine::ProfValidateLevel2(std::uintptr_t mhMain) noexcept {
    std::uint32_t okCount = 0U;
    for (std::size_t i = 0U; i < prof::kLevel2SpecCount; ++i) {
        const prof::Level2Spec& s = prof::kLevel2Specs[i];
        const std::uintptr_t expect = exeBase_ + s.targetRva;
        int hookedBy = -1;
        for (std::size_t h = 0U; h < addr::kHookCount; ++h) {
            if (addr::kHookSpecs[h].rva == s.targetRva && hooks_[h].IsInstalled()) {
                hookedBy = static_cast<int>(h);
                break;
            }
        }
        std::uintptr_t tgt = 0U;
        if (s.mhMainSlot == 0U) {
            tgt = expect;
        } else {
            tgt = ProfResolveVcallSEH(mhMain, s.mhMainSlot, s.vftOff, exeBase_, exeEnd_,
                                      (hookedBy >= 0) ? expect : 0U);
        }
        bool ok = false;
        bool useHookedSlot = false;
        if (tgt != 0U && tgt == expect && expect + s.protoLen <= exeEnd_) {
            if (hookedBy < 0) {
                ok = ProfCodeMatchesSEH(tgt, s.proto, s.protoLen);
            } else {
                const bool hasSlotPublisher =
                    (hookedBy == static_cast<int>(addr::kHookSMhRenderMove)) ||
                    (hookedBy == static_cast<int>(addr::kHookSMhSpeedTreeMove)) ||
                    (hookedBy == static_cast<int>(addr::kHookSMhInstancingV50)) ||
                    (hookedBy == static_cast<int>(addr::kHookSMhWwiseManagerMove));
                const AtomicDetour& d = hooks_[hookedBy];
                const std::size_t plen = d.PatchLen();
                if (hasSlotPublisher && !d.WasChained() && d.MatchesInstalledPatchAtSite() && plen > 0U && plen <= 16U) {
                    const std::size_t headLen = (plen < s.protoLen) ? plen : static_cast<std::size_t>(s.protoLen);
                    const bool headMatch = (std::memcmp(d.OriginalBytes(), s.proto, headLen) == 0);
                    const bool tailMatch = (s.protoLen <= headLen) ||
                        ProfCodeMatchesSEH(tgt + headLen, s.proto + headLen,
                                           static_cast<std::size_t>(s.protoLen) - headLen);
                    ok            = headMatch && tailMatch;
                    useHookedSlot = ok;
                }
            }
        }
        profL2Ok_[i]     = ok;
        profL2Hooked_[i] = useHookedSlot;
        if (ok) ++okCount;
    }
    for (std::size_t i = 0U; i < prof::kStSiteCount; ++i) {
        profSiteL2_[i] = static_cast<std::int16_t>(prof::FindLevel2SpecForSite(prof::kStSites[i].raRva));
    }
    // Level-3 (move-line index) needs: sUnit::move level-2 ok, sMhUnit vft+0x48 -> 0x14221ACE0,
    // 0x14221ACE0 prologue (7 pushes + sub 0x70), `lea rbp,[rsp+30h]` and `mov [rbp],rax`.
    static constexpr std::uint8_t kMoveLineProto[16] = {
        0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x70
    };
    static constexpr std::uint8_t kLeaRbp[5]       = { 0x48, 0x8D, 0x6C, 0x24, 0x30 };
    static constexpr std::uint8_t kIdxStore[4]     = { 0x48, 0x89, 0x45, 0x00 };
    static constexpr std::uint8_t kPerLineCall[3]  = { 0xFF, 0x50, 0x48 };
    const int unitSpec = prof::FindLevel2SpecForSite(0x01AF3B92U);
    const bool hook20Installed = ((installedHookMask_.load(std::memory_order_acquire) & (1U << addr::kHookUnitMoveLine)) != 0U);
    if (hook20Installed) {
        // Hook #20 tracks the exact active MoveLine in `profActiveMoveLine_` with zero stack-offset dependency.
        profLineL3Ok_ = (unitSpec >= 0 && profL2Ok_[unitSpec]);
    } else {
        const std::uintptr_t lineFn = ProfResolveVcallSEH(mhMain, 0xAF8D0U, 0x48U, exeBase_, exeEnd_);
        profLineL3Ok_ = (unitSpec >= 0 && profL2Ok_[unitSpec] &&
                         lineFn == exeBase_ + prof::kRvaUnitMoveLine &&
                         ProfCodeMatchesSEH(lineFn, kMoveLineProto, sizeof(kMoveLineProto)) &&
                         ProfCodeMatchesSEH(exeBase_ + prof::kRvaUnitMoveLine + 0x10U, kLeaRbp, sizeof(kLeaRbp)) &&
                         ProfCodeMatchesSEH(exeBase_ + prof::kRvaUnitMoveLineIdxStore, kIdxStore, sizeof(kIdxStore)) &&
                         ProfCodeMatchesSEH(exeBase_ + prof::kRvaUnitMovePerLineCall, kPerLineCall, sizeof(kPerLineCall)));
    }
    profL2OkCount_ = okCount;
    profL2Ready_.store(true, std::memory_order_release);
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] prof: level-2 callee frames validated %u/%zu, move-line slot %s",
                   okCount, prof::kLevel2SpecCount, profLineL3Ok_ ? "ok" : "off");
    }
}

void TasEngine::ProfOnFrameStart(std::uintptr_t mhMain, void* hook0RetSlot) noexcept {
    const std::uint64_t now = ProfNow();
    profMainTid_.store(static_cast<std::uint32_t>(::GetCurrentThreadId()), std::memory_order_relaxed);

    // Read main thread's committed stack bounds [StackLimit, StackBase) from x64 NT_TIB
    // (`gs:[0x08]` = StackBase exclusive, `gs:[0x10]` = StackLimit inclusive strictly above PAGE_GUARD).
    // Publish bounds BEFORE `profMainSlot_` so the sampler thread never faults on a PAGE_GUARD page.
    const std::uintptr_t stackBase  = static_cast<std::uintptr_t>(__readgsqword(0x08U));
    const std::uintptr_t stackLimit = static_cast<std::uintptr_t>(__readgsqword(0x10U));

    std::uintptr_t s1 = 0U;
    const std::uint64_t expectRa = static_cast<std::uint64_t>(exeBase_ + prof::kRvaHook0ReturnAddress);
    const std::uintptr_t baseSlot = reinterpret_cast<std::uintptr_t>(hook0RetSlot);
    if (stackLimit < stackBase) {
        for (std::uintptr_t off = 0U; off <= 0x200U; off += sizeof(std::uint64_t)) {
            if (baseSlot > UINTPTR_MAX - off) break;
            const std::uintptr_t cand = baseSlot + off;
            if (!prof::IsAddrInStackBounds(cand, sizeof(std::uint64_t), stackLimit, stackBase)) break;
            std::uint64_t ra = 0ULL;
            if (ProfReadU64SEH(cand, ra) && ra == expectRa) {
                s1 = cand;
                break;
            }
        }
    }
    profMainStackBase_.store(stackBase, std::memory_order_release);
    profMainStackLimit_.store(stackLimit, std::memory_order_release);
    profMainSlot_.store(s1, std::memory_order_release);
    if (!profL2Ready_.load(std::memory_order_acquire)) ProfValidateLevel2(mhMain);
    if (profCensusNeeded_.exchange(false, std::memory_order_acq_rel)) {
        prof::MoveLineCensusSnapshot snap{};
        if (ProfCaptureMoveLineCensusSEH(exeBase_, exeEnd_, snap)) {
            std::lock_guard<std::mutex> lk(profMx_);
            profCensus_ = snap;
        }
    }

    if (profMarks_.h0Enter != 0ULL) {
        std::uint64_t ph[prof::kExactPhaseCount]{};
        const std::uint32_t missing = prof::ComputeExactPhases(profMarks_, now, ph);
        prof::FrameExtras& ex = profExtras_;
        ex.dispatchRenderTicks = profRenderDispTicks_.exchange(0ULL, std::memory_order_acq_rel);
        ex.dispatchRenderCalls = static_cast<std::uint32_t>(profRenderDispCalls_.exchange(0ULL, std::memory_order_acq_rel));
        ex.activeSim = inActiveSimTick_.load(std::memory_order_acquire);
        ex.turbo     = turboActive_.load(std::memory_order_acquire);
        ex.renderInfoValid = ProfReadRenderInfoSEH(exeBase_, exeEnd_, ex.renderBusyAtStart, ex.gameRenderWaitMs);
        if (ex.activeSim) (void)ProfReadMoveLinesSEH(exeBase_, exeEnd_, ex);
        if (!profSkipNextFrame_.exchange(false, std::memory_order_acq_rel)) {
            std::lock_guard<std::mutex> lk(profMx_);
            profFrames_.AddFrame(ph, missing, ex, now);
        }
    } else {
        profSkipNextFrame_.store(false, std::memory_order_release);
        (void)profRenderDispTicks_.exchange(0ULL, std::memory_order_acq_rel);
        (void)profRenderDispCalls_.exchange(0ULL, std::memory_order_acq_rel);
    }
    profMarks_         = prof::FrameMarks{};
    profExtras_        = prof::FrameExtras{};
    profContactsDepth_ = 0U;
    profMarks_.h0Enter = now;
}

void TasEngine::ProfSampleOnce() noexcept {
    const std::uint64_t now = ProfNow();
    // Acquire `profMainSlot_` first so we observe stack bounds published before or at it.
    const std::uintptr_t s1         = profMainSlot_.load(std::memory_order_acquire);
    const std::uintptr_t stackLimit = profMainStackLimit_.load(std::memory_order_acquire);
    const std::uintptr_t stackBase  = profMainStackBase_.load(std::memory_order_acquire);
    const bool rtBusy = profRenderThreadActive_.load(std::memory_order_relaxed);

    std::size_t   bin      = prof::SampleAggregator::kBinNoSlot;
    int           l2       = -1;
    bool          haveRa2  = false;
    std::uint32_t ra2Rva   = 0U;
    bool          haveLine = false;
    std::int64_t  lineIdx  = -1;
    bool          haveUnk  = false;
    std::uint32_t unkRva   = 0U;

    std::uint64_t ra = 0ULL;
    if (s1 != 0U &&
        prof::IsAddrInStackBounds(s1, sizeof(std::uint64_t), stackLimit, stackBase) &&
        ProfReadU64SEH(s1, ra)) {
        if (ra < exeBase_ || ra >= exeEnd_) {
            bin = prof::SampleAggregator::kBinOutsideExe;
        } else {
            const std::uint32_t rva = static_cast<std::uint32_t>(ra - exeBase_);
            const int site = prof::FindStSite(rva);
            if (site < 0) {
                bin     = prof::SampleAggregator::kBinUnknownRa;
                haveUnk = true;
                unkRva  = rva;
            } else {
                bin = static_cast<std::size_t>(site);
                if (profL2Ready_.load(std::memory_order_acquire)) {
                    l2 = profSiteL2_[site];
                    if (l2 >= 0 && profL2Ok_[l2]) {
                        const std::uintptr_t l2Base = profL2Hooked_[l2]
                            ? profHookedL2Slot_[l2].load(std::memory_order_acquire)
                            : s1;
                        std::uintptr_t s2 = 0U;
                        std::uint64_t  v2 = 0ULL;
                        if (l2Base != 0U &&
                            prof::SafeSubInStackBounds(l2Base, prof::Level2SlotDelta(prof::kLevel2Specs[l2]),
                                                       sizeof(std::uint64_t), stackLimit, stackBase, s2) &&
                            ProfReadU64SEH(s2, v2)) {
                            haveRa2 = true;
                            ra2Rva  = (v2 >= exeBase_ && v2 < exeEnd_) ? static_cast<std::uint32_t>(v2 - exeBase_) : 0U;
                            if (profLineL3Ok_ && ra2Rva == prof::kRvaUnitMovePerLineRa &&
                                prof::kLevel2Specs[l2].siteRaRva == 0x01AF3B92U) {
                                const std::uint32_t activeLine = profActiveMoveLine_.load(std::memory_order_relaxed);
                                if (activeLine < prof::kMoveLineMax) {
                                    haveLine = true;
                                    lineIdx  = static_cast<std::int64_t>(activeLine);
                                } else {
                                    std::uintptr_t lineSlot = 0U;
                                    std::uint64_t  li       = 0ULL;
                                    if (prof::SafeSubInStackBounds(s2, prof::kMoveLineIdxBelowS2,
                                                                   sizeof(std::uint64_t), stackLimit, stackBase, lineSlot) &&
                                        ProfReadU64SEH(lineSlot, li)) {
                                        haveLine = true;
                                        lineIdx  = static_cast<std::int64_t>(static_cast<std::int32_t>(li & 0xFFFFFFFFULL));
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    std::lock_guard<std::mutex> lk(profMx_);
    profSamples_.AddSample(bin, rtBusy);
    if (haveRa2 && l2 >= 0) profSamples_.AddLevel2(static_cast<std::size_t>(l2), ra2Rva);
    if (haveLine) profSamples_.AddLine(lineIdx);
    if (haveUnk) profSamples_.AddUnknownRa(unkRva);
    profSamplerLastQpc_.store(now, std::memory_order_relaxed);
}

unsigned long __stdcall TasEngine::ProfSamplerThreadProc(void* param) {
    auto* self = static_cast<TasEngine*>(param);
    if (!self) return 0UL;
    // High-resolution waitable timer (Win10 1803+, kernel32); fallback to a classic timer.
    constexpr DWORD kCreateWaitableTimerHighRes = 0x00000002UL;
    HANDLE timer = ::CreateWaitableTimerExW(nullptr, nullptr, kCreateWaitableTimerHighRes, TIMER_ALL_ACCESS);
    if (!timer) timer = ::CreateWaitableTimerW(nullptr, FALSE, nullptr);
    HANDLE stopEv = static_cast<HANDLE>(self->profStopEvent_);
    while (!self->profStopReq_.load(std::memory_order_acquire)) {
        const std::uint32_t us = self->profPeriodUs_.load(std::memory_order_relaxed);
        if (timer) {
            LARGE_INTEGER due{};
            due.QuadPart = -static_cast<LONGLONG>(us) * 10LL;
            if (::SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE)) {
                if (stopEv) {
                    HANDLE waits[2] = { stopEv, timer };
                    const DWORD r = ::WaitForMultipleObjects(2U, waits, FALSE, 100UL);
                    if (r == WAIT_OBJECT_0) break;
                } else {
                    (void)::WaitForSingleObject(timer, 100UL);
                }
            } else if (stopEv) {
                if (::WaitForSingleObject(stopEv, 1UL) == WAIT_OBJECT_0) break;
            } else {
                ::Sleep(1);
            }
        } else if (stopEv) {
            if (::WaitForSingleObject(stopEv, 1UL) == WAIT_OBJECT_0) break;
        } else {
            ::Sleep(1);
        }
        if (self->profStopReq_.load(std::memory_order_acquire)) break;
        self->ProfSampleOnce();
    }
    if (timer) ::CloseHandle(timer);
    return 0UL;
}

// Caller MUST hold `profLifecycleMx_`.
void TasEngine::ProfStopSamplerThreadLocked(std::uint32_t waitMs, bool pinOnTimeout) noexcept {
    HANDLE h  = static_cast<HANDLE>(profThread_);
    HANDLE ev = static_cast<HANDLE>(profStopEvent_);
    profThread_ = nullptr;
    profStopReq_.store(true, std::memory_order_release);
    if (ev) ::SetEvent(ev);
    bool joinedCleanly = true;
    if (h) {
        const DWORD w = ::WaitForSingleObject(h, waitMs);
        joinedCleanly = (w == WAIT_OBJECT_0);
        if (!joinedCleanly) {
            if (pinOnTimeout) {
                HMODULE pinnedMod = nullptr;
                (void)::GetModuleHandleExW(
                    GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                    reinterpret_cast<LPCWSTR>(&TasEngine::ProfSamplerThreadProc),
                    &pinnedMod);
            }
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] prof: WARNING sampler thread did not exit within %u ms%s",
                           waitMs, pinOnTimeout ? " (DLL pinned to prevent unmap crash!)" : "");
            }
        }
        ::CloseHandle(h);
    }
    if (joinedCleanly && ev) {
        profStopEvent_ = nullptr;
        ::CloseHandle(ev);
    }
    // Clear slot before bounds while sampler is joined.
    profMainSlot_.store(0U, std::memory_order_release);
    for (std::size_t i = 0U; i < prof::kLevel2SpecCount; ++i) {
        profHookedL2Slot_[i].store(0U, std::memory_order_release);
    }
    profMainStackLimit_.store(0U, std::memory_order_release);
    profMainStackBase_.store(0U, std::memory_order_release);
    profRenderThreadActive_.store(false, std::memory_order_release);
}

void TasEngine::ProfSetEnabledForTest(bool en) noexcept {
    profMainTid_.store(static_cast<std::uint32_t>(::GetCurrentThreadId()), std::memory_order_release);
    profEnabled_.store(en, std::memory_order_release);
    if (!en) {
        for (std::size_t i = 0U; i < prof::kLevel2SpecCount; ++i) {
            profHookedL2Slot_[i].store(0U, std::memory_order_release);
        }
    }
}

std::uint32_t TasEngine::GetProfLevel2SampleCountForTest(std::size_t l2Idx, std::uint32_t ra2Rva) const {
    if (l2Idx >= prof::kLevel2SpecCount) return 0U;
    std::lock_guard<std::mutex> lk(profMx_);
    const auto& rc = profSamples_.Level2(l2Idx);
    for (std::uint32_t i = 0U; i < rc.used; ++i) {
        if (rc.e[i].ra == ra2Rva) {
            return static_cast<std::uint32_t>(rc.e[i].n);
        }
    }
    return 0U;
}

bool TasEngine::ProfStart(std::uint32_t samplePeriodUs, std::string* outMsg) {
    if (samplePeriodUs < 100U) samplePeriodUs = 100U;
    if (samplePeriodUs > 20000U) samplePeriodUs = 20000U;

    std::lock_guard<std::mutex> lifeLk(profLifecycleMx_);
    if (!initialized_.load(std::memory_order_acquire) || shuttingDown_.load(std::memory_order_acquire)) {
        if (outMsg) *outMsg = "TAS engine not initialized";
        return false;
    }
    profPeriodUs_.store(samplePeriodUs, std::memory_order_release);
    if (profEnabled_.load(std::memory_order_acquire) || profThread_ != nullptr) {
        if (outMsg) *outMsg = "profiler already ON (sample period updated)";
        return true;
    }
    LARGE_INTEGER f{};
    ::QueryPerformanceFrequency(&f);
    profQpcFreq_ = (f.QuadPart > 0) ? static_cast<std::uint64_t>(f.QuadPart) : 1ULL;
    const std::uint64_t now = ProfNow();
    {
        std::lock_guard<std::mutex> lk(profMx_);
        profFrames_.Reset(profQpcFreq_, now);
        profSamples_.Reset();
        profCensus_             = prof::MoveLineCensusSnapshot{};
        profFfMtBase_            = ffMtCtrl_.Snapshot();
        profShadowCullSkipBase_  = renderSkipCtrl_.ShadowCullSkippedCount();
        profDrawModelSkipBase_   = renderSkipCtrl_.DrawModelSkippedCount();
        profNetworkMoveSkipBase_ = renderSkipCtrl_.NetworkMoveSkippedCount();
        profMatCbSkipBase_       = renderSkipCtrl_.MatCbSkippedCount();
        profEffDrawSkipBase_     = renderSkipCtrl_.EffDrawSkippedCount();
        profInstDrawSkipBase_    = renderSkipCtrl_.InstDrawSkippedCount();
        profWwiseSkipBase_       = renderSkipCtrl_.WwiseSkippedCount();
        profWwiseQ1DropBase_     = wwiseQ1DropCount_.load(std::memory_order_acquire);
        profWwiseWaitTicksBase_  = wwiseWaitTicks_.load(std::memory_order_acquire);
        profFfMtBaseValid_       = true;
    }
    profFfMtWindowMaxEff_.store(ffMtCtrl_.EffectiveThreads(), std::memory_order_release);
    profFfMtWindowTurboBlocked_.store(static_cast<std::uint8_t>(FfMtBlockReason::None), std::memory_order_release);
    profCensusNeeded_.store(true, std::memory_order_release);
    profSamplerStartQpc_.store(now, std::memory_order_release);
    profSamplerLastQpc_.store(now, std::memory_order_release);
    profRenderThreadActive_.store(false, std::memory_order_release);
    profMainSlot_.store(0U, std::memory_order_release);
    for (std::size_t i = 0U; i < prof::kLevel2SpecCount; ++i) {
        profHookedL2Slot_[i].store(0U, std::memory_order_release);
    }
    profMainStackLimit_.store(0U, std::memory_order_release);
    profMainStackBase_.store(0U, std::memory_order_release);
    profSkipNextFrame_.store(true, std::memory_order_release);
    profStopReq_.store(false, std::memory_order_release);
    if (!profStopEvent_) {
        profStopEvent_ = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    } else {
        ::ResetEvent(static_cast<HANDLE>(profStopEvent_));
    }
    profEnabled_.store(true, std::memory_order_release);

    HANDLE h = ::CreateThread(nullptr, 64U * 1024U, &TasEngine::ProfSamplerThreadProc, this,
                              STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (h) {
        (void)::SetThreadPriority(h, THREAD_PRIORITY_HIGHEST);
        profThread_ = h;
    }
    if (outMsg) {
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "profiler ON (sampler %s, period %u us). Exact phases + move lines + return-slot sampler; '$rng tas prof dump' to write prof_last.txt",
                      h ? "running" : "FAILED to start", samplePeriodUs);
        *outMsg = buf;
    }
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] prof: ON (period=%u us, sampler=%s)", samplePeriodUs, h ? "ok" : "failed");
    }
    return true;
}

void TasEngine::ProfReset() noexcept {
    const std::uint64_t now = ProfNow();
    {
        std::lock_guard<std::mutex> lk(profMx_);
        profFrames_.Reset(profQpcFreq_, now);
        profSamples_.Reset();
        profCensus_             = prof::MoveLineCensusSnapshot{};
        profFfMtBase_            = ffMtCtrl_.Snapshot();
        profShadowCullSkipBase_  = renderSkipCtrl_.ShadowCullSkippedCount();
        profDrawModelSkipBase_   = renderSkipCtrl_.DrawModelSkippedCount();
        profNetworkMoveSkipBase_ = renderSkipCtrl_.NetworkMoveSkippedCount();
        profMatCbSkipBase_       = renderSkipCtrl_.MatCbSkippedCount();
        profEffDrawSkipBase_     = renderSkipCtrl_.EffDrawSkippedCount();
        profInstDrawSkipBase_    = renderSkipCtrl_.InstDrawSkippedCount();
        profWwiseSkipBase_       = renderSkipCtrl_.WwiseSkippedCount();
        profWwiseQ1DropBase_     = wwiseQ1DropCount_.load(std::memory_order_acquire);
        profWwiseWaitTicksBase_  = wwiseWaitTicks_.load(std::memory_order_acquire);
        profFfMtBaseValid_       = true;
    }
    profFfMtWindowMaxEff_.store(ffMtCtrl_.EffectiveThreads(), std::memory_order_release);
    profFfMtWindowTurboBlocked_.store(static_cast<std::uint8_t>(FfMtBlockReason::None), std::memory_order_release);
    profCensusNeeded_.store(true, std::memory_order_release);
    profSamplerStartQpc_.store(now, std::memory_order_release);
    profSamplerLastQpc_.store(now, std::memory_order_release);
    profSkipNextFrame_.store(true, std::memory_order_release);
}

bool TasEngine::ProfStop(std::string* outPath, std::string* outBrief) {
    bool wasOn = false;
    {
        std::lock_guard<std::mutex> lifeLk(profLifecycleMx_);
        wasOn = profEnabled_.exchange(false, std::memory_order_acq_rel);
        ProfStopSamplerThreadLocked(2000U, /*pinOnTimeout=*/false);
    }
    if (host_ && host_->Log) host_->Log(selfId_, "[tas] prof: OFF (wasOn=%d)", wasOn ? 1 : 0);
    if (!wasOn) {
        if (outBrief) *outBrief = "profiler was not running";
        return false;
    }
    return ProfDump(outPath, outBrief);
}

bool TasEngine::ProfDump(std::string* outPath, std::string* outBrief) {
    std::unique_ptr<prof::FrameAggregator>  fa;
    std::unique_ptr<prof::SampleAggregator> sa;
    try {
        fa = std::make_unique<prof::FrameAggregator>();
        sa = std::make_unique<prof::SampleAggregator>();
    } catch (...) {
        if (outBrief) *outBrief = "out of memory";
        return false;
    }
    prof::MoveLineCensusSnapshot censusSnap{};
    if (ProfOnMainThread()) {
        // Live main-thread capture at dump time (zero cross-thread linked-list walk)
        if (ProfCaptureMoveLineCensusSEH(exeBase_, exeEnd_, censusSnap)) {
            std::lock_guard<std::mutex> lk(profMx_);
            profCensus_ = censusSnap;
        }
    }
    bool               ffMtBaseValid = false;
    FfMtStatusSnapshot ffMtBase{};
    std::uint64_t      shSkipBase   = 0ULL;
    std::uint64_t      dmSkipBase   = 0ULL;
    std::uint64_t      netSkipBase  = 0ULL;
    std::uint64_t      matSkipBase    = 0ULL;
    std::uint64_t      effSkipBase    = 0ULL;
    std::uint64_t      instSkipBase   = 0ULL;
    std::uint64_t      wwiseSkipBase  = 0ULL;
    std::uint64_t      q1DropBase     = 0ULL;
    std::uint64_t      wWaitTicksBase = 0ULL;
    {
        std::lock_guard<std::mutex> lk(profMx_);
        *fa = profFrames_;
        *sa = profSamples_;
        if (!censusSnap.captured) censusSnap = profCensus_;
        ffMtBaseValid  = profFfMtBaseValid_;
        ffMtBase       = profFfMtBase_;
        shSkipBase     = profShadowCullSkipBase_;
        dmSkipBase     = profDrawModelSkipBase_;
        netSkipBase    = profNetworkMoveSkipBase_;
        matSkipBase    = profMatCbSkipBase_;
        effSkipBase    = profEffDrawSkipBase_;
        instSkipBase   = profInstDrawSkipBase_;
        wwiseSkipBase  = profWwiseSkipBase_;
        q1DropBase     = profWwiseQ1DropBase_;
        wWaitTicksBase = profWwiseWaitTicksBase_;
    }
    const std::uint64_t sStart = profSamplerStartQpc_.load(std::memory_order_acquire);
    const std::uint64_t sLast  = profSamplerLastQpc_.load(std::memory_order_acquire);

    std::uint32_t threadNum = 0U;
    (void)ProfReadMainThreadNumSEH(cachedMhMain_.load(std::memory_order_acquire), threadNum);
    const FfMtStatusSnapshot ms = ffMtCtrl_.Snapshot();
    const std::uint32_t winMaxEff = ffMtBaseValid
        ? std::max(profFfMtWindowMaxEff_.load(std::memory_order_acquire), ms.effectiveThreads)
        : ms.maxEffThreads;
    const FfMtBlockReason winTurboBlocked = ffMtBaseValid
        ? static_cast<FfMtBlockReason>(profFfMtWindowTurboBlocked_.load(std::memory_order_acquire))
        : ms.turboBlockedReason;
    std::uint64_t scopeHits[kFfMtScopeCount]{};
    for (std::size_t i = 0U; i < kFfMtScopeCount; ++i) {
        scopeHits[i] = (ffMtBaseValid && ms.scopeEntries[i] >= ffMtBase.scopeEntries[i])
            ? (ms.scopeEntries[i] - ffMtBase.scopeEntries[i])
            : ms.scopeEntries[i];
    }
    const std::uint64_t winL15Mt  = (ffMtBaseValid && ms.l15MtUnits >= ffMtBase.l15MtUnits)
        ? (ms.l15MtUnits - ffMtBase.l15MtUnits) : ms.l15MtUnits;
    const std::uint64_t winL15Ser = (ffMtBaseValid && ms.l15SerialUnits >= ffMtBase.l15SerialUnits)
        ? (ms.l15SerialUnits - ffMtBase.l15SerialUnits) : ms.l15SerialUnits;
    const std::uint64_t winL10Mt  = (ffMtBaseValid && ms.l10MtUnits >= ffMtBase.l10MtUnits)
        ? (ms.l10MtUnits - ffMtBase.l10MtUnits) : ms.l10MtUnits;
    const std::uint64_t winL10Ser = (ffMtBaseValid && ms.l10SerialUnits >= ffMtBase.l10SerialUnits)
        ? (ms.l10SerialUnits - ffMtBase.l10SerialUnits) : ms.l10SerialUnits;
    const std::uint64_t winL19Mt  = (ffMtBaseValid && ms.l19MtUnits >= ffMtBase.l19MtUnits)
        ? (ms.l19MtUnits - ffMtBase.l19MtUnits) : ms.l19MtUnits;
    const std::uint64_t winL19Ser = (ffMtBaseValid && ms.l19SerialUnits >= ffMtBase.l19SerialUnits)
        ? (ms.l19SerialUnits - ffMtBase.l19SerialUnits) : ms.l19SerialUnits;
    const std::uint64_t winL34Mt  = (ffMtBaseValid && ms.l34MtUnits >= ffMtBase.l34MtUnits)
        ? (ms.l34MtUnits - ffMtBase.l34MtUnits) : ms.l34MtUnits;
    const std::uint64_t winL34Ser = (ffMtBaseValid && ms.l34SerialUnits >= ffMtBase.l34SerialUnits)
        ? (ms.l34SerialUnits - ffMtBase.l34SerialUnits) : ms.l34SerialUnits;
    const std::uint64_t curShSkip   = renderSkipCtrl_.ShadowCullSkippedCount();
    const std::uint64_t curDmSkip   = renderSkipCtrl_.DrawModelSkippedCount();
    const std::uint64_t curNetSkip  = renderSkipCtrl_.NetworkMoveSkippedCount();
    const std::uint64_t curMatSkip    = renderSkipCtrl_.MatCbSkippedCount();
    const std::uint64_t curEffSkip    = renderSkipCtrl_.EffDrawSkippedCount();
    const std::uint64_t curInstSkip   = renderSkipCtrl_.InstDrawSkippedCount();
    const std::uint64_t curWwiseSkip  = renderSkipCtrl_.WwiseSkippedCount();
    const std::uint64_t curQ1Drops    = wwiseQ1DropCount_.load(std::memory_order_acquire);
    const std::uint32_t curQ1Max      = wwiseQ1MaxUsed_.load(std::memory_order_acquire);
    const std::uint64_t curWWaitTicks = wwiseWaitTicks_.load(std::memory_order_acquire);
    const std::uint64_t winShSkip     = (ffMtBaseValid && curShSkip >= shSkipBase) ? (curShSkip - shSkipBase) : curShSkip;
    const std::uint64_t winDmSkip     = (ffMtBaseValid && curDmSkip >= dmSkipBase) ? (curDmSkip - dmSkipBase) : curDmSkip;
    const std::uint64_t winNetSkip    = (ffMtBaseValid && curNetSkip >= netSkipBase) ? (curNetSkip - netSkipBase) : curNetSkip;
    const std::uint64_t winMatSkip    = (ffMtBaseValid && curMatSkip >= matSkipBase) ? (curMatSkip - matSkipBase) : curMatSkip;
    const std::uint64_t winEffSkip    = (ffMtBaseValid && curEffSkip >= effSkipBase) ? (curEffSkip - effSkipBase) : curEffSkip;
    const std::uint64_t winInstSkip   = (ffMtBaseValid && curInstSkip >= instSkipBase) ? (curInstSkip - instSkipBase) : curInstSkip;
    const std::uint64_t winWwiseSkip  = (ffMtBaseValid && curWwiseSkip >= wwiseSkipBase) ? (curWwiseSkip - wwiseSkipBase) : curWwiseSkip;
    const std::uint64_t winQ1Drops    = (ffMtBaseValid && curQ1Drops >= q1DropBase) ? (curQ1Drops - q1DropBase) : curQ1Drops;
    const std::uint64_t winWWaitTicks = (ffMtBaseValid && curWWaitTicks >= wWaitTicksBase) ? (curWWaitTicks - wWaitTicksBase) : curWWaitTicks;
    const double        winWWaitMs    = (winWWaitTicks > 0ULL)
        ? ((static_cast<double>(winWWaitTicks) * 1000.0) / static_cast<double>(GetQpcFreqCached()))
        : 0.0;
    char reqBuf[16]{};
    if (ms.requestedThreads == kFfMtThreadsAuto) {
        std::snprintf(reqBuf, sizeof(reqBuf), "auto");
    } else {
        std::snprintf(reqBuf, sizeof(reqBuf), "%u", static_cast<unsigned>(ms.requestedThreads));
    }

    char header[512];
    std::snprintf(header, sizeof(header),
                  "state: profiler=%s | mode=%u | turbo=%s | ff_mode=%s preview=%ums renderSkipActive=%s | ff_mt=%s(eff=%u,maxEff=%u,liveWorkers=%u,P1=%s,trip=%d) | sMain+0xCC mThreadNum=%u | determinism=%s",
                  profEnabled_.load(std::memory_order_acquire) ? "ON" : "OFF",
                  static_cast<unsigned>(mode_.load(std::memory_order_acquire)),
                  turboActive_.load(std::memory_order_acquire) ? "ON" : "OFF",
                  FfModeName(GetFfMode()), static_cast<unsigned>(GetFfPreviewMs()),
                  IsRenderSkipActive() ? "ON" : "OFF",
                  FfMtModeName(ms.configMode),
                  static_cast<unsigned>(ms.effectiveThreads),
                  static_cast<unsigned>(winMaxEff),
                  static_cast<unsigned>(ms.liveWorkers),
                  IsPatchP1Active() ? "OK" : "OFF",
                  ms.tripwireTripped ? 1 : 0,
                  threadNum,
                  determinismActive_.load(std::memory_order_acquire) ? "ON" : "OFF");

    char ffMtDiag[1536];
    std::snprintf(ffMtDiag, sizeof(ffMtDiag),
                  "ff_mt_diag: mode=%s req=%s eff=%u maxEffThreads=%u liveWorkers=%u vfxLines=%s fastBypass=%s gateBlockedReason=%s (turboBlockedReason=%s) P1=%s trip=%d(rva=+0x%08X,hits=%llu,snowExempt=%llu,vfxExempt=%llu) | scopeHits[Render=%llu,UmbraSh=%llu,UmbraCam=%llu,Scene=%llu,SpeedTree=%llu,UnitV50=%llu,InstV50=%llu,MoveL15=%llu,MoveL10=%llu,MoveL19=%llu,MoveL34=%llu] | l15Split[mt=%llu,ser=%llu] l10Split[mt=%llu,ser=%llu] l19Split[mt=%llu,ser=%llu] l34Split[mt=%llu,ser=%llu] | skipHits[shadowCull=%llu,drawModel=%llu,netMove=%llu,matCb=%llu,effDraw=%llu,instDraw=%llu] | wwise[wwiseSkip=%llu,q1Drops=%llu,q1Max=%u,wwiseWaitMs=%.2f]",
                  FfMtModeName(ms.configMode),
                  reqBuf,
                  static_cast<unsigned>(ms.effectiveThreads),
                  static_cast<unsigned>(winMaxEff),
                  static_cast<unsigned>(ms.liveWorkers),
                  ms.vfxLinesEnabled ? "on" : "off",
                  HasHostThreadFastBypass() ? "on" : "off",
                  FfMtBlockReasonName(ms.gateBlockedReason),
                  FfMtBlockReasonName(winTurboBlocked),
                  IsPatchP1Active() ? "OK" : "OFF",
                  ms.tripwireTripped ? 1 : 0,
                  ms.tripwireRva,
                  static_cast<unsigned long long>(ms.tripwireHits),
                  static_cast<unsigned long long>(ms.exemptSnowHits),
                  static_cast<unsigned long long>(ms.exemptVfxHits),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeRenderMove]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeUmbraShadow]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeUmbraCamera]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeSceneMove]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeSpeedTree]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeUnitMoveAfter]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeInstancingV50]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeMoveLine15]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeMoveLine10]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeMoveLine19]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeMoveLine34]),
                  static_cast<unsigned long long>(winL15Mt),
                  static_cast<unsigned long long>(winL15Ser),
                  static_cast<unsigned long long>(winL10Mt),
                  static_cast<unsigned long long>(winL10Ser),
                  static_cast<unsigned long long>(winL19Mt),
                  static_cast<unsigned long long>(winL19Ser),
                  static_cast<unsigned long long>(winL34Mt),
                  static_cast<unsigned long long>(winL34Ser),
                  static_cast<unsigned long long>(winShSkip),
                  static_cast<unsigned long long>(winDmSkip),
                  static_cast<unsigned long long>(winNetSkip),
                  static_cast<unsigned long long>(winMatSkip),
                  static_cast<unsigned long long>(winEffSkip),
                  static_cast<unsigned long long>(winInstSkip),
                  static_cast<unsigned long long>(winWwiseSkip),
                  static_cast<unsigned long long>(winQ1Drops),
                  static_cast<unsigned>(curQ1Max),
                  winWWaitMs);

    std::string ffMtDiagStr(ffMtDiag);
    if (ms.tripDiag.valid) {
        ffMtDiagStr += "\nff_mt_trip_diag: ";
        ffMtDiagStr += FormatFfMtTripDiag(ms.tripDiag, /*resolveNonExeModules=*/true);
    }

    ProfCalleeCtx cctx{ exeBase_, exeEnd_ };
    const bool l2Ready = profL2Ready_.load(std::memory_order_acquire);
    prof::ReportOptions opt{};
    opt.header           = header;
    opt.ffMtDiag         = ffMtDiagStr.c_str();
    opt.slotResolved     = (profMainSlot_.load(std::memory_order_acquire) != 0U) ||
                           (sa->Total() > 0ULL && sa->Count(prof::SampleAggregator::kBinNoSlot) < sa->Total());
    opt.level2OkCount    = l2Ready ? profL2OkCount_ : 0U;
    opt.lineL3Ok         = l2Ready && profLineL3Ok_;
    opt.samplerWallTicks = (sLast > sStart) ? (sLast - sStart) : 0ULL;
    opt.samplerPeriodUs  = profPeriodUs_.load(std::memory_order_acquire);
    opt.resolveCallee    = &ProfResolveCalleeAtRaSEH;
    opt.resolveCtx       = &cctx;
    opt.census           = censusSnap.captured ? &censusSnap : nullptr;

    std::string report;
    try {
        report = prof::FormatReport(*fa, *sa, opt);
    } catch (...) {
        if (outBrief) *outBrief = "report formatting failed";
        return false;
    }

    const std::string path = GetTasDirectory() + "\\prof_last.txt";
    const bool wrote = WriteTextFileAtomic(path, report);
    if (outPath) *outPath = path;
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] prof: dump -> %s (%s)", path.c_str(), wrote ? "written" : "WRITE FAILED");
        std::size_t pos = 0U;
        while (pos < report.size()) {
            const std::size_t nl = report.find('\n', pos);
            const std::string line = (nl == std::string::npos) ? report.substr(pos) : report.substr(pos, nl - pos);
            host_->Log(selfId_, "[tas] prof| %s", line.c_str());
            if (nl == std::string::npos) break;
            pos = nl + 1U;
        }
    }

    if (outBrief) {
        // Brief: frame ms / FPS + top-3 sampled sites
        const double frames   = static_cast<double>(fa->Frames());
        const double avgFrame = (fa->Frames() > 0ULL) ? fa->TicksToMs(fa->FrameTicks()) / frames : 0.0;
        const double wallMs   = fa->TicksToMs(fa->WallTicks());
        char buf[512];
        std::snprintf(buf, sizeof(buf), "frames=%llu avg=%.2fms loopFPS=%.1f simFPS=%.1f | sim=%.2fms render_tail=%.2fms",
                      static_cast<unsigned long long>(fa->Frames()), avgFrame,
                      (wallMs > 0.0) ? frames * 1000.0 / wallMs : 0.0,
                      (wallMs > 0.0) ? static_cast<double>(fa->ActiveFrames()) * 1000.0 / wallMs : 0.0,
                      (fa->Frames() > 0ULL) ? fa->TicksToMs(fa->PhaseTicks(prof::kPhSim)) / frames : 0.0,
                      (fa->Frames() > 0ULL) ? fa->TicksToMs(fa->PhaseTicks(prof::kPhRenderTail)) / frames : 0.0);
        std::string b = buf;
        if (sa->Total() > 0ULL) {
            std::size_t best[3] = { prof::SampleAggregator::kBinCount, prof::SampleAggregator::kBinCount, prof::SampleAggregator::kBinCount };
            for (std::size_t bin = 0U; bin < prof::SampleAggregator::kBinCount; ++bin) {
                for (int k = 0; k < 3; ++k) {
                    if (best[k] == prof::SampleAggregator::kBinCount || sa->Count(bin) > sa->Count(best[k])) {
                        for (int j = 2; j > k; --j) best[j] = best[j - 1];
                        best[k] = bin;
                        break;
                    }
                }
            }
            for (int k = 0; k < 3; ++k) {
                if (best[k] >= prof::SampleAggregator::kBinCount || sa->Count(best[k]) == 0ULL) break;
                std::snprintf(buf, sizeof(buf), " | %.1f%% %s",
                              100.0 * static_cast<double>(sa->Count(best[k])) / static_cast<double>(sa->Total()),
                              prof::SampleAggregator::BinLabel(best[k]));
                b += buf;
            }
        }
        *outBrief = b;
    }
    return wrote;
}

bool TasEngine::ProfCaptureLineClasses(std::uint32_t lineIdx, std::string* outMsg) {
    if (lineIdx >= prof::kMoveLineMax) {
        if (outMsg) *outMsg = "invalid MoveLine index (expected 0..63)";
        return false;
    }
    if (!initialized_.load(std::memory_order_acquire) || shuttingDown_.load(std::memory_order_acquire)) {
        if (outMsg) *outMsg = "TAS engine not initialized";
        return false;
    }
    profClassCaptureRetries_ = 0U;
    profClassCaptureLine_.store(lineIdx, std::memory_order_release);
    if (outMsg) {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "armed 1-shot per-class CPU capture for MoveLine %u (writes tas\\prof_classes_last.txt on next frame)",
                      static_cast<unsigned>(lineIdx));
        *outMsg = buf;
    }
    return true;
}

std::string TasEngine::GetLastClassProfileReportForTest() const {
    std::lock_guard<std::mutex> lk(profMx_);
    return profLastClassReport_;
}

bool TasEngine::CaptureMoveLineCensusForTest(std::uintptr_t exeBase,
                                             std::uintptr_t exeEnd,
                                             prof::MoveLineCensusSnapshot& outSnap) noexcept {
    return ProfCaptureMoveLineCensusSEH(exeBase, exeEnd, outSnap);
}

} // namespace tas
