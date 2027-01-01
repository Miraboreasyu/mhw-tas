#include "tas_tape_internal.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace tas::tape_detail {

namespace {

std::atomic<std::uint64_t> g_tmpFileSeq{0ULL};

struct PadTokenDef {
    std::uint32_t mask;
    const char*   name;
};

constexpr PadTokenDef kPadTokens[] = {
    {kPadBitY,     "Y"},
    {kPadBitB,     "B"},
    {kPadBitA,     "A"},
    {kPadBitX,     "X"},
    {kPadBitLB,    "LB"},
    {kPadBitRB,    "RB"},
    {kPadBitLT,    "LT"},
    {kPadBitRT,    "RT"},
    {kPadBitL3,    "L3"},
    {kPadBitR3,    "R3"},
    {kPadBitDU,    "DU"},
    {kPadBitDR,    "DR"},
    {kPadBitDD,    "DD"},
    {kPadBitDL,    "DL"},
    {kPadBitStart, "START"},
    {kPadBitBack,  "BACK"},
};

struct CmdTokenDef {
    int         bit;
    const char* name;
};

constexpr CmdTokenDef kCmdTokens[] = {
    {kCmdBitDodge, "DODGE"},
    {kCmdBitItem,  "ITEM"},
    {kCmdBitAtk1,  "ATK1"},
    {kCmdBitAtk2,  "ATK2"},
    {kCmdBitDash,  "DASH"},
    {kCmdBitSpec,  "SPEC"},
    {kCmdBitAim,   "AIM"},
    {kCmdBitUse,   "USE"},
    {kCmdBitItem2, "ITEM2"},
};

struct HotbarTokenDef {
    std::uint16_t mask;
    const char*   name;
};

constexpr HotbarTokenDef kHotbarTokens[] = {
    {kHotbarBitF1, "F1"}, {kHotbarBitF2, "F2"}, {kHotbarBitF3, "F3"}, {kHotbarBitF4, "F4"},
    {kHotbarBitK1, "K1"}, {kHotbarBitK2, "K2"}, {kHotbarBitK3, "K3"}, {kHotbarBitK4, "K4"},
    {kHotbarBitK5, "K5"}, {kHotbarBitK6, "K6"}, {kHotbarBitK7, "K7"}, {kHotbarBitK8, "K8"},
};

bool WriteAndCloseChecked(FILE* f, const void* data, std::size_t len) noexcept {
    bool ok = (len == 0U) || (std::fwrite(data, 1U, len, f) == len);
    if (ok && std::fflush(f) != 0) ok = false;
    if (ok && std::ferror(f) != 0) ok = false;
    if (std::fclose(f) != 0) ok = false;
    return ok;
}

bool ParseStickSpec(const std::string& token,
                    float& outX,
                    float& outY,
                    float& outMag,
                    bool& outPresent) {
    outPresent = false;
    const std::string t = Trim(token);
    if (t.empty() || t == "=") {
        outX = 0.0f;
        outY = 0.0f;
        outMag = 0.0f;
        return true;
    }

    // L(x,y) or R(x,y) or CL(x,y) or CR(x,y)
    const std::size_t lp = t.find('(');
    const std::size_t rp = t.find(')');
    if (lp != std::string::npos && rp != std::string::npos && rp > lp) {
        if (!Trim(t.substr(rp + 1U)).empty()) return false;
        const std::string prefix = ToUpper(Trim(t.substr(0U, lp)));
        if (prefix != "L" && prefix != "R" && prefix != "CL" && prefix != "CR") return false;
        const std::string inner = t.substr(lp + 1U, rp - lp - 1U);
        const std::size_t comma = inner.find(',');
        if (comma == std::string::npos) return false;
        float px = 0.0f, py = 0.0f;
        if (!ParseFiniteFloat(inner.substr(0U, comma), px) ||
            !ParseFiniteFloat(inner.substr(comma + 1U), py)) {
            return false;
        }
        outX = px;
        outY = py;
        outMag = ComputeMag(outX, outY);
        if (!std::isfinite(outMag)) return false;
        outPresent = true;
        return true;
    }

    // Polar: L@<deg>:<mag>, W@<deg>:<mag>, R@<deg>:<mag>
    const std::size_t at = t.find('@');
    if (at != std::string::npos) {
        const std::string prefix = ToUpper(Trim(t.substr(0U, at)));
        if (prefix != "L" && prefix != "W" && prefix != "R") return false;
        const std::string rest = ToUpper(t.substr(at + 1U));
        if (rest.rfind("HEAD", 0U) == 0U) {
            // Authoring helper marker; runtime tape keeps neutral forward vector (baked at authoring time)
            float mag = 1.0f;
            const std::size_t col = rest.find(':');
            if (col != std::string::npos) {
                if (rest.substr(0U, col) != "HEAD") return false;
                if (!ParseFiniteFloat(rest.substr(col + 1U), mag)) return false;
            } else if (rest != "HEAD") {
                return false;
            }
            outX = 0.0f;
            outY = mag;
            outMag = ComputeMag(outX, outY);
            if (!std::isfinite(outMag)) return false;
            outPresent = true;
            return true;
        }
        const std::size_t col = rest.find(':');
        if (col == std::string::npos) return false;
        double deg = 0.0, mag = 0.0;
        if (!ParseFiniteDouble(rest.substr(0U, col), deg) ||
            !ParseFiniteDouble(rest.substr(col + 1U), mag)) {
            return false;
        }
        const double rad = deg * (kPi / 180.0);
        const float px = static_cast<float>(std::sin(rad) * mag);
        const float py = static_cast<float>(std::cos(rad) * mag);
        if (!std::isfinite(px) || !std::isfinite(py)) return false;
        outX = px;
        outY = py;
        outMag = ComputeMag(outX, outY);
        if (!std::isfinite(outMag)) return false;
        outPresent = true;
        return true;
    }

    return false;
}

bool ParseStrictU32HexOrDec(const std::string& raw, int base, std::uint32_t& out) noexcept {
    std::size_t a = 0U, b = raw.size();
    while (a < b && std::isspace(static_cast<unsigned char>(raw[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(raw[b - 1U]))) --b;
    if (a >= b) return false;
    const std::string t = raw.substr(a, b - a);
    if (!std::isxdigit(static_cast<unsigned char>(t[0]))) return false;
    errno = 0;
    char* end = nullptr;
    const unsigned long long v = std::strtoull(t.c_str(), &end, base);
    if (errno == ERANGE || !end || end == t.c_str() || *end != '\0' || v > 0xFFFFFFFFULL) return false;
    out = static_cast<std::uint32_t>(v);
    return true;
}

bool ParseStrictI32DecLocal(const std::string& raw, std::int32_t& out) noexcept {
    std::size_t a = 0U, b = raw.size();
    while (a < b && std::isspace(static_cast<unsigned char>(raw[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(raw[b - 1U]))) --b;
    if (a >= b) return false;
    const std::string t = raw.substr(a, b - a);
    if (!((t[0] >= '0' && t[0] <= '9') || (t[0] == '-' && t.size() >= 2U && t[1] >= '0' && t[1] <= '9'))) {
        return false;
    }
    errno = 0;
    char* end = nullptr;
    const long long v = std::strtoll(t.c_str(), &end, 10);
    if (errno == ERANGE || !end || end == t.c_str() || *end != '\0' ||
        v < -2147483648LL || v > 2147483647LL) {
        return false;
    }
    out = static_cast<std::int32_t>(v);
    return true;
}

bool ParseStrictU64HexLocal(const std::string& raw, std::uint64_t& out) noexcept {
    std::size_t a = 0U, b = raw.size();
    while (a < b && std::isspace(static_cast<unsigned char>(raw[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(raw[b - 1U]))) --b;
    if (a >= b) return false;
    const std::string t = raw.substr(a, b - a);
    if (!std::isxdigit(static_cast<unsigned char>(t[0]))) return false;
    errno = 0;
    char* end = nullptr;
    const unsigned long long v = std::strtoull(t.c_str(), &end, 16);
    if (errno == ERANGE || !end || end == t.c_str() || *end != '\0') return false;
    out = static_cast<std::uint64_t>(v);
    return true;
}

bool ParseHexQuad(const std::string& val,
                  std::uint32_t& a,
                  std::uint32_t& b,
                  std::uint32_t& c,
                  std::uint32_t& d) {
    a = b = c = d = 0U;
    std::uint32_t* out[4] = {&a, &b, &c, &d};
    std::size_t pos = 0U;
    for (int i = 0; i < 4 && pos <= val.size(); ++i) {
        const std::size_t comma = val.find(',', pos);
        const std::string part = (comma == std::string::npos) ? val.substr(pos) : val.substr(pos, comma - pos);
        if (!ParseStrictU32HexOrDec(part, 0, *out[i])) return false;
        if (comma == std::string::npos) return true;
        pos = comma + 1U;
    }
    return false;
}

bool ParseHexU32List16(const std::string& val, std::uint32_t out[16]) {
    std::memset(out, 0, sizeof(std::uint32_t) * 16U);
    if (val == "0") return true;
    std::size_t pos = 0U;
    for (int i = 0; i < 16 && pos <= val.size(); ++i) {
        const std::size_t comma = val.find(',', pos);
        const std::string part = (comma == std::string::npos) ? val.substr(pos) : val.substr(pos, comma - pos);
        if (!ParseStrictU32HexOrDec(part, 16, out[i])) return false;
        if (comma == std::string::npos) return true;
        pos = comma + 1U;
    }
    return false;
}

bool ParseHexU64Quad(const std::string& val,
                     std::uint64_t& a,
                     std::uint64_t& b,
                     std::uint64_t& c,
                     std::uint64_t& d) {
    a = b = c = d = 0ULL;
    std::uint64_t* out[4] = {&a, &b, &c, &d};
    std::size_t pos = 0U;
    for (int i = 0; i < 4 && pos <= val.size(); ++i) {
        const std::size_t comma = val.find(',', pos);
        const std::string part = (comma == std::string::npos) ? val.substr(pos) : val.substr(pos, comma - pos);
        if (!ParseStrictU64HexLocal(part, *out[i])) return false;
        if (comma == std::string::npos) return true;
        pos = comma + 1U;
    }
    return false;
}

bool ParseMouseBlock5(const std::string& val,
                      std::int32_t&  wheel,
                      std::uint32_t& on,
                      std::uint32_t& trg,
                      std::uint32_t& rel,
                      std::uint32_t& rep) {
    wheel = 0;
    on = trg = rel = rep = 0U;
    if (val == "0") return true;
    std::size_t pos = 0U;
    for (int i = 0; i < 5 && pos <= val.size(); ++i) {
        const std::size_t comma = val.find(',', pos);
        const std::string part = (comma == std::string::npos) ? val.substr(pos) : val.substr(pos, comma - pos);
        if (i == 0) {
            if (!ParseStrictI32DecLocal(part, wheel)) return false;
        } else {
            std::uint32_t u = 0U;
            if (!ParseStrictU32HexOrDec(part, 16, u)) return false;
            if (i == 1) on = u;
            else if (i == 2) trg = u;
            else if (i == 3) rel = u;
            else if (i == 4) rep = u;
        }
        if (comma == std::string::npos) return true;
        pos = comma + 1U;
    }
    return false;
}

} // namespace

bool Utf8ToWide(const char* utf8, std::wstring& outWide) noexcept {
    outWide.clear();
    if (!utf8 || utf8[0] == '\0') return false;
    try {
        const int need = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, nullptr, 0);
        if (need > 1) {
            // The sizing query includes the terminating NUL because the input length is -1.
            // Keep room for it during the Win32 call, then remove it from the C++ string.
            outWide.resize(static_cast<std::size_t>(need));
            if (::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8, -1, outWide.data(), need) == need) {
                outWide.resize(static_cast<std::size_t>(need - 1));
                return true;
            }
            outWide.clear();
        }
        const int acpNeed = ::MultiByteToWideChar(CP_ACP, 0, utf8, -1, nullptr, 0);
        if (acpNeed <= 1) return false;
        outWide.resize(static_cast<std::size_t>(acpNeed));
        if (::MultiByteToWideChar(CP_ACP, 0, utf8, -1, outWide.data(), acpNeed) != acpNeed) {
            outWide.clear();
            return false;
        }
        outWide.resize(static_cast<std::size_t>(acpNeed - 1));
        return true;
    } catch (...) {
        outWide.clear();
        return false;
    }
}

bool WideToUtf8(const wchar_t* wide, std::string& outUtf8) noexcept {
    outUtf8.clear();
    if (!wide || wide[0] == L'\0') return false;
    try {
        const int need = ::WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
        if (need <= 1) return false;
        // As above, the sizing query includes the terminating NUL for an input length of -1.
        outUtf8.resize(static_cast<std::size_t>(need));
        if (::WideCharToMultiByte(CP_UTF8, 0, wide, -1, outUtf8.data(), need, nullptr, nullptr) != need) {
            outUtf8.clear();
            return false;
        }
        outUtf8.resize(static_cast<std::size_t>(need - 1));
        return true;
    } catch (...) {
        outUtf8.clear();
        return false;
    }
}

void AppendFmt(std::string& dst, const char* fmt, ...) {
    char buf[512]{};
    va_list ap;
    va_start(ap, fmt);
    va_list apCopy;
    va_copy(apCopy, ap);
    const int n = std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n > 0) {
        const std::size_t need = static_cast<std::size_t>(n);
        if (need < sizeof(buf)) {
            dst.append(buf, need);
        } else {
            std::string dyn(need + 1U, '\0');
            const int n2 = std::vsnprintf(&dyn[0], dyn.size(), fmt, apCopy);
            if (n2 > 0) {
                const std::size_t len = (static_cast<std::size_t>(n2) < dyn.size())
                    ? static_cast<std::size_t>(n2)
                    : (dyn.size() - 1U);
                dst.append(dyn.data(), len);
            }
        }
    }
    va_end(apCopy);
}

std::string Trim(const std::string& s) {
    std::size_t a = 0U;
    std::size_t b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1U]))) --b;
    return s.substr(a, b - a);
}

