// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 45
//  Gate 0 (S0.1) Wave 3 Card A6:
//  TAS capture service ABI / MhwRngServiceGuard compatibility,
//  registration validation + lifecycle, four dispatchers + value-copy
//  isolation, reentrancy/TLS rejection, wrong-token isolation,
//  SHUTDOWN -> ResetForInit reload, and multi-threaded Dekker drain stress.
// ============================================================================
#include "test_common.h"
#include "mhw_rng_api.h"
#include "mhw_tas_capture_api.h"
#include "tas_capture_service.h"
#include "tas_telemetry.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <intrin.h>
#include <memory>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

// ---- Compile-time ABI checks (Card A6) ----
namespace {

template <typename T>
struct ServiceGuardCompatible45 : std::integral_constant<bool,
    std::is_standard_layout_v<T> &&
    std::is_trivially_copyable_v<T> &&
    std::is_same_v<decltype(std::declval<const T&>().structSize), std::uint32_t> &&
    std::is_same_v<decltype(std::declval<const T&>().apiVersion), std::uint32_t> &&
    (sizeof(T) >= kMhwTasCaptureServiceV1MinSize)> {};

static_assert(ServiceGuardCompatible45<MhwTasCaptureServiceV1>::value,
              "MhwTasCaptureServiceV1 must be compatible with MhwRngServiceGuard");
static_assert(sizeof(MhwTasCaptureCallbacksV1) == 56U);
static_assert(sizeof(MhwTasCaptureServiceV1) == 24U);
static_assert(alignof(MhwTasCaptureServiceV1) <= 8U,
              "MhwTasCaptureServiceV1 alignment must fit #pragma pack(8)");
static_assert(kMhwTasCaptureApiVersion == 1U, "Capture API version must be 1");
static_assert(kMhwTasCaptureInvalidToken == 0ULL, "Invalid token must be 0");

static_assert(MhwTasCapture_IsWhitelistMoveLine(6U),  "Move line 6 must be whitelisted");
static_assert(MhwTasCapture_IsWhitelistMoveLine(8U),  "Move line 8 must be whitelisted");
static_assert(MhwTasCapture_IsWhitelistMoveLine(10U), "Move line 10 must be whitelisted");
static_assert(MhwTasCapture_IsWhitelistMoveLine(14U), "Move line 14 must be whitelisted");
static_assert(!MhwTasCapture_IsWhitelistMoveLine(0U),  "Move line 0 must NOT be whitelisted");
static_assert(!MhwTasCapture_IsWhitelistMoveLine(1U),  "Move line 1 must NOT be whitelisted");
static_assert(!MhwTasCapture_IsWhitelistMoveLine(7U),  "Move line 7 must NOT be whitelisted");
static_assert(!MhwTasCapture_IsWhitelistMoveLine(9U),  "Move line 9 must NOT be whitelisted");
static_assert(!MhwTasCapture_IsWhitelistMoveLine(15U), "Move line 15 must NOT be whitelisted");
static_assert(!MhwTasCapture_IsWhitelistMoveLine(19U), "Move line 19 must NOT be whitelisted");
static_assert(!MhwTasCapture_IsWhitelistMoveLine(34U), "Move line 34 must NOT be whitelisted");
static_assert(!MhwTasCapture_IsWhitelistMoveLine(63U), "Move line 63 must NOT be whitelisted");

constexpr std::uint64_t kSentinelToken45 = 0xA6A6A6A6ULL;
constexpr std::uintptr_t kMhMain45   = 0x140112233ULL;
constexpr std::uintptr_t kCmdCtrl45  = 0x140445566ULL;
constexpr std::uintptr_t kUnit45     = 0x140778899ULL;
constexpr std::uint32_t  kLineIdx45  = 12345U;
constexpr std::uintptr_t kObjCol45   = 0x140CCDDEEULL;
constexpr std::uint32_t  kStressTagMagic45 = 0x45343554U;

struct DispatchProbe45 {
    std::uintptr_t lastMain     = 0U;
    std::uintptr_t lastCmdCtrl  = 0U;
    std::uintptr_t lastUnit     = 0U;
    std::uint32_t  lastLineIdx  = 0U;
    std::uintptr_t lastObjCol   = 0U;
    void*          lastUser     = nullptr;
    std::uint32_t  mainCalls    = 0U;
    std::uint32_t  preTickCalls = 0U;
    std::uintptr_t lastPreTick  = 0U;
    std::uint32_t  cmdCtrlCalls = 0U;
    std::uint32_t  moveLineCalls = 0U;
    std::uint32_t  contactsCalls = 0U;
    std::uint32_t  totalCalls   = 0U;
};

void __fastcall Probe_OnPostMainMove45(std::uintptr_t mhMain, void* user) {
    auto* p = static_cast<DispatchProbe45*>(user);
    if (!p) return;
    ++p->mainCalls;
    ++p->totalCalls;
    p->lastMain = mhMain;
    p->lastUser = user;
}

void __fastcall Probe_OnPreActiveTick45(std::uintptr_t mhMain, void* user) {
    auto* p = static_cast<DispatchProbe45*>(user);
    if (!p) return;
    ++p->preTickCalls;
    p->lastPreTick = mhMain;
    p->lastUser = user;
}

void __fastcall Probe_OnPostCmdCtrl45(std::uintptr_t cmdCtrl, void* user) {
    auto* p = static_cast<DispatchProbe45*>(user);
    if (!p) return;
    ++p->cmdCtrlCalls;
    ++p->totalCalls;
    p->lastCmdCtrl = cmdCtrl;
    p->lastUser = user;
}

void __fastcall Probe_OnPostMoveLine45(std::uintptr_t sUnit, std::uint32_t lineIdx, void* user) {
    auto* p = static_cast<DispatchProbe45*>(user);
    if (!p) return;
    ++p->moveLineCalls;
    ++p->totalCalls;
    p->lastUnit = sUnit;
    p->lastLineIdx = lineIdx;
    p->lastUser = user;
}

void __fastcall Probe_OnPostContacts45(std::uintptr_t objCol, void* user) {
    auto* p = static_cast<DispatchProbe45*>(user);
    if (!p) return;
    ++p->contactsCalls;
    ++p->totalCalls;
    p->lastObjCol = objCol;
    p->lastUser = user;
}

void __fastcall Poison_OnPostMainMove45(std::uintptr_t, void* user) {
    if (auto* p = static_cast<DispatchProbe45*>(user)) ++p->totalCalls;
}

void __fastcall Poison_OnPostCmdCtrl45(std::uintptr_t, void* user) {
    if (auto* p = static_cast<DispatchProbe45*>(user)) ++p->totalCalls;
}

void __fastcall Poison_OnPostMoveLine45(std::uintptr_t, std::uint32_t, void* user) {
    if (auto* p = static_cast<DispatchProbe45*>(user)) ++p->totalCalls;
}

void __fastcall Poison_OnPostContacts45(std::uintptr_t, void* user) {
    if (auto* p = static_cast<DispatchProbe45*>(user)) ++p->totalCalls;
}

void FillCallbacks45(MhwTasCaptureCallbacksV1& cbs, void* user) {
    cbs = {};
    cbs.structSize      = sizeof(MhwTasCaptureCallbacksV1);
    cbs.apiVersion      = kMhwTasCaptureApiVersion;
    cbs.onPostMainMove  = &Probe_OnPostMainMove45;
    cbs.onPostCmdCtrl   = &Probe_OnPostCmdCtrl45;
    cbs.onPostMoveLine  = &Probe_OnPostMoveLine45;
    cbs.onPostContacts  = &Probe_OnPostContacts45;
    cbs.user            = user;
    cbs.onPreActiveTick = &Probe_OnPreActiveTick45;
}

// ---- Fake host for MhwRngServiceGuard<MhwTasCaptureServiceV1> compatibility ----
std::atomic<std::uint32_t> g_s45GuardAcquireCalls{0U};
std::atomic<std::uint32_t> g_s45GuardReleaseCalls{0U};

MhwRngServiceLease __fastcall FakeAcquireCaptureService45(const char* serviceName,
                                                          std::uint32_t minVersion,
                                                          MhwRngServiceInfo* outInfo) {
    if (!serviceName || !outInfo) return kMhwRngInvalidLease;
    if (std::strcmp(serviceName, kMhwTasCaptureServiceName) != 0 ||
        minVersion > kMhwTasCaptureApiVersion) {
        return kMhwRngInvalidLease;
    }
    g_s45GuardAcquireCalls.fetch_add(1U, std::memory_order_relaxed);
    outInfo->structSize = sizeof(MhwRngServiceInfo);
    outInfo->version    = kMhwTasCaptureApiVersion;
    outInfo->ownerId    = 45U;
    outInfo->reserved   = 0U;
    outInfo->name       = kMhwTasCaptureServiceName;
    outInfo->apiTable   = tas::capture::GetServiceTable();
    return 4501ULL;
}

void __fastcall FakeReleaseCaptureService45(MhwRngServiceLease lease) {
    if (lease == 4501ULL) {
        g_s45GuardReleaseCalls.fetch_add(1U, std::memory_order_relaxed);
    }
}

// ---- Reentrancy probe ----
struct ReentryCtx45 {
    const MhwTasCaptureServiceV1* svc = nullptr;
    std::uint64_t token = 0ULL;
    MhwTasCaptureCallbacksV1 otherCbs{};
    bool registerResult = true;
    bool unregisterResult = true;
    bool tlsInside = false;
    std::uint32_t calls = 0U;
    std::uintptr_t lastMain = 0U;
    std::uint64_t tmpToken = kSentinelToken45;
};

void __fastcall Reentrant_OnPostMainMove45(std::uintptr_t mhMain, void* user) {
    auto* ctx = static_cast<ReentryCtx45*>(user);
    if (!ctx) return;
    ++ctx->calls;
    ctx->lastMain = mhMain;
    ctx->tlsInside = tas::capture::IsInCaptureCallbackTlsForTests();
    ctx->tmpToken = kSentinelToken45;
    ctx->registerResult = ctx->svc->registerObserver(&ctx->otherCbs, &ctx->tmpToken);
    ctx->unregisterResult = ctx->svc->unregisterObserver(ctx->token);
}

// ---- Multi-threaded Dekker drain stress state ----
struct StressTag45 {
    std::uint32_t magic = kStressTagMagic45;
    std::uint32_t cycle = 0U;
    std::atomic<std::uint32_t> poisoned{0U};
};

std::atomic<std::uint32_t> g_s45DispatcherStop{0U};
std::atomic<std::uint32_t> g_s45BarrierArmed{0U};
std::atomic<std::uint32_t> g_s45BarrierEntered{0U};
std::atomic<std::uint32_t> g_s45BarrierHeld{0U};
std::atomic<std::uint32_t> g_s45BarrierRelease{0U};
std::atomic<std::uint64_t> g_s45UseAfterUnregister{0U};
std::atomic<std::uint64_t> g_s45MainMoveCallbacks{0U};
std::atomic<std::uint64_t> g_s45NullUserCallbacks{0U};

void __fastcall Stress_OnPostMainMove45(std::uintptr_t, void* user) {
    if (!user) {
        g_s45NullUserCallbacks.fetch_add(1U, std::memory_order_relaxed);
        return;
    }
    auto* tag = static_cast<StressTag45*>(user);
    if (tag->magic != kStressTagMagic45 ||
        tag->poisoned.load(std::memory_order_acquire) != 0U) {
        g_s45UseAfterUnregister.fetch_add(1U, std::memory_order_seq_cst);
        return;
    }
    g_s45MainMoveCallbacks.fetch_add(1U, std::memory_order_relaxed);
    if (g_s45BarrierArmed.load(std::memory_order_acquire) == 0U) {
        return;
    }
    std::uint32_t expected = 0U;
    if (g_s45BarrierEntered.compare_exchange_strong(expected, 1U,
                                                    std::memory_order_acq_rel,
                                                    std::memory_order_acquire)) {
        g_s45BarrierHeld.store(1U, std::memory_order_seq_cst);
        const auto start = std::chrono::steady_clock::now();
        for (;;) {
            const auto elapsedUs = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - start).count();
            if (elapsedUs >= 2000) {
                if (g_s45BarrierRelease.load(std::memory_order_acquire) != 0U ||
                    elapsedUs >= 10000000) {
                    break;
                }
            }
            _mm_pause();
        }
        g_s45BarrierHeld.store(0U, std::memory_order_seq_cst);
    }
}

