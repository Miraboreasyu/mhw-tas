// ============================================================================
//  MHW:I 15.23 Standalone TAS Studio — Frame Editing & Undo/Redo Stack
// ============================================================================
#include "studio_app.h"
#include "studio_helpers.h"

#include <algorithm>
#include <cstdio>

namespace studio {

void TasStudioApp::RecomputeEdgesForRange(std::uint32_t firstFrame,
                                          std::uint32_t lastFrame,
                                          std::uint8_t edgeMask) {
    if (frames_.empty() || edgeMask == kEdgeRecomputeNone) return;
    constexpr std::uint32_t kHotbarShift       = 14U;
    constexpr std::uint16_t kHotbarMask12      = 0x0FFFU;
    constexpr std::uint32_t kHotbarShiftedMask = 0x03FFC000U;
    const std::uint32_t maxIdx = static_cast<std::uint32_t>(frames_.size()) - 1U;
    const std::uint32_t start  = std::min(firstFrame, maxIdx);
    const std::uint32_t end    = (lastFrame < maxIdx) ? (lastFrame + 1U) : maxIdx;
    for (std::uint32_t i = start; i <= end; ++i) {
        const tas::TasFrame* prev = (i > 0U) ? &frames_[i - 1U] : nullptr;
        tas::TasFrame&       cur  = frames_[i];

        if ((edgeMask & kEdgeRecomputePad) != 0U) {
            const std::uint32_t prevP0 = prev ? prev->pad[0].on : 0U;
            const std::uint32_t prevP1 = prev ? prev->pad[1].on : 0U;
            cur.pad[0].trg = cur.pad[0].on & ~prevP0;
            cur.pad[0].rel = (~cur.pad[0].on) & prevP0;
            cur.pad[0].rep = cur.pad[0].trg;
            cur.pad[1].trg = cur.pad[1].on & ~prevP1;
            cur.pad[1].rel = (~cur.pad[1].on) & prevP1;
            cur.pad[1].rep = cur.pad[1].trg;
        }

        const std::uint16_t prevHotbar = prev
            ? static_cast<std::uint16_t>(
                  (prev->kbmHotbarOn | ((prev->kbm.plOn[1] >> kHotbarShift) & kHotbarMask12)) & kHotbarMask12)
            : 0U;

        if ((edgeMask & kEdgeRecomputeKbm) != 0U) {
            const bool prevHasFull = prev && ((prev->flags & tas::kTasFrameFlagHasKbmFull) != 0U);
            const bool curHasFull  = ((cur.flags & tas::kTasFrameFlagHasKbmFull) != 0U) ||
                                     cur.activeDevice != 0U ||
                                     tas::TasKbmStatePlAny(cur.kbm) ||
                                     tas::TasKbmStateUiAny(cur.kbm);
            if (curHasFull) {
                for (int w = 0; w < 4; ++w) {
                    std::uint32_t prevOn = prev ? prev->kbm.plOn[w] : 0U;
                    if (w == 1 && prev) {
                        prevOn |= (static_cast<std::uint32_t>(prevHotbar) << kHotbarShift);
                    }
                    cur.kbm.plTrig[w] = cur.kbm.plOn[w] & ~prevOn;
                    cur.kbm.plRel[w]  = (~cur.kbm.plOn[w]) & prevOn;
                    cur.kbm.plRep[w]  = cur.kbm.plTrig[w];
                }
                const std::uint64_t prevUi = prev ? prev->kbm.uiOn : 0ULL;
                cur.kbm.uiTrig = cur.kbm.uiOn & ~prevUi;
                cur.kbm.uiRel  = (~cur.kbm.uiOn) & prevUi;
                cur.kbm.uiRep  = cur.kbm.uiTrig;

                cur.kbmHotbarOn   = static_cast<std::uint16_t>((cur.kbm.plOn[1]   >> kHotbarShift) & kHotbarMask12);
                cur.kbmHotbarTrig = static_cast<std::uint16_t>((cur.kbm.plTrig[1] >> kHotbarShift) & kHotbarMask12);
                cur.kbmHotbarRel  = static_cast<std::uint16_t>((cur.kbm.plRel[1]  >> kHotbarShift) & kHotbarMask12);
                cur.kbmHotbarRep  = static_cast<std::uint16_t>((cur.kbm.plRep[1]  >> kHotbarShift) & kHotbarMask12);
                if ((cur.kbmHotbarOn | cur.kbmHotbarTrig | cur.kbmHotbarRel | cur.kbmHotbarRep) != 0U) {
                    cur.flags |= tas::kTasFrameFlagHasKbm;
                } else {
                    cur.flags &= static_cast<std::uint8_t>(~tas::kTasFrameFlagHasKbm);
                }
                if (cur.activeDevice != 0U || tas::TasKbmStatePlAny(cur.kbm) || tas::TasKbmStateUiAny(cur.kbm)) {
                    cur.flags |= tas::kTasFrameFlagHasKbmFull;
                } else {
                    cur.flags &= static_cast<std::uint8_t>(~tas::kTasFrameFlagHasKbmFull);
                }
            } else {
                cur.kbmHotbarTrig = static_cast<std::uint16_t>(cur.kbmHotbarOn & ~prevHotbar);
                cur.kbmHotbarRel  = static_cast<std::uint16_t>((~cur.kbmHotbarOn) & prevHotbar);
                cur.kbmHotbarRep  = cur.kbmHotbarTrig;
                bool hasNonHotbarRel = false;
                for (int w = 0; w < 4; ++w) {
                    cur.kbm.plOn[w]   = 0U;
                    cur.kbm.plTrig[w] = 0U;
                    cur.kbm.plRep[w]  = 0U;
                    std::uint32_t rel = prevHasFull ? prev->kbm.plOn[w] : 0U;
                    if (w == 1) rel &= ~kHotbarShiftedMask;
                    cur.kbm.plRel[w] = rel;
                    if (rel != 0U) hasNonHotbarRel = true;
                }
                cur.kbm.uiOn   = 0ULL;
                cur.kbm.uiTrig = 0ULL;
                cur.kbm.uiRel  = prevHasFull ? prev->kbm.uiOn : 0ULL;
                cur.kbm.uiRep  = 0ULL;
                if (cur.kbm.uiRel != 0ULL) hasNonHotbarRel = true;

                if (hasNonHotbarRel) {
                    cur.kbm.plOn[1]   |= (static_cast<std::uint32_t>(cur.kbmHotbarOn)   << kHotbarShift);
                    cur.kbm.plTrig[1] |= (static_cast<std::uint32_t>(cur.kbmHotbarTrig) << kHotbarShift);
                    cur.kbm.plRel[1]  |= (static_cast<std::uint32_t>(cur.kbmHotbarRel)  << kHotbarShift);
                    cur.kbm.plRep[1]  |= (static_cast<std::uint32_t>(cur.kbmHotbarRep)  << kHotbarShift);
                    cur.flags |= tas::kTasFrameFlagHasKbmFull;
                } else {
                    cur.flags &= static_cast<std::uint8_t>(~tas::kTasFrameFlagHasKbmFull);
                }
                if ((cur.kbmHotbarOn | cur.kbmHotbarTrig | cur.kbmHotbarRel | cur.kbmHotbarRep) != 0U) {
                    cur.flags |= tas::kTasFrameFlagHasKbm;
                } else {
                    cur.flags &= static_cast<std::uint8_t>(~tas::kTasFrameFlagHasKbm);
                }
            }
        } else if ((edgeMask & kEdgeRecomputeHotbar) != 0U) {
            cur.kbmHotbarTrig = static_cast<std::uint16_t>(cur.kbmHotbarOn & ~prevHotbar);
            cur.kbmHotbarRel  = static_cast<std::uint16_t>((~cur.kbmHotbarOn) & prevHotbar);
            cur.kbmHotbarRep  = cur.kbmHotbarTrig;
            if ((cur.flags & tas::kTasFrameFlagHasKbmFull) != 0U) {
                cur.kbm.plOn[1]   = (cur.kbm.plOn[1]   & ~kHotbarShiftedMask) | (static_cast<std::uint32_t>(cur.kbmHotbarOn)   << kHotbarShift);
                cur.kbm.plTrig[1] = (cur.kbm.plTrig[1] & ~kHotbarShiftedMask) | (static_cast<std::uint32_t>(cur.kbmHotbarTrig) << kHotbarShift);
                cur.kbm.plRel[1]  = (cur.kbm.plRel[1]  & ~kHotbarShiftedMask) | (static_cast<std::uint32_t>(cur.kbmHotbarRel)  << kHotbarShift);
                cur.kbm.plRep[1]  = (cur.kbm.plRep[1]  & ~kHotbarShiftedMask) | (static_cast<std::uint32_t>(cur.kbmHotbarRep)  << kHotbarShift);
            }
            if ((cur.kbmHotbarOn | cur.kbmHotbarTrig | cur.kbmHotbarRel | cur.kbmHotbarRep) != 0U) {
                cur.flags |= tas::kTasFrameFlagHasKbm;
            } else {
                cur.flags &= static_cast<std::uint8_t>(~tas::kTasFrameFlagHasKbm);
            }
        }

        if ((edgeMask & kEdgeRecomputeMouse) != 0U) {
            const std::uint32_t prevMPl = prev ? prev->mouse.plOn : 0U;
            const std::uint32_t prevMUi = prev ? prev->mouse.uiOn : 0U;
            cur.mouse.plTrig = cur.mouse.plOn & ~prevMPl;
            cur.mouse.plRel  = (~cur.mouse.plOn) & prevMPl;
            cur.mouse.plRep  = cur.mouse.plTrig;
            cur.mouse.uiTrig = cur.mouse.uiOn & ~prevMUi;
            cur.mouse.uiRel  = (~cur.mouse.uiOn) & prevMUi;
            cur.mouse.uiRep  = cur.mouse.uiTrig;
            if (tas::TasMouseStatePlAny(cur.mouse) || tas::TasMouseStateUiAny(cur.mouse)) {
                cur.flags |= tas::kTasFrameFlagHasMouse;
            } else {
                cur.flags &= static_cast<std::uint8_t>(~tas::kTasFrameFlagHasMouse);
            }
        }
    }
}

bool TasStudioApp::PushFramesRangeToRemote(std::uint32_t startFrame, std::uint32_t count) {
    if (!ipc_.IsConnected()) return true;
    if (count == 0U || startFrame >= frames_.size()) return true;
    const std::uint32_t clamped = std::min<std::uint32_t>(
        count, static_cast<std::uint32_t>(frames_.size()) - startFrame);
    constexpr std::uint32_t kBatch = 2048U;
    std::uint32_t done = 0U;
    std::string msg;
    while (done < clamped) {
        const std::uint32_t n = std::min<std::uint32_t>(kBatch, clamped - done);
        if (!ipc_.SetFramesRange(startFrame + done, frames_.data() + startFrame + done, n, &msg)) {
            if (done > 0U) {
                hasSyncedOnce_     = false;
                lastSyncedEditGen_ = 0ULL;
            }
            SetStatusBanner("Remote SetFramesRange failed: " + (msg.empty() ? ipc_.LastError() : msg), true);
            return false;
        }
        lastSyncedEditGen_ = ipc_.LastRespEditGen();
        done += n;
    }
    return true;
}

bool TasStudioApp::ApplyFrameEdit(std::uint32_t startFrame,
                                  const std::vector<tas::TasFrame>& newFrames,
                                  bool recordUndo,
                                  bool recomputeEdges,
                                  std::uint8_t edgeMask) {
    if (newFrames.empty() || startFrame >= frames_.size()) return false;
    const std::uint32_t count = std::min<std::uint32_t>(
        static_cast<std::uint32_t>(newFrames.size()),
        static_cast<std::uint32_t>(frames_.size()) - startFrame);

    const std::uint8_t activeMask = recomputeEdges ? edgeMask : static_cast<std::uint8_t>(kEdgeRecomputeNone);
    const std::uint32_t snapCount = (activeMask != kEdgeRecomputeNone)
        ? std::min<std::uint32_t>(count + 1U, static_cast<std::uint32_t>(frames_.size()) - startFrame)
        : count;

    std::vector<tas::TasFrame> beforeSnap(frames_.begin() + startFrame, frames_.begin() + startFrame + snapCount);
    for (std::uint32_t i = 0U; i < count; ++i) {
        frames_[startFrame + i] = newFrames[i];
    }
    if (activeMask != kEdgeRecomputeNone) {
        RecomputeEdgesForRange(startFrame, startFrame + count - 1U, activeMask);
    }

    if (!PushFramesRangeToRemote(startFrame, snapCount)) {
        // Roll back local frames so Studio stays in sync with remote engine
        for (std::uint32_t i = 0U; i < snapCount; ++i) {
            frames_[startFrame + i] = beforeSnap[i];
        }
        return false;
    }

    if (recordUndo) {
        UndoEntry entry{};
        entry.kind           = UndoEntry::Kind::ReplaceRange;
        entry.startFrame     = startFrame;
        entry.recomputeEdges = recomputeEdges;
        entry.beforeFrames   = std::move(beforeSnap);
        entry.afterFrames.assign(frames_.begin() + startFrame, frames_.begin() + startFrame + snapCount);
        undoStack_.push_back(std::move(entry));
        if (undoStack_.size() > kMaxUndoEntries) undoStack_.pop_front();
        redoStack_.clear();
    }

    lastEditedFrame_ = static_cast<std::int32_t>(startFrame + count - 1U);
    if (!ipc_.IsConnected()) offlineDirty_ = true;

    char msg[128]{};
    std::snprintf(msg, sizeof(msg), "Edited F%u..F%u (%u frame%s)",
                  startFrame, startFrame + count - 1U, count, (count == 1U) ? "" : "s");
    SetStatusBanner(msg, false);
    return true;
}

bool TasStudioApp::ApplyInsert(std::uint32_t atFrame,
                               std::uint32_t count,
                               const tas::TasFrame* srcOrNull,
                               bool recordUndo,
                               const std::vector<tas::TasTapeMarker>* restoreMarkers,
                               bool recomputeEdges,
                               const std::vector<tas::TasFrame>* restoreSuffix) {
    if (count == 0U || atFrame > frames_.size()) return false;

    std::vector<tas::TasFrame> toInsert(count);
    if (srcOrNull) {
        for (std::uint32_t i = 0U; i < count; ++i) toInsert[i] = srcOrNull[i];
    }

    std::vector<tas::TasFrame> beforeSuffix;
    if (recordUndo && atFrame < frames_.size()) {
        beforeSuffix.push_back(frames_[atFrame]);
    }

    if (ipc_.IsConnected()) {
        constexpr std::uint32_t kBatch = 2048U;
        std::uint32_t done = 0U;
        std::string msg;
        while (done < count) {
            const std::uint32_t n = std::min<std::uint32_t>(kBatch, count - done);
            const tas::TasFrame* ptr = srcOrNull ? (toInsert.data() + done) : nullptr;
            if (!ipc_.InsertFrames(atFrame + done, n, ptr, &msg)) {
                SetStatusBanner("Remote InsertFrames failed: " + (msg.empty() ? ipc_.LastError() : msg), true);
                if (done > 0U) {
                    hasSyncedOnce_     = false;
                    lastSyncedEditGen_ = 0ULL;
                }
                return false;
            }
            lastSyncedEditGen_ = ipc_.LastRespEditGen();
            done += n;
        }
    }

    frames_.insert(frames_.begin() + atFrame, toInsert.begin(), toInsert.end());
    for (auto& mk : markers_) {
        if (mk.frame >= atFrame) mk.frame += count;
    }
    if (restoreMarkers && !restoreMarkers->empty()) {
        for (const auto& rmk : *restoreMarkers) {
            if (ipc_.IsConnected()) {
                if (ipc_.SetMarker(rmk.frame, rmk.name.c_str())) {
                    lastSyncedEditGen_ = ipc_.LastRespEditGen();
                }
            }
            markers_.push_back(rmk);
        }
        std::sort(markers_.begin(), markers_.end(),
                  [](const tas::TasTapeMarker& a, const tas::TasTapeMarker& b) {
                      if (a.frame != b.frame) return a.frame < b.frame;
                      return a.name < b.name;
                  });
    }
    if (recomputeEdges) {
        RecomputeEdgesForRange(atFrame, atFrame + count - 1U);
        if (ipc_.IsConnected()) {
            const std::uint32_t pushCount = std::min<std::uint32_t>(
                count + 1U, static_cast<std::uint32_t>(frames_.size()) - atFrame);
            if (!PushFramesRangeToRemote(atFrame, pushCount)) {
                hasSyncedOnce_     = false;
                lastSyncedEditGen_ = 0ULL;
            }
        }
    } else if (restoreSuffix && !restoreSuffix->empty()) {
        const std::uint32_t suffixStart = atFrame + count;
        if (suffixStart < frames_.size()) {
            const std::uint32_t nRestore = std::min<std::uint32_t>(
                static_cast<std::uint32_t>(restoreSuffix->size()),
                static_cast<std::uint32_t>(frames_.size()) - suffixStart);
            for (std::uint32_t i = 0U; i < nRestore; ++i) {
                frames_[suffixStart + i] = (*restoreSuffix)[i];
            }
            if (ipc_.IsConnected() && nRestore > 0U) {
                if (!PushFramesRangeToRemote(suffixStart, nRestore)) {
                    hasSyncedOnce_     = false;
                    lastSyncedEditGen_ = 0ULL;
                }
            }
        }
    }

    if (recordUndo) {
        UndoEntry entry{};
        entry.kind               = UndoEntry::Kind::Insert;
        entry.startFrame         = atFrame;
        entry.recomputeEdges     = recomputeEdges;
        entry.beforeSuffixFrames = std::move(beforeSuffix);
        entry.afterFrames.assign(frames_.begin() + atFrame, frames_.begin() + atFrame + count);
        undoStack_.push_back(std::move(entry));
        if (undoStack_.size() > kMaxUndoEntries) undoStack_.pop_front();
        redoStack_.clear();
    }

    lastEditedFrame_ = static_cast<std::int32_t>(atFrame + count - 1U);
    if (!ipc_.IsConnected()) offlineDirty_ = true;
    char msg[128]{};
    std::snprintf(msg, sizeof(msg), "Inserted %u frame(s) at F%u (total=%zu)",
                  count, atFrame, frames_.size());
    SetStatusBanner(msg, false);
    return true;
}

bool TasStudioApp::ApplyDelete(std::uint32_t atFrame,
                               std::uint32_t count,
                               bool recordUndo,
                               bool recomputeEdges,
                               const std::vector<tas::TasFrame>* restoreSuffix) {
    if (count == 0U || atFrame >= frames_.size()) return false;
    const std::uint32_t actual = std::min<std::uint32_t>(
        count, static_cast<std::uint32_t>(frames_.size()) - atFrame);

    std::vector<tas::TasFrame> removed(frames_.begin() + atFrame, frames_.begin() + atFrame + actual);
    std::vector<tas::TasFrame> beforeSuffix;
    if (recordUndo && (atFrame + actual) < frames_.size()) {
        const std::uint32_t sufAvail = static_cast<std::uint32_t>(frames_.size()) - (atFrame + actual);
        const std::uint32_t sufCount = std::min<std::uint32_t>(2U, sufAvail);
        beforeSuffix.assign(frames_.begin() + atFrame + actual,
                            frames_.begin() + atFrame + actual + sufCount);
    }

    if (ipc_.IsConnected()) {
        constexpr std::uint32_t kBatch = 2048U;
        std::uint32_t remaining = actual;
        std::string msg;
        while (remaining > 0U) {
            const std::uint32_t n = std::min<std::uint32_t>(kBatch, remaining);
            if (!ipc_.DeleteFrames(atFrame, n, &msg)) {
                SetStatusBanner("Remote DeleteFrames failed: " + (msg.empty() ? ipc_.LastError() : msg), true);
                if (remaining < actual) {
                    hasSyncedOnce_     = false;
                    lastSyncedEditGen_ = 0ULL;
                }
                return false;
            }
            lastSyncedEditGen_ = ipc_.LastRespEditGen();
            remaining -= n;
        }
    }

    frames_.erase(frames_.begin() + atFrame, frames_.begin() + atFrame + actual);
    const std::uint32_t delEnd = atFrame + actual;
    std::vector<tas::TasTapeMarker> removedMarkers;
    for (const auto& m : markers_) {
        if (m.frame >= atFrame && m.frame < delEnd) {
            removedMarkers.push_back(m);
        }
    }
    markers_.erase(
        std::remove_if(markers_.begin(), markers_.end(),
                       [atFrame, delEnd](const tas::TasTapeMarker& m) {
                           return m.frame >= atFrame && m.frame < delEnd;
                       }),
        markers_.end());
    for (auto& m : markers_) {
        if (m.frame >= delEnd) m.frame -= actual;
    }
    if (atFrame < frames_.size()) {
        if (recomputeEdges) {
            RecomputeEdgesForRange(atFrame, atFrame);
            if (ipc_.IsConnected()) {
                if (!PushFramesRangeToRemote(
                        atFrame, std::min<std::uint32_t>(2U, static_cast<std::uint32_t>(frames_.size()) - atFrame))) {
                    hasSyncedOnce_     = false;
                    lastSyncedEditGen_ = 0ULL;
                }
            }
        } else if (restoreSuffix && !restoreSuffix->empty()) {
            const std::uint32_t nRestore = std::min<std::uint32_t>(
                static_cast<std::uint32_t>(restoreSuffix->size()),
                static_cast<std::uint32_t>(frames_.size()) - atFrame);
            for (std::uint32_t i = 0U; i < nRestore; ++i) {
                frames_[atFrame + i] = (*restoreSuffix)[i];
            }
            if (ipc_.IsConnected() && nRestore > 0U) {
                if (!PushFramesRangeToRemote(atFrame, nRestore)) {
                    hasSyncedOnce_     = false;
                    lastSyncedEditGen_ = 0ULL;
                }
            }
        }
    }

    if (recordUndo) {
        UndoEntry entry{};
        entry.kind               = UndoEntry::Kind::Delete;
        entry.startFrame         = atFrame;
        entry.recomputeEdges     = recomputeEdges;
        entry.beforeFrames       = std::move(removed);
        entry.beforeSuffixFrames = std::move(beforeSuffix);
        entry.removedMarkers     = std::move(removedMarkers);
        undoStack_.push_back(std::move(entry));
        if (undoStack_.size() > kMaxUndoEntries) undoStack_.pop_front();
        redoStack_.clear();
    }

    if (!frames_.empty()) {
        const std::int32_t maxIdx = static_cast<std::int32_t>(frames_.size()) - 1;
        selStart_        = std::clamp(selStart_, 0, maxIdx);
        selEnd_          = std::clamp(selEnd_, selStart_, maxIdx);
        lastEditedFrame_ = std::clamp(static_cast<std::int32_t>(atFrame), 0, maxIdx);
    } else {
        selStart_ = selEnd_ = lastEditedFrame_ = 0;
    }
    if (!ipc_.IsConnected()) offlineDirty_ = true;
    char msg[128]{};
    std::snprintf(msg, sizeof(msg), "Deleted %u frame(s) at F%u (total=%zu)",
                  actual, atFrame, frames_.size());
    SetStatusBanner(msg, false);
    return true;
}

bool TasStudioApp::ApplyTruncate(std::uint32_t newCount, bool recordUndo) {
    if (newCount >= frames_.size()) return false;
    std::vector<tas::TasFrame> tail(frames_.begin() + newCount, frames_.end());

    if (ipc_.IsConnected()) {
        std::string msg;
        if (!ipc_.TruncateFrames(newCount, &msg)) {
            SetStatusBanner("Remote TruncateFrames failed: " + (msg.empty() ? ipc_.LastError() : msg), true);
            return false;
        }
        lastSyncedEditGen_ = ipc_.LastRespEditGen();
    }

    frames_.resize(newCount);
    std::vector<tas::TasTapeMarker> removedMarkers;
    for (const auto& m : markers_) {
        if (m.frame >= newCount) removedMarkers.push_back(m);
    }
    markers_.erase(
        std::remove_if(markers_.begin(), markers_.end(),
                       [newCount](const tas::TasTapeMarker& m) { return m.frame >= newCount; }),
        markers_.end());

    if (recordUndo) {
        UndoEntry entry{};
        entry.kind           = UndoEntry::Kind::Truncate;
        entry.startFrame     = newCount;
        entry.beforeFrames   = std::move(tail);
        entry.removedMarkers = std::move(removedMarkers);
        undoStack_.push_back(std::move(entry));
        if (undoStack_.size() > kMaxUndoEntries) undoStack_.pop_front();
        redoStack_.clear();
    }

    if (!frames_.empty()) {
        const std::int32_t maxIdx = static_cast<std::int32_t>(frames_.size()) - 1;
        selStart_        = std::clamp(selStart_, 0, maxIdx);
        selEnd_          = std::clamp(selEnd_, selStart_, maxIdx);
        lastEditedFrame_ = maxIdx;
    } else {
        selStart_ = selEnd_ = lastEditedFrame_ = 0;
    }
    if (!ipc_.IsConnected()) offlineDirty_ = true;
    char msg[128]{};
    std::snprintf(msg, sizeof(msg), "Truncated tape to %u frames", newCount);
    SetStatusBanner(msg, false);
    return true;
}

void TasStudioApp::PerformUndo() {
    if (undoStack_.empty()) return;
    UndoEntry e = std::move(undoStack_.back());
    bool ok = false;

    switch (e.kind) {
        case UndoEntry::Kind::ReplaceRange:
            ok = ApplyFrameEdit(e.startFrame, e.beforeFrames, false, false);
            break;
        case UndoEntry::Kind::Insert:
            ok = ApplyDelete(e.startFrame, static_cast<std::uint32_t>(e.afterFrames.size()),
                             false, /*recomputeEdges=*/false, &e.beforeSuffixFrames);
            break;
        case UndoEntry::Kind::Delete:
            ok = ApplyInsert(e.startFrame, static_cast<std::uint32_t>(e.beforeFrames.size()),
                             e.beforeFrames.data(), false, &e.removedMarkers,
                             /*recomputeEdges=*/false, &e.beforeSuffixFrames);
            break;
        case UndoEntry::Kind::Truncate:
            ok = ApplyInsert(e.startFrame, static_cast<std::uint32_t>(e.beforeFrames.size()),
                             e.beforeFrames.data(), false, &e.removedMarkers,
                             /*recomputeEdges=*/false, nullptr);
            break;
    }
    if (ok) {
        undoStack_.pop_back();
        redoStack_.push_back(std::move(e));
        SetStatusBanner("Undo applied", false);
    } else {
        // Restore moved entry back onto undoStack_ so no history is lost
        undoStack_.back() = std::move(e);
    }
}

void TasStudioApp::PerformRedo() {
    if (redoStack_.empty()) return;
    UndoEntry e = std::move(redoStack_.back());
    bool ok = false;

    switch (e.kind) {
        case UndoEntry::Kind::ReplaceRange:
            ok = ApplyFrameEdit(e.startFrame, e.afterFrames, false, false);
            break;
        case UndoEntry::Kind::Insert:
            ok = ApplyInsert(e.startFrame, static_cast<std::uint32_t>(e.afterFrames.size()),
                             e.afterFrames.data(), false);
            break;
        case UndoEntry::Kind::Delete:
            ok = ApplyDelete(e.startFrame, static_cast<std::uint32_t>(e.beforeFrames.size()), false);
            break;
        case UndoEntry::Kind::Truncate:
            ok = ApplyTruncate(e.startFrame, false);
            break;
    }
    if (ok) {
        redoStack_.pop_back();
        undoStack_.push_back(std::move(e));
        SetStatusBanner("Redo applied", false);
    } else {
        redoStack_.back() = std::move(e);
    }
}


} // namespace studio
