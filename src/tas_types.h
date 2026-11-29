#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS Plugin (`rng_tas.dll`) — Core POD Types & Arena
//  Zero `<windows.h>` dependency; shared by runtime, offline tests & Studio.
// ============================================================================
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <type_traits>

namespace tas {

// ---- MHW Internal `sMhPad::cPadInfo` Button Bitmasks (`+0x08..+0x14`) ----
constexpr std::uint32_t kPadBitBack      = 0x00000001U;
constexpr std::uint32_t kPadBitL3        = 0x00000002U;
constexpr std::uint32_t kPadBitR3        = 0x00000004U;
constexpr std::uint32_t kPadBitStart     = 0x00000008U;
constexpr std::uint32_t kPadBitDU        = 0x00000010U;
constexpr std::uint32_t kPadBitDR        = 0x00000020U;
constexpr std::uint32_t kPadBitDD        = 0x00000040U;
constexpr std::uint32_t kPadBitDL        = 0x00000080U;
constexpr std::uint32_t kPadBitLB        = 0x00000100U;
constexpr std::uint32_t kPadBitRB        = 0x00000200U;
constexpr std::uint32_t kPadBitLT        = 0x00000400U;
constexpr std::uint32_t kPadBitRT        = 0x00000800U;
constexpr std::uint32_t kPadBitY         = 0x00001000U;
constexpr std::uint32_t kPadBitB         = 0x00002000U;
constexpr std::uint32_t kPadBitA         = 0x00004000U;
constexpr std::uint32_t kPadBitX         = 0x00008000U;
constexpr std::uint32_t kPadStickDirMask = 0x00FF0000U;

// ---- `cPlayerCommandController` (`+0x18`) 46-Bit Unified Command Mask ----
constexpr std::uint64_t kCmdBitMaskAll = 0x00003FFFFFFFFFFFULL;
constexpr int           kCmdBitDodge   = 2;
constexpr int           kCmdBitItem    = 5;
constexpr int           kCmdBitAtk1    = 6;
constexpr int           kCmdBitAtk2    = 7;
constexpr int           kCmdBitDash    = 8;
constexpr int           kCmdBitSpec    = 9;
constexpr int           kCmdBitAim     = 10;
constexpr int           kCmdBitL3      = 11;
constexpr int           kCmdBitR3      = 12;
constexpr int           kCmdBitUse     = 15;
constexpr int           kCmdBitItem2   = 26;

// ---- Keyboard Shortcut Bar Bit Layout (`F1..F4` + `1..8`) ----
//   bit 0..3  = F1..F4   (shortcut bar palette select)
//   bit 4..11 = 1..8     (shortcut bar item/sheathe-cancel slots)
constexpr std::uint16_t kHotbarBitF1    = static_cast<std::uint16_t>(1U << 0);
constexpr std::uint16_t kHotbarBitF2    = static_cast<std::uint16_t>(1U << 1);
constexpr std::uint16_t kHotbarBitF3    = static_cast<std::uint16_t>(1U << 2);
constexpr std::uint16_t kHotbarBitF4    = static_cast<std::uint16_t>(1U << 3);
constexpr std::uint16_t kHotbarBitK1    = static_cast<std::uint16_t>(1U << 4);
constexpr std::uint16_t kHotbarBitK2    = static_cast<std::uint16_t>(1U << 5);
constexpr std::uint16_t kHotbarBitK3    = static_cast<std::uint16_t>(1U << 6);
constexpr std::uint16_t kHotbarBitK4    = static_cast<std::uint16_t>(1U << 7);
constexpr std::uint16_t kHotbarBitK5    = static_cast<std::uint16_t>(1U << 8);
constexpr std::uint16_t kHotbarBitK6    = static_cast<std::uint16_t>(1U << 9);
constexpr std::uint16_t kHotbarBitK7    = static_cast<std::uint16_t>(1U << 10);
constexpr std::uint16_t kHotbarBitK8    = static_cast<std::uint16_t>(1U << 11);
constexpr std::uint16_t kHotbarFnMask   = 0x000FU;
constexpr std::uint16_t kHotbarNumMask  = 0x0FF0U;
constexpr std::uint16_t kHotbarAllMask  = 0x0FFFU;

// ---- Per-Channel Exact `cPad` Snapshot (cPad[0] gameplay / cPad[1] UI) ----
struct TasPadChannel {
    std::uint32_t on;   // +0x08 mOn  (full 32-bit incl. 0x00FF0000 stick dirs)
    std::uint32_t trg;  // +0x0C mTrg (rising edge)
    std::uint32_t rel;  // +0x10 mRel (falling edge)
    std::uint32_t rep;  // +0x14 mRep (UI auto-repeat)
    float         lx;   // +0x18 Left Stick X [-1..1]
    float         ly;   // +0x1C Left Stick Y [-1..1]
    float         rx;   // +0x20 Right Stick X [-1..1]
    float         ry;   // +0x24 Right Stick Y [-1..1]
    float         lMag; // +0x28 Left Stick magnitude [0..1]
    float         rMag; // +0x2C Right Stick magnitude [0..1]
    float         lt;   // +0x30 Left Trigger [0..1]
    float         rt;   // +0x34 Right Trigger [0..1]
};
static_assert(std::is_trivially_copyable_v<TasPadChannel>, "TasPadChannel must be POD");
static_assert(sizeof(TasPadChannel) == 48, "TasPadChannel must be 48 bytes");

// ---- Full Post-Bind `sMhKeyboard` Action + UI Bitmaps (96 Bytes, POD) ----
// Captures all 102 PL post-bind action IDs (e.g. F/B=25, Space/A=26, LMB/Y=27, E/X=28,
// Q/LB=2, Shift/RB=3, C/LT=4, Ctrl/RT=5, WASD=12..15, F1..F4/1..8=46..57) + 64 UI bits.
struct TasKbmState {
    std::uint32_t plOn[4];    // sMhKeyboard +0x13E0..+0x13EF
    std::uint32_t plTrig[4];  // sMhKeyboard +0x13F0..+0x13FF
    std::uint32_t plRel[4];   // sMhKeyboard +0x1400..+0x140F
    std::uint32_t plRep[4];   // sMhKeyboard +0x1410..+0x141F
    std::uint64_t uiOn;       // sMhKeyboard +0x26C8
    std::uint64_t uiTrig;     // sMhKeyboard +0x26D0
    std::uint64_t uiRel;      // sMhKeyboard +0x26D8
    std::uint64_t uiRep;      // sMhKeyboard +0x26E0
};
static_assert(std::is_trivially_copyable_v<TasKbmState>, "TasKbmState must be POD");
static_assert(sizeof(TasKbmState) == 96, "TasKbmState must be 96 bytes");

// ---- Full `sMhMouse` PL + UI Button & Wheel Block (40 Bytes, POD) ----
struct TasMouseState {
    std::int32_t  plWheel;    // sMhMouse +0x17C
    std::uint32_t plOn;       // sMhMouse +0x180
    std::uint32_t plTrig;     // sMhMouse +0x188
    std::uint32_t plRel;      // sMhMouse +0x18C
    std::uint32_t plRep;      // sMhMouse +0x194
    std::int32_t  uiWheel;    // sMhMouse +0x104
    std::uint32_t uiOn;       // sMhMouse +0x108
    std::uint32_t uiTrig;     // sMhMouse +0x110
    std::uint32_t uiRel;      // sMhMouse +0x114
    std::uint32_t uiRep;      // sMhMouse +0x118
};
static_assert(std::is_trivially_copyable_v<TasMouseState>, "TasMouseState must be POD");
static_assert(sizeof(TasMouseState) == 40, "TasMouseState must be 40 bytes");

enum TasFrameFlags : std::uint8_t {
    kTasFrameFlagNone       = 0,
    kTasFrameFlagHasPad0    = 1U << 0, // pad[0] (gameplay cPad) active
    kTasFrameFlagHasPad1    = 1U << 1, // pad[1] (UI/radial cPad) active
    kTasFrameFlagHasCmdCtrl = 1U << 2, // cmdButtons + cmdLx..Ry active
    kTasFrameFlagHasCam     = 1U << 3, // camPitch / camYaw override active
    kTasFrameFlagHasKbm     = 1U << 4, // kbmHotbar* active
    kTasFrameFlagAutoEdges  = 1U << 5, // Edges synthesized from consecutive `on` masks
    kTasFrameFlagHasKbmFull = 1U << 6, // full TasKbmState (102 PL + 64 UI + activeDevice) active
    kTasFrameFlagHasMouse   = 1U << 7, // full TasMouseState (PL + UI buttons/wheel) active
};

// ---- Single-Frame TAS Input POD (280 Bytes, 8-Byte Aligned) ----
struct alignas(8) TasFrame {
    TasPadChannel pad[2];         // [0x00..0x5F] cPad[0] (gameplay) & cPad[1] (UI/radial)
    std::uint64_t cmdButtons;     // [0x60..0x67] cPlayerCommandController+0x18 (bits 0..45)
    float         cmdLx;          // [0x68..0x6B] cPlayerCommandController+0x20
    float         cmdLy;          // [0x6C..0x6F] cPlayerCommandController+0x24
    float         cmdRx;          // [0x70..0x73] cPlayerCommandController+0x28
    float         cmdRy;          // [0x74..0x77] cPlayerCommandController+0x2C
    float         camPitch;       // [0x78..0x7B] uMhCamera force-sync pitch (+0xA08)
    float         camYaw;         // [0x7C..0x7F] uMhCamera force-sync yaw (+0xA0C)
    std::uint16_t kbmHotbarOn;    // [0x80..0x81] bit 0..3 = F1..F4, bit 4..11 = 1..8
    std::uint16_t kbmHotbarTrig;  // [0x82..0x83] rising edge for F1..F4 + 1..8
    std::uint16_t kbmHotbarRel;   // [0x84..0x85] falling edge for F1..F4 + 1..8
    std::uint16_t kbmHotbarRep;   // [0x86..0x87] repeat mask for F1..F4 + 1..8
    std::uint8_t  hasCamOverride; // [0x88] 1 = write native cam+0xA08/+0xA0C/+0xA10=1
    std::uint8_t  flags;          // [0x89] TasFrameFlags bitmask
    std::uint8_t  activeDevice;   // [0x8A] sMhKeyboard+0x2C20 (0=pad, 1=kbm)
    std::uint8_t  reserved[5];    // [0x8B..0x8F] explicit zero padding
    TasKbmState   kbm;            // [0x90..0xEF] full 102-action PL + 64-bit UI KBM bitmaps
    TasMouseState mouse;          // [0xF0..0x117] full PL + UI mouse buttons & wheel
};
static_assert(std::is_trivially_copyable_v<TasFrame>, "TasFrame must be trivially copyable POD");
static_assert(sizeof(TasFrame) == 280, "TasFrame must be 280 bytes");

inline bool TasKbmStateEqual(const TasKbmState& a, const TasKbmState& b) noexcept {
    return std::memcmp(&a, &b, sizeof(TasKbmState)) == 0;
}

inline bool TasKbmStatePlAny(const TasKbmState& k) noexcept {
    for (int i = 0; i < 4; ++i) {
        if ((k.plOn[i] | k.plTrig[i] | k.plRel[i] | k.plRep[i]) != 0U) return true;
    }
    return false;
}

inline bool TasKbmStateUiAny(const TasKbmState& k) noexcept {
    return (k.uiOn | k.uiTrig | k.uiRel | k.uiRep) != 0ULL;
}

inline bool TasMouseStateEqual(const TasMouseState& a, const TasMouseState& b) noexcept {
    return std::memcmp(&a, &b, sizeof(TasMouseState)) == 0;
}

inline bool TasMouseStatePlAny(const TasMouseState& m) noexcept {
    return m.plWheel != 0 || (m.plOn | m.plTrig | m.plRel | m.plRep) != 0U;
}

inline bool TasMouseStateUiAny(const TasMouseState& m) noexcept {
    return m.uiWheel != 0 || (m.uiOn | m.uiTrig | m.uiRel | m.uiRep) != 0U;
}

inline bool FloatBitsExactEqual(float a, float b) noexcept {
    if (a == 0.0f && b == 0.0f) return true; // Canonicalize -0.0f == +0.0f
    std::uint32_t ua = 0U, ub = 0U;
    std::memcpy(&ua, &a, sizeof(ua));
    std::memcpy(&ub, &b, sizeof(ub));
    return ua == ub;
}

inline bool TasPadChannelBitExactEqual(const TasPadChannel& a, const TasPadChannel& b) noexcept {
    if (a.on != b.on || a.trg != b.trg || a.rel != b.rel || a.rep != b.rep) return false;
    return FloatBitsExactEqual(a.lx, b.lx) && FloatBitsExactEqual(a.ly, b.ly) &&
           FloatBitsExactEqual(a.rx, b.rx) && FloatBitsExactEqual(a.ry, b.ry) &&
           FloatBitsExactEqual(a.lMag, b.lMag) && FloatBitsExactEqual(a.rMag, b.rMag) &&
           FloatBitsExactEqual(a.lt, b.lt) && FloatBitsExactEqual(a.rt, b.rt);
}

inline bool TasFrameBitExactEqual(const TasFrame& a, const TasFrame& b) noexcept {
    if (!TasPadChannelBitExactEqual(a.pad[0], b.pad[0])) return false;
    if (!TasPadChannelBitExactEqual(a.pad[1], b.pad[1])) return false;
    if (a.cmdButtons != b.cmdButtons) return false;
    if (a.kbmHotbarOn != b.kbmHotbarOn || a.kbmHotbarTrig != b.kbmHotbarTrig ||
        a.kbmHotbarRel != b.kbmHotbarRel || a.kbmHotbarRep != b.kbmHotbarRep) return false;
    if (a.hasCamOverride != b.hasCamOverride || a.flags != b.flags || a.activeDevice != b.activeDevice) return false;
    if (!TasKbmStateEqual(a.kbm, b.kbm)) return false;
    if (!TasMouseStateEqual(a.mouse, b.mouse)) return false;
    if (!FloatBitsExactEqual(a.cmdLx, b.cmdLx) || !FloatBitsExactEqual(a.cmdLy, b.cmdLy) ||
        !FloatBitsExactEqual(a.cmdRx, b.cmdRx) || !FloatBitsExactEqual(a.cmdRy, b.cmdRy)) return false;
    if (a.hasCamOverride != 0) {
        if (!FloatBitsExactEqual(a.camPitch, b.camPitch) || !FloatBitsExactEqual(a.camYaw, b.camYaw)) return false;
    }
    return true;
}

inline bool TasPadChannelEqual(const TasPadChannel& a, const TasPadChannel& b, float eps = 1e-5f) noexcept {
    if (a.on != b.on || a.trg != b.trg || a.rel != b.rel || a.rep != b.rep) return false;
    auto feq = [eps](float x, float y) noexcept { return std::fabs(x - y) <= eps; };
    return feq(a.lx, b.lx) && feq(a.ly, b.ly) &&
           feq(a.rx, b.rx) && feq(a.ry, b.ry) &&
           feq(a.lMag, b.lMag) && feq(a.rMag, b.rMag) &&
           feq(a.lt, b.lt) && feq(a.rt, b.rt);
}

inline bool TasFrameEqual(const TasFrame& a, const TasFrame& b, float eps = 1e-5f) noexcept {
    if (!TasPadChannelEqual(a.pad[0], b.pad[0], eps)) return false;
    if (!TasPadChannelEqual(a.pad[1], b.pad[1], eps)) return false;
    if (a.cmdButtons != b.cmdButtons) return false;
    if (a.kbmHotbarOn != b.kbmHotbarOn || a.kbmHotbarTrig != b.kbmHotbarTrig ||
        a.kbmHotbarRel != b.kbmHotbarRel || a.kbmHotbarRep != b.kbmHotbarRep) return false;
    if (a.hasCamOverride != b.hasCamOverride || a.flags != b.flags || a.activeDevice != b.activeDevice) return false;
    if (!TasKbmStateEqual(a.kbm, b.kbm)) return false;
    if (!TasMouseStateEqual(a.mouse, b.mouse)) return false;
    auto feq = [eps](float x, float y) noexcept { return std::fabs(x - y) <= eps; };
    if (!feq(a.cmdLx, b.cmdLx) || !feq(a.cmdLy, b.cmdLy) ||
        !feq(a.cmdRx, b.cmdRx) || !feq(a.cmdRy, b.cmdRy)) return false;
    if (a.hasCamOverride != 0) {
        if (!feq(a.camPitch, b.camPitch) || !feq(a.camYaw, b.camYaw)) return false;
    }
    return true;
}

// ============================================================================
//  Compact 64-Byte Per-Frame Desync Fingerprint (`.fp.bin`, matches #8 §4)
// ============================================================================

constexpr std::uint32_t kFpFlagHasEm013         = 1U << 0;
constexpr std::uint32_t kFpFlagEmHeadTenderized = 1U << 1;
constexpr std::uint32_t kFpFlagEmPhaseShift     = 2U;        // bits 2..3: emPhase (0..2)
constexpr std::uint32_t kFpFlagEmPhaseMask      = 0x3U << 2;
constexpr std::uint32_t kFpFlagEmFinalMode      = 1U << 4;
constexpr std::uint32_t kFpFlagEmHeadBreakShift = 5U;        // bits 5..6: emHeadBreakCnt (0..2)
constexpr std::uint32_t kFpFlagEmHeadBreakMask  = 0x3U << 5;
constexpr std::uint32_t kFpFlagGsChargeLvShift  = 7U;        // bits 7..9: gsChargeLv (0..3)
constexpr std::uint32_t kFpFlagGsChargeLvMask   = 0x7U << 7;
constexpr std::uint32_t kFpFlagHitstopShift     = 10U;       // bits 10..12: plHitstopState + 1 (0..3)
constexpr std::uint32_t kFpFlagHitstopMask      = 0x7U << 10;
constexpr std::uint32_t kFpFlagPlDefInvuln      = 1U << 13;

struct alignas(8) TasDesyncFingerprint {
    std::uint32_t frame;          // [0x00] TAS frame index (0..N)
    std::uint32_t flags;          // [0x04] kFpFlag* bitfield

