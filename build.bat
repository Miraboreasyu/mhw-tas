@echo off
:: ============================================================================
:: Standalone Build Script for `rng_tas.dll` (MHW:I 15.23 MIRA v3.5 TAS Plugin)
:: Usage:
::   build.bat             -> builds build\rng_tas.dll
::   build.bat --deploy    -> builds and copies to MHW nativePC\plugins\mhw_rng\
:: ============================================================================
setlocal

set "ROOT=%~dp0"
set "INCDIR=%ROOT%include"
set "SRCDIR=%ROOT%src"
set "OUTDIR=%ROOT%build"
if "%MHW_GAME_DIR%"=="" set "MHW_GAME_DIR=C:\Program Files (x86)\Steam\steamapps\common\Monster Hunter World"
set "GAME_PLUG_DIR=%MHW_GAME_DIR%\nativePC\plugins\mhw_rng"

if not exist "%INCDIR%\mhw_rng_api.h" goto :run_sync
if not exist "%INCDIR%\mhw_world_api.h" goto :run_sync
if not exist "%INCDIR%\mhw_1523_world.h" goto :run_sync
if not exist "%INCDIR%\mhw_rng_math.h" goto :run_sync
if not exist "%INCDIR%\betterinq_api.h" goto :run_sync
goto :have_sdk

:run_sync
if exist "%ROOT%sync_sdk.bat" (
    call "%ROOT%sync_sdk.bat"
    if errorlevel 1 exit /b 1
)

:have_sdk
for %%H in (mhw_rng_api.h mhw_world_api.h mhw_1523_world.h mhw_rng_math.h betterinq_api.h) do (
    if not exist "%INCDIR%\%%H" (
        echo ERROR: Missing "%INCDIR%\%%H". Run sync_sdk.bat first.
        exit /b 1
    )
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

echo ===== Building rng_tas.dll =====
cl.exe /nologo /std:c++17 /O2 /GL /GR- ^
    /W4 /WX- /EHsc /MT ^
    /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "_USRDLL" /D "NOMINMAX" ^
    /utf-8 ^
    /I "%INCDIR%" ^
    /I "%SRCDIR%" ^
    "%SRCDIR%\tas_hook.cpp" ^
    "%SRCDIR%\tas_telemetry.cpp" ^
    "%SRCDIR%\tas_betterinq.cpp" ^
    "%SRCDIR%\tas_tape.cpp" ^
    "%SRCDIR%\tas_ipc.cpp" ^
    "%SRCDIR%\tas_engine.cpp" ^
    "%SRCDIR%\plugin_main.cpp" ^
    /Fe:"%OUTDIR%\rng_tas.dll" ^
    /Fo:"%OUTDIR%\\" ^
    /LD ^
    /link kernel32.lib /OPT:REF /OPT:ICF ^
    /OUT:"%OUTDIR%\rng_tas.dll"
if errorlevel 1 exit /b 1

echo [OK] Built "%OUTDIR%\rng_tas.dll"

if /I "%~1"=="--deploy" (
    if not exist "%GAME_PLUG_DIR%" mkdir "%GAME_PLUG_DIR%"
    copy /y "%OUTDIR%\rng_tas.dll" "%GAME_PLUG_DIR%\rng_tas.dll" >nul
    if errorlevel 1 (
        echo ERROR: Failed copying to "%GAME_PLUG_DIR%\rng_tas.dll"
        exit /b 1
    )
    echo [OK] Deployed to "%GAME_PLUG_DIR%\rng_tas.dll" ^(type `$rng reload tas` in game^)
)

exit /b 0
