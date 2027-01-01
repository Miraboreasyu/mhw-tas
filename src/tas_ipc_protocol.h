#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS — Shared IPC Wire Contract (SHM + Named Pipe)
//  - Zero `<windows.h>` dependency; shared verbatim by `rng_tas.dll`,
//    `test_tas_offline.exe`, and `mhw_tas_studio.exe`.
//  - Read Channel : `Local\MHW_TAS_SHM_<pid>` (exact 64 KB Seqlock snapshot +
//                   256-slot 64-byte fingerprint ring buffer)
//  - Write Channel: `\\.\pipe\mhw_tas_ctrl_<pid>` (length-prefixed binary RPC,
//                   all state mutations strictly dispatched on game main thread)
// ============================================================================
#include "tas_condstep.h"
#include "tas_sweetspot.h"
#include "tas_types.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace tas {

// ============================================================================
//  1. 64 KB Seqlock Shared Memory (`Local\MHW_TAS_SHM_<pid>`)
// ============================================================================

constexpr std::uint32_t kTasShmMagic    = 0x5341544DU; // 'MTAS'
constexpr std::uint32_t kTasShmVersion  = 3U;
constexpr std::size_t   kTasShmSize     = 65536U;      // Exactly 64 KB
constexpr std::size_t   kTasShmFpRingSz = 256U;        // 256 * 64B = 16 KB
constexpr std::size_t   kTasRewindSlotCount = 5U;
constexpr std::uint32_t kTasRewindSlotEmpty = 0xFFFFFFFFU;

enum class TasRewindStatus : std::uint8_t {
    Disabled        = 0,
    NoBootDll       = 1,
    Dx12Unsupported = 2,
    Ready           = 3,
    Capturing       = 4,
    Restoring       = 5,
    CatchingUp      = 6,
    Failed          = 7
};

enum class TasFfMode : std::uint8_t {
    Render     = 0, // Turbo Tier-1: full frame rendering (VSync/FPS limit unlocked)
    RenderSkip = 1  // Turbo Tier-2: safe synchronous render-skip with periodic preview frames
};

enum class TasPlayEndMode : std::uint8_t {
    Pause    = 0, // Default: 0-overshoot Auto-Pause at final frame
    EndQuest = 1, // Stop TAS & end quest (BetterINQ ResetOnly: skips clear countdown or exits to Hub)
    Continue = 2  // Stop TAS & unfreeze into live gameplay
};

inline constexpr const char* PlayEndModeName(TasPlayEndMode m) noexcept {
    switch (m) {
        case TasPlayEndMode::Pause:    return "pause";
        case TasPlayEndMode::EndQuest: return "end_quest";
        case TasPlayEndMode::Continue: return "continue";
        default:                       return "pause";
    }
}

inline bool ParsePlayEndModeStr(const char* raw, TasPlayEndMode& outMode) noexcept {
    if (!raw || raw[0] == '\0') return false;
    auto ieq = [](const char* a, const char* b) noexcept -> bool {
        while (*a && *b) {
            unsigned char ca = static_cast<unsigned char>(*a++);
            unsigned char cb = static_cast<unsigned char>(*b++);
            if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca - 'A' + 'a');
            if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb - 'A' + 'a');
            if (ca != cb) return false;
        }
        return *a == '\0' && *b == '\0';
    };
    if (ieq(raw, "pause") || ieq(raw, "0") || ieq(raw, "freeze")) {
        outMode = TasPlayEndMode::Pause;
        return true;
    }
    if (ieq(raw, "end_quest") || ieq(raw, "endquest") || ieq(raw, "end") ||
        ieq(raw, "quest") || ieq(raw, "hub") || ieq(raw, "reset") || ieq(raw, "1")) {
        outMode = TasPlayEndMode::EndQuest;
        return true;
    }
    if (ieq(raw, "continue") || ieq(raw, "unfreeze") || ieq(raw, "resume") ||
        ieq(raw, "stop") || ieq(raw, "live") || ieq(raw, "2")) {
        outMode = TasPlayEndMode::Continue;
        return true;
    }
    return false;
}

constexpr std::uint16_t kTasFfPreviewMinMs     = 16U;
constexpr std::uint16_t kTasFfPreviewMaxMs     = 1000U;
constexpr std::uint16_t kTasFfPreviewDefaultMs = 100U;

