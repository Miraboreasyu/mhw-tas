#include "tas_engine_internal.h"
#include "tas_capture_service.h"

namespace tas {
using namespace engine_detail;

namespace engine_detail {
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

#if TAS_DEV_TOOLS
bool ProfResolveUnitDtiNameSEH(std::uintptr_t exeBase,
                               std::uintptr_t exeEnd,
                               std::uintptr_t unit,
                               char outName[64],
                               std::uintptr_t& outVft) noexcept;
#endif
} // namespace engine_detail

void __fastcall TasEngine::Hook_SMhSpeedTreeMove(std::uintptr_t sMhSpeedTree) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookSMhSpeedTreeMove];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<SMhSpeedTreeMoveFn>();
    if (!orig) return;

    std::atomic<std::uintptr_t>* profSlot = nullptr;
#if TAS_DEV_TOOLS
    if (self.prof_.enabled.load(std::memory_order_relaxed) && self.ProfOnMainThread()) {
        const int l2Idx = prof::FindLevel2SpecForSite(0x01AF3D76U);
        if (l2Idx >= 0) profSlot = &self.prof_.hookedL2Slot[l2Idx];
    }
#endif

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
#if TAS_DEV_TOOLS
    if (profSlot) {
        Invoke1ArgWithProfSlotSEH(orig, sMhSpeedTree, profSlot);
        return;
    }
#else
    (void)profSlot;
#endif
    orig(sMhSpeedTree);
}


void __fastcall TasEngine::Hook_UnitMoveLine(std::uintptr_t sUnit, std::uint32_t lineIdx) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookUnitMoveLine];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<UnitMoveLineFn>();
    if (!orig) return;

    bool lineExecuted = false;
    struct PostMoveLineCaptureGuard {
        TasEngine& self;
        AtomicDetour& detour;
        std::uintptr_t sUnit;
        std::uint32_t lineIdx;
        bool& lineExecuted;
        ~PostMoveLineCaptureGuard() noexcept {
            if (lineExecuted && !detour.IsShuttingDown() &&
                !self.shuttingDown_.load(std::memory_order_acquire) &&
                MhwTasCapture_IsWhitelistMoveLine(lineIdx) &&
                (!self.paused_.load(std::memory_order_acquire) ||
                 self.inActiveSimTick_.load(std::memory_order_acquire))) {
                tas::capture::DispatchPostMoveLine(sUnit, lineIdx);
            }
        }
    } postMoveLineCaptureGuard{ self, d, sUnit, lineIdx, lineExecuted };

    const bool shuttingDown = d.IsShuttingDown() || self.shuttingDown_.load(std::memory_order_acquire);
    const std::uint32_t curTid = static_cast<std::uint32_t>(::GetCurrentThreadId());
    const bool onMainThread = (curTid == self.ffMtMainTid_.load(std::memory_order_relaxed))
#if TAS_DEV_TOOLS
                              || (curTid == self.prof_.mainTid.load(std::memory_order_relaxed))
#endif
                              ;

#if TAS_DEV_TOOLS
    // Track active MoveLine for [C] sampler while profiler is ON (zero cost when OFF).
    struct ActiveLineGuard {
        std::atomic<std::uint32_t>* slot = nullptr;
        ~ActiveLineGuard() noexcept {
            if (slot) slot->store(0xFFFFFFFFU, std::memory_order_relaxed);
        }
    } activeLineGuard;
    if (!shuttingDown && onMainThread && self.prof_.enabled.load(std::memory_order_relaxed)) {
        self.prof_.activeMoveLine.store(lineIdx, std::memory_order_relaxed);
        activeLineGuard.slot = &self.prof_.activeMoveLine;
    }
#endif

    if (shuttingDown || !onMainThread || lineIdx >= kFfMtMoveLineMax) {
        orig(sUnit, lineIdx);
        return;
    }

    // Fast-path: check 1-shot `$rng tas prof classes <line>` and Split-Pass MT (L15/L10 + L19/L34 VFX).
#if TAS_DEV_TOOLS
    const bool wantProfClasses = (self.prof_.classCaptureLine.load(std::memory_order_acquire) == lineIdx);
