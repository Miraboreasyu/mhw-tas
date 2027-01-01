#include "tas_engine_internal.h"

namespace tas {
using namespace engine_detail;

bool TasEngine::RerunTo(std::uint32_t targetFrame,
                        bool useTurbo,
                        std::uint32_t questId,
                        std::int32_t biqSetId) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Rerun failed: TAS engine not initialized.");
        return false;
    }
    if (frameCount_.load(std::memory_order_acquire) == 0U) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Rerun failed: no frames in memory.");
        return false;
    }
    if (IsMultiplayerQuestLive()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot rerun in multiplayer quest (solo only).");
        return false;
    }
    BetterINQ_Status endBiSt{};
    const bool gotEndBiSt = betterInq_.IsConnected() && betterInq_.GetStatus(endBiSt);
    std::uint32_t eState = 0U, eStatus = 0U, eEndRes = 0U;
    if (ReadQuestEndedStateSEH(exeBase_, exeEnd_, gotEndBiSt, endBiSt, &eState, &eStatus, &eEndRes)) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot rerun during quest clear/reward screen.");
        return false;
    }
    PendingCmd cmd{};
    cmd.kind     = PendingCmdKind::RerunTo;
    cmd.argU32   = questId; // 0 = resolve from loaded tape's [meta] quest_id (fallback Fatalis)
    cmd.argU32_2 = targetFrame;
    cmd.argI32   = biqSetId;
    cmd.argBool  = useTurbo;
    EnqueuePendingCmd(cmd);
    return true;
}

bool TasEngine::GetBetterInqSetsSnapshot(std::vector<TasIpcBiqSetEntry>& outSets) noexcept {
    outSets.clear();
    try {
        if (!betterInq_.IsConnected()) {
            (void)betterInq_.EnsureConnected();
        }
        if (!betterInq_.IsConnected()) {
            return false;
        }
        std::vector<BetterINQ_SetInfo> sets;
        if (!betterInq_.ListSets(sets)) {
            return false;
        }
        std::vector<BetterINQ_FoodInfo> foods;
        (void)betterInq_.ListFoods(foods);

        outSets.reserve(sets.size());
        for (const auto& s : sets) {
            TasIpcBiqSetEntry e{};
            e.id         = s.id;
            e.equip      = s.equip;
            e.itemStore  = s.itemStore;
            e.food       = s.food;
            e.quest      = s.quest;
            e.linkRadial = s.linkRadial ? 1U : 0U;
            std::snprintf(e.name, sizeof(e.name), "%s", s.nameUtf8);
            if (s.food >= 0) {
                for (const auto& f : foods) {
                    if (f.id == s.food) {
                        std::snprintf(e.foodName, sizeof(e.foodName), "%s", f.nameUtf8);
                        break;
                    }
                }
            }
            outSets.push_back(e);
        }
        return true;
    } catch (...) {
        outSets.clear();
        return false;
    }
}

bool TasEngine::SetTapeBiqMeta(const TasIpcSetTapeBiqReq& req, std::string* outErr) {
    std::lock_guard<std::mutex> lk(stateMx_);
    if (!IsHotEditAllowedLocked(outErr)) return false;

    if (req.setId <= 0) {
        tapeMeta_.biqSetId     = -1;
        tapeMeta_.biqSetName.clear();
        tapeMeta_.biqEquip     = 0;
        tapeMeta_.biqItemStore = 0;
        tapeMeta_.biqFoodId    = -1;
        tapeMeta_.biqFoodName.clear();
    } else {
        char cleanSet[128]{};
        char cleanFood[64]{};
        std::memcpy(cleanSet, req.setName, sizeof(cleanSet) - 1U);
        std::memcpy(cleanFood, req.foodName, sizeof(cleanFood) - 1U);
        cleanSet[sizeof(cleanSet) - 1U]   = '\0';
        cleanFood[sizeof(cleanFood) - 1U] = '\0';

        tapeMeta_.biqSetId     = req.setId;
        tapeMeta_.biqSetName   = cleanSet;
        tapeMeta_.biqEquip     = (req.equip >= 0) ? req.equip : 0;
        tapeMeta_.biqItemStore = (req.itemStore >= 0) ? req.itemStore : 0;
        tapeMeta_.biqFoodId    = req.foodId;
        tapeMeta_.biqFoodName  = cleanFood;
    }

    hasUnsavedEdits_.store(true, std::memory_order_release);
    tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);
    return true;
}

