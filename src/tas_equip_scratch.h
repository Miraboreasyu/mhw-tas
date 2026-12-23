#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS Plugin — Zero-Hook Scratch Loadout Runtime
//  Self-contained capture, Base64 framing, and temporary scratch-slot apply/
//  restore for player equipment, layered appearance, item/ammo pouch, bar
//  order, and radial wheels. ZERO external mod dependencies, ZERO new hooks,
//  ZERO save mutation.
// ============================================================================
#include <cstddef>
#include <cstdint>
#include <string>

namespace tas {

constexpr std::uint32_t kTasMaxPouchItems = 24U;
constexpr std::uint32_t kTasMaxPouchAmmo  = 16U;
constexpr std::uint32_t kTasItemBarSlots  = 40U;
constexpr std::uint32_t kTasAmmoBarSlots  = 40U;
constexpr std::uint32_t kTasRadialWheels  = 4U;
constexpr std::uint32_t kTasRadialSlots      = 8U;
constexpr std::size_t   kTasHiddenItemBytes  = 0x190U; // save+0x26A264..+0x26A3F4 (3200 item bits)
constexpr std::size_t   kTasGameOptionsBytes = 0x80U;  // save+0x1403D8..+0x140457 (cUserData user_options)

// TasCustomEquip.flags
enum TasCustomEquipFlags : std::uint32_t {
    kTasEquipNone              = 0U,
    kTasEquipUseRowIndices     = (1U << 0),
    kTasEquipDecoAreJewelIds   = (1U << 1),
    kTasEquipHasWeaponLayered  = (1U << 2),
    kTasEquipHasPendant        = (1U << 3),
    kTasEquipHasCustomParts    = (1U << 4),
    kTasEquipHasSafiAwaken     = (1U << 5),
    kTasEquipHasLayered        = (1U << 6),
    kTasEquipHasPigments       = (1U << 7),
};

// TasCustomItems.flags
enum TasCustomItemsFlags : std::uint32_t {
    kTasItemsNone            = 0U,
    kTasItemsHasPouch        = (1U << 0),
    kTasItemsHasItemBar      = (1U << 1),
    kTasItemsHasAmmoBar      = (1U << 2),
    kTasItemsHasRadial       = (1U << 3),
    kTasItemsHasActiveWheels = (1U << 4),
};

#pragma pack(push, 8)
struct TasItemEntry {
    std::uint32_t itemId = 0U;
    std::uint32_t count  = 0U;
};

struct TasRadialSlot {
    std::uint32_t type        = 0U;
    std::uint32_t id          = 0U;
    std::uint8_t  b0          = 0U;
    std::uint8_t  b1          = 0U;
    std::uint8_t  reserved[2] = {};
    std::uint32_t param       = 0U;
};

struct TasCustomEquip {
    std::uint32_t structSize         = 0U;
    std::uint32_t flags              = 0U;

    std::uint32_t wpType             = 0U;
    std::int32_t  wpId               = -1;
    std::uint32_t bowgunMods[5]      = {0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU, 0xFFFFFFFFU};
    std::int32_t  kinsectId          = -1;
    std::uint32_t kinsectLvl         = 0U;
    std::uint32_t specialUpgrades[3] = {};
    std::uint8_t  augExtraSlots      = 0U;
    std::uint8_t  attackAug          = 0U;
    std::uint8_t  affinityAug        = 0U;
    std::uint8_t  defenseAug         = 0U;
    std::uint8_t  decoSlotAug        = 0U;
    std::uint8_t  healthAug          = 0U;
    std::uint8_t  elementAug         = 0U;
    std::uint8_t  reserved0          = 0U;

    std::int32_t  armorIds[5]        = {-1, -1, -1, -1, -1};
    std::uint32_t armorLevels[5]     = {};
    std::int32_t  charmId            = -1;
    std::int32_t  mantleIds[2]       = {-1, -1};
    std::int8_t   mantleUpgraded[2]  = {-1, -1};
    std::uint8_t  reserved1[2]       = {};

    std::int32_t  weaponDecos[3]     = {};
    std::int32_t  armorDecos[6][3]   = {};
    std::int32_t  mantleDecos[2][3]  = {};

