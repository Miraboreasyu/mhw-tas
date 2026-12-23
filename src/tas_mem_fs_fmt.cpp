#include "tas_engine_internal.h"
#include "tas_tape_internal.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace tas::engine_detail {

std::uint64_t GenerateFallbackRandomSeed64() noexcept {
    static std::atomic<std::uint64_t> s_seq{ 0x9E3779B97F4A7C15ULL };
    LARGE_INTEGER qpc{};
    ::QueryPerformanceCounter(&qpc);
    std::uint64_t x = static_cast<std::uint64_t>(qpc.QuadPart);
    x ^= static_cast<std::uint64_t>(::GetTickCount64()) << 17U;
    x ^= (static_cast<std::uint64_t>(::GetCurrentProcessId()) << 32U) ^
         static_cast<std::uint64_t>(::GetCurrentThreadId());
    x += s_seq.fetch_add(0x9E3779B97F4A7C15ULL, std::memory_order_relaxed);
    // SplitMix64 avalanche
    x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27U)) * 0x94D049BB133111EBULL;
    x = x ^ (x >> 31U);
    return (x != 0ULL) ? x : 0xD1B54A32D192ED03ULL;
}

bool IsAutoCleanTapeName(const std::string& cleanName) noexcept {
    return cleanName.size() > 5U && cleanName.compare(0U, 5U, "auto/") == 0;
}

std::string BuildTapeBasePathFromClean(const std::string& tasDir, const std::string& cleanName) {
    if (IsAutoCleanTapeName(cleanName)) {
        return tasDir + "\\auto\\" + cleanName.substr(5U);
    }
    return tasDir + "\\" + cleanName;
}

std::string FlattenBackupPrefix(const std::string& cleanName) {
    std::string flat = cleanName;
    for (char& c : flat) {
        if (c == '/' || c == '\\') c = '_';
    }
    return flat;
}

std::string NormalizePathToUtf8(const std::string& path) {
    if (path.empty()) return std::string();
    std::wstring wpath;
    std::string utf8;
    if (tas::tape_detail::Utf8ToWide(path.c_str(), wpath) &&
        tas::tape_detail::WideToUtf8(wpath.c_str(), utf8)) {
        return utf8;
    }
    return path;
}

bool FileExistsUtf8(const std::string& path) noexcept {
    if (path.empty()) return false;
    std::wstring wpath;
    if (!tas::tape_detail::Utf8ToWide(path.c_str(), wpath)) return false;
    return ::GetFileAttributesW(wpath.c_str()) != INVALID_FILE_ATTRIBUTES;
}

namespace {

bool CopyFileUtf8(const std::string& src, const std::string& dst, bool failIfExists) noexcept {
    std::wstring wsrc, wdst;
    if (!tas::tape_detail::Utf8ToWide(src.c_str(), wsrc) ||
        !tas::tape_detail::Utf8ToWide(dst.c_str(), wdst)) {
        return false;
    }
    return ::CopyFileW(wsrc.c_str(), wdst.c_str(), failIfExists ? TRUE : FALSE) != 0;
}

bool DeleteFileUtf8(const std::string& path) noexcept {
    std::wstring wpath;
    if (!tas::tape_detail::Utf8ToWide(path.c_str(), wpath)) return false;
    return ::DeleteFileW(wpath.c_str()) != 0;
}

} // namespace

void MakeDirectoryRecursiveA(const std::string& path) {
    if (path.empty()) return;
    std::wstring wpath;
    if (!tas::tape_detail::Utf8ToWide(path.c_str(), wpath)) return;
    std::wstring cur;
    cur.reserve(wpath.size());
    for (std::size_t i = 0U; i < wpath.size(); ++i) {
        const wchar_t c = wpath[i];
        cur.push_back(c);
        if ((c == L'\\' || c == L'/') && cur.size() > 1U) {
            if (cur.size() == 3U && cur[1] == L':') continue;
            if (cur == L"\\\\") continue;
            ::CreateDirectoryW(cur.c_str(), nullptr);
        }
    }
    ::CreateDirectoryW(cur.c_str(), nullptr);
}

void EnsureTapeParentDirA(const std::string& tasDir, const std::string& cleanName) {
    MakeDirectoryRecursiveA(tasDir);
    if (IsAutoCleanTapeName(cleanName)) {
        MakeDirectoryRecursiveA(tasDir + "\\auto");
    }
}