bool TasEngine::TakeOverRecord(bool startPaused, std::uint32_t slowFactor) {
    if (!IsInitialized()) {
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] TakeOver failed: TAS engine not initialized.");
        return false;
    }
    if (IsAutoRecActive()) {
        if (host_ && host_->Log) host_->Log(selfId_, "[tas] TakeOverRecord rejected: active Auto-Record session.");
        if (host_ && host_->ChatPrint) {
            host_->ChatPrint("[tas] Cannot TakeOver during active Auto-Record (stop/save or load an auto/ tape first).");
        }
        return false;
    }
    if (IsMultiplayerQuestLive()) {
        if (host_ && host_->Log) host_->Log(selfId_, "[tas] TakeOverRecord rejected: multiplayer quest active (solo only).");
        if (host_ && host_->ChatPrint) host_->ChatPrint("[tas] Cannot record in multiplayer quest (solo only).");
        return false;
    }
    if (freeCamSimTainted_.load(std::memory_order_acquire)) {
        if (host_ && host_->Log) {
            host_->Log(selfId_, "[tas] TakeOverRecord rejected: active-play FreeCam view-only taint latched.");
        }
        if (host_ && host_->ChatPrint) {
            host_->ChatPrint(MhwRng_HostIsEnglish(host_)
                ? "[tas] TakeOver blocked: active-play FreeCam was used (view-only; Rewind, LoadSlot, or Play -r first)."
                : u8"[tas] 接管录制已拦截：播放中曾使用自由视角（仅观看，请先回溯、读档或 Play -r 重开）。");
        }
        return false;
    }
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if ((curM != EngineMode::Paused && curM != EngineMode::Playing) ||
        GetRestartStage() != RestartStage::None ||
        verify10Active_.load(std::memory_order_acquire)) {
        if (host_ && host_->ChatPrint) {
            host_->ChatPrint("[tas] TakeOver & Record requires PAUSED or PLAYING mode.");
        }
        return false;
    }
    PendingCmd cmd{};
    cmd.kind    = PendingCmdKind::TakeOverRecord;
    cmd.argBool = startPaused;
    cmd.argU32  = slowFactor;
    EnqueuePendingCmd(cmd);
    return true;
}

bool TasEngine::RewindTo(std::uint32_t targetFrame,
                         bool spliceAfter,
                         bool allowRerunFallback,
                         std::string* outMsg) {
    if (!IsInitialized()) {
        if (outMsg) *outMsg = "TAS engine not initialized";
        return false;
    }
    if (GetRestartStage() != RestartStage::None ||
        verify10Active_.load(std::memory_order_acquire)) {
        if (outMsg) *outMsg = "Cannot rewind while restarting or running verify";
        return false;
    }
    if (IsAutoRecActive()) {
        if (outMsg) *outMsg = "Cannot rewind during active Auto-Record";
        return false;
    }
    if (IsMultiplayerQuestLive()) {
        if (outMsg) *outMsg = "Cannot rewind in multiplayer quest (solo only)";
        return false;
    }
    const std::uint32_t curF = curFrame_.load(std::memory_order_acquire);
    const TasRewindPlanResult plan = rewind_.PlanRewindTo(targetFrame, curF, allowRerunFallback);
    if (plan.action == TasRewindPlanAction::RejectUnavailable ||
        plan.action == TasRewindPlanAction::RejectOutOfRange) {
        if (outMsg) *outMsg = plan.reason;
        return false;
    }
    if (plan.action == TasRewindPlanAction::FallbackRerunTo &&
        frameCount_.load(std::memory_order_acquire) == 0U) {
        if (outMsg) *outMsg = "Rewind unavailable and 0 frames in memory for RerunTo fallback";
        return false;
    }

    PendingCmd cmd{};
    cmd.kind     = PendingCmdKind::RewindTo;
    cmd.argU32   = targetFrame;
    cmd.argBool  = spliceAfter;
    cmd.argBool2 = allowRerunFallback;
    EnqueuePendingCmd(cmd);
    if (outMsg) {
        if (plan.action == TasRewindPlanAction::FallbackRerunTo) {
            *outMsg = std::string("fallback to RerunTo (") + plan.reason + ")";
        } else {
            *outMsg = (plan.catchupFrames == 0U) ? "instant rewind queued" : "rewind + catch-up queued";
        }
    }
    return true;
}

