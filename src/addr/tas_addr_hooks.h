#pragma once
// ============================================================================
//  MHW:I 15.23 (Steam Build 15539686, ImageBase 0x140000000) Verified Hooks,
//  Patch P1 & Verified Engine Callsites for `rng_tas.dll`
//  Every hook prologue & Patch P1 verified byte-for-byte against `text_1523.bin`.
// ============================================================================
#include "tas_hook.h"

#include <cstddef>
#include <cstdint>

namespace tas::addr {

// ============================================================================
//  1. Verified 31-Hook Specifications (ALL 16B-aligned, ZERO RIP-rel bytes)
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
    kHookGuiObjEffectDraw      = 14,
    kHookUmbraShadowCull2      = 15,
    kHookBaseModelDrawModel    = 16,
    kHookSMhInstancingV50      = 17,
    kHookNetworkMove           = 18,
    kHookUnitMoveLine          = 19,
    kHookBaseModelMatCb        = 20,
    kHookSpeedTreeMatCb        = 21,
    kHookEffEmitterDrawA       = 22,
    kHookEffEmitterDrawB       = 23,
    kHookInstancingLightCb     = 24,
    kHookSMhWwiseManagerMove   = 25,
    kHookWwiseQueue1Push       = 26,
    kHookSMhMainMove           = 27,
    kHookWwiseQueue1Drain      = 28,
    kHookSMhCameraMove         = 29,
    kHookSMhRenderUpdateDynRes = 30,
    kHookCount                 = 31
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
constexpr std::uint32_t kRvaGuiObjEffectDraw      = 0x00B964A0U; // cGUIObjEffect::vft+0x78(cGUIObjEffect*, nGUI::Draw*)
constexpr std::uint32_t kRvaUmbraShadowCull2      = 0x026E44C0U; // uint8_t sUmbra::shadowCull2(sUmbra*, camData*, shadowData*)
constexpr std::uint32_t kRvaBaseModelDrawModel    = 0x0222E630U; // void uBaseModel::drawModel(uBaseModel*, cDraw*, rModel*, void*, void*)
constexpr std::uint32_t kRvaSMhInstancingV50      = 0x022E2210U; // void sMhInstancing.v50(sMhInstancing*)
constexpr std::uint32_t kRvaNetworkMove           = 0x022ADAE0U; // void sNetwork::move(sNetwork*)
constexpr std::uint32_t kRvaUnitMoveLine          = 0x0221ACE0U; // void sUnit::moveLine(sUnit*, uint32_t lineIdx)
constexpr std::uint32_t kRvaBaseModelMatCb        = 0x022302B0U; // void uBaseModel::setupMaterialConstants(...)
constexpr std::uint32_t kRvaSpeedTreeMatCb        = 0x026DC690U; // void uSpeedTree::setupMaterialConstants(...)
constexpr std::uint32_t kRvaEffEmitterDrawA       = 0x0262DFE0U; // void cEffectEmitter::drawSubA(cDraw*, void*, cEffectEmitter*)
constexpr std::uint32_t kRvaEffEmitterDrawB       = 0x0262E8B0U; // void cEffectEmitter::drawSubB(cDraw*, void*, cEffectEmitter*)
constexpr std::uint32_t kRvaInstancingLightCb     = 0x02231130U; // void uBaseModel::uploadInstanceLightCb(...)
constexpr std::uint32_t kRvaSMhWwiseManagerMove   = 0x01B20030U; // void sMhWwiseManager::move(sMhWwiseManager*)
constexpr std::uint32_t kRvaWwiseQueue1Push       = 0x02650C50U; // uint8_t Queue1::push(Queue1*, cWwiseRequest*)
constexpr std::uint32_t kRvaSMhMainMove           = 0x01AF2B60U; // void sMhMain::move(sMhMain*) — top-of-frame rewind boundary
constexpr std::uint32_t kRvaWwiseQueue1Drain      = 0x02651620U; // void WwiseQueue1::drain(Queue1*) — rewind Wwise pause gate
constexpr std::uint32_t kRvaSMhCameraMove         = 0x01AC42F0U; // void sMhCamera::move(sMhCamera*) — pause/idle shake & RNG gate
constexpr std::uint32_t kRvaSMhRenderUpdateDynRes = 0x0229ED30U; // void sMhRender::updateDynamicResolution(sMhRender*) — freeze dynres during RenderSkip (#480)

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
    // 14: cGUIObjEffect::draw (patchLen=5: push rbp; push rbx; push rsi; push rdi)
    {
        "cGUIObjEffect::draw",
        kRvaGuiObjEffectDraw,
        5U,
        { 0x40, 0x55, 0x53, 0x56, 0x57, 0x48, 0x8D, 0x6C, 0x24, 0xD8, 0x48, 0x81, 0xEC, 0x28, 0x01, 0x00 }
    },
    // 15: sUmbra::shadowCull2 (patchLen=5: mov [rsp+0x18], rbx)
    {
        "sUmbra::shadowCull2",
        kRvaUmbraShadowCull2,
        5U,
        { 0x48, 0x89, 0x5C, 0x24, 0x18, 0x48, 0x89, 0x6C, 0x24, 0x20, 0x56, 0x41, 0x55, 0x41, 0x56, 0x48 }
    },
    // 16: uBaseModel::drawModel (patchLen=5: mov [rsp+0x20], r9)
    {
        "uBaseModel::drawModel",
        kRvaBaseModelDrawModel,
        5U,
        { 0x4C, 0x89, 0x4C, 0x24, 0x20, 0x4C, 0x89, 0x44, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41 }
    },
    // 17: sMhInstancing.v50 (patchLen=5: mov [rsp+0x20], rbx)
    {
        "sMhInstancing.v50",
        kRvaSMhInstancingV50,
        5U,
        { 0x48, 0x89, 0x5C, 0x24, 0x20, 0x57, 0x48, 0x83, 0xEC, 0x30, 0x33, 0xFF, 0x48, 0x89, 0x74, 0x24 }
    },
    // 18: sNetwork::move (patchLen=5: mov [rsp+0x08], rbx)
    {
        "sNetwork::move",
        kRvaNetworkMove,
        5U,
        { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48 }
    },
    // 19: sUnit::moveLine (patchLen=6: push rbp; push rsi; push rdi; push r12)
    {
        "sUnit::moveLine",
        kRvaUnitMoveLine,
        6U,
        { 0x40, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xEC, 0x70 }
    },
    // 20: uBaseModel::setupMaterialConstants (patchLen=5: mov rax,rsp; push rbp; push rdi)
    {
        "uBaseModel::setupMaterialConstants",
        kRvaBaseModelMatCb,
        5U,
        { 0x48, 0x8B, 0xC4, 0x55, 0x57, 0x41, 0x54, 0x48, 0x8D, 0x68, 0x98, 0x48, 0x81, 0xEC, 0x50, 0x01 }
    },
    // 21: uSpeedTree::setupMaterialConstants (patchLen=5: mov [rsp+0x08], rbx)
    {
        "uSpeedTree::setupMaterialConstants",
        kRvaSpeedTreeMatCb,
        5U,
        { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x48 }
    },
    // 22: cEffectEmitter::drawSubA (patchLen=5: mov [rsp+0x08], rcx)
    {
        "cEffectEmitter::drawSubA",
        kRvaEffEmitterDrawA,
        5U,
        { 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x56, 0x41, 0x55, 0x48, 0x8D, 0xAC, 0x24, 0xE0, 0xFE, 0xFF }
    },
    // 23: cEffectEmitter::drawSubB (patchLen=5: mov [rsp+0x08], rcx)
    {
        "cEffectEmitter::drawSubB",
        kRvaEffEmitterDrawB,
        5U,
        { 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x41, 0x54, 0x41, 0x55, 0x48, 0x8D, 0xAC, 0x24, 0x70, 0xFE }
    },
    // 24: uBaseModel::uploadInstanceLightCb (patchLen=5: mov [rsp+0x18], rsi)
    {
        "uBaseModel::uploadInstanceLightCb",
        kRvaInstancingLightCb,
        5U,
        { 0x48, 0x89, 0x74, 0x24, 0x18, 0x57, 0x48, 0x83, 0xEC, 0x20, 0xF6, 0x81, 0xC8, 0x02, 0x00, 0x00 }
    },
    // 25: sMhWwiseManager::move (patchLen=8: push rsi; push r13; sub rsp, 0x68)
    {
        "sMhWwiseManager::move",
        kRvaSMhWwiseManagerMove,
        8U,
        { 0x40, 0x56, 0x41, 0x55, 0x48, 0x83, 0xEC, 0x68, 0x48, 0x89, 0x9C, 0x24, 0x80, 0x00, 0x00, 0x00 }
    },
    // 26: Queue1::push (patchLen=5: mov [rsp+0x10], rbx)
    {
        "Queue1::push",
        kRvaWwiseQueue1Push,
        5U,
        { 0x48, 0x89, 0x5C, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x8B, 0x41, 0x58, 0x48, 0x8B, 0xFA }
    },
    // 27: sMhMain::move (patchLen=9: push rbx; sub rsp, 0x80; 16B CAS, 0 RIP-rel)
    {
        "sMhMain::move",
        kRvaSMhMainMove,
        9U,
        { 0x40, 0x53, 0x48, 0x81, 0xEC, 0x80, 0x00, 0x00, 0x00, 0x48, 0x8B, 0xD9, 0xE8, 0x5F, 0xC6, 0x76 }
    },
    // 28: WwiseQueue1::drain (patchLen=6: push rbx; sub rsp, 0x40; 8B CAS, 0 RIP-rel)
    {
        "WwiseQueue1::drain",
        kRvaWwiseQueue1Drain,
        6U,
        { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x40, 0x8B, 0x41, 0x2C, 0x48, 0x8B, 0xD9, 0x39, 0x41, 0x28, 0x0F }
    },
    // 29: sMhCamera::move (patchLen=7: mov rax, rsp; mov [rax+0x20], rbx; 16B-aligned, 0 RIP-rel)
    {
        "sMhCamera::move",
        kRvaSMhCameraMove,
        7U,
        { 0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x20, 0x55, 0x48, 0x8D, 0x68, 0xB8, 0x48, 0x81, 0xEC, 0x40 }
    },
    // 30: sMhRender::updateDynamicResolution (patchLen=6: push rbx; sub rsp, 0x20; 16B-aligned, 8B CAS, 0 RIP-rel)
    {
        "sMhRender::updateDynamicResolution",
        kRvaSMhRenderUpdateDynRes,
        6U,
        { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x80, 0xB9, 0xF4, 0xB3, 0x07, 0x00, 0x00, 0x48, 0x8B, 0xD9 }
    }
};

