#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS Plugin — `.mtas` v1 Tape & `.fp.bin` Sidecar I/O
//  Supports `[meta]`, `[betterinq]`, `[rng]`, `[markers]`, `[inputs]` with
//  sparse RLE, camera keyframes `CAM(p,y)` / `CAM->(p,y)`, gamepad buttons/
//  sticks, AND keyboard shortcut tokens `F1..F4`, `K1..K8`.
// ============================================================================
#include "tas_equip_scratch.h"
#include "tas_types.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace tas {

constexpr std::uint32_t kMaxCgSkipDelayTicks = 3600U;

struct TasTapeMeta {
    std::uint32_t formatVersion = 1U;
    std::string   gameBuild     = "15.23-15539686";
    std::uint32_t questId       = 66845U;
    float         fps           = 60.0f;
    std::uint32_t totalFrames         = 0U;
    std::uint32_t rerecords           = 0U;
    std::string   branch              = "main";
    std::string   parentBranch;
    std::int32_t  shortcutPage        = 0;  // Initial radial/F1..F4 page (0..3; default 0 for legacy tapes)
    std::uint8_t  initialActiveDevice = 0U; // Initial sMhKeyboard+0x2C20 activeDevice (0=pad, 1=kbm)
    std::string   f0Anchor            = "post_load"; // "post_load" (legacy default) or "ctrl" (true 1st controllable frame during fade-out)
    bool          cgAutoSkip          = true; // Opening quest CG auto-skip policy at recording time (default true for legacy tapes)
    std::uint32_t cgSkipDelayTicks    = 0U;   // Skippable-CG ticks waited before skipping (0 = immediate on 1st skippable tick)

    // [betterinq]
    std::int32_t  biqSetId        = -1;
    std::string   biqSetName;
    std::int32_t  biqEquip        = 0;  // 1..224 equip loadout index, 0 = none/unknown
    std::int32_t  biqItemStore    = 0;  // 1..80 item pouch #store index, 0 = none/unknown
    std::int32_t  biqFoodId       = -1;
    std::string   biqFoodName;
    bool          biqPalicoDeploy = false;

    // [rng]
    bool                     hasRngMasterSeed = false; // True when `master_seed` was captured or parsed (even if 0)
    std::uint64_t            rngMasterSeed    = 0ULL;
    std::string              rngThkPreset;
    std::string              rngThkPresetSha256;
    std::string              rngThkDisabledTags;
    std::vector<std::string> rngThkCustomCmds;
    std::string              rngThkPresetBody; // Verbatim UTF-8 text emitted in `[thk_preset_body]` (`| ` prefixed)
    std::string              rngCritMode;
    std::string              rngCritRate     = "auto";
    std::string              rngSweetspotMode = "vanilla";

    // [equip] & [items] (Base64-encoded self-contained scratch loadout)
    bool                     hasEmbeddedEquip = false;
    TasCustomEquip           embeddedEquip{};
    bool                     hasEmbeddedItems = false;
    TasCustomItems           embeddedItems{};
    bool                     hasHiddenItemBits = false;
    std::uint8_t             hiddenItemBits[kTasHiddenItemBytes] = {};
    bool                     hasEmbeddedFood = false;
    std::int32_t             embeddedFood[8] = {};
    bool                     hasEmbeddedOptions = false;
    std::uint8_t             embeddedOptions[kTasGameOptionsBytes] = {};
};

inline bool IsEarlyCtrlF0Anchor(const std::string& anchor) noexcept {
    return anchor == "ctrl";
}

struct TasTapeMarker {
    std::uint32_t frame = 0U;
    std::string   name;
};

struct TasBatchDiffReport {
    bool               allMatch        = true;
    std::uint32_t      expectedCount   = 0U;
    std::uint32_t      actualCount     = 0U;
    std::uint32_t      comparedFrames  = 0U;
    std::uint32_t      firstDivergeIdx = 0U;
    TasFingerprintDiff firstDiff{};
    std::string        summary;
};

struct TasInputCoverageStats {
    std::uint32_t totalFrames   = 0U;
    std::uint32_t padFrames     = 0U;
    std::uint32_t cmdFrames     = 0U;
    std::uint32_t kbmFullFrames = 0U;
    std::uint32_t hotbarFrames  = 0U;
    std::uint32_t mouseFrames   = 0U;
    std::uint32_t camFrames     = 0U;
};

TasInputCoverageStats ComputeInputCoverageStats(const PagedFrameBuffer& frames) noexcept;

// ---- `.mtas` v1 Text Tape Serialization & Parsing ----

bool SerializeTapeMtas(const PagedFrameBuffer& frames,
                       const TasTapeMeta& meta,
                       const std::vector<TasTapeMarker>& markers,
                       std::string& outText,
                       std::string* outErr = nullptr);

bool ParseTapeMtas(const std::string& text,
                   PagedFrameBuffer& outFrames,
                   TasTapeMeta& outMeta,
                   std::vector<TasTapeMarker>& outMarkers,
                   std::string* outErr = nullptr);

bool SaveTapeMtas(const char* path,
                  const PagedFrameBuffer& frames,
                  const TasTapeMeta& meta,
                  const std::vector<TasTapeMarker>& markers,
                  std::string* outErr = nullptr);

bool LoadTapeMtas(const char* path,
                  PagedFrameBuffer& outFrames,
                  TasTapeMeta& outMeta,
                  std::vector<TasTapeMarker>& outMarkers,
                  std::string* outErr = nullptr);

// Fast metadata + markers loader: stops immediately at `[inputs]` without decoding frame lines.
bool LoadTapeMtasHeaderOnly(const char* path,
                            TasTapeMeta& outMeta,
                            std::vector<TasTapeMarker>& outMarkers,
                            std::string* outErr = nullptr);

// ---- `.fp.bin` 64-Byte Fingerprint Sidecar I/O & Batch Diff ----

constexpr std::uint32_t kFpBinMagic   = 0x5046544DU; // 'MTFP'
constexpr std::uint32_t kFpBinVersion = 1U;

struct TasFpBinHeader {
    std::uint32_t magic;     // kFpBinMagic
    std::uint32_t version;   // kFpBinVersion
    std::uint32_t count;     // Number of 64-byte TasDesyncFingerprint entries
    std::uint32_t entrySize; // sizeof(TasDesyncFingerprint) == 64
};
static_assert(sizeof(TasFpBinHeader) == 16, "TasFpBinHeader must be 16 bytes");

bool SaveFingerprintsBin(const char* path,
                         const TasDesyncFingerprint* fps,
                         std::size_t count,
                         std::string* outErr = nullptr);

bool LoadFingerprintsBin(const char* path,
                         std::vector<TasDesyncFingerprint>& outFps,
                         std::string* outErr = nullptr);

TasBatchDiffReport DiffFingerprintSeries(const TasDesyncFingerprint* expected,
                                         std::size_t expectedCount,
                                         const TasDesyncFingerprint* actual,
                                         std::size_t actualCount);

} // namespace tas