bool TasEngine::SaveStateSlot(std::uint32_t slotIdx,
                              const char* label,
                              std::string* outMsg) {
    if (!IsInitialized()) {
        if (outMsg) *outMsg = "TAS engine not initialized";
        return false;
    }
    if (slotIdx >= kTasRewindSlotCount) {
        if (outMsg) *outMsg = "Invalid savestate slot (expected 0..4)";
        return false;
    }
    if (GetRestartStage() != RestartStage::None ||
        verify10Active_.load(std::memory_order_acquire)) {
        if (outMsg) *outMsg = "Cannot save savestate while restarting or running verify";
        return false;
    }
    if (IsAutoRecActive()) {
        if (outMsg) *outMsg = "Cannot save savestate during active Auto-Record";
        return false;
    }
    if (IsMultiplayerQuestLive()) {
        if (outMsg) *outMsg = "Cannot save savestate in multiplayer quest (solo only)";
        return false;
    }
    if (static_cast<EngineMode>(mode_.load(std::memory_order_acquire)) == EngineMode::Idle) {
        if (outMsg) *outMsg = "Cannot save savestate while IDLE (start recording or playback first)";
        return false;
    }
    if (freeCamSimTainted_.load(std::memory_order_acquire)) {
        if (outMsg) {
            *outMsg = MhwRng_HostIsEnglish(host_)
                ? "Savestate blocked after active-play FreeCam (Rewind, LoadSlot, or Play -r first)"
                : u8"播放中使用自由视角后禁止保存状态槽（请先回溯、读档或重开回放）";
        }
        return false;
    }
    if (!rewind_.IsReady()) {
        if (outMsg) *outMsg = rewind_.IsD3D12() ? "DX12 unsupported (rerun only)" : "mhw_tas_boot.dll required for savestates";
        return false;
    }
    PendingCmd cmd{};
    cmd.kind   = PendingCmdKind::SaveStateSlot;
    cmd.argU32 = slotIdx;
    if (label && label[0] != '\0') cmd.argStr = label;
    EnqueuePendingCmd(cmd);
    if (outMsg) *outMsg = "save slot queued";
    return true;
}

