#include "tas_engine_internal.h"
#include "tas_capture_service.h"

namespace tas {
using namespace engine_detail;

void TasEngine::ResetInputPlaybackTrackers() noexcept {
    std::memset(padHoldSec_, 0, sizeof(padHoldSec_));
    std::memset(kbmHoldSec_, 0, sizeof(kbmHoldSec_));
    latchPrevPadOn_    = 0U;
    latchPrevHotbarOn_ = 0U;
    latchReleasePending_.store(false, std::memory_order_release);
}

void TasEngine::BuildLatchFrame(TasFrame& outFrame) noexcept {
    TasLatchState l{};
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        l = latch_;
    }

    outFrame = TasFrame{};
    std::uint32_t padOn = (l.holdPadButtons | l.pulsePadButtons) & 0xFFFFU;
    float lx = l.hasStick ? ClampUnit(l.lx) : 0.0f;
    float ly = l.hasStick ? ClampUnit(l.ly) : 0.0f;
    float rx = l.hasStick ? ClampUnit(l.rx) : 0.0f;
    float ry = l.hasStick ? ClampUnit(l.ry) : 0.0f;
    float lt = l.hasStick ? Clamp01(l.lt) : 0.0f;
    float rt = l.hasStick ? Clamp01(l.rt) : 0.0f;

    if ((padOn & kPadBitLT) != 0U && lt < 0.5f) lt = 1.0f;
    if ((padOn & kPadBitRT) != 0U && rt < 0.5f) rt = 1.0f;
    if (lt > 0.25f) padOn |= kPadBitLT;
    if (rt > 0.25f) padOn |= kPadBitRT;

    constexpr float kDirThresh = 0.35f;
    if (ly >  kDirThresh) padOn |= 0x00010000U;
    if (lx >  kDirThresh) padOn |= 0x00020000U;
    if (ly < -kDirThresh) padOn |= 0x00040000U;
    if (lx < -kDirThresh) padOn |= 0x00080000U;
    if (ry >  kDirThresh) padOn |= 0x00100000U;
    if (rx >  kDirThresh) padOn |= 0x00200000U;
    if (ry < -kDirThresh) padOn |= 0x00400000U;
    if (rx < -kDirThresh) padOn |= 0x00800000U;

    const std::uint32_t padTrg = padOn & ~latchPrevPadOn_;
    const std::uint32_t padRel = (~padOn) & latchPrevPadOn_;
    latchPrevPadOn_ = padOn;

    const float lMag = StickMag(lx, ly);
    const float rMag = StickMag(rx, ry);
    for (int ch = 0; ch < 2; ++ch) {
        outFrame.pad[ch].on   = padOn;
        outFrame.pad[ch].trg  = padTrg;
        outFrame.pad[ch].rel  = padRel;
        outFrame.pad[ch].rep  = padTrg;
        outFrame.pad[ch].lx   = lx;
        outFrame.pad[ch].ly   = ly;
        outFrame.pad[ch].rx   = rx;
        outFrame.pad[ch].ry   = ry;
        outFrame.pad[ch].lMag = lMag;
        outFrame.pad[ch].rMag = rMag;
        outFrame.pad[ch].lt   = lt;
        outFrame.pad[ch].rt   = rt;
    }
    outFrame.flags = static_cast<std::uint8_t>(kTasFrameFlagHasPad0 | kTasFrameFlagHasPad1);

    if (l.hasCmdOverride) {
        outFrame.cmdButtons = l.cmdButtons & addr::kCmdCtrlButtonsMask;
        outFrame.cmdLx      = lx;
        outFrame.cmdLy      = ly;
        outFrame.cmdRx      = rx;
        outFrame.cmdRy      = ry;
        outFrame.flags     |= kTasFrameFlagHasCmdCtrl;
    }

    const std::uint16_t kbOn  = static_cast<std::uint16_t>((l.holdHotbar | l.pulseHotbar) & kHotbarAllMask);
    const std::uint16_t kbTrg = static_cast<std::uint16_t>(kbOn & ~latchPrevHotbarOn_);
    const std::uint16_t kbRel = static_cast<std::uint16_t>((~kbOn) & latchPrevHotbarOn_);
    latchPrevHotbarOn_ = kbOn;

    outFrame.kbmHotbarOn   = kbOn;
    outFrame.kbmHotbarTrig = kbTrg;
    outFrame.kbmHotbarRel  = kbRel;
    outFrame.kbmHotbarRep  = kbTrg;
    if ((kbOn | kbTrg | kbRel) != 0U) {
        outFrame.flags |= kTasFrameFlagHasKbm;
    }

    if (l.hasCam && std::isfinite(l.camPitch) && std::isfinite(l.camYaw)) {
        outFrame.camPitch       = l.camPitch;
        outFrame.camYaw         = l.camYaw;
        outFrame.hasCamOverride = 1U;
        outFrame.flags         |= kTasFrameFlagHasCam;
    }
}

void TasEngine::DisarmLatchPulsesAfterTick() noexcept {
    bool stillArmed = false;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        latch_.pulsePadButtons = 0U;
        latch_.pulseHotbar     = 0U;
        if (latch_.holdPadButtons == 0U && latch_.holdHotbar == 0U &&
            !latch_.hasStick && !latch_.hasCam && !latch_.hasCmdOverride) {
            latch_.armed = false;
        }
        stillArmed = latch_.armed;
    }
    // If a sole 1F pulse just fired and disarmed the latch, queue 1 trailing neutral release
    // tick so the next stepped frame injects exact falling edges (`mRel`/`kbmHotbarRel`) and
    // keeps unfocused `+0xE58/+0xE68` neutralized (#22 #3).
    if (!stillArmed && (latchPrevPadOn_ != 0U || latchPrevHotbarOn_ != 0U)) {
        latchReleasePending_.store(true, std::memory_order_release);
    }
}

// ============================================================================
//  Hook 0: `sMain::updateTiming` (`0x225F9F0`) — Master Simulation Heartbeat
// ============================================================================

