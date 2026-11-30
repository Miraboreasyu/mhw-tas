// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Shared Test Helpers & Stubs
// ============================================================================
#include "test_common.h"
#include "test_t52_helpers.h"

int g_failed = 0;

std::string GetTextBinPathFromEnv() {
    char envBuf[1024]{};
    const DWORD n = ::GetEnvironmentVariableA("MHW_TEXT_BIN", envBuf, static_cast<DWORD>(sizeof(envBuf)));
    if (n > 0U && n < sizeof(envBuf)) {
        const DWORD attr = ::GetFileAttributesA(envBuf);
        if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0U) {
            return std::string(envBuf);
        }
    }
    return {};
}

bool RemoveDirectoryRecursiveA(const std::string& dir) {
    if (dir.empty()) return false;
    const DWORD attr = ::GetFileAttributesA(dir.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES) return true;
    WIN32_FIND_DATAA fd{};
    HANDLE h = ::FindFirstFileA((dir + "\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (std::strcmp(fd.cFileName, ".") == 0 || std::strcmp(fd.cFileName, "..") == 0) continue;
            const std::string child = dir + "\\" + fd.cFileName;
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) {
                (void)RemoveDirectoryRecursiveA(child);
            } else {
                ::SetFileAttributesA(child.c_str(), FILE_ATTRIBUTE_NORMAL);
                (void)::DeleteFileA(child.c_str());
            }
        } while (::FindNextFileA(h, &fd) != 0);
        ::FindClose(h);
    }
    return ::RemoveDirectoryA(dir.c_str()) != 0;
}

ScopedTempDir::ScopedTempDir(const std::string& path) : path_(path) {
    ::CreateDirectoryA("build", nullptr);
    ::CreateDirectoryA(path_.c_str(), nullptr);
}

ScopedTempDir::~ScopedTempDir() {
    (void)RemoveDirectoryRecursiveA(path_);
}

// ---- Test 8: `TasEngine` 7-Hook Live-Emulated Auto-Save (`record->play` / `verify10`),
//              Full KBM `F` + Mouse Playback Injection & `mhw_rng` TAKEOVER Save/Restore ----
std::uint32_t g_fakeRngMode     = kMhwRngModeSelective;
std::uint64_t g_fakeEpochResets = 0ULL;

const char* __fastcall Fake_GetSubPluginDir() {
    return "build\\test_tas_engine_tmp";
}
void __fastcall Fake_SetEngineMode(std::uint32_t mode) {
    g_fakeRngMode = mode;
}
std::uint32_t __fastcall Fake_GetEngineMode() {
    return g_fakeRngMode;
}
std::uint64_t __fastcall Fake_ResetEpoch() {
    return ++g_fakeEpochResets;
}
std::uint64_t __fastcall Fake_GetMasterSeed() {
    return 0x3039ULL;
}
void __cdecl Fake_Log(MhwRngPluginId, const char*, ...) {}
void __fastcall Fake_ChatPrint(const char*) {}
void __cdecl Fake_ChatPrintf(const char*, ...) {}
void __fastcall Fake_ChatPrintAsync(const char*) {}
void __cdecl Fake_ChatPrintfAsync(const char*, ...) {}

void __fastcall FakeMainUpdateTimingBody15(std::uintptr_t mhMain);

// ---- Test 9: Exact #64 Live Regression Sequence (`record -r p1_smoke` -> mock BetterINQ ->
//              Frame-0 Sync Barrier -> `verify10` auto-save -> `play p1_smoke`) +
//              `cpuopt.dll` MinHook TOCTOU Orphan & Main-Thread Watchdog Auto-Rechain (#67) ----
MockBetterInqState g_mockBiq{};
std::uint32_t      g_mockThkResets  = 0U;
std::uint32_t      g_mockCritResets = 0U;

