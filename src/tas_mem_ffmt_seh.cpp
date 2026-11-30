#include "tas_engine_internal.h"

namespace tas::engine_detail {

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

std::uint64_t GetQpcTicksNow() noexcept {
    LARGE_INTEGER li{};
    ::QueryPerformanceCounter(&li);
    return static_cast<std::uint64_t>(li.QuadPart);
}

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

#if TAS_DEV_TOOLS
__declspec(noinline) std::uintptr_t ProfCaptureCallSlot() noexcept {
    return reinterpret_cast<std::uintptr_t>(_AddressOfReturnAddress());
}

#endif

void Invoke1ArgWithProfSlotSEH(void(__fastcall* orig)(std::uintptr_t),
                               std::uintptr_t arg,
                               std::atomic<std::uintptr_t>* profBaseSlot) {
#if TAS_DEV_TOOLS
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
#else
    (void)profBaseSlot;
    orig(arg);
#endif
}

void InvokeMainThreadScope1ArgSEH(void(__fastcall* orig)(std::uintptr_t),
                                  std::uintptr_t arg,
                                  std::uintptr_t mhMain,
                                  std::uint32_t targetThreads,
                                  FfMtScopeState* scopeState,
                                  FfMtScope scope,
                                  bool& outRaised,
                                  std::atomic<std::uintptr_t>* profBaseSlot) {
    outRaised = false;
    std::uint32_t savedCC = 1U;
    const bool raised = TryRaiseMainThreadNumForScopeSEH(mhMain, targetThreads, savedCC);
    if (!raised) {
        Invoke1ArgWithProfSlotSEH(orig, arg, profBaseSlot);
        return;
    }
    outRaised = true;
    if (scopeState) scopeState->Enter(scope);
#if TAS_DEV_TOOLS
    if (profBaseSlot) {
        profBaseSlot->store(ProfCaptureCallSlot(), std::memory_order_release);
    }
#else
    (void)profBaseSlot;
#endif
    __try {
        orig(arg);
    } __finally {
#if TAS_DEV_TOOLS
        if (profBaseSlot) {
            profBaseSlot->store(0U, std::memory_order_release);
        }
#endif
        RestoreMainThreadNumAfterScopeSEH(mhMain, savedCC);
        if (scopeState) scopeState->Leave(scope);
    }
}

bool TryRaiseUmbraThreadsForScopeSEH(std::uintptr_t sUmbra,
                                     std::uint32_t maxTargetThreads,
                                     std::uint32_t& outSavedActive) noexcept {
    outSavedActive = 1U;
    // `sUmbra::dispatch @ 0x1426E5420` unconditionally wakes all 4 worker slots (`ebp = 4`)
    // and `0x1427E0684` rejects any worker with `workerIdx >= activeThreads`, so Umbra MT
    // must run with all 4 workers (`activeThreads == 4`, never `2` or `3`) or stay serial (`1`).
    if (!IsUserPtr(sUmbra) || maxTargetThreads < kFfMtMaxUmbraThreads) return false;
    __try {
        const std::uint32_t curActive = *reinterpret_cast<const volatile std::uint32_t*>(sUmbra + addr::kOffUmbraActiveThreads);
        const std::uint32_t maxPool   = *reinterpret_cast<const volatile std::uint32_t*>(sUmbra + addr::kOffUmbraMaxThreads);
        if (curActive != 1U || maxPool != kFfMtMaxUmbraThreads) {
            return false;
        }
        for (std::uint32_t j = 0U; j < kFfMtMaxUmbraThreads; ++j) {
            const std::uintptr_t jobThr = *reinterpret_cast<const volatile std::uintptr_t*>(
                sUmbra + addr::kOffUmbraWorkerSlots + static_cast<std::uintptr_t>(j) * sizeof(std::uintptr_t));
            if (!IsUserPtr(jobThr)) return false;
        }
        outSavedActive = curActive;
        *reinterpret_cast<volatile std::uint32_t*>(sUmbra + addr::kOffUmbraActiveThreads) = kFfMtMaxUmbraThreads;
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

#if TAS_DEV_TOOLS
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
#endif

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

// Line 19 / Line 34 VFX executeJob wrapper: additionally forces `sMhUnit+0x30 = 1`
// inside SEH `__finally` so concurrent `cUnit::kill -> sMhUnit::kill @ 0x142219370` ALWAYS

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


} // namespace tas::engine_detail
