#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS — Unified 2D Overlay Integration (`mhw_overlay.dll`)
//  - Strict Thread & Rewind Determinism Invariants:
//    * `mhw_overlay` callbacks execute on `RenderingThread`.
//    * NEVER accesses `TasRewindRing`, `frames_`, or game sim pointers.
//    * Reads ONLY compact POD / leaf-mutex snapshots published from `TasEngine`
//      main thread (`TasOverlaySnapshot` + `TasOverlayStudioSnap`).
//    * Dispatches EVERY user click/toggle/hotkey exclusively via `TasEngine`'s
//      thread-safe pending-command queue (`EnqueueUiCmd`).
//    * Zero `MtAllocator` allocations; stack buffers & standard CRT only.
//  - Lazy acquisition (`MhwOverlay_TryAcquire` on init + retry every ~60 ticks):
//    if `mhw_overlay.dll` is not installed, `rng_tas.dll` runs silently with
//    zero errors or log spam.
// ============================================================================
#include "mhw_overlay_api.h"
#include "mhw_rng_api.h"
#include "tas_hotkeys.h"
#include "tas_ipc_protocol.h"
#include "tas_types.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <type_traits>
#include <vector>

namespace tas {

class TasEngine;

// Bitmask flags for `TasPendingCmdKind::SetLatch` (`cmd.argU32`)
constexpr std::uint32_t kUiLatchUpdateHold   = 1U << 0;
constexpr std::uint32_t kUiLatchUpdatePulse  = 1U << 1;
constexpr std::uint32_t kUiLatchUpdateStick  = 1U << 2;
constexpr std::uint32_t kUiLatchUpdateHotbar = 1U << 3;
constexpr std::uint32_t kUiLatchUpdateCam    = 1U << 4;
constexpr std::uint32_t kUiLatchUpdateCmd    = 1U << 5;

enum class TasOverlaySubView : std::uint8_t {
    Play   = 0,
    Step   = 1,
    Frames = 2,
    Rng    = 3,
    Info   = 4,
    Config = 5
};

struct TasOverlayHudTelemetryPod {
    std::uint8_t  hasTelemetry;
    std::uint8_t  hasPlayer;
    std::uint8_t  hasMonster;
    std::uint8_t  hasFatalis;
    std::uint8_t  hasCamera;
    std::uint8_t  hasGsWeapon;
    std::uint8_t  hasHeadBone;
    std::uint8_t  cancelOpen;
    std::uint8_t  isInvuln;
    std::uint8_t  isHyperArmor;
    std::uint8_t  emHeadTenderized;
    std::uint8_t  hasQuestTimer;
    std::uint8_t  questTimerStopped;
    std::uint8_t  questIsUnlimited;
    std::uint8_t  pad0;
    std::uint8_t  pad1;

    std::int32_t  plActSet;
    std::int32_t  plActId;
    float         plActTime;
    float         plCurHp;
    float         plMaxHp;
    float         plCurStamina;
    float         plMaxStamina;
    float         frostcraftGauge;
    std::int32_t  frostcraftTier;
    std::int32_t  gsChargeLevel;
    float         camPitch;
    float         camYaw;

