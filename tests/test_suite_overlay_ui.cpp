// ============================================================================
//  Offline Test Suite 66: Unified 2D Overlay Integration (`tas_overlay_ui`)
//  - Verifies `[hotkeys]` INI parse/format round-trip & `mhw_tas.ini` persistence
//  - Verifies null/invalid MhwOverlayApi resilience (silent no-op, zero crash)
//  - Verifies 1 Tab ("tas.main", order 10), 4 individually hideable HUD layers,
//    and all 12 TAS hotkeys registered via `MhwOverlayInputApi::RegisterHotkey`
//    with `IgnoreWhenTyping | ConsumeKey`
//  - Verifies every single hotkey trigger (incl. F6 Pause+Open -> SetActiveTab +
//    SetPanelOpen(true) + FocusTabContent(), and F6 toggle back -> Resume +
//    SetPanelOpen(false) when already paused & open)
//  - Verifies 0-vertex Hub/Title idle, live quest frame counter, active TAS
//    rewind bar + diamond markers, Monster HP bar + gauges, Monster Action,
//    Input Viewer, and CleanScreenshot gating
//  - Verifies ALL 6 Studio-parity sub-views (`Play`, `Step`, `Frames`, `RNG`,
//    `Info`, `Config`) render cleanly and dispatch exact `TasPendingCmd` entries
//  - Verifies 100% single-source-of-truth HUD visibility sync & hotkey conflict
//    badge + dynamic `UpdateHotkeyBinding`
//  - Verifies clean idempotent unregister of tab + 4 layers + 12 hotkeys on Shutdown
// ============================================================================
#include "test_common.h"

#include <unordered_map>

namespace {

struct MockLayerRecord {
    MhwOverlayLayerHandle handle   = MHW_OVERLAY_INVALID_HANDLE;
    std::string           id;
    std::string           ownerMod;
    std::string           displayName;
    std::uint32_t         bucket   = 99U;
    std::int32_t          zOrder   = -1;
    std::uint32_t         flags    = 0U;
    bool                  visible  = false;
    MhwOverlayRenderFn    onRender = nullptr;
    void*                 userData = nullptr;
};

struct MockHotkeyRecord {
    MhwOverlayHotkeyHandle handle    = MHW_OVERLAY_INVALID_HANDLE;
    std::string            id;
    std::string            ownerMod;
    std::string            displayName;
    std::uint32_t          vkCode    = 0U;
    std::uint32_t          modifiers = 0U;
    std::uint32_t          flags     = 0U;
    bool                   conflict  = false;
    MhwOverlayHotkeyFn     onTrigger = nullptr;
    void*                  userData  = nullptr;
};

struct MockOverlayRecorder {
    std::uint32_t         regTabCalls         = 0U;
    std::uint32_t         unregTabCalls       = 0U;
    std::uint32_t         setActiveTabCalls   = 0U;
    std::uint32_t         setPanelOpenCalls   = 0U;
    std::uint32_t         focusTabContentCalls= 0U;
    std::uint32_t         regLayerCalls       = 0U;
    std::uint32_t         unregLayerCalls     = 0U;
    std::uint32_t         setVisCalls         = 0U;
    std::uint32_t         saveConfigCalls     = 0U;
    std::uint32_t         regHotkeyCalls      = 0U;
    std::uint32_t         unregHotkeyCalls    = 0U;
    std::uint32_t         updateHotkeyCalls   = 0U;

    bool                  panelOpen           = false;
    MhwOverlayTabHandle   activeTab           = MHW_OVERLAY_INVALID_HANDLE;
    MhwOverlayTabHandle   issuedTabHandle     = 0x1001ULL;
    MhwOverlayLayerHandle nextLayerHandle     = 0x2001ULL;
    MhwOverlayHotkeyHandle nextHotkeyHandle   = 0x3001ULL;
    MhwOverlayTabHandle   unregTabHandle      = 0ULL;
    std::vector<MhwOverlayLayerHandle>  unregLayerHandles;
    std::vector<MhwOverlayHotkeyHandle> unregHotkeyHandles;

    std::string           regTabId;
    std::string           regTabOwner;
    std::string           regTabLabel;
    std::int32_t          regTabOrder         = -1;
    MhwOverlayTabDrawFn   regTabFn            = nullptr;
    void*                 regTabUserData      = nullptr;

    std::vector<MockLayerRecord> layers;
    std::unordered_map<MhwOverlayLayerHandle, std::size_t> handleToIdx;

    std::vector<MockHotkeyRecord> hotkeys;
    std::unordered_map<MhwOverlayHotkeyHandle, std::size_t> hkHandleToIdx;

    // Draw & UI call counters
    std::uint32_t         beginHudCalls       = 0U;
    std::uint32_t         endHudCalls         = 0U;
    std::uint32_t         statusPillCalls     = 0U;
    std::uint32_t         progressBarCalls    = 0U;
    MhwOvlCol32           lastProgressCol     = 0U;
    float                 lastProgressFrac    = -1.0f;
    std::uint32_t         addLineCalls        = 0U;
    std::uint32_t         addPolylineCalls    = 0U;
    std::uint32_t         addRectCalls        = 0U;
    std::uint32_t         addRectFilledCalls  = 0U;
    std::uint32_t         addCircleCalls      = 0U;
    std::uint32_t         addCircleFillCalls  = 0U;
    std::uint32_t         addPolyFilledCalls  = 0U;
    std::uint32_t         addTextCalls        = 0U;
    std::vector<std::string> hudWidgetIds;
    std::vector<MhwOvlVec2>  hudWidgetPositions;
    std::vector<std::string> statusPills;
    std::vector<std::string> texts;
    std::vector<std::string> progressOverlays;
    std::vector<std::string> comboPreviews;
    std::vector<std::string> selectables;
    std::unordered_map<std::string, bool> observedCheckboxes;

    // Interactive click simulation
    std::string           clickLabel;
    std::string           openComboLabel;
    bool                  sliderOverride      = false;
    std::string           sliderLabel;
    float                 sliderValue         = 0.0f;
    bool                  disabledActive      = false;
    int                   disabledDepth       = 0;

    void ResetFrameCounters() {
        beginHudCalls      = 0U;
        endHudCalls        = 0U;
        statusPillCalls    = 0U;
        progressBarCalls   = 0U;
        lastProgressCol    = 0U;
        lastProgressFrac   = -1.0f;
        addLineCalls       = 0U;
        addPolylineCalls   = 0U;
        addRectCalls       = 0U;
        addRectFilledCalls = 0U;
        addCircleCalls     = 0U;
        addCircleFillCalls = 0U;
        addPolyFilledCalls = 0U;
        addTextCalls       = 0U;
        hudWidgetIds.clear();
        hudWidgetPositions.clear();
        statusPills.clear();
        texts.clear();
        progressOverlays.clear();
        comboPreviews.clear();
        selectables.clear();
        observedCheckboxes.clear();
        disabledActive = false;
        disabledDepth  = 0;
    }

    const MockLayerRecord* FindLayerById(const char* id) const {
        if (!id) return nullptr;
        for (const auto& l : layers) {
            if (l.id == id) return &l;
        }
        return nullptr;
    }

