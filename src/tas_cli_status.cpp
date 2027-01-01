#include "tas_cli.h"

#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace tas::cli {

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
    if (StrIEq(val, "off") || StrIEq(val, "none") || StrIEq(val, "-1") || StrIEq(val, "keep") || StrIEq(val, "skip")) {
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
#if TAS_DEV_TOOLS
        host->ChatPrint("  status | probe | fps [30..240] | joinblock [on|off|status] | hub_warmup [on|off|status] | ulp_tolerance [on|off|status] | config [auto_skip_cg|auto_skip_cg_delay|join_block|hub_warmup_quickreset|play_ulp_tolerance|ff_mt_1x|ff_mt_vfx_lines|auto_rec_max_resets] | help");
#else
        host->ChatPrint("  status | fps [30..240] | joinblock [on|off|status] | hub_warmup [on|off|status] | ulp_tolerance [on|off|status] | config [auto_skip_cg|auto_skip_cg_delay|join_block|hub_warmup_quickreset|play_ulp_tolerance|ff_mt_1x|ff_mt_vfx_lines|auto_rec_max_resets] | help");
#endif
        host->ChatPrint("  record [-r] [name] | autorec [on|off|status] | play [-r] [name] | takeover [slowN|paused] | stop | abort");
        host->ChatPrint("  pause | resume | step [N] | stepuntil <cond> [arg] [maxF] | ff [-r <name>] [frame|marker|off] | ffmode [render|skip] [ms] | ffmt [off|tier1a|tier1b|1x|vfx|status|reset] [arg] | slow <N>");
        host->ChatPrint("  restart [questId] [pause|rec|play] | rerun <frame> [1x|turbo] [questId] | verify [N] [name] [--ff|--ff-all] [--frames K] | rebaseline");
        host->ChatPrint("  rewind <frame|-N|status|clear|budget <MB>|interval <F>|on|off|diag on|off> [splice] | state <save|load|list> <0..4> [label]");
        host->ChatPrint("  marker [list|add <name> [frame]|del <name>]");
        host->ChatPrint("  latch status|clear | latch btn <Y+B> [pulse|hold]");
        host->ChatPrint("  latch hotbar <F1..F4|1..8|K1..K8> [pulse|hold]");
        host->ChatPrint("  latch stick <lx> <ly> [rx ry] [lt rt] | latch cam <p> <y>|off");
        host->ChatPrint("  sweetspot [status|vanilla|always|never|seq <pat> [loop|hold|vanilla]|rate <0..100>|reset]");
        host->ChatPrint("  freecam [status|on|off|toggle|reset|pause_only [on|off]|invert_y [on|off]|sens <mouse> [stick] [zoom]]");
        host->ChatPrint("  save [name] | load [name] | rename [old_name] <new_name> | play_end [pause|end_quest|continue]");
#if TAS_DEV_TOOLS
        host->ChatPrint("  prof [on [period_us]|off|dump|reset|status|classes <line>]  (phase profiler -> tas\\prof_last.txt)");
#endif
    } else {
        host->ChatPrint(u8"[tas] 指令列表 ($rng tas <指令>):");
#if TAS_DEV_TOOLS
        host->ChatPrint(u8"  status | probe | fps [30..240] | joinblock [on|off|status] | hub_warmup [on|off|status] | ulp_tolerance [on|off|status] | config [auto_skip_cg|auto_skip_cg_delay|join_block|hub_warmup_quickreset|play_ulp_tolerance|ff_mt_1x|ff_mt_vfx_lines|auto_rec_max_resets] | help");
#else
        host->ChatPrint(u8"  status | fps [30..240] | joinblock [on|off|status] | hub_warmup [on|off|status] | ulp_tolerance [on|off|status] | config [auto_skip_cg|auto_skip_cg_delay|join_block|hub_warmup_quickreset|play_ulp_tolerance|ff_mt_1x|ff_mt_vfx_lines|auto_rec_max_resets] | help");
#endif
        host->ChatPrint(u8"  record [-r] [名] | autorec [on|off|status] (自动录制) | play [-r] [名] | takeover [慢放N|paused] (接管续录) | stop (停止) | abort (放弃录制不覆盖)");
        host->ChatPrint(u8"  pause | resume | step [N] | stepuntil <条件> [参数] [最大帧] | ff [-r <录像名>] [目标帧|标记|off] | ffmode [render|skip] [ms] | ffmt [off|tier1a|tier1b|1x|vfx|status|reset] [参数] | slow <N>");
        host->ChatPrint(u8"  restart [任务ID] [pause|rec|play] | rerun <目标帧> [1x|turbo] [任务ID] | verify [次数] [名] [--ff|--ff-all] [--frames 帧数] | rebaseline (更新基准)");
        host->ChatPrint(u8"  rewind <帧|-N|status|clear|budget <MB>|interval <帧>|on|off|diag on|off> [splice] (回退) | state <save|load|list> <0..4> [标签] (即时存读档)");
        host->ChatPrint(u8"  marker [list|add <名> [帧]|del <名>]");
        host->ChatPrint(u8"  latch status|clear | latch btn <Y+B> [pulse|hold]");
        host->ChatPrint(u8"  latch hotbar <F1..F4|1..8|K1..K8> [pulse|hold]");
        host->ChatPrint(u8"  latch stick <lx> <ly> [rx ry] [lt rt] | latch cam <p> <y>|off");
        host->ChatPrint(u8"  sweetspot (刃中运) [status|vanilla|always|never|seq <序列> [loop|hold|vanilla]|rate <0..100>|reset]");
        host->ChatPrint(u8"  freecam (自由视角) [status|on|off|toggle|reset|pause_only [on|off]|invert_y [on|off]|sens <鼠标> [摇杆] [缩放]]");
        host->ChatPrint(u8"  save [名] | load [名] | rename [旧名] <新名> (改名/提取auto录像) | play_end [pause|end_quest|continue] (播完动作)");
#if TAS_DEV_TOOLS
        host->ChatPrint(u8"  prof [on [采样周期us]|off|dump|reset|status|classes <线>] (性能分段分析 -> tas\\prof_last.txt)");
#endif
    }
}

