#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS Plugin — Internal CLI Declarations
// ============================================================================
#include "mhw_rng_api.h"
#include "tas_engine.h"
#include "tas_telemetry.h"

#include <cstdint>
#include <utility>

namespace tas::cli {

extern const MhwRngHostApi* g_host;
extern MhwRngPluginId       g_selfId;

bool StrIEq(const char* a, const char* b) noexcept;
bool ParseU32(const char* s, std::uint32_t& out) noexcept;
bool ParseFloat(const char* s, float& out) noexcept;
bool ParseBiqSetArg(const char* s, std::int32_t& outSetId) noexcept;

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

void PrintHelp(const MhwRngHostApi* host);
void PrintStatus(const MhwRngHostApi* host);
void HandleLatchCmd(const MhwRngHostApi* host, int argc, const char* const* argv);
void HandleSweetspotCmd(const MhwRngHostApi* host, int argc, const char* const* argv);
void WarnIfHook0Stalled(const MhwRngHostApi* host, tas::TasEngine& eng, const char* cmdName);

bool HandleMiscConfigCmd(const MhwRngHostApi* host,
                         tas::TasEngine& eng,
                         const char* sub,
                         int argc,
                         const char* const* argv);

void __fastcall Cmd_Tas(int argc, const char* const* argv, const char* rawArgStr, void* userData);
void __fastcall Complete_Tas(const char* subcmd,
                             int argc,
                             const char* const* argv,
                             const char* prefix,
                             MhwRngCompletionSinkFn addCand,
                             void* sinkCtx,
                             void* userData);

} // namespace tas::cli
