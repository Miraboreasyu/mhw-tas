#include "tas_tape.h"
#include "tas_telemetry.h"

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

namespace tas {
namespace {

constexpr double       kPi                = 3.14159265358979323846;
constexpr std::int64_t kMaxMtasFileBytes  = 64LL * 1024LL * 1024LL; // 64 MB cap for .mtas text files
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

inline float CanonZero(float v) noexcept {
    return (v == 0.0f) ? 0.0f : v;
}

inline float ComputeMag(float x, float y) noexcept {
    const float m = std::sqrt(x * x + y * y);
    return (m > 1.0f) ? 1.0f : m;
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

bool WriteAndCloseChecked(FILE* f, const void* data, std::size_t len) noexcept {
    bool ok = (len == 0U) || (std::fwrite(data, 1U, len, f) == len);
    if (ok && std::fflush(f) != 0) ok = false;
    if (ok && std::ferror(f) != 0) ok = false;
    if (std::fclose(f) != 0) ok = false;
    return ok;
}

bool WriteFileAtomic(const char* finalPath, const void* data, std::size_t len, std::string* outErr) {
    if (!finalPath || finalPath[0] == '\0') {
        if (outErr) *outErr = "Empty output path";
        return false;
    }
    const DWORD tid = ::GetCurrentThreadId();
    const std::uint64_t seq = g_tmpFileSeq.fetch_add(1ULL, std::memory_order_relaxed) + 1ULL;
    char suffix[64]{};
    std::snprintf(suffix, sizeof(suffix), ".tmp.%lu.%llu",
                  static_cast<unsigned long>(tid),
                  static_cast<unsigned long long>(seq));
    const std::string tmpPath = std::string(finalPath) + suffix;

    FILE* f = nullptr;
    if (fopen_s(&f, tmpPath.c_str(), "wb") != 0 || !f) {
        if (fopen_s(&f, finalPath, "wb") != 0 || !f) {
            if (outErr) *outErr = std::string("Failed to open for writing: ") + finalPath;
            return false;
        }
        const bool ok = WriteAndCloseChecked(f, data, len);
        if (!ok && outErr) *outErr = std::string("Write/flush failed: ") + finalPath;
        return ok;
    }

    const bool wroteOk = WriteAndCloseChecked(f, data, len);
    if (!wroteOk) {
        ::DeleteFileA(tmpPath.c_str());
        if (outErr) *outErr = std::string("Write/flush failed on temp file: ") + tmpPath;
        return false;
    }

    if (!::MoveFileExA(tmpPath.c_str(), finalPath, MOVEFILE_REPLACE_EXISTING)) {
        FILE* dst = nullptr;
        if (fopen_s(&dst, finalPath, "wb") == 0 && dst) {
            const bool ok = WriteAndCloseChecked(dst, data, len);
            ::DeleteFileA(tmpPath.c_str());
            if (!ok && outErr) *outErr = std::string("Fallback write/flush failed: ") + finalPath;
            return ok;
        }
        ::DeleteFileA(tmpPath.c_str());
        if (outErr) *outErr = std::string("MoveFileExA failed: ") + finalPath;
        return false;
    }
    return true;
}

bool ReadFileAll(const char* path, std::string& outBytes, std::string* outErr, std::int64_t maxBytes = kMaxMtasFileBytes) {
    outBytes.clear();
    if (!path || path[0] == '\0') {
        if (outErr) *outErr = "Empty input path";
        return false;
    }
    FILE* f = nullptr;
    if (fopen_s(&f, path, "rb") != 0 || !f) {
        if (outErr) *outErr = std::string("Failed to open: ") + path;
        return false;
    }
    if (_fseeki64(f, 0LL, SEEK_END) != 0) {
        std::fclose(f);
        if (outErr) *outErr = "fseek failed";
        return false;
    }
    const std::int64_t sz = _ftelli64(f);
    if (sz < 0LL) {
        std::fclose(f);
        if (outErr) *outErr = "ftell failed";
        return false;
    }
    if (sz > maxBytes) {
        std::fclose(f);
        if (outErr) {
            char buf[96]{};
            std::snprintf(buf, sizeof(buf), "File exceeds max size limit (%lld > %lld bytes)",
                          static_cast<long long>(sz), static_cast<long long>(maxBytes));
            *outErr = buf;
        }
        return false;
    }
    if (_fseeki64(f, 0LL, SEEK_SET) != 0) {
        std::fclose(f);
        if (outErr) *outErr = "fseek rewind failed";
        return false;
    }
    const std::size_t uSize = static_cast<std::size_t>(sz);
    outBytes.resize(uSize);
    if (uSize > 0U) {
        const std::size_t rd = std::fread(&outBytes[0], 1U, uSize, f);
        if (rd != uSize || std::ferror(f) != 0) {
            std::fclose(f);
            outBytes.clear();
            if (outErr) *outErr = "Short read";
            return false;
        }
    }
    std::fclose(f);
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

void ParseHexQuad(const std::string& val,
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
        *out[i] = static_cast<std::uint32_t>(std::strtoul(part.c_str(), nullptr, 0));
        if (comma == std::string::npos) break;
        pos = comma + 1U;
    }
}

void ParseHexU32List16(const std::string& val, std::uint32_t out[16]) {
    std::memset(out, 0, sizeof(std::uint32_t) * 16U);
    if (val == "0") return;
    std::size_t pos = 0U;
    for (int i = 0; i < 16 && pos <= val.size(); ++i) {
        const std::size_t comma = val.find(',', pos);
        const std::string part = (comma == std::string::npos) ? val.substr(pos) : val.substr(pos, comma - pos);
        out[i] = static_cast<std::uint32_t>(std::strtoul(part.c_str(), nullptr, 16));
        if (comma == std::string::npos) break;
        pos = comma + 1U;
    }
}

void ParseHexU64Quad(const std::string& val,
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
        *out[i] = std::strtoull(part.c_str(), nullptr, 16);
        if (comma == std::string::npos) break;
        pos = comma + 1U;
    }
}

void ParseMouseBlock5(const std::string& val,
                      std::int32_t&  wheel,
                      std::uint32_t& on,
                      std::uint32_t& trg,
                      std::uint32_t& rel,
                      std::uint32_t& rep) {
    wheel = 0;
    on = trg = rel = rep = 0U;
    if (val == "0") return;
    std::size_t pos = 0U;
    for (int i = 0; i < 5 && pos <= val.size(); ++i) {
        const std::size_t comma = val.find(',', pos);
        const std::string part = (comma == std::string::npos) ? val.substr(pos) : val.substr(pos, comma - pos);
        if (i == 0) {
            wheel = static_cast<std::int32_t>(std::strtol(part.c_str(), nullptr, 10));
        } else {
            const auto u = static_cast<std::uint32_t>(std::strtoul(part.c_str(), nullptr, 16));
            if (i == 1) on = u;
            else if (i == 2) trg = u;
            else if (i == 3) rel = u;
            else if (i == 4) rep = u;
        }
        if (comma == std::string::npos) break;
        pos = comma + 1U;
    }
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
            const unsigned long long v = std::strtoull(tok.c_str() + 4, nullptr, 0);
            outCmdButtons |= (v & kCmdBitMaskAll);
            extras.hasExplicitCmd = true;
            continue;
        }
        if (tok.rfind("P0:", 0U) == 0U) {
            ParseHexQuad(tok.substr(3U), extras.p0On, extras.p0Trg, extras.p0Rel, extras.p0Rep);
            extras.hasExplicitP0 = true;
            continue;
        }
        if (tok.rfind("P1:", 0U) == 0U) {
            ParseHexQuad(tok.substr(3U), extras.p1On, extras.p1Trg, extras.p1Rel, extras.p1Rep);
            extras.hasExplicitP1 = true;
            continue;
        }
        if (tok.rfind("KBM:", 0U) == 0U) {
            std::uint32_t a = 0U, b = 0U, c = 0U, d = 0U;
            ParseHexQuad(tok.substr(4U), a, b, c, d);
            extras.kbmOn  = static_cast<std::uint16_t>(a & 0xFFFFU);
            extras.kbmTrg = static_cast<std::uint16_t>(b & 0xFFFFU);
            extras.kbmRel = static_cast<std::uint16_t>(c & 0xFFFFU);
            extras.kbmRep = static_cast<std::uint16_t>(d & 0xFFFFU);
            extras.hasExplicitKbm = true;
            continue;
        }
        if (tok.rfind("KBPL:", 0U) == 0U) {
            std::uint32_t w[16]{};
            ParseHexU32List16(tok.substr(5U), w);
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
            ParseHexU64Quad(tok.substr(5U), extras.kbm.uiOn, extras.kbm.uiTrig, extras.kbm.uiRel, extras.kbm.uiRep);
            extras.hasExplicitKbUi = true;
            continue;
        }
        if (tok.rfind("DEV:", 0U) == 0U) {
            extras.activeDevice   = static_cast<std::uint8_t>(std::strtoul(tok.c_str() + 4, nullptr, 0) & 0xFFU);
            extras.hasExplicitDev = true;
            continue;
        }
        if (tok.rfind("MPL:", 0U) == 0U) {
            ParseMouseBlock5(tok.substr(4U), extras.mouse.plWheel, extras.mouse.plOn,
                             extras.mouse.plTrig, extras.mouse.plRel, extras.mouse.plRep);
            extras.hasExplicitMPl = true;
            continue;
        }
        if (tok.rfind("MUI:", 0U) == 0U) {
            ParseMouseBlock5(tok.substr(4U), extras.mouse.uiWheel, extras.mouse.uiOn,
                             extras.mouse.uiTrig, extras.mouse.uiRel, extras.mouse.uiRep);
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
            const int bit = std::atoi(tok.c_str() + 1);
            if (bit >= 0 && bit < 46) {
                outCmdButtons |= (1ULL << bit);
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

} // namespace

bool SerializeTapeMtas(const PagedFrameBuffer& frames,
                       const TasTapeMeta& meta,
                       const std::vector<TasTapeMarker>& markers,
                       std::string& outText,
                       std::string* outErr) {
    (void)outErr;
    const std::uint32_t total = frames.size();
    outText.clear();
    outText.reserve(2048U + static_cast<std::size_t>(total) * 16U);

    AppendFmt(outText, "# MHW:I 15.23 TAS Tape (.mtas v1)\n");
    AppendFmt(outText, "[meta]\n");
    AppendFmt(outText, "format_version = %u\n", meta.formatVersion ? meta.formatVersion : 1U);
    AppendFmt(outText, "game_build = %s\n", QuoteString(meta.gameBuild.empty() ? "15.23-15539686" : meta.gameBuild).c_str());
    AppendFmt(outText, "quest_id = %u\n", meta.questId);
    const float safeFps = (std::isfinite(meta.fps) && meta.fps > 0.0f) ? meta.fps : 60.0f;
    AppendFmt(outText, "fps = %.4f\n", static_cast<double>(safeFps));
    AppendFmt(outText, "total_frames = %u\n", total);
    AppendFmt(outText, "rerecords = %u\n", meta.rerecords);
    AppendFmt(outText, "branch = %s\n", QuoteString(meta.branch.empty() ? "main" : meta.branch).c_str());
    if (!meta.parentBranch.empty()) {
        AppendFmt(outText, "parent_branch = %s\n", QuoteString(meta.parentBranch).c_str());
    }
    const std::int32_t clampedPage = (meta.shortcutPage >= 0 && meta.shortcutPage < 4) ? meta.shortcutPage : 0;
    AppendFmt(outText, "shortcut_page = %d\n", clampedPage);
    AppendFmt(outText, "active_device = %u\n", static_cast<unsigned>(meta.initialActiveDevice != 0U ? 1U : 0U));
    if (IsEarlyCtrlF0Anchor(meta.f0Anchor)) {
        AppendFmt(outText, "f0_anchor = \"ctrl\"\n");
    }

    AppendFmt(outText, "\n[betterinq]\n");
    AppendFmt(outText, "set_id = %d\n", meta.biqSetId);
    AppendFmt(outText, "set_name = %s\n", QuoteString(meta.biqSetName).c_str());
    if (meta.biqEquip > 0) {
        AppendFmt(outText, "equip = %d\n", meta.biqEquip);
    }
    if (meta.biqItemStore > 0) {
        AppendFmt(outText, "item_store = %d\n", meta.biqItemStore);
    }
    AppendFmt(outText, "food_id = %d\n", meta.biqFoodId);
    if (!meta.biqFoodName.empty()) {
        AppendFmt(outText, "food_name = %s\n", QuoteString(meta.biqFoodName).c_str());
    }
    AppendFmt(outText, "palico_deploy = %s\n", meta.biqPalicoDeploy ? "true" : "false");

    AppendFmt(outText, "\n[rng]\n");
    if (meta.hasRngMasterSeed || meta.rngMasterSeed != 0ULL) {
        AppendFmt(outText, "master_seed = 0x%016llX\n", static_cast<unsigned long long>(meta.rngMasterSeed));
    }
    AppendFmt(outText, "thk_preset = %s\n", QuoteString(meta.rngThkPreset).c_str());
    if (!meta.rngThkPresetSha256.empty()) {
        AppendFmt(outText, "thk_preset_sha256 = %s\n", QuoteString(meta.rngThkPresetSha256).c_str());
    }
    if (!meta.rngThkDisabledTags.empty()) {
        AppendFmt(outText, "thk_disabled_tags = %s\n", QuoteString(meta.rngThkDisabledTags).c_str());
    }
    for (const auto& cmd : meta.rngThkCustomCmds) {
        if (!cmd.empty()) {
            AppendFmt(outText, "thk_custom_cmd = %s\n", QuoteString(cmd).c_str());
        }
    }
    AppendFmt(outText, "crit_mode = %s\n", QuoteString(meta.rngCritMode).c_str());
    AppendFmt(outText, "crit_rate = %s\n", QuoteString(meta.rngCritRate.empty() ? "auto" : meta.rngCritRate).c_str());
    if (!meta.rngSweetspotMode.empty() && ToLower(Trim(meta.rngSweetspotMode)) != "vanilla") {
        AppendFmt(outText, "sweetspot_mode = %s\n", QuoteString(meta.rngSweetspotMode).c_str());
    }

    if (!meta.rngThkPresetBody.empty()) {
        AppendFmt(outText, "\n[thk_preset_body]\n");
        const std::string& body = meta.rngThkPresetBody;
        std::size_t bpos = 0U;
        for (;;) {
            const std::size_t bnl = body.find('\n', bpos);
            const std::size_t end = (bnl == std::string::npos) ? body.size() : bnl;
            if (end == bpos) {
                outText += "|\n";
            } else {
                outText += "| ";
                outText.append(body.data() + bpos, end - bpos);
                outText.push_back('\n');
            }
            if (bnl == std::string::npos) break;
            bpos = bnl + 1U;
        }
    }

    AppendFmt(outText, "\n[markers]\n");
    for (const auto& m : markers) {
        AppendFmt(outText, "%-5u = %s\n", m.frame, QuoteString(m.name).c_str());
    }

    AppendFmt(outText, "\n[inputs]\n");
    AppendFmt(outText, "# <dur> | <buttons+F1..F4+K1..K8> | <L-stick> | <R-stick> | <camera>\n");

    std::uint32_t prevPad0On   = 0U;
    std::uint32_t prevPad1On   = 0U;
    std::uint16_t prevHotbarOn = 0U;

    std::uint32_t idx = 0U;
    while (idx < total) {
        const TasFrame& first = frames[idx];

        // 1. Exact bit-identical RLE run (0-ULP float equality; no lossy CAM-> approximation on save!)
        std::uint32_t runLen = 1U;
        while (idx + runLen < total && TasFrameBitExactEqual(first, frames[idx + runLen])) {
            ++runLen;
        }

        const std::string btnCol = FormatButtonsColumn(first, prevPad0On, prevPad1On, prevHotbarOn);

        // L-stick column (0-ULP bit-exact IEEE-754 float round-trip via %.9g)
        std::string lCol;
        if (FloatBitsExactEqual(first.pad[0].lx, 0.0f) && FloatBitsExactEqual(first.pad[0].ly, 0.0f)) {
            lCol = "L(0,0)";
        } else {
            AppendFmt(lCol, "L(%.9g,%.9g)",
                      static_cast<double>(CanonZero(first.pad[0].lx)),
                      static_cast<double>(CanonZero(first.pad[0].ly)));
        }
        const float defP0LMag = ComputeMag(first.pad[0].lx, first.pad[0].ly);
        if (!FloatBitsExactEqual(first.pad[0].lMag, defP0LMag)) {
            AppendFmt(lCol, " LM(%.9g)", static_cast<double>(CanonZero(first.pad[0].lMag)));
        }
        if (!FloatBitsExactEqual(first.cmdLx, first.pad[0].lx) ||
            !FloatBitsExactEqual(first.cmdLy, first.pad[0].ly)) {
            AppendFmt(lCol, " CL(%.9g,%.9g)",
                      static_cast<double>(CanonZero(first.cmdLx)),
                      static_cast<double>(CanonZero(first.cmdLy)));
        }

        // R-stick column (+ triggers & optional cmd/pad1 extras, all bit-exact via %.9g)
        std::string rCol;
        if (FloatBitsExactEqual(first.pad[0].rx, 0.0f) && FloatBitsExactEqual(first.pad[0].ry, 0.0f)) {
            rCol = "=";
        } else {
            AppendFmt(rCol, "R(%.9g,%.9g)",
                      static_cast<double>(CanonZero(first.pad[0].rx)),
                      static_cast<double>(CanonZero(first.pad[0].ry)));
        }
        const float defP0RMag = ComputeMag(first.pad[0].rx, first.pad[0].ry);
        if (!FloatBitsExactEqual(first.pad[0].rMag, defP0RMag)) {
            AppendFmt(rCol, " RM(%.9g)", static_cast<double>(CanonZero(first.pad[0].rMag)));
        }
        const float defLt = ((first.pad[0].on & kPadBitLT) != 0U) ? 1.0f : 0.0f;
        const float defRt = ((first.pad[0].on & kPadBitRT) != 0U) ? 1.0f : 0.0f;
        if (!FloatBitsExactEqual(first.pad[0].lt, defLt) || !FloatBitsExactEqual(first.pad[0].rt, defRt)) {
            AppendFmt(rCol, " T(%.9g,%.9g)",
                      static_cast<double>(CanonZero(first.pad[0].lt)),
                      static_cast<double>(CanonZero(first.pad[0].rt)));
        }
        if (!FloatBitsExactEqual(first.cmdRx, first.pad[0].rx) ||
            !FloatBitsExactEqual(first.cmdRy, first.pad[0].ry)) {
            AppendFmt(rCol, " CR(%.9g,%.9g)",
                      static_cast<double>(CanonZero(first.cmdRx)),
                      static_cast<double>(CanonZero(first.cmdRy)));
        }
        const bool p1LDiff = !FloatBitsExactEqual(first.pad[1].lx, first.pad[0].lx) ||
                             !FloatBitsExactEqual(first.pad[1].ly, first.pad[0].ly);
        if (p1LDiff) {
            AppendFmt(rCol, " P1L(%.9g,%.9g)",
                      static_cast<double>(CanonZero(first.pad[1].lx)),
                      static_cast<double>(CanonZero(first.pad[1].ly)));
        }
        const float defP1LMag = p1LDiff ? ComputeMag(first.pad[1].lx, first.pad[1].ly) : first.pad[0].lMag;
        if (!FloatBitsExactEqual(first.pad[1].lMag, defP1LMag)) {
            AppendFmt(rCol, " P1LM(%.9g)", static_cast<double>(CanonZero(first.pad[1].lMag)));
        }
        const bool p1RDiff = !FloatBitsExactEqual(first.pad[1].rx, first.pad[0].rx) ||
                             !FloatBitsExactEqual(first.pad[1].ry, first.pad[0].ry);
        if (p1RDiff) {
            AppendFmt(rCol, " P1R(%.9g,%.9g)",
                      static_cast<double>(CanonZero(first.pad[1].rx)),
                      static_cast<double>(CanonZero(first.pad[1].ry)));
        }
        const float defP1RMag = p1RDiff ? ComputeMag(first.pad[1].rx, first.pad[1].ry) : first.pad[0].rMag;
        if (!FloatBitsExactEqual(first.pad[1].rMag, defP1RMag)) {
            AppendFmt(rCol, " P1RM(%.9g)", static_cast<double>(CanonZero(first.pad[1].rMag)));
        }
        if (!FloatBitsExactEqual(first.pad[1].lt, first.pad[0].lt) ||
            !FloatBitsExactEqual(first.pad[1].rt, first.pad[0].rt)) {
            AppendFmt(rCol, " P1T(%.9g,%.9g)",
                      static_cast<double>(CanonZero(first.pad[1].lt)),
                      static_cast<double>(CanonZero(first.pad[1].rt)));
        }

        // Camera column (bit-exact IEEE-754 float round-trip via %.9g)
        const TasFrame& last = frames[idx + runLen - 1U];
        std::string camCol;
        if (first.hasCamOverride == 0U) {
            camCol = "=";
        } else {
            AppendFmt(camCol, "CAM(%.9g, %.9g)",
                      static_cast<double>(CanonZero(first.camPitch)),
                      static_cast<double>(CanonZero(first.camYaw)));
        }

        AppendFmt(outText, "%5u | %-16s | %-18s | %-10s | %s\n",
                  runLen, btnCol.c_str(), lCol.c_str(), rCol.c_str(), camCol.c_str());

        prevPad0On   = last.pad[0].on;
        prevPad1On   = last.pad[1].on;
        prevHotbarOn = last.kbmHotbarOn;
        idx += runLen;
    }

    return true;
}

namespace {

bool ParseTapeMtasImpl(const std::string& text,
                       PagedFrameBuffer* outFrames,
                       TasTapeMeta& outMeta,
                       std::vector<TasTapeMarker>& outMarkers,
                       bool headerOnly,
                       std::string* outErr) {
    // Parse transactionally into temporary containers; commit to outputs ONLY on full success.
    PagedFrameBuffer tmpFrames;
    TasTapeMeta tmpMeta{};
    std::vector<TasTapeMarker> tmpMarkers;

    enum class Section { None, Meta, BetterInq, Rng, ThkPresetBody, Markers, Inputs };
    Section sec = Section::None;
    std::vector<std::string> tmpThkBodyLines;
    bool hasThkBody = false;

    std::uint32_t prevPad0On   = 0U;
    std::uint32_t prevPad1On   = 0U;
    std::uint16_t prevHotbarOn = 0U;
    float         prevCamPitch = 0.0f;
    float         prevCamYaw   = 0.0f;

    std::size_t pos = 0U;
    std::uint32_t lineNum = 0U;
    while (pos <= text.size()) {
        std::size_t nl = text.find('\n', pos);
        if (nl == std::string::npos) nl = text.size();
        std::string line = text.substr(pos, nl - pos);
        pos = nl + 1U;
        ++lineNum;

        // Strip UTF-8 BOM on line 1 if present
        if (lineNum == 1U && line.size() >= 3U &&
            static_cast<unsigned char>(line[0]) == 0xEFU &&
            static_cast<unsigned char>(line[1]) == 0xBBU &&
            static_cast<unsigned char>(line[2]) == 0xBFU) {
            line.erase(0U, 3U);
        }

        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }

        // Preserve verbatim `| ` / `|` prefixed UTF-8 lines inside `[thk_preset_body]`
        // BEFORE comment stripping or trimming so `# comments`, whitespace, and
        // nested `[meta]`/`[rule]`/`[context]` headers survive bit-exact for SHA-256!
        if (sec == Section::ThkPresetBody && !line.empty() && line[0] == '|') {
            hasThkBody = true;
            if (line.size() >= 2U && line[1] == ' ') {
                tmpThkBodyLines.push_back(line.substr(2U));
            } else {
                tmpThkBodyLines.push_back(line.substr(1U));
            }
            continue;
        }

        line = Trim(StripCommentOutsideQuotes(line));
        if (line.empty()) continue;

        if (line.front() == '[' && line.back() == ']') {
            const std::string name = ToLower(Trim(line.substr(1U, line.size() - 2U)));
            if (name == "meta")                 sec = Section::Meta;
            else if (name == "betterinq")       sec = Section::BetterInq;
            else if (name == "rng")             sec = Section::Rng;
            else if (name == "thk_preset_body") sec = Section::ThkPresetBody;
            else if (name == "markers")         sec = Section::Markers;
            else if (name == "inputs") {
                if (headerOnly) break;
                sec = Section::Inputs;
            }
            else                                sec = Section::None;
            continue;
        }

        if (sec == Section::Meta || sec == Section::BetterInq || sec == Section::Rng || sec == Section::Markers) {
            const std::size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string key = Trim(line.substr(0U, eq));
            const std::string val = Trim(line.substr(eq + 1U));
            const std::string keyLow = ToLower(key);

            if (sec == Section::Meta) {
                std::uint32_t u32 = 0U;
                std::int32_t  i32 = 0;
                if (keyLow == "format_version") {
                    if (ParseStrictU32Base10(val, u32)) tmpMeta.formatVersion = u32;
                } else if (keyLow == "game_build") {
                    tmpMeta.gameBuild = Unquote(val);
                } else if (keyLow == "quest_id") {
                    if (ParseStrictU32Base10(val, u32)) tmpMeta.questId = u32;
                } else if (keyLow == "fps") {
                    float fpsVal = 0.0f;
                    if (!ParseFiniteFloat(val, fpsVal) || !(fpsVal > 0.0f)) {
                        if (outErr) {
                            char buf[128]{};
                            std::snprintf(buf, sizeof(buf), "Line %u: invalid [meta] fps '%s'", lineNum, val.c_str());
                            *outErr = buf;
                        }
                        return false;
                    }
                    tmpMeta.fps = fpsVal;
                } else if (keyLow == "total_frames") {
                    if (ParseStrictU32Base10(val, u32)) tmpMeta.totalFrames = u32;
                } else if (keyLow == "rerecords") {
                    if (ParseStrictU32Base10(val, u32)) tmpMeta.rerecords = u32;
                } else if (keyLow == "branch") {
                    tmpMeta.branch = Unquote(val);
                } else if (keyLow == "parent_branch") {
                    tmpMeta.parentBranch = Unquote(val);
                } else if (keyLow == "shortcut_page" || keyLow == "@shortcut_page") {
                    tmpMeta.shortcutPage = (ParseStrictI32Base10(val, i32) && i32 >= 0 && i32 < 4) ? i32 : 0;
                } else if (keyLow == "active_device" || keyLow == "@active_device") {
                    tmpMeta.initialActiveDevice = (ParseStrictU32Base10(val, u32) && u32 != 0U) ? 1U : 0U;
                } else if (keyLow == "f0_anchor") {
                    const std::string anchorLow = ToLower(Trim(Unquote(val)));
                    if (anchorLow == "ctrl" || anchorLow == "early_ctrl" || anchorLow == "early") {
                        tmpMeta.f0Anchor = "ctrl";
                    } else {
                        tmpMeta.f0Anchor = "post_load";
                    }
                }
            } else if (sec == Section::BetterInq) {
                std::int32_t i32 = 0;
                if (keyLow == "set_id") {
                    if (ParseStrictI32Base10(val, i32)) tmpMeta.biqSetId = i32;
                } else if (keyLow == "set_name") {
                    tmpMeta.biqSetName = Unquote(val);
                } else if (keyLow == "equip" || keyLow == "equip_id") {
                    if (ParseStrictI32Base10(val, i32) && i32 >= 0) tmpMeta.biqEquip = i32;
                } else if (keyLow == "item_store" || keyLow == "item_id") {
                    if (ParseStrictI32Base10(val, i32) && i32 >= 0) tmpMeta.biqItemStore = i32;
                } else if (keyLow == "food_id") {
                    if (ParseStrictI32Base10(val, i32)) tmpMeta.biqFoodId = i32;
                } else if (keyLow == "food_name") {
                    tmpMeta.biqFoodName = Unquote(val);
                } else if (keyLow == "palico_deploy") {
                    const std::string v = ToLower(Unquote(val));
                    tmpMeta.biqPalicoDeploy = (v == "true" || v == "1" || v == "yes");
                }
            } else if (sec == Section::Rng) {
                std::uint64_t u64 = 0ULL;
                if (keyLow == "master_seed") {
                    if (ParseStrictU64Auto(val, u64)) {
                        tmpMeta.rngMasterSeed    = u64;
                        tmpMeta.hasRngMasterSeed = true;
                    }
                } else if (keyLow == "thk_preset") {
                    tmpMeta.rngThkPreset = Unquote(val);
                } else if (keyLow == "thk_preset_sha256") {
                    tmpMeta.rngThkPresetSha256 = Unquote(val);
                } else if (keyLow == "thk_disabled_tags") {
                    tmpMeta.rngThkDisabledTags = Unquote(val);
                } else if (keyLow == "thk_custom_cmd") {
                    const std::string cmd = Unquote(val);
                    if (!cmd.empty()) {
                        tmpMeta.rngThkCustomCmds.push_back(cmd);
                    }
                } else if (keyLow == "crit_mode") {
                    tmpMeta.rngCritMode = Unquote(val);
                } else if (keyLow == "crit_rate") {
                    tmpMeta.rngCritRate = Unquote(val);
                } else if (keyLow == "sweetspot_mode") {
                    const std::string sm = Unquote(val);
                    tmpMeta.rngSweetspotMode = sm.empty() ? "vanilla" : sm;
                }
            } else if (sec == Section::Markers) {
                TasTapeMarker m{};
                if (!ParseStrictU32Base10(key, m.frame)) {
                    if (outErr) {
                        char buf[128]{};
                        std::snprintf(buf, sizeof(buf), "Line %u: invalid marker frame '%s'", lineNum, key.c_str());
                        *outErr = buf;
                    }
                    return false;
                }
                m.name = Unquote(val);
                tmpMarkers.push_back(std::move(m));
            }
            continue;
        }

        if (sec == Section::Inputs) {
            const std::vector<std::string> cols = SplitPipe(line);
            if (cols.size() < 5U) {
                if (outErr) {
                    char buf[128]{};
                    std::snprintf(buf, sizeof(buf), "Line %u: expected 5 pipe-separated columns", lineNum);
                    *outErr = buf;
                }
                return false;
            }

            std::uint32_t dur = 0U;
            const std::uint32_t remaining = PagedFrameBuffer::kMaxFrames - tmpFrames.size();
            if (!ParseStrictU32Base10(cols[0], dur) || dur == 0U || dur > remaining) {
                if (outErr) {
                    char buf[160]{};
                    std::snprintf(buf, sizeof(buf), "Line %u: invalid or overflowing duration '%s'", lineNum, cols[0].c_str());
                    *outErr = buf;
                }
                return false;
            }

            std::uint32_t padOn = 0U;
            std::uint64_t cmdBtns = 0ULL;
            std::uint16_t hotbarOn = 0U;
            ParsedLineExtras extras{};
            if (!ParseButtonsSpec(cols[1], padOn, cmdBtns, hotbarOn, extras)) {
                if (outErr) {
                    char buf[160]{};
                    std::snprintf(buf, sizeof(buf), "Line %u: invalid button token in '%s'", lineNum, cols[1].c_str());
                    *outErr = buf;
                }
                return false;
            }

            float lx = 0.0f, ly = 0.0f, lMag = 0.0f;
            float rx = 0.0f, ry = 0.0f, rMag = 0.0f;
            if (!ParseSubTokensInStickColumn(cols[2], false, lx, ly, lMag, extras)) {
                if (outErr) {
                    char buf[160]{};
                    std::snprintf(buf, sizeof(buf), "Line %u: invalid left-stick/trigger token in '%s'", lineNum, cols[2].c_str());
                    *outErr = buf;
                }
                return false;
            }
            if (!ParseSubTokensInStickColumn(cols[3], true, rx, ry, rMag, extras)) {
                if (outErr) {
                    char buf[160]{};
                    std::snprintf(buf, sizeof(buf), "Line %u: invalid right-stick/trigger token in '%s'", lineNum, cols[3].c_str());
                    *outErr = buf;
                }
                return false;
            }

            const std::string camStr = Trim(cols[4]);
            const std::string camUp  = ToUpper(camStr);
            bool  hasCam   = false;
            bool  camLerp  = false;
            float camPitch = 0.0f;
            float camYaw   = 0.0f;
            if (camUp == "=" || camUp.empty()) {
                hasCam = false;
            } else if (camUp.rfind("CAM->", 0U) == 0U) {
                if (!ParsePairFloats(camUp, camPitch, camYaw)) {
                    if (outErr) {
                        char buf[128]{};
                        std::snprintf(buf, sizeof(buf), "Line %u: invalid CAM->(pitch,yaw)", lineNum);
                        *outErr = buf;
                    }
                    return false;
                }
                hasCam  = true;
                camLerp = true;
            } else if (camUp.rfind("CAM(", 0U) == 0U) {
                if (!ParsePairFloats(camUp, camPitch, camYaw)) {
                    if (outErr) {
                        char buf[128]{};
                        std::snprintf(buf, sizeof(buf), "Line %u: invalid CAM(pitch,yaw)", lineNum);
                        *outErr = buf;
                    }
                    return false;
                }
                hasCam  = true;
                camLerp = false;
            } else {
                if (outErr) {
                    char buf[128]{};
                    std::snprintf(buf, sizeof(buf), "Line %u: unrecognized camera spec '%s'", lineNum, camStr.c_str());
                    *outErr = buf;
                }
                return false;
            }

            const float startPitch = prevCamPitch;
            const float startYaw   = prevCamYaw;

            for (std::uint32_t step = 0U; step < dur; ++step) {
                TasFrame f{};
                const std::uint32_t curP0On = extras.hasExplicitP0 ? extras.p0On : padOn;
                const std::uint32_t curP1On = extras.hasExplicitP1 ? extras.p1On : curP0On;
                const std::uint16_t curKbOn = extras.hasExplicitKbm ? extras.kbmOn : hotbarOn;

                f.pad[0].on   = curP0On;
                f.pad[0].trg  = (extras.hasExplicitP0) ? extras.p0Trg : (curP0On & ~prevPad0On);
                f.pad[0].rel  = (extras.hasExplicitP0) ? extras.p0Rel : ((~curP0On) & prevPad0On);
                f.pad[0].rep  = (extras.hasExplicitP0) ? extras.p0Rep : 0U;
                f.pad[0].lx   = lx;
                f.pad[0].ly   = ly;
                f.pad[0].rx   = rx;
                f.pad[0].ry   = ry;
                f.pad[0].lMag = extras.hasExplicitLM ? extras.lMagOverride : lMag;
                f.pad[0].rMag = extras.hasExplicitRM ? extras.rMagOverride : rMag;
                f.pad[0].lt   = extras.hasExplicitTrg ? extras.lt : (((curP0On & kPadBitLT) != 0U) ? 1.0f : 0.0f);
                f.pad[0].rt   = extras.hasExplicitTrg ? extras.rt : (((curP0On & kPadBitRT) != 0U) ? 1.0f : 0.0f);

                f.pad[1].on   = curP1On;
                f.pad[1].trg  = (extras.hasExplicitP1) ? extras.p1Trg : (curP1On & ~prevPad1On);
                f.pad[1].rel  = (extras.hasExplicitP1) ? extras.p1Rel : ((~curP1On) & prevPad1On);
                f.pad[1].rep  = (extras.hasExplicitP1) ? extras.p1Rep : 0U;
                f.pad[1].lx   = extras.hasExplicitP1L ? extras.p1lx : f.pad[0].lx;
                f.pad[1].ly   = extras.hasExplicitP1L ? extras.p1ly : f.pad[0].ly;
                f.pad[1].lMag = extras.hasExplicitP1LM ? extras.p1LMagOverride
                                : (extras.hasExplicitP1L ? ComputeMag(extras.p1lx, extras.p1ly) : f.pad[0].lMag);
                f.pad[1].rx   = extras.hasExplicitP1R ? extras.p1rx : f.pad[0].rx;
                f.pad[1].ry   = extras.hasExplicitP1R ? extras.p1ry : f.pad[0].ry;
                f.pad[1].rMag = extras.hasExplicitP1RM ? extras.p1RMagOverride
                                : (extras.hasExplicitP1R ? ComputeMag(extras.p1rx, extras.p1ry) : f.pad[0].rMag);
                f.pad[1].lt   = extras.hasExplicitP1T ? extras.p1lt : f.pad[0].lt;
                f.pad[1].rt   = extras.hasExplicitP1T ? extras.p1rt : f.pad[0].rt;

                f.cmdButtons = cmdBtns;
                f.cmdLx      = extras.hasExplicitCL ? extras.clx : lx;
                f.cmdLy      = extras.hasExplicitCL ? extras.cly : ly;
                f.cmdRx      = extras.hasExplicitCR ? extras.crx : rx;
                f.cmdRy      = extras.hasExplicitCR ? extras.cry : ry;

                f.kbmHotbarOn   = curKbOn;
                f.kbmHotbarTrig = extras.hasExplicitKbm ? extras.kbmTrg : static_cast<std::uint16_t>(curKbOn & ~prevHotbarOn);
                f.kbmHotbarRel  = extras.hasExplicitKbm ? extras.kbmRel : static_cast<std::uint16_t>((~curKbOn) & prevHotbarOn);
                f.kbmHotbarRep  = extras.hasExplicitKbm ? extras.kbmRep : 0U;

                f.flags = static_cast<std::uint8_t>(kTasFrameFlagHasPad0 | kTasFrameFlagHasPad1);
                if (extras.hasExplicitCmd || cmdBtns != 0ULL || extras.hasExplicitCL || extras.hasExplicitCR) {
                    f.flags |= kTasFrameFlagHasCmdCtrl;
                }
                if (curKbOn != 0U || f.kbmHotbarTrig != 0U || f.kbmHotbarRel != 0U || f.kbmHotbarRep != 0U) {
                    f.flags |= kTasFrameFlagHasKbm;
                }
                if (extras.hasExplicitKbPl || extras.hasExplicitKbUi || extras.hasExplicitDev) {
                    f.kbm          = extras.kbm;
                    f.activeDevice = extras.activeDevice;
                    f.flags       |= kTasFrameFlagHasKbmFull;
                }
                if (extras.hasExplicitMPl || extras.hasExplicitMUi) {
                    f.mouse  = extras.mouse;
                    f.flags |= kTasFrameFlagHasMouse;
                }

                if (hasCam) {
                    f.hasCamOverride = 1U;
                    f.flags |= kTasFrameFlagHasCam;
                    if (camLerp) {
                        const float t = static_cast<float>(step + 1U) / static_cast<float>(dur);
                        f.camPitch = startPitch + (camPitch - startPitch) * t;
                        f.camYaw   = startYaw   + (camYaw   - startYaw)   * t;
                    } else {
                        f.camPitch = camPitch;
                        f.camYaw   = camYaw;
                    }
                    if (!std::isfinite(f.camPitch) || !std::isfinite(f.camYaw)) {
                        if (outErr) {
                            char buf[128]{};
                            std::snprintf(buf, sizeof(buf), "Line %u: non-finite interpolated camera angle", lineNum);
                            *outErr = buf;
                        }
                        return false;
                    }
                    prevCamPitch = f.camPitch;
                    prevCamYaw   = f.camYaw;
                } else {
                    f.hasCamOverride = 0U;
                }

                if (!tmpFrames.pushBack(f)) {
                    if (outErr) *outErr = "PagedFrameBuffer capacity exceeded";
                    return false;
                }

                prevPad0On   = curP0On;
                prevPad1On   = curP1On;
                prevHotbarOn = curKbOn;
            }
        }
    }

    if (hasThkBody) {
        tmpMeta.rngThkPresetBody.clear();
        for (std::size_t i = 0U; i < tmpThkBodyLines.size(); ++i) {
            if (i > 0U) tmpMeta.rngThkPresetBody.push_back('\n');
            tmpMeta.rngThkPresetBody += tmpThkBodyLines[i];
        }
    }
    if (tmpMeta.rngSweetspotMode.empty()) {
        tmpMeta.rngSweetspotMode = "vanilla";
    }

    if (!headerOnly) {
        tmpMeta.totalFrames = tmpFrames.size();
        if (outFrames) {
            outFrames->swap(tmpFrames);
        }
    }
    outMeta    = std::move(tmpMeta);
    outMarkers = std::move(tmpMarkers);
    return true;
}

} // namespace

bool ParseTapeMtas(const std::string& text,
                   PagedFrameBuffer& outFrames,
                   TasTapeMeta& outMeta,
                   std::vector<TasTapeMarker>& outMarkers,
                   std::string* outErr) {
    return ParseTapeMtasImpl(text, &outFrames, outMeta, outMarkers, false, outErr);
}

bool SaveTapeMtas(const char* path,
                  const PagedFrameBuffer& frames,
                  const TasTapeMeta& meta,
                  const std::vector<TasTapeMarker>& markers,
                  std::string* outErr) {
    std::string text;
    if (!SerializeTapeMtas(frames, meta, markers, text, outErr)) return false;
    return WriteFileAtomic(path, text.data(), text.size(), outErr);
}

bool LoadTapeMtas(const char* path,
                  PagedFrameBuffer& outFrames,
                  TasTapeMeta& outMeta,
                  std::vector<TasTapeMarker>& outMarkers,
                  std::string* outErr) {
    std::string text;
    if (!ReadFileAll(path, text, outErr, kMaxMtasFileBytes)) return false;
    return ParseTapeMtas(text, outFrames, outMeta, outMarkers, outErr);
}

bool LoadTapeMtasHeaderOnly(const char* path,
                            TasTapeMeta& outMeta,
                            std::vector<TasTapeMarker>& outMarkers,
                            std::string* outErr) {
    if (!path || path[0] == '\0') {
        if (outErr) *outErr = "Empty path";
        return false;
    }
    HANDLE h = ::CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (outErr) *outErr = "Failed to open file for header read";
        return false;
    }
    // Read in small chunks until `[inputs]` is seen (cap at 512 KB for header + markers + THK body)
    constexpr std::size_t kMaxHeaderBytes = 512U * 1024U;
    std::string text;
    text.reserve(16384U);
    char buf[8192];
    DWORD got = 0U;
    while (text.size() < kMaxHeaderBytes && ::ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0U) {
        text.append(buf, got);
        if (text.find("[inputs]") != std::string::npos || text.find("[INPUTS]") != std::string::npos) {
            break;
        }
    }
    ::CloseHandle(h);
    return ParseTapeMtasImpl(text, nullptr, outMeta, outMarkers, true, outErr);
}

bool SaveFingerprintsBin(const char* path,
                         const TasDesyncFingerprint* fps,
                         std::size_t count,
                         std::string* outErr) {
    if (count > 0U && !fps) {
        if (outErr) *outErr = "Null fingerprint buffer";
        return false;
    }
    if (count > static_cast<std::size_t>(PagedFrameBuffer::kMaxFrames)) {
        if (outErr) *outErr = "Fingerprint count exceeds PagedFrameBuffer::kMaxFrames";
        return false;
    }
    TasFpBinHeader hdr{};
    hdr.magic     = kFpBinMagic;
    hdr.version   = kFpBinVersion;
    hdr.count     = static_cast<std::uint32_t>(count);
    hdr.entrySize = static_cast<std::uint32_t>(sizeof(TasDesyncFingerprint));

    const std::size_t totalBytes = sizeof(hdr) + count * sizeof(TasDesyncFingerprint);
    std::string buf;
    buf.resize(totalBytes);
    std::memcpy(&buf[0], &hdr, sizeof(hdr));
    if (count > 0U) {
        std::memcpy(&buf[sizeof(hdr)], fps, count * sizeof(TasDesyncFingerprint));
    }
    return WriteFileAtomic(path, buf.data(), buf.size(), outErr);
}

bool LoadFingerprintsBin(const char* path,
                         std::vector<TasDesyncFingerprint>& outFps,
                         std::string* outErr) {
    outFps.clear();
    constexpr std::int64_t kMaxFpBinBytes =
        static_cast<std::int64_t>(sizeof(TasFpBinHeader)) +
        static_cast<std::int64_t>(PagedFrameBuffer::kMaxFrames) * static_cast<std::int64_t>(sizeof(TasDesyncFingerprint));
    std::string raw;
    if (!ReadFileAll(path, raw, outErr, kMaxFpBinBytes)) return false;
    if (raw.size() < sizeof(TasFpBinHeader)) {
        if (outErr) *outErr = "Fingerprint file truncated (< header size)";
        return false;
    }
    TasFpBinHeader hdr{};
    std::memcpy(&hdr, raw.data(), sizeof(hdr));
    if (hdr.magic != kFpBinMagic || hdr.version != kFpBinVersion || hdr.entrySize != sizeof(TasDesyncFingerprint)) {
        if (outErr) *outErr = "Invalid .fp.bin header magic/version/entrySize";
        return false;
    }
    if (hdr.count > PagedFrameBuffer::kMaxFrames) {
        if (outErr) *outErr = "Fingerprint count exceeds PagedFrameBuffer::kMaxFrames";
        return false;
    }
    const std::size_t expectedBytes = sizeof(hdr) + static_cast<std::size_t>(hdr.count) * sizeof(TasDesyncFingerprint);
    if (raw.size() != expectedBytes) {
        if (outErr) *outErr = "Fingerprint file size mismatch";
        return false;
    }
    outFps.resize(hdr.count);
    if (hdr.count > 0U) {
        std::memcpy(outFps.data(), raw.data() + sizeof(hdr), static_cast<std::size_t>(hdr.count) * sizeof(TasDesyncFingerprint));
    }
    return true;
}

TasBatchDiffReport DiffFingerprintSeries(const TasDesyncFingerprint* expected,
                                         std::size_t expectedCount,
                                         const TasDesyncFingerprint* actual,
                                         std::size_t actualCount) {
    TasBatchDiffReport report{};
    report.expectedCount  = static_cast<std::uint32_t>(expectedCount);
    report.actualCount    = static_cast<std::uint32_t>(actualCount);
    const std::size_t cmp = (expectedCount < actualCount) ? expectedCount : actualCount;
    report.comparedFrames = static_cast<std::uint32_t>(cmp);

    for (std::size_t i = 0U; i < cmp; ++i) {
        TasFingerprintDiff diff{};
        if (!CompareFingerprints(expected[i], actual[i], diff)) {
            report.allMatch        = false;
            report.firstDivergeIdx = static_cast<std::uint32_t>(i);
            report.firstDiff       = diff;
            char buf[384]{};
            std::snprintf(buf, sizeof(buf),
                          "DIVERGED at index %u (frame %u) [%s]: %s",
                          report.firstDivergeIdx,
                          diff.frame,
                          DesyncCauseName(diff.cause),
                          diff.message);
            report.summary = buf;
            return report;
        }
    }

    if (expectedCount != actualCount) {
        report.allMatch        = false;
        report.firstDivergeIdx = static_cast<std::uint32_t>(cmp);
        char buf[160]{};
        std::snprintf(buf, sizeof(buf),
                      "PREFIX MATCH (%zu frames), length mismatch: expected=%zu actual=%zu",
                      cmp, expectedCount, actualCount);
        report.summary = buf;
        return report;
    }

    report.allMatch = true;
    char buf[128]{};
    std::snprintf(buf, sizeof(buf), "MATCH 100%% (%zu/%zu frames identical)", cmp, expectedCount);
    report.summary = buf;
    return report;
}

TasInputCoverageStats ComputeInputCoverageStats(const PagedFrameBuffer& frames) noexcept {
    TasInputCoverageStats st{};
    const std::uint32_t total = frames.size();
    st.totalFrames = total;
    for (std::uint32_t i = 0U; i < total; ++i) {
        TasFrame f{};
        if (!frames.tryGet(i, f)) break;
        const bool hasPad =
            (f.pad[0].on | f.pad[0].trg | f.pad[0].rel | f.pad[0].rep |
             f.pad[1].on | f.pad[1].trg | f.pad[1].rel | f.pad[1].rep) != 0U ||
            std::fabs(f.pad[0].lx) > 1e-4f || std::fabs(f.pad[0].ly) > 1e-4f ||
            std::fabs(f.pad[0].rx) > 1e-4f || std::fabs(f.pad[0].ry) > 1e-4f ||
            std::fabs(f.pad[0].lt) > 1e-4f || std::fabs(f.pad[0].rt) > 1e-4f ||
            std::fabs(f.pad[1].lx) > 1e-4f || std::fabs(f.pad[1].ly) > 1e-4f ||
            std::fabs(f.pad[1].rx) > 1e-4f || std::fabs(f.pad[1].ry) > 1e-4f ||
            std::fabs(f.pad[1].lt) > 1e-4f || std::fabs(f.pad[1].rt) > 1e-4f;
        if (hasPad) ++st.padFrames;

        const bool hasCmd =
            f.cmdButtons != 0ULL ||
            std::fabs(f.cmdLx) > 1e-4f || std::fabs(f.cmdLy) > 1e-4f ||
            std::fabs(f.cmdRx) > 1e-4f || std::fabs(f.cmdRy) > 1e-4f;
        if (hasCmd) ++st.cmdFrames;

        if (TasKbmStatePlAny(f.kbm) || TasKbmStateUiAny(f.kbm)) {
            ++st.kbmFullFrames;
        }
        if ((f.kbmHotbarOn | f.kbmHotbarTrig | f.kbmHotbarRel | f.kbmHotbarRep) != 0U) {
            ++st.hotbarFrames;
        }
        if (TasMouseStatePlAny(f.mouse) || TasMouseStateUiAny(f.mouse)) {
            ++st.mouseFrames;
        }
        if (f.hasCamOverride != 0U) {
            ++st.camFrames;
        }
    }
    return st;
}

} // namespace tas