void TasEngine::FinalizePreviousActiveSimTick() noexcept {
    if (!lastTickWasActiveSim_) return;
    lastTickWasActiveSim_ = false;

    if (lastTickWasLatchStep_) {
        DisarmLatchPulsesAfterTick();
        lastTickWasLatchStep_ = false;
    }

    const EngineMode curMode = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));

    if (lastTickWasRecording_) {
        lastTickWasRecording_ = false;
        (void)frames_.pushBack(recTickFrame_);
        const std::uint32_t newSz = frames_.size();
        frameCount_.store(newSz, std::memory_order_release);
        curFrame_.store(newSz, std::memory_order_release);
        tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
        if (splicedRecording_) {
            hasUnsavedEdits_.store(true, std::memory_order_release);
        } else {
            hasUnsavedRecording_.store(true, std::memory_order_release);
        }

        TasDesyncFingerprint fp{};
        TasTelemetrySnapshot snap{};
        std::uint16_t liveThkSeq  = 0U;
        std::uint16_t liveCritSeq = 0U;
        QueryLiveThkCritSeq(liveThkSeq, liveCritSeq);
        const bool gotSnap = CaptureFingerprintSEH(exeBase_, exeEnd_, lastActiveFrame_, liveThkSeq, liveCritSeq, fp, &snap, GetTargetFps());
        if (gotSnap) {
            try {
                recFingerprints_.push_back(fp);
                recFpCount_.store(static_cast<std::uint32_t>(recFingerprints_.size()), std::memory_order_release);
                if (recSnaps_.size() < 108000U) {
                    recSnaps_.push_back(snap);
                }
            } catch (...) {
            }
            if (condStepActive_.load(std::memory_order_acquire)) {
                EvaluateCondStepAfterTick(snap, curMode);
            }
            PublishShmOnMainThread(&snap, &fp, /*forcePublish=*/false);
        }
        return;
    }

    if (lastTickWasPlaying_) {
        lastTickWasPlaying_ = false;
        TasDesyncFingerprint fp{};
        TasTelemetrySnapshot snap{};
        std::uint16_t liveThkSeq  = 0U;
        std::uint16_t liveCritSeq = 0U;
        QueryLiveThkCritSeq(liveThkSeq, liveCritSeq);
        const bool gotFp = CaptureFingerprintSEH(exeBase_, exeEnd_, lastActiveFrame_, liveThkSeq, liveCritSeq, fp, &snap, GetTargetFps());
        TasAnimDiag curAnim{};
        const bool gotAnim = gotFp && ReadPlayerAnimDiagSEH(
            exeBase_, exeEnd_, curAnim,
            turboActive_.load(std::memory_order_acquire),
            static_cast<std::uint8_t>(ffMtCtrl_.Snapshot().maxEffThreads),
            f0DispState_, f0QuestTicks_, f0WaitTicks_);
        if (gotAnim) {
            curPlayAnimDiag_    = curAnim;
            hasCurPlayAnimDiag_ = true;
        }

        if (curMode == EngineMode::Verify10 &&
            verify10Active_.load(std::memory_order_acquire) &&
            GetRestartStage() == RestartStage::None && gotFp) {
            if (lastActiveFrame_ == 0U) {
                verify10CurAnchorA_     = fp;
                verify10CurAnchorASnap_ = snap;
                verify10CurHasAnchorA_  = true;
            }
            // Anchor B (Arena entry, #60 §3): Castle Schrade Camp Y~4537; dropping >4m in Y is
            // unambiguous arena landing (no <6000cm head-distance gate since arena spans 80-100m).
            if ((verify10ArenaFrame_ != 0xFFFFFFFFU && lastActiveFrame_ == verify10ArenaFrame_) ||
                (!verify10CurHasArena_ && verify10CurHasAnchorA_ &&
                 snap.hasFatalis && snap.hasPlayer &&
                 snap.plPos[1] < (verify10CurAnchorA_.plPos[1] - 400.0f))) {
                verify10CurArena_      = fp;
                verify10CurArenaSnap_  = snap;
                verify10CurHasArena_   = true;
                verify10CurArenaFrame_ = lastActiveFrame_;
            }
            try {
                verify10CurStream_.push_back(fp);
                if (verify10CurSnaps_.size() < 108000U) {
                    verify10CurSnaps_.push_back(snap);
                }
                if (verify10CurAnimDiags_.size() < 108000U) {
                    verify10CurAnimDiags_.push_back(curAnim);
                }
            } catch (...) {
            }

            // Step 1 (#219): During Trial 1 (trialIdx == 0), compare EVERY frame against loaded `<tape>.fp.bin`!
            if (verify10Trial_.load(std::memory_order_acquire) == 0U &&
                verify10RefFpCheckActive_ &&
                lastActiveFrame_ < refFingerprints_.size()) {
                TasFingerprintDiff refDiff{};
                if (CompareFingerprints(refFingerprints_[lastActiveFrame_], fp, refDiff)) {
                    ++verify10RefFpMatchedFrames_;
                } else if (!verify10RefFpDiffFound_) {
                    verify10RefFpDiffFound_      = true;
                    verify10RefFpFirstDiffFrame_ = lastActiveFrame_;
                    verify10RefFpStatus_         = RefFpStatus::Diff;
                    {
                        std::lock_guard<std::mutex> lk(stateMx_);
                        firstDivergence_ = refDiff;
                        hasFirstDivergence_.store(true, std::memory_order_release);
                    }
                    try {
                        char detBuf[512]{};
                        if (lastActiveFrame_ < refSnaps_.size()) {
                            char fBuf[256]{};
                            (void)FormatSnapshotFieldDiff(refSnaps_[lastActiveFrame_], snap, fBuf, sizeof(fBuf));
                            std::snprintf(detBuf, sizeof(detBuf), "F%u [%s] %s | fields: %s",
                                          lastActiveFrame_, DesyncCauseName(refDiff.cause),
                                          refDiff.message, fBuf);
                        } else {
                            std::snprintf(detBuf, sizeof(detBuf), "F%u [%s] %s",
                                          lastActiveFrame_, DesyncCauseName(refDiff.cause),
                                          refDiff.message);
                        }
                        verify10RefFpDetail_ = detBuf;
                    } catch (...) {
                    }
                    WriteDesyncLastFile(lastActiveFrame_, refDiff, fp, snap);
                    if (host_ && host_->Log) {
                        host_->Log(selfId_,
                                   "[tas] verify Trial 1 RefFp DIFF @ F%u (%s): %s (saved desync_last.txt; continuing verify)",
                                   lastActiveFrame_, DesyncCauseName(refDiff.cause), refDiff.message);
                    }
                    if (host_ && host_->ChatPrintfAsync) {
                        host_->ChatPrintfAsync(
                            "[tas] verify Trial 1 RefFp DIFF @ F%u (%s): %s (saved desync_last.txt; continuing)",
                            lastActiveFrame_, DesyncCauseName(refDiff.cause), refDiff.message);
                    }
                }
            }
            prevPlayFp_          = fp;
            prevPlaySnap_        = snap;
            hasPrevPlaySnap_     = true;
            prevPlayAnimDiag_    = curAnim;
            hasPrevPlayAnimDiag_ = gotAnim;
            PublishShmOnMainThread(&snap, &fp, /*forcePublish=*/false);
        } else if (gotFp) {
            try {
                recFingerprints_.push_back(fp);
                recFpCount_.store(static_cast<std::uint32_t>(recFingerprints_.size()), std::memory_order_release);
            } catch (...) {
            }
            if (!hasFirstDivergence_.load(std::memory_order_acquire) && lastActiveFrame_ < refFingerprints_.size()) {
                TasFingerprintDiff diff{};
                if (!CompareFingerprints(refFingerprints_[lastActiveFrame_], fp, diff)) {
                    const TasTelemetrySnapshot* expSnapPtr =
                        (lastActiveFrame_ < refSnaps_.size()) ? &refSnaps_[lastActiveFrame_] : nullptr;
                    if (curMode == EngineMode::Playing &&
                        playUlpTolerance_.load(std::memory_order_acquire) &&
                        IsBenignSubMmUlpDrift(diff, expSnapPtr, &snap)) {
                        if (ulpDriftCount_ == 0U) {
                            firstUlpDriftFrame_ = diff.frame;
                        }
                        ++ulpDriftCount_;
                        const float dpx = diff.actual.plPos[0] - diff.expected.plPos[0];
                        const float dpy = diff.actual.plPos[1] - diff.expected.plPos[1];
                        const float dpz = diff.actual.plPos[2] - diff.expected.plPos[2];
                        const float plD = std::sqrt(dpx * dpx + dpy * dpy + dpz * dpz);
                        if (std::isfinite(plD) && plD > maxUlpDriftPosCm_) {
                            maxUlpDriftPosCm_ = plD;
                        }
                        if (!ulpDriftLogged_) {
                            ulpDriftLogged_ = true;
                            if (host_ && host_->Log) {
                                host_->Log(selfId_,
                                           "[tas] Sub-mm float ULP drift @ F%u (%s): %s (actions/HP/RNG exact; continuing strict desync watch)",
                                           diff.frame, DesyncCauseName(diff.cause), diff.message);
                            }
                        }
                    } else {
                        {
                            std::lock_guard<std::mutex> lk(stateMx_);
                            firstDivergence_ = diff;
                            hasFirstDivergence_.store(true, std::memory_order_release);
                        }
                        WriteDesyncLastFile(lastActiveFrame_, diff, fp, snap);
                        if (host_ && host_->ChatPrintfAsync) {
                            host_->ChatPrintfAsync("[tas] DESYNC @ F%u (%s): %s (saved desync_last.txt)",
                                                   diff.frame, DesyncCauseName(diff.cause), diff.message);
                        }
                        if (host_ && host_->Log) {
                            char snapLine[512]{};
                            FormatSnapshotSummaryLine(snap, snapLine, sizeof(snapLine));
                            host_->Log(selfId_, "[tas] DESYNC @ F%u (%s): %s | %s",
                                       diff.frame, DesyncCauseName(diff.cause), diff.message, snapLine);
                        }
                    }
                }
            }
            prevPlayFp_          = fp;
            prevPlaySnap_        = snap;
            hasPrevPlaySnap_     = true;
            prevPlayAnimDiag_    = curAnim;
            hasPrevPlayAnimDiag_ = gotAnim;
            if (condStepActive_.load(std::memory_order_acquire)) {
                EvaluateCondStepAfterTick(snap, curMode);
            }
            PublishShmOnMainThread(&snap, &fp, /*forcePublish=*/false);
        }
        return;
    }

    // Standalone Paused/Latch stepping (neither Recording nor Playing): still evaluate CondStep & publish SHM!
    if (condStepActive_.load(std::memory_order_acquire) || curMode == EngineMode::Paused) {
        TasTelemetrySnapshot snap{};
        std::uint16_t liveThkSeq  = 0U;
        std::uint16_t liveCritSeq = 0U;
        QueryLiveThkCritSeq(liveThkSeq, liveCritSeq);
        const std::uint32_t fNow = curFrame_.load(std::memory_order_acquire);
        const bool gotSnap = CollectTelemetrySEH(exeBase_, exeEnd_, fNow, liveThkSeq, liveCritSeq, snap, GetTargetFps());
        if (condStepActive_.load(std::memory_order_acquire)) {
            EvaluateCondStepAfterTick(snap, curMode);
        }
        if (gotSnap) {
            PublishShmOnMainThread(&snap, nullptr, /*forcePublish=*/true);
        } else {
            PublishShmOnMainThread(nullptr, nullptr, /*forcePublish=*/true);
        }
    }
}


