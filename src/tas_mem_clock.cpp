#include "tas_engine_internal.h"

namespace tas::engine_detail {

NetSessionStatus ClassifyNetworkSessionSEH(std::uintptr_t sNet) noexcept {
    if (!IsUserPtr(sNet)) return NetSessionStatus::Unknown;
    __try {
        for (std::size_t k = 0U; k < 4U; ++k) {
            const std::size_t off = addr::kOffNetworkQuestSession + k * sizeof(std::uintptr_t);
            const std::uintptr_t wrap = *reinterpret_cast<const volatile std::uintptr_t*>(sNet + off);
            if (!IsUserPtr(wrap)) continue;
            const std::uintptr_t db = *reinterpret_cast<const volatile std::uintptr_t*>(wrap + addr::kOffSessionWrapperDb);
            if (!IsUserPtr(db)) continue;
            const std::uint8_t flags = *reinterpret_cast<const volatile std::uint8_t*>(db + addr::kOffSessionDbOnlineFlags);
            if ((flags & 1U) != 0U) return NetSessionStatus::OnlineSession;
        }
        return NetSessionStatus::StrictlyOffline;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return NetSessionStatus::Unknown;
    }
}

bool NeutralizeParallelContactsSEH(std::uintptr_t exeBase,
                                   std::uintptr_t mhMain,
                                   bool captureOrig,
                                   std::uint8_t outOrig[3],
                                   bool& outCaptured,
                                   bool& outWroteNonZero) noexcept {
    outCaptured     = false;
    outWroteNonZero = false;
    if (exeBase == 0U || !IsUserPtr(mhMain)) return false;
    __try {
        const std::uintptr_t sColl = *reinterpret_cast<const volatile std::uintptr_t*>(mhMain + addr::kOffMhMainCollision);
        if (!IsUserPtr(sColl)) return false;
        const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(sColl);
        if (vft != exeBase + addr::kRvaMhCollisionVft) return false;
        const std::uint8_t en = *reinterpret_cast<const volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderEnabledFlag);
        if (en > 1U) return false;

        const std::uint8_t b0 = *reinterpret_cast<const volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderSetupParallel);
        const std::uint8_t b1 = *reinterpret_cast<const volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderContactParallel);
        const std::uint8_t b2 = *reinterpret_cast<const volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderPhase3Parallel);
        if (captureOrig && outOrig) {
            outOrig[0]  = b0;
            outOrig[1]  = b1;
            outOrig[2]  = b2;
            outCaptured = true;
        }
        *reinterpret_cast<volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderSetupParallel)   = 0U;
        *reinterpret_cast<volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderContactParallel) = 0U;
        *reinterpret_cast<volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderPhase3Parallel)  = 0U;
        outWroteNonZero = (b0 != 0U || b1 != 0U || b2 != 0U);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadParallelContactsStateSEH(std::uintptr_t exeBase,
                                  std::uintptr_t mhMain,
                                  std::uint8_t outVals[3],
                                  std::uint8_t& outCollEnabled) noexcept {
    if (outVals) {
        outVals[0] = 0U;
        outVals[1] = 0U;
        outVals[2] = 0U;
    }
    outCollEnabled = 0xFFU;
    if (exeBase == 0U || !IsUserPtr(mhMain)) return false;
    __try {
        const std::uintptr_t sColl = *reinterpret_cast<const volatile std::uintptr_t*>(mhMain + addr::kOffMhMainCollision);
        if (!IsUserPtr(sColl)) return false;
        const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(sColl);
        if (vft != exeBase + addr::kRvaMhCollisionVft) return false;
        outCollEnabled = *reinterpret_cast<const volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderEnabledFlag);
        if (outVals) {
            outVals[0] = *reinterpret_cast<const volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderSetupParallel);
            outVals[1] = *reinterpret_cast<const volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderContactParallel);
            outVals[2] = *reinterpret_cast<const volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderPhase3Parallel);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool RestoreParallelContactsSEH(std::uintptr_t exeBase,
                                std::uintptr_t mhMain,
                                const std::uint8_t saved[3]) noexcept {
    if (exeBase == 0U || !IsUserPtr(mhMain) || !saved) return false;
    __try {
        const std::uintptr_t sColl = *reinterpret_cast<const volatile std::uintptr_t*>(mhMain + addr::kOffMhMainCollision);
        if (!IsUserPtr(sColl)) return false;
        const std::uintptr_t vft = *reinterpret_cast<const volatile std::uintptr_t*>(sColl);
        if (vft != exeBase + addr::kRvaMhCollisionVft) return false;
        const std::uint8_t en = *reinterpret_cast<const volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderEnabledFlag);
        if (en > 1U) return false;

        *reinterpret_cast<volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderSetupParallel)   = saved[0];
        *reinterpret_cast<volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderContactParallel) = saved[1];
        *reinterpret_cast<volatile std::uint8_t*>(sColl + addr::kOffMhCollColliderPhase3Parallel)  = saved[2];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Pure POD SEH helpers for temporary Steam session/quest join blocking (#244, 0 new hooks, KERNEL32-only).
bool ReadSteamSessionSlotSEH(std::uintptr_t exeBase,
                             std::uintptr_t exeEnd,
                             std::size_t slot,
                             SteamSessionSlotInfo& out) noexcept {
    out = SteamSessionSlotInfo{};
    if (slot >= 2U || exeBase == 0U || (exeBase + addr::kRvaSNetworkPtr + sizeof(std::uintptr_t)) > exeEnd) {
        return false;
    }
    __try {
        const std::uintptr_t sNet = *reinterpret_cast<const volatile std::uintptr_t*>(exeBase + addr::kRvaSNetworkPtr);
        if (!IsUserPtr(sNet)) return false;
        const std::size_t sessOff = addr::kOffNetworkQuestSession + slot * sizeof(std::uintptr_t);
        const std::uintptr_t sess = *reinterpret_cast<const volatile std::uintptr_t*>(sNet + sessOff);
        if (!IsUserPtr(sess)) return false;
        const std::uintptr_t sessVft = *reinterpret_cast<const volatile std::uintptr_t*>(sess);
        if (sessVft != exeBase + addr::kRvaNetworkSessionVft) return false;
        const std::uintptr_t ss = *reinterpret_cast<const volatile std::uintptr_t*>(sess + addr::kOffNetworkSessionSteamDriver);
        if (!IsUserPtr(ss)) return false;
        const std::uintptr_t ssVft = *reinterpret_cast<const volatile std::uintptr_t*>(ss);
        if (ssVft != exeBase + addr::kRvaSteamSessionVft) return false;

        const std::uint8_t  isLocked  = *reinterpret_cast<const volatile std::uint8_t*>(ss + addr::kOffSteamSessionIsLocked);
        const std::uint8_t  isHost    = *reinterpret_cast<const volatile std::uint8_t*>(ss + addr::kOffSteamSessionIsHost);
        const std::uint8_t  isOnline  = *reinterpret_cast<const volatile std::uint8_t*>(ss + addr::kOffSteamSessionIsOnline);
        const std::uint32_t lobbyType = *reinterpret_cast<const volatile std::uint32_t*>(ss + addr::kOffSteamSessionLobbyType);
        const std::uint64_t lobbyId   = *reinterpret_cast<const volatile std::uint64_t*>(ss + addr::kOffSteamSessionLobbyId);
        if (isLocked > 1U || isHost > 1U || isOnline > 1U || lobbyType > 2U) return false;

        out.valid        = true;
        out.steamSession = ss;
        out.lobbyId      = lobbyId;
        out.isLocked     = isLocked;
        out.isHost       = isHost;
        out.isOnline     = isOnline;
        out.lobbyType    = lobbyType;
        out.hostOnline   = (isOnline == 1U && isHost == 1U && lobbyId != 0ULL);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        out = SteamSessionSlotInfo{};
        return false;
    }
}

bool ApplySteamSessionLockSEH(std::uintptr_t exeBase,
                              std::uintptr_t exeEnd,
                              std::uintptr_t steamSession,
                              std::uint8_t targetLocked,
                              std::uint32_t curLobbyType,
                              std::uint32_t targetLobbyType,
                              TasEngine::SteamSessionApplyLobbyTypeFn testFnOrNull) noexcept {
    if (!IsUserPtr(steamSession)) return false;
    __try {
        *reinterpret_cast<volatile std::uint8_t*>(steamSession + addr::kOffSteamSessionIsLocked) = targetLocked;
        if (curLobbyType != targetLobbyType) {
            if (testFnOrNull != nullptr) {
                testFnOrNull(steamSession, targetLobbyType);
            } else if (exeBase != 0U &&
                       exeBase + addr::kRvaSteamSessionApplyLobbyType + sizeof(addr::kSteamSessionApplyLobbyTypeProto) <= exeEnd) {
                const std::uintptr_t fnAddr = exeBase + addr::kRvaSteamSessionApplyLobbyType;
                if (std::memcmp(reinterpret_cast<const void*>(fnAddr),
                                addr::kSteamSessionApplyLobbyTypeProto,
                                sizeof(addr::kSteamSessionApplyLobbyTypeProto)) == 0) {
                    const auto applyFn = reinterpret_cast<TasEngine::SteamSessionApplyLobbyTypeFn>(fnAddr);
                    applyFn(steamSession, targetLobbyType);
                }
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Inner volatile readers called EXCLUSIVELY inside ReadLine15UnitPuritySEH's __try block.
// NOTE: `mNodeCount (+0x158)` is intentionally NOT checked here (verified against mhw_15.23):
//   - `uMhModel::move @ 0x141FBCD4E` skips `0x1412DD9A0` when `!(+0x5C & 1)`.
//   - `uMhModel::move @ 0x141FBD001` & `uGimmickSpeedTree::move @ 0x141CF0ABB` tail-call `0x1412E0020`,
//     whose first instruction (`0x1412E0026`) immediately returns when `!(+0x5C & 1)`.
//   - `cpObjCollision::move @ 0x1412DD520` calls `vft[+0x78]` (`0x14023D430` ret no-op) and NEVER

bool VerifyWwiseWakeHelperSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    if (exeBase == 0U || exeEnd <= exeBase) return false;
    if (exeBase + addr::kRvaWwiseUpdateThreadWake + sizeof(addr::kWwiseUpdateThreadWakeProto) > exeEnd) {
        return false;
    }
    __try {
        return std::memcmp(reinterpret_cast<const void*>(exeBase + addr::kRvaWwiseUpdateThreadWake),
                           addr::kWwiseUpdateThreadWakeProto,
                           sizeof(addr::kWwiseUpdateThreadWakeProto)) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool VerifySCameraMoveHelperSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    if (exeBase == 0U || exeEnd <= exeBase) return false;
    if (exeBase + addr::kRvaSCameraMove + sizeof(addr::kSCameraMoveProto) > exeEnd) {
        return false;
    }
    __try {
        return std::memcmp(reinterpret_cast<const void*>(exeBase + addr::kRvaSCameraMove),
                           addr::kSCameraMoveProto,
                           sizeof(addr::kSCameraMoveProto)) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadWwiseQueue1UsageSEH(std::uintptr_t queue, std::uint32_t& outUsed) noexcept {
    outUsed = 0U;
    if (!IsUserPtr(queue)) return false;
    __try {
        const std::uint32_t w   = *reinterpret_cast<const volatile std::uint32_t*>(queue + addr::kOffWwiseQueue1WriteIdx);
        const std::uint32_t r   = *reinterpret_cast<const volatile std::uint32_t*>(queue + addr::kOffWwiseQueue1ReadIdx);
        const std::uint32_t cap = *reinterpret_cast<const volatile std::uint32_t*>(queue + addr::kOffWwiseQueue1Cap);
        return ComputeWwiseQueueUsed(w, r, cap, outUsed);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outUsed = 0U;
        return false;
    }
}

bool ReadWwiseReqOpcodeSEH(std::uintptr_t req, std::uint32_t& outOpcode) noexcept {
    outOpcode = 0U;
    if (!IsUserPtr(req)) return false;
    __try {
        outOpcode = *reinterpret_cast<const volatile std::uint32_t*>(req + addr::kOffWwiseReqOpcode);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outOpcode = 0U;
        return false;
    }
}

bool InvokeWwiseWakeSEH(std::uintptr_t exeBase,
                        std::uintptr_t exeEnd,
                        TasEngine::WwiseWakeFn wakeFn) noexcept {
    if (!wakeFn || exeBase == 0U || exeBase + addr::kRvaSWwiseDriverPtr + sizeof(std::uintptr_t) > exeEnd) {
        return false;
    }
    __try {
        const std::uintptr_t drv = *reinterpret_cast<const volatile std::uintptr_t*>(
            exeBase + addr::kRvaSWwiseDriverPtr);
        if (!IsUserPtr(drv)) return false;
        wakeFn(drv + addr::kOffWwiseDriverUpdateThread);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadWwiseManagerStatsSEH(std::uintptr_t exeBase,
                              std::uintptr_t exeEnd,
                              std::uint32_t& outGameObj,
                              std::uint32_t& outCulling,
                              std::uint32_t& outPendingStop) noexcept {
    outGameObj     = 0U;
    outCulling     = 0U;
    outPendingStop = 0U;
    if (exeBase == 0U || exeBase + addr::kRvaSWwiseManagerPtr + sizeof(std::uintptr_t) > exeEnd) {
        return false;
    }
    __try {
        const std::uintptr_t mgr = *reinterpret_cast<const volatile std::uintptr_t*>(
            exeBase + addr::kRvaSWwiseManagerPtr);
        if (!IsUserPtr(mgr)) return false;
        outGameObj     = *reinterpret_cast<const volatile std::uint32_t*>(mgr + addr::kOffWwiseMgrGameObjCount);
        outCulling     = *reinterpret_cast<const volatile std::uint32_t*>(mgr + addr::kOffWwiseMgrCullingCount);
        outPendingStop = *reinterpret_cast<const volatile std::uint32_t*>(mgr + addr::kOffWwiseMgrPendingStopCnt);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outGameObj     = 0U;
        outCulling     = 0U;
        outPendingStop = 0U;
        return false;
    }
}

bool PreserveMonotonicWallClockSEH(std::uintptr_t mhMain) noexcept {
    if (!IsUserPtr(mhMain)) return false;
    LARGE_INTEGER nowLi{};
    if (!::QueryPerformanceCounter(&nowLi)) return false;
    __try {
        const std::int64_t  qpcFreq    = *reinterpret_cast<const volatile std::int64_t*>(mhMain + addr::kOffMainQpcFreq);
        const std::int64_t  startTick  = *reinterpret_cast<const volatile std::int64_t*>(mhMain + addr::kOffMainStartQpcTick);
        const std::uint64_t curWallMs  = *reinterpret_cast<const volatile std::uint64_t*>(mhMain + addr::kOffMainWallMs);
        std::int64_t newStartTick = startTick;
        if (!ComputeMonotonicStartQpcTick(nowLi.QuadPart, startTick, qpcFreq, curWallMs, newStartTick)) {
            return false;
        }
        *reinterpret_cast<volatile std::int64_t*>(mhMain + addr::kOffMainStartQpcTick) = newStartTick;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadMainTimingFieldsSEH(std::uintptr_t mhMain,
                             std::uint64_t& outWallMs,
                             std::uint32_t& outWallFrame,
                             std::uint8_t&  outFixedFr,
                             float&         outFpsLimit,
                             std::uint32_t& outReqThreads,
                             std::uint8_t&  outPauseNext,
                             std::uint8_t&  outPausedIdle) noexcept {
    if (!IsUserPtr(mhMain)) return false;
    __try {
        outWallMs     = *reinterpret_cast<const std::uint64_t*>(mhMain + addr::kOffMainWallMs);
        outWallFrame  = *reinterpret_cast<const std::uint32_t*>(mhMain + addr::kOffMainWallFrame);
        outFixedFr    = *reinterpret_cast<const std::uint8_t*>(mhMain + addr::kOffMainFixedFrameRate);
        outFpsLimit   = *reinterpret_cast<const float*>(mhMain + addr::kOffMainFpsLimit);
        outReqThreads = *reinterpret_cast<const std::uint32_t*>(mhMain + addr::kOffMainRequestThreadNum);
        outPauseNext  = *reinterpret_cast<const std::uint8_t*>(mhMain + addr::kOffMainPauseNextFrame);
        outPausedIdle = *reinterpret_cast<const std::uint8_t*>(mhMain + addr::kOffMainPausedIdleFrame);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadMainThreadFieldsSEH(std::uintptr_t mhMain,
                             std::uint8_t&  outCreated,
                             std::uint32_t& outThreadNum,
                             std::uint32_t& outReqThreadNum) noexcept {
    outCreated      = 0U;
    outThreadNum    = 0U;
    outReqThreadNum = 0U;
    if (!IsUserPtr(mhMain)) return false;
    __try {
        outCreated      = *reinterpret_cast<const std::uint8_t*>(mhMain + addr::kOffMainThreadsCreated);
        outThreadNum    = *reinterpret_cast<const std::uint32_t*>(mhMain + addr::kOffMainThreadNum);
        outReqThreadNum = *reinterpret_cast<const std::uint32_t*>(mhMain + addr::kOffMainRequestThreadNum);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool WriteMainThreadNumsSEH(std::uintptr_t mhMain,
                            bool           writeActiveThreadNum,
                            std::uint32_t  activeThreadNum,
                            std::uint32_t  reqThreadNum) noexcept {
    if (!IsUserPtr(mhMain)) return false;
    __try {
        *reinterpret_cast<volatile std::uint32_t*>(mhMain + addr::kOffMainRequestThreadNum) = reqThreadNum;
        if (writeActiveThreadNum &&
            *reinterpret_cast<const std::uint8_t*>(mhMain + addr::kOffMainThreadsCreated) != 0U) {
            *reinterpret_cast<volatile std::uint32_t*>(mhMain + addr::kOffMainThreadNum) = activeThreadNum;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool StopPadVibrationSEH(std::uintptr_t sMhPad, bool resetPrevWallMs) noexcept {
    if (!IsUserPtr(sMhPad)) return false;
    __try {
        *reinterpret_cast<volatile std::uint8_t*>(sMhPad + addr::kOffSMhPadStopVibReq0) = 1U;
        *reinterpret_cast<volatile std::uint8_t*>(sMhPad + addr::kOffSMhPadStopVibReq1) = 1U;
        *reinterpret_cast<volatile std::uint8_t*>(sMhPad + addr::kOffSMhPadStopVibReq2) = 1U;
        *reinterpret_cast<volatile std::uint8_t*>(sMhPad + addr::kOffSMhPadStopVibReq3) = 1U;
        if (resetPrevWallMs) {
            *reinterpret_cast<volatile std::uint64_t*>(sMhPad + addr::kOffSMhPadPrevWallMs) = 0ULL;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void StopPadVibrationViaExeSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, bool resetPrevWallMs) noexcept {
    if (!exeBase || (exeBase + addr::kRvaSMhPadPtr + 8U) > exeEnd) return;
    __try {
        const std::uintptr_t pad = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhPadPtr);
        if (IsUserPtr(pad)) {
            (void)StopPadVibrationSEH(pad, resetPrevWallMs);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ClampPadPrevWallMsSEH(std::uintptr_t sMhPad, std::uintptr_t mhMain) noexcept {
    if (!IsUserPtr(sMhPad) || !IsUserPtr(mhMain)) return;
    __try {
        const std::uint64_t wallMs = *reinterpret_cast<const std::uint64_t*>(mhMain + addr::kOffMainWallMs);
        const std::uint64_t prevMs = *reinterpret_cast<const std::uint64_t*>(sMhPad + addr::kOffSMhPadPrevWallMs);
        if (prevMs > wallMs) {
            *reinterpret_cast<volatile std::uint64_t*>(sMhPad + addr::kOffSMhPadPrevWallMs) = 0ULL;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool WriteMainPauseRegsSEH(std::uintptr_t mhMain,
                           std::uint8_t   skip,
                           std::uint8_t   pause,
                           std::uint8_t   pauseNext,
                           std::int32_t   stepCount) noexcept {
    if (!IsUserPtr(mhMain)) return false;
    __try {
        *reinterpret_cast<volatile std::int32_t*>(mhMain + addr::kOffMainStepCount)      = stepCount;
        *reinterpret_cast<volatile std::uint8_t*>(mhMain + addr::kOffMainPauseNextFrame) = pauseNext;
        *reinterpret_cast<volatile std::uint8_t*>(mhMain + addr::kOffMainSkip)           = skip;
        *reinterpret_cast<volatile std::uint8_t*>(mhMain + addr::kOffMainPause)          = pause;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool WriteMainTurboRegsSEH(std::uintptr_t exeBase,
                           std::uintptr_t mhMain,
                           std::uint8_t   fixedFr,
                           float          fpsLimit,
                           std::uint32_t  swapInterval) noexcept {
    if (!IsUserPtr(mhMain)) return false;
    __try {
        *reinterpret_cast<volatile std::uint8_t*>(mhMain + addr::kOffMainFixedFrameRate) = fixedFr;
        *reinterpret_cast<volatile float*>(mhMain + addr::kOffMainFpsLimit)              = fpsLimit;
        if (exeBase) {
            const std::uintptr_t render = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhRenderPtr);
            if (IsUserPtr(render)) {
                *reinterpret_cast<volatile std::uint32_t*>(render + addr::kOffRenderSwapInterval) = swapInterval;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool WriteRenderSwapIntervalSEH(std::uintptr_t exeBase, std::uint32_t swapInterval) noexcept {
    if (!exeBase) return false;
    __try {
        const std::uintptr_t render = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhRenderPtr);
        if (!IsUserPtr(render)) return false;
        *reinterpret_cast<volatile std::uint32_t*>(render + addr::kOffRenderSwapInterval) = swapInterval;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadSwapIntervalSEH(std::uintptr_t exeBase, std::uint32_t& outSwapInterval) noexcept {
    outSwapInterval = 1U;
    if (!exeBase) return false;
    __try {
        const std::uintptr_t render = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhRenderPtr);
        if (!IsUserPtr(render)) return false;
        outSwapInterval = *reinterpret_cast<const std::uint32_t*>(render + addr::kOffRenderSwapInterval);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool EnforceFixedFpsAndVirtualClockSEH(std::uintptr_t mhMain,
                                       float          targetFps,
                                       std::uint64_t  virtualMs,
                                       std::uint32_t  virtualWallFrame) noexcept {
    if (!IsUserPtr(mhMain)) return false;
    const float        safeFps = SanitizeTargetFps(targetFps);
    const std::uint8_t fixReg  = IsLegacyFixed60Fps(safeFps) ? 1U : 0U;
    const float        dt60    = ComputeFixedDt60(safeFps);
    const float        dtSec   = ComputeFixedDtSec(safeFps);
    __try {
        // Restore deterministic FPS/delta immediately post-orig (#236/#237) so FUN_14248D760 (0x14248D785)
        // and all sMain::move/render subsystems see 100% bit-identical sMhMain in 1x, RECORD, and TURBO!
        // Note: +0x58 (`mTargetFps`) stays 60.0f (engine base tick unit); +0x5C = safeFps,
        // +0x60 = 1U at 60 FPS (bit-exact legacy) or 0U at non-60 FPS (e.g. 90 FPS -> dt60 = 60/90).
        *reinterpret_cast<volatile float*>(mhMain + addr::kOffMainFpsLimit)              = safeFps;
        *reinterpret_cast<volatile std::uint8_t*>(mhMain + addr::kOffMainFixedFrameRate) = fixReg;
        *reinterpret_cast<volatile float*>(mhMain + addr::kOffMainAvgFps)                = safeFps;
        *reinterpret_cast<volatile float*>(mhMain + addr::kOffMainInstFps)               = safeFps;
        *reinterpret_cast<volatile float*>(mhMain + addr::kOffMainDeltaTime)             = dt60;
        *reinterpret_cast<volatile float*>(mhMain + addr::kOffMainDeltaSec)              = dtSec;
        *reinterpret_cast<volatile float*>(mhMain + addr::kOffMainGlobalSpeed)           = 1.0f;
        *reinterpret_cast<volatile float*>(mhMain + addr::kOffMainDeltaAccum)            = 0.0f;
        *reinterpret_cast<volatile std::uint64_t*>(mhMain + addr::kOffMainWallMs)        = virtualMs;
        *reinterpret_cast<volatile std::uint64_t*>(mhMain + addr::kOffMainGameMs)        = virtualMs;
        *reinterpret_cast<volatile std::uint32_t*>(mhMain + addr::kOffMainWallFrame)     = virtualWallFrame;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Per-thread combat-context scope for `Hook_ObjColConsumeContacts` -> `OnObjColTieBreakRngPre` (#241/#282)

bool ReadRenderDrawBufParitySEH(std::uintptr_t sMhRender, std::uint32_t& outParity) noexcept {
    outParity = 0U;
    if (!IsUserPtr(sMhRender)) return false;
    __try {
        outParity = *reinterpret_cast<const volatile std::uint32_t*>(sMhRender + addr::kOffRenderDrawBufParity) & 1U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outParity = 0U;
        return false;
    }
}

} // namespace tas::engine_detail
