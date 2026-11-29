#pragma once
// ============================================================================
//  MHW:I 15.23 TAS Core — Opt-in Main-Thread Phase Profiler (`$rng tas prof`)
//  Pure C++17, zero-<windows.h>, offline-testable aggregation + report logic.
//  The engine passes in raw QPC timestamps / sampled return addresses; this
//  header never touches game memory, never mutates game state and never
//  installs hooks.
//
//  Three independent measurement channels (all read-only):
//   [A] EXACT phase timing from QPC stamps taken inside EXISTING hooks only:
//       Hook #0 sMain::updateTiming (frame boundary + orig scope),
//       Hook #3 sMhKeyboard::move (input begin), Hook #6/#2 mouse/pad (input end),
//       Hook #1 sUnit::sortMoveLine window (end of sim, right before
//       sMhRender::move), Hook #4/#5/#7 accumulators, Hook #8
//       sRender::dispatchRenderWorkers (RenderingThread busy time).
//   [B] GAME-MEASURED per-move-line cost: 0x14221ACE0 (sUnit per-line move)
//       stores QPC-µs of each line's executeJob/cUnit::genericMove pass into
//       `sMhUnit + 0x38 + i*0xF8 + 0x70` (u32 µs, 0x14221B333) every frame.
//   [C] HOOK-LESS statistical sampler: an aux thread reads the callee-return
//       slot of `sMhMain::move` (address captured once per frame in Hook #0 via
//       _AddressOfReturnAddress(), validated against RA 0x141AF2B79) to tell
//       which top-level ST call site is running, plus a statically verified
//       level-2 slot (callee frame size) for selected heavy callees and the
//       move-line index slot of 0x14221ACE0 ([rbp] = S2 - 0x78).
// ============================================================================
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace tas {
namespace prof {

// ---------------------------------------------------------------------------
//  Verified 15.23 constants (byte-checked against text_1523.bin in tests)
// ---------------------------------------------------------------------------
constexpr std::uint32_t kRvaMhMainMove           = 0x01AF2B60U; // sMhMain::move: 40 53 48 81 EC 80 00 00 00
constexpr std::uint32_t kRvaMhMainCallUpdTiming  = 0x01AF2B74U; // E8 -> sMain::updateTiming (Hook #0)
constexpr std::uint32_t kRvaHook0ReturnAddress   = 0x01AF2B79U; // RA pushed by the call above
constexpr std::uint32_t kRvaUnitMovePerLineCall  = 0x0221B3B8U; // FF 50 48: call [rax+0x48] (per-line, ebx=idx)
constexpr std::uint32_t kRvaUnitMovePerLineRa    = 0x0221B3BBU; // RA inside sUnit::move 0x14221B360
constexpr std::uint32_t kRvaUnitMoveLine         = 0x0221ACE0U; // sUnit per-line move (vft+0x48 thunk 0x141B1D330)
constexpr std::uint32_t kRvaUnitMoveLineThunk    = 0x01B1D330U; // E9 -> 0x14221ACE0
constexpr std::uint32_t kRvaUnitMoveLineIdxStore = 0x0221AD26U; // 48 89 45 00: mov [rbp], rax (line index)
constexpr std::uint32_t kRvaUnitMoveLineUsStore  = 0x0221B333U; // 89 84 3E A8 00 00 00: mov [rsi+rdi+0xA8], eax
constexpr std::uint32_t kMoveLineIdxBelowS2      = 0x78U;       // [rbp] = (entry RSP) - 7*8 - 0x70 + 0x30

// Overflow-safe committed stack bounds guard: requires [addr, addr + size) strictly
// inside [stackLimit, stackBase) (never touching the PAGE_GUARD page below stackLimit)
// and 8-byte aligned for QWORD slot reads.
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
constexpr std::size_t   kOffUnitMoveLines        = 0x38U;   // sMhUnit + 0x38 + i*0xF8
constexpr std::size_t   kMoveLineStride          = 0xF8U;
constexpr std::size_t   kOffUnitMoveLineCount    = 0x3E38U; // u32 (0x14221B39F)
constexpr std::size_t   kOffMoveLineFirstUnit    = 0x48U;   // cUnit* head (0x14221AD45)
constexpr std::size_t   kOffMoveLineFlags        = 0x60U;   // u32, bit3 = line disabled (0x14221AD3D)
constexpr std::size_t   kOffMoveLineUnitCount    = 0x62U;   // u16 (0x14221B1F3 / sortMoveLine 0x14221BF86)
constexpr std::size_t   kOffMoveLineMoveUs       = 0x70U;   // u32 µs, written 0x14221B333
constexpr std::size_t   kOffMoveLineAfterUs      = 0x74U;   // u32 µs, written 0x14221B627 (sMhUnit.v50 / moveAfter)
constexpr std::size_t   kOffRenderGameWaitMs     = 0x1F5C8U; // float, written 0x14229CD00 after WaitForSingleObject(+0x1C0)

// ---------------------------------------------------------------------------
//  [C] Level-1: every call site of the ST branch of sMhMain::move (+3 pre-branch)
//  raRva = return address RVA (instruction after the call)
// ---------------------------------------------------------------------------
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
    { 0x01AF3A44U, "sTool?AF8C8.v48" },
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
    { 0x01AF3C36U, "sEffect?AF8B0.v30" },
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
    { 0x01AF3CCEU, "sWwise?AFA00.v30" },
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
    { 0x01AF3DDCU, "sTool?AF8C8.v30" },
    { 0x01AF3DE8U, "sVolumeRenderer FUN_1423897D0" },
    { 0x01AF3DF4U, "sMhUnit sortMoveLine window [Hook#1]" },
    { 0x01AF3E00U, "sMhUnit sortMoveLine rest [Hook#1]" },
    { 0x01AF3E0DU, "sMhRender::move (cDraw record, sCamera::draw)" },
    { 0x01AF3E19U, "sRender::endFrameAndPresent" },
    { 0x01AF3E25U, "sMhRender FUN_140FBA4F0" },
    { 0x01AF3E31U, "global FUN_1422211C0" },
    { 0x01AF3E3DU, "sMhGUI FUN_1422ABE90" },
    { 0x01AF3E4AU, "sMhPhotoManager.v30 + tail jmp 0x14221C280 + outer loop (stale slot)" },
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

// ---------------------------------------------------------------------------
//  [C] Level-2: callees whose stack frame is static (no alloca), so the
//  callee's own callee-return slot is S2 = S1 - (frameBytes + 8).
//  Validated LIVE at runtime (vtable target + prologue bytes) before use.
// ---------------------------------------------------------------------------
struct Level2Spec {
    std::uint32_t siteRaRva;   // level-1 site (kStSites)
    std::uint32_t mhMainSlot;  // 0 = direct E8 call; else sMhMain + slot -> object (vcall)
    std::uint32_t vftOff;      // vcall vtable offset
    std::uint32_t targetRva;   // function body after following E9 thunks
    std::uint32_t frameBytes;  // pushes*8 + sub rsp
    std::uint8_t  protoLen;
    std::uint8_t  proto[31];   // exact prologue bytes (push/mov-save/sub rsp)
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
    { 0x0221B3BBU, "per-line move 0x14221ACE0 (invokeSetup/remove/executeJob/genericMove)" },
    { 0x0221B3D4U, "per-line post vft+0x10" },
    { 0x022980CEU, "timer FUN_142C763E0" },
    { 0x0229813FU, "frame-skip spin: WaitForSingleObject(+0x1C0, 0) poll" },
    { 0x0229814FU, "frame-skip spin: timer" },
    { 0x0229816FU, "WaitForSingleObject(+0x1C0, 0) final" },
    { 0x0229818FU, "FUN_14229CBF0: WAIT(INFINITE) RenderingThread / sync dispatch" },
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

// ---------------------------------------------------------------------------
//  [A] Exact phases
// ---------------------------------------------------------------------------
enum ExactPhase : std::uint32_t {
    kPhTasPre        = 0U, // Hook#0 entry -> orig(updateTiming) begin
    kPhUpdateTiming  = 1U, // orig sMain::updateTiming (limiter / turbo pacing)
    kPhTasPost       = 2U, // orig end -> Hook#0 exit
    kPhFrameHead     = 3U, // Hook#0 exit -> sMhKeyboard::move entry (incl. sRender::beginFrame)
    kPhInput         = 4U, // keyboard entry -> mouse/pad exit
    kPhSim           = 5U, // pad exit -> first sortMoveLine entry (units, collision, AI, scene, ...)
    kPhSortWindow    = 6U, // sortMoveLine round-robin window (QPC qsort suppressed during TAS)
    kPhRenderTail    = 7U, // last sortMoveLine exit -> next Hook#0 entry (sMhRender::move, endFrameAndPresent, tail)
    kExactPhaseCount = 8U
};

inline const char* ExactPhaseName(std::uint32_t ph) noexcept {
    static constexpr const char* kNames[kExactPhaseCount] = {
        "tas_pre", "updateTiming", "tas_post", "frame_head", "input", "sim", "sort_window", "render_tail"
    };
    return (ph < kExactPhaseCount) ? kNames[ph] : "?";
}

inline const char* ExactPhaseDesc(std::uint32_t ph) noexcept {
    static constexpr const char* kDesc[kExactPhaseCount] = {
        "Hook#0 TAS logic before orig updateTiming",
        "orig sMain::updateTiming (frame limiter/pacing)",
        "Hook#0 TAS logic after orig",
        "Hook#0 exit -> keyboard: sMovie..sMhGUI.v50, sRender::beginFrame, LED/area/field/vibration",
        "sMhKeyboard/sMhMouse/sMhPad::move (TAS input injection)",
        "pad exit -> sortMoveLine: InputText..sPlayer, sMhUnit::move, collision, umbra, GUI, scene, AI, camera, wwise, net",
        "sMhUnit sortMoveLine window (Hook#1)",
        "sMhRender::move (cDraw record) + endFrameAndPresent (+render wait/present) + post + tail + outer loop",
    };
    return (ph < kExactPhaseCount) ? kDesc[ph] : "?";
}

struct FrameMarks {
    std::uint64_t h0Enter        = 0ULL;
    std::uint64_t origBegin      = 0ULL;
    std::uint64_t origEnd        = 0ULL;
    std::uint64_t h0Exit         = 0ULL;
    std::uint64_t kbEnter        = 0ULL;
    std::uint64_t inputExit      = 0ULL; // last of mouse/pad exit
    std::uint64_t sortFirstEnter = 0ULL;
    std::uint64_t sortLastExit   = 0ULL;
};

constexpr std::uint32_t kComputeInvalid = 0xFFFFFFFFU;

// Converts one frame's marks + the NEXT frame's Hook#0 entry into 8 phase
// durations (ticks). Missing / stale / out-of-order intermediate marks are
// back-filled with the following valid point, so their time is absorbed by
// the preceding phase (reported via the returned bit mask: bit i => point i
// [1..7] missing). Sum of out[] == nextH0Enter - h0Enter always.
inline std::uint32_t ComputeExactPhases(const FrameMarks& m,
                                        std::uint64_t nextH0Enter,
                                        std::uint64_t out[kExactPhaseCount]) noexcept {
    for (std::uint32_t i = 0U; i < kExactPhaseCount; ++i) out[i] = 0ULL;
    if (m.h0Enter == 0ULL || nextH0Enter <= m.h0Enter) return kComputeInvalid;
    std::uint64_t p[kExactPhaseCount + 1U] = {
        m.h0Enter, m.origBegin, m.origEnd, m.h0Exit, m.kbEnter, m.inputExit, m.sortFirstEnter, m.sortLastExit,
        nextH0Enter
    };
    std::uint32_t missing = 0U;
    for (std::uint32_t i = kExactPhaseCount - 1U; i >= 1U; --i) {
        if (p[i] == 0ULL || p[i] < p[0] || p[i] > p[i + 1U]) {
            p[i] = p[i + 1U];
            missing |= (1U << i);
        }
    }
    for (std::uint32_t i = 0U; i < kExactPhaseCount; ++i) out[i] = p[i + 1U] - p[i];
    return missing;
}

struct FrameExtras {
    std::uint64_t plCmdTicks          = 0ULL;
    std::uint64_t camMoveTicks        = 0ULL;
    std::uint64_t contactsTicks       = 0ULL;
    std::uint32_t contactsCalls       = 0U;
    std::uint32_t sortCalls           = 0U;
    std::uint64_t dispatchMainTicks   = 0ULL; // Hook#8 on the main thread (sync dispatch)
    std::uint64_t dispatchRenderTicks = 0ULL; // Hook#8 on RenderingThread
    std::uint32_t dispatchMainCalls   = 0U;
    std::uint32_t dispatchRenderCalls = 0U;
    bool          activeSim           = false;
    bool          turbo               = false;
    bool          renderBusyAtStart   = false; // sMhRender+0x90 at Hook#0 entry
    bool          renderInfoValid     = false;
    float         gameRenderWaitMs    = 0.0f;  // sMhRender+0x1F5C8
    std::uint32_t lineCount           = 0U;
    std::uint64_t lineValidMask       = 0ULL;
    std::uint32_t lineUs[kMoveLineMax]{};
    std::uint32_t lineAfterUs[kMoveLineMax]{};
    std::uint16_t lineUnits[kMoveLineMax]{};
};

class FrameAggregator {
public:
    static constexpr std::uint32_t kRing = 256U;

    void Reset(std::uint64_t qpcFreq, std::uint64_t nowQpc) noexcept {
        *this = FrameAggregator{};
        qpcFreq_  = (qpcFreq != 0ULL) ? qpcFreq : 1ULL;
        startQpc_ = nowQpc;
        lastQpc_  = nowQpc;
    }

    void AddFrame(const std::uint64_t ph[kExactPhaseCount],
                  std::uint32_t missingMask,
                  const FrameExtras& ex,
                  std::uint64_t frameEndQpc) noexcept {
        if (missingMask == kComputeInvalid) {
            ++invalidFrames_;
            return;
        }
        std::uint64_t total = 0ULL;
        for (std::uint32_t i = 0U; i < kExactPhaseCount; ++i) {
            phaseTicks_[i] += ph[i];
            if (ex.activeSim) phaseTicksActive_[i] += ph[i];
            total += ph[i];
            if ((missingMask >> i) & 1U) ++missingCounts_[i];
        }
        ++frames_;
        frameTicks_ += total;
        if (ex.activeSim) {
            ++activeFrames_;
            frameTicksActive_ += total;
        }
        if (ex.turbo) ++turboFrames_;
        if (frames_ == 1ULL || total < frameTicksMin_) frameTicksMin_ = total;
        if (total > frameTicksMax_) frameTicksMax_ = total;
        if (frameEndQpc > lastQpc_) lastQpc_ = frameEndQpc;

        plCmdTicks_          += ex.plCmdTicks;
        camMoveTicks_        += ex.camMoveTicks;
        contactsTicks_       += ex.contactsTicks;
        contactsCalls_       += ex.contactsCalls;
        sortCalls_           += ex.sortCalls;
        dispatchMainTicks_   += ex.dispatchMainTicks;
        dispatchRenderTicks_ += ex.dispatchRenderTicks;
        dispatchMainCalls_   += ex.dispatchMainCalls;
        dispatchRenderCalls_ += ex.dispatchRenderCalls;
        if (ex.renderInfoValid) {
            ++renderInfoFrames_;
            if (ex.renderBusyAtStart) ++renderBusyStartFrames_;
            if (ex.gameRenderWaitMs > 0.0f && ex.gameRenderWaitMs < 10000.0f) {
                gameRenderWaitMsSum_ += static_cast<double>(ex.gameRenderWaitMs);
                ++gameRenderWaitFrames_;
            }
        }
        if (ex.activeSim && ex.lineCount > 0U) {
            ++lineFrames_;
            const std::uint32_t n = (ex.lineCount < kMoveLineMax) ? ex.lineCount : kMoveLineMax;
            if (n > maxLineCount_) maxLineCount_ = n;
            for (std::uint32_t i = 0U; i < n; ++i) {
                if (((ex.lineValidMask >> i) & 1ULL) == 0ULL) continue;
                lineUsSum_[i]      += ex.lineUs[i];
                lineAfterUsSum_[i] += ex.lineAfterUs[i];
                lineUnitsSum_[i]   += ex.lineUnits[i];
                ++lineValidFrames_[i];
                if (ex.lineUs[i] > lineUsMax_[i]) lineUsMax_[i] = ex.lineUs[i];
                if (ex.lineAfterUs[i] > lineAfterUsMax_[i]) lineAfterUsMax_[i] = ex.lineAfterUs[i];
            }
        }

        RingEntry& r = ring_[ringPos_];
        r.frameUs = TicksToUs32(total);
        for (std::uint32_t i = 0U; i < kExactPhaseCount; ++i) r.phaseUs[i] = TicksToUs32(ph[i]);
        r.active = ex.activeSim;
        ringPos_ = (ringPos_ + 1U) % kRing;
        if (ringFill_ < kRing) ++ringFill_;
    }

    // ---- accessors ----
    std::uint64_t QpcFreq()              const noexcept { return qpcFreq_; }
    std::uint64_t Frames()               const noexcept { return frames_; }
    std::uint64_t ActiveFrames()         const noexcept { return activeFrames_; }
    std::uint64_t TurboFrames()          const noexcept { return turboFrames_; }
    std::uint64_t InvalidFrames()        const noexcept { return invalidFrames_; }
    std::uint64_t PhaseTicks(std::uint32_t i)       const noexcept { return (i < kExactPhaseCount) ? phaseTicks_[i] : 0ULL; }
    std::uint64_t PhaseTicksActive(std::uint32_t i) const noexcept { return (i < kExactPhaseCount) ? phaseTicksActive_[i] : 0ULL; }
    std::uint64_t MissingCount(std::uint32_t i)     const noexcept { return (i < kExactPhaseCount) ? missingCounts_[i] : 0ULL; }
    std::uint64_t FrameTicks()           const noexcept { return frameTicks_; }
    std::uint64_t FrameTicksActive()     const noexcept { return frameTicksActive_; }
    std::uint64_t FrameTicksMin()        const noexcept { return frameTicksMin_; }
    std::uint64_t FrameTicksMax()        const noexcept { return frameTicksMax_; }
    std::uint64_t WallTicks()            const noexcept { return (lastQpc_ > startQpc_) ? (lastQpc_ - startQpc_) : 0ULL; }
    std::uint64_t PlCmdTicks()           const noexcept { return plCmdTicks_; }
    std::uint64_t CamMoveTicks()         const noexcept { return camMoveTicks_; }
    std::uint64_t ContactsTicks()        const noexcept { return contactsTicks_; }
    std::uint64_t ContactsCalls()        const noexcept { return contactsCalls_; }
    std::uint64_t SortCalls()            const noexcept { return sortCalls_; }
    std::uint64_t DispatchMainTicks()    const noexcept { return dispatchMainTicks_; }
    std::uint64_t DispatchRenderTicks()  const noexcept { return dispatchRenderTicks_; }
    std::uint64_t DispatchMainCalls()    const noexcept { return dispatchMainCalls_; }
    std::uint64_t DispatchRenderCalls()  const noexcept { return dispatchRenderCalls_; }
    std::uint64_t RenderInfoFrames()     const noexcept { return renderInfoFrames_; }
    std::uint64_t RenderBusyStartFrames() const noexcept { return renderBusyStartFrames_; }
    double        GameRenderWaitMsAvg()  const noexcept {
        return (gameRenderWaitFrames_ > 0ULL) ? (gameRenderWaitMsSum_ / static_cast<double>(gameRenderWaitFrames_)) : 0.0;
    }
    std::uint64_t GameRenderWaitFrames() const noexcept { return gameRenderWaitFrames_; }
    std::uint64_t LineFrames()           const noexcept { return lineFrames_; }
    std::uint32_t MaxLineCount()         const noexcept { return maxLineCount_; }
    std::uint64_t LineUsSum(std::uint32_t i)       const noexcept { return (i < kMoveLineMax) ? lineUsSum_[i] : 0ULL; }
    std::uint64_t LineAfterUsSum(std::uint32_t i)  const noexcept { return (i < kMoveLineMax) ? lineAfterUsSum_[i] : 0ULL; }
    std::uint64_t LineUnitsSum(std::uint32_t i)    const noexcept { return (i < kMoveLineMax) ? lineUnitsSum_[i] : 0ULL; }
    std::uint64_t LineValidFrames(std::uint32_t i) const noexcept { return (i < kMoveLineMax) ? lineValidFrames_[i] : 0ULL; }
    std::uint32_t LineUsMax(std::uint32_t i)       const noexcept { return (i < kMoveLineMax) ? lineUsMax_[i] : 0U; }
    std::uint32_t LineAfterUsMax(std::uint32_t i)  const noexcept { return (i < kMoveLineMax) ? lineAfterUsMax_[i] : 0U; }
    std::uint32_t RingFill()             const noexcept { return ringFill_; }

    double TicksToMs(std::uint64_t t) const noexcept {
        return (qpcFreq_ > 0ULL) ? (static_cast<double>(t) * 1000.0 / static_cast<double>(qpcFreq_)) : 0.0;
    }

    // Rolling window (last <= kRing frames): average frame / phase µs + percentile frame µs.
    struct Rolling {
        std::uint32_t frames = 0U;
        double        frameUsAvg = 0.0;
        double        phaseUsAvg[kExactPhaseCount]{};
        std::uint32_t frameUsP50 = 0U;
        std::uint32_t frameUsP95 = 0U;
        std::uint32_t frameUsP99 = 0U;
        std::uint32_t frameUsMax = 0U;
    };

    Rolling ComputeRolling() const {
        Rolling r{};
        r.frames = ringFill_;
        if (ringFill_ == 0U) return r;
        std::vector<std::uint32_t> ft;
        ft.reserve(ringFill_);
        double sum = 0.0;
        double ps[kExactPhaseCount]{};
        for (std::uint32_t k = 0U; k < ringFill_; ++k) {
            const RingEntry& e = ring_[k];
            ft.push_back(e.frameUs);
            sum += e.frameUs;
            for (std::uint32_t i = 0U; i < kExactPhaseCount; ++i) ps[i] += e.phaseUs[i];
        }
        r.frameUsAvg = sum / ringFill_;
        for (std::uint32_t i = 0U; i < kExactPhaseCount; ++i) r.phaseUsAvg[i] = ps[i] / ringFill_;
        std::sort(ft.begin(), ft.end());
        auto pct = [&](double q) -> std::uint32_t {
            std::size_t idx = static_cast<std::size_t>(q * static_cast<double>(ft.size() - 1U) + 0.5);
            if (idx >= ft.size()) idx = ft.size() - 1U;
            return ft[idx];
        };
        r.frameUsP50 = pct(0.50);
        r.frameUsP95 = pct(0.95);
        r.frameUsP99 = pct(0.99);
        r.frameUsMax = ft.back();
        return r;
    }

private:
    std::uint32_t TicksToUs32(std::uint64_t t) const noexcept {
        const std::uint64_t f = (qpcFreq_ > 0ULL) ? qpcFreq_ : 1ULL;
        const std::uint64_t us = (t * 1000000ULL) / f;
        return (us > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : static_cast<std::uint32_t>(us);
    }

    struct RingEntry {
        std::uint32_t frameUs = 0U;
        std::uint32_t phaseUs[kExactPhaseCount]{};
        bool          active = false;
    };

    std::uint64_t qpcFreq_ = 1ULL;
    std::uint64_t startQpc_ = 0ULL;
    std::uint64_t lastQpc_  = 0ULL;
    std::uint64_t frames_ = 0ULL, activeFrames_ = 0ULL, turboFrames_ = 0ULL, invalidFrames_ = 0ULL;
    std::uint64_t phaseTicks_[kExactPhaseCount]{};
    std::uint64_t phaseTicksActive_[kExactPhaseCount]{};
    std::uint64_t missingCounts_[kExactPhaseCount]{};
    std::uint64_t frameTicks_ = 0ULL, frameTicksActive_ = 0ULL, frameTicksMin_ = 0ULL, frameTicksMax_ = 0ULL;
    std::uint64_t plCmdTicks_ = 0ULL, camMoveTicks_ = 0ULL, contactsTicks_ = 0ULL, contactsCalls_ = 0ULL, sortCalls_ = 0ULL;
    std::uint64_t dispatchMainTicks_ = 0ULL, dispatchRenderTicks_ = 0ULL, dispatchMainCalls_ = 0ULL, dispatchRenderCalls_ = 0ULL;
    std::uint64_t renderInfoFrames_ = 0ULL, renderBusyStartFrames_ = 0ULL, gameRenderWaitFrames_ = 0ULL;
    double        gameRenderWaitMsSum_ = 0.0;
    std::uint64_t lineFrames_ = 0ULL;
    std::uint32_t maxLineCount_ = 0U;
    std::uint64_t lineUsSum_[kMoveLineMax]{};
    std::uint64_t lineAfterUsSum_[kMoveLineMax]{};
    std::uint64_t lineUnitsSum_[kMoveLineMax]{};
    std::uint64_t lineValidFrames_[kMoveLineMax]{};
    std::uint32_t lineUsMax_[kMoveLineMax]{};
    std::uint32_t lineAfterUsMax_[kMoveLineMax]{};
    RingEntry     ring_[kRing]{};
    std::uint32_t ringPos_ = 0U;
    std::uint32_t ringFill_ = 0U;
};

// ---------------------------------------------------------------------------
//  [C] Sample aggregation
// ---------------------------------------------------------------------------
struct RaCount {
    std::uint32_t ra = 0U;
    std::uint64_t n  = 0ULL;
};

template <std::size_t Cap>
struct RaCounter {
    RaCount       e[Cap]{};
    std::uint32_t used  = 0U;
    std::uint64_t other = 0ULL;
    std::uint64_t total = 0ULL;

    void Add(std::uint32_t ra) noexcept {
        ++total;
        for (std::uint32_t i = 0U; i < used; ++i) {
            if (e[i].ra == ra) {
                ++e[i].n;
                return;
            }
        }
        if (used < Cap) {
            e[used].ra = ra;
            e[used].n  = 1ULL;
            ++used;
            return;
        }
        ++other;
    }

    std::vector<RaCount> Sorted() const {
        std::vector<RaCount> v(e, e + used);
        std::sort(v.begin(), v.end(), [](const RaCount& a, const RaCount& b) {
            return (a.n != b.n) ? (a.n > b.n) : (a.ra < b.ra);
        });
        return v;
    }
};

class SampleAggregator {
public:
    static constexpr std::size_t kBinUnknownRa  = kStSiteCount;      // RA inside exe but not an ST site (MT branch / foreign)
    static constexpr std::size_t kBinOutsideExe = kStSiteCount + 1U; // slot value not inside the exe image
    static constexpr std::size_t kBinNoSlot     = kStSiteCount + 2U; // slot unresolved / unreadable
    static constexpr std::size_t kBinCount      = kStSiteCount + 3U;
    static constexpr std::size_t kL2Cap         = 24U;
    static constexpr std::size_t kUnkCap        = 16U;

    void Reset() noexcept { *this = SampleAggregator{}; }

    void AddSample(std::size_t bin, bool renderBusy) noexcept {
        if (bin >= kBinCount) bin = kBinNoSlot;
        ++counts_[bin];
        if (renderBusy) ++busy_[bin];
        ++total_;
    }
    void AddLevel2(std::size_t specIdx, std::uint32_t ra2Rva) noexcept {
        if (specIdx < kLevel2SpecCount) l2_[specIdx].Add(ra2Rva);
    }
    void AddLine(std::int64_t lineIdx) noexcept {
        if (lineIdx >= 0 && lineIdx < static_cast<std::int64_t>(kMoveLineMax)) ++line_[lineIdx];
        else ++lineBad_;
    }
    void AddUnknownRa(std::uint32_t rva) noexcept { unk_.Add(rva); }

    std::uint64_t Total()                     const noexcept { return total_; }
    std::uint64_t Count(std::size_t bin)      const noexcept { return (bin < kBinCount) ? counts_[bin] : 0ULL; }
    std::uint64_t Busy(std::size_t bin)       const noexcept { return (bin < kBinCount) ? busy_[bin] : 0ULL; }
    const RaCounter<kL2Cap>&  Level2(std::size_t i) const noexcept { return l2_[(i < kLevel2SpecCount) ? i : 0U]; }
    const RaCounter<kUnkCap>& Unknown()      const noexcept { return unk_; }
    std::uint64_t Line(std::uint32_t i)       const noexcept { return (i < kMoveLineMax) ? line_[i] : 0ULL; }
    std::uint64_t LineBad()                   const noexcept { return lineBad_; }
    std::uint64_t LineTotal() const noexcept {
        std::uint64_t s = lineBad_;
        for (std::uint32_t i = 0U; i < kMoveLineMax; ++i) s += line_[i];
        return s;
    }

    static const char* BinLabel(std::size_t bin) noexcept {
        if (bin < kStSiteCount) return kStSites[bin].label;
        if (bin == kBinUnknownRa) return "(RA in exe but not an ST call site: MT branch / foreign)";
        if (bin == kBinOutsideExe) return "(slot value outside exe: between frames / stack reused)";
        return "(slot unresolved / unreadable)";
    }

private:
    std::uint64_t      counts_[kBinCount]{};
    std::uint64_t      busy_[kBinCount]{};
    std::uint64_t      total_ = 0ULL;
    RaCounter<kL2Cap>  l2_[kLevel2SpecCount]{};
    RaCounter<kUnkCap> unk_{};
    std::uint64_t      line_[kMoveLineMax]{};
    std::uint64_t      lineBad_ = 0ULL;
};

// ---------------------------------------------------------------------------
//  [D] Main-thread MoveLine DTI Census (Top 9 MoveLines + lateMove + L15 purity + uWaterWave)
// ---------------------------------------------------------------------------
inline constexpr std::uint32_t kCensusTopLines[] = { 6U, 8U, 10U, 12U, 14U, 15U, 19U, 20U, 34U };
constexpr std::size_t kCensusLineCount = sizeof(kCensusTopLines) / sizeof(kCensusTopLines[0]);

inline int FindCensusLineSlot(std::uint32_t lineIdx) noexcept {
    for (std::size_t i = 0U; i < kCensusLineCount; ++i) {
        if (kCensusTopLines[i] == lineIdx) return static_cast<int>(i);
    }
    return -1;
}

struct MoveLineDtiEntry {
    char          name[64]{};
    std::uint32_t count = 0U;
};

struct MoveLineCensusLine {
    static constexpr std::size_t kCap        = 16U;
    static constexpr std::size_t kRejCompCap = 8U;
    std::uint32_t    lineIdx                    = 0U;
    std::uint16_t    declaredUnits              = 0U;
    std::uint32_t    walkedUnits                = 0U;
    std::uint32_t    lateMoveCount              = 0U; // MoveLine+0xB8 (mLateMoveArray.count)
    std::uint32_t    used                       = 0U;
    std::uint32_t    otherUnits                 = 0U;
    std::uint32_t    collCheckedUnits           = 0U; // recognized vft[9] (uAnimalInstance::move / uMhModel::move)
    std::uint32_t    activeCollFlagUnits        = 0U; // (*(uint8_t*)(col+0x5C) & 1) != 0
    std::uint32_t    activeCollNodeUnits        = 0U; // active flag && (*(uint32_t*)(col+0x158) > 0)
    std::uint32_t    activeCollNodesSum         = 0U; // sum of *(uint32_t*)(col+0x158) over active colliders
    std::uint32_t    gimmickModelTotal          = 0U; // Line 15 uGimmickModel secondary-field audit
    std::uint32_t    gimmickModelCompNonNull    = 0U; // *(uintptr_t*)(u+0x88) != 0
    std::uint32_t    gimmickModelSecCtrlNonNull = 0U; // *(uintptr_t*)(u+0x6B0) != 0
    std::uint32_t    gimmickModelPreCbNonZero   = 0U; // *(uint64_t*)(u+0x920) != 0
    std::uint32_t    gimmickModelPostCbNonZero  = 0U; // *(uint64_t*)(u+0x950) != 0
    std::uint32_t    gimmickModelTailCbNonZero  = 0U; // *(uint64_t*)(u+0x980) != 0
    std::uint32_t    gimmickModelCustomMode     = 0U; // *(uint8_t*)(u+0x561) != 0
    std::uint32_t    line15PureEligible         = 0U; // units passing IsLine15UnitPureForMt (Line 15 & Line 10)
    std::uint32_t    rejectedCompUsed           = 0U;
    std::uint32_t    rejectedCompOther          = 0U;
    bool             truncated                  = false;
    bool             hasData                    = false;
    MoveLineDtiEntry entries[kCap]{};
    MoveLineDtiEntry rejectedComps[kRejCompCap]{};

    void AddClass(const char* dtiName) noexcept {
        const char* safe = (dtiName && dtiName[0] != '\0') ? dtiName : "(unknown)";
        for (std::uint32_t i = 0U; i < used; ++i) {
            if (std::strncmp(entries[i].name, safe, sizeof(entries[i].name) - 1U) == 0) {
                ++entries[i].count;
                return;
            }
        }
        if (used < kCap) {
            std::size_t n = 0U;
            while (n + 1U < sizeof(entries[used].name) && safe[n] != '\0') {
                entries[used].name[n] = safe[n];
                ++n;
            }
            entries[used].name[n] = '\0';
            entries[used].count   = 1U;
            ++used;
            return;
        }
        ++otherUnits;
    }

    void AddRejectedComp(const char* dtiName) noexcept {
        const char* safe = (dtiName && dtiName[0] != '\0') ? dtiName : "(unknown)";
        for (std::uint32_t i = 0U; i < rejectedCompUsed; ++i) {
            if (std::strncmp(rejectedComps[i].name, safe, sizeof(rejectedComps[i].name) - 1U) == 0) {
                ++rejectedComps[i].count;
                return;
            }
        }
        if (rejectedCompUsed < kRejCompCap) {
            std::size_t n = 0U;
            while (n + 1U < sizeof(rejectedComps[rejectedCompUsed].name) && safe[n] != '\0') {
                rejectedComps[rejectedCompUsed].name[n] = safe[n];
                ++n;
            }
            rejectedComps[rejectedCompUsed].name[n] = '\0';
            rejectedComps[rejectedCompUsed].count   = 1U;
            ++rejectedCompUsed;
            return;
        }
        ++rejectedCompOther;
    }

    std::vector<MoveLineDtiEntry> Sorted() const {
        std::vector<MoveLineDtiEntry> v(entries, entries + used);
        std::sort(v.begin(), v.end(), [](const MoveLineDtiEntry& a, const MoveLineDtiEntry& b) {
            if (a.count != b.count) return a.count > b.count;
            return std::strcmp(a.name, b.name) < 0;
        });
        return v;
    }

    std::vector<MoveLineDtiEntry> SortedRejectedComps() const {
        std::vector<MoveLineDtiEntry> v(rejectedComps, rejectedComps + rejectedCompUsed);
        std::sort(v.begin(), v.end(), [](const MoveLineDtiEntry& a, const MoveLineDtiEntry& b) {
            if (a.count != b.count) return a.count > b.count;
            return std::strcmp(a.name, b.name) < 0;
        });
        return v;
    }
};

struct MoveLineCensusSnapshot {
    bool               captured       = false;
    std::uint32_t      lineCount      = 0U;
    MoveLineCensusLine lines[kCensusLineCount]{};
    std::uint32_t      lateMoveCounts[kMoveLineMax]{};
    std::uint64_t      waterWaveMask  = 0ULL;
    std::uint32_t      waterWaveTotal = 0U;
    std::uint16_t      waterWaveCounts[kMoveLineMax]{};

    MoveLineCensusLine* FindLine(std::uint32_t lineIdx) noexcept {
        const int slot = FindCensusLineSlot(lineIdx);
        return (slot >= 0) ? &lines[slot] : nullptr;
    }

    const MoveLineCensusLine* FindLine(std::uint32_t lineIdx) const noexcept {
        const int slot = FindCensusLineSlot(lineIdx);
        return (slot >= 0) ? &lines[slot] : nullptr;
    }
};

// ---------------------------------------------------------------------------
//  [E] 1-shot Opt-in Per-Class MoveLine CPU Micro-Profiler (`$rng tas prof classes <line>`)
// ---------------------------------------------------------------------------
struct MoveLineClassTimingEntry {
    char          name[64]{};
    std::uint32_t count      = 0U;
    std::uint64_t totalTicks = 0ULL; // QPC ticks when qpcMode==true, else microseconds (cUnit+0x28 delta)
    std::uint64_t maxTicks   = 0ULL;
};

struct MoveLineClassProfile {
    static constexpr std::size_t kCap = 32U;
    std::uint32_t            lineIdx       = 0U;
    std::uint64_t            qpcFreq       = 1ULL;
    bool                     qpcMode       = true; // true = QPC per genericMove; false = cUnit+0x28 delta fallback
    std::uint32_t            totalUnits    = 0U;
    std::uint32_t            used          = 0U;
    std::uint32_t            otherUnits    = 0U;
    std::uint64_t            otherTicks    = 0ULL;
    std::uint64_t            lineTotalTicks = 0ULL;
    bool                     truncated     = false;
    MoveLineClassTimingEntry entries[kCap]{};

    void AddUnit(const char* dtiName, std::uint64_t ticks) noexcept {
        ++totalUnits;
        const char* safe = (dtiName && dtiName[0] != '\0') ? dtiName : "(unknown)";
        for (std::uint32_t i = 0U; i < used; ++i) {
            if (std::strncmp(entries[i].name, safe, sizeof(entries[i].name) - 1U) == 0) {
                ++entries[i].count;
                entries[i].totalTicks += ticks;
                if (ticks > entries[i].maxTicks) entries[i].maxTicks = ticks;
                return;
            }
        }
        if (used < kCap) {
            std::size_t n = 0U;
            while (n + 1U < sizeof(entries[used].name) && safe[n] != '\0') {
                entries[used].name[n] = safe[n];
                ++n;
            }
            entries[used].name[n]    = '\0';
            entries[used].count      = 1U;
            entries[used].totalTicks = ticks;
            entries[used].maxTicks   = ticks;
            ++used;
            return;
        }
        ++otherUnits;
        otherTicks += ticks;
    }

    double TicksToUs(std::uint64_t t) const noexcept {
        if (!qpcMode) return static_cast<double>(t);
        const std::uint64_t f = (qpcFreq > 0ULL) ? qpcFreq : 1ULL;
        return static_cast<double>(t) * 1.0e6 / static_cast<double>(f);
    }

    std::vector<MoveLineClassTimingEntry> Sorted() const {
        std::vector<MoveLineClassTimingEntry> v(entries, entries + used);
        std::sort(v.begin(), v.end(), [](const MoveLineClassTimingEntry& a, const MoveLineClassTimingEntry& b) {
            if (a.totalTicks != b.totalTicks) return a.totalTicks > b.totalTicks;
            if (a.count != b.count) return a.count > b.count;
            return std::strcmp(a.name, b.name) < 0;
        });
        return v;
    }
};

inline std::string FormatClassProfileReport(const MoveLineClassProfile& p, std::string* outBrief = nullptr) {
    std::string out;
    out.reserve(4096U);
    char buf[512];

    const double lineMs = p.TicksToUs(p.lineTotalTicks) / 1000.0;
    std::uint64_t sumTicks = p.otherTicks;
    for (std::uint32_t i = 0U; i < p.used; ++i) sumTicks += p.entries[i].totalTicks;
    const double sumMs = p.TicksToUs(sumTicks) / 1000.0;

    std::snprintf(buf, sizeof(buf),
                  "=== rng_tas 1-shot MoveLine %u per-class CPU profile (mode=%s, units=%u, classes=%u%s) ===\n"
                  "line_total=%.3f ms | sum_classes=%.3f ms\n"
                  "  %-40s %6s %9s %7s %9s %9s\n",
                  static_cast<unsigned>(p.lineIdx),
                  p.qpcMode ? "qpc" : "cUnit+0x28",
                  static_cast<unsigned>(p.totalUnits),
                  static_cast<unsigned>(p.used),
                  p.truncated ? ", TRUNCATED" : "",
                  lineMs, sumMs,
                  "DTI Class", "Units", "Total(ms)", "Share%", "Avg(us)", "Max(us)");
    out += buf;

    const std::vector<MoveLineClassTimingEntry> sorted = p.Sorted();
    std::string brief;
    std::snprintf(buf, sizeof(buf), "L%u(%s,%uu,%.3fms)",
                  static_cast<unsigned>(p.lineIdx),
                  p.qpcMode ? "qpc" : "u28",
                  static_cast<unsigned>(p.totalUnits),
                  lineMs);
    brief = buf;

    const double denomUs = (sumTicks > 0ULL) ? p.TicksToUs(sumTicks) : 0.0;
    for (std::size_t i = 0U; i < sorted.size(); ++i) {
        const MoveLineClassTimingEntry& e = sorted[i];
        const double totUs = p.TicksToUs(e.totalTicks);
        const double maxUs = p.TicksToUs(e.maxTicks);
        const double avgUs = (e.count > 0U) ? (totUs / static_cast<double>(e.count)) : 0.0;
        const double pct   = (denomUs > 0.0) ? (100.0 * totUs / denomUs) : 0.0;
        std::snprintf(buf, sizeof(buf), "  %-40s %6u %9.3f %6.1f%% %9.2f %9.2f\n",
                      e.name, static_cast<unsigned>(e.count), totUs / 1000.0, pct, avgUs, maxUs);
        out += buf;
        if (i < 4U) {
            std::snprintf(buf, sizeof(buf), " %s:%ux/%.3fms(%.0f%%)",
                          e.name, static_cast<unsigned>(e.count), totUs / 1000.0, pct);
            brief += buf;
        }
    }
    if (p.otherUnits > 0U) {
        const double totUs = p.TicksToUs(p.otherTicks);
        const double avgUs = totUs / static_cast<double>(p.otherUnits);
        const double pct   = (denomUs > 0.0) ? (100.0 * totUs / denomUs) : 0.0;
        std::snprintf(buf, sizeof(buf), "  %-40s %6u %9.3f %6.1f%% %9.2f %9s\n",
                      "(other classes)", static_cast<unsigned>(p.otherUnits), totUs / 1000.0, pct, avgUs, "-");
        out += buf;
    }
    if (outBrief) *outBrief = brief;
    return out;
}

// ---------------------------------------------------------------------------
//  Report
// ---------------------------------------------------------------------------
using CalleeResolverFn = std::uint32_t (*)(void* ctx, std::uint32_t raRva); // returns callee RVA of direct E8 call before RA, 0 if none

struct ReportOptions {
    const char*                   header           = nullptr;  // optional free-form line(s)
    const char*                   ffMtDiag         = nullptr;  // optional FF-MT diagnostic line
    bool                          slotResolved     = false;
    std::uint32_t                 level2OkCount    = 0U;
    bool                          lineL3Ok         = false;
    std::uint64_t                 samplerWallTicks = 0ULL;     // QPC ticks the sampler ran
    std::uint32_t                 samplerPeriodUs  = 0U;
    std::uint32_t                 topSites         = 40U;
    std::uint32_t                 topLevel2        = 8U;
    double                        level2MinPct     = 0.5;      // show level-2 breakdown for sites with >= this % of samples
    CalleeResolverFn              resolveCallee    = nullptr;
    void*                         resolveCtx       = nullptr;
    const MoveLineCensusSnapshot* census           = nullptr;
};

namespace detail {
inline void AppendLine(std::string& out, const char* s) {
    out += s;
    out += '\n';
}
} // namespace detail

inline std::string FormatReport(const FrameAggregator& fa,
                                const SampleAggregator& sa,
                                const ReportOptions& opt) {
    std::string out;
    out.reserve(16384U);
    char buf[512];

    detail::AppendLine(out, "=== rng_tas phase profiler (MHW:I 15.23, ST main thread) ===");
    if (opt.header && opt.header[0]) detail::AppendLine(out, opt.header);
    if (opt.ffMtDiag && opt.ffMtDiag[0]) detail::AppendLine(out, opt.ffMtDiag);

    const double wallMs   = fa.TicksToMs(fa.WallTicks());
    const double frames   = static_cast<double>(fa.Frames());
    const double avgFrame = (fa.Frames() > 0ULL) ? fa.TicksToMs(fa.FrameTicks()) / frames : 0.0;
    const double loopFps  = (wallMs > 0.0) ? frames * 1000.0 / wallMs : 0.0;
    const double simFps   = (wallMs > 0.0) ? static_cast<double>(fa.ActiveFrames()) * 1000.0 / wallMs : 0.0;
    std::snprintf(buf, sizeof(buf),
                  "window %.2f s | frames %llu (active sim %llu, turbo %llu, invalid %llu) | loop FPS %.1f | sim FPS %.1f",
                  wallMs / 1000.0,
                  static_cast<unsigned long long>(fa.Frames()),
                  static_cast<unsigned long long>(fa.ActiveFrames()),
                  static_cast<unsigned long long>(fa.TurboFrames()),
                  static_cast<unsigned long long>(fa.InvalidFrames()),
                  loopFps, simFps);
    detail::AppendLine(out, buf);
    std::snprintf(buf, sizeof(buf), "frame ms: avg %.3f | min %.3f | max %.3f",
                  avgFrame, fa.TicksToMs(fa.FrameTicksMin()), fa.TicksToMs(fa.FrameTicksMax()));
    detail::AppendLine(out, buf);
    const FrameAggregator::Rolling roll = fa.ComputeRolling();
    if (roll.frames > 0U) {
        std::snprintf(buf, sizeof(buf), "rolling last %u frames: avg %.3f ms (%.1f FPS) | p50 %.3f | p95 %.3f | p99 %.3f | max %.3f ms",
                      roll.frames, roll.frameUsAvg / 1000.0,
                      (roll.frameUsAvg > 0.0) ? 1.0e6 / roll.frameUsAvg : 0.0,
                      roll.frameUsP50 / 1000.0, roll.frameUsP95 / 1000.0, roll.frameUsP99 / 1000.0, roll.frameUsMax / 1000.0);
        detail::AppendLine(out, buf);
    }

    // ---- [A] ----
    detail::AppendLine(out, "");
    detail::AppendLine(out, "[A] EXACT phases (QPC inside existing hooks; ms/frame | % of frame | rolling ms | description)");
    for (std::uint32_t i = 0U; i < kExactPhaseCount; ++i) {
        const double ms  = (fa.Frames() > 0ULL) ? fa.TicksToMs(fa.PhaseTicks(i)) / frames : 0.0;
        const double pct = (fa.FrameTicks() > 0ULL) ? 100.0 * static_cast<double>(fa.PhaseTicks(i)) / static_cast<double>(fa.FrameTicks()) : 0.0;
        std::snprintf(buf, sizeof(buf), "  %-12s %8.3f ms %6.2f%%  roll %8.3f  %s%s",
                      ExactPhaseName(i), ms, pct, (roll.frames > 0U) ? roll.phaseUsAvg[i] / 1000.0 : 0.0,
                      ExactPhaseDesc(i),
                      (i > 0U && fa.MissingCount(i) > 0ULL) ? "  [start mark missing in some frames]" : "");
        detail::AppendLine(out, buf);
    }
    {
        std::string miss;
        for (std::uint32_t i = 1U; i < kExactPhaseCount; ++i) {
            if (fa.MissingCount(i) == 0ULL) continue;
            std::snprintf(buf, sizeof(buf), " %s=%llu", ExactPhaseName(i), static_cast<unsigned long long>(fa.MissingCount(i)));
            miss += buf;
        }
        if (!miss.empty()) {
            detail::AppendLine(out, ("  missing start marks (time absorbed by previous phase):" + miss).c_str());
        }
    }
    if (fa.Frames() > 0ULL) {
        std::snprintf(buf, sizeof(buf),
                      "  inside sim: PlCmdCtrl::update %.3f ms | uMhCamera::move %.3f ms | consumeContacts %.3f ms (%.1f calls/frame) | sortMoveLine calls/frame %.1f",
                      fa.TicksToMs(fa.PlCmdTicks()) / frames, fa.TicksToMs(fa.CamMoveTicks()) / frames,
                      fa.TicksToMs(fa.ContactsTicks()) / frames, static_cast<double>(fa.ContactsCalls()) / frames,
                      static_cast<double>(fa.SortCalls()) / frames);
        detail::AppendLine(out, buf);
        std::snprintf(buf, sizeof(buf),
                      "  RenderingThread: dispatchRenderWorkers busy %.3f ms/frame (%.1f%% of frame, %.2f calls/frame) | main-thread sync dispatch %.3f ms/frame (%.2f calls/frame)",
                      fa.TicksToMs(fa.DispatchRenderTicks()) / frames,
                      (fa.FrameTicks() > 0ULL) ? 100.0 * static_cast<double>(fa.DispatchRenderTicks()) / static_cast<double>(fa.FrameTicks()) : 0.0,
                      static_cast<double>(fa.DispatchRenderCalls()) / frames,
                      fa.TicksToMs(fa.DispatchMainTicks()) / frames,
                      static_cast<double>(fa.DispatchMainCalls()) / frames);
        detail::AppendLine(out, buf);
        std::snprintf(buf, sizeof(buf),
                      "  mRenderingBusy(+0x90) at frame start: %.1f%% of %llu frames | game wait-on-RenderingThread (+0x1F5C8) avg %.3f ms over %llu frames",
                      (fa.RenderInfoFrames() > 0ULL) ? 100.0 * static_cast<double>(fa.RenderBusyStartFrames()) / static_cast<double>(fa.RenderInfoFrames()) : 0.0,
                      static_cast<unsigned long long>(fa.RenderInfoFrames()),
                      fa.GameRenderWaitMsAvg(),
                      static_cast<unsigned long long>(fa.GameRenderWaitFrames()));
        detail::AppendLine(out, buf);
    }

    // ---- [B] ----
    detail::AppendLine(out, "");
    std::snprintf(buf, sizeof(buf),
                  "[B] MOVE LINES (game-measured QPC us at sMhUnit+0x38+i*0xF8+0x70; %llu active frames; ms = avg over frames the line ran)",
                  static_cast<unsigned long long>(fa.LineFrames()));
    detail::AppendLine(out, buf);
    {
        struct LineRow { std::uint32_t idx; double msAvg; double msPerFrame; double units; double maxMs; };
        std::vector<LineRow> rows;
        double totalPerFrame = 0.0;
        const double lf = static_cast<double>(fa.LineFrames());
        for (std::uint32_t i = 0U; i < fa.MaxLineCount(); ++i) {
            if (fa.LineValidFrames(i) == 0ULL || lf <= 0.0) continue;
            const double vf = static_cast<double>(fa.LineValidFrames(i));
            LineRow r{};
            r.idx        = i;
            r.msAvg      = static_cast<double>(fa.LineUsSum(i)) / vf / 1000.0;
            r.msPerFrame = static_cast<double>(fa.LineUsSum(i)) / lf / 1000.0;
            r.units      = static_cast<double>(fa.LineUnitsSum(i)) / vf;
            r.maxMs      = fa.LineUsMax(i) / 1000.0;
            totalPerFrame += r.msPerFrame;
            rows.push_back(r);
        }
        std::sort(rows.begin(), rows.end(), [](const LineRow& a, const LineRow& b) { return a.msPerFrame > b.msPerFrame; });
        const double activeAvgFrame = (fa.ActiveFrames() > 0ULL) ? fa.TicksToMs(fa.FrameTicksActive()) / static_cast<double>(fa.ActiveFrames()) : 0.0;
        std::snprintf(buf, sizeof(buf), "  total of all lines: %.3f ms/frame (%.1f%% of active frame %.3f ms)",
                      totalPerFrame, (activeAvgFrame > 0.0) ? 100.0 * totalPerFrame / activeAvgFrame : 0.0, activeAvgFrame);
        detail::AppendLine(out, buf);
        for (const LineRow& r : rows) {
            if (r.msPerFrame < 0.0005) continue;
            const std::uint64_t sl = sa.Line(r.idx);
            const double sampPct = (sa.LineTotal() > 0ULL) ? 100.0 * static_cast<double>(sl) / static_cast<double>(sa.LineTotal()) : 0.0;
            std::snprintf(buf, sizeof(buf), "  line %2u  %8.3f ms/frame %6.2f%%  (avg %.3f ms when run, max %.3f, units %.1f) | sampler %.1f%% of sUnit::move per-line samples",
                          r.idx, r.msPerFrame, (activeAvgFrame > 0.0) ? 100.0 * r.msPerFrame / activeAvgFrame : 0.0,
                          r.msAvg, r.maxMs, r.units, sampPct);
            detail::AppendLine(out, buf);
        }
    }

    // ---- [B2] ----
    detail::AppendLine(out, "");
    std::snprintf(buf, sizeof(buf),
                  "[B2] MOVE-AFTER (v50) LINES (game-measured QPC us at sMhUnit+0x38+i*0xF8+0x74; %llu active frames)",
                  static_cast<unsigned long long>(fa.LineFrames()));
    detail::AppendLine(out, buf);
    {
        struct AfterRow { std::uint32_t idx; double msAvg; double msPerFrame; double units; double maxMs; };
        std::vector<AfterRow> rows;
        double totalPerFrame = 0.0;
        const double lf = static_cast<double>(fa.LineFrames());
        for (std::uint32_t i = 0U; i < fa.MaxLineCount(); ++i) {
            if (fa.LineValidFrames(i) == 0ULL || lf <= 0.0) continue;
            const double vf = static_cast<double>(fa.LineValidFrames(i));
            AfterRow r{};
            r.idx        = i;
            r.msAvg      = static_cast<double>(fa.LineAfterUsSum(i)) / vf / 1000.0;
            r.msPerFrame = static_cast<double>(fa.LineAfterUsSum(i)) / lf / 1000.0;
            r.units      = static_cast<double>(fa.LineUnitsSum(i)) / vf;
            r.maxMs      = fa.LineAfterUsMax(i) / 1000.0;
            totalPerFrame += r.msPerFrame;
            rows.push_back(r);
        }
        std::sort(rows.begin(), rows.end(), [](const AfterRow& a, const AfterRow& b) { return a.msPerFrame > b.msPerFrame; });
        const double activeAvgFrame = (fa.ActiveFrames() > 0ULL) ? fa.TicksToMs(fa.FrameTicksActive()) / static_cast<double>(fa.ActiveFrames()) : 0.0;
        std::snprintf(buf, sizeof(buf), "  total of all v50 lines: %.3f ms/frame (%.1f%% of active frame %.3f ms)",
                      totalPerFrame, (activeAvgFrame > 0.0) ? 100.0 * totalPerFrame / activeAvgFrame : 0.0, activeAvgFrame);
        detail::AppendLine(out, buf);
        for (const AfterRow& r : rows) {
            if (r.msPerFrame < 0.0005) continue;
            std::snprintf(buf, sizeof(buf), "  line %2u  %8.3f ms/frame %6.2f%%  (avg %.3f ms when run, max %.3f, units %.1f)",
                          r.idx, r.msPerFrame, (activeAvgFrame > 0.0) ? 100.0 * r.msPerFrame / activeAvgFrame : 0.0,
                          r.msAvg, r.maxMs, r.units);
            detail::AppendLine(out, buf);
        }
    }

    // ---- [C] ----
    detail::AppendLine(out, "");
    const double sWallMs = fa.TicksToMs(opt.samplerWallTicks);
    std::snprintf(buf, sizeof(buf),
                  "[C] SAMPLER (hook-less read of sMhMain::move callee-return slot; %llu samples, %.2f kHz achieved, period %u us, slot %s, level-2 sites ok %u/%zu, line slot %s)",
                  static_cast<unsigned long long>(sa.Total()),
                  (sWallMs > 0.0) ? static_cast<double>(sa.Total()) / sWallMs : 0.0,
                  opt.samplerPeriodUs, opt.slotResolved ? "resolved" : "UNRESOLVED",
                  opt.level2OkCount, kLevel2SpecCount, opt.lineL3Ok ? "ok" : "off");
    detail::AppendLine(out, buf);
    detail::AppendLine(out, "  est ms/frame = sample share x avg frame ms; rtBusy = % of those samples while RenderingThread is inside dispatchRenderWorkers");
    if (sa.Total() > 0ULL) {
        std::vector<std::size_t> bins;
        for (std::size_t b = 0U; b < SampleAggregator::kBinCount; ++b) {
            if (sa.Count(b) > 0ULL) bins.push_back(b);
        }
        std::sort(bins.begin(), bins.end(), [&](std::size_t a, std::size_t b) {
            return (sa.Count(a) != sa.Count(b)) ? (sa.Count(a) > sa.Count(b)) : (a < b);
        });
        const double tot = static_cast<double>(sa.Total());
        std::uint32_t shown = 0U;
        for (std::size_t b : bins) {
            if (shown >= opt.topSites) break;
            ++shown;
            const std::uint64_t cnt = sa.Count(b);
            const double pct = 100.0 * static_cast<double>(cnt) / tot;
            const double busy = (cnt > 0ULL) ? (100.0 * static_cast<double>(sa.Busy(b)) / static_cast<double>(cnt)) : 0.0;
            if (b < kStSiteCount) {
                std::snprintf(buf, sizeof(buf), "  %6.2f%%  %8.3f ms  rtBusy %5.1f%%  ra 0x%09llX  %s",
                              pct, pct * avgFrame / 100.0, busy,
                              static_cast<unsigned long long>(0x140000000ULL + kStSites[b].raRva),
                              kStSites[b].label);
            } else {
                std::snprintf(buf, sizeof(buf), "  %6.2f%%  %8.3f ms  rtBusy %5.1f%%  %-14s %s",
                              pct, pct * avgFrame / 100.0, busy, "", SampleAggregator::BinLabel(b));
            }
            detail::AppendLine(out, buf);

            if (b < kStSiteCount && pct >= opt.level2MinPct) {
                const int si = FindLevel2SpecForSite(kStSites[b].raRva);
                if (si >= 0) {
                    const RaCounter<SampleAggregator::kL2Cap>& c = sa.Level2(static_cast<std::size_t>(si));
                    if (c.total > 0ULL) {
                        const std::vector<RaCount> v = c.Sorted();
                        std::uint32_t k = 0U;
                        for (const RaCount& rc : v) {
                            if (k++ >= opt.topLevel2) break;
                            const double sub = 100.0 * static_cast<double>(rc.n) / static_cast<double>(c.total);
                            const char* lab = (rc.ra != 0U) ? FindLevel2Label(rc.ra) : "(not in exe: stale/self)";
                            std::uint32_t callee = 0U;
                            if (rc.ra != 0U && opt.resolveCallee) callee = opt.resolveCallee(opt.resolveCtx, rc.ra);
                            char calleeBuf[48] = "";
                            if (callee != 0U) {
                                std::snprintf(calleeBuf, sizeof(calleeBuf), " -> 0x%09llX",
                                              static_cast<unsigned long long>(0x140000000ULL + callee));
                            }
                            if (rc.ra != 0U) {
                                std::snprintf(buf, sizeof(buf), "      |- %5.1f%% (%7.3f ms)  ra 0x%09llX%s %s",
                                              sub, sub * pct * avgFrame / 10000.0,
                                              static_cast<unsigned long long>(0x140000000ULL + rc.ra),
                                              calleeBuf, lab ? lab : "");
                            } else {
                                std::snprintf(buf, sizeof(buf), "      |- %5.1f%% (%7.3f ms)  ra (outside)   %s",
                                              sub, sub * pct * avgFrame / 10000.0, lab ? lab : "");
                            }
                            detail::AppendLine(out, buf);
                        }
                        if (c.other > 0ULL) {
                            std::snprintf(buf, sizeof(buf), "      |- %5.1f%% other sub-sites",
                                          100.0 * static_cast<double>(c.other) / static_cast<double>(c.total));
                            detail::AppendLine(out, buf);
                        }
                    }
                }
            }
        }
        if (sa.Unknown().total > 0ULL) {
            detail::AppendLine(out, "  top unknown RAs (exe VA):");
            const std::vector<RaCount> v = sa.Unknown().Sorted();
            std::uint32_t k = 0U;
            for (const RaCount& rc : v) {
                if (k++ >= 8U) break;
                std::snprintf(buf, sizeof(buf), "      0x%09llX x%llu",
                              static_cast<unsigned long long>(0x140000000ULL + rc.ra),
                              static_cast<unsigned long long>(rc.n));
                detail::AppendLine(out, buf);
            }
        }
    }
    if (opt.census && opt.census->captured) {
        detail::AppendLine(out, "");
        std::snprintf(buf, sizeof(buf),
                      "[D] MOVELINE DTI CENSUS (main-thread SEH snapshot; %u lines scanned)",
                      static_cast<unsigned>(opt.census->lineCount));
        detail::AppendLine(out, buf);
        auto emitLine = [&](const MoveLineCensusLine& cl, bool includeColl) {
            if (!cl.hasData) return;
            std::snprintf(buf, sizeof(buf),
                          "  line %2u: walked=%u declared=%u lateMove=%u classes=%u%s%s",
                          static_cast<unsigned>(cl.lineIdx),
                          static_cast<unsigned>(cl.walkedUnits),
                          static_cast<unsigned>(cl.declaredUnits),
                          static_cast<unsigned>(cl.lateMoveCount),
                          static_cast<unsigned>(cl.used),
                          (cl.otherUnits > 0U) ? " (+other)" : "",
                          cl.truncated ? " [TRUNCATED]" : "");
            detail::AppendLine(out, buf);
            const std::vector<MoveLineDtiEntry> sorted = cl.Sorted();
            for (const MoveLineDtiEntry& e : sorted) {
                std::snprintf(buf, sizeof(buf), "    %-40s x%u",
                              e.name, static_cast<unsigned>(e.count));
                detail::AppendLine(out, buf);
            }
            if (cl.otherUnits > 0U) {
                std::snprintf(buf, sizeof(buf), "    %-40s x%u",
                              "(other classes)", static_cast<unsigned>(cl.otherUnits));
                detail::AppendLine(out, buf);
            }
            auto emitRejectedComps = [&](const MoveLineCensusLine& rline) {
                if (rline.rejectedCompUsed == 0U && rline.rejectedCompOther == 0U) return;
                std::string rcLine = "    rejectedComp(+88): ";
                const std::vector<MoveLineDtiEntry> rsorted = rline.SortedRejectedComps();
                for (std::size_t ri = 0U; ri < rsorted.size(); ++ri) {
                    std::snprintf(buf, sizeof(buf), "%s%s x%u",
                                  (ri == 0U) ? "" : ", ",
                                  rsorted[ri].name,
                                  static_cast<unsigned>(rsorted[ri].count));
                    rcLine += buf;
                }
                if (rline.rejectedCompOther > 0U) {
                    std::snprintf(buf, sizeof(buf), "%s(other) x%u",
                                  rsorted.empty() ? "" : ", ",
                                  static_cast<unsigned>(rline.rejectedCompOther));
                    rcLine += buf;
                }
                detail::AppendLine(out, rcLine.c_str());
            };
            if (includeColl) {
                std::snprintf(buf, sizeof(buf),
                              "    cpObjCollision (recognized vft): checked=%u | activeFlag(+0x5C&1)=%u | withNodes(+0x158>0)=%u | totalNodes=%u",
                              static_cast<unsigned>(cl.collCheckedUnits),
                              static_cast<unsigned>(cl.activeCollFlagUnits),
                              static_cast<unsigned>(cl.activeCollNodeUnits),
                              static_cast<unsigned>(cl.activeCollNodesSum));
                detail::AppendLine(out, buf);
                std::snprintf(buf, sizeof(buf),
                              "    uGimmickModel fields (n=%u): comp(+88)=%u secCtrl(+6B0)=%u preCb(+920)=%u postCb(+950)=%u tailCb(+980)=%u custom(+561)=%u | pureMtEligible=%u/%u",
                              static_cast<unsigned>(cl.gimmickModelTotal),
                              static_cast<unsigned>(cl.gimmickModelCompNonNull),
                              static_cast<unsigned>(cl.gimmickModelSecCtrlNonNull),
                              static_cast<unsigned>(cl.gimmickModelPreCbNonZero),
                              static_cast<unsigned>(cl.gimmickModelPostCbNonZero),
                              static_cast<unsigned>(cl.gimmickModelTailCbNonZero),
                              static_cast<unsigned>(cl.gimmickModelCustomMode),
                              static_cast<unsigned>(cl.line15PureEligible),
                              static_cast<unsigned>(cl.walkedUnits));
                detail::AppendLine(out, buf);
                emitRejectedComps(cl);
            } else if (cl.lineIdx == 10U) {
                std::snprintf(buf, sizeof(buf),
                              "    split-pass MT audit: pureMtEligible=%u/%u",
                              static_cast<unsigned>(cl.line15PureEligible),
                              static_cast<unsigned>(cl.walkedUnits));
                detail::AppendLine(out, buf);
                emitRejectedComps(cl);
            }
        };
        for (std::size_t ci = 0U; ci < kCensusLineCount; ++ci) {
            const MoveLineCensusLine& cl = opt.census->lines[ci];
            emitLine(cl, /*includeColl=*/(cl.lineIdx == 15U));
        }
        {
            std::string lm;
            std::uint32_t lmTotal = 0U;
            for (std::uint32_t i = 0U; i < kMoveLineMax; ++i) {
                if (opt.census->lateMoveCounts[i] == 0U) continue;
                lmTotal += opt.census->lateMoveCounts[i];
                std::snprintf(buf, sizeof(buf), "%sL%u=%u",
                              lm.empty() ? "" : ", ",
                              static_cast<unsigned>(i),
                              static_cast<unsigned>(opt.census->lateMoveCounts[i]));
                lm += buf;
            }
            if (lmTotal == 0U) {
                detail::AppendLine(out, "  mLateMoveArray (+0xB8): none across lines 0..63");
            } else {
                std::snprintf(buf, sizeof(buf), "  mLateMoveArray (+0xB8): total=%u | %s",
                              static_cast<unsigned>(lmTotal), lm.c_str());
                detail::AppendLine(out, buf);
            }
        }
        if (opt.census->waterWaveTotal == 0U) {
            std::snprintf(buf, sizeof(buf),
                          "  uWaterWave (vft +0x03523AD0): none across lines 0..%u (mask=0x0)",
                          (opt.census->lineCount > 0U) ? static_cast<unsigned>(opt.census->lineCount - 1U) : 0U);
            detail::AppendLine(out, buf);
        } else {
            std::string ww;
            for (std::uint32_t i = 0U; i < kMoveLineMax; ++i) {
                if (opt.census->waterWaveCounts[i] == 0U) continue;
                std::snprintf(buf, sizeof(buf), "%sline %u (x%u)",
                              ww.empty() ? "" : ", ",
                              static_cast<unsigned>(i),
                              static_cast<unsigned>(opt.census->waterWaveCounts[i]));
                ww += buf;
            }
            std::snprintf(buf, sizeof(buf),
                          "  uWaterWave (vft +0x03523AD0): total=%u | mask=0x%016llX | %s",
                          static_cast<unsigned>(opt.census->waterWaveTotal),
                          static_cast<unsigned long long>(opt.census->waterWaveMask),
                          ww.c_str());
            detail::AppendLine(out, buf);
        }
    }
    detail::AppendLine(out, "(RVA columns print 0x14xxxxxxx-style VAs with ImageBase 0x140000000; look up with mhwq show <addr>)");
    return out;
}

} // namespace prof
} // namespace tas
