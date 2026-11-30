// ============================================================================
//  MHW:I 15.23 Standalone TAS Studio — Live Telemetry Panel
// ============================================================================
#include "studio_app.h"
#include "studio_helpers.h"
#include "tas_telemetry.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace studio {

void TasStudioApp::RenderTelemetryPanel() {
    if (!ImGui::Begin("Telemetry (GS & Fatalis)")) {
        ImGui::End();
        return;
    }

    const float offlineFps = (offlineMeta_.fps >= 30.0f && offlineMeta_.fps <= 240.0f) ? offlineMeta_.fps : 60.0f;
    if (!ipc_.IsConnected() || !hasShm_ || (shm_.flags & tas::kShmFlagHasTelemetry) == 0U) {
        ImGui::TextDisabled("Connect to MonsterHunterWorld.exe with rng_tas.dll loaded to view live telemetry.");
        ImGui::Spacing();
        ImGui::Text("Offline Tape Summary:");
        ImGui::BulletText("Directory : %s", tasDir_.c_str());
        ImGui::BulletText("Frames    : %zu (%.2fs @ %.0fHz)",
                          frames_.size(),
                          static_cast<double>(frames_.size()) / static_cast<double>(offlineFps),
                          static_cast<double>(offlineFps));
        ImGui::BulletText("Markers   : %zu", markers_.size());
        ImGui::BulletText("Quest ID  : %u", offlineMeta_.questId);
        ImGui::BulletText("Sweetspot : %s", offlineMeta_.rngSweetspotMode.c_str());
        if (offlineMeta_.biqSetId > 0) {
            ImGui::BulletText("Loadout   : #%d \"%s\" (Eq:%d Item:#%d Food:%d %s)",
                              offlineMeta_.biqSetId, offlineMeta_.biqSetName.c_str(),
                              offlineMeta_.biqEquip, offlineMeta_.biqItemStore,
                              offlineMeta_.biqFoodId, offlineMeta_.biqFoodName.c_str());
        } else {
            ImGui::BulletText("Loadout   : (none)");
        }
        ImGui::End();
        return;
    }

    const tas::TasTelemetrySnapshot& t = shm_.telemetry;
    const float activeFps = (shm_.targetFps >= 30.0f && shm_.targetFps <= 240.0f) ? shm_.targetFps : 60.0f;

    // ---- Greatsword & Player Section ----
    if (ImGui::CollapsingHeader("Player & Greatsword (uWp00)", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (!t.hasPlayer) {
            ImGui::TextDisabled("No active local player in scene.");
        } else {
            ImGui::Text("Action   : %d : %d  (t=%.3fs) [%.0f FPS]",
                        t.plActSet, t.plActId, static_cast<double>(t.plActTime), static_cast<double>(activeFps));
            ImGui::Text("Pos      : (%.2f, %.2f, %.2f)",
                        static_cast<double>(t.plPos[0]), static_cast<double>(t.plPos[1]), static_cast<double>(t.plPos[2]));
            if (t.hasCamera) {
                ImGui::Text("Camera   : pitch=%.2f deg  yaw=%.2f deg",
                            static_cast<double>(t.camPitch), static_cast<double>(t.camYaw));
            }

            // Charge Level & Overcharge Margin Bar (scaled to activeFps!)
            if (t.hasGsWeapon) {
                const float ocRemF = (t.gsOverchargeTime > 0.0f && t.gsChargeTimer > 0.0f)
                    ? (t.gsOverchargeTime - t.gsChargeTimer) * activeFps
                    : 0.0f;
                const float frac = (t.gsOverchargeTime > 0.001f)
                    ? std::clamp(t.gsChargeTimer / t.gsOverchargeTime, 0.0f, 1.0f)
                    : 0.0f;
                ImVec4 barCol(0.28f, 0.65f, 0.95f, 1.0f);
                if (t.gsChargeLevel >= 3) {
                    const float warnF = 8.0f * (activeFps / 60.0f);
                    barCol = (ocRemF > 0.0f && ocRemF <= warnF)
                        ? ImVec4(0.95f, 0.25f, 0.22f, 1.0f)
                        : ImVec4(0.95f, 0.68f, 0.18f, 1.0f);
                }
                char chgTxt[96]{};
                std::snprintf(chgTxt, sizeof(chgTxt), "%s Lv%d  %.3fs/%.3fs  (OC -%.1fF)",
                              GsChargeTypeLabel(t.gsChargeType), t.gsChargeLevel,
                              static_cast<double>(t.gsChargeTimer),
                              static_cast<double>(t.gsOverchargeTime),
                              static_cast<double>(ocRemF));
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram, barCol);
                ImGui::ProgressBar(frac, ImVec2(-1.0f, 0.0f), chgTxt);
                ImGui::PopStyleColor();

                ImGui::Text("Aura:%d  TCS-Ex:%s  Sharp:%d",
                            t.gsAuraLevel, t.gsTcsExFlag ? "ON" : "off", t.plSharpness);
            }

            // Granular Cancel / Pre-Input Buffer Windows (`PlMotionInput` exact MHW 15.23 decoding)
            {
                struct WinBadge { std::uint32_t mask; const char* lbl; };
                static constexpr WinBadge kExecBadges[] = {
                    { tas::kCancelMaskChargeY,   "CHG/Y" },
                    { tas::kCancelMaskTackleB,   "TCKL/B" },
                    { tas::kCancelMaskRollA,     "ROLL/A" },
                    { tas::kCancelMaskSlinger,   "SLING" },
                    { tas::kCancelMaskGuardRT,   "GRD/RT" },
                    { tas::kCancelMaskSheatheRB, "SHTH" },
                    { tas::kCancelMaskYB,        "Y+B" },
                    { tas::kCancelMaskMove,      "MOVE" },
                };
                auto drawWrappedBadges = [](const char* prefix, std::uint32_t mask, const ImVec4& activeCol,
                                            bool showGsExtras, std::uint32_t execMask) {
                    ImGui::TextDisabled("%s", prefix);
                    bool anyDrawn = false;
                    const float itemSp = ImGui::GetStyle().ItemSpacing.x;
                    auto putBadge = [&](const char* txt, const ImVec4& col) {
                        const float need = ImGui::CalcTextSize(txt).x + itemSp;
                        if (ImGui::GetContentRegionAvail().x >= need) {
                            ImGui::SameLine();
                        }
                        ImGui::TextColored(col, "%s", txt);
                        anyDrawn = true;
                    };
                    for (const auto& b : kExecBadges) {
                        if ((mask & b.mask) != 0U) {
                            char tok[24]{};
                            std::snprintf(tok, sizeof(tok), "[%s]", b.lbl);
                            putBadge(tok, activeCol);
                        }
                    }
                    if (showGsExtras) {
                        if ((execMask & tas::kCancelMaskChargeTurn) != 0U) {
                            putBadge("[AIM]", ImVec4(0.95f, 0.78f, 0.30f, 1.0f));
                        }
                        if ((execMask & tas::kCancelMaskChargeHold) != 0U) {
                            putBadge("[HOLD]", ImVec4(0.95f, 0.78f, 0.30f, 1.0f));
                        }
                    }
                    if (!anyDrawn) {
                        ImGui::SameLine();
                        ImGui::TextDisabled("closed");
                    }
                };
                drawWrappedBadges("Cancel:", t.cancelExecMask, ImVec4(0.25f, 0.95f, 0.45f, 1.0f),
                                  /*showGsExtras=*/true, t.cancelExecMask);
                drawWrappedBadges("PreBuf:", t.cancelBufMask, ImVec4(0.40f, 0.85f, 1.0f, 1.0f),
                                  /*showGsExtras=*/false, 0U);
            }

            // Accurate Hitstop Badge (distinguishes Freeze/Ramp vs 1.00x Post cooldown)
            if (t.hitstopState == 0) {
                ImGui::TextColored(ImVec4(1.0f, 0.36f, 0.28f, 1.0f),
                                   "Hitstop: FREEZE %.1fF (%.2fx)",
                                   static_cast<double>(t.hitstopRemainingFrames),
                                   static_cast<double>(t.hitstopScale));
            } else if (t.hitstopState == 1 && (t.hitstopScale < 0.999f || t.hitstopRemainingFrames > 0.0f)) {
                ImGui::TextColored(ImVec4(1.0f, 0.68f, 0.24f, 1.0f),
                                   "Hitstop: RAMP %.1fF (%.2fx)",
                                   static_cast<double>(t.hitstopRemainingFrames),
                                   static_cast<double>(t.hitstopScale));
            } else if (t.hitstopState == 2) {
                ImGui::TextColored(ImVec4(0.70f, 0.72f, 0.50f, 1.0f),
                                   "Hitstop: POST 1.00x (%.1fF cd)",
                                   static_cast<double>(t.hitstopPostRemainingFrames));
            } else {
                ImGui::TextDisabled("Hitstop: OFF");
            }

            // Frostcraft Bar
            char fcTxt[48]{};
            if (t.frostcraftTier >= 0 && t.frostcraftTier <= 3) {
                std::snprintf(fcTxt, sizeof(fcTxt), "Frostcraft T%d (%.1f%%)", t.frostcraftTier, static_cast<double>(t.frostcraftGauge));
            } else {
                std::snprintf(fcTxt, sizeof(fcTxt), "Frostcraft T- (%.1f%%)", static_cast<double>(t.frostcraftGauge));
            }
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.35f, 0.80f, 0.98f, 1.0f));
            ImGui::ProgressBar(std::clamp(t.frostcraftGauge / 100.0f, 0.0f, 1.0f), ImVec2(-1.0f, 0.0f), fcTxt);
            ImGui::PopStyleColor();

            // HP / Stamina / Armor Flags
            ImGui::Text("HP: %.0f/%.0f  Stam: %.0f/%.0f",
                        static_cast<double>(t.plCurHp), static_cast<double>(t.plMaxHp),
                        static_cast<double>(t.plCurStamina), static_cast<double>(t.plMaxStamina));
            ImGui::Text("Armor: %s%s%s%s",
                        t.isInvuln ? "[INVULN] " : "",
                        t.isHyperArmor ? "[HYPER] " : "",
                        t.isSuperArmor ? "[SUPER] " : "",
                        t.isTackle ? "[TACKLE] " : "");
            if (!t.isInvuln && !t.isHyperArmor && !t.isSuperArmor && !t.isTackle) {
                ImGui::SameLine();
                ImGui::TextDisabled("none");
            }
        }
    }

    // ---- Universal Target Monster Section (All Large Monsters + Fatalis Extras) ----
    const bool hasEm = (t.hasMonster != 0U || t.hasFatalis != 0U);
    char monHeader[96]{};
    if (!hasEm) {
        std::snprintf(monHeader, sizeof(monHeader), "Target Monster###TargetMonster");
    } else if (t.hasFatalis) {
        std::snprintf(monHeader, sizeof(monHeader), "Monster: Fatalis (ID 101)###TargetMonster");
    } else {
        std::snprintf(monHeader, sizeof(monHeader), "Monster (ID %u)###TargetMonster", t.emMonsterId);
    }
    if (ImGui::CollapsingHeader(monHeader, ImGuiTreeNodeFlags_DefaultOpen)) {
        if (!hasEm) {
            ImGui::TextDisabled("No large monster currently loaded.");
        } else {
            const float hpFrac = (t.emMaxHp > 1.0f) ? std::clamp(t.emCurHp / t.emMaxHp, 0.0f, 1.0f) : 0.0f;
            char hpTxt[96]{};
            if (t.hasFatalis) {
                std::snprintf(hpTxt, sizeof(hpTxt), "HP %.0f / %.0f (%.1f%%)  P%d%s",
                              static_cast<double>(t.emCurHp), static_cast<double>(t.emMaxHp),
                              static_cast<double>(hpFrac * 100.0f),
                              t.emPhase + 1, t.emFinalMode ? " [BLUE]" : "");
            } else {
                std::snprintf(hpTxt, sizeof(hpTxt), "HP %.0f / %.0f (%.1f%%)",
                              static_cast<double>(t.emCurHp), static_cast<double>(t.emMaxHp),
                              static_cast<double>(hpFrac * 100.0f));
            }
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.85f, 0.25f, 0.28f, 1.0f));
            ImGui::ProgressBar(hpFrac, ImVec2(-1.0f, 0.0f), hpTxt);
            ImGui::PopStyleColor();

            if (t.hasFatalis && t.emP1ToP2HpPct > 0.0f) {
                ImGui::TextDisabled("P1->P2 Nova Threshold: %.1f%% (%.0f HP)",
                                    static_cast<double>(t.emP1ToP2HpPct),
                                    static_cast<double>(t.emP1ToP2HpPct * 0.01f * t.emMaxHp));
            }

            // Universal Breakable Parts (`DamageBreakParts` Main + Sub-part, all monsters)
            const std::uint32_t brkCnt = (t.emPartBreakCount > tas::kTasMaxMonsterParts)
                ? tas::kTasMaxMonsterParts : static_cast<std::uint32_t>(t.emPartBreakCount);
            if (brkCnt > 0U) {
                ImGui::TextDisabled("Breakable Parts (%u):", static_cast<unsigned>(brkCnt));
                const float barH = ImGui::GetFontSize() + 4.0f;
                for (std::uint32_t i = 0U; i < brkCnt; ++i) {
                    const auto& b = t.emPartsBreak[i];
                    const int partNum = (b.groupIdx >= 0) ? (b.groupIdx + 1) : (b.breakId + 1);
                    const bool isExh = (b.exhausted != 0U);
                    const float frac = isExh
                        ? 1.0f
                        : ((b.maxHp > 1.0f) ? std::clamp(b.curHp / b.maxHp, 0.0f, 1.0f) : 0.0f);
                    char brkLbl[128]{};
                    char nameTag[40]{};
                    if (t.hasFatalis && b.breakId == 0) {
                        std::snprintf(nameTag, sizeof(nameTag), "Part 1 (Head)");
                    } else {
                        std::snprintf(nameTag, sizeof(nameTag), "Part %d", partNum);
                    }
                    if (isExh) {
                        std::snprintf(brkLbl, sizeof(brkLbl), "%s Brk %u/%u [MAX]",
                                      nameTag,
                                      static_cast<unsigned>(b.breakCount),
                                      static_cast<unsigned>(b.maxBreaks));
                    } else if (b.maxBreaks > 0U) {
                        std::snprintf(brkLbl, sizeof(brkLbl), "%s Brk %u/%u: %.0f / %.0f",
                                      nameTag,
                                      static_cast<unsigned>(b.breakCount),
                                      static_cast<unsigned>(b.maxBreaks),
                                      static_cast<double>(b.curHp),
                                      static_cast<double>(b.maxHp));
                    } else {
                        std::snprintf(brkLbl, sizeof(brkLbl), "%s Brk #%u: %.0f / %.0f",
                                      nameTag,
                                      static_cast<unsigned>(b.breakCount),
                                      static_cast<double>(b.curHp),
                                      static_cast<double>(b.maxHp));
                    }
                    ImGui::PushStyleColor(ImGuiCol_PlotHistogram,
                                          isExh ? ImVec4(0.28f, 0.78f, 0.42f, 1.0f)
                                                : ImVec4(0.92f, 0.62f, 0.18f, 1.0f));
                    ImGui::ProgressBar(frac, ImVec2(-1.0f, barH), brkLbl);
                    ImGui::PopStyleColor();
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("Part %d | Break ID #%d | %s | reqDepl=%u | enabled=%u",
                                          partNum, b.breakId + 1,
                                          b.isSubPart ? "Sub-Part Break" : "Main Group Break",
                                          static_cast<unsigned>(b.reqDepl),
                                          static_cast<unsigned>(b.enabled));
                    }
                }
            } else if (t.hasFatalis) {
                const bool maxHeadBroken = (t.emHeadBreakCount >= 2);
                const float hbFrac = maxHeadBroken
                    ? 1.0f
                    : ((t.emHeadBreakMaxHp > 1.0f) ? std::clamp(t.emHeadBreakCurHp / t.emHeadBreakMaxHp, 0.0f, 1.0f) : 0.0f);
                char hbTxt[96]{};
                if (maxHeadBroken) {
                    std::snprintf(hbTxt, sizeof(hbTxt), "Part 1 (Head) Brk 2/2 [MAX]");
                } else {
                    std::snprintf(hbTxt, sizeof(hbTxt), "Part 1 (Head) Brk %d/2: %.0f / %.0f",
                                  t.emHeadBreakCount,
                                  static_cast<double>(t.emHeadBreakCurHp),
                                  static_cast<double>(t.emHeadBreakMaxHp));
                }
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram,
                                      maxHeadBroken ? ImVec4(0.28f, 0.78f, 0.42f, 1.0f)
                                                    : ImVec4(0.92f, 0.62f, 0.18f, 1.0f));
                ImGui::ProgressBar(hbFrac, ImVec2(-1.0f, 0.0f), hbTxt);
                ImGui::PopStyleColor();
            }

            // Universal All-Parts Flinch HP & Tenderize (`DamageGroupParam[0..N-1]`)
            const std::uint32_t flCnt = (t.emPartFlinchCount > tas::kTasMaxMonsterParts)
                ? tas::kTasMaxMonsterParts : static_cast<std::uint32_t>(t.emPartFlinchCount);
            if (flCnt > 0U) {
                char flHeader[64]{};
                std::snprintf(flHeader, sizeof(flHeader), "Parts Flinch & Wound (%u)###MonsterPartsFlinch",
                              static_cast<unsigned>(flCnt));
                if (ImGui::TreeNodeEx(flHeader, ImGuiTreeNodeFlags_DefaultOpen)) {
                    const float barH = ImGui::GetFontSize() + 3.0f;
                    for (std::uint32_t p = 0U; p < flCnt; ++p) {
                        const auto& pf = t.emPartsFlinch[p];
                        if (pf.maxHp <= 0.5f && pf.flinchCount == 0 && pf.tenderized == 0U) continue;
                        const float frac = (pf.maxHp > 1.0f) ? std::clamp(pf.curHp / pf.maxHp, 0.0f, 1.0f) : 0.0f;
                        const bool clamped = (pf.maxHp > 1.0f && pf.curHp <= 0.5f);
                        char pName[32]{};
                        if (t.hasFatalis && p == 0U) {
                            std::snprintf(pName, sizeof(pName), "P1(Head)");
                        } else {
                            std::snprintf(pName, sizeof(pName), "Part %u", static_cast<unsigned>(p + 1U));
                        }
                        char tndTag[28]{};
                        if (pf.tenderized != 0U) {
                            std::snprintf(tndTag, sizeof(tndTag), " [TND %.0fs]", static_cast<double>(pf.tenderRemSec));
                        }
                        char flTxt[128]{};
                        std::snprintf(flTxt, sizeof(flTxt), "%s #%d: %.0f/%.0f%s%s",
                                      pName, pf.flinchCount,
                                      static_cast<double>(pf.curHp),
                                      static_cast<double>(pf.maxHp),
                                      clamped ? " [WAIT]" : "",
                                      tndTag);
                        const ImVec4 col = (pf.tenderized != 0U)
                            ? ImVec4(0.42f, 0.62f, 0.94f, 1.0f)
                            : ImVec4(0.68f, 0.44f, 0.88f, 1.0f);
                        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, col);
                        ImGui::ProgressBar(frac, ImVec2(-1.0f, barH), flTxt);
                        ImGui::PopStyleColor();
                    }
                    ImGui::TreePop();
                }
            } else {
                const float flFrac = (t.emHeadFlinchMaxHp > 1.0f)
                    ? std::clamp(t.emHeadFlinchCurHp / t.emHeadFlinchMaxHp, 0.0f, 1.0f) : 0.0f;
                const bool flClamped = (t.emHeadFlinchMaxHp > 1.0f && t.emHeadFlinchCurHp <= 0.5f);
                char flTxt[96]{};
                std::snprintf(flTxt, sizeof(flTxt), "Part 1 Flinch #%d: %.0f / %.0f%s",
                              t.emHeadFlinchCount,
                              static_cast<double>(t.emHeadFlinchCurHp),
                              static_cast<double>(t.emHeadFlinchMaxHp),
                              flClamped ? " [WAIT]" : "");
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.70f, 0.45f, 0.90f, 1.0f));
                ImGui::ProgressBar(flFrac, ImVec2(-1.0f, 0.0f), flTxt);
                ImGui::PopStyleColor();
            }

            ImGui::Text("Em Action : %d:%d (t=%.2fs)  launch=%d",
                        t.emActSet, t.emActId, static_cast<double>(t.emActTime), t.emLastLaunchAct);
            if (t.hasHeadBone) {
                ImGui::Text("P1 Bone   : 3D=%.1f  XZ=%.1f  dY=%.1f  Yaw=%+.1f deg",
                            static_cast<double>(t.distToHead3D),
                            static_cast<double>(t.distToHeadXZ),
                            static_cast<double>(t.headDeltaY),
                            static_cast<double>(t.headYawOffsetRad * kRadToDeg));
                float aimP = 0.0f, aimY = 0.0f;
                if (tas::ComputeFatalisHeadAimAnglesDeg(t, headAimYawOffDeg_, headAimYawOnly_, aimP, aimY)) {
                    ImGui::TextColored(ImVec4(0.45f, 0.88f, 1.0f, 1.0f),
                                       "Aim->P1   : p=%+.2f deg  y=%+.2f deg",
                                       static_cast<double>(aimP), static_cast<double>(aimY));
                }
            }
        }
    }

    // ---- Engine Health Footer ----
    if (ImGui::CollapsingHeader("Runtime Diagnostics", 0)) {
        ImGui::Text("Hooks Mask : 0x%03X | Hook0 Health: %u", shm_.installedHookMask, static_cast<unsigned>(shm_.hook0Health));
        ImGui::Text("ThreadNum  : %u | SimTicks: %llu", shm_.liveThreadNum, static_cast<unsigned long long>(shm_.simTickCounter));
        const bool diagSkipMode   = (shm_.ffMode != static_cast<std::uint8_t>(tas::TasFfMode::Render));
        const bool diagSkipActive = (shm_.renderSkipActive != 0U) || ((shm_.flags & tas::kShmFlagRenderSkipActive) != 0U);
        const float diagSimFps    = (shm_.liveSimFps > 0.0f && std::isfinite(shm_.liveSimFps)) ? shm_.liveSimFps : 0.0f;
        const float diagMul       = (activeFps > 0.5f) ? (diagSimFps / activeFps) : 0.0f;
        const std::uint16_t diagPrevMs =
            (shm_.ffPreviewMs >= tas::kTasFfPreviewMinMs && shm_.ffPreviewMs <= tas::kTasFfPreviewMaxMs)
                ? shm_.ffPreviewMs
                : tas::kTasFfPreviewDefaultMs;
        ImGui::Text("FF Mode    : %s (%ums) | Skip: %s | Sim: %.1f FPS (%.2fx)",
                    diagSkipMode ? "Skip" : "Render",
                    static_cast<unsigned>(diagPrevMs),
                    diagSkipActive ? "ACTIVE" : "idle",
                    static_cast<double>(diagSimFps),
                    static_cast<double>(diagMul));
        const bool diagAutoEn   = StudioIpcClient::IsAutoRecEnabled(shm_);
        const bool diagAutoAct  = StudioIpcClient::IsAutoRecActive(shm_);
        const bool diagAutoSusp = diagAutoEn && !diagAutoAct && (shm_.mode != 0U);
        ImGui::Text("AutoRec    : %s",
                    diagAutoAct ? "ON (ACTIVE)"
                                : (diagAutoSusp ? "ON (paused by manual mode)"
                                                : (diagAutoEn ? "ON (armed)" : "off")));
        ImGui::Text("FP Rec/Ref : %u / %u | Better-IN-Q: %s",
                    shm_.recFpCount, shm_.refFpCount,
                    (shm_.flags & tas::kShmFlagBiqConnected) ? "ON" : "off");
        if ((shm_.flags & tas::kShmFlagExternalPauseWarn) != 0U) {
            ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.25f, 1.0f), "WARN: External pause mod detected!");
        }
    }

    ImGui::End();
}


} // namespace studio
