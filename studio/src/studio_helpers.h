#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS Studio — Shared UI / Path / Input Helpers
// ============================================================================
#include "tas_types.h"
#include "imgui.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace studio {

inline constexpr std::size_t kMaxUndoEntries = 128U;
inline constexpr float       kRadToDeg       = 57.2957795f;
inline constexpr float       kDegToRad       = 0.017453292519943295f;

struct PadColDef {
    const char*   label;
    std::uint32_t padBit;
    int           cmdBit;
};

struct ExtraPadBitDef {
    const char*   label;
    std::uint32_t padBit;
    int           cmdBit;
};

inline constexpr PadColDef kPianoPadCols[] = {
    { "Y",  tas::kPadBitY,  tas::kCmdBitAtk1  },
    { "B",  tas::kPadBitB,  tas::kCmdBitAtk2  },
    { "A",  tas::kPadBitA,  tas::kCmdBitDodge },
    { "X",  tas::kPadBitX,  tas::kCmdBitItem  },
    { "LB", tas::kPadBitLB, tas::kCmdBitUse   },
    { "RB", tas::kPadBitRB, tas::kCmdBitDash  },
    { "LT", tas::kPadBitLT, tas::kCmdBitAim   },
    { "RT", tas::kPadBitRT, tas::kCmdBitSpec  },
    { "L3", tas::kPadBitL3, tas::kCmdBitL3    },
    { "R3", tas::kPadBitR3, tas::kCmdBitR3    },
};
inline constexpr int kPianoPadColCount = static_cast<int>(sizeof(kPianoPadCols) / sizeof(kPianoPadCols[0]));

inline constexpr PadColDef kPianoDpadCols[] = {
    { "DU", tas::kPadBitDU, -1 },
    { "DR", tas::kPadBitDR, -1 },
    { "DD", tas::kPadBitDD, -1 },
    { "DL", tas::kPadBitDL, -1 },
};
inline constexpr int kPianoDpadColCount = static_cast<int>(sizeof(kPianoDpadCols) / sizeof(kPianoDpadCols[0]));

inline constexpr PadColDef kPianoSysCols[] = {
    { "ST", tas::kPadBitStart, -1 },
    { "BK", tas::kPadBitBack,  -1 },
};
inline constexpr int kPianoSysColCount = static_cast<int>(sizeof(kPianoSysCols) / sizeof(kPianoSysCols[0]));

struct HotbarBitDef {
    const char*   label;
    std::uint16_t bit;
};

inline constexpr HotbarBitDef kHotbarBitDefs[] = {
    { "F1", tas::kHotbarBitF1 }, { "F2", tas::kHotbarBitF2 }, { "F3", tas::kHotbarBitF3 }, { "F4", tas::kHotbarBitF4 },
    { "K1", tas::kHotbarBitK1 }, { "K2", tas::kHotbarBitK2 }, { "K3", tas::kHotbarBitK3 }, { "K4", tas::kHotbarBitK4 },
    { "K5", tas::kHotbarBitK5 }, { "K6", tas::kHotbarBitK6 }, { "K7", tas::kHotbarBitK7 }, { "K8", tas::kHotbarBitK8 },
};
inline constexpr int kHotbarBitDefCount = static_cast<int>(sizeof(kHotbarBitDefs) / sizeof(kHotbarBitDefs[0]));

struct KbmActionDef {
    int         id;
    const char* shortLabel;
    const char* tooltip;
};