bool FileExistsNonEmptyA(const std::string& path) noexcept {
    std::wstring wpath;
    if (!tas::tape_detail::Utf8ToWide(path.c_str(), wpath)) return false;
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!::GetFileAttributesExW(wpath.c_str(), GetFileExInfoStandard, &fad)) return false;
    if ((fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) return false;
    return (fad.nFileSizeHigh != 0U) || (fad.nFileSizeLow != 0U);
}

bool IsBackupTimestampSuffix(const std::string& stem, const std::string& cleanName) noexcept {
    // Expects `<cleanName>_YYYYMMDD_HHMMSS` optionally followed by `_<digits>`
    const std::size_t prefLen = cleanName.size() + 1U;
    if (stem.size() < prefLen + 15U) return false;
    if (stem.compare(0U, cleanName.size(), cleanName) != 0 || stem[cleanName.size()] != '_') return false;
    auto isDig = [](char c) noexcept { return c >= '0' && c <= '9'; };
    for (std::size_t i = 0U; i < 8U; ++i) {
        if (!isDig(stem[prefLen + i])) return false;
    }
    if (stem[prefLen + 8U] != '_') return false;
    for (std::size_t i = 0U; i < 6U; ++i) {
        if (!isDig(stem[prefLen + 9U + i])) return false;
    }
    if (stem.size() > prefLen + 15U) {
        if (stem[prefLen + 15U] != '_') return false;
        if (stem.size() == prefLen + 16U) return false;
        for (std::size_t i = prefLen + 16U; i < stem.size(); ++i) {
            if (!isDig(stem[i])) return false;
        }
    }
    return true;
}

// Archives any existing `<cleanName>.mtas` / `<cleanName>.fp.bin` into `<tasDir>\backups\`
// before an overwrite, retaining the newest `kMaxBackupsPerTape` snapshots per tape.
bool BackupExistingTapeFilesA(const std::string& tasDir,
                              const std::string& cleanName,
                              bool backupMtas,
                              bool backupFp,
                              std::string* outBackupStem) noexcept {
    constexpr std::size_t kMaxBackupsPerTape = 20U;
    if (outBackupStem) outBackupStem->clear();
    if (tasDir.empty() || cleanName.empty()) return false;
    try {
        const std::string basePath = BuildTapeBasePathFromClean(tasDir, cleanName);
        const std::string mtasPath = basePath + ".mtas";
        const std::string fpPath   = basePath + ".fp.bin";
        const bool hasMtas = backupMtas && FileExistsNonEmptyA(mtasPath);
        const bool hasFp   = backupFp   && FileExistsNonEmptyA(fpPath);
        if (!hasMtas && !hasFp) return false;

        const std::string bkDir = tasDir + "\\backups";
        MakeDirectoryRecursiveA(bkDir);
        const std::string bkPrefix = FlattenBackupPrefix(cleanName);

        SYSTEMTIME st{};
        ::GetLocalTime(&st);
        char tsBuf[32]{};
        std::snprintf(tsBuf, sizeof(tsBuf), "%04u%02u%02u_%02u%02u%02u",
                      static_cast<unsigned>(st.wYear), static_cast<unsigned>(st.wMonth),
                      static_cast<unsigned>(st.wDay), static_cast<unsigned>(st.wHour),
                      static_cast<unsigned>(st.wMinute), static_cast<unsigned>(st.wSecond));

        std::string bkStem = bkPrefix + "_" + tsBuf;
        for (int suffix = 1; suffix <= 99; ++suffix) {
            const std::string candMtas = bkDir + "\\" + bkStem + ".mtas";
            const std::string candFp   = bkDir + "\\" + bkStem + ".fp.bin";
            if (!FileExistsUtf8(candMtas) && !FileExistsUtf8(candFp)) {
                break;
            }
            char sbuf[16]{};
            std::snprintf(sbuf, sizeof(sbuf), "_%02d", suffix);
            bkStem = bkPrefix + "_" + tsBuf + sbuf;
        }

        bool copiedAny = false;
        if (hasMtas) {
            if (CopyFileUtf8(mtasPath, bkDir + "\\" + bkStem + ".mtas", false)) {
                copiedAny = true;
            }
        }
        if (hasFp) {
            if (CopyFileUtf8(fpPath, bkDir + "\\" + bkStem + ".fp.bin", false)) {
                copiedAny = true;
            }
        }
        if (!copiedAny) return false;
        if (outBackupStem) *outBackupStem = bkStem;

        // Rolling prune: keep newest kMaxBackupsPerTape backups for this exact `bkPrefix`
        std::vector<std::string> stems;
        std::wstring wPattern;
        if (tas::tape_detail::Utf8ToWide((bkDir + "\\" + bkPrefix + "_*.mtas").c_str(), wPattern)) {
            WIN32_FIND_DATAW fd{};
            HANDLE hFind = ::FindFirstFileW(wPattern.c_str(), &fd);
            if (hFind != INVALID_HANDLE_VALUE) {
                do {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) continue;
                    std::string fn;
                    if (tas::tape_detail::WideToUtf8(fd.cFileName, fn) && fn.size() > 5U) {
                        const std::string stem = fn.substr(0U, fn.size() - 5U);
                        if (IsBackupTimestampSuffix(stem, bkPrefix)) {
                            stems.push_back(stem);
                        }
                    }
                } while (::FindNextFileW(hFind, &fd) != 0);
                ::FindClose(hFind);
            }
        }
        for (std::size_t i = 1U; i < stems.size(); ++i) {
            std::string key = std::move(stems[i]);
            std::size_t j = i;
            while (j > 0U && stems[j - 1U] > key) {
                stems[j] = std::move(stems[j - 1U]);
                --j;
            }
            stems[j] = std::move(key);
        }
        if (stems.size() > kMaxBackupsPerTape) {
            const std::size_t toDel = stems.size() - kMaxBackupsPerTape;
            for (std::size_t i = 0U; i < toDel; ++i) {
                (void)DeleteFileUtf8(bkDir + "\\" + stems[i] + ".mtas");
                (void)DeleteFileUtf8(bkDir + "\\" + stems[i] + ".fp.bin");
            }
        }
        return true;
    } catch (...) {
        return false;
    }
}