std::string ToUpper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string ToLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string StripCommentOutsideQuotes(const std::string& line) {
    bool inQuote = false;
    for (std::size_t i = 0U; i < line.size(); ++i) {
        if (line[i] == '"') {
            std::size_t bsCount = 0U;
            std::size_t k = i;
            while (k > 0U && line[k - 1U] == '\\') {
                ++bsCount;
                --k;
            }
            if ((bsCount & 1U) == 0U) {
                inQuote = !inQuote;
            }
        } else if (line[i] == '#' && !inQuote) {
            return line.substr(0U, i);
        }
    }
    return line;
}

std::string Unquote(const std::string& raw) {
    const std::string t = Trim(raw);
    if (t.size() >= 2U && t.front() == '"' && t.back() == '"') {
        std::string out;
        out.reserve(t.size() - 2U);
        for (std::size_t i = 1U; i + 1U < t.size(); ++i) {
            if (t[i] == '\\' && i + 2U < t.size()) {
                const char nxt = t[i + 1U];
                if (nxt == '"' || nxt == '\\') {
                    out.push_back(nxt);
                    ++i;
                    continue;
                }
            }
            out.push_back(t[i]);
        }
        return out;
    }
    return t;
}

std::string QuoteString(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2U);
    out.push_back('"');
    for (char c : s) {
        if (c == '"' || c == '\\') out.push_back('\\');
        if (c != '\r' && c != '\n') out.push_back(c);
    }
    out.push_back('"');
    return out;
}