    // Optional cosmetic & weapon extra fields gated by kTasEquipHas*
    std::int16_t  weaponLayeredBase  = -1;
    std::int16_t  weaponLayeredParts = -1;
    std::int32_t  pendantId          = -1;
    std::uint8_t  customParts[12]    = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    std::uint16_t safiAwaken[6]      = {};
    std::int32_t  layeredIds[6]      = {-1, -1, -1, -1, -1, -1};
    std::uint32_t armorPigmentEnable    = 0U;
    std::uint32_t armorPigmentRainbow   = 0U;
    std::uint32_t armorPigmentRgba[6]   = {};
    std::uint32_t layeredPigmentEnable  = 0U;
    std::uint32_t layeredPigmentRainbow = 0U;
    std::uint32_t layeredPigmentRgba[6] = {};
};

struct TasCustomItems {
    std::uint32_t structSize                                    = 0U;
    std::uint32_t flags                                         = 0U;
    std::uint32_t itemCount                                     = 0U;
    std::uint32_t ammoCount                                     = 0U;
    TasItemEntry  items[kTasMaxPouchItems]                      = {};
    TasItemEntry  ammo[kTasMaxPouchAmmo]                        = {};
    std::uint32_t itemBarOrder[kTasItemBarSlots]                = {};
    std::uint32_t ammoBarOrder[kTasAmmoBarSlots]                = {};
    char          radialNames[kTasRadialWheels][32]             = {};
    TasRadialSlot radialSlots[kTasRadialWheels][kTasRadialSlots]= {};
    std::uint32_t activePadWheel                                = 0U;
    std::uint32_t activePcWheel                                 = 0U;
};
#pragma pack(pop)

// Backup state captured before scratch apply so exit/abort/world-leave restores cleanly.
struct TasScratchBackup {
    bool          valid          = false;
    bool          pouchReplaced  = false;
    bool          barReplaced    = false;
    bool          radialReplaced = false;
    bool          layeredTouched = false;
    std::int32_t  layeredIds[6]  = {-1, -1, -1, -1, -1, -1};
    std::uint32_t armorPigmentEnable    = 0U;
    std::uint32_t armorPigmentRainbow   = 0U;
    std::uint32_t armorPigmentRgba[6]   = {};
    std::uint32_t layeredPigmentEnable  = 0U;
    std::uint32_t layeredPigmentRainbow = 0U;
    std::uint32_t layeredPigmentRgba[6] = {};
    char          radialNames[kTasRadialWheels][32]              = {};
    TasRadialSlot radialSlots[kTasRadialWheels][kTasRadialSlots] = {};
    std::uint32_t radialWheelPad = 0U;
    std::uint32_t radialWheelPc  = 0U;
    bool          hiddenItemsTouched = false;
    std::uint8_t  hiddenItemBits[kTasHiddenItemBytes] = {};
    bool          foodTouched = false;
    std::int32_t  foodStats[8] = {};
    bool          gameOptionsTouched = false;
    std::uint8_t  gameOptions[kTasGameOptionsBytes] = {};
    bool          hasPlayerWpCosmetics = false;
    std::uint32_t playerWpType         = 0xFFFFFFFFU;
    std::int16_t  playerWpLayeredBase  = -1;
    std::int16_t  playerWpLayeredParts = -1;
    std::int32_t  playerWpPendant      = -1;
    bool          collabGesturesTouched = false;
    std::uint32_t savedCollabBitsIgni   = 0U; // save+0x1024F0 bit 3  (Witcher 3 Igni)
    std::uint32_t savedCollabBitsJump   = 0U; // save+0x1024D4 bit 27 (FF14 Dragoon Jump)
    std::uint32_t savedCollabBitsRe     = 0U; // save+0x1025D0 bit 9  (RE collab gestures)
    std::uintptr_t savedWitcherQuestWordOff = 0U; // save+0x104C20+(idx>>5)*4 (Q0xC6DE clear bit)
    std::uint32_t  savedWitcherQuestBitMask = 0U;
    std::uint32_t  savedWitcherQuestOrigWord= 0U;
};

inline bool HasAnyScratchBackup(const TasScratchBackup& b) noexcept {
    return b.valid || b.pouchReplaced || b.barReplaced || b.radialReplaced ||
           b.layeredTouched || b.hiddenItemsTouched || b.foodTouched ||
           b.gameOptionsTouched || b.collabGesturesTouched ||
           (b.savedWitcherQuestWordOff != 0U && b.savedWitcherQuestBitMask != 0U);
}

struct TasScratchApplyOptions {
    bool applyLayered     = false; // Default false: preserve player's own layered armor & pigments
    bool applyItems       = true;  // Apply pouch items, ammo pouch, item/ammo bar order, and radial wheels
    bool preserveMantleCd = true;
    bool reloadVisuals    = true;  // Set false for save-only apply before uPlayer spawns during loading
};

// ---- Base64 + Framed CRC32 Serialization (pure offline, zero game deps) ----

std::string EncodeCustomEquipBase64(const TasCustomEquip& eq);
bool DecodeCustomEquipBase64(const std::string& b64, TasCustomEquip& outEq, std::string* outErr = nullptr);

std::string EncodeCustomItemsBase64(const TasCustomItems& items);
bool DecodeCustomItemsBase64(const std::string& b64, TasCustomItems& outItems, std::string* outErr = nullptr);

std::string EncodeHiddenItemBitsBase64(const std::uint8_t bits[kTasHiddenItemBytes]);
bool DecodeHiddenItemBitsBase64(const std::string& b64, std::uint8_t outBits[kTasHiddenItemBytes], std::string* outErr = nullptr);

std::string EncodeFoodStatsBase64(const std::int32_t stats[8]);
bool DecodeFoodStatsBase64(const std::string& b64, std::int32_t outStats[8], std::string* outErr = nullptr);

std::string EncodeGameOptionsBase64(const std::uint8_t opts[kTasGameOptionsBytes]);
bool DecodeGameOptionsBase64(const std::string& b64, std::uint8_t outOpts[kTasGameOptionsBytes], std::string* outErr = nullptr);

// Pure offline helper: returns true for gameplay/control/camera/input option byte offsets
// within `save + 0x1403D8` (`0x00..0x7F`) that affect TAS determinism (excluding HUD/vibration/icons).
bool IsDeterminismCriticalGameOptionOffset(std::size_t relOff) noexcept;
void ApplyGameOptionsMasked(std::uint8_t dst[kTasGameOptionsBytes],
                            const std::uint8_t src[kTasGameOptionsBytes]) noexcept;

// ---- Live Game Main-Thread Scratch Loadout Operations (0 Hooks) ----

bool CaptureCurrentEquipFromGame(std::uintptr_t exeBase, TasCustomEquip& outEq) noexcept;
bool CaptureCurrentItemsFromGame(std::uintptr_t exeBase, TasCustomItems& outItems) noexcept;
bool CaptureHiddenItemBitsFromGame(std::uintptr_t exeBase, std::uint8_t outBits[kTasHiddenItemBytes]) noexcept;
bool CaptureCurrentFoodFromGame(std::uintptr_t exeBase, std::int32_t outStats[8]) noexcept;
bool ApplyFoodStatsToGame(std::uintptr_t exeBase, const std::int32_t stats[8], TasScratchBackup& backup) noexcept;
bool CaptureGameOptionsFromGame(std::uintptr_t exeBase, std::uint8_t outOpts[kTasGameOptionsBytes]) noexcept;
bool ApplyGameOptionsToGame(std::uintptr_t exeBase,
                            const std::uint8_t opts[kTasGameOptionsBytes],
                            TasScratchBackup& backup) noexcept;

// Early save-only apply of items/bar/radial/hidden-item bits (safe during quest load before HUD init).
bool ApplyItemsOnlyToSaveEarly(std::uintptr_t exeBase,
                               const TasCustomItems* optItems,
                               const std::uint8_t* optHiddenBits,
                               TasScratchBackup& backup) noexcept;

// Read directly from player's saved Equipment Loadout (1..224) and Item Loadout (1..80)
// without equipping them or mutating the save.
bool CaptureEquipFromSavedLoadout(std::uintptr_t exeBase,
                                  std::uint32_t oneBasedSlot,
                                  TasCustomEquip& outEq) noexcept;
bool CaptureItemsFromSavedLoadout(std::uintptr_t exeBase,
                                  std::uint32_t oneBasedDisplaySlot,
                                  bool includeRadial,
                                  TasCustomItems& outItems) noexcept;

struct TasSharpnessDiag {
    std::uint32_t wpType       = 0xFFFFFFFFU;
    std::int32_t  wpId         = -1;
    std::int32_t  sharpTableId = -1;
    std::int32_t  sharpTier    = -1;
    std::int32_t  handiLv      = -1;
    std::int32_t  maxSharp     = -1;
    std::int32_t  curSharp     = -1;
    std::uint8_t  ownerMatch   = 0U;
};

struct TasItemBarCursorDiag {
    std::int32_t  prevCur      = -1;
    std::int32_t  newCur       = -1;
    std::uint32_t count        = 0U;
    std::uint32_t targetItemId = 0U;
    std::uint32_t slot0Type    = 0U;
    std::uint32_t slot0Id      = 0U;
    std::uint32_t slot1Type    = 0U;
    std::uint32_t slot1Id      = 0U;
};

struct TasRadialGestureDiag {
    std::uint32_t w0s0Type   = 0U;
    std::uint32_t w0s0Id     = 0U;
    std::uint32_t w1s0Type   = 0U;
    std::uint32_t w1s0Id     = 0U;
    std::uint32_t w1s1Type   = 0U;
    std::uint32_t w1s1Id     = 0U;
    std::uint32_t w1s2Type   = 0U;
    std::uint32_t w1s2Id     = 0U;
    std::uint32_t padWheel   = 0xFFFFFFFFU;
    std::uint32_t pcWheel    = 0xFFFFFFFFU;
    std::uint8_t  pcBarType  = 0xFFU; // save+0x14040E
    std::uint8_t  igniBit    = 0U;    // (save+0x1024F0 >> 3) & 1
    std::uint8_t  g49Unl     = 0U;    // FUN_14059D960(0x31, 0, save)
    std::uint8_t  g49Use     = 0U;    // FUN_14059DCF0(0x31)
    std::uint8_t  g1Use      = 0U;    // FUN_14059DCF0(1)
    std::uint8_t  p0Use      = 0U;    // FUN_14059DE50(0)
    std::uint32_t item3bcCnt = 0U;    // FUN_141896DF0(0x3BC, 0)
};

bool IsScratchEquipFlagActive(std::uintptr_t exeBase) noexcept;
std::int32_t ReadLiveWeaponSharpness(std::uintptr_t mainPl) noexcept;
bool ReadLiveWeaponSharpnessDiag(std::uintptr_t exeBase, std::uintptr_t mainPl, TasSharpnessDiag& outDiag) noexcept;
bool ReadLiveRadialGestureDiag(std::uintptr_t exeBase, TasRadialGestureDiag& outDiag) noexcept;
bool ResetHudItemBarCursorToFirst(std::uintptr_t exeBase,
                                  std::uint32_t targetItemBarToken = 0U,
                                  TasItemBarCursorDiag* outDiag = nullptr) noexcept;

bool ApplyScratchLoadoutToGame(std::uintptr_t exeBase,
                               std::uintptr_t mainPl,
                               const TasCustomEquip& eq,
                               const TasCustomItems* optItems,
                               const std::uint8_t* optHiddenBits,
                               const TasScratchApplyOptions& opts,
                               TasScratchBackup& backup) noexcept;

// Full explicit restore (scratch slots + pouch + bar + radial + layered/pigments + player visual/skill reload).
bool RestoreScratchLoadoutOnGame(std::uintptr_t exeBase,
                                 std::uintptr_t mainPl,
                                 TasScratchBackup& backup) noexcept;

// Fallback restore after the game's native quest-exit FUN_14134FEE0(save, 0) already cleared save+0x2691A0.
// Returns true if restored (or nothing to restore); retains backup untouched on false so caller can retry.
bool RestoreScratchOverridesOnlyOnGame(std::uintptr_t exeBase,
                                       TasScratchBackup& backup) noexcept;

// Chain-safe hook on cUserData::restoreArenaEquip (0x14134FEE0) so pre-F0 scratch loadouts
// survive aArea::stageInit (0x1402540D9) into native uPlayer/uWeaponMain spawn with ZERO
// reloadPlayerVisuals() calls at Frame 0. Safe in any E9 hook-chain load order.
bool InstallScratchStagePersistHook(std::uintptr_t exeBase, std::uintptr_t exeEnd,
                                    bool* outChained = nullptr,
                                    char* errBuf = nullptr, std::size_t errCap = 0U) noexcept;
void UninstallScratchStagePersistHook(std::uint32_t maxDrainMs = 500U) noexcept;
void SetScratchPersistStageInit(bool enable) noexcept;
std::uint32_t GetScratchStageInitSuppressCount() noexcept;
void ResetScratchStageInitSuppressCount() noexcept;

} // namespace tas