#else
    constexpr bool wantProfClasses = false;
#endif
    const bool isVfxSplitLine  = (lineIdx == kFfMtLine19Index) || (lineIdx == kFfMtLine34Index);
    const bool isCoreSplitLine = (lineIdx == kFfMtLine15Index) || (lineIdx == kFfMtLine10Index);
    const bool mtReady         = !wantProfClasses &&
                                 self.ffMtCtrl_.AllowsTier1a() &&
                                 (self.ffMtCtrl_.EffectiveThreads() >= kFfMtMinThreads);
    const bool wantCoreSplitMt = isCoreSplitLine && mtReady;
    const bool wantVfxSplitMt  = isVfxSplitLine && mtReady &&
                                 self.ffMtCtrl_.VfxLinesEnabled() &&
                                 self.IsRngTakeoverActiveForFfMt();

    if (!wantProfClasses && !wantCoreSplitMt && !wantVfxSplitMt) {
        orig(sUnit, lineIdx);
        lineExecuted = true;
        return;
    }

    const UnitGenericMoveFn genMoveFn =
#if TAS_UNIT_TESTS_ENABLED
        self.testUnitGenericMoveFn_ ? self.testUnitGenericMoveFn_ :
#endif
        ((self.exeBase_ != 0U)
             ? reinterpret_cast<UnitGenericMoveFn>(self.exeBase_ + addr::kRvaUnitGenericMove)
             : nullptr);
    const ExecuteJobFn execJobFn =
#if TAS_UNIT_TESTS_ENABLED
        self.testExecuteJobFn_ ? self.testExecuteJobFn_ :
#endif
        ((self.exeBase_ != 0U)
             ? reinterpret_cast<ExecuteJobFn>(self.exeBase_ + addr::kRvaMainExecuteJob)
             : nullptr);

    bool drainedQueues = false;
    std::uintptr_t walkHead = 0U;
    const std::uintptr_t mhMain = self.cachedMhMain_.load(std::memory_order_acquire);
    UnitMoveLineHeaderInfo hdr{};
    if (!ReadUnitMoveLineHeaderSEH(mhMain, sUnit, lineIdx, hdr)) {
        orig(sUnit, lineIdx);
        lineExecuted = true;
        return;
    }
    if (hdr.skipLine) {
        return;
    }