std::vector<std::string> SplitPipe(const std::string& line) {
    std::vector<std::string> cols;
    std::size_t start = 0U;
    while (start <= line.size()) {
        const std::size_t sep = line.find('|', start);
        if (sep == std::string::npos) {
            cols.push_back(Trim(line.substr(start)));
            break;
        }
        cols.push_back(Trim(line.substr(start, sep - start)));
        start = sep + 1U;
    }
    return cols;
}

bool ParseFiniteFloat(const std::string& raw, float& out) {
    const std::string t = Trim(raw);
    if (t.empty()) return false;
    errno = 0;
    char* end = nullptr;
    const float v = std::strtof(t.c_str(), &end);
    if (!end || end == t.c_str() || *end != '\0') return false;
    if (!std::isfinite(v)) return false;
    if (errno == ERANGE && v != 0.0f) {
        // Subnormal IEEE-754 floats (|v| < FLT_MIN) legitimately set ERANGE on MSVC while staying finite;
        // overflow produces HUGE_VALF (already rejected by !isfinite above).
    }
    out = v;
    return true;
}

bool ParseFiniteDouble(const std::string& raw, double& out) {
    const std::string t = Trim(raw);
    if (t.empty()) return false;
    errno = 0;
    char* end = nullptr;
    const double v = std::strtod(t.c_str(), &end);
    if (!end || end == t.c_str() || *end != '\0') return false;
    if (!std::isfinite(v)) return false;
    out = v;
    return true;
}

