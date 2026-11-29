// ============================================================================
//  MHW:I 15.23 Standalone MIRA v3.5 Plugin: Deterministic TAS Core (`rng_tas.dll`)
//  - Zero DirectX / Present / WndProc / WH_KEYBOARD / MtRandom / HitDispatch hooks
//  - Registers `$rng tas` subcommand + multi-level Tab completion
//  - Subscribes to `mhw.world.*` for Frame-0 Sync Barrier transitions
//  - Hot-reload safe: quiescence-drains all 7 hooks & releases Better-IN-Q session
// ============================================================================
#include "mhw_rng_api.h"
#include "mhw_world_api.h"
#include "tas_engine.h"

#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>

namespace {

const MhwRngHostApi* g_host       = nullptr;
MhwRngPluginId       g_selfId     = 0U;
MhwRngHookHandle     g_worldSub   = kMhwRngInvalidHandle;
MhwRngHookHandle     g_mainTickSub = kMhwRngInvalidHandle;

const MhwRngPluginDescriptor g_descriptor = {
    kMhwRngApiVersion,
    "tas",
    "MHW:I 15.23 Deterministic TAS Core",
    "0.1.0",
    "28-hook deterministic TAS core (Pad + full KBM/Mouse + F1-F4/1-8, GPU-safe Turbo Tier-2 Scene-Skip + Deterministic Scope-MT FF + Wwise Queue1 backpressure, Frame-0 sync, verify10, telemetry)"
};

bool StrIEq(const char* a, const char* b) noexcept {
    if (!a || !b) return false;
    while (*a && *b) {
        if (std::tolower(static_cast<unsigned char>(*a)) !=
            std::tolower(static_cast<unsigned char>(*b))) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

inline void ChatPrintSafe(const MhwRngHostApi* host, const char* msg) noexcept {
    if (host && host->ChatPrint && msg) {
        host->ChatPrint(msg);
    }
}

template <typename... Args>
inline void ChatPrintfSafe(const MhwRngHostApi* host, const char* fmt, Args&&... args) noexcept {
    if (host && host->ChatPrintf && fmt) {
        host->ChatPrintf(fmt, std::forward<Args>(args)...);
    }
}

bool ParseU32(const char* s, std::uint32_t& out) noexcept {
    if (!s || s[0] == '\0') return false;
    if (s[0] == '-' || s[0] == '+' || std::isspace(static_cast<unsigned char>(s[0]))) return false;
    int base = 10;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        if (s[2] == '\0') return false;
        base = 16;
    }
    errno = 0;
    char* end = nullptr;
    const unsigned long v = std::strtoul(s, &end, base);
    if (errno == ERANGE || !end || end == s || *end != '\0' || v > 0xFFFFFFFFUL) return false;
    out = static_cast<std::uint32_t>(v);
    return true;
}

bool ParseFloat(const char* s, float& out) noexcept {
    if (!s || s[0] == '\0') return false;
    if (std::isspace(static_cast<unsigned char>(s[0]))) return false;
    errno = 0;
    char* end = nullptr;
    const float v = std::strtof(s, &end);
    if (errno == ERANGE || !end || end == s || *end != '\0' || !std::isfinite(v)) return false;
    out = v;
    return true;
}

bool ParseBiqSetArg(const char* s, std::int32_t& outSetId) noexcept {
    if (!s) return false;
    const char* val = nullptr;
    if ((s[0] == 's' || s[0] == 'S') && (s[1] == 'e' || s[1] == 'E') &&
        (s[2] == 't' || s[2] == 'T') && s[3] == '=') {
        val = s + 4;
    } else if ((s[0] == '-' && s[1] == '-') &&
               (s[2] == 's' || s[2] == 'S') && (s[3] == 'e' || s[3] == 'E') &&
               (s[4] == 't' || s[4] == 'T') && s[5] == '=') {
        val = s + 6;
    } else {
        return false;
    }
    if (StrIEq(val, "auto")) {
        outSetId = tas::kBiqSetAuto;
        return true;
    }
    if (StrIEq(val, "off") || StrIEq(val, "none") || StrIEq(val, "-1") || StrIEq(val, "keep")) {
        outSetId = tas::kBiqSetSkip;
        return true;
    }
    std::uint32_t id = 0U;
    if (ParseU32(val, id) && id > 0U && id <= 0x7FFFFFFFU) {
        outSetId = static_cast<std::int32_t>(id);
        return true;
    }
    return false;
}

bool ParsePadButtonTokens(const char* spec, std::uint32_t& outMask) noexcept {
    outMask = 0U;
    if (!spec || spec[0] == '\0') return false;
    if (StrIEq(spec, "none") || StrIEq(spec, "0")) return true;

    struct Tok { const char* name; std::uint32_t bit; };
    static constexpr Tok kToks[] = {
        { "Y",     tas::kPadBitY },     { "TRI",   tas::kPadBitY },
        { "B",     tas::kPadBitB },     { "CIR",   tas::kPadBitB },
        { "A",     tas::kPadBitA },     { "CRO",   tas::kPadBitA },
        { "X",     tas::kPadBitX },     { "SQU",   tas::kPadBitX },
        { "LB",    tas::kPadBitLB },    { "L1",    tas::kPadBitLB },
        { "RB",    tas::kPadBitRB },    { "R1",    tas::kPadBitRB },
        { "LT",    tas::kPadBitLT },    { "L2",    tas::kPadBitLT },
        { "RT",    tas::kPadBitRT },    { "R2",    tas::kPadBitRT },
        { "L3",    tas::kPadBitL3 },    { "R3",    tas::kPadBitR3 },
        { "DU",    tas::kPadBitDU },    { "DR",    tas::kPadBitDR },
        { "DD",    tas::kPadBitDD },    { "DL",    tas::kPadBitDL },
        { "START", tas::kPadBitStart }, { "BACK",  tas::kPadBitBack }
    };

    const char* p = spec;
    while (*p) {
        while (*p == '+' || *p == ',' || *p == ' ') ++p;
        if (*p == '\0') break;
        const char* start = p;
        while (*p && *p != '+' && *p != ',' && *p != ' ') ++p;
        const std::size_t len = static_cast<std::size_t>(p - start);
        if (len == 0U || len >= 16U) return false;
        char tok[16]{};
        std::memcpy(tok, start, len);
        tok[len] = '\0';

        bool found = false;
        for (const auto& t : kToks) {
            if (StrIEq(tok, t.name)) {
                outMask |= t.bit;
                found = true;
                break;
            }
        }
        if (!found) {
            std::uint32_t hex = 0U;
            if (ParseU32(tok, hex)) {
                outMask |= hex;
                found = true;
            }
        }
        if (!found) return false;
    }
    return true;
}

bool ParseHotbarTokens(const char* spec, std::uint16_t& outMask) noexcept {
    outMask = 0U;
    if (!spec || spec[0] == '\0') return false;
    if (StrIEq(spec, "none") || StrIEq(spec, "0")) return true;

    struct Tok { const char* name; std::uint16_t bit; };
    static constexpr Tok kToks[] = {
        { "F1", tas::kHotbarBitF1 }, { "F2", tas::kHotbarBitF2 },
        { "F3", tas::kHotbarBitF3 }, { "F4", tas::kHotbarBitF4 },
        { "K1", tas::kHotbarBitK1 }, { "1",  tas::kHotbarBitK1 },
        { "K2", tas::kHotbarBitK2 }, { "2",  tas::kHotbarBitK2 },
        { "K3", tas::kHotbarBitK3 }, { "3",  tas::kHotbarBitK3 },
        { "K4", tas::kHotbarBitK4 }, { "4",  tas::kHotbarBitK4 },
        { "K5", tas::kHotbarBitK5 }, { "5",  tas::kHotbarBitK5 },
        { "K6", tas::kHotbarBitK6 }, { "6",  tas::kHotbarBitK6 },
        { "K7", tas::kHotbarBitK7 }, { "7",  tas::kHotbarBitK7 },
        { "K8", tas::kHotbarBitK8 }, { "8",  tas::kHotbarBitK8 }
    };

    const char* p = spec;
    while (*p) {
        while (*p == '+' || *p == ',' || *p == ' ') ++p;
        if (*p == '\0') break;
        const char* start = p;
        while (*p && *p != '+' && *p != ',' && *p != ' ') ++p;
        const std::size_t len = static_cast<std::size_t>(p - start);
        if (len == 0U || len >= 16U) return false;
        char tok[16]{};
        std::memcpy(tok, start, len);
        tok[len] = '\0';

        bool found = false;
        for (const auto& t : kToks) {
            if (StrIEq(tok, t.name)) {
                outMask = static_cast<std::uint16_t>(outMask | t.bit);
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    return true;
}

void PrintHelp(const MhwRngHostApi* host) {
    if (!host || !host->ChatPrint) return;
    const bool en = MhwRng_HostIsEnglish(host);
    if (en) {
        host->ChatPrint("[tas] Commands ($rng tas <cmd>):");
        host->ChatPrint("  status | probe | fps [30|60|90|120|144|165|240] | joinblock [on|off|status] | config [auto_skip_cg on|off | join_block on|off | auto_rec_max_resets N] | help");
        host->ChatPrint("  record [-r] [name] | autorec [on|off|status] | play [-r] [name] | takeover [slowN|paused] | stop | abort");
        host->ChatPrint("  pause | resume | step [N] | stepuntil <cond> [arg] [maxF] | ff [-r <name>] [frame|marker|off] | ffmode [render|skip] [preview_ms] | ffmt [off|tier1a|tier1b|status|reset] [threads] | slow <N>");
        host->ChatPrint("  restart [questId] [pause|rec|play] | rerun <frame> [1x|turbo] [questId] | verify [N] [name] [--ff|--ff-all] [--frames K] | rebaseline");
        host->ChatPrint("  marker [list|add <name> [frame]|del <name>]");
        host->ChatPrint("  latch status|clear | latch btn <Y+B> [pulse|hold]");
        host->ChatPrint("  latch hotbar <F1..F4|1..8|K1..K8> [pulse|hold]");
        host->ChatPrint("  latch stick <lx> <ly> [rx ry] [lt rt] | latch cam <p> <y>|off");
        host->ChatPrint("  sweetspot [status|vanilla|always|never|seq <pat> [loop|hold|vanilla]|rate <0..100>|reset]");
        host->ChatPrint("  save [name] | load [name]");
        host->ChatPrint("  prof [on [period_us]|off|dump|reset|status|classes <line>]  (phase profiler -> tas\\prof_last.txt)");
    } else {
        host->ChatPrint(u8"[tas] 指令列表 ($rng tas <指令>):");
        host->ChatPrint(u8"  status (状态) | probe (Phase0探测) | fps [30|60|90|120|144|165|240] | joinblock [on|off|status] (临时拒加) | config [auto_skip_cg on|off | join_block on|off | auto_rec_max_resets N] | help (帮助)");
        host->ChatPrint(u8"  record [-r] [名] | autorec [on|off|status] (自动录制) | play [-r] [名] | takeover [慢放N|paused] (接管续录) | stop (停止) | abort (放弃录制不覆盖)");
        host->ChatPrint(u8"  pause | resume | step [N] | stepuntil <条件> [参数] [最大帧] | ff [-r <录像名>] [目标帧|标记|off] | ffmode [render|skip] [预览ms] | ffmt [off|tier1a|tier1b|status|reset] [线程数] | slow <N>");
        host->ChatPrint(u8"  restart [任务ID] [pause|rec|play] | rerun <目标帧> [1x|turbo] [任务ID] | verify [次数] [名] [--ff|--ff-all] [--frames 帧数] | rebaseline (更新基准)");
        host->ChatPrint(u8"  marker [list|add <名> [帧]|del <名>]");
        host->ChatPrint(u8"  latch status|clear | latch btn <Y+B> [pulse|hold]");
        host->ChatPrint(u8"  latch hotbar <F1..F4|1..8|K1..K8> [pulse|hold]");
        host->ChatPrint(u8"  latch stick <lx> <ly> [rx ry] [lt rt] | latch cam <p> <y>|off");
        host->ChatPrint(u8"  sweetspot (刃中运) [status|vanilla|always|never|seq <序列> [loop|hold|vanilla]|rate <0..100>|reset]");
        host->ChatPrint(u8"  save [名] | load [名]");
        host->ChatPrint(u8"  prof [on [采样周期us]|off|dump|reset|status|classes <线>] (性能分段分析 -> tas\\prof_last.txt)");
    }
}

void PrintStatus(const MhwRngHostApi* host) {
    if (!host || !host->ChatPrintf) return;
    const tas::TasStatusSnapshot st = tas::TasEngine::Instance().GetStatusSnapshot();
    const bool en = MhwRng_HostIsEnglish(host);

    host->ChatPrintf(
        en ? "[tas] Mode=%s%s | Tape='%s' F=%u/%u (%.0fFPS, Sim=%.1fFPS, F0=%s) | FF=%s[%s/%ums%s,MT=%s/%uT%s](tgt=%s%u) | Slow=1/%u | Hooks=0x%06X(H0=%s,ticks=%llu,rech=%u) | thr=%s%u | RNG=%s"
           : u8"[tas] 模式=%s%s | 录像='%s' 帧=%u/%u (%.0fFPS, 实时=%.1fFPS, F0=%s) | 加速=%s[%s/%ums%s,MT=%s/%uT%s](目标=%s%u) | 慢放=1/%u | Hooks=0x%06X(H0=%s,ticks=%llu,rech=%u) | 线程=%s%u | RNG=%s",
        tas::TasEngine::ModeName(st.mode),
        st.paused ? " (PAUSED)" : "",
        st.tapeName.c_str(),
        st.curFrame, st.totalFrames,
        static_cast<double>(st.targetFps),
        static_cast<double>(st.liveSimFps),
        st.tapeF0Anchor.empty() ? "post_load" : st.tapeF0Anchor.c_str(),
        st.turboActive ? "ON" : "OFF",
        tas::FfModeName(st.ffMode),
        static_cast<unsigned>(st.ffPreviewMs),
        st.renderSkipActive ? "/SKIP" : "",
        tas::FfMtModeName(st.ffMtMode),
        static_cast<unsigned>(st.ffMtEffectiveThreads),
        st.ffMtTripwireTripped ? "/TRIP" : (st.ffMtActive ? "/ACT" : ""),
        st.hasFfTarget ? "F" : "none/",
        st.hasFfTarget ? st.ffTargetFrame : 0U,
        st.slowFactor,
        st.installedHookMask,
        tas::TasEngine::Hook0HealthName(st.hook0Health),
        static_cast<unsigned long long>(st.mainTimingTicks),
        st.hook0RechainCount,
        st.hasLiveThreadNum ? "" : "N/A/",
        st.liveThreadNum,
        st.hasRngMode ? tas::TasEngine::RngModeName(st.rngMode) : "N/A");

    if (st.hook0Health == tas::Hook0Health::Orphaned) {
        host->ChatPrintf(
            "[tas] WARNING: Hook #0 orphaned (live=%02X %02X %02X %02X %02X, ticks=%llu) — watchdog auto-rechain pending.",
            st.hook0LiveBytes[0], st.hook0LiveBytes[1], st.hook0LiveBytes[2],
            st.hook0LiveBytes[3], st.hook0LiveBytes[4],
            static_cast<unsigned long long>(st.mainTimingTicks));
    }

    char jbTag[32]{};
    if (!st.joinBlockEnabled) {
        std::snprintf(jbTag, sizeof(jbTag), "OFF");
    } else if (st.joinBlockLockedMask != 0U) {
        std::snprintf(jbTag, sizeof(jbTag), "ON(%s%s%s)",
                      (st.joinBlockLockedMask & 1U) ? "Q" : "",
                      (st.joinBlockLockedMask == 3U) ? "+" : "",
                      (st.joinBlockLockedMask & 2U) ? "H" : "");
    } else {
        std::snprintf(jbTag, sizeof(jbTag), "ON");
    }
    host->ChatPrintf(
        "[tas] BetterINQ=%s (stage=%u activeSet=%d applied=%d ready=%u en=%u link=%u load=%u rst=%d) | TapeSet=#%d '%s' (eq=%d item=%d food=%d) | AutoSkipCG=%s | JoinBlock=%s%s | FPs rec=%u ref=%u | Latch=%s(btn=0x%X/0x%X kbm=0x%03X/0x%03X)",
        st.biqConnected ? "OK" : tas::BetterInqClient::ResultName(st.biqLastErr),
        st.biqStatus.stage, st.biqStatus.activeSet, st.biqAppliedSetId,
        st.biqStatus.ready, st.biqStatus.enabled, st.biqStatus.characterLinked,
        st.biqStatus.loading, st.biqStatus.restartStage,
        st.tapeBiqSetId, st.tapeBiqSetName.empty() ? "-" : st.tapeBiqSetName.c_str(),
        st.tapeBiqEquip, st.tapeBiqItemStore, st.tapeBiqFoodId,
        st.autoSkipCg ? "ON" : "OFF",
        jbTag,
        st.autoVerifyArmed ? " | AutoVerify=ARMED" : "",
        st.recFingerprintCount, st.refFingerprintCount,
        st.latch.armed ? "ARMED" : "OFF",
        st.latch.holdPadButtons, st.latch.pulsePadButtons,
        st.latch.holdHotbar, st.latch.pulseHotbar);

    host->ChatPrintf(
        en ? "[tas] AutoRec=%s (active=%s, maxResets=%u%s%s) | Sweetspot=%s (mixed=%llu sweet=%llu normal=%llu)"
           : u8"[tas] 自动录制=%s (录制中=%s, 保留上限=%u%s%s) | 刃中运=%s (混合=%llu 刃中=%llu 普通=%llu)",
        st.autoRecEnabled ? "ON" : "OFF",
        st.autoRecActive ? "YES" : "NO",
        st.autoRecMaxResets,
        st.lastAutoSavedTape.empty() ? "" : ", last=",
        st.lastAutoSavedTape.empty() ? "" : st.lastAutoSavedTape.c_str(),
        st.sweetspotModeStr.empty() ? "vanilla" : st.sweetspotModeStr.c_str(),
        static_cast<unsigned long long>(st.sweetspotStats.mixedTieBreaks),
        static_cast<unsigned long long>(st.sweetspotStats.sweetWins),
        static_cast<unsigned long long>(st.sweetspotStats.normalWins));

    if (st.hasTelemetry && st.telemetry.hasQuestTimer) {
        const auto& t = st.telemetry;
        char mmss[24]{};
        tas::FormatQuestTimeMMSScc(t.questElapsedSec, mmss, sizeof(mmss));
        if (t.questIsUnlimited) {
            host->ChatPrintf(
                "[tas] QuestTimer: qTime=%s(%dF, accum=%.3f, unlimited%s)",
                mmss, t.questElapsedTicks, static_cast<double>(t.questTickAccum),
                t.questTimerStopped ? ", STOPPED" : "");
        } else {
            char remMmss[24]{};
            const double remSec = static_cast<double>(t.questRemainTicks > 0 ? t.questRemainTicks : 0) / 60.0;
            tas::FormatQuestTimeMMSScc(remSec, remMmss, sizeof(remMmss));
            host->ChatPrintf(
                "[tas] QuestTimer: qTime=%s(%dF/%dF, rem=%s, accum=%.3f%s)",
                mmss, t.questElapsedTicks, t.questTotalTicks, remMmss,
                static_cast<double>(t.questTickAccum),
                t.questTimerStopped ? ", STOPPED" : "");
        }
    }

    if (st.hasTelemetry && st.telemetry.hasPlayer) {
        const auto& t = st.telemetry;
        char frostTierBuf[8]{};
        if (t.frostcraftTier == 4) {
            std::snprintf(frostTierBuf, sizeof(frostTierBuf), "T-");
        } else {
            std::snprintf(frostTierBuf, sizeof(frostTierBuf), "T%d", t.frostcraftTier);
        }
        host->ChatPrintf(
            "[tas] GS: pos=(%.1f,%.1f,%.1f) act=%d:%d(%.2fs) chgLv=%d(%.2f/%.2f) hs=%.1fF(st=%d) cancel=0x%X/buf=0x%X frost=%.1f(%s) shp=%d",
            static_cast<double>(t.plPos[0]), static_cast<double>(t.plPos[1]), static_cast<double>(t.plPos[2]),
            t.plActSet, t.plActId, static_cast<double>(t.plActTime),
            t.gsChargeLevel, static_cast<double>(t.gsChargeTimer), static_cast<double>(t.gsOverchargeTime),
            static_cast<double>(t.hitstopRemainingFrames), t.hitstopState,
            t.cancelExecMask, t.cancelBufMask,
            static_cast<double>(t.frostcraftGauge), frostTierBuf, t.plSharpness);
        if (t.hasFatalis) {
            host->ChatPrintf(
                "[tas] Em013: HP=%.0f/%.0f P%d HeadBrk=%d(%.0f/%.0f) Flinch#%d(%.0f/%.0f) Parts=%u Brks=%u Tend=%s Act=%d(%.2fs) Dist=%.1f",
                static_cast<double>(t.emCurHp), static_cast<double>(t.emMaxHp), t.emPhase + 1,
                t.emHeadBreakCount, static_cast<double>(t.emHeadBreakCurHp), static_cast<double>(t.emHeadBreakMaxHp),
                t.emHeadFlinchCount, static_cast<double>(t.emHeadFlinchCurHp), static_cast<double>(t.emHeadFlinchMaxHp),
                static_cast<unsigned>(t.emPartFlinchCount), static_cast<unsigned>(t.emPartBreakCount),
                t.emHeadTenderized ? "YES" : "NO",
                t.emActId, static_cast<double>(t.emActTime),
                static_cast<double>(t.distToHead3D));
        } else if (t.hasMonster) {
            host->ChatPrintf(
                "[tas] Monster#%u: HP=%.0f/%.0f Parts=%u Brks=%u P1Flinch#%d(%.0f/%.0f) Act=%d(%.2fs) Dist=%.1f",
                t.emMonsterId,
                static_cast<double>(t.emCurHp), static_cast<double>(t.emMaxHp),
                static_cast<unsigned>(t.emPartFlinchCount), static_cast<unsigned>(t.emPartBreakCount),
                t.emHeadFlinchCount, static_cast<double>(t.emHeadFlinchCurHp), static_cast<double>(t.emHeadFlinchMaxHp),
                t.emActId, static_cast<double>(t.emActTime),
                static_cast<double>(t.distToHead3D));
        }
    }

    if (st.hasFirstDivergence) {
        host->ChatPrintf("[tas] First Desync: F%u [%s] %s",
                         st.firstDivergence.frame,
                         tas::DesyncCauseName(st.firstDivergence.cause),
                         st.firstDivergence.message);
    }
}

void HandleLatchCmd(const MhwRngHostApi* host, int argc, const char* const* argv) {
    auto& eng = tas::TasEngine::Instance();
    if (argc < 2 || StrIEq(argv[1], "status")) {
        const tas::TasLatchState l = eng.GetLatchState();
        ChatPrintfSafe(host, "[tas] Latch=%s | padHold=0x%04X padPulse=0x%04X | kbmHold=0x%03X kbmPulse=0x%03X | stick=%s(%.2f,%.2f) | cam=%s(%.3f,%.3f)",
                       l.armed ? "ARMED" : "OFF",
                       l.holdPadButtons, l.pulsePadButtons,
                       l.holdHotbar, l.pulseHotbar,
                       l.hasStick ? "ON" : "OFF", static_cast<double>(l.lx), static_cast<double>(l.ly),
                       l.hasCam ? "ON" : "OFF", static_cast<double>(l.camPitch), static_cast<double>(l.camYaw));
        return;
    }

    if (StrIEq(argv[1], "clear")) {
        eng.ClearLatch();
        ChatPrintSafe(host, "[tas] Input latch cleared.");
        return;
    }

    if (StrIEq(argv[1], "btn") || StrIEq(argv[1], "pad")) {
        if (argc < 3) {
            ChatPrintSafe(host, "[tas] Usage: $rng tas latch btn <Y+B|RB|LT|NONE> [pulse|hold]");
            return;
        }
        std::uint32_t mask = 0U;
        if (!ParsePadButtonTokens(argv[2], mask)) {
            ChatPrintfSafe(host, "[tas] Invalid pad button token(s): %s", argv[2]);
            return;
        }
        const bool isHold = (argc >= 4 && StrIEq(argv[3], "hold"));
        eng.SetLatchButtons(mask, !isHold);
        ChatPrintfSafe(host, "[tas] Latched pad %s = 0x%04X (%s)", isHold ? "HOLD" : "1F-PULSE", mask, argv[2]);
        return;
    }

    if (StrIEq(argv[1], "hotbar") || StrIEq(argv[1], "kbm") || StrIEq(argv[1], "key")) {
        if (argc < 3) {
            ChatPrintSafe(host, "[tas] Usage: $rng tas latch hotbar <F1..F4|1..8|K1..K8|NONE> [pulse|hold]");
            return;
        }
        std::uint16_t mask = 0U;
        if (!ParseHotbarTokens(argv[2], mask)) {
            ChatPrintfSafe(host, "[tas] Invalid hotbar token(s): %s (valid: F1..F4, 1..8, K1..K8, NONE)", argv[2]);
            return;
        }
        const bool isHold = (argc >= 4 && StrIEq(argv[3], "hold"));
        eng.SetLatchHotbar(mask, !isHold);
        ChatPrintfSafe(host, "[tas] Latched KBM hotbar %s = 0x%03X (%s)", isHold ? "HOLD" : "1F-PULSE", mask, argv[2]);
        return;
    }

    if (StrIEq(argv[1], "stick")) {
        if (argc < 4) {
            ChatPrintSafe(host, "[tas] Usage: $rng tas latch stick <lx> <ly> [rx ry] [lt rt]");
            return;
        }
        if (argc != 4 && argc != 6 && argc != 8) {
            ChatPrintSafe(host, "[tas] Usage: $rng tas latch stick <lx> <ly> [rx ry] [lt rt]");
            return;
        }
        float lx = 0.0f, ly = 0.0f, rx = 0.0f, ry = 0.0f, lt = 0.0f, rt = 0.0f;
        if (!ParseFloat(argv[2], lx) || !ParseFloat(argv[3], ly)) {
            ChatPrintSafe(host, "[tas] Invalid stick lx/ly floats.");
            return;
        }
        if (argc >= 6 && (!ParseFloat(argv[4], rx) || !ParseFloat(argv[5], ry))) {
            ChatPrintSafe(host, "[tas] Invalid stick rx/ry floats.");
            return;
        }
        if (argc >= 8 && (!ParseFloat(argv[6], lt) || !ParseFloat(argv[7], rt))) {
            ChatPrintSafe(host, "[tas] Invalid trigger lt/rt floats.");
            return;
        }
        eng.SetLatchStick(lx, ly, rx, ry, lt, rt);
        ChatPrintfSafe(host, "[tas] Latched stick L(%.2f,%.2f) R(%.2f,%.2f) T(%.2f,%.2f)",
                       static_cast<double>(lx), static_cast<double>(ly),
                       static_cast<double>(rx), static_cast<double>(ry),
                       static_cast<double>(lt), static_cast<double>(rt));
        return;
    }

    if (StrIEq(argv[1], "cam")) {
        if (argc >= 3 && (StrIEq(argv[2], "off") || StrIEq(argv[2], "clear"))) {
            eng.SetLatchCam(0.0f, 0.0f, false);
            ChatPrintSafe(host, "[tas] Camera latch disabled.");
            return;
        }
        if (argc < 4) {
            ChatPrintSafe(host, "[tas] Usage: $rng tas latch cam <pitch> <yaw> | off");
            return;
        }
        float p = 0.0f, y = 0.0f;
        if (!ParseFloat(argv[2], p) || !ParseFloat(argv[3], y)) {
            ChatPrintSafe(host, "[tas] Invalid camera pitch/yaw floats.");
            return;
        }
        eng.SetLatchCam(p, y, true);
        ChatPrintfSafe(host, "[tas] Latched camera CAM(%.4f, %.4f)", static_cast<double>(p), static_cast<double>(y));
        return;
    }

    ChatPrintSafe(host, "[tas] Unknown latch subcommand. Use: status | clear | btn | hotbar | stick | cam");
}

void HandleSweetspotCmd(const MhwRngHostApi* host, int argc, const char* const* argv) {
    auto& eng = tas::TasEngine::Instance();
    const bool en = MhwRng_HostIsEnglish(host);
    if (argc < 2 || StrIEq(argv[1], "status")) {
        std::string modeStr;
        tas::SweetspotStats st{};
        eng.GetSweetspotSnapshot(modeStr, st);
        ChatPrintfSafe(host,
                       en ? "[tas] Sweetspot=%s | mixed=%llu sweet=%llu normal=%llu cursor=%llu"
                          : u8"[tas] 刃中运=%s | 混合判定=%llu 刃中=%llu 普通=%llu 序列游标=%llu",
                       modeStr.empty() ? "vanilla" : modeStr.c_str(),
                       static_cast<unsigned long long>(st.mixedTieBreaks),
                       static_cast<unsigned long long>(st.sweetWins),
                       static_cast<unsigned long long>(st.normalWins),
                       static_cast<unsigned long long>(st.seqCursor));
        return;
    }

    if (StrIEq(argv[1], "reset")) {
        eng.ResetSweetspotStats();
        ChatPrintSafe(host, en ? "[tas] Sweetspot cursor & stats reset."
                               : u8"[tas] 刃中运序列游标与统计已重置。");
        return;
    }

    std::string spec;
    for (int i = 1; i < argc; ++i) {
        if (!argv[i]) continue;
        if (!spec.empty()) spec.push_back(' ');
        spec += argv[i];
    }

    std::string applied, err;
    if (eng.SetSweetspotMode(spec.c_str(), &applied, &err)) {
        ChatPrintfSafe(host,
                       en ? "[tas] Sweetspot mode -> %s"
                          : u8"[tas] 刃中运模式已设为 -> %s",
                       applied.c_str());
    } else {
        ChatPrintfSafe(host,
                       en ? "[tas] Sweetspot error: %s | Usage: $rng tas sweetspot [status|vanilla|always|never|seq <pat> [loop|hold|vanilla]|rate <0..100>|reset]"
                          : u8"[tas] 刃中运参数错误: %s | 用法: $rng tas sweetspot [status|vanilla|always|never|seq <序列> [loop|hold|vanilla]|rate <0..100>|reset]",
                       err.empty() ? "invalid arguments" : err.c_str());
    }
}

void __fastcall OnWorldEvent(const MhwRngCustomEvent* ev, void*) {
    tas::TasEngine::Instance().OnWorldEvent(ev);
}

void __fastcall OnHostMainThreadTick(std::uint64_t tickSeq, void*) {
    tas::TasEngine::Instance().OnHostMainThreadTick(tickSeq);
}

void WarnIfHook0Stalled(const MhwRngHostApi* host, tas::TasEngine& eng, const char* cmdName) {
    if (!host) return;
    std::uint8_t live[8]{};
    bool hasLive = false;
    const tas::Hook0Health health = eng.GetHook0Health(live, &hasLive);
    const std::uint64_t ticks = eng.GetMainTimingTicks();
    if (ticks == 0ULL || health == tas::Hook0Health::Orphaned || health == tas::Hook0Health::NotInstalled) {
        if (host->ChatPrintf) {
            host->ChatPrintf(
                "[tas] WARNING (%s): Hook #0 ticks=%llu health=%s (live=%02X %02X %02X %02X %02X) — watchdog auto-rechain active; run '$rng tas probe' if stalled.",
                cmdName ? cmdName : "cmd",
                static_cast<unsigned long long>(ticks),
                tas::TasEngine::Hook0HealthName(health),
                live[0], live[1], live[2], live[3], live[4]);
        }
        if (host->Log) {
            host->Log(g_selfId,
                      "[tas] WARNING (%s): Hook #0 ticks=%llu health=%s (live=%02X %02X %02X %02X %02X)",
                      cmdName ? cmdName : "cmd",
                      static_cast<unsigned long long>(ticks),
                      tas::TasEngine::Hook0HealthName(health),
                      live[0], live[1], live[2], live[3], live[4]);
        }
    }
}

void __fastcall Cmd_Tas(int argc, const char* const* argv, const char* /*rawArgStr*/, void*) {
    const MhwRngHostApi* host = g_host;
    if (!host) return;
    auto& eng = tas::TasEngine::Instance();

    if (argc <= 0 || !argv || !argv[0] || StrIEq(argv[0], "status")) {
        PrintStatus(host);
        return;
    }

    const char* sub = argv[0];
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
            } else if (!name) {
                name = argv[i];
            }
        }
        if (eng.StartRecord(name, viaRestart, tas::addr::kQuestIdFatalis, biqSetId)) {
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
                    ChatPrintfSafe(host, "[tas] Turbo Tier-1 playback queued after Frame-0 restart (tape='%s', target=%s)...",
                                   tapeArg ? tapeArg : "current", targetMarker);
                } else if (hasTarget) {
                    ChatPrintfSafe(host, "[tas] Turbo Tier-1 playback queued after Frame-0 restart (tape='%s', target=F%u)...",
                                   tapeArg ? tapeArg : "current", targetFrame);
                } else {
                    ChatPrintfSafe(host, "[tas] Turbo Tier-1 playback queued after Frame-0 restart (tape='%s', full tape)...",
                                   tapeArg ? tapeArg : "current");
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
                        ChatPrintfSafe(host, "[tas] Turbo Tier-1 FF -> auto-pause at exact Frame %u.", target);
                    } else {
                        ChatPrintSafe(host, "[tas] Turbo Tier-1 FF enabled (full tape).");
                    }
                    WarnIfHook0Stalled(host, eng, "ff");
                }
            } else {
                if (eng.SetFastForwardMarker(pos[0])) {
                    ChatPrintfSafe(host, "[tas] Turbo Tier-1 FF -> auto-pause at marker '%s'.", pos[0]);
                    WarnIfHook0Stalled(host, eng, "ff");
                }
            }
        } else {
            if (eng.SetFastForward(false, 0xFFFFFFFFU)) {
                ChatPrintSafe(host, "[tas] Toggled Turbo Tier-1 fast-forward.");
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
            ChatPrintfSafe(
                host,
                "[tas] FF-MT=%s | active=%s | vfxLines=%s | fastBypass=%s | threads=req:%s/eff:%u/maxEffThreads:%u | liveWorkers=%u | gateBlockedReason=%s(turbo=%s) | PatchP1=%s",
                tas::FfMtModeName(ms.configMode),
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
                "[tas] FF-MT scopeHits[Render=%llu,UmbraSh=%llu,UmbraCam=%llu,Scene=%llu,SpeedTree=%llu,UnitV50=%llu,InstV50=%llu,MoveL15=%llu,MoveL10=%llu,MoveL19=%llu,MoveL34=%llu] | l15Split[mt=%llu,ser=%llu] l10Split[mt=%llu,ser=%llu] l19Split[mt=%llu,ser=%llu] l34Split[mt=%llu,ser=%llu] | skipHits[shadowCull=%llu,drawModel=%llu,netMove=%llu,matCb=%llu,effDraw=%llu,instDraw=%llu] | tripwire=%s(rva=+0x%08X,hits=%llu,snowExempt=%llu,vfxExempt=%llu)",
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeRenderMove]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeUmbraShadow]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeUmbraCamera]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeSceneMove]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeSpeedTree]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeUnitMoveAfter]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeInstancingV50]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeMoveLine15]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeMoveLine10]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeMoveLine19]),
                static_cast<unsigned long long>(ms.scopeEntries[tas::kFfMtScopeMoveLine34]),
                static_cast<unsigned long long>(ms.l15MtUnits),
                static_cast<unsigned long long>(ms.l15SerialUnits),
                static_cast<unsigned long long>(ms.l10MtUnits),
                static_cast<unsigned long long>(ms.l10SerialUnits),
                static_cast<unsigned long long>(ms.l19MtUnits),
                static_cast<unsigned long long>(ms.l19SerialUnits),
                static_cast<unsigned long long>(ms.l34MtUnits),
                static_cast<unsigned long long>(ms.l34SerialUnits),
                static_cast<unsigned long long>(eng.GetShadowCullSkippedCount()),
                static_cast<unsigned long long>(eng.GetDrawModelSkippedCount()),
                static_cast<unsigned long long>(eng.GetNetworkMoveSkippedCount()),
                static_cast<unsigned long long>(eng.GetMatCbSkippedCount()),
                static_cast<unsigned long long>(eng.GetEffDrawSkippedCount()),
                static_cast<unsigned long long>(eng.GetInstDrawSkippedCount()),
                ms.tripwireTripped ? "TRIPPED" : "ARMED",
                ms.tripwireRva,
                static_cast<unsigned long long>(ms.tripwireHits),
                static_cast<unsigned long long>(ms.exemptSnowHits),
                static_cast<unsigned long long>(ms.exemptVfxHits));
            if (ms.tripDiag.valid) {
                const std::string diagStr = eng.FormatFfMtTripDiag(ms.tripDiag, true);
                ChatPrintfSafe(host, "[tas] FF-MT tripDiag: %s", diagStr.c_str());
            }
            return;
        }
        if (StrIEq(argv[1], "vfx") || StrIEq(argv[1], "vfx_lines") || StrIEq(argv[1], "vfxlines")) {
            if (argc < 3 || StrIEq(argv[2], "status")) {
                ChatPrintfSafe(host, "[tas] FF-MT opt-in VFX lines (L19/L34 uMhEffect/uBindMhEffect) = %s (requires TAKEOVER).",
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
        if (tas::ParseFfMtMode(argv[1], parsedMode)) {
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
                ChatPrintfSafe(host, "[tas] Invalid ffmt arg '%s' (usage: $rng tas ffmt [off|tier1a|tier1b|on|all|status|reset] [auto|2..15]).", argv[1]);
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
            ChatPrintfSafe(host, "[tas] Slow-Mo exact-60Hz cadence set to 1/%u (%.2fx).", n, 1.0 / static_cast<double>(n));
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
            if (qid > 0U) {
                ChatPrintfSafe(host, "[tas] In-memory Rerun queued -> auto-pause @ F%u (%s, Q%u)...",
                               targetFrame, useTurbo ? "Turbo Tier-1" : "1x", qid);
            } else {
                ChatPrintfSafe(host, "[tas] In-memory Rerun queued -> auto-pause @ F%u (%s, tape quest)...",
                               targetFrame, useTurbo ? "Turbo Tier-1" : "1x");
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

    if (StrIEq(sub, "marker") || StrIEq(sub, "mk")) {
        if (argc < 2 || StrIEq(argv[1], "list") || StrIEq(argv[1], "ls")) {
            const auto mks = eng.GetMarkersSnapshot();
            if (mks.empty()) {
                ChatPrintSafe(host, "[tas] No markers in current tape.");
                return;
            }
            ChatPrintfSafe(host, "[tas] Markers (%zu):", mks.size());
            for (const auto& m : mks) {
                ChatPrintfSafe(host, "  F%u : %s", m.frame, m.name.c_str());
            }
            return;
        }
        if (StrIEq(argv[1], "add") || StrIEq(argv[1], "set")) {
            if (argc < 3) {
                ChatPrintSafe(host, "[tas] Usage: $rng tas marker add <name> [frame]");
                return;
            }
            std::uint32_t f = eng.CurrentFrame();
            if (argc >= 4 && !ParseU32(argv[3], f)) {
                ChatPrintfSafe(host, "[tas] Invalid marker frame: %s", argv[3]);
                return;
            }
            std::string err;
            if (eng.AddOrUpdateMarker(f, argv[2], &err)) {
                ChatPrintfSafe(host, "[tas] Marker '%s' set @ F%u.", argv[2], f);
            } else {
                ChatPrintfSafe(host, "[tas] Marker add failed: %s", err.c_str());
            }
            return;
        }
        if (StrIEq(argv[1], "del") || StrIEq(argv[1], "rm")) {
            if (argc < 3) {
                ChatPrintSafe(host, "[tas] Usage: $rng tas marker del <name>");
                return;
            }
            std::string err;
            if (eng.DeleteMarker(argv[2], &err)) {
                ChatPrintfSafe(host, "[tas] Marker '%s' removed.", argv[2]);
            } else {
                ChatPrintfSafe(host, "[tas] Marker del failed: %s", err.c_str());
            }
            return;
        }
        ChatPrintSafe(host, "[tas] Usage: $rng tas marker [list|add <name> [frame]|del <name>]");
        return;
    }

    if (StrIEq(sub, "restart")) {
        std::uint32_t qid = tas::addr::kQuestIdFatalis;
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
        return;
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
                    return;
                }
                maxFrames = v;
                ++i;
            } else if (!parsedTrials && ParseU32(argv[i], v)) {
                if (v < 2U || v > 100U) {
                    ChatPrintfSafe(host, "[tas] verify trial count must be 2..100 (got %u).", v);
                    return;
                }
                trials = v;
                parsedTrials = true;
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
        return;
    }

    if (StrIEq(sub, "prof") || StrIEq(sub, "profile") || StrIEq(sub, "profiler")) {
        const char* act = (argc >= 2) ? argv[1] : "status";
        if (StrIEq(act, "on") || StrIEq(act, "start") || StrIEq(act, "1")) {
            std::uint32_t periodUs = 500U;
            if (argc >= 3) {
                std::uint32_t v = 0U;
                if (!ParseU32(argv[2], v) || v < 100U || v > 20000U) {
                    ChatPrintfSafe(host, "[tas] Invalid sample period '%s' (expected 100..20000 us, default 500).", argv[2]);
                    return;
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
                    return;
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
        return;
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
        return;
    }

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
            return;
        }
        bool enable = false;
        if (StrIEq(argv[1], "on") || StrIEq(argv[1], "1") || StrIEq(argv[1], "true")) {
            enable = true;
        } else if (StrIEq(argv[1], "off") || StrIEq(argv[1], "0") || StrIEq(argv[1], "false")) {
            enable = false;
        } else {
            ChatPrintSafe(host, "[tas] Usage: $rng tas autorec [on|off|status]");
            return;
        }
        std::string msg;
        if (eng.SetAutoRec(enable, &msg)) {
            ChatPrintfSafe(host, "[tas] %s", msg.empty() ? (enable ? "Auto-Record ON" : "Auto-Record OFF") : msg.c_str());
            WarnIfHook0Stalled(host, eng, "autorec");
        } else {
            ChatPrintfSafe(host, "[tas] AutoRec failed: %s", msg.empty() ? "TAS engine not initialized" : msg.c_str());
        }
        return;
    }

    if (StrIEq(sub, "joinblock") || StrIEq(sub, "join_block") || StrIEq(sub, "blockjoin")) {
        if (argc < 2 || StrIEq(argv[1], "status")) {
            const std::uint8_t mask = eng.GetJoinBlockLockedMask();
            ChatPrintfSafe(host,
                           "[tas] JoinBlock=%s | locked: Quest=%s, HubLobby=%s (auto-locks hosted sessions during active solo TAS, restores exact original privacy on Idle/Stop)",
                           eng.GetJoinBlockEnabled() ? "ON" : "OFF",
                           (mask & 1U) ? "LOCKED" : "open",
                           (mask & 2U) ? "LOCKED" : "open");
            return;
        }
        bool enable = true;
        if (StrIEq(argv[1], "on") || StrIEq(argv[1], "1") || StrIEq(argv[1], "true")) {
            enable = true;
        } else if (StrIEq(argv[1], "off") || StrIEq(argv[1], "0") || StrIEq(argv[1], "false")) {
            enable = false;
        } else {
            ChatPrintSafe(host, "[tas] Usage: $rng tas joinblock [on|off|status]");
            return;
        }
        const bool saved = eng.SetJoinBlockEnabled(enable);
        ChatPrintfSafe(host, "[tas] JoinBlock = %s (%s).",
                       enable ? "ON" : "OFF", saved ? "saved to mhw_tas.ini" : "in-memory only");
        return;
    }

    if (StrIEq(sub, "config") || StrIEq(sub, "cfg")) {
        if (argc < 2) {
            ChatPrintfSafe(host, "[tas] Config: auto_skip_cg=%s | join_block=%s | auto_rec=%s | auto_rec_max_resets=%u | target_fps=%.2f | ff_mode=%s | ff_preview_ms=%u | ff_mt_mode=%s | ff_mt_threads=%u | ff_mt_vfx_lines=%s (%s\\mhw_tas.ini)",
                           eng.GetAutoSkipCg() ? "ON" : "OFF",
                           eng.GetJoinBlockEnabled() ? "ON" : "OFF",
                           eng.GetAutoRecEnabled() ? "ON" : "OFF",
                           eng.GetAutoRecMaxResets(),
                           static_cast<double>(eng.GetTargetFps()),
                           tas::FfModeName(eng.GetFfMode()),
                           static_cast<unsigned>(eng.GetFfPreviewMs()),
                           tas::FfMtModeName(eng.GetFfMtMode()),
                           static_cast<unsigned>(eng.GetFfMtRequestedThreads()),
                           eng.GetFfMtVfxLinesEnabled() ? "ON" : "OFF",
                           eng.GetTasDirectory().c_str());
            return;
        }
        if (StrIEq(argv[1], "auto_skip_cg") || StrIEq(argv[1], "autoskipcg") || StrIEq(argv[1], "skipcg")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Config auto_skip_cg = %s", eng.GetAutoSkipCg() ? "ON" : "OFF");
                return;
            }
            bool val = true;
            if (StrIEq(argv[2], "on") || StrIEq(argv[2], "1") || StrIEq(argv[2], "true")) {
                val = true;
            } else if (StrIEq(argv[2], "off") || StrIEq(argv[2], "0") || StrIEq(argv[2], "false")) {
                val = false;
            } else {
                ChatPrintfSafe(host, "[tas] Invalid value '%s' for auto_skip_cg (expected on|off).", argv[2]);
                return;
            }
            const bool saved = eng.SetAutoSkipCg(val);
            ChatPrintfSafe(host, "[tas] Config auto_skip_cg = %s (%s).",
                           val ? "ON" : "OFF", saved ? "saved to mhw_tas.ini" : "in-memory only");
            return;
        }
        if (StrIEq(argv[1], "join_block") || StrIEq(argv[1], "joinblock") || StrIEq(argv[1], "blockjoin")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Config join_block = %s", eng.GetJoinBlockEnabled() ? "ON" : "OFF");
                return;
            }
            bool val = true;
            if (StrIEq(argv[2], "on") || StrIEq(argv[2], "1") || StrIEq(argv[2], "true")) {
                val = true;
            } else if (StrIEq(argv[2], "off") || StrIEq(argv[2], "0") || StrIEq(argv[2], "false")) {
                val = false;
            } else {
                ChatPrintfSafe(host, "[tas] Invalid value '%s' for join_block (expected on|off).", argv[2]);
                return;
            }
            const bool saved = eng.SetJoinBlockEnabled(val);
            ChatPrintfSafe(host, "[tas] Config join_block = %s (%s).",
                           val ? "ON" : "OFF", saved ? "saved to mhw_tas.ini" : "in-memory only");
            return;
        }
        if (StrIEq(argv[1], "auto_rec_max_resets") || StrIEq(argv[1], "autorec_max_resets")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Config auto_rec_max_resets = %u", eng.GetAutoRecMaxResets());
                return;
            }
            std::uint32_t v = 0U;
            if (!ParseU32(argv[2], v) || v < tas::TasEngine::kMinAutoRecMaxResets || v > tas::TasEngine::kMaxAutoRecMaxResets) {
                ChatPrintfSafe(host, "[tas] Invalid value '%s' for auto_rec_max_resets (expected %u..%u).",
                               argv[2], tas::TasEngine::kMinAutoRecMaxResets, tas::TasEngine::kMaxAutoRecMaxResets);
                return;
            }
            const bool saved = eng.SetAutoRecMaxResets(v);
            ChatPrintfSafe(host, "[tas] Config auto_rec_max_resets = %u (%s).",
                           eng.GetAutoRecMaxResets(), saved ? "saved to mhw_tas.ini" : "in-memory only");
            return;
        }
        if (StrIEq(argv[1], "ff_mt_vfx_lines") || StrIEq(argv[1], "mt_vfx_lines") || StrIEq(argv[1], "ffmt_vfx")) {
            if (argc < 3) {
                ChatPrintfSafe(host, "[tas] Config ff_mt_vfx_lines = %s", eng.GetFfMtVfxLinesEnabled() ? "ON" : "OFF");
                return;
            }
            bool val = false;
            if (StrIEq(argv[2], "on") || StrIEq(argv[2], "1") || StrIEq(argv[2], "true")) {
                val = true;
            } else if (StrIEq(argv[2], "off") || StrIEq(argv[2], "0") || StrIEq(argv[2], "false")) {
                val = false;
            } else {
                ChatPrintfSafe(host, "[tas] Invalid value '%s' for ff_mt_vfx_lines (expected on|off).", argv[2]);
                return;
            }
            const bool saved = eng.SetFfMtVfxLinesEnabled(val);
            ChatPrintfSafe(host, "[tas] Config ff_mt_vfx_lines = %s (%s).",
                           val ? "ON" : "OFF", saved ? "saved to mhw_tas.ini" : "in-memory only");
            return;
        }
        ChatPrintfSafe(host, "[tas] Unknown config key '%s'. Supported: auto_skip_cg [on|off], join_block [on|off], ff_mt_vfx_lines [on|off], auto_rec_max_resets [1..500]", argv[1]);
        return;
    }

    if (StrIEq(sub, "latch")) {
        HandleLatchCmd(host, argc, argv);
        return;
    }

    if (StrIEq(sub, "sweetspot") || StrIEq(sub, "swsp")) {
        HandleSweetspotCmd(host, argc, argv);
        return;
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
        return;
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
        return;
    }

    ChatPrintfSafe(host, "[tas] Unknown subcommand '%s'. Type `$rng tas help`.", sub);
}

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
            "step", "stepuntil", "rerun", "marker", "restart", "verify", "verify10", "rebaseline",
            "sweetspot", "joinblock", "config", "probe", "latch", "save", "load", "prof", "help"
        };
        for (const char* c : kTop) addCand(c, sinkCtx);
        return;
    }

    if (argc == 1 && argv && argv[0]) {
        if (StrIEq(argv[0], "prof") || StrIEq(argv[0], "profile") || StrIEq(argv[0], "profiler")) {
            static constexpr const char* kProf[] = { "on", "off", "dump", "reset", "status" };
            for (const char* c : kProf) addCand(c, sinkCtx);
            return;
        }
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
            static constexpr const char* kFps[] = { "status", "30", "60", "90", "120", "144", "165", "240" };
            for (const char* c : kFps) addCand(c, sinkCtx);
        } else if (StrIEq(argv[0], "restart")) {
            static constexpr const char* kRst[] = { "66845", "pause", "rec", "play" };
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
            static constexpr const char* kFfMt[] = { "status", "tier1a", "tier1b", "off", "vfx", "reset", "auto", "4", "8", "15" };
            for (const char* c : kFfMt) addCand(c, sinkCtx);
        } else if (StrIEq(argv[0], "autorec") || StrIEq(argv[0], "auto_rec") || StrIEq(argv[0], "ar") ||
                   StrIEq(argv[0], "joinblock") || StrIEq(argv[0], "join_block") || StrIEq(argv[0], "blockjoin")) {
            addCand("on", sinkCtx);
            addCand("off", sinkCtx);
            addCand("status", sinkCtx);
        } else if (StrIEq(argv[0], "config") || StrIEq(argv[0], "cfg")) {
            addCand("auto_skip_cg", sinkCtx);
            addCand("join_block", sinkCtx);
            addCand("ff_mt_vfx_lines", sinkCtx);
            addCand("auto_rec_max_resets", sinkCtx);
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
        (StrIEq(argv[0], "config") || StrIEq(argv[0], "cfg")) &&
        (StrIEq(argv[1], "auto_skip_cg") || StrIEq(argv[1], "autoskipcg") || StrIEq(argv[1], "skipcg") ||
         StrIEq(argv[1], "join_block") || StrIEq(argv[1], "joinblock") || StrIEq(argv[1], "blockjoin") ||
         StrIEq(argv[1], "ff_mt_vfx_lines") || StrIEq(argv[1], "mt_vfx_lines") || StrIEq(argv[1], "ffmt_vfx"))) {
        addCand("on", sinkCtx);
        addCand("off", sinkCtx);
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

} // namespace