std::int32_t MockBiq_Release(BetterINQ_Session) {
    ++g_mockBiq.releaseCount;
    return BETTERINQ_OK;
}
std::int32_t MockBiq_GetStatus(BetterINQ_Session, BetterINQ_Status* outStatus) {
    if (!outStatus) return BETTERINQ_ERR_INVALID_ARG;
    *outStatus = g_mockBiq.status;
    outStatus->structSize = sizeof(BetterINQ_Status);
    outStatus->apiVersion = BETTERINQ_API_VERSION_1;
    return BETTERINQ_OK;
}
std::int32_t MockBiq_RequestRestart(BetterINQ_Session,
                                    const BetterINQ_RestartParams* paramsOrNull,
                                    std::uint64_t* outRequestId) {
    ++g_mockBiq.requestCount;
    if (paramsOrNull) {
        g_mockBiq.lastFlags = paramsOrNull->flags;
        g_mockBiq.lastSetId = paramsOrNull->setId;
        if ((paramsOrNull->flags & BETTERINQ_RESTART_OVERRIDE_QUEST) != 0U) {
            g_mockBiq.lastQuestId = paramsOrNull->questId;
        }
    } else {
        g_mockBiq.lastFlags = 0U;
        g_mockBiq.lastSetId = -99;
    }
    if (g_mockBiq.setStage1OnReq) {
        g_mockBiq.status.restartStage = 1;
    }
    if (outRequestId) *outRequestId = ++g_mockBiq.nextReqId;
    return BETTERINQ_OK;
}
std::int32_t MockBiq_GetCommandStatus(BetterINQ_Session,
                                      std::uint64_t,
                                      BetterINQ_CommandStatus* outStatus) {
    if (!outStatus) return BETTERINQ_ERR_INVALID_ARG;
    outStatus->structSize = sizeof(BetterINQ_CommandStatus);
    outStatus->state      = g_mockBiq.cmdState;
    outStatus->result     = g_mockBiq.cmdResult;
    return BETTERINQ_OK;
}

bool __fastcall Fake_ExecuteCommand(const char* cmdLine) {
    if (!cmdLine) return false;
    if (std::strcmp(cmdLine, "thk reset") == 0) {
        ++g_mockThkResets;
        return true;
    }
    if (std::strcmp(cmdLine, "crit reset") == 0) {
        ++g_mockCritResets;
        return true;
    }
    return false;
}

using MainTimingTickFn = void(__fastcall*)(std::uintptr_t);
std::atomic<std::uint32_t> g_mockCpuoptCalls{0U};
MainTimingTickFn           g_mockCpuoptTramp = nullptr;

void __fastcall MockCpuopt_TimingDetour(std::uintptr_t mhMain) {
    g_mockCpuoptCalls.fetch_add(1U, std::memory_order_acq_rel);
    if (g_mockCpuoptTramp) {
        g_mockCpuoptTramp(mhMain);
    }
}

// ---- Test 10: #72/#73/#77/#85/#88/#91 End-to-End Regressions:
//               1. Option-B compliance (rng_tas NEVER overrides rng_crit; calls `crit reset` + `thk reset` at F0)
//               2. #85/#91 Gamepad R3 vs Mouse Middle Click fix:
//                  - `sMhGUI+0x15D74/+0x15D78` synced pre-restart, F0 & per-frame (Gamepad=0, KBM untouched!)
//                  - `sMhMouse` prev=cur equalization (`+0x1E0=+0x160`, `+0x1D8=+0x0E8`) defeats live cursor drift
//               3. `sUserData` `shortcut_page` (`activeSave+0xF4938` + arena `+0x17CA8`) & `activeDevice`
//                  snapshot at RECORD F0, restore pre-restart & F0 on PLAY/VERIFY, restore user page on Stop
//               4. `$rng tas verify 2` immediate per-trial `verify10_report.txt` flush (after Trial 1 AND Trial 2)
//               5. Immediate `desync_last.txt` flush on `tas play` divergence (while engine still running!) ----
std::uint32_t  g_mockCritModeMutated = 0U;
std::uint32_t  g_mockPageAtRestart   = 0xFFFFFFFFU;
std::uint32_t  g_mockArenaAtRestart  = 0xFFFFFFFFU;
std::uint32_t  g_mockGuiModeAtRestart = 0xFFFFFFFFU;
std::uint32_t  g_mockGuiBtnAtRestart  = 0xFFFFFFFFU;
std::uint8_t   g_mockDevAtRestart    = 0xFFU;
std::uintptr_t g_mockActiveSavePtr   = 0U;
std::uintptr_t g_mockUserDataPtr     = 0U;
std::uintptr_t g_mockKbPtr           = 0U;
std::uintptr_t g_mockGuiPtr          = 0U;

bool __fastcall Fake_ExecuteCommand10(const char* cmdLine) {
    if (!cmdLine) return false;
    if (std::strcmp(cmdLine, "thk reset") == 0) {
        ++g_mockThkResets;
        return true;
    }
    if (std::strcmp(cmdLine, "crit reset") == 0) {
        ++g_mockCritResets;
        return true;
    }
    if (std::strncmp(cmdLine, "crit ", 5U) == 0) {
        ++g_mockCritModeMutated;
        return true;
    }
    return false;
}

