#include "tas_betterinq.h"

#include <windows.h>
#include <cstddef>
#include <cstring>

namespace tas {

namespace {

constexpr const wchar_t* kBetterInqModuleName = L"BetterINQ.dll";
constexpr const char*    kBetterInqAcquireSym = "BetterINQ_AcquireApi";
constexpr const char*    kBetterInqCallerTag  = "rng_tas";

inline bool IsSessionRevokedError(std::int32_t res) noexcept {
    return res == BETTERINQ_ERR_INVALID_SESSION || res == BETTERINQ_ERR_DISABLED;
}

bool CallAcquireApiSEH(BetterINQ_AcquireApiFn fn,
                       std::uint32_t apiVer,
                       const char* tag,
                       BetterINQ_Session* outSess,
                       BetterINQ_ApiV1* outApi,
                       std::int32_t& outRes) noexcept {
    outRes = BETTERINQ_ERR_NOT_READY;
    __try {
        outRes = fn(apiVer, tag, outSess, outApi);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outRes = BETTERINQ_ERR_NOT_READY;
        return false;
    }
}

void CallReleaseSEH(std::int32_t(__cdecl* fn)(BetterINQ_Session), BetterINQ_Session sess) noexcept {
    if (!fn || sess == 0ULL) return;
    __try {
        (void)fn(sess);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool CallGetStatusSEH(std::int32_t(__cdecl* fn)(BetterINQ_Session, BetterINQ_Status*),
                      BetterINQ_Session sess,
                      BetterINQ_Status* st,
                      std::int32_t& outRes) noexcept {
    outRes = BETTERINQ_ERR_NOT_READY;
    if (!fn) return false;
    __try {
        outRes = fn(sess, st);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outRes = BETTERINQ_ERR_NOT_READY;
        return false;
    }
}

template <typename Fn, typename A1>
bool CallApi1SEH(Fn fn, BetterINQ_Session sess, A1 a1, std::int32_t& outRes) noexcept {
    outRes = BETTERINQ_ERR_NOT_READY;
    if (!fn) return false;
    __try {
        outRes = fn(sess, a1);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outRes = BETTERINQ_ERR_NOT_READY;
        return false;
    }
}

template <typename Fn, typename A1, typename A2>
bool CallApi2SEH(Fn fn, BetterINQ_Session sess, A1 a1, A2 a2, std::int32_t& outRes) noexcept {
    outRes = BETTERINQ_ERR_NOT_READY;
    if (!fn) return false;
    __try {
        outRes = fn(sess, a1, a2);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outRes = BETTERINQ_ERR_NOT_READY;
        return false;
    }
}

template <typename Fn, typename A1, typename A2, typename A3>
bool CallApi3SEH(Fn fn, BetterINQ_Session sess, A1 a1, A2 a2, A3 a3, std::int32_t& outRes) noexcept {
    outRes = BETTERINQ_ERR_NOT_READY;
    if (!fn) return false;
    __try {
        outRes = fn(sess, a1, a2, a3);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outRes = BETTERINQ_ERR_NOT_READY;
        return false;
    }
}

} // namespace

BetterInqClient::~BetterInqClient() noexcept {
    Shutdown();
}

void BetterInqClient::ClearSessionLocal() noexcept {
    m_module         = nullptr;
    m_session        = 0ULL;
    std::memset(&m_api, 0, sizeof(m_api));
    m_connected      = false;
    m_customOverride = false;
}

#if TAS_UNIT_TESTS_ENABLED
void BetterInqClient::AttachCustomApiForTest(const BetterINQ_ApiV1& api, BetterINQ_Session session) noexcept {
    std::lock_guard<std::mutex> lk(m_mx);
    ShutdownLocked();
    if (session == 0ULL || !api.GetStatus || !api.RequestRestart) return;
    m_module         = nullptr;
    m_session        = session;
    m_api            = api;
    m_connected      = true;
    m_customOverride = true;
    m_lastAcquireErr = BETTERINQ_OK;
}
#endif

bool BetterInqClient::IsConnected() const noexcept {
    std::lock_guard<std::mutex> lk(m_mx);
    return m_connected && m_session != 0ULL;
}

std::int32_t BetterInqClient::LastAcquireError() const noexcept {
    std::lock_guard<std::mutex> lk(m_mx);
    return m_lastAcquireErr;
}

bool BetterInqClient::VerifyModuleStillLoaded() const noexcept {
    if (m_customOverride) return true;
    if (!m_module) return false;
    HMODULE current = ::GetModuleHandleW(kBetterInqModuleName);
    return current != nullptr && static_cast<void*>(current) == m_module;
}

bool BetterInqClient::EnsureConnectedLocked() noexcept {
    if (m_connected && m_session != 0ULL) {
        if (VerifyModuleStillLoaded()) {
            return true;
        }
        ClearSessionLocal();
    }

    HMODULE mod = ::GetModuleHandleW(kBetterInqModuleName);
    if (!mod) {
        m_lastAcquireErr = BETTERINQ_ERR_NOT_FOUND;
        return false;
    }

    const auto acquireFn = reinterpret_cast<BetterINQ_AcquireApiFn>(
        ::GetProcAddress(mod, kBetterInqAcquireSym));
    if (!acquireFn) {
        m_lastAcquireErr = BETTERINQ_ERR_NOT_FOUND;
        return false;
    }

    BetterINQ_Session session = 0ULL;
    BetterINQ_ApiV1 api{};
    std::int32_t res = BETTERINQ_ERR_NOT_READY;
    if (!CallAcquireApiSEH(acquireFn, BETTERINQ_API_VERSION_1, kBetterInqCallerTag, &session, &api, res)) {
        m_lastAcquireErr = res;
        ClearSessionLocal();
        return false;
    }
    constexpr std::uint32_t kMinStructSize =
        static_cast<std::uint32_t>(offsetof(BetterINQ_ApiV1, RequestRestart) + sizeof(api.RequestRestart));
    if (res != BETTERINQ_OK || session == 0ULL ||
        api.version != BETTERINQ_API_VERSION_1 ||
        api.structSize < kMinStructSize ||
        !api.Release || !api.GetStatus || !api.RequestRestart || !api.GetCommandStatus) {
        m_lastAcquireErr = (res == BETTERINQ_OK) ? BETTERINQ_ERR_BAD_VERSION : res;
        if (res == BETTERINQ_OK && session != 0ULL && api.Release) {
            CallReleaseSEH(api.Release, session);
        }
        ClearSessionLocal();
        return false;
    }

    BetterINQ_ApiV1 boundedApi{};
    const std::size_t copyBytes = (api.structSize < sizeof(BetterINQ_ApiV1))
        ? static_cast<std::size_t>(api.structSize) : sizeof(BetterINQ_ApiV1);
    std::memcpy(&boundedApi, &api, copyBytes);

    m_lastAcquireErr = BETTERINQ_OK;
    m_module         = static_cast<void*>(mod);
    m_session        = session;
    m_api            = boundedApi;
    m_connected      = true;
    return true;
}

bool BetterInqClient::EnsureConnected() noexcept {
    std::lock_guard<std::mutex> lk(m_mx);
    return EnsureConnectedLocked();
}

void BetterInqClient::ShutdownLocked() noexcept {
    if (m_connected && m_session != 0ULL && m_api.Release && VerifyModuleStillLoaded()) {
        CallReleaseSEH(m_api.Release, m_session);
    }
    ClearSessionLocal();
}

void BetterInqClient::Shutdown() noexcept {
    std::lock_guard<std::mutex> lk(m_mx);
    ShutdownLocked();
}

bool BetterInqClient::GetStatus(BetterINQ_Status& outStatus) noexcept {
    std::memset(&outStatus, 0, sizeof(outStatus));
    outStatus.structSize = sizeof(BetterINQ_Status);

    std::lock_guard<std::mutex> lk(m_mx);
    if (!EnsureConnectedLocked() || !m_api.GetStatus) return false;
    std::int32_t res = BETTERINQ_ERR_NOT_READY;
    if (!CallGetStatusSEH(m_api.GetStatus, m_session, &outStatus, res) || res != BETTERINQ_OK) {
        if (IsSessionRevokedError(res)) {
            ClearSessionLocal();
        }
        return false;
    }
    constexpr std::uint32_t kMinStatusSize =
        static_cast<std::uint32_t>(offsetof(BetterINQ_Status, wyvern) + sizeof(outStatus.wyvern));
    if (outStatus.structSize < kMinStatusSize) {
        std::memset(&outStatus, 0, sizeof(outStatus));
        return false;
    }
    return true;
}

bool BetterInqClient::ListSets(std::vector<BetterINQ_SetInfo>& outSets) noexcept {
    outSets.clear();
    std::lock_guard<std::mutex> lk(m_mx);
    if (!EnsureConnectedLocked() || !m_api.ListSets) return false;
    try {
        std::uint32_t cap   = 64U;
        std::uint32_t count = 0U;
        for (int attempt = 0; attempt < 2; ++attempt) {
            outSets.assign(cap, BetterINQ_SetInfo{});
            for (auto& s : outSets) s.structSize = sizeof(BetterINQ_SetInfo);
            count = 0U;
            std::int32_t res = BETTERINQ_ERR_NOT_READY;
            if (!CallApi3SEH(m_api.ListSets, m_session, outSets.data(), cap, &count, res) || res != BETTERINQ_OK) {
                outSets.clear();
                if (IsSessionRevokedError(res)) ClearSessionLocal();
                return false;
            }
            if (count <= cap) {
                outSets.resize(count);
                for (auto& s : outSets) s.nameUtf8[sizeof(s.nameUtf8) - 1U] = '\0';
                return true;
            }
            cap = (count > 256U) ? 256U : count;
        }
        outSets.resize((count < cap) ? count : cap);
        for (auto& s : outSets) s.nameUtf8[sizeof(s.nameUtf8) - 1U] = '\0';
        return true;
    } catch (...) {
        outSets.clear();
        return false;
    }
}

bool BetterInqClient::ListFoods(std::vector<BetterINQ_FoodInfo>& outFoods) noexcept {
    outFoods.clear();
    std::lock_guard<std::mutex> lk(m_mx);
    if (!EnsureConnectedLocked() || !m_api.ListFoods) return false;
    try {
        std::uint32_t cap   = 64U;
        std::uint32_t count = 0U;
        for (int attempt = 0; attempt < 2; ++attempt) {
            outFoods.assign(cap, BetterINQ_FoodInfo{});
            for (auto& f : outFoods) f.structSize = sizeof(BetterINQ_FoodInfo);
            count = 0U;
            std::int32_t res = BETTERINQ_ERR_NOT_READY;
            if (!CallApi3SEH(m_api.ListFoods, m_session, outFoods.data(), cap, &count, res) || res != BETTERINQ_OK) {
                outFoods.clear();
                if (IsSessionRevokedError(res)) ClearSessionLocal();
                return false;
            }
            if (count <= cap) {
                outFoods.resize(count);
                for (auto& f : outFoods) f.nameUtf8[sizeof(f.nameUtf8) - 1U] = '\0';
                return true;
            }
            cap = (count > 256U) ? 256U : count;
        }
        outFoods.resize((count < cap) ? count : cap);
        for (auto& f : outFoods) f.nameUtf8[sizeof(f.nameUtf8) - 1U] = '\0';
        return true;
    } catch (...) {
        outFoods.clear();
        return false;
    }
}

bool BetterInqClient::RequestResetOnly(std::uint64_t* outReqId,
                                       std::int32_t* outApiErr) noexcept {
    if (outReqId) *outReqId = 0ULL;
    if (outApiErr) *outApiErr = BETTERINQ_ERR_NOT_FOUND;

    std::lock_guard<std::mutex> lk(m_mx);
    if (!EnsureConnectedLocked() || !m_api.RequestResetOnly) {
        if (outApiErr) *outApiErr = m_connected ? BETTERINQ_ERR_BAD_VERSION : m_lastAcquireErr;
        return false;
    }

    std::uint64_t reqId = 0ULL;
    std::int32_t res = BETTERINQ_ERR_NOT_READY;
    const bool called = CallApi1SEH(m_api.RequestResetOnly, m_session, &reqId, res);
    if (outApiErr) *outApiErr = res;
    if (!called || res != BETTERINQ_OK) {
        if (IsSessionRevokedError(res)) ClearSessionLocal();
        return false;
    }
    if (outReqId) *outReqId = reqId;
    return true;
}

bool BetterInqClient::RequestQueueSet(std::int32_t setId,
                                      std::uint64_t* outReqId,
                                      std::int32_t* outApiErr) noexcept {
    if (outReqId) *outReqId = 0ULL;
    if (outApiErr) *outApiErr = BETTERINQ_ERR_NOT_FOUND;

    std::lock_guard<std::mutex> lk(m_mx);
    if (!EnsureConnectedLocked() || !m_api.RequestQueueSet) {
        if (outApiErr) *outApiErr = m_connected ? BETTERINQ_ERR_BAD_VERSION : m_lastAcquireErr;
        return false;
    }

    std::uint64_t reqId = 0ULL;
    std::int32_t res = BETTERINQ_ERR_NOT_READY;
    const bool called = CallApi2SEH(m_api.RequestQueueSet, m_session, setId, &reqId, res);
    if (outApiErr) *outApiErr = res;
    if (!called || res != BETTERINQ_OK) {
        if (IsSessionRevokedError(res)) ClearSessionLocal();
        return false;
    }
    if (outReqId) *outReqId = reqId;
    return true;
}

bool BetterInqClient::SupportsApplyLoadout() const noexcept {
    std::lock_guard<std::mutex> lk(m_mx);
    return m_connected && m_session != 0ULL && m_api.RequestApplyLoadout != nullptr;
}

bool BetterInqClient::SupportsPouchRefill() const noexcept {
    std::lock_guard<std::mutex> lk(m_mx);
    return m_connected && m_session != 0ULL && m_api.RequestPouchRefill != nullptr;
}

bool BetterInqClient::SupportsPatchSessionConfig() const noexcept {
    std::lock_guard<std::mutex> lk(m_mx);
    return m_connected && m_session != 0ULL && m_api.PatchSessionConfig != nullptr;
}

bool BetterInqClient::PatchSessionConfig(const BetterINQ_ConfigPatch& patch,
                                         std::uint64_t* outReqId,
                                         std::int32_t* outApiErr) noexcept {
    if (outReqId) *outReqId = 0ULL;
    if (outApiErr) *outApiErr = BETTERINQ_ERR_NOT_FOUND;

    std::lock_guard<std::mutex> lk(m_mx);
    if (!EnsureConnectedLocked() || !m_api.PatchSessionConfig) {
        if (outApiErr) *outApiErr = m_connected ? BETTERINQ_ERR_BAD_VERSION : m_lastAcquireErr;
        return false;
    }

    BetterINQ_ConfigPatch copy = patch;
    copy.structSize = sizeof(BetterINQ_ConfigPatch);
    std::uint64_t reqId = 0ULL;
    std::int32_t res = BETTERINQ_ERR_NOT_READY;
    const bool called = CallApi2SEH(m_api.PatchSessionConfig, m_session, &copy, &reqId, res);
    if (outApiErr) *outApiErr = res;
    if (!called || res != BETTERINQ_OK) {
        if (IsSessionRevokedError(res)) ClearSessionLocal();
        return false;
    }
    if (outReqId) *outReqId = reqId;
    return true;
}

bool BetterInqClient::RequestApplyLoadout(const BetterINQ_LoadoutParams& params,
                                          std::uint64_t* outReqId,
                                          std::int32_t* outApiErr) noexcept {
    if (outReqId) *outReqId = 0ULL;
    if (outApiErr) *outApiErr = BETTERINQ_ERR_NOT_FOUND;

    std::lock_guard<std::mutex> lk(m_mx);
    if (!EnsureConnectedLocked() || !m_api.RequestApplyLoadout) {
        if (outApiErr) *outApiErr = m_connected ? BETTERINQ_ERR_BAD_VERSION : m_lastAcquireErr;
        return false;
    }

    BetterINQ_LoadoutParams copy = params;
    copy.structSize = sizeof(BetterINQ_LoadoutParams);
    std::uint64_t reqId = 0ULL;
    std::int32_t res = BETTERINQ_ERR_NOT_READY;
    const bool called = CallApi2SEH(m_api.RequestApplyLoadout, m_session, &copy, &reqId, res);
    if (outApiErr) *outApiErr = res;
    if (!called || res != BETTERINQ_OK) {
        if (IsSessionRevokedError(res)) ClearSessionLocal();
        return false;
    }
    if (outReqId) *outReqId = reqId;
    return true;
}

bool BetterInqClient::RequestPouchRefill(std::uint64_t* outReqId,
                                         std::int32_t* outApiErr) noexcept {
    if (outReqId) *outReqId = 0ULL;
    if (outApiErr) *outApiErr = BETTERINQ_ERR_NOT_FOUND;

    std::lock_guard<std::mutex> lk(m_mx);
    if (!EnsureConnectedLocked() || !m_api.RequestPouchRefill) {
        if (outApiErr) *outApiErr = m_connected ? BETTERINQ_ERR_BAD_VERSION : m_lastAcquireErr;
        return false;
    }

    std::uint64_t reqId = 0ULL;
    std::int32_t res = BETTERINQ_ERR_NOT_READY;
    const bool called = CallApi1SEH(m_api.RequestPouchRefill, m_session, &reqId, res);
    if (outApiErr) *outApiErr = res;
    if (!called || res != BETTERINQ_OK) {
        if (IsSessionRevokedError(res)) ClearSessionLocal();
        return false;
    }
    if (outReqId) *outReqId = reqId;
    return true;
}

BetterINQ_RestartParams BetterInqClient::BuildRestartParams(std::int32_t questId,
                                                            std::int32_t setId,
                                                            std::int32_t reset,
                                                            std::int32_t acceptOnly) noexcept {
    BetterINQ_RestartParams params{};
    params.structSize = sizeof(BetterINQ_RestartParams);
    params.flags      = 0U;

    if (questId > 0) {
        params.flags   |= BETTERINQ_RESTART_OVERRIDE_QUEST;
        params.questId  = questId;
    }
    if (setId >= kSetIdNone) {
        // Explicit setId == -1 (`kSetIdNone`) forces Better-IN-Q `runCfg.activeSet = -1`,
        // skipping `QueueSet` / `g.equipLoadout` in-quest (prevents 0x141E033A3 crash #110).
        params.flags |= BETTERINQ_RESTART_OVERRIDE_SET;
        params.setId  = setId;
    }
    if (reset >= 0) {
        params.flags |= BETTERINQ_RESTART_OVERRIDE_RESET;
        params.reset  = (reset != 0) ? 1U : 0U;
    }
    if (acceptOnly >= 0) {
        params.flags      |= BETTERINQ_RESTART_OVERRIDE_ACCEPT_ONLY;
        params.acceptOnly  = (acceptOnly != 0) ? 1U : 0U;
    }
    return params;
}

bool BetterInqClient::RequestRestartQuest(std::int32_t questId,
                                          std::int32_t setId,
                                          std::int32_t reset,
                                          std::int32_t acceptOnly,
                                          std::uint64_t* outReqId,
                                          std::int32_t* outApiErr) noexcept {
    if (outReqId) *outReqId = 0ULL;
    if (outApiErr) *outApiErr = BETTERINQ_ERR_NOT_FOUND;

    std::lock_guard<std::mutex> lk(m_mx);
    if (!EnsureConnectedLocked() || !m_api.RequestRestart) {
        if (outApiErr) *outApiErr = m_connected ? BETTERINQ_ERR_BAD_VERSION : m_lastAcquireErr;
        return false;
    }

    const BetterINQ_RestartParams params = BuildRestartParams(questId, setId, reset, acceptOnly);
    const BetterINQ_RestartParams* ptr   = (params.flags != 0U) ? &params : nullptr;
    std::uint64_t reqId = 0ULL;

    std::int32_t res = BETTERINQ_ERR_NOT_READY;
    const bool called = CallApi2SEH(m_api.RequestRestart, m_session, ptr, &reqId, res);
    if (outApiErr) *outApiErr = res;
    if (!called || res != BETTERINQ_OK) {
        if (IsSessionRevokedError(res)) {
            ClearSessionLocal();
        }
        return false;
    }
    if (outReqId) *outReqId = reqId;
    return true;
}

bool BetterInqClient::PollCommandStatus(std::uint64_t requestId,
                                        BetterINQ_CommandStatus& outStatus) noexcept {
    std::memset(&outStatus, 0, sizeof(outStatus));
    outStatus.structSize = sizeof(BetterINQ_CommandStatus);

    std::lock_guard<std::mutex> lk(m_mx);
    if (requestId == 0ULL || !EnsureConnectedLocked() || !m_api.GetCommandStatus) return false;
    std::int32_t res = BETTERINQ_ERR_NOT_READY;
    if (!CallApi2SEH(m_api.GetCommandStatus, m_session, requestId, &outStatus, res) || res != BETTERINQ_OK) {
        if (IsSessionRevokedError(res)) {
            ClearSessionLocal();
        }
        return false;
    }
    return true;
}

const char* BetterInqClient::ResultName(std::int32_t result) noexcept {
    switch (result) {
    case BETTERINQ_OK:                  return "OK";
    case BETTERINQ_PENDING:             return "PENDING";
    case BETTERINQ_ERR_DISABLED:        return "ERR_DISABLED";
    case BETTERINQ_ERR_NOT_WHITELISTED: return "ERR_NOT_WHITELISTED";
    case BETTERINQ_ERR_BAD_VERSION:     return "ERR_BAD_VERSION";
    case BETTERINQ_ERR_INVALID_SESSION: return "ERR_INVALID_SESSION";
    case BETTERINQ_ERR_INVALID_ARG:     return "ERR_INVALID_ARG";
    case BETTERINQ_ERR_NOT_READY:       return "ERR_NOT_READY";
    case BETTERINQ_ERR_DORMANT:         return "ERR_DORMANT";
    case BETTERINQ_ERR_NOT_LINKED:      return "ERR_NOT_LINKED";
    case BETTERINQ_ERR_BUSY:            return "ERR_BUSY";
    case BETTERINQ_ERR_UNSAFE_STAGE:    return "ERR_UNSAFE_STAGE";
    case BETTERINQ_ERR_QUEUE_FULL:      return "ERR_QUEUE_FULL";
    case BETTERINQ_ERR_RATE_LIMITED:    return "ERR_RATE_LIMITED";
    case BETTERINQ_ERR_NOT_FOUND:       return "ERR_NOT_FOUND";
    case BETTERINQ_ERR_IO_FAILED:       return "ERR_IO_FAILED";
    default:                            return "ERR_UNKNOWN";
    }
}

const char* BetterInqClient::CommandStateName(std::uint32_t state) noexcept {
    switch (state) {
    case BETTERINQ_CMD_UNKNOWN:   return "UNKNOWN";
    case BETTERINQ_CMD_QUEUED:    return "QUEUED";
    case BETTERINQ_CMD_COMPLETED: return "COMPLETED";
    case BETTERINQ_CMD_FAILED:    return "FAILED";
    default:                      return "INVALID";
    }
}

} // namespace tas
