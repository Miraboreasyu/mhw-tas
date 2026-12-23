// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test Module 46
//  Suite 69: Hub Warmup Homogeneous QuickReset (`hub_warmup_quickreset` across
//            Play / RerunTo / Verify10 / ResetToHub), Frame-0 `uEnemy`
//            Non-Destructive Inactive-Slot & Lazy-Collision Cleanup, and
//            Signed-ULP Hex Diagnostics + Playing Sub-mm ULP Drift Tolerance.
// ============================================================================
#include "test_common.h"

namespace {

std::vector<std::string> g_s46Logs;
std::vector<std::string> g_s46Chats;
std::mutex               g_s46Mx;

const char* __fastcall Fake_GetSubPluginDir46() {
    return "build\\test_tas_suite46_tmp";
}

void __cdecl Fake_Log46(MhwRngPluginId, const char* fmt, ...) {
    char buf[1024]{};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    std::lock_guard<std::mutex> lk(g_s46Mx);
    g_s46Logs.emplace_back(buf);
}

void __cdecl Fake_ChatPrintfAsync46(const char* fmt, ...) {
    char buf[1024]{};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    std::lock_guard<std::mutex> lk(g_s46Mx);
    g_s46Chats.emplace_back(buf);
}

void __fastcall Fake_ChatPrintAsync46(const char* msg) {
    if (!msg) return;
    std::lock_guard<std::mutex> lk(g_s46Mx);
    g_s46Chats.emplace_back(msg);
}

bool HasLog46(const char* needle) {
    std::lock_guard<std::mutex> lk(g_s46Mx);
    for (const auto& s : g_s46Logs) {
        if (s.find(needle) != std::string::npos) return true;
    }
    return false;
}

std::uint32_t CountLog46(const char* needle) {
    std::lock_guard<std::mutex> lk(g_s46Mx);
    std::uint32_t n = 0U;
    for (const auto& s : g_s46Logs) {
        if (s.find(needle) != std::string::npos) ++n;
    }
    return n;
}

std::uint32_t CountChat46(const char* needle) {
    std::lock_guard<std::mutex> lk(g_s46Mx);
    std::uint32_t n = 0U;
    for (const auto& s : g_s46Chats) {
        if (s.find(needle) != std::string::npos) ++n;
    }
    return n;
}

struct MockBiqState46 {
    BetterINQ_Status               status{};
    std::vector<BetterINQ_SetInfo> sets;
    std::uint32_t                  restartCalls    = 0U;
    std::uint32_t                  resetOnlyCalls  = 0U;
    std::uint32_t                  queueSetCalls   = 0U;
    std::int32_t                   lastRestartQid  = -1;
    std::int32_t                   lastRestartSet  = -99;
    std::uint32_t                  lastRestartFlgs = 0U;
    std::int32_t                   lastQueueSetId  = -99;
    std::uint64_t                  nextReqId       = 100ULL;
};

MockBiqState46 g_biq46{};

std::int32_t MockBiq69_Release(BetterINQ_Session) { return BETTERINQ_OK; }

std::int32_t MockBiq69_GetStatus(BetterINQ_Session, BetterINQ_Status* out) {
    if (!out) return BETTERINQ_ERR_INVALID_ARG;
    *out = g_biq46.status;
    out->structSize = sizeof(BetterINQ_Status);
    return BETTERINQ_OK;
}

std::int32_t MockBiq69_RequestRestart(BetterINQ_Session,
                                      const BetterINQ_RestartParams* params,
                                      std::uint64_t* outReqId) {
    ++g_biq46.restartCalls;
    g_biq46.lastRestartQid  = params ? params->questId : 0;
    g_biq46.lastRestartSet  = params ? params->setId : -99;
    g_biq46.lastRestartFlgs = params ? params->flags : 0U;
    g_biq46.status.restartStage = 1;
    if (outReqId) *outReqId = g_biq46.nextReqId++;
    return BETTERINQ_OK;
}

std::int32_t MockBiq69_RequestResetOnly(BetterINQ_Session, std::uint64_t* outReqId) {
    ++g_biq46.resetOnlyCalls;
    g_biq46.status.restartStage = 1;
    if (outReqId) *outReqId = g_biq46.nextReqId++;
    return BETTERINQ_OK;
}

std::int32_t MockBiq69_RequestQueueSet(BetterINQ_Session, std::int32_t setId, std::uint64_t* outReqId) {
    ++g_biq46.queueSetCalls;
    g_biq46.lastQueueSetId   = setId;
    g_biq46.status.activeSet = setId;
    if (outReqId) *outReqId = g_biq46.nextReqId++;
    return BETTERINQ_OK;
}

std::int32_t MockBiq69_ListSets(BetterINQ_Session,
                                BetterINQ_SetInfo* outArr,
                                std::uint32_t maxCount,
                                std::uint32_t* outTotal) {
    if (outTotal) *outTotal = static_cast<std::uint32_t>(g_biq46.sets.size());
    if (outArr && maxCount > 0U) {
        const std::uint32_t n = (g_biq46.sets.size() < maxCount)
                                  ? static_cast<std::uint32_t>(g_biq46.sets.size())
                                  : maxCount;
        for (std::uint32_t i = 0U; i < n; ++i) outArr[i] = g_biq46.sets[i];
    }
    return BETTERINQ_OK;
}

std::int32_t MockBiq69_GetCommandStatus(BetterINQ_Session,
                                        std::uint64_t /*reqId*/,
                                        BetterINQ_CommandStatus* out) {
    if (!out) return BETTERINQ_ERR_INVALID_ARG;
    std::memset(out, 0, sizeof(*out));
    out->structSize = sizeof(BetterINQ_CommandStatus);
    out->state      = BETTERINQ_CMD_COMPLETED;
    out->result     = BETTERINQ_OK;
    return BETTERINQ_OK;
}

float BitsToFloat46(std::uint32_t bits) noexcept {
    float v = 0.0f;
    std::memcpy(&v, &bits, sizeof(v));
    return v;
}

} // namespace

