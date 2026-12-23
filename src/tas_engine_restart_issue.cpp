#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

void TasEngine::StepRestartStageIssueOnMainThread(std::uintptr_t mhMain,
                                                  bool /*inQuest*/,
                                                  std::uint32_t /*curQuestId*/,
                                                  std::uintptr_t /*curPl*/) noexcept {
    const std::uint64_t nowMs = ::GetTickCount64();
    std::uint32_t nativeDispState = 0U;
    const bool hasNativeLoading   = ReadNativeLoadingDispStateSEH(exeBase_, exeEnd_, nativeDispState);
    const bool nativeLoading      = hasNativeLoading && (nativeDispState != 0U);
    {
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

        if (restartQuestId_ == 0U) {
            bool           inQRes = false;
            std::uint32_t  qidRes = 0U;
            std::uintptr_t plRes  = 0U;
            PollRestartWorldState(inQRes, qidRes, plRes);
            if (inQRes && qidRes >= 101U) {
                restartQuestId_ = qidRes;
            } else if (st.questId >= 101) {
                restartQuestId_ = static_cast<std::uint32_t>(st.questId);
            } else if (st.enteredQuest >= 101) {
                restartQuestId_ = static_cast<std::uint32_t>(st.enteredQuest);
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
            bool tapeHasEmbeddedEquip = false;
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                tapeHasEmbeddedEquip = tapeMeta_.hasEmbeddedEquip;
            }
            const bool useEmbeddedEquip =
                tapeHasEmbeddedEquip &&
                applyTapeEquip_.load(std::memory_order_acquire) &&
                (postAct == PostRestartAction::Play ||
                 postAct == PostRestartAction::Verify10 ||
                 postAct == PostRestartAction::AutoVerifyWarmup ||
                 (postAct == PostRestartAction::Pause && !frames_.empty()));
            const std::int32_t requestedBiqSet =
                useEmbeddedEquip ? kBiqSetSkip : restartRequestedBiqSetId_;
            const std::int32_t targetSet = ResolveTargetBiqSetIdOnMainThread(
                postAct, requestedBiqSet, st, &resolvedName, &failReason);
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
            if (restartQuestId_ == 0U) {
                const std::int32_t questSetId = (targetSet > 0) ? targetSet : EffectiveBiqActiveSet(st);
                if (questSetId > 0) {
                    std::vector<BetterINQ_SetInfo> qSets;
                    if (betterInq_.ListSets(qSets)) {
                        for (const auto& s : qSets) {
                            if (s.id == questSetId && s.quest >= 101) {
                                restartQuestId_ = static_cast<std::uint32_t>(s.quest);
                                break;
                            }
                        }
                    }
                }
            }

            bool           inQuestChk = false;
            std::uint32_t  questIdChk = 0U;
            std::uintptr_t curPlChk   = 0U;
            PollRestartWorldState(inQuestChk, questIdChk, curPlChk);

            const bool isInQuest = inQuestChk || (st.stage == 2U);
            const bool isInHub   = (!isInQuest) && (st.stage == 1U);

            if (useEmbeddedEquip) {
                // Skip Better-IN-Q Hub item/food refill completely and apply the tape's embedded
                // equip, items, bar order, hidden bits & meal ONCE right here before departing!
                // When departing from Hub, reload the Hub player visuals/weapon and wait briefly
                // for uWeaponMain to swap & settle before RequestRestart (since Hub->Quest carries
                // the Hub's uPlayer/uWeaponMain straight into the quest).
                if (!embeddedHubSettlePending_) {
                    (void)ApplyTapeEquipBeforeDepartOnMainThread(isInHub);
                    if (embeddedHubSettlePending_) {
                        return;
                    }
                    restartLoadoutPrepared_ = true;
                } else {
                    if (!PollEmbeddedHubSettleOnMainThread(curPlChk, nowMs)) {
                        return;
                    }
                    restartLoadoutPrepared_ = true;
                }
            } else if (targetSet <= 0) {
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
                    const std::int32_t lastApp = lastAppliedBiqSetId_.load(std::memory_order_acquire);
                    const std::int32_t currentSetId = (lastApp > 0) ? lastApp : effActiveSet;
                    if (currentSetId == targetSet) {
                        lastAppliedBiqSetId_.store(targetSet, std::memory_order_release);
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
                        if (hubWarmupQuickReset_.load(std::memory_order_acquire) &&
                            betterInq_.IsConnected() &&
                            hubWarmupCtx_.continuation == HubWarmupContinuation::None) {
                            if (postAct == PostRestartAction::Play &&
                                !frames_.empty() &&
                                !refFingerprints_.empty()) {
                                hubWarmupCtx_.continuation      = HubWarmupContinuation::Play;
                                hubWarmupCtx_.questId           = restartQuestId_;
                                hubWarmupCtx_.postTurbo         = postRestartTurbo_;
                                hubWarmupCtx_.postHasFfTarget   = postRestartHasFfTarget_;
                                hubWarmupCtx_.postSpliceAfter   = postRestartSpliceAfter_;
                                hubWarmupCtx_.postFfTargetFrame = postRestartFfTargetFrame_;
                                postRestartTurbo_         = false;
                                postRestartHasFfTarget_   = false;
                                postRestartSpliceAfter_   = false;
                                postRestartFfTargetFrame_ = 0xFFFFFFFFU;
                                SetPostRestartAction(PostRestartAction::AutoVerifyWarmup);
                            } else if (postAct == PostRestartAction::Verify10) {
                                hubWarmupCtx_.continuation      = HubWarmupContinuation::Verify10;
                                hubWarmupCtx_.questId           = restartQuestId_;
                                hubWarmupCtx_.verifyTrials      = verify10TotalTrials_.load(std::memory_order_acquire);
                                hubWarmupCtx_.verifyFfMode      = verify10FfMode_;
                                hubWarmupCtx_.verifyMaxFrames   = verify10TargetFrames_;
                                hubWarmupCtx_.fromDevAutoVerify = false;
                                verify10Active_.store(false, std::memory_order_release);
                                verify10RefFpCheckActive_ = false;
                                try { verify10RefFpDetail_ = "pending_warmup"; } catch (...) {}
                                mode_.store(static_cast<std::uint8_t>(EngineMode::Restarting), std::memory_order_release);
                                SetPostRestartAction(PostRestartAction::AutoVerifyWarmup);
                            }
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
            (postAct == PostRestartAction::AutoVerifyWarmup && !frames_.empty()) ||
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

        char mpDiagIssue[160]{};
        if (CheckMultiplayerQuestNow(inQuestNow, nullptr, nullptr, /*allowPlayerUnitScan=*/inQuestNow,
                                     mpDiagIssue, sizeof(mpDiagIssue))) {
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] IssueRequest aborted: multiplayer quest active (post=%s, %s).",
                           PostRestartActionName(postAct), mpDiagIssue);
            }
            if (host_ && host_->ChatPrintAsync) {
                host_->ChatPrintAsync("[tas] Multiplayer quest detected — TAS restart aborted (solo only).");
            }
            AbortRestartOnMainThread(mhMain, "ABORTED_MULTIPLAYER", "Multiplayer quest detected");
            return;
        }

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
        const bool useEmbeddedFood = [&]() noexcept -> bool {
            if (!applyTapeEquip_.load(std::memory_order_acquire) ||
                !applyTapeItems_.load(std::memory_order_acquire)) {
                return false;
            }
            const bool isPlayLike = (postAct == PostRestartAction::Play ||
                                     postAct == PostRestartAction::Verify10 ||
                                     postAct == PostRestartAction::AutoVerifyWarmup ||
                                     (postAct == PostRestartAction::Pause && !frames_.empty()));
            if (!isPlayLike) return false;
            std::lock_guard<std::mutex> lk(stateMx_);
            return tapeMeta_.hasEmbeddedFood;
        }();

        const std::int32_t desiredQuest = static_cast<std::int32_t>(restartQuestId_);
        const bool needBiqSessionPatch =
            betterInq_.SupportsPatchSessionConfig() &&
            desiredQuest >= 101 && desiredQuest <= 999999 &&
            (st.activeSet != -1 || st.questId != desiredQuest || st.reset != 0U || st.acceptOnly != 0U ||
             (useEmbeddedFood && st.food != -1));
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

            std::int32_t preservedFood = -1;
            if (useEmbeddedFood) {
                // Tape carries embedded [food]: explicitly silence Better-IN-Q's global/set meal writer
                // (`food = -1`, session-only, never writes INI) so BetterINQ's tick loop does NOT
                // overwrite `pFood+0x19A8` with `[General] Food` during quest loading!
                patch.fieldMask |= BETTERINQ_PATCH_FOOD;
                patch.food       = -1;
            } else {
                // Preserve set-specific custom meal (`set.food`) so patching `activeSet=-1` does not
                // revert `g.food` (0x18019a35c) back to global `BetterINQ.ini` Food during in-quest/quest-load.
                const std::int32_t lastApp = lastAppliedBiqSetId_.load(std::memory_order_acquire);
                const std::int32_t mealSrcSet = (restartResolvedBiqSetId_ > 0)
                    ? restartResolvedBiqSetId_
                    : ((lastApp > 0) ? lastApp : EffectiveBiqActiveSet(st));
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
                    if (useEmbeddedFood) {
                        host_->Log(selfId_,
                                   "[tas] BetterINQ PatchSessionConfig(activeSet=-1, quest=Q%u, food=-1[embedded], reset=0, acceptOnly=0) queued (reqId=%llu, prevActiveSet=%d, prevFood=%d, prevQ=%d)",
                                   restartQuestId_, static_cast<unsigned long long>(patchReqId),
                                   st.activeSet, st.food, st.questId);
                    } else if (preservedFood > 0) {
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
        if (inQuestNow && curPlNow != 0U) {
            MantleCleanupDiag mDiag{};
            if (ForceUnequipMantleBeforeRestartSEH(exeBase_, exeEnd_, curPlNow,
                                                   /*allowNativeCall=*/true, &mDiag) &&
                host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Pre-restart: unequipped active mantle before departure (act=0x%X a=%u->%u e=%u->%u d=%u->%u qid=%u)",
                           static_cast<unsigned>(mDiag.actionMask),
                           static_cast<unsigned>(mDiag.activeBefore), static_cast<unsigned>(mDiag.activeAfter),
                           static_cast<unsigned>(mDiag.equipBefore), static_cast<unsigned>(mDiag.equipAfter),
                           static_cast<unsigned>(mDiag.dirtyBefore), static_cast<unsigned>(mDiag.dirtyAfter),
                           questIdNow);
            }
        }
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
}

} // namespace tas
