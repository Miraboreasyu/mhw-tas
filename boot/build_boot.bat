@echo off
:: ============================================================================
:: Standalone Build Script for `mhw_tas_boot.dll` (MHW:I 15.23 Pre-MtMain Boot DLL)
:: Zero CRT DLL dependency (KERNEL32.dll only, /MT), /W4 /WX
:: Output: ..\build\mhw_tas_boot.dll
:: ============================================================================
setlocal EnableDelayedExpansion

set "BOOTDIR=%~dp0"
if "%BOOTDIR:~-1%"=="\" set "BOOTDIR=%BOOTDIR:~0,-1%"
for %%I in ("%BOOTDIR%\..") do set "ROOT=%%~fI"
set "INCDIR=%ROOT%\include"
set "HOOKDIR=%ROOT%\third_party\mhw_hook"
set "OUTDIR=%ROOT%\build"
set "OBJDIR=%OUTDIR%\obj_boot"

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
set "VSCMD_SKIP_SENDTELEMETRY=1"
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
if errorlevel 1 (
    echo ERROR: vcvars64.bat failed.
    exit /b 1
)

:have_cl
if not exist "%OUTDIR%" mkdir "%OUTDIR%"
if not exist "%OBJDIR%" mkdir "%OBJDIR%"

echo ===== Building mhw_tas_boot.dll =====
cl.exe /nologo /std:c++17 /O2 /GL /GR- /MP ^
    /W4 /WX /EHsc /MT ^
    /D "WIN32" /D "NDEBUG" /D "_WINDOWS" /D "_USRDLL" /D "NOMINMAX" ^
    /utf-8 ^
    /I "%INCDIR%" ^
    /I "%BOOTDIR%" ^
    /I "%HOOKDIR%\include" ^
    "%BOOTDIR%\boot_hook.cpp" ^
    "%BOOTDIR%\boot_segregation.cpp" ^
    "%BOOTDIR%\boot_quarantine.cpp" ^
    "%BOOTDIR%\boot_main.cpp" ^
    "%HOOKDIR%\src\memory.cpp" ^
    /Fe:"%OUTDIR%\mhw_tas_boot.dll" ^
    /Fo:"%OBJDIR%\\" ^
    /LD ^
    /link kernel32.lib /OPT:REF /OPT:ICF ^
    /OUT:"%OUTDIR%\mhw_tas_boot.dll"
if errorlevel 1 exit /b 1

echo [OK] Built "%OUTDIR%\mhw_tas_boot.dll"
exit /b 0
