// ============================================================================
//  MHW:I 15.23 Standalone TAS Studio — Dear ImGui Application Implementation
// ============================================================================
#include "studio_app.h"
#include "tas_addresses.h"
#include "tas_telemetry.h"

#include "imgui.h"
#include "imgui_internal.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace studio {

namespace {

constexpr std::size_t kMaxUndoEntries = 128U;
constexpr float       kRadToDeg       = 57.2957795f;
constexpr float       kDegToRad       = 0.017453292519943295f;

struct PadColDef {
    const char*   label;
    std::uint32_t padBit;
    int           cmdBit; // -1 if no direct cPlayerCommandController bit
};

constexpr PadColDef kPianoPadCols[] = {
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
constexpr int kPianoPadColCount = static_cast<int>(sizeof(kPianoPadCols) / sizeof(kPianoPadCols[0]));

struct ExtraPadBitDef {
    const char*   label;
    std::uint32_t padBit;
    int           cmdBit;
};

constexpr ExtraPadBitDef kLatchPadDefs[] = {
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

const char* EngineModeLabel(std::uint8_t m) noexcept {
    switch (m) {
        case 0: return "IDLE";
        case 1: return "REC";
        case 2: return "PLAY";
        case 3: return "PAUSED";
        case 4: return "RESTART";
        case 5: return "VERIFY";
        default: return "UNK";
    }
}

const char* RestartSubStageLabel(std::uint8_t sub) noexcept {
    switch (sub) {
        case 1: return "Departing";
        case 2: return "Leaving";
        case 3: return "Loading F0";
        case 4: return "Reset->Hub";
        case 5: return "Wait Hub";
        case 6: return "Hub Loadout";
        case 7: return "Settling";
        default: return "";
    }
}

ImVec4 EngineModeColor(std::uint8_t m, bool paused) noexcept {
    if (paused || m == 3U) return ImVec4(0.95f, 0.72f, 0.20f, 1.0f);
    switch (m) {
        case 1: return ImVec4(0.95f, 0.28f, 0.28f, 1.0f);
        case 2: return ImVec4(0.28f, 0.85f, 0.45f, 1.0f);
        case 4: return ImVec4(0.35f, 0.75f, 0.98f, 1.0f);
        case 5: return ImVec4(0.75f, 0.50f, 0.98f, 1.0f);
        default: return ImVec4(0.65f, 0.68f, 0.72f, 1.0f);
    }
}

const char* RngModeLabel(std::uint32_t m) noexcept {
    switch (m) {
        case 0: return "OFF";
        case 1: return "OBSERVE";
        case 2: return "TAKEOVER";
        case 3: return "SELECTIVE";
        default: return "UNK";
    }
}

const char* GsChargeTypeLabel(std::int32_t t) noexcept {
    switch (t) {
        case 0:  return "CS";
        case 1:  return "SCS";
        case 2:  return "TCS";
        default: return "-";
    }
}

const char* DesyncCauseLabel(tas::TasDesyncCause c) noexcept {
    switch (c) {
        case tas::TasDesyncCause::None:               return "None";
        case tas::TasDesyncCause::FrameIndexMismatch: return "FrameIndexMismatch";
        case tas::TasDesyncCause::InputOrCamera:      return "InputOrCamera";
        case tas::TasDesyncCause::RngOrThk:           return "RngOrThk";
        case tas::TasDesyncCause::CritOrHitbox:       return "CritOrHitbox";
        case tas::TasDesyncCause::PreAnchorCampDrift: return "PreAnchorCampDrift";
        case tas::TasDesyncCause::HashOnlySubtle:     return "HashOnlySubtle";
        default:                                      return "Unknown";
    }
}

bool DirectoryExists(const std::string& path) noexcept {
    if (path.empty()) return false;
    const DWORD attr = ::GetFileAttributesA(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0U);
}

bool FileExists(const std::string& path) noexcept {
    if (path.empty()) return false;
    const DWORD attr = ::GetFileAttributesA(path.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0U);
}

std::string JoinPath(const std::string& dir, const std::string& file) {
    if (dir.empty()) return file;
    const char last = dir.back();
    if (last == '\\' || last == '/') return dir + file;
    return dir + "\\" + file;
}

std::string StripMtasExt(const std::string& name) {
    if (name.size() >= 5U) {
        std::string tail = name.substr(name.size() - 5U);
        for (char& c : tail) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        if (tail == ".mtas") return name.substr(0U, name.size() - 5U);
    }
    return name;
}

enum class AutoTapeTag : std::uint8_t {
    Manual = 0,
    Clear  = 1,
    Fail   = 2,
    Reset  = 3,
    Leave  = 4,
    Stop   = 5,
    Other  = 6
};

bool IsAutoTapeName(const std::string& name) noexcept {
    if (name.size() <= 5U) return false;
    const auto toLow = [](char c) noexcept -> char {
        return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    };
    return toLow(name[0]) == 'a' && toLow(name[1]) == 'u' &&
           toLow(name[2]) == 't' && toLow(name[3]) == 'o' &&
           (name[4] == '/' || name[4] == '\\');
}

std::string StripAutoPrefix(const std::string& name) {
    return IsAutoTapeName(name) ? name.substr(5U) : name;
}

AutoTapeTag ClassifyAutoTapeTag(const std::string& name) noexcept {
    if (!IsAutoTapeName(name)) return AutoTapeTag::Manual;
    std::string low = StripAutoPrefix(name);
    for (char& c : low) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    if (low.find("_clear_") != std::string::npos || (low.size() >= 6U && low.compare(low.size() - 6U, 6U, "_clear") == 0)) {
        return AutoTapeTag::Clear;
    }
    if (low.find("_fail_") != std::string::npos || (low.size() >= 5U && low.compare(low.size() - 5U, 5U, "_fail") == 0)) {
        return AutoTapeTag::Fail;
    }
    if (low.find("_reset_") != std::string::npos || (low.size() >= 6U && low.compare(low.size() - 6U, 6U, "_reset") == 0)) {
        return AutoTapeTag::Reset;
    }
    if (low.find("_leave_") != std::string::npos || (low.size() >= 6U && low.compare(low.size() - 6U, 6U, "_leave") == 0)) {
        return AutoTapeTag::Leave;
    }
    if (low.find("_stop_") != std::string::npos || (low.size() >= 5U && low.compare(low.size() - 5U, 5U, "_stop") == 0)) {
        return AutoTapeTag::Stop;
    }
    return AutoTapeTag::Other;
}

const char* AutoTapeTagLabel(AutoTapeTag tag) noexcept {
    switch (tag) {
        case AutoTapeTag::Clear: return "[CLEAR]";
        case AutoTapeTag::Fail:  return "[FAIL]";
        case AutoTapeTag::Reset: return "[RESET]";
        case AutoTapeTag::Leave: return "[LEAVE]";
        case AutoTapeTag::Stop:  return "[STOP]";
        case AutoTapeTag::Other: return "[AUTO]";
        default:                 return "";
    }
}

ImVec4 AutoTapeTagColor(AutoTapeTag tag) noexcept {
    switch (tag) {
        case AutoTapeTag::Clear: return ImVec4(0.30f, 0.94f, 0.46f, 1.0f);
        case AutoTapeTag::Fail:  return ImVec4(0.95f, 0.38f, 0.35f, 1.0f);
        case AutoTapeTag::Reset: return ImVec4(0.95f, 0.72f, 0.28f, 1.0f);
        case AutoTapeTag::Leave: return ImVec4(0.58f, 0.78f, 0.96f, 1.0f);
        case AutoTapeTag::Stop:  return ImVec4(0.76f, 0.72f, 0.86f, 1.0f);
        case AutoTapeTag::Other: return ImVec4(0.55f, 0.86f, 0.88f, 1.0f);
        default:                 return ImVec4(0.90f, 0.90f, 0.90f, 1.0f);
    }
}

std::string SanitizeTapeStemStudio(const char* raw, std::size_t maxLen = 60U) {
    std::string out;
    if (!raw || raw[0] == '\0') return out;
    const std::string stripped = StripMtasExt(std::string(raw));
    for (const char c : stripped) {
        if (out.size() >= maxLen) break;
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        if (ok) out.push_back(c);
    }
    out = StripMtasExt(out);
    if (out.empty() || out == "." || out == ".." || out.find("..") != std::string::npos) {
        return std::string();
    }
    return out;
}

// Preserves safe virtual `auto/<cleanStem>` prefix (no traversal/nested subdirs) or returns clean manual stem.
std::string SanitizeTapeNameStudio(const char* raw) {
    if (!raw || raw[0] == '\0') return std::string();
    std::string s(raw);
    if (IsAutoTapeName(s)) {
        const std::string tail = StripAutoPrefix(s);
        if (tail.find('/') != std::string::npos || tail.find('\\') != std::string::npos ||
            tail.find(':') != std::string::npos || tail.find("..") != std::string::npos) {
            return std::string();
        }
        const std::string stem = SanitizeTapeStemStudio(tail.c_str(), 58U);
        return stem.empty() ? std::string() : ("auto/" + stem);
    }
    return SanitizeTapeStemStudio(raw, 60U);
}

std::string ResolveMtasPath(const std::string& tasDir, const char* nameOrPath) {
    if (!nameOrPath || nameOrPath[0] == '\0') return std::string();
    std::string s(nameOrPath);
    if (IsAutoTapeName(s)) {
        const std::string clean = SanitizeTapeNameStudio(s.c_str());
        if (clean.empty()) return std::string();
        return JoinPath(JoinPath(tasDir, "auto"), StripAutoPrefix(clean) + ".mtas");
    }
    if (s.find('\\') != std::string::npos || s.find('/') != std::string::npos || s.find(':') != std::string::npos) {
        return s;
    }
    std::string base = StripMtasExt(s);
    return JoinPath(tasDir, base + ".mtas");
}

std::string ResolveFpPath(const std::string& tasDir, const char* nameOrPath) {
    if (!nameOrPath || nameOrPath[0] == '\0') return std::string();
    std::string s(nameOrPath);
    if (IsAutoTapeName(s)) {
        const std::string clean = SanitizeTapeNameStudio(s.c_str());
        if (clean.empty()) return std::string();
        return JoinPath(JoinPath(tasDir, "auto"), StripAutoPrefix(clean) + ".fp.bin");
    }
    if (s.find('\\') != std::string::npos || s.find('/') != std::string::npos || s.find(':') != std::string::npos) {
        return StripMtasExt(s) + ".fp.bin";
    }
    std::string base = StripMtasExt(s);
    return JoinPath(tasDir, base + ".fp.bin");
}

void DrawStatusPill(const char* label, ImU32 fillCol, ImU32 borderCol, ImU32 textCol, float uiScale) {
    const ImVec2 p0    = ImGui::GetCursorScreenPos();
    const ImVec2 txtSz = ImGui::CalcTextSize(label);
    const float padBx  = 5.0f * uiScale;
    const float padBy  = 1.0f * uiScale;
    const ImVec2 rectMin(p0.x, p0.y - padBy);
    const ImVec2 rectMax(p0.x + txtSz.x + 2.0f * padBx, p0.y + txtSz.y + padBy);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(rectMin, rectMax, fillCol, 3.0f * uiScale);
    dl->AddRect(rectMin, rectMax, borderCol, 3.0f * uiScale, 0, 1.0f);
    ImGui::Dummy(ImVec2(txtSz.x + 2.0f * padBx, txtSz.y));
    dl->AddText(ImVec2(p0.x + padBx, p0.y), textCol, label);
}

float ComputeStickMag(float x, float y) noexcept {
    const float m = std::sqrt(x * x + y * y);
    return (m > 1.0f) ? 1.0f : m;
}

void ApplyPadBitChangeToFrame(tas::TasFrame& f, std::uint32_t padBit, int /*cmdBit*/, bool set) noexcept {
    if (set) {
        f.pad[0].on |= padBit;
        f.pad[1].on |= padBit;
    } else {
        f.pad[0].on &= ~padBit;
        f.pad[1].on &= ~padBit;
    }
    if (padBit == tas::kPadBitLT) {
        f.pad[0].lt = set ? 1.0f : 0.0f;
        f.pad[1].lt = f.pad[0].lt;
    } else if (padBit == tas::kPadBitRT) {
        f.pad[0].rt = set ? 1.0f : 0.0f;
        f.pad[1].rt = f.pad[0].rt;
    }
    f.flags |= static_cast<std::uint8_t>(tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1);
    // Clear `HasCmdCtrl` on button edits so MHW's `cHumanController` natively synthesizes the exact
    // multi-bit context-dependent 46-bit `cmdButtons` mask from `sMhPad` (matching `BuildLatchFrame`).
    f.flags     &= static_cast<std::uint8_t>(~tas::kTasFrameFlagHasCmdCtrl);
    f.cmdButtons = 0ULL;
}

void UpdateStickDirBits(tas::TasPadChannel& ch, bool isRight, float x, float y) noexcept {
    constexpr float kDirThresh = 0.35f;
    const std::uint32_t mask = isRight ? 0x00F00000U : 0x000F0000U;
    ch.on &= ~mask;
    if (!isRight) {
        if (y >  kDirThresh) ch.on |= 0x00010000U;
        if (x >  kDirThresh) ch.on |= 0x00020000U;
        if (y < -kDirThresh) ch.on |= 0x00040000U;
        if (x < -kDirThresh) ch.on |= 0x00080000U;
    } else {
        if (y >  kDirThresh) ch.on |= 0x00100000U;
        if (x >  kDirThresh) ch.on |= 0x00200000U;
        if (y < -kDirThresh) ch.on |= 0x00400000U;
        if (x < -kDirThresh) ch.on |= 0x00800000U;
    }
}

void ClampStickUnitDisk(float& x, float& y) noexcept {
    if (!std::isfinite(x)) x = 0.0f;
    if (!std::isfinite(y)) y = 0.0f;
    const float m = std::sqrt(x * x + y * y);
    if (m < 1e-4f) {
        x = 0.0f;
        y = 0.0f;
    } else if (m > 1.0f) {
        x /= m;
        y /= m;
    }
}

// Polar convention: 0 deg = Forward/Up (+Y), +90 = Right (+X), +/-180 = Back (-Y), -90 = Left (-X).
void StickCartesianToPolar(float x, float y, float& ioAngleDeg, float& outMag) noexcept {
    ClampStickUnitDisk(x, y);
    const float m = ComputeStickMag(x, y);
    if (m <= 1e-4f) {
        outMag = 0.0f;
        return;
    }
    outMag = m;
    float deg = std::atan2(x, y) * kRadToDeg;
    deg = std::clamp(deg, -180.0f, 180.0f);
    if (std::fabs(deg) < 1e-4f) deg = 0.0f;
    ioAngleDeg = deg;
}

void StickPolarToCartesian(float angleDeg, float mag, float& outX, float& outY) noexcept {
    const float m = std::clamp(std::isfinite(mag) ? mag : 0.0f, 0.0f, 1.0f);
    if (m <= 1e-4f) {
        outX = 0.0f;
        outY = 0.0f;
        return;
    }
    const float rad = (std::isfinite(angleDeg) ? angleDeg : 0.0f) * kDegToRad;
    outX = std::sin(rad) * m;
    outY = std::cos(rad) * m;
    if (std::fabs(outX) < 1e-5f) outX = 0.0f;
    if (std::fabs(outY) < 1e-5f) outY = 0.0f;
    ClampStickUnitDisk(outX, outY);
}

void ApplyStickToFrame(tas::TasFrame& fr, bool isRight, float x, float y) noexcept {
    ClampStickUnitDisk(x, y);
    const float mag = ComputeStickMag(x, y);
    if (!isRight) {
        fr.pad[0].lx = x; fr.pad[0].ly = y; fr.pad[0].lMag = mag;
        fr.pad[1].lx = x; fr.pad[1].ly = y; fr.pad[1].lMag = mag;
        UpdateStickDirBits(fr.pad[0], false, x, y);
        UpdateStickDirBits(fr.pad[1], false, x, y);
        if ((fr.flags & tas::kTasFrameFlagHasCmdCtrl) != 0U) {
            fr.cmdLx = x;
            fr.cmdLy = y;
        }
    } else {
        fr.pad[0].rx = x; fr.pad[0].ry = y; fr.pad[0].rMag = mag;
        fr.pad[1].rx = x; fr.pad[1].ry = y; fr.pad[1].rMag = mag;
        UpdateStickDirBits(fr.pad[0], true, x, y);
        UpdateStickDirBits(fr.pad[1], true, x, y);
        if ((fr.flags & tas::kTasFrameFlagHasCmdCtrl) != 0U) {
            fr.cmdRx = x;
            fr.cmdRy = y;
        }
    }
    fr.flags |= static_cast<std::uint8_t>(tas::kTasFrameFlagHasPad0 | tas::kTasFrameFlagHasPad1);
}

bool DrawStickPadWidget(const char* id,
                        float& x,
                        float& y,
                        float& ioAngleDeg,
                        float& ioMag,
                        float padSizePx,
                        float uiScale,
                        ImU32 accentCol) {
    bool changed = false;

    // Keep Polar synced if (x, y) was mutated externally, while preserving typed Angle when Mag == 0.
    ClampStickUnitDisk(x, y);
    {
        float expX = 0.0f, expY = 0.0f;
        StickPolarToCartesian(ioAngleDeg, ioMag, expX, expY);
        if (std::fabs(x - expX) > 1e-3f || std::fabs(y - expY) > 1e-3f) {
            StickCartesianToPolar(x, y, ioAngleDeg, ioMag);
        }
    }

    ImGui::PushID(id);
    ImGui::BeginGroup();

    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 sz(padSizePx, padSizePx);
    ImGui::InvisibleButton("##pad", sz);
    const bool hovered = ImGui::IsItemHovered();
    const bool active  = ImGui::IsItemActive();

    const float  margin = 7.0f * uiScale;
    const float  radius = std::max(16.0f, padSizePx * 0.5f - margin);
    const ImVec2 center(p0.x + padSizePx * 0.5f, p0.y + padSizePx * 0.5f);

    if (active && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const ImVec2 mp = ImGui::GetIO().MousePos;
        float dx =  (mp.x - center.x) / radius;
        float dy = -(mp.y - center.y) / radius;
        float m  = std::sqrt(dx * dx + dy * dy);
        if (ImGui::GetIO().KeyShift) {
            const float rawDeg = (m > 1e-3f) ? (std::atan2(dx, dy) * kRadToDeg) : ioAngleDeg;
            float snapped = std::round(rawDeg / 15.0f) * 15.0f;
            if (snapped >  180.0f) snapped -= 360.0f;
            if (snapped < -180.0f) snapped += 360.0f;
            if (std::fabs(snapped) < 1e-4f) snapped = 0.0f;
            ioAngleDeg = snapped;
            ioMag      = 1.0f;
            StickPolarToCartesian(ioAngleDeg, ioMag, x, y);
        } else {
            if (m > 1.0f) {
                dx /= m;
                dy /= m;
                m = 1.0f;
            }
            if (m < 0.02f) {
                x     = 0.0f;
                y     = 0.0f;
                ioMag = 0.0f;
            } else {
                x = dx;
                y = dy;
                StickCartesianToPolar(x, y, ioAngleDeg, ioMag);
            }
        }
        changed = true;
    } else if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        x          = 0.0f;
        y          = 0.0f;
        ioAngleDeg = 0.0f;
        ioMag      = 0.0f;
        changed    = true;
    }

    if (hovered && !active) {
        ImGui::SetTooltip(
            "Angle: %+.1f deg | Mag: %.2f | X: %+.2f, Y: %+.2f\n"
            "Drag: aim | Shift+Drag: snap 15 deg (mag=1) | Right-Click: neutral\n"
            "0 deg = Forward/Up (+Y), +90 = Right (+X), +/-180 = Back (-Y), -90 = Left (-X)",
            static_cast<double>(ioAngleDeg), static_cast<double>(ioMag),
            static_cast<double>(x), static_cast<double>(y));
    }

    // Draw circular pad layers
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddCircleFilled(center, radius, IM_COL32(20, 24, 32, 238), 48);
    dl->AddCircle(center, radius * 0.5f, IM_COL32(62, 74, 94, 90), 36, 1.0f);
    // Deadzone / direction-bit threshold ring (kDirThresh = 0.35f)
    dl->AddCircle(center, radius * 0.35f, IM_COL32(180, 140, 62, 130), 32, 1.0f);

    // Crosshair (+)
    dl->AddLine(ImVec2(center.x - radius, center.y), ImVec2(center.x + radius, center.y),
                IM_COL32(72, 86, 108, 130), 1.0f);
    dl->AddLine(ImVec2(center.x, center.y - radius), ImVec2(center.x, center.y + radius),
                IM_COL32(72, 86, 108, 130), 1.0f);

    // 8-way compass ticks (cardinals longer)
    for (int k = 0; k < 8; ++k) {
        const float rad = (static_cast<float>(k) * 45.0f) * kDegToRad;
        const float ux  =  std::sin(rad);
        const float uy  = -std::cos(rad);
        const bool  isCard  = ((k & 1) == 0);
        const float tickLen = (isCard ? 6.0f : 4.0f) * uiScale;
        dl->AddLine(
            ImVec2(center.x + ux * (radius - tickLen), center.y + uy * (radius - tickLen)),
            ImVec2(center.x + ux * radius,             center.y + uy * radius),
            isCard ? IM_COL32(150, 175, 210, 210) : IM_COL32(100, 118, 145, 160),
            isCard ? 1.5f : 1.0f);
    }

    // Shift-snap 15-degree perimeter ticks while Shift+Dragging
    if (active && ImGui::GetIO().KeyShift) {
        for (int k = 0; k < 24; ++k) {
            const float rad = (static_cast<float>(k) * 15.0f) * kDegToRad;
            const float ux  =  std::sin(rad);
            const float uy  = -std::cos(rad);
            const float tLen = 3.5f * uiScale;
            dl->AddLine(
                ImVec2(center.x + ux * (radius - tLen), center.y + uy * (radius - tLen)),
                ImVec2(center.x + ux * radius,          center.y + uy * radius),
                IM_COL32(255, 220, 120, 150), 1.0f);
        }
    }

    // Subtle F / R / B / L cardinal orientation markers inside the outer rim
    {
        ImFont* font = ImGui::GetFont();
        const float lblSz = std::max(9.0f, ImGui::GetFontSize() * 0.66f);
        const float inset = std::max(8.0f, radius - 12.0f * uiScale);
        struct CardLbl { float ux; float uy; const char* txt; };
        constexpr CardLbl kCards[4] = {
            {  0.0f, -1.0f, "F" },
            {  1.0f,  0.0f, "R" },
            {  0.0f,  1.0f, "B" },
            { -1.0f,  0.0f, "L" },
        };
        for (const auto& c : kCards) {
            const ImVec2 ts = font->CalcTextSizeA(lblSz, 64.0f, 0.0f, c.txt);
            dl->AddText(font, lblSz,
                        ImVec2(center.x + c.ux * inset - ts.x * 0.5f,
                               center.y + c.uy * inset - ts.y * 0.5f),
                        IM_COL32(145, 165, 195, 175), c.txt);
        }
    }

    // Outer unit-circle border
    dl->AddCircle(center, radius,
                  (active || hovered) ? IM_COL32(140, 185, 235, 245) : IM_COL32(95, 120, 155, 215),
                  48, 1.5f);

    // Direction vector + handle dot
    const ImVec2 handlePos(center.x + x * radius, center.y - y * radius);
    if (ioMag > 1e-4f) {
        dl->AddLine(center, handlePos, accentCol, 2.2f * uiScale);
        dl->AddCircleFilled(center, 2.2f * uiScale, IM_COL32(190, 205, 225, 200), 12);
        dl->AddCircleFilled(handlePos, 5.8f * uiScale, IM_COL32(10, 12, 18, 220), 20);
        dl->AddCircleFilled(handlePos, 4.5f * uiScale, accentCol, 20);
        dl->AddCircle(handlePos, 4.8f * uiScale,
                      IM_COL32(255, 255, 255, active ? 255 : 195), 20, 1.2f);
    } else {
        if (std::fabs(ioAngleDeg) > 1e-4f) {
            const float rad = ioAngleDeg * kDegToRad;
            dl->AddLine(center,
                        ImVec2(center.x + std::sin(rad) * radius * 0.35f,
                               center.y - std::cos(rad) * radius * 0.35f),
                        IM_COL32(140, 175, 215, 85), 1.2f);
        }
        dl->AddCircleFilled(center, 3.8f * uiScale,
                            (active || hovered) ? accentCol : IM_COL32(130, 145, 165, 210), 16);
    }

    // Bidirectional Polar (Angle deg, Mag) <-> Cartesian (X, Y) controls alongside the pad
    ImGui::SameLine();
    ImGui::BeginGroup();
    const float numW = 74.0f * uiScale;
    ImGui::SetNextItemWidth(numW);
    if (ImGui::DragFloat("Ang##sp", &ioAngleDeg, 1.0f, -180.0f, 180.0f, "%+.1f")) {
        ioAngleDeg = std::clamp(ioAngleDeg, -180.0f, 180.0f);
        if (std::fabs(ioAngleDeg) < 1e-4f) ioAngleDeg = 0.0f;
        StickPolarToCartesian(ioAngleDeg, ioMag, x, y);
        changed = true;
    }
    ImGui::SetNextItemWidth(numW);
    if (ImGui::DragFloat("Mag##sp", &ioMag, 0.01f, 0.0f, 1.0f, "%.2f")) {
        ioMag = std::clamp(ioMag, 0.0f, 1.0f);
        StickPolarToCartesian(ioAngleDeg, ioMag, x, y);
        changed = true;
    }
    ImGui::SetNextItemWidth(numW);
    if (ImGui::DragFloat("X##sp", &x, 0.01f, -1.0f, 1.0f, "%+.2f")) {
        ClampStickUnitDisk(x, y);
        StickCartesianToPolar(x, y, ioAngleDeg, ioMag);
        changed = true;
    }
    ImGui::SetNextItemWidth(numW);
    if (ImGui::DragFloat("Y##sp", &y, 0.01f, -1.0f, 1.0f, "%+.2f")) {
        ClampStickUnitDisk(x, y);
        StickCartesianToPolar(x, y, ioAngleDeg, ioMag);
        changed = true;
    }
    if (ImGui::SmallButton("0##spz")) {
        x          = 0.0f;
        y          = 0.0f;
        ioAngleDeg = 0.0f;
        ioMag      = 0.0f;
        changed    = true;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Reset stick to neutral (0, 0)");
    ImGui::SameLine();
    if (ImGui::SmallButton("Max##spm")) {
        ioMag = 1.0f;
        StickPolarToCartesian(ioAngleDeg, ioMag, x, y);
        changed = true;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Set magnitude to 1.00 at current angle");
    ImGui::EndGroup();

    ImGui::EndGroup();
    ImGui::PopID();
    return changed;
}

std::string SanitizeMarkerNameStudio(const char* raw) {
    std::string clean;
    if (!raw) return clean;
    for (const char* p = raw; *p != '\0' && clean.size() < 63U; ++p) {
        const unsigned char c = static_cast<unsigned char>(*p);
        if (c >= 0x20U && c != 0x7FU && c != '"' && c != '\r' && c != '\n') {
            clean.push_back(*p);
        }
    }
    return clean;
}

std::string SanitizeBranchNameStudio(const char* raw) {
    if (!raw || raw[0] == '\0') return std::string();
    std::string s(raw);
    if (IsAutoTapeName(s)) {
        s = StripAutoPrefix(s);
    }
    return SanitizeTapeStemStudio(s.c_str(), 60U);
}

bool ParseBackupStemStudio(const std::string& stem,
                           std::string& outOrigName,
                           std::string& outTsLabel) {
    // Matches `<orig>_YYYYMMDD_HHMMSS` or `<orig>_YYYYMMDD_HHMMSS_NN`
    auto isDig = [](char c) noexcept { return c >= '0' && c <= '9'; };
    auto checkTsAt = [&](std::size_t pos) noexcept -> bool {
        if (pos + 15U > stem.size()) return false;
        for (std::size_t i = 0U; i < 8U; ++i) if (!isDig(stem[pos + i])) return false;
        if (stem[pos + 8U] != '_') return false;
        for (std::size_t i = 0U; i < 6U; ++i) if (!isDig(stem[pos + 9U + i])) return false;
        return true;
    };

    std::size_t tsPos = std::string::npos;
    if (stem.size() >= 17U && stem[stem.size() - 16U] == '_' && checkTsAt(stem.size() - 15U)) {
        tsPos = stem.size() - 15U;
    } else if (stem.size() >= 20U) {
        const std::size_t lastUs = stem.rfind('_');
        if (lastUs != std::string::npos && lastUs >= 17U && lastUs + 1U < stem.size()) {
            bool allDigTail = true;
            for (std::size_t i = lastUs + 1U; i < stem.size(); ++i) {
                if (!isDig(stem[i])) { allDigTail = false; break; }
            }
            if (allDigTail && stem[lastUs - 16U] == '_' && checkTsAt(lastUs - 15U)) {
                tsPos = lastUs - 15U;
            }
        }
    }
    if (tsPos == std::string::npos || tsPos < 2U) return false;
    outOrigName = stem.substr(0U, tsPos - 1U);
    outTsLabel  = stem.substr(tsPos, 4U) + "-" + stem.substr(tsPos + 4U, 2U) + "-" +
                  stem.substr(tsPos + 6U, 2U) + " " + stem.substr(tsPos + 9U, 2U) + ":" +
                  stem.substr(tsPos + 11U, 2U) + ":" + stem.substr(tsPos + 13U, 2U);
    return !outOrigName.empty();
}

std::string SuggestCopyTapeNameStudio(const std::string& tasDir, const std::string& origName) {
    std::string base = SanitizeBranchNameStudio(origName.c_str());
    if (base.empty()) base = "tape";
    // Strip trailing `_rec<digits>` if already present so repeated copies become `_rec2`, `_rec3`, ...
    const std::size_t pos = base.rfind("_rec");
    if (pos != std::string::npos && pos > 0U && pos + 4U < base.size()) {
        bool allDig = true;
        for (std::size_t i = pos + 4U; i < base.size(); ++i) {
            if (base[i] < '0' || base[i] > '9') { allDig = false; break; }
        }
        if (allDig) base = base.substr(0U, pos);
    }
    if (base.size() > 54U) base.resize(54U);
    for (int n = 2; n <= 999; ++n) {
        const std::string cand = base + "_rec" + std::to_string(n);
        if (!FileExists(ResolveMtasPath(tasDir, cand.c_str()))) {
            return cand;
        }
    }
    return base + "_copy";
}

bool BackupExistingTapeOfflineStudio(const std::string& tasDir, const std::string& cleanName) {
    if (tasDir.empty() || cleanName.empty()) return false;
    const std::string mtasPath = ResolveMtasPath(tasDir, cleanName.c_str());
    const std::string fpPath   = ResolveFpPath(tasDir, cleanName.c_str());
    if (mtasPath.empty()) return false;
    const bool hasMtas = FileExists(mtasPath);
    const bool hasFp   = !fpPath.empty() && FileExists(fpPath);
    if (!hasMtas && !hasFp) return false;

    const std::string bkDir = JoinPath(tasDir, "backups");
    ::CreateDirectoryA(bkDir.c_str(), nullptr);

    SYSTEMTIME st{};
    ::GetLocalTime(&st);
    char tsBuf[32]{};
    std::snprintf(tsBuf, sizeof(tsBuf), "%04u%02u%02u_%02u%02u%02u",
                  static_cast<unsigned>(st.wYear), static_cast<unsigned>(st.wMonth),
                  static_cast<unsigned>(st.wDay), static_cast<unsigned>(st.wHour),
                  static_cast<unsigned>(st.wMinute), static_cast<unsigned>(st.wSecond));
    const std::string bkPrefix = IsAutoTapeName(cleanName)
        ? ("auto_" + StripAutoPrefix(cleanName))
        : cleanName;
    std::string bkStem = bkPrefix + "_" + tsBuf;
    for (int s = 1; s <= 99; ++s) {
        if (!FileExists(JoinPath(bkDir, bkStem + ".mtas")) &&
            !FileExists(JoinPath(bkDir, bkStem + ".fp.bin"))) {
            break;
        }
        char sb[16]{};
        std::snprintf(sb, sizeof(sb), "_%02d", s);
        bkStem = bkPrefix + "_" + tsBuf + sb;
    }
    bool ok = false;
    if (hasMtas && ::CopyFileA(mtasPath.c_str(), JoinPath(bkDir, bkStem + ".mtas").c_str(), FALSE) != 0) ok = true;
    if (hasFp   && ::CopyFileA(fpPath.c_str(),   JoinPath(bkDir, bkStem + ".fp.bin").c_str(), FALSE) != 0) ok = true;
    return ok;
}

int DecodeFpHeadBreaks(std::uint32_t fpFlags) noexcept {
    return static_cast<int>((fpFlags & tas::kFpFlagEmHeadBreakMask) >> tas::kFpFlagEmHeadBreakShift);
}

int DecodeFpPhase(std::uint32_t fpFlags) noexcept {
    return static_cast<int>((fpFlags & tas::kFpFlagEmPhaseMask) >> tas::kFpFlagEmPhaseShift);
}

void FocusProcessWindow(std::uint32_t targetPid) noexcept {
    if (targetPid == 0U) return;
    struct EnumCtx {
        DWORD pid;
        HWND  hwnd;
    } ctx{ static_cast<DWORD>(targetPid), nullptr };
    ::EnumWindows(
        [](HWND hwnd, LPARAM lParam) -> BOOL {
            auto* c = reinterpret_cast<EnumCtx*>(lParam);
            if (!::IsWindowVisible(hwnd)) return TRUE;
            if (::GetWindow(hwnd, GW_OWNER) != nullptr) return TRUE;
            DWORD wpid = 0U;
            ::GetWindowThreadProcessId(hwnd, &wpid);
            if (wpid == c->pid) {
                c->hwnd = hwnd;
                return FALSE;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&ctx));
    if (ctx.hwnd) {
        if (::IsIconic(ctx.hwnd)) {
            ::ShowWindow(ctx.hwnd, SW_RESTORE);
        }
        ::SetForegroundWindow(ctx.hwnd);
    }
}

void FormatHotbarSummary(std::uint16_t mask, char* buf, std::size_t cap) noexcept {
    if (!buf || cap == 0U) return;
    if ((mask & tas::kHotbarAllMask) == 0U) {
        buf[0] = '-';
        buf[1] = '\0';
        return;
    }
    std::size_t pos = 0U;
    auto append = [&](const char* tok) {
        const std::size_t n = std::strlen(tok);
        if (pos > 0U && pos + 1U < cap) buf[pos++] = '+';
        const std::size_t avail = (pos < cap) ? (cap - 1U - pos) : 0U;
        const std::size_t cp = (n < avail) ? n : avail;
        if (cp > 0U) {
            std::memcpy(buf + pos, tok, cp);
            pos += cp;
        }
    };
    for (int i = 0; i < 4; ++i) {
        if ((mask & static_cast<std::uint16_t>(1U << i)) != 0U) {
            char t[8]{};
            std::snprintf(t, sizeof(t), "F%d", i + 1);
            append(t);
        }
    }
    for (int i = 0; i < 8; ++i) {
        if ((mask & static_cast<std::uint16_t>(1U << (4 + i))) != 0U) {
            char t[8]{};
            std::snprintf(t, sizeof(t), "K%d", i + 1);
            append(t);
        }
    }
    buf[pos] = '\0';
}

void FormatQuestTimer(double sec, char* buf, std::size_t cap) noexcept {
    if (!buf || cap == 0U) return;
    if (sec < 0.0 || !std::isfinite(sec)) {
        std::snprintf(buf, cap, "--:--.--");
        return;
    }
    const int totalCs = static_cast<int>(sec * 100.0 + 0.5);
    const int cs = totalCs % 100;
    const int totalSec = totalCs / 100;
    const int s = totalSec % 60;
    const int m = totalSec / 60;
    std::snprintf(buf, cap, "%02d:%02d.%02d", m, s, cs);
}

} // namespace

void TasStudioApp::SetStartupOptions(std::uint32_t attachPid,
                                     const char* attachSuffix,
                                     const char* initialTapePath) {
    startupPid_      = attachPid;
    startupSuffix_   = attachSuffix ? attachSuffix : "";
    startupTapePath_ = initialTapePath ? initialTapePath : "";
}

void TasStudioApp::DetectDefaultTasDir() {
    if (!startupTapePath_.empty()) {
        const std::size_t sep = startupTapePath_.find_last_of("\\/");
        if (sep != std::string::npos) {
            const std::string dir = startupTapePath_.substr(0U, sep);
            if (DirectoryExists(dir)) {
                tasDir_ = dir;
                return;
            }
        }
    }

    char exePath[MAX_PATH]{};
    if (::GetModuleFileNameA(nullptr, exePath, MAX_PATH) > 0U) {
        std::string dir(exePath);
        const std::size_t sep = dir.find_last_of("\\/");
        if (sep != std::string::npos) {
            dir.resize(sep);
            const std::string nearTas = JoinPath(dir, "tas");
            if (DirectoryExists(nearTas)) {
                tasDir_ = nearTas;
                return;
            }
        }
    }

    // Standard Steam install lookup via ProgramFiles(x86) environment variable
    char pf86[MAX_PATH]{};
    if (::GetEnvironmentVariableA("ProgramFiles(x86)", pf86, MAX_PATH) > 0U) {
        const std::string steamTas = std::string(pf86) +
            "\\Steam\\steamapps\\common\\Monster Hunter World\\nativePC\\plugins\\mhw_rng\\tas";
        if (DirectoryExists(steamTas)) {
            tasDir_ = steamTas;
            return;
        }
    }

    tasDir_ = ".";
}

void TasStudioApp::Init() {
    DetectDefaultTasDir();
    ScanLocalTapeList();

    if (startupPid_ != 0U) {
        const char* suf = startupSuffix_.empty() ? nullptr : startupSuffix_.c_str();
        if (ipc_.Connect(startupPid_, suf)) {
            if (ipc_.RemoteInfo().tasDir[0] != '\0') {
                tasDir_ = ipc_.RemoteInfo().tasDir;
                ScanLocalTapeList();
            }
            if (ipc_.RemoteInfo().tapeName[0] != '\0') {
                std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", ipc_.RemoteInfo().tapeName);
            }
            SetStatusBanner("Attached to PID " + std::to_string(startupPid_));
            SyncFramesFromRemote();
            RefreshBetterInqSets(/*forceAutoMatch=*/true);
            return;
        }
        SetStatusBanner("Startup attach failed: " + ipc_.LastError(), true);
    }

    if (!startupTapePath_.empty()) {
        LoadOfflineTapeByName(startupTapePath_.c_str());
    } else if (!availableTapes_.empty()) {
        // Pre-populate tape name with first available manual tape (prefer p2_nova if present)
        const auto it = std::find(availableTapes_.begin(), availableTapes_.end(), std::string("p2_nova"));
        std::string pick;
        if (it != availableTapes_.end()) {
            pick = *it;
        } else {
            const auto firstManual = std::find_if(availableTapes_.begin(), availableTapes_.end(),
                                                  [](const std::string& n) { return !IsAutoTapeName(n); });
            pick = (firstManual != availableTapes_.end()) ? *firstManual : availableTapes_.front();
        }
        std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", pick.c_str());
        LoadOfflineTapeByName(pick.c_str());
    }
}

void TasStudioApp::Shutdown() {
    ipc_.Disconnect();
}

void TasStudioApp::SetStatusBanner(const std::string& msg, bool isErr) {
    statusMsg_   = msg;
    statusIsErr_ = isErr;
}

void TasStudioApp::ScanLocalTapeList() {
    availableTapes_.clear();
    if (tasDir_.empty()) return;

    std::vector<std::string> manualTapes;
    {
        const std::string pattern = JoinPath(tasDir_, "*.mtas");
        WIN32_FIND_DATAA fd{};
        HANDLE hFind = ::FindFirstFileA(pattern.c_str(), &fd);
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0U) {
                    manualTapes.push_back(StripMtasExt(fd.cFileName));
                }
            } while (::FindNextFileA(hFind, &fd));
            ::FindClose(hFind);
        }
        std::sort(manualTapes.begin(), manualTapes.end());
    }

    std::vector<std::string> autoTapes;
    const std::string autoDir = JoinPath(tasDir_, "auto");
    if (DirectoryExists(autoDir)) {
        const std::string pattern = JoinPath(autoDir, "*.mtas");
        WIN32_FIND_DATAA fd{};
        HANDLE hFind = ::FindFirstFileA(pattern.c_str(), &fd);
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0U) {
                    const std::string cleanStem = SanitizeTapeStemStudio(fd.cFileName, 58U);
                    if (!cleanStem.empty()) {
                        autoTapes.push_back("auto/" + cleanStem);
                    }
                }
            } while (::FindNextFileA(hFind, &fd));
            ::FindClose(hFind);
        }
        // Newest auto-recorded runs first (descending timestamp order)
        std::sort(autoTapes.begin(), autoTapes.end(),
                  [](const std::string& a, const std::string& b) { return a > b; });
    }

    availableTapes_.reserve(manualTapes.size() + autoTapes.size());
    availableTapes_.insert(availableTapes_.end(), manualTapes.begin(), manualTapes.end());
    availableTapes_.insert(availableTapes_.end(), autoTapes.begin(), autoTapes.end());
    branchesDirty_ = true;
}

