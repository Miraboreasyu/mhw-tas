#pragma once
// ============================================================================
//  MHW:I 15.23 Standalone TAS — Configurable In-Game Hotkeys (`[hotkeys]` INI)
//  - Zero `<windows.h>` dependency; shared by runtime, overlay UI & offline tests.
//  - Zero-collision defaults avoiding F10 (overlay), ScrollLock (cleanShot),
//    F9/F11 (dynres), F12 (Steam), F1..F4, U/I/K/J/O/L/;/P/\ (HFI),
//    Insert/Home (BetterINQ), ` (MIRA).
// ============================================================================
#include "mhw_overlay_api.h"

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <type_traits>

namespace tas {

enum class TasHotkeyAction : std::uint8_t {
    PausePanel  = 0,  // F6             : Pause & Open TAS Panel (or Resume & Close if paused+open)
    PauseToggle = 1,  // Pause          : Pause / Resume only (no panel)
    FfToggle    = 2,  // F7             : Fast-Forward Start / Stop Toggle
    RewindBack  = 3,  // F8             : Quick Rewind -N frames (hotkey_rewind_step_f)
    RewindSmall = 4,  // Shift+F8       : Precision Rewind -M frames (hotkey_rewind_small_f)
    Step1F      = 5,  // PageDown       : Step +1F
    Step5F      = 6,  // Shift+PageDown : Step +5F
    StepBack1F  = 7,  // PageUp         : Step -1F (1-frame rollback)
    LoadS1      = 8,  // F5             : Quick Load Savestate S1 (slot 0)
    SaveS1      = 9,  // Shift+F5       : Quick Save Savestate S1 (slot 0)
    TakeOver     = 10, // Alt+F6         : TakeOver Live Splice Record
    RestartF0    = 11, // Alt+F8         : Restart Quest F0
    FreeCamReset = 12, // None (opt-in)  : Reset Replay FreeCam (physical R3 always works)
    Count        = 13
};

constexpr std::size_t   kTasHotkeyCount            = static_cast<std::size_t>(TasHotkeyAction::Count);
constexpr std::uint32_t kDefaultHotkeyRewindStepF  = 60U;
constexpr std::uint32_t kDefaultHotkeyRewindSmallF = 10U;

struct TasHotkeySpec {
    TasHotkeyAction action;
    const char*     iniKey;
    const char*     overlayId;
    const char*     displayName;
    const char*     shortLabel;
    std::uint32_t   defaultVk;
    std::uint32_t   defaultMods;
};

// Win32 virtual key constants (no <windows.h> include required)
namespace hk_vk {
constexpr std::uint32_t kBack       = 0x08U;
constexpr std::uint32_t kTab        = 0x09U;
constexpr std::uint32_t kReturn     = 0x0DU;
constexpr std::uint32_t kPause      = 0x13U;
constexpr std::uint32_t kEscape     = 0x1BU;
constexpr std::uint32_t kSpace      = 0x20U;
constexpr std::uint32_t kPageUp     = 0x21U; // VK_PRIOR
constexpr std::uint32_t kPageDown   = 0x22U; // VK_NEXT
constexpr std::uint32_t kEnd        = 0x23U;
constexpr std::uint32_t kHome       = 0x24U;
constexpr std::uint32_t kLeft       = 0x25U;
constexpr std::uint32_t kUp         = 0x26U;
constexpr std::uint32_t kRight      = 0x27U;
constexpr std::uint32_t kDown       = 0x28U;
constexpr std::uint32_t kInsert     = 0x2DU;
constexpr std::uint32_t kDelete     = 0x2EU;
constexpr std::uint32_t kNumpad0    = 0x60U;
constexpr std::uint32_t kNumpad9    = 0x69U;
constexpr std::uint32_t kMultiply   = 0x6AU;
constexpr std::uint32_t kAdd        = 0x6BU;
constexpr std::uint32_t kSubtract   = 0x6DU;
constexpr std::uint32_t kDecimal    = 0x6EU;
constexpr std::uint32_t kDivide     = 0x6FU;
constexpr std::uint32_t kF1         = 0x70U;
constexpr std::uint32_t kF5         = 0x74U;
constexpr std::uint32_t kF6         = 0x75U;
constexpr std::uint32_t kF7         = 0x76U;
constexpr std::uint32_t kF8         = 0x77U;
constexpr std::uint32_t kF24        = 0x87U;
constexpr std::uint32_t kScrollLock = 0x91U;
constexpr std::uint32_t kOem1       = 0xBAU; // ;
constexpr std::uint32_t kOemPlus    = 0xBBU; // =/+
constexpr std::uint32_t kOemComma   = 0xBCU; // ,
constexpr std::uint32_t kOemMinus   = 0xBDU; // -
constexpr std::uint32_t kOemPeriod  = 0xBEU; // .
constexpr std::uint32_t kOem2       = 0xBFU; // /
constexpr std::uint32_t kOem4       = 0xDBU; // [
constexpr std::uint32_t kOem5       = 0xDCU; // backslash
constexpr std::uint32_t kOem6       = 0xDDU; // ]
constexpr std::uint32_t kOem7       = 0xDEU; // '
} // namespace hk_vk

inline const TasHotkeySpec& GetTasHotkeySpec(std::size_t idx) noexcept {
    static constexpr TasHotkeySpec kSpecs[kTasHotkeyCount] = {
        { TasHotkeyAction::PausePanel,  "key_pause_panel",  "tas.hk.pause_panel",  "Pause & Open Panel",  "Pause+Panel", hk_vk::kF6,      kMhwOverlayModNone  },
        { TasHotkeyAction::PauseToggle, "key_pause",        "tas.hk.pause",        "Pause / Resume",      "Pause/Res",   hk_vk::kPause,   kMhwOverlayModNone  },
        { TasHotkeyAction::FfToggle,    "key_ff_toggle",    "tas.hk.ff_toggle",    "Fast-Forward Toggle", "FF Toggle",   hk_vk::kF7,      kMhwOverlayModNone  },
        { TasHotkeyAction::RewindBack,  "key_rewind_back",  "tas.hk.rewind_back",  "Quick Rewind",        "Rewind -N",   hk_vk::kF8,      kMhwOverlayModNone  },
        { TasHotkeyAction::RewindSmall, "key_rewind_small", "tas.hk.rewind_small", "Precision Rewind",    "Rewind -S",   hk_vk::kF8,      kMhwOverlayModShift },
        { TasHotkeyAction::Step1F,      "key_step_1f",      "tas.hk.step_1f",      "Step +1F",            "Step +1F",    hk_vk::kPageDown,kMhwOverlayModNone  },
        { TasHotkeyAction::Step5F,      "key_step_5f",      "tas.hk.step_5f",      "Step +5F",            "Step +5F",    hk_vk::kPageDown,kMhwOverlayModShift },
        { TasHotkeyAction::StepBack1F,  "key_step_back_1f", "tas.hk.step_back_1f", "Step -1F",            "Step -1F",    hk_vk::kPageUp,  kMhwOverlayModNone  },
        { TasHotkeyAction::LoadS1,      "key_load_s1",      "tas.hk.load_s1",      "Quick Load S1",       "Load S1",     hk_vk::kF5,      kMhwOverlayModNone  },
        { TasHotkeyAction::SaveS1,      "key_save_s1",      "tas.hk.save_s1",      "Quick Save S1",       "Save S1",     hk_vk::kF5,      kMhwOverlayModShift },
        { TasHotkeyAction::TakeOver,     "key_takeover",      "tas.hk.takeover",      "TakeOver Splice",     "TakeOver",    hk_vk::kF6,      kMhwOverlayModAlt   },
        { TasHotkeyAction::RestartF0,    "key_restart",       "tas.hk.restart",       "Restart Quest F0",    "Restart F0",  hk_vk::kF8,      kMhwOverlayModAlt   },
        { TasHotkeyAction::FreeCamReset, "key_freecam_reset", "tas.hk.freecam_reset", "Reset FreeCam",       "Cam Reset",   0U,              kMhwOverlayModNone  },
    };
    return kSpecs[(idx < kTasHotkeyCount) ? idx : 0U];
}

struct TasHotkeyBinding {
    std::uint32_t vkCode;
    std::uint32_t modifiers; // MhwOverlayKeyMods bitmask
    std::uint8_t  enabled;   // 1 = active, 0 = disabled (writes None in INI)
    std::uint8_t  pad[3];
};
static_assert(std::is_trivially_copyable_v<TasHotkeyBinding>, "TasHotkeyBinding must be POD");
static_assert(sizeof(TasHotkeyBinding) == 12, "TasHotkeyBinding must be 12 bytes");

struct alignas(8) TasHotkeyConfig {
    TasHotkeyBinding bindings[kTasHotkeyCount];
    std::uint32_t    rewindStepF;
    std::uint32_t    rewindSmallF;
    std::uint32_t    reserved0;
};
static_assert(std::is_trivially_copyable_v<TasHotkeyConfig>, "TasHotkeyConfig must be POD");
static_assert((sizeof(TasHotkeyConfig) % 8U) == 0U, "TasHotkeyConfig must be 8-byte aligned");

inline std::uint32_t ClampHotkeyRewindStepF(std::uint32_t v) noexcept {
    if (v < 1U) return 1U;
    if (v > 3600U) return 3600U;
    return v;
}

inline std::uint32_t ClampHotkeyRewindSmallF(std::uint32_t v) noexcept {
    if (v < 1U) return 1U;
    if (v > 600U) return 600U;
    return v;
}

inline TasHotkeyConfig MakeDefaultHotkeyConfig() noexcept {
    TasHotkeyConfig cfg{};
    for (std::size_t i = 0U; i < kTasHotkeyCount; ++i) {
        const TasHotkeySpec& sp = GetTasHotkeySpec(i);
        cfg.bindings[i].vkCode    = sp.defaultVk;
        cfg.bindings[i].modifiers = sp.defaultMods;
        cfg.bindings[i].enabled   = (sp.defaultVk != 0U) ? 1U : 0U;
    }
    cfg.rewindStepF  = kDefaultHotkeyRewindStepF;
    cfg.rewindSmallF = kDefaultHotkeyRewindSmallF;
    cfg.reserved0    = 0U;
    return cfg;
}

namespace hk_detail {

inline std::string TrimLower(const char* s, std::size_t len) {
    std::size_t b = 0U;
    while (b < len && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    std::size_t e = len;
    while (e > b && (s[e - 1U] == ' ' || s[e - 1U] == '\t' || s[e - 1U] == '\r' || s[e - 1U] == '\n')) --e;
    std::string out;
    out.reserve(e - b);
    for (std::size_t i = b; i < e; ++i) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(s[i]))));
    }
    return out;
}