std::int32_t MockBiq_RequestRestart10(BetterINQ_Session ses,
                                      const BetterINQ_RestartParams* paramsOrNull,
                                      std::uint64_t* outRequestId) {
    // Capture live sUserData shortcutPage, sMhGUI input/button mode & sMhKeyboard activeDevice
    // AT the exact instant RequestRestart is invoked (verifying pre-restart restoration!).
    if (g_mockActiveSavePtr) {
        g_mockPageAtRestart = *reinterpret_cast<const std::uint32_t*>(
            g_mockActiveSavePtr + tas::addr::kOffSaveShortcutPage);
    }
    if (g_mockUserDataPtr) {
        g_mockArenaAtRestart = *reinterpret_cast<const std::uint32_t*>(
            g_mockUserDataPtr + tas::addr::kOffSUserDataArenaShortcutPage);
    }
    if (g_mockGuiPtr) {
        g_mockGuiModeAtRestart = *reinterpret_cast<const std::uint32_t*>(
            g_mockGuiPtr + tas::addr::kOffMhGuiInputMode);
        g_mockGuiBtnAtRestart = *reinterpret_cast<const std::uint32_t*>(
            g_mockGuiPtr + tas::addr::kOffMhGuiButtonMode);
    }
    if (g_mockKbPtr) {
        g_mockDevAtRestart = *reinterpret_cast<const std::uint8_t*>(
            g_mockKbPtr + tas::addr::kOffKbActiveDeviceFlag);
    }
    return MockBiq_RequestRestart(ses, paramsOrNull, outRequestId);
}

bool ReadTextFileToString(const char* path, std::string& out) {
    out.clear();
    FILE* f = nullptr;
    if (fopen_s(&f, path, "rb") != 0 || !f) return false;
    std::fseek(f, 0, SEEK_END);
    const long sz = std::ftell(f);
    std::rewind(f);
    if (sz > 0) {
        out.resize(static_cast<std::size_t>(sz));
        (void)std::fread(&out[0], 1U, static_cast<std::size_t>(sz), f);
    }
    std::fclose(f);
    return true;
}

float        g_lastOrigFpsLimit15 = 0.0f;
std::uint8_t g_lastOrigFixedFr15  = 1U;

void __fastcall FakeMainUpdateTimingBody15(std::uintptr_t mhMain) {
    g_lastOrigFpsLimit15 = *reinterpret_cast<const float*>(mhMain + tas::addr::kOffMainFpsLimit);
    g_lastOrigFixedFr15  = *reinterpret_cast<const std::uint8_t*>(mhMain + tas::addr::kOffMainFixedFrameRate);
    const std::uint8_t pNext = *reinterpret_cast<const std::uint8_t*>(mhMain + tas::addr::kOffMainPauseNextFrame);
    auto* pStep = reinterpret_cast<std::int32_t*>(mhMain + tas::addr::kOffMainStepCount);
    auto* pIdle = reinterpret_cast<std::uint8_t*>(mhMain + tas::addr::kOffMainPausedIdleFrame);
    if (pNext != 0U) {
        if (*pStep > 0) {
            --(*pStep);
            *pIdle = 0U;
        } else {
            *pIdle = 1U;
        }
    } else {
        *pIdle = 0U;
    }
}

// ---- Test 15: #129 Fast-Forward UX & `verify --ff` / `--ff-all` Regressions:
//               (a) `ff` in IDLE without `-r` rejected cleanly (NEVER starts Hub playback!)
//               (b) `ff -r <tape> [frame|marker]` keeps Turbo OFF during BetterINQ restart,
//                   engages Turbo Tier-1 ONLY after Frame-0 latches, and auto-pauses at exact frame/marker
//               (c) `verify 2 <tape> --ff` runs Trial 1 @ 1x and Trial 2 @ Turbo Tier-1 (post-Frame-0),
//                   disables Turbo before restart & on finish, and logs `mode=1x`/`mode=TURBO` + `fps`/`speedup`!
//               (d) `verify 2 <tape> --ff-all` runs BOTH trials @ Turbo post-Frame-0 with Turbo OFF during restart! ----

// ---- Test 16: #137/#138 QoL 1 (Auto-Skip Opening Quest CG via `sEventDemo` Path A/B) &
//               QoL 2 (`mhw_tas.ini` persistence + `autoverify.ini` Hub -> Verify -> Clean Exit) ----
void MockExitCb16(std::uint32_t exitCode, void* ctx) {
    auto* st = static_cast<MockExitState16*>(ctx);
    if (st) {
        ++st->count;
        st->code = exitCode;
    }
}

// ---- Test 30: #282 Mock `mhw.thk` / `mhw.crit` Services: Record Capture -> Play Apply -> Legacy Reset -> Stop Restore ----
MockThkCritState30 g_mockSvc30{};

