#include "tas_equip_scratch.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace tas {

namespace {

// ============================================================================
//  MHW:I 15.23 (Steam Build 15539686, ImageBase = 0x140000000) RVAs & Offsets
//  Self-contained subset required for capture & zero-hook scratch apply/restore.
// ============================================================================

constexpr std::uintptr_t kRvaPQuest                = 0x500ED30U;
constexpr std::uintptr_t kRvaPPlayer               = 0x500ECA0U;
constexpr std::uintptr_t kRvaPUserData             = 0x5013950U;
constexpr std::uintptr_t kRvaPResidentData         = 0x5011F00U;
constexpr std::uintptr_t kRvaPArmorDataList        = 0x5012128U;
constexpr std::uintptr_t kRvaPKeybindA             = 0x51C53B0U;
constexpr std::uintptr_t kRvaPKeybindB             = 0x51C53F0U;
constexpr std::uintptr_t kRvaPMhGUI                = 0x51C4640U;
constexpr std::uintptr_t kGuiOffItemWindow         = 0x140C0U;
constexpr std::uintptr_t kGuiOffItemBarDirty       = 0x14773U;
constexpr std::uintptr_t kItemWinOffItemCursor     = 0x3CF0U;
constexpr std::uintptr_t kItemWinOffAmmoCursor     = 0x3CF4U;
constexpr std::uintptr_t kItemWinOffPlayer         = 0x4548U;
constexpr std::uintptr_t kRvaFnHudItemWinRefreshIt = 0x1E2E620U;
constexpr std::uintptr_t kRvaFnHudItemWinRefreshAm = 0x1E2EE10U;

constexpr std::uintptr_t kRvaFnApplyAcEquipSave    = 0x1367150U;
constexpr std::uintptr_t kRvaFnRestoreArenaEquip   = 0x134FEE0U;
constexpr std::uintptr_t kRvaFnGetSelectedSave     = 0x1B8DBB0U;
constexpr std::uintptr_t kRvaFnGetMainPlayer       = 0x1B42010U;
constexpr std::uintptr_t kRvaFnIsInQuest           = 0x1B5A100U;
constexpr std::uintptr_t kRvaFnGetSafiSetSkill     = 0x0B1BF70U;
constexpr std::uintptr_t kRvaFnJewelToItemId       = 0x1896CB0U;
constexpr std::uintptr_t kRvaFnGetMeleeWpById      = 0x1374820U;
constexpr std::uintptr_t kRvaFnGetMeleeWpByRow     = 0x197E860U;
constexpr std::uintptr_t kRvaFnGetRangedWpById     = 0x1374A90U;
constexpr std::uintptr_t kRvaFnGetRangedWpByRow    = 0x197E8A0U;
constexpr std::uintptr_t kRvaFnGetKinsectById      = 0x197E690U;
constexpr std::uintptr_t kRvaFnGetKinsectByRow     = 0x197E6B0U;
constexpr std::uintptr_t kRvaFnGetArmorBySlotId    = 0x1671510U;
constexpr std::uintptr_t kRvaFnGetArmorByRow       = 0x1671540U;
constexpr std::uintptr_t kRvaFnIsMantleUpgraded    = 0x1672C20U;
constexpr std::uintptr_t kRvaFnCreateInfoCtor      = 0x199FA20U;
constexpr std::uintptr_t kRvaFnFillCreateInfo      = 0x19A63A0U;
constexpr std::uintptr_t kRvaFnWriteBackCreateInfo = 0x2044960U;
constexpr std::uintptr_t kRvaFnReloadPlayerVisuals = 0x2041700U;
constexpr std::uintptr_t kRvaFnAddItemToPouch      = 0x18951E0U;
constexpr std::uintptr_t kRvaFnItemIdToBarToken    = 0x1354C40U;
constexpr std::uintptr_t kRvaFnBarTokenToItemId    = 0x1354D40U;
constexpr std::uintptr_t kRvaFnSanitizeItemBar     = 0x134FA30U;
constexpr std::uintptr_t kRvaFnAppendItemBar       = 0x13687F0U;
constexpr std::uintptr_t kRvaFnRefreshKeybindsA    = 0x0486290U;
constexpr std::uintptr_t kRvaFnRefreshKeybindsB    = 0x0489E70U;
constexpr std::uintptr_t kRvaFnSaveGetMantle       = 0x1353360U;
constexpr std::uintptr_t kRvaFnSkillEquipSlotCtor  = 0x13A0120U;
constexpr std::uintptr_t kRvaFnUPlayerBuildSkillEq = 0x19A7450U;
constexpr std::uintptr_t kRvaFnPlSkillCtrlRebuild  = 0x12F82B0U;
constexpr std::uintptr_t kRvaFnStatusMgrDirty      = 0x11BFD40U;
constexpr std::uintptr_t kRvaFnPlMasterActiveMantle= 0x118F7D0U;
constexpr std::uintptr_t kRvaFnPlMasterRemoveMantle= 0x118F3D0U;
constexpr std::uintptr_t kRvaFnWpGetSharpnessMax   = 0x2117380U;
constexpr std::uintptr_t kRvaFnGetSkillLevel       = 0x12F80F0U;
constexpr std::uintptr_t kRvaFnWpInitStats         = 0x2115AD0U;
constexpr std::uintptr_t kRvaFnIsGestureUnlocked   = 0x059D960U; // bool(int id, char shop, cUserData* save)
constexpr std::uintptr_t kRvaFnIsGestureUsable     = 0x059DCF0U; // bool(int id)
constexpr std::uintptr_t kRvaFnIsPoseUsable        = 0x059DE50U; // bool(int id)
constexpr std::uintptr_t kRvaFnGetItemCount        = 0x1896DF0U; // uint32(int itemId, int where)
constexpr std::uintptr_t kSaveOffPcBarType         = 0x14040EU;  // uint8 PC shortcut bar type (0=T1,1=T2,2=Off)
constexpr std::uintptr_t kSaveOffGameOptions       = 0x1403D8U;  // 0x80 bytes: cUserData user_options block

// cUserData (save) offsets
constexpr std::uintptr_t kSaveOffCritSec           = 0x08U;
constexpr std::uintptr_t kSaveOffCurEquipSlots     = 0xA8U;
constexpr std::uintptr_t kSaveOffCurMantles        = 0xC4U;
constexpr std::uintptr_t kSaveOffItemPouch         = 0x38080U;
constexpr std::uintptr_t kSaveOffAmmoPouch         = 0x38200U;
constexpr std::uintptr_t kSaveOffMaterialPouch     = 0x38380U;
constexpr std::uintptr_t kSaveOffLayeredBak        = 0x38550U;
constexpr std::uintptr_t kSaveOffItemPouchBak      = 0x38568U;
constexpr std::uintptr_t kSaveOffAmmoPouchBak      = 0x386E8U;
constexpr std::uintptr_t kSaveOffMaterialPouchBak  = 0x38868U;
constexpr std::uintptr_t kSaveOffEquipBox          = 0x41068U;
constexpr std::uintptr_t kEquipWorkStride          = 0x98U;
constexpr std::uint32_t  kEquipBoxCount            = 0x9C4U;
constexpr std::uintptr_t kSaveOffArenaWeapon       = 0x9DCC8U;
constexpr std::uintptr_t kSaveOffLayeredIds        = 0xE7434U;
constexpr std::uintptr_t kSaveOffArmorPigments     = 0xE9280U;
constexpr std::uintptr_t kSaveOffLayeredPigments   = 0xE92A0U;
constexpr std::uintptr_t kSaveOffMantleWorks       = 0xE92E8U;
constexpr std::uint32_t  kMantleWorkCount          = 0x80U;
constexpr std::uintptr_t kSaveOffItemBarOrder      = 0xEDF38U;
constexpr std::uintptr_t kSaveOffAmmoBarOrder      = 0xEDFD8U;
constexpr std::uintptr_t kSaveOffItemBarPrev       = 0xEE078U;
constexpr std::uintptr_t kSaveOffItemBarBak        = 0xF1278U;
constexpr std::uintptr_t kSaveOffRadialNames       = 0xF45B8U;
constexpr std::uintptr_t kSaveOffRadialSlots       = 0xF4638U;
constexpr std::uintptr_t kSaveOffRadialWheelPad    = 0xF4938U;
constexpr std::uintptr_t kUserOffRadialWheelPc     = 0x17CA8U;
constexpr std::uintptr_t kSaveOffIsArenaEquip      = 0x2691A0U;
constexpr std::uintptr_t kSaveOffHasBarBackup      = 0x2691A1U;
constexpr std::uintptr_t kSaveOffHiddenItemBits    = 0x26A264U; // 0x190 bytes (3200 item bits)
// Quest-earned collab gesture unlock bitfields in cUserData (verified in FUN_14059D960 / FUN_14135C230):
constexpr std::uintptr_t kSaveOffCollabBitJump     = 0x1024D4U; // bit 27 (0x08000000): FF14 Dragoon Jump
constexpr std::uintptr_t kSaveOffCollabBitIgni     = 0x1024F0U; // bit 3  (0x00000008): Witcher 3 Igni Sign
constexpr std::uintptr_t kSaveOffCollabBitRe       = 0x1025D0U; // bit 9  (0x00000200): Resident Evil collab
constexpr std::uint32_t  kCollabMaskJump           = (1U << 27);
constexpr std::uint32_t  kCollabMaskIgni           = (1U << 3);
constexpr std::uint32_t  kCollabMaskRe             = (1U << 9);
// Quest-complete bitfield checked by FUN_14134C370 -> CheckQuestComplete(save, 0xC6DE):
// if Q0xC6DE (Witcher 3) is not cleared, sMhGUI stage init (0x141AE4360) wipes all type=11 radial slots!
constexpr std::uintptr_t kRvaQuestCompleteTable    = 0x324FAC0U; // int32[] quest IDs terminated by -1
constexpr std::uintptr_t kSaveOffQuestCompleteBits = 0x104C20U;
constexpr std::int32_t   kQuestIdWitcherCollab     = 0xC6DE;
constexpr std::uintptr_t kRvaPFood                 = 0x500ECA0U; // canteen global (+0x19A8 = int32[8])
constexpr std::uintptr_t kFoodOffStats             = 0x19A8U;
constexpr std::uintptr_t kSaveOffItemSets          = 0x738U;
constexpr std::uintptr_t kItemSetStride            = 0x768U;
constexpr std::uint32_t  kItemSetCount             = 120U;
constexpr std::uint32_t  kItemSetUiCount           = 80U;
constexpr std::uintptr_t kSaveOffItemSetIndices    = 0x37FF8U;
constexpr std::uintptr_t kSaveOffItemSetPopBits    = 0x38070U;
constexpr std::uintptr_t kSaveOffEquipLoadouts     = 0x10CBE8U;
constexpr std::uintptr_t kEquipLoadoutStride       = 0x2B0U;
constexpr std::uint32_t  kEquipLoadoutCount        = 224U;

// cEquipWork offsets
constexpr std::uintptr_t kEquipOffEquipType        = 0x18U;
constexpr std::uintptr_t kEquipOffKind             = 0x20U;
constexpr std::uintptr_t kEquipOffId               = 0x24U;
constexpr std::uintptr_t kEquipOffLevel            = 0x28U;
constexpr std::uintptr_t kEquipOffDecos            = 0x30U;
constexpr std::uintptr_t kEquipOffBowgunMods       = 0x3CU;
constexpr std::uintptr_t kEquipOffPendant          = 0x64U;
constexpr std::uintptr_t kEquipOffCustomParts      = 0x7AU;
constexpr std::uintptr_t kEquipOffLayeredBase      = 0x86U;
constexpr std::uintptr_t kEquipOffLayeredParts     = 0x88U;
constexpr std::uintptr_t kEquipOffSafiAwaken       = 0x8AU;

// uPlayer & createInfo offsets
constexpr std::uintptr_t kPlayerOffHmCtrl          = 0x14F8U;
constexpr std::uintptr_t kPlayerOffStatusMgr       = 0x7D20U;
constexpr std::uintptr_t kPlayerOffWeapon          = 0x76B0U;
constexpr std::uintptr_t kWeaponOffOwner           = 0x09B0U;
constexpr std::uintptr_t kWeaponOffType            = 0x09F8U;
constexpr std::uintptr_t kWeaponOffId              = 0x09FCU;
constexpr std::uintptr_t kWeaponOffSharpTableId    = 0x1D0CU;
constexpr std::uintptr_t kWeaponOffSharpTier       = 0x1D10U;
constexpr std::uintptr_t kWeaponOffSharpness       = 0x20F8U;
constexpr std::uintptr_t kItemWinOffEntries        = 0x4570U; // stride 0x18: +0=type, +4=id
constexpr std::uintptr_t kItemWinOffEntryCount     = 0x5D68U; // uint64_t count
constexpr std::size_t    kItemWinEntryStride       = 0x18U;
constexpr std::uintptr_t kPlayerOffSkillCtrl       = 0x126D8U;
constexpr std::uintptr_t kCreateInfoOffWpBlock     = 0x1D8U;
constexpr std::size_t    kCreateInfoWpBlockSize    = 0x94U;
constexpr std::uintptr_t kCreateInfoOffPendant     = 0x22CU;
constexpr std::uintptr_t kCreateInfoOffSafiSkill   = 0x230U;
constexpr std::uintptr_t kCreateInfoOffWpLayBase   = 0x244U;
constexpr std::uintptr_t kCreateInfoOffWpLayParts  = 0x248U;
constexpr std::uintptr_t kCreateInfoOffCustomPts   = 0x24CU;
constexpr std::uintptr_t kCreateInfoOffSafiAwaken  = 0x260U;
constexpr std::uintptr_t kPlMasterOffMantleCds     = 0xE0CU;

constexpr std::size_t    kSkillSlotSize            = 0x54U;
constexpr std::size_t    kSkillSlotCount           = 9U;
constexpr std::size_t    kSkillEquipBufSize        = kSkillSlotSize * kSkillSlotCount;
constexpr std::uint32_t  kMaxJewelIndex            = 0x194U;
constexpr std::uint32_t  kJewelCacheCap            = 2048U;

// ============================================================================
//  Base64 + Framed CRC32 (Pure Offline)
// ============================================================================

constexpr std::uint32_t kBlobMagicEquip    = 0x514C544DU; // 'MTLQ'
constexpr std::uint32_t kBlobMagicItems    = 0x5449544DU; // 'MTIT'
constexpr std::uint32_t kBlobMagicItemHide = 0x4849544DU; // 'MTIH'
constexpr std::uint32_t kBlobMagicFood     = 0x4446544DU; // 'MTFD'
constexpr std::uint32_t kBlobMagicOptions  = 0x504F544DU; // 'MTOP'
constexpr std::uint32_t kBlobVersion    = 1U;

struct TasBlobHeader {
    std::uint32_t magic;
    std::uint32_t version;
    std::uint32_t payloadSize;
    std::uint32_t crc32;
};
static_assert(sizeof(TasBlobHeader) == 16U, "TasBlobHeader must be 16 bytes");

std::uint32_t ComputeCrc32(const std::uint8_t* data, std::size_t len) noexcept {
    std::uint32_t crc = 0xFFFFFFFFU;
    for (std::size_t i = 0U; i < len; ++i) {
        crc ^= static_cast<std::uint32_t>(data[i]);
        for (int b = 0; b < 8; ++b) {
            const std::uint32_t mask = static_cast<std::uint32_t>(-static_cast<std::int32_t>(crc & 1U));
            crc = (crc >> 1U) ^ (0xEDB88320U & mask);
        }
    }
    return ~crc;
}

std::string Base64Encode(const std::uint8_t* data, std::size_t len) {
    static constexpr char kTable[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2U) / 3U) * 4U);
    for (std::size_t i = 0U; i < len; i += 3U) {
        const std::uint32_t a = data[i];
        const std::uint32_t b = (i + 1U < len) ? data[i + 1U] : 0U;
        const std::uint32_t c = (i + 2U < len) ? data[i + 2U] : 0U;
        const std::uint32_t v = (a << 16U) | (b << 8U) | c;
        out.push_back(kTable[(v >> 18U) & 0x3FU]);
        out.push_back(kTable[(v >> 12U) & 0x3FU]);
        out.push_back((i + 1U < len) ? kTable[(v >> 6U) & 0x3FU] : '=');
        out.push_back((i + 2U < len) ? kTable[v & 0x3FU] : '=');
    }
    return out;
}

int Base64DecodeChar(char ch) noexcept {
    if (ch >= 'A' && ch <= 'Z') return ch - 'A';
    if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
    if (ch >= '0' && ch <= '9') return ch - '0' + 52;
    if (ch == '+') return 62;
    if (ch == '/') return 63;
    return -1;
}

bool Base64Decode(const std::string& in, std::vector<std::uint8_t>& out) {
    out.clear();
    constexpr std::size_t kMaxBase64InputChars = 1024U * 1024U;
    if (in.empty() || in.size() > kMaxBase64InputChars || (in.size() % 4U) != 0U) return false;
    out.reserve((in.size() / 4U) * 3U);
    for (std::size_t i = 0U; i < in.size(); i += 4U) {
        const char c0 = in[i];
        const char c1 = in[i + 1U];
        const char c2 = in[i + 2U];
        const char c3 = in[i + 3U];
        const int v0 = Base64DecodeChar(c0);
        const int v1 = Base64DecodeChar(c1);
        if (v0 < 0 || v1 < 0) return false;
        const bool p2 = (c2 == '=');
        const bool p3 = (c3 == '=');
        if (p2 && !p3) return false;
        if ((p2 || p3) && (i + 4U != in.size())) return false;
        const int v2 = p2 ? 0 : Base64DecodeChar(c2);
        const int v3 = p3 ? 0 : Base64DecodeChar(c3);
        if ((!p2 && v2 < 0) || (!p3 && v3 < 0)) return false;
        // Reject non-canonical non-zero unused padding bits.
        if (p2 && p3 && (v1 & 0x0F) != 0) return false;
        if (!p2 && p3 && (v2 & 0x03) != 0) return false;
        const std::uint32_t triple =
            (static_cast<std::uint32_t>(v0) << 18U) |
            (static_cast<std::uint32_t>(v1) << 12U) |
            (static_cast<std::uint32_t>(v2) << 6U) |
            static_cast<std::uint32_t>(v3);
        out.push_back(static_cast<std::uint8_t>((triple >> 16U) & 0xFFU));
        if (!p2) out.push_back(static_cast<std::uint8_t>((triple >> 8U) & 0xFFU));
        if (!p3) out.push_back(static_cast<std::uint8_t>(triple & 0xFFU));
    }
    return true;
}

