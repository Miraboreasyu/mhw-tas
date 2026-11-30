#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

#if TAS_DEV_TOOLS
bool TasEngine::ProfStart(std::uint32_t samplePeriodUs, std::string* outMsg) {
    if (samplePeriodUs < 100U) samplePeriodUs = 100U;
    if (samplePeriodUs > 20000U) samplePeriodUs = 20000U;

    std::lock_guard<std::mutex> lifeLk(prof_.lifecycleMx);
    if (!initialized_.load(std::memory_order_acquire) || shuttingDown_.load(std::memory_order_acquire)) {
        if (outMsg) *outMsg = "TAS engine not initialized";
        return false;
    }
    prof_.periodUs.store(samplePeriodUs, std::memory_order_release);
    if (prof_.enabled.load(std::memory_order_acquire) || prof_.thread != nullptr) {
        if (outMsg) *outMsg = "profiler already ON (sample period updated)";
        return true;
    }
    LARGE_INTEGER f{};
    ::QueryPerformanceFrequency(&f);
    prof_.qpcFreq = (f.QuadPart > 0) ? static_cast<std::uint64_t>(f.QuadPart) : 1ULL;
    const std::uint64_t now = ProfNow();
    {
        std::lock_guard<std::mutex> lk(prof_.mx);
        prof_.frames.Reset(prof_.qpcFreq, now);
        prof_.samples.Reset();
        prof_.census             = prof::MoveLineCensusSnapshot{};
        prof_.ffMtBase            = ffMtCtrl_.Snapshot();
        prof_.shadowCullSkipBase  = renderSkipCtrl_.ShadowCullSkippedCount();
        prof_.drawModelSkipBase   = renderSkipCtrl_.DrawModelSkippedCount();
        prof_.networkMoveSkipBase = renderSkipCtrl_.NetworkMoveSkippedCount();
        prof_.matCbSkipBase       = renderSkipCtrl_.MatCbSkippedCount();
        prof_.effDrawSkipBase     = renderSkipCtrl_.EffDrawSkippedCount();
        prof_.instDrawSkipBase    = renderSkipCtrl_.InstDrawSkippedCount();
        prof_.wwiseSkipBase       = renderSkipCtrl_.WwiseSkippedCount();
        prof_.wwiseQ1DropBase     = wwiseQ1DropCount_.load(std::memory_order_acquire);
        prof_.wwiseWaitTicksBase  = wwiseWaitTicks_.load(std::memory_order_acquire);
        prof_.ffMtBaseValid       = true;
    }
    prof_.ffMtWindowMaxEff.store(ffMtCtrl_.EffectiveThreads(), std::memory_order_release);
    prof_.ffMtWindowTurboBlocked.store(static_cast<std::uint8_t>(FfMtBlockReason::None), std::memory_order_release);
    prof_.censusNeeded.store(true, std::memory_order_release);
    prof_.samplerStartQpc.store(now, std::memory_order_release);
    prof_.samplerLastQpc.store(now, std::memory_order_release);
    prof_.renderThreadActive.store(false, std::memory_order_release);
    prof_.mainSlot.store(0U, std::memory_order_release);
    for (std::size_t i = 0U; i < prof::kLevel2SpecCount; ++i) {
        prof_.hookedL2Slot[i].store(0U, std::memory_order_release);
    }
    prof_.mainStackLimit.store(0U, std::memory_order_release);
    prof_.mainStackBase.store(0U, std::memory_order_release);
    prof_.skipNextFrame.store(true, std::memory_order_release);
    prof_.stopReq.store(false, std::memory_order_release);
    if (!prof_.stopEvent) {
        prof_.stopEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    } else {
        ::ResetEvent(static_cast<HANDLE>(prof_.stopEvent));
    }
    prof_.enabled.store(true, std::memory_order_release);

    HANDLE h = ::CreateThread(nullptr, 64U * 1024U, &TasEngine::ProfSamplerThreadProc, this,
                              STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (h) {
        (void)::SetThreadPriority(h, THREAD_PRIORITY_HIGHEST);
        prof_.thread = h;
    }
    if (outMsg) {
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "profiler ON (sampler %s, period %u us). Exact phases + move lines + return-slot sampler; '$rng tas prof dump' to write prof_last.txt",
                      h ? "running" : "FAILED to start", samplePeriodUs);
        *outMsg = buf;
    }
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] prof: ON (period=%u us, sampler=%s)", samplePeriodUs, h ? "ok" : "failed");
    }
    return true;
}

