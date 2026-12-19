#include "tas_capture_service.h"
#include "tas_telemetry.h"

#include <atomic>
#include <cassert>
#include <cstring>
#include <cstdio>
#include <cstddef>
#include <intrin.h>
#include <windows.h>

namespace tas::capture {
namespace {

SRWLOCK g_reg_lock = SRWLOCK_INIT;
std::atomic<CaptureSlotState> g_state{CaptureSlotState::EMPTY};
std::uint64_t g_next_token = 0ULL;
std::uint64_t g_active_token = 0ULL;
MhwTasCaptureCallbacksV1 g_slot{};
std::atomic<std::uint32_t> g_enabled{0U};
std::atomic<std::uint32_t> g_in_flight{0U};
thread_local bool tls_in_capture_cb = false;

bool __fastcall RegisterObserver(const MhwTasCaptureCallbacksV1* cbs,
                                 std::uint64_t* outToken) noexcept {
    constexpr std::size_t kLegacyCallbacksSize = offsetof(MhwTasCaptureCallbacksV1, onPreActiveTick);
    if (tls_in_capture_cb || !cbs || !outToken ||
        (cbs->structSize != kLegacyCallbacksSize &&
         cbs->structSize < sizeof(MhwTasCaptureCallbacksV1)) ||
        cbs->apiVersion != kMhwTasCaptureApiVersion) {
        return false;
    }

    AcquireSRWLockExclusive(&g_reg_lock);
    if (g_state.load(std::memory_order_seq_cst) != CaptureSlotState::EMPTY) {
        ReleaseSRWLockExclusive(&g_reg_lock);
        return false;
    }

    if (g_next_token == UINT64_MAX) {
        ReleaseSRWLockExclusive(&g_reg_lock);
        return false;
    }
    g_slot = {};
    std::memcpy(&g_slot, cbs, (cbs->structSize < sizeof(g_slot)) ?
        static_cast<std::size_t>(cbs->structSize) : sizeof(g_slot));
    g_active_token = ++g_next_token;
    g_state.store(CaptureSlotState::ACTIVE, std::memory_order_seq_cst);
    g_enabled.store(1U, std::memory_order_seq_cst);
    *outToken = g_active_token;
    ReleaseSRWLockExclusive(&g_reg_lock);
    return true;
}

bool __fastcall UnregisterObserver(std::uint64_t token) noexcept {
    if (tls_in_capture_cb || token == 0ULL) {
        return false;
    }

    AcquireSRWLockExclusive(&g_reg_lock);
    if (g_state.load(std::memory_order_seq_cst) != CaptureSlotState::ACTIVE ||
        token != g_active_token) {
        ReleaseSRWLockExclusive(&g_reg_lock);
        return false;
    }

    g_state.store(CaptureSlotState::UNREGISTERING, std::memory_order_seq_cst);
    g_enabled.store(0U, std::memory_order_seq_cst);
    while (g_in_flight.load(std::memory_order_seq_cst) != 0U) {
        _mm_pause();
    }
    g_slot = {};
    g_active_token = 0ULL;
    g_state.store(CaptureSlotState::EMPTY, std::memory_order_seq_cst);
    ReleaseSRWLockExclusive(&g_reg_lock);
    return true;
}

const MhwTasCaptureServiceV1 g_service_table{
    sizeof(MhwTasCaptureServiceV1),
    kMhwTasCaptureApiVersion,
    &RegisterObserver,
    &UnregisterObserver
};

class InFlightGuard {
public:
    InFlightGuard() noexcept : previousTls_(tls_in_capture_cb) {
        tls_in_capture_cb = true;
    }
    ~InFlightGuard() {
        tls_in_capture_cb = previousTls_;
        g_in_flight.fetch_sub(1U, std::memory_order_seq_cst);
    }
private:
    bool previousTls_;
};

template <typename Callback, typename... Args>
void Dispatch(Callback MhwTasCaptureCallbacksV1::* callbackMember, Args... args) noexcept {
    g_in_flight.fetch_add(1U, std::memory_order_seq_cst);
    InFlightGuard guard;
    if (g_enabled.load(std::memory_order_seq_cst) != 1U) {
        return;
    }
    const auto callback = g_slot.*callbackMember;
    if (callback) {
        callback(args..., g_slot.user);
    }
}

}

const MhwTasCaptureServiceV1* GetServiceTable() noexcept {
    return &g_service_table;
}

void ResetForInit() noexcept {
    AcquireSRWLockExclusive(&g_reg_lock);
    assert(g_in_flight.load(std::memory_order_seq_cst) == 0U);
    assert(g_enabled.load(std::memory_order_seq_cst) == 0U);
    g_slot = {};
    g_active_token = 0ULL;
    g_state.store(CaptureSlotState::EMPTY, std::memory_order_seq_cst);
    ReleaseSRWLockExclusive(&g_reg_lock);
}

bool InitAndRegisterHostService(const MhwRngHostApi* host, MhwRngPluginId selfId) noexcept {
    ResetForInit();
    const bool hasHostServiceRegistry = host != nullptr &&
        host->structSize >= offsetof(MhwRngHostApi, RegisterService) + sizeof(host->RegisterService) &&
        host->RegisterService != nullptr;
    if (!hasHostServiceRegistry) return true;
    return MhwRng_HostRegisterService(
        host, selfId, kMhwTasCaptureServiceName, kMhwTasCaptureApiVersion, GetServiceTable());
}

void SetNextTokenForTests(std::uint64_t nextTok) noexcept {
    AcquireSRWLockExclusive(&g_reg_lock);
    if (g_state.load(std::memory_order_seq_cst) == CaptureSlotState::EMPTY) g_next_token = nextTok;
    ReleaseSRWLockExclusive(&g_reg_lock);
}

void ShutdownAndUnregisterHostService(const MhwRngHostApi* host,
                                      MhwRngPluginId selfId) noexcept {
    if (host != nullptr) {
        MhwRng_HostUnregisterService(host, selfId, kMhwTasCaptureServiceName);
    }
    AcquireSRWLockExclusive(&g_reg_lock);
    g_state.store(CaptureSlotState::SHUTDOWN, std::memory_order_seq_cst);
    g_enabled.store(0U, std::memory_order_seq_cst);
    while (g_in_flight.load(std::memory_order_seq_cst) != 0U) {
        _mm_pause();
    }
    g_slot = {};
    g_active_token = 0ULL;
    ReleaseSRWLockExclusive(&g_reg_lock);
}

void DispatchPostMainMove(std::uintptr_t mhMain) noexcept {
    Dispatch(&MhwTasCaptureCallbacksV1::onPostMainMove, mhMain);
}

void DispatchPreActiveTick(std::uintptr_t mhMain) noexcept {
    Dispatch(&MhwTasCaptureCallbacksV1::onPreActiveTick, mhMain);
}

void DispatchPostCmdCtrl(std::uintptr_t cmdCtrl) noexcept {
    Dispatch(&MhwTasCaptureCallbacksV1::onPostCmdCtrl, cmdCtrl);
}

void DispatchPostMoveLine(std::uintptr_t sUnit, std::uint32_t lineIdx) noexcept {
    Dispatch(&MhwTasCaptureCallbacksV1::onPostMoveLine, sUnit, lineIdx);
}

void DispatchPostContacts(std::uintptr_t objCol) noexcept {
    Dispatch(&MhwTasCaptureCallbacksV1::onPostContacts, objCol);
}

CaptureSlotState GetStateForTests() noexcept {
    return g_state.load(std::memory_order_seq_cst);
}

std::uint32_t GetInFlightForTests() noexcept {
    return g_in_flight.load(std::memory_order_seq_cst);
}

bool IsInCaptureCallbackTlsForTests() noexcept {
    return tls_in_capture_cb;
}

namespace {
std::uint32_t FloatBitsA(float value) noexcept {
    std::uint32_t bits = 0U;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}
}

bool FormatCanonicalProfileAStateJson(const TasTelemetrySnapshot& s, std::uint64_t seed,
                                      std::uint64_t epoch, std::uint32_t mode, bool telemetryOk,
                                      char* outBuf, std::size_t outCap, std::size_t* outLen) noexcept {
    if (outLen != nullptr) *outLen = 0U;
    if (outBuf != nullptr && outCap > 0U) outBuf[0] = '\0';
    if (!telemetryOk || outBuf == nullptr || outCap == 0U || outLen == nullptr) return false;
    TasDesyncFingerprint fp{};
    BuildFingerprintFromSnapshot(s, fp);
    const std::uint32_t flags = 1U | (s.hasPlayer ? 2U : 0U) | (s.hasFatalis ? 4U : 0U);
    const int n = std::snprintf(outBuf, outCap,
        "{\"schema_version\":1,\"frame\":%u,\"valid_flags\":%u,\"rng_master_seed\":\"0x%016llX\",\"rng_epoch\":%llu,\"rng_mode\":%u,\"player\":{\"valid\":%u,\"pos_hex\":[\"0x%08X\",\"0x%08X\",\"0x%08X\"],\"quat_hex\":[\"0x%08X\",\"0x%08X\",\"0x%08X\",\"0x%08X\"],\"hp_hex\":\"0x%08X\",\"stam_hex\":\"0x%08X\",\"frostcraft_hex\":\"0x%08X\",\"act_set\":%d,\"act_id\":%d,\"act_time_hex\":\"0x%08X\",\"sharpness\":%d},\"fatalis\":{\"valid\":%u,\"pos_hex\":[\"0x%08X\",\"0x%08X\",\"0x%08X\"],\"quat_hex\":[\"0x%08X\",\"0x%08X\",\"0x%08X\",\"0x%08X\"],\"hp_hex\":\"0x%08X\",\"head_break_hp_hex\":\"0x%08X\",\"act_id\":%d,\"act_time_hex\":\"0x%08X\",\"phase\":%d,\"final_mode\":%d,\"head_break_count\":%d},\"fingerprint_hash32\":\"0x%08X\"}",
        s.frame, flags, static_cast<unsigned long long>(seed), static_cast<unsigned long long>(epoch), mode,
        static_cast<unsigned>(s.hasPlayer != 0U), FloatBitsA(s.plPos[0]),FloatBitsA(s.plPos[1]),FloatBitsA(s.plPos[2]),
        FloatBitsA(s.plQuat[0]),FloatBitsA(s.plQuat[1]),FloatBitsA(s.plQuat[2]),FloatBitsA(s.plQuat[3]),
        FloatBitsA(s.plCurHp),FloatBitsA(s.plCurStamina),FloatBitsA(s.frostcraftGauge),s.plActSet,s.plActId,
        FloatBitsA(s.plActTime),s.plSharpness, static_cast<unsigned>(s.hasFatalis != 0U),
        FloatBitsA(s.emPos[0]),FloatBitsA(s.emPos[1]),FloatBitsA(s.emPos[2]),
        FloatBitsA(s.emQuat[0]),FloatBitsA(s.emQuat[1]),FloatBitsA(s.emQuat[2]),FloatBitsA(s.emQuat[3]),
        FloatBitsA(s.emCurHp),FloatBitsA(s.emHeadBreakCurHp),s.emActId,FloatBitsA(s.emActTime),
        s.emPhase,s.emFinalMode,s.emHeadBreakCount,fp.stateHash32);
    if (n < 0 || static_cast<std::size_t>(n) >= outCap) { outBuf[0]='\0'; return false; }
    *outLen = static_cast<std::size_t>(n);
    return true;
}

bool DumpCanonicalProfileAStateJsonSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd,
                                       const MhwRngHostApi* host, const char* outPath) noexcept {
    if (!outPath || !*outPath) return false;
    TasTelemetrySnapshot snap{};
    const bool ok = tas::CollectTelemetrySEH(exeBase, exeEnd, 0U, 0U, 0U, snap, 60.0f);
    snap.frame = (snap.hasQuestTimer != 0U) ? static_cast<std::uint32_t>(snap.questElapsedTicks) : 0U;
    const std::uint64_t seed = (host && host->GetMasterSeed) ? host->GetMasterSeed() : 0ULL;
    const std::uint64_t epoch = (host && host->GetEpoch) ? host->GetEpoch() : 0ULL;
    const std::uint32_t mode = (host && host->GetEngineMode) ? host->GetEngineMode() : 0U;
    char json[2048]{};
    std::size_t length = 0U;
    if (!ok || !FormatCanonicalProfileAStateJson(snap,seed,epoch,mode,ok,json,sizeof(json),&length)) return false;
    FILE* file = nullptr;
    if (fopen_s(&file,outPath,"wb") != 0 || !file) return false;
    const bool wrote = std::fwrite(json,1U,length,file) == length;
    const bool closed = std::fclose(file) == 0;
    return wrote && closed;
}

} // namespace tas::capture

namespace tas {


} // namespace tas