template <typename T>
std::string EncodeFramedPod(std::uint32_t magic, const T& pod) {
    TasBlobHeader hdr{};
    hdr.magic       = magic;
    hdr.version     = kBlobVersion;
    hdr.payloadSize = static_cast<std::uint32_t>(sizeof(T));
    hdr.crc32       = ComputeCrc32(reinterpret_cast<const std::uint8_t*>(&pod), sizeof(T));

    std::vector<std::uint8_t> buf(sizeof(hdr) + sizeof(T));
    std::memcpy(buf.data(), &hdr, sizeof(hdr));
    std::memcpy(buf.data() + sizeof(hdr), &pod, sizeof(T));
    return Base64Encode(buf.data(), buf.size());
}

template <typename T>
bool DecodeFramedPod(const std::string& b64,
                     std::uint32_t expectedMagic,
                     T& outPod,
                     std::string* outErr) {
    std::vector<std::uint8_t> buf;
    if (!Base64Decode(b64, buf)) {
        if (outErr) *outErr = "invalid base64 encoding";
        return false;
    }
    if (buf.size() < sizeof(TasBlobHeader)) {
        if (outErr) *outErr = "blob truncated before header";
        return false;
    }
    TasBlobHeader hdr{};
    std::memcpy(&hdr, buf.data(), sizeof(hdr));
    if (hdr.magic != expectedMagic) {
        if (outErr) *outErr = "blob magic mismatch";
        return false;
    }
    if (hdr.version != kBlobVersion) {
        if (outErr) *outErr = "unsupported blob version";
        return false;
    }
    if (hdr.payloadSize != sizeof(T) || buf.size() != sizeof(hdr) + sizeof(T)) {
        if (outErr) *outErr = "blob payload size mismatch";
        return false;
    }
    const std::uint8_t* payload = buf.data() + sizeof(hdr);
    if (ComputeCrc32(payload, sizeof(T)) != hdr.crc32) {
        if (outErr) *outErr = "blob CRC32 mismatch";
        return false;
    }
    std::memcpy(&outPod, payload, sizeof(T));
    outPod.structSize = static_cast<std::uint32_t>(sizeof(T));
    return true;
}

// ============================================================================
//  Internal Live-Game Structs & Safe Memory Helpers
// ============================================================================

#pragma pack(push, 1)
struct CAcEquip {
    std::uint64_t vft;
    std::uint32_t mId;
    std::uint32_t mWpType;
    std::uint32_t mWpId;
    std::uint32_t mBowgunMods[5];
    std::int32_t  mArmors[5];
    std::int32_t  mCharm;
    std::uint32_t mMantles[2];
    std::uint32_t mArmorLevels[5];
    std::uint8_t  mMantle1Upgraded;
    std::uint8_t  mMantle2Upgraded;
    std::uint8_t  pad_05E[2];
    std::uint32_t mWeaponDecos[3];
    std::uint32_t mArmorDecoSlot1[6];
    std::uint32_t mArmorDecoSlot2[6];
    std::uint32_t mArmorDecoSlot3[6];
    std::uint32_t mMantleDecoSlot1[2];
    std::uint32_t mMantleDecoSlot2[2];
    std::uint32_t mMantleDecoSlot3[2];
    std::uint32_t mKinsectId;
    std::uint32_t mKinsectLvl;
    std::uint32_t mSpecialUpgrades[3];
    std::uint8_t  mAugExtraSlots;
    std::uint8_t  mAttackAug;
    std::uint8_t  mAffinityAug;
    std::uint8_t  mDefenseAug;
    std::uint8_t  mDecoSlotAug;
    std::uint8_t  mHealthAug;
    std::uint8_t  mElementAug;
    std::uint8_t  pad_0E7;
    std::uint32_t mItemIds[24];
    std::uint32_t mItemCounts[24];
    std::uint32_t mAmmoIds[16];
    std::uint32_t mAmmoCounts[16];
};
#pragma pack(pop)
static_assert(sizeof(CAcEquip) == 0x228U, "CAcEquip size mismatch");

struct PigmentData {
    std::uint32_t armorEnable    = 0U;
    std::uint32_t armorRainbow   = 0U;
    std::uint32_t armorRgba[6]   = {};
    std::uint32_t layeredEnable  = 0U;
    std::uint32_t layeredRainbow = 0U;
    std::uint32_t layeredRgba[6] = {};
};

struct WeaponExtras {
    bool          hasLayered = false;
    std::int32_t  layered[6] = {-1, -1, -1, -1, -1, -1};
    bool          hasPigments = false;
    PigmentData   pigments{};
    bool          hasWeaponLayered = false;
    std::int16_t  weaponLayeredBase = -1;
    std::int16_t  weaponLayeredParts = -1;
    bool          hasPendant = false;
    std::int32_t  pendantId = -1;
    bool          hasCustomParts = false;
    std::uint8_t  customParts[12] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
                                     0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    bool          hasSafiAwaken = false;
    std::uint16_t safiAwaken[6] = {};

    bool HasWeaponFields() const noexcept {
        return hasWeaponLayered || hasPendant || hasCustomParts || hasSafiAwaken;
    }
};

inline bool Readable(std::uintptr_t a, std::size_t n) noexcept {
    if (a < 0x10000U || n == 0U) return false;
    __try {
        volatile const std::uint8_t* p = reinterpret_cast<const std::uint8_t*>(a);
        (void)p[0];
        if (n > 1U) (void)p[n - 1U];
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline std::uintptr_t FastRdPtr(std::uintptr_t a) noexcept {
    std::uintptr_t v = 0U;
    std::memcpy(&v, reinterpret_cast<const void*>(a), sizeof(v));
    return v;
}
inline std::uint32_t FastRd32(std::uintptr_t a) noexcept {
    std::uint32_t v = 0U;
    std::memcpy(&v, reinterpret_cast<const void*>(a), sizeof(v));
    return v;
}
inline std::uint16_t FastRd16(std::uintptr_t a) noexcept {
    std::uint16_t v = 0U;
    std::memcpy(&v, reinterpret_cast<const void*>(a), sizeof(v));
    return v;
}
inline std::uint8_t FastRd8(std::uintptr_t a) noexcept {
    std::uint8_t v = 0U;
    std::memcpy(&v, reinterpret_cast<const void*>(a), sizeof(v));
    return v;
}

inline std::uintptr_t RdPtr(std::uintptr_t a) noexcept { return Readable(a, 8U) ? FastRdPtr(a) : 0U; }
inline std::uint32_t  Rd32(std::uintptr_t a)  noexcept { return Readable(a, 4U) ? FastRd32(a)  : 0U; }
inline std::uint16_t  Rd16(std::uintptr_t a)  noexcept { return Readable(a, 2U) ? FastRd16(a)  : 0U; }
inline std::uint8_t   Rd8(std::uintptr_t a)   noexcept { return Readable(a, 1U) ? FastRd8(a)   : 0U; }

CAcEquip MakeEmptyAcEquip() noexcept {
    CAcEquip e{};
    for (int i = 0; i < 5; ++i) e.mBowgunMods[i] = 0xFFFFFFFFU;
    for (int i = 0; i < 5; ++i) e.mArmors[i] = -1;
    e.mCharm = -1;
    e.mMantles[0] = 0xFFFFFFFFU;
    e.mMantles[1] = 0xFFFFFFFFU;
    e.mKinsectId = 0xFFFFFFFFU;
    return e;
}

std::uintptr_t GetActiveSave(std::uintptr_t exeBase) noexcept {
    if (!exeBase) return 0U;
    const std::uintptr_t userData = RdPtr(exeBase + kRvaPUserData);
    if (!userData) return 0U;
    const auto getSave = reinterpret_cast<std::uintptr_t(__fastcall*)(std::uintptr_t)>(
        exeBase + kRvaFnGetSelectedSave);
    return getSave(userData);
}

bool IsInQuestField(std::uintptr_t exeBase) noexcept {
    if (!exeBase) return false;
    const std::uintptr_t questMgr = RdPtr(exeBase + kRvaPQuest);
    if (!questMgr) return false;
    const auto isInQuest = reinterpret_cast<bool(__fastcall*)(std::uintptr_t)>(
        exeBase + kRvaFnIsInQuest);
    return isInQuest(questMgr);
}

// ============================================================================
//  ID <-> Table Row Lookup Caches
// ============================================================================

std::mutex g_lookupCacheMu;
bool g_armorCacheBuilt = false;
std::unordered_map<std::uintptr_t, std::int32_t> g_armorPtrToRow;
bool g_weaponCacheBuilt[14] = {};
std::unordered_map<std::uintptr_t, std::uint32_t> g_weaponPtrToRow[14];
bool g_kinsectCacheBuilt = false;
std::unordered_map<std::uintptr_t, std::uint32_t> g_kinsectPtrToRow;
bool g_jewelCacheBuilt = false;
std::unordered_map<std::uint32_t, std::int32_t> g_itemToJewelCache;
std::uint32_t g_jewelToItemCache[kJewelCacheCap] = {};

void EnsureJewelCacheLocked(std::uintptr_t exeBase) {
    if (g_jewelCacheBuilt) return;
    const auto jewelToItem = reinterpret_cast<std::uint32_t(__fastcall*)(std::uint32_t)>(
        exeBase + kRvaFnJewelToItemId);
    for (std::uint32_t j = 0U; j < kMaxJewelIndex && j < kJewelCacheCap; ++j) {
        const std::uint32_t itemId = jewelToItem(j);
        g_jewelToItemCache[j] = itemId;
        if (itemId != 0U) {
            g_itemToJewelCache.emplace(itemId, static_cast<std::int32_t>(j));
        }
    }
    g_jewelCacheBuilt = true;
}

std::uint32_t ConvertJewelToItemId(std::uintptr_t exeBase, std::int32_t jewelId) {
    if (jewelId < 0 || static_cast<std::uint32_t>(jewelId) >= kMaxJewelIndex) return 0U;
    std::lock_guard<std::mutex> lock(g_lookupCacheMu);
    EnsureJewelCacheLocked(exeBase);
    return g_jewelToItemCache[static_cast<std::uint32_t>(jewelId)];
}

std::int32_t ConvertItemToJewelId(std::uintptr_t exeBase, std::uint32_t itemId) {
    if (itemId == 0U) return -1;
    std::lock_guard<std::mutex> lock(g_lookupCacheMu);
    EnsureJewelCacheLocked(exeBase);
    const auto it = g_itemToJewelCache.find(itemId);
    return (it != g_itemToJewelCache.end()) ? it->second : -1;
}

std::uint32_t ResolveWeaponRowIndex(std::uintptr_t exeBase, std::uint32_t wpType, std::uint32_t wpId) {
    if (wpType >= 14U || wpId >= 0x141U) return 0U;
    const std::uintptr_t resMgr = RdPtr(exeBase + kRvaPResidentData);
    if (!resMgr) return 0U;
    const std::uintptr_t wpData = resMgr + 0x58U;
    std::uintptr_t target = 0U;
    if (wpType >= 11U) {
        const auto byId = reinterpret_cast<std::uintptr_t(__fastcall*)(std::uintptr_t, std::int32_t, std::uint32_t)>(
            exeBase + kRvaFnGetRangedWpById);
        target = byId(wpData, static_cast<std::int32_t>(wpType), wpId);
    } else {
        const auto byId = reinterpret_cast<std::uintptr_t(__fastcall*)(std::uintptr_t, std::uint32_t, std::uint32_t)>(
            exeBase + kRvaFnGetMeleeWpById);
        target = byId(wpData, wpType, wpId);
    }
    if (!target) return 0U;

    std::lock_guard<std::mutex> lock(g_lookupCacheMu);
    if (!g_weaponCacheBuilt[wpType]) {
        const auto byRow = reinterpret_cast<std::uintptr_t(__fastcall*)(std::uint32_t, std::uint32_t)>(
            exeBase + ((wpType >= 11U) ? kRvaFnGetRangedWpByRow : kRvaFnGetMeleeWpByRow));
        g_weaponPtrToRow[wpType].reserve(0x141U);
        for (std::uint32_t row = 0U; row < 0x141U; ++row) {
            const std::uintptr_t p = byRow(wpType, row);
            if (p != 0U) {
                g_weaponPtrToRow[wpType].emplace(p, row);
            }
        }
        g_weaponCacheBuilt[wpType] = true;
    }
    const auto it = g_weaponPtrToRow[wpType].find(target);
    return (it != g_weaponPtrToRow[wpType].end()) ? it->second : 0U;
}

std::uint32_t ResolveKinsectRowIndex(std::uintptr_t exeBase, std::uint32_t kinId) {
    if (kinId >= 0xC9U) return 0xFFFFFFFFU;
    const auto byId = reinterpret_cast<std::uintptr_t(__fastcall*)(std::int32_t)>(
        exeBase + kRvaFnGetKinsectById);
    const std::uintptr_t targetPtr = byId(static_cast<std::int32_t>(kinId));
    if (!targetPtr) return 0xFFFFFFFFU;

    std::lock_guard<std::mutex> lock(g_lookupCacheMu);
    if (!g_kinsectCacheBuilt) {
        const auto byRow = reinterpret_cast<std::uintptr_t(__fastcall*)(std::uint32_t)>(
            exeBase + kRvaFnGetKinsectByRow);
        g_kinsectPtrToRow.reserve(0xC9U);
        for (std::uint32_t row = 0U; row < 0xC9U; ++row) {
            const std::uintptr_t p = byRow(row);
            if (p != 0U) {
                g_kinsectPtrToRow.emplace(p, row);
            }
        }
        g_kinsectCacheBuilt = true;
    }
    const auto it = g_kinsectPtrToRow.find(targetPtr);
    return (it != g_kinsectPtrToRow.end()) ? it->second : 0xFFFFFFFFU;
}

std::int32_t ResolveArmorRowIndex(std::uintptr_t exeBase, std::uint32_t slot0to5, std::uint32_t armorId) {
    if (slot0to5 >= 6U || armorId == 0xFFFFFFFFU) return -1;
    const auto bySlotId = reinterpret_cast<std::uintptr_t(__fastcall*)(std::uint32_t, std::uint32_t)>(
        exeBase + kRvaFnGetArmorBySlotId);
    const std::uintptr_t targetPtr = bySlotId(slot0to5, armorId);
    if (!targetPtr) return -1;

    std::lock_guard<std::mutex> lock(g_lookupCacheMu);
    if (!g_armorCacheBuilt) {
        const std::uintptr_t amRes = RdPtr(exeBase + kRvaPArmorDataList);
        if (amRes && Readable(amRes + 0xB8U, 8U)) {
            const std::uint32_t count = (std::min)(FastRd32(amRes + 0xB8U), 32768U);
            const auto byRow = reinterpret_cast<std::uintptr_t(__fastcall*)(std::uint32_t)>(
                exeBase + kRvaFnGetArmorByRow);
            for (std::uint32_t r = 0U; r < count; ++r) {
                const std::uintptr_t p = byRow(r);
                if (p != 0U) {
                    g_armorPtrToRow.emplace(p, static_cast<std::int32_t>(r));
                }
            }
            g_armorCacheBuilt = true;
        }
    }
    const auto it = g_armorPtrToRow.find(targetPtr);
    return (it != g_armorPtrToRow.end()) ? it->second : -1;
}

// ============================================================================
//  Layered / Pigments / Pouch / Bar / Radial Helpers
// ============================================================================

bool ReadSaveLayeredAndPigments(std::uintptr_t save, std::int32_t outLayered[6], PigmentData& outPig) noexcept {
    if (!save || !Readable(save + kSaveOffLayeredIds, 24U) ||
        !Readable(save + kSaveOffArmorPigments, 0x40U)) {
        return false;
    }
    std::memcpy(outLayered, reinterpret_cast<const void*>(save + kSaveOffLayeredIds), 24U);
    outPig.armorEnable    = FastRd32(save + kSaveOffArmorPigments + 0x00U);
    outPig.armorRainbow   = FastRd32(save + kSaveOffArmorPigments + 0x04U);
    std::memcpy(outPig.armorRgba, reinterpret_cast<const void*>(save + kSaveOffArmorPigments + 0x08U), 24U);
    outPig.layeredEnable  = FastRd32(save + kSaveOffLayeredPigments + 0x00U);
    outPig.layeredRainbow = FastRd32(save + kSaveOffLayeredPigments + 0x04U);
    std::memcpy(outPig.layeredRgba, reinterpret_cast<const void*>(save + kSaveOffLayeredPigments + 0x08U), 24U);
    return true;
}

void WriteSaveLayeredIds(std::uintptr_t save, const std::int32_t layered[6]) noexcept {
    if (!save || !Readable(save + kSaveOffLayeredIds, 24U)) return;
    std::memcpy(reinterpret_cast<void*>(save + kSaveOffLayeredIds), layered, 24U);
}

void WriteSavePigments(std::uintptr_t save, const PigmentData& p) noexcept {
    if (!save || !Readable(save + kSaveOffArmorPigments, 0x40U)) return;
    *reinterpret_cast<std::uint32_t*>(save + kSaveOffArmorPigments + 0x00U) = p.armorEnable;
    *reinterpret_cast<std::uint32_t*>(save + kSaveOffArmorPigments + 0x04U) = p.armorRainbow;
    std::memcpy(reinterpret_cast<void*>(save + kSaveOffArmorPigments + 0x08U), p.armorRgba, 24U);
    *reinterpret_cast<std::uint32_t*>(save + kSaveOffLayeredPigments + 0x00U) = p.layeredEnable;
    *reinterpret_cast<std::uint32_t*>(save + kSaveOffLayeredPigments + 0x04U) = p.layeredRainbow;
    std::memcpy(reinterpret_cast<void*>(save + kSaveOffLayeredPigments + 0x08U), p.layeredRgba, 24U);
}

void ClearLayeredBackupSlots(std::uintptr_t save) noexcept {
    if (!save || !Readable(save + kSaveOffLayeredBak, 24U)) return;
    std::int32_t empty[6] = {-1, -1, -1, -1, -1, -1};
    std::memcpy(reinterpret_cast<void*>(save + kSaveOffLayeredBak), empty, sizeof(empty));
}

void ClearPouchWorkRange(std::uintptr_t base, std::size_t slots) noexcept {
    if (!Readable(base, slots * 0x10U)) return;
    for (std::size_t i = 0U; i < slots; ++i) {
        *reinterpret_cast<std::uint32_t*>(base + i * 0x10U + 0x08U) = 0U;
        *reinterpret_cast<std::uint32_t*>(base + i * 0x10U + 0x0CU) = 0U;
    }
}

void CopyPouchWorkRange(std::uintptr_t dstBase, std::uintptr_t srcBase, std::size_t slots) noexcept {
    if (!Readable(dstBase, slots * 0x10U) || !Readable(srcBase, slots * 0x10U)) return;
    for (std::size_t i = 0U; i < slots; ++i) {
        const std::uint32_t id  = FastRd32(srcBase + i * 0x10U + 0x08U);
        const std::uint32_t cnt = FastRd32(srcBase + i * 0x10U + 0x0CU);
        *reinterpret_cast<std::uint32_t*>(dstBase + i * 0x10U + 0x08U) = id;
        *reinterpret_cast<std::uint32_t*>(dstBase + i * 0x10U + 0x0CU) = cnt;
    }
}

void ReadQuestRadialFromSave(std::uintptr_t exeBase,
                             std::uintptr_t save,
                             char outNames[kTasRadialWheels][32],
                             TasRadialSlot outSlots[kTasRadialWheels][kTasRadialSlots],
                             std::uint32_t& outPadWheel,
                             std::uint32_t& outPcWheel) noexcept {
    std::memset(outNames, 0, kTasRadialWheels * 32U);
    std::memset(outSlots, 0, sizeof(TasRadialSlot) * kTasRadialWheels * kTasRadialSlots);
    outPadWheel = 0U;
    outPcWheel  = 0U;
    if (!save || !Readable(save + kSaveOffRadialNames, 0x80U) || !Readable(save + kSaveOffRadialSlots, 0x300U)) {
        return;
    }
    std::memcpy(outNames, reinterpret_cast<const void*>(save + kSaveOffRadialNames), kTasRadialWheels * 32U);
    for (std::uint32_t w = 0U; w < kTasRadialWheels; ++w) {
        for (std::uint32_t s = 0U; s < kTasRadialSlots; ++s) {
            const std::uintptr_t p = save + kSaveOffRadialSlots + static_cast<std::uintptr_t>(w * 8U + s) * 0x18U;
            outSlots[w][s].type  = FastRd32(p + 0x08U);
            outSlots[w][s].id    = FastRd32(p + 0x0CU);
            outSlots[w][s].b0    = FastRd8(p + 0x10U);
            outSlots[w][s].b1    = FastRd8(p + 0x11U);
            outSlots[w][s].param = FastRd32(p + 0x14U);
        }
    }
    if (Readable(save + kSaveOffRadialWheelPad, 4U)) outPadWheel = FastRd32(save + kSaveOffRadialWheelPad);
    const std::uintptr_t userMgr = RdPtr(exeBase + kRvaPUserData);
    if (userMgr && Readable(userMgr + kUserOffRadialWheelPc, 4U)) outPcWheel = FastRd32(userMgr + kUserOffRadialWheelPc);
}

void WriteQuestRadialToSave(std::uintptr_t exeBase,
                            std::uintptr_t save,
                            const char inNames[kTasRadialWheels][32],
                            const TasRadialSlot inSlots[kTasRadialWheels][kTasRadialSlots],
                            std::uint32_t padWheel,
                            std::uint32_t pcWheel) noexcept {
    if (!save || !Readable(save + kSaveOffRadialNames, 0x80U) || !Readable(save + kSaveOffRadialSlots, 0x300U)) {
        return;
    }
    for (std::uint32_t w = 0U; w < kTasRadialWheels; ++w) {
        char* dst = reinterpret_cast<char*>(save + kSaveOffRadialNames + static_cast<std::uintptr_t>(w) * 32U);
        std::memcpy(dst, inNames[w], 31U);
        dst[31] = '\0';
        for (std::uint32_t s = 0U; s < kTasRadialSlots; ++s) {
            const std::uintptr_t p = save + kSaveOffRadialSlots + static_cast<std::uintptr_t>(w * 8U + s) * 0x18U;
            *reinterpret_cast<std::uint32_t*>(p + 0x08U) = inSlots[w][s].type;
            *reinterpret_cast<std::uint32_t*>(p + 0x0CU) = inSlots[w][s].id;
            *reinterpret_cast<std::uint8_t*>(p + 0x10U)  = inSlots[w][s].b0;
            *reinterpret_cast<std::uint8_t*>(p + 0x11U)  = inSlots[w][s].b1;
            *reinterpret_cast<std::uint32_t*>(p + 0x14U) = inSlots[w][s].param;
        }
    }
    if (padWheel < 4U && Readable(save + kSaveOffRadialWheelPad, 4U)) {
        *reinterpret_cast<std::uint32_t*>(save + kSaveOffRadialWheelPad) = padWheel;
    }
    const std::uintptr_t userMgr = RdPtr(exeBase + kRvaPUserData);
    if (pcWheel < 4U && userMgr && Readable(userMgr + kUserOffRadialWheelPc, 4U)) {
        *reinterpret_cast<std::uint32_t*>(userMgr + kUserOffRadialWheelPc) = pcWheel;
    }
}

void RebuildItemBarPrevLinks(std::uintptr_t exeBase, std::uintptr_t save) noexcept {
    if (!save || !Readable(save + kSaveOffItemBarOrder, 0xA0U) ||
        !Readable(save + kSaveOffItemBarPrev, 0x3200U)) {
        return;
    }
    const auto itemToToken = reinterpret_cast<std::uint32_t(__fastcall*)(std::uintptr_t, std::uint32_t)>(
        exeBase + kRvaFnItemIdToBarToken);
    auto* bar  = reinterpret_cast<const std::uint32_t*>(save + kSaveOffItemBarOrder);
    auto* prev = reinterpret_cast<std::uint32_t*>(save + kSaveOffItemBarPrev);
    std::memset(prev, 0, 0x3200U);
    for (std::uint32_t i = 0U; i < kTasItemBarSlots; ++i) {
        if (bar[i] == 0U) continue;
        const std::uint32_t curTok = itemToToken(save, bar[i]);
        if (curTok >= 0xC80U) continue;
        prev[curTok] = (i == 0U) ? 0xAD7U : itemToToken(save, bar[i - 1U]);
    }
}

void AppendMissingPouchItemsToBar(std::uintptr_t exeBase, std::uintptr_t save) noexcept {
    if (!save) return;
    const auto appendItem = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uint32_t)>(
        exeBase + kRvaFnAppendItemBar);
    if (Readable(save + kSaveOffItemPouch, 24U * 0x10U)) {
        for (std::uint32_t i = 0U; i < 24U; ++i) {
            const std::uint32_t id  = FastRd32(save + kSaveOffItemPouch + static_cast<std::uintptr_t>(i) * 0x10U + 0x08U);
            const std::uint32_t cnt = FastRd32(save + kSaveOffItemPouch + static_cast<std::uintptr_t>(i) * 0x10U + 0x0CU);
            if (id != 0U && cnt != 0U) appendItem(save, id);
        }
    }
    const std::uintptr_t kbA = RdPtr(exeBase + kRvaPKeybindA);
    if (kbA) reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + kRvaFnRefreshKeybindsA)(kbA);
    const std::uintptr_t kbB = RdPtr(exeBase + kRvaPKeybindB);
    if (kbB) reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + kRvaFnRefreshKeybindsB)(kbB);
}

