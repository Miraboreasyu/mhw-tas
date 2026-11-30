#pragma once
// ============================================================================
//  MHW:I 15.23 TAS Dev Tools — Main-Thread Phase Profiler Static Specs
//  Compiled ONLY when `TAS_DEV_TOOLS == 1` (`_DEBUG` or `build.bat --dev`).
// ============================================================================
#include <cstddef>
#include <cstdint>

namespace tas::prof {

constexpr std::uint32_t kRvaMhMainCallUpdTiming  = 0x01AF2B74U;
constexpr std::uint32_t kRvaHook0ReturnAddress   = 0x01AF2B79U;
constexpr std::uint32_t kRvaUnitMovePerLineCall  = 0x0221B3B8U;
constexpr std::uint32_t kRvaUnitMovePerLineRa    = 0x0221B3BBU;
constexpr std::uint32_t kRvaUnitMoveLine         = 0x0221ACE0U;
constexpr std::uint32_t kRvaUnitMoveLineIdxStore = 0x0221AD26U;
constexpr std::uint32_t kRvaUnitMoveLineUsStore  = 0x0221B333U;
constexpr std::uint32_t kMoveLineIdxBelowS2      = 0x78U;

inline bool IsAddrInStackBounds(std::uintptr_t addr,
                                std::size_t    size,
                                std::uintptr_t stackLimit,
                                std::uintptr_t stackBase) noexcept {
    if (size == 0U || stackLimit < 0x10000U || stackBase <= stackLimit) return false;
    if ((addr & 0x7U) != 0U) return false;
    if (addr < stackLimit || addr >= stackBase) return false;
    return (stackBase - addr) >= size;
}

inline bool SafeSubInStackBounds(std::uintptr_t  base,
                                 std::size_t     delta,
                                 std::size_t     size,
                                 std::uintptr_t  stackLimit,
                                 std::uintptr_t  stackBase,
                                 std::uintptr_t& outAddr) noexcept {
    outAddr = 0U;
    if (base < delta) return false;
    const std::uintptr_t candidate = base - delta;
    if (!IsAddrInStackBounds(candidate, size, stackLimit, stackBase)) return false;
    outAddr = candidate;
    return true;
}

constexpr std::uint32_t kMoveLineMax             = 64U;
constexpr std::size_t   kOffUnitMoveLines        = 0x38U;
constexpr std::size_t   kMoveLineStride          = 0xF8U;
constexpr std::size_t   kOffUnitMoveLineCount    = 0x3E38U;
constexpr std::size_t   kOffMoveLineFirstUnit    = 0x48U;
constexpr std::size_t   kOffMoveLineFlags        = 0x60U;
constexpr std::size_t   kOffMoveLineUnitCount    = 0x62U;
constexpr std::size_t   kOffMoveLineMoveUs       = 0x70U;
constexpr std::size_t   kOffMoveLineAfterUs      = 0x74U;
constexpr std::size_t   kOffRenderGameWaitMs     = 0x1F5C8U;

struct SiteEntry {
    std::uint32_t raRva;
    const char*   label;
};

inline constexpr SiteEntry kStSites[] = {
    { 0x01AF2B71U, "sMain::FUN_14225F1D0" },
    { 0x01AF2B79U, "sMain::updateTiming [Hook#0 + TAS logic + limiter]" },
    { 0x01AF2B86U, "sShader.v48" },
    { 0x01AF39D2U, "sMovie::move (+AF880, call rdx)" },
    { 0x01AF39DFU, "sTicketManager.v30" },
    { 0x01AF39ECU, "sDLC.v30" },
    { 0x01AF39F9U, "sMhResource.v48" },
    { 0x01AF3A05U, "sMhCollision pre FUN_1422D1850" },
    { 0x01AF3A12U, "sMhZone.v48" },
    { 0x01AF3A1EU, "sMhInstancing pre FUN_141AEBF30" },
    { 0x01AF3A2BU, "sMhGUI.v50" },
    { 0x01AF3A37U, "sRender::beginFrame" },
    { 0x01AF3A44U, "sTool+AF8C8.v48" },
    { 0x01AF3A51U, "sMhLED.v30" },
    { 0x01AF3A5EU, "sMhArea.v30" },
    { 0x01AF3A6BU, "AFA28.v30" },
    { 0x01AF3A78U, "sField.v30" },
    { 0x01AF3A85U, "sVibration.v30" },
    { 0x01AF3A92U, "sMhKeyboard::move [Hook#3]" },
    { 0x01AF3A9FU, "sMhMouse::move [Hook#6]" },
    { 0x01AF3AACU, "sMhPad::move [Hook#2]" },
    { 0x01AF3AB9U, "sMhInputText.v30" },
    { 0x01AF3AC6U, "sSavedata.v30" },
    { 0x01AF3AD3U, "sUserData.v30" },
    { 0x01AF3AE0U, "sFacility.v30" },
    { 0x01AF3AEDU, "sShader.v30" },
    { 0x01AF3AFAU, "sMhAI.v30" },
    { 0x01AF3B07U, "sTime.v30" },
    { 0x01AF3B14U, "sChat.v30" },
    { 0x01AF3B21U, "sPlayer.v30" },
    { 0x01AF3B2DU, "sMhGUI FUN_141AEAF30" },
    { 0x01AF3B39U, "sNpc FUN_141B28180" },
    { 0x01AF3B45U, "sLightLinker FUN_141AB99C0" },
    { 0x01AF3B52U, "sPlatformUtil.v30" },
    { 0x01AF3B5FU, "sPlatformCtrl.v30" },
    { 0x01AF3B6BU, "global FUN_141327240" },
    { 0x01AF3B78U, "sChunkManager.v30" },
    { 0x01AF3B85U, "sMhResource.v30" },
    { 0x01AF3B92U, "sMhUnit::move (all move lines)" },
    { 0x01AF3B9FU, "AFA40.v30" },
    { 0x01AF3BACU, "sMhCollision::move" },
    { 0x01AF3BBAU, "sUmbra FUN_1426E5520 (jobs)" },
    { 0x01AF3BC7U, "sLightLinker.v30" },
    { 0x01AF3BD3U, "sUmbra FUN_1426E5310" },
    { 0x01AF3BE0U, "sMhGUI.v30" },
    { 0x01AF3BEDU, "sMhUnit.v68" },
    { 0x01AF3BF9U, "parallel-for FUN_1411DA7A0 (obj list v30)" },
    { 0x01AF3C05U, "AF8F8 FUN_141AAF9D0" },
    { 0x01AF3C12U, "sMhUnit.v58" },
    { 0x01AF3C36U, "sEffect+AF8B0.v30" },
    { 0x01AF3C43U, "sPrimitive.v30" },
    { 0x01AF3C50U, "sMhScene.v48" },
    { 0x01AF3C5CU, "sMhUnit FUN_142219840 (late-job list)" },
    { 0x01AF3C69U, "sMhInstancing.v30" },
    { 0x01AF3C75U, "sMhAI FUN_1422D2A40" },
    { 0x01AF3C82U, "sQuest.v30" },
    { 0x01AF3C8FU, "sMhCamera.v30" },
    { 0x01AF3C9CU, "sMhZone.v30" },
    { 0x01AF3CA9U, "sFade.v30" },
    { 0x01AF3CB5U, "CFG guard_check_icall (sMhNetwork)" },
    { 0x01AF3CC1U, "CFG guard_check_icall (sAuthority)" },
    { 0x01AF3CCEU, "sWwise+AFA00.v30" },
    { 0x01AF3CDBU, "sWwiseDriver.v30" },
    { 0x01AF3CE8U, "sMhWwiseManager.v30" },
    { 0x01AF3CF5U, "sWwiseBgmManager.v30" },
    { 0x01AF3D02U, "sWwiseSpacialData.v30" },
    { 0x01AF3D0FU, "sMhNetwork.v30" },
    { 0x01AF3D1CU, "sNetworkAction.v30" },
    { 0x01AF3D29U, "sRemoteProcedure.v30" },
    { 0x01AF3D36U, "sMhSystemGuide.v30" },
    { 0x01AF3D43U, "sEventDemo.v30" },
    { 0x01AF3D4FU, "sLightProbes FUN_1424A1F60" },
    { 0x01AF3D5CU, "sMhScene::move" },
    { 0x01AF3D69U, "sMhInstancing.v50" },
    { 0x01AF3D76U, "sMhSpeedTree.v30" },
    { 0x01AF3D82U, "sMhInstancing FUN_1422E17E0" },
    { 0x01AF3D8FU, "sMhCollision.v48" },
    { 0x01AF3D9CU, "sSteamClan.v30" },
    { 0x01AF3DA9U, "sSteamInventory.v30" },
    { 0x01AF3DB6U, "sImageEvaluator.v30" },
    { 0x01AF3DC3U, "sPhotoScoring.v30" },
    { 0x01AF3DCFU, "sMhScene FUN_14228D0A0" },
    { 0x01AF3DDCU, "sTool+AF8C8.v30" },
    { 0x01AF3DE8U, "sVolumeRenderer FUN_1423897D0" },
    { 0x01AF3DF4U, "sMhUnit sortMoveLine window [Hook#1]" },
    { 0x01AF3E00U, "sMhUnit sortMoveLine rest [Hook#1]" },
    { 0x01AF3E0DU, "sMhRender::move (cDraw record, sCamera::draw)" },
    { 0x01AF3E19U, "sRender::endFrameAndPresent" },
    { 0x01AF3E25U, "sMhRender FUN_140FBA4F0" },
    { 0x01AF3E31U, "global FUN_1422211C0" },
    { 0x01AF3E3DU, "sMhGUI FUN_1422ABE90" },
    { 0x01AF3E4AU, "sMhPhotoManager.v30 + tail (stale slot)" },
};
constexpr std::size_t kStSiteCount = sizeof(kStSites) / sizeof(kStSites[0]);

inline int FindStSite(std::uint32_t raRva) noexcept {
    std::size_t lo = 0U, hi = kStSiteCount;
    while (lo < hi) {
        const std::size_t mid = lo + (hi - lo) / 2U;
        if (kStSites[mid].raRva < raRva) lo = mid + 1U;
        else hi = mid;
    }
    return (lo < kStSiteCount && kStSites[lo].raRva == raRva) ? static_cast<int>(lo) : -1;
}

struct Level2Spec {
    std::uint32_t siteRaRva;
    std::uint32_t mhMainSlot;
    std::uint32_t vftOff;
    std::uint32_t targetRva;
    std::uint32_t frameBytes;
    std::uint8_t  protoLen;
    std::uint8_t  proto[31];
};

inline constexpr Level2Spec kLevel2Specs[] = {
    { 0x01AF3A05U, 0U,       0x00U, 0x022D1850U, 0x028U, 10U, { 0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20 } },
    { 0x01AF3A37U, 0U,       0x00U, 0x02293280U, 0x028U,  6U, { 0x40,0x53,0x48,0x83,0xEC,0x20 } },
    { 0x01AF3AFAU, 0xAF7E8U, 0x30U, 0x01ABEE10U, 0x028U,  6U, { 0x40,0x53,0x48,0x83,0xEC,0x20 } },
    { 0x01AF3B21U, 0xAF8B8U, 0x30U, 0x01B42FD0U, 0x298U, 31U, { 0x48,0x8B,0xC4,0x48,0x89,0x58,0x08,0x48,0x89,0x68,0x10,0x48,0x89,0x70,0x18,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57,0x48,0x81,0xEC,0x70,0x02,0x00,0x00 } },
    { 0x01AF3B85U, 0xAF7B8U, 0x30U, 0x01B17D90U, 0x038U,  6U, { 0x41,0x56,0x48,0x83,0xEC,0x30 } },
    { 0x01AF3B92U, 0xAF8D0U, 0x30U, 0x0221B360U, 0x028U,  6U, { 0x40,0x57,0x48,0x83,0xEC,0x20 } },
    { 0x01AF3BACU, 0xAF8E8U, 0x30U, 0x01AC61E0U, 0x068U, 14U, { 0x48,0x8B,0xC4,0x48,0x89,0x48,0x08,0x55,0x41,0x55,0x48,0x83,0xEC,0x58 } },
    { 0x01AF3BBAU, 0U,       0x00U, 0x026E5520U, 0x068U, 11U, { 0x48,0x8B,0xC4,0x88,0x50,0x10,0x53,0x48,0x83,0xEC,0x60 } },
    { 0x01AF3BD3U, 0U,       0x00U, 0x026E5310U, 0x028U, 16U, { 0x48,0x89,0x5C,0x24,0x18,0x48,0x89,0x6C,0x24,0x20,0x41,0x56,0x48,0x83,0xEC,0x20 } },
    { 0x01AF3BEDU, 0xAF8D0U, 0x68U, 0x0221C1F0U, 0x028U,  6U, { 0x40,0x57,0x48,0x83,0xEC,0x20 } },
    { 0x01AF3BF9U, 0U,       0x00U, 0x011DA7A0U, 0x038U,  4U, { 0x48,0x83,0xEC,0x38 } },
    { 0x01AF3C12U, 0xAF8D0U, 0x58U, 0x0221B650U, 0x028U,  6U, { 0x40,0x57,0x48,0x83,0xEC,0x20 } },
    { 0x01AF3C5CU, 0U,       0x00U, 0x02219840U, 0x038U,  6U, { 0x40,0x57,0x48,0x83,0xEC,0x30 } },
    { 0x01AF3C69U, 0xAF988U, 0x30U, 0x022E1F80U, 0x038U, 20U, { 0x48,0x89,0x5C,0x24,0x08,0x48,0x89,0x6C,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57,0x48,0x83,0xEC,0x30 } },
    { 0x01AF3C75U, 0U,       0x00U, 0x022D2A40U, 0x028U,  6U, { 0x40,0x53,0x48,0x83,0xEC,0x20 } },
    { 0x01AF3C82U, 0xAF918U, 0x30U, 0x0194DFE0U, 0x048U,  4U, { 0x48,0x83,0xEC,0x48 } },
    { 0x01AF3C8FU, 0xAF8D8U, 0x30U, 0x01AC42F0U, 0x148U, 19U, { 0x48,0x8B,0xC4,0x48,0x89,0x58,0x20,0x55,0x48,0x8D,0x68,0xB8,0x48,0x81,0xEC,0x40,0x01,0x00,0x00 } },
    { 0x01AF3CDBU, 0xAFA08U, 0x30U, 0x0248D760U, 0x138U, 13U, { 0x48,0x89,0x5C,0x24,0x20,0x56,0x48,0x81,0xEC,0x30,0x01,0x00,0x00 } },
    { 0x01AF3CE8U, 0xAFA10U, 0x30U, 0x01B20030U, 0x078U,  8U, { 0x40,0x56,0x41,0x55,0x48,0x83,0xEC,0x68 } },
    { 0x01AF3D0FU, 0xAF800U, 0x30U, 0x01B05440U, 0x078U,  6U, { 0x40,0x53,0x48,0x83,0xEC,0x70 } },
    { 0x01AF3D4FU, 0U,       0x00U, 0x024A1F60U, 0x088U,  8U, { 0x40,0x55,0x41,0x54,0x48,0x83,0xEC,0x78 } },
    { 0x01AF3D5CU, 0xAF828U, 0x30U, 0x01B19E10U, 0x038U,  4U, { 0x48,0x83,0xEC,0x38 } },
    { 0x01AF3D69U, 0xAF988U, 0x50U, 0x022E2210U, 0x038U, 10U, { 0x48,0x89,0x5C,0x24,0x20,0x57,0x48,0x83,0xEC,0x30 } },
    { 0x01AF3D76U, 0xAF9F0U, 0x30U, 0x026D9090U, 0x038U, 10U, { 0x48,0x89,0x5C,0x24,0x10,0x57,0x48,0x83,0xEC,0x30 } },
    { 0x01AF3D82U, 0U,       0x00U, 0x022E17E0U, 0x038U, 15U, { 0x48,0x89,0x5C,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57,0x48,0x83,0xEC,0x30 } },
    { 0x01AF3D8FU, 0xAF8E8U, 0x48U, 0x022D18E0U, 0x028U,  6U, { 0x40,0x53,0x48,0x83,0xEC,0x20 } },
    { 0x01AF3DCFU, 0U,       0x00U, 0x0228D0A0U, 0x028U, 10U, { 0x48,0x89,0x5C,0x24,0x08,0x57,0x48,0x83,0xEC,0x20 } },
    { 0x01AF3DE8U, 0U,       0x00U, 0x023897D0U, 0x028U, 10U, { 0x48,0x89,0x74,0x24,0x20,0x57,0x48,0x83,0xEC,0x20 } },
    { 0x01AF3E0DU, 0xAF7B0U, 0x30U, 0x0229A080U, 0x058U, 18U, { 0x48,0x89,0x5C,0x24,0x10,0x48,0x89,0x6C,0x24,0x18,0x56,0x57,0x41,0x56,0x48,0x83,0xEC,0x40 } },
    { 0x01AF3E19U, 0U,       0x00U, 0x022980B0U, 0x048U, 10U, { 0x48,0x89,0x5C,0x24,0x10,0x57,0x48,0x83,0xEC,0x40 } },
};
constexpr std::size_t kLevel2SpecCount = sizeof(kLevel2Specs) / sizeof(kLevel2Specs[0]);

inline std::size_t Level2SlotDelta(const Level2Spec& s) noexcept {
    return static_cast<std::size_t>(s.frameBytes) + 8U;
}

inline int FindLevel2SpecForSite(std::uint32_t siteRaRva) noexcept {
    for (std::size_t i = 0U; i < kLevel2SpecCount; ++i) {
        if (kLevel2Specs[i].siteRaRva == siteRaRva) return static_cast<int>(i);
    }
    return -1;
}

struct Level2Label {
    std::uint32_t raRva;
    const char*   label;
};

inline constexpr Level2Label kLevel2Labels[] = {
    { 0x01B05778U, "sNetwork::move (Steam/socket/QoS)" },
    { 0x01B05914U, "sMhNetwork FUN_141B05DB0" },
    { 0x01B05AC8U, "sMhNetwork FUN_140FB2790" },
    { 0x0221B3BBU, "per-line move 0x14221ACE0" },
    { 0x0221B3D4U, "per-line post vft+0x10" },
    { 0x022980CEU, "timer FUN_142C763E0" },
    { 0x0229813FU, "frame-skip spin: WaitForSingleObject(+0x1C0, 0) poll" },
    { 0x0229814FU, "frame-skip spin: timer" },
    { 0x0229816FU, "WaitForSingleObject(+0x1C0, 0) final" },
    { 0x0229818FU, "WAIT(INFINITE) RenderingThread / sync dispatch" },
    { 0x02298221U, "sPrimitive::endFrame FUN_1424F0580" },
    { 0x022983CDU, "cD3DRender::endFrame" },
    { 0x022983DFU, "cD3DRender::present" },
    { 0x022983F2U, "FUN_142298420 (deferred resource deletes)" },
    { 0x022983FAU, "sRender::finishScreenShot" },
    { 0x0229A353U, "sCamera::draw (all viewports / models / shadows)" },
    { 0x0229A477U, "sMhGUI::draw" },
    { 0x0229A4F0U, "sRender::copyToBackBuffer" },
    { 0x0229A562U, "sPrimitive::postDraw" },
    { 0x0229A581U, "cDraw sort & merge" },
};

inline const char* FindLevel2Label(std::uint32_t raRva) noexcept {
    for (const Level2Label& l : kLevel2Labels) {
        if (l.raRva == raRva) return l.label;
    }
    return nullptr;
}

} // namespace tas::prof
