#include "tas_engine_internal.h"

namespace tas::engine_detail {

bool IsUnitInEnemyList(std::uintptr_t unit, std::uintptr_t sEnemy) noexcept {
    if (!IsUserPtr(unit) || !IsUserPtr(sEnemy)) return false;
    for (std::size_t slot = 0U; slot < addr::kSEnemyListMax; ++slot) {
        const std::uintptr_t aiEm = *reinterpret_cast<const std::uintptr_t*>(
            sEnemy + addr::kOffSEnemyList + slot * 8U);
        if (!IsUserPtr(aiEm)) continue;
        const std::uintptr_t em = *reinterpret_cast<const std::uintptr_t*>(aiEm + addr::kOffAiEmParent);
        if (em == unit) return true;
    }
    return false;
}

bool IsCombatUnit(std::uintptr_t u,
                  std::uintptr_t mainPlayer,
                  std::uintptr_t mainWeapon,
                  std::uintptr_t subWeapon,
                  std::uintptr_t auxWeapon,
                  std::uintptr_t sEnemy) noexcept {
    if (!IsUserPtr(u)) return false;
    if (mainPlayer != 0U && u == mainPlayer) return true;
    if (mainWeapon != 0U && u == mainWeapon) return true;
    if (subWeapon  != 0U && u == subWeapon)  return true;
    if (auxWeapon  != 0U && u == auxWeapon)  return true;
    return IsUnitInEnemyList(u, sEnemy);
}

bool IsCombatCollisionSEH(std::uintptr_t exeBase,
                          std::uintptr_t exeEnd,
                          std::uintptr_t cpObjCol) noexcept {
    if (!IsUserPtr(cpObjCol) || !exeBase || exeEnd <= exeBase) return true; // Safe default: combat (condId=0)
    __try {
        const std::uintptr_t mainPlayer = FindMainPlayerSEH(exeBase, exeEnd);
        std::uintptr_t mainWeapon = 0U;
        std::uintptr_t subWeapon  = 0U;
        std::uintptr_t auxWeapon  = 0U;
        if (IsUserPtr(mainPlayer)) {
            const std::uintptr_t wp = *reinterpret_cast<const std::uintptr_t*>(mainPlayer + addr::kOffPlWeapon);
            if (IsUserPtr(wp)) {
                mainWeapon = wp;
                const std::uintptr_t wsub = *reinterpret_cast<const std::uintptr_t*>(wp + addr::kOffWpSubModel);
                if (IsUserPtr(wsub)) subWeapon = wsub;
            }
            const std::uintptr_t waux = *reinterpret_cast<const std::uintptr_t*>(mainPlayer + addr::kOffPlWeaponAux);
            if (IsUserPtr(waux)) auxWeapon = waux;
        }
        std::uintptr_t sEnemy = 0U;
        if ((exeBase + addr::kRvaSEnemyPtr + 8U) <= exeEnd) {
            const std::uintptr_t se = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSEnemyPtr);
            if (IsUserPtr(se)) sEnemy = se;
        }
        if (mainPlayer == 0U && sEnemy == 0U) return true; // Safe fallback when world singletons unavailable

        const std::uintptr_t ownerUnit = *reinterpret_cast<const std::uintptr_t*>(
            cpObjCol + addr::kOffObjColOwnerUnit);
        if (IsCombatUnit(ownerUnit, mainPlayer, mainWeapon, subWeapon, auxWeapon, sEnemy)) return true;

        // Also check active contact targets (+0x28) so hunter projectiles/Clutch Claw/slinger
        // units colliding with a monster (or any attack hitting the hunter) stay on condId=0!
        const std::int32_t rawCount = *reinterpret_cast<const std::int32_t*>(cpObjCol + addr::kOffObjColContactCount);
        if (rawCount > 0) {
            const std::uint32_t count = (rawCount > static_cast<std::int32_t>(addr::kObjColContactMax))
                                            ? addr::kObjColContactMax
                                            : static_cast<std::uint32_t>(rawCount);
            const auto* base = reinterpret_cast<const std::uint8_t*>(cpObjCol + addr::kOffObjColContactArray);
            for (std::uint32_t i = 0U; i < count; ++i) {
                const std::uintptr_t rec = reinterpret_cast<std::uintptr_t>(
                    base + static_cast<std::size_t>(i) * addr::kObjColContactStride);
                if (*reinterpret_cast<const std::uint32_t*>(rec + addr::kOffContactRecTier) == 0U) continue;
                const std::uintptr_t tgt = *reinterpret_cast<const std::uintptr_t*>(
                    rec + addr::kOffContactRecTargetUnit);
                if (IsCombatUnit(tgt, mainPlayer, mainWeapon, subWeapon, auxWeapon, sEnemy)) return true;
            }
        }
        return false; // Non-combat ambient endemic life / stage prop collision
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return true; // Safe default on fault: preserve condId=0
    }
}