inline constexpr KbmActionDef kCommonKbmPlActions[] = {
    { 27, "LMB/Y",  "PL Action 27: Primary Attack / Y" },
    { 25, "F/B",    "PL Action 25: Secondary / Special / B" },
    { 26, "Spc/A",  "PL Action 26: Evade / Confirm / A" },
    { 28, "E/X",    "PL Action 28: Item / Sheathe / Interact / X" },
    {  2, "Q/LB",   "PL Action 2: Item Wheel / Focus / LB" },
    {  3, "Shf/RB", "PL Action 3: Dash / Sprint / RB" },
    {  4, "C/LT",   "PL Action 4: Slinger Aim / LT" },
    {  5, "Ctl/RT", "PL Action 5: Guard / Special Action / RT" },
    { 12, "Mv12",   "PL Action 12: WASD Move Direction Bit 0" },
    { 13, "Mv13",   "PL Action 13: WASD Move Direction Bit 1" },
    { 14, "Mv14",   "PL Action 14: WASD Move Direction Bit 2" },
    { 15, "Mv15",   "PL Action 15: WASD Move Direction Bit 3" },
};
inline constexpr int kCommonKbmPlActionCount = static_cast<int>(sizeof(kCommonKbmPlActions) / sizeof(kCommonKbmPlActions[0]));

struct MouseBtnDef {
    std::uint32_t mask;
    const char*   label;
};

inline constexpr MouseBtnDef kMouseBtnDefs[] = {
    { 0x01U, "LMB" },
    { 0x02U, "RMB" },
    { 0x04U, "MMB" },
    { 0x08U, "M4"  },
    { 0x10U, "M5"  },
};
inline constexpr int kMouseBtnDefCount = static_cast<int>(sizeof(kMouseBtnDefs) / sizeof(kMouseBtnDefs[0]));

inline constexpr ExtraPadBitDef kLatchPadDefs[] = {
    { "Y (Atk1)",  tas::kPadBitY,     tas::kCmdBitAtk1  },
    { "B (Atk2)",  tas::kPadBitB,     tas::kCmdBitAtk2  },
    { "A (Dodge)", tas::kPadBitA,     tas::kCmdBitDodge },
    { "X (Item)",  tas::kPadBitX,     tas::kCmdBitItem  },
    { "LB",        tas::kPadBitLB,    tas::kCmdBitUse   },
    { "RB (Dash)", tas::kPadBitRB,    tas::kCmdBitDash  },
    { "LT (Aim)",  tas::kPadBitLT,    tas::kCmdBitAim   },
    { "RT (Spec)", tas::kPadBitRT,    tas::kCmdBitSpec  },
    { "L3",        tas::kPadBitL3,    tas::kCmdBitL3    },
    { "R3",        tas::kPadBitR3,    tas::kCmdBitR3    },
    { "Start",     tas::kPadBitStart, -1                },
    { "Back",      tas::kPadBitBack,  -1                },
    { "DU",        tas::kPadBitDU,    -1                },
    { "DR",        tas::kPadBitDR,    -1                },
    { "DD",        tas::kPadBitDD,    -1                },
    { "DL",        tas::kPadBitDL,    -1                },
};
inline constexpr int kLatchPadDefCount = static_cast<int>(sizeof(kLatchPadDefs) / sizeof(kLatchPadDefs[0]));

enum class AutoTapeTag : std::uint8_t {
    Manual = 0,
    Clear  = 1,
    Fail   = 2,
    Reset  = 3,
    Leave  = 4,
    Stop   = 5,
    Other  = 6
};

// UTF-8 <-> UTF-16 conversion and UTF-8 filesystem helpers
std::wstring Utf8ToWide(const char* utf8);
std::string  WideToUtf8(const wchar_t* ws);
bool         DirectoryExists(const std::string& path) noexcept;
bool         FileExists(const std::string& path) noexcept;
bool         CreateDirectoryUtf8(const std::string& path) noexcept;
bool         CopyFileUtf8(const std::string& srcUtf8, const std::string& dstUtf8) noexcept;
bool         MoveFileUtf8(const std::string& srcUtf8, const std::string& dstUtf8) noexcept;
bool         DeleteFileUtf8(const std::string& pathUtf8) noexcept;
std::string  GetExeDirUtf8();
std::string  GetEnvUtf8(const char* varName);
bool         BrowseOpenMtasDialog(const std::string& initialDirUtf8, std::string& outUtf8);
bool         BrowseSaveMtasDialog(const std::string& initialDirUtf8,
                                  const std::string& defaultNameUtf8,
                                  std::string& outUtf8);

