// ============================================================================
//  MHW:I 15.23 Standalone TAS — Unified 2D Overlay Integration (`mhw_overlay.dll`)
//  - Core lifecycle, 12 configurable hotkeys, snapshot pub/sub, always-visible
//    Studio-parity TAS tab header + 6-sub-view switcher, and 4 HUD layers.
// ============================================================================
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "tas_overlay_ui.h"
#include "tas_engine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace tas {
namespace {

constexpr float kRadToDeg = 57.2957795f;

inline float ClampF(float v, float lo, float hi) noexcept {
    if (!std::isfinite(v)) return lo;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

inline MhwOvlCol32 ScaleColAlpha(MhwOvlCol32 col, float opacity) noexcept {
    const float op = ClampF(opacity, 0.0f, 1.0f);
    const std::uint32_t a = (col >> 24U) & 0xFFU;
    const std::uint32_t scaledA = static_cast<std::uint32_t>(
        ClampF(static_cast<float>(a) * op + 0.5f, 0.0f, 255.0f));
    return (col & 0x00FFFFFFU) | (scaledA << 24U);
}

struct ModeVisual {
    const char* label;
    MhwOvlCol32 fill;
    MhwOvlCol32 border;
    MhwOvlCol32 text;
};

ModeVisual ClassifyModeVisual(const TasOverlaySnapshot& snap, bool verbosePaused) noexcept {
    const auto m = static_cast<EngineMode>(snap.mode);
    const bool isTurbo    = (snap.flags & kShmFlagTurbo) != 0U;
    const bool pausedRec  = (snap.flags & kShmFlagPausedFromRec) != 0U;
    const bool pausedPlay = (snap.flags & kShmFlagPausedFromPlay) != 0U;
    const bool spliced    = (snap.splicedRecording != 0U);

    if (m == EngineMode::Recording) {
        if (spliced) {
            return { "TAKEOVER", MHW_OVL_COL32(185, 76, 22, 225), MHW_OVL_COL32(255, 154, 68, 255), MHW_OVL_COL32(255, 250, 240, 255) };
        }
        return { "REC", MHW_OVL_COL32(185, 34, 48, 225), MHW_OVL_COL32(255, 96, 108, 255), MHW_OVL_COL32(255, 245, 245, 255) };
    }
    if (m == EngineMode::Playing) {
        if (isTurbo) {
            return { verbosePaused ? "[TURBO]" : "PLAY FF", MHW_OVL_COL32(22, 118, 168, 225), MHW_OVL_COL32(92, 212, 255, 255), MHW_OVL_COL32(242, 252, 255, 255) };
        }
        return { "PLAY", MHW_OVL_COL32(26, 132, 86, 225), MHW_OVL_COL32(82, 232, 158, 255), MHW_OVL_COL32(240, 255, 246, 255) };
    }
    if (m == EngineMode::Paused) {
        if (pausedRec) {
            return { verbosePaused ? "PAUSED [REC]" : (spliced ? "TAKEOVER" : "PAUSE"),
                     MHW_OVL_COL32(175, 92, 24, 225), MHW_OVL_COL32(255, 178, 76, 255), MHW_OVL_COL32(255, 250, 238, 255) };
        }
        if (verbosePaused && pausedPlay) {
            return { "PAUSED [PLAY]", MHW_OVL_COL32(168, 120, 22, 225), MHW_OVL_COL32(255, 206, 74, 255), MHW_OVL_COL32(255, 252, 238, 255) };
        }
        return { "PAUSE", MHW_OVL_COL32(168, 120, 22, 225), MHW_OVL_COL32(255, 206, 74, 255), MHW_OVL_COL32(255, 252, 238, 255) };
    }
    if (m == EngineMode::Restarting) {
        return { "RESTART", MHW_OVL_COL32(42, 92, 172, 225), MHW_OVL_COL32(112, 182, 255, 255), MHW_OVL_COL32(240, 248, 255, 255) };
    }
    if (m == EngineMode::Verify10) {
        return { "VERIFY", MHW_OVL_COL32(96, 62, 172, 225), MHW_OVL_COL32(178, 134, 255, 255), MHW_OVL_COL32(248, 242, 255, 255) };
    }
    return { "IDLE", MHW_OVL_COL32(56, 64, 78, 210), MHW_OVL_COL32(124, 138, 160, 220), MHW_OVL_COL32(224, 230, 238, 255) };
}

ModeVisual ClassifyRewindHealthVisual(const TasOverlaySnapshot& snap) noexcept {
    const bool ready = (snap.flags & kShmFlagRewindReady) != 0U;
    if (snap.rewind.failCount > 0U) {
        return { "RW WARN", MHW_OVL_COL32(178, 42, 42, 220), MHW_OVL_COL32(255, 108, 108, 255), MHW_OVL_COL32(255, 244, 244, 255) };
    }
    if (snap.rewind.isD3D12 != 0U) {
        return { "DX12:RERUN", MHW_OVL_COL32(146, 98, 26, 215), MHW_OVL_COL32(236, 176, 72, 240), MHW_OVL_COL32(255, 248, 232, 255) };
    }
    if (snap.rewind.bootPresent == 0U) {
        return { "NO BOOT", MHW_OVL_COL32(68, 72, 82, 200), MHW_OVL_COL32(132, 140, 154, 210), MHW_OVL_COL32(210, 215, 224, 255) };
    }
    if (snap.rewind.enabled == 0U) {
        return { "RW OFF", MHW_OVL_COL32(62, 68, 78, 200), MHW_OVL_COL32(126, 134, 148, 210), MHW_OVL_COL32(205, 210, 220, 255) };
    }
    if (ready) {
        return { "0-ULP", MHW_OVL_COL32(24, 126, 78, 225), MHW_OVL_COL32(78, 230, 150, 255), MHW_OVL_COL32(240, 255, 246, 255) };
    }
    return { "RW INIT", MHW_OVL_COL32(48, 86, 146, 215), MHW_OVL_COL32(114, 174, 245, 235), MHW_OVL_COL32(235, 245, 255, 255) };
}

bool HasAnyPopulatedSlot(const TasOverlaySnapshot& snap) noexcept {
    for (std::size_t i = 0U; i < kTasRewindSlotCount; ++i) {
        if (snap.rewind.slotFrames[i] != kTasRewindSlotEmpty) {
            return true;
        }
    }
    return false;
}

void DrawDiamond(const MhwOverlayDrawApi* draw,
                 std::uint32_t target,
                 MhwOvlVec2 center,
                 float halfR,
                 MhwOvlCol32 fillCol,
                 MhwOvlCol32 outlineCol) noexcept {
    if (!draw) return;
    const MhwOvlVec2 pts[4] = {
        { center.x,         center.y - halfR },
        { center.x + halfR, center.y         },
        { center.x,         center.y + halfR },
        { center.x - halfR, center.y         }
    };
    if (draw->AddConvexPolyFilled) {
        draw->AddConvexPolyFilled(target, pts, 4, fillCol);
    } else if (draw->AddTriangleFilled) {
        draw->AddTriangleFilled(target, pts[0], pts[1], pts[2], fillCol);
        draw->AddTriangleFilled(target, pts[0], pts[2], pts[3], fillCol);
    }
    if (draw->AddPolyline) {
        draw->AddPolyline(target, pts, 4, outlineCol, true, 1.25f);
    }
}

void DrawStickWidget(const MhwOverlayDrawApi* draw,
                     std::uint32_t target,
                     MhwOvlVec2 center,
                     float radius,
                     float liveX,
                     float liveY,
                     bool l3Down,
                     bool latchArmed,
                     float latchX,
                     float latchY,
                     const char* label,
                     float scale,
                     float opacity) noexcept {
    if (!draw) return;
    const MhwOvlCol32 bgCol      = ScaleColAlpha(MHW_OVL_COL32(18, 22, 30, 200), opacity);
    const MhwOvlCol32 ringCol    = ScaleColAlpha(l3Down ? MHW_OVL_COL32(95, 225, 255, 245) : MHW_OVL_COL32(120, 136, 162, 200), opacity);
    const MhwOvlCol32 crossCol   = ScaleColAlpha(MHW_OVL_COL32(80, 92, 114, 150), opacity);
    const MhwOvlCol32 liveDotCol = ScaleColAlpha(MHW_OVL_COL32(90, 232, 255, 255), opacity);
    const MhwOvlCol32 liveLineCol= ScaleColAlpha(MHW_OVL_COL32(76, 196, 235, 190), opacity);
    const MhwOvlCol32 latchCol   = ScaleColAlpha(MHW_OVL_COL32(255, 208, 64, 255), opacity);
    const MhwOvlCol32 labelCol   = ScaleColAlpha(MHW_OVL_COL32(185, 198, 218, 225), opacity);

    if (draw->AddCircleFilled) {
        draw->AddCircleFilled(target, center, radius, bgCol, 24);
    }
    if (draw->AddLine) {
        draw->AddLine(target, { center.x - radius + 2.0f, center.y }, { center.x + radius - 2.0f, center.y }, crossCol, 1.0f);
        draw->AddLine(target, { center.x, center.y - radius + 2.0f }, { center.x, center.y + radius - 2.0f }, crossCol, 1.0f);
    }
    if (draw->AddCircle) {
        draw->AddCircle(target, center, radius, ringCol, 24, l3Down ? 2.0f : 1.25f);
    }

    const float clampedLx = ClampF(liveX, -1.0f, 1.0f);
    const float clampedLy = ClampF(liveY, -1.0f, 1.0f);
    const float maxR = radius - 3.0f * scale;
    const MhwOvlVec2 livePos = {
        center.x + clampedLx * maxR,
        center.y - clampedLy * maxR // Gamepad +Y is Up, screen +Y is Down
    };
    if (draw->AddLine && (std::fabs(clampedLx) > 0.05f || std::fabs(clampedLy) > 0.05f)) {
        draw->AddLine(target, center, livePos, liveLineCol, 1.5f * scale);
    }
    if (draw->AddCircleFilled) {
        draw->AddCircleFilled(target, livePos, 3.6f * scale, liveDotCol, 12);
    }

    if (latchArmed && draw->AddCircle) {
        const float cx = ClampF(latchX, -1.0f, 1.0f);
        const float cy = ClampF(latchY, -1.0f, 1.0f);
        const MhwOvlVec2 latchPos = {
            center.x + cx * maxR,
            center.y - cy * maxR
        };
        draw->AddCircle(target, latchPos, 4.8f * scale, latchCol, 16, 1.75f * scale);
    }

    if (draw->AddText && label) {
        draw->AddText(target, { center.x - 3.5f * scale, center.y + radius + 1.5f * scale }, 11.0f * scale, labelCol, label);
    }
}

void DrawFaceBtn(const MhwOverlayDrawApi* draw,
                 std::uint32_t target,
                 MhwOvlVec2 center,
                 float radius,
                 bool liveDown,
                 bool latched,
                 MhwOvlCol32 accentCol,
                 const char* letter,
                 float scale,
                 float opacity) noexcept {
    if (!draw) return;
    const MhwOvlCol32 offFill  = ScaleColAlpha(MHW_OVL_COL32(28, 34, 44, 200), opacity);
    const MhwOvlCol32 onFill   = ScaleColAlpha(accentCol, opacity);
    const MhwOvlCol32 borderC  = ScaleColAlpha(latched ? MHW_OVL_COL32(255, 210, 68, 255)
                                                       : (liveDown ? MHW_OVL_COL32(255, 255, 255, 245) : MHW_OVL_COL32(115, 128, 150, 195)), opacity);
    const MhwOvlCol32 txtCol   = ScaleColAlpha(liveDown ? MHW_OVL_COL32(14, 18, 24, 255) : MHW_OVL_COL32(215, 224, 236, 230), opacity);

    if (draw->AddCircleFilled) {
        draw->AddCircleFilled(target, center, radius, liveDown ? onFill : offFill, 16);
    }
    if (draw->AddCircle) {
        draw->AddCircle(target, center, radius, borderC, 16, latched ? 2.0f : 1.25f);
    }
    if (draw->AddText && letter) {
        draw->AddText(target, { center.x - 3.6f * scale, center.y - 5.8f * scale }, 11.0f * scale, txtCol, letter);
    }
}

void DrawPadPill(const MhwOverlayDrawApi* draw,
                 std::uint32_t target,
                 MhwOvlVec2 pMin,
                 MhwOvlVec2 pMax,
                 bool liveDown,
                 bool latched,
                 float analogFill01,
                 const char* label,
                 float scale,
                 float opacity) noexcept {
    if (!draw) return;
    const MhwOvlCol32 bgCol    = ScaleColAlpha(MHW_OVL_COL32(26, 32, 42, 205), opacity);
    const MhwOvlCol32 fillCol  = ScaleColAlpha(MHW_OVL_COL32(66, 188, 245, 220), opacity);
    const MhwOvlCol32 bdrCol   = ScaleColAlpha(latched ? MHW_OVL_COL32(255, 210, 68, 255)
                                                       : (liveDown ? MHW_OVL_COL32(225, 246, 255, 245) : MHW_OVL_COL32(106, 120, 144, 185)), opacity);
    const MhwOvlCol32 txtCol   = ScaleColAlpha(liveDown ? MHW_OVL_COL32(14, 20, 28, 255) : MHW_OVL_COL32(204, 214, 228, 230), opacity);
    const float rounding = 3.0f * scale;

    if (draw->AddRectFilled) {
        draw->AddRectFilled(target, pMin, pMax, bgCol, rounding);
        const float fillAmt = liveDown ? 1.0f : ClampF(analogFill01, 0.0f, 1.0f);
        if (fillAmt > 0.02f) {
            const float w = (pMax.x - pMin.x) * fillAmt;
            draw->AddRectFilled(target, pMin, { pMin.x + w, pMax.y }, fillCol, rounding);
        }
    }
    if (draw->AddRect) {
        draw->AddRect(target, pMin, pMax, bdrCol, rounding, latched ? 1.8f : 1.0f);
    }
    if (draw->AddText && label) {
        const float midY = (pMin.y + pMax.y) * 0.5f - 5.5f * scale;
        draw->AddText(target, { pMin.x + 4.0f * scale, midY }, 10.5f * scale, txtCol, label);
    }
}

void DrawDpadArm(const MhwOverlayDrawApi* draw,
                 std::uint32_t target,
                 MhwOvlVec2 pMin,
                 MhwOvlVec2 pMax,
                 bool liveDown,
                 bool latched,
                 float opacity) noexcept {
    if (!draw) return;
    const MhwOvlCol32 fillCol = ScaleColAlpha(
        liveDown ? MHW_OVL_COL32(102, 224, 255, 235) : MHW_OVL_COL32(34, 40, 52, 205), opacity);
    const MhwOvlCol32 bdrCol  = ScaleColAlpha(
        latched ? MHW_OVL_COL32(255, 210, 68, 255) : MHW_OVL_COL32(110, 124, 146, 185), opacity);
    if (draw->AddRectFilled) {
        draw->AddRectFilled(target, pMin, pMax, fillCol, 1.5f);
    }
    if (draw->AddRect) {
        draw->AddRect(target, pMin, pMax, bdrCol, 1.5f, latched ? 1.6f : 1.0f);
    }
}

bool ValidateHudFrameCtx(const MhwOverlayFrameCtx* ctx,
                         float& outScreenW,
                         float& outScreenH,
                         float& outScale) noexcept {
    if (!ctx || !ctx->api) return false;
    if (ctx->display.cleanScreenshotMode != 0U || ctx->layerOpacity <= 0.001f) {
        return false;
    }
    const float screenW = (ctx->display.clientWidth > 0U)
        ? static_cast<float>(ctx->display.clientWidth)
        : static_cast<float>(ctx->display.width);
    const float screenH = (ctx->display.clientHeight > 0U)
        ? static_cast<float>(ctx->display.clientHeight)
        : static_cast<float>(ctx->display.height);
    if (screenW < 64.0f || screenH < 64.0f) {
        return false;
    }
    outScreenW = screenW;
    outScreenH = screenH;
    outScale   = (ctx->display.uiScale > 0.25f && ctx->display.uiScale < 4.0f)
        ? ctx->display.uiScale
        : 1.0f;
    return true;
}

} // namespace

TasOverlayUi::~TasOverlayUi() noexcept {
    Shutdown(/*waitForCallbacks=*/false);
}

void TasOverlayUi::Init(TasEngine* engine, const MhwRngHostApi* host, MhwRngPluginId selfId) noexcept {
    engine_             = engine;
    host_               = host;
    selfId_             = selfId;
    retryTickCounter_   = 0U;
    activeSubView_      = TasOverlaySubView::Play;
    dismissedRwFailCnt_ = 0U;
    autoRequestedBiq_   = false;
    autoRequestedTapes_ = false;
    tapeNameEdited_     = false;
    tapePickerRecWarn_  = false;
    tapeNameBuf_[0]     = '\0';
    lastSyncedTapeName_[0] = '\0';
    confirmDelTape_[0]  = '\0';
    lastTabDrawMs_.store(0ULL, std::memory_order_release);
    requestedFrameCenter_.store(0xFFFFFFFFU, std::memory_order_release);
    overlayOwnsInput_.store(false, std::memory_order_release);
    for (std::size_t i = 0U; i < kTasHotkeyCount; ++i) {
        hotkeyHandles_[i].store(MHW_OVERLAY_INVALID_HANDLE, std::memory_order_release);
        hotkeyCtxs_[i].self = this;
        hotkeyCtxs_[i].idx  = i;
    }
    active_.store(true, std::memory_order_release);
    (void)TryAcquireAndRegister(nullptr);
}

void TasOverlayUi::Shutdown(bool waitForCallbacks) noexcept {
    active_.store(false, std::memory_order_release);
    attached_.store(false, std::memory_order_release);
    overlayOwnsInput_.store(false, std::memory_order_release);

    const MhwOverlayApi*  apiCopy    = nullptr;
    MhwOverlayTabHandle   tabCopy    = MHW_OVERLAY_INVALID_HANDLE;
    MhwOverlayLayerHandle layers[4]  = {
        MHW_OVERLAY_INVALID_HANDLE,
        MHW_OVERLAY_INVALID_HANDLE,
        MHW_OVERLAY_INVALID_HANDLE,
        MHW_OVERLAY_INVALID_HANDLE
    };
    std::array<MhwOverlayHotkeyHandle, kTasHotkeyCount> hkCopy{};
    {
        std::lock_guard<std::mutex> lk(apiMx_);
        apiCopy    = api_;
        tabCopy    = tabHandle_;
        layers[0]  = layerFrame_.exchange(MHW_OVERLAY_INVALID_HANDLE, std::memory_order_acq_rel);
        layers[1]  = layerCombatHp_.exchange(MHW_OVERLAY_INVALID_HANDLE, std::memory_order_acq_rel);
        layers[2]  = layerMonsterAct_.exchange(MHW_OVERLAY_INVALID_HANDLE, std::memory_order_acq_rel);
        layers[3]  = layerInputViewer_.exchange(MHW_OVERLAY_INVALID_HANDLE, std::memory_order_acq_rel);
        for (std::size_t i = 0U; i < kTasHotkeyCount; ++i) {
            hkCopy[i] = hotkeyHandles_[i].exchange(MHW_OVERLAY_INVALID_HANDLE, std::memory_order_acq_rel);
        }
        api_       = nullptr;
        tabHandle_ = MHW_OVERLAY_INVALID_HANDLE;
    }

    if (apiCopy) {
        UnregisterHotkeys(apiCopy, hkCopy);
        if (apiCopy->layers) {
            if (tabCopy != MHW_OVERLAY_INVALID_HANDLE && apiCopy->layers->UnregisterTab) {
                apiCopy->layers->UnregisterTab(tabCopy);
            }
            if (apiCopy->layers->UnregisterLayer) {
                for (MhwOverlayLayerHandle lh : layers) {
                    if (lh != MHW_OVERLAY_INVALID_HANDLE) {
                        apiCopy->layers->UnregisterLayer(lh);
                    }
                }
            }
        }
    }

    if (waitForCallbacks) {
        for (std::uint32_t ms = 0U; ms < 500U && callbackInFlight_.load(std::memory_order_acquire) > 0U; ++ms) {
            ::Sleep(1);
        }
    }

    engine_ = nullptr;
    host_   = nullptr;
    selfId_ = 0U;
}

void TasOverlayUi::OnMainThreadTick() noexcept {
    if (!active_.load(std::memory_order_acquire)) {
        return;
    }
    if (attached_.load(std::memory_order_acquire)) {
        const MhwOverlayApi* apiCopy = nullptr;
        {
            std::lock_guard<std::mutex> lk(apiMx_);
            apiCopy = api_;
        }
        if (apiCopy) {
            MhwOverlayDisplayInfo disp{};
            disp.structSize = static_cast<std::uint32_t>(sizeof(disp));
            if (apiCopy->GetDisplayInfo) {
                apiCopy->GetDisplayInfo(&disp);
            }
            UpdateInputOwnershipFromCallback(apiCopy, disp);
        }
        return;
    }
    ++retryTickCounter_;
    if (retryTickCounter_ < kAcquireRetryIntervalTicks) {
        return;
    }
    retryTickCounter_ = 0U;
    (void)TryAcquireAndRegister(nullptr);
}

void TasOverlayUi::UpdateInputOwnershipFromCallback(const MhwOverlayApi* api,
                                                    const MhwOverlayDisplayInfo& disp) noexcept {
    bool owns = (disp.panelOpen != 0U) || (disp.gameTextInputActive != 0U);
    if (!owns && api) {
        if (api->layers && api->layers->IsPanelOpen && api->layers->IsPanelOpen()) {
            owns = true;
        } else if (api->input) {
            if ((api->input->IsCapturingKeyboard && api->input->IsCapturingKeyboard()) ||
                (api->input->IsCapturingGamepad && api->input->IsCapturingGamepad())) {
                owns = true;
            }
        }
    }
    overlayOwnsInput_.store(owns, std::memory_order_release);
}

bool TasOverlayUi::IsTabRecentlyOpen() const noexcept {
    const std::uint64_t lastMs = lastTabDrawMs_.load(std::memory_order_acquire);
    if (lastMs == 0ULL) return false;
    const std::uint64_t nowMs = ::GetTickCount64();
    return (nowMs >= lastMs) && ((nowMs - lastMs) <= 500ULL);
}

bool TasOverlayUi::AttachApiForTest(const MhwOverlayApi* api) noexcept {
    if (!active_.load(std::memory_order_acquire)) {
        active_.store(true, std::memory_order_release);
    }
    return TryAcquireAndRegister(api);
}

void TasOverlayUi::RegisterHotkeysLocked(const MhwOverlayApi* api, const TasHotkeyConfig& cfg) noexcept {
    if (!api || !api->input || !api->input->RegisterHotkey) return;
    const std::uint32_t hkFlags = static_cast<std::uint32_t>(
        kMhwOverlayHotkeyFlagIgnoreWhenTyping | kMhwOverlayHotkeyFlagConsumeKey);
    for (std::size_t i = 0U; i < kTasHotkeyCount; ++i) {
        hotkeyCtxs_[i].self = this;
        hotkeyCtxs_[i].idx  = i;
        if (hotkeyHandles_[i].load(std::memory_order_acquire) != MHW_OVERLAY_INVALID_HANDLE) {
            continue;
        }
        const TasHotkeySpec& sp = GetTasHotkeySpec(i);
        const TasHotkeyBinding& b = cfg.bindings[i];
        MhwOverlayHotkeyDesc desc{};
        desc.structSize  = static_cast<std::uint32_t>(sizeof(MhwOverlayHotkeyDesc));
        desc.id          = sp.overlayId;
        desc.ownerMod    = "TAS";
        desc.displayName = sp.displayName;
        desc.vkCode      = (b.enabled != 0U) ? b.vkCode : 0U;
        desc.modifiers   = (b.enabled != 0U) ? b.modifiers : 0U;
        desc.flags       = hkFlags;
        desc.onTrigger   = &TasOverlayUi::OnHotkeyTriggerStatic;
        desc.userData    = &hotkeyCtxs_[i];
        const MhwOverlayHotkeyHandle h = api->input->RegisterHotkey(&desc);
        hotkeyHandles_[i].store(h, std::memory_order_release);
    }
}

void TasOverlayUi::UnregisterHotkeys(const MhwOverlayApi* api,
                                     const std::array<MhwOverlayHotkeyHandle, kTasHotkeyCount>& handles) noexcept {
    if (!api || !api->input || !api->input->UnregisterHotkey) return;
    for (MhwOverlayHotkeyHandle h : handles) {
        if (h != MHW_OVERLAY_INVALID_HANDLE) {
            api->input->UnregisterHotkey(h);
        }
    }
}

void TasOverlayUi::SyncHotkeysToOverlay(const TasHotkeyConfig& cfg) noexcept {
    const MhwOverlayApi* apiCopy = nullptr;
    std::array<MhwOverlayHotkeyHandle, kTasHotkeyCount> handles{};
    {
        std::lock_guard<std::mutex> lk(apiMx_);
        apiCopy = api_;
        for (std::size_t i = 0U; i < kTasHotkeyCount; ++i) {
            handles[i] = hotkeyHandles_[i].load(std::memory_order_acquire);
        }
    }
    if (!apiCopy || !apiCopy->input || !apiCopy->input->UpdateHotkeyBinding) return;
    for (std::size_t i = 0U; i < kTasHotkeyCount; ++i) {
        if (handles[i] == MHW_OVERLAY_INVALID_HANDLE) continue;
        const TasHotkeyBinding& b = cfg.bindings[i];
        const std::uint32_t vk   = (b.enabled != 0U) ? b.vkCode : 0U;
        const std::uint32_t mods = (b.enabled != 0U) ? b.modifiers : 0U;
        (void)apiCopy->input->UpdateHotkeyBinding(handles[i], vk, mods);
    }
}

bool TasOverlayUi::TryAcquireAndRegister(const MhwOverlayApi* explicitApi) noexcept {
    if (!active_.load(std::memory_order_acquire)) {
        return false;
    }
    const TasHotkeyConfig hkCfg = engine_ ? engine_->GetHotkeyConfig() : MakeDefaultHotkeyConfig();

    std::lock_guard<std::mutex> lk(apiMx_);
    if (api_ != nullptr &&
        (tabHandle_ != MHW_OVERLAY_INVALID_HANDLE ||
         layerFrame_.load(std::memory_order_acquire) != MHW_OVERLAY_INVALID_HANDLE)) {
        return true;
    }

    const MhwOverlayApi* api = explicitApi
        ? (MhwOverlay_ValidateApi(explicitApi) ? explicitApi : nullptr)
        : MhwOverlay_TryAcquire();
    if (!api || !api->layers) {
        return false;
    }

    MhwOverlayTabHandle tabH = MHW_OVERLAY_INVALID_HANDLE;
    if (api->layers->RegisterTab) {
        MhwOverlayTabDesc tabDesc{};
        tabDesc.structSize = static_cast<std::uint32_t>(sizeof(MhwOverlayTabDesc));
        tabDesc.id         = "tas.main";
        tabDesc.ownerMod   = "TAS";
        tabDesc.label      = "TAS";
        tabDesc.sortOrder  = 10;
        tabDesc.onDrawTab  = &TasOverlayUi::OnDrawTabStatic;
        tabDesc.userData   = this;
        tabH = api->layers->RegisterTab(&tabDesc);
    }

    MhwOverlayLayerHandle frameH    = MHW_OVERLAY_INVALID_HANDLE;
    MhwOverlayLayerHandle combatHpH = MHW_OVERLAY_INVALID_HANDLE;
    MhwOverlayLayerHandle monActH   = MHW_OVERLAY_INVALID_HANDLE;
    MhwOverlayLayerHandle inputH    = MHW_OVERLAY_INVALID_HANDLE;

    if (api->layers->RegisterLayer) {
        const std::uint32_t defaultOnFlags = static_cast<std::uint32_t>(
            kMhwOverlayLayerFlagVisibleByDefault |
            kMhwOverlayLayerFlagHideInCleanShot |
            kMhwOverlayLayerFlagAllowOpacity);
        const std::uint32_t defaultOffFlags = static_cast<std::uint32_t>(
            kMhwOverlayLayerFlagHideInCleanShot |
            kMhwOverlayLayerFlagAllowOpacity);

        auto registerHudLayer = [&](const char* id,
                                    const char* displayName,
                                    std::int32_t zOrder,
                                    std::uint32_t flags,
                                    MhwOverlayRenderFn fn) noexcept -> MhwOverlayLayerHandle {
            MhwOverlayLayerDesc desc{};
            desc.structSize  = static_cast<std::uint32_t>(sizeof(MhwOverlayLayerDesc));
            desc.id          = id;
            desc.ownerMod    = "TAS";
            desc.displayName = displayName;
            desc.bucket      = static_cast<std::uint32_t>(kMhwOverlayBucketHud);
            desc.zOrder      = zOrder;
            desc.flags       = flags;
            desc.onRender    = fn;
            desc.userData    = this;
            return api->layers->RegisterLayer(&desc);
        };

        frameH    = registerHudLayer("tas.hud.frame",        "Frame & Rewind",     10, defaultOnFlags,  &TasOverlayUi::OnRenderFrameHudStatic);
        combatHpH = registerHudLayer("tas.hud.combat_hp",    "Monster HP & Gauge", 11, defaultOnFlags,  &TasOverlayUi::OnRenderCombatHpHudStatic);
        monActH   = registerHudLayer("tas.hud.monster_act",  "Monster Action",     12, defaultOffFlags, &TasOverlayUi::OnRenderMonsterActHudStatic);
        inputH    = registerHudLayer("tas.hud.input_viewer", "Input Viewer",       13, defaultOffFlags, &TasOverlayUi::OnRenderInputViewerHudStatic);
    }

    if (tabH == MHW_OVERLAY_INVALID_HANDLE &&
        frameH == MHW_OVERLAY_INVALID_HANDLE &&
        combatHpH == MHW_OVERLAY_INVALID_HANDLE &&
        monActH == MHW_OVERLAY_INVALID_HANDLE &&
        inputH == MHW_OVERLAY_INVALID_HANDLE) {
        return false;
    }

    api_       = api;
    tabHandle_ = tabH;
    layerFrame_.store(frameH, std::memory_order_release);
    layerCombatHp_.store(combatHpH, std::memory_order_release);
    layerMonsterAct_.store(monActH, std::memory_order_release);
    layerInputViewer_.store(inputH, std::memory_order_release);

    RegisterHotkeysLocked(api, hkCfg);
    attached_.store(true, std::memory_order_release);

    if (host_ && host_->Log) {
        host_->Log(selfId_,
                   "[tas] Attached to mhw_overlay.dll ABI v%u (build=%u, tab=%llu, layers=[%llu,%llu,%llu,%llu], hotkeys=%zu)",
                   api->abiVersion,
                   api->runtimeBuild,
                   static_cast<unsigned long long>(tabH),
                   static_cast<unsigned long long>(frameH),
                   static_cast<unsigned long long>(combatHpH),
                   static_cast<unsigned long long>(monActH),
                   static_cast<unsigned long long>(inputH),
                   kTasHotkeyCount);
    }
    return true;
}

void TasOverlayUi::PublishSnapshot(const TasShmBody& shm,
                                   const TasPadChannel& livePad0,
                                   bool splicedRecording,
                                   const TasOverlayExtraStatePod* optExtra) noexcept {
    TasOverlaySnapshot next{};
    next.flags                 = shm.flags;
    next.curFrame              = shm.curFrame;
    next.totalFrames           = shm.totalFrames;
    next.ffTargetFrame         = shm.ffTargetFrame;
    next.slowFactor            = (shm.slowFactor > 0U) ? shm.slowFactor : 1U;
    next.targetFps             = (shm.targetFps > 1.0f) ? shm.targetFps : 60.0f;
    next.tapeFps               = (shm.tapeFps > 1.0f) ? shm.tapeFps : 60.0f;
    next.liveSimFps            = shm.liveSimFps;
    next.biqStage              = shm.biqStage;
    next.biqActiveSetId        = shm.biqActiveSetId;
    next.biqAppliedSetId       = shm.biqAppliedSetId;
    next.tapeBiqSetId          = shm.tapeBiqSetId;
    next.tapeBiqEquip          = shm.tapeBiqEquip;
    next.tapeBiqItemStore      = shm.tapeBiqItemStore;
    next.tapeBiqFoodId         = shm.tapeBiqFoodId;
    next.installedHookMask     = shm.installedHookMask;
    next.rngMode               = shm.rngMode;
    next.liveThreadNum         = shm.liveThreadNum;
    next.recFpCount            = shm.recFpCount;
    next.refFpCount            = shm.refFpCount;
    next.verifyTrial           = shm.verifyTrial;
    next.verifyTotalTrials     = shm.verifyTotalTrials;
    next.verifyPassed          = shm.verifyPassed;
    next.condStepParam         = shm.condStepParam;
    next.condStepMaxFrames     = shm.condStepMaxFrames;
    next.condStepElapsedFrames = shm.condStepElapsedFrames;
    next.simTickCounter        = shm.simTickCounter;
    next.mainTimingTicks       = shm.mainTimingTicks;
    next.masterSeed            = shm.masterSeed;
    next.tapeEditGen           = shm.tapeEditGen;
    next.ffPreviewMs           = (shm.ffPreviewMs > 0U) ? shm.ffPreviewMs : kTasFfPreviewDefaultMs;
    next.ffMtPacked            = shm.ffMtPacked;
    next.equipFlagsPacked      = shm.equipFlagsPacked;
    next.hook0Health           = shm.hook0Health;
    next.condStepKind          = shm.condStepKind;
    next.mode                  = shm.mode;
    next.splicedRecording      = splicedRecording ? 1U : 0U;
    next.restartSubStage       = shm.restartSubStage;
    next.ffMode                = shm.ffMode;
    next.valid                 = 1U;

    auto copyArr = [](char* dst, std::size_t dstCap, const char* src, std::size_t srcCap) noexcept {
        const std::size_t n = (dstCap < srcCap) ? dstCap : srcCap;
        if (n > 0U) {
            std::memcpy(dst, src, n);
            dst[n - 1U] = '\0';
        }
    };
    copyArr(next.tapeName,           sizeof(next.tapeName),           shm.tapeName,           sizeof(shm.tapeName));
    copyArr(next.thkPreset,          sizeof(next.thkPreset),          shm.thkPreset,          sizeof(shm.thkPreset));
    copyArr(next.critMode,           sizeof(next.critMode),           shm.critMode,           sizeof(shm.critMode));
    copyArr(next.critRate,           sizeof(next.critRate),           shm.critRate,           sizeof(shm.critRate));
    copyArr(next.sweetspotMode,      sizeof(next.sweetspotMode),      shm.sweetspotMode,      sizeof(shm.sweetspotMode));
    copyArr(next.lastCondStepReason, sizeof(next.lastCondStepReason), shm.lastCondStepReason, sizeof(shm.lastCondStepReason));
    copyArr(next.tapeBiqSetName,     sizeof(next.tapeBiqSetName),     shm.tapeBiqSetName,     sizeof(shm.tapeBiqSetName));
    copyArr(next.tapeBiqFoodName,    sizeof(next.tapeBiqFoodName),    shm.tapeBiqFoodName,    sizeof(shm.tapeBiqFoodName));

    next.sweetspotStats  = shm.sweetspotStats;
    next.rewind          = shm.rewind;
    next.latch           = shm.latch;
    next.livePad0        = livePad0;
    next.fullTel         = shm.telemetry;
    next.firstDivergence = shm.firstDivergence;

    if (optExtra) {
        next.extra = *optExtra;
    } else {
        next.extra.hotkeys          = MakeDefaultHotkeyConfig();
        next.extra.freeCamMouseSens = kFreeCamDefaultMouseSens;
        next.extra.freeCamStickSens = kFreeCamDefaultStickSens;
        next.extra.freeCamZoomStep  = kFreeCamDefaultZoomStep;
    }

    const TasTelemetrySnapshot& t = shm.telemetry;
    next.tel.hasTelemetry      = ((shm.flags & kShmFlagHasTelemetry) != 0U) ? 1U : 0U;
    next.tel.hasPlayer         = t.hasPlayer;
    next.tel.hasMonster        = t.hasMonster;
    next.tel.hasFatalis        = t.hasFatalis;
    next.tel.hasCamera         = t.hasCamera;
    next.tel.hasGsWeapon       = t.hasGsWeapon;
    next.tel.hasHeadBone       = t.hasHeadBone;
    next.tel.cancelOpen        = t.cancelOpen;
    next.tel.isInvuln          = t.isInvuln;
    next.tel.isHyperArmor      = t.isHyperArmor;
    next.tel.emHeadTenderized  = t.emHeadTenderized;
    next.tel.hasQuestTimer     = t.hasQuestTimer;
    next.tel.questTimerStopped = t.questTimerStopped;
    next.tel.questIsUnlimited  = t.questIsUnlimited;
    next.tel.plActSet          = t.plActSet;
    next.tel.plActId           = t.plActId;
    next.tel.plActTime         = t.plActTime;
    next.tel.plCurHp           = t.plCurHp;
    next.tel.plMaxHp           = t.plMaxHp;
    next.tel.plCurStamina      = t.plCurStamina;
    next.tel.plMaxStamina      = t.plMaxStamina;
    next.tel.frostcraftGauge   = t.frostcraftGauge;
    next.tel.frostcraftTier    = t.frostcraftTier;
    next.tel.gsChargeLevel     = t.gsChargeLevel;
    next.tel.camPitch          = t.camPitch;
    next.tel.camYaw            = t.camYaw;
    next.tel.emMonsterId       = t.emMonsterId;
    next.tel.emActSet          = t.emActSet;
    next.tel.emActId           = t.emActId;
    next.tel.emActTime         = t.emActTime;
    next.tel.emCurHp           = t.emCurHp;
    next.tel.emMaxHp           = t.emMaxHp;
    next.tel.emPhase           = t.emPhase;
    next.tel.emFinalMode       = t.emFinalMode;
    next.tel.emHeadBreakCount  = t.emHeadBreakCount;
    next.tel.emHeadFlinchCount = t.emHeadFlinchCount;
    next.tel.emHeadBreakCurHp  = t.emHeadBreakCurHp;
    next.tel.emHeadBreakMaxHp  = t.emHeadBreakMaxHp;
    next.tel.emHeadFlinchCurHp = t.emHeadFlinchCurHp;
    next.tel.emHeadFlinchMaxHp = t.emHeadFlinchMaxHp;
    next.tel.distToHeadXZ      = t.distToHeadXZ;
    next.tel.distToHead3D      = t.distToHead3D;
    next.tel.headYawOffsetRad  = t.headYawOffsetRad;
    next.tel.questElapsedTicks = t.questElapsedTicks;
    next.tel.questTotalTicks   = t.questTotalTicks;
    next.tel.wallFrame         = t.diag.wallFrame;

    std::lock_guard<std::mutex> lk(snapMx_);
    snapshot_ = next;
}

void TasOverlayUi::PublishStudioSnapshot(TasOverlayStudioSnap&& studioSnap) noexcept {
    std::lock_guard<std::mutex> lk(studioSnapMx_);
    studioSnapshot_ = std::move(studioSnap);
}

TasOverlaySnapshot TasOverlayUi::CopySnapshot() const noexcept {
    std::lock_guard<std::mutex> lk(snapMx_);
    return snapshot_;
}

TasOverlayStudioSnap TasOverlayUi::CopyStudioSnapshot() const noexcept {
    std::lock_guard<std::mutex> lk(studioSnapMx_);
    return studioSnapshot_;
}

void MHW_OVERLAY_CALL TasOverlayUi::OnDrawTabStatic(const MhwOverlayTabCtx* ctx, void* userData) {
    auto* self = static_cast<TasOverlayUi*>(userData);
    if (!self) return;
    struct FlightGuard {
        std::atomic<std::uint32_t>& cnt;
        explicit FlightGuard(std::atomic<std::uint32_t>& c) noexcept : cnt(c) {
            cnt.fetch_add(1U, std::memory_order_acq_rel);
        }
        ~FlightGuard() noexcept {
            cnt.fetch_sub(1U, std::memory_order_acq_rel);
        }
    } guard(self->callbackInFlight_);
    if (!self->active_.load(std::memory_order_acquire)) return;
    self->DrawTab(ctx);
}

void MHW_OVERLAY_CALL TasOverlayUi::OnRenderFrameHudStatic(const MhwOverlayFrameCtx* ctx, void* userData) {
    auto* self = static_cast<TasOverlayUi*>(userData);
    if (!self) return;
    struct FlightGuard {
        std::atomic<std::uint32_t>& cnt;
        explicit FlightGuard(std::atomic<std::uint32_t>& c) noexcept : cnt(c) {
            cnt.fetch_add(1U, std::memory_order_acq_rel);
        }
        ~FlightGuard() noexcept {
            cnt.fetch_sub(1U, std::memory_order_acq_rel);
        }
    } guard(self->callbackInFlight_);
    if (!self->active_.load(std::memory_order_acquire)) return;
    self->RenderFrameHud(ctx);
}

void MHW_OVERLAY_CALL TasOverlayUi::OnRenderCombatHpHudStatic(const MhwOverlayFrameCtx* ctx, void* userData) {
    auto* self = static_cast<TasOverlayUi*>(userData);
    if (!self) return;
    struct FlightGuard {
        std::atomic<std::uint32_t>& cnt;
        explicit FlightGuard(std::atomic<std::uint32_t>& c) noexcept : cnt(c) {
            cnt.fetch_add(1U, std::memory_order_acq_rel);
        }
        ~FlightGuard() noexcept {
            cnt.fetch_sub(1U, std::memory_order_acq_rel);
        }
    } guard(self->callbackInFlight_);
    if (!self->active_.load(std::memory_order_acquire)) return;
    self->RenderCombatHpHud(ctx);
}

void MHW_OVERLAY_CALL TasOverlayUi::OnRenderMonsterActHudStatic(const MhwOverlayFrameCtx* ctx, void* userData) {
    auto* self = static_cast<TasOverlayUi*>(userData);
    if (!self) return;
    struct FlightGuard {
        std::atomic<std::uint32_t>& cnt;
        explicit FlightGuard(std::atomic<std::uint32_t>& c) noexcept : cnt(c) {
            cnt.fetch_add(1U, std::memory_order_acq_rel);
        }
        ~FlightGuard() noexcept {
            cnt.fetch_sub(1U, std::memory_order_acq_rel);
        }
    } guard(self->callbackInFlight_);
    if (!self->active_.load(std::memory_order_acquire)) return;
    self->RenderMonsterActHud(ctx);
}

void MHW_OVERLAY_CALL TasOverlayUi::OnRenderInputViewerHudStatic(const MhwOverlayFrameCtx* ctx, void* userData) {
    auto* self = static_cast<TasOverlayUi*>(userData);
    if (!self) return;
    struct FlightGuard {
        std::atomic<std::uint32_t>& cnt;
        explicit FlightGuard(std::atomic<std::uint32_t>& c) noexcept : cnt(c) {
            cnt.fetch_add(1U, std::memory_order_acq_rel);
        }
        ~FlightGuard() noexcept {
            cnt.fetch_sub(1U, std::memory_order_acq_rel);
        }
    } guard(self->callbackInFlight_);
    if (!self->active_.load(std::memory_order_acquire)) return;
    self->RenderInputViewerHud(ctx);
}

void MHW_OVERLAY_CALL TasOverlayUi::OnHotkeyTriggerStatic(MhwOverlayHotkeyHandle, void* userData) {
    auto* slot = static_cast<HotkeySlotCtx*>(userData);
    if (!slot || !slot->self) return;
    TasOverlayUi* self = slot->self;
    struct FlightGuard {
        std::atomic<std::uint32_t>& cnt;
        explicit FlightGuard(std::atomic<std::uint32_t>& c) noexcept : cnt(c) {
            cnt.fetch_add(1U, std::memory_order_acq_rel);
        }
        ~FlightGuard() noexcept {
            cnt.fetch_sub(1U, std::memory_order_acq_rel);
        }
    } guard(self->callbackInFlight_);
    if (!self->active_.load(std::memory_order_acquire)) return;
    self->HandleHotkeyTrigger(slot->idx);
}

void TasOverlayUi::HandleHotkeyTrigger(std::size_t idx) noexcept {
    if (idx >= kTasHotkeyCount) return;
    TasEngine* eng = engine_;
    if (!eng) return;

    const MhwOverlayApi* apiCopy = nullptr;
    MhwOverlayTabHandle  tabCopy = MHW_OVERLAY_INVALID_HANDLE;
    {
        std::lock_guard<std::mutex> lk(apiMx_);
        apiCopy = api_;
        tabCopy = tabHandle_;
    }

    const TasOverlaySnapshot snap = CopySnapshot();
    const TasHotkeyConfig hkCfg = eng->GetHotkeyConfig();
    const bool isPaused = (static_cast<EngineMode>(snap.mode) == EngineMode::Paused);
    const bool isTurbo  = (snap.flags & kShmFlagTurbo) != 0U;

    const auto action = static_cast<TasHotkeyAction>(idx);
    switch (action) {
        case TasHotkeyAction::PausePanel: {
            const bool panelOpen = (apiCopy && apiCopy->layers && apiCopy->layers->IsPanelOpen)
                ? apiCopy->layers->IsPanelOpen()
                : false;
            const bool onTasTab = (apiCopy && apiCopy->layers && apiCopy->layers->GetActiveTab && tabCopy != MHW_OVERLAY_INVALID_HANDLE)
                ? (apiCopy->layers->GetActiveTab() == tabCopy)
                : true;
            if (isPaused && panelOpen && onTasTab) {
                TasPendingCmd cmd{};
                cmd.kind = TasPendingCmdKind::Resume;
                eng->EnqueueUiCmd(cmd);
                if (apiCopy && apiCopy->layers && apiCopy->layers->SetPanelOpen) {
                    apiCopy->layers->SetPanelOpen(false);
                }
            } else {
                TasPendingCmd cmd{};
                cmd.kind = TasPendingCmdKind::Pause;
                eng->EnqueueUiCmd(cmd);
                if (apiCopy && apiCopy->layers) {
                    if (apiCopy->layers->SetActiveTab && tabCopy != MHW_OVERLAY_INVALID_HANDLE) {
                        apiCopy->layers->SetActiveTab(tabCopy);
                    }
                    if (apiCopy->layers->SetPanelOpen) {
                        apiCopy->layers->SetPanelOpen(true);
                    }
                    if (MhwOverlay_HasFocusTabContent(apiCopy)) {
                        apiCopy->layers->FocusTabContent();
                    }
                }
            }
            break;
        }
        case TasHotkeyAction::PauseToggle: {
            TasPendingCmd cmd{};
            cmd.kind = isPaused ? TasPendingCmdKind::Resume : TasPendingCmdKind::Pause;
            eng->EnqueueUiCmd(cmd);
            break;
        }
        case TasHotkeyAction::FfToggle: {
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::SetTurbo;
            cmd.argBool  = !isTurbo;
            cmd.argBool2 = false;
            cmd.argU32   = 0U;
            eng->EnqueueUiCmd(cmd);
            break;
        }
        case TasHotkeyAction::RewindBack: {
            const std::uint32_t stepF = ClampHotkeyRewindStepF(hkCfg.rewindStepF);
            const std::uint32_t tgt   = (snap.curFrame > stepF) ? (snap.curFrame - stepF) : 0U;
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::RewindTo;
            cmd.argU32   = tgt;
            cmd.argBool  = false;
            cmd.argBool2 = true;
            eng->EnqueueUiCmd(cmd);
            break;
        }
        case TasHotkeyAction::RewindSmall: {
            const std::uint32_t smallF = ClampHotkeyRewindSmallF(hkCfg.rewindSmallF);
            const std::uint32_t tgt    = (snap.curFrame > smallF) ? (snap.curFrame - smallF) : 0U;
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::RewindTo;
            cmd.argU32   = tgt;
            cmd.argBool  = false;
            cmd.argBool2 = true;
            eng->EnqueueUiCmd(cmd);
            break;
        }
        case TasHotkeyAction::Step1F: {
            TasPendingCmd cmd{};
            cmd.kind   = TasPendingCmdKind::Step;
            cmd.argU32 = 1U;
            eng->EnqueueUiCmd(cmd);
            break;
        }
        case TasHotkeyAction::Step5F: {
            TasPendingCmd cmd{};
            cmd.kind   = TasPendingCmdKind::Step;
            cmd.argU32 = 5U;
            eng->EnqueueUiCmd(cmd);
            break;
        }
        case TasHotkeyAction::StepBack1F: {
            const std::uint32_t tgt = (snap.curFrame > 1U) ? (snap.curFrame - 1U) : 0U;
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::RewindTo;
            cmd.argU32   = tgt;
            cmd.argBool  = false;
            cmd.argBool2 = true;
            eng->EnqueueUiCmd(cmd);
            break;
        }
        case TasHotkeyAction::LoadS1: {
            TasPendingCmd cmd{};
            cmd.kind   = TasPendingCmdKind::LoadStateSlot;
            cmd.argU32 = 0U;
            eng->EnqueueUiCmd(cmd);
            break;
        }
        case TasHotkeyAction::SaveS1: {
            TasPendingCmd cmd{};
            cmd.kind   = TasPendingCmdKind::SaveStateSlot;
            cmd.argU32 = 0U;
            cmd.argStr = "S1";
            eng->EnqueueUiCmd(cmd);
            break;
        }
        case TasHotkeyAction::TakeOver: {
            TasPendingCmd cmd{};
            cmd.kind    = TasPendingCmdKind::TakeOverRecord;
            cmd.argBool = false; // Live splice record
            cmd.argU32  = 0U;
            eng->EnqueueUiCmd(cmd);
            if (apiCopy && apiCopy->layers && apiCopy->layers->SetPanelOpen) {
                apiCopy->layers->SetPanelOpen(false);
            }
            break;
        }
        case TasHotkeyAction::RestartF0: {
            TasPendingCmd cmd{};
            cmd.kind       = TasPendingCmdKind::Restart;
            cmd.argU32     = 0U;
            cmd.argI32     = kBiqSetAuto;
            cmd.postAction = PostRestartAction::Pause;
            eng->EnqueueUiCmd(cmd);
            break;
        }
        case TasHotkeyAction::FreeCamReset: {
            TasPendingCmd cmd{};
            cmd.kind    = TasPendingCmdKind::SetFreeCam;
            cmd.argU32  = PackFreeCamPendingU32(-1, -1, -1, /*resetNow=*/true);
            cmd.argBool = false;
            eng->EnqueueUiCmd(cmd);
            break;
        }
        default:
            break;
    }
}

void TasOverlayUi::InvokeTabDrawForTest(const MhwOverlayTabCtx* ctx) noexcept {
    OnDrawTabStatic(ctx, this);
}

void TasOverlayUi::InvokeFrameHudForTest(const MhwOverlayFrameCtx* ctx) noexcept {
    OnRenderFrameHudStatic(ctx, this);
}

void TasOverlayUi::InvokeCombatHpHudForTest(const MhwOverlayFrameCtx* ctx) noexcept {
    OnRenderCombatHpHudStatic(ctx, this);
}

void TasOverlayUi::InvokeMonsterActHudForTest(const MhwOverlayFrameCtx* ctx) noexcept {
    OnRenderMonsterActHudStatic(ctx, this);
}

void TasOverlayUi::InvokeInputViewerHudForTest(const MhwOverlayFrameCtx* ctx) noexcept {
    OnRenderInputViewerHudStatic(ctx, this);
}

void TasOverlayUi::InvokeHotkeyForTest(TasHotkeyAction action) noexcept {
    const auto idx = static_cast<std::size_t>(action);
    if (idx < kTasHotkeyCount) {
        hotkeyCtxs_[idx].self = this;
        hotkeyCtxs_[idx].idx  = idx;
        OnHotkeyTriggerStatic(hotkeyHandles_[idx].load(std::memory_order_acquire), &hotkeyCtxs_[idx]);
    }
}

// ============================================================================
//  Unified Panel Tab: `"TAS"` (Studio-Parity 6-Sub-View Narrow Drawer Layout)
// ============================================================================

void TasOverlayUi::DrawTab(const MhwOverlayTabCtx* ctx) noexcept {
    if (!ctx || !ctx->api || !ctx->api->ui) return;
    UpdateInputOwnershipFromCallback(ctx->api, ctx->display);
    const MhwOverlayUiApi* ui = ctx->api->ui;
    TasEngine* eng = engine_;
    lastTabDrawMs_.store(::GetTickCount64(), std::memory_order_release);

    const TasOverlaySnapshot   snap   = CopySnapshot();
    const TasOverlayStudioSnap studio = CopyStudioSnapshot();

    // Update requested frame-window center hint for main-thread studio publisher
    if (activeSubView_ == TasOverlaySubView::Frames && !framesFollowPlayhead_) {
        requestedFrameCenter_.store(selectedFrame_, std::memory_order_release);
    } else {
        requestedFrameCenter_.store(0xFFFFFFFFU, std::memory_order_release);
    }

    // Independent one-time auto-request of BIQ sets & tape list when panel first opens
    if (eng) {
        if (!autoRequestedBiq_ && !studio.biqSetsLoaded) {
            autoRequestedBiq_ = true;
            TasPendingCmd c1{};
            c1.kind = TasPendingCmdKind::RefreshBiqSets;
            eng->EnqueueUiCmd(c1);
        }
        if (!autoRequestedTapes_ && !studio.tapeListLoaded) {
            autoRequestedTapes_ = true;
            TasPendingCmd c2{};
            c2.kind = TasPendingCmdKind::RefreshTapeList;
            eng->EnqueueUiCmd(c2);
        }
    }

    const float rawAvailW = ui->GetContentRegionAvail ? ui->GetContentRegionAvail().x : 320.0f;
    const float availW    = (rawAvailW > 180.0f) ? rawAvailW : 280.0f;
    const float gap       = 5.0f;
    const float btn3W     = (availW - gap * 2.0f) / 3.0f;
    const char* tapeLabel = (snap.tapeName[0] != '\0') ? snap.tapeName : "default";

    // ---- Compact Always-Visible Header ----
    // Row 1: Mode Pill + Status Badges ([AUTO-REC], [SKIP], [MT:nT], [0-ULP]/[DX12:RERUN])
    const ModeVisual mv = ClassifyModeVisual(snap, /*verbosePaused=*/true);
    if (ui->StatusPill) {
        ui->StatusPill(mv.label, mv.fill, mv.border, mv.text);
    }
    const ModeVisual rwVis = ClassifyRewindHealthVisual(snap);
    if (ui->StatusPill && ui->SameLine) {
        ui->SameLine(0.0f, 6.0f);
        ui->StatusPill(rwVis.label, rwVis.fill, rwVis.border, rwVis.text);

        if ((snap.flags & kShmFlagAutoRecActive) != 0U) {
            ui->SameLine(0.0f, 6.0f);
            ui->StatusPill("AUTO-REC", MHW_OVL_COL32(158, 40, 128, 225), MHW_OVL_COL32(238, 128, 212, 255), MHW_OVL_COL32(255, 245, 255, 255));
        } else if ((snap.flags & kShmFlagAutoRecEnabled) != 0U) {
            ui->SameLine(0.0f, 6.0f);
            ui->StatusPill("AUTO", MHW_OVL_COL32(82, 56, 120, 215), MHW_OVL_COL32(168, 132, 225, 240), MHW_OVL_COL32(242, 236, 255, 255));
        }
        if ((snap.flags & kShmFlagRenderSkipActive) != 0U) {
            ui->SameLine(0.0f, 6.0f);
            ui->StatusPill("SKIP", MHW_OVL_COL32(24, 108, 152, 220), MHW_OVL_COL32(96, 206, 255, 245), MHW_OVL_COL32(240, 250, 255, 255));
        }
        if ((snap.flags & kShmFlagFfMtTripped) != 0U) {
            ui->SameLine(0.0f, 6.0f);
            ui->StatusPill("MT:TRIP", MHW_OVL_COL32(178, 52, 42, 225), MHW_OVL_COL32(255, 118, 102, 255), MHW_OVL_COL32(255, 246, 244, 255));
        } else if ((snap.flags & kShmFlagFfMtActive) != 0U && HasShmFfMtInfo(snap.ffMtPacked)) {
            char mtBuf[20]{};
            std::snprintf(mtBuf, sizeof(mtBuf), "MT:%uT",
                          static_cast<unsigned>(UnpackShmFfMtEffThreads(snap.ffMtPacked)));
            ui->SameLine(0.0f, 6.0f);
            ui->StatusPill(mtBuf, MHW_OVL_COL32(32, 112, 92, 220), MHW_OVL_COL32(88, 220, 178, 245), MHW_OVL_COL32(238, 255, 248, 255));
        }
        if ((snap.flags & kShmFlagFreeCamSimTainted) != 0U) {
            ui->SameLine(0.0f, 6.0f);
            ui->StatusPill("FREECAM:VIEW", MHW_OVL_COL32(158, 102, 24, 225), MHW_OVL_COL32(255, 198, 76, 255), MHW_OVL_COL32(255, 250, 236, 255));
        } else if ((snap.flags & kShmFlagFreeCamDetached) != 0U) {
            ui->SameLine(0.0f, 6.0f);
            ui->StatusPill("FREECAM", MHW_OVL_COL32(24, 118, 138, 225), MHW_OVL_COL32(92, 228, 248, 255), MHW_OVL_COL32(238, 254, 255, 255));
        }
    }

    // Row 2: Tape Name + Frame + Quest Timer + Live FPS
    if (ui->Text) {
        char qtBuf[24] = "--:--.--";
        if (snap.fullTel.hasQuestTimer != 0U) {
            FormatQuestTimeMMSScc(snap.fullTel.questElapsedSec, qtBuf, sizeof(qtBuf));
        }
        const bool dirty = (snap.flags & (kShmFlagHasUnsavedRec | kShmFlagHasUnsavedEdits)) != 0U;
        char hdr2[160]{};
        if (snap.slowFactor > 1U) {
            std::snprintf(hdr2, sizeof(hdr2), "%s%s  F %u/%u (1/%u) | QT %s | %.0f FPS",
                          tapeLabel, dirty ? "*" : "",
                          snap.curFrame, snap.totalFrames, snap.slowFactor,
                          qtBuf, static_cast<double>(snap.liveSimFps));
        } else {
            std::snprintf(hdr2, sizeof(hdr2), "%s%s  F %u/%u | QT %s | %.0f FPS",
                          tapeLabel, dirty ? "*" : "",
                          snap.curFrame, snap.totalFrames,
                          qtBuf, static_cast<double>(snap.liveSimFps));
        }
        ui->Text(hdr2);
    }

    // Row 3: Rewind Range + RAM MB
    if (ui->Text) {
        char rwBuf[128]{};
        if (snap.rewind.ringOldestFrame != kTasRewindSlotEmpty &&
            snap.rewind.ringNewestFrame != kTasRewindSlotEmpty) {
            std::snprintf(rwBuf, sizeof(rwBuf), "RW [%u..%u]  %u/%u MB (%u kf)",
                          snap.rewind.ringOldestFrame,
                          snap.curFrame,
                          snap.rewind.usedMb,
                          snap.rewind.budgetMb,
                          static_cast<unsigned>(snap.rewind.keyframeCount));
        } else {
            std::snprintf(rwBuf, sizeof(rwBuf), "RW [--]  %u/%u MB",
                          snap.rewind.usedMb,
                          snap.rewind.budgetMb);
        }
        ui->Text(rwBuf);
    }

    if (snap.totalFrames > 0U && ui->ProgressBar) {
        const float frac = ClampF(
            static_cast<float>(snap.curFrame) / static_cast<float>(snap.totalFrames), 0.0f, 1.0f);
        ui->ProgressBar(frac, { availW, 10.0f }, "", MHW_OVL_COL32(62, 198, 128, 225));
    }

    // Dismissible Rewind Error Banner
    if (snap.rewind.failCount > dismissedRwFailCnt_ && snap.rewind.lastFailLog[0] != '\0') {
        char errBuf[128]{};
        std::snprintf(errBuf, sizeof(errBuf), "RW ERR #%u: %s",
                      snap.rewind.failCount, snap.rewind.lastFailLog);
        if (ui->TextColored) {
            ui->TextColored(MHW_OVL_COL32(255, 110, 110, 255), errBuf);
        } else if (ui->Text) {
            ui->Text(errBuf);
        }
        if (ui->SameLine && ui->SmallButton) {
            ui->SameLine(0.0f, 6.0f);
            if (ui->SmallButton("Dismiss##tas_rw_err_dismiss")) {
                dismissedRwFailCnt_ = snap.rewind.failCount;
            }
        }
    }

    // ---- 6-Button Sub-View Bar (2 rows of 3) ----
    if (ui->Button) {
        struct SubViewBtn {
            const char*       label;
            TasOverlaySubView view;
        };
        constexpr SubViewBtn kBtns[6] = {
            { "Play##tas_sv_play",     TasOverlaySubView::Play   },
            { "Step##tas_sv_step",     TasOverlaySubView::Step   },
            { "Frames##tas_sv_frames", TasOverlaySubView::Frames },
            { "RNG##tas_sv_rng",       TasOverlaySubView::Rng    },
            { "Info##tas_sv_info",     TasOverlaySubView::Info   },
            { "Config##tas_sv_config", TasOverlaySubView::Config }
        };
        for (int i = 0; i < 6; ++i) {
            if ((i % 3) != 0 && ui->SameLine) ui->SameLine(0.0f, gap);
            const bool active = (activeSubView_ == kBtns[i].view);
            if (ui->PushStyleColor && active) {
                ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(36, 126, 184, 240));
            }
            if (ui->Button(kBtns[i].label, { btn3W, 0.0f })) {
                activeSubView_ = kBtns[i].view;
            }
            if (ui->PopStyleColor && active) {
                ui->PopStyleColor(1);
            }
        }
    }
    if (ui->Separator) ui->Separator();