void TasEngine::UpdateLiveSimFpsOnMainThread(bool activeSim) noexcept {
    const std::uint64_t nowMs = ::GetTickCount64();
    if (activeSim) {
        ++simFpsWindowFrames_;
    }
    if (simFpsWindowStartMs_ == 0ULL || nowMs < simFpsWindowStartMs_) {
        simFpsWindowStartMs_ = nowMs;
        simFpsWindowFrames_  = activeSim ? 1U : 0U;
        return;
    }
    const std::uint64_t elapsedMs = nowMs - simFpsWindowStartMs_;
    if (elapsedMs >= 250ULL) {
        const float fps = static_cast<float>(
            (static_cast<double>(simFpsWindowFrames_) * 1000.0) / static_cast<double>(elapsedMs));
        liveSimFps_.store(fps, std::memory_order_release);
        simFpsWindowStartMs_ = nowMs;
        simFpsWindowFrames_  = 0U;
    }
}

void TasEngine::UpdateRenderSkipForTick(bool activeSim,
                                        EngineMode curMode,
                                        bool approachingStop) noexcept {
    RenderSkipTickInput in{};
    in.ffMode            = GetFfMode();
    in.turboActive       = turboActive_.load(std::memory_order_acquire);
    const bool isMpLive = isMultiplayerQuestLive_.load(std::memory_order_acquire);
    const RestartStage rstStage = GetRestartStage();
    in.modeAllowsSkip    = !isMpLive &&
                           ((curMode == EngineMode::Playing) ||
                            (curMode == EngineMode::Verify10 && rstStage == RestartStage::None &&
                             verify10Active_.load(std::memory_order_acquire)));
    in.isActiveSimTick   = activeSim;
    in.isPaused          = paused_.load(std::memory_order_acquire);
    in.pendingAutoPause  = pendingAutoPause_;
    in.approachingStop   = approachingStop;
    in.nowMs             = ::GetTickCount64();
    in.previewIntervalMs = GetFfPreviewMs();
    in.deferParityCommit = true;

    bool nativeLoading = false;
    (void)ReadNativeLoadingStateSEH(exeBase_, exeEnd_, nativeLoading);
    in.isRestartOrLoad = (rstStage != RestartStage::None) ||
                         restartInProgress_.load(std::memory_order_acquire) ||
                         nativeLoading;

    std::uint32_t drawBufParity = 0U;
    bool renderingBusy = false;
    (void)ReadRenderParityAndBusySEH(exeBase_, exeEnd_, drawBufParity, renderingBusy);
    in.drawBufParity = drawBufParity;
    in.renderingBusy = renderingBusy;

    const bool exitedActive = renderSkipCtrl_.OnMainTick(in);
    renderSkipActive_.store(renderSkipCtrl_.IsActive(), std::memory_order_release);
    if (exitedActive && exeBase_ != 0U && exeEnd_ > exeBase_ + 0x051C5000U) {
        // Pillar 2 Invariant 3 (#427): Reset GPU temporal history once on Turbo skip -> 1x/Pause exit
        // so stale gLuminanceBuffer / GI / SSLR / sVolumeRenderer history never causes glare spikes.
        ArmGpuTemporalHistoryResetsSEH(exeBase_);
    }
}