    std::uint32_t emMonsterId;
    std::int32_t  emActSet;
    std::int32_t  emActId;
    float         emActTime;
    float         emCurHp;
    float         emMaxHp;
    std::int32_t  emPhase;
    std::int32_t  emFinalMode;
    std::int32_t  emHeadBreakCount;
    std::int32_t  emHeadFlinchCount;
    float         emHeadBreakCurHp;
    float         emHeadBreakMaxHp;
    float         emHeadFlinchCurHp;
    float         emHeadFlinchMaxHp;
    float         distToHeadXZ;
    float         distToHead3D;
    float         headYawOffsetRad;
    std::int32_t  questElapsedTicks;
    std::int32_t  questTotalTicks;
    std::uint32_t wallFrame;
};
static_assert(std::is_trivially_copyable_v<TasOverlayHudTelemetryPod>,
              "TasOverlayHudTelemetryPod must be POD");
static_assert((sizeof(TasOverlayHudTelemetryPod) % 8U) == 0U,
              "TasOverlayHudTelemetryPod must be 8-byte aligned size");

struct alignas(8) TasOverlayExtraStatePod {
    std::uint32_t   tapeQuestId;
    std::uint32_t   tapeRerecords;
    std::uint32_t   autoRecMaxResets;
    std::uint32_t   undoDepth;
    std::uint32_t   redoDepth;
    std::uint8_t    joinBlockEnabled;
    std::uint8_t    joinBlockLockedMask;
    std::uint8_t    tapeHasRngSeed;
    std::uint8_t    pad0;
    std::uint64_t   tapeRngMasterSeed;
    char            tapeRngThkPreset[64];
    char            tapeRngCritMode[64];
    char            tapeRngCritRate[16];
    char            tapeRngSweetspot[64];
    TasHotkeyConfig hotkeys;
    std::uint16_t   autoSkipCgDelayTicks;
    std::uint16_t   tapeCgSkipDelayTicks;
    std::uint8_t    tapeCgAutoSkip;
    std::uint8_t    playEndMode;
    std::uint8_t    extraPad1[2];
    float           freeCamMouseSens;
    float           freeCamStickSens;
    float           freeCamZoomStep;
    std::uint32_t   freeCamExtraPad;
};
static_assert(std::is_trivially_copyable_v<TasOverlayExtraStatePod>,
              "TasOverlayExtraStatePod must be POD");
static_assert((sizeof(TasOverlayExtraStatePod) % 8U) == 0U,
              "TasOverlayExtraStatePod must be 8-byte aligned size");

struct alignas(8) TasOverlaySnapshot {
    std::uint32_t             flags;
    std::uint32_t             curFrame;
    std::uint32_t             totalFrames;
    std::uint32_t             ffTargetFrame;
    std::uint32_t             slowFactor;
    float                     targetFps;
    float                     tapeFps;
    float                     liveSimFps;
    std::uint32_t             biqStage;         // BetterINQ_Status::stage (1=hub, 2=quest)
    std::int32_t              biqActiveSetId;
    std::int32_t              biqAppliedSetId;
    std::int32_t              tapeBiqSetId;
    std::int32_t              tapeBiqEquip;
    std::int32_t              tapeBiqItemStore;
    std::int32_t              tapeBiqFoodId;
    std::uint32_t             installedHookMask;
    std::uint32_t             rngMode;
    std::uint32_t             liveThreadNum;
    std::uint32_t             recFpCount;
    std::uint32_t             refFpCount;
    std::uint32_t             verifyTrial;
    std::uint32_t             verifyTotalTrials;
    std::uint32_t             verifyPassed;
    std::uint32_t             condStepParam;
    std::uint32_t             condStepMaxFrames;
    std::uint32_t             condStepElapsedFrames;
    std::uint64_t             simTickCounter;   // Monotonic engine sim tick counter
    std::uint64_t             mainTimingTicks;
    std::uint64_t             masterSeed;
    std::uint64_t             tapeEditGen;
    std::uint16_t             ffPreviewMs;
    std::uint8_t              ffMtPacked;
    std::uint8_t              equipFlagsPacked;
    std::uint8_t              hook0Health;
    std::uint8_t              condStepKind;
    std::uint8_t              mode;             // EngineMode
    std::uint8_t              splicedRecording; // 1 when recording/paused from TakeOver splice
    std::uint8_t              restartSubStage;  // TasRestartStage
    std::uint8_t              ffMode;           // TasFfMode (0=Render, 1=RenderSkip)
    std::uint8_t              valid;            // 1 once published at least once
    std::uint8_t              pad0[6];
    char                      tapeName[64];
    char                      thkPreset[64];
    char                      critMode[64];
    char                      critRate[16];
    char                      sweetspotMode[64];
    char                      lastCondStepReason[128];
    char                      tapeBiqSetName[128];
    char                      tapeBiqFoodName[64];
    SweetspotStats            sweetspotStats;
    TasShmRewindInfo          rewind;
    TasShmLatchPod            latch;
    TasPadChannel             livePad0;
    TasOverlayHudTelemetryPod tel;
    TasTelemetrySnapshot      fullTel;
    TasFingerprintDiff        firstDivergence;
    TasOverlayExtraStatePod   extra;
};
static_assert(std::is_trivially_copyable_v<TasOverlaySnapshot>,
              "TasOverlaySnapshot must be POD");
static_assert((sizeof(TasOverlaySnapshot) % 8U) == 0U,
              "TasOverlaySnapshot must be 8-byte aligned size");

// ---- Studio Extended Snapshot (Main-Thread Published, Leaf-Mutex Protected) ----

constexpr std::size_t kOverlayFrameWindowSize = 21U; // [cursor-6 .. cursor+14]
constexpr std::size_t kOverlayRecentFpMax     = 16U;

struct TasOverlayFrameRow {
    std::uint32_t frame       = 0U;
    std::uint8_t  isDesync    = 0U;
    std::uint8_t  inGreenzone = 0U;
    std::uint8_t  hasMarker   = 0U;
    std::uint8_t  pad0        = 0U;
    char          markerName[32]{};
    TasFrame      raw{};
};

struct TasOverlayMarkerRow {
    std::uint32_t frame = 0U;
    char          name[64]{};
};

struct TasOverlayTapeRow {
    char          name[64]{};
    std::uint32_t totalFrames    = 0U;
    std::uint32_t rerecords      = 0U;
    std::uint32_t questId        = 0U;
    float         endEmHp        = 0.0f;
    std::int32_t  headBreakCount = 0;
    std::uint8_t  hasEndEmHp     = 0U;
    std::uint8_t  isAuto         = 0U;
    std::uint8_t  pad0[2]{};
    char          tag[16]{}; // e.g. "CLEAR", "RESET", "FAIL", "LEAVE", or ""
};

struct TasOverlayBackupRow {
    char          stem[96]{};
    char          displayTime[32]{};
    std::uint32_t totalFrames = 0U;
    std::uint8_t  hasFp       = 0U;
    std::uint8_t  pad0[3]{};
};

struct TasOverlayStudioSnap {
    std::uint64_t                    tapeEditGen      = 0ULL;
    std::uint32_t                    windowStartFrame = 0U;
    std::uint32_t                    fpRecentCount    = 0U;
    bool                             tapeListLoaded   = false;
    bool                             biqSetsLoaded    = false;
    std::vector<TasOverlayFrameRow>  frameWindow;
    std::vector<TasOverlayMarkerRow> markers;
    std::vector<TasOverlayTapeRow>   tapes;
    std::vector<TasOverlayBackupRow> backups;
    std::vector<TasIpcBiqSetEntry>   biqSets;
    TasDesyncFingerprint             recentFps[kOverlayRecentFpMax]{};
};

class TasOverlayUi {
public:
    static constexpr std::uint32_t kAcquireRetryIntervalTicks = 60U;

