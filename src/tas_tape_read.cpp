#include "tas_tape_internal.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace tas {
using namespace tape_detail;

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

    enum class Section { None, Meta, BetterInq, Rng, Equip, Items, ItemHide, Food, Options, ThkPresetBody, Markers, Inputs };
    Section sec = Section::None;
    bool sawMeta   = false;
    bool sawInputs = false;
    std::vector<std::string> tmpThkBodyLines;
    bool hasThkBody = false;

    auto lerpAngleDegShortest = [](float aDeg, float bDeg, float t) noexcept -> float {
        float d = std::fmod((bDeg - aDeg) + 180.0f, 360.0f);
        if (d < 0.0f) d += 360.0f;
        d -= 180.0f;
        return NormalizeAngleDeg180(aDeg + d * t);
    };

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
            if (name == "meta")                 { sec = Section::Meta; sawMeta = true; }
            else if (name == "betterinq")       sec = Section::BetterInq;
            else if (name == "rng")             sec = Section::Rng;
            else if (name == "equip")           sec = Section::Equip;
            else if (name == "items")           sec = Section::Items;
            else if (name == "item_hide")       sec = Section::ItemHide;
            else if (name == "food")            sec = Section::Food;
            else if (name == "options")         sec = Section::Options;
            else if (name == "thk_preset_body") sec = Section::ThkPresetBody;
            else if (name == "markers")         sec = Section::Markers;
            else if (name == "inputs") {
                sawInputs = true;
                if (headerOnly) break;
                sec = Section::Inputs;
            }
            else                                sec = Section::None;
            continue;
        }

        if (sec == Section::Meta || sec == Section::BetterInq || sec == Section::Rng ||
            sec == Section::Equip || sec == Section::Items || sec == Section::ItemHide ||
            sec == Section::Food || sec == Section::Options || sec == Section::Markers) {
            const std::size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            const std::string key = Trim(line.substr(0U, eq));
            const std::string val = Trim(line.substr(eq + 1U));
            const std::string keyLow = ToLower(key);

            if (sec == Section::Meta) {
                std::uint32_t u32 = 0U;
                std::int32_t  i32 = 0;
                if (keyLow == "format_version") {
                    if (!ParseStrictU32Base10(val, u32) || u32 != 1U) {
                        if (outErr) {
                            char buf[128]{};
                            std::snprintf(buf, sizeof(buf), "Line %u: unsupported [meta] format_version '%s'", lineNum, val.c_str());
                            *outErr = buf;
                        }
                        return false;
                    }
                    tmpMeta.formatVersion = u32;
                } else if (keyLow == "game_build") {
                    tmpMeta.gameBuild = Unquote(val);
                } else if (keyLow == "quest_id") {
                    if (ParseStrictU32Base10(val, u32)) tmpMeta.questId = u32;
                } else if (keyLow == "fps") {
                    float fpsVal = 0.0f;
                    if (!ParseFiniteFloat(val, fpsVal) || fpsVal < 10.0f || fpsVal > 1000.0f) {
                        if (outErr) {
                            char buf[128]{};
                            std::snprintf(buf, sizeof(buf), "Line %u: invalid [meta] fps '%s' (expected 10..1000)", lineNum, val.c_str());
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
                } else if (keyLow == "auto_skip_cg" || keyLow == "cg_auto_skip") {
                    const std::string v = ToLower(Trim(Unquote(val)));
                    if (v == "1" || v == "true" || v == "on" || v == "yes") {
                        tmpMeta.cgAutoSkip = true;
                    } else if (v == "0" || v == "false" || v == "off" || v == "no") {
                        tmpMeta.cgAutoSkip = false;
                    }
                } else if (keyLow == "cg_skip_delay_ticks" || keyLow == "auto_skip_cg_delay" || keyLow == "cg_skip_delay") {
                    if (ParseStrictU32Base10(val, u32)) {
                        tmpMeta.cgSkipDelayTicks = (std::min)(u32, kMaxCgSkipDelayTicks);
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
            } else if (sec == Section::Equip) {
                if (keyLow == "blob") {
                    const std::string b64 = Unquote(val);
                    std::string decErr;
                    if (!DecodeCustomEquipBase64(b64, tmpMeta.embeddedEquip, &decErr)) {
                        if (outErr) {
                            char buf[192]{};
                            std::snprintf(buf, sizeof(buf), "Line %u: invalid [equip] blob: %s", lineNum, decErr.c_str());
                            *outErr = buf;
                        }
                        return false;
                    }
                    tmpMeta.hasEmbeddedEquip = true;
                }
            } else if (sec == Section::Items) {
                if (keyLow == "blob") {
                    const std::string b64 = Unquote(val);
                    std::string decErr;
                    if (!DecodeCustomItemsBase64(b64, tmpMeta.embeddedItems, &decErr)) {
                        if (outErr) {
                            char buf[192]{};
                            std::snprintf(buf, sizeof(buf), "Line %u: invalid [items] blob: %s", lineNum, decErr.c_str());
                            *outErr = buf;
                        }
                        return false;
                    }
                    tmpMeta.hasEmbeddedItems = true;
                }
            } else if (sec == Section::ItemHide) {
                if (keyLow == "blob") {
                    const std::string b64 = Unquote(val);
                    std::string decErr;
                    if (!DecodeHiddenItemBitsBase64(b64, tmpMeta.hiddenItemBits, &decErr)) {
                        if (outErr) {
                            char buf[192]{};
                            std::snprintf(buf, sizeof(buf), "Line %u: invalid [item_hide] blob: %s", lineNum, decErr.c_str());
                            *outErr = buf;
                        }
                        return false;
                    }
                    tmpMeta.hasHiddenItemBits = true;
                }
            } else if (sec == Section::Food) {
                if (keyLow == "blob") {
                    const std::string b64 = Unquote(val);
                    std::string decErr;
                    if (!DecodeFoodStatsBase64(b64, tmpMeta.embeddedFood, &decErr)) {
                        if (outErr) {
                            char buf[192]{};
                            std::snprintf(buf, sizeof(buf), "Line %u: invalid [food] blob: %s", lineNum, decErr.c_str());
                            *outErr = buf;
                        }
                        return false;
                    }
                    tmpMeta.hasEmbeddedFood = true;
                }
            } else if (sec == Section::Options) {
                if (keyLow == "blob") {
                    const std::string b64 = Unquote(val);
                    std::string decErr;
                    if (!DecodeGameOptionsBase64(b64, tmpMeta.embeddedOptions, &decErr)) {
                        if (outErr) {
                            char buf[192]{};
                            std::snprintf(buf, sizeof(buf), "Line %u: invalid [options] blob: %s", lineNum, decErr.c_str());
                            *outErr = buf;
                        }
                        return false;
                    }
                    tmpMeta.hasEmbeddedOptions = true;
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
            } else if (camUp.rfind("CAM->(", 0U) == 0U) {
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
                        f.camPitch = lerpAngleDegShortest(startPitch, camPitch, t);
                        f.camYaw   = lerpAngleDegShortest(startYaw, camYaw, t);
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

    if (!sawMeta && !sawInputs) {
        if (outErr) *outErr = "Missing valid [meta] or [inputs] section";
        return false;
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
    std::wstring wPath;
    if (!Utf8ToWide(path, wPath)) {
        if (outErr) *outErr = std::string("Invalid UTF-8 path: ") + path;
        return false;
    }
    HANDLE h = ::CreateFileW(wPath.c_str(), GENERIC_READ,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (outErr) *outErr = "Failed to open file for header read";
        return false;
    }
    // Read in chunks until a standalone `[inputs]` section header line is seen (cap at 8.5 MB for large marker tables)
    constexpr std::size_t kMaxHeaderBytes = (8U * 1024U + 512U) * 1024U;
    std::string text;
    try {
        text.reserve(16384U);
        char buf[8192];
        DWORD got = 0U;
        std::size_t scanFrom = 0U;
        bool sawInputsHeader = false;
        while (!sawInputsHeader && text.size() < kMaxHeaderBytes &&
               ::ReadFile(h, buf, sizeof(buf), &got, nullptr) && got > 0U) {
            text.append(buf, got);
            while (scanFrom < text.size()) {
                const std::size_t nl = text.find('\n', scanFrom);
                if (nl == std::string::npos) break;
                const std::string line = ToLower(Trim(text.substr(scanFrom, nl - scanFrom)));
                scanFrom = nl + 1U;
                if (line == "[inputs]") {
                    sawInputsHeader = true;
                    break;
                }
            }
        }
        ::CloseHandle(h);
        return ParseTapeMtasImpl(text, nullptr, outMeta, outMarkers, true, outErr);
    } catch (...) {
        ::CloseHandle(h);
        if (outErr) *outErr = "Out of memory reading tape header";
        return false;
    }
}

bool LoadFingerprintsBin(const char* path,
                         std::vector<TasDesyncFingerprint>& outFps,
                         std::string* outErr) {
    outFps.clear();
    try {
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
    } catch (...) {
        outFps.clear();
        if (outErr) *outErr = "Out of memory loading .fp.bin";
        return false;
    }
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