void TasStudioApp::RefreshBranches() {
    ScanLocalTapeList();
    branches_.clear();
    branches_.reserve(availableTapes_.size());
    for (const std::string& name : availableTapes_) {
        BranchSummary bs{};
        bs.name    = name;
        bs.isAuto  = IsAutoTapeName(name);
        bs.autoTag = static_cast<std::uint8_t>(ClassifyAutoTapeTag(name));
        const std::string mtasPath = ResolveMtasPath(tasDir_, name.c_str());
        const std::string fpPath   = ResolveFpPath(tasDir_, name.c_str());

        tas::TasTapeMeta meta{};
        std::vector<tas::TasTapeMarker> mks;
        if (!mtasPath.empty() && tas::LoadTapeMtasHeaderOnly(mtasPath.c_str(), meta, mks, nullptr)) {
            bs.totalFrames      = meta.totalFrames;
            bs.rerecords        = meta.rerecords;
            bs.tapeFps          = (meta.fps >= 30.0f && meta.fps <= 240.0f) ? meta.fps : 60.0f;
            bs.rngMasterSeed    = meta.rngMasterSeed;
            bs.hasRngMasterSeed = meta.hasRngMasterSeed;
            bs.branchTag        = meta.branch;
            bs.parentBranch     = meta.parentBranch;
            bs.thkPreset        = meta.rngThkPreset;
            bs.critMode         = meta.rngCritMode.empty() ? "vanilla" : meta.rngCritMode;
            bs.sweetspotMode    = meta.rngSweetspotMode.empty() ? "vanilla" : meta.rngSweetspotMode;
            bs.biqSetId         = meta.biqSetId;
            bs.biqSetName       = meta.biqSetName;
            bs.biqEquip         = meta.biqEquip;
            bs.biqItemStore     = meta.biqItemStore;
            bs.markers          = std::move(mks);
        }

        if (!fpPath.empty() && FileExists(fpPath)) {
            if (tas::LoadFingerprintsBin(fpPath.c_str(), bs.fps, nullptr) && !bs.fps.empty()) {
                bs.hasFp = true;
                const auto& lastFp = bs.fps.back();
                bs.finalHasEm     = (lastFp.flags & tas::kFpFlagHasEm013) != 0U;
                bs.finalEmHp      = lastFp.emCurHp;
                bs.finalHeadBrkHp = lastFp.emHeadBreakHp;
                bs.finalHeadBrks  = DecodeFpHeadBreaks(lastFp.flags);
                bs.finalPhase     = DecodeFpPhase(lastFp.flags);
                if (bs.totalFrames == 0U) {
                    bs.totalFrames = static_cast<std::uint32_t>(bs.fps.size());
                }
            }
        }
        branches_.push_back(std::move(bs));
    }
    branchesDirty_ = false;
}

void TasStudioApp::ScanBackups() {
    backups_.clear();
    if (tasDir_.empty()) return;
    const std::string bkDir = JoinPath(tasDir_, "backups");
    if (!DirectoryExists(bkDir)) return;

    const std::string pattern = JoinPath(bkDir, "*.mtas");
    WIN32_FIND_DATAA fd{};
    HANDLE h = ::FindFirstFileA(pattern.c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) continue;
        const std::string stem = StripMtasExt(fd.cFileName);
        BackupEntry be{};
        be.backupBase = stem;
        if (!ParseBackupStemStudio(stem, be.origTapeName, be.timestampLabel)) {
            be.origTapeName   = stem;
            be.timestampLabel = "(manual)";
        }
        const std::string mtasPath = JoinPath(bkDir, stem + ".mtas");
        const std::string fpPath   = JoinPath(bkDir, stem + ".fp.bin");
        be.hasFp = FileExists(fpPath);
        tas::TasTapeMeta meta{};
        std::vector<tas::TasTapeMarker> mks;
        if (tas::LoadTapeMtasHeaderOnly(mtasPath.c_str(), meta, mks, nullptr)) {
            be.totalFrames = meta.totalFrames;
            be.tapeFps     = (meta.fps >= 30.0f && meta.fps <= 240.0f) ? meta.fps : 60.0f;
        }
        backups_.push_back(std::move(be));
    } while (::FindNextFileA(h, &fd) != 0);
    ::FindClose(h);

    // Sort newest timestamp first
    std::sort(backups_.begin(), backups_.end(),
              [](const BackupEntry& a, const BackupEntry& b) {
                  if (a.timestampLabel != b.timestampLabel) return a.timestampLabel > b.timestampLabel;
                  return a.backupBase > b.backupBase;
              });
}

bool TasStudioApp::RestoreBackupEntry(const BackupEntry& bk) {
    if (tasDir_.empty() || bk.backupBase.empty() || bk.origTapeName.empty()) return false;
    const std::string bkDir   = JoinPath(tasDir_, "backups");
    const std::string srcMtas = JoinPath(bkDir, bk.backupBase + ".mtas");
    const std::string srcFp   = JoinPath(bkDir, bk.backupBase + ".fp.bin");
    if (!FileExists(srcMtas)) {
        SetStatusBanner("Backup file missing: " + srcMtas, true);
        return false;
    }

    // Safety first: back up whatever is currently at `<origTapeName>` before restoring!
    (void)BackupExistingTapeOfflineStudio(tasDir_, bk.origTapeName);

    const std::string dstMtas = JoinPath(tasDir_, bk.origTapeName + ".mtas");
    const std::string dstFp   = JoinPath(tasDir_, bk.origTapeName + ".fp.bin");
    if (::CopyFileA(srcMtas.c_str(), dstMtas.c_str(), FALSE) == 0) {
        SetStatusBanner("Failed to restore backup into " + dstMtas, true);
        return false;
    }
    if (FileExists(srcFp)) {
        (void)::CopyFileA(srcFp.c_str(), dstFp.c_str(), FALSE);
    }

    std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", bk.origTapeName.c_str());
    ScanLocalTapeList();
    branchesDirty_ = true;
    ScanBackups();

    if (ipc_.IsConnected()) {
        std::string msg;
        if (ipc_.LoadTape(bk.origTapeName.c_str(), &msg)) {
            FinalizeRemoteLoadUi(bk.origTapeName.c_str());
        }
    } else {
        LoadOfflineTapeByName(bk.origTapeName.c_str());
    }
    SetStatusBanner("Restored '" + bk.origTapeName + "' from backup (" + bk.timestampLabel + ", " +
                    std::to_string(bk.totalFrames) + "F)");
    return true;
}

void TasStudioApp::LaunchRecordDirect(const char* targetName) {
    if (!ipc_.IsConnected()) return;
    std::string msg;
    const bool ok = ipc_.StartRecord(targetName, true, static_cast<std::uint32_t>(questIdInput_),
                                     &msg, selectedBiqSetId_);
    if (ok) {
        if (targetName && targetName[0] != '\0') {
            std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", targetName);
        }
        FocusProcessWindow(ipc_.ConnectedPid());
    }
    SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
}

void TasStudioApp::RequestRecordWithGuard() {
    if (!ipc_.IsConnected()) return;
    const std::string clean = SanitizeBranchNameStudio(tapeNameBuf_);
    const std::string checkName = clean.empty() ? std::string("default") : clean;
    const std::string existingPath = ResolveMtasPath(tasDir_, checkName.c_str());
    if (!existingPath.empty() && FileExists(existingPath)) {
        recGuardOrigName_   = checkName;
        recGuardOrigFrames_ = 0U;
        recGuardOrigFps_    = 60.0f;
        tas::TasTapeMeta meta{};
        std::vector<tas::TasTapeMarker> mks;
        if (tas::LoadTapeMtasHeaderOnly(existingPath.c_str(), meta, mks, nullptr)) {
            recGuardOrigFrames_ = meta.totalFrames;
            recGuardOrigFps_    = (meta.fps >= 30.0f && meta.fps <= 240.0f) ? meta.fps : 60.0f;
        }
        const std::string copyName = SuggestCopyTapeNameStudio(tasDir_, checkName);
        std::snprintf(recGuardCopyBuf_, sizeof(recGuardCopyBuf_), "%s", copyName.c_str());
        openRecGuardModal_ = true;
        return;
    }
    LaunchRecordDirect(checkName.c_str());
}

bool TasStudioApp::LoadOfflineTapeByName(const char* nameOrPath) {
    const std::string fullPath = ResolveMtasPath(tasDir_, nameOrPath);
    if (fullPath.empty() || !FileExists(fullPath)) {
        SetStatusBanner("Offline tape not found: " + fullPath, true);
        return false;
    }

    tas::PagedFrameBuffer buf;
    tas::TasTapeMeta meta{};
    std::vector<tas::TasTapeMarker> mks;
    std::string err;
    if (!tas::LoadTapeMtas(fullPath.c_str(), buf, meta, mks, &err)) {
        SetStatusBanner("Load failed: " + err, true);
        return false;
    }

    const std::uint32_t n = buf.size();
    frames_.resize(n);
    for (std::uint32_t i = 0U; i < n; ++i) {
        buf.tryGet(i, frames_[i]);
    }
    offlineMeta_ = std::move(meta);
    markers_     = std::move(mks);
    if (offlineMeta_.questId > 0U) {
        questIdInput_      = static_cast<int>(offlineMeta_.questId);
        questIdUserEdited_ = false;
    }
    undoStack_.clear();
    redoStack_.clear();
    offlineDirty_ = false;
    selStart_ = 0;
    selEnd_   = 0;
    lastEditedFrame_ = 0;
    biqUserPicked_   = false;
    EvaluateBiqAutoMatch(/*forceResetSelection=*/true);

    // Extract logical name into tapeNameBuf_ (preserving `auto/<stem>` for auto-recorded tapes)
    std::string displayName;
    if (nameOrPath && IsAutoTapeName(std::string(nameOrPath))) {
        displayName = SanitizeTapeNameStudio(nameOrPath);
    }
    if (displayName.empty()) {
        std::string base = fullPath;
        const std::size_t sep = base.find_last_of("\\/");
        std::string parentDir = (sep != std::string::npos) ? base.substr(0U, sep) : std::string();
        if (sep != std::string::npos) base = base.substr(sep + 1U);
        base = StripMtasExt(base);
        const std::string autoDir = JoinPath(tasDir_, "auto");
        if (!parentDir.empty() && !autoDir.empty() && ::_stricmp(parentDir.c_str(), autoDir.c_str()) == 0) {
            displayName = "auto/" + base;
        } else {
            displayName = base;
        }
    }
    std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", displayName.c_str());
    if (IsAutoTapeName(displayName)) {
        const std::string manualStem = SanitizeBranchNameStudio(displayName.c_str());
        if (!manualStem.empty()) {
            std::snprintf(forkNameBuf_, sizeof(forkNameBuf_), "%s", manualStem.c_str());
        }
    }

    char msg[192]{};
    std::snprintf(msg, sizeof(msg), "Loaded offline '%s' (%u frames, %zu markers)",
                  displayName.c_str(), static_cast<unsigned>(n), markers_.size());
    SetStatusBanner(msg, false);
    return true;
}

bool TasStudioApp::SaveOfflineTapeByName(const char* nameOrPath) {
    const std::string fullPath = ResolveMtasPath(tasDir_, nameOrPath);
    if (fullPath.empty()) {
        SetStatusBanner("Empty or invalid tape name", true);
        return false;
    }
    if (nameOrPath && IsAutoTapeName(std::string(nameOrPath)) && !tasDir_.empty()) {
        ::CreateDirectoryA(JoinPath(tasDir_, "auto").c_str(), nullptr);
    }

    tas::PagedFrameBuffer buf;
    buf.resize(static_cast<std::uint32_t>(frames_.size()));
    for (std::uint32_t i = 0U; i < static_cast<std::uint32_t>(frames_.size()); ++i) {
        buf.setFrame(i, frames_[i]);
    }
    offlineMeta_.totalFrames = buf.size();
    const std::string cleanBackupName = (nameOrPath && IsAutoTapeName(std::string(nameOrPath)))
        ? SanitizeTapeNameStudio(nameOrPath)
        : SanitizeBranchNameStudio(
              (fullPath.find_last_of("\\/") != std::string::npos)
                  ? fullPath.substr(fullPath.find_last_of("\\/") + 1U).c_str()
                  : fullPath.c_str());
    if (!cleanBackupName.empty()) {
        (void)BackupExistingTapeOfflineStudio(tasDir_, cleanBackupName);
    }
    std::string err;
    if (!tas::SaveTapeMtas(fullPath.c_str(), buf, offlineMeta_, markers_, &err)) {
        SetStatusBanner("Save failed: " + err, true);
        return false;
    }
    offlineDirty_ = false;
    ScanLocalTapeList();
    char msg[192]{};
    std::snprintf(msg, sizeof(msg), "Saved offline '%s' (%u frames)",
                  fullPath.c_str(), static_cast<unsigned>(buf.size()));
    SetStatusBanner(msg, false);
    return true;
}

void TasStudioApp::EvaluateBiqAutoMatch(bool forceResetSelection) {
    const bool conn = ipc_.IsConnected() && hasShm_;
    const bool sameLoadedTape = conn && (std::strcmp(tapeNameBuf_, shm_.tapeName) == 0);
    const bool hasSelectedDiskMeta = hasCachedTapeRng_ && (cachedTapeRngName_ == tapeNameBuf_);

    // When the user picked a different tape in the dropdown without clicking Load yet,
    // preview/match against that selected tape's on-disk header instead of the previously
    // loaded engine tape; once loaded (sameLoadedTape), live SHM reflects Bind-to-Tape edits.
    std::int32_t tapeSetId = -1;
    std::string  tapeSetName;
    if (conn) {
        if (sameLoadedTape) {
            tapeSetId   = shm_.tapeBiqSetId;
            tapeSetName = std::string(shm_.tapeBiqSetName);
        } else if (hasSelectedDiskMeta) {
            tapeSetId   = cachedTapeRngMeta_.biqSetId;
            tapeSetName = cachedTapeRngMeta_.biqSetName;
        } else {
            tapeSetId   = shm_.tapeBiqSetId;
            tapeSetName = std::string(shm_.tapeBiqSetName);
        }
    } else {
        tapeSetId   = offlineMeta_.biqSetId;
        tapeSetName = offlineMeta_.biqSetName;
    }

    const std::uint32_t activeTapeQuestId = conn
        ? ((hasSelectedDiskMeta && cachedTapeRngMeta_.questId > 0U) ? cachedTapeRngMeta_.questId : 0U)
        : ((!frames_.empty() && offlineMeta_.questId > 0U)
               ? offlineMeta_.questId
               : ((hasSelectedDiskMeta && cachedTapeRngMeta_.questId > 0U) ? cachedTapeRngMeta_.questId : 0U));

    biqMatchState_     = BiqMatchState::None;
    biqMatchedLocalId_ = -1;

    if (tapeSetId > 0) {
        bool exactFound = false;
        for (const auto& s : biqSets_) {
            if (s.id == tapeSetId && (tapeSetName.empty() || tapeSetName == s.name)) {
                exactFound         = true;
                biqMatchState_     = BiqMatchState::Exact;
                biqMatchedLocalId_ = s.id;
                break;
            }
        }
        if (!exactFound && !tapeSetName.empty()) {
            std::int32_t matchId = -1;
            int          matchCnt = 0;
            for (const auto& s : biqSets_) {
                if (tapeSetName == s.name) {
                    matchId = s.id;
                    ++matchCnt;
                }
            }
            if (matchCnt == 1 && matchId > 0) {
                biqMatchState_     = BiqMatchState::RemappedByName;
                biqMatchedLocalId_ = matchId;
            } else {
                biqMatchState_     = BiqMatchState::Mismatch;
                biqMatchedLocalId_ = -1;
            }
        } else if (!exactFound) {
            biqMatchState_     = BiqMatchState::Mismatch;
            biqMatchedLocalId_ = -1;
        }
    }

    if (forceResetSelection || !biqUserPicked_) {
        if (biqMatchState_ == BiqMatchState::Exact || biqMatchState_ == BiqMatchState::RemappedByName) {
            selectedBiqSetId_ = biqMatchedLocalId_;
        } else if (biqMatchState_ == BiqMatchState::Mismatch) {
            // Cross-user or missing loadout: NEVER silently auto-equip a wrong local set!
            selectedBiqSetId_ = tas::kBiqSetSkip;
        } else {
            // No loadout recorded in tape (e.g. before Rec -r or pre-#126 AutoRec tape):
            // Default to live activeSet ONLY when it does not belong to a DIFFERENT quest
            // than the selected tape (avoids silently applying a Q66845 loadout onto a Q651 tape!).
            selectedBiqSetId_ = tas::kBiqSetSkip;
            if (conn && shm_.biqActiveSetId > 0) {
                for (const auto& s : biqSets_) {
                    if (s.id == shm_.biqActiveSetId) {
                        const bool questConflict = (activeTapeQuestId > 0U &&
                                                    s.quest > 0 &&
                                                    static_cast<std::uint32_t>(s.quest) != activeTapeQuestId);
                        if (!questConflict) {
                            selectedBiqSetId_ = s.id;
                        }
                        break;
                    }
                }
            }
        }
    }

    // Auto-sync `Q` box from selected Better-IN-Q set's quest when user hasn't manually edited `Q`
    // and no tape with an explicit questId is selected/loaded.
    const bool hasLoadedTapeQuest = (activeTapeQuestId > 0U);
    if (!questIdUserEdited_ && !hasLoadedTapeQuest && selectedBiqSetId_ > 0) {
        for (const auto& s : biqSets_) {
            if (s.id == selectedBiqSetId_ && s.quest > 0) {
                questIdInput_ = static_cast<int>(s.quest);
                break;
            }
        }
    }
}

void TasStudioApp::OnTapeSelectionChangedInUi() {
    RefreshSelectedTapeRngHeader(/*force=*/true);
    if (hasCachedTapeRng_ && cachedTapeRngMeta_.questId > 0U) {
        questIdInput_      = static_cast<int>(cachedTapeRngMeta_.questId);
        questIdUserEdited_ = false;
    }
    biqUserPicked_ = false;
    EvaluateBiqAutoMatch(/*forceResetSelection=*/true);
}

void TasStudioApp::FinalizeRemoteLoadUi(const char* loadedTapeName) {
    // Poll SHM immediately (engine publishes synchronously in TasIpcOp::LoadTape) so
    // `shm_.tapeName` & `shm_.tapeBiqSetId` are never stale before SyncFramesFromRemote.
    if (ipc_.PollShm(shm_)) {
        hasShm_ = true;
    }
    hasSyncedOnce_ = false;
    SyncFramesFromRemote(/*clearUndo=*/true, ipc_.LastRespTotalFrames(), loadedTapeName);
    RefreshSelectedTapeRngHeader(/*force=*/true);
    if (hasCachedTapeRng_ && cachedTapeRngMeta_.questId > 0U) {
        questIdInput_      = static_cast<int>(cachedTapeRngMeta_.questId);
        questIdUserEdited_ = false;
    }
    if (hasShm_) {
        lastTapeBiqSigId_       = shm_.tapeBiqSetId;
        lastTapeBiqSigName_     = std::string(shm_.tapeBiqSetName);
        lastTapeBiqSigTapeName_ = std::string(shm_.tapeName);
        lastLiveBiqActiveSetId_ = shm_.biqActiveSetId;
    }
    biqUserPicked_ = false;
    EvaluateBiqAutoMatch(/*forceResetSelection=*/true);
}

void TasStudioApp::RefreshBetterInqSets(bool forceAutoMatch) {
    lastBiqRefreshMs_ = ::GetTickCount64();
    if (!ipc_.IsConnected()) {
        biqSets_.clear();
        biqSetsLoadedOnce_ = false;
        EvaluateBiqAutoMatch(forceAutoMatch);
        return;
    }
    std::vector<tas::TasIpcBiqSetEntry> fetched;
    if (ipc_.GetBetterInqSets(fetched)) {
        biqSets_           = std::move(fetched);
        biqSetsLoadedOnce_ = true;
    }
    EvaluateBiqAutoMatch(forceAutoMatch);
}

void TasStudioApp::PollConnectionAndShm() {
    const std::uint64_t nowMs = ::GetTickCount64();
    if (!ipc_.IsConnected()) {
        hasShm_            = false;
        biqSetsLoadedOnce_ = false;
        bool probedThisTick = false;
        if (autoConnect_ && (nowMs - lastReconnectMs_) >= 500ULL) {
            lastReconnectMs_ = nowMs;
            const std::uint32_t pid = (startupPid_ != 0U)
                ? startupPid_
                : StudioIpcClient::FindMhwProcessId();
            if (startupPid_ == 0U) {
                detectedMhwPid_ = pid;
                lastMhwProbeMs_ = nowMs;
                probedThisTick  = true;
            }
            if (pid != 0U) {
                const char* suf = startupSuffix_.empty() ? nullptr : startupSuffix_.c_str();
                if (ipc_.Connect(pid, suf)) {
                    detectedMhwPid_  = pid;
                    lastLaunchMhwMs_ = 0ULL;
                    if (ipc_.RemoteInfo().tasDir[0] != '\0') {
                        tasDir_ = ipc_.RemoteInfo().tasDir;
                        ScanLocalTapeList();
                    }
                    if (ipc_.RemoteInfo().tapeName[0] != '\0') {
                        std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", ipc_.RemoteInfo().tapeName);
                    }
                    hasSyncedOnce_          = false;
                    biqSetsLoadedOnce_      = false;
                    biqUserPicked_          = false;
                    lastTapeBiqSigId_       = -999;
                    lastLiveBiqActiveSetId_ = -999;
                    lastTapeBiqSigName_.clear();
                    lastTapeBiqSigTapeName_.clear();
                    SetStatusBanner("Connected to MonsterHunterWorld.exe (PID " + std::to_string(pid) + ")");
                }
            }
        }
        if (!ipc_.IsConnected() && !probedThisTick &&
            (lastMhwProbeMs_ == 0ULL || (nowMs - lastMhwProbeMs_) >= 1000ULL)) {
            detectedMhwPid_ = StudioIpcClient::FindMhwProcessId();
            lastMhwProbeMs_ = nowMs;
        }
        return;
    }
    detectedMhwPid_  = ipc_.ConnectedPid();
    lastLaunchMhwMs_ = 0ULL;

    if (ipc_.PollShm(shm_)) {
        hasShm_ = true;
        const bool isRec          = (shm_.mode == 1U);
        const bool curAutoRecAct  = StudioIpcClient::IsAutoRecActive(shm_);
        const bool autoRecReset   = hasSyncedOnce_ && lastAutoRecActive_ && curAutoRecAct &&
                                    isRec && (shm_.totalFrames < frames_.size());
        if ((lastAutoRecActive_ && !curAutoRecAct) || autoRecReset) {
            // An AutoRec run just finished or reset and saved to `tas\auto\` -> refresh list immediately
            ScanLocalTapeList();
        }
        lastAutoRecActive_ = curAutoRecAct;

        if (!hasSyncedOnce_) {
            SyncFramesFromRemote(/*clearUndo=*/true);
            RefreshBetterInqSets(/*forceAutoMatch=*/true);
        } else if (isRec) {
            // During live 60Hz recording, tail-append new frames throttled (~8Hz) instead of O(N^2) full resync!
            if (shm_.totalFrames < frames_.size()) {
                SyncFramesFromRemote(/*clearUndo=*/true);
            } else if (shm_.totalFrames > frames_.size() && (nowMs - lastTailSyncMs_) >= 125ULL) {
                lastTailSyncMs_ = nowMs;
                SyncRecordingTailFromRemote(shm_.totalFrames);
            }
        } else if (shm_.tapeEditGen != lastSyncedEditGen_) {
            const bool pausedRecTail =
                (shm_.mode == 3U) &&
                ((shm_.flags & tas::kShmFlagPausedFromRec) != 0U) &&
                (shm_.totalFrames > frames_.size()) &&
                ((shm_.totalFrames - frames_.size()) <= 64U);
            if (pausedRecTail) {
                SyncRecordingTailFromRemote(shm_.totalFrames);
            } else {
                SyncFramesFromRemote(/*clearUndo=*/true);
            }
        }

        const bool biqOnline = (shm_.flags & tas::kShmFlagBiqConnected) != 0U;
        if (biqOnline && (!biqSetsLoadedOnce_ || (biqSets_.empty() && (nowMs - lastBiqRefreshMs_) >= 5000ULL))) {
            RefreshBetterInqSets(/*forceAutoMatch=*/!biqUserPicked_);
        }

        const std::string curTapeBiqName(shm_.tapeBiqSetName);
        const std::string curTapeName(shm_.tapeName);
        if (shm_.tapeBiqSetId != lastTapeBiqSigId_ ||
            curTapeBiqName != lastTapeBiqSigName_ ||
            curTapeName != lastTapeBiqSigTapeName_) {
            lastTapeBiqSigId_       = shm_.tapeBiqSetId;
            lastTapeBiqSigName_     = curTapeBiqName;
            lastTapeBiqSigTapeName_ = curTapeName;
            lastLiveBiqActiveSetId_ = shm_.biqActiveSetId;
            biqUserPicked_          = false;
            RefreshSelectedTapeRngHeader(/*force=*/false);
            EvaluateBiqAutoMatch(/*forceResetSelection=*/true);
        } else if (biqOnline && shm_.biqActiveSetId != lastLiveBiqActiveSetId_) {
            lastLiveBiqActiveSetId_ = shm_.biqActiveSetId;
            if (!biqUserPicked_ && shm_.tapeBiqSetId <= 0) {
                EvaluateBiqAutoMatch(/*forceResetSelection=*/false);
            }
        }
    } else if (!ipc_.IsConnected()) {
        hasShm_                 = false;
        biqSetsLoadedOnce_      = false;
        lastAutoRecActive_      = false;
        lastLiveBiqActiveSetId_ = -999;
        lastTapeBiqSigTapeName_.clear();
        SetStatusBanner(ipc_.LastError(), true);
    }
}

