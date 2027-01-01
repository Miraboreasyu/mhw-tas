// ============================================================================
//  MHW:I 15.23 Standalone TAS Studio — Transport Toolbar Panel
// ============================================================================
#include "studio_app.h"
#include "studio_helpers.h"
#include "tas_config_macros.h"

#include "imgui.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace studio {

void TasStudioApp::RenderMenuAndToolbar() {
    const float uiScale         = std::max(0.75f, ImGui::GetFontSize() / 16.0f);
    const bool conn             = ipc_.IsConnected();
    const bool paused           = conn && hasShm_ && ((shm_.flags & tas::kShmFlagPaused) != 0U);
    const bool turbo            = conn && hasShm_ && ((shm_.flags & tas::kShmFlagTurbo) != 0U);
    const bool autoRecEnabled   = conn && hasShm_ && StudioIpcClient::IsAutoRecEnabled(shm_);
    const bool autoRecActive    = conn && hasShm_ && StudioIpcClient::IsAutoRecActive(shm_);
    const bool autoRecSuspended = autoRecEnabled && !autoRecActive && (shm_.mode != 0U);
    const bool renderSkipActive = conn && hasShm_ &&
        ((shm_.renderSkipActive != 0U) || ((shm_.flags & tas::kShmFlagRenderSkipActive) != 0U));
    const bool hasFfMtInfo      = conn && hasShm_ && StudioIpcClient::HasFfMtInfo(shm_);
    const bool ffMtActive       = hasFfMtInfo && StudioIpcClient::IsFfMtActive(shm_);
    const bool ffMtAutoLatched  = hasFfMtInfo && StudioIpcClient::IsFfMtAutoLatched(shm_);
    const bool ffMtTripped      = hasFfMtInfo && StudioIpcClient::IsFfMtTripped(shm_);
    const std::uint8_t activeFfMt1x = hasFfMtInfo ? StudioIpcClient::FfMt1xMode(shm_) : 1U;
    const std::uint8_t activeFfMtThr = hasFfMtInfo ? StudioIpcClient::FfMtEffThreads(shm_) : 1U;
    const bool show1xMtPill     = hasFfMtInfo && (ffMtTripped || (ffMtActive && !turbo));
    const std::uint8_t activeFfMode = (conn && hasShm_)
        ? ((shm_.ffMode == static_cast<std::uint8_t>(tas::TasFfMode::Render))
            ? static_cast<std::uint8_t>(tas::TasFfMode::Render)
            : static_cast<std::uint8_t>(tas::TasFfMode::RenderSkip))
        : static_cast<std::uint8_t>(tas::TasFfMode::RenderSkip);
    const bool isSkipMode       = (activeFfMode == static_cast<std::uint8_t>(tas::TasFfMode::RenderSkip));
    const std::uint16_t activePreviewMs =
        (conn && hasShm_ && shm_.ffPreviewMs >= tas::kTasFfPreviewMinMs && shm_.ffPreviewMs <= tas::kTasFfPreviewMaxMs)
            ? shm_.ffPreviewMs
            : tas::kTasFfPreviewDefaultMs;
    const float activeTargetFps = (conn && hasShm_ && shm_.targetFps >= 30.0f && shm_.targetFps <= 240.0f)
        ? shm_.targetFps
        : 60.0f;
    const float liveSimFps      = (conn && hasShm_ && shm_.liveSimFps > 0.0f && std::isfinite(shm_.liveSimFps))
        ? shm_.liveSimFps
        : 0.0f;
    const bool dirty            = conn
        ? (hasShm_ && ((shm_.flags & (tas::kShmFlagHasUnsavedRec | tas::kShmFlagHasUnsavedEdits)) != 0U))
        : offlineDirty_;
    const bool isRestarting     = conn && hasShm_ && (shm_.mode == 4U || shm_.mode == 5U);
    const bool rewindReady      = conn && hasShm_ && StudioIpcClient::IsRewindReady(shm_);
    const bool rewindCatchup    = conn && hasShm_ && StudioIpcClient::IsRewindCatchup(shm_);
    const bool rewindLegacyWarn = conn && hasShm_ && StudioIpcClient::HasRewindLegacyWarn(shm_);
    const bool hasGreenzone     = conn && hasShm_ && StudioIpcClient::HasRewindGreenzone(shm_);
    const bool freeCamEnabled   = conn && hasShm_ && StudioIpcClient::IsFreeCamEnabled(shm_);
    const bool freeCamDetached  = conn && hasShm_ && StudioIpcClient::IsFreeCamDetached(shm_);
    const bool freeCamPauseOnly = conn && hasShm_ && StudioIpcClient::IsFreeCamPauseOnly(shm_);
    const bool freeCamTainted   = conn && hasShm_ && StudioIpcClient::IsFreeCamSimTainted(shm_);
    const bool freeCamInvertY   = conn && hasShm_ && StudioIpcClient::IsFreeCamInvertY(shm_);
    const auto rewindStatus     = (conn && hasShm_)
        ? static_cast<tas::TasRewindStatus>(shm_.rewind.status)
        : tas::TasRewindStatus::NoBootDll;

    // Responsive group wrap helper: stays on the same line with optional `|` separator if enough
    // horizontal space remains; otherwise starts a new row so nothing clips past the right edge.
    auto remainingLineWidth = [&]() -> float {
        const float winRight  = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x - ImGui::GetStyle().WindowPadding.x;
        const float prevRight = ImGui::GetItemRectMax().x;
        return winRight - prevRight - ImGui::GetStyle().ItemSpacing.x;
    };
    auto sameLineOrWrap = [&](float neededWidth, bool drawSeparator = true) {
        const float sepExtra = drawSeparator ? (14.0f * uiScale) : 0.0f;
        if (remainingLineWidth() >= (neededWidth + sepExtra)) {
            ImGui::SameLine();
            if (drawSeparator) {
                ImGui::TextDisabled("|");
                ImGui::SameLine();
            }
        }
    };

    // ---- Row 1: Connection, Mode/Frame/Timer Badges, Tape Selector, Undo/Redo ----
    if (conn) {
        ImGui::TextColored(ImVec4(0.30f, 0.92f, 0.45f, 1.0f), "[LIVE PID %u]", ipc_.ConnectedPid());
        ImGui::SameLine();
        if (ImGui::SmallButton("Disconnect")) {
            const std::string curName = (hasShm_ && shm_.tapeName[0] != '\0')
                ? std::string(shm_.tapeName)
                : std::string(tapeNameBuf_);
            SyncOfflineMetaFromRemote(curName);
            if (hasShm_ && ((shm_.flags & (tas::kShmFlagHasUnsavedEdits | tas::kShmFlagHasUnsavedRec)) != 0U)) {
                offlineDirty_ = true;
            }
            autoConnect_ = false;
            ipc_.Disconnect();
            SetStatusBanner("Disconnected (offline mode active)");
        }
    } else {
        ImGui::TextColored(ImVec4(0.95f, 0.65f, 0.25f, 1.0f), "[OFFLINE]");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(76.0f * uiScale);
        ImGui::InputInt("##Pid", &manualPidInput_, 0, 0);
        ImGui::SameLine();
        if (ImGui::SmallButton("Attach")) {
            const std::uint32_t pid = (manualPidInput_ > 0)
                ? static_cast<std::uint32_t>(manualPidInput_)
                : StudioIpcClient::FindMhwProcessId();
            const char* suf = startupSuffix_.empty() ? nullptr : startupSuffix_.c_str();
            if (pid != 0U && ipc_.Connect(pid, suf)) {
                autoConnect_                  = true;
                autoConnectPausedBannerShown_ = false;
                detectedMhwPid_               = pid;
                lastLaunchMhwMs_ = 0ULL;
                if (ipc_.RemoteInfo().tasDir[0] != '\0') {
                    tasDir_ = ipc_.RemoteInfo().tasDir;
                    ScanLocalTapeList();
                }
                if (ipc_.RemoteInfo().tapeName[0] != '\0') {
                    std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", ipc_.RemoteInfo().tapeName);
                }
                hasSyncedOnce_          = false;
                biqSetsLoadedOnce_      = false;
                biqUserPicked_          = false;
                lastTapeBiqSigId_       = -999;
                lastLiveBiqActiveSetId_ = -999;
                lastTapeBiqSigName_.clear();
                lastTapeBiqSigTapeName_.clear();
                SetStatusBanner("Attached to PID " + std::to_string(pid));
            } else {
                SetStatusBanner(pid == 0U ? "MonsterHunterWorld.exe not found" : ipc_.LastError(), true);
            }
        }
        ImGui::SameLine();
        ImGui::Checkbox("Auto", &autoConnect_);
        ImGui::SameLine();
        const std::uint64_t nowLaunchMs = ::GetTickCount64();
        const bool launchCooldown = (lastLaunchMhwMs_ != 0ULL) && ((nowLaunchMs - lastLaunchMhwMs_) < 5000ULL);
        const bool mhwRunning     = (detectedMhwPid_ != 0U);
        const bool launchDisabled = mhwRunning || launchCooldown;
        ImGui::BeginDisabled(launchDisabled);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.52f, 0.30f, 1.0f));
        if (ImGui::SmallButton(launchCooldown ? "Launching...##LaunchMhw" : "Launch MHW##LaunchMhw")) {
            const std::uint32_t livePid = StudioIpcClient::FindMhwProcessId();
            detectedMhwPid_ = livePid;
            lastMhwProbeMs_ = nowLaunchMs;
            if (livePid != 0U) {
                SetStatusBanner("MonsterHunterWorld.exe is already running (PID " + std::to_string(livePid) + ")");
            } else {
                const HINSTANCE shRes = ::ShellExecuteW(
                    nullptr, L"open", L"steam://rungameid/582010", nullptr, nullptr, SW_SHOWNORMAL);
                const auto shCode = reinterpret_cast<std::intptr_t>(shRes);
                if (shCode > 32) {
                    lastLaunchMhwMs_ = nowLaunchMs;
                    autoConnect_     = true;
                    SetStatusBanner("Launching Monster Hunter: World via Steam... (Auto-attach enabled)");
                } else {
                    SetStatusBanner("Failed to launch MHW via Steam (ShellExecute error " + std::to_string(shCode) + ")", true);
                }
            }
        }
        ImGui::PopStyleColor();
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            if (mhwRunning) {
                ImGui::SetTooltip("MHW is already running (connecting...)");
            } else if (launchCooldown) {
                ImGui::SetTooltip("Steam launch requested — waiting for MonsterHunterWorld.exe...");
            } else {
                ImGui::SetTooltip("Launch Monster Hunter: World via Steam (steam://rungameid/582010)");
            }
        }
    }

    sameLineOrWrap(autoRecSuspended ? (365.0f * uiScale)
                                    : ((renderSkipActive || turbo || autoRecEnabled || autoRecActive || show1xMtPill)
                                           ? (350.0f * uiScale)
                                           : (240.0f * uiScale)));

    if (conn && hasShm_) {
        const bool pausedRec  = paused && ((shm_.flags & tas::kShmFlagPausedFromRec) != 0U);
        const bool pausedPlay = paused && ((shm_.flags & tas::kShmFlagPausedFromPlay) != 0U);
        const char* modeTxt   = EngineModeLabel(shm_.mode);
        ImVec4 modeCol        = EngineModeColor(shm_.mode, paused);
        if (shm_.mode == 3U) {
            if (pausedRec) {
                modeTxt = "PAUSED [REC]";
                modeCol = ImVec4(1.0f, 0.45f, 0.30f, 1.0f);
            } else if (pausedPlay) {
                modeTxt = "PAUSED [PLAY]";
                modeCol = ImVec4(0.95f, 0.72f, 0.20f, 1.0f);
            }
        }
        ImGui::TextColored(modeCol, "%s%s", modeTxt, turbo ? " [TURBO]" : "");
        if (autoRecActive) {
            ImGui::SameLine(0.0f, 6.0f * uiScale);
            DrawStatusPill("AUTO-REC",
                           IM_COL32(154, 28, 28, 245),
                           IM_COL32(255, 118, 72, 255),
                           IM_COL32(255, 244, 236, 255),
                           uiScale);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Auto-Record ACTIVE: recording hunt with a fresh random MasterSeed.\n"
                                  "Auto-saves to tas\\auto\\ on reset or quest leave (clears kept forever, resets keep 20).");
            }
        } else if (autoRecSuspended) {
            ImGui::SameLine(0.0f, 6.0f * uiScale);
            DrawStatusPill("AUTO:PAUSED",
                           IM_COL32(62, 66, 74, 235),
                           IM_COL32(142, 148, 160, 220),
                           IM_COL32(198, 204, 214, 255),
                           uiScale);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Manual mode active — AutoRec is suspended until Stop/IDLE (manual Rec saves to manual tape, NOT tas/auto/)");
            }
        } else if (autoRecEnabled) {
            ImGui::SameLine(0.0f, 6.0f * uiScale);
            DrawStatusPill("AUTO",
                           IM_COL32(118, 76, 14, 240),
                           IM_COL32(250, 192, 58, 255),
                           IM_COL32(255, 238, 178, 255),
                           uiScale);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Auto-Record ARMED: waiting in Hub / for next quest or BetterINQ reset.\n"
                                  "Fresh random seed every quest/reset; auto-saves to tas\\auto\\ (clears kept forever, resets keep 20).");
            }
        }
        if (renderSkipActive) {
            ImGui::SameLine(0.0f, 6.0f * uiScale);
            DrawStatusPill("SKIP",
                           IM_COL32(14, 92, 104, 240),
                           IM_COL32(46, 242, 235, 255),
                           IM_COL32(195, 255, 252, 255),
                           uiScale);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Turbo Tier-2 Render-Skip ACTIVE (preview every %ums).\n"
                                  "Simulation runs full-speed while 3D scene rendering is skipped between previews.",
                                  static_cast<unsigned>(activePreviewMs));
            }
        }
        if (ffMtTripped) {
            ImGui::SameLine(0.0f, 6.0f * uiScale);
            DrawStatusPill("MT:TRIP",
                           IM_COL32(138, 28, 28, 245),
                           IM_COL32(255, 110, 90, 255),
                           IM_COL32(255, 236, 232, 255),
                           uiScale);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Scoped-MT foreign-thread RNG tripwire triggered (fell back safely to 1T).\n"
                                  "Run '$rng tas ffmt status' for RVA/stack or '$rng tas ffmt reset' to re-arm.");
            }
        } else if (ffMtActive && !turbo) {
            char mtLbl[24]{};
            std::snprintf(mtLbl, sizeof(mtLbl), ffMtAutoLatched ? "MT:%uT*" : "MT:%uT",
                          static_cast<unsigned>(activeFfMtThr));
            ImGui::SameLine(0.0f, 6.0f * uiScale);
            DrawStatusPill(mtLbl,
                           IM_COL32(22, 92, 62, 240),
                           IM_COL32(72, 224, 152, 255),
                           IM_COL32(214, 255, 236, 255),
                           uiScale);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("1x Bounded Scoped-MT ACTIVE (%u threads, mode=%s%s).\n"
                                  "Accelerates safe Render/Umbra/Scene/Unit scopes during 1x Record/Play.",
                                  static_cast<unsigned>(activeFfMtThr),
                                  (activeFfMt1x == 2U) ? "On" : ((activeFfMt1x == 1U) ? "Auto" : "Off"),
                                  ffMtAutoLatched ? " - auto-latched on overload" : "");
            }
        }
        // Rewind Status Badge (`REWIND [30s / 412MB]` vs `DX12: RERUN ONLY` vs `REWIND:NO BOOT`)
        {
            ImGui::SameLine(0.0f, 6.0f * uiScale);
            char rwLbl[48]{};
            ImU32 bgCol = IM_COL32(62, 66, 74, 235);
            ImU32 bdCol = IM_COL32(142, 148, 160, 220);
            ImU32 txCol = IM_COL32(210, 214, 224, 255);
            if (rewindCatchup) {
                std::snprintf(rwLbl, sizeof(rwLbl), "REWIND...");
                bgCol = IM_COL32(14, 92, 104, 245);
                bdCol = IM_COL32(52, 238, 225, 255);
                txCol = IM_COL32(210, 255, 252, 255);
            } else if (rewindReady) {
                const float winSec = hasGreenzone
                    ? (static_cast<float>(shm_.rewind.ringNewestFrame - shm_.rewind.ringOldestFrame) / activeTargetFps)
                    : 0.0f;
                std::snprintf(rwLbl, sizeof(rwLbl), "REWIND [%.0fs / %uMB]",
                              static_cast<double>(winSec),
                              static_cast<unsigned>(shm_.rewind.usedMb));
                bgCol = IM_COL32(18, 92, 54, 242);
                bdCol = IM_COL32(66, 226, 138, 255);
                txCol = IM_COL32(218, 255, 232, 255);
            } else if (shm_.rewind.isD3D12 != 0U || rewindStatus == tas::TasRewindStatus::Dx12Unsupported) {
                std::snprintf(rwLbl, sizeof(rwLbl), "DX12: RERUN ONLY");
                bgCol = IM_COL32(66, 68, 76, 235);
                bdCol = IM_COL32(146, 150, 162, 220);
                txCol = IM_COL32(204, 208, 218, 255);
            } else if (shm_.rewind.bootPresent == 0U || rewindStatus == tas::TasRewindStatus::NoBootDll) {
                std::snprintf(rwLbl, sizeof(rwLbl), "REWIND:NO BOOT");
                bgCol = IM_COL32(118, 76, 14, 240);
                bdCol = IM_COL32(250, 192, 58, 255);
                txCol = IM_COL32(255, 238, 178, 255);
            } else if (rewindStatus == tas::TasRewindStatus::Failed) {
                std::snprintf(rwLbl, sizeof(rwLbl), "REWIND:ERR (%u)", static_cast<unsigned>(shm_.rewind.failCount));
                bgCol = IM_COL32(138, 28, 28, 245);
                bdCol = IM_COL32(255, 110, 90, 255);
                txCol = IM_COL32(255, 236, 232, 255);
            } else {
                std::snprintf(rwLbl, sizeof(rwLbl), "REWIND:OFF");
            }
            DrawStatusPill(rwLbl, bgCol, bdCol, txCol, uiScale);
            if (ImGui::IsItemHovered()) {
                if (rewindReady) {
                    if (hasGreenzone) {
                        ImGui::SetTooltip("DX11 In-Process Rewind READY\n"
                                          "Greenzone: F%u..F%u (%u keyframes, every %uF)\n"
                                          "RAM: %u / %u MB | Last Restore: %u ms | Failures: %u%s",
                                          shm_.rewind.ringOldestFrame, shm_.rewind.ringNewestFrame,
                                          static_cast<unsigned>(shm_.rewind.keyframeCount),
                                          shm_.rewind.keyframeIntervalF,
                                          shm_.rewind.usedMb, shm_.rewind.budgetMb,
                                          shm_.rewind.lastRestoreMs, shm_.rewind.failCount,
                                          rewindLegacyWarn ? "\nWARNING: Legacy v1 THK/Crit plugin active (update for exact rewind)" : "");
                    } else {
                        ImGui::SetTooltip("DX11 In-Process Rewind READY (ring empty; capturing during active quest Record/Play)\n"
                                          "Budget: %u MB | Interval: %uF | Failures: %u",
                                          shm_.rewind.budgetMb, shm_.rewind.keyframeIntervalF, shm_.rewind.failCount);
                    }
                } else if (shm_.rewind.isD3D12 != 0U || rewindStatus == tas::TasRewindStatus::Dx12Unsupported) {
                    ImGui::SetTooltip("DirectX 12 active — instant rewind requires DirectX 11.\n"
                                      "All rewind requests transparently fall back to RerunTo.");
                } else if (shm_.rewind.bootPresent == 0U || rewindStatus == tas::TasRewindStatus::NoBootDll) {
                    ImGui::SetTooltip("mhw_tas_boot.dll not loaded in nativePC\\plugins\\ (or loaded too late).\n"
                                      "Install mhw_tas_boot.dll + SPL winmm.dll for instant DX11 rewind; RerunTo still works.");
                } else {
                    ImGui::SetTooltip("Rewind subsystem status=%u (enabled=%u, failures=%u)",
                                      static_cast<unsigned>(shm_.rewind.status),
                                      static_cast<unsigned>(shm_.rewind.enabled),
                                      shm_.rewind.failCount);
                }
            }
            if (rewindLegacyWarn) {
                ImGui::SameLine(0.0f, 4.0f * uiScale);
                DrawStatusPill("!RNG",
                               IM_COL32(128, 72, 16, 240),
                               IM_COL32(255, 190, 62, 255),
                               IM_COL32(255, 240, 190, 255),
                               uiScale);
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Non-vanilla legacy v1 rng_thk.dll / rng_crit.dll detected.\n"
                                      "Update MIRA plugins to v2 (CaptureRuntimeBlob) for 0-ULP rewind with THK/Crit presets.");
                }
            }
            if (freeCamTainted) {
                ImGui::SameLine(0.0f, 4.0f * uiScale);
                DrawStatusPill("FREECAM:VIEW",
                               IM_COL32(142, 88, 16, 242),
                               IM_COL32(255, 198, 68, 255),
                               IM_COL32(255, 244, 212, 255),
                               uiScale);
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Active-play Free-Orbit Camera was used during this playback session.\n"
                                      "TakeOver / Savestate / Rebaseline are guarded against frustum-cull drift:\n"
                                      "Rewind to a pre-FreeCam keyframe, Load a Savestate, or run Play -r before splicing.");
                }
            } else if (freeCamDetached) {
                ImGui::SameLine(0.0f, 4.0f * uiScale);
                DrawStatusPill("FREECAM",
                               IM_COL32(18, 102, 118, 242),
                               IM_COL32(72, 232, 248, 255),
                               IM_COL32(216, 254, 255, 255),
                               uiScale);
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Hunter-following Free-Orbit Camera ACTIVE (Right Stick / Mouse to orbit, Wheel to zoom).\n"
                                      "Press R3 or click FreeCam -> Reset View to snap back to the recorded camera.");
                }
            }
        }
        ImGui::SameLine();
        ImGui::Text("F %u / %u", shm_.curFrame, shm_.totalFrames);
        ImGui::SameLine();
        char qbuf[32]{};
        FormatQuestTimer(shm_.telemetry.hasQuestTimer ? shm_.telemetry.questElapsedSec : -1.0, qbuf, sizeof(qbuf));
        ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.0f, 1.0f), "QT %s", qbuf);

        const bool isSimActive = (shm_.mode == 1U || shm_.mode == 2U || shm_.mode == 5U);
        if ((turbo || renderSkipActive || isSimActive) && liveSimFps > 0.5f) {
            const float speedMul = liveSimFps / activeTargetFps;
            char simFpsBuf[48]{};
            std::snprintf(simFpsBuf, sizeof(simFpsBuf), "%.0f FPS (%.1fx)",
                          static_cast<double>(liveSimFps), static_cast<double>(speedMul));
            sameLineOrWrap(ImGui::CalcTextSize(simFpsBuf).x + 8.0f * uiScale, /*drawSeparator=*/false);
            const ImVec4 simCol = renderSkipActive
                ? ImVec4(0.18f, 0.96f, 0.92f, 1.0f)
                : (turbo ? ImVec4(1.00f, 0.82f, 0.25f, 1.0f)
                         : ImVec4(0.68f, 0.84f, 0.74f, 1.0f));
            ImGui::TextColored(simCol, "%s", simFpsBuf);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Live wall-clock simulation speed: %.1f FPS (%.2fx of %.0f FPS target)\n"
                                  "FF Mode: %s | Render-Skip: %s | Preview: %ums",
                                  static_cast<double>(liveSimFps),
                                  static_cast<double>(speedMul),
                                  static_cast<double>(activeTargetFps),
                                  isSkipMode ? "Skip (Tier-2)" : "Render (Tier-1)",
                                  renderSkipActive ? "ACTIVE" : "idle",
                                  static_cast<unsigned>(activePreviewMs));
            }
        }
    } else {
        ImGui::TextDisabled("Frames: %zu", frames_.size());
    }

    sameLineOrWrap(480.0f * uiScale);

    ImGui::Text("Tape:");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(135.0f * uiScale);
    ImGui::InputText("##TapeName", tapeNameBuf_, sizeof(tapeNameBuf_));
    ImGui::SameLine();
    if (ImGui::BeginCombo("##TapeList", "", ImGuiComboFlags_NoPreview | ImGuiComboFlags_PopupAlignLeft)) {
        std::size_t manualCnt = 0U;
        std::size_t autoCnt   = 0U;
        for (const auto& t : availableTapes_) {
            if (IsAutoTapeName(t)) ++autoCnt;
            else ++manualCnt;
        }

        auto drawFilterBtn = [&](const char* lbl, int mode) {
            const bool active = (tapeListFilter_ == mode);
            if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.48f, 0.74f, 1.0f));
            if (ImGui::SmallButton(lbl)) {
                tapeListFilter_ = mode;
            }
            if (active) ImGui::PopStyleColor();
        };
        char allLbl[32]{}, manLbl[32]{}, autoLbl[32]{};
        std::snprintf(allLbl,  sizeof(allLbl),  "All (%zu)##TfAll",  availableTapes_.size());
        std::snprintf(manLbl,  sizeof(manLbl),  "Manual (%zu)##TfMan", manualCnt);
        std::snprintf(autoLbl, sizeof(autoLbl), "Auto (%zu)##TfAuto",  autoCnt);
        drawFilterBtn(allLbl,  0); ImGui::SameLine();
        drawFilterBtn(manLbl,  1); ImGui::SameLine();
        drawFilterBtn(autoLbl, 2); ImGui::SameLine();
        if (ImGui::SmallButton("Refresh##TfRef")) ScanLocalTapeList();

        ImGui::Separator();

        const bool showManual = (tapeListFilter_ == 0 || tapeListFilter_ == 1);
        const bool showAuto   = (tapeListFilter_ == 0 || tapeListFilter_ == 2);

        if (showManual) {
            if (tapeListFilter_ == 0 && manualCnt > 0U && autoCnt > 0U) {
                ImGui::TextDisabled("-- Manual (%zu) --", manualCnt);
            }
            for (const auto& t : availableTapes_) {
                if (IsAutoTapeName(t)) continue;
                const bool sel = (t == tapeNameBuf_);
                if (ImGui::Selectable(t.c_str(), sel)) {
                    std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", t.c_str());
                    OnTapeSelectionChangedInUi();
                }
            }
            if (manualCnt == 0U && tapeListFilter_ == 1) {
                ImGui::TextDisabled("(no manual tapes)");
            }
        }

        if (showAuto) {
            if (tapeListFilter_ == 0 && manualCnt > 0U && autoCnt > 0U) {
                ImGui::Separator();
                ImGui::TextDisabled("-- Auto (tas/auto/, %zu) --", autoCnt);
            }
            for (const auto& t : availableTapes_) {
                if (!IsAutoTapeName(t)) continue;
                const bool sel = (t == tapeNameBuf_);
                const AutoTapeTag tag = ClassifyAutoTapeTag(t);
                const std::string stem = StripAutoPrefix(t);
                char itemLbl[128]{};
                std::snprintf(itemLbl, sizeof(itemLbl), "%s %s##%s",
                              AutoTapeTagLabel(tag), stem.c_str(), t.c_str());
                ImGui::PushStyleColor(ImGuiCol_Text, AutoTapeTagColor(tag));
                const bool picked = ImGui::Selectable(itemLbl, sel);
                ImGui::PopStyleColor();
                if (picked) {
                    std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", t.c_str());
                    const std::string manualStem = SanitizeBranchNameStudio(t.c_str());
                    if (!manualStem.empty()) {
                        std::snprintf(forkNameBuf_, sizeof(forkNameBuf_), "%s", manualStem.c_str());
                    }
                    OnTapeSelectionChangedInUi();
                }
            }
            if (autoCnt == 0U && tapeListFilter_ == 2) {
                ImGui::TextDisabled("(no auto-recorded tapes in tas/auto/ yet)");
            }
        }

        if (availableTapes_.empty() && tapeListFilter_ == 0) {
            ImGui::TextDisabled("(no .mtas tapes found)");
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Load")) {
        if (conn) {
            std::string msg;
            const std::string requestedName(tapeNameBuf_);
            const bool ok = ipc_.LoadTape(requestedName.c_str(), &msg);
            if (ok) {
                FinalizeRemoteLoadUi(requestedName.c_str());
                if (IsAutoTapeName(std::string(tapeNameBuf_))) {
                    const std::string manualStem = SanitizeBranchNameStudio(tapeNameBuf_);
                    if (!manualStem.empty()) {
                        std::snprintf(forkNameBuf_, sizeof(forkNameBuf_), "%s", manualStem.c_str());
                    }
                }
            }
            SetStatusBanner(ok ? ("Loaded: " + msg) : ipc_.LastError(), !ok);
        } else {
            LoadOfflineTapeByName(tapeNameBuf_);
        }
    }
    if (!conn) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Open...")) {
            std::string chosen;
            if (BrowseOpenMtasDialog(tasDir_, chosen)) {
                LoadOfflineTapeByName(chosen.c_str());
            }
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Browse for any .mtas file on disk (supports Unicode paths)");
        }
    }
    ImGui::SameLine();
    if (dirty) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.70f, 0.35f, 0.12f, 1.0f));
    {
        const float padX = ImGui::GetStyle().FramePadding.x;
        const float saveBtnW = std::ceil(
            std::max(ImGui::CalcTextSize("Save*").x, ImGui::CalcTextSize("Save").x) + padX * 2.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padX, 0.0f));
        const bool saveClicked = ImGui::Button(dirty ? "Save*##SaveTape" : "Save##SaveTape", ImVec2(saveBtnW, 0.0f));
        ImGui::PopStyleVar();
        if (saveClicked) {
            if (conn) {
                std::string msg;
                const bool ok = ipc_.SaveTape(tapeNameBuf_, &msg);
                if (ok) {
                    ScanLocalTapeList();
                    branchesDirty_ = true;
                    RefreshSelectedTapeRngHeader(/*force=*/true);
                }
                SetStatusBanner(ok ? ("Saved: " + msg) : ipc_.LastError(), !ok);
            } else {
                SaveOfflineTapeByName(tapeNameBuf_);
            }
        }
    }
    if (dirty) ImGui::PopStyleColor();
    if (!conn) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Save As...")) {
            std::string chosen;
            if (BrowseSaveMtasDialog(tasDir_, tapeNameBuf_, chosen)) {
                SaveOfflineTapeByName(chosen.c_str());
            }
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Save offline tape to a chosen .mtas file path");
        }
    }

    ImGui::SameLine();
    if (ImGui::SmallButton("Backups")) {
        ScanBackups();
        openBackupsModal_ = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("View & restore auto-archived tape backups from tas\\backups\\ (created automatically before any overwrite)");
    }

    ImGui::SameLine();
    ImGui::BeginDisabled(undoStack_.empty());
    if (ImGui::SmallButton("Undo")) PerformUndo();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(redoStack_.empty());
    if (ImGui::SmallButton("Redo")) PerformRedo();
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (ImGui::SmallButton("Reset Layout")) {
        dockInitialized_ = false;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("v" TAS_STUDIO_VERSION_STR);

    // Dismissible Rewind Failure-Log Alert Toast
    if (showRewindFailToast_) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.45f, 0.10f, 0.10f, 0.92f));
        ImGui::PushStyleColor(ImGuiCol_Border,  ImVec4(0.95f, 0.35f, 0.30f, 1.0f));
        const float toastH = ImGui::GetFrameHeight() + 8.0f * uiScale;
        if (ImGui::BeginChild("##RewindFailToast", ImVec2(0.0f, toastH), true,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.80f, 1.0f),
                               "REWIND FAILURE LOG: %s", rewindFailToastLog_.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Open Logs##RwToast")) {
                const std::string logsDir = JoinPath(tasDir_, "logs");
                const std::wstring wDir = Utf8ToWide(logsDir.c_str());
                if (!wDir.empty()) {
                    ::ShellExecuteW(nullptr, L"open", wDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                }
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Dismiss##RwToast")) {
                showRewindFailToast_ = false;
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor(2);
    }

    // ---- Row 2: Live Transport + Rewind + Re-run To F[K+off] + Slow-Mo + FF ----
    ImGui::BeginDisabled(!conn);
    {
        const float pauseResumeW = std::ceil(
            std::max(ImGui::CalcTextSize("Resume").x, ImGui::CalcTextSize("Pause").x) +
            ImGui::GetStyle().FramePadding.x * 2.0f);
        if (ImGui::Button(paused ? "Resume##PauseResume" : "Pause##PauseResume", ImVec2(pauseResumeW, 0.0f))) {
            std::string msg;
            const bool ok = paused ? ipc_.Resume(&msg) : ipc_.Pause(&msg);
            SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("+1F")) {
        std::string msg;
        const bool ok = ipc_.StepFrames(1U, &msg);
        SetStatusBanner(ok ? "+1F" : ipc_.LastError(), !ok);
    }
    ImGui::SameLine();
    if (ImGui::Button("+5F")) {
        std::string msg;
        const bool ok = ipc_.StepFrames(5U, &msg);
        SetStatusBanner(ok ? "+5F" : ipc_.LastError(), !ok);
    }
    ImGui::SameLine();
    if (ImGui::Button("+10F")) {
        std::string msg;
        const bool ok = ipc_.StepFrames(10U, &msg);
        SetStatusBanner(ok ? "+10F" : ipc_.LastError(), !ok);
    }
    // Instant Rewind buttons (`-300F / -60F / -10F / -1F`) + Savestate Slots (`States`)
    {
        const bool canRewindBtn = conn && !isRestarting && rewindReady && hasGreenzone;
        ImGui::SameLine();
        ImGui::TextDisabled("|");
        ImGui::BeginDisabled(!canRewindBtn);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.46f, 0.36f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18f, 0.58f, 0.46f, 1.0f));
        static constexpr struct { std::uint32_t delta; const char* lbl; } kRwBtns[] = {
            { 300U, "-300F" },
            {  60U, "-60F"  },
            {  10U, "-10F"  },
            {   1U, "-1F"   }
        };
        for (const auto& b : kRwBtns) {
            ImGui::SameLine();
            if (ImGui::Button(b.lbl)) {
                TriggerRewindRelative(b.delta);
            }
        }
        ImGui::PopStyleColor(2);
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("Instant DX11 Rewind (Hotkeys: Backspace=-1F, Shift+Bksp=-10F, Ctrl+Bksp=-60F)");
        }

        ImGui::SameLine();
        ImGui::BeginDisabled(!conn || isRestarting || !rewindReady);
        if (ImGui::Button("States##RwSlots")) {
            ImGui::OpenPopup("##RewindStatesPopup");
        }
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("Save/Load 5 named Savestate Slots (Hotkeys: Shift+F5..F9 Save, F5..F9 Load) & Rewind Config");
        }
        if (ImGui::BeginPopup("##RewindStatesPopup")) {
            ImGui::TextDisabled("Savestate Slots (F5..F9 Load | Shift+F5..F9 Save)");
            ImGui::Separator();
            for (std::uint32_t s = 0U; s < tas::kTasRewindSlotCount; ++s) {
                const std::uint32_t sf = hasShm_ ? shm_.rewind.slotFrames[s] : tas::kTasRewindSlotEmpty;
                const bool occupied = (sf != tas::kTasRewindSlotEmpty);
                ImGui::PushID(static_cast<int>(s));
                char saveLbl[24]{};
                std::snprintf(saveLbl, sizeof(saveLbl), "Save S%u", static_cast<unsigned>(s + 1U));
                if (ImGui::SmallButton(saveLbl)) {
                    TriggerSaveLoadSlot(s, true);
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                ImGui::BeginDisabled(!occupied);
                char loadLbl[48]{};
                if (occupied) {
                    std::snprintf(loadLbl, sizeof(loadLbl), "Load S%u (F%u)##LoadSlot", static_cast<unsigned>(s + 1U), sf);
                } else {
                    std::snprintf(loadLbl, sizeof(loadLbl), "Load S%u (empty)##LoadSlot", static_cast<unsigned>(s + 1U));
                }
                if (ImGui::SmallButton(loadLbl)) {
                    TriggerSaveLoadSlot(s, false);
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            ImGui::Separator();
            ImGui::TextDisabled("Ring Config (%u / %u MB, every %uF)",
                                hasShm_ ? shm_.rewind.usedMb : 0U,
                                hasShm_ ? shm_.rewind.budgetMb : 0U,
                                hasShm_ ? shm_.rewind.keyframeIntervalF : 60U);
            static constexpr std::uint32_t kBudgets[] = { 512U, 1024U, 2048U };
            for (std::size_t bi = 0U; bi < 3U; ++bi) {
                if (bi > 0U) ImGui::SameLine();
                char bl[24]{};
                std::snprintf(bl, sizeof(bl), "%uMB##RwB", static_cast<unsigned>(kBudgets[bi]));
                const bool sel = hasShm_ && (shm_.rewind.budgetMb == kBudgets[bi]);
                if (sel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.56f, 0.36f, 1.0f));
                if (ImGui::SmallButton(bl)) {
                    std::string msg;
                    const bool ok = ipc_.RewindSetConfig(kBudgets[bi], 0U, 0xFFU, 0xFFU, &msg);
                    SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
                }
                if (sel) ImGui::PopStyleColor();
            }
            bool diagOn = hasShm_ && (shm_.rewind.diagScan != 0U);
            if (ImGui::Checkbox("Dangling-Ptr Diag Scan", &diagOn)) {
                std::string msg;
                const bool ok = ipc_.RewindSetConfig(0U, 0U, 0xFFU, diagOn ? 1U : 0U, &msg);
                SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
            }
            if (ImGui::SmallButton("Clear Ring##RwClr")) {
                std::string msg;
                const bool ok = ipc_.RewindClear(&msg);
                SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Stop")) {
        std::string msg;
        const bool ok = ipc_.Stop(&msg);
        SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
    }
    // Only show `Abort Rec` for active/paused/unsaved recordings (`kShmFlagHasUnsavedRec`),
    // NEVER for metadata/frame edits (`kShmFlagHasUnsavedEdits`, which only highlights `Save*`).
    const bool isRecOrPausedRec = conn && hasShm_ &&
        (shm_.mode == 1U ||
         (shm_.mode == 3U && ((shm_.flags & tas::kShmFlagPausedFromRec) != 0U)) ||
         ((shm_.flags & tas::kShmFlagHasUnsavedRec) != 0U));
    if (isRecOrPausedRec) {
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.82f, 0.44f, 0.12f, 1.0f));
        if (ImGui::Button("Abort Rec")) {
            std::string msg;
            const bool ok = ipc_.AbortRecord(&msg);
            if (ok) {
                hasSyncedOnce_ = false;
            }
            SetStatusBanner(ok ? "Aborted recording (unsaved discarded; disk tape untouched)" : ipc_.LastError(), !ok);
        }
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Discard unsaved recording WITHOUT overwriting disk .mtas and reload the original tape!");
        }
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(isRestarting);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.56f, 0.32f, 1.0f));
    if (ImGui::Button("Play -r")) {
        std::string msg;
        RefreshSelectedTapeRngHeader(/*force=*/false);
        const bool sameLoadedTape = hasShm_ && (std::strcmp(tapeNameBuf_, shm_.tapeName) == 0);
        const bool hasSelDiskMeta = hasCachedTapeRng_ && (cachedTapeRngName_ == tapeNameBuf_);
        // Never let stale `questIdInput_` misdirect replay: pass tape's `[meta] quest_id` (or 0=auto).
        const std::uint32_t playQuestId = (hasSelDiskMeta && cachedTapeRngMeta_.questId > 0U)
            ? cachedTapeRngMeta_.questId
            : 0U;
        const std::int32_t playSetId = (biqUserPicked_ || sameLoadedTape) ? selectedBiqSetId_ : tas::kBiqSetAuto;
        const bool ok = ipc_.StartPlay(tapeNameBuf_, true, playQuestId, &msg, playSetId);
        if (ok && biqMatchState_ == BiqMatchState::Mismatch && playSetId == tas::kBiqSetSkip) {
            SetStatusBanner("Playing with current gear (-1): tape loadout not matched — pick your local Better-IN-Q loadout below if needed", false);
        } else {
            SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
        }
    }
    ImGui::PopStyleColor();
    ImGui::SameLine();
    if (ImGui::Button("Restart F0")) {
        std::string msg;
        const bool ok = ipc_.RequestRestart(static_cast<std::uint32_t>(questIdInput_), 0U,
                                            &msg, selectedBiqSetId_);
        SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("|");
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.68f, 0.20f, 0.20f, 1.0f));
    if (ImGui::Button("Rec -r")) {
        RequestRecordWithGuard();
    }
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        if (autoRecEnabled) {
            ImGui::SetTooltip("Restart into Q%d and start Manual Recording @ F0.\n"
                              "Safety guardrail: if '%s.mtas' already exists, prompts to record as a new copy first (and auto-backs up before any overwrite).\n\n"
                              "Note: Manual Record overrides AutoRec. For AutoRec (fresh random seed + tas/auto/), stay IDLE and depart via Quest Board or BetterINQ hotkey.",
                              questIdInput_, tapeNameBuf_);
        } else {
            ImGui::SetTooltip("Restart into Q%d and start Recording @ F0.\n"
                              "Safety guardrail: if '%s.mtas' already exists, prompts to record as a new copy first (and auto-backs up before any overwrite).",
                              questIdInput_, tapeNameBuf_);
        }
    }
    ImGui::EndDisabled();

    // Take Over & Splice Recording (Read+Write classic TAS continuation from current frame)
    const bool canTakeOver = conn && hasShm_ && (shm_.mode == 2U || shm_.mode == 3U) && !freeCamTainted;
    ImGui::SameLine();
    ImGui::BeginDisabled(!canTakeOver);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.24f, 0.20f, 1.0f));
    if (ImGui::Button("Take Over")) {
        std::string msg;
        const bool ok = ipc_.TakeOverRecord(/*startPaused=*/false,
                                            static_cast<std::uint32_t>(slowFactorInput_), &msg);
        if (ok) {
            undoStack_.clear();
            redoStack_.clear();
            FocusProcessWindow(ipc_.ConnectedPid());
        }
        SetStatusBanner(ok ? ("TakeOver LIVE REC @ F" + std::to_string(shm_.curFrame) +
                              " (Slow 1/" + std::to_string(slowFactorInput_) + ")")
                           : ipc_.LastError(), !ok);
    }
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        if (freeCamTainted) {
            ImGui::SetTooltip("Take Over blocked: active-play FreeCam was used (view-only session).\n"
                              "Rewind to a pre-FreeCam keyframe, Load a Savestate, or run Play -r first.");
        } else if (autoRecEnabled) {
            ImGui::SetTooltip("Truncate tail after F%u, enter live Recording at Slow 1/%d, increment rerecords & focus MHW (never auto-overwrites disk .mtas on Stop)\n\n"
                              "Note: Manual Record overrides AutoRec. For AutoRec (fresh random seed + tas/auto/), stay IDLE and depart via Quest Board or BetterINQ hotkey.",
                              hasShm_ ? shm_.curFrame : 0U, slowFactorInput_);
        } else {
            ImGui::SetTooltip("Truncate tail after F%u, enter live Recording at Slow 1/%d, increment rerecords & focus MHW (never auto-overwrites disk .mtas on Stop)",
                              hasShm_ ? shm_.curFrame : 0U, slowFactorInput_);
        }
    }
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.74f, 0.44f, 0.14f, 1.0f));
    if (ImGui::Button("Splice [P]")) {
        std::string msg;
        const bool ok = ipc_.TakeOverRecord(/*startPaused=*/true,
                                            static_cast<std::uint32_t>(slowFactorInput_), &msg);
        if (ok) {
            undoStack_.clear();
            redoStack_.clear();
        }
        SetStatusBanner(ok ? ("Splice PAUSED [REC] @ F" + std::to_string(shm_.curFrame) +
                              " (step/latch to record)")
                           : ipc_.LastError(), !ok);
    }
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Truncate tail after F%u and stay in PAUSED [REC] for frame-by-frame / Input Latch authoring",
                          hasShm_ ? shm_.curFrame : 0U);
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::Text("Q");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(58.0f * uiScale);
    if (ImGui::InputInt("##QuestId", &questIdInput_, 0, 0)) {
        questIdUserEdited_ = true;
    }
    if (questIdInput_ < 0) questIdInput_ = 0;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Target Quest ID for Play -r / Rec -r / Restart F0 / Re-run (0 = auto).\n"
                          "Auto-syncs from selected Better-IN-Q set or loaded tape; 0 uses current/tape quest.");
    }

    // Deterministic Target FPS Selector (60 / 90 GS Fatalis / 120 / 30 / 144 / 165 / 240)
    ImGui::EndDisabled(); // allow FPS change both online (Idle/Paused) and offline!
    {
        const float curFps = (conn && hasShm_ && shm_.targetFps >= 30.0f)
            ? shm_.targetFps
            : ((offlineMeta_.fps >= 30.0f && offlineMeta_.fps <= 240.0f) ? offlineMeta_.fps : 60.0f);
        const bool fpsLocked = conn && hasShm_ && (shm_.mode != 0U && shm_.mode != 3U);
        sameLineOrWrap(128.0f * uiScale, /*drawSeparator=*/false);
        ImGui::BeginDisabled(fpsLocked);
        char fpsPreview[32]{};
        std::snprintf(fpsPreview, sizeof(fpsPreview), "%.0f FPS", static_cast<double>(curFps));
        const bool isNon60 = std::fabs(curFps - 60.0f) >= 0.5f;
        if (isNon60) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 0.90f, 1.0f, 1.0f));
        ImGui::SetNextItemWidth(82.0f * uiScale);
        if (ImGui::BeginCombo("##TargetFps", fpsPreview)) {
            if (isNon60) ImGui::PopStyleColor();
            auto applySelectedFps = [&](float targetVal) {
                if (targetVal < 30.0f) targetVal = 30.0f;
                if (targetVal > 240.0f) targetVal = 240.0f;
                if (conn) {
                    std::string msg;
                    const bool ok = ipc_.SetTargetFps(targetVal, &msg);
                    SetStatusBanner(ok ? ("Target FPS -> " + msg) : ipc_.LastError(), !ok);
                } else {
                    offlineMeta_.fps = targetVal;
                    offlineDirty_    = true;
                    char m[64]{};
                    std::snprintf(m, sizeof(m), "Offline tape FPS set to %.2f", static_cast<double>(targetVal));
                    SetStatusBanner(m, false);
                }
            };
            static constexpr struct { float val; const char* lbl; } kFpsPresets[] = {
                {  60.0f, "60 FPS (Standard)" },
                {  90.0f, "90 FPS (GS Fatalis)" },
                { 120.0f, "120 FPS" },
                {  30.0f, "30 FPS" },
                { 144.0f, "144 FPS" },
                { 165.0f, "165 FPS" },
                { 180.0f, "180 FPS" },
                { 200.0f, "200 FPS" },
                { 240.0f, "240 FPS" }
            };
            for (const auto& p : kFpsPresets) {
                const bool sel = std::fabs(curFps - p.val) < 0.5f;
                if (ImGui::Selectable(p.lbl, sel)) {
                    applySelectedFps(p.val);
                }
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::Separator();
            static float s_customFps = 180.0f;
            if (ImGui::IsWindowAppearing()) {
                s_customFps = curFps;
            }
            ImGui::TextDisabled("Custom (30..240):");
            ImGui::SetNextItemWidth(92.0f * uiScale);
            const bool enterPressed = ImGui::InputFloat("##CustomTargetFps", &s_customFps, 1.0f, 5.0f, "%.0f",
                                                        ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            if (enterPressed || ImGui::Button("Set##ApplyCustomTargetFps")) {
                applySelectedFps(s_customFps);
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndCombo();
            if (isNon60) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 0.90f, 1.0f, 1.0f));
        }
        if (isNon60) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("Deterministic Fixed Simulation FPS (30..240; saved in .mtas [meta] fps).\n"
                              "- 90 FPS is ideal for GS Fatalis (authentic 90Hz physics/hitstop/charge cadence, 0-ULP replay).\n"
                              "- Auto-applied from .mtas on Load/Play/Verify; VSync auto-bypassed above 60 FPS during TAS.");
        }
        ImGui::EndDisabled();
    }
    ImGui::BeginDisabled(!conn);

    sameLineOrWrap(260.0f * uiScale);

    // Primary Authoring Loop button: Modify F[K] -> Rewind (in Greenzone) or Re-run to F[K+off]
    const std::uint32_t rerunBase   = static_cast<std::uint32_t>(std::max(0, lastEditedFrame_));
    const std::uint32_t rerunTarget = rerunBase + static_cast<std::uint32_t>(std::max(0, rerunOffset_));
    const bool canSmartRewind = rewindReady && hasGreenzone &&
        (rerunBase >= shm_.rewind.ringOldestFrame) && (rerunBase <= shm_.curFrame);
    char rerunLbl[64]{};
    std::snprintf(rerunLbl, sizeof(rerunLbl),
                  canSmartRewind ? "Rewind -> F%u##RerunTo" : "Re-run -> F%u##RerunTo",
                  rerunTarget);
    ImGui::BeginDisabled(isRestarting);
    ImGui::PushStyleColor(ImGuiCol_Button,
                          canSmartRewind ? ImVec4(0.14f, 0.58f, 0.46f, 1.0f)
                                         : ImVec4(0.16f, 0.48f, 0.78f, 1.0f));
    if (ImGui::Button(rerunLbl)) {
        std::string msg;
        if (canSmartRewind) {
            const bool ok = ipc_.RewindTo(rerunTarget, /*spliceAfter=*/false,
                                          /*allowRerunFallback=*/true, &msg);
            SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
        } else {
            const bool sameLoadedTape = hasShm_ && (std::strcmp(tapeNameBuf_, shm_.tapeName) == 0);
            const bool hasSelDiskMeta = hasCachedTapeRng_ && (cachedTapeRngName_ == tapeNameBuf_);
            const std::uint32_t rerunQuestId = (sameLoadedTape && hasSelDiskMeta && cachedTapeRngMeta_.questId > 0U)
                ? cachedTapeRngMeta_.questId
                : 0U;
            const std::int32_t rerunSetId = (biqUserPicked_ || sameLoadedTape) ? selectedBiqSetId_ : tas::kBiqSetAuto;
            const bool ok = ipc_.RerunTo(rerunTarget, rerunTurbo_, rerunQuestId,
                                         &msg, rerunSetId);
            SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
        }
    }
    ImGui::PopStyleColor();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        if (canSmartRewind) {
            ImGui::SetTooltip("Instant DX11 Rewind to keyframe <= F%u + short Turbo catch-up -> auto-pause at F%u (Greenzone F%u..F%u)",
                              rerunBase, rerunTarget, shm_.rewind.ringOldestFrame, shm_.rewind.ringNewestFrame);
        } else {
            ImGui::SetTooltip("Re-runs the in-memory edited tape from F0 and auto-pauses at F%u (K=%d + %dF) without overwriting disk .mtas",
                              rerunTarget, lastEditedFrame_, rerunOffset_);
        }
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(54.0f * uiScale);
    ImGui::InputInt("+F##RerunOff", &rerunOffset_, 0, 0);
    if (rerunOffset_ < 0) rerunOffset_ = 0;
    ImGui::SameLine();
    ImGui::Checkbox("Turbo", &rerunTurbo_);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Fast-forward during Re-run using the selected FF Mode (%s).",
                          isSkipMode ? "Tier-2 Render-Skip" : "Tier-1 Full Render");
    }

    sameLineOrWrap(145.0f * uiScale);

    ImGui::Text("Slow 1/");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(44.0f * uiScale);
    if (ImGui::InputInt("##SlowN", &slowFactorInput_, 0, 0)) {
        slowFactorInput_ = std::clamp(slowFactorInput_, 1, 16);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Set##Slow")) {
        std::string msg;
        const bool ok = ipc_.SetSlowMo(static_cast<std::uint32_t>(slowFactorInput_), &msg);
        SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
    }

    const char* ffModePreview = isSkipMode ? "FF:Skip" : "FF:Render";
    char prevLbl[24]{};
    std::snprintf(prevLbl, sizeof(prevLbl), "%ums", static_cast<unsigned>(activePreviewMs));
    const float comboChromeW = ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.x * 2.0f + 4.0f * uiScale;
    const float ffModeComboW = std::max(ImGui::CalcTextSize("FF:Render").x, ImGui::CalcTextSize(ffModePreview).x) + comboChromeW;
    const float ffPrevComboW = std::max(ImGui::CalcTextSize("500ms").x, ImGui::CalcTextSize(prevLbl).x) + comboChromeW;
    const float ffGroupNeedW = (60.0f + 56.0f) * uiScale + ffModeComboW + (isSkipMode ? (ffPrevComboW + 8.0f * uiScale) : 0.0f) + 24.0f * uiScale;
    sameLineOrWrap(ffGroupNeedW);

    ImGui::SetNextItemWidth(60.0f * uiScale);
    ImGui::InputInt("##FfTgt", &ffTargetInput_, 0, 0);
    if (ffTargetInput_ < 0) ffTargetInput_ = 0;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Optional FF stop target frame (0 = fast-forward until end of tape)");
    }
    ImGui::SameLine();
    if (turbo) {
        ImGui::PushStyleColor(ImGuiCol_Button,
                              renderSkipActive ? ImVec4(0.10f, 0.56f, 0.58f, 1.0f)
                                               : ImVec4(0.72f, 0.50f, 0.12f, 1.0f));
    }
    {
        const float padX = ImGui::GetStyle().FramePadding.x;
        const float ffBtnW = std::ceil(
            std::max(ImGui::CalcTextSize("FF Off").x, ImGui::CalcTextSize("FF To").x) + padX * 2.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padX, 0.0f));
        const bool ffClicked = ImGui::Button(turbo ? "FF Off##FfToggle" : "FF To##FfToggle", ImVec2(ffBtnW, 0.0f));
        ImGui::PopStyleVar();
        if (ffClicked) {
            std::string msg;
            const bool ok = turbo
                ? ipc_.SetFastForward(false, false, 0U, nullptr, &msg)
                : ipc_.SetFastForward(true, ffTargetInput_ > 0, static_cast<std::uint32_t>(ffTargetInput_), nullptr, &msg);
            SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
        }
    }
    if (turbo) {
        ImGui::PopStyleColor();
    }

    // Compact Turbo Tier-2 (Render-Skip) vs Tier-1 (Render) Mode Selector
    ImGui::SameLine();
    const ImVec4 ffModeCol = renderSkipActive
        ? ImVec4(0.18f, 0.96f, 0.92f, 1.0f)
        : ImVec4(0.55f, 0.92f, 0.95f, 1.0f);
    if (isSkipMode) ImGui::PushStyleColor(ImGuiCol_Text, ffModeCol);
    ImGui::SetNextItemWidth(ffModeComboW);
    if (ImGui::BeginCombo("##FfMode", ffModePreview)) {
        if (isSkipMode) ImGui::PopStyleColor();
        if (ImGui::Selectable("Skip (Tier-2 Render-Skip)", isSkipMode)) {
            std::string msg;
            const bool ok = ipc_.SetFfMode(static_cast<std::uint8_t>(tas::TasFfMode::RenderSkip),
                                           activePreviewMs, &msg);
            SetStatusBanner(ok ? (msg.empty() ? "FF Mode -> Skip (Tier-2)" : msg) : ipc_.LastError(), !ok);
        }
        if (isSkipMode) ImGui::SetItemDefaultFocus();

        if (ImGui::Selectable("Render (Tier-1 Full)", !isSkipMode)) {
            std::string msg;
            const bool ok = ipc_.SetFfMode(static_cast<std::uint8_t>(tas::TasFfMode::Render),
                                           0U, &msg);
            SetStatusBanner(ok ? (msg.empty() ? "FF Mode -> Render (Tier-1)" : msg) : ipc_.LastError(), !ok);
        }
        if (!isSkipMode) ImGui::SetItemDefaultFocus();
        ImGui::EndCombo();
        if (isSkipMode) ImGui::PushStyleColor(ImGuiCol_Text, ffModeCol);
    }
    if (isSkipMode) ImGui::PopStyleColor();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Turbo Fast-Forward Mode (persisted in mhw_tas.ini):\n"
                          "- Skip (Tier-2, default): Skips GPU Draw/Present between preview frames for max sim FPS (0-ULP safe).\n"
                          "- Render (Tier-1): Renders every frame with VSync/FPS limit unlocked.");
    }

    // Compact Preview Interval Selector (shown when in Skip mode)
    if (isSkipMode) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ffPrevComboW);
        if (ImGui::BeginCombo("##FfPreviewMs", prevLbl)) {
            static constexpr std::uint16_t kPreviewPresets[] = { 50U, 100U, 200U, 500U };
            for (const std::uint16_t ms : kPreviewPresets) {
                char itemLbl[32]{};
                std::snprintf(itemLbl, sizeof(itemLbl), "%ums%s",
                              static_cast<unsigned>(ms),
                              (ms == tas::kTasFfPreviewDefaultMs) ? " (default)" : "");
                const bool sel = (activePreviewMs == ms);
                if (ImGui::Selectable(itemLbl, sel)) {
                    std::string msg;
                    const bool ok = ipc_.SetFfMode(static_cast<std::uint8_t>(tas::TasFfMode::RenderSkip),
                                                   ms, &msg);
                    SetStatusBanner(ok ? (msg.empty() ? ("FF Preview -> " + std::to_string(ms) + "ms") : msg)
                                       : ipc_.LastError(), !ok);
                }
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("Render-Skip preview refresh interval (current: %ums, range %u..%ums).\n"
                              "Lower = smoother preview; Higher = faster FF simulation speed.",
                              static_cast<unsigned>(activePreviewMs),
                              static_cast<unsigned>(tas::kTasFfPreviewMinMs),
                              static_cast<unsigned>(tas::kTasFfPreviewMaxMs));
        }
    }

    // Compact 1x Bounded Scoped-MT Mode Selector (`ff_mt_1x`: Off / Auto / On)
    {
        const char* mt1xPreview =
            (activeFfMt1x == 0U) ? "1xMT:Off"
                                 : ((activeFfMt1x == 2U) ? "1xMT:On"
                                                        : (ffMtAutoLatched ? "1xMT:Auto*" : "1xMT:Auto"));
        const float mt1xW = std::max(ImGui::CalcTextSize("1xMT:Auto*").x, ImGui::CalcTextSize(mt1xPreview).x) + comboChromeW;
        sameLineOrWrap(mt1xW);
        ImGui::BeginDisabled(!conn || !hasFfMtInfo);
        const bool highlight1x = hasFfMtInfo && (ffMtAutoLatched || activeFfMt1x == 2U);
        const ImVec4 mt1xCol = ffMtAutoLatched
            ? ImVec4(0.32f, 0.94f, 0.62f, 1.0f)
            : ImVec4(0.55f, 0.92f, 0.78f, 1.0f);
        if (highlight1x) ImGui::PushStyleColor(ImGuiCol_Text, mt1xCol);
        ImGui::SetNextItemWidth(mt1xW);
        if (ImGui::BeginCombo("##FfMt1x", mt1xPreview)) {
            if (highlight1x) ImGui::PopStyleColor();
            static constexpr struct { std::uint8_t val; const char* lbl; } kMt1xOpts[] = {
                { 1U, "Auto (On CPU Overload, default)" },
                { 2U, "On (Always 1x Rec/Play + FF)" },
                { 0U, "Off (Turbo FF Only)" }
            };
            for (const auto& opt : kMt1xOpts) {
                const bool sel = (activeFfMt1x == opt.val);
                if (ImGui::Selectable(opt.lbl, sel)) {
                    std::string msg;
                    const bool ok = ipc_.SetFfMt1x(opt.val, &msg);
                    SetStatusBanner(ok ? (msg.empty() ? "1x MT mode updated" : msg) : ipc_.LastError(), !ok);
                }
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
            if (highlight1x) ImGui::PushStyleColor(ImGuiCol_Text, mt1xCol);
        }
        if (highlight1x) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("1x Bounded Scoped-MT (persisted in mhw_tas.ini as ff_mt_1x):\n"
                              "- Auto (default): Starts 1T; latches MT on for the session when CPU frame work nears overload.\n"
                              "- On: Always uses Scoped-MT during 1x Recording & Playback (skips Slow-Mo).\n"
                              "- Off: Strictly 1T during 1x (Turbo FF only).%s",
                              !hasFfMtInfo && conn ? "\n(Reconnect to updated rng_tas.dll to enable)" : "");
        }
        ImGui::EndDisabled();
    }

    // Compact On-Play-End Mode Selector (`play_end_mode`: Pause / End Quest / Unfreeze)
    {
        const std::uint8_t activePlayEnd =
            (hasShm_ && shm_.playEndMode <= static_cast<std::uint8_t>(tas::TasPlayEndMode::Continue))
                ? shm_.playEndMode
                : static_cast<std::uint8_t>(tas::TasPlayEndMode::Pause);
        const char* playEndPreview =
            (activePlayEnd == static_cast<std::uint8_t>(tas::TasPlayEndMode::EndQuest)) ? "End:Quest"
            : (activePlayEnd == static_cast<std::uint8_t>(tas::TasPlayEndMode::Continue)) ? "End:Unfrz"
                                                                                          : "End:Pause";
        const float playEndW =
            std::max(ImGui::CalcTextSize("End:Pause").x, ImGui::CalcTextSize(playEndPreview).x) + comboChromeW;
        sameLineOrWrap(playEndW);
        const bool nonDefaultEnd = (activePlayEnd != static_cast<std::uint8_t>(tas::TasPlayEndMode::Pause));
        const ImVec4 playEndCol = (activePlayEnd == static_cast<std::uint8_t>(tas::TasPlayEndMode::EndQuest))
            ? ImVec4(0.98f, 0.72f, 0.30f, 1.0f)
            : ImVec4(0.45f, 0.92f, 0.72f, 1.0f);
        if (nonDefaultEnd) ImGui::PushStyleColor(ImGuiCol_Text, playEndCol);
        ImGui::SetNextItemWidth(playEndW);
        if (ImGui::BeginCombo("##PlayEndMode", playEndPreview)) {
            if (nonDefaultEnd) ImGui::PopStyleColor();
            static constexpr struct { std::uint8_t val; const char* lbl; } kPlayEndOpts[] = {
                { static_cast<std::uint8_t>(tas::TasPlayEndMode::Pause),    "Pause (Freeze @ End, default)" },
                { static_cast<std::uint8_t>(tas::TasPlayEndMode::EndQuest), "End Quest (Skip Clear / Return Hub)" },
                { static_cast<std::uint8_t>(tas::TasPlayEndMode::Continue), "Unfreeze (Continue Live)" }
            };
            for (const auto& opt : kPlayEndOpts) {
                const bool sel = (activePlayEnd == opt.val);
                if (ImGui::Selectable(opt.lbl, sel)) {
                    std::string msg;
                    const bool ok = ipc_.SetPlayEndMode(opt.val, &msg);
                    SetStatusBanner(ok ? (msg.empty() ? "Play-end mode updated" : msg) : ipc_.LastError(), !ok);
                }
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
            if (nonDefaultEnd) ImGui::PushStyleColor(ImGuiCol_Text, playEndCol);
        }
        if (nonDefaultEnd) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("On Play End (persisted in mhw_tas.ini as play_end_mode):\n"
                              "- Pause (default): Auto-pauses at the final tape frame for inspection/splicing.\n"
                              "- End Quest: Stops TAS & calls Better-IN-Q ResetOnly (instantly skips 60s clear wait to rewards if slain, or returns to Hub if mid-hunt).\n"
                              "- Unfreeze: Stops TAS & returns live player control immediately.\n"
                              "(RerunTo / FF-to-Frame / Rewind always pause at their target frame.)");
        }
    }

    // Compact Auto-Record Mode Toggle (fresh random seed per hunt/reset, auto-save to tas\auto\)
    {
        const char* autoRecLbl = autoRecEnabled ? "AutoRec:ON##AutoRecToggle" : "AutoRec##AutoRecToggle";
        const float padX       = ImGui::GetStyle().FramePadding.x;
        const float autoRecBtnW = std::ceil(ImGui::CalcTextSize("AutoRec:ON").x + padX * 2.0f);
        const float autoRecW   = autoRecBtnW + 10.0f * uiScale;
        sameLineOrWrap(autoRecW);
        bool pushedAutoRecColor = false;
        if (autoRecActive) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.80f, 0.20f, 0.18f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.90f, 0.28f, 0.24f, 1.0f));
            pushedAutoRecColor = true;
        } else if (autoRecSuspended) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.32f, 0.35f, 0.40f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.42f, 0.45f, 0.50f, 1.0f));
            pushedAutoRecColor = true;
        } else if (autoRecEnabled) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.48f, 0.12f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.86f, 0.58f, 0.18f, 1.0f));
            pushedAutoRecColor = true;
        }
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padX, 0.0f));
        const bool autoRecClicked = ImGui::Button(autoRecLbl, ImVec2(autoRecBtnW, 0.0f));
        ImGui::PopStyleVar();
        if (autoRecClicked) {
            std::string msg;
            const bool nextState = !autoRecEnabled;
            const bool ok = ipc_.SetAutoRec(nextState, &msg);
            SetStatusBanner(ok ? (msg.empty() ? (nextState ? "AutoRec ON" : "AutoRec OFF") : msg)
                               : ipc_.LastError(), !ok);
        }
        if (pushedAutoRecColor) {
            ImGui::PopStyleColor(2);
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("Auto-Record (solo quests only): fresh random seed every quest/reset,\n"
                              "auto-saves to tas\\auto\\ on reset or quest leave (clears kept forever, resets keep 20;\n"
                              "manual Play/Rec/Verify always take priority).\n"
                              "Status: %s",
                              autoRecActive ? "ACTIVE (recording hunt)"
                                            : (autoRecSuspended ? "PAUSED (manual mode active — Stop to IDLE to resume)"
                                                                : (autoRecEnabled ? "ARMED (waiting for quest/reset)" : "OFF")));
        }
    }

    // Compact Replay Free-Orbit Camera Menu (`FreeCam`)
    {
        const char* fcBtnLbl = freeCamDetached ? "FreeCam*##FreeCamBtn"
                             : (freeCamEnabled ? "FreeCam:ON##FreeCamBtn" : "FreeCam##FreeCamBtn");
        const float padX   = ImGui::GetStyle().FramePadding.x;
        const float fcBtnW = std::ceil(ImGui::CalcTextSize("FreeCam:ON").x + padX * 2.0f);
        sameLineOrWrap(fcBtnW + 8.0f * uiScale);
        bool pushedFcCol = false;
        if (freeCamDetached) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.10f, 0.50f, 0.58f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.14f, 0.62f, 0.72f, 1.0f));
            pushedFcCol = true;
        } else if (freeCamEnabled) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.38f, 0.48f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.48f, 0.60f, 1.0f));
            pushedFcCol = true;
        }
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padX, 0.0f));
        if (ImGui::Button(fcBtnLbl, ImVec2(fcBtnW, 0.0f))) {
            ImGui::OpenPopup("##FreeCamPopup");
        }
        ImGui::PopStyleVar();
        if (pushedFcCol) ImGui::PopStyleColor(2);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("Hunter-following Replay Free-Orbit Camera (Right Stick / Mouse orbit, Wheel zoom, R3 snap-back)");
        }
        if (ImGui::BeginPopup("##FreeCamPopup")) {
            ImGui::TextDisabled("Replay Free-Orbit Camera (R3 = Snap Back)");
            ImGui::Separator();
            bool en = freeCamEnabled;
            if (ImGui::Checkbox("Enable FreeCam", &en)) {
                std::string msg;
                const bool ok = ipc_.SetFreeCam(en ? 1 : 0, -1, -1, !en, 0.0f, 0.0f, 0.0f, &msg);
                SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
            }
            bool po = freeCamPauseOnly;
            if (ImGui::Checkbox("Pause-Only (0-ULP Strict Play)", &po)) {
                std::string msg;
                const bool ok = ipc_.SetFreeCam(-1, po ? 1 : 0, -1, false, 0.0f, 0.0f, 0.0f, &msg);
                SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
            }
            bool invY = freeCamInvertY;
            if (ImGui::Checkbox("Invert Y Axis", &invY)) {
                std::string msg;
                const bool ok = ipc_.SetFreeCam(-1, -1, invY ? 1 : 0, false, 0.0f, 0.0f, 0.0f, &msg);
                SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
            }
            ImGui::Separator();
            if (ImGui::SmallButton("Reset View (Snap Back / R3)##FcRst")) {
                std::string msg;
                const bool ok = ipc_.SetFreeCam(-1, -1, -1, true, 0.0f, 0.0f, 0.0f, &msg);
                SetStatusBanner(ok ? "FreeCam snapped back to recorded camera" : ipc_.LastError(), !ok);
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }
    ImGui::EndDisabled();

    RenderToolbarBiqAndModals(uiScale);
}

} // namespace studio
