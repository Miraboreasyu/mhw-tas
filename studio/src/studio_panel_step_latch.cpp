// ============================================================================
//  MHW:I 15.23 Standalone TAS Studio — Condition Step & Input Latch Panel
// ============================================================================
#include "studio_app.h"
#include "studio_helpers.h"
#include "tas_telemetry.h"

#include "imgui.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace studio {

void TasStudioApp::RenderStepAndLatchPanel() {
    if (!ImGui::Begin("Condition Step & Input Latch")) {
        ImGui::End();
        return;
    }

    const float uiScale = std::max(0.75f, ImGui::GetFontSize() / 16.0f);
    const bool  conn    = ipc_.IsConnected();

    // Auto-wrapping button flow helper: never clips past right edge at any panel width or DPI!
    const float padX   = ImGui::GetStyle().FramePadding.x * 2.0f;
    const float itemSp = ImGui::GetStyle().ItemSpacing.x;

    // ---- Section 1: Condition-Gated Stepping (Granular Cancel/Buf + Combat/Fatalis) ----
    if (ImGui::CollapsingHeader("Condition-Gated Stepping (0-Overshoot)", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::BeginDisabled(!conn);

        // Parameter inputs (DPI-scaled and auto-wrapped cleanly)
        const float winRight = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        auto wrapIfNeeded = [&](float nextWidth) {
            const float nextX = ImGui::GetItemRectMax().x + itemSp + nextWidth;
            if (nextX <= winRight) {
                ImGui::SameLine();
            }
        };

        ImGui::SetNextItemWidth(62.0f * uiScale);
        ImGui::InputInt("MaxF##CondMax", &condMaxFrames_, 0, 0);
        condMaxFrames_ = std::clamp(condMaxFrames_, 1, 36000);
        wrapIfNeeded(96.0f * uiScale);
        ImGui::SetNextItemWidth(46.0f * uiScale);
        ImGui::InputInt("OC-F##CondOc", &condOverchargeF_, 0, 0);
        condOverchargeF_ = std::clamp(condOverchargeF_, 0, 120);
        wrapIfNeeded(104.0f * uiScale);
        ImGui::SetNextItemWidth(56.0f * uiScale);
        ImGui::InputInt("ActID##CondAct", &condActIdInput_, 0, 0);
        if (condActIdInput_ < 0) condActIdInput_ = 0;

        auto fireCond = [&](tas::TasCondStepKind kind, std::uint32_t param) {
            tas::TasCondStepSpec spec{};
            spec.kind      = kind;
            spec.param     = param;
            spec.maxFrames = static_cast<std::uint32_t>(condMaxFrames_);
            std::string msg;
            const bool ok = ipc_.StepUntil(spec, &msg);
            SetStatusBanner(ok ? ("StepUntil armed: " + tas::FormatCondStepSpec(spec)) : ipc_.LastError(), !ok);
        };

        auto renderButtonRow = [&](const char* groupLabel, bool& firstInGroup, const char* label,
                                   const char* tip, tas::TasCondStepKind kind, std::uint32_t param,
                                   const ImVec4* optColor = nullptr) {
            (void)groupLabel;
            const float btnW = ImGui::CalcTextSize(label, nullptr, true).x + padX;
            if (!firstInGroup) {
                const float nextX = ImGui::GetItemRectMax().x + itemSp + btnW;
                if (nextX <= winRight) {
                    ImGui::SameLine();
                }
            }
            firstInGroup = false;
            if (optColor) ImGui::PushStyleColor(ImGuiCol_Button, *optColor);
            const bool clicked = ImGui::SmallButton(label);
            if (optColor) ImGui::PopStyleColor();
            if (tip && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", tip);
            }
            if (clicked) fireCond(kind, param);
        };

        // Group A: Greatsword Charge
        ImGui::TextDisabled("GS Charge:");
        {
            bool first = true;
            const ImVec4 chgCol(0.24f, 0.45f, 0.72f, 1.0f);
            renderButtonRow("chg", first, "Chg Lv1", "Step until GS charge reaches Level 1",
                            tas::TasCondStepKind::GsChargeLevel, 1U, &chgCol);
            renderButtonRow("chg", first, "Chg Lv2", "Step until GS charge reaches Level 2",
                            tas::TasCondStepKind::GsChargeLevel, 2U, &chgCol);
            renderButtonRow("chg", first, "Chg Lv3", "Step until GS charge reaches Level 3",
                            tas::TasCondStepKind::GsChargeLevel, 3U, &chgCol);
            char ocLbl[32]{};
            std::snprintf(ocLbl, sizeof(ocLbl), "OC <=%dF", condOverchargeF_);
            renderButtonRow("chg", first, ocLbl, "Step until remaining frames before Overcharge <= OC-F (at active FPS)",
                            tas::TasCondStepKind::GsOverchargeMargin, static_cast<std::uint32_t>(condOverchargeF_), &chgCol);
        }

        // Group B: Granular Cancel / Derive Windows (`PlMotionInput` Exec vs Pre-Input Buffer)
        ImGui::TextDisabled("Cancel (Exec) & Pre-Input Buffer:");
        {
            bool first = true;
            const ImVec4 execCol(0.18f, 0.52f, 0.34f, 1.0f);
            const ImVec4 bufCol(0.16f, 0.46f, 0.58f, 1.0f);
            renderButtonRow("can", first, "Next Chg (Y)",
                            "Primary attack / Next Charge EXEC window opens (CS->SCS, SCS->TCS via Y/LMB)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::ChargeY), &execCol);
            renderButtonRow("can", first, "Chg Buf (Y)",
                            "Earliest frame to press & hold Y/LMB to pre-input buffer Next Charge!",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::ChargeYBuf), &bufCol);
            renderButtonRow("can", first, "Tackle (B)",
                            "Secondary attack / Tackle / Wide Slash EXEC window opens (B/RMB)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::TackleB), &execCol);
            renderButtonRow("can", first, "B Buf",
                            "Pre-input buffer window opens for Tackle / Wide Slash (B/RMB)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::TackleBBuf), &bufCol);
            renderButtonRow("can", first, "Roll (A)",
                            "Dodge / Roll cancel EXEC window opens (A/Space)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::RollA), &execCol);
            renderButtonRow("can", first, "Roll Buf",
                            "Pre-input buffer window opens for Dodge / Roll (A/Space)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::RollABuf), &bufCol);
            renderButtonRow("can", first, "Slinger (LT)",
                            "Slinger Burst / Aim Combo cancel EXEC window opens (LT/L2)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::Slinger), &execCol);
            renderButtonRow("can", first, "Guard (RT)",
                            "Guard cancel EXEC window opens (RT/R2)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::GuardRT), &execCol);
            renderButtonRow("can", first, "Sheathe (RB)",
                            "Sheathe / Dash / Item cancel EXEC window opens (RB/X)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::SheatheRB), &execCol);
            renderButtonRow("can", first, "Y+B",
                            "Rising Slash / Kick (Y+B) EXEC window opens",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::YB), &execCol);
            renderButtonRow("can", first, "Move",
                            "Walk / Move recovery window opens (L-Stick)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::Move), &execCol);
            renderButtonRow("can", first, "Any Cancel",
                            "Any combat cancel EXEC window opens (excludes Charge Aim/Hold noise)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::AnyExec));
        }

        // Group C: Combat, Hitstop & Universal Monster Parts
        ImGui::TextDisabled("Combat & Monster:");
        {
            const int livePartMax = (hasShm_ && shm_.telemetry.emPartFlinchCount > 0U &&
                                     shm_.telemetry.emPartFlinchCount <= tas::kTasMaxMonsterParts)
                ? static_cast<int>(shm_.telemetry.emPartFlinchCount)
                : static_cast<int>(tas::kTasMaxMonsterParts);
            if (condPartIdx_ < 0 || condPartIdx_ > livePartMax) condPartIdx_ = 0;
            const bool isFat = hasShm_ && (shm_.telemetry.hasFatalis != 0U);
            char partPreview[32]{};
            if (condPartIdx_ == 0) {
                std::snprintf(partPreview, sizeof(partPreview), "Any Part");
            } else if (isFat && condPartIdx_ == 1) {
                std::snprintf(partPreview, sizeof(partPreview), "Part 1 (Head)");
            } else {
                std::snprintf(partPreview, sizeof(partPreview), "Part %d", condPartIdx_);
            }
            wrapIfNeeded(112.0f * uiScale);
            ImGui::SetNextItemWidth(108.0f * uiScale);
            if (ImGui::BeginCombo("##CondPart", partPreview)) {
                if (ImGui::Selectable("Any Part", condPartIdx_ == 0)) condPartIdx_ = 0;
                for (int p = 1; p <= livePartMax; ++p) {
                    char opt[40]{};
                    if (isFat && p == 1) {
                        std::snprintf(opt, sizeof(opt), "Part 1 (Head)");
                    } else {
                        std::snprintf(opt, sizeof(opt), "Part %d", p);
                    }
                    if (ImGui::Selectable(opt, condPartIdx_ == p)) condPartIdx_ = p;
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("Target monster part for Part Flinch & Part Break (universal across all large monsters)");
            }

            const std::uint32_t partParam = (condPartIdx_ == 0)
                ? tas::kCondPartAny : static_cast<std::uint32_t>(condPartIdx_ - 1);

            bool first = true;
            const ImVec4 hsCol(0.66f, 0.34f, 0.22f, 1.0f);
            const ImVec4 emCol(0.50f, 0.28f, 0.62f, 1.0f);
            renderButtonRow("cbt", first, "Hitstop In",
                            "First frame entering true hitstop freeze/slowdown (state 0/1)",
                            tas::TasCondStepKind::HitstopEnter, 0U, &hsCol);
            renderButtonRow("cbt", first, "Hitstop Out",
                            "First active 1.00x frame exiting hitstop freeze (does not wait for Post cooldown!)",
                            tas::TasCondStepKind::HitstopExit, 0U, &hsCol);
            renderButtonRow("cbt", first, "Pl Idle",
                            "Player returns to idle (Act 1:0)",
                            tas::TasCondStepKind::PlayerIdle, 0U);
            renderButtonRow("cbt", first, "Pl Act",
                            "Player action changes (ActID=0) or matches ActID",
                            tas::TasCondStepKind::PlayerActionChange, static_cast<std::uint32_t>(condActIdInput_));
            renderButtonRow("cbt", first, "Em Act",
                            "Target monster action changes (ActID=0) or matches ActID",
                            tas::TasCondStepKind::EmActionChange, static_cast<std::uint32_t>(condActIdInput_), &emCol);
            renderButtonRow("cbt", first, "Part Flinch",
                            "Actual monster part flinch triggers (Any or selected Part 1..N; ignores unflinchable 0-HP clamp)",
                            tas::TasCondStepKind::EmHeadFlinch, partParam, &emCol);
            renderButtonRow("cbt", first, "Part Break",
                            "Monster part break triggers (Any or selected Part 1..N via DamageBreakParts)",
                            tas::TasCondStepKind::EmHeadBreak, partParam, &emCol);
            renderButtonRow("cbt", first, "Phase",
                            "Fatalis phase changes (P1->P2->P3)",
                            tas::TasCondStepKind::EmPhaseChange, 0U, &emCol);
        }

        const bool active = hasShm_ && ((shm_.flags & tas::kShmFlagCondStepActive) != 0U);
        if (active) {
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.80f, 0.22f, 0.22f, 1.0f));
            if (ImGui::SmallButton("Cancel Active StepUntil")) {
                std::string msg;
                const bool ok = ipc_.CancelStepUntil(&msg);
                SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
            }
            ImGui::PopStyleColor();
            ImGui::SameLine();
            tas::TasCondStepSpec curSpec{};
            curSpec.kind      = static_cast<tas::TasCondStepKind>(shm_.condStepKind);
            curSpec.param     = shm_.condStepParam;
            curSpec.maxFrames = shm_.condStepMaxFrames;
            ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "Running %s (%u/%uF)",
                               tas::FormatCondStepSpec(curSpec).c_str(),
                               shm_.condStepElapsedFrames, shm_.condStepMaxFrames);
        }
        if (hasShm_ && shm_.lastCondStepReason[0] != '\0') {
            const bool timedOut = (shm_.flags & tas::kShmFlagCondStepTimedOut) != 0U;
            ImGui::TextWrapped("%s: %s", timedOut ? "Last (TIMEOUT)" : "Last", shm_.lastCondStepReason);
        }
        ImGui::EndDisabled();
    }

    ImGui::Separator();

    // ---- Section 2: Pause Input Latch ----
    if (ImGui::CollapsingHeader("Pause Input Latch (Hold & 1F Pulse)", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (hasShm_ && shm_.latch.armed) {
            ImGui::TextColored(ImVec4(0.35f, 0.92f, 0.55f, 1.0f),
                               "Remote Latch ARMED (Hold=0x%X Pulse=0x%X Hotbar=0x%03X/0x%03X)",
                               shm_.latch.holdPadButtons, shm_.latch.pulsePadButtons,
                               shm_.latch.holdHotbar, shm_.latch.pulseHotbar);
        } else {
            ImGui::TextDisabled("Remote Latch: inactive");
        }

        if (ImGui::BeginTable("##LatchPadGrid", 4, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchSame)) {
            for (int i = 0; i < 16; ++i) {
                if ((i % 4) == 0) ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(i % 4);
                const auto& def = kLatchPadDefs[i];
                ImGui::PushID(i);
                const bool h = (uiLatch_.holdPadButtons & def.padBit) != 0U;
                const bool p = (uiLatch_.pulsePadButtons & def.padBit) != 0U;
                ImGui::Text("%s", def.label);
                ImGui::SameLine();
                if (h) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.65f, 0.35f, 1.0f));
                if (ImGui::SmallButton("H")) {
                    if (h) uiLatch_.holdPadButtons &= ~def.padBit;
                    else   uiLatch_.holdPadButtons |= def.padBit;
                }
                if (h) ImGui::PopStyleColor();
                ImGui::SameLine();
                if (p) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.82f, 0.52f, 0.16f, 1.0f));
                if (ImGui::SmallButton("P")) {
                    if (p) uiLatch_.pulsePadButtons &= ~def.padBit;
                    else   uiLatch_.pulsePadButtons |= def.padBit;
                }
                if (p) ImGui::PopStyleColor();
                ImGui::PopID();
            }
            ImGui::EndTable();
        }

        // Hotbar 1F Pulse buttons (F1..F4, K1..K8)
        ImGui::Text("Hotbar 1F Pulse:");
        for (int i = 0; i < 4; ++i) {
            ImGui::SameLine();
            const std::uint16_t bit = static_cast<std::uint16_t>(1U << i);
            const bool on = (uiLatch_.pulseHotbar & bit) != 0U;
            char lbl[16]{};
            std::snprintf(lbl, sizeof(lbl), "F%d##lhb", i + 1);
            if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.82f, 0.52f, 0.16f, 1.0f));
            if (ImGui::SmallButton(lbl)) uiLatch_.pulseHotbar ^= bit;
            if (on) ImGui::PopStyleColor();
        }
        for (int i = 0; i < 8; ++i) {
            if (i > 0) ImGui::SameLine();
            const std::uint16_t bit = static_cast<std::uint16_t>(1U << (4 + i));
            const bool on = (uiLatch_.pulseHotbar & bit) != 0U;
            char lbl[16]{};
            std::snprintf(lbl, sizeof(lbl), "K%d##lhb", i + 1);
            if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.82f, 0.52f, 0.16f, 1.0f));
            if (ImGui::SmallButton(lbl)) uiLatch_.pulseHotbar ^= bit;
            if (on) ImGui::PopStyleColor();
        }

        // Analog Stick & Camera Overrides (2D Circular Stick Pad + Polar/Cartesian synced with uiLatch_)
        bool useStick = (uiLatch_.hasStick != 0U);
        if (ImGui::Checkbox("Override Sticks", &useStick)) uiLatch_.hasStick = useStick ? 1U : 0U;
        if (useStick) {
            const float latchPadSz   = 96.0f * uiScale;
            const bool  latchTwoCols = (ImGui::GetContentRegionAvail().x >= 430.0f * uiScale);
            auto drawLatchStick = [&](bool isRight, float& sx, float& sy, float& ang, float& mag) {
                ImGui::TextColored(isRight ? ImVec4(1.0f, 0.78f, 0.42f, 1.0f) : ImVec4(0.45f, 0.85f, 1.0f, 1.0f),
                                   "%s", isRight ? "R-Stick (Latch)" : "L-Stick (Latch)");
                DrawStickPadWidget(isRight ? "##LatchRPad" : "##LatchLPad",
                                   sx, sy, ang, mag, latchPadSz, uiScale,
                                   isRight ? IM_COL32(255, 185, 75, 255) : IM_COL32(75, 210, 255, 255));
            };
            if (latchTwoCols && ImGui::BeginTable("##LatchStickGrid", 2, ImGuiTableFlags_SizingStretchSame)) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                drawLatchStick(false, uiLatch_.lx, uiLatch_.ly, latchLAngleDeg_, latchLMag_);
                ImGui::TableSetColumnIndex(1);
                drawLatchStick(true,  uiLatch_.rx, uiLatch_.ry, latchRAngleDeg_, latchRMag_);
                ImGui::EndTable();
            } else {
                drawLatchStick(false, uiLatch_.lx, uiLatch_.ly, latchLAngleDeg_, latchLMag_);
                ImGui::Spacing();
                drawLatchStick(true,  uiLatch_.rx, uiLatch_.ry, latchRAngleDeg_, latchRMag_);
            }
        }

        bool useCam = (uiLatch_.hasCam != 0U);
        if (ImGui::Checkbox("Override Camera (deg)", &useCam)) uiLatch_.hasCam = useCam ? 1U : 0U;
        if (useCam) {
            ImGui::SetNextItemWidth(82.0f * uiScale); ImGui::DragFloat("Pitch##l", &uiLatch_.camPitch, 0.25f, -80.0f, 80.0f, "%.2f");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(86.0f * uiScale); ImGui::DragFloat("Yaw##l",   &uiLatch_.camYaw,   0.50f, -180.0f, 180.0f, "%.2f");
            if (conn && hasShm_ && shm_.telemetry.hasCamera) {
                ImGui::SameLine();
                if (ImGui::SmallButton("From Live")) {
                    uiLatch_.camPitch = shm_.telemetry.camPitch;
                    uiLatch_.camYaw   = shm_.telemetry.camYaw;
                }
            }
            float lAimP = 0.0f, lAimY = 0.0f;
            if (conn && hasShm_ &&
                tas::ComputeFatalisHeadAimAnglesDeg(shm_.telemetry, headAimYawOffDeg_, headAimYawOnly_, lAimP, lAimY)) {
                ImGui::SameLine();
                if (ImGui::SmallButton("Aim Head##l")) {
                    uiLatch_.camPitch = lAimP;
                    uiLatch_.camYaw   = lAimY;
                }
            }
        }

        ImGui::BeginDisabled(!conn);
        if (ImGui::Button("Apply Latch")) {
            const bool anyInput =
                (uiLatch_.holdPadButtons != 0U) || (uiLatch_.pulsePadButtons != 0U) ||
                (uiLatch_.holdHotbar != 0U) || (uiLatch_.pulseHotbar != 0U) ||
                (uiLatch_.hasStick != 0U) || (uiLatch_.hasCam != 0U) || (uiLatch_.hasCmdOverride != 0U);
            std::string msg;
            if (!anyInput) {
                uiLatch_.armed = 0U;
                const bool ok = ipc_.ClearLatch(&msg);
                SetStatusBanner(ok ? "Latch cleared (no active inputs)" : ipc_.LastError(), !ok);
            } else {
                uiLatch_.armed = 1U;
                uiLatch_.lt    = ((uiLatch_.holdPadButtons | uiLatch_.pulsePadButtons) & tas::kPadBitLT) ? 1.0f : 0.0f;
                uiLatch_.rt    = ((uiLatch_.holdPadButtons | uiLatch_.pulsePadButtons) & tas::kPadBitRT) ? 1.0f : 0.0f;
                const bool ok = ipc_.SetLatch(uiLatch_, &msg);
                SetStatusBanner(ok ? "Latch applied" : ipc_.LastError(), !ok);
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear Latch")) {
            uiLatch_        = tas::TasShmLatchPod{};
            latchLAngleDeg_ = 0.0f;
            latchLMag_      = 0.0f;
            latchRAngleDeg_ = 0.0f;
            latchRMag_      = 0.0f;
            std::string msg;
            const bool ok = ipc_.ClearLatch(&msg);
            SetStatusBanner(ok ? "Latch cleared" : ipc_.LastError(), !ok);
        }
        ImGui::EndDisabled();
    }

    ImGui::End();
}


} // namespace studio
