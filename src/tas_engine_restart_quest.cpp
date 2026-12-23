#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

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
        StepRestartStageIssueOnMainThread(mhMain, false, 0U, 0U);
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


    if (curStage == RestartStage::ResetToHub ||
        curStage == RestartStage::WaitingHubReturn ||
        curStage == RestartStage::HubApplyLoadout ||
        curStage == RestartStage::WaitingHubLoadout) {
        StepRestartStageHubOnMainThread(mhMain, inQuest, questId, curPl, leaveEv, ptrDiff);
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
            waitingControlPlTicks_     = 0U;
            // If pre-depart already applied the embedded loadout and armed stage/reset persistence,
            // keep earlyEquipAppliedThisLoad_ intact; only clear items flag on in-quest QuickReset
            // if the tape wasn't already active before entering the previous quest.
            if (!IsScratchEquipFlagActive(exeBase_)) {
                earlyItemsAppliedThisLoad_ = false;
                earlyEquipAppliedThisLoad_ = false;
                earlyEquipReapplyCount_    = 0U;
                SetScratchPersistStageInit(false);
            }
            ResetScratchStageInitSuppressCount();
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

        // Multiplayer guard during WaitingControl across all restart modes (#69, P1-4): if a 2nd player joins
        // during load, abort back to IDLE & restore native overrides immediately!
        // Skip Signal 2 (`sPlayer+0xAE48`) while `isLoading == true` so transient Hub/stage-teardown units
        // never false-positive; Signal 1 (`sNetwork+0x258` Quest Session) still catches MP immediately.
        const PostRestartAction wcPostAct = GetPostRestartAction();
        char mpDiagWc[160]{};
        if (CheckMultiplayerQuestNow(inQuest, nullptr, nullptr, /*allowPlayerUnitScan=*/!isLoading,
                                     mpDiagWc, sizeof(mpDiagWc))) {
            const bool wasAuto = autoRecActive_;
            if (wcPostAct == PostRestartAction::Record) {
                autoRecMultiWarned_ = true;
            }
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Multiplayer quest detected during WaitingControl — %s aborted (%s).",
                           PostRestartActionName(wcPostAct), mpDiagWc);
            }
            if (host_ && host_->ChatPrintAsync) {
                if (wcPostAct == PostRestartAction::Record) {
                    host_->ChatPrintAsync(
                        wasAuto ? "[tas] Multiplayer quest detected — Auto-Record disabled for this quest."
                                : "[tas] Cannot record in multiplayer quest (solo only).");
                } else {
                    host_->ChatPrintAsync("[tas] Multiplayer quest detected — TAS restart aborted (solo only).");
                }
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
            if (ShouldAbortWaitingControlOnEndedQuest(wcPostAct, inQuest, isLoading,
                                                      sawLoadingAfterLeave_, wcQuestEnded)) {
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] WaitingControl aborted: quest already ended (post=%s, Q%u, st=%u/%u/%u, biqStage=%u) -> restoring native control (IDLE).",
                               PostRestartActionName(wcPostAct),
                               questId, wcQState, wcQStatus, wcQEndResult, gotBiSt ? biSt.stage : 0U);
                }
                AbortRestartOnMainThread(mhMain, "ABORTED_QUEST_ENDED",
                                         "Quest already ended (clear/reward screen)");
                return;
            }
        }

        // Pre-F0 mantle cleanup strictly after multiplayer/ended-quest guards, and only permit native calls when !inQuest && !isLoading (P1-1).
        MantleCleanupDiag mDiag{};
        if (curPl != 0U &&
            ForceUnequipMantleBeforeRestartSEH(exeBase_, exeEnd_, curPl,
                                               /*allowNativeCall=*/(!inQuest && !isLoading), &mDiag)) {
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Pre-F0: mantle cleanup (act=0x%X a=%u->%u e=%u->%u d=%u->%u inQ=%d load=%d qid=%u disp=%u)",
                           static_cast<unsigned>(mDiag.actionMask),
                           static_cast<unsigned>(mDiag.activeBefore), static_cast<unsigned>(mDiag.activeAfter),
                           static_cast<unsigned>(mDiag.equipBefore), static_cast<unsigned>(mDiag.equipAfter),
                           static_cast<unsigned>(mDiag.dirtyBefore), static_cast<unsigned>(mDiag.dirtyAfter),
                           inQuest ? 1 : 0, isLoading ? 1 : 0, questId, nativeDispState);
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

        // Apply embedded equip, items, bar order, 0xAD7 links, radial wheels, hidden-item bits & meal
        // DURING loading (before uPlayer/HUD construct, and re-applying immediately if stage-init
        // FUN_14134FEE0(save, 0) clears save+0x2691A0 mid-load) so we NEVER trigger an async
        // reloadPlayerVisuals() on Frame 0 (which blocks F0 item use and causes F4 root-motion desync).
        const bool isPlayLikeWc = (wcPostAct == PostRestartAction::Play ||
                                   wcPostAct == PostRestartAction::Verify10 ||
                                   wcPostAct == PostRestartAction::AutoVerifyWarmup ||
                                   (wcPostAct == PostRestartAction::Pause && !frames_.empty()));
        if (isPlayLikeWc && (isLoading || (inQuest && questId == restartQuestId_))) {
            EnsureTapeEquipEarlyOnMainThread(curPl, isLoading, inQuest, questId);
            // Mirror Better-IN-Q: keep pFood+0x19A8 written while loading is active so nothing overwrites it.
            if (isLoading && earlyItemsAppliedThisLoad_) {
                std::int32_t fStats[8] = {};
                bool hasFood = false;
                {
                    std::lock_guard<std::mutex> lk(stateMx_);
                    hasFood = tapeMeta_.hasEmbeddedFood;
                    if (hasFood) std::memcpy(fStats, tapeMeta_.embeddedFood, sizeof(fStats));
                }
                if (hasFood && applyTapeEquip_.load(std::memory_order_acquire) &&
                    applyTapeItems_.load(std::memory_order_acquire)) {
                    (void)ApplyFoodStatsToGame(exeBase_, fStats, tasScratchBackup_);
                }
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


} // namespace tas