void __fastcall Stress_AttemptPostMainMove45(std::uintptr_t, void* user) {
    (void)user;
}

} // namespace

namespace {

bool Test45_GuardValidationDispatch(const MhwTasCaptureServiceV1* table, std::uint64_t& lastToken) {
    tas::capture::ResetForInit();
    EXPECT(table != nullptr && table->registerObserver != nullptr && table->unregisterObserver != nullptr,
           "Test 45(0): capture service table is null or incomplete");
    EXPECT(table->structSize == sizeof(MhwTasCaptureServiceV1),
           "Test 45(0): service table structSize mismatch (got %u expected %u)",
           static_cast<unsigned int>(table->structSize),
           static_cast<unsigned int>(sizeof(MhwTasCaptureServiceV1)));
    EXPECT(table->apiVersion == kMhwTasCaptureApiVersion,
           "Test 45(0): service table apiVersion mismatch (got %u expected %u)",
           static_cast<unsigned int>(table->apiVersion),
           static_cast<unsigned int>(kMhwTasCaptureApiVersion));
    EXPECT(tas::capture::GetStateForTests() == tas::capture::CaptureSlotState::EMPTY &&
           tas::capture::GetInFlightForTests() == 0U,
           "Test 45(0): expected EMPTY / in_flight=0 after ResetForInit");

    // MhwRngServiceGuard<MhwTasCaptureServiceV1> compatibility through a fake host.
    MhwRngHostApi fakeHost{};
    fakeHost.apiVersion = kMhwRngApiVersion;
    fakeHost.structSize = sizeof(fakeHost);
    fakeHost.AcquireService = &FakeAcquireCaptureService45;
    fakeHost.ReleaseService = &FakeReleaseCaptureService45;
    g_s45GuardAcquireCalls.store(0U, std::memory_order_relaxed);
    g_s45GuardReleaseCalls.store(0U, std::memory_order_relaxed);
    {
        MhwRngServiceGuard<MhwTasCaptureServiceV1> guard(
            &fakeHost, kMhwTasCaptureServiceName, kMhwTasCaptureApiVersion,
            kMhwTasCaptureServiceV1MinSize);
        EXPECT(static_cast<bool>(guard) && guard.Get() == table,
               "Test 45(0): MhwRngServiceGuard failed to acquire capture service table");
        EXPECT(guard.Version() == kMhwTasCaptureApiVersion &&
               guard->structSize == sizeof(MhwTasCaptureServiceV1) &&
               guard->apiVersion == kMhwTasCaptureApiVersion,
               "Test 45(0): guard-visible structSize/apiVersion mismatch");
        EXPECT(guard->registerObserver == table->registerObserver &&
               guard->unregisterObserver == table->unregisterObserver,
               "Test 45(0): guard-visible service dispatch pointers mismatch");
        guard.Reset();
        EXPECT(!guard && g_s45GuardReleaseCalls.load(std::memory_order_relaxed) == 1U,
               "Test 45(0): MhwRngServiceGuard did not release acquired lease");
    }
    {
        MhwRngServiceGuard<MhwTasCaptureServiceV1> tooBig(
            &fakeHost, kMhwTasCaptureServiceName, kMhwTasCaptureApiVersion,
            sizeof(MhwTasCaptureServiceV1) + 1U);
        EXPECT(!tooBig && tooBig.Get() == nullptr,
               "Test 45(0): MhwRngServiceGuard accepted undersized capture table");
        EXPECT(g_s45GuardReleaseCalls.load(std::memory_order_relaxed) == 2U,
               "Test 45(0): guard did not release undersized table lease");
        MhwRngServiceGuard<MhwTasCaptureServiceV1> tooNew(
            &fakeHost, kMhwTasCaptureServiceName, kMhwTasCaptureApiVersion + 1U,
            kMhwTasCaptureServiceV1MinSize);
        EXPECT(!tooNew && tooNew.Get() == nullptr,
               "Test 45(0): MhwRngServiceGuard accepted unsupported API version");
    }

    // ---- (1) Validation, initial registration, duplicate rejection ----
    DispatchProbe45 validProbe{};
    MhwTasCaptureCallbacksV1 validCbs{};
    FillCallbacks45(validCbs, &validProbe);

    std::uint64_t outToken = kSentinelToken45;
    EXPECT(!table->registerObserver(nullptr, &outToken) && outToken == kSentinelToken45,
           "Test 45(1): registerObserver(nullptr, &token) must reject without touching token");
    EXPECT(!table->registerObserver(&validCbs, nullptr),
           "Test 45(1): registerObserver(&cbs, nullptr) must reject");
    EXPECT(!table->registerObserver(nullptr, nullptr),
           "Test 45(1): registerObserver(nullptr, nullptr) must reject");

    MhwTasCaptureCallbacksV1 badCbs = validCbs;
    const std::uint32_t rejectedStructSizes[] = {0U, 47U, 49U, 50U, 51U, 52U, 53U, 54U, 55U};
    for (const std::uint32_t rejectedSize : rejectedStructSizes) {
        badCbs = validCbs;
        badCbs.structSize = rejectedSize;
        outToken = kSentinelToken45;
        EXPECT(!table->registerObserver(&badCbs, &outToken) && outToken == kSentinelToken45,
               "Test 45(1): registerObserver must reject torn structSize=%u",
               rejectedSize);
    }
    badCbs = validCbs;
    badCbs.apiVersion = 0U;
    EXPECT(!table->registerObserver(&badCbs, &outToken) && outToken == kSentinelToken45,
           "Test 45(1): registerObserver must reject apiVersion=0");
    badCbs = validCbs;
    badCbs.apiVersion = kMhwTasCaptureApiVersion + 1U;
    EXPECT(!table->registerObserver(&badCbs, &outToken) && outToken == kSentinelToken45,
           "Test 45(1): registerObserver must reject apiVersion > current");
    EXPECT(tas::capture::GetStateForTests() == tas::capture::CaptureSlotState::EMPTY &&
           tas::capture::GetInFlightForTests() == 0U,
           "Test 45(1): rejected registrations must leave slot EMPTY and in_flight=0");

    MhwTasCaptureCallbacksV1 legacyCbs{};
    legacyCbs.structSize = 48U;
    legacyCbs.apiVersion = kMhwTasCaptureApiVersion;
    legacyCbs.user = nullptr;
    std::uint64_t legacyToken = 0ULL;
    EXPECT(table->registerObserver(&legacyCbs, &legacyToken),
           "Test 45(1): legacy 48-byte callbacks registration failed");
    EXPECT(legacyCbs.onPreActiveTick == nullptr,
           "Test 45(1): legacy 48-byte callbacks must leave onPreActiveTick null");
    tas::capture::DispatchPreActiveTick(kMhMain45);
    EXPECT(table->unregisterObserver(legacyToken),
           "Test 45(1): legacy callbacks unregister failed");

    std::uint64_t token1 = 0ULL;
    EXPECT(table->registerObserver(&validCbs, &token1),
           "Test 45(1): valid registerObserver failed");
    EXPECT(token1 != 0ULL && token1 > lastToken,
           "Test 45(1): token1 must be non-zero and monotonic (got %llu)",
           static_cast<unsigned long long>(token1));
    lastToken = token1;
    EXPECT(tas::capture::GetStateForTests() == tas::capture::CaptureSlotState::ACTIVE &&
           tas::capture::GetInFlightForTests() == 0U,
           "Test 45(1): slot not ACTIVE / in_flight=0 after registration");

    DispatchProbe45 dupProbe{};
    MhwTasCaptureCallbacksV1 dupCbs{};
    FillCallbacks45(dupCbs, &dupProbe);
    std::uint64_t dupToken = kSentinelToken45;
    EXPECT(!table->registerObserver(&dupCbs, &dupToken) && dupToken == kSentinelToken45,
           "Test 45(1): duplicate registerObserver while ACTIVE must return false");
    EXPECT(tas::capture::GetStateForTests() == tas::capture::CaptureSlotState::ACTIVE,
           "Test 45(1): duplicate register must leave state ACTIVE");

    // ---- (2) Four dispatchers, exact args/user, value-copy isolation ----
    tas::capture::DispatchPostMainMove(kMhMain45);
    EXPECT(validProbe.mainCalls == 1U && validProbe.lastMain == kMhMain45 &&
           validProbe.lastUser == &validProbe,
           "Test 45(2): DispatchPostMainMove exact args/user mismatch");
    tas::capture::DispatchPreActiveTick(kMhMain45 + 1ULL);
    EXPECT(validProbe.preTickCalls == 1U && validProbe.lastPreTick == kMhMain45 + 1ULL &&
           validProbe.lastUser == &validProbe,
           "Test 45(2): DispatchPreActiveTick exact args/user mismatch");
    EXPECT(validProbe.cmdCtrlCalls == 0U && validProbe.moveLineCalls == 0U &&
           validProbe.contactsCalls == 0U && dupProbe.totalCalls == 0U,
           "Test 45(2): DispatchPostMainMove invoked unexpected callbacks");

    tas::capture::DispatchPostCmdCtrl(kCmdCtrl45);
    EXPECT(validProbe.cmdCtrlCalls == 1U && validProbe.lastCmdCtrl == kCmdCtrl45 &&
           validProbe.lastUser == &validProbe,
           "Test 45(2): DispatchPostCmdCtrl exact args/user mismatch");
    tas::capture::DispatchPostMoveLine(kUnit45, kLineIdx45);
    EXPECT(validProbe.moveLineCalls == 1U && validProbe.lastUnit == kUnit45 &&
           validProbe.lastLineIdx == kLineIdx45 && validProbe.lastUser == &validProbe,
           "Test 45(2): DispatchPostMoveLine exact args/user mismatch");
    tas::capture::DispatchPostContacts(kObjCol45);
    EXPECT(validProbe.contactsCalls == 1U && validProbe.lastObjCol == kObjCol45 &&
           validProbe.lastUser == &validProbe,
           "Test 45(2): DispatchPostContacts exact args/user mismatch");
    EXPECT(validProbe.totalCalls == 4U && dupProbe.totalCalls == 0U,
           "Test 45(2): duplicate probe must never be invoked");

    // Mutate caller-local callbacks after registration: stored copy must stay isolated.
    DispatchProbe45 poisonProbe{};
    validCbs.onPostMainMove = &Poison_OnPostMainMove45;
    validCbs.onPostCmdCtrl  = &Poison_OnPostCmdCtrl45;
    validCbs.onPostMoveLine = &Poison_OnPostMoveLine45;
    validCbs.onPostContacts = &Poison_OnPostContacts45;
    validCbs.user           = &poisonProbe;
    validCbs.structSize     = 0U;
    validCbs.apiVersion     = kMhwTasCaptureApiVersion + 7U;

    tas::capture::DispatchPostMainMove(kMhMain45 + 1ULL);
    tas::capture::DispatchPostCmdCtrl(kCmdCtrl45 + 1ULL);
    tas::capture::DispatchPostMoveLine(kUnit45 + 1ULL, kLineIdx45 + 1U);
    tas::capture::DispatchPostContacts(kObjCol45 + 1ULL);
    EXPECT(validProbe.mainCalls == 2U && validProbe.lastMain == kMhMain45 + 1ULL &&
           validProbe.cmdCtrlCalls == 2U && validProbe.lastCmdCtrl == kCmdCtrl45 + 1ULL &&
           validProbe.moveLineCalls == 2U && validProbe.lastUnit == kUnit45 + 1ULL &&
           validProbe.lastLineIdx == kLineIdx45 + 1U &&
           validProbe.contactsCalls == 2U && validProbe.lastObjCol == kObjCol45 + 1ULL &&
           validProbe.lastUser == &validProbe,
           "Test 45(2): stored callbacks were corrupted by post-registration mutation");
    EXPECT(poisonProbe.totalCalls == 0U && dupProbe.totalCalls == 0U,
           "Test 45(2): post-registration mutated callbacks/user leaked into dispatch");

    // ---- (4) Wrong-token rejection, valid unregister -> EMPTY ----
    EXPECT(!table->unregisterObserver(kMhwTasCaptureInvalidToken),
           "Test 45(4): unregisterObserver(0) must return false");
    EXPECT(!table->unregisterObserver(token1 + 999ULL),
           "Test 45(4): unregisterObserver(token+999) must return false");
    EXPECT(tas::capture::GetStateForTests() == tas::capture::CaptureSlotState::ACTIVE &&
           tas::capture::GetInFlightForTests() == 0U,
           "Test 45(4): wrong-token unregister must keep observer ACTIVE");
    const std::uint32_t callsBeforeWrong = validProbe.mainCalls;
    tas::capture::DispatchPostMainMove(kMhMain45 + 2ULL);
    EXPECT(validProbe.mainCalls == callsBeforeWrong + 1U,
           "Test 45(4): observer stopped receiving dispatch after wrong-token unregister");

    EXPECT(table->unregisterObserver(token1),
           "Test 45(4): valid unregisterObserver(token1) must return true");
    EXPECT(tas::capture::GetStateForTests() == tas::capture::CaptureSlotState::EMPTY &&
           tas::capture::GetInFlightForTests() == 0U,
           "Test 45(4): slot not EMPTY / drained after valid unregister");
    EXPECT(!table->unregisterObserver(token1),
           "Test 45(4): second unregisterObserver(token1) must return false");
    const std::uint32_t callsAfterUnreg = validProbe.totalCalls;
    tas::capture::DispatchPostMainMove(kMhMain45 + 3ULL);
    tas::capture::DispatchPostCmdCtrl(kCmdCtrl45 + 3ULL);
    tas::capture::DispatchPostMoveLine(kUnit45 + 3ULL, kLineIdx45 + 3U);
    tas::capture::DispatchPostContacts(kObjCol45 + 3ULL);
    EXPECT(validProbe.totalCalls == callsAfterUnreg,
           "Test 45(4): dispatch invoked callbacks after unregister -> EMPTY");
    return true;
}

} // namespace

