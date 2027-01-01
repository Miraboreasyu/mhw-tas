#include "tas_cli.h"

namespace tas::cli {

void __fastcall Complete_Tas(const char* /*subcmd*/,
                             int argc,
                             const char* const* argv,
                             const char* /*prefix*/,
                             MhwRngCompletionSinkFn addCand,
                             void* sinkCtx,
                             void*) {
    if (!addCand) return;
    if (argc <= 0) {
        static constexpr const char* kTop[] = {
            "status", "record", "autorec", "takeover", "stop", "abort", "play", "ff", "ffmode", "ffmt", "slow", "fps", "pause", "resume",
            "step", "stepuntil", "rerun", "rewind", "state", "marker", "restart", "verify", "verify10", "rebaseline",
#if TAS_DEV_TOOLS
            "sweetspot", "freecam", "joinblock", "hub_warmup", "ulp_tolerance", "play_end", "config", "probe", "latch", "save", "load", "rename", "prof", "help"
#else
            "sweetspot", "freecam", "joinblock", "hub_warmup", "ulp_tolerance", "play_end", "config", "latch", "save", "load", "rename", "help"
#endif
        };
        for (const char* c : kTop) addCand(c, sinkCtx);
        return;
    }

    if (argc == 1 && argv && argv[0]) {
#if TAS_DEV_TOOLS
        if (StrIEq(argv[0], "prof") || StrIEq(argv[0], "profile") || StrIEq(argv[0], "profiler")) {
            static constexpr const char* kProf[] = { "on", "off", "dump", "reset", "status", "classes" };
            for (const char* c : kProf) addCand(c, sinkCtx);
            return;
        }
#endif
        if (StrIEq(argv[0], "latch")) {
            static constexpr const char* kLatch[] = { "status", "clear", "btn", "hotbar", "stick", "cam" };
            for (const char* c : kLatch) addCand(c, sinkCtx);
        } else if (StrIEq(argv[0], "sweetspot") || StrIEq(argv[0], "swsp")) {
            static constexpr const char* kSwsp[] = { "status", "vanilla", "always", "never", "seq", "rate", "reset" };
            for (const char* c : kSwsp) addCand(c, sinkCtx);
        } else if (StrIEq(argv[0], "step")) {
            static constexpr const char* kSteps[] = { "1", "5", "10", "30", "60" };
            for (const char* c : kSteps) addCand(c, sinkCtx);
        } else if (StrIEq(argv[0], "stepuntil") || StrIEq(argv[0], "su")) {
            static constexpr const char* kConds[] = {
                "charge", "overcharge", "cancel", "plact", "idle",
                "hitstop", "hitstop_end", "emact", "flinch", "partbreak", "headbreak", "phase", "off"
            };
            for (const char* c : kConds) addCand(c, sinkCtx);
        } else if (StrIEq(argv[0], "marker") || StrIEq(argv[0], "mk")) {
            static constexpr const char* kMk[] = { "list", "add", "del" };
            for (const char* c : kMk) addCand(c, sinkCtx);
        } else if (StrIEq(argv[0], "takeover") || StrIEq(argv[0], "splice")) {
            static constexpr const char* kTo[] = { "paused", "1", "2", "4", "5" };
            for (const char* c : kTo) addCand(c, sinkCtx);
        } else if (StrIEq(argv[0], "slow")) {
            static constexpr const char* kSlow[] = { "1", "2", "4", "5", "10" };
            for (const char* c : kSlow) addCand(c, sinkCtx);
        } else if (StrIEq(argv[0], "fps")) {
            static constexpr const char* kFps[] = { "status", "30", "60", "90", "120", "144", "165", "180", "200", "240" };
            for (const char* c : kFps) addCand(c, sinkCtx);
        } else if (StrIEq(argv[0], "restart")) {
            static constexpr const char* kRst[] = { "pause", "rec", "play" };
            for (const char* c : kRst) addCand(c, sinkCtx);
        } else if (StrIEq(argv[0], "verify")) {
            static constexpr const char* kTrials[] = { "2", "3", "5", "10", "--ff", "--ff-all" };
            for (const char* c : kTrials) addCand(c, sinkCtx);
        } else if (StrIEq(argv[0], "verify10")) {
            addCand("--ff", sinkCtx);
            addCand("--ff-all", sinkCtx);
        } else if (StrIEq(argv[0], "ff") || StrIEq(argv[0], "turbo")) {
            addCand("-r", sinkCtx);
            addCand("off", sinkCtx);
        } else if (StrIEq(argv[0], "ffmode") || StrIEq(argv[0], "ff_mode") || StrIEq(argv[0], "turbomode")) {
            addCand("status", sinkCtx);
            addCand("skip", sinkCtx);
            addCand("render", sinkCtx);
        } else if (StrIEq(argv[0], "ffmt") || StrIEq(argv[0], "ff_mt") || StrIEq(argv[0], "mtff")) {
            static constexpr const char* kFfMt[] = { "status", "1x", "tier1a", "tier1b", "off", "vfx", "reset", "auto", "4", "8", "15" };
            for (const char* c : kFfMt) addCand(c, sinkCtx);
        } else if (StrIEq(argv[0], "autorec") || StrIEq(argv[0], "auto_rec") || StrIEq(argv[0], "ar") ||
                   StrIEq(argv[0], "joinblock") || StrIEq(argv[0], "join_block") || StrIEq(argv[0], "blockjoin") ||
                   StrIEq(argv[0], "hub_warmup") || StrIEq(argv[0], "hubwarmup") || StrIEq(argv[0], "hub_warmup_quickreset") ||
                   StrIEq(argv[0], "ulp_tolerance") || StrIEq(argv[0], "ulptol") || StrIEq(argv[0], "play_ulp_tolerance")) {
            addCand("on", sinkCtx);
            addCand("off", sinkCtx);
            addCand("status", sinkCtx);
        } else if (StrIEq(argv[0], "play_end") || StrIEq(argv[0], "playend") ||
                   StrIEq(argv[0], "on_play_end") || StrIEq(argv[0], "play_end_mode")) {
            static constexpr const char* kPe[] = { "status", "pause", "end_quest", "continue" };
            for (const char* c : kPe) addCand(c, sinkCtx);
        } else if (StrIEq(argv[0], "rewind") || StrIEq(argv[0], "rew")) {
            static constexpr const char* kRew[] = { "status", "-60", "-180", "clear", "budget", "interval", "on", "off", "diag" };
            for (const char* c : kRew) addCand(c, sinkCtx);
        } else if (StrIEq(argv[0], "state") || StrIEq(argv[0], "slot")) {
            static constexpr const char* kSt[] = { "list", "save", "load" };
            for (const char* c : kSt) addCand(c, sinkCtx);
        } else if (StrIEq(argv[0], "freecam") || StrIEq(argv[0], "fc") || StrIEq(argv[0], "free_cam")) {
            static constexpr const char* kFc[] = {
                "status", "on", "off", "toggle", "reset", "pause_only", "invert_y", "sens", "mouse", "stick", "zoom"
            };
            for (const char* c : kFc) addCand(c, sinkCtx);
        } else if (StrIEq(argv[0], "config") || StrIEq(argv[0], "cfg")) {
            addCand("auto_skip_cg", sinkCtx);
            addCand("auto_skip_cg_delay", sinkCtx);
            addCand("join_block", sinkCtx);
            addCand("hub_warmup_quickreset", sinkCtx);
            addCand("play_ulp_tolerance", sinkCtx);
            addCand("play_end_mode", sinkCtx);
            addCand("ff_mt_1x", sinkCtx);
            addCand("ff_mt_vfx_lines", sinkCtx);
            addCand("auto_rec_max_resets", sinkCtx);
            addCand("rewind_enabled", sinkCtx);
            addCand("rewind_interval_f", sinkCtx);
            addCand("rewind_budget_mb", sinkCtx);
            addCand("rewind_diag_scan", sinkCtx);
            addCand("freecam_enable", sinkCtx);
            addCand("freecam_pause_only", sinkCtx);
            addCand("freecam_invert_y", sinkCtx);
            addCand("freecam_mouse_sens", sinkCtx);
            addCand("freecam_stick_sens", sinkCtx);
            addCand("freecam_zoom_step", sinkCtx);
        } else if (StrIEq(argv[0], "record") || StrIEq(argv[0], "play")) {
            addCand("-r", sinkCtx);
        }
        return;
    }

    if (argc == 2 && argv && argv[0] && argv[1] &&
        (StrIEq(argv[0], "stepuntil") || StrIEq(argv[0], "su")) &&
        (StrIEq(argv[1], "cancel") || StrIEq(argv[1], "derive") || StrIEq(argv[1], "window"))) {
        static constexpr const char* kCancelFilters[] = {
            "any", "charge", "charge_buf", "tackle", "tackle_buf",
            "roll", "roll_buf", "slinger", "guard", "sheathe", "move", "yb"
        };
        for (const char* c : kCancelFilters) addCand(c, sinkCtx);
        return;
    }

    if (argc == 2 && argv && argv[0] && argv[1] &&
        (StrIEq(argv[0], "stepuntil") || StrIEq(argv[0], "su")) &&
        (StrIEq(argv[1], "flinch") || StrIEq(argv[1], "partflinch") ||
         StrIEq(argv[1], "partbreak") || StrIEq(argv[1], "break"))) {
        static constexpr const char* kParts[] = {
            "any", "p1", "p2", "p3", "p4", "p5", "p6", "p7", "p8"
        };
        for (const char* c : kParts) addCand(c, sinkCtx);
        return;
    }

    if (argc == 2 && argv && argv[0] && argv[1] &&
        (StrIEq(argv[0], "ffmode") || StrIEq(argv[0], "ff_mode") || StrIEq(argv[0], "turbomode")) &&
        (StrIEq(argv[1], "skip") || StrIEq(argv[1], "render"))) {
        static constexpr const char* kPreviewMs[] = { "50", "100", "200", "500" };
        for (const char* c : kPreviewMs) addCand(c, sinkCtx);
        return;
    }

    if (argc == 2 && argv && argv[0] && argv[1] &&
        (StrIEq(argv[0], "ffmt") || StrIEq(argv[0], "ff_mt") || StrIEq(argv[0], "mtff"))) {
        if (StrIEq(argv[1], "1x") || StrIEq(argv[1], "rt") || StrIEq(argv[1], "realtime")) {
            addCand("off", sinkCtx);
            addCand("auto", sinkCtx);
            addCand("on", sinkCtx);
            addCand("status", sinkCtx);
            return;
        }
        if (StrIEq(argv[1], "vfx") || StrIEq(argv[1], "vfx_lines") || StrIEq(argv[1], "vfxlines")) {
            addCand("on", sinkCtx);
            addCand("off", sinkCtx);
            addCand("status", sinkCtx);
            return;
        }
        if (StrIEq(argv[1], "tier1a") || StrIEq(argv[1], "tier1b") || StrIEq(argv[1], "on") || StrIEq(argv[1], "all")) {
            static constexpr const char* kThreads[] = { "auto", "2", "4", "8", "15" };
            for (const char* c : kThreads) addCand(c, sinkCtx);
            return;
        }
    }

    if (argc == 2 && argv && argv[0] && argv[1] &&
        (StrIEq(argv[0], "config") || StrIEq(argv[0], "cfg"))) {
        if (StrIEq(argv[1], "ff_mt_1x") || StrIEq(argv[1], "mt_1x") || StrIEq(argv[1], "ffmt_1x")) {
            addCand("off", sinkCtx);
            addCand("auto", sinkCtx);
            addCand("on", sinkCtx);
            return;
        }
        if (StrIEq(argv[1], "auto_skip_cg") || StrIEq(argv[1], "autoskipcg") || StrIEq(argv[1], "skipcg") ||
            StrIEq(argv[1], "join_block") || StrIEq(argv[1], "joinblock") || StrIEq(argv[1], "blockjoin") ||
            StrIEq(argv[1], "ff_mt_vfx_lines") || StrIEq(argv[1], "mt_vfx_lines") || StrIEq(argv[1], "ffmt_vfx") ||
            StrIEq(argv[1], "rewind_enabled") || StrIEq(argv[1], "rewind_diag_scan") ||
            StrIEq(argv[1], "freecam_enable") || StrIEq(argv[1], "freecam_pause_only") || StrIEq(argv[1], "freecam_invert_y")) {
            addCand("on", sinkCtx);
            addCand("off", sinkCtx);
            return;
        }
        if (StrIEq(argv[1], "auto_skip_cg_delay") || StrIEq(argv[1], "cg_skip_delay") ||
            StrIEq(argv[1], "cg_skip_delay_ticks") || StrIEq(argv[1], "autoskipcg_delay") ||
            StrIEq(argv[1], "skipcg_delay")) {
            static constexpr const char* kCgDelayEx[] = { "0", "20", "25", "30", "60" };
            for (const char* c : kCgDelayEx) addCand(c, sinkCtx);
            return;
        }
    }

    if (argc == 2 && argv && argv[0] && argv[1] &&
        (StrIEq(argv[0], "freecam") || StrIEq(argv[0], "fc") || StrIEq(argv[0], "free_cam")) &&
        (StrIEq(argv[1], "pause_only") || StrIEq(argv[1], "pauseonly") ||
         StrIEq(argv[1], "invert_y") || StrIEq(argv[1], "inverty"))) {
        addCand("on", sinkCtx);
        addCand("off", sinkCtx);
        addCand("toggle", sinkCtx);
        addCand("status", sinkCtx);
        return;
    }

    if (argc >= 2 && argv && argv[0] && (StrIEq(argv[0], "verify") || StrIEq(argv[0], "verify10"))) {
        addCand("--ff", sinkCtx);
        addCand("--ff-all", sinkCtx);
        addCand("--frames", sinkCtx);
        return;
    }

    if (argc == 2 && argv && argv[0] && argv[1] &&
        (StrIEq(argv[0], "sweetspot") || StrIEq(argv[0], "swsp"))) {
        if (StrIEq(argv[1], "seq")) {
            static constexpr const char* kSeqEx[] = { "10", "110", "1010" };
            for (const char* c : kSeqEx) addCand(c, sinkCtx);
        } else if (StrIEq(argv[1], "rate")) {
            static constexpr const char* kRateEx[] = { "0", "25", "50", "75", "100" };
            for (const char* c : kRateEx) addCand(c, sinkCtx);
        }
        return;
    }

    if (argc == 3 && argv && argv[0] && argv[1] &&
        (StrIEq(argv[0], "sweetspot") || StrIEq(argv[0], "swsp")) &&
        StrIEq(argv[1], "seq")) {
        addCand("loop", sinkCtx);
        addCand("hold", sinkCtx);
        addCand("vanilla", sinkCtx);
        return;
    }

    if (argc == 2 && argv && argv[0] && argv[1] && StrIEq(argv[0], "latch")) {
        if (StrIEq(argv[1], "hotbar") || StrIEq(argv[1], "kbm") || StrIEq(argv[1], "key")) {
            static constexpr const char* kKeys[] = {
                "F1", "F2", "F3", "F4", "K1", "K2", "K3", "K4", "K5", "K6", "K7", "K8", "NONE"
            };
            for (const char* c : kKeys) addCand(c, sinkCtx);
        } else if (StrIEq(argv[1], "btn") || StrIEq(argv[1], "pad")) {
            static constexpr const char* kBtns[] = {
                "Y", "B", "A", "X", "LB", "RB", "LT", "RT", "NONE"
            };
            for (const char* c : kBtns) addCand(c, sinkCtx);
        } else if (StrIEq(argv[1], "cam")) {
            addCand("off", sinkCtx);
        }
    } else if (argc == 3 && argv && argv[0] && argv[1] && StrIEq(argv[0], "latch") &&
               (StrIEq(argv[1], "btn") || StrIEq(argv[1], "pad") ||
                StrIEq(argv[1], "hotbar") || StrIEq(argv[1], "kbm") || StrIEq(argv[1], "key"))) {
        addCand("pulse", sinkCtx);
        addCand("hold", sinkCtx);
    }
}

} // namespace tas::cli