    // Player (uPlayer via sPlayer::getMainPlayer; uWp00 = *(pl + 0x76B0))
    float         plPos[3];       // [0x08] *(float[3]*)(pl + 0x160)
    std::uint16_t plActSet;       // [0x14] *(i32*)(pl + 0x61C8 + 0xAC)
    std::uint16_t plActId;        // [0x16] *(i32*)(pl + 0x61C8 + 0xB0)
    float         plActTime;      // [0x18] *(float*)(curAct + 0x08)
    std::uint16_t plSharpness;    // [0x1C] *(i32*)(uWp00 + 0x20F8)
    std::uint16_t gsChargeQ;      // [0x1E] (u16)(*(float*)(uWp00 + 0x2350) * 100.0f)

    // Fatalis uEm013 (mEmId == 0x65 at em + 0x12280)
    float         emPos[3];       // [0x20] *(float[3]*)(em + 0x160)
    float         emCurHp;        // [0x2C] *(float*)(*(em + 0x7670) + 0x64)
    float         emHeadBreakHp;  // [0x30] breakable part (baseGrp==0) curBreakHp (+0x10)
    std::uint16_t emActId;        // [0x34] *(i32*)(em + 0x61C8 + 0xB0)
    std::uint16_t emActTimeQ;     // [0x36] (u16)(emActTime * 100.0f)