bool IsReservedWin32DeviceName(const std::string& name) noexcept {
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

std::string SanitizeTapeNameImpl(const char* raw) {
    if (!raw || raw[0] == '\0') return "default";
    // Allow ONLY exact leading `auto/` or `auto\` virtual prefix (zero nested subdirs or `..` traversal!).
    bool isAuto = false;
    const char* p = raw;
    if ((p[0] == 'a' || p[0] == 'A') &&
        (p[1] == 'u' || p[1] == 'U') &&
        (p[2] == 't' || p[2] == 'T') &&
        (p[3] == 'o' || p[3] == 'O') &&
        (p[4] == '/' || p[4] == '\\')) {
        isAuto = true;
        p += 5;
    }

    std::string out;
    for (; *p != '\0'; ++p) {
        const unsigned char c = static_cast<unsigned char>(*p);
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.') {
            out.push_back(static_cast<char>(c));
        }
    }
    // Strip trailing ".mtas" case-insensitively BEFORE dot/traversal trimming & BEFORE length cap (P1-10)
    while (out.size() >= 5U) {
        const std::size_t n = out.size();
        if (out[n - 5U] == '.' &&
            (out[n - 4U] == 'm' || out[n - 4U] == 'M') &&
            (out[n - 3U] == 't' || out[n - 3U] == 'T') &&
            (out[n - 2U] == 'a' || out[n - 2U] == 'A') &&
            (out[n - 1U] == 's' || out[n - 1U] == 'S')) {
            out.resize(n - 5U);
        } else {
            break;
        }
    }
    // Trim leading/trailing dots & spaces
    std::size_t first = 0U;
    while (first < out.size() && (out[first] == '.' || out[first] == ' ')) ++first;
    std::size_t last = out.size();
    while (last > first && (out[last - 1U] == '.' || out[last - 1U] == ' ')) --last;
    out = out.substr(first, last - first);

    // Keep `"auto/" + stem` <= 63 chars so it ALWAYS fits `char tapeName[64]` cleanly!
    const std::size_t maxStemLen = isAuto ? 58U : 63U;
    if (out.size() > maxStemLen) {
        out.resize(maxStemLen);
        while (!out.empty() && (out.back() == '.' || out.back() == ' ')) {
            out.pop_back();
        }
    }
    if (out.empty() || out == "." || out == "..") return "default";
    if (IsReservedWin32DeviceName(out)) {
        out = "tape_" + out;
        if (out.size() > maxStemLen) out.resize(maxStemLen);
    }
    return isAuto ? ("auto/" + out) : out;
}