    // ---- Sub-View Dispatch ----
    switch (activeSubView_) {
        case TasOverlaySubView::Play:   DrawSubViewPlay(ctx, snap, studio, availW);   break;
        case TasOverlaySubView::Step:   DrawSubViewStep(ctx, snap, availW);           break;
        case TasOverlaySubView::Frames: DrawSubViewFrames(ctx, snap, studio, availW); break;
        case TasOverlaySubView::Rng:    DrawSubViewRng(ctx, snap, studio, availW);    break;
        case TasOverlaySubView::Info:   DrawSubViewInfo(ctx, snap, availW);           break;
        case TasOverlaySubView::Config: DrawSubViewConfig(ctx, snap, availW);         break;
    }
}

// ============================================================================
//  HUD Layer 1: `"tas.hud.frame"` — `"Frame & Rewind"` (DEFAULT ON, zOrder=10)
// ============================================================================

void TasOverlayUi::RenderFrameHud(const MhwOverlayFrameCtx* ctx) noexcept {
    if (ctx && ctx->api) UpdateInputOwnershipFromCallback(ctx->api, ctx->display);
    float screenW = 0.0f, screenH = 0.0f, scale = 1.0f;
    if (!ValidateHudFrameCtx(ctx, screenW, screenH, scale)) return;

    const MhwOverlayUiApi*   ui   = ctx->api->ui;
    const MhwOverlayDrawApi* draw = ctx->api->draw;
    if (!ui || !ui->BeginHudWidget || !ui->EndHudWidget) return;

    const TasOverlaySnapshot snap = CopySnapshot();
    const bool hasRewindRange =
        (snap.rewind.ringOldestFrame != kTasRewindSlotEmpty) &&
        (snap.rewind.ringNewestFrame != kTasRewindSlotEmpty);
    const bool hasSlots = HasAnyPopulatedSlot(snap);
    const bool hasCheckpoints = hasRewindRange || (snap.rewind.keyframeCount > 0U) || hasSlots;
    const bool tasActive =
        (static_cast<EngineMode>(snap.mode) != EngineMode::Idle) ||
        (snap.totalFrames > 0U) ||
        hasCheckpoints;

    const bool inQuest =
        (snap.tel.hasQuestTimer != 0U) ||
        (snap.tel.questElapsedTicks > 0) ||
        (snap.tel.hasMonster != 0U && std::isfinite(snap.tel.emMaxHp) && snap.tel.emMaxHp > 0.0f) ||
        (snap.biqStage == 2U);

    // Completely idle on Title / Hub with no tape & no rewind checkpoints: emit 0 vertices
    if (!tasActive && !inQuest) {
        return;
    }

    const MhwOvlVec2 pos   = { screenW * 0.5f, 10.0f * scale };
    const MhwOvlVec2 pivot = { 0.5f, 0.0f };

    // Live hunting in a quest without an active tape: ultra-clean single-line frame counter
    if (!tasActive) {
        std::uint64_t liveFrame = 0ULL;
        if (snap.tel.hasQuestTimer != 0U || snap.tel.questElapsedTicks > 0) {
            liveFrame = (snap.tel.questElapsedTicks > 0)
                ? static_cast<std::uint64_t>(snap.tel.questElapsedTicks)
                : 0ULL;
        } else if (snap.simTickCounter > 0ULL) {
            liveFrame = snap.simTickCounter;
        } else {
            liveFrame = static_cast<std::uint64_t>(snap.tel.wallFrame);
        }

        if (!ui->BeginHudWidget("##tas_hud_frame", pos, pivot, 0.58f, MHW_OVL_HUD_COMPACT_PADDING)) {
            return;
        }
        char liveBuf[48]{};
        std::snprintf(liveBuf, sizeof(liveBuf), "F %llu", static_cast<unsigned long long>(liveFrame));
        if (ui->TextColored) {
            ui->TextColored(MHW_OVL_COL32(236, 244, 255, 255), liveBuf);
        } else if (ui->Text) {
            ui->Text(liveBuf);
        }
        ui->EndHudWidget();
        return;
    }

    if (!ui->BeginHudWidget("##tas_hud_frame", pos, pivot, 0.72f, MHW_OVL_HUD_COMPACT_PADDING)) {
        return;
    }

    // Line 1: Mode Pill + Frame Counter + Rewind/Slow-Mo indicators
    const ModeVisual mv = ClassifyModeVisual(snap, /*verbosePaused=*/false);
    if (ui->StatusPill) ui->StatusPill(mv.label, mv.fill, mv.border, mv.text);
    if (ui->StatusPill && ui->SameLine) {
        if ((snap.flags & kShmFlagFreeCamSimTainted) != 0U) {
            ui->SameLine(0.0f, 6.0f);
            ui->StatusPill("FC:VIEW", MHW_OVL_COL32(158, 102, 24, 225), MHW_OVL_COL32(255, 198, 76, 255), MHW_OVL_COL32(255, 250, 236, 255));
        } else if ((snap.flags & kShmFlagFreeCamDetached) != 0U) {
            ui->SameLine(0.0f, 6.0f);
            ui->StatusPill("FREECAM", MHW_OVL_COL32(24, 118, 138, 225), MHW_OVL_COL32(92, 228, 248, 255), MHW_OVL_COL32(238, 254, 255, 255));
        }
    }
    if (ui->SameLine && ui->Text) {
        ui->SameLine(0.0f, 8.0f);
        char topLine[128]{};
        int off = 0;
        if (snap.totalFrames > 0U) {
            off = std::snprintf(topLine, sizeof(topLine), "F %u / %u", snap.curFrame, snap.totalFrames);
        } else {
            off = std::snprintf(topLine, sizeof(topLine), "F %u", snap.curFrame);
        }
        if (off > 0 && static_cast<std::size_t>(off) < sizeof(topLine) && hasRewindRange) {
            off += std::snprintf(topLine + off, sizeof(topLine) - static_cast<std::size_t>(off),
                                 "  |  RW [%u..%u]",
                                 snap.rewind.ringOldestFrame, snap.curFrame);
        }
        if (off > 0 && static_cast<std::size_t>(off) < sizeof(topLine) && snap.slowFactor > 1U) {
            (void)std::snprintf(topLine + off, sizeof(topLine) - static_cast<std::size_t>(off),
                                "  |  1/%u", snap.slowFactor);
        }
        ui->Text(topLine);
    }

    // Line 2: 2D Timeline Track + Green Rewind Bar + Playhead + Golden Diamond Slot Markers
    const float barW = 280.0f * scale;
    const float barH = 12.0f * scale;

    std::uint32_t spanMax = snap.totalFrames;
    if (snap.curFrame > spanMax) spanMax = snap.curFrame;
    if (hasRewindRange && snap.rewind.ringNewestFrame > spanMax) {
        spanMax = snap.rewind.ringNewestFrame;
    }
    for (std::size_t i = 0U; i < kTasRewindSlotCount; ++i) {
        if (snap.rewind.slotFrames[i] != kTasRewindSlotEmpty && snap.rewind.slotFrames[i] > spanMax) {
            spanMax = snap.rewind.slotFrames[i];
        }
    }
    if (spanMax == 0U) spanMax = 1U;

    const float curFrac = ClampF(
        static_cast<float>(snap.curFrame) / static_cast<float>(spanMax), 0.0f, 1.0f);

    const MhwOvlVec2 pMin = ui->GetCursorScreenPos ? ui->GetCursorScreenPos() : MhwOvlVec2{ pos.x - barW * 0.5f, pos.y + 24.0f * scale };
    if (ui->ProgressBar) {
        ui->ProgressBar(curFrac, { barW, barH }, "", MHW_OVL_COL32(34, 42, 56, 220));
    }

    if (draw) {
        const float op = ctx->layerOpacity;
        const MhwOvlVec2 pMax = { pMin.x + barW, pMin.y + barH };
        const float round = 3.0f * scale;

        if (draw->AddRectFilled) {
            draw->AddRectFilled(kMhwOverlayDrawTargetWindow, pMin, pMax,
                                ScaleColAlpha(MHW_OVL_COL32(22, 26, 36, 235), op), round);
        }
        if (draw->AddRectFilled && curFrac > 0.001f) {
            draw->AddRectFilled(kMhwOverlayDrawTargetWindow,
                                pMin,
                                { pMin.x + barW * curFrac, pMax.y },
                                ScaleColAlpha(MHW_OVL_COL32(52, 92, 138, 175), op),
                                round);
        }
        if (draw->AddRectFilled && hasRewindRange) {
            const float rwStart = ClampF(
                static_cast<float>(snap.rewind.ringOldestFrame) / static_cast<float>(spanMax), 0.0f, 1.0f);
            const float rwEnd = ClampF(
                static_cast<float>(snap.curFrame) / static_cast<float>(spanMax), rwStart, 1.0f);
            const float x1 = pMin.x + barW * rwStart;
            const float x2 = std::max(x1 + 2.0f * scale, pMin.x + barW * rwEnd);
            draw->AddRectFilled(kMhwOverlayDrawTargetWindow,
                                { x1, pMin.y + 1.0f },
                                { std::min(x2, pMax.x), pMax.y - 1.0f },
                                ScaleColAlpha(MHW_OVL_COL32(46, 214, 124, 235), op),
                                2.0f * scale);
        }
        if (draw->AddRect) {
            draw->AddRect(kMhwOverlayDrawTargetWindow, pMin, pMax,
                          ScaleColAlpha(MHW_OVL_COL32(118, 132, 156, 210), op), round, 1.0f);
        }
        if (draw->AddLine) {
            const float cx = pMin.x + barW * curFrac;
            draw->AddLine(kMhwOverlayDrawTargetWindow,
                          { cx, pMin.y - 1.0f },
                          { cx, pMax.y + 1.0f },
                          ScaleColAlpha(MHW_OVL_COL32(255, 255, 255, 250), op),
                          2.0f * scale);
        }

        const float midY = (pMin.y + pMax.y) * 0.5f;
        const float diaR = 5.0f * scale;
        const MhwOvlCol32 goldFill = ScaleColAlpha(MHW_OVL_COL32(255, 206, 56, 255), op);
        const MhwOvlCol32 goldOut  = ScaleColAlpha(MHW_OVL_COL32(38, 28, 8, 240), op);
        for (std::size_t i = 0U; i < kTasRewindSlotCount; ++i) {
            const std::uint32_t sf = snap.rewind.slotFrames[i];
            if (sf == kTasRewindSlotEmpty) continue;
            const float sfFrac = ClampF(
                static_cast<float>(sf) / static_cast<float>(spanMax), 0.0f, 1.0f);
            DrawDiamond(draw, kMhwOverlayDrawTargetWindow,
                        { pMin.x + barW * sfFrac, midY }, diaR, goldFill, goldOut);
        }
    }

    ui->EndHudWidget();
}