void PrintStatus(const MhwRngHostApi* host) {
    if (!host || !host->ChatPrintf) return;
    const tas::TasStatusSnapshot st = tas::TasEngine::Instance().GetStatusSnapshot();
    const bool en = MhwRng_HostIsEnglish(host);

    host->ChatPrintf(
        en ? "[tas] Mode=%s%s | Tape='%s' F=%u/%u (%.0fFPS, Sim=%.1fFPS, F0=%s) | Slow=1/%u"
           : u8"[tas] 模式=%s%s | 录像='%s' 帧=%u/%u (%.0fFPS, 实时=%.1fFPS, F0=%s) | 慢放=1/%u",
        tas::TasEngine::ModeName(st.mode),
        st.paused ? " (PAUSED)" : "",
        st.tapeName.c_str(),
        st.curFrame, st.totalFrames,
        static_cast<double>(st.targetFps),
        static_cast<double>(st.liveSimFps),
        st.tapeF0Anchor.empty() ? "post_load" : st.tapeF0Anchor.c_str(),
        st.slowFactor);

    host->ChatPrintf(
        en ? "[tas] FF=%s[%s/%ums%s,MT=%s/%uT%s](tgt=%s%u) | Hooks=0x%07X(H0=%s,ticks=%llu,rech=%u) | thr=%s%u | RNG=%s"
           : u8"[tas] 加速=%s[%s/%ums%s,MT=%s/%uT%s](目标=%s%u) | Hooks=0x%07X(H0=%s,ticks=%llu,rech=%u) | 线程=%s%u | RNG=%s",
        st.turboActive ? "ON" : "OFF",
        tas::FfModeName(st.ffMode),
        static_cast<unsigned>(st.ffPreviewMs),
        st.renderSkipActive ? "/SKIP" : "",
        tas::FfMtModeName(st.ffMtMode),
        static_cast<unsigned>(st.ffMtEffectiveThreads),
        st.ffMtTripwireTripped ? "/TRIP" : (st.ffMtActive ? "/ACT" : ""),
        st.hasFfTarget ? "F" : "none/",
        st.hasFfTarget ? st.ffTargetFrame : 0U,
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
        "[tas] BetterINQ=%s (stage=%u set=%d app=%d rdy=%u en=%u lnk=%u ld=%u rst=%d) | TapeSet=#%d '%s' (eq=%d it=%d fd=%d)",
        st.biqConnected ? "OK" : tas::BetterInqClient::ResultName(st.biqLastErr),
        st.biqStatus.stage, st.biqStatus.activeSet, st.biqAppliedSetId,
        st.biqStatus.ready, st.biqStatus.enabled, st.biqStatus.characterLinked,
        st.biqStatus.loading, st.biqStatus.restartStage,
        st.tapeBiqSetId, st.tapeBiqSetName.empty() ? "-" : st.tapeBiqSetName.c_str(),
        st.tapeBiqEquip, st.tapeBiqItemStore, st.tapeBiqFoodId);
    char cgTag[32]{};
    if (!st.autoSkipCg) {
        std::snprintf(cgTag, sizeof(cgTag), "OFF");
    } else if (st.autoSkipCgDelayTicks > 0U) {
        std::snprintf(cgTag, sizeof(cgTag), "ON(+%uT)", st.autoSkipCgDelayTicks);
    } else {
        std::snprintf(cgTag, sizeof(cgTag), "ON");
    }
    host->ChatPrintf(
        "[tas] AutoSkipCG=%s | JoinBlock=%s%s | FPs rec=%u ref=%u | Latch=%s(btn=0x%X/0x%X kbm=0x%03X/0x%03X)",
        cgTag,
        jbTag,
#if TAS_DEV_TOOLS
        st.autoVerifyArmed ? " | AutoVerify=ARMED" : "",
#else
        "",
#endif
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

    host->ChatPrintf(
        en ? "[tas] Rewind=%s (KFs=%u [F%u..F%u], RAM=%u/%uMB, int=%uF, diag=%s, fail=%u) | FreeCam=%s%s%s"
           : u8"[tas] 回退=%s (关键帧=%u [F%u..F%u], 内存=%u/%uMB, 间隔=%uF, 诊断=%s, 失败=%u) | 自由视角=%s%s%s",
        tas::RewindStatusName(static_cast<tas::TasRewindStatus>(st.rewind.status)),
        static_cast<unsigned>(st.rewind.keyframeCount),
        (st.rewind.ringOldestFrame == tas::kTasRewindSlotEmpty) ? 0U : st.rewind.ringOldestFrame,
        (st.rewind.ringNewestFrame == tas::kTasRewindSlotEmpty) ? 0U : st.rewind.ringNewestFrame,
        static_cast<unsigned>(st.rewind.usedMb),
        static_cast<unsigned>(st.rewind.budgetMb),
        static_cast<unsigned>(st.rewind.keyframeIntervalF),
        st.rewind.diagScan ? "ON" : "OFF",
        static_cast<unsigned>(st.rewind.failCount),
        st.freeCamCfg.enabled ? "ON" : "OFF",
        st.freeCamDetached ? (en ? "(DETACHED)" : u8"(脱离)") : "",
        st.freeCamSimTainted ? (en ? "[VIEW]" : u8"[仅观看]") : (st.freeCamCfg.pauseOnly ? "[PO]" : ""));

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
        ChatPrintfSafe(host,
                       "[tas] Latch=%s | pad=0x%04X/0x%04X kbm=0x%03X/0x%03X | stick=%s L(%.2f,%.2f) R(%.2f,%.2f) T(%.2f,%.2f) | cam=%s(%.3f,%.3f)",
                       l.armed ? "ARMED" : "OFF",
                       l.holdPadButtons, l.pulsePadButtons,
                       l.holdHotbar, l.pulseHotbar,
                       l.hasStick ? "ON" : "OFF",
                       static_cast<double>(l.lx), static_cast<double>(l.ly),
                       static_cast<double>(l.rx), static_cast<double>(l.ry),
                       static_cast<double>(l.lt), static_cast<double>(l.rt),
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
        bool isHold = false;
        if (argc >= 4) {
            if (StrIEq(argv[3], "hold")) {
                isHold = true;
            } else if (!StrIEq(argv[3], "pulse")) {
                ChatPrintfSafe(host, "[tas] Invalid latch mode '%s' (expected pulse|hold).", argv[3]);
                return;
            }
        }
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
        bool isHold = false;
        if (argc >= 4) {
            if (StrIEq(argv[3], "hold")) {
                isHold = true;
            } else if (!StrIEq(argv[3], "pulse")) {
                ChatPrintfSafe(host, "[tas] Invalid latch mode '%s' (expected pulse|hold).", argv[3]);
                return;
            }
        }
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

void WarnIfHook0Stalled(const MhwRngHostApi* host, tas::TasEngine& eng, const char* cmdName) {
    if (!host) return;
    std::uint8_t live[8]{};
    bool hasLive = false;
    const tas::Hook0Health health = eng.GetHook0Health(live, &hasLive);
    const std::uint64_t ticks = eng.GetMainTimingTicks();
    if (ticks == 0ULL || health == tas::Hook0Health::Orphaned || health == tas::Hook0Health::NotInstalled) {
        if (host->ChatPrintf) {
            host->ChatPrintf(
#if TAS_DEV_TOOLS
                "[tas] WARNING (%s): Hook #0 ticks=%llu health=%s (live=%02X %02X %02X %02X %02X) — watchdog auto-rechain active; run '$rng tas probe' if stalled.",
#else
                "[tas] WARNING (%s): Hook #0 ticks=%llu health=%s (live=%02X %02X %02X %02X %02X) — watchdog auto-rechain active.",
#endif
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


} // namespace tas::cli