bool CheckPlayerControllableSEH(std::uintptr_t exeBase,
                                std::uintptr_t exeEnd,
                                std::uintptr_t uPlayer,
                                std::uintptr_t cmdCtrl) noexcept {
    if (!exeBase || !IsUserPtr(uPlayer) || !IsUserPtr(cmdCtrl)) return false;
    __try {
        const std::uintptr_t owner = *reinterpret_cast<const std::uintptr_t*>(cmdCtrl + addr::kOffCmdCtrlOwner);
        if (owner != uPlayer) return false;

        // Check game/cutscene input lock on sMhPad (+0xE78)
        const std::uintptr_t pad = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhPadPtr);
        if (IsUserPtr(pad)) {
            const std::uint32_t gameLock = *reinterpret_cast<const std::uint32_t*>(pad + addr::kOffSMhPadGameLockA);
            if ((gameLock & 1U) != 0U) return false;
        }

        // Fast-path check matching 0x141230010 (`cmp byte ptr [uPlayer + 0xE44C], 0 -> return 1`)
        const std::uint8_t restrictFlag = *reinterpret_cast<const std::uint8_t*>(
            uPlayer + addr::kOffPlCommandRestrictFlag);
        if (restrictFlag == 0U) return true;

        // Fallback to native `cPlayerCommandController::isCommandAllowedA(cmdCtrl, 0)`
        const std::uintptr_t fnAddr = exeBase + addr::kRvaIsCommandAllowedA;
        if (fnAddr >= exeBase && fnAddr < exeEnd) {
            const auto fn = reinterpret_cast<IsCommandAllowedFn>(fnAddr);
            return fn(cmdCtrl, 0) != 0U;
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool TryReadArenaShortcutPageSEH(std::uintptr_t sUserData, std::uint32_t& outPage) noexcept {
    outPage = 0U;
    if (!IsUserPtr(sUserData)) return false;
    __try {
        const std::uint32_t pg = *reinterpret_cast<const std::uint32_t*>(
            sUserData + addr::kOffSUserDataArenaShortcutPage);
        outPage = (pg < 4U) ? pg : 0U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outPage = 0U;
        return false;
    }
}

bool TryWriteArenaShortcutPageSEH(std::uintptr_t sUserData, std::uint32_t page) noexcept {
    if (!IsUserPtr(sUserData)) return false;
    const std::uint32_t clamped = (page < 4U) ? page : 0U;
    __try {
        *reinterpret_cast<volatile std::uint32_t*>(
            sUserData + addr::kOffSUserDataArenaShortcutPage) = clamped;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadShortcutPageSEH(std::uintptr_t exeBase,
                         std::uintptr_t exeEnd,
                         std::uint32_t& outPage,
                         std::uint32_t* outArenaPage,
                         bool*          outHasArena) noexcept {
    outPage = 0U;
    if (outArenaPage) *outArenaPage = 0U;
    if (outHasArena) *outHasArena = false;
    if (!exeBase || (exeBase + addr::kRvaSUserDataPtr + 8U) > exeEnd) return false;
    std::uintptr_t ud = 0U;
    bool okMain = false;
    __try {
        ud = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSUserDataPtr);
        if (!IsUserPtr(ud)) return false;
        const std::int32_t slotIdx = *reinterpret_cast<const std::int32_t*>(ud + addr::kOffUserDataSlotIdx);
        if (slotIdx < 0 || slotIdx >= 3) return false;
        const std::uintptr_t saveBase = *reinterpret_cast<const std::uintptr_t*>(ud + addr::kOffUserDataSaveArray);
        if (!IsUserPtr(saveBase)) return false;
        const std::uintptr_t activeSave =
            saveBase + static_cast<std::size_t>(slotIdx) * addr::kSaveSlotStride;
        const std::uint32_t pg = *reinterpret_cast<const std::uint32_t*>(activeSave + addr::kOffSaveShortcutPage);
        outPage = (pg < 4U) ? pg : 0U;
        okMain = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outPage = 0U;
        return false;
    }
    if (okMain && outArenaPage && outHasArena) {
        std::uint32_t arenaPg = 0U;
        if (TryReadArenaShortcutPageSEH(ud, arenaPg)) {
            *outArenaPage = arenaPg;
            *outHasArena  = true;
        }
    }
    return okMain;
}

bool WriteShortcutPageSEH(std::uintptr_t exeBase,
                          std::uintptr_t exeEnd,
                          std::uint32_t  page,
                          bool           writeArena,
                          std::uint32_t  arenaPage) noexcept {
    if (!exeBase || (exeBase + addr::kRvaSUserDataPtr + 8U) > exeEnd) return false;
    const std::uint32_t clamped = (page < 4U) ? page : 0U;
    std::uintptr_t ud = 0U;
    bool okMain = false;
    __try {
        ud = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSUserDataPtr);
        if (!IsUserPtr(ud)) return false;
        const std::int32_t slotIdx = *reinterpret_cast<const std::int32_t*>(ud + addr::kOffUserDataSlotIdx);
        if (slotIdx < 0 || slotIdx >= 3) return false;
        const std::uintptr_t saveBase = *reinterpret_cast<const std::uintptr_t*>(ud + addr::kOffUserDataSaveArray);
        if (!IsUserPtr(saveBase)) return false;
        const std::uintptr_t activeSave =
            saveBase + static_cast<std::size_t>(slotIdx) * addr::kSaveSlotStride;
        *reinterpret_cast<volatile std::uint32_t*>(activeSave + addr::kOffSaveShortcutPage) = clamped;
        okMain = true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (okMain && writeArena) {
        const std::uint32_t targetArena = (arenaPage < 4U) ? arenaPage : clamped;
        (void)TryWriteArenaShortcutPageSEH(ud, targetArena);
    }
    return okMain;
}

bool ReadKbActiveDeviceSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint8_t& outDev) noexcept {
    outDev = 0U;
    if (!exeBase || (exeBase + addr::kRvaSMhKeyboardPtr + 8U) > exeEnd) return false;
    __try {
        const std::uintptr_t sKb = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhKeyboardPtr);
        if (!IsUserPtr(sKb)) return false;
        const std::uint8_t v = *reinterpret_cast<const std::uint8_t*>(sKb + addr::kOffKbActiveDeviceFlag);
        outDev = (v != 0U) ? 1U : 0U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outDev = 0U;
        return false;
    }
}

bool WriteKbActiveDeviceSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint8_t dev) noexcept {
    if (!exeBase || (exeBase + addr::kRvaSMhKeyboardPtr + 8U) > exeEnd) return false;
    __try {
        const std::uintptr_t sKb = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhKeyboardPtr);
        if (!IsUserPtr(sKb)) return false;
        *reinterpret_cast<volatile std::uint8_t*>(sKb + addr::kOffKbActiveDeviceFlag) = (dev != 0U) ? 1U : 0U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadQuestOutcomeSEH(std::uintptr_t exeBase,
                         std::uintptr_t exeEnd,
                         std::uint32_t& outState,
                         std::uint32_t& outStatus,
                         std::uint32_t& outEndResult,
                         std::uint32_t& outQuestId) noexcept {
    outState     = 0U;
    outStatus    = 0U;
    outEndResult = 0U;
    outQuestId   = 0U;
    if (!exeBase || (exeBase + addr::kRvaSQuestPtr + 8U) > exeEnd) return false;
    __try {
        const std::uintptr_t sq = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSQuestPtr);
        if (!IsUserPtr(sq)) return false;
        outState     = *reinterpret_cast<const std::uint32_t*>(sq + addr::kOffQuestState);
        outQuestId   = *reinterpret_cast<const std::uint32_t*>(sq + addr::kOffQuestId);
        outStatus    = *reinterpret_cast<const std::uint32_t*>(sq + addr::kOffQuestCategory);
        outEndResult = *reinterpret_cast<const std::uint32_t*>(sq + addr::kOffQuestEndResult);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool IsQuestClearOutcome(std::uint32_t qState, std::uint32_t qStatus, std::uint32_t qEndResult) noexcept {
    if (qState == addr::kQuestStateEndCountdown &&
        (qEndResult == addr::kQuestEndResultClear || qStatus == addr::kQuestStatusClear)) {
        return true;
    }
    return ((qState - 2U) <= 10U) && (qStatus == addr::kQuestStatusClear);
}

bool IsQuestFailOutcome(std::uint32_t qState, std::uint32_t qStatus, std::uint32_t qEndResult) noexcept {
    if (qState == addr::kQuestStateEndCountdown &&
        (qEndResult == addr::kQuestEndResultFail || qStatus == addr::kQuestStatusFail)) {
        return true;
    }
    return ((qState - 2U) <= 10U) && (qStatus == addr::kQuestStatusFail);
}

// Shared post-quest Clear/Fail/Reward/Settlement detector (#114/#126/#127):
// `sQuest+0x38` in `4..12` covers EndCountdown (4), post-countdown transition (5), and
// Reward/Settlement screen (7) while explicitly excluding Expedition / Guiding Lands (`0x0D` = 13)!
bool ReadQuestEndedStateSEH(std::uintptr_t exeBase,
                            std::uintptr_t exeEnd,
                            bool gotBiSt,
                            const BetterINQ_Status& biSt,
                            std::uint32_t* outQState,
                            std::uint32_t* outQStatus,
                            std::uint32_t* outQEndResult,
                            std::uint32_t* outQRawId) noexcept {
    std::uint32_t qState     = 0U;
    std::uint32_t qStatus    = 0U;
    std::uint32_t qEndResult = 0U;
    std::uint32_t qRawId     = 0U;
    const bool hasQuestMem = ReadQuestOutcomeSEH(exeBase, exeEnd, qState, qStatus, qEndResult, qRawId);
    if (outQState)     *outQState     = qState;
    if (outQStatus)    *outQStatus    = qStatus;
    if (outQEndResult) *outQEndResult = qEndResult;
    if (outQRawId)     *outQRawId     = qRawId;
    const bool nativeEnded = hasQuestMem &&
                             ((qState >= addr::kQuestStateEndCountdown && qState <= 12U) ||
                              IsQuestClearOutcome(qState, qStatus, qEndResult) ||
                              IsQuestFailOutcome(qState, qStatus, qEndResult));
    const bool biqEnded = gotBiSt && (biSt.stage == 4U || biSt.stage == 5U);
    return nativeEnded || biqEnded;
}

bool ReadIsVillageSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, bool& outIsVillage) noexcept {
    outIsVillage = false;
    if (!exeBase || (exeBase + addr::kRvaSMhAreaPtr + 8U) > exeEnd) return false;
    __try {
        const std::uintptr_t area = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhAreaPtr);
        if (!IsUserPtr(area)) return false;
        const std::uint8_t vil = *reinterpret_cast<const std::uint8_t*>(area + mhw1523::kOffAreaIsVillage);
        outIsVillage = (vil != 0U);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outIsVillage = false;
        return false;
    }
}


