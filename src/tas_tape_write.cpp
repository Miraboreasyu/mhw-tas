#include "tas_tape_internal.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace tas {
using namespace tape_detail;

namespace {

inline float CanonFiniteZero(float v) noexcept {
    return std::isfinite(v) ? CanonZero(v) : 0.0f;
}

inline bool HasFrameEdgeBits(const TasFrame& f) noexcept {
    if (f.pad[0].trg != 0U || f.pad[0].rel != 0U || f.pad[0].rep != 0U) return true;
    if (f.pad[1].trg != 0U || f.pad[1].rel != 0U || f.pad[1].rep != 0U) return true;
    if (f.kbmHotbarTrig != 0U || f.kbmHotbarRel != 0U || f.kbmHotbarRep != 0U) return true;
    if (f.kbm.uiTrig != 0ULL || f.kbm.uiRel != 0ULL || f.kbm.uiRep != 0ULL) return true;
    for (int k = 0; k < 4; ++k) {
        if (f.kbm.plTrig[k] != 0U || f.kbm.plRel[k] != 0U || f.kbm.plRep[k] != 0U) return true;
    }
    if (f.mouse.plTrig != 0U || f.mouse.plRel != 0U || f.mouse.plRep != 0U) return true;
    if (f.mouse.uiTrig != 0U || f.mouse.uiRel != 0U || f.mouse.uiRep != 0U) return true;
    return false;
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
    const float safeFps = (std::isfinite(meta.fps) && meta.fps > 0.0f)
                              ? (std::min)(1000.0f, (std::max)(10.0f, meta.fps))
                              : 60.0f;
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
    if (!meta.cgAutoSkip) {
        AppendFmt(outText, "auto_skip_cg = 0\n");
    }
    if (meta.cgSkipDelayTicks > 0U) {
        AppendFmt(outText, "cg_skip_delay_ticks = %u\n",
                  (std::min)(meta.cgSkipDelayTicks, kMaxCgSkipDelayTicks));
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

    if (meta.hasEmbeddedEquip) {
        const std::string b64 = EncodeCustomEquipBase64(meta.embeddedEquip);
        AppendFmt(outText, "\n[equip]\n");
        AppendFmt(outText, "blob = %s\n", QuoteString(b64).c_str());
    }

    if (meta.hasEmbeddedItems) {
        const std::string b64 = EncodeCustomItemsBase64(meta.embeddedItems);
        AppendFmt(outText, "\n[items]\n");
        AppendFmt(outText, "blob = %s\n", QuoteString(b64).c_str());
    }

    if (meta.hasHiddenItemBits) {
        const std::string b64 = EncodeHiddenItemBitsBase64(meta.hiddenItemBits);
        AppendFmt(outText, "\n[item_hide]\n");
        AppendFmt(outText, "blob = %s\n", QuoteString(b64).c_str());
    }

    if (meta.hasEmbeddedFood) {
        const std::string b64 = EncodeFoodStatsBase64(meta.embeddedFood);
        AppendFmt(outText, "\n[food]\n");
        AppendFmt(outText, "blob = %s\n", QuoteString(b64).c_str());
    }

    if (meta.hasEmbeddedOptions) {
        const std::string b64 = EncodeGameOptionsBase64(meta.embeddedOptions);
        AppendFmt(outText, "\n[options]\n");
        AppendFmt(outText, "blob = %s\n", QuoteString(b64).c_str());
    }

    if (!meta.rngThkPresetBody.empty()) {
        AppendFmt(outText, "\n[thk_preset_body]\n");
        const std::string& body = meta.rngThkPresetBody;
        std::size_t bpos = 0U;
        for (;;) {
            const std::size_t bnl = body.find('\n', bpos);
            std::size_t end = (bnl == std::string::npos) ? body.size() : bnl;
            if (end > bpos && body[end - 1U] == '\r') {
                --end;
            }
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

        // 1. Exact bit-identical RLE run (0-ULP float equality; cap runLen=1 when edge bits set so RLE never duplicates edges!)
        std::uint32_t runLen = 1U;
        if (!HasFrameEdgeBits(first)) {
            while (idx + runLen < total && TasFrameBitExactEqual(first, frames[idx + runLen])) {
                ++runLen;
            }
        }

        const std::string btnCol = FormatButtonsColumn(first, prevPad0On, prevPad1On, prevHotbarOn);

        // L-stick column (0-ULP bit-exact IEEE-754 float round-trip via %.9g)
        std::string lCol;
        if (FloatBitsExactEqual(first.pad[0].lx, 0.0f) && FloatBitsExactEqual(first.pad[0].ly, 0.0f)) {
            lCol = "L(0,0)";
        } else {
            AppendFmt(lCol, "L(%.9g,%.9g)",
                      static_cast<double>(CanonFiniteZero(first.pad[0].lx)),
                      static_cast<double>(CanonFiniteZero(first.pad[0].ly)));
        }
        const float defP0LMag = ComputeMag(first.pad[0].lx, first.pad[0].ly);
        if (!FloatBitsExactEqual(first.pad[0].lMag, defP0LMag)) {
            AppendFmt(lCol, " LM(%.9g)", static_cast<double>(CanonFiniteZero(first.pad[0].lMag)));
        }
        if (!FloatBitsExactEqual(first.cmdLx, first.pad[0].lx) ||
            !FloatBitsExactEqual(first.cmdLy, first.pad[0].ly)) {
            AppendFmt(lCol, " CL(%.9g,%.9g)",
                      static_cast<double>(CanonFiniteZero(first.cmdLx)),
                      static_cast<double>(CanonFiniteZero(first.cmdLy)));
        }

        // R-stick column (+ triggers & optional cmd/pad1 extras, all bit-exact via %.9g)
        std::string rCol;
        if (FloatBitsExactEqual(first.pad[0].rx, 0.0f) && FloatBitsExactEqual(first.pad[0].ry, 0.0f)) {
            rCol = "=";
        } else {
            AppendFmt(rCol, "R(%.9g,%.9g)",
                      static_cast<double>(CanonFiniteZero(first.pad[0].rx)),
                      static_cast<double>(CanonFiniteZero(first.pad[0].ry)));
        }
        const float defP0RMag = ComputeMag(first.pad[0].rx, first.pad[0].ry);
        if (!FloatBitsExactEqual(first.pad[0].rMag, defP0RMag)) {
            AppendFmt(rCol, " RM(%.9g)", static_cast<double>(CanonFiniteZero(first.pad[0].rMag)));
        }
        const float defLt = ((first.pad[0].on & kPadBitLT) != 0U) ? 1.0f : 0.0f;
        const float defRt = ((first.pad[0].on & kPadBitRT) != 0U) ? 1.0f : 0.0f;
        if (!FloatBitsExactEqual(first.pad[0].lt, defLt) || !FloatBitsExactEqual(first.pad[0].rt, defRt)) {
            AppendFmt(rCol, " T(%.9g,%.9g)",
                      static_cast<double>(CanonFiniteZero(first.pad[0].lt)),
                      static_cast<double>(CanonFiniteZero(first.pad[0].rt)));
        }
        if (!FloatBitsExactEqual(first.cmdRx, first.pad[0].rx) ||
            !FloatBitsExactEqual(first.cmdRy, first.pad[0].ry)) {
            AppendFmt(rCol, " CR(%.9g,%.9g)",
                      static_cast<double>(CanonFiniteZero(first.cmdRx)),
                      static_cast<double>(CanonFiniteZero(first.cmdRy)));
        }
        const bool p1LDiff = !FloatBitsExactEqual(first.pad[1].lx, first.pad[0].lx) ||
                             !FloatBitsExactEqual(first.pad[1].ly, first.pad[0].ly);
        if (p1LDiff) {
            AppendFmt(rCol, " P1L(%.9g,%.9g)",
                      static_cast<double>(CanonFiniteZero(first.pad[1].lx)),
                      static_cast<double>(CanonFiniteZero(first.pad[1].ly)));
        }
        const float defP1LMag = p1LDiff ? ComputeMag(first.pad[1].lx, first.pad[1].ly) : first.pad[0].lMag;
        if (!FloatBitsExactEqual(first.pad[1].lMag, defP1LMag)) {
            AppendFmt(rCol, " P1LM(%.9g)", static_cast<double>(CanonFiniteZero(first.pad[1].lMag)));
        }
        const bool p1RDiff = !FloatBitsExactEqual(first.pad[1].rx, first.pad[0].rx) ||
                             !FloatBitsExactEqual(first.pad[1].ry, first.pad[0].ry);
        if (p1RDiff) {
            AppendFmt(rCol, " P1R(%.9g,%.9g)",
                      static_cast<double>(CanonFiniteZero(first.pad[1].rx)),
                      static_cast<double>(CanonFiniteZero(first.pad[1].ry)));
        }
        const float defP1RMag = p1RDiff ? ComputeMag(first.pad[1].rx, first.pad[1].ry) : first.pad[0].rMag;
        if (!FloatBitsExactEqual(first.pad[1].rMag, defP1RMag)) {
            AppendFmt(rCol, " P1RM(%.9g)", static_cast<double>(CanonFiniteZero(first.pad[1].rMag)));
        }
        if (!FloatBitsExactEqual(first.pad[1].lt, first.pad[0].lt) ||
            !FloatBitsExactEqual(first.pad[1].rt, first.pad[0].rt)) {
            AppendFmt(rCol, " P1T(%.9g,%.9g)",
                      static_cast<double>(CanonFiniteZero(first.pad[1].lt)),
                      static_cast<double>(CanonFiniteZero(first.pad[1].rt)));
        }

        // Camera column (bit-exact IEEE-754 float round-trip via %.9g)
        const TasFrame& last = frames[idx + runLen - 1U];
        std::string camCol;
        if (first.hasCamOverride == 0U) {
            camCol = "=";
        } else {
            AppendFmt(camCol, "CAM(%.9g, %.9g)",
                      static_cast<double>(CanonFiniteZero(first.camPitch)),
                      static_cast<double>(CanonFiniteZero(first.camYaw)));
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

bool SaveTapeMtas(const char* path,
                  const PagedFrameBuffer& frames,
                  const TasTapeMeta& meta,
                  const std::vector<TasTapeMarker>& markers,
                  std::string* outErr) {
    std::string text;
    if (!SerializeTapeMtas(frames, meta, markers, text, outErr)) return false;
    return WriteFileAtomic(path, text.data(), text.size(), outErr);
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
    try {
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
    } catch (...) {
        if (outErr) *outErr = "Out of memory serializing .fp.bin";
        return false;
    }
}

} // namespace tas