bool TasEngine::SyncFfMtTripwireObserverOnMainThread(bool wantRegistered) noexcept {
    // Lock-free fast path in steady state (Idle/MP/Record/1x OR steady Turbo FF):
    // a single atomic load with zero mutex traffic and zero host calls.
    const bool isReg = (ffMtRngObserverHandle_.load(std::memory_order_acquire) != kMhwRngInvalidHandle);
    if (wantRegistered == isReg) {
        return true;
    }

    std::lock_guard<std::mutex> lk(ffMtObserverMx_);
    const MhwRngHookHandle cur = ffMtRngObserverHandle_.load(std::memory_order_acquire);
    if (wantRegistered) {
        if (shuttingDown_.load(std::memory_order_acquire)) {
            return false;
        }
        if (cur != kMhwRngInvalidHandle) {
            return true;
        }
        const bool apiOk =
            (host_ != nullptr) &&
            (host_->structSize >= (offsetof(MhwRngHostApi, UnregisterGlobalObserver) + sizeof(host_->UnregisterGlobalObserver))) &&
            (host_->RegisterGlobalObserver != nullptr) &&
            (host_->UnregisterGlobalObserver != nullptr);
        if (!apiOk) {
            if (!ffMtObserverFailLogged_) {
                ffMtObserverFailLogged_ = true;
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] WARNING: FF-MT global RNG observer API unavailable — failing closed to serial (1T).");
                }
            }
            return false;
        }
        const MhwRngHookHandle h = host_->RegisterGlobalObserver(
            selfId_, /*rvaFilterOrZero=*/0U, /*sourceKindMask=*/0U,
            &TasEngine::OnGlobalRngObserver, this);
        if (h == kMhwRngInvalidHandle) {
            if (!ffMtObserverFailLogged_) {
                ffMtObserverFailLogged_ = true;
                if (host_ && host_->Log) {
                    host_->Log(selfId_,
                               "[tas] WARNING: FF-MT RegisterGlobalObserver returned invalid handle — failing closed to serial (1T).");
                }
            }
            return false;
        }
        ffMtRngObserverHandle_.store(h, std::memory_order_release);
        ffMtObserverFailLogged_ = false;
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] Armed on-demand FF-MT foreign-thread RNG tripwire observer (handle=%u)", h);
        }
        return true;
    }

    // Disarm / unregister immediately when FF-MT is inactive or shutting down.
    if (cur == kMhwRngInvalidHandle) {
        return true;
    }
    ffMtRngObserverHandle_.store(kMhwRngInvalidHandle, std::memory_order_release);
    if (host_ &&
        host_->structSize >= (offsetof(MhwRngHostApi, UnregisterGlobalObserver) + sizeof(host_->UnregisterGlobalObserver)) &&
        host_->UnregisterGlobalObserver != nullptr) {
        host_->UnregisterGlobalObserver(selfId_, cur);
    }
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] Disarmed on-demand FF-MT foreign-thread RNG tripwire observer (handle=%u)", cur);
    }
    return true;
}