bool ReadQuestMultiplayerStateSEH(std::uintptr_t exeBase,
                                  std::uintptr_t exeEnd,
                                  bool inQuest,
                                  QuestMultiplayerState& out,
                                  bool allowPlayerUnitScan) noexcept {
    out = QuestMultiplayerState{};
    if (!exeBase || exeEnd <= exeBase) return false;
    (void)ReadIsVillageSEH(exeBase, exeEnd, out.isVillage);
    __try {
        // Signal 1: sNetwork Session 0 (+0x258 = 4P Quest Session ONLY; NEVER +0x260 16P Hub Lobby!)
        if ((exeBase + addr::kRvaSNetworkPtr + 8U) <= exeEnd) {
            const std::uintptr_t sNet = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSNetworkPtr);
            if (IsUserPtr(sNet)) {
                out.hasNetwork = true;
                const std::uintptr_t qWrap = *reinterpret_cast<const std::uintptr_t*>(sNet + addr::kOffNetworkQuestSession);
                if (IsUserPtr(qWrap)) {
                    const std::uintptr_t qDb = *reinterpret_cast<const std::uintptr_t*>(qWrap + addr::kOffSessionWrapperDb);
                    if (IsUserPtr(qDb)) {
                        const std::uint8_t flags = *reinterpret_cast<const std::uint8_t*>(qDb + addr::kOffSessionDbOnlineFlags);
                        if ((flags & 1U) != 0U) {
                            out.questSessionOnline = true;
                            const std::uint32_t memCnt  = *reinterpret_cast<const std::uint32_t*>(qDb + addr::kOffSessionDbMemberCount);
                            const std::uint32_t hostIdx = *reinterpret_cast<const std::uint32_t*>(qDb + addr::kOffSessionDbHostIdx);
                            const std::uint32_t selfIdx = *reinterpret_cast<const std::uint32_t*>(qDb + addr::kOffSessionDbSelfIdx);
                            out.questMemberCount = memCnt;
                            out.hostIdx          = hostIdx;
                            out.selfIdx          = selfIdx;
                            if (memCnt >= 1U && hostIdx <= 15U && selfIdx <= 15U && hostIdx != selfIdx) {
                                out.isGuest = true;
                            }
                            if ((memCnt > 1U && memCnt <= 16U) || out.isGuest) {
                                out.isMultiplayer = true;
                            }
                        }
                    }
                }
            }
        }

        // Signal 2 (quest map ONLY: `allowPlayerUnitScan && inQuest && !isVillage`):
        // live remote human uPlayer* units in sPlayer+0xAE48.
        // 1) MUST skip while `isVillage == true` (Gathering Hub holds up to 16 Hub players in sPlayer+0xAE48)
        //    and while `allowPlayerUnitScan == false` (WaitingControl loading transition).
        // 2) MUST require `aliveQuestPlayers > 1U && localQuestPlayers > 0U && remoteQuestPlayers > 0U`:
        //    on quests with an opening CG (e.g. Q66845 Fatalis), right after `Auto-skipped opening quest CG`,
        //    the newly spawned solo local uPlayer appears in sPlayer+0xAE48 for ~1-2 frames (~29ms) BEFORE
        //    `0x1411A2860` runs its first tick to call `uHuman::setSpecialFlag(uPlayer, 0)` (setting bit 0 of
        //    `uPlayer+0x8938`). Without requiring a live local player AND >=2 total alive players, that sole
        //    uninitialized local uPlayer (`alive=1, local=0, remote=1`) falsely tripped multiplayer detection!
        if (allowPlayerUnitScan && inQuest && !out.isVillage && (exeBase + addr::kRvaSPlayerPtr + 8U) <= exeEnd) {
            const std::uintptr_t sPl = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSPlayerPtr);
            if (IsUserPtr(sPl)) {
                std::uint32_t cnt = *reinterpret_cast<const std::uint32_t*>(sPl + addr::kOffSPlayerGlobalCnt);
                if (cnt > 4U) cnt = 4U;
                for (std::uint32_t i = 0U; i < cnt; ++i) {
                    const std::uintptr_t up = *reinterpret_cast<const std::uintptr_t*>(
                        sPl + addr::kOffSPlayerGlobalArr + static_cast<std::size_t>(i) * 8U);
                    if (!IsUserPtr(up)) continue;
                    const std::uint32_t alive = *reinterpret_cast<const std::uint32_t*>(up + addr::kOffUnitAliveFlags);
                    if ((alive & 0x0EU) == 0U) continue;
                    ++out.aliveQuestPlayers;
                    const std::uint8_t plFlags = *reinterpret_cast<const std::uint8_t*>(up + addr::kOffPlMainFlags);
                    if ((plFlags & 1U) != 0U) {
                        ++out.localQuestPlayers;
                    } else {
                        ++out.remoteQuestPlayers;
                    }
                }
                if (out.aliveQuestPlayers > 1U && out.localQuestPlayers > 0U && out.remoteQuestPlayers > 0U) {
                    out.isMultiplayer = true;
                }
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}


bool ReadGuiOverlayBlockSEH(std::uintptr_t exeBase,
                            std::uintptr_t exeEnd,
                            std::uint8_t&  outBlocked) noexcept {
    outBlocked = 0U;
    if (!exeBase || (exeBase + addr::kRvaSMhGuiPtr + 8U) > exeEnd) return false;
    __try {
        const std::uintptr_t gui = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhGuiPtr);
        if (!IsUserPtr(gui)) return false;
        outBlocked = *reinterpret_cast<const std::uint8_t*>(gui + addr::kOffMhGuiOverlayBlock);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outBlocked = 0U;
        return false;
    }
}

