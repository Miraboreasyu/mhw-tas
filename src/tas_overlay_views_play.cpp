// ============================================================================
//  MHW:I 15.23 Standalone TAS — In-Game Overlay Sub-Views: `Play` & `Step`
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

constexpr float kDegToRad = 0.017453292519943295f;

inline float ClampF(float v, float lo, float hi) noexcept {
    if (!std::isfinite(v)) return lo;
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

const char* BiqStageLabel(std::uint32_t stage, std::uint8_t rstSubStage) noexcept {
    if (rstSubStage != 0U) return "RST";
    if (stage == 1U) return "Hub";
    if (stage == 2U) return "Quest";
    return "N/A";
}

void FormatTapePickerLabel(const TasOverlayTapeRow& t, char* outBuf, std::size_t cap) noexcept {
    if (!outBuf || cap == 0U) return;
    if (t.tag[0] != '\0') {
        if (t.hasEndEmHp != 0U) {
            std::snprintf(outBuf, cap, "[%s] %s  (%uF | HP %.0f)",
                          t.tag, t.name, t.totalFrames, static_cast<double>(t.endEmHp));
        } else {
            std::snprintf(outBuf, cap, "[%s] %s  (%uF)",
                          t.tag, t.name, t.totalFrames);
        }
    } else if (t.hasEndEmHp != 0U) {
        std::snprintf(outBuf, cap, "%s  (%uF | HP %.0f)",
                      t.name, t.totalFrames, static_cast<double>(t.endEmHp));
    } else {
        std::snprintf(outBuf, cap, "%s  (%uF)",
                      t.name, t.totalFrames);
    }
}

} // namespace

// ============================================================================
//  Sub-View 1: `Play` (Transport, Savestates S1..S5, Smart Jump, Slow-Mo,
//              Tape I/O, Quest ID & Better-IN-Q Loadout)
// ============================================================================

