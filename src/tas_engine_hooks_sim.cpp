#include "tas_engine_internal.h"
#include "tas_capture_service.h"

namespace tas {
using namespace engine_detail;

namespace engine_detail {
thread_local int            g_consumeContactsDepth    = 0;
thread_local bool           g_consumeContactsIsCombat = true;
thread_local std::uintptr_t g_consumeContactsObjCol   = 0U;

} // namespace engine_detail

void __fastcall TasEngine::Hook_MainUpdateTiming(std::uintptr_t mhMain) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookMainUpdateTiming];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<MainUpdateTimingFn>();
    if (!orig) return;
    if (d.IsShuttingDown() ||
        self.shuttingDown_.load(std::memory_order_acquire) ||
        !self.initialized_.load(std::memory_order_acquire)) {
        orig(mhMain);
        return;
    }
#if TAS_DEV_TOOLS
    const bool prof = self.prof_.enabled.load(std::memory_order_relaxed);
    if (prof) self.ProfOnFrameStart(mhMain, _AddressOfReturnAddress());
#endif
    self.OnMainUpdateTiming(mhMain);
#if TAS_DEV_TOOLS
    if (prof) self.prof_.marks.h0Exit = ProfNow();
#endif
}

void __fastcall TasEngine::Hook_UnitSortMoveLine(std::uintptr_t moveLine,
                                                 std::uintptr_t outJobArray,
                                                 std::uint32_t* outJobCount) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookUnitSortMoveLine];
    AtomicDetour::ScopedCall callGuard(d);
#if TAS_DEV_TOOLS
    const bool prof = self.prof_.enabled.load(std::memory_order_relaxed) && self.ProfOnMainThread();
    if (prof) {
        const std::uint64_t t = ProfNow();
        if (self.prof_.marks.sortFirstEnter == 0ULL) self.prof_.marks.sortFirstEnter = t;
        ++self.prof_.extras.sortCalls;
    }
#endif
    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        self.determinismActive_.load(std::memory_order_acquire)) {
#if TAS_DEV_TOOLS
        if (prof) self.prof_.marks.sortLastExit = ProfNow();
#endif
        return; // Eliminate QPC-driven qsort unit reordering during TAS
    }
    const auto orig = d.Original<UnitSortMoveLineFn>();
    if (orig) orig(moveLine, outJobArray, outJobCount);
#if TAS_DEV_TOOLS
    if (prof) self.prof_.marks.sortLastExit = ProfNow();
#endif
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
#if TAS_DEV_TOOLS
    if (self.prof_.enabled.load(std::memory_order_relaxed) && self.ProfOnMainThread()) {
        self.prof_.marks.inputExit = ProfNow();
    }
#endif
}

void __fastcall TasEngine::Hook_SMhKeyboardMove(std::uintptr_t sMhKb) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookKeyboardMove];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<SMhKeyboardMoveFn>();
    if (!orig) return;
#if TAS_DEV_TOOLS
    if (self.prof_.enabled.load(std::memory_order_relaxed) && self.ProfOnMainThread() &&
        self.prof_.marks.kbEnter == 0ULL) {
        self.prof_.marks.kbEnter = ProfNow();
    }
#endif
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
#if TAS_DEV_TOOLS
    const bool prof = self.prof_.enabled.load(std::memory_order_relaxed) && self.ProfOnMainThread();
    const std::uint64_t t0 = prof ? ProfNow() : 0ULL;
    self.OnPlCmdCtrlUpdate(cmdCtrl);
    if (prof) self.prof_.extras.plCmdTicks += ProfNow() - t0;
#else
    self.OnPlCmdCtrlUpdate(cmdCtrl);
#endif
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
#if TAS_DEV_TOOLS
    const bool prof = self.prof_.enabled.load(std::memory_order_relaxed) && self.ProfOnMainThread();
    const std::uint64_t t0 = prof ? ProfNow() : 0ULL;
    self.OnCameraMove(camUnit);
    if (prof) self.prof_.extras.camMoveTicks += ProfNow() - t0;
#else
    self.OnCameraMove(camUnit);
#endif
}

void __fastcall TasEngine::Hook_SMhCameraMove(std::uintptr_t sMhCam) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookSMhCameraMove];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<SMhCameraMoveFn>();
    if (!orig) return;
    if (d.IsShuttingDown() ||
        self.shuttingDown_.load(std::memory_order_acquire) ||
        !self.initialized_.load(std::memory_order_acquire)) {
        orig(sMhCam);
        return;
    }
    self.OnSMhCameraMove(sMhCam);
}

