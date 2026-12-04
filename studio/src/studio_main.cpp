// ============================================================================
//  MHW:I 15.23 Standalone TAS Studio — Win32 + DirectX 11 Entrypoint
//  Supports interactive GUI mode and automated `--smoke-test` self-check:
//    mhw_tas_studio.exe [--pid <pid>] [--suffix <str>] [--tape <path>] [--smoke-test]
// ============================================================================
#include "studio_app.h"
#include "tas_config_macros.h"

#define TAS_WIDE_IMPL_(s) L##s
#define TAS_WIDE_(s) TAS_WIDE_IMPL_(s)

#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <shellapi.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

ID3D11Device*           g_pd3dDevice           = nullptr;
ID3D11DeviceContext*    g_pd3dDeviceContext    = nullptr;
IDXGISwapChain*         g_pSwapChain           = nullptr;
ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;
bool                    g_swapChainOccluded    = false;
UINT                    g_resizeWidth          = 0U;
UINT                    g_resizeHeight         = 0U;

void CreateRenderTarget() {
    ID3D11Texture2D* pBackBuffer = nullptr;
    if (SUCCEEDED(g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer))) && pBackBuffer) {
        g_pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &g_mainRenderTargetView);
        pBackBuffer->Release();
    }
}

void CleanupRenderTarget() {
    if (g_mainRenderTargetView) {
        g_mainRenderTargetView->Release();
        g_mainRenderTargetView = nullptr;
    }
}

bool CreateDeviceD3D(HWND hWnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount                        = 2U;
    sd.BufferDesc.Width                   = 0U;
    sd.BufferDesc.Height                  = 0U;
    sd.BufferDesc.Format                  = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator   = 60U;
    sd.BufferDesc.RefreshRate.Denominator = 1U;
    sd.Flags                              = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage                        = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow                       = hWnd;
    sd.SampleDesc.Count                   = 1U;
    sd.SampleDesc.Quality                 = 0U;
    sd.Windowed                           = TRUE;
    sd.SwapEffect                         = DXGI_SWAP_EFFECT_DISCARD;

    const UINT createDeviceFlags = 0U;
    D3D_FEATURE_LEVEL featureLevel{};
    const D3D_FEATURE_LEVEL featureLevelArray[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };

    HRESULT res = ::D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, createDeviceFlags,
        featureLevelArray, 2U, D3D11_SDK_VERSION, &sd,
        &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    if (FAILED(res)) {
        res = ::D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, createDeviceFlags,
            featureLevelArray, 2U, D3D11_SDK_VERSION, &sd,
            &g_pSwapChain, &g_pd3dDevice, &featureLevel, &g_pd3dDeviceContext);
    }
    if (FAILED(res)) return false;

    CreateRenderTarget();
    return true;
}

void CleanupDeviceD3D() {
    CleanupRenderTarget();
    if (g_pSwapChain)        { g_pSwapChain->Release();        g_pSwapChain        = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice)        { g_pd3dDevice->Release();        g_pd3dDevice        = nullptr; }
}

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) {
        return 1;
    }
    switch (msg) {
        case WM_SIZE:
            if (wParam == SIZE_MINIMIZED) return 0;
            g_resizeWidth  = static_cast<UINT>(LOWORD(lParam));
            g_resizeHeight = static_cast<UINT>(HIWORD(lParam));
            return 0;
        case WM_SYSCOMMAND:
            if ((wParam & 0xFFF0U) == SC_KEYMENU) return 0;
            break;
        case WM_DESTROY:
            ::PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}

std::string WideToCodePage(const wchar_t* ws, UINT cp) {
    if (!ws || ws[0] == L'\0') return std::string();
    const int need = ::WideCharToMultiByte(cp, 0U, ws, -1, nullptr, 0, nullptr, nullptr);
    if (need <= 1) return std::string();
    std::string out(static_cast<std::size_t>(need - 1), '\0');
    ::WideCharToMultiByte(cp, 0U, ws, -1, out.data(), need, nullptr, nullptr);
    return out;
}

void LoadFontsWithCjkFallback(ImGuiIO& io, float dpiScale) {
    const float fontPx = 16.0f * dpiScale;
    wchar_t winDir[MAX_PATH]{};
    const UINT n = ::GetWindowsDirectoryW(winDir, MAX_PATH);
    if (n > 0U && n < MAX_PATH - 32U) {
        const std::wstring fontsDir = std::wstring(winDir) + L"\\Fonts\\";
        const wchar_t* cjkCandidates[] = { L"msyh.ttc", L"msyh.ttf", L"simhei.ttf", L"segoeui.ttf" };
        for (const wchar_t* fname : cjkCandidates) {
            const std::wstring fullW = fontsDir + fname;
            const DWORD attr = ::GetFileAttributesW(fullW.c_str());
            if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0U) {
                const ImWchar* ranges = (std::wcscmp(fname, L"segoeui.ttf") == 0)
                    ? io.Fonts->GetGlyphRangesDefault()
                    : io.Fonts->GetGlyphRangesChineseSimplifiedCommon();
                const std::string fullUtf8 = WideToCodePage(fullW.c_str(), CP_UTF8);
                if (!fullUtf8.empty() &&
                    io.Fonts->AddFontFromFileTTF(fullUtf8.c_str(), fontPx, nullptr, ranges) != nullptr) {
                    return;
                }
            }
        }
    }
    io.Fonts->AddFontDefault();
}

