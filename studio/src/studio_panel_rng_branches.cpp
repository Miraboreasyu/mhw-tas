// ============================================================================
//  MHW:I 15.23 Standalone TAS Studio — RNG, Markers, Branches & Desync Panel
// ============================================================================
#include "studio_app.h"
#include "studio_helpers.h"

#include "imgui.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace studio {

void TasStudioApp::RefreshSelectedTapeRngHeader(bool force) {
    const std::string name = tapeNameBuf_;
    if (!force && name == cachedTapeRngName_) return;
    cachedTapeRngName_ = name;
    hasCachedTapeRng_  = false;
    cachedTapeRngMeta_ = tas::TasTapeMeta{};
    if (name.empty() || tasDir_.empty()) return;

    const std::string path = ResolveMtasPath(tasDir_, name.c_str());
    if (path.empty()) return;
    tas::TasTapeMeta meta{};
    std::vector<tas::TasTapeMarker> mks;
    if (tas::LoadTapeMtasHeaderOnly(path.c_str(), meta, mks, nullptr)) {
        cachedTapeRngMeta_ = std::move(meta);
        hasCachedTapeRng_  = true;
        if (!cachedTapeRngMeta_.rngThkPreset.empty()) {
            std::snprintf(thkPresetBuf_, sizeof(thkPresetBuf_), "%s", cachedTapeRngMeta_.rngThkPreset.c_str());
        }
        if (!cachedTapeRngMeta_.rngCritMode.empty() && cachedTapeRngMeta_.rngCritMode != "vanilla") {
            if (!cachedTapeRngMeta_.rngCritRate.empty() && cachedTapeRngMeta_.rngCritRate != "auto" &&
                cachedTapeRngMeta_.rngCritMode.find(' ') == std::string::npos) {
                std::snprintf(critCmdBuf_, sizeof(critCmdBuf_), "%s %s",
                              cachedTapeRngMeta_.rngCritMode.c_str(), cachedTapeRngMeta_.rngCritRate.c_str());
            } else {
                std::snprintf(critCmdBuf_, sizeof(critCmdBuf_), "%s", cachedTapeRngMeta_.rngCritMode.c_str());
            }
        }
    }
}