void TasEngine::UpdateFfMtForTick(std::uintptr_t mhMain,
                                  bool activeSim,
                                  EngineMode curMode,
                                  bool approachingStop,
                                  const FfMtAutoSample* completedAutoSample) noexcept {
    FfMtTickInput in{};
    in.mode             = ffMtCtrl_.ConfigMode();
    in.mode1x           = ffMtCtrl_.Config1xMode();
    in.requestedThreads = ffMtCtrl_.RequestedThreads();
    in.turboActive      = turboActive_.load(std::memory_order_acquire);
    const bool isMpLive = isMultiplayerQuestLive_.load(std::memory_order_acquire);
    const RestartStage rstStage = GetRestartStage();
    const bool isRecOrPlay = (curMode == EngineMode::Recording || curMode == EngineMode::Playing);
    const bool isVerifyActive =
        (curMode == EngineMode::Verify10 && rstStage == RestartStage::None &&
         verify10Active_.load(std::memory_order_acquire));
    const bool pausedFromRecOrPlay =
        (curMode == EngineMode::Paused && !isMpLive &&
         (pausedFromRecording_.load(std::memory_order_acquire) ||
          pausedFromPlaying_.load(std::memory_order_acquire)));
    in.modeAllowsMt       = !isMpLive && (isRecOrPlay || isVerifyActive);
    in.allow1xForMode     = !isMpLive && isRecOrPlay;
    in.isSlowMo           = (slowFactor_.load(std::memory_order_acquire) > 1U);
    in.pausedSessionCanMt = pausedFromRecOrPlay;
    in.isActiveSimTick    = activeSim;
    in.isPaused           = paused_.load(std::memory_order_acquire);
    in.pendingAutoPause   = pendingAutoPause_;
    in.approachingStop    = approachingStop;
    in.tripwireTripped    = ffMtCtrl_.IsTripwireTripped();

    bool nativeLoading = false;
    (void)ReadNativeLoadingStateSEH(exeBase_, exeEnd_, nativeLoading);
    in.isRestartOrLoad = (rstStage != RestartStage::None) ||
                         restartInProgress_.load(std::memory_order_acquire) ||
                         nativeLoading;

    std::uint8_t  created     = 0U;
    std::uint32_t curThr      = 1U;
    std::uint32_t reqThr      = 1U;
    std::uint32_t liveWorkers = 0U;
    // Strictly cap `availableThreads` by `1 + liveSpawnedWorkers` read directly from
    // `sMain + 0x9E8F8 + i*0x48` (`i=1..31`, Win32 CreateThread HANDLE + slot metadata).
    // Never trust `+0xD0` (`reqThr`) over actual spawned worker threads — raising `+0xCC`
    // above `1 + liveWorkers` would spin-deadlock `sMain::executeJob @ 0x14225EAD1`!
    if (ReadMainThreadFieldsSEH(mhMain, created, curThr, reqThr) && created != 0U) {
        in.threadsCreated = true;
        if (CountLiveMainWorkersSEH(mhMain, liveWorkers) && liveWorkers >= 1U) {
            in.liveWorkers = liveWorkers;
            std::uint32_t poolCap = 1U + liveWorkers;
            if (poolCap > kFfMtMaxThreads) poolCap = kFfMtMaxThreads;
            std::uint32_t avail = poolCap;
            if (hasSavedActiveThreadNum_ && savedThreadNum_ >= kFfMtMinThreads && savedThreadNum_ < avail) {
                avail = savedThreadNum_;
            }
            in.availableThreads = avail;
        }
    }

    bool justAutoLatched = false;
    const bool autoSampleEligible =
        in.allow1xForMode &&
        !in.turboActive &&
        !in.isPaused &&
        !in.isSlowMo &&
        !in.isRestartOrLoad &&
        in.isActiveSimTick &&
        (in.mode == TasFfMtMode::Tier1a || in.mode == TasFfMtMode::Tier1b) &&
        in.mode1x == TasFfMt1xMode::Auto;
    if (autoSampleEligible) {
        if (completedAutoSample != nullptr && completedAutoSample->valid) {
            justAutoLatched = ffMtCtrl_.ObserveAutoSample(*completedAutoSample);
        }
    } else if (in.mode1x == TasFfMt1xMode::Auto && !ffMtCtrl_.IsAutoLatched()) {
        if (in.isPaused || in.isSlowMo || in.turboActive || in.isRestartOrLoad || !in.isActiveSimTick) {
            ffMtCtrl_.ResetAutoTransient();
        }
    }

    // Arm the MIRA global RNG observer strictly on demand BEFORE activating FF-MT,
    // holding it steady across Pause/Step/SlowMo inside an active MT session and
    // disarming immediately on Stop/Idle/Load/ModeOff/Tripwire/Turbo-exit.
    // Fail closed (`in.observerArmed = false`) if registration fails so MT NEVER runs unguarded!
    in.observerArmed = true;
    const bool obsCurArmed = IsFfMtObserverRegistered();
    if (ffMtCtrl_.WouldActivate(in)) {
        in.observerArmed = SyncFfMtTripwireObserverOnMainThread(true);
    } else if (!ffMtCtrl_.ShouldKeepObserverArmed(in, obsCurArmed)) {
        (void)SyncFfMtTripwireObserverOnMainThread(false);
    }

    const bool active = ffMtCtrl_.EvaluateTick(in);
    if (justAutoLatched) {
        shmDirty_.store(true, std::memory_order_release);
        const FfMtStatusSnapshot snap = ffMtCtrl_.Snapshot();
        const double metricMs = snap.autoState.triggerUsedCpu
            ? snap.autoState.triggerCpuMs
            : snap.autoState.triggerTotalMs;
        const char* metricName = snap.autoState.triggerUsedCpu ? "cpu" : "frame";
        if (active) {
            if (host_ && host_->Log) {
                host_->Log(selfId_,
                           "[tas] 1x Scoped-MT auto-engaged (%s, %uT, %s=%.1fms / %.1fms budget, F%u)",
                           ModeName(curMode),
                           static_cast<unsigned>(snap.effectiveThreads),
                           metricName,
                           metricMs,
                           snap.autoState.triggerBudgetMs,
                           snap.autoState.triggerFrame);
            }
            if (host_ && host_->ChatPrintfAsync) {
                const bool en = MhwRng_HostIsEnglish(host_);
                host_->ChatPrintfAsync(
                    en ? "[tas] 1x MT auto-engaged (%s=%.1fms / %.1fms budget, %uT, %s)."
                       : u8"[tas] 1x 多线程已自动开启 (%s=%.1fms / %.1fms 预算, %u线程, %s)。",
                    metricName,
                    metricMs,
                    snap.autoState.triggerBudgetMs,
                    static_cast<unsigned>(snap.effectiveThreads),
                    ModeName(curMode));
            }
        } else if (host_ && host_->Log) {
            host_->Log(selfId_,
                       "[tas] 1x Scoped-MT auto-latch armed (%s=%.1fms / %.1fms), waiting for gate (%s)",
                       metricName,
                       metricMs,
                       snap.autoState.triggerBudgetMs,
                       FfMtBlockReasonName(snap.gateBlockedReason));
        }
    }
#if TAS_DEV_TOOLS
    if (prof_.enabled.load(std::memory_order_relaxed)) {
        if (active) {
            const std::uint32_t eff = ffMtCtrl_.EffectiveThreads();
            std::uint32_t prevMax = prof_.ffMtWindowMaxEff.load(std::memory_order_relaxed);
            while (eff > prevMax &&
                   !prof_.ffMtWindowMaxEff.compare_exchange_weak(prevMax, eff, std::memory_order_acq_rel, std::memory_order_relaxed)) {
            }
            if (in.turboActive) {
                prof_.ffMtWindowTurboBlocked.store(static_cast<std::uint8_t>(FfMtBlockReason::None), std::memory_order_release);
            }
        } else if (in.turboActive) {
            if ((!in.approachingStop && !in.pendingAutoPause) ||
                prof_.ffMtWindowMaxEff.load(std::memory_order_acquire) < kFfMtMinThreads) {
                prof_.ffMtWindowTurboBlocked.store(
                    static_cast<std::uint8_t>(ffMtCtrl_.GateBlockedReason()), std::memory_order_release);
            }
        }
    }
#else
    (void)active;
#endif
}

// ============================================================================
//  Hooks 2, 3, 4, 5: Input & Camera Pipeline
// ============================================================================

bool TasEngine::IsAutoSkipCgEffective() const noexcept {
    return autoSkipCg_.load(std::memory_order_acquire)
#if TAS_DEV_TOOLS
        || autoVerifyAutoSkipCgOverride_
#endif
        ;
}

TasEngine::PreFrame0CgPolicy TasEngine::ResolvePreFrame0CgPolicy(EngineMode curMode) const noexcept {
    PreFrame0CgPolicy pol{};
    const bool inRestart =
        (curMode == EngineMode::Restarting) ||
        (curMode == EngineMode::Verify10 && GetRestartStage() != RestartStage::None);
    if (inRestart && restartUseTapeCgPolicy_) {
        // Replay / Verify10 / Restart-F0(with tape): honor the tape's recorded CG skip policy
        // (`cgAutoSkip` + `cgSkipDelayTicks`) regardless of live `auto_skip_cg` UI setting,
        // and block live manual skip so pre-F0 HUD fade-in phase never drifts (#desync F32).
        pol.autoSkip        = restartTapeCgAutoSkip_;
        pol.delayTicks      = restartTapeCgSkipDelayTicks_;
        pol.allowManualSkip = false;
        return pol;
    }
    if (inRestart && GetPostRestartAction() == PostRestartAction::AutoVerifyWarmup) {
        pol.autoSkip = true;
#if TAS_DEV_TOOLS
        pol.delayTicks = autoVerifyAutoSkipCgOverride_
                           ? 0U
                           : autoSkipCgDelayTicks_.load(std::memory_order_acquire);
#else
        pol.delayTicks = autoSkipCgDelayTicks_.load(std::memory_order_acquire);
#endif
        pol.allowManualSkip = false;
        return pol;
    }
    pol.autoSkip        = IsAutoSkipCgEffective();
    pol.delayTicks      = autoSkipCgDelayTicks_.load(std::memory_order_acquire);
    pol.allowManualSkip = inRestart && !pol.autoSkip;
    return pol;
}

