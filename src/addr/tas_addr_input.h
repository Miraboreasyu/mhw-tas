#pragma once
// ============================================================================
//  MHW:I 15.23 Input, GUI, Camera, Cutscene Skip & Shortcut Page Offsets
// ============================================================================
#include <cstddef>
#include <cstdint>

namespace tas::addr {

// sEventDemo opening quest cutscene / mini-demo skip state
constexpr std::size_t kOffEventDemoObj                 = 0x0038U; // uintptr_t != 0 (Path A active object)
constexpr std::size_t kOffEventDemoState               = 0x0058U; // uint32_t == 5 (Path A playing)
constexpr std::size_t kOffEventDemoSkipReq             = 0x0090U; // uint8_t == 0 (Path A unskipped)
constexpr std::size_t kOffEventDemoLocked              = 0x04D3U; // uint8_t == 0 (Path A not gallery-locked)
constexpr std::size_t kOffEventDemoMiniState           = 0x049CU; // uint32_t == 2 (Path B mini-demo playing)
constexpr std::size_t kOffEventDemoMiniSkipReq         = 0x04A8U; // uint8_t == 0 (Path B unskipped)
constexpr std::size_t kOffEventDemoMiniObj             = 0x04B0U; // uintptr_t ([+0xC] & 0x0E) != 0

// sMhPad & cPad (sizeof(cPad) == 0xB8)
constexpr std::size_t kOffSMhPadStopVibReq0            = 0x01CAU;
constexpr std::size_t kOffSMhPadStopVibReq1            = 0x04A2U;
constexpr std::size_t kOffSMhPadStopVibReq2            = 0x077AU;
constexpr std::size_t kOffSMhPadStopVibReq3            = 0x0A52U;
constexpr std::size_t kOffSMhPadPrevWallMs             = 0x0B98U;
constexpr std::size_t kOffSMhPadMerged                 = 0x0C28U; // master merged cPad
constexpr std::size_t kOffSMhPadGame                   = 0x0CE0U; // cPad[0] (gameplay)
constexpr std::size_t kOffSMhPadUi                     = 0x0D98U; // cPad[1] (UI / radial / item bar)
constexpr std::size_t kOffSMhPadLockMaskA              = 0x0E58U; // set 0xFFFFFFFF on unfocused overlay
constexpr std::size_t kOffSMhPadLockMaskB              = 0x0E68U;
constexpr std::size_t kOffSMhPadGameLockA              = 0x0E78U; // legitimate game/cutscene lock A
constexpr std::size_t kOffSMhPadGameLockB              = 0x0E88U; // legitimate game/cutscene lock B
constexpr std::size_t kOffSMhPadActionSkipMask         = 0x1054U; // uint32_t action 0x15 cutscene skip mask

constexpr std::size_t kOffCPadOn                       = 0x0008U;
constexpr std::size_t kOffCPadTrig                     = 0x000CU;
constexpr std::size_t kOffCPadRel                      = 0x0010U;
constexpr std::size_t kOffCPadRep                      = 0x0014U;
constexpr std::size_t kOffCPadLx                       = 0x0018U;
constexpr std::size_t kOffCPadLy                       = 0x001CU;
constexpr std::size_t kOffCPadRx                       = 0x0020U;
constexpr std::size_t kOffCPadRy                       = 0x0024U;
constexpr std::size_t kOffCPadLMag                     = 0x0028U;
constexpr std::size_t kOffCPadRMag                     = 0x002CU;
constexpr std::size_t kOffCPadLt                       = 0x0030U;
constexpr std::size_t kOffCPadRt                       = 0x0034U;
constexpr std::size_t kOffCPadHoldSec                  = 0x0038U; // float[32]

// sMhKeyboard — F1..F4 (IDs 46..49) & 1..8 (IDs 50..57) in dword[1] bits 14..25
constexpr std::size_t   kOffKbActionOnBase             = 0x13E0U; // uint32_t[4]
constexpr std::size_t   kOffKbActionTrigBase           = 0x13F0U; // uint32_t[4]
constexpr std::size_t   kOffKbActionRelBase            = 0x1400U; // uint32_t[4]
constexpr std::size_t   kOffKbActionRepBase            = 0x1410U; // uint32_t[4]
constexpr std::size_t   kOffKbHotbarOn                 = 0x13E4U; // actionOn[1]
constexpr std::size_t   kOffKbHotbarTrig               = 0x13F4U; // actionTrig[1]
constexpr std::size_t   kOffKbActionHoldBase           = 0x1420U; // float[102]
constexpr std::uint32_t kKbActionHoldCount             = 102U;
constexpr std::uint32_t kKbmHotbarBitShift             = 14U;
constexpr std::uint16_t kKbmHotbarMask12               = 0x0FFFU;
constexpr std::uint32_t kKbmHotbarShiftedMask          = 0x03FFC000U;

constexpr std::size_t   kOffKbUiOn                     = 0x26C8U; // uint64_t
constexpr std::size_t   kOffKbUiTrig                   = 0x26D0U; // uint64_t
constexpr std::size_t   kOffKbUiRel                    = 0x26D8U; // uint64_t
constexpr std::size_t   kOffKbUiRep                    = 0x26E0U; // uint64_t
constexpr std::size_t   kOffKbUiAux                    = 0x26E8U; // uint64_t (zeroed by sMhKeyboard::move suppress)
constexpr std::size_t   kOffKbCamTimer0                = 0x27A8U; // float (0.01f when suppressed)
constexpr std::size_t   kOffKbCamTimer1                = 0x27ACU; // float (0.01f when suppressed)
constexpr std::size_t   kOffKbCamYaw                   = 0x27B0U; // float
constexpr std::size_t   kOffKbCamPitch                 = 0x27B4U; // float
constexpr std::size_t   kOffKbCamYaw2                  = 0x27B8U; // float
constexpr std::size_t   kOffKbCamPitch2                = 0x27BCU; // float
constexpr std::size_t   kOffKbCamAux0                  = 0x27C0U; // uint64_t
constexpr std::size_t   kOffKbCamAux1                  = 0x27C8U; // uint64_t
constexpr std::size_t   kOffKbActiveDeviceFlag         = 0x2C20U; // uint8_t (0=pad, 1=kbm)
constexpr std::size_t   kOffKbSuppressMask             = 0x2C24U; // uint32_t (bit 0 suppresses live KBM 1F)

// sEventDemo cutscene-skip keyboard action IDs in `sMhKeyboard + 0x13E0/+0x13F0` (`0x140485d40`):
// Path A (`0x141a85a21`): checks `0x1418bcdc0(0x15)` -> action 0x15 (Esc/Start)
// Path B (`0x141a874f9`): checks `0x1418bcdc0(0x15)` OR `sMhKeyboard::isActionTrig(1)` -> action 0x15 or 1
constexpr std::uint32_t kKbActionCgSkipBitA            = 0x15U;
constexpr std::uint32_t kKbActionCgSkipBitBAlt         = 0x01U;
constexpr std::uint32_t kKbActionCgSkipMaskA           = (1U << kKbActionCgSkipBitA);
constexpr std::uint32_t kKbActionCgSkipMaskB           = (1U << kKbActionCgSkipBitA) | (1U << kKbActionCgSkipBitBAlt);

// sMouse & sMhMouse
constexpr std::size_t kOffSMouseDiscardDelta           = 0x00E0U; // uint8_t
constexpr std::size_t kOffSMhMouseRawBtn0              = 0x004CU;
constexpr std::size_t kOffSMhMouseRawBtn1              = 0x0050U;
constexpr std::size_t kOffSMhMouseRawBtn2              = 0x0054U;
constexpr std::size_t kOffSMhMouseRawBtn3              = 0x0058U;
constexpr std::size_t kOffSMhMouseUiPos                = 0x00E8U; // int32_t[2]
constexpr std::size_t kOffSMhMouseDeltaX               = 0x00FCU;
constexpr std::size_t kOffSMhMouseDeltaY               = 0x0100U;
constexpr std::size_t kOffSMhMouseUiWheel              = 0x0104U;
constexpr std::size_t kOffSMhMouseUiBtnOn              = 0x0108U;
constexpr std::size_t kOffSMhMouseUiBtnTrig            = 0x0110U;
constexpr std::size_t kOffSMhMouseUiBtnRel             = 0x0114U;
constexpr std::size_t kOffSMhMouseUiBtnRep             = 0x0118U;
constexpr std::size_t kOffSMhMousePlPos                = 0x0160U; // int32_t[2]
constexpr std::size_t kOffSMhMouseDelta2X              = 0x0174U;
constexpr std::size_t kOffSMhMouseDelta2Y              = 0x0178U;
constexpr std::size_t kOffSMhMouseWheel                = 0x017CU;
constexpr std::size_t kOffSMhMouseBtnOn                = 0x0180U;
constexpr std::size_t kOffSMhMouseBtnTrig              = 0x0188U;
constexpr std::size_t kOffSMhMouseBtnRel               = 0x018CU;
constexpr std::size_t kOffSMhMouseBtnRep               = 0x0194U;
constexpr std::size_t kOffSMhMouseUiPrevPos            = 0x01D8U; // int32_t[2]
constexpr std::size_t kOffSMhMousePlPrevPos            = 0x01E0U; // int32_t[2]
constexpr std::size_t kOffSMhMouseAccumX               = 0x1550U;
constexpr std::size_t kOffSMhMouseAccumY               = 0x1554U;

// sMhGUI active input mode & loading screen chain
constexpr std::size_t kOffMhGuiListCount               = 0x00268U; // uint32_t slot count (must be > 4)
constexpr std::size_t kOffMhGuiListArray               = 0x00278U; // uintptr_t* slot pointer array
constexpr std::size_t kOffMhGuiLoadingSlotOff          = 0x00020U; // guiArr[4] -> uGUINowLoading*
constexpr std::size_t kOffGuiDispState                 = 0x01D04U; // uint32_t (0=Idle/Hidden, 1..3=Loading/Busy)
constexpr std::size_t kOffMhGuiOverlayBlock            = 0x146CAU; // uint8_t (0 = overlay/chat not blocking)
constexpr std::size_t kOffMhGuiInputMode               = 0x15D74U; // uint32_t (0=Gamepad, 1=Mouse, 2=Keyboard)
constexpr std::size_t kOffMhGuiButtonMode              = 0x15D78U; // uint32_t button-prompt mirror

// cPlayerCommandController & cHumanController
constexpr std::size_t   kOffCmdCtrlButtons             = 0x0018U; // uint64_t (46 bits)
constexpr std::uint64_t kCmdCtrlButtonsMask            = 0x00003FFFFFFFFFFFULL;
constexpr std::size_t   kOffCmdCtrlStickLX             = 0x0020U;
constexpr std::size_t   kOffCmdCtrlStickLY             = 0x0024U;
constexpr std::size_t   kOffCmdCtrlStickRX             = 0x0028U;
constexpr std::size_t   kOffCmdCtrlStickRY             = 0x002CU;
constexpr std::size_t   kOffCmdCtrlOwner               = 0x0030U; // uPlayer*
constexpr std::size_t   kOffCmdCtrlResetRel            = 0x09E8U; // uint8_t

constexpr std::size_t   kOffPlPadCtrl                  = 0x12608U; // wrapper (+0x1410 = cHumanController)
constexpr std::size_t   kOffHmCtrlSub                  = 0x01410U;
constexpr std::size_t   kOffHmCtrlProxViewVft          = 0x2620U; // cViewParam::vft (DO NOT WRITE)
constexpr std::size_t   kOffHmCtrlProxOffX             = 0x2630U;
constexpr std::size_t   kOffHmCtrlProxOffY             = 0x2634U;
constexpr std::size_t   kOffHmCtrlProxOffZ             = 0x2638U;
constexpr std::size_t   kOffHmCtrlProxOffPad           = 0x263CU;
constexpr std::size_t   kOffHmCtrlProxOffDist          = 0x2640U;
constexpr std::size_t   kOffHmCtrlProxState            = 0x2650U;
constexpr std::size_t   kOffHmCtrlWallRingL            = 0x2764U; // float[200]
constexpr std::size_t   kOffHmCtrlWallRingLIdx         = 0x2A84U;
constexpr std::size_t   kOffHmCtrlWallRingR            = 0x2A88U; // float[200]
constexpr std::size_t   kOffHmCtrlWallRingRIdx         = 0x2DA8U;
constexpr std::uint32_t kHmCtrlWallRingCount           = 200U;
constexpr std::size_t   kOffHmCtrlAvgLPtr              = 0x2DB0U; // self-ptr guard (DO NOT WRITE)
constexpr std::size_t   kOffHmCtrlAvgLCount            = 0x2DB8U;
constexpr std::size_t   kOffHmCtrlAvgLWindow           = 0x2DBCU;
constexpr std::size_t   kOffHmCtrlAvgLVft              = 0x2DC0U; // vft guard (DO NOT WRITE)
constexpr std::size_t   kOffHmCtrlAvgLCur              = 0x2DC8U;
constexpr std::size_t   kOffHmCtrlAvgLTarget           = 0x2DCCU;
constexpr std::size_t   kOffHmCtrlAvgLWeight           = 0x2DD0U;
constexpr std::size_t   kOffHmCtrlAvgRPtr              = 0x2DD8U; // self-ptr guard (DO NOT WRITE)
constexpr std::size_t   kOffHmCtrlAvgRCount            = 0x2DE0U;
constexpr std::size_t   kOffHmCtrlAvgRWindow           = 0x2DE4U;
constexpr std::size_t   kOffHmCtrlAvgRVft              = 0x2DE8U; // vft guard (DO NOT WRITE)
constexpr std::size_t   kOffHmCtrlAvgRCur              = 0x2DF0U;
constexpr std::size_t   kOffHmCtrlAvgRTarget           = 0x2DF4U;
constexpr std::size_t   kOffHmCtrlAvgRWeight           = 0x2DF8U;
constexpr std::size_t   kOffHmCtrlWallProbeCounter     = 0x2E00U;
constexpr std::size_t   kOffHmCtrlWallProbeSideToggle  = 0x2E04U;
constexpr std::size_t   kOffHmCtrlMouseSmoothX         = 0x03198U;
constexpr std::size_t   kOffHmCtrlMouseSmoothY         = 0x0319CU;
constexpr std::size_t   kOffHmCtrlMouseDeltaY          = 0x031A0U;
constexpr std::size_t   kOffHmCtrlMouseDeltaX          = 0x031A4U;

// sCamera / uMhCamera
constexpr std::uint32_t kRvaSCameraPtr                 = 0x051C4400U; // sCamera* (fallback sMhMain + 0xAF8D8)
constexpr std::size_t   kOffSCameraInterpRate          = 0x0044U;     // float sub-frame view matrix lerp weight
constexpr std::size_t   kCameraViewportStride          = 0x01A0U;
constexpr std::size_t   kOffVpCameraPtr                = 0x0058U; // uMhCamera*
constexpr std::size_t   kOffVpSubScenePtr              = 0x0068U; // void* (0 = main world backbuffer)
constexpr std::size_t   kOffVpVisible                  = 0x0070U; // uint8_t
constexpr std::size_t   kOffVpDisplay                  = 0x0075U; // uint8_t (0 = primary display)
constexpr std::size_t   kOffVpViewMat                  = 0x00F0U; // float[16] mViewMat
constexpr std::size_t   kOffVpProjMat                  = 0x0130U; // float[16] mProjMat
constexpr std::size_t   kOffVpPrevViewMat              = 0x0170U; // float[16] mPrevViewMat
constexpr std::size_t   kOffVpPrevProjMat              = 0x01B0U; // float[16] mPrevProjMat
constexpr std::size_t   kOffCamEyePos                  = 0x0150U; // float[4]
constexpr std::size_t   kOffCamLookAtPos               = 0x0170U; // float[4]
constexpr std::size_t   kOffCamLookAt                  = kOffCamLookAtPos;
constexpr std::size_t   kOffCamForward                 = 0x0330U; // float[3]
constexpr std::size_t   kOffCamSmoothTarget            = 0x03B0U; // float[3]
constexpr std::size_t   kOffCamStartSmooth             = 0x0440U;
constexpr std::size_t   kOffCamStartSmoothPad          = 0x044CU;
constexpr std::size_t   kOffCamSmoothLerpVft           = 0x0450U; // DO NOT WRITE
constexpr std::size_t   kOffCamSmoothLerpFn            = 0x0458U; // DO NOT WRITE
constexpr std::size_t   kOffCamSmoothLerpCur           = 0x0460U;
constexpr std::size_t   kOffCamSmoothLerpStart         = 0x0464U;
constexpr std::size_t   kOffCamSmoothLerpTarget        = 0x0468U;
constexpr std::size_t   kOffCamSmoothLerpElapsed       = 0x046CU;
constexpr std::size_t   kOffCamSmoothLerpDur           = 0x0470U;
constexpr std::size_t   kOffCamSmoothLerpDoneEdge      = 0x0474U;
constexpr std::size_t   kOffCamStartEye                = 0x0480U;
constexpr std::size_t   kOffCamStartEyePad             = 0x048CU;
constexpr std::size_t   kOffCamEyeLerpVft              = 0x0490U; // DO NOT WRITE
constexpr std::size_t   kOffCamEyeLerpFn               = 0x0498U; // DO NOT WRITE
constexpr std::size_t   kOffCamEyeLerpCur              = 0x04A0U;
constexpr std::size_t   kOffCamEyeLerpStart            = 0x04A4U;
constexpr std::size_t   kOffCamEyeLerpTarget           = 0x04A8U;
constexpr std::size_t   kOffCamEyeLerpElapsed          = 0x04ACU;
constexpr std::size_t   kOffCamEyeLerpDur              = 0x04B0U;
constexpr std::size_t   kOffCamEyeLerpDoneEdge         = 0x04B4U;
constexpr std::size_t   kOffCamWorldOffA               = 0x0540U;
constexpr std::size_t   kOffCamWorldOffAPad            = 0x054CU;
constexpr std::size_t   kOffCamWorldOffB               = 0x0560U;
constexpr std::size_t   kOffCamWorldOffBPad            = 0x056CU;
constexpr std::size_t   kOffCamProxViewVft             = 0x07A0U; // DO NOT WRITE
constexpr std::size_t   kOffCamProxOff                 = 0x07B0U;
constexpr std::size_t   kOffCamProxOffPad              = 0x07BCU;
constexpr std::size_t   kOffCamProxOffDist             = 0x07C0U;
constexpr std::size_t   kOffCamPitch                   = 0x0998U;
constexpr std::size_t   kOffCamYaw                     = 0x099CU;
constexpr std::size_t   kOffCamForcePitch              = 0x0A08U;
constexpr std::size_t   kOffCamForceYaw                = 0x0A0CU;
constexpr std::size_t   kOffCamForceReq                = 0x0A10U;
constexpr std::size_t   kOffCamInputPitch              = 0x0A78U;
constexpr std::size_t   kOffCamInputYaw                = 0x0A7CU;
constexpr std::size_t   kOffCamPadInputFlag0           = 0x0A80U;
constexpr std::size_t   kOffCamPadInputFlag1           = 0x0A81U;
constexpr std::size_t   kOffCamPadPitch                = 0x0A90U;
constexpr std::size_t   kOffCamPadYaw                  = 0x0A94U;
constexpr std::size_t   kOffCamPadSmoothPitch          = 0x0A98U;
constexpr std::size_t   kOffCamPadSmoothYaw            = 0x0A9CU;
constexpr std::size_t   kOffCamPadVelPitch             = 0x0AA0U;
constexpr std::size_t   kOffCamPadVelYaw               = 0x0AA4U;
constexpr std::size_t   kOffCamAutoTerrainPitch        = 0x15E8U;
constexpr std::size_t   kOffCamShoulderOffset          = 0x0F74U;
constexpr std::size_t   kOffCamShoulderTimer           = 0x0F90U;
constexpr std::size_t   kOffCamShoulderWeight          = 0x0F94U;
constexpr std::size_t   kOffCamDtRing                  = 0x12A8U; // float[50]
constexpr std::uint32_t kCamDtRingCount                = 50U;
constexpr std::size_t   kOffCamDtRingIdx               = 0x1370U;
constexpr std::size_t   kOffCamDtSpikeFlag             = 0x1376U;
constexpr std::size_t   kOffCamSpringVft               = 0x16E0U; // DO NOT WRITE
constexpr std::size_t   kOffCamSpringSnapFlag          = 0x16E8U;
constexpr std::size_t   kOffCamSpringStiffness         = 0x16ECU;
constexpr std::size_t   kOffCamSpringDamping           = 0x16F0U;
constexpr std::size_t   kOffCamSpringCur               = 0x1700U;
constexpr std::size_t   kOffCamSpringTarget            = 0x1710U;
constexpr std::size_t   kOffCamSpringPrevTarget        = 0x1720U;
constexpr std::size_t   kOffCamSpringAccum             = 0x1730U;
constexpr std::size_t   kOffCamSpringSkipFlag          = 0x1740U;
constexpr std::size_t   kOffCamResetLerpCountdown      = 0x17B0U;

// sUserData — Persistent Radial / F1..F4 Shortcut Page
constexpr std::size_t kOffUserDataSlotIdx              = 0x000A0U;
constexpr std::size_t kOffUserDataSaveArray            = 0x000A8U;
constexpr std::size_t kSaveSlotStride                  = 0x26CC00U;
constexpr std::size_t kOffSaveShortcutPage             = 0xF4938U;
constexpr std::size_t kOffSUserDataArenaShortcutPage   = 0x17CA8U;

constexpr std::uint32_t kRvaConstInv255            = 0x02F16200U;
constexpr std::uint32_t kRvaKbmShortcutF1F4Table   = 0x02FAB018U;
constexpr std::uint32_t kRvaKbmShortcut18TrigTable = 0x02F78C28U;
constexpr std::uint32_t kRvaKbmShortcut18RepTable  = 0x02F78C48U;
constexpr std::size_t   kSizeOfCPad                = 0x00B8U;
constexpr std::size_t   kKbmHotbarWordOffset       = 0x0004U;
constexpr std::size_t   kOffKbHotbarRel            = kOffKbActionRelBase + kKbmHotbarWordOffset;
constexpr std::size_t   kOffKbHotbarRep            = kOffKbActionRepBase + kKbmHotbarWordOffset;
constexpr std::size_t   kOffKbHotbarHoldSec        = 0x14D8U;
constexpr std::uint32_t kKbmHotbarActionIdFirst    = 46U;
constexpr std::uint32_t kKbmHotbarCount            = 12U;
constexpr std::size_t   kOffCamQuat                = 0x09A0U;

} // namespace tas::addr