    MockHotkeyRecord* FindHotkeyById(const char* id) {
        if (!id) return nullptr;
        for (auto& h : hotkeys) {
            if (h.id == id) return &h;
        }
        return nullptr;
    }
};

MockOverlayRecorder g_mockOvl;

MhwOverlayTabHandle MHW_OVERLAY_CALL Mock_RegisterTab(const MhwOverlayTabDesc* desc) {
    ++g_mockOvl.regTabCalls;
    if (desc) {
        g_mockOvl.regTabId       = desc->id ? desc->id : "";
        g_mockOvl.regTabOwner    = desc->ownerMod ? desc->ownerMod : "";
        g_mockOvl.regTabLabel    = desc->label ? desc->label : "";
        g_mockOvl.regTabOrder    = desc->sortOrder;
        g_mockOvl.regTabFn       = desc->onDrawTab;
        g_mockOvl.regTabUserData = desc->userData;
    }
    return g_mockOvl.issuedTabHandle;
}

void MHW_OVERLAY_CALL Mock_UnregisterTab(MhwOverlayTabHandle tab) {
    ++g_mockOvl.unregTabCalls;
    g_mockOvl.unregTabHandle = tab;
}

void MHW_OVERLAY_CALL Mock_SetActiveTab(MhwOverlayTabHandle tab) {
    ++g_mockOvl.setActiveTabCalls;
    g_mockOvl.activeTab = tab;
}

MhwOverlayTabHandle MHW_OVERLAY_CALL Mock_GetActiveTab(void) {
    return g_mockOvl.activeTab;
}

void MHW_OVERLAY_CALL Mock_SetPanelOpen(bool open) {
    ++g_mockOvl.setPanelOpenCalls;
    g_mockOvl.panelOpen = open;
}

bool MHW_OVERLAY_CALL Mock_IsPanelOpen(void) {
    return g_mockOvl.panelOpen;
}

void MHW_OVERLAY_CALL Mock_FocusTabContent(void) {
    ++g_mockOvl.focusTabContentCalls;
}

MhwOverlayLayerHandle MHW_OVERLAY_CALL Mock_RegisterLayer(const MhwOverlayLayerDesc* desc) {
    ++g_mockOvl.regLayerCalls;
    const MhwOverlayLayerHandle h = g_mockOvl.nextLayerHandle++;
    MockLayerRecord rec{};
    rec.handle = h;
    if (desc) {
        rec.id          = desc->id ? desc->id : "";
        rec.ownerMod    = desc->ownerMod ? desc->ownerMod : "";
        rec.displayName = desc->displayName ? desc->displayName : "";
        rec.bucket      = desc->bucket;
        rec.zOrder      = desc->zOrder;
        rec.flags       = desc->flags;
        rec.visible     = (desc->flags & kMhwOverlayLayerFlagVisibleByDefault) != 0U;
        rec.onRender    = desc->onRender;
        rec.userData    = desc->userData;
    }
    g_mockOvl.handleToIdx[h] = g_mockOvl.layers.size();
    g_mockOvl.layers.push_back(rec);
    return h;
}

void MHW_OVERLAY_CALL Mock_UnregisterLayer(MhwOverlayLayerHandle layer) {
    ++g_mockOvl.unregLayerCalls;
    g_mockOvl.unregLayerHandles.push_back(layer);
}

void MHW_OVERLAY_CALL Mock_SetLayerVisible(MhwOverlayLayerHandle layer, bool visible) {
    ++g_mockOvl.setVisCalls;
    auto it = g_mockOvl.handleToIdx.find(layer);
    if (it != g_mockOvl.handleToIdx.end()) {
        g_mockOvl.layers[it->second].visible = visible;
    }
}

bool MHW_OVERLAY_CALL Mock_IsLayerVisible(MhwOverlayLayerHandle layer) {
    auto it = g_mockOvl.handleToIdx.find(layer);
    if (it != g_mockOvl.handleToIdx.end()) {
        return g_mockOvl.layers[it->second].visible;
    }
    return false;
}

bool MHW_OVERLAY_CALL Mock_SaveConfigNow(void) {
    ++g_mockOvl.saveConfigCalls;
    return true;
}

MhwOverlayHotkeyHandle MHW_OVERLAY_CALL Mock_RegisterHotkey(const MhwOverlayHotkeyDesc* desc) {
    ++g_mockOvl.regHotkeyCalls;
    const MhwOverlayHotkeyHandle h = g_mockOvl.nextHotkeyHandle++;
    MockHotkeyRecord rec{};
    rec.handle = h;
    if (desc) {
        rec.id          = desc->id ? desc->id : "";
        rec.ownerMod    = desc->ownerMod ? desc->ownerMod : "";
        rec.displayName = desc->displayName ? desc->displayName : "";
        rec.vkCode      = desc->vkCode;
        rec.modifiers   = desc->modifiers;
        rec.flags       = desc->flags;
        rec.onTrigger   = desc->onTrigger;
        rec.userData    = desc->userData;
    }
    g_mockOvl.hkHandleToIdx[h] = g_mockOvl.hotkeys.size();
    g_mockOvl.hotkeys.push_back(rec);
    return h;
}

void MHW_OVERLAY_CALL Mock_UnregisterHotkey(MhwOverlayHotkeyHandle handle) {
    ++g_mockOvl.unregHotkeyCalls;
    g_mockOvl.unregHotkeyHandles.push_back(handle);
}

bool MHW_OVERLAY_CALL Mock_UpdateHotkeyBinding(MhwOverlayHotkeyHandle handle, std::uint32_t vkCode, std::uint32_t modifiers) {
    ++g_mockOvl.updateHotkeyCalls;
    auto it = g_mockOvl.hkHandleToIdx.find(handle);
    if (it != g_mockOvl.hkHandleToIdx.end()) {
        g_mockOvl.hotkeys[it->second].vkCode    = vkCode;
        g_mockOvl.hotkeys[it->second].modifiers = modifiers;
        return true;
    }
    return false;
}

bool MHW_OVERLAY_CALL Mock_HasHotkeyConflict(MhwOverlayHotkeyHandle handle) {
    auto it = g_mockOvl.hkHandleToIdx.find(handle);
    if (it != g_mockOvl.hkHandleToIdx.end()) {
        return g_mockOvl.hotkeys[it->second].conflict;
    }
    return false;
}

MhwOvlVec2 MHW_OVERLAY_CALL Mock_GetContentRegionAvail(void) { return { 580.0f, 680.0f }; }
void MHW_OVERLAY_CALL Mock_SameLine(float, float) {}
void MHW_OVERLAY_CALL Mock_AlignTextToFramePadding(void) {}
MhwOvlVec2 MHW_OVERLAY_CALL Mock_CalcTextSize(const char* text, float) {
    return { text ? static_cast<float>(std::strlen(text)) * 7.0f : 0.0f, 14.0f };
}
void MHW_OVERLAY_CALL Mock_Separator(void) {}
void MHW_OVERLAY_CALL Mock_SeparatorText(const char*) {}
MhwOvlVec2 MHW_OVERLAY_CALL Mock_GetCursorScreenPos(void) { return { 820.0f, 36.0f }; }
void MHW_OVERLAY_CALL Mock_SetNextItemWidth(float) {}
void MHW_OVERLAY_CALL Mock_PushIdInt(std::int32_t) {}
void MHW_OVERLAY_CALL Mock_PopId(void) {}
void MHW_OVERLAY_CALL Mock_BeginDisabled(bool disabled) {
    ++g_mockOvl.disabledDepth;
    if (disabled) g_mockOvl.disabledActive = true;
}
void MHW_OVERLAY_CALL Mock_EndDisabled(void) {
    if (g_mockOvl.disabledDepth > 0) --g_mockOvl.disabledDepth;
    if (g_mockOvl.disabledDepth == 0) g_mockOvl.disabledActive = false;
}
void MHW_OVERLAY_CALL Mock_Text(const char* text) {
    if (text) g_mockOvl.texts.emplace_back(text);
}
void MHW_OVERLAY_CALL Mock_TextColored(MhwOvlCol32, const char* text) {
    if (text) g_mockOvl.texts.emplace_back(text);
}
void MHW_OVERLAY_CALL Mock_TextDisabled(const char* text) {
    if (text) g_mockOvl.texts.emplace_back(text);
}
void MHW_OVERLAY_CALL Mock_StatusPill(const char* label, MhwOvlCol32, MhwOvlCol32, MhwOvlCol32) {
    ++g_mockOvl.statusPillCalls;
    if (label) g_mockOvl.statusPills.emplace_back(label);
}
void MHW_OVERLAY_CALL Mock_ProgressBar(float fraction, MhwOvlVec2, const char* overlayText, MhwOvlCol32 col) {
    ++g_mockOvl.progressBarCalls;
    g_mockOvl.lastProgressFrac = fraction;
    g_mockOvl.lastProgressCol  = col;
    if (overlayText && overlayText[0] != '\0') {
        g_mockOvl.progressOverlays.emplace_back(overlayText);
    }
}
bool MHW_OVERLAY_CALL Mock_Button(const char* label, MhwOvlVec2) {
    if (g_mockOvl.disabledActive || !label) return false;
    return g_mockOvl.clickLabel == label;
}
bool MHW_OVERLAY_CALL Mock_SmallButton(const char* label) {
    if (g_mockOvl.disabledActive || !label) return false;
    return g_mockOvl.clickLabel == label;
}
bool MHW_OVERLAY_CALL Mock_Selectable(const char* label, bool, std::uint32_t, MhwOvlVec2) {
    if (label) g_mockOvl.selectables.emplace_back(label);
    if (g_mockOvl.disabledActive || !label) return false;
    return g_mockOvl.clickLabel == label;
}
bool MHW_OVERLAY_CALL Mock_Checkbox(const char* label, bool* value) {
    if (g_mockOvl.disabledActive || !label || !value) return false;
    g_mockOvl.observedCheckboxes[label] = *value;
    if (g_mockOvl.clickLabel == label) {
        *value = !(*value);
        return true;
    }
    return false;
}
bool MHW_OVERLAY_CALL Mock_SliderFloat(const char* label, float* value, float, float, const char*) {
    if (g_mockOvl.disabledActive || !label || !value) return false;
    if (g_mockOvl.sliderOverride && g_mockOvl.sliderLabel == label) {
        *value = g_mockOvl.sliderValue;
        return true;
    }
    return false;
}
bool MHW_OVERLAY_CALL Mock_SliderInt(const char*, std::int32_t*, std::int32_t, std::int32_t, const char*) { return false; }
bool MHW_OVERLAY_CALL Mock_InputInt(const char*, std::int32_t*, std::int32_t, std::int32_t) { return false; }
bool MHW_OVERLAY_CALL Mock_InputText(const char*, char*, std::size_t, const char*, std::uint32_t) { return false; }
bool MHW_OVERLAY_CALL Mock_Combo(const char*, std::int32_t*, const char* const*, std::int32_t) { return false; }
bool MHW_OVERLAY_CALL Mock_BeginCombo(const char* label, const char* preview) {
    if (preview) g_mockOvl.comboPreviews.emplace_back(preview);
    return (label != nullptr && !g_mockOvl.openComboLabel.empty() && g_mockOvl.openComboLabel == label);
}
void MHW_OVERLAY_CALL Mock_EndCombo(void) {}
bool MHW_OVERLAY_CALL Mock_CollapsingHeader(const char*, std::uint32_t) { return true; }
bool MHW_OVERLAY_CALL Mock_BeginTable(const char*, std::int32_t, std::uint32_t, MhwOvlVec2) { return true; }
void MHW_OVERLAY_CALL Mock_EndTable(void) {}
void MHW_OVERLAY_CALL Mock_TableSetupColumn(const char*, std::uint32_t, float) {}
void MHW_OVERLAY_CALL Mock_TableHeadersRow(void) {}
void MHW_OVERLAY_CALL Mock_TableNextRow(float) {}
bool MHW_OVERLAY_CALL Mock_TableNextColumn(void) { return true; }
void MHW_OVERLAY_CALL Mock_TableSetBgColor(std::uint32_t, MhwOvlCol32, std::int32_t) {}
void MHW_OVERLAY_CALL Mock_PushStyleColor(std::uint32_t, MhwOvlCol32) {}
void MHW_OVERLAY_CALL Mock_PopStyleColor(std::int32_t) {}
bool MHW_OVERLAY_CALL Mock_BeginHudWidget(const char* id, MhwOvlVec2 pos, MhwOvlVec2, float, std::uint32_t) {
    ++g_mockOvl.beginHudCalls;
    if (id) g_mockOvl.hudWidgetIds.emplace_back(id);
    g_mockOvl.hudWidgetPositions.push_back(pos);
    return true;
}
void MHW_OVERLAY_CALL Mock_EndHudWidget(void) {
    ++g_mockOvl.endHudCalls;
}

void MHW_OVERLAY_CALL Mock_AddLine(std::uint32_t, MhwOvlVec2, MhwOvlVec2, MhwOvlCol32, float) { ++g_mockOvl.addLineCalls; }
void MHW_OVERLAY_CALL Mock_AddPolyline(std::uint32_t, const MhwOvlVec2*, std::int32_t, MhwOvlCol32, bool, float) { ++g_mockOvl.addPolylineCalls; }
void MHW_OVERLAY_CALL Mock_AddRect(std::uint32_t, MhwOvlVec2, MhwOvlVec2, MhwOvlCol32, float, float) { ++g_mockOvl.addRectCalls; }
void MHW_OVERLAY_CALL Mock_AddRectFilled(std::uint32_t, MhwOvlVec2, MhwOvlVec2, MhwOvlCol32, float) { ++g_mockOvl.addRectFilledCalls; }
void MHW_OVERLAY_CALL Mock_AddCircle(std::uint32_t, MhwOvlVec2, float, MhwOvlCol32, std::int32_t, float) { ++g_mockOvl.addCircleCalls; }
void MHW_OVERLAY_CALL Mock_AddCircleFilled(std::uint32_t, MhwOvlVec2, float, MhwOvlCol32, std::int32_t) { ++g_mockOvl.addCircleFillCalls; }
void MHW_OVERLAY_CALL Mock_AddConvexPolyFilled(std::uint32_t, const MhwOvlVec2*, std::int32_t, MhwOvlCol32) { ++g_mockOvl.addPolyFilledCalls; }
void MHW_OVERLAY_CALL Mock_AddText(std::uint32_t, MhwOvlVec2, float, MhwOvlCol32, const char* text) {
    ++g_mockOvl.addTextCalls;
    if (text) g_mockOvl.texts.emplace_back(text);
}

bool MHW_OVERLAY_CALL Mock_IsReady(void) { return true; }
void MHW_OVERLAY_CALL Mock_GetDisplayInfo(MhwOverlayDisplayInfo* outInfo) {
    if (!outInfo) return;
    std::memset(outInfo, 0, sizeof(*outInfo));
    outInfo->structSize   = static_cast<std::uint32_t>(sizeof(MhwOverlayDisplayInfo));
    outInfo->width        = 1920U;
    outInfo->height       = 1080U;
    outInfo->clientWidth  = 1920U;
    outInfo->clientHeight = 1080U;
    outInfo->dpiScale     = 1.0f;
    outInfo->uiScale      = 1.0f;
}

void InitMockOverlayApi(MhwOverlayApi& root,
                        MhwOverlayLayerApi& layers,
                        MhwOverlayUiApi& ui,
                        MhwOverlayDrawApi& draw,
                        MhwOverlayTexApi& tex,
                        MhwOverlayInputApi& input) {
    std::memset(&root, 0, sizeof(root));
    std::memset(&layers, 0, sizeof(layers));
    std::memset(&ui, 0, sizeof(ui));
    std::memset(&draw, 0, sizeof(draw));
    std::memset(&tex, 0, sizeof(tex));
    std::memset(&input, 0, sizeof(input));

    layers.structSize      = static_cast<std::uint32_t>(sizeof(MhwOverlayLayerApi));
    layers.RegisterTab     = &Mock_RegisterTab;
    layers.UnregisterTab   = &Mock_UnregisterTab;
    layers.SetActiveTab    = &Mock_SetActiveTab;
    layers.GetActiveTab    = &Mock_GetActiveTab;
    layers.RegisterLayer   = &Mock_RegisterLayer;
    layers.UnregisterLayer = &Mock_UnregisterLayer;
    layers.SetLayerVisible = &Mock_SetLayerVisible;
    layers.IsLayerVisible  = &Mock_IsLayerVisible;
    layers.SetPanelOpen    = &Mock_SetPanelOpen;
    layers.IsPanelOpen     = &Mock_IsPanelOpen;
    layers.SaveConfigNow   = &Mock_SaveConfigNow;
    layers.FocusTabContent = &Mock_FocusTabContent;

    ui.structSize            = static_cast<std::uint32_t>(sizeof(MhwOverlayUiApi));
    ui.GetContentRegionAvail = &Mock_GetContentRegionAvail;
    ui.SameLine              = &Mock_SameLine;
    ui.AlignTextToFramePadding = &Mock_AlignTextToFramePadding;
    ui.CalcTextSize          = &Mock_CalcTextSize;
    ui.Separator             = &Mock_Separator;
    ui.SeparatorText         = &Mock_SeparatorText;
    ui.GetCursorScreenPos    = &Mock_GetCursorScreenPos;
    ui.SetNextItemWidth      = &Mock_SetNextItemWidth;
    ui.PushIdInt             = &Mock_PushIdInt;
    ui.PopId                 = &Mock_PopId;
    ui.BeginDisabled         = &Mock_BeginDisabled;
    ui.EndDisabled           = &Mock_EndDisabled;
    ui.Text                  = &Mock_Text;
    ui.TextColored           = &Mock_TextColored;
    ui.TextDisabled          = &Mock_TextDisabled;
    ui.StatusPill            = &Mock_StatusPill;
    ui.ProgressBar           = &Mock_ProgressBar;
    ui.Button                = &Mock_Button;
    ui.SmallButton           = &Mock_SmallButton;
    ui.Selectable            = &Mock_Selectable;
    ui.Checkbox              = &Mock_Checkbox;
    ui.SliderFloat           = &Mock_SliderFloat;
    ui.SliderInt             = &Mock_SliderInt;
    ui.InputInt              = &Mock_InputInt;
    ui.InputText             = &Mock_InputText;
    ui.Combo                 = &Mock_Combo;
    ui.BeginCombo            = &Mock_BeginCombo;
    ui.EndCombo              = &Mock_EndCombo;
    ui.CollapsingHeader      = &Mock_CollapsingHeader;
    ui.BeginTable            = &Mock_BeginTable;
    ui.EndTable              = &Mock_EndTable;
    ui.TableSetupColumn      = &Mock_TableSetupColumn;
    ui.TableHeadersRow       = &Mock_TableHeadersRow;
    ui.TableNextRow          = &Mock_TableNextRow;
    ui.TableNextColumn       = &Mock_TableNextColumn;
    ui.TableSetBgColor       = &Mock_TableSetBgColor;
    ui.PushStyleColor        = &Mock_PushStyleColor;
    ui.PopStyleColor         = &Mock_PopStyleColor;
    ui.BeginHudWidget        = &Mock_BeginHudWidget;
    ui.EndHudWidget          = &Mock_EndHudWidget;

    draw.structSize          = static_cast<std::uint32_t>(sizeof(MhwOverlayDrawApi));
    draw.AddLine             = &Mock_AddLine;
    draw.AddPolyline         = &Mock_AddPolyline;
    draw.AddRect             = &Mock_AddRect;
    draw.AddRectFilled       = &Mock_AddRectFilled;
    draw.AddCircle           = &Mock_AddCircle;
    draw.AddCircleFilled     = &Mock_AddCircleFilled;
    draw.AddConvexPolyFilled = &Mock_AddConvexPolyFilled;
    draw.AddText             = &Mock_AddText;

    tex.structSize           = static_cast<std::uint32_t>(sizeof(MhwOverlayTexApi));

    input.structSize          = static_cast<std::uint32_t>(sizeof(MhwOverlayInputApi));
    input.RegisterHotkey      = &Mock_RegisterHotkey;
    input.UnregisterHotkey    = &Mock_UnregisterHotkey;
    input.UpdateHotkeyBinding = &Mock_UpdateHotkeyBinding;
    input.HasHotkeyConflict   = &Mock_HasHotkeyConflict;

    root.magic               = MHW_OVERLAY_MAGIC;
    root.abiVersion          = MHW_OVERLAY_API_VERSION;
    root.structSize          = static_cast<std::uint32_t>(sizeof(MhwOverlayApi));
    root.runtimeBuild        = MHW_OVERLAY_RUNTIME_BUILD;
    root.layers              = &layers;
    root.ui                  = &ui;
    root.draw                = &draw;
    root.tex                 = &tex;
    root.input               = &input;
    root.IsReady             = &Mock_IsReady;
    root.GetDisplayInfo      = &Mock_GetDisplayInfo;
}

bool ContainsSubstring(const std::vector<std::string>& vec, const char* needle) {
    for (const auto& s : vec) {
        if (s.find(needle) != std::string::npos) return true;
    }
    return false;
}

bool ContainsHandle(const std::vector<std::uint64_t>& vec, std::uint64_t h) {
    for (const auto x : vec) {
        if (x == h) return true;
    }
    return false;
}

void ResetEmptyRewind(tas::TasShmBody& shm) {
    shm.rewind = tas::TasShmRewindInfo{};
    shm.rewind.ringOldestFrame = tas::kTasRewindSlotEmpty;
    shm.rewind.ringNewestFrame = tas::kTasRewindSlotEmpty;
    for (std::size_t i = 0U; i < tas::kTasRewindSlotCount; ++i) {
        shm.rewind.slotFrames[i] = tas::kTasRewindSlotEmpty;
    }
}

} // namespace