bool TasEngine::PollPreFrame0SkippableCgOnMainThread(std::uint64_t tick,
                                                     char& outCgPath,
                                                     std::uint32_t& outQuestId,
                                                     bool& outInQuest) noexcept {
    if (tick != 0ULL && tick == lastSkippableCgPollTick_) {
        outCgPath  = lastSkippableCgPath_;
        outQuestId = lastSkippableCgQuestId_;
        outInQuest = lastSkippableCgInQuest_;
        return lastSkippableCgActive_;
    }

    bool           inQuest = false;
    std::uint32_t  questId = 0U;
    std::uintptr_t curPl   = 0U;
    PollRestartWorldState(inQuest, questId, curPl);

    char cgPath             = 0;
    bool skippable          = false;
    bool playerControllable = false;
    if (inQuest) {
        const std::uintptr_t cmdCtrl = cachedMainCmdCtrl_.load(std::memory_order_acquire);
        const bool cmdTickFresh = (cmdCtrl != 0U) &&
                                  (tick - lastMainCmdCtrlTick_.load(std::memory_order_acquire) <= 2ULL);
        playerControllable =
            (curPl != 0U) && cmdTickFresh && CheckPlayerControllableSEH(exeBase_, exeEnd_, curPl, cmdCtrl);
        if (!playerControllable) {
            skippable = CheckSkippableQuestCutsceneSEH(
                exeBase_, exeEnd_, cachedMhMain_.load(std::memory_order_acquire), cgPath);
        }
    }

    if (!inQuest || (lastSkippableCgQuestId_ != 0U && questId != 0U && questId != lastSkippableCgQuestId_)) {
        preF0CgSkippableTicks_       = 0U;
        preF0CgCurTickIndex_         = 0U;
        preF0CgManualSkipped_        = false;
        preF0CgManualSkipDelayTicks_ = 0U;
    } else if (playerControllable && !restartInProgress_.load(std::memory_order_acquire)) {
        preF0CgSkippableTicks_ = 0U;
        preF0CgCurTickIndex_   = 0U;
    }

    if (inQuest && skippable) {
        preF0CgCurTickIndex_ = preF0CgSkippableTicks_;
        ++preF0CgSkippableTicks_;
    }

    lastSkippableCgPollTick_ = tick;
    lastSkippableCgQuestId_  = questId;
    lastSkippableCgInQuest_  = inQuest;
    lastSkippableCgActive_   = skippable;
    lastSkippableCgPath_     = skippable ? cgPath : 0;

    outCgPath  = lastSkippableCgPath_;
    outQuestId = questId;
    outInQuest = inQuest;
    return skippable;
}

