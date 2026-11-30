#pragma once
// ============================================================================
//  Shared Test 52 FF-MT State & Observer Helpers
// ============================================================================
#include "test_common.h"

struct Test52State {
    std::uintptr_t fakeExeBase             = 0U;
    std::uintptr_t fakeMain                = 0U;
    std::uintptr_t fakeUmbra               = 0U;
    std::uintptr_t fakeUnit                = 0U;
    std::uint32_t  obsRenderCC             = 0U;
    std::uint32_t  obsRenderD0             = 0U;
    std::uint32_t  obsShadowActive         = 0U;
    std::uint32_t  obsCameraActive         = 0U;
    std::uint32_t  obsSceneCC              = 0U;
    std::uint32_t  obsSceneD0              = 0U;
    std::uint32_t  obsSpeedTreeCC          = 0U;
    std::uintptr_t lastGuiEffectSelf       = 0U;
    std::uintptr_t lastGuiEffectCtx        = 0U;
    std::uint32_t  obsGuiEffectDepth0      = 0xFFFFFFFFU;
    std::uint32_t  guiEffectMode           = 0U;
    bool           raiseInScene            = false;
    bool           runTripwireTest         = false;
    bool           runRenderVfxTest        = false;
    bool           runRenderBadSrcTest     = false;
    bool           runSceneVfxTripTest     = false;
    bool           runSpeedTreeVfxTripTest = false;
    bool           tripwireMainOk          = false;
    bool           tripwireSnowOk          = false;
    bool           tripwireBadOk           = false;
    bool           tripwireDiagOk          = false;
    bool           guiEffectNestedOk       = false;
    bool           renderVfxExemptOk       = false;
    bool           renderVfxSehOk          = false;
    bool           renderVfxNoHookOk       = false;
    bool           renderVfxWrongSrcOk     = false;
    bool           sceneVfxTripOk          = false;
    bool           speedTreeVfxTripOk      = false;
    std::string    tripwireDiagStr{};
    MhwRngObserverFn regObsFn        = nullptr;
    void*            regObsUser      = nullptr;
    std::uint32_t    regObsRva       = 0xFFFFFFFFU;
    std::uint32_t    regObsMask      = 0xFFFFFFFFU;
    std::uint32_t    obsRegCount     = 0U;
    std::uint32_t    obsUnregCount   = 0U;
    std::uint32_t    obsRegFailCount = 0U;
    bool             failNextObsReg  = false;
};

extern Test52State g_t52;
MhwRngHookHandle __fastcall Mock_RegisterGlobalObserver52(MhwRngPluginId, std::uint32_t, std::uint32_t, MhwRngObserverFn, void*);
void __fastcall Mock_UnregisterGlobalObserver52(MhwRngPluginId, MhwRngHookHandle);
void __fastcall Observe_GuiObjEffectDraw52(std::uintptr_t, std::uintptr_t);
void __fastcall Observe_RenderMove52(std::uintptr_t);
std::uint8_t __fastcall Observe_UmbraShadow52(std::uintptr_t, std::uintptr_t, std::uintptr_t);
std::uint8_t __fastcall Observe_UmbraCamera52(std::uintptr_t, std::uintptr_t);
void __fastcall Observe_SceneMove52(std::uintptr_t);
void __fastcall Observe_SpeedTree52(std::uintptr_t);
