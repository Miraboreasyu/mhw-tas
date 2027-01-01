@echo off
:: ============================================================================
:: Offline Verification & Unit Test Runner for `mods\mhw_tas`
:: Verifies ALL 29 15.23 hook prologues against `text_1523.bin` (when MHW_TEXT_BIN
:: is set; skips binary check cleanly otherwise), POD sizes, PagedFrameBuffer,
:: `.mtas` v1 round-trip, `.fp.bin` desync classification, `tas_hook`,
:: BetterINQ client, `TasEngine`, FF-MT, Render-Skip, and v1.0.0 regressions.
:: ============================================================================
setlocal

set "ROOT=%~dp0"
set "SRCDIR=%ROOT%src"
set "INCDIR=%ROOT%include"
set "HOOKDIR=%ROOT%third_party\mhw_hook"
set "OUTDIR=%ROOT%build"
set "OBJ=%OUTDIR%\test_obj"

for %%H in (mhw_rng_api.h mhw_world_api.h mhw_1523_world.h mhw_rng_math.h mhw_thk_api.h mhw_crit_api.h betterinq_api.h mhw_overlay_api.h) do (
    if not exist "%INCDIR%\%%H" goto :run_sync
)
goto :have_sdk

:run_sync
if exist "%ROOT%sync_sdk.bat" (
    call "%ROOT%sync_sdk.bat"
    if errorlevel 1 exit /b 1
)

:have_sdk
for %%H in (mhw_rng_api.h mhw_world_api.h mhw_1523_world.h mhw_rng_math.h mhw_thk_api.h mhw_crit_api.h betterinq_api.h mhw_overlay_api.h) do (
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
if not exist "%OBJ%" mkdir "%OBJ%"

echo ===== Building test_tas_offline.exe =====
cl.exe /nologo /std:c++17 /O2 /MP /W4 /WX- /EHsc /MT /utf-8 ^
    /D "WIN32" /D "NDEBUG" /D "NOMINMAX" /D "TAS_UNIT_TESTS" /D "TAS_ENABLE_DEV_TOOLS" ^
    /I "%SRCDIR%" /I "%INCDIR%" /I "%HOOKDIR%\include" /I "%ROOT%studio\src" /I "%ROOT%tests" ^
    "%ROOT%tests\test_main.cpp" ^
    "%ROOT%tests\test_common_stubs.cpp" ^
    "%ROOT%tests\test_t52_helpers.cpp" ^
    "%ROOT%tests\test_v100_regressions.cpp" ^
    "%ROOT%tests\test_suite_*.cpp" ^
    "%SRCDIR%\tas_betterinq.cpp" ^
    "%SRCDIR%\tas_cli_*.cpp" ^
    "%SRCDIR%\tas_equip_scratch.cpp" ^
    "%SRCDIR%\tas_freecam.cpp" ^
    "%SRCDIR%\tas_hook.cpp" ^
    "%SRCDIR%\tas_ipc.cpp" ^
    "%SRCDIR%\tas_overlay_*.cpp" ^
    "%SRCDIR%\tas_engine_*.cpp" ^
    "%SRCDIR%\tas_mem_*.cpp" ^
    "%SRCDIR%\tas_rewind_*.cpp" ^
    "%SRCDIR%\tas_tape_*.cpp" ^
    "%SRCDIR%\tas_telemetry_*.cpp" ^
    "%SRCDIR%\dev\tas_profiler_report.cpp" ^
    "%SRCDIR%\state_runtime\*.cpp" ^
    "%HOOKDIR%\src\memory.cpp" ^
    "%HOOKDIR%\src\detour.cpp" ^
    "%ROOT%studio\src\studio_ipc_client.cpp" ^
    /Fe:"%OUTDIR%\test_tas_offline.exe" ^
    /Fo:"%OBJ%\\" ^
    /link kernel32.lib
if errorlevel 1 exit /b 1

echo ===== Running test_tas_offline.exe =====
pushd "%ROOT%"
"%OUTDIR%\test_tas_offline.exe" %*
set "TEST_EC=%ERRORLEVEL%"
popd
exit /b %TEST_EC%
