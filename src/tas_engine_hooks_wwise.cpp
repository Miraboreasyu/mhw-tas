#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

bool TasEngine::ShouldApplyWwiseBackpressure() const noexcept {
    const EngineMode curMode = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    const bool playbackFamily =
        (curMode == EngineMode::Playing) ||
        (curMode == EngineMode::Verify10 && GetRestartStage() == RestartStage::None) ||
        (curMode == EngineMode::Paused && !pausedFromRecording_.load(std::memory_order_acquire));
    if (!playbackFamily) return false;
    return !isMultiplayerQuestLive_.load(std::memory_order_acquire);
}

void TasEngine::TryWakeWwiseUpdateThread() noexcept {
    WwiseWakeFn wakeFn = nullptr;
#if TAS_UNIT_TESTS_ENABLED
    wakeFn = testWwiseWakeFn_;
#endif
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
#if TAS_DEV_TOOLS
    if (self.prof_.enabled.load(std::memory_order_relaxed) && self.ProfOnMainThread()) {
        const int l2Idx = prof::FindLevel2SpecForSite(0x01AF3CE8U);
        if (l2Idx >= 0) profSlot = &self.prof_.hookedL2Slot[l2Idx];
    }
#endif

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
                const std::uint64_t t0      = GetQpcTicksNow();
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
                const std::uint64_t t1 = GetQpcTicksNow();
                if (t1 > t0) {
                    self.wwiseWaitTicks_.fetch_add(t1 - t0, std::memory_order_relaxed);
                }
            }
        }
    }

#if TAS_DEV_TOOLS
    if (profSlot) {
        Invoke1ArgWithProfSlotSEH(orig, sMhWwiseMgr, profSlot);
        return;
    }
#else
    (void)profSlot;
#endif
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
                          !self.shuttingDown_.load(std::memory_order_acquire) &&
                          !self.isMultiplayerQuestLive_.load(std::memory_order_acquire);
    if (active &&
        self.turboActive_.load(std::memory_order_acquire) &&
        self.renderSkipCtrl_.ShouldSkipQueuedThisTick()) {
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

// ---- Hook #28: WwiseQueue1::drain (`0x142651620`) — Cooperative Rewind Pause Gate ----
void __fastcall TasEngine::Hook_WwiseQueue1Drain(std::uintptr_t queue) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookWwiseQueue1Drain];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<WwiseQ1DrainFn>();
    if (!orig) return;

    if (!d.IsShuttingDown() && !self.shuttingDown_.load(std::memory_order_acquire)) {
        self.rewind_.OnWwiseQ1DrainPre();
    }
    orig(queue);
}


} // namespace tas
