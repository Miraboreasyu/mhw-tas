// ============================================================================
//  MHW:I 15.23 Standalone TAS Studio — Frame Editing & Undo/Redo Stack
// ============================================================================
#include "studio_app.h"
#include "studio_helpers.h"

#include <algorithm>
#include <cstdio>

namespace studio {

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
    offlineDirty_    = true;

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
                               const std::vector<tas::TasTapeMarker>* restoreMarkers) {
    if (count == 0U || atFrame > frames_.size()) return false;

    std::vector<tas::TasFrame> toInsert(count);
    if (srcOrNull) {
        for (std::uint32_t i = 0U; i < count; ++i) toInsert[i] = srcOrNull[i];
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
                    hasSyncedOnce_ = false;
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
    RecomputeEdgesForRange(atFrame, atFrame + count - 1U);
    if (ipc_.IsConnected()) {
        (void)PushFramesRangeToRemote(
            atFrame, std::min<std::uint32_t>(count + 1U, static_cast<std::uint32_t>(frames_.size()) - atFrame));
    }

    if (recordUndo) {
        UndoEntry entry{};
        entry.kind       = UndoEntry::Kind::Insert;
        entry.startFrame = atFrame;
        entry.afterFrames.assign(frames_.begin() + atFrame, frames_.begin() + atFrame + count);
        undoStack_.push_back(std::move(entry));
        if (undoStack_.size() > kMaxUndoEntries) undoStack_.pop_front();
        redoStack_.clear();
    }

    lastEditedFrame_ = static_cast<std::int32_t>(atFrame + count - 1U);
    offlineDirty_    = true;
    char msg[128]{};
    std::snprintf(msg, sizeof(msg), "Inserted %u frame(s) at F%u (total=%zu)",
                  count, atFrame, frames_.size());
    SetStatusBanner(msg, false);
    return true;
}

bool TasStudioApp::ApplyDelete(std::uint32_t atFrame, std::uint32_t count, bool recordUndo) {
    if (count == 0U || atFrame >= frames_.size()) return false;
    const std::uint32_t actual = std::min<std::uint32_t>(
        count, static_cast<std::uint32_t>(frames_.size()) - atFrame);

    std::vector<tas::TasFrame> removed(frames_.begin() + atFrame, frames_.begin() + atFrame + actual);

    if (ipc_.IsConnected()) {
        constexpr std::uint32_t kBatch = 2048U;
        std::uint32_t remaining = actual;
        std::string msg;
        while (remaining > 0U) {
            const std::uint32_t n = std::min<std::uint32_t>(kBatch, remaining);
            if (!ipc_.DeleteFrames(atFrame, n, &msg)) {
                SetStatusBanner("Remote DeleteFrames failed: " + (msg.empty() ? ipc_.LastError() : msg), true);
                if (remaining < actual) {
                    hasSyncedOnce_ = false;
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
        RecomputeEdgesForRange(atFrame, atFrame);
        if (ipc_.IsConnected()) {
            (void)PushFramesRangeToRemote(
                atFrame, std::min<std::uint32_t>(2U, static_cast<std::uint32_t>(frames_.size()) - atFrame));
        }
    }

    if (recordUndo) {
        UndoEntry entry{};
        entry.kind           = UndoEntry::Kind::Delete;
        entry.startFrame     = atFrame;
        entry.beforeFrames   = std::move(removed);
        entry.removedMarkers = std::move(removedMarkers);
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
    offlineDirty_ = true;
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
    offlineDirty_ = true;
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
            ok = ApplyDelete(e.startFrame, static_cast<std::uint32_t>(e.afterFrames.size()), false);
            break;
        case UndoEntry::Kind::Delete:
        case UndoEntry::Kind::Truncate:
            ok = ApplyInsert(e.startFrame, static_cast<std::uint32_t>(e.beforeFrames.size()),
                             e.beforeFrames.data(), false, &e.removedMarkers);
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