enum TasShmFlags : std::uint32_t {
    kShmFlagNone               = 0U,
    kShmFlagPaused             = 1U << 0,
    kShmFlagTurbo              = 1U << 1,
    kShmFlagHasFfTarget        = 1U << 2,
    kShmFlagVerifyActive       = 1U << 3,
    kShmFlagCondStepActive     = 1U << 4,
    kShmFlagBiqConnected       = 1U << 5,
    kShmFlagHasDivergence      = 1U << 6,
    kShmFlagHasTelemetry       = 1U << 7,
    kShmFlagHasUnsavedRec      = 1U << 8,
    kShmFlagAutoSkipCg         = 1U << 9,
    kShmFlagPausedFromRec      = 1U << 10,
    kShmFlagPausedFromPlay     = 1U << 11,
    kShmFlagSweetspotActive    = 1U << 12,
    kShmFlagCondStepTriggered  = 1U << 13,
    kShmFlagCondStepTimedOut   = 1U << 14,
    kShmFlagExternalPauseWarn  = 1U << 15,
    kShmFlagRenderSkipActive   = 1U << 16,
    kShmFlagAutoRecEnabled     = 1U << 17,
    kShmFlagAutoRecActive      = 1U << 18,
    kShmFlagHasUnsavedEdits    = 1U << 19,
    kShmFlagFfMtActive         = 1U << 20,
    kShmFlagFfMtAutoLatched    = 1U << 21,
    kShmFlagFfMtTripped        = 1U << 22,
    kShmFlagRewindReady        = 1U << 23,
    kShmFlagRewindCatchup      = 1U << 24,
    kShmFlagRewindWarnLegacy   = 1U << 25,
    kShmFlagFreeCamEnabled     = 1U << 26,
    kShmFlagFreeCamDetached    = 1U << 27,
    kShmFlagFreeCamPauseOnly   = 1U << 28,
    kShmFlagFreeCamSimTainted  = 1U << 29,
    kShmFlagFreeCamInvertY     = 1U << 30
};

struct alignas(8) TasShmRewindInfo {
    std::uint8_t  status;                             // TasRewindStatus
    std::uint8_t  bootPresent;                        // 1 if mhw_tas_boot.dll loaded & active
    std::uint8_t  isD3D12;                            // 1 if D3D12 renderer detected (rerun-only)
    std::uint8_t  keyframeCount;                      // Active keyframes in ring (clamped to 255)
    std::uint32_t ringOldestFrame;                    // kTasRewindSlotEmpty if ring empty
    std::uint32_t ringNewestFrame;                    // kTasRewindSlotEmpty if ring empty
    std::uint32_t keyframeIntervalF;                  // Keyframe capture interval in frames
    std::uint32_t budgetMb;                           // Configured RAM budget in MB
    std::uint32_t usedMb;                             // Current approximate RAM usage in MB
    std::uint32_t lastRestoreMs;                      // Last rewind/slot restore latency in ms
    std::uint32_t failCount;                          // Monotonic failure/diagnostic log count
    std::uint32_t slotFrames[kTasRewindSlotCount];    // Frame stored in slot 0..4 (kTasRewindSlotEmpty = empty)
    std::uint8_t  enabled;                            // 1 if rewind subsystem enabled in config
    std::uint8_t  diagScan;                           // 1 if post-restore dangling-pointer scan enabled
    std::uint8_t  pad[2];                             // Explicit padding (0)
    char          lastFailLog[64];                    // Basename of most recent rewind_failure_*.log
};
static_assert(std::is_trivially_copyable_v<TasShmRewindInfo>, "TasShmRewindInfo must be POD");
static_assert(sizeof(TasShmRewindInfo) == 120, "TasShmRewindInfo must be 120 bytes");

// Pure POD mirror of `TasLatchState` with explicit layout (no `bool` ABI drift)
struct alignas(8) TasShmLatchPod {
    std::uint32_t holdPadButtons;
    std::uint32_t pulsePadButtons;
    std::uint64_t cmdButtons;
    float         lx;
    float         ly;
    float         rx;
    float         ry;
    float         lt;
    float         rt;
    float         camPitch;
    float         camYaw;
    std::uint16_t holdHotbar;
    std::uint16_t pulseHotbar;
    std::uint8_t  armed;
    std::uint8_t  hasStick;
    std::uint8_t  hasCam;
    std::uint8_t  hasCmdOverride;
};
static_assert(std::is_trivially_copyable_v<TasShmLatchPod>, "TasShmLatchPod must be POD");
static_assert(sizeof(TasShmLatchPod) == 56, "TasShmLatchPod must be 56 bytes");