bool ContainsAsciiICase(const std::string& haystack, const char* needle) noexcept {
    if (!needle || needle[0] == '\0') return false;
    const std::size_t nLen = std::strlen(needle);
    if (haystack.size() < nLen) return false;
    for (std::size_t i = 0U; i + nLen <= haystack.size(); ++i) {
        bool match = true;
        for (std::size_t j = 0U; j < nLen; ++j) {
            unsigned char a = static_cast<unsigned char>(haystack[i + j]);
            unsigned char b = static_cast<unsigned char>(needle[j]);
            if (a >= 'A' && a <= 'Z') a = static_cast<unsigned char>(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = static_cast<unsigned char>(b - 'A' + 'a');
            if (a != b) { match = false; break; }
        }
        if (match) return true;
    }
    return false;
}

// Extracts `YYYYMMDD_HHMMSS` timestamp from `Q<id>_YYYYMMDD_HHMMSS_<tag>_<N>F[_NN]` for cross-quest chronological sorting.
std::string ExtractAutoRecTimestampKey(const std::string& stem) {
    auto isDig = [](char c) noexcept { return c >= '0' && c <= '9'; };
    for (std::size_t i = 0U; i + 15U <= stem.size(); ++i) {
        bool ok = true;
        for (std::size_t j = 0U; j < 8U; ++j) {
            if (!isDig(stem[i + j])) { ok = false; break; }
        }
        if (!ok || stem[i + 8U] != '_') continue;
        for (std::size_t j = 0U; j < 6U; ++j) {
            if (!isDig(stem[i + 9U + j])) { ok = false; break; }
        }
        if (ok) {
            // Append trailing collision suffix (e.g. `_01`) if present at end of stem
            std::string key = stem.substr(i, 15U);
            if (stem.size() >= 3U && stem[stem.size() - 3U] == '_' &&
                isDig(stem[stem.size() - 2U]) && isDig(stem[stem.size() - 1U])) {
                key += stem.substr(stem.size() - 3U);
            } else {
                key += "_00";
            }
            key += "|";
            key += stem;
            return key;
        }
    }
    return "00000000_000000_00|" + stem;
}

// Rolling prune for `<tasDir>\auto\`: NEVER deletes `_clear_` tapes; keeps newest `maxResets` non-clear tapes.
std::uint32_t PruneAutoRecTapesA(const std::string& tasDir, std::uint32_t maxResets) noexcept {
    if (tasDir.empty()) return 0U;
    if (maxResets < TasEngine::kMinAutoRecMaxResets) maxResets = TasEngine::kMinAutoRecMaxResets;
    std::uint32_t deleted = 0U;
    try {
        const std::string autoDir = tasDir + "\\auto";
        std::wstring wPattern;
        if (!tas::tape_detail::Utf8ToWide((autoDir + "\\*.mtas").c_str(), wPattern)) return 0U;
        struct AutoEntry {
            std::string stem;
            std::string sortKey;
            std::uint64_t writeTime = 0ULL;
        };
        std::vector<AutoEntry> nonClear;
        WIN32_FIND_DATAW fd{};
        HANDLE hFind = ::FindFirstFileW(wPattern.c_str(), &fd);
        if (hFind == INVALID_HANDLE_VALUE) return 0U;
        do {
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) continue;
            std::string fn;
            if (!tas::tape_detail::WideToUtf8(fd.cFileName, fn) || fn.size() <= 5U) continue;
            const std::string stem = fn.substr(0U, fn.size() - 5U);
            // `_clear_` runs are ALWAYS preserved forever!
            if (ContainsAsciiICase(stem, "_clear_")) continue;
            AutoEntry e{};
            e.stem      = stem;
            e.sortKey   = ExtractAutoRecTimestampKey(stem);
            e.writeTime = (static_cast<std::uint64_t>(fd.ftLastWriteTime.dwHighDateTime) << 32U) |
                          static_cast<std::uint64_t>(fd.ftLastWriteTime.dwLowDateTime);
            nonClear.push_back(std::move(e));
        } while (::FindNextFileW(hFind, &fd) != 0);
        ::FindClose(hFind);

        if (nonClear.size() <= static_cast<std::size_t>(maxResets)) return 0U;
        std::sort(nonClear.begin(), nonClear.end(), [](const AutoEntry& a, const AutoEntry& b) {
            if (a.sortKey != b.sortKey) return a.sortKey < b.sortKey;
            return a.writeTime < b.writeTime;
        });
        const std::size_t toDel = nonClear.size() - static_cast<std::size_t>(maxResets);
        for (std::size_t i = 0U; i < toDel; ++i) {
            const std::string base = autoDir + "\\" + nonClear[i].stem;
            if (DeleteFileUtf8(base + ".mtas")) {
                ++deleted;
            }
            (void)DeleteFileUtf8(base + ".fp.bin");
        }
    } catch (...) {
    }
    return deleted;
}

