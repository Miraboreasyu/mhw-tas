@echo off
setlocal EnableExtensions DisableDelayedExpansion

rem ============================================================================
rem  MHW:I 15.23 Unattended Determinism Verify Launcher (requires --dev build)
rem  Note: autoverify.ini requires `build.bat --dev` (TAS_DEV_TOOLS=1).
rem  Env:  set MHW_GAME_DIR to override the default Steam MHW install path.
rem  Usage:
rem    run_verify.bat [--check-ref] <tape> [trials=2] [off|compare|all] [quest_id=0|noexit] [noexit]
rem  Examples:
rem    run_verify.bat my_tape 2 compare
rem    run_verify.bat --check-ref my_tape 2 compare
rem    run_verify.bat my_tape 2 compare noexit
rem    run_verify.bat --check-ref my_tape 2 compare 66845 noexit
rem ============================================================================

rem Parse optional leading --check-ref while delayed expansion is disabled
set "CHECK_REF=0"
if /I not "%~1"=="--check-ref" goto :check_help
set "CHECK_REF=1"
shift

:check_help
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
set "RAW_ARG6=%~6"

setlocal EnableDelayedExpansion

if not "!RAW_ARG6!"=="" (
    echo [ERROR] Unexpected extra argument "!RAW_ARG6!".
    exit /b 2
)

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
set "PLUGIN_DLL=!MHW_GAME_DIR!\nativePC\plugins\mhw_rng\rng_tas.dll"
set "TAS_DIR=!MHW_GAME_DIR!\nativePC\plugins\mhw_rng\tas"
set "TAPE_FILE=!TAS_DIR!\!TAPE!.mtas"
set "FP_FILE=!TAS_DIR!\!TAPE!.fp.bin"
set "JOB_FILE=!TAS_DIR!\autoverify.ini"
set "REPORT_FILE=!TAS_DIR!\verify10_report.txt"
set "DESYNC_FILE=!TAS_DIR!\desync_last.txt"

if not exist "!PLUGIN_DLL!" (
    echo [ERROR] Plugin DLL not found: "!PLUGIN_DLL!" ^(build with build.bat --dev --deploy first^).
    exit /b 2
)
findstr /C:"AUTOVERIFY_WARMUP" "!PLUGIN_DLL!" >nul 2>&1
if errorlevel 1 (
    echo [ERROR] Deployed "!PLUGIN_DLL!" appears to be a Release build ^(autoverify.ini requires `build.bat --dev --deploy`^).
    exit /b 2
)
if not exist "!TAPE_FILE!" (
    echo [ERROR] Tape not found: "!TAPE_FILE!"
    exit /b 2
)
if "!CHECK_REF!"=="1" if not exist "!FP_FILE!" (
    echo [ERROR] Reference fingerprint not found for --check-ref: "!FP_FILE!"
    echo         Record the tape first so "!TAPE!.fp.bin" exists, or omit --check-ref.
    exit /b 2
)

if "!MHW_VERIFY_SKIP_LAUNCH!"=="1" goto :write_job
rem Safety check: abort if MonsterHunterWorld.exe is already running
tasklist /FI "IMAGENAME eq MonsterHunterWorld.exe" /NH 2>nul | find /I "MonsterHunterWorld.exe" >nul
if not errorlevel 1 (
    echo [ERROR] MonsterHunterWorld.exe is already running. Close the game first before running unattended verify.
    exit /b 2
)
if exist "!REPORT_FILE!" del /f /q "!REPORT_FILE!" >nul 2>&1
if exist "!DESYNC_FILE!" del /f /q "!DESYNC_FILE!" >nul 2>&1

:write_job

echo [run_verify] Writing "!JOB_FILE!" ...
ver >nul
(
    echo # Generated by tools\run_verify.bat
    echo [autoverify]
    echo enabled = 1
    echo oneshot = 1
    echo tape = !TAPE!
    echo trials = !TRIALS_NUM!
    echo ff = !FF_MODE!
    echo quest_id = !QUEST_ID!
    echo auto_exit = !AUTO_EXIT!
    echo auto_skip_cg = 1
    echo check_ref_fp = !CHECK_REF!
    echo ready_settle_ms = 1500
) > "!JOB_FILE!"
if errorlevel 1 (
    echo [ERROR] Failed to write "!JOB_FILE!".
    exit /b 2
)

if "!MHW_VERIFY_SKIP_LAUNCH!"=="1" goto :parse_report