void SnapshotMantleCooldowns(std::uintptr_t exeBase,
                             std::uintptr_t mainPl,
                             bool inQuest,
                             std::int32_t& outActiveMantle,
                             float outCds[20],
                             bool& outValid) noexcept {
    outActiveMantle = -1;
    outValid = false;
    std::memset(outCds, 0, sizeof(float) * 20U);
    if (!mainPl || !Readable(mainPl + kPlayerOffHmCtrl, 8U)) return;
    const std::uintptr_t plMaster = RdPtr(mainPl + kPlayerOffHmCtrl);
    if (!plMaster || !Readable(plMaster + kPlMasterOffMantleCds, sizeof(float) * 20U)) return;
    std::memcpy(outCds, reinterpret_cast<const void*>(plMaster + kPlMasterOffMantleCds), sizeof(float) * 20U);
    outValid = true;
    if (inQuest) {
        const auto getActive = reinterpret_cast<std::int32_t(__fastcall*)(std::uintptr_t)>(
            exeBase + kRvaFnPlMasterActiveMantle);
        outActiveMantle = getActive(plMaster);
    }
}

void RestoreMantleCooldowns(std::uintptr_t mainPl, const float savedCds[20], bool valid) noexcept {
    if (!valid || !mainPl || !Readable(mainPl + kPlayerOffHmCtrl, 8U)) return;
    const std::uintptr_t plMaster = RdPtr(mainPl + kPlayerOffHmCtrl);
    if (!plMaster || !Readable(plMaster + kPlMasterOffMantleCds, sizeof(float) * 20U)) return;
    std::memcpy(reinterpret_cast<void*>(plMaster + kPlMasterOffMantleCds), savedCds, sizeof(float) * 20U);
}

void RemoveIncompatibleActiveMantle(std::uintptr_t exeBase,
                                    std::uintptr_t mainPl,
                                    std::int32_t activeMantle,
                                    std::int32_t newM0,
                                    std::int32_t newM1) noexcept {
    if (activeMantle < 0 || activeMantle == newM0 || activeMantle == newM1) return;
    if (!mainPl || !Readable(mainPl + kPlayerOffHmCtrl, 8U)) return;
    const std::uintptr_t plMaster = RdPtr(mainPl + kPlayerOffHmCtrl);
    if (!plMaster) return;
    const auto removeMantle = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::int32_t)>(
        exeBase + kRvaFnPlMasterRemoveMantle);
    removeMantle(plMaster, activeMantle);
}

void WriteWeaponExtrasToWork(std::uintptr_t wpWork, const WeaponExtras& meta) noexcept {
    if (!wpWork || !Readable(wpWork, kEquipWorkStride)) return;
    if (meta.hasPendant) {
        *reinterpret_cast<std::int32_t*>(wpWork + kEquipOffPendant) = meta.pendantId;
    }
    if (meta.hasCustomParts) {
        std::memcpy(reinterpret_cast<void*>(wpWork + kEquipOffCustomParts),
                    meta.customParts, sizeof(meta.customParts));
    }
    if (meta.hasWeaponLayered) {
        *reinterpret_cast<std::int16_t*>(wpWork + kEquipOffLayeredBase)  = meta.weaponLayeredBase;
        *reinterpret_cast<std::int16_t*>(wpWork + kEquipOffLayeredParts) = meta.weaponLayeredParts;
    }
    if (meta.hasSafiAwaken) {
        std::memcpy(reinterpret_cast<void*>(wpWork + kEquipOffSafiAwaken),
                    meta.safiAwaken, sizeof(meta.safiAwaken));
    }
}

void SyncCreateInfoWeaponExtrasFromWork(std::uintptr_t exeBase,
                                        std::uintptr_t createInfo,
                                        std::uintptr_t wpWork) noexcept {
    if (!createInfo || !wpWork || !Readable(wpWork, kEquipWorkStride) ||
        !Readable(createInfo + kCreateInfoOffWpBlock, kCreateInfoWpBlockSize)) {
        return;
    }
    *reinterpret_cast<std::int32_t*>(createInfo + kCreateInfoOffPendant) =
        static_cast<std::int32_t>(FastRd32(wpWork + kEquipOffPendant));
    *reinterpret_cast<std::int32_t*>(createInfo + kCreateInfoOffWpLayBase) =
        static_cast<std::int32_t>(static_cast<std::int16_t>(FastRd16(wpWork + kEquipOffLayeredBase)));
    *reinterpret_cast<std::int32_t*>(createInfo + kCreateInfoOffWpLayParts) =
        static_cast<std::int32_t>(static_cast<std::int16_t>(FastRd16(wpWork + kEquipOffLayeredParts)));
    std::memcpy(reinterpret_cast<void*>(createInfo + kCreateInfoOffCustomPts),
                reinterpret_cast<const void*>(wpWork + kEquipOffCustomParts), 12U);
    std::memcpy(reinterpret_cast<void*>(createInfo + kCreateInfoOffSafiAwaken),
                reinterpret_cast<const void*>(wpWork + kEquipOffSafiAwaken), 12U);
    const auto getSafiSkill = reinterpret_cast<std::uint32_t(__fastcall*)(std::uintptr_t)>(
        exeBase + kRvaFnGetSafiSetSkill);
    *reinterpret_cast<std::uint32_t*>(createInfo + kCreateInfoOffSafiSkill) = getSafiSkill(wpWork);
}

void RebuildPlayerSkillsAndStatus(std::uintptr_t exeBase, std::uintptr_t mainPl) noexcept {
    if (!mainPl || !Readable(mainPl + kPlayerOffSkillCtrl, 8U) || !Readable(mainPl + kPlayerOffStatusMgr, 8U)) {
        return;
    }
    const std::uintptr_t skillCtrl = RdPtr(mainPl + kPlayerOffSkillCtrl);
    const std::uintptr_t statusMgr = RdPtr(mainPl + kPlayerOffStatusMgr);
    if (!skillCtrl || !statusMgr) return;

    const auto slotCtor      = reinterpret_cast<void*(__fastcall*)(void*)>(exeBase + kRvaFnSkillEquipSlotCtor);
    const auto buildSkillEq  = reinterpret_cast<void(__fastcall*)(const void*, void*)>(exeBase + kRvaFnUPlayerBuildSkillEq);
    const auto rebuildSkills = reinterpret_cast<void(__fastcall*)(std::uintptr_t, const void*)>(exeBase + kRvaFnPlSkillCtrlRebuild);
    const auto markDirty     = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + kRvaFnStatusMgrDirty);

    alignas(16) std::uint8_t equipBuf[kSkillEquipBufSize] = {};
    for (std::size_t i = 0U; i < kSkillSlotCount; ++i) {
        slotCtor(equipBuf + i * kSkillSlotSize);
    }
    buildSkillEq(reinterpret_cast<const void*>(mainPl), equipBuf);
    rebuildSkills(skillCtrl, equipBuf);
    markDirty(statusMgr);
}

void ExtractWeaponExtrasFromWork(std::uintptr_t wpWork, TasCustomEquip& outEq) noexcept {
    if (!wpWork || !Readable(wpWork, kEquipWorkStride)) return;
    const std::int16_t layBase  = static_cast<std::int16_t>(FastRd16(wpWork + kEquipOffLayeredBase));
    const std::int16_t layParts = static_cast<std::int16_t>(FastRd16(wpWork + kEquipOffLayeredParts));
    if (layBase >= 0 || layParts >= 0) {
        outEq.flags |= kTasEquipHasWeaponLayered;
        outEq.weaponLayeredBase  = layBase;
        outEq.weaponLayeredParts = layParts;
    }
    const std::int32_t pendant = static_cast<std::int32_t>(FastRd32(wpWork + kEquipOffPendant));
    if (pendant >= 0) {
        outEq.flags |= kTasEquipHasPendant;
        outEq.pendantId = pendant;
    }
    bool anyCustom = false;
    for (int i = 0; i < 12; ++i) {
        outEq.customParts[i] = FastRd8(wpWork + kEquipOffCustomParts + static_cast<std::uintptr_t>(i));
        if (outEq.customParts[i] != 0xFFU) anyCustom = true;
    }
    if (anyCustom) outEq.flags |= kTasEquipHasCustomParts;

    bool anySafi = false;
    for (int i = 0; i < 6; ++i) {
        outEq.safiAwaken[i] = FastRd16(wpWork + kEquipOffSafiAwaken + static_cast<std::uintptr_t>(i) * 2U);
        if (outEq.safiAwaken[i] != 0U) anySafi = true;
    }
    if (anySafi) outEq.flags |= kTasEquipHasSafiAwaken;
}

bool BuildAcEquipFromCustom(std::uintptr_t exeBase,
                            std::uintptr_t save,
                            const TasCustomEquip& ce,
                            CAcEquip& out,
                            WeaponExtras& outMeta) {
    if (!save || ce.wpType >= 14U || ce.wpId < 0) return false;
    out = MakeEmptyAcEquip();
    outMeta = WeaponExtras{};

    const bool useRows = (ce.flags & kTasEquipUseRowIndices) != 0U;
    const bool decosAreJewels = (ce.flags & kTasEquipDecoAreJewelIds) != 0U;
    auto resolveDecoItem = [&](std::int32_t raw) -> std::uint32_t {
        if (raw <= 0) return 0U;
        return decosAreJewels ? ConvertJewelToItemId(exeBase, raw) : static_cast<std::uint32_t>(raw);
    };

    out.mWpType = ce.wpType;
    out.mWpId = useRows
        ? static_cast<std::uint32_t>(ce.wpId)
        : ResolveWeaponRowIndex(exeBase, ce.wpType, static_cast<std::uint32_t>(ce.wpId));

    for (int d = 0; d < 3; ++d) out.mWeaponDecos[d] = resolveDecoItem(ce.weaponDecos[d]);
    if (out.mWpType == 12U || out.mWpType == 13U) {
        for (int m = 0; m < 5; ++m) out.mBowgunMods[m] = ce.bowgunMods[m];
    }
    if (out.mWpType == 10U && ce.kinsectId >= 0) {
        out.mKinsectId = useRows
            ? static_cast<std::uint32_t>(ce.kinsectId)
            : ResolveKinsectRowIndex(exeBase, static_cast<std::uint32_t>(ce.kinsectId));
        out.mKinsectLvl = ce.kinsectLvl;
    }
    for (int s = 0; s < 3; ++s) out.mSpecialUpgrades[s] = ce.specialUpgrades[s];
    out.mAugExtraSlots = ce.augExtraSlots;
    out.mAttackAug     = ce.attackAug;
    out.mAffinityAug   = ce.affinityAug;
    out.mDefenseAug    = ce.defenseAug;
    out.mDecoSlotAug   = ce.decoSlotAug;
    out.mHealthAug     = ce.healthAug;
    out.mElementAug    = ce.elementAug;

    for (std::uint32_t slot = 0U; slot < 5U; ++slot) {
        if (ce.armorIds[slot] >= 0) {
            out.mArmors[slot] = useRows
                ? ce.armorIds[slot]
                : ResolveArmorRowIndex(exeBase, slot, static_cast<std::uint32_t>(ce.armorIds[slot]));
            out.mArmorLevels[slot] = ce.armorLevels[slot];
        }
        out.mArmorDecoSlot1[slot] = resolveDecoItem(ce.armorDecos[slot][0]);
        out.mArmorDecoSlot2[slot] = resolveDecoItem(ce.armorDecos[slot][1]);
        out.mArmorDecoSlot3[slot] = resolveDecoItem(ce.armorDecos[slot][2]);
    }

    if (ce.charmId >= 0) {
        out.mCharm = useRows
            ? ce.charmId
            : ResolveArmorRowIndex(exeBase, 5U, static_cast<std::uint32_t>(ce.charmId));
    }
    out.mArmorDecoSlot1[5] = resolveDecoItem(ce.armorDecos[5][0]);
    out.mArmorDecoSlot2[5] = resolveDecoItem(ce.armorDecos[5][1]);
    out.mArmorDecoSlot3[5] = resolveDecoItem(ce.armorDecos[5][2]);

    const auto isUpgraded = reinterpret_cast<bool(__fastcall*)(std::uint32_t)>(exeBase + kRvaFnIsMantleUpgraded);
    for (int m = 0; m < 2; ++m) {
        if (ce.mantleIds[m] >= 0 && static_cast<std::uint32_t>(ce.mantleIds[m]) < kMantleWorkCount) {
            out.mMantles[m] = static_cast<std::uint32_t>(ce.mantleIds[m]);
            const std::uint8_t upg = (ce.mantleUpgraded[m] >= 0)
                ? (ce.mantleUpgraded[m] != 0 ? 1U : 0U)
                : (isUpgraded(out.mMantles[m]) ? 1U : 0U);
            if (m == 0) out.mMantle1Upgraded = upg;
            else out.mMantle2Upgraded = upg;
            out.mMantleDecoSlot1[m] = resolveDecoItem(ce.mantleDecos[m][0]);
            out.mMantleDecoSlot2[m] = resolveDecoItem(ce.mantleDecos[m][1]);
            out.mMantleDecoSlot3[m] = resolveDecoItem(ce.mantleDecos[m][2]);
        }
    }

    if ((ce.flags & kTasEquipHasWeaponLayered) != 0U) {
        outMeta.hasWeaponLayered   = true;
        outMeta.weaponLayeredBase  = ce.weaponLayeredBase;
        outMeta.weaponLayeredParts = ce.weaponLayeredParts;
    }
    if ((ce.flags & kTasEquipHasPendant) != 0U) {
        outMeta.hasPendant = true;
        outMeta.pendantId  = ce.pendantId;
    }
    if ((ce.flags & kTasEquipHasCustomParts) != 0U) {
        outMeta.hasCustomParts = true;
        std::memcpy(outMeta.customParts, ce.customParts, sizeof(outMeta.customParts));
    }
    if ((ce.flags & kTasEquipHasSafiAwaken) != 0U) {
        outMeta.hasSafiAwaken = true;
        std::memcpy(outMeta.safiAwaken, ce.safiAwaken, sizeof(outMeta.safiAwaken));
    }
    if ((ce.flags & kTasEquipHasLayered) != 0U) {
        outMeta.hasLayered = true;
        std::memcpy(outMeta.layered, ce.layeredIds, sizeof(outMeta.layered));
    }
    if ((ce.flags & kTasEquipHasPigments) != 0U) {
        outMeta.hasPigments = true;
        outMeta.pigments.armorEnable    = ce.armorPigmentEnable;
        outMeta.pigments.armorRainbow   = ce.armorPigmentRainbow;
        outMeta.pigments.layeredEnable  = ce.layeredPigmentEnable;
        outMeta.pigments.layeredRainbow = ce.layeredPigmentRainbow;
        std::memcpy(outMeta.pigments.armorRgba, ce.armorPigmentRgba, sizeof(ce.armorPigmentRgba));
        std::memcpy(outMeta.pigments.layeredRgba, ce.layeredPigmentRgba, sizeof(ce.layeredPigmentRgba));
    }
    return true;
}