inline bool ParseSingleKeyToken(const std::string& tok, std::uint32_t& outVk) noexcept {
    if (tok.empty()) return false;
    // Function keys F1..F24
    if (tok[0] == 'f' && tok.size() >= 2U && tok.size() <= 3U) {
        bool allDig = true;
        unsigned n = 0U;
        for (std::size_t i = 1U; i < tok.size(); ++i) {
            if (tok[i] < '0' || tok[i] > '9') { allDig = false; break; }
            n = n * 10U + static_cast<unsigned>(tok[i] - '0');
        }
        if (allDig && n >= 1U && n <= 24U) {
            outVk = hk_vk::kF1 + (n - 1U);
            return true;
        }
    }
    // Single letter A..Z or digit 0..9
    if (tok.size() == 1U) {
        const char c = tok[0];
        if (c >= 'a' && c <= 'z') { outVk = static_cast<std::uint32_t>('A' + (c - 'a')); return true; }
        if (c >= '0' && c <= '9') { outVk = static_cast<std::uint32_t>(c); return true; }
        if (c == '-') { outVk = hk_vk::kOemMinus;  return true; }
        if (c == '=') { outVk = hk_vk::kOemPlus;   return true; }
        if (c == '[') { outVk = hk_vk::kOem4;      return true; }
        if (c == ']') { outVk = hk_vk::kOem6;      return true; }
        if (c == ';') { outVk = hk_vk::kOem1;      return true; }
        if (c == '\'') { outVk = hk_vk::kOem7;     return true; }
        if (c == ',') { outVk = hk_vk::kOemComma;  return true; }
        if (c == '.') { outVk = hk_vk::kOemPeriod; return true; }
        if (c == '/') { outVk = hk_vk::kOem2;      return true; }
        if (c == '\\') { outVk = hk_vk::kOem5;     return true; }
    }
    // Numpad0..9 / Num0..9
    if ((tok.rfind("numpad", 0U) == 0U && tok.size() == 7U && tok[6] >= '0' && tok[6] <= '9')) {
        outVk = hk_vk::kNumpad0 + static_cast<std::uint32_t>(tok[6] - '0');
        return true;
    }
    if ((tok.rfind("num", 0U) == 0U && tok.size() == 4U && tok[3] >= '0' && tok[3] <= '9')) {
        outVk = hk_vk::kNumpad0 + static_cast<std::uint32_t>(tok[3] - '0');
        return true;
    }
    if (tok == "pagedown" || tok == "pgdn" || tok == "pgdown" || tok == "next") { outVk = hk_vk::kPageDown; return true; }
    if (tok == "pageup"   || tok == "pgup" || tok == "prior")                   { outVk = hk_vk::kPageUp;   return true; }
    if (tok == "pause"    || tok == "break")                                    { outVk = hk_vk::kPause;    return true; }
    if (tok == "home")                                                          { outVk = hk_vk::kHome;     return true; }
    if (tok == "end")                                                           { outVk = hk_vk::kEnd;      return true; }
    if (tok == "insert"   || tok == "ins")                                      { outVk = hk_vk::kInsert;   return true; }
    if (tok == "delete"   || tok == "del")                                      { outVk = hk_vk::kDelete;   return true; }
    if (tok == "space")                                                         { outVk = hk_vk::kSpace;    return true; }
    if (tok == "tab")                                                           { outVk = hk_vk::kTab;      return true; }
    if (tok == "enter"    || tok == "return")                                   { outVk = hk_vk::kReturn;   return true; }
    if (tok == "esc"      || tok == "escape")                                   { outVk = hk_vk::kEscape;   return true; }
    if (tok == "backspace"|| tok == "bksp")                                     { outVk = hk_vk::kBack;     return true; }
    if (tok == "scrolllock" || tok == "scrlk")                                  { outVk = hk_vk::kScrollLock; return true; }
    if (tok == "up")                                                            { outVk = hk_vk::kUp;       return true; }
    if (tok == "down")                                                          { outVk = hk_vk::kDown;     return true; }
    if (tok == "left")                                                          { outVk = hk_vk::kLeft;     return true; }
    if (tok == "right")                                                         { outVk = hk_vk::kRight;    return true; }
    if (tok == "numpadadd" || tok == "numadd")                                  { outVk = hk_vk::kAdd;      return true; }
    if (tok == "numpadsub" || tok == "numsub")                                  { outVk = hk_vk::kSubtract; return true; }
    if (tok == "numpadmul" || tok == "nummul")                                  { outVk = hk_vk::kMultiply; return true; }
    if (tok == "numpaddiv" || tok == "numdiv")                                  { outVk = hk_vk::kDivide;   return true; }
    if (tok == "numpaddec" || tok == "numdec")                                  { outVk = hk_vk::kDecimal;  return true; }
    if (tok == "minus")                                                         { outVk = hk_vk::kOemMinus; return true; }
    if (tok == "plus" || tok == "equals")                                       { outVk = hk_vk::kOemPlus;  return true; }
    if (tok == "lbracket")                                                      { outVk = hk_vk::kOem4;     return true; }
    if (tok == "rbracket")                                                      { outVk = hk_vk::kOem6;     return true; }
    if (tok == "semicolon")                                                     { outVk = hk_vk::kOem1;     return true; }
    if (tok == "comma")                                                         { outVk = hk_vk::kOemComma; return true; }
    if (tok == "period")                                                        { outVk = hk_vk::kOemPeriod;return true; }
    if (tok == "slash")                                                         { outVk = hk_vk::kOem2;     return true; }
    if (tok == "backslash")                                                     { outVk = hk_vk::kOem5;     return true; }

    // Hex fallback: 0xNN or vk_0xNN
    const char* hexPtr = nullptr;
    if (tok.size() >= 3U && tok[0] == '0' && tok[1] == 'x') hexPtr = tok.c_str() + 2U;
    else if (tok.size() >= 6U && tok.rfind("vk_0x", 0U) == 0U) hexPtr = tok.c_str() + 5U;
    if (hexPtr && *hexPtr != '\0') {
        std::uint32_t v = 0U;
        for (const char* p = hexPtr; *p != '\0'; ++p) {
            std::uint32_t d = 0U;
            if (*p >= '0' && *p <= '9') d = static_cast<std::uint32_t>(*p - '0');
            else if (*p >= 'a' && *p <= 'f') d = static_cast<std::uint32_t>(10 + (*p - 'a'));
            else return false;
            v = (v << 4U) | d;
            if (v > 0xFFU) return false;
        }
        if (v > 0U && v <= 0xFEU) {
            outVk = v;
            return true;
        }
    }
    return false;
}