void TasEngine::ProfReset() noexcept {
    const std::uint64_t now = ProfNow();
    {
        std::lock_guard<std::mutex> lk(prof_.mx);
        prof_.frames.Reset(prof_.qpcFreq, now);
        prof_.samples.Reset();
        prof_.census             = prof::MoveLineCensusSnapshot{};
        prof_.ffMtBase            = ffMtCtrl_.Snapshot();
        prof_.shadowCullSkipBase  = renderSkipCtrl_.ShadowCullSkippedCount();
        prof_.drawModelSkipBase   = renderSkipCtrl_.DrawModelSkippedCount();
        prof_.networkMoveSkipBase = renderSkipCtrl_.NetworkMoveSkippedCount();
        prof_.matCbSkipBase       = renderSkipCtrl_.MatCbSkippedCount();
        prof_.effDrawSkipBase     = renderSkipCtrl_.EffDrawSkippedCount();
        prof_.instDrawSkipBase    = renderSkipCtrl_.InstDrawSkippedCount();
        prof_.wwiseSkipBase       = renderSkipCtrl_.WwiseSkippedCount();
        prof_.wwiseQ1DropBase     = wwiseQ1DropCount_.load(std::memory_order_acquire);
        prof_.wwiseWaitTicksBase  = wwiseWaitTicks_.load(std::memory_order_acquire);
        prof_.ffMtBaseValid       = true;
    }
    prof_.ffMtWindowMaxEff.store(ffMtCtrl_.EffectiveThreads(), std::memory_order_release);
    prof_.ffMtWindowTurboBlocked.store(static_cast<std::uint8_t>(FfMtBlockReason::None), std::memory_order_release);
    prof_.censusNeeded.store(true, std::memory_order_release);
    prof_.samplerStartQpc.store(now, std::memory_order_release);
    prof_.samplerLastQpc.store(now, std::memory_order_release);
    prof_.skipNextFrame.store(true, std::memory_order_release);
}

bool TasEngine::ProfStop(std::string* outPath, std::string* outBrief) {
    bool wasOn = false;
    {
        std::lock_guard<std::mutex> lifeLk(prof_.lifecycleMx);
        wasOn = prof_.enabled.exchange(false, std::memory_order_acq_rel);
        ProfStopSamplerThreadLocked(2000U, /*pinOnTimeout=*/false);
    }
    if (host_ && host_->Log) host_->Log(selfId_, "[tas] prof: OFF (wasOn=%d)", wasOn ? 1 : 0);
    if (!wasOn) {
        if (outBrief) *outBrief = "profiler was not running";
        return false;
    }
    return ProfDump(outPath, outBrief);
}