void TasStudioApp::SyncRecordingTailFromRemote(std::uint32_t remoteTotal) {
    if (!ipc_.IsConnected() || remoteTotal <= frames_.size()) return;
    constexpr std::uint32_t kChunk = 2048U;
    std::uint32_t offset = static_cast<std::uint32_t>(frames_.size());
    while (offset < remoteTotal) {
        const std::uint32_t want = std::min<std::uint32_t>(kChunk, remoteTotal - offset);
        std::vector<tas::TasFrame> batch;
        if (!ipc_.GetFramesRange(offset, want, batch)) {
            return;
        }
        if (batch.empty()) break;
        frames_.insert(frames_.end(), batch.begin(), batch.end());
        offset += static_cast<std::uint32_t>(batch.size());
        if (batch.size() < want) break;
    }
    lastSyncedEditGen_ = ipc_.LastRespEditGen();
}

void TasStudioApp::SyncFramesFromRemote(bool clearUndo,
                                        std::uint32_t overrideTotal,
                                        const char* overrideTapeName) {
    if (!ipc_.IsConnected()) return;

    const std::uint32_t total = (overrideTotal != 0xFFFFFFFFU) ? overrideTotal : shm_.totalFrames;
    std::vector<tas::TasFrame> pulled;
    pulled.reserve(total);

    constexpr std::uint32_t kChunk = 2048U;
    std::uint32_t offset = 0U;
    while (offset < total) {
        const std::uint32_t want = std::min<std::uint32_t>(kChunk, total - offset);
        std::vector<tas::TasFrame> batch;
        if (!ipc_.GetFramesRange(offset, want, batch)) {
            SetStatusBanner("Frame sync failed: " + ipc_.LastError(), true);
            return;
        }
        if (batch.empty()) break;
        pulled.insert(pulled.end(), batch.begin(), batch.end());
        offset += static_cast<std::uint32_t>(batch.size());
        if (batch.size() < want) break;
    }

    frames_ = std::move(pulled);
    ipc_.GetMarkers(markers_);
    lastSyncedEditGen_ = (ipc_.LastRespEditGen() != 0ULL) ? ipc_.LastRespEditGen() : shm_.tapeEditGen;
    hasSyncedOnce_     = true;
    offlineDirty_      = false;

    const std::string remoteName = (overrideTapeName && overrideTapeName[0] != '\0')
        ? std::string(overrideTapeName)
        : (shm_.tapeName[0] ? std::string(shm_.tapeName)
                            : std::string(ipc_.RemoteInfo().tapeName));
    if (clearUndo || (!remoteName.empty() && remoteName != lastSyncedTapeName_)) {
        undoStack_.clear();
        redoStack_.clear();
        lastSyncedTapeName_ = remoteName;
    }

    if (!remoteName.empty()) {
        std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", remoteName.c_str());
    }
    RefreshSelectedTapeRngHeader(/*force=*/false);
    if (!frames_.empty() && hasCachedTapeRng_ && cachedTapeRngMeta_.questId > 0U && !questIdUserEdited_) {
        questIdInput_ = static_cast<int>(cachedTapeRngMeta_.questId);
    }
    if (shm_.slowFactor >= 1U) {
        slowFactorInput_ = static_cast<int>(shm_.slowFactor);
    }
    if (!frames_.empty()) {
        const std::int32_t maxIdx = static_cast<std::int32_t>(frames_.size()) - 1;
        selStart_ = std::clamp(selStart_, 0, maxIdx);
        selEnd_   = std::clamp(selEnd_, selStart_, maxIdx);
    } else {
        selStart_ = 0;
        selEnd_   = 0;
    }
}

void TasStudioApp::RecomputeEdgesForRange(std::uint32_t firstFrame, std::uint32_t lastFrame) {
    if (frames_.empty()) return;
    const std::uint32_t maxIdx = static_cast<std::uint32_t>(frames_.size()) - 1U;
    const std::uint32_t start  = std::min(firstFrame, maxIdx);
    const std::uint32_t end    = std::min(lastFrame + 1U, maxIdx);
    for (std::uint32_t i = start; i <= end; ++i) {
        const std::uint32_t prevP0 = (i > 0U) ? frames_[i - 1U].pad[0].on : 0U;
        const std::uint32_t prevP1 = (i > 0U) ? frames_[i - 1U].pad[1].on : 0U;
        const std::uint16_t prevKb = (i > 0U) ? frames_[i - 1U].kbmHotbarOn : 0U;
        frames_[i].pad[0].trg    = frames_[i].pad[0].on & ~prevP0;
        frames_[i].pad[0].rel    = (~frames_[i].pad[0].on) & prevP0;
        frames_[i].pad[0].rep    = frames_[i].pad[0].trg;
        frames_[i].pad[1].trg    = frames_[i].pad[1].on & ~prevP1;
        frames_[i].pad[1].rel    = (~frames_[i].pad[1].on) & prevP1;
        frames_[i].pad[1].rep    = frames_[i].pad[1].trg;
        frames_[i].kbmHotbarTrig = static_cast<std::uint16_t>(frames_[i].kbmHotbarOn & ~prevKb);
        frames_[i].kbmHotbarRel  = static_cast<std::uint16_t>((~frames_[i].kbmHotbarOn) & prevKb);
    }
}

bool TasStudioApp::PushFramesRangeToRemote(std::uint32_t startFrame, std::uint32_t count) {
    if (!ipc_.IsConnected()) return true;
    if (count == 0U || startFrame >= frames_.size()) return true;
    const std::uint32_t clamped = std::min<std::uint32_t>(
        count, static_cast<std::uint32_t>(frames_.size()) - startFrame);
    constexpr std::uint32_t kBatch = 2048U;
    std::uint32_t done = 0U;
    std::string msg;
    while (done < clamped) {
        const std::uint32_t n = std::min<std::uint32_t>(kBatch, clamped - done);
        if (!ipc_.SetFramesRange(startFrame + done, frames_.data() + startFrame + done, n, &msg)) {
            SetStatusBanner("Remote SetFramesRange failed: " + (msg.empty() ? ipc_.LastError() : msg), true);
            return false;
        }
        lastSyncedEditGen_ = ipc_.LastRespEditGen();
        done += n;
    }
    return true;
}

bool TasStudioApp::ApplyFrameEdit(std::uint32_t startFrame,
                                  const std::vector<tas::TasFrame>& newFrames,
                                  bool recordUndo,
                                  bool recomputeEdges) {
    if (newFrames.empty() || startFrame >= frames_.size()) return false;
    const std::uint32_t count = std::min<std::uint32_t>(
        static_cast<std::uint32_t>(newFrames.size()),
        static_cast<std::uint32_t>(frames_.size()) - startFrame);

    const std::uint32_t snapCount = recomputeEdges
        ? std::min<std::uint32_t>(count + 1U, static_cast<std::uint32_t>(frames_.size()) - startFrame)
        : count;

    std::vector<tas::TasFrame> beforeSnap(frames_.begin() + startFrame, frames_.begin() + startFrame + snapCount);
    for (std::uint32_t i = 0U; i < count; ++i) {
        frames_[startFrame + i] = newFrames[i];
    }
    if (recomputeEdges) {
        RecomputeEdgesForRange(startFrame, startFrame + count - 1U);
    }

    if (!PushFramesRangeToRemote(startFrame, snapCount)) {
        // Roll back local frames so Studio stays in sync with remote engine
        for (std::uint32_t i = 0U; i < snapCount; ++i) {
            frames_[startFrame + i] = beforeSnap[i];
        }
        return false;
    }

    if (recordUndo) {
        UndoEntry entry{};
        entry.kind           = UndoEntry::Kind::ReplaceRange;
        entry.startFrame     = startFrame;
        entry.recomputeEdges = recomputeEdges;
        entry.beforeFrames   = std::move(beforeSnap);
        entry.afterFrames.assign(frames_.begin() + startFrame, frames_.begin() + startFrame + snapCount);
        undoStack_.push_back(std::move(entry));
        if (undoStack_.size() > kMaxUndoEntries) undoStack_.pop_front();
        redoStack_.clear();
    }

    lastEditedFrame_ = static_cast<std::int32_t>(startFrame + count - 1U);
    offlineDirty_    = true;

    char msg[128]{};
    std::snprintf(msg, sizeof(msg), "Edited F%u..F%u (%u frame%s)",
                  startFrame, startFrame + count - 1U, count, (count == 1U) ? "" : "s");
    SetStatusBanner(msg, false);
    return true;
}

bool TasStudioApp::ApplyInsert(std::uint32_t atFrame,
                               std::uint32_t count,
                               const tas::TasFrame* srcOrNull,
                               bool recordUndo,
                               const std::vector<tas::TasTapeMarker>* restoreMarkers) {
    if (count == 0U || atFrame > frames_.size()) return false;

    std::vector<tas::TasFrame> toInsert(count);
    if (srcOrNull) {
        for (std::uint32_t i = 0U; i < count; ++i) toInsert[i] = srcOrNull[i];
    }

    if (ipc_.IsConnected()) {
        constexpr std::uint32_t kBatch = 2048U;
        std::uint32_t done = 0U;
        std::string msg;
        while (done < count) {
            const std::uint32_t n = std::min<std::uint32_t>(kBatch, count - done);
            const tas::TasFrame* ptr = srcOrNull ? (toInsert.data() + done) : nullptr;
            if (!ipc_.InsertFrames(atFrame + done, n, ptr, &msg)) {
                SetStatusBanner("Remote InsertFrames failed: " + (msg.empty() ? ipc_.LastError() : msg), true);
                if (done > 0U) {
                    hasSyncedOnce_ = false;
                }
                return false;
            }
            lastSyncedEditGen_ = ipc_.LastRespEditGen();
            done += n;
        }
    }

    frames_.insert(frames_.begin() + atFrame, toInsert.begin(), toInsert.end());
    for (auto& mk : markers_) {
        if (mk.frame >= atFrame) mk.frame += count;
    }
    if (restoreMarkers && !restoreMarkers->empty()) {
        for (const auto& rmk : *restoreMarkers) {
            if (ipc_.IsConnected()) {
                if (ipc_.SetMarker(rmk.frame, rmk.name.c_str())) {
                    lastSyncedEditGen_ = ipc_.LastRespEditGen();
                }
            }
            markers_.push_back(rmk);
        }
        std::sort(markers_.begin(), markers_.end(),
                  [](const tas::TasTapeMarker& a, const tas::TasTapeMarker& b) {
                      if (a.frame != b.frame) return a.frame < b.frame;
                      return a.name < b.name;
                  });
    }
    RecomputeEdgesForRange(atFrame, atFrame + count - 1U);
    if (ipc_.IsConnected()) {
        (void)PushFramesRangeToRemote(
            atFrame, std::min<std::uint32_t>(count + 1U, static_cast<std::uint32_t>(frames_.size()) - atFrame));
    }

    if (recordUndo) {
        UndoEntry entry{};
        entry.kind       = UndoEntry::Kind::Insert;
        entry.startFrame = atFrame;
        entry.afterFrames.assign(frames_.begin() + atFrame, frames_.begin() + atFrame + count);
        undoStack_.push_back(std::move(entry));
        if (undoStack_.size() > kMaxUndoEntries) undoStack_.pop_front();
        redoStack_.clear();
    }

    lastEditedFrame_ = static_cast<std::int32_t>(atFrame + count - 1U);
    offlineDirty_    = true;
    char msg[128]{};
    std::snprintf(msg, sizeof(msg), "Inserted %u frame(s) at F%u (total=%zu)",
                  count, atFrame, frames_.size());
    SetStatusBanner(msg, false);
    return true;
}

bool TasStudioApp::ApplyDelete(std::uint32_t atFrame, std::uint32_t count, bool recordUndo) {
    if (count == 0U || atFrame >= frames_.size()) return false;
    const std::uint32_t actual = std::min<std::uint32_t>(
        count, static_cast<std::uint32_t>(frames_.size()) - atFrame);

    std::vector<tas::TasFrame> removed(frames_.begin() + atFrame, frames_.begin() + atFrame + actual);

    if (ipc_.IsConnected()) {
        constexpr std::uint32_t kBatch = 2048U;
        std::uint32_t remaining = actual;
        std::string msg;
        while (remaining > 0U) {
            const std::uint32_t n = std::min<std::uint32_t>(kBatch, remaining);
            if (!ipc_.DeleteFrames(atFrame, n, &msg)) {
                SetStatusBanner("Remote DeleteFrames failed: " + (msg.empty() ? ipc_.LastError() : msg), true);
                if (remaining < actual) {
                    hasSyncedOnce_ = false;
                }
                return false;
            }
            lastSyncedEditGen_ = ipc_.LastRespEditGen();
            remaining -= n;
        }
    }

    frames_.erase(frames_.begin() + atFrame, frames_.begin() + atFrame + actual);
    const std::uint32_t delEnd = atFrame + actual;
    std::vector<tas::TasTapeMarker> removedMarkers;
    for (const auto& m : markers_) {
        if (m.frame >= atFrame && m.frame < delEnd) {
            removedMarkers.push_back(m);
        }
    }
    markers_.erase(
        std::remove_if(markers_.begin(), markers_.end(),
                       [atFrame, delEnd](const tas::TasTapeMarker& m) {
                           return m.frame >= atFrame && m.frame < delEnd;
                       }),
        markers_.end());
    for (auto& m : markers_) {
        if (m.frame >= delEnd) m.frame -= actual;
    }
    if (atFrame < frames_.size()) {
        RecomputeEdgesForRange(atFrame, atFrame);
        if (ipc_.IsConnected()) {
            (void)PushFramesRangeToRemote(atFrame, 1U);
        }
    }

    if (recordUndo) {
        UndoEntry entry{};
        entry.kind           = UndoEntry::Kind::Delete;
        entry.startFrame     = atFrame;
        entry.beforeFrames   = std::move(removed);
        entry.removedMarkers = std::move(removedMarkers);
        undoStack_.push_back(std::move(entry));
        if (undoStack_.size() > kMaxUndoEntries) undoStack_.pop_front();
        redoStack_.clear();
    }

    if (!frames_.empty()) {
        const std::int32_t maxIdx = static_cast<std::int32_t>(frames_.size()) - 1;
        selStart_        = std::clamp(selStart_, 0, maxIdx);
        selEnd_          = std::clamp(selEnd_, selStart_, maxIdx);
        lastEditedFrame_ = std::clamp(static_cast<std::int32_t>(atFrame), 0, maxIdx);
    } else {
        selStart_ = selEnd_ = lastEditedFrame_ = 0;
    }
    offlineDirty_ = true;
    char msg[128]{};
    std::snprintf(msg, sizeof(msg), "Deleted %u frame(s) at F%u (total=%zu)",
                  actual, atFrame, frames_.size());
    SetStatusBanner(msg, false);
    return true;
}

bool TasStudioApp::ApplyTruncate(std::uint32_t newCount, bool recordUndo) {
    if (newCount >= frames_.size()) return false;
    std::vector<tas::TasFrame> tail(frames_.begin() + newCount, frames_.end());

    if (ipc_.IsConnected()) {
        std::string msg;
        if (!ipc_.TruncateFrames(newCount, &msg)) {
            SetStatusBanner("Remote TruncateFrames failed: " + (msg.empty() ? ipc_.LastError() : msg), true);
            return false;
        }
        lastSyncedEditGen_ = ipc_.LastRespEditGen();
    }

    frames_.resize(newCount);
    std::vector<tas::TasTapeMarker> removedMarkers;
    for (const auto& m : markers_) {
        if (m.frame > newCount) removedMarkers.push_back(m);
    }
    markers_.erase(
        std::remove_if(markers_.begin(), markers_.end(),
                       [newCount](const tas::TasTapeMarker& m) { return m.frame > newCount; }),
        markers_.end());

    if (recordUndo) {
        UndoEntry entry{};
        entry.kind           = UndoEntry::Kind::Truncate;
        entry.startFrame     = newCount;
        entry.beforeFrames   = std::move(tail);
        entry.removedMarkers = std::move(removedMarkers);
        undoStack_.push_back(std::move(entry));
        if (undoStack_.size() > kMaxUndoEntries) undoStack_.pop_front();
        redoStack_.clear();
    }

    if (!frames_.empty()) {
        const std::int32_t maxIdx = static_cast<std::int32_t>(frames_.size()) - 1;
        selStart_        = std::clamp(selStart_, 0, maxIdx);
        selEnd_          = std::clamp(selEnd_, selStart_, maxIdx);
        lastEditedFrame_ = maxIdx;
    } else {
        selStart_ = selEnd_ = lastEditedFrame_ = 0;
    }
    offlineDirty_ = true;
    char msg[128]{};
    std::snprintf(msg, sizeof(msg), "Truncated tape to %u frames", newCount);
    SetStatusBanner(msg, false);
    return true;
}

void TasStudioApp::PerformUndo() {
    if (undoStack_.empty()) return;
    UndoEntry e = std::move(undoStack_.back());
    bool ok = false;

    switch (e.kind) {
        case UndoEntry::Kind::ReplaceRange:
            ok = ApplyFrameEdit(e.startFrame, e.beforeFrames, false, e.recomputeEdges);
            break;
        case UndoEntry::Kind::Insert:
            ok = ApplyDelete(e.startFrame, static_cast<std::uint32_t>(e.afterFrames.size()), false);
            break;
        case UndoEntry::Kind::Delete:
        case UndoEntry::Kind::Truncate:
            ok = ApplyInsert(e.startFrame, static_cast<std::uint32_t>(e.beforeFrames.size()),
                             e.beforeFrames.data(), false, &e.removedMarkers);
            break;
    }
    if (ok) {
        undoStack_.pop_back();
        redoStack_.push_back(std::move(e));
        SetStatusBanner("Undo applied", false);
    } else {
        // Restore moved entry back onto undoStack_ so no history is lost
        undoStack_.back() = std::move(e);
    }
}

void TasStudioApp::PerformRedo() {
    if (redoStack_.empty()) return;
    UndoEntry e = std::move(redoStack_.back());
    bool ok = false;

    switch (e.kind) {
        case UndoEntry::Kind::ReplaceRange:
            ok = ApplyFrameEdit(e.startFrame, e.afterFrames, false, e.recomputeEdges);
            break;
        case UndoEntry::Kind::Insert:
            ok = ApplyInsert(e.startFrame, static_cast<std::uint32_t>(e.afterFrames.size()),
                             e.afterFrames.data(), false);
            break;
        case UndoEntry::Kind::Delete:
            ok = ApplyDelete(e.startFrame, static_cast<std::uint32_t>(e.beforeFrames.size()), false);
            break;
        case UndoEntry::Kind::Truncate:
            ok = ApplyTruncate(e.startFrame, false);
            break;
    }
    if (ok) {
        redoStack_.pop_back();
        undoStack_.push_back(std::move(e));
        SetStatusBanner("Redo applied", false);
    } else {
        redoStack_.back() = std::move(e);
    }
}

void TasStudioApp::HandleHotkeys() {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput) return;

    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
        PerformUndo();
        return;
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
        PerformRedo();
        return;
    }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
        if (ipc_.IsConnected()) {
            std::string msg;
            const bool ok = ipc_.SaveTape(tapeNameBuf_, &msg);
            if (ok) {
                branchesDirty_ = true;
                RefreshSelectedTapeRngHeader(/*force=*/true);
            }
            SetStatusBanner(ok ? ("Saved: " + msg) : ("Save failed: " + ipc_.LastError()), !ok);
        } else {
            SaveOfflineTapeByName(tapeNameBuf_);
        }
        return;
    }

    if (!ipc_.IsConnected()) return;

    if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
        const bool isPaused = hasShm_ && ((shm_.flags & tas::kShmFlagPaused) != 0U);
        std::string msg;
        const bool ok = isPaused ? ipc_.Resume(&msg) : ipc_.Pause(&msg);
        SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
    } else if (ImGui::IsKeyPressed(ImGuiKey_F, true)) {
        std::string msg;
        const bool ok = ipc_.StepFrames(1U, &msg);
        SetStatusBanner(ok ? "+1F" : ipc_.LastError(), !ok);
    } else if (ImGui::IsKeyPressed(ImGuiKey_G, true)) {
        std::string msg;
        const bool ok = ipc_.StepFrames(5U, &msg);
        SetStatusBanner(ok ? "+5F" : ipc_.LastError(), !ok);
    } else if (ImGui::IsKeyPressed(ImGuiKey_H, true)) {
        std::string msg;
        const bool ok = ipc_.StepFrames(10U, &msg);
        SetStatusBanner(ok ? "+10F" : ipc_.LastError(), !ok);
    }
}

void TasStudioApp::SetupDefaultDockLayout(unsigned int dockId) {
    ImGui::DockBuilderRemoveNode(dockId);
    ImGui::DockBuilderAddNode(dockId, ImGuiDockNodeFlags_DockSpace);
    ImGui::DockBuilderSetNodeSize(dockId, ImGui::GetMainViewport()->WorkSize);

    ImGuiID mainId = dockId;
    ImGuiID leftId = 0U;
    ImGuiID rightId = 0U;
    ImGuiID bottomRightId = 0U;

    ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Left, 0.24f, &leftId, &mainId);
    ImGui::DockBuilderSplitNode(mainId, ImGuiDir_Right, 0.30f, &rightId, &mainId);
    ImGui::DockBuilderSplitNode(rightId, ImGuiDir_Down, 0.48f, &bottomRightId, &rightId);

    ImGui::DockBuilderDockWindow("Telemetry (GS & Fatalis)", leftId);
    ImGui::DockBuilderDockWindow("Frame Piano-Roll", mainId);
    ImGui::DockBuilderDockWindow("Condition Step & Input Latch", rightId);
    ImGui::DockBuilderDockWindow("RNG, Markers & Desync", bottomRightId);
    ImGui::DockBuilderFinish(dockId);
}

void TasStudioApp::TickAndRender() {
    PollConnectionAndShm();
    HandleHotkeys();

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float uiScale     = std::max(0.75f, ImGui::GetFontSize() / 16.0f);
    const float padX        = 8.0f * uiScale;
    const float padY        = 6.0f * uiScale;
    const float minToolbarH = 3.0f * ImGui::GetFrameHeightWithSpacing() + 2.0f * padY + 4.0f * uiScale;
    const float maxToolbarH = std::max(minToolbarH, vp->WorkSize.y * 0.40f);
    const float toolbarHeight = std::clamp(
        (measuredToolbarHeight_ > 0.0f) ? measuredToolbarHeight_ : minToolbarH,
        minToolbarH, maxToolbarH);
    const float statusHeight  = ImGui::GetFrameHeight() + 8.0f * uiScale;

    // Top Transport Toolbar Window (auto-sized to measured content height, DPI-safe)
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x, toolbarHeight));
    const ImGuiWindowFlags topFlags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padX, padY));
    if (ImGui::Begin("##TopToolbar", nullptr, topFlags)) {
        RenderMenuAndToolbar();
        measuredToolbarHeight_ = std::ceil(ImGui::GetCursorPosY() + padY);
    }
    ImGui::End();
    ImGui::PopStyleVar();

    // Central Dockspace Host
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x, vp->WorkPos.y + toolbarHeight));
    ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x, std::max(100.0f, vp->WorkSize.y - toolbarHeight - statusHeight)));
    const ImGuiWindowFlags hostFlags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
        ImGuiWindowFlags_NoDocking;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    if (ImGui::Begin("##DockspaceHost", nullptr, hostFlags)) {
        const ImGuiID dockId = ImGui::GetID("MhwTasStudioDockSpace");
        if (!dockInitialized_) {
            dockInitialized_ = true;
            if (ImGui::DockBuilderGetNode(dockId) == nullptr) {
                SetupDefaultDockLayout(dockId);
            }
        }
        ImGui::DockSpace(dockId, ImVec2(0.0f, 0.0f), ImGuiDockNodeFlags_None);
    }
    ImGui::End();
    ImGui::PopStyleVar(3);

    // 4 Dockable Workspace Panels
    RenderTelemetryPanel();
    RenderPianoRollPanel();
    RenderStepAndLatchPanel();
    RenderRngMarkersDesyncPanel();

    // Bottom Status Bar
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x, vp->WorkPos.y + vp->WorkSize.y - statusHeight));
    ImGui::SetNextWindowSize(ImVec2(vp->WorkSize.x, statusHeight));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padX, 4.0f * uiScale));
    if (ImGui::Begin("##BottomStatusBar", nullptr, topFlags)) {
        const ImVec4 col = statusIsErr_
            ? ImVec4(1.0f, 0.40f, 0.40f, 1.0f)
            : ImVec4(0.75f, 0.92f, 0.78f, 1.0f);
        ImGui::TextColored(col, "%s", statusMsg_.c_str());
        const char* hotkeyHint = "Hotkeys: Space=Pause/Resume | F/G/H=+1/+5/+10F | Ctrl+Z/Y/S";
        const float hintW      = ImGui::CalcTextSize(hotkeyHint).x;
        const float winW       = ImGui::GetWindowWidth();
        const float hintX      = winW - hintW - padX;
        const float msgEndX    = (ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x) + 16.0f * uiScale;
        if (hintX > msgEndX) {
            ImGui::SameLine(hintX);
            ImGui::TextDisabled("%s", hotkeyHint);
        }
    }
    ImGui::End();
    ImGui::PopStyleVar();
}