bool ParseStrictU32Base10(const std::string& raw, std::uint32_t& out) {
    const std::string t = Trim(raw);
    if (t.empty() || t[0] < '0' || t[0] > '9') return false;
    errno = 0;
    char* end = nullptr;
    const unsigned long long v = std::strtoull(t.c_str(), &end, 10);
    if (errno == ERANGE || !end || end == t.c_str() || *end != '\0' || v > 0xFFFFFFFFULL) return false;
    out = static_cast<std::uint32_t>(v);
    return true;
}

bool ParseStrictI32Base10(const std::string& raw, std::int32_t& out) {
    const std::string t = Trim(raw);
    if (t.empty()) return false;
    if (!((t[0] >= '0' && t[0] <= '9') || (t[0] == '-' && t.size() >= 2U && t[1] >= '0' && t[1] <= '9'))) {
        return false;
    }
    errno = 0;
    char* end = nullptr;
    const long long v = std::strtoll(t.c_str(), &end, 10);
    if (errno == ERANGE || !end || end == t.c_str() || *end != '\0' ||
        v < -2147483648LL || v > 2147483647LL) {
        return false;
    }
    out = static_cast<std::int32_t>(v);
    return true;
}

bool ParseStrictU64Auto(const std::string& raw, std::uint64_t& out) {
    const std::string t = Trim(raw);
    if (t.empty() || t[0] < '0' || t[0] > '9') return false;
    int base = 10;
    const char* p = t.c_str();
    if (t.size() >= 2U && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) {
        if (t.size() == 2U) return false;
        base = 16;
        p += 2;
    }
    errno = 0;
    char* end = nullptr;
    const unsigned long long v = std::strtoull(p, &end, base);
    if (errno == ERANGE || !end || end == p || *end != '\0') return false;
    out = static_cast<std::uint64_t>(v);
    return true;
}

bool ParseSingleFloat(const std::string& expr, float& a) {
    const std::size_t lp = expr.find('(');
    const std::size_t rp = expr.find(')');
    if (lp == std::string::npos || rp == std::string::npos || rp <= lp) return false;
    if (!Trim(expr.substr(rp + 1U)).empty()) return false;
    const std::string inner = expr.substr(lp + 1U, rp - lp - 1U);
    return ParseFiniteFloat(inner, a);
}

bool ParsePairFloats(const std::string& expr, float& a, float& b) {
    const std::size_t lp = expr.find('(');
    const std::size_t rp = expr.find(')');
    if (lp == std::string::npos || rp == std::string::npos || rp <= lp) return false;
    if (!Trim(expr.substr(rp + 1U)).empty()) return false;
    const std::string inner = expr.substr(lp + 1U, rp - lp - 1U);
    const std::size_t comma = inner.find(',');
    if (comma == std::string::npos) return false;
    float pa = 0.0f, pb = 0.0f;
    if (!ParseFiniteFloat(inner.substr(0U, comma), pa) ||
        !ParseFiniteFloat(inner.substr(comma + 1U), pb)) {
        return false;
    }
    a = pa;
    b = pb;
    return true;
}