    // Semantic RNG Cursor & Exact State Digest
    std::uint16_t thkSeq;         // [0x38] rng_thk decision cursor
    std::uint16_t critSeq;        // [0x3A] rng_crit roll cursor
    std::uint32_t stateHash32;    // [0x3C] FNV-1a(bytes 0x04..0x3B + plQuat + emQuat + headFlinchHp
                                  //        + plStamina + frostcraftGauge + emHeadBreakCnt)
};
static_assert(std::is_trivially_copyable_v<TasDesyncFingerprint>, "TasDesyncFingerprint must be POD");
static_assert(sizeof(TasDesyncFingerprint) == 64, "TasDesyncFingerprint must be exactly 64 bytes");
static_assert(offsetof(TasDesyncFingerprint, plPos) == 0x08, "plPos offset mismatch");
static_assert(offsetof(TasDesyncFingerprint, emPos) == 0x20, "emPos offset mismatch");
static_assert(offsetof(TasDesyncFingerprint, thkSeq) == 0x38, "thkSeq offset mismatch");
static_assert(offsetof(TasDesyncFingerprint, stateHash32) == 0x3C, "stateHash32 offset mismatch");

inline std::uint32_t PackFingerprintFlags(bool hasEm013,
                                          bool emHeadTenderized,
                                          std::int32_t emPhase,
                                          bool emFinalMode,
                                          std::int32_t emHeadBreakCnt,
                                          std::int32_t gsChargeLv,
                                          std::int32_t plHitstopState,
                                          bool plDefInvuln) noexcept {
    std::uint32_t f = 0U;
    if (hasEm013)         f |= kFpFlagHasEm013;
    if (emHeadTenderized) f |= kFpFlagEmHeadTenderized;
    if (emPhase >= 0)     f |= (static_cast<std::uint32_t>(emPhase) & 0x3U) << kFpFlagEmPhaseShift;
    if (emFinalMode)      f |= kFpFlagEmFinalMode;
    if (emHeadBreakCnt >= 0) {
        f |= (static_cast<std::uint32_t>(emHeadBreakCnt) & 0x3U) << kFpFlagEmHeadBreakShift;
    }
    if (gsChargeLv >= 0) {
        f |= (static_cast<std::uint32_t>(gsChargeLv) & 0x7U) << kFpFlagGsChargeLvShift;
    }
    const std::int32_t hsEncoded = (plHitstopState < -1) ? 0 : ((plHitstopState > 6) ? 7 : (plHitstopState + 1));
    f |= (static_cast<std::uint32_t>(hsEncoded) & 0x7U) << kFpFlagHitstopShift;
    if (plDefInvuln) f |= kFpFlagPlDefInvuln;
    return f;
}

// ---- Desync Cause Classification & Diff Result ----
enum class TasDesyncCause : std::uint8_t {
    None               = 0,
    FrameIndexMismatch = 1,
    InputOrCamera      = 2, // plPos / plActSet / plActId / plActTime / gsChargeQ / player flags
    RngOrThk           = 3, // thkSeq or emActId
    CritOrHitbox       = 4, // critSeq / emCurHp / emHeadBreakHp / plSharpness on matching actions
    PreAnchorCampDrift = 5, // emPos / emActTimeQ drift before/without player or RNG mismatch
    HashOnlySubtle     = 6  // All unpacked fields match; sub-field digest (quat/flinch/stam/frost) differs
};

enum TasFpDiffBit : std::uint32_t {
    kFpDiffNone          = 0U,
    kFpDiffFrame         = 1U << 0,
    kFpDiffFlags         = 1U << 1,
    kFpDiffPlPos         = 1U << 2,
    kFpDiffPlAct         = 1U << 3,
    kFpDiffPlActTime     = 1U << 4,
    kFpDiffSharpness     = 1U << 5,
    kFpDiffGsCharge      = 1U << 6,
    kFpDiffEmPos         = 1U << 7,
    kFpDiffEmHp          = 1U << 8,
    kFpDiffEmHeadBreakHp = 1U << 9,
    kFpDiffEmAct         = 1U << 10,
    kFpDiffEmActTime     = 1U << 11,
    kFpDiffThkSeq        = 1U << 12,
    kFpDiffCritSeq       = 1U << 13,
    kFpDiffStateHash     = 1U << 14
};

struct alignas(8) TasFingerprintDiff {
    TasDesyncFingerprint expected{};
    TasDesyncFingerprint actual{};
    std::uint32_t        frame    = 0U;
    std::uint32_t        diffMask = kFpDiffNone;
    bool                 diverged = false;
    TasDesyncCause       cause    = TasDesyncCause::None;
    std::uint8_t         pad0[6]{};
    char                 message[256]{};
};
static_assert(sizeof(TasFingerprintDiff) == 400, "TasFingerprintDiff expected size 400B");

// ============================================================================
//  Read-Only Emote / Turn / Camera IIR / sMain Clock Diagnostics (#116/#117)
//  Strictly read-only diagnostic payload; NEVER hashed into stateHash32.
// ============================================================================

struct TasEmoteCamDiag {
    std::uint64_t wallMs;              // sMhMain + 0x38
    std::uint32_t emoteId;             // uPlayer + 0x13CC0
    std::uint32_t aimMode;             // uPlayer + 0x128F0
    std::uint32_t slerpMode;           // uPlayer + 0xDF70
    std::uint32_t wallFrame;           // sMhMain + 0x50
    std::uint32_t threadNum;           // sMhMain + 0xCC
    std::uint8_t  turnActive;          // uPlayer + 0xB228
    std::uint8_t  hasDiag;             // bit0=plDiag, bit1=camDiag, bit2=mainDiag
    std::uint8_t  pad0[2];
    float         turnAngleDeg;        // uPlayer + 0xB220
    float         turnAppliedDeg;      // uPlayer + 0xB224
    float         aimPosA[3];          // uPlayer + 0x7D30
    float         aimPosB[3];          // uPlayer + 0x7D40
    float         camEyePos[3];        // uMhCamera + 0x150
    float         camLookAt[3];        // uMhCamera + 0x170
    float         camFwd[3];           // uMhCamera + 0x330
    float         camSmoothTarget[3];  // uMhCamera + 0x3B0
    float         camShoulderOffset;   // uMhCamera + 0xF74 (#214/#215)
    std::uint32_t camDtRingIdx;        // uMhCamera + 0x1370 (#214/#215)
    float         camStartEye[3];      // uMhCamera + 0x480..+0x488 (#228/#229)
    float         camEyeLerpT;         // uMhCamera + 0x4A0 (#228/#229)
    float         camProxOff[3];       // uMhCamera + 0x7B0..+0x7B8 (#228/#229)
    float         camSpringPos[3];     // uMhCamera + 0x1700..+0x1708 (#228/#229)
    float         camWorldOff[3];      // uMhCamera + 0x560..+0x568 (#228/#229)
    std::uint32_t pad1;                // explicit 8-byte tail alignment
};
static_assert(std::is_trivially_copyable_v<TasEmoteCamDiag>, "TasEmoteCamDiag must be POD");

// ============================================================================
//  MHW:I 15.23 `PlMotionInput` Granular Cancel & Pre-Input Buffer Bitmasks
//  Verified against `PlCommandToInputFlagMapping @ 0x143EEABF0` & GS `uWp00`:
//    - Every command maps to adjacent bits `(bufBit = table[cmd]-1, execBit = table[cmd])`
//    - `bit 202 (0xCA)` = All Pre-Input Buffers Open; `bit 203 (0xCB)` = All Cancel/Exec Open
//    - `bit 204 (0xCC)` = GS Charge Hold / Follow-up Gate (`0x140F0DCAA`)
//    - `bit 210 (0xD2)` = GS Charge Turn / Aim Window (`0x140F0D60F`)
// ============================================================================

enum TasCancelMask : std::uint32_t {
    kCancelMaskNone       = 0U,
    kCancelMaskChargeY    = 1U << 0,  // Primary Attack / Next Charge (Y / LMB): exec 17..29 odd | buf 16..28 even
    kCancelMaskTackleB    = 1U << 1,  // Secondary Attack / Tackle / Wide Slash (B / RMB): exec 31..43 odd | buf 30..42 even
    kCancelMaskRollA      = 1U << 2,  // Dodge / Roll / Hop (A / Space): exec 9,11,13,15 | buf 8,10,12,14
    kCancelMaskSlinger    = 1U << 3,  // Slinger Burst / Aim Combo (LT / L2): exec 209 (0xD1) | buf 208 (0xD0)
    kCancelMaskGuardRT    = 1U << 4,  // Guard / Special (RT / R2): exec 45..57 odd | buf 44..56 even
    kCancelMaskSheatheRB  = 1U << 5,  // Sheathe / Dash / Item (RB / X): exec 3,7 | buf 2,6
    kCancelMaskYB         = 1U << 6,  // Rising Slash / Kick (Y+B): exec 59..71 odd | buf 58..70 even
    kCancelMaskMove       = 1U << 7,  // Walk / Move recovery (L-Stick): exec 5 | buf 4
    kCancelMaskChargeTurn = 1U << 8,  // GS Charge aim/turn window (PlMotionInput bit 210 / 0xD2)
    kCancelMaskChargeHold = 1U << 9,  // GS Charge hold / follow-up gate (PlMotionInput bit 204 / 0xCC)
    kCancelMaskWildcard   = 1U << 10, // Wildcard bit 203 (0xCB, all exec) or bit 202 (0xCA, all buf)
    kCancelMaskAllCombat  = kCancelMaskChargeY | kCancelMaskTackleB | kCancelMaskRollA |
                            kCancelMaskSlinger | kCancelMaskGuardRT | kCancelMaskSheatheRB |
                            kCancelMaskYB | kCancelMaskMove
};

inline void DecodePlMotionInputMasks(const std::uint32_t flags[2][8],
                                     std::uint8_t commandRestrictFlag,
                                     std::uint32_t& outExecMask,
                                     std::uint32_t& outBufMask) noexcept {
    // Verified in `isCommandAllowedA/B` (0x141230000 / 0x141230070):
    //   restrictFlag == 0 -> primary track `PlMotionInput[0]`
    //   restrictFlag != 0 -> restricted/layer track `PlMotionInput[1]`
    const std::uint32_t* w = (commandRestrictFlag != 0U) ? flags[1] : flags[0];
    std::uint32_t execMask = kCancelMaskNone;
    std::uint32_t bufMask  = kCancelMaskNone;

    // Wildcards: bit 203 (0xCB = word 6 bit 11) = all exec, bit 202 (0xCA = word 6 bit 10) = all buf
    if ((w[6] & (1U << 11)) != 0U) execMask |= kCancelMaskAllCombat | kCancelMaskWildcard;
    if ((w[6] & (1U << 10)) != 0U) bufMask  |= kCancelMaskAllCombat | kCancelMaskWildcard;

    // Primary Attack / Next Charge (Y / LMB): cmd 0x19..0x1F -> exec 17,19,21,23,25,27,29 | buf 16..28 even
    if ((w[0] & 0x2AAA0000U) != 0U) execMask |= kCancelMaskChargeY;
    if ((w[0] & 0x15550000U) != 0U) bufMask  |= kCancelMaskChargeY;

    // Secondary Attack / Tackle / Wide Slash (B / RMB): cmd 0x20..0x26 -> exec 31,33..43 odd | buf 30,32..42 even
    if (((w[0] & 0x80000000U) != 0U) || ((w[1] & 0x00000AAAU) != 0U)) execMask |= kCancelMaskTackleB;
    if (((w[0] & 0x40000000U) != 0U) || ((w[1] & 0x00000555U) != 0U)) bufMask  |= kCancelMaskTackleB;

    // Dodge / Roll / Hop / Dash-Dodge (A / Space): cmd 0x11..0x18 -> exec 9,11,13,15 | buf 8,10,12,14
    if ((w[0] & 0x0000AA00U) != 0U) execMask |= kCancelMaskRollA;
    if ((w[0] & 0x00005500U) != 0U) bufMask  |= kCancelMaskRollA;

    // Slinger Burst / Aim Combo (LT / L2): cmd 0x09..0x10 -> exec 209 (0xD1 = w6<<17) | buf 208 (0xD0 = w6<<16)
    if ((w[6] & (1U << 17)) != 0U) execMask |= kCancelMaskSlinger;
    if ((w[6] & (1U << 16)) != 0U) bufMask  |= kCancelMaskSlinger;

    // Guard / Special (RT / R2): cmd 0x27..0x2D -> exec 45..57 odd (w1 bits 13..25 odd) | buf 44..56 even
    if ((w[1] & 0x02AAA000U) != 0U) execMask |= kCancelMaskGuardRT;
    if ((w[1] & 0x01555000U) != 0U) bufMask  |= kCancelMaskGuardRT;

    // Sheathe / Dash / Item (RB / X): cmd 0x06..0x08 -> exec 3,7 | buf 2,6
    if ((w[0] & 0x00000088U) != 0U) execMask |= kCancelMaskSheatheRB;
    if ((w[0] & 0x00000044U) != 0U) bufMask  |= kCancelMaskSheatheRB;

    // Rising Slash / Kick (Y+B): cmd 0x2E..0x34 -> exec 59,61,63 (w1 27,29,31) + 65,67,69,71 (w2 1,3,5,7)
    if (((w[1] & 0xA8000000U) != 0U) || ((w[2] & 0x000000AAU) != 0U)) execMask |= kCancelMaskYB;
    if (((w[1] & 0x54000000U) != 0U) || ((w[2] & 0x00000055U) != 0U)) bufMask  |= kCancelMaskYB;

    // Move / Walk recovery (L-Stick): cmd 0x02..0x05 -> exec 5 | buf 4
    if ((w[0] & (1U << 5)) != 0U) execMask |= kCancelMaskMove;
    if ((w[0] & (1U << 4)) != 0U) bufMask  |= kCancelMaskMove;

    // GS-direct PlMotionInput[0] flags (`0x140F0D60F` bit 0xD2 = ChargeTurn, `0x140F0DCAA` bit 0xCC = ChargeHold)
    if ((flags[0][6] & (1U << 18)) != 0U) execMask |= kCancelMaskChargeTurn;
    if ((flags[0][6] & (1U << 12)) != 0U) execMask |= kCancelMaskChargeHold;

    outExecMask = execMask;
    outBufMask  = bufMask;
}

// ============================================================================
//  Universal Monster Part Flinch & Break Telemetry PODs (All uEnemy Monsters)
//  Verified against `cEmDamageCheck` (em+0x14520) & `cEmPartsBreakCtrl` (+0x1CD70)
// ============================================================================

constexpr std::uint32_t kTasMaxMonsterParts = 16U;

struct TasPartFlinchInfo {
    float         curHp;       // DamageGroupParam[i] + 0x10
    float         maxHp;       // DamageGroupParam[i] + 0x0C
    std::int32_t  flinchCount; // DamageGroupParam[i] + 0x18 (exact actual flinch count, inc @ 0x141683113)
    float         tenderRemSec;// Active cEmScar tenderize remaining seconds for group i (0 if none)
    std::uint8_t  enabled;     // DamageGroupParam[i] + 0x1C
    std::uint8_t  tenderized;  // 1 if active wound covers group i
    std::uint8_t  pad[2];
};
static_assert(std::is_trivially_copyable_v<TasPartFlinchInfo>, "TasPartFlinchInfo must be POD");
static_assert(sizeof(TasPartFlinchInfo) == 20, "TasPartFlinchInfo expected 20 bytes");

struct TasPartBreakInfo {
    std::int32_t  breakId;     // DamageBreakParts + 0x08 (0..15, matches cEmPartsBreakCtrl+0x150[breakId])
    std::int32_t  groupIdx;    // Associated DamageGroupParam index (0..15, or -1 if unlinked)
    float         curHp;       // Remaining HP until next break (accounts for reqDepl * maxHp)
    float         maxHp;       // Full HP per break cycle (e.g. 13500 for Fatalis Head)
    std::uint16_t breakCount;  // Completed breaks (max(cEmPartsBreakCtrl+0x150[breakId], brk.curBreakCount))
    std::uint16_t maxBreaks;   // Max break count (DamageBreakParts + 0x0C, 0 = unlimited)
    std::uint8_t  reqDepl;     // Required depletions per break (DamageBreakParts + 0x18)
    std::uint8_t  isSubPart;   // 0 = Main DamageGroupParam, 1 = Sub-part DamageSubPart
    std::uint8_t  enabled;     // 1 = enabled
    std::uint8_t  exhausted;   // 1 = maxBreaks > 0 && breakCount >= maxBreaks
};
static_assert(std::is_trivially_copyable_v<TasPartBreakInfo>, "TasPartBreakInfo must be POD");
static_assert(sizeof(TasPartBreakInfo) == 24, "TasPartBreakInfo expected 24 bytes");

// ============================================================================
//  Rich Live Telemetry Snapshot (GS uWp00 + Universal uEnemy / Fatalis uEm013)
// ============================================================================

struct TasTelemetrySnapshot {
    std::uint32_t  frame;
    std::uint16_t  thkSeq;
    std::uint16_t  critSeq;

