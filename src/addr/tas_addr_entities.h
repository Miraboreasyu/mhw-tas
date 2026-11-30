#pragma once
// ============================================================================
//  MHW:I 15.23 Player, Action, Animation, Skeleton Constraint, Weapon (`uWp00`),
//  Monster (`sEnemy` / `uEm013`), and Collision (`cpObjCollision`) Offsets
// ============================================================================
#include <cstddef>
#include <cstdint>

namespace tas::addr {

constexpr std::uint32_t kQuestIdFatalis                = 66845U;
constexpr std::uint32_t kMonsterIdFatalis              = 0x65U;   // 101

// Common cUnit / uModel / cActionController
constexpr std::size_t   kOffUnitAliveFlags             = 0x000CU; // (flags & 0x0E) != 0
constexpr std::size_t   kOffUnitDeltaTime              = 0x0068U; // float
constexpr std::size_t   kOffUnitDeltaFrame             = 0x006CU; // float mDeltaFrame
constexpr std::size_t   kOffUnitCompMgrHead            = 0x0078U; // cpComponent*
constexpr std::size_t   kOffCompNext                   = 0x0008U; // cpComponent*
constexpr std::size_t   kOffModelPosition              = 0x0160U; // float[4]
constexpr std::size_t   kOffModelRotation              = 0x0170U; // float[4] quat
constexpr std::size_t   kOffModelForward               = 0x0230U; // float[4]
constexpr std::size_t   kOffModelJointArray            = 0x04A8U; // cJoint* (stride 0xC0)
constexpr std::size_t   kOffModelJointMap              = 0x04B0U; // uint8_t* [jntId & 0x1FF]
constexpr std::size_t   kJointStride                   = 0x00C0U;
constexpr std::size_t   kOffJointWorldPos              = 0x0050U; // float[3]
constexpr std::size_t   kOffModelPrimaryColl           = 0x06A8U; // cpObjCollision*

constexpr std::size_t   kOffActionCtrlBase             = 0x61C8U; // cActionController[0]
constexpr std::size_t   kActionCtrlStride              = 0x06B0U;
constexpr std::uint32_t kActionCtrlCount               = 2U;
constexpr std::uint32_t kActCtrlSetCount               = 4U;      // sets 0..3
constexpr std::size_t   kActCtrlSetEntryStride         = 0x0010U;
constexpr std::size_t   kOffActCtrlTableBase           = 0x0068U; // +set*16 -> cActionBase**
constexpr std::size_t   kOffActCtrlTableCount          = 0x0070U; // +set*16 -> uint32_t count
constexpr std::uint32_t kActCtrlMaxActionsPerSet       = 1024U;
constexpr std::size_t   kOffActCtrlCurSet              = 0x00ACU; // int32_t
constexpr std::size_t   kOffActCtrlCurId               = 0x00B0U; // int32_t
constexpr std::size_t   kOffActCtrlFlags               = 0x00D0U; // uint64_t
constexpr std::size_t   kOffActionBaseTime             = 0x0008U; // float mActionTime
constexpr std::size_t   kOffActSubMode                 = 0x0030U; // int32_t
constexpr std::size_t   kOffActSubPhase                = 0x0034U; // int32_t

// Persistent 4-way blend-walk action reset offsets & 23 verified weapon subclass vtables
constexpr std::uint32_t kRvaCEaseValueVft              = 0x02F10440U;
constexpr std::size_t   kOffBlendWalkStarted           = 0x005CU;
constexpr std::size_t   kOffBlendWalkPrevWeight        = 0x0060U;
constexpr std::size_t   kOffBlendWalkStartWeight       = 0x0064U;
constexpr std::size_t   kOffBlendWalkEaseVft           = 0x0068U; // cEaseValue::vft guard (DO NOT WRITE)
constexpr std::size_t   kOffBlendWalkEaseCur           = 0x0078U;
constexpr std::size_t   kOffBlendWalkEaseDone          = 0x008CU;
constexpr std::size_t   kOffBlendWalkPrevSector        = 0x0090U;

constexpr std::uint32_t kPersistentBlendWalkVftRvas[] = {
    0x03368E50U, 0x03369958U, 0x03379F70U, 0x0337CFE0U, 0x0337E028U, 0x033827E8U,
    0x03385620U, 0x03389BD8U, 0x0338D068U, 0x03390B18U, 0x033913A8U, 0x03393EA0U,
    0x03394C80U, 0x03398E88U, 0x0339DFA0U, 0x0339ECA0U, 0x033A2A58U, 0x033A4C18U,
    0x033A5D98U, 0x033A7CC8U, 0x033A9258U, 0x033AA0C0U, 0x033AA880U
};

// sPlayer / uPlayer
constexpr std::size_t kOffSPlayerLegacyLocal           = 0x0080U;
constexpr std::size_t kOffSPlayerGlobalArr             = 0xAE48U; // uPlayer*[4]
constexpr std::size_t kOffSPlayerGlobalCnt             = 0xAEC8U; // uint32_t
constexpr std::size_t kOffPlAnimLayer                  = 0x0468U; // cpAnimationLayer*
constexpr std::size_t kOffPlAnimTree                   = 0x0470U; // cpAnimationTree*
constexpr std::size_t kOffPlLookAt                     = 0x09C0U; // cpLookAt*
constexpr std::size_t kOffPlUpperBodyAdjust            = 0x0A00U; // cpUpperBodyAdjust*
constexpr std::size_t kOffPlMantleCtrl                 = 0x14F8U; // cHumanControllerPlMaster*
constexpr std::size_t kOffPlLastMotId                  = 0x55B8U;
constexpr std::size_t kOffPlLastMotOvr                 = 0x55BCU;
constexpr std::size_t kOffPlHealthMgr                  = 0x7630U; // cpHealthManager*
constexpr std::size_t kOffPlPendulum                   = 0x7648U; // cpPendulum*
constexpr std::size_t kOffPlWeapon                     = 0x76B0U; // uWeaponMain*
constexpr std::size_t kOffPlWeaponAux                  = 0x76C8U; // auxiliary/slinger unit*
constexpr std::size_t kOffPlWeaponParam                = 0x7810U; // rWeaponParam*
constexpr std::size_t kOffPlStatusMgr                  = 0x7D20U; // cHumStatusManager*
constexpr std::size_t kOffPlCamHorizFwd                = 0x7DC0U; // float[4]
constexpr std::size_t kOffPlMainFlags                  = 0x8938U; // bit 0 = local player
constexpr std::size_t kOffPlDefFlags                   = 0x8948U;
constexpr std::size_t kOffPlGuardFlags                 = 0x894CU;
constexpr std::size_t kOffPlCounterFlags               = 0x8950U;
constexpr std::size_t kOffPlDefFlagsLatch              = 0x8978U;
constexpr std::size_t kOffPlSlopeAngle                 = 0x8E90U;
constexpr std::size_t kOffPlHitstopState               = 0xB2E0U; // -1=off, 0=pre, 1=ramp, 2=post
constexpr std::size_t kOffPlHitstopScale               = 0xB2F8U;
constexpr std::size_t kOffPlHitstopRampCur             = 0xB304U;
constexpr std::size_t kOffPlHitstopRampDur             = 0xB308U;
constexpr std::size_t kOffPlHitstopPreRem              = 0xB310U;
constexpr std::size_t kOffPlHitstopPostRem             = 0xB314U;
constexpr std::size_t kOffPlSuperArmorSec              = 0xE158U;
constexpr std::size_t kOffPlHyperArmorSec              = 0xE15CU;
constexpr std::size_t kOffPlNoHitSec                   = 0xE164U;
constexpr std::size_t kOffPlEvadeIframeFrames          = 0xE168U;
constexpr std::size_t kOffPlMotSpeedBase               = 0xE214U; // float[3]
constexpr std::size_t kOffPlCommandRestrictFlag        = 0xE44CU; // 0 = primary, !=0 = restricted
constexpr std::size_t kOffPlMotionCommon               = 0xE470U; // bit26 = NoHit
constexpr std::size_t kOffPlMotionInput                = 0xE480U; // PlMotionInput[2]*
constexpr std::size_t kPlMotionInputStride             = 0x0060U;
constexpr std::size_t kOffPlPendEaseACur               = 0xE560U;
constexpr std::size_t kOffPlPendEaseADoneEdge          = 0xE574U;
constexpr std::size_t kOffPlPendEaseBCur               = 0xE588U;
constexpr std::size_t kOffPlPendEaseBDoneEdge          = 0xE59CU;
constexpr std::size_t kOffPlPendFlagA                  = 0xE5A0U;
constexpr std::size_t kOffPlPendFlagB                  = 0xE5C0U;
constexpr std::size_t kOffPlSavedRunWalkPhase          = 0xEB70U;
constexpr std::size_t kOffPlAimPosA                    = 0x7D30U;
constexpr std::size_t kOffPlAimPosB                    = 0x7D40U;
constexpr std::size_t kOffPlTurnAngleDeg               = 0xB220U;
constexpr std::size_t kOffPlTurnAppliedDeg             = 0xB224U;
constexpr std::size_t kOffPlTurnActive                 = 0xB228U;
constexpr std::size_t kOffPlSlerpMode                  = 0xDF70U;
constexpr std::size_t kOffPlLookAtCtrl                 = 0x126C0U; // cpPlLookAtController*
constexpr std::size_t   kOffPlCombineArmorCtrl              = 0x126C8U; // cpPlCombineArmorCtrl*
constexpr std::uint32_t kRvaCpPlCombineArmorCtrlVft         = 0x0324A830U;
constexpr std::uint32_t kRvaCpPlCombineArmorCtrlCtorVftLea  = 0x012EA481U;
inline constexpr std::uint8_t kCpPlCombineArmorCtrlCtorVftLeaBytes[7] = {
    0x48, 0x8D, 0x05, 0xA8, 0x03, 0xF6, 0x01
};
constexpr std::size_t   kOffCombineArmorOwner               = 0x0060U; // uPlayer*
constexpr std::size_t   kOffCombineArmorMantleActive        = 0x0570U; // uint8_t (1 while mantle model attached)
constexpr std::size_t   kOffCombineArmorMantleEquipReq      = 0x0571U; // uint8_t (1=equip, 0=unequip)
constexpr std::size_t   kOffCombineArmorMantleDirty         = 0x0572U; // uint8_t (pending model swap)
constexpr std::size_t   kOffPlToolMgr                       = 0x12608U; // cPlayerToolManager*
constexpr std::size_t   kOffCombineArmorSlot0Unit           = 0x0070U;  // uPlCombineArmor* (head/body, deref by 0x1412ED250/0x1412EF060)
constexpr std::size_t   kOffCombineArmorSlot1Unit           = 0x00F0U;  // uPlCombineArmor* (deref by 0x1412EF060)
constexpr std::size_t   kOffCombineArmorSlot6Unit           = 0x0370U;  // uPlCombineArmor* (deref by 0x1412EF060)
constexpr std::uint32_t kRvaForceUnequipMantleImmediate     = 0x02038C50U; // void __fastcall (uPlayer*)
inline constexpr std::uint8_t kForceUnequipMantlePrologueBytes[16] = {
    0x40U, 0x53U, 0x48U, 0x83U, 0xECU, 0x20U, 0x48U, 0x8BU,
    0xD9U, 0x48U, 0x8BU, 0x89U, 0x08U, 0x26U, 0x01U, 0x00U
};
constexpr std::uint32_t kRvaApplyPendingMantleSwap          = 0x012ED250U; // void __fastcall (cpPlCombineArmorCtrl*)
inline constexpr std::uint8_t kApplyPendingMantleSwapPrologueBytes[13] = {
    0x40U, 0x53U, 0x48U, 0x83U, 0xECU, 0x30U, 0x80U, 0xB9U,
    0x72U, 0x05U, 0x00U, 0x00U, 0x00U
};
constexpr std::size_t kOffPlAimMode                    = 0x128F0U;
constexpr std::size_t kOffPlEmoteId                    = 0x13CC0U;

// cpAnimationLayer / nAnimation::Layer::MotionLayer / nAnimation::Motion / cpAnimationTree
constexpr std::uint32_t kRvaAnimationMotionVft         = 0x0351FE18U;
constexpr std::uint32_t kRvaMotionLayerVft             = 0x035193B8U;
constexpr std::uint32_t kRvaCpAnimationLayerVft        = 0x035067E0U;
constexpr std::uint32_t kRvaCpAnimationTreeVft         = 0x03506DE0U;
constexpr std::uint32_t kRvaAnimMotionCtorVftLea       = 0x023B7F51U;
constexpr std::uint32_t kRvaAnimLayerCtorVftLea        = 0x022458A4U;
inline constexpr std::uint8_t kAnimMotionCtorVftLeaBytes[7] = { 0x48, 0x8D, 0x05, 0xC0, 0x7E, 0x16, 0x01 };
inline constexpr std::uint8_t kAnimLayerCtorVftLeaBytes[7]  = { 0x48, 0x8D, 0x05, 0x35, 0x0F, 0x2C, 0x01 };

constexpr std::size_t   kOffAnimLayerArrayBase         = 0x0080U; // MotionLayer[6]
constexpr std::size_t   kAnimLayerStride               = 0x2570U;
constexpr std::uint32_t kAnimLayerCount                = 6U;
constexpr std::uint32_t kAnimSlotCount                 = 4U;
constexpr std::size_t   kAnimSlotStride                = 0x01B0U;
constexpr std::size_t   kOffAnimLayerRootMoveDelta     = 0xE250U;
constexpr std::size_t   kOffAnimLayerFrameSkip         = 0xE278U;
constexpr std::size_t   kOffAnimLayerDtAccum           = 0xE27CU;
constexpr std::size_t   kOffMotionLayerActFlags        = 0x0008U;
constexpr std::size_t   kOffMotionLayerActSlots        = 0x0030U; // nAnimation::Motion[4]
constexpr std::size_t   kOffMotionLayerActSyncBlend    = 0x06F8U;
constexpr std::size_t   kOffMotionLayerTransState      = 0x0758U;
constexpr std::size_t   kOffMotionLayerOldFlags        = 0x12D8U;
constexpr std::size_t   kOffMotionLayerOldSlots        = 0x12F0U; // nAnimation::Motion[4]
constexpr std::size_t   kOffMotionLayerOldSyncBlend    = 0x24F0U;

constexpr std::size_t   kOffAnimSlotMotId              = 0x000AU; // int16_t (-1 == inactive)
constexpr std::size_t   kOffAnimSlotState              = 0x000CU;
constexpr std::size_t   kOffAnimSlotPrevState          = 0x000EU;
constexpr std::size_t   kOffAnimSlotFlags              = 0x0018U;
constexpr std::size_t   kOffAnimSlotStartFrame         = 0x0020U;
constexpr std::size_t   kOffAnimSlotOverFrame          = 0x0024U; // ctor 0.0f
constexpr std::size_t   kOffAnimSlotPrevStep           = 0x0028U; // ctor 1.0f
constexpr std::size_t   kOffAnimSlotRotDelta           = 0x0030U; // quat (0,0,0,1)
constexpr std::size_t   kOffAnimSlotPosDelta           = 0x0040U; // vec3 (0,0,0,0)
constexpr std::size_t   kOffAnimSlotWeight             = 0x0058U;
constexpr std::size_t   kOffAnimSlotFrame              = 0x005CU;
constexpr std::size_t   kOffAnimSlotPrevFrame          = 0x0060U;
constexpr std::size_t   kOffAnimSlotFrameMax           = 0x0064U;
constexpr std::size_t   kOffAnimSlotSpeed              = 0x006CU;
constexpr std::size_t   kOffAnimSlotEvalFrame          = 0x0074U;
constexpr std::size_t   kOffAnimSlotNextFrame          = 0x0078U;
constexpr std::size_t   kOffAnimSlotPrevRootPos        = 0x00C0U;

constexpr std::size_t   kOffSyncBlendFlags             = 0x0008U;
constexpr std::size_t   kOffSyncBlendSegLenA           = 0x0010U;
constexpr std::size_t   kOffSyncBlendSegLenB           = 0x0014U;
constexpr std::size_t   kOffSyncBlendSegCurA           = 0x0018U;
constexpr std::size_t   kOffSyncBlendSegCurB           = 0x001CU;
constexpr std::size_t   kOffSyncBlendParam             = 0x0024U;
constexpr std::size_t   kOffSyncBlendNormPrev          = 0x0034U;
constexpr std::size_t   kOffSyncBlendNormNext          = 0x0038U;
constexpr std::size_t   kOffSyncBlendIdx0              = 0x003CU;
constexpr std::size_t   kOffSyncBlendIdx1              = 0x0040U;
constexpr std::size_t   kOffSyncBlendIdx2              = 0x0044U;
constexpr std::size_t   kOffTransStateFlags            = 0x0008U;
constexpr std::size_t   kOffTransStateDur              = 0x000CU;
constexpr std::size_t   kOffTransStateElap             = 0x0010U;
constexpr std::size_t   kOffTransStateWeight           = 0x0014U;
constexpr std::size_t   kOffTransStateSyncPhase        = 0x001CU;
constexpr std::size_t   kOffTransStateNewIdx           = 0x0020U;
constexpr std::size_t   kOffTransStateOldIdx           = 0x0024U;

constexpr std::size_t   kOffAnimTreeCurState0          = 0x04A8U;
constexpr std::size_t   kOffAnimTreeOldState0          = 0x04B0U;
constexpr std::size_t   kOffAnimTreeElap0              = 0x04B8U;
constexpr std::size_t   kOffAnimTreeBlendDur0          = 0x04C0U;
constexpr std::size_t   kOffAnimTreeStateFlags         = 0x0008U;
constexpr std::size_t   kOffAnimTreeStateId            = 0x0018U;

// Skeleton IIR resets: cpLookAt, uCnsLookAtJoint, cpPlLookAtController, cpUpperBodyAdjust, cpPendulum
constexpr std::size_t   kOffLookAtOwner                = 0x0140U;
constexpr std::size_t   kOffLookAtJointArray           = 0x0160U;
constexpr std::size_t   kLookAtJointStride             = 0x0270U;
constexpr std::uint32_t kLookAtJointMax                = 10U;
constexpr std::size_t   kOffLookAtTargetPos            = 0x19C0U;
constexpr std::size_t   kOffLookAtJointCount           = 0x1AA0U; // read-only
constexpr std::size_t   kOffLookAtFlagsA               = 0x1AA4U;
constexpr std::size_t   kOffLookAtFlagsB               = 0x1AA8U;
constexpr std::size_t   kOffLookAtFlagsC               = 0x1AACU;
constexpr std::size_t   kOffLookAtMinAngA              = 0x1AB4U;
constexpr std::size_t   kOffLookAtMinAngB              = 0x1AB8U;
constexpr std::size_t   kOffLookAtStateA               = 0x1ABCU;
constexpr std::size_t   kOffLookAtStateB               = 0x1AC0U;
constexpr std::size_t   kOffLookAtWeightA              = 0x1AD4U;
constexpr std::size_t   kOffLookAtWeightB              = 0x1AD8U;
constexpr std::size_t   kOffLookAtWeightC              = 0x1ADCU;
constexpr std::size_t   kOffLookAtBlend                = 0x1AE4U; // DO NOT TOUCH +0x1AE0

constexpr std::size_t   kOffCnsJointSelfPtr            = 0x0140U;
constexpr std::size_t   kOffCnsJointOwnerPtr           = 0x0170U;
constexpr std::size_t   kOffCnsJointSpeed              = 0x0178U;
constexpr std::size_t   kOffCnsJointWeight             = 0x017CU;
constexpr std::size_t   kOffCnsJointEuler              = 0x01A0U;
constexpr std::size_t   kOffCnsJointTargetQuat         = 0x01B0U;
constexpr std::size_t   kOffCnsJointCurQuat            = 0x01C0U;
constexpr std::size_t   kOffCnsJointPrevQuat           = 0x01D0U;

constexpr std::size_t   kOffPlLookAtCtrlOwner          = 0x0030U;
constexpr std::size_t   kOffPlLookAtCtrlEaseCur        = 0x0070U;
constexpr std::size_t   kOffPlLookAtCtrlEaseDone       = 0x0084U;
constexpr std::size_t   kOffPlLookAtCtrlLookAtPtr      = 0x0088U;
constexpr std::size_t   kOffPlLookAtCtrlVecC0          = 0x00C0U;
constexpr std::size_t   kOffPlLookAtCtrlDistD0         = 0x00D0U;
constexpr std::size_t   kOffPlLookAtCtrlPadDC          = 0x00DCU;
constexpr std::size_t   kOffPlLookAtCtrlStateE0        = 0x00E0U;
constexpr std::size_t   kOffPlLookAtCtrlFlag170        = 0x0170U;
constexpr std::size_t   kOffPlLookAtCtrlRampA          = 0x0180U;
constexpr std::size_t   kOffPlLookAtCtrlRampB          = 0x0198U;
constexpr std::size_t   kOffPlLookAtCtrlWeight1B0      = 0x01B0U;
constexpr std::size_t   kOffPlLookAtCtrlFlag1B4        = 0x01B4U;
constexpr std::size_t   kOffPlLookAtCtrlOverrideTimer  = 0x01B8U;
constexpr std::size_t   kOffPlLookAtCtrlFlag1BC        = 0x01BCU;
constexpr std::size_t   kOffPlLookAtCtrlOverridePos    = 0x01C0U;
constexpr std::size_t   kOffPlLookAtCtrlBlend1D0       = 0x01D0U;

constexpr std::size_t   kOffUbaJointCount              = 0x0108U; // read-only
constexpr std::size_t   kOffUbaOwner                   = 0x0118U;
constexpr std::size_t   kOffUbaJointArray              = 0x0140U;
constexpr std::size_t   kUbaJointStride                = 0x02E0U;
constexpr std::uint32_t kUbaJointMax                   = 10U;

constexpr std::size_t   kOffPendOwner                  = 0x0030U;
constexpr std::size_t   kOffPendAnchorPos              = 0x0060U;
constexpr std::size_t   kOffPendBobPos                 = 0x0070U;
constexpr std::size_t   kOffPendScalar80               = 0x0080U;
constexpr std::size_t   kOffPendEase1Cur               = 0x0098U;
constexpr std::size_t   kOffPendEase1Done              = 0x00ACU;
constexpr std::size_t   kOffPendEase2Cur               = 0x00C0U;
constexpr std::size_t   kOffPendEase2Elap              = 0x00CCU;
constexpr std::size_t   kOffPendEase2Done              = 0x00D4U;
constexpr std::size_t   kOffPendFlagsD8                = 0x00D8U;
constexpr std::size_t   kOffPendAngleE0                = 0x00E0U;
constexpr std::size_t   kOffPendScalarE4               = 0x00E4U;
constexpr std::size_t   kOffPendScaleE8                = 0x00E8U;
constexpr std::size_t   kOffPendScaleEC                = 0x00ECU;
constexpr std::size_t   kOffPendLengthF0               = 0x00F0U;

// Status / Mantle / Health / Stamina / Weapon (`uWp00`)
constexpr std::size_t kOffStatusFrostcraftGauge        = 0x0788U;
constexpr std::size_t kOffStatusFrostcraftTier         = 0x078CU;
constexpr std::size_t kOffMantleActiveId               = 0x0E04U;
constexpr std::size_t kOffHealthMax                    = 0x0060U;
constexpr std::size_t kOffHealthCur                    = 0x0064U;
constexpr std::size_t kOffStaminaCur                   = 0x006CU;
constexpr std::size_t kOffStaminaMax                   = 0x0074U;
constexpr std::size_t kOffWpSubModel                   = 0x1BA0U;
constexpr std::size_t kOffWpSharpness                  = 0x20F8U;
constexpr std::size_t kOffWp00ChargeTimer              = 0x2350U;
constexpr std::size_t kOffWp00OverchargeTime           = 0x2354U;
constexpr std::size_t kOffWp00ChargeLevel              = 0x2358U;
constexpr std::size_t kOffWp00ChargeType               = 0x2364U;
constexpr std::size_t kOffWp00AuraState                = 0x2368U;
constexpr std::size_t kOffWp00TcsExFlag                = 0x23F7U;
constexpr std::size_t kOffWpParamSweetspotMult         = 0x035CU;

// sEnemy / uEnemy / Fatalis (`uEm013`)
constexpr std::size_t   kOffSEnemyList                 = 0x0038U; // uAiEm*[128]
constexpr std::size_t   kSEnemyListMax                 = 128U;
constexpr std::size_t   kOffAiEmParent                 = 0x0138U; // uEnemy*
constexpr std::size_t   kOffEmHealthMgr                = 0x7670U; // cpHealthManager*
constexpr std::size_t   kOffEmMonsterId                = 0x12280U;
constexpr std::size_t   kOffEmDamageCheck              = 0x14520U; // cEmDamageCheck
constexpr std::size_t   kOffEmDmgGroupBase             = 0x0018U;
constexpr std::size_t   kEmDmgGroupStride              = 0x01F8U;
constexpr std::size_t   kOffEmDmgGroupCount            = 0x1F98U;
constexpr std::size_t   kOffEmHeadFlinchMaxHp          = 0x14544U;
constexpr std::size_t   kOffEmHeadFlinchCurHp          = 0x14548U;
constexpr std::size_t   kOffEmHeadFlinchCount          = 0x14550U;
constexpr std::size_t   kOffEmDmgPartTierBase          = 0x1FA0U;
constexpr std::size_t   kEmDmgPartTierStride           = 0x0788U;
constexpr std::size_t   kOffEmDmgPartTierCount         = 0x2720U;
constexpr std::size_t   kEmDmgPartEntryStride          = 0x0078U;
constexpr std::size_t   kOffEmDmgPartMaxHp             = 0x000CU;
constexpr std::size_t   kOffEmDmgPartCurHp             = 0x0010U;
constexpr std::size_t   kOffEmDmgPartBreakCnt          = 0x0018U;
constexpr std::size_t   kOffEmDmgPartEnabled           = 0x001CU;
constexpr std::size_t   kOffEmDmgPartBaseGrp           = 0x006CU;
constexpr std::size_t   kOffEmDmgMainBreakBase         = 0x3638U;
constexpr std::size_t   kOffEmDmgMainBreakCount        = 0x3838U;
constexpr std::size_t   kOffEmDmgSubBreakTierBase      = 0x3840U;
constexpr std::size_t   kEmDmgSubBreakTierStride       = 0x0208U;
constexpr std::size_t   kOffEmDmgSubBreakTierCount     = 0x3A40U;
constexpr std::size_t   kEmDmgBreakEntryStride         = 0x0020U;
constexpr std::size_t   kOffEmDmgBreakId               = 0x0008U;
constexpr std::size_t   kOffEmDmgBreakMaxCnt           = 0x000CU;
constexpr std::size_t   kOffEmDmgBreakCurCnt           = 0x0010U;
constexpr std::size_t   kOffEmDmgBreakReqDepl          = 0x0018U;
constexpr std::size_t   kOffEmDmgBreakEnabled          = 0x001CU;
constexpr std::size_t   kOffEmScarBase                 = 0x1C450U;
constexpr std::size_t   kOffEmHeadBreakCount           = 0x1CEC0U;
constexpr std::size_t   kOffEmPrevLaunchActPair        = 0x1D950U;
constexpr std::size_t   kOffEm013FinalMode             = 0x20930U;
constexpr std::size_t   kOffEm013PhaseState            = 0x20934U;
constexpr std::size_t   kOffEm013ExtraBreakCarry       = 0x20C68U;

// cpObjCollision -> cNode -> cCollIndex / cCollNodePl/Em -> cCollGeom
constexpr std::size_t   kOffObjCollNodeCount           = 0x0158U;
constexpr std::size_t   kOffObjCollNodeArray           = 0x0168U;
constexpr std::size_t   kOffObjColOwnerUnit            = 0x01A8U;
constexpr std::size_t   kOffObjColContactArray         = 0x17F0U;
constexpr std::size_t   kOffObjColContactCount         = 0x4FF0U;
constexpr std::size_t   kObjColContactStride           = 0x0070U;
constexpr std::uint32_t kObjColContactMax              = 0x0080U;
constexpr std::size_t   kOffObjColHitHistory           = 0x5400U;
constexpr std::uint32_t kObjColHitHistoryCount         = 16U;
constexpr std::size_t   kOffContactRecAttNode          = 0x0008U;
constexpr std::size_t   kOffContactRecAttGeom          = 0x0018U;
constexpr std::size_t   kOffContactRecTargetUnit       = 0x0028U;
constexpr std::size_t   kOffContactRecTier             = 0x0050U;
constexpr std::size_t   kOffCNodeGeomCount             = 0x0058U;
constexpr std::size_t   kOffCNodeGeomArray             = 0x0068U;
constexpr std::size_t   kOffCNodeParentColl            = 0x0078U;
constexpr std::size_t   kOffCNodeCollIndex             = 0x0098U;
constexpr std::size_t   kOffCNodeResCollNode           = 0x00A0U;
constexpr std::size_t   kOffCNodeAttackParam           = 0x00A8U;
constexpr std::size_t   kOffCNodeDestroyReq            = 0x00B0U;
constexpr std::size_t   kOffCNodeIsActive              = 0x00B1U;
constexpr std::size_t   kOffCNodeResPlHolder           = 0x00C8U;
constexpr std::size_t   kOffCollIndexLinkId            = 0x0020U;
constexpr std::size_t   kOffCollIndexPlNodeIdx         = 0x0030U;
constexpr std::size_t   kOffResPlHolderCount           = 0x00B8U;
constexpr std::size_t   kOffResPlHolderArray           = 0x00C8U;
constexpr std::size_t   kOffCollNodePlSweetspotIdx     = 0x0020U;
constexpr std::size_t   kOffCollNodeEmPartIdx          = 0x0060U;
constexpr std::size_t   kOffCGeomResGeom               = 0x0008U;
constexpr std::size_t   kOffCollGeomIndex              = 0x000EU;
constexpr std::size_t   kOffCollGeomJnt0               = 0x0010U;
constexpr std::intptr_t kConsumeContactsOffValidRecs   = -0x40;
constexpr std::intptr_t kConsumeContactsOffTieIndices  = 0x03C0;
constexpr std::uint32_t kObjColAmbientRngCondId        = 0x414D4230U; // 'AMB0'
constexpr std::uint32_t kObjColSweetspotRngCondId      = 0x53575350U; // 'SWSP'
constexpr std::uint32_t kRvaActionCtrlGetCurrentAction = 0x0026A420U;
constexpr std::uint32_t kRvaPlMotionInputGetKey        = 0x00268290U;
constexpr std::uint32_t kRvaEm013GetPhaseThreshold     = 0x004A81F0U;
constexpr std::uint32_t kRvaModelGetJoint              = 0x005A3650U;
constexpr std::uint32_t kRvaPlayerHasSkillParam        = 0x019221F0U;
constexpr std::uint32_t kRvaGetMainPlayer              = 0x01B42010U;
constexpr std::uint32_t kRvaAiEmGetParent              = 0x01BAD520U;
constexpr std::uint32_t kRvaPlayerGetMotionInput2      = 0x01F620B0U;
constexpr std::size_t   kOffUnitMoveLineBase           = 0x0038U;
constexpr std::size_t   kOffEmDmgPartActiveScale       = 0x0069U;
constexpr std::size_t   kOffEmPartsBreakCtrl           = 0x1CD70U;
constexpr std::size_t   kOffEmPartsBreakCounts         = 0x1CEC0U;
constexpr std::size_t   kObjColHitHistoryStride        = 0x0020U;

} // namespace tas::addr