bool WriteFileAtomic(const char* finalPath, const void* data, std::size_t len, std::string* outErr) {
    if (!finalPath || finalPath[0] == '\0') {
        if (outErr) *outErr = "Empty output path";
        return false;
    }
    std::wstring wFinal;
    if (!Utf8ToWide(finalPath, wFinal)) {
        if (outErr) *outErr = std::string("Invalid UTF-8 path: ") + finalPath;
        return false;
    }

    const DWORD tid = ::GetCurrentThreadId();
    const std::uint64_t seq = g_tmpFileSeq.fetch_add(1ULL, std::memory_order_relaxed) + 1ULL;
    wchar_t suffix[64]{};
    std::swprintf(suffix, 64, L".tmp.%lu.%llu",
                  static_cast<unsigned long>(tid),
                  static_cast<unsigned long long>(seq));
    const std::wstring wTmp = wFinal + suffix;

    FILE* f = nullptr;
    if (_wfopen_s(&f, wTmp.c_str(), L"wb") != 0 || !f) {
        if (outErr) *outErr = std::string("Failed to open temp file for writing: ") + finalPath;
        return false;
    }

    const bool wroteOk = WriteAndCloseChecked(f, data, len);
    if (!wroteOk) {
        ::DeleteFileW(wTmp.c_str());
        if (outErr) *outErr = std::string("Write/flush failed on temp file: ") + finalPath;
        return false;
    }

    if (!::MoveFileExW(wTmp.c_str(), wFinal.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        ::DeleteFileW(wTmp.c_str());
        if (outErr) *outErr = std::string("MoveFileExW failed: ") + finalPath;
        return false;
    }
    return true;
}

bool ReadFileAll(const char* path, std::string& outBytes, std::string* outErr, std::int64_t maxBytes) {
    outBytes.clear();
    if (!path || path[0] == '\0') {
        if (outErr) *outErr = "Empty input path";
        return false;
    }
    std::wstring wPath;
    if (!Utf8ToWide(path, wPath)) {
        if (outErr) *outErr = std::string("Invalid UTF-8 input path: ") + path;
        return false;
    }
    HANDLE h = ::CreateFileW(wPath.c_str(), GENERIC_READ,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (outErr) *outErr = std::string("Failed to open: ") + path;
        return false;
    }
    LARGE_INTEGER liSize{};
    if (!::GetFileSizeEx(h, &liSize) || liSize.QuadPart < 0LL) {
        ::CloseHandle(h);
        if (outErr) *outErr = "GetFileSizeEx failed";
        return false;
    }
    const std::int64_t sz = liSize.QuadPart;
    if (sz > maxBytes) {
        ::CloseHandle(h);
        if (outErr) {
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "File exceeds max size limit (%lld > %lld bytes)",
                          static_cast<long long>(sz), static_cast<long long>(maxBytes));
            *outErr = buf;
        }
        return false;
    }
    const std::size_t uSize = static_cast<std::size_t>(sz);
    try {
        outBytes.resize(uSize);
    } catch (...) {
        ::CloseHandle(h);
        outBytes.clear();
        if (outErr) *outErr = "Out of memory";
        return false;
    }
    std::size_t totalRead = 0U;
    while (totalRead < uSize) {
        const std::size_t rem = uSize - totalRead;
        const DWORD chunk = static_cast<DWORD>((rem > 0x40000000ULL) ? 0x40000000ULL : rem);
        DWORD got = 0U;
        if (!::ReadFile(h, &outBytes[totalRead], chunk, &got, nullptr) || got == 0U) {
            ::CloseHandle(h);
            outBytes.clear();
            if (outErr) *outErr = "Short read";
            return false;
        }
        totalRead += static_cast<std::size_t>(got);
    }
    ::CloseHandle(h);
    return true;
}