void ApplyCustomItemsToSave(std::uintptr_t exeBase,
                            std::uintptr_t save,
                            const TasCustomItems& ci,
                            bool clearMaterialPouch) noexcept {
    if (!save || ci.flags == kTasItemsNone) return;

    auto* saveCs = reinterpret_cast<LPCRITICAL_SECTION>(save + kSaveOffCritSec);
    const auto addItem = reinterpret_cast<std::int32_t(__fastcall*)(std::uint32_t, std::int32_t, std::int32_t, std::uint64_t)>(
        exeBase + kRvaFnAddItemToPouch);
    const std::uint32_t f = ci.flags;

    if ((f & kTasItemsHasPouch) != 0U) {
        const std::uint32_t nItems = (std::min)(ci.itemCount, kTasMaxPouchItems);
        const std::uint32_t nAmmo  = (std::min)(ci.ammoCount, kTasMaxPouchAmmo);
        EnterCriticalSection(saveCs);
        ClearPouchWorkRange(save + kSaveOffItemPouch, 24U);
        ClearPouchWorkRange(save + kSaveOffAmmoPouch, 24U);
        if (clearMaterialPouch) {
            ClearPouchWorkRange(save + kSaveOffMaterialPouch, 24U);
        }
        LeaveCriticalSection(saveCs);

        for (std::uint32_t i = 0U; i < nItems; ++i) {
            if (ci.items[i].itemId != 0U && ci.items[i].count != 0U) {
                addItem(ci.items[i].itemId, static_cast<std::int32_t>(ci.items[i].count), 0, 0ULL);
            }
        }
        for (std::uint32_t i = 0U; i < nAmmo; ++i) {
            if (ci.ammo[i].itemId != 0U && ci.ammo[i].count != 0U) {
                addItem(ci.ammo[i].itemId, static_cast<std::int32_t>(ci.ammo[i].count), 0, 0ULL);
            }
        }
    }

    if ((f & kTasItemsHasItemBar) != 0U &&
        Readable(save + kSaveOffItemBarOrder, 0xA0U) &&
        Readable(save + kSaveOffItemBarPrev, 0x3200U)) {
        const auto tokToItem = reinterpret_cast<std::uint32_t(__fastcall*)(std::uintptr_t, std::uint32_t)>(
            exeBase + kRvaFnBarTokenToItemId);
        EnterCriticalSection(saveCs);
        auto* bar = reinterpret_cast<std::uint32_t*>(save + kSaveOffItemBarOrder);
        for (std::uint32_t i = 0U; i < kTasItemBarSlots; ++i) {
            const std::uint32_t raw = ci.itemBarOrder[i];
            bar[i] = (raw != 0U) ? tokToItem(save, raw) : 0U;
        }
        std::memset(reinterpret_cast<void*>(save + kSaveOffItemBarPrev), 0, 0x3200U);
        LeaveCriticalSection(saveCs);
    } else if ((f & kTasItemsHasPouch) != 0U && Readable(save + kSaveOffItemBarPrev, 0x3200U)) {
        EnterCriticalSection(saveCs);
        std::memset(reinterpret_cast<void*>(save + kSaveOffItemBarPrev), 0, 0x3200U);
        LeaveCriticalSection(saveCs);
    }

    if ((f & kTasItemsHasAmmoBar) != 0U && Readable(save + kSaveOffAmmoBarOrder, 0xA0U)) {
        EnterCriticalSection(saveCs);
        std::memcpy(reinterpret_cast<void*>(save + kSaveOffAmmoBarOrder),
                    ci.ammoBarOrder, sizeof(ci.ammoBarOrder));
        LeaveCriticalSection(saveCs);
    }

    if ((f & (kTasItemsHasPouch | kTasItemsHasItemBar | kTasItemsHasAmmoBar)) != 0U &&
        Readable(save + kSaveOffItemBarOrder, 0xA0U) &&
        Readable(save + kSaveOffAmmoBarOrder, 0xA0U) &&
        Readable(save + kSaveOffItemBarPrev, 0x3200U)) {
        const auto sanitizeBar = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(exeBase + kRvaFnSanitizeItemBar);
        EnterCriticalSection(saveCs);
        sanitizeBar(save);
        RebuildItemBarPrevLinks(exeBase, save);
        LeaveCriticalSection(saveCs);
        AppendMissingPouchItemsToBar(exeBase, save);
    }

    if ((f & kTasItemsHasRadial) != 0U) {
        const std::uint32_t padWheel = ((f & kTasItemsHasActiveWheels) != 0U) ? ci.activePadWheel : 0xFFFFFFFFU;
        const std::uint32_t pcWheel  = ((f & kTasItemsHasActiveWheels) != 0U) ? ci.activePcWheel  : 0xFFFFFFFFU;
        EnterCriticalSection(saveCs);
        WriteQuestRadialToSave(exeBase, save, ci.radialNames, ci.radialSlots, padWheel, pcWheel);
        LeaveCriticalSection(saveCs);
    } else if ((f & kTasItemsHasActiveWheels) != 0U) {
        EnterCriticalSection(saveCs);
        if (ci.activePadWheel < 4U && Readable(save + kSaveOffRadialWheelPad, 4U)) {
            *reinterpret_cast<std::uint32_t*>(save + kSaveOffRadialWheelPad) = ci.activePadWheel;
        }
        const std::uintptr_t userMgr = RdPtr(exeBase + kRvaPUserData);
        if (ci.activePcWheel < 4U && userMgr && Readable(userMgr + kUserOffRadialWheelPc, 4U)) {
            *reinterpret_cast<std::uint32_t*>(userMgr + kUserOffRadialWheelPc) = ci.activePcWheel;
        }
        LeaveCriticalSection(saveCs);
    }
}

bool ResolveQuestCompleteBit(std::uintptr_t exeBase,
                             std::int32_t questId,
                             std::uintptr_t& outWordOff,
                             std::uint32_t& outBitMask) noexcept {
    outWordOff = 0U;
    outBitMask = 0U;
    if (!exeBase) return false;
    const std::uintptr_t tbl = exeBase + kRvaQuestCompleteTable;
    for (std::uint32_t idx = 0U; idx < 2048U; ++idx) {
        const std::uintptr_t p = tbl + static_cast<std::uintptr_t>(idx) * 4U;
        if (!Readable(p, 4U)) return false;
        const std::int32_t qid = static_cast<std::int32_t>(FastRd32(p));
        if (qid == -1) return false;
        if (qid == questId) {
            outWordOff = kSaveOffQuestCompleteBits + static_cast<std::uintptr_t>(idx >> 5U) * 4U;
            outBitMask = (1U << (idx & 31U));
            return true;
        }
    }
    return false;
}

void SnapshotCollabGestureBits(std::uintptr_t exeBase, std::uintptr_t save, TasScratchBackup& backup) noexcept {
    if (!save) return;
    if (Readable(save + kSaveOffCollabBitIgni, 4U)) backup.savedCollabBitsIgni = FastRd32(save + kSaveOffCollabBitIgni);
    if (Readable(save + kSaveOffCollabBitJump, 4U)) backup.savedCollabBitsJump = FastRd32(save + kSaveOffCollabBitJump);
    if (Readable(save + kSaveOffCollabBitRe,   4U)) backup.savedCollabBitsRe   = FastRd32(save + kSaveOffCollabBitRe);
    std::uintptr_t qOff = 0U;
    std::uint32_t  qMask = 0U;
    if (ResolveQuestCompleteBit(exeBase, kQuestIdWitcherCollab, qOff, qMask) && Readable(save + qOff, 4U)) {
        backup.savedWitcherQuestWordOff  = qOff;
        backup.savedWitcherQuestBitMask  = qMask;
        backup.savedWitcherQuestOrigWord = FastRd32(save + qOff);
    }
}

void UnlockCollabGestureBitsLocked(std::uintptr_t save, TasScratchBackup& backup) noexcept {
    if (!save) return;
    if (Readable(save + kSaveOffCollabBitIgni, 4U)) {
        *reinterpret_cast<std::uint32_t*>(save + kSaveOffCollabBitIgni) |= kCollabMaskIgni;
    }
    if (Readable(save + kSaveOffCollabBitJump, 4U)) {
        *reinterpret_cast<std::uint32_t*>(save + kSaveOffCollabBitJump) |= kCollabMaskJump;
    }
    if (Readable(save + kSaveOffCollabBitRe, 4U)) {
        *reinterpret_cast<std::uint32_t*>(save + kSaveOffCollabBitRe) |= kCollabMaskRe;
    }
    if (backup.savedWitcherQuestWordOff != 0U && backup.savedWitcherQuestBitMask != 0U &&
        Readable(save + backup.savedWitcherQuestWordOff, 4U)) {
        *reinterpret_cast<std::uint32_t*>(save + backup.savedWitcherQuestWordOff) |= backup.savedWitcherQuestBitMask;
    }
    backup.collabGesturesTouched = true;
}

void RestoreCollabGestureBitsLocked(std::uintptr_t save, const TasScratchBackup& backup) noexcept {
    if (!save || !backup.collabGesturesTouched) return;
    auto restoreBit = [&](std::uintptr_t off, std::uint32_t mask, std::uint32_t origVal) {
        if (off != 0U && mask != 0U && Readable(save + off, 4U)) {
            auto* p = reinterpret_cast<std::uint32_t*>(save + off);
            *p = (*p & ~mask) | (origVal & mask);
        }
    };
    restoreBit(kSaveOffCollabBitIgni, kCollabMaskIgni, backup.savedCollabBitsIgni);
    restoreBit(kSaveOffCollabBitJump, kCollabMaskJump, backup.savedCollabBitsJump);
    restoreBit(kSaveOffCollabBitRe,   kCollabMaskRe,   backup.savedCollabBitsRe);
    restoreBit(backup.savedWitcherQuestWordOff, backup.savedWitcherQuestBitMask, backup.savedWitcherQuestOrigWord);
}

void SyncMeleeWeaponSharpnessToMax(std::uintptr_t exeBase, std::uintptr_t mainPl, std::uint32_t wpType) noexcept {
    if (wpType > 10U || !mainPl || !Readable(mainPl + kPlayerOffWeapon, 8U)) return;
    const std::uintptr_t wp = RdPtr(mainPl + kPlayerOffWeapon);
    if (!wp || !Readable(wp + kWeaponOffSharpness, 4U)) return;
    const auto getMax = reinterpret_cast<std::int32_t(__fastcall*)(std::uintptr_t)>(
        exeBase + kRvaFnWpGetSharpnessMax);
    const std::int32_t maxS = getMax(wp);
    if (maxS > 0 && maxS <= 600) {
        *reinterpret_cast<std::int32_t*>(wp + kWeaponOffSharpness) = maxS;
    }
}

void ReloadMainPlayerVisualsAndSkills(std::uintptr_t exeBase,
                                      std::uintptr_t save,
                                      std::uintptr_t mainPl,
                                      std::uint32_t wpType,
                                      bool hasWeaponExtras,
                                      bool inQuest,
                                      std::int32_t prevActiveMantle,
                                      std::int32_t newM0,
                                      std::int32_t newM1,
                                      bool preserveMantleCd,
                                      const float savedMantleCds[20],
                                      bool hasSavedMantleCds) noexcept {
    if (!save || !mainPl) return;
    if (inQuest) {
        RemoveIncompatibleActiveMantle(exeBase, mainPl, prevActiveMantle, newM0, newM1);
    }
    const auto ciCtor    = reinterpret_cast<void(__fastcall*)(void*)>(exeBase + kRvaFnCreateInfoCtor);
    const auto fillCi    = reinterpret_cast<void(__fastcall*)(void*, std::uintptr_t)>(exeBase + kRvaFnFillCreateInfo);
    const auto writeBack = reinterpret_cast<void(__fastcall*)(std::uintptr_t, void*)>(exeBase + kRvaFnWriteBackCreateInfo);
    const auto reloadVis = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uint32_t, std::uint8_t)>(
        exeBase + kRvaFnReloadPlayerVisuals);

    alignas(16) std::uint8_t ciBuf[0x280] = {};
    ciCtor(ciBuf);
    fillCi(ciBuf, save);
    if (hasWeaponExtras) {
        SyncCreateInfoWeaponExtrasFromWork(exeBase, reinterpret_cast<std::uintptr_t>(ciBuf), save + kSaveOffArenaWeapon);
    }
    writeBack(mainPl, ciBuf);
    reloadVis(mainPl, 1U, 0U);
    RebuildPlayerSkillsAndStatus(exeBase, mainPl);
    SyncMeleeWeaponSharpnessToMax(exeBase, mainPl, wpType);
    if (preserveMantleCd) {
        RestoreMantleCooldowns(mainPl, savedMantleCds, hasSavedMantleCds);
    }
}

} // namespace

// ============================================================================
//  Public Base64 APIs
// ============================================================================

std::string EncodeCustomEquipBase64(const TasCustomEquip& eq) {
    TasCustomEquip copy = eq;
    copy.structSize = static_cast<std::uint32_t>(sizeof(TasCustomEquip));
    return EncodeFramedPod(kBlobMagicEquip, copy);
}

bool DecodeCustomEquipBase64(const std::string& b64, TasCustomEquip& outEq, std::string* outErr) {
    return DecodeFramedPod(b64, kBlobMagicEquip, outEq, outErr);
}

std::string EncodeCustomItemsBase64(const TasCustomItems& items) {
    TasCustomItems copy = items;
    copy.structSize = static_cast<std::uint32_t>(sizeof(TasCustomItems));
    return EncodeFramedPod(kBlobMagicItems, copy);
}

bool DecodeCustomItemsBase64(const std::string& b64, TasCustomItems& outItems, std::string* outErr) {
    return DecodeFramedPod(b64, kBlobMagicItems, outItems, outErr);
}

std::string EncodeHiddenItemBitsBase64(const std::uint8_t bits[kTasHiddenItemBytes]) {
    TasBlobHeader hdr{};
    hdr.magic       = kBlobMagicItemHide;
    hdr.version     = kBlobVersion;
    hdr.payloadSize = static_cast<std::uint32_t>(kTasHiddenItemBytes);
    hdr.crc32       = ComputeCrc32(bits, kTasHiddenItemBytes);

    std::vector<std::uint8_t> buf(sizeof(hdr) + kTasHiddenItemBytes);
    std::memcpy(buf.data(), &hdr, sizeof(hdr));
    std::memcpy(buf.data() + sizeof(hdr), bits, kTasHiddenItemBytes);
    return Base64Encode(buf.data(), buf.size());
}

bool DecodeHiddenItemBitsBase64(const std::string& b64,
                                std::uint8_t outBits[kTasHiddenItemBytes],
                                std::string* outErr) {
    std::vector<std::uint8_t> buf;
    if (!Base64Decode(b64, buf)) {
        if (outErr) *outErr = "invalid base64 encoding";
        return false;
    }
    if (buf.size() != sizeof(TasBlobHeader) + kTasHiddenItemBytes) {
        if (outErr) *outErr = "item_hide payload size mismatch";
        return false;
    }
    TasBlobHeader hdr{};
    std::memcpy(&hdr, buf.data(), sizeof(hdr));
    if (hdr.magic != kBlobMagicItemHide) {
        if (outErr) *outErr = "item_hide magic mismatch";
        return false;
    }
    if (hdr.version != kBlobVersion) {
        if (outErr) *outErr = "unsupported item_hide version";
        return false;
    }
    if (hdr.payloadSize != static_cast<std::uint32_t>(kTasHiddenItemBytes)) {
        if (outErr) *outErr = "item_hide header size mismatch";
        return false;
    }
    const std::uint8_t* payload = buf.data() + sizeof(hdr);
    if (ComputeCrc32(payload, kTasHiddenItemBytes) != hdr.crc32) {
        if (outErr) *outErr = "item_hide CRC32 mismatch";
        return false;
    }
    std::memcpy(outBits, payload, kTasHiddenItemBytes);
    return true;
}

std::string EncodeFoodStatsBase64(const std::int32_t stats[8]) {
    constexpr std::size_t kBytes = sizeof(std::int32_t) * 8U;
    TasBlobHeader hdr{};
    hdr.magic       = kBlobMagicFood;
    hdr.version     = kBlobVersion;
    hdr.payloadSize = static_cast<std::uint32_t>(kBytes);
    hdr.crc32       = ComputeCrc32(reinterpret_cast<const std::uint8_t*>(stats), kBytes);

    std::vector<std::uint8_t> buf(sizeof(hdr) + kBytes);
    std::memcpy(buf.data(), &hdr, sizeof(hdr));
    std::memcpy(buf.data() + sizeof(hdr), stats, kBytes);
    return Base64Encode(buf.data(), buf.size());
}

