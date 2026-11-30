#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS Plugin — Dynamic Better-IN-Q ApiV1 Client
//  Discovers `BetterINQ.dll` dynamically (zero import dependency), manages
//  session acquire/release cleanly for hot-reload, and wraps Restart/Status.
// ============================================================================
#include "betterinq_api.h"
#include "tas_config_macros.h"

#include <cstdint>
#include <mutex>
#include <vector>

namespace tas {

class BetterInqClient {
public:
    // Sentinel values for `setId` in `BuildRestartParams` / `RequestRestartQuest`:
    //   kSetIdInherit (-2): omit BETTERINQ_RESTART_OVERRIDE_SET (fall back to BetterINQ profile ActiveSet)
    //   kSetIdNone    (-1): SET BETTERINQ_RESTART_OVERRIDE_SET with setId=-1 (explicitly skip QueueSet / equipLoadout!)
    static constexpr std::int32_t kSetIdInherit = -2;
    static constexpr std::int32_t kSetIdNone    = -1;

    BetterInqClient() noexcept = default;
    ~BetterInqClient() noexcept;

    BetterInqClient(const BetterInqClient&) = delete;
    BetterInqClient& operator=(const BetterInqClient&) = delete;

    // Attempts to locate `BetterINQ.dll` and acquire an ApiV1 session tagged `"rng_tas"`.
    // Safe to call repeatedly; returns true if already connected or newly acquired.
    bool EnsureConnected() noexcept;

    // Cleanly calls `BetterINQ_ApiV1::Release(session)` if connected and resets local state.
    // MUST be called during `MhwRngPlugin_Shutdown` before `FreeLibrary`.
    void Shutdown() noexcept;

    bool IsConnected() const noexcept;
    std::int32_t LastAcquireError() const noexcept;

    // Fetches current Better-IN-Q snapshot (`ready`, `enabled`, `characterLinked`, `loading`, `restartStage`, etc.).
    bool GetStatus(BetterINQ_Status& outStatus) noexcept;

    // Enumerates configured Better-IN-Q sets (`ListSets`) and custom meals (`ListFoods`).
    bool ListSets(std::vector<BetterINQ_SetInfo>& outSets) noexcept;
    bool ListFoods(std::vector<BetterINQ_FoodInfo>& outFoods) noexcept;

    // Enqueues an async reset back to Gathering Hub (`BetterINQ_ApiV1::RequestResetOnly`) without equipping or re-accepting.
    bool RequestResetOnly(std::uint64_t* outReqId = nullptr,
                          std::int32_t* outApiErr = nullptr) noexcept;

    // Enqueues an async loadout set apply in Hub (`BetterINQ_ApiV1::RequestQueueSet`), updating session activeSet.
    bool RequestQueueSet(std::int32_t setId,
                         std::uint64_t* outReqId = nullptr,
                         std::int32_t* outApiErr = nullptr) noexcept;

    // Enqueues an async partial loadout apply (`BetterINQ_ApiV1::RequestApplyLoadout`, e.g. equip=0 item-only refill).
    bool RequestApplyLoadout(const BetterINQ_LoadoutParams& params,
                             std::uint64_t* outReqId = nullptr,
                             std::int32_t* outApiErr = nullptr) noexcept;

    // Enqueues an async active-set item pouch refill (`BetterINQ_ApiV1::RequestPouchRefill`, ignores RefillHotkey=0).
    bool RequestPouchRefill(std::uint64_t* outReqId = nullptr,
                            std::int32_t* outApiErr = nullptr) noexcept;

    // Enqueues an async ephemeral session-only config patch (`BetterINQ_ApiV1::PatchSessionConfig`; never writes INI).
    bool PatchSessionConfig(const BetterINQ_ConfigPatch& patch,
                            std::uint64_t* outReqId = nullptr,
                            std::int32_t* outApiErr = nullptr) noexcept;

    bool SupportsApplyLoadout() const noexcept;
    bool SupportsPouchRefill() const noexcept;
    bool SupportsPatchSessionConfig() const noexcept;

    // Enqueues an async quest restart via `BetterINQ_ApiV1::RequestRestart`.
    // IMPORTANT: Caller (`tas_engine`) MUST unfreeze `sMain` & disarm input overrides BEFORE calling this!
    // Pass `kSetIdInherit` (-2) to omit `OVERRIDE_SET`, `kSetIdNone` (-1, default) to explicitly override
    // `setId = -1` (disabling BetterINQ in-quest equip set apply), or `>= 0` for a specific set.
    // Pass negative values for `reset` / `acceptOnly` (or `questId <= 0`) to omit those override flags.
    bool RequestRestartQuest(std::int32_t questId,
                             std::int32_t setId = kSetIdNone,
                             std::int32_t reset = 0,
                             std::int32_t acceptOnly = 0,
                             std::uint64_t* outReqId = nullptr,
                             std::int32_t* outApiErr = nullptr) noexcept;

    // Polls async command queue status by `requestId`.
    // NOTE: `BETTERINQ_CMD_COMPLETED` fires as soon as `g.restart = 1` is latched, NOT when the quest finishes reloading!
    bool PollCommandStatus(std::uint64_t requestId, BetterINQ_CommandStatus& outStatus) noexcept;

    // Pure helper for building validated `BetterINQ_RestartParams` (also covered by offline unit tests).
    static BetterINQ_RestartParams BuildRestartParams(std::int32_t questId,
                                                      std::int32_t setId,
                                                      std::int32_t reset,
                                                      std::int32_t acceptOnly) noexcept;

#if TAS_UNIT_TESTS_ENABLED
    // Offline unit-test seam: binds an in-memory mock `BetterINQ_ApiV1` vtable directly
    // (never compiled into live game builds; `Shutdown()` cleanly detaches and releases it).
    void AttachCustomApiForTest(const BetterINQ_ApiV1& api, BetterINQ_Session session = 1ULL) noexcept;
#endif

    static const char* ResultName(std::int32_t result) noexcept;
    static const char* CommandStateName(std::uint32_t state) noexcept;

private:
    bool EnsureConnectedLocked() noexcept;
    void ShutdownLocked() noexcept;
    void ClearSessionLocal() noexcept;
    bool VerifyModuleStillLoaded() const noexcept;

    mutable std::mutex m_mx;
    void*              m_module         = nullptr; // HMODULE of BetterINQ.dll
    BetterINQ_Session  m_session        = 0ULL;
    BetterINQ_ApiV1    m_api{};
    bool               m_connected      = false;
    bool               m_customOverride = false;
    std::int32_t       m_lastAcquireErr = BETTERINQ_ERR_NOT_FOUND;
};

} // namespace tas
