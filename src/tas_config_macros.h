#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS — Compile-Time Feature & Build Mode Macros
// ============================================================================

#ifndef TAS_PLUGIN_VERSION_STR
#define TAS_PLUGIN_VERSION_STR "1.0.0"
#endif

#ifndef TAS_STUDIO_VERSION_STR
#define TAS_STUDIO_VERSION_STR "1.0.0"
#endif

// Developer diagnostics & CI automation (`prof`, `probe`, `autoverify.ini`,
// experimental `ffmt vfx`) are enabled ONLY in Debug builds or when
// `TAS_ENABLE_DEV_TOOLS` is explicitly passed (`build.bat --dev`).
#if defined(_DEBUG) || defined(TAS_ENABLE_DEV_TOOLS)
#define TAS_DEV_TOOLS 1
#else
#define TAS_DEV_TOOLS 0
#endif

// Unit-test injection seams (`*ForTest` / `AttachCustom*ForTest`) are compiled
// ONLY when `TAS_UNIT_TESTS` is defined (`run_tests.bat`).
#if defined(TAS_UNIT_TESTS)
#define TAS_UNIT_TESTS_ENABLED 1
#else
#define TAS_UNIT_TESTS_ENABLED 0
#endif