void TasStudioApp::RenderMenuAndToolbar() {
    const float uiScale         = std::max(0.75f, ImGui::GetFontSize() / 16.0f);
    const bool conn             = ipc_.IsConnected();
    const bool paused           = conn && hasShm_ && ((shm_.flags & tas::kShmFlagPaused) != 0U);
    const bool turbo            = conn && hasShm_ && ((shm_.flags & tas::kShmFlagTurbo) != 0U);
    const bool autoRecEnabled   = conn && hasShm_ && StudioIpcClient::IsAutoRecEnabled(shm_);
    const bool autoRecActive    = conn && hasShm_ && StudioIpcClient::IsAutoRecActive(shm_);
    const bool autoRecSuspended = autoRecEnabled && !autoRecActive && (shm_.mode != 0U);
    const bool renderSkipActive = conn && hasShm_ &&
        ((shm_.renderSkipActive != 0U) || ((shm_.flags & tas::kShmFlagRenderSkipActive) != 0U));
    const std::uint8_t activeFfMode = (conn && hasShm_)
        ? ((shm_.ffMode == static_cast<std::uint8_t>(tas::TasFfMode::Render))
            ? static_cast<std::uint8_t>(tas::TasFfMode::Render)
            : static_cast<std::uint8_t>(tas::TasFfMode::RenderSkip))
        : static_cast<std::uint8_t>(tas::TasFfMode::RenderSkip);
    const bool isSkipMode       = (activeFfMode == static_cast<std::uint8_t>(tas::TasFfMode::RenderSkip));
    const std::uint16_t activePreviewMs =
        (conn && hasShm_ && shm_.ffPreviewMs >= tas::kTasFfPreviewMinMs && shm_.ffPreviewMs <= tas::kTasFfPreviewMaxMs)
            ? shm_.ffPreviewMs
            : tas::kTasFfPreviewDefaultMs;
    const float activeTargetFps = (conn && hasShm_ && shm_.targetFps >= 30.0f && shm_.targetFps <= 240.0f)
        ? shm_.targetFps
        : 60.0f;
    const float liveSimFps      = (conn && hasShm_ && shm_.liveSimFps > 0.0f && std::isfinite(shm_.liveSimFps))
        ? shm_.liveSimFps
        : 0.0f;
    const bool dirty            = conn
        ? (hasShm_ && ((shm_.flags & (tas::kShmFlagHasUnsavedRec | tas::kShmFlagHasUnsavedEdits)) != 0U))
        : offlineDirty_;
    const bool isRestarting     = conn && hasShm_ && (shm_.mode == 4U || shm_.mode == 5U);

    // Responsive group wrap helper: stays on the same line with optional `|` separator if enough
    // horizontal space remains; otherwise starts a new row so nothing clips past the right edge.
    auto remainingLineWidth = [&]() -> float {
        const float winRight  = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x - ImGui::GetStyle().WindowPadding.x;
        const float prevRight = ImGui::GetItemRectMax().x;
        return winRight - prevRight - ImGui::GetStyle().ItemSpacing.x;
    };
    auto sameLineOrWrap = [&](float neededWidth, bool drawSeparator = true) {
        const float sepExtra = drawSeparator ? (14.0f * uiScale) : 0.0f;
        if (remainingLineWidth() >= (neededWidth + sepExtra)) {
            ImGui::SameLine();
            if (drawSeparator) {
                ImGui::TextDisabled("|");
                ImGui::SameLine();
            }
        }
    };

    // ---- Row 1: Connection, Mode/Frame/Timer Badges, Tape Selector, Undo/Redo ----
    if (conn) {
        ImGui::TextColored(ImVec4(0.30f, 0.92f, 0.45f, 1.0f), "[LIVE PID %u]", ipc_.ConnectedPid());
        ImGui::SameLine();
        if (ImGui::SmallButton("Disconnect")) {
            autoConnect_ = false;
            ipc_.Disconnect();
            SetStatusBanner("Disconnected (offline mode active)");
        }
    } else {
        ImGui::TextColored(ImVec4(0.95f, 0.65f, 0.25f, 1.0f), "[OFFLINE]");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(76.0f * uiScale);
        ImGui::InputInt("##Pid", &manualPidInput_, 0, 0);
        ImGui::SameLine();
        if (ImGui::SmallButton("Attach")) {
            const std::uint32_t pid = (manualPidInput_ > 0)
                ? static_cast<std::uint32_t>(manualPidInput_)
                : StudioIpcClient::FindMhwProcessId();
            if (pid != 0U && ipc_.Connect(pid)) {
                autoConnect_   = true;
                hasSyncedOnce_ = false;
                if (ipc_.RemoteInfo().tasDir[0] != '\0') {
                    tasDir_ = ipc_.RemoteInfo().tasDir;
                    ScanLocalTapeList();
                }
                SetStatusBanner("Attached to PID " + std::to_string(pid));
            } else {
                SetStatusBanner(pid == 0U ? "MonsterHunterWorld.exe not found" : ipc_.LastError(), true);
            }
        }
        ImGui::SameLine();
        ImGui::Checkbox("Auto", &autoConnect_);
        ImGui::SameLine();
        const std::uint64_t nowLaunchMs = ::GetTickCount64();
        const bool launchCooldown = (lastLaunchMhwMs_ != 0ULL) && ((nowLaunchMs - lastLaunchMhwMs_) < 5000ULL);
        const bool mhwRunning     = (detectedMhwPid_ != 0U);
        const bool launchDisabled = mhwRunning || launchCooldown;
        ImGui::BeginDisabled(launchDisabled);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.52f, 0.30f, 1.0f));
        if (ImGui::SmallButton(launchCooldown ? "Launching...##LaunchMhw" : "Launch MHW##LaunchMhw")) {
            const std::uint32_t livePid = StudioIpcClient::FindMhwProcessId();
            detectedMhwPid_ = livePid;
            lastMhwProbeMs_ = nowLaunchMs;
            if (livePid != 0U) {
                SetStatusBanner("MonsterHunterWorld.exe is already running (PID " + std::to_string(livePid) + ")");
            } else {
                const HINSTANCE shRes = ::ShellExecuteW(
                    nullptr, L"open", L"steam://rungameid/582010", nullptr, nullptr, SW_SHOWNORMAL);
                const auto shCode = reinterpret_cast<std::intptr_t>(shRes);
                if (shCode > 32) {
                    lastLaunchMhwMs_ = nowLaunchMs;
                    autoConnect_     = true;
                    SetStatusBanner("Launching Monster Hunter: World via Steam... (Auto-attach enabled)");
                } else {
                    SetStatusBanner("Failed to launch MHW via Steam (ShellExecute error " + std::to_string(shCode) + ")", true);
                }
            }
        }
        ImGui::PopStyleColor();
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            if (mhwRunning) {
                ImGui::SetTooltip("MHW is already running (connecting...)");
            } else if (launchCooldown) {
                ImGui::SetTooltip("Steam launch requested — waiting for MonsterHunterWorld.exe...");
            } else {
                ImGui::SetTooltip("Launch Monster Hunter: World via Steam (steam://rungameid/582010)");
            }
        }
    }

    sameLineOrWrap(autoRecSuspended ? (365.0f * uiScale)
                                    : ((renderSkipActive || turbo || autoRecEnabled || autoRecActive) ? (330.0f * uiScale)
                                                                                                      : (240.0f * uiScale)));

    if (conn && hasShm_) {
        const bool pausedRec  = paused && ((shm_.flags & tas::kShmFlagPausedFromRec) != 0U);
        const bool pausedPlay = paused && ((shm_.flags & tas::kShmFlagPausedFromPlay) != 0U);
        const char* modeTxt   = EngineModeLabel(shm_.mode);
        ImVec4 modeCol        = EngineModeColor(shm_.mode, paused);
        if (shm_.mode == 3U) {
            if (pausedRec) {
                modeTxt = "PAUSED [REC]";
                modeCol = ImVec4(1.0f, 0.45f, 0.30f, 1.0f);
            } else if (pausedPlay) {
                modeTxt = "PAUSED [PLAY]";
                modeCol = ImVec4(0.95f, 0.72f, 0.20f, 1.0f);
            }
        }
        ImGui::TextColored(modeCol, "%s%s", modeTxt, turbo ? " [TURBO]" : "");
        if (autoRecActive) {
            ImGui::SameLine(0.0f, 6.0f * uiScale);
            DrawStatusPill("AUTO-REC",
                           IM_COL32(154, 28, 28, 245),
                           IM_COL32(255, 118, 72, 255),
                           IM_COL32(255, 244, 236, 255),
                           uiScale);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Auto-Record ACTIVE: recording hunt with a fresh random MasterSeed.\n"
                                  "Auto-saves to tas\\auto\\ on reset or quest leave (clears kept forever, resets keep 20).");
            }
        } else if (autoRecSuspended) {
            ImGui::SameLine(0.0f, 6.0f * uiScale);
            DrawStatusPill("AUTO:PAUSED",
                           IM_COL32(62, 66, 74, 235),
                           IM_COL32(142, 148, 160, 220),
                           IM_COL32(198, 204, 214, 255),
                           uiScale);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Manual mode active — AutoRec is suspended until Stop/IDLE (manual Rec saves to manual tape, NOT tas/auto/)");
            }
        } else if (autoRecEnabled) {
            ImGui::SameLine(0.0f, 6.0f * uiScale);
            DrawStatusPill("AUTO",
                           IM_COL32(118, 76, 14, 240),
                           IM_COL32(250, 192, 58, 255),
                           IM_COL32(255, 238, 178, 255),
                           uiScale);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Auto-Record ARMED: waiting in Hub / for next quest or BetterINQ reset.\n"
                                  "Fresh random seed every quest/reset; auto-saves to tas\\auto\\ (clears kept forever, resets keep 20).");
            }
        }
        if (renderSkipActive) {
            ImGui::SameLine(0.0f, 6.0f * uiScale);
            DrawStatusPill("SKIP",
                           IM_COL32(14, 92, 104, 240),
                           IM_COL32(46, 242, 235, 255),
                           IM_COL32(195, 255, 252, 255),
                           uiScale);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Turbo Tier-2 Render-Skip ACTIVE (preview every %ums).\n"
                                  "Simulation runs full-speed while 3D scene rendering is skipped between previews.",
                                  static_cast<unsigned>(activePreviewMs));
            }
        }
        ImGui::SameLine();
        ImGui::Text("F %u / %u", shm_.curFrame, shm_.totalFrames);
        ImGui::SameLine();
        char qbuf[32]{};
        FormatQuestTimer(shm_.telemetry.hasQuestTimer ? shm_.telemetry.questElapsedSec : -1.0, qbuf, sizeof(qbuf));
        ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.0f, 1.0f), "QT %s", qbuf);

        const bool isSimActive = (shm_.mode == 1U || shm_.mode == 2U || shm_.mode == 5U);
        if ((turbo || renderSkipActive || isSimActive) && liveSimFps > 0.5f) {
            const float speedMul = liveSimFps / activeTargetFps;
            char simFpsBuf[48]{};
            std::snprintf(simFpsBuf, sizeof(simFpsBuf), "%.0f FPS (%.1fx)",
                          static_cast<double>(liveSimFps), static_cast<double>(speedMul));
            sameLineOrWrap(ImGui::CalcTextSize(simFpsBuf).x + 8.0f * uiScale, /*drawSeparator=*/false);
            const ImVec4 simCol = renderSkipActive
                ? ImVec4(0.18f, 0.96f, 0.92f, 1.0f)
                : (turbo ? ImVec4(1.00f, 0.82f, 0.25f, 1.0f)
                         : ImVec4(0.68f, 0.84f, 0.74f, 1.0f));
            ImGui::TextColored(simCol, "%s", simFpsBuf);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Live wall-clock simulation speed: %.1f FPS (%.2fx of %.0f FPS target)\n"
                                  "FF Mode: %s | Render-Skip: %s | Preview: %ums",
                                  static_cast<double>(liveSimFps),
                                  static_cast<double>(speedMul),
                                  static_cast<double>(activeTargetFps),
                                  isSkipMode ? "Skip (Tier-2)" : "Render (Tier-1)",
                                  renderSkipActive ? "ACTIVE" : "idle",
                                  static_cast<unsigned>(activePreviewMs));
            }
        }
    } else {
        ImGui::TextDisabled("Frames: %zu", frames_.size());
    }

    sameLineOrWrap(480.0f * uiScale);

    ImGui::Text("Tape:");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(135.0f * uiScale);
    ImGui::InputText("##TapeName", tapeNameBuf_, sizeof(tapeNameBuf_));
    ImGui::SameLine();
    if (ImGui::BeginCombo("##TapeList", "", ImGuiComboFlags_NoPreview | ImGuiComboFlags_PopupAlignLeft)) {
        std::size_t manualCnt = 0U;
        std::size_t autoCnt   = 0U;
        for (const auto& t : availableTapes_) {
            if (IsAutoTapeName(t)) ++autoCnt;
            else ++manualCnt;
        }

        auto drawFilterBtn = [&](const char* lbl, int mode) {
            const bool active = (tapeListFilter_ == mode);
            if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.48f, 0.74f, 1.0f));
            if (ImGui::SmallButton(lbl)) {
                tapeListFilter_ = mode;
            }
            if (active) ImGui::PopStyleColor();
        };
        char allLbl[32]{}, manLbl[32]{}, autoLbl[32]{};
        std::snprintf(allLbl,  sizeof(allLbl),  "All (%zu)##TfAll",  availableTapes_.size());
        std::snprintf(manLbl,  sizeof(manLbl),  "Manual (%zu)##TfMan", manualCnt);
        std::snprintf(autoLbl, sizeof(autoLbl), "Auto (%zu)##TfAuto",  autoCnt);
        drawFilterBtn(allLbl,  0); ImGui::SameLine();
        drawFilterBtn(manLbl,  1); ImGui::SameLine();
        drawFilterBtn(autoLbl, 2); ImGui::SameLine();
        if (ImGui::SmallButton("Refresh##TfRef")) ScanLocalTapeList();

        ImGui::Separator();

        const bool showManual = (tapeListFilter_ == 0 || tapeListFilter_ == 1);
        const bool showAuto   = (tapeListFilter_ == 0 || tapeListFilter_ == 2);

        if (showManual) {
            if (tapeListFilter_ == 0 && manualCnt > 0U && autoCnt > 0U) {
                ImGui::TextDisabled("-- Manual (%zu) --", manualCnt);
            }
            for (const auto& t : availableTapes_) {
                if (IsAutoTapeName(t)) continue;
                const bool sel = (t == tapeNameBuf_);
                if (ImGui::Selectable(t.c_str(), sel)) {
                    std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", t.c_str());
                    OnTapeSelectionChangedInUi();
                }
            }
            if (manualCnt == 0U && tapeListFilter_ == 1) {
                ImGui::TextDisabled("(no manual tapes)");
            }
        }

        if (showAuto) {
            if (tapeListFilter_ == 0 && manualCnt > 0U && autoCnt > 0U) {
                ImGui::Separator();
                ImGui::TextDisabled("-- Auto (tas/auto/, %zu) --", autoCnt);
            }
            for (const auto& t : availableTapes_) {
                if (!IsAutoTapeName(t)) continue;
                const bool sel = (t == tapeNameBuf_);
                const AutoTapeTag tag = ClassifyAutoTapeTag(t);
                const std::string stem = StripAutoPrefix(t);
                char itemLbl[128]{};
                std::snprintf(itemLbl, sizeof(itemLbl), "%s %s##%s",
                              AutoTapeTagLabel(tag), stem.c_str(), t.c_str());
                ImGui::PushStyleColor(ImGuiCol_Text, AutoTapeTagColor(tag));
                const bool picked = ImGui::Selectable(itemLbl, sel);
                ImGui::PopStyleColor();
                if (picked) {
                    std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", t.c_str());
                    const std::string manualStem = SanitizeBranchNameStudio(t.c_str());
                    if (!manualStem.empty()) {
                        std::snprintf(forkNameBuf_, sizeof(forkNameBuf_), "%s", manualStem.c_str());
                    }
                    OnTapeSelectionChangedInUi();
                }
            }
            if (autoCnt == 0U && tapeListFilter_ == 2) {
                ImGui::TextDisabled("(no auto-recorded tapes in tas/auto/ yet)");
            }
        }

        if (availableTapes_.empty() && tapeListFilter_ == 0) {
            ImGui::TextDisabled("(no .mtas tapes found)");
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Load")) {
        if (conn) {
            std::string msg;
            const std::string requestedName(tapeNameBuf_);
            const bool ok = ipc_.LoadTape(requestedName.c_str(), &msg);
            if (ok) {
                FinalizeRemoteLoadUi(requestedName.c_str());
                if (IsAutoTapeName(std::string(tapeNameBuf_))) {
                    const std::string manualStem = SanitizeBranchNameStudio(tapeNameBuf_);
                    if (!manualStem.empty()) {
                        std::snprintf(forkNameBuf_, sizeof(forkNameBuf_), "%s", manualStem.c_str());
                    }
                }
            }
            SetStatusBanner(ok ? ("Loaded: " + msg) : ipc_.LastError(), !ok);
        } else {
            LoadOfflineTapeByName(tapeNameBuf_);
        }
    }
    ImGui::SameLine();
    if (dirty) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.70f, 0.35f, 0.12f, 1.0f));
    if (ImGui::SmallButton(dirty ? "Save*" : "Save")) {
        if (conn) {
            std::string msg;
            const bool ok = ipc_.SaveTape(tapeNameBuf_, &msg);
            if (ok) {
                branchesDirty_ = true;
                RefreshSelectedTapeRngHeader(/*force=*/true);
            }
            SetStatusBanner(ok ? ("Saved: " + msg) : ipc_.LastError(), !ok);
        } else {
            SaveOfflineTapeByName(tapeNameBuf_);
        }
    }
    if (dirty) ImGui::PopStyleColor();

    ImGui::SameLine();
    if (ImGui::SmallButton("Backups")) {
        ScanBackups();
        openBackupsModal_ = true;
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("View & restore auto-archived tape backups from tas\\backups\\ (created automatically before any overwrite)");
    }

    ImGui::SameLine();
    ImGui::BeginDisabled(undoStack_.empty());
    if (ImGui::SmallButton("Undo")) PerformUndo();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(redoStack_.empty());
    if (ImGui::SmallButton("Redo")) PerformRedo();
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (ImGui::SmallButton("Reset Layout")) {
        dockInitialized_ = false;
    }

    // ---- Row 2: Live Transport + Re-run To F[K+off] + Slow-Mo + FF ----
    ImGui::BeginDisabled(!conn);
    if (ImGui::Button(paused ? "Resume" : "Pause")) {
        std::string msg;
        const bool ok = paused ? ipc_.Resume(&msg) : ipc_.Pause(&msg);
        SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
    }
    ImGui::SameLine();
    if (ImGui::Button("+1F")) {
        std::string msg;
        const bool ok = ipc_.StepFrames(1U, &msg);
        SetStatusBanner(ok ? "+1F" : ipc_.LastError(), !ok);
    }
    ImGui::SameLine();
    if (ImGui::Button("+5F")) {
        std::string msg;
        const bool ok = ipc_.StepFrames(5U, &msg);
        SetStatusBanner(ok ? "+5F" : ipc_.LastError(), !ok);
    }
    ImGui::SameLine();
    if (ImGui::Button("+10F")) {
        std::string msg;
        const bool ok = ipc_.StepFrames(10U, &msg);
        SetStatusBanner(ok ? "+10F" : ipc_.LastError(), !ok);
    }
    ImGui::SameLine();
    if (ImGui::Button("Stop")) {
        std::string msg;
        const bool ok = ipc_.Stop(&msg);
        SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
    }
    // Only show `Abort Rec` for active/paused/unsaved recordings (`kShmFlagHasUnsavedRec`),
    // NEVER for metadata/frame edits (`kShmFlagHasUnsavedEdits`, which only highlights `Save*`).
    const bool isRecOrPausedRec = conn && hasShm_ &&
        (shm_.mode == 1U ||
         (shm_.mode == 3U && ((shm_.flags & tas::kShmFlagPausedFromRec) != 0U)) ||
         ((shm_.flags & tas::kShmFlagHasUnsavedRec) != 0U));
    if (isRecOrPausedRec) {
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.82f, 0.44f, 0.12f, 1.0f));
        if (ImGui::Button("Abort Rec")) {
            std::string msg;
            const bool ok = ipc_.AbortRecord(&msg);
            if (ok) {
                hasSyncedOnce_ = false;
            }
            SetStatusBanner(ok ? "Aborted recording (unsaved discarded; disk tape untouched)" : ipc_.LastError(), !ok);
        }
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Discard unsaved recording WITHOUT overwriting disk .mtas and reload the original tape!");
        }
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(isRestarting);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.56f, 0.32f, 1.0f));
    if (ImGui::Button("Play -r")) {
        std::string msg;
        RefreshSelectedTapeRngHeader(/*force=*/false);
        const bool sameLoadedTape = hasShm_ && (std::strcmp(tapeNameBuf_, shm_.tapeName) == 0);
        const bool hasSelDiskMeta = hasCachedTapeRng_ && (cachedTapeRngName_ == tapeNameBuf_);
        // Never let stale `questIdInput_` misdirect replay: pass tape's `[meta] quest_id` (or 0=auto).
        const std::uint32_t playQuestId = (hasSelDiskMeta && cachedTapeRngMeta_.questId > 0U)
            ? cachedTapeRngMeta_.questId
            : 0U;
        const std::int32_t playSetId = (biqUserPicked_ || sameLoadedTape) ? selectedBiqSetId_ : tas::kBiqSetAuto;
        const bool ok = ipc_.StartPlay(tapeNameBuf_, true, playQuestId, &msg, playSetId);
        if (ok && biqMatchState_ == BiqMatchState::Mismatch && playSetId == tas::kBiqSetSkip) {
            SetStatusBanner("Playing with current gear (-1): tape loadout not matched — pick your local Better-IN-Q loadout below if needed", false);
        } else {
            SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
        }
    }
    ImGui::PopStyleColor();
    ImGui::SameLine();
    if (ImGui::Button("Restart F0")) {
        std::string msg;
        const bool ok = ipc_.RequestRestart(static_cast<std::uint32_t>(questIdInput_), 0U,
                                            &msg, selectedBiqSetId_);
        SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
    }
    ImGui::SameLine();
    ImGui::TextDisabled("|");
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.68f, 0.20f, 0.20f, 1.0f));
    if (ImGui::Button("Rec -r")) {
        RequestRecordWithGuard();
    }
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        if (autoRecEnabled) {
            ImGui::SetTooltip("Restart into Q%d and start Manual Recording @ F0.\n"
                              "Safety guardrail: if '%s.mtas' already exists, prompts to record as a new copy first (and auto-backs up before any overwrite).\n\n"
                              "Note: Manual Record overrides AutoRec. For AutoRec (fresh random seed + tas/auto/), stay IDLE and depart via Quest Board or BetterINQ hotkey.",
                              questIdInput_, tapeNameBuf_);
        } else {
            ImGui::SetTooltip("Restart into Q%d and start Recording @ F0.\n"
                              "Safety guardrail: if '%s.mtas' already exists, prompts to record as a new copy first (and auto-backs up before any overwrite).",
                              questIdInput_, tapeNameBuf_);
        }
    }
    ImGui::EndDisabled();

    // Take Over & Splice Recording (Read+Write classic TAS continuation from current frame)
    const bool canTakeOver = conn && hasShm_ && (shm_.mode == 2U || shm_.mode == 3U);
    ImGui::SameLine();
    ImGui::BeginDisabled(!canTakeOver);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.24f, 0.20f, 1.0f));
    if (ImGui::Button("Take Over")) {
        std::string msg;
        const bool ok = ipc_.TakeOverRecord(/*startPaused=*/false,
                                            static_cast<std::uint32_t>(slowFactorInput_), &msg);
        if (ok) {
            undoStack_.clear();
            redoStack_.clear();
            FocusProcessWindow(ipc_.ConnectedPid());
        }
        SetStatusBanner(ok ? ("TakeOver LIVE REC @ F" + std::to_string(shm_.curFrame) +
                              " (Slow 1/" + std::to_string(slowFactorInput_) + ")")
                           : ipc_.LastError(), !ok);
    }
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        if (autoRecEnabled) {
            ImGui::SetTooltip("Truncate tail after F%u, enter live Recording at Slow 1/%d, increment rerecords & focus MHW (never auto-overwrites disk .mtas on Stop)\n\n"
                              "Note: Manual Record overrides AutoRec. For AutoRec (fresh random seed + tas/auto/), stay IDLE and depart via Quest Board or BetterINQ hotkey.",
                              hasShm_ ? shm_.curFrame : 0U, slowFactorInput_);
        } else {
            ImGui::SetTooltip("Truncate tail after F%u, enter live Recording at Slow 1/%d, increment rerecords & focus MHW (never auto-overwrites disk .mtas on Stop)",
                              hasShm_ ? shm_.curFrame : 0U, slowFactorInput_);
        }
    }
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.74f, 0.44f, 0.14f, 1.0f));
    if (ImGui::Button("Splice [P]")) {
        std::string msg;
        const bool ok = ipc_.TakeOverRecord(/*startPaused=*/true,
                                            static_cast<std::uint32_t>(slowFactorInput_), &msg);
        if (ok) {
            undoStack_.clear();
            redoStack_.clear();
        }
        SetStatusBanner(ok ? ("Splice PAUSED [REC] @ F" + std::to_string(shm_.curFrame) +
                              " (step/latch to record)")
                           : ipc_.LastError(), !ok);
    }
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Truncate tail after F%u and stay in PAUSED [REC] for frame-by-frame / Input Latch authoring",
                          hasShm_ ? shm_.curFrame : 0U);
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::Text("Q");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(58.0f * uiScale);
    if (ImGui::InputInt("##QuestId", &questIdInput_, 0, 0)) {
        questIdUserEdited_ = true;
    }
    if (questIdInput_ < 1) questIdInput_ = static_cast<int>(tas::addr::kQuestIdFatalis);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Target Quest ID for Play -r / Rec -r / Restart F0 / Re-run.\n"
                          "Auto-syncs from selected Better-IN-Q set or loaded tape; edit manually to override.");
    }

    // Deterministic Target FPS Selector (60 / 90 GS Fatalis / 120 / 30 / 144 / 165 / 240)
    ImGui::EndDisabled(); // allow FPS change both online (Idle/Paused) and offline!
    {
        const float curFps = (conn && hasShm_ && shm_.targetFps >= 30.0f)
            ? shm_.targetFps
            : ((offlineMeta_.fps >= 30.0f && offlineMeta_.fps <= 240.0f) ? offlineMeta_.fps : 60.0f);
        const bool fpsLocked = conn && hasShm_ && (shm_.mode != 0U && shm_.mode != 3U);
        sameLineOrWrap(128.0f * uiScale, /*drawSeparator=*/false);
        ImGui::BeginDisabled(fpsLocked);
        char fpsPreview[32]{};
        std::snprintf(fpsPreview, sizeof(fpsPreview), "%.0f FPS", static_cast<double>(curFps));
        const bool isNon60 = std::fabs(curFps - 60.0f) >= 0.5f;
        if (isNon60) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 0.90f, 1.0f, 1.0f));
        ImGui::SetNextItemWidth(82.0f * uiScale);
        if (ImGui::BeginCombo("##TargetFps", fpsPreview)) {
            if (isNon60) ImGui::PopStyleColor();
            static constexpr struct { float val; const char* lbl; } kFpsPresets[] = {
                {  60.0f, "60 FPS (Standard)" },
                {  90.0f, "90 FPS (GS Fatalis)" },
                { 120.0f, "120 FPS" },
                {  30.0f, "30 FPS" },
                { 144.0f, "144 FPS" },
                { 165.0f, "165 FPS" },
                { 240.0f, "240 FPS" }
            };
            for (const auto& p : kFpsPresets) {
                const bool sel = std::fabs(curFps - p.val) < 0.5f;
                if (ImGui::Selectable(p.lbl, sel)) {
                    if (conn) {
                        std::string msg;
                        const bool ok = ipc_.SetTargetFps(p.val, &msg);
                        SetStatusBanner(ok ? ("Target FPS -> " + msg) : ipc_.LastError(), !ok);
                    } else {
                        offlineMeta_.fps = p.val;
                        offlineDirty_    = true;
                        char m[64]{};
                        std::snprintf(m, sizeof(m), "Offline tape FPS set to %.0f", static_cast<double>(p.val));
                        SetStatusBanner(m, false);
                    }
                }
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
            if (isNon60) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 0.90f, 1.0f, 1.0f));
        }
        if (isNon60) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("Deterministic Fixed Simulation FPS (30..240; saved in .mtas [meta] fps).\n"
                              "- 90 FPS is ideal for GS Fatalis (authentic 90Hz physics/hitstop/charge cadence, 0-ULP replay).\n"
                              "- Auto-applied from .mtas on Load/Play/Verify; VSync auto-bypassed above 60 FPS during TAS.");
        }
        ImGui::EndDisabled();
    }
    ImGui::BeginDisabled(!conn);

    sameLineOrWrap(260.0f * uiScale);

    // Primary Authoring Loop button: Modify F[K] -> Re-run to F[K+off]
    const std::uint32_t rerunBase   = static_cast<std::uint32_t>(std::max(0, lastEditedFrame_));
    const std::uint32_t rerunTarget = rerunBase + static_cast<std::uint32_t>(std::max(0, rerunOffset_));
    char rerunLbl[64]{};
    std::snprintf(rerunLbl, sizeof(rerunLbl), "Re-run -> F%u", rerunTarget);
    ImGui::BeginDisabled(isRestarting);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.48f, 0.78f, 1.0f));
    if (ImGui::Button(rerunLbl)) {
        std::string msg;
        const bool sameLoadedTape = hasShm_ && (std::strcmp(tapeNameBuf_, shm_.tapeName) == 0);
        const bool hasSelDiskMeta = hasCachedTapeRng_ && (cachedTapeRngName_ == tapeNameBuf_);
        const std::uint32_t rerunQuestId = (sameLoadedTape && hasSelDiskMeta && cachedTapeRngMeta_.questId > 0U)
            ? cachedTapeRngMeta_.questId
            : 0U;
        const std::int32_t rerunSetId = (biqUserPicked_ || sameLoadedTape) ? selectedBiqSetId_ : tas::kBiqSetAuto;
        const bool ok = ipc_.RerunTo(rerunTarget, rerunTurbo_, rerunQuestId,
                                     &msg, rerunSetId);
        SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
    }
    ImGui::PopStyleColor();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Re-runs the in-memory edited tape from F0 and auto-pauses at F%u (K=%d + %dF) without overwriting disk .mtas",
                          rerunTarget, lastEditedFrame_, rerunOffset_);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(54.0f * uiScale);
    ImGui::InputInt("+F##RerunOff", &rerunOffset_, 0, 0);
    if (rerunOffset_ < 0) rerunOffset_ = 0;
    ImGui::SameLine();
    ImGui::Checkbox("Turbo", &rerunTurbo_);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Fast-forward during Re-run using the selected FF Mode (%s).",
                          isSkipMode ? "Tier-2 Render-Skip" : "Tier-1 Full Render");
    }

    sameLineOrWrap(145.0f * uiScale);

    ImGui::Text("Slow 1/");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(44.0f * uiScale);
    if (ImGui::InputInt("##SlowN", &slowFactorInput_, 0, 0)) {
        slowFactorInput_ = std::clamp(slowFactorInput_, 1, 16);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Set##Slow")) {
        std::string msg;
        const bool ok = ipc_.SetSlowMo(static_cast<std::uint32_t>(slowFactorInput_), &msg);
        SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
    }

    const char* ffModePreview = isSkipMode ? "FF:Skip" : "FF:Render";
    char prevLbl[24]{};
    std::snprintf(prevLbl, sizeof(prevLbl), "%ums", static_cast<unsigned>(activePreviewMs));
    const float comboChromeW = ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.x * 2.0f + 4.0f * uiScale;
    const float ffModeComboW = std::max(ImGui::CalcTextSize("FF:Render").x, ImGui::CalcTextSize(ffModePreview).x) + comboChromeW;
    const float ffPrevComboW = std::max(ImGui::CalcTextSize("500ms").x, ImGui::CalcTextSize(prevLbl).x) + comboChromeW;
    const float ffGroupNeedW = (60.0f + 56.0f) * uiScale + ffModeComboW + (isSkipMode ? (ffPrevComboW + 8.0f * uiScale) : 0.0f) + 24.0f * uiScale;
    sameLineOrWrap(ffGroupNeedW);

    ImGui::SetNextItemWidth(60.0f * uiScale);
    ImGui::InputInt("##FfTgt", &ffTargetInput_, 0, 0);
    if (ffTargetInput_ < 0) ffTargetInput_ = 0;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Optional FF stop target frame (0 = fast-forward until end of tape)");
    }
    ImGui::SameLine();
    if (turbo) {
        ImGui::PushStyleColor(ImGuiCol_Button,
                              renderSkipActive ? ImVec4(0.10f, 0.56f, 0.58f, 1.0f)
                                               : ImVec4(0.72f, 0.50f, 0.12f, 1.0f));
    }
    if (ImGui::SmallButton(turbo ? "FF Off" : "FF To")) {
        std::string msg;
        const bool ok = turbo
            ? ipc_.SetFastForward(false, false, 0U, nullptr, &msg)
            : ipc_.SetFastForward(true, ffTargetInput_ > 0, static_cast<std::uint32_t>(ffTargetInput_), nullptr, &msg);
        SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
    }
    if (turbo) {
        ImGui::PopStyleColor();
    }

    // Compact Turbo Tier-2 (Render-Skip) vs Tier-1 (Render) Mode Selector
    ImGui::SameLine();
    const ImVec4 ffModeCol = renderSkipActive
        ? ImVec4(0.18f, 0.96f, 0.92f, 1.0f)
        : ImVec4(0.55f, 0.92f, 0.95f, 1.0f);
    if (isSkipMode) ImGui::PushStyleColor(ImGuiCol_Text, ffModeCol);
    ImGui::SetNextItemWidth(ffModeComboW);
    if (ImGui::BeginCombo("##FfMode", ffModePreview)) {
        if (isSkipMode) ImGui::PopStyleColor();
        if (ImGui::Selectable("Skip (Tier-2 Render-Skip)", isSkipMode)) {
            std::string msg;
            const bool ok = ipc_.SetFfMode(static_cast<std::uint8_t>(tas::TasFfMode::RenderSkip),
                                           activePreviewMs, &msg);
            SetStatusBanner(ok ? (msg.empty() ? "FF Mode -> Skip (Tier-2)" : msg) : ipc_.LastError(), !ok);
        }
        if (isSkipMode) ImGui::SetItemDefaultFocus();

        if (ImGui::Selectable("Render (Tier-1 Full)", !isSkipMode)) {
            std::string msg;
            const bool ok = ipc_.SetFfMode(static_cast<std::uint8_t>(tas::TasFfMode::Render),
                                           0U, &msg);
            SetStatusBanner(ok ? (msg.empty() ? "FF Mode -> Render (Tier-1)" : msg) : ipc_.LastError(), !ok);
        }
        if (!isSkipMode) ImGui::SetItemDefaultFocus();
        ImGui::EndCombo();
        if (isSkipMode) ImGui::PushStyleColor(ImGuiCol_Text, ffModeCol);
    }
    if (isSkipMode) ImGui::PopStyleColor();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Turbo Fast-Forward Mode (persisted in mhw_tas.ini):\n"
                          "- Skip (Tier-2, default): Skips GPU Draw/Present between preview frames for max sim FPS (0-ULP safe).\n"
                          "- Render (Tier-1): Renders every frame with VSync/FPS limit unlocked.");
    }

    // Compact Preview Interval Selector (shown when in Skip mode)
    if (isSkipMode) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ffPrevComboW);
        if (ImGui::BeginCombo("##FfPreviewMs", prevLbl)) {
            static constexpr std::uint16_t kPreviewPresets[] = { 50U, 100U, 200U, 500U };
            for (const std::uint16_t ms : kPreviewPresets) {
                char itemLbl[32]{};
                std::snprintf(itemLbl, sizeof(itemLbl), "%ums%s",
                              static_cast<unsigned>(ms),
                              (ms == tas::kTasFfPreviewDefaultMs) ? " (default)" : "");
                const bool sel = (activePreviewMs == ms);
                if (ImGui::Selectable(itemLbl, sel)) {
                    std::string msg;
                    const bool ok = ipc_.SetFfMode(static_cast<std::uint8_t>(tas::TasFfMode::RenderSkip),
                                                   ms, &msg);
                    SetStatusBanner(ok ? (msg.empty() ? ("FF Preview -> " + std::to_string(ms) + "ms") : msg)
                                       : ipc_.LastError(), !ok);
                }
                if (sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("Render-Skip preview refresh interval (current: %ums, range %u..%ums).\n"
                              "Lower = smoother preview; Higher = faster FF simulation speed.",
                              static_cast<unsigned>(activePreviewMs),
                              static_cast<unsigned>(tas::kTasFfPreviewMinMs),
                              static_cast<unsigned>(tas::kTasFfPreviewMaxMs));
        }
    }

    // Compact Auto-Record Mode Toggle (fresh random seed per hunt/reset, auto-save to tas\auto\)
    {
        const char* autoRecLbl = autoRecEnabled ? "AutoRec:ON" : "AutoRec";
        const float autoRecW   = ImGui::CalcTextSize("AutoRec:ON").x + ImGui::GetStyle().FramePadding.x * 2.0f + 10.0f * uiScale;
        sameLineOrWrap(autoRecW);
        if (autoRecActive) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.80f, 0.20f, 0.18f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.90f, 0.28f, 0.24f, 1.0f));
        } else if (autoRecSuspended) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.32f, 0.35f, 0.40f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.42f, 0.45f, 0.50f, 1.0f));
        } else if (autoRecEnabled) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.48f, 0.12f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.86f, 0.58f, 0.18f, 1.0f));
        }
        if (ImGui::SmallButton(autoRecLbl)) {
            std::string msg;
            const bool nextState = !autoRecEnabled;
            const bool ok = ipc_.SetAutoRec(nextState, &msg);
            SetStatusBanner(ok ? (msg.empty() ? (nextState ? "AutoRec ON" : "AutoRec OFF") : msg)
                               : ipc_.LastError(), !ok);
        }
        if (autoRecActive || autoRecEnabled) {
            ImGui::PopStyleColor(2);
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("Auto-Record (solo quests only): fresh random seed every quest/reset,\n"
                              "auto-saves to tas\\auto\\ on reset or quest leave (clears kept forever, resets keep 20;\n"
                              "manual Play/Rec/Verify always take priority).\n"
                              "Status: %s",
                              autoRecActive ? "ACTIVE (recording hunt)"
                                            : (autoRecSuspended ? "PAUSED (manual mode active — Stop to IDLE to resume)"
                                                                : (autoRecEnabled ? "ARMED (waiting for quest/reset)" : "OFF")));
        }
    }
    ImGui::EndDisabled();

    // ---- Row 3: Better-IN-Q Loadout Picker (Pre-Record & Cross-User Tape Selector) ----
    const bool biqConnected = conn && hasShm_ && ((shm_.flags & tas::kShmFlagBiqConnected) != 0U);
    if (conn && hasShm_ && shm_.mode == 4U && shm_.restartSubStage != 0U) {
        ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f), "[%s]", RestartSubStageLabel(shm_.restartSubStage));
    } else if (!conn) {
        ImGui::TextDisabled("[OFFLINE]");
    } else if (!biqConnected) {
        ImGui::TextColored(ImVec4(0.85f, 0.55f, 0.25f, 1.0f), "[BIQ:OFF]");
    } else if (shm_.biqStage == 1U) {
        ImGui::TextColored(ImVec4(0.30f, 0.92f, 0.45f, 1.0f), "[Hub]");
    } else if (shm_.biqStage == 2U) {
        ImGui::TextColored(ImVec4(0.45f, 0.78f, 1.0f, 1.0f), "[Quest]");
    } else {
        ImGui::TextDisabled("[Stage %u]", shm_.biqStage);
    }

    ImGui::SameLine();
    ImGui::Text("BIQ Loadout:");
    ImGui::SameLine();

    const tas::TasIpcBiqSetEntry* selEntry = nullptr;
    for (const auto& s : biqSets_) {
        if (s.id == selectedBiqSetId_) {
            selEntry = &s;
            break;
        }
    }
    char previewBuf[224]{};
    if (selEntry) {
        if (selEntry->quest > 0) {
            std::snprintf(previewBuf, sizeof(previewBuf), "#%d %s [Q:%d Eq:%d Item:#%d]",
                          selEntry->id, selEntry->name, selEntry->quest, selEntry->equip, selEntry->itemStore);
        } else {
            std::snprintf(previewBuf, sizeof(previewBuf), "#%d %s [Eq:%d Item:#%d]",
                          selEntry->id, selEntry->name, selEntry->equip, selEntry->itemStore);
        }
    } else if (selectedBiqSetId_ > 0) {
        std::snprintf(previewBuf, sizeof(previewBuf), "#%d (not in local list)", selectedBiqSetId_);
    } else {
        std::snprintf(previewBuf, sizeof(previewBuf), "(None / Keep Current -1)");
    }

    ImGui::BeginDisabled(!conn || !biqConnected);
    const float biqComboW = std::clamp(ImGui::GetContentRegionAvail().x - 180.0f * uiScale,
                                       175.0f * uiScale, 300.0f * uiScale);
    ImGui::SetNextItemWidth(biqComboW);
    if (ImGui::BeginCombo("##BiqLoadout", previewBuf)) {
        if (ImGui::Selectable("(None / Keep Current -1)", selectedBiqSetId_ == tas::kBiqSetSkip)) {
            selectedBiqSetId_ = tas::kBiqSetSkip;
            biqUserPicked_    = true;
        }
        if (!biqSets_.empty()) {
            ImGui::Separator();
            for (const auto& s : biqSets_) {
                char qTag[24]{};
                if (s.quest > 0) std::snprintf(qTag, sizeof(qTag), "Q:%d ", s.quest);
                char itemLbl[288]{};
                if (s.foodName[0] != '\0') {
                    std::snprintf(itemLbl, sizeof(itemLbl), "#%d %s  (%sEq:%d Item:#%d Food:%s)##biq_%d",
                                  s.id, s.name, qTag, s.equip, s.itemStore, s.foodName, s.id);
                } else if (s.food >= 0) {
                    std::snprintf(itemLbl, sizeof(itemLbl), "#%d %s  (%sEq:%d Item:#%d Food:%d)##biq_%d",
                                  s.id, s.name, qTag, s.equip, s.itemStore, s.food, s.id);
                } else {
                    std::snprintf(itemLbl, sizeof(itemLbl), "#%d %s  (%sEq:%d Item:#%d)##biq_%d",
                                  s.id, s.name, qTag, s.equip, s.itemStore, s.id);
                }
                const bool isSel = (selectedBiqSetId_ == s.id);
                if (ImGui::Selectable(itemLbl, isSel)) {
                    selectedBiqSetId_ = s.id;
                    biqUserPicked_    = true;
                    if (s.quest > 0) {
                        questIdInput_      = static_cast<int>(s.quest);
                        questIdUserEdited_ = false;
                    }
                }
                if (isSel) ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("Select a Better-IN-Q loadout BEFORE clicking Rec -r / Play -r / Re-run.\n"
                          "- From Hub: applies loadout first, then departs quest (setId=-1).\n"
                          "- In Quest: unchanged -> fast -1; changed -> resets to Hub, applies, then departs.");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Refresh##Biq")) {
        RefreshBetterInqSets(/*forceAutoMatch=*/false);
        SetStatusBanner("Refreshed Better-IN-Q sets (" + std::to_string(biqSets_.size()) + " found)");
    }
    ImGui::SameLine();
    const bool sameLoadedForBind = conn && hasShm_ &&
                                   (std::strcmp(tapeNameBuf_, shm_.tapeName) == 0) &&
                                   (shm_.totalFrames > 0U);
    const bool canBind = sameLoadedForBind && (shm_.mode == 0U || shm_.mode == 3U);
    ImGui::BeginDisabled(!canBind);
    if (ImGui::SmallButton("Bind to Tape")) {
        const bool dirtyBeforeBind = dirty;
        tas::TasIpcSetTapeBiqReq req{};
        req.setId  = tas::kBiqSetSkip;
        req.foodId = -1;
        if (selEntry) {
            req.setId     = selEntry->id;
            req.equip     = selEntry->equip;
            req.itemStore = selEntry->itemStore;
            req.foodId    = selEntry->food;
            std::snprintf(req.setName,  sizeof(req.setName),  "%s", selEntry->name);
            std::snprintf(req.foodName, sizeof(req.foodName), "%s", selEntry->foodName);
        }
        std::string msg;
        const bool ok = ipc_.SetTapeBiqMeta(req, &msg);
        if (ok) {
            lastSyncedEditGen_ = ipc_.LastRespEditGen();
            (void)ipc_.PollShm(shm_);
            if (shm_.mode == 0U && !dirtyBeforeBind) {
                std::string saveMsg;
                const bool saved = ipc_.SaveTape(tapeNameBuf_, &saveMsg);
                if (saved) {
                    (void)ipc_.PollShm(shm_);
                    branchesDirty_ = true;
                    RefreshSelectedTapeRngHeader(/*force=*/true);
                    if (selEntry) {
                        SetStatusBanner("Bound #" + std::to_string(selEntry->id) + " \"" +
                                        std::string(selEntry->name) + "\" & saved");
                    } else {
                        SetStatusBanner("Cleared tape [betterinq] & saved");
                    }
                } else {
                    SetStatusBanner("Bound loadout in memory, but auto-save failed (" + ipc_.LastError() + "; click Save*)", true);
                }
            } else {
                SetStatusBanner("Tape [betterinq] updated (" + std::string(selEntry ? selEntry->name : "cleared") + "; Ctrl+S to save)");
            }
        } else {
            SetStatusBanner(ipc_.LastError(), true);
        }
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        if (!conn || !hasShm_) {
            ImGui::SetTooltip("Connect to the running game to bind a loadout to the loaded tape.");
        } else if (!sameLoadedForBind) {
            ImGui::SetTooltip("Click Load first to load '%s' before binding a Better-IN-Q loadout to it.", tapeNameBuf_);
        } else if (shm_.mode != 0U && shm_.mode != 3U) {
            ImGui::SetTooltip("Bind to Tape is available only while IDLE or PAUSED.");
        } else {
            ImGui::SetTooltip("Bind the selected local Better-IN-Q loadout (ID, name, equip, item_store, food) into the active tape's [betterinq] metadata.\n"
                              "When IDLE with no unsaved edits/recording, automatically saves to disk.");
        }
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();

    // Right-side Tape [betterinq] Metadata & Cross-User Match Indicator (auto-wraps onto next row if needed)
    const bool previewOtherTape = conn && hasShm_ &&
                                  (std::strcmp(tapeNameBuf_, shm_.tapeName) != 0) &&
                                  hasCachedTapeRng_ && (cachedTapeRngName_ == tapeNameBuf_);
    const std::int32_t tapeSetId    = previewOtherTape ? cachedTapeRngMeta_.biqSetId
                                    : ((conn && hasShm_) ? shm_.tapeBiqSetId     : offlineMeta_.biqSetId);
    const std::int32_t tapeEquip    = previewOtherTape ? cachedTapeRngMeta_.biqEquip
                                    : ((conn && hasShm_) ? shm_.tapeBiqEquip     : offlineMeta_.biqEquip);
    const std::int32_t tapeItem     = previewOtherTape ? cachedTapeRngMeta_.biqItemStore
                                    : ((conn && hasShm_) ? shm_.tapeBiqItemStore : offlineMeta_.biqItemStore);
    const std::int32_t tapeFoodId   = previewOtherTape ? cachedTapeRngMeta_.biqFoodId
                                    : ((conn && hasShm_) ? shm_.tapeBiqFoodId    : offlineMeta_.biqFoodId);
    const std::string  tapeSetName  = previewOtherTape ? cachedTapeRngMeta_.biqSetName
                                    : ((conn && hasShm_) ? std::string(shm_.tapeBiqSetName)  : offlineMeta_.biqSetName);
    const std::string  tapeFoodName = previewOtherTape ? cachedTapeRngMeta_.biqFoodName
                                    : ((conn && hasShm_) ? std::string(shm_.tapeBiqFoodName) : offlineMeta_.biqFoodName);

    if (tapeSetId > 0) {
        char tapeInfoBuf[256]{};
        std::snprintf(tapeInfoBuf, sizeof(tapeInfoBuf), "Tape: #%d \"%s\" [Eq:%d Item:#%d]",
                      tapeSetId,
                      tapeSetName.empty() ? "?" : tapeSetName.c_str(),
                      tapeEquip, tapeItem);
        char badgeBuf[64]{};
        ImVec4 badgeCol = ImVec4(0.65f, 0.65f, 0.65f, 1.0f);
        bool badgeMismatch = false;
        if (!conn || !biqConnected) {
            std::snprintf(badgeBuf, sizeof(badgeBuf), "[saved]");
        } else if (biqMatchState_ == BiqMatchState::Exact) {
            std::snprintf(badgeBuf, sizeof(badgeBuf), "[MATCH]");
            badgeCol = ImVec4(0.30f, 0.92f, 0.45f, 1.0f);
        } else if (biqMatchState_ == BiqMatchState::RemappedByName) {
            std::snprintf(badgeBuf, sizeof(badgeBuf), "[NAME->#%d]", biqMatchedLocalId_);
            badgeCol = ImVec4(0.40f, 0.85f, 1.0f, 1.0f);
        } else if (biqMatchState_ == BiqMatchState::Mismatch) {
            if (biqUserPicked_ && selectedBiqSetId_ > 0) {
                std::snprintf(badgeBuf, sizeof(badgeBuf), "[USING #%d]", selectedBiqSetId_);
                badgeCol = ImVec4(0.40f, 0.85f, 1.0f, 1.0f);
            } else {
                std::snprintf(badgeBuf, sizeof(badgeBuf), "[MISMATCH - pick local loadout!]");
                badgeCol      = ImVec4(1.0f, 0.65f, 0.18f, 1.0f);
                badgeMismatch = true;
            }
        }
        const float neededW = ImGui::CalcTextSize(tapeInfoBuf).x +
                              ImGui::CalcTextSize(badgeBuf).x + 20.0f * uiScale;
        sameLineOrWrap(neededW);
        ImGui::TextUnformatted(tapeInfoBuf);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Recorded in .mtas [betterinq]:\n"
                              "  set_id     = %d\n"
                              "  set_name   = %s\n"
                              "  equip      = %d\n"
                              "  item_store = %d\n"
                              "  food       = %d (%s)",
                              tapeSetId, tapeSetName.empty() ? "(none)" : tapeSetName.c_str(),
                              tapeEquip, tapeItem, tapeFoodId,
                              tapeFoodName.empty() ? "-" : tapeFoodName.c_str());
        }
        if (badgeBuf[0] != '\0') {
            ImGui::SameLine();
            if (!conn || !biqConnected) {
                ImGui::TextDisabled("%s", badgeBuf);
            } else {
                ImGui::TextColored(badgeCol, "%s", badgeBuf);
                if (badgeMismatch && ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("This .mtas was recorded with Better-IN-Q set #%d \"%s\" (Eq:%d, Item:#%d, Food:%d),\n"
                                      "which does not exist in your local Better-IN-Q sets.\n"
                                      "Create your matching loadout in-game and select it in the BIQ Loadout dropdown!",
                                      tapeSetId, tapeSetName.c_str(), tapeEquip, tapeItem, tapeFoodId);
                }
            }
        }
    } else if (selEntry) {
        char selInfoBuf[256]{};
        std::snprintf(selInfoBuf, sizeof(selInfoBuf), "Rec/Run will use #%d \"%s\" (Eq:%d Item:#%d)",
                      selEntry->id, selEntry->name, selEntry->equip, selEntry->itemStore);
        sameLineOrWrap(ImGui::CalcTextSize(selInfoBuf).x + 12.0f * uiScale);
        ImGui::TextColored(ImVec4(0.55f, 0.88f, 0.62f, 1.0f), "%s", selInfoBuf);
    } else {
        const char* noneTxt = "Tape Loadout: (none)";
        sameLineOrWrap(ImGui::CalcTextSize(noneTxt).x + 12.0f * uiScale);
        ImGui::TextDisabled("%s", noneTxt);
    }

    // ---- Safety Modal 1: Recording Over Existing Tape Guardrail (Default = Safe Copy!) ----
    if (openRecGuardModal_) {
        ImGui::OpenPopup("Confirm Record (Existing Tape)##RecGuardModal");
        openRecGuardModal_ = false;
    }
    if (ImGui::BeginPopupModal("Confirm Record (Existing Tape)##RecGuardModal", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f),
                           "Tape '%s.mtas' already exists on disk!", recGuardOrigName_.c_str());
        if (recGuardOrigFrames_ > 0U) {
            ImGui::Text("Existing file: %u frames (%.2fs @ %.0f FPS)",
                        recGuardOrigFrames_,
                        static_cast<double>(recGuardOrigFrames_) / static_cast<double>(recGuardOrigFps_),
                        static_cast<double>(recGuardOrigFps_));
        }
        ImGui::Separator();
        ImGui::Text("Recommended — record into a new copy (keeps original untouched):");
        ImGui::SetNextItemWidth(260.0f * uiScale);
        ImGui::InputText("##RecCopyName", recGuardCopyBuf_, sizeof(recGuardCopyBuf_));
        ImGui::Spacing();

        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.56f, 0.32f, 1.0f));
        if (ImGui::Button("Record as New Copy")) {
            const std::string cleanCopy = SanitizeBranchNameStudio(recGuardCopyBuf_);
            if (!cleanCopy.empty()) {
                LaunchRecordDirect(cleanCopy.c_str());
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::PopStyleColor();
        ImGui::SetItemDefaultFocus();

        ImGui::SameLine();
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.72f, 0.20f, 0.20f, 1.0f));
        char ovLbl[128]{};
        std::snprintf(ovLbl, sizeof(ovLbl), "Overwrite '%s' (auto-backup to tas\\backups\\)", recGuardOrigName_.c_str());
        if (ImGui::Button(ovLbl)) {
            LaunchRecordDirect(recGuardOrigName_.c_str());
            ImGui::CloseCurrentPopup();
        }
        ImGui::PopStyleColor();
        ImGui::EndPopup();
    }

    // ---- Safety Modal 2: Rolling Tape Backup Browser & One-Click Restore ----
    if (openBackupsModal_) {
        ImGui::OpenPopup("Tape Backups (tas\\backups\\)##BackupsModal");
        openBackupsModal_ = false;
    }
    ImGui::SetNextWindowSize(ImVec2(560.0f * uiScale, 360.0f * uiScale), ImGuiCond_FirstUseEver);
    if (ImGui::BeginPopupModal("Tape Backups (tas\\backups\\)##BackupsModal", nullptr)) {
        ImGui::TextDisabled("Automatic snapshots saved before any overwrite (newest 20 per tape).");
        ImGui::SameLine();
        if (ImGui::SmallButton("Refresh##Bk")) {
            ScanBackups();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Close##Bk") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::Separator();

        if (backups_.empty()) {
            ImGui::TextDisabled("No backups found in %s\\backups\\ yet.", tasDir_.c_str());
        } else if (ImGui::BeginTable("##BackupsTbl", 5,
                                     ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg |
                                     ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingFixedFit,
                                     ImVec2(0.0f, -1.0f))) {
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableSetupColumn("Saved At", ImGuiTableColumnFlags_WidthFixed, 136.0f * uiScale);
            ImGui::TableSetupColumn("Tape",     ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Frames",   ImGuiTableColumnFlags_WidthFixed, 84.0f * uiScale);
            ImGui::TableSetupColumn("FP",       ImGuiTableColumnFlags_WidthFixed, 34.0f * uiScale);
            ImGui::TableSetupColumn("Action",   ImGuiTableColumnFlags_WidthFixed, 68.0f * uiScale);
            ImGui::TableHeadersRow();

            int restoreIdx = -1;
            for (std::size_t i = 0U; i < backups_.size(); ++i) {
                const auto& bk = backups_[i];
                ImGui::TableNextRow();
                ImGui::PushID(static_cast<int>(i));
                ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(bk.timestampLabel.c_str());
                ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(bk.origTapeName.c_str());
                ImGui::TableSetColumnIndex(2); ImGui::Text("%u (%.0f)", bk.totalFrames, static_cast<double>(bk.tapeFps));
                ImGui::TableSetColumnIndex(3); ImGui::TextUnformatted(bk.hasFp ? "yes" : "-");
                ImGui::TableSetColumnIndex(4);
                if (ImGui::SmallButton("Restore")) {
                    restoreIdx = static_cast<int>(i);
                }
                ImGui::PopID();
            }
            ImGui::EndTable();

            if (restoreIdx >= 0 && static_cast<std::size_t>(restoreIdx) < backups_.size()) {
                const BackupEntry chosen = backups_[static_cast<std::size_t>(restoreIdx)];
                if (RestoreBackupEntry(chosen)) {
                    ImGui::CloseCurrentPopup();
                }
            }
        }
        ImGui::EndPopup();
    }
}

void TasStudioApp::RenderTelemetryPanel() {
    if (!ImGui::Begin("Telemetry (GS & Fatalis)")) {
        ImGui::End();
        return;
    }

    const float offlineFps = (offlineMeta_.fps >= 30.0f && offlineMeta_.fps <= 240.0f) ? offlineMeta_.fps : 60.0f;
    if (!ipc_.IsConnected() || !hasShm_ || (shm_.flags & tas::kShmFlagHasTelemetry) == 0U) {
        ImGui::TextDisabled("Connect to MonsterHunterWorld.exe with rng_tas.dll loaded to view live telemetry.");
        ImGui::Spacing();
        ImGui::Text("Offline Tape Summary:");
        ImGui::BulletText("Directory : %s", tasDir_.c_str());
        ImGui::BulletText("Frames    : %zu (%.2fs @ %.0fHz)",
                          frames_.size(),
                          static_cast<double>(frames_.size()) / static_cast<double>(offlineFps),
                          static_cast<double>(offlineFps));
        ImGui::BulletText("Markers   : %zu", markers_.size());
        ImGui::BulletText("Quest ID  : %u", offlineMeta_.questId);
        ImGui::BulletText("Sweetspot : %s", offlineMeta_.rngSweetspotMode.c_str());
        if (offlineMeta_.biqSetId > 0) {
            ImGui::BulletText("Loadout   : #%d \"%s\" (Eq:%d Item:#%d Food:%d %s)",
                              offlineMeta_.biqSetId, offlineMeta_.biqSetName.c_str(),
                              offlineMeta_.biqEquip, offlineMeta_.biqItemStore,
                              offlineMeta_.biqFoodId, offlineMeta_.biqFoodName.c_str());
        } else {
            ImGui::BulletText("Loadout   : (none)");
        }
        ImGui::End();
        return;
    }

    const tas::TasTelemetrySnapshot& t = shm_.telemetry;
    const float activeFps = (shm_.targetFps >= 30.0f && shm_.targetFps <= 240.0f) ? shm_.targetFps : 60.0f;

    // ---- Greatsword & Player Section ----
    if (ImGui::CollapsingHeader("Player & Greatsword (uWp00)", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (!t.hasPlayer) {
            ImGui::TextDisabled("No active local player in scene.");
        } else {
            ImGui::Text("Action   : %d : %d  (t=%.3fs) [%.0f FPS]",
                        t.plActSet, t.plActId, static_cast<double>(t.plActTime), static_cast<double>(activeFps));
            ImGui::Text("Pos      : (%.2f, %.2f, %.2f)",
                        static_cast<double>(t.plPos[0]), static_cast<double>(t.plPos[1]), static_cast<double>(t.plPos[2]));
            if (t.hasCamera) {
                ImGui::Text("Camera   : pitch=%.2f deg  yaw=%.2f deg",
                            static_cast<double>(t.camPitch), static_cast<double>(t.camYaw));
            }

            // Charge Level & Overcharge Margin Bar (scaled to activeFps!)
            if (t.hasGsWeapon) {
                const float ocRemF = (t.gsOverchargeTime > 0.0f && t.gsChargeTimer > 0.0f)
                    ? (t.gsOverchargeTime - t.gsChargeTimer) * activeFps
                    : 0.0f;
                const float frac = (t.gsOverchargeTime > 0.001f)
                    ? std::clamp(t.gsChargeTimer / t.gsOverchargeTime, 0.0f, 1.0f)
                    : 0.0f;
                ImVec4 barCol(0.28f, 0.65f, 0.95f, 1.0f);
                if (t.gsChargeLevel >= 3) {
                    const float warnF = 8.0f * (activeFps / 60.0f);
                    barCol = (ocRemF > 0.0f && ocRemF <= warnF)
                        ? ImVec4(0.95f, 0.25f, 0.22f, 1.0f)
                        : ImVec4(0.95f, 0.68f, 0.18f, 1.0f);
                }
                char chgTxt[96]{};
                std::snprintf(chgTxt, sizeof(chgTxt), "%s Lv%d  %.3fs/%.3fs  (OC -%.1fF)",
                              GsChargeTypeLabel(t.gsChargeType), t.gsChargeLevel,
                              static_cast<double>(t.gsChargeTimer),
                              static_cast<double>(t.gsOverchargeTime),
                              static_cast<double>(ocRemF));
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram, barCol);
                ImGui::ProgressBar(frac, ImVec2(-1.0f, 0.0f), chgTxt);
                ImGui::PopStyleColor();

                ImGui::Text("Aura:%d  TCS-Ex:%s  Sharp:%d",
                            t.gsAuraLevel, t.gsTcsExFlag ? "ON" : "off", t.plSharpness);
            }

            // Granular Cancel / Pre-Input Buffer Windows (`PlMotionInput` exact MHW 15.23 decoding)
            {
                struct WinBadge { std::uint32_t mask; const char* lbl; };
                static constexpr WinBadge kExecBadges[] = {
                    { tas::kCancelMaskChargeY,   "CHG/Y" },
                    { tas::kCancelMaskTackleB,   "TCKL/B" },
                    { tas::kCancelMaskRollA,     "ROLL/A" },
                    { tas::kCancelMaskSlinger,   "SLING" },
                    { tas::kCancelMaskGuardRT,   "GRD/RT" },
                    { tas::kCancelMaskSheatheRB, "SHTH" },
                    { tas::kCancelMaskYB,        "Y+B" },
                    { tas::kCancelMaskMove,      "MOVE" },
                };
                auto drawWrappedBadges = [](const char* prefix, std::uint32_t mask, const ImVec4& activeCol,
                                            bool showGsExtras, std::uint32_t execMask) {
                    ImGui::TextDisabled("%s", prefix);
                    bool anyDrawn = false;
                    const float itemSp = ImGui::GetStyle().ItemSpacing.x;
                    auto putBadge = [&](const char* txt, const ImVec4& col) {
                        const float need = ImGui::CalcTextSize(txt).x + itemSp;
                        if (ImGui::GetContentRegionAvail().x >= need) {
                            ImGui::SameLine();
                        }
                        ImGui::TextColored(col, "%s", txt);
                        anyDrawn = true;
                    };
                    for (const auto& b : kExecBadges) {
                        if ((mask & b.mask) != 0U) {
                            char tok[24]{};
                            std::snprintf(tok, sizeof(tok), "[%s]", b.lbl);
                            putBadge(tok, activeCol);
                        }
                    }
                    if (showGsExtras) {
                        if ((execMask & tas::kCancelMaskChargeTurn) != 0U) {
                            putBadge("[AIM]", ImVec4(0.95f, 0.78f, 0.30f, 1.0f));
                        }
                        if ((execMask & tas::kCancelMaskChargeHold) != 0U) {
                            putBadge("[HOLD]", ImVec4(0.95f, 0.78f, 0.30f, 1.0f));
                        }
                    }
                    if (!anyDrawn) {
                        ImGui::SameLine();
                        ImGui::TextDisabled("closed");
                    }
                };
                drawWrappedBadges("Cancel:", t.cancelExecMask, ImVec4(0.25f, 0.95f, 0.45f, 1.0f),
                                  /*showGsExtras=*/true, t.cancelExecMask);
                drawWrappedBadges("PreBuf:", t.cancelBufMask, ImVec4(0.40f, 0.85f, 1.0f, 1.0f),
                                  /*showGsExtras=*/false, 0U);
            }

            // Accurate Hitstop Badge (distinguishes Freeze/Ramp vs 1.00x Post cooldown)
            if (t.hitstopState == 0) {
                ImGui::TextColored(ImVec4(1.0f, 0.36f, 0.28f, 1.0f),
                                   "Hitstop: FREEZE %.1fF (%.2fx)",
                                   static_cast<double>(t.hitstopRemainingFrames),
                                   static_cast<double>(t.hitstopScale));
            } else if (t.hitstopState == 1 && (t.hitstopScale < 0.999f || t.hitstopRemainingFrames > 0.0f)) {
                ImGui::TextColored(ImVec4(1.0f, 0.68f, 0.24f, 1.0f),
                                   "Hitstop: RAMP %.1fF (%.2fx)",
                                   static_cast<double>(t.hitstopRemainingFrames),
                                   static_cast<double>(t.hitstopScale));
            } else if (t.hitstopState == 2) {
                ImGui::TextColored(ImVec4(0.70f, 0.72f, 0.50f, 1.0f),
                                   "Hitstop: POST 1.00x (%.1fF cd)",
                                   static_cast<double>(t.hitstopPostRemainingFrames));
            } else {
                ImGui::TextDisabled("Hitstop: OFF");
            }

            // Frostcraft Bar
            char fcTxt[48]{};
            if (t.frostcraftTier >= 0 && t.frostcraftTier <= 3) {
                std::snprintf(fcTxt, sizeof(fcTxt), "Frostcraft T%d (%.1f%%)", t.frostcraftTier, static_cast<double>(t.frostcraftGauge));
            } else {
                std::snprintf(fcTxt, sizeof(fcTxt), "Frostcraft T- (%.1f%%)", static_cast<double>(t.frostcraftGauge));
            }
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.35f, 0.80f, 0.98f, 1.0f));
            ImGui::ProgressBar(std::clamp(t.frostcraftGauge / 100.0f, 0.0f, 1.0f), ImVec2(-1.0f, 0.0f), fcTxt);
            ImGui::PopStyleColor();

            // HP / Stamina / Armor Flags
            ImGui::Text("HP: %.0f/%.0f  Stam: %.0f/%.0f",
                        static_cast<double>(t.plCurHp), static_cast<double>(t.plMaxHp),
                        static_cast<double>(t.plCurStamina), static_cast<double>(t.plMaxStamina));
            ImGui::Text("Armor: %s%s%s%s",
                        t.isInvuln ? "[INVULN] " : "",
                        t.isHyperArmor ? "[HYPER] " : "",
                        t.isSuperArmor ? "[SUPER] " : "",
                        t.isTackle ? "[TACKLE] " : "");
            if (!t.isInvuln && !t.isHyperArmor && !t.isSuperArmor && !t.isTackle) {
                ImGui::SameLine();
                ImGui::TextDisabled("none");
            }
        }
    }

    // ---- Universal Target Monster Section (All Large Monsters + Fatalis Extras) ----
    const bool hasEm = (t.hasMonster != 0U || t.hasFatalis != 0U);
    char monHeader[96]{};
    if (!hasEm) {
        std::snprintf(monHeader, sizeof(monHeader), "Target Monster###TargetMonster");
    } else if (t.hasFatalis) {
        std::snprintf(monHeader, sizeof(monHeader), "Monster: Fatalis (ID 101)###TargetMonster");
    } else {
        std::snprintf(monHeader, sizeof(monHeader), "Monster (ID %u)###TargetMonster", t.emMonsterId);
    }
    if (ImGui::CollapsingHeader(monHeader, ImGuiTreeNodeFlags_DefaultOpen)) {
        if (!hasEm) {
            ImGui::TextDisabled("No large monster currently loaded.");
        } else {
            const float hpFrac = (t.emMaxHp > 1.0f) ? std::clamp(t.emCurHp / t.emMaxHp, 0.0f, 1.0f) : 0.0f;
            char hpTxt[96]{};
            if (t.hasFatalis) {
                std::snprintf(hpTxt, sizeof(hpTxt), "HP %.0f / %.0f (%.1f%%)  P%d%s",
                              static_cast<double>(t.emCurHp), static_cast<double>(t.emMaxHp),
                              static_cast<double>(hpFrac * 100.0f),
                              t.emPhase + 1, t.emFinalMode ? " [BLUE]" : "");
            } else {
                std::snprintf(hpTxt, sizeof(hpTxt), "HP %.0f / %.0f (%.1f%%)",
                              static_cast<double>(t.emCurHp), static_cast<double>(t.emMaxHp),
                              static_cast<double>(hpFrac * 100.0f));
            }
            ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.85f, 0.25f, 0.28f, 1.0f));
            ImGui::ProgressBar(hpFrac, ImVec2(-1.0f, 0.0f), hpTxt);
            ImGui::PopStyleColor();

            if (t.hasFatalis && t.emP1ToP2HpPct > 0.0f) {
                ImGui::TextDisabled("P1->P2 Nova Threshold: %.1f%% (%.0f HP)",
                                    static_cast<double>(t.emP1ToP2HpPct * 100.0f),
                                    static_cast<double>(t.emP1ToP2HpPct * t.emMaxHp));
            }

            // Universal Breakable Parts (`DamageBreakParts` Main + Sub-part, all monsters)
            const std::uint32_t brkCnt = (t.emPartBreakCount > tas::kTasMaxMonsterParts)
                ? tas::kTasMaxMonsterParts : static_cast<std::uint32_t>(t.emPartBreakCount);
            if (brkCnt > 0U) {
                ImGui::TextDisabled("Breakable Parts (%u):", static_cast<unsigned>(brkCnt));
                const float barH = ImGui::GetFontSize() + 4.0f;
                for (std::uint32_t i = 0U; i < brkCnt; ++i) {
                    const auto& b = t.emPartsBreak[i];
                    const int partNum = (b.groupIdx >= 0) ? (b.groupIdx + 1) : (b.breakId + 1);
                    const bool isExh = (b.exhausted != 0U);
                    const float frac = isExh
                        ? 1.0f
                        : ((b.maxHp > 1.0f) ? std::clamp(b.curHp / b.maxHp, 0.0f, 1.0f) : 0.0f);
                    char brkLbl[128]{};
                    char nameTag[40]{};
                    if (t.hasFatalis && b.breakId == 0) {
                        std::snprintf(nameTag, sizeof(nameTag), "Part 1 (Head)");
                    } else {
                        std::snprintf(nameTag, sizeof(nameTag), "Part %d", partNum);
                    }
                    if (isExh) {
                        std::snprintf(brkLbl, sizeof(brkLbl), "%s Brk %u/%u [MAX]",
                                      nameTag,
                                      static_cast<unsigned>(b.breakCount),
                                      static_cast<unsigned>(b.maxBreaks));
                    } else if (b.maxBreaks > 0U) {
                        std::snprintf(brkLbl, sizeof(brkLbl), "%s Brk %u/%u: %.0f / %.0f",
                                      nameTag,
                                      static_cast<unsigned>(b.breakCount),
                                      static_cast<unsigned>(b.maxBreaks),
                                      static_cast<double>(b.curHp),
                                      static_cast<double>(b.maxHp));
                    } else {
                        std::snprintf(brkLbl, sizeof(brkLbl), "%s Brk #%u: %.0f / %.0f",
                                      nameTag,
                                      static_cast<unsigned>(b.breakCount),
                                      static_cast<double>(b.curHp),
                                      static_cast<double>(b.maxHp));
                    }
                    ImGui::PushStyleColor(ImGuiCol_PlotHistogram,
                                          isExh ? ImVec4(0.28f, 0.78f, 0.42f, 1.0f)
                                                : ImVec4(0.92f, 0.62f, 0.18f, 1.0f));
                    ImGui::ProgressBar(frac, ImVec2(-1.0f, barH), brkLbl);
                    ImGui::PopStyleColor();
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("Part %d | Break ID #%d | %s | reqDepl=%u | enabled=%u",
                                          partNum, b.breakId + 1,
                                          b.isSubPart ? "Sub-Part Break" : "Main Group Break",
                                          static_cast<unsigned>(b.reqDepl),
                                          static_cast<unsigned>(b.enabled));
                    }
                }
            } else if (t.hasFatalis) {
                const bool maxHeadBroken = (t.emHeadBreakCount >= 2);
                const float hbFrac = maxHeadBroken
                    ? 1.0f
                    : ((t.emHeadBreakMaxHp > 1.0f) ? std::clamp(t.emHeadBreakCurHp / t.emHeadBreakMaxHp, 0.0f, 1.0f) : 0.0f);
                char hbTxt[96]{};
                if (maxHeadBroken) {
                    std::snprintf(hbTxt, sizeof(hbTxt), "Part 1 (Head) Brk 2/2 [MAX]");
                } else {
                    std::snprintf(hbTxt, sizeof(hbTxt), "Part 1 (Head) Brk %d/2: %.0f / %.0f",
                                  t.emHeadBreakCount,
                                  static_cast<double>(t.emHeadBreakCurHp),
                                  static_cast<double>(t.emHeadBreakMaxHp));
                }
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram,
                                      maxHeadBroken ? ImVec4(0.28f, 0.78f, 0.42f, 1.0f)
                                                    : ImVec4(0.92f, 0.62f, 0.18f, 1.0f));
                ImGui::ProgressBar(hbFrac, ImVec2(-1.0f, 0.0f), hbTxt);
                ImGui::PopStyleColor();
            }

            // Universal All-Parts Flinch HP & Tenderize (`DamageGroupParam[0..N-1]`)
            const std::uint32_t flCnt = (t.emPartFlinchCount > tas::kTasMaxMonsterParts)
                ? tas::kTasMaxMonsterParts : static_cast<std::uint32_t>(t.emPartFlinchCount);
            if (flCnt > 0U) {
                char flHeader[64]{};
                std::snprintf(flHeader, sizeof(flHeader), "Parts Flinch & Wound (%u)###MonsterPartsFlinch",
                              static_cast<unsigned>(flCnt));
                if (ImGui::TreeNodeEx(flHeader, ImGuiTreeNodeFlags_DefaultOpen)) {
                    const float barH = ImGui::GetFontSize() + 3.0f;
                    for (std::uint32_t p = 0U; p < flCnt; ++p) {
                        const auto& pf = t.emPartsFlinch[p];
                        if (pf.maxHp <= 0.5f && pf.flinchCount == 0 && pf.tenderized == 0U) continue;
                        const float frac = (pf.maxHp > 1.0f) ? std::clamp(pf.curHp / pf.maxHp, 0.0f, 1.0f) : 0.0f;
                        const bool clamped = (pf.maxHp > 1.0f && pf.curHp <= 0.5f);
                        char pName[32]{};
                        if (t.hasFatalis && p == 0U) {
                            std::snprintf(pName, sizeof(pName), "P1(Head)");
                        } else {
                            std::snprintf(pName, sizeof(pName), "Part %u", static_cast<unsigned>(p + 1U));
                        }
                        char tndTag[28]{};
                        if (pf.tenderized != 0U) {
                            std::snprintf(tndTag, sizeof(tndTag), " [TND %.0fs]", static_cast<double>(pf.tenderRemSec));
                        }
                        char flTxt[128]{};
                        std::snprintf(flTxt, sizeof(flTxt), "%s #%d: %.0f/%.0f%s%s",
                                      pName, pf.flinchCount,
                                      static_cast<double>(pf.curHp),
                                      static_cast<double>(pf.maxHp),
                                      clamped ? " [WAIT]" : "",
                                      tndTag);
                        const ImVec4 col = (pf.tenderized != 0U)
                            ? ImVec4(0.42f, 0.62f, 0.94f, 1.0f)
                            : ImVec4(0.68f, 0.44f, 0.88f, 1.0f);
                        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, col);
                        ImGui::ProgressBar(frac, ImVec2(-1.0f, barH), flTxt);
                        ImGui::PopStyleColor();
                    }
                    ImGui::TreePop();
                }
            } else {
                const float flFrac = (t.emHeadFlinchMaxHp > 1.0f)
                    ? std::clamp(t.emHeadFlinchCurHp / t.emHeadFlinchMaxHp, 0.0f, 1.0f) : 0.0f;
                const bool flClamped = (t.emHeadFlinchMaxHp > 1.0f && t.emHeadFlinchCurHp <= 0.5f);
                char flTxt[96]{};
                std::snprintf(flTxt, sizeof(flTxt), "Part 1 Flinch #%d: %.0f / %.0f%s",
                              t.emHeadFlinchCount,
                              static_cast<double>(t.emHeadFlinchCurHp),
                              static_cast<double>(t.emHeadFlinchMaxHp),
                              flClamped ? " [WAIT]" : "");
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.70f, 0.45f, 0.90f, 1.0f));
                ImGui::ProgressBar(flFrac, ImVec2(-1.0f, 0.0f), flTxt);
                ImGui::PopStyleColor();
            }

            ImGui::Text("Em Action : %d:%d (t=%.2fs)  launch=%d",
                        t.emActSet, t.emActId, static_cast<double>(t.emActTime), t.emLastLaunchAct);
            if (t.hasHeadBone) {
                ImGui::Text("P1 Bone   : 3D=%.1f  XZ=%.1f  dY=%.1f  Yaw=%+.1f deg",
                            static_cast<double>(t.distToHead3D),
                            static_cast<double>(t.distToHeadXZ),
                            static_cast<double>(t.headDeltaY),
                            static_cast<double>(t.headYawOffsetRad * kRadToDeg));
                float aimP = 0.0f, aimY = 0.0f;
                if (tas::ComputeFatalisHeadAimAnglesDeg(t, headAimYawOffDeg_, headAimYawOnly_, aimP, aimY)) {
                    ImGui::TextColored(ImVec4(0.45f, 0.88f, 1.0f, 1.0f),
                                       "Aim->P1   : p=%+.2f deg  y=%+.2f deg",
                                       static_cast<double>(aimP), static_cast<double>(aimY));
                }
            }
        }
    }

    // ---- Engine Health Footer ----
    if (ImGui::CollapsingHeader("Runtime Diagnostics", 0)) {
        ImGui::Text("Hooks Mask : 0x%03X | Hook0 Health: %u", shm_.installedHookMask, static_cast<unsigned>(shm_.hook0Health));
        ImGui::Text("ThreadNum  : %u | SimTicks: %llu", shm_.liveThreadNum, static_cast<unsigned long long>(shm_.simTickCounter));
        const bool diagSkipMode   = (shm_.ffMode != static_cast<std::uint8_t>(tas::TasFfMode::Render));
        const bool diagSkipActive = (shm_.renderSkipActive != 0U) || ((shm_.flags & tas::kShmFlagRenderSkipActive) != 0U);
        const float diagSimFps    = (shm_.liveSimFps > 0.0f && std::isfinite(shm_.liveSimFps)) ? shm_.liveSimFps : 0.0f;
        const float diagMul       = (activeFps > 0.5f) ? (diagSimFps / activeFps) : 0.0f;
        const std::uint16_t diagPrevMs =
            (shm_.ffPreviewMs >= tas::kTasFfPreviewMinMs && shm_.ffPreviewMs <= tas::kTasFfPreviewMaxMs)
                ? shm_.ffPreviewMs
                : tas::kTasFfPreviewDefaultMs;
        ImGui::Text("FF Mode    : %s (%ums) | Skip: %s | Sim: %.1f FPS (%.2fx)",
                    diagSkipMode ? "Skip" : "Render",
                    static_cast<unsigned>(diagPrevMs),
                    diagSkipActive ? "ACTIVE" : "idle",
                    static_cast<double>(diagSimFps),
                    static_cast<double>(diagMul));
        const bool diagAutoEn   = StudioIpcClient::IsAutoRecEnabled(shm_);
        const bool diagAutoAct  = StudioIpcClient::IsAutoRecActive(shm_);
        const bool diagAutoSusp = diagAutoEn && !diagAutoAct && (shm_.mode != 0U);
        ImGui::Text("AutoRec    : %s",
                    diagAutoAct ? "ON (ACTIVE)"
                                : (diagAutoSusp ? "ON (paused by manual mode)"
                                                : (diagAutoEn ? "ON (armed)" : "off")));
        ImGui::Text("FP Rec/Ref : %u / %u | Better-IN-Q: %s",
                    shm_.recFpCount, shm_.refFpCount,
                    (shm_.flags & tas::kShmFlagBiqConnected) ? "ON" : "off");
        if ((shm_.flags & tas::kShmFlagExternalPauseWarn) != 0U) {
            ImGui::TextColored(ImVec4(1.0f, 0.55f, 0.25f, 1.0f), "WARN: External pause mod detected!");
        }
    }

    ImGui::End();
}