namespace {

bool Test45_Reentrancy(const MhwTasCaptureServiceV1* table, std::uint64_t& lastToken) {
    EXPECT(!tas::capture::IsInCaptureCallbackTlsForTests(),
           "Test 45(3): callback TLS flag must be false outside dispatch");
    ReentryCtx45 ctx{};
    ctx.svc = table;
    ctx.otherCbs = {};
    ctx.otherCbs.structSize = sizeof(MhwTasCaptureCallbacksV1);
    ctx.otherCbs.apiVersion = kMhwTasCaptureApiVersion;
    ctx.otherCbs.user = &ctx;

    MhwTasCaptureCallbacksV1 reCbs{};
    reCbs.structSize = sizeof(MhwTasCaptureCallbacksV1);
    reCbs.apiVersion = kMhwTasCaptureApiVersion;
    reCbs.onPostMainMove = &Reentrant_OnPostMainMove45;
    reCbs.user = &ctx;

    std::uint64_t token2 = 0ULL;
    EXPECT(table->registerObserver(&reCbs, &token2),
           "Test 45(3): registerObserver failed for reentrancy case");
    EXPECT(token2 != 0ULL && token2 > lastToken,
           "Test 45(3): token2 must be non-zero and monotonic");
    lastToken = token2;
    ctx.token = token2;

    std::atomic<bool> workerDone{false};
    std::atomic<bool> workerTlsAfter{true};
    std::thread worker([&]() {
        tas::capture::DispatchPostMainMove(kMhMain45 + 44ULL);
        workerTlsAfter.store(tas::capture::IsInCaptureCallbackTlsForTests(),
                             std::memory_order_seq_cst);
        workerDone.store(true, std::memory_order_seq_cst);
    });
    const std::uint64_t waitStart = ::GetTickCount64();
    while (!workerDone.load(std::memory_order_seq_cst) &&
           (::GetTickCount64() - waitStart) < 2000ULL) {
        ::Sleep(1U);
    }
    if (!workerDone.load(std::memory_order_seq_cst)) {
        worker.detach();
        EXPECT(false, "Test 45(3): reentrant register/unregister deadlocked inside callback");
    }
    worker.join();

    EXPECT(ctx.calls == 1U && ctx.lastMain == kMhMain45 + 44ULL,
           "Test 45(3): reentrancy probe callback did not run exactly once");
    EXPECT(ctx.tlsInside,
           "Test 45(3): IsInCaptureCallbackTlsForTests() must be true inside callback");
    EXPECT(!ctx.registerResult,
           "Test 45(3): registerObserver inside callback must return false");
    EXPECT(!ctx.unregisterResult,
           "Test 45(3): unregisterObserver inside callback must return false");
    EXPECT(ctx.tmpToken == kSentinelToken45,
           "Test 45(3): rejected reentrant registerObserver must not write outToken");
    EXPECT(!workerTlsAfter.load(std::memory_order_seq_cst) &&
           !tas::capture::IsInCaptureCallbackTlsForTests(),
           "Test 45(3): callback TLS flag leaked after dispatch");
    EXPECT(tas::capture::GetStateForTests() == tas::capture::CaptureSlotState::ACTIVE &&
           tas::capture::GetInFlightForTests() == 0U,
           "Test 45(3): reentrant attempts must not break active observer");

    EXPECT(table->unregisterObserver(token2),
           "Test 45(3): valid unregister after reentrancy test failed");
    EXPECT(tas::capture::GetStateForTests() == tas::capture::CaptureSlotState::EMPTY &&
           tas::capture::GetInFlightForTests() == 0U,
           "Test 45(3): slot not EMPTY after reentrancy test cleanup");
    return true;
}

bool Test45_ShutdownReload(const MhwTasCaptureServiceV1* table, std::uint64_t& lastToken) {
    DispatchProbe45 shutdownProbe{};
    MhwTasCaptureCallbacksV1 cbs{};
    FillCallbacks45(cbs, &shutdownProbe);
    std::uint64_t tokenBeforeShutdown = 0ULL;
    EXPECT(table->registerObserver(&cbs, &tokenBeforeShutdown),
           "Test 45(5): registerObserver before shutdown failed");
    EXPECT(tokenBeforeShutdown != 0ULL && tokenBeforeShutdown > lastToken,
           "Test 45(5): tokenBeforeShutdown must be non-zero and monotonic");
    lastToken = tokenBeforeShutdown;
    tas::capture::DispatchPostMainMove(kMhMain45 + 55ULL);
    EXPECT(shutdownProbe.mainCalls == 1U,
           "Test 45(5): observer not callable before shutdown");

    tas::capture::ShutdownAndUnregisterHostService(nullptr, 0U);
    EXPECT(tas::capture::GetStateForTests() == tas::capture::CaptureSlotState::SHUTDOWN,
           "Test 45(5): ShutdownAndUnregisterHostService did not enter SHUTDOWN");
    EXPECT(tas::capture::GetInFlightForTests() == 0U,
           "Test 45(5): SHUTDOWN must drain in_flight to 0");

    const std::uint32_t callsAtShutdown = shutdownProbe.mainCalls;
    tas::capture::DispatchPostMainMove(kMhMain45 + 56ULL);
    EXPECT(shutdownProbe.mainCalls == callsAtShutdown,
           "Test 45(5): dispatch invoked callback while SHUTDOWN");
    EXPECT(!table->unregisterObserver(tokenBeforeShutdown),
           "Test 45(5): unregisterObserver must reject while SHUTDOWN");

    std::uint64_t rejectedToken = kSentinelToken45;
    EXPECT(!table->registerObserver(&cbs, &rejectedToken) && rejectedToken == kSentinelToken45,
           "Test 45(5): registerObserver must reject while SHUTDOWN");
    EXPECT(tas::capture::GetStateForTests() == tas::capture::CaptureSlotState::SHUTDOWN &&
           tas::capture::GetInFlightForTests() == 0U,
           "Test 45(5): rejected registration must keep SHUTDOWN and in_flight=0");

    tas::capture::ResetForInit();
    EXPECT(tas::capture::GetStateForTests() == tas::capture::CaptureSlotState::EMPTY &&
           tas::capture::GetInFlightForTests() == 0U,
           "Test 45(5): ResetForInit after SHUTDOWN must return to EMPTY");

    DispatchProbe45 reloadProbe{};
    MhwTasCaptureCallbacksV1 reloadCbs{};
    FillCallbacks45(reloadCbs, &reloadProbe);
    std::uint64_t tokenAfterReset = 0ULL;
    EXPECT(table->registerObserver(&reloadCbs, &tokenAfterReset),
           "Test 45(5): registerObserver after ResetForInit failed");
    EXPECT(tokenAfterReset != 0ULL && tokenAfterReset > tokenBeforeShutdown &&
           tokenAfterReset != tokenBeforeShutdown && tokenAfterReset > lastToken,
           "Test 45(5): reload token must be monotonic and never collide (before=%llu after=%llu)",
           static_cast<unsigned long long>(tokenBeforeShutdown),
           static_cast<unsigned long long>(tokenAfterReset));
    lastToken = tokenAfterReset;
    EXPECT(tas::capture::GetStateForTests() == tas::capture::CaptureSlotState::ACTIVE,
           "Test 45(5): slot not ACTIVE after reload registration");
    tas::capture::DispatchPostMainMove(kMhMain45 + 57ULL);
    EXPECT(reloadProbe.mainCalls == 1U && reloadProbe.lastMain == kMhMain45 + 57ULL,
           "Test 45(5): reloaded observer did not receive dispatch");
    EXPECT(table->unregisterObserver(tokenAfterReset),
           "Test 45(5): unregisterObserver after reload failed");
    EXPECT(tas::capture::GetStateForTests() == tas::capture::CaptureSlotState::EMPTY &&
           tas::capture::GetInFlightForTests() == 0U,
           "Test 45(5): slot not EMPTY after reload cleanup");
    EXPECT(!table->unregisterObserver(tokenBeforeShutdown),
           "Test 45(5): stale pre-shutdown token must remain invalid after reload");
    return true;
}

} // namespace