void TasEngine::OnSMhPadMove(std::uintptr_t sMhPad) noexcept {
    const auto orig = hooks_[addr::kHookPadMove].Original<SMhPadMoveFn>();
    if (!orig) return;

    const EngineMode curMode = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    const bool preserveActiveDev =
        (curMode != EngineMode::Idle) &&
        !(curMode == EngineMode::Recording && !paused_.load(std::memory_order_acquire));
    std::uint8_t prePadActiveDev = 0U;
    const bool hadPrePadActiveDev =
        preserveActiveDev && ReadKbActiveDeviceSEH(exeBase_, exeEnd_, prePadActiveDev);
    if (curMode != EngineMode::Idle) {
        const bool silenceRumble =
            (curMode != EngineMode::Recording) ||
            paused_.load(std::memory_order_acquire) ||
            turboActive_.load(std::memory_order_acquire) ||
            (slowFactor_.load(std::memory_order_acquire) > 1U);
        if (silenceRumble) {
            // PRE-orig: native sPad::moveVib kill-switch (+0x1CA/+0x4A2/+0x77A/+0xA52 = 1) +
            // zero mPrevWallMs (+0xB98) so motors flush cleanly to XInputSetState(0, 0) (#96/#97).
            (void)StopPadVibrationSEH(sMhPad, true);
        } else {
            // Unpaused 1x Recording: guard against negative mDeltaMs while keeping live human rumble.
            ClampPadPrevWallMsSEH(sMhPad, cachedMhMain_.load(std::memory_order_acquire));
        }
    }

    orig(sMhPad);

    const bool padOverlayLocked = IsPadOverlayLockedSEH(sMhPad);
    if (hadPrePadActiveDev) {
        (void)WriteKbActiveDeviceSEH(exeBase_, exeEnd_, prePadActiveDev);
    }

    // Strip MIRA `~` console / Steam Overlay / Alt-Tab `0xFFFFFFFF` pad lockout IMMEDIATELY post-orig
    // and BEFORE `!inActiveSimTick_` so it NEVER poisons next tick's `+0xE78/+0xE88` during WaitingControl,
    // Playing, Verify10, Paused, or Slow-Mo idle ticks (while preserving single-bit game/cutscene locks and
    // leaving Idle / Recording / Restarting(Record) untouched so `~` console still mutes live input while typing) (#199/#200/#207).
    const bool clearOverlayLockout =
        (curMode == EngineMode::Playing) ||
        (curMode == EngineMode::Verify10) ||
        (curMode == EngineMode::Paused) ||
        (curMode == EngineMode::Restarting && GetPostRestartAction() != PostRestartAction::Record);
    if (clearOverlayLockout) {
        ClearUnfocusedPadLockoutSEH(sMhPad);
    }

    SyncFreeCamMouseDiscardGateOnMainThread(curMode, padOverlayLocked);
    const bool fcEligible = IsFreeCamCaptureEligible(curMode);
    const bool fcUiOwned  = !fcEligible || DoesUiOwnFreeCamInput(padOverlayLocked);
    freeCamLastPadUiOwned_ = fcUiOwned;
    if (curMode != EngineMode::Idle) {
        float physRx = 0.0f;
        float physRy = 0.0f;
        bool  physR3 = false;
        if (ReadMergedPadRightStickAndR3SEH(sMhPad, physRx, physRy, physR3)) {
            freeCam_.OnPhysicalPadSample(physRx, physRy, physR3, fcUiOwned);
        }
    }

    if (!inActiveSimTick_.load(std::memory_order_acquire)) {
        if (curMode == EngineMode::Idle) {
            TasPadChannel liveCh[2]{};
            if (CapturePadChannelsSEH(sMhPad, liveCh)) {
                lastLivePad0_ = liveCh[0];
            }
        } else if (fcEligible && !fcUiOwned) {
            StripPadRightStickAndR3SEH(sMhPad);
        }
        return;
    }
    const std::uint64_t tick = simTickCounter_.load(std::memory_order_relaxed);
    if (tick == lastPadTick_) return;
    lastPadTick_ = tick;

    if (hasActiveInjectFrame_.load(std::memory_order_acquire)) {
        InjectPadChannelsSEH(exeBase_, exeEnd_, sMhPad, activeInjectFrame_, padHoldSec_,
                             ComputeFixedDtSec(GetTargetFps()), !freeCamAllowLiveMouseDelta_);
        lastLivePad0_ = activeInjectFrame_.pad[0];
        return;
    }

    if (lastTickWasRecording_) {
        if (CapturePadChannelsSEH(sMhPad, recTickFrame_.pad)) {
            recTickFrame_.flags |= static_cast<std::uint8_t>(kTasFrameFlagHasPad0 | kTasFrameFlagHasPad1);
            lastLivePad0_ = recTickFrame_.pad[0];
        }
        return;
    }

    if (fcEligible && !fcUiOwned) {
        StripPadRightStickAndR3SEH(sMhPad);
    }

    if (curMode == EngineMode::Idle) {
        TasPadChannel liveCh[2]{};
        if (CapturePadChannelsSEH(sMhPad, liveCh)) {
            lastLivePad0_ = liveCh[0];
        }
    }

    const bool blockRestart  = ShouldBlockLiveInputDuringRestart(curMode);
    const bool allowSkipMode = (curMode == EngineMode::Idle) ||
                               (curMode == EngineMode::Restarting) ||
                               (curMode == EngineMode::Verify10 && GetRestartStage() != RestartStage::None);
    const PreFrame0CgPolicy cgPol = ResolvePreFrame0CgPolicy(curMode);

    char          cgPath      = 0;
    std::uint32_t questId     = 0U;
    bool          inQuest     = false;
    bool          skippableCg = false;
    if ((blockRestart && cgPol.allowManualSkip) || (allowSkipMode && cgPol.autoSkip)) {
        skippableCg = PollPreFrame0SkippableCgOnMainThread(tick, cgPath, questId, inQuest);
    }

    // Leak #1 (#144/#145): wipe live physical pad during pre-Frame-0 Play/Record/Pause/Verify restarts
    // STRICTLY BEFORE QoL 1 CG auto-skip so opening-CG pulse in cPad[1] is preserved!
    // When manual CG skip is active (`cgPol.allowManualSkip` — non-replay restart with `auto_skip_cg == OFF`)
    // AND strictly inside a skippable opening quest CG (`skippableCg == true`), preserve ONLY live
    // `actionSkipMask` (`on`/`trig`) in `cPad[1]` so the user can manually skip the CG while keeping all
    // sticks/triggers/gameplay buttons zeroed (and re-blocking 100% the instant `skipReq != 0` or fade-in begins!).
    if (blockRestart) {
        if (cgPol.allowManualSkip && skippableCg) {
            bool padSkipTriggered = false;
            ZeroAllPadChannelsPreservingCgSkipSEH(sMhPad, &padSkipTriggered);
            if (padSkipTriggered && !preF0CgManualSkipped_) {
                preF0CgManualSkipped_        = true;
                preF0CgManualSkipDelayTicks_ = preF0CgCurTickIndex_;
            }
        } else {
            ZeroAllPadChannelsSEH(sMhPad);
        }
    }

    // QoL 1 (#137/#138): Auto-Skip Opening Quest Cutscenes (`sEventDemo` Path A / Path B)
    // Strictly pre-Frame-0 (`inQuest && !playerControllable`), honors optional `cgPol.delayTicks`,
    // and NEVER fires during active post-F0 tape play/record/pause!
    if (allowSkipMode && cgPol.autoSkip) {
        if (!inQuest || !skippableCg) {
            lastAutoSkipLogPath_ = 0;
        } else if (preF0CgCurTickIndex_ >= cgPol.delayTicks) {
            const bool cooldownOk = (lastAutoSkipPulseTick_ == 0ULL) ||
                                    (tick < lastAutoSkipPulseTick_) ||
                                    ((tick - lastAutoSkipPulseTick_) >= 10ULL);
            if (cooldownOk) {
                std::uint32_t skipMask = 0U;
                if (PulseCutsceneSkipButtonSEH(sMhPad, skipMask)) {
                    lastAutoSkipPulseTick_ = tick;
                    if (lastAutoSkipLogPath_ != cgPath || lastAutoSkipLogQuest_ != questId) {
                        lastAutoSkipLogPath_  = cgPath;
                        lastAutoSkipLogQuest_ = questId;
                        if (host_ && host_->Log) {
                            host_->Log(selfId_,
                                       "[tas] Auto-skipped opening quest CG (path=%c, mask=0x%X, Q%u, delay=%uT)",
                                       cgPath, skipMask, questId, preF0CgCurTickIndex_);
                        }
                    }
                }
            }
        }
    }
}

void TasEngine::OnSMhKeyboardMove(std::uintptr_t sMhKb) noexcept {
    const auto orig = hooks_[addr::kHookKeyboardMove].Original<SMhKeyboardMoveFn>();
    if (!orig) return;

    const bool activeTick = inActiveSimTick_.load(std::memory_order_acquire);
    const bool injecting  = activeTick && hasActiveInjectFrame_.load(std::memory_order_acquire);
    const EngineMode curMode = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    const bool blockRestart  = activeTick && !injecting && ShouldBlockLiveInputDuringRestart(curMode);
    const std::uint64_t tick = activeTick ? simTickCounter_.load(std::memory_order_relaxed) : 0ULL;

    bool allowManualKbCgSkip = false;
    char manualCgPath        = 0;
    if (blockRestart) {
        const PreFrame0CgPolicy cgPol = ResolvePreFrame0CgPolicy(curMode);
        if (cgPol.allowManualSkip) {
            std::uint32_t questId = 0U;
            bool          inQuest = false;
            allowManualKbCgSkip = PollPreFrame0SkippableCgOnMainThread(tick, manualCgPath, questId, inQuest);
        }
    }

    std::uint8_t savedActiveDevice = 0U;
    bool         hasSavedActiveDev = false;

    // PRE-orig during playback/latch OR pre-Frame-0 Play/Record/Pause/Verify restarts (#17 §2.D, #144/#145):
    // suppress live physical keyboard cleanly (`sKeyboard::move` still runs for MIRA `~` console!).
    // When manual CG skip is active (`allowManualKbCgSkip == true`),
    // let `orig(sMhKb)` decode live keybinds and then filter post-orig to ONLY `sEventDemo`'s skip action bits
    // (`action 0x15` for Path A; `action 0x15 | 1` for Path B in `sMhKeyboard+0x13E0/+0x13F0`), keeping all
    // movement/combat/UI/camera keys and `activeDevice` strictly suppressed!
    if (injecting || (blockRestart && !allowManualKbCgSkip)) {
        SetKeyboardSuppressPreOrigSEH(sMhKb);
        kbRestartSuppressSet_ = true;
    } else {
        if (kbRestartSuppressSet_) {
            ClearKeyboardSuppressPreOrigSEH(sMhKb);
            kbRestartSuppressSet_ = false;
        }
        if (allowManualKbCgSkip) {
            hasSavedActiveDev = ReadKbActiveDevicePtrSEH(sMhKb, savedActiveDevice);
        }
    }

    orig(sMhKb);

    if (allowManualKbCgSkip) {
        bool kbSkipTriggered = false;
        FilterKeyboardForManualCgSkipPostOrigSEH(sMhKb, manualCgPath, hasSavedActiveDev, savedActiveDevice,
                                                 &kbSkipTriggered);
        if (kbSkipTriggered && !preF0CgManualSkipped_) {
            preF0CgManualSkipped_        = true;
            preF0CgManualSkipDelayTicks_ = preF0CgCurTickIndex_;
        }
    }

    if (!activeTick) return;
    if (tick == lastKbTick_) return;
    lastKbTick_ = tick;

    // POST-orig: inject full 102-action PL + 64-bit UI + F1..F4/1..8 + activeDevice
    // (survives unfocused window AND never clobbered by +0x2C24!)
    if (injecting) {
        InjectKeyboardFullSEH(exeBase_, exeEnd_, sMhKb, activeInjectFrame_, kbmHoldSec_,
                              ComputeFixedDtSec(GetTargetFps()), !freeCamAllowLiveMouseDelta_);
        return;
    }

    if (lastTickWasRecording_) {
        CaptureKeyboardFullSEH(sMhKb, recTickFrame_);
    }
}