    TasOverlayUi() noexcept = default;
    ~TasOverlayUi() noexcept;

    TasOverlayUi(const TasOverlayUi&) = delete;
    TasOverlayUi& operator=(const TasOverlayUi&) = delete;

    // Lifecycle (called from TasEngine Init / main tick / Shutdown)
    void Init(TasEngine* engine, const MhwRngHostApi* host, MhwRngPluginId selfId) noexcept;
    void Shutdown(bool waitForCallbacks = true) noexcept;
    void OnMainThreadTick() noexcept;

    // Main-thread snapshot publication (leaf locks; never calls back into TasEngine)
    void PublishSnapshot(const TasShmBody& shm,
                         const TasPadChannel& livePad0,
                         bool splicedRecording,
                         const TasOverlayExtraStatePod* optExtra = nullptr) noexcept;
    void PublishStudioSnapshot(TasOverlayStudioSnap&& studioSnap) noexcept;
    void SyncHotkeysToOverlay(const TasHotkeyConfig& cfg) noexcept;

    bool IsAttached() const noexcept { return attached_.load(std::memory_order_acquire); }
    bool IsCapturingOrPanelOpen() const noexcept { return overlayOwnsInput_.load(std::memory_order_acquire); }
    void SetCapturingOrPanelOpenForTest(bool v) noexcept { overlayOwnsInput_.store(v, std::memory_order_release); }
    bool IsTabRecentlyOpen() const noexcept;
    std::uint32_t GetRequestedFrameWindowCenter() const noexcept {
        return requestedFrameCenter_.load(std::memory_order_acquire);
    }

    MhwOverlayTabHandle TabHandle() const noexcept { return tabHandle_; }
    MhwOverlayLayerHandle FrameLayerHandle() const noexcept {
        return layerFrame_.load(std::memory_order_acquire);
    }
    MhwOverlayLayerHandle CombatHpLayerHandle() const noexcept {
        return layerCombatHp_.load(std::memory_order_acquire);
    }
    MhwOverlayLayerHandle MonsterActLayerHandle() const noexcept {
        return layerMonsterAct_.load(std::memory_order_acquire);
    }
    MhwOverlayLayerHandle InputViewerLayerHandle() const noexcept {
        return layerInputViewer_.load(std::memory_order_acquire);
    }
    MhwOverlayHotkeyHandle HotkeyHandle(TasHotkeyAction action) const noexcept {
        const auto idx = static_cast<std::size_t>(action);
        return (idx < kTasHotkeyCount)
            ? hotkeyHandles_[idx].load(std::memory_order_acquire)
            : MHW_OVERLAY_INVALID_HANDLE;
    }