void TasOverlayUi::DrawSubViewPlay(const MhwOverlayTabCtx* ctx,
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
    const float btn5W = (availW - gap * 4.0f) * 0.20f;

    const auto curMode     = static_cast<EngineMode>(snap.mode);
    const bool isPaused    = (curMode == EngineMode::Paused);
    const bool isIdle      = (curMode == EngineMode::Idle);
    const bool isTurbo     = (snap.flags & kShmFlagTurbo) != 0U;
    const bool isRwReady   = (snap.flags & kShmFlagRewindReady) != 0U;
    const bool isBusyRst   = (curMode == EngineMode::Restarting || curMode == EngineMode::Verify10 || snap.restartSubStage != 0U);
    const bool isRecActive = (curMode == EngineMode::Recording) ||
                             (isPaused && ((snap.flags & kShmFlagPausedFromRec) != 0U)) ||
                             ((snap.flags & kShmFlagHasUnsavedRec) != 0U);
    const bool biqConn     = (snap.flags & kShmFlagBiqConnected) != 0U;
    if (!isRecActive) {
        tapePickerRecWarn_ = false;
    }

    // Sync tape name input buffer when engine tape name changes (unless user actively edited it)
    const char* activeTape = (snap.tapeName[0] != '\0') ? snap.tapeName : "default";
    if (std::strcmp(lastSyncedTapeName_, activeTape) != 0) {
        std::snprintf(lastSyncedTapeName_, sizeof(lastSyncedTapeName_), "%s", activeTape);
        if (!tapeNameEdited_ || tapeNameBuf_[0] == '\0') {
            std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", activeTape);
            tapeNameEdited_ = false;
        }
    }

    // ---- 1. Transport ----
    if (ui->SeparatorText) ui->SeparatorText("Transport");

    if (ui->Button) {
        // Row A: Pause/Resume | FF Toggle
        const char* pauseLabel = isPaused ? "Resume##tas_pause_resume" : "Pause##tas_pause_resume";
        if (ui->Button(pauseLabel, { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind = isPaused ? TasPendingCmdKind::Resume : TasPendingCmdKind::Pause;
            dispatch(cmd);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        const char* ffLabel = isTurbo ? "FF: ON##tas_ff_toggle" : "FF: OFF##tas_ff_toggle";
        if (ui->PushStyleColor && isTurbo) {
            ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(28, 128, 178, 225));
        }
        if (ui->Button(ffLabel, { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::SetTurbo;
            cmd.argBool  = !isTurbo;
            cmd.argBool2 = false;
            cmd.argU32   = 0U;
            dispatch(cmd);
        }
        if (ui->PopStyleColor && isTurbo) {
            ui->PopStyleColor(1);
        }

        // Row B: +1F | +5F | +10F
        struct StepSpec { const char* label; std::uint32_t count; };
        constexpr StepSpec kSteps[3] = {
            { "+1F##tas_step1",   1U  },
            { "+5F##tas_step5",   5U  },
            { "+10F##tas_step10", 10U }
        };
        for (int i = 0; i < 3; ++i) {
            if (i > 0 && ui->SameLine) ui->SameLine(0.0f, gap);
            if (ui->Button(kSteps[i].label, { btn3W, 0.0f })) {
                TasPendingCmd cmd{};
                cmd.kind   = TasPendingCmdKind::Step;
                cmd.argU32 = kSteps[i].count;
                dispatch(cmd);
            }
        }

        // Row C: -1F | -10F | -60F | -300F
        struct RewindJumpSpec { const char* label; std::uint32_t delta; };
        constexpr RewindJumpSpec kRewindJumps[4] = {
            { "-1F##tas_rw1",     1U   },
            { "-10F##tas_rw10",   10U  },
            { "-60F##tas_rw60",   60U  },
            { "-300F##tas_rw300", 300U }
        };
        for (int i = 0; i < 4; ++i) {
            if (i > 0 && ui->SameLine) ui->SameLine(0.0f, gap);
            if (ui->Button(kRewindJumps[i].label, { btn4W, 0.0f })) {
                const std::uint32_t tgt = (snap.curFrame > kRewindJumps[i].delta)
                    ? (snap.curFrame - kRewindJumps[i].delta)
                    : 0U;
                TasPendingCmd cmd{};
                cmd.kind     = TasPendingCmdKind::RewindTo;
                cmd.argU32   = tgt;
                cmd.argBool  = false;
                cmd.argBool2 = true;
                dispatch(cmd);
            }
        }

        // Row D: FF To <frame> (flush right-aligned)
        const float ffBtnW = ClampF(availW * 0.25f, 84.0f, 136.0f);
        if (ui->InputInt) {
            const float ffLblW = ui->CalcTextSize ? ui->CalcTextSize("FF To", 0.0f).x : 38.0f;
            const float ffInW  = std::max(100.0f, availW - ffLblW - ffBtnW - gap * 2.0f);
            if (ui->AlignTextToFramePadding) ui->AlignTextToFramePadding();
            if (ui->Text) ui->Text("FF To");
            if (ui->SameLine) ui->SameLine(0.0f, gap);
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(ffInW);
            if (ui->InputInt("##tas_ff_to_f", &ffToFrameInput_, 10, 60)) {
                if (ffToFrameInput_ < 0) ffToFrameInput_ = 0;
            }
            if (ui->SameLine) ui->SameLine(0.0f, gap);
        }
        if (ui->Button("FF Go##tas_ff_to_go", { ui->InputInt ? ffBtnW : availW, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::SetTurbo;
            cmd.argBool  = true;
            cmd.argBool2 = true;
            cmd.argU32   = (ffToFrameInput_ > 0) ? static_cast<std::uint32_t>(ffToFrameInput_) : 0U;
            dispatch(cmd);
        }

        // Row E: TakeOver | Splice [P] | Stop
        if (ui->Button("TakeOver##tas_takeover", { btn3W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind    = TasPendingCmdKind::TakeOverRecord;
            cmd.argBool = false; // Live splice record
            cmd.argU32  = snap.slowFactor;
            dispatch(cmd);
            if (ctx->api->layers && ctx->api->layers->SetPanelOpen) {
                ctx->api->layers->SetPanelOpen(false);
            }
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Splice [P]##tas_splice_p", { btn3W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind    = TasPendingCmdKind::TakeOverRecord;
            cmd.argBool = true; // Paused [REC] splice
            cmd.argU32  = snap.slowFactor;
            dispatch(cmd);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Stop##tas_stop", { btn3W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind = TasPendingCmdKind::Stop;
            dispatch(cmd);
        }

        // Row F: Play -r | Rec -r | Restart F0
        const std::uint32_t qidArg = (questIdInput_ > 0) ? static_cast<std::uint32_t>(questIdInput_) : 0U;
        if (ui->Button("Play -r##tas_play_r", { btn3W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind       = TasPendingCmdKind::Restart;
            cmd.argU32     = qidArg;
            cmd.argI32     = selectedBiqSetId_;
            cmd.postAction = PostRestartAction::Play;
            if (tapeNameBuf_[0] != '\0' && std::strcmp(tapeNameBuf_, activeTape) != 0) {
                cmd.argStr = TasEngine::SanitizeTapeName(tapeNameBuf_);
            }
            dispatch(cmd);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Rec -r##tas_rec_r", { btn3W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind       = TasPendingCmdKind::Restart;
            cmd.argU32     = qidArg;
            cmd.argI32     = selectedBiqSetId_;
            cmd.postAction = PostRestartAction::Record;
            if (tapeNameBuf_[0] != '\0') {
                cmd.argStr = TasEngine::SanitizeTapeName(tapeNameBuf_);
            }
            dispatch(cmd);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Restart F0##tas_restart", { btn3W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind       = TasPendingCmdKind::Restart;
            cmd.argU32     = qidArg;
            cmd.argI32     = selectedBiqSetId_;
            cmd.postAction = PostRestartAction::Pause;
            dispatch(cmd);
        }

        // Row G: Abort Rec | Verify10
        if (ui->Button("Abort Rec##tas_abort_rec", { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind = TasPendingCmdKind::AbortRecord;
            dispatch(cmd);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Verify10##tas_verify10", { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::Verify10;
            cmd.argU32   = qidArg;
            cmd.argU32_2 = 10U;
            cmd.argI32   = selectedBiqSetId_;
            cmd.verifyFf = VerifyFfMode::Off;
            dispatch(cmd);
        }

        // Row H: FreeCam Toggle | Reset Cam (R3)
        const bool fcEnabled  = (snap.flags & kShmFlagFreeCamEnabled) != 0U;
        const bool fcDetached = (snap.flags & kShmFlagFreeCamDetached) != 0U;
        const bool fcTainted  = (snap.flags & kShmFlagFreeCamSimTainted) != 0U;
        const char* fcLabel   = fcEnabled
            ? (fcDetached ? "FreeCam: LIVE##tas_fc_toggle" : "FreeCam: ON##tas_fc_toggle")
            : "FreeCam: OFF##tas_fc_toggle";
        if (ui->PushStyleColor && fcEnabled) {
            ui->PushStyleColor(kMhwOvlColButton,
                               fcDetached ? MHW_OVL_COL32(24, 126, 148, 230)
                                          : MHW_OVL_COL32(32, 96, 124, 215));
        }
        if (ui->Button(fcLabel, { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind    = TasPendingCmdKind::SetFreeCam;
            cmd.argU32  = PackFreeCamPendingU32(fcEnabled ? 0 : 1, -1, -1, /*resetNow=*/fcEnabled);
            cmd.argBool = true;
            dispatch(cmd);
        }
        if (ui->PopStyleColor && fcEnabled) {
            ui->PopStyleColor(1);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Reset Cam (R3)##tas_fc_reset", { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind    = TasPendingCmdKind::SetFreeCam;
            cmd.argU32  = PackFreeCamPendingU32(-1, -1, -1, /*resetNow=*/true);
            cmd.argBool = false;
            dispatch(cmd);
        }
        if (fcTainted && ui->TextColored) {
            ui->TextColored(MHW_OVL_COL32(255, 206, 86, 255),
                            "[VIEW-ONLY] FreeCam used in Play (Rewind / Play -r to splice)");
        }
    }

    // ---- 2. Savestates S1..S5 ----
    if (ui->SeparatorText) ui->SeparatorText("Savestates (S1..S5)");

    if (ui->BeginTable && ui->EndTable && ui->TableNextRow && ui->TableNextColumn) {
        const std::uint32_t tblFlags = static_cast<std::uint32_t>(
            kMhwOvlTableRowBg | kMhwOvlTableBordersInnerH | kMhwOvlTableSizingStretchProp);
        if (ui->BeginTable("##tas_savestates", 3, tblFlags, { availW, 0.0f })) {
            if (ui->TableSetupColumn) {
                ui->TableSetupColumn("Slot",    kMhwOvlTableColWidthFixed,   48.0f);
                ui->TableSetupColumn("Frame",   kMhwOvlTableColWidthStretch, 1.0f);
                ui->TableSetupColumn("Actions", kMhwOvlTableColWidthFixed,   132.0f);
            }
            if (ui->TableHeadersRow) ui->TableHeadersRow();
            for (std::uint32_t i = 0U; i < static_cast<std::uint32_t>(kTasRewindSlotCount); ++i) {
                const std::uint32_t slotF = snap.rewind.slotFrames[i];
                const bool hasSlot        = (slotF != kTasRewindSlotEmpty);
                const bool canSave        = isRwReady && !isIdle && !isBusyRst;
                const bool canLoad        = isRwReady && hasSlot && !isIdle && !isBusyRst;

                ui->TableNextRow(0.0f);
                if (ui->PushIdInt) ui->PushIdInt(static_cast<std::int32_t>(i));

                if (ui->TableNextColumn() && ui->Text) {
                    char sTag[8]{};
                    std::snprintf(sTag, sizeof(sTag), "S%u", i + 1U);
                    ui->Text(sTag);
                }
                if (ui->TableNextColumn()) {
                    if (hasSlot) {
                        char fBuf[32]{};
                        std::snprintf(fBuf, sizeof(fBuf), "F %u", slotF);
                        if (ui->TextColored) {
                            ui->TextColored(MHW_OVL_COL32(255, 212, 82, 255), fBuf);
                        } else if (ui->Text) {
                            ui->Text(fBuf);
                        }
                    } else if (ui->TextDisabled) {
                        ui->TextDisabled("--");
                    } else if (ui->Text) {
                        ui->Text("--");
                    }
                }
                if (ui->TableNextColumn() && ui->SmallButton) {
                    if (ui->BeginDisabled) ui->BeginDisabled(!canLoad);
                    char loadLabel[32]{};
                    std::snprintf(loadLabel, sizeof(loadLabel), "Load##tas_load_s%u", i);
                    if (ui->SmallButton(loadLabel)) {
                        TasPendingCmd cmd{};
                        cmd.kind   = TasPendingCmdKind::LoadStateSlot;
                        cmd.argU32 = i;
                        dispatch(cmd);
                    }
                    if (ui->EndDisabled) ui->EndDisabled();

                    if (ui->SameLine) ui->SameLine(0.0f, 10.0f);

                    if (ui->BeginDisabled) ui->BeginDisabled(!canSave);
                    char saveLabel[32]{};
                    std::snprintf(saveLabel, sizeof(saveLabel), "Save##tas_save_s%u", i);
                    if (ui->SmallButton(saveLabel)) {
                        TasPendingCmd cmd{};
                        cmd.kind   = TasPendingCmdKind::SaveStateSlot;
                        cmd.argU32 = i;
                        char lbl[16]{};
                        std::snprintf(lbl, sizeof(lbl), "S%u", i + 1U);
                        cmd.argStr = lbl;
                        dispatch(cmd);
                    }
                    if (ui->EndDisabled) ui->EndDisabled();
                }

                if (ui->PopId) ui->PopId();
            }
            ui->EndTable();
        }
    }

    // ---- 3. Smart Rewind / Rerun to Frame + Slow-Mo ----
    if (ui->SeparatorText) ui->SeparatorText("Smart Jump & Slow-Mo");

    if (ui->InputInt) {
        const float tgtLblW  = ui->CalcTextSize ? ui->CalcTextSize("Target F", 0.0f).x : 58.0f;
        const float turboCbW = (ui->CalcTextSize ? ui->CalcTextSize("Turbo", 0.0f).x : 40.0f) + 34.0f;
        const float tgtInW   = std::max(100.0f, availW - tgtLblW - turboCbW - gap * 2.0f);
        if (ui->AlignTextToFramePadding) ui->AlignTextToFramePadding();
        if (ui->Text) ui->Text("Target F");
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->SetNextItemWidth) ui->SetNextItemWidth(tgtInW);
        if (ui->InputInt("##tas_smart_tgt", &smartTargetFrame_, 10, 60)) {
            if (smartTargetFrame_ < 0) smartTargetFrame_ = 0;
        }
    }
    if (ui->SameLine && ui->Checkbox) {
        ui->SameLine(0.0f, gap);
        (void)ui->Checkbox("Turbo##tas_smart_turbo", &smartUseTurbo_);
    }
    if (ui->Button) {
        const std::uint32_t tgtU = (smartTargetFrame_ > 0) ? static_cast<std::uint32_t>(smartTargetFrame_) : 0U;
        if (ui->Button("Rewind->F##tas_smart_rw", { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::RewindTo;
            cmd.argU32   = tgtU;
            cmd.argBool  = false;
            cmd.argBool2 = true; // allow rerun fallback
            dispatch(cmd);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Rerun->F##tas_smart_rerun", { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind     = TasPendingCmdKind::RerunTo;
            cmd.argU32   = (questIdInput_ > 0) ? static_cast<std::uint32_t>(questIdInput_) : 0U;
            cmd.argU32_2 = tgtU;
            cmd.argI32   = selectedBiqSetId_;
            cmd.argBool  = smartUseTurbo_;
            cmd.argBool2 = false;
            dispatch(cmd);
        }
    }

    // Slow-Mo (1/1, 1/2, 1/4, 1/8, 1/16)
    if (ui->Button) {
        constexpr std::uint32_t kSlowFactors[5] = { 1U, 2U, 4U, 8U, 16U };
        constexpr const char*   kSlowLabels[5]  = {
            "1/1##tas_slow1", "1/2##tas_slow2", "1/4##tas_slow4", "1/8##tas_slow8", "1/16##tas_slow16"
        };
        for (int i = 0; i < 5; ++i) {
            if (i > 0 && ui->SameLine) ui->SameLine(0.0f, gap);
            const bool active = (snap.slowFactor == kSlowFactors[i]);
            if (ui->PushStyleColor && active) {
                ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(42, 132, 186, 235));
            }
            if (ui->Button(kSlowLabels[i], { btn5W, 0.0f })) {
                TasPendingCmd cmd{};
                cmd.kind   = TasPendingCmdKind::SetSlowMo;
                cmd.argU32 = kSlowFactors[i];
                dispatch(cmd);
            }
            if (ui->PopStyleColor && active) {
                ui->PopStyleColor(1);
            }
        }
    }

    // ---- 4. Tape Picker & Tape I/O ----
    if (ui->SeparatorText) ui->SeparatorText("Tape & Better-IN-Q");

    // Count matching tapes for current filter (All / Manual / Auto)
    std::size_t matchingTapeCount = 0U;
    for (const auto& t : studio.tapes) {
        if (tapeFilterMode_ == 1 && t.isAuto != 0U) continue;
        if (tapeFilterMode_ == 2 && t.isAuto == 0U) continue;
        ++matchingTapeCount;
    }

    // Filter row: Tapes (N) + All / Manual / Auto / Refresh (100% KB + Gamepad navigable)
    {
        char countLbl[32]{};
        if (!studio.tapeListLoaded && studio.tapes.empty()) {
            std::snprintf(countLbl, sizeof(countLbl), "Tapes (...)");
        } else {
            std::snprintf(countLbl, sizeof(countLbl), "Tapes (%zu)", matchingTapeCount);
        }
        if (ui->AlignTextToFramePadding) ui->AlignTextToFramePadding();
        if (ui->Text) ui->Text(countLbl);

        if (ui->Button) {
            const float cntW     = ui->CalcTextSize ? ui->CalcTextSize(countLbl, 0.0f).x : 74.0f;
            const float fltAreaW = std::max(180.0f, availW - cntW - gap);
            const float fltBtnW  = (fltAreaW - gap * 3.0f) * 0.25f;
            constexpr const char* kPlayFltLbls[3] = {
                "All##tas_play_tp_all",
                "Manual##tas_play_tp_man",
                "Auto##tas_play_tp_auto"
            };
            for (int i = 0; i < 3; ++i) {
                if (ui->SameLine) ui->SameLine(0.0f, gap);
                const bool act = (tapeFilterMode_ == i);
                if (ui->PushStyleColor && act) {
                    ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(42, 132, 186, 235));
                }
                if (ui->Button(kPlayFltLbls[i], { fltBtnW, 0.0f })) {
                    tapeFilterMode_ = i;
                }
                if (ui->PopStyleColor && act) {
                    ui->PopStyleColor(1);
                }
            }
            if (ui->SameLine) ui->SameLine(0.0f, gap);
            if (ui->Button("Refresh##tas_play_tp_ref", { fltBtnW, 0.0f })) {
                TasPendingCmd cmd{};
                cmd.kind = TasPendingCmdKind::RefreshTapeList;
                dispatch(cmd);
            }
        }
    }

    // Full-width Tape Picker Combo (1-selection Load when not busy/recording)
    if (ui->BeginCombo && ui->EndCombo && ui->Selectable) {
        char preview[160]{};
        bool foundActiveInList = false;
        for (const auto& t : studio.tapes) {
            if (std::strcmp(t.name, activeTape) == 0) {
                FormatTapePickerLabel(t, preview, sizeof(preview));
                foundActiveInList = true;
                break;
            }
        }
        if (!foundActiveInList) {
            if (activeTape[0] != '\0') {
                if (snap.totalFrames > 0U) {
                    std::snprintf(preview, sizeof(preview), "%s  (%uF)", activeTape, snap.totalFrames);
                } else {
                    std::snprintf(preview, sizeof(preview), "%s", activeTape);
                }
            } else {
                std::snprintf(preview, sizeof(preview), "<Select tape>");
            }
        }

        const float tapeLblW = (ui->CalcTextSize ? ui->CalcTextSize("Tape", 0.0f).x : 34.0f) + 10.0f;
        if (ui->SetNextItemWidth) ui->SetNextItemWidth(std::max(120.0f, availW - tapeLblW));
        if (ui->BeginCombo("Tape##tas_tape_picker", preview)) {
            if (matchingTapeCount == 0U) {
                const char* emptyMsg = !studio.tapeListLoaded
                    ? "Loading tape list..."
                    : "No matching tapes";
                if (ui->TextDisabled) ui->TextDisabled(emptyMsg);
                else if (ui->Text) ui->Text(emptyMsg);
            } else {
                for (std::size_t i = 0U; i < studio.tapes.size(); ++i) {
                    const TasOverlayTapeRow& t = studio.tapes[i];
                    if (tapeFilterMode_ == 1 && t.isAuto != 0U) continue;
                    if (tapeFilterMode_ == 2 && t.isAuto == 0U) continue;

                    const bool isActive = (std::strcmp(t.name, activeTape) == 0);
                    char dispBuf[144]{};
                    FormatTapePickerLabel(t, dispBuf, sizeof(dispBuf));
                    char itemLbl[192]{};
                    std::snprintf(itemLbl, sizeof(itemLbl), "%s##tas_tp_pick_%zu", dispBuf, i);

                    if (ui->PushStyleColor && isActive) {
                        ui->PushStyleColor(kMhwOvlColText, MHW_OVL_COL32(116, 238, 168, 255));
                    }
                    const bool picked = ui->Selectable(itemLbl, isActive, 0U, { 0.0f, 0.0f });
                    if (ui->PopStyleColor && isActive) {
                        ui->PopStyleColor(1);
                    }
                    if (picked) {
                        std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", t.name);
                        if (isRecActive) {
                            tapeNameEdited_    = true;
                            tapePickerRecWarn_ = true;
                        } else if (!isBusyRst) {
                            tapeNameEdited_    = false;
                            tapePickerRecWarn_ = false;
                            TasPendingCmd cmd{};
                            cmd.kind   = TasPendingCmdKind::LoadTape;
                            cmd.argStr = t.name;
                            dispatch(cmd);
                        } else {
                            tapeNameEdited_ = true;
                        }
                    }
                }
            }
            ui->EndCombo();
        }
    }

    if (tapePickerRecWarn_ && isRecActive) {
        const char* warnMsg = "Recording active - Stop or Save before loading";
        if (ui->TextColored) {
            ui->TextColored(MHW_OVL_COL32(255, 212, 82, 255), warnMsg);
        } else if (ui->Text) {
            ui->Text(warnMsg);
        }
    }

    if (ui->InputText) {
        if (ui->SetNextItemWidth) ui->SetNextItemWidth(availW);
        if (ui->InputText("##tas_tape_name", tapeNameBuf_, sizeof(tapeNameBuf_), "New / Save As name", kMhwOvlInputTextNone)) {
            tapeNameEdited_ = true;
        }
    }
    if (ui->Button) {
        if (ui->Button("Load##tas_tape_load", { btn3W, 0.0f })) {
            const std::string clean = TasEngine::SanitizeTapeName(tapeNameBuf_);
            if (!clean.empty()) {
                TasPendingCmd cmd{};
                cmd.kind   = TasPendingCmdKind::LoadTape;
                cmd.argStr = clean;
                dispatch(cmd);
                tapeNameEdited_    = false;
                tapePickerRecWarn_ = false;
            }
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Save##tas_tape_save", { btn3W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind = TasPendingCmdKind::SaveTape;
            dispatch(cmd);
            TasPendingCmd ref{};
            ref.kind = TasPendingCmdKind::RefreshTapeList;
            dispatch(ref);
            tapePickerRecWarn_ = false;
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Save As##tas_tape_saveas", { btn3W, 0.0f })) {
            const std::string clean = TasEngine::SanitizeTapeName(tapeNameBuf_);
            if (!clean.empty()) {
                TasPendingCmd cmd{};
                cmd.kind   = TasPendingCmdKind::SaveTape;
                cmd.argStr = clean;
                dispatch(cmd);
                TasPendingCmd ref{};
                ref.kind = TasPendingCmdKind::RefreshTapeList;
                dispatch(ref);
                tapeNameEdited_    = false;
                tapePickerRecWarn_ = false;
            }
        }
    }

    // ---- 5. Quest ID & Better-IN-Q Loadout ----
    const char* stLbl = BiqStageLabel(snap.biqStage, snap.restartSubStage);
    if (ui->InputInt) {
        const float qidLblW = ui->CalcTextSize ? ui->CalcTextSize("Quest ID", 0.0f).x : 58.0f;
        const float pillW   = (ui->CalcTextSize ? ui->CalcTextSize(stLbl, 0.0f).x : 42.0f) + 22.0f;
        const float qidInW  = std::max(100.0f, availW - qidLblW - pillW - gap * 2.0f);
        if (ui->AlignTextToFramePadding) ui->AlignTextToFramePadding();
        if (ui->Text) ui->Text("Quest ID");
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->SetNextItemWidth) ui->SetNextItemWidth(qidInW);
        if (ui->InputInt("##tas_quest_id", &questIdInput_, 1, 100)) {
            if (questIdInput_ < 0) questIdInput_ = 0;
        }
    }
    if (ui->SameLine && ui->StatusPill) {
        ui->SameLine(0.0f, gap);
        ui->StatusPill(stLbl,
                       biqConn ? MHW_OVL_COL32(34, 96, 134, 215) : MHW_OVL_COL32(70, 74, 84, 200),
                       biqConn ? MHW_OVL_COL32(102, 186, 238, 240) : MHW_OVL_COL32(130, 136, 150, 210),
                       MHW_OVL_COL32(240, 248, 255, 255));
    }

    // BIQ Match Badge
    if (snap.tapeBiqSetId > 0 && ui->TextColored) {
        bool idMatched   = false;
        bool nameMatched = false;
        std::int32_t matchedByNameId = -1;
        for (const auto& s : studio.biqSets) {
            if (s.id == snap.tapeBiqSetId) {
                idMatched = true;
                break;
            }
            if (snap.tapeBiqSetName[0] != '\0' && std::strcmp(s.name, snap.tapeBiqSetName) == 0) {
                nameMatched = true;
                matchedByNameId = s.id;
            }
        }
        char biqInfo[160]{};
        if (idMatched) {
            std::snprintf(biqInfo, sizeof(biqInfo), "[MATCH] Tape Set #%d (%s)", snap.tapeBiqSetId, snap.tapeBiqSetName);
            ui->TextColored(MHW_OVL_COL32(96, 230, 148, 255), biqInfo);
        } else if (nameMatched) {
            std::snprintf(biqInfo, sizeof(biqInfo), "[NAME->#%d] Tape '%s'", matchedByNameId, snap.tapeBiqSetName);
            ui->TextColored(MHW_OVL_COL32(255, 212, 82, 255), biqInfo);
        } else {
            std::snprintf(biqInfo, sizeof(biqInfo), "[MISMATCH] Tape Set #%d (%s)", snap.tapeBiqSetId, snap.tapeBiqSetName);
            ui->TextColored(MHW_OVL_COL32(255, 118, 108, 255), biqInfo);
        }
    }

    // Better-IN-Q Loadout Dropdown
    if (ui->BeginCombo && ui->EndCombo && ui->Selectable) {
        char preview[96] = "Auto (Tape/Live)";
        if (selectedBiqSetId_ == kBiqSetSkip) {
            std::snprintf(preview, sizeof(preview), "Skip (Keep Current)");
        } else if (selectedBiqSetId_ > 0) {
            std::snprintf(preview, sizeof(preview), "Set #%d", selectedBiqSetId_);
            for (const auto& s : studio.biqSets) {
                if (s.id == selectedBiqSetId_) {
                    std::snprintf(preview, sizeof(preview), "#%d %s", s.id, s.name);
                    break;
                }
            }
        }
        if (ui->SetNextItemWidth) ui->SetNextItemWidth(availW);
        if (ui->BeginCombo("##tas_biq_combo", preview)) {
            if (ui->Selectable("Auto (Tape/Live)##biq_auto", selectedBiqSetId_ == kBiqSetAuto, 0U, { 0.0f, 0.0f })) {
                selectedBiqSetId_ = kBiqSetAuto;
            }
            if (ui->Selectable("Skip (Keep Current)##biq_skip", selectedBiqSetId_ == kBiqSetSkip, 0U, { 0.0f, 0.0f })) {
                selectedBiqSetId_ = kBiqSetSkip;
            }
            for (const auto& s : studio.biqSets) {
                char item[160]{};
                std::snprintf(item, sizeof(item), "#%d %s##biq_s%d", s.id, s.name, s.id);
                if (ui->Selectable(item, selectedBiqSetId_ == s.id, 0U, { 0.0f, 0.0f })) {
                    selectedBiqSetId_ = s.id;
                }
            }
            ui->EndCombo();
        }
    }
    if (ui->Button) {
        if (ui->Button("Refresh BIQ##tas_biq_refresh", { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind = TasPendingCmdKind::RefreshBiqSets;
            dispatch(cmd);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Bind to Tape##tas_biq_bind", { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind    = TasPendingCmdKind::SetTapeBiqMeta;
            cmd.argBool = true; // Auto-save if idle & clean
            if (selectedBiqSetId_ > 0) {
                cmd.argI32 = selectedBiqSetId_;
                for (const auto& s : studio.biqSets) {
                    if (s.id == selectedBiqSetId_) {
                        cmd.argU32   = static_cast<std::uint32_t>(s.equip);
                        cmd.argU32_2 = static_cast<std::uint32_t>(s.itemStore);
                        cmd.argU32_3 = static_cast<std::uint32_t>(s.food);
                        cmd.argStr   = s.name;
                        cmd.argStr2  = s.foodName;
                        break;
                    }
                }
            } else {
                cmd.argI32 = -1; // clear binding
            }
            dispatch(cmd);
        }
    }

    // ---- 6. Embedded Tape Loadout (Base64 Scratch, 0-Dependency) ----
    if (ui->SeparatorText) ui->SeparatorText("Embedded Tape Loadout");
    const std::uint8_t eqFlags   = snap.equipFlagsPacked;
    const bool hasEq             = (eqFlags & kShmEquipHasEquip) != 0U;
    const bool hasIt             = (eqFlags & kShmEquipHasItems) != 0U;
    const bool eqApply           = (eqFlags & kShmEquipApplyEquip) != 0U;
    const bool eqLayered         = (eqFlags & kShmEquipApplyLayered) != 0U;
    const bool eqItems           = (eqFlags & kShmEquipApplyItems) != 0U;
    const bool eqRec             = (eqFlags & kShmEquipEmbedOnRec) != 0U;

    if (ui->TextColored) {
        if (hasEq && hasIt) {
            ui->TextColored(MHW_OVL_COL32(96, 230, 148, 255), "[EMBEDDED] Equip + Items + Radial");
        } else if (hasEq) {
            ui->TextColored(MHW_OVL_COL32(255, 212, 82, 255), "[EMBEDDED] Equip only (no items)");
        } else {
            ui->TextColored(MHW_OVL_COL32(160, 170, 185, 255), "[NONE] No embedded loadout in tape");
        }
    }
    if (ui->Button) {
        if (ui->Button("Stamp Live##tas_eq_stamp", { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind = TasPendingCmdKind::StampTapeEquip;
            dispatch(cmd);
        }
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Button("Stamp BIQ Set##tas_eq_biq", { btn2W, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind   = TasPendingCmdKind::StampEquipFromBiq;
            cmd.argI32 = (selectedBiqSetId_ > 0) ? selectedBiqSetId_ : -1;
            dispatch(cmd);
        }
        if (ui->Button("Clear Embedded##tas_eq_clear", { availW, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind = TasPendingCmdKind::ClearTapeEquip;
            dispatch(cmd);
        }
    }
    if (ui->Checkbox) {
        bool vApply = eqApply;
        bool vLay   = eqLayered;
        bool vItems = eqItems;
        bool vRec   = eqRec;
        auto sendCfg = [&](int ae, int al, int ai, int er) {
            TasPendingCmd cmd{};
            cmd.kind = TasPendingCmdKind::SetEquipConfig;
            auto b = [](int x) -> std::uint32_t { return (x < 0) ? 0xFFU : (x ? 1U : 0U); };
            cmd.argU32 = b(ae) | (b(al) << 8U) | (b(ai) << 16U) | (b(er) << 24U);
            dispatch(cmd);
        };
        if (ui->Checkbox("Apply##tas_eq_apply", &vApply))         sendCfg(vApply ? 1 : 0, -1, -1, -1);
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Checkbox("Layered##tas_eq_lay", &vLay))           sendCfg(-1, vLay ? 1 : 0, -1, -1);
        if (ui->Checkbox("Items/Radial##tas_eq_items", &vItems))  sendCfg(-1, -1, vItems ? 1 : 0, -1);
        if (ui->SameLine) ui->SameLine(0.0f, gap);
        if (ui->Checkbox("Embed on Rec##tas_eq_rec", &vRec))      sendCfg(-1, -1, -1, vRec ? 1 : 0);
    }
}

// ============================================================================
//  Sub-View 2: `Step` (Condition-Gated Stepping + Full Pause Input Latch)
// ============================================================================

void TasOverlayUi::DrawSubViewStep(const MhwOverlayTabCtx* ctx,
                                   const TasOverlaySnapshot& snap,
                                   float availW) noexcept {
    if (!ctx || !ctx->api || !ctx->api->ui) return;
    const MhwOverlayUiApi* ui = ctx->api->ui;
    TasEngine* eng = engine_;
    auto dispatch = [eng](const TasPendingCmd& cmd) noexcept {
        if (eng) eng->EnqueueUiCmd(cmd);
    };

    const float gap    = 5.0f;
    const float btn2W  = (availW - gap) * 0.5f;
    const float btn4W  = (availW - gap * 3.0f) * 0.25f;
    const float btn5W  = (availW - gap * 4.0f) * 0.20f;
    const float paramW = availW * 0.58f;

    // ---- 1. Condition-Gated Stepping (All 11 Kinds + 12 Cancel Filters) ----
    if (ui->SeparatorText) ui->SeparatorText("Condition-Gated Step");

    const bool csActive = (snap.flags & kShmFlagCondStepActive) != 0U;
    if (csActive) {
        char progBuf[96]{};
        std::snprintf(progBuf, sizeof(progBuf), "RUNNING: %s (%u/%uF)",
                      CondStepKindName(static_cast<TasCondStepKind>(snap.condStepKind)),
                      snap.condStepElapsedFrames, snap.condStepMaxFrames);
        if (ui->TextColored) {
            ui->TextColored(MHW_OVL_COL32(96, 224, 255, 255), progBuf);
        } else if (ui->Text) {
            ui->Text(progBuf);
        }
        if (ui->Button && ui->Button("Cancel StepUntil##tas_cs_cancel", { availW, 0.0f })) {
            TasPendingCmd cmd{};
            cmd.kind = TasPendingCmdKind::CancelStepUntil;
            dispatch(cmd);
        }
    } else if (snap.lastCondStepReason[0] != '\0') {
        const bool timedOut = (snap.flags & kShmFlagCondStepTimedOut) != 0U;
        if (ui->TextColored) {
            ui->TextColored(timedOut ? MHW_OVL_COL32(255, 140, 102, 255) : MHW_OVL_COL32(108, 232, 152, 255),
                            snap.lastCondStepReason);
        } else if (ui->Text) {
            ui->Text(snap.lastCondStepReason);
        }
    }

    static constexpr const char* kCondKindLabels[11] = {
        "GS Charge Level (Lv1..3)",
        "GS Overcharge <= N F",
        "Cancel Window Open",
        "Player Action Change",
        "Player Idle (1:0)",
        "Hitstop Enter",
        "Hitstop Exit (1.0x)",
        "Monster Action Change",
        "Part Flinch",
        "Part Break",
        "Fatalis Phase Change"
    };
    static constexpr const char* kCancelFilterLabels[12] = {
        "AnyExec", "ChargeY", "ChargeYBuf", "TackleB", "TackleBBuf", "RollA",
        "RollABuf", "Slinger", "GuardRT", "SheatheRB", "Move", "YB"
    };

    if (ui->Combo) {
        if (ui->SetNextItemWidth) ui->SetNextItemWidth(availW);
        (void)ui->Combo("##tas_cs_kind", &condKindIdx_, kCondKindLabels, 11);
        if (condKindIdx_ < 0) condKindIdx_ = 0;
        if (condKindIdx_ > 10) condKindIdx_ = 10;
    }

    const auto selKind = static_cast<TasCondStepKind>(condKindIdx_ + 1);

    // Context-sensitive parameter inputs (comfortable 58% item width so right labels never clip)
    if (selKind == TasCondStepKind::GsChargeLevel && ui->SliderInt) {
        if (ui->SetNextItemWidth) ui->SetNextItemWidth(paramW);
        (void)ui->SliderInt("Charge Lv##tas_cs_lv", &condChargeLv_, 1, 3, "Lv%d");
    } else if (selKind == TasCondStepKind::GsOverchargeMargin && ui->InputInt) {
        if (ui->SetNextItemWidth) ui->SetNextItemWidth(paramW);
        if (ui->InputInt("OC Margin F##tas_cs_oc", &condOcFrames_, 1, 5)) {
            if (condOcFrames_ < 0) condOcFrames_ = 0;
            if (condOcFrames_ > 120) condOcFrames_ = 120;
        }
    } else if (selKind == TasCondStepKind::CancelWindowOpen && ui->Combo) {
        if (ui->SetNextItemWidth) ui->SetNextItemWidth(paramW);
        (void)ui->Combo("Filter##tas_cs_cancel_flt", &condCancelFilterIdx_, kCancelFilterLabels, 12);
        if (condCancelFilterIdx_ < 0) condCancelFilterIdx_ = 0;
        if (condCancelFilterIdx_ > 11) condCancelFilterIdx_ = 11;
    } else if ((selKind == TasCondStepKind::PlayerActionChange || selKind == TasCondStepKind::EmActionChange) && ui->InputInt) {
        if (ui->SetNextItemWidth) ui->SetNextItemWidth(paramW);
        if (ui->InputInt("ActID (0=Any)##tas_cs_actid", &condActId_, 1, 10)) {
            if (condActId_ < 0) condActId_ = 0;
        }
    } else if ((selKind == TasCondStepKind::EmHeadFlinch || selKind == TasCondStepKind::EmHeadBreak) && ui->SliderInt) {
        if (ui->SetNextItemWidth) ui->SetNextItemWidth(paramW);
        const char* pFmt = (condPartIdx_ == 0) ? "Any Part" : "Part %d";
        (void)ui->SliderInt("Part##tas_cs_part", &condPartIdx_, 0, 16, pFmt);
    }

    if (ui->InputInt) {
        if (ui->SetNextItemWidth) ui->SetNextItemWidth(paramW);
        if (ui->InputInt("MaxF##tas_cs_maxf", &condMaxFrames_, 30, 300)) {
            if (condMaxFrames_ < 1) condMaxFrames_ = 1;
            if (condMaxFrames_ > 36000) condMaxFrames_ = 36000;
        }
    }

    if (ui->Button && ui->Button("Run StepUntil##tas_cs_run", { availW, 0.0f })) {
        TasPendingCmd cmd{};
        cmd.kind              = TasPendingCmdKind::StepUntil;
        cmd.condSpec.kind     = selKind;
        cmd.condSpec.maxFrames = ClampCondStepMaxFrames(static_cast<std::uint32_t>(condMaxFrames_));
        switch (selKind) {
            case TasCondStepKind::GsChargeLevel:
                cmd.condSpec.param = static_cast<std::uint32_t>(std::clamp(condChargeLv_, 1, 3));
                break;
            case TasCondStepKind::GsOverchargeMargin:
                cmd.condSpec.param = static_cast<std::uint32_t>(std::clamp(condOcFrames_, 0, 120));
                break;
            case TasCondStepKind::CancelWindowOpen:
                cmd.condSpec.param = static_cast<std::uint32_t>(std::clamp(condCancelFilterIdx_, 0, 11));
                break;
            case TasCondStepKind::PlayerActionChange:
            case TasCondStepKind::EmActionChange:
                cmd.condSpec.param = (condActId_ > 0) ? static_cast<std::uint32_t>(condActId_) : 0U;
                break;
            case TasCondStepKind::EmHeadFlinch:
            case TasCondStepKind::EmHeadBreak:
                cmd.condSpec.param = (condPartIdx_ <= 0) ? kCondPartAny : static_cast<std::uint32_t>(condPartIdx_ - 1);
                break;
            default:
                cmd.condSpec.param = 0U;
                break;
        }
        dispatch(cmd);
    }

    // ---- 2. Complete Pause Input Latch ----
    if (ui->SeparatorText) ui->SeparatorText("Pause Input Latch");

    const bool armed = (snap.latch.armed != 0U);
    if (ui->StatusPill) {
        if (armed) {
            ui->StatusPill("ARMED", MHW_OVL_COL32(175, 128, 22, 225), MHW_OVL_COL32(255, 212, 72, 255), MHW_OVL_COL32(255, 252, 240, 255));
        } else {
            ui->StatusPill("IDLE", MHW_OVL_COL32(56, 64, 78, 200), MHW_OVL_COL32(118, 130, 150, 210), MHW_OVL_COL32(210, 216, 226, 255));
        }
    }
    if (ui->SameLine && ui->SmallButton) {
        ui->SameLine(0.0f, 8.0f);
        if (ui->SmallButton("Clear Latch##tas_latch_clear")) {
            TasPendingCmd cmd{};
            cmd.kind = TasPendingCmdKind::ClearLatch;
            dispatch(cmd);
        }
    }

    // All 16 Pad Buttons with Independent H (Hold) and P (1F Pulse) toggles
    if (ui->BeginTable && ui->EndTable && ui->TableNextRow && ui->TableNextColumn && ui->SmallButton) {
        struct PadLatchSpec { const char* name; const char* tag; std::uint32_t bit; };
        constexpr PadLatchSpec kPad16[16] = {
            { "A",  "a",  kPadBitA     }, { "B",  "b",  kPadBitB     },
            { "X",  "x",  kPadBitX     }, { "Y",  "y",  kPadBitY     },
            { "LB", "lb", kPadBitLB    }, { "RB", "rb", kPadBitRB    },
            { "LT", "lt", kPadBitLT    }, { "RT", "rt", kPadBitRT    },
            { "DU", "du", kPadBitDU    }, { "DD", "dd", kPadBitDD    },
            { "DL", "dl", kPadBitDL    }, { "DR", "dr", kPadBitDR    },
            { "ST", "st", kPadBitStart }, { "BK", "bk", kPadBitBack  },
            { "L3", "l3", kPadBitL3    }, { "R3", "r3", kPadBitR3    }
        };
        const std::uint32_t tblFlags = static_cast<std::uint32_t>(
            kMhwOvlTableRowBg | kMhwOvlTableBordersInnerH | kMhwOvlTableBordersInnerV | kMhwOvlTableSizingStretchProp);
        if (ui->BeginTable("##tas_latch_pad16", 4, tblFlags, { availW, 0.0f })) {
            if (ui->TableSetupColumn) {
                ui->TableSetupColumn("Btn",          kMhwOvlTableColWidthFixed,   44.0f);
                ui->TableSetupColumn("Hold / Pulse", kMhwOvlTableColWidthStretch, 1.0f);
                ui->TableSetupColumn("Btn ",         kMhwOvlTableColWidthFixed,   44.0f);
                ui->TableSetupColumn("Hold / Pulse ",kMhwOvlTableColWidthStretch, 1.0f);
            }
            if (ui->TableHeadersRow) ui->TableHeadersRow();
            for (int r = 0; r < 8; ++r) {
                ui->TableNextRow(0.0f);
                for (int pair = 0; pair < 2; ++pair) {
                    const PadLatchSpec& sp = kPad16[r * 2 + pair];
                    const bool hOn = (snap.latch.holdPadButtons  & sp.bit) != 0U;
                    const bool pOn = (snap.latch.pulsePadButtons & sp.bit) != 0U;
                    if (ui->TableNextColumn() && ui->Text) {
                        ui->Text(sp.name);
                    }
                    if (ui->TableNextColumn()) {
                        char hLbl[24]{};
                        std::snprintf(hLbl, sizeof(hLbl), "H##tas_lh_%s", sp.tag);
                        if (ui->PushStyleColor && hOn) {
                            ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(196, 134, 24, 235));
                        }
                        if (ui->SmallButton(hLbl)) {
                            TasPendingCmd cmd{};
                            cmd.kind = TasPendingCmdKind::SetLatch;
                            cmd.argU32 = kUiLatchUpdateHold;
                            cmd.latchPod = snap.latch;
                            cmd.latchPod.holdPadButtons = snap.latch.holdPadButtons ^ sp.bit;
                            dispatch(cmd);
                        }
                        if (ui->PopStyleColor && hOn) ui->PopStyleColor(1);

                        if (ui->SameLine) ui->SameLine(0.0f, 8.0f);

                        char pLbl[24]{};
                        std::snprintf(pLbl, sizeof(pLbl), "P##tas_lp_%s", sp.tag);
                        if (ui->PushStyleColor && pOn) {
                            ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(36, 152, 196, 235));
                        }
                        if (ui->SmallButton(pLbl)) {
                            TasPendingCmd cmd{};
                            cmd.kind = TasPendingCmdKind::SetLatch;
                            cmd.argU32 = kUiLatchUpdatePulse;
                            cmd.latchPod = snap.latch;
                            cmd.latchPod.pulsePadButtons = snap.latch.pulsePadButtons ^ sp.bit;
                            dispatch(cmd);
                        }
                        if (ui->PopStyleColor && pOn) ui->PopStyleColor(1);
                    }
                }
            }
            ui->EndTable();
        }
    }

    // Hotbar 1F Pulse (F1..F4, K1..K8)
    const bool hbOpen = ui->CollapsingHeader
        ? ui->CollapsingHeader("Hotbar 1F Pulse##tas_latch_hb_hdr", 0U)
        : true;
    if (hbOpen && ui->Button) {
        struct HbSpec { const char* label; std::uint16_t bit; };
        constexpr HbSpec kHotbar[12] = {
            { "F1##tas_hb_f1", kHotbarBitF1 }, { "F2##tas_hb_f2", kHotbarBitF2 },
            { "F3##tas_hb_f3", kHotbarBitF3 }, { "F4##tas_hb_f4", kHotbarBitF4 },
            { "K1##tas_hb_k1", kHotbarBitK1 }, { "K2##tas_hb_k2", kHotbarBitK2 },
            { "K3##tas_hb_k3", kHotbarBitK3 }, { "K4##tas_hb_k4", kHotbarBitK4 },
            { "K5##tas_hb_k5", kHotbarBitK5 }, { "K6##tas_hb_k6", kHotbarBitK6 },
            { "K7##tas_hb_k7", kHotbarBitK7 }, { "K8##tas_hb_k8", kHotbarBitK8 }
        };
        for (int i = 0; i < 12; ++i) {
            if ((i % 4) != 0 && ui->SameLine) ui->SameLine(0.0f, gap);
            const bool on = (snap.latch.pulseHotbar & kHotbar[i].bit) != 0U;
            if (ui->PushStyleColor && on) {
                ui->PushStyleColor(kMhwOvlColButton, MHW_OVL_COL32(36, 152, 196, 235));
            }
            if (ui->Button(kHotbar[i].label, { btn4W, 0.0f })) {
                TasPendingCmd cmd{};
                cmd.kind                 = TasPendingCmdKind::SetLatch;
                cmd.argU32               = kUiLatchUpdateHotbar;
                cmd.latchPod             = snap.latch;
                cmd.latchPod.pulseHotbar = static_cast<std::uint16_t>(snap.latch.pulseHotbar ^ kHotbar[i].bit);
                dispatch(cmd);
            }
            if (ui->PopStyleColor && on) ui->PopStyleColor(1);
        }
    }

    // L-Stick & R-Stick (Presets + Cartesian + Polar)
    const bool stkOpen = ui->CollapsingHeader
        ? ui->CollapsingHeader("L/R Stick Latch##tas_latch_stk_hdr", kMhwOvlTreeNodeDefaultOpen)
        : true;
    if (stkOpen) {
        if (ui->Button) {
            struct StickPreset { const char* label; float x; float y; bool enable; };
            constexpr StickPreset kLPre[5] = {
                { "L:N##tas_ls_n", 0.0f, 1.0f, true }, { "L:S##tas_ls_s", 0.0f, -1.0f, true },
                { "L:W##tas_ls_w", -1.0f, 0.0f, true }, { "L:E##tas_ls_e", 1.0f, 0.0f, true },
                { "L:0##tas_ls_0", 0.0f, 0.0f, false }
            };
            for (int i = 0; i < 5; ++i) {
                if (i > 0 && ui->SameLine) ui->SameLine(0.0f, gap);
                if (ui->Button(kLPre[i].label, { btn5W, 0.0f })) {
                    TasPendingCmd cmd{};
                    cmd.kind              = TasPendingCmdKind::SetLatch;
                    cmd.argU32            = kUiLatchUpdateStick;
                    cmd.latchPod          = snap.latch;
                    cmd.latchPod.hasStick = kLPre[i].enable ? 1U : 0U;
                    cmd.latchPod.lx       = kLPre[i].x;
                    cmd.latchPod.ly       = kLPre[i].y;
                    if (!kLPre[i].enable) {
                        cmd.latchPod.rx = 0.0f;
                        cmd.latchPod.ry = 0.0f;
                        cmd.latchPod.lt = 0.0f;
                        cmd.latchPod.rt = 0.0f;
                    }
                    dispatch(cmd);
                }
            }
            constexpr StickPreset kRPre[5] = {
                { "R:N##tas_rs_n", 0.0f, 1.0f, true }, { "R:S##tas_rs_s", 0.0f, -1.0f, true },
                { "R:W##tas_rs_w", -1.0f, 0.0f, true }, { "R:E##tas_rs_e", 1.0f, 0.0f, true },
                { "R:0##tas_rs_0", 0.0f, 0.0f, true }
            };
            for (int i = 0; i < 5; ++i) {
                if (i > 0 && ui->SameLine) ui->SameLine(0.0f, gap);
                if (ui->Button(kRPre[i].label, { btn5W, 0.0f })) {
                    TasPendingCmd cmd{};
                    cmd.kind              = TasPendingCmdKind::SetLatch;
                    cmd.argU32            = kUiLatchUpdateStick;
                    cmd.latchPod          = snap.latch;
                    cmd.latchPod.hasStick = 1U;
                    cmd.latchPod.rx       = kRPre[i].x;
                    cmd.latchPod.ry       = kRPre[i].y;
                    dispatch(cmd);
                }
            }
        }
        if (ui->SliderFloat) {
            float lx = (snap.latch.hasStick != 0U) ? snap.latch.lx : 0.0f;
            float ly = (snap.latch.hasStick != 0U) ? snap.latch.ly : 0.0f;
            float rx = (snap.latch.hasStick != 0U) ? snap.latch.rx : 0.0f;
            float ry = (snap.latch.hasStick != 0U) ? snap.latch.ry : 0.0f;
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(paramW);
            bool chg = ui->SliderFloat("L-X##tas_latch_lx", &lx, -1.0f, 1.0f, "%.2f");
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(paramW);
            chg = ui->SliderFloat("L-Y##tas_latch_ly", &ly, -1.0f, 1.0f, "%.2f") || chg;
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(paramW);
            chg = ui->SliderFloat("R-X##tas_latch_rx", &rx, -1.0f, 1.0f, "%.2f") || chg;
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(paramW);
            chg = ui->SliderFloat("R-Y##tas_latch_ry", &ry, -1.0f, 1.0f, "%.2f") || chg;
            if (chg) {
                TasPendingCmd cmd{};
                cmd.kind              = TasPendingCmdKind::SetLatch;
                cmd.argU32            = kUiLatchUpdateStick;
                cmd.latchPod          = snap.latch;
                cmd.latchPod.hasStick = 1U;
                cmd.latchPod.lx       = ClampF(lx, -1.0f, 1.0f);
                cmd.latchPod.ly       = ClampF(ly, -1.0f, 1.0f);
                cmd.latchPod.rx       = ClampF(rx, -1.0f, 1.0f);
                cmd.latchPod.ry       = ClampF(ry, -1.0f, 1.0f);
                dispatch(cmd);
            }

            // Polar L-Stick helper (0 deg = Up/N, +90 = Right/E)
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(paramW);
            bool polChg = ui->SliderFloat("L-Ang##tas_lpol_ang", &latchLPolarAng_, -180.0f, 180.0f, "%.0f deg");
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(paramW);
            polChg = ui->SliderFloat("L-Mag##tas_lpol_mag", &latchLPolarMag_, 0.0f, 1.0f, "%.2f") || polChg;
            if (polChg) {
                const float rad = latchLPolarAng_ * kDegToRad;
                TasPendingCmd cmd{};
                cmd.kind              = TasPendingCmdKind::SetLatch;
                cmd.argU32            = kUiLatchUpdateStick;
                cmd.latchPod          = snap.latch;
                cmd.latchPod.hasStick = 1U;
                cmd.latchPod.lx       = ClampF(std::sin(rad) * latchLPolarMag_, -1.0f, 1.0f);
                cmd.latchPod.ly       = ClampF(std::cos(rad) * latchLPolarMag_, -1.0f, 1.0f);
                dispatch(cmd);
            }
        }
    }

    // Camera Override Latch
    const bool camOpen = ui->CollapsingHeader
        ? ui->CollapsingHeader("Camera Latch##tas_latch_cam_hdr", 0U)
        : true;
    if (camOpen) {
        if (!latchCamSynced_ && snap.latch.hasCam != 0U) {
            latchCamPitch_  = snap.latch.camPitch;
            latchCamYaw_    = snap.latch.camYaw;
            latchCamSynced_ = true;
        }
        bool camEn = (snap.latch.hasCam != 0U);
        if (ui->Checkbox && ui->Checkbox("Enable Cam Override##tas_latch_cam_en", &camEn)) {
            TasPendingCmd cmd{};
            cmd.kind              = TasPendingCmdKind::SetLatch;
            cmd.argU32            = kUiLatchUpdateCam;
            cmd.latchPod          = snap.latch;
            cmd.latchPod.hasCam   = camEn ? 1U : 0U;
            cmd.latchPod.camPitch = latchCamPitch_;
            cmd.latchPod.camYaw   = latchCamYaw_;
            dispatch(cmd);
        }
        if (ui->SliderFloat) {
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(paramW);
            (void)ui->SliderFloat("Pitch##tas_latch_cp", &latchCamPitch_, -80.0f, 80.0f, "%.1f");
            if (ui->SetNextItemWidth) ui->SetNextItemWidth(paramW);
            (void)ui->SliderFloat("Yaw##tas_latch_cy", &latchCamYaw_, -180.0f, 180.0f, "%.1f");
        }
        if (ui->Button) {
            if (ui->Button("Apply Cam##tas_latch_cam_apply", { btn2W, 0.0f })) {
                TasPendingCmd cmd{};
                cmd.kind              = TasPendingCmdKind::SetLatch;
                cmd.argU32            = kUiLatchUpdateCam;
                cmd.latchPod          = snap.latch;
                cmd.latchPod.hasCam   = 1U;
                cmd.latchPod.camPitch = latchCamPitch_;
                cmd.latchPod.camYaw   = latchCamYaw_;
                dispatch(cmd);
            }
            if (ui->SameLine) ui->SameLine(0.0f, gap);
            if (ui->Button("From Live##tas_latch_cam_live", { btn2W, 0.0f })) {
                latchCamPitch_ = snap.fullTel.camPitch;
                latchCamYaw_   = snap.fullTel.camYaw;
                TasPendingCmd cmd{};
                cmd.kind              = TasPendingCmdKind::SetLatch;
                cmd.argU32            = kUiLatchUpdateCam;
                cmd.latchPod          = snap.latch;
                cmd.latchPod.hasCam   = 1U;
                cmd.latchPod.camPitch = latchCamPitch_;
                cmd.latchPod.camYaw   = latchCamYaw_;
                dispatch(cmd);
            }
            if (ui->Button("Aim Head -> Latch##tas_latch_cam_aim", { availW, 0.0f })) {
                float p = 0.0f, y = 0.0f;
                if (ComputeFatalisHeadAimAnglesDeg(snap.fullTel, 0.0f, false, p, y)) {
                    latchCamPitch_ = p;
                    latchCamYaw_   = y;
                }
                TasPendingCmd cmd{};
                cmd.kind     = TasPendingCmdKind::EditAimHead;
                cmd.argU32   = snap.curFrame;
                cmd.argF32   = 0.0f;
                cmd.argBool  = false; // pitch+yaw
                cmd.argBool2 = true;  // apply to latch
                dispatch(cmd);
            }
        }
    }
}

} // namespace tas