// Formats buttons + keyboard hotbar + lossless exact override tokens only when needed.
std::string FormatButtonsColumn(const TasFrame& f,
                                std::uint32_t prevPad0On,
                                std::uint32_t prevPad1On,
                                std::uint16_t prevHotbarOn) {
    std::string out;
    auto addTok = [&](const std::string& tok) {
        if (!out.empty()) out.push_back('+');
        out += tok;
    };

    const std::uint32_t p0Base = f.pad[0].on & 0x0000FFFFU;
    for (const auto& pt : kPadTokens) {
        if ((p0Base & pt.mask) != 0U) addTok(pt.name);
    }

    const std::uint16_t kbBase = f.kbmHotbarOn & kHotbarAllMask;
    for (const auto& kt : kHotbarTokens) {
        if ((kbBase & kt.mask) != 0U) addTok(kt.name);
    }

    // Emit cmdButtons symbolic tokens (or explicit `CMD:0x0` when recorded with HasCmdCtrl)
    if (f.cmdButtons != 0ULL) {
        std::uint64_t rem = f.cmdButtons & kCmdBitMaskAll;
        for (const auto& ct : kCmdTokens) {
            if (((rem >> ct.bit) & 1ULL) != 0ULL) {
                addTok(ct.name);
                rem &= ~(1ULL << ct.bit);
            }
        }
        if (rem != 0ULL) {
            char buf[32]{};
            std::snprintf(buf, sizeof(buf), "CMD:0x%llX", static_cast<unsigned long long>(rem));
            addTok(buf);
        }
    } else if ((f.flags & kTasFrameFlagHasCmdCtrl) != 0U) {
        addTok("CMD:0x0");
    }

    // Lossless preservation when pad[0] has non-synthesized edges or stick-dir bits
    const std::uint32_t synthP0Trg = f.pad[0].on & ~prevPad0On;
    const std::uint32_t synthP0Rel = (~f.pad[0].on) & prevPad0On;
    const bool p0NeedsExact =
        ((f.pad[0].on & ~0x0000FFFFU) != 0U) ||
        (f.pad[0].trg != synthP0Trg) ||
        (f.pad[0].rel != synthP0Rel) ||
        (f.pad[0].rep != 0U);
    if (p0NeedsExact) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "P0:0x%X,0x%X,0x%X,0x%X",
                      f.pad[0].on, f.pad[0].trg, f.pad[0].rel, f.pad[0].rep);
        addTok(buf);
    }

    // Lossless preservation when pad[1] differs from pad[0] or has explicit repeat/edges
    const std::uint32_t synthP1Trg = f.pad[1].on & ~prevPad1On;
    const std::uint32_t synthP1Rel = (~f.pad[1].on) & prevPad1On;
    const bool p1DiffFromP0 = (f.pad[1].on != f.pad[0].on) ||
                              (f.pad[1].trg != synthP1Trg) ||
                              (f.pad[1].rel != synthP1Rel) ||
                              (f.pad[1].rep != 0U);
    if (p1DiffFromP0) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "P1:0x%X,0x%X,0x%X,0x%X",
                      f.pad[1].on, f.pad[1].trg, f.pad[1].rel, f.pad[1].rep);
        addTok(buf);
    }

    // Lossless preservation for keyboard hotbar non-synthesized edges or upper bits
    const std::uint16_t synthKbTrg = static_cast<std::uint16_t>(f.kbmHotbarOn & ~prevHotbarOn);
    const std::uint16_t synthKbRel = static_cast<std::uint16_t>((~f.kbmHotbarOn) & prevHotbarOn);
    if ((f.kbmHotbarOn & ~kHotbarAllMask) != 0U ||
        f.kbmHotbarTrig != synthKbTrg ||
        f.kbmHotbarRel != synthKbRel ||
        f.kbmHotbarRep != 0U) {
        char buf[64]{};
        std::snprintf(buf, sizeof(buf), "KBM:0x%X,0x%X,0x%X,0x%X",
                      f.kbmHotbarOn, f.kbmHotbarTrig, f.kbmHotbarRel, f.kbmHotbarRep);
        addTok(buf);
    }

    // Lossless full post-bind KBM bitmaps (102 PL actions + 64 UI bits + activeDevice)
    const bool hasKbmPl = TasKbmStatePlAny(f.kbm);
    const bool hasKbmUi = TasKbmStateUiAny(f.kbm);
    if (hasKbmPl) {
        char buf[224]{};
        std::snprintf(buf, sizeof(buf),
                      "KBPL:%X,%X,%X,%X,%X,%X,%X,%X,%X,%X,%X,%X,%X,%X,%X,%X",
                      f.kbm.plOn[0], f.kbm.plOn[1], f.kbm.plOn[2], f.kbm.plOn[3],
                      f.kbm.plTrig[0], f.kbm.plTrig[1], f.kbm.plTrig[2], f.kbm.plTrig[3],
                      f.kbm.plRel[0], f.kbm.plRel[1], f.kbm.plRel[2], f.kbm.plRel[3],
                      f.kbm.plRep[0], f.kbm.plRep[1], f.kbm.plRep[2], f.kbm.plRep[3]);
        addTok(buf);
    } else if ((f.flags & kTasFrameFlagHasKbmFull) != 0U && !hasKbmUi && f.activeDevice == 0U) {
        addTok("KBPL:0");
    }
    if (hasKbmUi) {
        char buf[96]{};
        std::snprintf(buf, sizeof(buf), "KBUI:%llX,%llX,%llX,%llX",
                      static_cast<unsigned long long>(f.kbm.uiOn),
                      static_cast<unsigned long long>(f.kbm.uiTrig),
                      static_cast<unsigned long long>(f.kbm.uiRel),
                      static_cast<unsigned long long>(f.kbm.uiRep));
        addTok(buf);
    }
    if (f.activeDevice != 0U) {
        char buf[16]{};
        std::snprintf(buf, sizeof(buf), "DEV:%u", static_cast<unsigned>(f.activeDevice));
        addTok(buf);
    }

    // Lossless sMhMouse PL + UI buttons & wheel
    const bool hasMousePl = TasMouseStatePlAny(f.mouse);
    const bool hasMouseUi = TasMouseStateUiAny(f.mouse);
    if (hasMousePl) {
        char buf[80]{};
        std::snprintf(buf, sizeof(buf), "MPL:%d,%X,%X,%X,%X",
                      f.mouse.plWheel, f.mouse.plOn, f.mouse.plTrig, f.mouse.plRel, f.mouse.plRep);
        addTok(buf);
    } else if ((f.flags & kTasFrameFlagHasMouse) != 0U && !hasMouseUi) {
        addTok("MPL:0");
    }
    if (hasMouseUi) {
        char buf[80]{};
        std::snprintf(buf, sizeof(buf), "MUI:%d,%X,%X,%X,%X",
                      f.mouse.uiWheel, f.mouse.uiOn, f.mouse.uiTrig, f.mouse.uiRel, f.mouse.uiRep);
        addTok(buf);
    }

    return out.empty() ? std::string("NONE") : out;
}