void TasStudioApp::RenderRngMarkersDesyncPanel() {
    if (!ImGui::Begin("RNG, Markers & Desync")) {
        ImGui::End();
        return;
    }

    const bool conn = ipc_.IsConnected();
    RefreshSelectedTapeRngHeader(false);

    if (ImGui::BeginTabBar("##RightBottomTabs")) {
        // ---- Tab 1: RNG (MIRA / THK / Crit / Sweetspot) ----
        if (ImGui::BeginTabItem("RNG & Sweetspot")) {
            if (conn && hasShm_) {
                ImGui::Text("Live RNG   : %s | Seed: 0x%016llX",
                            RngModeLabel(shm_.rngMode),
                            static_cast<unsigned long long>(shm_.masterSeed));
                ImGui::Text("Live THK   : %s (seq=%u)",
                            shm_.thkPreset[0] ? shm_.thkPreset : "(off)",
                            static_cast<unsigned>(shm_.telemetry.thkSeq));
                ImGui::Text("Live Crit  : %s  rate=%s (seq=%u)",
                            shm_.critMode[0] ? shm_.critMode : "vanilla",
                            shm_.critRate[0] ? shm_.critRate : "auto",
                            static_cast<unsigned>(shm_.telemetry.critSeq));
                ImGui::Text("Live Swsp  : %s  (mixed=%llu sweet=%llu norm=%llu cur=%llu)",
                            shm_.sweetspotMode[0] ? shm_.sweetspotMode : "vanilla",
                            static_cast<unsigned long long>(shm_.sweetspotStats.mixedTieBreaks),
                            static_cast<unsigned long long>(shm_.sweetspotStats.sweetWins),
                            static_cast<unsigned long long>(shm_.sweetspotStats.normalWins),
                            static_cast<unsigned long long>(shm_.sweetspotStats.seqCursor));
                if (shm_.tapeBiqSetId > 0) {
                    ImGui::Text("Tape BIQ   : #%d \"%s\" (Eq:%d Item:#%d Food:%d %s)",
                                shm_.tapeBiqSetId,
                                shm_.tapeBiqSetName[0] ? shm_.tapeBiqSetName : "?",
                                shm_.tapeBiqEquip, shm_.tapeBiqItemStore,
                                shm_.tapeBiqFoodId,
                                shm_.tapeBiqFoodName[0] ? shm_.tapeBiqFoodName : "-");
                }
                if (hasCachedTapeRng_) {
                    ImGui::Separator();
                    ImGui::TextColored(ImVec4(0.65f, 0.85f, 1.0f, 1.0f),
                                       "Tape [%s.mtas] (F0=%s):",
                                       cachedTapeRngName_.c_str(),
                                       cachedTapeRngMeta_.f0Anchor.empty() ? "post_load" : cachedTapeRngMeta_.f0Anchor.c_str());
                    ImGui::Text("  THK: %s | Crit: %s (%s) | Swsp: %s",
                                cachedTapeRngMeta_.rngThkPreset.empty() ? "(off)" : cachedTapeRngMeta_.rngThkPreset.c_str(),
                                cachedTapeRngMeta_.rngCritMode.empty() ? "vanilla" : cachedTapeRngMeta_.rngCritMode.c_str(),
                                cachedTapeRngMeta_.rngCritRate.empty() ? "auto" : cachedTapeRngMeta_.rngCritRate.c_str(),
                                cachedTapeRngMeta_.rngSweetspotMode.empty() ? "vanilla" : cachedTapeRngMeta_.rngSweetspotMode.c_str());
                    if (ImGui::SmallButton("Apply Tape [rng] -> Game")) {
                        std::string m;
                        const bool ok = ipc_.ApplyTapeRng(cachedTapeRngName_.c_str(), &m);
                        SetStatusBanner(ok ? ("Applied tape [rng]: " + m) : ipc_.LastError(), !ok);
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("Apply THK preset, Crit, and Sweetspot saved in '%s.mtas' to live game.\n"
                                          "(Rec -r also auto-applies saved [rng] for any live field still at default.)",
                                          cachedTapeRngName_.c_str());
                    }
                }

                // Embedded Base64 Scratch Loadout (zero Better-IN-Q / save ownership dependency)
                ImGui::Separator();
                const std::uint8_t eqFlags = shm_.equipFlagsPacked;
                const bool hasEq = (eqFlags & tas::kShmEquipHasEquip) != 0U;
                const bool hasIt = (eqFlags & tas::kShmEquipHasItems) != 0U;
                ImGui::Text("Embedded Tape Loadout:");
                ImGui::SameLine();
                if (hasEq && hasIt) {
                    ImGui::TextColored(ImVec4(0.38f, 0.90f, 0.58f, 1.0f), "[Equip + Items + Radial]");
                } else if (hasEq) {
                    ImGui::TextColored(ImVec4(1.00f, 0.83f, 0.32f, 1.0f), "[Equip only]");
                } else {
                    ImGui::TextDisabled("[None]");
                }
                if (ImGui::SmallButton("Stamp Live -> Tape")) {
                    std::string m;
                    const bool ok = ipc_.StampTapeEquip(nullptr, &m);
                    SetStatusBanner(ok ? ("Stamped loadout: " + m) : ipc_.LastError(), !ok);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Stamp from BIQ -> Tape")) {
                    std::string m;
                    const bool ok = ipc_.StampEquipFromBiq(shm_.tapeBiqSetId > 0 ? shm_.tapeBiqSetId : -1, nullptr, &m);
                    SetStatusBanner(ok ? ("Stamped from BIQ: " + m) : ipc_.LastError(), !ok);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Clear Embedded")) {
                    std::string m;
                    const bool ok = ipc_.SetEquipConfig(-1, -1, -1, -1, /*clearTapeEquip=*/true, &m);
                    SetStatusBanner(ok ? ("Cleared embedded loadout: " + m) : ipc_.LastError(), !ok);
                }
                bool vApply = (eqFlags & tas::kShmEquipApplyEquip) != 0U;
                bool vLay   = (eqFlags & tas::kShmEquipApplyLayered) != 0U;
                bool vItems = (eqFlags & tas::kShmEquipApplyItems) != 0U;
                bool vRec   = (eqFlags & tas::kShmEquipEmbedOnRec) != 0U;
                if (ImGui::Checkbox("Apply##st_eq_apply", &vApply)) {
                    std::string m;
                    const bool ok = ipc_.SetEquipConfig(vApply ? 1 : 0, -1, -1, -1, false, &m);
                    if (!ok) SetStatusBanner(ipc_.LastError(), true);
                }
                ImGui::SameLine();
                if (ImGui::Checkbox("Layered##st_eq_lay", &vLay)) {
                    std::string m;
                    const bool ok = ipc_.SetEquipConfig(-1, vLay ? 1 : 0, -1, -1, false, &m);
                    if (!ok) SetStatusBanner(ipc_.LastError(), true);
                }
                ImGui::SameLine();
                if (ImGui::Checkbox("Items/Radial##st_eq_items", &vItems)) {
                    std::string m;
                    const bool ok = ipc_.SetEquipConfig(-1, -1, vItems ? 1 : 0, -1, false, &m);
                    if (!ok) SetStatusBanner(ipc_.LastError(), true);
                }
                ImGui::SameLine();
                if (ImGui::Checkbox("Embed on Rec##st_eq_rec", &vRec)) {
                    std::string m;
                    const bool ok = ipc_.SetEquipConfig(-1, -1, -1, vRec ? 1 : 0, false, &m);
                    if (!ok) SetStatusBanner(ipc_.LastError(), true);
                }
            } else {
                ImGui::Text("Offline Tape [rng] Metadata:");
                ImGui::BulletText("Seed      : 0x%016llX", static_cast<unsigned long long>(offlineMeta_.rngMasterSeed));
                ImGui::BulletText("THK Preset: %s", offlineMeta_.rngThkPreset.empty() ? "(none)" : offlineMeta_.rngThkPreset.c_str());
                ImGui::BulletText("Crit      : %s (rate=%s)",
                                  offlineMeta_.rngCritMode.empty() ? "vanilla" : offlineMeta_.rngCritMode.c_str(),
                                  offlineMeta_.rngCritRate.c_str());
                ImGui::BulletText("Sweetspot : %s", offlineMeta_.rngSweetspotMode.c_str());
                if (offlineMeta_.biqSetId > 0) {
                    ImGui::BulletText("BetterINQ : #%d \"%s\" (Eq:%d Item:#%d Food:%d %s)",
                                      offlineMeta_.biqSetId, offlineMeta_.biqSetName.c_str(),
                                      offlineMeta_.biqEquip, offlineMeta_.biqItemStore,
                                      offlineMeta_.biqFoodId, offlineMeta_.biqFoodName.c_str());
                } else {
                    ImGui::BulletText("BetterINQ : (none)");
                }
            }

            ImGui::Separator();
            ImGui::Text("Sweetspot Control (刃中运):");
            ImGui::BeginDisabled(!conn);
            if (ImGui::SmallButton("Vanilla")) {
                std::string m;
                const bool ok = ipc_.SetSweetspot("vanilla", &m);
                SetStatusBanner(ok ? m : ipc_.LastError(), !ok);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Always (1.03x)")) {
                std::string m;
                const bool ok = ipc_.SetSweetspot("always", &m);
                SetStatusBanner(ok ? m : ipc_.LastError(), !ok);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Never (1.00x)")) {
                std::string m;
                const bool ok = ipc_.SetSweetspot("never", &m);
                SetStatusBanner(ok ? m : ipc_.LastError(), !ok);
            }

            const float rngUiScale = std::max(0.75f, ImGui::GetFontSize() / 16.0f);
            ImGui::SetNextItemWidth(110.0f * rngUiScale);
            ImGui::InputText("##SwSeq", swspSeqBuf_, sizeof(swspSeqBuf_));
            ImGui::SameLine();
            const char* endOpts[] = { "loop", "hold", "vanilla" };
            ImGui::SetNextItemWidth(76.0f * rngUiScale);
            ImGui::Combo("##SwEnd", &swspSeqEndIdx_, endOpts, 3);
            ImGui::SameLine();
            if (ImGui::SmallButton("Set Seq")) {
                char spec[128]{};
                std::snprintf(spec, sizeof(spec), "seq %s %s", swspSeqBuf_, endOpts[std::clamp(swspSeqEndIdx_, 0, 2)]);
                std::string m;
                const bool ok = ipc_.SetSweetspot(spec, &m);
                SetStatusBanner(ok ? m : ipc_.LastError(), !ok);
            }

            ImGui::SetNextItemWidth(90.0f * rngUiScale);
            ImGui::SliderInt("##SwRate", &swspRatePct_, 0, 100, "%d%%");
            ImGui::SameLine();
            if (ImGui::SmallButton("Set Rate")) {
                char spec[32]{};
                std::snprintf(spec, sizeof(spec), "rate %d", swspRatePct_);
                std::string m;
                const bool ok = ipc_.SetSweetspot(spec, &m);
                SetStatusBanner(ok ? m : ipc_.LastError(), !ok);
            }

            ImGui::Separator();
            ImGui::Text("THK / Crit / Raw MIRA Command:");
            ImGui::SetNextItemWidth(160.0f * rngUiScale);
            ImGui::InputText("##ThkPreset", thkPresetBuf_, sizeof(thkPresetBuf_));
            ImGui::SameLine();
            if (ImGui::SmallButton("Load THK") && thkPresetBuf_[0] != '\0') {
                char cmd[128]{};
                std::snprintf(cmd, sizeof(cmd), "thk preset load %s", thkPresetBuf_);
                std::string m;
                const bool ok = ipc_.ExecMiraCmd(cmd, &m);
                SetStatusBanner(ok ? ("Executed: $rng " + std::string(cmd)) : ipc_.LastError(), !ok);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("THK Off")) {
                std::string m;
                const bool ok = ipc_.ExecMiraCmd("thk preset off", &m);
                SetStatusBanner(ok ? "Executed: $rng thk preset off" : ipc_.LastError(), !ok);
            }

            ImGui::SetNextItemWidth(160.0f * rngUiScale);
            ImGui::InputText("##CritCmd", critCmdBuf_, sizeof(critCmdBuf_));
            ImGui::SameLine();
            if (ImGui::SmallButton("Apply Crit")) {
                char cmd[192]{};
                std::snprintf(cmd, sizeof(cmd), "crit %s", critCmdBuf_);
                std::string m;
                const bool ok = ipc_.ExecMiraCmd(cmd, &m);
                SetStatusBanner(ok ? ("Executed: $rng " + std::string(cmd)) : ipc_.LastError(), !ok);
            }

            ImGui::SetNextItemWidth(-64.0f * rngUiScale);
            ImGui::InputTextWithHint("##MiraRaw", "e.g. tas status / crit always / thk preset off", miraCmdBuf_, sizeof(miraCmdBuf_));
            ImGui::SameLine();
            if (ImGui::SmallButton("Run $rng") && miraCmdBuf_[0] != '\0') {
                std::string m;
                const bool ok = ipc_.ExecMiraCmd(miraCmdBuf_, &m);
                SetStatusBanner(ok ? ("Ran: $rng " + std::string(miraCmdBuf_)) : ipc_.LastError(), !ok);
            }
            ImGui::EndDisabled();
            ImGui::EndTabItem();
        }

        // ---- Tab 2: Markers ----
        if (ImGui::BeginTabItem("Markers")) {
            ImGui::SetNextItemWidth(68.0f);
            ImGui::InputInt("F##MkF", &markerFrameInput_, 0, 0);
            if (markerFrameInput_ < 0) markerFrameInput_ = 0;
            ImGui::SameLine();
            ImGui::SetNextItemWidth(120.0f);
            ImGui::InputText("##MkName", markerNameBuf_, sizeof(markerNameBuf_));
            ImGui::SameLine();
            if (ImGui::SmallButton("Add/Set") && markerNameBuf_[0] != '\0') {
                if (conn) {
                    std::string m;
                    const bool ok = ipc_.SetMarker(static_cast<std::uint32_t>(markerFrameInput_), markerNameBuf_, &m);
                    if (ok) {
                        lastSyncedEditGen_ = ipc_.LastRespEditGen();
                        ipc_.GetMarkers(markers_);
                    }
                    SetStatusBanner(ok ? m : ipc_.LastError(), !ok);
                } else {
                    const std::string clean = SanitizeMarkerNameStudio(markerNameBuf_);
                    if (clean.empty()) {
                        SetStatusBanner("Marker name contains no valid characters", true);
                    } else {
                        bool updated = false;
                        for (auto& mk : markers_) {
                            if (mk.name == clean) {
                                mk.frame = static_cast<std::uint32_t>(markerFrameInput_);
                                updated  = true;
                                break;
                            }
                        }
                        if (!updated) {
                            markers_.push_back(tas::TasTapeMarker{ static_cast<std::uint32_t>(markerFrameInput_), clean });
                        }
                        std::sort(markers_.begin(), markers_.end(),
                                  [](const tas::TasTapeMarker& a, const tas::TasTapeMarker& b) {
                                      if (a.frame != b.frame) return a.frame < b.frame;
                                      return a.name < b.name;
                                  });
                        offlineDirty_ = true;
                    }
                }
            }

            if (ImGui::BeginTable("##MarkersTbl", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
                ImGui::TableSetupColumn("Frame", ImGuiTableColumnFlags_WidthFixed, 68.0f);
                ImGui::TableSetupColumn("Name",  ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Act",   ImGuiTableColumnFlags_WidthFixed, 108.0f);
                ImGui::TableHeadersRow();

                std::string pendingDelete;
                for (std::size_t i = 0U; i < markers_.size(); ++i) {
                    const auto& mk = markers_[i];
                    ImGui::TableNextRow();
                    ImGui::PushID(static_cast<int>(i));
                    ImGui::TableSetColumnIndex(0);
                    ImGui::Text("F%u", mk.frame);
                    ImGui::TableSetColumnIndex(1);
                    if (ImGui::Selectable(mk.name.c_str())) {
                        scrollToFrameReq_  = true;
                        scrollTargetFrame_ = mk.frame;
                        selStart_ = selEnd_ = static_cast<std::int32_t>(mk.frame);
                    }
                    ImGui::TableSetColumnIndex(2);
                    ImGui::BeginDisabled(!conn);
                    if (ImGui::SmallButton("FF")) {
                        std::string m;
                        const bool ok = ipc_.SetFastForward(true, true, mk.frame, mk.name.c_str(), &m);
                        SetStatusBanner(ok ? ("FF -> " + mk.name) : ipc_.LastError(), !ok);
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Del")) {
                        pendingDelete = mk.name;
                    }
                    ImGui::PopID();
                }
                ImGui::EndTable();

                if (!pendingDelete.empty()) {
                    if (conn) {
                        std::string m;
                        const bool ok = ipc_.DeleteMarker(pendingDelete.c_str(), &m);
                        if (ok) {
                            lastSyncedEditGen_ = ipc_.LastRespEditGen();
                            ipc_.GetMarkers(markers_);
                        }
                        SetStatusBanner(ok ? m : ipc_.LastError(), !ok);
                    } else {
                        markers_.erase(
                            std::remove_if(markers_.begin(), markers_.end(),
                                           [&](const tas::TasTapeMarker& x) { return x.name == pendingDelete; }),
                            markers_.end());
                        offlineDirty_ = true;
                    }
                }
            }
            ImGui::EndTabItem();
        }

        // ---- Tab 3: Desync Diagnostics & Live FP Ring ----
        if (ImGui::BeginTabItem("Desync & FP Ring")) {
            const bool hasDiv = conn && hasShm_ && ((shm_.flags & tas::kShmFlagHasDivergence) != 0U);
            const bool canRebase = conn && hasShm_ &&
                shm_.totalFrames > 0U && shm_.recFpCount == shm_.totalFrames &&
                (shm_.mode == 0U || shm_.mode == 3U);

            if (hasDiv) {
                const auto& d = shm_.firstDivergence;
                ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f),
                                   "DESYNC @ F%u [%s] mask=0x%X",
                                   d.frame, DesyncCauseLabel(d.cause), d.diffMask);
                ImGui::SameLine();
                if (ImGui::SmallButton("Jump")) {
                    scrollToFrameReq_  = true;
                    scrollTargetFrame_ = d.frame;
                    selStart_ = selEnd_ = static_cast<std::int32_t>(d.frame);
                }
            } else {
                ImGui::TextColored(ImVec4(0.35f, 0.90f, 0.45f, 1.0f), "0 Desyncs Detected");
            }

            ImGui::SameLine();
            ImGui::BeginDisabled(!canRebase);
            if (canRebase) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.48f, 0.70f, 1.0f));
            if (ImGui::SmallButton("Update Baseline (.fp)")) {
                std::string m;
                const bool ok = ipc_.RebaselineFp(&m);
                if (ok) {
                    branchesDirty_ = true;
                }
                SetStatusBanner(ok ? m : ipc_.LastError(), !ok);
            }
            if (canRebase) ImGui::PopStyleColor();
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                if (canRebase) {
                    ImGui::SetTooltip("Overwrite '%s.fp.bin' with the %u fingerprints captured from this full replay/verify and clear the Desync alert.\n"
                                      "(Previous .fp.bin is automatically backed up to tas\\backups\\ first.)",
                                      shm_.tapeName, shm_.recFpCount);
                } else {
                    ImGui::SetTooltip("Run a full Play -r / FF -r / verify to the end first (captured %u / %u F).",
                                      hasShm_ ? shm_.recFpCount : 0U, hasShm_ ? shm_.totalFrames : 0U);
                }
            }

            if (hasDiv) {
                const auto& d = shm_.firstDivergence;
                if (d.message[0] != '\0') ImGui::TextWrapped("%s", d.message);
                ImGui::Text("Exp: plAct=%u:%u emHp=%.1f emAct=%u thk=%u crit=%u hash=0x%08X",
                            static_cast<unsigned>(d.expected.plActSet), static_cast<unsigned>(d.expected.plActId),
                            static_cast<double>(d.expected.emCurHp), static_cast<unsigned>(d.expected.emActId),
                            static_cast<unsigned>(d.expected.thkSeq), static_cast<unsigned>(d.expected.critSeq),
                            d.expected.stateHash32);
                ImGui::Text("Act: plAct=%u:%u emHp=%.1f emAct=%u thk=%u crit=%u hash=0x%08X",
                            static_cast<unsigned>(d.actual.plActSet), static_cast<unsigned>(d.actual.plActId),
                            static_cast<double>(d.actual.emCurHp), static_cast<unsigned>(d.actual.emActId),
                            static_cast<unsigned>(d.actual.thkSeq), static_cast<unsigned>(d.actual.critSeq),
                            d.actual.stateHash32);
            }

            ImGui::Separator();
            if (conn && hasShm_ && shm_.fpRingWriteCount > 0ULL) {
                const std::uint64_t cnt = std::min<std::uint64_t>(shm_.fpRingWriteCount, 32ULL);
                if (ImGui::BeginTable("##FpRingTbl", 5, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg)) {
                    ImGui::TableSetupColumn("F",      ImGuiTableColumnFlags_WidthFixed, 56.0f);
                    ImGui::TableSetupColumn("PlAct",  ImGuiTableColumnFlags_WidthFixed, 64.0f);
                    ImGui::TableSetupColumn("EmHP",   ImGuiTableColumnFlags_WidthFixed, 68.0f);
                    ImGui::TableSetupColumn("EmAct",  ImGuiTableColumnFlags_WidthFixed, 54.0f);
                    ImGui::TableSetupColumn("Hash32", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableHeadersRow();

                    for (std::uint64_t k = 0ULL; k < cnt; ++k) {
                        const std::uint64_t idx = shm_.fpRingWriteCount - 1ULL - k;
                        const auto& fp = shm_.fpRing[idx % tas::kTasShmFpRingSz];
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0); ImGui::Text("F%u", fp.frame);
                        ImGui::TableSetColumnIndex(1); ImGui::Text("%u:%u", static_cast<unsigned>(fp.plActSet), static_cast<unsigned>(fp.plActId));
                        ImGui::TableSetColumnIndex(2); ImGui::Text("%.0f", static_cast<double>(fp.emCurHp));
                        ImGui::TableSetColumnIndex(3); ImGui::Text("%u", static_cast<unsigned>(fp.emActId));
                        ImGui::TableSetColumnIndex(4); ImGui::Text("0x%08X", fp.stateHash32);
                    }
                    ImGui::EndTable();
                }
            } else {
                ImGui::TextDisabled("Live fingerprint ring empty.");
            }
            ImGui::EndTabItem();
        }

        // ---- Tab 4: Branches & Milestone Comparison ----
        if (ImGui::BeginTabItem("Branches")) {
            if (branchesDirty_) {
                RefreshBranches();
            }

            auto execRenameTapeUi = [&](const std::string& oldRaw, const char* newRaw) -> bool {
                const std::string oldClean = SanitizeTapeNameStudio(oldRaw.c_str());
                const std::string newClean = SanitizeTapeNameStudio(newRaw);
                if (oldClean.empty() || newClean.empty()) {
                    SetStatusBanner("Invalid tape name (use letters/digits/_/- or auto/<name>)", true);
                    return false;
                }
                if (oldClean == newClean) {
                    SetStatusBanner("New tape name is identical to old name", true);
                    return false;
                }
                bool ok = false;
                std::string bannerMsg;
                if (conn) {
                    std::string m;
                    ok = ipc_.RenameTape(oldClean.c_str(), newClean.c_str(), &m);
                    bannerMsg = ok ? (m.empty() ? ("Renamed '" + oldClean + "' -> '" + newClean + "'") : m)
                                   : ipc_.LastError();
                } else {
                    const std::string srcMtas = ResolveMtasPath(tasDir_, oldClean.c_str());
                    const std::string dstMtas = ResolveMtasPath(tasDir_, newClean.c_str());
                    const std::string srcFp   = ResolveFpPath(tasDir_, oldClean.c_str());
                    const std::string dstFp   = ResolveFpPath(tasDir_, newClean.c_str());
                    if (srcMtas.empty() || dstMtas.empty() || !FileExists(srcMtas)) {
                        bannerMsg = "Source tape '" + oldClean + "' does not exist on disk";
                    } else if (FileExists(dstMtas) || (FileExists(srcFp) && FileExists(dstFp))) {
                        bannerMsg = "Target tape '" + newClean + "' already exists";
                    } else {
                        if (IsAutoTapeName(newClean)) {
                            (void)CreateDirectoryUtf8(JoinPath(tasDir_, "auto"));
                        }
                        if (!MoveFileUtf8(srcMtas, dstMtas)) {
                            bannerMsg = "Failed to rename '" + oldClean + ".mtas'";
                        } else {
                            bool fpOk = true;
                            if (!srcFp.empty() && FileExists(srcFp)) {
                                fpOk = !dstFp.empty() && MoveFileUtf8(srcFp, dstFp);
                                if (!fpOk) {
                                    (void)MoveFileUtf8(dstMtas, srcMtas);
                                    bannerMsg = "Failed to rename companion .fp.bin (rolled back)";
                                }
                            }
                            if (fpOk) {
                                ok = true;
                                if (offlineMeta_.branch == oldClean) {
                                    offlineMeta_.branch = newClean;
                                }
                                bannerMsg = "Renamed '" + oldClean + "' -> '" + newClean + "'";
                            }
                        }
                    }
                }
                if (ok) {
                    if (oldClean == tapeNameBuf_) {
                        std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", newClean.c_str());
                        OnTapeSelectionChangedInUi();
                    }
                    if (compareBranchName_ == oldClean) compareBranchName_ = newClean;
                    if (confirmDeleteBranch_ == oldClean) confirmDeleteBranch_.clear();
                    RefreshBranches();
                }
                SetStatusBanner(bannerMsg, !ok);
                return ok;
            };

            ImGui::SetNextItemWidth(140.0f);
            ImGui::InputTextWithHint("##ForkName", "branch / new name", forkNameBuf_, sizeof(forkNameBuf_));
            ImGui::SameLine();
            if (ImGui::SmallButton("Fork / Save")) {
                const std::string clean = SanitizeBranchNameStudio(forkNameBuf_);
                if (clean.empty()) {
                    SetStatusBanner("Invalid branch name (use letters/digits/_/- only)", true);
                } else if (conn) {
                    std::string m;
                    const bool ok = ipc_.SaveTape(clean.c_str(), &m);
                    if (ok) {
                        std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", clean.c_str());
                        RefreshBranches();
                    }
                    SetStatusBanner(ok ? ("Forked branch '" + clean + "'") : ipc_.LastError(), !ok);
                } else {
                    offlineMeta_.parentBranch = tapeNameBuf_;
                    offlineMeta_.branch       = clean;
                    if (SaveOfflineTapeByName(clean.c_str())) {
                        std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", clean.c_str());
                        RefreshBranches();
                    }
                }
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Rename Cur")) {
                if (tapeNameBuf_[0] != '\0') {
                    (void)execRenameTapeUi(tapeNameBuf_, forkNameBuf_);
                }
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Rename active tape '%s' (moves .mtas + .fp.bin without copying; promotes auto/ runs cleanly).",
                                  tapeNameBuf_);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Refresh")) {
                confirmDeleteBranch_.clear();
                RefreshBranches();
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Backups...")) {
                ScanBackups();
                openBackupsModal_ = true;
            }

            if (!renamingBranch_.empty()) {
                ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "Rename '%s' ->", renamingBranch_.c_str());
                ImGui::SameLine();
                ImGui::SetNextItemWidth(180.0f);
                const bool enterRen = ImGui::InputTextWithHint("##RenBranchIn", "new tape name",
                                                               renameBranchBuf_, sizeof(renameBranchBuf_),
                                                               ImGuiInputTextFlags_EnterReturnsTrue);
                ImGui::SameLine();
                if (enterRen || ImGui::SmallButton("OK##RenBranchOk")) {
                    if (execRenameTapeUi(renamingBranch_, renameBranchBuf_)) {
                        renamingBranch_.clear();
                        renameBranchBuf_[0] = '\0';
                    }
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Cancel##RenBranchCancel")) {
                    renamingBranch_.clear();
                    renameBranchBuf_[0] = '\0';
                }
            }

            // Compact All / Manual / Auto filter bar for Tape & Branch Browser
            {
                std::size_t bManualCnt = 0U;
                std::size_t bAutoCnt   = 0U;
                for (const auto& b : branches_) {
                    if (b.isAuto) ++bAutoCnt;
                    else ++bManualCnt;
                }
                auto drawBrFilter = [&](const char* lbl, int mode) {
                    const bool active = (tapeListFilter_ == mode);
                    if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.48f, 0.74f, 1.0f));
                    if (ImGui::SmallButton(lbl)) {
                        tapeListFilter_ = mode;
                    }
                    if (active) ImGui::PopStyleColor();
                };
                char bAllLbl[32]{}, bManLbl[32]{}, bAutoLbl[32]{};
                std::snprintf(bAllLbl,  sizeof(bAllLbl),  "All (%zu)##BrAll",    branches_.size());
                std::snprintf(bManLbl,  sizeof(bManLbl),  "Manual (%zu)##BrMan", bManualCnt);
                std::snprintf(bAutoLbl, sizeof(bAutoLbl), "Auto (%zu)##BrAuto",  bAutoCnt);
                drawBrFilter(bAllLbl,  0); ImGui::SameLine();
                drawBrFilter(bManLbl,  1); ImGui::SameLine();
                drawBrFilter(bAutoLbl, 2);
                if (bAutoCnt > 0U) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("(Load auto run -> Fork/Save promotes to manual)");
                }
            }

            // Locate active tape summary (if saved on disk) for delta columns
            const BranchSummary* activeSummary = nullptr;
            for (const auto& b : branches_) {
                if (b.name == tapeNameBuf_) {
                    activeSummary = &b;
                    break;
                }
            }
            const std::uint32_t activeFrames = static_cast<std::uint32_t>(frames_.size());

            const float cmpBoxHeight = compareBranchName_.empty() ? 0.0f : 155.0f;
            const float tblHeight    = std::max(80.0f, ImGui::GetContentRegionAvail().y - cmpBoxHeight - 6.0f);
            if (ImGui::BeginTable("##BranchesTbl", 6,
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingFixedFit,
                                  ImVec2(0.0f, tblHeight))) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn("Tape / Branch", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Frames (d)",    ImGuiTableColumnFlags_WidthFixed, 92.0f);
                ImGui::TableSetupColumn("Rerec",         ImGuiTableColumnFlags_WidthFixed, 44.0f);
                ImGui::TableSetupColumn("End EmHP",      ImGuiTableColumnFlags_WidthFixed, 94.0f);
                ImGui::TableSetupColumn("HB",            ImGuiTableColumnFlags_WidthFixed, 30.0f);
                ImGui::TableSetupColumn("Actions",       ImGuiTableColumnFlags_WidthFixed, 154.0f);
                ImGui::TableHeadersRow();

                std::string pendingLoad;
                std::string pendingDelete;
                for (std::size_t i = 0U; i < branches_.size(); ++i) {
                    const auto& b = branches_[i];
                    if (tapeListFilter_ == 1 && b.isAuto) continue;
                    if (tapeListFilter_ == 2 && !b.isAuto) continue;
                    const bool isActive = (b.name == tapeNameBuf_);
                    const bool isCmp    = (b.name == compareBranchName_);

                    ImGui::TableNextRow();
                    ImGui::PushID(static_cast<int>(i));
                    if (isActive) {
                        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(32, 95, 62, 115));
                    } else if (isCmp) {
                        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(42, 78, 128, 115));
                    }

                    // Col 0: Name (with vivid [CLEAR]/[RESET]/[FAIL]/[LEAVE] badge for auto/ runs)
                    ImGui::TableSetColumnIndex(0);
                    if (b.isAuto) {
                        const AutoTapeTag tag = static_cast<AutoTapeTag>(b.autoTag);
                        const std::string stem = StripAutoPrefix(b.name);
                        ImGui::TextColored(AutoTapeTagColor(tag), "%s%s %s",
                                           isActive ? "* " : "", AutoTapeTagLabel(tag), stem.c_str());
                    } else {
                        ImGui::Text("%s%s", isActive ? "* " : "", b.name.c_str());
                    }
                    if (ImGui::IsItemHovered()) {
                        char biqTip[160]{};
                        if (b.biqSetId > 0) {
                            std::snprintf(biqTip, sizeof(biqTip), "#%d \"%s\" (Eq:%d Item:#%d)",
                                          b.biqSetId, b.biqSetName.c_str(), b.biqEquip, b.biqItemStore);
                        } else {
                            std::snprintf(biqTip, sizeof(biqTip), "(none)");
                        }
                        char seedTip[48]{};
                        if (b.hasRngMasterSeed) {
                            std::snprintf(seedTip, sizeof(seedTip), "0x%016llX", static_cast<unsigned long long>(b.rngMasterSeed));
                        } else {
                            std::snprintf(seedTip, sizeof(seedTip), "(none)");
                        }
                        const double bFps = (b.tapeFps >= 30.0f && b.tapeFps <= 240.0f) ? static_cast<double>(b.tapeFps) : 60.0;
                        ImGui::SetTooltip("Tape: %s (%s)\nFrames: %u (%.2fs @ %.0f FPS)\nRerecords: %u | Seed: %s\nLoadout: %s\nTHK: %s | Crit: %s | Swsp: %s\nMarkers: %zu | .fp.bin: %s",
                                          b.name.c_str(), b.isAuto ? "Auto-Recorded" : "Manual",
                                          b.totalFrames, static_cast<double>(b.totalFrames) / bFps, bFps,
                                          b.rerecords, seedTip, biqTip,
                                          b.thkPreset.empty() ? "(none)" : b.thkPreset.c_str(),
                                          b.critMode.c_str(), b.sweetspotMode.c_str(),
                                          b.markers.size(), b.hasFp ? "YES" : "none");
                    }

                    // Col 1: Frames & delta vs active
                    ImGui::TableSetColumnIndex(1);
                    if (isActive || activeFrames == 0U) {
                        ImGui::Text("%u", b.totalFrames);
                    } else {
                        const std::int64_t df = static_cast<std::int64_t>(b.totalFrames) - static_cast<std::int64_t>(activeFrames);
                        ImGui::Text("%u (%+lld)", b.totalFrames, static_cast<long long>(df));
                    }

                    // Col 2: Rerecords
                    ImGui::TableSetColumnIndex(2);
                    ImGui::Text("%u", b.rerecords);

                    // Col 3: Final Fatalis HP & delta vs active
                    ImGui::TableSetColumnIndex(3);
                    if (b.hasFp && b.finalHasEm) {
                        if (!isActive && activeSummary && activeSummary->hasFp && activeSummary->finalHasEm) {
                            const float dHp = b.finalEmHp - activeSummary->finalEmHp;
                            const ImVec4 col = (dHp < -1.0f) ? ImVec4(0.35f, 0.92f, 0.48f, 1.0f)
                                             : (dHp >  1.0f) ? ImVec4(0.95f, 0.45f, 0.35f, 1.0f)
                                                             : ImVec4(0.85f, 0.85f, 0.85f, 1.0f);
                            ImGui::TextColored(col, "%.0f (%+.0f)",
                                               static_cast<double>(b.finalEmHp), static_cast<double>(dHp));
                        } else {
                            ImGui::Text("%.0f", static_cast<double>(b.finalEmHp));
                        }
                    } else {
                        ImGui::TextDisabled("-");
                    }

                    // Col 4: Final Head Breaks
                    ImGui::TableSetColumnIndex(4);
                    if (b.hasFp && b.finalHasEm) {
                        ImGui::Text("%d", b.finalHeadBrks);
                    } else {
                        ImGui::TextDisabled("-");
                    }

                    // Col 5: Load / Ren / Cmp / Del
                    ImGui::TableSetColumnIndex(5);
                    if (ImGui::SmallButton("Load")) {
                        pendingLoad = b.name;
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Ren")) {
                        renamingBranch_ = b.name;
                        const std::string defStem = StripAutoPrefix(b.name);
                        std::snprintf(renameBranchBuf_, sizeof(renameBranchBuf_), "%s", defStem.c_str());
                        confirmDeleteBranch_.clear();
                    }
                    ImGui::SameLine();
                    if (isCmp) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.52f, 0.82f, 1.0f));
                    if (ImGui::SmallButton("Cmp")) {
                        compareBranchName_ = isCmp ? std::string() : b.name;
                        if (!compareBranchName_.empty() && branchCmpFrame_ <= 0) {
                            const std::uint32_t endF = b.fps.empty() ? 0U : static_cast<std::uint32_t>(b.fps.size() - 1U);
                            branchCmpFrame_ = static_cast<int>(hasShm_ ? shm_.curFrame : endF);
                        }
                    }
                    if (isCmp) ImGui::PopStyleColor();
                    ImGui::SameLine();
                    ImGui::BeginDisabled(isActive);
                    const bool armedDel = (confirmDeleteBranch_ == b.name);
                    if (armedDel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.82f, 0.20f, 0.20f, 1.0f));
                    if (ImGui::SmallButton(armedDel ? "Sure?" : "Del")) {
                        if (armedDel) {
                            pendingDelete = b.name;
                            confirmDeleteBranch_.clear();
                        } else {
                            confirmDeleteBranch_ = b.name;
                        }
                    }
                    if (armedDel) ImGui::PopStyleColor();
                    ImGui::EndDisabled();
                    ImGui::PopID();
                }
                ImGui::EndTable();

                if (!pendingLoad.empty()) {
                    confirmDeleteBranch_.clear();
                    std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", pendingLoad.c_str());
                    if (IsAutoTapeName(pendingLoad)) {
                        const std::string manualStem = SanitizeBranchNameStudio(pendingLoad.c_str());
                        if (!manualStem.empty()) {
                            std::snprintf(forkNameBuf_, sizeof(forkNameBuf_), "%s", manualStem.c_str());
                        }
                    }
                    if (conn) {
                        std::string m;
                        const bool ok = ipc_.LoadTape(pendingLoad.c_str(), &m);
                        if (ok) {
                            FinalizeRemoteLoadUi(pendingLoad.c_str());
                        }
                        SetStatusBanner(ok ? ("Loaded tape '" + pendingLoad + "'") : ipc_.LastError(), !ok);
                    } else {
                        LoadOfflineTapeByName(pendingLoad.c_str());
                    }
                    activeSummary = nullptr;
                    for (const auto& b : branches_) {
                        if (b.name == tapeNameBuf_) { activeSummary = &b; break; }
                    }
                }
                if (!pendingDelete.empty()) {
                    const std::string mtasDel = ResolveMtasPath(tasDir_, pendingDelete.c_str());
                    const std::string fpDel   = ResolveFpPath(tasDir_, pendingDelete.c_str());
                    const bool okDel = !mtasDel.empty() && DeleteFileUtf8(mtasDel);
                    if (!fpDel.empty() && FileExists(fpDel)) (void)DeleteFileUtf8(fpDel);
                    if (compareBranchName_ == pendingDelete) compareBranchName_.clear();
                    RefreshBranches();
                    activeSummary = nullptr;
                    for (const auto& b : branches_) {
                        if (b.name == tapeNameBuf_) { activeSummary = &b; break; }
                    }
                    SetStatusBanner(okDel ? ("Deleted tape '" + pendingDelete + "'")
                                          : ("Failed to delete '" + pendingDelete + "'"), !okDel);
                }
            }

            // ---- Side-by-Side Frame / Marker Comparison Box ----
            if (!compareBranchName_.empty()) {
                const BranchSummary* cmpB = nullptr;
                for (const auto& b : branches_) {
                    if (b.name == compareBranchName_) { cmpB = &b; break; }
                }
                ImGui::Separator();
                if (cmpB) {
                    ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.0f, 1.0f),
                                       "Compare: [%s] vs [%s]", tapeNameBuf_, cmpB->name.c_str());
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(68.0f);
                    ImGui::InputInt("F##CmpF", &branchCmpFrame_, 0, 0);
                    if (branchCmpFrame_ < 0) branchCmpFrame_ = 0;
                    if (conn && hasShm_) {
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Cur")) {
                            branchCmpFrame_ = static_cast<int>(shm_.curFrame);
                        }
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("End")) {
                        std::size_t aN = activeSummary ? activeSummary->fps.size() : 0U;
                        std::size_t bN = cmpB->fps.size();
                        std::size_t pick = (aN > 0U && bN > 0U) ? std::min(aN, bN) : std::max(aN, bN);
                        branchCmpFrame_ = (pick > 0U) ? static_cast<int>(pick - 1U) : 0;
                    }
                    if (!markers_.empty()) {
                        ImGui::SameLine();
                        ImGui::SetNextItemWidth(88.0f);
                        if (ImGui::BeginCombo("##CmpMk", "Marker")) {
                            for (const auto& mk : markers_) {
                                char lbl[80]{};
                                std::snprintf(lbl, sizeof(lbl), "F%u %s", mk.frame, mk.name.c_str());
                                if (ImGui::Selectable(lbl)) {
                                    branchCmpFrame_ = static_cast<int>(mk.frame);
                                }
                            }
                            ImGui::EndCombo();
                        }
                    }

                    const std::uint32_t cf = static_cast<std::uint32_t>(branchCmpFrame_);
                    const tas::TasDesyncFingerprint* fpA = nullptr;
                    tas::TasDesyncFingerprint liveFpA{};
                    if (activeSummary && cf < activeSummary->fps.size()) {
                        fpA = &activeSummary->fps[cf];
                    } else if (conn && hasShm_ && shm_.fpRingWriteCount > 0ULL) {
                        const std::uint64_t avail = std::min<std::uint64_t>(shm_.fpRingWriteCount, tas::kTasShmFpRingSz);
                        for (std::uint64_t k = 0ULL; k < avail; ++k) {
                            const auto& rfp = shm_.fpRing[(shm_.fpRingWriteCount - 1ULL - k) % tas::kTasShmFpRingSz];
                            if (rfp.frame == cf) {
                                liveFpA = rfp;
                                fpA     = &liveFpA;
                                break;
                            }
                        }
                    }
                    const tas::TasDesyncFingerprint* fpB = (cf < cmpB->fps.size()) ? &cmpB->fps[cf] : nullptr;

                    if (fpA && fpB) {
                        const float dHp = fpB->emCurHp - fpA->emCurHp;
                        const float dx  = fpB->plPos[0] - fpA->plPos[0];
                        const float dy  = fpB->plPos[1] - fpA->plPos[1];
                        const float dz  = fpB->plPos[2] - fpA->plPos[2];
                        const float pDist = std::sqrt(dx * dx + dy * dy + dz * dz);
                        ImGui::Text("EmHP  : A=%.0f  B=%.0f  (B-A=%+.0f) | Phase A=P%d B=P%d",
                                    static_cast<double>(fpA->emCurHp), static_cast<double>(fpB->emCurHp),
                                    static_cast<double>(dHp),
                                    DecodeFpPhase(fpA->flags) + 1, DecodeFpPhase(fpB->flags) + 1);
                        ImGui::Text("HdBrk : A=#%d(%.0f)  B=#%d(%.0f) | Sharp A=%u B=%u",
                                    DecodeFpHeadBreaks(fpA->flags), static_cast<double>(fpA->emHeadBreakHp),
                                    DecodeFpHeadBreaks(fpB->flags), static_cast<double>(fpB->emHeadBreakHp),
                                    static_cast<unsigned>(fpA->plSharpness), static_cast<unsigned>(fpB->plSharpness));
                        ImGui::Text("Acts  : Pl A=%u:%u B=%u:%u | Em A=%u B=%u | PlDist=%.1f",
                                    static_cast<unsigned>(fpA->plActSet), static_cast<unsigned>(fpA->plActId),
                                    static_cast<unsigned>(fpB->plActSet), static_cast<unsigned>(fpB->plActId),
                                    static_cast<unsigned>(fpA->emActId), static_cast<unsigned>(fpB->emActId),
                                    static_cast<double>(pDist));
                        const bool exact = (fpA->stateHash32 == fpB->stateHash32);
                        ImGui::TextColored(exact ? ImVec4(0.35f, 0.92f, 0.45f, 1.0f) : ImVec4(0.95f, 0.72f, 0.25f, 1.0f),
                                           "RNG/H : thk=%u/%u crit=%u/%u | Hash A=0x%08X B=0x%08X (%s)",
                                           static_cast<unsigned>(fpA->thkSeq), static_cast<unsigned>(fpB->thkSeq),
                                           static_cast<unsigned>(fpA->critSeq), static_cast<unsigned>(fpB->critSeq),
                                           fpA->stateHash32, fpB->stateHash32,
                                           exact ? "EXACT" : "DIFF");
                    } else {
                        ImGui::TextDisabled("F%u fingerprint missing (A:%s, B:%s) — save after full play/rec to generate .fp.bin.",
                                            cf, fpA ? "ok" : "N/A", fpB ? "ok" : "N/A");
                    }
                } else {
                    compareBranchName_.clear();
                }
            }
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::End();
}

} // namespace studio