namespace {

bool Test45_DekkerStress(const MhwTasCaptureServiceV1* table, std::uint64_t& lastToken) {
    constexpr std::uint32_t kStressCycles45 = 50U;
    g_s45DispatcherStop.store(0U, std::memory_order_seq_cst);
    g_s45BarrierArmed.store(0U, std::memory_order_seq_cst);
    g_s45BarrierEntered.store(0U, std::memory_order_seq_cst);
    g_s45BarrierHeld.store(0U, std::memory_order_seq_cst);
    g_s45BarrierRelease.store(0U, std::memory_order_seq_cst);
    g_s45UseAfterUnregister.store(0U, std::memory_order_seq_cst);
    g_s45MainMoveCallbacks.store(0U, std::memory_order_seq_cst);
    g_s45NullUserCallbacks.store(0U, std::memory_order_seq_cst);

    struct StressDispatcherGuard45 {
        std::thread thread;
        StressDispatcherGuard45() {
            thread = std::thread([]() {
                while (g_s45DispatcherStop.load(std::memory_order_acquire) == 0U) {
                    tas::capture::DispatchPostMainMove(kMhMain45 + 600ULL);
                    tas::capture::DispatchPreActiveTick(kMhMain45 + 600ULL);
                    _mm_pause();
                }
            });
        }
        ~StressDispatcherGuard45() {
            g_s45DispatcherStop.store(1U, std::memory_order_seq_cst);
            if (thread.joinable()) thread.join();
        }
    } dispatcher;

    struct CycleSync45 {
        std::atomic<std::uint32_t> unregisterResult{0U};
        std::atomic<std::uint32_t> unregisterReturned{0U};
        std::atomic<std::uint32_t> attemptIssued{0U};
        std::atomic<std::uint32_t> attemptSuccess{0U};
        std::atomic<std::uint64_t> attemptToken{0ULL};
        std::atomic<std::uint32_t> attemptBeforeUnregister{0U};
        std::atomic<std::uint64_t> attemptCount{0ULL};
    };

    std::vector<std::unique_ptr<StressTag45>> tags;
    tags.reserve(kStressCycles45);

    for (std::uint32_t cycle = 0U; cycle < kStressCycles45; ++cycle) {
        auto tag = std::make_unique<StressTag45>();
        tag->cycle = cycle;
        StressTag45* const tagPtr = tag.get();
        tags.push_back(std::move(tag));

        MhwTasCaptureCallbacksV1 cbs{};
        cbs.structSize      = sizeof(cbs);
        cbs.apiVersion      = kMhwTasCaptureApiVersion;
        cbs.onPostMainMove  = &Stress_OnPostMainMove45;
        cbs.user            = tagPtr;

        g_s45BarrierEntered.store(0U, std::memory_order_seq_cst);
        g_s45BarrierHeld.store(0U, std::memory_order_seq_cst);
        g_s45BarrierRelease.store(0U, std::memory_order_seq_cst);
        g_s45BarrierArmed.store(1U, std::memory_order_seq_cst);

        CycleSync45 sync{};
        std::uint64_t token = 0ULL;
        const bool registered = table->registerObserver(&cbs, &token);
        EXPECT(registered && token != 0ULL && token > lastToken,
               "Test 45(6): cycle %u registerObserver failed/non-monotonic (ok=%d tok=%llu last=%llu)",
               static_cast<unsigned int>(cycle), registered ? 1 : 0,
               static_cast<unsigned long long>(token),
               static_cast<unsigned long long>(lastToken));
        lastToken = token;

        bool barrierEntered = false;
        {
            const auto start = std::chrono::steady_clock::now();
            for (;;) {
                if (g_s45BarrierEntered.load(std::memory_order_acquire) != 0U &&
                    g_s45BarrierHeld.load(std::memory_order_seq_cst) != 0U) {
                    barrierEntered = true;
                    break;
                }
                if (std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - start).count() >= 3000) {
                    break;
                }
                _mm_pause();
            }
        }
        if (!barrierEntered) {
            g_s45BarrierRelease.store(1U, std::memory_order_seq_cst);
            g_s45BarrierArmed.store(0U, std::memory_order_seq_cst);
            table->unregisterObserver(token);
            EXPECT(false, "Test 45(6): cycle %u dispatcher never entered barrier callback",
                   static_cast<unsigned int>(cycle));
        }

        std::thread unregisterThread([&]() {
            const bool ok = table->unregisterObserver(token);
            if (ok) {
                tagPtr->poisoned.store(1U, std::memory_order_seq_cst);
            }
            sync.unregisterResult.store(ok ? 1U : 0U, std::memory_order_seq_cst);
            sync.unregisterReturned.store(1U, std::memory_order_seq_cst);
        });

        std::thread registerAttemptThread([&]() {
            MhwTasCaptureCallbacksV1 attempt{};
            attempt.structSize      = sizeof(attempt);
            attempt.apiVersion      = kMhwTasCaptureApiVersion;
            attempt.onPostMainMove  = &Stress_AttemptPostMainMove45;
            attempt.user            = nullptr;
            for (;;) {
                if (sync.unregisterReturned.load(std::memory_order_acquire) != 0U) {
                    break;
                }
                std::uint64_t attemptTok = 0ULL;
                sync.attemptIssued.store(1U, std::memory_order_release);
                sync.attemptCount.fetch_add(1ULL, std::memory_order_relaxed);
                const bool ok = table->registerObserver(&attempt, &attemptTok);
                if (ok) {
                    const bool barrierStillHeld =
                        g_s45BarrierHeld.load(std::memory_order_seq_cst) != 0U;
                    bool unregisterDone =
                        sync.unregisterReturned.load(std::memory_order_seq_cst) != 0U;
                    if (!unregisterDone && !barrierStillHeld) {
                        const auto graceStart = std::chrono::steady_clock::now();
                        while (sync.unregisterReturned.load(std::memory_order_seq_cst) == 0U &&
                               std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now() - graceStart).count() < 500) {
                            _mm_pause();
                        }
                        unregisterDone =
                            sync.unregisterReturned.load(std::memory_order_seq_cst) != 0U;
                    }
                    if (barrierStillHeld || !unregisterDone) {
                        sync.attemptBeforeUnregister.fetch_add(1U, std::memory_order_seq_cst);
                    }
                    sync.attemptToken.store(attemptTok, std::memory_order_seq_cst);
                    sync.attemptSuccess.store(1U, std::memory_order_seq_cst);
                    return;
                }
                if (sync.unregisterReturned.load(std::memory_order_acquire) != 0U) {
                    break;
                }
                std::this_thread::yield();
            }
        });