    // ---- Player & Greatsword (`uPlayer`, `uWp00`) ----
    std::uint8_t   hasPlayer;
    std::uint8_t   hasGsWeapon;
    std::uint8_t   hasCamera;
    std::uint8_t   hasFatalis;          // 1 when primary target monster is Fatalis (mEmId == 0x65)
    std::uint8_t   hasHeadBone;
    std::uint8_t   cancelOpen;          // Non-zero when any combat cancel/derive EXEC window is open
    std::uint8_t   gsTcsExFlag;         // uWp00 + 0x23F7 (TCS-Ex empowered flag)
    std::uint8_t   motionCommonNoHit;   // *(uPlayer + 0xE470) + 0x08 bit 26

    std::uint8_t   isInvuln;            // DefFlags & 0x18000000 || evadeFrames>0 || noHitSec>0 || motionCommonNoHit
    std::uint8_t   isHyperArmor;        // DefFlags & 0x01800000 || hyperArmorSec>0 || Rocksteady
    std::uint8_t   isSuperArmor;        // DefFlags & 0x00400000 || superArmorSec>0
    std::uint8_t   isTackle;            // cSpiritTackle / cSpiritTackle2 active
    std::uint8_t   emHeadTenderized;    // Active wound matching baseGrp==0
    std::uint8_t   commandRestrictFlag; // uPlayer + 0xE44C (0 = primary PlMotionInput[0], !=0 = restricted [1])
    std::uint8_t   hasMonster;          // 1 when ANY alive large monster (`uEnemy`) is tracked
    std::uint8_t   emPartFlinchCount;   // Active entries in emPartsFlinch[0..15]