#if TAS_DEV_TOOLS
    // ---- Mode 1: 1-shot Opt-in Per-Class CPU Micro-Profiler (`$rng tas prof classes <line>`) ----
    if (wantProfClasses) {
        const std::uint64_t qpcFreq = GetQpcFreqCached();
        if (!hdr.queuesEmpty) {
            // Wait up to 8 frames for a clean (no-spawn/no-kill) frame for 100ns QPC precision;
            // on retry 8 (e.g. VFX lines spawning every frame), fall back to before/after cUnit+0x28 delta.
            if (self.prof_.classCaptureRetries < 8U) {
                ++self.prof_.classCaptureRetries;
                orig(sUnit, lineIdx);
                lineExecuted = true;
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
            lineExecuted = true;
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

            self.prof_.classCaptureLine.store(0xFFFFFFFFU, std::memory_order_release);
            self.prof_.classCaptureRetries = 0U;

            std::string brief;
            const std::string report = prof::FormatClassProfileReport(profData, &brief);
            {
                std::lock_guard<std::mutex> lk(self.prof_.mx);
                self.prof_.lastClassReport = report;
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
            lineExecuted = true;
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
        lineExecuted = true;
        if (cur != 0U) profData.truncated = true;
        const std::uint64_t tLine1 = ProfNow();
        profData.lineTotalTicks = (tLine1 > tLine0) ? (tLine1 - tLine0) : 0ULL;
        const std::uint64_t elapsedUs64 = (profData.lineTotalTicks * 1000000ULL) / qpcFreq;
        WriteUnitMoveLineElapsedUsSEH(sUnit, lineIdx,
                                      (elapsedUs64 > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : static_cast<std::uint32_t>(elapsedUs64));

        self.prof_.classCaptureLine.store(0xFFFFFFFFU, std::memory_order_release);
        self.prof_.classCaptureRetries = 0U;

        std::string brief;
        const std::string report = prof::FormatClassProfileReport(profData, &brief);
        {
            std::lock_guard<std::mutex> lk(self.prof_.mx);
            self.prof_.lastClassReport = report;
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
#endif

    // ---- Mode 2: Split-Pass Selective MT (L15/L10 core + default-ON L19/L34 VFX; pure batch 8T + strict-order serial tail) ----
    if (!genMoveFn || !execJobFn) {
        orig(sUnit, lineIdx);
        lineExecuted = true;
        return;
    }

    bool deltasWritten = false;
    walkHead = hdr.head;
    if (!hdr.queuesEmpty) {
        UnitGenericSetupFn setupFn      = nullptr;
        UnitOnKillFn       onKillFn     = nullptr;
        MtArrayRemovePtrFn removeLateFn = nullptr;
        MtArrayGrowPtrFn   growArrayFn  = nullptr;
#if TAS_UNIT_TESTS_ENABLED
        if (self.testUnitGenericMoveFn_ != nullptr) {
            setupFn      = self.testUnitGenericSetupFn_;
            onKillFn     = self.testUnitOnKillFn_;
            removeLateFn = self.testMtArrayRemovePtrFn_;
            growArrayFn  = self.testMtArrayGrowPtrFn_;
        } else
#endif
        if (self.exeBase_ != 0U && self.unitQueueHelpersVerified_) {
            setupFn      = reinterpret_cast<UnitGenericSetupFn>(self.exeBase_ + addr::kRvaUnitGenericSetup);
            onKillFn     = reinterpret_cast<UnitOnKillFn>(self.exeBase_ + addr::kRvaUnitOnKill);
            removeLateFn = reinterpret_cast<MtArrayRemovePtrFn>(self.exeBase_ + addr::kRvaMtArrayRemovePtr);
            growArrayFn  = reinterpret_cast<MtArrayGrowPtrFn>(self.exeBase_ + addr::kRvaMtArrayGrowPtr);
        }
        if (!setupFn || !onKillFn || !removeLateFn || !growArrayFn ||
            !CanDrainMoveLineQueuesSEH(sUnit, lineIdx) ||
            !WriteUnitMoveLineDeltasSEH(sUnit, lineIdx, hdr.mainDt, hdr.targetFps, hdr.scale)) {
            orig(sUnit, lineIdx);
            lineExecuted = true;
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
            lineExecuted = true;
            return;
        }
    }

    auto runSerialFallbackAfterDrain = [&]() {
        // NEVER invoke orig(sUnit, lineIdx) after DrainMoveLineQueuesOnMainThread already ran
        // (would double-drain Queue 3 0x10->0x20->dtor on the same frame!).
        const std::uint64_t ts0 = GetQpcTicksNow();
        std::uintptr_t u = walkHead;
        std::uint32_t steps = 0U;
        while (u != 0U && steps < 65536U) {
            std::uintptr_t nextU = 0U;
            if (!ReadUnitNextSEH(u, nextU)) break;
            genMoveFn(u);
            ++steps;
            u = nextU;
        }
        const std::uint64_t ts1 = GetQpcTicksNow();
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
        lineExecuted = true;
        return;
    }

    if (!deltasWritten && !WriteUnitMoveLineDeltasSEH(sUnit, lineIdx, hdr.mainDt, hdr.targetFps, hdr.scale)) {
        orig(sUnit, lineIdx);
        lineExecuted = true;
        return;
    }

    const std::uint32_t effThr = self.ffMtCtrl_.EffectiveThreads();
    const std::uint64_t t0 = GetQpcTicksNow();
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
        lineExecuted = true;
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

    const std::uint64_t t1 = GetQpcTicksNow();
    const std::uint64_t qpcFreq = GetQpcFreqCached();
    const std::uint64_t elapsedUs64 = (t1 > t0) ? (((t1 - t0) * 1000000ULL) / qpcFreq) : 0ULL;
    WriteUnitMoveLineElapsedUsSEH(sUnit, lineIdx,
                                  (elapsedUs64 > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : static_cast<std::uint32_t>(elapsedUs64));
    lineExecuted = true;
}


} // namespace tas
