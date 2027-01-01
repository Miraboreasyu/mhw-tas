#include "tas_engine_internal.h"
#include "tas_capture_service.h"

namespace tas {
using namespace engine_detail;

void TasEngine::AdvanceVerify10Trial(std::uintptr_t mhMain) noexcept {
    // Disable Turbo & restore Render-Skip IMMEDIATELY on trial completion BEFORE reporting / next restart (#129)
    const std::uint64_t endMs          = ::GetTickCount64();
    const bool          trialUsedTurbo = verify10TrialUsedTurbo_;
    const TasFfMode     trialFfMode    = verify10TrialFfMode_;
    const std::uint64_t trialSkipped   = (renderSkipCtrl_.SkippedFrameCount() >= verify10TrialSkipBase_)
                                           ? (renderSkipCtrl_.SkippedFrameCount() - verify10TrialSkipBase_)
                                           : 0ULL;
    ApplyTurboState(mhMain, false);
    {
        RenderSkipTickInput offIn{};
        offIn.deferParityCommit = true;
        const bool exitedActive = renderSkipCtrl_.OnMainTick(offIn);
        if (exitedActive && exeBase_ != 0U && exeEnd_ > exeBase_ + 0x051C5000U) {
            ArmGpuTemporalHistoryResetsSEH(exeBase_);
        }
    }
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
#if TAS_DEV_TOOLS
        TriggerAutoVerifyExitIfArmed(mhMain, allPassed, "COMPLETE");
#else
        (void)allPassed;
#endif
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

    FfMtAutoSample completedAutoSample{};
    std::uint64_t  curEnterQpc = 0ULL;
    if (ffMtAutoTiming_.prevFrameArmed || ffMtCtrl_.NeedsAutoSample()) {
        curEnterQpc = GetQpcTicksNow();
    }
    if (ffMtAutoTiming_.prevFrameArmed) {
        const std::uint64_t qpcFreq   = GetQpcFreqCached();
        const double        invFreqMs = 1000.0 / static_cast<double>(qpcFreq);
        completedAutoSample.valid = (curEnterQpc > ffMtAutoTiming_.prevEnterQpc);
        if (completedAutoSample.valid) {
            completedAutoSample.totalFrameMs =
                static_cast<double>(curEnterQpc - ffMtAutoTiming_.prevEnterQpc) * invFreqMs;
            if (ffMtAutoTiming_.renderMoveEndQpc > ffMtAutoTiming_.prevPostOrigQpc) {
                completedAutoSample.hasCpuWork = true;
                completedAutoSample.cpuWorkMs  =
                    static_cast<double>(ffMtAutoTiming_.renderMoveEndQpc - ffMtAutoTiming_.prevPostOrigQpc) * invFreqMs;
            }
            completedAutoSample.budgetMs =
                1000.0 / static_cast<double>(SanitizeTargetFps(ffMtAutoTiming_.prevTargetFps));
            completedAutoSample.frameIdx = lastActiveFrame_;
        }
        ffMtAutoTiming_.Clear();
    }

    // 0. Check external Better-IN-Q restart/reset BEFORE finalizing the previous recording tick so
    //    the frame during which the reset hotkey initiated quest teardown is never committed/fingerprinted.
    CheckExternalBetterInqRestartDuringRecord(mhMain);

    // 1. Finalize the simulation frame that just finished (commit recorded frame / check fingerprint)
    FinalizePreviousActiveSimTick();

    // 1b. Drain external Studio Named Pipe RPCs strictly on the main sim thread
    if (ipcServer_.PumpMainThreadRpc() > 0U) {
        shmDirty_.store(true, std::memory_order_release);
    }

    // 2. Drain any queued off-main-thread Rewind ops & pending main-thread CLI commands (S6)
    overlayUi_.OnMainThreadTick();
    rewind_.DrainPendingMainThreadOps();
    ProcessPendingActionOnMainThread(mhMain);

    isMultiplayerQuestLive_.store(IsMultiplayerQuestLive(), std::memory_order_release);

    // 2a0. Recording lifecycle: mid-recording multiplayer stop (#69), quest Clear/Fail latch & Quest-Leave auto-save (#65/#67)
    StepRecordingLifecycleOnMainThread(mhMain);

    // 2a0b. Zero-hook scratch loadout fallback: restore overrides if native exit cleared save+0x2691A0
    PollScratchEquipExitOnMainThread();

    // 2a1. Auto-Record watchdog: detect solo quest depart / BetterINQ reset while IDLE (#65/#69)
    StepAutoRecWatchdogOnMainThread(mhMain);

#if TAS_DEV_TOOLS
    // 2a. Unattended Hub/Quest auto-verify trigger (QoL 2, #138)
    if (autoVerifyArmed_.load(std::memory_order_acquire)) {
        StepAutoVerifyTriggerOnMainThread(mhMain);
    }
#endif

    // 2b. Advance completed verify10 trial PRE-orig so no trailing neutral tick runs (#22 #4)
    if (static_cast<EngineMode>(mode_.load(std::memory_order_acquire)) == EngineMode::Verify10 &&
        verify10Active_.load(std::memory_order_acquire) &&
        GetRestartStage() == RestartStage::None &&
        curFrame_.load(std::memory_order_acquire) >= verify10TargetFrames_) {
        AdvanceVerify10Trial(mhMain);
    }

    // 3. Evaluate 0-overshoot Auto-Pause (or natural Play-End Continue / EndQuest) at Frame K / tape end BEFORE calling orig
    if (pendingAutoPause_) {
        pendingAutoPause_ = false;
        const EngineMode    prevMode   = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
        const bool          hadFfTgt   = hasFfTarget_.load(std::memory_order_acquire);
        const std::uint32_t curF       = curFrame_.load(std::memory_order_acquire);
        const bool          wasRec     = (prevMode == EngineMode::Recording);
        const bool          wasCatchup = rewindCatchupActive_;
        const bool          wantSplice = rewindSpliceAfter_;
        rewindCatchupActive_  = false;
        rewindSpliceAfter_    = false;
        rewind_.SetCatchupActive(false);

        const TasPlayEndMode endMode = GetPlayEndMode();
        const bool isNaturalFullPlayEnd =
            (prevMode == EngineMode::Playing) &&
            !wasCatchup &&
            !wantSplice &&
            !hadFfTgt &&
            (curF >= frames_.size()) &&
            (endMode != TasPlayEndMode::Pause);

        CancelCondStepInternal();
        hasActiveInjectFrame_.store(false, std::memory_order_release);
        hasFfTarget_.store(false, std::memory_order_release);

        if (isNaturalFullPlayEnd) {
            paused_.store(false, std::memory_order_release);
            pausedFromRecording_.store(false, std::memory_order_release);
            pausedFromPlaying_.store(false, std::memory_order_release);
            latchReleasePending_.store(false, std::memory_order_release);
            hasPrevPlaySnap_                 = false;
            autoRecWatcherInit_              = false;
            autoRecSuppressedUntilNextQuest_ = true;
            LogWwiseHealthOnMainThread(
                (endMode == TasPlayEndMode::EndQuest) ? "play-end-quest" : "play-end-continue");
            CancelRewindTransientOnMainThread();
            rewind_.ClearAll("play_end");
            RestoreAllEngineOverrides(mhMain);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Idle), std::memory_order_release);
            shmDirty_.store(true, std::memory_order_release);

            const bool zeroDesyncs =
                !refFingerprints_.empty() && !hasFirstDivergence_.load(std::memory_order_acquire);
            if (endMode == TasPlayEndMode::EndQuest) {
                bool           inQEnd = false;
                std::uint32_t  qidEnd = 0U;
                std::uintptr_t plEnd  = 0U;
                PollRestartWorldState(inQEnd, qidEnd, plEnd);
                const bool biqConn = betterInq_.EnsureConnected();
                BetterINQ_Status endBiSt{};
                const bool gotEndBiSt = biqConn && betterInq_.GetStatus(endBiSt);
                const bool questEnded = ReadQuestEndedStateSEH(exeBase_, exeEnd_, gotEndBiSt, endBiSt);
                if (inQEnd && !questEnded && plEnd != 0U && !CheckMultiplayerQuestNow(inQEnd)) {
                    MantleCleanupDiag mDiag{};
                    (void)ForceUnequipMantleBeforeRestartSEH(exeBase_, exeEnd_, plEnd,
                                                             /*allowNativeCall=*/true, &mDiag);
                }
                std::uint64_t reqId  = 0ULL;
                std::int32_t  apiErr = BETTERINQ_OK;
                const bool resetSent = biqConn && betterInq_.RequestResetOnly(&reqId, &apiErr);
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] Play-end (%s) @ F%u: released to IDLE, BetterINQ RequestResetOnly=%d (reqId=%llu, err=%s, questEnded=%d)",
                               PlayEndModeName(endMode), curF, resetSent ? 1 : 0,
                               static_cast<unsigned long long>(reqId),
                               BetterInqClient::ResultName(apiErr), questEnded ? 1 : 0);
                }
                if (host_ && host_->ChatPrintfAsync) {
                    if (resetSent) {
                        if (zeroDesyncs) {
                            host_->ChatPrintfAsync(
                                "[tas] Playback finished at Frame %u (0 desyncs vs %zu refFPs) -> ending quest.",
                                curF, refFingerprints_.size());
                        } else {
                            host_->ChatPrintfAsync("[tas] Playback finished at Frame %u -> ending quest.", curF);
                        }
                    } else {
                        host_->ChatPrintfAsync(
                            "[tas] Playback finished at Frame %u -> unfrozen (BetterINQ ResetOnly unavailable: %s).",
                            curF, biqConn ? BetterInqClient::ResultName(apiErr) : "not connected");
                    }
                }
            } else {
                if (host_ && host_->Log) {
                    host_->Log(selfId_, "[tas] Play-end (continue) @ F%u: released to live gameplay (IDLE).", curF);
                }
                if (host_ && host_->ChatPrintfAsync) {
                    if (zeroDesyncs) {
                        host_->ChatPrintfAsync(
                            "[tas] Playback finished at Frame %u (0 desyncs vs %zu refFPs) -> continuing live.",
                            curF, refFingerprints_.size());
                    } else {
                        host_->ChatPrintfAsync("[tas] Playback finished at Frame %u -> continuing live.", curF);
                    }
                }
            }
        } else {
            ApplyTurboState(mhMain, false);
            ApplyPauseRegisters(mhMain, true, 0);
            paused_.store(true, std::memory_order_release);
            pausedFromRecording_.store(wasRec, std::memory_order_release);
            pausedFromPlaying_.store(!wasRec && curF < frames_.size(), std::memory_order_release);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
            shmDirty_.store(true, std::memory_order_release);
            if (wantSplice) {
                (void)ExecuteTakeOverSpliceOnMainThread(mhMain, /*startPaused=*/true, 0U);
            } else {
                LogWwiseHealthOnMainThread(wasCatchup ? "rewind-catchup" : "auto-pause");
                if (host_ && host_->ChatPrintfAsync) {
                    if (wasCatchup) {
                        host_->ChatPrintfAsync("[tas] Rewound to Frame %u (paused).", curF);
                    } else if (!refFingerprints_.empty() && !hasFirstDivergence_.load(std::memory_order_acquire)) {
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
#if TAS_DEV_TOOLS
    const bool profOrig = prof_.enabled.load(std::memory_order_relaxed);
    if (profOrig) prof_.marks.origBegin = ProfNow();
    orig(mhMain);
    if (profOrig) prof_.marks.origEnd = ProfNow();
#else
    orig(mhMain);
#endif

    // 9. Post-orig: check whether this iteration is an active simulation tick (`+0x8F == 0`)
    const std::uint64_t curPostOrigQpc = ffMtCtrl_.NeedsAutoSample() ? GetQpcTicksNow() : 0ULL;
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
    if (activeSim && !shuttingDown_.load(std::memory_order_acquire)) {
        tas::capture::DispatchPreActiveTick(mhMain);
    }
    UpdateLiveSimFpsOnMainThread(activeSim);

    bool approachingStop = false;

    if (!activeSim) {
        hasActiveInjectFrame_.store(false, std::memory_order_release);
        if (isPausedNow) {
            SyncFreeCamMouseDiscardGateOnMainThread(curMode, false);
            // Prevent live mouse drift while paused (leave raw delta un-discarded when FreeCam owns live mouse)
            SuppressLiveMouseAndKbCamSEH(exeBase_, false, !freeCamAllowLiveMouseDelta_);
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

                const bool hasTgt = hasFfTarget_.load(std::memory_order_acquire);
                const std::uint32_t ffTgt = hasTgt ? ffTargetFrame_.load(std::memory_order_acquire) : 0U;
                if (nextF >= frames_.size() || (hasTgt && nextF >= ffTgt)) {
                    pendingAutoPause_ = true;
                    approachingStop   = true;
                } else if (nextF + 2U >= frames_.size() || (hasTgt && nextF + 2U >= ffTgt)) {
                    // Un-skip the final 2-3 frames of Turbo catch-up so both DX11 render parity buffers
                    // and TAA history/velocity buffers hold consecutive frames before Auto-Pause!
                    approachingStop = true;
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
    if (activeSim && exeBase_ != 0U) {
        // R1 (P1): Consume pending one-shot TAA3 reset strictly on the first active (non-paused)
        // tick before `sUnit::moveLine` so `sRender::endFrameAndPresent @ 0x142298345` cannot wipe
        // `sMhRender + 0x1FC` across paused frames before `uTemporalAAFilter3::move @ 0x142597A78` runs.
        (void)ConsumeActiveTaa3ResetSEH(exeBase_);
    }
    UpdateFfMtForTick(mhMain, activeSim, curMode, approachingStop, &completedAutoSample);
    if (ffMtCtrl_.NeedsAutoSample() &&
        activeSim &&
        (curMode == EngineMode::Recording || curMode == EngineMode::Playing) &&
        !turboActive_.load(std::memory_order_acquire) &&
        !paused_.load(std::memory_order_acquire) &&
        slowFactor_.load(std::memory_order_acquire) == 1U &&
        GetRestartStage() == RestartStage::None &&
        !isMultiplayerQuestLive_.load(std::memory_order_acquire) &&
        !approachingStop &&
        !pendingAutoPause_ &&
        curEnterQpc != 0ULL &&
        curPostOrigQpc != 0ULL) {
        ffMtAutoTiming_.prevEnterQpc     = curEnterQpc;
        ffMtAutoTiming_.prevPostOrigQpc  = curPostOrigQpc;
        ffMtAutoTiming_.renderMoveEndQpc = 0ULL;
        ffMtAutoTiming_.prevTargetFps    = activeFps;
        ffMtAutoTiming_.prevFrameArmed   = true;
        ffMtAutoTiming_.armRenderMark    = true;
    }
    FfMtTripDiag pendingTripDiag{};
    if (ffMtCtrl_.ConsumeTripDiagLogPending(pendingTripDiag) && host_ && host_->Log) {
        const std::string resolved = FormatFfMtTripDiag(pendingTripDiag, /*resolveNonExeModules=*/true);
        host_->Log(selfId_, "[tas] FF-MT tripwire stack (resolved): %s", resolved.c_str());
    }
}

// ============================================================================
//  Direct In-Process Rewind Playback State Capture / Restore & Hook #27
// ============================================================================

void TasEngine::CaptureRewindPlaybackState(TasRewindPlaybackState& out) const noexcept {
    std::memset(&out, 0, sizeof(out));
    out.magic      = kRewindPlaybackMagic;
    out.structSize = sizeof(TasRewindPlaybackState);

    out.curFrame        = curFrame_.load(std::memory_order_acquire);
    out.lastActiveFrame = lastActiveFrame_;
    out.recFpCount      = static_cast<std::uint32_t>(recFingerprints_.size());
    out.recSnapsCount   = static_cast<std::uint32_t>(recSnaps_.size());

    out.virtualSimFrames     = virtualSimFrames_;
    out.virtualBaseMs        = virtualBaseMs_;
    out.virtualBaseWallFrame = virtualBaseWallFrame_;
    out.virtualClockAnchored = virtualClockAnchored_ ? 1U : 0U;

    out.lastTickWasActiveSim = lastTickWasActiveSim_ ? 1U : 0U;
    out.lastTickWasRecording = lastTickWasRecording_ ? 1U : 0U;
    out.lastTickWasPlaying   = lastTickWasPlaying_ ? 1U : 0U;
    out.lastTickWasLatchStep = lastTickWasLatchStep_ ? 1U : 0U;
    out.inActiveSimTick      = inActiveSimTick_.load(std::memory_order_acquire) ? 1U : 0U;
    out.hasActiveInjectFrame = hasActiveInjectFrame_.load(std::memory_order_acquire) ? 1U : 0U;
    out.hasPrevPlaySnap      = hasPrevPlaySnap_ ? 1U : 0U;
    out.hasFirstDivergence   = hasFirstDivergence_.load(std::memory_order_acquire) ? 1U : 0U;
    out.latchReleasePending  = latchReleasePending_.load(std::memory_order_acquire) ? 1U : 0U;
    out.pausedFromRecording  = pausedFromRecording_.load(std::memory_order_acquire) ? 1U : 0U;
    out.pausedFromPlaying    = pausedFromPlaying_.load(std::memory_order_acquire) ? 1U : 0U;

    out.latchPrevPadOn    = latchPrevPadOn_;
    out.latchPrevHotbarOn = latchPrevHotbarOn_;
    out.splicedRecording  = splicedRecording_ ? 1U : 0U;

    out.simTickCounter      = simTickCounter_.load(std::memory_order_acquire);
    out.slowCadenceTick     = slowCadenceTick_;
    out.lastPadTick         = lastPadTick_;
    out.lastKbTick          = lastKbTick_;
    out.lastMouseTick       = lastMouseTick_;
    out.lastCmdTick         = lastCmdTick_;
    out.lastCamTick         = lastCamTick_;
    out.lastMainCmdCtrlTick = lastMainCmdCtrlTick_.load(std::memory_order_acquire);

    std::memcpy(out.padHoldSec, padHoldSec_, sizeof(padHoldSec_));
    std::memcpy(out.kbmHoldSec, kbmHoldSec_, sizeof(kbmHoldSec_));
    {
        std::lock_guard<std::mutex> lk(sweetspotMx_);
        out.sweetspotStats = sweetspotStats_;
    }

    out.activeInjectFrame = activeInjectFrame_;
    out.recTickFrame      = recTickFrame_;
    out.prevPlayFp        = prevPlayFp_;
    out.prevPlaySnap      = prevPlaySnap_;
    out.firstDivergence   = firstDivergence_;
}

void TasEngine::RestoreRewindPlaybackState(const TasRewindPlaybackState& st) noexcept {
    if (st.magic != kRewindPlaybackMagic || st.structSize != sizeof(TasRewindPlaybackState)) {
        return;
    }

    curFrame_.store(st.curFrame, std::memory_order_release);
    lastActiveFrame_ = st.lastActiveFrame;
    if (recFingerprints_.size() > st.recFpCount) {
        recFingerprints_.resize(st.recFpCount);
    }
    recFpCount_.store(static_cast<std::uint32_t>(recFingerprints_.size()), std::memory_order_release);
    if (recSnaps_.size() > st.recSnapsCount) {
        recSnaps_.resize(st.recSnapsCount);
    }

    virtualSimFrames_     = st.virtualSimFrames;
    virtualBaseMs_        = st.virtualBaseMs;
    virtualBaseWallFrame_ = st.virtualBaseWallFrame;
    virtualClockAnchored_ = (st.virtualClockAnchored != 0U);

    lastTickWasActiveSim_ = (st.lastTickWasActiveSim != 0U);
    lastTickWasRecording_ = (st.lastTickWasRecording != 0U);
    lastTickWasPlaying_   = (st.lastTickWasPlaying != 0U);
    lastTickWasLatchStep_ = (st.lastTickWasLatchStep != 0U);
    inActiveSimTick_.store(false, std::memory_order_release);
    hasActiveInjectFrame_.store(st.hasActiveInjectFrame != 0U, std::memory_order_release);
    hasPrevPlaySnap_      = (st.hasPrevPlaySnap != 0U);
    hasFirstDivergence_.store(st.hasFirstDivergence != 0U, std::memory_order_release);
    latchReleasePending_.store(st.latchReleasePending != 0U, std::memory_order_release);
    pausedFromRecording_.store(st.pausedFromRecording != 0U, std::memory_order_release);
    pausedFromPlaying_.store(st.pausedFromPlaying != 0U, std::memory_order_release);

    latchPrevPadOn_    = st.latchPrevPadOn;
    latchPrevHotbarOn_ = st.latchPrevHotbarOn;
    splicedRecording_  = (st.splicedRecording != 0U);

    simTickCounter_.store(st.simTickCounter, std::memory_order_release);
    slowCadenceTick_     = st.slowCadenceTick;
    lastPadTick_         = st.lastPadTick;
    lastKbTick_          = st.lastKbTick;
    lastMouseTick_       = st.lastMouseTick;
    lastCmdTick_         = st.lastCmdTick;
    lastCamTick_         = st.lastCamTick;
    lastSkippableCgPollTick_ = 0ULL;
    lastSkippableCgQuestId_  = 0U;
    lastSkippableCgPath_     = 0;
    lastSkippableCgInQuest_  = false;
    lastSkippableCgActive_   = false;
    preF0CgSkippableTicks_   = 0U;
    preF0CgCurTickIndex_     = 0U;
    preF0CgManualSkipped_    = false;
    preF0CgManualSkipDelayTicks_ = 0U;
    kbRestartSuppressSet_    = false;
    lastMainCmdCtrlTick_.store(st.lastMainCmdCtrlTick, std::memory_order_release);

    std::memcpy(padHoldSec_, st.padHoldSec, sizeof(padHoldSec_));
    std::memcpy(kbmHoldSec_, st.kbmHoldSec, sizeof(kbmHoldSec_));
    {
        std::lock_guard<std::mutex> lk(sweetspotMx_);
        sweetspotStats_ = st.sweetspotStats;
    }

    activeInjectFrame_ = st.activeInjectFrame;
    recTickFrame_      = st.recTickFrame;
    prevPlayFp_        = st.prevPlayFp;
    prevPlaySnap_      = st.prevPlaySnap;
    firstDivergence_   = st.firstDivergence;
    ResetPlayUlpDriftTrackers();
    shmDirty_.store(true, std::memory_order_release);
}

void __fastcall TasEngine::Hook_SMhMainMove(std::uintptr_t mhMain) {
    TasEngine& self = Instance();
    AtomicDetour& d = self.hooks_[addr::kHookSMhMainMove];
    AtomicDetour::ScopedCall callGuard(d);
    const auto orig = d.Original<SMhMainMoveFn>();
    if (!orig) return;

    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        self.initialized_.load(std::memory_order_acquire)) {
        self.OnSMhMainMovePre(mhMain);
    }
    orig(mhMain);
    if (!d.IsShuttingDown() &&
        !self.shuttingDown_.load(std::memory_order_acquire) &&
        self.initialized_.load(std::memory_order_acquire) &&
        self.inActiveSimTick_.load(std::memory_order_acquire)) {
        tas::capture::DispatchPostMainMove(mhMain);
        self.inActiveSimTick_.store(false, std::memory_order_release);
    }
}

void TasEngine::OnSMhMainMovePre(std::uintptr_t mhMain) noexcept {
    mhMainMoveTicks_.fetch_add(1ULL, std::memory_order_acq_rel);
    cachedMhMain_.store(mhMain, std::memory_order_release);
    inActiveSimTick_.store(false, std::memory_order_release);

    // Pillar D (S6): Drain queued IPC/CLI/Present-thread rewind config/edit/clear requests
    // strictly on the Game Simulation Main Thread (applies within 1 frame even while Paused!).
    rewind_.DrainPendingMainThreadOps();

    // Finalize the simulation frame that just finished BEFORE capturing/restoring any
    // keyframe or savestate so post-F{k-1} / pre-F{k} RAM is always tagged cleanly as F{k}
    // with `curFrame_ == frames_.size() == recFingerprints_.size() == k` (idempotent in
    // `OnMainUpdateTiming` via `if (!lastTickWasActiveSim_) return;`).
    CheckExternalBetterInqRestartDuringRecord(mhMain);
    FinalizePreviousActiveSimTick();

    const std::uint32_t mainTid = static_cast<std::uint32_t>(::GetCurrentThreadId());
    const std::uint32_t curF    = curFrame_.load(std::memory_order_acquire);

    // 1. Handle any pending RewindTo / SaveStateSlot / LoadStateSlot at 0%-started frame boundary
    if (pendingRewindOp_ != PendingRewindOp::None) {
        const PendingRewindOp op  = pendingRewindOp_;
        const std::uint32_t tgtF  = pendingRewindTargetFrame_;
        const std::uint32_t kfF   = pendingRewindKfFrame_;
        const std::uint32_t slot  = pendingRewindSlotIdx_;
        const bool wantSplice     = pendingRewindSplice_;
        char labelBuf[32]{};
        std::memcpy(labelBuf, pendingRewindLabel_, sizeof(labelBuf));
        const bool wasUnfrozen    = rewindUnfrozeForBoundary_;

        pendingRewindOp_          = PendingRewindOp::None;
        rewindUnfrozeForBoundary_ = false;

        std::string curTape;
        {
            std::lock_guard<std::mutex> lk(stateMx_);
            curTape = tapeName_;
        }

        if (op == PendingRewindOp::SaveSlot) {
            if (freeCamSimTainted_.load(std::memory_order_acquire)) {
                if (wasUnfrozen) {
                    ApplyPauseRegisters(mhMain, true, 0);
                }
                if (host_ && host_->ChatPrintfAsync) {
                    if (MhwRng_HostIsEnglish(host_)) {
                        host_->ChatPrintfAsync(
                            "[tas] Save State Slot %u blocked: active-play FreeCam view-only session (Rewind, LoadSlot, or Play -r first).",
                            slot + 1U);
                    } else {
                        host_->ChatPrintfAsync(
                            u8"[tas] 存档槽 %u 已拦截：播放中曾使用自由视角（仅观看，请先回溯、读档或重开回放）。",
                            slot + 1U);
                    }
                }
                PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
                return;
            }
            TasRewindPlaybackState pb{};
            CaptureRewindPlaybackState(pb);
            std::string err;
            const bool ok = rewind_.ExecuteSaveSlot(mhMain, mainTid, slot, curF, labelBuf, pb, &err);
            if (wasUnfrozen) {
                ApplyPauseRegisters(mhMain, true, 0);
            }
            if (host_ && host_->ChatPrintfAsync) {
                if (ok) {
                    host_->ChatPrintfAsync("[tas] Saved State Slot %u @ F%u.", slot + 1U, curF);
                } else {
                    host_->ChatPrintfAsync("[tas] Save State Slot %u failed: %s", slot + 1U, err.c_str());
                }
            }
            PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
            return;
        }

        TasRewindPlaybackState restoredPb{};
        std::uint32_t restoredFrame = kfF;
        std::string err;
        bool ok = false;
        bool memRestored = false;
        if (op == PendingRewindOp::RewindTo) {
            ok = rewind_.ExecuteRestoreToKeyframe(mhMain, mainTid, curF, tgtF, kfF,
                                                  curTape.c_str(), restoredPb, &err, &memRestored);
            restoredFrame = kfF;
        } else if (op == PendingRewindOp::LoadSlot) {
            ok = rewind_.ExecuteLoadSlot(mhMain, mainTid, curF, slot,
                                         curTape.c_str(), restoredPb, restoredFrame, &err, &memRestored);
        }

        if (!ok) {
            if (memRestored) {
                // Live sim RAM was already overwritten to T0, but Phase 8 external RNG sync failed!
                // Pause safely, sync playback cursor & request 1 clean render frame so live RAM
                // and TasEngine never split-brain!
                RestoreRewindPlaybackState(restoredPb);
                ResetFreeCamTransientOnMainThread(/*clearSimTaint=*/true, /*emitCameraCut=*/true);
                lastTickWasActiveSim_ = false;
                lastTickWasRecording_ = false;
                lastTickWasPlaying_   = false;
                lastTickWasLatchStep_ = false;
                renderSkipCtrl_.RequestPostRestoreRenderFrame();
                CancelCondStepInternal();
                CancelRewindTransientOnMainThread();
                ffMtCtrl_.ResetAutoTransient();
                ffMtAutoTiming_.Clear();
                hasFfTarget_.store(false, std::memory_order_release);
                pendingAutoPause_ = false;
                ApplyTurboState(mhMain, false);
                ApplyPauseRegisters(mhMain, true, 0);
                paused_.store(true, std::memory_order_release);
                const std::uint32_t curFNow = curFrame_.load(std::memory_order_acquire);
                const bool wasRecPaused =
                    (restoredPb.pausedFromRecording != 0U) && (curFNow >= frames_.size());
                pausedFromRecording_.store(wasRecPaused, std::memory_order_release);
                pausedFromPlaying_.store(!wasRecPaused && curFNow < frames_.size(),
                                         std::memory_order_release);
                mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] FATAL DESYNC: Rewind/LoadState RAM restored to F%u but external RNG sync failed (%s) -> paused safely.",
                               curFNow, err.empty() ? "unknown error" : err.c_str());
                }
            } else if (wasUnfrozen) {
                ApplyPauseRegisters(mhMain, true, 0);
            }
            if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] Rewind/LoadState failed%s: %s",
                                       memRestored ? " (RAM restored, paused for safety)" : "",
                                       err.empty() ? "unknown error" : err.c_str());
            }
            PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
            return;
        }

        // Restore TasEngine playback/recording cursor, virtual clock, timers, fingerprints.
        // Unconditionally clear prior-tick finalize flags so no stale recording/playing
        // finalize can ever fire against post-restore RAM or a truncated tape!
        RestoreRewindPlaybackState(restoredPb);
        ResetFreeCamTransientOnMainThread(/*clearSimTaint=*/true, /*emitCameraCut=*/true);
        lastTickWasActiveSim_ = false;
        lastTickWasRecording_ = false;
        lastTickWasPlaying_   = false;
        lastTickWasLatchStep_ = false;
        renderSkipCtrl_.RequestPostRestoreRenderFrame();
        CancelCondStepInternal();
        ffMtCtrl_.ResetAutoTransient();
        ffMtAutoTiming_.Clear();

        const std::uint32_t rawTarget   = (op == PendingRewindOp::LoadSlot) ? restoredFrame : tgtF;
        const std::uint32_t finalTarget = (op == PendingRewindOp::RewindTo && rawTarget > frames_.size())
                                              ? frames_.size()
                                              : rawTarget;
        if (restoredFrame >= finalTarget || (op == PendingRewindOp::LoadSlot && restoredFrame > frames_.size())) {
            // Exact keyframe or Slot Load -> immediate auto-pause (and optional splice).
            // Must populate pausedFromPlaying_ / pausedFromRecording_ (matching catch-up auto-pause)
            // so subsequent +1F/+10F StepFrames replays recorded tape inputs instead of stepping un-replayed!
            const std::uint32_t curFNow = curFrame_.load(std::memory_order_acquire);
            const bool wasRecPaused =
                (restoredPb.pausedFromRecording != 0U) && (curFNow >= frames_.size());
            rewindCatchupActive_ = false;
            rewindSpliceAfter_   = false;
            rewind_.SetCatchupActive(false);
            hasFfTarget_.store(false, std::memory_order_release);
            pendingAutoPause_ = false;
            ApplyTurboState(mhMain, false);
            ApplyPauseRegisters(mhMain, true, 0);
            paused_.store(true, std::memory_order_release);
            pausedFromRecording_.store(wasRecPaused && !wantSplice, std::memory_order_release);
            pausedFromPlaying_.store(!wasRecPaused && !wantSplice && curFNow < frames_.size(),
                                     std::memory_order_release);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Paused), std::memory_order_release);
            if (wantSplice) {
                if (!ExecuteTakeOverSpliceOnMainThread(mhMain, /*startPaused=*/true, 0U)) {
                    // Splice rejected -> restore consistent paused origin flags!
                    pausedFromRecording_.store(wasRecPaused, std::memory_order_release);
                    pausedFromPlaying_.store(!wasRecPaused && curFNow < frames_.size(),
                                             std::memory_order_release);
                }
            } else if (host_ && host_->ChatPrintfAsync) {
                host_->ChatPrintfAsync("[tas] %s @ F%u (%ums, paused).",
                                       (op == PendingRewindOp::LoadSlot) ? "Loaded State Slot" : "Rewound",
                                       curFNow, rewind_.LastRestoreMs());
            }
        } else {
            // Restore -> Short Turbo Tier-2 Catch-up -> Auto-Pause (+ optional splice)
            rewindCatchupActive_ = true;
            rewindSpliceAfter_   = wantSplice;
            rewind_.SetCatchupActive(true);
            paused_.store(false, std::memory_order_release);
            pausedFromRecording_.store(false, std::memory_order_release);
            pausedFromPlaying_.store(false, std::memory_order_release);
            pendingAutoPause_ = false;
            hasFfTarget_.store(true, std::memory_order_release);
            ffTargetFrame_.store(finalTarget, std::memory_order_release);
            mode_.store(static_cast<std::uint8_t>(EngineMode::Playing), std::memory_order_release);
            ApplyPauseRegisters(mhMain, false, 0);
            ApplyTurboState(mhMain, true);
        }

        PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
        return;
    }

    // 2. Periodic incremental keyframe capture during active Recording / Playing
    const EngineMode curMode = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if ((curMode == EngineMode::Recording || curMode == EngineMode::Playing) &&
        !paused_.load(std::memory_order_acquire) &&
        !verify10Active_.load(std::memory_order_acquire) &&
        GetRestartStage() == RestartStage::None) {
        if (rewindCatchupActive_) {
            rewind_.NotifyCatchupFrame(curF);
        } else if (!freeCamSimTainted_.load(std::memory_order_acquire)) {
            TasRewindPlaybackState pb{};
            CaptureRewindPlaybackState(pb);
            std::string curTape;
            {
                std::lock_guard<std::mutex> lk(stateMx_);
                curTape = tapeName_;
            }
            rewind_.OnActiveFramePre(mhMain, mainTid, curF,
                                     turboActive_.load(std::memory_order_acquire),
                                     curTape.c_str(), pb);
        }
    }
}


} // namespace tas
