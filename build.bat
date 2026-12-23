@echo off
:: ============================================================================
:: Standalone Build Script for `rng_tas.dll` (MHW:I 15.23 MIRA v3.7 TAS Plugin)
:: Usage:
::   build.bat               -> Release build (build\rng_tas.dll, TAS_DEV_TOOLS=0)
::   build.bat --dev         -> Developer build (enables prof/probe/autoverify)
::   build.bat --deploy      -> Builds Release and copies to nativePC\plugins\mhw_rng\
::   build.bat --dev --deploy
:: ============================================================================
setlocal EnableDelayedExpansion

set "ROOT=%~dp0"
set "INCDIR=%ROOT%include"
set "SRCDIR=%ROOT%src"
set "HOOKDIR=%ROOT%third_party\mhw_hook"
set "OUTDIR=%ROOT%build"
if "%MHW_GAME_DIR%"=="" set "MHW_GAME_DIR=%ProgramFiles(x86)%\Steam\steamapps\common\Monster Hunter World"
set "GAME_PLUG_DIR=%MHW_GAME_DIR%\nativePC\plugins\mhw_rng"

set "USE_DEV=0"
set "DO_DEPLOY=0"
for %%A in (%*) do (
    if /I "%%~A"=="--dev" set "USE_DEV=1"
    if /I "%%~A"=="--deploy" set "DO_DEPLOY=1"
)

for %%H in (mhw_rng_api.h mhw_world_api.h mhw_1523_world.h mhw_rng_math.h mhw_crit_api.h mhw_thk_api.h betterinq_api.h mhw_overlay_api.h) do (
    if not exist "%INCDIR%\%%H" goto :run_sync
)
goto :have_sdk

:run_sync
if exist "%ROOT%sync_sdk.bat" (
    call "%ROOT%sync_sdk.bat"
    if errorlevel 1 exit /b 1
)

:have_sdk
for %%H in (mhw_rng_api.h mhw_world_api.h mhw_1523_world.h mhw_rng_math.h mhw_crit_api.h mhw_thk_api.h betterinq_api.h mhw_overlay_api.h) do (
    if not exist "%INCDIR%\%%H" (
        echo ERROR: Missing "%INCDIR%\%%H". Run sync_sdk.bat first.
        exit /b 1
    )
)

where cl.exe >nul 2>&1
if not errorlevel 1 (
    cl.exe 2>&1 | findstr /I "x64" >nul 2>&1
    if not errorlevel 1 goto :have_cl
)

set "VSDIR="
if exist "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" (
    for /f "usebackq tokens=*" %%I in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%I"
)
if "%VSDIR%"=="" if exist "%ProgramFiles%\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" (
    set "VSDIR=%ProgramFiles%\Microsoft Visual Studio\2022\Community"
)
if "%VSDIR%"=="" (
    echo ERROR: MSVC x64 toolchain not found.
    exit /b 1
)
if not exist "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" (
    echo ERROR: vcvars64.bat not found under "%VSDIR%".
    exit /b 1
)
set "VSCMD_SKIP_SENDTELEMETRY=1"
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 (
    echo ERROR: vcvars64.bat failed.
    exit /b 1
)
cl.exe 2>&1 | findstr /I "x64" >nul 2>&1
if errorlevel 1 (
    echo ERROR: cl.exe after vcvars64.bat is not x64.
    exit /b 1
)

:have_cl
if not exist "%OUTDIR%" mkdir "%OUTDIR%"

set "EXTRA_DEFS="
set "OBJ_SUB=obj_rel"
set "BUILD_LABEL=Release"
if "%USE_DEV%"=="1" (
    set "EXTRA_DEFS=/D TAS_ENABLE_DEV_TOOLS"
    set "OBJ_SUB=obj_dev"
    set "BUILD_LABEL=Dev"
)
set "OBJDIR=%OUTDIR%\%OBJ_SUB%"
if not exist "%OBJDIR%" mkdir "%OBJDIR%"

echo ===== Building rng_tas.dll (%BUILD_LABEL%) =====
cl.exe /nologo /std:c++17 /O2 /GL /GR- /MP ^
    /W4 /WX- /EHsc /MT ^
    /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "_USRDLL" /D "NOMINMAX" %EXTRA_DEFS% ^
    /utf-8 ^
    /I "%INCDIR%" ^
    /I "%SRCDIR%" ^
    /I "%HOOKDIR%\include" ^
    "%SRCDIR%\*.cpp" ^
    "%SRCDIR%\dev\tas_profiler_report.cpp" ^
    "%SRCDIR%\state_runtime\*.cpp" ^
    "%HOOKDIR%\src\memory.cpp" ^
    "%HOOKDIR%\src\detour.cpp" ^
    /Fe:"%OUTDIR%\rng_tas.dll" ^
    /Fo:"%OBJDIR%\\" ^
    /LD ^
    /link kernel32.lib /OPT:REF /OPT:ICF ^
    /OUT:"%OUTDIR%\rng_tas.dll"
if errorlevel 1 exit /b 1

echo [OK] Built "%OUTDIR%\rng_tas.dll" (%BUILD_LABEL%)

if exist "%ROOT%boot\build_boot.bat" (
    call "%ROOT%boot\build_boot.bat"
    if errorlevel 1 exit /b 1
)

if "%DO_DEPLOY%"=="1" (
    if not exist "%GAME_PLUG_DIR%" mkdir "%GAME_PLUG_DIR%"
    copy /y "%OUTDIR%\rng_tas.dll" "%GAME_PLUG_DIR%\rng_tas.dll" >nul
    if errorlevel 1 (
        echo ERROR: Failed copying to "%GAME_PLUG_DIR%\rng_tas.dll"
        exit /b 1
    )
    echo [OK] Deployed to "%GAME_PLUG_DIR%\rng_tas.dll" ^(type `$rng reload tas` in game^)
    if exist "%OUTDIR%\mhw_tas_boot.dll" (
        if not exist "%MHW_GAME_DIR%\nativePC\plugins" mkdir "%MHW_GAME_DIR%\nativePC\plugins"
        copy /y "%OUTDIR%\mhw_tas_boot.dll" "%MHW_GAME_DIR%\nativePC\plugins\mhw_tas_boot.dll" >nul 2>&1
        if errorlevel 1 (
            echo [WARN] Skipped "%MHW_GAME_DIR%\nativePC\plugins\mhw_tas_boot.dll" ^(in use by running game; rng_tas.dll deployed OK for hot-reload^)
        ) else (
            echo [OK] Deployed to "%MHW_GAME_DIR%\nativePC\plugins\mhw_tas_boot.dll"
        )
    )
)

exit /b 0