    std::uintptr_t uPlayerPtr;
    std::uintptr_t uWpPtr;
    std::uintptr_t emPtr;

    float          plPos[3];            // uPlayer + 0x160
    float          plQuat[4];           // uPlayer + 0x170
    float          plForward[3];        // uPlayer + 0x230
    float          plCamHorizFwd[3];    // uPlayer + 0x7DC0

    std::int32_t   plActState;          // uPlayer + 0x61C8 + 0xA8
    std::int32_t   plActSet;            // uPlayer + 0x61C8 + 0xAC
    std::int32_t   plActId;             // uPlayer + 0x61C8 + 0xB0
    float          plActTime;           // curAct + 0x08

    float          plCurHp;             // *(uPlayer + 0x7630) + 0x64
    float          plMaxHp;             // *(uPlayer + 0x7630) + 0x60
    float          plCurStamina;        // cpStaminaController + 0x6C
    float          plMaxStamina;        // cpStaminaController + 0x74

    // Greatsword `uWp00` (`*(uPlayer + 0x76B0)`)
    std::int32_t   gsChargeLevel;       // uWp00 + 0x2358 (0..3)
    float          gsChargeTimer;       // uWp00 + 0x2350
    float          gsOverchargeTime;    // uWp00 + 0x2354
    std::int32_t   gsChargeType;        // uWp00 + 0x2364 (-1=none, 0=CS, 1=SCS, 2=TCS)
    std::int32_t   gsAuraLevel;         // uWp00 + 0x2368 (0/1/2 red SCS/TCS aura)
    std::int32_t   plSharpness;         // uWp00 + 0x20F8