void TasEngine::OnPlCmdCtrlUpdate(std::uintptr_t cmdCtrl) noexcept {
    const auto orig = hooks_[addr::kHookPlCmdCtrlUpdate].Original<PlCmdCtrlUpdateFn>();
    if (!orig) return;

    std::uintptr_t owner = 0U;
    const bool isMainPlayer = CheckIsMainPlayerCmdCtrlSEH(cmdCtrl, owner);
    if (isMainPlayer) {
        cachedMainCmdCtrl_.store(cmdCtrl, std::memory_order_release);
        const std::uint64_t tick = simTickCounter_.load(std::memory_order_relaxed);
        lastMainCmdCtrlTick_.store(tick, std::memory_order_release);

        if (inActiveSimTick_.load(std::memory_order_acquire) && tick != lastCmdTick_) {
            lastCmdTick_ = tick;
            if (hasActiveInjectFrame_.load(std::memory_order_acquire)) {
                // PRE-orig: zero mouse deltas & full-overwrite +0x18 / +0x20..+0x2C (#9 #2)
                InjectCmdCtrlPreOrigSEH(cmdCtrl, owner, activeInjectFrame_);
            } else if (lastTickWasRecording_) {
                CaptureCmdCtrlSEH(cmdCtrl, recTickFrame_);
            }
        }
    }

    orig(cmdCtrl);
    if (isMainPlayer && !shuttingDown_.load(std::memory_order_acquire) &&
        (!paused_.load(std::memory_order_acquire) || inActiveSimTick_.load(std::memory_order_acquire))) {
        tas::capture::DispatchPostCmdCtrl(cmdCtrl);
    }
}

void TasEngine::OnCameraMove(std::uintptr_t camUnit) noexcept {
    const auto orig = hooks_[addr::kHookCameraMove].Original<CameraMoveFn>();
    if (!orig) return;

    cachedActiveCam_.store(camUnit, std::memory_order_release);

    const bool activeTick = inActiveSimTick_.load(std::memory_order_acquire);
    const std::uint64_t tick = simTickCounter_.load(std::memory_order_relaxed);
    if (!activeTick || tick == lastCamTick_) {
        orig(camUnit);
        return;
    }
    lastCamTick_ = tick;

    if (hasActiveInjectFrame_.load(std::memory_order_acquire)) {
        // PRE-orig: zero cam deltas, disable auto-terrain pitch, write native force-sync (+0xA08/+A0C/+A10=1)
        ApplyCameraPreOrigSEH(exeBase_, camUnit, activeInjectFrame_);
        orig(camUnit);
        return;
    }

    orig(camUnit);

    if (lastTickWasRecording_) {
        CaptureCameraPostOrigSEH(camUnit, recTickFrame_);
    }
}

void TasEngine::OnSMhMouseMove(std::uintptr_t sMhMouse) noexcept {
    const EngineMode curMode = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    const bool fcEligible = IsFreeCamCaptureEligible(curMode);
    const bool fcUiOwned  = !fcEligible || freeCamLastPadUiOwned_ || DoesUiOwnFreeCamInput(false);
    if (fcEligible) {
        std::int32_t rawDx    = 0;
        std::int32_t rawDy    = 0;
        std::int32_t rawWheel = 0;
        if (ReadRawMouseDeltasSEH(sMhMouse, rawDx, rawDy, rawWheel)) {
            freeCam_.OnPhysicalMouseSample(rawDx, rawDy, rawWheel, fcUiOwned);
        }
    }

    if (!inActiveSimTick_.load(std::memory_order_acquire)) {
        if (curMode != EngineMode::Idle && fcEligible) {
            NeutralizeIdleMouseDeltasSEH(sMhMouse);
        }
        return;
    }
    const std::uint64_t tick = simTickCounter_.load(std::memory_order_relaxed);
    if (tick == lastMouseTick_) {
        if (hasActiveInjectFrame_.load(std::memory_order_acquire)) {
            InjectMouseStateSEH(exeBase_, exeEnd_, sMhMouse, activeInjectFrame_, !freeCamAllowLiveMouseDelta_);
        } else if (fcEligible) {
            NeutralizeIdleMouseDeltasSEH(sMhMouse);
        }
        return;
    }
    lastMouseTick_ = tick;

    if (hasActiveInjectFrame_.load(std::memory_order_acquire)) {
        InjectMouseStateSEH(exeBase_, exeEnd_, sMhMouse, activeInjectFrame_, !freeCamAllowLiveMouseDelta_);
        return;
    }

    if (ShouldBlockLiveInputDuringRestart(curMode)) {
        ZeroMouseForRestartBlockSEH(exeBase_, sMhMouse);
        return;
    }

    if (lastTickWasRecording_) {
        CaptureMouseStateSEH(sMhMouse, recTickFrame_);
        return;
    }

    if (fcEligible) {
        NeutralizeIdleMouseDeltasSEH(sMhMouse);
    }
}

// ============================================================================
//  Public CLI Control API
// ============================================================================


} // namespace tas