struct alignas(8) TasShmBody {
    std::uint32_t        pid;
    std::uint32_t        flags;              // TasShmFlags bitmask
    std::uint64_t        exeBase;
    std::uint64_t        mainTimingTicks;
    std::uint64_t        simTickCounter;
    std::uint64_t        tapeEditGen;        // Incremented on any tape/marker/load mutation
    std::uint64_t        fpRingWriteCount;   // Total fingerprints written into fpRing (idx = count % 256)

    std::uint32_t        curFrame;
    std::uint32_t        totalFrames;
    std::uint32_t        ffTargetFrame;
    std::uint32_t        slowFactor;
    std::uint32_t        installedHookMask;
    std::uint32_t        rngMode;
    std::uint32_t        liveThreadNum;
    std::uint32_t        recFpCount;
    std::uint32_t        refFpCount;
    std::uint32_t        verifyTrial;
    std::uint32_t        verifyTotalTrials;
    std::uint32_t        verifyPassed;

    std::uint32_t        condStepParam;
    std::uint32_t        condStepMaxFrames;
    std::uint32_t        condStepElapsedFrames;
    std::uint8_t         mode;               // EngineMode
    std::uint8_t         hook0Health;        // Hook0Health
    std::uint8_t         condStepKind;       // TasCondStepKind
    std::uint8_t         pad0;

    std::uint64_t        masterSeed;
    SweetspotStats       sweetspotStats;
    TasShmLatchPod       latch;

    char                 tapeName[64];
    char                 thkPreset[64];
    char                 critMode[64];
    char                 critRate[16];
    char                 sweetspotMode[64];
    char                 lastCondStepReason[128];

    // Better-IN-Q live & tape loadout status
    std::uint32_t        biqStage;            // BetterINQ_Status::stage (1=hub, 2=quest, etc.)
    std::int32_t         biqActiveSetId;      // BetterINQ_Status::activeSet (-1=none)
    std::int32_t         biqAppliedSetId;     // Last set ID applied in Hub by TAS (-1=unknown)
    std::int32_t         tapeBiqSetId;        // Loaded/recorded tape [betterinq] set_id (-1=none)
    std::int32_t         tapeBiqEquip;        // Loaded/recorded tape [betterinq] equip (1..224 or 0)
    std::int32_t         tapeBiqItemStore;    // Loaded/recorded tape [betterinq] item_store (1..80 or 0)
    std::int32_t         tapeBiqFoodId;       // Loaded/recorded tape [betterinq] food_id (-1=none)
    std::uint8_t         restartSubStage;     // TasEngine::RestartStage (0..7)
    std::uint8_t         tapeF0Anchor;        // 0 = post_load (legacy), 1 = ctrl (early first controllable frame)
    std::uint8_t         ffMode;              // TasFfMode: 0 = Render (Tier-1), 1 = RenderSkip (Tier-2)
    std::uint8_t         renderSkipActive;    // 1 while Turbo Tier-2 render-skip is engaged (DrainingToSync/SyncActive)
    float                targetFps;           // Active deterministic target FPS (e.g. 60.0f, 90.0f, 120.0f)
    float                tapeFps;             // Loaded/active tape [meta] fps
    float                liveSimFps;          // Rolling wall-clock simulation FPS (updated ~every 250ms)
    std::uint16_t        ffPreviewMs;         // Turbo Tier-2 preview frame interval in ms (16..1000, default 100)
    std::uint8_t         ffMtPacked;          // bits 0..1: tier, bits 2..3: 1x mode, bits 4..7: effThreads (1..15, 0=legacy)
    std::uint8_t         playEndMode;         // TasPlayEndMode: 0 = Pause (default), 1 = EndQuest, 2 = Continue
    char                 tapeBiqSetName[128]; // Loaded/recorded tape [betterinq] set_name
    char                 tapeBiqFoodName[64]; // Loaded/recorded tape [betterinq] food_name

    TasTelemetrySnapshot telemetry;
    TasFingerprintDiff   firstDivergence;
    TasDesyncFingerprint fpRing[kTasShmFpRingSz]; // 16,384 bytes
    TasShmRewindInfo     rewind;                  // SHM v3 tail (120 bytes)
    std::uint8_t         equipFlagsPacked;        // bits: 0=hasEquip, 1=hasItems, 2=applyEquip, 3=applyLayered, 4=applyItems, 5=embedOnRecord
};