    // `PlMotionInput[2]` (`*(uPlayer + 0xE480)`, stride 0x60, +0x08 `uint32_t[8]`)
    std::uint32_t  motionInputFlags[2][8];
    std::uint32_t  cancelExecMask;      // Decoded TasCancelMask for immediate Execute/Cancel windows
    std::uint32_t  cancelBufMask;       // Decoded TasCancelMask for Pre-Input Buffer (先行入力) windows

    // Hitstop (`uPlayer + 0xB2E0..+0xB314`)
    std::int32_t   hitstopState;        // -1=off, 0=pre (full freeze), 1=ramp (ease-out), 2=post (1.0x speed cooldown)
    float          hitstopPre;          // +0xB310 (60Hz ticks)
    float          hitstopRampCur;      // +0xB304 (60Hz ticks)
    float          hitstopRampDur;      // +0xB308 (60Hz ticks)
    float          hitstopPost;         // +0xB314 (60Hz ticks, scale already 1.0f)
    float          hitstopScale;        // +0xB2F8
    float          hitstopRemainingFrames;     // True freeze/slowdown remaining frames at active FPS (excludes Post!)
    float          hitstopPostRemainingFrames; // Post-hitstop cooldown remaining frames at active FPS

    // Frostcraft (`*(uPlayer + 0x7D20)`)
    float          frostcraftGauge;     // +0x788 (0..100)
    std::int32_t   frostcraftTier;      // +0x78C (0..3)

