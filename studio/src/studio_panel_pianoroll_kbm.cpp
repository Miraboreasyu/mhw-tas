// ============================================================================
//  MHW:I 15.23 Standalone TAS Studio — Piano-Roll Hotbar & KBM/Mouse Popup
// ============================================================================
#include "studio_app.h"
#include "studio_helpers.h"

#include "imgui.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace studio {

void TasStudioApp::OpenKbmEditorPopupFromFrame(std::int32_t frameIdx, bool rangeMode) {
    if (frames_.empty()) return;
    const std::int32_t maxIdx = static_cast<std::int32_t>(frames_.size()) - 1;
    const std::int32_t clamped = std::clamp(frameIdx, 0, maxIdx);
    const tas::TasFrame& fr = frames_[static_cast<std::size_t>(clamped)];

    constexpr std::uint32_t kHotbarShift       = 14U;
    constexpr std::uint32_t kHotbarShiftedMask = 0x03FFC000U;

    kbmPopupFrame_     = clamped;
    kbmPopupRangeMode_ = rangeMode;
    kbmPopupActiveDev_ = (fr.activeDevice != 0U) ? 1 : 0;
    kbmPopupHotbarOn_  = static_cast<std::uint16_t>(fr.kbmHotbarOn & tas::kHotbarAllMask);
    for (int w = 0; w < 4; ++w) {
        kbmPopupPlOn_[w] = fr.kbm.plOn[w];
    }
    kbmPopupPlOn_[1] = (kbmPopupPlOn_[1] & ~kHotbarShiftedMask) |
                       (static_cast<std::uint32_t>(kbmPopupHotbarOn_) << kHotbarShift);
    kbmPopupPlOn_[3] &= 0x3FU;
    kbmPopupUiOn_      = fr.kbm.uiOn;
    kbmPopupMsPlOn_    = fr.mouse.plOn;
    kbmPopupMsPlWheel_ = fr.mouse.plWheel;
    kbmPopupMsUiOn_    = fr.mouse.uiOn;
    kbmPopupMsUiWheel_ = fr.mouse.uiWheel;
    openKbmPopupReq_   = true;
}