MHW_RNG_PLUGIN_EXPORT const MhwRngPluginDescriptor* __cdecl MhwRngPlugin_GetInfo() {
    return &g_descriptor;
}

MHW_RNG_PLUGIN_EXPORT bool __cdecl MhwRngPlugin_Init(const MhwRngHostApi* host, MhwRngPluginId selfId) {
    if (!host || host->apiVersion != kMhwRngApiVersion || !host->exeBase || host->exeEnd <= host->exeBase) {
        return false;
    }

    g_host   = host;
    g_selfId = selfId;

    MhwRng_RegisterPluginInfoBi(
        host, selfId,
        u8"MHW:I 15.23 确定性 TAS 内核",
        "MHW:I 15.23 Deterministic TAS Core",
        u8"28-Hook 确定性 TAS 运行时（支持手柄 + 完整键鼠/F1-F4/1-8 快捷栏、GPU 安全 Turbo Tier-2 跳场景渲染 + 确定性多线程快进 + Wwise Queue1 防溢出背压、自动 RNG Takeover、Frame-0 同步与 verify10）",
        "28-hook deterministic TAS runtime (Pad + full KBM/Mouse/F1-F4/1-8, GPU-safe Turbo Tier-2 Scene-Skip + Deterministic Scope-MT FF + Wwise Queue1 backpressure, auto RNG takeover, Frame-0 sync & verify10)");

    if (!tas::TasEngine::Instance().Init(host, selfId)) {
        g_host   = nullptr;
        g_selfId = 0U;
        return false;
    }

    g_worldSub    = MhwRng_HostSubscribeEvent(host, selfId, "mhw.world.*", &OnWorldEvent, nullptr);
    g_mainTickSub = MhwRng_HostRegisterMainThreadTick(host, selfId, &OnHostMainThreadTick, nullptr);
    if (host->Log) {
        host->Log(selfId, "[tas] Registered Hook #0 liveness watchdog on host main-thread tick (handle=%u).",
                  static_cast<unsigned>(g_mainTickSub));
    }

    MhwRng_RegisterSubcommandBi(
        host, selfId,
        "tas",
        "tas <status|record|autorec|play|takeover|stop|pause|resume|step|stepuntil|rerun|ff|ffmode|ffmt|slow|restart|marker|verify|verify10|sweetspot|config|probe|latch|save|load|prof|help>",
        u8"确定性 TAS 控制（录制/回放/帧进/跳渲染与多线程快进/刃中运/快捷栏锁存/BetterINQ Frame-0 重开/自动跳CG/verify）",
        "Deterministic TAS control (record/play/step/render-skip & scope-MT FF/sweetspot/latch/BetterINQ Frame-0 restart/auto-skip CG/verify)",
        &Cmd_Tas, nullptr);

    MhwRng_RegisterSubcommandCompleter(host, selfId, "tas", &Complete_Tas, nullptr);
    return true;
}

MHW_RNG_PLUGIN_EXPORT void __cdecl MhwRngPlugin_Shutdown() {
    const MhwRngHostApi* host = g_host;
    const MhwRngPluginId selfId = g_selfId;
    const MhwRngHookHandle tickSub = g_mainTickSub;
    const MhwRngHookHandle sub = g_worldSub;
    g_mainTickSub = kMhwRngInvalidHandle;
    g_worldSub    = kMhwRngInvalidHandle;

    // Unregister main-thread watchdog BEFORE TasEngine::Shutdown() tears down hooks!
    if (host && tickSub != kMhwRngInvalidHandle) {
        MhwRng_HostUnregisterMainThreadTick(host, selfId, tickSub);
    }
    if (host && sub != kMhwRngInvalidHandle) {
        MhwRng_HostUnsubscribeEvent(host, selfId, sub);
    }

    tas::TasEngine::Instance().Shutdown();

    g_host   = nullptr;
    g_selfId = 0U;
}