bool TasEngine::LoadStateSlot(std::uint32_t slotIdx, std::string* outMsg) {
    if (!IsInitialized()) {
        if (outMsg) *outMsg = "TAS engine not initialized";
        return false;
    }
    if (slotIdx >= kTasRewindSlotCount) {
        if (outMsg) *outMsg = "Invalid savestate slot (expected 0..4)";
        return false;
    }
    if (GetRestartStage() != RestartStage::None ||
        verify10Active_.load(std::memory_order_acquire)) {
        if (outMsg) *outMsg = "Cannot load savestate while restarting or running verify";
        return false;
    }
    if (IsAutoRecActive()) {
        if (outMsg) *outMsg = "Cannot load savestate during active Auto-Record";
        return false;
    }
    if (IsMultiplayerQuestLive()) {
        if (outMsg) *outMsg = "Cannot load savestate in multiplayer quest (solo only)";
        return false;
    }
    if (static_cast<EngineMode>(mode_.load(std::memory_order_acquire)) == EngineMode::Idle) {
        if (outMsg) *outMsg = "Cannot load savestate while IDLE (start recording or playback first)";
        return false;
    }
    if (!rewind_.IsReady()) {
        if (outMsg) *outMsg = rewind_.IsD3D12() ? "DX12 unsupported (rerun only)" : "mhw_tas_boot.dll required for savestates";
        return false;
    }
    if (!rewind_.IsSlotValidSnapshot(slotIdx)) {
        if (outMsg) *outMsg = "Savestate slot is empty";
        return false;
    }
    const std::uint32_t slotF = rewind_.GetSlotFrameSnapshot(slotIdx);
    if (slotF > frameCount_.load(std::memory_order_acquire)) {
        if (outMsg) *outMsg = "Savestate slot frame exceeds current tape length";
        return false;
    }
    PendingCmd cmd{};
    cmd.kind   = PendingCmdKind::LoadStateSlot;
    cmd.argU32 = slotIdx;
    EnqueuePendingCmd(cmd);
    if (outMsg) *outMsg = "load slot queued";
    return true;
}

bool TasEngine::ClearRewindRing(bool clearSlots) {
    if (!IsInitialized()) return false;
    PendingCmd cmd{};
    cmd.kind    = PendingCmdKind::RewindClear;
    cmd.argBool = clearSlots;
    EnqueuePendingCmd(cmd);
    return true;
}

bool TasEngine::SetRewindConfig(std::uint32_t budgetMb,
                                std::uint16_t intervalF,
                                std::uint8_t enabledOpt,
                                std::uint8_t diagScanOpt,
                                std::string* outErr) {
    if (!IsInitialized()) {
        if (outErr) *outErr = "TAS engine not initialized";
        return false;
    }
    if (budgetMb != 0U && (budgetMb < kRewindMinBudgetMb || budgetMb > kRewindMaxBudgetMb)) {
        if (outErr) *outErr = "RAM budget must be 256..4096 MB";
        return false;
    }
    if (intervalF != 0U && (intervalF < kRewindMinIntervalF || intervalF > kRewindMaxIntervalF)) {
        if (outErr) *outErr = "Keyframe interval must be 15..600 frames";
        return false;
    }
    (void)rewind_.EnqueueConfigFields(budgetMb, intervalF, enabledOpt, diagScanOpt);
    (void)SaveConfigIni();
    shmDirty_.store(true, std::memory_order_release);
    if (host_ && host_->Log) {
        const TasRewindConfig cfg = rewind_.GetConfig();
        host_->Log(selfId_,
                   "[tas] Rewind config updated: enabled=%d budget=%uMB interval=%uF diag=%d",
                   cfg.enabled ? 1 : 0,
                   static_cast<unsigned>(cfg.ramBudgetMb),
                   static_cast<unsigned>(cfg.keyframeIntervalF),
                   cfg.diagScan ? 1 : 0);
    }
    return true;
}

bool TasEngine::IsHotEditAllowedLocked(std::string* outErr) const {
    const EngineMode curM = static_cast<EngineMode>(mode_.load(std::memory_order_acquire));
    if ((curM != EngineMode::Idle && curM != EngineMode::Paused) ||
        GetRestartStage() != RestartStage::None ||
        verify10Active_.load(std::memory_order_acquire) ||
        condStepActive_.load(std::memory_order_acquire)) {
        if (outErr) *outErr = "Pause or stop playback/recording before editing tape frames";
        return false;
    }
    return true;
}

std::vector<TasTapeMarker> TasEngine::GetMarkersSnapshot() const {
    std::lock_guard<std::mutex> lk(stateMx_);
    return tapeMarkers_;
}

