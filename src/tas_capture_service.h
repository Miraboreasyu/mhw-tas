#pragma once

#include <cstddef>
#include <cstdint>

#include "tas_types.h"

#include "mhw_rng_api.h"
#include "mhw_tas_capture_api.h"

namespace tas::capture {

enum class CaptureSlotState : std::uint32_t {
    EMPTY = 0,
    ACTIVE = 1,
    UNREGISTERING = 2,
    SHUTDOWN = 3
};

const MhwTasCaptureServiceV1* GetServiceTable() noexcept;
void ResetForInit() noexcept;
bool InitAndRegisterHostService(const MhwRngHostApi* host, MhwRngPluginId selfId) noexcept;
bool FormatCanonicalProfileAStateJson(const TasTelemetrySnapshot& snap, std::uint64_t rngMasterSeed, std::uint64_t rngEpoch, std::uint32_t rngMode, bool telemetryOk, char* outBuf, std::size_t outCap, std::size_t* outLen) noexcept;
bool DumpCanonicalProfileAStateJsonSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, const MhwRngHostApi* host, const char* outPath) noexcept;
void SetNextTokenForTests(std::uint64_t nextTok) noexcept;
void ShutdownAndUnregisterHostService(const MhwRngHostApi* host, MhwRngPluginId selfId) noexcept;
void DispatchPostMainMove(std::uintptr_t mhMain) noexcept;
void DispatchPreActiveTick(std::uintptr_t mhMain) noexcept;
void DispatchPostCmdCtrl(std::uintptr_t cmdCtrl) noexcept;
void DispatchPostMoveLine(std::uintptr_t sUnit, std::uint32_t lineIdx) noexcept;
void DispatchPostContacts(std::uintptr_t objCol) noexcept;
CaptureSlotState GetStateForTests() noexcept;
std::uint32_t GetInFlightForTests() noexcept;
bool IsInCaptureCallbackTlsForTests() noexcept;

}
