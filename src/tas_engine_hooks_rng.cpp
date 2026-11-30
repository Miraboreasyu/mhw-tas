#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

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
    if (IsFfMtExemptGuiEffectVfxRng(srcKind, scopeMask, g_guiObjEffectDrawDepth)
        || IsFfMtExemptVfxMoveLineRng(srcKind, scopeMask, g_vfxUnitMoveDepth)
    ) {
        self->ffMtCtrl_.NoteExemptVfxHit();
        return;
    }

    try {
        if (self->ffMtCtrl_.TripForeignRng(rva, srcKind)) {
            FfMtTripDiag diag{};
            diag.valid       = true;
            diag.rva         = rva;
            diag.origRva     = origRva;
            diag.srcKind     = srcKind;
            diag.scopeMask   = scopeMask;
            diag.scopeDepth  = depth;
            diag.unitV50Line = 0xFFFFFFFFU;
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
    } catch (...) {
    }
}

#if TAS_UNIT_TESTS_ENABLED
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
#endif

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
               post == PostRestartAction::Pause
#if TAS_DEV_TOOLS
               || post == PostRestartAction::AutoVerifyWarmup
#endif
               ;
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
#if TAS_UNIT_TESTS_ENABLED
                                           testApplyLobbyTypeFn_
#else
                                           nullptr
#endif
                                           );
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
#if TAS_UNIT_TESTS_ENABLED
                                             testApplyLobbyTypeFn_
#else
                                             nullptr
#endif
                                             )) {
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
#if TAS_UNIT_TESTS_ENABLED
                                               testApplyLobbyTypeFn_
#else
                                               nullptr
#endif
                                               );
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


} // namespace tas