bool TasEngine::AddOrUpdateMarker(std::uint32_t frame, const char* name, std::string* outErr) {
    if (!name || name[0] == '\0') {
        if (outErr) *outErr = "Marker name cannot be empty";
        return false;
    }
    std::string clean;
    for (const char* p = name; *p != '\0' && clean.size() < 63U; ++p) {
        const unsigned char c = static_cast<unsigned char>(*p);
        if (c >= 0x20U && c != 0x7FU && c != '"' && c != '\r' && c != '\n') {
            clean.push_back(*p);
        }
    }
    if (clean.empty()) {
        if (outErr) *outErr = "Marker name contains no valid characters";
        return false;
    }
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        bool updated = false;
        for (auto& m : tapeMarkers_) {
            if (m.name == clean) {
                m.frame = frame;
                updated = true;
                break;
            }
        }
        if (!updated) {
            constexpr std::size_t kMaxMarkers = 4096U;
            if (tapeMarkers_.size() >= kMaxMarkers) {
                if (outErr) *outErr = "Marker limit reached (max 4096)";
                return false;
            }
            TasTapeMarker mk{};
            mk.frame = frame;
            mk.name  = clean;
            tapeMarkers_.push_back(std::move(mk));
        }
        std::sort(tapeMarkers_.begin(), tapeMarkers_.end(),
                  [](const TasTapeMarker& a, const TasTapeMarker& b) {
                      if (a.frame != b.frame) return a.frame < b.frame;
                      return a.name < b.name;
                  });
    }
    hasUnsavedEdits_.store(true, std::memory_order_release);
    tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);
    return true;
}

bool TasEngine::DeleteMarker(const char* name, std::string* outErr) {
    if (!name || name[0] == '\0') {
        if (outErr) *outErr = "Marker name cannot be empty";
        return false;
    }
    bool removed = false;
    {
        std::lock_guard<std::mutex> lk(stateMx_);
        const auto oldSz = tapeMarkers_.size();
        tapeMarkers_.erase(
            std::remove_if(tapeMarkers_.begin(), tapeMarkers_.end(),
                           [name](const TasTapeMarker& m) { return m.name == name; }),
            tapeMarkers_.end());
        removed = (tapeMarkers_.size() != oldSz);
    }
    if (!removed) {
        if (outErr) *outErr = "Marker not found";
        return false;
    }
    hasUnsavedEdits_.store(true, std::memory_order_release);
    tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);
    return true;
}

bool TasEngine::EditGetFramesRange(std::uint32_t startFrame,
                                   std::uint32_t count,
                                   std::vector<TasFrame>& outFrames) const {
    outFrames.clear();
    const std::uint32_t total = frames_.size();
    if (startFrame >= total || count == 0U) return true;
    const std::uint32_t avail = total - startFrame;
    const std::uint32_t n = (count < avail) ? count : avail;
    if (n > kTasIpcMaxFrameBatch) return false;
    try {
        outFrames.resize(n);
    } catch (...) {
        return false;
    }
    for (std::uint32_t i = 0U; i < n; ++i) {
        if (!frames_.tryGet(startFrame + i, outFrames[i])) {
            outFrames.resize(i);
            break;
        }
    }
    return true;
}

bool TasEngine::EditSetFramesRange(std::uint32_t startFrame,
                                   const TasFrame* frames,
                                   std::uint32_t count,
                                   std::string* outErr) {
    if (!frames || count == 0U || count > kTasIpcMaxFrameBatch) {
        if (outErr) *outErr = "Invalid frame batch count";
        return false;
    }
    std::lock_guard<std::mutex> lk(stateMx_);
    if (!IsHotEditAllowedLocked(outErr)) return false;
    const std::uint32_t curSz = frames_.size();
    if (startFrame > curSz) {
        if (outErr) *outErr = "Start frame out of bounds (contiguous edits/appends only)";
        return false;
    }
    if (startFrame > PagedFrameBuffer::kMaxFrames ||
        count > (PagedFrameBuffer::kMaxFrames - startFrame)) {
        if (outErr) *outErr = "Frame range exceeds maximum buffer capacity";
        return false;
    }
    for (std::uint32_t i = 0U; i < count; ++i) {
        if (!frames_.setFrame(startFrame + i, frames[i])) {
            if (outErr) *outErr = "Failed to allocate frame page";
            return false;
        }
    }
    frameCount_.store(frames_.size(), std::memory_order_release);
    rewind_.EnqueueTapeEdited(startFrame);
    hasUnsavedEdits_.store(true, std::memory_order_release);
    tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);
    return true;
}

