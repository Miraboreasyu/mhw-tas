// ============================================================================
//  MHW:I 15.23 Standalone TAS Studio — Shared UI / Path / Input Helpers
// ============================================================================
#include "studio_helpers.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace studio {

void SameLineOrWrap(float neededWidth, float uiScale, bool drawSeparator) {
    const float winRight  = ImGui::GetWindowPos().x + ImGui::GetWindowSize().x - ImGui::GetStyle().WindowPadding.x;
    const float prevRight = ImGui::GetItemRectMax().x;
    const float remain    = winRight - prevRight - ImGui::GetStyle().ItemSpacing.x;
    const float sepExtra  = drawSeparator ? (14.0f * uiScale) : 0.0f;
    if (remain >= (neededWidth + sepExtra)) {
        ImGui::SameLine();
        if (drawSeparator) {
            ImGui::TextDisabled("|");
            ImGui::SameLine();
        }
    }
}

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

std::wstring Utf8ToWide(const char* utf8) {
    if (!utf8 || utf8[0] == '\0') return std::wstring();
    const int need = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, nullptr, 0);
    if (need > 1) {
        std::wstring out(static_cast<std::size_t>(need - 1), L'\0');
        if (::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, out.data(), need) > 0) {
            return out;
        }
    }
    const int acpNeed = ::MultiByteToWideChar(CP_ACP, 0U, utf8, -1, nullptr, 0);
    if (acpNeed <= 1) return std::wstring();
    std::wstring out(static_cast<std::size_t>(acpNeed - 1), L'\0');
    if (::MultiByteToWideChar(CP_ACP, 0U, utf8, -1, out.data(), acpNeed) <= 0) {
        return std::wstring();
    }
    return out;
}

std::string WideToUtf8(const wchar_t* ws) {
    if (!ws || ws[0] == L'\0') return std::string();
    const int need = ::WideCharToMultiByte(CP_UTF8, 0U, ws, -1, nullptr, 0, nullptr, nullptr);
    if (need <= 1) return std::string();
    std::string out(static_cast<std::size_t>(need - 1), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0U, ws, -1, out.data(), need, nullptr, nullptr);
    return out;
}

bool DirectoryExists(const std::string& path) noexcept {
    const std::wstring wpath = Utf8ToWide(path.c_str());
    if (wpath.empty()) return false;
    const DWORD attr = ::GetFileAttributesW(wpath.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0U);
}

bool FileExists(const std::string& path) noexcept {
    const std::wstring wpath = Utf8ToWide(path.c_str());
    if (wpath.empty()) return false;
    const DWORD attr = ::GetFileAttributesW(wpath.c_str());
    return (attr != INVALID_FILE_ATTRIBUTES) && ((attr & FILE_ATTRIBUTE_DIRECTORY) == 0U);
}

bool CreateDirectoryUtf8(const std::string& path) noexcept {
    const std::wstring wpath = Utf8ToWide(path.c_str());
    if (wpath.empty()) return false;
    if (::CreateDirectoryW(wpath.c_str(), nullptr) != 0) return true;
    return ::GetLastError() == ERROR_ALREADY_EXISTS;
}

bool CopyFileUtf8(const std::string& srcUtf8, const std::string& dstUtf8) noexcept {
    const std::wstring wsrc = Utf8ToWide(srcUtf8.c_str());
    const std::wstring wdst = Utf8ToWide(dstUtf8.c_str());
    if (wsrc.empty() || wdst.empty()) return false;
    return ::CopyFileW(wsrc.c_str(), wdst.c_str(), FALSE) != 0;
}

bool MoveFileUtf8(const std::string& srcUtf8, const std::string& dstUtf8) noexcept {
    const std::wstring wsrc = Utf8ToWide(srcUtf8.c_str());
    const std::wstring wdst = Utf8ToWide(dstUtf8.c_str());
    if (wsrc.empty() || wdst.empty()) return false;
    return ::MoveFileExW(wsrc.c_str(), wdst.c_str(), MOVEFILE_COPY_ALLOWED) != 0;
}

bool DeleteFileUtf8(const std::string& pathUtf8) noexcept {
    const std::wstring wpath = Utf8ToWide(pathUtf8.c_str());
    if (wpath.empty()) return false;
    return ::DeleteFileW(wpath.c_str()) != 0;
}