const char* EngineModeLabel(std::uint8_t m) noexcept;
const char* RestartSubStageLabel(std::uint8_t sub) noexcept;
ImVec4      EngineModeColor(std::uint8_t m, bool paused) noexcept;
const char* RngModeLabel(std::uint32_t m) noexcept;
const char* GsChargeTypeLabel(std::int32_t t) noexcept;
const char* DesyncCauseLabel(tas::TasDesyncCause c) noexcept;

std::string JoinPath(const std::string& dir, const std::string& file);
std::string StripMtasExt(const std::string& name);

bool        IsAutoTapeName(const std::string& name) noexcept;
std::string StripAutoPrefix(const std::string& name);
AutoTapeTag ClassifyAutoTapeTag(const std::string& name) noexcept;
const char* AutoTapeTagLabel(AutoTapeTag tag) noexcept;
ImVec4      AutoTapeTagColor(AutoTapeTag tag) noexcept;

std::string SanitizeTapeStemStudio(const char* raw, std::size_t maxLen = 60U);
std::string SanitizeTapeNameStudio(const char* raw);
std::string ResolveMtasPath(const std::string& tasDir, const char* nameOrPath);
std::string ResolveFpPath(const std::string& tasDir, const char* nameOrPath);
std::string SanitizeMarkerNameStudio(const char* raw);
std::string SanitizeBranchNameStudio(const char* raw);
bool        ParseBackupStemStudio(const std::string& stem,
                                  std::string& outTapeName,
                                  std::string& outTimestampLabel);
std::string SuggestCopyTapeNameStudio(const std::string& tasDir, const std::string& origName);
bool        BackupExistingTapeOfflineStudio(const std::string& tasDir, const std::string& cleanName);

void  SameLineOrWrap(float neededWidth, float uiScale, bool drawSeparator = true);
void  DrawStatusPill(const char* label, ImU32 fillCol, ImU32 borderCol, ImU32 textCol, float uiScale);

float ComputeStickMag(float x, float y) noexcept;
void  ApplyPadBitChangeToFrame(tas::TasFrame& f, std::uint32_t padBit, int cmdBit, bool set) noexcept;
void  ApplyHotbarBitChangeToFrame(tas::TasFrame& f, std::uint16_t hotbarBit, bool set) noexcept;
void  ApplyKbmMouseEditToFrame(tas::TasFrame& f,
                               std::uint8_t activeDevice,
                               std::uint16_t hotbarOn,
                               const std::uint32_t plOn[4],
                               std::uint64_t uiOn,
                               std::uint32_t msPlOn,
                               std::int32_t msPlWheel,
                               std::uint32_t msUiOn,
                               std::int32_t msUiWheel) noexcept;
void  UpdateStickDirBits(tas::TasPadChannel& ch, bool isRight, float x, float y) noexcept;
void  ClampStickUnitDisk(float& x, float& y) noexcept;
void  StickCartesianToPolar(float x, float y, float& ioAngleDeg, float& outMag) noexcept;
void  StickPolarToCartesian(float angleDeg, float mag, float& outX, float& outY) noexcept;
void  ApplyStickToFrame(tas::TasFrame& fr, bool isRight, float x, float y) noexcept;
bool  DrawStickPadWidget(const char* id,
                         float& x,
                         float& y,
                         float& ioAngleDeg,
                         float& ioMag,
                         float padSizePx,
                         float uiScale,
                         ImU32 accentCol);

int  DecodeFpHeadBreaks(std::uint32_t fpFlags) noexcept;
int  DecodeFpPhase(std::uint32_t fpFlags) noexcept;
void FocusProcessWindow(std::uint32_t targetPid) noexcept;
void FormatHotbarSummary(std::uint16_t mask, char* buf, std::size_t cap) noexcept;
void FormatKbmMouseSummary(const tas::TasFrame& fr, char* buf, std::size_t cap) noexcept;
void FormatKbmMouseTooltip(const tas::TasFrame& fr, std::string& out);
void FormatQuestTimer(double sec, char* buf, std::size_t cap) noexcept;

} // namespace studio