void TasStudioApp::RenderPianoRollPanel() {
    if (!ImGui::Begin("Frame Piano-Roll")) {
        ImGui::End();
        return;
    }

    const float        uiScale = std::max(0.75f, ImGui::GetFontSize() / 16.0f);
    const std::int32_t total   = static_cast<std::int32_t>(frames_.size());
    if (total > 0) {
        selStart_ = std::clamp(selStart_, 0, total - 1);
        selEnd_   = std::clamp(selEnd_, selStart_, total - 1);
    } else {
        selStart_ = 0;
        selEnd_   = 0;
    }

    // ---- Range Selection & Quick Batch Bar ----
    ImGui::Text("Sel:");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(68.0f);
    ImGui::InputInt("##SelStart", &selStart_, 0, 0);
    ImGui::SameLine();
    ImGui::Text("..");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(68.0f);
    ImGui::InputInt("##SelEnd", &selEnd_, 0, 0);
    if (total > 0) {
        selStart_ = std::clamp(selStart_, 0, total - 1);
        selEnd_   = std::clamp(selEnd_, selStart_, total - 1);
    }

    ImGui::SameLine();
    ImGui::SetNextItemWidth(48.0f);
    ImGui::InputInt("##InsN", &insertCountInput_, 0, 0);
    insertCountInput_ = std::clamp(insertCountInput_, 1, 1024);
    ImGui::SameLine();
    if (ImGui::SmallButton("Insert")) {
        const std::uint32_t at = (total > 0) ? static_cast<std::uint32_t>(selStart_) : 0U;
        ApplyInsert(at, static_cast<std::uint32_t>(insertCountInput_), nullptr, true);
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(total == 0);
    if (ImGui::SmallButton("Delete Sel")) {
        const std::uint32_t cnt = static_cast<std::uint32_t>(selEnd_ - selStart_ + 1);
        ApplyDelete(static_cast<std::uint32_t>(selStart_), cnt, true);
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Truncate After Sel")) {
        if (selEnd_ + 1 < total) {
            ApplyTruncate(static_cast<std::uint32_t>(selEnd_ + 1), true);
        }
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::Checkbox("Follow Playhead", &followPlayhead_);
    if (ipc_.IsConnected() && hasShm_) {
        ImGui::SameLine();
        if (ImGui::SmallButton("Jump Playhead")) {
            scrollToFrameReq_  = true;
            scrollTargetFrame_ = shm_.curFrame;
        }
    }

    // ---- Range Analog / Camera Ramp Sub-bar (Collapsible) ----
    if (ImGui::CollapsingHeader("Range Batch Edit (Buttons / Sticks / CAM(N-1)->Act(N) Ramp)", 0)) {
        ImGui::BeginDisabled(total == 0);
        ImGui::Text("Fill Range [%d..%d] Buttons:", selStart_, selEnd_);
        for (int ci = 0; ci < kPianoPadColCount; ++ci) {
            const auto& col = kPianoPadCols[ci];
            if (ci != 0 && ci != 5) ImGui::SameLine();
            char btnSet[32]{};
            std::snprintf(btnSet, sizeof(btnSet), "+%s##rset", col.label);
            if (ImGui::SmallButton(btnSet)) {
                std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
                for (auto& fr : patch) ApplyPadBitChangeToFrame(fr, col.padBit, col.cmdBit, true);
                ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true);
            }
            ImGui::SameLine();
            char btnClr[32]{};
            std::snprintf(btnClr, sizeof(btnClr), "-%s##rclr", col.label);
            if (ImGui::SmallButton(btnClr)) {
                std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
                for (auto& fr : patch) ApplyPadBitChangeToFrame(fr, col.padBit, col.cmdBit, false);
                ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true);
            }
        }

        // Stick fill (2D Circular Pad + Bidirectional Polar/Cartesian + Shortest-Arc Angle Ramp)
        ImGui::Spacing();
        const float batchAvailX   = ImGui::GetContentRegionAvail().x;
        const bool  batchTwoCols  = (batchAvailX >= 450.0f * uiScale);
        const float batchPadSize  = 104.0f * uiScale;

        auto drawBatchStickBlock = [&](bool isRight, float& sx, float& sy, float& ang, float& mag) {
            const ImVec4 hdrCol = isRight
                ? ImVec4(1.0f, 0.78f, 0.42f, 1.0f)
                : ImVec4(0.45f, 0.85f, 1.0f, 1.0f);
            const ImU32 padAccent = isRight
                ? IM_COL32(255, 185, 75, 255)
                : IM_COL32(75, 210, 255, 255);
            ImGui::TextColored(hdrCol, "%s Fill [%d..%d]", isRight ? "R-Stick" : "L-Stick", selStart_, selEnd_);
            DrawStickPadWidget(isRight ? "##BatchRPad" : "##BatchLPad", sx, sy, ang, mag, batchPadSize, uiScale, padAccent);
            if (ImGui::SmallButton(isRight ? "Apply R-Stick##br" : "Apply L-Stick##bl")) {
                std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
                for (auto& fr : patch) {
                    ApplyStickToFrame(fr, isRight, sx, sy);
                }
                ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, true);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton(isRight ? "Pick F(Start)##brp" : "Pick F(Start)##blp")) {
                if (selStart_ >= 0 && selStart_ < total) {
                    const auto& src = frames_[static_cast<std::size_t>(selStart_)].pad[0];
                    sx  = isRight ? src.rx : src.lx;
                    sy  = isRight ? src.ry : src.ly;
                    ang = 0.0f;
                    mag = 0.0f;
                    StickCartesianToPolar(sx, sy, ang, mag);
                }
            }
        };

        if (batchTwoCols && ImGui::BeginTable("##BatchStickGrid", 2, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            drawBatchStickBlock(false, editLx_, editLy_, editLAngleDeg_, editLMag_);
            ImGui::TableSetColumnIndex(1);
            drawBatchStickBlock(true,  editRx_, editRy_, editRAngleDeg_, editRMag_);
            ImGui::EndTable();
        } else {
            drawBatchStickBlock(false, editLx_, editLy_, editLAngleDeg_, editLMag_);
            ImGui::Spacing();
            drawBatchStickBlock(true,  editRx_, editRy_, editRAngleDeg_, editRMag_);
        }

        // Stick Angle Ramp (shortest-arc angle interpolation + linear magnitude across [selStart..selEnd])
        ImGui::Spacing();
        ImGui::TextDisabled("Stick Ramp:");
        ImGui::SameLine();
        ImGui::RadioButton("L##srw", &stickRampWhich_, 0);
        ImGui::SameLine();
        ImGui::RadioButton("R##srw", &stickRampWhich_, 1);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(74.0f * uiScale);
        ImGui::DragFloat("Ang0##sr", &stickRampAng0_, 1.0f, -180.0f, 180.0f, "%+.1f");
        stickRampAng0_ = std::clamp(stickRampAng0_, -180.0f, 180.0f);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(56.0f * uiScale);
        ImGui::DragFloat("Mag0##sr", &stickRampMag0_, 0.01f, 0.0f, 1.0f, "%.2f");
        stickRampMag0_ = std::clamp(stickRampMag0_, 0.0f, 1.0f);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(74.0f * uiScale);
        ImGui::DragFloat("Ang1##sr", &stickRampAng1_, 1.0f, -180.0f, 180.0f, "%+.1f");
        stickRampAng1_ = std::clamp(stickRampAng1_, -180.0f, 180.0f);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(56.0f * uiScale);
        ImGui::DragFloat("Mag1##sr", &stickRampMag1_, 0.01f, 0.0f, 1.0f, "%.2f");
        stickRampMag1_ = std::clamp(stickRampMag1_, 0.0f, 1.0f);
        ImGui::SameLine();
        if (ImGui::SmallButton("Ramp Stick")) {
            std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
            const std::size_t n       = patch.size();
            const bool        isRight = (stickRampWhich_ != 0);
            for (std::size_t i = 0U; i < n; ++i) {
                const float t   = (n > 1U) ? (static_cast<float>(i) / static_cast<float>(n - 1U)) : 1.0f;
                const float ang = tas::LerpAngleDegShortest(stickRampAng0_, stickRampAng1_, t);
                const float mag = stickRampMag0_ + (stickRampMag1_ - stickRampMag0_) * t;
                float sx = 0.0f, sy = 0.0f;
                StickPolarToCartesian(ang, mag, sx, sy);
                ApplyStickToFrame(patch[i], isRight, sx, sy);
            }
            ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, /*recomputeEdges=*/true);
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Shortest-arc interpolate Angle0->Angle1 & Mag0->Mag1 across [%d..%d]", selStart_, selEnd_);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Pick Sel##sr")) {
            if (selStart_ >= 0 && selEnd_ < total) {
                const bool  isRight = (stickRampWhich_ != 0);
                const auto& p0 = frames_[static_cast<std::size_t>(selStart_)].pad[0];
                const auto& p1 = frames_[static_cast<std::size_t>(selEnd_)].pad[0];
                stickRampAng0_ = 0.0f; stickRampMag0_ = 0.0f;
                stickRampAng1_ = 0.0f; stickRampMag1_ = 0.0f;
                StickCartesianToPolar(isRight ? p0.rx : p0.lx, isRight ? p0.ry : p0.ly, stickRampAng0_, stickRampMag0_);
                StickCartesianToPolar(isRight ? p1.rx : p1.lx, isRight ? p1.ry : p1.ly, stickRampAng1_, stickRampMag1_);
            }
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Seed Start/End from F%d and F%d", selStart_, selEnd_);
        }
        ImGui::Spacing();

        // Camera Ramp (degrees; shortest-arc yaw wrap across +/-180 deg; CAM(N-1) -> Act(N) 1-frame lead)
        ImGui::SetNextItemWidth(78.0f); ImGui::DragFloat("Pitch0", &editCamPitch0_, 0.25f, -80.0f, 80.0f, "%.2f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(84.0f); ImGui::DragFloat("Yaw0",   &editCamYaw0_,   0.50f, -180.0f, 180.0f, "%.2f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(78.0f); ImGui::DragFloat("Pitch1", &editCamPitch1_, 0.25f, -80.0f, 80.0f, "%.2f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(84.0f); ImGui::DragFloat("Yaw1",   &editCamYaw1_,   0.50f, -180.0f, 180.0f, "%.2f");
        ImGui::SameLine();
        if (ImGui::SmallButton("Ramp CAM")) {
            std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
            const std::size_t n = patch.size();
            for (std::size_t i = 0U; i < n; ++i) {
                const float t = (n > 1U) ? (static_cast<float>(i) / static_cast<float>(n - 1U)) : 1.0f;
                patch[i].hasCamOverride = 1U;
                patch[i].flags         |= tas::kTasFrameFlagHasCam;
                patch[i].camPitch       = editCamPitch0_ + (editCamPitch1_ - editCamPitch0_) * t;
                patch[i].camYaw         = tas::LerpAngleDegShortest(editCamYaw0_, editCamYaw1_, t);
            }
            ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, /*recomputeEdges=*/false);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear CAM")) {
            std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
            for (auto& fr : patch) {
                fr.hasCamOverride = 0U;
                fr.flags         &= static_cast<std::uint8_t>(~tas::kTasFrameFlagHasCam);
            }
            ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, /*recomputeEdges=*/false);
        }
        ImGui::SameLine();
        if (ipc_.IsConnected() && hasShm_ && shm_.telemetry.hasCamera && ImGui::SmallButton("Pick Live CAM")) {
            editCamPitch0_ = editCamPitch1_ = shm_.telemetry.camPitch;
            editCamYaw0_   = editCamYaw1_   = shm_.telemetry.camYaw;
        }

        // One-Click Auto-Aim Fatalis Head (CAM(N-1) -> Act(N))
        float headAimP = 0.0f, headAimY = 0.0f;
        const bool hasHeadAim = ipc_.IsConnected() && hasShm_ &&
            ((shm_.flags & tas::kShmFlagHasTelemetry) != 0U) &&
            tas::ComputeFatalisHeadAimAnglesDeg(shm_.telemetry, headAimYawOffDeg_, headAimYawOnly_, headAimP, headAimY);
        ImGui::SetNextItemWidth(76.0f);
        ImGui::DragFloat("YawOff", &headAimYawOffDeg_, 0.25f, -45.0f, 45.0f, "%+.1f");
        ImGui::SameLine();
        ImGui::Checkbox("Yaw Only##ha", &headAimYawOnly_);
        ImGui::SameLine();
        ImGui::BeginDisabled(!hasHeadAim);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.54f, 0.62f, 1.0f));
        const std::uint32_t leadFrame = (hasShm_ && shm_.curFrame > 0U) ? (shm_.curFrame - 1U) : 0U;
        char aimLeadLbl[48]{};
        std::snprintf(aimLeadLbl, sizeof(aimLeadLbl), "Aim Head -> F%u (N-1)", leadFrame);
        if (ImGui::SmallButton(aimLeadLbl)) {
            editCamPitch0_ = editCamPitch1_ = headAimP;
            editCamYaw0_   = editCamYaw1_   = headAimY;
            if (leadFrame < frames_.size()) {
                tas::TasFrame edited    = frames_[leadFrame];
                edited.hasCamOverride   = 1U;
                edited.flags           |= tas::kTasFrameFlagHasCam;
                edited.camPitch         = headAimP;
                edited.camYaw           = headAimY;
                std::vector<tas::TasFrame> single{ edited };
                if (ApplyFrameEdit(leadFrame, single, true, /*recomputeEdges=*/false)) {
                    char msg[128]{};
                    std::snprintf(msg, sizeof(msg), "Aimed F%u (CAM N-1) -> Fatalis Head (p=%.2f, y=%.2f deg)",
                                  leadFrame, static_cast<double>(headAimP), static_cast<double>(headAimY));
                    SetStatusBanner(msg, false);
                }
            } else {
                SetStatusBanner("Lead frame F(cur-1) is beyond tape end; use Aim Head -> Latch or Sel.", true);
            }
        }
        ImGui::PopStyleColor();
        ImGui::SameLine();
        if (ImGui::SmallButton("Aim Head -> Sel")) {
            editCamPitch0_ = editCamPitch1_ = headAimP;
            editCamYaw0_   = editCamYaw1_   = headAimY;
            std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
            for (auto& fr : patch) {
                fr.hasCamOverride = 1U;
                fr.flags         |= tas::kTasFrameFlagHasCam;
                fr.camPitch       = headAimP;
                fr.camYaw         = headAimY;
            }
            if (ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, /*recomputeEdges=*/false)) {
                char msg[128]{};
                std::snprintf(msg, sizeof(msg), "Aimed F%d..F%d -> Fatalis Head (p=%.2f, y=%.2f deg)",
                              selStart_, selEnd_, static_cast<double>(headAimP), static_cast<double>(headAimY));
                SetStatusBanner(msg, false);
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Aim Head -> Latch")) {
            uiLatch_.hasCam   = 1U;
            uiLatch_.camPitch = headAimP;
            uiLatch_.camYaw   = headAimY;
            uiLatch_.armed    = 1U;
            std::string m;
            const bool ok = ipc_.SetLatch(uiLatch_, &m);
            char msg[128]{};
            std::snprintf(msg, sizeof(msg), "Latched CAM -> Fatalis Head (p=%.2f, y=%.2f deg)",
                          static_cast<double>(headAimP), static_cast<double>(headAimY));
            SetStatusBanner(ok ? std::string(msg) : ipc_.LastError(), !ok);
        }
        ImGui::EndDisabled();
        if (hasHeadAim) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.45f, 0.88f, 1.0f, 1.0f), "(p=%+.2f, y=%+.2f deg)",
                               static_cast<double>(headAimP), static_cast<double>(headAimY));
        }
        ImGui::TextDisabled("Note: uMhCamera updates AFTER player input — write CAM on F(N-1) to aim an attack on F(N) (angles in degrees).");
        ImGui::EndDisabled();
    }

    ImGui::Separator();

    // ---- Virtualized Piano-Roll Table (16 Columns, ImGuiListClipper) ----
    const ImGuiTableFlags tblFlags =
        ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
        ImGuiTableFlags_BordersOuter | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_Resizable;

    const bool stickPopupOpen = ImGui::IsPopupOpen("##PianoStickEditorPopup");

    constexpr int kColTotal = 1 + kPianoPadColCount + 5;
    if (ImGui::BeginTable("##PianoRollTable16", kColTotal, tblFlags, ImVec2(0.0f, 0.0f))) {
        ImGui::TableSetupScrollFreeze(1, 1);
        ImGui::TableSetupColumn("Frame",   ImGuiTableColumnFlags_WidthFixed, 76.0f);
        for (const auto& col : kPianoPadCols) {
            ImGui::TableSetupColumn(col.label, ImGuiTableColumnFlags_WidthFixed, 28.0f);
        }
        ImGui::TableSetupColumn("L-Stick", ImGuiTableColumnFlags_WidthFixed, 96.0f);
        ImGui::TableSetupColumn("R-Stick", ImGuiTableColumnFlags_WidthFixed, 96.0f);
        ImGui::TableSetupColumn("CAM (p,y)", ImGuiTableColumnFlags_WidthFixed, 128.0f);
        ImGui::TableSetupColumn("Hotbar",  ImGuiTableColumnFlags_WidthFixed, 70.0f);
        ImGui::TableSetupColumn("Extra/KBM", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();

        const bool hasLive = ipc_.IsConnected() && hasShm_;
        const std::uint32_t playhead = hasLive ? shm_.curFrame : 0xFFFFFFFFU;
        const bool hasDiv = hasLive && ((shm_.flags & tas::kShmFlagHasDivergence) != 0U);
        const std::uint32_t divFrame = hasDiv ? shm_.firstDivergence.frame : 0xFFFFFFFFU;

        // Auto-scroll to requested frame or live playhead
        const float rowH = ImGui::GetTextLineHeightWithSpacing() + 4.0f;
        if (scrollToFrameReq_ && total > 0) {
            const float targetY = static_cast<float>(std::min<std::uint32_t>(scrollTargetFrame_, static_cast<std::uint32_t>(total - 1))) * rowH;
            ImGui::SetScrollY(std::max(0.0f, targetY - ImGui::GetWindowHeight() * 0.35f));
            scrollToFrameReq_ = false;
        } else if (followPlayhead_ && hasLive && total > 0 && (shm_.mode == 1U || shm_.mode == 2U)) {
            const float curY = static_cast<float>(std::min<std::uint32_t>(playhead, static_cast<std::uint32_t>(total - 1))) * rowH;
            const float viewTop = ImGui::GetScrollY();
            const float viewH   = ImGui::GetWindowHeight();
            if (curY < viewTop || curY > viewTop + viewH - rowH * 3.0f) {
                ImGui::SetScrollY(std::max(0.0f, curY - viewH * 0.5f));
            }
        }

        ImGuiListClipper clipper;
        clipper.Begin(total, rowH);
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                const std::uint32_t idx = static_cast<std::uint32_t>(row);
                const tas::TasFrame& fr = frames_[idx];

                ImGui::TableNextRow(ImGuiTableRowFlags_None, rowH);
                ImGui::PushID(row);

                // Row highlight priority: Desync > Playhead > Selection > Marker
                const bool isPlayhead = (idx == playhead);
                const bool isDesync   = (idx == divFrame);
                const bool isSelected = (row >= selStart_ && row <= selEnd_);
                const char* markerLbl = nullptr;
                for (const auto& mk : markers_) {
                    if (mk.frame == idx) {
                        markerLbl = mk.name.c_str();
                        break;
                    }
                }

                if (isDesync) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(150, 35, 35, 160));
                } else if (isPlayhead) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(30, 125, 165, 145));
                } else if (isSelected) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(70, 95, 130, 110));
                } else if (markerLbl) {
                    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(120, 95, 25, 90));
                }

                // Col 0: Frame # + click to select (Shift-click extends range)
                ImGui::TableSetColumnIndex(0);
                char flbl[48]{};
                if (markerLbl) {
                    std::snprintf(flbl, sizeof(flbl), "%sF%u*", isPlayhead ? ">" : "", idx);
                } else {
                    std::snprintf(flbl, sizeof(flbl), "%sF%u", isPlayhead ? ">" : "", idx);
                }
                if (ImGui::Selectable(flbl, isSelected, ImGuiSelectableFlags_AllowOverlap, ImVec2(68.0f, 0.0f))) {
                    if (ImGui::GetIO().KeyShift) {
                        if (row < selStart_) selStart_ = row;
                        else                 selEnd_   = row;
                    } else {
                        selStart_ = row;
                        selEnd_   = row;
                    }
                    markerFrameInput_ = row;
                }
                if (markerLbl && ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Marker: %s @ F%u", markerLbl, idx);
                }

                // Cols 1..10: Clickable gamepad buttons (Y B A X LB RB LT RT L3 R3)
                const std::uint32_t padUnion = fr.pad[0].on | fr.pad[1].on;
                for (int b = 0; b < kPianoPadColCount; ++b) {
                    ImGui::TableSetColumnIndex(1 + b);
                    const auto& col = kPianoPadCols[b];
                    bool pressed = ((padUnion & col.padBit) != 0U);
                    ImGui::PushID(b);
                    if (pressed) {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.24f, 0.68f, 0.42f, 1.0f));
                    } else {
                        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.20f, 0.24f, 0.70f));
                    }
                    if (ImGui::SmallButton(pressed ? col.label : ".")) {
                        tas::TasFrame edited = fr;
                        ApplyPadBitChangeToFrame(edited, col.padBit, col.cmdBit, !pressed);
                        std::vector<tas::TasFrame> single{ edited };
                        ApplyFrameEdit(idx, single, true);
                    }
                    ImGui::PopStyleColor();
                    ImGui::PopID();
                }

                // Col 11 & 12: Clickable L-Stick & R-Stick cells (open inline 2D Stick Editor popup)
                auto drawPianoStickCell = [&](int colIdx, bool isRight, float sx, float sy) {
                    ImGui::TableSetColumnIndex(colIdx);
                    const float mag     = ComputeStickMag(sx, sy);
                    const bool  nonZero = (mag > 1e-4f);
                    const bool  isTarget = (stickPopupOpen && stickPopupFrame_ == row && stickPopupIsRight_ == isRight);
                    char cellLbl[40]{};
                    if (nonZero) {
                        std::snprintf(cellLbl, sizeof(cellLbl), "%+.2f,%+.2f##%s",
                                      static_cast<double>(sx), static_cast<double>(sy),
                                      isRight ? "rs" : "ls");
                    } else {
                        std::snprintf(cellLbl, sizeof(cellLbl), "-##%s", isRight ? "rs" : "ls");
                    }
                    const ImVec4 txtCol = nonZero
                        ? (isRight ? ImVec4(1.0f, 0.82f, 0.48f, 1.0f) : ImVec4(0.55f, 0.88f, 1.0f, 1.0f))
                        : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
                    ImGui::PushStyleColor(ImGuiCol_Text, txtCol);
                    const bool clicked = ImGui::Selectable(cellLbl, isTarget, ImGuiSelectableFlags_None, ImVec2(0.0f, 0.0f));
                    ImGui::PopStyleColor();
                    if (ImGui::IsItemHovered()) {
                        float angDeg = 0.0f, magVal = 0.0f;
                        StickCartesianToPolar(sx, sy, angDeg, magVal);
                        if (nonZero) {
                            ImGui::SetTooltip("%s F%u: Angle %+.1f deg | Mag %.2f (X=%+.2f, Y=%+.2f)\nClick to edit orientation",
                                              isRight ? "R-Stick" : "L-Stick", idx,
                                              static_cast<double>(angDeg), static_cast<double>(magVal),
                                              static_cast<double>(sx), static_cast<double>(sy));
                        } else {
                            ImGui::SetTooltip("%s F%u: Neutral (0, 0)\nClick to edit orientation",
                                              isRight ? "R-Stick" : "L-Stick", idx);
                        }
                    }
                    if (clicked) {
                        stickPopupFrame_    = row;
                        stickPopupIsRight_  = isRight;
                        stickPopupX_        = sx;
                        stickPopupY_        = sy;
                        stickPopupAngleDeg_ = 0.0f;
                        stickPopupMag_      = 0.0f;
                        StickCartesianToPolar(stickPopupX_, stickPopupY_, stickPopupAngleDeg_, stickPopupMag_);
                        openStickPopupReq_  = true;
                    }
                };
                drawPianoStickCell(1 + kPianoPadColCount, false, fr.pad[0].lx, fr.pad[0].ly);
                drawPianoStickCell(2 + kPianoPadColCount, true,  fr.pad[0].rx, fr.pad[0].ry);

                // Col 13: CAM (degrees)
                ImGui::TableSetColumnIndex(3 + kPianoPadColCount);
                if (fr.hasCamOverride) {
                    ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.0f, 1.0f), "%.2f,%.2f",
                                       static_cast<double>(fr.camPitch), static_cast<double>(fr.camYaw));
                } else {
                    ImGui::TextDisabled("-");
                }

                // Col 14: Hotbar
                ImGui::TableSetColumnIndex(4 + kPianoPadColCount);
                char hbBuf[48]{};
                FormatHotbarSummary(fr.kbmHotbarOn, hbBuf, sizeof(hbBuf));
                if (hbBuf[0] == '-') ImGui::TextDisabled("-");
                else                 ImGui::TextColored(ImVec4(0.95f, 0.80f, 0.35f, 1.0f), "%s", hbBuf);

                // Col 15: Extra Pad (D-Pad/Start/Back) + KBM/Mouse/Marker summary
                ImGui::TableSetColumnIndex(5 + kPianoPadColCount);
                std::string extraTxt;
                if ((padUnion & tas::kPadBitDU)    != 0U) extraTxt += "DU ";
                if ((padUnion & tas::kPadBitDR)    != 0U) extraTxt += "DR ";
                if ((padUnion & tas::kPadBitDD)    != 0U) extraTxt += "DD ";
                if ((padUnion & tas::kPadBitDL)    != 0U) extraTxt += "DL ";
                if ((padUnion & tas::kPadBitStart) != 0U) extraTxt += "ST ";
                if ((padUnion & tas::kPadBitBack)  != 0U) extraTxt += "BK ";
                const bool hasKbFull = tas::TasKbmStatePlAny(fr.kbm) || tas::TasKbmStateUiAny(fr.kbm);
                const bool hasMs     = tas::TasMouseStatePlAny(fr.mouse) || tas::TasMouseStateUiAny(fr.mouse);
                if (hasKbFull) extraTxt += "KB ";
                if (hasMs)     extraTxt += "MS ";
                if (fr.activeDevice) extraTxt += "(KBM)";
                if (markerLbl) {
                    ImGui::TextColored(ImVec4(0.98f, 0.82f, 0.25f, 1.0f), "[%s]%s%s",
                                       markerLbl, extraTxt.empty() ? "" : " ", extraTxt.c_str());
                } else if (!extraTxt.empty()) {
                    ImGui::Text("%s", extraTxt.c_str());
                } else {
                    ImGui::TextDisabled("-");
                }

                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }

    // Inline Piano-Roll Stick Orientation Editor Popup (outside table/clipper scope)
    if (openStickPopupReq_) {
        ImGui::OpenPopup("##PianoStickEditorPopup");
        openStickPopupReq_ = false;
    }
    if (ImGui::BeginPopup("##PianoStickEditorPopup")) {
        if (stickPopupFrame_ < 0 || stickPopupFrame_ >= total) {
            ImGui::CloseCurrentPopup();
        } else {
            const ImVec4 hdrCol = stickPopupIsRight_
                ? ImVec4(1.0f, 0.78f, 0.42f, 1.0f)
                : ImVec4(0.45f, 0.85f, 1.0f, 1.0f);
            const ImU32 accentCol = stickPopupIsRight_
                ? IM_COL32(255, 185, 75, 255)
                : IM_COL32(75, 210, 255, 255);
            ImGui::TextColored(hdrCol, "%s Orientation — F%d",
                               stickPopupIsRight_ ? "R-Stick" : "L-Stick", stickPopupFrame_);
            ImGui::Separator();

            DrawStickPadWidget("##PopupStickPad",
                               stickPopupX_, stickPopupY_,
                               stickPopupAngleDeg_, stickPopupMag_,
                               108.0f * uiScale, uiScale, accentCol);

            ImGui::Separator();
            char applySingleLbl[32]{};
            std::snprintf(applySingleLbl, sizeof(applySingleLbl), "Apply F%d##sp1", stickPopupFrame_);
            if (ImGui::Button(applySingleLbl)) {
                tas::TasFrame edited = frames_[static_cast<std::size_t>(stickPopupFrame_)];
                ApplyStickToFrame(edited, stickPopupIsRight_, stickPopupX_, stickPopupY_);
                std::vector<tas::TasFrame> single{ edited };
                ApplyFrameEdit(static_cast<std::uint32_t>(stickPopupFrame_), single, true, true);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            char applyRangeLbl[48]{};
            std::snprintf(applyRangeLbl, sizeof(applyRangeLbl), "Apply Range [%d..%d]##spr", selStart_, selEnd_);
            if (ImGui::Button(applyRangeLbl)) {
                std::vector<tas::TasFrame> patch(frames_.begin() + selStart_, frames_.begin() + selEnd_ + 1);
                for (auto& fr : patch) {
                    ApplyStickToFrame(fr, stickPopupIsRight_, stickPopupX_, stickPopupY_);
                }
                ApplyFrameEdit(static_cast<std::uint32_t>(selStart_), patch, true, true);
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Neutral##spn")) {
                stickPopupX_        = 0.0f;
                stickPopupY_        = 0.0f;
                stickPopupAngleDeg_ = 0.0f;
                stickPopupMag_      = 0.0f;
            }
            ImGui::SameLine();
            if (ImGui::Button("Close##spc")) {
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }

    ImGui::End();
}

void TasStudioApp::RenderStepAndLatchPanel() {
    if (!ImGui::Begin("Condition Step & Input Latch")) {
        ImGui::End();
        return;
    }

    const float uiScale = std::max(0.75f, ImGui::GetFontSize() / 16.0f);
    const bool  conn    = ipc_.IsConnected();

    // Auto-wrapping button flow helper: never clips past right edge at any panel width or DPI!
    const float padX   = ImGui::GetStyle().FramePadding.x * 2.0f;
    const float itemSp = ImGui::GetStyle().ItemSpacing.x;

    // ---- Section 1: Condition-Gated Stepping (Granular Cancel/Buf + Combat/Fatalis) ----
    if (ImGui::CollapsingHeader("Condition-Gated Stepping (0-Overshoot)", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::BeginDisabled(!conn);

        // Parameter inputs (DPI-scaled and auto-wrapped cleanly)
        const float winRight = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        auto wrapIfNeeded = [&](float nextWidth) {
            const float nextX = ImGui::GetItemRectMax().x + itemSp + nextWidth;
            if (nextX <= winRight) {
                ImGui::SameLine();
            }
        };

        ImGui::SetNextItemWidth(62.0f * uiScale);
        ImGui::InputInt("MaxF##CondMax", &condMaxFrames_, 0, 0);
        condMaxFrames_ = std::clamp(condMaxFrames_, 1, 36000);
        wrapIfNeeded(96.0f * uiScale);
        ImGui::SetNextItemWidth(46.0f * uiScale);
        ImGui::InputInt("OC-F##CondOc", &condOverchargeF_, 0, 0);
        condOverchargeF_ = std::clamp(condOverchargeF_, 0, 120);
        wrapIfNeeded(104.0f * uiScale);
        ImGui::SetNextItemWidth(56.0f * uiScale);
        ImGui::InputInt("ActID##CondAct", &condActIdInput_, 0, 0);
        if (condActIdInput_ < 0) condActIdInput_ = 0;

        auto fireCond = [&](tas::TasCondStepKind kind, std::uint32_t param) {
            tas::TasCondStepSpec spec{};
            spec.kind      = kind;
            spec.param     = param;
            spec.maxFrames = static_cast<std::uint32_t>(condMaxFrames_);
            std::string msg;
            const bool ok = ipc_.StepUntil(spec, &msg);
            SetStatusBanner(ok ? ("StepUntil armed: " + tas::FormatCondStepSpec(spec)) : ipc_.LastError(), !ok);
        };

        auto renderButtonRow = [&](const char* groupLabel, bool& firstInGroup, const char* label,
                                   const char* tip, tas::TasCondStepKind kind, std::uint32_t param,
                                   const ImVec4* optColor = nullptr) {
            (void)groupLabel;
            const float btnW = ImGui::CalcTextSize(label, nullptr, true).x + padX;
            if (!firstInGroup) {
                const float nextX = ImGui::GetItemRectMax().x + itemSp + btnW;
                if (nextX <= winRight) {
                    ImGui::SameLine();
                }
            }
            firstInGroup = false;
            if (optColor) ImGui::PushStyleColor(ImGuiCol_Button, *optColor);
            const bool clicked = ImGui::SmallButton(label);
            if (optColor) ImGui::PopStyleColor();
            if (tip && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", tip);
            }
            if (clicked) fireCond(kind, param);
        };

        // Group A: Greatsword Charge
        ImGui::TextDisabled("GS Charge:");
        {
            bool first = true;
            const ImVec4 chgCol(0.24f, 0.45f, 0.72f, 1.0f);
            renderButtonRow("chg", first, "Chg Lv1", "Step until GS charge reaches Level 1",
                            tas::TasCondStepKind::GsChargeLevel, 1U, &chgCol);
            renderButtonRow("chg", first, "Chg Lv2", "Step until GS charge reaches Level 2",
                            tas::TasCondStepKind::GsChargeLevel, 2U, &chgCol);
            renderButtonRow("chg", first, "Chg Lv3", "Step until GS charge reaches Level 3",
                            tas::TasCondStepKind::GsChargeLevel, 3U, &chgCol);
            char ocLbl[32]{};
            std::snprintf(ocLbl, sizeof(ocLbl), "OC <=%dF", condOverchargeF_);
            renderButtonRow("chg", first, ocLbl, "Step until remaining frames before Overcharge <= OC-F (at active FPS)",
                            tas::TasCondStepKind::GsOverchargeMargin, static_cast<std::uint32_t>(condOverchargeF_), &chgCol);
        }

        // Group B: Granular Cancel / Derive Windows (`PlMotionInput` Exec vs Pre-Input Buffer)
        ImGui::TextDisabled("Cancel (Exec) & Pre-Input Buffer:");
        {
            bool first = true;
            const ImVec4 execCol(0.18f, 0.52f, 0.34f, 1.0f);
            const ImVec4 bufCol(0.16f, 0.46f, 0.58f, 1.0f);
            renderButtonRow("can", first, "Next Chg (Y)",
                            "Primary attack / Next Charge EXEC window opens (CS->SCS, SCS->TCS via Y/LMB)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::ChargeY), &execCol);
            renderButtonRow("can", first, "Chg Buf (Y)",
                            "Earliest frame to press & hold Y/LMB to pre-input buffer Next Charge!",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::ChargeYBuf), &bufCol);
            renderButtonRow("can", first, "Tackle (B)",
                            "Secondary attack / Tackle / Wide Slash EXEC window opens (B/RMB)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::TackleB), &execCol);
            renderButtonRow("can", first, "B Buf",
                            "Pre-input buffer window opens for Tackle / Wide Slash (B/RMB)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::TackleBBuf), &bufCol);
            renderButtonRow("can", first, "Roll (A)",
                            "Dodge / Roll cancel EXEC window opens (A/Space)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::RollA), &execCol);
            renderButtonRow("can", first, "Roll Buf",
                            "Pre-input buffer window opens for Dodge / Roll (A/Space)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::RollABuf), &bufCol);
            renderButtonRow("can", first, "Slinger (LT)",
                            "Slinger Burst / Aim Combo cancel EXEC window opens (LT/L2)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::Slinger), &execCol);
            renderButtonRow("can", first, "Guard (RT)",
                            "Guard cancel EXEC window opens (RT/R2)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::GuardRT), &execCol);
            renderButtonRow("can", first, "Sheathe (RB)",
                            "Sheathe / Dash / Item cancel EXEC window opens (RB/X)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::SheatheRB), &execCol);
            renderButtonRow("can", first, "Y+B",
                            "Rising Slash / Kick (Y+B) EXEC window opens",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::YB), &execCol);
            renderButtonRow("can", first, "Move",
                            "Walk / Move recovery window opens (L-Stick)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::Move), &execCol);
            renderButtonRow("can", first, "Any Cancel",
                            "Any combat cancel EXEC window opens (excludes Charge Aim/Hold noise)",
                            tas::TasCondStepKind::CancelWindowOpen, static_cast<std::uint32_t>(tas::TasCancelStepFilter::AnyExec));
        }

        // Group C: Combat, Hitstop & Universal Monster Parts
        ImGui::TextDisabled("Combat & Monster:");
        {
            const int livePartMax = (hasShm_ && shm_.telemetry.emPartFlinchCount > 0U &&
                                     shm_.telemetry.emPartFlinchCount <= tas::kTasMaxMonsterParts)
                ? static_cast<int>(shm_.telemetry.emPartFlinchCount)
                : static_cast<int>(tas::kTasMaxMonsterParts);
            if (condPartIdx_ < 0 || condPartIdx_ > livePartMax) condPartIdx_ = 0;
            const bool isFat = hasShm_ && (shm_.telemetry.hasFatalis != 0U);
            char partPreview[32]{};
            if (condPartIdx_ == 0) {
                std::snprintf(partPreview, sizeof(partPreview), "Any Part");
            } else if (isFat && condPartIdx_ == 1) {
                std::snprintf(partPreview, sizeof(partPreview), "Part 1 (Head)");
            } else {
                std::snprintf(partPreview, sizeof(partPreview), "Part %d", condPartIdx_);
            }
            wrapIfNeeded(112.0f * uiScale);
            ImGui::SetNextItemWidth(108.0f * uiScale);
            if (ImGui::BeginCombo("##CondPart", partPreview)) {
                if (ImGui::Selectable("Any Part", condPartIdx_ == 0)) condPartIdx_ = 0;
                for (int p = 1; p <= livePartMax; ++p) {
                    char opt[40]{};
                    if (isFat && p == 1) {
                        std::snprintf(opt, sizeof(opt), "Part 1 (Head)");
                    } else {
                        std::snprintf(opt, sizeof(opt), "Part %d", p);
                    }
                    if (ImGui::Selectable(opt, condPartIdx_ == p)) condPartIdx_ = p;
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("Target monster part for Part Flinch & Part Break (universal across all large monsters)");
            }

            const std::uint32_t partParam = (condPartIdx_ == 0)
                ? tas::kCondPartAny : static_cast<std::uint32_t>(condPartIdx_ - 1);

            bool first = true;
            const ImVec4 hsCol(0.66f, 0.34f, 0.22f, 1.0f);
            const ImVec4 emCol(0.50f, 0.28f, 0.62f, 1.0f);
            renderButtonRow("cbt", first, "Hitstop In",
                            "First frame entering true hitstop freeze/slowdown (state 0/1)",
                            tas::TasCondStepKind::HitstopEnter, 0U, &hsCol);
            renderButtonRow("cbt", first, "Hitstop Out",
                            "First active 1.00x frame exiting hitstop freeze (does not wait for Post cooldown!)",
                            tas::TasCondStepKind::HitstopExit, 0U, &hsCol);
            renderButtonRow("cbt", first, "Pl Idle",
                            "Player returns to idle (Act 1:0)",
                            tas::TasCondStepKind::PlayerIdle, 0U);
            renderButtonRow("cbt", first, "Pl Act",
                            "Player action changes (ActID=0) or matches ActID",
                            tas::TasCondStepKind::PlayerActionChange, static_cast<std::uint32_t>(condActIdInput_));
            renderButtonRow("cbt", first, "Em Act",
                            "Target monster action changes (ActID=0) or matches ActID",
                            tas::TasCondStepKind::EmActionChange, static_cast<std::uint32_t>(condActIdInput_), &emCol);
            renderButtonRow("cbt", first, "Part Flinch",
                            "Actual monster part flinch triggers (Any or selected Part 1..N; ignores unflinchable 0-HP clamp)",
                            tas::TasCondStepKind::EmHeadFlinch, partParam, &emCol);
            renderButtonRow("cbt", first, "Part Break",
                            "Monster part break triggers (Any or selected Part 1..N via DamageBreakParts)",
                            tas::TasCondStepKind::EmHeadBreak, partParam, &emCol);
            renderButtonRow("cbt", first, "Phase",
                            "Fatalis phase changes (P1->P2->P3)",
                            tas::TasCondStepKind::EmPhaseChange, 0U, &emCol);
        }

        const bool active = hasShm_ && ((shm_.flags & tas::kShmFlagCondStepActive) != 0U);
        if (active) {
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.80f, 0.22f, 0.22f, 1.0f));
            if (ImGui::SmallButton("Cancel Active StepUntil")) {
                std::string msg;
                const bool ok = ipc_.CancelStepUntil(&msg);
                SetStatusBanner(ok ? msg : ipc_.LastError(), !ok);
            }
            ImGui::PopStyleColor();
            ImGui::SameLine();
            tas::TasCondStepSpec curSpec{};
            curSpec.kind      = static_cast<tas::TasCondStepKind>(shm_.condStepKind);
            curSpec.param     = shm_.condStepParam;
            curSpec.maxFrames = shm_.condStepMaxFrames;
            ImGui::TextColored(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), "Running %s (%u/%uF)",
                               tas::FormatCondStepSpec(curSpec).c_str(),
                               shm_.condStepElapsedFrames, shm_.condStepMaxFrames);
        }
        if (hasShm_ && shm_.lastCondStepReason[0] != '\0') {
            const bool timedOut = (shm_.flags & tas::kShmFlagCondStepTimedOut) != 0U;
            ImGui::TextWrapped("%s: %s", timedOut ? "Last (TIMEOUT)" : "Last", shm_.lastCondStepReason);
        }
        ImGui::EndDisabled();
    }

    ImGui::Separator();

    // ---- Section 2: Pause Input Latch ----
    if (ImGui::CollapsingHeader("Pause Input Latch (Hold & 1F Pulse)", ImGuiTreeNodeFlags_DefaultOpen)) {
        if (hasShm_ && shm_.latch.armed) {
            ImGui::TextColored(ImVec4(0.35f, 0.92f, 0.55f, 1.0f),
                               "Remote Latch ARMED (Hold=0x%X Pulse=0x%X Hotbar=0x%03X/0x%03X)",
                               shm_.latch.holdPadButtons, shm_.latch.pulsePadButtons,
                               shm_.latch.holdHotbar, shm_.latch.pulseHotbar);
        } else {
            ImGui::TextDisabled("Remote Latch: inactive");
        }

        if (ImGui::BeginTable("##LatchPadGrid", 4, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingStretchSame)) {
            for (int i = 0; i < 16; ++i) {
                if ((i % 4) == 0) ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(i % 4);
                const auto& def = kLatchPadDefs[i];
                ImGui::PushID(i);
                const bool h = (uiLatch_.holdPadButtons & def.padBit) != 0U;
                const bool p = (uiLatch_.pulsePadButtons & def.padBit) != 0U;
                ImGui::Text("%s", def.label);
                ImGui::SameLine();
                if (h) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.65f, 0.35f, 1.0f));
                if (ImGui::SmallButton("H")) {
                    if (h) uiLatch_.holdPadButtons &= ~def.padBit;
                    else   uiLatch_.holdPadButtons |= def.padBit;
                }
                if (h) ImGui::PopStyleColor();
                ImGui::SameLine();
                if (p) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.82f, 0.52f, 0.16f, 1.0f));
                if (ImGui::SmallButton("P")) {
                    if (p) uiLatch_.pulsePadButtons &= ~def.padBit;
                    else   uiLatch_.pulsePadButtons |= def.padBit;
                }
                if (p) ImGui::PopStyleColor();
                ImGui::PopID();
            }
            ImGui::EndTable();
        }

        // Hotbar 1F Pulse buttons (F1..F4, K1..K8)
        ImGui::Text("Hotbar 1F Pulse:");
        for (int i = 0; i < 4; ++i) {
            ImGui::SameLine();
            const std::uint16_t bit = static_cast<std::uint16_t>(1U << i);
            const bool on = (uiLatch_.pulseHotbar & bit) != 0U;
            char lbl[16]{};
            std::snprintf(lbl, sizeof(lbl), "F%d##lhb", i + 1);
            if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.82f, 0.52f, 0.16f, 1.0f));
            if (ImGui::SmallButton(lbl)) uiLatch_.pulseHotbar ^= bit;
            if (on) ImGui::PopStyleColor();
        }
        for (int i = 0; i < 8; ++i) {
            if (i > 0) ImGui::SameLine();
            const std::uint16_t bit = static_cast<std::uint16_t>(1U << (4 + i));
            const bool on = (uiLatch_.pulseHotbar & bit) != 0U;
            char lbl[16]{};
            std::snprintf(lbl, sizeof(lbl), "K%d##lhb", i + 1);
            if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.82f, 0.52f, 0.16f, 1.0f));
            if (ImGui::SmallButton(lbl)) uiLatch_.pulseHotbar ^= bit;
            if (on) ImGui::PopStyleColor();
        }

        // Analog Stick & Camera Overrides (2D Circular Stick Pad + Polar/Cartesian synced with uiLatch_)
        bool useStick = (uiLatch_.hasStick != 0U);
        if (ImGui::Checkbox("Override Sticks", &useStick)) uiLatch_.hasStick = useStick ? 1U : 0U;
        if (useStick) {
            const float latchPadSz   = 96.0f * uiScale;
            const bool  latchTwoCols = (ImGui::GetContentRegionAvail().x >= 430.0f * uiScale);
            auto drawLatchStick = [&](bool isRight, float& sx, float& sy, float& ang, float& mag) {
                ImGui::TextColored(isRight ? ImVec4(1.0f, 0.78f, 0.42f, 1.0f) : ImVec4(0.45f, 0.85f, 1.0f, 1.0f),
                                   "%s", isRight ? "R-Stick (Latch)" : "L-Stick (Latch)");
                DrawStickPadWidget(isRight ? "##LatchRPad" : "##LatchLPad",
                                   sx, sy, ang, mag, latchPadSz, uiScale,
                                   isRight ? IM_COL32(255, 185, 75, 255) : IM_COL32(75, 210, 255, 255));
            };
            if (latchTwoCols && ImGui::BeginTable("##LatchStickGrid", 2, ImGuiTableFlags_SizingStretchSame)) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                drawLatchStick(false, uiLatch_.lx, uiLatch_.ly, latchLAngleDeg_, latchLMag_);
                ImGui::TableSetColumnIndex(1);
                drawLatchStick(true,  uiLatch_.rx, uiLatch_.ry, latchRAngleDeg_, latchRMag_);
                ImGui::EndTable();
            } else {
                drawLatchStick(false, uiLatch_.lx, uiLatch_.ly, latchLAngleDeg_, latchLMag_);
                ImGui::Spacing();
                drawLatchStick(true,  uiLatch_.rx, uiLatch_.ry, latchRAngleDeg_, latchRMag_);
            }
        }

        bool useCam = (uiLatch_.hasCam != 0U);
        if (ImGui::Checkbox("Override Camera (deg)", &useCam)) uiLatch_.hasCam = useCam ? 1U : 0U;
        if (useCam) {
            ImGui::SetNextItemWidth(82.0f * uiScale); ImGui::DragFloat("Pitch##l", &uiLatch_.camPitch, 0.25f, -80.0f, 80.0f, "%.2f");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(86.0f * uiScale); ImGui::DragFloat("Yaw##l",   &uiLatch_.camYaw,   0.50f, -180.0f, 180.0f, "%.2f");
            if (conn && hasShm_ && shm_.telemetry.hasCamera) {
                ImGui::SameLine();
                if (ImGui::SmallButton("From Live")) {
                    uiLatch_.camPitch = shm_.telemetry.camPitch;
                    uiLatch_.camYaw   = shm_.telemetry.camYaw;
                }
            }
            float lAimP = 0.0f, lAimY = 0.0f;
            if (conn && hasShm_ &&
                tas::ComputeFatalisHeadAimAnglesDeg(shm_.telemetry, headAimYawOffDeg_, headAimYawOnly_, lAimP, lAimY)) {
                ImGui::SameLine();
                if (ImGui::SmallButton("Aim Head##l")) {
                    uiLatch_.camPitch = lAimP;
                    uiLatch_.camYaw   = lAimY;
                }
            }
        }

        ImGui::BeginDisabled(!conn);
        if (ImGui::Button("Apply Latch")) {
            const bool anyInput =
                (uiLatch_.holdPadButtons != 0U) || (uiLatch_.pulsePadButtons != 0U) ||
                (uiLatch_.holdHotbar != 0U) || (uiLatch_.pulseHotbar != 0U) ||
                (uiLatch_.hasStick != 0U) || (uiLatch_.hasCam != 0U) || (uiLatch_.hasCmdOverride != 0U);
            std::string msg;
            if (!anyInput) {
                uiLatch_.armed = 0U;
                const bool ok = ipc_.ClearLatch(&msg);
                SetStatusBanner(ok ? "Latch cleared (no active inputs)" : ipc_.LastError(), !ok);
            } else {
                uiLatch_.armed = 1U;
                uiLatch_.lt    = ((uiLatch_.holdPadButtons | uiLatch_.pulsePadButtons) & tas::kPadBitLT) ? 1.0f : 0.0f;
                uiLatch_.rt    = ((uiLatch_.holdPadButtons | uiLatch_.pulsePadButtons) & tas::kPadBitRT) ? 1.0f : 0.0f;
                const bool ok = ipc_.SetLatch(uiLatch_, &msg);
                SetStatusBanner(ok ? "Latch applied" : ipc_.LastError(), !ok);
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear Latch")) {
            uiLatch_        = tas::TasShmLatchPod{};
            latchLAngleDeg_ = 0.0f;
            latchLMag_      = 0.0f;
            latchRAngleDeg_ = 0.0f;
            latchRMag_      = 0.0f;
            std::string msg;
            const bool ok = ipc_.ClearLatch(&msg);
            SetStatusBanner(ok ? "Latch cleared" : ipc_.LastError(), !ok);
        }
        ImGui::EndDisabled();
    }

    ImGui::End();
}