std::uint64_t __fastcall MockThk_GetTotalDecisions30() { return g_mockSvc30.thkDecisions; }
bool __fastcall MockThk_GetConfigSnapshot30(
    char* outName, std::size_t nameCap,
    char* outSha, std::size_t shaCap,
    char* outTags, std::size_t tagsCap,
    char* outBody, std::size_t bodyCap, std::size_t* outBodyNeed,
    char* outCmds, std::size_t cmdsCap, std::size_t* outCmdsNeed) {
    auto copyStr = [](const std::string& src, char* dst, std::size_t cap, std::size_t* need) -> bool {
        if (need) *need = src.empty() ? 0U : (src.size() + 1U);
        if (!dst) return true;
        if (cap == 0U) return false;
        const std::size_t n = (src.size() < cap - 1U) ? src.size() : (cap - 1U);
        if (n > 0U) std::memcpy(dst, src.data(), n);
        dst[n] = '\0';
        return (src.size() + 1U) <= cap;
    };
    bool ok = true;
    ok &= copyStr(g_mockSvc30.thkPreset,       outName, nameCap, nullptr);
    ok &= copyStr(g_mockSvc30.thkSha,          outSha,  shaCap,  nullptr);
    ok &= copyStr(g_mockSvc30.thkDisabledTags, outTags, tagsCap, nullptr);
    ok &= copyStr(g_mockSvc30.thkBody,         outBody, bodyCap, outBodyNeed);
    ok &= copyStr(g_mockSvc30.thkCustomCmds,   outCmds, cmdsCap, outCmdsNeed);
    return ok;
}
bool __fastcall MockThk_ApplyConfig30(
    const char* presetName,
    const char* presetBodyOrNull,
    const char* disabledTagsCsvOrNull,
    const char* customCmdsOrNull,
    char* outErr, std::size_t errCap) {
    if (outErr && errCap > 0U) outErr[0] = '\0';
    ++g_mockSvc30.thkApplyCalls;
    g_mockSvc30.thkDecisions    = 0ULL;
    g_mockSvc30.thkPreset       = presetName ? presetName : "";
    g_mockSvc30.thkBody         = presetBodyOrNull ? presetBodyOrNull : "";
    g_mockSvc30.thkDisabledTags = disabledTagsCsvOrNull ? disabledTagsCsvOrNull : "";
    g_mockSvc30.thkCustomCmds   = customCmdsOrNull ? customCmdsOrNull : "";
    if (!g_mockSvc30.thkBody.empty()) {
        g_mockSvc30.thkSha = "1111111111111111111111111111111111111111111111111111111111111111";
    } else if (!g_mockSvc30.thkPreset.empty() && g_mockSvc30.thkPreset == g_mockSvc30.diskLoadPresetName) {
        g_mockSvc30.thkSha = g_mockSvc30.diskLoadReturnSha;
    } else {
        g_mockSvc30.thkSha.clear();
    }
    return true;
}

std::uint64_t __fastcall MockCrit_GetTotalHits30() { return g_mockSvc30.critHits; }
bool __fastcall MockCrit_GetConfigSnapshot30(char* outMode, std::size_t modeCap, char* outRate, std::size_t rateCap) {
    if (outMode && modeCap > 0U) {
        std::snprintf(outMode, modeCap, "%s", g_mockSvc30.critMode.c_str());
    }
    if (outRate && rateCap > 0U) {
        std::snprintf(outRate, rateCap, "%s", g_mockSvc30.critRate.c_str());
    }
    return true;
}
bool __fastcall MockCrit_ApplyConfig30(const char* modeCmd, const char* rateStr, char* outErr, std::size_t errCap) {
    if (outErr && errCap > 0U) outErr[0] = '\0';
    ++g_mockSvc30.critApplyCalls;
    g_mockSvc30.critHits = 0ULL;
    g_mockSvc30.critMode = (modeCmd && modeCmd[0] != '\0') ? modeCmd : "vanilla";
    g_mockSvc30.critRate = (rateStr && rateStr[0] != '\0') ? rateStr : "auto";
    return true;
}

MhwThkServiceApi  g_mockThkApi30{ sizeof(MhwThkServiceApi),  kMhwThkApiVersion,  &MockThk_GetTotalDecisions30, &MockThk_GetConfigSnapshot30, &MockThk_ApplyConfig30 };
MhwCritServiceApi g_mockCritApi30{ sizeof(MhwCritServiceApi), kMhwCritApiVersion, &MockCrit_GetTotalHits30,    &MockCrit_GetConfigSnapshot30, &MockCrit_ApplyConfig30 };