constexpr std::uint8_t kShmEquipHasEquip     = (1U << 0);
constexpr std::uint8_t kShmEquipHasItems     = (1U << 1);
constexpr std::uint8_t kShmEquipApplyEquip   = (1U << 2);
constexpr std::uint8_t kShmEquipApplyLayered = (1U << 3);
constexpr std::uint8_t kShmEquipApplyItems   = (1U << 4);
constexpr std::uint8_t kShmEquipEmbedOnRec   = (1U << 5);
static_assert(std::is_trivially_copyable_v<TasShmBody>, "TasShmBody must be POD");
static_assert(sizeof(TasShmBody) <= (kTasShmSize - 64U), "TasShmBody must fit in 64KB - 64B header");

struct alignas(64) TasShmLayout {
    std::uint64_t seq;          // Seqlock sequence: even=stable, odd=writing
    std::uint32_t magic;        // kTasShmMagic
    std::uint32_t version;      // kTasShmVersion
    std::uint32_t bodySize;     // sizeof(TasShmBody)
    std::uint32_t headerPad0;
    std::uint64_t headerPad1[5];
    TasShmBody    body;
    std::uint8_t  reserved[kTasShmSize - 64U - sizeof(TasShmBody)];
};
static_assert(offsetof(TasShmLayout, body) == 64U, "TasShmLayout header must be 64 bytes");
static_assert(sizeof(TasShmLayout) == kTasShmSize, "TasShmLayout must be exactly 65536 bytes");

inline constexpr std::uint8_t PackShmFfMt(std::uint8_t tier,
                                          std::uint8_t mode1x,
                                          std::uint32_t effThreads) noexcept {
    const std::uint32_t clamped = (effThreads < 1U) ? 1U : ((effThreads > 15U) ? 15U : effThreads);
    return static_cast<std::uint8_t>((tier & 0x03U) |
                                     ((mode1x & 0x03U) << 2U) |
                                     ((clamped & 0x0FU) << 4U));
}
inline constexpr bool HasShmFfMtInfo(std::uint8_t packed) noexcept {
    return (packed >> 4U) != 0U;
}
inline constexpr std::uint8_t UnpackShmFfMtTier(std::uint8_t packed) noexcept {
    return static_cast<std::uint8_t>(packed & 0x03U);
}
inline constexpr std::uint8_t UnpackShmFfMt1x(std::uint8_t packed) noexcept {
    return static_cast<std::uint8_t>((packed >> 2U) & 0x03U);
}
inline constexpr std::uint8_t UnpackShmFfMtEffThreads(std::uint8_t packed) noexcept {
    return static_cast<std::uint8_t>((packed >> 4U) & 0x0FU);
}

// ============================================================================
//  2. Length-Prefixed Binary Named Pipe RPC (`\\.\pipe\mhw_tas_ctrl_<pid>`)
// ============================================================================

constexpr std::uint32_t kTasIpcMagic         = 0x43504954U; // 'TIPC'
constexpr std::uint16_t kTasIpcVersion       = 1U;
constexpr std::uint32_t kTasIpcMaxPayload    = 4U * 1024U * 1024U; // 4 MB cap
constexpr std::uint32_t kTasIpcMaxFrameBatch = 4096U;              // 4096 * 280B = ~1.14 MB

enum class TasIpcOp : std::uint16_t {
    Invalid         = 0,
    Ping            = 1,
    GetInfo         = 2,

    // Playback / Recording / Stepping / Restart Controls
    Pause           = 10,
    Resume          = 11,
    StepFrames      = 12,
    Stop            = 13,
    Record          = 14,
    Play            = 15,
    SetFastForward  = 16,
    SetSlowMo       = 17,
    RequestRestart  = 18,
    RerunTo         = 19,

    // Condition-Gated Stepping, TakeOver Splice, Target FPS & Safety Controls
    StepUntil       = 20,
    CancelStepUntil = 21,
    TakeOverRecord  = 22,
    SetTargetFps    = 23,
    AbortRecord     = 24,
    RebaselineFp    = 25,
    SetFfMode       = 26,
    SetAutoRec      = 27,
    SetFfMt1x       = 28,
    SetPlayEndMode  = 29,

    // Input Latch & Replay FreeCam
    SetLatch        = 30,
    ClearLatch      = 31,
    SetFreeCam      = 32,

