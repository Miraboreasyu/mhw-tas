#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

void TasEngine::StepRestartStageHubOnMainThread(std::uintptr_t mhMain,
                                                bool inQuest,
                                                std::uint32_t /*curQuestId*/,
                                                std::uintptr_t curPl,
                                                bool leaveEv,
                                                bool ptrDiff) noexcept {
    const RestartStage curStage = GetRestartStage();
    const std::uint64_t nowMs = ::GetTickCount64();
    BetterINQ_Status biSt{};
    const bool gotBiSt = betterInq_.IsConnected() ? betterInq_.GetStatus(biSt) : false;
    if (!gotBiSt) return;
    std::uint32_t nativeDispState = 0U;
    const bool hasNativeLoading   = ReadNativeLoadingDispStateSEH(exeBase_, exeEnd_, nativeDispState);
    const bool isLoading          = hasNativeLoading ? (nativeDispState != 0U) : (biSt.loading != 0U);
    if (curStage == RestartStage::ResetToHub) {
        if (!biSt.characterLinked || !biSt.startupReady || isLoading || biSt.restartStage != 0 ||
            nowMs < restartNextRetryMs_) {
            return;
        }
        // If already cleanly back in Gathering Hub, proceed directly to loadout apply.
        if (!inQuest && biSt.stage == 1U) {
            lastAppliedBiqSetId_.store(-1, std::memory_order_release);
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

        if (inQuest && curPl != 0U && !CheckMultiplayerQuestNow(inQuest)) {
            MantleCleanupDiag mDiag{};
            if (ForceUnequipMantleBeforeRestartSEH(exeBase_, exeEnd_, curPl,
                                                   /*allowNativeCall=*/true, &mDiag) &&
                host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] Pre-restart: unequipped active mantle before departure (act=0x%X a=%u->%u e=%u->%u d=%u->%u hubReset=1)",
                           static_cast<unsigned>(mDiag.actionMask),
                           static_cast<unsigned>(mDiag.activeBefore), static_cast<unsigned>(mDiag.activeAfter),
                           static_cast<unsigned>(mDiag.equipBefore), static_cast<unsigned>(mDiag.equipAfter),
                           static_cast<unsigned>(mDiag.dirtyBefore), static_cast<unsigned>(mDiag.dirtyAfter));
            }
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
            lastAppliedBiqSetId_.store(-1, std::memory_order_release);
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
                    lastAppliedBiqSetId_.store(restartResolvedBiqSetId_, std::memory_order_release);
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
}

} // namespace tas