bool ParseButtonsSpec(const std::string& col,
                      std::uint32_t& outPadOn,
                      std::uint64_t& outCmdButtons,
                      std::uint16_t& outHotbarOn,
                      ParsedLineExtras& extras) {
    outPadOn      = 0U;
    outCmdButtons = 0ULL;
    outHotbarOn   = 0U;

    std::size_t i = 0U;
    while (i < col.size()) {
        while (i < col.size() && (std::isspace(static_cast<unsigned char>(col[i])) || col[i] == '+')) ++i;
        if (i >= col.size()) break;
        std::size_t j = i;
        while (j < col.size() && !std::isspace(static_cast<unsigned char>(col[j])) && col[j] != '+') ++j;
        const std::string tok = ToUpper(col.substr(i, j - i));
        i = j;

        if (tok.empty() || tok == "NONE" || tok == "0") continue;

        if (tok.rfind("CMD:", 0U) == 0U) {
            std::uint64_t v = 0ULL;
            if (!ParseStrictU64Auto(tok.substr(4U), v)) return false;
            outCmdButtons |= (v & kCmdBitMaskAll);
            extras.hasExplicitCmd = true;
            continue;
        }
        if (tok.rfind("P0:", 0U) == 0U) {
            if (!ParseHexQuad(tok.substr(3U), extras.p0On, extras.p0Trg, extras.p0Rel, extras.p0Rep)) return false;
            extras.hasExplicitP0 = true;
            continue;
        }
        if (tok.rfind("P1:", 0U) == 0U) {
            if (!ParseHexQuad(tok.substr(3U), extras.p1On, extras.p1Trg, extras.p1Rel, extras.p1Rep)) return false;
            extras.hasExplicitP1 = true;
            continue;
        }
        if (tok.rfind("KBM:", 0U) == 0U) {
            std::uint32_t a = 0U, b = 0U, c = 0U, d = 0U;
            if (!ParseHexQuad(tok.substr(4U), a, b, c, d)) return false;
            extras.kbmOn  = static_cast<std::uint16_t>(a & 0xFFFFU);
            extras.kbmTrg = static_cast<std::uint16_t>(b & 0xFFFFU);
            extras.kbmRel = static_cast<std::uint16_t>(c & 0xFFFFU);
            extras.kbmRep = static_cast<std::uint16_t>(d & 0xFFFFU);
            extras.hasExplicitKbm = true;
            continue;
        }
        if (tok.rfind("KBPL:", 0U) == 0U) {
            std::uint32_t w[16]{};
            if (!ParseHexU32List16(tok.substr(5U), w)) return false;
            for (int k = 0; k < 4; ++k) {
                extras.kbm.plOn[k]   = w[k];
                extras.kbm.plTrig[k] = w[4 + k];
                extras.kbm.plRel[k]  = w[8 + k];
                extras.kbm.plRep[k]  = w[12 + k];
            }
            extras.hasExplicitKbPl = true;
            continue;
        }
        if (tok.rfind("KBUI:", 0U) == 0U) {
            if (!ParseHexU64Quad(tok.substr(5U), extras.kbm.uiOn, extras.kbm.uiTrig, extras.kbm.uiRel, extras.kbm.uiRep)) {
                return false;
            }
            extras.hasExplicitKbUi = true;
            continue;
        }
        if (tok.rfind("DEV:", 0U) == 0U) {
            std::uint32_t devVal = 0U;
            if (!ParseStrictU32Base10(tok.substr(4U), devVal) || devVal > 255U) return false;
            extras.activeDevice   = static_cast<std::uint8_t>(devVal);
            extras.hasExplicitDev = true;
            continue;
        }
        if (tok.rfind("MPL:", 0U) == 0U) {
            if (!ParseMouseBlock5(tok.substr(4U), extras.mouse.plWheel, extras.mouse.plOn,
                                  extras.mouse.plTrig, extras.mouse.plRel, extras.mouse.plRep)) {
                return false;
            }
            extras.hasExplicitMPl = true;
            continue;
        }
        if (tok.rfind("MUI:", 0U) == 0U) {
            if (!ParseMouseBlock5(tok.substr(4U), extras.mouse.uiWheel, extras.mouse.uiOn,
                                  extras.mouse.uiTrig, extras.mouse.uiRel, extras.mouse.uiRep)) {
                return false;
            }
            extras.hasExplicitMUi = true;
            continue;
        }

        // Keyboard hotbar F1..F4, K1..K8
        bool matched = false;
        for (const auto& kt : kHotbarTokens) {
            if (tok == kt.name) {
                outHotbarOn |= kt.mask;
                matched = true;
                break;
            }
        }
        if (matched) continue;

        // Gamepad canonical & alias names
        if (tok == "LS" || tok == "PAD_L3" || tok == "PAD_LS") { outPadOn |= kPadBitL3; continue; }
        if (tok == "RS" || tok == "PAD_R3" || tok == "PAD_RS") { outPadOn |= kPadBitR3; continue; }
        if (tok == "L1" || tok == "PAD_LB")                    { outPadOn |= kPadBitLB; continue; }
        if (tok == "R1" || tok == "PAD_RB")                    { outPadOn |= kPadBitRB; continue; }
        if (tok == "L2" || tok == "PAD_LT")                    { outPadOn |= kPadBitLT; continue; }
        if (tok == "R2" || tok == "PAD_RT")                    { outPadOn |= kPadBitRT; continue; }
        if (tok == "DPAD_UP"    || tok == "PAD_DU")            { outPadOn |= kPadBitDU; continue; }
        if (tok == "DPAD_RIGHT" || tok == "PAD_DR")            { outPadOn |= kPadBitDR; continue; }
        if (tok == "DPAD_DOWN"  || tok == "PAD_DD")            { outPadOn |= kPadBitDD; continue; }
        if (tok == "DPAD_LEFT"  || tok == "PAD_DL")            { outPadOn |= kPadBitDL; continue; }
        if (tok == "PAD_Y")                                    { outPadOn |= kPadBitY; continue; }
        if (tok == "PAD_B")                                    { outPadOn |= kPadBitB; continue; }
        if (tok == "PAD_A")                                    { outPadOn |= kPadBitA; continue; }
        if (tok == "PAD_X")                                    { outPadOn |= kPadBitX; continue; }
        if (tok == "PAD_START")                                { outPadOn |= kPadBitStart; continue; }
        if (tok == "PAD_BACK")                                 { outPadOn |= kPadBitBack; continue; }

        for (const auto& pt : kPadTokens) {
            if (tok == pt.name) {
                outPadOn |= pt.mask;
                matched = true;
                break;
            }
        }
        if (matched) continue;

        // cPlayerCommandController aliases
        for (const auto& ct : kCmdTokens) {
            if (tok == ct.name) {
                outCmdButtons |= (1ULL << ct.bit);
                extras.hasExplicitCmd = true;
                matched = true;
                break;
            }
        }
        if (matched) continue;

        // Raw B00..B45 cmd bit
        if (tok.size() >= 2U && tok[0] == 'B' && std::isdigit(static_cast<unsigned char>(tok[1]))) {
            std::uint32_t bitVal = 0U;
            if (ParseStrictU32Base10(tok.substr(1U), bitVal) && bitVal < 46U) {
                outCmdButtons |= (1ULL << bitVal);
                extras.hasExplicitCmd = true;
                continue;
            }
        }

        // Unknown token
        return false;
    }

    return true;
}