    // Defense / i-Frame / Hyper-Armor / Mantle
    std::uint32_t  defFlags;            // uPlayer + 0x8948
    std::uint32_t  guardFlags;          // uPlayer + 0x894C
    std::uint32_t  counterFlags;        // uPlayer + 0x8950
    std::uint32_t  defFlagsLatch;       // uPlayer + 0x8978
    std::uint32_t  guardFlagsLatch;     // uPlayer + 0x897C
    std::uint32_t  counterFlagsLatch;   // uPlayer + 0x8980
    float          superArmorSec;       // uPlayer + 0xE158
    float          hyperArmorSec;       // uPlayer + 0xE15C
    float          noHitSec;            // uPlayer + 0xE164
    float          evadeIframeFrames;   // uPlayer + 0xE168
    std::int32_t   activeMantleId;      // *(uPlayer + 0x14F8) + 0xE04 (3 = Rocksteady)

    // Camera
    float          camPitch;            // uMhCamera + 0x998
    float          camYaw;              // uMhCamera + 0x99C
    float          camEyePos[3];        // uMhCamera + 0x150
    float          camLookAtPos[3];     // uMhCamera + 0x170

    // ---- Fatalis `uEm013` (`mEmId == 101 == 0x65` at `em + 0x12280`) ----
    std::uint32_t  emMonsterId;
    float          emPos[3];            // em + 0x160
    float          emQuat[4];           // em + 0x170
    float          emCurHp;             // *(em + 0x7670) + 0x64
    float          emMaxHp;             // *(em + 0x7670) + 0x60
    std::int32_t   emPhase;             // em + 0x20934 (0=P1, 1=P2, 2=P3)
    std::int32_t   emFinalMode;         // em + 0x20930 (1=Blue Flame)
    float          emP1ToP2ThresholdRaw;// cEmUniqueEm013 + 0xC8
    float          emP1ToP2HpPct;       // raw * *(float*)(exeBase + 0x2F16EC4)
    std::int32_t   emHeadBreakCount;    // em + 0x1CEC0 (0..2)
    std::int32_t   emHeadFlinchCount;   // em + 0x14550 (exact actual head flinch count, inc @ 0x141683113)
    float          emHeadFlinchMaxHp;   // em + 0x14544
    float          emHeadFlinchCurHp;   // em + 0x14548
    float          emHeadBreakMaxHp;    // active breakable part (baseGrp==0) +0x0C
    float          emHeadBreakCurHp;    // active breakable part (baseGrp==0) +0x10
    std::int32_t   emHeadBreakEntryCnt; // active breakable part (baseGrp==0) +0x18
    float          emHeadBreakExtraCarry;// static_cast<float>(*(int32_t*)(em + 0x20C68))
    float          emHeadTenderizeRemSec;
    float          emHeadTenderizeDurSec;
    float          emHeadTenderizeFadeRemSec;
    std::int32_t   emActState;          // em + 0x61C8 + 0xA8
    std::int32_t   emActSet;            // em + 0x61C8 + 0xAC
    std::int32_t   emActId;             // em + 0x61C8 + 0xB0
    float          emActTime;           // curAct + 0x08
    std::int32_t   emPrevLaunchAct;     // em + 0x1D950
    std::int32_t   emLastLaunchAct;     // em + 0x1D954

    // Universal Monster Part 0 Bone Geometry (dynamically resolved from cCollNodeEm baseGrp==0)
    std::int32_t   emHeadJointId;
    float          emHeadPos[3];
    float          distToHead3D;
    float          distToHeadXZ;
    float          headDeltaY;
    float          headYawOffsetRad;

    // Universal All-Parts Flinch & Break Telemetry (all large monsters via cEmDamageCheck)
    std::uint8_t      emPartBreakCount;                        // Active entries in emPartsBreak[0..15]
    std::uint8_t      padParts[3];
    TasPartFlinchInfo emPartsFlinch[kTasMaxMonsterParts];      // Part 1..N flinch HP / count / tenderize
    TasPartBreakInfo  emPartsBreak[kTasMaxMonsterParts];       // Break #1..M HP / breakCount / maxBreaks

    // ---- Quest Timer (`sQuest` @ kRvaSQuestPtr, #203/#205) ----
    std::uint8_t   hasQuestTimer;
    std::uint8_t   questTimerStopped;   // sQuest + 0x131B0
    std::uint8_t   questIsUnlimited;    // sQuest + 0xAE3B
    std::uint8_t   padQuest0;
    std::int32_t   questElapsedTicks;   // 60Hz elapsed ticks (timed: total - remain; unlimited: mUnlimitedTicks)
    std::int32_t   questRemainTicks;    // sQuest + 0x13180
    std::int32_t   questTotalTicks;     // sQuest + 0x13190 (fallback: mTimeLimitMin * 3600)
    float          questTickAccum;      // sQuest + 0x13188 [0.0f, 1.0f)
    std::uint32_t  padQuest1;
    double         questElapsedSec;     // (double(questElapsedTicks) + double(questTickAccum)) / 60.0

    // Read-only Emote / Turn / Camera IIR / Clock Diagnostics (#116/#117; NOT hashed into stateHash32)
    TasEmoteCamDiag diag;
};
static_assert(std::is_trivially_copyable_v<TasTelemetrySnapshot>, "TasTelemetrySnapshot must be POD");

// ============================================================================
//  Read-Only Animation / SyncBlend Diagnostic POD (OUTSIDE TasTelemetrySnapshot
//  so TasShmBody ABI with mhw_tas_studio.exe stays 100% unchanged!)
// ============================================================================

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

// ============================================================================
//  Lock-Free Paged Frame Arena (Zero Per-Frame Heap Alloc / Zero Mutex)
// ============================================================================

struct PagedFrameBuffer {
    static constexpr std::uint32_t kPageShift = 12U;
    static constexpr std::uint32_t kPageSize  = 1U << kPageShift; // 4,096 frames (~1.09 MB/page)
    static constexpr std::uint32_t kPageMask  = kPageSize - 1U;
    static constexpr std::uint32_t kMaxPages  = 256U;
    static constexpr std::uint32_t kMaxFrames = kMaxPages * kPageSize; // 1,048,576 frames (~4.85h @ 60fps)

    std::atomic<TasFrame*>     pages[kMaxPages]{};
    std::atomic<std::uint32_t> count{0U};

    PagedFrameBuffer() noexcept = default;
    ~PagedFrameBuffer() noexcept { freeAllPages(); }

    PagedFrameBuffer(const PagedFrameBuffer&) = delete;
    PagedFrameBuffer& operator=(const PagedFrameBuffer&) = delete;