bool CheckSkippableQuestCutsceneSEH(std::uintptr_t exeBase,
                                    std::uintptr_t exeEnd,
                                    std::uintptr_t mhMain,
                                    char& outPath) noexcept {
    outPath = 0;
    if (!exeBase || exeEnd <= exeBase) return false;
    __try {
        // Respect overlay / chat block flag (`sMhGUI + 0x146CA == 0`, #137/#138)
        if ((exeBase + addr::kRvaSMhGuiPtr + 8U) <= exeEnd) {
            const std::uintptr_t gui = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhGuiPtr);
            if (IsUserPtr(gui)) {
                const std::uint8_t blocked = *reinterpret_cast<const std::uint8_t*>(gui + addr::kOffMhGuiOverlayBlock);
                if (blocked != 0U) return false;
            }
        }

        if (!IsUserPtr(mhMain) && (exeBase + addr::kRvaSMhMainPtr + 8U) <= exeEnd) {
            mhMain = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhMainPtr);
        }
        if (!IsUserPtr(mhMain)) return false;

        const std::uintptr_t evDemo = *reinterpret_cast<const std::uintptr_t*>(mhMain + addr::kOffMhMainEventDemo);
        if (!IsUserPtr(evDemo)) return false;

        // Path A — Event Cutscenes (Fatalis Q66845 etc.): state==5, obj!=0, locked==0, skipReq==0
        const std::uint32_t  stA    = *reinterpret_cast<const std::uint32_t*>(evDemo + addr::kOffEventDemoState);
        const std::uintptr_t objA   = *reinterpret_cast<const std::uintptr_t*>(evDemo + addr::kOffEventDemoObj);
        const std::uint8_t   lockA  = *reinterpret_cast<const std::uint8_t*>(evDemo + addr::kOffEventDemoLocked);
        const std::uint8_t   skipA  = *reinterpret_cast<const std::uint8_t*>(evDemo + addr::kOffEventDemoSkipReq);
        if (stA == 5U && IsUserPtr(objA) && lockA == 0U && skipA == 0U) {
            outPath = 'A';
            return true;
        }

        // Path B — Short Quest/Arrival Mini-Demos: miniState==2, miniSkipReq==0, miniObj alive
        const std::uint32_t  stB   = *reinterpret_cast<const std::uint32_t*>(evDemo + addr::kOffEventDemoMiniState);
        const std::uint8_t   skipB = *reinterpret_cast<const std::uint8_t*>(evDemo + addr::kOffEventDemoMiniSkipReq);
        const std::uintptr_t objB  = *reinterpret_cast<const std::uintptr_t*>(evDemo + addr::kOffEventDemoMiniObj);
        if (stB == 2U && skipB == 0U && IsUserPtr(objB)) {
            const std::uint8_t aliveB = *reinterpret_cast<const std::uint8_t*>(objB + addr::kOffUnitAliveFlags);
            if ((aliveB & 0x0EU) != 0U) {
                outPath = 'B';
                return true;
            }
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outPath = 0;
        return false;
    }
}