void ApplyStudioDarkTheme(float dpiScale) {
    ImGui::StyleColorsDark();
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding    = 4.0f;
    st.FrameRounding     = 3.0f;
    st.GrabRounding      = 3.0f;
    st.TabRounding       = 3.0f;
    st.ScrollbarRounding = 3.0f;
    st.WindowBorderSize  = 1.0f;
    st.FrameBorderSize   = 0.0f;
    st.Colors[ImGuiCol_WindowBg]         = ImVec4(0.09f, 0.10f, 0.12f, 1.00f);
    st.Colors[ImGuiCol_Header]           = ImVec4(0.18f, 0.28f, 0.42f, 0.85f);
    st.Colors[ImGuiCol_HeaderHovered]    = ImVec4(0.24f, 0.38f, 0.58f, 0.95f);
    st.Colors[ImGuiCol_Tab]              = ImVec4(0.14f, 0.16f, 0.20f, 1.00f);
    st.Colors[ImGuiCol_TabSelected]      = ImVec4(0.22f, 0.35f, 0.52f, 1.00f);
    st.Colors[ImGuiCol_TitleBgActive]    = ImVec4(0.14f, 0.20f, 0.30f, 1.00f);
    if (dpiScale > 1.01f) {
        st.ScaleAllSizes(dpiScale);
    }
}

} // namespace

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int nCmdShow) {
    bool          smokeTest     = false;
    std::uint32_t attachPid     = 0U;
    std::string   attachSuffix;
    std::string   initialTape;

    int argc = 0;
    LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            const std::string arg = WideToCodePage(argv[i], CP_UTF8);
            if (arg == "--smoke-test") {
                smokeTest = true;
            } else if (arg == "--pid" && i + 1 < argc) {
                attachPid = static_cast<std::uint32_t>(std::strtoul(WideToCodePage(argv[++i], CP_UTF8).c_str(), nullptr, 10));
            } else if (arg == "--suffix" && i + 1 < argc) {
                attachSuffix = WideToCodePage(argv[++i], CP_ACP);
            } else if (arg == "--tape" && i + 1 < argc) {
                initialTape = WideToCodePage(argv[++i], CP_UTF8);
            }
        }
        ::LocalFree(argv);
    }

    ImGui_ImplWin32_EnableDpiAwareness();

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_CLASSDC;
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInstance;
    wc.lpszClassName = L"MhwTasStudioWindowClass";
    ::RegisterClassExW(&wc);

    const DWORD winStyle = WS_OVERLAPPEDWINDOW;
    HWND hwnd = ::CreateWindowW(
        wc.lpszClassName,
        L"MHW:I 15.23 TAS Studio v" TAS_WIDE_(TAS_STUDIO_VERSION_STR),
        winStyle,
        CW_USEDEFAULT, CW_USEDEFAULT,
        1600, 960,
        nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) {
        ::UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 1;
    }

    if (!CreateDeviceD3D(hwnd)) {
        CleanupDeviceD3D();
        ::DestroyWindow(hwnd);
        ::UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return 2;
    }

    if (!smokeTest) {
        ::ShowWindow(hwnd, (nCmdShow == SW_HIDE) ? SW_SHOWDEFAULT : nCmdShow);
        ::UpdateWindow(hwnd);
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    // Keep ImGuiConfigFlags_NavEnableKeyboard disabled: Studio handles Space/F/G/H/Backspace/F5..F9
    // directly in HandleHotkeys(), so Dear ImGui NavActivate must never dual-trigger toolbar buttons.
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    if (smokeTest) {
        io.IniFilename = nullptr; // Never pollute workspace with imgui.ini during smoke test
    }

    const float dpiScale = ImGui_ImplWin32_GetDpiScaleForHwnd(hwnd);
    ApplyStudioDarkTheme(dpiScale);
    LoadFontsWithCjkFallback(io, dpiScale);

    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

    studio::TasStudioApp app;
    app.SetStartupOptions(attachPid,
                          attachSuffix.empty() ? nullptr : attachSuffix.c_str(),
                          initialTape.empty() ? nullptr : initialTape.c_str());
    app.Init();

    const float clearColor[4] = { 0.08f, 0.09f, 0.11f, 1.00f };
    int smokeFrames = 0;
    bool done = false;

    while (!done) {
        MSG msg{};
        while (::PeekMessageW(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done) break;

        if (!smokeTest && g_swapChainOccluded && g_pSwapChain->Present(0U, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED) {
            ::Sleep(16U);
            continue;
        }
        g_swapChainOccluded = false;

        if (g_resizeWidth != 0U && g_resizeHeight != 0U) {
            CleanupRenderTarget();
            g_pSwapChain->ResizeBuffers(0U, g_resizeWidth, g_resizeHeight, DXGI_FORMAT_UNKNOWN, 0U);
            g_resizeWidth  = 0U;
            g_resizeHeight = 0U;
            CreateRenderTarget();
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        app.TickAndRender();

        ImGui::Render();
        if (g_mainRenderTargetView) {
            g_pd3dDeviceContext->OMSetRenderTargets(1U, &g_mainRenderTargetView, nullptr);
            g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clearColor);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        }

        const HRESULT hr = g_pSwapChain->Present(smokeTest ? 0U : 1U, 0U);
        g_swapChainOccluded = (hr == DXGI_STATUS_OCCLUDED);

        if (smokeTest && ++smokeFrames >= 5) {
            done = true;
        }
    }

    const int exitCode = (smokeTest && !initialTape.empty() && app.FrameCount() == 0U) ? 3 : 0;

    app.Shutdown();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDeviceD3D();
    ::DestroyWindow(hwnd);
    ::UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return exitCode;
}
