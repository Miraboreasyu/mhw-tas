// ============================================================================
//  MHW:I 15.23 Standalone TAS Studio — Frame Piano-Roll Editor Panel
// ============================================================================
#include "studio_app.h"
#include "studio_helpers.h"
#include "tas_telemetry.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace studio {

void TasStudioApp::RenderPianoRollPanel() {
    if (!ImGui::Begin("Frame Piano-Roll")) {
        ImGui::End();
        return;
    }

    const float  uiScale = std::max(0.75f, ImGui::GetFontSize() / 16.0f);
    std::int32_t total   = static_cast<std::int32_t>(frames_.size());
    if (total > 0) {
        selStart_ = std::clamp(selStart_, 0, total - 1);
        selEnd_   = std::clamp(selEnd_, selStart_, total - 1);
    } else {
        selStart_ = 0;
        selEnd_   = 0;
    }

    // ---- Range Selection & Quick Batch Bar ----
    ImGui::Text("Sel:");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(68.0f);
    ImGui::InputInt("##SelStart", &selStart_, 0, 0);
    ImGui::SameLine();
    ImGui::Text("..");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(68.0f);
    ImGui::InputInt("##SelEnd", &selEnd_, 0, 0);
    if (total > 0) {
        selStart_ = std::clamp(selStart_, 0, total - 1);
        selEnd_   = std::clamp(selEnd_, selStart_, total - 1);
    }

    ImGui::SameLine();
    ImGui::SetNextItemWidth(48.0f);
    ImGui::InputInt("##InsN", &insertCountInput_, 0, 0);
    insertCountInput_ = std::clamp(insertCountInput_, 1, 1024);
    ImGui::SameLine();
    if (ImGui::SmallButton("Insert")) {
        const std::uint32_t at = (total > 0) ? static_cast<std::uint32_t>(selStart_) : 0U;
        if (ApplyInsert(at, static_cast<std::uint32_t>(insertCountInput_), nullptr, true)) {
            total = static_cast<std::int32_t>(frames_.size());
        }
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(total == 0);
    if (ImGui::SmallButton("Delete Sel")) {
        const std::uint32_t cnt = static_cast<std::uint32_t>(selEnd_ - selStart_ + 1);
        if (ApplyDelete(static_cast<std::uint32_t>(selStart_), cnt, true)) {
            total = static_cast<std::int32_t>(frames_.size());
        }
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Truncate After Sel")) {
        if (selEnd_ + 1 < total) {
            if (ApplyTruncate(static_cast<std::uint32_t>(selEnd_ + 1), true)) {
                total = static_cast<std::int32_t>(frames_.size());
            }
        }
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::Checkbox("Follow Playhead", &followPlayhead_);
    if (ipc_.IsConnected() && hasShm_) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Jump Playhead")) {
            scrollToFrameReq_  = true;
            scrollTargetFrame_ = shm_.curFrame;
        }
    }

    // ---- Range Analog / Camera Ramp Sub-bar (Collapsible) ----
    if (ImGui::CollapsingHeader("Range Batch Edit (Pad / D-Pad / Hotbar / KBM / Sticks / CAM)", 0)) {
        ImGui::BeginDisabled(total == 0);
        ImGui::Text("Fill Range [%d..%d] Buttons:", selStart_, selEnd_);
        for (int ci = 0; ci < kPianoPadColCount; ++ci) {
            const auto& col = kPianoPadCols[ci];
            if (ci != 0 && ci != 5) ImGui::SameLine();
            char btnSet[32]{};
            std::snprintf(btnSet, sizeof(btnSet), "+%s##rset", col.label);
            if (ImGui::SmallButton(btnSet)) {
                std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
                for (auto& fr : patch) ApplyPadBitChangeToFrame(fr, col.padBit, col.cmdBit, true);
                ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true);
            }
            ImGui::SameLine();
            char btnClr[32]{};
            std::snprintf(btnClr, sizeof(btnClr), "-%s##rclr", col.label);
            if (ImGui::SmallButton(btnClr)) {
                std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
                for (auto& fr : patch) ApplyPadBitChangeToFrame(fr, col.padBit, col.cmdBit, false);
                ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true);
            }
        }

        ImGui::Text("Fill Range [%d..%d] D-Pad / Sys:", selStart_, selEnd_);
        for (int ci = 0; ci < kPianoDpadColCount; ++ci) {
            const auto& col = kPianoDpadCols[ci];
            if (ci != 0) ImGui::SameLine();
            char btnSet[32]{};
            std::snprintf(btnSet, sizeof(btnSet), "+%s##rdset", col.label);
            if (ImGui::SmallButton(btnSet)) {
                std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
                for (auto& fr : patch) ApplyPadBitChangeToFrame(fr, col.padBit, col.cmdBit, true);
                ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, true, kEdgeRecomputePad);
            }
            ImGui::SameLine();
            char btnClr[32]{};
            std::snprintf(btnClr, sizeof(btnClr), "-%s##rdclr", col.label);
            if (ImGui::SmallButton(btnClr)) {
                std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
                for (auto& fr : patch) ApplyPadBitChangeToFrame(fr, col.padBit, col.cmdBit, false);
                ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, true, kEdgeRecomputePad);
            }
        }
        for (int ci = 0; ci < kPianoSysColCount; ++ci) {
            const auto& col = kPianoSysCols[ci];
            ImGui::SameLine();
            char btnSet[32]{};
            std::snprintf(btnSet, sizeof(btnSet), "+%s##rsset", col.label);
            if (ImGui::SmallButton(btnSet)) {
                std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
                for (auto& fr : patch) ApplyPadBitChangeToFrame(fr, col.padBit, col.cmdBit, true);
                ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, true, kEdgeRecomputePad);
            }
            ImGui::SameLine();
            char btnClr[32]{};
            std::snprintf(btnClr, sizeof(btnClr), "-%s##rsclr", col.label);
            if (ImGui::SmallButton(btnClr)) {
                std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
                for (auto& fr : patch) ApplyPadBitChangeToFrame(fr, col.padBit, col.cmdBit, false);
                ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, true, kEdgeRecomputePad);
            }
        }

        ImGui::Text("Fill Range [%d..%d] Hotbar / KBM:", selStart_, selEnd_);
        for (int hi = 0; hi < kHotbarBitDefCount; ++hi) {
            const auto& def = kHotbarBitDefs[hi];
            if (hi != 0 && hi != 4 && hi != 8) ImGui::SameLine();
            char btnSet[32]{};
            std::snprintf(btnSet, sizeof(btnSet), "+%s##rhbset", def.label);
            if (ImGui::SmallButton(btnSet)) {
                std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
                for (auto& fr : patch) ApplyHotbarBitChangeToFrame(fr, def.bit, true);
                ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, true, kEdgeRecomputeHotbar);
            }
            ImGui::SameLine();
            char btnClr[32]{};
            std::snprintf(btnClr, sizeof(btnClr), "-%s##rhbclr", def.label);
            if (ImGui::SmallButton(btnClr)) {
                std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
                for (auto& fr : patch) ApplyHotbarBitChangeToFrame(fr, def.bit, false);
                ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, true, kEdgeRecomputeHotbar);
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Edit KBM / Mouse [Range]...##rkbm")) {
            OpenKbmEditorPopupFromFrame(selStart_, true);
        }

        // Stick fill (2D Circular Pad + Bidirectional Polar/Cartesian + Shortest-Arc Angle Ramp)
        ImGui::Spacing();
        const float batchAvailX   = ImGui::GetContentRegionAvail().x;
        const bool  batchTwoCols  = (batchAvailX >= 450.0f * uiScale);
        const float batchPadSize  = 104.0f * uiScale;

        auto drawBatchStickBlock = [&](bool isRight, float& sx, float& sy, float& ang, float& mag) {
            const ImVec4 hdrCol = isRight
                ? ImVec4(1.0f, 0.78f, 0.42f, 1.0f)
                : ImVec4(0.45f, 0.85f, 1.0f, 1.0f);
            const ImU32 padAccent = isRight
                ? IM_COL32(255, 185, 75, 255)
                : IM_COL32(75, 210, 255, 255);
            ImGui::TextColored(hdrCol, "%s Fill [%d..%d]", isRight ? "R-Stick" : "L-Stick", selStart_, selEnd_);
            DrawStickPadWidget(isRight ? "##BatchRPad" : "##BatchLPad", sx, sy, ang, mag, batchPadSize, uiScale, padAccent);
            if (ImGui::SmallButton(isRight ? "Apply R-Stick##br" : "Apply L-Stick##bl")) {
                std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
                for (auto& fr : patch) {
                    ApplyStickToFrame(fr, isRight, sx, sy);
                }
                ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, true);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton(isRight ? "Pick F(Start)##brp" : "Pick F(Start)##blp")) {
                if (selStart_ >= 0 && selStart_ < total) {
                    const auto& src = frames_[static_cast<std::size_t>(selStart_)].pad[0];
                    sx  = isRight ? src.rx : src.lx;
                    sy  = isRight ? src.ry : src.ly;
                    ang = 0.0f;
                    mag = 0.0f;
                    StickCartesianToPolar(sx, sy, ang, mag);
                }
            }
        };

        if (batchTwoCols && ImGui::BeginTable("##BatchStickGrid", 2, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            drawBatchStickBlock(false, editLx_, editLy_, editLAngleDeg_, editLMag_);
            ImGui::TableSetColumnIndex(1);
            drawBatchStickBlock(true,  editRx_, editRy_, editRAngleDeg_, editRMag_);
            ImGui::EndTable();
        } else {
            drawBatchStickBlock(false, editLx_, editLy_, editLAngleDeg_, editLMag_);
            ImGui::Spacing();
            drawBatchStickBlock(true,  editRx_, editRy_, editRAngleDeg_, editRMag_);
        }

        // Stick Angle Ramp (shortest-arc angle interpolation + linear magnitude across [selStart..selEnd])
        ImGui::Spacing();
        ImGui::TextDisabled("Stick Ramp:");
        ImGui::SameLine();
        ImGui::RadioButton("L##srw", &stickRampWhich_, 0);
        ImGui::SameLine();
        ImGui::RadioButton("R##srw", &stickRampWhich_, 1);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(74.0f * uiScale);
        ImGui::DragFloat("Ang0##sr", &stickRampAng0_, 1.0f, -180.0f, 180.0f, "%+.1f");
        stickRampAng0_ = std::clamp(stickRampAng0_, -180.0f, 180.0f);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(56.0f * uiScale);
        ImGui::DragFloat("Mag0##sr", &stickRampMag0_, 0.01f, 0.0f, 1.0f, "%.2f");
        stickRampMag0_ = std::clamp(stickRampMag0_, 0.0f, 1.0f);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(74.0f * uiScale);
        ImGui::DragFloat("Ang1##sr", &stickRampAng1_, 1.0f, -180.0f, 180.0f, "%+.1f");
        stickRampAng1_ = std::clamp(stickRampAng1_, -180.0f, 180.0f);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(56.0f * uiScale);
        ImGui::DragFloat("Mag1##sr", &stickRampMag1_, 0.01f, 0.0f, 1.0f, "%.2f");
        stickRampMag1_ = std::clamp(stickRampMag1_, 0.0f, 1.0f);
        ImGui::SameLine();
        if (ImGui::SmallButton("Ramp Stick")) {
            std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
            const std::size_t n       = patch.size();
            const bool        isRight = (stickRampWhich_ != 0);
            for (std::size_t i = 0U; i < n; ++i) {
                const float t   = (n > 1U) ? (static_cast<float>(i) / static_cast<float>(n - 1U)) : 1.0f;
                const float ang = tas::LerpAngleDegShortest(stickRampAng0_, stickRampAng1_, t);
                const float mag = stickRampMag0_ + (stickRampMag1_ - stickRampMag0_) * t;
                float sx = 0.0f, sy = 0.0f;
                StickPolarToCartesian(ang, mag, sx, sy);
                ApplyStickToFrame(patch[i], isRight, sx, sy);
            }
            ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, /*recomputeEdges=*/true);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Shortest-arc interpolate Angle0->Angle1 & Mag0->Mag1 across [%d..%d]", selStart_, selEnd_);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Pick Sel##sr")) {
            if (selStart_ >= 0 && selEnd_ < total) {
                const bool  isRight = (stickRampWhich_ != 0);
                const auto& p0 = frames_[static_cast<std::size_t>(selStart_)].pad[0];
                const auto& p1 = frames_[static_cast<std::size_t>(selEnd_)].pad[0];
                stickRampAng0_ = 0.0f; stickRampMag0_ = 0.0f;
                stickRampAng1_ = 0.0f; stickRampMag1_ = 0.0f;
                StickCartesianToPolar(isRight ? p0.rx : p0.lx, isRight ? p0.ry : p0.ly, stickRampAng0_, stickRampMag0_);
                StickCartesianToPolar(isRight ? p1.rx : p1.lx, isRight ? p1.ry : p1.ly, stickRampAng1_, stickRampMag1_);
            }
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Seed Start/End from F%d and F%d", selStart_, selEnd_);
        }
        ImGui::Spacing();

        // Camera Ramp (degrees; shortest-arc yaw wrap across +/-180 deg; CAM(N-1) -> Act(N) 1-frame lead)
        ImGui::SetNextItemWidth(78.0f); ImGui::DragFloat("Pitch0", &editCamPitch0_, 0.25f, -80.0f, 80.0f, "%.2f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(84.0f); ImGui::DragFloat("Yaw0",   &editCamYaw0_,   0.50f, -180.0f, 180.0f, "%.2f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(78.0f); ImGui::DragFloat("Pitch1", &editCamPitch1_, 0.25f, -80.0f, 80.0f, "%.2f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(84.0f); ImGui::DragFloat("Yaw1",   &editCamYaw1_,   0.50f, -180.0f, 180.0f, "%.2f");
        ImGui::SameLine();
        if (ImGui::SmallButton("Ramp CAM")) {
            std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
            const std::size_t n = patch.size();
            for (std::size_t i = 0U; i < n; ++i) {
                const float t = (n > 1U) ? (static_cast<float>(i) / static_cast<float>(n - 1U)) : 1.0f;
                patch[i].hasCamOverride = 1U;
                patch[i].flags         |= tas::kTasFrameFlagHasCam;
                patch[i].camPitch       = editCamPitch0_ + (editCamPitch1_ - editCamPitch0_) * t;
                patch[i].camYaw         = tas::LerpAngleDegShortest(editCamYaw0_, editCamYaw1_, t);
            }
            ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, /*recomputeEdges=*/false);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear CAM")) {
            std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
            for (auto& fr : patch) {
                fr.hasCamOverride = 0U;
                fr.flags         &= static_cast<std::uint8_t>(~tas::kTasFrameFlagHasCam);
            }
            ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, /*recomputeEdges=*/false);
        }
        ImGui::SameLine();
        if (ipc_.IsConnected() && hasShm_ && shm_.telemetry.hasCamera && ImGui::SmallButton("Pick Live CAM")) {
            editCamPitch0_ = editCamPitch1_ = shm_.telemetry.camPitch;
            editCamYaw0_   = editCamYaw1_   = shm_.telemetry.camYaw;
        }

        // One-Click Auto-Aim Fatalis Head (CAM(N-1) -> Act(N))
        float headAimP = 0.0f, headAimY = 0.0f;
        const bool hasHeadAim = ipc_.IsConnected() && hasShm_ &&
            ((shm_.flags & tas::kShmFlagHasTelemetry) != 0U) &&
            tas::ComputeFatalisHeadAimAnglesDeg(shm_.telemetry, headAimYawOffDeg_, headAimYawOnly_, headAimP, headAimY);
        ImGui::SetNextItemWidth(76.0f);
        ImGui::DragFloat("YawOff", &headAimYawOffDeg_, 0.25f, -45.0f, 45.0f, "%+.1f");
        ImGui::SameLine();
        ImGui::Checkbox("Yaw Only##ha", &headAimYawOnly_);
        ImGui::SameLine();
        ImGui::BeginDisabled(!hasHeadAim);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.54f, 0.62f, 1.0f));
        const std::uint32_t leadFrame = (hasShm_ && shm_.curFrame > 0U) ? (shm_.curFrame - 1U) : 0U;
        char aimLeadLbl[48]{};
        std::snprintf(aimLeadLbl, sizeof(aimLeadLbl), "Aim Head -> F%u (N-1)", leadFrame);
        if (ImGui::SmallButton(aimLeadLbl)) {
            editCamPitch0_ = editCamPitch1_ = headAimP;
            editCamYaw0_   = editCamYaw1_   = headAimY;
            if (leadFrame < frames_.size()) {
                tas::TasFrame edited    = frames_[leadFrame];
                edited.hasCamOverride   = 1U;
                edited.flags           |= tas::kTasFrameFlagHasCam;
                edited.camPitch         = headAimP;
                edited.camYaw           = headAimY;
                std::vector<tas::TasFrame> single{ edited };
                if (ApplyFrameEdit(leadFrame, single, true, /*recomputeEdges=*/false)) {
                    char msg[128]{};
                    std::snprintf(msg, sizeof(msg), "Aimed F%u (CAM N-1) -> Fatalis Head (p=%.2f, y=%.2f deg)",
                                  leadFrame, static_cast<double>(headAimP), static_cast<double>(headAimY));
                    SetStatusBanner(msg, false);
                }
            } else {
                SetStatusBanner("Lead frame F(cur-1) is beyond tape end; use Aim Head -> Latch or Sel.", true);
            }
        }
        ImGui::PopStyleColor();
        ImGui::SameLine();
        if (ImGui::SmallButton("Aim Head -> Sel")) {
            editCamPitch0_ = editCamPitch1_ = headAimP;
            editCamYaw0_   = editCamYaw1_   = headAimY;
            std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
            for (auto& fr : patch) {
                fr.hasCamOverride = 1U;
                fr.flags         |= tas::kTasFrameFlagHasCam;
                fr.camPitch       = headAimP;
                fr.camYaw         = headAimY;
            }
            if (ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, /*recomputeEdges=*/false)) {
                char msg[128]{};
                std::snprintf(msg, sizeof(msg), "Aimed F%d..F%d -> Fatalis Head (p=%.2f, y=%.2f deg)",
                              selStart_, selEnd_, static_cast<double>(headAimP), static_cast<double>(headAimY));
                SetStatusBanner(msg, false);
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Aim Head -> Latch")) {
            uiLatch_.hasCam   = 1U;
            uiLatch_.camPitch = headAimP;
            uiLatch_.camYaw   = headAimY;
            uiLatch_.armed    = 1U;
            std::string m;
            const bool ok = ipc_.SetLatch(uiLatch_, &m);
            char msg[128]{};
            std::snprintf(msg, sizeof(msg), "Latched CAM -> Fatalis Head (p=%.2f, y=%.2f deg)",
                          static_cast<double>(headAimP), static_cast<double>(headAimY));
            SetStatusBanner(ok ? std::string(msg) : ipc_.LastError(), !ok);
        }
        ImGui::EndDisabled();
        if (hasHeadAim) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.45f, 0.88f, 1.0f, 1.0f), "(p=%+.2f, y=%+.2f deg)",
                               static_cast<double>(headAimP), static_cast<double>(headAimY));
        }
        ImGui::TextDisabled("Note: uMhCamera updates AFTER player input — write CAM on F(N-1) to aim an attack on F(N) (angles in degrees).");
        ImGui::EndDisabled();
    }

    ImGui::Separator();

    // ---- Virtualized Piano-Roll Table (22 Columns, ImGuiListClipper) ----
    const ImGuiTableFlags tblFlags =
        ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg |
        ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_BordersOuter |
        ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_Resizable;

    const bool stickPopupOpen = ImGui::IsPopupOpen("##PianoStickEditorPopup");
    const bool kbmPopupOpen   = ImGui::IsPopupOpen("##PianoKbmEditorPopup");

    constexpr int kColDpadBase = 1 + kPianoPadColCount;
    constexpr int kColSys      = kColDpadBase + kPianoDpadColCount;
    constexpr int kColLStick   = kColSys + 1;
    constexpr int kColRStick   = kColLStick + 1;
    constexpr int kColCam      = kColRStick + 1;
    constexpr int kColHotbar   = kColCam + 1;
    constexpr int kColKbm      = kColHotbar + 1;
    constexpr int kColMarker   = kColKbm + 1;
    constexpr int kColTotal    = kColMarker + 1;

    if (ImGui::BeginTable("##PianoRollTableV2", kColTotal, tblFlags, ImVec2(0.0f, 0.0f))) {
        ImGui::TableSetupScrollFreeze(1, 1);
        ImGui::TableSetupColumn("Frame",   ImGuiTableColumnFlags_WidthFixed, 76.0f);
        for (const auto& col : kPianoPadCols) {
            ImGui::TableSetupColumn(col.label, ImGuiTableColumnFlags_WidthFixed, 28.0f);
        }
        for (const auto& col : kPianoDpadCols) {
            ImGui::TableSetupColumn(col.label, ImGuiTableColumnFlags_WidthFixed, 26.0f);
        }
        ImGui::TableSetupColumn("ST/BK",     ImGuiTableColumnFlags_WidthFixed, 54.0f);
        ImGui::TableSetupColumn("L-Stick",   ImGuiTableColumnFlags_WidthFixed, 92.0f);
        ImGui::TableSetupColumn("R-Stick",   ImGuiTableColumnFlags_WidthFixed, 92.0f);
        ImGui::TableSetupColumn("CAM (p,y)", ImGuiTableColumnFlags_WidthFixed, 112.0f);
        ImGui::TableSetupColumn("Hotbar",    ImGuiTableColumnFlags_WidthFixed, 76.0f);
        ImGui::TableSetupColumn("KBM/Mouse", ImGuiTableColumnFlags_WidthFixed, 124.0f);
        ImGui::TableSetupColumn("Marker",    ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();

        const bool hasLive = ipc_.IsConnected() && hasShm_;
        const std::uint32_t playhead = hasLive ? shm_.curFrame : 0xFFFFFFFFU;
        const bool hasDiv = hasLive && ((shm_.flags & tas::kShmFlagHasDivergence) != 0U);
        const std::uint32_t divFrame = hasDiv ? shm_.firstDivergence.frame : 0xFFFFFFFFU;
        const bool hasGreenzone = hasLive && StudioIpcClient::HasRewindGreenzone(shm_);
        const std::uint32_t gzOld = hasGreenzone ? shm_.rewind.ringOldestFrame : 0U;
        const std::uint32_t gzNew = hasGreenzone ? shm_.rewind.ringNewestFrame : 0U;
        const std::uint32_t gzKfInt = (hasGreenzone && shm_.rewind.keyframeIntervalF > 0U)
            ? shm_.rewind.keyframeIntervalF
            : 60U;

        // Auto-scroll to requested frame or live playhead
        const float rowH = ImGui::GetTextLineHeightWithSpacing() + 4.0f;
        if (scrollToFrameReq_ && total > 0) {
            const float targetY = static_cast<float>(std::min<std::uint32_t>(scrollTargetFrame_, static_cast<std::uint32_t>(total - 1))) * rowH;
            ImGui::SetScrollY(std::max(0.0f, targetY - ImGui::GetWindowHeight() * 0.35f));
            scrollToFrameReq_ = false;
        } else if (followPlayhead_ && hasLive && total > 0 && (shm_.mode == 1U || shm_.mode == 2U)) {
            const float curY = static_cast<float>(std::min<std::uint32_t>(playhead, static_cast<std::uint32_t>(total - 1))) * rowH;
            const float viewTop = ImGui::GetScrollY();
            const float viewH   = ImGui::GetWindowHeight();
            if (curY < viewTop || curY > viewTop + viewH - rowH * 3.0f) {
                ImGui::SetScrollY(std::max(0.0f, curY - viewH * 0.5f));
            }
        }

        ImGuiListClipper clipper;
        clipper.Begin(total, rowH);
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                const std::uint32_t idx = static_cast<std::uint32_t>(row);
                const tas::TasFrame& fr = frames_[idx];

                ImGui::TableNextRow(ImGuiTableRowFlags_None, rowH);
                ImGui::PushID(row);

                // Row highlight priority: Desync > Playhead > Selection > Marker > Greenzone
                const bool isPlayhead  = (idx == playhead);
                const bool isDesync    = (idx == divFrame);
                const bool isSelected  = (row >= selStart_ && row <= selEnd_);
                const bool inGreenzone = hasGreenzone && (idx >= gzOld && idx <= gzNew);
                const bool isKeyframe  = inGreenzone && ((idx % gzKfInt) == 0U);
                const char* markerLbl  = nullptr;
                for (const auto& mk : markers_) {
                    if (mk.frame == idx) {
                        markerLbl = mk.name.c_str();
                        break;
                    }
                }

                if (isDesync) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(150, 35, 35, 160));
                } else if (isPlayhead) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(30, 125, 165, 145));
                } else if (isSelected) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(70, 95, 130, 110));
                } else if (markerLbl) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(120, 95, 25, 90));
                } else if (isKeyframe) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(28, 126, 72, 86));
                } else if (inGreenzone) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(20, 92, 54, 54));
                }

                // Col 0: Frame # + click to select (Shift-click extends range)
                ImGui::TableSetColumnIndex(0);
                char flbl[48]{};
                if (markerLbl) {
                    std::snprintf(flbl, sizeof(flbl), "%sF%u*", isPlayhead ? ">" : "", idx);
                } else {
                    std::snprintf(flbl, sizeof(flbl), "%sF%u", isPlayhead ? ">" : "", idx);
                }
                if (ImGui::Selectable(flbl, isSelected, ImGuiSelectableFlags_AllowOverlap, ImVec2(68.0f, 0.0f))) {
                    if (ImGui::GetIO().KeyShift) {
                        if (row < selStart_) selStart_ = row;
                        else                 selEnd_   = row;
                    } else {
                        selStart_ = row;
                        selEnd_   = row;
                    }
                    markerFrameInput_ = row;
                }
                if (ImGui::BeginPopupContextItem("##FrameCtx")) {
                    ImGui::TextDisabled("Frame F%u%s", idx, isKeyframe ? " [Keyframe]" : (inGreenzone ? " [Greenzone]" : ""));
                    ImGui::Separator();
                    ImGui::BeginDisabled(!hasLive);
                    if (ImGui::MenuItem("Rewind to F")) {
                        std::string msg;
                        const bool ok = ipc_.RewindTo(idx, /*spliceAfter=*/false, /*allowRerunFallback=*/true, &msg);
                        SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
                    }
                    if (ImGui::MenuItem("Rewind & Splice")) {
                        std::string msg;
                        const bool ok = ipc_.RewindTo(idx, /*spliceAfter=*/true, /*allowRerunFallback=*/true, &msg);
                        SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
                    }
                    ImGui::Separator();
                    if (ImGui::BeginMenu("Save State Slot")) {
                        for (std::uint32_t s = 0U; s < tas::kTasRewindSlotCount; ++s) {
                            const std::uint32_t sf = hasLive ? shm_.rewind.slotFrames[s] : tas::kTasRewindSlotEmpty;
                            char slbl[40]{};
                            if (sf != tas::kTasRewindSlotEmpty) {
                                std::snprintf(slbl, sizeof(slbl), "Slot %u (was F%u)", static_cast<unsigned>(s + 1U), sf);
                            } else {
                                std::snprintf(slbl, sizeof(slbl), "Slot %u (empty)", static_cast<unsigned>(s + 1U));
                            }
                            if (ImGui::MenuItem(slbl)) {
                                TriggerSaveLoadSlot(s, true);
                            }
                        }
                        ImGui::EndMenu();
                    }
                    ImGui::EndDisabled();
                    ImGui::EndPopup();
                }
                if ((markerLbl || isKeyframe) && ImGui::IsItemHovered()) {
                    if (markerLbl && isKeyframe) {
                        ImGui::SetTooltip("Marker: %s @ F%u [Rewind Keyframe]\nRight-click to Rewind / Splice", markerLbl, idx);
                    } else if (markerLbl) {
                        ImGui::SetTooltip("Marker: %s @ F%u\nRight-click to Rewind / Splice", markerLbl, idx);
                    } else {
                        ImGui::SetTooltip("F%u [Rewind Keyframe — instant restore]\nRight-click to Rewind / Splice", idx);
                    }
                }

                // Cols 1..10: Clickable gamepad buttons (Y B A X LB RB LT RT L3 R3)
                const std::uint32_t padUnion = fr.pad[0].on | fr.pad[1].on;
                for (int b = 0; b < kPianoPadColCount; ++b) {
                    ImGui::TableSetColumnIndex(1 + b);
                    const auto& col = kPianoPadCols[b];
                    bool pressed = ((padUnion & col.padBit) != 0U);
                    ImGui::PushID(b);
                    if (pressed) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.68f, 0.42f, 1.0f));
                    } else {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.20f, 0.24f, 0.70f));
                    }
                    if (ImGui::SmallButton(pressed ? col.label : ".")) {
                        tas::TasFrame edited = fr;
                        ApplyPadBitChangeToFrame(edited, col.padBit, col.cmdBit, !pressed);
                        std::vector<tas::TasFrame> single{ edited };
                        ApplyFrameEdit(idx, single, true);
                    }
                    ImGui::PopStyleColor();
                    ImGui::PopID();
                }

                // Cols 11..14: Clickable D-Pad buttons (DU DR DD DL)
                for (int d = 0; d < kPianoDpadColCount; ++d) {
                    ImGui::TableSetColumnIndex(kColDpadBase + d);
                    const auto& col = kPianoDpadCols[d];
                    const bool pressed = ((padUnion & col.padBit) != 0U);
                    ImGui::PushID(kColDpadBase + d);
                    if (pressed) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.56f, 0.72f, 1.0f));
                    } else {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.20f, 0.24f, 0.70f));
                    }
                    if (ImGui::SmallButton(pressed ? col.label : ".")) {
                        tas::TasFrame edited = fr;
                        ApplyPadBitChangeToFrame(edited, col.padBit, col.cmdBit, !pressed);
                        std::vector<tas::TasFrame> single{ edited };
                        ApplyFrameEdit(idx, single, true, true, kEdgeRecomputePad);
                    }
                    ImGui::PopStyleColor();
                    ImGui::PopID();
                }

                // Col 15: Clickable ST & BK system buttons
                ImGui::TableSetColumnIndex(kColSys);
                for (int s = 0; s < kPianoSysColCount; ++s) {
                    if (s > 0) ImGui::SameLine(0.0f, 2.0f);
                    const auto& col = kPianoSysCols[s];
                    const bool pressed = ((padUnion & col.padBit) != 0U);
                    ImGui::PushID(100 + s);
                    if (pressed) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.58f, 0.44f, 0.72f, 1.0f));
                    } else {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.20f, 0.24f, 0.70f));
                    }
                    if (ImGui::SmallButton(pressed ? col.label : ".")) {
                        tas::TasFrame edited = fr;
                        ApplyPadBitChangeToFrame(edited, col.padBit, col.cmdBit, !pressed);
                        std::vector<tas::TasFrame> single{ edited };
                        ApplyFrameEdit(idx, single, true, true, kEdgeRecomputePad);
                    }
                    ImGui::PopStyleColor();
                    ImGui::PopID();
                }

                // Col 16 & 17: Clickable L-Stick & R-Stick cells (open inline 2D Stick Editor popup)
                auto drawPianoStickCell = [&](int colIdx, bool isRight, float sx, float sy) {
                    ImGui::TableSetColumnIndex(colIdx);
                    const float mag     = ComputeStickMag(sx, sy);
                    const bool  nonZero = (mag > 1e-4f);
                    const bool  isTarget = (stickPopupOpen && stickPopupFrame_ == row && stickPopupIsRight_ == isRight);
                    char cellLbl[40]{};
                    if (nonZero) {
                        std::snprintf(cellLbl, sizeof(cellLbl), "%+.2f,%+.2f##%s",
                                      static_cast<double>(sx), static_cast<double>(sy),
                                      isRight ? "rs" : "ls");
                    } else {
                        std::snprintf(cellLbl, sizeof(cellLbl), "-##%s", isRight ? "rs" : "ls");
                    }
                    const ImVec4 txtCol = nonZero
                        ? (isRight ? ImVec4(1.0f, 0.82f, 0.48f, 1.0f) : ImVec4(0.55f, 0.88f, 1.0f, 1.0f))
                        : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
                    ImGui::PushStyleColor(ImGuiCol_Text, txtCol);
                    const bool clicked = ImGui::Selectable(cellLbl, isTarget, ImGuiSelectableFlags_None, ImVec2(0.0f, 0.0f));
                    ImGui::PopStyleColor();
                    if (ImGui::IsItemHovered()) {
                        float angDeg = 0.0f, magVal = 0.0f;
                        StickCartesianToPolar(sx, sy, angDeg, magVal);
                        if (nonZero) {
                            ImGui::SetTooltip("%s F%u: Angle %+.1f deg | Mag %.2f (X=%+.2f, Y=%+.2f)\nClick to edit orientation",
                                              isRight ? "R-Stick" : "L-Stick", idx,
                                              static_cast<double>(angDeg), static_cast<double>(magVal),
                                              static_cast<double>(sx), static_cast<double>(sy));
                        } else {
                            ImGui::SetTooltip("%s F%u: Neutral (0, 0)\nClick to edit orientation",
                                              isRight ? "R-Stick" : "L-Stick", idx);
                        }
                    }
                    if (clicked) {
                        stickPopupFrame_    = row;
                        stickPopupIsRight_  = isRight;
                        stickPopupX_        = sx;
                        stickPopupY_        = sy;
                        stickPopupAngleDeg_ = 0.0f;
                        stickPopupMag_      = 0.0f;
                        StickCartesianToPolar(stickPopupX_, stickPopupY_, stickPopupAngleDeg_, stickPopupMag_);
                        openStickPopupReq_  = true;
                    }
                };
                drawPianoStickCell(kColLStick, false, fr.pad[0].lx, fr.pad[0].ly);
                drawPianoStickCell(kColRStick, true,  fr.pad[0].rx, fr.pad[0].ry);

                // Col 18: CAM (degrees)
                ImGui::TableSetColumnIndex(kColCam);
                if (fr.hasCamOverride) {
                    ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.0f, 1.0f), "%.2f,%.2f",
                                       static_cast<double>(fr.camPitch), static_cast<double>(fr.camYaw));
                } else {
                    ImGui::TextDisabled("-");
                }

                // Col 19: Clickable Hotbar cell (opens Hotbar & KBM/Mouse popup)
                ImGui::TableSetColumnIndex(kColHotbar);
                {
                    char hbBuf[48]{};
                    FormatHotbarSummary(fr.kbmHotbarOn, hbBuf, sizeof(hbBuf));
                    char hbCell[56]{};
                    std::snprintf(hbCell, sizeof(hbCell), "%s##hb", hbBuf);
                    const bool isHbTarget = (kbmPopupOpen && !kbmPopupRangeMode_ && kbmPopupFrame_ == row);
                    const bool hasHb = (hbBuf[0] != '-');
                    ImGui::PushStyleColor(ImGuiCol_Text,
                                          hasHb ? ImVec4(0.95f, 0.80f, 0.35f, 1.0f)
                                                : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                    if (ImGui::Selectable(hbCell, isHbTarget, ImGuiSelectableFlags_None, ImVec2(0.0f, 0.0f))) {
                        OpenKbmEditorPopupFromFrame(row, false);
                    }
                    ImGui::PopStyleColor();
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("Hotbar F%u: %s\nClick to edit Hotbar & KBM/Mouse", idx, hbBuf);
                    }
                }

                // Col 20: Clickable KBM / Mouse cell (strictly separated from D-Pad & Markers)
                ImGui::TableSetColumnIndex(kColKbm);
                {
                    char kmBuf[64]{};
                    FormatKbmMouseSummary(fr, kmBuf, sizeof(kmBuf));
                    char kmCell[72]{};
                    std::snprintf(kmCell, sizeof(kmCell), "%s##km", kmBuf);
                    const bool isKmTarget = (kbmPopupOpen && !kbmPopupRangeMode_ && kbmPopupFrame_ == row);
                    const bool hasKm = (kmBuf[0] != '-');
                    ImGui::PushStyleColor(ImGuiCol_Text,
                                          hasKm ? ImVec4(0.68f, 0.90f, 0.98f, 1.0f)
                                                : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
                    if (ImGui::Selectable(kmCell, isKmTarget, ImGuiSelectableFlags_None, ImVec2(0.0f, 0.0f))) {
                        OpenKbmEditorPopupFromFrame(row, false);
                    }
                    ImGui::PopStyleColor();
                    if (ImGui::IsItemHovered()) {
                        std::string tip;
                        FormatKbmMouseTooltip(fr, tip);
                        ImGui::SetTooltip("%s", tip.c_str());
                    }
                }

                // Col 21: Marker tag
                ImGui::TableSetColumnIndex(kColMarker);
                if (markerLbl) {
                    ImGui::TextColored(ImVec4(0.98f, 0.82f, 0.25f, 1.0f), "[%s]", markerLbl);
                } else {
                    ImGui::TextDisabled("-");
                }

                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }

    // Inline Piano-Roll Stick Orientation Editor Popup (outside table/clipper scope)
    if (openStickPopupReq_) {
        ImGui::OpenPopup("##PianoStickEditorPopup");
        openStickPopupReq_ = false;
    }
    if (ImGui::BeginPopup("##PianoStickEditorPopup")) {
        if (stickPopupFrame_ < 0 || stickPopupFrame_ >= total) {
            ImGui::CloseCurrentPopup();
        } else {
            const ImVec4 hdrCol = stickPopupIsRight_
                ? ImVec4(1.0f, 0.78f, 0.42f, 1.0f)
                : ImVec4(0.45f, 0.85f, 1.0f, 1.0f);
            const ImU32 accentCol = stickPopupIsRight_
                ? IM_COL32(255, 185, 75, 255)
                : IM_COL32(75, 210, 255, 255);
            ImGui::TextColored(hdrCol, "%s Orientation — F%d",
                               stickPopupIsRight_ ? "R-Stick" : "L-Stick", stickPopupFrame_);
            ImGui::Separator();

            DrawStickPadWidget("##PopupStickPad",
                               stickPopupX_, stickPopupY_,
                               stickPopupAngleDeg_, stickPopupMag_,
                               108.0f * uiScale, uiScale, accentCol);

            ImGui::Separator();
            char applySingleLbl[32]{};
            std::snprintf(applySingleLbl, sizeof(applySingleLbl), "Apply F%d##sp1", stickPopupFrame_);
            if (ImGui::Button(applySingleLbl)) {
                tas::TasFrame edited = frames_[static_cast<std::size_t>(stickPopupFrame_)];
                ApplyStickToFrame(edited, stickPopupIsRight_, stickPopupX_, stickPopupY_);
                std::vector<tas::TasFrame> single{ edited };
                ApplyFrameEdit(static_cast<std::uint32_t>(stickPopupFrame_), single, true, true);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            char applyRangeLbl[48]{};
            std::snprintf(applyRangeLbl, sizeof(applyRangeLbl), "Apply Range [%d..%d]##spr", selStart_, selEnd_);
            if (ImGui::Button(applyRangeLbl)) {
                std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
                for (auto& fr : patch) {
                    ApplyStickToFrame(fr, stickPopupIsRight_, stickPopupX_, stickPopupY_);
                }
                ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, true);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Neutral##spn")) {
                stickPopupX_        = 0.0f;
                stickPopupY_        = 0.0f;
                stickPopupAngleDeg_ = 0.0f;
                stickPopupMag_      = 0.0f;
            }
            ImGui::SameLine();
            if (ImGui::Button("Close##spc")) {
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }

    RenderPianoKbmEditorPopup(uiScale, total);

    ImGui::End();
}


} // namespace studio