        bool sawUnregistering = false;
        {
            const auto start = std::chrono::steady_clock::now();
            for (;;) {
                if (tas::capture::GetStateForTests() ==
                    tas::capture::CaptureSlotState::UNREGISTERING) {
                    sawUnregistering = true;
                    break;
                }
                if (std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - start).count() >= 3000) {
                    break;
                }
                _mm_pause();
            }
        }

        bool attemptIssued = false;
        {
            const auto start = std::chrono::steady_clock::now();
            for (;;) {
                if (sync.attemptIssued.load(std::memory_order_acquire) != 0U) {
                    attemptIssued = true;
                    break;
                }
                if (std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - start).count() >= 3000) {
                    break;
                }
                _mm_pause();
            }
        }

        // Hold the callback barrier ~1 ms while unregister drains and the concurrent
        // register attempt is in flight; register must NEVER win before unregister.
        bool registerSucceededDuringHold = false;
        bool stayedUnregistering = true;
        {
            const auto holdStart = std::chrono::steady_clock::now();
            while (std::chrono::duration_cast<std::chrono::microseconds>(
                       std::chrono::steady_clock::now() - holdStart).count() < 1000) {
                if (sync.attemptSuccess.load(std::memory_order_seq_cst) != 0U) {
                    registerSucceededDuringHold = true;
                }
                if (tas::capture::GetStateForTests() !=
                    tas::capture::CaptureSlotState::UNREGISTERING) {
                    stayedUnregistering = false;
                }
                _mm_pause();
            }
        }
        const std::uint32_t inFlightDuringHold = tas::capture::GetInFlightForTests();

        g_s45BarrierRelease.store(1U, std::memory_order_seq_cst);
        unregisterThread.join();
        registerAttemptThread.join();
        g_s45BarrierArmed.store(0U, std::memory_order_seq_cst);

        const bool attemptSucceeded = sync.attemptSuccess.load(std::memory_order_seq_cst) != 0U;
        bool attemptCleanupOk = true;
        if (attemptSucceeded) {
            const std::uint64_t stolenToken = sync.attemptToken.load(std::memory_order_seq_cst);
            attemptCleanupOk = stolenToken != 0ULL && table->unregisterObserver(stolenToken);
            if (stolenToken > lastToken) lastToken = stolenToken;
        }

        EXPECT(sawUnregistering,
               "Test 45(6): cycle %u unregisterObserver never entered UNREGISTERING",
               static_cast<unsigned int>(cycle));
        EXPECT(attemptIssued,
               "Test 45(6): cycle %u concurrent register attempt was never issued",
               static_cast<unsigned int>(cycle));
        EXPECT(stayedUnregistering,
               "Test 45(6): cycle %u state left UNREGISTERING while callback barrier held",
               static_cast<unsigned int>(cycle));
        EXPECT(inFlightDuringHold > 0U,
               "Test 45(6): cycle %u in_flight was 0 while callback barrier held",
               static_cast<unsigned int>(cycle));
        EXPECT(!registerSucceededDuringHold,
               "Test 45(6): cycle %u registerObserver succeeded during active drain",
               static_cast<unsigned int>(cycle));
        EXPECT(sync.unregisterResult.load(std::memory_order_seq_cst) == 1U,
               "Test 45(6): cycle %u unregisterObserver(token) returned false",
               static_cast<unsigned int>(cycle));
        EXPECT(sync.attemptBeforeUnregister.load(std::memory_order_seq_cst) == 0U,
               "Test 45(6): cycle %u registerObserver succeeded before unregisterObserver returned true",
               static_cast<unsigned int>(cycle));
        EXPECT(attemptCleanupOk,
               "Test 45(6): cycle %u failed to unregister a post-drain register attempt",
               static_cast<unsigned int>(cycle));
        EXPECT(tas::capture::GetStateForTests() == tas::capture::CaptureSlotState::EMPTY,
               "Test 45(6): cycle %u slot not EMPTY after cycle cleanup",
               static_cast<unsigned int>(cycle));
        EXPECT(g_s45UseAfterUnregister.load(std::memory_order_seq_cst) == 0ULL,
               "Test 45(6): cycle %u callback executed against poisoned user tag (count=%llu)",
               static_cast<unsigned int>(cycle),
               static_cast<unsigned long long>(
                   g_s45UseAfterUnregister.load(std::memory_order_seq_cst)));

        for (int spin = 0; spin < 200; ++spin) {
            _mm_pause();
            if (g_s45UseAfterUnregister.load(std::memory_order_seq_cst) != 0ULL) break;
        }
    }

    return true;
}