bool ParseIniDecU32(const std::string& val, std::uint32_t& out) noexcept {
    if (val.empty()) return false;
    if (val[0] == '-' || val[0] == '+' || val[0] == ' ' || val[0] == '\t') return false;
    errno = 0;
    char* end = nullptr;
    const unsigned long v = std::strtoul(val.c_str(), &end, 10);
    if (errno == ERANGE || !end || end == val.c_str() || *end != '\0' || v > 0xFFFFFFFFUL) {
        return false;
    }
    out = static_cast<std::uint32_t>(v);
    return true;
}

bool WriteTextFileAtomic(const std::string& finalPath, const std::string& text) noexcept {
    if (finalPath.empty()) return false;
    return tas::tape_detail::WriteFileAtomic(finalPath.c_str(), text.data(), text.size(), nullptr);
}

bool ReadTextFileSimple(const std::string& path, std::string& out) noexcept {
    out.clear();
    if (path.empty()) return false;
    return tas::tape_detail::ReadFileAll(path.c_str(), out, nullptr, 1048576LL);
}

std::string TrimAscii(const std::string& s) {
    std::size_t b = 0U;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    std::size_t e = s.size();
    while (e > b && (s[e - 1U] == ' ' || s[e - 1U] == '\t' || s[e - 1U] == '\r' || s[e - 1U] == '\n')) --e;
    return s.substr(b, e - b);
}

bool StrIEqAscii(const std::string& a, const char* b) noexcept {
    if (!b) return false;
    const std::size_t n = std::strlen(b);
    if (a.size() != n) return false;
    for (std::size_t i = 0U; i < n; ++i) {
        unsigned char ca = static_cast<unsigned char>(a[i]);
        unsigned char cb = static_cast<unsigned char>(b[i]);
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca + 32U);
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb + 32U);
        if (ca != cb) return false;
    }
    return true;
}

bool ParseIniBoolVal(const std::string& val, bool defaultVal) noexcept {
    if (StrIEqAscii(val, "1") || StrIEqAscii(val, "true") || StrIEqAscii(val, "on") || StrIEqAscii(val, "yes")) {
        return true;
    }
    if (StrIEqAscii(val, "0") || StrIEqAscii(val, "false") || StrIEqAscii(val, "off") || StrIEqAscii(val, "no")) {
        return false;
    }
    return defaultVal;
}


void FormatFingerprintSummaryLine(const TasDesyncFingerprint& fp, char* buf, std::size_t cap) noexcept {
    if (!buf || cap == 0U) return;
    std::snprintf(buf, cap,
                  "F%u hash=0x%08X plPos=(%.3f,%.3f,%.3f) plAct=%u:%u(%.4f) emPos=(%.3f,%.3f,%.3f) emHp=%.1f emHdBrk=%.1f emAct=%u(%.2f) thk=%u crit=%u",
                  fp.frame, fp.stateHash32,
                  static_cast<double>(fp.plPos[0]), static_cast<double>(fp.plPos[1]), static_cast<double>(fp.plPos[2]),
                  static_cast<unsigned>(fp.plActSet), static_cast<unsigned>(fp.plActId), static_cast<double>(fp.plActTime),
                  static_cast<double>(fp.emPos[0]), static_cast<double>(fp.emPos[1]), static_cast<double>(fp.emPos[2]),
                  static_cast<double>(fp.emCurHp), static_cast<double>(fp.emHeadBreakHp),
                  static_cast<unsigned>(fp.emActId), static_cast<double>(fp.emActTimeQ) * 0.01,
                  static_cast<unsigned>(fp.thkSeq), static_cast<unsigned>(fp.critSeq));
}