MhwRngServiceLease __fastcall Fake_AcquireService30(const char* name, std::uint32_t minVer, MhwRngServiceInfo* outInfo) {
    if (!name || !outInfo) return kMhwRngInvalidLease;
    if (std::strcmp(name, kMhwThkServiceName) == 0 && minVer <= kMhwThkApiVersion) {
        outInfo->structSize = sizeof(MhwRngServiceInfo);
        outInfo->version    = kMhwThkApiVersion;
        outInfo->ownerId    = 2U;
        outInfo->name       = kMhwThkServiceName;
        outInfo->apiTable   = &g_mockThkApi30;
        return 301ULL;
    }
    if (std::strcmp(name, kMhwCritServiceName) == 0 && minVer <= kMhwCritApiVersion) {
        outInfo->structSize = sizeof(MhwRngServiceInfo);
        outInfo->version    = kMhwCritApiVersion;
        outInfo->ownerId    = 3U;
        outInfo->name       = kMhwCritServiceName;
        outInfo->apiTable   = &g_mockCritApi30;
        return 302ULL;
    }
    return kMhwRngInvalidLease;
}
void __fastcall Fake_ReleaseService30(MhwRngServiceLease /*lease*/) {}

void __cdecl CaptureChatPrintfAsync30(const char* fmt, ...) {
    char buf[1024]{};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    g_mockSvc30.asyncChats.emplace_back(buf);
}

// ---- Test 37: Better-IN-Q Loadout Metadata, Hub Apply-Before-Depart, In-Quest Unchanged (-1) vs
//               Changed (ResetToHub -> HubApply -> Depart -1), Cross-User Mismatch Safety,
//               Pre-Record Loadout Selection & Studio IPC (`GetBetterInqSets` / `SetTapeBiqMeta`) ----
MockBiqLoadoutState g_mockBiq37{};

std::int32_t MockBiq37_Release(BetterINQ_Session) { return BETTERINQ_OK; }
std::int32_t MockBiq37_GetStatus(BetterINQ_Session, BetterINQ_Status* outStatus) {
    if (!outStatus) return BETTERINQ_ERR_INVALID_ARG;
    *outStatus = g_mockBiq37.status;
    outStatus->structSize = sizeof(BetterINQ_Status);
    outStatus->apiVersion = BETTERINQ_API_VERSION_1;
    return BETTERINQ_OK;
}
std::int32_t MockBiq37_ListSets(BetterINQ_Session, BetterINQ_SetInfo* buf, std::uint32_t cap, std::uint32_t* outCount) {
    const std::uint32_t total = static_cast<std::uint32_t>(g_mockBiq37.sets.size());
    if (outCount) *outCount = total;
    if (!buf || cap == 0U) return BETTERINQ_OK;
    if (cap < total) return BETTERINQ_ERR_INVALID_ARG;
    for (std::uint32_t i = 0U; i < total; ++i) buf[i] = g_mockBiq37.sets[i];
    return BETTERINQ_OK;
}
std::int32_t MockBiq37_ListFoods(BetterINQ_Session, BetterINQ_FoodInfo* buf, std::uint32_t cap, std::uint32_t* outCount) {
    const std::uint32_t total = static_cast<std::uint32_t>(g_mockBiq37.foods.size());
    if (outCount) *outCount = total;
    if (!buf || cap == 0U) return BETTERINQ_OK;
    if (cap < total) return BETTERINQ_ERR_INVALID_ARG;
    for (std::uint32_t i = 0U; i < total; ++i) buf[i] = g_mockBiq37.foods[i];
    return BETTERINQ_OK;
}
std::int32_t MockBiq37_RequestResetOnly(BetterINQ_Session, std::uint64_t* outReqId) {
    ++g_mockBiq37.resetOnlyCount;
    g_mockBiq37.callLog.push_back("ResetOnly");
    g_mockBiq37.status.restartStage = 1;
    if (outReqId) *outReqId = ++g_mockBiq37.nextReqId;
    return BETTERINQ_OK;
}
std::int32_t MockBiq37_RequestQueueSet(BetterINQ_Session, std::int32_t setId, std::uint64_t* outReqId) {
    // Enforce crash invariant in test too: QueueSet must ONLY be called in Hub (stage == 1)!
    if (g_mockBiq37.status.stage != 1U) {
        g_mockBiq37.callLog.push_back("CRASH_QueueSetOutsideHub");
        return BETTERINQ_ERR_UNSAFE_STAGE;
    }
    ++g_mockBiq37.queueSetCount;
    g_mockBiq37.lastQueueSetId   = setId;
    g_mockBiq37.status.activeSet = setId;
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "QueueSet:%d", setId);
    g_mockBiq37.callLog.push_back(buf);
    if (outReqId) *outReqId = ++g_mockBiq37.nextReqId;
    return BETTERINQ_OK;
}
std::int32_t MockBiq37_RequestRestart(BetterINQ_Session,
                                      const BetterINQ_RestartParams* paramsOrNull,
                                      std::uint64_t* outReqId) {
    ++g_mockBiq37.restartCount;
    g_mockBiq37.lastRestartFlg = paramsOrNull ? paramsOrNull->flags : 0U;
    g_mockBiq37.lastRestartSet = paramsOrNull ? paramsOrNull->setId : -99;
    char buf[48]{};
    std::snprintf(buf, sizeof(buf), "Restart:set=%d", g_mockBiq37.lastRestartSet);
    g_mockBiq37.callLog.push_back(buf);
    g_mockBiq37.status.restartStage = 1;
    if (outReqId) *outReqId = ++g_mockBiq37.nextReqId;
    return BETTERINQ_OK;
}
std::int32_t MockBiq37_GetCommandStatus(BetterINQ_Session, std::uint64_t, BetterINQ_CommandStatus* outStatus) {
    if (!outStatus) return BETTERINQ_ERR_INVALID_ARG;
    outStatus->structSize = sizeof(BetterINQ_CommandStatus);
    outStatus->state      = BETTERINQ_CMD_COMPLETED;
    outStatus->result     = BETTERINQ_OK;
    return BETTERINQ_OK;
}

