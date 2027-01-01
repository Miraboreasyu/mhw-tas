// ============================================================================
//  MHW:I 15.23 Standalone MIRA v3.7 Plugin: Deterministic TAS Core (`rng_tas.dll`)
//  - Zero DirectX / Present / WndProc / WH_KEYBOARD / MtRandom / HitDispatch hooks
//  - Registers `$rng tas` subcommand + multi-level Tab completion
//  - Subscribes to `mhw.world.*` for Frame-0 Sync Barrier transitions
//  - Hot-reload safe: quiescence-drains all 27 hooks & releases Better-IN-Q session
// ============================================================================
#include "tas_cli.h"
#include "mhw_world_api.h"

namespace tas::cli {
const MhwRngHostApi* g_host   = nullptr;
MhwRngPluginId       g_selfId = 0U;
} // namespace tas::cli

namespace {

MhwRngHookHandle g_worldSub    = kMhwRngInvalidHandle;
MhwRngHookHandle g_mainTickSub = kMhwRngInvalidHandle;

const MhwRngPluginDescriptor g_descriptor = {
    kMhwRngApiVersion,
    "tas",
    "MHW:I 15.23 Deterministic TAS Core",
    TAS_PLUGIN_VERSION_STR,
    "27-hook deterministic TAS core (Pad + full KBM/Mouse + F1-F4/1-8, GPU-safe Turbo Tier-2 Scene-Skip + Deterministic Scope-MT FF + Wwise Queue1 backpressure, Frame-0 sync, verify, telemetry)"
};

void __fastcall OnWorldEvent(const MhwRngCustomEvent* ev, void*) {
    tas::TasEngine::Instance().OnWorldEvent(ev);
}

void __fastcall OnHostMainThreadTick(std::uint64_t tickSeq, void*) {
    tas::TasEngine::Instance().OnHostMainThreadTick(tickSeq);
}

} // namespace

MHW_RNG_PLUGIN_EXPORT const MhwRngPluginDescriptor* __cdecl MhwRngPlugin_GetInfo() {
    return &g_descriptor;
}

MHW_RNG_PLUGIN_EXPORT bool __cdecl MhwRngPlugin_Init(const MhwRngHostApi* host, MhwRngPluginId selfId) {
    if (!host || host->apiVersion != kMhwRngApiVersion || !host->exeBase || host->exeEnd <= host->exeBase) {
        return false;
    }

    tas::cli::g_host   = host;
    tas::cli::g_selfId = selfId;

    MhwRng_RegisterPluginInfoBi(
        host, selfId,
        u8"MHW:I 15.23 确定性 TAS 内核",
        "MHW:I 15.23 Deterministic TAS Core",
        u8"27-Hook 确定性 TAS 运行时（支持手柄 + 完整键鼠/F1-F4/1-8 快捷栏、GPU 安全 Turbo Tier-2 跳场景渲染 + 确定性多线程快进 + Wwise Queue1 防溢出背压、自动 RNG Takeover、Frame-0 同步与 verify）",
        "27-hook deterministic TAS runtime (Pad + full KBM/Mouse/F1-F4/1-8, GPU-safe Turbo Tier-2 Scene-Skip + Deterministic Scope-MT FF + Wwise Queue1 backpressure, auto RNG takeover, Frame-0 sync & verify)");

    if (!tas::TasEngine::Instance().Init(host, selfId)) {
        tas::cli::g_host   = nullptr;
        tas::cli::g_selfId = 0U;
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
#if TAS_DEV_TOOLS
        "tas <status|record|autorec|play|takeover|stop|abort|pause|resume|step|stepuntil|rerun|ff|ffmode|ffmt|slow|fps|freecam|restart|marker|verify|verify10|rebaseline|sweetspot|joinblock|config|probe|latch|save|load|prof|help>",
#else
        "tas <status|record|autorec|play|takeover|stop|abort|pause|resume|step|stepuntil|rerun|ff|ffmode|ffmt|slow|fps|freecam|restart|marker|verify|verify10|rebaseline|sweetspot|joinblock|config|latch|save|load|help>",
#endif
        u8"确定性 TAS 控制（录制/回放/帧进/跳渲染与多线程快进/刃中运/快捷栏锁存/BetterINQ Frame-0 重开/自动跳CG/verify）",
        "Deterministic TAS control (record/play/step/render-skip & scope-MT FF/sweetspot/latch/BetterINQ Frame-0 restart/auto-skip CG/verify)",
        &tas::cli::Cmd_Tas, nullptr);

    MhwRng_RegisterSubcommandCompleter(host, selfId, "tas", &tas::cli::Complete_Tas, nullptr);
    return true;
}

MHW_RNG_PLUGIN_EXPORT void __cdecl MhwRngPlugin_Shutdown() {
    const MhwRngHostApi* host    = tas::cli::g_host;
    const MhwRngPluginId selfId  = tas::cli::g_selfId;
    const MhwRngHookHandle tickSub = g_mainTickSub;
    const MhwRngHookHandle sub     = g_worldSub;
    g_mainTickSub = kMhwRngInvalidHandle;
    g_worldSub    = kMhwRngInvalidHandle;

    if (host && tickSub != kMhwRngInvalidHandle) {
        MhwRng_HostUnregisterMainThreadTick(host, selfId, tickSub);
    }
    if (host && sub != kMhwRngInvalidHandle) {
        MhwRng_HostUnsubscribeEvent(host, selfId, sub);
    }

    tas::TasEngine::Instance().Shutdown();

    tas::cli::g_host   = nullptr;
    tas::cli::g_selfId = 0U;
}
