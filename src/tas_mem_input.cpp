#include "tas_engine_internal.h"

namespace tas::engine_detail {

bool ReadPausedIdleFlagSEH(std::uintptr_t mhMain, std::uint8_t& outIdle) noexcept {
    outIdle = 0U;
    if (!IsUserPtr(mhMain)) return false;
    __try {
        outIdle = *reinterpret_cast<const std::uint8_t*>(mhMain + addr::kOffMainPausedIdleFrame);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadPauseNextFrameSEH(std::uintptr_t mhMain, std::uint8_t& outPauseNext) noexcept {
    outPauseNext = 0U;
    if (!IsUserPtr(mhMain)) return false;
    __try {
        outPauseNext = *reinterpret_cast<const std::uint8_t*>(mhMain + addr::kOffMainPauseNextFrame);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool ShouldEnforceGamepadUiMode(const TasFrame& frame) noexcept {
    if (frame.activeDevice != 0U) return false;
    if ((frame.flags & kTasFrameFlagHasMouse) != 0U &&
        (TasMouseStatePlAny(frame.mouse) || TasMouseStateUiAny(frame.mouse))) {
        return false;
    }
    if ((frame.kbmHotbarOn | frame.kbmHotbarTrig) != 0U) return false;
    for (int i = 0; i < 4; ++i) {
        if (frame.kbm.plTrig[i] != 0U) return false;
    }
    if (frame.kbm.uiTrig != 0ULL) return false;
    return true;
}


bool ReadGuiInputModeSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint32_t& outMode) noexcept {
    outMode = 0U;
    if (!exeBase || (exeBase + addr::kRvaSMhGuiPtr + 8U) > exeEnd) return false;
    __try {
        const std::uintptr_t gui = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhGuiPtr);
        if (!IsUserPtr(gui)) return false;
        outMode = *reinterpret_cast<const std::uint32_t*>(gui + addr::kOffMhGuiInputMode);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outMode = 0U;
        return false;
    }
}

bool WriteGuiInputModeSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd, std::uint32_t mode) noexcept {
    if (!exeBase || (exeBase + addr::kRvaSMhGuiPtr + 8U) > exeEnd) return false;
    __try {
        const std::uintptr_t gui = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhGuiPtr);
        if (!IsUserPtr(gui)) return false;
        *reinterpret_cast<volatile std::uint32_t*>(gui + addr::kOffMhGuiInputMode)  = mode;
        *reinterpret_cast<volatile std::uint32_t*>(gui + addr::kOffMhGuiButtonMode) = mode;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void EnforceGamepadUiModeSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    if (!exeBase) return;
    __try {
        if ((exeBase + addr::kRvaSMhGuiPtr + 8U) <= exeEnd) {
            const std::uintptr_t gui = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhGuiPtr);
            if (IsUserPtr(gui)) {
                *reinterpret_cast<volatile std::uint32_t*>(gui + addr::kOffMhGuiInputMode)  = 0U;
                *reinterpret_cast<volatile std::uint32_t*>(gui + addr::kOffMhGuiButtonMode) = 0U;
            }
        }
        if ((exeBase + addr::kRvaSMhKeyboardPtr + 8U) <= exeEnd) {
            const std::uintptr_t sKb = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhKeyboardPtr);
            if (IsUserPtr(sKb)) {
                *reinterpret_cast<volatile std::uint8_t*>(sKb + addr::kOffKbActiveDeviceFlag) = 0U;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void SuppressLiveMouseAndKbCamSEH(std::uintptr_t exeBase,
                                  bool suppressMouseButtons,
                                  bool setDiscardDelta) noexcept {
    if (!exeBase) return;
    __try {
        if (setDiscardDelta) {
            const std::uintptr_t sMouse = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMousePtr);
            if (IsUserPtr(sMouse)) {
                *reinterpret_cast<volatile std::uint8_t*>(sMouse + addr::kOffSMouseDiscardDelta) = 1U;
            }
        }
        const std::uintptr_t mhMouse = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhMousePtr);
        if (IsUserPtr(mhMouse)) {
            // Equalize prev=cur OS cursor pos so 0x140488C80 (`+0x160 != +0x1E0`) & 0x140489AC0
            // never flip sMhGUI+0x15D74 to Mouse (1) or sMhKeyboard+0x2C20 to 1 (#85/#91).
            const std::uint64_t uiPos = *reinterpret_cast<const std::uint64_t*>(mhMouse + addr::kOffSMhMouseUiPos);
            const std::uint64_t plPos = *reinterpret_cast<const std::uint64_t*>(mhMouse + addr::kOffSMhMousePlPos);
            *reinterpret_cast<volatile std::uint64_t*>(mhMouse + addr::kOffSMhMouseUiPrevPos) = uiPos;
            *reinterpret_cast<volatile std::uint64_t*>(mhMouse + addr::kOffSMhMousePlPrevPos) = plPos;

            *reinterpret_cast<volatile std::int32_t*>(mhMouse + addr::kOffSMhMouseDeltaX)  = 0;
            *reinterpret_cast<volatile std::int32_t*>(mhMouse + addr::kOffSMhMouseDeltaY)  = 0;
            *reinterpret_cast<volatile std::int32_t*>(mhMouse + addr::kOffSMhMouseDelta2X) = 0;
            *reinterpret_cast<volatile std::int32_t*>(mhMouse + addr::kOffSMhMouseDelta2Y) = 0;
            *reinterpret_cast<volatile std::int32_t*>(mhMouse + addr::kOffSMhMouseAccumX)  = 0;
            *reinterpret_cast<volatile std::int32_t*>(mhMouse + addr::kOffSMhMouseAccumY)  = 0;
            if (suppressMouseButtons) {
                *reinterpret_cast<volatile std::int32_t*>(mhMouse + addr::kOffSMhMouseWheel)      = 0;
                *reinterpret_cast<volatile std::uint32_t*>(mhMouse + addr::kOffSMhMouseBtnOn)     = 0U;
                *reinterpret_cast<volatile std::uint32_t*>(mhMouse + addr::kOffSMhMouseBtnTrig)   = 0U;
                *reinterpret_cast<volatile std::uint32_t*>(mhMouse + addr::kOffSMhMouseBtnRel)    = 0U;
                *reinterpret_cast<volatile std::uint32_t*>(mhMouse + addr::kOffSMhMouseBtnRep)    = 0U;
                *reinterpret_cast<volatile std::int32_t*>(mhMouse + addr::kOffSMhMouseUiWheel)    = 0;
                *reinterpret_cast<volatile std::uint32_t*>(mhMouse + addr::kOffSMhMouseUiBtnOn)   = 0U;
                *reinterpret_cast<volatile std::uint32_t*>(mhMouse + addr::kOffSMhMouseUiBtnTrig) = 0U;
                *reinterpret_cast<volatile std::uint32_t*>(mhMouse + addr::kOffSMhMouseUiBtnRel)  = 0U;
                *reinterpret_cast<volatile std::uint32_t*>(mhMouse + addr::kOffSMhMouseUiBtnRep)  = 0U;
            }
        }
        const std::uintptr_t sKb = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhKeyboardPtr);
        if (IsUserPtr(sKb)) {
            *reinterpret_cast<volatile float*>(sKb + addr::kOffKbCamYaw)   = 0.0f;
            *reinterpret_cast<volatile float*>(sKb + addr::kOffKbCamPitch) = 0.0f;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ArmMouseDiscardDeltaOnceSEH(std::uintptr_t exeBase) noexcept {
    if (!exeBase) return;
    __try {
        const std::uintptr_t sMouse = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMousePtr);
        if (IsUserPtr(sMouse)) {
            *reinterpret_cast<volatile std::uint8_t*>(sMouse + addr::kOffSMouseDiscardDelta) = 1U;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool ReadRawMouseDeltasSEH(std::uintptr_t sMhMouse,
                           std::int32_t& outDx,
                           std::int32_t& outDy,
                           std::int32_t& outWheel) noexcept {
    outDx    = 0;
    outDy    = 0;
    outWheel = 0;
    if (!IsUserPtr(sMhMouse)) return false;
    __try {
        outDx    = *reinterpret_cast<const std::int32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn0);
        outDy    = *reinterpret_cast<const std::int32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn1);
        outWheel = *reinterpret_cast<const std::int32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn2);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outDx    = 0;
        outDy    = 0;
        outWheel = 0;
        return false;
    }
}

void NeutralizeIdleMouseDeltasSEH(std::uintptr_t sMhMouse) noexcept {
    if (!IsUserPtr(sMhMouse)) return;
    __try {
        const std::uint64_t uiPos = *reinterpret_cast<const std::uint64_t*>(sMhMouse + addr::kOffSMhMouseUiPos);
        const std::uint64_t plPos = *reinterpret_cast<const std::uint64_t*>(sMhMouse + addr::kOffSMhMousePlPos);
        *reinterpret_cast<volatile std::uint64_t*>(sMhMouse + addr::kOffSMhMouseUiPrevPos) = uiPos;
        *reinterpret_cast<volatile std::uint64_t*>(sMhMouse + addr::kOffSMhMousePlPrevPos) = plPos;

        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn0)  = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn1)  = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn2)  = 0U;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDeltaX)    = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDeltaY)    = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseUiWheel)   = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDelta2X)   = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDelta2Y)   = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseWheel)     = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseAccumX)    = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseAccumY)    = 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool IsPadOverlayLockedSEH(std::uintptr_t sMhPad) noexcept {
    if (!IsUserPtr(sMhPad)) return false;
    __try {
        const std::uint32_t lockA = *reinterpret_cast<const std::uint32_t*>(sMhPad + addr::kOffSMhPadLockMaskA);
        const std::uint32_t lockB = *reinterpret_cast<const std::uint32_t*>(sMhPad + addr::kOffSMhPadLockMaskB);
        return (lockA == 0xFFFFFFFFU) || (lockB == 0xFFFFFFFFU);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadMergedPadRightStickAndR3SEH(std::uintptr_t sMhPad,
                                     float& outRx,
                                     float& outRy,
                                     bool& outR3Down) noexcept {
    outRx     = 0.0f;
    outRy     = 0.0f;
    outR3Down = false;
    if (!IsUserPtr(sMhPad)) return false;
    __try {
        const std::uintptr_t pMerged = sMhPad + addr::kOffSMhPadMerged;
        outRx     = *reinterpret_cast<const float*>(pMerged + addr::kOffCPadRx);
        outRy     = *reinterpret_cast<const float*>(pMerged + addr::kOffCPadRy);
        outR3Down = ((*reinterpret_cast<const std::uint32_t*>(pMerged + addr::kOffCPadOn)) & kPadBitR3) != 0U;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outRx     = 0.0f;
        outRy     = 0.0f;
        outR3Down = false;
        return false;
    }
}

void StripPadRightStickAndR3SEH(std::uintptr_t sMhPad) noexcept {
    if (!IsUserPtr(sMhPad)) return;
    constexpr std::uint32_t kStripMask = 0x00F00000U | kPadBitR3;
    __try {
        const std::uintptr_t bases[3] = {
            sMhPad + addr::kOffSMhPadMerged,
            sMhPad + addr::kOffSMhPadGame,
            sMhPad + addr::kOffSMhPadUi
        };
        for (int i = 0; i < 3; ++i) {
            const std::uintptr_t p = bases[i];
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadOn)   &= ~kStripMask;
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadTrig) &= ~kStripMask;
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadRel)  &= ~kStripMask;
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadRep)  &= ~kStripMask;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRx)            = 0.0f;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRy)            = 0.0f;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRMag)          = 0.0f;
            auto* pHold = reinterpret_cast<volatile float*>(p + addr::kOffCPadHoldSec);
            pHold[2]  = 0.0f;
            pHold[20] = 0.0f;
            pHold[21] = 0.0f;
            pHold[22] = 0.0f;
            pHold[23] = 0.0f;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ClearUnfocusedPadLockoutSEH(std::uintptr_t sMhPad) noexcept {
    if (!IsUserPtr(sMhPad)) return;
    __try {
        auto* pA = reinterpret_cast<volatile std::uint32_t*>(sMhPad + addr::kOffSMhPadLockMaskA);
        auto* pB = reinterpret_cast<volatile std::uint32_t*>(sMhPad + addr::kOffSMhPadLockMaskB);
        if (*pA == 0xFFFFFFFFU) *pA = 0U;
        if (*pB == 0xFFFFFFFFU) *pB = 0U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool CapturePadChannelsSEH(std::uintptr_t sMhPad, TasPadChannel outCh[2]) noexcept {
    if (!IsUserPtr(sMhPad)) return false;
    __try {
        const std::uintptr_t bases[2] = { sMhPad + addr::kOffSMhPadGame, sMhPad + addr::kOffSMhPadUi };
        for (int i = 0; i < 2; ++i) {
            const std::uintptr_t p = bases[i];
            outCh[i].on   = *reinterpret_cast<const std::uint32_t*>(p + addr::kOffCPadOn);
            outCh[i].trg  = *reinterpret_cast<const std::uint32_t*>(p + addr::kOffCPadTrig);
            outCh[i].rel  = *reinterpret_cast<const std::uint32_t*>(p + addr::kOffCPadRel);
            outCh[i].rep  = *reinterpret_cast<const std::uint32_t*>(p + addr::kOffCPadRep);
            outCh[i].lx   = *reinterpret_cast<const float*>(p + addr::kOffCPadLx);
            outCh[i].ly   = *reinterpret_cast<const float*>(p + addr::kOffCPadLy);
            outCh[i].rx   = *reinterpret_cast<const float*>(p + addr::kOffCPadRx);
            outCh[i].ry   = *reinterpret_cast<const float*>(p + addr::kOffCPadRy);
            outCh[i].lMag = *reinterpret_cast<const float*>(p + addr::kOffCPadLMag);
            outCh[i].rMag = *reinterpret_cast<const float*>(p + addr::kOffCPadRMag);
            outCh[i].lt   = *reinterpret_cast<const float*>(p + addr::kOffCPadLt);
            outCh[i].rt   = *reinterpret_cast<const float*>(p + addr::kOffCPadRt);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool InjectPadChannelsSEH(std::uintptr_t exeBase,
                          std::uintptr_t exeEnd,
                          std::uintptr_t sMhPad,
                          const TasFrame& frame,
                          float holdSec[2][32],
                          float dtSec,
                          bool setDiscardDelta) noexcept {
    if (!IsUserPtr(sMhPad)) return false;
    __try {
        // Note: unfocused/overlay 0xFFFFFFFF lockout on +0xE58/+0xE68 is cleared post-orig in
        // OnSMhPadMove before the !inActiveSimTick_ early return (covering active, idle & WaitingControl ticks).
        const std::uintptr_t bases[2] = { sMhPad + addr::kOffSMhPadGame, sMhPad + addr::kOffSMhPadUi };
        for (int ch = 0; ch < 2; ++ch) {
            const std::uintptr_t p  = bases[ch];
            const TasPadChannel& src = frame.pad[ch];
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadOn)   = src.on;
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadTrig) = src.trg;
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadRel)  = src.rel;
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadRep)  = src.rep;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadLx)           = src.lx;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadLy)           = src.ly;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRx)           = src.rx;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRy)           = src.ry;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadLMag)         = src.lMag;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRMag)         = src.rMag;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadLt)           = src.lt;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRt)           = src.rt;

            auto* pHold = reinterpret_cast<volatile float*>(p + addr::kOffCPadHoldSec);
            for (std::uint32_t b = 0U; b < 32U; ++b) {
                if (((src.on >> b) & 1U) != 0U) {
                    holdSec[ch][b] += dtSec;
                } else {
                    holdSec[ch][b] = 0.0f;
                }
                pHold[b] = holdSec[ch][b];
            }
        }

        // Leak #3 (#144/#145): mirror gameplay pad[0] into merged cPad (+0xC28) so no stray reader sees live pad state
        {
            const std::uintptr_t pMerged = sMhPad + addr::kOffSMhPadMerged;
            const TasPadChannel& src     = frame.pad[0];
            *reinterpret_cast<volatile std::uint32_t*>(pMerged + addr::kOffCPadOn)   = src.on;
            *reinterpret_cast<volatile std::uint32_t*>(pMerged + addr::kOffCPadTrig) = src.trg;
            *reinterpret_cast<volatile std::uint32_t*>(pMerged + addr::kOffCPadRel)  = src.rel;
            *reinterpret_cast<volatile std::uint32_t*>(pMerged + addr::kOffCPadRep)  = src.rep;
            *reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadLx)           = src.lx;
            *reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadLy)           = src.ly;
            *reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadRx)           = src.rx;
            *reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadRy)           = src.ry;
            *reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadLMag)         = src.lMag;
            *reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadRMag)         = src.rMag;
            *reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadLt)           = src.lt;
            *reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadRt)           = src.rt;
            auto* pHold = reinterpret_cast<volatile float*>(pMerged + addr::kOffCPadHoldSec);
            for (std::uint32_t b = 0U; b < 32U; ++b) {
                pHold[b] = holdSec[0][b];
            }
        }

        // Ordering guard (#60 §2.3): zero live mouse/kb camera deltas & equalize mouse prev=cur ONLY
        // (do NOT clobber Hook #6's injected PL/UI mouse buttons or wheel!).
        SuppressLiveMouseAndKbCamSEH(exeBase, false, setDiscardDelta);

        // Keep sMhGUI+0x15D74/+0x15D78 and sMhKeyboard+0x2C20 locked to Gamepad (0) on gamepad frames
        // so uGUIHudItemRingShortcut uses R-stick+R3 instead of Mouse Middle Click (#85/#91).
        if (ShouldEnforceGamepadUiMode(frame)) {
            EnforceGamepadUiModeSEH(exeBase, exeEnd);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void ZeroAllPadChannelsSEH(std::uintptr_t sMhPad) noexcept {
    if (!IsUserPtr(sMhPad)) return;
    __try {
        const std::uintptr_t bases[3] = {
            sMhPad + addr::kOffSMhPadMerged,
            sMhPad + addr::kOffSMhPadGame,
            sMhPad + addr::kOffSMhPadUi
        };
        for (int i = 0; i < 3; ++i) {
            const std::uintptr_t p = bases[i];
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadOn)   = 0U;
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadTrig) = 0U;
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadRel)  = 0U;
            *reinterpret_cast<volatile std::uint32_t*>(p + addr::kOffCPadRep)  = 0U;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadLx)           = 0.0f;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadLy)           = 0.0f;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRx)           = 0.0f;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRy)           = 0.0f;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadLMag)         = 0.0f;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRMag)         = 0.0f;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadLt)           = 0.0f;
            *reinterpret_cast<volatile float*>(p + addr::kOffCPadRt)           = 0.0f;
            auto* pHold = reinterpret_cast<volatile float*>(p + addr::kOffCPadHoldSec);
            for (std::uint32_t b = 0U; b < 32U; ++b) {
                pHold[b] = 0.0f;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ZeroAllPadChannelsPreservingCgSkipSEH(std::uintptr_t sMhPad, bool* outSkipTriggered) noexcept {
    if (outSkipTriggered) *outSkipTriggered = false;
    if (!IsUserPtr(sMhPad)) return;
    std::uint32_t liveSkipOn   = 0U;
    std::uint32_t liveSkipTrig = 0U;
    __try {
        std::uint32_t mask = *reinterpret_cast<const std::uint32_t*>(sMhPad + addr::kOffSMhPadActionSkipMask);
        if (mask == 0U) mask = kPadBitStart; // Fallback 0x10 if remap mask uninitialized
        const std::uintptr_t uiPad = sMhPad + addr::kOffSMhPadUi;
        liveSkipOn   = (*reinterpret_cast<const std::uint32_t*>(uiPad + addr::kOffCPadOn))   & mask;
        liveSkipTrig = (*reinterpret_cast<const std::uint32_t*>(uiPad + addr::kOffCPadTrig)) & mask;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        liveSkipOn   = 0U;
        liveSkipTrig = 0U;
    }
    ZeroAllPadChannelsSEH(sMhPad);
    if ((liveSkipOn | liveSkipTrig) != 0U) {
        __try {
            const std::uintptr_t uiPad = sMhPad + addr::kOffSMhPadUi;
            *reinterpret_cast<volatile std::uint32_t*>(uiPad + addr::kOffCPadOn)   = liveSkipOn;
            *reinterpret_cast<volatile std::uint32_t*>(uiPad + addr::kOffCPadTrig) = liveSkipTrig;
            if (outSkipTriggered && liveSkipTrig != 0U) {
                *outSkipTriggered = true;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
}

void SetKeyboardSuppressPreOrigSEH(std::uintptr_t sMhKb) noexcept {
    if (!IsUserPtr(sMhKb)) return;
    __try {
        auto* pMask = reinterpret_cast<volatile std::uint32_t*>(sMhKb + addr::kOffKbSuppressMask);
        *pMask = (*pMask) | 1U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ClearKeyboardSuppressPreOrigSEH(std::uintptr_t sMhKb) noexcept {
    if (!IsUserPtr(sMhKb)) return;
    __try {
        auto* pMask = reinterpret_cast<volatile std::uint32_t*>(sMhKb + addr::kOffKbSuppressMask);
        *pMask = (*pMask) & ~1U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool ReadKbActiveDevicePtrSEH(std::uintptr_t sMhKb, std::uint8_t& outDev) noexcept {
    outDev = 0U;
    if (!IsUserPtr(sMhKb)) return false;
    __try {
        outDev = *reinterpret_cast<const std::uint8_t*>(sMhKb + addr::kOffKbActiveDeviceFlag);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        outDev = 0U;
        return false;
    }
}

void FilterKeyboardForManualCgSkipPostOrigSEH(std::uintptr_t sMhKb,
                                              char cgPath,
                                              bool restoreActiveDevice,
                                              std::uint8_t savedActiveDevice,
                                              bool* outSkipTriggered) noexcept {
    if (outSkipTriggered) *outSkipTriggered = false;
    if (!IsUserPtr(sMhKb)) return;
    // Matches `0x140485d40` (`sMhKeyboard::isActionTrig`) called by `sEventDemo`:
    // Path A (`0x141a85a21`) checks action 0x15; Path B (`0x141a874f9`) checks action 0x15 or 1.
    const std::uint32_t skipMask = (cgPath == 'B') ? addr::kKbActionCgSkipMaskB : addr::kKbActionCgSkipMaskA;
    __try {
        auto* pOn  = reinterpret_cast<volatile std::uint32_t*>(sMhKb + addr::kOffKbActionOnBase);
        auto* pTrg = reinterpret_cast<volatile std::uint32_t*>(sMhKb + addr::kOffKbActionTrigBase);
        auto* pRel = reinterpret_cast<volatile std::uint32_t*>(sMhKb + addr::kOffKbActionRelBase);
        auto* pRep = reinterpret_cast<volatile std::uint32_t*>(sMhKb + addr::kOffKbActionRepBase);

        const std::uint32_t keepOn  = pOn[0]  & skipMask;
        const std::uint32_t keepTrg = pTrg[0] & skipMask;

        pOn[0]  = keepOn;
        pTrg[0] = keepTrg;
        if (outSkipTriggered && keepTrg != 0U) {
            *outSkipTriggered = true;
        }
        pRel[0] = 0U;
        pRep[0] = 0U;
        for (int i = 1; i < 4; ++i) {
            pOn[i]  = 0U;
            pTrg[i] = 0U;
            pRel[i] = 0U;
            pRep[i] = 0U;
        }

        auto* pHold = reinterpret_cast<volatile float*>(sMhKb + addr::kOffKbActionHoldBase);
        for (std::uint32_t id = 0U; id < addr::kKbActionHoldCount; ++id) {
            pHold[id] = 0.0f;
        }

        *reinterpret_cast<volatile std::uint64_t*>(sMhKb + addr::kOffKbUiOn)   = 0ULL;
        *reinterpret_cast<volatile std::uint64_t*>(sMhKb + addr::kOffKbUiTrig) = 0ULL;
        *reinterpret_cast<volatile std::uint64_t*>(sMhKb + addr::kOffKbUiRel)  = 0ULL;
        *reinterpret_cast<volatile std::uint64_t*>(sMhKb + addr::kOffKbUiRep)  = 0ULL;
        *reinterpret_cast<volatile std::uint64_t*>(sMhKb + addr::kOffKbUiAux)  = 0ULL;

        // Match `sMhKeyboard::move` suppressed-branch camera/timer defaults (`0x140485e42..0x140485e9d`)
        *reinterpret_cast<volatile float*>(sMhKb + addr::kOffKbCamTimer0)        = 0.01f;
        *reinterpret_cast<volatile float*>(sMhKb + addr::kOffKbCamTimer1)        = 0.01f;
        *reinterpret_cast<volatile float*>(sMhKb + addr::kOffKbCamYaw)           = 0.0f;
        *reinterpret_cast<volatile float*>(sMhKb + addr::kOffKbCamPitch)         = 0.0f;
        *reinterpret_cast<volatile float*>(sMhKb + addr::kOffKbCamYaw2)          = 0.0f;
        *reinterpret_cast<volatile float*>(sMhKb + addr::kOffKbCamPitch2)        = 0.0f;
        *reinterpret_cast<volatile std::uint64_t*>(sMhKb + addr::kOffKbCamAux0)  = 0ULL;
        *reinterpret_cast<volatile std::uint64_t*>(sMhKb + addr::kOffKbCamAux1)  = 0ULL;

        if (restoreActiveDevice) {
            *reinterpret_cast<volatile std::uint8_t*>(sMhKb + addr::kOffKbActiveDeviceFlag) = savedActiveDevice;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool CaptureKeyboardFullSEH(std::uintptr_t sMhKb, TasFrame& ioFrame) noexcept {
    if (!IsUserPtr(sMhKb)) return false;
    __try {
        const auto* pOn  = reinterpret_cast<const std::uint32_t*>(sMhKb + addr::kOffKbActionOnBase);
        const auto* pTrg = reinterpret_cast<const std::uint32_t*>(sMhKb + addr::kOffKbActionTrigBase);
        const auto* pRel = reinterpret_cast<const std::uint32_t*>(sMhKb + addr::kOffKbActionRelBase);
        const auto* pRep = reinterpret_cast<const std::uint32_t*>(sMhKb + addr::kOffKbActionRepBase);

        for (int i = 0; i < 4; ++i) {
            ioFrame.kbm.plOn[i]   = pOn[i];
            ioFrame.kbm.plTrig[i] = pTrg[i];
            ioFrame.kbm.plRel[i]  = pRel[i];
            ioFrame.kbm.plRep[i]  = pRep[i];
        }
        ioFrame.kbm.uiOn   = *reinterpret_cast<const std::uint64_t*>(sMhKb + addr::kOffKbUiOn);
        ioFrame.kbm.uiTrig = *reinterpret_cast<const std::uint64_t*>(sMhKb + addr::kOffKbUiTrig);
        ioFrame.kbm.uiRel  = *reinterpret_cast<const std::uint64_t*>(sMhKb + addr::kOffKbUiRel);
        ioFrame.kbm.uiRep  = *reinterpret_cast<const std::uint64_t*>(sMhKb + addr::kOffKbUiRep);
        ioFrame.activeDevice = *reinterpret_cast<const std::uint8_t*>(sMhKb + addr::kOffKbActiveDeviceFlag);
        ioFrame.flags |= kTasFrameFlagHasKbmFull;

        // Keep legacy F1..F4 + 1..8 hotbar summary synchronized with dword[1] bits 14..25
        ioFrame.kbmHotbarOn   = static_cast<std::uint16_t>((ioFrame.kbm.plOn[1]   >> addr::kKbmHotbarBitShift) & addr::kKbmHotbarMask12);
        ioFrame.kbmHotbarTrig = static_cast<std::uint16_t>((ioFrame.kbm.plTrig[1] >> addr::kKbmHotbarBitShift) & addr::kKbmHotbarMask12);
        ioFrame.kbmHotbarRel  = static_cast<std::uint16_t>((ioFrame.kbm.plRel[1]  >> addr::kKbmHotbarBitShift) & addr::kKbmHotbarMask12);
        ioFrame.kbmHotbarRep  = static_cast<std::uint16_t>((ioFrame.kbm.plRep[1]  >> addr::kKbmHotbarBitShift) & addr::kKbmHotbarMask12);
        if ((ioFrame.kbmHotbarOn | ioFrame.kbmHotbarTrig | ioFrame.kbmHotbarRel | ioFrame.kbmHotbarRep) != 0U) {
            ioFrame.flags |= kTasFrameFlagHasKbm;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool InjectKeyboardFullSEH(std::uintptr_t exeBase,
                           std::uintptr_t exeEnd,
                           std::uintptr_t sMhKb,
                           const TasFrame& frame,
                           float kbmHoldSec[addr::kKbActionHoldCount],
                           float dtSec,
                           bool setDiscardDelta) noexcept {
    if (!IsUserPtr(sMhKb)) return false;
    __try {
        // Also ensure unfocused lockout on sMhPad doesn't reject sMhKeyboard getters or close shortcut bar
        if (exeBase) {
            const std::uintptr_t pad = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhPadPtr);
            if (IsUserPtr(pad)) {
                auto* pA = reinterpret_cast<volatile std::uint32_t*>(pad + addr::kOffSMhPadLockMaskA);
                auto* pB = reinterpret_cast<volatile std::uint32_t*>(pad + addr::kOffSMhPadLockMaskB);
                if (*pA == 0xFFFFFFFFU) *pA = 0U;
                if (*pB == 0xFFFFFFFFU) *pB = 0U;
            }
        }

        std::uint32_t plOn[4]{};
        std::uint32_t plTrg[4]{};
        std::uint32_t plRel[4]{};
        std::uint32_t plRep[4]{};
        std::uint64_t uiOn  = 0ULL;
        std::uint64_t uiTrg = 0ULL;
        std::uint64_t uiRel = 0ULL;
        std::uint64_t uiRep = 0ULL;

        const bool hasFull = (frame.flags & kTasFrameFlagHasKbmFull) != 0U;
        if (hasFull) {
            for (int i = 0; i < 4; ++i) {
                plOn[i]  = frame.kbm.plOn[i];
                plTrg[i] = frame.kbm.plTrig[i];
                plRel[i] = frame.kbm.plRel[i];
                plRep[i] = frame.kbm.plRep[i];
            }
            uiOn  = frame.kbm.uiOn;
            uiTrg = frame.kbm.uiTrig;
            uiRel = frame.kbm.uiRel;
            uiRep = frame.kbm.uiRep;
        }

        // Overlay F1..F4 + 1..8 hotbar bits for hand-authored `.mtas` & `$rng tas latch hotbar`
        if (!hasFull || (frame.flags & kTasFrameFlagHasKbm) != 0U) {
            const std::uint16_t on12  = static_cast<std::uint16_t>(frame.kbmHotbarOn   & addr::kKbmHotbarMask12);
            const std::uint16_t trg12 = static_cast<std::uint16_t>(frame.kbmHotbarTrig & addr::kKbmHotbarMask12);
            const std::uint16_t rel12 = static_cast<std::uint16_t>(frame.kbmHotbarRel  & addr::kKbmHotbarMask12);
            const std::uint16_t rep12 = static_cast<std::uint16_t>(frame.kbmHotbarRep  & addr::kKbmHotbarMask12);
            plOn[1]  = (plOn[1]  & ~addr::kKbmHotbarShiftedMask) | (static_cast<std::uint32_t>(on12)  << addr::kKbmHotbarBitShift);
            plTrg[1] = (plTrg[1] & ~addr::kKbmHotbarShiftedMask) | (static_cast<std::uint32_t>(trg12) << addr::kKbmHotbarBitShift);
            plRel[1] = (plRel[1] & ~addr::kKbmHotbarShiftedMask) | (static_cast<std::uint32_t>(rel12) << addr::kKbmHotbarBitShift);
            plRep[1] = (plRep[1] & ~addr::kKbmHotbarShiftedMask) | (static_cast<std::uint32_t>(rep12) << addr::kKbmHotbarBitShift);
        }

        auto* dstOn  = reinterpret_cast<volatile std::uint32_t*>(sMhKb + addr::kOffKbActionOnBase);
        auto* dstTrg = reinterpret_cast<volatile std::uint32_t*>(sMhKb + addr::kOffKbActionTrigBase);
        auto* dstRel = reinterpret_cast<volatile std::uint32_t*>(sMhKb + addr::kOffKbActionRelBase);
        auto* dstRep = reinterpret_cast<volatile std::uint32_t*>(sMhKb + addr::kOffKbActionRepBase);
        for (int i = 0; i < 4; ++i) {
            dstOn[i]  = plOn[i];
            dstTrg[i] = plTrg[i];
            dstRel[i] = plRel[i];
            dstRep[i] = plRep[i];
        }

        *reinterpret_cast<volatile std::uint64_t*>(sMhKb + addr::kOffKbUiOn)   = uiOn;
        *reinterpret_cast<volatile std::uint64_t*>(sMhKb + addr::kOffKbUiTrig) = uiTrg;
        *reinterpret_cast<volatile std::uint64_t*>(sMhKb + addr::kOffKbUiRel)  = uiRel;
        *reinterpret_cast<volatile std::uint64_t*>(sMhKb + addr::kOffKbUiRep)  = uiRep;

        if (hasFull) {
            *reinterpret_cast<volatile std::uint8_t*>(sMhKb + addr::kOffKbActiveDeviceFlag) = frame.activeDevice;
        }

        auto* pHold = reinterpret_cast<volatile float*>(sMhKb + addr::kOffKbActionHoldBase);
        for (std::uint32_t id = 0U; id < addr::kKbActionHoldCount; ++id) {
            const std::uint32_t word = plOn[id >> 5U];
            const std::uint32_t bit  = id & 31U;
            if (((word >> bit) & 1U) != 0U) {
                kbmHoldSec[id] += dtSec;
            } else {
                kbmHoldSec[id] = 0.0f;
            }
            pHold[id] = kbmHoldSec[id];
        }

        *reinterpret_cast<volatile float*>(sMhKb + addr::kOffKbCamYaw)   = 0.0f;
        *reinterpret_cast<volatile float*>(sMhKb + addr::kOffKbCamPitch) = 0.0f;
        // Deltas & prev=cur ONLY (do NOT clobber Hook #6 mouse buttons/wheel!)
        SuppressLiveMouseAndKbCamSEH(exeBase, false, setDiscardDelta);
        if (ShouldEnforceGamepadUiMode(frame)) {
            EnforceGamepadUiModeSEH(exeBase, exeEnd);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool CaptureMouseStateSEH(std::uintptr_t sMhMouse, TasFrame& ioFrame) noexcept {
    if (!IsUserPtr(sMhMouse)) return false;
    __try {
        ioFrame.mouse.plWheel = *reinterpret_cast<const std::int32_t*>(sMhMouse + addr::kOffSMhMouseWheel);
        ioFrame.mouse.plOn    = *reinterpret_cast<const std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnOn);
        ioFrame.mouse.plTrig  = *reinterpret_cast<const std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnTrig);
        ioFrame.mouse.plRel   = *reinterpret_cast<const std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnRel);
        ioFrame.mouse.plRep   = *reinterpret_cast<const std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnRep);
        ioFrame.mouse.uiWheel = *reinterpret_cast<const std::int32_t*>(sMhMouse + addr::kOffSMhMouseUiWheel);
        ioFrame.mouse.uiOn    = *reinterpret_cast<const std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnOn);
        ioFrame.mouse.uiTrig  = *reinterpret_cast<const std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnTrig);
        ioFrame.mouse.uiRel   = *reinterpret_cast<const std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnRel);
        ioFrame.mouse.uiRep   = *reinterpret_cast<const std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnRep);
        ioFrame.flags |= kTasFrameFlagHasMouse;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool InjectMouseStateSEH(std::uintptr_t exeBase,
                         std::uintptr_t exeEnd,
                         std::uintptr_t sMhMouse,
                         const TasFrame& frame,
                         bool setDiscardDelta) noexcept {
    if (!IsUserPtr(sMhMouse)) return false;
    __try {
        if (exeBase && setDiscardDelta) {
            const std::uintptr_t sMouse = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMousePtr);
            if (IsUserPtr(sMouse)) {
                *reinterpret_cast<volatile std::uint8_t*>(sMouse + addr::kOffSMouseDiscardDelta) = 1U;
            }
        }
        // Equalize prev=cur OS cursor pos so 0x140488C80 (`+0x160 != +0x1E0`) & 0x140489AC0
        // never falsely switch sMhGUI+0x15D74 to Mouse (1) or sMhKeyboard+0x2C20 to 1 (#85/#91).
        const std::uint64_t uiPos = *reinterpret_cast<const std::uint64_t*>(sMhMouse + addr::kOffSMhMouseUiPos);
        const std::uint64_t plPos = *reinterpret_cast<const std::uint64_t*>(sMhMouse + addr::kOffSMhMousePlPos);
        *reinterpret_cast<volatile std::uint64_t*>(sMhMouse + addr::kOffSMhMouseUiPrevPos) = uiPos;
        *reinterpret_cast<volatile std::uint64_t*>(sMhMouse + addr::kOffSMhMousePlPrevPos) = plPos;

        // Always zero physical mouse motion deltas & raw button slots (+0x4C..+0x58, #144/#145)
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn0) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn1) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn2) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn3) = 0U;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDeltaX)  = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDeltaY)  = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDelta2X) = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDelta2Y) = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseAccumX)  = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseAccumY)  = 0;

        const bool hasMouse = (frame.flags & kTasFrameFlagHasMouse) != 0U;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseWheel)      = hasMouse ? frame.mouse.plWheel : 0;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnOn)     = hasMouse ? frame.mouse.plOn    : 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnTrig)   = hasMouse ? frame.mouse.plTrig  : 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnRel)    = hasMouse ? frame.mouse.plRel   : 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnRep)    = hasMouse ? frame.mouse.plRep   : 0U;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseUiWheel)    = hasMouse ? frame.mouse.uiWheel : 0;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnOn)   = hasMouse ? frame.mouse.uiOn    : 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnTrig) = hasMouse ? frame.mouse.uiTrig  : 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnRel)  = hasMouse ? frame.mouse.uiRel   : 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnRep)  = hasMouse ? frame.mouse.uiRep   : 0U;

        // Leak #2 (#144/#145): sMhMouse::move (0x140489892) sets sMhKeyboard+0x2C20=1 on live raw mouse clicks;
        // restore frame.activeDevice cleanly whenever full KBM state is present (even on hybrid frames).
        if ((frame.flags & kTasFrameFlagHasKbmFull) != 0U && exeBase && (exeBase + addr::kRvaSMhKeyboardPtr + 8U) <= exeEnd) {
            const std::uintptr_t sKb = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhKeyboardPtr);
            if (IsUserPtr(sKb)) {
                *reinterpret_cast<volatile std::uint8_t*>(sKb + addr::kOffKbActiveDeviceFlag) = frame.activeDevice;
            }
        }

        if (ShouldEnforceGamepadUiMode(frame)) {
            EnforceGamepadUiModeSEH(exeBase, exeEnd);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void ZeroMouseForRestartBlockSEH(std::uintptr_t exeBase, std::uintptr_t sMhMouse) noexcept {
    if (!IsUserPtr(sMhMouse)) return;
    __try {
        if (exeBase) {
            const std::uintptr_t sMouse = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMousePtr);
            if (IsUserPtr(sMouse)) {
                *reinterpret_cast<volatile std::uint8_t*>(sMouse + addr::kOffSMouseDiscardDelta) = 1U;
            }
        }
        const std::uint64_t uiPos = *reinterpret_cast<const std::uint64_t*>(sMhMouse + addr::kOffSMhMouseUiPos);
        const std::uint64_t plPos = *reinterpret_cast<const std::uint64_t*>(sMhMouse + addr::kOffSMhMousePlPos);
        *reinterpret_cast<volatile std::uint64_t*>(sMhMouse + addr::kOffSMhMouseUiPrevPos) = uiPos;
        *reinterpret_cast<volatile std::uint64_t*>(sMhMouse + addr::kOffSMhMousePlPrevPos) = plPos;

        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn0) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn1) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn2) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseRawBtn3) = 0U;

        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDeltaX)  = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDeltaY)  = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDelta2X) = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseDelta2Y) = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseAccumX)  = 0;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseAccumY)  = 0;

        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseWheel)      = 0;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnOn)     = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnTrig)   = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnRel)    = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseBtnRep)    = 0U;
        *reinterpret_cast<volatile std::int32_t*>(sMhMouse + addr::kOffSMhMouseUiWheel)    = 0;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnOn)   = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnTrig) = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnRel)  = 0U;
        *reinterpret_cast<volatile std::uint32_t*>(sMhMouse + addr::kOffSMhMouseUiBtnRep)  = 0U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ClearPreRestartInputBlockSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept {
    if (!exeBase || exeEnd <= exeBase) return;
    __try {
        if (exeBase + addr::kRvaSMhKeyboardPtr + 8U <= exeEnd) {
            const std::uintptr_t sKb = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhKeyboardPtr);
            if (IsUserPtr(sKb)) {
                auto* pMask = reinterpret_cast<volatile std::uint32_t*>(sKb + addr::kOffKbSuppressMask);
                *pMask = (*pMask) & ~1U;
            }
        }
        if (exeBase + addr::kRvaSMousePtr + 8U <= exeEnd) {
            const std::uintptr_t sMouse = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMousePtr);
            if (IsUserPtr(sMouse)) {
                *reinterpret_cast<volatile std::uint8_t*>(sMouse + addr::kOffSMouseDiscardDelta) = 0U;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

void ReadControllabilityDiagSEH(std::uintptr_t exeBase,
                                std::uintptr_t uPlayer,
                                std::uint32_t& outGameLock,
                                std::uint8_t&  outRestrictFlag) noexcept {
    outGameLock     = 0U;
    outRestrictFlag = 0U;
    __try {
        if (exeBase) {
            const std::uintptr_t pad = *reinterpret_cast<const std::uintptr_t*>(exeBase + addr::kRvaSMhPadPtr);
            if (IsUserPtr(pad)) {
                outGameLock = *reinterpret_cast<const std::uint32_t*>(pad + addr::kOffSMhPadGameLockA);
            }
        }
        if (IsUserPtr(uPlayer)) {
            outRestrictFlag = *reinterpret_cast<const std::uint8_t*>(uPlayer + addr::kOffPlCommandRestrictFlag);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool CheckIsMainPlayerCmdCtrlSEH(std::uintptr_t cmdCtrl, std::uintptr_t& outOwner) noexcept {
    outOwner = 0U;
    if (!IsUserPtr(cmdCtrl)) return false;
    __try {
        const std::uintptr_t owner = *reinterpret_cast<const std::uintptr_t*>(cmdCtrl + addr::kOffCmdCtrlOwner);
        if (!IsUserPtr(owner)) return false;
        const std::uint8_t flags = *reinterpret_cast<const std::uint8_t*>(owner + addr::kOffPlMainFlags);
        if ((flags & 1U) == 0U) return false;
        outOwner = owner;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void ZeroHumanControllerMouseDeltasSEH(std::uintptr_t uPlayer) noexcept {
    if (!IsUserPtr(uPlayer)) return;
    __try {
        const std::uintptr_t padCtrl = *reinterpret_cast<const std::uintptr_t*>(uPlayer + addr::kOffPlPadCtrl);
        if (!IsUserPtr(padCtrl)) return;
        const std::uintptr_t hmCtrl = padCtrl + addr::kOffHmCtrlSub;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlMouseSmoothX) = 0.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlMouseSmoothY) = 0.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlMouseDeltaY)  = 0.0f;
        *reinterpret_cast<volatile float*>(hmCtrl + addr::kOffHmCtrlMouseDeltaX)  = 0.0f;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool CaptureCmdCtrlSEH(std::uintptr_t cmdCtrl, TasFrame& ioFrame) noexcept {
    if (!IsUserPtr(cmdCtrl)) return false;
    __try {
        ioFrame.cmdButtons = (*reinterpret_cast<const std::uint64_t*>(cmdCtrl + addr::kOffCmdCtrlButtons)) &
                             addr::kCmdCtrlButtonsMask;
        ioFrame.cmdLx = *reinterpret_cast<const float*>(cmdCtrl + addr::kOffCmdCtrlStickLX);
        ioFrame.cmdLy = *reinterpret_cast<const float*>(cmdCtrl + addr::kOffCmdCtrlStickLY);
        ioFrame.cmdRx = *reinterpret_cast<const float*>(cmdCtrl + addr::kOffCmdCtrlStickRX);
        ioFrame.cmdRy = *reinterpret_cast<const float*>(cmdCtrl + addr::kOffCmdCtrlStickRY);
        ioFrame.flags |= kTasFrameFlagHasCmdCtrl;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool InjectCmdCtrlPreOrigSEH(std::uintptr_t cmdCtrl, std::uintptr_t owner, const TasFrame& frame) noexcept {
    if (!IsUserPtr(cmdCtrl)) return false;
    __try {
        ZeroHumanControllerMouseDeltasSEH(owner);
        if ((frame.flags & kTasFrameFlagHasCmdCtrl) != 0U) {
            // Strict full-overwrite (=, never |=) per #9 #2
            *reinterpret_cast<volatile std::uint64_t*>(cmdCtrl + addr::kOffCmdCtrlButtons) =
                frame.cmdButtons & addr::kCmdCtrlButtonsMask;
            *reinterpret_cast<volatile float*>(cmdCtrl + addr::kOffCmdCtrlStickLX) = frame.cmdLx;
            *reinterpret_cast<volatile float*>(cmdCtrl + addr::kOffCmdCtrlStickLY) = frame.cmdLy;
            *reinterpret_cast<volatile float*>(cmdCtrl + addr::kOffCmdCtrlStickRX) = frame.cmdRx;
            *reinterpret_cast<volatile float*>(cmdCtrl + addr::kOffCmdCtrlStickRY) = frame.cmdRy;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}


void FlushCmdCtrlAndCameraSEH(std::uintptr_t exeBase,
                              std::uintptr_t uPlayer,
                              std::uintptr_t cmdCtrl,
                              std::uintptr_t camUnit,
                              float          dtSec,
                              bool* outWallProbeReset,
                              bool* outCamSpringReset,
                              bool* outCamDtRingReset,
                              bool* outCamShoulderReset,
                              bool* outEmoteReset,
                              bool* outCamLerpReset,
                              bool* outHmProxReset,
                              std::uint32_t* outPurgedCollNodes,
                              bool* outLookAtReset,
                              std::uint32_t* outLookAtJoints,
                              bool* outPlLookAtCtrlReset,
                              bool* outUbaReset,
                              std::uint32_t* outUbaJoints,
                              bool* outPendulumReset,
                              std::uint32_t* outActBlendReset,
                              std::uint32_t* outAnimSlotsReset,
                              std::uint32_t* outAnimNzOver,
                              std::uint32_t* outAnimActNzOver,
                              float* outAnimMaxOver) noexcept {
    bool wpReset = false;
    bool spReset = false;
    bool dtReset = false;
    bool shReset = false;
    bool emReset = false;
    bool clReset = false;
    bool hpReset = false;
    std::uint32_t purgedCollNodes = 0U;
    bool laReset = false;
    std::uint32_t laJoints = 0U;
    bool plcReset = false;
    bool ubaReset = false;
    std::uint32_t ubaJoints = 0U;
    bool pendReset = false;
    std::uint32_t actBlendReset = 0U;
    std::uint32_t animSlotsReset = 0U;
    std::uint32_t animNzOver     = 0U;
    std::uint32_t animActNzOver  = 0U;
    float         animMaxOver    = 0.0f;
    __try {
        SuppressLiveMouseAndKbCamSEH(exeBase, true);
        if (IsUserPtr(uPlayer)) {
            ZeroHumanControllerMouseDeltasSEH(uPlayer);
        }
        if (IsUserPtr(cmdCtrl)) {
            *reinterpret_cast<volatile std::uint64_t*>(cmdCtrl + addr::kOffCmdCtrlButtons) = 0ULL;
            *reinterpret_cast<volatile float*>(cmdCtrl + addr::kOffCmdCtrlStickLX)         = 0.0f;
            *reinterpret_cast<volatile float*>(cmdCtrl + addr::kOffCmdCtrlStickLY)         = 0.0f;
            *reinterpret_cast<volatile float*>(cmdCtrl + addr::kOffCmdCtrlStickRX)         = 0.0f;
            *reinterpret_cast<volatile float*>(cmdCtrl + addr::kOffCmdCtrlStickRY)         = 0.0f;
            *reinterpret_cast<volatile std::uint8_t*>(cmdCtrl + addr::kOffCmdCtrlResetRel) = 1U;
        }
        if (IsUserPtr(camUnit)) {
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamInputPitch)           = 0.0f;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamInputYaw)             = 0.0f;
            *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamPadInputFlag0) = 0U;
            *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamPadInputFlag1) = 0U;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamPadPitch)             = 0.0f;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamPadYaw)               = 0.0f;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamPadSmoothPitch)       = 0.0f;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamPadSmoothYaw)         = 0.0f;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamPadVelPitch)          = 0.0f;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamPadVelYaw)            = 0.0f;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    // Isolated SEH resets for side-wall raycast probe, auto-framing spring damper (#124),
    // 50-frame camera dt ring, horizontal shoulder-lead IIR, player emoteId (#176/#183),
    // camera smooth/eye transition lerp anchors + world/proximity offsets (#228/#229),
    // cached inactive lazy attack collision nodes across QuickReset (#268/#269),
    // persistent skeleton constraint IIR / look-at / pendulum state, and persistent
    // 14-weapon 4-way blend-walk action objects across quests on reused `uPlayer` (#114)!
    wpReset         = ResetHumanControllerWallProbeSEH(uPlayer);
    spReset         = ResetCameraAutoFramingSpringSEH(camUnit);
    dtReset         = ResetCameraDtRingSEH(camUnit, dtSec);
    shReset         = ResetCameraShoulderOffsetSEH(camUnit);
    emReset         = ResetPlayerEmoteIdSEH(uPlayer);
    clReset         = ResetCameraLerpAndOffsetsSEH(camUnit);
    hpReset         = ResetHumanControllerProxOffsetSEH(uPlayer);
    purgedCollNodes = PurgeLazyWeaponAndPlayerCollNodesSEH(uPlayer);
    laReset         = ResetPlayerLookAtSEH(uPlayer, &laJoints);
    plcReset        = ResetPlayerLookAtCtrlSEH(uPlayer);
    ubaReset        = ResetPlayerUpperBodyAdjustSEH(uPlayer, &ubaJoints);
    pendReset       = ResetPlayerPendulumSEH(uPlayer);
    (void)ResetPlayerPersistentBlendWalkActionsSEH(exeBase, uPlayer, &actBlendReset);
    (void)ResetPlayerInactiveAnimSlotsSEH(exeBase, uPlayer, &animSlotsReset, &animNzOver, &animActNzOver, &animMaxOver);
    (void)ClearSpuriousMantleDirtyFlagSEH(exeBase, uPlayer);
    if (outWallProbeReset)    *outWallProbeReset    = wpReset;
    if (outCamSpringReset)    *outCamSpringReset    = spReset;
    if (outCamDtRingReset)    *outCamDtRingReset    = dtReset;
    if (outCamShoulderReset)  *outCamShoulderReset  = shReset;
    if (outEmoteReset)        *outEmoteReset        = emReset;
    if (outCamLerpReset)      *outCamLerpReset      = clReset;
    if (outHmProxReset)       *outHmProxReset       = hpReset;
    if (outPurgedCollNodes)   *outPurgedCollNodes   = purgedCollNodes;
    if (outLookAtReset)       *outLookAtReset       = laReset;
    if (outLookAtJoints)      *outLookAtJoints      = laJoints;
    if (outPlLookAtCtrlReset) *outPlLookAtCtrlReset = plcReset;
    if (outUbaReset)          *outUbaReset          = ubaReset;
    if (outUbaJoints)         *outUbaJoints         = ubaJoints;
    if (outPendulumReset)     *outPendulumReset     = pendReset;
    if (outActBlendReset)     *outActBlendReset     = actBlendReset;
    if (outAnimSlotsReset)    *outAnimSlotsReset    = animSlotsReset;
    if (outAnimNzOver)        *outAnimNzOver        = animNzOver;
    if (outAnimActNzOver)     *outAnimActNzOver     = animActNzOver;
    if (outAnimMaxOver)       *outAnimMaxOver       = animMaxOver;
}

void ApplyCameraPreOrigSEH(std::uintptr_t exeBase, std::uintptr_t camUnit, const TasFrame& frame) noexcept {
    if (!IsUserPtr(camUnit)) return;
    __try {
        SuppressLiveMouseAndKbCamSEH(exeBase, false);
        // Do NOT zero +0xA78/+0xA7C/+0xA90/+0xA94 per frame (#214/#215): those fields come strictly
        // from injected cmdCtrl / deterministic recoil and feed uMhCamera::collectInputs -> +0xAA0/+0xAA4
        // -> shoulder-lead IIR (+0xF74); +0xA10=1 still unconditionally force-syncs camPitch/Yaw/Quat.
        if (frame.hasCamOverride != 0U && std::isfinite(frame.camPitch) && std::isfinite(frame.camYaw)) {
            *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamAutoTerrainPitch) = 0U;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamForcePitch)              = frame.camPitch;
            *reinterpret_cast<volatile float*>(camUnit + addr::kOffCamForceYaw)                = frame.camYaw;
            *reinterpret_cast<volatile std::uint8_t*>(camUnit + addr::kOffCamForceReq)         = 1U;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool CaptureCameraPostOrigSEH(std::uintptr_t camUnit, TasFrame& ioFrame) noexcept {
    if (!IsUserPtr(camUnit)) return false;
    __try {
        const float pitch = *reinterpret_cast<const float*>(camUnit + addr::kOffCamPitch);
        const float yaw   = *reinterpret_cast<const float*>(camUnit + addr::kOffCamYaw);
        if (!std::isfinite(pitch) || !std::isfinite(yaw)) return false;
        ioFrame.camPitch       = pitch;
        ioFrame.camYaw         = yaw;
        ioFrame.hasCamOverride = 1U;
        ioFrame.flags         |= kTasFrameFlagHasCam;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}


} // namespace tas::engine_detail
