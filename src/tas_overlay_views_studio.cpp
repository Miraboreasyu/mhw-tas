// ============================================================================
//  MHW:I 15.23 Standalone TAS — In-Game Overlay Sub-Views:
//  `Frames`, `RNG`, `Info`, `Config`
//  - Runs strictly on `RenderingThread` inside `mhw_overlay` tab callback.
//  - Reads ONLY `TasOverlaySnapshot` / `TasOverlayStudioSnap`.
//  - Dispatches EVERY mutation exclusively via `TasEngine::EnqueueUiCmd`.
// ============================================================================
#include "tas_overlay_ui.h"
#include "tas_engine.h"
#include "tas_telemetry.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace tas {
namespace {

constexpr float kRadToDegLocal = 57.2957795f;

inline float ClampF(float v, float lo, float hi) noexcept {
    if (!std::isfinite(v)) return lo;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

void FormatCompactPadBits(std::uint32_t on, char* outBuf, std::size_t cap) noexcept {
    if (!outBuf || cap == 0U) return;
    outBuf[0] = '\0';
    struct BitTag { std::uint32_t bit; const char* tag; };
    constexpr BitTag kTags[] = {
        { kPadBitY, "Y" }, { kPadBitB, "B" }, { kPadBitA, "A" }, { kPadBitX, "X" },
        { kPadBitLB, "LB" }, { kPadBitRB, "RB" }, { kPadBitLT, "LT" }, { kPadBitRT, "RT" },
        { kPadBitDU, "U" }, { kPadBitDD, "D" }, { kPadBitDL, "L" }, { kPadBitDR, "R" },
        { kPadBitStart, "ST" }, { kPadBitBack, "BK" }, { kPadBitL3, "L3" }, { kPadBitR3, "R3" }
    };
    int off = 0;
    for (const auto& t : kTags) {
        if ((on & t.bit) != 0U) {
            if (off > 0 && static_cast<std::size_t>(off) + 1U < cap) {
                outBuf[off++] = ' ';
            }
            const int n = std::snprintf(outBuf + off, cap - static_cast<std::size_t>(off), "%s", t.tag);
            if (n > 0) off += n;
            if (static_cast<std::size_t>(off) >= cap - 1U) break;
        }
    }
    if (outBuf[0] == '\0') {
        std::snprintf(outBuf, cap, ".");
    }
}

void FormatCancelMaskBadges(std::uint32_t mask, char* outBuf, std::size_t cap) noexcept {
    if (!outBuf || cap == 0U) return;
    outBuf[0] = '\0';
    struct CnlTag { std::uint32_t bit; const char* tag; };
    constexpr CnlTag kTags[] = {
        { kCancelMaskChargeY,    "CHG/Y"  },
        { kCancelMaskTackleB,    "TCKL/B" },
        { kCancelMaskRollA,      "ROLL/A" },
        { kCancelMaskSlinger,    "SLING"  },
        { kCancelMaskGuardRT,    "GRD/RT" },
        { kCancelMaskSheatheRB,  "SHTH"   },
        { kCancelMaskYB,         "Y+B"    },
        { kCancelMaskMove,       "MOVE"   },
        { kCancelMaskChargeTurn, "AIM"    },
        { kCancelMaskChargeHold, "HOLD"   }
    };
    int off = 0;
    for (const auto& t : kTags) {
        if ((mask & t.bit) != 0U) {
            const int n = std::snprintf(outBuf + off, cap - static_cast<std::size_t>(off),
                                        "%s%s", (off > 0) ? " " : "", t.tag);
            if (n > 0) off += n;
            if (static_cast<std::size_t>(off) >= cap - 1U) break;
        }
    }
    if (outBuf[0] == '\0') {
        std::snprintf(outBuf, cap, "--");
    }
}

const char* GsChargeTypeName(std::int32_t t) noexcept {
    switch (t) {
        case 0: return "CS";
        case 1: return "SCS";
        case 2: return "TCS";
        default: return "--";
    }
}

} // namespace

// ============================================================================
//  Sub-View 3: `Frames` (Mini Piano-Roll, Single-Frame Editor, Undo/Redo, Markers)
// ============================================================================

void TasOverlayUi::DrawSubViewFrames(const MhwOverlayTabCtx* ctx,
                                     const TasOverlaySnapshot& snap,
                                     const TasOverlayStudioSnap& studio,
                                     float availW) noexcept {
    if (!ctx || !ctx->api || !ctx->api->ui) return;
    const MhwOverlayUiApi* ui = ctx->api->ui;
    TasEngine* eng = engine_;
    auto dispatch = [eng](const TasPendingCmd& cmd) noexcept {
        if (eng) eng->EnqueueUiCmd(cmd);
    };

    const float gap   = 5.0f;
    const float btn2W = (availW - gap) * 0.5f;
    const float btn3W = (availW - gap * 2.0f) / 3.0f;
    const float btn4W = (availW - gap * 3.0f) * 0.25f;

    if (framesFollowPlayhead_) {
        selectedFrame_ = (snap.totalFrames > 0U && snap.curFrame >= snap.totalFrames)
            ? (snap.totalFrames - 1U)
            : snap.curFrame;
    } else if (snap.totalFrames > 0U && selectedFrame_ >= snap.totalFrames) {
        selectedFrame_ = snap.totalFrames - 1U;
    }

    // ---- 1. Header: Follow Playhead + Undo/Redo ----
    if (ui->Checkbox) {
        (void)ui->Checkbox("Follow Playhead##tas_fr_follow", &framesFollowPlayhead_);
    }
    if (ui->Button) {
        char undoLbl[32]{};
        char redoLbl[32]{};
        std::snprintf(undoLbl, sizeof(undoLbl), "Undo (%u)##tas_fr_undo", snap.extra.undoDepth);
        std::snprintf(redoLbl, sizeof(redoLbl), "Redo (%u)##tas_fr_redo", snap.extra.redoDepth);
        if (ui->BeginDisabled) ui->BeginDisabled(snap.extra.undoDepth == 0U);
        if (ui->Button(undoLbl, { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind = TasPendingCmdKind::UndoEdit;
            dispatch(cmd);
        }
        if (ui->EndDisabled) ui->EndDisabled();
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->BeginDisabled) ui->BeginDisabled(snap.extra.redoDepth == 0U);
        if (ui->Button(redoLbl, { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind = TasPendingCmdKind::RedoEdit;
            dispatch(cmd);
        }
        if (ui->EndDisabled) ui->EndDisabled();
    }

    // ---- 2. Mini Piano-Roll Table ([cursor-6 .. cursor+14]) ----
    if (ui->SeparatorText) ui->SeparatorText("Mini Piano-Roll");

    const TasOverlayFrameRow* selectedRow = nullptr;
    if (studio.frameWindow.empty()) {
        if (ui->TextDisabled) ui->TextDisabled("No frames loaded.");
        else if (ui->Text) ui->Text("No frames loaded.");
    } else if (ui->BeginTable && ui->EndTable && ui->TableNextRow && ui->TableNextColumn) {
        const std::uint32_t tblFlags = static_cast<std::uint32_t>(
            kMhwOvlTableRowBg | kMhwOvlTableBordersInnerH | kMhwOvlTableBordersInnerV | kMhwOvlTableSizingStretchProp);
        if (ui->BeginTable("##tas_pianoroll", 5, tblFlags, { availW, 0.0f })) {
            if (ui->TableSetupColumn) {
                ui->TableSetupColumn("F",     kMhwOvlTableColWidthFixed,   62.0f);
                ui->TableSetupColumn("Pad",   kMhwOvlTableColWidthStretch, 1.45f);
                ui->TableSetupColumn("L-Stk", kMhwOvlTableColWidthFixed,   86.0f);
                ui->TableSetupColumn("CAM",   kMhwOvlTableColWidthFixed,   46.0f);
                ui->TableSetupColumn("Mkr",   kMhwOvlTableColWidthStretch, 1.0f);
            }
            if (ui->TableHeadersRow) ui->TableHeadersRow();

            for (const TasOverlayFrameRow& row : studio.frameWindow) {
                const bool isPlayhead = (row.frame == snap.curFrame);
                const bool isSel      = (row.frame == selectedFrame_);
                if (isSel) selectedRow = &row;

                ui->TableNextRow(0.0f);
                if (ui->TableSetBgColor) {
                    if (row.isDesync != 0U) {
                        ui->TableSetBgColor(kMhwOvlTableBgRowBg0, MHW_OVL_COL32(165, 32, 36, 150), -1);
                    } else if (isPlayhead) {
                        ui->TableSetBgColor(kMhwOvlTableBgRowBg0, MHW_OVL_COL32(28, 128, 86, 145), -1);
                    } else if (isSel) {
                        ui->TableSetBgColor(kMhwOvlTableBgRowBg0, MHW_OVL_COL32(42, 92, 168, 140), -1);
                    } else if (row.inGreenzone != 0U) {
                        ui->TableSetBgColor(kMhwOvlTableBgRowBg0, MHW_OVL_COL32(26, 78, 52, 80), -1);
                    }
                }

                if (ui->TableNextColumn()) {
                    char fLbl[24]{};
                    std::snprintf(fLbl, sizeof(fLbl), "%s%u##pr_f_%u",
                                  isPlayhead ? ">" : "", row.frame, row.frame);
                    if (ui->Selectable) {
                        if (ui->Selectable(fLbl, isSel, kMhwOvlSelectableSpanAllColumns, { 0.0f, 0.0f })) {
                            selectedFrame_        = row.frame;
                            framesFollowPlayhead_ = false;
                        }
                    } else if (ui->Text) {
                        ui->Text(fLbl);
                    }
                }
                if (ui->TableNextColumn() && ui->Text) {
                    char padStr[40]{};
                    FormatCompactPadBits(row.raw.pad[0].on, padStr, sizeof(padStr));
                    ui->Text(padStr);
                }
                if (ui->TableNextColumn() && ui->Text) {
                    char stkStr[24]{};
                    if (std::fabs(row.raw.pad[0].lx) > 0.02f || std::fabs(row.raw.pad[0].ly) > 0.02f) {
                        std::snprintf(stkStr, sizeof(stkStr), "%.1f,%.1f",
                                      static_cast<double>(row.raw.pad[0].lx),
                                      static_cast<double>(row.raw.pad[0].ly));
                    } else {
                        std::snprintf(stkStr, sizeof(stkStr), ".");
                    }
                    ui->Text(stkStr);
                }
                if (ui->TableNextColumn() && ui->Text) {
                    ui->Text((row.raw.hasCamOverride != 0U) ? "CAM" : ".");
                }
                if (ui->TableNextColumn() && ui->Text) {
                    ui->Text((row.hasMarker != 0U) ? row.markerName : "");
                }
            }
            ui->EndTable();
        }
    }

    // ---- 3. Selected Frame Actions ----
    if (ui->Button) {
        if (ui->Button("Rewind->Sel##tas_fr_rw", { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::RewindTo;
            cmd.argU32   = selectedFrame_;
            cmd.argBool  = false;
            cmd.argBool2 = true;
            dispatch(cmd);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Splice->Sel##tas_fr_splice", { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::RewindTo;
            cmd.argU32   = selectedFrame_;
            cmd.argBool  = true; // spliceAfter
            cmd.argBool2 = true;
            dispatch(cmd);
        }

        if (ui->Button("Ins +1##tas_fr_ins1", { btn4W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::EditInsertFrames;
            cmd.argU32   = selectedFrame_;
            cmd.argU32_2 = 1U;
            dispatch(cmd);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Ins +5##tas_fr_ins5", { btn4W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::EditInsertFrames;
            cmd.argU32   = selectedFrame_;
            cmd.argU32_2 = 5U;
            dispatch(cmd);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Del##tas_fr_del", { btn4W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::EditDeleteFrames;
            cmd.argU32   = selectedFrame_;
            cmd.argU32_2 = 1U;
            dispatch(cmd);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Trunc##tas_fr_trunc", { btn4W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind   = TasPendingCmdKind::EditTruncateFrames;
            cmd.argU32 = selectedFrame_ + 1U;
            dispatch(cmd);
        }
    }

    // ---- 4. Single-Frame Quick Editor ----
    const bool edOpen = ui->CollapsingHeader
        ? ui->CollapsingHeader("Edit Selected Frame##tas_fr_edit_hdr", 0U)
        : true;
    if (edOpen) {
        if (selectedRow && (editLoadedFrame_ != selectedFrame_ || editLoadedGen_ != studio.tapeEditGen)) {
            editFrameDraft_  = selectedRow->raw;
            editLoadedFrame_ = selectedFrame_;
            editLoadedGen_   = studio.tapeEditGen;
        }
        if (ui->Button) {
            struct QuickPad { const char* lbl; std::uint32_t bit; };
            constexpr QuickPad kQPad[8] = {
                { "Y##tas_ef_y", kPadBitY }, { "B##tas_ef_b", kPadBitB },
                { "A##tas_ef_a", kPadBitA }, { "X##tas_ef_x", kPadBitX },
                { "LB##tas_ef_lb", kPadBitLB }, { "RB##tas_ef_rb", kPadBitRB },
                { "LT##tas_ef_lt", kPadBitLT }, { "RT##tas_ef_rt", kPadBitRT }
            };
            for (int i = 0; i < 8; ++i) {
                if ((i % 4) != 0 && ui->SameLine) ui->SameLine(0.0f, gap);
                const bool on = (editFrameDraft_.pad[0].on & kQPad[i].bit) != 0U;
                if (ui->PushStyleColor && on) {
                    ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(190, 140, 28, 235));
                }
                if (ui->Button(kQPad[i].lbl, { btn4W, 0.0f })) {
                    editFrameDraft_.pad[0].on ^= kQPad[i].bit;
                    editFrameDraft_.flags |= kTasFrameFlagHasPad0 | kTasFrameFlagAutoEdges;
                }
                if (ui->PopStyleColor && on) ui->PopStyleColor(1);
            }
        }
        if (ui->SliderFloat) {
            const float editSliderW = availW * 0.58f;
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(editSliderW);
            if (ui->SliderFloat("F L-X##tas_ef_lx", &editFrameDraft_.pad[0].lx, -1.0f, 1.0f, "%.2f")) {
                editFrameDraft_.flags |= kTasFrameFlagHasPad0;
            }
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(editSliderW);
            if (ui->SliderFloat("F L-Y##tas_ef_ly", &editFrameDraft_.pad[0].ly, -1.0f, 1.0f, "%.2f")) {
                editFrameDraft_.flags |= kTasFrameFlagHasPad0;
            }
        }
        bool hasCam = (editFrameDraft_.hasCamOverride != 0U);
        if (ui->Checkbox && ui->Checkbox("Cam Override##tas_ef_cam", &hasCam)) {
            editFrameDraft_.hasCamOverride = hasCam ? 1U : 0U;
            if (hasCam) editFrameDraft_.flags |= kTasFrameFlagHasCam;
            else editFrameDraft_.flags &= static_cast<std::uint8_t>(~kTasFrameFlagHasCam);
        }
        if (hasCam && ui->SliderFloat) {
            const float editSliderW = availW * 0.58f;
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(editSliderW);
            (void)ui->SliderFloat("F Pitch##tas_ef_cp", &editFrameDraft_.camPitch, -80.0f, 80.0f, "%.1f");
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(editSliderW);
            (void)ui->SliderFloat("F Yaw##tas_ef_cy", &editFrameDraft_.camYaw, -180.0f, 180.0f, "%.1f");
        }
        if (ui->Button) {
            if (ui->Button("Apply Frame##tas_fr_apply", { btn2W, 0.0f })) {
                TasPendingCmd cmd{};
                cmd.kind     = TasPendingCmdKind::EditSetFrame;
                cmd.argU32   = selectedFrame_;
                cmd.framePod = editFrameDraft_;
                dispatch(cmd);
            }
            if (ui->SameLine) ui->SameLine(0.0f, gap);
            if (ui->Button("Aim Head->F##tas_fr_aim_head", { btn2W, 0.0f })) {
                TasPendingCmd cmd{};
                cmd.kind     = TasPendingCmdKind::EditAimHead;
                cmd.argU32   = selectedFrame_;
                cmd.argF32   = 0.0f;
                cmd.argBool  = false;
                cmd.argBool2 = false; // apply to frame
                dispatch(cmd);
            }
        }
    }

    // ---- 5. Markers (Add / Jump / FF-To / Delete) ----
    if (ui->SeparatorText) ui->SeparatorText("Markers");

    {
        const float useCurW = ClampF(availW * 0.25f, 84.0f, 136.0f);
        if (ui->InputInt) {
            const float fLblW = ui->CalcTextSize ? ui->CalcTextSize("Frame", 0.0f).x : 44.0f;
            const float fInW  = std::max(100.0f, availW - fLblW - useCurW - gap * 2.0f);
            if (ui->AlignTextToFramePadding) ui->AlignTextToFramePadding();
            if (ui->Text) ui->Text("Frame");
            if (ui->SameLine) ui->SameLine(0.0f, gap);
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(fInW);
            if (ui->InputInt("##tas_mk_f", &markerFrameInput_, 1, 30)) {
                if (markerFrameInput_ < 0) markerFrameInput_ = 0;
            }
            if (ui->SameLine) ui->SameLine(0.0f, gap);
        }
        if (ui->Button && ui->Button("Use Cur##tas_mk_cur", { ui->InputInt ? useCurW : availW, 0.0f })) {
            markerFrameInput_ = static_cast<std::int32_t>(snap.curFrame);
        }

        const float setMkW = ClampF(availW * 0.25f, 84.0f, 136.0f);
        if (ui->InputText) {
            const float mkInW = std::max(100.0f, availW - setMkW - gap);
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(mkInW);
            (void)ui->InputText("##tas_mk_name", markerNameBuf_, sizeof(markerNameBuf_), "Marker name", kMhwOvlInputTextNone);
        }
        if (ui->SameLine && ui->Button) {
            ui->SameLine(0.0f, gap);
            if (ui->Button("Set Mk##tas_mk_set", { setMkW, 0.0f })) {
                const char* nm = (markerNameBuf_[0] != '\0') ? markerNameBuf_ : "mk";
                TasPendingCmd cmd{};
                cmd.kind   = TasPendingCmdKind::SetMarker;
                cmd.argU32 = (markerFrameInput_ > 0) ? static_cast<std::uint32_t>(markerFrameInput_) : 0U;
                cmd.argStr = nm;
                dispatch(cmd);
            }
        }
    }

    if (!studio.markers.empty() && ui->BeginTable && ui->EndTable && ui->TableNextRow && ui->TableNextColumn) {
        const std::uint32_t tblFlags = static_cast<std::uint32_t>(
            kMhwOvlTableRowBg | kMhwOvlTableBordersInnerH | kMhwOvlTableSizingStretchProp);
        if (ui->BeginTable("##tas_markers_tbl", 3, tblFlags, { availW, 0.0f })) {
            if (ui->TableSetupColumn) {
                ui->TableSetupColumn("Frame",   kMhwOvlTableColWidthFixed,   64.0f);
                ui->TableSetupColumn("Name",    kMhwOvlTableColWidthStretch, 1.0f);
                ui->TableSetupColumn("Actions", kMhwOvlTableColWidthFixed,   132.0f);
            }
            if (ui->TableHeadersRow) ui->TableHeadersRow();
            for (std::size_t i = 0U; i < studio.markers.size(); ++i) {
                const TasOverlayMarkerRow& mk = studio.markers[i];
                ui->TableNextRow(0.0f);
                if (ui->PushIdInt) ui->PushIdInt(static_cast<std::int32_t>(i));
                if (ui->TableNextColumn() && ui->Text) {
                    char fBuf[20]{};
                    std::snprintf(fBuf, sizeof(fBuf), "F%u", mk.frame);
                    ui->Text(fBuf);
                }
                if (ui->TableNextColumn() && ui->Text) {
                    ui->Text(mk.name);
                }
                if (ui->TableNextColumn() && ui->SmallButton) {
                    char jLbl[28]{};
                    std::snprintf(jLbl, sizeof(jLbl), "Jmp##tas_mk_jmp_%zu", i);
                    if (ui->SmallButton(jLbl)) {
                        TasPendingCmd cmd{};
                        cmd.kind     = TasPendingCmdKind::RewindTo;
                        cmd.argU32   = mk.frame;
                        cmd.argBool  = false;
                        cmd.argBool2 = true;
                        dispatch(cmd);
                    }
                    if (ui->SameLine) ui->SameLine(0.0f, 6.0f);
                    char ffLbl[28]{};
                    std::snprintf(ffLbl, sizeof(ffLbl), "FF##tas_mk_ff_%zu", i);
                    if (ui->SmallButton(ffLbl)) {
                        TasPendingCmd cmd{};
                        cmd.kind   = TasPendingCmdKind::FfToMarker;
                        cmd.argStr = mk.name;
                        dispatch(cmd);
                    }
                    if (ui->SameLine) ui->SameLine(0.0f, 6.0f);
                    char dLbl[28]{};
                    std::snprintf(dLbl, sizeof(dLbl), "X##tas_mk_del_%zu", i);
                    if (ui->SmallButton(dLbl)) {
                        TasPendingCmd cmd{};
                        cmd.kind   = TasPendingCmdKind::DeleteMarker;
                        cmd.argStr = mk.name;
                        dispatch(cmd);
                    }
                }
                if (ui->PopId) ui->PopId();
            }
            ui->EndTable();
        }
    }
    (void)btn3W;
}

// ============================================================================
//  Sub-View 4: `RNG` (RNG/Sweetspot, MIRA Commands, FP/Desync, Branches/Tapes, Backups)
// ============================================================================

void TasOverlayUi::DrawSubViewRng(const MhwOverlayTabCtx* ctx,
                                  const TasOverlaySnapshot& snap,
                                  const TasOverlayStudioSnap& studio,
                                  float availW) noexcept {
    if (!ctx || !ctx->api || !ctx->api->ui) return;
    const MhwOverlayUiApi* ui = ctx->api->ui;
    TasEngine* eng = engine_;
    auto dispatch = [eng](const TasPendingCmd& cmd) noexcept {
        if (eng) eng->EnqueueUiCmd(cmd);
    };

    const float gap   = 5.0f;
    const float btn2W = (availW - gap) * 0.5f;
    const float btn3W = (availW - gap * 2.0f) / 3.0f;

    // ---- 1. Live RNG / THK / Crit / Sweetspot ----
    if (ui->SeparatorText) ui->SeparatorText("Live RNG & Sweetspot");

    if (ui->Text) {
        char buf[160]{};
        std::snprintf(buf, sizeof(buf), "Mode: %s | Seed: 0x%016llX",
                      TasEngine::RngModeName(snap.rngMode),
                      static_cast<unsigned long long>(snap.masterSeed));
        ui->Text(buf);

        std::snprintf(buf, sizeof(buf), "THK: %s (seq %u) | Crit: %s/%s (seq %u)",
                      (snap.thkPreset[0] != '\0') ? snap.thkPreset : "off",
                      static_cast<unsigned>(snap.fullTel.thkSeq),
                      (snap.critMode[0] != '\0') ? snap.critMode : "vanilla",
                      (snap.critRate[0] != '\0') ? snap.critRate : "auto",
                      static_cast<unsigned>(snap.fullTel.critSeq));
        ui->Text(buf);

        std::snprintf(buf, sizeof(buf), "Sweetspot: %s (sw=%llu nm=%llu mix=%llu cur=%llu)",
                      (snap.sweetspotMode[0] != '\0') ? snap.sweetspotMode : "vanilla",
                      static_cast<unsigned long long>(snap.sweetspotStats.sweetWins),
                      static_cast<unsigned long long>(snap.sweetspotStats.normalWins),
                      static_cast<unsigned long long>(snap.sweetspotStats.mixedTieBreaks),
                      static_cast<unsigned long long>(snap.sweetspotStats.seqCursor));
        ui->Text(buf);
    }

    // Sweetspot Mode Buttons
    if (ui->Button) {
        if (ui->Button("Vanilla##tas_sw_van", { btn3W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind   = TasPendingCmdKind::SetSweetspot;
            cmd.argStr = "vanilla";
            dispatch(cmd);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("1.03x Always##tas_sw_always", { btn3W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind   = TasPendingCmdKind::SetSweetspot;
            cmd.argStr = "always";
            dispatch(cmd);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("1.00x Never##tas_sw_never", { btn3W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind   = TasPendingCmdKind::SetSweetspot;
            cmd.argStr = "never";
            dispatch(cmd);
        }
    }
    {
        const float applySeqW = ClampF(availW * 0.28f, 96.0f, 150.0f);
        if (ui->InputText) {
            const float seqInW = std::max(100.0f, availW - applySeqW - gap);
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(seqInW);
            (void)ui->InputText("##tas_sw_seq_in", sweetspotSeqBuf_, sizeof(sweetspotSeqBuf_), "Seq e.g. 101", kMhwOvlInputTextNone);
        }
        if (ui->SameLine && ui->Button) {
            ui->SameLine(0.0f, gap);
            if (ui->Button("Apply Seq##tas_sw_seq", { applySeqW, 0.0f })) {
                static constexpr const char* kTails[3] = { "loop", "hold", "vanilla" };
                char spec[96]{};
                std::snprintf(spec, sizeof(spec), "seq %s %s",
                              (sweetspotSeqBuf_[0] != '\0') ? sweetspotSeqBuf_ : "1",
                              kTails[std::clamp(sweetspotSeqTail_, 0, 2)]);
                TasPendingCmd cmd{};
                cmd.kind   = TasPendingCmdKind::SetSweetspot;
                cmd.argStr = spec;
                dispatch(cmd);
            }
        }
    }

    // Tape [rng] Header & Apply -> Game
    if (ui->TextDisabled) {
        char tapeRng[160]{};
        std::snprintf(tapeRng, sizeof(tapeRng), "Tape [rng]: seed=%s thk=%s crit=%s sw=%s",
                      snap.extra.tapeHasRngSeed ? "set" : "none",
                      (snap.extra.tapeRngThkPreset[0] != '\0') ? snap.extra.tapeRngThkPreset : "-",
                      (snap.extra.tapeRngCritMode[0] != '\0') ? snap.extra.tapeRngCritMode : "-",
                      (snap.extra.tapeRngSweetspot[0] != '\0') ? snap.extra.tapeRngSweetspot : "vanilla");
        ui->TextDisabled(tapeRng);
    }
    if (ui->Button) {
        if (ui->Button("Apply Tape [rng] -> Game##tas_rng_apply_tape", { availW, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind = TasPendingCmdKind::ApplyTapeRng;
            dispatch(cmd);
        }
        // Quick MIRA RNG presets
        if (ui->Button("THK Off##tas_mira_thk_off", { btn3W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind   = TasPendingCmdKind::ExecMiraCmd;
            cmd.argStr = "thk off";
            dispatch(cmd);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Crit 100%##tas_mira_crit100", { btn3W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind   = TasPendingCmdKind::ExecMiraCmd;
            cmd.argStr = "crit always";
            dispatch(cmd);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Crit Off##tas_mira_crit_off", { btn3W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind   = TasPendingCmdKind::ExecMiraCmd;
            cmd.argStr = "crit vanilla";
            dispatch(cmd);
        }
    }
    {
        const float execBtnW = ClampF(availW * 0.22f, 76.0f, 120.0f);
        if (ui->InputText) {
            const float miraInW = std::max(100.0f, availW - execBtnW - gap);
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(miraInW);
            (void)ui->InputText("##tas_mira_cmd", miraCmdBuf_, sizeof(miraCmdBuf_), "$rng command...", kMhwOvlInputTextNone);
        }
        if (ui->SameLine && ui->Button) {
            ui->SameLine(0.0f, gap);
            if (ui->Button("Exec##tas_mira_exec", { execBtnW, 0.0f }) && miraCmdBuf_[0] != '\0') {
                TasPendingCmd cmd{};
                cmd.kind   = TasPendingCmdKind::ExecMiraCmd;
                cmd.argStr = miraCmdBuf_;
                dispatch(cmd);
            }
        }
    }

    // ---- 2. Fingerprint & Desync ----
    if (ui->SeparatorText) ui->SeparatorText("Fingerprint & Desync");

    const bool hasDiv = (snap.flags & kShmFlagHasDivergence) != 0U && snap.firstDivergence.diverged;
    if (hasDiv) {
        char divBuf[192]{};
        std::snprintf(divBuf, sizeof(divBuf), "DESYNC F%u [%s] mask=0x%X",
                      snap.firstDivergence.frame,
                      DesyncCauseName(snap.firstDivergence.cause),
                      snap.firstDivergence.diffMask);
        if (ui->TextColored) {
            ui->TextColored(MHW_OVL_COL32(255, 108, 108, 255), divBuf);
            if (snap.firstDivergence.message[0] != '\0') {
                ui->TextColored(MHW_OVL_COL32(255, 192, 160, 255), snap.firstDivergence.message);
            }
        } else if (ui->Text) {
            ui->Text(divBuf);
        }
    } else if (ui->Text) {
        char fpStat[96]{};
        std::snprintf(fpStat, sizeof(fpStat), "FP: Rec %u / Ref %u (No Desync)",
                      snap.recFpCount, snap.refFpCount);
        ui->Text(fpStat);
    }

    if (ui->Button) {
        if (ui->Button("Rebaseline .fp##tas_fp_rebaseline", { hasDiv ? btn2W : availW, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind = TasPendingCmdKind::RebaselineFp;
            dispatch(cmd);
        }
        if (hasDiv) {
            if (ui->SameLine) ui->SameLine(0.0f, gap);
            if (ui->Button("Jump Desync##tas_fp_jump", { btn2W, 0.0f })) {
                TasPendingCmd cmd{};
                cmd.kind     = TasPendingCmdKind::RewindTo;
                cmd.argU32   = snap.firstDivergence.frame;
                cmd.argBool  = false;
                cmd.argBool2 = true;
                dispatch(cmd);
            }
        }
    }

    // Collapsible Recent 16 FP Ring
    const bool fpOpen = ui->CollapsingHeader
        ? ui->CollapsingHeader("Recent FP Ring##tas_fp_ring_hdr", 0U)
        : false;
    if (fpOpen && studio.fpRecentCount > 0U && ui->BeginTable && ui->EndTable && ui->TableNextRow && ui->TableNextColumn) {
        const std::uint32_t tblFlags = static_cast<std::uint32_t>(
            kMhwOvlTableRowBg | kMhwOvlTableBordersInnerH | kMhwOvlTableBordersInnerV | kMhwOvlTableSizingStretchProp);
        if (ui->BeginTable("##tas_fp_ring_tbl", 5, tblFlags, { availW, 0.0f })) {
            if (ui->TableSetupColumn) {
                ui->TableSetupColumn("Frame", kMhwOvlTableColWidthFixed,   62.0f);
                ui->TableSetupColumn("PlAct", kMhwOvlTableColWidthFixed,   68.0f);
                ui->TableSetupColumn("EmHP",  kMhwOvlTableColWidthStretch, 1.0f);
                ui->TableSetupColumn("EmAct", kMhwOvlTableColWidthFixed,   64.0f);
                ui->TableSetupColumn("Hash",  kMhwOvlTableColWidthFixed,   88.0f);
            }
            if (ui->TableHeadersRow) ui->TableHeadersRow();
            const std::uint32_t cnt = (studio.fpRecentCount <= kOverlayRecentFpMax) ? studio.fpRecentCount : static_cast<std::uint32_t>(kOverlayRecentFpMax);
            for (std::uint32_t i = 0U; i < cnt; ++i) {
                const TasDesyncFingerprint& fp = studio.recentFps[i];
                ui->TableNextRow(0.0f);
                char b[32]{};
                if (ui->TableNextColumn() && ui->Text) { std::snprintf(b, sizeof(b), "%u", fp.frame); ui->Text(b); }
                if (ui->TableNextColumn() && ui->Text) { std::snprintf(b, sizeof(b), "%u:%u", static_cast<unsigned>(fp.plActSet), static_cast<unsigned>(fp.plActId)); ui->Text(b); }
                if (ui->TableNextColumn() && ui->Text) { std::snprintf(b, sizeof(b), "%.0f", static_cast<double>(fp.emCurHp)); ui->Text(b); }
                if (ui->TableNextColumn() && ui->Text) { std::snprintf(b, sizeof(b), "%u", static_cast<unsigned>(fp.emActId)); ui->Text(b); }
                if (ui->TableNextColumn() && ui->Text) { std::snprintf(b, sizeof(b), "%08X", fp.stateHash32); ui->Text(b); }
            }
            ui->EndTable();
        }
    }

    // ---- 3. Branches, Tapes & Rolling Backups ----
    if (ui->SeparatorText) ui->SeparatorText("Branches & Tapes");

    {
        const float actBtnW = ClampF(availW * 0.18f, 66.0f, 102.0f);
        if (ui->InputText) {
            const float forkInW = std::max(88.0f, availW - (actBtnW * 2.0f) - (gap * 2.0f));
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(forkInW);
            (void)ui->InputText("##tas_fork_name", forkNameBuf_, sizeof(forkNameBuf_), "New / branch name", kMhwOvlInputTextNone);
        }
        if (ui->SameLine && ui->Button) {
            ui->SameLine(0.0f, gap);
            if (ui->Button("Fork##tas_tp_fork", { actBtnW, 0.0f }) && forkNameBuf_[0] != '\0') {
                const std::string clean = TasEngine::SanitizeTapeName(forkNameBuf_);
                if (!clean.empty()) {
                    TasPendingCmd cmd{};
                    cmd.kind   = TasPendingCmdKind::SaveTape;
                    cmd.argStr = clean;
                    dispatch(cmd);
                    TasPendingCmd ref{};
                    ref.kind = TasPendingCmdKind::RefreshTapeList;
                    dispatch(ref);
                }
            }
            ui->SameLine(0.0f, gap);
            if (ui->Button("Ren Cur##tas_tp_ren_cur", { actBtnW, 0.0f }) &&
                forkNameBuf_[0] != '\0' && snap.tapeName[0] != '\0') {
                TasPendingCmd cmd{};
                cmd.kind    = TasPendingCmdKind::RenameTape;
                cmd.argStr  = snap.tapeName;
                cmd.argStr2 = forkNameBuf_;
                dispatch(cmd);
                TasPendingCmd ref{};
                ref.kind = TasPendingCmdKind::RefreshTapeList;
                dispatch(ref);
            }
        }
    }

    if (renamingTape_[0] != '\0') {
        if (ui->TextColored) {
            char renHdr[96]{};
            std::snprintf(renHdr, sizeof(renHdr), "Rename: %s", renamingTape_);
            ui->TextColored(MHW_OVL_COL32(118, 212, 255, 255), renHdr);
        } else if (ui->Text) {
            char renHdr[96]{};
            std::snprintf(renHdr, sizeof(renHdr), "Rename: %s", renamingTape_);
            ui->Text(renHdr);
        }
        const float okBtnW = ClampF(availW * 0.16f, 52.0f, 84.0f);
        if (ui->InputText) {
            const float renInW = std::max(80.0f, availW - (okBtnW * 2.0f) - (gap * 2.0f));
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(renInW);
            (void)ui->InputText("##tas_ren_input", renameTapeBuf_, sizeof(renameTapeBuf_), "New tape name", kMhwOvlInputTextNone);
        }
        if (ui->SameLine && ui->Button) {
            ui->SameLine(0.0f, gap);
            if (ui->Button("OK##tas_tp_ren_ok", { okBtnW, 0.0f }) && renameTapeBuf_[0] != '\0') {
                TasPendingCmd cmd{};
                cmd.kind    = TasPendingCmdKind::RenameTape;
                cmd.argStr  = renamingTape_;
                cmd.argStr2 = renameTapeBuf_;
                dispatch(cmd);
                TasPendingCmd ref{};
                ref.kind = TasPendingCmdKind::RefreshTapeList;
                dispatch(ref);
                renamingTape_[0]  = '\0';
                renameTapeBuf_[0] = '\0';
            }
            ui->SameLine(0.0f, gap);
            if (ui->Button("X##tas_tp_ren_cancel", { okBtnW, 0.0f })) {
                renamingTape_[0]  = '\0';
                renameTapeBuf_[0] = '\0';
            }
        }
    }

    if (ui->Button) {
        const float btn4W = (availW - gap * 3.0f) * 0.25f;
        constexpr const char* kFltLbls[3] = { "All##tas_tp_all", "Manual##tas_tp_man", "Auto##tas_tp_auto" };
        for (int i = 0; i < 3; ++i) {
            if (i > 0 && ui->SameLine) ui->SameLine(0.0f, gap);
            const bool act = (tapeFilterMode_ == i);
            if (ui->PushStyleColor && act) ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(42, 132, 186, 235));
            if (ui->Button(kFltLbls[i], { btn4W, 0.0f })) {
                tapeFilterMode_ = i;
            }
            if (ui->PopStyleColor && act) ui->PopStyleColor(1);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Refresh##tas_tp_refresh", { btn4W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind = TasPendingCmdKind::RefreshTapeList;
            dispatch(cmd);
        }
    }

    if (!studio.tapes.empty() && ui->BeginTable && ui->EndTable && ui->TableNextRow && ui->TableNextColumn) {
        const std::uint32_t tblFlags = static_cast<std::uint32_t>(
            kMhwOvlTableRowBg | kMhwOvlTableBordersInnerH | kMhwOvlTableBordersInnerV | kMhwOvlTableSizingStretchProp);
        if (ui->BeginTable("##tas_tapes_tbl", 4, tblFlags, { availW, 0.0f })) {
            if (ui->TableSetupColumn) {
                ui->TableSetupColumn("Name",    kMhwOvlTableColWidthStretch, 1.5f);
                ui->TableSetupColumn("F / RR",  kMhwOvlTableColWidthFixed,   82.0f);
                ui->TableSetupColumn("HP / HB", kMhwOvlTableColWidthFixed,   88.0f);
                ui->TableSetupColumn("Actions", kMhwOvlTableColWidthFixed,   148.0f);
            }
            if (ui->TableHeadersRow) ui->TableHeadersRow();
            for (std::size_t i = 0U; i < studio.tapes.size(); ++i) {
                const TasOverlayTapeRow& t = studio.tapes[i];
                if (tapeFilterMode_ == 1 && t.isAuto != 0U) continue;
                if (tapeFilterMode_ == 2 && t.isAuto == 0U) continue;
                const bool isActive = (std::strcmp(t.name, snap.tapeName) == 0);
                ui->TableNextRow(0.0f);
                if (ui->PushIdInt) ui->PushIdInt(static_cast<std::int32_t>(i));

                if (ui->TableNextColumn() && ui->Text) {
                    char nmBuf[88]{};
                    if (t.tag[0] != '\0') {
                        std::snprintf(nmBuf, sizeof(nmBuf), "[%s] %s", t.tag, t.name);
                    } else {
                        std::snprintf(nmBuf, sizeof(nmBuf), "%s", t.name);
                    }
                    ui->Text(nmBuf);
                }
                if (ui->TableNextColumn() && ui->Text) {
                    char frBuf[28]{};
                    std::snprintf(frBuf, sizeof(frBuf), "%u/%u", t.totalFrames, t.rerecords);
                    ui->Text(frBuf);
                }
                if (ui->TableNextColumn() && ui->Text) {
                    char hpBuf[28]{};
                    if (t.hasEndEmHp != 0U) {
                        std::snprintf(hpBuf, sizeof(hpBuf), "%.0f/%d", static_cast<double>(t.endEmHp), t.headBreakCount);
                    } else {
                        std::snprintf(hpBuf, sizeof(hpBuf), "--");
                    }
                    ui->Text(hpBuf);
                }
                if (ui->TableNextColumn() && ui->SmallButton) {
                    char lLbl[28]{};
                    std::snprintf(lLbl, sizeof(lLbl), "Load##tas_tp_ld_%zu", i);
                    if (ui->SmallButton(lLbl)) {
                        TasPendingCmd cmd{};
                        cmd.kind   = TasPendingCmdKind::LoadTape;
                        cmd.argStr = t.name;
                        dispatch(cmd);
                        confirmDelTape_[0] = '\0';
                    }
                    if (ui->SameLine) ui->SameLine(0.0f, 5.0f);
                    char rLbl[28]{};
                    std::snprintf(rLbl, sizeof(rLbl), "Ren##tas_tp_ren_%zu", i);
                    if (ui->SmallButton(rLbl)) {
                        std::snprintf(renamingTape_, sizeof(renamingTape_), "%s", t.name);
                        const char* stemSrc = (std::strncmp(t.name, "auto/", 5U) == 0 && t.name[5] != '\0')
                            ? (t.name + 5)
                            : t.name;
                        std::snprintf(renameTapeBuf_, sizeof(renameTapeBuf_), "%s", stemSrc);
                        confirmDelTape_[0] = '\0';
                    }
                    if (!isActive) {
                        if (ui->SameLine) ui->SameLine(0.0f, 5.0f);
                        const bool confirming = (std::strcmp(confirmDelTape_, t.name) == 0);
                        char dLbl[32]{};
                        std::snprintf(dLbl, sizeof(dLbl), "%s##tas_tp_del_%zu", confirming ? "Sure?" : "Del", i);
                        if (ui->SmallButton(dLbl)) {
                            if (confirming) {
                                TasPendingCmd cmd{};
                                cmd.kind   = TasPendingCmdKind::DeleteTape;
                                cmd.argStr = t.name;
                                dispatch(cmd);
                                TasPendingCmd ref{};
                                ref.kind = TasPendingCmdKind::RefreshTapeList;
                                dispatch(ref);
                                confirmDelTape_[0] = '\0';
                            } else {
                                std::snprintf(confirmDelTape_, sizeof(confirmDelTape_), "%s", t.name);
                            }
                        }
                    }
                }
                if (ui->PopId) ui->PopId();
            }
            ui->EndTable();
        }
    }

    // Collapsible Rolling Backups
    const bool bkOpen = ui->CollapsingHeader
        ? ui->CollapsingHeader("Rolling Backups##tas_bk_hdr", 0U)
        : false;
    if (bkOpen) {
        if (studio.backups.empty()) {
            if (ui->TextDisabled) ui->TextDisabled("No backups for active tape.");
        } else if (ui->BeginTable && ui->EndTable && ui->TableNextRow && ui->TableNextColumn) {
            const std::uint32_t tblFlags = static_cast<std::uint32_t>(
                kMhwOvlTableRowBg | kMhwOvlTableBordersInnerH | kMhwOvlTableSizingStretchProp);
            if (ui->BeginTable("##tas_backups_tbl", 3, tblFlags, { availW, 0.0f })) {
                if (ui->TableSetupColumn) {
                    ui->TableSetupColumn("Time",    kMhwOvlTableColWidthStretch, 1.3f);
                    ui->TableSetupColumn("Frames",  kMhwOvlTableColWidthFixed,   84.0f);
                    ui->TableSetupColumn("Actions", kMhwOvlTableColWidthFixed,   82.0f);
                }
                if (ui->TableHeadersRow) ui->TableHeadersRow();
                for (std::size_t i = 0U; i < studio.backups.size(); ++i) {
                    const TasOverlayBackupRow& bk = studio.backups[i];
                    ui->TableNextRow(0.0f);
                    if (ui->PushIdInt) ui->PushIdInt(static_cast<std::int32_t>(i));
                    if (ui->TableNextColumn() && ui->Text) ui->Text(bk.displayTime);
                    if (ui->TableNextColumn() && ui->Text) {
                        char fBuf[24]{};
                        std::snprintf(fBuf, sizeof(fBuf), "%u%s", bk.totalFrames, bk.hasFp ? "+fp" : "");
                        ui->Text(fBuf);
                    }
                    if (ui->TableNextColumn() && ui->SmallButton) {
                        char rLbl[32]{};
                        std::snprintf(rLbl, sizeof(rLbl), "Restore##tas_bk_rest_%zu", i);
                        if (ui->SmallButton(rLbl)) {
                            TasPendingCmd cmd{};
                            cmd.kind   = TasPendingCmdKind::RestoreBackup;
                            cmd.argStr = bk.stem;
                            dispatch(cmd);
                            TasPendingCmd ref{};
                            ref.kind = TasPendingCmdKind::RefreshTapeList;
                            dispatch(ref);
                        }
                    }
                    if (ui->PopId) ui->PopId();
                }
                ui->EndTable();
            }
        }
    }
}

// ============================================================================
//  Sub-View 5: `Info` (Full Studio Telemetry — Pinned Read-Only Friendly!)
// ============================================================================

void TasOverlayUi::DrawSubViewInfo(const MhwOverlayTabCtx* ctx,
                                   const TasOverlaySnapshot& snap,
                                   float availW) noexcept {
    if (!ctx || !ctx->api || !ctx->api->ui) return;
    const MhwOverlayUiApi* ui = ctx->api->ui;
    const TasTelemetrySnapshot& t = snap.fullTel;
    const bool hasTel = (snap.flags & kShmFlagHasTelemetry) != 0U;

    char buf[200]{};

    // ---- 1. Player & Greatsword ----
    if (ui->SeparatorText) ui->SeparatorText("Player & GS");
    if (!hasTel || t.hasPlayer == 0U) {
        if (ui->TextDisabled) ui->TextDisabled("Player telemetry unavailable.");
        else if (ui->Text) ui->Text("Player telemetry unavailable.");
    } else {
        if (ui->Text) {
            std::snprintf(buf, sizeof(buf), "Act: %d:%d (%.1f) | Pos: %.0f, %.0f, %.0f",
                          t.plActSet, t.plActId, static_cast<double>(t.plActTime),
                          static_cast<double>(t.plPos[0]), static_cast<double>(t.plPos[1]), static_cast<double>(t.plPos[2]));
            ui->Text(buf);

            std::snprintf(buf, sizeof(buf), "Cam: P %.2f  Y %.2f | HP %.0f/%.0f | Sta %.0f/%.0f",
                          static_cast<double>(t.camPitch), static_cast<double>(t.camYaw),
                          static_cast<double>(t.plCurHp), static_cast<double>(t.plMaxHp),
                          static_cast<double>(t.plCurStamina), static_cast<double>(t.plMaxStamina));
            ui->Text(buf);
        }

        // Frostcraft bar
        if (ui->ProgressBar && (t.frostcraftGauge > 0.0f || t.frostcraftTier > 0)) {
            std::snprintf(buf, sizeof(buf), "Frostcraft T%d %.0f%%", t.frostcraftTier, static_cast<double>(t.frostcraftGauge));
            ui->ProgressBar(ClampF(t.frostcraftGauge / 100.0f, 0.0f, 1.0f), { availW, 16.0f }, buf, MHW_OVL_COL32(72, 186, 245, 225));
        }

        // GS Charge + Overcharge Margin + Aura/Sharpness
        if (t.hasGsWeapon != 0U) {
            const float safeFps = (snap.targetFps >= 30.0f && snap.targetFps <= 240.0f) ? snap.targetFps : 60.0f;
            const float ocRemF  = (t.gsOverchargeTime > 0.0f) ? ((t.gsOverchargeTime - t.gsChargeTimer) * safeFps) : 0.0f;
            const float chgFrac = (t.gsOverchargeTime > 0.0f) ? ClampF(t.gsChargeTimer / t.gsOverchargeTime, 0.0f, 1.0f) : 0.0f;
            if (ui->ProgressBar) {
                std::snprintf(buf, sizeof(buf), "GS %s Lv%d %.2f/%.2fs (OC %.1fF)",
                              GsChargeTypeName(t.gsChargeType), t.gsChargeLevel,
                              static_cast<double>(t.gsChargeTimer), static_cast<double>(t.gsOverchargeTime),
                              static_cast<double>(ocRemF));
                ui->ProgressBar(chgFrac, { availW, 16.0f }, buf, MHW_OVL_COL32(236, 154, 48, 230));
            }
            if (ui->Text) {
                std::snprintf(buf, sizeof(buf), "Sharp: %d | Aura: %d%s",
                              t.plSharpness, t.gsAuraLevel, (t.gsTcsExFlag != 0U) ? " [TCS-EX]" : "");
                ui->Text(buf);
            }
        }

        // Granular Cancel & PreBuf masks
        char execStr[96]{};
        char bufStr[96]{};
        FormatCancelMaskBadges(t.cancelExecMask, execStr, sizeof(execStr));
        FormatCancelMaskBadges(t.cancelBufMask,  bufStr,  sizeof(bufStr));
        if (ui->TextColored) {
            std::snprintf(buf, sizeof(buf), "Cancel: %s", execStr);
            ui->TextColored((t.cancelExecMask != 0U) ? MHW_OVL_COL32(96, 234, 152, 255) : MHW_OVL_COL32(160, 170, 186, 220), buf);
            std::snprintf(buf, sizeof(buf), "PreBuf: %s", bufStr);
            ui->TextColored((t.cancelBufMask != 0U) ? MHW_OVL_COL32(255, 214, 92, 255) : MHW_OVL_COL32(160, 170, 186, 220), buf);
        }

        // Hitstop & Armor Flags
        if (ui->Text) {
            const char* hsName = (t.hitstopState == 0) ? "FREEZE"
                               : (t.hitstopState == 1) ? "RAMP"
                               : (t.hitstopState == 2) ? "POST" : "OFF";
            std::snprintf(buf, sizeof(buf), "Hitstop: %s (%.2fx, rem %.1fF) |%s%s%s%s",
                          hsName, static_cast<double>(t.hitstopScale), static_cast<double>(t.hitstopRemainingFrames),
                          (t.isInvuln != 0U)     ? " INV" : "",
                          (t.isHyperArmor != 0U) ? " HYP" : "",
                          (t.isSuperArmor != 0U) ? " SUP" : "",
                          (t.isTackle != 0U)     ? " TCKL" : "");
            ui->Text(buf);
        }
    }

    // ---- 2. Target Monster (Universal + Fatalis + ALL Breakable & Flinch/Wound Parts) ----
    if (ui->SeparatorText) ui->SeparatorText("Target Monster");
    if (!hasTel || (t.hasMonster == 0U && t.hasFatalis == 0U)) {
        if (ui->TextDisabled) ui->TextDisabled("No active monster.");
        else if (ui->Text) ui->Text("No active monster.");
    } else {
        const float hpFrac = (t.emMaxHp > 0.0f) ? ClampF(t.emCurHp / t.emMaxHp, 0.0f, 1.0f) : 0.0f;
        if (ui->ProgressBar) {
            std::snprintf(buf, sizeof(buf), "EM%03u HP %.0f/%.0f (%.1f%%)",
                          t.emMonsterId, static_cast<double>(t.emCurHp), static_cast<double>(t.emMaxHp),
                          static_cast<double>(hpFrac * 100.0f));
            MhwOvlCol32 hpCol = (hpFrac <= 0.25f) ? MHW_OVL_COL32(228, 72, 72, 235)
                              : (hpFrac <= 0.50f) ? MHW_OVL_COL32(236, 174, 52, 235)
                                                  : MHW_OVL_COL32(58, 208, 122, 235);
            ui->ProgressBar(hpFrac, { availW, 16.0f }, buf, hpCol);
        }
        if (t.hasFatalis != 0U && ui->TextColored) {
            std::snprintf(buf, sizeof(buf), "Fatalis P%d%s | P1->P2 Nova: %.1f%% | HB: %d",
                          t.emPhase + 1,
                          (t.emFinalMode != 0) ? " [BLUE FLAME]" : "",
                          static_cast<double>(t.emP1ToP2HpPct),
                          t.emHeadBreakCount);
            ui->TextColored((t.emFinalMode != 0) ? MHW_OVL_COL32(102, 198, 255, 255) : MHW_OVL_COL32(255, 206, 136, 255), buf);
        }
        if (ui->Text) {
            std::snprintf(buf, sizeof(buf), "EmAct: %d:%d (%.1f) | launch=%d/%d",
                          t.emActSet, t.emActId, static_cast<double>(t.emActTime),
                          t.emPrevLaunchAct, t.emLastLaunchAct);
            ui->Text(buf);
        }
        if (t.hasHeadBone != 0U && ui->Text) {
            float aimP = 0.0f, aimY = 0.0f;
            const bool hasAim = ComputeFatalisHeadAimAnglesDeg(t, 0.0f, false, aimP, aimY);
            if (hasAim) {
                std::snprintf(buf, sizeof(buf), "P1 Head: 3D=%.0f XZ=%.0f dY=%+.0f Yaw=%+.1fd | Aim(%.1f, %.1f)",
                              static_cast<double>(t.distToHead3D), static_cast<double>(t.distToHeadXZ),
                              static_cast<double>(t.headDeltaY), static_cast<double>(t.headYawOffsetRad * kRadToDegLocal),
                              static_cast<double>(aimP), static_cast<double>(aimY));
            } else {
                std::snprintf(buf, sizeof(buf), "P1 Head: 3D=%.0f XZ=%.0f dY=%+.0f Yaw=%+.1fd",
                              static_cast<double>(t.distToHead3D), static_cast<double>(t.distToHeadXZ),
                              static_cast<double>(t.headDeltaY), static_cast<double>(t.headYawOffsetRad * kRadToDegLocal));
            }
            ui->Text(buf);
        }

        // ALL Breakable Parts [0..15]
        const std::uint32_t brkCnt = (t.emPartBreakCount <= kTasMaxMonsterParts)
            ? static_cast<std::uint32_t>(t.emPartBreakCount)
            : kTasMaxMonsterParts;
        if (brkCnt > 0U) {
            const bool openBrk = ui->CollapsingHeader
                ? ui->CollapsingHeader("Breakable Parts##tas_info_brk", kMhwOvlTreeNodeDefaultOpen)
                : true;
            if (openBrk && ui->ProgressBar) {
                for (std::uint32_t i = 0U; i < brkCnt; ++i) {
                    const TasPartBreakInfo& b = t.emPartsBreak[i];
                    if (b.enabled == 0U && b.maxHp <= 0.0f) continue;
                    const float frac = (b.maxHp > 0.0f) ? ClampF(b.curHp / b.maxHp, 0.0f, 1.0f) : 0.0f;
                    const int pNum = (b.groupIdx >= 0) ? (b.groupIdx + 1) : (b.breakId + 1);
                    if (b.exhausted != 0U) {
                        std::snprintf(buf, sizeof(buf), "P%d Brk %u/%u [DONE]",
                                      pNum, static_cast<unsigned>(b.breakCount), static_cast<unsigned>(b.maxBreaks));
                    } else {
                        std::snprintf(buf, sizeof(buf), "P%d Brk %u/%u (%.0f/%.0f)",
                                      pNum, static_cast<unsigned>(b.breakCount), static_cast<unsigned>(b.maxBreaks),
                                      static_cast<double>(b.curHp), static_cast<double>(b.maxHp));
                    }
                    ui->ProgressBar(frac, { availW, 16.0f }, buf,
                                    (b.exhausted != 0U) ? MHW_OVL_COL32(92, 102, 118, 210) : MHW_OVL_COL32(228, 174, 52, 230));
                }
            }
        }

        // ALL Flinch & Wound Parts [0..15]
        const std::uint32_t flCnt = (t.emPartFlinchCount <= kTasMaxMonsterParts)
            ? static_cast<std::uint32_t>(t.emPartFlinchCount)
            : kTasMaxMonsterParts;
        if (flCnt > 0U) {
            const bool openFl = ui->CollapsingHeader
                ? ui->CollapsingHeader("Flinch & Wound Parts##tas_info_fl", 0U)
                : true;
            if (openFl && ui->ProgressBar) {
                for (std::uint32_t i = 0U; i < flCnt; ++i) {
                    const TasPartFlinchInfo& f = t.emPartsFlinch[i];
                    if (f.enabled == 0U && f.maxHp <= 0.0f) continue;
                    const float frac = (f.maxHp > 0.0f) ? ClampF(f.curHp / f.maxHp, 0.0f, 1.0f) : 0.0f;
                    if (f.tenderized != 0U) {
                        std::snprintf(buf, sizeof(buf), "P%u Fl#%d %.0f/%.0f [TND %.0fs]",
                                      static_cast<unsigned>(i + 1U), f.flinchCount,
                                      static_cast<double>(f.curHp), static_cast<double>(f.maxHp),
                                      static_cast<double>(f.tenderRemSec));
                    } else {
                        std::snprintf(buf, sizeof(buf), "P%u Fl#%d %.0f/%.0f",
                                      static_cast<unsigned>(i + 1U), f.flinchCount,
                                      static_cast<double>(f.curHp), static_cast<double>(f.maxHp));
                    }
                    ui->ProgressBar(frac, { availW, 16.0f }, buf,
                                    (f.tenderized != 0U) ? MHW_OVL_COL32(218, 112, 68, 230) : MHW_OVL_COL32(82, 168, 224, 220));
                }
            }
        }
    }

    // ---- 3. Runtime Diagnostics ----
    if (ui->SeparatorText) ui->SeparatorText("Runtime Diagnostics");
    if (ui->Text) {
        std::snprintf(buf, sizeof(buf), "Hooks: 0x%08X | H0: %s | Thr: %u | Ticks: %llu",
                      snap.installedHookMask,
                      TasEngine::Hook0HealthName(static_cast<Hook0Health>(snap.hook0Health)),
                      snap.liveThreadNum,
                      static_cast<unsigned long long>(snap.simTickCounter));
        ui->Text(buf);

        std::snprintf(buf, sizeof(buf), "FF: %s (%ums) | Target: %.0f | Live: %.1f FPS",
                      FfModeName(static_cast<TasFfMode>(snap.ffMode)),
                      static_cast<unsigned>(snap.ffPreviewMs),
                      static_cast<double>(snap.targetFps),
                      static_cast<double>(snap.liveSimFps));
        ui->Text(buf);

        std::snprintf(buf, sizeof(buf), "FP Rec/Ref: %u/%u | BIQ: %s (act=#%d app=#%d)",
                      snap.recFpCount, snap.refFpCount,
                      ((snap.flags & kShmFlagBiqConnected) != 0U) ? "ON" : "OFF",
                      snap.biqActiveSetId, snap.biqAppliedSetId);
        ui->Text(buf);
    }
    if ((snap.flags & kShmFlagExternalPauseWarn) != 0U && ui->TextColored) {
        ui->TextColored(MHW_OVL_COL32(255, 198, 76, 255), "WARN: External pause detected!");
    }
}

// ============================================================================
//  Sub-View 6: `Config` (Engine Settings, Rewind, HUD Widgets, Hotkeys)
// ============================================================================

void TasOverlayUi::DrawSubViewConfig(const MhwOverlayTabCtx* ctx,
                                     const TasOverlaySnapshot& snap,
                                     float availW) noexcept {
    if (!ctx || !ctx->api || !ctx->api->ui) return;
    const MhwOverlayUiApi* ui = ctx->api->ui;
    TasEngine* eng = engine_;
    auto dispatch = [eng](const TasPendingCmd& cmd) noexcept {
        if (eng) eng->EnqueueUiCmd(cmd);
    };

    const float gap   = 5.0f;
    const float btn2W = (availW - gap) * 0.5f;
    const float btn3W = (availW - gap * 2.0f) / 3.0f;
    const float btn4W = (availW - gap * 3.0f) * 0.25f;

    // ---- 1. Engine Settings ----
    if (ui->SeparatorText) ui->SeparatorText("Engine Settings");

    // Target FPS (presets + custom 30..240 slider / step / direct input)
    {
        const float curFps = (snap.targetFps >= 30.0f && snap.targetFps <= 240.0f) ? snap.targetFps : 60.0f;
        const bool fpsLocked =
            (snap.mode != static_cast<std::uint8_t>(EngineMode::Idle) &&
             snap.mode != static_cast<std::uint8_t>(EngineMode::Paused));
        if (ui->Text) {
            char fpsHdr[64]{};
            if (std::fabs(curFps - std::round(curFps)) < 0.05f) {
                std::snprintf(fpsHdr, sizeof(fpsHdr), "Target FPS: %.0f%s",
                              static_cast<double>(curFps), fpsLocked ? " (Idle/Paused to edit)" : "");
            } else {
                std::snprintf(fpsHdr, sizeof(fpsHdr), "Target FPS: %.2f%s",
                              static_cast<double>(curFps), fpsLocked ? " (Idle/Paused to edit)" : "");
            }
            ui->Text(fpsHdr);
        }

        auto sendTargetFps = [&](float rawFps) noexcept {
            float clamped = rawFps;
            if (clamped < 30.0f) clamped = 30.0f;
            if (clamped > 240.0f) clamped = 240.0f;
            TasPendingCmd cmd{};
            cmd.kind   = TasPendingCmdKind::SetTargetFps;
            cmd.argF32 = clamped;
            dispatch(cmd);
        };

        if (ui->Button) {
            const float btn5W = (availW - gap * 4.0f) * 0.2f;
            constexpr float kFpsVals[9] = {
                30.0f, 60.0f, 90.0f, 120.0f,
                144.0f, 165.0f, 180.0f, 200.0f, 240.0f
            };
            constexpr const char* kFpsLbls[9] = {
                "30##tas_fps_30", "60##tas_fps_60", "90##tas_fps_90", "120##tas_fps_120",
                "144##tas_fps_144", "165##tas_fps_165", "180##tas_fps_180", "200##tas_fps_200", "240##tas_fps_240"
            };
            for (int i = 0; i < 9; ++i) {
                if (i != 0 && i != 4 && ui->SameLine) ui->SameLine(0.0f, gap);
                const float w = (i < 4) ? btn4W : btn5W;
                const bool act = std::fabs(curFps - kFpsVals[i]) < 0.5f;
                if (ui->PushStyleColor && act) ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(42, 132, 186, 235));
                if (ui->Button(kFpsLbls[i], { w, 0.0f })) {
                    sendTargetFps(kFpsVals[i]);
                }
                if (ui->PopStyleColor && act) ui->PopStyleColor(1);
            }
        }

        if (ui->SliderFloat) {
            float sliderFps = curFps;
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(availW);
            if (ui->SliderFloat("##tas_fps_slider", &sliderFps, 30.0f, 240.0f, "Custom: %.0f FPS")) {
                sendTargetFps(std::round(sliderFps));
            }
        }

        if (ui->Button) {
            const bool hasDirectIn = (ui->InputInt != nullptr);
            const float stepW = hasDirectIn ? ((availW - gap * 4.0f) * 0.16f) : btn4W;
            const float inW   = availW - (stepW * 4.0f) - (gap * 4.0f);

            if (ui->Button("-5##tas_fps_m5", { stepW, 0.0f })) sendTargetFps(std::round(curFps) - 5.0f);
            if (ui->SameLine) ui->SameLine(0.0f, gap);
            if (ui->Button("-1##tas_fps_m1", { stepW, 0.0f })) sendTargetFps(std::round(curFps) - 1.0f);

            if (hasDirectIn) {
                if (ui->SameLine) ui->SameLine(0.0f, gap);
                std::int32_t fpsInt = static_cast<std::int32_t>(std::lround(curFps));
                if (ui->SetNextItemWidth) ui->SetNextItemWidth(inW > 36.0f ? inW : 36.0f);
                if (ui->InputInt("##tas_fps_input", &fpsInt, 0, 0)) {
                    const bool commitNow = !ui->IsItemDeactivatedAfterEdit || ui->IsItemDeactivatedAfterEdit();
                    if (commitNow) {
                        sendTargetFps(static_cast<float>(fpsInt));
                    }
                }
            }

            if (ui->SameLine) ui->SameLine(0.0f, gap);
            if (ui->Button("+1##tas_fps_p1", { stepW, 0.0f })) sendTargetFps(std::round(curFps) + 1.0f);
            if (ui->SameLine) ui->SameLine(0.0f, gap);
            if (ui->Button("+5##tas_fps_p5", { stepW, 0.0f })) sendTargetFps(std::round(curFps) + 5.0f);
        }
    }

    if (ui->Checkbox) {
        bool autoRec = (snap.flags & kShmFlagAutoRecEnabled) != 0U;
        if (ui->Checkbox("Auto-Record (Solo)##tas_cfg_autorec", &autoRec)) {
            TasPendingCmd cmd{};
            cmd.kind    = TasPendingCmdKind::SetAutoRec;
            cmd.argBool = autoRec;
            dispatch(cmd);
        }
        bool autoSkip = (snap.flags & kShmFlagAutoSkipCg) != 0U;
        if (ui->Checkbox("Auto-Skip Quest CG##tas_cfg_autoskip", &autoSkip)) {
            TasPendingCmd cmd{};
            cmd.kind    = TasPendingCmdKind::SetAutoSkipCg;
            cmd.argBool = autoSkip;
            dispatch(cmd);
        }
        bool joinBlk = (snap.extra.joinBlockEnabled != 0U);
        if (ui->Checkbox("Block Online Joins##tas_cfg_joinblock", &joinBlk)) {
            TasPendingCmd cmd{};
            cmd.kind    = TasPendingCmdKind::SetJoinBlock;
            cmd.argBool = joinBlk;
            dispatch(cmd);
        }
    }

    // On Play End action (Pause / End Quest / Unfreeze)
    if (ui->Text) ui->Text("On Play End");
    if (ui->Button) {
        const std::uint8_t curPe = (snap.extra.playEndMode <= static_cast<std::uint8_t>(TasPlayEndMode::Continue))
            ? snap.extra.playEndMode
            : static_cast<std::uint8_t>(TasPlayEndMode::Pause);
        constexpr const char* kPeLbl[3] = {
            "Pause##tas_pe_pause",
            "End Quest##tas_pe_end",
            "Unfreeze##tas_pe_cont"
        };
        for (std::uint32_t i = 0U; i < 3U; ++i) {
            if (i > 0U && ui->SameLine) ui->SameLine(0.0f, gap);
            const bool act = (curPe == i);
            if (ui->PushStyleColor && act) ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(34, 140, 102, 235));
            if (ui->Button(kPeLbl[i], { btn3W, 0.0f })) {
                TasPendingCmd cmd{};
                cmd.kind   = TasPendingCmdKind::SetPlayEndMode;
                cmd.argU32 = i;
                dispatch(cmd);
            }
            if (ui->PopStyleColor && act) ui->PopStyleColor(1);
        }
    }

    // Optional CG Skip Delay (ticks waited in opening quest CG before auto-skipping)
    if (ui->Text) {
        char cgDelayHdr[64]{};
        std::snprintf(cgDelayHdr, sizeof(cgDelayHdr), "CG Skip Delay: %uT",
                      static_cast<unsigned>(snap.extra.autoSkipCgDelayTicks));
        ui->Text(cgDelayHdr);
    }
    if (ui->SliderInt) {
        std::int32_t delayVal = static_cast<std::int32_t>(snap.extra.autoSkipCgDelayTicks);
        const std::int32_t sliderMax = (delayVal > 180) ? delayVal : 180;
        if (ui->SetNextItemWidth) ui->SetNextItemWidth(availW);
        if (ui->SliderInt("##tas_cgd_slider", &delayVal, 0, sliderMax, "%d ticks")) {
            if (delayVal < 0) delayVal = 0;
            TasPendingCmd cmd{};
            cmd.kind   = TasPendingCmdKind::SetAutoSkipCgDelay;
            cmd.argU32 = static_cast<std::uint32_t>(delayVal);
            dispatch(cmd);
        }
    }
    if (ui->Button) {
        constexpr std::uint32_t kCgDelays[4]   = { 0U, 20U, 25U, 30U };
        constexpr const char*   kCgDelayLbl[4] = { "0T##tas_cgd_0", "20T##tas_cgd_20", "25T##tas_cgd_25", "30T##tas_cgd_30" };
        for (int i = 0; i < 4; ++i) {
            if (i > 0 && ui->SameLine) ui->SameLine(0.0f, gap);
            const bool act = (snap.extra.autoSkipCgDelayTicks == kCgDelays[i]);
            if (ui->PushStyleColor && act) ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(42, 132, 186, 235));
            if (ui->Button(kCgDelayLbl[i], { btn4W, 0.0f })) {
                TasPendingCmd cmd{};
                cmd.kind   = TasPendingCmdKind::SetAutoSkipCgDelay;
                cmd.argU32 = kCgDelays[i];
                dispatch(cmd);
            }
            if (ui->PopStyleColor && act) ui->PopStyleColor(1);
        }
    }

    // FF Mode & Preview ms
    if (ui->Text) ui->Text("FF Mode & Preview ms");
    if (ui->Button) {
        const bool isSkip = (snap.ffMode == static_cast<std::uint8_t>(TasFfMode::RenderSkip));
        if (ui->PushStyleColor && isSkip) ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(34, 140, 102, 235));
        if (ui->Button("Skip##tas_ffm_skip", { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::SetFfMode;
            cmd.argU32   = static_cast<std::uint32_t>(TasFfMode::RenderSkip);
            cmd.argU32_2 = 0U;
            dispatch(cmd);
        }
        if (ui->PopStyleColor && isSkip) ui->PopStyleColor(1);
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->PushStyleColor && !isSkip) ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(34, 140, 102, 235));
        if (ui->Button("Render##tas_ffm_render", { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::SetFfMode;
            cmd.argU32   = static_cast<std::uint32_t>(TasFfMode::Render);
            cmd.argU32_2 = 0U;
            dispatch(cmd);
        }
        if (ui->PopStyleColor && !isSkip) ui->PopStyleColor(1);

        constexpr std::uint32_t kPrevMs[4]  = { 50U, 100U, 200U, 500U };
        constexpr const char*   kPrevLbl[4] = { "50ms##tas_ffp_50", "100ms##tas_ffp_100", "200ms##tas_ffp_200", "500ms##tas_ffp_500" };
        for (int i = 0; i < 4; ++i) {
            if (i > 0 && ui->SameLine) ui->SameLine(0.0f, gap);
            const bool act = (snap.ffPreviewMs == kPrevMs[i]);
            if (ui->PushStyleColor && act) ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(42, 132, 186, 235));
            if (ui->Button(kPrevLbl[i], { btn4W, 0.0f })) {
                TasPendingCmd cmd{};
                cmd.kind     = TasPendingCmdKind::SetFfMode;
                cmd.argU32   = snap.ffMode;
                cmd.argU32_2 = kPrevMs[i];
                dispatch(cmd);
            }
            if (ui->PopStyleColor && act) ui->PopStyleColor(1);
        }
    }

    // Scoped-MT 1x (Off / Auto / On + Reset Tripwire)
    if (ui->Text) ui->Text("Scoped-MT 1x");
    if (ui->Button) {
        const std::uint8_t cur1x = HasShmFfMtInfo(snap.ffMtPacked) ? UnpackShmFfMt1x(snap.ffMtPacked) : 1U;
        constexpr const char* kMtLbl[3] = { "Off##tas_mt1x_off", "Auto##tas_mt1x_auto", "On##tas_mt1x_on" };
        for (std::uint32_t i = 0U; i < 3U; ++i) {
            if (i > 0U && ui->SameLine) ui->SameLine(0.0f, gap);
            const bool act = (cur1x == i);
            if (ui->PushStyleColor && act) ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(34, 140, 102, 235));
            if (ui->Button(kMtLbl[i], { btn3W, 0.0f })) {
                TasPendingCmd cmd{};
                cmd.kind   = TasPendingCmdKind::SetFfMt1x;
                cmd.argU32 = i;
                dispatch(cmd);
            }
            if (ui->PopStyleColor && act) ui->PopStyleColor(1);
        }
        if ((snap.flags & kShmFlagFfMtTripped) != 0U) {
            if (ui->Button("Reset MT Tripwire##tas_mt_reset", { availW, 0.0f })) {
                TasPendingCmd cmd{};
                cmd.kind = TasPendingCmdKind::ResetFfMtTripwire;
                dispatch(cmd);
            }
        }
    }

    // ---- 2. Rewind Settings ----
    if (ui->SeparatorText) ui->SeparatorText("Rewind Engine");

    if (ui->Checkbox) {
        bool rwEn = (snap.rewind.enabled != 0U);
        if (ui->Checkbox("Enable Rewind##tas_rw_enable", &rwEn)) {
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::RewindSetConfig;
            cmd.argU32   = 0U;
            cmd.argU32_2 = 0U;
            cmd.argU32_3 = (rwEn ? 1U : 0U) | (0xFFU << 8U);
            dispatch(cmd);
        }
        bool diagScan = (snap.rewind.diagScan != 0U);
        if (ui->Checkbox("Dangling-Ptr Diag Scan##tas_rw_diag", &diagScan)) {
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::RewindSetConfig;
            cmd.argU32   = 0U;
            cmd.argU32_2 = 0U;
            cmd.argU32_3 = 0xFFU | ((diagScan ? 1U : 0U) << 8U);
            dispatch(cmd);
        }
    }
    if (ui->Button) {
        constexpr std::uint32_t kBudgets[3] = { 512U, 1024U, 2048U };
        constexpr const char*   kBudLbl[3]  = { "512MB##tas_rw_b512", "1024MB##tas_rw_b1024", "2048MB##tas_rw_b2048" };
        for (int i = 0; i < 3; ++i) {
            if (i > 0 && ui->SameLine) ui->SameLine(0.0f, gap);
            const bool act = (snap.rewind.budgetMb == kBudgets[i]);
            if (ui->PushStyleColor && act) ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(42, 132, 186, 235));
            if (ui->Button(kBudLbl[i], { btn3W, 0.0f })) {
                TasPendingCmd cmd{};
                cmd.kind     = TasPendingCmdKind::RewindSetConfig;
                cmd.argU32   = kBudgets[i];
                cmd.argU32_2 = 0U;
                cmd.argU32_3 = 0xFFFFU;
                dispatch(cmd);
            }
            if (ui->PopStyleColor && act) ui->PopStyleColor(1);
        }

        constexpr std::uint32_t kIntv[3]   = { 30U, 60U, 120U };
        constexpr const char*   kIntLbl[3] = { "KF 30F##tas_rw_i30", "KF 60F##tas_rw_i60", "KF 120F##tas_rw_i120" };
        for (int i = 0; i < 3; ++i) {
            if (i > 0 && ui->SameLine) ui->SameLine(0.0f, gap);
            const bool act = (snap.rewind.keyframeIntervalF == kIntv[i]);
            if (ui->PushStyleColor && act) ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(42, 132, 186, 235));
            if (ui->Button(kIntLbl[i], { btn3W, 0.0f })) {
                TasPendingCmd cmd{};
                cmd.kind     = TasPendingCmdKind::RewindSetConfig;
                cmd.argU32   = 0U;
                cmd.argU32_2 = kIntv[i];
                cmd.argU32_3 = 0xFFFFU;
                dispatch(cmd);
            }
            if (ui->PopStyleColor && act) ui->PopStyleColor(1);
        }

        if (ui->Button("Clear Rewind Ring##tas_rw_clear", { availW, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind    = TasPendingCmdKind::RewindClear;
            cmd.argBool = false;
            dispatch(cmd);
        }
    }

    // ---- 2b. Replay Free-Orbit Camera (FreeCam) ----
    if (ui->SeparatorText) ui->SeparatorText("FreeCam (Replay Orbit)");
    {
        bool fcEn  = (snap.flags & kShmFlagFreeCamEnabled) != 0U;
        bool fcPo  = (snap.flags & kShmFlagFreeCamPauseOnly) != 0U;
        bool fcInv = (snap.flags & kShmFlagFreeCamInvertY) != 0U;
        if (ui->Checkbox) {
            if (ui->Checkbox("Enable FreeCam (R-Stick / Mouse)##tas_fc_en", &fcEn)) {
                TasPendingCmd cmd{};
                cmd.kind    = TasPendingCmdKind::SetFreeCam;
                cmd.argU32  = PackFreeCamPendingU32(fcEn ? 1 : 0, -1, -1, !fcEn);
                cmd.argBool = true;
                dispatch(cmd);
            }
            if (ui->Checkbox("Pause-Only (0-ULP Strict Play)##tas_fc_po", &fcPo)) {
                TasPendingCmd cmd{};
                cmd.kind    = TasPendingCmdKind::SetFreeCam;
                cmd.argU32  = PackFreeCamPendingU32(-1, fcPo ? 1 : 0, -1, false);
                cmd.argBool = true;
                dispatch(cmd);
            }
            if (ui->Checkbox("Invert Y Axis##tas_fc_inv", &fcInv)) {
                TasPendingCmd cmd{};
                cmd.kind    = TasPendingCmdKind::SetFreeCam;
                cmd.argU32  = PackFreeCamPendingU32(-1, -1, fcInv ? 1 : 0, false);
                cmd.argBool = true;
                dispatch(cmd);
            }
        }
        if (ui->SliderFloat) {
            float mSens = (snap.extra.freeCamMouseSens > 0.0f) ? snap.extra.freeCamMouseSens : kFreeCamDefaultMouseSens;
            float sSens = (snap.extra.freeCamStickSens > 0.0f) ? snap.extra.freeCamStickSens : kFreeCamDefaultStickSens;
            float zStep = (snap.extra.freeCamZoomStep > 0.0f)  ? snap.extra.freeCamZoomStep  : kFreeCamDefaultZoomStep;
            const float fcSliderW = availW * 0.58f;
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(fcSliderW);
            if (ui->SliderFloat("Mouse Sens##tas_fc_ms", &mSens, kFreeCamMinMouseSens, 1.00f, "%.2f")) {
                TasPendingCmd cmd{};
                cmd.kind    = TasPendingCmdKind::SetFreeCam;
                cmd.argU32  = PackFreeCamPendingU32(-1, -1, -1, false);
                cmd.argF32  = mSens;
                cmd.argBool = true;
                dispatch(cmd);
            }
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(fcSliderW);
            if (ui->SliderFloat("Stick Sens##tas_fc_ss", &sSens, kFreeCamMinStickSens, 540.0f, "%.0f d/s")) {
                TasPendingCmd cmd{};
                cmd.kind     = TasPendingCmdKind::SetFreeCam;
                cmd.argU32   = PackFreeCamPendingU32(-1, -1, -1, false);
                cmd.argF32_2 = sSens;
                cmd.argBool  = true;
                dispatch(cmd);
            }
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(fcSliderW);
            if (ui->SliderFloat("Zoom Step##tas_fc_zs", &zStep, kFreeCamMinZoomStep, kFreeCamMaxZoomStep, "%.2fx")) {
                TasPendingCmd cmd{};
                cmd.kind     = TasPendingCmdKind::SetFreeCam;
                cmd.argU32   = PackFreeCamPendingU32(-1, -1, -1, false);
                cmd.argF32_3 = zStep;
                cmd.argBool  = true;
                dispatch(cmd);
            }
        }
        if (ui->Button) {
            if (ui->Button("Reset View (R3)##tas_fc_cfg_rst", { btn2W, 0.0f })) {
                TasPendingCmd cmd{};
                cmd.kind    = TasPendingCmdKind::SetFreeCam;
                cmd.argU32  = PackFreeCamPendingU32(-1, -1, -1, true);
                cmd.argBool = false;
                dispatch(cmd);
            }
            if (ui->SameLine) ui->SameLine(0.0f, gap);
            if (ui->Button("Defaults##tas_fc_cfg_def", { btn2W, 0.0f })) {
                TasPendingCmd cmd{};
                cmd.kind     = TasPendingCmdKind::SetFreeCam;
                cmd.argU32   = PackFreeCamPendingU32(1, 0, 0, false);
                cmd.argF32   = kFreeCamDefaultMouseSens;
                cmd.argF32_2 = kFreeCamDefaultStickSens;
                cmd.argF32_3 = kFreeCamDefaultZoomStep;
                cmd.argBool  = true;
                dispatch(cmd);
            }
        }
    }

    // ---- 3. HUD Widgets (Single-Source-of-Truth Sync with mhw_overlay) ----
    if (ui->SeparatorText) ui->SeparatorText("HUD Widgets");
    if (ui->Checkbox && ctx->api->layers &&
        ctx->api->layers->IsLayerVisible && ctx->api->layers->SetLayerVisible) {
        struct HudLayerEntry {
            const char*           label;
            MhwOverlayLayerHandle handle;
        };
        const HudLayerEntry entries[4] = {
            { "Frame & Rewind##tas_hud_frame_cb",      layerFrame_.load(std::memory_order_acquire)       },
            { "Monster HP & Gauge##tas_hud_combat_cb", layerCombatHp_.load(std::memory_order_acquire)    },
            { "Monster Action##tas_hud_mon_act_cb",    layerMonsterAct_.load(std::memory_order_acquire)  },
            { "Input Viewer##tas_hud_input_cb",        layerInputViewer_.load(std::memory_order_acquire) }
        };
        for (const HudLayerEntry& e : entries) {
            if (e.handle == MHW_OVERLAY_INVALID_HANDLE) continue;
            bool vis = ctx->api->layers->IsLayerVisible(e.handle);
            if (ui->Checkbox(e.label, &vis)) {
                ctx->api->layers->SetLayerVisible(e.handle, vis);
                if (ctx->api->layers->SaveConfigNow) {
                    (void)ctx->api->layers->SaveConfigNow();
                }
            }
        }
    }

    // ---- 4. Configurable Hotkeys Table ----
    if (ui->SeparatorText) ui->SeparatorText("Hotkeys ([hotkeys] INI)");

    TasHotkeyConfig hkCfg = eng ? eng->GetHotkeyConfig() : snap.extra.hotkeys;
    bool hkChanged = false;

    if (ui->BeginTable && ui->EndTable && ui->TableNextRow && ui->TableNextColumn) {
        const std::uint32_t tblFlags = static_cast<std::uint32_t>(
            kMhwOvlTableRowBg | kMhwOvlTableBordersInnerH | kMhwOvlTableBordersInnerV | kMhwOvlTableSizingStretchProp);
        if (ui->BeginTable("##tas_hotkeys_tbl", 3, tblFlags, { availW, 0.0f })) {
            if (ui->TableSetupColumn) {
                ui->TableSetupColumn("Action", kMhwOvlTableColWidthStretch, 1.35f);
                ui->TableSetupColumn("Key",    kMhwOvlTableColWidthStretch, 1.0f);
                ui->TableSetupColumn("On",     kMhwOvlTableColWidthFixed,   44.0f);
            }
            if (ui->TableHeadersRow) ui->TableHeadersRow();
            for (std::size_t i = 0U; i < kTasHotkeyCount; ++i) {
                const TasHotkeySpec& sp = GetTasHotkeySpec(i);
                TasHotkeyBinding& b = hkCfg.bindings[i];
                const MhwOverlayHotkeyHandle hh = hotkeyHandles_[i].load(std::memory_order_acquire);
                const bool conflict = (b.enabled != 0U) &&
                                      (hh != MHW_OVERLAY_INVALID_HANDLE) &&
                                      ctx->api->input && ctx->api->input->HasHotkeyConflict &&
                                      ctx->api->input->HasHotkeyConflict(hh);

                ui->TableNextRow(0.0f);
                if (ui->PushIdInt) ui->PushIdInt(static_cast<std::int32_t>(i));
                if (ui->TableNextColumn() && ui->Text) {
                    ui->Text(sp.displayName);
                }
                if (ui->TableNextColumn()) {
                    char keyBuf[48]{};
                    FormatHotkeyString(b.vkCode, b.modifiers, b.enabled != 0U, keyBuf, sizeof(keyBuf));
                    if (conflict) {
                        char warnBuf[64]{};
                        std::snprintf(warnBuf, sizeof(warnBuf), "[!] %s", keyBuf);
                        if (ui->TextColored) {
                            ui->TextColored(MHW_OVL_COL32(255, 118, 96, 255), warnBuf);
                        } else if (ui->Text) {
                            ui->Text(warnBuf);
                        }
                    } else if (ui->Text) {
                        ui->Text(keyBuf);
                    }
                }
                if (ui->TableNextColumn() && ui->Checkbox) {
                    bool en = (b.enabled != 0U);
                    char cbLbl[24]{};
                    std::snprintf(cbLbl, sizeof(cbLbl), "##tas_hk_en_%zu", i);
                    if (ui->Checkbox(cbLbl, &en)) {
                        b.enabled = en ? 1U : 0U;
                        if (en && b.vkCode == 0U) {
                            b.vkCode    = sp.defaultVk;
                            b.modifiers = sp.defaultMods;
                        }
                        if (hh != MHW_OVERLAY_INVALID_HANDLE &&
                            ctx->api->input && ctx->api->input->UpdateHotkeyBinding) {
                            (void)ctx->api->input->UpdateHotkeyBinding(
                                hh,
                                en ? b.vkCode : 0U,
                                en ? b.modifiers : 0U);
                        }
                        hkChanged = true;
                    }
                }
                if (ui->PopId) ui->PopId();
            }
            ui->EndTable();
        }
    }

    if (ui->SliderInt) {
        std::int32_t stepF  = static_cast<std::int32_t>(ClampHotkeyRewindStepF(hkCfg.rewindStepF));
        std::int32_t smallF = static_cast<std::int32_t>(ClampHotkeyRewindSmallF(hkCfg.rewindSmallF));
        if (ui->SetNextItemWidth) ui->SetNextItemWidth(availW * 0.58f);
        if (ui->SliderInt("Rewind Step##tas_hk_step_f", &stepF, 1, 600, "%dF")) {
            hkCfg.rewindStepF = ClampHotkeyRewindStepF(static_cast<std::uint32_t>(stepF));
            hkChanged = true;
        }
        if (ui->SetNextItemWidth) ui->SetNextItemWidth(availW * 0.58f);
        if (ui->SliderInt("Small Step##tas_hk_small_f", &smallF, 1, 120, "%dF")) {
            hkCfg.rewindSmallF = ClampHotkeyRewindSmallF(static_cast<std::uint32_t>(smallF));
            hkChanged = true;
        }
    }

    if (hkChanged) {
        TasPendingCmd cmd{};
        cmd.kind      = TasPendingCmdKind::UpdateHotkeys;
        cmd.hotkeyCfg = hkCfg;
        cmd.argBool   = true; // persist INI
        dispatch(cmd);
    }

    if (ui->Button && ui->Button("Save INI##tas_cfg_save_ini", { availW, 0.0f })) {
        TasPendingCmd cmd{};
        cmd.kind = TasPendingCmdKind::SaveUiConfig;
        dispatch(cmd);
    }
}

} // namespace tas
