#pragma once
// ============================================================================
//  MHW:I 15.23 (Steam Build 15539686, ImageBase 0x140000000) Verified RVAs,
//  28-Hook Prologues, Patch P1 & Struct Offsets for `rng_tas.dll`
//  Every hook prologue & Patch P1 verified byte-for-byte against `text_1523.bin`.
// ============================================================================
#include "tas_hook.h"

#include <cstddef>
#include <cstdint>

namespace tas::addr {

// ============================================================================
//  1. Verified 28-Hook Specifications (ALL 16B-aligned, ZERO RIP-rel bytes)
// ============================================================================
enum HookIndex : std::size_t {
    kHookMainUpdateTiming      = 0,
    kHookUnitSortMoveLine      = 1,
    kHookPadMove               = 2,
    kHookKeyboardMove          = 3,
    kHookPlCmdCtrlUpdate       = 4,
    kHookCameraMove            = 5,
    kHookMouseMove             = 6,
    kHookObjColConsumeContacts = 7,
    kHookDispatchRenderWorkers = 8,
    kHookSMhRenderMove         = 9,
    kHookUmbraShadowCull       = 10,
    kHookUmbraCameraCull       = 11,
    kHookSMhSceneMove          = 12,
    kHookSMhSpeedTreeMove      = 13,
    kHookSMhUnitMoveAfterLine  = 14,
    kHookGuiObjEffectDraw      = 15,
    kHookUmbraShadowCull2      = 16,
    kHookBaseModelDrawModel    = 17,
    kHookSMhInstancingV50      = 18,
    kHookNetworkMove           = 19,
    kHookUnitMoveLine          = 20,
    kHookBaseModelMatCb        = 21,
    kHookSpeedTreeMatCb        = 22,
    kHookEffEmitterDrawA       = 23,
    kHookEffEmitterDrawB       = 24,
    kHookInstancingLightCb     = 25,
    kHookSMhWwiseManagerMove   = 26,
    kHookWwiseQueue1Push       = 27,
    kHookCount                 = 28
};

constexpr std::uint32_t kRvaMainUpdateTiming      = 0x0225F9F0U; // sMain::updateTiming(sMain*)
constexpr std::uint32_t kRvaUnitSortMoveLine      = 0x0221BF40U; // sUnit::sortMoveLine(MoveLine*, MtArray<JobItem>*, uint32_t*)
constexpr std::uint32_t kRvaSMhPadMove            = 0x01B168C0U; // sMhPad::move(sMhPad*)
constexpr std::uint32_t kRvaSMhKeyboardMove       = 0x00485D90U; // sMhKeyboard::move(sMhKeyboard*)
constexpr std::uint32_t kRvaPlCmdCtrlUpdate       = 0x01230BB0U; // cPlayerCommandController::update(this*)
constexpr std::uint32_t kRvaCameraMove            = 0x01FA37E0U; // uMhCamera::move(uMhCamera*)
constexpr std::uint32_t kRvaSMhMouseMove          = 0x00489800U; // sMhMouse::move(sMhMouse*)
constexpr std::uint32_t kRvaObjColConsumeContacts = 0x012DEF10U; // cpObjCollision::consumeContacts(cpObjCollision*)
constexpr std::uint32_t kRvaDispatchRenderWorkers = 0x0229CD20U; // sRender::dispatchRenderWorkers(sMhRender*)
constexpr std::uint32_t kRvaSMhRenderMove         = 0x0229A080U; // sMhRender::move(sMhRender*)
constexpr std::uint32_t kRvaUmbraShadowCull       = 0x026E4280U; // uint8_t sUmbra::shadowCull(sUmbra*, camData*, shadowData*)
constexpr std::uint32_t kRvaUmbraCameraCull       = 0x026E3D20U; // uint8_t sUmbra::cameraCull(sUmbra*, camData*)
constexpr std::uint32_t kRvaSMhSceneMove          = 0x02283BA0U; // sMhScene::move(sMhScene*)
constexpr std::uint32_t kRvaSMhSpeedTreeMove      = 0x026D9090U; // sMhSpeedTree.v30(sMhSpeedTree*)
constexpr std::uint32_t kRvaSMhUnitMoveAfterLine  = 0x0221B400U; // sMhUnit.v50(sUnit*, uint32_t lineIdx)
constexpr std::uint32_t kRvaGuiObjEffectDraw      = 0x00B964A0U; // cGUIObjEffect::vft+0x78(cGUIObjEffect*, nGUI::Draw*)
constexpr std::uint32_t kRvaUmbraShadowCull2      = 0x026E44C0U; // uint8_t sUmbra::shadowCull2(sUmbra*, camData*, shadowData*)
constexpr std::uint32_t kRvaBaseModelDrawModel    = 0x0222E630U; // void uBaseModel::drawModel(uBaseModel*, cDraw*, rModel*, void* matRes, void* drawCtx)
constexpr std::uint32_t kRvaSMhInstancingV50      = 0x022E2210U; // void sMhInstancing.v50(sMhInstancing*)
constexpr std::uint32_t kRvaNetworkMove           = 0x022ADAE0U; // void sNetwork::move(sNetwork*)
constexpr std::uint32_t kRvaUnitMoveLine          = 0x0221ACE0U; // void sUnit::moveLine(sUnit*, uint32_t lineIdx)
constexpr std::uint32_t kRvaBaseModelMatCb        = 0x022302B0U; // void uBaseModel::setupMaterialConstants(uBaseModel*, cDraw*, void* drawCtx)
constexpr std::uint32_t kRvaSpeedTreeMatCb        = 0x026DC690U; // void uSpeedTree::setupMaterialConstants(uSpeedTree*, cDraw*, void* drawCtx)
constexpr std::uint32_t kRvaEffEmitterDrawA       = 0x0262DFE0U; // void cEffectEmitter::drawSubA(cDraw*, void*, cEffectEmitter*)
constexpr std::uint32_t kRvaEffEmitterDrawB       = 0x0262E8B0U; // void cEffectEmitter::drawSubB(cDraw*, void*, cEffectEmitter*)
constexpr std::uint32_t kRvaInstancingLightCb     = 0x02231130U; // void uBaseModel::uploadInstanceLightCb(uBaseModel*, cDraw*, void* drawCtx)
constexpr std::uint32_t kRvaSMhWwiseManagerMove   = 0x01B20030U; // void sMhWwiseManager::move(sMhWwiseManager*)
constexpr std::uint32_t kRvaWwiseQueue1Push       = 0x02650C50U; // uint8_t Queue1::push(Queue1*, cWwiseRequest*)

inline constexpr tas::HookSpec kHookSpecs[kHookCount] = {
    // 0: sMain::updateTiming (patchLen=5: mov [rsp+0x10], rbx)
    {
        "sMain::updateTiming",
        kRvaMainUpdateTiming,
        5U,
        { 0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48, 0x89, 0x7C, 0x24, 0x20, 0x41 }
    },
    // 1: sUnit::sortMoveLine (patchLen=6: push rbp; push r14; push r15)
    {
        "sUnit::sortMoveLine",
        kRvaUnitSortMoveLine,
        6U,
        { 0x40, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8D, 0x6C, 0x24, 0x30, 0x4C }
    },
    // 2: sMhPad::move (patchLen=5: mov [rsp+0x08], rbx)
    {
        "sMhPad::move",
        kRvaSMhPadMove,
        5U,
        { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48 }
    },
    // 3: sMhKeyboard::move (patchLen=5: mov [rsp+0x08], rbx)
    {
        "sMhKeyboard::move",
        kRvaSMhKeyboardMove,
        5U,
        { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48 }
    },
    // 4: cPlayerCommandController::update (patchLen=6: mov rax,rsp; push rbp; push r15)
    {
        "cPlayerCommandController::update",
        kRvaPlCmdCtrlUpdate,
        6U,
        { 0x48, 0x8B, 0xC4, 0x55, 0x41, 0x57, 0x48, 0x8D, 0x68, 0xC8, 0x48, 0x81, 0xEC, 0x28, 0x01, 0x00 }
    },
    // 5: uMhCamera::move (patchLen=5: mov r11,rsp; push rbp; push rdi)
    {
        "uMhCamera::move",
        kRvaCameraMove,
        5U,
        { 0x4C, 0x8B, 0xDC, 0x55, 0x57, 0x41, 0x56, 0x49, 0x8D, 0x6B, 0x98, 0x48, 0x81, 0xEC, 0x50, 0x01 }
    },
    // 6: sMhMouse::move (patchLen=8: push rbx; push r15; sub rsp, 0x28)
    {
        "sMhMouse::move",
        kRvaSMhMouseMove,
        8U,
        { 0x40, 0x53, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0xD9, 0xE8, 0x90, 0xF1, 0xE5, 0x01 }
    },
    // 7: cpObjCollision::consumeContacts (patchLen=5: mov r11,rsp; push rbp; push rbx)
    {
        "cpObjCollision::consumeContacts",
        kRvaObjColConsumeContacts,
        5U,
        { 0x4C, 0x8B, 0xDC, 0x55, 0x53, 0x49, 0x8D, 0xAB, 0xC8, 0xF9, 0xFF, 0xFF, 0x48, 0x81, 0xEC, 0x28 }
    },
    // 8: sRender::dispatchRenderWorkers (patchLen=5: mov [rsp+0x10], rbx)
    {
        "sRender::dispatchRenderWorkers",
        kRvaDispatchRenderWorkers,
        5U,
        { 0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xF9, 0xE8, 0xFE, 0xC8 }
    },
    // 9: sMhRender::move (patchLen=5: mov [rsp+0x10], rbx)
    {
        "sMhRender::move",
        kRvaSMhRenderMove,
        5U,
        { 0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x56, 0x57, 0x41, 0x56, 0x48, 0x83 }
    },
    // 10: sUmbra::shadowCull (patchLen=5: push rbx; push rsi; push r13)
    {
        "sUmbra::shadowCull",
        kRvaUmbraShadowCull,
        5U,
        { 0x40, 0x53, 0x56, 0x41, 0x55, 0x48, 0x83, 0xEC, 0x40, 0x49, 0x8B, 0xF0, 0x4C, 0x8B, 0xEA, 0x45 }
    },
    // 11: sUmbra::cameraCull (patchLen=5: mov [rsp+0x18], rbx)
    {
        "sUmbra::cameraCull",
        kRvaUmbraCameraCull,
        5U,
        { 0x48, 0x89, 0x5C, 0x24, 0x18, 0x56, 0x48, 0x83, 0xEC, 0x20, 0x8B, 0x82, 0x20, 0x0A, 0x01, 0x00 }
    },
    // 12: sMhScene::move (patchLen=12: sub rsp, 0x38; movss xmm0, [rcx+0xE948])
    {
        "sMhScene::move",
        kRvaSMhSceneMove,
        12U,
        { 0x48, 0x83, 0xEC, 0x38, 0xF3, 0x0F, 0x10, 0x81, 0x48, 0xE9, 0x00, 0x00, 0x0F, 0x2F, 0x05, 0xA5 }
    },
    // 13: sMhSpeedTree.v30 (patchLen=5: mov [rsp+0x10], rbx)
    {
        "sMhSpeedTree.v30",
        kRvaSMhSpeedTreeMove,
        5U,
        { 0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x8B, 0xF9, 0x48, 0x8B, 0x0D }
    },
    // 14: sMhUnit.v50 (patchLen=6: push rdi; sub rsp, 0x70)
    {
        "sMhUnit.v50",
        kRvaSMhUnitMoveAfterLine,
        6U,
        { 0x40, 0x57, 0x48, 0x83, 0xEC, 0x70, 0x48, 0x8B, 0x05, 0x3B, 0x8D, 0xFA, 0x02, 0x48, 0x8B, 0xF9 }
    },
    // 15: cGUIObjEffect::draw (patchLen=5: push rbp; push rbx; push rsi; push rdi)
    {
        "cGUIObjEffect::draw",
        kRvaGuiObjEffectDraw,
        5U,
        { 0x40, 0x55, 0x53, 0x56, 0x57, 0x48, 0x8D, 0x6C, 0x24, 0xD8, 0x48, 0x81, 0xEC, 0x28, 0x01, 0x00 }
    },
    // 16: sUmbra::shadowCull2 (patchLen=5: mov [rsp+0x18], rbx)
    {
        "sUmbra::shadowCull2",
        kRvaUmbraShadowCull2,
        5U,
        { 0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x6C, 0x24, 0x20, 0x56, 0x41, 0x55, 0x41, 0x56, 0x48 }
    },
    // 17: uBaseModel::drawModel (patchLen=5: mov [rsp+0x20], r9)
    {
        "uBaseModel::drawModel",
        kRvaBaseModelDrawModel,
        5U,
        { 0x4C, 0x89, 0x4C, 0x24, 0x20, 0x4C, 0x89, 0x44, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41 }
    },
    // 18: sMhInstancing.v50 (patchLen=5: mov [rsp+0x20], rbx)
    {
        "sMhInstancing.v50",
        kRvaSMhInstancingV50,
        5U,
        { 0x48, 0x89, 0x5C, 0x24, 0x20, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x33, 0xFF, 0x48, 0x89, 0x74, 0x24 }
    },
    // 19: sNetwork::move (patchLen=5: mov [rsp+0x08], rbx)
    {
        "sNetwork::move",
        kRvaNetworkMove,
        5U,
        { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48 }
    },
    // 20: sUnit::moveLine (patchLen=6: push rbp; push rsi; push rdi; push r12)
    {
        "sUnit::moveLine",
        kRvaUnitMoveLine,
        6U,
        { 0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x70 }
    },
    // 21: uBaseModel::setupMaterialConstants (patchLen=5: mov rax,rsp; push rbp; push rdi)
    {
        "uBaseModel::setupMaterialConstants",
        kRvaBaseModelMatCb,
        5U,
        { 0x48, 0x8B, 0xC4, 0x55, 0x57, 0x41, 0x54, 0x48, 0x8D, 0x68, 0x98, 0x48, 0x81, 0xEC, 0x50, 0x01 }
    },
    // 22: uSpeedTree::setupMaterialConstants (patchLen=5: mov [rsp+0x08], rbx)
    {
        "uSpeedTree::setupMaterialConstants",
        kRvaSpeedTreeMatCb,
        5U,
        { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48 }
    },
    // 23: cEffectEmitter::drawSubA (patchLen=5: mov [rsp+0x08], rcx)
    {
        "cEffectEmitter::drawSubA",
        kRvaEffEmitterDrawA,
        5U,
        { 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x56, 0x41, 0x55, 0x48, 0x8D, 0xAC, 0x24, 0xE0, 0xFE, 0xFF }
    },
    // 24: cEffectEmitter::drawSubB (patchLen=5: mov [rsp+0x08], rcx)
    {
        "cEffectEmitter::drawSubB",
        kRvaEffEmitterDrawB,
        5U,
        { 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x41, 0x54, 0x41, 0x55, 0x48, 0x8D, 0xAC, 0x24, 0x70, 0xFE }
    },
    // 25: uBaseModel::uploadInstanceLightCb (patchLen=5: mov [rsp+0x18], rsi)
    {
        "uBaseModel::uploadInstanceLightCb",
        kRvaInstancingLightCb,
        5U,
        { 0x48, 0x89, 0x74, 0x24, 0x18, 0x57, 0x48, 0x83, 0xEC, 0x20, 0xF6, 0x81, 0xC8, 0x02, 0x00, 0x00 }
    },
    // 26: sMhWwiseManager::move (patchLen=8: push rsi; push r13; sub rsp, 0x68)
    {
        "sMhWwiseManager::move",
        kRvaSMhWwiseManagerMove,
        8U,
        { 0x40, 0x56, 0x41, 0x55, 0x48, 0x83, 0xEC, 0x68, 0x48, 0x89, 0x9C, 0x24, 0x80, 0x00, 0x00, 0x00 }
    },
    // 27: Queue1::push (patchLen=5: mov [rsp+0x10], rbx)
    {
        "Queue1::push",
        kRvaWwiseQueue1Push,
        5U,
        { 0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x8B, 0x41, 0x58, 0x48, 0x8B, 0xFA }
    }
};

// Patch P1 (`cUnit::stampCurFrameDrawnPassMask @ 0x1422290F0`, 16B-aligned):
//   Vanilla : 0F B7 82 52 01 00 00  09 41 54     C3 CC CC CC CC CC
//             movzx eax, word [rdx+0x152]; or [rcx+0x54], eax; ret
//   Patched : 0F B7 82 52 01 00 00  F0 09 41 54  C3 CC CC CC CC
//             movzx eax, word [rdx+0x152]; lock or [rcx+0x54], eax; ret
// Eliminates the vanilla non-atomic RMW race on `cUnit+0x54` across parallel
// camera passes during `sMhRender::move` MT fast-forward (single 16B CAS).
constexpr std::uint32_t kRvaStampCurFrameDrawnPassMask = 0x022290F0U;
inline constexpr std::uint8_t kPatchP1OrigBytes[16] = {
    0x0F, 0xB7, 0x82, 0x52, 0x01, 0x00, 0x00, 0x09, 0x41, 0x54, 0xC3, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC
};
inline constexpr std::uint8_t kPatchP1PatchedBytes[16] = {
    0x0F, 0xB7, 0x82, 0x52, 0x01, 0x00, 0x00, 0xF0, 0x09, 0x41, 0x54, 0xC3, 0xCC, 0xCC, 0xCC, 0xCC
};

// ============================================================================
//  2. Verified Game Function, RNG Callsite & `.rdata` RVAs
// ============================================================================
constexpr std::uint32_t kRvaObjColTieBreakRng          = 0x012DF4E9U; // Return RVA of MtRandom::nrand() in 0x1412DEF10 (#236/#237)
constexpr std::uint32_t kRvaActionCtrlGetCurrentAction = 0x0026A420U; // cActionBase* (cActionController*)
constexpr std::uint32_t kRvaPlMotionInputGetKey        = 0x00268290U; // bool (PlMotionInput*, uint32_t bit)
constexpr std::uint32_t kRvaEm013GetPhaseThreshold     = 0x004A81F0U; // float (uEm013*)
constexpr std::uint32_t kRvaModelGetJoint              = 0x005A3650U; // cJoint* (uModel*, uint32_t jntId)
constexpr std::uint32_t kRvaIsCommandAllowedA          = 0x01230000U; // bool (cPlayerCommandController*, int cmdId)
constexpr std::uint32_t kRvaPlayerHasSkillParam        = 0x019221F0U; // bool (uPlayer*, uint32_t skillId, uint32_t lv)
constexpr std::uint32_t kRvaGetMainPlayer              = 0x01B42010U; // uPlayer* (sPlayer*)
constexpr std::uint32_t kRvaAiEmGetParent              = 0x01BAD520U; // uEnemy* (uAiEm*)
constexpr std::uint32_t kRvaPlayerGetMotionInput2      = 0x01F620B0U; // PlMotionInput* (uPlayer*)
constexpr std::uint32_t kRvaUnitGenericMove            = 0x02228F50U; // void cUnit::genericMove(cUnit*)
constexpr std::uint32_t kRvaUnitGenericSetup           = 0x022290B0U; // void cUnit::genericSetup(cUnit*) (MoveLine Queue 1/2)
constexpr std::uint32_t kRvaUnitOnKill                 = 0x0221B8E0U; // void sUnit::onUnitKill(sUnit*, cUnit*) (MoveLine Queue 3 0x10->0x20)
constexpr std::uint32_t kRvaMtArrayRemovePtr           = 0x005A32C0U; // void MtArray<void*>::remove(arr*, void*) (MoveLine Queue 3 lateArr)
constexpr std::uint32_t kRvaMtArrayGrowPtr             = 0x00249B70U; // void MtArray<void*>::reserve(arr*, u32) (MoveLine deferred re-append)
constexpr std::uint32_t kRvaMainExecuteJob             = 0x0225E840U; // void sMain::executeJob(sMain*, u32, JobItem*, u32, uintptr_t)
constexpr std::uint32_t kRvaWwiseUpdateThreadWake      = 0x026525D0U; // void cWwiseUpdateThread::wake(cWwiseUpdateThread*)

// Verified 12-byte prologues of the 4 `sUnit::moveLine` queue-drain helpers + `cWwiseUpdateThread::wake` (text_1523.bin)
inline constexpr std::uint8_t kUnitGenericSetupProto[12] = {
    0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0x05, 0x0B, 0xA8, 0xEF
};
inline constexpr std::uint8_t kUnitOnKillProto[12] = {
    0x48, 0x85, 0xD2, 0x0F, 0x84, 0x2D, 0x01, 0x00, 0x00, 0x56, 0x41, 0x56
};
inline constexpr std::uint8_t kMtArrayRemovePtrProto[12] = {
    0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x44, 0x8B
};
inline constexpr std::uint8_t kMtArrayGrowPtrProto[12] = {
    0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89
};
inline constexpr std::uint8_t kWwiseUpdateThreadWakeProto[12] = {
    0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B
};

// Verified `.rdata` float constants & shortcut action-ID tables
constexpr std::uint32_t kRvaConstDegToRad              = 0x02F0FF30U; // float 0.017453292f (PI/180)
constexpr std::uint32_t kRvaConstInv255                = 0x02F16200U; // float 1.0f / 255.0f
constexpr std::uint32_t kRvaConstFloat100              = 0x02F16EC4U; // float 100.0f
constexpr std::uint32_t kRvaMonsterClassTable          = 0x03255990U; // uint32_t[120] (1=Large, 2=Elder, 0=Small; 0x14139FD10)
constexpr std::uint32_t kMonsterClassTableCount        = 120U;
constexpr std::uint32_t kRvaKbmShortcutF1F4Table       = 0x02FAB018U; // uint32_t[4] = {46,47,48,49}
constexpr std::uint32_t kRvaKbmShortcut18TrigTable     = 0x02F78C28U; // uint32_t[8] = {50..57}
constexpr std::uint32_t kRvaKbmShortcut18RepTable      = 0x02F78C48U; // uint32_t[8] = {50..57}

// ============================================================================
//  3. Verified Global Singleton Pointer RVAs (`*(uintptr_t*)(exeBase + RVA)`)
// ============================================================================
constexpr std::uint32_t kRvaMainMtActiveFlag           = 0x051C4108U; // uint8_t g_sMainMtActive (checked @ 0x14221B068/158)
constexpr std::uint32_t kRvaSMhMainPtr                 = 0x051C4148U; // sMhMain*
constexpr std::uint32_t kRvaSMhRenderPtr               = 0x051C4480U; // sMhRender*
constexpr std::uint32_t kRvaSMhPadPtr                  = 0x051C4558U; // sMhPad*
constexpr std::uint32_t kRvaSMhGuiPtr                  = 0x051C4640U; // sMhGUI::Instance
constexpr std::uint32_t kRvaSNetworkPtr                = 0x051C46B8U; // sNetwork* (verified @ 0x141B02733, 0x141B0296E)
constexpr std::uint32_t kRvaSWwiseListenerPtr          = 0x051CA0A0U; // sWwiseDriver* (+0x38 cWwiseUpdateThread, +0x300..+0x308 listener pos)
constexpr std::uint32_t kRvaSWwiseDriverPtr            = 0x051CA0A0U; // sWwiseDriver* (same singleton as kRvaSWwiseListenerPtr)
constexpr std::uint32_t kRvaSWwiseManagerPtr           = 0x051C5938U; // sWwiseManager* (+0x70 CullingInfo, +0xF8 GameObjectInfo, +0x2F0 mPendingStopList)
constexpr std::uint32_t kRvaWwiseQueue1                = 0x04BF0CB0U; // Static Queue1 ring buffer object (`lea rcx, [rip+...]` @ 0x14248DC8C)
constexpr std::uint32_t kRvaSMhUnitPtr                 = 0x051238C8U; // sMhUnit*
constexpr std::uint32_t kRvaSMousePtr                  = 0x051C5370U; // sMouse*
constexpr std::uint32_t kRvaSMhKeyboardPtr             = 0x051C53B0U; // sMhKeyboard* (sKeyboard*)
constexpr std::uint32_t kRvaSMhMousePtr                = 0x051C53F0U; // sMhMouse*
constexpr std::uint32_t kRvaSPlayerPtr                 = 0x0500ECA0U; // sPlayer* (getMainPlayer / +0xAE48)
constexpr std::uint32_t kRvaSPlayerLegacyPtr           = 0x0500CDA0U; // sPlayer alt (+0x80 -> uPlayer*)
constexpr std::uint32_t kRvaSEnemyPtr                  = 0x0500CF40U; // sEnemy* (+0x38 -> uAiEm*[128])
constexpr std::uint32_t kRvaSQuestPtr                  = 0x0500ED30U; // sQuest*
constexpr std::uint32_t kRvaSMhAreaPtr                 = 0x051C42B8U; // sMhArea*
constexpr std::uint32_t kRvaSTimePtr                   = 0x05013830U; // sTime*
constexpr std::uint32_t kRvaSUserDataPtr               = 0x05013950U; // sUserData::Instance
constexpr std::uint32_t kRvaIsD3D12Flag                = 0x051CC080U; // uint8_t sRender::IsD3D12 (0x1424E9630)

// Static 3-dword-stride `.rdata` drawPass/subKey table read by sub_142585410 @ 0x142585410:
//   drawPass = table[idx] & 0x1F, subKey = table[idx + 1] & 0x07FFFFFF
//   sortKey  = (drawPass << 27) | subKey (verified @ 0x1423C9A6B..0x1423C9AA8)
// Indices 0x60 / 0x9F / 0xC3 are 100% unique to nPrim_post1 @ 0x14268E770; 0x15 is sPrimitive_postMove @ 0x1424F0357.
constexpr std::uint32_t kRvaDrawPassKeyTable           = 0x0354CB70U; // uint32_t[] in .rdata
constexpr std::uint32_t kDrawPassIdxPrimPostMove       = 0x0015U;     // 7 * 3
constexpr std::uint32_t kDrawPassIdxNPrimUpdate        = 0x0060U;     // 32 * 3 (FENCE_ZPREPASS_START)
constexpr std::uint32_t kDrawPassIdxNPrimReflPass      = 0x009FU;     // 53 * 3 (CSUpdateParticle_ReflectionPass)
constexpr std::uint32_t kDrawPassIdxNPrimLightPass     = 0x00C3U;     // 65 * 3 (CSUpdateParticle_LightingPass)
constexpr std::uint32_t kDrawPassTableMinDwords        = 0x00C5U;     // highest accessed dword = 0xC3 + 1 = 0xC4

// ============================================================================
//  4. `sMhMain` & `sMhRender` Timing / Threading / VSync Offsets
// ============================================================================
constexpr std::size_t kOffMainWallMs                   = 0x0038U; // uint64_t
constexpr std::size_t kOffMainGameMs                   = 0x0040U; // uint64_t
constexpr std::size_t kOffMainStartQpcTick             = 0x0048U; // int64_t mStartQpcTick (sole reader @ sMain::updateTiming 0x14225FC07)
constexpr std::size_t kOffMainWallFrame                = 0x0050U; // uint32_t
constexpr std::size_t kOffMainTargetFps                = 0x0058U; // float (60.0f)
constexpr std::size_t kOffMainFpsLimit                 = 0x005CU; // float (Turbo = 1e6f, never 0.0f)
constexpr std::size_t kOffMainFixedFrameRate           = 0x0060U; // uint8_t (MUST be 0 for Turbo)
constexpr std::size_t kOffMainAvgFps                   = 0x0064U; // float (live QPC avg FPS -> locked 60.0f)
constexpr std::size_t kOffMainInstFps                  = 0x0068U; // float (live QPC inst FPS -> locked 60.0f)
constexpr std::size_t kOffMainStepCount                = 0x0088U; // int32_t
constexpr std::size_t kOffMainSkip                     = 0x008CU; // uint8_t (mSkip)
constexpr std::size_t kOffMainPause                    = 0x008DU; // uint8_t (mPause)
constexpr std::size_t kOffMainPauseNextFrame           = 0x008EU; // uint8_t (mPauseNextFrame)
constexpr std::size_t kOffMainPausedIdleFrame          = 0x008FU; // uint8_t (0 = active sim tick, 1 = idle)
constexpr std::size_t kOffMainThreadsCreated           = 0x0090U; // uint8_t (1 once job worker pool created)
constexpr std::size_t kOffMainDeltaTime                = 0x0094U; // float (1.0f @ 60Hz)
constexpr std::size_t kOffMainDeltaSec                 = 0x00A0U; // float (1/60.0f @ 60Hz)
constexpr std::size_t kOffMainGlobalSpeed              = 0x00A4U; // float (1.0f)
constexpr std::size_t kOffMainDeltaAccum               = 0x00A8U; // float (delta remainder -> locked 0.0f)
constexpr std::size_t kOffMainQueuedJobCount           = 0x00B0U; // uint32_t internal job queue count (sUnit::moveLine Q1 @ 0x14221AE39)
constexpr std::size_t kOffMainThreadNum                = 0x00CCU; // uint32_t (active thread count)
constexpr std::size_t kOffMainRequestThreadNum         = 0x00D0U; // uint32_t (TAS = 1 -> single-threaded)
constexpr std::size_t kOffMainQueuedJobBase            = 0x00F0U; // UnitJobItem[0x4F40] internal queue (0x14221AE43)
constexpr std::uint32_t kMainQueuedJobCap              = 0x4F40U; // (0x9E8F0 - 0xF0) / 0x20 = 20288 slots
// sMain worker slot table (`sMain + 0x9E8F0 + i*0x48`, i=0..31, zeroed in sMain::ctor @ 0x14225C561;
// workers i=1..(mThreadNum-1) populated in sMain::executeJob @ 0x14225E8B4..0x14225E940 & worker proc @ 0x14225F2B0):
//   +0x9E8F8 + i*0x48 : Win32 HANDLE hThread from CreateThread (0x1421F5BE0) — small handle (< 0x10000), NOT a user ptr!
//   +0x9E900 + i*0x48 : uint32_t threadId (GetCurrentThreadId(), written before SetEvent @ 0x14225F2C3)
//   +0x9E908 + i*0x48 : HANDLE* eventBox (16B-aligned heap ptr holding CreateEventW handle, 0x14225E902)
//   +0x9E928 + i*0x48 : uint32_t workerIdx (== i, 0x14225E8BF)
//   +0x9E92C + i*0x48 : uint32_t activeFlag (== 1, 0x14225E91E)
//   +0x9E930 + i*0x48 : uint8_t  shutdownFlag (== 0 while running, checked @ 0x14225F2F8)
constexpr std::size_t kOffMainWorkerSlotBase           = 0x9E8F8U; // HANDLE hThread (i=1..31, stride 0x48, first @ +0x9E940)
constexpr std::size_t kOffMainWorkerThreadIdOff        = 0x9E900U; // uint32_t threadId (first @ +0x9E948)
constexpr std::size_t kOffMainWorkerEventBoxOff        = 0x9E908U; // HANDLE* eventBox (first @ +0x9E950)
constexpr std::size_t kOffMainWorkerIndexOff           = 0x9E928U; // uint32_t workerIdx == i (first @ +0x9E970)
constexpr std::size_t kOffMainWorkerActiveOff          = 0x9E92CU; // uint32_t activeFlag == 1 (first @ +0x9E974)
constexpr std::size_t kOffMainWorkerShutdownOff        = 0x9E930U; // uint8_t  shutdownFlag == 0 (first @ +0x9E978)
constexpr std::size_t kMainWorkerSlotStride            = 0x0048U;
constexpr std::uint32_t kMainWorkerSlotMax             = 31U;
constexpr std::size_t kOffMhMainUnit                   = 0xAF8D0U; // sMhUnit*
constexpr std::size_t kOffMainQpcFreq                  = 0xAF670U; // int64_t mQpcFreq (written @ 0x14225FB60, read @ 0x14225FBF2)
constexpr std::size_t kOffMhMainCamera                 = 0xAF8D8U; // sMhCamera*
constexpr std::size_t kOffMhMainCollision              = 0xAF8E8U; // sMhCollision*
constexpr std::size_t kOffMhMainEventDemo              = 0xAF940U; // sEventDemo* (sizeof = 0x6B0, #137)

// sMhCollision & embedded sCollision::Collider parallel-dispatch flags (`cpuopt` `parallel_contacts = on` guard):
// Verified @ sMhMain::move 0x141AF3BAC -> sMhCollision::move 0x1422D1440 -> sCollision::Collider::move 0x14248A2B0.
// `cpuopt.dll` hooks sMhMain::move @ 0x141AF2B60 and writes `+0x8525 = 1` every frame before sMhMain::move;
// zeroing +0x8524..+0x8526 in Hook #0 (0x141AF2B74) beats cpuopt every active TAS tick with 0 new hooks.
constexpr std::uint32_t kRvaMhCollisionVft                = 0x033F8330U; // sMhCollision::vft (sMhCollision::ctor @ 0x141AC5584)
constexpr std::uint32_t kRvaMhCollisionCtorVftLea         = 0x01AC5584U; // 48 8D 05 A5 2D 93 01 48 89 03 (lea rax,[rip+...]; mov [rbx],rax)
inline constexpr std::uint8_t kMhCollisionCtorVftLeaBytes[10] = {
    0x48, 0x8D, 0x05, 0xA5, 0x2D, 0x93, 0x01, 0x48, 0x89, 0x03
};
constexpr std::size_t   kOffMhCollColliderSetupParallel   = 0x08524U;    // uint8_t (Collider + 0x3C)
constexpr std::size_t   kOffMhCollColliderContactParallel = 0x08525U;    // uint8_t (Collider + 0x3D; written by cpuopt)
constexpr std::size_t   kOffMhCollColliderPhase3Parallel  = 0x08526U;    // uint8_t (Collider + 0x3E)
constexpr std::size_t   kOffMhCollColliderEnabledFlag     = 0x08528U;    // uint8_t (Collider + 0x40; sanity <= 1)

// sEventDemo opening quest cutscene / mini-demo skip state (0x141A83D90, #137/#138)
constexpr std::size_t kOffEventDemoObj                 = 0x0038U; // uintptr_t != 0 (Path A active object)
constexpr std::size_t kOffEventDemoState               = 0x0058U; // uint32_t == 5 (Path A playing)
constexpr std::size_t kOffEventDemoSkipReq             = 0x0090U; // uint8_t == 0 (Path A unskipped)
constexpr std::size_t kOffEventDemoLocked              = 0x04D3U; // uint8_t == 0 (Path A not locked/gallery)
constexpr std::size_t kOffEventDemoMiniState           = 0x049CU; // uint32_t == 2 (Path B mini-demo playing)
constexpr std::size_t kOffEventDemoMiniSkipReq         = 0x04A8U; // uint8_t == 0 (Path B unskipped)
constexpr std::size_t kOffEventDemoMiniObj             = 0x04B0U; // uintptr_t ([+0xC] & 0x0E) != 0 (Path B obj)

// sMhRender offsets (verified against sRender::beginFrame @ 0x142293280,
// sRender::dispatchRenderWorkers @ 0x14229CD20, 0x14229CEE0, 0x14229D000).
// NEVER mutate mParallelRendering (+0x93) or mQueryFrameCount (+0x1F4F8)!
constexpr std::size_t kOffRenderBusy                   = 0x00090U; // uint8_t  mRenderingBusy (guards +0x1F200 flip)
constexpr std::size_t kOffRenderParallel               = 0x00093U; // uint8_t  mParallelRendering (read-only!)
constexpr std::size_t kOffRenderDrawBufParity          = 0x1F200U; // uint32_t mDrawBufParity (0/1, flipped @ 0x142293305)
constexpr std::size_t kOffRenderDrawEntries            = 0x1F3B0U; // uintptr_t[2] DX11 per-parity DrawCmdEntry* arrays
constexpr std::size_t kOffRenderDrawEntryCount         = 0x1F3C0U; // uint32_t[2]  DX11 per-parity entry counts
constexpr std::size_t kOffRenderTotalDrawItems         = 0x1F3CCU; // uint32_t     snapshotted total draw items
constexpr std::size_t kOffRenderSwapInterval           = 0x1F51CU; // uint32_t     mSwapInterval (0=VSync OFF)
constexpr std::size_t kOffRenderDx12FlatEntries        = 0x7AF18U; // uintptr_t    DX12 flattened DrawCmdEntry* array
constexpr std::size_t kOffRenderDx12FlatCount          = 0x7AF28U; // uint32_t     DX12 flattened DrawCmdEntry count

// sUmbra worker-pool & worker-count offsets (verified @ 0x1426E318D..0x1426E327C init,
// 0x1426E5441 dispatch, 0x1426E3D54 cameraCull & 0x1426E4377 shadowCull)
constexpr std::size_t kOffUmbraWorkerSlots             = 0x30A358U; // sUmbra::JobThread*[4] (all 4 deref'd by dispatch!)
constexpr std::size_t kOffUmbraActiveThreads           = 0x30A418U; // uint32_t active worker count (1 under ST)
constexpr std::size_t kOffUmbraMaxThreads              = 0x30A41CU; // uint32_t allocated pool max (4 in vanilla)

// sMhUnit move-line & moveAfter offsets (verified @ 0x1422193B4, 0x14221ACE0, 0x14221B360, 0x14221B400, 0x14221C120)
constexpr std::size_t kOffUnitCs                       = 0x0008U; // CRITICAL_SECTION (acquired @ 0x14221B079)
constexpr std::size_t kOffUnitUseLock                  = 0x0030U; // uint8_t sMhUnit+0x30 CriticalSection lock enable (checked by sMhUnit::kill @ 0x1422193B4)
constexpr std::size_t kOffUnitMoveLineBase             = 0x0038U; // sMhUnit + 0x38 + lineIdx*0xF8
constexpr std::size_t kUnitMoveLineStride              = 0x00F8U;
constexpr std::size_t kOffUnitMoveLineHead             = 0x0080U; // cUnit* head (0x38 + 0x48)
constexpr std::size_t kOffUnitMoveLineTail             = 0x0088U; // cUnit* tail (0x38 + 0x50; @ 0x14221B0E5)
constexpr std::size_t kOffUnitMoveLineFlags            = 0x0098U; // uint32_t flags (0x38 + 0x60)
constexpr std::size_t kOffUnitMoveLineUnitCount        = 0x009AU; // uint16_t unit count (0x38 + 0x62)
constexpr std::size_t kOffUnitMoveLineSpeedScale       = 0x009CU; // float speed scale (0x38 + 0x64; mulss @ 0x14221AD8A)
constexpr std::size_t kOffUnitMoveLineDeltaTime        = 0x00A0U; // float line dt (0x38 + 0x68; written @ 0x14221ADA1)
constexpr std::size_t kOffUnitMoveLineDeltaSec         = 0x00A4U; // float line dt/fps (0x38 + 0x6C; written @ 0x14221ADB2)
constexpr std::size_t kOffUnitMoveLineMoveUs           = 0x00A8U; // uint32_t moveLine last QPC us (0x38 + 0x70)
constexpr std::size_t kOffUnitMoveLineAfterUs          = 0x00ACU; // uint32_t moveAfter last QPC us (0x38 + 0x74; cmp @ 0x14221B47E)
constexpr std::size_t kOffUnitMoveLineLateArr          = 0x00B0U; // MtArray<cUnit*> mLateMoveArray (@ 0x14221B100)
constexpr std::size_t kOffUnitMoveLineLateCount        = 0x00B8U; // uint32_t mLateMoveArray.count (0x38 + 0x80; @ 0x14221C181)
constexpr std::size_t kOffUnitMoveLineSerSetupArr      = 0x00D0U; // MtArray<cUnit*> mSetupSerialQueue (@ 0x14221AF5F)
constexpr std::size_t kOffUnitMoveLineSerSetupCnt      = 0x00D8U; // uint32_t serial invokeSetup queue count (@ 0x14221AEEF)
constexpr std::size_t kOffUnitMoveLineParSetupArr      = 0x00F0U; // MtArray<cUnit*> mAddQueue (@ 0x14221AEA1)
constexpr std::size_t kOffUnitMoveLineParSetupCnt      = 0x00F8U; // uint32_t parallel invokeSetup queue count (@ 0x14221ADE1)
constexpr std::size_t kOffUnitMoveLineKillArr          = 0x0110U; // MtArray<cUnit*> mKillQueue (@ 0x14221B02F)
constexpr std::size_t kOffUnitMoveLineKillCnt          = 0x0118U; // uint32_t pending kill/unlink/dtor queue count (@ 0x14221AFA6)
constexpr std::size_t kOffMtArrayCount                 = 0x0008U; // uint32_t MtArray<T>::mCount
constexpr std::size_t kOffMtArrayCap                   = 0x000CU; // uint32_t MtArray<T>::mCapacity
constexpr std::size_t kOffMtArrayData                  = 0x0018U; // T* MtArray<T>::mpData
constexpr std::size_t kOffUnitMoveLineCount            = 0x3E38U; // uint32_t active line count (<= 64)
constexpr std::size_t kOffUnitActiveMask               = 0x4A48U; // uint64_t mActiveMask (@ 0x14221AD83)
constexpr std::size_t kOffUnitParallelThresholdUs      = 0x4A58U; // uint32_t moveAfter MT threshold us (cmp @ 0x14221B47E)
constexpr std::size_t kOffUnitCachedMoveCnt            = 0x3DD870U; // int32_t[64] cached move job count (set -1 on unlink @ 0x14221B129)
constexpr std::size_t kOffUnitCachedMoveAfterCnt       = 0x3DDD70U; // int32_t[64] cached moveAfter job count (set -1 on unlink @ 0x14221B137)

// cUnit / MtDTI / MoveLine census, Line 15 split-pass purity & uWaterWave offsets
constexpr std::size_t   kOffUnitState                  = 0x000CU; // uint32_t cUnit::mState (1=dead,2=setup,8=active,0x10=kill1,0x20=kill2)
constexpr std::uint32_t kUnitStateDead                 = 0x0001U;
constexpr std::uint32_t kUnitStateSetup                = 0x0002U;
constexpr std::uint32_t kUnitStateActive               = 0x0008U;
constexpr std::uint32_t kUnitStateKill1                = 0x0010U;
constexpr std::uint32_t kUnitStateKill2                = 0x0020U;
constexpr std::size_t   kOffUnitLineIdx                = 0x0010U; // uint32_t cUnit::mLineIdx (0x7F = unlinked)
constexpr std::uint32_t kUnitLineIdxUnlinked           = 0x007FU;
constexpr std::size_t   kOffUnitFlags18                = 0x0018U; // uint8_t bit 1 (0x02) = registered in mLateMoveArray
constexpr std::size_t   kOffUnitPerfUsAccum            = 0x0028U; // uint32_t per-unit move us accum (cUnit::genericMove @ 0x142229020)
constexpr std::size_t   kOffUnitPerfCallCount          = 0x002CU; // uint32_t per-unit move call count (0x142229023)
constexpr std::size_t   kOffUnitNext                   = 0x0030U; // cUnit* intrusive linked-list next
constexpr std::size_t   kOffUnitPrev                   = 0x0038U; // cUnit* intrusive linked-list prev (@ 0x14221B0A6)
constexpr std::size_t   kOffUnitGroupMask              = 0x0040U; // uint64_t group bitmask tested against ~sUnit+0x4A48 (@ 0x14221AE1F)
constexpr std::size_t   kOffUnitDrawnPassMask          = 0x0054U; // uint32_t stamped by 0x1422290F0 (Patch P1 target)
constexpr std::size_t   kOffUnitCompListHead           = 0x0088U; // cUnit+0x70+0x18 component move-list head (checked @ 0x142227E36)
constexpr std::size_t   kOffCompMoveNext               = 0x0010U; // cpComponent* next in +0x88 move list (checked @ 0x142227E48)
constexpr std::size_t   kOffUnitVftGetDti              = 0x0020U; // vtable slot 4: MtDTI* getDti()
constexpr std::size_t   kOffUnitVftMove                = 0x0048U; // vtable slot 9: void move()
constexpr std::size_t   kOffDtiName                    = 0x0008U; // const char* MtDTI::mName (verified @ 0x14216ED99)
constexpr std::uint32_t kRvaWaterWaveVft               = 0x03523AD0U; // uWaterWave::vft (dynamic Hook #14 exclusion)
constexpr std::uint32_t kRvaGimmickModelVft            = 0x034543C8U; // uGimmickModel::vft (Line 15 split-pass whitelist)
constexpr std::uint32_t kRvaGimmickSpeedTreeVft        = 0x03454690U; // uGimmickSpeedTree::vft (Line 15 split-pass whitelist)
constexpr std::uint32_t kRvaIvyRopeVft                 = 0x03493160U; // uIvyRope::vft (Line 15 split-pass whitelist)
constexpr std::uint32_t kRvaBindBaseModelInstanceVft   = 0x0341F728U; // uBindBaseModelInstance::vft (Line 10/15 split-pass whitelist)
constexpr std::uint32_t kRvaBindBaseModelNoInstanceVft = 0x0341F920U; // uBindBaseModelNoInstance::vft (Line 10/15 split-pass whitelist)
constexpr std::uint32_t kRvaBindSpeedTreeVft           = 0x0341FAE8U; // uBindSpeedTree::vft (Line 10/15 split-pass whitelist)
constexpr std::uint32_t kRvaBindSpeedTreeNoInstanceVft = 0x0341FCE0U; // uBindSpeedTreeNoInstance::vft (Line 10/15 split-pass whitelist)
constexpr std::uint32_t kRvaMhEffectVft                = 0x03498318U; // uMhEffect::vft (opt-in Line 19/34 VFX split-pass whitelist)
constexpr std::uint32_t kRvaBindMhEffectVft            = 0x031EB888U; // uBindMhEffect::vft (opt-in Line 19/34 VFX split-pass whitelist)
constexpr std::uint32_t kRvaEpvVft                     = 0x03512F30U; // uEpv::vft (Line 34 spawner; strictly serial!)
constexpr std::uint32_t kRvaCompObjCollisionVft        = 0x03249C40U; // cpObjCollision::vft (allowed in +0x88 iff pure inactive)
constexpr std::uint32_t kRvaCompChainManagerVft        = 0x0323F9D0U; // cpChainManager::vft (allowed in +0x88 / +0x9D8 iff count==0)
constexpr std::uint32_t kRvaCompBindInstCtrlVft        = 0x0323F928U; // cpBindInstanceController::vft (allowed on uBind* iff idle)
constexpr std::uint32_t kRvaCompBindLightCtrlVft       = 0x03240488U; // cpBindConstraintLightController::vft (allowed on uBind* iff +0xD5==0)
constexpr std::uint32_t kRvaCompWwiseTimelineVft       = 0x0324C2F8U; // cpWwiseTimeline::vft (allowed on uGimmick* iff pure early-out)
constexpr std::uint32_t kRvaCompConstraintLightCtrlVft = 0x0323FFF0U; // cpConstraintLightController::vft (allowed on uGimmick* iff +0x90==0)
constexpr std::uint32_t kRvaAnimalInstMove             = 0x01FBD970U; // uAnimalInstance::move (vft[9] guard for +0x880)
constexpr std::uint32_t kRvaMhModelMove                = 0x01FBCCD0U; // uMhModel::move (vft[9] guard for +0x6A8)
constexpr std::uint32_t kRvaMhModelDefaultPreCbFn      = 0x01FBC7D4U; // uMhModel::ctor default preCb fn[0] (jmp [vft+0x220] -> ret on uGimmickModel)
constexpr std::uint32_t kRvaMhModelDefaultPostCbFn     = 0x01FBC7E0U; // uMhModel::ctor default postCb fn[0] (jmp [vft+0x228] -> 0x141CEFB50)
constexpr std::uint32_t kRvaMhModelDefaultTailCbFn     = 0x01FBC7ECU; // uMhModel::ctor default tailCb fn[0] (jmp [vft+0x230] -> ret on uGimmickModel)
constexpr std::size_t   kOffSpeedTreeColl              = 0x04B8U; // uGimmickSpeedTree -> cpObjCollision* (@ 0x141CF0AAA)
constexpr std::size_t   kOffBindModelDirtyFlag         = 0x0550U; // uint8_t uBindBaseModelInstance dirty/sync flag
constexpr std::size_t   kOffBindModelCtrl              = 0x0560U; // cpBindInstanceController* uBindBaseModelInstance direct ctrl
constexpr std::size_t   kOffBindSpeedTreeDirtyFlag     = 0x0570U; // uint8_t uBindSpeedTree dirty/sync flag
constexpr std::size_t   kOffBindSpeedTreeCtrl          = 0x0580U; // cpBindInstanceController* uBindSpeedTree direct ctrl
constexpr std::size_t   kOffMhModelCustomModeFlag      = 0x0561U; // uint8_t uMhModel custom-mode flag (@ 0x141FBCDE2)
constexpr std::size_t   kOffMhModelSecondaryCtrl       = 0x06B0U; // void* uMhModel secondary controller (@ 0x141FBCFD9)
constexpr std::size_t   kOffMhModelPreCbTarget         = 0x08F8U; // uintptr_t uMhModel pre-cb target (@ 0x141FBC62A)
constexpr std::size_t   kOffMhModelPreCbFn0            = 0x0900U; // uintptr_t uMhModel pre-cb fn[0] (@ 0x141FBC64D)
constexpr std::size_t   kOffMhModelPreCbCount          = 0x0920U; // uint64_t uMhModel pre-cb count (@ 0x141FBCE02)
constexpr std::size_t   kOffMhModelPostCbTarget        = 0x0928U; // uintptr_t uMhModel post-cb target (@ 0x141FBC631)
constexpr std::size_t   kOffMhModelPostCbFn0           = 0x0930U; // uintptr_t uMhModel post-cb fn[0] (@ 0x141FBC66A)
constexpr std::size_t   kOffMhModelPostCbCount         = 0x0950U; // uint64_t uMhModel post-cb count (@ 0x141FBCE39)
constexpr std::size_t   kOffMhModelTailCbTarget        = 0x0958U; // uintptr_t uMhModel tail-cb target (@ 0x141FBC638)
constexpr std::size_t   kOffMhModelTailCbFn0           = 0x0960U; // uintptr_t uMhModel tail-cb fn[0] (@ 0x141FBC687)
constexpr std::size_t   kOffMhModelTailCbCount         = 0x0980U; // uint64_t uMhModel +0x958+0x28 tail-cb count (@ 0x141FBC7AF)
constexpr std::size_t   kOffGimmickModelExtraCtrl      = 0x09B8U; // void* invoked by uGimmickModel::postCb (@ 0x141CEFB6B)
constexpr std::size_t   kOffGimmickModelChainMgr       = 0x09D8U; // cpChainManager* invoked by uGimmickModel::postCb (@ 0x141CEFB59)
constexpr std::size_t   kOffIvyRopeParentUnit          = 0x0568U; // cUnit* uIvyRope attached parent (@ 0x141F7FA7B)
constexpr std::size_t   kOffIvyRopeState               = 0x0600U; // uint32_t uIvyRope state (0=idle, 1=grab, 2=swing; @ 0x141F7FDE2)
constexpr std::size_t   kOffAnimalInstColl             = 0x0880U; // uAnimalInstance -> cpObjCollision*
constexpr std::size_t   kOffObjCollActiveFlag          = 0x005CU; // cpObjCollision+0x5C bit 0 = collision active
constexpr std::size_t   kOffObjCollHitBuf              = 0x0188U; // void* hit buffer freed @ 0x1412DD6D0
constexpr std::size_t   kOffObjCollHitSlotBase         = 0x0A40U; // uint32_t hit slot[32] state (stride 0x70, @ 0x1412DD592)
constexpr std::size_t   kOffObjCollHitSlotStride       = 0x0070U;
constexpr std::uint32_t kObjCollHitSlotCount           = 32U;
constexpr std::size_t   kOffObjCollCoolRefBase         = 0x5020U; // uintptr_t cooldown weak-ref[8] (stride 0x70, @ 0x1412DD675)
constexpr std::uint32_t kObjCollCoolSlotCount          = 8U;
constexpr std::size_t   kOffChainMgrCount              = 0x0348U; // uint64_t cpChainManager active count (@ 0x1411F7BFF)
constexpr std::size_t   kOffBindCtrlTrack0             = 0x01D8U; // uint64_t cpBindInstanceController track0
constexpr std::size_t   kOffBindCtrlListCount          = 0x01F0U; // uint32_t cpBindInstanceController active list count
constexpr std::size_t   kOffBindCtrlInitFlag           = 0x020DU; // uint8_t cpBindInstanceController active/init flag (@ 0x1411F6AEF)
constexpr std::size_t   kOffBindLightActiveFlag        = 0x00D5U; // uint8_t cpBindConstraintLightController active flag (@ 0x1411FF516)
constexpr std::size_t   kOffWwiseTimelineActiveFlag    = 0x005CU; // uint8_t cpWwiseTimeline bit 0 active (@ 0x14130AE6D)
constexpr std::size_t   kOffWwiseTimelineOwner         = 0x0068U; // cUnit* cpWwiseTimeline owner (@ 0x14130AE77)
constexpr std::size_t   kOffWwiseTimelineGroupCount    = 0x0080U; // uint32_t cpWwiseTimeline timeline group count (@ 0x14130AF41, 0x14130B74E)
constexpr std::size_t   kOffWwiseTimelineCullDist      = 0x0084U; // float cpWwiseTimeline cull radius (@ 0x14130AEDF)
constexpr std::size_t   kOffWwiseTimelineCulledFlag    = 0x008CU; // uint8_t cpWwiseTimeline already-culled flag (@ 0x14130AF15)
constexpr std::size_t   kOffWwiseTimelineInitFlag      = 0x00A0U; // uint8_t cpWwiseTimeline initialized flag (@ 0x14130AE56)
constexpr std::size_t   kOffWwiseListenerPos           = 0x0300U; // float[3] listener/cam pos on *(u64*)(exeBase+0x051CA0A0) (@ 0x14130AEB7..C7)
constexpr std::size_t   kOffModelWorldPos              = 0x0240U; // float[3] world position on uMhModel/cModel (@ 0x14130AE9F..AF)
constexpr std::size_t   kOffConstraintLightParamRes    = 0x0090U; // uintptr_t cpConstraintLightController mParamRes (@ 0x141200B69)
constexpr std::size_t   kOffMhEffectDecalActive        = 0x05E0U; // uint8_t uMhEffect decal-update active (@ 0x141FAF716 -> 0x141FAFA00)
constexpr std::size_t   kOffMhEffectDecalInited        = 0x05E2U; // uint8_t uMhEffect 1-shot decal scan done (@ 0x141FAF6EB -> 0x141FB0040)
constexpr std::size_t   kOffMhEffectWwiseContainer     = 0x05F8U; // cWwiseContainer* (shared by uMhEffect & uBindMhEffect, sizeof=0x6B0; @ 0x141FAF42C/8EA)
constexpr std::size_t   kOffMhEffectSeTriggerCount     = 0x0650U; // uint32_t MtArray<SeElement*> trigger count (@ 0x141FAF891)

// Wwise Queue1 ring buffer (`exeBase + 0x04BF0CB0`), `sWwiseDriver`, `sWwiseManager` & `cWwiseRequest` (#285/#286)
constexpr std::size_t   kOffWwiseQueue1WriteIdx        = 0x0028U; // uint32_t write_idx (@ 0x142650C84)
constexpr std::size_t   kOffWwiseQueue1ReadIdx         = 0x002CU; // uint32_t read_idx (@ 0x142650C9E, 0x142651709)
constexpr std::size_t   kOffWwiseQueue1Cap             = 0x0058U; // uint32_t cap (vanilla 0x400 = 1024; @ 0x142650C5A)
constexpr std::size_t   kOffWwiseReqOpcode             = 0x000CU; // uint32_t cWwiseRequest opcode 1..21 (@ 0x142650E72)
constexpr std::size_t   kOffWwiseDriverUpdateThread    = 0x0038U; // embedded cWwiseUpdateThread passed to wake @ 0x14248D7B6
constexpr std::size_t   kOffWwiseMgrCullingCount       = 0x0070U; // uint32_t sWwiseManager CullingInfo count
constexpr std::size_t   kOffWwiseMgrGameObjCount       = 0x00F8U; // uint32_t sWwiseManager GameObjectInfo count
constexpr std::size_t   kOffWwiseMgrPendingStopCnt     = 0x02F0U; // uint32_t sWwiseManager mPendingStopList count

// ============================================================================
//  5. Input Offsets (`sMhPad`, `sMhKeyboard`, `sMouse`, `sMhMouse`, `cmdCtrl`)
// ============================================================================
// sMhPad & cPad (sizeof(cPad) == 0xB8)
constexpr std::size_t kOffSMhPadStopVibReq0            = 0x01CAU; // uint8_t Pad[0].mStopVibReq (0x38+0*0x2D8+0x192)
constexpr std::size_t kOffSMhPadStopVibReq1            = 0x04A2U; // uint8_t Pad[1].mStopVibReq
constexpr std::size_t kOffSMhPadStopVibReq2            = 0x077AU; // uint8_t Pad[2].mStopVibReq
constexpr std::size_t kOffSMhPadStopVibReq3            = 0x0A52U; // uint8_t Pad[3].mStopVibReq
constexpr std::size_t kOffSMhPadPrevWallMs             = 0x0B98U; // uint64_t sPad::mPrevWallMs
constexpr std::size_t kOffSMhPadMerged                 = 0x0C28U; // master merged cPad
constexpr std::size_t kOffSMhPadGame                   = 0x0CE0U; // cPad[0] (gameplay)
constexpr std::size_t kOffSMhPadUi                     = 0x0D98U; // cPad[1] (UI / radial / item bar)
constexpr std::size_t kSizeOfCPad                      = 0x00B8U;
constexpr std::size_t kOffSMhPadLockMaskA              = 0x0E58U; // set 0xFFFFFFFF on unfocused wipe!
constexpr std::size_t kOffSMhPadLockMaskB              = 0x0E68U; // set 0xFFFFFFFF on unfocused wipe!
constexpr std::size_t kOffSMhPadGameLockA              = 0x0E78U; // legitimate game/cutscene lock A
constexpr std::size_t kOffSMhPadGameLockB              = 0x0E88U; // legitimate game/cutscene lock B
constexpr std::size_t kOffSMhPadActionSkipMask         = 0x1054U; // uint32_t remap-proof action 0x15 skip mask (#137)

constexpr std::size_t kOffCPadOn                       = 0x0008U; // uint32_t mOn
constexpr std::size_t kOffCPadTrig                     = 0x000CU; // uint32_t mTrg
constexpr std::size_t kOffCPadRel                      = 0x0010U; // uint32_t mRel
constexpr std::size_t kOffCPadRep                      = 0x0014U; // uint32_t mRep
constexpr std::size_t kOffCPadLx                       = 0x0018U; // float
constexpr std::size_t kOffCPadLy                       = 0x001CU; // float
constexpr std::size_t kOffCPadRx                       = 0x0020U; // float
constexpr std::size_t kOffCPadRy                       = 0x0024U; // float
constexpr std::size_t kOffCPadLMag                     = 0x0028U; // float
constexpr std::size_t kOffCPadRMag                     = 0x002CU; // float
constexpr std::size_t kOffCPadLt                       = 0x0030U; // float
constexpr std::size_t kOffCPadRt                       = 0x0034U; // float
constexpr std::size_t kOffCPadHoldSec                  = 0x0038U; // float[32]

// sMhKeyboard — F1..F4 (IDs 46..49) & 1..8 (IDs 50..57) contiguous in dword[1] bits 14..25
constexpr std::size_t   kOffKbActionOnBase             = 0x13E0U; // uint32_t[4]
constexpr std::size_t   kOffKbActionTrigBase           = 0x13F0U; // uint32_t[4]
constexpr std::size_t   kOffKbActionRelBase            = 0x1400U; // uint32_t[4]
constexpr std::size_t   kOffKbActionRepBase            = 0x1410U; // uint32_t[4]
constexpr std::size_t   kKbmHotbarWordOffset           = 0x0004U; // dword[1]
constexpr std::size_t   kOffKbHotbarOn                 = kOffKbActionOnBase   + kKbmHotbarWordOffset; // 0x13E4
constexpr std::size_t   kOffKbHotbarTrig               = kOffKbActionTrigBase + kKbmHotbarWordOffset; // 0x13F4
constexpr std::size_t   kOffKbHotbarRel                = kOffKbActionRelBase  + kKbmHotbarWordOffset; // 0x1404
constexpr std::size_t   kOffKbHotbarRep                = kOffKbActionRepBase  + kKbmHotbarWordOffset; // 0x1414
constexpr std::size_t   kOffKbActionHoldBase           = 0x1420U; // float[102]
constexpr std::uint32_t kKbActionHoldCount             = 102U;
constexpr std::size_t   kOffKbHotbarHoldSec            = 0x14D8U; // float[12] (IDs 46..57: 0x1420 + 46*4)
constexpr std::uint32_t kKbmHotbarActionIdFirst        = 46U;
constexpr std::uint32_t kKbmHotbarCount                = 12U;
constexpr std::uint32_t kKbmHotbarBitShift             = 14U;
constexpr std::uint16_t kKbmHotbarMask12               = 0x0FFFU;
constexpr std::uint32_t kKbmHotbarShiftedMask          = 0x03FFC000U; // 0x0FFF << 14

constexpr std::size_t   kOffKbUiOn                     = 0x26C8U; // uint64_t
constexpr std::size_t   kOffKbUiTrig                   = 0x26D0U; // uint64_t
constexpr std::size_t   kOffKbUiRel                    = 0x26D8U; // uint64_t
constexpr std::size_t   kOffKbUiRep                    = 0x26E0U; // uint64_t
constexpr std::size_t   kOffKbCamYaw                   = 0x27B0U; // float
constexpr std::size_t   kOffKbCamPitch                 = 0x27B4U; // float
constexpr std::size_t   kOffKbActiveDeviceFlag         = 0x2C20U; // uint8_t (0=pad, 1=kbm)
constexpr std::size_t   kOffKbSuppressMask             = 0x2C24U; // uint32_t (bit 0 suppresses live KBM for 1F)

// sMouse & sMhMouse
constexpr std::size_t kOffSMouseDiscardDelta           = 0x00E0U; // uint8_t
constexpr std::size_t kOffSMhMouseRawBtn0              = 0x004CU; // uint32_t raw mouse btn 0 (0x140489892, #144)
constexpr std::size_t kOffSMhMouseRawBtn1              = 0x0050U; // uint32_t raw mouse btn 1
constexpr std::size_t kOffSMhMouseRawBtn2              = 0x0054U; // uint32_t raw mouse btn 2
constexpr std::size_t kOffSMhMouseRawBtn3              = 0x0058U; // uint32_t raw mouse btn 3
constexpr std::size_t kOffSMhMouseUiPos                = 0x00E8U; // int32_t[2] UI cursor pos
constexpr std::size_t kOffSMhMouseDeltaX               = 0x00FCU; // int32_t
constexpr std::size_t kOffSMhMouseDeltaY               = 0x0100U; // int32_t
constexpr std::size_t kOffSMhMouseUiWheel              = 0x0104U; // int32_t
constexpr std::size_t kOffSMhMouseUiBtnOn              = 0x0108U; // uint32_t
constexpr std::size_t kOffSMhMouseUiBtnTrig            = 0x0110U; // uint32_t
constexpr std::size_t kOffSMhMouseUiBtnRel             = 0x0114U; // uint32_t
constexpr std::size_t kOffSMhMouseUiBtnRep             = 0x0118U; // uint32_t
constexpr std::size_t kOffSMhMousePlPos                = 0x0160U; // int32_t[2] PL cursor pos
constexpr std::size_t kOffSMhMouseDelta2X              = 0x0174U; // int32_t
constexpr std::size_t kOffSMhMouseDelta2Y              = 0x0178U; // int32_t
constexpr std::size_t kOffSMhMouseWheel                = 0x017CU; // int32_t (PL wheel)
constexpr std::size_t kOffSMhMouseBtnOn                = 0x0180U; // uint32_t (PL on)
constexpr std::size_t kOffSMhMouseBtnTrig              = 0x0188U; // uint32_t (PL trg)
constexpr std::size_t kOffSMhMouseBtnRel               = 0x018CU; // uint32_t (PL rel)
constexpr std::size_t kOffSMhMouseBtnRep               = 0x0194U; // uint32_t (PL rep)
constexpr std::size_t kOffSMhMouseUiPrevPos            = 0x01D8U; // int32_t[2] UI prev cursor pos
constexpr std::size_t kOffSMhMousePlPrevPos            = 0x01E0U; // int32_t[2] PL prev cursor pos
constexpr std::size_t kOffSMhMouseAccumX               = 0x1550U; // int32_t
constexpr std::size_t kOffSMhMouseAccumY               = 0x1554U; // int32_t

// sMhGUI active input device mode (`0x141AE0300` writer, `uGUIHudItemRingShortcut` 13x reader)
// & native loading screen chain (`0x141ADEC0D..0x141ADEC27`, `0x14107DA06`, #176 Bug A)
constexpr std::size_t kOffMhGuiListCount               = 0x00268U; // uint32_t GUI slot count (must be > 4)
constexpr std::size_t kOffMhGuiListArray               = 0x00278U; // uintptr_t* GUI slot pointer array
constexpr std::size_t kOffMhGuiLoadingSlotOff          = 0x00020U; // guiArr[4] -> uGUINowLoading*
constexpr std::size_t kOffGuiDispState                 = 0x01D04U; // uint32_t (0=Idle/Hidden, 1..3=Loading/Busy)
constexpr std::size_t kOffMhGuiOverlayBlock            = 0x146CAU; // uint8_t (0 = overlay/chat not blocking CG skip, #137)
constexpr std::size_t kOffMhGuiInputMode               = 0x15D74U; // uint32_t (0=Gamepad, 1=Mouse, 2=Keyboard)
constexpr std::size_t kOffMhGuiButtonMode              = 0x15D78U; // uint32_t button-prompt mirror (0/1/2)

// cPlayerCommandController & cHumanController
constexpr std::size_t   kOffCmdCtrlButtons             = 0x0018U; // uint64_t (46 bits)
constexpr std::uint64_t kCmdCtrlButtonsMask            = 0x00003FFFFFFFFFFFULL;
constexpr std::size_t   kOffCmdCtrlStickLX             = 0x0020U; // float
constexpr std::size_t   kOffCmdCtrlStickLY             = 0x0024U; // float
constexpr std::size_t   kOffCmdCtrlStickRX             = 0x0028U; // float
constexpr std::size_t   kOffCmdCtrlStickRY             = 0x002CU; // float
constexpr std::size_t   kOffCmdCtrlOwner               = 0x0030U; // uPlayer*
constexpr std::size_t   kOffCmdCtrlResetRel            = 0x09E8U; // uint8_t

constexpr std::size_t   kOffPlPadCtrl                  = 0x12608U; // wrapper (+0x1410 = cHumanController)
constexpr std::size_t   kOffHmCtrlSub                  = 0x01410U;
// cHumanController monster-proximity camera offset cache (ctor 0x141292510, update 0x1412A0530, #228/#229)
constexpr std::size_t   kOffHmCtrlProxViewVft          = 0x2620U; // uintptr_t cViewParam::vft 0x142F13A28 (DO NOT WRITE)
constexpr std::size_t   kOffHmCtrlProxOffX             = 0x2630U; // float (init 0.0f on F0 reset)
constexpr std::size_t   kOffHmCtrlProxOffY             = 0x2634U; // float
constexpr std::size_t   kOffHmCtrlProxOffZ             = 0x2638U; // float
constexpr std::size_t   kOffHmCtrlProxOffPad           = 0x263CU; // uint32_t (0)
constexpr std::size_t   kOffHmCtrlProxOffDist          = 0x2640U; // float
constexpr std::size_t   kOffHmCtrlProxState            = 0x2650U; // uint32_t (0=idle, 1=active, 2=fade-out)
// cHumanController side-wall camera auto-framing probe & cAverageBuffer rings (ctor 0x141292510, #124)
constexpr std::size_t   kOffHmCtrlWallRingL            = 0x2764U; // float[200] left probe ring (init 1.0f)
constexpr std::size_t   kOffHmCtrlWallRingLIdx         = 0x2A84U; // uint32_t left write index (init 0U)
constexpr std::size_t   kOffHmCtrlWallRingR            = 0x2A88U; // float[200] right probe ring (init 1.0f)
constexpr std::size_t   kOffHmCtrlWallRingRIdx         = 0x2DA8U; // uint32_t right write index (init 0U)
constexpr std::uint32_t kHmCtrlWallRingCount           = 200U;
constexpr std::size_t   kOffHmCtrlAvgLPtr              = 0x2DB0U; // uintptr_t self-ptr == hmCtrl+0x2764 (DO NOT WRITE)
constexpr std::size_t   kOffHmCtrlAvgLCount            = 0x2DB8U; // uint32_t (init 1U)
constexpr std::size_t   kOffHmCtrlAvgLWindow           = 0x2DBCU; // float (init 6.0f)
constexpr std::size_t   kOffHmCtrlAvgLVft              = 0x2DC0U; // uintptr_t vtable 0x142F14D30 (DO NOT WRITE)
constexpr std::size_t   kOffHmCtrlAvgLCur              = 0x2DC8U; // float (init 1.0f)
constexpr std::size_t   kOffHmCtrlAvgLTarget           = 0x2DCCU; // float (init 1.0f)
constexpr std::size_t   kOffHmCtrlAvgLWeight           = 0x2DD0U; // float (init 2.0f)
constexpr std::size_t   kOffHmCtrlAvgRPtr              = 0x2DD8U; // uintptr_t self-ptr == hmCtrl+0x2A88 (DO NOT WRITE)
constexpr std::size_t   kOffHmCtrlAvgRCount            = 0x2DE0U; // uint32_t (init 1U)
constexpr std::size_t   kOffHmCtrlAvgRWindow           = 0x2DE4U; // float (init 6.0f)
constexpr std::size_t   kOffHmCtrlAvgRVft              = 0x2DE8U; // uintptr_t vtable 0x142F14D30 (DO NOT WRITE)
constexpr std::size_t   kOffHmCtrlAvgRCur              = 0x2DF0U; // float (init 1.0f)
constexpr std::size_t   kOffHmCtrlAvgRTarget           = 0x2DF4U; // float (init 1.0f)
constexpr std::size_t   kOffHmCtrlAvgRWeight           = 0x2DF8U; // float (init 2.0f)
constexpr std::size_t   kOffHmCtrlWallProbeCounter     = 0x2E00U; // uint32_t probe frame counter (init 0U)
constexpr std::size_t   kOffHmCtrlWallProbeSideToggle  = 0x2E04U; // uint16_t L/R toggle + pad byte (init 0U)
constexpr std::size_t   kOffHmCtrlMouseSmoothX         = 0x03198U; // float
constexpr std::size_t   kOffHmCtrlMouseSmoothY         = 0x0319CU; // float
constexpr std::size_t   kOffHmCtrlMouseDeltaY          = 0x031A0U; // float
constexpr std::size_t   kOffHmCtrlMouseDeltaX          = 0x031A4U; // float

// sCamera / uMhCamera
constexpr std::size_t kCameraViewportStride            = 0x01A0U;
constexpr std::size_t kOffVpCameraPtr                  = 0x0058U; // uMhCamera*
constexpr std::size_t kOffCamEyePos                    = 0x0150U; // float[4]
constexpr std::size_t kOffCamLookAtPos                 = 0x0170U; // float[4]
constexpr std::size_t kOffCamLookAt                    = kOffCamLookAtPos; // float[4] alias (#117)
constexpr std::size_t kOffCamForward                   = 0x0330U; // float[3] mForward (IIR smoothed)
constexpr std::size_t kOffCamSmoothTarget              = 0x03B0U; // float[3] mLookAtTarget (IIR smoothed)
// uMhCamera smooth/eye transition lerp & start anchors (ctor 0x141F9B850, 0x141FA5C80, 0x141FA2D44, #228/#229)
constexpr std::size_t kOffCamStartSmooth               = 0x0440U; // float[3] + u32 pad (+0x44C), init 0.0f
constexpr std::size_t kOffCamStartSmoothPad            = 0x044CU; // uint32_t (init 0)
constexpr std::size_t kOffCamSmoothLerpVft             = 0x0450U; // uintptr_t cEaseValue::vft (DO NOT WRITE)
constexpr std::size_t kOffCamSmoothLerpFn              = 0x0458U; // uintptr_t easing fn ptr (DO NOT WRITE)
constexpr std::size_t kOffCamSmoothLerpCur             = 0x0460U; // float mCurrent (finished = 1.0f)
constexpr std::size_t kOffCamSmoothLerpStart           = 0x0464U; // float mStart (0.0f)
constexpr std::size_t kOffCamSmoothLerpTarget          = 0x0468U; // float mTarget (1.0f)
constexpr std::size_t kOffCamSmoothLerpElapsed         = 0x046CU; // float mElapsed (0.0f)
constexpr std::size_t kOffCamSmoothLerpDur             = 0x0470U; // float mDuration (0.0f)
constexpr std::size_t kOffCamSmoothLerpDoneEdge        = 0x0474U; // uint8_t mFinishedEdge (0)
constexpr std::size_t kOffCamStartEye                  = 0x0480U; // float[3] + u32 pad (+0x48C), init 0.0f
constexpr std::size_t kOffCamStartEyePad               = 0x048CU; // uint32_t (init 0)
constexpr std::size_t kOffCamEyeLerpVft                = 0x0490U; // uintptr_t cEaseValue::vft (DO NOT WRITE)
constexpr std::size_t kOffCamEyeLerpFn                 = 0x0498U; // uintptr_t easing fn ptr (DO NOT WRITE)
constexpr std::size_t kOffCamEyeLerpCur                = 0x04A0U; // float mCurrent (finished = 1.0f)
constexpr std::size_t kOffCamEyeLerpStart              = 0x04A4U; // float mStart (0.0f)
constexpr std::size_t kOffCamEyeLerpTarget             = 0x04A8U; // float mTarget (1.0f)
constexpr std::size_t kOffCamEyeLerpElapsed            = 0x04ACU; // float mElapsed (0.0f)
constexpr std::size_t kOffCamEyeLerpDur                = 0x04B0U; // float mDuration (0.0f)
constexpr std::size_t kOffCamEyeLerpDoneEdge           = 0x04B4U; // uint8_t mFinishedEdge (0)
// uMhCamera world & monster-proximity offsets (ctor 0x141F9BF12..0x141F9C087, #228/#229)
constexpr std::size_t kOffCamWorldOffA                 = 0x0540U; // float[3] + u32 pad (+0x54C), init 0.0f
constexpr std::size_t kOffCamWorldOffAPad              = 0x054CU; // uint32_t (init 0)
constexpr std::size_t kOffCamWorldOffB                 = 0x0560U; // float[3] + u32 pad (+0x56C), init 0.0f
constexpr std::size_t kOffCamWorldOffBPad              = 0x056CU; // uint32_t (init 0)
constexpr std::size_t kOffCamProxViewVft               = 0x07A0U; // uintptr_t cViewParam::vft (DO NOT WRITE)
constexpr std::size_t kOffCamProxOff                   = 0x07B0U; // float[3] (+0x7B0..+0x7B8), init 0.0f
constexpr std::size_t kOffCamProxOffPad                = 0x07BCU; // uint32_t (init 0)
constexpr std::size_t kOffCamProxOffDist               = 0x07C0U; // float (init 0.0f)
constexpr std::size_t kOffCamPitch                     = 0x0998U; // float
constexpr std::size_t kOffCamYaw                       = 0x099CU; // float
constexpr std::size_t kOffCamQuat                      = 0x09A0U; // float[4]
constexpr std::size_t kOffCamForcePitch                = 0x0A08U; // float
constexpr std::size_t kOffCamForceYaw                  = 0x0A0CU; // float
constexpr std::size_t kOffCamForceReq                  = 0x0A10U; // uint8_t (1 = native force sync)
constexpr std::size_t kOffCamInputPitch                = 0x0A78U; // float
constexpr std::size_t kOffCamInputYaw                  = 0x0A7CU; // float
constexpr std::size_t kOffCamPadInputFlag0             = 0x0A80U; // uint8_t (uMhCamera::ctor 0x141F9C328 -> 0, #214)
constexpr std::size_t kOffCamPadInputFlag1             = 0x0A81U; // uint8_t (ctor -> 0, #214)
constexpr std::size_t kOffCamPadPitch                  = 0x0A90U; // float
constexpr std::size_t kOffCamPadYaw                    = 0x0A94U; // float
constexpr std::size_t kOffCamPadSmoothPitch            = 0x0A98U; // float (ctor -> 0.0f, #214)
constexpr std::size_t kOffCamPadSmoothYaw              = 0x0A9CU; // float (ctor -> 0.0f, #214)
constexpr std::size_t kOffCamPadVelPitch               = 0x0AA0U; // float (ctor -> 0.0f, #214)
constexpr std::size_t kOffCamPadVelYaw                 = 0x0AA4U; // float (ctor -> 0.0f, #214)
constexpr std::size_t kOffCamAutoTerrainPitch          = 0x15E8U; // uint8_t
// uMhCamera lateral/shoulder-lead exponential IIR offset (ctor 0x141F9C5F0..0x141F9C62D, #180/#183)
constexpr std::size_t kOffCamShoulderOffset            = 0x0F74U; // float (init 0.0f)
constexpr std::size_t kOffCamShoulderTimer             = 0x0F90U; // float (init 0.0f)
constexpr std::size_t kOffCamShoulderWeight            = 0x0F94U; // float (init 0.5f = 0x3F000000 neutral)
// uMhCamera 50-frame dt smoothing ring buffer (ctor 0x141F9CF7D = 1/60.0f, #176 Bug B)
constexpr std::size_t   kOffCamDtRing                  = 0x12A8U; // float[50] (init 0x3C888889 = 1/60.0f)
constexpr std::uint32_t kCamDtRingCount                = 50U;
constexpr std::size_t   kOffCamDtRingIdx               = 0x1370U; // uint32_t write index (init 0U)
constexpr std::size_t   kOffCamDtSpikeFlag             = 0x1376U; // uint8_t spike flag (init 0U)
// uMhCamera auto-framing spring damper (ctor 0x141F9CC00..0x141F9CF75, #124)
constexpr std::size_t kOffCamSpringVft                 = 0x16E0U; // uintptr_t vtable/ptr (DO NOT WRITE)
constexpr std::size_t kOffCamSpringSnapFlag            = 0x16E8U; // uint8_t (init 1U)
constexpr std::size_t kOffCamSpringStiffness           = 0x16ECU; // float (init 5.0f)
constexpr std::size_t kOffCamSpringDamping             = 0x16F0U; // float (init 3.0f)
constexpr std::size_t kOffCamSpringCur                 = 0x1700U; // float[4] (init 0.0f)
constexpr std::size_t kOffCamSpringTarget              = 0x1710U; // float[4] (init 0.0f)
constexpr std::size_t kOffCamSpringPrevTarget          = 0x1720U; // float[4] (init 0.0f)
constexpr std::size_t kOffCamSpringAccum               = 0x1730U; // float[4] (init 0.0f)
constexpr std::size_t kOffCamSpringSkipFlag            = 0x1740U; // uint8_t (init 0U)
// uMhCamera quest-reset lerp snapshot countdown (ctor 0x141F9CD4B, 0x141FA5CF4, #228/#229)
constexpr std::size_t kOffCamResetLerpCountdown        = 0x17B0U; // int32_t (init 0)

// sUserData — Persistent Radial / F1..F4 Shortcut Page (verified via 0x141B8DBB0 & 0x14064F340)
constexpr std::size_t kOffUserDataSlotIdx              = 0x000A0U; // int32_t active save slot (0..2)
constexpr std::size_t kOffUserDataSaveArray            = 0x000A8U; // uintptr_t save slot array base
constexpr std::size_t kSaveSlotStride                  = 0x26CC00U; // bytes per save slot
constexpr std::size_t kOffSaveShortcutPage             = 0xF4938U; // uint32_t active radial/shortcut page (0..3)
constexpr std::size_t kOffSUserDataArenaShortcutPage   = 0x17CA8U; // uint32_t arena quest shortcut page copy (0..3)

// ============================================================================
//  6. Player, Greatsword (`uWp00`), and Fatalis (`uEm013`) Telemetry Offsets
// ============================================================================
constexpr std::uint32_t kQuestIdFatalis                = 66845U;
constexpr std::uint32_t kMonsterIdFatalis              = 0x65U;   // 101

// sQuest (`*(uintptr_t*)(exeBase + kRvaSQuestPtr)` @ 0x14500ED30) — Quest state, outcome & 60Hz timer (#203)
// Verified against 0x141B6A770 (enterQuest), 0x141B66EA0 (ExitQuest), 0x141B6F540/640 (Clear),
// 0x141B705B0/670 (Fail), 0x141B71570 (Abandon), 0x141B703D0 (ReturnFromQuest), 0x141B6FFB0 (online sync).
constexpr std::size_t kOffQuestState                   = 0x0038U; // uint32_t (1=Hub, 2=Active, 3=NetSync, 4=EndCountdown)
constexpr std::size_t kOffQuestId                      = 0x004CU; // uint32_t (e.g. 66845 = Fatalis)
constexpr std::size_t kOffQuestCategory                = 0x0054U; // uint32_t (0=None, 1=Accepted, 2=Active, 3=Clear, 5=Fail, 6=Abandon, 7=Return)
constexpr std::size_t kOffQuestEndResult               = 0x0058U; // uint32_t (0=None, 4=Clear, 5=Fail, 6=Abandon, 7=Return)
constexpr std::uint32_t kQuestStateHub                 = 1U;
constexpr std::uint32_t kQuestStateActive              = 2U;
constexpr std::uint32_t kQuestStateEndCountdown        = 4U;
constexpr std::uint32_t kQuestStatusActive             = 2U;
constexpr std::uint32_t kQuestStatusClear              = 3U;
constexpr std::uint32_t kQuestStatusFail               = 5U;
constexpr std::uint32_t kQuestStatusAbandon            = 6U;
constexpr std::uint32_t kQuestStatusReturn             = 7U;
constexpr std::uint32_t kQuestEndResultClear           = 4U;
constexpr std::uint32_t kQuestEndResultFail            = 5U;
constexpr std::uint32_t kQuestEndResultAbandon         = 6U;
constexpr std::uint32_t kQuestEndResultReturn          = 7U;

// sNetwork / nNetwork::SessionDatabase (`*(uintptr_t*)(exeBase + kRvaSNetworkPtr)` @ 0x1451C46B8)
// Verified against sMhNetwork::isOnlineSession (0x141B02720), isSessionHost (0x141B02960),
// SessionDatabase::setSelfData (0x1424BCE00), setMemberData (0x1424BCB00), deleteMemberData (0x1424BC830).
// NOTE: +0x258 is Session 0 (4-player Quest Session); +0x260 is Session 1 (16-player Hub Lobby).
// Checking ONLY Session 0 (+0x258) guarantees Solo-in-Online-Session-Hub is NEVER misclassified as multiplayer!
constexpr std::size_t kOffNetworkQuestSession          = 0x0258U; // Session 0 wrapper* (4P Quest Session)
constexpr std::size_t kOffNetworkLobbySession          = 0x0260U; // Session 1 wrapper* (16P Hub Lobby)
constexpr std::size_t kOffSessionWrapperDb             = 0x0010U; // nNetwork::SessionDatabase*
constexpr std::size_t kOffSessionDbMemberCount         = 0x6574U; // uint32_t active members in this session
constexpr std::size_t kOffSessionDbHostIdx             = 0xBFE8U; // uint32_t session host member slot index
constexpr std::size_t kOffSessionDbSelfIdx             = 0xBFECU; // uint32_t local player member slot index
constexpr std::size_t kOffSessionDbOnlineFlags         = 0xBFF0U; // uint8_t bit 0 = online session active

// cSteamSession temporary lobby/quest join-rejection offsets (#244, 0 new hooks, KERNEL32.dll-only)
// Chain: sNetwork (+0x051C46B8) -> session[0/1] (+0x258/+0x260, vft 0x03531ED8) -> cSteamSession (+0x178, vft 0x034FFBE0).
// Verified against cSteamSession::onJoinRequest (0x1421E53B8 -> 0x80050385) & applyLobbyTypeAndJoinable (0x1421E68F0).
constexpr std::uint32_t kRvaNetworkSessionVft           = 0x03531ED8U; // nNetwork::Session::vft
constexpr std::size_t   kOffNetworkSessionSteamDriver   = 0x0178U;     // cSteamSession* (SessionDriver @ +0x158, ptr @ +0x20)
constexpr std::uint32_t kRvaSteamSessionVft             = 0x034FFBE0U; // cSteamSession::vft
constexpr std::size_t   kOffSteamSessionLobbyId         = 0x0358U;     // uint64_t CSteamID
constexpr std::size_t   kOffSteamSessionIsLocked        = 0x0398U;     // uint8_t  host P2P join-rejection gate
constexpr std::size_t   kOffSteamSessionIsHost          = 0x03A0U;     // uint8_t  1 iff local player hosts this session
constexpr std::size_t   kOffSteamSessionIsOnline        = 0x03A1U;     // uint8_t  1 iff session is online
constexpr std::size_t   kOffSteamSessionLobbyType       = 0x14C8U;     // uint32_t 0=Private, 1=FriendsOnly, 2=Public
constexpr std::uint32_t kRvaSteamSessionApplyLobbyType  = 0x021E68F0U; // void cSteamSession::applyLobbyTypeAndJoinable(this*, uint32_t type)
constexpr std::uint32_t kRvaSteamSessionJoinReqLockChk  = 0x021E53B8U; // cmp [rbx+0x398], r14b; je +0x17; mov r9d, 0x80050385
inline constexpr std::uint8_t kSteamSessionApplyLobbyTypeProto[17] = {
    0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0x39, 0x91, 0xC8, 0x14, 0x00, 0x00, 0x74, 0x70
};
inline constexpr std::uint8_t kSteamSessionJoinReqLockChkBytes[15] = {
    0x44, 0x38, 0xB3, 0x98, 0x03, 0x00, 0x00, 0x74, 0x17, 0x41, 0xB9, 0x85, 0x03, 0x05, 0x80
};
constexpr std::size_t kOffQuestTimeLimitMin            = 0x0078U; // uint32_t (e.g. 30 min -> 108,000 ticks @ 60Hz)
constexpr std::size_t kOffQuestIsUnlimited             = 0xAE3BU; // uint8_t  (0 = timed, != 0 = expedition/unlimited)
constexpr std::size_t kOffQuestRemainTicks             = 0x13180U; // int32_t  mRemainTicks (60Hz countdown, HUD & clear time)
constexpr std::size_t kOffQuestUnlimitedTicks          = 0x13184U; // int32_t  mUnlimitedTicks (60Hz count-up when unlimited)
constexpr std::size_t kOffQuestTickAccum               = 0x13188U; // float    mTickAccum [0.0f, 1.0f)
constexpr std::size_t kOffQuestTotalLimitTicks         = 0x13190U; // int32_t  mTotalLimitTicks (initial limit in 60Hz ticks)
constexpr std::size_t kOffQuestTimerStopFlag           = 0x131B0U; // uint8_t  mTimerStopFlag (1 = frozen after clear/fail)

// Common cUnit / uModel / cActionController
constexpr std::size_t kOffUnitAliveFlags               = 0x000CU; // (flags & 0x0E) != 0
constexpr std::size_t kOffUnitDeltaTime                = 0x0068U; // float
constexpr std::size_t kOffUnitCompMgrHead              = 0x0078U; // cpComponent*
constexpr std::size_t kOffCompNext                     = 0x0008U; // cpComponent*
constexpr std::size_t kOffModelPosition                = 0x0160U; // float[4]
constexpr std::size_t kOffModelRotation                = 0x0170U; // float[4] quat
constexpr std::size_t kOffModelForward                 = 0x0230U; // float[4]
constexpr std::size_t kOffModelJointArray              = 0x04A8U; // cJoint* (stride 0xC0)
constexpr std::size_t kOffModelJointMap                = 0x04B0U; // uint8_t* [jntId & 0x1FF]
constexpr std::size_t kJointStride                     = 0x00C0U;
constexpr std::size_t kOffJointWorldPos                = 0x0050U; // float[3]
constexpr std::size_t kOffModelPrimaryColl             = 0x06A8U; // cpObjCollision*

constexpr std::size_t   kOffActionCtrlBase             = 0x61C8U; // cActionController[0] (uCharacterModel::ctor 0x141BFBC8C)
constexpr std::size_t   kActionCtrlStride              = 0x06B0U; // sizeof(cActionController)
constexpr std::uint32_t kActionCtrlCount               = 2U;      // 2 embedded controllers (uEnemy::updateActionControllers 0x141C037D0)
constexpr std::uint32_t kActCtrlSetCount               = 4U;      // sets 0..3 (cActionController::initializeAction 0x140269C43)
constexpr std::size_t   kActCtrlSetEntryStride         = 0x0010U; // { cActionBase** mActions (+0x68), uint32_t mCount (+0x70) }
constexpr std::size_t   kOffActCtrlTableBase           = 0x0068U; // mActionSetTable[set].mActions (+set*16)
constexpr std::size_t   kOffActCtrlTableCount          = 0x0070U; // mActionSetTable[set].mCount (+set*16)
constexpr std::uint32_t kActCtrlMaxActionsPerSet       = 1024U;   // sanity bound
constexpr std::size_t   kOffActCtrlCurSet              = 0x00ACU; // int32_t
constexpr std::size_t   kOffActCtrlCurId               = 0x00B0U; // int32_t
constexpr std::size_t   kOffActionBaseTime             = 0x0008U; // float mActionTime

// Persistent 4-way blend-walk action leak across quests on reused uPlayer (#114):
// `nHmAction::cActWpOnSlingerAimWalk` (ctor 0x14177FAE0, onEnter 0x141782FD0, onUpdate 0x141785B10)
// and `nHmAction::cActBlendWalk4` (ctor 0x14177F310) are placement-constructed ONCE in `uPlayer`'s
// `cActionController` arena and NEVER re-constructed across quests; `onEnter` forgets to reset
// `+0x60` (`mPrevBlendWeight`), `+0x64` (`mStartBlendWeight`), and `+0x90` (`mPrevSector`).
constexpr std::uint32_t kRvaCEaseValueVft              = 0x02F10440U; // cEaseValue::vft @ 0x142F10440
constexpr std::size_t   kOffBlendWalkStarted           = 0x005CU;     // uint8_t (ctor 0)
constexpr std::size_t   kOffBlendWalkPrevWeight        = 0x0060U;     // float mPrevBlendWeight (ctor 0.0f)
constexpr std::size_t   kOffBlendWalkStartWeight       = 0x0064U;     // float mStartBlendWeight (ctor 0.0f)
constexpr std::size_t   kOffBlendWalkEaseVft           = 0x0068U;     // uintptr_t cEaseValue::vft guard (NEVER WRITE!)
constexpr std::size_t   kOffBlendWalkEaseCur           = 0x0078U;     // float[5] cur/start/tgt/elap/dur (ctor 0.0f)
constexpr std::size_t   kOffBlendWalkEaseDone          = 0x008CU;     // uint8_t (ctor 0)
constexpr std::size_t   kOffBlendWalkPrevSector        = 0x0090U;     // int32_t mPrevSector (ctor 0)

// Verified 15.23 vtable RVAs for ALL 14-weapon `cActWpOnSlingerAimWalk` & `cActBlendWalk4` subclasses (23 total)
constexpr std::uint32_t kPersistentBlendWalkVftRvas[] = {
    0x03368E50U, // nHmAction::cActBlendWalk4::vft
    0x03369958U, // nHmAction::cActWpOnSlingerAimWalk::vft
    0x03379F70U, // nHmAction::Wp00::cActWpOnSlingerAimWalk::vft
    0x0337CFE0U, // nHmAction::Wp01::cGuardWalk::vft
    0x0337E028U, // nHmAction::Wp01::cActWpOnSlingerAimWalk::vft
    0x033827E8U, // nHmAction::Wp02::cActWpOnSlingerAimWalk::vft
    0x03385620U, // nHmAction::Wp03::cActWpOnSlingerAimWalk::vft
    0x03389BD8U, // nHmAction::Wp04::cActWpOnSlingerAimWalk::vft
    0x0338D068U, // nHmAction::Wp05::cActWpOnSlingerAimWalk::vft
    0x03390B18U, // nHmAction::Wp06::cGuardWalk::vft
    0x033913A8U, // nHmAction::Wp06::cActWpOnSlingerAimWalk::vft
    0x03393EA0U, // nHmAction::Wp07::cGuardWalk::vft
    0x03394C80U, // nHmAction::Wp07::cActWpOnSlingerAimWalk::vft
    0x03398E88U, // nHmAction::Wp08::cActWpOnSlingerAimWalk::vft
    0x0339DFA0U, // nHmAction::Wp09::cGuardWalk::vft
    0x0339ECA0U, // nHmAction::Wp09::cActWpOnSlingerAimWalk::vft
    0x033A2A58U, // nHmAction::Wp10::cActWpOnSlingerAimWalk::vft
    0x033A4C18U, // nHmAction::Wp11::cAimWalk::vft
    0x033A5D98U, // nHmAction::Wp11::cActWpOnSlingerAimWalk::vft
    0x033A7CC8U, // nHmAction::Wp12::cAimWalk::vft
    0x033A9258U, // nHmAction::Wp12::cActWpOnSlingerAimWalk::vft
    0x033AA0C0U, // nHmAction::Wp13::cAimWalk::vft
    0x033AA880U  // nHmAction::Wp13::cActWpOnSlingerAimWalk::vft
};

// sPlayer / uPlayer
constexpr std::size_t kOffSPlayerLegacyLocal           = 0x0080U; // sPlayerLegacy -> uPlayer*
constexpr std::size_t kOffSPlayerGlobalArr             = 0xAE48U; // uPlayer*[4]
constexpr std::size_t kOffSPlayerGlobalCnt             = 0xAEC8U; // uint32_t
constexpr std::size_t kOffPlLookAt                     = 0x09C0U; // cpLookAt* (uHuman::FUN_141F79E20 @ 0x141F7A6C1)
constexpr std::size_t kOffPlUpperBodyAdjust            = 0x0A00U; // cpUpperBodyAdjust* (uHuman::FUN_141F79E20 @ 0x141F7A6BC)
constexpr std::size_t kOffPlAnimLayer                  = 0x0468U; // cpAnimationLayer* (uCharacterModel::setup @ 0x141BFD760)
constexpr std::size_t kOffPlAnimTree                   = 0x0470U; // cpAnimationTree*  (uCharacterModel::setup @ 0x141BFD760)
constexpr std::size_t kOffPlLastMotId                  = 0x55B8U; // uint32_t last callLmt/callAT motion ID
constexpr std::size_t kOffPlLastMotOvr                 = 0x55BCU; // uint32_t last callLmt/callAT override ID
constexpr std::size_t kOffPlSlopeAngle                 = 0x8E90U; // float ground slope angle (cActRun AT 0x16 blend param)
constexpr std::size_t kOffPlMotSpeedBase               = 0xE214U; // float[3] (+0xE214/+0xE218/+0xE21C)
constexpr std::size_t kOffPlSavedRunWalkPhase          = 0xEB70U; // float saved mFrame/mFrameMax on cActRun::onEnd

// cpAnimationLayer / nAnimation::Layer::MotionLayer / nAnimation::Motion / cpAnimationTree (verified in text_1523.bin):
//   `nAnimation::Motion::ctor`        @ 0x1423B7F40 -> vft `0x14351FE18` (+0x0351FE18)
//   `MotionLayer::ctor`               @ 0x142367F50 -> vft `0x1435193B8` (+0x035193B8)
//   `cpAnimationLayer::ctor`          @ 0x142245880 -> vft `0x1435067E0` (+0x035067E0)
//   `cpAnimationTree::ctor`           @ 0x142251B40 -> vft `0x143506DE0` (+0x03506DE0)
// `nAnimation::Layer::MotionLayer::doAnimation(..., 0xFFFF)` (0x142369460 / 0x142369710) clears `motId` to -1
// WITHOUT zeroing `overFrame (+0x24)` or resetting `prevStep (+0x28)`; later `FUN_142588630` -> `FUN_14236A0D0`
// copies Active -> Old with bit 17 (`0x20000`) set and adds stale `oldSlot.overFrame` to `mFrame` while leaving
// `startFrame (+0x20)` unshifted, causing a deterministic 2-state root-motion jump on the first SyncBlend transition!
constexpr std::uint32_t kRvaAnimationMotionVft         = 0x0351FE18U; // nAnimation::Motion::vft
constexpr std::uint32_t kRvaMotionLayerVft             = 0x035193B8U; // nAnimation::Layer::MotionLayer::vft
constexpr std::uint32_t kRvaCpAnimationLayerVft        = 0x035067E0U; // cpAnimationLayer::vft
constexpr std::uint32_t kRvaCpAnimationTreeVft         = 0x03506DE0U; // cpAnimationTree::vft
constexpr std::uint32_t kRvaAnimMotionCtorVftLea       = 0x023B7F51U; // 48 8D 05 C0 7E 16 01 -> 0x14351FE18
constexpr std::uint32_t kRvaAnimLayerCtorVftLea        = 0x022458A4U; // 48 8D 05 35 0F 2C 01 -> 0x1435067E0
inline constexpr std::uint8_t kAnimMotionCtorVftLeaBytes[7] = { 0x48, 0x8D, 0x05, 0xC0, 0x7E, 0x16, 0x01 };
inline constexpr std::uint8_t kAnimLayerCtorVftLeaBytes[7]  = { 0x48, 0x8D, 0x05, 0x35, 0x0F, 0x2C, 0x01 };

constexpr std::size_t   kOffAnimLayerArrayBase         = 0x0080U; // MotionLayer[6] inside cpAnimationLayer
constexpr std::size_t   kAnimLayerStride               = 0x2570U; // sizeof(nAnimation::Layer::MotionLayer)
constexpr std::uint32_t kAnimLayerCount                = 6U;
constexpr std::uint32_t kAnimSlotCount                 = 4U;
constexpr std::size_t   kAnimSlotStride                = 0x01B0U; // sizeof(nAnimation::Motion)
constexpr std::size_t   kOffAnimLayerRootMoveDelta     = 0xE250U; // float[3] cpAnimationLayer accumulated root delta
constexpr std::size_t   kOffAnimLayerFrameSkip         = 0xE278U; // uint32_t frame skip counter
constexpr std::size_t   kOffAnimLayerDtAccum           = 0xE27CU; // float anim dt scale (60Hz frames/tick)

constexpr std::size_t   kOffMotionLayerActFlags        = 0x0008U; // uint32_t active layer flags
constexpr std::size_t   kOffMotionLayerActSlots        = 0x0030U; // nAnimation::Motion[4] active slots
constexpr std::size_t   kOffMotionLayerActSyncBlend    = 0x06F8U; // SyncBlendManager (active)
constexpr std::size_t   kOffMotionLayerTransState      = 0x0758U; // TransitionManager (+0x7D8 from cpAnimLayer)
constexpr std::size_t   kOffMotionLayerOldFlags        = 0x12D8U; // uint32_t old layer flags
constexpr std::size_t   kOffMotionLayerOldSlots        = 0x12F0U; // nAnimation::Motion[4] old slots
constexpr std::size_t   kOffMotionLayerOldSyncBlend    = 0x24F0U; // SyncBlendManager (old)

constexpr std::size_t   kOffAnimSlotMotId              = 0x000AU; // int16_t (-1 == 0xFFFF inactive)
constexpr std::size_t   kOffAnimSlotState              = 0x000CU; // uint16_t state flags
constexpr std::size_t   kOffAnimSlotPrevState          = 0x000EU; // uint16_t prev state flags
constexpr std::size_t   kOffAnimSlotFlags              = 0x0018U; // uint64_t motion flags (bit16/17 = 0x30000)
constexpr std::size_t   kOffAnimSlotStartFrame         = 0x0020U; // float startFrame
constexpr std::size_t   kOffAnimSlotOverFrame          = 0x0024U; // float overFrame (ctor 0.0f; LEAKS across motId=-1!)
constexpr std::size_t   kOffAnimSlotPrevStep           = 0x0028U; // float prevStep  (ctor 1.0f; LEAKS across motId=-1!)
constexpr std::size_t   kOffAnimSlotRotDelta           = 0x0030U; // float[4] quat   (ctor 0,0,0,1)
constexpr std::size_t   kOffAnimSlotPosDelta           = 0x0040U; // float[4] vec3+0 (ctor 0,0,0,0)
constexpr std::size_t   kOffAnimSlotWeight             = 0x0058U; // float weight
constexpr std::size_t   kOffAnimSlotFrame              = 0x005CU; // float mFrame
constexpr std::size_t   kOffAnimSlotPrevFrame          = 0x0060U; // float mPrevFrame
constexpr std::size_t   kOffAnimSlotFrameMax           = 0x0064U; // float mFrameMax
constexpr std::size_t   kOffAnimSlotSpeed              = 0x006CU; // float mSpeed
constexpr std::size_t   kOffAnimSlotEvalFrame          = 0x0074U; // float mEvalFrame (ctor 0.0f)
constexpr std::size_t   kOffAnimSlotNextFrame          = 0x0078U; // float mNextFrame (ctor 0.0f)
constexpr std::size_t   kOffAnimSlotPrevRootPos        = 0x00C0U; // float[3] mPrevRootPos

constexpr std::size_t   kOffSyncBlendFlags             = 0x0008U; // uint32_t
constexpr std::size_t   kOffSyncBlendSegLenA           = 0x0010U; // float
constexpr std::size_t   kOffSyncBlendSegLenB           = 0x0014U; // float
constexpr std::size_t   kOffSyncBlendSegCurA           = 0x0018U; // float
constexpr std::size_t   kOffSyncBlendSegCurB           = 0x001CU; // float
constexpr std::size_t   kOffSyncBlendParam             = 0x0024U; // float
constexpr std::size_t   kOffSyncBlendNormPrev          = 0x0034U; // float
constexpr std::size_t   kOffSyncBlendNormNext          = 0x0038U; // float
constexpr std::size_t   kOffSyncBlendIdx0              = 0x003CU; // uint32_t
constexpr std::size_t   kOffSyncBlendIdx1              = 0x0040U; // uint32_t
constexpr std::size_t   kOffSyncBlendIdx2              = 0x0044U; // uint32_t

constexpr std::size_t   kOffTransStateFlags            = 0x0008U; // uint32_t (L0 + 0x760)
constexpr std::size_t   kOffTransStateDur              = 0x000CU; // float    (L0 + 0x764)
constexpr std::size_t   kOffTransStateElap             = 0x0010U; // float    (L0 + 0x768)
constexpr std::size_t   kOffTransStateWeight           = 0x0014U; // float    (L0 + 0x76C)
constexpr std::size_t   kOffTransStateSyncPhase        = 0x001CU; // float    (L0 + 0x774)
constexpr std::size_t   kOffTransStateNewIdx           = 0x0020U; // uint32_t (L0 + 0x778)
constexpr std::size_t   kOffTransStateOldIdx           = 0x0024U; // uint32_t (L0 + 0x77C)

constexpr std::size_t   kOffAnimTreeCurState0          = 0x04A8U; // nAnimation::Tree::State* (layer 0)
constexpr std::size_t   kOffAnimTreeOldState0          = 0x04B0U; // nAnimation::Tree::State* (layer 0)
constexpr std::size_t   kOffAnimTreeElap0              = 0x04B8U; // float
constexpr std::size_t   kOffAnimTreeBlendDur0          = 0x04C0U; // float
constexpr std::size_t   kOffAnimTreeStateFlags         = 0x0008U; // uint32_t
constexpr std::size_t   kOffAnimTreeStateId            = 0x0018U; // uint32_t (& 0x1FF)

constexpr std::size_t   kOffUnitDeltaFrame             = 0x006CU; // float cUnit::mDeltaFrame
constexpr std::size_t   kOffActCtrlFlags               = 0x00D0U; // uint64_t (uPlayer + 0x6298 = 0x61C8 + 0xD0)
constexpr std::size_t   kOffActSubMode                 = 0x0030U; // int32_t cActRun/Walk subMode
constexpr std::size_t   kOffActSubPhase                = 0x0034U; // int32_t cActRun/Walk phase
constexpr std::size_t kOffPlMantleCtrl                 = 0x14F8U; // cHumanControllerPlMaster* (mantle active ID at +0x0E04)
constexpr std::size_t kOffPlHealthMgr                  = 0x7630U; // cpHealthManager*
constexpr std::size_t kOffPlPendulum                   = 0x7648U; // cpPendulum* (uHuman::ctor, cActTaxiEm013AreaMove)
constexpr std::size_t kOffPlWeapon                     = 0x76B0U; // uWp00* (uWeaponMain*)
constexpr std::size_t kOffPlWeaponAux                  = 0x76C8U; // auxiliary/slinger weapon unit* (0x142019C7A)
constexpr std::size_t kOffPlStatusMgr                  = 0x7D20U; // cHumStatusManager*
constexpr std::size_t kOffPlCamHorizFwd                = 0x7DC0U; // float[4]
constexpr std::size_t kOffPlMainFlags                  = 0x8938U; // uint8_t bit 0 = local player
constexpr std::size_t kOffPlDefFlags                   = 0x8948U; // uint32_t
constexpr std::size_t kOffPlGuardFlags                 = 0x894CU; // uint32_t
constexpr std::size_t kOffPlCounterFlags               = 0x8950U; // uint32_t
constexpr std::size_t kOffPlDefFlagsLatch              = 0x8978U; // uint32_t
constexpr std::size_t kOffPlHitstopState               = 0xB2E0U; // int32_t (-1=off, 0=pre, 1=ramp, 2=post)
constexpr std::size_t kOffPlHitstopScale               = 0xB2F8U; // float
constexpr std::size_t kOffPlHitstopRampCur             = 0xB304U; // float
constexpr std::size_t kOffPlHitstopRampDur             = 0xB308U; // float
constexpr std::size_t kOffPlHitstopPreRem              = 0xB310U; // float
constexpr std::size_t kOffPlHitstopPostRem             = 0xB314U; // float
constexpr std::size_t kOffPlSuperArmorSec              = 0xE158U; // float
constexpr std::size_t kOffPlHyperArmorSec              = 0xE15CU; // float
constexpr std::size_t kOffPlNoHitSec                   = 0xE164U; // float
constexpr std::size_t kOffPlEvadeIframeFrames          = 0xE168U; // float (60fps frames)
constexpr std::size_t kOffPlCommandRestrictFlag        = 0xE44CU; // uint8_t (0 = unrestricted)
constexpr std::size_t kOffPlMotionCommon               = 0xE470U; // PlMotionCommon* (+0x08 bit26 = NoHit)
constexpr std::size_t kOffPlMotionInput                = 0xE480U; // PlMotionInput[2]* (+0x08 uint32_t[8])
constexpr std::size_t kPlMotionInputStride             = 0x0060U;
// uHuman embedded pendulum cEaseValue state (uHuman::ctor 0x141F4E236..0x141F4E29E; NEVER touch +0xE550/+0xE558/+0xE578/+0xE580 vft/fn!)
constexpr std::size_t kOffPlPendEaseACur               = 0xE560U; // float[5] cur/start/tgt/elap/dur (init 0.0f)
constexpr std::size_t kOffPlPendEaseADoneEdge          = 0xE574U; // uint8_t (init 0)
constexpr std::size_t kOffPlPendEaseBCur               = 0xE588U; // float[5] cur/start/tgt/elap/dur (init 0.0f)
constexpr std::size_t kOffPlPendEaseBDoneEdge          = 0xE59CU; // uint8_t (init 0)
constexpr std::size_t kOffPlPendFlagA                  = 0xE5A0U; // uint8_t (init 0)
constexpr std::size_t kOffPlPendFlagB                  = 0xE5C0U; // uint8_t (init 0)
constexpr std::size_t kOffPlLookAtCtrl                 = 0x126C0U; // cpPlLookAtController* (uPlayer::ctor, cActTaxiEm013AreaMove)

// cpLookAt & uCnsLookAtJoint (cpLookAt::ctor 0x1412BB3F0, update 0x1412BBAA0, uCnsLookAtJoint::ctor 0x141C16E50)
// Persistent exponential IIR slerp on spine/neck/head joints leaks across in-quest QuickResets (F356 1-ULP joint[8] drift).
constexpr std::size_t   kOffLookAtOwner                = 0x0140U; // uPlayer* self-pointer guard (0x1412C055E)
constexpr std::size_t   kOffLookAtJointArray           = 0x0160U; // uCnsLookAtJoint[10]
constexpr std::size_t   kLookAtJointStride             = 0x0270U;
constexpr std::uint32_t kLookAtJointMax                = 10U;
constexpr std::size_t   kOffLookAtTargetPos            = 0x19C0U; // float[3] + u32 pad (+0x19CC) (init 0)
constexpr std::size_t   kOffLookAtJointCount           = 0x1AA0U; // uint32_t active count (<= 10, DO NOT WRITE)
constexpr std::size_t   kOffLookAtFlagsA               = 0x1AA4U; // uint32_t (ctor 0x800)
constexpr std::size_t   kOffLookAtFlagsB               = 0x1AA8U; // uint32_t (ctor 0x800)
constexpr std::size_t   kOffLookAtFlagsC               = 0x1AACU; // uint32_t (ctor 0x822)
constexpr std::size_t   kOffLookAtMinAngA              = 0x1AB4U; // float bits 0x3AE4C389 (0.0017453292f)
constexpr std::size_t   kOffLookAtMinAngB              = 0x1AB8U; // float bits 0x3AE4C389
constexpr std::size_t   kOffLookAtStateA               = 0x1ABCU; // uint32_t (ctor 0)
constexpr std::size_t   kOffLookAtStateB               = 0x1AC0U; // uint32_t (ctor 0)
constexpr std::size_t   kOffLookAtWeightA              = 0x1AD4U; // float (ctor 1.0f -> copied to joint+0x17C)
constexpr std::size_t   kOffLookAtWeightB              = 0x1AD8U; // float (ctor 1.0f)
constexpr std::size_t   kOffLookAtWeightC              = 0x1ADCU; // float (ctor 1.0f)
// DO NOT TOUCH +0x1AE0 (initialized byte checked at 0x1412BBAC0)!
constexpr std::size_t   kOffLookAtBlend                = 0x1AE4U; // float (ctor 0.0f)

// uCnsLookAtJoint & uCnsUBAdJoint shared constraint joint offsets (0x141C16E50 / 0x141C26140)
constexpr std::size_t   kOffCnsJointSelfPtr            = 0x0140U; // self-pointer guard (== j)
constexpr std::size_t   kOffCnsJointOwnerPtr           = 0x0170U; // uPlayer* owner guard
constexpr std::size_t   kOffCnsJointSpeed              = 0x0178U; // float bits 0x3CA3D70A (0.02f)
constexpr std::size_t   kOffCnsJointWeight             = 0x017CU; // float (ctor 1.0f)
constexpr std::size_t   kOffCnsJointEuler              = 0x01A0U; // float[4] (ctor 0.0f)
constexpr std::size_t   kOffCnsJointTargetQuat         = 0x01B0U; // float[4] (ctor 0,0,0,1)
constexpr std::size_t   kOffCnsJointCurQuat            = 0x01C0U; // float[4] IIR slerped curQuat (ctor 0,0,0,1)
constexpr std::size_t   kOffCnsJointPrevQuat           = 0x01D0U; // float[4] uCnsLookAtJoint only (ctor 0,0,0,1)

// cpPlLookAtController (ctor 0x1412F4B20, update 0x1412F4ED0, override 0x1412F6020)
// NEVER touch +0x00 vft, +0x30 owner, +0x60/+0x68 cEaseValue vft/fn, +0x88 cpLookAt*, +0x90 refcounted target, +0xA8, +0xF0..+0x168, +0x178/+0x190 vfts!
constexpr std::size_t   kOffPlLookAtCtrlOwner          = 0x0030U; // uPlayer* guard (0x1412F4EF5)
constexpr std::size_t   kOffPlLookAtCtrlEaseCur        = 0x0070U; // float[5] cur/start/tgt/elap/dur (ctor 0.0f)
constexpr std::size_t   kOffPlLookAtCtrlEaseDone       = 0x0084U; // uint8_t (ctor 0)
constexpr std::size_t   kOffPlLookAtCtrlLookAtPtr      = 0x0088U; // cpLookAt* guard (0x1412F54BD)
constexpr std::size_t   kOffPlLookAtCtrlVecC0          = 0x00C0U; // float[4] (ctor 0.0f)
constexpr std::size_t   kOffPlLookAtCtrlDistD0         = 0x00D0U; // uint32_t[3] (ctor 0x7F7FFFFF = FLT_MAX)
constexpr std::size_t   kOffPlLookAtCtrlPadDC          = 0x00DCU; // uint32_t (ctor 0)
constexpr std::size_t   kOffPlLookAtCtrlStateE0        = 0x00E0U; // uint32_t (ctor 0)
constexpr std::size_t   kOffPlLookAtCtrlFlag170        = 0x0170U; // uint32_t (ctor 0)
constexpr std::size_t   kOffPlLookAtCtrlRampA          = 0x0180U; // float[3] (ctor 0.0f, 0.0f, 1.0f)
constexpr std::size_t   kOffPlLookAtCtrlRampB          = 0x0198U; // float[3] (ctor 0.0f, 0.0f, 1.0f)
constexpr std::size_t   kOffPlLookAtCtrlWeight1B0      = 0x01B0U; // float (ctor 1.0f)
constexpr std::size_t   kOffPlLookAtCtrlFlag1B4        = 0x01B4U; // uint32_t (ctor 0)
constexpr std::size_t   kOffPlLookAtCtrlOverrideTimer  = 0x01B8U; // float (ctor 0.0f)
constexpr std::size_t   kOffPlLookAtCtrlFlag1BC        = 0x01BCU; // uint32_t (ctor 0)
constexpr std::size_t   kOffPlLookAtCtrlOverridePos    = 0x01C0U; // float[4] (ctor 0.0f)
constexpr std::size_t   kOffPlLookAtCtrlBlend1D0       = 0x01D0U; // float (ctor 0.0f)

// cpUpperBodyAdjust & uCnsUBAdJoint (0x141304B95, 0x141C26140, 0x141C26490)
constexpr std::size_t   kOffUbaJointCount              = 0x0108U; // uint32_t active count (<= 10, DO NOT WRITE)
constexpr std::size_t   kOffUbaOwner                   = 0x0118U; // uPlayer* guard (0x141304B95)
constexpr std::size_t   kOffUbaJointArray              = 0x0140U; // uCnsUBAdJoint[10]
constexpr std::size_t   kUbaJointStride                = 0x02E0U;
constexpr std::uint32_t kUbaJointMax                   = 10U;

// cpPendulum (ctor 0x1412E88D0, owner guard @ 0x1422275FB; NEVER touch +0x00 vft, +0x88/+0x90 or +0xB0/+0xB8 cEaseValue vft/fn!)
constexpr std::size_t   kOffPendOwner                  = 0x0030U; // uPlayer* guard
constexpr std::size_t   kOffPendAnchorPos              = 0x0060U; // float[4] (ctor 0.0f)
constexpr std::size_t   kOffPendBobPos                 = 0x0070U; // float[4] (ctor 0.0f)
constexpr std::size_t   kOffPendScalar80               = 0x0080U; // float (ctor 0.0f)
constexpr std::size_t   kOffPendEase1Cur               = 0x0098U; // float[5] (ctor 0.0f)
constexpr std::size_t   kOffPendEase1Done              = 0x00ACU; // uint8_t (ctor 0)
constexpr std::size_t   kOffPendEase2Cur               = 0x00C0U; // float[3] cur/start/tgt (ctor 45.0f)
constexpr std::size_t   kOffPendEase2Elap              = 0x00CCU; // float[2] elap/dur (ctor 0.0f)
constexpr std::size_t   kOffPendEase2Done              = 0x00D4U; // uint8_t (ctor 0)
constexpr std::size_t   kOffPendFlagsD8                = 0x00D8U; // uint8_t[6]: [0]=1, [1..5]=0
constexpr std::size_t   kOffPendAngleE0                = 0x00E0U; // float (ctor 45.0f)
constexpr std::size_t   kOffPendScalarE4               = 0x00E4U; // float (ctor 0.0f)
constexpr std::size_t   kOffPendScaleE8                = 0x00E8U; // float (ctor 1.0f)
constexpr std::size_t   kOffPendScaleEC                = 0x00ECU; // float (ctor 1.0f)
constexpr std::size_t   kOffPendLengthF0               = 0x00F0U; // float (ctor 200.0f)

// uPlayer read-only emote / turn / aim diagnostic offsets (#116/#117)
constexpr std::size_t kOffPlAimPosA                    = 0x7D30U; // float[3] cAimRay target A
constexpr std::size_t kOffPlAimPosB                    = 0x7D40U; // float[3] cAimRay target B (vft[+0x3B8] default)
constexpr std::size_t kOffPlTurnAngleDeg               = 0xB220U; // float uHuman::startTurn angle_deg
constexpr std::size_t kOffPlTurnAppliedDeg             = 0xB224U; // float applied turn deg
constexpr std::size_t kOffPlTurnActive                 = 0xB228U; // uint8_t turn active flag
constexpr std::size_t kOffPlSlerpMode                  = 0xDF70U; // uint32_t uHuman::move slerp mode
constexpr std::size_t kOffPlAimMode                    = 0x128F0U; // uint32_t aim mode
constexpr std::size_t kOffPlEmoteId                    = 0x13CC0U; // uint32_t emoteId (0x31 = Witcher Igni)

// cHumStatusManager / cMantleController / cpHealthManager / cpStaminaController
constexpr std::size_t kOffStatusFrostcraftGauge        = 0x0788U; // float (0..100)
constexpr std::size_t kOffStatusFrostcraftTier         = 0x078CU; // int32_t (0..3)
constexpr std::size_t kOffMantleActiveId               = 0x0E04U; // int32_t (3 = Rocksteady)
constexpr std::size_t kOffHealthMax                    = 0x0060U; // float
constexpr std::size_t kOffHealthCur                    = 0x0064U; // float
constexpr std::size_t kOffStaminaCur                   = 0x006CU; // float
constexpr std::size_t kOffStaminaMax                   = 0x0074U; // float

// Greatsword uWp00 / uWeaponMain (uPlayer + 0x76B0)
constexpr std::size_t kOffWpSubModel                   = 0x1BA0U; // sub-weapon uModel* (DB/SnS/IG/CB, 0x14210E93B)
constexpr std::size_t kOffWpSharpness                  = 0x20F8U; // int32_t
constexpr std::size_t kOffWp00ChargeTimer              = 0x2350U; // float
constexpr std::size_t kOffWp00OverchargeTime           = 0x2354U; // float
constexpr std::size_t kOffWp00ChargeLevel              = 0x2358U; // int32_t (0..3)
constexpr std::size_t kOffWp00ChargeType               = 0x2364U; // int32_t (-1=none,0=CS,1=SCS,2=TCS)
constexpr std::size_t kOffWp00AuraState                = 0x2368U; // int32_t (0/1/2)
constexpr std::size_t kOffWp00TcsExFlag                = 0x23F7U; // uint8_t

// sEnemy / Fatalis uEm013
constexpr std::size_t kOffSEnemyList                   = 0x0038U; // uAiEm*[128]
constexpr std::size_t kSEnemyListMax                   = 128U;
constexpr std::size_t kOffAiEmParent                   = 0x0138U; // uEnemy* (uAiEm::getParent @ 0x140A16D00)
constexpr std::size_t kOffEmHealthMgr                  = 0x7670U; // cpHealthManager*
constexpr std::size_t kOffEmMonsterId                  = 0x12280U; // uint32_t (0x65 = Fatalis)
constexpr std::size_t kOffEmDamageCheck                = 0x14520U; // cEmDamageCheck
constexpr std::size_t kOffEmDmgGroupBase               = 0x0018U; // relative to cEmDamageCheck (DamageGroupParam[16])
constexpr std::size_t kEmDmgGroupStride                = 0x01F8U;
constexpr std::size_t kOffEmDmgGroupCount              = 0x1F98U; // uint64_t count (0x18 + 16*0x1F8 == 0x1F98)
constexpr std::size_t kOffEmHeadFlinchMaxHp            = 0x14544U; // +0x14520 + 0x18 + 0*0x1F8 + 0x0C (float)
constexpr std::size_t kOffEmHeadFlinchCurHp            = 0x14548U; // +0x14520 + 0x18 + 0*0x1F8 + 0x10 (float)
constexpr std::size_t kOffEmHeadFlinchCount            = 0x14550U; // +0x14520 + 0x18 + 0*0x1F8 + 0x18 (int32_t, inc @ 0x141683113 on actual flinch)
constexpr std::size_t kOffEmDmgPartTierBase            = 0x1FA0U; // relative to cEmDamageCheck (DamageSubPart[3][16])
constexpr std::size_t kEmDmgPartTierStride             = 0x0788U;
constexpr std::size_t kOffEmDmgPartTierCount           = 0x2720U; // +tier*0x788 (uint64_t count)
constexpr std::size_t kEmDmgPartEntryStride            = 0x0078U;
constexpr std::size_t kOffEmDmgPartMaxHp               = 0x000CU; // float (shared cDamageParam header)
constexpr std::size_t kOffEmDmgPartCurHp               = 0x0010U; // float
constexpr std::size_t kOffEmDmgPartBreakCnt            = 0x0018U; // int32_t depleteCount (inc @ 0x141683113)
constexpr std::size_t kOffEmDmgPartEnabled             = 0x001CU; // uint8_t (1 = enabled, check @ 0x141683039)
constexpr std::size_t kOffEmDmgPartActiveScale         = 0x0069U; // uint8_t (checked @ 0x1402BE0B9 & 0x1402C92AD)
constexpr std::size_t kOffEmDmgPartBaseGrp             = 0x006CU; // int32_t subPartId (NOTE: on Em013 subPartId 0 = 1000HP artillery topple!)
// Parallel `DamageBreakParts` arrays inside `cEmDamageCheck` (ctor 0x141682A40, eval 0x141683060/80, onBreak 0x141682E10):
//   Main breaks (paired 1:1 with DamageGroupParam[0..15])      : +0x3638, stride 0x20, count @ +0x3838
//   Sub-part breaks (paired 1:1 with DamageSubPart[tier][0..15]): +0x3840 + tier*0x208, stride 0x20, count @ +0x3A40 + tier*0x208
constexpr std::size_t kOffEmDmgMainBreakBase           = 0x3638U; // relative to cEmDamageCheck (0x1402C8EA6)
constexpr std::size_t kOffEmDmgMainBreakCount          = 0x3838U; // uint64_t count (0x1402C5B9C)
constexpr std::size_t kOffEmDmgSubBreakTierBase        = 0x3840U; // relative to cEmDamageCheck (0x1402C9236: 0x1C2<<5)
constexpr std::size_t kEmDmgSubBreakTierStride         = 0x0208U; // 16 * 0x20 + 8B count (0x1402C9449)
constexpr std::size_t kOffEmDmgSubBreakTierCount       = 0x3A40U; // +tier*0x208 (uint64_t count, 0x1402C5BA3)
constexpr std::size_t kEmDmgBreakEntryStride           = 0x0020U; // sizeof(DamageBreakParts)
constexpr std::size_t kOffEmDmgBreakId                 = 0x0008U; // int32_t breakId (-1=none, 0=Head Break -> cEmPartsBreakCtrl+0x150[0])
constexpr std::size_t kOffEmDmgBreakMaxCnt             = 0x000CU; // uint32_t maxBreakCount (0=unlimited, 2=Fatalis Head)
constexpr std::size_t kOffEmDmgBreakCurCnt             = 0x0010U; // uint32_t curBreakCount (inc @ 0x141682E10)
constexpr std::size_t kOffEmDmgBreakReqDepl            = 0x0018U; // uint32_t required depletions per break (e.g. 3*4500=13500 or 1*13500)
constexpr std::size_t kOffEmDmgBreakEnabled            = 0x001CU; // uint8_t enabled (checked @ 0x14168306C/8F)
constexpr std::size_t kOffEmScarBase                   = 0x1C450U; // cEmScar
constexpr std::size_t kOffEmPartsBreakCtrl             = 0x1CD70U; // cEmPartsBreakCtrl
constexpr std::size_t kOffEmPartsBreakCounts           = 0x1CEC0U; // int32_t[16] (cEmPartsBreakCtrl+0x150[breakId], getter 0x140AFD630)
constexpr std::size_t kOffEmHeadBreakCount             = 0x1CEC0U; // int32_t (breakId 0 alias)
constexpr std::size_t kOffEmPrevLaunchActPair          = 0x1D950U; // int32_t[2]
constexpr std::size_t kOffEm013FinalMode               = 0x20930U; // uint8_t / int32_t (1 = Blue Flame)
constexpr std::size_t kOffEm013PhaseState              = 0x20934U; // int32_t (0=P1, 1=P2, 2=P3)
constexpr std::size_t kOffEm013ExtraBreakCarry         = 0x20C68U; // int32_t (Em013 siege/artillery topple carry @ 0x1404A401E)

// cpObjCollision -> cNode -> cCollIndex / cCollNodeEm -> cCollGeom (Head bone & F0 lazy attack node GC, #268/#269)
constexpr std::size_t   kOffObjCollNodeCount           = 0x0158U; // uint32_t
constexpr std::size_t   kOffObjCollNodeArray           = 0x0168U; // cNode**
constexpr std::size_t   kOffObjColOwnerUnit            = 0x01A8U; // cUnit* owning unit of cpObjCollision
constexpr std::size_t   kOffObjColContactArray         = 0x17F0U; // ContactRecord[128] (stride 0x70)
constexpr std::size_t   kOffObjColContactCount         = 0x4FF0U; // int32_t active count (clamped <= 0x80)
constexpr std::size_t   kObjColContactStride           = 0x0070U; // 112 bytes per contact record
constexpr std::uint32_t kObjColContactMax              = 0x0080U; // 128 max records (0x17F0 + 0x80*0x70 == 0x4FF0)
constexpr std::size_t   kOffObjColHitHistory           = 0x5400U; // 16 hit-history entries (stride 0x20, 0x1412DDCA0)
constexpr std::size_t   kObjColHitHistoryStride        = 0x0020U; // 32 bytes per hit-history entry
constexpr std::uint32_t kObjColHitHistoryCount         = 16U;     // 0x5400..0x55E0 (verified @ 0x1412DDE72)
constexpr std::size_t   kOffPlWeaponParam              = 0x7810U; // rWeaponParam* (0x141F67DB4; +0x35C = sweetspot mult)
constexpr std::size_t   kOffWpParamSweetspotMult       = 0x035CU; // float (1.03f GS/LS, 1.00f non-sweetspot)
constexpr std::size_t   kOffContactRecAttNode          = 0x0008U; // cNode* attack node in ContactRecord (0x1412DA969)
constexpr std::size_t   kOffContactRecAttGeom          = 0x0018U; // cGeom* attack geom in ContactRecord (0x1412DA97E)
constexpr std::size_t   kOffContactRecTargetUnit       = 0x0028U; // cUnit* inside intrusive 24B cUnitWeakRef (+0x28..+0x3F)
constexpr std::size_t   kOffContactRecTier             = 0x0050U; // uint32_t contact tier / valid (sortKey high)
constexpr std::size_t   kOffCNodeGeomCount             = 0x0058U; // uint32_t
constexpr std::size_t   kOffCNodeGeomArray             = 0x0068U; // cGeom**
constexpr std::size_t   kOffCNodeParentColl            = 0x0078U; // cpObjCollision*
constexpr std::size_t   kOffCNodeCollIndex             = 0x0098U; // cCollIndex* (0x1412D7DB3)
constexpr std::size_t   kOffCNodeResCollNode           = 0x00A0U; // cCollNodeEm*
constexpr std::size_t   kOffCNodeAttackParam           = 0x00A8U; // !=0 => attack hitbox
constexpr std::size_t   kOffCNodeDestroyReq            = 0x00B0U; // uint8_t native GC flag (consumed @ 0x1412E1393)
constexpr std::size_t   kOffCNodeIsActive              = 0x00B1U; // uint8_t active flag (0 = inactive cached node)
constexpr std::size_t   kOffCNodeResPlHolder           = 0x00C8U; // rCollNodePl holder ptr (0x1412DA977 -> FUN_140462700)
constexpr std::size_t   kOffCollIndexLinkId            = 0x0020U; // int32_t (-1 = init/ambient, != -1 = lazy attack, 0x1412DEB9A)
constexpr std::size_t   kOffCollIndexPlNodeIdx         = 0x0030U; // uint32_t index into rCollNodePl array (0x1412DA973)
constexpr std::size_t   kOffResPlHolderCount           = 0x00B8U; // uint32_t rCollNodePl array count (FUN_140462700 @ 0x140462703)
constexpr std::size_t   kOffResPlHolderArray           = 0x00C8U; // cCollNodePl** array ptr (FUN_140462700 @ 0x14046270E)
constexpr std::size_t   kOffCollNodePlSweetspotIdx     = 0x0020U; // int16_t mSweetspotGeomIdx[2] (+0x20, +0x22; 0x141F67D6C)
constexpr std::size_t   kOffCollNodeEmPartIdx          = 0x0060U; // int32_t (0 = Head)
constexpr std::size_t   kOffCGeomResGeom               = 0x0008U; // cCollGeom*
constexpr std::size_t   kOffCollGeomIndex              = 0x000EU; // uint16_t mGeomIdx inside cCollGeom (0x1412DBE18)
constexpr std::size_t   kOffCollGeomJnt0               = 0x0010U; // int16_t mJnt0 inside cCollGeom
constexpr std::intptr_t kConsumeContactsOffValidRecs   = -0x40;   // ContactRecord* validRecs[128] @ [rbp-0x40] (0x1412DF42D/F4)
constexpr std::intptr_t kConsumeContactsOffTieIndices  = 0x03C0;  // uint32_t tieIndices[128] @ [rbp+0x3C0] (0x1412DF4C1/ED)
constexpr std::uint32_t kObjColAmbientRngCondId        = 0x414D4230U; // 'AMB0' isolated RNG condId for ambient prop tie-breaks
constexpr std::uint32_t kObjColSweetspotRngCondId      = 0x53575350U; // 'SWSP' deterministic condId for sweetspot rate/sub-tie draws

} // namespace tas::addr