tas::TasTelemetrySnapshot MakeCanonicalProfileAGoldenSnapshot45() noexcept {
    tas::TasTelemetrySnapshot s{};
    s.frame = 600U;
    s.thkSeq = 17U;
    s.critSeq = 9U;
    s.hasPlayer = 1U;
    s.hasFatalis = 1U;
    s.hasMonster = 1U;
    s.emHeadTenderized = 1U;
    s.isInvuln = 1U;
    s.plPos[0] = 12.5f;
    s.plPos[1] = 3.25f;
    s.plPos[2] = -7.75f;
    s.plQuat[0] = 0.0f;
    s.plQuat[1] = 0.5f;
    s.plQuat[2] = -0.25f;
    s.plQuat[3] = 0.75f;
    s.plActSet = 2;
    s.plActId = 42;
    s.plActTime = 0.375f;
    s.plSharpness = 350;
    s.gsChargeLevel = 2;
    s.gsChargeTimer = 1.25f;
    s.plCurHp = 187.5f;
    s.plCurStamina = 132.25f;
    s.frostcraftGauge = 62.5f;
    s.hitstopState = 1;
    s.emPos[0] = 10.0f;
    s.emPos[1] = 2.5f;
    s.emPos[2] = -12.5f;
    s.emQuat[0] = 0.0f;
    s.emQuat[1] = 0.25f;
    s.emQuat[2] = -0.5f;
    s.emQuat[3] = 1.0f;
    s.emCurHp = 66000.0f;
    s.emHeadBreakCurHp = 13500.0f;
    s.emActId = 107;
    s.emActTime = 1.5f;
    s.emPhase = 2;
    s.emFinalMode = 1;
    s.emHeadBreakCount = 1;
    s.emHeadFlinchCurHp = 4500.0f;
    s.hasQuestTimer = 1U;
    s.questElapsedTicks = 36000;
    s.questTickAccum = 0.5f;
    return s;
}

} // namespace