bool Test_OverlayUiIntegrationAndCommandDispatch() {
    std::printf("[Suite 66] Unified 2D Overlay Integration, Studio UI Parity & Hotkeys (`tas_overlay_ui`)\n");
    g_mockOvl = MockOverlayRecorder{};

    // ---- 0. [hotkeys] Parse / Format Round-Trip & INI Persistence ----
    {
        struct HkCase { const char* in; std::uint32_t vk; std::uint32_t mods; bool en; const char* canon; };
        constexpr HkCase kCases[] = {
            { "F6",             tas::hk_vk::kF6,       kMhwOverlayModNone,  true,  "F6"             },
            { "Shift+F5",       tas::hk_vk::kF5,       kMhwOverlayModShift, true,  "Shift+F5"       },
            { "Alt+F6",         tas::hk_vk::kF6,       kMhwOverlayModAlt,   true,  "Alt+F6"         },
            { "Alt+F8",         tas::hk_vk::kF8,       kMhwOverlayModAlt,   true,  "Alt+F8"         },
            { "PageDown",       tas::hk_vk::kPageDown, kMhwOverlayModNone,  true,  "PageDown"       },
            { "Shift+PageDown", tas::hk_vk::kPageDown, kMhwOverlayModShift, true,  "Shift+PageDown" },
            { "PageUp",         tas::hk_vk::kPageUp,   kMhwOverlayModNone,  true,  "PageUp"         },
            { "Pause",          tas::hk_vk::kPause,    kMhwOverlayModNone,  true,  "Pause"          },
            { "Ctrl+Numpad5",   tas::hk_vk::kNumpad0+5,kMhwOverlayModCtrl,  true,  "Ctrl+Numpad5"   },
            { "None",           0U,                    kMhwOverlayModNone,  false, "None"           },
            { "",               0U,                    kMhwOverlayModNone,  false, "None"           },
        };
        for (const auto& tc : kCases) {
            std::uint32_t vk = 0U, mods = 0U;
            bool en = false;
            EXPECT(tas::ParseHotkeyString(tc.in, vk, mods, en), "ParseHotkeyString failed for '%s'", tc.in);
            EXPECT(vk == tc.vk && mods == tc.mods && en == tc.en,
                   "ParseHotkeyString mismatch for '%s' (got vk=0x%X mods=%u en=%d)", tc.in, vk, mods, en ? 1 : 0);
            char fmtBuf[64]{};
            tas::FormatHotkeyString(vk, mods, en, fmtBuf, sizeof(fmtBuf));
            EXPECT(std::strcmp(fmtBuf, tc.canon) == 0,
                   "FormatHotkeyString mismatch for '%s' (got '%s', expected '%s')", tc.in, fmtBuf, tc.canon);
        }

        // INI Save & Reload round-trip on TasEngine
        tas::TasEngine& engIni = tas::TasEngine::Instance();
        engIni.Shutdown();
        const std::string tmpDir = "build\\test_overlay_hk_tmp";
        ::CreateDirectoryA("build", nullptr);
        ::CreateDirectoryA(tmpDir.c_str(), nullptr);
        ::DeleteFileA((tmpDir + "\\mhw_tas.ini").c_str());
        engIni.SetTasDirectoryForTest(tmpDir);

        tas::TasHotkeyConfig custom = tas::MakeDefaultHotkeyConfig();
        custom.bindings[static_cast<std::size_t>(tas::TasHotkeyAction::PausePanel)].vkCode    = tas::hk_vk::kNumpad0 + 7U;
        custom.bindings[static_cast<std::size_t>(tas::TasHotkeyAction::PausePanel)].modifiers = kMhwOverlayModCtrl;
        custom.bindings[static_cast<std::size_t>(tas::TasHotkeyAction::PausePanel)].enabled   = 1U;
        custom.bindings[static_cast<std::size_t>(tas::TasHotkeyAction::RestartF0)].enabled    = 0U;
        custom.rewindStepF  = 120U;
        custom.rewindSmallF = 15U;
        EXPECT(engIni.SetHotkeyConfig(custom, /*persistIni=*/true), "SetHotkeyConfig(persistIni=true) failed");

        // Clobber in-memory config with defaults, then reload from INI
        EXPECT(engIni.SetHotkeyConfig(tas::MakeDefaultHotkeyConfig(), /*persistIni=*/false), "Reset in-mem hotkeys failed");
        engIni.LoadConfigIniForTest();
        const tas::TasHotkeyConfig loaded = engIni.GetHotkeyConfig();
        EXPECT(loaded.bindings[static_cast<std::size_t>(tas::TasHotkeyAction::PausePanel)].vkCode == tas::hk_vk::kNumpad0 + 7U &&
               loaded.bindings[static_cast<std::size_t>(tas::TasHotkeyAction::PausePanel)].modifiers == kMhwOverlayModCtrl &&
               loaded.bindings[static_cast<std::size_t>(tas::TasHotkeyAction::PausePanel)].enabled == 1U,
               "INI round-trip failed for custom PausePanel hotkey");
        EXPECT(loaded.bindings[static_cast<std::size_t>(tas::TasHotkeyAction::RestartF0)].enabled == 0U,
               "INI round-trip failed for disabled RestartF0 (None) hotkey");
        EXPECT(loaded.rewindStepF == 120U && loaded.rewindSmallF == 15U,
               "INI round-trip failed for hotkey_rewind_step_f / hotkey_rewind_small_f");

        // Restore defaults for main test
        EXPECT(engIni.SetHotkeyConfig(tas::MakeDefaultHotkeyConfig(), /*persistIni=*/false), "Restore default hotkeys failed");
        ::DeleteFileA((tmpDir + "\\mhw_tas.ini").c_str());
    }

    MhwOverlayApi      api{};
    MhwOverlayLayerApi layers{};
    MhwOverlayUiApi    ui{};
    MhwOverlayDrawApi  draw{};
    MhwOverlayTexApi   tex{};
    MhwOverlayInputApi input{};
    InitMockOverlayApi(api, layers, ui, draw, tex, input);

    tas::TasEngine& eng = tas::TasEngine::Instance();
    eng.Shutdown();
    (void)eng.DrainPendingCmdsForTest();

    // 1. Null / Invalid API resilience (mhw_overlay.dll absent)
    tas::TasOverlayUi& ovl = eng.OverlayUi();
    ovl.Init(&eng, nullptr, 0U);
    EXPECT(!ovl.IsAttached(), "Overlay must remain unattached when mhw_overlay.dll is absent");
    EXPECT(!ovl.AttachApiForTest(nullptr), "AttachApiForTest(nullptr) must return false cleanly");

    MhwOverlayApi badApi = api;
    badApi.magic = 0xDEADBEEFU;
    EXPECT(!ovl.AttachApiForTest(&badApi), "AttachApiForTest with invalid magic must fail cleanly");

    for (std::uint32_t t = 0U; t < 130U; ++t) {
        ovl.OnMainThreadTick();
    }
    EXPECT(!ovl.IsAttached(), "Retry ticks without mhw_overlay.dll must remain cleanly unattached");

    ovl.InvokeTabDrawForTest(nullptr);
    ovl.InvokeFrameHudForTest(nullptr);
    ovl.InvokeCombatHpHudForTest(nullptr);
    ovl.InvokeMonsterActHudForTest(nullptr);
    ovl.InvokeInputViewerHudForTest(nullptr);

    // 2. Valid mock MhwOverlayApi registration: 1 Tab + 4 HUD layers + 12 Hotkeys
    EXPECT(ovl.AttachApiForTest(&api), "AttachApiForTest with valid mock API should succeed");
    EXPECT(ovl.IsAttached(), "Overlay should report IsAttached() == true");
    EXPECT(g_mockOvl.regTabCalls == 1U && g_mockOvl.regTabId == "tas.main" &&
           g_mockOvl.regTabOwner == "TAS" && g_mockOvl.regTabLabel == "TAS" && g_mockOvl.regTabOrder == 10,
           "Unexpected RegisterTab metadata");
    EXPECT(g_mockOvl.regLayerCalls == 4U && g_mockOvl.layers.size() == 4U,
           "Expected exactly 4 RegisterLayer calls, got %u", g_mockOvl.regLayerCalls);
    EXPECT(g_mockOvl.regHotkeyCalls == tas::kTasHotkeyCount && g_mockOvl.hotkeys.size() == tas::kTasHotkeyCount,
           "Expected exactly 12 RegisterHotkey calls, got %u", g_mockOvl.regHotkeyCalls);

    const std::uint32_t wantHkFlags = kMhwOverlayHotkeyFlagIgnoreWhenTyping | kMhwOverlayHotkeyFlagConsumeKey;
    for (std::size_t i = 0U; i < tas::kTasHotkeyCount; ++i) {
        const tas::TasHotkeySpec& sp = tas::GetTasHotkeySpec(i);
        const MockHotkeyRecord* rec = g_mockOvl.FindHotkeyById(sp.overlayId);
        EXPECT(rec != nullptr, "Missing registered hotkey '%s'", sp.overlayId);
        EXPECT(rec->ownerMod == "TAS" && rec->flags == wantHkFlags &&
               rec->vkCode == sp.defaultVk && rec->modifiers == sp.defaultMods &&
               rec->onTrigger != nullptr,
               "Hotkey '%s' registration mismatch", sp.overlayId);
        EXPECT(rec->displayName.rfind("TAS:", 0U) != 0U && !rec->displayName.empty(),
               "Hotkey '%s' displayName '%s' must not carry redundant 'TAS:' prefix",
               sp.overlayId, rec->displayName.c_str());
    }
    EXPECT(g_mockOvl.FindHotkeyById("tas.hk.pause_panel")->displayName == "Pause & Open Panel" &&
           g_mockOvl.FindHotkeyById("tas.hk.ff_toggle")->displayName == "Fast-Forward Toggle",
           "Expected clean hotkey display names without 'TAS: ' prefix");

    const std::uint32_t defaultOnFlags =
        kMhwOverlayLayerFlagVisibleByDefault | kMhwOverlayLayerFlagHideInCleanShot | kMhwOverlayLayerFlagAllowOpacity;
    const std::uint32_t defaultOffFlags =
        kMhwOverlayLayerFlagHideInCleanShot | kMhwOverlayLayerFlagAllowOpacity;

    const MockLayerRecord* lFrame   = g_mockOvl.FindLayerById("tas.hud.frame");
    const MockLayerRecord* lCombat  = g_mockOvl.FindLayerById("tas.hud.combat_hp");
    const MockLayerRecord* lMonAct  = g_mockOvl.FindLayerById("tas.hud.monster_act");
    const MockLayerRecord* lInput   = g_mockOvl.FindLayerById("tas.hud.input_viewer");
    EXPECT(lFrame != nullptr && lCombat != nullptr && lMonAct != nullptr && lInput != nullptr,
           "All 4 TAS HUD layers must be registered by exact IDs");
    EXPECT(lFrame->flags == defaultOnFlags && lFrame->visible &&
           lCombat->flags == defaultOnFlags && lCombat->visible &&
           lMonAct->flags == defaultOffFlags && !lMonAct->visible &&
           lInput->flags == defaultOffFlags && !lInput->visible,
           "Default layer visibility flags mismatch");

    MhwOverlayFrameCtx fctx{};
    fctx.structSize   = static_cast<std::uint32_t>(sizeof(MhwOverlayFrameCtx));
    fctx.api          = &api;
    fctx.layerOpacity = 0.9f;
    Mock_GetDisplayInfo(&fctx.display);

    auto invokeLayer = [&](const MockLayerRecord* rec) {
        fctx.layer = rec->handle;
        rec->onRender(&fctx, rec->userData);
    };

    // 3a. Hub/Title idle -> 0 vertices
    {
        tas::TasShmBody hubShm{};
        hubShm.mode     = static_cast<std::uint8_t>(tas::EngineMode::Idle);
        hubShm.flags    = tas::kShmFlagHasTelemetry;
        hubShm.biqStage = 1U;
        hubShm.telemetry.hasPlayer = 1U;
        ResetEmptyRewind(hubShm);
        tas::TasPadChannel emptyPad{};
        eng.PublishOverlaySnapshotForTest(hubShm, emptyPad, false);

        g_mockOvl.ResetFrameCounters();
        invokeLayer(lFrame);
        invokeLayer(lCombat);
        invokeLayer(lMonAct);
        EXPECT(g_mockOvl.beginHudCalls == 0U && g_mockOvl.endHudCalls == 0U && g_mockOvl.texts.empty(),
               "Hub/Title idle state must emit 0 vertices");
    }

    // 3b. Live quest hunting without active tape -> single-line F <questFrame>
    {
        tas::TasShmBody liveShm{};
        liveShm.mode = static_cast<std::uint8_t>(tas::EngineMode::Idle);
        liveShm.flags = tas::kShmFlagHasTelemetry;
        liveShm.telemetry.hasPlayer = 1U;
        liveShm.telemetry.hasQuestTimer = 1U;
        liveShm.telemetry.questElapsedTicks = 1842;
        ResetEmptyRewind(liveShm);
        tas::TasPadChannel emptyPad{};
        eng.PublishOverlaySnapshotForTest(liveShm, emptyPad, false);

        g_mockOvl.ResetFrameCounters();
        invokeLayer(lFrame);
        EXPECT(g_mockOvl.beginHudCalls == 1U && ContainsSubstring(g_mockOvl.texts, "F 1842"),
               "Live quest hunting should display `F 1842`");
    }

    // 3c. Rich active TAS + Fatalis telemetry snapshot
    tas::TasShmBody shm{};
    shm.mode           = static_cast<std::uint8_t>(tas::EngineMode::Playing);
    shm.flags          = tas::kShmFlagHasTelemetry | tas::kShmFlagRewindReady |
                         tas::kShmFlagAutoSkipCg | tas::kShmFlagBiqConnected |
                         tas::kShmFlagHasDivergence;
    shm.curFrame       = 420U;
    shm.totalFrames    = 1000U;
    shm.slowFactor     = 1U;
    shm.ffMode         = static_cast<std::uint8_t>(tas::TasFfMode::RenderSkip);
    shm.ffPreviewMs    = 100U;
    shm.ffMtPacked     = tas::PackShmFfMt(1U, 1U, 4U);
    shm.targetFps      = 60.0f;
    shm.liveSimFps     = 60.0f;
    shm.biqStage       = 2U;
    shm.simTickCounter = 420ULL;
    shm.installedHookMask = 0x7FFFFFFFU;
    shm.masterSeed     = 0x123456789ABCDEF0ULL;
    std::snprintf(shm.tapeName, sizeof(shm.tapeName), "fatalis_ta");
    std::snprintf(shm.sweetspotMode, sizeof(shm.sweetspotMode), "vanilla");
    std::snprintf(shm.critMode, sizeof(shm.critMode), "vanilla");
    std::snprintf(shm.critRate, sizeof(shm.critRate), "auto");
    shm.rewind.status          = static_cast<std::uint8_t>(tas::TasRewindStatus::Ready);
    shm.rewind.bootPresent     = 1U;
    shm.rewind.enabled         = 1U;
    shm.rewind.ringOldestFrame = 120U;
    shm.rewind.ringNewestFrame = 420U;
    shm.rewind.usedMb          = 240U;
    shm.rewind.budgetMb        = 1024U;
    shm.rewind.keyframeIntervalF = 60U;
    for (std::size_t i = 0U; i < tas::kTasRewindSlotCount; ++i) shm.rewind.slotFrames[i] = tas::kTasRewindSlotEmpty;
    shm.rewind.slotFrames[0] = 180U;
    shm.rewind.slotFrames[2] = 360U;

    shm.latch.armed           = 1U;
    shm.latch.hasStick        = 1U;
    shm.latch.lx              = -0.50f;
    shm.latch.ly              = 0.25f;
    shm.latch.pulsePadButtons = tas::kPadBitB;

    shm.telemetry.hasPlayer         = 1U;
    shm.telemetry.hasMonster        = 1U;
    shm.telemetry.hasFatalis        = 1U;
    shm.telemetry.hasGsWeapon       = 1U;
    shm.telemetry.hasCamera         = 1U;
    shm.telemetry.hasHeadBone       = 1U;
    shm.telemetry.hasQuestTimer     = 1U;
    shm.telemetry.questElapsedTicks = 420;
    shm.telemetry.questElapsedSec   = 7.0;
    shm.telemetry.plActSet          = 0;
    shm.telemetry.plActId           = 42;
    shm.telemetry.plActTime         = 12.5f;
    shm.telemetry.plCurHp           = 200.0f;
    shm.telemetry.plMaxHp           = 200.0f;
    shm.telemetry.plCurStamina      = 135.0f;
    shm.telemetry.plMaxStamina      = 150.0f;
    shm.telemetry.frostcraftGauge   = 85.0f;
    shm.telemetry.frostcraftTier    = 3;
    shm.telemetry.gsChargeLevel     = 3;
    shm.telemetry.gsChargeType      = 2;
    shm.telemetry.gsChargeTimer     = 1.25f;
    shm.telemetry.gsOverchargeTime  = 1.50f;
    shm.telemetry.plSharpness       = 350;
    shm.telemetry.camPitch          = -10.0f;
    shm.telemetry.camYaw            = 45.0f;
    shm.telemetry.cancelOpen        = 1U;
    shm.telemetry.cancelExecMask    = tas::kCancelMaskChargeY | tas::kCancelMaskTackleB;
    shm.telemetry.cancelBufMask     = tas::kCancelMaskRollA;
    shm.telemetry.emMonsterId       = 101U;
    shm.telemetry.emActSet          = 0;
    shm.telemetry.emActId           = 101;
    shm.telemetry.emActTime         = 8.0f;
    shm.telemetry.emCurHp           = 54000.0f;
    shm.telemetry.emMaxHp           = 66000.0f;
    shm.telemetry.emPhase           = 0;
    shm.telemetry.emP1ToP2HpPct     = 78.0f;
    shm.telemetry.emHeadBreakCount  = 1;
    shm.telemetry.emHeadBreakCurHp  = 8200.0f;
    shm.telemetry.emHeadBreakMaxHp  = 13500.0f;
    shm.telemetry.emHeadFlinchCurHp = 1200.0f;
    shm.telemetry.emHeadFlinchMaxHp = 2250.0f;
    shm.telemetry.emHeadPos[2]      = 450.0f;
    shm.telemetry.distToHeadXZ      = 450.0f;
    shm.telemetry.distToHead3D      = 460.0f;
    shm.telemetry.headYawOffsetRad  = 0.2618f;
    shm.telemetry.emHeadTenderized  = 1U;
    shm.telemetry.emPartBreakCount  = 1U;
    shm.telemetry.emPartsBreak[0].breakId    = 0;
    shm.telemetry.emPartsBreak[0].groupIdx   = 0;
    shm.telemetry.emPartsBreak[0].curHp      = 8200.0f;
    shm.telemetry.emPartsBreak[0].maxHp      = 13500.0f;
    shm.telemetry.emPartsBreak[0].breakCount = 1U;
    shm.telemetry.emPartsBreak[0].maxBreaks  = 2U;
    shm.telemetry.emPartsBreak[0].enabled    = 1U;
    shm.telemetry.emPartFlinchCount = 1U;
    shm.telemetry.emPartsFlinch[0].curHp        = 1200.0f;
    shm.telemetry.emPartsFlinch[0].maxHp        = 2250.0f;
    shm.telemetry.emPartsFlinch[0].flinchCount  = 2;
    shm.telemetry.emPartsFlinch[0].tenderized   = 1U;
    shm.telemetry.emPartsFlinch[0].tenderRemSec = 85.0f;
    shm.telemetry.emPartsFlinch[0].enabled      = 1U;

    shm.firstDivergence.diverged = true;
    shm.firstDivergence.frame    = 418U;
    shm.firstDivergence.cause    = tas::TasDesyncCause::InputOrCamera;
    shm.firstDivergence.diffMask = tas::kFpDiffPlPos;
    std::snprintf(shm.firstDivergence.message, sizeof(shm.firstDivergence.message), "plPos drift");

    tas::TasOverlayExtraStatePod extra{};
    extra.tapeQuestId      = 66845U;
    extra.tapeRerecords    = 12U;
    extra.undoDepth        = 2U;
    extra.redoDepth        = 1U;
    extra.joinBlockEnabled = 1U;
    extra.hotkeys          = tas::MakeDefaultHotkeyConfig();

    tas::TasPadChannel livePad{};
    livePad.on = tas::kPadBitA | tas::kPadBitRT | tas::kPadBitDU;
    livePad.lx = 0.60f;
    livePad.ly = 0.80f;
    livePad.rt = 1.0f;

    eng.PublishOverlaySnapshotForTest(shm, livePad, false, &extra);

    // Populate Studio extended snapshot for Frames/RNG/Play tests
    {
        tas::TasOverlayStudioSnap st{};
        st.tapeEditGen      = 7ULL;
        st.windowStartFrame = 414U;
        st.tapeListLoaded   = true;
        st.biqSetsLoaded    = true;
        for (std::uint32_t f = 414U; f < 435U; ++f) {
            tas::TasOverlayFrameRow r{};
            r.frame       = f;
            r.inGreenzone = (f <= 420U) ? 1U : 0U;
            r.isDesync    = (f == 418U) ? 1U : 0U;
            if (f == 420U) {
                r.hasMarker = 1U;
                std::snprintf(r.markerName, sizeof(r.markerName), "p1_cone");
                r.raw.pad[0].on = tas::kPadBitY;
            }
            st.frameWindow.push_back(r);
        }
        tas::TasOverlayMarkerRow mk{};
        mk.frame = 420U;
        std::snprintf(mk.name, sizeof(mk.name), "p1_cone");
        st.markers.push_back(mk);

        tas::TasOverlayTapeRow tr{};
        std::snprintf(tr.name, sizeof(tr.name), "fatalis_alt");
        tr.totalFrames = 900U;
        tr.rerecords   = 5U;
        tr.hasEndEmHp  = 1U;
        tr.endEmHp     = 12000.0f;
        tr.headBreakCount = 2;
        st.tapes.push_back(tr);

        tas::TasOverlayTapeRow trAuto{};
        std::snprintf(trAuto.name, sizeof(trAuto.name), "auto/run_03");
        trAuto.totalFrames = 950U;
        trAuto.rerecords   = 1U;
        trAuto.isAuto      = 1U;
        st.tapes.push_back(trAuto);

        tas::TasOverlayBackupRow bk{};
        std::snprintf(bk.stem, sizeof(bk.stem), "fatalis_ta_20261205_010203");
        std::snprintf(bk.displayTime, sizeof(bk.displayTime), "2026-12-05 01:02:03");
        bk.totalFrames = 995U;
        bk.hasFp = 1U;
        st.backups.push_back(bk);

        tas::TasIpcBiqSetEntry bs{};
        bs.id = 3;
        std::snprintf(bs.name, sizeof(bs.name), "Fatalis GS");
        st.biqSets.push_back(bs);

        st.fpRecentCount = 1U;
        st.recentFps[0].frame       = 420U;
        st.recentFps[0].emCurHp     = 54000.0f;
        st.recentFps[0].stateHash32 = 0xCAFEBABEU;

        eng.PublishOverlayStudioSnapshotForTest(std::move(st));
    }

    // Verify 4 HUD layers + CleanScreenshot gating
    {
        g_mockOvl.ResetFrameCounters();
        invokeLayer(lFrame);
        EXPECT(g_mockOvl.beginHudCalls == 1U && ContainsSubstring(g_mockOvl.statusPills, "PLAY") &&
               g_mockOvl.addPolyFilledCalls >= 2U, "Frame & Rewind HUD mismatch");

        g_mockOvl.ResetFrameCounters();
        invokeLayer(lCombat);
        EXPECT(g_mockOvl.beginHudCalls == 1U && ContainsSubstring(g_mockOvl.texts, "HP 54000 / 66000"),
               "Monster HP & Gauge HUD mismatch");

        g_mockOvl.ResetFrameCounters();
        invokeLayer(lMonAct);
        EXPECT(g_mockOvl.beginHudCalls == 1U && ContainsSubstring(g_mockOvl.texts, "EM 0:101(8.0)"),
               "Monster Action HUD mismatch");

        g_mockOvl.ResetFrameCounters();
        invokeLayer(lInput);
        EXPECT(g_mockOvl.addCircleCalls >= 6U && g_mockOvl.addRectFilledCalls >= 10U,
               "Input Viewer HUD mismatch");

        fctx.display.cleanScreenshotMode = 1U;
        g_mockOvl.ResetFrameCounters();
        invokeLayer(lFrame); invokeLayer(lCombat); invokeLayer(lMonAct); invokeLayer(lInput);
        EXPECT(g_mockOvl.beginHudCalls == 0U && g_mockOvl.addRectFilledCalls == 0U,
               "CleanScreenshot must suppress all 4 HUD layers");
        fctx.display.cleanScreenshotMode = 0U;
    }

    // ---- 4. ALL 12 Hotkey Triggers Verification ----
    {
        // 4a. F6 (PausePanel) when playing & panel closed -> Pause + SetActiveTab + SetPanelOpen(true) + FocusTabContent()
        g_mockOvl.panelOpen = false;
        g_mockOvl.activeTab = MHW_OVERLAY_INVALID_HANDLE;
        g_mockOvl.setActiveTabCalls = 0U;
        g_mockOvl.setPanelOpenCalls = 0U;
        g_mockOvl.focusTabContentCalls = 0U;

        ovl.InvokeHotkeyForTest(tas::TasHotkeyAction::PausePanel);
        auto cmds = eng.DrainPendingCmdsForTest();
        EXPECT(cmds.size() == 1U && cmds[0].kind == tas::TasPendingCmdKind::Pause,
               "F6 PausePanel (from playing/closed) must enqueue Pause");
        EXPECT(g_mockOvl.setActiveTabCalls == 1U && g_mockOvl.activeTab == g_mockOvl.issuedTabHandle,
               "F6 PausePanel must call SetActiveTab(tasTab)");
        EXPECT(g_mockOvl.setPanelOpenCalls == 1U && g_mockOvl.panelOpen == true,
               "F6 PausePanel must call SetPanelOpen(true)");
        EXPECT(g_mockOvl.focusTabContentCalls == 1U,
               "F6 PausePanel must call FocusTabContent()");

        // 4b. F6 (PausePanel) when ALREADY paused AND TAS panel open -> Resume + SetPanelOpen(false)
        tas::TasShmBody pausedShm = shm;
        pausedShm.mode = static_cast<std::uint8_t>(tas::EngineMode::Paused);
        eng.PublishOverlaySnapshotForTest(pausedShm, livePad, false, &extra);
        ovl.InvokeHotkeyForTest(tas::TasHotkeyAction::PausePanel);
        cmds = eng.DrainPendingCmdsForTest();
        EXPECT(cmds.size() == 1U && cmds[0].kind == tas::TasPendingCmdKind::Resume,
               "F6 PausePanel (when paused+open) must toggle back to Resume");
        EXPECT(g_mockOvl.panelOpen == false, "F6 PausePanel toggle back must close panel");

        // 4c. Pause key (PauseToggle) -> Resume when paused, Pause when playing (no panel toggle)
        const std::uint32_t prevOpenCalls = g_mockOvl.setPanelOpenCalls;
        ovl.InvokeHotkeyForTest(tas::TasHotkeyAction::PauseToggle);
        cmds = eng.DrainPendingCmdsForTest();
        EXPECT(cmds.size() == 1U && cmds[0].kind == tas::TasPendingCmdKind::Resume &&
               g_mockOvl.setPanelOpenCalls == prevOpenCalls,
               "Pause key (when paused) must enqueue Resume without touching panel");

        eng.PublishOverlaySnapshotForTest(shm, livePad, false, &extra);
        ovl.InvokeHotkeyForTest(tas::TasHotkeyAction::PauseToggle);
        cmds = eng.DrainPendingCmdsForTest();
        EXPECT(cmds.size() == 1U && cmds[0].kind == tas::TasPendingCmdKind::Pause,
               "Pause key (when playing) must enqueue Pause");

        // 4d. F7 (FfToggle) -> ON then OFF
        ovl.InvokeHotkeyForTest(tas::TasHotkeyAction::FfToggle);
        cmds = eng.DrainPendingCmdsForTest();
        EXPECT(cmds.size() == 1U && cmds[0].kind == tas::TasPendingCmdKind::SetTurbo && cmds[0].argBool,
               "F7 FfToggle (when off) must enable turbo");
        tas::TasShmBody ffShm = shm;
        ffShm.flags |= tas::kShmFlagTurbo;
        eng.PublishOverlaySnapshotForTest(ffShm, livePad, false, &extra);
        ovl.InvokeHotkeyForTest(tas::TasHotkeyAction::FfToggle);
        cmds = eng.DrainPendingCmdsForTest();
        EXPECT(cmds.size() == 1U && cmds[0].kind == tas::TasPendingCmdKind::SetTurbo && !cmds[0].argBool,
               "F7 FfToggle (when on) must disable turbo");
        eng.PublishOverlaySnapshotForTest(shm, livePad, false, &extra);

        // 4e. F8 (-60F) & Shift+F8 (-10F) & PageUp (-1F)
        ovl.InvokeHotkeyForTest(tas::TasHotkeyAction::RewindBack);
        cmds = eng.DrainPendingCmdsForTest();
        EXPECT(cmds.size() == 1U && cmds[0].kind == tas::TasPendingCmdKind::RewindTo && cmds[0].argU32 == 360U,
               "F8 RewindBack (-60F from 420) must target F360");
        ovl.InvokeHotkeyForTest(tas::TasHotkeyAction::RewindSmall);
        cmds = eng.DrainPendingCmdsForTest();
        EXPECT(cmds.size() == 1U && cmds[0].kind == tas::TasPendingCmdKind::RewindTo && cmds[0].argU32 == 410U,
               "Shift+F8 RewindSmall (-10F from 420) must target F410");
        ovl.InvokeHotkeyForTest(tas::TasHotkeyAction::StepBack1F);
        cmds = eng.DrainPendingCmdsForTest();
        EXPECT(cmds.size() == 1U && cmds[0].kind == tas::TasPendingCmdKind::RewindTo && cmds[0].argU32 == 419U,
               "PageUp StepBack1F (-1F from 420) must target F419");

        // 4f. PageDown (+1F) & Shift+PageDown (+5F)
        ovl.InvokeHotkeyForTest(tas::TasHotkeyAction::Step1F);
        cmds = eng.DrainPendingCmdsForTest();
        EXPECT(cmds.size() == 1U && cmds[0].kind == tas::TasPendingCmdKind::Step && cmds[0].argU32 == 1U,
               "PageDown Step1F must dispatch Step(1)");
        ovl.InvokeHotkeyForTest(tas::TasHotkeyAction::Step5F);
        cmds = eng.DrainPendingCmdsForTest();
        EXPECT(cmds.size() == 1U && cmds[0].kind == tas::TasPendingCmdKind::Step && cmds[0].argU32 == 5U,
               "Shift+PageDown Step5F must dispatch Step(5)");

        // 4g. F5 (Load S1) & Shift+F5 (Save S1)
        ovl.InvokeHotkeyForTest(tas::TasHotkeyAction::LoadS1);
        cmds = eng.DrainPendingCmdsForTest();
        EXPECT(cmds.size() == 1U && cmds[0].kind == tas::TasPendingCmdKind::LoadStateSlot && cmds[0].argU32 == 0U,
               "F5 LoadS1 must dispatch LoadStateSlot(0)");
        ovl.InvokeHotkeyForTest(tas::TasHotkeyAction::SaveS1);
        cmds = eng.DrainPendingCmdsForTest();
        EXPECT(cmds.size() == 1U && cmds[0].kind == tas::TasPendingCmdKind::SaveStateSlot &&
               cmds[0].argU32 == 0U && cmds[0].argStr == "S1",
               "Shift+F5 SaveS1 must dispatch SaveStateSlot(0, 'S1')");

        // 4h. Alt+F6 (TakeOver) & Alt+F8 (Restart F0)
        g_mockOvl.panelOpen = true;
        const std::uint32_t prevToOpenCalls = g_mockOvl.setPanelOpenCalls;
        ovl.InvokeHotkeyForTest(tas::TasHotkeyAction::TakeOver);
        cmds = eng.DrainPendingCmdsForTest();
        EXPECT(cmds.size() == 1U && cmds[0].kind == tas::TasPendingCmdKind::TakeOverRecord && !cmds[0].argBool,
               "Alt+F6 TakeOver must dispatch live TakeOverRecord");
        EXPECT(g_mockOvl.setPanelOpenCalls == prevToOpenCalls + 1U && g_mockOvl.panelOpen == false,
               "Alt+F6 TakeOver while panel is open must call SetPanelOpen(false)");
        ovl.InvokeHotkeyForTest(tas::TasHotkeyAction::RestartF0);
        cmds = eng.DrainPendingCmdsForTest();
        EXPECT(cmds.size() == 1U && cmds[0].kind == tas::TasPendingCmdKind::Restart &&
               cmds[0].postAction == tas::PostRestartAction::Pause,
               "Alt+F8 RestartF0 must dispatch Restart(Pause)");
    }

    // ---- 5. All 6 Studio Sub-Views Render & Command Dispatch ----
    MhwOverlayTabCtx tctx{};
    tctx.structSize = static_cast<std::uint32_t>(sizeof(MhwOverlayTabCtx));
    tctx.api        = &api;
    tctx.tab        = g_mockOvl.issuedTabHandle;
    Mock_GetDisplayInfo(&tctx.display);

    auto clickAndDrain = [&](const char* label) -> std::vector<tas::TasPendingCmd> {
        g_mockOvl.ResetFrameCounters();
        g_mockOvl.clickLabel = label ? label : "";
        g_mockOvl.openComboLabel.clear();
        g_mockOvl.sliderOverride = false;
        g_mockOvl.regTabFn(&tctx, g_mockOvl.regTabUserData);
        return eng.DrainPendingCmdsForTest();
    };

    // 5.0 Independent auto-request of RefreshTapeList even when biqSetsLoaded == true
    {
        tas::TasOverlayStudioSnap savedStudio = ovl.CopyStudioSnapshot();
        tas::TasOverlayStudioSnap partial = savedStudio;
        partial.biqSetsLoaded  = true;
        partial.tapeListLoaded = false;
        eng.PublishOverlayStudioSnapshotForTest(std::move(partial));
        ovl.ResetAutoRequestsForTest();

        auto cAuto = clickAndDrain("");
        EXPECT(cAuto.size() == 1U && cAuto[0].kind == tas::TasPendingCmdKind::RefreshTapeList,
               "Opening TAS tab with biqSetsLoaded=true & tapeListLoaded=false must still auto-request RefreshTapeList");

        // Second draw while still loading must NOT spam duplicate RefreshTapeList
        auto cAuto2 = clickAndDrain("");
        EXPECT(cAuto2.empty(), "Auto-request of RefreshTapeList must fire only once per session");

        // Restore full studio snapshot for remaining sub-view tests
        eng.PublishOverlayStudioSnapshotForTest(std::move(savedStudio));
    }

    // 5a. Sub-View 1: Play (including first-class Tape Picker Combo)
    {
        (void)clickAndDrain("Play##tas_sv_play");
        EXPECT(ovl.ActiveSubView() == tas::TasOverlaySubView::Play, "Failed switching to Play sub-view");

        // Tape Picker: verify count readout + combo items + 1-click LoadTape dispatch
        {
            g_mockOvl.ResetFrameCounters();
            g_mockOvl.openComboLabel = "Tape##tas_tape_picker";
            g_mockOvl.clickLabel     = "fatalis_alt  (900F | HP 12000)##tas_tp_pick_0";
            g_mockOvl.sliderOverride = false;
            g_mockOvl.regTabFn(&tctx, g_mockOvl.regTabUserData);
            auto cPick = eng.DrainPendingCmdsForTest();
            EXPECT(ContainsSubstring(g_mockOvl.texts, "Tapes (2)"),
                   "Play Tape Picker must display matching tape count 'Tapes (2)'");
            EXPECT(ContainsSubstring(g_mockOvl.selectables, "fatalis_alt  (900F | HP 12000)##tas_tp_pick_0") &&
                   ContainsSubstring(g_mockOvl.selectables, "auto/run_03  (950F)##tas_tp_pick_1"),
                   "Play Tape Picker Combo must list formatted manual and auto tapes");
            EXPECT(cPick.size() == 1U && cPick[0].kind == tas::TasPendingCmdKind::LoadTape &&
                   cPick[0].argStr == "fatalis_alt",
                   "Selecting a tape in Play Tape Picker must immediately dispatch LoadTape");
        }

        // Tape Picker filter buttons & Refresh button
        {
            auto cAutoFlt = clickAndDrain("Auto##tas_play_tp_auto");
            EXPECT(cAutoFlt.empty(), "Play Tape Picker Auto filter should not enqueue engine cmd");
            g_mockOvl.ResetFrameCounters();
            g_mockOvl.openComboLabel = "Tape##tas_tape_picker";
            g_mockOvl.clickLabel.clear();
            g_mockOvl.regTabFn(&tctx, g_mockOvl.regTabUserData);
            (void)eng.DrainPendingCmdsForTest();
            EXPECT(ContainsSubstring(g_mockOvl.texts, "Tapes (1)") &&
                   g_mockOvl.selectables.size() == 1U &&
                   ContainsSubstring(g_mockOvl.selectables, "auto/run_03  (950F)##tas_tp_pick_1"),
                   "Play Tape Picker Auto filter must show only auto tapes");
            (void)clickAndDrain("All##tas_play_tp_all");

            auto cPlayRef = clickAndDrain("Refresh##tas_play_tp_ref");
            EXPECT(cPlayRef.size() == 1U && cPlayRef[0].kind == tas::TasPendingCmdKind::RefreshTapeList,
                   "Play Tape Picker Refresh button must dispatch RefreshTapeList");
        }

        // Tape Picker while recording active -> must NOT dispatch LoadTape, must show warning note
        {
            tas::TasShmBody recShm = shm;
            recShm.mode = static_cast<std::uint8_t>(tas::EngineMode::Recording);
            eng.PublishOverlaySnapshotForTest(recShm, livePad, false, &extra);

            g_mockOvl.ResetFrameCounters();
            g_mockOvl.openComboLabel = "Tape##tas_tape_picker";
            g_mockOvl.clickLabel     = "fatalis_alt  (900F | HP 12000)##tas_tp_pick_0";
            g_mockOvl.regTabFn(&tctx, g_mockOvl.regTabUserData);
            auto cRecPick = eng.DrainPendingCmdsForTest();
            EXPECT(cRecPick.empty(), "Selecting a tape while recording must NOT dispatch LoadTape");
            EXPECT(ContainsSubstring(g_mockOvl.texts, "Recording active"),
                   "Selecting a tape while recording must show recording warning note");

            // Restore Playing snapshot
            eng.PublishOverlaySnapshotForTest(shm, livePad, false, &extra);
        }

        // Save button must dispatch SaveTape followed by RefreshTapeList
        {
            auto cSave = clickAndDrain("Save##tas_tape_save");
            EXPECT(cSave.size() == 2U &&
                   cSave[0].kind == tas::TasPendingCmdKind::SaveTape &&
                   cSave[1].kind == tas::TasPendingCmdKind::RefreshTapeList,
                   "Play: Save must dispatch SaveTape + RefreshTapeList");
        }

        auto cPause = clickAndDrain("Pause##tas_pause_resume");
        EXPECT(cPause.size() == 1U && cPause[0].kind == tas::TasPendingCmdKind::Pause, "Play: Pause failed");
        auto cStep10 = clickAndDrain("+10F##tas_step10");
        EXPECT(cStep10.size() == 1U && cStep10[0].kind == tas::TasPendingCmdKind::Step && cStep10[0].argU32 == 10U, "Play: +10F failed");
        auto cRw1 = clickAndDrain("-1F##tas_rw1");
        EXPECT(cRw1.size() == 1U && cRw1[0].kind == tas::TasPendingCmdKind::RewindTo && cRw1[0].argU32 == 419U, "Play: -1F failed");

        g_mockOvl.panelOpen = true;
        const std::uint32_t prevTakeOverCalls = g_mockOvl.setPanelOpenCalls;
        auto cTakeOver = clickAndDrain("TakeOver##tas_takeover");
        EXPECT(cTakeOver.size() == 1U && cTakeOver[0].kind == tas::TasPendingCmdKind::TakeOverRecord && !cTakeOver[0].argBool,
               "Play: TakeOver failed");
        EXPECT(g_mockOvl.setPanelOpenCalls == prevTakeOverCalls + 1U && g_mockOvl.panelOpen == false,
               "Play: TakeOver (live) must call SetPanelOpen(false)");

        g_mockOvl.panelOpen = true;
        const std::uint32_t prevSpliceCalls = g_mockOvl.setPanelOpenCalls;
        auto cSplice = clickAndDrain("Splice [P]##tas_splice_p");
        EXPECT(cSplice.size() == 1U && cSplice[0].kind == tas::TasPendingCmdKind::TakeOverRecord && cSplice[0].argBool,
               "Play: Splice [P] failed");
        EXPECT(g_mockOvl.setPanelOpenCalls == prevSpliceCalls && g_mockOvl.panelOpen == true,
               "Play: Splice [P] (paused) must NOT close the panel");
        auto cPlayR = clickAndDrain("Play -r##tas_play_r");
        EXPECT(cPlayR.size() == 1U && cPlayR[0].kind == tas::TasPendingCmdKind::Restart && cPlayR[0].postAction == tas::PostRestartAction::Play, "Play: Play -r failed");
        auto cAbort = clickAndDrain("Abort Rec##tas_abort_rec");
        EXPECT(cAbort.size() == 1U && cAbort[0].kind == tas::TasPendingCmdKind::AbortRecord, "Play: Abort Rec failed");
        auto cVer = clickAndDrain("Verify10##tas_verify10");
        EXPECT(cVer.size() == 1U && cVer[0].kind == tas::TasPendingCmdKind::Verify10, "Play: Verify10 failed");
        auto cLoad0 = clickAndDrain("Load##tas_load_s0");
        EXPECT(cLoad0.size() == 1U && cLoad0[0].kind == tas::TasPendingCmdKind::LoadStateSlot && cLoad0[0].argU32 == 0U, "Play: Load S1 failed");
        auto cLoad1 = clickAndDrain("Load##tas_load_s1");
        EXPECT(cLoad1.empty(), "Play: Empty slot S2 Load must be disabled");
        auto cSlow16 = clickAndDrain("1/16##tas_slow16");
        EXPECT(cSlow16.size() == 1U && cSlow16[0].kind == tas::TasPendingCmdKind::SetSlowMo && cSlow16[0].argU32 == 16U, "Play: Slow-Mo 1/16 failed");
        auto cBiqRef = clickAndDrain("Refresh BIQ##tas_biq_refresh");
        EXPECT(cBiqRef.size() == 1U && cBiqRef[0].kind == tas::TasPendingCmdKind::RefreshBiqSets, "Play: Refresh BIQ failed");
        auto cBiqBind = clickAndDrain("Bind to Tape##tas_biq_bind");
        EXPECT(cBiqBind.size() == 1U && cBiqBind[0].kind == tas::TasPendingCmdKind::SetTapeBiqMeta, "Play: Bind to Tape failed");
    }

    // 5b. Sub-View 2: Step (Condition-Gated Step + Full 16-Button/Hotbar/Stick/Cam Latch)
    {
        (void)clickAndDrain("Step##tas_sv_step");
        EXPECT(ovl.ActiveSubView() == tas::TasOverlaySubView::Step, "Failed switching to Step sub-view");

        auto cSu = clickAndDrain("Run StepUntil##tas_cs_run");
        EXPECT(cSu.size() == 1U && cSu[0].kind == tas::TasPendingCmdKind::StepUntil &&
               cSu[0].condSpec.kind == tas::TasCondStepKind::GsChargeLevel && cSu[0].condSpec.param == 3U,
               "Step: Run StepUntil failed");
        auto cHoldY = clickAndDrain("H##tas_lh_y");
        EXPECT(cHoldY.size() == 1U && cHoldY[0].kind == tas::TasPendingCmdKind::SetLatch &&
               cHoldY[0].argU32 == tas::kUiLatchUpdateHold && (cHoldY[0].latchPod.holdPadButtons & tas::kPadBitY) != 0U,
               "Step: Hold Y latch failed");
        auto cPulseA = clickAndDrain("P##tas_lp_a");
        EXPECT(cPulseA.size() == 1U && cPulseA[0].kind == tas::TasPendingCmdKind::SetLatch &&
               cPulseA[0].argU32 == tas::kUiLatchUpdatePulse && (cPulseA[0].latchPod.pulsePadButtons & tas::kPadBitA) != 0U,
               "Step: Pulse A latch failed");
        auto cHb = clickAndDrain("F1##tas_hb_f1");
        EXPECT(cHb.size() == 1U && cHb[0].kind == tas::TasPendingCmdKind::SetLatch &&
               cHb[0].argU32 == tas::kUiLatchUpdateHotbar && (cHb[0].latchPod.pulseHotbar & tas::kHotbarBitF1) != 0U,
               "Step: Hotbar F1 latch failed");
        auto cCamLive = clickAndDrain("From Live##tas_latch_cam_live");
        EXPECT(cCamLive.size() == 1U && cCamLive[0].kind == tas::TasPendingCmdKind::SetLatch &&
               cCamLive[0].argU32 == tas::kUiLatchUpdateCam && cCamLive[0].latchPod.hasCam == 1U,
               "Step: Cam From Live latch failed");
        auto cAimLatch = clickAndDrain("Aim Head -> Latch##tas_latch_cam_aim");
        EXPECT(cAimLatch.size() == 1U && cAimLatch[0].kind == tas::TasPendingCmdKind::EditAimHead && cAimLatch[0].argBool2,
               "Step: Aim Head -> Latch failed");
        auto cClr = clickAndDrain("Clear Latch##tas_latch_clear");
        EXPECT(cClr.size() == 1U && cClr[0].kind == tas::TasPendingCmdKind::ClearLatch, "Step: Clear Latch failed");
    }

    // 5c. Sub-View 3: Frames (Mini Piano-Roll + Single-Frame Edit + Undo/Redo + Markers)
    {
        (void)clickAndDrain("Frames##tas_sv_frames");
        EXPECT(ovl.ActiveSubView() == tas::TasOverlaySubView::Frames, "Failed switching to Frames sub-view");

        g_mockOvl.panelOpen = true;
        const std::uint32_t prevFrSpliceCalls = g_mockOvl.setPanelOpenCalls;
        auto cFrSplice = clickAndDrain("Splice->Sel##tas_fr_splice");
        EXPECT(cFrSplice.size() == 1U && cFrSplice[0].kind == tas::TasPendingCmdKind::RewindTo &&
               cFrSplice[0].argU32 == 420U && cFrSplice[0].argBool == true,
               "Frames: Splice->Sel failed");
        EXPECT(g_mockOvl.setPanelOpenCalls == prevFrSpliceCalls && g_mockOvl.panelOpen == true,
               "Frames: Splice->Sel (paused [REC]) must NOT close the panel");

        auto cIns = clickAndDrain("Ins +1##tas_fr_ins1");
        EXPECT(cIns.size() == 1U && cIns[0].kind == tas::TasPendingCmdKind::EditInsertFrames && cIns[0].argU32 == 420U && cIns[0].argU32_2 == 1U,
               "Frames: Ins +1 failed");
        auto cDel = clickAndDrain("Del##tas_fr_del");
        EXPECT(cDel.size() == 1U && cDel[0].kind == tas::TasPendingCmdKind::EditDeleteFrames && cDel[0].argU32 == 420U,
               "Frames: Del failed");
        auto cTrunc = clickAndDrain("Trunc##tas_fr_trunc");
        EXPECT(cTrunc.size() == 1U && cTrunc[0].kind == tas::TasPendingCmdKind::EditTruncateFrames && cTrunc[0].argU32 == 421U,
               "Frames: Trunc failed");
        auto cApply = clickAndDrain("Apply Frame##tas_fr_apply");
        EXPECT(cApply.size() == 1U && cApply[0].kind == tas::TasPendingCmdKind::EditSetFrame && cApply[0].argU32 == 420U,
               "Frames: Apply Frame failed");
        auto cUndo = clickAndDrain("Undo (2)##tas_fr_undo");
        EXPECT(cUndo.size() == 1U && cUndo[0].kind == tas::TasPendingCmdKind::UndoEdit, "Frames: Undo failed");
        auto cRedo = clickAndDrain("Redo (1)##tas_fr_redo");
        EXPECT(cRedo.size() == 1U && cRedo[0].kind == tas::TasPendingCmdKind::RedoEdit, "Frames: Redo failed");
        auto cSetMk = clickAndDrain("Set Mk##tas_mk_set");
        EXPECT(cSetMk.size() == 1U && cSetMk[0].kind == tas::TasPendingCmdKind::SetMarker, "Frames: Set Mk failed");
        auto cFfMk = clickAndDrain("FF##tas_mk_ff_0");
        EXPECT(cFfMk.size() == 1U && cFfMk[0].kind == tas::TasPendingCmdKind::FfToMarker && cFfMk[0].argStr == "p1_cone",
               "Frames: FF To Marker failed");
        auto cDelMk = clickAndDrain("X##tas_mk_del_0");
        EXPECT(cDelMk.size() == 1U && cDelMk[0].kind == tas::TasPendingCmdKind::DeleteMarker && cDelMk[0].argStr == "p1_cone",
               "Frames: Delete Marker failed");
    }

    // 5d. Sub-View 4: RNG (Sweetspot + MIRA + FP/Desync + Tapes + Backups)
    {
        (void)clickAndDrain("RNG##tas_sv_rng");
        EXPECT(ovl.ActiveSubView() == tas::TasOverlaySubView::Rng, "Failed switching to RNG sub-view");

        auto cSw = clickAndDrain("1.03x Always##tas_sw_always");
        EXPECT(cSw.size() == 1U && cSw[0].kind == tas::TasPendingCmdKind::SetSweetspot && cSw[0].argStr == "always",
               "RNG: SetSweetspot always failed");
        auto cApplyRng = clickAndDrain("Apply Tape [rng] -> Game##tas_rng_apply_tape");
        EXPECT(cApplyRng.size() == 1U && cApplyRng[0].kind == tas::TasPendingCmdKind::ApplyTapeRng,
               "RNG: ApplyTapeRng failed");
        auto cMira = clickAndDrain("THK Off##tas_mira_thk_off");
        EXPECT(cMira.size() == 1U && cMira[0].kind == tas::TasPendingCmdKind::ExecMiraCmd && cMira[0].argStr == "thk off",
               "RNG: ExecMiraCmd failed");
        auto cReb = clickAndDrain("Rebaseline .fp##tas_fp_rebaseline");
        EXPECT(cReb.size() == 1U && cReb[0].kind == tas::TasPendingCmdKind::RebaselineFp,
               "RNG: RebaselineFp failed");
        auto cRefTp = clickAndDrain("Refresh##tas_tp_refresh");
        EXPECT(cRefTp.size() == 1U && cRefTp[0].kind == tas::TasPendingCmdKind::RefreshTapeList,
               "RNG: RefreshTapeList failed");
        auto cRenArm = clickAndDrain("Ren##tas_tp_ren_1");
        EXPECT(cRenArm.empty(), "RNG: Clicking Ren row button must arm inline rename bar without dispatching yet");
        auto cRenOk = clickAndDrain("OK##tas_tp_ren_ok");
        EXPECT(cRenOk.size() == 2U &&
               cRenOk[0].kind == tas::TasPendingCmdKind::RenameTape &&
               cRenOk[0].argStr == "auto/run_03" &&
               cRenOk[0].argStr2 == "run_03" &&
               cRenOk[1].kind == tas::TasPendingCmdKind::RefreshTapeList,
               "RNG: Confirming RenameTape on auto/run_03 must strip auto/ prefix and dispatch RenameTape + RefreshTapeList");
        auto cDel1 = clickAndDrain("Del##tas_tp_del_0");
        EXPECT(cDel1.empty(), "RNG: First Del click must arm confirmation without deleting");
        auto cDel2 = clickAndDrain("Sure?##tas_tp_del_0");
        EXPECT(cDel2.size() == 2U &&
               cDel2[0].kind == tas::TasPendingCmdKind::DeleteTape &&
               cDel2[0].argStr == "fatalis_alt" &&
               cDel2[1].kind == tas::TasPendingCmdKind::RefreshTapeList,
               "RNG: Confirmed DeleteTape must dispatch DeleteTape + RefreshTapeList");
        auto cRestBk = clickAndDrain("Restore##tas_bk_rest_0");
        EXPECT(cRestBk.size() == 2U &&
               cRestBk[0].kind == tas::TasPendingCmdKind::RestoreBackup &&
               cRestBk[0].argStr == "fatalis_ta_20261205_010203" &&
               cRestBk[1].kind == tas::TasPendingCmdKind::RefreshTapeList,
               "RNG: RestoreBackup must dispatch RestoreBackup + RefreshTapeList");
    }

    // 5e. Sub-View 5: Info (Full Studio Telemetry)
    {
        (void)clickAndDrain("Info##tas_sv_info");
        EXPECT(ovl.ActiveSubView() == tas::TasOverlaySubView::Info, "Failed switching to Info sub-view");
        auto cNone = clickAndDrain("");
        EXPECT(cNone.empty(), "Info view should not enqueue commands");
        EXPECT(ContainsSubstring(g_mockOvl.texts, "Cancel: CHG/Y TCKL/B"), "Info missing granular Cancel badges");
        EXPECT(ContainsSubstring(g_mockOvl.texts, "PreBuf: ROLL/A"), "Info missing granular PreBuf badges");
        EXPECT(ContainsSubstring(g_mockOvl.texts, "Fatalis P1"), "Info missing Fatalis Phase/Nova readout");
        EXPECT(ContainsSubstring(g_mockOvl.progressOverlays, "P1 Brk 1/2"), "Info missing Breakable Parts bar");
        EXPECT(ContainsSubstring(g_mockOvl.progressOverlays, "P1 Fl#2"), "Info missing Flinch & Wound Parts bar");
    }

    // 5f. Sub-View 6: Config (Engine Settings, HUD Layer Sync, Hotkeys Table + Conflict Badge)
    {
        (void)clickAndDrain("Config##tas_sv_config");
        EXPECT(ovl.ActiveSubView() == tas::TasOverlaySubView::Config, "Failed switching to Config sub-view");

        // Mark PausePanel hotkey as conflicted and verify [!] badge appears
        MockHotkeyRecord* hkPp = g_mockOvl.FindHotkeyById("tas.hk.pause_panel");
        EXPECT(hkPp != nullptr, "PausePanel hotkey record missing");
        hkPp->conflict = true;

        auto cBase = clickAndDrain("");
        EXPECT(cBase.empty(), "Config render without clicks should enqueue 0 commands");
        EXPECT(ContainsSubstring(g_mockOvl.texts, "[!] F6"), "Config hotkey table must show [!] conflict badge");
        EXPECT(g_mockOvl.observedCheckboxes["Frame & Rewind##tas_hud_frame_cb"] == true &&
               g_mockOvl.observedCheckboxes["Monster HP & Gauge##tas_hud_combat_cb"] == true &&
               g_mockOvl.observedCheckboxes["Monster Action##tas_hud_mon_act_cb"] == false &&
               g_mockOvl.observedCheckboxes["Input Viewer##tas_hud_input_cb"] == false,
               "Config HUD checkboxes must reflect mhw_overlay layer visibility");

        // Single-source-of-truth HUD visibility sync
        const std::uint32_t prevSaves = g_mockOvl.saveConfigCalls;
        auto cHud = clickAndDrain("Monster Action##tas_hud_mon_act_cb");
        EXPECT(cHud.empty() && Mock_IsLayerVisible(lMonAct->handle) == true &&
               g_mockOvl.saveConfigCalls == prevSaves + 1U,
               "Config HUD checkbox toggle must update mhw_overlay directly and SaveConfigNow");

        // Engine settings dispatch (presets + custom FPS slider & +/- step buttons)
        auto cFps = clickAndDrain("120##tas_fps_120");
        EXPECT(cFps.size() == 1U && cFps[0].kind == tas::TasPendingCmdKind::SetTargetFps &&
               std::fabs(cFps[0].argF32 - 120.0f) < 1e-3f, "Config: SetTargetFps(120) failed");
        auto cFps180 = clickAndDrain("180##tas_fps_180");
        EXPECT(cFps180.size() == 1U && cFps180[0].kind == tas::TasPendingCmdKind::SetTargetFps &&
               std::fabs(cFps180[0].argF32 - 180.0f) < 1e-3f, "Config: SetTargetFps(180) failed");
        auto cFpsP5 = clickAndDrain("+5##tas_fps_p5");
        EXPECT(cFpsP5.size() == 1U && cFpsP5[0].kind == tas::TasPendingCmdKind::SetTargetFps &&
               std::fabs(cFpsP5[0].argF32 - 65.0f) < 1e-3f, "Config: SetTargetFps(+5 -> 65) failed");
        g_mockOvl.ResetFrameCounters();
        g_mockOvl.clickLabel.clear();
        g_mockOvl.openComboLabel.clear();
        g_mockOvl.sliderOverride = true;
        g_mockOvl.sliderLabel    = "##tas_fps_slider";
        g_mockOvl.sliderValue    = 195.0f;
        g_mockOvl.regTabFn(&tctx, g_mockOvl.regTabUserData);
        g_mockOvl.sliderOverride = false;
        auto cFpsCustom          = eng.DrainPendingCmdsForTest();
        EXPECT(cFpsCustom.size() == 1U && cFpsCustom[0].kind == tas::TasPendingCmdKind::SetTargetFps &&
               std::fabs(cFpsCustom[0].argF32 - 195.0f) < 1e-3f, "Config: Custom FPS slider (195) failed");
        auto cAr = clickAndDrain("Auto-Record (Solo)##tas_cfg_autorec");
        EXPECT(cAr.size() == 1U && cAr[0].kind == tas::TasPendingCmdKind::SetAutoRec && cAr[0].argBool,
               "Config: SetAutoRec failed");
        auto cPe = clickAndDrain("End Quest##tas_pe_end");
        EXPECT(cPe.size() == 1U && cPe[0].kind == tas::TasPendingCmdKind::SetPlayEndMode && cPe[0].argU32 == 1U,
               "Config: SetPlayEndMode(EndQuest=1) failed");
        auto cCg = clickAndDrain("Auto-Skip Quest CG##tas_cfg_autoskip");
        EXPECT(cCg.size() == 1U && cCg[0].kind == tas::TasPendingCmdKind::SetAutoSkipCg && !cCg[0].argBool,
               "Config: SetAutoSkipCg failed");
        auto cCgDly = clickAndDrain("25T##tas_cgd_25");
        EXPECT(cCgDly.size() == 1U && cCgDly[0].kind == tas::TasPendingCmdKind::SetAutoSkipCgDelay &&
               cCgDly[0].argU32 == 25U,
               "Config: SetAutoSkipCgDelay(25) failed");
        auto cMt = clickAndDrain("On##tas_mt1x_on");
        EXPECT(cMt.size() == 1U && cMt[0].kind == tas::TasPendingCmdKind::SetFfMt1x && cMt[0].argU32 == 2U,
               "Config: SetFfMt1x(On) failed");
        auto cRwClr = clickAndDrain("Clear Rewind Ring##tas_rw_clear");
        EXPECT(cRwClr.size() == 1U && cRwClr[0].kind == tas::TasPendingCmdKind::RewindClear,
               "Config: RewindClear failed");

        // Toggle hotkey #0 OFF -> dynamically calls UpdateHotkeyBinding(h, 0, 0) + enqueues UpdateHotkeys
        const std::uint32_t prevUpd = g_mockOvl.updateHotkeyCalls;
        auto cHkOff = clickAndDrain("##tas_hk_en_0");
        EXPECT(g_mockOvl.updateHotkeyCalls == prevUpd + 1U && hkPp->vkCode == 0U && hkPp->modifiers == 0U,
               "Disabling hotkey in Config must call UpdateHotkeyBinding(handle, 0, 0)");
        EXPECT(cHkOff.size() == 1U && cHkOff[0].kind == tas::TasPendingCmdKind::UpdateHotkeys &&
               cHkOff[0].hotkeyCfg.bindings[0].enabled == 0U,
               "Disabling hotkey in Config must enqueue UpdateHotkeys");
    }

    // ---- 6. Clean Idempotent Unregister of Tab + 4 Layers + 12 Hotkeys on Shutdown ----
    const MhwOverlayLayerHandle hFrame  = lFrame->handle;
    const MhwOverlayLayerHandle hCombat = lCombat->handle;
    const MhwOverlayLayerHandle hMonAct = lMonAct->handle;
    const MhwOverlayLayerHandle hInput  = lInput->handle;

    ovl.Shutdown(/*waitForCallbacks=*/true);
    EXPECT(!ovl.IsAttached(), "IsAttached() must be false after Shutdown");
    EXPECT(g_mockOvl.unregTabCalls == 1U && g_mockOvl.unregTabHandle == g_mockOvl.issuedTabHandle,
           "Expected exactly 1 UnregisterTab with issued handle");
    EXPECT(g_mockOvl.unregLayerCalls == 4U &&
           ContainsHandle(g_mockOvl.unregLayerHandles, hFrame) &&
           ContainsHandle(g_mockOvl.unregLayerHandles, hCombat) &&
           ContainsHandle(g_mockOvl.unregLayerHandles, hMonAct) &&
           ContainsHandle(g_mockOvl.unregLayerHandles, hInput),
           "Expected all 4 registered layers to be unregistered cleanly on Shutdown");
    EXPECT(g_mockOvl.unregHotkeyCalls == tas::kTasHotkeyCount &&
           g_mockOvl.unregHotkeyHandles.size() == tas::kTasHotkeyCount,
           "Expected all 12 registered hotkeys to be unregistered cleanly on Shutdown, got %u",
           g_mockOvl.unregHotkeyCalls);

    // Second Shutdown must NOT double-unregister
    ovl.Shutdown(/*waitForCallbacks=*/true);
    EXPECT(g_mockOvl.unregTabCalls == 1U && g_mockOvl.unregLayerCalls == 4U &&
           g_mockOvl.unregHotkeyCalls == tas::kTasHotkeyCount,
           "Second Shutdown must be idempotent (zero double-unregister)");

    std::printf("  [PASS] 6-sub-view Studio UI, 12 configurable hotkeys, 4 HUD layers, INI round-trip & command dispatch verified.\n");
    return true;
}
