// ============================================================================
//  Offline Test Suite 71: Hunter-Following Replay Free-Orbit Camera (`FreeCam`)
//  Verifies:
//    1. `BuildLookAtRH` right-handed matrix parity & `SanitizeFreeCamConfig`
//    2. `TasFreeCamController`: INT32_MIN-safe anti-bump mouse hysteresis,
//       0-pixel-jump first-detach seeding, clamped anchorOffset, wheel zoom
//       [80, 3500] cm, radial stick deadzone (0.18), and R3 rising-edge safety
//    3. Hook #2 (`sMhPad::move`), Hook #6 (`sMhMouse::move`) & Hook #9
//       (`sMhRender::move`) isolation:
//       - `[sMhKeyboard + 0x2C20]` (`activeDevice`) preserved across Pad/Mouse
//       - Surgical right-stick/R3 stripping on non-injected ticks
//       - Paused `Viewport[0]` (+0xF0/+0x170/+0x44) override + immediate exit
//         restore + MoveLine `cUnit + 0x54` snapshot/restore (0-ULP untainted)
//       - Active-Play `Viewport[0]` override + immediate exit restore +
//         `freeCamSimTainted_` latch + R3 `[cRenderScene + 0x6BC] = 1` cut
//    4. Taint guards (`TakeOverRecord`, `SaveStateSlot`, `RebaselineFp`,
//       `SaveTape` `.fp.bin` preservation) & clean reset on `Stop`/`LoadTape`
//    5. `mhw_tas.ini` round-trip, bilingual CLI (0 CJK bytes in EN), SHM/IPC
//       (`sizeof(TasShmBody)` unchanged + `StudioIpcClient::SetFreeCam`), and
//       Overlay UI (`FreeCamReset` hotkey + input ownership gate)
// ============================================================================
#include "test_common.h"
#include "tas_cli.h"
#include "tas_freecam.h"

namespace tas::cli {
const MhwRngHostApi* g_host   = nullptr;
MhwRngPluginId       g_selfId = 0U;
} // namespace tas::cli

