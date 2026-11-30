#pragma once
#include "tas_tape.h"
#include "tas_telemetry.h"

#include <cstdint>
#include <string>

namespace tas::tape_detail {

constexpr double       kPi               = 3.14159265358979323846;
constexpr std::int64_t kMaxMtasFileBytes = 64LL * 1024LL * 1024LL;

bool Utf8ToWide(const char* utf8, std::wstring& outWide) noexcept;
bool WideToUtf8(const wchar_t* wide, std::string& outUtf8) noexcept;
void AppendFmt(std::string& dst, const char* fmt, ...);
std::string Trim(const std::string& s);
std::string ToUpper(std::string s);
std::string ToLower(std::string s);
std::string StripCommentOutsideQuotes(const std::string& line);
std::string Unquote(const std::string& raw);
std::string QuoteString(const std::string& s);
std::vector<std::string> SplitPipe(const std::string& line);

inline float CanonZero(float v) noexcept { return (v == 0.0f) ? 0.0f : v; }
inline float ComputeMag(float x, float y) noexcept {
    const float m = std::sqrt(x * x + y * y);
    return (m > 1.0f) ? 1.0f : m;
}

bool ParseFiniteFloat(const std::string& raw, float& out);
bool ParseFiniteDouble(const std::string& raw, double& out);
bool ParseStrictU32Base10(const std::string& raw, std::uint32_t& out);
bool ParseStrictI32Base10(const std::string& raw, std::int32_t& out);
bool ParseStrictU64Auto(const std::string& raw, std::uint64_t& out);
bool ParseSingleFloat(const std::string& expr, float& a);
bool ParsePairFloats(const std::string& expr, float& a, float& b);

bool WriteFileAtomic(const char* finalPath, const void* data, std::size_t len, std::string* outErr);
bool ReadFileAll(const char* path, std::string& outBytes, std::string* outErr, std::int64_t maxBytes = kMaxMtasFileBytes);

std::string FormatButtonsColumn(const TasFrame& f,
                                std::uint32_t prevPad0On,
                                std::uint32_t prevPad1On,
                                std::uint16_t prevHotbarOn);

struct ParsedLineExtras {
    bool          hasExplicitP0   = false;
    bool          hasExplicitP1   = false;
    bool          hasExplicitKbm  = false;
    bool          hasExplicitKbPl = false;
    bool          hasExplicitKbUi = false;
    bool          hasExplicitDev  = false;
    bool          hasExplicitMPl  = false;
    bool          hasExplicitMUi  = false;
    bool          hasExplicitTrg  = false;
    bool          hasExplicitCmd  = false;
    bool          hasExplicitCL   = false;
    bool          hasExplicitCR   = false;
    bool          hasExplicitP1L  = false;
    bool          hasExplicitP1R  = false;
    bool          hasExplicitP1T  = false;
    bool          hasExplicitLM   = false;
    bool          hasExplicitRM   = false;
    bool          hasExplicitP1LM = false;
    bool          hasExplicitP1RM = false;
    std::uint32_t p0On = 0U, p0Trg = 0U, p0Rel = 0U, p0Rep = 0U;
    std::uint32_t p1On = 0U, p1Trg = 0U, p1Rel = 0U, p1Rep = 0U;
    std::uint16_t kbmOn = 0U, kbmTrg = 0U, kbmRel = 0U, kbmRep = 0U;
    std::uint8_t  activeDevice = 0U;
    TasKbmState   kbm{};
    TasMouseState mouse{};
    float         lt = 0.0f, rt = 0.0f;
    float         clx = 0.0f, cly = 0.0f;
    float         crx = 0.0f, cry = 0.0f;
    float         p1lx = 0.0f, p1ly = 0.0f, p1rx = 0.0f, p1ry = 0.0f, p1lt = 0.0f, p1rt = 0.0f;
    float         lMagOverride = 0.0f, rMagOverride = 0.0f, p1LMagOverride = 0.0f, p1RMagOverride = 0.0f;
};

bool ParseButtonsSpec(const std::string& col,
                      std::uint32_t& outPadOn,
                      std::uint64_t& outCmdButtons,
                      std::uint16_t& outHotbarOn,
                      ParsedLineExtras& extras);

bool ParseSubTokensInStickColumn(const std::string& col,
                                 bool isRightCol,
                                 float& stickX,
                                 float& stickY,
                                 float& stickMag,
                                 ParsedLineExtras& extras);

} // namespace tas::tape_detail
