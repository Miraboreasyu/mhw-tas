// ============================================================================
//  MHW:I 15.23 `rng_tas.dll` — Offline Test: Embedded Base64 Scratch Loadout
//  Verifies Base64 + CRC32 framing, `.mtas` [equip] & [items] round-trip
//  (weapon, bowgun mods, kinsect, augments, armors, charm, mantles, decos,
//  layered/pigments, pouch items, ammo pouch, item/ammo bar order, 4 radial
//  wheel names & 4x8 slots, active pad/pc wheels), corruption rejection, and
//  legacy `.mtas` compatibility.
// ============================================================================
#include "test_common.h"

#include <cstdio>
#include <cstring>
#include <string>

bool Test_EmbeddedBase64EquipAndItemsRoundTrip() {
    std::printf("--- Test 70: Embedded Base64 [equip] & [items] Round-Trip ---\n");

    tas::TasCustomEquip eq{};
    eq.structSize = sizeof(eq);
    eq.flags = tas::kTasEquipHasWeaponLayered | tas::kTasEquipHasPendant |
               tas::kTasEquipHasCustomParts | tas::kTasEquipHasSafiAwaken |
               tas::kTasEquipHasLayered | tas::kTasEquipHasPigments;
    eq.wpType = 12U; // HBG
    eq.wpId   = 123;
    eq.bowgunMods[0] = 0U;
    eq.bowgunMods[1] = 1U;
    eq.bowgunMods[2] = 2U;
    eq.bowgunMods[3] = 0xFFFFFFFFU;
    eq.bowgunMods[4] = 0xFFFFFFFFU;
    eq.kinsectId  = -1;
    eq.kinsectLvl = 0U;
    eq.specialUpgrades[0] = 11U;
    eq.augExtraSlots = 3U;
    eq.attackAug     = 1U;
    eq.affinityAug   = 1U;
    eq.healthAug     = 1U;
    for (int i = 0; i < 5; ++i) {
        eq.armorIds[i]    = 500 + i;
        eq.armorLevels[i] = 10U + static_cast<std::uint32_t>(i);
    }
    eq.charmId = 88;
    eq.mantleIds[0] = 0;
    eq.mantleIds[1] = 17;
    eq.mantleUpgraded[0] = 1;
    eq.mantleUpgraded[1] = 1;
    eq.weaponDecos[0] = 748;
    eq.armorDecos[0][0] = 749;
    eq.armorDecos[5][1] = 750;
    eq.mantleDecos[1][0] = 751;
    eq.weaponLayeredBase  = 15;
    eq.weaponLayeredParts = 3;
    eq.pendantId = 42;
    eq.customParts[0] = 4U;
    eq.safiAwaken[0] = 0x0123U;
    for (int i = 0; i < 6; ++i) {
        eq.layeredIds[i]        = 100 + i;
        eq.armorPigmentRgba[i]  = 0xFF001122U + static_cast<std::uint32_t>(i);
        eq.layeredPigmentRgba[i]= 0xAA334455U + static_cast<std::uint32_t>(i);
    }
    eq.armorPigmentEnable    = 0x3FU;
    eq.layeredPigmentRainbow = 0x05U;

    tas::TasCustomItems it{};
    it.structSize = sizeof(it);
    it.flags = tas::kTasItemsHasPouch | tas::kTasItemsHasItemBar |
               tas::kTasItemsHasAmmoBar | tas::kTasItemsHasRadial |
               tas::kTasItemsHasActiveWheels;
    it.itemCount = 2U;
    it.items[0] = {1U, 10U};
    it.items[1] = {2U, 10U};
    it.ammoCount = 2U;
    it.ammo[0] = {120U, 60U};
    it.ammo[1] = {121U, 80U};
    it.itemBarOrder[0] = 1U;
    it.itemBarOrder[1] = 0x357U;
    it.ammoBarOrder[0] = 120U;
    it.ammoBarOrder[1] = 121U;
    std::snprintf(it.radialNames[0], sizeof(it.radialNames[0]), "TAS Main");
    std::snprintf(it.radialNames[2], sizeof(it.radialNames[2]), "Craft");
    it.radialSlots[0][0] = {1U, 1U, 0U, 0U, {0U, 0U}, 0U};
    it.radialSlots[2][7] = {5U, 42U, 0U, 0U, {0U, 0U}, 1U};
    it.activePadWheel = 2U;
    it.activePcWheel  = 1U;

    // 1. Direct Base64 round-trip
    const std::string eqB64 = tas::EncodeCustomEquipBase64(eq);
    const std::string itB64 = tas::EncodeCustomItemsBase64(it);
    EXPECT(!eqB64.empty() && !itB64.empty(), "Base64 encode returned empty");

    tas::TasCustomEquip eqDec{};
    tas::TasCustomItems itDec{};
    std::string err;
    EXPECT(tas::DecodeCustomEquipBase64(eqB64, eqDec, &err), "Equip Base64 decode failed: %s", err.c_str());
    EXPECT(tas::DecodeCustomItemsBase64(itB64, itDec, &err), "Items Base64 decode failed: %s", err.c_str());
    EXPECT(std::memcmp(&eq, &eqDec, sizeof(eq)) == 0, "Equip Base64 round-trip mismatch");
    EXPECT(std::memcmp(&it, &itDec, sizeof(it)) == 0, "Items Base64 round-trip mismatch");

    // 2. Corruption / wrong-magic rejection
    EXPECT(!tas::DecodeCustomEquipBase64(itB64, eqDec, &err), "Equip decoder must reject items magic");
    EXPECT(!tas::DecodeCustomItemsBase64(eqB64, itDec, &err), "Items decoder must reject equip magic");
    std::string badB64 = eqB64;
    badB64[badB64.size() / 2U] = (badB64[badB64.size() / 2U] == 'A') ? 'B' : 'A';
    EXPECT(!tas::DecodeCustomEquipBase64(badB64, eqDec, &err), "Equip decoder must reject corrupted CRC32");

    // 3. Full `.mtas` serialize & parse round-trip
    tas::PagedFrameBuffer frames;
    tas::TasFrame f{};
    EXPECT(frames.pushBack(f), "pushBack frame failed");

    tas::TasTapeMeta meta{};
    meta.questId = 66845U;
    meta.hasEmbeddedEquip = true;
    meta.embeddedEquip    = eq;
    meta.hasEmbeddedItems = true;
    meta.embeddedItems    = it;
    meta.hasHiddenItemBits = true;
    meta.hiddenItemBits[0] = 0xA5U;
    meta.hiddenItemBits[tas::kTasHiddenItemBytes - 1U] = 0x5AU;
    meta.hasEmbeddedFood = true;
    const std::int32_t expectedFood[8] = {5, 2, 3, 0, 0, 32, 39, 43};
    std::memcpy(meta.embeddedFood, expectedFood, sizeof(expectedFood));
    meta.hasEmbeddedOptions = true;
    for (std::size_t i = 0U; i < tas::kTasGameOptionsBytes; ++i) {
        meta.embeddedOptions[i] = static_cast<std::uint8_t>((i * 7U + 3U) & 0xFFU);
    }
    meta.embeddedOptions[0x09U] = 1U; // Dash Controls (0x1403E1)
    meta.embeddedOptions[0x37U] = 2U; // Camera Distance (0x14040F)

    std::string text;
    std::vector<tas::TasTapeMarker> markers;
    EXPECT(tas::SerializeTapeMtas(frames, meta, markers, text, &err), "SerializeTapeMtas failed: %s", err.c_str());
    EXPECT(text.find("[equip]") != std::string::npos, "Serialized .mtas missing [equip]");
    EXPECT(text.find("[items]") != std::string::npos, "Serialized .mtas missing [items]");
    EXPECT(text.find("[item_hide]") != std::string::npos, "Serialized .mtas missing [item_hide]");
    EXPECT(text.find("[food]") != std::string::npos, "Serialized .mtas missing [food]");
    EXPECT(text.find("[options]") != std::string::npos, "Serialized .mtas missing [options]");

    tas::PagedFrameBuffer outFrames;
    tas::TasTapeMeta outMeta{};
    std::vector<tas::TasTapeMarker> outMarkers;
    EXPECT(tas::ParseTapeMtas(text, outFrames, outMeta, outMarkers, &err), "ParseTapeMtas failed: %s", err.c_str());
    EXPECT(outMeta.hasEmbeddedEquip, "Parsed meta missing hasEmbeddedEquip");
    EXPECT(outMeta.hasEmbeddedItems, "Parsed meta missing hasEmbeddedItems");
    EXPECT(outMeta.hasHiddenItemBits, "Parsed meta missing hasHiddenItemBits");
    EXPECT(outMeta.hasEmbeddedFood, "Parsed meta missing hasEmbeddedFood");
    EXPECT(outMeta.hasEmbeddedOptions, "Parsed meta missing hasEmbeddedOptions");
    EXPECT(std::memcmp(&eq, &outMeta.embeddedEquip, sizeof(eq)) == 0, "Parsed [equip] payload mismatch");
    EXPECT(std::memcmp(&it, &outMeta.embeddedItems, sizeof(it)) == 0, "Parsed [items] payload mismatch");
    EXPECT(std::memcmp(meta.hiddenItemBits, outMeta.hiddenItemBits, tas::kTasHiddenItemBytes) == 0,
           "Parsed [item_hide] payload mismatch");
    EXPECT(std::memcmp(meta.embeddedFood, outMeta.embeddedFood, sizeof(expectedFood)) == 0,
           "Parsed [food] payload mismatch");
    EXPECT(std::memcmp(meta.embeddedOptions, outMeta.embeddedOptions, tas::kTasGameOptionsBytes) == 0,
           "Parsed [options] payload mismatch");

    // 3b. [options] Base64 CRC32 rejection & selective determinism mask check
    const std::string optB64 = tas::EncodeGameOptionsBase64(meta.embeddedOptions);
    std::uint8_t optDec[tas::kTasGameOptionsBytes] = {};
    EXPECT(tas::DecodeGameOptionsBase64(optB64, optDec, &err), "Options Base64 decode failed");
    EXPECT(std::memcmp(meta.embeddedOptions, optDec, tas::kTasGameOptionsBytes) == 0, "Options decode mismatch");
    std::string badOptB64 = optB64;
    badOptB64[badOptB64.size() / 2U] = (badOptB64[badOptB64.size() / 2U] == 'A') ? 'B' : 'A';
    EXPECT(!tas::DecodeGameOptionsBase64(badOptB64, optDec, &err), "Options decoder must reject corrupted CRC32");
    EXPECT(!tas::DecodeGameOptionsBase64(eqB64, optDec, &err), "Options decoder must reject wrong magic");

    std::uint8_t playerOpts[tas::kTasGameOptionsBytes];
    std::uint8_t tapeOpts[tas::kTasGameOptionsBytes];
    std::memset(playerOpts, 0x11, sizeof(playerOpts));
    std::memset(tapeOpts, 0x77, sizeof(tapeOpts));
    tas::ApplyGameOptionsMasked(playerOpts, tapeOpts);
    // Determinism-critical gameplay/camera/control options MUST be synced:
    EXPECT(playerOpts[0x02U] == 0x77U, "Pad layout (0x1403DA) must be synced");
    EXPECT(playerOpts[0x09U] == 0x77U, "Dash Controls (0x1403E1) must be synced");
    EXPECT(playerOpts[0x18U] == 0x77U, "Auto-Sheathe (0x1403F0) must be synced");
    EXPECT(playerOpts[0x19U] == 0x77U, "Directional Control (0x1403F1) must be synced");
    EXPECT(playerOpts[0x1FU] == 0x77U, "R1/R2 Swap (0x1403F7) must be synced");
    EXPECT(playerOpts[0x36U] == 0x77U, "PC Shortcut Bar Type (0x14040E) must be synced");
    EXPECT(playerOpts[0x37U] == 0x77U, "Camera Distance (0x14040F) must be synced");
    EXPECT(playerOpts[0x58U] == 0x77U && playerOpts[0x59U] == 0x77U, "Slinger Aim Type (0x140430/31) must be synced");
    // Cosmetic / HUD / vibration options MUST be preserved untouched:
    EXPECT(playerOpts[0x0AU] == 0x11U && playerOpts[0x0BU] == 0x11U, "HUD visibility (0x1403E2/E3) must not be touched");
    EXPECT(playerOpts[0x0DU] == 0x11U, "Controller vibration (0x1403E5) must not be touched");
    EXPECT(playerOpts[0x1EU] == 0x11U, "Damage numbers (0x1403F6) must not be touched");
    EXPECT(playerOpts[0x44U] == 0x11U && playerOpts[0x4CU] == 0x11U, "HUD toggles (0x14041C..24) must not be touched");
    EXPECT(playerOpts[0x4DU] == 0x11U, "Button icon prompts (0x140425) must not be touched");

    // 4. Legacy `.mtas` without [equip]/[items] stays clean
    tas::TasTapeMeta legacyMeta{};
    legacyMeta.questId = 66845U;
    std::string legacyText;
    EXPECT(tas::SerializeTapeMtas(frames, legacyMeta, markers, legacyText, &err), "Legacy serialize failed");
    EXPECT(legacyText.find("[equip]") == std::string::npos && legacyText.find("[items]") == std::string::npos,
           "Legacy tape must not emit empty [equip]/[items]");
    tas::TasTapeMeta legacyOut{};
    EXPECT(tas::ParseTapeMtas(legacyText, outFrames, legacyOut, outMarkers, &err), "Legacy parse failed");
    EXPECT(!legacyOut.hasEmbeddedEquip && !legacyOut.hasEmbeddedItems, "Legacy tape must have no embedded loadout");

    // 5. Default options preserve player layered armor and enable items/radial
    tas::TasScratchApplyOptions defaultOpts{};
    EXPECT(!defaultOpts.applyLayered, "Default applyLayered must be false to preserve player layered armor");
    EXPECT(defaultOpts.applyItems, "Default applyItems must be true so pouch/bar/radial are applied");

    // 6. Canonical Base64 padding & size-cap rejection
    {
        // For `optB64`, if padded with '=' or '==', flip the unused low padding bits to non-zero.
        std::string nonCanon1 = "AB=="; // v1=1 (0b000001 -> low 4 bits non-zero)
        EXPECT(!tas::DecodeGameOptionsBase64(nonCanon1, optDec, &err),
               "Base64 decoder must reject non-zero == padding bits");
        std::string nonCanon2 = "AAB="; // v2=1 (0b000001 -> low 2 bits non-zero)
        EXPECT(!tas::DecodeGameOptionsBase64(nonCanon2, optDec, &err),
               "Base64 decoder must reject non-zero = padding bits");
        std::string hugeB64(1024U * 1024U + 4U, 'A');
        EXPECT(!tas::DecodeGameOptionsBase64(hugeB64, optDec, &err),
               "Base64 decoder must reject oversized (>1 MiB) input");
    }

    // 7. Failed restore MUST retain backup state for retry across all touched categories
    {
        tas::TasScratchBackup bak{};
        EXPECT(!tas::HasAnyScratchBackup(bak), "Empty backup must report HasAnyScratchBackup == false");

        // Early-only food/options backup (valid == false, e.g., before arena equip flag is set)
        bak.foodTouched = true;
        bak.foodStats[0] = 5;
        bak.gameOptionsTouched = true;
        bak.gameOptions[0x37U] = 2U;
        EXPECT(tas::HasAnyScratchBackup(bak), "Early food/options backup must report HasAnyScratchBackup == true");
        EXPECT(!tas::RestoreScratchOverridesOnlyOnGame(0U, bak),
               "RestoreScratchOverridesOnlyOnGame(0) must return false");
        EXPECT(bak.foodTouched && bak.foodStats[0] == 5 &&
               bak.gameOptionsTouched && bak.gameOptions[0x37U] == 2U,
               "Failed RestoreScratchOverridesOnlyOnGame must retain backup for retry");

        bak.valid = true;
        bak.layeredTouched = true;
        bak.layeredIds[0] = 77;
        bak.hiddenItemsTouched = true;
        bak.hiddenItemBits[0] = 0xAAU;
        EXPECT(!tas::RestoreScratchLoadoutOnGame(0U, 0U, bak),
               "RestoreScratchLoadoutOnGame(0) must return false");
        EXPECT(bak.valid && bak.layeredTouched && bak.layeredIds[0] == 77 &&
               bak.hiddenItemsTouched && bak.hiddenItemBits[0] == 0xAAU &&
               bak.foodTouched && bak.gameOptionsTouched,
               "Failed RestoreScratchLoadoutOnGame must retain backup for retry");
    }

    std::printf("[PASS] Embedded Base64 [equip] & [items] round-trip & safety checks passed!\n");
    return true;
}
