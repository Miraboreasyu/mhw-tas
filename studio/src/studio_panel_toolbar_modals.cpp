// ============================================================================
//  MHW:I 15.23 Standalone TAS Studio — Toolbar BIQ Bar & Guard Modals
// ============================================================================
#include "studio_app.h"
#include "studio_helpers.h"

#include "imgui.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace studio {

void TasStudioApp::RenderToolbarBiqAndModals(float uiScale) {
    const bool conn  = ipc_.IsConnected();
    const bool dirty = conn
        ? (hasShm_ && ((shm_.flags & (tas::kShmFlagHasUnsavedRec | tas::kShmFlagHasUnsavedEdits)) != 0U))
        : offlineDirty_;

    // ---- Row 3: Better-IN-Q Loadout Picker (Pre-Record & Cross-User Tape Selector) ----
    const bool biqConnected = conn && hasShm_ && ((shm_.flags & tas::kShmFlagBiqConnected) != 0U);
    if (conn && hasShm_ && shm_.mode == 4U && shm_.restartSubStage != 0U) {
        ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f), "[%s]", RestartSubStageLabel(shm_.restartSubStage));
    } else if (!conn) {
        ImGui::TextDisabled("[OFFLINE]");
    } else if (!biqConnected) {
        ImGui::TextColored(ImVec4(0.85f, 0.55f, 0.25f, 1.0f), "[BIQ:OFF]");
    } else if (shm_.biqStage == 1U) {
        ImGui::TextColored(ImVec4(0.30f, 0.92f, 0.45f, 1.0f), "[Hub]");
    } else if (shm_.biqStage == 2U) {
        ImGui::TextColored(ImVec4(0.45f, 0.78f, 1.0f, 1.0f), "[Quest]");
    } else {
        ImGui::TextDisabled("[Stage %u]", shm_.biqStage);
    }

    ImGui::SameLine();
    ImGui::Text("BIQ Loadout:");
    ImGui::SameLine();

    const tas::TasIpcBiqSetEntry* selEntry = nullptr;
    for (const auto& s : biqSets_) {
        if (s.id == selectedBiqSetId_) {
            selEntry = &s;
            break;
        }
    }
    char previewBuf[224]{};
    if (selEntry) {
        if (selEntry->quest > 0) {
            std::snprintf(previewBuf, sizeof(previewBuf), "#%d %s [Q:%d Eq:%d Item:#%d]",
                          selEntry->id, selEntry->name, selEntry->quest, selEntry->equip, selEntry->itemStore);
        } else {
            std::snprintf(previewBuf, sizeof(previewBuf), "#%d %s [Eq:%d Item:#%d]",
                          selEntry->id, selEntry->name, selEntry->equip, selEntry->itemStore);
        }
    } else if (selectedBiqSetId_ > 0) {
        std::snprintf(previewBuf, sizeof(previewBuf), "#%d (not in local list)", selectedBiqSetId_);
    } else {
        std::snprintf(previewBuf, sizeof(previewBuf), "(None / Keep Current -1)");
    }

    ImGui::BeginDisabled(!conn || !biqConnected);
    const float biqComboW = std::clamp(ImGui::GetContentRegionAvail().x - 180.0f * uiScale,
                                       175.0f * uiScale, 300.0f * uiScale);
    ImGui::SetNextItemWidth(biqComboW);
    if (ImGui::BeginCombo("##BiqLoadout", previewBuf)) {
        if (ImGui::Selectable("(None / Keep Current -1)", selectedBiqSetId_ == tas::kBiqSetSkip)) {
            selectedBiqSetId_ = tas::kBiqSetSkip;
            biqUserPicked_    = true;
        }
        if (!biqSets_.empty()) {
            ImGui::Separator();
            for (const auto& s : biqSets_) {
                char qTag[24]{};
                if (s.quest > 0) std::snprintf(qTag, sizeof(qTag), "Q:%d ", s.quest);
                char itemLbl[288]{};
                if (s.foodName[0] != '\0') {
                    std::snprintf(itemLbl, sizeof(itemLbl), "#%d %s  (%sEq:%d Item:#%d Food:%s)##biq_%d",
                                  s.id, s.name, qTag, s.equip, s.itemStore, s.foodName, s.id);
                } else if (s.food >= 0) {
                    std::snprintf(itemLbl, sizeof(itemLbl), "#%d %s  (%sEq:%d Item:#%d Food:%d)##biq_%d",
                                  s.id, s.name, qTag, s.equip, s.itemStore, s.food, s.id);
                } else {
                    std::snprintf(itemLbl, sizeof(itemLbl), "#%d %s  (%sEq:%d Item:#%d)##biq_%d",
                                  s.id, s.name, qTag, s.equip, s.itemStore, s.id);
                }
                const bool isSel = (selectedBiqSetId_ == s.id);
                if (ImGui::Selectable(itemLbl, isSel)) {
                    selectedBiqSetId_ = s.id;
                    biqUserPicked_    = true;
                    if (s.quest > 0) {
                        questIdInput_      = static_cast<int>(s.quest);
                        questIdUserEdited_ = false;
                    }
                }
                if (isSel) ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Select a Better-IN-Q loadout BEFORE clicking Rec -r / Play -r / Re-run.\n"
                          "- From Hub: applies loadout first, then departs quest (setId=-1).\n"
                          "- In Quest: unchanged -> fast -1; changed -> resets to Hub, applies, then departs.");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Refresh##Biq")) {
        RefreshBetterInqSets(/*forceAutoMatch=*/false);
        SetStatusBanner("Refreshed Better-IN-Q sets (" + std::to_string(biqSets_.size()) + " found)");
    }
    ImGui::SameLine();
    const bool sameLoadedForBind = conn && hasShm_ &&
                                   (std::strcmp(tapeNameBuf_, shm_.tapeName) == 0) &&
                                   (shm_.totalFrames > 0U);
    const bool canBind = sameLoadedForBind && (shm_.mode == 0U || shm_.mode == 3U);
    ImGui::BeginDisabled(!canBind);
    if (ImGui::SmallButton("Bind to Tape")) {
        const bool dirtyBeforeBind = dirty;
        tas::TasIpcSetTapeBiqReq req{};
        req.setId  = tas::kBiqSetSkip;
        req.foodId = -1;
        if (selEntry) {
            req.setId     = selEntry->id;
            req.equip     = selEntry->equip;
            req.itemStore = selEntry->itemStore;
            req.foodId    = selEntry->food;
            std::snprintf(req.setName,  sizeof(req.setName),  "%s", selEntry->name);
            std::snprintf(req.foodName, sizeof(req.foodName), "%s", selEntry->foodName);
        }
        std::string msg;
        const bool ok = ipc_.SetTapeBiqMeta(req, &msg);
        if (ok) {
            lastSyncedEditGen_ = ipc_.LastRespEditGen();
            (void)ipc_.PollShm(shm_);
            if (shm_.mode == 0U && !dirtyBeforeBind) {
                std::string saveMsg;
                const bool saved = ipc_.SaveTape(tapeNameBuf_, &saveMsg);
                if (saved) {
                    (void)ipc_.PollShm(shm_);
                    branchesDirty_ = true;
                    RefreshSelectedTapeRngHeader(/*force=*/true);
                    if (selEntry) {
                        SetStatusBanner("Bound #" + std::to_string(selEntry->id) + " \"" +
                                        std::string(selEntry->name) + "\" & saved");
                    } else {
                        SetStatusBanner("Cleared tape [betterinq] & saved");
                    }
                } else {
                    SetStatusBanner("Bound loadout in memory, but auto-save failed (" + ipc_.LastError() + "; click Save*)", true);
                }
            } else {
                SetStatusBanner("Tape [betterinq] updated (" + std::string(selEntry ? selEntry->name : "cleared") + "; Ctrl+S to save)");
            }
        } else {
            SetStatusBanner(ipc_.LastError(), true);
        }
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        if (!conn || !hasShm_) {
            ImGui::SetTooltip("Connect to the running game to bind a loadout to the loaded tape.");
        } else if (!sameLoadedForBind) {
            ImGui::SetTooltip("Click Load first to load '%s' before binding a Better-IN-Q loadout to it.", tapeNameBuf_);
        } else if (shm_.mode != 0U && shm_.mode != 3U) {
            ImGui::SetTooltip("Bind to Tape is available only while IDLE or PAUSED.");
        } else {
            ImGui::SetTooltip("Bind the selected local Better-IN-Q loadout (ID, name, equip, item_store, food) into the active tape's [betterinq] metadata.\n"
                              "When IDLE with no unsaved edits/recording, automatically saves to disk.");
        }
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();

    // Right-side Tape [betterinq] Metadata & Cross-User Match Indicator (auto-wraps onto next row if needed)
    const bool previewOtherTape = conn && hasShm_ &&
                                  (std::strcmp(tapeNameBuf_, shm_.tapeName) != 0) &&
                                  hasCachedTapeRng_ && (cachedTapeRngName_ == tapeNameBuf_);
    const std::int32_t tapeSetId    = previewOtherTape ? cachedTapeRngMeta_.biqSetId
                                    : ((conn && hasShm_) ? shm_.tapeBiqSetId     : offlineMeta_.biqSetId);
    const std::int32_t tapeEquip    = previewOtherTape ? cachedTapeRngMeta_.biqEquip
                                    : ((conn && hasShm_) ? shm_.tapeBiqEquip     : offlineMeta_.biqEquip);
    const std::int32_t tapeItem     = previewOtherTape ? cachedTapeRngMeta_.biqItemStore
                                    : ((conn && hasShm_) ? shm_.tapeBiqItemStore : offlineMeta_.biqItemStore);
    const std::int32_t tapeFoodId   = previewOtherTape ? cachedTapeRngMeta_.biqFoodId
                                    : ((conn && hasShm_) ? shm_.tapeBiqFoodId    : offlineMeta_.biqFoodId);
    const std::string  tapeSetName  = previewOtherTape ? cachedTapeRngMeta_.biqSetName
                                    : ((conn && hasShm_) ? std::string(shm_.tapeBiqSetName)  : offlineMeta_.biqSetName);
    const std::string  tapeFoodName = previewOtherTape ? cachedTapeRngMeta_.biqFoodName
                                    : ((conn && hasShm_) ? std::string(shm_.tapeBiqFoodName) : offlineMeta_.biqFoodName);

    if (tapeSetId > 0) {
        char tapeInfoBuf[256]{};
        std::snprintf(tapeInfoBuf, sizeof(tapeInfoBuf), "Tape: #%d \"%s\" [Eq:%d Item:#%d]",
                      tapeSetId,
                      tapeSetName.empty() ? "?" : tapeSetName.c_str(),
                      tapeEquip, tapeItem);
        char badgeBuf[64]{};
        ImVec4 badgeCol = ImVec4(0.65f, 0.65f, 0.65f, 1.0f);
        bool badgeMismatch = false;
        if (!conn || !biqConnected) {
            std::snprintf(badgeBuf, sizeof(badgeBuf), "[saved]");
        } else if (biqMatchState_ == BiqMatchState::Exact) {
            std::snprintf(badgeBuf, sizeof(badgeBuf), "[MATCH]");
            badgeCol = ImVec4(0.30f, 0.92f, 0.45f, 1.0f);
        } else if (biqMatchState_ == BiqMatchState::RemappedByName) {
            std::snprintf(badgeBuf, sizeof(badgeBuf), "[NAME->#%d]", biqMatchedLocalId_);
            badgeCol = ImVec4(0.40f, 0.85f, 1.0f, 1.0f);
        } else if (biqMatchState_ == BiqMatchState::Mismatch) {
            if (biqUserPicked_ && selectedBiqSetId_ > 0) {
                std::snprintf(badgeBuf, sizeof(badgeBuf), "[USING #%d]", selectedBiqSetId_);
                badgeCol = ImVec4(0.40f, 0.85f, 1.0f, 1.0f);
            } else {
                std::snprintf(badgeBuf, sizeof(badgeBuf), "[MISMATCH - pick local loadout!]");
                badgeCol      = ImVec4(1.0f, 0.65f, 0.18f, 1.0f);
                badgeMismatch = true;
            }
        }
        const float neededW = ImGui::CalcTextSize(tapeInfoBuf).x +
                              ImGui::CalcTextSize(badgeBuf).x + 20.0f * uiScale;
        SameLineOrWrap(neededW, uiScale);
        ImGui::TextUnformatted(tapeInfoBuf);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Recorded in .mtas [betterinq]:\n"
                              "  set_id     = %d\n"
                              "  set_name   = %s\n"
                              "  equip      = %d\n"
                              "  item_store = %d\n"
                              "  food       = %d (%s)",
                              tapeSetId, tapeSetName.empty() ? "(none)" : tapeSetName.c_str(),
                              tapeEquip, tapeItem, tapeFoodId,
                              tapeFoodName.empty() ? "-" : tapeFoodName.c_str());
        }
        if (badgeBuf[0] != '\0') {
            ImGui::SameLine();
            if (!conn || !biqConnected) {
                ImGui::TextDisabled("%s", badgeBuf);
            } else {
                ImGui::TextColored(badgeCol, "%s", badgeBuf);
                if (badgeMismatch && ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("This .mtas was recorded with Better-IN-Q set #%d \"%s\" (Eq:%d, Item:#%d, Food:%d),\n"
                                      "which does not exist in your local Better-IN-Q sets.\n"
                                      "Create your matching loadout in-game and select it in the BIQ Loadout dropdown!",
                                      tapeSetId, tapeSetName.c_str(), tapeEquip, tapeItem, tapeFoodId);
                }
            }
        }
    } else if (selEntry) {
        char selInfoBuf[256]{};
        std::snprintf(selInfoBuf, sizeof(selInfoBuf), "Rec/Run will use #%d \"%s\" (Eq:%d Item:#%d)",
                      selEntry->id, selEntry->name, selEntry->equip, selEntry->itemStore);
        SameLineOrWrap(ImGui::CalcTextSize(selInfoBuf).x + 12.0f * uiScale, uiScale);
        ImGui::TextColored(ImVec4(0.55f, 0.88f, 0.62f, 1.0f), "%s", selInfoBuf);
    } else {
        const char* noneTxt = "Tape Loadout: (none)";
        SameLineOrWrap(ImGui::CalcTextSize(noneTxt).x + 12.0f * uiScale, uiScale);
        ImGui::TextDisabled("%s", noneTxt);
    }

    // ---- Safety Modal 1: Recording Over Existing Tape Guardrail (Default = Safe Copy!) ----
    if (openRecGuardModal_) {
        ImGui::OpenPopup("Confirm Record (Existing Tape)##RecGuardModal");
        openRecGuardModal_ = false;
    }
    if (ImGui::BeginPopupModal("Confirm Record (Existing Tape)##RecGuardModal", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f),
                           "Tape '%s.mtas' already exists on disk!", recGuardOrigName_.c_str());
        if (recGuardOrigFrames_ > 0U) {
            ImGui::Text("Existing file: %u frames (%.2fs @ %.0f FPS)",
                        recGuardOrigFrames_,
                        static_cast<double>(recGuardOrigFrames_) / static_cast<double>(recGuardOrigFps_),
                        static_cast<double>(recGuardOrigFps_));
        }
        ImGui::Separator();
        ImGui::Text("Recommended — record into a new copy (keeps original untouched):");
        ImGui::SetNextItemWidth(260.0f * uiScale);
        ImGui::InputText("##RecCopyName", recGuardCopyBuf_, sizeof(recGuardCopyBuf_));
        ImGui::Spacing();

        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.56f, 0.32f, 1.0f));
        if (ImGui::Button("Record as New Copy")) {
            const std::string cleanCopy = SanitizeBranchNameStudio(recGuardCopyBuf_);
            if (!cleanCopy.empty()) {
                LaunchRecordDirect(cleanCopy.c_str());
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::PopStyleColor();
        ImGui::SetItemDefaultFocus();

        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.72f, 0.20f, 0.20f, 1.0f));
        char ovLbl[128]{};
        std::snprintf(ovLbl, sizeof(ovLbl), "Overwrite '%s' (auto-backup to tas\\backups\\)", recGuardOrigName_.c_str());
        if (ImGui::Button(ovLbl)) {
            LaunchRecordDirect(recGuardOrigName_.c_str());
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopStyleColor();
        ImGui::EndPopup();
    }

    // ---- Safety Modal 2: Rolling Tape Backup Browser & One-Click Restore ----
    if (openBackupsModal_) {
        ImGui::OpenPopup("Tape Backups (tas\\backups\\)##BackupsModal");
        openBackupsModal_ = false;
    }
    ImGui::SetNextWindowSize(ImVec2(560.0f * uiScale, 360.0f * uiScale), ImGuiCond_FirstUseEver);
    if (ImGui::BeginPopupModal("Tape Backups (tas\\backups\\)##BackupsModal", nullptr)) {
        ImGui::TextDisabled("Automatic snapshots saved before any overwrite (newest 20 per tape).");
        ImGui::SameLine();
        if (ImGui::SmallButton("Refresh##Bk")) {
            ScanBackups();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Close##Bk") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::Separator();

        if (backups_.empty()) {
            ImGui::TextDisabled("No backups found in %s\\backups\\ yet.", tasDir_.c_str());
        } else if (ImGui::BeginTable("##BackupsTbl", 5,
                                     ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg |
                                     ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingFixedFit,
                                     ImVec2(0.0f, -1.0f))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Saved At", ImGuiTableColumnFlags_WidthFixed, 136.0f * uiScale);
            ImGui::TableSetupColumn("Tape",     ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Frames",   ImGuiTableColumnFlags_WidthFixed, 84.0f * uiScale);
            ImGui::TableSetupColumn("FP",       ImGuiTableColumnFlags_WidthFixed, 34.0f * uiScale);
            ImGui::TableSetupColumn("Action",   ImGuiTableColumnFlags_WidthFixed, 68.0f * uiScale);
            ImGui::TableHeadersRow();

            int restoreIdx = -1;
            for (std::size_t i = 0U; i < backups_.size(); ++i) {
                const auto& bk = backups_[i];
                ImGui::TableNextRow();
                ImGui::PushID(static_cast<int>(i));
                ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(bk.timestampLabel.c_str());
                ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(bk.origTapeName.c_str());
                ImGui::TableSetColumnIndex(2); ImGui::Text("%u (%.0f)", bk.totalFrames, static_cast<double>(bk.tapeFps));
                ImGui::TableSetColumnIndex(3); ImGui::TextUnformatted(bk.hasFp ? "yes" : "-");
                ImGui::TableSetColumnIndex(4);
                if (ImGui::SmallButton("Restore")) {
                    restoreIdx = static_cast<int>(i);
                }
                ImGui::PopID();
            }
            ImGui::EndTable();

            if (restoreIdx >= 0 && static_cast<std::size_t>(restoreIdx) < backups_.size()) {
                const BackupEntry chosen = backups_[static_cast<std::size_t>(restoreIdx)];
                if (RestoreBackupEntry(chosen)) {
                    ImGui::CloseCurrentPopup();
                }
            }
        }
        ImGui::EndPopup();
    }
}

} // namespace studio