echo [run_verify] Launching Monster Hunter: World via Steam ^(tape=!TAPE!, trials=!TRIALS_NUM!, ff=!FF_MODE!, qid=!QUEST_ID!, auto_exit=!AUTO_EXIT!, check_ref_fp=!CHECK_REF!^)...
if not "!MHW_VERIFY_SKIP_STEAM!"=="1" start "" "steam://rungameid/582010"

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
timeout /t 2 /nobreak >nul 2>&1 || ping -n 3 127.0.0.1 >nul
set /a "WAIT_START+=2"
goto :wait_for_start

:game_started
echo [run_verify] MonsterHunterWorld.exe detected ^(after !WAIT_START!s^). Waiting for unattended verify ^& clean exit...

rem 2. Wait for MonsterHunterWorld.exe to exit (timeout: 1800s = 30 min)
set /a "WAIT_RUN=0"
:wait_for_exit
tasklist /FI "IMAGENAME eq MonsterHunterWorld.exe" /NH 2>nul | find /I "MonsterHunterWorld.exe" >nul
if errorlevel 1 goto :game_exited
if !WAIT_RUN! GEQ 1800 (
    echo [ERROR] Timed out after 1800s waiting for MonsterHunterWorld.exe to exit. Disarming autoverify.ini...
    call :disarm_job
    exit /b 1
)
timeout /t 2 /nobreak >nul 2>&1 || ping -n 3 127.0.0.1 >nul
set /a "WAIT_RUN+=2"
goto :wait_for_exit

:game_exited
echo [run_verify] MonsterHunterWorld.exe exited ^(after !WAIT_RUN!s^).