// ============================================================================
//  HUD Layer 2: `"tas.hud.combat_hp"` — `"Monster HP & Gauge"` (DEFAULT ON, zOrder=11)
// ============================================================================

void TasOverlayUi::RenderCombatHpHud(const MhwOverlayFrameCtx* ctx) noexcept {
    if (ctx && ctx->api) UpdateInputOwnershipFromCallback(ctx->api, ctx->display);
    float screenW = 0.0f, screenH = 0.0f, scale = 1.0f;
    if (!ValidateHudFrameCtx(ctx, screenW, screenH, scale)) return;

    const MhwOverlayUiApi* ui = ctx->api->ui;
    if (!ui || !ui->BeginHudWidget || !ui->EndHudWidget) return;

    const TasOverlaySnapshot snap = CopySnapshot();
    if (snap.tel.hasTelemetry == 0U || snap.tel.hasMonster == 0U ||
        !std::isfinite(snap.tel.emMaxHp) || snap.tel.emMaxHp <= 0.0f) {
        return;
    }

    const MhwOvlVec2 pos   = { screenW - 14.0f * scale, 44.0f * scale };
    const MhwOvlVec2 pivot = { 1.0f, 0.0f };
    if (!ui->BeginHudWidget("##tas_hud_combat_hp", pos, pivot, 0.72f, MHW_OVL_HUD_COMPACT_PADDING)) {
        return;
    }

    const float curHp  = ClampF(snap.tel.emCurHp, 0.0f, snap.tel.emMaxHp);
    const float hpFrac = ClampF(curHp / snap.tel.emMaxHp, 0.0f, 1.0f);
    const float hpPct  = hpFrac * 100.0f;

    char hpLine[128]{};
    if (snap.tel.hasFatalis != 0U && snap.tel.emPhase >= 0) {
        std::snprintf(hpLine, sizeof(hpLine), "HP %.0f / %.0f (%.1f%%)  P%d",
                      static_cast<double>(curHp),
                      static_cast<double>(snap.tel.emMaxHp),
                      static_cast<double>(hpPct),
                      snap.tel.emPhase + 1);
    } else {
        std::snprintf(hpLine, sizeof(hpLine), "HP %.0f / %.0f (%.1f%%)",
                      static_cast<double>(curHp),
                      static_cast<double>(snap.tel.emMaxHp),
                      static_cast<double>(hpPct));
    }
    if (ui->TextColored) {
        ui->TextColored(MHW_OVL_COL32(246, 248, 252, 255), hpLine);
    } else if (ui->Text) {
        ui->Text(hpLine);
    }

    MhwOvlCol32 hpBarCol = MHW_OVL_COL32(58, 208, 122, 235);
    if (hpFrac <= 0.25f) {
        hpBarCol = MHW_OVL_COL32(228, 72, 72, 240);
    } else if (hpFrac <= 0.50f) {
        hpBarCol = MHW_OVL_COL32(236, 174, 52, 235);
    }
    if (ui->ProgressBar) {
        ui->ProgressBar(hpFrac, { 240.0f * scale, 10.0f * scale }, "", hpBarCol);
    }

    const bool hasHeadBrk =
        (std::isfinite(snap.tel.emHeadBreakMaxHp) && snap.tel.emHeadBreakMaxHp > 0.0f) ||
        (std::isfinite(snap.tel.emHeadBreakCurHp) && snap.tel.emHeadBreakCurHp > 0.0f) ||
        (snap.tel.emHeadBreakCount > 0);
    const bool hasHeadFl =
        (std::isfinite(snap.tel.emHeadFlinchMaxHp) && snap.tel.emHeadFlinchMaxHp > 0.0f) ||
        (std::isfinite(snap.tel.emHeadFlinchCurHp) && snap.tel.emHeadFlinchCurHp > 0.0f) ||
        (snap.tel.emHeadFlinchCount > 0);
    if (hasHeadBrk || hasHeadFl) {
        char partLine[128]{};
        int off = 0;
        if (hasHeadBrk) {
            if (snap.tel.emHeadBreakMaxHp > 0.0f) {
                off += std::snprintf(partLine + off, sizeof(partLine) - static_cast<std::size_t>(off),
                                     "Head Brk %d (%.0f/%.0f)",
                                     snap.tel.emHeadBreakCount,
                                     static_cast<double>(ClampF(snap.tel.emHeadBreakCurHp, 0.0f, snap.tel.emHeadBreakMaxHp)),
                                     static_cast<double>(snap.tel.emHeadBreakMaxHp));
            } else {
                off += std::snprintf(partLine + off, sizeof(partLine) - static_cast<std::size_t>(off),
                                     "Head Brk %d (%.0f)",
                                     snap.tel.emHeadBreakCount,
                                     static_cast<double>(std::max(0.0f, snap.tel.emHeadBreakCurHp)));
            }
        }
        if (hasHeadFl && static_cast<std::size_t>(off) < sizeof(partLine)) {
            const char* sep = (off > 0) ? " | " : "";
            if (snap.tel.emHeadFlinchMaxHp > 0.0f) {
                (void)std::snprintf(partLine + off, sizeof(partLine) - static_cast<std::size_t>(off),
                                    "%sFlinch %.0f/%.0f",
                                    sep,
                                    static_cast<double>(ClampF(snap.tel.emHeadFlinchCurHp, 0.0f, snap.tel.emHeadFlinchMaxHp)),
                                    static_cast<double>(snap.tel.emHeadFlinchMaxHp));
            } else {
                (void)std::snprintf(partLine + off, sizeof(partLine) - static_cast<std::size_t>(off),
                                    "%sFlinch %.0f",
                                    sep,
                                    static_cast<double>(std::max(0.0f, snap.tel.emHeadFlinchCurHp)));
            }
        }
        if (partLine[0] != '\0') {
            if (ui->TextColored) {
                ui->TextColored(MHW_OVL_COL32(255, 224, 162, 255), partLine);
            } else if (ui->Text) {
                ui->Text(partLine);
            }
        }
    }

    if (snap.tel.hasPlayer != 0U) {
        char gaugeLine[128]{};
        int off = 0;
        if (std::isfinite(snap.tel.plMaxStamina) && snap.tel.plMaxStamina > 0.0f) {
            off += std::snprintf(gaugeLine + off, sizeof(gaugeLine) - static_cast<std::size_t>(off),
                                 "Sta %.0f/%.0f",
                                 static_cast<double>(ClampF(snap.tel.plCurStamina, 0.0f, snap.tel.plMaxStamina)),
                                 static_cast<double>(snap.tel.plMaxStamina));
        }
        if (std::isfinite(snap.tel.frostcraftGauge) &&
            (snap.tel.frostcraftGauge > 0.0f || snap.tel.frostcraftTier > 0) &&
            static_cast<std::size_t>(off) < sizeof(gaugeLine)) {
            const char* sep = (off > 0) ? " | " : "";
            off += std::snprintf(gaugeLine + off, sizeof(gaugeLine) - static_cast<std::size_t>(off),
                                 "%sFC %.0f%%",
                                 sep,
                                 static_cast<double>(ClampF(snap.tel.frostcraftGauge, 0.0f, 100.0f)));
        }
        if (snap.tel.hasGsWeapon != 0U && snap.tel.gsChargeLevel > 0 &&
            static_cast<std::size_t>(off) < sizeof(gaugeLine)) {
            const char* sep = (off > 0) ? " | " : "";
            (void)std::snprintf(gaugeLine + off, sizeof(gaugeLine) - static_cast<std::size_t>(off),
                                "%sChg %d",
                                sep,
                                snap.tel.gsChargeLevel);
        }
        if (gaugeLine[0] != '\0') {
            if (ui->TextColored) {
                ui->TextColored(MHW_OVL_COL32(198, 232, 255, 255), gaugeLine);
            } else if (ui->Text) {
                ui->Text(gaugeLine);
            }
        }
    }

    ui->EndHudWidget();
}