namespace {

struct FreeCamMockEnv {
    std::uintptr_t sCam                = 0U;
    std::uintptr_t cRenderScene        = 0U;
    std::uint32_t  padOrigCalls        = 0U;
    std::uint32_t  mouseOrigCalls      = 0U;
    std::uint32_t  renderOrigCalls     = 0U;
    bool           mutateKbDevInMouse  = false;
    bool           mutateKbDevInPad    = false;
    std::uintptr_t sKb                 = 0U;
    std::int32_t   injectRawDx         = 0;
    std::int32_t   injectRawDy         = 0;
    std::int32_t   injectRawWheel      = 0;
    float          observedView[16]{};
    float          observedPrevView[16]{};
    float          observedInterpRate  = -1.0f;
    std::uint8_t   observedHistReset   = 0U;
    std::uintptr_t propUnit            = 0U;
    std::uint32_t  propDrawStampMask   = 0U;
};

FreeCamMockEnv g_fcEnv{};

void __fastcall MockOrig_PadMove_71(std::uintptr_t /*sMhPad*/) {
    ++g_fcEnv.padOrigCalls;
    if (g_fcEnv.mutateKbDevInPad && g_fcEnv.sKb != 0U) {
        *reinterpret_cast<std::uint8_t*>(g_fcEnv.sKb + tas::addr::kOffKbActiveDeviceFlag) = 1U;
    }
}

void __fastcall MockOrig_MouseMove_71(std::uintptr_t sMhMouse) {
    ++g_fcEnv.mouseOrigCalls;
    if (g_fcEnv.mutateKbDevInMouse && g_fcEnv.sKb != 0U) {
        // Simulate sMhMouse::move flipping activeDevice from Gamepad (0) -> KBM (1)
        *reinterpret_cast<std::uint8_t*>(g_fcEnv.sKb + tas::addr::kOffKbActiveDeviceFlag) = 1U;
    }
    *reinterpret_cast<std::int32_t*>(sMhMouse + tas::addr::kOffSMhMouseRawBtn0)  = g_fcEnv.injectRawDx;
    *reinterpret_cast<std::int32_t*>(sMhMouse + tas::addr::kOffSMhMouseRawBtn1)  = g_fcEnv.injectRawDy;
    *reinterpret_cast<std::int32_t*>(sMhMouse + tas::addr::kOffSMhMouseRawBtn2)  = g_fcEnv.injectRawWheel;
    *reinterpret_cast<std::int32_t*>(sMhMouse + tas::addr::kOffSMhMouseDeltaX)   = g_fcEnv.injectRawDx;
    *reinterpret_cast<std::int32_t*>(sMhMouse + tas::addr::kOffSMhMouseDeltaY)   = g_fcEnv.injectRawDy;
    *reinterpret_cast<std::int32_t*>(sMhMouse + tas::addr::kOffSMhMouseUiWheel)  = g_fcEnv.injectRawWheel;
    *reinterpret_cast<std::int32_t*>(sMhMouse + tas::addr::kOffSMhMouseDelta2X)  = g_fcEnv.injectRawDx * 2;
    *reinterpret_cast<std::int32_t*>(sMhMouse + tas::addr::kOffSMhMouseDelta2Y)  = g_fcEnv.injectRawDy * 2;
    *reinterpret_cast<std::int32_t*>(sMhMouse + tas::addr::kOffSMhMouseWheel)    = g_fcEnv.injectRawWheel;
}

void __fastcall MockOrig_RenderMove_71(std::uintptr_t /*sMhRender*/) {
    ++g_fcEnv.renderOrigCalls;
    if (g_fcEnv.sCam != 0U) {
        std::memcpy(g_fcEnv.observedView,
                    reinterpret_cast<const void*>(g_fcEnv.sCam + tas::addr::kOffVpViewMat),
                    sizeof(g_fcEnv.observedView));
        std::memcpy(g_fcEnv.observedPrevView,
                    reinterpret_cast<const void*>(g_fcEnv.sCam + tas::addr::kOffVpPrevViewMat),
                    sizeof(g_fcEnv.observedPrevView));
        g_fcEnv.observedInterpRate =
            *reinterpret_cast<const float*>(g_fcEnv.sCam + tas::addr::kOffSCameraInterpRate);
    }
    if (g_fcEnv.cRenderScene != 0U) {
        g_fcEnv.observedHistReset =
            *reinterpret_cast<const std::uint8_t*>(g_fcEnv.cRenderScene + tas::addr::kOffRenderSceneHistReset);
    }
    if (g_fcEnv.propUnit != 0U && g_fcEnv.propDrawStampMask != 0U) {
        *reinterpret_cast<std::uint32_t*>(g_fcEnv.propUnit + tas::addr::kOffUnitDrawnPassMask) |=
            g_fcEnv.propDrawStampMask;
    }
}

struct CliChatCapture71 {
    bool                     english = true;
    std::vector<std::string> lines;
};

CliChatCapture71 g_cliCap71{};

const char* __fastcall Fake71_GetLanguage() {
    return g_cliCap71.english ? "en" : "zh";
}

void __fastcall Fake71_ChatPrint(const char* msg) {
    if (msg) g_cliCap71.lines.emplace_back(msg);
}

void __cdecl Fake71_ChatPrintf(const char* fmt, ...) {
    if (!fmt) return;
    char buf[1024]{};
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    g_cliCap71.lines.emplace_back(buf);
}

bool HasAnyNonAsciiByte(const std::vector<std::string>& lines, std::string* outOffender = nullptr) {
    for (const std::string& s : lines) {
        for (unsigned char c : s) {
            if (c >= 0x80U) {
                if (outOffender) *outOffender = s;
                return true;
            }
        }
    }
    return false;
}

bool HasAnyNonAsciiByteInLines(const std::vector<std::string>& lines) {
    return HasAnyNonAsciiByte(lines, nullptr);
}

bool TestPart1_MathAndControllerStateMachine() {
    // 1a. BuildLookAtRH right-handed orthonormal basis & translation check
    {
        const float eye[3]    = { 100.0f, 250.0f, 400.0f };
        const float target[3] = { 100.0f, 250.0f,   0.0f };
        float m[16]{};
        EXPECT(tas::BuildLookAtRH(eye, target, m), "FC(1a): BuildLookAtRH valid vectors returned false");
        // Forward is -Z, so backAxis B = (0, 0, 1), right R = (1, 0, 0), up U = (0, 1, 0)
        EXPECT(std::fabs(m[0] - 1.0f) < 1e-5f && std::fabs(m[5] - 1.0f) < 1e-5f &&
               std::fabs(m[10] - 1.0f) < 1e-5f && std::fabs(m[15] - 1.0f) < 1e-5f,
               "FC(1a): BuildLookAtRH diagonal mismatch");
        EXPECT(std::fabs(m[12] + 100.0f) < 1e-4f &&
               std::fabs(m[13] + 250.0f) < 1e-4f &&
               std::fabs(m[14] + 400.0f) < 1e-4f,
               "FC(1a): BuildLookAtRH row-vector translation mismatch (%.2f, %.2f, %.2f)",
               static_cast<double>(m[12]), static_cast<double>(m[13]), static_cast<double>(m[14]));

        float degMat[16]{};
        EXPECT(!tas::BuildLookAtRH(eye, eye, degMat), "FC(1a): degenerate eye==target must return false");
    }

    // 1b. Default OFF + SanitizeFreeCamConfig clamping & NaN resilience
    {
        EXPECT(!tas::TasFreeCamConfig{}.enabled, "FC(1b): FreeCam must default to OFF (enabled == false)");
        tas::TasFreeCamConfig bad{};
        bad.mouseSens = std::numeric_limits<float>::quiet_NaN();
        bad.stickSens = 99999.0f;
        bad.zoomStep  = 0.25f;
        const tas::TasFreeCamConfig clean = tas::SanitizeFreeCamConfig(bad);
        EXPECT(!clean.enabled &&
               std::fabs(clean.mouseSens - tas::kFreeCamDefaultMouseSens) < 1e-6f &&
               std::fabs(clean.stickSens - tas::kFreeCamMaxStickSens) < 1e-6f &&
               std::fabs(clean.zoomStep - tas::kFreeCamMinZoomStep) < 1e-6f,
               "FC(1b): SanitizeFreeCamConfig failed to clamp NaN/out-of-range fields");
    }

    // 1c. Anti-bump mouse hysteresis (<8 counts within 150ms ignored; window expiry; INT32_MIN safe;
    //     0-pixel-jump first-detach prevViewMat == origViewMat; 1-count smooth tracking once detached)
    {
        tas::TasFreeCamController ctrl;
        tas::TasFreeCamSeedPose seed{};
        seed.plPtr         = 0x20001000ULL;
        seed.camPtr        = 0x20002000ULL;
        seed.plPos[0]      = 1000.0f; seed.plPos[1]      = 50.0f;  seed.plPos[2]      = -500.0f;
        seed.camLookAt[0]  = 1000.0f; seed.camLookAt[1]  = 170.0f; seed.camLookAt[2]  = -500.0f;
        seed.camEye[0]     = 1000.0f; seed.camEye[1]     = 270.0f; seed.camEye[2]     = -80.0f;
        for (int i = 0; i < 16; ++i) seed.origViewMat[i] = static_cast<float>(i + 1);

        // Default disabled -> ignores wheel & mouse detach
        ctrl.OnPhysicalMouseSample(40, -40, 120, false);
        EXPECT(!ctrl.EvaluateRenderFrame(true, false, 0.016f, true, seed).overrideViewport && !ctrl.IsDetached(),
               "FC(1c): default-disabled FreeCam must not detach");
        tas::TasFreeCamConfig onCfg{};
        onCfg.enabled = true;
        ctrl.SetConfig(onCfg);

        // 5 counts (< 8) -> stays attached
        ctrl.OnPhysicalMouseSample(3, -2, 0, /*uiOwnsInput=*/false);
        auto step0 = ctrl.EvaluateRenderFrame(true, false, 0.016f, true, seed);
        EXPECT(!step0.overrideViewport && !ctrl.IsDetached(),
               "FC(1c): 5 mouse counts must NOT detach FreeCam");

        // Advance > 0.15s with 0 input -> window expires, so another 5 counts still stays attached
        (void)ctrl.EvaluateRenderFrame(true, false, 0.10f, true, seed);
        (void)ctrl.EvaluateRenderFrame(true, false, 0.10f, true, seed);
        ctrl.OnPhysicalMouseSample(3, 2, 0, false);
        auto step1 = ctrl.EvaluateRenderFrame(true, false, 0.016f, true, seed);
        EXPECT(!step1.overrideViewport && !ctrl.IsDetached(),
               "FC(1c): expired anti-bump window should have reset bump accumulator");

        // Another 4 counts within 16ms -> 5 + 4 = 9 >= 8 -> detaches!
        ctrl.OnPhysicalMouseSample(2, -2, 0, false);
        auto step2 = ctrl.EvaluateRenderFrame(true, false, 0.016f, true, seed);
        EXPECT(step2.overrideViewport && ctrl.IsDetached() && !step2.requestCameraCut,
               "FC(1c): >=8 counts within 150ms must detach cleanly without camera-cut");
        EXPECT(std::memcmp(step2.prevViewMat, seed.origViewMat, sizeof(seed.origViewMat)) == 0,
               "FC(1c): first detach frame must seed prevViewMat == origViewMat (0-pixel motion-blur jump)");

        const float yawAfterDetach = ctrl.OrbitYawDeg();
        // Once detached, 1 single mouse count smoothly updates yaw!
        ctrl.OnPhysicalMouseSample(1, 0, 0, false);
        auto step3 = ctrl.EvaluateRenderFrame(true, false, 0.016f, true, seed);
        EXPECT(step3.overrideViewport && std::fabs(ctrl.OrbitYawDeg() - yawAfterDetach) > 1e-4f,
               "FC(1c): 1-count mouse delta must track smoothly once detached");
        EXPECT(std::memcmp(step3.prevViewMat, step2.viewMat, sizeof(step2.viewMat)) == 0,
               "FC(1c): frame N+1 prevViewMat must equal frame N viewMat");

        // INT32_MIN raw delta safety (no signed overflow UB)
        ctrl.Invalidate(false);
        ctrl.OnPhysicalMouseSample(std::numeric_limits<std::int32_t>::min(),
                                   std::numeric_limits<std::int32_t>::min(),
                                   0, false);
        auto stepMin = ctrl.EvaluateRenderFrame(true, false, 0.016f, true, seed);
        EXPECT(stepMin.overrideViewport && ctrl.IsDetached() && std::isfinite(ctrl.OrbitYawDeg()),
               "FC(1c): INT32_MIN mouse delta must detach safely with finite angles");
    }

    // 1d. Wheel zoom clamping [80, 3500] cm, clamped anchorOffset, stick deadzone, and R3 rising-edge under UI focus
    {
        tas::TasFreeCamController ctrl;
        tas::TasFreeCamConfig onCfg{};
        onCfg.enabled = true;
        ctrl.SetConfig(onCfg);
        tas::TasFreeCamSeedPose seed{};
        seed.plPtr        = 0x30001000ULL;
        seed.camPtr       = 0x30002000ULL;
        seed.plPos[0]     = 0.0f;    seed.plPos[1]     = 0.0f;    seed.plPos[2]     = 0.0f;
        // Far cutscene lookAt (2000 cm away, +900 cm Y) -> anchorOffset must clamp XZ<=500, Y<=500
        seed.camLookAt[0] = 2000.0f; seed.camLookAt[1] = 900.0f;  seed.camLookAt[2] = 0.0f;
        seed.camEye[0]    = 2000.0f; seed.camEye[1]    = 1000.0f; seed.camEye[2]    = 500.0f;
        (void)tas::BuildLookAtRH(seed.camEye, seed.camLookAt, seed.origViewMat);

        // Stick inside deadzone (hypot(0.10, 0.10) = 0.141 <= 0.18) -> does NOT detach
        ctrl.OnPhysicalPadSample(0.10f, 0.10f, false, false);
        EXPECT(!ctrl.EvaluateRenderFrame(true, false, 0.016f, true, seed).overrideViewport,
               "FC(1d): right stick inside 0.18 radial deadzone must not detach");

        // Wheel zoom in (+120 * 50 notches) -> detaches & clamps at 80 cm
        ctrl.OnPhysicalMouseSample(0, 0, 120 * 50, false);
        auto sZoomIn = ctrl.EvaluateRenderFrame(true, false, 0.016f, true, seed);
        EXPECT(sZoomIn.overrideViewport && std::fabs(ctrl.OrbitDistCm() - tas::kFreeCamMinDistCm) < 1e-3f,
               "FC(1d): wheel zoom-in must clamp at 80cm (got %.2f)", static_cast<double>(ctrl.OrbitDistCm()));
        const float* anchor = ctrl.AnchorOffsetCm();
        EXPECT(std::fabs(anchor[0] - tas::kFreeCamMaxAnchorXzCm) < 1e-3f &&
               std::fabs(anchor[1] - tas::kFreeCamMaxAnchorYCm) < 1e-3f,
               "FC(1d): anchorOffset must clamp XZ<=500, Y<=500 (got %.1f, %.1f)",
               static_cast<double>(anchor[0]), static_cast<double>(anchor[1]));

        // Wheel zoom out (-120 * 80 notches) -> clamps at 3500 cm
        ctrl.OnPhysicalMouseSample(0, 0, -120 * 80, false);
        (void)ctrl.EvaluateRenderFrame(true, false, 0.016f, true, seed);
        EXPECT(std::fabs(ctrl.OrbitDistCm() - tas::kFreeCamMaxDistCm) < 1e-3f,
               "FC(1d): wheel zoom-out must clamp at 3500cm (got %.2f)", static_cast<double>(ctrl.OrbitDistCm()));

        // Hold R3 while UI owns input -> release UI ownership while R3 STILL held -> MUST NOT false-snap-back!
        ctrl.OnPhysicalPadSample(0.0f, 0.0f, /*r3Down=*/true, /*uiOwnsInput=*/true);
        ctrl.OnPhysicalPadSample(0.0f, 0.0f, /*r3Down=*/true, /*uiOwnsInput=*/false);
        auto sStillDetached = ctrl.EvaluateRenderFrame(true, false, 0.016f, true, seed);
        EXPECT(sStillDetached.overrideViewport && ctrl.IsDetached(),
               "FC(1d): R3 already held during UI ownership must not false-trigger on UI close");

        // Release R3, then press R3 rising-edge while game owns input -> snaps back + requests camera cut!
        ctrl.OnPhysicalPadSample(0.0f, 0.0f, /*r3Down=*/false, /*uiOwnsInput=*/false);
        ctrl.OnPhysicalPadSample(0.0f, 0.0f, /*r3Down=*/true,  /*uiOwnsInput=*/false);
        auto sSnap = ctrl.EvaluateRenderFrame(true, false, 0.016f, true, seed);
        EXPECT(!sSnap.overrideViewport && !ctrl.IsDetached() && sSnap.requestCameraCut,
               "FC(1d): R3 rising-edge must snap back and request 1-frame camera cut");
    }

    return true;
}

bool TestPart2_HooksViewportRestoreAndTaintLifecycle() {
    tas::TasEngine& eng = tas::TasEngine::Instance();
    eng.Shutdown();

    ScopedTempDir tmpRoot("build\\test_freecam_tmp");
    const std::string tasDir = tmpRoot.Path() + "\\tas";
    ::CreateDirectoryA(tasDir.c_str(), nullptr);

    // Reserve synthetic 15.23 image span & commit required singleton + hook pages
    constexpr std::size_t kFakeImageSize = 0x05250000U;
    void* fakeExe = ::VirtualAlloc(nullptr, kFakeImageSize, MEM_RESERVE, PAGE_NOACCESS);
    EXPECT(fakeExe != nullptr, "FC(2): VirtualAlloc fakeExe failed");
    struct FreeFakeExe { void* p; ~FreeFakeExe() { if (p) ::VirtualFree(p, 0U, MEM_RELEASE); } } guardExe{ fakeExe };

    const auto exeBase = reinterpret_cast<std::uintptr_t>(fakeExe);
    const auto exeEnd  = exeBase + kFakeImageSize;
    auto commitPage = [](std::uintptr_t va, DWORD prot) -> bool {
        return ::VirtualAlloc(reinterpret_cast<void*>(va & ~0xFFFULL), 4096U, MEM_COMMIT, prot) != nullptr;
    };

    const std::uint32_t kRvasToCommit[] = {
        tas::addr::kRvaSMhMainPtr,
        tas::addr::kRvaSMhUnitPtr,
        tas::addr::kRvaSMhRenderPtr,
        tas::addr::kRvaSCameraPtr,
        tas::addr::kRvaSMousePtr,
        tas::addr::kRvaSMhKeyboardPtr,
        tas::addr::kRvaSMhMousePtr,
        tas::addr::kRvaSMhPadPtr,
        tas::addr::kRvaSMhGuiPtr,
        tas::addr::kRvaSMhAreaPtr,
        tas::addr::kRvaSPlayerPtr,
        tas::addr::kRvaSPlayerLegacyPtr,
        tas::addr::kRvaSEnemyPtr,
        tas::addr::kRvaSQuestPtr,
        tas::addr::kRvaStampCurFrameDrawnPassMask
    };
    for (std::uint32_t rva : kRvasToCommit) {
        EXPECT(commitPage(exeBase + rva,
                          (rva == tas::addr::kRvaStampCurFrameDrawnPassMask) ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE),
               "FC(2): commit singleton RVA 0x%X failed", rva);
    }
    std::memcpy(reinterpret_cast<void*>(exeBase + tas::addr::kRvaStampCurFrameDrawnPassMask),
                tas::addr::kPatchP1OrigBytes, 16U);

    // Commit all 31 hook sites with valid prologues + safe ret epilogues
    for (std::size_t i = 0U; i < tas::addr::kHookCount; ++i) {
        const tas::HookSpec& sp = tas::addr::kHookSpecs[i];
        const std::uintptr_t site = exeBase + sp.rva;
        EXPECT(commitPage(site, PAGE_EXECUTE_READWRITE), "FC(2): commit hook #%zu failed", i);
        std::memcpy(reinterpret_cast<void*>(site), sp.prologue, sp.patchLen);
        reinterpret_cast<std::uint8_t*>(site)[sp.patchLen] = 0xC3U;
    }

    // Allocate synthetic engine singletons & MoveLine units
    std::vector<std::uint8_t> fakeMain(0xB0000U, 0U);
    std::vector<std::uint8_t> fakeUnit(0x5000U, 0U);
    std::vector<std::uint8_t> fakeRender(0x20000U, 0U);
    std::vector<std::uint8_t> fakeRenderScene(0x800U, 0U);
    std::vector<std::uint8_t> fakeSCamera(0x1000U, 0U);
    std::vector<std::uint8_t> fakeSMouse(0x200U, 0U);
    std::vector<std::uint8_t> fakeKb(0x3000U, 0U);
    std::vector<std::uint8_t> fakeMouse(0x1600U, 0U);
    std::vector<std::uint8_t> fakePad(0x1200U, 0U);
    std::vector<std::uint8_t> fakeSPlayer(0xB000U, 0U);
    std::vector<std::uint8_t> fakePlayer(0x14000U, 0U);
    std::vector<std::uint8_t> fakeMhCamera(0x1000U, 0U);
    std::vector<std::uint8_t> fakePropUnit(0x200U, 0U);

    const auto pMain        = reinterpret_cast<std::uintptr_t>(fakeMain.data());
    const auto pUnit        = reinterpret_cast<std::uintptr_t>(fakeUnit.data());
    const auto pRender      = reinterpret_cast<std::uintptr_t>(fakeRender.data());
    const auto pRenderScene = reinterpret_cast<std::uintptr_t>(fakeRenderScene.data());
    const auto pSCam        = reinterpret_cast<std::uintptr_t>(fakeSCamera.data());
    const auto pSMouse      = reinterpret_cast<std::uintptr_t>(fakeSMouse.data());
    const auto pKb          = reinterpret_cast<std::uintptr_t>(fakeKb.data());
    const auto pMouse       = reinterpret_cast<std::uintptr_t>(fakeMouse.data());
    const auto pPad         = reinterpret_cast<std::uintptr_t>(fakePad.data());
    const auto pSPlayer     = reinterpret_cast<std::uintptr_t>(fakeSPlayer.data());
    const auto pPl          = reinterpret_cast<std::uintptr_t>(fakePlayer.data());
    const auto pCam         = reinterpret_cast<std::uintptr_t>(fakeMhCamera.data());
    const auto pProp        = reinterpret_cast<std::uintptr_t>(fakePropUnit.data());

    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMainPtr)     = pMain;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhUnitPtr)     = pUnit;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhRenderPtr)   = pRender;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSCameraPtr)     = pSCam;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMousePtr)      = pSMouse;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhKeyboardPtr) = pKb;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhMousePtr)    = pMouse;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSMhPadPtr)      = pPad;
    *reinterpret_cast<std::uintptr_t*>(exeBase + tas::addr::kRvaSPlayerPtr)     = pSPlayer;

    // Populate sPlayer -> local uPlayer (`aliveFlags & 0x0E`, `mainFlags & 0x01`)
    *reinterpret_cast<std::uint32_t*>(pSPlayer + tas::addr::kOffSPlayerGlobalCnt) = 1U;
    *reinterpret_cast<std::uintptr_t*>(pSPlayer + tas::addr::kOffSPlayerGlobalArr) = pPl;
    *reinterpret_cast<std::uint8_t*>(pPl + tas::addr::kOffUnitAliveFlags) = 0x02U;
    *reinterpret_cast<std::uint8_t*>(pPl + tas::addr::kOffPlMainFlags)    = 0x01U;

    // Populate sMhMain -> sCamera & sMhRender -> cRenderScene
    *reinterpret_cast<std::uintptr_t*>(pMain + tas::addr::kOffMhMainCamera)     = pSCam;
    *reinterpret_cast<std::uintptr_t*>(pRender + tas::addr::kOffRenderScenePtr) = pRenderScene;

    // Populate sCamera::Viewport[0] (embedded at sCam + 0x58..0x1F0)
    *reinterpret_cast<float*>(pSCam + tas::addr::kOffSCameraInterpRate)         = 1.0f;
    *reinterpret_cast<std::uintptr_t*>(pSCam + tas::addr::kOffVpCameraPtr)      = pCam;
    *reinterpret_cast<std::uintptr_t*>(pSCam + tas::addr::kOffVpSubScenePtr)    = 0U; // 0 = main world backbuffer
    *reinterpret_cast<std::uint8_t*>(pSCam + tas::addr::kOffVpVisible)          = 1U;
    *reinterpret_cast<std::uint8_t*>(pSCam + tas::addr::kOffVpDisplay)          = 0U; // 0 = primary display

    float origView[16]{};
    float origPrevView[16]{};
    for (int i = 0; i < 16; ++i) {
        origView[i]     = 10.0f + static_cast<float>(i);
        origPrevView[i] = 30.0f + static_cast<float>(i);
    }
    std::memcpy(fakeSCamera.data() + tas::addr::kOffVpViewMat, origView, sizeof(origView));
    std::memcpy(fakeSCamera.data() + tas::addr::kOffVpPrevViewMat, origPrevView, sizeof(origPrevView));

    // Populate MoveLines: Line 5 -> uPlayer, Line 8 -> uMhCamera, Line 15 -> propUnit
    *reinterpret_cast<std::uint32_t*>(pUnit + tas::addr::kOffUnitMoveLineCount) = 20U;
    *reinterpret_cast<std::uintptr_t*>(pPl + tas::addr::kOffUnitNext)   = pPl;
    *reinterpret_cast<std::uintptr_t*>(pCam + tas::addr::kOffUnitNext)  = pCam;
    *reinterpret_cast<std::uintptr_t*>(pProp + tas::addr::kOffUnitNext) = pProp;
    *reinterpret_cast<std::uintptr_t*>(pUnit + tas::addr::kOffUnitMoveLineHead + 5U * tas::addr::kUnitMoveLineStride)  = pPl;
    *reinterpret_cast<std::uintptr_t*>(pUnit + tas::addr::kOffUnitMoveLineHead + 8U * tas::addr::kUnitMoveLineStride)  = pCam;
    *reinterpret_cast<std::uintptr_t*>(pUnit + tas::addr::kOffUnitMoveLineHead + 15U * tas::addr::kUnitMoveLineStride) = pProp;

    auto* plPos = reinterpret_cast<float*>(pPl + tas::addr::kOffModelPosition);
    plPos[0] = 500.0f; plPos[1] = 100.0f; plPos[2] = 200.0f;
    auto* camEye = reinterpret_cast<float*>(pCam + tas::addr::kOffCamEyePos);
    camEye[0] = 500.0f; camEye[1] = 260.0f; camEye[2] = 620.0f;
    auto* camLook = reinterpret_cast<float*>(pCam + tas::addr::kOffCamLookAtPos);
    camLook[0] = 500.0f; camLook[1] = 220.0f; camLook[2] = 200.0f;
    *reinterpret_cast<std::uint32_t*>(pProp + tas::addr::kOffUnitDrawnPassMask) = 0x00000013U;

    MhwRngHostApi host{};
    host.structSize       = sizeof(host);
    host.apiVersion       = kMhwRngApiVersion;
    host.exeBase          = exeBase;
    host.exeEnd           = exeEnd;
    host.GetSubPluginDir  = &Fake_GetSubPluginDir;
    host.SetEngineMode    = &Fake_SetEngineMode;
    host.GetEngineMode    = &Fake_GetEngineMode;
    host.ResetEpoch       = &Fake_ResetEpoch;
    host.GetMasterSeed    = &Fake_GetMasterSeed;
    host.Log              = &Fake_Log;
    host.ChatPrint        = &Fake71_ChatPrint;
    host.ChatPrintf       = &Fake71_ChatPrintf;
    host.ChatPrintAsync   = &Fake71_ChatPrint;
    host.ChatPrintfAsync  = &Fake71_ChatPrintf;
    host.GetLanguage      = &Fake71_GetLanguage;

    EXPECT(eng.Init(&host, 71U), "FC(2): TasEngine::Init failed");
    eng.SetTasDirectoryForTest(tasDir);
    eng.SetFreeCamMainTidForTest(static_cast<std::uint32_t>(::GetCurrentThreadId()));
    EXPECT(!eng.IsFreeCamEnabled() && !eng.GetFreeCamConfig().enabled,
           "FC(2): TasEngine must default to FreeCam OFF (freecam_enable=0)");
    EXPECT(eng.SetFreeCamConfig(/*enable=*/1, -1, -1, -1.0f, -1.0f, -1.0f, false, false),
           "FC(2): SetFreeCamConfig enable=1 failed");
    tas::cli::g_host   = &host;
    tas::cli::g_selfId = 71U;

    void* prevPadOrig    = eng.SwapHookOrigForTest(tas::addr::kHookPadMove,       reinterpret_cast<void*>(&MockOrig_PadMove_71));
    void* prevMouseOrig  = eng.SwapHookOrigForTest(tas::addr::kHookMouseMove,     reinterpret_cast<void*>(&MockOrig_MouseMove_71));
    void* prevRenderOrig = eng.SwapHookOrigForTest(tas::addr::kHookSMhRenderMove, reinterpret_cast<void*>(&MockOrig_RenderMove_71));
    struct RestoreOrigs71 {
        tas::TasEngine* e;
        void* p2; void* p6; void* p9;
        ~RestoreOrigs71() {
            e->SwapHookOrigForTest(tas::addr::kHookPadMove, p2);
            e->SwapHookOrigForTest(tas::addr::kHookMouseMove, p6);
            e->SwapHookOrigForTest(tas::addr::kHookSMhRenderMove, p9);
            tas::cli::g_host = nullptr;
            e->Shutdown();
        }
    } restoreGuard{ &eng, prevPadOrig, prevMouseOrig, prevRenderOrig };

    g_fcEnv               = FreeCamMockEnv{};
    g_fcEnv.sCam          = pSCam;
    g_fcEnv.cRenderScene  = pRenderScene;
    g_fcEnv.sKb           = pKb;
    g_fcEnv.propUnit      = pProp;

    // 2a. PAUSED [PLAY]: Mouse activeDevice preservation + pad right-stick/R3 surgical strip +
    //     Viewport[0] override during sMhRender::move + immediate restore + MoveLine mask54 restore (0 taint!)
    eng.SetEngineModeForTest(tas::EngineMode::Paused, /*paused=*/true, /*pausedFromRec=*/false, /*pausedFromPlay=*/true);
    eng.SetInActiveSimTickForTest(false);

    // Recorded session uses Gamepad (activeDevice = 0); moving mouse in FreeCam MUST keep activeDevice == 0!
    *reinterpret_cast<std::uint8_t*>(pKb + tas::addr::kOffKbActiveDeviceFlag) = 0U;
    g_fcEnv.mutateKbDevInMouse = true;
    g_fcEnv.injectRawDx        = 20;
    g_fcEnv.injectRawDy        = -12;
    g_fcEnv.injectRawWheel     = 120;
    tas::TasEngine::InvokeHookSMhMouseMoveForTest(pMouse);
    EXPECT(*reinterpret_cast<const std::uint8_t*>(pKb + tas::addr::kOffKbActiveDeviceFlag) == 0U,
           "FC(2a): Hook_SMhMouseMove must preserve [sMhKeyboard+0x2C20] activeDevice == 0");
    EXPECT(*reinterpret_cast<const std::int32_t*>(pMouse + tas::addr::kOffSMhMouseDeltaX) == 0 &&
           *reinterpret_cast<const std::int32_t*>(pMouse + tas::addr::kOffSMhMouseDelta2X) == 0,
           "FC(2a): idle/paused mouse deltas (+0xFC/+0x174) must be neutralized after raw sampling");

    // Physical pad has Left Stick + Y + Right Stick: non-injected paused tick must strip ONLY Right Stick & R3!
    const std::uintptr_t cPadMerged = pPad + tas::addr::kOffSMhPadMerged;
    *reinterpret_cast<std::uint32_t*>(cPadMerged + tas::addr::kOffCPadOn)   =
        tas::kPadBitY | 0x00F50000U; // 0x00050000 = L-stick dir, 0x00F00000 = R-stick dir
    *reinterpret_cast<std::uint32_t*>(cPadMerged + tas::addr::kOffCPadTrig) =
        tas::kPadBitY | 0x00F00000U;
    *reinterpret_cast<float*>(cPadMerged + tas::addr::kOffCPadLx) = 0.75f;
    *reinterpret_cast<float*>(cPadMerged + tas::addr::kOffCPadRx) = 0.65f;
    *reinterpret_cast<float*>(cPadMerged + tas::addr::kOffCPadRy) = -0.40f;
    tas::TasEngine::InvokeHookSMhPadMoveForTest(pPad);
    EXPECT(*reinterpret_cast<const float*>(cPadMerged + tas::addr::kOffCPadLx) == 0.75f &&
           (*reinterpret_cast<const std::uint32_t*>(cPadMerged + tas::addr::kOffCPadOn) & tas::kPadBitY) != 0U &&
           (*reinterpret_cast<const std::uint32_t*>(cPadMerged + tas::addr::kOffCPadOn) & 0x00050000U) == 0x00050000U,
           "FC(2a): surgical pad strip must leave Left Stick & face buttons intact");
    EXPECT(*reinterpret_cast<const float*>(cPadMerged + tas::addr::kOffCPadRx) == 0.0f &&
           *reinterpret_cast<const float*>(cPadMerged + tas::addr::kOffCPadRy) == 0.0f &&
           (*reinterpret_cast<const std::uint32_t*>(cPadMerged + tas::addr::kOffCPadOn) & 0x00F00000U) == 0U,
           "FC(2a): surgical pad strip must zero Right Stick analog & direction bits 20..23");

    // Run paused sMhRender::move where draw stamps 0x88 onto propUnit+0x54
    g_fcEnv.propDrawStampMask = 0x00000088U;
    tas::TasEngine::InvokeHookSMhRenderMoveForTest(pRender);
    EXPECT(eng.IsFreeCamDetached(), "FC(2a): FreeCam should be detached in PAUSED [PLAY]");
    EXPECT(!eng.IsFreeCamSimTainted(), "FC(2a): Paused FreeCam MUST NOT taint simulation (0-ULP clean)!");
    EXPECT(std::memcmp(g_fcEnv.observedView, origView, sizeof(origView)) != 0 &&
           std::fabs(g_fcEnv.observedInterpRate) < 1e-6f,
           "FC(2a): orig(sMhRender) must observe overridden FreeCam ViewMat & interpRate == 0.0f");
    // Immediately after Hook_SMhRenderMove returns, Viewport[0] & sCamera+0x44 & propUnit+0x54 MUST be restored!
    EXPECT(std::memcmp(fakeSCamera.data() + tas::addr::kOffVpViewMat, origView, sizeof(origView)) == 0 &&
           std::memcmp(fakeSCamera.data() + tas::addr::kOffVpPrevViewMat, origPrevView, sizeof(origPrevView)) == 0 &&
           std::fabs(*reinterpret_cast<const float*>(pSCam + tas::addr::kOffSCameraInterpRate) - 1.0f) < 1e-6f,
           "FC(2a): Viewport[0] +0xF0/+0x170 and sCamera+0x44 must be restored immediately on Hook_SMhRenderMove exit");
    EXPECT(*reinterpret_cast<const std::uint32_t*>(pProp + tas::addr::kOffUnitDrawnPassMask) == 0x00000013U,
           "FC(2a): Paused MoveLine cUnit+0x54 drawnPassMask must be restored back to 0x13 (got 0x%X)",
           *reinterpret_cast<const std::uint32_t*>(pProp + tas::addr::kOffUnitDrawnPassMask));

    // 2b. Active PLAYING tick with detached FreeCam -> latches freeCamSimTainted_, preserves active draw mask54,
    //     and R3 snaps back with cRenderScene+0x6BC = 1 camera cut while keeping taint latched!
    eng.SetEngineModeForTest(tas::EngineMode::Playing, /*paused=*/false, false, false);
    eng.SetInActiveSimTickForTest(true);
    g_fcEnv.propDrawStampMask = 0x00000040U;
    tas::TasEngine::InvokeHookSMhRenderMoveForTest(pRender);
    EXPECT(eng.IsFreeCamDetached() && eng.IsFreeCamSimTainted(),
           "FC(2b): Active-play detached FreeCam must latch IsFreeCamSimTainted() == true");
    EXPECT(*reinterpret_cast<const std::uint32_t*>(pProp + tas::addr::kOffUnitDrawnPassMask) == (0x13U | 0x40U),
           "FC(2b): Active-play tick must NOT roll back legitimate active-frame cUnit+0x54 updates");
    EXPECT(std::memcmp(fakeSCamera.data() + tas::addr::kOffVpViewMat, origView, sizeof(origView)) == 0,
           "FC(2b): Viewport[0] must still restore immediately after active-play Hook_SMhRenderMove");

    // Press physical R3 to snap back
    *reinterpret_cast<std::uint8_t*>(pRenderScene + tas::addr::kOffRenderSceneHistReset) = 0U;
    *reinterpret_cast<std::uint32_t*>(cPadMerged + tas::addr::kOffCPadOn) = tas::kPadBitR3;
    tas::TasEngine::InvokeHookSMhPadMoveForTest(pPad);
    g_fcEnv.propDrawStampMask = 0U;
    tas::TasEngine::InvokeHookSMhRenderMoveForTest(pRender);
    EXPECT(!eng.IsFreeCamDetached() && eng.IsFreeCamSimTainted(),
           "FC(2b): R3 snap-back clears detached state while preserving session freeCamSimTainted_");
    EXPECT(g_fcEnv.observedHistReset == 1U &&
           std::memcmp(g_fcEnv.observedView, origView, sizeof(origView)) == 0,
           "FC(2b): R3 snap-back must arm cRenderScene+0x6BC=1 camera cut and render original recorded ViewMat");
    eng.SetInActiveSimTickForTest(false);

    // 2c. Taint guards: TakeOverRecord, SaveStateSlot, RebaselineFp blocked; SaveTape preserves .fp.bin
    {
        g_cliCap71.english = true;
        g_cliCap71.lines.clear();
        EXPECT(!eng.TakeOverRecord(false, 1U), "FC(2c): TakeOverRecord must be rejected while simTainted");
        std::string slotMsg;
        EXPECT(!eng.SaveStateSlot(0U, "tainted", &slotMsg), "FC(2c): SaveStateSlot must be rejected while simTainted");
        EXPECT(!eng.RebaselineFp(), "FC(2c): RebaselineFp must be rejected while simTainted");
        EXPECT(!HasAnyNonAsciiByteInLines(g_cliCap71.lines),
               "FC(2c): English taint-rejection chat messages must contain 0 CJK/non-ASCII bytes");

        // Reset taint cleanly via Stop + drain
        (void)eng.Stop();
        eng.InvokeOnMainUpdateTimingForTest(pMain);
        EXPECT(!eng.IsFreeCamSimTainted(), "FC(2c): Stop must clear freeCamSimTainted_");

        tas::TasFrame frames2[2]{};
        frames2[0].flags     = tas::kTasFrameFlagHasPad0;
        frames2[0].pad[0].on = tas::kPadBitY;
        frames2[1]           = frames2[0];
        std::string editErr;
        EXPECT(eng.EditInsertFrames(0U, 2U, frames2, &editErr), "FC(2c): EditInsertFrames failed: %s", editErr.c_str());
        const std::string basePath = tasDir + "\\fc_guard";
        EXPECT(eng.SaveTape("fc_guard", nullptr, &editErr), "FC(2c): SaveTape queue failed");
        eng.InvokeOnMainUpdateTimingForTest(pMain);

        tas::TasDesyncFingerprint baselineFp[2]{};
        baselineFp[0].frame       = 0U;
        baselineFp[0].stateHash32 = 0xCAFEBABEU;
        baselineFp[1].frame       = 1U;
        baselineFp[1].stateHash32 = 0xDEADBEEFU;
        EXPECT(tas::SaveFingerprintsBin((basePath + ".fp.bin").c_str(), baselineFp, 2U, &editErr),
               "FC(2c): SaveFingerprintsBin baseline failed");

        // Load clean tape + .fp.bin, enter Playing, trigger taint, pause, add marker, SaveTape -> .fp.bin hash must stay 0xCAFEBABE!
        EXPECT(eng.LoadTape("fc_guard", nullptr, &editErr), "FC(2c): LoadTape queue failed");
        eng.InvokeOnMainUpdateTimingForTest(pMain);
        eng.SetEngineModeForTest(tas::EngineMode::Playing, false, false, false);
        eng.SetInActiveSimTickForTest(true);
        g_fcEnv.injectRawDx    = 0;
        g_fcEnv.injectRawDy    = 0;
        g_fcEnv.injectRawWheel = 120;
        tas::TasEngine::InvokeHookSMhMouseMoveForTest(pMouse);
        tas::TasEngine::InvokeHookSMhRenderMoveForTest(pRender);
        eng.SetInActiveSimTickForTest(false);
        EXPECT(eng.IsFreeCamSimTainted(), "FC(2c): expected taint before SaveTape test");

        eng.SetEngineModeForTest(tas::EngineMode::Paused, true, false, true);
        EXPECT(eng.AddOrUpdateMarker(1U, "cam_edit", &editErr), "FC(2c): AddOrUpdateMarker failed");
        EXPECT(eng.SaveTape("fc_guard", nullptr, &editErr), "FC(2c): SaveTape while tainted failed");
        eng.InvokeOnMainUpdateTimingForTest(pMain);

        std::vector<tas::TasDesyncFingerprint> diskFps;
        EXPECT(tas::LoadFingerprintsBin((basePath + ".fp.bin").c_str(), diskFps, &editErr) &&
               diskFps.size() == 2U && diskFps[0].stateHash32 == 0xCAFEBABEU,
               "FC(2c): SaveTape while tainted must preserve existing baseline .fp.bin untouched");

        // LoadTape clears taint
        EXPECT(eng.LoadTape("fc_guard", nullptr, &editErr), "FC(2c): reload fc_guard failed");
        eng.InvokeOnMainUpdateTimingForTest(pMain);
        EXPECT(!eng.IsFreeCamSimTainted() && !eng.IsFreeCamDetached(),
               "FC(2c): LoadTape must reset FreeCam transient state & clear taint");
    }

    // 2d. INI round-trip, bilingual CLI (EN 0-CJK vs ZH UTF-8), Studio IPC round-trip & SHM ABI stability
    {
        static_assert(sizeof(tas::TasIpcSetFreeCamReq) == 16U, "TasIpcSetFreeCamReq must be 16B");
        static_assert(tas::kTasHotkeyCount == 13U, "kTasHotkeyCount must be 13 with FreeCamReset");

        EXPECT(eng.SetFreeCamConfig(/*enable=*/0, /*pauseOnly=*/1, /*invertY=*/1,
                                    /*mouse=*/0.35f, /*stick=*/240.0f, /*zoom=*/1.25f,
                                    /*resetNow=*/true, /*persistIni=*/true),
               "FC(2d): SetFreeCamConfig persist failed");
        // Mutate in-memory without persist, then reload from INI and verify all 6 keys restored!
        (void)eng.SetFreeCamConfig(1, 0, 0, 0.12f, 160.0f, 1.12f, false, /*persistIni=*/false);
        eng.LoadConfigIniForTest();
        const tas::TasFreeCamConfig loadedCfg = eng.GetFreeCamConfig();
        EXPECT(!loadedCfg.enabled && loadedCfg.pauseOnly && loadedCfg.invertY &&
               std::fabs(loadedCfg.mouseSens - 0.35f) < 1e-3f &&
               std::fabs(loadedCfg.stickSens - 240.0f) < 1e-2f &&
               std::fabs(loadedCfg.zoomStep - 1.25f) < 1e-3f,
               "FC(2d): mhw_tas.ini round-trip mismatch for freecam_* keys");

        // Bilingual CLI verification: strict 0 non-ASCII/CJK bytes in English
        g_cliCap71.english = true;
        g_cliCap71.lines.clear();
        const char* kCmd1[] = { "freecam", "status" };
        const char* kCmd2[] = { "freecam", "on" };
        const char* kCmd3[] = { "freecam", "pause_only", "off" };
        const char* kCmd4[] = { "freecam", "invert_y", "off" };
        const char* kCmd5[] = { "freecam", "sens", "0.15", "180", "1.15" };
        const char* kCmd6[] = { "freecam", "reset" };
        const char* kCmd7[] = { "status" };
        const char* kCmd8[] = { "help" };
        tas::cli::Cmd_Tas(2, kCmd1, "", nullptr);
        tas::cli::Cmd_Tas(2, kCmd2, "", nullptr);
        tas::cli::Cmd_Tas(3, kCmd3, "", nullptr);
        tas::cli::Cmd_Tas(3, kCmd4, "", nullptr);
        tas::cli::Cmd_Tas(5, kCmd5, "", nullptr);
        tas::cli::Cmd_Tas(2, kCmd6, "", nullptr);
        tas::cli::Cmd_Tas(1, kCmd7, "", nullptr);
        tas::cli::Cmd_Tas(1, kCmd8, "", nullptr);
        std::string offender;
        EXPECT(!g_cliCap71.lines.empty() && !HasAnyNonAsciiByte(g_cliCap71.lines, &offender),
               "FC(2d): English CLI output contained non-ASCII/CJK bytes: %s", offender.c_str());

        // Chinese mode emits localized UTF-8
        g_cliCap71.english = false;
        g_cliCap71.lines.clear();
        tas::cli::Cmd_Tas(2, kCmd1, "", nullptr);
        EXPECT(!g_cliCap71.lines.empty() && HasAnyNonAsciiByteInLines(g_cliCap71.lines),
               "FC(2d): Chinese CLI output expected localized UTF-8 text");
        g_cliCap71.english = true;

        // Studio IPC SetFreeCam + SHM flags round-trip (pump main thread on worker while RPC runs!)
        if (eng.IsIpcRunning()) {
            std::atomic<bool> pumpStop{ false };
            std::thread pumpThr([&]() {
                while (!pumpStop.load(std::memory_order_acquire)) {
                    eng.OnHostMainThreadTick(1ULL);
                    ::Sleep(2);
                }
            });
            studio::StudioIpcClient client;
            const bool connected = client.Connect(static_cast<std::uint32_t>(::GetCurrentProcessId()));
            bool rpcOk = false;
            tas::TasShmBody shm{};
            bool shmOk = false;
            if (connected) {
                std::string msg;
                rpcOk = client.SetFreeCam(/*enableOpt=*/1, /*pauseOnlyOpt=*/1, /*invertYOpt=*/1,
                                          /*resetNow=*/true, 0.22f, 200.0f, 1.20f, &msg);
                for (int tries = 0; tries < 20 && !shmOk; ++tries) {
                    if (client.PollShm(shm) &&
                        studio::StudioIpcClient::IsFreeCamEnabled(shm) &&
                        studio::StudioIpcClient::IsFreeCamPauseOnly(shm) &&
                        studio::StudioIpcClient::IsFreeCamInvertY(shm)) {
                        shmOk = true;
                    } else {
                        ::Sleep(2);
                    }
                }
                client.Disconnect();
            }
            pumpStop.store(true, std::memory_order_release);
            pumpThr.join();
            EXPECT(connected && rpcOk && shmOk,
                   "FC(2d): StudioIpcClient::SetFreeCam + PollShm flags round-trip failed (conn=%d rpc=%d shm=%d)",
                   connected ? 1 : 0, rpcOk ? 1 : 0, shmOk ? 1 : 0);
        }

        // FreeCamReset hotkey trigger via OverlayUi -> enqueues SetFreeCam with resetNow=true
        (void)eng.DrainPendingCmdsForTest();
        eng.OverlayUi().InvokeHotkeyForTest(tas::TasHotkeyAction::FreeCamReset);
        const std::vector<tas::TasPendingCmd> cmds = eng.DrainPendingCmdsForTest();
        bool sawResetCmd = false;
        for (const auto& c : cmds) {
            if (c.kind == tas::TasPendingCmdKind::SetFreeCam) {
                int enO = -1, poO = -1, invO = -1;
                bool rstNow = false;
                tas::UnpackFreeCamPendingU32(c.argU32, enO, poO, invO, rstNow);
                if (rstNow && enO == -1 && poO == -1 && invO == -1) {
                    sawResetCmd = true;
                }
            }
        }
        EXPECT(sawResetCmd, "FC(2d): FreeCamReset hotkey must enqueue TasPendingCmdKind::SetFreeCam(resetNow=true)");
    }

    return true;
}

} // namespace

bool Test_FreeCamOrbitIsolationAndUi() {
    std::printf("[Test 71] Replay Free-Orbit Camera (Math, Viewport0 Isolation, Taint Guards, IPC & UI)...\n");
    if (!TestPart1_MathAndControllerStateMachine()) return false;
    if (!TestPart2_HooksViewportRestoreAndTaintLifecycle()) return false;
    std::printf("  [PASS] Replay Free-Orbit Camera verified.\n");
    return true;
}