bool DecodeFoodStatsBase64(const std::string& b64,
                           std::int32_t outStats[8],
                           std::string* outErr) {
    constexpr std::size_t kBytes = sizeof(std::int32_t) * 8U;
    std::vector<std::uint8_t> buf;
    if (!Base64Decode(b64, buf)) {
        if (outErr) *outErr = "invalid base64 encoding";
        return false;
    }
    if (buf.size() != sizeof(TasBlobHeader) + kBytes) {
        if (outErr) *outErr = "food payload size mismatch";
        return false;
    }
    TasBlobHeader hdr{};
    std::memcpy(&hdr, buf.data(), sizeof(hdr));
    if (hdr.magic != kBlobMagicFood) {
        if (outErr) *outErr = "food magic mismatch";
        return false;
    }
    if (hdr.version != kBlobVersion) {
        if (outErr) *outErr = "unsupported food version";
        return false;
    }
    if (hdr.payloadSize != static_cast<std::uint32_t>(kBytes)) {
        if (outErr) *outErr = "food header size mismatch";
        return false;
    }
    const std::uint8_t* payload = buf.data() + sizeof(hdr);
    if (ComputeCrc32(payload, kBytes) != hdr.crc32) {
        if (outErr) *outErr = "food CRC32 mismatch";
        return false;
    }
    std::memcpy(outStats, payload, kBytes);
    return true;
}