std::string GetExeDirUtf8() {
    wchar_t buf[MAX_PATH]{};
    const DWORD n = ::GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0U || n >= MAX_PATH) return std::string();
    std::string utf8 = WideToUtf8(buf);
    const std::size_t sep = utf8.find_last_of("\\/");
    if (sep != std::string::npos) utf8.resize(sep);
    return utf8;
}

std::string GetEnvUtf8(const char* varName) {
    const std::wstring wname = Utf8ToWide(varName);
    if (wname.empty()) return std::string();
    wchar_t buf[32768]{};
    const DWORD n = ::GetEnvironmentVariableW(wname.c_str(), buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
    if (n == 0U || n >= sizeof(buf) / sizeof(buf[0])) return std::string();
    return WideToUtf8(buf);
}

bool BrowseOpenMtasDialog(const std::string& initialDirUtf8, std::string& outUtf8) {
    outUtf8.clear();
    wchar_t fileBuf[1024]{};
    const std::wstring wInitDir = Utf8ToWide(initialDirUtf8.c_str());
    OPENFILENAMEW ofn{};
    ofn.lStructSize     = sizeof(ofn);
    ofn.lpstrFilter     = L"TAS Tapes (*.mtas)\0*.mtas\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile       = fileBuf;
    ofn.nMaxFile        = static_cast<DWORD>(sizeof(fileBuf) / sizeof(fileBuf[0]));
    ofn.lpstrInitialDir = wInitDir.empty() ? nullptr : wInitDir.c_str();
    ofn.Flags           = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    if (!::GetOpenFileNameW(&ofn)) return false;
    outUtf8 = WideToUtf8(fileBuf);
    return !outUtf8.empty();
}

bool BrowseSaveMtasDialog(const std::string& initialDirUtf8,
                          const std::string& defaultNameUtf8,
                          std::string& outUtf8) {
    outUtf8.clear();
    wchar_t fileBuf[1024]{};
    const std::wstring wDef = Utf8ToWide(defaultNameUtf8.c_str());
    if (!wDef.empty()) {
        ::wcsncpy_s(fileBuf, _countof(fileBuf), wDef.c_str(), _TRUNCATE);
    }
    const std::wstring wInitDir = Utf8ToWide(initialDirUtf8.c_str());
    OPENFILENAMEW ofn{};
    ofn.lStructSize     = sizeof(ofn);
    ofn.lpstrFilter     = L"TAS Tapes (*.mtas)\0*.mtas\0All Files (*.*)\0*.*\0";
    ofn.lpstrDefExt     = L"mtas";
    ofn.lpstrFile       = fileBuf;
    ofn.nMaxFile        = static_cast<DWORD>(sizeof(fileBuf) / sizeof(fileBuf[0]));
    ofn.lpstrInitialDir = wInitDir.empty() ? nullptr : wInitDir.c_str();
    ofn.Flags           = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    if (!::GetSaveFileNameW(&ofn)) return false;
    outUtf8 = WideToUtf8(fileBuf);
    return !outUtf8.empty();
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

namespace {

bool IsReservedWin32DeviceNameStudio(const std::string& name) noexcept {
    const std::size_t dot     = name.find('.');
    const std::size_t stemLen = (dot == std::string::npos) ? name.size() : dot;
    if (stemLen < 3U || stemLen > 4U) return false;
    char upper[5]{};
    for (std::size_t i = 0U; i < stemLen; ++i) {
        unsigned char ch = static_cast<unsigned char>(name[i]);
        if (ch >= 'a' && ch <= 'z') ch = static_cast<unsigned char>(ch - 32U);
        upper[i] = static_cast<char>(ch);
    }
    if (stemLen == 3U) {
        return std::strcmp(upper, "CON") == 0 ||
               std::strcmp(upper, "PRN") == 0 ||
               std::strcmp(upper, "AUX") == 0 ||
               std::strcmp(upper, "NUL") == 0;
    }
    const bool isCom = (upper[0] == 'C' && upper[1] == 'O' && upper[2] == 'M');
    const bool isLpt = (upper[0] == 'L' && upper[1] == 'P' && upper[2] == 'T');
    return (isCom || isLpt) && (upper[3] >= '1' && upper[3] <= '9');
}

} // namespace

std::string SanitizeTapeStemStudio(const char* raw, std::size_t maxLen) {
    std::string out;
    if (!raw || raw[0] == '\0' || maxLen == 0U) return out;
    const std::string stripped = StripMtasExt(std::string(raw));
    for (const char c : stripped) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        if (ok) out.push_back(c);
    }
    out = StripMtasExt(out);
    std::size_t first = 0U;
    while (first < out.size() && (out[first] == '.' || out[first] == ' ')) ++first;
    std::size_t last = out.size();
    while (last > first && (out[last - 1U] == '.' || out[last - 1U] == ' ')) --last;
    out = out.substr(first, last - first);

    if (out.size() > maxLen) {
        out.resize(maxLen);
        while (!out.empty() && (out.back() == '.' || out.back() == ' ')) {
            out.pop_back();
        }
    }
    if (out.empty() || out == "." || out == ".." || out.find("..") != std::string::npos) {
        return std::string();
    }
    if (IsReservedWin32DeviceNameStudio(out)) {
        out = "tape_" + out;
        if (out.size() > maxLen) {
            out.resize(maxLen);
            while (!out.empty() && (out.back() == '.' || out.back() == ' ')) {
                out.pop_back();
            }
        }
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

void ApplyHotbarBitChangeToFrame(tas::TasFrame& f, std::uint16_t hotbarBit, bool set) noexcept {
    constexpr std::uint32_t kHotbarShift = 14U;
    constexpr std::uint32_t kHotbarShiftedMask = 0x03FFC000U;
    if (set) {
        f.kbmHotbarOn = static_cast<std::uint16_t>((f.kbmHotbarOn | hotbarBit) & tas::kHotbarAllMask);
    } else {
        f.kbmHotbarOn = static_cast<std::uint16_t>((f.kbmHotbarOn & ~hotbarBit) & tas::kHotbarAllMask);
    }
    if ((f.flags & tas::kTasFrameFlagHasKbmFull) != 0U) {
        f.kbm.plOn[1] = (f.kbm.plOn[1] & ~kHotbarShiftedMask) |
                        (static_cast<std::uint32_t>(f.kbmHotbarOn) << kHotbarShift);
    }
    if (f.kbmHotbarOn != 0U) {
        f.flags |= tas::kTasFrameFlagHasKbm;
    } else if ((f.kbmHotbarTrig | f.kbmHotbarRel | f.kbmHotbarRep) == 0U) {
        f.flags &= static_cast<std::uint8_t>(~tas::kTasFrameFlagHasKbm);
    }
}

void ApplyKbmMouseEditToFrame(tas::TasFrame& f,
                              std::uint8_t activeDevice,
                              std::uint16_t hotbarOn,
                              const std::uint32_t plOn[4],
                              std::uint64_t uiOn,
                              std::uint32_t msPlOn,
                              std::int32_t msPlWheel,
                              std::uint32_t msUiOn,
                              std::int32_t msUiWheel) noexcept {
    constexpr std::uint32_t kHotbarShift = 14U;
    constexpr std::uint32_t kHotbarShiftedMask = 0x03FFC000U;
    const std::uint16_t cleanHotbar = static_cast<std::uint16_t>(hotbarOn & tas::kHotbarAllMask);
    std::uint32_t nextPlOn[4] = {
        plOn ? plOn[0] : 0U,
        plOn ? plOn[1] : 0U,
        plOn ? plOn[2] : 0U,
        plOn ? (plOn[3] & 0x3FU) : 0U
    };
    nextPlOn[1] = (nextPlOn[1] & ~kHotbarShiftedMask) |
                  (static_cast<std::uint32_t>(cleanHotbar) << kHotbarShift);

    bool plCombatChanged = (f.mouse.plOn != msPlOn || f.mouse.plWheel != msPlWheel);
    for (int i = 0; !plCombatChanged && i < 4; ++i) {
        const std::uint32_t oldW = (i == 1) ? (f.kbm.plOn[1] & ~kHotbarShiftedMask) : f.kbm.plOn[i];
        const std::uint32_t newW = (i == 1) ? (nextPlOn[1] & ~kHotbarShiftedMask) : nextPlOn[i];
        if (oldW != newW) plCombatChanged = true;
    }

    f.activeDevice = activeDevice ? 1U : 0U;
    f.kbmHotbarOn  = cleanHotbar;
    for (int i = 0; i < 4; ++i) {
        f.kbm.plOn[i] = nextPlOn[i];
    }
    f.kbm.uiOn       = uiOn;
    f.mouse.plOn     = msPlOn;
    f.mouse.plWheel  = msPlWheel;
    f.mouse.uiOn     = msUiOn;
    f.mouse.uiWheel  = msUiWheel;

    if (plCombatChanged) {
        f.flags     &= static_cast<std::uint8_t>(~tas::kTasFrameFlagHasCmdCtrl);
        f.cmdButtons = 0ULL;
    }
    if (f.kbmHotbarOn != 0U) {
        f.flags |= tas::kTasFrameFlagHasKbm;
    } else if ((f.kbmHotbarTrig | f.kbmHotbarRel | f.kbmHotbarRep) == 0U) {
        f.flags &= static_cast<std::uint8_t>(~tas::kTasFrameFlagHasKbm);
    }
    if (f.activeDevice != 0U || tas::TasKbmStatePlAny(f.kbm) || tas::TasKbmStateUiAny(f.kbm)) {
        f.flags |= tas::kTasFrameFlagHasKbmFull;
    } else {
        f.flags &= static_cast<std::uint8_t>(~tas::kTasFrameFlagHasKbmFull);
    }
    if (tas::TasMouseStatePlAny(f.mouse) || tas::TasMouseStateUiAny(f.mouse)) {
        f.flags |= tas::kTasFrameFlagHasMouse;
    } else {
        f.flags &= static_cast<std::uint8_t>(~tas::kTasFrameFlagHasMouse);
    }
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
    (void)CreateDirectoryUtf8(bkDir);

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
    if (hasMtas && CopyFileUtf8(mtasPath, JoinPath(bkDir, bkStem + ".mtas"))) ok = true;
    if (hasFp   && CopyFileUtf8(fpPath,   JoinPath(bkDir, bkStem + ".fp.bin"))) ok = true;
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

void FormatKbmMouseSummary(const tas::TasFrame& fr, char* buf, std::size_t cap) noexcept {
    if (!buf || cap == 0U) return;
    constexpr std::uint32_t kHotbarShiftedMask = 0x03FFC000U;
    std::size_t pos = 0U;
    auto append = [&](const char* s) {
        if (!s || s[0] == '\0') return;
        const std::size_t n = std::strlen(s);
        if (pos > 0U && pos + 1U < cap) buf[pos++] = ' ';
        const std::size_t avail = (pos < cap) ? (cap - 1U - pos) : 0U;
        const std::size_t cp = (n < avail) ? n : avail;
        if (cp > 0U) {
            std::memcpy(buf + pos, s, cp);
            pos += cp;
        }
    };

    std::uint32_t plNonHotbar[4] = {
        fr.kbm.plOn[0],
        fr.kbm.plOn[1] & ~kHotbarShiftedMask,
        fr.kbm.plOn[2],
        fr.kbm.plOn[3] & 0x3FU
    };
    int kbCount = 0;
    const char* firstName = nullptr;
    int firstId = -1;
    for (int id = 0; id < 102; ++id) {
        if (((plNonHotbar[id >> 5] >> (id & 31)) & 1U) != 0U) {
            if (kbCount == 0) {
                firstId = id;
                for (int ci = 0; ci < kCommonKbmPlActionCount; ++ci) {
                    if (kCommonKbmPlActions[ci].id == id) {
                        firstName = kCommonKbmPlActions[ci].shortLabel;
                        break;
                    }
                }
            }
            ++kbCount;
        }
    }
    if (kbCount > 0) {
        char kbBuf[40]{};
        if (kbCount == 1) {
            if (firstName) std::snprintf(kbBuf, sizeof(kbBuf), "KB(%s)", firstName);
            else           std::snprintf(kbBuf, sizeof(kbBuf), "KB(#%d)", firstId);
        } else {
            if (firstName) std::snprintf(kbBuf, sizeof(kbBuf), "KB(%s,+%d)", firstName, kbCount - 1);
            else           std::snprintf(kbBuf, sizeof(kbBuf), "KB(#%d,+%d)", firstId, kbCount - 1);
        }
        append(kbBuf);
    } else if ((fr.kbm.uiOn | fr.kbm.uiTrig) != 0ULL) {
        append("KBUI");
    }

    const std::uint32_t msBtns = fr.mouse.plOn | fr.mouse.uiOn;
    const std::int32_t  msWhl  = (fr.mouse.plWheel != 0) ? fr.mouse.plWheel : fr.mouse.uiWheel;
    if (msBtns != 0U || msWhl != 0) {
        char msBuf[40]{};
        std::size_t mpos = 0U;
        auto mcat = [&](const char* t) {
            const std::size_t n = std::strlen(t);
            if (mpos + n < sizeof(msBuf)) {
                std::memcpy(msBuf + mpos, t, n);
                mpos += n;
            }
        };
        mcat("MS(");
        bool firstM = true;
        static constexpr const char* kMsShort[5] = { "L", "R", "M", "4", "5" };
        for (int b = 0; b < 5; ++b) {
            if ((msBtns & (1U << b)) != 0U) {
                if (!firstM) mcat(",");
                mcat(kMsShort[b]);
                firstM = false;
            }
        }
        if ((msBtns & ~0x1FU) != 0U) {
            char hx[16]{};
            std::snprintf(hx, sizeof(hx), "%s0x%X", firstM ? "" : ",", msBtns);
            mcat(hx);
            firstM = false;
        }
        if (msWhl != 0) {
            char wb[16]{};
            std::snprintf(wb, sizeof(wb), "%sW%+d", firstM ? "" : ",", msWhl);
            mcat(wb);
        }
        mcat(")");
        msBuf[mpos] = '\0';
        append(msBuf);
    }

    if (fr.activeDevice != 0U) {
        append("[KBM]");
    }
    if (pos == 0U) {
        buf[0] = '-';
        buf[1] = '\0';
        return;
    }
    buf[pos] = '\0';
}

void FormatKbmMouseTooltip(const tas::TasFrame& fr, std::string& out) {
    out.clear();
    char hbBuf[48]{};
    FormatHotbarSummary(fr.kbmHotbarOn, hbBuf, sizeof(hbBuf));
    char hdr[160]{};
    std::snprintf(hdr, sizeof(hdr), "Device: %s | Hotbar: %s\n",
                  fr.activeDevice ? "KBM (1)" : "Gamepad (0)", hbBuf);
    out += hdr;

    std::string plList;
    for (int id = 0; id < 102; ++id) {
        if (id >= 46 && id <= 57) continue;
        if (((fr.kbm.plOn[id >> 5] >> (id & 31)) & 1U) != 0U) {
            if (!plList.empty()) plList += ", ";
            const char* nm = nullptr;
            for (int ci = 0; ci < kCommonKbmPlActionCount; ++ci) {
                if (kCommonKbmPlActions[ci].id == id) { nm = kCommonKbmPlActions[ci].shortLabel; break; }
            }
            char item[32]{};
            if (nm) std::snprintf(item, sizeof(item), "#%d(%s)", id, nm);
            else    std::snprintf(item, sizeof(item), "#%d", id);
            plList += item;
        }
    }
    out += "KBM PL: ";
    out += plList.empty() ? "none" : plList;
    if (fr.kbm.uiOn != 0ULL) {
        char uib[48]{};
        std::snprintf(uib, sizeof(uib), "\nKBM UI: 0x%llX", static_cast<unsigned long long>(fr.kbm.uiOn));
        out += uib;
    }
    if (tas::TasMouseStatePlAny(fr.mouse) || tas::TasMouseStateUiAny(fr.mouse)) {
        char mb[96]{};
        std::snprintf(mb, sizeof(mb), "\nMouse PL: 0x%X (W=%d) | UI: 0x%X (W=%d)",
                      fr.mouse.plOn, fr.mouse.plWheel, fr.mouse.uiOn, fr.mouse.uiWheel);
        out += mb;
    }
    out += "\nClick to edit Hotbar & KBM/Mouse";
}

void FormatQuestTimer(double sec, char* buf, std::size_t cap) noexcept {
    if (!buf || cap == 0U) return;
    if (sec < 0.0 || !std::isfinite(sec)) {
        std::snprintf(buf, cap, "--:--.--");
        return;
    }
    const double capped = (sec > 36000000.0) ? 36000000.0 : sec;
    const std::uint64_t totalCs  = static_cast<std::uint64_t>(capped * 100.0 + 0.5);
    const std::uint64_t cs       = totalCs % 100ULL;
    const std::uint64_t totalSec = totalCs / 100ULL;
    const std::uint64_t s        = totalSec % 60ULL;
    const std::uint64_t m        = totalSec / 60ULL;
    std::snprintf(buf, cap, "%02llu:%02llu.%02llu",
                  static_cast<unsigned long long>(m),
                  static_cast<unsigned long long>(s),
                  static_cast<unsigned long long>(cs));
}

} // namespace studio