    // Offline unit-test & deterministic verification helpers
    bool AttachApiForTest(const MhwOverlayApi* api) noexcept;
    void InvokeTabDrawForTest(const MhwOverlayTabCtx* ctx) noexcept;
    void InvokeFrameHudForTest(const MhwOverlayFrameCtx* ctx) noexcept;
    void InvokeCombatHpHudForTest(const MhwOverlayFrameCtx* ctx) noexcept;
    void InvokeMonsterActHudForTest(const MhwOverlayFrameCtx* ctx) noexcept;
    void InvokeInputViewerHudForTest(const MhwOverlayFrameCtx* ctx) noexcept;
    void InvokeHotkeyForTest(TasHotkeyAction action) noexcept;
    void SetSubViewForTest(TasOverlaySubView sv) noexcept { activeSubView_ = sv; }
    void ResetAutoRequestsForTest() noexcept {
        autoRequestedBiq_   = false;
        autoRequestedTapes_ = false;
    }
    TasOverlaySubView ActiveSubView() const noexcept { return activeSubView_; }
    TasOverlaySnapshot CopySnapshot() const noexcept;
    TasOverlayStudioSnap CopyStudioSnapshot() const noexcept;

private:
    struct HotkeySlotCtx {
        TasOverlayUi* self = nullptr;
        std::size_t   idx  = 0U;
    };

    bool TryAcquireAndRegister(const MhwOverlayApi* explicitApi) noexcept;
    void UpdateInputOwnershipFromCallback(const MhwOverlayApi* api,
                                          const MhwOverlayDisplayInfo& disp) noexcept;
    void RegisterHotkeysLocked(const MhwOverlayApi* api, const TasHotkeyConfig& cfg) noexcept;
    void UnregisterHotkeys(const MhwOverlayApi* api,
                           const std::array<MhwOverlayHotkeyHandle, kTasHotkeyCount>& handles) noexcept;

    static void MHW_OVERLAY_CALL OnDrawTabStatic(const MhwOverlayTabCtx* ctx, void* userData);
    static void MHW_OVERLAY_CALL OnRenderFrameHudStatic(const MhwOverlayFrameCtx* ctx, void* userData);
    static void MHW_OVERLAY_CALL OnRenderCombatHpHudStatic(const MhwOverlayFrameCtx* ctx, void* userData);
    static void MHW_OVERLAY_CALL OnRenderMonsterActHudStatic(const MhwOverlayFrameCtx* ctx, void* userData);
    static void MHW_OVERLAY_CALL OnRenderInputViewerHudStatic(const MhwOverlayFrameCtx* ctx, void* userData);
    static void MHW_OVERLAY_CALL OnHotkeyTriggerStatic(MhwOverlayHotkeyHandle handle, void* userData);

    void HandleHotkeyTrigger(std::size_t idx) noexcept;

    void DrawTab(const MhwOverlayTabCtx* ctx) noexcept;
    void DrawSubViewPlay(const MhwOverlayTabCtx* ctx, const TasOverlaySnapshot& snap, const TasOverlayStudioSnap& studio, float availW) noexcept;
    void DrawSubViewStep(const MhwOverlayTabCtx* ctx, const TasOverlaySnapshot& snap, float availW) noexcept;
    void DrawSubViewFrames(const MhwOverlayTabCtx* ctx, const TasOverlaySnapshot& snap, const TasOverlayStudioSnap& studio, float availW) noexcept;
    void DrawSubViewRng(const MhwOverlayTabCtx* ctx, const TasOverlaySnapshot& snap, const TasOverlayStudioSnap& studio, float availW) noexcept;
    void DrawSubViewInfo(const MhwOverlayTabCtx* ctx, const TasOverlaySnapshot& snap, float availW) noexcept;
    void DrawSubViewConfig(const MhwOverlayTabCtx* ctx, const TasOverlaySnapshot& snap, float availW) noexcept;

    void RenderFrameHud(const MhwOverlayFrameCtx* ctx) noexcept;
    void RenderCombatHpHud(const MhwOverlayFrameCtx* ctx) noexcept;
    void RenderMonsterActHud(const MhwOverlayFrameCtx* ctx) noexcept;
    void RenderInputViewerHud(const MhwOverlayFrameCtx* ctx) noexcept;

