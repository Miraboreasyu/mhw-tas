#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS — Read-Only Animation / SyncBlend Diagnostic POD
//  Kept outside TasTelemetrySnapshot so the 64 KB SHM wire ABI stays intact.
// ============================================================================
#include <cstdint>
#include <type_traits>

namespace tas {

struct TasAnimSlotDiag {
    std::int16_t  motId;          // +0x0A (-1 == 0xFFFF inactive)
    std::uint16_t state;          // +0x0C
    std::uint16_t prevState;      // +0x0E
    std::uint16_t pad0;
    std::uint64_t flags;          // +0x18 (bit16/17 = 0x30000)
    float         startFrame;     // +0x20
    float         overFrame;      // +0x24
    float         prevStep;       // +0x28
    float         weight;         // +0x58
    float         mFrame;         // +0x5C
    float         mPrevFrame;     // +0x60
    float         mFrameMax;      // +0x64
    float         mSpeed;         // +0x6C
    float         mEvalFrame;     // +0x74
    float         mNextFrame;     // +0x78
    float         posDelta[3];    // +0x40..+0x48
    float         prevRootPos[3]; // +0xC0..+0xC8
};
static_assert(std::is_trivially_copyable_v<TasAnimSlotDiag>, "TasAnimSlotDiag must be POD");

struct TasSyncBlendDiag {
    std::uint32_t flags;          // +0x08
    float         segLenA;        // +0x10
    float         segLenB;        // +0x14
    float         segCurA;        // +0x18
    float         segCurB;        // +0x1C
    float         param;          // +0x24
    float         normPrev;       // +0x34
    float         normNext;       // +0x38
    std::uint32_t idx0;           // +0x3C
    std::uint32_t idx1;           // +0x40
    std::uint32_t idx2;           // +0x44
};
static_assert(std::is_trivially_copyable_v<TasSyncBlendDiag>, "TasSyncBlendDiag must be POD");

struct TasAnimDiag {
    std::uint8_t     hasDiag;         // bit0=uPlayer, bit1=animLayer, bit2=animTree
    std::uint8_t     turboActive;
    std::uint8_t     ffMtThreads;
    std::uint8_t     pad0;
    std::uint32_t    f0DispState;
    std::int32_t     f0QuestTicks;
    std::uint32_t    f0WaitTicks;
    std::uint32_t    lastMotId;       // uPlayer + 0x55B8
    std::uint32_t    lastMotOvr;      // uPlayer + 0x55BC
    std::int32_t     bustSet;         // ctrl1 curSet
    std::int32_t     bustId;          // ctrl1 curId
    std::int32_t     actSubMode;      // curAct0 + 0x30
    std::int32_t     actSubPhase;     // curAct0 + 0x34
    std::uint64_t    ctrl0Flags;      // uPlayer + 0x6298
    float            mDeltaSec;       // uPlayer + 0x68
    float            mDeltaFrame;     // uPlayer + 0x6C
    float            slope;           // uPlayer + 0x8E90
    float            motSpeed[3];     // uPlayer + 0xE214..+0xE21C
    float            savedRunPhase;   // uPlayer + 0xEB70

    // cpAnimationTree Layer 0
    std::uint32_t    atCurStateId;    // curState + 0x18 (& 0x1FF) or 0xFFFF
    std::uint32_t    atCurStateFlags; // curState + 0x08
    std::uint32_t    atOldStateId;    // oldState + 0x18 (& 0x1FF) or 0xFFFF
    std::uint32_t    atOldStateFlags; // oldState + 0x08
    float            atElap;          // +0x4B8
    float            atBlendDur;      // +0x4C0

    // cpAnimationLayer global & Layer 0
    float            rootMoveDelta[3];// +0xE250..+0xE258
    std::uint32_t    frameSkip;       // +0xE278
    float            dtAccum;         // +0xE27C
    std::uint32_t    l0ActFlags;      // L0 + 0x08
    std::uint32_t    l0OldFlags;      // L0 + 0x12D8
    std::uint32_t    transFlags;      // L0 + 0x760
    float            transDur;        // L0 + 0x764
    float            transElap;       // L0 + 0x768
    float            transWeight;     // L0 + 0x76C
    float            transSyncPhase;  // L0 + 0x774
    std::uint32_t    transNewIdx;     // L0 + 0x778
    std::uint32_t    transOldIdx;     // L0 + 0x77C

    TasAnimSlotDiag  actSlot[2];      // L0 Active slot 0..1 (+0x30, +0x1E0)
    TasAnimSlotDiag  oldSlot[2];      // L0 Old    slot 0..1 (+0x12F0, +0x14A0)
    TasSyncBlendDiag actSb;           // L0 Active SyncBlend (+0x6F8)
    TasSyncBlendDiag oldSb;           // L0 Old    SyncBlend (+0x24F0)
};
static_assert(std::is_trivially_copyable_v<TasAnimDiag>, "TasAnimDiag must be POD");

} // namespace tas