    // Tape File I/O
    SaveTape        = 40,
    LoadTape        = 41,
    GetTapeMeta     = 42,
    RenameTape      = 43,

    // Hot-Edit Frame Buffer Operations (strictly main-thread executed)
    GetFramesRange  = 50,
    SetFramesRange  = 51,
    InsertFrames    = 52,
    DeleteFrames    = 53,
    TruncateFrames  = 54,

    // Marker Operations
    GetMarkers      = 60,
    SetMarker       = 61,
    DeleteMarker    = 62,

    // RNG / Sweetspot / Better-IN-Q Interop
    SetSweetspot     = 70,
    ExecMiraCmd      = 71,
    GetBetterInqSets = 72,
    SetTapeBiqMeta   = 73,
    ApplyTapeRng     = 74,
    StampTapeEquip   = 75,
    SetEquipConfig   = 76,
    StampEquipFromBiq= 77,

    // Rewind & Savestate Slots
    RewindTo         = 80,
    SaveStateSlot    = 81,
    LoadStateSlot    = 82,
    RewindClear      = 83,
    RewindSetConfig  = 84,

        // Response envelope opcode (reply to any request)
    Response        = 0x8000U
};

enum class TasIpcStatus : std::int32_t {
    Ok              = 0,
    BadRequest      = -1,
    NotInitialized  = -2,
    BusyOrInvalid   = -3,
    OutOfRange      = -4,
    Timeout         = -5,
    InternalError   = -6,
    UnsupportedOp   = -7
};

#pragma pack(push, 4)
struct TasIpcEquipConfigReq {
    std::uint8_t applyEquip;      // 0=off, 1=on, 0xFF=unchanged
    std::uint8_t applyLayered;    // 0=off, 1=on, 0xFF=unchanged
    std::uint8_t applyItems;      // 0=off, 1=on, 0xFF=unchanged
    std::uint8_t embedOnRecord;   // 0=off, 1=on, 0xFF=unchanged
    std::uint8_t clearTapeEquip;  // 1=clear [equip]/[items] from current loaded tape and save
    std::uint8_t reserved[3];
};

struct TasIpcStampBiqEquipReq {
    std::int32_t setId;           // <=0 means use active Better-IN-Q set
    char         tapeName[128];   // empty = current loaded tape
};

struct TasIpcMsgHeader {
    std::uint32_t magic;       // kTasIpcMagic
    std::uint16_t version;     // kTasIpcVersion
    std::uint16_t op;          // TasIpcOp
    std::uint32_t reqId;       // Echoed in Response
    std::uint32_t payloadSize; // Byte count immediately following header
};
static_assert(sizeof(TasIpcMsgHeader) == 16, "TasIpcMsgHeader must be 16 bytes");

struct TasIpcRespHeader {
    std::int32_t  status;      // TasIpcStatus
    std::uint32_t dataSize;    // Optional trailing binary payload bytes after msg[160]
    std::uint64_t tapeEditGen;
    std::uint32_t curFrame;
    std::uint32_t totalFrames;
    char          message[160];
};
static_assert(sizeof(TasIpcRespHeader) == 184, "TasIpcRespHeader must be 184 bytes");

struct TasIpcInfoData {
    std::uint32_t pid;
    std::uint32_t ipcVersion;
    std::uint32_t shmVersion;
    std::uint32_t frameStructSize;
    char          tasDir[260];
    char          tapeName[64];
};
static_assert(sizeof(TasIpcInfoData) == 340, "TasIpcInfoData must be 340 bytes");

struct TasIpcStepReq {
    std::uint32_t count;
};
static_assert(sizeof(TasIpcStepReq) == 4, "TasIpcStepReq must be 4 bytes");

// Better-IN-Q loadout selection sentinels across IPC & TasEngine launchers:
//   kBiqSetAuto (-2): Play/Rerun uses tape's [betterinq] set (if matched); Record uses activeSet.
//   kBiqSetSkip (-1): Explicitly skip Better-IN-Q loadout apply (always keep current gear, pass -1).
//   > 0             : Explicit local Better-IN-Q set ID to apply before quest departure.
constexpr std::int32_t kBiqSetAuto = -2;
constexpr std::int32_t kBiqSetSkip = -1;