// Patch P1 (`cUnit::stampCurFrameDrawnPassMask @ 0x1422290F0`, 16B-aligned):
// Replaces `or [rcx+0x54], eax` with atomic `lock or [rcx+0x54], eax` for safe
// multi-threaded camera passes during `sMhRender::move`.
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
constexpr std::uint32_t kRvaObjColTieBreakRng          = 0x012DF4E9U; // Return RVA of MtRandom::nrand() in 0x1412DEF10
constexpr std::uint32_t kRvaThkUpdateRng               = 0x01339C8CU; // Return RVA of MtRandom::nrand() in cThinkMgr::updateThk @ 0x141339640
constexpr std::uint32_t kRvaIsCommandAllowedA          = 0x01230000U; // bool (cPlayerCommandController*, int cmdId)
constexpr std::uint32_t kRvaUnitGenericMove            = 0x02228F50U; // void cUnit::genericMove(cUnit*)
constexpr std::uint32_t kRvaUnitGenericSetup           = 0x022290B0U; // void cUnit::genericSetup(cUnit*)
constexpr std::uint32_t kRvaUnitOnKill                 = 0x0221B8E0U; // void sUnit::onUnitKill(sUnit*, cUnit*)
constexpr std::uint32_t kRvaMtArrayRemovePtr           = 0x005A32C0U; // void MtArray<void*>::remove(arr*, void*)
constexpr std::uint32_t kRvaMtArrayGrowPtr             = 0x00249B70U; // void MtArray<void*>::reserve(arr*, u32)
constexpr std::uint32_t kRvaMainExecuteJob             = 0x0225E840U; // void sMain::executeJob(sMain*, u32, JobItem*, u32, uintptr_t)
constexpr std::uint32_t kRvaWwiseUpdateThreadWake      = 0x026525D0U; // void cWwiseUpdateThread::wake(cWwiseUpdateThread*)
constexpr std::uint32_t kRvaSCameraMove                = 0x0228EB60U; // void sCamera::move(sCamera*) — pause-aware base camera update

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
inline constexpr std::uint8_t kSCameraMoveProto[12] = {
    0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89
};

constexpr std::uint32_t kRvaConstDegToRad              = 0x02F0FF30U; // float 0.017453292f (PI/180)
constexpr std::uint32_t kRvaConstFloat100              = 0x02F16EC4U; // float 100.0f
constexpr std::uint32_t kRvaMonsterClassTable          = 0x03255990U; // uint32_t[120] (1=Large, 2=Elder, 0=Small)
constexpr std::uint32_t kMonsterClassTableCount        = 120U;

} // namespace tas::addr