void FormatInputSummaryLine(const TasFrame& fr, char* buf, std::size_t cap) noexcept {
    if (!buf || cap == 0U) return;
    std::snprintf(buf, cap,
                  "flags=0x%02X dev=%u P0(on=0x%X trg=0x%X L=%.6f,%.6f R=%.6f,%.6f T=%.4f,%.4f) CMD(0x%llX L=%.6f,%.6f R=%.6f,%.6f) KBM(hb=0x%03X pl0=0x%X,0x%X) CAM(en=%u %.6f,%.6f)",
                  static_cast<unsigned>(fr.flags), static_cast<unsigned>(fr.activeDevice),
                  fr.pad[0].on, fr.pad[0].trg,
                  static_cast<double>(fr.pad[0].lx), static_cast<double>(fr.pad[0].ly),
                  static_cast<double>(fr.pad[0].rx), static_cast<double>(fr.pad[0].ry),
                  static_cast<double>(fr.pad[0].lt), static_cast<double>(fr.pad[0].rt),
                  static_cast<unsigned long long>(fr.cmdButtons),
                  static_cast<double>(fr.cmdLx), static_cast<double>(fr.cmdLy),
                  static_cast<double>(fr.cmdRx), static_cast<double>(fr.cmdRy),
                  static_cast<unsigned>(fr.kbmHotbarOn), fr.kbm.plOn[0], fr.kbm.plOn[1],
                  static_cast<unsigned>(fr.hasCamOverride),
                  static_cast<double>(fr.camPitch), static_cast<double>(fr.camYaw));
}

} // namespace tas::engine_detail

