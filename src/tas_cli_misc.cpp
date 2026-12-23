#include "tas_cli.h"

#include <cstdio>
#include <string>

namespace tas::cli {

bool HandleMiscConfigCmd(const MhwRngHostApi* host,
                         tas::TasEngine& eng,
                         const char* sub,
                         int argc,
                         const char* const* argv) {
    if (StrIEq(sub, "marker") || StrIEq(sub, "mk")) {
        if (argc < 2 || StrIEq(argv[1], "list") || StrIEq(argv[1], "ls")) {
            const auto mks = eng.GetMarkersSnapshot();
            if (mks.empty()) {
                ChatPrintSafe(host, "[tas] No markers in current tape.");
                return true;
            }
            ChatPrintfSafe(host, "[tas] Markers (%zu):", mks.size());
            for (const auto& m : mks) {
                ChatPrintfSafe(host, "  F%u : %s", m.frame, m.name.c_str());
            }
            return true;
        }
        if (StrIEq(argv[1], "add") || StrIEq(argv[1], "set")) {
            if (argc < 3) {
                ChatPrintSafe(host, "[tas] Usage: $rng tas marker add <name> [frame]");
                return true;
            }
            std::uint32_t f = eng.CurrentFrame();
            if (argc >= 4 && !ParseU32(argv[3], f)) {
                ChatPrintfSafe(host, "[tas] Invalid marker frame: %s", argv[3]);
                return true;
            }
            std::string err;
            if (eng.AddOrUpdateMarker(f, argv[2], &err)) {
                ChatPrintfSafe(host, "[tas] Marker '%s' set @ F%u.", argv[2], f);
            } else {
                ChatPrintfSafe(host, "[tas] Marker add failed: %s", err.c_str());
            }
            return true;
        }
        if (StrIEq(argv[1], "del") || StrIEq(argv[1], "rm")) {
            if (argc < 3) {
                ChatPrintSafe(host, "[tas] Usage: $rng tas marker del <name>");
                return true;
            }
            std::string err;
            if (eng.DeleteMarker(argv[2], &err)) {
                ChatPrintfSafe(host, "[tas] Marker '%s' removed.", argv[2]);
            } else {
                ChatPrintfSafe(host, "[tas] Marker del failed: %s", err.c_str());
            }
            return true;
        }
        ChatPrintSafe(host, "[tas] Usage: $rng tas marker [list|add <name> [frame]|del <name>]");
        return true;
    }

    if (StrIEq(sub, "restart")) {
        std::uint32_t qid = 0U;
        tas::PostRestartAction act = tas::PostRestartAction::Pause;
        std::int32_t biqSetId = tas::kBiqSetAuto;
        for (int i = 1; i < argc; ++i) {
            std::uint32_t parsed = 0U;
            std::int32_t parsedSet = tas::kBiqSetAuto;
            if (ParseBiqSetArg(argv[i], parsedSet)) {
                biqSetId = parsedSet;
            } else if (ParseU32(argv[i], parsed) && parsed > 0U) {
                qid = parsed;
            } else if (StrIEq(argv[i], "rec") || StrIEq(argv[i], "record")) {
                act = tas::PostRestartAction::Record;
            } else if (StrIEq(argv[i], "play")) {
                act = tas::PostRestartAction::Play;
            } else if (StrIEq(argv[i], "pause")) {
                act = tas::PostRestartAction::Pause;
            }
        }
        if (eng.RequestRestart(qid, act, biqSetId)) {
            ChatPrintfSafe(host, "[tas] Frame-0 Sync Barrier restart requested (Q%u, post=%s)...",
                           qid, tas::TasEngine::PostRestartActionName(act));
            if (host->Log) {
                host->Log(g_selfId, "[tas] CLI restart queued (Q%u, post=%s, ticks=%llu)",
                          qid, tas::TasEngine::PostRestartActionName(act),
                          static_cast<unsigned long long>(eng.GetMainTimingTicks()));
            }
            WarnIfHook0Stalled(host, eng, "restart");
        } else {
            ChatPrintSafe(host, "[tas] Restart failed: TAS engine not initialized.");
        }
        return true;
    }

    if (StrIEq(sub, "verify") || StrIEq(sub, "verify10")) {
        std::uint32_t     trials    = 10U;
        std::uint32_t     maxFrames = 0U;
        const char*       name      = nullptr;
        tas::VerifyFfMode ffMode    = tas::VerifyFfMode::Off;
        const bool isVerify10       = StrIEq(sub, "verify10");
        bool parsedTrials           = isVerify10;
        for (int i = 1; i < argc; ++i) {
            std::uint32_t v = 0U;
            if (StrIEq(argv[i], "--ff-all") || StrIEq(argv[i], "-ff-all") || StrIEq(argv[i], "--ffall")) {
                ffMode = tas::VerifyFfMode::All;
            } else if (StrIEq(argv[i], "--ff") || StrIEq(argv[i], "-ff")) {
                ffMode = tas::VerifyFfMode::Compare;
            } else if (StrIEq(argv[i], "--frames") || StrIEq(argv[i], "-frames") || StrIEq(argv[i], "-f")) {
                if (i + 1 >= argc || !ParseU32(argv[i + 1], v) || v == 0U || v > 1000000U) {
                    ChatPrintSafe(host, "[tas] verify --frames requires a positive frame count (1..1000000).");
                    return true;
                }
                maxFrames = v;
                ++i;
            } else if (!parsedTrials && ParseU32(argv[i], v)) {
                if (v < 2U || v > 100U) {
                    ChatPrintfSafe(host, "[tas] verify trial count must be 2..100 (got %u).", v);
                    return true;
                }
                trials = v;
                parsedTrials = true;
            } else if (argv[i][0] == '-') {
                ChatPrintfSafe(host, "[tas] Unknown verify flag '%s'. Usage: $rng tas %s [name] [--ff|--ff-all] [--frames K]",
                               argv[i], isVerify10 ? "verify10" : "verify [N]");
                return true;
            } else if (isVerify10 && ParseU32(argv[i], v)) {
                ChatPrintfSafe(host, "[tas] verify10 takes 10 trials automatically; unexpected number '%s' (pass tape name, or use $rng tas verify <N>).",
                               argv[i]);
                return true;
            } else if (!name) {
                name = argv[i];
            }
        }
        if (eng.StartVerify10(name, 0U, trials, ffMode, tas::kBiqSetAuto, maxFrames)) {
            if (maxFrames > 0U) {
                ChatPrintfSafe(host, "[tas] verify (%u trials, ff=%s, frames=%u) queued (tape='%s', Q=auto)...",
                               trials, tas::TasEngine::VerifyFfModeName(ffMode), maxFrames,
                               name ? name : "current");
            } else {
                ChatPrintfSafe(host, "[tas] verify (%u trials, ff=%s) queued (tape='%s', Q=auto)...",
                               trials, tas::TasEngine::VerifyFfModeName(ffMode),
                               name ? name : "current");
            }
            if (host->Log) {
                host->Log(g_selfId, "[tas] CLI verify queued (trials=%u, ff=%s, maxFrames=%u, tape='%s', Q=auto, ticks=%llu)",
                          trials, tas::TasEngine::VerifyFfModeName(ffMode), maxFrames,
                          name ? name : "current",
                          static_cast<unsigned long long>(eng.GetMainTimingTicks()));
            }
            WarnIfHook0Stalled(host, eng, sub);
        }
        return true;
    }

#if TAS_DEV_TOOLS
    if (StrIEq(sub, "prof") || StrIEq(sub, "profile") || StrIEq(sub, "profiler")) {
        const char* act = (argc >= 2) ? argv[1] : "status";
        if (StrIEq(act, "on") || StrIEq(act, "start") || StrIEq(act, "1")) {
            std::uint32_t periodUs = 500U;
            if (argc >= 3) {
                std::uint32_t v = 0U;
                if (!ParseU32(argv[2], v) || v < 100U || v > 20000U) {
                    ChatPrintfSafe(host, "[tas] Invalid sample period '%s' (expected 100..20000 us, default 500).", argv[2]);
                    return true;
                }
                periodUs = v;
            }
            std::string msg;
            const bool ok = eng.ProfStart(periodUs, &msg);
            ChatPrintfSafe(host, "[tas] prof: %s", msg.empty() ? (ok ? "ON" : "failed") : msg.c_str());
            if (ok) WarnIfHook0Stalled(host, eng, "prof");
        } else if (StrIEq(act, "off") || StrIEq(act, "stop") || StrIEq(act, "0")) {
            std::string path, brief;
            const bool ok = eng.ProfStop(&path, &brief);
            if (ok) {
                ChatPrintfSafe(host, "[tas] prof OFF -> %s | %s", path.c_str(), brief.c_str());
            } else {
                ChatPrintfSafe(host, "[tas] prof OFF (%s)", brief.empty() ? "no dump" : brief.c_str());
            }
        } else if (StrIEq(act, "dump")) {
            std::string path, brief;
            const bool ok = eng.ProfDump(&path, &brief);
            ChatPrintfSafe(host, "[tas] prof dump %s -> %s | %s", ok ? "OK" : "FAILED", path.c_str(), brief.c_str());
        } else if (StrIEq(act, "reset")) {
            eng.ProfReset();
            ChatPrintSafe(host, "[tas] prof: counters reset.");
        } else if (StrIEq(act, "classes") || StrIEq(act, "cls")) {
            std::uint32_t lineIdx = 15U;
            if (argc >= 3) {
                if (!ParseU32(argv[2], lineIdx) || lineIdx >= tas::prof::kMoveLineMax) {
                    ChatPrintfSafe(host, "[tas] Invalid MoveLine '%s' (expected 0..63).", argv[2]);
                    return true;
                }
            }
            std::string msg;
            const bool ok = eng.ProfCaptureLineClasses(lineIdx, &msg);
            ChatPrintfSafe(host, "[tas] prof classes: %s", msg.empty() ? (ok ? "armed" : "failed") : msg.c_str());
        } else if (StrIEq(act, "status")) {
            ChatPrintfSafe(host, "[tas] prof=%s (period %u us). Usage: $rng tas prof [on [period_us]|off|dump|reset|status|classes <line>] -> tas\\prof_last.txt + mhw_rng.log",
                           eng.IsProfEnabled() ? "ON" : "OFF", static_cast<unsigned>(eng.GetProfPeriodUs()));
        } else {
            ChatPrintSafe(host, "[tas] Usage: $rng tas prof [on [period_us]|off|dump|reset|status|classes <line>]");
        }
        return true;
    }

    if (StrIEq(sub, "probe")) {
        std::string report;
        eng.RunPhase0Probe(report);
        if (host->Log) host->Log(g_selfId, "[tas] Phase-0 Probe:\n%s", report.c_str());
        // Emit line-by-line to in-game console
        std::size_t pos = 0U;
        while (pos < report.size()) {
            const std::size_t nl = report.find('\n', pos);
            const std::string line = (nl == std::string::npos) ? report.substr(pos) : report.substr(pos, nl - pos);
            if (!line.empty()) ChatPrintSafe(host, line.c_str());
            if (nl == std::string::npos) break;
            pos = nl + 1U;
        }
        return true;
    }

#endif // TAS_DEV_TOOLS

    if (StrIEq(sub, "autorec") || StrIEq(sub, "auto_rec") || StrIEq(sub, "ar")) {
        if (argc < 2 || StrIEq(argv[1], "status")) {
            const tas::TasStatusSnapshot st = eng.GetStatusSnapshot();
            ChatPrintfSafe(host,
                           "[tas] AutoRec=%s | active=%s | max_resets=%u (solo only, saves to %s\\auto\\)%s%s",
                           st.autoRecEnabled ? "ON" : "OFF",
                           st.autoRecActive ? "YES" : "NO",
                           st.autoRecMaxResets,
                           eng.GetTasDirectory().c_str(),
                           st.lastAutoSavedTape.empty() ? "" : " | last=",
                           st.lastAutoSavedTape.empty() ? "" : st.lastAutoSavedTape.c_str());
            return true;
        }
        bool enable = false;
        if (StrIEq(argv[1], "on") || StrIEq(argv[1], "1") || StrIEq(argv[1], "true")) {
            enable = true;
        } else if (StrIEq(argv[1], "off") || StrIEq(argv[1], "0") || StrIEq(argv[1], "false")) {
            enable = false;
        } else {
            ChatPrintSafe(host, "[tas] Usage: $rng tas autorec [on|off|status]");
            return true;
        }
        std::string msg;
        if (eng.SetAutoRec(enable, &msg)) {
            ChatPrintfSafe(host, "[tas] %s", msg.empty() ? (enable ? "Auto-Record ON" : "Auto-Record OFF") : msg.c_str());
            WarnIfHook0Stalled(host, eng, "autorec");
        } else {
            ChatPrintfSafe(host, "[tas] AutoRec failed: %s", msg.empty() ? "TAS engine not initialized" : msg.c_str());
        }
        return true;
    }

    if (StrIEq(sub, "joinblock") || StrIEq(sub, "join_block") || StrIEq(sub, "blockjoin")) {
        if (argc < 2 || StrIEq(argv[1], "status")) {
            const std::uint8_t mask = eng.GetJoinBlockLockedMask();
            ChatPrintfSafe(host,
                           "[tas] JoinBlock=%s | locked: Quest=%s, HubLobby=%s (auto-locks hosted sessions during active solo TAS, restores exact original privacy on Idle/Stop)",
                           eng.GetJoinBlockEnabled() ? "ON" : "OFF",
                           (mask & 1U) ? "LOCKED" : "open",
                           (mask & 2U) ? "LOCKED" : "open");
            return true;
        }
        bool enable = true;
        if (StrIEq(argv[1], "on") || StrIEq(argv[1], "1") || StrIEq(argv[1], "true")) {
            enable = true;
        } else if (StrIEq(argv[1], "off") || StrIEq(argv[1], "0") || StrIEq(argv[1], "false")) {
            enable = false;
        } else {
            ChatPrintSafe(host, "[tas] Usage: $rng tas joinblock [on|off|status]");
            return true;
        }
        const bool saved = eng.SetJoinBlockEnabled(enable);
        ChatPrintfSafe(host, "[tas] JoinBlock = %s (%s).",
                       enable ? "ON" : "OFF", saved ? "saved to mhw_tas.ini" : "in-memory only");
        return true;
    }

    if (StrIEq(sub, "hub_warmup") || StrIEq(sub, "hubwarmup") || StrIEq(sub, "hub_warmup_quickreset")) {
        if (argc < 2 || StrIEq(argv[1], "status")) {
            ChatPrintfSafe(host,
                           "[tas] HubWarmupQuickReset=%s (1-time Hub warm-up entry -> homogeneous in-quest QuickReset for 0-ULP replay/verify)",
                           eng.GetHubWarmupQuickReset() ? "ON" : "OFF");
            return true;
        }
        bool enable = true;
        if (StrIEq(argv[1], "on") || StrIEq(argv[1], "1") || StrIEq(argv[1], "true")) {
            enable = true;
        } else if (StrIEq(argv[1], "off") || StrIEq(argv[1], "0") || StrIEq(argv[1], "false")) {
            enable = false;
        } else {
            ChatPrintSafe(host, "[tas] Usage: $rng tas hub_warmup [on|off|status]");
            return true;
        }
        const bool saved = eng.SetHubWarmupQuickReset(enable);
        ChatPrintfSafe(host, "[tas] Config hub_warmup_quickreset = %s (%s).",
                       enable ? "ON" : "OFF", saved ? "saved to mhw_tas.ini" : "in-memory only");
        return true;
    }

    if (StrIEq(sub, "ulp_tolerance") || StrIEq(sub, "ulptol") || StrIEq(sub, "play_ulp_tolerance")) {
        if (argc < 2 || StrIEq(argv[1], "status")) {
            ChatPrintfSafe(host,
                           "[tas] PlayUlpTolerance=%s (tolerates <=0.005cm sub-mm float ULP drift in Playing while keeping Verify 0-ULP strict)",
                           eng.GetPlayUlpTolerance() ? "ON" : "OFF");
            return true;
        }
        bool enable = true;
        if (StrIEq(argv[1], "on") || StrIEq(argv[1], "1") || StrIEq(argv[1], "true")) {
            enable = true;
        } else if (StrIEq(argv[1], "off") || StrIEq(argv[1], "0") || StrIEq(argv[1], "false")) {
            enable = false;
        } else {
            ChatPrintSafe(host, "[tas] Usage: $rng tas ulp_tolerance [on|off|status]");
            return true;
        }
        const bool saved = eng.SetPlayUlpTolerance(enable);
        ChatPrintfSafe(host, "[tas] Config play_ulp_tolerance = %s (%s).",
                       enable ? "ON" : "OFF", saved ? "saved to mhw_tas.ini" : "in-memory only");
        return true;
    }

    if (StrIEq(sub, "config") || StrIEq(sub, "cfg")) {
        if (argc < 2) {
            const tas::TasRewindConfig rwCfg = eng.GetRewindConfig();
            ChatPrintfSafe(host,
                           "[tas] Config: auto_skip_cg=%s(delay=%uT) | join_block=%s | hub_warmup=%s | ulp_tol=%s | auto_rec=%s(max=%u) | target_fps=%.2f | ff=%s/%ums | mt=%s/%uT | vfx=%s | rewind=%s(%uMB/%uF/diag=%s)",
                           eng.GetAutoSkipCg() ? "ON" : "OFF",
                           eng.GetAutoSkipCgDelayTicks(),
                           eng.GetJoinBlockEnabled() ? "ON" : "OFF",
                           eng.GetHubWarmupQuickReset() ? "ON" : "OFF",
                           eng.GetPlayUlpTolerance() ? "ON" : "OFF",
                           eng.GetAutoRecEnabled() ? "ON" : "OFF",
                           eng.GetAutoRecMaxResets(),
                           static_cast<double>(eng.GetTargetFps()),
                           tas::FfModeName(eng.GetFfMode()),
                           static_cast<unsigned>(eng.GetFfPreviewMs()),
                           tas::FfMtModeName(eng.GetFfMtMode()),
                           static_cast<unsigned>(eng.GetFfMtRequestedThreads()),
                           eng.GetFfMtVfxLinesEnabled() ? "ON" : "OFF",
                           rwCfg.enabled ? "ON" : "OFF",
                           static_cast<unsigned>(rwCfg.ramBudgetMb),
                           static_cast<unsigned>(rwCfg.keyframeIntervalF),
                           rwCfg.diagScan ? "ON" : "OFF");
            ChatPrintfSafe(host, "[tas] Config INI: %s\\mhw_tas.ini", eng.GetTasDirectory().c_str());
            return true;
        }
        if (StrIEq(argv[1], "auto_skip_cg") || StrIEq(argv[1], "autoskipcg") || StrIEq(argv[1], "skipcg")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Config auto_skip_cg = %s", eng.GetAutoSkipCg() ? "ON" : "OFF");
                return true;
            }
            bool val = true;
            if (StrIEq(argv[2], "on") || StrIEq(argv[2], "1") || StrIEq(argv[2], "true")) {
                val = true;
            } else if (StrIEq(argv[2], "off") || StrIEq(argv[2], "0") || StrIEq(argv[2], "false")) {
                val = false;
            } else {
                ChatPrintfSafe(host, "[tas] Invalid value '%s' for auto_skip_cg (expected on|off).", argv[2]);
                return true;
            }
            const bool saved = eng.SetAutoSkipCg(val);
            ChatPrintfSafe(host, "[tas] Config auto_skip_cg = %s (%s).",
                           val ? "ON" : "OFF", saved ? "saved to mhw_tas.ini" : "in-memory only");
            return true;
        }
        if (StrIEq(argv[1], "auto_skip_cg_delay") || StrIEq(argv[1], "cg_skip_delay") ||
            StrIEq(argv[1], "cg_skip_delay_ticks") || StrIEq(argv[1], "autoskipcg_delay") ||
            StrIEq(argv[1], "skipcg_delay")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Config auto_skip_cg_delay = %u ticks", eng.GetAutoSkipCgDelayTicks());
                return true;
            }
            std::uint32_t v = 0U;
            if (!ParseU32(argv[2], v) || v > tas::TasEngine::kMaxAutoSkipCgDelayTicks) {
                ChatPrintfSafe(host, "[tas] Invalid value '%s' for auto_skip_cg_delay (expected 0..%u).",
                               argv[2], tas::TasEngine::kMaxAutoSkipCgDelayTicks);
                return true;
            }
            const bool saved = eng.SetAutoSkipCgDelayTicks(v);
            ChatPrintfSafe(host, "[tas] Config auto_skip_cg_delay = %u ticks (%s).",
                           eng.GetAutoSkipCgDelayTicks(), saved ? "saved to mhw_tas.ini" : "in-memory only");
            return true;
        }
        if (StrIEq(argv[1], "join_block") || StrIEq(argv[1], "joinblock") || StrIEq(argv[1], "blockjoin")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Config join_block = %s", eng.GetJoinBlockEnabled() ? "ON" : "OFF");
                return true;
            }
            bool val = true;
            if (StrIEq(argv[2], "on") || StrIEq(argv[2], "1") || StrIEq(argv[2], "true")) {
                val = true;
            } else if (StrIEq(argv[2], "off") || StrIEq(argv[2], "0") || StrIEq(argv[2], "false")) {
                val = false;
            } else {
                ChatPrintfSafe(host, "[tas] Invalid value '%s' for join_block (expected on|off).", argv[2]);
                return true;
            }
            const bool saved = eng.SetJoinBlockEnabled(val);
            ChatPrintfSafe(host, "[tas] Config join_block = %s (%s).",
                           val ? "ON" : "OFF", saved ? "saved to mhw_tas.ini" : "in-memory only");
            return true;
        }
        if (StrIEq(argv[1], "auto_rec_max_resets") || StrIEq(argv[1], "autorec_max_resets")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Config auto_rec_max_resets = %u", eng.GetAutoRecMaxResets());
                return true;
            }
            std::uint32_t v = 0U;
            if (!ParseU32(argv[2], v) || v < tas::TasEngine::kMinAutoRecMaxResets || v > tas::TasEngine::kMaxAutoRecMaxResets) {
                ChatPrintfSafe(host, "[tas] Invalid value '%s' for auto_rec_max_resets (expected %u..%u).",
                               argv[2], tas::TasEngine::kMinAutoRecMaxResets, tas::TasEngine::kMaxAutoRecMaxResets);
                return true;
            }
            const bool saved = eng.SetAutoRecMaxResets(v);
            ChatPrintfSafe(host, "[tas] Config auto_rec_max_resets = %u (%s).",
                           eng.GetAutoRecMaxResets(), saved ? "saved to mhw_tas.ini" : "in-memory only");
            return true;
        }
        if (StrIEq(argv[1], "ff_mt_vfx_lines") || StrIEq(argv[1], "mt_vfx_lines") || StrIEq(argv[1], "ffmt_vfx")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Config ff_mt_vfx_lines = %s", eng.GetFfMtVfxLinesEnabled() ? "ON" : "OFF");
                return true;
            }
            bool val = false;
            if (StrIEq(argv[2], "on") || StrIEq(argv[2], "1") || StrIEq(argv[2], "true")) {
                val = true;
            } else if (StrIEq(argv[2], "off") || StrIEq(argv[2], "0") || StrIEq(argv[2], "false")) {
                val = false;
            } else {
                ChatPrintfSafe(host, "[tas] Invalid value '%s' for ff_mt_vfx_lines (expected on|off).", argv[2]);
                return true;
            }
            const bool saved = eng.SetFfMtVfxLinesEnabled(val);
            ChatPrintfSafe(host, "[tas] Config ff_mt_vfx_lines = %s (%s).",
                           val ? "ON" : "OFF", saved ? "saved to mhw_tas.ini" : "in-memory only");
            return true;
        }
        if (StrIEq(argv[1], "ff_mt_1x") || StrIEq(argv[1], "mt_1x") || StrIEq(argv[1], "ffmt_1x")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Config ff_mt_1x = %s", tas::FfMt1xModeName(eng.GetFfMt1xMode()));
                return true;
            }
            tas::TasFfMt1xMode parsed1x = tas::TasFfMt1xMode::Auto;
            if (!tas::ParseFfMt1xMode(argv[2], parsed1x, /*allowNumeric=*/true)) {
                ChatPrintfSafe(host, "[tas] Invalid value '%s' for ff_mt_1x (expected off|auto|on).", argv[2]);
                return true;
            }
            const bool ok = eng.SetFfMt1xMode(parsed1x);
            ChatPrintfSafe(host, "[tas] Config ff_mt_1x = %s (%s).",
                           tas::FfMt1xModeName(eng.GetFfMt1xMode()), ok ? "saved to mhw_tas.ini" : "failed");
            return true;
        }
        if (StrIEq(argv[1], "rewind_enabled")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Config rewind_enabled = %s", eng.GetRewindConfig().enabled ? "ON" : "OFF");
                return true;
            }
            std::uint8_t v = 0xFFU;
            if (StrIEq(argv[2], "on") || StrIEq(argv[2], "1") || StrIEq(argv[2], "true")) v = 1U;
            else if (StrIEq(argv[2], "off") || StrIEq(argv[2], "0") || StrIEq(argv[2], "false")) v = 0U;
            if (v == 0xFFU) {
                ChatPrintfSafe(host, "[tas] Invalid value '%s' for rewind_enabled (expected on|off).", argv[2]);
                return true;
            }
            const bool ok = eng.SetRewindConfig(0U, 0U, v, 0xFFU);
            ChatPrintfSafe(host, "[tas] Config rewind_enabled = %s (%s).", v ? "ON" : "OFF", ok ? "saved to mhw_tas.ini" : "failed");
            return true;
        }
        if (StrIEq(argv[1], "rewind_interval_f")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Config rewind_interval_f = %u", static_cast<unsigned>(eng.GetRewindConfig().keyframeIntervalF));
                return true;
            }
            std::uint32_t v = 0U;
            if (!ParseU32(argv[2], v) || v < tas::kRewindMinIntervalF || v > tas::kRewindMaxIntervalF) {
                ChatPrintfSafe(host, "[tas] Invalid value '%s' for rewind_interval_f (expected %u..%u).",
                               argv[2], static_cast<unsigned>(tas::kRewindMinIntervalF),
                               static_cast<unsigned>(tas::kRewindMaxIntervalF));
                return true;
            }
            const bool ok = eng.SetRewindConfig(0U, static_cast<std::uint16_t>(v), 0xFFU, 0xFFU);
            ChatPrintfSafe(host, "[tas] Config rewind_interval_f = %u (%s).", v, ok ? "saved to mhw_tas.ini" : "failed");
            return true;
        }
        if (StrIEq(argv[1], "rewind_budget_mb")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Config rewind_budget_mb = %u", static_cast<unsigned>(eng.GetRewindConfig().ramBudgetMb));
                return true;
            }
            std::uint32_t v = 0U;
            if (!ParseU32(argv[2], v) || v < tas::kRewindMinBudgetMb || v > tas::kRewindMaxBudgetMb) {
                ChatPrintfSafe(host, "[tas] Invalid value '%s' for rewind_budget_mb (expected %u..%u).",
                               argv[2], tas::kRewindMinBudgetMb, tas::kRewindMaxBudgetMb);
                return true;
            }
            const bool ok = eng.SetRewindConfig(v, 0U, 0xFFU, 0xFFU);
            ChatPrintfSafe(host, "[tas] Config rewind_budget_mb = %u (%s).", v, ok ? "saved to mhw_tas.ini" : "failed");
            return true;
        }
        if (StrIEq(argv[1], "rewind_diag_scan")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Config rewind_diag_scan = %s", eng.GetRewindConfig().diagScan ? "ON" : "OFF");
                return true;
            }
            std::uint8_t v = 0xFFU;
            if (StrIEq(argv[2], "on") || StrIEq(argv[2], "1") || StrIEq(argv[2], "true")) v = 1U;
            else if (StrIEq(argv[2], "off") || StrIEq(argv[2], "0") || StrIEq(argv[2], "false")) v = 0U;
            if (v == 0xFFU) {
                ChatPrintfSafe(host, "[tas] Invalid value '%s' for rewind_diag_scan (expected on|off).", argv[2]);
                return true;
            }
            const bool ok = eng.SetRewindConfig(0U, 0U, 0xFFU, v);
            ChatPrintfSafe(host, "[tas] Config rewind_diag_scan = %s (%s).", v ? "ON" : "OFF", ok ? "saved to mhw_tas.ini" : "failed");
            return true;
        }
        if (StrIEq(argv[1], "hub_warmup_quickreset") || StrIEq(argv[1], "hub_warmup") || StrIEq(argv[1], "hubwarmup")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Config hub_warmup_quickreset = %s", eng.GetHubWarmupQuickReset() ? "ON" : "OFF");
                return true;
            }
            bool val = true;
            if (StrIEq(argv[2], "on") || StrIEq(argv[2], "1") || StrIEq(argv[2], "true")) {
                val = true;
            } else if (StrIEq(argv[2], "off") || StrIEq(argv[2], "0") || StrIEq(argv[2], "false")) {
                val = false;
            } else {
                ChatPrintfSafe(host, "[tas] Invalid value '%s' for hub_warmup_quickreset (expected on|off).", argv[2]);
                return true;
            }
            const bool saved = eng.SetHubWarmupQuickReset(val);
            ChatPrintfSafe(host, "[tas] Config hub_warmup_quickreset = %s (%s).",
                           val ? "ON" : "OFF", saved ? "saved to mhw_tas.ini" : "in-memory only");
            return true;
        }
        if (StrIEq(argv[1], "play_ulp_tolerance") || StrIEq(argv[1], "ulp_tolerance") || StrIEq(argv[1], "ulptol")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Config play_ulp_tolerance = %s", eng.GetPlayUlpTolerance() ? "ON" : "OFF");
                return true;
            }
            bool val = true;
            if (StrIEq(argv[2], "on") || StrIEq(argv[2], "1") || StrIEq(argv[2], "true")) {
                val = true;
            } else if (StrIEq(argv[2], "off") || StrIEq(argv[2], "0") || StrIEq(argv[2], "false")) {
                val = false;
            } else {
                ChatPrintfSafe(host, "[tas] Invalid value '%s' for play_ulp_tolerance (expected on|off).", argv[2]);
                return true;
            }
            const bool saved = eng.SetPlayUlpTolerance(val);
            ChatPrintfSafe(host, "[tas] Config play_ulp_tolerance = %s (%s).",
                           val ? "ON" : "OFF", saved ? "saved to mhw_tas.ini" : "in-memory only");
            return true;
        }
        if (StrIEq(argv[1], "play_end_mode") || StrIEq(argv[1], "play_end") || StrIEq(argv[1], "on_play_end")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Config play_end_mode = %s (pause|end_quest|continue)",
                               tas::PlayEndModeName(eng.GetPlayEndMode()));
                return true;
            }
            tas::TasPlayEndMode parsedMode = tas::TasPlayEndMode::Pause;
            if (!tas::ParsePlayEndModeStr(argv[2], parsedMode)) {
                ChatPrintfSafe(host, "[tas] Invalid play_end_mode '%s' (expected pause|end_quest|continue).", argv[2]);
                return true;
            }
            const bool saved = eng.SetPlayEndMode(parsedMode);
            ChatPrintfSafe(host, "[tas] Config play_end_mode = %s (%s).",
                           tas::PlayEndModeName(parsedMode),
                           saved ? "saved to mhw_tas.ini" : "in-memory only");
            return true;
        }
        ChatPrintfSafe(host, "[tas] Unknown config key '%s'. Supported: auto_skip_cg, auto_skip_cg_delay, join_block, hub_warmup_quickreset, play_ulp_tolerance, play_end_mode, ff_mt_1x, ff_mt_vfx_lines, auto_rec_max_resets, rewind_enabled, rewind_interval_f, rewind_budget_mb, rewind_diag_scan", argv[1]);
        return true;
    }

    if (StrIEq(sub, "latch")) {
        HandleLatchCmd(host, argc, argv);
        return true;
    }

    if (StrIEq(sub, "sweetspot") || StrIEq(sub, "swsp")) {
        HandleSweetspotCmd(host, argc, argv);
        return true;
    }

    if (StrIEq(sub, "save")) {
        const char* name = (argc >= 2) ? argv[1] : nullptr;
        std::string path, err;
        if (eng.SaveTape(name, &path, &err)) {
            ChatPrintfSafe(host, "[tas] Save queued -> %s...", path.c_str());
            WarnIfHook0Stalled(host, eng, "save");
        } else {
            if (host->Log) host->Log(g_selfId, "[tas] Save failed: %s", err.c_str());
            ChatPrintfSafe(host, "[tas] Save failed: %s", err.c_str());
        }
        return true;
    }

    if (StrIEq(sub, "play_end") || StrIEq(sub, "playend") || StrIEq(sub, "on_play_end") || StrIEq(sub, "play_end_mode")) {
        if (argc < 2 || StrIEq(argv[1], "status")) {
            ChatPrintfSafe(host, "[tas] play_end_mode = %s (usage: $rng tas play_end <pause|end_quest|continue>)",
                           tas::PlayEndModeName(eng.GetPlayEndMode()));
            return true;
        }
        tas::TasPlayEndMode parsedMode = tas::TasPlayEndMode::Pause;
        if (!tas::ParsePlayEndModeStr(argv[1], parsedMode)) {
            ChatPrintfSafe(host, "[tas] Invalid play_end mode '%s' (expected pause|end_quest|continue).", argv[1]);
            return true;
        }
        const bool saved = eng.SetPlayEndMode(parsedMode);
        ChatPrintfSafe(host, "[tas] On Play End -> %s (%s).",
                       tas::PlayEndModeName(parsedMode),
                       saved ? "saved to mhw_tas.ini" : "in-memory only");
        return true;
    }

    if (StrIEq(sub, "rename") || StrIEq(sub, "ren") || StrIEq(sub, "mv")) {
        if (argc < 2) {
            ChatPrintSafe(host, "[tas] Usage: $rng tas rename <new_name>  OR  $rng tas rename <old_name> <new_name>");
            return true;
        }
        const char* oldArg = (argc >= 3) ? argv[1] : nullptr;
        const char* newArg = (argc >= 3) ? argv[2] : argv[1];
        std::string cleanNew, err;
        if (eng.RenameTape(oldArg, newArg, &cleanNew, &err)) {
            ChatPrintfSafe(host, "[tas] Rename queued -> '%s'...", cleanNew.c_str());
            WarnIfHook0Stalled(host, eng, "rename");
        } else {
            ChatPrintfSafe(host, "[tas] Rename failed: %s", err.c_str());
        }
        return true;
    }

    if (StrIEq(sub, "load")) {
        const char* name = (argc >= 2) ? argv[1] : nullptr;
        std::string path, err;
        if (eng.LoadTape(name, &path, &err)) {
            ChatPrintfSafe(host, "[tas] Load queued -> %s...", path.c_str());
            WarnIfHook0Stalled(host, eng, "load");
        } else {
            if (host->Log) host->Log(g_selfId, "[tas] Load failed: %s", err.c_str());
            ChatPrintfSafe(host, "[tas] Load failed: %s", err.c_str());
        }
        return true;
    }


    return false;
}

} // namespace tas::cli