void TasEngine::OnSMhCameraMove(std::uintptr_t sMhCam) noexcept {
    const auto orig = hooks_[addr::kHookSMhCameraMove].Original<SMhCameraMoveFn>();
    if (!orig) return;
    const auto curMode = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if (curMode != EngineMode::Idle && !inActiveSimTick_.load(std::memory_order_acquire)) {
        // Freeze cCameraShakeManager, cEaseValue, cCameraHandNoise, mShakeMatrix,
        // mShakeSuppressCountdown, MtRandom::sInstance, and sMhPad::requestVib on
        // paused / post-rewind / post-LoadSlot / slow-mo idle ticks. Base sCamera::move
        // is already pause-aware and refreshes Viewport matrices from frozen uMhCamera
        // + frozen mShakeMatrix with zero sim/RNG/pad side effects.
        if (sCameraMoveVerified_ && exeBase_ != 0U && exeBase_ + addr::kRvaSCameraMove + 16U <= exeEnd_) {
            const auto baseMove = reinterpret_cast<SMhCameraMoveFn>(exeBase_ + addr::kRvaSCameraMove);
            baseMove(sMhCam);
            return;
        }
    }
    orig(sMhCam);
}

void __fastcall TasEngine::Hook_SMhMouseMove(std::uintptr_t sMhMouse) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookMouseMove];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<SMhMouseMoveFn>();
    if (!orig) return;
    const bool active = !d.IsShuttingDown() &&
                        !self.shuttingDown_.load(std::memory_order_acquire) &&
                        self.initialized_.load(std::memory_order_acquire);
    std::uint8_t savedActiveDev = 0U;
    bool hasSavedDev = false;
    if (active) {
        const EngineMode curMode = static_cast<EngineMode>(self.mode_.load(std::memory_order_acquire));
        const bool preserveDev =
            (curMode != EngineMode::Idle) &&
            !(curMode == EngineMode::Recording && !self.paused_.load(std::memory_order_acquire));
        if (preserveDev) {
            hasSavedDev = ReadKbActiveDeviceSEH(self.exeBase_, self.exeEnd_, savedActiveDev);
        }
    }
    orig(sMhMouse);
    if (!active) return;
    if (hasSavedDev) {
        (void)WriteKbActiveDeviceSEH(self.exeBase_, self.exeEnd_, savedActiveDev);
    }
    self.OnSMhMouseMove(sMhMouse);
#if TAS_DEV_TOOLS
    if (self.prof_.enabled.load(std::memory_order_relaxed) && self.ProfOnMainThread()) {
        self.prof_.marks.inputExit = ProfNow();
    }
#endif
}

void __fastcall TasEngine::Hook_ObjColConsumeContacts(std::uintptr_t cpObjCol) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookObjColConsumeContacts];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<ObjColConsumeContactsFn>();
    if (!orig) return;
#if TAS_DEV_TOOLS
    // Opt-in profiler: top-level duration only (main thread), zero effect on the call itself.
    struct ProfContactsScope {
        TasEngine&    s;
        bool          counted = false;
        bool          top     = false;
        std::uint64_t t0      = 0ULL;
        explicit ProfContactsScope(TasEngine& e) noexcept : s(e) {
            if (s.prof_.enabled.load(std::memory_order_relaxed) && s.ProfOnMainThread()) {
                counted = true;
                top     = (s.prof_.contactsDepth == 0U);
                ++s.prof_.contactsDepth;
                if (top) t0 = ProfNow();
            }
        }
        ~ProfContactsScope() noexcept {
            if (!counted) return;
            if (s.prof_.contactsDepth > 0U) --s.prof_.contactsDepth;
            if (top) {
                s.prof_.extras.contactsTicks += ProfNow() - t0;
                ++s.prof_.extras.contactsCalls;
            }
        }
    } profScope(self);
#endif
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
        if (!d.IsShuttingDown() && !self.shuttingDown_.load(std::memory_order_acquire) &&
            (!self.paused_.load(std::memory_order_acquire) ||
             self.inActiveSimTick_.load(std::memory_order_acquire))) {
            tas::capture::DispatchPostContacts(cpObjCol);
        }
        return;
    }
    orig(cpObjCol);
    if (!d.IsShuttingDown() && !self.shuttingDown_.load(std::memory_order_acquire) &&
        (!self.paused_.load(std::memory_order_acquire) ||
         self.inActiveSimTick_.load(std::memory_order_acquire))) {
        tas::capture::DispatchPostContacts(cpObjCol);
    }
}

namespace engine_detail {
bool ReadPreserveComputeKeysSEH(std::uintptr_t exeBase,
                                std::uintptr_t exeEnd,
                                PreserveComputeKeySet& outKeys) noexcept {
    outKeys.Clear();
    // Always include verified persistent `drawPass != 0` compute keys (`WaterWaveComputeHeightMap`
    // @ 0x1423F4820 and DX12 async `cpUpdateBufferFromMesh` @ 0x140660EA0 / 0x1406614C0) (#427).
    outKeys.Add(kSortKeyWaterWaveDx12);
    outKeys.Add(kSortKeyWaterWaveDx11);
    outKeys.Add(kSortKeyCpUpdateBufFromMeshDx12);

    constexpr std::uint32_t kIndices[5] = {
        addr::kDrawPassIdxPrimPostMove,
        addr::kDrawPassIdxPrimShapeMesh,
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
        outKeys.Add(kSortKeyWaterWaveDx12);
        outKeys.Add(kSortKeyWaterWaveDx11);
        outKeys.Add(kSortKeyCpUpdateBufFromMeshDx12);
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
} // namespace engine_detail

} // namespace tas