    TasFrame* ensurePageAllocated(std::uint32_t pageIdx) noexcept {
        if (pageIdx >= kMaxPages) return nullptr;
        TasFrame* existing = pages[pageIdx].load(std::memory_order_acquire);
        if (existing) return existing;
        TasFrame* fresh = new (std::nothrow) TasFrame[kPageSize]{};
        if (!fresh) return nullptr;
        TasFrame* expected = nullptr;
        if (pages[pageIdx].compare_exchange_strong(
                expected, fresh, std::memory_order_release, std::memory_order_acquire)) {
            return fresh;
        }
        delete[] fresh;
        return expected;
    }

    std::uint32_t prewarmPages(std::uint32_t pageCount = 4U) noexcept {
        const std::uint32_t target = (pageCount > kMaxPages) ? kMaxPages : pageCount;
        std::uint32_t okCount = 0U;
        for (std::uint32_t p = 0U; p < target; ++p) {
            if (ensurePageAllocated(p) != nullptr) ++okCount;
            else break;
        }
        return okCount;
    }

    std::uint32_t allocatedPageCount() const noexcept {
        std::uint32_t n = 0U;
        for (std::uint32_t p = 0U; p < kMaxPages; ++p) {
            if (pages[p].load(std::memory_order_acquire) != nullptr) ++n;
        }
        return n;
    }

    bool pushBack(const TasFrame& frame) noexcept {
        const std::uint32_t idx = count.load(std::memory_order_relaxed);
        if (idx >= kMaxFrames) return false;
        TasFrame* page = ensurePageAllocated(idx >> kPageShift);
        if (!page) return false;
        page[idx & kPageMask] = frame;
        count.store(idx + 1U, std::memory_order_release);
        return true;
    }

    bool setFrame(std::uint32_t idx, const TasFrame& frame) noexcept {
        if (idx >= kMaxFrames) return false;
        const std::uint32_t cur = count.load(std::memory_order_relaxed);
        if (idx > cur) {
            if (!resize(idx + 1U)) return false;
        } else if (idx == cur) {
            return pushBack(frame);
        }
        TasFrame* page = ensurePageAllocated(idx >> kPageShift);
        if (!page) return false;
        page[idx & kPageMask] = frame;
        return true;
    }

    bool tryGet(std::uint32_t idx, TasFrame& out) const noexcept {
        if (idx >= count.load(std::memory_order_acquire)) return false;
        const TasFrame* page = pages[idx >> kPageShift].load(std::memory_order_acquire);
        if (!page) return false;
        out = page[idx & kPageMask];
        return true;
    }

    void clear() noexcept {
        count.store(0U, std::memory_order_release);
    }

    void swap(PagedFrameBuffer& other) noexcept {
        if (this == &other) return;
        const std::uint32_t myCount    = count.load(std::memory_order_acquire);
        const std::uint32_t otherCount = other.count.load(std::memory_order_acquire);
        count.store(0U, std::memory_order_release);
        other.count.store(0U, std::memory_order_release);
        for (std::uint32_t p = 0U; p < kMaxPages; ++p) {
            TasFrame* a = pages[p].load(std::memory_order_relaxed);
            TasFrame* b = other.pages[p].load(std::memory_order_relaxed);
            pages[p].store(b, std::memory_order_release);
            other.pages[p].store(a, std::memory_order_release);
        }
        count.store(otherCount, std::memory_order_release);
        other.count.store(myCount, std::memory_order_release);
    }

    bool resize(std::uint32_t newCount) noexcept {
        if (newCount > kMaxFrames) return false;
        const std::uint32_t cur = count.load(std::memory_order_relaxed);
        if (newCount <= cur) {
            count.store(newCount, std::memory_order_release);
            return true;
        }
        const std::uint32_t firstPage = cur >> kPageShift;
        const std::uint32_t lastPage  = (newCount - 1U) >> kPageShift;
        for (std::uint32_t p = firstPage; p <= lastPage; ++p) {
            TasFrame* page = ensurePageAllocated(p);
            if (!page) return false;
            const std::uint32_t startOff = (p == firstPage) ? (cur & kPageMask) : 0U;
            const std::uint32_t endOff   = (p == lastPage)  ? (((newCount - 1U) & kPageMask) + 1U) : kPageSize;
            if (endOff > startOff) {
                std::memset(page + startOff, 0, static_cast<std::size_t>(endOff - startOff) * sizeof(TasFrame));
            }
        }
        count.store(newCount, std::memory_order_release);
        return true;
    }

    // Hot-edit helpers (main-thread / paused or idle only)
    bool insertFrames(std::uint32_t at, std::uint32_t insertCount, const TasFrame* srcOrNull = nullptr) noexcept {
        if (insertCount == 0U) return true;
        const std::uint32_t cur = count.load(std::memory_order_relaxed);
        if (at > cur || insertCount > (kMaxFrames - cur)) return false;
        const std::uint32_t newCount = cur + insertCount;
        if (!resize(newCount)) return false;
        // Shift [at .. cur-1] -> [at + insertCount .. newCount-1] from back to front
        for (std::uint32_t i = cur; i > at; --i) {
            const std::uint32_t srcIdx = i - 1U;
            const std::uint32_t dstIdx = srcIdx + insertCount;
            (*this)[dstIdx] = (*this)[srcIdx];
        }
        TasFrame zero{};
        for (std::uint32_t k = 0U; k < insertCount; ++k) {
            (*this)[at + k] = srcOrNull ? srcOrNull[k] : zero;
        }
        return true;
    }

    bool deleteFrames(std::uint32_t at, std::uint32_t delCount) noexcept {
        if (delCount == 0U) return true;
        const std::uint32_t cur = count.load(std::memory_order_relaxed);
        if (at >= cur) return false;
        const std::uint32_t actualDel = (delCount > (cur - at)) ? (cur - at) : delCount;
        const std::uint32_t tailStart = at + actualDel;
        for (std::uint32_t i = tailStart; i < cur; ++i) {
            (*this)[i - actualDel] = (*this)[i];
        }
        count.store(cur - actualDel, std::memory_order_release);
        return true;
    }

    bool truncate(std::uint32_t newCount) noexcept {
        const std::uint32_t cur = count.load(std::memory_order_relaxed);
        if (newCount > cur) return false;
        count.store(newCount, std::memory_order_release);
        return true;
    }

    void freeAllPages() noexcept {
        count.store(0U, std::memory_order_release);
        for (std::uint32_t p = 0U; p < kMaxPages; ++p) {
            TasFrame* ptr = pages[p].exchange(nullptr, std::memory_order_acq_rel);
            delete[] ptr;
        }
    }

    std::uint32_t size() const noexcept { return count.load(std::memory_order_acquire); }
    bool empty() const noexcept { return size() == 0U; }

    TasFrame& operator[](std::uint32_t idx) noexcept {
        return pages[idx >> kPageShift].load(std::memory_order_relaxed)[idx & kPageMask];
    }
    const TasFrame& operator[](std::uint32_t idx) const noexcept {
        return pages[idx >> kPageShift].load(std::memory_order_acquire)[idx & kPageMask];
    }
};

} // namespace tas