struct TasIpcRecPlayReq {
    std::uint32_t questId;
    std::uint8_t  viaRestart;
    std::uint8_t  pad[3];
    char          tapeName[64];
    std::int32_t  biqSetId; // kBiqSetAuto (-2), kBiqSetSkip (-1), or explicit set ID (> 0)
};
static_assert(sizeof(TasIpcRecPlayReq) == 76, "TasIpcRecPlayReq must be 76 bytes");

struct TasIpcFfReq {
    std::uint8_t  enable;
    std::uint8_t  hasTarget;
    std::uint8_t  pad[2];
    std::uint32_t targetFrame;
    char          markerName[64];
};
static_assert(sizeof(TasIpcFfReq) == 72, "TasIpcFfReq must be 72 bytes");

struct TasIpcSlowMoReq {
    std::uint32_t factor;
};
static_assert(sizeof(TasIpcSlowMoReq) == 4, "TasIpcSlowMoReq must be 4 bytes");

struct TasIpcRestartReq {
    std::uint32_t questId;
    std::uint8_t  postAction; // PostRestartAction
    std::uint8_t  pad[3];
    std::int32_t  biqSetId;   // kBiqSetAuto (-2), kBiqSetSkip (-1), or explicit set ID (> 0)
};
static_assert(sizeof(TasIpcRestartReq) == 12, "TasIpcRestartReq must be 12 bytes");

struct TasIpcRerunToReq {
    std::uint32_t targetFrame;
    std::uint32_t questId;
    std::uint8_t  useTurbo; // 1 = Turbo fast-forward, 0 = 1x
    std::uint8_t  pad[3];
    std::int32_t  biqSetId; // kBiqSetAuto (-2), kBiqSetSkip (-1), or explicit set ID (> 0)
};
static_assert(sizeof(TasIpcRerunToReq) == 16, "TasIpcRerunToReq must be 16 bytes");

struct TasIpcBiqSetEntry {
    std::int32_t  id;
    std::int32_t  equip;       // 1..224 or 0
    std::int32_t  itemStore;   // 1..80 (#store) or 0
    std::int32_t  food;        // meal id or -1
    std::int32_t  quest;       // quest id or 0
    std::uint8_t  linkRadial;
    std::uint8_t  pad[3];
    char          name[128];
    char          foodName[64];
};
static_assert(sizeof(TasIpcBiqSetEntry) == 216, "TasIpcBiqSetEntry must be 216 bytes");

struct TasIpcSetTapeBiqReq {
    std::int32_t  setId;      // -1 to clear binding, or > 0
    std::int32_t  equip;      // 1..224 or 0
    std::int32_t  itemStore;  // 1..80 or 0
    std::int32_t  foodId;     // meal id or -1
    char          setName[128];
    char          foodName[64];
};
static_assert(sizeof(TasIpcSetTapeBiqReq) == 208, "TasIpcSetTapeBiqReq must be 208 bytes");

struct TasIpcTakeOverReq {
    std::uint32_t slowFactor;  // 0 = keep current slowFactor, 1..60 = set exact 1/N slow-mo
    std::uint8_t  startPaused; // 1 = enter PAUSED [REC] (step/latch), 0 = live Recording
    std::uint8_t  pad[3];
};
static_assert(sizeof(TasIpcTakeOverReq) == 8, "TasIpcTakeOverReq must be 8 bytes");

struct TasIpcFpsReq {
    float targetFps;           // 30.0f..240.0f (e.g. 60.0f, 90.0f, 120.0f)
};
static_assert(sizeof(TasIpcFpsReq) == 4, "TasIpcFpsReq must be 4 bytes");

struct TasIpcSetFfModeReq {
    std::uint32_t ffMode;      // TasFfMode: 0 = Render (Tier-1), 1 = RenderSkip (Tier-2)
    std::uint32_t previewMs;   // 0 = keep current, else clamped to [16, 1000]
};
static_assert(sizeof(TasIpcSetFfModeReq) == 8, "TasIpcSetFfModeReq must be 8 bytes");

struct TasIpcSetAutoRecReq {
    std::uint32_t enabled;     // 0 = disable Auto-Record, non-zero = enable Auto-Record
    std::uint32_t reserved;    // Must be 0
};
static_assert(sizeof(TasIpcSetAutoRecReq) == 8, "TasIpcSetAutoRecReq must be 8 bytes");