// ---- Test 44: Turbo Tier-2 Backend `cDraw` Neutralizer (`sRender::dispatchRenderWorkers`),
//               `RenderSkipController`, DX11/DX12 Neutralizers, Parity Handoff,
//               9-Hook Integration, Zero-D3D-Mutation Guard, IPC SetFfMode & INI Persistence ----
MockDispatchRender44 g_mockDispatch44{};

void __fastcall FakeDispatchRenderOrig44(std::uintptr_t sMhRender) {
    ++g_mockDispatch44.origCalls;
    g_mockDispatch44.lastSMhRender = sMhRender;
}

// ---- Test 45: Automatic `MasterSeed` Save / Play / F0 / `applyrng` / Restore Lifecycle ----
MockSeedState45 g_mockSeed45{};

std::uint64_t __fastcall Fake45_GetMasterSeed() {
    return g_mockSeed45.liveSeed;
}

void __fastcall Fake45_SetMasterSeed(std::uint64_t seed, bool resetEpoch) {
    g_mockSeed45.liveSeed       = seed;
    g_mockSeed45.lastSetSeed    = seed;
    g_mockSeed45.lastResetEpoch = resetEpoch;
    ++g_mockSeed45.setSeedCalls;
    g_mockSeed45.lastSetSeedSeq = ++g_mockSeed45.seqCounter;
    if (resetEpoch) {
        ++g_mockSeed45.resetEpochCalls;
    }
}

std::uint64_t __fastcall Fake45_ResetEpoch() {
    return ++g_mockSeed45.resetEpochCalls;
}

std::int32_t __cdecl MockBiq45_GetStatus(BetterINQ_Session, BetterINQ_Status* outStatus) {
    if (!outStatus) return BETTERINQ_ERR_INVALID_ARG;
    std::memset(outStatus, 0, sizeof(*outStatus));
    outStatus->structSize      = sizeof(*outStatus);
    outStatus->apiVersion      = BETTERINQ_API_VERSION_1;
    outStatus->ready           = 1U;
    outStatus->enabled         = 1U;
    outStatus->characterLinked = 1U;
    outStatus->startupReady    = 1U;
    outStatus->loading         = static_cast<std::uint8_t>(g_mockSeed45.biqLoading);
    outStatus->stage           = 2U;
    outStatus->questId         = 66845;
    outStatus->activeSet       = -1;
    outStatus->food            = -1;
    outStatus->restartStage    = static_cast<std::int32_t>(g_mockSeed45.biqRestartStage);
    return BETTERINQ_OK;
}

std::int32_t __cdecl MockBiq45_RequestRestart(BetterINQ_Session,
                                              const BetterINQ_RestartParams*,
                                              std::uint64_t* outRequestId) {
    g_mockSeed45.lastRestartReqSeq = ++g_mockSeed45.seqCounter;
    g_mockSeed45.seedAtRestartReq  = g_mockSeed45.liveSeed;
    if (outRequestId) *outRequestId = 4501ULL;
    return BETTERINQ_OK;
}