bool __fastcall FailRegisterService45(MhwRngPluginId, const char*, std::uint32_t, const void*) { return false; }

void __fastcall FakeMainMoveNoTiming45(std::uintptr_t) {}
void __fastcall FakeMainMoveWithTiming45(std::uintptr_t mhMain) {
    tas::TasEngine::Instance().InvokeOnMainUpdateTimingForTest(mhMain);
}
void __fastcall FakeMainUpdateTiming45(std::uintptr_t) {}

bool Test45_NewFixes() {
    const tas::TasTelemetrySnapshot snap = MakeCanonicalProfileAGoldenSnapshot45();
    tas::TasDesyncFingerprint fp{};
    tas::BuildFingerprintFromSnapshot(snap, fp);
    EXPECT(fp.stateHash32 == 0x63201BAEU,
           "Test 45: canonical Profile A fingerprint mismatch: expected 0x63201BAE, got 0x%08X",
           fp.stateHash32);

    const std::string expected =
        "{\"schema_version\":1,\"frame\":600,\"valid_flags\":7,\"rng_master_seed\":\"0x0123456789ABCDEF\","
        "\"rng_epoch\":7,\"rng_mode\":2,\"player\":{\"valid\":1,\"pos_hex\":[\"0x41480000\",\"0x40500000\","
        "\"0xC0F80000\"],\"quat_hex\":[\"0x00000000\",\"0x3F000000\",\"0xBE800000\",\"0x3F400000\"],"
        "\"hp_hex\":\"0x433B8000\",\"stam_hex\":\"0x43044000\",\"frostcraft_hex\":\"0x427A0000\",\"act_set\":2,"
        "\"act_id\":42,\"act_time_hex\":\"0x3EC00000\",\"sharpness\":350},\"fatalis\":{\"valid\":1,"
        "\"pos_hex\":[\"0x41200000\",\"0x40200000\",\"0xC1480000\"],\"quat_hex\":[\"0x00000000\",\"0x3E800000\","
        "\"0xBF000000\",\"0x3F800000\"],\"hp_hex\":\"0x4780E800\",\"head_break_hp_hex\":\"0x4652F000\",\"act_id\":107,"
        "\"act_time_hex\":\"0x3FC00000\",\"phase\":2,\"final_mode\":1,\"head_break_count\":1},"
        "\"fingerprint_hash32\":\"0x63201BAE\"}";

    char json[2048]{};
    std::size_t length = 0U;
    EXPECT(tas::capture::FormatCanonicalProfileAStateJson(snap, 0x0123456789ABCDEFULL,
        7ULL, 2U, true, json, sizeof(json), &length), "Test 45: canonical state formatting failed");
    EXPECT(length == expected.size(),
           "Test 45: canonical Profile A JSON length mismatch: got %zu, expected %zu",
           length, expected.size());
    EXPECT(length > 0U && json[length] == '\0' && json[length - 1U] != '\n', "Test 45: JSON termination invalid");
    EXPECT(std::memcmp(json, expected.data(), length) == 0,
           "Test 45: canonical Profile A JSON differs from exact golden byte vector");
    EXPECT(std::strstr(json, "ptr") == nullptr && std::strstr(json, "host") == nullptr, "Test 45: forbidden pointer key present");
    std::printf("[PASS] Canonical Profile A JSON exact byte vector verified\n");
    EXPECT(!tas::capture::FormatCanonicalProfileAStateJson(snap, 0ULL, 0ULL, 0U, false,
        json, sizeof(json), &length), "Test 45: formatter accepted failed telemetry");

    {
        tas::capture::ResetForInit();
        const auto* timingTable = tas::capture::GetServiceTable();
    DispatchProbe45 timingProbe{};
    MhwTasCaptureCallbacksV1 timingCallbacks{};
    FillCallbacks45(timingCallbacks, &timingProbe);
    std::uint64_t timingToken = 0ULL;
    const bool timingRegistered = timingTable->registerObserver(&timingCallbacks, &timingToken);
    EXPECT(timingRegistered,
           "Test 45(R7-2): timing regression observer registration failed");

    auto& timingEngine = tas::TasEngine::Instance();
    bool savedInitialized = false;
    bool savedShuttingDown = false;
    timingEngine.SetLifecycleFlagsForTest(true, false, savedInitialized, savedShuttingDown);
    void* const savedMainMoveOrig = timingEngine.SwapHookOrigForTest(
        tas::addr::kHookSMhMainMove, reinterpret_cast<void*>(&FakeMainMoveNoTiming45));
    void* const savedMainUpdateOrig = timingEngine.SwapHookOrigForTest(
        tas::addr::kHookMainUpdateTiming, reinterpret_cast<void*>(&FakeMainUpdateTiming45));
    const bool savedMainMoveShuttingDown = timingEngine.SwapHookShuttingDownForTest(
        tas::addr::kHookSMhMainMove, false);
    const bool savedMainUpdateShuttingDown = timingEngine.SwapHookShuttingDownForTest(
        tas::addr::kHookMainUpdateTiming, false);

    struct TimingCleanup45 {
        tas::TasEngine& engine;
        const bool savedInitialized;
        const bool savedShuttingDown;
        void* const savedMainMoveOrig;
        void* const savedMainUpdateOrig;
        const bool savedMainMoveShuttingDown;
        const bool savedMainUpdateShuttingDown;
        const MhwTasCaptureServiceV1* const table;
        const std::uint64_t timingToken;
        const bool timingRegistered;

        ~TimingCleanup45() noexcept {
            if (timingRegistered) {
                (void)table->unregisterObserver(timingToken);
            }
            (void)engine.SwapHookOrigForTest(tas::addr::kHookSMhMainMove, savedMainMoveOrig);
            (void)engine.SwapHookOrigForTest(tas::addr::kHookMainUpdateTiming, savedMainUpdateOrig);
            (void)engine.SwapHookShuttingDownForTest(
                tas::addr::kHookSMhMainMove, savedMainMoveShuttingDown);
            (void)engine.SwapHookShuttingDownForTest(
                tas::addr::kHookMainUpdateTiming, savedMainUpdateShuttingDown);
            bool ignoredInit = false;
            bool ignoredShuttingDown = false;
            engine.SetLifecycleFlagsForTest(savedInitialized, savedShuttingDown,
                                            ignoredInit, ignoredShuttingDown);
            engine.SetInActiveSimTickForTest(false);
        }
    } cleanup{timingEngine, savedInitialized, savedShuttingDown,
              savedMainMoveOrig, savedMainUpdateOrig, savedMainMoveShuttingDown,
              savedMainUpdateShuttingDown, timingTable, timingToken, timingRegistered};

    tas::TasRewindPlaybackState restoredState{};
    timingEngine.CaptureRewindPlaybackStateForTest(restoredState);
    restoredState.inActiveSimTick = 1U;
    timingEngine.SetInActiveSimTickForTest(true);
    timingEngine.RestoreRewindPlaybackStateForTest(restoredState);
    EXPECT(!timingEngine.IsInActiveSimTickForTest(),
           "Test 45(R7-2): restore must clear inActiveSimTick despite ABI field=1");

    std::vector<std::uint8_t> fakeMhMain(0x200U, 0U);
    const std::uintptr_t fakeMain = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
    fakeMhMain[tas::addr::kOffMainPausedIdleFrame] = 1U;
    timingEngine.SetInActiveSimTickForTest(true);
    timingEngine.InvokeHookSMhMainMoveForTest(fakeMain);
    EXPECT(!timingEngine.IsInActiveSimTickForTest(),
           "Test 45(R7-2): OnSMhMainMovePre must clear active tick before paused dispatch");
    EXPECT(timingProbe.preTickCalls == 0U && timingProbe.mainCalls == 0U,
           "Test 45(R7-2): paused Hook_SMhMainMove emitted an orphan callback (pre=%u post=%u)",
           timingProbe.preTickCalls, timingProbe.mainCalls);

    (void)timingEngine.SwapHookOrigForTest(
        tas::addr::kHookSMhMainMove, reinterpret_cast<void*>(&FakeMainMoveWithTiming45));
    const auto runTimingIteration = [&](std::uint8_t idleFlag) {
        fakeMhMain[tas::addr::kOffMainPausedIdleFrame] = idleFlag;
        timingEngine.InvokeHookSMhMainMoveForTest(fakeMain);
    };
    runTimingIteration(0U);
    EXPECT(timingProbe.preTickCalls == 1U && timingProbe.mainCalls == 1U &&
               !timingEngine.IsInActiveSimTickForTest(),
           "Test 45(R7-2): active tick must bracket pre/post exactly once (pre=%u post=%u)",
           timingProbe.preTickCalls, timingProbe.mainCalls);
    const std::uint32_t preBeforePause = timingProbe.preTickCalls;
    const std::uint32_t postBeforePause = timingProbe.mainCalls;
    for (std::uint32_t pauseTick = 0U; pauseTick < 3U; ++pauseTick) {
        runTimingIteration(1U);
    }
    EXPECT(timingProbe.preTickCalls == preBeforePause && timingProbe.mainCalls == postBeforePause,
           "Test 45(R7-2): pause gap emitted callbacks (pre=%u post=%u)",
           timingProbe.preTickCalls - preBeforePause, timingProbe.mainCalls - postBeforePause);
    runTimingIteration(0U);
    runTimingIteration(0U);
    EXPECT(timingProbe.preTickCalls == timingProbe.mainCalls && timingProbe.preTickCalls == 3U &&
               !timingEngine.IsInActiveSimTickForTest(),
           "Test 45(R7-2): active pause-gap bracketing lost 1:1 pairing (pre=%u post=%u)",
           timingProbe.preTickCalls, timingProbe.mainCalls);
    }

    MhwRngHostApi host{};
    host.structSize = static_cast<std::uint32_t>(offsetof(MhwRngHostApi, RegisterService) + sizeof(host.RegisterService));
    host.RegisterService = &FailRegisterService45;
    EXPECT(!tas::capture::InitAndRegisterHostService(&host, 0U), "Test 45: failed host service registration was accepted");

    const auto* table = tas::capture::GetServiceTable();
    MhwTasCaptureCallbacksV1 callbacks{};
    callbacks.structSize = sizeof(callbacks);
    callbacks.apiVersion = kMhwTasCaptureApiVersion;
    std::uint64_t token = 0ULL;
    tas::capture::SetNextTokenForTests(UINT64_MAX);
    EXPECT(!table->registerObserver(&callbacks, &token), "Test 45: token exhaustion unexpectedly registered");
    EXPECT(tas::capture::GetStateForTests() == tas::capture::CaptureSlotState::EMPTY,
           "Test 45: exhausted registration changed slot state");
    tas::capture::SetNextTokenForTests(0ULL);
    return true;
}