bool CaptureCurrentFoodFromGame(std::uintptr_t exeBase, std::int32_t outStats[8]) noexcept {
    std::memset(outStats, 0, sizeof(std::int32_t) * 8U);
    __try {
        const std::uintptr_t pf = RdPtr(exeBase + kRvaPFood);
        if (!pf || !Readable(pf + kFoodOffStats, sizeof(std::int32_t) * 8U)) return false;
        std::memcpy(outStats, reinterpret_cast<const void*>(pf + kFoodOffStats), sizeof(std::int32_t) * 8U);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ApplyFoodStatsToGame(std::uintptr_t exeBase, const std::int32_t stats[8], TasScratchBackup& backup) noexcept {
    __try {
        const std::uintptr_t pf = RdPtr(exeBase + kRvaPFood);
        if (!pf || !Readable(pf + kFoodOffStats, sizeof(std::int32_t) * 8U)) return false;
        if (!backup.foodTouched) {
            std::memcpy(backup.foodStats, reinterpret_cast<const void*>(pf + kFoodOffStats), sizeof(std::int32_t) * 8U);
            backup.foodTouched = true;
        }
        std::memcpy(reinterpret_cast<void*>(pf + kFoodOffStats), stats, sizeof(std::int32_t) * 8U);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool IsDeterminismCriticalGameOptionOffset(std::size_t relOff) noexcept {
    if (relOff >= kTasGameOptionsBytes) return false;
    switch (relOff) {
        case 0x02U: // 0x1403DA: pad/radial button layout (sMhPad::move -> FUN_141B16B80, cPlayerCommandController)
        case 0x03U: // 0x1403DB: uPlayer+0x1261C bit 0x40 & camera
        case 0x05U: // 0x1403DD: cPlayerCommandController input mode
        case 0x06U: // 0x1403DE: slinger/aim/radial control
        case 0x07U: // 0x1403DF: camera behavior
        case 0x08U: // 0x1403E0: target/focus camera mode
        case 0x09U: // 0x1403E1: Dash Controls (R1+L3 / R1 / L3) -> uPlayer+0x12620 |= 0x800
        case 0x0EU: // 0x1403E6..0x1403F3: camera style, aim assist, terrain follow, auto-sheathe, directional type, lock-on
        case 0x0FU:
        case 0x10U:
        case 0x11U:
        case 0x12U:
        case 0x13U: // 0x1403EB: camera style / target camera
        case 0x14U:
        case 0x15U:
        case 0x16U:
        case 0x17U:
        case 0x18U: // 0x1403F0: Auto-Sheathe
        case 0x19U: // 0x1403F1: Directional Control Type (Type 1 vs Type 2)
        case 0x1AU:
        case 0x1BU:
        case 0x1FU: // 0x1403F7: R1/R2 & L1/L2 Swap
        case 0x24U: // 0x1403FC..0x140400: camera/target/player control flags
        case 0x25U:
        case 0x26U:
        case 0x27U:
        case 0x28U:
        case 0x32U: // 0x14040A..0x14040D: camera & reticle speed
        case 0x33U:
        case 0x34U:
        case 0x35U:
        case 0x36U: // 0x14040E: PC Shortcut Bar Type (Type 1 / Type 2 / Off)
        case 0x37U: // 0x14040F: Camera Distance (Close / Normal / Far)
        case 0x4EU: // 0x140426..0x140427: aim/camera flags
        case 0x4FU:
        case 0x54U: // 0x14042C: camera/reticle option
        case 0x57U: // 0x14042F: reticle speed scale
        case 0x58U: // 0x140430: Slinger Aim Type (melee)
        case 0x59U: // 0x140431: Slinger Aim Type (ranged)
        case 0x5AU: // 0x140432: Keyboard input mode A
        case 0x5BU: // 0x140433: Radial menu option
        case 0x5CU: // 0x140434: Radial menu control type
        case 0x5DU: // 0x140435: Keyboard input mode B
            return true;
        default:
            return false;
    }
}

void ApplyGameOptionsMasked(std::uint8_t dst[kTasGameOptionsBytes],
                            const std::uint8_t src[kTasGameOptionsBytes]) noexcept {
    if (!dst || !src) return;
    for (std::size_t i = 0U; i < kTasGameOptionsBytes; ++i) {
        if (IsDeterminismCriticalGameOptionOffset(i)) {
            dst[i] = src[i];
        }
    }
}

std::string EncodeGameOptionsBase64(const std::uint8_t opts[kTasGameOptionsBytes]) {
    TasBlobHeader hdr{};
    hdr.magic       = kBlobMagicOptions;
    hdr.version     = kBlobVersion;
    hdr.payloadSize = static_cast<std::uint32_t>(kTasGameOptionsBytes);
    hdr.crc32       = ComputeCrc32(opts, kTasGameOptionsBytes);

    std::vector<std::uint8_t> buf(sizeof(hdr) + kTasGameOptionsBytes);
    std::memcpy(buf.data(), &hdr, sizeof(hdr));
    std::memcpy(buf.data() + sizeof(hdr), opts, kTasGameOptionsBytes);
    return Base64Encode(buf.data(), buf.size());
}

bool DecodeGameOptionsBase64(const std::string& b64,
                             std::uint8_t outOpts[kTasGameOptionsBytes],
                             std::string* outErr) {
    std::vector<std::uint8_t> buf;
    if (!Base64Decode(b64, buf)) {
        if (outErr) *outErr = "invalid base64 encoding";
        return false;
    }
    if (buf.size() != sizeof(TasBlobHeader) + kTasGameOptionsBytes) {
        if (outErr) *outErr = "options payload size mismatch";
        return false;
    }
    TasBlobHeader hdr{};
    std::memcpy(&hdr, buf.data(), sizeof(hdr));
    if (hdr.magic != kBlobMagicOptions) {
        if (outErr) *outErr = "options magic mismatch";
        return false;
    }
    if (hdr.version != kBlobVersion) {
        if (outErr) *outErr = "unsupported options version";
        return false;
    }
    if (hdr.payloadSize != static_cast<std::uint32_t>(kTasGameOptionsBytes)) {
        if (outErr) *outErr = "options header size mismatch";
        return false;
    }
    const std::uint8_t* payload = buf.data() + sizeof(hdr);
    if (ComputeCrc32(payload, kTasGameOptionsBytes) != hdr.crc32) {
        if (outErr) *outErr = "options CRC32 mismatch";
        return false;
    }
    std::memcpy(outOpts, payload, kTasGameOptionsBytes);
    return true;
}

bool CaptureGameOptionsFromGame(std::uintptr_t exeBase, std::uint8_t outOpts[kTasGameOptionsBytes]) noexcept {
    std::memset(outOpts, 0, kTasGameOptionsBytes);
    __try {
        const std::uintptr_t save = GetActiveSave(exeBase);
        if (!save || !Readable(save + kSaveOffGameOptions, kTasGameOptionsBytes)) return false;
        std::memcpy(outOpts, reinterpret_cast<const void*>(save + kSaveOffGameOptions), kTasGameOptionsBytes);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ApplyGameOptionsToGame(std::uintptr_t exeBase,
                            const std::uint8_t opts[kTasGameOptionsBytes],
                            TasScratchBackup& backup) noexcept {
    __try {
        const std::uintptr_t save = GetActiveSave(exeBase);
        if (!save || !Readable(save + kSaveOffGameOptions, kTasGameOptionsBytes)) return false;
        auto* saveCs = reinterpret_cast<LPCRITICAL_SECTION>(save + kSaveOffCritSec);
        EnterCriticalSection(saveCs);
        auto* dst = reinterpret_cast<std::uint8_t*>(save + kSaveOffGameOptions);
        if (!backup.gameOptionsTouched) {
            std::memcpy(backup.gameOptions, dst, kTasGameOptionsBytes);
            backup.gameOptionsTouched = true;
        }
        ApplyGameOptionsMasked(dst, opts);
        LeaveCriticalSection(saveCs);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool CaptureHiddenItemBitsFromGame(std::uintptr_t exeBase, std::uint8_t outBits[kTasHiddenItemBytes]) noexcept {
    std::memset(outBits, 0, kTasHiddenItemBytes);
    __try {
        const std::uintptr_t save = GetActiveSave(exeBase);
        if (!save || !Readable(save + kSaveOffHiddenItemBits, kTasHiddenItemBytes)) return false;
        std::memcpy(outBits, reinterpret_cast<const void*>(save + kSaveOffHiddenItemBits), kTasHiddenItemBytes);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ApplyItemsOnlyToSaveEarly(std::uintptr_t exeBase,
                               const TasCustomItems* optItems,
                               const std::uint8_t* optHiddenBits,
                               TasScratchBackup& backup) noexcept {
    if (!optItems && !optHiddenBits) return false;
    __try {
        const std::uintptr_t save = GetActiveSave(exeBase);
        if (!save) return false;
        auto* saveCs = reinterpret_cast<LPCRITICAL_SECTION>(save + kSaveOffCritSec);

        if (!backup.valid) {
            const bool prevFood = backup.foodTouched;
            std::int32_t prevFoodStats[8] = {};
            if (prevFood) std::memcpy(prevFoodStats, backup.foodStats, sizeof(prevFoodStats));
            const bool prevOpts = backup.gameOptionsTouched;
            std::uint8_t prevGameOpts[kTasGameOptionsBytes] = {};
            if (prevOpts) std::memcpy(prevGameOpts, backup.gameOptions, sizeof(prevGameOpts));
            backup = TasScratchBackup{};
            if (prevFood) {
                backup.foodTouched = true;
                std::memcpy(backup.foodStats, prevFoodStats, sizeof(prevFoodStats));
            }
            if (prevOpts) {
                backup.gameOptionsTouched = true;
                std::memcpy(backup.gameOptions, prevGameOpts, sizeof(prevGameOpts));
            }
            PigmentData pigs{};
            if (ReadSaveLayeredAndPigments(save, backup.layeredIds, pigs)) {
                backup.armorPigmentEnable    = pigs.armorEnable;
                backup.armorPigmentRainbow   = pigs.armorRainbow;
                backup.layeredPigmentEnable  = pigs.layeredEnable;
                backup.layeredPigmentRainbow = pigs.layeredRainbow;
                std::memcpy(backup.armorPigmentRgba, pigs.armorRgba, sizeof(pigs.armorRgba));
                std::memcpy(backup.layeredPigmentRgba, pigs.layeredRgba, sizeof(pigs.layeredRgba));
            }
            ReadQuestRadialFromSave(exeBase, save, backup.radialNames, backup.radialSlots,
                                    backup.radialWheelPad, backup.radialWheelPc);
            if (Readable(save + kSaveOffHiddenItemBits, kTasHiddenItemBytes)) {
                std::memcpy(backup.hiddenItemBits,
                            reinterpret_cast<const void*>(save + kSaveOffHiddenItemBits),
                            kTasHiddenItemBytes);
            }
            SnapshotCollabGestureBits(exeBase, save, backup);
            if (Rd8(save + kSaveOffIsArenaEquip) == 0U && Readable(save + kSaveOffCurEquipSlots, 4U)) {
                const std::uint32_t wpBoxIdx = FastRd32(save + kSaveOffCurEquipSlots);
                if (wpBoxIdx < kEquipBoxCount) {
                    const std::uintptr_t wpWork = save + kSaveOffEquipBox +
                        static_cast<std::uintptr_t>(wpBoxIdx) * kEquipWorkStride;
                    if (Readable(wpWork, kEquipWorkStride) &&
                        static_cast<std::int32_t>(FastRd32(wpWork + kEquipOffEquipType)) == 1) {
                        backup.hasPlayerWpCosmetics = true;
                        backup.playerWpType         = FastRd32(wpWork + kEquipOffKind);
                        backup.playerWpLayeredBase  = static_cast<std::int16_t>(FastRd16(wpWork + kEquipOffLayeredBase));
                        backup.playerWpLayeredParts = static_cast<std::int16_t>(FastRd16(wpWork + kEquipOffLayeredParts));
                        backup.playerWpPendant      = static_cast<std::int32_t>(FastRd32(wpWork + kEquipOffPendant));
                    }
                }
            }
            backup.valid = true;
        }

        if (optHiddenBits && Readable(save + kSaveOffHiddenItemBits, kTasHiddenItemBytes)) {
            EnterCriticalSection(saveCs);
            std::memcpy(reinterpret_cast<void*>(save + kSaveOffHiddenItemBits),
                        optHiddenBits, kTasHiddenItemBytes);
            LeaveCriticalSection(saveCs);
            backup.hiddenItemsTouched = true;
        }

        if (optItems && optItems->flags != kTasItemsNone) {
            const std::uint32_t itemFlags = optItems->flags;
            const bool firstPouchReplace = !backup.pouchReplaced && ((itemFlags & kTasItemsHasPouch) != 0U);
            if (firstPouchReplace && Rd8(save + kSaveOffIsArenaEquip) == 0U) {
                EnterCriticalSection(saveCs);
                CopyPouchWorkRange(save + kSaveOffItemPouchBak, save + kSaveOffItemPouch, 24U);
                CopyPouchWorkRange(save + kSaveOffAmmoPouchBak, save + kSaveOffAmmoPouch, 24U);
                CopyPouchWorkRange(save + kSaveOffMaterialPouchBak, save + kSaveOffMaterialPouch, 24U);
                LeaveCriticalSection(saveCs);
            }
            backup.pouchReplaced  = backup.pouchReplaced  || ((itemFlags & kTasItemsHasPouch) != 0U);
            backup.barReplaced    = backup.barReplaced    || ((itemFlags & (kTasItemsHasPouch | kTasItemsHasItemBar | kTasItemsHasAmmoBar)) != 0U);
            backup.radialReplaced = backup.radialReplaced || ((itemFlags & (kTasItemsHasRadial | kTasItemsHasActiveWheels)) != 0U);
            const bool hasCustomPouch = (itemFlags & kTasItemsHasPouch) != 0U;
            ApplyCustomItemsToSave(exeBase, save, *optItems, hasCustomPouch);
            if ((itemFlags & kTasItemsHasRadial) != 0U) {
                EnterCriticalSection(saveCs);
                UnlockCollabGestureBitsLocked(save, backup);
                LeaveCriticalSection(saveCs);
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// ============================================================================
//  Public Live-Game Capture / Apply / Restore APIs (0 Hooks)
// ============================================================================

bool IsScratchEquipFlagActive(std::uintptr_t exeBase) noexcept {
    __try {
        const std::uintptr_t save = GetActiveSave(exeBase);
        return save && Rd8(save + kSaveOffIsArenaEquip) != 0U;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::int32_t ReadLiveWeaponSharpness(std::uintptr_t mainPl) noexcept {
    __try {
        if (!mainPl || !Readable(mainPl + kPlayerOffWeapon, 8U)) return -1;
        const std::uintptr_t wp = FastRdPtr(mainPl + kPlayerOffWeapon);
        if (!wp || !Readable(wp + kWeaponOffSharpness, 4U)) return -1;
        return static_cast<std::int32_t>(FastRd32(wp + kWeaponOffSharpness));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool ReadLiveWeaponSharpnessDiag(std::uintptr_t exeBase, std::uintptr_t mainPl, TasSharpnessDiag& outDiag) noexcept {
    outDiag = TasSharpnessDiag{};
    __try {
        if (!mainPl || !Readable(mainPl + kPlayerOffWeapon, 8U)) return false;
        const std::uintptr_t wp = FastRdPtr(mainPl + kPlayerOffWeapon);
        if (!wp || !Readable(wp + kWeaponOffSharpness, 4U)) return false;
        outDiag.curSharp = static_cast<std::int32_t>(FastRd32(wp + kWeaponOffSharpness));
        if (Readable(wp + kWeaponOffType, 8U)) {
            outDiag.wpType = FastRd32(wp + kWeaponOffType);
            outDiag.wpId   = static_cast<std::int32_t>(FastRd32(wp + kWeaponOffId));
        }
        if (Readable(wp + kWeaponOffSharpTableId, 8U)) {
            outDiag.sharpTableId = static_cast<std::int32_t>(FastRd32(wp + kWeaponOffSharpTableId));
            outDiag.sharpTier    = static_cast<std::int32_t>(FastRd32(wp + kWeaponOffSharpTier));
        }
        if (Readable(wp + kWeaponOffOwner, 8U)) {
            outDiag.ownerMatch = (FastRdPtr(wp + kWeaponOffOwner) == mainPl) ? 1U : 0U;
        }
        if (Readable(mainPl + kPlayerOffSkillCtrl, 8U)) {
            const std::uintptr_t skillCtrl = FastRdPtr(mainPl + kPlayerOffSkillCtrl);
            if (skillCtrl) {
                const auto getSkillLv = reinterpret_cast<std::int32_t(__fastcall*)(std::uintptr_t, std::uint32_t)>(
                    exeBase + kRvaFnGetSkillLevel);
                outDiag.handiLv = getSkillLv(skillCtrl, 0x36U);
            }
        }
        const auto getMax = reinterpret_cast<std::int32_t(__fastcall*)(std::uintptr_t)>(
            exeBase + kRvaFnWpGetSharpnessMax);
        outDiag.maxSharp = getMax(wp);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadLiveRadialGestureDiag(std::uintptr_t exeBase, TasRadialGestureDiag& outDiag) noexcept {
    outDiag = TasRadialGestureDiag{};
    __try {
        const std::uintptr_t save = GetActiveSave(exeBase);
        if (!save) return false;
        if (Readable(save + kSaveOffRadialSlots, 0x300U)) {
            const std::uintptr_t w0s0 = save + kSaveOffRadialSlots;
            const std::uintptr_t w1s0 = save + kSaveOffRadialSlots + 8U * 0x18U;
            const std::uintptr_t w1s1 = save + kSaveOffRadialSlots + 9U * 0x18U;
            const std::uintptr_t w1s2 = save + kSaveOffRadialSlots + 10U * 0x18U;
            outDiag.w0s0Type = FastRd32(w0s0 + 0x08U);
            outDiag.w0s0Id   = FastRd32(w0s0 + 0x0CU);
            outDiag.w1s0Type = FastRd32(w1s0 + 0x08U);
            outDiag.w1s0Id   = FastRd32(w1s0 + 0x0CU);
            outDiag.w1s1Type = FastRd32(w1s1 + 0x08U);
            outDiag.w1s1Id   = FastRd32(w1s1 + 0x0CU);
            outDiag.w1s2Type = FastRd32(w1s2 + 0x08U);
            outDiag.w1s2Id   = FastRd32(w1s2 + 0x0CU);
        }
        if (Readable(save + kSaveOffRadialWheelPad, 4U)) outDiag.padWheel = FastRd32(save + kSaveOffRadialWheelPad);
        const std::uintptr_t userMgr = RdPtr(exeBase + kRvaPUserData);
        if (userMgr && Readable(userMgr + kUserOffRadialWheelPc, 4U)) {
            outDiag.pcWheel = FastRd32(userMgr + kUserOffRadialWheelPc);
        }
        if (Readable(save + kSaveOffPcBarType, 1U)) outDiag.pcBarType = FastRd8(save + kSaveOffPcBarType);
        if (Readable(save + kSaveOffCollabBitIgni, 4U)) {
            outDiag.igniBit = static_cast<std::uint8_t>((FastRd32(save + kSaveOffCollabBitIgni) >> 3U) & 1U);
        }
        const auto fnUnl = reinterpret_cast<std::uint8_t(__fastcall*)(int, char, std::uintptr_t)>(
            exeBase + kRvaFnIsGestureUnlocked);
        const auto fnGUse = reinterpret_cast<std::uint8_t(__fastcall*)(int)>(
            exeBase + kRvaFnIsGestureUsable);
        const auto fnPUse = reinterpret_cast<std::uint8_t(__fastcall*)(int)>(
            exeBase + kRvaFnIsPoseUsable);
        const auto fnCnt = reinterpret_cast<std::uint32_t(__fastcall*)(int, int)>(
            exeBase + kRvaFnGetItemCount);
        outDiag.g49Unl     = fnUnl(0x31, 0, save) != 0U ? 1U : 0U;
        outDiag.g49Use     = fnGUse(0x31) != 0U ? 1U : 0U;
        outDiag.g1Use      = fnGUse(1) != 0U ? 1U : 0U;
        outDiag.p0Use      = fnPUse(0) != 0U ? 1U : 0U;
        outDiag.item3bcCnt = fnCnt(0x3BC, 0);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResetHudItemBarCursorToFirst(std::uintptr_t exeBase,
                                  std::uint32_t targetItemBarToken,
                                  TasItemBarCursorDiag* outDiag) noexcept {
    if (outDiag) *outDiag = TasItemBarCursorDiag{};
    __try {
        const std::uintptr_t gui = RdPtr(exeBase + kRvaPMhGUI);
        if (!gui || !Readable(gui + kGuiOffItemWindow, 8U)) return false;
        const std::uintptr_t itemWin = FastRdPtr(gui + kGuiOffItemWindow);
        if (!itemWin || !Readable(itemWin + 0x0CU, 1U) || (FastRd8(itemWin + 0x0CU) & 0x0EU) == 0U) {
            return false;
        }
        if (!Readable(itemWin + kItemWinOffItemCursor, 8U) ||
            !Readable(itemWin + kItemWinOffPlayer, 8U) ||
            !Readable(itemWin + kItemWinOffEntryCount, 8U)) {
            return false;
        }
        const std::int32_t prevCur = static_cast<std::int32_t>(FastRd32(itemWin + kItemWinOffItemCursor));
        if (outDiag) outDiag->prevCur = prevCur;

        std::uint32_t targetItemId = 0U;
        if (targetItemBarToken != 0U) {
            const std::uintptr_t save = GetActiveSave(exeBase);
            if (save) {
                const auto tokToItem = reinterpret_cast<std::uint32_t(__fastcall*)(std::uintptr_t, std::uint32_t)>(
                    exeBase + kRvaFnBarTokenToItemId);
                targetItemId = tokToItem(save, targetItemBarToken);
            }
        }
        if (outDiag) outDiag->targetItemId = targetItemId;

        // Check whether the cursor is ALREADY pointing at the desired first real item so we can
        // avoid unnecessary RefreshItems() calls on Frame 0 when early loading already placed it.
        const std::uint64_t preCountRaw = static_cast<std::uint64_t>(FastRdPtr(itemWin + kItemWinOffEntryCount));
        const std::uint32_t preCount = (preCountRaw > 256ULL) ? 256U : static_cast<std::uint32_t>(preCountRaw);
        if (prevCur >= 0 && static_cast<std::uint32_t>(prevCur) < preCount && preCount > 1U) {
            const std::uintptr_t curEnt = itemWin + kItemWinOffEntries +
                static_cast<std::uintptr_t>(prevCur) * kItemWinEntryStride;
            if (Readable(curEnt, 8U)) {
                const std::uint32_t curT  = FastRd32(curEnt + 0x00U);
                const std::uint32_t curId = FastRd32(curEnt + 0x04U);
                const bool alreadyMatched = (targetItemId != 0U)
                    ? ((curT != 0U || curId != 0U) && curId == targetItemId)
                    : (prevCur == 1 && (curT != 0U || curId != 0U));
                if (alreadyMatched) {
                    if (outDiag) {
                        outDiag->count  = preCount;
                        outDiag->newCur = prevCur;
                        if (Readable(itemWin + kItemWinOffEntries, 8U)) {
                            outDiag->slot0Type = FastRd32(itemWin + kItemWinOffEntries + 0x00U);
                            outDiag->slot0Id   = FastRd32(itemWin + kItemWinOffEntries + 0x04U);
                        }
                        if (Readable(itemWin + kItemWinOffEntries + kItemWinEntryStride, 8U)) {
                            outDiag->slot1Type = FastRd32(itemWin + kItemWinOffEntries + kItemWinEntryStride + 0x00U);
                            outDiag->slot1Id   = FastRd32(itemWin + kItemWinOffEntries + kItemWinEntryStride + 0x04U);
                        }
                    }
                    return true;
                }
            }
        }

        if (Readable(gui + kGuiOffItemBarDirty, 1U)) {
            *reinterpret_cast<std::uint8_t*>(gui + kGuiOffItemBarDirty) = 1U;
        }
        const std::uintptr_t winPl = FastRdPtr(itemWin + kItemWinOffPlayer);
        if (!winPl) return false;

        const auto refreshItems = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(
            exeBase + kRvaFnHudItemWinRefreshIt);
        const auto refreshAmmo = reinterpret_cast<void(__fastcall*)(std::uintptr_t)>(
            exeBase + kRvaFnHudItemWinRefreshAm);

        // First refresh rebuilds itemWin+0x4570 from the updated itemBarOrder & hiddenItemBits.
        // Note: FUN_141E2DE70 ALWAYS inserts an empty slot {type=0, id=0} at index 0, so the
        // first real item sits at index 1 (or the first non-zero entry).
        refreshItems(itemWin);

        const std::uint64_t rawCount = static_cast<std::uint64_t>(FastRdPtr(itemWin + kItemWinOffEntryCount));
        const std::uint32_t count = (rawCount > 256ULL) ? 256U : static_cast<std::uint32_t>(rawCount);
        if (outDiag) {
            outDiag->count = count;
            if (count > 0U && Readable(itemWin + kItemWinOffEntries, 8U)) {
                outDiag->slot0Type = FastRd32(itemWin + kItemWinOffEntries + 0x00U);
                outDiag->slot0Id   = FastRd32(itemWin + kItemWinOffEntries + 0x04U);
            }
            if (count > 1U && Readable(itemWin + kItemWinOffEntries + kItemWinEntryStride, 8U)) {
                outDiag->slot1Type = FastRd32(itemWin + kItemWinOffEntries + kItemWinEntryStride + 0x00U);
                outDiag->slot1Id   = FastRd32(itemWin + kItemWinOffEntries + kItemWinEntryStride + 0x04U);
            }
        }

        std::int32_t firstRealIdx = -1;
        std::int32_t matchIdx     = -1;
        for (std::uint32_t i = 0U; i < count; ++i) {
            const std::uintptr_t ent = itemWin + kItemWinOffEntries + static_cast<std::uintptr_t>(i) * kItemWinEntryStride;
            if (!Readable(ent, 8U)) break;
            const std::uint32_t entType = FastRd32(ent + 0x00U);
            const std::uint32_t entId   = FastRd32(ent + 0x04U);
            if (entType == 0U && entId == 0U) continue;
            if (firstRealIdx < 0) firstRealIdx = static_cast<std::int32_t>(i);
            if (targetItemId != 0U && entId == targetItemId && matchIdx < 0) {
                matchIdx = static_cast<std::int32_t>(i);
                break;
            }
        }

        const std::int32_t chosenIdx = (matchIdx >= 0) ? matchIdx : ((firstRealIdx >= 0) ? firstRealIdx : 0);
        *reinterpret_cast<std::int32_t*>(itemWin + kItemWinOffItemCursor) = chosenIdx;
        refreshItems(itemWin);
        refreshAmmo(itemWin);
        if (outDiag) {
            outDiag->newCur = static_cast<std::int32_t>(FastRd32(itemWin + kItemWinOffItemCursor));
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool CaptureCurrentEquipFromGame(std::uintptr_t exeBase, TasCustomEquip& outEquip) noexcept {
    __try {
        const std::uintptr_t save = GetActiveSave(exeBase);
        if (!save) return false;

        outEquip = TasCustomEquip{};
        outEquip.structSize = static_cast<std::uint32_t>(sizeof(TasCustomEquip));

        auto readWorkDecos = [&](std::uintptr_t work, std::int32_t dst[3]) {
            for (int d = 0; d < 3; ++d) {
                const std::int32_t jid = static_cast<std::int32_t>(FastRd32(work + kEquipOffDecos + d * 4U));
                dst[d] = (jid >= 0) ? static_cast<std::int32_t>(ConvertJewelToItemId(exeBase, jid)) : 0;
            }
        };

        const bool scratchActive = Readable(save + kSaveOffIsArenaEquip, 1U) &&
                                   (FastRd8(save + kSaveOffIsArenaEquip) != 0U);
        if (scratchActive) {
            const std::uintptr_t wpWork = save + kSaveOffArenaWeapon;
            if (!Readable(wpWork, kEquipWorkStride) ||
                static_cast<std::int32_t>(FastRd32(wpWork + kEquipOffEquipType)) != 1) {
                return false;
            }
            outEquip.wpType = FastRd32(wpWork + kEquipOffKind);
            outEquip.wpId   = static_cast<std::int32_t>(FastRd32(wpWork + kEquipOffId));
            readWorkDecos(wpWork, outEquip.weaponDecos);
            if (outEquip.wpType == 12U || outEquip.wpType == 13U) {
                for (int m = 0; m < 5; ++m) outEquip.bowgunMods[m] = FastRd32(wpWork + kEquipOffBowgunMods + m * 4U);
            }
            for (int s = 0; s < 3; ++s) outEquip.specialUpgrades[s] = FastRd32(wpWork + 0x50U + s * 4U);
            outEquip.augExtraSlots = FastRd8(wpWork + 0x68U);
            outEquip.attackAug     = FastRd8(wpWork + 0x69U);
            outEquip.affinityAug   = FastRd8(wpWork + 0x6AU);
            outEquip.defenseAug    = FastRd8(wpWork + 0x6BU);
            outEquip.decoSlotAug   = FastRd8(wpWork + 0x6CU);
            outEquip.healthAug     = FastRd8(wpWork + 0x6DU);
            outEquip.elementAug    = FastRd8(wpWork + 0x6EU);
            ExtractWeaponExtrasFromWork(wpWork, outEquip);

            const std::uintptr_t kinWork = save + kSaveOffArenaWeapon + 9U * kEquipWorkStride;
            if (outEquip.wpType == 10U && Readable(kinWork, kEquipWorkStride) &&
                static_cast<std::int32_t>(FastRd32(kinWork + kEquipOffEquipType)) == 4) {
                outEquip.kinsectId  = static_cast<std::int32_t>(FastRd32(kinWork + kEquipOffId));
                outEquip.kinsectLvl = FastRd32(kinWork + kEquipOffBowgunMods);
            }
            for (std::uint32_t slot = 0U; slot < 5U; ++slot) {
                const std::uintptr_t w = save + kSaveOffArenaWeapon + static_cast<std::uintptr_t>(1U + slot) * kEquipWorkStride;
                if (!Readable(w, kEquipWorkStride)) continue;
                if (static_cast<std::int32_t>(FastRd32(w + kEquipOffEquipType)) == 0 &&
                    static_cast<std::int32_t>(FastRd32(w + kEquipOffId)) >= 0) {
                    outEquip.armorIds[slot]    = static_cast<std::int32_t>(FastRd32(w + kEquipOffId));
                    outEquip.armorLevels[slot] = FastRd32(w + kEquipOffLevel);
                    readWorkDecos(w, outEquip.armorDecos[slot]);
                }
            }
            const std::uintptr_t chWork = save + kSaveOffArenaWeapon + 6U * kEquipWorkStride;
            if (Readable(chWork, kEquipWorkStride) &&
                static_cast<std::int32_t>(FastRd32(chWork + kEquipOffEquipType)) == 0 &&
                static_cast<std::int32_t>(FastRd32(chWork + kEquipOffId)) >= 0) {
                outEquip.charmId = static_cast<std::int32_t>(FastRd32(chWork + kEquipOffId));
                readWorkDecos(chWork, outEquip.armorDecos[5]);
            }
            for (int m = 0; m < 2; ++m) {
                const std::uintptr_t mw = save + kSaveOffArenaWeapon + static_cast<std::uintptr_t>(7 + m) * kEquipWorkStride;
                if (Readable(mw, kEquipWorkStride) && static_cast<std::int32_t>(FastRd32(mw + kEquipOffEquipType)) == 3) {
                    const std::int32_t mid = static_cast<std::int32_t>(FastRd32(mw + kEquipOffId));
                    if (mid >= 0) {
                        outEquip.mantleIds[m]      = mid;
                        outEquip.mantleUpgraded[m] = (FastRd32(mw + kEquipOffLevel) != 0U) ? 1 : 0;
                        readWorkDecos(mw, outEquip.mantleDecos[m]);
                    }
                }
            }
        } else {
            if (!Readable(save + kSaveOffCurEquipSlots, 0x24U)) return false;
            const std::uint32_t wpBoxIdx = FastRd32(save + kSaveOffCurEquipSlots);
            if (wpBoxIdx >= kEquipBoxCount) return false;
            const std::uintptr_t wpWork = save + kSaveOffEquipBox + static_cast<std::uintptr_t>(wpBoxIdx) * kEquipWorkStride;
            if (!Readable(wpWork, kEquipWorkStride) ||
                static_cast<std::int32_t>(FastRd32(wpWork + kEquipOffEquipType)) != 1) {
                return false;
            }
            outEquip.wpType = FastRd32(wpWork + kEquipOffKind);
            outEquip.wpId   = static_cast<std::int32_t>(FastRd32(wpWork + kEquipOffId));
            readWorkDecos(wpWork, outEquip.weaponDecos);
            const std::uint32_t rawMod0 = FastRd32(wpWork + kEquipOffBowgunMods);
            if (outEquip.wpType == 12U || outEquip.wpType == 13U) {
                for (int m = 0; m < 5; ++m) outEquip.bowgunMods[m] = FastRd32(wpWork + kEquipOffBowgunMods + m * 4U);
            }
            for (int s = 0; s < 3; ++s) outEquip.specialUpgrades[s] = FastRd32(wpWork + 0x50U + s * 4U);
            outEquip.augExtraSlots = FastRd8(wpWork + 0x68U);
            outEquip.attackAug     = FastRd8(wpWork + 0x69U);
            outEquip.affinityAug   = FastRd8(wpWork + 0x6AU);
            outEquip.defenseAug    = FastRd8(wpWork + 0x6BU);
            outEquip.decoSlotAug   = FastRd8(wpWork + 0x6CU);
            outEquip.healthAug     = FastRd8(wpWork + 0x6DU);
            outEquip.elementAug    = FastRd8(wpWork + 0x6EU);
            ExtractWeaponExtrasFromWork(wpWork, outEquip);

            if (outEquip.wpType == 10U && rawMod0 < kEquipBoxCount) {
                const std::uintptr_t kinWork = save + kSaveOffEquipBox + static_cast<std::uintptr_t>(rawMod0) * kEquipWorkStride;
                if (Readable(kinWork, kEquipWorkStride) &&
                    static_cast<std::int32_t>(FastRd32(kinWork + kEquipOffEquipType)) == 4) {
                    outEquip.kinsectId  = static_cast<std::int32_t>(FastRd32(kinWork + kEquipOffId));
                    outEquip.kinsectLvl = FastRd32(kinWork + kEquipOffBowgunMods);
                }
            }
            for (std::uint32_t slot = 0U; slot < 5U; ++slot) {
                const std::uint32_t boxIdx = FastRd32(save + kSaveOffCurEquipSlots + (slot + 1U) * 4U);
                if (boxIdx >= kEquipBoxCount) continue;
                const std::uintptr_t w = save + kSaveOffEquipBox + static_cast<std::uintptr_t>(boxIdx) * kEquipWorkStride;
                if (!Readable(w, kEquipWorkStride) || static_cast<std::int32_t>(FastRd32(w + kEquipOffEquipType)) != 0) continue;
                outEquip.armorIds[slot]    = static_cast<std::int32_t>(FastRd32(w + kEquipOffId));
                outEquip.armorLevels[slot] = FastRd32(w + kEquipOffLevel);
                readWorkDecos(w, outEquip.armorDecos[slot]);
            }
            const std::uint32_t chBoxIdx = FastRd32(save + kSaveOffCurEquipSlots + 6U * 4U);
            if (chBoxIdx < kEquipBoxCount) {
                const std::uintptr_t w = save + kSaveOffEquipBox + static_cast<std::uintptr_t>(chBoxIdx) * kEquipWorkStride;
                if (Readable(w, kEquipWorkStride)) {
                    outEquip.charmId = static_cast<std::int32_t>(FastRd32(w + kEquipOffId));
                    readWorkDecos(w, outEquip.armorDecos[5]);
                }
            }
            const auto isUpgraded = reinterpret_cast<bool(__fastcall*)(std::uint32_t)>(exeBase + kRvaFnIsMantleUpgraded);
            for (int m = 0; m < 2; ++m) {
                const std::int32_t toolId = static_cast<std::int32_t>(FastRd32(save + kSaveOffCurMantles + m * 4U));
                if (toolId >= 0 && static_cast<std::uint32_t>(toolId) < kMantleWorkCount) {
                    outEquip.mantleIds[m]      = toolId;
                    outEquip.mantleUpgraded[m] = isUpgraded(static_cast<std::uint32_t>(toolId)) ? 1 : 0;
                    const std::uintptr_t mw = save + kSaveOffMantleWorks + static_cast<std::uintptr_t>(toolId) * kEquipWorkStride;
                    if (Readable(mw, kEquipWorkStride)) {
                        readWorkDecos(mw, outEquip.mantleDecos[m]);
                    }
                }
            }
        }

        // Capture layered armor & pigments too; playback decides whether to apply them.
        PigmentData pigs{};
        std::int32_t lay[6] = {-1, -1, -1, -1, -1, -1};
        if (ReadSaveLayeredAndPigments(save, lay, pigs)) {
            outEquip.flags |= kTasEquipHasLayered | kTasEquipHasPigments;
            std::memcpy(outEquip.layeredIds, lay, sizeof(lay));
            outEquip.armorPigmentEnable    = pigs.armorEnable;
            outEquip.armorPigmentRainbow   = pigs.armorRainbow;
            outEquip.layeredPigmentEnable  = pigs.layeredEnable;
            outEquip.layeredPigmentRainbow = pigs.layeredRainbow;
            std::memcpy(outEquip.armorPigmentRgba, pigs.armorRgba, sizeof(pigs.armorRgba));
            std::memcpy(outEquip.layeredPigmentRgba, pigs.layeredRgba, sizeof(pigs.layeredRgba));
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool CaptureCurrentItemsFromGame(std::uintptr_t exeBase, TasCustomItems& outItems) noexcept {
    __try {
        const std::uintptr_t save = GetActiveSave(exeBase);
        if (!save) return false;

        outItems = TasCustomItems{};
        outItems.structSize = static_cast<std::uint32_t>(sizeof(TasCustomItems));

        if (Readable(save + kSaveOffItemPouch, 24U * 0x10U)) {
            std::uint32_t dst = 0U;
            for (std::uint32_t i = 0U; i < 24U && dst < kTasMaxPouchItems; ++i) {
                const std::uintptr_t w = save + kSaveOffItemPouch + static_cast<std::uintptr_t>(i) * 0x10U;
                const std::uint32_t id  = FastRd32(w + 0x08U);
                const std::uint32_t cnt = FastRd32(w + 0x0CU);
                if (id != 0U && cnt != 0U) {
                    outItems.items[dst].itemId = id;
                    outItems.items[dst].count  = cnt;
                    ++dst;
                }
            }
            outItems.itemCount = dst;
            outItems.flags |= kTasItemsHasPouch;
        }

        if (Readable(save + kSaveOffAmmoPouch, 16U * 0x10U)) {
            std::uint32_t dst = 0U;
            for (std::uint32_t i = 0U; i < 16U && dst < kTasMaxPouchAmmo; ++i) {
                const std::uintptr_t w = save + kSaveOffAmmoPouch + static_cast<std::uintptr_t>(i) * 0x10U;
                const std::uint32_t id  = FastRd32(w + 0x08U);
                const std::uint32_t cnt = FastRd32(w + 0x0CU);
                if (id != 0U && cnt != 0U) {
                    outItems.ammo[dst].itemId = id;
                    outItems.ammo[dst].count  = cnt;
                    ++dst;
                }
            }
            outItems.ammoCount = dst;
            outItems.flags |= kTasItemsHasPouch;
        }

        if (Readable(save + kSaveOffItemBarOrder, 0xA0U)) {
            const auto itemToToken = reinterpret_cast<std::uint32_t(__fastcall*)(std::uintptr_t, std::uint32_t)>(
                exeBase + kRvaFnItemIdToBarToken);
            for (std::uint32_t i = 0U; i < kTasItemBarSlots; ++i) {
                const std::uint32_t id = FastRd32(save + kSaveOffItemBarOrder + static_cast<std::uintptr_t>(i) * 4U);
                if (id == 0U) {
                    outItems.itemBarOrder[i] = 0U;
                } else {
                    const std::uint32_t tok = itemToToken(save, id);
                    outItems.itemBarOrder[i] = (tok != 0U) ? tok : id;
                }
            }
            outItems.flags |= kTasItemsHasItemBar;
        }

        if (Readable(save + kSaveOffAmmoBarOrder, 0xA0U)) {
            std::memcpy(outItems.ammoBarOrder, reinterpret_cast<const void*>(save + kSaveOffAmmoBarOrder),
                        sizeof(outItems.ammoBarOrder));
            outItems.flags |= kTasItemsHasAmmoBar;
        }

        ReadQuestRadialFromSave(exeBase, save, outItems.radialNames, outItems.radialSlots,
                                outItems.activePadWheel, outItems.activePcWheel);
        outItems.flags |= kTasItemsHasRadial | kTasItemsHasActiveWheels;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool CaptureEquipFromSavedLoadout(std::uintptr_t exeBase,
                                  std::uint32_t oneBasedSlot,
                                  TasCustomEquip& outEquip) noexcept {
    if (oneBasedSlot == 0U || oneBasedSlot > kEquipLoadoutCount) return false;
    __try {
        const std::uintptr_t save = GetActiveSave(exeBase);
        if (!save) return false;
        const std::uintptr_t entry = save + kSaveOffEquipLoadouts +
            static_cast<std::uintptr_t>(oneBasedSlot - 1U) * kEquipLoadoutStride;
        if (!Readable(entry, kEquipLoadoutStride)) return false;

        const std::uint32_t wpBoxIdx = FastRd32(entry + 0x10CU);
        if (wpBoxIdx >= kEquipBoxCount) return false;
        const std::uintptr_t wpWork = save + kSaveOffEquipBox +
            static_cast<std::uintptr_t>(wpBoxIdx) * kEquipWorkStride;
        if (!Readable(wpWork, kEquipWorkStride) ||
            static_cast<std::int32_t>(FastRd32(wpWork + kEquipOffEquipType)) != 1) {
            return false;
        }

        outEquip = TasCustomEquip{};
        outEquip.structSize = static_cast<std::uint32_t>(sizeof(TasCustomEquip));

        auto readLoadoutDecos = [&](std::uint32_t slot, std::int32_t dst[3]) {
            for (int d = 0; d < 3; ++d) {
                const std::int32_t jid = static_cast<std::int32_t>(FastRd32(entry + 0x130U + slot * 12U + d * 4U));
                dst[d] = (jid >= 0) ? static_cast<std::int32_t>(ConvertJewelToItemId(exeBase, jid)) : 0;
            }
        };

        outEquip.wpType = FastRd32(wpWork + kEquipOffKind);
        outEquip.wpId   = static_cast<std::int32_t>(FastRd32(wpWork + kEquipOffId));
        readLoadoutDecos(0U, outEquip.weaponDecos);

        if (outEquip.wpType == 12U || outEquip.wpType == 13U) {
            for (int m = 0; m < 5; ++m) {
                outEquip.bowgunMods[m] = FastRd32(entry + 0x19CU + static_cast<std::uintptr_t>(m) * 4U);
            }
        } else if (outEquip.wpType == 10U) {
            const std::uint32_t kinBoxIdx = FastRd32(entry + 0x19CU);
            if (kinBoxIdx < kEquipBoxCount) {
                const std::uintptr_t kinWork = save + kSaveOffEquipBox +
                    static_cast<std::uintptr_t>(kinBoxIdx) * kEquipWorkStride;
                if (Readable(kinWork, kEquipWorkStride) &&
                    static_cast<std::int32_t>(FastRd32(kinWork + kEquipOffEquipType)) == 4) {
                    outEquip.kinsectId  = static_cast<std::int32_t>(FastRd32(kinWork + kEquipOffId));
                    outEquip.kinsectLvl = FastRd32(kinWork + kEquipOffBowgunMods);
                }
            }
        }
        for (int s = 0; s < 3; ++s) outEquip.specialUpgrades[s] = FastRd32(wpWork + 0x50U + s * 4U);
        outEquip.augExtraSlots = FastRd8(wpWork + 0x68U);
        outEquip.attackAug     = FastRd8(wpWork + 0x69U);
        outEquip.affinityAug   = FastRd8(wpWork + 0x6AU);
        outEquip.defenseAug    = FastRd8(wpWork + 0x6BU);
        outEquip.decoSlotAug   = FastRd8(wpWork + 0x6CU);
        outEquip.healthAug     = FastRd8(wpWork + 0x6DU);
        outEquip.elementAug    = FastRd8(wpWork + 0x6EU);
        ExtractWeaponExtrasFromWork(wpWork, outEquip);
        const std::int32_t loadoutPendant = static_cast<std::int32_t>(FastRd32(entry + 0x2A8U));
        if (loadoutPendant >= 0) {
            outEquip.flags |= kTasEquipHasPendant;
            outEquip.pendantId = loadoutPendant;
        }

        for (std::uint32_t slot = 0U; slot < 5U; ++slot) {
            const std::uint32_t boxIdx = FastRd32(entry + 0x10CU + (slot + 1U) * 4U);
            if (boxIdx >= kEquipBoxCount) continue;
            const std::uintptr_t w = save + kSaveOffEquipBox + static_cast<std::uintptr_t>(boxIdx) * kEquipWorkStride;
            if (!Readable(w, kEquipWorkStride) ||
                static_cast<std::int32_t>(FastRd32(w + kEquipOffEquipType)) != 0) {
                continue;
            }
            outEquip.armorIds[slot]    = static_cast<std::int32_t>(FastRd32(w + kEquipOffId));
            outEquip.armorLevels[slot] = FastRd32(w + kEquipOffLevel);
            readLoadoutDecos(slot + 1U, outEquip.armorDecos[slot]);
        }
        const std::uint32_t chBoxIdx = FastRd32(entry + 0x10CU + 6U * 4U);
        if (chBoxIdx < kEquipBoxCount) {
            const std::uintptr_t w = save + kSaveOffEquipBox + static_cast<std::uintptr_t>(chBoxIdx) * kEquipWorkStride;
            if (Readable(w, kEquipWorkStride)) {
                outEquip.charmId = static_cast<std::int32_t>(FastRd32(w + kEquipOffId));
                readLoadoutDecos(6U, outEquip.armorDecos[5]);
            }
        }

        const auto isUpgraded = reinterpret_cast<bool(__fastcall*)(std::uint32_t)>(exeBase + kRvaFnIsMantleUpgraded);
        for (int m = 0; m < 2; ++m) {
            const std::int32_t toolId = static_cast<std::int32_t>(FastRd32(entry + 0x128U + m * 4U));
            if (toolId >= 0 && static_cast<std::uint32_t>(toolId) < kMantleWorkCount) {
                outEquip.mantleIds[m]      = toolId;
                outEquip.mantleUpgraded[m] = isUpgraded(static_cast<std::uint32_t>(toolId)) ? 1 : 0;
                readLoadoutDecos(static_cast<std::uint32_t>(7 + m), outEquip.mantleDecos[m]);
            }
        }

        // Layered & pigments saved in this Equipment Loadout
        outEquip.flags |= kTasEquipHasLayered | kTasEquipHasPigments;
        for (int i = 0; i < 6; ++i) {
            outEquip.layeredIds[i]         = static_cast<std::int32_t>(FastRd32(entry + 0x270U + static_cast<std::uintptr_t>(i) * 4U));
            outEquip.armorPigmentRgba[i]   = FastRd32(entry + 0x258U + static_cast<std::uintptr_t>(i) * 4U);
            outEquip.layeredPigmentRgba[i] = FastRd32(entry + 0x290U + static_cast<std::uintptr_t>(i) * 4U);
        }
        outEquip.armorPigmentEnable    = FastRd32(entry + 0x250U);
        outEquip.armorPigmentRainbow   = FastRd32(entry + 0x254U);
        outEquip.layeredPigmentEnable  = FastRd32(entry + 0x288U);
        outEquip.layeredPigmentRainbow = FastRd32(entry + 0x28CU);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool CaptureItemsFromSavedLoadout(std::uintptr_t exeBase,
                                  std::uint32_t oneBasedDisplaySlot,
                                  bool includeRadial,
                                  TasCustomItems& outItems) noexcept {
    if (oneBasedDisplaySlot == 0U || oneBasedDisplaySlot > kItemSetUiCount) return false;
    __try {
        const std::uintptr_t save = GetActiveSave(exeBase);
        if (!save) return false;

        const std::uint32_t dispIdx = oneBasedDisplaySlot - 1U;
        if (!Readable(save + kSaveOffItemSetIndices + dispIdx, 1U)) return false;
        const std::int8_t storageIdx = static_cast<std::int8_t>(FastRd8(save + kSaveOffItemSetIndices + dispIdx));
        if (storageIdx < 0 || static_cast<std::uint32_t>(storageIdx) >= kItemSetCount) return false;
        const std::uint32_t sIdx = static_cast<std::uint32_t>(storageIdx);

        if (Readable(save + kSaveOffItemSetPopBits + (sIdx >> 5U) * 4U, 4U)) {
            const std::uint32_t bits = FastRd32(save + kSaveOffItemSetPopBits + (sIdx >> 5U) * 4U);
            if (((bits >> (sIdx & 31U)) & 1U) == 0U) return false;
        }
        const std::uintptr_t entry = save + kSaveOffItemSets + static_cast<std::uintptr_t>(sIdx) * kItemSetStride;
        if (!Readable(entry, kItemSetStride)) return false;

        outItems = TasCustomItems{};
        outItems.structSize = static_cast<std::uint32_t>(sizeof(TasCustomItems));

        std::uint32_t dstI = 0U;
        for (std::uint32_t i = 0U; i < 24U && dstI < kTasMaxPouchItems; ++i) {
            const std::uintptr_t w = entry + 0x028U + static_cast<std::uintptr_t>(i) * 0x10U;
            const std::uint32_t id  = FastRd32(w + 0x08U);
            const std::uint32_t cnt = FastRd32(w + 0x0CU);
            if (id != 0U && cnt != 0U) {
                outItems.items[dstI].itemId = id;
                outItems.items[dstI].count  = cnt;
                ++dstI;
            }
        }
        outItems.itemCount = dstI;

        std::uint32_t dstA = 0U;
        for (std::uint32_t i = 0U; i < 16U && dstA < kTasMaxPouchAmmo; ++i) {
            const std::uintptr_t w = entry + 0x1A8U + static_cast<std::uintptr_t>(i) * 0x10U;
            const std::uint32_t id  = FastRd32(w + 0x08U);
            const std::uint32_t cnt = FastRd32(w + 0x0CU);
            if (id != 0U && cnt != 0U) {
                outItems.ammo[dstA].itemId = id;
                outItems.ammo[dstA].count  = cnt;
                ++dstA;
            }
        }
        outItems.ammoCount = dstA;
        outItems.flags |= kTasItemsHasPouch;

        std::memcpy(outItems.itemBarOrder, reinterpret_cast<const void*>(entry + 0x2A8U), sizeof(outItems.itemBarOrder));
        std::memcpy(outItems.ammoBarOrder, reinterpret_cast<const void*>(entry + 0x348U), sizeof(outItems.ammoBarOrder));
        outItems.flags |= kTasItemsHasItemBar | kTasItemsHasAmmoBar;

        if (includeRadial) {
            std::memcpy(outItems.radialNames, reinterpret_cast<const void*>(entry + 0x3E8U), sizeof(outItems.radialNames));
            for (std::uint32_t w = 0U; w < kTasRadialWheels; ++w) {
                for (std::uint32_t s = 0U; s < kTasRadialSlots; ++s) {
                    const std::uintptr_t p = entry + 0x468U + static_cast<std::uintptr_t>(w * 8U + s) * 0x18U;
                    outItems.radialSlots[w][s].type  = FastRd32(p + 0x08U);
                    outItems.radialSlots[w][s].id    = FastRd32(p + 0x0CU);
                    outItems.radialSlots[w][s].b0    = FastRd8(p + 0x10U);
                    outItems.radialSlots[w][s].b1    = FastRd8(p + 0x11U);
                    outItems.radialSlots[w][s].param = FastRd32(p + 0x14U);
                }
            }
            if (Readable(save + kSaveOffRadialWheelPad, 4U)) outItems.activePadWheel = FastRd32(save + kSaveOffRadialWheelPad);
            const std::uintptr_t userMgr = RdPtr(exeBase + kRvaPUserData);
            if (userMgr && Readable(userMgr + kUserOffRadialWheelPc, 4U)) outItems.activePcWheel = FastRd32(userMgr + kUserOffRadialWheelPc);
            outItems.flags |= kTasItemsHasRadial | kTasItemsHasActiveWheels;
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ApplyScratchLoadoutToGame(std::uintptr_t exeBase,
                               std::uintptr_t mainPl,
                               const TasCustomEquip& eq,
                               const TasCustomItems* optItems,
                               const std::uint8_t* optHiddenBits,
                               const TasScratchApplyOptions& opts,
                               TasScratchBackup& backup) noexcept {
    __try {
        const std::uintptr_t save = GetActiveSave(exeBase);
        if (!save) return false;

        CAcEquip acEq{};
        WeaponExtras meta{};
        if (!BuildAcEquipFromCustom(exeBase, save, eq, acEq, meta)) return false;

        const bool inQuest = IsInQuestField(exeBase);
        std::int32_t prevActiveMantle = -1;
        float savedMantleCds[20] = {};
        bool hasSavedMantleCds = false;
        if (opts.preserveMantleCd) {
            SnapshotMantleCooldowns(exeBase, mainPl, inQuest, prevActiveMantle, savedMantleCds, hasSavedMantleCds);
        }

        const bool enteringScratch = (Rd8(save + kSaveOffIsArenaEquip) == 0U);
        const bool hadValidBackup  = backup.valid;
        const bool prevPouchReplaced  = hadValidBackup ? backup.pouchReplaced  : false;
        const bool prevBarReplaced    = hadValidBackup ? backup.barReplaced    : false;
        const bool prevRadialReplaced = hadValidBackup ? backup.radialReplaced : false;
        const bool prevLayeredTouched = hadValidBackup ? backup.layeredTouched : false;

        // Only capture backup on first entry; if stage-init FUN_14134FEE0(save, 0) cleared
        // save+0x2691A0 mid-load and we are re-applying, preserve the player's original backup
        // (especially radial/hidden-item bits/food which native RestoreArenaEquip doesn't restore).
        if (!backup.valid) {
            const bool prevFood = backup.foodTouched;
            std::int32_t prevFoodStats[8] = {};
            if (prevFood) std::memcpy(prevFoodStats, backup.foodStats, sizeof(prevFoodStats));
            const bool prevOpts = backup.gameOptionsTouched;
            std::uint8_t prevGameOpts[kTasGameOptionsBytes] = {};
            if (prevOpts) std::memcpy(prevGameOpts, backup.gameOptions, sizeof(prevGameOpts));
            backup = TasScratchBackup{};
            if (prevFood) {
                backup.foodTouched = true;
                std::memcpy(backup.foodStats, prevFoodStats, sizeof(prevFoodStats));
            }
            if (prevOpts) {
                backup.gameOptionsTouched = true;
                std::memcpy(backup.gameOptions, prevGameOpts, sizeof(prevGameOpts));
            }
            PigmentData pigs{};
            if (ReadSaveLayeredAndPigments(save, backup.layeredIds, pigs)) {
                backup.armorPigmentEnable    = pigs.armorEnable;
                backup.armorPigmentRainbow   = pigs.armorRainbow;
                backup.layeredPigmentEnable  = pigs.layeredEnable;
                backup.layeredPigmentRainbow = pigs.layeredRainbow;
                std::memcpy(backup.armorPigmentRgba, pigs.armorRgba, sizeof(pigs.armorRgba));
                std::memcpy(backup.layeredPigmentRgba, pigs.layeredRgba, sizeof(pigs.layeredRgba));
            }
            ReadQuestRadialFromSave(exeBase, save, backup.radialNames, backup.radialSlots,
                                    backup.radialWheelPad, backup.radialWheelPc);
            if (Readable(save + kSaveOffHiddenItemBits, kTasHiddenItemBytes)) {
                std::memcpy(backup.hiddenItemBits,
                            reinterpret_cast<const void*>(save + kSaveOffHiddenItemBits),
                            kTasHiddenItemBytes);
            }
            SnapshotCollabGestureBits(exeBase, save, backup);
            if (Rd8(save + kSaveOffIsArenaEquip) == 0U && Readable(save + kSaveOffCurEquipSlots, 4U)) {
                const std::uint32_t wpBoxIdx = FastRd32(save + kSaveOffCurEquipSlots);
                if (wpBoxIdx < kEquipBoxCount) {
                    const std::uintptr_t wpWork = save + kSaveOffEquipBox +
                        static_cast<std::uintptr_t>(wpBoxIdx) * kEquipWorkStride;
                    if (Readable(wpWork, kEquipWorkStride) &&
                        static_cast<std::int32_t>(FastRd32(wpWork + kEquipOffEquipType)) == 1) {
                        backup.hasPlayerWpCosmetics = true;
                        backup.playerWpType         = FastRd32(wpWork + kEquipOffKind);
                        backup.playerWpLayeredBase  = static_cast<std::int16_t>(FastRd16(wpWork + kEquipOffLayeredBase));
                        backup.playerWpLayeredParts = static_cast<std::int16_t>(FastRd16(wpWork + kEquipOffLayeredParts));
                        backup.playerWpPendant      = static_cast<std::int32_t>(FastRd32(wpWork + kEquipOffPendant));
                    }
                }
            }
            backup.valid = true;
        }

        const bool applyItems = opts.applyItems && optItems && (optItems->flags != kTasItemsNone);
        const std::uint32_t itemFlags = applyItems ? optItems->flags : kTasItemsNone;

        backup.pouchReplaced      = prevPouchReplaced  || ((itemFlags & kTasItemsHasPouch) != 0U);
        backup.barReplaced        = prevBarReplaced    || ((itemFlags & (kTasItemsHasPouch | kTasItemsHasItemBar | kTasItemsHasAmmoBar)) != 0U);
        backup.radialReplaced     = prevRadialReplaced || ((itemFlags & (kTasItemsHasRadial | kTasItemsHasActiveWheels)) != 0U);
        backup.layeredTouched     = prevLayeredTouched || (opts.applyLayered && (meta.hasLayered || meta.hasPigments));
        backup.hiddenItemsTouched = backup.hiddenItemsTouched || (opts.applyItems && optHiddenBits != nullptr);

        auto* saveCs = reinterpret_cast<LPCRITICAL_SECTION>(save + kSaveOffCritSec);
        if (enteringScratch) {
            EnterCriticalSection(saveCs);
            if (Readable(save + kSaveOffLayeredIds, 24U) && Readable(save + kSaveOffLayeredBak, 24U)) {
                // Always back up the player's real layered IDs (from backup if already captured).
                std::memcpy(reinterpret_cast<void*>(save + kSaveOffLayeredBak),
                            backup.layeredIds, 24U);
            }
            // Check whether pouch backup slots are empty (either first entry or cleared by native
            // FUN_14134FEE0(save, 0) which already restored the player's real pouch into save).
            bool pouchBakEmpty = true;
            if (Readable(save + kSaveOffItemPouchBak, 24U * 0x10U)) {
                for (std::size_t i = 0U; i < 24U; ++i) {
                    if (FastRd32(save + kSaveOffItemPouchBak + i * 0x10U + 0x08U) != 0U) {
                        pouchBakEmpty = false;
                        break;
                    }
                }
            }
            if (!prevPouchReplaced || pouchBakEmpty) {
                CopyPouchWorkRange(save + kSaveOffItemPouchBak, save + kSaveOffItemPouch, 24U);
                CopyPouchWorkRange(save + kSaveOffAmmoPouchBak, save + kSaveOffAmmoPouch, 24U);
                CopyPouchWorkRange(save + kSaveOffMaterialPouchBak, save + kSaveOffMaterialPouch, 24U);
            }
            LeaveCriticalSection(saveCs);
        }

        // Populate pouch fields on acEq when custom items include pouch (keeps native restore consistent).
        if (applyItems && (itemFlags & kTasItemsHasPouch) != 0U) {
            const std::uint32_t nItems = (std::min)(optItems->itemCount, kTasMaxPouchItems);
            const std::uint32_t nAmmo  = (std::min)(optItems->ammoCount, kTasMaxPouchAmmo);
            std::uint32_t dstI = 0U;
            for (std::uint32_t i = 0U; i < nItems && dstI < 24U; ++i) {
                if (optItems->items[i].itemId != 0U && optItems->items[i].count != 0U) {
                    acEq.mItemIds[dstI]    = optItems->items[i].itemId;
                    acEq.mItemCounts[dstI] = optItems->items[i].count;
                    ++dstI;
                }
            }
            std::uint32_t dstA = 0U;
            for (std::uint32_t i = 0U; i < nAmmo && dstA < 16U; ++i) {
                if (optItems->ammo[i].itemId != 0U && optItems->ammo[i].count != 0U) {
                    acEq.mAmmoIds[dstA]    = optItems->ammo[i].itemId;
                    acEq.mAmmoCounts[dstA] = optItems->ammo[i].count;
                    ++dstA;
                }
            }
        }

        // Pass previewOnly=1 so FUN_141367150 writes save+0x9DCC8 and sets save+0x2691A0=1
        // without wiping layered IDs or triggering an extra reload.
        const auto applyAcEquip = reinterpret_cast<void(__fastcall*)(std::uintptr_t, CAcEquip*, std::uint8_t)>(
            exeBase + kRvaFnApplyAcEquipSave);
        applyAcEquip(save, &acEq, 1U);

        // If weapon extras exist, write pendant/custom parts/safi awaken;
        // when opts.applyLayered is false, preserve the player's own weapon layered (when same
        // weapon type) and pendant instead of overwriting them with -1 or the tape's cosmetics.
        WeaponExtras appliedMeta = meta;
        if (!opts.applyLayered) {
            appliedMeta.hasLayered  = false;
            appliedMeta.hasPigments = false;
            if (backup.hasPlayerWpCosmetics) {
                if (backup.playerWpType == eq.wpType) {
                    appliedMeta.hasWeaponLayered   = true;
                    appliedMeta.weaponLayeredBase  = backup.playerWpLayeredBase;
                    appliedMeta.weaponLayeredParts = backup.playerWpLayeredParts;
                } else {
                    appliedMeta.hasWeaponLayered = false;
                }
                appliedMeta.hasPendant = true;
                appliedMeta.pendantId  = backup.playerWpPendant;
            } else {
                appliedMeta.hasWeaponLayered = false;
            }
        }
        if (appliedMeta.HasWeaponFields()) {
            WriteWeaponExtrasToWork(save + kSaveOffArenaWeapon, appliedMeta);
        }

        EnterCriticalSection(saveCs);
        if (opts.applyLayered && meta.hasLayered) {
            WriteSaveLayeredIds(save, meta.layered);
        } else if (backup.valid) {
            // Preserve player's own layered armor IDs when opts.applyLayered is false.
            WriteSaveLayeredIds(save, backup.layeredIds);
        }
        if (opts.applyLayered && meta.hasPigments) {
            WriteSavePigments(save, meta.pigments);
        } else if (backup.valid) {
            PigmentData bakPigs{};
            bakPigs.armorEnable    = backup.armorPigmentEnable;
            bakPigs.armorRainbow   = backup.armorPigmentRainbow;
            bakPigs.layeredEnable  = backup.layeredPigmentEnable;
            bakPigs.layeredRainbow = backup.layeredPigmentRainbow;
            std::memcpy(bakPigs.armorRgba, backup.armorPigmentRgba, sizeof(bakPigs.armorRgba));
            std::memcpy(bakPigs.layeredRgba, backup.layeredPigmentRgba, sizeof(bakPigs.layeredRgba));
            WriteSavePigments(save, bakPigs);
        }
        LeaveCriticalSection(saveCs);

        if (opts.applyItems && optHiddenBits && Readable(save + kSaveOffHiddenItemBits, kTasHiddenItemBytes)) {
            EnterCriticalSection(saveCs);
            std::memcpy(reinterpret_cast<void*>(save + kSaveOffHiddenItemBits),
                        optHiddenBits, kTasHiddenItemBytes);
            LeaveCriticalSection(saveCs);
        }

        // Temporarily unlock quest-earned collab gestures (Witcher Igni, FF14 Jump, RE)
        // so fresh/unprogressed saves can execute radial/emote cancels (e.g. Igni sheathe cancel).
        EnterCriticalSection(saveCs);
        UnlockCollabGestureBitsLocked(save, backup);
        LeaveCriticalSection(saveCs);

        if (applyItems) {
            const bool hasCustomPouch = (itemFlags & kTasItemsHasPouch) != 0U;
            ApplyCustomItemsToSave(exeBase, save, *optItems, hasCustomPouch);
        }

        if (opts.reloadVisuals && mainPl != 0U) {
            ReloadMainPlayerVisualsAndSkills(
                exeBase, save, mainPl, acEq.mWpType, appliedMeta.HasWeaponFields(), inQuest, prevActiveMantle,
                static_cast<std::int32_t>(acEq.mMantles[0]), static_cast<std::int32_t>(acEq.mMantles[1]),
                opts.preserveMantleCd, savedMantleCds, hasSavedMantleCds);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool RestoreScratchOverridesOnlyOnGame(std::uintptr_t exeBase, TasScratchBackup& backup) noexcept {
    if (!HasAnyScratchBackup(backup)) return true;
    if (exeBase == 0U) return false;
    __try {
        const std::uintptr_t save = GetActiveSave(exeBase);
        if (!save) {
            return false;
        }
        auto* saveCs = reinterpret_cast<LPCRITICAL_SECTION>(save + kSaveOffCritSec);
        EnterCriticalSection(saveCs);
        if (backup.layeredTouched) {
            WriteSaveLayeredIds(save, backup.layeredIds);
            PigmentData bakPigs{};
            bakPigs.armorEnable    = backup.armorPigmentEnable;
            bakPigs.armorRainbow   = backup.armorPigmentRainbow;
            bakPigs.layeredEnable  = backup.layeredPigmentEnable;
            bakPigs.layeredRainbow = backup.layeredPigmentRainbow;
            std::memcpy(bakPigs.armorRgba, backup.armorPigmentRgba, sizeof(bakPigs.armorRgba));
            std::memcpy(bakPigs.layeredRgba, backup.layeredPigmentRgba, sizeof(bakPigs.layeredRgba));
            WriteSavePigments(save, bakPigs);
        }
        ClearLayeredBackupSlots(save);
        if (backup.radialReplaced) {
            WriteQuestRadialToSave(exeBase, save, backup.radialNames, backup.radialSlots,
                                   backup.radialWheelPad, backup.radialWheelPc);
        }
        if (backup.hiddenItemsTouched && Readable(save + kSaveOffHiddenItemBits, kTasHiddenItemBytes)) {
            std::memcpy(reinterpret_cast<void*>(save + kSaveOffHiddenItemBits),
                        backup.hiddenItemBits, kTasHiddenItemBytes);
        }
        RestoreCollabGestureBitsLocked(save, backup);
        if (backup.foodTouched) {
            const std::uintptr_t pf = RdPtr(exeBase + kRvaPFood);
            if (pf && Readable(pf + kFoodOffStats, sizeof(std::int32_t) * 8U)) {
                std::memcpy(reinterpret_cast<void*>(pf + kFoodOffStats),
                            backup.foodStats, sizeof(std::int32_t) * 8U);
            }
        }
        if (backup.gameOptionsTouched && Readable(save + kSaveOffGameOptions, kTasGameOptionsBytes)) {
            std::memcpy(reinterpret_cast<void*>(save + kSaveOffGameOptions),
                        backup.gameOptions, kTasGameOptionsBytes);
        }
        LeaveCriticalSection(saveCs);
        backup = TasScratchBackup{};
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool RestoreScratchLoadoutOnGame(std::uintptr_t exeBase,
                                 std::uintptr_t mainPl,
                                 TasScratchBackup& backup) noexcept {
    if (exeBase == 0U) return false;
    __try {
        const std::uintptr_t save = GetActiveSave(exeBase);
        if (!save) {
            return false;
        }
        if (Rd8(save + kSaveOffIsArenaEquip) == 0U) {
            if (HasAnyScratchBackup(backup)) {
                return RestoreScratchOverridesOnlyOnGame(exeBase, backup);
            }
            return true;
        }

        const bool restorePouch   = !backup.valid || backup.pouchReplaced;
        const bool restoreBar     = !backup.valid || backup.barReplaced;
        const bool restoreRadial  = backup.valid && backup.radialReplaced;
        const bool restoreLayered = backup.valid && backup.layeredTouched;

        auto* saveCs = reinterpret_cast<LPCRITICAL_SECTION>(save + kSaveOffCritSec);
        if (!restoreBar && Readable(save + kSaveOffHasBarBackup, 1U)) {
            EnterCriticalSection(saveCs);
            *reinterpret_cast<std::uint8_t*>(save + kSaveOffHasBarBackup) = 0U;
            if (Readable(save + kSaveOffItemBarBak, 0x3340U)) {
                std::memset(reinterpret_cast<void*>(save + kSaveOffItemBarBak), 0, 0x3340U);
            }
            LeaveCriticalSection(saveCs);
        }

        const auto restoreArena = reinterpret_cast<void(__fastcall*)(std::uintptr_t, std::uint8_t)>(
            exeBase + kRvaFnRestoreArenaEquip);
        restoreArena(save, 1U);

        EnterCriticalSection(saveCs);
        if (restorePouch) {
            CopyPouchWorkRange(save + kSaveOffItemPouch, save + kSaveOffItemPouchBak, 24U);
            CopyPouchWorkRange(save + kSaveOffAmmoPouch, save + kSaveOffAmmoPouchBak, 24U);
            CopyPouchWorkRange(save + kSaveOffMaterialPouch, save + kSaveOffMaterialPouchBak, 24U);
        }
        ClearPouchWorkRange(save + kSaveOffItemPouchBak, 24U);
        ClearPouchWorkRange(save + kSaveOffAmmoPouchBak, 24U);
        ClearPouchWorkRange(save + kSaveOffMaterialPouchBak, 24U);

        if (restoreLayered) {
            WriteSaveLayeredIds(save, backup.layeredIds);
            PigmentData bakPigs{};
            bakPigs.armorEnable    = backup.armorPigmentEnable;
            bakPigs.armorRainbow   = backup.armorPigmentRainbow;
            bakPigs.layeredEnable  = backup.layeredPigmentEnable;
            bakPigs.layeredRainbow = backup.layeredPigmentRainbow;
            std::memcpy(bakPigs.armorRgba, backup.armorPigmentRgba, sizeof(bakPigs.armorRgba));
            std::memcpy(bakPigs.layeredRgba, backup.layeredPigmentRgba, sizeof(bakPigs.layeredRgba));
            WriteSavePigments(save, bakPigs);
        }
        if (restoreRadial) {
            WriteQuestRadialToSave(exeBase, save, backup.radialNames, backup.radialSlots,
                                   backup.radialWheelPad, backup.radialWheelPc);
        }
        if (backup.valid && backup.hiddenItemsTouched && Readable(save + kSaveOffHiddenItemBits, kTasHiddenItemBytes)) {
            std::memcpy(reinterpret_cast<void*>(save + kSaveOffHiddenItemBits),
                        backup.hiddenItemBits, kTasHiddenItemBytes);
        }
        if (backup.valid) {
            RestoreCollabGestureBitsLocked(save, backup);
        }
        if (backup.foodTouched) {
            const std::uintptr_t pf = RdPtr(exeBase + kRvaPFood);
            if (pf && Readable(pf + kFoodOffStats, sizeof(std::int32_t) * 8U)) {
                std::memcpy(reinterpret_cast<void*>(pf + kFoodOffStats),
                            backup.foodStats, sizeof(std::int32_t) * 8U);
            }
        }
        if (backup.gameOptionsTouched && Readable(save + kSaveOffGameOptions, kTasGameOptionsBytes)) {
            std::memcpy(reinterpret_cast<void*>(save + kSaveOffGameOptions),
                        backup.gameOptions, kTasGameOptionsBytes);
        }
        ClearLayeredBackupSlots(save);
        LeaveCriticalSection(saveCs);

        backup = TasScratchBackup{};

        if (mainPl) {
            const bool inQuest = IsInQuestField(exeBase);
            std::int32_t prevActiveMantle = -1;
            float savedMantleCds[20] = {};
            bool hasSavedMantleCds = false;
            SnapshotMantleCooldowns(exeBase, mainPl, inQuest, prevActiveMantle, savedMantleCds, hasSavedMantleCds);
            const auto saveGetMantle = reinterpret_cast<std::int32_t(__fastcall*)(std::uintptr_t, std::int32_t)>(
                exeBase + kRvaFnSaveGetMantle);
            const std::int32_t newM0 = saveGetMantle(save, 0);
            const std::int32_t newM1 = saveGetMantle(save, 1);
            ReloadMainPlayerVisualsAndSkills(
                exeBase, save, mainPl, 99U, false, inQuest, prevActiveMantle,
                newM0, newM1, true, savedMantleCds, hasSavedMantleCds);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

} // namespace tas
