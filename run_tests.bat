@echo off
:: ============================================================================
:: Offline Verification & Unit Test Runner for `mods\mhw_tas`
:: Verifies ALL 7 15.23 hook prologues against `text_1523.bin`, POD sizes,
:: PagedFrameBuffer, `.mtas` v1 round-trip (incl. full 102-KBM + Mouse),
:: `.fp.bin` desync classification + field-level snapshot diff, `tas_hook`
:: synthetic 5B/6B/8B atomic install/quiescence-unpatch, BetterINQ client,
:: and `TasEngine` auto-save (`record->play`/`verify10`) + RNG TAKEOVER restore.
:: ============================================================================
setlocal

set "ROOT=%~dp0"
set "SRCDIR=%ROOT%src"
set "INCDIR=%ROOT%include"
set "OUTDIR=%ROOT%build"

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

echo ===== Building test_tas_offline.exe =====
cl.exe /nologo /std:c++17 /O2 /MP /W4 /WX- /EHsc /MT /utf-8 ^
    /D "WIN32" /D "NDEBUG" /D "NOMINMAX" ^
    /I "%SRCDIR%" /I "%INCDIR%" /I "%ROOT%studio\src" ^
    "%ROOT%tests\test_tas_offline.cpp" ^
    "%SRCDIR%\tas_hook.cpp" ^
    "%SRCDIR%\tas_telemetry.cpp" ^
    "%SRCDIR%\tas_betterinq.cpp" ^
    "%SRCDIR%\tas_tape.cpp" ^
    "%SRCDIR%\tas_ipc.cpp" ^
    "%SRCDIR%\tas_engine.cpp" ^
    "%ROOT%studio\src\studio_ipc_client.cpp" ^
    /Fe:"%OUTDIR%\test_tas_offline.exe" ^
    /Fo:"%OUTDIR%\\" ^
    /link kernel32.lib
if errorlevel 1 exit /b 1

echo ===== Running test_tas_offline.exe =====
pushd "%ROOT%"
"%OUTDIR%\test_tas_offline.exe" %*
set "TEST_EC=%ERRORLEVEL%"
popd
exit /b %TEST_EC%
