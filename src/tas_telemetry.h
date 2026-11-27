#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS Plugin — Read-Only SEH Telemetry, 64-Byte
//  Desync Fingerprinting, Cause Classification & Phase-0 Live Probe Dumper
// ============================================================================
#include "tas_types.h"

#include <cstddef>
#include <cstdint>

namespace tas {

// Finds the active local player unit (`uPlayer*`) via `sPlayer::getMainPlayer` (SEH-safe, read-only).
// Returns 0 if unavailable or not alive (`(flags & 0x0E) == 0`).
std::uintptr_t FindMainPlayerSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept;

// Finds the active Fatalis (`uEm013`, `mEmId == 101 == 0x65`) in `sEnemy` (SEH-safe, read-only).
// Returns 0 if no alive Fatalis is present.
std::uintptr_t FindFatalisSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept;

// Finds the active visible `uMhCamera*` from `sMhMain -> sMhCamera` viewports (SEH-safe, read-only).
std::uintptr_t FindActiveCameraSEH(std::uintptr_t exeBase, std::uintptr_t exeEnd) noexcept;

// Resets the calling thread's cached `cpStaminaController` lookup tuple (call in `TasEngine::Init()`).
void ResetTelemetryThreadCache() noexcept;

// Pure read-only SEH telemetry collector for Greatsword (`uWp00`, `PlMotionInput`,
// hitstop, Frostcraft, sharpness, stamina, defense/tackle) and Fatalis (`uEm013`
// HP, phase, P1->P2 threshold, head break count/HP, flinch HP, tenderize timer,
// action, position, dynamically resolved head bone distance & yaw angle).
bool CollectTelemetrySEH(std::uintptr_t exeBase,
                         std::uintptr_t exeEnd,
                         std::uint32_t frame,
                         std::uint16_t thkSeq,
                         std::uint16_t critSeq,
                         TasTelemetrySnapshot& out) noexcept;

// Computes the exact 32-bit FNV-1a digest over `fp[0x04..0x3B]` plus unpacked
// sub-fields (`plQuat`, `emQuat`, `emHeadFlinchCurHp`, `plCurStamina`,
// `frostcraftGauge`, `emHeadBreakCount`) matching #8 §4.
std::uint32_t ComputeFingerprintHash32(const TasDesyncFingerprint& fp,
                                       const TasTelemetrySnapshot& snap) noexcept;

// Packs a `TasTelemetrySnapshot` into a compact 64-byte `TasDesyncFingerprint`.
void BuildFingerprintFromSnapshot(const TasTelemetrySnapshot& snap,
                                  TasDesyncFingerprint& outFp) noexcept;

// Captures a live 64-byte `TasDesyncFingerprint` via SEH-protected read-only
// telemetry (optionally also returning the full `TasTelemetrySnapshot`).
bool CaptureFingerprintSEH(std::uintptr_t exeBase,
                           std::uintptr_t exeEnd,
                           std::uint32_t frame,
                           std::uint16_t thkSeq,
                           std::uint16_t critSeq,
                           TasDesyncFingerprint& outFp,
                           TasTelemetrySnapshot* outOptionalSnap = nullptr) noexcept;

// Compares two 64-byte fingerprints.
// Returns `true` if bit-identical (including `stateHash32`), or `false` if diverged
// and populates `outDiff` with the exact cause class (`TasDesyncCause`), diff mask,
// and human-readable diagnostic summary.
bool CompareFingerprints(const TasDesyncFingerprint& expected,
                         const TasDesyncFingerprint& actual,
                         TasFingerprintDiff& outDiff) noexcept;

const char* DesyncCauseName(TasDesyncCause cause) noexcept;

// Compares two full `TasTelemetrySnapshot`s (all `stateHash32` sub-fields plus primary
// gameplay/camera/headbone state) and formats exact `field=(expected -> actual)` diffs
// into `outBuf`. Returns the number of differing fields found (0 if identical).
std::uint32_t FormatSnapshotFieldDiff(const TasTelemetrySnapshot& expected,
                                      const TasTelemetrySnapshot& actual,
                                      char* outBuf,
                                      std::size_t outCap) noexcept;

// Formats a compact single-line state summary of `snap` (for `verify10_report.txt` & logs).
void FormatSnapshotSummaryLine(const TasTelemetrySnapshot& snap,
                               char* outBuf,
                               std::size_t outCap) noexcept;

// Formats elapsed quest seconds into `MM:SS.cc` (e.g. `01:40.41`).
void FormatQuestTimeMMSScc(double elapsedSec,
                           char* outBuf,
                           std::size_t outCap) noexcept;

// Formats a compact IEEE-754 hex diff/dump line comparing `expected` vs `actual`
// `TasEmoteCamDiag` (`emote`, `aimMode`, `slerp`, `turn`, `aimA`, `aimB`, `eye`,
// `look`, `fwd`, `smooth`, `stEye`, `eyeT`, `prox`, `spr`, `off560`, `shld`,
// `dtIdx`, `wf`, `wms`, `thr`), flagging any differing sub-fields.
// Returns the count of differing diagnostic sub-fields (0 if identical modulo aligned clock bases).
std::uint32_t FormatEmoteCamDiagDiff(const TasEmoteCamDiag& expected,
                                     const TasEmoteCamDiag& actual,
                                     char* outBuf,
                                     std::size_t outCap) noexcept;

// Logs/formats live values for the 4 Phase-0 micro-constants into `outBuf`:
//   1. `cWp00Param` (`*(uPlayer + 0x7810)`) Lv1..Lv3 charge thresholds (+0x800..+0x868)
//   2. `PlMotionInput` (`*(uPlayer + 0xE480)`) active GS derive bit indices (0..255)
//   3. `FLOAT_142f0ff30` (`exeBase + 0x2F0FF30`, deg->rad) & `FLOAT_142f16ec4` (`exeBase + 0x2F16EC4`)
//   4. `cEmUniqueEm013 + 0xC8` (Fatalis P1->P2 threshold raw & scaled %)
// Pure read-only SEH; safe even outside a quest (reports unavailable sections cleanly).
bool DumpPhase0ProbeSEH(std::uintptr_t exeBase,
                        std::uintptr_t exeEnd,
                        char* outBuf,
                        std::size_t outCap) noexcept;

} // namespace tas