:parse_report
if not exist "!REPORT_FILE!" (
    echo [ERROR] Report file not found: "!REPORT_FILE!"
    call :print_desync_if_exists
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
set "REP_REF_FP_STATUS="
set "REP_REF_FP_MATCHED="
set "REP_REF_FP_DETAIL="
for /f "tokens=1,* delims==" %%A in ('findstr /B /I /C:"status =" /C:"trials_completed =" /C:"trials_passed =" /C:"ref_fp_status =" /C:"ref_fp_matched =" /C:"ref_fp_detail =" "!REPORT_FILE!"') do (
    for /f "tokens=1" %%K in ("%%A") do (
        if /I "%%K"=="status" for /f "tokens=1" %%V in ("%%B") do set "REP_STATUS=%%V"
        if /I "%%K"=="trials_completed" for /f "tokens=1,2 delims=/" %%X in ("%%B") do (
            for /f "tokens=1" %%M in ("%%X") do set "REP_COMPLETED=%%M"
            for /f "tokens=1" %%N in ("%%Y") do set "REP_TOTAL=%%N"
        )
        if /I "%%K"=="trials_passed" for /f "tokens=1,2 delims=/" %%X in ("%%B") do (
            for /f "tokens=1" %%M in ("%%X") do set "REP_PASSED=%%M"
        )
        if /I "%%K"=="ref_fp_status" for /f "tokens=1" %%V in ("%%B") do set "REP_REF_FP_STATUS=%%V"
        if /I "%%K"=="ref_fp_matched" (
            set "REP_REF_FP_MATCHED=%%B"
            if "!REP_REF_FP_MATCHED:~0,1!"==" " set "REP_REF_FP_MATCHED=!REP_REF_FP_MATCHED:~1!"
        )
        if /I "%%K"=="ref_fp_detail" (
            set "REP_REF_FP_DETAIL=%%B"
            if "!REP_REF_FP_DETAIL:~0,1!"==" " set "REP_REF_FP_DETAIL=!REP_REF_FP_DETAIL:~1!"
        )
    )
)

set "STEP2_LABEL=!FF_MODE!"
if /I "!FF_MODE!"=="compare" set "STEP2_LABEL=1x vs TURBO"
if /I "!FF_MODE!"=="all" set "STEP2_LABEL=TURBO"
if /I "!FF_MODE!"=="off" set "STEP2_LABEL=1x"

set "STEP1_OK=1"
if "!CHECK_REF!"=="1" (
    if /I "!REP_REF_FP_STATUS!"=="EXACT" (
        echo [Step 1] RECORD vs PLAY ^(.fp.bin^): PASS ^(!REP_REF_FP_STATUS! !REP_REF_FP_MATCHED!^)
    ) else (
        set "STEP1_OK=0"
        set "DISP_REF_STATUS=!REP_REF_FP_STATUS!"
        if "!DISP_REF_STATUS!"=="" set "DISP_REF_STATUS=MISSING"
        echo [Step 1] RECORD vs PLAY ^(.fp.bin^): FAIL ^(status=!DISP_REF_STATUS!, matched=!REP_REF_FP_MATCHED!^)
        if defined REP_REF_FP_DETAIL echo          detail: !REP_REF_FP_DETAIL!
    )
) else (
    if defined REP_REF_FP_STATUS (
        echo [Step 1] RECORD vs PLAY ^(.fp.bin^): !REP_REF_FP_STATUS! ^(!REP_REF_FP_MATCHED!^) ^[info only; pass --check-ref to enforce^]
        if /I not "!REP_REF_FP_STATUS!"=="EXACT" if defined REP_REF_FP_DETAIL echo          detail: !REP_REF_FP_DETAIL!
    )
)

set "STEP2_OK=1"
set "STEP2_FAIL_REASON="
if /I not "!REP_STATUS!"=="COMPLETE" (
    set "STEP2_OK=0"
    set "STEP2_FAIL_REASON=Verification did not complete cleanly (status=!REP_STATUS!)"
) else if "!REP_COMPLETED!"=="" (
    set "STEP2_OK=0"
    set "STEP2_FAIL_REASON=Missing trials_completed in report"
) else if "!REP_COMPLETED!"=="0" (
    set "STEP2_OK=0"
    set "STEP2_FAIL_REASON=Zero trials completed in report"
) else if "!REP_PASSED!"=="" (
    set "STEP2_OK=0"
    set "STEP2_FAIL_REASON=Missing trials_passed in report"
) else if not "!REP_PASSED!"=="!REP_COMPLETED!" (
    set "STEP2_OK=0"
    set "STEP2_FAIL_REASON=Determinism divergence detected (passed=!REP_PASSED! / !REP_COMPLETED!)"
) else if not "!REP_COMPLETED!"=="!REP_TOTAL!" (
    set "STEP2_OK=0"
    set "STEP2_FAIL_REASON=Incomplete trials (completed=!REP_COMPLETED! / !REP_TOTAL!)"
)

if "!STEP2_OK!"=="1" (
    echo [Step 2] !STEP2_LABEL!: PASS ^(!REP_PASSED!/!REP_TOTAL! exact 0-diff matches^)
) else (
    echo [Step 2] !STEP2_LABEL!: FAIL ^(!STEP2_FAIL_REASON!^)
)

if "!STEP1_OK!"=="1" if "!STEP2_OK!"=="1" (
    if "!CHECK_REF!"=="1" (
        echo [PASS] Full unattended verify PASSED ^(Step 1 .fp.bin=!REP_REF_FP_STATUS! !REP_REF_FP_MATCHED!, Step 2=!REP_PASSED!/!REP_TOTAL! exact 0-diff^)!
    ) else (
        echo [PASS] Unattended verify PASSED ^(!REP_PASSED!/!REP_TOTAL! exact 0-diff matches^)!
    )
    exit /b 0
)

call :print_desync_if_exists
if "!STEP1_OK!"=="0" if "!STEP2_OK!"=="0" (
    echo [FAIL] Both Step 1 ^(.fp.bin=!DISP_REF_STATUS!^) and Step 2 ^(!STEP2_FAIL_REASON!^) FAILED.
    exit /b 1
)
if "!STEP1_OK!"=="0" (
    echo [FAIL] Step 1 RECORD vs PLAY ^(.fp.bin^) failed ^(status=!DISP_REF_STATUS!, matched=!REP_REF_FP_MATCHED!^).
    exit /b 1
)
echo [FAIL] !STEP2_FAIL_REASON!.
exit /b 1

:print_desync_if_exists
if not exist "!DESYNC_FILE!" exit /b 0
echo.
echo ====================== desync_last.txt ======================
type "!DESYNC_FILE!"
echo =============================================================
echo.
exit /b 0

:disarm_job
(
    echo [autoverify]
    echo enabled = 0
    echo oneshot = 1
) > "!JOB_FILE!"
exit /b 0

:usage_ok
echo Usage: run_verify.bat [--check-ref] ^<tape^> [trials=2] [off^|compare^|all] [quest_id=0^|noexit] [noexit]
echo Note: Unattended autoverify.ini automation requires a --dev build of rng_tas.dll.
echo Examples:
echo   run_verify.bat my_tape 2 compare
echo   run_verify.bat --check-ref my_tape 2 compare
exit /b 0

:usage
echo Usage: run_verify.bat [--check-ref] ^<tape^> [trials=2] [off^|compare^|all] [quest_id=0^|noexit] [noexit]
echo Note: Unattended autoverify.ini automation requires a --dev build of rng_tas.dll.
echo Examples:
echo   run_verify.bat my_tape 2 compare
echo   run_verify.bat --check-ref my_tape 2 compare
exit /b 2