namespace tas {
using namespace engine_detail;

const char* TasEngine::ModeName(EngineMode m) noexcept {
    switch (m) {
        case EngineMode::Idle:       return "IDLE";
        case EngineMode::Recording:  return "RECORDING";
        case EngineMode::Playing:    return "PLAYING";
        case EngineMode::Paused:     return "PAUSED";
        case EngineMode::Restarting: return "RESTARTING";
        case EngineMode::Verify10:   return "VERIFY10";
        default:                     return "UNKNOWN";
    }
}

const char* TasEngine::RngModeName(std::uint32_t mode) noexcept {
    switch (mode) {
        case kMhwRngModeOff:         return "OFF";
        case kMhwRngModeObserveOnly: return "OBSERVE";
        case kMhwRngModeTakeover:    return "TAKEOVER";
        case kMhwRngModeSelective:   return "SELECTIVE";
        default:                     return "UNKNOWN";
    }
}

const char* TasEngine::Hook0HealthName(Hook0Health h) noexcept {
    switch (h) {
        case Hook0Health::NotInstalled: return "NOT_INSTALLED";
        case Hook0Health::Ok:           return "OK";
        case Hook0Health::ChainedOk:    return "CHAINED";
        case Hook0Health::Orphaned:     return "ORPHANED";
        default:                        return "UNKNOWN";
    }
}

const char* TasEngine::PostRestartActionName(PostRestartAction a) noexcept {
    switch (a) {
        case PostRestartAction::Pause:            return "PAUSE";
        case PostRestartAction::Record:           return "RECORD";
        case PostRestartAction::Play:             return "PLAY";
        case PostRestartAction::Verify10:         return "VERIFY10";
#if TAS_DEV_TOOLS
        case PostRestartAction::AutoVerifyWarmup: return "AUTOVERIFY_WARMUP";
#else
        case PostRestartAction::AutoVerifyWarmup: return "HUB_WARMUP";
#endif
        default:                                  return "UNKNOWN";
    }
}

const char* TasEngine::VerifyFfModeName(VerifyFfMode m) noexcept {
    switch (m) {
        case VerifyFfMode::Off:     return "1x";
        case VerifyFfMode::Compare: return "--ff (1x vs TURBO)";
        case VerifyFfMode::All:     return "--ff-all (TURBO)";
        default:                    return "1x";
    }
}

const char* TasEngine::RefFpStatusName(RefFpStatus s) noexcept {
    switch (s) {
        case RefFpStatus::Exact: return "EXACT";
        case RefFpStatus::Diff:  return "DIFF";
        case RefFpStatus::None:
        default:                 return "NONE";
    }
}

std::string TasEngine::SanitizeTapeName(const char* raw) {
    return SanitizeTapeNameImpl(raw);
}

std::vector<std::string> TasEngine::ListTapeNames(const std::string& tasDir) {
    std::vector<std::string> out;
    if (tasDir.empty()) return out;
    try {
        std::vector<std::string> manualNames;
        std::wstring wManualPat;
        if (tas::tape_detail::Utf8ToWide((tasDir + "\\*.mtas").c_str(), wManualPat)) {
            WIN32_FIND_DATAW fd{};
            HANDLE hFind = ::FindFirstFileW(wManualPat.c_str(), &fd);
            if (hFind != INVALID_HANDLE_VALUE) {
                do {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) continue;
                    std::string fn;
                    if (!tas::tape_detail::WideToUtf8(fd.cFileName, fn)) continue;
                    const std::string clean = SanitizeTapeNameImpl(fn.c_str());
                    if (!clean.empty()) manualNames.push_back(clean);
                } while (::FindNextFileW(hFind, &fd) != 0);
                ::FindClose(hFind);
            }
        }
        std::sort(manualNames.begin(), manualNames.end());
        manualNames.erase(std::unique(manualNames.begin(), manualNames.end()), manualNames.end());

        struct AutoItem {
            std::string name;
            std::string key;
        };
        std::vector<AutoItem> autoItems;
        std::wstring wAutoPat;
        if (tas::tape_detail::Utf8ToWide((tasDir + "\\auto\\*.mtas").c_str(), wAutoPat)) {
            WIN32_FIND_DATAW fd{};
            HANDLE hFind = ::FindFirstFileW(wAutoPat.c_str(), &fd);
            if (hFind != INVALID_HANDLE_VALUE) {
                do {
                    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0U) continue;
                    std::string fn;
                    if (!tas::tape_detail::WideToUtf8(fd.cFileName, fn)) continue;
                    const std::string prefixed = std::string("auto/") + fn;
                    const std::string clean = SanitizeTapeNameImpl(prefixed.c_str());
                    if (IsAutoCleanTapeName(clean)) {
                        AutoItem it{};
                        it.name = clean;
                        it.key  = ExtractAutoRecTimestampKey(clean.substr(5U));
                        autoItems.push_back(std::move(it));
                    }
                } while (::FindNextFileW(hFind, &fd) != 0);
                ::FindClose(hFind);
            }
        }
        std::sort(autoItems.begin(), autoItems.end(), [](const AutoItem& a, const AutoItem& b) {
            return a.key > b.key; // Newest auto recordings first
        });

        out.reserve(manualNames.size() + autoItems.size());
        for (auto& s : manualNames) out.push_back(std::move(s));
        for (auto& a : autoItems)   out.push_back(std::move(a.name));
    } catch (...) {
    }
    return out;
}

bool TasEngine::ResolveMarkerFrameLocked(const char* markerName, std::uint32_t& outFrame) const noexcept {
    if (!markerName || markerName[0] == '\0') return false;
    auto ieq = [](const std::string& a, const char* b) noexcept -> bool {
        const std::size_t n = std::strlen(b);
        if (a.size() != n) return false;
        for (std::size_t i = 0U; i < n; ++i) {
            unsigned char ca = static_cast<unsigned char>(a[i]);
            unsigned char cb = static_cast<unsigned char>(b[i]);
            if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca + 32U);
            if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb + 32U);
            if (ca != cb) return false;
        }
        return true;
    };
    for (const auto& mk : tapeMarkers_) {
        if (ieq(mk.name, markerName)) {
            outFrame = mk.frame;
            return true;
        }
    }
    return false;
}

bool TasEngine::ShouldUseTurboForVerifyTrial(std::uint32_t trialZeroBased) const noexcept {
    if (verify10FfMode_ == VerifyFfMode::All) return true;
    if (verify10FfMode_ == VerifyFfMode::Compare) return trialZeroBased > 0U;
    return false;
}

