@echo off
setlocal EnableExtensions DisableDelayedExpansion

rem ============================================================================
rem  MHW:I 15.23 Unattended Determinism Verify Launcher (QoL 2, #138)
rem  Usage:
rem    run_verify.bat <tape> [trials=2] [off|compare|all] [quest_id=0|noexit] [noexit]
rem  Example:
rem    run_verify.bat p1_v2 2 compare
rem    run_verify.bat p1_v2 2 compare noexit
rem    run_verify.bat p1_smoke 3 all 66845
rem ============================================================================

if "%~1"=="" goto :usage
if /I "%~1"=="--help" goto :usage_ok
if /I "%~1"=="-h" goto :usage_ok
if "%~1"=="/?" goto :usage_ok

rem Capture raw arguments while delayed expansion is disabled so literal `!` is preserved
set "RAW_TAPE=%~1"
set "RAW_TRIALS=%~2"
set "RAW_FF=%~3"
set "RAW_ARG4=%~4"
set "RAW_ARG5=%~5"

setlocal EnableDelayedExpansion

set "TAPE=!RAW_TAPE!"
set "TRIALS=!RAW_TRIALS!"
if "!TRIALS!"=="" set "TRIALS=2"
set "FF_MODE=!RAW_FF!"
if "!FF_MODE!"=="" set "FF_MODE=compare"

set "QUEST_ID=0"
set "AUTO_EXIT=1"
if /I not "!RAW_ARG4!"=="noexit" goto :parse_arg4_qid
if not "!RAW_ARG5!"=="" (
    echo [ERROR] Unexpected extra argument after "noexit".
    exit /b 2
)
set "QUEST_ID=0"
set "AUTO_EXIT=0"
goto :args_parsed

:parse_arg4_qid
if not "!RAW_ARG4!"=="" set "QUEST_ID=!RAW_ARG4!"
if "!RAW_ARG5!"=="" goto :args_parsed
if /I "!RAW_ARG5!"=="noexit" (
    set "AUTO_EXIT=0"
    goto :args_parsed
)
if "!RAW_ARG5!"=="0" (
    set "AUTO_EXIT=0"
    goto :args_parsed
)
if /I "!RAW_ARG5!"=="exit" (
    set "AUTO_EXIT=1"
    goto :args_parsed
)
if "!RAW_ARG5!"=="1" (
    set "AUTO_EXIT=1"
    goto :args_parsed
)
echo [ERROR] Invalid 5th argument "!RAW_ARG5!" ^(expected: noexit ^| 0 ^| 1^).
exit /b 2

:args_parsed

rem 1. Strictly validate TAPE (zero-pipe whitelist: ^[A-Za-z0-9_.-]+$, <=64 chars, no leading/trailing '.', no '..', no Win32 device names)
if not "!TAPE:~64!"=="" (
    echo [ERROR] Tape name too long ^(max 64 characters^).
    exit /b 2
)
set "CHK=!TAPE!"
for %%C in (a b c d e f g h i j k l m n o p q r s t u v w x y z 0 1 2 3 4 5 6 7 8 9 _ - .) do (
    if defined CHK set "CHK=!CHK:%%C=!"
)
if defined CHK (
    echo [ERROR] Invalid tape name "!TAPE!" ^(allowed characters: A-Z, a-z, 0-9, _, -, .^).
    exit /b 2
)
if "!TAPE:~0,1!"=="." (
    echo [ERROR] Invalid tape name "!TAPE!" ^(cannot start with '.'^).
    exit /b 2
)
if "!TAPE:~-1!"=="." (
    echo [ERROR] Invalid tape name "!TAPE!" ^(cannot end with '.'^).
    exit /b 2
)
if not "!TAPE:..=!"=="!TAPE!" (
    echo [ERROR] Invalid tape name "!TAPE!" ^(cannot contain '..'^).
    exit /b 2
)
set "TAPE_STEM="
for /f "tokens=1 delims=." %%S in ("!TAPE!") do set "TAPE_STEM=%%S"
for %%D in (CON PRN AUX NUL COM1 COM2 COM3 COM4 COM5 COM6 COM7 COM8 COM9 LPT1 LPT2 LPT3 LPT4 LPT5 LPT6 LPT7 LPT8 LPT9) do (
    if /I "!TAPE_STEM!"=="%%D" (
        echo [ERROR] Invalid tape name "!TAPE!" ^(reserved Windows device name^).
        exit /b 2
    )
)

rem 2. Validate FF_MODE
if /I not "!FF_MODE!"=="off" if /I not "!FF_MODE!"=="compare" if /I not "!FF_MODE!"=="all" (
    echo [ERROR] Invalid ff mode "!FF_MODE!" ^(expected: off ^| compare ^| all^).
    exit /b 2
)

rem 3. Validate numeric TRIALS (strict base-10 integer 2..100, zero-pipe digit whitelist, no leading zero)
set "CHK=!TRIALS!"
for %%C in (0 1 2 3 4 5 6 7 8 9) do (
    if defined CHK set "CHK=!CHK:%%C=!"
)
if defined CHK (
    echo [ERROR] Invalid trials "!TRIALS!" ^(expected base-10 integer 2..100^).
    exit /b 2
)
if "!TRIALS:~0,1!"=="0" (
    echo [ERROR] Invalid trials "!TRIALS!" ^(expected base-10 integer 2..100 without leading zero^).
    exit /b 2
)
if not "!TRIALS:~3!"=="" (
    echo [ERROR] trials must be 2..100 ^(got !TRIALS!^).
    exit /b 2
)
set /a "TRIALS_NUM=!TRIALS!"
if !TRIALS_NUM! LSS 2 (
    echo [ERROR] trials must be 2..100 ^(got !TRIALS_NUM!^).
    exit /b 2
)
if !TRIALS_NUM! GTR 100 (
    echo [ERROR] trials must be 2..100 ^(got !TRIALS_NUM!^).
    exit /b 2
)

rem 4. Validate numeric QUEST_ID (strict base-10 non-negative integer, max 9 digits, no octal leading zero)
if "!QUEST_ID!"=="0" goto :quest_id_ok
set "CHK=!QUEST_ID!"
for %%C in (0 1 2 3 4 5 6 7 8 9) do (
    if defined CHK set "CHK=!CHK:%%C=!"
)
if defined CHK (
    echo [ERROR] Invalid quest_id "!QUEST_ID!" ^(expected base-10 integer ^>= 0, or "noexit"^).
    exit /b 2
)
if "!QUEST_ID:~0,1!"=="0" (
    echo [ERROR] Invalid quest_id "!QUEST_ID!" ^(leading zeros not allowed^).
    exit /b 2
)
if not "!QUEST_ID:~9!"=="" (
    echo [ERROR] quest_id out of range: "!QUEST_ID!".
    exit /b 2
)
:quest_id_ok

if "!MHW_GAME_DIR!"=="" set "MHW_GAME_DIR=C:\Program Files (x86)\Steam\steamapps\common\Monster Hunter World"
set "TAS_DIR=!MHW_GAME_DIR!\nativePC\plugins\mhw_rng\tas"
set "TAPE_FILE=!TAS_DIR!\!TAPE!.mtas"
set "JOB_FILE=!TAS_DIR!\autoverify.ini"
set "REPORT_FILE=!TAS_DIR!\verify10_report.txt"

if not exist "!TAPE_FILE!" (
    echo [ERROR] Tape not found: "!TAPE_FILE!"
    exit /b 2
)

rem Safety check: abort if MonsterHunterWorld.exe is already running
tasklist /FI "IMAGENAME eq MonsterHunterWorld.exe" /NH 2>nul | find /I "MonsterHunterWorld.exe" >nul
if not errorlevel 1 (
    echo [ERROR] MonsterHunterWorld.exe is already running. Close the game first before running unattended verify.
    exit /b 2
)

if exist "!REPORT_FILE!" del /f /q "!REPORT_FILE!" >nul 2>&1

echo [run_verify] Writing "!JOB_FILE!" ...
(
    echo # Generated by mods\mhw_tas\tools\run_verify.bat
    echo [autoverify]
    echo enabled = 1
    echo oneshot = 1
    echo tape = !TAPE!
    echo trials = !TRIALS_NUM!
    echo ff = !FF_MODE!
    echo quest_id = !QUEST_ID!
    echo auto_exit = !AUTO_EXIT!
    echo auto_skip_cg = 1
    echo ready_settle_ms = 1500
) > "!JOB_FILE!"
if errorlevel 1 (
    echo [ERROR] Failed to write "!JOB_FILE!".
    exit /b 2
)

echo [run_verify] Launching Monster Hunter: World via Steam ^(tape=!TAPE!, trials=!TRIALS_NUM!, ff=!FF_MODE!, qid=!QUEST_ID!, auto_exit=!AUTO_EXIT!^)...
start "" "steam://rungameid/582010"

rem 1. Wait for MonsterHunterWorld.exe to start (timeout: 180s)
set /a "WAIT_START=0"
:wait_for_start
tasklist /FI "IMAGENAME eq MonsterHunterWorld.exe" /NH 2>nul | find /I "MonsterHunterWorld.exe" >nul
if not errorlevel 1 goto :game_started
if !WAIT_START! GEQ 180 (
    echo [ERROR] Timed out waiting 180s for MonsterHunterWorld.exe to start. Disarming autoverify.ini...
    call :disarm_job
    exit /b 1
)
timeout /t 2 /nobreak >nul
set /a "WAIT_START+=2"
goto :wait_for_start

:game_started
echo [run_verify] MonsterHunterWorld.exe detected ^(after !WAIT_START!s^). Waiting for unattended verify ^& clean exit...

rem 2. Wait for MonsterHunterWorld.exe to exit (timeout: 900s = 15 min)
set /a "WAIT_RUN=0"
:wait_for_exit
tasklist /FI "IMAGENAME eq MonsterHunterWorld.exe" /NH 2>nul | find /I "MonsterHunterWorld.exe" >nul
if errorlevel 1 goto :game_exited
if !WAIT_RUN! GEQ 900 (
    echo [ERROR] Timed out after 900s waiting for MonsterHunterWorld.exe to exit. Disarming autoverify.ini...
    call :disarm_job
    exit /b 1
)
timeout /t 2 /nobreak >nul
set /a "WAIT_RUN+=2"
goto :wait_for_exit

:game_exited
echo [run_verify] MonsterHunterWorld.exe exited ^(after !WAIT_RUN!s^).
if not exist "!REPORT_FILE!" (
    echo [ERROR] Report file not found: "!REPORT_FILE!"
    exit /b 1
)

echo.
echo ==================== verify10_report.txt ====================
type "!REPORT_FILE!"
echo =============================================================
echo.

set "REP_STATUS="
set "REP_COMPLETED="
set "REP_TOTAL="
set "REP_PASSED="
for /f "tokens=1,2 delims==" %%A in ('findstr /B /I /C:"status =" /C:"trials_completed =" /C:"trials_passed =" "!REPORT_FILE!"') do (
    for /f "tokens=1" %%K in ("%%A") do (
        if /I "%%K"=="status" for /f "tokens=1" %%V in ("%%B") do set "REP_STATUS=%%V"
        if /I "%%K"=="trials_completed" for /f "tokens=1,2 delims=/" %%X in ("%%B") do (
            for /f "tokens=1" %%M in ("%%X") do set "REP_COMPLETED=%%M"
            for /f "tokens=1" %%N in ("%%Y") do set "REP_TOTAL=%%N"
        )
        if /I "%%K"=="trials_passed" for /f "tokens=1,2 delims=/" %%X in ("%%B") do (
            for /f "tokens=1" %%M in ("%%X") do set "REP_PASSED=%%M"
        )
    )
)

if /I not "!REP_STATUS!"=="COMPLETE" (
    echo [FAIL] Verification did not complete cleanly ^(status=!REP_STATUS!^).
    exit /b 1
)
if "!REP_COMPLETED!"=="" (
    echo [FAIL] Missing trials_completed in report.
    exit /b 1
)
if "!REP_COMPLETED!"=="0" (
    echo [FAIL] Zero trials completed in report.
    exit /b 1
)
if "!REP_PASSED!"=="" (
    echo [FAIL] Missing trials_passed in report.
    exit /b 1
)
if not "!REP_PASSED!"=="!REP_COMPLETED!" (
    echo [FAIL] Determinism divergence detected ^(passed=!REP_PASSED! / !REP_COMPLETED!^).
    exit /b 1
)
if not "!REP_COMPLETED!"=="!REP_TOTAL!" (
    echo [FAIL] Incomplete trials ^(completed=!REP_COMPLETED! / !REP_TOTAL!^).
    exit /b 1
)

echo [PASS] Unattended verify PASSED ^(!REP_PASSED!/!REP_TOTAL! exact 0-diff matches^)!
exit /b 0

:disarm_job
(
    echo [autoverify]
    echo enabled = 0
    echo oneshot = 1
) > "!JOB_FILE!"
exit /b 0

:usage_ok
echo Usage: run_verify.bat ^<tape^> [trials=2] [off^|compare^|all] [quest_id=0^|noexit] [noexit]
echo Example: run_verify.bat p1_v2 2 compare
exit /b 0

:usage
echo Usage: run_verify.bat ^<tape^> [trials=2] [off^|compare^|all] [quest_id=0^|noexit] [noexit]
echo Example: run_verify.bat p1_v2 2 compare
exit /b 2
