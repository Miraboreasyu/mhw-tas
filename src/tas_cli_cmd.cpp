#include "tas_cli.h"
#include "tas_capture_service.h"

#include <cstdio>
#include <string>

namespace tas::cli {

void __fastcall Cmd_Tas(int argc, const char* const* argv, const char* /*rawArgStr*/, void*) {
    const MhwRngHostApi* host = g_host;
    if (!host) return;
    auto& eng = tas::TasEngine::Instance();

    if (argc <= 0 || !argv || !argv[0] || StrIEq(argv[0], "status")) {
        PrintStatus(host);
        return;
    }

    const char* sub = argv[0];
    if (StrIEq(sub, "dump_state")) {
        if (argc < 2 || !argv[1] || argv[1][0] == '\0') {
            ChatPrintfSafe(host, "[tas] Usage: $rng tas dump_state <output_path>");
            return;
        }
        const bool ok = tas::capture::DumpCanonicalProfileAStateJsonSEH(
            host->exeBase, host->exeEnd, host, argv[1]);
        ChatPrintfSafe(host, "[tas] dump_state %s: %s", ok ? "OK" : "FAIL", argv[1]);
        if (host->Log) host->Log(g_selfId, "[tas] dump_state %s: %s", ok ? "OK" : "FAIL", argv[1]);
        return;
    }
    if (StrIEq(sub, "help") || StrIEq(sub, "?")) {
        PrintHelp(host);
        return;
    }

    if (StrIEq(sub, "record") || StrIEq(sub, "rec")) {
        bool viaRestart = false;
        const char* name = nullptr;
        std::int32_t biqSetId = tas::kBiqSetAuto;
        for (int i = 1; i < argc; ++i) {
            std::int32_t parsedSet = tas::kBiqSetAuto;
            if (StrIEq(argv[i], "-r") || StrIEq(argv[i], "restart")) {
                viaRestart = true;
            } else if (ParseBiqSetArg(argv[i], parsedSet)) {
                biqSetId = parsedSet;
            } else if (argv[i][0] == '-' ||
                       _strnicmp(argv[i], "set=", 4) == 0 ||
                       _strnicmp(argv[i], "biq=", 4) == 0) {
                ChatPrintfSafe(host, "[tas] Unknown or invalid record flag '%s'. Usage: $rng tas record [-r] [name] [set=N|auto|skip]", argv[i]);
                return;
            } else if (!name) {
                name = argv[i];
            }
        }
        if (eng.StartRecord(name, viaRestart, 0U, biqSetId)) {
            ChatPrintfSafe(host, "[tas] Recording %s (tape='%s', set=%d)...",
                           viaRestart ? "queued after Frame-0 restart" : "started @ F0",
                           name ? name : "current", biqSetId);
            if (host->Log) {
                host->Log(g_selfId, "[tas] CLI record queued (viaRestart=%d, tape='%s', set=%d, ticks=%llu)",
                          viaRestart ? 1 : 0, name ? name : "current", biqSetId,
                          static_cast<unsigned long long>(eng.GetMainTimingTicks()));
            }
            WarnIfHook0Stalled(host, eng, "record");
        }
        return;
    }

    if (StrIEq(sub, "stop")) {
        if (eng.Stop()) {
            ChatPrintSafe(host, "[tas] Stop requested...");
            if (host->Log) {
                host->Log(g_selfId, "[tas] CLI stop queued (ticks=%llu)",
                          static_cast<unsigned long long>(eng.GetMainTimingTicks()));
            }
            WarnIfHook0Stalled(host, eng, "stop");
        }
        return;
    }

    if (StrIEq(sub, "abort") || StrIEq(sub, "discard")) {
        if (eng.AbortRecord()) {
            ChatPrintSafe(host, "[tas] Abort requested (discarding unsaved recording without overwriting disk)...");
            WarnIfHook0Stalled(host, eng, "abort");
        }
        return;
    }

    if (StrIEq(sub, "rebaseline") || StrIEq(sub, "rebase")) {
        if (eng.RebaselineFp()) {
            ChatPrintSafe(host, "[tas] Re-baseline (.fp.bin) queued from latest complete replay/verify...");
            WarnIfHook0Stalled(host, eng, "rebaseline");
        }
        return;
    }

    if (StrIEq(sub, "equip") || StrIEq(sub, "loadout")) {
        const char* act = (argc >= 2) ? argv[1] : "status";
        if (StrIEq(act, "stamp") || StrIEq(act, "attach") || StrIEq(act, "save")) {
            tas::TasPendingCmd cmd{};
            cmd.kind = tas::TasPendingCmdKind::StampTapeEquip;
            if (argc >= 3 && argv[2][0] != '\0') cmd.argStr = argv[2];
            eng.EnqueueUiCmd(cmd);
            ChatPrintfSafe(host, "[tas] Equip/items/radial stamp queued for '%s'...",
                           cmd.argStr.empty() ? "current tape" : cmd.argStr.c_str());
            return;
        }
        if (StrIEq(act, "biq") || StrIEq(act, "frombiq")) {
            tas::TasPendingCmd cmd{};
            cmd.kind   = tas::TasPendingCmdKind::StampEquipFromBiq;
            cmd.argI32 = -1; // auto = active Better-IN-Q set
            for (int i = 2; i < argc; ++i) {
                std::int32_t parsedSet = -1;
                if (StrIEq(argv[i], "auto")) {
                    cmd.argI32 = -1;
                } else if (ParseBiqSetArg(argv[i], parsedSet) && parsedSet > 0) {
                    cmd.argI32 = parsedSet;
                } else if (cmd.argI32 <= 0 && argv[i][0] >= '0' && argv[i][0] <= '9') {
                    cmd.argI32 = std::atoi(argv[i]);
                } else if (cmd.argStr.empty()) {
                    cmd.argStr = argv[i];
                }
            }
            eng.EnqueueUiCmd(cmd);
            ChatPrintfSafe(host, "[tas] BIQ set #%d loadout stamp queued for '%s'...",
                           cmd.argI32, cmd.argStr.empty() ? "current tape" : cmd.argStr.c_str());
            return;
        }
        if (StrIEq(act, "clear") || StrIEq(act, "remove")) {
            tas::TasPendingCmd cmd{};
            cmd.kind = tas::TasPendingCmdKind::ClearTapeEquip;
            if (argc >= 3 && argv[2][0] != '\0') cmd.argStr = argv[2];
            eng.EnqueueUiCmd(cmd);
            ChatPrintfSafe(host, "[tas] Clearing embedded [equip]/[items] from '%s'...",
                           cmd.argStr.empty() ? "current tape" : cmd.argStr.c_str());
            return;
        }
        auto parseOnOff = [](const char* s) -> int {
            if (!s) return -1;
            if (StrIEq(s, "on") || StrIEq(s, "1") || StrIEq(s, "true")) return 1;
            if (StrIEq(s, "off") || StrIEq(s, "0") || StrIEq(s, "false")) return 0;
            return -1;
        };
        if (StrIEq(act, "on") || StrIEq(act, "off") || StrIEq(act, "1") || StrIEq(act, "0")) {
            const int v = parseOnOff(act);
            eng.SetEquipConfig(v, -1, -1, -1);
            ChatPrintfSafe(host, "[tas] Apply tape embedded equip: %s", v ? "ON" : "OFF");
            return;
        }
        if (StrIEq(act, "layered") && argc >= 3) {
            const int v = parseOnOff(argv[2]);
            if (v >= 0) {
                eng.SetEquipConfig(-1, v, -1, -1);
                ChatPrintfSafe(host, "[tas] Apply tape layered armor/pigments: %s", v ? "ON" : "OFF (keep yours)");
                return;
            }
        }
        if (StrIEq(act, "items") && argc >= 3) {
            const int v = parseOnOff(argv[2]);
            if (v >= 0) {
                eng.SetEquipConfig(-1, -1, v, -1);
                ChatPrintfSafe(host, "[tas] Apply tape items/bar/radial: %s", v ? "ON" : "OFF");
                return;
            }
        }
        if (StrIEq(act, "record") && argc >= 3) {
            const int v = parseOnOff(argv[2]);
            if (v >= 0) {
                eng.SetEquipConfig(-1, -1, -1, v);
                ChatPrintfSafe(host, "[tas] Embed equip/items on record: %s", v ? "ON" : "OFF");
                return;
            }
        }
        const tas::TasEquipConfigSnapshot s = eng.GetEquipConfigSnapshot();
        ChatPrintfSafe(host,
                       "[tas] Tape Equip: embedded[eq=%d,items=%d] scratch=%d | apply=%s layered=%s items=%s record=%s",
                       s.hasEmbeddedEquip ? 1 : 0, s.hasEmbeddedItems ? 1 : 0, s.scratchActive ? 1 : 0,
                       s.applyEquip ? "ON" : "OFF", s.applyLayered ? "ON" : "OFF",
                       s.applyItems ? "ON" : "OFF", s.embedOnRecord ? "ON" : "OFF");
        ChatPrintSafe(host, "[tas] Usage: $rng tas equip [stamp [tape] | biq [setId|auto] [tape] | clear [tape] | on|off | layered on|off | items on|off | record on|off]");
        return;
    }

    if (StrIEq(sub, "play")) {
        bool viaRestart = false;
        const char* name = nullptr;
        std::int32_t biqSetId = tas::kBiqSetAuto;
        for (int i = 1; i < argc; ++i) {
            std::int32_t parsedSet = tas::kBiqSetAuto;
            if (StrIEq(argv[i], "-r") || StrIEq(argv[i], "restart")) {
                viaRestart = true;
            } else if (ParseBiqSetArg(argv[i], parsedSet)) {
                biqSetId = parsedSet;
            } else if (argv[i][0] == '-' ||
                       _strnicmp(argv[i], "set=", 4) == 0 ||
                       _strnicmp(argv[i], "biq=", 4) == 0) {
                ChatPrintfSafe(host, "[tas] Unknown or invalid play flag '%s'. Usage: $rng tas play [-r] [name] [set=N|auto|skip]", argv[i]);
                return;
            } else if (!name) {
                name = argv[i];
            }
        }
        if (eng.StartPlay(name, viaRestart, 0U, biqSetId)) {
            ChatPrintfSafe(host, "[tas] Playback %s (tape='%s', set=%d)...",
                           viaRestart ? "queued after Frame-0 restart" : "started",
                           name ? name : "current", biqSetId);
            if (host->Log) {
                host->Log(g_selfId, "[tas] CLI play queued (viaRestart=%d, tape='%s', set=%d, ticks=%llu)",
                          viaRestart ? 1 : 0, name ? name : "current", biqSetId,
                          static_cast<unsigned long long>(eng.GetMainTimingTicks()));
            }
            WarnIfHook0Stalled(host, eng, "play");
        }
        return;
    }

    if (StrIEq(sub, "ff") || StrIEq(sub, "turbo")) {
        if (argc >= 2 && StrIEq(argv[1], "off")) {
            if (eng.DisableFastForward()) {
                ChatPrintSafe(host, "[tas] Turbo fast-forward disabled.");
                WarnIfHook0Stalled(host, eng, "ff");
            } else {
                ChatPrintSafe(host, "[tas] FF failed: TAS engine not initialized.");
            }
            return;
        }

        bool viaRestart = false;
        const char* pos[4]{};
        int posCnt = 0;
        for (int i = 1; i < argc; ++i) {
            if (StrIEq(argv[i], "-r") || StrIEq(argv[i], "restart")) {
                viaRestart = true;
            } else if (posCnt < 4) {
                pos[posCnt++] = argv[i];
            }
        }

        if (viaRestart) {
            const char* tapeArg = (posCnt >= 1) ? pos[0] : nullptr;
            bool hasTarget = false;
            std::uint32_t targetFrame = 0U;
            const char* targetMarker = nullptr;
            if (posCnt >= 2) {
                std::uint32_t parsed = 0U;
                if (ParseU32(pos[1], parsed)) {
                    if (parsed > 0U) {
                        hasTarget   = true;
                        targetFrame = parsed;
                    }
                    // parsed == 0 -> full tape (hasTarget stays false)
                } else {
                    targetMarker = pos[1];
                }
            }
            if (eng.StartFastForwardRestart(tapeArg, hasTarget, targetFrame, targetMarker)) {
                if (targetMarker) {
                    ChatPrintfSafe(host, "[tas] Turbo (%s) playback queued after Frame-0 restart (tape='%s', target=%s)...",
                                   tas::FfModeName(eng.GetFfMode()), tapeArg ? tapeArg : "current", targetMarker);
                } else if (hasTarget) {
                    ChatPrintfSafe(host, "[tas] Turbo (%s) playback queued after Frame-0 restart (tape='%s', target=F%u)...",
                                   tas::FfModeName(eng.GetFfMode()), tapeArg ? tapeArg : "current", targetFrame);
                } else {
                    ChatPrintfSafe(host, "[tas] Turbo (%s) playback queued after Frame-0 restart (tape='%s', full tape)...",
                                   tas::FfModeName(eng.GetFfMode()), tapeArg ? tapeArg : "current");
                }
                if (host->Log) {
                    host->Log(g_selfId, "[tas] CLI ff -r queued (tape='%s', hasTgt=%d, tgt=%u, marker='%s', ticks=%llu)",
                              tapeArg ? tapeArg : "current", hasTarget ? 1 : 0,
                              hasTarget ? targetFrame : 0U, targetMarker ? targetMarker : "",
                              static_cast<unsigned long long>(eng.GetMainTimingTicks()));
                }
                WarnIfHook0Stalled(host, eng, "ff");
            }
            return;
        }

        if (posCnt >= 1) {
            std::uint32_t target = 0U;
            if (ParseU32(pos[0], target)) {
                const bool hasTgt = (target > 0U);
                if (eng.SetFastForward(true, hasTgt ? target : 0xFFFFFFFFU)) {
                    if (hasTgt) {
                        ChatPrintfSafe(host, "[tas] Turbo (%s) FF -> auto-pause at exact Frame %u.",
                                       tas::FfModeName(eng.GetFfMode()), target);
                    } else {
                        ChatPrintfSafe(host, "[tas] Turbo (%s) FF enabled (full tape).",
                                       tas::FfModeName(eng.GetFfMode()));
                    }
                    WarnIfHook0Stalled(host, eng, "ff");
                }
            } else {
                if (eng.SetFastForwardMarker(pos[0])) {
                    ChatPrintfSafe(host, "[tas] Turbo (%s) FF -> auto-pause at marker '%s'.",
                                   tas::FfModeName(eng.GetFfMode()), pos[0]);
                    WarnIfHook0Stalled(host, eng, "ff");
                }
            }
        } else {
            if (eng.SetFastForward(false, 0xFFFFFFFFU)) {
                ChatPrintfSafe(host, "[tas] Toggled Turbo (%s) fast-forward.", tas::FfModeName(eng.GetFfMode()));
                WarnIfHook0Stalled(host, eng, "ff");
            }
        }
        return;
    }

    if (StrIEq(sub, "ffmode") || StrIEq(sub, "ff_mode") || StrIEq(sub, "turbomode")) {
        if (argc < 2 || StrIEq(argv[1], "status")) {
            ChatPrintfSafe(host,
                           "[tas] FF Mode=%s | preview=%ums | renderSkipActive=%s | liveSimFps=%.1f (usage: $rng tas ffmode [render|skip] [16..1000])",
                           tas::FfModeName(eng.GetFfMode()),
                           static_cast<unsigned>(eng.GetFfPreviewMs()),
                           eng.IsRenderSkipActive() ? "ON" : "OFF",
                           static_cast<double>(eng.GetLiveSimFps()));
            return;
        }
        tas::TasFfMode reqMode = eng.GetFfMode();
        std::uint32_t  reqPrev = 0U;
        int            nextArg = 1;
        if (StrIEq(argv[1], "render") || StrIEq(argv[1], "tier1") || StrIEq(argv[1], "0")) {
            reqMode = tas::TasFfMode::Render;
            nextArg = 2;
        } else if (StrIEq(argv[1], "skip") || StrIEq(argv[1], "renderskip") ||
                   StrIEq(argv[1], "render_skip") || StrIEq(argv[1], "tier2") || StrIEq(argv[1], "1")) {
            reqMode = tas::TasFfMode::RenderSkip;
            nextArg = 2;
        } else {
            std::uint32_t parsedMs = 0U;
            if (ParseU32(argv[1], parsedMs) && parsedMs > 0U) {
                reqPrev = parsedMs;
                nextArg = 2;
            } else {
                ChatPrintfSafe(host, "[tas] Invalid ffmode '%s' (expected render|skip [preview_ms 16..1000]).", argv[1]);
                return;
            }
        }
        if (argc > nextArg) {
            std::uint32_t parsedMs = 0U;
            if (!ParseU32(argv[nextArg], parsedMs) || parsedMs == 0U) {
                ChatPrintfSafe(host, "[tas] Invalid preview_ms '%s' (expected 16..1000).", argv[nextArg]);
                return;
            }
            reqPrev = parsedMs;
        }
        std::string err;
        if (eng.SetFfMode(reqMode, reqPrev, &err)) {
            ChatPrintfSafe(host, "[tas] FF Mode -> %s (preview=%ums, saved to mhw_tas.ini).",
                           tas::FfModeName(eng.GetFfMode()),
                           static_cast<unsigned>(eng.GetFfPreviewMs()));
        } else {
            ChatPrintfSafe(host, "[tas] FF Mode update failed: %s", err.empty() ? "not initialized" : err.c_str());
        }
        return;
    }

    if (StrIEq(sub, "ffmt") || StrIEq(sub, "ff_mt") || StrIEq(sub, "mtff")) {
        if (argc < 2 || StrIEq(argv[1], "status")) {
            const tas::FfMtStatusSnapshot ms = eng.GetFfMtStatusSnapshot();
            char reqBuf[16]{};
            if (ms.requestedThreads == tas::kFfMtThreadsAuto) {
                std::snprintf(reqBuf, sizeof(reqBuf), "auto");
            } else {
                std::snprintf(reqBuf, sizeof(reqBuf), "%u", static_cast<unsigned>(ms.requestedThreads));
            }
            const char* mode1xSuffix =
                (ms.config1xMode == tas::TasFfMt1xMode::Auto)
                    ? (ms.autoState.latched ? "(latched)" : "(standby)")
                    : "";
            ChatPrintfSafe(
                host,
                "[tas] FF-MT=%s | 1x=%s%s | active=%s | vfxLines=%s | fastBypass=%s | threads=req:%s/eff:%u/maxEffThreads:%u | liveWorkers=%u | gateBlockedReason=%s(turbo=%s) | PatchP1=%s",
                tas::FfMtModeName(ms.configMode),
                tas::FfMt1xModeName(ms.config1xMode),
                mode1xSuffix,
                ms.activeThisTick ? "ON" : "OFF",
                ms.vfxLinesEnabled ? "on" : "off",
                eng.HasHostThreadFastBypass() ? "on" : "off",
                reqBuf,
                static_cast<unsigned>(ms.effectiveThreads),
                static_cast<unsigned>(ms.maxEffThreads),
                static_cast<unsigned>(ms.liveWorkers),
                tas::FfMtBlockReasonName(ms.gateBlockedReason),
                tas::FfMtBlockReasonName(ms.turboBlockedReason),
                eng.IsPatchP1Active() ? "OK" : "OFF");
            ChatPrintfSafe(
                host,
                "[tas] FF-MT scopes: Render=%llu UmbraSh=%llu UmbraCam=%llu Scene=%llu SpeedTree=%llu InstV50=%llu MoveL15=%llu MoveL10=%llu",
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeRenderMove]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeUmbraShadow]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeUmbraCamera]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeSceneMove]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeSpeedTree]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeInstancingV50]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeMoveLine15]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeMoveLine10]));
            ChatPrintfSafe(
                host,
                "[tas] FF-MT vfxScopes: MoveL19=%llu MoveL34=%llu | L19[mt=%llu,ser=%llu] L34[mt=%llu,ser=%llu]",
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeMoveLine19]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeMoveLine34]),
                static_cast<unsigned long long>(ms.l19MtUnits),
                static_cast<unsigned long long>(ms.l19SerialUnits),
                static_cast<unsigned long long>(ms.l34MtUnits),
                static_cast<unsigned long long>(ms.l34SerialUnits));
            ChatPrintfSafe(
                host,
                "[tas] FF-MT splits: L15[mt=%llu,ser=%llu] L10[mt=%llu,ser=%llu] | skips[sh=%llu dm=%llu net=%llu mat=%llu eff=%llu inst=%llu]",
                static_cast<unsigned long long>(ms.l15MtUnits),
                static_cast<unsigned long long>(ms.l15SerialUnits),
                static_cast<unsigned long long>(ms.l10MtUnits),
                static_cast<unsigned long long>(ms.l10SerialUnits),
                static_cast<unsigned long long>(eng.GetShadowCullSkippedCount()),
                static_cast<unsigned long long>(eng.GetDrawModelSkippedCount()),
                static_cast<unsigned long long>(eng.GetNetworkMoveSkippedCount()),
                static_cast<unsigned long long>(eng.GetMatCbSkippedCount()),
                static_cast<unsigned long long>(eng.GetEffDrawSkippedCount()),
                static_cast<unsigned long long>(eng.GetInstDrawSkippedCount()));
            ChatPrintfSafe(
                host,
                "[tas] FF-MT tripwire=%s(rva=+0x%08X,hits=%llu,snowExempt=%llu,vfxExempt=%llu)",
                ms.tripwireTripped ? "TRIPPED" : "ARMED",
                ms.tripwireRva,
                static_cast<unsigned long long>(ms.tripwireHits),
                static_cast<unsigned long long>(ms.exemptSnowHits),
                static_cast<unsigned long long>(ms.exemptVfxHits));
            if (ms.tripDiag.valid) {
                const std::string diagStr = eng.FormatFfMtTripDiag(ms.tripDiag, true);
                for (std::size_t off = 0U; off < diagStr.size(); off += 210U) {
                    const std::string chunk = diagStr.substr(off, 210U);
                    ChatPrintfSafe(host,
                                   (off == 0U) ? "[tas] FF-MT tripDiag: %s" : "[tas] FF-MT tripDiag(+): %s",
                                   chunk.c_str());
                }
            }
            return;
        }
        if (StrIEq(argv[1], "1x") || StrIEq(argv[1], "rt") || StrIEq(argv[1], "realtime")) {
            if (argc < 3 || StrIEq(argv[2], "status")) {
                const tas::FfMtStatusSnapshot ms = eng.GetFfMtStatusSnapshot();
                ChatPrintfSafe(
                    host,
                    "[tas] FF-MT 1x (Rec/Play) = %s (latched=%s, score=%u/%u, warmup=%u, lastCpu=%.1fms, lastFrame=%.1fms).",
                    tas::FfMt1xModeName(ms.config1xMode),
                    ms.autoState.latched ? "yes" : "no",
                    static_cast<unsigned>(ms.autoState.score),
                    static_cast<unsigned>(tas::kFfMtAutoTriggerScore),
                    static_cast<unsigned>(ms.autoState.warmupRemaining),
                    ms.autoState.lastCpuMs,
                    ms.autoState.lastTotalMs);
                return;
            }
            tas::TasFfMt1xMode parsed1x = tas::TasFfMt1xMode::Auto;
            if (!tas::ParseFfMt1xMode(argv[2], parsed1x, /*allowNumeric=*/true)) {
                ChatPrintfSafe(host, "[tas] Invalid ffmt 1x mode '%s' (expected off|auto|on|status).", argv[2]);
                return;
            }
            std::string err1x;
            if (eng.SetFfMt1xMode(parsed1x, &err1x)) {
                ChatPrintfSafe(host, "[tas] FF-MT 1x (Rec/Play) -> %s (saved to mhw_tas.ini).",
                               tas::FfMt1xModeName(eng.GetFfMt1xMode()));
            } else {
                ChatPrintfSafe(host, "[tas] FF-MT 1x update failed: %s", err1x.empty() ? "invalid value" : err1x.c_str());
            }
            return;
        }
        if (StrIEq(argv[1], "vfx") || StrIEq(argv[1], "vfx_lines") || StrIEq(argv[1], "vfxlines")) {
            if (argc < 3 || StrIEq(argv[2], "status")) {
                ChatPrintfSafe(host, "[tas] FF-MT VFX lines (L19/L34 uMhEffect/uBindMhEffect) = %s (requires TAKEOVER).",
                               eng.GetFfMtVfxLinesEnabled() ? "ON" : "OFF");
                return;
            }
            bool enable = false;
            if (StrIEq(argv[2], "on") || StrIEq(argv[2], "1") || StrIEq(argv[2], "true")) {
                enable = true;
            } else if (StrIEq(argv[2], "off") || StrIEq(argv[2], "0") || StrIEq(argv[2], "false")) {
                enable = false;
            } else {
                ChatPrintfSafe(host, "[tas] Invalid ffmt vfx arg '%s' (expected on|off|status).", argv[2]);
                return;
            }
            const bool saved = eng.SetFfMtVfxLinesEnabled(enable);
            ChatPrintfSafe(host, "[tas] FF-MT VFX lines (L19/L34) -> %s (%s).",
                           enable ? "ON" : "OFF", saved ? "saved to mhw_tas.ini" : "in-memory only");
            return;
        }
        if (StrIEq(argv[1], "reset") || StrIEq(argv[1], "rearm")) {
            eng.ResetFfMtTripwire();
            ChatPrintSafe(host, "[tas] FF-MT foreign-thread RNG tripwire reset & re-armed.");
            return;
        }
        tas::TasFfMtMode reqMode = eng.GetFfMtMode();
        bool             updateThreads = false;
        std::uint32_t    reqThreads    = eng.GetFfMtRequestedThreads();
        int              nextArg       = 1;

        tas::TasFfMtMode parsedMode = tas::TasFfMtMode::Tier1a;
        if (tas::ParseFfMtMode(argv[1], parsedMode, /*allowNumeric=*/false)) {
            reqMode = parsedMode;
            nextArg = 2;
        } else if (StrIEq(argv[1], "auto")) {
            updateThreads = true;
            reqThreads    = tas::kFfMtThreadsAuto;
            nextArg       = 2;
        } else {
            std::uint32_t parsedThr = 0U;
            if (ParseU32(argv[1], parsedThr) && (parsedThr == 0U || (parsedThr >= 2U && parsedThr <= tas::kFfMtMaxThreads))) {
                updateThreads = true;
                reqThreads    = parsedThr;
                nextArg       = 2;
            } else {
                ChatPrintfSafe(host, "[tas] Invalid ffmt arg '%s' (usage: $rng tas ffmt [off|tier1a|tier1b|1x|vfx|status|reset] [auto|2..15]).", argv[1]);
                return;
            }
        }
        if (argc > nextArg) {
            if (StrIEq(argv[nextArg], "auto")) {
                updateThreads = true;
                reqThreads    = tas::kFfMtThreadsAuto;
            } else {
                std::uint32_t parsedThr = 0U;
                if (!ParseU32(argv[nextArg], parsedThr) || (parsedThr != 0U && (parsedThr < 2U || parsedThr > tas::kFfMtMaxThreads))) {
                    ChatPrintfSafe(host, "[tas] Invalid ffmt threads '%s' (expected auto, 0, or 2..15).", argv[nextArg]);
                    return;
                }
                updateThreads = true;
                reqThreads    = parsedThr;
            }
        }
        std::string err;
        if (eng.SetFfMtConfig(reqMode, updateThreads, reqThreads, &err)) {
            const std::uint32_t storedThr = eng.GetFfMtRequestedThreads();
            if (storedThr == tas::kFfMtThreadsAuto) {
                ChatPrintfSafe(host, "[tas] FF-MT -> %s (threads=auto, saved to mhw_tas.ini).",
                               tas::FfMtModeName(eng.GetFfMtMode()));
            } else {
                ChatPrintfSafe(host, "[tas] FF-MT -> %s (threads=%u, saved to mhw_tas.ini).",
                               tas::FfMtModeName(eng.GetFfMtMode()),
                               static_cast<unsigned>(storedThr));
            }
        } else {
            ChatPrintfSafe(host, "[tas] FF-MT update failed: %s", err.empty() ? "invalid arguments" : err.c_str());
        }
        return;
    }

    if (StrIEq(sub, "fps")) {
        if (argc < 2 || StrIEq(argv[1], "status")) {
            ChatPrintfSafe(host, "[tas] Target fixed FPS = %.2f (supported: 30..240, e.g. 60, 90, 120, 144, 165, 240)",
                           static_cast<double>(eng.GetTargetFps()));
            return;
        }
        float reqFps = 60.0f;
        if (!ParseFloat(argv[1], reqFps) || reqFps < 30.0f || reqFps > 240.0f) {
            ChatPrintfSafe(host, "[tas] Invalid FPS '%s' (expected 30..240, e.g. 60, 90, 120).", argv[1]);
            return;
        }
        std::string err;
        if (eng.SetTargetFps(reqFps, &err)) {
            ChatPrintfSafe(host, "[tas] Target deterministic FPS -> %.2f (saved to mhw_tas.ini; applies to new Rec -r / playback).",
                           static_cast<double>(eng.GetTargetFps()));
        } else {
            ChatPrintfSafe(host, "[tas] FPS change rejected: %s", err.c_str());
        }
        return;
    }

    if (StrIEq(sub, "slow")) {
        if (argc < 2) {
            ChatPrintSafe(host, "[tas] Usage: $rng tas slow <N> (1=1.0x, 2=0.5x, 4=0.25x, 10=0.1x, max=60)");
            return;
        }
        std::uint32_t n = 1U;
        if (!ParseU32(argv[1], n) || n == 0U) {
            ChatPrintfSafe(host, "[tas] Invalid slow-mo divisor: %s (expected 1..60)", argv[1]);
            return;
        }
        if (n > 60U) n = 60U;
        if (eng.SetSlowMo(n)) {
            ChatPrintfSafe(host, "[tas] Slow-Mo fixed-FPS cadence set to 1/%u (%.2fx @ %.0fFPS).",
                           n, 1.0 / static_cast<double>(n), static_cast<double>(eng.GetTargetFps()));
            WarnIfHook0Stalled(host, eng, "slow");
        } else {
            ChatPrintSafe(host, "[tas] Slow-Mo failed: TAS engine not initialized.");
        }
        return;
    }

    if (StrIEq(sub, "pause")) {
        if (eng.Pause()) {
            ChatPrintSafe(host, "[tas] Pause requested (sMain freeze)...");
            WarnIfHook0Stalled(host, eng, "pause");
        }
        return;
    }

    if (StrIEq(sub, "resume")) {
        if (eng.Resume()) {
            ChatPrintSafe(host, "[tas] Resume requested...");
            WarnIfHook0Stalled(host, eng, "resume");
        }
        return;
    }

    if (StrIEq(sub, "step")) {
        std::uint32_t n = 1U;
        if (argc >= 2 && !ParseU32(argv[1], n)) {
            ChatPrintfSafe(host, "[tas] Invalid step count: %s", argv[1]);
            return;
        }
        if (n == 0U) n = 1U;
        if (eng.StepFrames(n)) {
            ChatPrintfSafe(host, "[tas] Stepping +%uF...", n);
            WarnIfHook0Stalled(host, eng, "step");
        }
        return;
    }

    if (StrIEq(sub, "stepuntil") || StrIEq(sub, "su")) {
        if (argc < 2) {
            ChatPrintSafe(host, "[tas] Usage: $rng tas stepuntil <charge [1-3]|overcharge [N]|cancel [any|charge|charge_buf|tackle|tackle_buf|roll|roll_buf|slinger|guard|sheathe|move|yb]|plact [id]|idle|hitstop|hitstop_end|emact [id]|flinch [any|p1..p16]|partbreak [any|p1..p16]|phase|off> [maxF]");
            return;
        }
        if (StrIEq(argv[1], "off") || StrIEq(argv[1], "cancel_step") || StrIEq(argv[1], "stop")) {
            (void)eng.CancelStepUntil();
            ChatPrintSafe(host, "[tas] Condition-gated stepping cancelled.");
            return;
        }
        tas::TasCondStepSpec spec{};
        std::string err;
        if (!tas::ParseCondStepArgs(argc - 1, argv + 1, spec, &err)) {
            ChatPrintfSafe(host, "[tas] Invalid stepuntil spec: %s", err.c_str());
            return;
        }
        if (eng.StepUntil(spec)) {
            ChatPrintfSafe(host, "[tas] Condition-gated stepping armed: %s", tas::FormatCondStepSpec(spec).c_str());
            WarnIfHook0Stalled(host, eng, "stepuntil");
        }
        return;
    }

    if (StrIEq(sub, "rerun")) {
        if (argc < 2) {
            ChatPrintSafe(host, "[tas] Usage: $rng tas rerun <targetFrame> [1x|turbo] [questId]");
            return;
        }
        std::uint32_t targetFrame = 0U;
        if (!ParseU32(argv[1], targetFrame)) {
            ChatPrintfSafe(host, "[tas] Invalid rerun target frame: %s", argv[1]);
            return;
        }
        bool useTurbo = true;
        std::uint32_t qid = 0U;
        std::int32_t biqSetId = tas::kBiqSetAuto;
        for (int i = 2; i < argc; ++i) {
            std::int32_t parsedSet = tas::kBiqSetAuto;
            if (StrIEq(argv[i], "--1x") || StrIEq(argv[i], "1x") || StrIEq(argv[i], "noff")) {
                useTurbo = false;
            } else if (StrIEq(argv[i], "turbo") || StrIEq(argv[i], "--turbo") || StrIEq(argv[i], "ff")) {
                useTurbo = true;
            } else if (ParseBiqSetArg(argv[i], parsedSet)) {
                biqSetId = parsedSet;
            } else {
                std::uint32_t parsed = 0U;
                if (ParseU32(argv[i], parsed) && parsed > 0U) qid = parsed;
            }
        }
        if (eng.RerunTo(targetFrame, useTurbo, qid, biqSetId)) {
            const char* modeLbl = useTurbo ? tas::FfModeName(eng.GetFfMode()) : "1x";
            if (qid > 0U) {
                ChatPrintfSafe(host, "[tas] In-memory Rerun queued -> auto-pause @ F%u (%s, Q%u)...",
                               targetFrame, modeLbl, qid);
            } else {
                ChatPrintfSafe(host, "[tas] In-memory Rerun queued -> auto-pause @ F%u (%s, tape quest)...",
                               targetFrame, modeLbl);
            }
            WarnIfHook0Stalled(host, eng, "rerun");
        }
        return;
    }

    if (StrIEq(sub, "takeover") || StrIEq(sub, "splice") || StrIEq(sub, "rw")) {
        bool startPaused = false;
        std::uint32_t slowFactor = 0U;
        for (int i = 1; i < argc; ++i) {
            if (StrIEq(argv[i], "paused") || StrIEq(argv[i], "pause") || StrIEq(argv[i], "-p")) {
                startPaused = true;
            } else {
                const char* s = argv[i];
                if ((s[0] == 's' || s[0] == 'S') && (s[1] == 'l' || s[1] == 'L') &&
                    (s[2] == 'o' || s[2] == 'O') && (s[3] == 'w' || s[3] == 'W')) {
                    s += 4;
                }
                std::uint32_t parsed = 0U;
                if (ParseU32(s, parsed) && parsed >= 1U && parsed <= 60U) {
                    slowFactor = parsed;
                } else {
                    ChatPrintfSafe(host, "[tas] Usage: $rng tas takeover [paused] [1..60|slowN]");
                    return;
                }
            }
        }
        if (eng.TakeOverRecord(startPaused, slowFactor)) {
            ChatPrintfSafe(host, "[tas] TakeOver & Record queued (%s%s)...",
                           startPaused ? "PAUSED [REC]" : "LIVE REC",
                           (slowFactor >= 1U) ? ", custom slow-mo" : "");
            WarnIfHook0Stalled(host, eng, "takeover");
        }
        return;
    }

    if (StrIEq(sub, "rewind") || StrIEq(sub, "rew")) {
        if (argc < 2 || StrIEq(argv[1], "status")) {
            tas::TasShmRewindInfo rw{};
            std::uint32_t rwFlags = 0U;
            eng.GetRewindShmInfo(rw, rwFlags);
            const tas::TasRewindConfig cfg = eng.GetRewindConfig();
            ChatPrintfSafe(
                host,
                "[tas] Rewind=%s (cfg=%s, diag=%s) | KFs=%u [F%u..F%u] | RAM=%u/%uMB | int=%uF | fail=%u%s%s",
                tas::RewindStatusName(static_cast<tas::TasRewindStatus>(rw.status)),
                cfg.enabled ? "ON" : "OFF",
                cfg.diagScan ? "ON" : "OFF",
                static_cast<unsigned>(rw.keyframeCount),
                (rw.ringOldestFrame == tas::kTasRewindSlotEmpty) ? 0U : rw.ringOldestFrame,
                (rw.ringNewestFrame == tas::kTasRewindSlotEmpty) ? 0U : rw.ringNewestFrame,
                static_cast<unsigned>(rw.usedMb),
                static_cast<unsigned>(rw.budgetMb),
                static_cast<unsigned>(rw.keyframeIntervalF),
                static_cast<unsigned>(rw.failCount),
                rw.lastFailLog[0] ? " lastFail=" : "",
                rw.lastFailLog[0] ? rw.lastFailLog : "");
            return;
        }
        if (StrIEq(argv[1], "clear")) {
            const bool clearSlots = (argc >= 3 && (StrIEq(argv[2], "all") || StrIEq(argv[2], "slots")));
            if (eng.ClearRewindRing(clearSlots)) {
                ChatPrintfSafe(host, "[tas] Rewind ring clear queued%s.", clearSlots ? " (+ savestate slots)" : "");
            } else {
                ChatPrintSafe(host, "[tas] Rewind clear failed: TAS engine not initialized.");
            }
            return;
        }
        if (StrIEq(argv[1], "on") || StrIEq(argv[1], "off")) {
            const std::uint8_t enVal = StrIEq(argv[1], "on") ? 1U : 0U;
            std::string err;
            if (eng.SetRewindConfig(0U, 0U, enVal, 0xFFU, &err)) {
                ChatPrintfSafe(host, "[tas] Rewind -> %s (saved to mhw_tas.ini).", enVal ? "ON" : "OFF");
            } else {
                ChatPrintfSafe(host, "[tas] Rewind config failed: %s", err.c_str());
            }
            return;
        }
        if (StrIEq(argv[1], "diag")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Rewind diag scan = %s (usage: $rng tas rewind diag on|off)",
                               eng.GetRewindConfig().diagScan ? "ON" : "OFF");
                return;
            }
            std::uint8_t dVal = 0xFFU;
            if (StrIEq(argv[2], "on") || StrIEq(argv[2], "1")) dVal = 1U;
            else if (StrIEq(argv[2], "off") || StrIEq(argv[2], "0")) dVal = 0U;
            if (dVal == 0xFFU) {
                ChatPrintSafe(host, "[tas] Usage: $rng tas rewind diag <on|off>");
                return;
            }
            std::string err;
            if (eng.SetRewindConfig(0U, 0U, 0xFFU, dVal, &err)) {
                ChatPrintfSafe(host, "[tas] Rewind diag scan -> %s (saved to mhw_tas.ini).", dVal ? "ON" : "OFF");
            } else {
                ChatPrintfSafe(host, "[tas] Rewind diag update failed: %s", err.c_str());
            }
            return;
        }
        if (StrIEq(argv[1], "budget")) {
            std::uint32_t mb = 0U;
            if (argc < 3 || !ParseU32(argv[2], mb) || mb < tas::kRewindMinBudgetMb || mb > tas::kRewindMaxBudgetMb) {
                ChatPrintfSafe(host, "[tas] Usage: $rng tas rewind budget <%u..%u> (MB)",
                               tas::kRewindMinBudgetMb, tas::kRewindMaxBudgetMb);
                return;
            }
            std::string err;
            if (eng.SetRewindConfig(mb, 0U, 0xFFU, 0xFFU, &err)) {
                ChatPrintfSafe(host, "[tas] Rewind RAM budget -> %u MB (saved to mhw_tas.ini).", mb);
            } else {
                ChatPrintfSafe(host, "[tas] Rewind budget update failed: %s", err.c_str());
            }
            return;
        }
        if (StrIEq(argv[1], "interval")) {
            std::uint32_t iv = 0U;
            if (argc < 3 || !ParseU32(argv[2], iv) || iv < tas::kRewindMinIntervalF || iv > tas::kRewindMaxIntervalF) {
                ChatPrintfSafe(host, "[tas] Usage: $rng tas rewind interval <%u..%u> (frames)",
                               static_cast<unsigned>(tas::kRewindMinIntervalF),
                               static_cast<unsigned>(tas::kRewindMaxIntervalF));
                return;
            }
            std::string err;
            if (eng.SetRewindConfig(0U, static_cast<std::uint16_t>(iv), 0xFFU, 0xFFU, &err)) {
                ChatPrintfSafe(host, "[tas] Rewind keyframe interval -> %uF (saved to mhw_tas.ini).", iv);
            } else {
                ChatPrintfSafe(host, "[tas] Rewind interval update failed: %s", err.c_str());
            }
            return;
        }

        // Rewind to absolute frame `<N>` or relative `<-N>` (e.g. `-60`)
        std::uint32_t targetFrame = 0U;
        if (argv[1][0] == '-' && argv[1][1] != '\0') {
            std::uint32_t delta = 0U;
            if (!ParseU32(argv[1] + 1, delta)) {
                ChatPrintfSafe(host, "[tas] Invalid relative rewind '%s'. Usage: $rng tas rewind <frame|-N|status|clear|budget|interval|on|off|diag>", argv[1]);
                return;
            }
            const std::uint32_t curF = eng.CurrentFrame();
            targetFrame = (curF > delta) ? (curF - delta) : 0U;
        } else if (!ParseU32(argv[1], targetFrame)) {
            ChatPrintfSafe(host, "[tas] Invalid rewind target '%s'. Usage: $rng tas rewind <frame|-N|status|clear|budget|interval|on|off|diag>", argv[1]);
            return;
        }

        bool spliceAfter = false;
        bool allowFallback = true;
        for (int i = 2; i < argc; ++i) {
            if (StrIEq(argv[i], "splice") || StrIEq(argv[i], "takeover") || StrIEq(argv[i], "rec")) {
                spliceAfter = true;
            } else if (StrIEq(argv[i], "nofallback") || StrIEq(argv[i], "--no-fallback") || StrIEq(argv[i], "strict")) {
                allowFallback = false;
            }
        }
        std::string msg;
        if (eng.RewindTo(targetFrame, spliceAfter, allowFallback, &msg)) {
            ChatPrintfSafe(host, "[tas] %s", msg.empty() ? "Rewind queued..." : msg.c_str());
            WarnIfHook0Stalled(host, eng, "rewind");
        } else {
            ChatPrintfSafe(host, "[tas] Rewind failed: %s", msg.empty() ? "rejected" : msg.c_str());
        }
        return;
    }

    if (StrIEq(sub, "state") || StrIEq(sub, "slot")) {
        if (argc < 2 || StrIEq(argv[1], "list") || StrIEq(argv[1], "status")) {
            tas::TasShmRewindInfo rw{};
            std::uint32_t rwFlags = 0U;
            eng.GetRewindShmInfo(rw, rwFlags);
            char line[256]{};
            int off = std::snprintf(line, sizeof(line), "[tas] Savestate Slots:");
            for (std::uint32_t i = 0U; i < tas::kTasRewindSlotCount && off > 0 && static_cast<std::size_t>(off) < sizeof(line); ++i) {
                int wrote = 0;
                if (rw.slotFrames[i] == tas::kTasRewindSlotEmpty) {
                    wrote = std::snprintf(line + off, sizeof(line) - static_cast<std::size_t>(off), " [%u]=empty", i);
                } else {
                    wrote = std::snprintf(line + off, sizeof(line) - static_cast<std::size_t>(off), " [%u]=F%u", i, rw.slotFrames[i]);
                }
                if (wrote <= 0) break;
                off += wrote;
            }
            ChatPrintSafe(host, line);
            return;
        }
        const bool isSave = StrIEq(argv[1], "save") || StrIEq(argv[1], "s");
        const bool isLoad = StrIEq(argv[1], "load") || StrIEq(argv[1], "l");
        if ((!isSave && !isLoad) || argc < 3) {
            ChatPrintSafe(host, "[tas] Usage: $rng tas state <save|load|list> <0..4> [label]");
            return;
        }
        std::uint32_t slotIdx = 0U;
        if (!ParseU32(argv[2], slotIdx) || slotIdx >= tas::kTasRewindSlotCount) {
            ChatPrintfSafe(host, "[tas] Invalid savestate slot '%s' (expected 0..%u).",
                           argv[2], static_cast<unsigned>(tas::kTasRewindSlotCount - 1U));
            return;
        }
        std::string msg;
        if (isSave) {
            const char* label = (argc >= 4) ? argv[3] : nullptr;
            if (eng.SaveStateSlot(slotIdx, label, &msg)) {
                ChatPrintfSafe(host, "[tas] %s", msg.empty() ? "Savestate queued..." : msg.c_str());
                WarnIfHook0Stalled(host, eng, "state");
            } else {
                ChatPrintfSafe(host, "[tas] SaveState failed: %s", msg.empty() ? "rejected" : msg.c_str());
            }
        } else {
            if (eng.LoadStateSlot(slotIdx, &msg)) {
                ChatPrintfSafe(host, "[tas] %s", msg.empty() ? "Loadstate queued..." : msg.c_str());
                WarnIfHook0Stalled(host, eng, "state");
            } else {
                ChatPrintfSafe(host, "[tas] LoadState failed: %s", msg.empty() ? "rejected" : msg.c_str());
            }
        }
        return;
    }


    if (!HandleMiscConfigCmd(host, eng, sub, argc, argv)) {
        ChatPrintfSafe(host, "[tas] Unknown subcommand '%s'. Type `$rng tas help`.", sub);
    }
}

} // namespace tas::cli