inline void FormatKeyToken(std::uint32_t vkCode, char* outBuf, std::size_t outCap) noexcept {
    if (!outBuf || outCap == 0U) return;
    if (vkCode >= hk_vk::kF1 && vkCode <= hk_vk::kF24) {
        std::snprintf(outBuf, outCap, "F%u", static_cast<unsigned>(vkCode - hk_vk::kF1 + 1U));
        return;
    }
    if (vkCode >= hk_vk::kNumpad0 && vkCode <= hk_vk::kNumpad9) {
        std::snprintf(outBuf, outCap, "Numpad%u", static_cast<unsigned>(vkCode - hk_vk::kNumpad0));
        return;
    }
    if ((vkCode >= 'A' && vkCode <= 'Z') || (vkCode >= '0' && vkCode <= '9')) {
        std::snprintf(outBuf, outCap, "%c", static_cast<char>(vkCode));
        return;
    }
    const char* name = nullptr;
    switch (vkCode) {
        case hk_vk::kPageUp:     name = "PageUp";     break;
        case hk_vk::kPageDown:   name = "PageDown";   break;
        case hk_vk::kPause:      name = "Pause";      break;
        case hk_vk::kHome:       name = "Home";       break;
        case hk_vk::kEnd:        name = "End";        break;
        case hk_vk::kInsert:     name = "Insert";     break;
        case hk_vk::kDelete:     name = "Delete";     break;
        case hk_vk::kSpace:      name = "Space";      break;
        case hk_vk::kTab:        name = "Tab";        break;
        case hk_vk::kReturn:     name = "Enter";      break;
        case hk_vk::kEscape:     name = "Esc";        break;
        case hk_vk::kBack:       name = "Backspace";  break;
        case hk_vk::kScrollLock: name = "ScrollLock"; break;
        case hk_vk::kUp:         name = "Up";         break;
        case hk_vk::kDown:       name = "Down";       break;
        case hk_vk::kLeft:       name = "Left";       break;
        case hk_vk::kRight:      name = "Right";      break;
        case hk_vk::kAdd:        name = "NumpadAdd";  break;
        case hk_vk::kSubtract:   name = "NumpadSub";  break;
        case hk_vk::kMultiply:   name = "NumpadMul";  break;
        case hk_vk::kDivide:     name = "NumpadDiv";  break;
        case hk_vk::kDecimal:    name = "NumpadDec";  break;
        case hk_vk::kOemMinus:   name = "Minus";      break;
        case hk_vk::kOemPlus:    name = "Plus";       break;
        case hk_vk::kOem4:       name = "LBracket";   break;
        case hk_vk::kOem6:       name = "RBracket";   break;
        case hk_vk::kOem1:       name = "Semicolon";  break;
        case hk_vk::kOemComma:   name = "Comma";      break;
        case hk_vk::kOemPeriod:  name = "Period";     break;
        case hk_vk::kOem2:       name = "Slash";      break;
        case hk_vk::kOem5:       name = "Backslash";  break;
        default: break;
    }
    if (name) {
        std::snprintf(outBuf, outCap, "%s", name);
    } else {
        std::snprintf(outBuf, outCap, "0x%02X", static_cast<unsigned>(vkCode & 0xFFU));
    }
}

} // namespace hk_detail