bool TasEngine::ShouldBlockLiveInputDuringRestart(EngineMode curMode) const noexcept {
    // Block live physical pad/keyboard/mouse across ALL pre-Frame-0 restarts — INCLUDING
    // `PostRestartAction::Record`! During the ~18-frame post-CG fade-in while `uGUINowLoading`
    // is still non-zero, MHW already unlocks `cPlayer` before Frame-0 latches: any live stick or
    // mouse input leaked before F0 during `Rec -r` moves the hunter unrecorded and guarantees an
    // instant F0 desync on playback (`plPos` / `plAct 0.300 -> 0.017`). Auto-Skip CG still fires
    // cleanly because `ZeroAllPadChannelsSEH` runs strictly before `PulseCutsceneSkipButtonSEH`.
    if (curMode == EngineMode::Restarting) {
        const PostRestartAction post = GetPostRestartAction();
        return post == PostRestartAction::Play ||
               post == PostRestartAction::Record ||
               post == PostRestartAction::Pause ||
               post == PostRestartAction::Verify10 ||
               post == PostRestartAction::AutoVerifyWarmup;
    }
    if (curMode == EngineMode::Verify10 && GetRestartStage() != RestartStage::None) {
        return true;
    }
    return false;
}

void TasEngine::CheckAndWarnNativeChatOpenOnMainThread() noexcept {
    if (warnedNativeChatOpen_) return;
    std::uint8_t blocked = 0U;
    if (ReadGuiOverlayBlockSEH(exeBase_, exeEnd_, blocked) && blocked != 0U) {
        warnedNativeChatOpen_ = true;
        static constexpr const char* kWarnMsg =
            "[tas] Warning: MHW native chat is open (sMhGUI+0x146CA=1) - close chat to avoid CG-skip/input desync.";
        if (host_ && host_->Log) {
            host_->Log(selfId_, "%s", kWarnMsg);
        }
        if (host_ && host_->ChatPrintAsync) {
            host_->ChatPrintAsync(kWarnMsg);
        }
    }
}

bool TasEngine::CheckCanEnableFastForward(EngineMode curM, bool asyncChat) const noexcept {
    auto emitMsg = [&](const char* msg) noexcept {
        if (!host_ || !msg) return;
        if (asyncChat) {
            if (host_->ChatPrintAsync) host_->ChatPrintAsync(msg);
        } else {
            if (host_->ChatPrint) host_->ChatPrint(msg);
        }
    };
    if (curM == EngineMode::Idle) {
        emitMsg(MhwRng_HostIsEnglish(host_)
                    ? "[tas] Engine is IDLE; to restart & fast-forward a tape use: $rng tas ff -r <tape> [frame|marker]"
                    : u8"[tas] 当前空闲；要重启并加速回放请用: $rng tas ff -r <录像名> [目标帧|标记]");
        return false;
    }
    if (curM == EngineMode::Restarting ||
        GetRestartStage() != RestartStage::None ||
        restartInProgress_.load(std::memory_order_acquire)) {
        emitMsg(MhwRng_HostIsEnglish(host_)
                    ? "[tas] Cannot enable FF while restarting/loading (use 'ff -r' or 'verify --ff' for post-Frame-0 Turbo)."
                    : u8"[tas] 正在重开/加载任务中，不能开启加速（请用 'ff -r' 或 'verify --ff' 在 Frame-0 后自动加速）。");
        return false;
    }
    if (curM == EngineMode::Recording) {
        emitMsg(MhwRng_HostIsEnglish(host_)
                    ? "[tas] Cannot enable FF while recording."
                    : u8"[tas] 录制中不支持开启加速。");
        return false;
    }
    if (curM == EngineMode::Paused &&
        (pausedFromRecording_.load(std::memory_order_acquire) ||
         curFrame_.load(std::memory_order_acquire) >= frameCount_.load(std::memory_order_acquire))) {
        emitMsg(MhwRng_HostIsEnglish(host_)
                    ? "[tas] Cannot enable FF while paused at tape end or during recording (use '$rng tas ff -r <tape>' to replay)."
                    : u8"[tas] 当前暂停在录像末尾或录制暂停态，无法加速（请用 '$rng tas ff -r <录像名>' 重开回放）。");
        return false;
    }
    return true;
}



} // namespace tas