// ============================================================================
//  HUD Layer 3: `"tas.hud.monster_act"` — `"Monster Action"` (DEFAULT OFF, zOrder=12)
// ============================================================================

void TasOverlayUi::RenderMonsterActHud(const MhwOverlayFrameCtx* ctx) noexcept {
    if (ctx && ctx->api) UpdateInputOwnershipFromCallback(ctx->api, ctx->display);
    float screenW = 0.0f, screenH = 0.0f, scale = 1.0f;
    if (!ValidateHudFrameCtx(ctx, screenW, screenH, scale)) return;

    const MhwOverlayUiApi* ui = ctx->api->ui;
    if (!ui || !ui->BeginHudWidget || !ui->EndHudWidget) return;

    const TasOverlaySnapshot snap = CopySnapshot();
    if (snap.tel.hasTelemetry == 0U || (snap.tel.hasPlayer == 0U && snap.tel.hasMonster == 0U)) {
        return;
    }

    const bool inQuestOrCombat =
        (snap.tel.hasMonster != 0U) ||
        (snap.tel.hasQuestTimer != 0U) ||
        (snap.tel.questElapsedTicks > 0) ||
        (snap.biqStage == 2U) ||
        (static_cast<EngineMode>(snap.mode) != EngineMode::Idle);
    if (!inQuestOrCombat) {
        return;
    }

    const MhwOverlayLayerHandle combatH = layerCombatHp_.load(std::memory_order_acquire);
    const bool combatVisible =
        (combatH != MHW_OVERLAY_INVALID_HANDLE) &&
        ctx->api->layers && ctx->api->layers->IsLayerVisible &&
        ctx->api->layers->IsLayerVisible(combatH) &&
        (snap.tel.hasMonster != 0U) &&
        std::isfinite(snap.tel.emMaxHp) && (snap.tel.emMaxHp > 0.0f);
    const float topY = combatVisible ? (136.0f * scale) : (44.0f * scale);

    const MhwOvlVec2 pos   = { screenW - 14.0f * scale, topY };
    const MhwOvlVec2 pivot = { 1.0f, 0.0f };
    if (!ui->BeginHudWidget("##tas_hud_monster_act", pos, pivot, 0.72f, MHW_OVL_HUD_COMPACT_PADDING)) {
        return;
    }

    if (snap.tel.hasMonster != 0U) {
        char emBuf[160]{};
        const float distM  = snap.tel.distToHeadXZ * 0.01f;
        const float yawDeg = snap.tel.headYawOffsetRad * kRadToDeg;
        const char* wndTag = (snap.tel.emHeadTenderized != 0U) ? " [WND]" : "";
        if (snap.tel.emActSet >= 0) {
            std::snprintf(emBuf, sizeof(emBuf),
                          "EM %d:%d(%.1f) | %.1fm %+.0fd%s",
                          snap.tel.emActSet, snap.tel.emActId,
                          static_cast<double>(snap.tel.emActTime),
                          static_cast<double>(distM), static_cast<double>(yawDeg),
                          wndTag);
        } else {
            std::snprintf(emBuf, sizeof(emBuf),
                          "EM %d(%.1f) | %.1fm %+.0fd%s",
                          snap.tel.emActId,
                          static_cast<double>(snap.tel.emActTime),
                          static_cast<double>(distM), static_cast<double>(yawDeg),
                          wndTag);
        }
        if (ui->TextColored) {
            ui->TextColored(MHW_OVL_COL32(255, 224, 176, 255), emBuf);
        } else if (ui->Text) {
            ui->Text(emBuf);
        }
    }

    if (snap.tel.hasPlayer != 0U) {
        char plBuf[160]{};
        const char* cnlTag = (snap.tel.cancelOpen != 0U) ? " [CNL]" : "";
        const char* invTag = (snap.tel.isInvuln != 0U) ? " [INV]" : "";
        std::snprintf(plBuf, sizeof(plBuf),
                      "PL %d:%d(%.1f) | Cam %.2f/%.2f%s%s",
                      snap.tel.plActSet, snap.tel.plActId,
                      static_cast<double>(snap.tel.plActTime),
                      static_cast<double>(snap.tel.camPitch),
                      static_cast<double>(snap.tel.camYaw),
                      cnlTag, invTag);
        if (ui->TextColored) {
            ui->TextColored(MHW_OVL_COL32(214, 236, 255, 255), plBuf);
        } else if (ui->Text) {
            ui->Text(plBuf);
        }
    }

    ui->EndHudWidget();
}