std::int32_t __cdecl MockBiq45_GetCommandStatus(BetterINQ_Session,
                                                std::uint64_t,
                                                BetterINQ_CommandStatus* outStatus) {
    if (!outStatus) return BETTERINQ_ERR_INVALID_ARG;
    outStatus->structSize = sizeof(*outStatus);
    outStatus->state      = BETTERINQ_CMD_COMPLETED;
    outStatus->result     = BETTERINQ_OK;
    outStatus->reserved   = 0U;
    return BETTERINQ_OK;
}

// ---- Test 46: MIRA v3.6 AutoReseedOnQuest suppression across ALL active TAS modes,
//               pre-restart 0-ULP seed roll for fresh Recording, TakeOverRecord preservation & v3.5 compat ----
MockAutoReseed46 g_mockAr46;

std::uint64_t __fastcall Fake46_GetMasterSeed() { return g_mockAr46.liveSeed; }
void __fastcall Fake46_SetMasterSeed(std::uint64_t seed, bool) {
    g_mockAr46.liveSeed       = seed;
    g_mockAr46.lastSetSeedSeq = ++g_mockAr46.seqCounter;
    ++g_mockAr46.setSeedCalls;
}
std::uint64_t __fastcall Fake46_GenerateRandomSeed() {
    ++g_mockAr46.genCalls;
    return g_mockAr46.nextGenSeed++;
}
bool __fastcall Fake46_SetAutoReseedOnQuest(bool enabled) {
    g_mockAr46.autoReseedEnabled = enabled;
    return true;
}
bool __fastcall Fake46_IsAutoReseedOnQuestEnabled() { return g_mockAr46.autoReseedEnabled; }
bool __fastcall Fake46_SetAutoReseedSuppressed(MhwRngPluginId ownerId, bool suppressed) {
    g_mockAr46.lastSuppressOwner = ownerId;
    g_mockAr46.suppressed        = suppressed;
    if (suppressed) ++g_mockAr46.suppressTrueCalls;
    else ++g_mockAr46.suppressFalseCalls;
    return true;
}
bool __fastcall Fake46_IsAutoReseedSuppressed() { return g_mockAr46.suppressed; }

std::int32_t __cdecl MockBiq46_GetStatus(BetterINQ_Session, BetterINQ_Status* outStatus) {
    if (!outStatus) return BETTERINQ_ERR_INVALID_ARG;
    std::memset(outStatus, 0, sizeof(*outStatus));
    outStatus->structSize      = sizeof(*outStatus);
    outStatus->apiVersion      = BETTERINQ_API_VERSION_1;
    outStatus->ready           = 1U;
    outStatus->enabled         = 1U;
    outStatus->characterLinked = 1U;
    outStatus->startupReady    = 1U;
    outStatus->loading         = static_cast<std::uint8_t>(g_mockAr46.biqLoading);
    outStatus->stage           = g_mockAr46.biqStage;
    outStatus->questId         = 66845;
    outStatus->activeSet       = -1;
    outStatus->food            = -1;
    outStatus->restartStage    = g_mockAr46.biqRestartStage;
    return BETTERINQ_OK;
}

std::int32_t __cdecl MockBiq46_RequestRestart(BetterINQ_Session,
                                              const BetterINQ_RestartParams*,
                                              std::uint64_t* outRequestId) {
    g_mockAr46.lastRestartReqSeq      = ++g_mockAr46.seqCounter;
    g_mockAr46.seedAtRestartReq       = g_mockAr46.liveSeed;
    g_mockAr46.suppressedAtRestartReq = g_mockAr46.suppressed;
    if (outRequestId) *outRequestId = 4601ULL;
    return BETTERINQ_OK;
}

// ============================================================================
//  Test 47: Auto-Record Mode (`tas/auto/`), Unified Quest-Completion Auto-Save
//           (AutoRec + Manual Record + TakeOverRecord), Rolling Prune,
//           Safe `auto/` Virtual Prefix, IPC/SHM/INI & Multiplayer Guards (#65/#67/#69)
// ============================================================================
void DeleteAllFilesInDir47(const std::string& dir) {
    WIN32_FIND_DATAA fd{};
    HANDLE h = ::FindFirstFileA((dir + "\\*").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) continue;
            ::DeleteFileA((dir + "\\" + fd.cFileName).c_str());
        } while (::FindNextFileA(h, &fd) != 0);
        ::FindClose(h);
    }
}

std::vector<std::string> ListMtasInDir47(const std::string& dir) {
    std::vector<std::string> out;
    WIN32_FIND_DATAA fd{};
    HANDLE h = ::FindFirstFileA((dir + "\\*.mtas").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) continue;
            out.emplace_back(fd.cFileName);
        } while (::FindNextFileA(h, &fd) != 0);
        ::FindClose(h);
    }
    return out;
}