struct TasIpcSetFfMt1xReq {
    std::uint32_t mode1x;      // TasFfMt1xMode: 0 = Off, 1 = Auto, 2 = On
    std::uint32_t reserved;    // Must be 0
};
static_assert(sizeof(TasIpcSetFfMt1xReq) == 8, "TasIpcSetFfMt1xReq must be 8 bytes");

struct TasIpcSetPlayEndModeReq {
    std::uint32_t playEndMode; // TasPlayEndMode: 0 = Pause, 1 = EndQuest, 2 = Continue
    std::uint32_t reserved;    // Must be 0
};
static_assert(sizeof(TasIpcSetPlayEndModeReq) == 8, "TasIpcSetPlayEndModeReq must be 8 bytes");

struct TasIpcTapeNameReq {
    char tapeName[64];
};
static_assert(sizeof(TasIpcTapeNameReq) == 64, "TasIpcTapeNameReq must be 64 bytes");

struct TasIpcRenameTapeReq {
    char oldName[64];          // Empty = rename currently active tape
    char newName[64];          // Target tape name (e.g. "fatalis_potbomb" or "auto/keep_auto")
};
static_assert(sizeof(TasIpcRenameTapeReq) == 128, "TasIpcRenameTapeReq must be 128 bytes");

struct TasIpcFramesRangeReq {
    std::uint32_t startFrame;
    std::uint32_t count;
    // For SetFramesRange: followed by `count * sizeof(TasFrame)` bytes
    // For InsertFrames  : if payload > sizeof(TasIpcFramesRangeReq), followed by `count * sizeof(TasFrame)` bytes;
    //                     otherwise zero-initialized neutral frames are inserted.
};
static_assert(sizeof(TasIpcFramesRangeReq) == 8, "TasIpcFramesRangeReq must be 8 bytes");

struct TasIpcTruncateReq {
    std::uint32_t newCount;
};
static_assert(sizeof(TasIpcTruncateReq) == 4, "TasIpcTruncateReq must be 4 bytes");

struct TasIpcMarkerEntry {
    std::uint32_t frame;
    char          name[64];
};
static_assert(sizeof(TasIpcMarkerEntry) == 68, "TasIpcMarkerEntry must be 68 bytes");

struct TasIpcTextReq {
    char text[256];
};
static_assert(sizeof(TasIpcTextReq) == 256, "TasIpcTextReq must be 256 bytes");

struct TasIpcRewindToReq {
    std::uint32_t targetFrame;
    std::uint8_t  spliceAfter;        // 1 = auto-TakeOverRecord(startPaused=true) after reaching targetFrame
    std::uint8_t  allowRerunFallback; // 1 = fall back to RerunTo if DX12/no-boot/out-of-window
    std::uint8_t  pad[2];
};
static_assert(sizeof(TasIpcRewindToReq) == 8, "TasIpcRewindToReq must be 8 bytes");

struct TasIpcStateSlotReq {
    std::uint32_t slot;               // 0..4 (kTasRewindSlotCount - 1)
    char          label[32];          // Optional user label (SaveStateSlot)
};
static_assert(sizeof(TasIpcStateSlotReq) == 36, "TasIpcStateSlotReq must be 36 bytes");

struct TasIpcRewindCfgReq {
    std::uint32_t budgetMb;           // 0 = keep current, else clamped [256, 4096]
    std::uint16_t intervalF;          // 0 = keep current, else clamped [15, 600]
    std::uint8_t  enabled;            // 0 = disable, 1 = enable, 0xFF = keep current
    std::uint8_t  diagScan;           // 0 = disable, 1 = enable, 0xFF = keep current
};
static_assert(sizeof(TasIpcRewindCfgReq) == 8, "TasIpcRewindCfgReq must be 8 bytes");

struct TasIpcSetFreeCamReq {
    std::uint8_t enableOpt;           // 0 = off, 1 = on, 0xFF = keep current
    std::uint8_t resetNow;            // 1 = snap back to recorded camera
    std::uint8_t invertYOpt;          // 0 = off, 1 = on, 0xFF = keep current
    std::uint8_t pauseOnlyOpt;        // 0 = off, 1 = on, 0xFF = keep current
    float        mouseSens;           // <= 0.0f = keep current
    float        stickSens;           // <= 0.0f = keep current
    float        zoomStep;            // <= 0.0f = keep current
};
static_assert(sizeof(TasIpcSetFreeCamReq) == 16, "TasIpcSetFreeCamReq must be 16 bytes");
#pragma pack(pop)

} // namespace tas