inline bool ParseHotkeyString(const char* raw,
                              std::uint32_t& outVk,
                              std::uint32_t& outMods,
                              bool& outEnabled) noexcept {
    outVk      = 0U;
    outMods    = kMhwOverlayModNone;
    outEnabled = false;
    if (!raw) return true;

    const std::string full = hk_detail::TrimLower(raw, std::strlen(raw));
    if (full.empty() || full == "none" || full == "off" || full == "unbound" || full == "0") {
        return true;
    }

    std::uint32_t mods = kMhwOverlayModNone;
    std::uint32_t vk   = 0U;
    std::size_t   pos  = 0U;
    while (pos <= full.size()) {
        const std::size_t plus = full.find('+', pos);
        const std::size_t end  = (plus == std::string::npos) ? full.size() : plus;
        const std::string tok  = hk_detail::TrimLower(full.c_str() + pos, end - pos);
        if (tok.empty()) return false;

        if (plus != std::string::npos) {
            if (tok == "ctrl" || tok == "control") {
                mods |= kMhwOverlayModCtrl;
            } else if (tok == "shift") {
                mods |= kMhwOverlayModShift;
            } else if (tok == "alt") {
                mods |= kMhwOverlayModAlt;
            } else {
                return false;
            }
        } else {
            if (!hk_detail::ParseSingleKeyToken(tok, vk)) {
                return false;
            }
        }
        if (plus == std::string::npos) break;
        pos = plus + 1U;
    }
    if (vk == 0U) return false;
    outVk      = vk;
    outMods    = mods;
    outEnabled = true;
    return true;
}

inline void FormatHotkeyString(std::uint32_t vkCode,
                               std::uint32_t modifiers,
                               bool enabled,
                               char* outBuf,
                               std::size_t outCap) noexcept {
    if (!outBuf || outCap == 0U) return;
    if (!enabled || vkCode == 0U) {
        std::snprintf(outBuf, outCap, "None");
        return;
    }
    char keyBuf[32]{};
    hk_detail::FormatKeyToken(vkCode, keyBuf, sizeof(keyBuf));
    std::snprintf(outBuf, outCap, "%s%s%s%s",
                  ((modifiers & kMhwOverlayModCtrl)  != 0U) ? "Ctrl+"  : "",
                  ((modifiers & kMhwOverlayModShift) != 0U) ? "Shift+" : "",
                  ((modifiers & kMhwOverlayModAlt)   != 0U) ? "Alt+"   : "",
                  keyBuf);
}

inline std::string FormatHotkeyString(const TasHotkeyBinding& b) {
    char buf[64]{};
    FormatHotkeyString(b.vkCode, b.modifiers, b.enabled != 0U, buf, sizeof(buf));
    return std::string(buf);
}

} // namespace tas