bool TasEngine::ProfDump(std::string* outPath, std::string* outBrief) {
    std::unique_ptr<prof::FrameAggregator>  fa;
    std::unique_ptr<prof::SampleAggregator> sa;
    try {
        fa = std::make_unique<prof::FrameAggregator>();
        sa = std::make_unique<prof::SampleAggregator>();
    } catch (...) {
        if (outBrief) *outBrief = "out of memory";
        return false;
    }
    prof::MoveLineCensusSnapshot censusSnap{};
    if (ProfOnMainThread()) {
        // Live main-thread capture at dump time (zero cross-thread linked-list walk)
        if (ProfCaptureMoveLineCensusSEH(exeBase_, exeEnd_, censusSnap)) {
            std::lock_guard<std::mutex> lk(prof_.mx);
            prof_.census = censusSnap;
        }
    }
    bool               ffMtBaseValid = false;
    FfMtStatusSnapshot ffMtBase{};
    std::uint64_t      shSkipBase   = 0ULL;
    std::uint64_t      dmSkipBase   = 0ULL;
    std::uint64_t      netSkipBase  = 0ULL;
    std::uint64_t      matSkipBase    = 0ULL;
    std::uint64_t      effSkipBase    = 0ULL;
    std::uint64_t      instSkipBase   = 0ULL;
    std::uint64_t      wwiseSkipBase  = 0ULL;
    std::uint64_t      q1DropBase     = 0ULL;
    std::uint64_t      wWaitTicksBase = 0ULL;
    {
        std::lock_guard<std::mutex> lk(prof_.mx);
        *fa = prof_.frames;
        *sa = prof_.samples;
        if (!censusSnap.captured) censusSnap = prof_.census;
        ffMtBaseValid  = prof_.ffMtBaseValid;
        ffMtBase       = prof_.ffMtBase;
        shSkipBase     = prof_.shadowCullSkipBase;
        dmSkipBase     = prof_.drawModelSkipBase;
        netSkipBase    = prof_.networkMoveSkipBase;
        matSkipBase    = prof_.matCbSkipBase;
        effSkipBase    = prof_.effDrawSkipBase;
        instSkipBase   = prof_.instDrawSkipBase;
        wwiseSkipBase  = prof_.wwiseSkipBase;
        q1DropBase     = prof_.wwiseQ1DropBase;
        wWaitTicksBase = prof_.wwiseWaitTicksBase;
    }
    const std::uint64_t sStart = prof_.samplerStartQpc.load(std::memory_order_acquire);
    const std::uint64_t sLast  = prof_.samplerLastQpc.load(std::memory_order_acquire);

    std::uint32_t threadNum = 0U;
    (void)ProfReadMainThreadNumSEH(cachedMhMain_.load(std::memory_order_acquire), threadNum);
    const FfMtStatusSnapshot ms = ffMtCtrl_.Snapshot();
    const std::uint32_t winMaxEff = ffMtBaseValid
        ? std::max(prof_.ffMtWindowMaxEff.load(std::memory_order_acquire), ms.effectiveThreads)
        : ms.maxEffThreads;
    const FfMtBlockReason winTurboBlocked = ffMtBaseValid
        ? static_cast<FfMtBlockReason>(prof_.ffMtWindowTurboBlocked.load(std::memory_order_acquire))
        : ms.turboBlockedReason;
    std::uint64_t scopeHits[kFfMtScopeCount]{};
    for (std::size_t i = 0U; i < kFfMtScopeCount; ++i) {
        scopeHits[i] = (ffMtBaseValid && ms.scopeEntries[i] >= ffMtBase.scopeEntries[i])
            ? (ms.scopeEntries[i] - ffMtBase.scopeEntries[i])
            : ms.scopeEntries[i];
    }
    const std::uint64_t winL15Mt  = (ffMtBaseValid && ms.l15MtUnits >= ffMtBase.l15MtUnits)
        ? (ms.l15MtUnits - ffMtBase.l15MtUnits) : ms.l15MtUnits;
    const std::uint64_t winL15Ser = (ffMtBaseValid && ms.l15SerialUnits >= ffMtBase.l15SerialUnits)
        ? (ms.l15SerialUnits - ffMtBase.l15SerialUnits) : ms.l15SerialUnits;
    const std::uint64_t winL10Mt  = (ffMtBaseValid && ms.l10MtUnits >= ffMtBase.l10MtUnits)
        ? (ms.l10MtUnits - ffMtBase.l10MtUnits) : ms.l10MtUnits;
    const std::uint64_t winL10Ser = (ffMtBaseValid && ms.l10SerialUnits >= ffMtBase.l10SerialUnits)
        ? (ms.l10SerialUnits - ffMtBase.l10SerialUnits) : ms.l10SerialUnits;
    const std::uint64_t winL19Mt  = (ffMtBaseValid && ms.l19MtUnits >= ffMtBase.l19MtUnits)
        ? (ms.l19MtUnits - ffMtBase.l19MtUnits) : ms.l19MtUnits;
    const std::uint64_t winL19Ser = (ffMtBaseValid && ms.l19SerialUnits >= ffMtBase.l19SerialUnits)
        ? (ms.l19SerialUnits - ffMtBase.l19SerialUnits) : ms.l19SerialUnits;
    const std::uint64_t winL34Mt  = (ffMtBaseValid && ms.l34MtUnits >= ffMtBase.l34MtUnits)
        ? (ms.l34MtUnits - ffMtBase.l34MtUnits) : ms.l34MtUnits;
    const std::uint64_t winL34Ser = (ffMtBaseValid && ms.l34SerialUnits >= ffMtBase.l34SerialUnits)
        ? (ms.l34SerialUnits - ffMtBase.l34SerialUnits) : ms.l34SerialUnits;
    const std::uint64_t curShSkip   = renderSkipCtrl_.ShadowCullSkippedCount();
    const std::uint64_t curDmSkip   = renderSkipCtrl_.DrawModelSkippedCount();
    const std::uint64_t curNetSkip  = renderSkipCtrl_.NetworkMoveSkippedCount();
    const std::uint64_t curMatSkip    = renderSkipCtrl_.MatCbSkippedCount();
    const std::uint64_t curEffSkip    = renderSkipCtrl_.EffDrawSkippedCount();
    const std::uint64_t curInstSkip   = renderSkipCtrl_.InstDrawSkippedCount();
    const std::uint64_t curWwiseSkip  = renderSkipCtrl_.WwiseSkippedCount();
    const std::uint64_t curQ1Drops    = wwiseQ1DropCount_.load(std::memory_order_acquire);
    const std::uint32_t curQ1Max      = wwiseQ1MaxUsed_.load(std::memory_order_acquire);
    const std::uint64_t curWWaitTicks = wwiseWaitTicks_.load(std::memory_order_acquire);
    const std::uint64_t winShSkip     = (ffMtBaseValid && curShSkip >= shSkipBase) ? (curShSkip - shSkipBase) : curShSkip;
    const std::uint64_t winDmSkip     = (ffMtBaseValid && curDmSkip >= dmSkipBase) ? (curDmSkip - dmSkipBase) : curDmSkip;
    const std::uint64_t winNetSkip    = (ffMtBaseValid && curNetSkip >= netSkipBase) ? (curNetSkip - netSkipBase) : curNetSkip;
    const std::uint64_t winMatSkip    = (ffMtBaseValid && curMatSkip >= matSkipBase) ? (curMatSkip - matSkipBase) : curMatSkip;
    const std::uint64_t winEffSkip    = (ffMtBaseValid && curEffSkip >= effSkipBase) ? (curEffSkip - effSkipBase) : curEffSkip;
    const std::uint64_t winInstSkip   = (ffMtBaseValid && curInstSkip >= instSkipBase) ? (curInstSkip - instSkipBase) : curInstSkip;
    const std::uint64_t winWwiseSkip  = (ffMtBaseValid && curWwiseSkip >= wwiseSkipBase) ? (curWwiseSkip - wwiseSkipBase) : curWwiseSkip;
    const std::uint64_t winQ1Drops    = (ffMtBaseValid && curQ1Drops >= q1DropBase) ? (curQ1Drops - q1DropBase) : curQ1Drops;
    const std::uint64_t winWWaitTicks = (ffMtBaseValid && curWWaitTicks >= wWaitTicksBase) ? (curWWaitTicks - wWaitTicksBase) : curWWaitTicks;
    const double        winWWaitMs    = (winWWaitTicks > 0ULL)
        ? ((static_cast<double>(winWWaitTicks) * 1000.0) / static_cast<double>(GetQpcFreqCached()))
        : 0.0;
    char reqBuf[16]{};
    if (ms.requestedThreads == kFfMtThreadsAuto) {
        std::snprintf(reqBuf, sizeof(reqBuf), "auto");
    } else {
        std::snprintf(reqBuf, sizeof(reqBuf), "%u", static_cast<unsigned>(ms.requestedThreads));
    }

    char header[512];
    std::snprintf(header, sizeof(header),
                  "state: profiler=%s | mode=%u | turbo=%s | ff_mode=%s preview=%ums renderSkipActive=%s | ff_mt=%s(eff=%u,maxEff=%u,liveWorkers=%u,P1=%s,trip=%d) | sMain+0xCC mThreadNum=%u | determinism=%s",
                  prof_.enabled.load(std::memory_order_acquire) ? "ON" : "OFF",
                  static_cast<unsigned>(mode_.load(std::memory_order_acquire)),
                  turboActive_.load(std::memory_order_acquire) ? "ON" : "OFF",
                  FfModeName(GetFfMode()), static_cast<unsigned>(GetFfPreviewMs()),
                  IsRenderSkipActive() ? "ON" : "OFF",
                  FfMtModeName(ms.configMode),
                  static_cast<unsigned>(ms.effectiveThreads),
                  static_cast<unsigned>(winMaxEff),
                  static_cast<unsigned>(ms.liveWorkers),
                  IsPatchP1Active() ? "OK" : "OFF",
                  ms.tripwireTripped ? 1 : 0,
                  threadNum,
                  determinismActive_.load(std::memory_order_acquire) ? "ON" : "OFF");

    char ffMtDiag[1536];
    std::snprintf(ffMtDiag, sizeof(ffMtDiag),
                  "ff_mt_diag: mode=%s mode1x=%s(latched=%d) req=%s eff=%u maxEffThreads=%u liveWorkers=%u vfxLines=%s fastBypass=%s gateBlockedReason=%s (turboBlockedReason=%s) P1=%s trip=%d(rva=+0x%08X,hits=%llu,snowExempt=%llu,vfxExempt=%llu) | scopeHits[Render=%llu,UmbraSh=%llu,UmbraCam=%llu,Scene=%llu,SpeedTree=%llu,InstV50=%llu,MoveL15=%llu,MoveL10=%llu,MoveL19=%llu,MoveL34=%llu] | l15Split[mt=%llu,ser=%llu] l10Split[mt=%llu,ser=%llu] l19Split[mt=%llu,ser=%llu] l34Split[mt=%llu,ser=%llu] | skipHits[shadowCull=%llu,drawModel=%llu,netMove=%llu,matCb=%llu,effDraw=%llu,instDraw=%llu] | wwise[wwiseSkip=%llu,q1Drops=%llu,q1Max=%u,wwiseWaitMs=%.2f]",
                  FfMtModeName(ms.configMode),
                  FfMt1xModeName(ms.config1xMode),
                  ms.autoState.latched ? 1 : 0,
                  reqBuf,
                  static_cast<unsigned>(ms.effectiveThreads),
                  static_cast<unsigned>(winMaxEff),
                  static_cast<unsigned>(ms.liveWorkers),
                  ms.vfxLinesEnabled ? "on" : "off",
                  HasHostThreadFastBypass() ? "on" : "off",
                  FfMtBlockReasonName(ms.gateBlockedReason),
                  FfMtBlockReasonName(winTurboBlocked),
                  IsPatchP1Active() ? "OK" : "OFF",
                  ms.tripwireTripped ? 1 : 0,
                  ms.tripwireRva,
                  static_cast<unsigned long long>(ms.tripwireHits),
                  static_cast<unsigned long long>(ms.exemptSnowHits),
                  static_cast<unsigned long long>(ms.exemptVfxHits),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeRenderMove]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeUmbraShadow]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeUmbraCamera]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeSceneMove]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeSpeedTree]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeInstancingV50]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeMoveLine15]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeMoveLine10]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeMoveLine19]),
                  static_cast<unsigned long long>(scopeHits[kFfMtScopeMoveLine34]),
                  static_cast<unsigned long long>(winL15Mt),
                  static_cast<unsigned long long>(winL15Ser),
                  static_cast<unsigned long long>(winL10Mt),
                  static_cast<unsigned long long>(winL10Ser),
                  static_cast<unsigned long long>(winL19Mt),
                  static_cast<unsigned long long>(winL19Ser),
                  static_cast<unsigned long long>(winL34Mt),
                  static_cast<unsigned long long>(winL34Ser),
                  static_cast<unsigned long long>(winShSkip),
                  static_cast<unsigned long long>(winDmSkip),
                  static_cast<unsigned long long>(winNetSkip),
                  static_cast<unsigned long long>(winMatSkip),
                  static_cast<unsigned long long>(winEffSkip),
                  static_cast<unsigned long long>(winInstSkip),
                  static_cast<unsigned long long>(winWwiseSkip),
                  static_cast<unsigned long long>(winQ1Drops),
                  static_cast<unsigned>(curQ1Max),
                  winWWaitMs);

    std::string ffMtDiagStr(ffMtDiag);
    if (ms.tripDiag.valid) {
        ffMtDiagStr += "\nff_mt_trip_diag: ";
        ffMtDiagStr += FormatFfMtTripDiag(ms.tripDiag, /*resolveNonExeModules=*/true);
    }

    ProfCalleeCtx cctx{ exeBase_, exeEnd_ };
    const bool l2Ready = prof_.l2Ready.load(std::memory_order_acquire);
    prof::ReportOptions opt{};
    opt.header           = header;
    opt.ffMtDiag         = ffMtDiagStr.c_str();
    opt.slotResolved     = (prof_.mainSlot.load(std::memory_order_acquire) != 0U) ||
                           (sa->Total() > 0ULL && sa->Count(prof::SampleAggregator::kBinNoSlot) < sa->Total());
    opt.level2OkCount    = l2Ready ? prof_.l2OkCount : 0U;
    opt.lineL3Ok         = l2Ready && prof_.lineL3Ok;
    opt.samplerWallTicks = (sLast > sStart) ? (sLast - sStart) : 0ULL;
    opt.samplerPeriodUs  = prof_.periodUs.load(std::memory_order_acquire);
    opt.resolveCallee    = &ProfResolveCalleeAtRaSEH;
    opt.resolveCtx       = &cctx;
    opt.census           = censusSnap.captured ? &censusSnap : nullptr;

    std::string report;
    try {
        report = prof::FormatReport(*fa, *sa, opt);
    } catch (...) {
        if (outBrief) *outBrief = "report formatting failed";
        return false;
    }

    const std::string path = GetTasDirectory() + "\\prof_last.txt";
    const bool wrote = WriteTextFileAtomic(path, report);
    if (outPath) *outPath = path;
    if (host_ && host_->Log) {
        host_->Log(selfId_, "[tas] prof: dump -> %s (%s)", path.c_str(), wrote ? "written" : "WRITE FAILED");
        std::size_t pos = 0U;
        while (pos < report.size()) {
            const std::size_t nl = report.find('\n', pos);
            const std::string line = (nl == std::string::npos) ? report.substr(pos) : report.substr(pos, nl - pos);
            host_->Log(selfId_, "[tas] prof| %s", line.c_str());
            if (nl == std::string::npos) break;
            pos = nl + 1U;
        }
    }

    if (outBrief) {
        // Brief: frame ms / FPS + top-3 sampled sites
        const double frames   = static_cast<double>(fa->Frames());
        const double avgFrame = (fa->Frames() > 0ULL) ? fa->TicksToMs(fa->FrameTicks()) / frames : 0.0;
        const double wallMs   = fa->TicksToMs(fa->WallTicks());
        char buf[512];
        std::snprintf(buf, sizeof(buf), "frames=%llu avg=%.2fms loopFPS=%.1f simFPS=%.1f | sim=%.2fms render_tail=%.2fms",
                      static_cast<unsigned long long>(fa->Frames()), avgFrame,
                      (wallMs > 0.0) ? frames * 1000.0 / wallMs : 0.0,
                      (wallMs > 0.0) ? static_cast<double>(fa->ActiveFrames()) * 1000.0 / wallMs : 0.0,
                      (fa->Frames() > 0ULL) ? fa->TicksToMs(fa->PhaseTicks(prof::kPhSim)) / frames : 0.0,
                      (fa->Frames() > 0ULL) ? fa->TicksToMs(fa->PhaseTicks(prof::kPhRenderTail)) / frames : 0.0);
        std::string b = buf;
        if (sa->Total() > 0ULL) {
            std::size_t best[3] = { prof::SampleAggregator::kBinCount, prof::SampleAggregator::kBinCount, prof::SampleAggregator::kBinCount };
            for (std::size_t bin = 0U; bin < prof::SampleAggregator::kBinCount; ++bin) {
                for (int k = 0; k < 3; ++k) {
                    if (best[k] == prof::SampleAggregator::kBinCount || sa->Count(bin) > sa->Count(best[k])) {
                        for (int j = 2; j > k; --j) best[j] = best[j - 1];
                        best[k] = bin;
                        break;
                    }
                }
            }
            for (int k = 0; k < 3; ++k) {
                if (best[k] >= prof::SampleAggregator::kBinCount || sa->Count(best[k]) == 0ULL) break;
                std::snprintf(buf, sizeof(buf), " | %.1f%% %s",
                              100.0 * static_cast<double>(sa->Count(best[k])) / static_cast<double>(sa->Total()),
                              prof::SampleAggregator::BinLabel(best[k]));
                b += buf;
            }
        }
        *outBrief = b;
    }
    return wrote;
}