bool Test_TasCaptureService() {
    if (!Test45_NewFixes()) return false;
    const MhwTasCaptureServiceV1* const svc = tas::capture::GetServiceTable();
    EXPECT(svc != nullptr, "Test 45: capture service table is null");
    EXPECT(svc != nullptr && svc->structSize == sizeof(MhwTasCaptureServiceV1),
           "Test 45: capture service structSize mismatch (got %u expected %u)",
           svc != nullptr ? static_cast<unsigned int>(svc->structSize) : 0U,
           static_cast<unsigned int>(sizeof(MhwTasCaptureServiceV1)));
    std::uint64_t lastToken = 0ULL;
    if (!Test45_GuardValidationDispatch(svc, lastToken)) return false;
    if (!Test45_Reentrancy(svc, lastToken)) return false;
    if (!Test45_ShutdownReload(svc, lastToken)) return false;
    if (!Test45_DekkerStress(svc, lastToken)) return false;

    EXPECT(tas::capture::GetStateForTests() == tas::capture::CaptureSlotState::EMPTY,
           "Test 45(6): slot not EMPTY after stress dispatcher stopped");
    EXPECT(tas::capture::GetInFlightForTests() == 0U,
           "Test 45(6): in_flight not 0 after stress dispatcher stopped");
    EXPECT(g_s45UseAfterUnregister.load(std::memory_order_seq_cst) == 0ULL,
           "Test 45(6): useAfterUnregisterCount must be 0 across 50 cycles (got %llu)",
           static_cast<unsigned long long>(
               g_s45UseAfterUnregister.load(std::memory_order_seq_cst)));
    EXPECT(g_s45MainMoveCallbacks.load(std::memory_order_seq_cst) > 0ULL,
           "Test 45(6): stress dispatcher never invoked callback");
    EXPECT(g_s45NullUserCallbacks.load(std::memory_order_seq_cst) == 0ULL,
           "Test 45(6): unexpected null-user callback observed");

    std::printf("[PASS] TAS capture service ABI, registration lifecycle, 4 dispatchers, reentrancy, SHUTDOWN reload, and 50-cycle Dekker drain stress (useAfter=0) verified!\n");
    return true;
}
