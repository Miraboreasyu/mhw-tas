@echo off
:: ============================================================================
:: Standalone Build Script for `mhw_tas_studio.exe` (Dear ImGui + Win32/DX11)
:: Usage:
::   studio\build_studio.bat   -> builds build\mhw_tas_studio.exe
:: ============================================================================
setlocal

set "STUDIODIR=%~dp0"
set "ROOT=%STUDIODIR%.."
set "SRCDIR=%ROOT%\src"
set "INCDIR=%ROOT%\include"
set "STSRC=%STUDIODIR%src"
set "IMGUI=%STUDIODIR%third_party\imgui"
set "OUTDIR=%ROOT%\build"
set "OBJ=%OUTDIR%\studio_obj"

if not exist "%IMGUI%\imgui.h" (
    echo ERROR: Missing Dear ImGui headers under "%IMGUI%".
    exit /b 1
)

where cl.exe >nul 2>&1
if not errorlevel 1 goto :have_cl

set "VSDIR="
if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" (
    for /f "usebackq tokens=*" %%I in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%I"
)
if "%VSDIR%"=="" if exist "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" (
    set "VSDIR=C:\Program Files\Microsoft Visual Studio\2022\Community"
)
if "%VSDIR%"=="" (
    echo ERROR: MSVC x64 toolchain not found.
    exit /b 1
)
set "VSCMD_SKIP_SENDTELEMETRY=1"
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1

:have_cl
if not exist "%OUTDIR%" mkdir "%OUTDIR%"
if not exist "%OBJ%" mkdir "%OBJ%"

echo ===== Building mhw_tas_studio.exe =====
cl.exe /nologo /std:c++17 /O2 /MP /GR- ^
    /W3 /EHsc /MT /utf-8 ^
    /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "NOMINMAX" /D "IMGUI_DISABLE_OBSOLETE_FUNCTIONS" ^
    /I "%STSRC%" ^
    /I "%SRCDIR%" ^
    /I "%INCDIR%" ^
    /I "%IMGUI%" ^
    /I "%IMGUI%\backends" ^
    "%IMGUI%\imgui.cpp" ^
    "%IMGUI%\imgui_draw.cpp" ^
    "%IMGUI%\imgui_tables.cpp" ^
    "%IMGUI%\imgui_widgets.cpp" ^
    "%IMGUI%\backends\imgui_impl_win32.cpp" ^
    "%IMGUI%\backends\imgui_impl_dx11.cpp" ^
    "%SRCDIR%\tas_tape.cpp" ^
    "%SRCDIR%\tas_telemetry.cpp" ^
    "%STSRC%\studio_ipc_client.cpp" ^
    "%STSRC%\studio_app.cpp" ^
    "%STSRC%\studio_main.cpp" ^
    /Fe:"%OUTDIR%\mhw_tas_studio.exe" ^
    /Fo:"%OBJ%\\" ^
    /link /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF ^
          d3d11.lib dxgi.lib d3dcompiler.lib user32.lib gdi32.lib shell32.lib kernel32.lib ^
    /OUT:"%OUTDIR%\mhw_tas_studio.exe"
if errorlevel 1 exit /b 1

echo [OK] Built "%OUTDIR%\mhw_tas_studio.exe"
exit /b 0