bool Test_HubWarmupQuickResetEnemyCleanupAndUlpTolerance() {
    std::printf("[TEST 69] Hub Warmup QuickReset (Play/Rerun/Verify/ResetToHub), F0 uEnemy Inactive-Slot Cleanup & Signed-ULP Tolerance...\n");
    tas::TasEngine::Instance().Shutdown();
    ScopedTempDir tmpGuard("build\\test_tas_suite46_tmp");

    // ========================================================================
    //  Part A: Plan C — Ordered Signed-ULP Helper, Hex Diff & Tolerance Policy
    // ========================================================================
    {
        std::int64_t ulp = 999;
        std::uint32_t eb = 1U, ab = 2U;
        EXPECT(tas::ComputeSignedFloatUlpDiff(0.0f, -0.0f, ulp, eb, ab) &&
               ulp == 0 && eb == 0U && ab == 0U,
               "Suite 69(A1): +0.0f vs -0.0f must canonicalize to 0 ULP & 0x00000000");

        // Exact F8346 plPos.x: 0x44E9C81F -> 0x44E9C822 (+3 ULP)
        const float fExpX = BitsToFloat46(0x44E9C81FU);
        const float fActX = BitsToFloat46(0x44E9C822U);
        EXPECT(tas::ComputeSignedFloatUlpDiff(fExpX, fActX, ulp, eb, ab) &&
               ulp == 3 && eb == 0x44E9C81FU && ab == 0x44E9C822U,
               "Suite 69(A2): expected +3 ULP for 0x44E9C81F->0x44E9C822, got %lld",
               static_cast<long long>(ulp));
        EXPECT(tas::ComputeSignedFloatUlpDiff(fActX, fExpX, ulp, eb, ab) && ulp == -3,
               "Suite 69(A2b): expected -3 ULP in reverse direction");

        // Negative direction & cross-zero sign boundary
        const float negOne     = BitsToFloat46(0xBF800000U); // -1.0f
        const float negOneMore = BitsToFloat46(0xBF800001U); // -1.00000012f
        EXPECT(tas::ComputeSignedFloatUlpDiff(negOne, negOneMore, ulp, eb, ab) && ulp == -1,
               "Suite 69(A3): -1.0f -> -1.00000012f must be -1 ULP, got %lld",
               static_cast<long long>(ulp));
        const float negSubMin = BitsToFloat46(0x80000001U);
        const float posSubMin = BitsToFloat46(0x00000001U);
        EXPECT(tas::ComputeSignedFloatUlpDiff(negSubMin, posSubMin, ulp, eb, ab) && ulp == 2,
               "Suite 69(A4): -denorm_min -> +denorm_min across 0 must be +2 ULP, got %lld",
               static_cast<long long>(ulp));

        // NaN and Inf rejection
        const float nanVal = std::numeric_limits<float>::quiet_NaN();
        const float infVal = std::numeric_limits<float>::infinity();
        EXPECT(!tas::ComputeSignedFloatUlpDiff(1.0f, nanVal, ulp, eb, ab) && ulp == 0 &&
               !tas::ComputeSignedFloatUlpDiff(infVal, 1.0f, ulp, eb, ab) && ulp == 0,
               "Suite 69(A5): NaN / Inf must be rejected");

        // Exact F8346 fingerprint comparison & hex message formatting
        tas::TasTelemetrySnapshot baseSnap{};
        baseSnap.frame             = 8346U;
        baseSnap.hasPlayer         = 1U;
        baseSnap.hasMonster        = 1U;
        baseSnap.hasFatalis        = 1U;
        baseSnap.hasQuestTimer     = 1U;
        baseSnap.questElapsedTicks = 2087;
        baseSnap.questTickAccum    = 0.25f;
        baseSnap.plPos[0]          = BitsToFloat46(0x44E9C81FU);
        baseSnap.plPos[1]          = BitsToFloat46(0x441185DEU);
        baseSnap.plPos[2]          = BitsToFloat46(0x45789C04U);
        baseSnap.plQuat[1]         = BitsToFloat46(0x3F4B1EE2U);
        baseSnap.plQuat[3]         = BitsToFloat46(0xBF1BD063U);
        baseSnap.plActSet          = 1;
        baseSnap.plActId           = 677;
        baseSnap.plActTime         = BitsToFloat46(0x3F0FFFFAU);
        baseSnap.plSharpness       = 90;
        baseSnap.plCurStamina      = 150.0f;
        baseSnap.emPos[0]          = 1414.97f;
        baseSnap.emPos[1]          = 11.81f;
        baseSnap.emPos[2]          = 4607.14f;
        baseSnap.emQuat[1]         = BitsToFloat46(0x3F76D729U);
        baseSnap.emQuat[3]         = BitsToFloat46(0x3E87BB5AU);
        baseSnap.emCurHp           = 65863.0f;
        baseSnap.emHeadBreakCurHp  = 13500.0f;
        baseSnap.emHeadFlinchCurHp = 4500.0f;
        baseSnap.emActId           = 23;
        baseSnap.emActTime         = 0.004167f;

        tas::TasTelemetrySnapshot f8346ActSnap = baseSnap;
        f8346ActSnap.plPos[0] = BitsToFloat46(0x44E9C822U); // +3 ULP
        f8346ActSnap.plPos[1] = BitsToFloat46(0x441185E1U); // +3 ULP
        f8346ActSnap.plPos[2] = BitsToFloat46(0x45789C05U); // +1 ULP

        tas::TasDesyncFingerprint expFp{}, actFp{};
        tas::BuildFingerprintFromSnapshot(baseSnap, expFp);
        tas::BuildFingerprintFromSnapshot(f8346ActSnap, actFp);

        tas::TasFingerprintDiff diff{};
        EXPECT(!tas::CompareFingerprints(expFp, actFp, diff),
               "Suite 69(A6): CompareFingerprints must remain strictly 0-ULP bit-exact");
        EXPECT(diff.cause == tas::TasDesyncCause::InputOrCamera &&
               std::strstr(diff.message, "44E9C81F,441185DE,45789C04->44E9C822,441185E1,45789C05") != nullptr &&
               std::strstr(diff.message, "ulp(+3,+3,+1)") != nullptr,
               "Suite 69(A6b): Sub-cm ULP diff must format hex + signed ULP, got: %s", diff.message);

        char ulpHex[512]{};
        const std::uint32_t ulpCnt = tas::FormatFingerprintUlpHexDiff(expFp, actFp, ulpHex, sizeof(ulpHex));
        EXPECT(ulpCnt == 4U &&
               std::strstr(ulpHex, "plPos.x=0x44E9C81F->0x44E9C822(ulp=+3") != nullptr &&
               std::strstr(ulpHex, "stateHash32=0x") != nullptr,
               "Suite 69(A7): FormatFingerprintUlpHexDiff unexpected (%u): %s", ulpCnt, ulpHex);
        EXPECT(tas::FormatFingerprintUlpHexDiff(expFp, expFp, ulpHex, sizeof(ulpHex)) == 0U &&
               std::strcmp(ulpHex, "<none>") == 0,
               "Suite 69(A7b): Identical fingerprints should format <none>");

        // IsBenignSubMmUlpDrift: positive WITHOUT refSnap (32-bit FNV-1a sub-field digest match)
        EXPECT(tas::IsBenignSubMmUlpDrift(diff, nullptr, &f8346ActSnap),
               "Suite 69(A8): F8346 (+3,+3,+1) ULP drift with matching sub-field digest must be accepted without refSnap");
        EXPECT(!tas::IsBenignSubMmUlpDrift(diff, nullptr, nullptr),
               "Suite 69(A8b): Missing actSnap must be rejected");

        // Positive WITH refSnap when plQuat also drifted by +4 ULP
        tas::TasTelemetrySnapshot quatDriftSnap = f8346ActSnap;
        quatDriftSnap.plQuat[1] = BitsToFloat46(0x3F4B1EE6U); // +4 ULP
        tas::TasDesyncFingerprint quatDriftFp{};
        tas::BuildFingerprintFromSnapshot(quatDriftSnap, quatDriftFp);
        tas::TasFingerprintDiff quatDiff{};
        EXPECT(!tas::CompareFingerprints(expFp, quatDriftFp, quatDiff), "Suite 69(A9): expected diff");
        EXPECT(!tas::IsBenignSubMmUlpDrift(quatDiff, nullptr, &quatDriftSnap),
               "Suite 69(A9a): Hidden plQuat drift without refSnap must be rejected (digest differs)");
        EXPECT(tas::IsBenignSubMmUlpDrift(quatDiff, &baseSnap, &quatDriftSnap),
               "Suite 69(A9b): Hidden +4 ULP plQuat drift alongside plPos WITH refSnap proving HP/stam/timer exact must be accepted");

        // Pure HashOnlySubtle (1-ULP plQuat without plPos/emPos/plActTime) & Frame-0 diffs MUST be rejected
        tas::TasTelemetrySnapshot pureQuatSnap = baseSnap;
        pureQuatSnap.plQuat[1] = BitsToFloat46(0x3F4B1EE3U); // +1 ULP quat only
        tas::TasDesyncFingerprint pureQuatFp{};
        tas::BuildFingerprintFromSnapshot(pureQuatSnap, pureQuatFp);
        tas::TasFingerprintDiff pureQuatDiff{};
        EXPECT(!tas::CompareFingerprints(expFp, pureQuatFp, pureQuatDiff) &&
               !tas::IsBenignSubMmUlpDrift(pureQuatDiff, &baseSnap, &pureQuatSnap),
               "Suite 69(A9c): Pure HashOnlySubtle quat-only leak must NEVER be masked");
        tas::TasFingerprintDiff f0Diff = diff;
        f0Diff.frame          = 0U;
        f0Diff.expected.frame = 0U;
        f0Diff.actual.frame   = 0U;
        EXPECT(!tas::IsBenignSubMmUlpDrift(f0Diff, nullptr, &f8346ActSnap),
               "Suite 69(A9d): Frame-0 spawn/barrier drift must NEVER be masked");

        // Negative cases: stamina diff, macro pos diff (+0.05f), discrete action diff, pure HashOnlySubtle without refSnap
        tas::TasTelemetrySnapshot stamSnap = baseSnap;
        stamSnap.plCurStamina = 125.0f;
        tas::TasDesyncFingerprint stamFp{};
        tas::BuildFingerprintFromSnapshot(stamSnap, stamFp);
        tas::TasFingerprintDiff stamDiff{};
        EXPECT(!tas::CompareFingerprints(expFp, stamFp, stamDiff), "Suite 69(A10): expected stam diff");
        EXPECT(!tas::IsBenignSubMmUlpDrift(stamDiff, nullptr, &stamSnap) &&
               !tas::IsBenignSubMmUlpDrift(stamDiff, &baseSnap, &stamSnap),
               "Suite 69(A10b): Stamina divergence must NEVER be accepted as benign ULP drift");

        // Verify that when expSnapOrNull != nullptr, full sub-field checks are NOT bypassed even on a colliding 32-bit hash
        tas::TasTelemetrySnapshot forgedActSnap = f8346ActSnap;
        forgedActSnap.plCurStamina = 111.0f;
        tas::TasFingerprintDiff forgedCollisionDiff = diff;
        forgedCollisionDiff.expected.stateHash32 = tas::ComputeFingerprintHash32(forgedCollisionDiff.expected, forgedActSnap);
        EXPECT(!tas::IsBenignSubMmUlpDrift(forgedCollisionDiff, &baseSnap, &forgedActSnap),
               "Suite 69(A10c): Direct sub-field check when expSnap != nullptr must catch forged hash collision");

        tas::TasTelemetrySnapshot macroSnap = baseSnap;
        macroSnap.plPos[0] += 0.05f;
        tas::TasDesyncFingerprint macroFp{};
        tas::BuildFingerprintFromSnapshot(macroSnap, macroFp);
        tas::TasFingerprintDiff macroDiff{};
        EXPECT(!tas::CompareFingerprints(expFp, macroFp, macroDiff), "Suite 69(A11): expected macro diff");
        EXPECT(std::strstr(macroDiff.message, "plPos(") != nullptr &&
               !tas::IsBenignSubMmUlpDrift(macroDiff, &baseSnap, &macroSnap),
               "Suite 69(A11b): +0.05f shift must retain legacy format & be rejected by ULP tolerance");
    }

    // ========================================================================
    //  Part B: Plan B — Frame-0 `uEnemy` Non-Destructive Inactive-Slot & Lazy-Coll Cleanup
    // ========================================================================
    {
        constexpr std::size_t kFakeImgSz = 0x05200000U;
        auto* fakeImg = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kFakeImgSz, MEM_RESERVE, PAGE_NOACCESS));
        EXPECT(fakeImg != nullptr, "Suite 69(B): VirtualAlloc failed");
        struct FreeGuard {
            void* p;
            ~FreeGuard() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); }
        } freeG{ fakeImg };

        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeImg);
        const auto exeEnd  = exeBase + kFakeImgSz;
        auto commit = [](std::uintptr_t addr) -> bool {
            return ::VirtualAlloc(reinterpret_cast<void*>(addr & ~0xFFFULL), 4096U,
                                  MEM_COMMIT, PAGE_READWRITE) != nullptr;
        };
        EXPECT(commit(exeBase + tas::addr::kRvaSEnemyPtr) &&
               commit(exeBase + tas::addr::kRvaCpAnimationLayerVft) &&
               commit(exeBase + tas::addr::kRvaMotionLayerVft) &&
               commit(exeBase + tas::addr::kRvaAnimationMotionVft),
               "Suite 69(B): commit pages failed");

        std::vector<std::uint8_t> fakeSEnemy(0x600U, 0U);
        std::vector<std::uint8_t> fakeAiEm0(0x200U, 0U);
        std::vector<std::uint8_t> fakeAiEm1Dup(0x200U, 0U);
        std::vector<std::uint8_t> fakeAiEm2Dead(0x200U, 0U);
        std::vector<std::uint8_t> fakeEmAlive(0x1000U, 0U);
        std::vector<std::uint8_t> fakeEmDead(0x1000U, 0U);
        std::vector<std::uint8_t> fakeAnimLayer(0xE300U, 0U);
        std::vector<std::uint8_t> fakeObjCol(0x5700U, 0U);
        std::vector<std::uint8_t> fakeLazyNode(0x100U, 0U);
        std::vector<std::uint8_t> fakeLazyIdx(0x40U, 0U);
        std::vector<std::uint8_t> fakePermNode(0x100U, 0U);
        std::vector<std::uint8_t> fakePermIdx(0x40U, 0U);

        const auto sEnemyPtr   = reinterpret_cast<std::uintptr_t>(fakeSEnemy.data());
        const auto ai0Ptr      = reinterpret_cast<std::uintptr_t>(fakeAiEm0.data());
        const auto ai1Ptr      = reinterpret_cast<std::uintptr_t>(fakeAiEm1Dup.data());
        const auto ai2Ptr      = reinterpret_cast<std::uintptr_t>(fakeAiEm2Dead.data());
        const auto emAlivePtr  = reinterpret_cast<std::uintptr_t>(fakeEmAlive.data());
        const auto emDeadPtr   = reinterpret_cast<std::uintptr_t>(fakeEmDead.data());
        const auto layerPtr    = reinterpret_cast<std::uintptr_t>(fakeAnimLayer.data());
        const auto objColPtr   = reinterpret_cast<std::uintptr_t>(fakeObjCol.data());
        const auto lazyNodePtr = reinterpret_cast<std::uintptr_t>(fakeLazyNode.data());
        const auto lazyIdxPtr  = reinterpret_cast<std::uintptr_t>(fakeLazyIdx.data());
        const auto permNodePtr = reinterpret_cast<std::uintptr_t>(fakePermNode.data());
        const auto permIdxPtr  = reinterpret_cast<std::uintptr_t>(fakePermIdx.data());

        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSEnemyPtr) = sEnemyPtr;
        *reinterpret_cast<std::uintptr_t*>(sEnemyPtr + tas::addr::kOffSEnemyList + 0U)  = ai0Ptr;
        *reinterpret_cast<std::uintptr_t*>(sEnemyPtr + tas::addr::kOffSEnemyList + 8U)  = ai1Ptr; // duplicate!
        *reinterpret_cast<std::uintptr_t*>(sEnemyPtr + tas::addr::kOffSEnemyList + 16U) = ai2Ptr; // dead!
        *reinterpret_cast<std::uintptr_t*>(ai0Ptr + tas::addr::kOffAiEmParent) = emAlivePtr;
        *reinterpret_cast<std::uintptr_t*>(ai1Ptr + tas::addr::kOffAiEmParent) = emAlivePtr;
        *reinterpret_cast<std::uintptr_t*>(ai2Ptr + tas::addr::kOffAiEmParent) = emDeadPtr;

        *reinterpret_cast<std::uint32_t*>(emAlivePtr + tas::addr::kOffUnitAliveFlags) = 0x0EU;
        *reinterpret_cast<std::uint32_t*>(emDeadPtr + tas::addr::kOffUnitAliveFlags)  = 0x00U;
        *reinterpret_cast<std::uintptr_t*>(emAlivePtr + tas::addr::kOffPlAnimLayer)   = layerPtr;
        *reinterpret_cast<std::uintptr_t*>(emAlivePtr + tas::addr::kOffModelPrimaryColl) = objColPtr;

        // Populate cpAnimationLayer with frameSkip=3, dtAccum=0.5f, Layer 0:
        //   ActSlot[0]: ACTIVE (motId = 306, overFrame = 0.125f, prevStep = 0.25f, mFrame = 1.5f) -> MUST STAY UNTOUCHED!
        //   ActSlot[1]: INACTIVE (motId = -1, overFrame = 0.25f, prevStep = 0.25f, eval=7, next=8) -> MUST BE CLEANED!
        const std::uintptr_t expLayerVft = exeBase + tas::addr::kRvaCpAnimationLayerVft;
        const std::uintptr_t expMlVft    = exeBase + tas::addr::kRvaMotionLayerVft;
        const std::uintptr_t expMotVft   = exeBase + tas::addr::kRvaAnimationMotionVft;
        *reinterpret_cast<std::uintptr_t*>(layerPtr) = expLayerVft;
        *reinterpret_cast<std::uint32_t*>(layerPtr + tas::addr::kOffAnimLayerFrameSkip) = 3U;
        *reinterpret_cast<float*>(layerPtr + tas::addr::kOffAnimLayerDtAccum)           = 0.5f;

        const std::uintptr_t ml0  = layerPtr + tas::addr::kOffAnimLayerArrayBase;
        *reinterpret_cast<std::uintptr_t*>(ml0) = expMlVft;
        const std::uintptr_t act0 = ml0 + tas::addr::kOffMotionLayerActSlots;
        const std::uintptr_t act1 = act0 + tas::addr::kAnimSlotStride;
        *reinterpret_cast<std::uintptr_t*>(act0) = expMotVft;
        *reinterpret_cast<std::uintptr_t*>(act1) = expMotVft;

        *reinterpret_cast<std::int16_t*>(act0 + tas::addr::kOffAnimSlotMotId)     = 306;
        *reinterpret_cast<float*>(act0 + tas::addr::kOffAnimSlotOverFrame)        = 0.125f;
        *reinterpret_cast<float*>(act0 + tas::addr::kOffAnimSlotPrevStep)         = 0.25f;
        *reinterpret_cast<float*>(act0 + tas::addr::kOffAnimSlotFrame)            = 1.5f;
        *reinterpret_cast<float*>(act0 + tas::addr::kOffAnimSlotPosDelta)         = 11.0f;

        *reinterpret_cast<std::int16_t*>(act1 + tas::addr::kOffAnimSlotMotId)     = -1;
        *reinterpret_cast<float*>(act1 + tas::addr::kOffAnimSlotOverFrame)        = 0.25f;
        *reinterpret_cast<float*>(act1 + tas::addr::kOffAnimSlotPrevStep)         = 0.25f;
        *reinterpret_cast<float*>(act1 + tas::addr::kOffAnimSlotRotDelta + 0U)    = 9.0f;
        *reinterpret_cast<float*>(act1 + tas::addr::kOffAnimSlotRotDelta + 12U)   = 9.0f;
        *reinterpret_cast<float*>(act1 + tas::addr::kOffAnimSlotPosDelta + 0U)    = 4.0f;
        *reinterpret_cast<float*>(act1 + tas::addr::kOffAnimSlotEvalFrame)        = 7.0f;
        *reinterpret_cast<float*>(act1 + tas::addr::kOffAnimSlotNextFrame)        = 8.0f;

        // Populate cpObjCollision with 1 inactive lazy node (linkId=5, isActive=0) and 1 permanent node (linkId=-1, isActive=0)
        std::uintptr_t nodePtrs[2] = { lazyNodePtr, permNodePtr };
        *reinterpret_cast<std::uintptr_t*>(objColPtr + tas::addr::kOffObjColOwnerUnit)  = emAlivePtr;
        *reinterpret_cast<std::uint32_t*>(objColPtr + tas::addr::kOffObjCollNodeCount)  = 2U;
        *reinterpret_cast<std::uintptr_t*>(objColPtr + tas::addr::kOffObjCollNodeArray) = reinterpret_cast<std::uintptr_t>(nodePtrs);
        *reinterpret_cast<std::uintptr_t*>(objColPtr + tas::addr::kOffObjColHitHistory) = lazyNodePtr;

        *reinterpret_cast<std::uintptr_t*>(lazyNodePtr + tas::addr::kOffCNodeParentColl) = objColPtr;
        *reinterpret_cast<std::uintptr_t*>(lazyNodePtr + tas::addr::kOffCNodeCollIndex)  = lazyIdxPtr;
        *reinterpret_cast<std::int32_t*>(lazyIdxPtr + tas::addr::kOffCollIndexLinkId)    = 5;
        *reinterpret_cast<std::uint8_t*>(lazyNodePtr + tas::addr::kOffCNodeIsActive)     = 0U;

        *reinterpret_cast<std::uintptr_t*>(permNodePtr + tas::addr::kOffCNodeParentColl) = objColPtr;
        *reinterpret_cast<std::uintptr_t*>(permNodePtr + tas::addr::kOffCNodeCollIndex)  = permIdxPtr;
        *reinterpret_cast<std::int32_t*>(permIdxPtr + tas::addr::kOffCollIndexLinkId)    = -1;
        *reinterpret_cast<std::uint8_t*>(permNodePtr + tas::addr::kOffCNodeIsActive)     = 0U;

        std::uint32_t emCnt = 0U, animRst = 0U, animNz = 0U, purged = 0U;
        EXPECT(tas::TasEngine::ResetActiveEnemiesF0StateForTest(exeBase, exeEnd, &emCnt, &animRst, &animNz, &purged),
               "Suite 69(B1): ResetActiveEnemiesF0StateForTest failed");
        EXPECT(emCnt == 1U && animRst == 1U && animNz == 1U && purged == 1U,
               "Suite 69(B2): expected em=1 animRst=1 nz=1 purged=1, got %u/%u/%u/%u",
               emCnt, animRst, animNz, purged);

        // Verify ACTIVE slot (motId=306), frameSkip, and dtAccum were NOT modified by even 1 bit!
        EXPECT(*reinterpret_cast<std::int16_t*>(act0 + tas::addr::kOffAnimSlotMotId) == 306 &&
               *reinterpret_cast<float*>(act0 + tas::addr::kOffAnimSlotOverFrame) == 0.125f &&
               *reinterpret_cast<float*>(act0 + tas::addr::kOffAnimSlotPrevStep) == 0.25f &&
               *reinterpret_cast<float*>(act0 + tas::addr::kOffAnimSlotFrame) == 1.5f &&
               *reinterpret_cast<float*>(act0 + tas::addr::kOffAnimSlotPosDelta) == 11.0f &&
               *reinterpret_cast<std::uint32_t*>(layerPtr + tas::addr::kOffAnimLayerFrameSkip) == 3U &&
               *reinterpret_cast<float*>(layerPtr + tas::addr::kOffAnimLayerDtAccum) == 0.5f,
               "Suite 69(B3): Active enemy motion slot / frameSkip / dtAccum was mutated!");

        // Verify INACTIVE slot (motId=-1) and lazy collision node were cleaned
        EXPECT(*reinterpret_cast<float*>(act1 + tas::addr::kOffAnimSlotOverFrame) == 0.0f &&
               *reinterpret_cast<float*>(act1 + tas::addr::kOffAnimSlotPrevStep) == 1.0f &&
               *reinterpret_cast<float*>(act1 + tas::addr::kOffAnimSlotRotDelta + 0U) == 0.0f &&
               *reinterpret_cast<float*>(act1 + tas::addr::kOffAnimSlotRotDelta + 12U) == 1.0f &&
               *reinterpret_cast<float*>(act1 + tas::addr::kOffAnimSlotPosDelta + 0U) == 0.0f &&
               *reinterpret_cast<float*>(act1 + tas::addr::kOffAnimSlotEvalFrame) == 0.0f &&
               *reinterpret_cast<float*>(act1 + tas::addr::kOffAnimSlotNextFrame) == 0.0f &&
               *reinterpret_cast<std::uint8_t*>(lazyNodePtr + tas::addr::kOffCNodeDestroyReq) == 1U &&
               *reinterpret_cast<std::uint8_t*>(permNodePtr + tas::addr::kOffCNodeDestroyReq) == 0U &&
               *reinterpret_cast<std::uintptr_t*>(objColPtr + tas::addr::kOffObjColHitHistory) == 0U,
               "Suite 69(B4): Inactive enemy slot or lazy collision node was not properly reset!");
    }

    // ========================================================================
    //  Part C: Plan A Two-Hop Hub Warmup (Play / ResetToHub / Verify10) & Plan C Live Playing Tolerance
    // ========================================================================
    {
        constexpr std::size_t kFakeImageSize = 0x05200000U;
        auto* fakeExe = static_cast<std::uint8_t*>(
            ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS));
        EXPECT(fakeExe != nullptr, "Suite 69(C): VirtualAlloc reserve failed");
        struct ExeGuard {
            void* p;
            ~ExeGuard() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); }
        } exeG{ fakeExe };

        const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
        const auto exeEnd  = exeBase + kFakeImageSize;
        auto commitPage = [](std::uintptr_t addr, DWORD prot) -> bool {
            return ::VirtualAlloc(reinterpret_cast<void*>(addr & ~0xFFFULL), 4096U, MEM_COMMIT, prot) != nullptr;
        };

        struct SynthStub46 { std::size_t epilogueLen; std::uint8_t epilogue[8]; };
        const SynthStub46 kStubs[tas::addr::kHookCount] = {
            { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5F, 0x41, 0x5E, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 4U, { 0x41, 0x5F, 0x5D, 0xC3 } }, { 3U, { 0x5F, 0x5D, 0xC3 } },
            { 8U, { 0x48, 0x83, 0xC4, 0x28, 0x41, 0x5F, 0x5B, 0xC3 } }, { 3U, { 0x5B, 0x5D, 0xC3 } },
            { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 7U, { 0xB0, 0x01, 0x41, 0x5D, 0x5E, 0x5B, 0xC3 } },
            { 3U, { 0xB0, 0x01, 0xC3 } }, { 5U, { 0x48, 0x83, 0xC4, 0x38, 0xC3 } },
            { 1U, { 0xC3 } }, { 5U, { 0x5F, 0x5E, 0x5B, 0x5D, 0xC3 } },
            { 3U, { 0xB0, 0x01, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 1U, { 0xC3 } }, { 6U, { 0x41, 0x5C, 0x5F, 0x5E, 0x5D, 0xC3 } },
            { 3U, { 0x5F, 0x5D, 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } }, { 1U, { 0xC3 } },
            { 8U, { 0x48, 0x83, 0xC4, 0x68, 0x41, 0x5D, 0x5E, 0xC3 } },
            { 3U, { 0xB0, 0x01, 0xC3 } }
        };
        for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
            const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
            const std::uintptr_t site = exeBase + sp.rva;
            EXPECT(commitPage(site, PAGE_EXECUTE_READWRITE), "Suite 69(C): commit hook %zu", i);
            std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
            if (i == 0U) {
                auto* tail = reinterpret_cast<std::uint8_t*>(site + sp.patchLen);
                tail[0] = 0xFFU; tail[1] = 0x25U;
                std::memset(tail + 2U, 0, 4U);
                const std::uint64_t bodyAddr = reinterpret_cast<std::uintptr_t>(&FakeMainUpdateTimingBody15);
                std::memcpy(tail + 6U, &bodyAddr, 8U);
            } else {
                const std::size_t len = (kStubs[i].epilogueLen > 0U) ? kStubs[i].epilogueLen : 1U;
                const std::uint8_t retByte = 0xC3U;
                std::memcpy(reinterpret_cast<void*>(site + sp.patchLen),
                            (kStubs[i].epilogueLen > 0U) ? kStubs[i].epilogue : &retByte, len);
            }
            ::FlushInstructionCache(::GetCurrentProcess(), reinterpret_cast<void*>(site), 32U);
        }

        const std::uint32_t singletonPages[] = {
            0x0500C000U, 0x0500E000U, 0x05013000U, 0x05123000U, 0x051C4000U, 0x051C5000U
        };
        for (std::uint32_t pg : singletonPages) {
            EXPECT(commitPage(exeBase + pg, PAGE_READWRITE), "Suite 69(C): commit singleton 0x%X", pg);
        }

        std::vector<std::uint8_t> fakeMhMain(0xB0000U, 0U);
        std::vector<std::uint8_t> fakeCamSys(0x1000U, 0U);
        std::vector<std::uint8_t> fakeCamUnit(0x2000U, 0U);
        std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
        std::vector<std::uint8_t> fakePlayer(0x14000U, 0U);
        std::vector<std::uint8_t> fakeSQuest(0x2B000U, 0U);
        std::vector<std::uint8_t> fakeCmdCtrl(0x1000U, 0U);
        std::vector<std::uint8_t> fakePad(0x2000U, 0U);
        std::vector<std::uint8_t> fakeKb(0x4000U, 0U);
        std::vector<std::uint8_t> fakeMouse(0x2000U, 0U);
        std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);

        const auto mhMainPtr  = reinterpret_cast<std::uintptr_t>(fakeMhMain.data());
        const auto camSysPtr  = reinterpret_cast<std::uintptr_t>(fakeCamSys.data());
        const auto camUnitPtr = reinterpret_cast<std::uintptr_t>(fakeCamUnit.data());
        const auto sPlayerPtr = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
        const auto plPtr      = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
        const auto sQuestPtr  = reinterpret_cast<std::uintptr_t>(fakeSQuest.data());
        const auto cmdCtrlPtr = reinterpret_cast<std::uintptr_t>(fakeCmdCtrl.data());
        const auto padPtr     = reinterpret_cast<std::uintptr_t>(fakePad.data());
        const auto kbPtr      = reinterpret_cast<std::uintptr_t>(fakeKb.data());
        const auto mousePtr   = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
        const auto sMousePtr  = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());

        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = mhMainPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = padPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = kbPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = mousePtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = sMousePtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = sPlayerPtr;
        *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSQuestPtr)      = sQuestPtr;

        *reinterpret_cast<std::uintptr_t*>(mhMainPtr + tas::addr::kOffMhMainCamera)        = camSysPtr;
        *reinterpret_cast<std::uint8_t*>(mhMainPtr + tas::addr::kOffMainThreadsCreated)    = 1U;
        *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainThreadNum)        = 1U;
        *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainRequestThreadNum) = 1U;
        *reinterpret_cast<std::uint64_t*>(mhMainPtr + tas::addr::kOffMainWallMs)           = 120000ULL;
        *reinterpret_cast<std::uint32_t*>(mhMainPtr + tas::addr::kOffMainWallFrame)        = 420005U;
        *reinterpret_cast<float*>(mhMainPtr + tas::addr::kOffMainFpsLimit)                 = 60.0f;
        *reinterpret_cast<std::uint8_t*>(camSysPtr + 0x0070U)                              = 1U;
        *reinterpret_cast<std::uintptr_t*>(camSysPtr + tas::addr::kOffVpCameraPtr)         = camUnitPtr;

        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffUnitAliveFlags)        = 0x0EU;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlMainFlags)           = 0x01U;
        *reinterpret_cast<std::uint8_t*>(plPtr + tas::addr::kOffPlCommandRestrictFlag) = 0U;
        *reinterpret_cast<std::uint32_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalCnt)  = 1U;
        *reinterpret_cast<std::uintptr_t*>(sPlayerPtr + tas::addr::kOffSPlayerGlobalArr) = plPtr;
        *reinterpret_cast<std::uintptr_t*>(cmdCtrlPtr + tas::addr::kOffCmdCtrlOwner)     = plPtr;

        g_fakeRngMode = kMhwRngModeSelective;
        g_biq46 = MockBiqState46{};
        g_biq46.status.ready           = 1U;
        g_biq46.status.enabled         = 1U;
        g_biq46.status.characterLinked = 1U;
        g_biq46.status.startupReady    = 1U;
        g_biq46.status.stage           = 2U;
        g_biq46.status.activeSet       = 5;
        {
            BetterINQ_SetInfo s5{};
            s5.structSize = sizeof(s5);
            s5.id         = 5;
            s5.equip      = 10;
            s5.itemStore  = 2;
            s5.food       = 1;
            std::snprintf(s5.nameUtf8, sizeof(s5.nameUtf8), "%s", "FatalisSet5");
            BetterINQ_SetInfo s6 = s5;
            s6.id = 6;
            std::snprintf(s6.nameUtf8, sizeof(s6.nameUtf8), "%s", "OtherSet6");
            g_biq46.sets = { s5, s6 };
        }

        BetterINQ_ApiV1 biqApi{};
        biqApi.structSize       = sizeof(BetterINQ_ApiV1);
        biqApi.version          = BETTERINQ_API_VERSION_1;
        biqApi.Release          = &MockBiq69_Release;
        biqApi.GetStatus        = &MockBiq69_GetStatus;
        biqApi.RequestRestart   = &MockBiq69_RequestRestart;
        biqApi.RequestResetOnly = &MockBiq69_RequestResetOnly;
        biqApi.RequestQueueSet  = &MockBiq69_RequestQueueSet;
        biqApi.ListSets         = &MockBiq69_ListSets;
        biqApi.GetCommandStatus = &MockBiq69_GetCommandStatus;

        MhwRngHostApi host{};
        host.apiVersion      = kMhwRngApiVersion;
        host.structSize      = sizeof(MhwRngHostApi);
        host.exeBase         = exeBase;
        host.exeEnd          = exeEnd;
        host.GetSubPluginDir = &Fake_GetSubPluginDir46;
        host.Log             = &Fake_Log46;
        host.ChatPrint       = &Fake_ChatPrint;
        host.ChatPrintf      = &Fake_ChatPrintf;
        host.ChatPrintAsync  = &Fake_ChatPrintAsync46;
        host.ChatPrintfAsync = &Fake_ChatPrintfAsync46;
        host.SetEngineMode   = &Fake_SetEngineMode;
        host.GetEngineMode   = &Fake_GetEngineMode;
        host.ResetEpoch      = &Fake_ResetEpoch;
        host.GetMasterSeed   = &Fake_GetMasterSeed;
        host.ExecuteCommand  = &Fake_ExecuteCommand;

        {
            std::lock_guard<std::mutex> lk(g_s46Mx);
            g_s46Logs.clear();
            g_s46Chats.clear();
        }

        auto& eng = tas::TasEngine::Instance();
        EXPECT(eng.Init(&host, 46U), "Suite 69(C1): Init failed");
        eng.AttachCustomBetterInqForTest(biqApi, 460ULL);
        eng.SetHubLoadoutSettleMsForTest(0ULL);

        // 1. INI defaults & round-trip persistence for `hub_warmup_quickreset` and `play_ulp_tolerance`
        EXPECT(eng.GetHubWarmupQuickReset() && eng.GetPlayUlpTolerance(),
               "Suite 69(C2): hub_warmup_quickreset and play_ulp_tolerance must default to true");
        EXPECT(eng.SetHubWarmupQuickReset(false) && eng.SetPlayUlpTolerance(false),
               "Suite 69(C2b): SetHubWarmupQuickReset/SetPlayUlpTolerance(false) failed");
        std::string iniTxt;
        EXPECT(ReadTextFileToString("build\\test_tas_suite46_tmp\\tas\\mhw_tas.ini", iniTxt) &&
               iniTxt.find("hub_warmup_quickreset = 0") != std::string::npos &&
               iniTxt.find("play_ulp_tolerance = 0") != std::string::npos,
               "Suite 69(C2c): mhw_tas.ini missing persisted 0 flags:\n%s", iniTxt.c_str());
        eng.Shutdown();
        EXPECT(eng.Init(&host, 46U), "Suite 69(C2d): Re-Init failed");
        EXPECT(!eng.GetHubWarmupQuickReset() && !eng.GetPlayUlpTolerance(),
               "Suite 69(C2e): Re-Init failed to load persisted 0 flags from mhw_tas.ini");
        EXPECT(eng.SetHubWarmupQuickReset(true) && eng.SetPlayUlpTolerance(true),
               "Suite 69(C2f): Restore flags to true failed");
        eng.AttachCustomBetterInqForTest(biqApi, 461ULL);
        eng.SetHubLoadoutSettleMsForTest(0ULL);

        using TickFn = void(__fastcall*)(std::uintptr_t);
        const auto callMainTick  = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaMainUpdateTiming);
        const auto callCmdUpdate = reinterpret_cast<TickFn>(exeBase + tas::addr::kRvaPlCmdCtrlUpdate);

        const std::uint32_t basePosXBits = 0x44E9C81FU; // 1870.253784f
        const std::uint32_t ulp3PosXBits = 0x44E9C822U; // +3 ULP
        auto setBaselinePlPos = [&]() {
            *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition + 0U) = BitsToFloat46(basePosXBits);
            *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition + 4U) = 582.091675f;
            *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition + 8U) = 3977.750977f;
        };
        auto completeQuestHop = [&]() {
            g_biq46.status.loading = 1U;
            *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
            callMainTick(mhMainPtr); // WaitingLeave -> WaitingControl
            g_biq46.status.loading      = 0U;
            g_biq46.status.restartStage = 0;
            g_biq46.status.stage        = 2U;
            *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
            *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
            *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;
            callCmdUpdate(cmdCtrlPtr);
            callMainTick(mhMainPtr); // Frame-0 latches!
        };

        // 2. Record a 4-frame tape ("s46_fp") in-quest -> saves s46_fp.mtas + s46_fp.fp.bin!
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 2U;
        setBaselinePlPos();
        callCmdUpdate(cmdCtrlPtr);
        EXPECT(eng.StartRecord("s46_fp", false), "Suite 69(C3): StartRecord failed");
        for (int f = 0; f < 4; ++f) callMainTick(mhMainPtr);
        EXPECT(eng.Stop(), "Suite 69(C3): Stop record failed");
        callMainTick(mhMainPtr);

        // Reload tape from disk via LoadTape so `refSnaps_` is empty (matching real disk-loaded `.fp.bin`!)
        EXPECT(eng.StartPlay("s46_fp", /*viaRestart=*/false), "Suite 69(C3b): Load s46_fp failed");
        callMainTick(mhMainPtr);
        EXPECT(eng.Stop(), "Suite 69(C3c): Stop after load failed");
        callMainTick(mhMainPtr);

        // 3. Move to Gathering Hub (`!inQuest`, `stage = 1`) and start `StartPlay("s46_fp", viaRestart=true)`!
        //    MUST execute 2-hop Hub Warmup -> In-Quest QuickReset (`setId = -1`), then enter Playing!
        g_biq46.restartCalls    = 0U;
        g_biq46.queueSetCalls   = 0U;
        g_biq46.status.stage    = 1U;
        g_biq46.status.loading  = 0U;
        g_biq46.status.restartStage = 0;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 0U;
        ::DeleteFileA("build\\test_tas_suite46_tmp\\tas\\desync_last.txt");

        EXPECT(eng.StartPlay("s46_fp", /*viaRestart=*/true, 66845U, tas::kBiqSetSkip),
               "Suite 69(C4): Hub StartPlay -r failed");
        callMainTick(mhMainPtr); // Drains command + Hop 1 IssueRequest -> RequestRestart #1 (Hub -> Quest Warmup)!
        EXPECT(g_biq46.restartCalls == 1U &&
               eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
               "Suite 69(C4a): Expected Hop 1 Warmup RequestRestart #1 (got %u)", g_biq46.restartCalls);

        completeQuestHop(); // Hop 1 Warmup F0 completes -> MUST NOT enter Playing yet; arms Hop 2 QuickReset!
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting &&
               HasLog46("Hub warm-up quest entry complete (Q66845) -> issuing homogeneous in-quest QuickReset for PLAY"),
               "Suite 69(C4b): Hop 1 Warmup F0 should transition to Hop 2 QuickReset, not immediate Play (mode=%u)",
               static_cast<unsigned>(eng.GetStatusSnapshot().mode));

        callMainTick(mhMainPtr); // Hop 2 IssueRequest -> RequestRestart #2 (In-quest QuickReset, setId=-1)!
        EXPECT(g_biq46.restartCalls == 2U && g_biq46.lastRestartSet == -1,
               "Suite 69(C4c): Expected Hop 2 QuickReset RequestRestart #2 with setId=-1 (calls=%u set=%d)",
               g_biq46.restartCalls, g_biq46.lastRestartSet);

        completeQuestHop(); // Hop 2 Final F0 -> NOW enters EngineMode::Playing @ F0!
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Playing,
               "Suite 69(C4d): Expected EngineMode::Playing after Hop 2 F0 (mode=%u)",
               static_cast<unsigned>(eng.GetStatusSnapshot().mode));

        // 4. Test Plan C live `EngineMode::Playing` sub-mm ULP tolerance vs real desync!
        //    - Finalize F0 (exact), start F1
        callMainTick(mhMainPtr);
        //    - On F1, shift plPos.x by +3 ULP (`0x44E9C81F -> 0x44E9C822`, 0.000366 cm):
        //      MUST be tolerated (no hasFirstDivergence, no desync_last.txt, no DESYNC chat, 1 ULP log)!
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition + 0U) = BitsToFloat46(ulp3PosXBits);
        callMainTick(mhMainPtr); // Finalizes F1, starts F2
        std::string desyncTxt;
        EXPECT(!eng.GetStatusSnapshot().hasFirstDivergence &&
               eng.GetPlayUlpDriftCountForTest() == 1U &&
               eng.GetFirstPlayUlpDriftFrameForTest() == 1U &&
               !ReadTextFileToString("build\\test_tas_suite46_tmp\\tas\\desync_last.txt", desyncTxt) &&
               CountChat46("DESYNC @") == 0U &&
               CountLog46("Sub-mm float ULP drift @ F1") == 1U,
               "Suite 69(C5): Live Playing failed to tolerate +3 ULP drift @ F1 (div=%d cnt=%u)",
               eng.GetStatusSnapshot().hasFirstDivergence ? 1 : 0, eng.GetPlayUlpDriftCountForTest());

        //    - On F2, inject a REAL +0.50f cm gameplay desync: MUST still be caught & write desync_last.txt with fp_ulp_hex!
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition + 0U) = BitsToFloat46(basePosXBits) + 0.50f;
        callMainTick(mhMainPtr); // Finalizes F2 -> real DESYNC!
        EXPECT(eng.GetStatusSnapshot().hasFirstDivergence &&
               eng.GetStatusSnapshot().firstDivergence.frame == 2U &&
               ReadTextFileToString("build\\test_tas_suite46_tmp\\tas\\desync_last.txt", desyncTxt) &&
               desyncTxt.find("frame = 2") != std::string::npos &&
               desyncTxt.find("fp_ulp_hex = plPos.x=0x44E9C81F->0x") != std::string::npos,
               "Suite 69(C5b): Real +0.50f desync after benign ULP drift was not caught or missing fp_ulp_hex:\n%s",
               desyncTxt.c_str());

        setBaselinePlPos();
        EXPECT(eng.Stop(), "Suite 69(C5c): Stop failed");
        callMainTick(mhMainPtr);

        // 5. Negative gate: with `hub_warmup_quickreset = false` from Hub, `StartPlay -r` runs 1-hop directly!
        EXPECT(eng.SetHubWarmupQuickReset(false), "Suite 69(C6): disable hub_warmup failed");
        g_biq46.restartCalls = 0U;
        g_biq46.status.stage = 1U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        EXPECT(eng.StartPlay("s46_fp", /*viaRestart=*/true, 66845U, tas::kBiqSetSkip),
               "Suite 69(C6a): StartPlay -r (warmup off) failed");
        callMainTick(mhMainPtr);
        completeQuestHop();
        EXPECT(g_biq46.restartCalls == 1U && eng.GetStatusSnapshot().mode == tas::EngineMode::Playing,
               "Suite 69(C6b): With hub_warmup=OFF, Hub StartPlay -r must enter Playing in 1 hop (calls=%u mode=%u)",
               g_biq46.restartCalls, static_cast<unsigned>(eng.GetStatusSnapshot().mode));
        EXPECT(eng.Stop(), "Suite 69(C6c): Stop failed");
        callMainTick(mhMainPtr);
        EXPECT(eng.SetHubWarmupQuickReset(true), "Suite 69(C6d): re-enable hub_warmup failed");

        // 6. Hub-origin `StartVerify10` performs Warmup (#1) -> Trial 1 QuickReset (#2) -> Trial 2 QuickReset (#3),
        //    AND `Verify10` remains strictly 0-ULP (a +3 ULP diff on Trial 1 IS flagged as RefFp DIFF)!
        g_biq46.restartCalls = 0U;
        g_biq46.status.stage = 1U;
        *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 0U;
        ::DeleteFileA("build\\test_tas_suite46_tmp\\tas\\desync_last.txt");
        ::DeleteFileA("build\\test_tas_suite46_tmp\\tas\\verify10_report.txt");

        EXPECT(eng.StartVerify10("s46_fp", 66845U, /*trialCount=*/2U, tas::VerifyFfMode::Off, tas::kBiqSetSkip),
               "Suite 69(C7): Hub StartVerify10 failed");
        callMainTick(mhMainPtr); // Hop 1 Warmup RequestRestart #1
        EXPECT(g_biq46.restartCalls == 1U && eng.GetStatusSnapshot().mode == tas::EngineMode::Restarting,
               "Suite 69(C7a): Expected Hub Verify10 Warmup RequestRestart #1 (calls=%u)", g_biq46.restartCalls);
        completeQuestHop();      // Warmup F0 -> calls StartVerify10OnMainThread -> Trial 1 IssueRequest
        EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Verify10,
               "Suite 69(C7b): Expected EngineMode::Verify10 after Warmup F0");
        callMainTick(mhMainPtr); // Trial 1 QuickReset RequestRestart #2
        EXPECT(g_biq46.restartCalls == 2U && g_biq46.lastRestartSet == -1,
               "Suite 69(C7c): Expected Trial 1 QuickReset #2 with setId=-1 (calls=%u)", g_biq46.restartCalls);
        completeQuestHop();      // Trial 1 F0 latches!

        // Inject +3 ULP on F1 of Trial 1 -> Verify10 MUST NOT ignore it (strict 0-ULP RefFp DIFF)!
        callMainTick(mhMainPtr); // Finalizes F0, starts F1
        *reinterpret_cast<float*>(plPtr + tas::addr::kOffModelPosition + 0U) = BitsToFloat46(ulp3PosXBits);
        callMainTick(mhMainPtr); // Finalizes F1 -> RefFp DIFF!
        setBaselinePlPos();
        callMainTick(mhMainPtr); // Finalizes F2
        callMainTick(mhMainPtr); // Finalizes F3 -> Trial 1 done -> Trial 2 IssueRequest (#3)!
        EXPECT(g_biq46.restartCalls == 3U &&
               ReadTextFileToString("build\\test_tas_suite46_tmp\\tas\\desync_last.txt", desyncTxt) &&
               desyncTxt.find("frame = 1") != std::string::npos &&
               desyncTxt.find("ulp(+3,+0,+0)") != std::string::npos,
               "Suite 69(C7d): Verify10 must remain strictly 0-ULP & report +3 ULP RefFp DIFF (calls=%u):\n%s",
               g_biq46.restartCalls, desyncTxt.c_str());

        EXPECT(eng.Stop(), "Suite 69(C7e): Stop verify failed");
        callMainTick(mhMainPtr);

        // ====================================================================
        //  Part D: QoL — RenameTape (`auto/` promotion + `.fp.bin` move + collision guard)
        //          & TasPlayEndMode (`Pause` / `Continue` / `EndQuest` + INI persistence)
        // ====================================================================
        {
            // 1. Create an `auto/` tape on disk (`auto/s46_auto_raw.mtas` + `.fp.bin`), load it,
            //    and rename it to `"s46_promoted"` while active!
            EXPECT(eng.SaveTape("auto/s46_auto_raw"), "Suite 69(D1): SaveTape auto/s46_auto_raw failed");
            callMainTick(mhMainPtr);
            // Copy companion `.fp.bin` so `auto/s46_auto_raw.fp.bin` exists too
            EXPECT(::CopyFileA("build\\test_tas_suite46_tmp\\tas\\s46_fp.fp.bin",
                               "build\\test_tas_suite46_tmp\\tas\\auto\\s46_auto_raw.fp.bin", FALSE) != 0,
                   "Suite 69(D1b): CopyFileA auto .fp.bin failed");
            EXPECT(eng.LoadTape("auto/s46_auto_raw"), "Suite 69(D1c): LoadTape auto/s46_auto_raw failed");
            callMainTick(mhMainPtr);
            EXPECT(eng.GetStatusSnapshot().tapeName == "auto/s46_auto_raw",
                   "Suite 69(D1d): Active tapeName should be auto/s46_auto_raw");

            // Collision check: renaming onto existing `"s46_fp"` MUST be rejected synchronously!
            std::string cleanNew, renErr;
            EXPECT(!eng.RenameTape("auto/s46_auto_raw", "s46_fp", &cleanNew, &renErr) &&
                   renErr.find("already exists") != std::string::npos,
                   "Suite 69(D2): RenameTape onto existing s46_fp must fail (err=%s)", renErr.c_str());

            // Valid promotion rename: `"auto/s46_auto_raw"` -> `"s46_promoted"`
            EXPECT(eng.RenameTape("auto/s46_auto_raw", "s46_promoted", &cleanNew, &renErr) &&
                   cleanNew == "s46_promoted",
                   "Suite 69(D3): RenameTape auto/s46_auto_raw -> s46_promoted failed (err=%s)", renErr.c_str());
            callMainTick(mhMainPtr);
            EXPECT(eng.GetStatusSnapshot().tapeName == "s46_promoted" &&
                   ::GetFileAttributesA("build\\test_tas_suite46_tmp\\tas\\s46_promoted.mtas") != INVALID_FILE_ATTRIBUTES &&
                   ::GetFileAttributesA("build\\test_tas_suite46_tmp\\tas\\s46_promoted.fp.bin") != INVALID_FILE_ATTRIBUTES &&
                   ::GetFileAttributesA("build\\test_tas_suite46_tmp\\tas\\auto\\s46_auto_raw.mtas") == INVALID_FILE_ATTRIBUTES &&
                   ::GetFileAttributesA("build\\test_tas_suite46_tmp\\tas\\auto\\s46_auto_raw.fp.bin") == INVALID_FILE_ATTRIBUTES,
                   "Suite 69(D3b): RenameTape did not move .mtas + .fp.bin or update active tapeName (%s)",
                   eng.GetStatusSnapshot().tapeName.c_str());

            // 2. `play_end_mode` INI persistence round-trip (`pause` -> `end_quest` -> reload INI)
            EXPECT(eng.GetPlayEndMode() == tas::TasPlayEndMode::Pause,
                   "Suite 69(D4): Default play_end_mode must be Pause");
            EXPECT(eng.SetPlayEndMode(tas::TasPlayEndMode::EndQuest),
                   "Suite 69(D4b): SetPlayEndMode(EndQuest) failed");
            std::string peIni;
            EXPECT(ReadTextFileToString("build\\test_tas_suite46_tmp\\tas\\mhw_tas.ini", peIni) &&
                   peIni.find("play_end_mode = end_quest") != std::string::npos,
                   "Suite 69(D4c): mhw_tas.ini missing play_end_mode = end_quest:\n%s", peIni.c_str());
            eng.Shutdown();
            EXPECT(eng.Init(&host, 46U) && eng.GetPlayEndMode() == tas::TasPlayEndMode::EndQuest,
                   "Suite 69(D4d): Re-Init failed to load play_end_mode = end_quest");
            eng.AttachCustomBetterInqForTest(biqApi, 462ULL);
            eng.SetHubLoadoutSettleMsForTest(0ULL);

            // 3. `TasPlayEndMode::Continue` unfreezes cleanly to `EngineMode::Idle` at natural tape end,
            //    WITHOUT calling `RequestResetOnly`!
            *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0038U) = 2U;
            *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x004CU) = 66845U;
            *reinterpret_cast<std::uint32_t*>(sQuestPtr + 0x0054U) = 1U; // solo quest!
            g_biq46.status.stage        = 2U;
            g_biq46.status.loading      = 0U;
            g_biq46.status.restartStage = 0;
            g_biq46.resetOnlyCalls      = 0U;
            setBaselinePlPos();
            EXPECT(eng.SetPlayEndMode(tas::TasPlayEndMode::Continue), "Suite 69(D5): SetPlayEndMode(Continue) failed");
            EXPECT(eng.StartPlay("s46_promoted", /*viaRestart=*/false), "Suite 69(D5a): StartPlay s46_promoted failed");
            for (int f = 0; f < 5; ++f) callMainTick(mhMainPtr); // Drains cmd + plays F0..F3 -> reaches curF == 4!
            EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
                   g_biq46.resetOnlyCalls == 0U,
                   "Suite 69(D5b): PlayEndMode::Continue must unfreeze to Idle without RequestResetOnly (mode=%u resets=%u)",
                   static_cast<unsigned>(eng.GetStatusSnapshot().mode), g_biq46.resetOnlyCalls);

            //    Verify `SetFastForward` with explicit target frame STILL auto-pauses at target frame even when `Continue` is active!
            EXPECT(eng.StartPlay("s46_promoted", /*viaRestart=*/false), "Suite 69(D5c): StartPlay for FF target test failed");
            callMainTick(mhMainPtr); // Drain StartPlay -> enters EngineMode::Playing @ F0 -> F1
            EXPECT(eng.SetFastForward(/*hasTarget=*/true, /*targetFrame=*/2U),
                   "Suite 69(D5d): SetFastForward(target=2) failed");
            for (int f = 0; f < 3; ++f) callMainTick(mhMainPtr);
            EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Paused &&
                   eng.GetStatusSnapshot().curFrame == 2U,
                   "Suite 69(D5e): Explicit FF target must still auto-pause at F2 even when play_end_mode=continue (mode=%u curF=%u)",
                   static_cast<unsigned>(eng.GetStatusSnapshot().mode), eng.GetStatusSnapshot().curFrame);
            EXPECT(eng.Stop(), "Suite 69(D5f): Stop after FF target pause failed");
            callMainTick(mhMainPtr);

            // 4. `TasPlayEndMode::EndQuest` (with `auto_rec = 1` armed in a solo quest!) unfreezes to `Idle`,
            //    invokes `BetterINQ::RequestResetOnly` exactly once, does NOT spuriously trigger Auto-Record on
            //    the outgoing quest, and preserves loaded frames/fingerprints so `RebaselineFp` works in `Idle`!
            g_biq46.resetOnlyCalls = 0U;
            EXPECT(eng.SetAutoRec(true), "Suite 69(D6): SetAutoRec(true) failed");
            EXPECT(eng.SetPlayEndMode(tas::TasPlayEndMode::EndQuest), "Suite 69(D6a): SetPlayEndMode(EndQuest) failed");
            EXPECT(eng.StartPlay("s46_promoted", /*viaRestart=*/false), "Suite 69(D6b): StartPlay for EndQuest failed");
            for (int f = 0; f < 5; ++f) callMainTick(mhMainPtr); // Plays F0..F3 -> reaches curF == 4 -> EndQuest!
            callMainTick(mhMainPtr); // Extra tick while still in solo quest before departure: Auto-Rec must STAY suppressed!
            EXPECT(eng.GetStatusSnapshot().mode == tas::EngineMode::Idle &&
                   !eng.GetStatusSnapshot().autoRecActive &&
                   g_biq46.resetOnlyCalls == 1U &&
                   eng.GetStatusSnapshot().totalFrames == 4U,
                   "Suite 69(D6c): PlayEndMode::EndQuest failed (mode=%u autoRec=%d resetOnlyCalls=%u totalF=%u)",
                   static_cast<unsigned>(eng.GetStatusSnapshot().mode),
                   eng.GetStatusSnapshot().autoRecActive ? 1 : 0,
                   g_biq46.resetOnlyCalls,
                   eng.GetStatusSnapshot().totalFrames);
            EXPECT(eng.RebaselineFp(), "Suite 69(D6d): RebaselineFp must remain usable in Idle after EndQuest playback");
            callMainTick(mhMainPtr);
            EXPECT(eng.SetAutoRec(false) && eng.SetPlayEndMode(tas::TasPlayEndMode::Pause),
                   "Suite 69(D6e): Restore defaults failed");
        }

        eng.Shutdown();
    }

    std::printf("[PASS] Hub Warmup QuickReset (2-hop Play/Verify10), F0 uEnemy Inactive-Slot Cleanup & Signed-ULP Tolerance verified!\n");
    return true;
}