void TasStudioApp::RefreshSelectedTapeRngHeader(bool force) {
    const std::string name = tapeNameBuf_;
    if (!force && name == cachedTapeRngName_) return;
    cachedTapeRngName_ = name;
    hasCachedTapeRng_  = false;
    cachedTapeRngMeta_ = tas::TasTapeMeta{};
    if (name.empty() || tasDir_.empty()) return;

    const std::string path = ResolveMtasPath(tasDir_, name.c_str());
    if (path.empty()) return;
    tas::TasTapeMeta meta{};
    std::vector<tas::TasTapeMarker> mks;
    if (tas::LoadTapeMtasHeaderOnly(path.c_str(), meta, mks, nullptr)) {
        cachedTapeRngMeta_ = std::move(meta);
        hasCachedTapeRng_  = true;
        if (!cachedTapeRngMeta_.rngThkPreset.empty()) {
            std::snprintf(thkPresetBuf_, sizeof(thkPresetBuf_), "%s", cachedTapeRngMeta_.rngThkPreset.c_str());
        }
        if (!cachedTapeRngMeta_.rngCritMode.empty() && cachedTapeRngMeta_.rngCritMode != "vanilla") {
            if (!cachedTapeRngMeta_.rngCritRate.empty() && cachedTapeRngMeta_.rngCritRate != "auto" &&
                cachedTapeRngMeta_.rngCritMode.find(' ') == std::string::npos) {
                std::snprintf(critCmdBuf_, sizeof(critCmdBuf_), "%s %s",
                              cachedTapeRngMeta_.rngCritMode.c_str(), cachedTapeRngMeta_.rngCritRate.c_str());
            } else {
                std::snprintf(critCmdBuf_, sizeof(critCmdBuf_), "%s", cachedTapeRngMeta_.rngCritMode.c_str());
            }
        }
    }
}