// ============================================================================
//  Test 48: Live Bug Regressions (#89, #104) — AutoRec ResetOnly Guard,
//           WaitingControl Village-Return Exit, QuestID Adoption vs Clean Abort,
//           Pre-Record RNG Profile Restore, Manual-Overrides-AutoRec Notice &
//           Hub-Depart WaitingLeave 2500ms Stall Limit
// ============================================================================
std::mutex               g_t48Mx;
std::vector<std::string> g_t48Logs;
std::vector<std::string> g_t48Chats;
void __cdecl CaptureLog48(MhwRngPluginId, const char* fmt, ...) {
    if (!fmt) return;
    char buf[1024]{};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    std::lock_guard<std::mutex> lk(g_t48Mx);
    g_t48Logs.emplace_back(buf);
}
void __cdecl CaptureChatPrintfAsync48(const char* fmt, ...) {
    if (!fmt) return;
    char buf[1024]{};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    std::lock_guard<std::mutex> lk(g_t48Mx);
    g_t48Chats.emplace_back(buf);
}

// ---- Test 56: Stage P2-A Pass 2 — sNetwork::move Throttle (#19), Line 15 Split-Pass MT (#20) & Extended Profiler ----
Test56Obs g_t56{};

void __fastcall Observe_NetMove_56(std::uintptr_t) {
    ++g_t56.netMoveCalls;
}

void __fastcall Observe_OrigMoveLine_56(std::uintptr_t, std::uint32_t lineIdx) {
    ++g_t56.origMoveLineCalls;
    g_t56.lastOrigMoveLine = lineIdx;
}

void __fastcall Mock_UnitGenericMove_56(std::uintptr_t unit) {
    g_t56.serialOrderUnits.push_back(unit);
    if (g_t56.fakeMain) {
        g_t56.serialObservedCC.push_back(
            *reinterpret_cast<const std::uint32_t*>(g_t56.fakeMain + tas::addr::kOffMainThreadNum));
    }
    // Increment per-unit perf counters like real `cUnit::genericMove @ 0x142229020`
    *reinterpret_cast<std::uint32_t*>(unit + tas::addr::kOffUnitPerfUsAccum)   += 7U;
    *reinterpret_cast<std::uint32_t*>(unit + tas::addr::kOffUnitPerfCallCount) += 1U;
}

void __fastcall Mock_ExecuteJob_56(std::uintptr_t sMain,
                                   std::uint32_t flags,
                                   void* jobsVoid,
                                   std::uint32_t count,
                                   std::uintptr_t arg5) {
    ++g_t56.execJobCalls;
    g_t56.obsExecJobCC    = *reinterpret_cast<const std::uint32_t*>(sMain + tas::addr::kOffMainThreadNum);
    g_t56.obsExecJobD0    = *reinterpret_cast<const std::uint32_t*>(sMain + tas::addr::kOffMainRequestThreadNum);
    g_t56.obsExecJobMask  = tas::TasEngine::Instance().GetFfMtActiveScopeMaskForTest();
    g_t56.obsExecJobCount = (flags == 0U && arg5 == 0U) ? count : 0U;
    g_t56.execJobUnits.clear();
    const auto* jobs = reinterpret_cast<const tas::UnitJobItem*>(jobsVoid);
    for (std::uint32_t i = 0U; i < count; ++i) {
        if (jobs[i].fn == reinterpret_cast<std::uintptr_t>(&Mock_UnitGenericMove_56) &&
            jobs[i].flags == 0U) {
            g_t56.execJobUnits.push_back(jobs[i].arg0);
        }
    }
    if (g_t56.throwInExecJob) {
        throw 0x5656;
    }
    if (g_t56.runTripTest) {
        std::thread worker([]() {
            MhwRngDrawContext ctx{};
            ctx.structSize    = sizeof(MhwRngDrawContext);
            ctx.callSiteRva   = 0x01FBCEEDU;
            ctx.origReturnRva = 0x01FBCEEDU;
            ctx.sourceKind    = kMhwRngSrcMtNrandGlobal;
            tas::TasEngine::Instance().SimulateGlobalRngObserverForTest(&ctx);
        });
        worker.join();
        const tas::FfMtStatusSnapshot snap = tas::TasEngine::Instance().GetFfMtStatusSnapshot();
        g_t56.tripOk = snap.tripwireTripped &&
                       snap.tripwireRva == 0x01FBCEEDU &&
                       snap.tripDiag.valid &&
                       snap.tripDiag.scopeMask == g_t56.expectedTripScope;
    }
}