bool ParseSubTokensInStickColumn(const std::string& col,
                                 bool isRightCol,
                                 float& stickX,
                                 float& stickY,
                                 float& stickMag,
                                 ParsedLineExtras& extras) {
    stickX = 0.0f;
    stickY = 0.0f;
    stickMag = 0.0f;

    std::size_t i = 0U;
    while (i < col.size()) {
        while (i < col.size() && std::isspace(static_cast<unsigned char>(col[i]))) ++i;
        if (i >= col.size()) break;
        std::size_t j = i;
        while (j < col.size() && !std::isspace(static_cast<unsigned char>(col[j]))) ++j;
        const std::string tok = col.substr(i, j - i);
        const std::string up  = ToUpper(tok);
        i = j;

        if (up == "=") continue;
        if (up.rfind("T(", 0U) == 0U) {
            if (!ParsePairFloats(up, extras.lt, extras.rt)) return false;
            extras.hasExplicitTrg = true;
            continue;
        }
        if (up.rfind("CL(", 0U) == 0U) {
            if (!ParsePairFloats(up, extras.clx, extras.cly)) return false;
            extras.hasExplicitCL = true;
            continue;
        }
        if (up.rfind("CR(", 0U) == 0U) {
            if (!ParsePairFloats(up, extras.crx, extras.cry)) return false;
            extras.hasExplicitCR = true;
            continue;
        }
        if (up.rfind("P1L(", 0U) == 0U) {
            if (!ParsePairFloats(up, extras.p1lx, extras.p1ly)) return false;
            extras.hasExplicitP1L = true;
            continue;
        }
        if (up.rfind("P1R(", 0U) == 0U) {
            if (!ParsePairFloats(up, extras.p1rx, extras.p1ry)) return false;
            extras.hasExplicitP1R = true;
            continue;
        }
        if (up.rfind("P1T(", 0U) == 0U) {
            if (!ParsePairFloats(up, extras.p1lt, extras.p1rt)) return false;
            extras.hasExplicitP1T = true;
            continue;
        }
        if (up.rfind("LM(", 0U) == 0U) {
            if (!ParseSingleFloat(up, extras.lMagOverride)) return false;
            extras.hasExplicitLM = true;
            continue;
        }
        if (up.rfind("RM(", 0U) == 0U) {
            if (!ParseSingleFloat(up, extras.rMagOverride)) return false;
            extras.hasExplicitRM = true;
            continue;
        }
        if (up.rfind("P1LM(", 0U) == 0U) {
            if (!ParseSingleFloat(up, extras.p1LMagOverride)) return false;
            extras.hasExplicitP1LM = true;
            continue;
        }
        if (up.rfind("P1RM(", 0U) == 0U) {
            if (!ParseSingleFloat(up, extras.p1RMagOverride)) return false;
            extras.hasExplicitP1RM = true;
            continue;
        }
        bool present = false;
        float x = 0.0f, y = 0.0f, m = 0.0f;
        if (!ParseStickSpec(tok, x, y, m, present)) {
            return false;
        }
        if (present || (!isRightCol && up == "L(0,0)") || (isRightCol && up == "R(0,0)")) {
            stickX   = x;
            stickY   = y;
            stickMag = m;
        }
    }
    return true;
}

} // namespace tas::tape_detail