void TasStudioApp::RenderRngMarkersDesyncPanel() {
    if (!ImGui::Begin("RNG, Markers & Desync")) {
        ImGui::End();
        return;
    }

    const bool conn = ipc_.IsConnected();
    RefreshSelectedTapeRngHeader(false);

    if (ImGui::BeginTabBar("##RightBottomTabs")) {
        // ---- Tab 1: RNG (MIRA / THK / Crit / Sweetspot) ----
        if (ImGui::BeginTabItem("RNG & Sweetspot")) {
            if (conn && hasShm_) {
                ImGui::Text("Live RNG   : %s | Seed: 0x%016llX",
                            RngModeLabel(shm_.rngMode),
                            static_cast<unsigned long long>(shm_.masterSeed));
                ImGui::Text("Live THK   : %s (seq=%u)",
                            shm_.thkPreset[0] ? shm_.thkPreset : "(off)",
                            static_cast<unsigned>(shm_.telemetry.thkSeq));
                ImGui::Text("Live Crit  : %s  rate=%s (seq=%u)",
                            shm_.critMode[0] ? shm_.critMode : "vanilla",
                            shm_.critRate[0] ? shm_.critRate : "auto",
                            static_cast<unsigned>(shm_.telemetry.critSeq));
                ImGui::Text("Live Swsp  : %s  (mixed=%llu sweet=%llu norm=%llu cur=%llu)",
                            shm_.sweetspotMode[0] ? shm_.sweetspotMode : "vanilla",
                            static_cast<unsigned long long>(shm_.sweetspotStats.mixedTieBreaks),
                            static_cast<unsigned long long>(shm_.sweetspotStats.sweetWins),
                            static_cast<unsigned long long>(shm_.sweetspotStats.normalWins),
                            static_cast<unsigned long long>(shm_.sweetspotStats.seqCursor));
                if (shm_.tapeBiqSetId > 0) {
                    ImGui::Text("Tape BIQ   : #%d \"%s\" (Eq:%d Item:#%d Food:%d %s)",
                                shm_.tapeBiqSetId,
                                shm_.tapeBiqSetName[0] ? shm_.tapeBiqSetName : "?",
                                shm_.tapeBiqEquip, shm_.tapeBiqItemStore,
                                shm_.tapeBiqFoodId,
                                shm_.tapeBiqFoodName[0] ? shm_.tapeBiqFoodName : "-");
                }
                if (hasCachedTapeRng_) {
                    ImGui::Separator();
                    ImGui::TextColored(ImVec4(0.65f, 0.85f, 1.0f, 1.0f),
                                       "Tape [%s.mtas] (F0=%s):",
                                       cachedTapeRngName_.c_str(),
                                       cachedTapeRngMeta_.f0Anchor.empty() ? "post_load" : cachedTapeRngMeta_.f0Anchor.c_str());
                    ImGui::Text("  THK: %s | Crit: %s (%s) | Swsp: %s",
                                cachedTapeRngMeta_.rngThkPreset.empty() ? "(off)" : cachedTapeRngMeta_.rngThkPreset.c_str(),
                                cachedTapeRngMeta_.rngCritMode.empty() ? "vanilla" : cachedTapeRngMeta_.rngCritMode.c_str(),
                                cachedTapeRngMeta_.rngCritRate.empty() ? "auto" : cachedTapeRngMeta_.rngCritRate.c_str(),
                                cachedTapeRngMeta_.rngSweetspotMode.empty() ? "vanilla" : cachedTapeRngMeta_.rngSweetspotMode.c_str());
                    if (ImGui::SmallButton("Apply Tape [rng] -> Game")) {
                        std::string m;
                        const bool ok = ipc_.ApplyTapeRng(cachedTapeRngName_.c_str(), &m);
                        SetStatusBanner(ok ? ("Applied tape [rng]: " + m) : ipc_.LastError(), !ok);
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("Apply THK preset, Crit, and Sweetspot saved in '%s.mtas' to live game.\n"
                                          "(Rec -r also auto-applies saved [rng] for any live field still at default.)",
                                          cachedTapeRngName_.c_str());
                    }
                }
            } else {
                ImGui::Text("Offline Tape [rng] Metadata:");
                ImGui::BulletText("Seed      : 0x%016llX", static_cast<unsigned long long>(offlineMeta_.rngMasterSeed));
                ImGui::BulletText("THK Preset: %s", offlineMeta_.rngThkPreset.empty() ? "(none)" : offlineMeta_.rngThkPreset.c_str());
                ImGui::BulletText("Crit      : %s (rate=%s)",
                                  offlineMeta_.rngCritMode.empty() ? "vanilla" : offlineMeta_.rngCritMode.c_str(),
                                  offlineMeta_.rngCritRate.c_str());
                ImGui::BulletText("Sweetspot : %s", offlineMeta_.rngSweetspotMode.c_str());
                if (offlineMeta_.biqSetId > 0) {
                    ImGui::BulletText("BetterINQ : #%d \"%s\" (Eq:%d Item:#%d Food:%d %s)",
                                      offlineMeta_.biqSetId, offlineMeta_.biqSetName.c_str(),
                                      offlineMeta_.biqEquip, offlineMeta_.biqItemStore,
                                      offlineMeta_.biqFoodId, offlineMeta_.biqFoodName.c_str());
                } else {
                    ImGui::BulletText("BetterINQ : (none)");
                }
            }

            ImGui::Separator();
            ImGui::Text("Sweetspot Control (刃中运):");
            ImGui::BeginDisabled(!conn);
            if (ImGui::SmallButton("Vanilla")) {
                std::string m;
                const bool ok = ipc_.SetSweetspot("vanilla", &m);
                SetStatusBanner(ok ? m : ipc_.LastError(), !ok);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Always (1.03x)")) {
                std::string m;
                const bool ok = ipc_.SetSweetspot("always", &m);
                SetStatusBanner(ok ? m : ipc_.LastError(), !ok);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Never (1.00x)")) {
                std::string m;
                const bool ok = ipc_.SetSweetspot("never", &m);
                SetStatusBanner(ok ? m : ipc_.LastError(), !ok);
            }

            const float rngUiScale = std::max(0.75f, ImGui::GetFontSize() / 16.0f);
            ImGui::SetNextItemWidth(110.0f * rngUiScale);
            ImGui::InputText("##SwSeq", swspSeqBuf_, sizeof(swspSeqBuf_));
            ImGui::SameLine();
            const char* endOpts[] = { "loop", "hold", "vanilla" };
            ImGui::SetNextItemWidth(76.0f * rngUiScale);
            ImGui::Combo("##SwEnd", &swspSeqEndIdx_, endOpts, 3);
            ImGui::SameLine();
            if (ImGui::SmallButton("Set Seq")) {
                char spec[128]{};
                std::snprintf(spec, sizeof(spec), "seq %s %s", swspSeqBuf_, endOpts[std::clamp(swspSeqEndIdx_, 0, 2)]);
                std::string m;
                const bool ok = ipc_.SetSweetspot(spec, &m);
                SetStatusBanner(ok ? m : ipc_.LastError(), !ok);
            }

            ImGui::SetNextItemWidth(90.0f * rngUiScale);
            ImGui::SliderInt("##SwRate", &swspRatePct_, 0, 100, "%d%%");
            ImGui::SameLine();
            if (ImGui::SmallButton("Set Rate")) {
                char spec[32]{};
                std::snprintf(spec, sizeof(spec), "rate %d", swspRatePct_);
                std::string m;
                const bool ok = ipc_.SetSweetspot(spec, &m);
                SetStatusBanner(ok ? m : ipc_.LastError(), !ok);
            }

            ImGui::Separator();
            ImGui::Text("THK / Crit / Raw MIRA Command:");
            ImGui::SetNextItemWidth(160.0f * rngUiScale);
            ImGui::InputText("##ThkPreset", thkPresetBuf_, sizeof(thkPresetBuf_));
            ImGui::SameLine();
            if (ImGui::SmallButton("Load THK") && thkPresetBuf_[0] != '\0') {
                char cmd[128]{};
                std::snprintf(cmd, sizeof(cmd), "thk preset load %s", thkPresetBuf_);
                std::string m;
                const bool ok = ipc_.ExecMiraCmd(cmd, &m);
                SetStatusBanner(ok ? ("Executed: $rng " + std::string(cmd)) : ipc_.LastError(), !ok);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("THK Off")) {
                std::string m;
                const bool ok = ipc_.ExecMiraCmd("thk preset off", &m);
                SetStatusBanner(ok ? "Executed: $rng thk preset off" : ipc_.LastError(), !ok);
            }

            ImGui::SetNextItemWidth(160.0f * rngUiScale);
            ImGui::InputText("##CritCmd", critCmdBuf_, sizeof(critCmdBuf_));
            ImGui::SameLine();
            if (ImGui::SmallButton("Apply Crit")) {
                char cmd[192]{};
                std::snprintf(cmd, sizeof(cmd), "crit %s", critCmdBuf_);
                std::string m;
                const bool ok = ipc_.ExecMiraCmd(cmd, &m);
                SetStatusBanner(ok ? ("Executed: $rng " + std::string(cmd)) : ipc_.LastError(), !ok);
            }

            ImGui::SetNextItemWidth(-64.0f * rngUiScale);
            ImGui::InputTextWithHint("##MiraRaw", "e.g. tas status / crit always / thk preset off", miraCmdBuf_, sizeof(miraCmdBuf_));
            ImGui::SameLine();
            if (ImGui::SmallButton("Run $rng") && miraCmdBuf_[0] != '\0') {
                std::string m;
                const bool ok = ipc_.ExecMiraCmd(miraCmdBuf_, &m);
                SetStatusBanner(ok ? ("Ran: $rng " + std::string(miraCmdBuf_)) : ipc_.LastError(), !ok);
            }
            ImGui::EndDisabled();
            ImGui::EndTabItem();
        }

        // ---- Tab 2: Markers ----
        if (ImGui::BeginTabItem("Markers")) {
            ImGui::SetNextItemWidth(68.0f);
            ImGui::InputInt("F##MkF", &markerFrameInput_, 0, 0);
            if (markerFrameInput_ < 0) markerFrameInput_ = 0;
            ImGui::SameLine();
            ImGui::SetNextItemWidth(120.0f);
            ImGui::InputText("##MkName", markerNameBuf_, sizeof(markerNameBuf_));
            ImGui::SameLine();
            if (ImGui::SmallButton("Add/Set") && markerNameBuf_[0] != '\0') {
                if (conn) {
                    std::string m;
                    const bool ok = ipc_.SetMarker(static_cast<std::uint32_t>(markerFrameInput_), markerNameBuf_, &m);
                    if (ok) {
                        lastSyncedEditGen_ = ipc_.LastRespEditGen();
                        ipc_.GetMarkers(markers_);
                    }
                    SetStatusBanner(ok ? m : ipc_.LastError(), !ok);
                } else {
                    const std::string clean = SanitizeMarkerNameStudio(markerNameBuf_);
                    if (clean.empty()) {
                        SetStatusBanner("Marker name contains no valid characters", true);
                    } else {
                        bool updated = false;
                        for (auto& mk : markers_) {
                            if (mk.name == clean) {
                                mk.frame = static_cast<std::uint32_t>(markerFrameInput_);
                                updated  = true;
                                break;
                            }
                        }
                        if (!updated) {
                            markers_.push_back(tas::TasTapeMarker{ static_cast<std::uint32_t>(markerFrameInput_), clean });
                        }
                        std::sort(markers_.begin(), markers_.end(),
                                  [](const tas::TasTapeMarker& a, const tas::TasTapeMarker& b) {
                                      if (a.frame != b.frame) return a.frame < b.frame;
                                      return a.name < b.name;
                                  });
                        offlineDirty_ = true;
                    }
                }
            }

            if (ImGui::BeginTable("##MarkersTbl", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
                ImGui::TableSetupColumn("Frame", ImGuiTableColumnFlags_WidthFixed, 68.0f);
                ImGui::TableSetupColumn("Name",  ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Act",   ImGuiTableColumnFlags_WidthFixed, 108.0f);
                ImGui::TableHeadersRow();

                std::string pendingDelete;
                for (std::size_t i = 0U; i < markers_.size(); ++i) {
                    const auto& mk = markers_[i];
                    ImGui::TableNextRow();
                    ImGui::PushID(static_cast<int>(i));
                    ImGui::TableSetColumnIndex(0);
                    ImGui::Text("F%u", mk.frame);
                    ImGui::TableSetColumnIndex(1);
                    if (ImGui::Selectable(mk.name.c_str())) {
                        scrollToFrameReq_  = true;
                        scrollTargetFrame_ = mk.frame;
                        selStart_ = selEnd_ = static_cast<std::int32_t>(mk.frame);
                    }
                    ImGui::TableSetColumnIndex(2);
                    ImGui::BeginDisabled(!conn);
                    if (ImGui::SmallButton("FF")) {
                        std::string m;
                        const bool ok = ipc_.SetFastForward(true, true, mk.frame, mk.name.c_str(), &m);
                        SetStatusBanner(ok ? ("FF -> " + mk.name) : ipc_.LastError(), !ok);
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Del")) {
                        pendingDelete = mk.name;
                    }
                    ImGui::PopID();
                }
                ImGui::EndTable();

                if (!pendingDelete.empty()) {
                    if (conn) {
                        std::string m;
                        const bool ok = ipc_.DeleteMarker(pendingDelete.c_str(), &m);
                        if (ok) {
                            lastSyncedEditGen_ = ipc_.LastRespEditGen();
                            ipc_.GetMarkers(markers_);
                        }
                        SetStatusBanner(ok ? m : ipc_.LastError(), !ok);
                    } else {
                        markers_.erase(
                            std::remove_if(markers_.begin(), markers_.end(),
                                           [&](const tas::TasTapeMarker& x) { return x.name == pendingDelete; }),
                            markers_.end());
                        offlineDirty_ = true;
                    }
                }
            }
            ImGui::EndTabItem();
        }

        // ---- Tab 3: Desync Diagnostics & Live FP Ring ----
        if (ImGui::BeginTabItem("Desync & FP Ring")) {
            const bool hasDiv = conn && hasShm_ && ((shm_.flags & tas::kShmFlagHasDivergence) != 0U);
            const bool canRebase = conn && hasShm_ &&
                shm_.totalFrames > 0U && shm_.recFpCount == shm_.totalFrames &&
                (shm_.mode == 0U || shm_.mode == 3U);

            if (hasDiv) {
                const auto& d = shm_.firstDivergence;
                ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f),
                                   "DESYNC @ F%u [%s] mask=0x%X",
                                   d.frame, DesyncCauseLabel(d.cause), d.diffMask);
                ImGui::SameLine();
                if (ImGui::SmallButton("Jump")) {
                    scrollToFrameReq_  = true;
                    scrollTargetFrame_ = d.frame;
                    selStart_ = selEnd_ = static_cast<std::int32_t>(d.frame);
                }
            } else {
                ImGui::TextColored(ImVec4(0.35f, 0.90f, 0.45f, 1.0f), "0 Desyncs Detected");
            }

            ImGui::SameLine();
            ImGui::BeginDisabled(!canRebase);
            if (canRebase) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.18f, 0.48f, 0.70f, 1.0f));
            if (ImGui::SmallButton("Update Baseline (.fp)")) {
                std::string m;
                const bool ok = ipc_.RebaselineFp(&m);
                if (ok) {
                    branchesDirty_ = true;
                }
                SetStatusBanner(ok ? m : ipc_.LastError(), !ok);
            }
            if (canRebase) ImGui::PopStyleColor();
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                if (canRebase) {
                    ImGui::SetTooltip("Overwrite '%s.fp.bin' with the %u fingerprints captured from this full replay/verify and clear the Desync alert.\n"
                                      "(Previous .fp.bin is automatically backed up to tas\\backups\\ first.)",
                                      shm_.tapeName, shm_.recFpCount);
                } else {
                    ImGui::SetTooltip("Run a full Play -r / FF -r / verify to the end first (captured %u / %u F).",
                                      hasShm_ ? shm_.recFpCount : 0U, hasShm_ ? shm_.totalFrames : 0U);
                }
            }

            if (hasDiv) {
                const auto& d = shm_.firstDivergence;
                if (d.message[0] != '\0') ImGui::TextWrapped("%s", d.message);
                ImGui::Text("Exp: plAct=%u:%u emHp=%.1f emAct=%u thk=%u crit=%u hash=0x%08X",
                            static_cast<unsigned>(d.expected.plActSet), static_cast<unsigned>(d.expected.plActId),
                            static_cast<double>(d.expected.emCurHp), static_cast<unsigned>(d.expected.emActId),
                            static_cast<unsigned>(d.expected.thkSeq), static_cast<unsigned>(d.expected.critSeq),
                            d.expected.stateHash32);
                ImGui::Text("Act: plAct=%u:%u emHp=%.1f emAct=%u thk=%u crit=%u hash=0x%08X",
                            static_cast<unsigned>(d.actual.plActSet), static_cast<unsigned>(d.actual.plActId),
                            static_cast<double>(d.actual.emCurHp), static_cast<unsigned>(d.actual.emActId),
                            static_cast<unsigned>(d.actual.thkSeq), static_cast<unsigned>(d.actual.critSeq),
                            d.actual.stateHash32);
            }

            ImGui::Separator();
            if (conn && hasShm_ && shm_.fpRingWriteCount > 0ULL) {
                const std::uint64_t cnt = std::min<std::uint64_t>(shm_.fpRingWriteCount, 32ULL);
                if (ImGui::BeginTable("##FpRingTbl", 5, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg)) {
                    ImGui::TableSetupColumn("F",      ImGuiTableColumnFlags_WidthFixed, 56.0f);
                    ImGui::TableSetupColumn("PlAct",  ImGuiTableColumnFlags_WidthFixed, 64.0f);
                    ImGui::TableSetupColumn("EmHP",   ImGuiTableColumnFlags_WidthFixed, 68.0f);
                    ImGui::TableSetupColumn("EmAct",  ImGuiTableColumnFlags_WidthFixed, 54.0f);
                    ImGui::TableSetupColumn("Hash32", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableHeadersRow();

                    for (std::uint64_t k = 0ULL; k < cnt; ++k) {
                        const std::uint64_t idx = shm_.fpRingWriteCount - 1ULL - k;
                        const auto& fp = shm_.fpRing[idx % tas::kTasShmFpRingSz];
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0); ImGui::Text("F%u", fp.frame);
                        ImGui::TableSetColumnIndex(1); ImGui::Text("%u:%u", static_cast<unsigned>(fp.plActSet), static_cast<unsigned>(fp.plActId));
                        ImGui::TableSetColumnIndex(2); ImGui::Text("%.0f", static_cast<double>(fp.emCurHp));
                        ImGui::TableSetColumnIndex(3); ImGui::Text("%u", static_cast<unsigned>(fp.emActId));
                        ImGui::TableSetColumnIndex(4); ImGui::Text("0x%08X", fp.stateHash32);
                    }
                    ImGui::EndTable();
                }
            } else {
                ImGui::TextDisabled("Live fingerprint ring empty.");
            }
            ImGui::EndTabItem();
        }

        // ---- Tab 4: Branches & Milestone Comparison ----
        if (ImGui::BeginTabItem("Branches")) {
            if (branchesDirty_) {
                RefreshBranches();
            }

            ImGui::SetNextItemWidth(140.0f);
            ImGui::InputTextWithHint("##ForkName", "branch name", forkNameBuf_, sizeof(forkNameBuf_));
            ImGui::SameLine();
            if (ImGui::SmallButton("Fork / Save")) {
                const std::string clean = SanitizeBranchNameStudio(forkNameBuf_);
                if (clean.empty()) {
                    SetStatusBanner("Invalid branch name (use letters/digits/_/- only)", true);
                } else if (conn) {
                    std::string m;
                    const bool ok = ipc_.SaveTape(clean.c_str(), &m);
                    if (ok) {
                        std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", clean.c_str());
                        RefreshBranches();
                    }
                    SetStatusBanner(ok ? ("Forked branch '" + clean + "'") : ipc_.LastError(), !ok);
                } else {
                    offlineMeta_.parentBranch = tapeNameBuf_;
                    offlineMeta_.branch       = clean;
                    if (SaveOfflineTapeByName(clean.c_str())) {
                        std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", clean.c_str());
                        RefreshBranches();
                    }
                }
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Refresh")) {
                confirmDeleteBranch_.clear();
                RefreshBranches();
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Backups...")) {
                ScanBackups();
                openBackupsModal_ = true;
            }

            // Compact All / Manual / Auto filter bar for Tape & Branch Browser
            {
                std::size_t bManualCnt = 0U;
                std::size_t bAutoCnt   = 0U;
                for (const auto& b : branches_) {
                    if (b.isAuto) ++bAutoCnt;
                    else ++bManualCnt;
                }
                auto drawBrFilter = [&](const char* lbl, int mode) {
                    const bool active = (tapeListFilter_ == mode);
                    if (active) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.22f, 0.48f, 0.74f, 1.0f));
                    if (ImGui::SmallButton(lbl)) {
                        tapeListFilter_ = mode;
                    }
                    if (active) ImGui::PopStyleColor();
                };
                char bAllLbl[32]{}, bManLbl[32]{}, bAutoLbl[32]{};
                std::snprintf(bAllLbl,  sizeof(bAllLbl),  "All (%zu)##BrAll",    branches_.size());
                std::snprintf(bManLbl,  sizeof(bManLbl),  "Manual (%zu)##BrMan", bManualCnt);
                std::snprintf(bAutoLbl, sizeof(bAutoLbl), "Auto (%zu)##BrAuto",  bAutoCnt);
                drawBrFilter(bAllLbl,  0); ImGui::SameLine();
                drawBrFilter(bManLbl,  1); ImGui::SameLine();
                drawBrFilter(bAutoLbl, 2);
                if (bAutoCnt > 0U) {
                    ImGui::SameLine();
                    ImGui::TextDisabled("(Load auto run -> Fork/Save promotes to manual)");
                }
            }

            // Locate active tape summary (if saved on disk) for delta columns
            const BranchSummary* activeSummary = nullptr;
            for (const auto& b : branches_) {
                if (b.name == tapeNameBuf_) {
                    activeSummary = &b;
                    break;
                }
            }
            const std::uint32_t activeFrames = static_cast<std::uint32_t>(frames_.size());

            const float cmpBoxHeight = compareBranchName_.empty() ? 0.0f : 155.0f;
            const float tblHeight    = std::max(80.0f, ImGui::GetContentRegionAvail().y - cmpBoxHeight - 6.0f);
            if (ImGui::BeginTable("##BranchesTbl", 6,
                                  ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg |
                                  ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingFixedFit,
                                  ImVec2(0.0f, tblHeight))) {
                ImGui::TableSetupScrollFreeze(0, 1);
                ImGui::TableSetupColumn("Tape / Branch", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Frames (d)",    ImGuiTableColumnFlags_WidthFixed, 92.0f);
                ImGui::TableSetupColumn("Rerec",         ImGuiTableColumnFlags_WidthFixed, 44.0f);
                ImGui::TableSetupColumn("End EmHP",      ImGuiTableColumnFlags_WidthFixed, 94.0f);
                ImGui::TableSetupColumn("HB",            ImGuiTableColumnFlags_WidthFixed, 30.0f);
                ImGui::TableSetupColumn("Actions",       ImGuiTableColumnFlags_WidthFixed, 118.0f);
                ImGui::TableHeadersRow();

                std::string pendingLoad;
                std::string pendingDelete;
                for (std::size_t i = 0U; i < branches_.size(); ++i) {
                    const auto& b = branches_[i];
                    if (tapeListFilter_ == 1 && b.isAuto) continue;
                    if (tapeListFilter_ == 2 && !b.isAuto) continue;
                    const bool isActive = (b.name == tapeNameBuf_);
                    const bool isCmp    = (b.name == compareBranchName_);

                    ImGui::TableNextRow();
                    ImGui::PushID(static_cast<int>(i));
                    if (isActive) {
                        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(32, 95, 62, 115));
                    } else if (isCmp) {
                        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg1, IM_COL32(42, 78, 128, 115));
                    }

                    // Col 0: Name (with vivid [CLEAR]/[RESET]/[FAIL]/[LEAVE] badge for auto/ runs)
                    ImGui::TableSetColumnIndex(0);
                    if (b.isAuto) {
                        const AutoTapeTag tag = static_cast<AutoTapeTag>(b.autoTag);
                        const std::string stem = StripAutoPrefix(b.name);
                        ImGui::TextColored(AutoTapeTagColor(tag), "%s%s %s",
                                           isActive ? "* " : "", AutoTapeTagLabel(tag), stem.c_str());
                    } else {
                        ImGui::Text("%s%s", isActive ? "* " : "", b.name.c_str());
                    }
                    if (ImGui::IsItemHovered()) {
                        char biqTip[160]{};
                        if (b.biqSetId > 0) {
                            std::snprintf(biqTip, sizeof(biqTip), "#%d \"%s\" (Eq:%d Item:#%d)",
                                          b.biqSetId, b.biqSetName.c_str(), b.biqEquip, b.biqItemStore);
                        } else {
                            std::snprintf(biqTip, sizeof(biqTip), "(none)");
                        }
                        char seedTip[48]{};
                        if (b.hasRngMasterSeed) {
                            std::snprintf(seedTip, sizeof(seedTip), "0x%016llX", static_cast<unsigned long long>(b.rngMasterSeed));
                        } else {
                            std::snprintf(seedTip, sizeof(seedTip), "(none)");
                        }
                        const double bFps = (b.tapeFps >= 30.0f && b.tapeFps <= 240.0f) ? static_cast<double>(b.tapeFps) : 60.0;
                        ImGui::SetTooltip("Tape: %s (%s)\nFrames: %u (%.2fs @ %.0f FPS)\nRerecords: %u | Seed: %s\nLoadout: %s\nTHK: %s | Crit: %s | Swsp: %s\nMarkers: %zu | .fp.bin: %s",
                                          b.name.c_str(), b.isAuto ? "Auto-Recorded" : "Manual",
                                          b.totalFrames, static_cast<double>(b.totalFrames) / bFps, bFps,
                                          b.rerecords, seedTip, biqTip,
                                          b.thkPreset.empty() ? "(none)" : b.thkPreset.c_str(),
                                          b.critMode.c_str(), b.sweetspotMode.c_str(),
                                          b.markers.size(), b.hasFp ? "YES" : "none");
                    }

                    // Col 1: Frames & delta vs active
                    ImGui::TableSetColumnIndex(1);
                    if (isActive || activeFrames == 0U) {
                        ImGui::Text("%u", b.totalFrames);
                    } else {
                        const std::int64_t df = static_cast<std::int64_t>(b.totalFrames) - static_cast<std::int64_t>(activeFrames);
                        ImGui::Text("%u (%+lld)", b.totalFrames, static_cast<long long>(df));
                    }

                    // Col 2: Rerecords
                    ImGui::TableSetColumnIndex(2);
                    ImGui::Text("%u", b.rerecords);

                    // Col 3: Final Fatalis HP & delta vs active
                    ImGui::TableSetColumnIndex(3);
                    if (b.hasFp && b.finalHasEm) {
                        if (!isActive && activeSummary && activeSummary->hasFp && activeSummary->finalHasEm) {
                            const float dHp = b.finalEmHp - activeSummary->finalEmHp;
                            const ImVec4 col = (dHp < -1.0f) ? ImVec4(0.35f, 0.92f, 0.48f, 1.0f)
                                             : (dHp >  1.0f) ? ImVec4(0.95f, 0.45f, 0.35f, 1.0f)
                                                             : ImVec4(0.85f, 0.85f, 0.85f, 1.0f);
                            ImGui::TextColored(col, "%.0f (%+.0f)",
                                               static_cast<double>(b.finalEmHp), static_cast<double>(dHp));
                        } else {
                            ImGui::Text("%.0f", static_cast<double>(b.finalEmHp));
                        }
                    } else {
                        ImGui::TextDisabled("-");
                    }

                    // Col 4: Final Head Breaks
                    ImGui::TableSetColumnIndex(4);
                    if (b.hasFp && b.finalHasEm) {
                        ImGui::Text("%d", b.finalHeadBrks);
                    } else {
                        ImGui::TextDisabled("-");
                    }

                    // Col 5: Load / Cmp / Del
                    ImGui::TableSetColumnIndex(5);
                    if (ImGui::SmallButton("Load")) {
                        pendingLoad = b.name;
                    }
                    ImGui::SameLine();
                    if (isCmp) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.52f, 0.82f, 1.0f));
                    if (ImGui::SmallButton("Cmp")) {
                        compareBranchName_ = isCmp ? std::string() : b.name;
                        if (!compareBranchName_.empty() && branchCmpFrame_ <= 0) {
                            const std::uint32_t endF = b.fps.empty() ? 0U : static_cast<std::uint32_t>(b.fps.size() - 1U);
                            branchCmpFrame_ = static_cast<int>(hasShm_ ? shm_.curFrame : endF);
                        }
                    }
                    if (isCmp) ImGui::PopStyleColor();
                    ImGui::SameLine();
                    ImGui::BeginDisabled(isActive);
                    const bool armedDel = (confirmDeleteBranch_ == b.name);
                    if (armedDel) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.82f, 0.20f, 0.20f, 1.0f));
                    if (ImGui::SmallButton(armedDel ? "Sure?" : "Del")) {
                        if (armedDel) {
                            pendingDelete = b.name;
                            confirmDeleteBranch_.clear();
                        } else {
                            confirmDeleteBranch_ = b.name;
                        }
                    }
                    if (armedDel) ImGui::PopStyleColor();
                    ImGui::EndDisabled();
                    ImGui::PopID();
                }
                ImGui::EndTable();

                if (!pendingLoad.empty()) {
                    confirmDeleteBranch_.clear();
                    std::snprintf(tapeNameBuf_, sizeof(tapeNameBuf_), "%s", pendingLoad.c_str());
                    if (IsAutoTapeName(pendingLoad)) {
                        const std::string manualStem = SanitizeBranchNameStudio(pendingLoad.c_str());
                        if (!manualStem.empty()) {
                            std::snprintf(forkNameBuf_, sizeof(forkNameBuf_), "%s", manualStem.c_str());
                        }
                    }
                    if (conn) {
                        std::string m;
                        const bool ok = ipc_.LoadTape(pendingLoad.c_str(), &m);
                        if (ok) {
                            FinalizeRemoteLoadUi(pendingLoad.c_str());
                        }
                        SetStatusBanner(ok ? ("Loaded tape '" + pendingLoad + "'") : ipc_.LastError(), !ok);
                    } else {
                        LoadOfflineTapeByName(pendingLoad.c_str());
                    }
                }
                if (!pendingDelete.empty()) {
                    const std::string mtasDel = ResolveMtasPath(tasDir_, pendingDelete.c_str());
                    const std::string fpDel   = ResolveFpPath(tasDir_, pendingDelete.c_str());
                    const bool okDel = !mtasDel.empty() && (::DeleteFileA(mtasDel.c_str()) != 0);
                    if (!fpDel.empty() && FileExists(fpDel)) (void)::DeleteFileA(fpDel.c_str());
                    if (compareBranchName_ == pendingDelete) compareBranchName_.clear();
                    RefreshBranches();
                    SetStatusBanner(okDel ? ("Deleted tape '" + pendingDelete + "'")
                                          : ("Failed to delete '" + pendingDelete + "'"), !okDel);
                }
            }

            // ---- Side-by-Side Frame / Marker Comparison Box ----
            if (!compareBranchName_.empty()) {
                const BranchSummary* cmpB = nullptr;
                for (const auto& b : branches_) {
                    if (b.name == compareBranchName_) { cmpB = &b; break; }
                }
                ImGui::Separator();
                if (cmpB) {
                    ImGui::TextColored(ImVec4(0.55f, 0.85f, 1.0f, 1.0f),
                                       "Compare: [%s] vs [%s]", tapeNameBuf_, cmpB->name.c_str());
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(68.0f);
                    ImGui::InputInt("F##CmpF", &branchCmpFrame_, 0, 0);
                    if (branchCmpFrame_ < 0) branchCmpFrame_ = 0;
                    if (conn && hasShm_) {
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Cur")) {
                            branchCmpFrame_ = static_cast<int>(shm_.curFrame);
                        }
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("End")) {
                        std::size_t aN = activeSummary ? activeSummary->fps.size() : 0U;
                        std::size_t bN = cmpB->fps.size();
                        std::size_t pick = (aN > 0U && bN > 0U) ? std::min(aN, bN) : std::max(aN, bN);
                        branchCmpFrame_ = (pick > 0U) ? static_cast<int>(pick - 1U) : 0;
                    }
                    if (!markers_.empty()) {
                        ImGui::SameLine();
                        ImGui::SetNextItemWidth(88.0f);
                        if (ImGui::BeginCombo("##CmpMk", "Marker")) {
                            for (const auto& mk : markers_) {
                                char lbl[80]{};
                                std::snprintf(lbl, sizeof(lbl), "F%u %s", mk.frame, mk.name.c_str());
                                if (ImGui::Selectable(lbl)) {
                                    branchCmpFrame_ = static_cast<int>(mk.frame);
                                }
                            }
                            ImGui::EndCombo();
                        }
                    }

                    const std::uint32_t cf = static_cast<std::uint32_t>(branchCmpFrame_);
                    const tas::TasDesyncFingerprint* fpA = nullptr;
                    tas::TasDesyncFingerprint liveFpA{};
                    if (activeSummary && cf < activeSummary->fps.size()) {
                        fpA = &activeSummary->fps[cf];
                    } else if (conn && hasShm_ && shm_.fpRingWriteCount > 0ULL) {
                        const std::uint64_t avail = std::min<std::uint64_t>(shm_.fpRingWriteCount, tas::kTasShmFpRingSz);
                        for (std::uint64_t k = 0ULL; k < avail; ++k) {
                            const auto& rfp = shm_.fpRing[(shm_.fpRingWriteCount - 1ULL - k) % tas::kTasShmFpRingSz];
                            if (rfp.frame == cf) {
                                liveFpA = rfp;
                                fpA     = &liveFpA;
                                break;
                            }
                        }
                    }
                    const tas::TasDesyncFingerprint* fpB = (cf < cmpB->fps.size()) ? &cmpB->fps[cf] : nullptr;

                    if (fpA && fpB) {
                        const float dHp = fpB->emCurHp - fpA->emCurHp;
                        const float dx  = fpB->plPos[0] - fpA->plPos[0];
                        const float dy  = fpB->plPos[1] - fpA->plPos[1];
                        const float dz  = fpB->plPos[2] - fpA->plPos[2];
                        const float pDist = std::sqrt(dx * dx + dy * dy + dz * dz);
                        ImGui::Text("EmHP  : A=%.0f  B=%.0f  (B-A=%+.0f) | Phase A=P%d B=P%d",
                                    static_cast<double>(fpA->emCurHp), static_cast<double>(fpB->emCurHp),
                                    static_cast<double>(dHp),
                                    DecodeFpPhase(fpA->flags) + 1, DecodeFpPhase(fpB->flags) + 1);
                        ImGui::Text("HdBrk : A=#%d(%.0f)  B=#%d(%.0f) | Sharp A=%u B=%u",
                                    DecodeFpHeadBreaks(fpA->flags), static_cast<double>(fpA->emHeadBreakHp),
                                    DecodeFpHeadBreaks(fpB->flags), static_cast<double>(fpB->emHeadBreakHp),
                                    static_cast<unsigned>(fpA->plSharpness), static_cast<unsigned>(fpB->plSharpness));
                        ImGui::Text("Acts  : Pl A=%u:%u B=%u:%u | Em A=%u B=%u | PlDist=%.1f",
                                    static_cast<unsigned>(fpA->plActSet), static_cast<unsigned>(fpA->plActId),
                                    static_cast<unsigned>(fpB->plActSet), static_cast<unsigned>(fpB->plActId),
                                    static_cast<unsigned>(fpA->emActId), static_cast<unsigned>(fpB->emActId),
                                    static_cast<double>(pDist));
                        const bool exact = (fpA->stateHash32 == fpB->stateHash32);
                        ImGui::TextColored(exact ? ImVec4(0.35f, 0.92f, 0.45f, 1.0f) : ImVec4(0.95f, 0.72f, 0.25f, 1.0f),
                                           "RNG/H : thk=%u/%u crit=%u/%u | Hash A=0x%08X B=0x%08X (%s)",
                                           static_cast<unsigned>(fpA->thkSeq), static_cast<unsigned>(fpB->thkSeq),
                                           static_cast<unsigned>(fpA->critSeq), static_cast<unsigned>(fpB->critSeq),
                                           fpA->stateHash32, fpB->stateHash32,
                                           exact ? "EXACT" : "DIFF");
                    } else {
                        ImGui::TextDisabled("F%u fingerprint missing (A:%s, B:%s) — save after full play/rec to generate .fp.bin.",
                                            cf, fpA ? "ok" : "N/A", fpB ? "ok" : "N/A");
                    }
                } else {
                    compareBranchName_.clear();
                }
            }
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::End();
}

} // namespace studio