// Exact match to `sEventDemo::isPlaying()` @ 0x141A839C0..0x141A83A13:
// returns true while any Path A event cutscene (`state > 1`), sub-demo slot, or Path B mini-demo (`miniState != 0`) is active.
bool IsEventDemoActiveSEH(std::uintptr_t exeBase,
                          std::uintptr_t exeEnd,
                          std::uintptr_t mhMain) noexcept {
    if (!exeBase || exeEnd <= exeBase) return false;
    __try {
        if (!IsUserPtr(mhMain) && (exeBase + addr::kRvaSMhMainPtr + 8U) <= exeEnd) {
            mhMain = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhMainPtr);
        }
        if (!IsUserPtr(mhMain)) return false;
        const std::uintptr_t evDemo = *reinterpret_cast<const std::uintptr_t*>(mhMain + addr::kOffMhMainEventDemo);
        if (!IsUserPtr(evDemo)) return false;

        if (*reinterpret_cast<const std::uint32_t*>(evDemo + addr::kOffEventDemoState) > 1U) return true;
        if (*reinterpret_cast<const std::uint32_t*>(evDemo + 0x00F8U) != 0U) return true;
        if (*reinterpret_cast<const std::uint32_t*>(evDemo + 0x0228U) != 0U) return true;
        if (*reinterpret_cast<const std::uint32_t*>(evDemo + 0x03B8U) != 0U) return true;
        if (*reinterpret_cast<const std::uint32_t*>(evDemo + 0x03DCU) != 0U) return true;
        if (*reinterpret_cast<const std::uint32_t*>(evDemo + 0x03E4U) != 0U) return true;
        if (*reinterpret_cast<const std::uint32_t*>(evDemo + 0x043CU) != 0U) return true;
        if (*reinterpret_cast<const std::uint32_t*>(evDemo + 0x0444U) != 0U) return true;
        if (*reinterpret_cast<const std::uint32_t*>(evDemo + addr::kOffEventDemoMiniState) != 0U) return true;
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::int32_t ReadQuestElapsedTicksQuickSEH(std::uintptr_t exeBase,
                                           std::uintptr_t exeEnd) noexcept {
    if (!exeBase || (exeBase + addr::kRvaSQuestPtr + 8U) > exeEnd) return -1;
    __try {
        const std::uintptr_t sQuest = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSQuestPtr);
        if (!IsUserPtr(sQuest)) return -1;
        const std::uint32_t qState = *reinterpret_cast<const std::uint32_t*>(sQuest + addr::kOffQuestState);
        const std::uint32_t qCat   = *reinterpret_cast<const std::uint32_t*>(sQuest + addr::kOffQuestCategory);
        if (qState < 2U || qCat < 2U) return -1;
        const std::uint8_t isUnlim = *reinterpret_cast<const std::uint8_t*>(sQuest + addr::kOffQuestIsUnlimited);
        if (isUnlim != 0U) {
            const std::int32_t ut = *reinterpret_cast<const std::int32_t*>(sQuest + addr::kOffQuestUnlimitedTicks);
            return (ut > 0) ? ut : 0;
        }
        const std::int32_t totalLim = *reinterpret_cast<const std::int32_t*>(sQuest + addr::kOffQuestTotalLimitTicks);
        const std::uint32_t limMin  = *reinterpret_cast<const std::uint32_t*>(sQuest + addr::kOffQuestTimeLimitMin);
        if (totalLim <= 0 && limMin == 0U) return -1;
        const std::int32_t total = (totalLim > 0)
            ? totalLim
            : static_cast<std::int32_t>(((limMin > 10000U) ? 10000U : limMin) * 3600U);
        const std::int32_t remain = *reinterpret_cast<const std::int32_t*>(sQuest + addr::kOffQuestRemainTicks);
        const std::int64_t diff   = static_cast<std::int64_t>(total) - static_cast<std::int64_t>(remain);
        return (diff > 0) ? static_cast<std::int32_t>(diff) : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool PulseCutsceneSkipButtonSEH(std::uintptr_t sMhPad, std::uint32_t& outMask) noexcept {
    outMask = 0U;
    if (!IsUserPtr(sMhPad)) return false;
    __try {
        std::uint32_t mask = *reinterpret_cast<const std::uint32_t*>(sMhPad + addr::kOffSMhPadActionSkipMask);
        if (mask == 0U) mask = kPadBitStart; // Fallback 0x10 if remap mask uninitialized
        const std::uintptr_t uiPad = sMhPad + addr::kOffSMhPadUi;
        *reinterpret_cast<volatile std::uint32_t*>(uiPad + addr::kOffCPadOn)   |= mask;
        *reinterpret_cast<volatile std::uint32_t*>(uiPad + addr::kOffCPadTrig) |= mask;
        outMask = mask;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outMask = 0U;
        return false;
    }
}


} // namespace tas::engine_detail