void TasStudioApp::RenderPianoKbmEditorPopup(float uiScale, std::int32_t total) {
    if (openKbmPopupReq_) {
        ImGui::OpenPopup("##PianoKbmEditorPopup");
        openKbmPopupReq_ = false;
    }
    if (!ImGui::BeginPopup("##PianoKbmEditorPopup")) {
        return;
    }
    if (total <= 0) {
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }

    constexpr std::uint32_t kHotbarShift       = 14U;
    constexpr std::uint32_t kHotbarShiftedMask = 0x03FFC000U;
    constexpr std::uint8_t  kEdgeKbmAll =
        static_cast<std::uint8_t>(kEdgeRecomputeHotbar | kEdgeRecomputeKbm | kEdgeRecomputeMouse);

    const std::int32_t r0 = std::clamp(selStart_, 0, total - 1);
    const std::int32_t r1 = std::clamp(selEnd_, r0, total - 1);
    const bool singleValid = (kbmPopupFrame_ >= 0 && kbmPopupFrame_ < total);

    if (kbmPopupRangeMode_) {
        ImGui::TextColored(ImVec4(0.95f, 0.80f, 0.35f, 1.0f),
                           "Hotbar / KBM / Mouse Editor — Range [%d..%d]", r0, r1);
    } else {
        ImGui::TextColored(ImVec4(0.95f, 0.80f, 0.35f, 1.0f),
                           "Hotbar / KBM / Mouse Editor — F%d", singleValid ? kbmPopupFrame_ : 0);
    }
    ImGui::Separator();

    // Active device selector (sMhKeyboard+0x2C20)
    ImGui::Text("Active Device:");
    ImGui::SameLine();
    ImGui::RadioButton("Gamepad (0)##kdev0", &kbmPopupActiveDev_, 0);
    ImGui::SameLine();
    ImGui::RadioButton("KBM (1)##kdev1", &kbmPopupActiveDev_, 1);

    // Hotbar F1..F4 & K1..K8
    ImGui::TextDisabled("Hotbar (PL Actions 46..57):");
    for (int hi = 0; hi < kHotbarBitDefCount; ++hi) {
        const auto& def = kHotbarBitDefs[hi];
        if (hi != 0 && hi != 4) ImGui::SameLine();
        const bool on = (kbmPopupHotbarOn_ & def.bit) != 0U;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.80f, 0.62f, 0.16f, 1.0f));
        char lbl[24]{};
        std::snprintf(lbl, sizeof(lbl), "%s##khb", def.label);
        if (ImGui::SmallButton(lbl)) {
            if (on) kbmPopupHotbarOn_ = static_cast<std::uint16_t>(kbmPopupHotbarOn_ & ~def.bit);
            else    kbmPopupHotbarOn_ = static_cast<std::uint16_t>(kbmPopupHotbarOn_ | def.bit);
            kbmPopupPlOn_[1] = (kbmPopupPlOn_[1] & ~kHotbarShiftedMask) |
                               (static_cast<std::uint32_t>(kbmPopupHotbarOn_) << kHotbarShift);
        }
        if (on) ImGui::PopStyleColor();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear Hotbar##khbc")) {
        kbmPopupHotbarOn_ = 0U;
        kbmPopupPlOn_[1] &= ~kHotbarShiftedMask;
    }

    ImGui::Separator();

    // Common MHW 15.23 PL KBM actions
    ImGui::TextDisabled("Common KBM PL Actions:");
    for (int ai = 0; ai < kCommonKbmPlActionCount; ++ai) {
        const auto& def = kCommonKbmPlActions[ai];
        if ((ai % 4) != 0) ImGui::SameLine();
        const int  w  = def.id >> 5;
        const int  b  = def.id & 31;
        const bool on = ((kbmPopupPlOn_[w] >> b) & 1U) != 0U;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.68f, 0.42f, 1.0f));
        char lbl[32]{};
        std::snprintf(lbl, sizeof(lbl), "%s##kca%d", def.shortLabel, def.id);
        if (ImGui::SmallButton(lbl)) {
            kbmPopupPlOn_[w] ^= (1U << b);
            kbmPopupActiveDev_ = 1;
        }
        if (on) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", def.tooltip);
        }
    }

    // Arbitrary PL Action ID 0..101 toggle + active chips
    ImGui::SetNextItemWidth(84.0f * uiScale);
    ImGui::InputInt("Action ID (0..101)##kid", &kbmPopupActionIdInput_, 1, 5);
    kbmPopupActionIdInput_ = std::clamp(kbmPopupActionIdInput_, 0, 101);
    ImGui::SameLine();
    if (ImGui::SmallButton("Toggle ID##ktid")) {
        const int id = kbmPopupActionIdInput_;
        const int w  = id >> 5;
        const int b  = id & 31;
        kbmPopupPlOn_[w] ^= (1U << b);
        if (id >= 46 && id <= 57) {
            kbmPopupHotbarOn_ = static_cast<std::uint16_t>((kbmPopupPlOn_[1] >> kHotbarShift) & tas::kHotbarAllMask);
        }
        kbmPopupActiveDev_ = 1;
    }

    bool anyOtherPl = false;
    for (int id = 0; id < 102; ++id) {
        if (id >= 46 && id <= 57) continue;
        const int w = id >> 5;
        const int b = id & 31;
        if (((kbmPopupPlOn_[w] >> b) & 1U) != 0U) {
            if (!anyOtherPl) {
                ImGui::TextDisabled("Active PL Bits (click to clear):");
                anyOtherPl = true;
            } else {
                ImGui::SameLine();
            }
            char chip[24]{};
            std::snprintf(chip, sizeof(chip), "#%d##kchip", id);
            if (ImGui::SmallButton(chip)) {
                kbmPopupPlOn_[w] &= ~(1U << b);
            }
        }
    }

    ImGui::Separator();

    // Mouse PL & UI controls
    ImGui::Text("PL Mouse:");
    for (int mi = 0; mi < kMouseBtnDefCount; ++mi) {
        ImGui::SameLine();
        const auto& mb = kMouseBtnDefs[mi];
        const bool on = (kbmPopupMsPlOn_ & mb.mask) != 0U;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.32f, 0.56f, 0.85f, 1.0f));
        char mlbl[24]{};
        std::snprintf(mlbl, sizeof(mlbl), "%s##mpl", mb.label);
        if (ImGui::SmallButton(mlbl)) {
            kbmPopupMsPlOn_ ^= mb.mask;
            kbmPopupActiveDev_ = 1;
        }
        if (on) ImGui::PopStyleColor();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(76.0f * uiScale);
    ImGui::InputInt("PL Wheel##mplw", &kbmPopupMsPlWheel_, 120, 120);

    ImGui::Text("UI Mouse:");
    for (int mi = 0; mi < kMouseBtnDefCount; ++mi) {
        ImGui::SameLine();
        const auto& mb = kMouseBtnDefs[mi];
        const bool on = (kbmPopupMsUiOn_ & mb.mask) != 0U;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.58f, 0.44f, 0.72f, 1.0f));
        char mlbl[24]{};
        std::snprintf(mlbl, sizeof(mlbl), "%s##mui", mb.label);
        if (ImGui::SmallButton(mlbl)) {
            kbmPopupMsUiOn_ ^= mb.mask;
            kbmPopupActiveDev_ = 1;
        }
        if (on) ImGui::PopStyleColor();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(76.0f * uiScale);
    ImGui::InputInt("UI Wheel##muiw", &kbmPopupMsUiWheel_, 120, 120);

    if (ImGui::CollapsingHeader("Raw Hex Masks##khx")) {
        const float hexW = 86.0f * uiScale;
        for (int w = 0; w < 4; ++w) {
            if (w > 0) ImGui::SameLine();
            char lbl[24]{};
            std::snprintf(lbl, sizeof(lbl), "plOn[%d]##khp", w);
            ImGui::SetNextItemWidth(hexW);
            if (ImGui::InputScalar(lbl, ImGuiDataType_U32, &kbmPopupPlOn_[w], nullptr, nullptr, "%08X",
                                   ImGuiInputTextFlags_CharsHexadecimal)) {
                if (w == 1) {
                    kbmPopupHotbarOn_ = static_cast<std::uint16_t>((kbmPopupPlOn_[1] >> kHotbarShift) & tas::kHotbarAllMask);
                } else if (w == 3) {
                    kbmPopupPlOn_[3] &= 0x3FU;
                }
            }
        }
        ImGui::SetNextItemWidth(150.0f * uiScale);
        ImGui::InputScalar("uiOn##khu", ImGuiDataType_U64, &kbmPopupUiOn_, nullptr, nullptr, "%016llX",
                           ImGuiInputTextFlags_CharsHexadecimal);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(hexW);
        ImGui::InputScalar("msPlOn##khmp", ImGuiDataType_U32, &kbmPopupMsPlOn_, nullptr, nullptr, "%08X",
                           ImGuiInputTextFlags_CharsHexadecimal);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(hexW);
        ImGui::InputScalar("msUiOn##khmu", ImGuiDataType_U32, &kbmPopupMsUiOn_, nullptr, nullptr, "%08X",
                           ImGuiInputTextFlags_CharsHexadecimal);
    }

    ImGui::Separator();
    ImGui::BeginDisabled(!singleValid);
    char applySingleLbl[32]{};
    std::snprintf(applySingleLbl, sizeof(applySingleLbl), "Apply F%d##kp1", singleValid ? kbmPopupFrame_ : 0);
    if (ImGui::Button(applySingleLbl)) {
        tas::TasFrame edited = frames_[static_cast<std::size_t>(kbmPopupFrame_)];
        ApplyKbmMouseEditToFrame(edited,
                                 static_cast<std::uint8_t>(kbmPopupActiveDev_),
                                 kbmPopupHotbarOn_,
                                 kbmPopupPlOn_,
                                 kbmPopupUiOn_,
                                 kbmPopupMsPlOn_,
                                 kbmPopupMsPlWheel_,
                                 kbmPopupMsUiOn_,
                                 kbmPopupMsUiWheel_);
        std::vector<tas::TasFrame> single{ edited };
        ApplyFrameEdit(static_cast<std::uint32_t>(kbmPopupFrame_), single, true, true, kEdgeKbmAll);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    char applyRangeLbl[48]{};
    std::snprintf(applyRangeLbl, sizeof(applyRangeLbl), "Apply Range [%d..%d]##kpr", r0, r1);
    if (ImGui::Button(applyRangeLbl)) {
        std::vector<tas::TasFrame> patch(frames_.begin() + r0, frames_.begin() + r1 + 1);
        for (auto& fr : patch) {
            ApplyKbmMouseEditToFrame(fr,
                                     static_cast<std::uint8_t>(kbmPopupActiveDev_),
                                     kbmPopupHotbarOn_,
                                     kbmPopupPlOn_,
                                     kbmPopupUiOn_,
                                     kbmPopupMsPlOn_,
                                     kbmPopupMsPlWheel_,
                                     kbmPopupMsUiOn_,
                                     kbmPopupMsUiWheel_);
        }
        ApplyFrameEdit(static_cast<std::uint32_t>(r0), patch, true, true, kEdgeKbmAll);
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear KBM/Mouse##kpclr")) {
        kbmPopupActiveDev_ = 0;
        kbmPopupHotbarOn_  = 0U;
        std::memset(kbmPopupPlOn_, 0, sizeof(kbmPopupPlOn_));
        kbmPopupUiOn_      = 0ULL;
        kbmPopupMsPlOn_    = 0U;
        kbmPopupMsPlWheel_ = 0;
        kbmPopupMsUiOn_    = 0U;
        kbmPopupMsUiWheel_ = 0;
    }
    ImGui::SameLine();
    if (ImGui::Button("Close##kpc")) {
        ImGui::CloseCurrentPopup();
    }

    ImGui::EndPopup();
}

} // namespace studio