    TasEngine*                   engine_ = nullptr;
    const MhwRngHostApi*         host_   = nullptr;
    MhwRngPluginId               selfId_ = 0U;

    mutable std::mutex           apiMx_;
    const MhwOverlayApi*         api_         = nullptr;
    MhwOverlayTabHandle          tabHandle_   = MHW_OVERLAY_INVALID_HANDLE;

    std::atomic<MhwOverlayLayerHandle> layerFrame_{ MHW_OVERLAY_INVALID_HANDLE };
    std::atomic<MhwOverlayLayerHandle> layerCombatHp_{ MHW_OVERLAY_INVALID_HANDLE };
    std::atomic<MhwOverlayLayerHandle> layerMonsterAct_{ MHW_OVERLAY_INVALID_HANDLE };
    std::atomic<MhwOverlayLayerHandle> layerInputViewer_{ MHW_OVERLAY_INVALID_HANDLE };

    std::array<std::atomic<MhwOverlayHotkeyHandle>, kTasHotkeyCount> hotkeyHandles_{};
    std::array<HotkeySlotCtx, kTasHotkeyCount>                       hotkeyCtxs_{};

    std::atomic<bool>            active_{ false };
    std::atomic<bool>            attached_{ false };
    std::atomic<bool>            overlayOwnsInput_{ false };
    std::atomic<std::uint32_t>   callbackInFlight_{ 0U };
    std::atomic<std::uint64_t>   lastTabDrawMs_{ 0ULL };
    std::atomic<std::uint32_t>   requestedFrameCenter_{ 0xFFFFFFFFU };
    std::uint32_t                retryTickCounter_ = 0U;

    // RenderingThread-owned UI view state
    TasOverlaySubView activeSubView_       = TasOverlaySubView::Play;
    std::uint32_t     dismissedRwFailCnt_  = 0U;

    // Play view state
    std::int32_t      ffToFrameInput_      = 0;
    std::int32_t      smartTargetFrame_    = 0;
    bool              smartUseTurbo_       = true;
    std::int32_t      questIdInput_        = 0;
    std::int32_t      selectedBiqSetId_    = kBiqSetAuto;
    char              tapeNameBuf_[64]{};
    char              lastSyncedTapeName_[64]{};
    bool              tapeNameEdited_      = false;
    bool              tapePickerRecWarn_   = false;

    // Step & Latch view state
    std::int32_t      condKindIdx_         = 0; // 0..10 -> TasCondStepKind 1..11
    std::int32_t      condChargeLv_        = 3;
    std::int32_t      condOcFrames_        = 3;
    std::int32_t      condCancelFilterIdx_ = 0; // 0..11 -> TasCancelStepFilter
    std::int32_t      condActId_           = 0;
    std::int32_t      condPartIdx_         = 0; // 0 = Any Part, 1..16 = Part 1..16
    std::int32_t      condMaxFrames_       = 600;
    float             latchLPolarAng_      = 0.0f;
    float             latchLPolarMag_      = 1.0f;
    float             latchRPolarAng_      = 0.0f;
    float             latchRPolarMag_      = 1.0f;
    float             latchCamPitch_       = 0.0f;
    float             latchCamYaw_         = 0.0f;
    bool              latchCamSynced_      = false;

    // Frames & Markers view state
    bool              framesFollowPlayhead_= true;
    std::uint32_t     selectedFrame_       = 0U;
    std::uint32_t     editLoadedFrame_     = 0xFFFFFFFFU;
    std::uint64_t     editLoadedGen_       = 0ULL;
    TasFrame          editFrameDraft_{};
    std::int32_t      markerFrameInput_    = 0;
    char              markerNameBuf_[64]{};

    // RNG & Tapes view state
    char              sweetspotSeqBuf_[64] = "10";
    std::int32_t      sweetspotSeqTail_    = 0; // 0=loop, 1=hold, 2=vanilla
    char              miraCmdBuf_[160]{};
    char              forkNameBuf_[64]{};
    char              renamingTape_[64]{};
    char              renameTapeBuf_[64]{};
    std::int32_t      tapeFilterMode_      = 0; // 0=All, 1=Manual, 2=Auto
    char              confirmDelTape_[64]{};
    bool              autoRequestedBiq_    = false;
    bool              autoRequestedTapes_  = false;

    mutable std::mutex           snapMx_;
    TasOverlaySnapshot           snapshot_{};

    mutable std::mutex           studioSnapMx_;
    TasOverlayStudioSnap         studioSnapshot_{};
};

} // namespace tas