bool TasEngine::EditInsertFrames(std::uint32_t atFrame,
                                 std::uint32_t count,
                                 const TasFrame* framesOrNull,
                                 std::string* outErr) {
    if (count == 0U || count > kTasIpcMaxFrameBatch) {
        if (outErr) *outErr = "Invalid insert frame count";
        return false;
    }
    std::lock_guard<std::mutex> lk(stateMx_);
    if (!IsHotEditAllowedLocked(outErr)) return false;
    if (!frames_.insertFrames(atFrame, count, framesOrNull)) {
        if (outErr) *outErr = "Insert out of bounds or out of memory";
        return false;
    }
    for (auto& m : tapeMarkers_) {
        if (m.frame >= atFrame) {
            m.frame += count;
        }
    }
    frameCount_.store(frames_.size(), std::memory_order_release);
    rewind_.EnqueueTapeEdited(atFrame);
    hasUnsavedEdits_.store(true, std::memory_order_release);
    tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);
    return true;
}

bool TasEngine::EditDeleteFrames(std::uint32_t atFrame,
                                 std::uint32_t count,
                                 std::string* outErr) {
    if (count == 0U || count > kTasIpcMaxFrameBatch) {
        if (outErr) *outErr = "Invalid delete frame count";
        return false;
    }
    std::lock_guard<std::mutex> lk(stateMx_);
    if (!IsHotEditAllowedLocked(outErr)) return false;
    const std::uint32_t beforeSz = frames_.size();
    if (!frames_.deleteFrames(atFrame, count)) {
        if (outErr) *outErr = "Delete start frame out of bounds";
        return false;
    }
    const std::uint32_t afterSz   = frames_.size();
    const std::uint32_t actualDel = beforeSz - afterSz;
    const std::uint32_t delEnd    = atFrame + actualDel;
    tapeMarkers_.erase(
        std::remove_if(tapeMarkers_.begin(), tapeMarkers_.end(),
                       [atFrame, delEnd](const TasTapeMarker& m) {
                           return m.frame >= atFrame && m.frame < delEnd;
                       }),
        tapeMarkers_.end());
    for (auto& m : tapeMarkers_) {
        if (m.frame >= delEnd) {
            m.frame -= actualDel;
        }
    }
    if (curFrame_.load(std::memory_order_acquire) > afterSz) {
        curFrame_.store(afterSz, std::memory_order_release);
    }
    frameCount_.store(afterSz, std::memory_order_release);
    rewind_.EnqueueTapeEdited(atFrame);
    hasUnsavedEdits_.store(true, std::memory_order_release);
    tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);
    return true;
}

bool TasEngine::EditTruncateFrames(std::uint32_t newCount, std::string* outErr) {
    std::lock_guard<std::mutex> lk(stateMx_);
    if (!IsHotEditAllowedLocked(outErr)) return false;
    if (!frames_.truncate(newCount)) {
        if (outErr) *outErr = "Truncate count exceeds current tape length";
        return false;
    }
    tapeMarkers_.erase(
        std::remove_if(tapeMarkers_.begin(), tapeMarkers_.end(),
                       [newCount](const TasTapeMarker& m) { return m.frame >= newCount; }),
        tapeMarkers_.end());
    if (curFrame_.load(std::memory_order_acquire) > newCount) {
        curFrame_.store(newCount, std::memory_order_release);
    }
    frameCount_.store(newCount, std::memory_order_release);
    rewind_.EnqueueTapeEdited(newCount);
    hasUnsavedEdits_.store(true, std::memory_order_release);
    tapeEditGen_.fetch_add(1ULL, std::memory_order_release);
    shmDirty_.store(true, std::memory_order_release);
    return true;
}


} // namespace tas