bool TasEngine::ProfCaptureLineClasses(std::uint32_t lineIdx, std::string* outMsg) {
    if (lineIdx >= prof::kMoveLineMax) {
        if (outMsg) *outMsg = "invalid MoveLine index (expected 0..63)";
        return false;
    }
    if (!initialized_.load(std::memory_order_acquire) || shuttingDown_.load(std::memory_order_acquire)) {
        if (outMsg) *outMsg = "TAS engine not initialized";
        return false;
    }
    prof_.classCaptureRetries = 0U;
    prof_.classCaptureLine.store(lineIdx, std::memory_order_release);
    if (outMsg) {
        char buf[160];
        std::snprintf(buf, sizeof(buf),
                      "armed 1-shot per-class CPU capture for MoveLine %u (writes tas\\prof_classes_last.txt on next frame)",
                      static_cast<unsigned>(lineIdx));
        *outMsg = buf;
    }
    return true;
}

#if TAS_UNIT_TESTS_ENABLED
std::string TasEngine::GetLastClassProfileReportForTest() const {
    std::lock_guard<std::mutex> lk(prof_.mx);
    return prof_.lastClassReport;
}

bool TasEngine::CaptureMoveLineCensusForTest(std::uintptr_t exeBase,
                                             std::uintptr_t exeEnd,
                                             prof::MoveLineCensusSnapshot& outSnap) noexcept {
    return ProfCaptureMoveLineCensusSEH(exeBase, exeEnd, outSnap);
}
#endif

#endif // TAS_DEV_TOOLS

} // namespace tas
