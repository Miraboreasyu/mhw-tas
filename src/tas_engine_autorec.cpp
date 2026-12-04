#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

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
        const std::int32_t lastApp = lastAppliedBiqSetId_.load(std::memory_order_acquire);
        if (effSetId <= 0) {
            if (lastApp > 0) {
                effSetId = lastApp;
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

    std::uint32_t targetQid = 0U;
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
    const std::int32_t lastApp = lastAppliedBiqSetId_.load(std::memory_order_acquire);
    std::int32_t effSetId = kBiqSetAuto;
    if (biSt.activeSet > 0) {
        effSetId = biSt.activeSet;
    } else if (lastApp > 0) {
        effSetId = lastApp;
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
        CancelRewindTransientOnMainThread();
        rewind_.ClearAll("ext_biq_mp_abort");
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

    // Strip any active mantle AFTER solo verification so co-op aborts never mutate cooldown/send packets (P1-3).
    if (inQuestNow && curPlNow != 0U) {
        MantleCleanupDiag mDiag{};
        if (ForceUnequipMantleBeforeRestartSEH(exeBase_, exeEnd_, curPlNow,
                                               /*allowNativeCall=*/true, &mDiag) &&
            host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Pre-restart: unequipped active mantle before departure (act=0x%X a=%u->%u e=%u->%u d=%u->%u qid=%u extBiq=1)",
                       static_cast<unsigned>(mDiag.actionMask),
                       static_cast<unsigned>(mDiag.activeBefore), static_cast<unsigned>(mDiag.activeAfter),
                       static_cast<unsigned>(mDiag.equipBefore), static_cast<unsigned>(mDiag.equipAfter),
                       static_cast<unsigned>(mDiag.dirtyBefore), static_cast<unsigned>(mDiag.dirtyAfter),
                       questIdNow);
        }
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
    CancelRewindTransientOnMainThread();
    rewind_.ClearAll("ext_biq_restart");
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
        CancelRewindTransientOnMainThread();
        rewind_.ClearAll("rec_mp_stop");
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
        CancelRewindTransientOnMainThread();
        rewind_.ClearAll("autorec_leave");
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
    CancelRewindTransientOnMainThread();
    rewind_.ClearAll("rec_leave");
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

#if TAS_UNIT_TESTS_ENABLED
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
#endif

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
    if ((in.tapeQuestId > 0U && in.tapeQuestId == in.enteredQuestId) ||
        (in.expectedQuestId == 0U && in.tapeQuestId == 0U)) {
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

    // If AutoRec is armed while Idle in a solo quest and the user triggers an in-quest BetterINQ QuickReset,
    // strip any active mantle before quest departure so the incoming AutoRec run starts clean (P1-4).
    if (inQuest && !questEnded && gotBiSt && prevBiq == 0 && biSt.restartStage > 0 && curPl != 0U &&
        !CheckMultiplayerQuestNow(inQuest)) {
        MantleCleanupDiag mDiag{};
        if (ForceUnequipMantleBeforeRestartSEH(exeBase_, exeEnd_, curPl, /*allowNativeCall=*/true, &mDiag) &&
            host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] Pre-restart: unequipped active mantle before departure (act=0x%X a=%u->%u e=%u->%u d=%u->%u qid=%u autoRecIdle=1)",
                       static_cast<unsigned>(mDiag.actionMask),
                       static_cast<unsigned>(mDiag.activeBefore), static_cast<unsigned>(mDiag.activeAfter),
                       static_cast<unsigned>(mDiag.equipBefore), static_cast<unsigned>(mDiag.equipAfter),
                       static_cast<unsigned>(mDiag.dirtyBefore), static_cast<unsigned>(mDiag.dirtyAfter),
                       qid);
        }
    }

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


} // namespace tas
