@echo off
setlocal EnableExtensions DisableDelayedExpansion

rem ============================================================================
rem  MHW:I 15.23 One-Click Unattended Full Verify (Step 1 .fp.bin + Step 2 1x vs TURBO)
rem  Note: autoverify.ini automation requires `build.bat --dev` (TAS_DEV_TOOLS=1).
rem  Usage:
rem    run_full_verify.bat <tape> [trials=2] [off|compare|all] [quest_id=0|noexit] [noexit]
rem  Examples:
rem    run_full_verify.bat my_tape
rem    run_full_verify.bat my_tape 2 compare
rem    run_full_verify.bat my_tape 2 compare noexit
rem    run_full_verify.bat my_tape 2 compare 66845 noexit
rem ============================================================================

if /I not "%~1"=="--check-ref" goto :check_help
shift

:check_help
if "%~1"=="" goto :usage
if /I "%~1"=="--help" goto :usage_ok
if /I "%~1"=="-h" goto :usage_ok
if "%~1"=="/?" goto :usage_ok

rem Capture script dir and raw arguments while delayed expansion is disabled so literal `!` is preserved
set "SCRIPT_DIR=%~dp0"
set "RAW_1=%~1"
set "RAW_2=%~2"
set "RAW_3=%~3"
set "RAW_4=%~4"
set "RAW_5=%~5"
set "RAW_6=%~6"

setlocal EnableDelayedExpansion

if not "!RAW_6!"=="" (
    echo [ERROR] Unexpected extra argument "!RAW_6!".
    exit /b 2
)

rem Zero-pipe token pre-validation before delegating via `call` (prevents call double-expansion / metacharacter injection)
for %%I in (1 2 3 4 5) do (
    set "VAL=!RAW_%%I!"
    if defined VAL (
        set "CHK=!VAL!"
        for %%C in (a b c d e f g h i j k l m n o p q r s t u v w x y z 0 1 2 3 4 5 6 7 8 9 _ - .) do (
            if defined CHK set "CHK=!CHK:%%C=!"
        )
        if defined CHK (
            echo [ERROR] Invalid characters in argument %%I: "!VAL!"
            exit /b 2
        )
    )
)

set "ARG_TAPE=!RAW_1!"
set "ARG_TRIALS=!RAW_2!"
if "!ARG_TRIALS!"=="" set "ARG_TRIALS=2"
set "ARG_FF=!RAW_3!"
if "!ARG_FF!"=="" set "ARG_FF=compare"

if "!RAW_4!"=="" (
    call "!SCRIPT_DIR!run_verify.bat" --check-ref "!ARG_TAPE!" "!ARG_TRIALS!" "!ARG_FF!"
) else if "!RAW_5!"=="" (
    call "!SCRIPT_DIR!run_verify.bat" --check-ref "!ARG_TAPE!" "!ARG_TRIALS!" "!ARG_FF!" "!RAW_4!"
) else (
    call "!SCRIPT_DIR!run_verify.bat" --check-ref "!ARG_TAPE!" "!ARG_TRIALS!" "!ARG_FF!" "!RAW_4!" "!RAW_5!"
)
set "RC=!ERRORLEVEL!"
exit /b !RC!

:usage_ok
echo Usage: run_full_verify.bat ^<tape^> [trials=2] [off^|compare^|all] [quest_id=0^|noexit] [noexit]
echo Runs both Step 1 ^(RECORD vs PLAY .fp.bin^) and Step 2 ^(1x vs TURBO verify^) in one unattended pass ^(requires --dev build^).
echo Examples:
echo   run_full_verify.bat my_tape
echo   run_full_verify.bat my_tape 2 compare noexit
exit /b 0

:usage
echo Usage: run_full_verify.bat ^<tape^> [trials=2] [off^|compare^|all] [quest_id=0^|noexit] [noexit]
echo Runs both Step 1 ^(RECORD vs PLAY .fp.bin^) and Step 2 ^(1x vs TURBO verify^) in one unattended pass ^(requires --dev build^).
echo Examples:
echo   run_full_verify.bat my_tape
echo   run_full_verify.bat my_tape 2 compare noexit
exit /b 2
