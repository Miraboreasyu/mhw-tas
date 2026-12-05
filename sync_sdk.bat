@echo off
:: ============================================================================
:: Sync MIRA v3.7 SDK headers, Better-IN-Q API & mhw_overlay API header into `include\`.
:: Usage:
::   sync_sdk.bat
::   sync_sdk.bat <path-to-mhw-rng> [path-to-Better-IN-Q] [path-to-mhw-overlay]
:: ============================================================================
setlocal

set "ROOT=%~dp0"
set "MHW_ARG=%~1"
set "BIQ_ARG=%~2"
set "OVL_ARG=%~3"
set "MHW_INC="
set "BIQ_INC="
set "OVL_INC="

if not "%MHW_ARG%"=="" (
    if exist "%MHW_ARG%\include\mhw_rng_api.h" set "MHW_INC=%MHW_ARG%\include"
    if exist "%MHW_ARG%\mhw_rng_api.h" set "MHW_INC=%MHW_ARG%"
)
if "%MHW_INC%"=="" if not "%MHW_RNG_SDK_DIR%"=="" (
    if exist "%MHW_RNG_SDK_DIR%\include\mhw_rng_api.h" set "MHW_INC=%MHW_RNG_SDK_DIR%\include"
    if exist "%MHW_RNG_SDK_DIR%\mhw_rng_api.h" set "MHW_INC=%MHW_RNG_SDK_DIR%"
)
if "%MHW_INC%"=="" (
    if exist "%ROOT%..\mhw_rng\include\mhw_rng_api.h" set "MHW_INC=%ROOT%..\mhw_rng\include"
)

if "%MHW_INC%"=="" (
    echo ERROR: Could not locate MIRA SDK headers ^(mhw_rng_api.h^).
    echo Pass explicitly: sync_sdk.bat ^<path-to-mhw-rng^> [path-to-Better-IN-Q]
    exit /b 1
)

if not "%BIQ_ARG%"=="" (
    if exist "%BIQ_ARG%\include\betterinq_api.h" set "BIQ_INC=%BIQ_ARG%\include"
    if exist "%BIQ_ARG%\betterinq_api.h" set "BIQ_INC=%BIQ_ARG%"
)
if "%BIQ_INC%"=="" if not "%BETTERINQ_SDK_DIR%"=="" (
    if exist "%BETTERINQ_SDK_DIR%\include\betterinq_api.h" set "BIQ_INC=%BETTERINQ_SDK_DIR%\include"
    if exist "%BETTERINQ_SDK_DIR%\betterinq_api.h" set "BIQ_INC=%BETTERINQ_SDK_DIR%"
)
if "%BIQ_INC%"=="" (
    if exist "%ROOT%..\Better-IN-Q\include\betterinq_api.h" set "BIQ_INC=%ROOT%..\Better-IN-Q\include"
)

if "%BIQ_INC%"=="" (
    if exist "%ROOT%include\betterinq_api.h" (
        echo [OK] Keeping existing "%ROOT%include\betterinq_api.h"
    ) else (
        echo ERROR: Could not locate betterinq_api.h.
        echo Pass explicitly: sync_sdk.bat ^<path-to-mhw-rng^> ^<path-to-Better-IN-Q^>
        exit /b 1
    )
)

if not "%OVL_ARG%"=="" (
    if exist "%OVL_ARG%\include\mhw_overlay_api.h" set "OVL_INC=%OVL_ARG%\include"
    if exist "%OVL_ARG%\mhw_overlay_api.h" set "OVL_INC=%OVL_ARG%"
)
if "%OVL_INC%"=="" if not "%MHW_OVERLAY_SDK_DIR%"=="" (
    if exist "%MHW_OVERLAY_SDK_DIR%\include\mhw_overlay_api.h" set "OVL_INC=%MHW_OVERLAY_SDK_DIR%\include"
    if exist "%MHW_OVERLAY_SDK_DIR%\mhw_overlay_api.h" set "OVL_INC=%MHW_OVERLAY_SDK_DIR%"
)
if "%OVL_INC%"=="" (
    if exist "%ROOT%..\mhw_overlay\include\mhw_overlay_api.h" set "OVL_INC=%ROOT%..\mhw_overlay\include"
)

if "%OVL_INC%"=="" (
    if exist "%ROOT%include\mhw_overlay_api.h" (
        echo [OK] Keeping existing "%ROOT%include\mhw_overlay_api.h"
    ) else (
        echo ERROR: Could not locate mhw_overlay_api.h.
        echo Pass explicitly: sync_sdk.bat ^<path-to-mhw-rng^> ^<path-to-Better-IN-Q^> ^<path-to-mhw-overlay^>
        exit /b 1
    )
)

if not exist "%ROOT%include" mkdir "%ROOT%include"

for %%F in (mhw_rng_api.h mhw_world_api.h mhw_1523_world.h mhw_rng_math.h mhw_thk_api.h mhw_crit_api.h) do (
    if not exist "%MHW_INC%\%%F" (
        echo ERROR: Missing "%MHW_INC%\%%F"
        exit /b 1
    )
    copy /y "%MHW_INC%\%%F" "%ROOT%include\%%F" >nul
    if errorlevel 1 (
        echo ERROR: Failed copying "%MHW_INC%\%%F"
        exit /b 1
    )
    echo [OK] Synced "%MHW_INC%\%%F" -^> "%ROOT%include\%%F"
)

if not "%BIQ_INC%"=="" (
    copy /y "%BIQ_INC%\betterinq_api.h" "%ROOT%include\betterinq_api.h" >nul
    if errorlevel 1 (
        echo ERROR: Failed copying "%BIQ_INC%\betterinq_api.h"
        exit /b 1
    )
    echo [OK] Synced "%BIQ_INC%\betterinq_api.h" -^> "%ROOT%include\betterinq_api.h"
)

if not "%OVL_INC%"=="" (
    copy /y "%OVL_INC%\mhw_overlay_api.h" "%ROOT%include\mhw_overlay_api.h" >nul
    if errorlevel 1 (
        echo ERROR: Failed copying "%OVL_INC%\mhw_overlay_api.h"
        exit /b 1
    )
    echo [OK] Synced "%OVL_INC%\mhw_overlay_api.h" -^> "%ROOT%include\mhw_overlay_api.h"
)
exit /b 0