// ============================================================================
//  HUD Layer 4: `"tas.hud.input_viewer"` — `"Input Viewer"` (DEFAULT OFF, zOrder=13)
// ============================================================================

void TasOverlayUi::RenderInputViewerHud(const MhwOverlayFrameCtx* ctx) noexcept {
    if (ctx && ctx->api) UpdateInputOwnershipFromCallback(ctx->api, ctx->display);
    float screenW = 0.0f, screenH = 0.0f, scale = 1.0f;
    if (!ValidateHudFrameCtx(ctx, screenW, screenH, scale)) return;

    const MhwOverlayDrawApi* draw = ctx->api->draw;
    if (!draw) return;

    const TasOverlaySnapshot snap = CopySnapshot();
    const float op     = ctx->layerOpacity;
    const std::uint32_t target = static_cast<std::uint32_t>(kMhwOverlayDrawTargetBackground);

    const float panelW = 244.0f * scale;
    const float panelH = 108.0f * scale;
    const float margin = 14.0f * scale;
    const float x0     = screenW - panelW - margin;
    const float y0     = screenH - panelH - margin;
    const MhwOvlVec2 pMin = { x0, y0 };
    const MhwOvlVec2 pMax = { x0 + panelW, y0 + panelH };

    if (draw->AddRectFilled) {
        draw->AddRectFilled(target, pMin, pMax,
                            ScaleColAlpha(MHW_OVL_COL32(14, 18, 26, 192), op), 8.0f * scale);
    }
    if (draw->AddRect) {
        draw->AddRect(target, pMin, pMax,
                      ScaleColAlpha(MHW_OVL_COL32(96, 114, 142, 185), op), 8.0f * scale, 1.0f);
    }

    const std::uint32_t liveBtns  = snap.livePad0.on;
    const std::uint32_t latchBtns = (snap.latch.armed != 0U)
        ? (snap.latch.holdPadButtons | snap.latch.pulsePadButtons)
        : 0U;
    const bool latchStick = (snap.latch.armed != 0U) && (snap.latch.hasStick != 0U);

    const float topY = y0 + 7.0f * scale;
    const float rowH = 15.0f * scale;
    DrawPadPill(draw, target, { x0 + 8.0f * scale,   topY }, { x0 + 46.0f * scale,  topY + rowH },
                (liveBtns & kPadBitLT) != 0U, (latchBtns & kPadBitLT) != 0U, snap.livePad0.lt, "LT", scale, op);
    DrawPadPill(draw, target, { x0 + 50.0f * scale,  topY }, { x0 + 82.0f * scale,  topY + rowH },
                (liveBtns & kPadBitLB) != 0U, (latchBtns & kPadBitLB) != 0U, 0.0f, "LB", scale, op);
    DrawPadPill(draw, target, { x0 + 88.0f * scale,  topY }, { x0 + 118.0f * scale, topY + rowH },
                (liveBtns & kPadBitBack) != 0U, (latchBtns & kPadBitBack) != 0U, 0.0f, "BK", scale, op);
    DrawPadPill(draw, target, { x0 + 122.0f * scale, topY }, { x0 + 152.0f * scale, topY + rowH },
                (liveBtns & kPadBitStart) != 0U, (latchBtns & kPadBitStart) != 0U, 0.0f, "ST", scale, op);
    DrawPadPill(draw, target, { x0 + 158.0f * scale, topY }, { x0 + 190.0f * scale, topY + rowH },
                (liveBtns & kPadBitRB) != 0U, (latchBtns & kPadBitRB) != 0U, 0.0f, "RB", scale, op);
    DrawPadPill(draw, target, { x0 + 194.0f * scale, topY }, { x0 + 236.0f * scale, topY + rowH },
                (liveBtns & kPadBitRT) != 0U, (latchBtns & kPadBitRT) != 0U, snap.livePad0.rt, "RT", scale, op);

    const float stickR = 24.0f * scale;
    const float stickY = y0 + 58.0f * scale;
    DrawStickWidget(draw, target, { x0 + 36.0f * scale, stickY }, stickR,
                    snap.livePad0.lx, snap.livePad0.ly,
                    (liveBtns & kPadBitL3) != 0U,
                    latchStick, snap.latch.lx, snap.latch.ly,
                    "L", scale, op);
    DrawStickWidget(draw, target, { x0 + 96.0f * scale, stickY }, stickR,
                    snap.livePad0.rx, snap.livePad0.ry,
                    (liveBtns & kPadBitR3) != 0U,
                    latchStick, snap.latch.rx, snap.latch.ry,
                    "R", scale, op);

    const float dpCx = x0 + 148.0f * scale;
    const float dpCy = y0 + 60.0f * scale;
    const float armW = 9.0f * scale;
    const float armL = 11.0f * scale;
    const float half = armW * 0.5f;
    DrawDpadArm(draw, target, { dpCx - half, dpCy - half - armL }, { dpCx + half, dpCy - half },
                (liveBtns & kPadBitDU) != 0U, (latchBtns & kPadBitDU) != 0U, op);
    DrawDpadArm(draw, target, { dpCx - half, dpCy + half }, { dpCx + half, dpCy + half + armL },
                (liveBtns & kPadBitDD) != 0U, (latchBtns & kPadBitDD) != 0U, op);
    DrawDpadArm(draw, target, { dpCx - half - armL, dpCy - half }, { dpCx - half, dpCy + half },
                (liveBtns & kPadBitDL) != 0U, (latchBtns & kPadBitDL) != 0U, op);
    DrawDpadArm(draw, target, { dpCx + half, dpCy - half }, { dpCx + half + armL, dpCy + half },
                (liveBtns & kPadBitDR) != 0U, (latchBtns & kPadBitDR) != 0U, op);

    const float fbCx = x0 + 206.0f * scale;
    const float fbCy = y0 + 60.0f * scale;
    const float fbSp = 17.5f * scale;
    const float fbR  = 9.5f * scale;
    DrawFaceBtn(draw, target, { fbCx,        fbCy - fbSp }, fbR,
                (liveBtns & kPadBitY) != 0U, (latchBtns & kPadBitY) != 0U,
                MHW_OVL_COL32(246, 198, 62, 240), "Y", scale, op);
    DrawFaceBtn(draw, target, { fbCx - fbSp, fbCy        }, fbR,
                (liveBtns & kPadBitX) != 0U, (latchBtns & kPadBitX) != 0U,
                MHW_OVL_COL32(72, 168, 255, 240), "X", scale, op);
    DrawFaceBtn(draw, target, { fbCx + fbSp, fbCy        }, fbR,
                (liveBtns & kPadBitB) != 0U, (latchBtns & kPadBitB) != 0U,
                MHW_OVL_COL32(242, 82, 88, 240), "B", scale, op);
    DrawFaceBtn(draw, target, { fbCx,        fbCy + fbSp }, fbR,
                (liveBtns & kPadBitA) != 0U, (latchBtns & kPadBitA) != 0U,
                MHW_OVL_COL32(82, 224, 128, 240), "A", scale, op);
}

} // namespace tas
